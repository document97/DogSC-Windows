#include "CaptureEngine.h"
#include <QMutex>
#include <QMutexLocker>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <d3d11.h>
#include <dxgi.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <windows.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Graphics.DirectX.h>

using namespace winrt;
using namespace winrt::Windows::Graphics;
using namespace winrt::Windows::Graphics::Capture;
using namespace winrt::Windows::Graphics::DirectX;
using namespace winrt::Windows::Graphics::DirectX::Direct3D11;
namespace dogsc {
struct CaptureEngine::State {
    mutable QMutex mutex;
    QMutex deviceMutex;
    CaptureFrame latest;
    QString error;
    std::atomic<bool> stopping = false;
    com_ptr<ID3D11Device> device;
    com_ptr<ID3D11DeviceContext> context;
    com_ptr<ID3D11Texture2D> staging;
    IDirect3DDevice runtimeDevice{nullptr};
    GraphicsCaptureItem item{nullptr};
    Direct3D11CaptureFramePool pool{nullptr};
    GraphicsCaptureSession session{nullptr};
    event_token arrived{}, closed{};
    SizeInt32 size{};
    std::unique_ptr<VideoWriter> video;
    VideoStatistics stats;
    void fail(const QString &message) {
        QMutexLocker guard(&mutex);
        error = message;
    }
    void receive(const Direct3D11CaptureFramePool &sender) {
        if (stopping)
            return;
        QMutexLocker gpuGuard(&deviceMutex);
        if (stopping)
            return;
        try {
            auto frame = sender.TryGetNextFrame();
            if (!frame)
                return;
            const auto content = frame.ContentSize();
            const auto time = frame.SystemRelativeTime().count();
            auto access =
                frame.Surface()
                    .as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
            com_ptr<ID3D11Texture2D> texture;
            check_hresult(access->GetInterface(guid_of<ID3D11Texture2D>(), texture.put_void()));
            D3D11_TEXTURE2D_DESC desc;
            texture->GetDesc(&desc);
            D3D11_TEXTURE2D_DESC cpuDesc = desc;
            cpuDesc.Usage = D3D11_USAGE_STAGING;
            cpuDesc.BindFlags = 0;
            cpuDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            cpuDesc.MiscFlags = 0;
            if (!staging)
                check_hresult(device->CreateTexture2D(&cpuDesc, nullptr, staging.put()));
            context->CopyResource(staging.get(), texture.get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
            const int width = std::min(static_cast<int>(desc.Width), content.Width);
            const int height = std::min(static_cast<int>(desc.Height), content.Height);
            QImage image(width, height, QImage::Format_RGB32);
            if (!image.isNull())
                for (int y = 0; y < height; ++y)
                    std::memcpy(image.scanLine(y),
                                static_cast<const char *>(mapped.pData) + y * mapped.RowPitch,
                                static_cast<size_t>(width) * 4);
            context->Unmap(staging.get(), 0);
            frame.Close();
            if (video)
                video->append(image, time);
            {
                QMutexLocker guard(&mutex);
                latest = {std::move(image), time, latest.sequence + 1};
            }
            if (content.Width > 0 && content.Height > 0 &&
                (content.Width != size.Width || content.Height != size.Height)) {
                size = content;
                staging = nullptr;
                sender.Recreate(runtimeDevice, DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, size);
            }
        } catch (const hresult_error &ex) {
            fail(QString::fromWCharArray(ex.message().c_str()));
        } catch (const std::exception &ex) {
            fail(QString::fromUtf8(ex.what()));
        }
    }
};
CaptureEngine::CaptureEngine() = default;
CaptureEngine::~CaptureEngine() {
    stop();
}
QVariantList CaptureEngine::sources(bool windows) {
    QVariantList result;
    if (windows) {
        EnumWindows(
            [](HWND hwnd, LPARAM opaque) -> BOOL {
                if (!IsWindowVisible(hwnd) || IsIconic(hwnd) || GetWindow(hwnd, GW_OWNER))
                    return TRUE;
                wchar_t text[512]{};
                if (GetWindowTextW(hwnd, text, 512) == 0)
                    return TRUE;
                RECT rect{};
                GetClientRect(hwnd, &rect);
                if (rect.right <= 0 || rect.bottom <= 0)
                    return TRUE;
                auto &list = *reinterpret_cast<QVariantList *>(opaque);
                list.push_back(QVariantMap{
                    {"name", QString::fromWCharArray(text)},
                    {"id", "window:" + QString::number(reinterpret_cast<quintptr>(hwnd))}});
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&result));
    } else {
        EnumDisplayMonitors(
            nullptr, nullptr,
            [](HMONITOR monitor, HDC, LPRECT, LPARAM opaque) -> BOOL {
                MONITORINFOEXW info{};
                info.cbSize = sizeof(info);
                GetMonitorInfoW(monitor, &info);
                auto &list = *reinterpret_cast<QVariantList *>(opaque);
                const auto name = QString::fromWCharArray(info.szDevice) +
                                  QString(" · %1 × %2")
                                      .arg(info.rcMonitor.right - info.rcMonitor.left)
                                      .arg(info.rcMonitor.bottom - info.rcMonitor.top);
                list.push_back(QVariantMap{
                    {"name", name},
                    {"id", "monitor:" + QString::number(reinterpret_cast<quintptr>(monitor))}});
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&result));
    }
    return result;
}
bool CaptureEngine::start(const QString &id, const QString &recordingFile) {
    stop();
    auto s = std::make_shared<State>();
    m_state = s;
    try {
        if (!GraphicsCaptureSession::IsSupported()) {
            s->fail("当前系统不支持 Windows Graphics Capture");
            return false;
        }
        auto factory = get_activation_factory<GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        bool valid = false;
        const quintptr handle = id.section(':', 1).toULongLong(&valid);
        if (!valid || !handle) {
            s->fail("无效的采集目标");
            return false;
        }
        if (id.startsWith("window:")) {
            check_hresult(factory->CreateForWindow(
                reinterpret_cast<HWND>(handle), guid_of<GraphicsCaptureItem>(), put_abi(s->item)));
        } else if (id.startsWith("monitor:")) {
            check_hresult(factory->CreateForMonitor(reinterpret_cast<HMONITOR>(handle),
                                                    guid_of<GraphicsCaptureItem>(),
                                                    put_abi(s->item)));
        } else {
            s->fail("无效的采集目标类型");
            return false;
        }
        D3D_FEATURE_LEVEL level;
        HRESULT hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr,
            0, D3D11_SDK_VERSION, s->device.put(), &level, s->context.put());
        if (FAILED(hr))
            check_hresult(D3D11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr,
                0, D3D11_SDK_VERSION, s->device.put(), &level, s->context.put()));
        auto dxgi = s->device.as<IDXGIDevice>();
        com_ptr<IInspectable> inspectable;
        check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(), inspectable.put()));
        s->runtimeDevice = inspectable.as<IDirect3DDevice>();
        s->size = s->item.Size();
        if (!recordingFile.isEmpty())
            s->video =
                std::make_unique<VideoWriter>(recordingFile, QSize(s->size.Width, s->size.Height));
        s->pool = Direct3D11CaptureFramePool::CreateFreeThreaded(
            s->runtimeDevice, DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, s->size);
        std::weak_ptr<State> weak = s;
        s->arrived = s->pool.FrameArrived([weak](const auto &sender, const auto &) {
            if (auto state = weak.lock())
                state->receive(sender);
        });
        s->closed = s->item.Closed([weak](const auto &, const auto &) {
            if (auto state = weak.lock())
                state->fail("采集目标已关闭");
        });
        s->session = s->pool.CreateCaptureSession(s->item);
        // The original records a clean screen and composes its pointer track later.
        s->session.IsCursorCaptureEnabled(false);
        s->session.StartCapture();
        return true;
    } catch (const hresult_error &ex) {
        s->fail(QString::fromWCharArray(ex.message().c_str()));
    } catch (const std::exception &ex) {
        s->fail(QString::fromUtf8(ex.what()));
    }
    // Release a partially initialized capture session before reporting failure.
    stop();
    return false;
}
void CaptureEngine::stop() {
    const auto s = m_state;
    if (!s)
        return;
    if (s->stopping.exchange(true))
        return;
    const auto stopTime = hostTime100ns();
    try {
        if (s->pool)
            s->pool.FrameArrived(s->arrived);
        if (s->item)
            s->item.Closed(s->closed);
        if (s->session)
            s->session.Close();
        if (s->pool)
            s->pool.Close();
    } catch (...) { /* destructor-safe; prior error remains available */
    }
    QMutexLocker guard(&s->deviceMutex);
    if (s->video) {
        try {
            s->stats = s->video->finish(stopTime);
        } catch (const hresult_error &ex) {
            s->fail(QString::fromWCharArray(ex.message().c_str()));
        } catch (const std::exception &ex) {
            s->fail(QString::fromUtf8(ex.what()));
        }
        s->video.reset();
    }
    s->session = nullptr;
    s->pool = nullptr;
    s->item = nullptr;
}
CaptureFrame CaptureEngine::latest() const {
    if (!m_state)
        return {};
    QMutexLocker guard(&m_state->mutex);
    return m_state->latest;
}
QString CaptureEngine::error() const {
    if (!m_state)
        return {};
    QMutexLocker guard(&m_state->mutex);
    return m_state->error;
}
VideoStatistics CaptureEngine::statistics() const {
    if (!m_state)
        return {};
    QMutexLocker guard(&m_state->deviceMutex);
    return m_state->stats;
}
} // namespace dogsc
