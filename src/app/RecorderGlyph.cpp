#include "RecorderGlyph.h"
#include <QPainter>
#include <QTransform>
namespace dogsc {
namespace {
const QStringList allKinds{
    "modeDisplay", "modeWindow", "modeArea", "microphone", "microphoneOff", "video", "videoOff",
    "speaker", "speakerOff", "ellipsis", "chevronUpDown", "chevronDown", "chevronRight", "bookmark",
    "pause", "play", "note", "folder", "power", "tray", "restart", "quality", "textSmaller",
    "textLarger", "close", "pencil", "eye", "wand", "mirror", "warning", "trash", "check",
    "hideFiles", "hideTaskbar", "stop", "link"};

QPainterPath rounded(double x, double y, double w, double h, double r) {
    QPainterPath p;
    p.addRoundedRect(QRectF(x, y, w, h), r, r);
    return p;
}

void line(QPainterPath &p, double x1, double y1, double x2, double y2) {
    p.moveTo(x1, y1);
    p.lineTo(x2, y2);
}

// Four open corners of a viewfinder (CaptureViewfinder).
QPainterPath viewfinder(double inset, double arm, double radius) {
    QPainterPath p;
    const QRectF r(inset, inset, 18 - 2 * inset, 18 - 2 * inset);
    const struct {
        QPointF corner;
        double dx, dy;
    } corners[] = {{r.topLeft(), 1, 1}, {r.topRight(), -1, 1}, {r.bottomRight(), -1, -1},
                   {r.bottomLeft(), 1, -1}};
    for (const auto &c : corners) {
        p.moveTo(c.corner.x(), c.corner.y() + arm * c.dy);
        p.lineTo(c.corner.x(), c.corner.y() + radius * c.dy);
        p.quadTo(c.corner, QPointF(c.corner.x() + radius * c.dx, c.corner.y()));
        p.lineTo(c.corner.x() + arm * c.dx, c.corner.y());
    }
    return p;
}

QPainterPath microphoneBody() {
    QPainterPath p = rounded(6.2, 1.5, 5.6, 9.6, 2.8);
    return p;
}

QPainterPath microphoneStand() {
    QPainterPath p;
    p.moveTo(3.6, 8.4);
    p.cubicTo(3.6, 11.6, 6, 13.6, 9, 13.6);
    p.cubicTo(12, 13.6, 14.4, 11.6, 14.4, 8.4);
    line(p, 9, 13.6, 9, 16.4);
    line(p, 6.4, 16.4, 11.6, 16.4);
    return p;
}

QPainterPath speakerBody() {
    QPainterPath p;
    p.moveTo(2, 6.6);
    p.lineTo(5, 6.6);
    p.lineTo(9, 3.2);
    p.lineTo(9, 14.8);
    p.lineTo(5, 11.4);
    p.lineTo(2, 11.4);
    p.closeSubpath();
    return p;
}

QPainterPath slash() {
    QPainterPath p;
    line(p, 2.4, 2.4, 15.6, 15.6);
    return p;
}

QPainterPath textGlyph(double scale) {
    // A capital A of the given height, centred on the grid.
    QPainterPath p;
    const double h = 12 * scale, w = 9 * scale, top = 9 - h / 2, left = 9 - w / 2;
    p.moveTo(left, top + h);
    p.lineTo(9, top);
    p.lineTo(left + w, top + h);
    line(p, left + w * 0.24, top + h * 0.66, left + w * 0.76, top + h * 0.66);
    return p;
}
} // namespace

RecorderGlyph::RecorderGlyph(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    connect(this, &RecorderGlyph::changed, this, [this] { update(); });
}

void RecorderGlyph::setKind(const QString &kind) {
    if (std::exchange(m_kind, kind) != kind)
        emit changed();
}

void RecorderGlyph::setColor(const QColor &color) {
    if (std::exchange(m_color, color) != color)
        emit changed();
}

QStringList RecorderGlyph::kinds() {
    return allKinds;
}

RecorderGlyph::Shape RecorderGlyph::shape(const QString &k) {
    Shape s;
    QPainterPath &p = s.stroke;
    QPainterPath &f = s.fill;
    if (k == "modeDisplay") {
        p = rounded(1.5, 2.5, 15, 10, 2.4);
        line(p, 6, 15.6, 12, 15.6);
        s.strokeUnits = 18.0 / 11;
    } else if (k == "modeWindow") {
        p = rounded(1.5, 3, 15, 12, 2.6);
        line(p, 4.6, 6.2, 7.4, 6.2);
        s.strokeUnits = 18.0 / 11;
    } else if (k == "modeArea") {
        p = viewfinder(2, 4.4, 2.4);
        s.strokeUnits = 18.0 / 11;
    } else if (k == "microphone" || k == "microphoneOff") {
        f = microphoneBody();
        p = microphoneStand();
        if (k == "microphoneOff")
            p.addPath(slash());
    } else if (k == "video" || k == "videoOff") {
        f = rounded(1.5, 4.5, 10.5, 9, 2.2);
        QPainterPath lens;
        lens.moveTo(12.8, 7.6);
        lens.lineTo(16.5, 5.4);
        lens.lineTo(16.5, 12.6);
        lens.lineTo(12.8, 10.4);
        lens.closeSubpath();
        f.addPath(lens);
        if (k == "videoOff")
            p = slash();
    } else if (k == "speaker" || k == "speakerOff") {
        f = speakerBody();
        if (k == "speaker") {
            p.moveTo(11.4, 6.4);
            p.quadTo(12.8, 9, 11.4, 11.6);
            p.moveTo(13.6, 4.2);
            p.quadTo(16.4, 9, 13.6, 13.8);
        } else {
            line(p, 11.6, 6.6, 16, 11.4);
            line(p, 16, 6.6, 11.6, 11.4);
        }
    } else if (k == "ellipsis") {
        for (double x : {4.0, 9.0, 14.0})
            f.addEllipse(QPointF(x, 9), 1.45, 1.45);
    } else if (k == "chevronUpDown") {
        p.moveTo(5.5, 7);
        p.lineTo(9, 3.5);
        p.lineTo(12.5, 7);
        p.moveTo(5.5, 11);
        p.lineTo(9, 14.5);
        p.lineTo(12.5, 11);
        s.strokeUnits = 2.2;
    } else if (k == "chevronDown") {
        p.moveTo(4.5, 6.8);
        p.lineTo(9, 11.3);
        p.lineTo(13.5, 6.8);
        s.strokeUnits = 2.2;
    } else if (k == "chevronRight") {
        p.moveTo(6.8, 4.5);
        p.lineTo(11.3, 9);
        p.lineTo(6.8, 13.5);
        s.strokeUnits = 2.2;
    } else if (k == "bookmark") {
        f.moveTo(4.5, 3);
        f.quadTo(4.5, 1.8, 5.7, 1.8);
        f.lineTo(12.3, 1.8);
        f.quadTo(13.5, 1.8, 13.5, 3);
        f.lineTo(13.5, 16.2);
        f.lineTo(9, 12.6);
        f.lineTo(4.5, 16.2);
        f.closeSubpath();
    } else if (k == "pause") {
        f = rounded(4, 2.5, 3.4, 13, 1.1);
        f.addPath(rounded(10.6, 2.5, 3.4, 13, 1.1));
    } else if (k == "play") {
        f.moveTo(5, 2.6);
        f.lineTo(15, 9);
        f.lineTo(5, 15.4);
        f.closeSubpath();
    } else if (k == "stop") {
        f = rounded(3.5, 3.5, 11, 11, 2.5);
    } else if (k == "note") {
        p = rounded(2.5, 1.5, 13, 15, 2.6);
        line(p, 5.6, 6, 12.4, 6);
        line(p, 5.6, 9, 12.4, 9);
        line(p, 5.6, 12, 9.8, 12);
    } else if (k == "folder") {
        f.moveTo(1.5, 4.6);
        f.quadTo(1.5, 2.8, 3.3, 2.8);
        f.lineTo(6.8, 2.8);
        f.lineTo(8.4, 4.6);
        f.lineTo(14.7, 4.6);
        f.quadTo(16.5, 4.6, 16.5, 6.4);
        f.lineTo(16.5, 13.4);
        f.quadTo(16.5, 15.2, 14.7, 15.2);
        f.lineTo(3.3, 15.2);
        f.quadTo(1.5, 15.2, 1.5, 13.4);
        f.closeSubpath();
    } else if (k == "power") {
        p.arcMoveTo(QRectF(2.5, 3, 13, 13), 60);
        p.arcTo(QRectF(2.5, 3, 13, 13), 60, -300);
        line(p, 9, 1.8, 9, 8.6);
    } else if (k == "tray") {
        p.moveTo(1.8, 10);
        p.lineTo(4.4, 3);
        p.lineTo(13.6, 3);
        p.lineTo(16.2, 10);
        p.lineTo(16.2, 15);
        p.lineTo(1.8, 15);
        p.closeSubpath();
        p.moveTo(1.8, 10);
        p.lineTo(6, 10);
        p.lineTo(7, 12);
        p.lineTo(11, 12);
        p.lineTo(12, 10);
        p.lineTo(16.2, 10);
    } else if (k == "restart") {
        p.arcMoveTo(QRectF(2.5, 2.5, 13, 13), 120);
        p.arcTo(QRectF(2.5, 2.5, 13, 13), 120, 270);
        p.moveTo(2.4, 2.4);
        p.lineTo(2.9, 6.6);
        p.lineTo(7, 6);
    } else if (k == "quality") {
        p = rounded(1.5, 3.5, 15, 10.5, 2.2);
        line(p, 6, 16.2, 12, 16.2);
        f.moveTo(9, 5.6);
        f.lineTo(10, 7.8);
        f.lineTo(12.2, 8.8);
        f.lineTo(10, 9.8);
        f.lineTo(9, 12);
        f.lineTo(8, 9.8);
        f.lineTo(5.8, 8.8);
        f.lineTo(8, 7.8);
        f.closeSubpath();
    } else if (k == "textSmaller") {
        p = textGlyph(0.75);
    } else if (k == "textLarger") {
        p = textGlyph(1.15);
    } else if (k == "close") {
        line(p, 4, 4, 14, 14);
        line(p, 14, 4, 4, 14);
        s.strokeUnits = 2;
    } else if (k == "pencil") {
        p.moveTo(3, 15);
        p.lineTo(3.6, 11.8);
        p.lineTo(12.2, 3.2);
        p.lineTo(14.8, 5.8);
        p.lineTo(6.2, 14.4);
        p.closeSubpath();
        line(p, 10.6, 4.8, 13.2, 7.4);
    } else if (k == "eye") {
        p.moveTo(1.5, 9);
        p.cubicTo(4, 4.2, 14, 4.2, 16.5, 9);
        p.cubicTo(14, 13.8, 4, 13.8, 1.5, 9);
        f.addEllipse(QPointF(9, 9), 2.4, 2.4);
    } else if (k == "wand") {
        line(p, 3, 15, 11.5, 6.5);
        f.moveTo(13.5, 1.5);
        f.lineTo(14.3, 3.7);
        f.lineTo(16.5, 4.5);
        f.lineTo(14.3, 5.3);
        f.lineTo(13.5, 7.5);
        f.lineTo(12.7, 5.3);
        f.lineTo(10.5, 4.5);
        f.lineTo(12.7, 3.7);
        f.closeSubpath();
    } else if (k == "mirror") {
        line(p, 2, 9, 16, 9);
        p.moveTo(5, 6);
        p.lineTo(2, 9);
        p.lineTo(5, 12);
        p.moveTo(13, 6);
        p.lineTo(16, 9);
        p.lineTo(13, 12);
        s.strokeUnits = 1.8;
    } else if (k == "link") {
        // Two chain links on the diagonal.
        QTransform t;
        t.translate(9, 9);
        t.rotate(-45);
        p.addPath(t.map(rounded(-7.5, -2.6, 8.5, 5.2, 2.6)));
        p.addPath(t.map(rounded(-1, -2.6, 8.5, 5.2, 2.6)));
        s.strokeUnits = 1.6;
    } else if (k == "warning") {
        f.moveTo(9, 1.8);
        f.lineTo(17, 15.6);
        f.lineTo(1, 15.6);
        f.closeSubpath();
    } else if (k == "trash") {
        line(p, 2.5, 4.5, 15.5, 4.5);
        p.moveTo(6.5, 4.5);
        p.lineTo(7, 2.2);
        p.lineTo(11, 2.2);
        p.lineTo(11.5, 4.5);
        p.moveTo(4, 4.5);
        p.lineTo(5, 16);
        p.lineTo(13, 16);
        p.lineTo(14, 4.5);
    } else if (k == "check") {
        p.moveTo(3.5, 9.5);
        p.lineTo(7.3, 13.3);
        p.lineTo(14.5, 4.8);
        s.strokeUnits = 2.2;
    } else if (k == "hideFiles") {
        p = rounded(1.5, 2.5, 15, 11, 2.2);
        line(p, 1.5, 5.4, 16.5, 5.4);
        f = rounded(4, 7.5, 2.6, 2.6, 0.6);
        f.addPath(rounded(8, 7.5, 2.6, 2.6, 0.6));
        line(p, 5, 15.8, 13, 15.8);
    } else if (k == "hideTaskbar") {
        p = rounded(1.5, 2.5, 15, 13, 2.2);
        f = rounded(3.5, 11.5, 11, 2, 1);
    }
    return s;
}

void RecorderGlyph::paint(QPainter *painter) {
    const auto glyph = shape(m_kind);
    if ((glyph.stroke.isEmpty() && glyph.fill.isEmpty()) || width() <= 0 || height() <= 0)
        return;
    painter->setRenderHint(QPainter::Antialiasing);
    const double size = std::min(width(), height());
    painter->translate((width() - size) / 2, (height() - size) / 2);
    painter->scale(size / 18, size / 18);
    if (!glyph.fill.isEmpty())
        painter->fillPath(glyph.fill, m_color);
    if (!glyph.stroke.isEmpty()) {
        painter->setPen(QPen(m_color, glyph.strokeUnits, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(glyph.stroke);
    }
}
} // namespace dogsc
