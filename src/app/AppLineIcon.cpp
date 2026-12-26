#include "AppLineIcon.h"
#include <QPainter>
#include <QTransform>
#include <cmath>
#include <numbers>
namespace dogsc {
namespace {
struct Pen {
    QPainterPath &p;
    void line(std::initializer_list<QPointF> points) {
        auto it = points.begin();
        if (it == points.end())
            return;
        p.moveTo(*it);
        for (++it; it != points.end(); ++it)
            p.lineTo(*it);
    }
    void circle(double x, double y, double r) {
        p.addEllipse(QPointF(x, y), r, r);
    }
    void rounded(double x, double y, double w, double h, double r) {
        p.addRoundedRect(QRectF(x, y, w, h), r, r);
    }
};
QPainterPath mirrored(const QPainterPath &q) {
    return QTransform(-1, 0, 0, 1, 18, 0).map(q);
}
const QStringList allKinds{
    "settings", "sliders", "record", "shield", "info", "appearance", "sun", "moon", "globe",
    "shapeCircle", "shapeRounded", "shapeWide", "bell", "speaker", "box", "download", "sparkle",
    "display", "window", "microphone", "cursor", "camera", "folder", "check", "checkCircle",
    "warning", "refresh", "code", "feedback", "cup", "external", "chevron", "person", "close",
    "arrowLeft", "scene", "opening", "zoom", "cursorMotion", "undo", "redo", "plus", "trash",
    "pencil", "share", "chevronDown", "layers", "play", "pause", "stop", "previousFrame",
    "nextFrame", "scissors", "minus", "waveform", "eye", "eyeOff", "fit", "grid", "crop", "layout",
    "film", "magnet", "clock", "cube", "link", "photoAdd", "paste", "expand", "aspect", "target",
    "move", "pin", "speed", "drop", "halfCircle", "bookmark", "swap", "speakerOff", "cameraOff",
    "search", "noSymbol", "chevronLeft", "chevronUp", "noFrame", "portrait", "arrowRight",
    "arrowUpLeft", "arrowDownRight", "deleteLeft", "deleteRight", "list", "presets", "keyboard"};
} // namespace

AppLineIcon::AppLineIcon(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    connect(this, &AppLineIcon::changed, this, [this] { update(); });
}
void AppLineIcon::setKind(const QString &kind) {
    if (std::exchange(m_kind, kind) != kind)
        emit changed();
}
void AppLineIcon::setColor(const QColor &color) {
    if (std::exchange(m_color, color) != color)
        emit changed();
}
double AppLineIcon::strokeWidth(double size) {
    return size >= 24 ? size / 14 : std::min(std::max(size / 12, 1.2), 1.55);
}
QStringList AppLineIcon::kinds() {
    return allKinds;
}
void AppLineIcon::paint(QPainter *painter) {
    const auto glyph = path(m_kind);
    if (glyph.isEmpty() || width() <= 0 || height() <= 0)
        return;
    painter->setRenderHint(QPainter::Antialiasing);
    const double size = std::min(width(), height());
    QPen pen(m_color, strokeWidth(size), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter->setPen(pen);
    painter->setBrush(Qt::NoBrush);
    painter->translate((width() - size) / 2, (height() - size) / 2);
    painter->scale(size / 18, size / 18);
    pen.setWidthF(strokeWidth(size) * 18 / size);
    painter->setPen(pen);
    painter->drawPath(glyph);
}

QPainterPath AppLineIcon::path(const QString &k) {
    QPainterPath p;
    Pen d{p};
    using P = QPointF;
    if (k == "settings") {
        for (int i = 0; i < 48; ++i) {
            const double angle = i * std::numbers::pi / 24 - std::numbers::pi / 2;
            const int m = i % 6;
            const double radius = (m == 0 || m == 1 || m == 4 || m == 5) ? 6 : 7.5;
            const P point(9 + std::cos(angle) * radius, 9 + std::sin(angle) * radius);
            i == 0 ? p.moveTo(point) : p.lineTo(point);
        }
        p.closeSubpath();
        d.circle(9, 9, 2.5);
    } else if (k == "sliders") {
        d.line({{2, 4}, {5, 4}}), d.circle(7, 4, 1.8), d.line({{9, 4}, {16, 4}});
        d.line({{2, 9}, {10, 9}}), d.circle(12, 9, 1.8), d.line({{14, 9}, {16, 9}});
        d.line({{2, 14}, {4, 14}}), d.circle(6, 14, 1.8), d.line({{8, 14}, {16, 14}});
    } else if (k == "record") {
        d.circle(9, 9, 7), d.circle(9, 9, 2.6);
    } else if (k == "shield") {
        p.moveTo(9, 1.5), p.lineTo(15, 4), p.lineTo(15, 9);
        p.quadTo(15, 14, 9, 16.5), p.quadTo(3, 14, 3, 9);
        p.lineTo(3, 4), p.closeSubpath();
        d.rounded(6.8, 8, 4.4, 4, .8);
        p.moveTo(7.5, 8), p.cubicTo(7.5, 4.5, 10.5, 4.5, 10.5, 8);
    } else if (k == "info") {
        d.circle(9, 9, 7), d.circle(9, 5, .35), d.line({{8, 8}, {9, 8}, {9, 13}});
        d.line({{7.7, 13}, {10.3, 13}});
    } else if (k == "shapeCircle") {
        d.circle(9, 9, 6.5);
    } else if (k == "shapeRounded") {
        d.rounded(2.5, 2.5, 13, 13, 4);
    } else if (k == "shapeWide") {
        d.rounded(1.5, 4.5, 15, 9, 2.5);
    } else if (k == "globe") {
        d.circle(9, 9, 7), p.addEllipse(QRectF(5.6, 2, 6.8, 14)), d.line({{2, 9}, {16, 9}});
    } else if (k == "appearance") {
        d.circle(9, 9, 6.7), d.line({{9, 2.3}, {9, 15.7}});
        d.line({{5, 4}, {5, 14}}), d.line({{7, 3}, {7, 15}});
    } else if (k == "sun") {
        d.circle(9, 9, 3.2);
        for (int i = 0; i < 8; ++i) {
            const double a = i * std::numbers::pi / 4;
            d.line({{9 + std::cos(a) * 5.5, 9 + std::sin(a) * 5.5},
                    {9 + std::cos(a) * 7.4, 9 + std::sin(a) * 7.4}});
        }
    } else if (k == "moon") {
        p.moveTo(11, 2), p.cubicTo(6, 7, 11, 13, 16, 11), p.cubicTo(10, 22, -5, 7, 11, 2);
    } else if (k == "bell") {
        p.moveTo(3, 12.5), p.quadTo(4.5, 11, 4.5, 8), p.cubicTo(4.5, .5, 13.5, .5, 13.5, 8);
        p.quadTo(13.5, 11, 15, 12.5), p.closeSubpath(), d.line({{9, 1.5}, {9, 2.5}});
        p.moveTo(7, 15), p.quadTo(9, 17, 11, 15);
    } else if (k == "speaker") {
        d.line({{2, 6}, {5, 6}, {9, 2.7}, {9, 15.3}, {5, 12}, {2, 12}, {2, 6}});
        p.moveTo(12, 6), p.quadTo(14.5, 9, 12, 12);
        p.moveTo(14.5, 3.5), p.quadTo(18.5, 9, 14.5, 14.5);
    } else if (k == "box") {
        d.line({{2.5, 5.3}, {9, 2}, {15.5, 5.3}, {15.5, 12.7}, {9, 16}, {2.5, 12.7}, {2.5, 5.3},
                {9, 9}, {15.5, 5.3}});
        d.line({{9, 9}, {9, 16}}), d.line({{5.8, 3.7}, {12, 7.2}});
    } else if (k == "download") {
        d.line({{9, 1.8}, {9, 11}}), d.line({{5.5, 7.5}, {9, 11}, {12.5, 7.5}});
        p.moveTo(3, 9), p.lineTo(3, 13.5), p.quadTo(3, 15.5, 5, 15.5), p.lineTo(13, 15.5);
        p.quadTo(15, 15.5, 15, 13.5), p.lineTo(15, 9);
    } else if (k == "sparkle") {
        d.line({{10.5, 4}, {12, 8.5}, {16, 10}, {12, 11.5}, {10.5, 16}, {9, 11.5}, {5, 10},
                {9, 8.5}, {10.5, 4}});
        d.line({{4, 1.8}, {4, 6.2}}), d.line({{1.8, 4}, {6.2, 4}});
    } else if (k == "display") {
        d.rounded(2, 2.5, 14, 10, 2), d.line({{9, 12.5}, {9, 15.5}}), d.line({{5.5, 15.5}, {12.5, 15.5}});
    } else if (k == "window") {
        d.rounded(2, 3, 14, 12, 2), d.line({{2, 6.5}, {16, 6.5}}), d.circle(4.5, 4.8, .2);
        d.circle(6.5, 4.8, .2);
    } else if (k == "microphone") {
        d.rounded(6.5, 1.5, 5, 10, 2.5);
        p.moveTo(4, 8), p.cubicTo(4, 16, 14, 16, 14, 8);
        d.line({{9, 14}, {9, 16.5}}), d.line({{6, 16.5}, {12, 16.5}});
    } else if (k == "cursor") {
        d.line({{3, 1.5}, {14, 9}, {9.5, 9.5}, {12, 15}, {9, 16.5}, {6.5, 11}, {3, 14}, {3, 1.5}});
    } else if (k == "camera") {
        d.rounded(1.5, 4.5, 10.5, 9, 2), d.line({{12, 7}, {16.5, 4.5}, {16.5, 13.5}, {12, 11}});
    } else if (k == "folder") {
        p.moveTo(2, 6), p.lineTo(2, 4), p.quadTo(2, 2.5, 4, 2.5), p.lineTo(7, 2.5);
        p.lineTo(9, 4.5), p.lineTo(14, 4.5), p.quadTo(16, 4.5, 16, 6.5), p.lineTo(16, 13.5);
        p.quadTo(16, 15.5, 14, 15.5), p.lineTo(4, 15.5), p.quadTo(2, 15.5, 2, 13.5);
        p.lineTo(2, 6), p.lineTo(12, 6);
    } else if (k == "check" || k == "checkCircle") {
        if (k == "checkCircle")
            d.circle(9, 9, 7);
        d.line({{5, 9}, {8, 12}, {13, 6}});
    } else if (k == "warning") {
        d.line({{9, 2}, {16.5, 15}, {1.5, 15}, {9, 2}}), d.line({{9, 6}, {9, 10}});
        d.circle(9, 12.5, .3);
    } else if (k == "refresh") {
        p.moveTo(3, 7), p.cubicTo(5, -.5, 13, 1, 14.5, 4.5), d.line({{14.5, 1.5}, {14.5, 5}, {11, 5}});
        p.moveTo(15, 11), p.cubicTo(13, 18.5, 5, 17, 3.5, 13.5);
        d.line({{3.5, 16.5}, {3.5, 13}, {7, 13}});
    } else if (k == "code") {
        d.line({{5, 4.5}, {1.5, 9}, {5, 13.5}}), d.line({{13, 4.5}, {16.5, 9}, {13, 13.5}});
        d.line({{10.5, 3}, {7.5, 15}});
    } else if (k == "feedback") {
        p.moveTo(5, 2.5), p.lineTo(13, 2.5), p.quadTo(16, 2.5, 16, 5.5), p.lineTo(16, 10);
        p.quadTo(16, 13, 13, 13), p.lineTo(8, 13), p.lineTo(4, 16), p.lineTo(4, 12.8);
        p.quadTo(2, 12.5, 2, 10), p.lineTo(2, 5.5), p.quadTo(2, 2.5, 5, 2.5);
        d.line({{5.5, 6.5}, {12.5, 6.5}}), d.line({{5.5, 9.5}, {10, 9.5}});
    } else if (k == "cup") {
        p.moveTo(3, 5), p.lineTo(12, 5), p.lineTo(12, 10), p.cubicTo(12, 16, 3, 16, 3, 10);
        p.closeSubpath();
        p.moveTo(12, 6), p.cubicTo(18, 4, 18, 12, 12, 11), d.line({{2, 16}, {14, 16}});
        d.line({{5, 1.5}, {5, 2.5}}), d.line({{9, 1.5}, {9, 2.5}});
    } else if (k == "external") {
        d.line({{4, 14}, {14, 4}}), d.line({{6, 4}, {14, 4}, {14, 12}});
    } else if (k == "chevron") {
        d.line({{6, 3.5}, {11.5, 9}, {6, 14.5}});
    } else if (k == "person") {
        d.circle(9, 6, 3), p.moveTo(2.5, 16), p.cubicTo(3, 10, 15, 10, 15.5, 16);
    } else if (k == "close") {
        d.line({{4.5, 4.5}, {13.5, 13.5}}), d.line({{13.5, 4.5}, {4.5, 13.5}});
    } else if (k == "arrowLeft") {
        d.line({{14.5, 9}, {3.5, 9}}), d.line({{8.5, 4}, {3.5, 9}, {8.5, 14}});
    } else if (k == "scene") {
        d.rounded(2, 3.5, 14, 11, 2.5);
        d.line({{4.8, 12}, {8, 8.6}, {10.4, 11}, {11.8, 9.6}, {13.6, 11.6}}), d.circle(12.2, 6.6, 1.1);
    } else if (k == "opening") {
        d.rounded(2, 3, 14, 12, 2.5), d.line({{7.6, 6.6}, {11.8, 9}, {7.6, 11.4}, {7.6, 6.6}});
    } else if (k == "zoom") {
        // Rounded corner brackets: a quarter circle of radius 1.6 at each corner.
        constexpr double r = 1.6, kappa = .5523;
        for (const auto [cx, cy, dx, dy] : {std::array{2.5, 2.5, 1.0, 1.0}, std::array{15.5, 2.5, -1.0, 1.0},
                                            std::array{15.5, 15.5, -1.0, -1.0},
                                            std::array{2.5, 15.5, 1.0, -1.0}}) {
            p.moveTo(cx, cy + 3.6 * dy), p.lineTo(cx, cy + r * dy);
            p.cubicTo(cx, cy + (r - kappa * r) * dy, cx + (r - kappa * r) * dx, cy, cx + r * dx, cy);
            p.lineTo(cx + 3.6 * dx, cy);
        }
        d.circle(9, 9, 2.4);
    } else if (k == "cursorMotion") {
        d.line({{7, 2.5}, {15.5, 8.2}, {11.9, 8.7}, {13.8, 13}, {11.6, 14}, {9.8, 9.8}, {7, 12.4}, {7, 2.5}});
        d.line({{1.8, 6.5}, {4, 6.5}}), d.line({{2.6, 10}, {4.4, 10}}), d.line({{1.8, 13.5}, {5, 13.5}});
    } else if (k == "undo" || k == "redo") {
        QPainterPath q;
        q.moveTo(7, 3.8), q.lineTo(3.8, 7), q.lineTo(7, 10.2);
        q.moveTo(3.8, 7), q.lineTo(11, 7), q.cubicTo(15.8, 7, 15.8, 14.2, 11, 14.2), q.lineTo(6.5, 14.2);
        p.addPath(k == "redo" ? mirrored(q) : q);
    } else if (k == "plus") {
        d.line({{9, 3.5}, {9, 14.5}}), d.line({{3.5, 9}, {14.5, 9}});
    } else if (k == "trash") {
        d.line({{2.5, 4.5}, {15.5, 4.5}}), d.line({{6.8, 4.5}, {7.4, 2.2}, {10.6, 2.2}, {11.2, 4.5}});
        d.line({{4, 4.5}, {4.9, 14.4}, {6.4, 15.8}, {11.6, 15.8}, {13.1, 14.4}, {14, 4.5}});
        d.line({{7.4, 7.6}, {7.6, 12.6}}), d.line({{10.6, 7.6}, {10.4, 12.6}});
    } else if (k == "pencil") {
        d.line({{3, 15}, {3.6, 11.6}, {12, 3.2}, {14.8, 6}, {6.4, 14.4}, {3, 15}});
        d.line({{10.4, 4.8}, {13.2, 7.6}});
    } else if (k == "share") {
        d.line({{9, 11}, {9, 2}}), d.line({{5.5, 5.5}, {9, 2}, {12.5, 5.5}});
        p.moveTo(5.5, 8.5), p.lineTo(4.5, 8.5), p.quadTo(3, 8.5, 3, 10), p.lineTo(3, 14);
        p.quadTo(3, 15.5, 4.5, 15.5), p.lineTo(13.5, 15.5), p.quadTo(15, 15.5, 15, 14);
        p.lineTo(15, 10), p.quadTo(15, 8.5, 13.5, 8.5), p.lineTo(12.5, 8.5);
    } else if (k == "chevronDown") {
        d.line({{4, 6.5}, {9, 11.5}, {14, 6.5}});
    } else if (k == "layers") {
        d.line({{9, 2.5}, {16, 6.5}, {9, 10.5}, {2, 6.5}, {9, 2.5}}), d.line({{2, 10.5}, {9, 14.5}, {16, 10.5}});
    } else if (k == "play") {
        d.line({{5.5, 3.5}, {14, 9}, {5.5, 14.5}, {5.5, 3.5}});
    } else if (k == "pause") {
        d.line({{6, 3.5}, {6, 14.5}}), d.line({{12, 3.5}, {12, 14.5}});
    } else if (k == "stop") {
        d.rounded(4, 4, 10, 10, 2);
    } else if (k == "previousFrame" || k == "nextFrame") {
        QPainterPath q;
        q.moveTo(3.5, 3.5), q.lineTo(3.5, 14.5), q.moveTo(14, 3.5), q.lineTo(6, 9), q.lineTo(14, 14.5);
        q.closeSubpath();
        p.addPath(k == "nextFrame" ? mirrored(q) : q);
    } else if (k == "scissors") {
        d.circle(4.5, 4.5, 2.3), d.circle(4.5, 13.5, 2.3);
        d.line({{6.3, 6}, {15, 14.5}}), d.line({{6.3, 12}, {15, 3.5}});
    } else if (k == "minus") {
        d.line({{3.5, 9}, {14.5, 9}});
    } else if (k == "waveform") {
        for (const auto [x, h] : {std::pair{2.0, 3.0}, {5.5, 8.0}, {9.0, 13.0}, {12.5, 7.0}, {16.0, 3.0}})
            d.line({{x, 9 - h / 2}, {x, 9 + h / 2}});
    } else if (k == "eye" || k == "eyeOff") {
        p.moveTo(1.5, 9), p.cubicTo(5, 2, 13, 2, 16.5, 9), p.cubicTo(13, 16, 5, 16, 1.5, 9);
        d.circle(9, 9, 2.3);
        if (k == "eyeOff")
            d.line({{3, 2.5}, {15, 15.5}});
    } else if (k == "fit") {
        d.line({{2.5, 3}, {2.5, 15}}), d.line({{15.5, 3}, {15.5, 15}});
        d.line({{5.5, 6}, {8.5, 9}, {5.5, 12}}), d.line({{12.5, 6}, {9.5, 9}, {12.5, 12}});
    } else if (k == "grid") {
        d.rounded(2.5, 2.5, 13, 13, 2);
        d.line({{7, 2.5}, {7, 15.5}}), d.line({{11, 2.5}, {11, 15.5}});
        d.line({{2.5, 7}, {15.5, 7}}), d.line({{2.5, 11}, {15.5, 11}});
    } else if (k == "crop") {
        d.line({{5, 2}, {5, 13}, {16, 13}}), d.line({{2, 5}, {13, 5}, {13, 16}});
    } else if (k == "layout") {
        d.rounded(2, 3, 14, 12, 2), d.rounded(5, 6, 8, 6, 1);
    } else if (k == "magnet") {
        p.moveTo(3.5, 2.5), p.lineTo(3.5, 9), p.cubicTo(3.5, 17, 14.5, 17, 14.5, 9), p.lineTo(14.5, 2.5);
        p.moveTo(7, 2.5), p.lineTo(7, 9), p.cubicTo(7, 12.2, 11, 12.2, 11, 9), p.lineTo(11, 2.5);
        d.line({{3.5, 2.5}, {7, 2.5}}), d.line({{11, 2.5}, {14.5, 2.5}});
        d.line({{3.5, 5.5}, {7, 5.5}}), d.line({{11, 5.5}, {14.5, 5.5}});
    } else if (k == "clock") {
        d.circle(9, 9, 7), d.line({{9, 5}, {9, 9}, {12, 11}});
    } else if (k == "cube") {
        d.line({{9, 1.8}, {15.5, 5.5}, {15.5, 12.5}, {9, 16.2}, {2.5, 12.5}, {2.5, 5.5}, {9, 1.8}});
        d.line({{2.5, 5.5}, {9, 9.2}, {15.5, 5.5}}), d.line({{9, 9.2}, {9, 16.2}});
    } else if (k == "link") {
        d.rounded(1.5, 6, 9, 6, 3), d.rounded(7.5, 6, 9, 6, 3);
    } else if (k == "photoAdd") {
        d.rounded(1.5, 2.5, 12, 10, 2);
        d.line({{3.8, 10.5}, {6.6, 7.4}, {8.8, 9.6}, {10.2, 8.2}, {11.6, 9.6}}), d.circle(10, 5.4, .9);
        d.line({{14.5, 10.5}, {14.5, 16.5}}), d.line({{11.5, 13.5}, {17.5, 13.5}});
    } else if (k == "paste") {
        d.rounded(3.5, 3, 11, 13.5, 2), d.rounded(6.5, 1.5, 5, 3, 1.2);
        d.line({{6.5, 8.5}, {11.5, 8.5}}), d.line({{6.5, 11.5}, {10, 11.5}});
    } else if (k == "expand") {
        d.line({{3, 8}, {3, 3}, {8, 3}}), d.line({{3, 3}, {7.5, 7.5}});
        d.line({{15, 10}, {15, 15}, {10, 15}}), d.line({{15, 15}, {10.5, 10.5}});
    } else if (k == "aspect") {
        d.rounded(1.5, 3.5, 15, 11, 2.5);
        d.line({{4.5, 8.5}, {4.5, 6.5}, {6.5, 6.5}}), d.line({{13.5, 9.5}, {13.5, 11.5}, {11.5, 11.5}});
    } else if (k == "target") {
        d.circle(9, 9, 6), d.circle(9, 9, 1.2);
        d.line({{9, 1.5}, {9, 4}}), d.line({{9, 14}, {9, 16.5}});
        d.line({{1.5, 9}, {4, 9}}), d.line({{14, 9}, {16.5, 9}});
    } else if (k == "move") {
        d.line({{9, 2}, {9, 16}}), d.line({{2, 9}, {16, 9}});
        d.line({{6.8, 4.2}, {9, 2}, {11.2, 4.2}}), d.line({{6.8, 13.8}, {9, 16}, {11.2, 13.8}});
        d.line({{4.2, 6.8}, {2, 9}, {4.2, 11.2}}), d.line({{13.8, 6.8}, {16, 9}, {13.8, 11.2}});
    } else if (k == "pin") {
        p.moveTo(9, 16), p.cubicTo(6, 12.5, 3.5, 10, 3.5, 7), p.cubicTo(3.5, 0, 14.5, 0, 14.5, 7);
        p.cubicTo(14.5, 10, 12, 12.5, 9, 16), d.circle(9, 7, 2);
    } else if (k == "speed") {
        p.moveTo(2, 12.5), p.cubicTo(2, 3, 16, 3, 16, 12.5), d.line({{9, 12}, {12.5, 7}}), d.circle(9, 12, 1);
    } else if (k == "drop") {
        p.moveTo(9, 2), p.cubicTo(9, 2, 2.5, 16, 9, 16), p.moveTo(9, 2), p.cubicTo(9, 2, 15.5, 16, 9, 16);
    } else if (k == "halfCircle") {
        d.circle(9, 9, 7), d.line({{9, 2}, {9, 16}}), d.line({{6, 3}, {6, 15}}), d.line({{3.6, 5}, {3.6, 13}});
    } else if (k == "bookmark") {
        d.line({{4.5, 2}, {13.5, 2}, {13.5, 16}, {9, 12.5}, {4.5, 16}, {4.5, 2}});
    } else if (k == "swap") {
        d.line({{2, 9}, {16, 9}}), d.line({{5, 6}, {2, 9}, {5, 12}}), d.line({{13, 6}, {16, 9}, {13, 12}});
    } else if (k == "speakerOff") {
        d.line({{2, 6}, {5, 6}, {9, 2.7}, {9, 15.3}, {5, 12}, {2, 12}, {2, 6}});
        d.line({{12, 6.5}, {16.5, 11.5}}), d.line({{16.5, 6.5}, {12, 11.5}});
    } else if (k == "cameraOff") {
        d.rounded(1.5, 4.5, 10.5, 9, 2), d.line({{12, 7}, {16.5, 4.5}, {16.5, 13.5}, {12, 11}});
        d.line({{1.5, 2}, {16.5, 16}});
    } else if (k == "search") {
        d.circle(7.8, 7.8, 5.2), d.line({{11.6, 11.6}, {16, 16}});
    } else if (k == "noSymbol") {
        d.circle(9, 9, 7), d.line({{4, 14}, {14, 4}});
    } else if (k == "chevronLeft") {
        d.line({{12, 3.5}, {6.5, 9}, {12, 14.5}});
    } else if (k == "chevronUp") {
        d.line({{4, 11.5}, {9, 6.5}, {14, 11.5}});
    } else if (k == "noFrame") {
        d.rounded(2, 3.5, 14, 11, 2.5), d.line({{3, 16}, {15, 2}});
    } else if (k == "portrait") {
        d.rounded(4.5, 1.5, 9, 15, 2.5);
    } else if (k == "arrowRight") {
        d.line({{3.5, 9}, {14.5, 9}}), d.line({{9.5, 4}, {14.5, 9}, {9.5, 14}});
    } else if (k == "arrowUpLeft") {
        d.line({{14, 14}, {4, 4}}), d.line({{4, 10}, {4, 4}, {10, 4}});
    } else if (k == "arrowDownRight") {
        d.line({{4, 4}, {14, 14}}), d.line({{14, 8}, {14, 14}, {8, 14}});
    } else if (k == "deleteLeft" || k == "deleteRight") {
        QPainterPath q;
        q.moveTo(6, 3.5), q.lineTo(15, 3.5), q.quadTo(16.5, 3.5, 16.5, 5), q.lineTo(16.5, 13);
        q.quadTo(16.5, 14.5, 15, 14.5), q.lineTo(6, 14.5), q.lineTo(1.5, 9), q.closeSubpath();
        q.moveTo(8.5, 6.5), q.lineTo(13, 11.5), q.moveTo(13, 6.5), q.lineTo(8.5, 11.5);
        p.addPath(k == "deleteRight" ? mirrored(q) : q);
    } else if (k == "list") {
        for (const double y : {4.5, 9.0, 13.5})
            d.circle(3.5, y, .6), d.line({{7, y}, {15.5, y}});
    } else if (k == "presets") {
        d.rounded(2, 2.5, 6, 6, 1.6), d.rounded(10, 2.5, 6, 6, 1.6), d.rounded(2, 10.5, 14, 5, 1.6);
    } else if (k == "film") {
        d.rounded(2, 3, 14, 12, 2), d.line({{5.5, 3}, {5.5, 15}}), d.line({{12.5, 3}, {12.5, 15}});
        for (const double y : {7.0, 11.0})
            d.line({{2, y}, {5.5, y}}), d.line({{12.5, y}, {16, y}});
    } else if (k == "keyboard") {
        d.rounded(1.8, 4.2, 14.4, 9.6, 2.0);
        for (const double x : {4.5, 7.5, 10.5, 13.5})
            d.circle(x, 7.2, .45);
        for (const double x : {5.5, 9.0, 12.5})
            d.circle(x, 9.6, .45);
        d.line({{5.5, 11.8}, {12.5, 11.8}});
    }
    return p;
}
} // namespace dogsc
