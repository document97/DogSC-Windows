#include "WindowsScreenRecorder.h"
#include "CaptureMediaSink.h"
#include "D3D11HardwareAdapter.h"
#include "DesktopSurfaceMask.h"
#include "SystemAudioCapture.h"
#include <QElapsedTimer>
#include <QRegularExpression>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <thread>
#include <d3d11_4.h>
#include <dxgi.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Graphics.DirectX.h>
namespace dogsc {
namespace wgc = winrt::Windows::Graphics::Capture;
namespace wdx = winrt::Windows::Graphics::DirectX;
using winrt::com_ptr;
namespace {
using K = ScreenRecorderError::Kind;
// Display ids are the n of "\\.\DISPLAYn", stable across enumeration order.
HMONITOR monitorForDisplayId(quint32 id) {
    struct Search {
        quint32 id;
        HMONITOR found = nullptr;
    } search{id};
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM opaque) -> BOOL {
            auto &s = *reinterpret_cast<Search *>(opaque);
            MONITORINFOEXW info{};
            info.cbSize = sizeof(info);
            GetMonitorInfoW(monitor, &info);
            const auto match = QRegularExpression(QStringLiteral("DISPLAY(\\d+)$"))
                                   .match(QString::fromWCharArray(info.szDevice));
            if (match.hasMatch() && match.captured(1).toUInt() == s.id) {
                s.found = monitor;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&search));
    return search.found;
}
QSize monitorPixelSize(HMONITOR monitor) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(monitor, &info);
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode))
        return QSize(int(mode.dmPelsWidth), int(mode.dmPelsHeight));
    return QSize(info.rcMonitor.right - info.rcMonitor.left,
                 info.rcMonitor.bottom - info.rcMonitor.top);
}
} // namespace

struct WindowsScreenRecorder::Run {
    ScreenRecorderRunToken token;
    QString outputPath;
    com_ptr<ID3D11Device> device;
    com_ptr<ID3D11DeviceContext> context;
    wdx::Direct3D11::IDirect3DDevice runtimeDevice{nullptr};
    wgc::GraphicsCaptureItem item{nullptr};
    wgc::Direct3D11CaptureFramePool pool{nullptr};
    wgc::GraphicsCaptureSession session{nullptr};
    winrt::event_token closedToken{};
    winrt::Windows::Graphics::SizeInt32 poolSize{};
    std::optional<QRect> crop; // area recordings, in source pixels
    HMONITOR monitor = nullptr;
    QRect monitorRect;
    bool isWindowCapture = false;
    std::atomic<bool> hidesDesktopFiles = false;
    std::atomic<bool> hidesDock = false;
    std::atomic<bool> maskDirty = true;
    com_ptr<ID3D11Texture2D> cleanWallpaperTex;
    QSize cleanWallpaperSize;
    bool wallpaperAttempted = false;
    std::mutex maskMutex;
    std::condition_variable maskCv;
    std::thread maskThread;
    QRect maskSourceRect;
    bool maskSourceValid = false;
    QVector<QRect> cachedMaskRects;
    struct TexturePool {
        std::mutex mutex;
        std::vector<com_ptr<ID3D11Texture2D>> freeList;
        UINT width = 0, height = 0;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        com_ptr<ID3D11Texture2D> acquire(ID3D11Device *dev, const D3D11_TEXTURE2D_DESC &srcDesc,
                                         UINT w, UINT h) {
            std::lock_guard lock(mutex);
            if (width != w || height != h || format != srcDesc.Format) {
                freeList.clear();
                width = w;
                height = h;
                format = srcDesc.Format;
            }
            if (!freeList.empty()) {
                auto tex = std::move(freeList.back());
                freeList.pop_back();
                return tex;
            }
            D3D11_TEXTURE2D_DESC copy = srcDesc;
            copy.Width = w;
            copy.Height = h;
            copy.MipLevels = copy.ArraySize = 1;
            copy.Usage = D3D11_USAGE_DEFAULT;
            copy.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            copy.CPUAccessFlags = copy.MiscFlags = 0;
            com_ptr<ID3D11Texture2D> tex;
            winrt::check_hresult(dev->CreateTexture2D(&copy, nullptr, tex.put()));
            return tex;
        }
        void release(com_ptr<ID3D11Texture2D> tex) {
            if (!tex) return;
            D3D11_TEXTURE2D_DESC d{};
            tex->GetDesc(&d);
            std::lock_guard lock(mutex);
            if (d.Width == width && d.Height == height && d.Format == format && freeList.size() < 24)
                freeList.push_back(std::move(tex));
        }
    };
    int targetFrameRate = 60;
    bool hasNextTargetTime = false;
    double nextTargetHostTime = 0;
    std::shared_ptr<TexturePool> texturePool = std::make_shared<TexturePool>();
    std::shared_ptr<D3D11CaptureFrame> lastFrame;
    double lastFrameHostTime = 0;
    std::chrono::steady_clock::time_point lastFrameSteady{};
    std::mutex receiveMutex;
    std::mutex keepaliveMutex;
    std::condition_variable keepaliveCv;
    std::thread keepaliveThread;
    std::atomic<bool> stopping = false;
    std::atomic<bool> paused = false;
    std::unique_ptr<CaptureOutput> output;
    std::unique_ptr<SystemAudioCapture> audio;

    void ensureCleanWallpaper() {
        if (wallpaperAttempted || isWindowCapture || !monitor || !device)
            return;
        wallpaperAttempted = true;
        const DesktopWallpaperSpec spec = DesktopSurfaceWin::queryMonitorWallpaper(monitor);
        if (spec.monitorRect.isValid())
            monitorRect = spec.monitorRect;
        const QImage clean = renderCleanDesktopWallpaper(spec);
        if (clean.isNull() || clean.width() <= 0 || clean.height() <= 0)
            return;
        const QImage argb =
            clean.format() == QImage::Format_ARGB32 ? clean : clean.convertToFormat(QImage::Format_ARGB32);
        D3D11_TEXTURE2D_DESC wpDesc{};
        wpDesc.Width = UINT(argb.width());
        wpDesc.Height = UINT(argb.height());
        wpDesc.MipLevels = 1;
        wpDesc.ArraySize = 1;
        wpDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        wpDesc.SampleDesc.Count = 1;
        wpDesc.Usage = D3D11_USAGE_IMMUTABLE;
        wpDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = argb.constBits();
        init.SysMemPitch = UINT(argb.bytesPerLine());
        com_ptr<ID3D11Texture2D> tex;
        if (SUCCEEDED(device->CreateTexture2D(&wpDesc, &init, tex.put()))) {
            cleanWallpaperTex = std::move(tex);
            cleanWallpaperSize = argb.size();
        }
    }

    void seedInitialSurfaceMask(const QRect &source) {
        if (isWindowCapture || !monitor || source.width() < 2 || source.height() < 2)
            return;
        const bool hideFiles = hidesDesktopFiles.load(std::memory_order_relaxed);
        const bool hideTaskbar = hidesDock.load(std::memory_order_relaxed);
        if (!hideFiles && !hideTaskbar)
            return;
        ensureCleanWallpaper();
        const auto icons = hideFiles ? DesktopSurfaceWin::queryDesktopIconRects() : QVector<QRect>{};
        const auto bars = hideTaskbar ? DesktopSurfaceWin::queryTaskbarRects() : QVector<QRect>{};
        const auto occluders =
            hideFiles ? DesktopSurfaceWin::queryOccludingWindowRects(monitorRect, GetCurrentProcessId())
                      : QVector<QRect>{};
        auto rects = computeVisibleDesktopMaskRects(monitorRect, icons, bars, occluders, source,
                                                    hideFiles, hideTaskbar);
        {
            std::lock_guard lock(maskMutex);
            maskSourceRect = source;
            maskSourceValid = true;
            cachedMaskRects = std::move(rects);
            maskDirty.store(false, std::memory_order_relaxed);
        }
    }

    void startMaskWorker() {
        if (isWindowCapture || !monitor || maskThread.joinable())
            return;
        maskThread = std::thread([this] {
            // Run desktop icon / window occlusion IPC off the WGC capture callback so
            // explorer.exe or DWM latency never stalls high-FPS game recording.
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            QVector<QRect> cachedIcons;
            QElapsedTimer iconRefreshTimer;
            while (!stopping.load(std::memory_order_relaxed)) {
                const bool hideFiles = hidesDesktopFiles.load(std::memory_order_relaxed);
                const bool hideTaskbar = hidesDock.load(std::memory_order_relaxed);
                QRect source;
                bool hasSource = false;
                {
                    std::lock_guard lock(maskMutex);
                    source = maskSourceRect;
                    hasSource = maskSourceValid;
                }
                if ((hideFiles || hideTaskbar) && hasSource) {
                    const bool dirty = maskDirty.exchange(false, std::memory_order_relaxed);
                    if (hideFiles &&
                        (dirty || !iconRefreshTimer.isValid() || iconRefreshTimer.elapsed() >= 3000)) {
                        cachedIcons = DesktopSurfaceWin::queryDesktopIconRects();
                        iconRefreshTimer.restart();
                    }
                    const auto bars =
                        hideTaskbar ? DesktopSurfaceWin::queryTaskbarRects() : QVector<QRect>{};
                    const auto occluders =
                        hideFiles ? DesktopSurfaceWin::queryOccludingWindowRects(
                                        monitorRect, GetCurrentProcessId())
                                  : QVector<QRect>{};
                    auto rects = computeVisibleDesktopMaskRects(
                        monitorRect, cachedIcons, bars, occluders, source, hideFiles, hideTaskbar);
                    {
                        std::lock_guard lock(maskMutex);
                        if (maskSourceRect == source)
                            cachedMaskRects = std::move(rects);
                    }
                }
                std::unique_lock lock(maskMutex);
                const auto waitMs = (hideFiles || hideTaskbar) ? std::chrono::milliseconds(100)
                                                               : std::chrono::milliseconds(500);
                maskCv.wait_for(lock, waitMs, [this] {
                    return stopping.load(std::memory_order_relaxed) ||
                           maskDirty.load(std::memory_order_relaxed);
                });
            }
        });
    }

    void applySurfaceMask(ID3D11Texture2D *target, const QRect &source) {
        if (isWindowCapture || !monitor)
            return;
        const bool hideFiles = hidesDesktopFiles.load(std::memory_order_relaxed);
        const bool hideTaskbar = hidesDock.load(std::memory_order_relaxed);
        if (!hideFiles && !hideTaskbar)
            return;
        ensureCleanWallpaper();
        if (!cleanWallpaperTex || cleanWallpaperSize.isEmpty())
            return;
        QVector<QRect> rects;
        bool sourceChanged = false;
        {
            std::lock_guard lock(maskMutex);
            if (!maskSourceValid || maskSourceRect != source) {
                maskSourceRect = source;
                maskSourceValid = true;
                maskDirty.store(true, std::memory_order_relaxed);
                sourceChanged = true;
            }
            rects = cachedMaskRects;
        }
        if (sourceChanged)
            maskCv.notify_one();
        for (const QRect &r : rects) {
            const int dstX = r.left();
            const int dstY = r.top();
            const int srcX = source.left() + dstX;
            const int srcY = source.top() + dstY;
            if (dstX < 0 || dstY < 0 || srcX < 0 || srcY < 0)
                continue;
            const int w = std::min({r.width(), source.width() - dstX, cleanWallpaperSize.width() - srcX});
            const int h = std::min({r.height(), source.height() - dstY, cleanWallpaperSize.height() - srcY});
            if (w <= 0 || h <= 0)
                continue;
            const D3D11_BOX wpBox{UINT(srcX), UINT(srcY), 0, UINT(srcX + w), UINT(srcY + h), 1};
            context->CopySubresourceRegion(target, 0, UINT(dstX), UINT(dstY), 0,
                                           cleanWallpaperTex.get(), 0, &wpBox);
        }
    }

    void startKeepalive() {
        keepaliveThread = std::thread([this] {
            for (;;) {
                {
                    std::unique_lock lock(keepaliveMutex);
                    keepaliveCv.wait_for(lock, std::chrono::milliseconds(250),
                                         [this] { return stopping.load(); });
                    if (stopping.load()) return;
                }
                std::lock_guard lock(receiveMutex);
                if (stopping.load() || paused.load() || !lastFrame || !output) continue;
                const auto now = std::chrono::steady_clock::now();
                const double sinceLast =
                    std::chrono::duration<double>(now - lastFrameSteady).count();
                if (sinceLast < 0.5) continue;
                // Keep 10 ms margin behind live QPC so an arriving real WGC frame is never earlier.
                const double keepTime = lastFrameHostTime + sinceLast - 0.01;
                if (keepTime <= lastFrameHostTime) continue;
                lastFrameHostTime = keepTime;
                lastFrameSteady = now - std::chrono::milliseconds(10);
                output->submitVideo({keepTime, true, lastFrame});
            }
        });
    }

    void receive() {
        std::lock_guard lock(receiveMutex);
        if (stopping) return;
        try {
            auto frame = pool.TryGetNextFrame();
            if (!frame) return;
            // Drain queued WGC frames so high-refresh displays never build up capture latency.
            while (auto newer = pool.TryGetNextFrame()) {
                frame.Close();
                frame = std::move(newer);
            }
            const auto content = frame.ContentSize();
            const double hostTime = double(frame.SystemRelativeTime().count()) / 1e7;
            const bool needRecreate =
                content.Width > 0 && content.Height > 0 &&
                (content.Width != poolSize.Width || content.Height != poolSize.Height);
            // Phase-locked target FPS pacer: avoids redundant GPU copy/encode when monitor Hz
            // exceeds target FPS (e.g. 120/165 Hz monitor recording at 24/30/45/60/90 fps).
            const double interval = 1.0 / double(std::max(targetFrameRate, 1));
            const double tolerance = std::min(interval * 0.35, 0.004);
            if (hasNextTargetTime) {
                if (hostTime + tolerance < nextTargetHostTime) {
                    frame.Close();
                    if (needRecreate) {
                        poolSize = content;
                        pool.Recreate(runtimeDevice,
                                      wdx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 4, poolSize);
                    }
                    return;
                }
                if (hostTime - nextTargetHostTime > interval * 1.5)
                    nextTargetHostTime = hostTime + interval;
                else
                    nextTargetHostTime += interval;
            } else {
                hasNextTargetTime = true;
                nextTargetHostTime = hostTime + interval;
            }
            auto access = frame.Surface().as<
                ::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
            com_ptr<ID3D11Texture2D> surface;
            winrt::check_hresult(access->GetInterface(winrt::guid_of<ID3D11Texture2D>(),
                                                      surface.put_void()));
            D3D11_TEXTURE2D_DESC desc{};
            surface->GetDesc(&desc);
            QRect source(0, 0, std::min(int(desc.Width), content.Width),
                         std::min(int(desc.Height), content.Height));
            if (crop) source &= *crop;
            source.setWidth(source.width() & ~1);
            source.setHeight(source.height() & ~1);
            if (source.width() >= 2 && source.height() >= 2) {
                auto target = texturePool->acquire(device.get(), desc, UINT(source.width()),
                                                   UINT(source.height()));
                const D3D11_BOX box{UINT(source.left()), UINT(source.top()), 0,
                                    UINT(source.left() + source.width()),
                                    UINT(source.top() + source.height()), 1};
                context->CopySubresourceRegion(target.get(), 0, 0, 0, 0, surface.get(), 0, &box);
                // Release the WGC swapchain buffer immediately after the GPU copy.
                frame.Close();
                applySurfaceMask(target.get(), source);
                std::weak_ptr<TexturePool> weakPool = texturePool;
                auto payload = std::shared_ptr<D3D11CaptureFrame>(
                    new D3D11CaptureFrame{std::move(target)},
                    [weakPool](D3D11CaptureFrame *f) {
                        if (f) {
                            if (auto p = weakPool.lock()) p->release(std::move(f->texture));
                            delete f;
                        }
                    });
                lastFrame = payload;
                lastFrameHostTime = hostTime;
                lastFrameSteady = std::chrono::steady_clock::now();
                output->submitVideo({hostTime, true, std::move(payload)});
            } else {
                frame.Close();
            }
            if (needRecreate) {
                poolSize = content;
                pool.Recreate(runtimeDevice, wdx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 4,
                              poolSize);
            }
        } catch (const winrt::hresult_error &) {
            // A lost frame is measured by the output's interval diagnostics.
        }
    }
    void shutdownCapture() {
        {
            std::lock_guard lock(receiveMutex);
            if (!stopping) {
                // Close out a static tail so video duration matches wall/audio stop time.
                if (!paused.load() && lastFrame && output) {
                    const double sinceLast =
                        std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                                      lastFrameSteady)
                            .count();
                    if (sinceLast >= 0.05)
                        output->submitVideo({lastFrameHostTime + sinceLast, true, lastFrame});
                }
                stopping = true;
                lastFrame.reset();
            }
        }
        {
            std::lock_guard lock(keepaliveMutex);
        }
        keepaliveCv.notify_all();
        if (keepaliveThread.joinable()) keepaliveThread.join();
        {
            std::lock_guard lock(maskMutex);
        }
        maskCv.notify_all();
        if (maskThread.joinable()) maskThread.join();
        if (item && closedToken) item.Closed(closedToken);
        if (session) session.Close();
        if (pool) pool.Close();
        if (audio) audio->stop();
    }
};

WindowsScreenRecorder::WindowsScreenRecorder() = default;

WindowsScreenRecorder::~WindowsScreenRecorder() {
    if (m_run) m_run->shutdownCapture();
}

QSize WindowsScreenRecorder::encodedSize(QSize source, const CaptureConfiguration &configuration) {
    QSize size = applyCaptureResolutionLimit(source, configuration.captureResolutionLimit);
    if (configuration.captureCodec == CaptureCodec::h264) size = h264Compatible(size);
    return QSize(std::max(size.width() & ~1, 2), std::max(size.height() & ~1, 2));
}

ScreenRecordingStart WindowsScreenRecorder::start(const RecordingRun &recording,
                                                  const QString &outputPath,
                                                  UnexpectedStop onUnexpectedStop) {
    const auto &configuration = recording.plan.configuration;
    if (configuration.source == CaptureSource::device)
        throw ScreenRecorderError(K::unsupportedSource);
    ScreenRecorderRunToken token;
    {
        QMutexLocker lock(&m_mutex);
        const auto begun = m_safety.begin(recording.id);
        if (std::holds_alternative<ScreenRecorderRunAlreadyActive>(begun))
            throw ScreenRecorderError(K::alreadyActive);
        token = std::get<ScreenRecorderRunToken>(begun);
    }
    auto run = std::make_shared<Run>();
    run->token = token;
    run->outputPath = outputPath;
    auto fail = [&](auto &&error) {
        run->shutdownCapture();
        run->output.reset();
        QMutexLocker lock(&m_mutex);
        m_safety.end(token);
        throw error;
    };
    try {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (const winrt::hresult_error &) {
            // Already in an apartment (the GUI thread is STA): WGC works in either.
        }
        if (!wgc::GraphicsCaptureSession::IsSupported()) throw ScreenRecorderError(K::permissionDenied);

        // Resolve target monitor first so we create the D3D11 capture/encode device on
        // the GPU owning that monitor (zero cross-GPU PCIe copy on Optimus/hybrid laptops,
        // and skips virtual/DisplayLink adapters that lack hardware video encoding).
        HMONITOR targetMonitor = nullptr;
        HWND targetWindow = nullptr;
        if (configuration.source == CaptureSource::window) {
            targetWindow = reinterpret_cast<HWND>(quintptr(configuration.windowId.value_or(0)));
            if (!targetWindow || !IsWindow(targetWindow)) throw ScreenRecorderError(K::noWindow);
            targetMonitor = MonitorFromWindow(targetWindow, MONITOR_DEFAULTTONEAREST);
        } else {
            if (!configuration.displayId) throw ScreenRecorderError(K::noDisplay);
            targetMonitor = monitorForDisplayId(*configuration.displayId);
            if (!targetMonitor) throw ScreenRecorderError(K::displayUnavailable);
        }

        const GUID encoderSubtype =
            configuration.captureCodec == CaptureCodec::h264 ? MFVideoFormat_H264
                                                             : MFVideoFormat_HEVC;
        auto hwDevice = createHardwareVideoDevice(
            {HardwareVideoWorkload::capture, targetMonitor, encoderSubtype});
        if (!hwDevice) {
            // Fallback to default hardware device creation if DXGI enumeration returned nothing.
            static constexpr D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1,
                                                           D3D_FEATURE_LEVEL_11_0};
            winrt::check_hresult(D3D11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, levels,
                UINT(std::size(levels)), D3D11_SDK_VERSION, run->device.put(), nullptr,
                run->context.put()));
            if (auto multithread = run->device.try_as<ID3D11Multithread>())
                multithread->SetMultithreadProtected(TRUE);
        } else {
            run->device = std::move(hwDevice->device);
            run->context = std::move(hwDevice->context);
        }
        const auto dxgi = run->device.as<IDXGIDevice>();
        com_ptr<IInspectable> inspectable;
        winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(), inspectable.put()));
        run->runtimeDevice = inspectable.as<wdx::Direct3D11::IDirect3DDevice>();

        const auto interop = winrt::get_activation_factory<wgc::GraphicsCaptureItem,
                                                           IGraphicsCaptureItemInterop>();
        QSize sourceSize;
        std::optional<quint32> audioProcess;
        bool audioExcludeProcess = false;
        if (configuration.systemAudioScope == SystemAudioScope::selectedApplication &&
            configuration.systemAudioProcessId) {
            audioProcess = configuration.systemAudioProcessId;
            audioExcludeProcess = false;
        } else if (configuration.systemAudioScope == SystemAudioScope::excludeApplication &&
                   configuration.systemAudioProcessId) {
            audioProcess = configuration.systemAudioProcessId;
            audioExcludeProcess = true;
        }
        if (configuration.source == CaptureSource::window) {
            run->isWindowCapture = true;
            winrt::check_hresult(interop->CreateForWindow(
                targetWindow, winrt::guid_of<wgc::GraphicsCaptureItem>(), winrt::put_abi(run->item)));
            sourceSize = QSize(run->item.Size().Width, run->item.Size().Height);
            if (!audioProcess &&
                (configuration.systemAudioScope == SystemAudioScope::selectedApplication ||
                 configuration.systemAudioScope == SystemAudioScope::excludeApplication)) {
                DWORD pid = 0;
                GetWindowThreadProcessId(targetWindow, &pid);
                if (pid) {
                    audioProcess = pid;
                    audioExcludeProcess =
                        (configuration.systemAudioScope == SystemAudioScope::excludeApplication);
                }
            }
        } else {
            const HMONITOR monitor = targetMonitor;
            run->monitor = monitor;
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(monitor, &mi)) {
                run->monitorRect = QRect(mi.rcMonitor.left, mi.rcMonitor.top,
                                         mi.rcMonitor.right - mi.rcMonitor.left,
                                         mi.rcMonitor.bottom - mi.rcMonitor.top);
            }
            run->hidesDesktopFiles.store(configuration.hidesDesktopFiles, std::memory_order_relaxed);
            run->hidesDock.store(configuration.hidesDock, std::memory_order_relaxed);
            if (configuration.hidesDesktopFiles || configuration.hidesDock)
                run->ensureCleanWallpaper();
            winrt::check_hresult(interop->CreateForMonitor(
                monitor, winrt::guid_of<wgc::GraphicsCaptureItem>(), winrt::put_abi(run->item)));
            sourceSize = monitorPixelSize(monitor);
            if (configuration.source == CaptureSource::area) {
                if (!configuration.area) throw ScreenRecorderError(K::invalidArea);
                const auto area = configuration.area->constrained();
                const QRect crop(int(std::lround(area.x * sourceSize.width())),
                                 int(std::lround(area.y * sourceSize.height())),
                                 int(std::lround(area.width * sourceSize.width())),
                                 int(std::lround(area.height * sourceSize.height())));
                if (crop.width() < 2 || crop.height() < 2) throw ScreenRecorderError(K::invalidArea);
                run->crop = crop;
                sourceSize = crop.size();
            }
        }
        const QSize encoded = encodedSize(sourceSize, configuration);
        const std::optional<CaptureAudioFormat> audioFormat =
            configuration.recordsSystemAudio ? std::optional(SystemAudioCapture::format)
                                             : std::nullopt;
        const bool compactWindowHevc =
            configuration.source == CaptureSource::window && configuration.windowCaptureCompactHevc;
        auto sink = makeMediaFoundationCaptureSink({outputPath, run->device, encoded,
                                                    configuration.captureFrameRate,
                                                    configuration.captureCodec == CaptureCodec::h264
                                                        ? CaptureCodec::h264
                                                        : CaptureCodec::hevc,
                                                    audioFormat, compactWindowHevc});
        const QUuid runId = recording.id;
        auto terminal = [this, runId, token, onUnexpectedStop](const QString &message) {
            {
                QMutexLocker lock(&m_mutex);
                if (!m_safety.claimTerminal(message, token) &&
                    !m_safety.deferTerminalDuringStart(message, token))
                    return;
            }
            if (onUnexpectedStop) onUnexpectedStop(runId, message);
        };
        run->output = std::make_unique<CaptureOutput>(
            std::move(sink), configuration.captureFrameRate, token,
            [terminal](const CaptureOutputTerminalEvent &event) { terminal(event.message); });

        run->targetFrameRate = std::max(configuration.captureFrameRate, 1);
        run->poolSize = run->item.Size();
        run->pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(
            run->runtimeDevice, wdx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 4, run->poolSize);
        std::weak_ptr<Run> weak = run;
        run->pool.FrameArrived([weak](auto &&, auto &&) {
            if (auto strong = weak.lock()) strong->receive();
        });
        const bool isWindow = configuration.source == CaptureSource::window;
        run->closedToken = run->item.Closed([terminal, isWindow](auto &&, auto &&) {
            terminal(ScreenRecorderError::message(
                isWindow ? K::noWindow : K::displayUnavailable, {}));
        });
        run->session = run->pool.CreateCaptureSession(run->item);
        // DogSC draws its own cursor from the pointer track.
        run->session.IsCursorCaptureEnabled(false);
        if (winrt::Windows::Foundation::Metadata::ApiInformation::IsPropertyPresent(
                L"Windows.Graphics.Capture.GraphicsCaptureSession", L"IsBorderRequired"))
            run->session.IsBorderRequired(false);
        {
            QMutexLocker lock(&m_mutex);
            m_safety.registerStreams(quintptr(run.get()), std::nullopt, token);
            m_run = run;
        }
        if (audioFormat) {
            run->audio = std::make_unique<SystemAudioCapture>();
            CaptureOutput *output = run->output.get();
            try {
                run->audio->start(audioProcess, [output](CaptureAudioSample sample) {
                    output->submitAudio(std::move(sample));
                }, audioExcludeProcess);
            } catch (const std::exception &) {
                run->audio.reset(); // the screen recording proceeds without system audio
            }
        }
        if (!run->isWindowCapture) {
            QRect initialSource(0, 0, run->poolSize.Width, run->poolSize.Height);
            if (run->crop) initialSource &= *run->crop;
            initialSource.setWidth(initialSource.width() & ~1);
            initialSource.setHeight(initialSource.height() & ~1);
            run->seedInitialSurfaceMask(initialSource);
        }
        run->startMaskWorker();
        run->session.StartCapture();
        run->startKeepalive();
        const double firstWall = run->output->waitForFirstFrame();
        {
            QMutexLocker lock(&m_mutex);
            if (auto deferred = m_safety.terminalError(recording.id))
                throw ScreenRecorderError(K::recordingFailed, *deferred);
            m_safety.markCapturing(token);
        }
        return {firstWall, run->output->firstFrameHostTime().value_or(0), encoded};
    } catch (const ScreenRecorderError &error) {
        {
            QMutexLocker lock(&m_mutex);
            if (m_run == run) m_run.reset();
        }
        fail(error);
    } catch (const winrt::hresult_error &error) {
        {
            QMutexLocker lock(&m_mutex);
            if (m_run == run) m_run.reset();
        }
        fail(ScreenRecorderError(K::recordingFailed,
                                 QString::fromStdWString(std::wstring(error.message()))));
    } catch (const std::exception &error) {
        {
            QMutexLocker lock(&m_mutex);
            if (m_run == run) m_run.reset();
        }
        fail(ScreenRecorderError(K::recordingFailed, QString::fromUtf8(error.what())));
    }
    return {};
}

void WindowsScreenRecorder::setPaused(const QUuid &runId, bool paused) {
    std::shared_ptr<Run> run;
    {
        QMutexLocker lock(&m_mutex);
        if (m_safety.activeRunId() != runId || !m_run) throw ScreenRecorderError(K::runNotActive);
        run = m_run;
    }
    {
        std::lock_guard lock(run->receiveMutex);
        run->paused.store(paused, std::memory_order_relaxed);
        if (!paused) run->lastFrameSteady = std::chrono::steady_clock::now();
    }
    run->output->setPaused(paused);
}

void WindowsScreenRecorder::setSurfaceVisibility(const QUuid &runId, bool hidesDesktopFiles,
                                                 bool hidesDock) {
    std::shared_ptr<Run> run;
    {
        QMutexLocker lock(&m_mutex);
        if (m_safety.activeRunId() != runId || !m_run)
            return;
        run = m_run;
    }
    run->hidesDesktopFiles.store(hidesDesktopFiles, std::memory_order_relaxed);
    run->hidesDock.store(hidesDock, std::memory_order_relaxed);
    run->maskDirty.store(true, std::memory_order_relaxed);
    {
        std::lock_guard lock(run->maskMutex);
    }
    run->maskCv.notify_one();
}

ScreenRecordingStop WindowsScreenRecorder::stop(const QUuid &runId) {
    std::shared_ptr<Run> run;
    ScreenRecorderRunToken token;
    {
        QMutexLocker lock(&m_mutex);
        const auto stopping = m_safety.beginStopping(runId);
        if (!stopping || !m_run) throw ScreenRecorderError(K::runNotActive);
        token = *stopping;
        run = m_run;
    }
    // Finish outside the lock: terminal callbacks from the writer take it.
    run->shutdownCapture();
    auto end = [&] {
        QMutexLocker lock(&m_mutex);
        m_safety.end(token);
        if (m_run == run) m_run.reset();
    };
    try {
        ScreenRecordingStop result{run->outputPath, run->output->finish(),
                                   run->output->currentAudioDiagnostics()};
        end();
        return result;
    } catch (...) {
        end();
        throw;
    }
}

std::optional<double> WindowsScreenRecorder::recordedSourceTime(double hostTime) const {
    QMutexLocker lock(&m_mutex);
    return m_run && m_run->output ? m_run->output->recordedSourceTime(hostTime) : std::nullopt;
}

std::optional<FrameRateMeasurement> WindowsScreenRecorder::currentMeasurement() {
    std::shared_ptr<Run> run;
    {
        QMutexLocker lock(&m_mutex);
        run = m_run;
    }
    return run && run->output ? run->output->currentMeasurement() : std::nullopt;
}

std::optional<AudioCaptureDiagnostics> WindowsScreenRecorder::currentAudioDiagnostics() {
    std::shared_ptr<Run> run;
    {
        QMutexLocker lock(&m_mutex);
        run = m_run;
    }
    return run && run->output ? run->output->currentAudioDiagnostics() : std::nullopt;
}
} // namespace dogsc
