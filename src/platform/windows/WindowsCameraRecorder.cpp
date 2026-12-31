#include "WindowsCameraRecorder.h"
#include "D3D11HardwareAdapter.h"
#include "MfByteStreamUtil.h"
#include "WindowsCameraPreview.h"
#include <QElapsedTimer>
#include <QScopeGuard>
#include "core/Primitives.h"
#include <QFile>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <future>
#include <thread>
#include <objbase.h>
#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <winrt/base.h>
namespace dogsc {
namespace {
// MFSampleExtension_DeviceReferenceSystemTime (QPC time of the frame); declared only
// for newer NTDDI targets. A miss falls back to anchoring device time once.
const GUID deviceReferenceSystemTime{
    0x6523775a, 0xba2d, 0x405f, {0xb2, 0xc5, 0x01, 0xff, 0x88, 0xe2, 0xe8, 0xf6}};
using winrt::check_hresult;
using winrt::com_ptr;
double qpcSeconds() {
    LARGE_INTEGER counter, frequency;
    QueryPerformanceCounter(&counter);
    QueryPerformanceFrequency(&frequency);
    return double(counter.QuadPart) / double(frequency.QuadPart);
}
double wallSeconds() {
    using namespace std::chrono;
    return duration<double>(system_clock::now().time_since_epoch()).count();
}
CameraRecorderError failed(const QString &reason) {
    return CameraRecorderError(CameraRecorderError::Kind::recordingFailed, QStringLiteral("摄像头"),
                               reason);
}
com_ptr<IMFMediaSource> cameraSource(const QString &deviceId) {
    com_ptr<IMFAttributes> attributes;
    check_hresult(MFCreateAttributes(attributes.put(), 2));
    check_hresult(attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                                      MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID));
    check_hresult(attributes->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK,
                                        reinterpret_cast<LPCWSTR>(deviceId.utf16())));
    com_ptr<IMFMediaSource> source;
    check_hresult(MFCreateDeviceSource(attributes.get(), source.put()));
    return source;
}
struct NativeFormat {
    com_ptr<IMFMediaType> type;
    UINT32 width = 0, height = 0;
    double fps = 0;
};
std::vector<NativeFormat> nativeFormats(IMFSourceReader *reader) {
    std::vector<NativeFormat> result;
    for (DWORD i = 0;; ++i) {
        com_ptr<IMFMediaType> type;
        if (FAILED(reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, i, type.put())))
            break;
        NativeFormat format{type};
        MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &format.width, &format.height);
        UINT32 numerator = 0, denominator = 1;
        MFGetAttributeRatio(type.get(), MF_MT_FRAME_RATE, &numerator, &denominator);
        format.fps = denominator ? double(numerator) / denominator : 0;
        result.push_back(format);
    }
    return result;
}
} // namespace

CameraRecorderError::CameraRecorderError(Kind kind, const QString &name, const QString &reason)
    : std::runtime_error((kind == Kind::permissionDenied
                              ? QStringLiteral("没有%1采集权限。").arg(name)
                          : kind == Kind::configurationFailed
                              ? QStringLiteral("无法配置%1录制。").arg(name)
                              : QStringLiteral("%1录制失败：%2").arg(name, reason))
                             .toStdString()),
      kind(kind) {}

struct WindowsCameraRecorder::State {
    mutable QMutex mutex;
    std::thread worker;
    std::atomic<bool> stopping = false;
    UnexpectedStop unexpectedStop;
    PreviewSink previewSink;
    QElapsedTimer sincePreview;
    bool recording = false, paused = false, awaitingResume = false;
    std::optional<double> firstHost, lastRaw, pauseStartedAt, startedAt, hostOffset;
    double lastDuration = 0, accumulatedPause = 0;
    std::optional<CameraCaptureResolution> dimensions;
    com_ptr<IMFSinkWriter> writer;
    DWORD stream = 0;
    CameraCaptureDiagnosticsRecorder diagnostics;

    void run(QString deviceId, std::optional<CameraCaptureResolution> requested, QString path,
             std::shared_ptr<std::promise<void>> first) {
        bool signaled = false;
        auto signal = [&](std::exception_ptr error) {
            if (signaled) return;
            signaled = true;
            if (error)
                first->set_exception(error);
            else
                first->set_value();
        };
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            check_hresult(MFStartup(MF_VERSION));
            struct Shutdown {
                ~Shutdown() {
                    MFShutdown();
                }
            } shutdown;
            const auto source = cameraSource(deviceId);
            com_ptr<IMFAttributes> readerAttributes;
            check_hresult(MFCreateAttributes(readerAttributes.put(), 1));
            readerAttributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
            com_ptr<IMFSourceReader> reader;
            check_hresult(MFCreateSourceReaderFromMediaSource(source.get(), readerAttributes.get(),
                                                              reader.put()));
            // The requested size at its fastest rate up to 60 fps, else the largest.
            auto formats = nativeFormats(reader.get());
            if (formats.empty())
                throw CameraRecorderError(CameraRecorderError::Kind::configurationFailed);
            std::stable_sort(formats.begin(), formats.end(), [&](const auto &a, const auto &b) {
                const bool aMatch = requested && int(a.width) == requested->width &&
                                    int(a.height) == requested->height;
                const bool bMatch = requested && int(b.width) == requested->width &&
                                    int(b.height) == requested->height;
                if (aMatch != bMatch) return aMatch;
                if (a.width * a.height != b.width * b.height)
                    return a.width * a.height > b.width * b.height;
                const double af = std::min(a.fps, 60.0), bf = std::min(b.fps, 60.0);
                return af > bf;
            });
            const auto &chosen = formats.front();
            check_hresult(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr,
                                                      chosen.type.get()));
            com_ptr<IMFMediaType> nv12;
            check_hresult(MFCreateMediaType(nv12.put()));
            nv12->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            nv12->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
            MFSetAttributeSize(nv12.get(), MF_MT_FRAME_SIZE, chosen.width, chosen.height);
            check_hresult(
                reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, nv12.get()));
            com_ptr<IMFMediaType> current;
            check_hresult(
                reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, current.put()));
            const int fps = std::clamp(int(std::lround(chosen.fps)), 1, 60);
            {
                QMutexLocker lock(&mutex);
                dimensions = CameraCaptureResolution{int(chosen.width), int(chosen.height)};
            }

            com_ptr<IMFAttributes> writerAttributes;
            check_hresult(MFCreateAttributes(writerAttributes.put(), 2));
            writerAttributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
            // The project keeps the original camera-0001.mov name; MF picks the
            // container from the extension, so state it explicitly. Fragmented like
            // the original's 2 s movie fragments, so a crash keeps the take.
            writerAttributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_FMPEG4);
            com_ptr<IMFSinkWriter> sink;
            check_hresult(createMfSinkWriter(path, writerAttributes.get(), sink.put()));
            com_ptr<IMFMediaType> h264;
            check_hresult(MFCreateMediaType(h264.put()));
            h264->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            h264->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
            h264->SetUINT32(MF_MT_AVG_BITRATE,
                            UINT32(exportVideoBitrate(int(chosen.width), int(chosen.height), fps)));
            h264->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            h264->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
            MFSetAttributeSize(h264.get(), MF_MT_FRAME_SIZE, chosen.width, chosen.height);
            MFSetAttributeRatio(h264.get(), MF_MT_FRAME_RATE, UINT32(fps), 1);
            MFSetAttributeRatio(h264.get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            DWORD streamIndex = 0;
            check_hresult(sink->AddStream(h264.get(), &streamIndex));
            com_ptr<IMFAttributes> encoding;
            check_hresult(MFCreateAttributes(encoding.put(), 2));
            encoding->SetUINT32(CODECAPI_AVEncMPVGOPSize, UINT32(fps));
            encoding->SetUINT32(CODECAPI_AVEncMPVDefaultBPictureCount, 0);
            HRESULT camInputHr = sink->SetInputMediaType(streamIndex, current.get(), encoding.get());
            if (FAILED(camInputHr))
                camInputHr = sink->SetInputMediaType(streamIndex, current.get(), nullptr);
            check_hresult(camInputHr);
            com_ptr<ICodecAPI> camCodecApi;
            if (SUCCEEDED(sink->GetServiceForStream(streamIndex, GUID_NULL,
                                                    IID_PPV_ARGS(camCodecApi.put()))) &&
                camCodecApi) {
                CodecApiTuning tuning;
                tuning.gopSize = UINT32(fps);
                tuning.disableBFrames = true;
                applyCodecApiTuning(camCodecApi.get(), tuning);
            }
            check_hresult(sink->BeginWriting());
            {
                QMutexLocker lock(&mutex);
                writer = sink;
                stream = streamIndex;
            }
            UINT32 stride = 0;
            if (FAILED(current->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride)) || INT32(stride) <= 0)
                stride = chosen.width;
            const CameraFrameLayout layout{int(chosen.width), int(chosen.height),
                                           MFVideoFormat_NV12.Data1, 2,
                                           {int(stride), int(stride)}};
            diagnostics.beginRecording();
            while (!stopping) {
                DWORD index = 0, flags = 0;
                LONGLONG timestamp = 0;
                com_ptr<IMFSample> sample;
                check_hresult(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &index,
                                                 &flags, &timestamp, sample.put()));
                if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)) {
                    diagnostics.update([](auto &d) { d.recordSessionRuntimeError(); });
                    throw failed(QStringLiteral("摄像头已断开"));
                }
                const double receivedAt = qpcSeconds();
                // A stream tick marks a gap where the device delivered no frame.
                if (flags & MF_SOURCE_READERF_STREAMTICK)
                    diagnostics.update([&](auto &d) {
                        d.recordSystemDrop(receivedAt, CameraSystemDropReason::discontinuity);
                    });
                if (!sample) continue;
                QMutexLocker lock(&mutex);
                // Device timestamps start near zero; anchor them to the host clock once.
                UINT64 systemTime = 0;
                double raw;
                if (SUCCEEDED(sample->GetUINT64(deviceReferenceSystemTime,
                                                &systemTime)) &&
                    systemTime)
                    raw = double(systemTime) / 1e7;
                else {
                    if (!hostOffset) hostOffset = receivedAt - double(timestamp) / 1e7;
                    raw = double(timestamp) / 1e7 + *hostOffset;
                }
                if (lastRaw && raw <= *lastRaw) {
                    diagnostics.update([](auto &d) { d.recordNonMonotonicTimestampDrop(); });
                    continue;
                }
                LONGLONG duration = 0;
                sample->GetSampleDuration(&duration);
                const double frameDuration = duration > 0 ? double(duration) / 1e7 : 1.0 / fps;
                if (paused) {
                    lastRaw = raw;
                    lastDuration = frameDuration;
                    continue;
                }
                if (awaitingResume && pauseStartedAt) {
                    accumulatedPause += std::max(raw - *pauseStartedAt - lastDuration, 0.0);
                    awaitingResume = false;
                    diagnostics.update([](auto &d) { d.beginNewIntervalRun(); });
                }
                diagnostics.update([&](auto &d) { d.recordReceived(raw, layout); });
                // Read for the bubble before the writer takes the sample.
                if (previewSink && (!sincePreview.isValid() || sincePreview.elapsed() >= 30)) {
                    sincePreview.start();
                    com_ptr<IMFMediaBuffer> buffer;
                    com_ptr<IMF2DBuffer> planar;
                    BYTE *scanline = nullptr;
                    LONG pitch = 0;
                    if (SUCCEEDED(sample->GetBufferByIndex(0, buffer.put())) && (planar = buffer.try_as<IMF2DBuffer>()) &&
                        SUCCEEDED(planar->Lock2D(&scanline, &pitch))) {
                        const QImage frame = pitch > 0 ? CameraPreviewFrames::fromNv12(scanline, int(pitch), int(chosen.width),
                                                                                        int(chosen.height))
                                                       : QImage();
                        planar->Unlock2D();
                        if (!frame.isNull())
                            previewSink(frame, QSize(int(chosen.width), int(chosen.height)));
                    }
                }
                if (!firstHost) firstHost = raw;
                sample->SetSampleTime(LONGLONG(std::llround((raw - *firstHost - accumulatedPause) * 1e7)));
                sample->SetSampleDuration(LONGLONG(std::llround(frameDuration * 1e7)));
                if (FAILED(sink->WriteSample(streamIndex, sample.get()))) {
                    diagnostics.update([](auto &d) { d.recordSessionRuntimeError(); });
                    throw failed(QStringLiteral("摄像头视频写入失败"));
                }
                diagnostics.update([](auto &d) { d.recordAppendedFrame(); });
                lastRaw = raw;
                lastDuration = frameDuration;
                if (!startedAt) {
                    startedAt = wallSeconds();
                    recording = true;
                    lock.unlock();
                    signal(nullptr);
                }
            }
        } catch (...) {
            const auto error = std::current_exception();
            QString message;
            bool denied = false;
            try {
                std::rethrow_exception(error);
            } catch (const winrt::hresult_error &e) {
                denied = e.code() == E_ACCESSDENIED;
                message = QString::fromStdWString(std::wstring(e.message()));
            } catch (const std::exception &e) {
                message = QString::fromUtf8(e.what());
            } catch (...) {
                message = QStringLiteral("摄像头录制发生未知错误");
            }
            if (!signaled) {
                // Windows privacy settings block camera access for desktop apps.
                signal(std::make_exception_ptr(
                    denied ? CameraRecorderError(CameraRecorderError::Kind::permissionDenied)
                           : failed(message)));
            } else if (!stopping) {
                UnexpectedStop handler;
                {
                    QMutexLocker lock(&mutex);
                    handler = unexpectedStop;
                    recording = false;
                }
                if (handler) handler(failed(message).what());
            }
        }
    }
};

WindowsCameraRecorder::WindowsCameraRecorder() : m_state(std::make_shared<State>()) {}

WindowsCameraRecorder::~WindowsCameraRecorder() {
    m_state->stopping = true;
    if (m_state->worker.joinable()) m_state->worker.join();
}

void WindowsCameraRecorder::setPreviewSink(PreviewSink sink) {
    QMutexLocker lock(&m_state->mutex);
    m_state->previewSink = std::move(sink);
}

void WindowsCameraRecorder::setUnexpectedStop(UnexpectedStop handler) {
    QMutexLocker lock(&m_state->mutex);
    m_state->unexpectedStop = std::move(handler);
}

void WindowsCameraRecorder::start(const QString &outputPath, const QString &deviceId,
                                  std::optional<CameraCaptureResolution> resolution) {
    if (m_state->worker.joinable()) throw failed(QStringLiteral("上一次录制尚未结束"));
    auto unexpected = m_state->unexpectedStop;
    auto preview = m_state->previewSink;
    m_state = std::make_shared<State>();
    m_state->unexpectedStop = std::move(unexpected);
    m_state->previewSink = std::move(preview);
    QFile::remove(outputPath);
    auto first = std::make_shared<std::promise<void>>();
    auto started = first->get_future();
    m_state->worker = std::thread([state = m_state, deviceId, resolution, outputPath, first] {
        state->run(deviceId, resolution, outputPath, first);
    });
    if (started.wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
        m_state->stopping = true;
        m_state->worker.join();
        throw failed(QStringLiteral("5 秒内没有收到首个有效画面"));
    }
    try {
        started.get();
    } catch (...) {
        m_state->stopping = true;
        m_state->worker.join();
        throw;
    }
}

void WindowsCameraRecorder::stop() {
    if (!m_state->worker.joinable()) return;
    // Keep Media Foundation alive (reference-counted) across worker exit and
    // detached Finalize() so MFShutdown() never runs before writer release.
    struct MfScope {
        bool started = SUCCEEDED(MFStartup(MF_VERSION));
        void reset() {
            if (started) {
                MFShutdown();
                started = false;
            }
        }
        ~MfScope() {
            reset();
        }
    };
    auto mfScope = std::make_shared<MfScope>();
    m_state->stopping = true;
    m_state->worker.join(); // ReadSample returns within one frame interval
    m_state->diagnostics.finishRecording();
    com_ptr<IMFSinkWriter> writer;
    {
        QMutexLocker lock(&m_state->mutex);
        writer = std::exchange(m_state->writer, nullptr);
        m_state->recording = false;
    }
    if (!writer) return;
    auto done = std::make_shared<std::promise<HRESULT>>();
    auto finished = done->get_future();
    std::thread([writer = std::move(writer), mfScope = std::move(mfScope), done]() mutable {
        struct ComScope {
            bool initialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
            void reset() {
                if (initialized) {
                    CoUninitialize();
                    initialized = false;
                }
            }
            ~ComScope() {
                reset();
            }
        } comScope;
        HRESULT hr = E_FAIL;
        try {
            hr = writer->Finalize();
        } catch (...) {
            hr = E_FAIL;
        }
        writer = nullptr;
        mfScope.reset();
        comScope.reset();
        done->set_value(hr);
    }).detach();
    if (finished.wait_for(std::chrono::seconds(10)) != std::future_status::ready)
        throw failed(QStringLiteral("10 秒内没有完成视频文件封装"));
    if (const HRESULT hr = finished.get(); FAILED(hr))
        throw failed(QStringLiteral("摄像头文件没有完成封装（0x%1）").arg(quint32(hr), 8, 16, QLatin1Char('0')));
}

void WindowsCameraRecorder::pause() {
    QMutexLocker lock(&m_state->mutex);
    if (!m_state->recording || m_state->paused) return;
    m_state->paused = true;
    m_state->pauseStartedAt = m_state->lastRaw;
}

void WindowsCameraRecorder::resume() {
    QMutexLocker lock(&m_state->mutex);
    if (!m_state->recording || !m_state->paused) return;
    m_state->paused = false;
    m_state->awaitingResume = m_state->pauseStartedAt.has_value();
}

std::optional<CameraCaptureDiagnostics> WindowsCameraRecorder::captureDiagnostics() const {
    return m_state->diagnostics.snapshot();
}

bool WindowsCameraRecorder::isRecording() const {
    QMutexLocker lock(&m_state->mutex);
    return m_state->recording;
}

std::optional<double> WindowsCameraRecorder::recordedSourceTime(double hostTime) const {
    QMutexLocker lock(&m_state->mutex);
    const auto &s = *m_state;
    if (!s.recording || !s.firstHost) return std::nullopt;
    double paused = s.accumulatedPause;
    if (s.paused && s.pauseStartedAt && hostTime > *s.pauseStartedAt)
        paused += hostTime - *s.pauseStartedAt;
    return std::max(hostTime - *s.firstHost - paused, 0.0);
}

std::optional<double> WindowsCameraRecorder::firstFrameHostTime() const {
    QMutexLocker lock(&m_state->mutex);
    return m_state->firstHost;
}

std::optional<double> WindowsCameraRecorder::recordingStartedAt() const {
    QMutexLocker lock(&m_state->mutex);
    return m_state->startedAt;
}

std::optional<CameraCaptureResolution> WindowsCameraRecorder::configuredVideoDimensions() const {
    QMutexLocker lock(&m_state->mutex);
    return m_state->dimensions;
}

QVector<CameraCaptureResolution> WindowsCameraRecorder::supportedResolutions(const QString &deviceId) {
    QVector<CameraCaptureResolution> result;
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (const winrt::hresult_error &) {
    }
    if (FAILED(MFStartup(MF_VERSION))) return result;
    try {
        const auto source = cameraSource(deviceId);
        com_ptr<IMFSourceReader> reader;
        check_hresult(MFCreateSourceReaderFromMediaSource(source.get(), nullptr, reader.put()));
        for (const auto &format : nativeFormats(reader.get())) {
            const CameraCaptureResolution resolution{int(format.width), int(format.height)};
            if (!result.contains(resolution)) result << resolution;
        }
        source->Shutdown();
    } catch (const winrt::hresult_error &) {
        // Unavailable or blocked by privacy settings: no formats to offer.
    }
    MFShutdown();
    std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
        return a.width * a.height > b.width * b.height;
    });
    return result;
}
} // namespace dogsc
