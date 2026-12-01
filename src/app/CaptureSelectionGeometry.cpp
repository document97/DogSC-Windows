#include "CaptureSelectionGeometry.h"
#include <algorithm>
#include <cmath>
namespace dogsc::CaptureSelectionGeometry {
namespace {
double clamp(double value, double lower, double upper) {
    if (lower > upper)
        return (lower + upper) / 2;
    return std::min(std::max(value, lower), upper);
}

QRectF integral(const QRectF &rect) {
    return QRectF(rect.toAlignedRect());
}
} // namespace

std::optional<int> keyScreenIndex(const QPointF &pointer, const QVector<QRectF> &screens) {
    for (int i = 0; i < screens.size(); ++i)
        if (screens[i].contains(pointer))
            return i;
    return screens.isEmpty() ? std::nullopt : std::optional(0);
}

std::optional<int> largestIntersectionIndex(const QRectF &target, const QVector<QRectF> &screens) {
    std::optional<int> best;
    double bestArea = 0;
    for (int i = 0; i < screens.size(); ++i) {
        const QRectF overlap = target.intersected(screens[i]);
        const double area = overlap.width() * overlap.height();
        if (overlap.isEmpty() || area <= bestArea)
            continue;
        bestArea = area;
        best = i;
    }
    return best;
}

QRectF windowCardFrame(const QRectF &target, const QRectF &bounds) {
    const QSizeF size(436, 60);
    const double centerX = clamp(target.center().x(), bounds.left() + size.width() / 2 + 20,
                                 bounds.right() - size.width() / 2 - 20);
    const double below = target.bottom() + 14;
    const double above = target.top() - 14 - size.height();
    double y;
    if (below + size.height() <= bounds.bottom() - 20)
        y = below;
    else if (above >= bounds.top() + 20)
        y = above;
    else
        y = clamp(target.top() + 22, bounds.top() + 20, bounds.bottom() - size.height() - 20);
    return QRectF(QPointF(centerX - size.width() / 2, y), size);
}

QPointF handlePoint(AreaHandle handle, const QRectF &r) {
    switch (handle) {
    case AreaHandle::topLeft:
        return r.topLeft();
    case AreaHandle::top:
        return {r.center().x(), r.top()};
    case AreaHandle::topRight:
        return r.topRight();
    case AreaHandle::left:
        return {r.left(), r.center().y()};
    case AreaHandle::right:
        return {r.right(), r.center().y()};
    case AreaHandle::bottomLeft:
        return r.bottomLeft();
    case AreaHandle::bottom:
        return {r.center().x(), r.bottom()};
    case AreaHandle::bottomRight:
        return r.bottomRight();
    }
    return r.center();
}

double areaInterfaceScale(const QRectF &bounds) {
    return std::min(1.0, std::max(0.1, std::min((bounds.width() - 24) / 830, (bounds.height() - 24) / 76)));
}

double areaToolbarScale(const QRectF &bounds) {
    const double preferred = std::min(0.85, areaInterfaceScale(bounds));
    return std::max(0.1, std::min({preferred, bounds.width() / (642.0 + 24.0),
                                   bounds.height() / (60.0 + 24.0)}));
}

std::optional<AreaHandle> handleNear(const QPointF &point, const QRectF &rect, double scale) {
    // The original tests the lower edge first; overlapping hits on a tiny
    // region resolve the same way.
    for (auto handle : {AreaHandle::bottomLeft, AreaHandle::bottom, AreaHandle::bottomRight,
                        AreaHandle::left, AreaHandle::right, AreaHandle::topLeft, AreaHandle::top,
                        AreaHandle::topRight}) {
        const QPointF location = handlePoint(handle, rect);
        if (std::hypot(point.x() - location.x(), point.y() - location.y()) <= 16 * scale)
            return handle;
    }
    return std::nullopt;
}

QRectF dragRect(const QPointF &anchor, const QPointF &point, std::optional<double> aspect,
                const QRectF &bounds) {
    const bool rightward = point.x() >= anchor.x();
    const bool downward = point.y() >= anchor.y();
    const double maximumWidth = rightward ? bounds.right() - anchor.x() : anchor.x() - bounds.left();
    const double maximumHeight = downward ? bounds.bottom() - anchor.y() : anchor.y() - bounds.top();
    double width = std::min(std::abs(point.x() - anchor.x()), maximumWidth);
    double height = std::min(std::abs(point.y() - anchor.y()), maximumHeight);
    if (aspect && *aspect > 0 && width > 0 && height > 0) {
        if (width / height > *aspect)
            height = width / *aspect;
        else
            width = height * *aspect;
        if (width > maximumWidth) {
            width = maximumWidth;
            height = width / *aspect;
        }
        if (height > maximumHeight) {
            height = maximumHeight;
            width = height * *aspect;
        }
    }
    return integral(QRectF(rightward ? anchor.x() : anchor.x() - width,
                           downward ? anchor.y() : anchor.y() - height, width, height));
}

QRectF resizedRect(const QRectF &original, AreaHandle handle, const QPointF &point,
                   std::optional<double> aspect, const QRectF &bounds) {
    // A corner drags against its opposite corner, at the preset's ratio when
    // one is chosen; edges move one side only.
    switch (handle) {
    case AreaHandle::topLeft:
        return dragRect(original.bottomRight(), point, aspect, bounds);
    case AreaHandle::topRight:
        return dragRect(original.bottomLeft(), point, aspect, bounds);
    case AreaHandle::bottomLeft:
        return dragRect(original.topRight(), point, aspect, bounds);
    case AreaHandle::bottomRight:
        return dragRect(original.topLeft(), point, aspect, bounds);
    default:
        break;
    }
    QRectF result = original;
    switch (handle) {
    case AreaHandle::left:
        result.setLeft(clamp(point.x(), bounds.left(), original.right() - minimumAreaSide));
        break;
    case AreaHandle::right:
        result.setWidth(clamp(point.x() - original.left(), minimumAreaSide, bounds.right() - original.left()));
        break;
    case AreaHandle::top:
        result.setTop(clamp(point.y(), bounds.top(), original.bottom() - minimumAreaSide));
        break;
    case AreaHandle::bottom:
        result.setHeight(clamp(point.y() - original.top(), minimumAreaSide, bounds.bottom() - original.top()));
        break;
    default:
        break;
    }
    return integral(result);
}

QRectF movedRect(const QRectF &rect, const QPointF &topLeft, const QRectF &bounds) {
    return QRectF(QPointF(clamp(topLeft.x(), bounds.left(), bounds.right() - rect.width()),
                          clamp(topLeft.y(), bounds.top(), bounds.bottom() - rect.height())),
                  rect.size());
}

QRectF aspectRect(double aspect, const QRectF &selection, const QRectF &bounds) {
    const QPointF center = selection.center();
    double width = std::sqrt(selection.width() * selection.height() * aspect);
    double height = width / aspect;
    if (width > bounds.width() - 16) {
        width = bounds.width() - 16;
        height = width / aspect;
    }
    if (height > bounds.height() - 16) {
        height = bounds.height() - 16;
        width = height * aspect;
    }
    return integral(QRectF(clamp(center.x() - width / 2, bounds.left() + 8, bounds.right() - width - 8),
                           clamp(center.y() - height / 2, bounds.top() + 8, bounds.bottom() - height - 8),
                           width, height));
}

QRectF centeredRect(double aspect, const QRectF &bounds) {
    const double inset = 24 * areaInterfaceScale(bounds);
    const QRectF usable = bounds.adjusted(inset, inset, -inset, -inset);
    double width = usable.width() * 0.72;
    double height = width / aspect;
    if (height > usable.height() * 0.78) {
        height = usable.height() * 0.78;
        width = height * aspect;
    }
    return integral(QRectF(usable.center().x() - width / 2, usable.center().y() - height / 2, width, height));
}

std::optional<QRectF> manualRect(int pixelWidth, int pixelHeight, double devicePixelRatio,
                                 const std::optional<QRectF> &selection, const QRectF &bounds) {
    if (pixelWidth < 64 || pixelHeight < 64)
        return std::nullopt;
    pixelWidth = std::max(pixelWidth / 2 * 2, 64);
    pixelHeight = std::max(pixelHeight / 2 * 2, 64);
    const double scale = std::max(devicePixelRatio, 1.0);
    const QSizeF size(pixelWidth / scale, pixelHeight / scale);
    if (size.width() > bounds.width() || size.height() > bounds.height())
        return std::nullopt;
    const double inset = 24 * areaInterfaceScale(bounds);
    const QPointF center = selection ? selection->center()
                                     : bounds.adjusted(inset, inset, -inset, -inset).center();
    return QRectF(QPointF(clamp(center.x() - size.width() / 2, bounds.left(), bounds.right() - size.width()),
                          clamp(center.y() - size.height() / 2, bounds.top(), bounds.bottom() - size.height())),
                  size);
}

QRectF areaToolbarFrame(const QRectF &rect, const QRectF &bounds, double scale) {
    const double height = 60 * scale, width = 642 * scale, inset = 12 * scale, gap = 14 * scale;
    const QRectF safe = bounds.adjusted(inset, inset, -inset, -inset);
    const double below = rect.bottom() + gap;
    const double above = rect.top() - gap - height;
    double y;
    if (below >= safe.top() && below + height <= safe.bottom())
        y = below;
    else if (above >= safe.top() && above + height <= safe.bottom())
        y = above;
    else
        y = clamp(below, safe.top(), safe.bottom() - height);
    const double x = clamp(rect.center().x() - width / 2, safe.left(), safe.right() - width);
    return QRectF(x, y, width, height);
}

NormalizedRect normalized(const QRectF &rect, const QRectF &bounds) {
    if (bounds.width() <= 0 || bounds.height() <= 0)
        return {};
    return NormalizedRect{(rect.left() - bounds.left()) / bounds.width(),
                          (rect.top() - bounds.top()) / bounds.height(), rect.width() / bounds.width(),
                          rect.height() / bounds.height()}
        .constrained();
}

QRectF denormalized(const NormalizedRect &rect, const QRectF &bounds) {
    return integral(QRectF(bounds.left() + rect.x * bounds.width(), bounds.top() + rect.y * bounds.height(),
                           rect.width * bounds.width(), rect.height * bounds.height()));
}
} // namespace dogsc::CaptureSelectionGeometry

namespace dogsc {
namespace G = CaptureSelectionGeometry;
namespace {
std::optional<double> aspectOf(double aspect) {
    return aspect > 0 ? std::optional(aspect) : std::nullopt;
}
} // namespace

QRectF CaptureSelectionGeometryHelper::windowCardFrame(const QRectF &target, const QRectF &bounds) const {
    return G::windowCardFrame(target, bounds);
}
double CaptureSelectionGeometryHelper::areaInterfaceScale(const QRectF &bounds) const {
    return G::areaInterfaceScale(bounds);
}
double CaptureSelectionGeometryHelper::areaToolbarScale(const QRectF &bounds) const {
    return G::areaToolbarScale(bounds);
}
QPointF CaptureSelectionGeometryHelper::handlePoint(int handle, const QRectF &rect) const {
    return G::handlePoint(G::AreaHandle(std::clamp(handle, 0, 7)), rect);
}
int CaptureSelectionGeometryHelper::handleNear(const QPointF &point, const QRectF &rect, double scale) const {
    const auto handle = G::handleNear(point, rect, scale);
    return handle ? int(*handle) : -1;
}
QRectF CaptureSelectionGeometryHelper::dragRect(const QPointF &anchor, const QPointF &point, double aspect,
                                                const QRectF &bounds) const {
    return G::dragRect(anchor, point, aspectOf(aspect), bounds);
}
QRectF CaptureSelectionGeometryHelper::resizedRect(const QRectF &original, int handle, const QPointF &point,
                                                   double aspect, const QRectF &bounds) const {
    return G::resizedRect(original, G::AreaHandle(std::clamp(handle, 0, 7)), point, aspectOf(aspect), bounds);
}
QRectF CaptureSelectionGeometryHelper::movedRect(const QRectF &rect, const QPointF &topLeft,
                                                 const QRectF &bounds) const {
    return G::movedRect(rect, topLeft, bounds);
}
QRectF CaptureSelectionGeometryHelper::aspectRect(double aspect, const QRectF &selection,
                                                  const QRectF &bounds) const {
    return G::aspectRect(aspect, selection, bounds);
}
QRectF CaptureSelectionGeometryHelper::centeredRect(double aspect, const QRectF &bounds) const {
    return G::centeredRect(aspect, bounds);
}
QRectF CaptureSelectionGeometryHelper::manualRect(int pixelWidth, int pixelHeight, double devicePixelRatio,
                                                  const QRectF &selection, const QRectF &bounds) const {
    return G::manualRect(pixelWidth, pixelHeight, devicePixelRatio,
                         selection.isEmpty() ? std::nullopt : std::optional(selection), bounds)
        .value_or(QRectF());
}
QRectF CaptureSelectionGeometryHelper::areaToolbarFrame(const QRectF &rect, const QRectF &bounds,
                                                        double scale) const {
    return G::areaToolbarFrame(rect, bounds, scale);
}
} // namespace dogsc
