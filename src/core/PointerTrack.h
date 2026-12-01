// Translated from RecorderCore/PointerTrack.swift. Copyright (c) 2026 神烦老狗. MIT.
#pragma once
#include "BoundedCache.h"
#include "ProjectStyle.h"
#include "Timeline.h"
#include <functional>
#include <memory>
#include <tuple>
namespace dogsc {
struct PointerClickPhase {
    bool operator==(const PointerClickPhase &) const = default;
    double progress = 0, elapsed = 0, duration = 0;
    QString kind;
};
struct PointerSample {
    QPointF location;
    bool isClicking = false;
    std::optional<PointerClickPhase> clickPhase;
    double rotationRadians = 0;
    QString recordedCursorAssetId;
};
struct PointerTrackEvaluation {
    std::optional<QPointF> position;
    std::optional<PointerSample> cursor;
};
class PointerTrack {
  public:
    explicit PointerTrack(QVector<PointerEvent> events);
    const QVector<PointerEvent> &events() const {
        return m_events;
    }
    PointerTrackEvaluation evaluation(double time, const MotionStyle &motion = {},
                                      const CursorStyle &style = {}) const;
    std::optional<QPointF> samplePosition(double time, const MotionStyle &motion = {}) const;
    void prewarmCursorSpring(
        const MotionStyle &motion,
        const std::function<bool()> &cancelled = [] { return false; }) const;
    size_t cachedSpringVariantCount() const {
        return m_cache->count();
    }
    QVector<PointerEvent> eventsInRange(double start, double end) const;

  private:
    struct SpringSample {
        double time;
        QPointF location;
    };
    using SpringKey = std::tuple<double, double, double>;
    QVector<PointerEvent> m_events;
    std::shared_ptr<BoundedCache<SpringKey, QVector<SpringSample>>> m_cache;
    qsizetype firstIndex(double time, bool inclusive) const;
    static bool continuous(const PointerEvent &lower, const PointerEvent &upper);
    QPointF tangent(qsizetype index) const;
    QPointF interpolatedLocation(qsizetype lower, qsizetype upper, double time,
                                 const MotionStyle &motion) const;
    std::optional<QPointF> resolvedLocation(double time, const MotionStyle &motion) const;
    std::optional<QPointF> springLocation(double time, const MotionStyle &motion) const;
    std::optional<QVector<SpringSample>>
    makeSpringSamples(const MotionStyle &motion, const std::function<bool()> &cancelled) const;
    std::optional<QVector<SpringSample>> anchorClicks(const QVector<SpringSample> &samples,
                                                      const std::function<bool()> &cancelled) const;
    double rotation(double time, QPointF location, const MotionStyle &motion,
                    double strength) const;
};
} // namespace dogsc
