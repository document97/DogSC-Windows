// Selective timeline clip / range pre-render cache manager (green indicator bar
// below the ruler). Export always uses full authored export settings and never
// downgrades to preview cache.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once

#include "core/RecorderProject.h"
#include "export/PreparedVideoCache.h"
#include <QString>
#include <QVector>
#include <mutex>

namespace dogsc {

struct TimelinePreRenderRange {
    double startTime = 0.0;
    double endTime = 0.0;
    QString fingerprint;
    bool ready = false;
    double progress = 0.0;

    bool operator==(const TimelinePreRenderRange &) const = default;
    double duration() const { return std::max(0.0, endTime - startTime); }
    bool contains(double outputTime) const {
        return outputTime >= startTime - 1e-6 && outputTime <= endTime + 1e-6;
    }
};

class TimelinePreviewCache {
  public:
    explicit TimelinePreviewCache(const QString &cacheRootDir = PreparedVideoCache::defaultCacheDirectory());

    static QString computeRangeFingerprint(const RecorderProject &project, double startTime,
                                           double endTime);

    void beginRange(double startTime, double endTime, const QString &fingerprint,
                    double progress = 0.0);
    void updateRangeProgress(double startTime, double endTime, double progress);
    void markRangeReady(double startTime, double endTime, const QString &fingerprint,
                        const QString &projectTag = QString());

    // Removes any range whose visual slice fingerprint no longer matches `project`.
    int invalidateStaleRanges(const RecorderProject &project);
    // Removes any range whose fingerprint does not equal `currentTimelineDigest`.
    int invalidateStaleRanges(const QString &currentTimelineDigest);

    QVector<TimelinePreRenderRange> rangesForProject() const;
    bool hasReadyFrameAt(double outputTime) const;
    bool hasInProgressRange() const;
    void clear();

  private:
    void sortAndCoalesceLocked();

    mutable std::mutex m_mutex;
    QString m_cacheRootDir;
    QVector<TimelinePreRenderRange> m_ranges;
};

} // namespace dogsc
