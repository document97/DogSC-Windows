#pragma once
#include "core/CaptureConfiguration.h"
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QVector>
#include <optional>
namespace dogsc {

// Placement and region arithmetic of the capture selectors, in y-down screen
// coordinates. "Below" and "above" keep the original's visual meaning.
namespace CaptureSelectionGeometry {
// The screen that takes key input: the one under the pointer, else the first.
std::optional<int> keyScreenIndex(const QPointF &pointer, const QVector<QRectF> &screens);
// The screen that shows most of a target; it carries the target's controls.
std::optional<int> largestIntersectionIndex(const QRectF &target, const QVector<QRectF> &screens);

// The window selector's 436 × 60 card: below the window, above it, or
// inside its top edge when neither fits.
QRectF windowCardFrame(const QRectF &target, const QRectF &bounds);

// Area selection. Handles are numbered top-left, top, top-right, left,
// right, bottom-left, bottom, bottom-right.
enum class AreaHandle { topLeft, top, topRight, left, right, bottomLeft, bottom, bottomRight };
inline constexpr double minimumAreaSide = 24;
QPointF handlePoint(AreaHandle, const QRectF &rect);
// The toolbar and hint follow the screen: 1 on ordinary screens, less on
// very small ones.
double areaInterfaceScale(const QRectF &bounds);
double areaToolbarScale(const QRectF &bounds);
std::optional<AreaHandle> handleNear(const QPointF &point, const QRectF &rect, double scale);
// A drag from an anchor, kept on screen and to the aspect ratio when set.
QRectF dragRect(const QPointF &anchor, const QPointF &point, std::optional<double> aspect,
                const QRectF &bounds);
QRectF resizedRect(const QRectF &original, AreaHandle, const QPointF &point,
                   std::optional<double> aspect, const QRectF &bounds);
QRectF movedRect(const QRectF &rect, const QPointF &topLeft, const QRectF &bounds);
// A new aspect ratio around the current centre, keeping its area.
QRectF aspectRect(double aspect, const QRectF &selection, const QRectF &bounds);
// A first region for a preset chosen before anything was drawn.
QRectF centeredRect(double aspect, const QRectF &bounds);
// Typed pixel sizes (even, at least 64) around the selection's centre;
// nullopt when they do not fit the screen.
std::optional<QRectF> manualRect(int pixelWidth, int pixelHeight, double devicePixelRatio,
                                 const std::optional<QRectF> &selection, const QRectF &bounds);
// The 642 × 60 area toolbar (scaled): below the region, above it, else clamped.
QRectF areaToolbarFrame(const QRectF &rect, const QRectF &bounds, double scale);
NormalizedRect normalized(const QRectF &rect, const QRectF &bounds);
QRectF denormalized(const NormalizedRect &rect, const QRectF &bounds);
} // namespace CaptureSelectionGeometry

// The same arithmetic for the selector QML.
class CaptureSelectionGeometryHelper : public QObject {
    Q_OBJECT
  public:
    using QObject::QObject;
    Q_INVOKABLE QRectF windowCardFrame(const QRectF &target, const QRectF &bounds) const;
    Q_INVOKABLE double areaInterfaceScale(const QRectF &bounds) const;
    Q_INVOKABLE double areaToolbarScale(const QRectF &bounds) const;
    Q_INVOKABLE QPointF handlePoint(int handle, const QRectF &rect) const;
    Q_INVOKABLE int handleNear(const QPointF &point, const QRectF &rect, double scale) const; // -1: none
    // aspect <= 0 means free.
    Q_INVOKABLE QRectF dragRect(const QPointF &anchor, const QPointF &point, double aspect,
                                const QRectF &bounds) const;
    Q_INVOKABLE QRectF resizedRect(const QRectF &original, int handle, const QPointF &point,
                                   double aspect, const QRectF &bounds) const;
    Q_INVOKABLE QRectF movedRect(const QRectF &rect, const QPointF &topLeft, const QRectF &bounds) const;
    Q_INVOKABLE QRectF aspectRect(double aspect, const QRectF &selection, const QRectF &bounds) const;
    Q_INVOKABLE QRectF centeredRect(double aspect, const QRectF &bounds) const;
    // An empty rect when the size cannot be applied.
    Q_INVOKABLE QRectF manualRect(int pixelWidth, int pixelHeight, double devicePixelRatio,
                                  const QRectF &selection, const QRectF &bounds) const;
    Q_INVOKABLE QRectF areaToolbarFrame(const QRectF &rect, const QRectF &bounds, double scale) const;
};
} // namespace dogsc
