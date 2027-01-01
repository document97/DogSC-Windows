#include "LiveDesktopWallpaperCapture.h"
#include "VideoWriter.h"
#include <QFileInfo>
#include <QSettings>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <d3d11.h>
#include <dxgi.h>
#include <mutex>
#include <shobjidl.h>
#include <thread>
#include <vector>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <wrl/client.h>

namespace dogsc {
namespace {
namespace wgc = winrt::Windows::Graphics::Capture;
namespace wdx = winrt::Windows::Graphics::DirectX;
using winrt::com_ptr;

struct ComScope {
    bool owned = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    ~ComScope() {
        if (owned)
            CoUninitialize();
    }
};

QRect rectFromWin(const RECT &r) {
    return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
}

QRect primaryMonitorRect(HMONITOR monitor) {
    if (!monitor)
        monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (monitor && GetMonitorInfoW(monitor, &mi))
        return rectFromWin(mi.rcMonitor);
    return QRect(0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
}

bool isExplorerWindow(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid)
        return false;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc)
        return false;
    wchar_t path[MAX_PATH]{};
    DWORD len = MAX_PATH;
    bool explorer = false;
    if (QueryFullProcessImageNameW(proc, 0, path, &len)) {
        const QString exe = QFileInfo(QString::fromWCharArray(path, int(len))).fileName();
        explorer = (exe.compare(QLatin1String("explorer.exe"), Qt::CaseInsensitive) == 0);
    }
    CloseHandle(proc);
    return explorer;
}

HWND findBestRendererChild(HWND parent, const QRect &monRect) {
    struct Search {
        QRect monRect;
        HWND bestNonExplorer = nullptr;
        qint64 bestNonExplorerArea = 0;
        HWND bestVisible = nullptr;
        qint64 bestVisibleArea = 0;
    } s{monRect};

    EnumChildWindows(
        parent,
        [](HWND child, LPARAM lp) -> BOOL {
            auto &st = *reinterpret_cast<Search *>(lp);
            if (!IsWindowVisible(child))
                return TRUE;
            wchar_t cls[128]{};
            GetClassNameW(child, cls, 128);
            if (std::wcscmp(cls, L"SHELLDLL_DefView") == 0 ||
                std::wcscmp(cls, L"SysListView32") == 0 ||
                std::wcscmp(cls, L"SysHeader32") == 0)
                return TRUE;
            RECT rc{};
            if (!GetWindowRect(child, &rc))
                return TRUE;
            const QRect r = rectFromWin(rc);
            if (r.width() < 64 || r.height() < 64)
                return TRUE;
            const QRect inter = r.intersected(st.monRect);
            if (inter.isEmpty())
                return TRUE;
            const qint64 area = qint64(inter.width()) * inter.height();
            if (!isExplorerWindow(child)) {
                if (area > st.bestNonExplorerArea) {
                    st.bestNonExplorerArea = area;
                    st.bestNonExplorer = child;
                }
            } else if (area > st.bestVisibleArea) {
                st.bestVisibleArea = area;
                st.bestVisible = child;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&s));

    return s.bestNonExplorer ? s.bestNonExplorer : s.bestVisible;
}

QImage captureHwndViaPrintWindow(HWND hwnd, const QRect &monRect) {
    if (!hwnd || !IsWindow(hwnd))
        return {};
    RECT winRc{};
    if (!GetWindowRect(hwnd, &winRc))
        return {};
    const QRect winRect = rectFromWin(winRc);
    if (winRect.width() < 2 || winRect.height() < 2)
        return {};

    HDC screenDc = GetDC(nullptr);
    if (!screenDc)
        return {};
    HDC memDc = CreateCompatibleDC(screenDc);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = winRect.width();
    bmi.bmiHeader.biHeight = -winRect.height(); // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    HBITMAP dib = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    QImage result;
    if (memDc && dib && bits) {
        HGDIOBJ old = SelectObject(memDc, dib);
        BOOL ok = PrintWindow(hwnd, memDc, PW_RENDERFULLCONTENT);
        if (!ok)
            ok = PrintWindow(hwnd, memDc, 0);
        if (ok) {
            QImage full(winRect.width(), winRect.height(), QImage::Format_RGB32);
            std::memcpy(full.bits(), bits, size_t(winRect.width()) * winRect.height() * 4);
            // If WorkerW spans multiple monitors, crop cleanly to the target monitor.
            if (monRect.isValid() && winRect != monRect) {
                const QRect localCrop = monRect.translated(-winRect.topLeft())
                                            .intersected(QRect(0, 0, full.width(), full.height()));
                if (localCrop.width() >= 2 && localCrop.height() >= 2)
                    result = full.copy(localCrop);
                else
                    result = std::move(full);
            } else {
                result = std::move(full);
            }
        }
        SelectObject(memDc, old);
    }
    if (dib)
        DeleteObject(dib);
    if (memDc)
        DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
    return result;
}

bool imageLooksNonBlank(const QImage &img) {
    if (img.isNull() || img.width() < 2 || img.height() < 2)
        return false;
    const int stepX = std::max(1, img.width() / 16);
    const int stepY = std::max(1, img.height() / 16);
    for (int y = 0; y < img.height(); y += stepY) {
        const auto *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); x += stepX) {
            if ((row[x] & 0x00FFFFFFu) != 0u)
                return true;
        }
    }
    return false;
}

QString currentStaticWallpaperPath() {
    ComScope com;
    Microsoft::WRL::ComPtr<IDesktopWallpaper> wp;
    if (SUCCEEDED(CoCreateInstance(__uuidof(DesktopWallpaper), nullptr, CLSCTX_ALL,
                                   IID_PPV_ARGS(&wp)))) {
        UINT count = 0;
        wp->GetMonitorDevicePathCount(&count);
        LPWSTR monitor = nullptr;
        if (count > 0)
            wp->GetMonitorDevicePathAt(0, &monitor);
        LPWSTR path = nullptr;
        QString result;
        if (SUCCEEDED(wp->GetWallpaper(monitor, &path)) && path)
            result = QString::fromWCharArray(path);
        CoTaskMemFree(path);
        CoTaskMemFree(monitor);
        if (!result.isEmpty() && QFileInfo::exists(result))
            return result;
    }
    const QSettings desktop(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Desktop"),
                            QSettings::NativeFormat);
    const QString regPath = desktop.value(QStringLiteral("WallPaper")).toString();
    if (!regPath.isEmpty() && QFileInfo::exists(regPath))
        return regPath;
    const QString appData = qEnvironmentVariable("APPDATA");
    if (!appData.isEmpty()) {
        const QString transcoded = appData + QStringLiteral("/Microsoft/Windows/Themes/TranscodedWallpaper");
        if (QFileInfo::exists(transcoded))
            return transcoded;
    }
    return {};
}

// Lightweight WGC capture for a top-level HWND (returns false if WGC rejects the HWND,
// e.g. child HWNDs on Windows 11 24H2+, so caller can fall back to PrintWindow).
bool tryCaptureHwndWithWgc(HWND hwnd, const QRect &monRect, double durationSeconds, int fps,
                           const std::function<void(const QImage &, qint64)> &onFrame,
                           const std::function<void(double)> &onProgress,
                           std::atomic<bool> *cancel) {
    if (!hwnd || !wgc::GraphicsCaptureSession::IsSupported())
        return false;
    // WGC CreateForWindow only accepts top-level windows.
    if (GetAncestor(hwnd, GA_ROOT) != hwnd)
        return false;
    try {
        auto factory = winrt::get_activation_factory<wgc::GraphicsCaptureItem,
                                                     IGraphicsCaptureItemInterop>();
        wgc::GraphicsCaptureItem item{nullptr};
        winrt::check_hresult(factory->CreateForWindow(
            hwnd, winrt::guid_of<wgc::GraphicsCaptureItem>(), winrt::put_abi(item)));
        com_ptr<ID3D11Device> device;
        com_ptr<ID3D11DeviceContext> context;
        D3D_FEATURE_LEVEL level{};
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                       D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                       D3D11_SDK_VERSION, device.put(), &level, context.put());
        if (FAILED(hr))
            winrt::check_hresult(D3D11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr,
                0, D3D11_SDK_VERSION, device.put(), &level, context.put()));
        auto dxgi = device.as<IDXGIDevice>();
        com_ptr<IInspectable> inspectable;
        winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(), inspectable.put()));
        auto runtimeDevice = inspectable.as<wdx::Direct3D11::IDirect3DDevice>();
        const auto itemSize = item.Size();
        if (itemSize.Width < 2 || itemSize.Height < 2)
            return false;

        RECT winRc{};
        GetWindowRect(hwnd, &winRc);
        const QRect winRect = rectFromWin(winRc);
        QRect cropRect(0, 0, itemSize.Width, itemSize.Height);
        if (monRect.isValid() && winRect != monRect) {
            const QRect local =
                monRect.translated(-winRect.topLeft()).intersected(cropRect);
            if (local.width() >= 2 && local.height() >= 2)
                cropRect = local;
        }

        auto pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(
            runtimeDevice, wdx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, itemSize);
        std::mutex mtx;
        std::condition_variable cv;
        bool hasFrame = false;
        com_ptr<ID3D11Texture2D> staging;
        auto token = pool.FrameArrived([&](auto &&, auto &&) {
            {
                std::lock_guard lock(mtx);
                hasFrame = true;
            }
            cv.notify_one();
        });
        auto session = pool.CreateCaptureSession(item);
        session.IsCursorCaptureEnabled(false);
        session.StartCapture();

        const auto startWall = std::chrono::steady_clock::now();
        const bool singleShot = (durationSeconds <= 0.0);
        const double frameInterval = 1.0 / std::max(fps, 1);
        int capturedCount = 0;
        double nextCaptureSec = 0.0;

        auto readOneFrame = [&]() -> std::optional<std::pair<QImage, qint64>> {
            auto frame = pool.TryGetNextFrame();
            if (!frame)
                return std::nullopt;
            while (auto newer = pool.TryGetNextFrame()) {
                frame.Close();
                frame = std::move(newer);
            }
            const auto content = frame.ContentSize();
            const qint64 t100ns = frame.SystemRelativeTime().count();
            auto access = frame.Surface().as<
                ::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
            com_ptr<ID3D11Texture2D> tex;
            winrt::check_hresult(
                access->GetInterface(winrt::guid_of<ID3D11Texture2D>(), tex.put_void()));
            D3D11_TEXTURE2D_DESC desc{};
            tex->GetDesc(&desc);
            if (!staging) {
                D3D11_TEXTURE2D_DESC stDesc = desc;
                stDesc.Usage = D3D11_USAGE_STAGING;
                stDesc.BindFlags = 0;
                stDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                stDesc.MiscFlags = 0;
                winrt::check_hresult(device->CreateTexture2D(&stDesc, nullptr, staging.put()));
            }
            context->CopyResource(staging.get(), tex.get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            winrt::check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
            const int availW = std::min(int(desc.Width), content.Width);
            const int availH = std::min(int(desc.Height), content.Height);
            const QRect active = cropRect.intersected(QRect(0, 0, availW, availH));
            QImage img;
            if (active.width() >= 2 && active.height() >= 2) {
                img = QImage(active.width(), active.height(), QImage::Format_RGB32);
                const char *srcBase =
                    static_cast<const char *>(mapped.pData) + active.top() * mapped.RowPitch +
                    active.left() * 4;
                for (int y = 0; y < active.height(); ++y)
                    std::memcpy(img.scanLine(y), srcBase + y * mapped.RowPitch,
                                size_t(active.width()) * 4);
            }
            context->Unmap(staging.get(), 0);
            frame.Close();
            if (img.isNull())
                return std::nullopt;
            return std::make_pair(std::move(img), t100ns);
        };

        while (true) {
            if (cancel && cancel->load(std::memory_order_relaxed))
                break;
            const double elapsed =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - startWall).count();
            if (capturedCount == 0 && elapsed > 1.2)
                break; // No frame arrived from WGC -> fall back to PrintWindow.
            if (!singleShot && elapsed >= durationSeconds)
                break;
            {
                std::unique_lock lock(mtx);
                cv.wait_for(lock, std::chrono::milliseconds(30), [&] { return hasFrame; });
                hasFrame = false;
            }
            if (auto sample = readOneFrame()) {
                if (capturedCount == 0 && !imageLooksNonBlank(sample->first))
                    continue;
                if (singleShot || elapsed >= nextCaptureSec - 0.004) {
                    onFrame(sample->first, sample->second);
                    ++capturedCount;
                    nextCaptureSec = capturedCount * frameInterval;
                    if (singleShot)
                        break;
                    if (onProgress && durationSeconds > 0.0)
                        onProgress(std::clamp(elapsed / durationSeconds, 0.0, 1.0));
                }
            }
        }

        pool.FrameArrived(token);
        session.Close();
        pool.Close();
        return capturedCount > 0;
    } catch (...) {
        return false;
    }
}

} // namespace

namespace LiveDesktopWallpaperCapture {

LiveWallpaperTarget findLiveWallpaperWindow(HMONITOR monitor) {
    LiveWallpaperTarget result;
    result.monitorRect = primaryMonitorRect(monitor);

    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman)
        return result;

    // 1. Windows 11 24H2 / Build 26xxx layout: Progman directly hosts SHELLDLL_DefView AND
    //    child WorkerW / third-party live wallpaper renderer windows behind it.
    if (HWND childRenderer = findBestRendererChild(progman, result.monitorRect)) {
        result.hwnd = childRenderer;
        result.isDynamic = !isExplorerWindow(childRenderer);
        if (result.isDynamic)
            return result;
    }

    // 2. Windows 10 & Windows 11 22H2/23H2 layout: a top-level WorkerW holds SHELLDLL_DefView,
    //    and the immediately following top-level WorkerW sibling hosts Wallpaper Engine / Lively.
    HWND defViewHost = nullptr;
    EnumWindows(
        [](HWND top, LPARAM lp) -> BOOL {
            if (FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr)) {
                *reinterpret_cast<HWND *>(lp) = top;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&defViewHost));

    if (defViewHost) {
        HWND workerW = FindWindowExW(nullptr, defViewHost, L"WorkerW", nullptr);
        if (workerW && IsWindowVisible(workerW)) {
            if (HWND renderer = findBestRendererChild(workerW, result.monitorRect)) {
                result.hwnd = renderer;
                result.isDynamic = !isExplorerWindow(renderer);
                return result;
            }
            result.hwnd = workerW;
            result.isDynamic = !isExplorerWindow(workerW);
            return result;
        }
    }

    // 3. Fallback: if Progman has a raised child WorkerW (static/animated Windows 11 wallpaper),
    //    use it.
    if (!result.hwnd) {
        HWND childWorker = FindWindowExW(progman, nullptr, L"WorkerW", nullptr);
        if (childWorker && IsWindowVisible(childWorker))
            result.hwnd = childWorker;
        else
            result.hwnd = progman;
    }
    return result;
}

QImage captureStaticImage(QString *errorOut) {
    ComScope com;
    const LiveWallpaperTarget target = findLiveWallpaperWindow();
    if (target.isDynamic && target.hwnd) {
        QImage captured;
        tryCaptureHwndWithWgc(
            target.hwnd, target.monitorRect, 0.0, 30,
            [&](const QImage &img, qint64) { captured = img; }, nullptr, nullptr);
        if (imageLooksNonBlank(captured))
            return captured;
        captured = captureHwndViaPrintWindow(target.hwnd, target.monitorRect);
        if (imageLooksNonBlank(captured))
            return captured;
    }

    // Standard static Windows desktop wallpaper: load original full-resolution file directly.
    const QString staticPath = currentStaticWallpaperPath();
    if (!staticPath.isEmpty()) {
        QImage img(staticPath);
        if (!img.isNull())
            return img;
    }

    // Last resort: capture Progman/WorkerW directly.
    if (target.hwnd) {
        QImage fallback = captureHwndViaPrintWindow(target.hwnd, target.monitorRect);
        if (!fallback.isNull())
            return fallback;
    }

    if (errorOut)
        *errorOut = QStringLiteral("无法读取当前桌面壁纸。");
    return {};
}

bool captureDynamicVideo(const QString &outputMp4Path, double durationSeconds, int fps,
                         std::function<void(double)> onProgress, std::atomic<bool> *cancel,
                         QString *errorOut) {
    ComScope com;
    if (outputMp4Path.isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("无效的输出路径。");
        return false;
    }
    const LiveWallpaperTarget target = findLiveWallpaperWindow();
    if (!target.hwnd) {
        if (errorOut)
            *errorOut = QStringLiteral("未找到当前桌面壁纸窗口。");
        return false;
    }
    const double clampedDuration = std::clamp(durationSeconds, 2.0, 20.0);
    const int clampedFps = std::clamp(fps, 15, 60);

    try {
        std::unique_ptr<VideoWriter> writer;
        auto writeFrame = [&](const QImage &img, qint64 t100ns) {
            if (img.isNull() || img.width() < 2 || img.height() < 2)
                return;
            if (!writer) {
                QSize outSize(img.width() & ~1, img.height() & ~1);
                writer = std::make_unique<VideoWriter>(outputMp4Path, outSize);
            }
            writer->append(img, t100ns);
        };

        // 1. Prefer GPU WGC capture when the live wallpaper window is top-level.
        bool ok = tryCaptureHwndWithWgc(target.hwnd, target.monitorRect, clampedDuration,
                                        clampedFps, writeFrame, onProgress, cancel);
        if (ok && writer) {
            writer->finish(hostTime100ns());
            if (onProgress)
                onProgress(1.0);
            return true;
        }
        writer.reset();

        // 2. Fallback for child HWNDs (e.g. Wallpaper Engine under Progman on Win11 24H2+):
        //    paced PrintWindow(..., PW_RENDERFULLCONTENT) -> BT.709 H.264 MP4.
        const int totalFrames = std::max(1, int(std::lround(clampedDuration * clampedFps)));
        const auto framePeriod = std::chrono::microseconds(1000000 / clampedFps);
        const auto startWall = std::chrono::steady_clock::now();
        int written = 0;
        for (int i = 0; i < totalFrames; ++i) {
            if (cancel && cancel->load(std::memory_order_relaxed))
                return false;
            const auto nextDue = startWall + framePeriod * i;
            const auto now = std::chrono::steady_clock::now();
            if (nextDue > now)
                std::this_thread::sleep_until(nextDue);
            QImage frame = captureHwndViaPrintWindow(target.hwnd, target.monitorRect);
            if (!frame.isNull()) {
                writeFrame(frame, hostTime100ns());
                ++written;
            }
            if (onProgress)
                onProgress(std::clamp(double(i + 1) / double(totalFrames), 0.0, 1.0));
        }
        if (written > 0 && writer) {
            writer->finish(hostTime100ns());
            return true;
        }
        if (errorOut)
            *errorOut = QStringLiteral("未能从当前桌面壁纸采集到有效画面。");
        return false;
    } catch (const std::exception &ex) {
        if (errorOut)
            *errorOut = QString::fromUtf8(ex.what());
        return false;
    }
}

} // namespace LiveDesktopWallpaperCapture
} // namespace dogsc
