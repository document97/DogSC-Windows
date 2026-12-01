#pragma once
#include "recording/CaptureSelection.h"
#include <QRect>
#include <QString>
#include <QVector>
#include <optional>
namespace dogsc {
struct CaptureDisplayInfo {
    bool operator==(const CaptureDisplayInfo &) const = default;
    quint32 id = 0; // n of \\.\DISPLAYn
    QString name;
    QRect frame;     // virtual-desktop pixels
    QSize pixelSize; // native mode
    std::optional<int> refreshRate;
    bool isPrimary = false;
};
struct CaptureWindowInfo {
    bool operator==(const CaptureWindowInfo &) const = default;
    quint32 id = 0; // HWND
    QString title, applicationName, applicationIdentifier; // identifier: executable path
    quint32 processId = 0;
    QRect frame;
};
struct CaptureInputDeviceInfo {
    bool operator==(const CaptureInputDeviceInfo &) const = default;
    QString id, name; // camera: MF symbolic link; microphone: MMDevice endpoint id
    bool isDefault = false;
};
// Live catalogs of everything a recording can target or use as input.
namespace CaptureCatalog {
QVector<CaptureDisplayInfo> displays();
// Visible, titled, unowned top-level windows other than this process's own.
QVector<CaptureWindowInfo> windows();
QVector<CaptureInputDeviceInfo> cameras();
QVector<CaptureInputDeviceInfo> microphones();
std::optional<CaptureWindowInfo> window(quint32 id);
// The front-most ordinary window under a virtual-desktop pixel, from any
// other process; nullopt over the desktop.
std::optional<quint32> frontmostWindowAt(const QPoint &point);
// A window's live visible frame in virtual-desktop pixels; nullopt once it
// is closed, minimized or cloaked.
std::optional<QRect> windowFrame(quint32 id);
// The requested display, or the primary one when none was requested.
std::optional<CaptureDisplayInfo> display(std::optional<quint32> id);
// Virtual-desktop frame the pointer track is normalized against, frozen per
// run. A closed window or missing display fails instead of silently falling
// back to the full screen (pointer and video would disagree).
QRectF pointerCaptureFrame(const CaptureConfiguration &);
CaptureReadiness readiness(int targetFrameRate, CaptureCodec, std::optional<quint32> displayId,
                           const QString &workingFolder);
} // namespace CaptureCatalog
} // namespace dogsc
