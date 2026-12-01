// Interactive visual inspector widgets: EditorZoomEnvelopeItem
// (ports EditorZoomEnvelope.swift). Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "EditorVisualWidgets.h"
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace dogsc {
namespace {
constexpr double kMaxScale = 6.0;
constexpr double kPadLeft = 10.0;
constexpr double kPadRight = 10.0;
constexpr double kPadTop = 14.0;
constexpr double kPadBottom = 22.0;

double cubicEaseInOut(double t) {
    const double u = std::clamp(t, 0.0, 1.0);
    return u < 0.5 ? 4.0 * u * u * u : 1.0 - std::pow(-2.0 * u + 2.0, 3.0) / 2.0;
}
} // namespace

EditorZoomEnvelopeItem::EditorZoomEnvelopeItem(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
}

void EditorZoomEnvelopeItem::setZoomScale(double v) {
    if (std::abs(v - m_scale) < 1e-6) return;
    m_scale = std::clamp(v, 1.0, kMaxScale);
    emit changed();
    update();
}
void EditorZoomEnvelopeItem::setDuration(double v) {
    if (std::abs(v - m_duration) < 1e-6) return;
    m_duration = std::max(v, 0.01);
    emit changed();
    update();
}
void EditorZoomEnvelopeItem::setEnterDuration(double v) {
    if (std::abs(v - m_enterDuration) < 1e-6) return;
    m_enterDuration = std::max(v, 0.0);
    emit changed();
    update();
}
void EditorZoomEnvelopeItem::setExitDuration(double v) {
    if (std::abs(v - m_exitDuration) < 1e-6) return;
    m_exitDuration = std::max(v, 0.0);
    emit changed();
    update();
}
void EditorZoomEnvelopeItem::setStartTime(double v) {
    if (std::abs(v - m_startTime) < 1e-6) return;
    m_startTime = v;
    emit changed();
    update();
}
void EditorZoomEnvelopeItem::setPlaybackTime(double v) {
    if (std::abs(v - m_playbackTime) < 1e-4) return;
    m_playbackTime = v;
    emit changed();
    update();
}
void EditorZoomEnvelopeItem::setAccentColor(const QColor &c) {
    if (c == m_accentColor) return;
    m_accentColor = c;
    emit changed();
    update();
}
void EditorZoomEnvelopeItem::setSurfaceColor(const QColor &c) {
    if (c == m_surfaceColor) return;
    m_surfaceColor = c;
    emit changed();
    update();
}
void EditorZoomEnvelopeItem::setChromeColor(const QColor &c) {
    if (c == m_chromeColor) return;
    m_chromeColor = c;
    emit changed();
    update();
}
void EditorZoomEnvelopeItem::setTextColor(const QColor &c) {
    if (c == m_textColor) return;
    m_textColor = c;
    emit changed();
    update();
}

QRectF EditorZoomEnvelopeItem::plotRect() const {
    return QRectF(kPadLeft, kPadTop, std::max(width() - kPadLeft - kPadRight, 1.0),
                  std::max(height() - kPadTop - kPadBottom, 1.0));
}

double EditorZoomEnvelopeItem::xForTime(double t, const QRectF &plot, double total) const {
    return plot.left() + std::clamp(t / std::max(total, 0.001), 0.0, 1.0) * plot.width();
}

double EditorZoomEnvelopeItem::yForMag(double m, const QRectF &plot) const {
    const double clamped = std::clamp(m, 0.9, kMaxScale + 0.3);
    return plot.bottom() - (std::log(clamped) / std::log(kMaxScale)) * plot.height();
}

double EditorZoomEnvelopeItem::timeForX(double x, double totalDuration) const {
    const auto plot = plotRect();
    return ((x - plot.left()) / std::max(plot.width(), 1.0)) * std::max(totalDuration, 0.001);
}

double EditorZoomEnvelopeItem::magnificationForY(double y) const {
    const auto plot = plotRect();
    const double norm = std::clamp((plot.bottom() - y) / std::max(plot.height(), 1.0), 0.0, 1.0);
    return std::clamp(std::exp(norm * std::log(kMaxScale)), 1.05, kMaxScale);
}

double EditorZoomEnvelopeItem::sampleMag(double relT) const {
    const double enter = std::min(m_enterDuration, m_duration);
    if (relT <= 0.0)
        return 1.0;
    if (enter > 1e-4 && relT < enter)
        return 1.0 + (m_scale - 1.0) * cubicEaseInOut(relT / enter);
    if (relT <= m_duration)
        return m_scale;
    if (m_exitDuration > 1e-4 && relT < m_duration + m_exitDuration)
        return m_scale + (1.0 - m_scale) * cubicEaseInOut((relT - m_duration) / m_exitDuration);
    return 1.0;
}

QString EditorZoomEnvelopeItem::hitTestNode(double x, double y) const {
    const auto plot = plotRect();
    const double total = std::max(m_duration + m_exitDuration, 0.001);
    const double enter = std::min(m_enterDuration, m_duration);
    struct NodePt {
        const char *name;
        QPointF pt;
    };
    QVector<NodePt> nodes = {
        {"enterEnd", {xForTime(enter, plot, total), yForMag(sampleMag(enter), plot)}},
        {"holdEnd", {xForTime(m_duration, plot, total), yForMag(sampleMag(m_duration), plot)}},
    };
    if (m_exitDuration > 0.001) {
        nodes.append(
            {"exitEnd", {xForTime(m_duration + m_exitDuration, plot, total), yForMag(1.0, plot)}});
    }
    QString best;
    double bestD = 26.0;
    for (const auto &n : nodes) {
        const double dist = std::hypot(n.pt.x() - x, n.pt.y() - y);
        if (dist <= bestD) {
            bestD = dist;
            best = QString::fromLatin1(n.name);
        }
    }
    return best;
}

void EditorZoomEnvelopeItem::paint(QPainter *p) {
    p->setRenderHint(QPainter::Antialiasing, true);
    const auto plot = plotRect();
    const double total = std::max(m_duration + m_exitDuration, 0.001);
    const double enter = std::min(m_enterDuration, m_duration);

    // Horizontal log-scale rules (1x, 2x, 3x, 4x, 6x).
    QFont labelFont(QStringLiteral("Consolas"));
    labelFont.setPointSizeF(7.5);
    p->setFont(labelFont);
    const double levels[] = {1.0, 2.0, 3.0, 4.0, 6.0};
    for (int i = 0; i < 5; ++i) {
        const double y = yForMag(levels[i], plot);
        QColor ruleCol = m_chromeColor;
        ruleCol.setAlphaF(i == 0 ? 0.18 : 0.08);
        QPen rulePen(ruleCol, 0.75);
        if (i > 0) rulePen.setStyle(Qt::DashLine);
        p->setPen(rulePen);
        p->drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        p->setPen(m_textColor);
        p->drawText(QRectF(plot.right() - 26, y - 12, 24, 12), Qt::AlignRight | Qt::AlignBottom,
                    QString::number(int(levels[i])) + QStringLiteral("×"));
    }

    // Curve path + flat wash fill.
    const int steps = std::max(int(plot.width() / 3.0), 32);
    QPainterPath curve;
    for (int i = 0; i <= steps; ++i) {
        const double relT = (double(i) / double(steps)) * total;
        const QPointF pt(xForTime(relT, plot, total), yForMag(sampleMag(relT), plot));
        if (i == 0) curve.moveTo(pt);
        else curve.lineTo(pt);
    }
    QPainterPath area = curve;
    area.lineTo(plot.right(), plot.bottom());
    area.lineTo(plot.left(), plot.bottom());
    area.closeSubpath();
    QColor fillCol = m_accentColor;
    fillCol.setAlphaF(0.14f);
    p->fillPath(area, fillCol);
    p->setPen(QPen(m_accentColor, 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p->drawPath(curve);

    // Playhead marker if within this zoom clip's span.
    const double relPlay = m_playbackTime - m_startTime;
    if (relPlay >= 0.0 && relPlay <= total) {
        const QPointF dot(xForTime(relPlay, plot, total), yForMag(sampleMag(relPlay), plot));
        QColor phCol = m_accentColor;
        phCol.setAlphaF(0.55f);
        p->setPen(QPen(phCol, 1.0, Qt::DashLine));
        p->drawLine(QPointF(dot.x(), plot.top() - 4), QPointF(dot.x(), plot.bottom()));
        p->setBrush(Qt::white);
        p->setPen(QPen(m_accentColor, 2.2));
        p->drawEllipse(dot, 4.5, 4.5);
    }

    // Draggable control nodes (enterEnd, holdEnd, exitEnd).
    QVector<QPointF> nodes = {
        {xForTime(enter, plot, total), yForMag(sampleMag(enter), plot)},
        {xForTime(m_duration, plot, total), yForMag(sampleMag(m_duration), plot)},
    };
    if (m_exitDuration > 0.001)
        nodes.append({xForTime(m_duration + m_exitDuration, plot, total), yForMag(1.0, plot)});
    for (const auto &pt : nodes) {
        p->setBrush(m_surfaceColor);
        p->setPen(QPen(m_accentColor, 2.6));
        p->drawEllipse(pt, 5.5, 5.5);
    }

    // Bottom phase labels (进入 / 保持 / 退出).
    struct Span { const char *label; double x0; double x1; };
    const Span spans[] = {
        {"进入", xForTime(0, plot, total), xForTime(enter, plot, total)},
        {"保持", xForTime(enter, plot, total), xForTime(m_duration, plot, total)},
        {"退出", xForTime(m_duration, plot, total), xForTime(m_duration + m_exitDuration, plot, total)},
    };
    p->setPen(m_textColor);
    for (const auto &sp : spans) {
        if (sp.x1 - sp.x0 > 26.0) {
            p->drawText(QRectF(sp.x0, plot.bottom() + 4, sp.x1 - sp.x0, 16), Qt::AlignCenter,
                        QString::fromUtf8(sp.label));
        }
    }
}

} // namespace dogsc
