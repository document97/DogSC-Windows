#include "export/TimelinePreviewCache.h"
#include <algorithm>
#include <cmath>

namespace dogsc {

TimelinePreviewCache::TimelinePreviewCache(const QString &cacheRootDir)
    : m_cacheRootDir(cacheRootDir.isEmpty() ? PreparedVideoCache::defaultCacheDirectory()
                                            : cacheRootDir) {}

QString TimelinePreviewCache::computeRangeFingerprint(const RecorderProject &project,
                                                      double startTime, double endTime) {
    const double s = std::isfinite(startTime) ? std::max(0.0, startTime) : 0.0;
    const double e = std::isfinite(endTime) ? std::max(s, endTime) : s;
    PreparedVideoSpan span;
    span.start = s;
    span.duration = std::max(e - s, 1e-3);
    span.firstFrame = int(std::llround(s * 30.0));
    span.frameCount = std::max(1, int(std::llround(span.duration * 30.0)));
    return PreparedVideoCache::computeProjectSpanDigest(project, span);
}

void TimelinePreviewCache::beginRange(double startTime, double endTime, const QString &fingerprint,
                                      double progress) {
    if (!std::isfinite(startTime) || !std::isfinite(endTime))
        return;
    const double s = std::max(0.0, std::min(startTime, endTime));
    const double e = std::max(s, std::max(startTime, endTime));
    if (e - s <= 1e-3)
        return;
    std::lock_guard lock(m_mutex);
    for (auto &r : m_ranges) {
        if (std::abs(r.startTime - s) < 1e-3 && std::abs(r.endTime - e) < 1e-3) {
            r.fingerprint = fingerprint;
            r.ready = false;
            r.progress = std::clamp(progress, 0.0, 0.99);
            return;
        }
    }
    TimelinePreRenderRange range;
    range.startTime = s;
    range.endTime = e;
    range.fingerprint = fingerprint;
    range.ready = false;
    range.progress = std::clamp(progress, 0.0, 0.99);
    m_ranges.push_back(std::move(range));
    sortAndCoalesceLocked();
}

void TimelinePreviewCache::updateRangeProgress(double startTime, double endTime, double progress) {
    if (!std::isfinite(startTime) || !std::isfinite(endTime))
        return;
    const double s = std::max(0.0, std::min(startTime, endTime));
    const double e = std::max(s, std::max(startTime, endTime));
    std::lock_guard lock(m_mutex);
    for (auto &r : m_ranges) {
        if (std::abs(r.startTime - s) < 1e-3 && std::abs(r.endTime - e) < 1e-3 && !r.ready) {
            r.progress = std::clamp(progress, 0.0, 1.0);
            return;
        }
    }
}

void TimelinePreviewCache::markRangeReady(double startTime, double endTime,
                                          const QString &fingerprint,
                                          const QString & /*projectTag*/) {
    if (!std::isfinite(startTime) || !std::isfinite(endTime))
        return;
    const double s = std::max(0.0, std::min(startTime, endTime));
    const double e = std::max(s, std::max(startTime, endTime));
    if (e - s <= 1e-3)
        return;
    std::lock_guard lock(m_mutex);
    bool updated = false;
    for (auto &r : m_ranges) {
        if (std::abs(r.startTime - s) < 1e-3 && std::abs(r.endTime - e) < 1e-3) {
            r.fingerprint = fingerprint;
            r.ready = true;
            r.progress = 1.0;
            updated = true;
            break;
        }
    }
    if (!updated) {
        TimelinePreRenderRange range;
        range.startTime = s;
        range.endTime = e;
        range.fingerprint = fingerprint;
        range.ready = true;
        range.progress = 1.0;
        m_ranges.push_back(std::move(range));
    }
    sortAndCoalesceLocked();
}

int TimelinePreviewCache::invalidateStaleRanges(const RecorderProject &project) {
    std::lock_guard lock(m_mutex);
    QVector<TimelinePreRenderRange> kept;
    kept.reserve(m_ranges.size());
    int removed = 0;
    for (const auto &r : m_ranges) {
        const QString currentFp = computeRangeFingerprint(project, r.startTime, r.endTime);
        if (!r.fingerprint.isEmpty() && r.fingerprint == currentFp) {
            kept.push_back(r);
        } else {
            ++removed;
        }
    }
    m_ranges = std::move(kept);
    return removed;
}

int TimelinePreviewCache::invalidateStaleRanges(const QString &currentTimelineDigest) {
    std::lock_guard lock(m_mutex);
    QVector<TimelinePreRenderRange> kept;
    kept.reserve(m_ranges.size());
    int removed = 0;
    for (const auto &r : m_ranges) {
        if (!currentTimelineDigest.isEmpty() && r.fingerprint == currentTimelineDigest) {
            kept.push_back(r);
        } else {
            ++removed;
        }
    }
    m_ranges = std::move(kept);
    return removed;
}

QVector<TimelinePreRenderRange> TimelinePreviewCache::rangesForProject() const {
    std::lock_guard lock(m_mutex);
    return m_ranges;
}

bool TimelinePreviewCache::hasReadyFrameAt(double outputTime) const {
    if (!std::isfinite(outputTime) || outputTime < 0.0)
        return false;
    std::lock_guard lock(m_mutex);
    for (const auto &r : m_ranges) {
        if (r.ready && r.contains(outputTime))
            return true;
    }
    return false;
}

bool TimelinePreviewCache::hasInProgressRange() const {
    std::lock_guard lock(m_mutex);
    for (const auto &r : m_ranges) {
        if (!r.ready)
            return true;
    }
    return false;
}

void TimelinePreviewCache::clear() {
    std::lock_guard lock(m_mutex);
    m_ranges.clear();
}

void TimelinePreviewCache::sortAndCoalesceLocked() {
    std::sort(m_ranges.begin(), m_ranges.end(),
              [](const TimelinePreRenderRange &a, const TimelinePreRenderRange &b) {
                  if (std::abs(a.startTime - b.startTime) > 1e-6)
                      return a.startTime < b.startTime;
                  return a.endTime < b.endTime;
              });
    QVector<TimelinePreRenderRange> merged;
    merged.reserve(m_ranges.size());
    for (const auto &r : m_ranges) {
        if (!merged.isEmpty()) {
            auto &back = merged.back();
            if (back.ready && r.ready && back.fingerprint == r.fingerprint &&
                r.startTime <= back.endTime + 0.05) {
                back.endTime = std::max(back.endTime, r.endTime);
                continue;
            }
        }
        merged.push_back(r);
    }
    m_ranges = std::move(merged);
}

} // namespace dogsc
