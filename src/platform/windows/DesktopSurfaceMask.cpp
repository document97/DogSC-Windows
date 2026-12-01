// Experimental desktop-file and taskbar surface masking for WindowsScreenRecorder.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "DesktopSurfaceMask.h"
#include "WallpaperImageLoading.h"
#include <QPainter>
#include <algorithm>
#include <cmath>
#ifdef _WIN32
#include <commctrl.h>
#include <dwmapi.h>
#include <shobjidl.h>
#include <winrt/base.h>
#endif

namespace dogsc {
namespace {

QRect aspectFillRect(QSizeF imageSize, QRectF targetRect) {
    if (imageSize.width() <= 0 || imageSize.height() <= 0)
        return targetRect.toRect();
    const double scale = std::max(targetRect.width() / imageSize.width(),
                                  targetRect.height() / imageSize.height());
    const double w = imageSize.width() * scale;
    const double h = imageSize.height() * scale;
    return QRectF(targetRect.center().x() - w * 0.5, targetRect.center().y() - h * 0.5, w, h)
        .toAlignedRect();
}

QRect aspectFitRect(QSizeF imageSize, QRectF targetRect) {
    if (imageSize.width() <= 0 || imageSize.height() <= 0)
        return targetRect.toRect();
    const double scale = std::min(targetRect.width() / imageSize.width(),
                                  targetRect.height() / imageSize.height());
    const double w = imageSize.width() * scale;
    const double h = imageSize.height() * scale;
    return QRectF(targetRect.center().x() - w * 0.5, targetRect.center().y() - h * 0.5, w, h)
        .toAlignedRect();
}

} // namespace

QImage renderCleanDesktopWallpaper(const DesktopWallpaperSpec &spec) {
    if (spec.monitorSize.width() <= 0 || spec.monitorSize.height() <= 0)
        return {};
    QImage out(spec.monitorSize, QImage::Format_ARGB32);
    QColor bg = spec.backgroundColor.isValid() ? spec.backgroundColor : QColor(Qt::black);
    bg.setAlpha(255);
    out.fill(bg);

    if (spec.wallpaperImage.isNull() || spec.wallpaperImage.width() <= 0 ||
        spec.wallpaperImage.height() <= 0) {
        return out;
    }

    QPainter painter(&out);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QRectF bounds(0, 0, spec.monitorSize.width(), spec.monitorSize.height());
    const QSizeF imgSize(spec.wallpaperImage.width(), spec.wallpaperImage.height());

    switch (spec.position) {
    case DesktopWallpaperPosition::center: {
        const QPointF topLeft((bounds.width() - imgSize.width()) * 0.5,
                              (bounds.height() - imgSize.height()) * 0.5);
        painter.drawImage(topLeft, spec.wallpaperImage);
        break;
    }
    case DesktopWallpaperPosition::tile: {
        const int iw = spec.wallpaperImage.width();
        const int ih = spec.wallpaperImage.height();
        for (int y = 0; y < spec.monitorSize.height(); y += ih) {
            for (int x = 0; x < spec.monitorSize.width(); x += iw) {
                painter.drawImage(x, y, spec.wallpaperImage);
            }
        }
        break;
    }
    case DesktopWallpaperPosition::stretch:
        painter.drawImage(bounds, spec.wallpaperImage);
        break;
    case DesktopWallpaperPosition::fit:
        painter.drawImage(aspectFitRect(imgSize, bounds), spec.wallpaperImage);
        break;
    case DesktopWallpaperPosition::fill:
        painter.drawImage(aspectFillRect(imgSize, bounds), spec.wallpaperImage);
        break;
    case DesktopWallpaperPosition::span: {
        const QRect vRect = spec.virtualDesktopRect.isValid()
                                ? spec.virtualDesktopRect
                                : QRect(QPoint(0, 0), spec.monitorSize);
        const QRect mRect =
            spec.monitorRect.isValid() ? spec.monitorRect : QRect(QPoint(0, 0), spec.monitorSize);
        const QRectF spanTarget = aspectFillRect(imgSize, QRectF(vRect));
        // Map virtual-desktop coordinates into monitor-local pixels.
        const double sx = double(spec.monitorSize.width()) / std::max(mRect.width(), 1);
        const double sy = double(spec.monitorSize.height()) / std::max(mRect.height(), 1);
        const QRectF localDest((spanTarget.x() - mRect.x()) * sx,
                               (spanTarget.y() - mRect.y()) * sy, spanTarget.width() * sx,
                               spanTarget.height() * sy);
        painter.drawImage(localDest, spec.wallpaperImage);
        break;
    }
    }
    return out;
}

QVector<QRect> subtractOcclusionRects(const QRect &subject, const QVector<QRect> &occluders) {
    if (!subject.isValid() || subject.isEmpty())
        return {};
    QVector<QRect> pieces{subject};
    for (const auto &occ : occluders) {
        if (!occ.isValid() || occ.isEmpty())
            continue;
        QVector<QRect> next;
        next.reserve(pieces.size() + 4);
        for (const auto &r : pieces) {
            const QRect hit = r.intersected(occ);
            if (hit.isEmpty()) {
                next.push_back(r);
                continue;
            }
            // Top strip
            if (hit.top() > r.top())
                next.push_back(QRect(r.left(), r.top(), r.width(), hit.top() - r.top()));
            // Bottom strip
            if (hit.bottom() < r.bottom())
                next.push_back(QRect(r.left(), hit.bottom() + 1, r.width(), r.bottom() - hit.bottom()));
            // Left middle strip
            if (hit.left() > r.left())
                next.push_back(QRect(r.left(), hit.top(), hit.left() - r.left(), hit.height()));
            // Right middle strip
            if (hit.right() < r.right())
                next.push_back(QRect(hit.right() + 1, hit.top(), r.right() - hit.right(), hit.height()));
        }
        pieces = std::move(next);
        if (pieces.isEmpty())
            break;
    }
    return pieces;
}

QVector<QRect> computeVisibleDesktopMaskRects(const QRect &monitorRect,
                                              const QVector<QRect> &desktopIconRects,
                                              const QVector<QRect> &taskbarRects,
                                              const QVector<QRect> &occludingWindowRects,
                                              const std::optional<QRect> &cropRect,
                                              bool hidesDesktopFiles, bool hidesTaskbar) {
    if (!monitorRect.isValid() || (!hidesDesktopFiles && !hidesTaskbar))
        return {};
    QRect activeArea = monitorRect;
    if (cropRect && cropRect->isValid()) {
        const QRect globalCrop(monitorRect.left() + cropRect->left(),
                               monitorRect.top() + cropRect->top(), cropRect->width(),
                               cropRect->height());
        activeArea = monitorRect.intersected(globalCrop);
    }
    if (activeArea.isEmpty())
        return {};

    QVector<QRect> out;
    auto pushLocal = [&](const QRect &globalRect) {
        const QRect clipped = globalRect.intersected(activeArea);
        if (clipped.isEmpty())
            return;
        const QRect local(clipped.left() - activeArea.left(), clipped.top() - activeArea.top(),
                          clipped.width(), clipped.height());
        if (local.width() > 0 && local.height() > 0)
            out.push_back(local);
    };

    if (hidesDesktopFiles) {
        for (const auto &icon : desktopIconRects) {
            const QRect clipped = icon.intersected(activeArea);
            if (clipped.isEmpty())
                continue;
            const auto visiblePieces = subtractOcclusionRects(clipped, occludingWindowRects);
            for (const auto &piece : visiblePieces)
                pushLocal(piece);
        }
    }

    if (hidesTaskbar) {
        for (const auto &bar : taskbarRects)
            pushLocal(bar);
    }
    return out;
}

#ifdef _WIN32
namespace DesktopSurfaceWin {
namespace {

DesktopWallpaperPosition mapPosition(DESKTOP_WALLPAPER_POSITION pos) {
    switch (pos) {
    case DWPOS_CENTER: return DesktopWallpaperPosition::center;
    case DWPOS_TILE: return DesktopWallpaperPosition::tile;
    case DWPOS_STRETCH: return DesktopWallpaperPosition::stretch;
    case DWPOS_FIT: return DesktopWallpaperPosition::fit;
    case DWPOS_FILL: return DesktopWallpaperPosition::fill;
    case DWPOS_SPAN: return DesktopWallpaperPosition::span;
    }
    return DesktopWallpaperPosition::fill;
}

QRect toQRect(const RECT &r) {
    return QRect(r.left, r.top, std::max<int>(r.right - r.left, 0),
                 std::max<int>(r.bottom - r.top, 0));
}

HWND findDesktopListView() {
    HWND defView = nullptr;
    if (HWND progman = FindWindowW(L"Progman", nullptr))
        defView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    if (!defView) {
        EnumWindows(
            [](HWND hwnd, LPARAM lp) -> BOOL {
                if (HWND v = FindWindowExW(hwnd, nullptr, L"SHELLDLL_DefView", nullptr)) {
                    *reinterpret_cast<HWND *>(lp) = v;
                    return FALSE;
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&defView));
    }
    return defView ? FindWindowExW(defView, nullptr, L"SysListView32", nullptr) : nullptr;
}

} // namespace

DesktopWallpaperSpec queryMonitorWallpaper(HMONITOR monitor) {
    DesktopWallpaperSpec spec;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(monitor, &mi)) {
        spec.monitorRect = toQRect(mi.rcMonitor);
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmPelsWidth > 0 &&
            dm.dmPelsHeight > 0) {
            spec.monitorSize = QSize(int(dm.dmPelsWidth), int(dm.dmPelsHeight));
        } else {
            spec.monitorSize = spec.monitorRect.size();
        }
    }
    spec.virtualDesktopRect = QRect(GetSystemMetrics(SM_XVIRTUALSCREEN),
                                    GetSystemMetrics(SM_YVIRTUALSCREEN),
                                    GetSystemMetrics(SM_CXVIRTUALSCREEN),
                                    GetSystemMetrics(SM_CYVIRTUALSCREEN));
    const COLORREF sysBg = GetSysColor(COLOR_DESKTOP);
    spec.backgroundColor = QColor(GetRValue(sysBg), GetGValue(sysBg), GetBValue(sysBg));

    QString wallpaperPath;
    winrt::com_ptr<IDesktopWallpaper> dw;
    if (SUCCEEDED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL,
                                   IID_PPV_ARGS(dw.put())))) {
        COLORREF bgColor = 0;
        if (SUCCEEDED(dw->GetBackgroundColor(&bgColor)))
            spec.backgroundColor =
                QColor(GetRValue(bgColor), GetGValue(bgColor), GetBValue(bgColor));
        DESKTOP_WALLPAPER_POSITION pos = DWPOS_FILL;
        if (SUCCEEDED(dw->GetPosition(&pos)))
            spec.position = mapPosition(pos);

        UINT count = 0;
        if (SUCCEEDED(dw->GetMonitorDevicePathCount(&count))) {
            for (UINT i = 0; i < count; ++i) {
                LPWSTR devId = nullptr;
                if (FAILED(dw->GetMonitorDevicePathAt(i, &devId)) || !devId)
                    continue;
                RECT rc{};
                const bool matches =
                    SUCCEEDED(dw->GetMonitorRECT(devId, &rc)) && toQRect(rc) == spec.monitorRect;
                if (matches) {
                    LPWSTR wp = nullptr;
                    if (SUCCEEDED(dw->GetWallpaper(devId, &wp)) && wp) {
                        wallpaperPath = QString::fromWCharArray(wp);
                        CoTaskMemFree(wp);
                    }
                    CoTaskMemFree(devId);
                    break;
                }
                CoTaskMemFree(devId);
            }
        }
        if (wallpaperPath.isEmpty()) {
            LPWSTR wp = nullptr;
            if (SUCCEEDED(dw->GetWallpaper(nullptr, &wp)) && wp) {
                wallpaperPath = QString::fromWCharArray(wp);
                CoTaskMemFree(wp);
            }
        }
    }

    if (!wallpaperPath.isEmpty())
        spec.wallpaperImage = WallpaperFullImageLoader::decode(wallpaperPath);
    return spec;
}

QVector<QRect> queryTaskbarRects() {
    QVector<QRect> out;
    auto collectClass = [&out](const wchar_t *className) {
        struct Ctx {
            const wchar_t *cls;
            QVector<QRect> *out;
        } ctx{className, &out};
        EnumWindows(
            [](HWND hwnd, LPARAM lp) -> BOOL {
                auto &c = *reinterpret_cast<Ctx *>(lp);
                if (!IsWindowVisible(hwnd))
                    return TRUE;
                wchar_t buf[64]{};
                if (GetClassNameW(hwnd, buf, 64) > 0 && wcscmp(buf, c.cls) == 0) {
                    RECT rc{};
                    if (GetWindowRect(hwnd, &rc)) {
                        const QRect r = toQRect(rc);
                        if (r.width() > 0 && r.height() > 0)
                            c.out->push_back(r);
                    }
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&ctx));
    };
    collectClass(L"Shell_TrayWnd");
    collectClass(L"Shell_SecondaryTrayWnd");
    return out;
}

QVector<QRect> queryDesktopIconRects() {
    QVector<QRect> out;
    HWND listView = findDesktopListView();
    if (!listView || !IsWindowVisible(listView))
        return out;
    const int count = int(SendMessageW(listView, LVM_GETITEMCOUNT, 0, 0));
    if (count <= 0 || count > 2048)
        return out;

    DWORD pid = 0;
    GetWindowThreadProcessId(listView, &pid);
    if (!pid)
        return out;
    HANDLE proc =
        OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ | PROCESS_VM_WRITE, FALSE, pid);
    if (!proc)
        return out;

    void *remoteRect = VirtualAllocEx(proc, nullptr, sizeof(RECT), MEM_COMMIT | MEM_RESERVE,
                                      PAGE_READWRITE);
    if (!remoteRect) {
        CloseHandle(proc);
        return out;
    }

    RECT listOrigin{};
    GetWindowRect(listView, &listOrigin);
    out.reserve(count);
    for (int i = 0; i < count; ++i) {
        RECT req{};
        req.left = LVIR_BOUNDS;
        SIZE_T written = 0;
        if (!WriteProcessMemory(proc, remoteRect, &req, sizeof(RECT), &written))
            continue;
        if (!SendMessageW(listView, LVM_GETITEMRECT, WPARAM(i),
                          reinterpret_cast<LPARAM>(remoteRect)))
            continue;
        RECT local{};
        SIZE_T read = 0;
        if (ReadProcessMemory(proc, remoteRect, &local, sizeof(RECT), &read) &&
            read == sizeof(RECT)) {
            QRect r(listOrigin.left + local.left, listOrigin.top + local.top,
                    local.right - local.left, local.bottom - local.top);
            if (r.width() > 0 && r.height() > 0)
                out.push_back(r);
        }
    }

    VirtualFreeEx(proc, remoteRect, 0, MEM_RELEASE);
    CloseHandle(proc);
    return out;
}

QVector<QRect> queryOccludingWindowRects(const QRect &monitorRect, DWORD ownProcessId) {
    struct Ctx {
        QRect monitorRect;
        DWORD ownPid;
        QVector<QRect> out;
    } ctx{monitorRect, ownProcessId, {}};

    EnumWindows(
        [](HWND hwnd, LPARAM lp) -> BOOL {
            auto &c = *reinterpret_cast<Ctx *>(lp);
            if (!IsWindowVisible(hwnd) || IsIconic(hwnd))
                return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (pid == c.ownPid)
                return TRUE;
            BOOL cloaked = FALSE;
            if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
                cloaked)
                return TRUE;
            wchar_t cls[64]{};
            if (GetClassNameW(hwnd, cls, 64) > 0) {
                if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 ||
                    wcscmp(cls, L"Shell_TrayWnd") == 0 ||
                    wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0)
                    return TRUE;
            }
            const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            if ((exStyle & WS_EX_LAYERED) != 0) {
                BYTE alpha = 255;
                DWORD flags = 0;
                if (GetLayeredWindowAttributes(hwnd, nullptr, &alpha, &flags) &&
                    (flags & LWA_ALPHA) != 0 && alpha < 16)
                    return TRUE;
            }
            RECT rc{};
            if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
                if (!GetWindowRect(hwnd, &rc))
                    return TRUE;
            }
            const QRect r = toQRect(rc).intersected(c.monitorRect);
            if (r.width() > 0 && r.height() > 0)
                c.out.push_back(r);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    return ctx.out;
}

} // namespace DesktopSurfaceWin
#endif

} // namespace dogsc
