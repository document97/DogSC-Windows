#pragma once
#include <QPoint>
#include <QRect>
#include <QVector>
class QScreen;
namespace dogsc {
// Window catalogs and hit tests speak virtual-desktop pixels; Qt windows use
// per-screen logical coordinates. Each screen maps through its own monitor
// rectangle and scale, so mixed-DPI desktops line up.
namespace CaptureScreenMapping {
struct ScreenMap {
    QRect native;   // monitor rectangle in virtual-desktop pixels
    QRectF logical; // the QScreen geometry
    double scale = 1;
};
QVector<ScreenMap> screens();
QRectF toLogical(const QRect &native, const QVector<ScreenMap> &);
QPoint toNative(const QPointF &logical, const QVector<ScreenMap> &);
inline QRectF toLogical(const QRect &native) {
    return toLogical(native, screens());
}
inline QPoint toNative(const QPointF &logical) {
    return toNative(logical, screens());
}
} // namespace CaptureScreenMapping
} // namespace dogsc
