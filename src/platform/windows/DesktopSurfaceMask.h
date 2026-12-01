// Experimental desktop-file and taskbar surface masking for WindowsScreenRecorder.
// Renders a clean monitor wallpaper matching Windows' 6 wallpaper modes and
// computes non-occluded icon/taskbar GPU copy rectangles.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include <QColor>
#include <QImage>
#include <QRect>
#include <QSize>
#include <QVector>
#include <optional>
#ifdef _WIN32
#include <windows.h>
#endif

namespace dogsc {

enum class DesktopWallpaperPosition {
    center,
    tile,
    stretch,
    fit,
    fill,
    span,
};

struct DesktopWallpaperSpec {
    QSize monitorSize;
    QRect monitorRect;
    QRect virtualDesktopRect;
    QColor backgroundColor{Qt::black};
    DesktopWallpaperPosition position = DesktopWallpaperPosition::fill;
    QImage wallpaperImage;
};

// Pure geometry & wallpaper rendering (deterministic, unit-tested without OS calls).
QImage renderCleanDesktopWallpaper(const DesktopWallpaperSpec &spec);

QVector<QRect> subtractOcclusionRects(const QRect &subject, const QVector<QRect> &occluders);

// Computes GPU-copy rectangles in target-texture coordinates (relative to the
// captured monitor origin, or `cropRect.topLeft()` for area recordings).
// `cropRect` is in monitor-local pixel coordinates (matching WindowsScreenRecorder::Run::crop).
QVector<QRect> computeVisibleDesktopMaskRects(const QRect &monitorRect,
                                              const QVector<QRect> &desktopIconRects,
                                              const QVector<QRect> &taskbarRects,
                                              const QVector<QRect> &occludingWindowRects,
                                              const std::optional<QRect> &cropRect,
                                              bool hidesDesktopFiles, bool hidesTaskbar);

#ifdef _WIN32
namespace DesktopSurfaceWin {
DesktopWallpaperSpec queryMonitorWallpaper(HMONITOR monitor);
QVector<QRect> queryTaskbarRects();
QVector<QRect> queryDesktopIconRects();
QVector<QRect> queryOccludingWindowRects(const QRect &monitorRect, DWORD ownProcessId);
} // namespace DesktopSurfaceWin
#endif

} // namespace dogsc
