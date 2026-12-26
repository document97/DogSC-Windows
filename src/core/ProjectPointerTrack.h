// RecorderCore/ProjectPointerTrack.swift. Copyright (c) 2026 神烦老狗. MIT.
#pragma once
#include "KeyboardHints.h"
#include "PointerTrack.h"
#include "Zoom.h"
namespace dogsc {
struct ProjectPointerTrackSegment {
    QString id;
    MediaTimeRange outputRange;
    PointerTrack track;
    std::optional<double> firstClickTime;
    std::optional<double> lastClickTime;
    bool startsAfterSourceDiscontinuity = false;
};
class ProjectPointerTrack {
  public:
    ProjectPointerTrack(const TimelineMap &map, QVector<PointerEvent> sourceEvents);
    const QVector<ProjectPointerTrackSegment> &segments() const {
        return m_segments;
    }
    const QVector<KeyboardMarker> &keyboardMarkers() const {
        return m_keyboardMarkers;
    }
    const QVector<PointerGroup> &mappedGroups() const {
        return m_mappedGroups;
    }
    void prewarmCursorSpring(
        const MotionStyle &motion,
        const std::function<bool()> &cancelled = [] { return false; }) const;
    PointerTrackEvaluation evaluation(double time, const MotionStyle &motion = {},
                                      const CursorStyle &style = {},
                                      std::optional<ZoomClip> automaticEntry = std::nullopt) const;
    bool automaticEntryStartsAfterCut(const ZoomClip &clip) const;
    CompositionPoint automaticCameraFocus(double time, const ZoomClip &clip,
                                          const MotionStyle &motion = {}) const;
    size_t cachedCameraVariantCount() const {
        return m_cache->count();
    }

  private:
    struct CameraSample {
        double time;
        CompositionPoint focus;
    };
    using CameraKey = std::tuple<QString, double, double, double, double, double, double, double,
                                 int, double, double, double>;
    QVector<ProjectPointerTrackSegment> m_segments;
    QVector<PointerGroup> m_mappedGroups;
    QVector<KeyboardMarker> m_keyboardMarkers;
    QVector<double> m_activity;
    std::shared_ptr<BoundedCache<CameraKey, QVector<CameraSample>>> m_cache;
    std::optional<qsizetype> segmentIndex(double time) const;
    std::optional<QPointF> cutBridge(double time, qsizetype index, const MotionStyle &motion,
                                     const CursorStyle &style) const;
    CompositionPoint automaticEntryFocus(const ZoomClip &clip, CompositionPoint fallback) const;
    QVector<CameraSample> makeCameraSamples(const ZoomClip &clip, CompositionPoint base,
                                            const MotionStyle &motion) const;
    QVector<PointerEvent> events(double start, double end) const;
};
} // namespace dogsc
