// EditorTimelineView.swift: viewport presentation; EditorTimelineClipGeometry.swift;
// EditorTimelineLayout.swift: controls layout; EditorTimelineInteraction.swift: zoom policy.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "core/Geometry.h"
#include "core/MediaTimeline.h"
#include <QChronoTimer>
#include <QSizeF>
#include <QVector>
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
namespace dogsc {
struct TimelineRange {
    double lower = 0, upper = 0;
    bool operator==(const TimelineRange &) const = default;
};
struct TimelineIndexRange {
    qsizetype lower = 0, upper = 0; // Half-open index range; time ranges are closed.
    bool operator==(const TimelineIndexRange &) const = default;
};
TimelineRange visibleTimelineDocumentRange(double width,
                                           std::optional<CompositionRect> nativeViewport,
                                           TimelineRange fallback);
TimelineRange bufferedTimelineDocumentRange(double width, TimelineRange visible,
                                            double minimumGuardBand = 160);
TimelineRange bufferedTimelineTimeRange(double width, double duration, TimelineRange visible,
                                        double minimumGuardBand = 160);
template <class Element, class Start, class End>
QVector<qsizetype> visibleTimelineIntervalIndices(const QVector<Element> &elements,
                                                  TimelineRange range, Start startTime, End endTime,
                                                  QVector<qsizetype> retained = {}) {
    qsizetype lower = 0, upper = elements.size();
    while (lower < upper) {
        const auto middle = lower + (upper - lower) / 2;
        if (endTime(elements[middle]) < range.lower)
            lower = middle + 1;
        else
            upper = middle;
    }
    const auto first = lower;
    upper = elements.size();
    while (lower < upper) {
        const auto middle = lower + (upper - lower) / 2;
        if (startTime(elements[middle]) <= range.upper)
            lower = middle + 1;
        else
            upper = middle;
    }
    const auto last = lower;
    retained.removeIf([&](qsizetype index) { return index < 0 || index >= elements.size(); });
    std::sort(retained.begin(), retained.end());
    retained.erase(std::unique(retained.begin(), retained.end()), retained.end());
    QVector<qsizetype> result;
    result.reserve(last - first + retained.size());
    for (auto index : retained)
        if (index < first)
            result.push_back(index);
    for (auto index = first; index < last; ++index)
        result.push_back(index);
    for (auto index : retained)
        if (index >= last)
            result.push_back(index);
    return result;
}
template <class Element, class Time>
TimelineIndexRange visibleTimelinePointIndices(const QVector<Element> &elements,
                                               TimelineRange range, Time time) {
    qsizetype lower = 0, upper = elements.size();
    while (lower < upper) {
        const auto middle = lower + (upper - lower) / 2;
        if (time(elements[middle]) < range.lower)
            lower = middle + 1;
        else
            upper = middle;
    }
    const auto first = lower;
    upper = elements.size();
    while (lower < upper) {
        const auto middle = lower + (upper - lower) / 2;
        if (time(elements[middle]) <= range.upper)
            lower = middle + 1;
        else
            upper = middle;
    }
    return {first, lower};
}
TimelineRange timelineClipInteractionRange(double origin, double width, TimelineRange document);
CompositionRect timelineClipWaveformBand(CompositionRect rect);
double clampedTimelineZoom(double value);
double timelineWheelTargetZoom(double currentZoom, double deltaY);
struct TimelineWaveformWindow {
    double documentOriginX = 0, width = 0, outputStart = 0, outputDuration = 0;
    bool operator==(const TimelineWaveformWindow &) const = default;
};
TimelineRange bufferedWaveformRange(double width, TimelineRange visible,
                                    double minimumGuardBand = 160, double samplingSpacing = 2);
TimelineWaveformWindow timelineWaveformWindow(double width, double duration, TimelineRange visible,
                                              double minimumGuardBand = 160,
                                              double samplingSpacing = 2);
double timelineWaveformPeak(const QVector<double> &, MediaTimeRange sourceRange,
                            const TimelineMediaPlan &, double outputTime);
double timelineWaveformDisplayGain(const QVector<double> &);
struct TimelineWaveformGainRange {
    double startTime, endTime, gain;
    TimelineWaveformGainRange(double start, double end, double volume)
        : startTime(start), endTime(end),
          gain(std::clamp(std::isfinite(volume) ? volume : 0, 0.0, 1.0)) {}
    bool operator==(const TimelineWaveformGainRange &) const = default;
};
double timelineWaveformVolumeGain(double outputTime, const QVector<TimelineWaveformGainRange> &);
class TimelineZoomInputCoalescer : public QObject {
  public:
    using Apply = std::function<void(double targetZoom, std::optional<double> pointerViewportX)>;
    explicit TimelineZoomInputCoalescer(std::function<int()> displayRate = {},
                                        QObject *parent = nullptr);
    void enqueueWheel(double currentZoom, double deltaY, std::optional<double> pointerViewportX,
                      Apply);
    void enqueueTarget(double targetZoom, std::optional<double> pointerViewportX, Apply);
    void flush();
    void cancel();

  private:
    QChronoTimer m_timer;
    std::function<int()> m_displayRate;
    std::optional<double> m_target, m_pointer;
    Apply m_apply;
    void scheduleFlush();
};
} // namespace dogsc
