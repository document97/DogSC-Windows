#include "ExportMediaWriter.h"
#include "D3D11HardwareAdapter.h"
#include "editor/EditorExport.h"
#include <QtConcurrent>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>
#include <windows.h>
#include <codecapi.h>
#include <d3d11_4.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <strmif.h>
#include <winrt/base.h>
namespace dogsc {
using winrt::com_ptr;
namespace {
void check(HRESULT result, const char *what) {
    if (FAILED(result))
        throw ExportError::failed(
            QString("%1（0x%2）").arg(what).arg(quint32(result), 8, 16, QChar('0')));
}
struct MediaFoundationRuntime {
    MediaFoundationRuntime() {
        check(MFStartup(MF_VERSION), "Media Foundation 无法启动");
    }
    ~MediaFoundationRuntime() {
        MFShutdown();
    }
};
// Premultiplying by alpha composites the straight colour over black, like
// rendering a premultiplied image into an opaque encoder buffer.
inline void pixel(const uchar *p, int &r, int &g, int &b) {
    const int a = p[3];
    if (a == 255) {
        r = p[0], g = p[1], b = p[2];
    } else {
        r = (p[0] * a + 127) / 255, g = (p[1] * a + 127) / 255, b = (p[2] * a + 127) / 255;
    }
}
} // namespace

void convertToNv12(const QImage &source, QSize encoded, uchar *destination) {
    const QImage image = source.format() == QImage::Format_RGBA8888
                             ? source
                             : source.convertToFormat(QImage::Format_RGBA8888);
    const int width = encoded.width(), height = encoded.height();
    const int lastX = image.width() - 1, lastY = image.height() - 1;
    uchar *luma = destination;
    uchar *chroma = destination + size_t(width) * height;
    // Fixed-point BT.709 limited range (coefficients scaled by 256).
    const auto rows = [&](int pairBegin, int pairEnd) {
        for (int pair = pairBegin; pair < pairEnd; ++pair) {
            const int y0 = pair * 2;
            const uchar *top = image.constScanLine(std::min(y0, lastY));
            const uchar *bottom = image.constScanLine(std::min(y0 + 1, lastY));
            uchar *yTop = luma + size_t(y0) * width;
            uchar *yBottom = luma + size_t(y0 + 1) * width;
            uchar *uv = chroma + size_t(pair) * width;
            for (int x = 0; x < width; x += 2) {
                int rs = 0, gs = 0, bs = 0;
                const int xs[2] = {std::min(x, lastX), std::min(x + 1, lastX)};
                for (int dy = 0; dy < 2; ++dy) {
                    const uchar *row = dy ? bottom : top;
                    uchar *out = dy ? yBottom : yTop;
                    for (int dx = 0; dx < 2; ++dx) {
                        int r, g, b;
                        pixel(row + xs[dx] * 4, r, g, b);
                        out[x + dx] = uchar(((47 * r + 157 * g + 16 * b + 128) >> 8) + 16);
                        rs += r, gs += g, bs += b;
                    }
                }
                rs = (rs + 2) / 4, gs = (gs + 2) / 4, bs = (bs + 2) / 4;
                uv[x] = uchar(std::clamp(((-26 * rs - 86 * gs + 112 * bs + 128) >> 8) + 128, 16, 240));
                uv[x + 1] =
                    uchar(std::clamp(((112 * rs - 102 * gs - 10 * bs + 128) >> 8) + 128, 16, 240));
            }
        }
    };
    const int pairs = height / 2;
    constexpr int chunk = 64;
    if (pairs <= chunk) {
        rows(0, pairs);
        return;
    }
    QVector<int> starts;
    for (int begin = 0; begin < pairs; begin += chunk)
        starts.push_back(begin);
    QtConcurrent::blockingMap(starts, [&](int begin) { rows(begin, std::min(begin + chunk, pairs)); });
}

struct ExportMediaWriter::State {
    MediaFoundationRuntime runtime;
    com_ptr<ID3D11Device> d3dDevice;
    com_ptr<ID3D11DeviceContext> d3dContext;
    com_ptr<IMFDXGIDeviceManager> dxgiManager;
    HANDLE dxgiDeviceHandle = nullptr;
    UINT dxgiResetToken = 0;
    com_ptr<IMFVideoSampleAllocatorEx> sampleAllocator;
    com_ptr<ID3D11Texture2D> stagingNv12;
    std::vector<uchar> nv12Scratch;
    bool hardwareD3D = false;

    com_ptr<IMFSinkWriter> writer;
    std::optional<DWORD> videoStream, audioStream;
    QSize size;
    bool finished = false;

    void releaseVideoHardware() {
        writer = nullptr;
        stagingNv12 = nullptr;
        sampleAllocator = nullptr;
        if (dxgiManager && dxgiDeviceHandle) {
            dxgiManager->CloseDeviceHandle(dxgiDeviceHandle);
            dxgiDeviceHandle = nullptr;
        }
        dxgiManager = nullptr;
        d3dContext = nullptr;
        d3dDevice = nullptr;
        hardwareD3D = false;
        videoStream.reset();
        audioStream.reset();
    }

    ~State() {
        releaseVideoHardware();
    }
};

ExportMediaWriter::ExportMediaWriter(const QString &path, std::optional<ExportVideoFormat> video,
                                     std::optional<ExportAudioFormat> audio)
    : d(std::make_unique<State>()) {
    const auto filename = path.toStdWString();

    auto initWriter = [&](bool useD3DHardware) -> bool {
        d->releaseVideoHardware();
        com_ptr<IMFAttributes> attributes;
        check(MFCreateAttributes(attributes.put(), 5), "无法创建编码器属性");
        check(attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE), "编码器属性");
        check(attributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE), "编码器属性");
        check(attributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4),
              "编码器属性");

        if (useD3DHardware && video) {
            const GUID subtype =
                video->codec == ExportVideoCodec::hevc ? MFVideoFormat_HEVC : MFVideoFormat_H264;
            auto hw = createHardwareVideoDevice({HardwareVideoWorkload::encode, nullptr, subtype});
            if (!hw)
                return false;
            d->d3dDevice = std::move(hw->device);
            d->d3dContext = std::move(hw->context);
            if (FAILED(MFCreateDXGIDeviceManager(&d->dxgiResetToken, d->dxgiManager.put())) ||
                FAILED(d->dxgiManager->ResetDevice(d->d3dDevice.get(), d->dxgiResetToken)) ||
                FAILED(d->dxgiManager->OpenDeviceHandle(&d->dxgiDeviceHandle)) ||
                FAILED(attributes->SetUnknown(MF_SINK_WRITER_D3D_MANAGER, d->dxgiManager.get())))
                return false;
        }

        // MF_MPEG4SINK_MOOV_BEFORE_MDAT wrote files without a valid media data
        // box here; the header is relocated after finishing instead
        // (relocateIsoMovieHeader).
        if (FAILED(MFCreateSinkWriterFromURL(filename.c_str(), nullptr, attributes.get(),
                                             d->writer.put()))) {
            if (useD3DHardware)
                return false;
            throw ExportError::failed("无法创建输出文件");
        }

        if (video) {
            const bool hevc = video->codec == ExportVideoCodec::hevc;
            d->size = QSize((video->size.width() + 1) & ~1, (video->size.height() + 1) & ~1);
            const UINT32 width = d->size.width(), height = d->size.height();
            const auto describe = [&](IMFMediaType *type, const GUID &subtype) {
                check(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), "视频格式");
                check(type->SetGUID(MF_MT_SUBTYPE, subtype), "视频格式");
                check(type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive), "视频格式");
                check(MFSetAttributeSize(type, MF_MT_FRAME_SIZE, width, height), "视频格式");
                check(MFSetAttributeRatio(type, MF_MT_FRAME_RATE, video->frameRate, 1), "视频格式");
                check(MFSetAttributeRatio(type, MF_MT_PIXEL_ASPECT_RATIO, 1, 1), "视频格式");
                check(type->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709), "视频格式");
                check(type->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_sRGB), "视频格式");
                check(type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709), "视频格式");
                check(type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235), "视频格式");
            };
            com_ptr<IMFMediaType> output, input;
            check(MFCreateMediaType(output.put()), "视频格式");
            describe(output.get(), hevc ? MFVideoFormat_HEVC : MFVideoFormat_H264);
            check(output->SetUINT32(MF_MT_AVG_BITRATE, UINT32(video->bitrate)), "视频格式");
            check(output->SetUINT32(MF_MT_MPEG2_PROFILE, hevc ? UINT32(eAVEncH265VProfile_Main_420_8)
                                                              : UINT32(eAVEncH264VProfile_High)),
                  "视频格式");
            DWORD stream = 0;
            if (FAILED(d->writer->AddStream(output.get(), &stream))) {
                if (useD3DHardware)
                    return false;
                throw ExportError::failed(hevc ? "无法创建 HEVC 视频编码轨（系统缺少 HEVC 编码器）"
                                               : "无法创建硬件视频编码轨");
            }
            check(MFCreateMediaType(input.put()), "视频格式");
            describe(input.get(), MFVideoFormat_NV12);
            com_ptr<IMFAttributes> encoding;
            check(MFCreateAttributes(encoding.put(), 6), "编码参数");
            check(encoding->SetUINT32(CODECAPI_AVEncCommonRateControlMode,
                                      eAVEncCommonRateControlMode_UnconstrainedVBR),
                  "编码参数");
            check(encoding->SetUINT32(CODECAPI_AVEncCommonMeanBitRate, UINT32(video->bitrate)),
                  "编码参数");
            check(encoding->SetUINT32(CODECAPI_AVEncMPVGOPSize, UINT32(video->frameRate * 2)),
                  "编码参数");
            // AVVideoAllowFrameReorderingKey: false.
            check(encoding->SetUINT32(CODECAPI_AVEncMPVDefaultBPictureCount, 0), "编码参数");
            // Favor high encode throughput when hardware encoder supports it (0=speed, 100=quality).
            encoding->SetUINT32(CODECAPI_AVEncCommonQualityVsSpeed, 35);
            HRESULT inputHr = d->writer->SetInputMediaType(stream, input.get(), encoding.get());
            if (FAILED(inputHr)) {
                com_ptr<IMFAttributes> minimal;
                if (SUCCEEDED(MFCreateAttributes(minimal.put(), 2))) {
                    minimal->SetUINT32(CODECAPI_AVEncMPVGOPSize, UINT32(video->frameRate * 2));
                    minimal->SetUINT32(CODECAPI_AVEncMPVDefaultBPictureCount, 0);
                    inputHr = d->writer->SetInputMediaType(stream, input.get(), minimal.get());
                }
            }
            if (FAILED(inputHr))
                inputHr = d->writer->SetInputMediaType(stream, input.get(), nullptr);
            if (FAILED(inputHr)) {
                if (useD3DHardware)
                    return false;
                throw ExportError::failed("无法创建硬件视频编码轨");
            }
            // Apply each tuning knob individually via ICodecAPI so strict NVIDIA/Intel/AMD
            // MFTs keep B-frames disabled and VBR/GOP configured even after attribute fallback.
            com_ptr<ICodecAPI> codecApi;
            if (SUCCEEDED(d->writer->GetServiceForStream(stream, GUID_NULL,
                                                         IID_PPV_ARGS(codecApi.put()))) &&
                codecApi) {
                CodecApiTuning tuning;
                tuning.preferPeakConstrainedVbr = false;
                tuning.meanBitrate = UINT32(video->bitrate);
                tuning.gopSize = UINT32(video->frameRate * 2);
                tuning.disableBFrames = true;
                tuning.qualityVsSpeed = 35;
                applyCodecApiTuning(codecApi.get(), tuning);
            }

            if (useD3DHardware && d->dxgiManager) {
                // Allocate GPU NV12 samples so NVIDIA NVENC / Intel QSV / AMD AMF encode
                // directly from VRAM via our reusable staging NV12 upload texture.
                if (FAILED(MFCreateVideoSampleAllocatorEx(IID_PPV_ARGS(d->sampleAllocator.put()))) ||
                    FAILED(d->sampleAllocator->SetDirectXManager(d->dxgiManager.get())))
                    return false;
                com_ptr<IMFAttributes> pool;
                if (FAILED(MFCreateAttributes(pool.put(), 1)))
                    return false;
                pool->SetUINT32(MF_SA_D3D11_BINDFLAGS, 0);
                HRESULT allocHr =
                    d->sampleAllocator->InitializeSampleAllocatorEx(4, 16, pool.get(), input.get());
                if (FAILED(allocHr)) {
                    pool->SetUINT32(MF_SA_D3D11_BINDFLAGS, D3D11_BIND_SHADER_RESOURCE);
                    allocHr = d->sampleAllocator->InitializeSampleAllocatorEx(4, 12, pool.get(),
                                                                              input.get());
                }
                if (FAILED(allocHr))
                    return false;
                D3D11_TEXTURE2D_DESC stDesc{};
                stDesc.Width = width;
                stDesc.Height = height;
                stDesc.MipLevels = 1;
                stDesc.ArraySize = 1;
                stDesc.Format = DXGI_FORMAT_NV12;
                stDesc.SampleDesc.Count = 1;
                stDesc.Usage = D3D11_USAGE_STAGING;
                stDesc.BindFlags = 0;
                stDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                if (FAILED(d->d3dDevice->CreateTexture2D(&stDesc, nullptr, d->stagingNv12.put())))
                    return false;
                d->hardwareD3D = true;
            }
            d->videoStream = stream;
        }
        if (audio) {
            // v0.2.1: negotiate a supported AAC bitrate downward if the OS encoder
            // rejects the preferred rate on constrained formats/devices.
            const int candidates[3] = {audio->bitrate, std::min(audio->bitrate, 128000), 96000};
            std::optional<DWORD> createdStream;
            for (int idx = 0; idx < 3 && !createdStream; ++idx) {
                if (idx > 0 && candidates[idx] == candidates[idx - 1])
                    continue;
                com_ptr<IMFMediaType> output, input;
                check(MFCreateMediaType(output.put()), "音频格式");
                check(output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio), "音频格式");
                check(output->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC), "音频格式");
                check(output->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16), "音频格式");
                check(output->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, ExportAudioFormat::sampleRate),
                      "音频格式");
                check(output->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, ExportAudioFormat::channels),
                      "音频格式");
                check(output->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, UINT32(candidates[idx] / 8)),
                      "音频格式");
                DWORD stream = 0;
                if (FAILED(d->writer->AddStream(output.get(), &stream)))
                    continue;
                check(MFCreateMediaType(input.put()), "音频格式");
                check(input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio), "音频格式");
                check(input->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM), "音频格式");
                check(input->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16), "音频格式");
                check(input->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, ExportAudioFormat::sampleRate),
                      "音频格式");
                check(input->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, ExportAudioFormat::channels),
                      "音频格式");
                check(input->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 2 * ExportAudioFormat::channels),
                      "音频格式");
                check(input->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,
                                       2 * ExportAudioFormat::channels * ExportAudioFormat::sampleRate),
                      "音频格式");
                if (SUCCEEDED(d->writer->SetInputMediaType(stream, input.get(), nullptr)))
                    createdStream = stream;
                else
                    break; // AddStream already bound an audio stream on this writer.
            }
            if (!createdStream)
                throw ExportError::failed("无法创建 AAC 混音编码轨");
            d->audioStream = *createdStream;
        }
        if (FAILED(d->writer->BeginWriting())) {
            if (useD3DHardware)
                return false;
            throw ExportError::failed("编码器无法启动");
        }
        return true;
    };

    if (!(video && initWriter(true)))
        initWriter(false);
}

ExportMediaWriter::~ExportMediaWriter() = default;

QSize ExportMediaWriter::encodedSize() const {
    return d->size;
}
bool ExportMediaWriter::usesHardwareD3D() const {
    return d->hardwareD3D;
}

void ExportMediaWriter::appendVideo(const QImage &frame, qint64 time, qint64 duration) {
    if (!d->videoStream || d->finished)
        throw ExportError::failed("视频编码器已失效");
    const size_t bytes = size_t(d->size.width()) * d->size.height() * 3 / 2;
    if (d->hardwareD3D) {
        if (d->nv12Scratch.size() != bytes)
            d->nv12Scratch.resize(bytes);
        convertToNv12(frame, d->size, d->nv12Scratch.data());
        appendNv12(d->nv12Scratch.data(), time, duration);
        return;
    }
    com_ptr<IMFMediaBuffer> buffer;
    check(MFCreateMemoryBuffer(DWORD(bytes), buffer.put()), "无法分配视频帧");
    BYTE *destination = nullptr;
    check(buffer->Lock(&destination, nullptr, nullptr), "无法分配视频帧");
    convertToNv12(frame, d->size, destination);
    buffer->Unlock();
    check(buffer->SetCurrentLength(DWORD(bytes)), "无法分配视频帧");
    com_ptr<IMFSample> sample;
    check(MFCreateSample(sample.put()), "无法分配视频帧");
    check(sample->AddBuffer(buffer.get()), "无法分配视频帧");
    check(sample->SetSampleTime(time), "写入视频帧失败");
    check(sample->SetSampleDuration(std::max<qint64>(duration, 1)), "写入视频帧失败");
    check(d->writer->WriteSample(*d->videoStream, sample.get()), "写入视频帧失败");
}

void ExportMediaWriter::appendNv12(const uchar *nv12, qint64 time, qint64 duration) {
    if (!d->videoStream || d->finished || !nv12)
        throw ExportError::failed("视频编码器已失效");
    if (d->hardwareD3D && d->sampleAllocator && d->stagingNv12 && d->d3dContext) {
        com_ptr<IMFSample> sample;
        HRESULT allocHr = d->sampleAllocator->AllocateSample(sample.put());
        for (int attempt = 0; allocHr == MF_E_SAMPLEALLOCATOR_EMPTY && attempt < 400; ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(attempt < 20 ? 1 : 10));
            allocHr = d->sampleAllocator->AllocateSample(sample.put());
        }
        check(allocHr, "无法分配硬件视频帧");
        com_ptr<IMFMediaBuffer> buffer;
        check(sample->GetBufferByIndex(0, buffer.put()), "无法获取硬件视频缓冲");
        auto dxgiBuf = buffer.try_as<IMFDXGIBuffer>();
        com_ptr<ID3D11Texture2D> target;
        UINT subresource = 0;
        if (!dxgiBuf || FAILED(dxgiBuf->GetResource(IID_PPV_ARGS(target.put()))) || !target ||
            FAILED(dxgiBuf->GetSubresourceIndex(&subresource)))
            throw ExportError::failed("无法获取硬件视频纹理");

        const int w = d->size.width(), h = d->size.height();
        {
            struct DeviceLock {
                IMFDXGIDeviceManager *mgr = nullptr;
                HANDLE handle = nullptr;
                bool locked = false;
                ~DeviceLock() {
                    if (locked && mgr && handle) mgr->UnlockDevice(handle, FALSE);
                }
            } deviceLock{d->dxgiManager.get(), d->dxgiDeviceHandle, false};
            if (d->dxgiManager && d->dxgiDeviceHandle) {
                com_ptr<ID3D11Device> lockedDevice;
                HRESULT lockHr = d->dxgiManager->LockDevice(d->dxgiDeviceHandle,
                                                            IID_PPV_ARGS(lockedDevice.put()), TRUE);
                if (lockHr == MF_E_DXGI_NEW_VIDEO_DEVICE) {
                    d->dxgiManager->CloseDeviceHandle(d->dxgiDeviceHandle);
                    d->dxgiDeviceHandle = nullptr;
                    if (SUCCEEDED(d->dxgiManager->OpenDeviceHandle(&d->dxgiDeviceHandle))) {
                        deviceLock.handle = d->dxgiDeviceHandle;
                        lockHr = d->dxgiManager->LockDevice(d->dxgiDeviceHandle,
                                                            IID_PPV_ARGS(lockedDevice.put()), TRUE);
                    }
                }
                check(lockHr, "无法锁定硬件视频设备");
                deviceLock.locked = true;
            }
            D3D11_MAPPED_SUBRESOURCE mapped{};
            check(d->d3dContext->Map(d->stagingNv12.get(), 0, D3D11_MAP_WRITE, 0, &mapped),
                  "无法映射 NV12 上传缓冲");
            BYTE *dst = static_cast<BYTE *>(mapped.pData);
            const uchar *srcY = nv12;
            const uchar *srcUV = nv12 + size_t(w) * h;
            if (int(mapped.RowPitch) == w) {
                std::memcpy(dst, nv12, size_t(w) * h * 3 / 2);
            } else {
                for (int y = 0; y < h; ++y)
                    std::memcpy(dst + size_t(y) * mapped.RowPitch, srcY + size_t(y) * w, size_t(w));
                BYTE *dstUV = dst + size_t(h) * mapped.RowPitch;
                for (int y = 0; y < h / 2; ++y)
                    std::memcpy(dstUV + size_t(y) * mapped.RowPitch, srcUV + size_t(y) * w, size_t(w));
            }
            d->d3dContext->Unmap(d->stagingNv12.get(), 0);
            d->d3dContext->CopySubresourceRegion(target.get(), subresource, 0, 0, 0,
                                                 d->stagingNv12.get(), 0, nullptr);
        }
        DWORD maxLen = 0;
        if (SUCCEEDED(buffer->GetMaxLength(&maxLen)) && maxLen > 0)
            buffer->SetCurrentLength(maxLen);
        check(sample->SetSampleTime(time), "写入视频帧失败");
        check(sample->SetSampleDuration(std::max<qint64>(duration, 1)), "写入视频帧失败");
        check(d->writer->WriteSample(*d->videoStream, sample.get()), "写入视频帧失败");
        return;
    }
    const DWORD bytes = DWORD(d->size.width()) * d->size.height() * 3 / 2;
    com_ptr<IMFMediaBuffer> buffer;
    check(MFCreateMemoryBuffer(bytes, buffer.put()), "无法分配视频帧");
    BYTE *destination = nullptr;
    check(buffer->Lock(&destination, nullptr, nullptr), "无法分配视频帧");
    std::memcpy(destination, nv12, bytes);
    buffer->Unlock();
    check(buffer->SetCurrentLength(bytes), "无法分配视频帧");
    com_ptr<IMFSample> sample;
    check(MFCreateSample(sample.put()), "无法分配视频帧");
    check(sample->AddBuffer(buffer.get()), "无法分配视频帧");
    check(sample->SetSampleTime(time), "写入视频帧失败");
    check(sample->SetSampleDuration(std::max<qint64>(duration, 1)), "写入视频帧失败");
    check(d->writer->WriteSample(*d->videoStream, sample.get()), "写入视频帧失败");
}

void ExportMediaWriter::appendAudio(const float *interleaved, int frames, qint64 time) {
    if (!d->audioStream || d->finished)
        throw ExportError::failed("写入音频失败");
    if (frames <= 0)
        return;
    const int count = frames * ExportAudioFormat::channels;
    const DWORD bytes = DWORD(count) * sizeof(qint16);
    com_ptr<IMFMediaBuffer> buffer;
    check(MFCreateMemoryBuffer(bytes, buffer.put()), "写入音频失败");
    BYTE *destination = nullptr;
    check(buffer->Lock(&destination, nullptr, nullptr), "写入音频失败");
    auto *pcm = reinterpret_cast<qint16 *>(destination);
    for (int i = 0; i < count; ++i) {
        const float v = std::isfinite(interleaved[i]) ? std::clamp(interleaved[i], -1.0f, 1.0f) : 0;
        pcm[i] = qint16(std::lround(v * 32767.0f));
    }
    buffer->Unlock();
    check(buffer->SetCurrentLength(bytes), "写入音频失败");
    com_ptr<IMFSample> sample;
    check(MFCreateSample(sample.put()), "写入音频失败");
    check(sample->AddBuffer(buffer.get()), "写入音频失败");
    check(sample->SetSampleTime(time), "写入音频失败");
    check(sample->SetSampleDuration(qint64(frames) * 10000000 / ExportAudioFormat::sampleRate),
          "写入音频失败");
    check(d->writer->WriteSample(*d->audioStream, sample.get()), "写入音频失败");
}

void ExportMediaWriter::finish() {
    if (d->finished)
        return;
    d->finished = true;
    check(d->writer->Finalize(), "编码器结束异常");
    // Releasing the sink closes the file for the header relocation.
    d->releaseVideoHardware();
}
} // namespace dogsc
