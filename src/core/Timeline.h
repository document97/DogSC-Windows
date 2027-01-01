// Adapted from DogSC RecorderCore, Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "MediaRotation.h"
#include <QHash>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <optional>
#include <stdexcept>

namespace dogsc {
inline constexpr const char *kPrimaryRecordingSourceId = "00000000-0000-0000-0000-000000000001";

struct Segment {
    QString id;
    double sourceStart = 0;
    double sourceDuration = 0;
    double playbackRate = 1;
    // Empty means the project's primary recording (kPrimaryRecordingSourceId).
    QString sourceId;
    // Non-empty when this primary-track segment plays an external media file.
    QString mediaPath;
    QString mediaName;
    double mediaFileDuration = 0;
    // True when this primary-track segment holds a single frozen frame at sourceStart
    // for sourceDuration / playbackRate output seconds.
    bool isFreezeFrame = false;
    // Optional clip-local 90-degree rotation + straightening (-45..+45 deg).
    std::optional<MediaRotation> mediaRotation;
    QString resolvedSourceId() const {
        return sourceId.isEmpty() ? QString::fromLatin1(kPrimaryRecordingSourceId) : sourceId;
    }
    bool isExternalMedia() const {
        return !mediaPath.isEmpty();
    }
    bool operator==(const Segment &) const = default;
};
struct ResolvedSegment : Segment {
    double outputStart = 0;
    double sourceEnd() const {
        return sourceStart + sourceDuration;
    }
    double outputDuration() const {
        return sourceDuration / playbackRate;
    }
    double outputEnd() const {
        return outputStart + outputDuration();
    }
};
struct PointerEvent {
    double time = 0;
    QPointF location;
    QString kind = "move";
    QString cursorAsset;
    QStringList modifiers;
    // Populated only for `kind == "key_shortcut"`. Strictly empty for `"key_typing"`.
    QString keyboardShortcut;
    bool operator==(const PointerEvent &) const = default;
};
struct PointerGroup {
    QString segmentId;
    double outputStart = 0, outputDuration = 0;
    QVector<PointerEvent> events;
};
class TimelineMap {
  public:
    // Empty optional denotes full recording; an explicitly empty sequence is invalid.
    TimelineMap(double sourceDuration, std::optional<QVector<Segment>> sequence = std::nullopt);
    TimelineMap(const QHash<QString, double> &sourceDurations,
                std::optional<QVector<Segment>> sequence = std::nullopt);
    const QVector<ResolvedSegment> &segments() const {
        return m_segments;
    }
    double duration() const;
    std::optional<ResolvedSegment> segmentAt(double outputTime) const;
    std::optional<double> sourceTime(double outputTime) const;
    std::optional<double> outputTime(double sourceTime) const;
    QVector<PointerGroup> mapPointerEvents(QVector<PointerEvent> source) const;

  private:
    QVector<ResolvedSegment> m_segments;
};
struct FrameTimestamp {
    qint64 index, value;
    int timescale = 90000;
};
class OutputFrameSchedule {
  public:
    OutputFrameSchedule(double duration, int fps);
    qint64 count() const {
        return m_count;
    }
    int timescale() const {
        return m_timescale;
    }
    qint64 frameTicks() const {
        return m_ticks;
    }
    std::optional<FrameTimestamp> frame(qint64 index) const;

  private:
    qint64 m_count = 0, m_ticks = 0;
    int m_timescale = 90000;
};
struct SyncAnchor {
    bool operator==(const SyncAnchor &) const = default;
    double sourceTime = 0, offset = 0;
    QString id;
};
std::optional<double> inferAuxiliaryRate(double sourceStart, double sourceEnd,
                                         double placementStart, double primaryDuration);
} // namespace dogsc
