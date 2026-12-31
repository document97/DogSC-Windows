// Windows adapter for serial AVAssetReader frame selection semantics.
#include "VideoReader.h"
#include "D3D11HardwareAdapter.h"
#include "MfByteStreamUtil.h"
#include "core/IsoMediaTracks.h"
#include <QRect>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <d3d11_4.h>
#include <dxgi.h>
#include <limits>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <windows.h>
#include <winrt/base.h>
namespace dogsc {
using winrt::check_hresult;
using winrt::com_ptr;
namespace {
constexpr DWORD videoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
constexpr DWORD allStreams = static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS);
constexpr DWORD mediaSource = static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE);
std::atomic<quint64> g_nextSharedSurfaceId{1};
std::atomic<quint64> g_nextSharedFrameSerial{1};

QSize computeScaledOutputSize(QSize sourceSize, QSize maxSize) {
    if (!sourceSize.isValid() || !maxSize.isValid() || maxSize.width() <= 0 || maxSize.height() <= 0)
        return sourceSize;
    if (sourceSize.width() <= maxSize.width() && sourceSize.height() <= maxSize.height())
        return sourceSize;
    const double scale = std::min(double(maxSize.width()) / double(sourceSize.width()),
                                  double(maxSize.height()) / double(sourceSize.height()));
    int w = std::max(2, int(std::floor(sourceSize.width() * scale)));
    int h = std::max(2, int(std::floor(sourceSize.height() * scale)));
    if (w > 2 && (w & 1))
        --w;
    if (h > 2 && (h & 1))
        --h;
    return QSize(w, h);
}

quint64 queryAdapterLuid(ID3D11Device *device) {
    if (!device)
        return 0;
    com_ptr<IDXGIDevice> dxgiDevice;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(dxgiDevice.put()))) || !dxgiDevice)
        return 0;
    com_ptr<IDXGIAdapter> adapter;
    if (FAILED(dxgiDevice->GetAdapter(adapter.put())) || !adapter)
        return 0;
    DXGI_ADAPTER_DESC desc{};
    if (FAILED(adapter->GetDesc(&desc)))
        return 0;
    return (quint64(static_cast<quint32>(desc.AdapterLuid.HighPart)) << 32) |
           quint64(static_cast<quint32>(desc.AdapterLuid.LowPart));
}
} // namespace
struct VideoReader::State {
    struct Runtime {
        Runtime() {
            check_hresult(MFStartup(MF_VERSION));
        }
        ~Runtime() {
            MFShutdown();
        }
    } runtime;
    struct RawSample {
        com_ptr<IMFSample> sample;
        qint64 presentationTime100ns = 0;
        QSize size;
        QRect aperture;
        LONG stride = 0;
    };
    com_ptr<ID3D11Device> d3dDevice;
    com_ptr<ID3D11DeviceContext> d3dContext;
    com_ptr<ID3D11VideoDevice> videoDevice;
    com_ptr<ID3D11VideoContext> videoContext;
    com_ptr<ID3D11VideoProcessorEnumerator> vpEnum;
    com_ptr<ID3D11VideoProcessor> videoProc;
    struct SharedSlotOwner {
        com_ptr<ID3D11Device> device;
        com_ptr<ID3D11Texture2D> texture;
    };
    struct SharedSlot {
        com_ptr<ID3D11Texture2D> texture;
        com_ptr<IDXGIKeyedMutex> keyedMutex;
        com_ptr<ID3D11VideoProcessorOutputView> outputView;
        HANDLE sharedHandle = nullptr;
        quint64 surfaceId = 0;
        std::shared_ptr<void> owner;
    };
    QSize vpInputSize;
    QRect vpSourceRect;
    QSize vpOutputSize;
    bool vpSharedMode = false;
    UINT vpYuvMatrix = 1; // 1 = BT.709, 0 = BT.601
    UINT vpNominalRange = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
    com_ptr<ID3D11Texture2D> vpCopySurface;
    QSize vpCopySize;
    DXGI_FORMAT vpCopyFormat = DXGI_FORMAT_UNKNOWN;
    com_ptr<ID3D11Texture2D> bgraTarget;
    com_ptr<ID3D11VideoProcessorOutputView> bgraOutputView;
    com_ptr<ID3D11Texture2D> staging;
    std::array<SharedSlot, 4> sharedSlots;
    bool sharedSlotsReady = false;
    size_t nextSharedSlot = 0;
    quint64 adapterLuid = 0;
    QSize maxOutputSize;
    bool sharedGpuOutputEnabled = false;
    com_ptr<IMFDXGIDeviceManager> dxgiManager;
    UINT dxgiResetToken = 0;
    HANDLE dxgiDeviceHandle = nullptr;
    bool hardwareDecode = false;

    com_ptr<IMFSourceReader> reader;
    QSize size;
    // Decoded buffers cover the coded size (H.264/HEVC rounds up to 16 lines);
    // only the display aperture is picture, as AVFoundation reports it.
    QRect aperture;
    std::optional<QSize> isoDisplaySize;
    UINT streamYuvMatrix = 1; // 1 = BT.709, 0 = BT.601
    UINT streamNominalRange = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
    LONG stride = 0;
    qint64 duration = 0;
    // MPEG-4 sources report media-timeline stamps; callers use the movie
    // timeline AVFoundation reports (see IsoMediaTracks).
    qint64 mediaOffset = 0;
    std::optional<DecodedVideoFrame> current;
    std::optional<RawSample> currentRaw, nextRaw;
    double lastRequest = -1;
    bool exhausted = false;
    std::function<bool()> interrupted;

    ~State() {
        releaseReaderAndDevice();
    }

    void releaseVideoProcessor() {
        for (auto &slot : sharedSlots) {
            slot.outputView = nullptr;
            slot.keyedMutex = nullptr;
            slot.texture = nullptr;
            slot.sharedHandle = nullptr;
            slot.surfaceId = 0;
            slot.owner.reset();
        }
        sharedSlotsReady = false;
        nextSharedSlot = 0;
        bgraOutputView = nullptr;
        bgraTarget = nullptr;
        staging = nullptr;
        vpCopySurface = nullptr;
        vpCopySize = {};
        vpCopyFormat = DXGI_FORMAT_UNKNOWN;
        videoProc = nullptr;
        vpEnum = nullptr;
        vpInputSize = {};
        vpSourceRect = {};
        vpOutputSize = {};
        vpSharedMode = false;
    }

    void releaseReaderAndDevice() {
        nextRaw.reset();
        currentRaw.reset();
        current.reset();
        reader = nullptr;
        releaseVideoProcessor();
        if (dxgiManager && dxgiDeviceHandle) {
            dxgiManager->CloseDeviceHandle(dxgiDeviceHandle);
            dxgiDeviceHandle = nullptr;
        }
        dxgiManager = nullptr;
        videoContext = nullptr;
        videoDevice = nullptr;
        d3dContext = nullptr;
        d3dDevice = nullptr;
        hardwareDecode = false;
    }

    void checkInterruption() const {
        if (interrupted && interrupted())
            throw VideoReaderInterrupted();
    }

    static std::optional<QRect> readApertureFromType(IMFMediaType *type, QSize codedSize) {
        if (!type)
            return std::nullopt;
        MFVideoArea area{};
        for (const GUID &key : {MF_MT_MINIMUM_DISPLAY_APERTURE, MF_MT_GEOMETRIC_APERTURE}) {
            if (FAILED(type->GetBlob(key, reinterpret_cast<UINT8 *>(&area), sizeof(area), nullptr)))
                continue;
            const QRect candidate(area.OffsetX.value, area.OffsetY.value, int(area.Area.cx),
                                  int(area.Area.cy));
            if (!candidate.isEmpty() && QRect(QPoint(), codedSize).contains(candidate))
                return candidate;
        }
        return std::nullopt;
    }

    void updateType() {
        com_ptr<IMFMediaType> type;
        check_hresult(reader->GetCurrentMediaType(videoStream, type.put()));
        UINT32 width = 0, height = 0;
        check_hresult(MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &width, &height));
        if (width == 0 || height == 0 || width > 16384 || height > 16384)
            throw std::runtime_error("无效的视频帧尺寸");
        size = {static_cast<int>(width), static_cast<int>(height)};
        aperture = QRect(QPoint(), size);
        if (const auto fromCurrent = readApertureFromType(type.get(), size)) {
            aperture = *fromCurrent;
        } else {
            com_ptr<IMFMediaType> native;
            if (SUCCEEDED(reader->GetNativeMediaType(videoStream, 0, native.put()))) {
                if (const auto fromNative = readApertureFromType(native.get(), size)) {
                    aperture = *fromNative;
                } else {
                    UINT32 nw = 0, nh = 0;
                    if (SUCCEEDED(MFGetAttributeSize(native.get(), MF_MT_FRAME_SIZE, &nw, &nh)) &&
                        nw > 0 && nh > 0 && int(nw) <= size.width() && int(nh) <= size.height()) {
                        aperture = QRect(0, 0, int(nw), int(nh));
                    }
                }
            }
        }
        if (aperture == QRect(QPoint(), size) && isoDisplaySize &&
            isoDisplaySize->width() > 0 && isoDisplaySize->height() > 0 &&
            isoDisplaySize->width() <= size.width() && isoDisplaySize->height() <= size.height() &&
            size.width() - isoDisplaySize->width() < 32 &&
            size.height() - isoDisplaySize->height() < 32) {
            aperture = QRect(QPoint(), *isoDisplaySize);
        }
        // Read actual stream YUV matrix & nominal range so both BT.709 and BT.601 /
        // full-range clips convert accurately on NVIDIA, Intel, and AMD GPUs.
        UINT32 matrix = MFVideoTransferMatrix_Unknown;
        if (FAILED(type->GetUINT32(MF_MT_YUV_MATRIX, &matrix)) ||
            matrix == MFVideoTransferMatrix_Unknown) {
            com_ptr<IMFMediaType> native;
            if (SUCCEEDED(reader->GetNativeMediaType(videoStream, 0, native.put())))
                native->GetUINT32(MF_MT_YUV_MATRIX, &matrix);
        }
        streamYuvMatrix = (matrix == MFVideoTransferMatrix_BT601) ? 0u : 1u;

        UINT32 range = MFNominalRange_Unknown;
        if (FAILED(type->GetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, &range)) ||
            range == MFNominalRange_Unknown) {
            com_ptr<IMFMediaType> native;
            if (SUCCEEDED(reader->GetNativeMediaType(videoStream, 0, native.put())))
                native->GetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, &range);
        }
        streamNominalRange = (range == MFNominalRange_0_255)
                                 ? D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255
                                 : D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        UINT32 encodedStride = 0;
        if (SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &encodedStride)))
            stride = static_cast<LONG>(encodedStride);
        else
            check_hresult(
                MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1, width, &stride));
    }

    std::optional<RawSample> readRaw() {
        if (exhausted)
            return std::nullopt;
        for (unsigned attempts = 0; attempts < 65536; ++attempts) {
            checkInterruption();
            DWORD stream = 0, flags = 0;
            LONGLONG timestamp = 0;
            com_ptr<IMFSample> sample;
            check_hresult(
                reader->ReadSample(videoStream, 0, &stream, &flags, &timestamp, sample.put()));
            if (flags & MF_SOURCE_READERF_ERROR)
                throw std::runtime_error("视频解码器报告错误");
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
                updateType();
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                exhausted = true;
            if (!sample) {
                if (exhausted)
                    return std::nullopt;
                continue;
            }
            return RawSample{std::move(sample), timestamp + mediaOffset, size, aperture, stride};
        }
        throw std::runtime_error("视频解码没有产生有效帧");
    }

    void ensureVideoProcessor(QSize inputSize, QRect sourceRect) {
        const QSize outputSize = computeScaledOutputSize(sourceRect.size(), maxOutputSize);
        const bool wantShared = sharedGpuOutputEnabled;
        const bool ready = wantShared ? (sharedSlotsReady || (bgraTarget && bgraOutputView && staging))
                                      : (bgraTarget && bgraOutputView && staging);
        if (videoProc && vpInputSize == inputSize && vpSourceRect == sourceRect &&
            vpOutputSize == outputSize && vpSharedMode == wantShared &&
            vpYuvMatrix == streamYuvMatrix && vpNominalRange == streamNominalRange && ready)
            return;
        releaseVideoProcessor();
        adapterLuid = queryAdapterLuid(d3dDevice.get());
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{};
        content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        content.InputWidth = UINT(inputSize.width());
        content.InputHeight = UINT(inputSize.height());
        content.OutputWidth = UINT(outputSize.width());
        content.OutputHeight = UINT(outputSize.height());
        content.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        check_hresult(videoDevice->CreateVideoProcessorEnumerator(&content, vpEnum.put()));
        check_hresult(videoDevice->CreateVideoProcessor(vpEnum.get(), 0, videoProc.put()));

        D3D11_VIDEO_PROCESSOR_COLOR_SPACE yuv{};
        yuv.YCbCr_Matrix = streamYuvMatrix;
        yuv.Nominal_Range = streamNominalRange;
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE rgb{};
        rgb.RGB_Range = 0; // Full-range desktop RGB
        videoContext->VideoProcessorSetStreamColorSpace(videoProc.get(), 0, &yuv);
        videoContext->VideoProcessorSetOutputColorSpace(videoProc.get(), &rgb);
        videoContext->VideoProcessorSetStreamFrameFormat(videoProc.get(), 0,
                                                         D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        // Disable vendor driver auto-enhancement (Intel/AMD sharpening/contrast filters)
        // for pixel-accurate preview colors and lower GPU overhead.
        videoContext->VideoProcessorSetStreamAutoProcessingMode(videoProc.get(), 0, FALSE);
        const RECT srcRect{sourceRect.left(), sourceRect.top(), sourceRect.right() + 1,
                           sourceRect.bottom() + 1};
        const RECT dstRect{0, 0, outputSize.width(), outputSize.height()};
        videoContext->VideoProcessorSetStreamSourceRect(videoProc.get(), 0, TRUE, &srcRect);
        videoContext->VideoProcessorSetStreamDestRect(videoProc.get(), 0, TRUE, &dstRect);
        videoContext->VideoProcessorSetOutputTargetRect(videoProc.get(), TRUE, &dstRect);

        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC outDesc{};
        outDesc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;

        if (wantShared) {
            bool allOk = true;
            D3D11_TEXTURE2D_DESC shDesc{};
            shDesc.Width = UINT(outputSize.width());
            shDesc.Height = UINT(outputSize.height());
            shDesc.MipLevels = 1;
            shDesc.ArraySize = 1;
            shDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            shDesc.SampleDesc.Count = 1;
            shDesc.Usage = D3D11_USAGE_DEFAULT;
            shDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            shDesc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
            for (auto &slot : sharedSlots) {
                if (FAILED(d3dDevice->CreateTexture2D(&shDesc, nullptr, slot.texture.put())) ||
                    !slot.texture) {
                    allOk = false;
                    break;
                }
                if (FAILED(slot.texture->QueryInterface(IID_PPV_ARGS(slot.keyedMutex.put()))) ||
                    !slot.keyedMutex) {
                    allOk = false;
                    break;
                }
                if (FAILED(videoDevice->CreateVideoProcessorOutputView(
                        slot.texture.get(), vpEnum.get(), &outDesc, slot.outputView.put())) ||
                    !slot.outputView) {
                    allOk = false;
                    break;
                }
                com_ptr<IDXGIResource> dxgiRes;
                HANDLE handle = nullptr;
                if (FAILED(slot.texture->QueryInterface(IID_PPV_ARGS(dxgiRes.put()))) || !dxgiRes ||
                    FAILED(dxgiRes->GetSharedHandle(&handle)) || !handle) {
                    allOk = false;
                    break;
                }
                slot.sharedHandle = handle;
                slot.surfaceId = g_nextSharedSurfaceId.fetch_add(1, std::memory_order_relaxed);
                auto keepAlive = std::make_shared<SharedSlotOwner>();
                keepAlive->device = d3dDevice;
                keepAlive->texture = slot.texture;
                slot.owner = std::move(keepAlive);
            }
            if (allOk) {
                sharedSlotsReady = true;
                nextSharedSlot = 0;
            } else {
                for (auto &slot : sharedSlots) {
                    slot.outputView = nullptr;
                    slot.keyedMutex = nullptr;
                    slot.texture = nullptr;
                    slot.sharedHandle = nullptr;
                    slot.surfaceId = 0;
                    slot.owner.reset();
                }
                sharedSlotsReady = false;
            }
        }

        if (!sharedSlotsReady) {
            D3D11_TEXTURE2D_DESC rtDesc{};
            rtDesc.Width = UINT(outputSize.width());
            rtDesc.Height = UINT(outputSize.height());
            rtDesc.MipLevels = 1;
            rtDesc.ArraySize = 1;
            rtDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            rtDesc.SampleDesc.Count = 1;
            rtDesc.Usage = D3D11_USAGE_DEFAULT;
            rtDesc.BindFlags = D3D11_BIND_RENDER_TARGET;
            check_hresult(d3dDevice->CreateTexture2D(&rtDesc, nullptr, bgraTarget.put()));

            check_hresult(videoDevice->CreateVideoProcessorOutputView(
                bgraTarget.get(), vpEnum.get(), &outDesc, bgraOutputView.put()));

            D3D11_TEXTURE2D_DESC stDesc = rtDesc;
            stDesc.Usage = D3D11_USAGE_STAGING;
            stDesc.BindFlags = 0;
            stDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            check_hresult(d3dDevice->CreateTexture2D(&stDesc, nullptr, staging.put()));
        }

        vpInputSize = inputSize;
        vpSourceRect = sourceRect;
        vpOutputSize = outputSize;
        vpSharedMode = wantShared;
        vpYuvMatrix = streamYuvMatrix;
        vpNominalRange = streamNominalRange;
    }

    com_ptr<ID3D11VideoProcessorInputView> createInputView(ID3D11Texture2D *surface,
                                                           UINT subresource,
                                                           const D3D11_TEXTURE2D_DESC &desc) {
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC inDesc{};
        inDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        inDesc.Texture2D.MipSlice = 0;
        inDesc.Texture2D.ArraySlice = subresource;
        com_ptr<ID3D11VideoProcessorInputView> inView;
        HRESULT hr = videoDevice->CreateVideoProcessorInputView(surface, vpEnum.get(), &inDesc,
                                                                inView.put());
        if (SUCCEEDED(hr) && inView)
            return inView;

        // Some NVIDIA/Intel DXVA decoder drivers create D3D11_BIND_DECODER-only array
        // textures that reject direct VideoProcessorInputView creation. Copy the slice
        // into a compatible DEFAULT single-slice texture on GPU and retry.
        const QSize sz(int(desc.Width), int(desc.Height));
        if (!vpCopySurface || vpCopySize != sz || vpCopyFormat != desc.Format) {
            vpCopySurface = nullptr;
            D3D11_TEXTURE2D_DESC copyDesc{};
            copyDesc.Width = desc.Width;
            copyDesc.Height = desc.Height;
            copyDesc.MipLevels = 1;
            copyDesc.ArraySize = 1;
            copyDesc.Format = desc.Format;
            copyDesc.SampleDesc.Count = 1;
            copyDesc.Usage = D3D11_USAGE_DEFAULT;
            copyDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(d3dDevice->CreateTexture2D(&copyDesc, nullptr, vpCopySurface.put()))) {
                copyDesc.BindFlags = 0;
                check_hresult(d3dDevice->CreateTexture2D(&copyDesc, nullptr, vpCopySurface.put()));
            }
            vpCopySize = sz;
            vpCopyFormat = desc.Format;
        }
        d3dContext->CopySubresourceRegion(vpCopySurface.get(), 0, 0, 0, 0, surface, subresource,
                                          nullptr);
        inDesc.Texture2D.ArraySlice = 0;
        check_hresult(videoDevice->CreateVideoProcessorInputView(vpCopySurface.get(), vpEnum.get(),
                                                                 &inDesc, inView.put()));
        return inView;
    }

    DecodedVideoFrame materialize(const RawSample &raw) {
        // Fast path: DXVA hardware-decoded NV12 D3D11 surface -> GPU VideoProcessor NV12->BGRA
        // (preserving exact VFR timestamps without XVP frame-rate conversion).
        if (hardwareDecode && d3dDevice && d3dContext && videoDevice && videoContext &&
            dxgiManager && dxgiDeviceHandle) {
            com_ptr<IMFMediaBuffer> firstBuffer;
            if (SUCCEEDED(raw.sample->GetBufferByIndex(0, firstBuffer.put())) && firstBuffer) {
                if (auto dxgiBuf = firstBuffer.try_as<IMFDXGIBuffer>()) {
                    com_ptr<ID3D11Texture2D> surface;
                    UINT subresource = 0;
                    if (SUCCEEDED(dxgiBuf->GetResource(IID_PPV_ARGS(surface.put()))) && surface &&
                        SUCCEEDED(dxgiBuf->GetSubresourceIndex(&subresource))) {
                        com_ptr<ID3D11Device> lockedDevice;
                        HRESULT lockHr = dxgiManager->LockDevice(
                            dxgiDeviceHandle, IID_PPV_ARGS(lockedDevice.put()), TRUE);
                        if (lockHr == MF_E_DXGI_NEW_VIDEO_DEVICE) {
                            dxgiManager->CloseDeviceHandle(dxgiDeviceHandle);
                            dxgiDeviceHandle = nullptr;
                            if (SUCCEEDED(dxgiManager->OpenDeviceHandle(&dxgiDeviceHandle))) {
                                lockHr = dxgiManager->LockDevice(
                                    dxgiDeviceHandle, IID_PPV_ARGS(lockedDevice.put()), TRUE);
                            }
                        }
                        if (SUCCEEDED(lockHr)) {
                            struct UnlockDevice {
                                IMFDXGIDeviceManager *mgr;
                                HANDLE handle;
                                ~UnlockDevice() {
                                    mgr->UnlockDevice(handle, FALSE);
                                }
                            } unlockDevice{dxgiManager.get(), dxgiDeviceHandle};

                            if (lockedDevice && lockedDevice.get() != d3dDevice.get()) {
                                releaseVideoProcessor();
                                d3dDevice = lockedDevice;
                                d3dContext = nullptr;
                                d3dDevice->GetImmediateContext(d3dContext.put());
                                videoDevice = d3dDevice.try_as<ID3D11VideoDevice>();
                                videoContext = d3dContext ? d3dContext.try_as<ID3D11VideoContext>()
                                                          : nullptr;
                                if (!d3dContext || !videoDevice || !videoContext)
                                    throw std::runtime_error("硬件视频设备重置后不可用");
                            }

                            D3D11_TEXTURE2D_DESC desc{};
                            surface->GetDesc(&desc);
                            const int texW = static_cast<int>(desc.Width);
                            const int texH = static_cast<int>(desc.Height);
                            if (texW <= 0 || texH <= 0 || texW > 16384 || texH > 16384)
                                throw std::runtime_error("无效的硬件视频帧尺寸");
                            QRect copyRect = raw.aperture.intersected(QRect(0, 0, texW, texH));
                            if (copyRect.isEmpty())
                                copyRect = QRect(0, 0, texW, texH);

                            ensureVideoProcessor({texW, texH}, copyRect);

                            auto inView = createInputView(surface.get(), subresource, desc);
                            D3D11_VIDEO_PROCESSOR_STREAM stream{};
                            stream.Enable = TRUE;
                            stream.pInputSurface = inView.get();
                            if (sharedSlotsReady) {
                                auto &slot = sharedSlots[nextSharedSlot];
                                nextSharedSlot = (nextSharedSlot + 1) % sharedSlots.size();
                                const HRESULT acquireHr =
                                    slot.keyedMutex ? slot.keyedMutex->AcquireSync(0, 100) : E_FAIL;
                                if (acquireHr == S_OK) {
                                    struct KeyedMutexGuard {
                                        IDXGIKeyedMutex *mutex;
                                        ID3D11DeviceContext *ctx;
                                        ~KeyedMutexGuard() {
                                            if (ctx)
                                                ctx->Flush();
                                            if (mutex)
                                                mutex->ReleaseSync(0);
                                        }
                                    } guard{slot.keyedMutex.get(), d3dContext.get()};
                                    check_hresult(videoContext->VideoProcessorBlt(
                                        videoProc.get(), slot.outputView.get(), 0, 1, &stream));
                                    d3dContext->Flush();
                                    guard.ctx = nullptr;
                                    slot.keyedMutex->ReleaseSync(0);
                                    guard.mutex = nullptr;
                                    SharedGpuFrame gpuFrame;
                                    gpuFrame.sharedHandle = slot.sharedHandle;
                                    gpuFrame.adapterLuid = adapterLuid;
                                    gpuFrame.surfaceId = slot.surfaceId;
                                    gpuFrame.frameSerial =
                                        g_nextSharedFrameSerial.fetch_add(1, std::memory_order_relaxed);
                                    gpuFrame.size = vpOutputSize;
                                    gpuFrame.owner = slot.owner;
                                    return DecodedVideoFrame{QImage{}, raw.presentationTime100ns,
                                                             std::move(gpuFrame)};
                                }
                                if (!bgraTarget || !bgraOutputView || !staging) {
                                    sharedGpuOutputEnabled = false;
                                    ensureVideoProcessor({texW, texH}, copyRect);
                                    inView = createInputView(surface.get(), subresource, desc);
                                    stream.pInputSurface = inView.get();
                                }
                            }

                            check_hresult(videoContext->VideoProcessorBlt(
                                videoProc.get(), bgraOutputView.get(), 0, 1, &stream));
                            d3dContext->CopyResource(staging.get(), bgraTarget.get());

                            D3D11_MAPPED_SUBRESOURCE mapped{};
                            check_hresult(d3dContext->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
                            struct Unmap {
                                ID3D11DeviceContext *ctx;
                                ID3D11Texture2D *tex;
                                ~Unmap() {
                                    ctx->Unmap(tex, 0);
                                }
                            } unmap{d3dContext.get(), staging.get()};

                            QImage image(vpOutputSize, QImage::Format_RGB32);
                            if (image.isNull())
                                throw std::runtime_error("无法分配解码帧");
                            const size_t rowBytes = size_t(vpOutputSize.width()) * 4;
                            const BYTE *srcBase = static_cast<const BYTE *>(mapped.pData);
                            for (int y = 0; y < vpOutputSize.height(); ++y)
                                std::memcpy(image.scanLine(y), srcBase + size_t(y) * mapped.RowPitch,
                                            rowBytes);
                            return DecodedVideoFrame{std::move(image), raw.presentationTime100ns, std::nullopt};
                        }
                    }
                }
            }
            // Never fall through to the RGB32 CPU path when hardwareDecode is active:
            // NV12/P010 samples would be misinterpreted as 4-byte/pixel RGB32.
            throw std::runtime_error("硬件解码帧无法映射到 DXVA 表面");
        }

        // Software / CPU RGB32 buffer fallback.
        com_ptr<IMFMediaBuffer> buffer;
        check_hresult(raw.sample->ConvertToContiguousBuffer(buffer.put()));
        QRect copyRect = raw.aperture.intersected(QRect(QPoint(), raw.size));
        if (copyRect.isEmpty())
            copyRect = QRect(QPoint(), raw.size);
        QImage image(copyRect.size(), QImage::Format_RGB32);
        if (image.isNull())
            throw std::runtime_error("无法分配解码帧");
        const size_t rowBytes = size_t(copyRect.width()) * 4;
        auto twoD = buffer.try_as<IMF2DBuffer>();
        if (twoD) {
            BYTE *top = nullptr;
            LONG pitch = 0;
            check_hresult(twoD->Lock2D(&top, &pitch));
            struct Unlock {
                IMF2DBuffer *b;
                ~Unlock() {
                    b->Unlock2D();
                }
            } unlock{twoD.get()};
            if (std::abs(qint64(pitch)) < qint64(raw.size.width()) * 4)
                throw std::runtime_error("无效的视频帧行跨度");
            for (int y = 0; y < copyRect.height(); ++y) {
                const BYTE *srcRow =
                    top + qint64(copyRect.top() + y) * pitch + qint64(copyRect.left()) * 4;
                std::memcpy(image.scanLine(y), srcRow, rowBytes);
            }
        } else {
            BYTE *bytes = nullptr;
            DWORD length = 0;
            check_hresult(buffer->Lock(&bytes, nullptr, &length));
            struct Unlock {
                IMFMediaBuffer *b;
                ~Unlock() {
                    b->Unlock();
                }
            } unlock{buffer.get()};
            const qint64 pitch = std::abs(qint64(raw.stride));
            if (pitch < qint64(raw.size.width()) * 4 ||
                pitch * (raw.size.height() - 1) + qint64(raw.size.width()) * 4 > length)
                throw std::runtime_error("视频帧缓冲区不完整");
            const BYTE *top = raw.stride < 0 ? bytes + pitch * (raw.size.height() - 1) : bytes;
            for (int y = 0; y < copyRect.height(); ++y) {
                const BYTE *srcRow =
                    top + qint64(copyRect.top() + y) * raw.stride + qint64(copyRect.left()) * 4;
                std::memcpy(image.scanLine(y), srcRow, rowBytes);
            }
        }
        const QSize outSize = computeScaledOutputSize(image.size(), maxOutputSize);
        if (outSize.isValid() && outSize != image.size())
            image = image.scaled(outSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        return DecodedVideoFrame{std::move(image), raw.presentationTime100ns, std::nullopt};
    }

    std::optional<DecodedVideoFrame> ensureCurrent() {
        if (current)
            return current;
        if (currentRaw) {
            current = materialize(*currentRaw);
            // Release DXVA surface back to Media Foundation pool immediately after readback.
            currentRaw.reset();
            return current;
        }
        return std::nullopt;
    }

    void seek(qint64 time) {
        current.reset();
        currentRaw.reset();
        nextRaw.reset();
        PROPVARIANT position{};
        position.vt = VT_I8;
        position.hVal.QuadPart = std::max(time - mediaOffset, qint64(0));
        check_hresult(reader->SetCurrentPosition(GUID_NULL, position));
        exhausted = false;
        nextRaw = readRaw();
    }
};
VideoReader::VideoReader(const QString &path) : m_state(std::make_unique<State>()) {
    auto &s = *m_state;
    std::optional<double> isoEndSeconds;
    if (const auto tracks = readIsoMovieTracks(path))
        for (const auto &track : *tracks)
            if (track.kind == IsoMediaTrack::Kind::video) {
                s.mediaOffset = std::llround(track.mediaToMovieOffset * 1e7);
                if (track.timeRange)
                    isoEndSeconds = track.timeRange->end();
                if (track.displayedWidth && track.displayedHeight)
                    s.isoDisplaySize = QSize(int(std::llround(*track.displayedWidth)),
                                             int(std::llround(*track.displayedHeight)));
                break;
            }

    auto initReader = [&](bool enableHardware) -> HRESULT {
        s.releaseReaderAndDevice();
        com_ptr<IMFAttributes> attributes;
        HRESULT hr = MFCreateAttributes(attributes.put(), enableHardware ? 3 : 1);
        if (FAILED(hr))
            return hr;
        if (enableHardware) {
            auto hw = createHardwareVideoDevice({HardwareVideoWorkload::decode});
            if (!hw)
                return DXGI_ERROR_UNSUPPORTED;
            s.d3dDevice = std::move(hw->device);
            s.d3dContext = std::move(hw->context);
            s.videoDevice = std::move(hw->videoDevice);
            s.videoContext = std::move(hw->videoContext);
            hr = MFCreateDXGIDeviceManager(&s.dxgiResetToken, s.dxgiManager.put());
            if (FAILED(hr))
                return hr;
            hr = s.dxgiManager->ResetDevice(s.d3dDevice.get(), s.dxgiResetToken);
            if (FAILED(hr))
                return hr;
            hr = s.dxgiManager->OpenDeviceHandle(&s.dxgiDeviceHandle);
            if (FAILED(hr))
                return hr;
            hr = attributes->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, s.dxgiManager.get());
            if (FAILED(hr))
                return hr;
            hr = attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
            if (FAILED(hr))
                return hr;
        } else {
            hr = attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
            if (FAILED(hr))
                return hr;
        }
        com_ptr<IMFSourceReader> candidate;
        hr = openMfSourceReader(path, attributes.get(), candidate.put());
        if (FAILED(hr))
            return hr;
        hr = candidate->SetStreamSelection(allStreams, FALSE);
        if (FAILED(hr))
            return hr;
        hr = candidate->SetStreamSelection(videoStream, TRUE);
        if (FAILED(hr))
            return hr;
        com_ptr<IMFMediaType> type;
        hr = MFCreateMediaType(type.put());
        if (FAILED(hr))
            return hr;
        type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        // Hardware path decodes directly to NV12 (or P010 for 10-bit HEVC) DXVA surfaces
        // without XVP frame-rate retiming; our D3D11 VideoProcessor handles YUV->BGRA + crop on GPU.
        type->SetGUID(MF_MT_SUBTYPE, enableHardware ? MFVideoFormat_NV12 : MFVideoFormat_RGB32);
        hr = candidate->SetCurrentMediaType(videoStream, nullptr, type.get());
        if (FAILED(hr) && enableHardware) {
            type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_P010);
            hr = candidate->SetCurrentMediaType(videoStream, nullptr, type.get());
        }
        if (FAILED(hr))
            return hr;
        s.reader = std::move(candidate);
        s.hardwareDecode = enableHardware;
        return S_OK;
    };

    auto openAndPrime = [&](bool enableHardware) -> HRESULT {
        HRESULT hr = initReader(enableHardware);
        if (FAILED(hr))
            return hr;
        try {
            s.updateType();
            s.exhausted = false;
            s.nextRaw = s.readRaw();
            if (enableHardware && s.nextRaw) {
                com_ptr<IMFMediaBuffer> buf;
                if (FAILED(s.nextRaw->sample->GetBufferByIndex(0, buf.put())) || !buf ||
                    !buf.try_as<IMFDXGIBuffer>())
                    return E_FAIL; // Decoder fell back to CPU YUV; switch to RGB32 software path.
                // Verify GPU VideoProcessor conversion succeeds on this driver/surface format
                // up front, so any vendor quirk falls back cleanly instead of throwing later.
                auto probeFrame = s.materialize(*s.nextRaw);
                if (probeFrame.image.isNull())
                    return E_FAIL;
            }
            return S_OK;
        } catch (const winrt::hresult_error &e) {
            return e.code();
        } catch (...) {
            return E_FAIL;
        }
    };

    HRESULT hr = openAndPrime(true);
    if (FAILED(hr))
        hr = openAndPrime(false);
    check_hresult(hr);

    PROPVARIANT length{};
    check_hresult(s.reader->GetPresentationAttribute(mediaSource, MF_PD_DURATION, &length));
    if (length.vt != VT_UI8 ||
        length.uhVal.QuadPart > quint64(std::numeric_limits<qint64>::max())) {
        PropVariantClear(&length);
        throw std::runtime_error("无效的视频时长");
    }
    s.duration = static_cast<qint64>(length.uhVal.QuadPart);
    PropVariantClear(&length);
    if (s.duration <= 0)
        throw std::runtime_error("视频没有可用时长");
    if (isoEndSeconds)
        s.duration = std::max(s.duration, std::llround(*isoEndSeconds * 1e7));
}
VideoReader::~VideoReader() = default;
double VideoReader::duration() const {
    return m_state->duration / 10000000.0;
}
QSize VideoReader::size() const {
    return m_state->aperture.size();
}
bool VideoReader::usesHardwareDecode() const {
    return m_state->hardwareDecode;
}
void VideoReader::setMaxOutputSize(QSize maxSize) {
    if (m_state->maxOutputSize == maxSize)
        return;
    m_state->maxOutputSize = maxSize;
    m_state->current.reset();
}
void VideoReader::setSharedGpuOutputEnabled(bool enabled) {
    if (m_state->sharedGpuOutputEnabled == enabled)
        return;
    m_state->sharedGpuOutputEnabled = enabled;
    m_state->current.reset();
}
void VideoReader::setInterruption(std::function<bool()> interrupted) {
    m_state->interrupted = std::move(interrupted);
}
std::optional<DecodedVideoFrame> VideoReader::frameAt(double time, double tolerance) {
    auto &s = *m_state;
    if (!std::isfinite(time) || time < 0 || duration() <= 0 || time >= duration())
        return std::nullopt;
    s.checkInterruption();
    const qint64 target =
        std::clamp<qint64>(static_cast<qint64>(time * 10000000), 0, std::max<qint64>(s.duration - 1, 0));
    const qint64 slack =
        std::isfinite(tolerance) && tolerance > 0 ? std::llround(tolerance * 1e7) : 0;
    // Reuse the active VFR/long frame when `target` falls within [curPts, nextPts),
    // even if stepping backward from a later timestamp inside the same held frame.
    const auto activePts = s.currentRaw ? std::optional(s.currentRaw->presentationTime100ns)
                                        : (s.current ? std::optional(s.current->presentationTime100ns)
                                                     : std::nullopt);
    if (activePts && target >= *activePts - 5000) {
        if (s.nextRaw && s.nextRaw->presentationTime100ns > target + 5000) {
            s.lastRequest = time;
            return s.ensureCurrent();
        }
        if (!s.nextRaw && s.exhausted) {
            s.lastRequest = time;
            return s.ensureCurrent();
        }
    }
    // Backward requests reseek; far-forward ones (thumbnails, filmstrips, large cuts)
    // seek instead of decoding every intermediate frame.
    const bool needSeek =
        time < s.lastRequest - 1e-4 ||
        (s.nextRaw && target - s.nextRaw->presentationTime100ns > 20000000) ||
        (!s.current && !s.currentRaw && !s.nextRaw && s.exhausted);
    if (needSeek) {
        s.seek(target);
        // Seeking past the last keyframe on Windows MF can land at EOF, or seeking
        // into a long VFR frame can land on the NEXT keyframe after `target`.
        // Step back progressively so backward steps always yield the prior frame.
        if (!s.nextRaw || (s.nextRaw->presentationTime100ns > target + 5000 && target > 0)) {
            for (const qint64 back : {qint64(5000000), qint64(20000000), qint64(60000000), target}) {
                const qint64 fallbackPos = std::max<qint64>(target - back, 0);
                s.seek(fallbackPos);
                if (s.nextRaw && s.nextRaw->presentationTime100ns <= target + 5000)
                    break;
                if (fallbackPos == 0)
                    break;
            }
        }
    }
    s.lastRequest = time;
    // A seek lands on a key frame; within tolerance it is the answer.
    if (slack && !s.current && !s.currentRaw && s.nextRaw &&
        std::abs(s.nextRaw->presentationTime100ns - target) <= slack)
        return s.materialize(*s.nextRaw);
    while (s.nextRaw && s.nextRaw->presentationTime100ns <= target + 5000) {
        const auto curPts = s.currentRaw ? std::optional(s.currentRaw->presentationTime100ns)
                                         : (s.current ? std::optional(s.current->presentationTime100ns)
                                                      : std::nullopt);
        if (slack && curPts && *curPts >= target - slack)
            break;
        s.current.reset();
        s.currentRaw = std::move(s.nextRaw);
        s.nextRaw = s.readRaw();
    }
    // Same initial-frame fallback used by the author's wallpaper reader.
    if (auto landed = s.ensureCurrent())
        return landed;
    if (s.nextRaw)
        return s.materialize(*s.nextRaw);
    return std::nullopt;
}
std::optional<DecodedVideoFrame> VideoReader::nextFrame() {
    auto &s = *m_state;
    s.checkInterruption();
    if (!s.nextRaw)
        return std::nullopt;
    s.current.reset();
    s.currentRaw = std::move(s.nextRaw);
    s.nextRaw = s.readRaw();
    auto frame = s.ensureCurrent();
    if (frame)
        s.lastRequest = frame->presentationTime100ns / 10000000.0;
    return frame;
}
std::optional<qint64> VideoReader::peekNextPresentationTime100ns() const {
    return m_state->nextRaw ? std::optional(m_state->nextRaw->presentationTime100ns) : std::nullopt;
}
bool VideoReader::skipNextFrame() {
    auto &s = *m_state;
    s.checkInterruption();
    if (!s.nextRaw)
        return false;
    s.current.reset();
    s.currentRaw = std::move(s.nextRaw);
    s.lastRequest = s.currentRaw->presentationTime100ns / 10000000.0;
    s.nextRaw = s.readRaw();
    return true;
}
std::optional<DecodedVideoFrame> VideoReader::loopingFrameAt(double time) {
    const double safe = std::max(std::isfinite(time) ? time : 0, 0.0);
    return frameAt(std::fmod(safe, duration()));
}
} // namespace dogsc
