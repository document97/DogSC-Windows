#include "TimelinePresentation.h"
namespace dogsc {
TimelineRange visibleTimelineDocumentRange(double width, std::optional<CompositionRect> native,
                                           TimelineRange fallback) {
    width = std::max(std::isfinite(width) ? width : 0, 1.0);
    auto range = fallback;
    if (native && std::isfinite(native->x) && std::isfinite(native->maxX()) && native->width > 1 &&
        native->height > 0)
        range = {native->x, native->maxX()};
    const double lower = std::clamp(range.lower, 0.0, width);
    return {lower, std::clamp(range.upper, lower, width)};
}
TimelineRange bufferedTimelineDocumentRange(double width, TimelineRange visible, double guard) {
    width = std::max(std::isfinite(width) ? width : 0, 1.0);
    const double lower = std::clamp(visible.lower, 0.0, width),
                 upper = std::clamp(visible.upper, lower, width);
    const double measured = upper - lower;
    const double viewport = measured > 1 ? measured : std::min(width, 1200.0);
    const double bucket = std::max(viewport / 2, guard);
    const double windowBucket = std::max(std::floor(lower / bucket) - 1, 0.0);
    const double origin = windowBucket * bucket,
                 end = std::min(std::max(origin + bucket * 4, upper), width);
    return {origin, std::max(end, std::min(origin + 1, width))};
}
TimelineRange bufferedTimelineTimeRange(double width, double duration, TimelineRange visible,
                                        double guard) {
    if (!std::isfinite(duration) || duration <= 0)
        return {};
    width = std::max(std::isfinite(width) ? width : 0, 1.0);
    const auto range = bufferedTimelineDocumentRange(width, visible, guard);
    return {duration * range.lower / width, duration * range.upper / width};
}
TimelineRange timelineClipInteractionRange(double origin, double width, TimelineRange document) {
    width = std::max(width, 0.0);
    const double lower = std::clamp(document.lower - origin, 0.0, width);
    return {lower, std::clamp(document.upper - origin, lower, width)};
}
CompositionRect timelineClipWaveformBand(CompositionRect rect) {
    const double height = std::max(rect.height - 6, 0.0) * .26;
    return {rect.x, rect.maxY() - 3 - height, rect.width, height};
}
double clampedTimelineZoom(double zoom) {
    return std::clamp(std::isfinite(zoom) ? zoom : 1, 1.0, 4096.0);
}
double timelineWheelTargetZoom(double zoom, double delta) {
    return clampedTimelineZoom(zoom * std::pow(1.24, delta));
}
TimelineRange bufferedWaveformRange(double width, TimelineRange visible, double guard,
                                    double spacing) {
    width = std::max(std::isfinite(width) ? width : 0, 1.0);
    const auto buffered = bufferedTimelineDocumentRange(width, visible, guard);
    spacing = std::max(spacing, 1.0);
    const double origin = std::max(std::floor(buffered.lower / spacing) * spacing, 0.0);
    const double end = std::min(std::ceil(buffered.upper / spacing) * spacing, width);
    return {origin, std::max(end, origin + 1)};
}
TimelineWaveformWindow timelineWaveformWindow(double width, double duration, TimelineRange visible,
                                              double guard, double spacing) {
    width = std::max(std::isfinite(width) ? width : 0, 1.0);
    duration = std::max(std::isfinite(duration) ? duration : 0, .001);
    const auto buffered = bufferedWaveformRange(width, visible, guard, spacing);
    const double windowWidth = std::max(buffered.upper - buffered.lower, 1.0);
    return {buffered.lower, windowWidth, duration * buffered.lower / width,
            duration * windowWidth / width};
}
double timelineWaveformPeak(const QVector<double> &samples, MediaTimeRange range,
                            const TimelineMediaPlan &plan, double outputTime) {
    const auto source = plan.sourceTime(outputTime);
    if (samples.isEmpty() || !source || *source < range.start || *source >= range.end())
        return 0;
    const double progress = (*source - range.start) / range.duration;
    const auto index =
        std::clamp(qsizetype(progress * double(samples.size())), qsizetype(0), samples.size() - 1);
    return samples[index];
}
double timelineWaveformDisplayGain(const QVector<double> &samples) {
    std::array<qsizetype, 256> histogram{};
    qsizetype audible = 0;
    for (auto sample : samples)
        if (std::isfinite(sample) && sample >= .03) {
            ++histogram[std::min(size_t(std::min(sample, 1.0) * 255), size_t(255))];
            ++audible;
        }
    if (audible == 0)
        return 1;
    const auto target = std::max(qsizetype(double(audible) * .9), qsizetype(1));
    qsizetype accumulated = 0;
    for (size_t i = 0; i < histogram.size(); ++i) {
        accumulated += histogram[i];
        if (accumulated >= target)
            return std::clamp(.9 / std::max(double(i) / 255, .03), 1.0, 12.0);
    }
    return 1;
}
double timelineWaveformVolumeGain(double time, const QVector<TimelineWaveformGainRange> &ranges) {
    qsizetype lower = 0, upper = ranges.size();
    while (lower < upper) {
        const auto middle = lower + (upper - lower) / 2;
        if (ranges[middle].endTime <= time)
            lower = middle + 1;
        else
            upper = middle;
    }
    if (lower >= ranges.size() || time < ranges[lower].startTime)
        return 0;
    return ranges[lower].gain;
}
TimelineZoomInputCoalescer::TimelineZoomInputCoalescer(std::function<int()> displayRate,
                                                       QObject *parent)
    : QObject(parent), m_timer(this), m_displayRate(std::move(displayRate)) {
    m_timer.setSingleShot(true);
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QChronoTimer::timeout, this, &TimelineZoomInputCoalescer::flush);
}
void TimelineZoomInputCoalescer::scheduleFlush() {
    if (m_timer.isActive())
        return;
    const int rate = std::max(m_displayRate ? m_displayRate() : 60, 1);
    m_timer.setInterval(std::chrono::nanoseconds(1000000000LL / rate));
    m_timer.start();
}
void TimelineZoomInputCoalescer::enqueueWheel(double zoom, double delta,
                                              std::optional<double> pointer, Apply apply) {
    m_target = timelineWheelTargetZoom(m_target.value_or(zoom), delta);
    m_pointer = pointer;
    m_apply = std::move(apply);
    scheduleFlush();
}
void TimelineZoomInputCoalescer::enqueueTarget(double zoom, std::optional<double> pointer,
                                               Apply apply) {
    m_target = clampedTimelineZoom(zoom);
    m_pointer = pointer;
    m_apply = std::move(apply);
    scheduleFlush();
}
void TimelineZoomInputCoalescer::flush() {
    m_timer.stop();
    const auto target = m_target, pointer = m_pointer;
    auto apply = std::move(m_apply);
    m_target.reset();
    m_pointer.reset();
    m_apply = {};
    if (target && apply)
        apply(*target, pointer);
}
void TimelineZoomInputCoalescer::cancel() {
    m_timer.stop();
    m_target.reset();
    m_pointer.reset();
    m_apply = {};
}
} // namespace dogsc
