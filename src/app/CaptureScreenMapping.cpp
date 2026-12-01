#include "CaptureScreenMapping.h"
#include <QGuiApplication>
#include <QLineF>
#include <QScreen>
#include <algorithm>
#include <QtGui/qscreen_platform.h>
#include <windows.h>
namespace dogsc::CaptureScreenMapping {
QVector<ScreenMap> screens() {
    QVector<ScreenMap> result;
    for (QScreen *screen : QGuiApplication::screens()) {
        ScreenMap map{QRect(), QRectF(screen->geometry()), screen->devicePixelRatio()};
        const auto *native = screen->nativeInterface<QNativeInterface::QWindowsScreen>();
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (native && GetMonitorInfoW(native->handle(), &info)) {
            const RECT &r = info.rcMonitor;
            map.native = QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
        } else {
            map.native = QRect((map.logical.topLeft() * map.scale).toPoint(),
                               (map.logical.size() * map.scale).toSize());
        }
        result << map;
    }
    return result;
}

QRectF toLogical(const QRect &native, const QVector<ScreenMap> &maps) {
    const ScreenMap *best = nullptr;
    qint64 bestArea = -1;
    for (const auto &map : maps) {
        const QRect overlap = native.intersected(map.native);
        const qint64 area = overlap.isEmpty() ? 0 : qint64(overlap.width()) * overlap.height();
        if (area > bestArea) {
            bestArea = area;
            best = &map;
        }
    }
    if (!best)
        return QRectF(native);
    const double scale = best->scale > 0 ? best->scale : 1;
    return QRectF(best->logical.topLeft() + QPointF(native.topLeft() - best->native.topLeft()) / scale,
                  QSizeF(native.size()) / scale);
}

QPoint toNative(const QPointF &logical, const QVector<ScreenMap> &maps) {
    const ScreenMap *best = nullptr;
    double bestDistance = 0;
    for (const auto &map : maps) {
        const QPointF nearest(std::clamp(logical.x(), map.logical.left(), map.logical.right()),
                              std::clamp(logical.y(), map.logical.top(), map.logical.bottom()));
        const double distance = QLineF(nearest, logical).length();
        if (!best || distance < bestDistance) {
            best = &map;
            bestDistance = distance;
        }
    }
    if (!best)
        return logical.toPoint();
    return (QPointF(best->native.topLeft()) + (logical - best->logical.topLeft()) * best->scale).toPoint();
}
} // namespace dogsc::CaptureScreenMapping
