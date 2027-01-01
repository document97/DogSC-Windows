#pragma once
#include <QImage>
#include <QRect>
#include <QString>
#include <atomic>
#include <functional>
#include <windows.h>

namespace dogsc {

struct LiveWallpaperTarget {
    HWND hwnd = nullptr;
    QRect monitorRect;
    bool isDynamic = false;
};

namespace LiveDesktopWallpaperCapture {

// Locates the live wallpaper window (Wallpaper Engine, Lively, etc.) across both
// Windows 10/11 23H2 top-level WorkerW and Windows 11 24H2+ Progman-child WorkerW layouts.
LiveWallpaperTarget findLiveWallpaperWindow(HMONITOR monitor = nullptr);

// Captures a single full-resolution frame of the current desktop wallpaper (live dynamic
// wallpaper window if active, otherwise the current static desktop wallpaper file).
QImage captureStaticImage(QString *errorOut = nullptr);

// Silently records a seamless loop clip (BT.709 MP4) from the active desktop wallpaper
// window without desktop icons or foreground app occlusion.
bool captureDynamicVideo(const QString &outputMp4Path, double durationSeconds = 6.0, int fps = 30,
                         std::function<void(double)> onProgress = nullptr,
                         std::atomic<bool> *cancel = nullptr, QString *errorOut = nullptr);

} // namespace LiveDesktopWallpaperCapture
} // namespace dogsc
