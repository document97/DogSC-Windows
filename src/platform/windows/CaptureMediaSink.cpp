#include "CaptureMediaSink.h"
#include "D3D11HardwareAdapter.h"
#include "FragmentedMp4Sink.h"
#include "core/Primitives.h"
#include <QDebug>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>
#include <objbase.h>
#include <codecapi.h>
#include <d3d11_4.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <strmif.h>
namespace dogsc {
namespace {
QString hresultText(HRESULT hr) {
    return QStringLiteral("0x%1").arg(quint32(hr), 8, 16, QLatin1Char('0'));
}
void create(HRESULT hr, const char *what) {
    if (SUCCEEDED(hr)) return;
    qWarning("capture writer: %s failed (0x%08lx)", what, static_cast<unsigned long>(hr));
    throw ScreenRecorderError(ScreenRecorderError::Kind::cannotCreateWriter);
}
LONGLONG ticks(double seconds) {
    return LONGLONG(std::llround(seconds * 1e7));
}
void tagColor(IMFMediaType *type) {
    // Standard Rec.709 SDR (1-1-1) so players do not apply mismatched sRGB gamma curves.
    type->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
    type->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
    type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
    type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
}
winrt::com_ptr<IMFMediaType> videoType(GUID subtype, QSize size, int fps) {
    winrt::com_ptr<IMFMediaType> type;
    create(MFCreateMediaType(type.put()), "video type");
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID(MF_MT_SUBTYPE, subtype);
    type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(type.get(), MF_MT_FRAME_SIZE, UINT32(size.width()), UINT32(size.height()));
    MFSetAttributeRatio(type.get(), MF_MT_FRAME_RATE, UINT32(fps), 1);
    MFSetAttributeRatio(type.get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    tagColor(type.get());
    return type;
}

class MediaFoundationCaptureSink final : public CaptureSampleSink {
  public:
    explicit MediaFoundationCaptureSink(const CaptureSinkOptions &options)
        : m_device(options.device), m_size(options.size), m_fps(std::max(options.frameRate, 1)),
          m_audio(options.audio) {
        if (!m_device || m_size.width() < 2 || m_size.height() < 2 || m_size.width() % 2 ||
            m_size.height() % 2)
            throw ScreenRecorderError(ScreenRecorderError::Kind::cannotCreateWriter);
        if (m_audio && (m_audio->channels < 1 || m_audio->channels > 2 ||
                        (m_audio->sampleRate != 44100 && m_audio->sampleRate != 48000) ||
                        !((m_audio->isFloat && m_audio->bitsPerSample == 32) ||
                          (!m_audio->isFloat && m_audio->bitsPerSample == 16))))
            m_audio.reset(); // AAC accepts 44.1/48 kHz mono or stereo only
        m_mfSession.start();
        m_device->GetImmediateContext(m_context.put());
        if (auto multithread = m_device.try_as<ID3D11Multithread>())
            multithread->SetMultithreadProtected(TRUE);
        m_videoDevice = m_device.try_as<ID3D11VideoDevice>();
        m_videoContext = m_context.try_as<ID3D11VideoContext>();
        if (!m_videoDevice || !m_videoContext)
            throw ScreenRecorderError(ScreenRecorderError::Kind::cannotCreateWriter);
        create(MFCreateDXGIDeviceManager(&m_resetToken, m_manager.put()), "device manager");
        create(m_manager->ResetDevice(m_device.get(), m_resetToken), "device manager reset");
        HANDLE handle = nullptr;
        create(m_manager->OpenDeviceHandle(&handle), "device manager handle");
        m_dxgiDeviceHandle.reset(m_manager.get(), handle);

        winrt::com_ptr<IMFAttributes> attributes;
        create(MFCreateAttributes(attributes.put(), 6), "writer attributes");
        attributes->SetUnknown(MF_SINK_WRITER_D3D_MANAGER, m_manager.get());
        attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        attributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
        attributes->SetUINT32(MF_LOW_LATENCY, TRUE);

        const bool hevc = options.codec == CaptureCodec::hevc;
        auto output = videoType(hevc ? MFVideoFormat_HEVC : MFVideoFormat_H264, m_size, m_fps);
        qint64 rawBitrate = exportVideoBitrate(m_size.width(), m_size.height(), m_fps);
        if (hevc && options.compactWindowHevc)
            rawBitrate = std::max<qint64>(qint64(std::llround(double(rawBitrate) * 0.55)), 1'500'000);
        const auto bitrate = UINT32(rawBitrate);
        output->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
        output->SetUINT32(MF_MT_MPEG2_PROFILE, hevc ? UINT32(eAVEncH265VProfile_Main_420_8)
                                                    : UINT32(eAVEncH264VProfile_High));
        winrt::com_ptr<IMFMediaType> aac;
        if (m_audio) {
            create(MFCreateMediaType(aac.put()), "audio type");
            aac->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            aac->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
            aac->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            aac->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, UINT32(m_audio->sampleRate));
            aac->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, UINT32(m_audio->channels));
            aac->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 192000 / 8);
        }
        // Both HEVC and H.264 use our fragmented MP4 writer: MF's built-in FMPEG4
        // sink rejects HEVC and drops VFR frame deltas at fragment boundaries (no tfdt).
        m_mediaSink = makeFragmentedMp4MediaSink(options.path, output.get(), aac.get());
        create(MFCreateSinkWriterFromMediaSink(m_mediaSink.get(), attributes.get(),
                                               m_writer.put()),
               "sink writer");
        m_videoStream = 0;
        m_audioStream = 1;
        auto input = videoType(MFVideoFormat_NV12, m_size, m_fps);
        winrt::com_ptr<IMFAttributes> encoding;
        create(MFCreateAttributes(encoding.put(), 8), "encoder attributes");
        // One-second keyframes keep editor seeks short; B-frames stay off.
        // Try full attribute set first; if a strict vendor MFT (Intel QSV / NVIDIA NVENC)
        // rejects one optional knob, fall back progressively and apply each knob individually
        // through ICodecAPI below so B-frames stay disabled and low-latency stays enabled.
        encoding->SetUINT32(CODECAPI_AVEncCommonRateControlMode,
                            eAVEncCommonRateControlMode_PeakConstrainedVBR);
        encoding->SetUINT32(CODECAPI_AVEncCommonMeanBitRate, bitrate);
        encoding->SetUINT32(CODECAPI_AVEncCommonMaxBitRate, bitrate * 3 / 2);
        encoding->SetUINT32(CODECAPI_AVEncMPVGOPSize, UINT32(m_fps));
        encoding->SetUINT32(CODECAPI_AVEncMPVDefaultBPictureCount, 0);
        encoding->SetUINT32(CODECAPI_AVEncCommonRealTime, TRUE);
        encoding->SetUINT32(CODECAPI_AVLowLatencyMode, TRUE);
        encoding->SetUINT32(CODECAPI_AVEncCommonQualityVsSpeed, 35);
        HRESULT inputHr = m_writer->SetInputMediaType(m_videoStream, input.get(), encoding.get());
        if (FAILED(inputHr)) {
            winrt::com_ptr<IMFAttributes> minimal;
            if (SUCCEEDED(MFCreateAttributes(minimal.put(), 2))) {
                minimal->SetUINT32(CODECAPI_AVEncMPVGOPSize, UINT32(m_fps));
                minimal->SetUINT32(CODECAPI_AVEncMPVDefaultBPictureCount, 0);
                inputHr = m_writer->SetInputMediaType(m_videoStream, input.get(), minimal.get());
            }
        }
        if (FAILED(inputHr))
            inputHr = m_writer->SetInputMediaType(m_videoStream, input.get(), nullptr);
        create(inputHr, "video input type");
        if (SUCCEEDED(m_writer->GetServiceForStream(m_videoStream, GUID_NULL,
                                                    IID_PPV_ARGS(m_codecApi.put()))) &&
            m_codecApi) {
            CodecApiTuning tuning;
            tuning.preferPeakConstrainedVbr = true;
            tuning.meanBitrate = bitrate;
            tuning.maxBitrate = bitrate * 3 / 2;
            tuning.gopSize = UINT32(m_fps);
            tuning.disableBFrames = true;
            tuning.realTime = true;
            tuning.lowLatency = true;
            tuning.qualityVsSpeed = 35;
            applyCodecApiTuning(m_codecApi.get(), tuning);
        }

        if (m_audio) {
            winrt::com_ptr<IMFMediaType> pcm;
            create(MFCreateMediaType(pcm.put()), "audio type");
            pcm->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            pcm->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
            pcm->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            pcm->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, UINT32(m_audio->sampleRate));
            pcm->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, UINT32(m_audio->channels));
            pcm->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, UINT32(2 * m_audio->channels));
            pcm->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,
                           UINT32(2 * m_audio->channels * m_audio->sampleRate));
            create(m_writer->SetInputMediaType(m_audioStream, pcm.get(), nullptr),
                   "audio input type");
        }

        create(MFCreateVideoSampleAllocatorEx(IID_PPV_ARGS(m_allocator.put())), "sample pool");
        create(m_allocator->SetDirectXManager(m_manager.get()), "sample pool device");
        winrt::com_ptr<IMFAttributes> pool;
        create(MFCreateAttributes(pool.put(), 1), "sample pool attributes");
        pool->SetUINT32(MF_SA_D3D11_BINDFLAGS, D3D11_BIND_RENDER_TARGET);
        HRESULT poolHr = m_allocator->InitializeSampleAllocatorEx(8, 24, pool.get(), input.get());
        if (FAILED(poolHr)) {
            // Retry with a smaller pool for low-VRAM iGPUs or strict driver bind rules.
            poolHr = m_allocator->InitializeSampleAllocatorEx(4, 12, pool.get(), input.get());
        }
        if (FAILED(poolHr)) {
            pool->SetUINT32(MF_SA_D3D11_BINDFLAGS,
                            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
            poolHr = m_allocator->InitializeSampleAllocatorEx(4, 12, pool.get(), input.get());
        }
        create(poolHr, "sample pool init");
    }
    ~MediaFoundationCaptureSink() override {
        m_inputViews.clear();
        m_outputViews.clear();
        m_codecApi = nullptr;
        m_writer = nullptr;
        m_mediaSink = nullptr;
        m_allocator = nullptr;
        m_dxgiDeviceHandle.reset();
        m_manager = nullptr;
        // m_mfSession destructs last so every COM/MF object releases before MFShutdown().
    }

    void attachWorkerThread() override {
        m_comInitialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    }
    void detachWorkerThread() override {
        if (m_comInitialized) CoUninitialize();
    }
    bool hasAudio() const override {
        return m_audio.has_value();
    }
    bool start(double firstPresentationTime) override {
        if (!m_writer) return false;
        m_firstPresentationTime = firstPresentationTime;
        m_lastKeyframeTime = firstPresentationTime;
        return succeeded(m_writer->BeginWriting(), "编码器无法开始写入");
    }
    bool failed() const override {
        return m_failed;
    }
    std::optional<QString> error() const override {
        return m_error;
    }
    bool readyForVideo() override {
        return !m_failed;
    }
    bool appendVideo(const CaptureVideoSample &sample, double presentationTime) override {
        const auto *frame = static_cast<const D3D11CaptureFrame *>(sample.payload.get());
        if (!frame || !frame->texture) return false;
        winrt::com_ptr<IMFSample> encoded;
        // Drop immediately when the encoder pool is saturated rather than sleeping on the
        // shared worker thread (default Windows timer ticks would stall both video and audio).
        const HRESULT allocated = m_allocator->AllocateSample(encoded.put());
        if (allocated == MF_E_SAMPLEALLOCATOR_EMPTY) return false;
        if (!succeeded(allocated, "无法分配视频帧")) return false;
        winrt::com_ptr<IMFMediaBuffer> buffer;
        if (!succeeded(encoded->GetBufferByIndex(0, buffer.put()), "无法分配视频帧")) return false;
        auto dxgi = buffer.try_as<IMFDXGIBuffer>();
        winrt::com_ptr<ID3D11Texture2D> target;
        UINT subresource = 0;
        if (!dxgi || !succeeded(dxgi->GetResource(IID_PPV_ARGS(target.put())), "无法分配视频帧") ||
            !succeeded(dxgi->GetSubresourceIndex(&subresource), "无法分配视频帧"))
            return false;
        if (!convert(frame->texture.get(), target.get(), subresource)) return false;
        // Only force a keyframe during sparse VFR desktop capture when hardware GOPSize
        // would take multiple seconds to trigger. During continuous high-FPS game capture,
        // let the encoder's native GOPSize emit keyframes without pipeline stalls.
        ++m_framesSinceKeyframe;
        const double sinceKeyframe = presentationTime - m_lastKeyframeTime;
        if (m_codecApi && sinceKeyframe >= 1.5 && m_framesSinceKeyframe < std::max(m_fps / 2, 1)) {
            VARIANT force{};
            force.vt = VT_UI4;
            force.ulVal = 1;
            if (SUCCEEDED(m_codecApi->SetValue(&CODECAPI_AVEncVideoForceKeyFrame, &force))) {
                m_lastKeyframeTime = presentationTime;
                m_framesSinceKeyframe = 0;
            }
        } else if (sinceKeyframe >= 1.0 && m_framesSinceKeyframe >= m_fps) {
            m_lastKeyframeTime = presentationTime;
            m_framesSinceKeyframe = 0;
        }
        encoded->SetSampleTime(ticks(presentationTime - m_firstPresentationTime));
        encoded->SetSampleDuration(ticks(1.0 / m_fps));
        DWORD length = 0;
        buffer->GetMaxLength(&length);
        buffer->SetCurrentLength(length);
        return succeeded(m_writer->WriteSample(m_videoStream, encoded.get()), "视频帧写入失败");
    }
    bool readyForAudio() override {
        return !m_failed;
    }
    bool appendAudio(const CaptureAudioSample &sample, double presentationTime) override {
        const auto *pcm = static_cast<const PcmCaptureBuffer *>(sample.payload.get());
        if (!m_audio || !pcm || sample.format != *m_audio) return false;
        const int channels = m_audio->channels;
        const qsizetype frames = pcm->data.size() / (channels * m_audio->bitsPerSample / 8);
        if (frames <= 0) return true;
        const DWORD bytes = DWORD(frames * channels * 2);
        winrt::com_ptr<IMFMediaBuffer> buffer;
        if (!succeeded(MFCreateMemoryBuffer(bytes, buffer.put()), "系统声音写入失败")) return false;
        BYTE *data = nullptr;
        const HRESULT lockHr = buffer->Lock(&data, nullptr, nullptr);
        if (!succeeded(lockHr, "系统声音写入失败") || !data) {
            if (SUCCEEDED(lockHr)) buffer->Unlock();
            return false;
        }
        auto *out = reinterpret_cast<qint16 *>(data);
        if (m_audio->isFloat) {
            const auto *in = reinterpret_cast<const float *>(pcm->data.constData());
            for (qsizetype i = 0; i < frames * channels; ++i)
                out[i] = qint16(std::lrint(std::clamp(in[i], -1.0f, 1.0f) * 32767.0f));
        } else {
            memcpy(out, pcm->data.constData(), bytes);
        }
        buffer->Unlock();
        buffer->SetCurrentLength(bytes);
        winrt::com_ptr<IMFSample> encoded;
        if (!succeeded(MFCreateSample(encoded.put()), "系统声音写入失败")) return false;
        encoded->AddBuffer(buffer.get());
        encoded->SetSampleTime(ticks(presentationTime - m_firstPresentationTime));
        encoded->SetSampleDuration(ticks(double(frames) / m_audio->sampleRate));
        if (!m_writer) return false;
        return succeeded(m_writer->WriteSample(m_audioStream, encoded.get()), "系统声音写入失败");
    }
    bool finish() override {
        m_finishing.store(true, std::memory_order_release);
        winrt::com_ptr<IMFSinkWriter> writer;
        {
            std::lock_guard lock(m_lifecycleMutex);
            writer = std::exchange(m_writer, nullptr);
        }
        if (!writer) return false;
        const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        const bool ok = succeeded(writer->Finalize(), "编码器没有完成文件写入");
        writer = nullptr;
        {
            std::lock_guard lock(m_lifecycleMutex);
            m_inputViews.clear();
            m_outputViews.clear();
            m_codecApi = nullptr;
            m_mediaSink = nullptr;
        }
        if (com) CoUninitialize();
        return ok;
    }
    void cancel() override {
        // Shut down the custom MP4 sink so any timed-out finalize releases the .mp4 handle immediately.
        winrt::com_ptr<IMFMediaSink> mediaSink;
        winrt::com_ptr<IMFSinkWriter> writer;
        {
            std::lock_guard lock(m_lifecycleMutex);
            mediaSink = std::exchange(m_mediaSink, nullptr);
            if (!m_finishing.load(std::memory_order_acquire))
                writer = std::exchange(m_writer, nullptr);
        }
        if (mediaSink)
            (void)mediaSink->Shutdown();
        writer = nullptr;
    }

  private:
    bool succeeded(HRESULT hr, const char *what) {
        if (SUCCEEDED(hr)) return true;
        m_failed = true;
        if (!m_error)
            m_error = QStringLiteral("%1（%2）").arg(QString::fromUtf8(what), hresultText(hr));
        return false;
    }
    bool convert(ID3D11Texture2D *source, ID3D11Texture2D *target, UINT subresource) {
        struct DeviceLock {
            IMFDXGIDeviceManager *mgr = nullptr;
            HANDLE handle = nullptr;
            bool locked = false;
            ~DeviceLock() {
                if (locked && mgr && handle) mgr->UnlockDevice(handle, FALSE);
            }
        } deviceLock{m_manager.get(), m_dxgiDeviceHandle.handle, false};
        if (m_manager && m_dxgiDeviceHandle.handle) {
            winrt::com_ptr<ID3D11Device> lockedDevice;
            HRESULT lockHr = m_manager->LockDevice(m_dxgiDeviceHandle.handle,
                                                   IID_PPV_ARGS(lockedDevice.put()), TRUE);
            if (lockHr == MF_E_DXGI_NEW_VIDEO_DEVICE) {
                m_dxgiDeviceHandle.reset();
                HANDLE newHandle = nullptr;
                if (SUCCEEDED(m_manager->OpenDeviceHandle(&newHandle))) {
                    m_dxgiDeviceHandle.reset(m_manager.get(), newHandle);
                    deviceLock.handle = m_dxgiDeviceHandle.handle;
                    lockHr = m_manager->LockDevice(m_dxgiDeviceHandle.handle,
                                                   IID_PPV_ARGS(lockedDevice.put()), TRUE);
                }
            }
            if (!succeeded(lockHr, "无法锁定硬件视频设备")) return false;
            deviceLock.locked = true;
        }
        D3D11_TEXTURE2D_DESC in{};
        source->GetDesc(&in);
        if (!m_processor || m_processorInput != QSize(int(in.Width), int(in.Height))) {
            m_inputViews.clear();
            m_outputViews.clear();
            m_processor = nullptr;
            m_enumerator = nullptr;
            D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{};
            content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
            content.InputFrameRate = {UINT(m_fps), 1};
            content.InputWidth = in.Width;
            content.InputHeight = in.Height;
            content.OutputFrameRate = {UINT(m_fps), 1};
            content.OutputWidth = UINT(m_size.width());
            content.OutputHeight = UINT(m_size.height());
            content.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
            if (!succeeded(m_videoDevice->CreateVideoProcessorEnumerator(&content,
                                                                         m_enumerator.put()),
                           "无法转换视频帧") ||
                !succeeded(m_videoDevice->CreateVideoProcessor(m_enumerator.get(), 0,
                                                               m_processor.put()),
                           "无法转换视频帧"))
                return false;
            m_processorInput = QSize(int(in.Width), int(in.Height));
            if (auto vc1 = m_videoContext.try_as<ID3D11VideoContext1>()) {
                vc1->VideoProcessorSetStreamColorSpace1(m_processor.get(), 0,
                                                        DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
                vc1->VideoProcessorSetOutputColorSpace1(
                    m_processor.get(), DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709);
            } else {
                D3D11_VIDEO_PROCESSOR_COLOR_SPACE rgb{};
                rgb.RGB_Range = 0; // full-range desktop RGB
                D3D11_VIDEO_PROCESSOR_COLOR_SPACE yuv{};
                yuv.YCbCr_Matrix = 1; // BT.709
                yuv.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
                m_videoContext->VideoProcessorSetStreamColorSpace(m_processor.get(), 0, &rgb);
                m_videoContext->VideoProcessorSetOutputColorSpace(m_processor.get(), &yuv);
            }
            m_videoContext->VideoProcessorSetStreamFrameFormat(m_processor.get(), 0,
                                                               D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
            // Disable vendor driver auto-enhancement (sharpening/contrast/denoise on Intel/AMD)
            // so screen text and UI colors stay pixel-accurate with lower GPU cost.
            m_videoContext->VideoProcessorSetStreamAutoProcessingMode(m_processor.get(), 0, FALSE);
            // Aspect-fit at the encoder boundary, black letterbox.
            const double scale = std::min(double(m_size.width()) / in.Width,
                                          double(m_size.height()) / in.Height);
            const LONG w = LONG(std::lround(in.Width * scale)) & ~1L;
            const LONG h = LONG(std::lround(in.Height * scale)) & ~1L;
            const LONG x = ((m_size.width() - w) / 2) & ~1L, y = ((m_size.height() - h) / 2) & ~1L;
            const RECT destination{x, y, x + w, y + h};
            m_videoContext->VideoProcessorSetStreamDestRect(m_processor.get(), 0, TRUE, &destination);
            // Drivers interpret YCbCr backgrounds inconsistently; RGB black is converted
            // with the output colour space on every tested path.
            D3D11_VIDEO_COLOR black{};
            black.RGBA = {0, 0, 0, 1};
            m_videoContext->VideoProcessorSetOutputBackgroundColor(m_processor.get(), FALSE, &black);
            const RECT full{0, 0, LONG(m_size.width()), LONG(m_size.height())};
            m_videoContext->VideoProcessorSetOutputTargetRect(m_processor.get(), TRUE, &full);
        }
        ID3D11VideoProcessorInputView *inputViewPtr = nullptr;
        for (const auto &entry : m_inputViews) {
            if (entry.texture.get() == source) {
                inputViewPtr = entry.view.get();
                break;
            }
        }
        winrt::com_ptr<ID3D11VideoProcessorInputView> transientInputView;
        if (!inputViewPtr) {
            D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC inputDesc{};
            inputDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
            winrt::com_ptr<ID3D11VideoProcessorInputView> created;
            if (!succeeded(m_videoDevice->CreateVideoProcessorInputView(source, m_enumerator.get(),
                                                                        &inputDesc, created.put()),
                           "无法转换视频帧"))
                return false;
            inputViewPtr = created.get();
            // Match TexturePool's 24-texture cap with FIFO eviction so stale GPU textures
            // are never pinned in VRAM across long recording sessions.
            if (m_inputViews.size() >= 24)
                m_inputViews.erase(m_inputViews.begin());
            winrt::com_ptr<ID3D11Texture2D> ref;
            ref.copy_from(source);
            m_inputViews.push_back({std::move(ref), std::move(created)});
        }
        ID3D11VideoProcessorOutputView *outputViewPtr = nullptr;
        for (const auto &entry : m_outputViews) {
            if (entry.texture == target && entry.subresource == subresource) {
                outputViewPtr = entry.view.get();
                break;
            }
        }
        winrt::com_ptr<ID3D11VideoProcessorOutputView> transientOutputView;
        if (!outputViewPtr) {
            D3D11_TEXTURE2D_DESC out{};
            target->GetDesc(&out);
            D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC outputDesc{};
            if (out.ArraySize > 1) {
                outputDesc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2DARRAY;
                outputDesc.Texture2DArray.FirstArraySlice = subresource;
                outputDesc.Texture2DArray.ArraySize = 1;
            } else {
                outputDesc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
            }
            winrt::com_ptr<ID3D11VideoProcessorOutputView> created;
            if (!succeeded(m_videoDevice->CreateVideoProcessorOutputView(
                               target, m_enumerator.get(), &outputDesc, created.put()),
                           "无法转换视频帧"))
                return false;
            outputViewPtr = created.get();
            if (m_outputViews.size() < 48) {
                m_outputViews.push_back({target, subresource, std::move(created)});
            } else {
                transientOutputView = std::move(created);
            }
        }
        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = inputViewPtr;
        return succeeded(m_videoContext->VideoProcessorBlt(m_processor.get(), outputViewPtr, 0,
                                                           1, &stream),
                         "无法转换视频帧");
    }

    struct CachedInputView {
        winrt::com_ptr<ID3D11Texture2D> texture;
        winrt::com_ptr<ID3D11VideoProcessorInputView> view;
    };
    struct CachedOutputView {
        ID3D11Texture2D *texture = nullptr;
        UINT subresource = 0;
        winrt::com_ptr<ID3D11VideoProcessorOutputView> view;
    };
    struct MfSessionScope {
        bool started = false;
        void start() {
            if (!started) {
                create(MFStartup(MF_VERSION), "MFStartup");
                started = true;
            }
        }
        ~MfSessionScope() {
            if (started) MFShutdown();
        }
    };
    struct DxgiDeviceHandleScope {
        IMFDXGIDeviceManager *manager = nullptr;
        HANDLE handle = nullptr;
        void reset(IMFDXGIDeviceManager *mgr = nullptr, HANDLE h = nullptr) {
            if (manager && handle)
                manager->CloseDeviceHandle(handle);
            manager = mgr;
            handle = h;
        }
        ~DxgiDeviceHandleScope() {
            reset();
        }
    };
    // Declared first so it constructs first and destructs LAST (after all MF/COM members).
    MfSessionScope m_mfSession;
    std::mutex m_lifecycleMutex;
    winrt::com_ptr<ID3D11Device> m_device;
    winrt::com_ptr<IMFMediaSink> m_mediaSink;
    winrt::com_ptr<ID3D11DeviceContext> m_context;
    winrt::com_ptr<ID3D11VideoDevice> m_videoDevice;
    winrt::com_ptr<ID3D11VideoContext> m_videoContext;
    winrt::com_ptr<ID3D11VideoProcessorEnumerator> m_enumerator;
    winrt::com_ptr<ID3D11VideoProcessor> m_processor;
    QSize m_processorInput;
    std::vector<CachedInputView> m_inputViews;
    std::vector<CachedOutputView> m_outputViews;
    winrt::com_ptr<IMFDXGIDeviceManager> m_manager;
    DxgiDeviceHandleScope m_dxgiDeviceHandle;
    UINT m_resetToken = 0;
    winrt::com_ptr<IMFSinkWriter> m_writer;
    winrt::com_ptr<ICodecAPI> m_codecApi;
    winrt::com_ptr<IMFVideoSampleAllocatorEx> m_allocator;
    DWORD m_videoStream = 0, m_audioStream = 0;
    QSize m_size;
    int m_fps;
    std::optional<CaptureAudioFormat> m_audio;
    double m_firstPresentationTime = 0, m_lastKeyframeTime = 0;
    int m_framesSinceKeyframe = 0;
    bool m_comInitialized = false, m_failed = false;
    std::atomic<bool> m_finishing{false};
    std::optional<QString> m_error;
};
} // namespace

std::unique_ptr<CaptureSampleSink> makeMediaFoundationCaptureSink(const CaptureSinkOptions &options) {
    return std::make_unique<MediaFoundationCaptureSink>(options);
}
} // namespace dogsc
