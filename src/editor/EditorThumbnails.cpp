#include "EditorThumbnails.h"
#include <cmath>
namespace dogsc {
EditorThumbnailPermits::EditorThumbnailPermits(int limit) : m_limit(std::max(limit, 1)) {}

void EditorThumbnailPermits::acquire(const std::function<bool()> &cancelled) {
    const auto isCancelled = [&] { return cancelled && cancelled(); };
    std::unique_lock lock(m_mutex);
    if (isCancelled())
        throw EditorThumbnailCancelled{};
    if (m_active < m_limit) {
        ++m_active;
        return;
    }
    const quint64 ticket = m_nextTicket++;
    m_order.push_back(ticket);
    // Cancellation is a caller predicate, so waiters poll it briefly instead
    // of relying on a cancellation callback.
    while (true) {
        if (m_granted.removeOne(ticket))
            return;
        if (isCancelled()) {
            m_order.removeOne(ticket);
            throw EditorThumbnailCancelled{};
        }
        m_changed.wait_for(lock, std::chrono::milliseconds(10));
    }
}

void EditorThumbnailPermits::release() {
    {
        std::lock_guard lock(m_mutex);
        // A released permit passes straight to the oldest waiter.
        if (!m_order.isEmpty())
            m_granted.push_back(m_order.takeFirst());
        else
            m_active = std::max(m_active - 1, 0);
    }
    m_changed.notify_all();
}

int EditorThumbnailPermits::active() const {
    std::lock_guard lock(m_mutex);
    return m_active;
}

EditorMediaThumbnailDecoder::EditorMediaThumbnailDecoder(
    EditorThumbnailDecoderFactory factory, int cacheLimit,
    std::optional<std::chrono::milliseconds> requestTimeout)
    : m_factory(std::move(factory)), m_cacheLimit(std::max(cacheLimit, 1)),
      m_timeout(requestTimeout) {}

EditorMediaThumbnailDecoder::~EditorMediaThumbnailDecoder() {
    invalidateAndWait();
}

QImage EditorMediaThumbnailDecoder::image(const QString &source, quint64 generation,
                                          double assetTime, QSizeF maximumSize,
                                          double tolerance,
                                          const std::function<bool()> &cancelled) {
    struct ActiveGuard {
        EditorMediaThumbnailDecoder &owner;
        explicit ActiveGuard(EditorMediaThumbnailDecoder &o) : owner(o) {
            std::lock_guard lock(owner.m_mutex);
            ++owner.m_activeCalls;
        }
        ~ActiveGuard() {
            {
                std::lock_guard lock(owner.m_mutex);
                owner.m_activeCalls = std::max(owner.m_activeCalls - 1, 0);
            }
            owner.m_drained.notify_all();
        }
    } activeGuard(*this);
    const auto isCancelled = [&] { return cancelled && cancelled(); };
    if (isCancelled() || !std::isfinite(assetTime) || !m_factory)
        throw EditorThumbnailCancelled{};
    const auto rounded = [](double value) {
        return std::isfinite(value) ? std::max(int(std::round(value)), 1) : 1;
    };
    const CacheKey key{std::llround(std::max(assetTime, 0.0) * 600),
                       rounded(maximumSize.width()), rounded(maximumSize.height()),
                       qint64(std::floor(std::max(std::isfinite(tolerance) ? tolerance : 0, 0.0) *
                                         600))};
    {
        std::lock_guard lock(m_mutex);
        // An old source request arriving after a newer one must not cancel the
        // new source or reset its cache backwards.
        if (m_sourceGeneration && generation < *m_sourceGeneration)
            throw EditorThumbnailCancelled{};
        if (m_sourceGeneration != generation) {
            cancelInFlightRequests();
            m_sourceGeneration = generation;
            m_cache.clear();
            m_cacheOrder.clear();
        }
        if (auto cached = cachedImage(key))
            return *cached;
    }
    m_permits.acquire(cancelled);
    struct Permit {
        EditorThumbnailPermits &permits;
        ~Permit() {
            permits.release();
        }
    } permit{m_permits};
    if (isCancelled())
        throw EditorThumbnailCancelled{};
    std::shared_ptr<Lease> lease;
    std::optional<QImage> hit;
    const quint64 requestID = [&] {
        std::lock_guard lock(m_mutex);
        if (m_sourceGeneration != generation)
            throw EditorThumbnailCancelled{};
        if ((hit = cachedImage(key)))
            return quint64(0);
        const auto match = std::find_if(m_idle.begin(), m_idle.end(), [&](const IdleDecoder &idle) {
            return idle.width == key.width && idle.height == key.height &&
                   idle.toleranceValue == key.toleranceValue;
        });
        if (match != m_idle.end()) {
            lease = match->lease;
            m_idle.erase(match);
        } else if (!m_idle.isEmpty()) {
            // Replace an idle configuration instead of retaining two unused
            // decoders alongside the two permitted active requests.
            m_idle.removeFirst();
        }
        if (!lease)
            lease = std::make_shared<Lease>();
        const quint64 id = ++m_nextRequest;
        m_inFlight.insert(id, lease);
        return id;
    }();
    if (hit)
        return *hit;
    struct InFlight {
        EditorMediaThumbnailDecoder &owner;
        quint64 id;
        ~InFlight() {
            std::lock_guard lock(owner.m_mutex);
            owner.m_inFlight.remove(id);
        }
    } inFlight{*this, requestID};
    // The deadline belongs to this lease only; it can never cancel the next
    // request that reuses the decoder.
    const auto deadline =
        m_timeout ? std::optional(std::chrono::steady_clock::now() + *m_timeout) : std::nullopt;
    const std::function<bool()> interrupted = [&] {
        return lease->cancelled.load() || isCancelled() ||
               (deadline && std::chrono::steady_clock::now() >= *deadline);
    };
    QImage image;
    try {
        if (!lease->decoder)
            lease->decoder = m_factory(source, QSize(key.width, key.height),
                                       double(key.toleranceValue) / 600);
        if (!lease->decoder || interrupted())
            throw EditorThumbnailCancelled{};
        image = lease->decoder->image(double(key.timeValue) / 600, interrupted);
    } catch (const EditorThumbnailCancelled &) {
        throw;
    } catch (...) {
        if (interrupted())
            throw EditorThumbnailCancelled{};
        throw;
    }
    if (isCancelled() || image.isNull())
        throw EditorThumbnailCancelled{};
    std::lock_guard lock(m_mutex);
    if (m_sourceGeneration != generation || lease->cancelled)
        throw EditorThumbnailCancelled{};
    if (m_idle.size() < 2)
        m_idle.push_back({key.width, key.height, key.toleranceValue, lease});
    m_cache.insert(key, image);
    m_cacheOrder.removeAll(key);
    m_cacheOrder.push_back(key);
    if (m_cacheOrder.size() > m_cacheLimit)
        m_cache.remove(m_cacheOrder.takeFirst());
    return image;
}

std::optional<QImage> EditorMediaThumbnailDecoder::cachedImage(const CacheKey &key) {
    const auto found = m_cache.constFind(key);
    if (found == m_cache.constEnd())
        return std::nullopt;
    m_cacheOrder.removeAll(key);
    m_cacheOrder.push_back(key);
    return *found;
}

void EditorMediaThumbnailDecoder::invalidate() {
    std::lock_guard lock(m_mutex);
    cancelInFlightRequests();
    m_sourceGeneration.reset();
    m_cache.clear();
    m_cacheOrder.clear();
}

void EditorMediaThumbnailDecoder::waitForIdle() {
    std::unique_lock lock(m_mutex);
    m_drained.wait(lock, [this] { return m_activeCalls == 0; });
}

void EditorMediaThumbnailDecoder::invalidateAndWait() {
    invalidate();
    waitForIdle();
}

void EditorMediaThumbnailDecoder::cancelInFlightRequests() {
    m_idle.clear();
    for (const auto &lease : std::as_const(m_inFlight))
        lease->cancelled = true;
    m_inFlight.clear();
}

int EditorMediaThumbnailDecoder::idleDecoderCount() const {
    std::lock_guard lock(m_mutex);
    return m_idle.size();
}

int EditorMediaThumbnailDecoder::cachedImageCount() const {
    std::lock_guard lock(m_mutex);
    return m_cache.size();
}
} // namespace dogsc
