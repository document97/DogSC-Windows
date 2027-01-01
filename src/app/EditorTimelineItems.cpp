#include "EditorTimelineItems.h"
#include "EditorPresentation.h"
#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>
namespace dogsc {

// MARK: - TimelineRulerItem

TimelineRulerItem::TimelineRulerItem(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::NoButton);
    setAntialiasing(true);
}

void TimelineRulerItem::setDuration(double v) {
    if (std::abs(m_duration - v) < 1e-6) return;
    m_duration = v; update(); emit changed();
}
void TimelineRulerItem::setVisibleStart(double v) {
    if (std::abs(m_visibleStart - v) < 0.5) return;
    m_visibleStart = v; update(); emit changed();
}
void TimelineRulerItem::setVisibleEnd(double v) {
    if (std::abs(m_visibleEnd - v) < 0.5) return;
    m_visibleEnd = v; update(); emit changed();
}
void TimelineRulerItem::setTickColor(const QColor &c) {
    if (m_tickColor == c) return;
    m_tickColor = c; update(); emit changed();
}
void TimelineRulerItem::setTextColor(const QColor &c) {
    if (m_textColor == c) return;
    m_textColor = c; update(); emit changed();
}
void TimelineRulerItem::setMarkers(const QVariantList &m) {
    m_markers = m; update(); emit changed();
}

void TimelineRulerItem::paint(QPainter *painter) {
    const double w = width(), h = height();
    if (w <= 0.0 || h <= 0.0 || m_duration <= 0.0)
        return;
    painter->setRenderHint(QPainter::Antialiasing, true);
    QFont font(QStringLiteral("Consolas"));
    font.setPixelSize(10);
    painter->setFont(font);

    const auto layers = EditorTimelineRuler::scaleLayers(m_duration, w, 128.0);
    if (!layers.isEmpty()) {
        // Render only the single dominant scale layer so adjacent 1/2/5 steps (e.g. 20s vs 50s)
        // never crossfade colliding labels like 00:40.00 / 00:50.00 / 01:00.00.
        const auto &dominant =
            (layers.size() >= 2 && layers[1].opacity > layers[0].opacity) ? layers[1] : layers[0];
        const auto ticks = EditorTimelineRuler::visibleTicks(
            dominant.majorStep, m_duration, w, m_visibleStart, m_visibleEnd);
        const QFontMetricsF fm(font);
        double lastLabelRight = -1e9;
        for (const auto &tick : ticks) {
            const double x = std::clamp(tick.time / m_duration, 0.0, 1.0) * w;
            QColor tc = m_tickColor;
            tc.setAlphaF(float(tc.alphaF() * (tick.isMajor ? 1.0 : 0.55)));
            painter->setPen(QPen(tc, 1.0));
            const double tickH = tick.isMajor ? 9.0 : 5.0;
            painter->drawLine(QPointF(x, h - tickH), QPointF(x, h));
            if (tick.isMajor) {
                const QString label = EditorTransportFormat::timestamp(tick.time);
                const double labelW = fm.horizontalAdvance(label);
                const double labelX = x + 4.0;
                if (labelX >= lastLabelRight + 10.0 && labelX + labelW <= w + 24.0) {
                    painter->setPen(m_textColor);
                    painter->drawText(QRectF(labelX, 2.0, labelW + 6.0, h - 10.0),
                                      Qt::AlignLeft | Qt::AlignVCenter, label);
                    lastLabelRight = labelX + labelW;
                }
            }
        }
    }

    // Recording bookmark notches along the bottom of the ruler.
    if (!m_markers.isEmpty()) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor::fromRgbF(0.65f, 0.47f, 0.22f));
        for (const auto &v : m_markers) {
            const double t = v.toMap().value(QStringLiteral("outputTime")).toDouble();
            const double x = std::clamp(t / m_duration, 0.0, 1.0) * w;
            QPainterPath notch;
            const double left = x - 4.0, top = h - 11.0;
            notch.moveTo(left + 1, top);
            notch.lineTo(left + 7, top);
            notch.lineTo(left + 8, top + 1);
            notch.lineTo(left + 8, top + 7);
            notch.lineTo(x, top + 10);
            notch.lineTo(left, top + 7);
            notch.lineTo(left, top + 1);
            notch.closeSubpath();
            painter->drawPath(notch);
        }
    }
}

// MARK: - TimelineWaveformItem

TimelineWaveformItem::TimelineWaveformItem(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::NoButton);
    setAntialiasing(true);
}

void TimelineWaveformItem::setController(QObject *c) {
    auto *ctrl = qobject_cast<EditorTimelineController *>(c);
    if (m_controller == ctrl) return;
    m_controller = ctrl; update(); emit changed();
}
void TimelineWaveformItem::setOutputStart(double v) {
    if (std::abs(m_outputStart - v) < 1e-6) return;
    m_outputStart = v; update(); emit changed();
}
void TimelineWaveformItem::setOutputDuration(double v) {
    if (std::abs(m_outputDuration - v) < 1e-6) return;
    m_outputDuration = v; update(); emit changed();
}
void TimelineWaveformItem::setExpansion(double v) {
    if (std::abs(m_expansion - v) < 1e-4) return;
    m_expansion = v; update(); emit changed();
}
void TimelineWaveformItem::setWaveColor(const QColor &c) {
    if (m_waveColor == c) return;
    m_waveColor = c; update(); emit changed();
}
void TimelineWaveformItem::setRevision(int r) {
    if (m_revision == r) return;
    m_revision = r; update(); emit changed();
}

void TimelineWaveformItem::paint(QPainter *painter) {
    if (!m_controller || width() <= 0.0 || height() <= 0.0 || m_outputDuration <= 0.0)
        return;
    auto samples =
        m_controller->sampleMergedWaveform(width(), m_outputStart, m_outputDuration);
    if (!samples.isEmpty()) {
        m_fallbackSamples = samples;
    } else if (!m_fallbackSamples.isEmpty()) {
        samples = m_fallbackSamples;
    } else {
        return;
    }
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);
    painter->setBrush(m_waveColor);
    painter->drawPath(waveformEnvelopePath(samples, m_expansion, boundingRect()));
}

// MARK: - TimelineFilmstripItem

TimelineFilmstripItem::TimelineFilmstripItem(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::NoButton);
    setAntialiasing(false);
    connect(this, &QQuickItem::widthChanged, this, &TimelineFilmstripItem::scheduleDecode);
    connect(this, &QQuickItem::heightChanged, this, &TimelineFilmstripItem::scheduleDecode);
}

void TimelineFilmstripItem::setController(QObject *c) {
    auto *ctrl = qobject_cast<EditorTimelineController *>(c);
    if (m_controller == ctrl) return;
    m_controller = ctrl; scheduleDecode(); update(); emit changed();
}
void TimelineFilmstripItem::setSourceStart(double v) {
    if (std::abs(m_sourceStart - v) < 1e-6) return;
    m_sourceStart = v; scheduleDecode(); update(); emit changed();
}
void TimelineFilmstripItem::setSourceDuration(double v) {
    if (std::abs(m_sourceDuration - v) < 1e-6) return;
    m_sourceDuration = v; scheduleDecode(); update(); emit changed();
}
void TimelineFilmstripItem::setVisibleLower(double v) {
    if (std::abs(m_visibleLower - v) < 16.0) return;
    m_visibleLower = v; scheduleDecode(); update(); emit changed();
}
void TimelineFilmstripItem::setVisibleUpper(double v) {
    if (std::abs(m_visibleUpper - v) < 16.0) return;
    m_visibleUpper = v; scheduleDecode(); update(); emit changed();
}
void TimelineFilmstripItem::setRevision(int r) {
    if (m_revision == r) return;
    m_revision = r; scheduleDecode(); update(); emit changed();
}

void TimelineFilmstripItem::scheduleDecode() {
    if (m_controller && width() > 1.0 && height() > 1.0 && m_sourceDuration > 0.0)
        m_controller->requestFilmstripTiles(m_sourceStart, m_sourceDuration, {width(), height()},
                                            m_visibleLower, m_visibleUpper);
}

void TimelineFilmstripItem::paint(QPainter *painter) {
    if (!m_controller || width() <= 0.0 || height() <= 0.0 || m_sourceDuration <= 0.0)
        return;
    const auto tiles = TimelineFilmstrip::visibleTiles(
        {width(), height()}, m_sourceStart, m_sourceDuration, m_visibleLower, m_visibleUpper,
        m_controller->sourceDisplaySize());
    if (tiles.isEmpty())
        return;
    const auto liveFrames = m_controller->filmstripFrames(m_sourceStart, m_sourceDuration);
    for (auto it = liveFrames.cbegin(); it != liveFrames.cend(); ++it) {
        if (!it.value().isNull())
            m_fallbackFrames.insert(it.key(), it.value());
    }
    // Keep fallback cache bounded while preserving nearby decoded frames across zoom/reorder.
    if (m_fallbackFrames.size() > 96 && !liveFrames.isEmpty()) {
        m_fallbackFrames.clear();
        for (auto it = liveFrames.cbegin(); it != liveFrames.cend(); ++it) {
            if (!it.value().isNull())
                m_fallbackFrames.insert(it.key(), it.value());
        }
    }
    const auto &frames = liveFrames.isEmpty() ? m_fallbackFrames : liveFrames;
    const auto keys = frames.keys();
    const auto fallbackKeys = m_fallbackFrames.keys();
    const double tileSpan =
        (tiles.size() >= 2) ? std::abs(tiles[1].sample.timeValue - tiles[0].sample.timeValue)
                            : m_sourceDuration;
    const double maxLiveDelta = std::max(tileSpan * 0.65, 0.25);
    const double maxFallbackDelta = std::max(tileSpan * 1.25, 0.5);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
    for (const auto &tile : tiles) {
        const QRectF target(tile.origin, 0.0, tile.width + 0.5, height());
        auto nearest = TimelineFilmstrip::nearestTime(tile.sample.timeValue, keys);
        const QImage *imgPtr = nullptr;
        if (nearest && std::abs(*nearest - tile.sample.timeValue) <= maxLiveDelta) {
            if (auto it = frames.constFind(*nearest); it != frames.cend() && !it.value().isNull())
                imgPtr = &it.value();
        }
        if (!imgPtr) {
            if (auto fb = TimelineFilmstrip::nearestTime(tile.sample.timeValue, fallbackKeys);
                fb && std::abs(*fb - tile.sample.timeValue) <= maxFallbackDelta) {
                if (auto it = m_fallbackFrames.constFind(*fb);
                    it != m_fallbackFrames.cend() && !it.value().isNull()) {
                    imgPtr = &it.value();
                }
            }
        }
        if (!imgPtr) {
            painter->fillRect(target, QColor(28, 30, 34));
            continue;
        }
        const double imgAspect =
            imgPtr->height() > 0 ? double(imgPtr->width()) / double(imgPtr->height()) : 1.0;
        const double expectedWidth = height() * imgAspect;
        if (expectedWidth > 1.0 && target.width() < expectedWidth - 1.0) {
            const double cropFraction = std::clamp(target.width() / expectedWidth, 0.01, 1.0);
            const QRectF src(0.0, 0.0, imgPtr->width() * cropFraction, imgPtr->height());
            painter->drawImage(target, *imgPtr, src);
        } else {
            painter->drawImage(target, *imgPtr);
        }
    }
}

// MARK: - TimelineOverviewItem

TimelineOverviewItem::TimelineOverviewItem(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::NoButton);
    setAntialiasing(true);
}

void TimelineOverviewItem::setDuration(double v) {
    if (std::abs(m_duration - v) < 1e-6) return;
    m_duration = v; update(); emit changed();
}
void TimelineOverviewItem::setOutputTime(double v) {
    if (std::abs(m_outputTime - v) < 1e-4) return;
    m_outputTime = v; update(); emit changed();
}
void TimelineOverviewItem::setViewportStart(double v) {
    if (std::abs(m_viewportStart - v) < 1e-4) return;
    m_viewportStart = v; update(); emit changed();
}
void TimelineOverviewItem::setViewportWidth(double v) {
    if (std::abs(m_viewportWidth - v) < 1e-4) return;
    m_viewportWidth = v; update(); emit changed();
}
void TimelineOverviewItem::setMarkers(const QVariantList &m) {
    m_markers = m; update(); emit changed();
}
void TimelineOverviewItem::setTrackColor(const QColor &c) {
    if (m_trackColor == c) return;
    m_trackColor = c; update(); emit changed();
}
void TimelineOverviewItem::setViewportFill(const QColor &c) {
    if (m_viewportFill == c) return;
    m_viewportFill = c; update(); emit changed();
}
void TimelineOverviewItem::setViewportBorder(const QColor &c) {
    if (m_viewportBorder == c) return;
    m_viewportBorder = c; update(); emit changed();
}
void TimelineOverviewItem::setPlayheadColor(const QColor &c) {
    if (m_playheadColor == c) return;
    m_playheadColor = c; update(); emit changed();
}

void TimelineOverviewItem::paint(QPainter *painter) {
    const double w = width(), h = height();
    if (w <= 2.0 || h <= 2.0)
        return;
    painter->setRenderHint(QPainter::Antialiasing, true);
    const QRectF track(0.0, std::max((h - 4.0) / 2.0, 0.0), w, 4.0);
    painter->setPen(Qt::NoPen);
    painter->setBrush(m_trackColor);
    painter->drawRoundedRect(track, 2.0, 2.0);

    // Colored effect markers along the overview track.
    for (const auto &v : m_markers) {
        const auto m = v.toMap();
        const double s = std::clamp(m.value(QStringLiteral("start")).toDouble(), 0.0, 1.0);
        const double e = std::clamp(m.value(QStringLiteral("end")).toDouble(), s, 1.0);
        const QString role = m.value(QStringLiteral("role")).toString();
        QColor col = QColor(0xB5, 0xE6, 0x55);
        if (role == QLatin1String("screenMotion")) col = QColor(0xF7, 0xC5, 0x48);
        else if (role == QLatin1String("cameraMotion")) col = QColor(0xFF, 0x8A, 0x5C);
        else if (role == QLatin1String("overlay")) col = QColor(0x45, 0xCB, 0xB8);
        painter->setBrush(col);
        painter->drawRoundedRect(QRectF(track.x() + track.width() * s, track.y(),
                                        std::max(track.width() * (e - s), 2.0), track.height()),
                                 1.0, 1.0);
    }

    // Viewport indicator.
    const double vpW = std::clamp(track.width() * m_viewportWidth, 8.0, track.width());
    const double vpX = std::clamp(track.x() + track.width() * m_viewportStart, track.x(),
                                  track.right() - vpW);
    painter->setBrush(m_viewportFill);
    painter->setPen(QPen(m_viewportBorder, 1.0));
    painter->drawRoundedRect(QRectF(vpX, track.y() - 2.0, vpW, track.height() + 4.0), 2.5, 2.5);

    // Red playhead line.
    if (m_duration > 0.0) {
        const double frac = std::clamp(m_outputTime / m_duration, 0.0, 1.0);
        const double px = track.x() + track.width() * frac;
        painter->setPen(Qt::NoPen);
        painter->setBrush(m_playheadColor);
        painter->drawRoundedRect(QRectF(px - 0.75, std::max(track.y() - 3.0, 0.0), 1.5,
                                        track.height() + 6.0),
                                 1.0, 1.0);
    }
}

} // namespace dogsc
