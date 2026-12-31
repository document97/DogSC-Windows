// DogSCApp/EditorThumbnailPermits.swift and the EditorMediaThumbnailDecoder
// actor in EditorMediaSession.swift. Frame decoding itself is platform work
// (Windows: VideoReader); the leasing, generation and cache rules live here.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include <QHash>
#include <QImage>
#include <QSizeF>
#include <QString>
#include <QVector>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
namespace dogsc {
// Thrown when a thumbnail request is cancelled, superseded or timed out.
struct EditorThumbnailCancelled {};

// Suspends excess thumbnail work. Waiters are served in arrival order and a
// cancelled waiter leaves the queue immediately.
class EditorThumbnailPermits {
  public:
    explicit EditorThumbnailPermits(int limit);
    // Throws EditorThumbnailCancelled when `cancelled` reports true first.
    void acquire(const std::function<bool()> &cancelled);
    void release();
    int active() const;

  private:
    int m_limit;
    int m_active = 0;
    quint64 m_nextTicket = 0;
    QVector<quint64> m_order;
    QVector<quint64> m_granted;
    mutable std::mutex m_mutex;
    std::condition_variable m_changed;
};

// One exclusively leased decoder configured for a size and tolerance. It is
// only called by one thread at a time. `interrupted` is polled while decoding;
// once it reports true the decoder throws and is never reused.
class EditorThumbnailFrameDecoder {
  public:
    virtual ~EditorThumbnailFrameDecoder() = default;
    virtual QImage image(double assetTime, const std::function<bool()> &interrupted) = 0;
};
using EditorThumbnailDecoderFactory = std::function<std::unique_ptr<EditorThumbnailFrameDecoder>(
    const QString &path, QSize maximumSize, double tolerance)>;

// Two active decodes, up to two idle decoders reused by matching size and
// tolerance, a per-source generation that discards older requests and an LRU
// picture cache keyed by 1/600 s asset time.
class EditorMediaThumbnailDecoder {
  public:
    explicit EditorMediaThumbnailDecoder(
        EditorThumbnailDecoderFactory factory, int cacheLimit = 12,
        std::optional<std::chrono::milliseconds> requestTimeout = std::nullopt);
    ~EditorMediaThumbnailDecoder();
    // Blocks the calling worker. Throws EditorThumbnailCancelled or the
    // decoder's std::exception.
    QImage image(const QString &source, quint64 generation, double assetTime,
                 QSizeF maximumSize, double tolerance = 0,
                 const std::function<bool()> &cancelled = {});
    void invalidate();
    void waitForIdle();
    void invalidateAndWait();
    int idleDecoderCount() const;
    int cachedImageCount() const;

  private:
    struct CacheKey {
        qint64 timeValue;
        int width, height;
        qint64 toleranceValue;
        bool operator==(const CacheKey &) const = default;
    };
    friend size_t qHash(const CacheKey &key, size_t seed) {
        return qHashMulti(seed, key.timeValue, key.width, key.height, key.toleranceValue);
    }
    struct Lease {
        std::unique_ptr<EditorThumbnailFrameDecoder> decoder;
        std::atomic_bool cancelled = false;
    };
    struct IdleDecoder {
        int width, height;
        qint64 toleranceValue;
        std::shared_ptr<Lease> lease;
    };
    std::optional<QImage> cachedImage(const CacheKey &);
    void cancelInFlightRequests();

    EditorThumbnailDecoderFactory m_factory;
    int m_cacheLimit;
    std::optional<std::chrono::milliseconds> m_timeout;
    EditorThumbnailPermits m_permits{2};
    mutable std::mutex m_mutex;
    std::condition_variable m_drained;
    int m_activeCalls = 0;
    std::optional<quint64> m_sourceGeneration;
    QVector<IdleDecoder> m_idle;
    QHash<quint64, std::shared_ptr<Lease>> m_inFlight;
    quint64 m_nextRequest = 0;
    QHash<CacheKey, QImage> m_cache;
    QVector<CacheKey> m_cacheOrder;
};
} // namespace dogsc
