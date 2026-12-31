#include "WindowsMicrophoneRecorder.h"
#include "ExportMediaWriter.h"
#include <QFile>
#include <atomic>
#include <cmath>
#include <future>
#include <thread>
#include <vector>
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <winrt/base.h>
namespace dogsc {
namespace {
using winrt::check_hresult;
using winrt::com_ptr;
constexpr int sampleRate = ExportAudioFormat::sampleRate, channels = ExportAudioFormat::channels;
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
MicrophoneRecorderError failed(const QString &reason) {
    return MicrophoneRecorderError(MicrophoneRecorderError::Kind::recordingFailed, reason);
}
} // namespace

MicrophoneRecorderError::MicrophoneRecorderError(Kind kind, QString reason)
    : std::runtime_error((kind == Kind::permissionDenied
                              ? QStringLiteral("没有麦克风权限。")
                              : QStringLiteral("麦克风录制失败：%1").arg(reason))
                             .toStdString()),
      kind(kind), reason(std::move(reason)) {}

double WindowsMicrophoneRecorder::normalizedLevel(double decibels) {
    constexpr double floorLevel = -52.0;
    if (!(decibels > floorLevel)) return 0;
    return std::clamp(std::pow((decibels - floorLevel) / -floorLevel, 0.62), 0.0, 1.0);
}

std::optional<double> WindowsMicrophoneRecorder::inputLevel(const float *samples, qsizetype count) {
    if (!samples || count <= 0) return std::nullopt;
    double sum = 0;
    for (qsizetype i = 0; i < count; ++i) sum += double(samples[i]) * samples[i];
    const double rms = std::sqrt(std::max(sum / double(count), 0.0));
    return normalizedLevel(20 * std::log10(std::max(rms, 0.000001)));
}

struct WindowsMicrophoneRecorder::State {
    enum class Activity { idle, starting, recording };
    mutable QMutex mutex;
    std::thread worker;
    std::atomic<bool> stopping = false;
    std::atomic<double> level = 0;
    QString deviceId;
    bool monitoring = false;
    UnexpectedStop unexpectedStop;

    // Recording state, guarded by mutex.
    Activity activity = Activity::idle;
    std::shared_ptr<ExportMediaWriter> writer;
    std::shared_ptr<std::promise<void>> firstSample;
    std::optional<double> firstRaw, lastRaw, expectedResumeRaw, firstRecordedHostTime, startedAt;
    double lastRawDuration = 0, accumulatedRawPause = 0;
    bool paused = false, awaitingResume = false;
    std::optional<double> pauseStartedAt;
    double accumulatedPause = 0;
    qint64 received = 0, appended = 0, nonMonotonic = 0, other = 0;
    std::optional<double> firstDiagnostic, lastDiagnostic;
    double maximumInterval = 0;
    bool skipsNextInterval = false;
    std::optional<AudioCaptureDiagnostics> lastCompleted;

    bool ownsRecording() const {
        return activity != Activity::idle;
    }
    std::optional<AudioCaptureDiagnostics> diagnosticsLocked() const {
        if (!ownsRecording() || received == 0) return std::nullopt;
        const double elapsed =
            firstDiagnostic && lastDiagnostic
                ? std::max(*lastDiagnostic - *firstDiagnostic - accumulatedRawPause, 0.0)
                : 0;
        return AudioCaptureDiagnostics{received, appended, 0, 0, 0, nonMonotonic, 0, other,
                                       elapsed, maximumInterval};
    }
    void resetRecordingLocked() {
        activity = Activity::idle;
        writer.reset();
        firstSample.reset();
        firstRaw = lastRaw = expectedResumeRaw = firstRecordedHostTime = startedAt = std::nullopt;
        lastRawDuration = accumulatedRawPause = accumulatedPause = 0;
        paused = awaitingResume = false;
        pauseStartedAt.reset();
        received = appended = nonMonotonic = other = 0;
        firstDiagnostic = lastDiagnostic = std::nullopt;
        maximumInterval = 0;
        skipsNextInterval = false;
    }
    // Called on the capture thread; returns a message when the run must fail.
    std::optional<QString> appendLocked(const float *data, qint64 frames, double raw) {
        if (!ownsRecording() || paused) return std::nullopt;
        ++received;
        if (!std::isfinite(raw)) {
            ++other;
            return std::nullopt;
        }
        if (lastRaw && raw < *lastRaw) {
            ++nonMonotonic;
            return std::nullopt;
        }
        if (lastDiagnostic && !skipsNextInterval)
            maximumInterval = std::max(maximumInterval, raw - *lastDiagnostic);
        if (!firstDiagnostic) firstDiagnostic = raw;
        lastDiagnostic = raw;
        skipsNextInterval = false;
        if (awaitingResume && expectedResumeRaw) {
            const double interruption = raw - *expectedResumeRaw;
            if (interruption > 0) accumulatedRawPause += interruption;
            expectedResumeRaw.reset();
            awaitingResume = false;
        }
        if (!firstRaw) firstRaw = raw;
        const double time = raw - *firstRaw - accumulatedRawPause;
        try {
            writer->appendAudio(data, int(frames), qint64(std::llround(time * 1e7)));
        } catch (const std::exception &error) {
            ++other;
            return QString::fromUtf8(error.what());
        }
        ++appended;
        lastRaw = raw;
        lastRawDuration = double(frames) / sampleRate;
        if (!firstRecordedHostTime) {
            firstRecordedHostTime = raw;
            startedAt = wallSeconds();
            activity = Activity::recording;
            if (auto pending = std::exchange(firstSample, nullptr)) pending->set_value();
        }
        return std::nullopt;
    }
    void failRecording(const QString &message) {
        UnexpectedStop handler;
        std::shared_ptr<ExportMediaWriter> writerToFinish;
        bool hadAudio = false;
        {
            QMutexLocker lock(&mutex);
            if (!ownsRecording()) return;
            lastCompleted = diagnosticsLocked();
            const bool wasStarting = activity == Activity::starting;
            hadAudio = appended > 0;
            writerToFinish = writer;
            if (auto pending = std::exchange(firstSample, nullptr))
                pending->set_exception(std::make_exception_ptr(failed(message)));
            resetRecordingLocked();
            if (!wasStarting) handler = unexpectedStop;
        }
        // Preserve all audio already captured before the unrecoverable disconnect.
        if (writerToFinish && hadAudio) {
            try {
                writerToFinish->finish();
            } catch (...) {
            }
        }
        if (handler) handler(failed(message).what());
    }

    void run(QString endpoint, std::promise<void> ready) {
        bool signaled = false;
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (const winrt::hresult_error &) {
        }
        int recoveryAttempts = 0;
        while (!stopping) {
            try {
                com_ptr<IMMDeviceEnumerator> enumerator;
                check_hresult(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                               __uuidof(IMMDeviceEnumerator), enumerator.put_void()));
                com_ptr<IMMDevice> device;
                if (endpoint.isEmpty())
                    check_hresult(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, device.put()));
                else
                    check_hresult(enumerator->GetDevice(reinterpret_cast<LPCWSTR>(endpoint.utf16()),
                                                        device.put()));
                com_ptr<IAudioClient> client;
                check_hresult(
                    device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.put_void()));
                WAVEFORMATEX wave{};
                wave.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
                wave.nChannels = channels;
                wave.nSamplesPerSec = sampleRate;
                wave.wBitsPerSample = 32;
                wave.nBlockAlign = WORD(channels * 4);
                wave.nAvgBytesPerSec = sampleRate * wave.nBlockAlign;
                int srcRate = sampleRate;
                int srcChannels = channels;
                int srcBits = 32;
                bool srcIsFloat = true;
                HRESULT initHr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                                    AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                                        AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                                    2000000, 0, &wave, nullptr);
                if (FAILED(initHr)) {
                    // v0.2.1: Bluetooth HFP/voice headsets (e.g. AirPods 8/16 kHz mono)
                    // can reject stereo 48 kHz AUTOCONVERTPCM. Fall back to the device's
                    // native mix format and resample/upmix to 48 kHz stereo in software.
                    WAVEFORMATEX *mixFmt = nullptr;
                    check_hresult(client->GetMixFormat(&mixFmt));
                    struct FreeMix {
                        WAVEFORMATEX *f;
                        ~FreeMix() {
                            CoTaskMemFree(f);
                        }
                    } freeMix{mixFmt};
                    srcRate = int(std::max<DWORD>(mixFmt->nSamplesPerSec, 1));
                    srcChannels = int(std::max<WORD>(mixFmt->nChannels, 1));
                    srcBits = int(mixFmt->wBitsPerSample);
                    srcIsFloat = (mixFmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
                                 (mixFmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
                                  reinterpret_cast<WAVEFORMATEXTENSIBLE *>(mixFmt)->SubFormat ==
                                      KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
                    check_hresult(client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 2000000, 0, mixFmt,
                                                     nullptr));
                }
                com_ptr<IAudioCaptureClient> capture;
                check_hresult(client->GetService(__uuidof(IAudioCaptureClient), capture.put_void()));
                check_hresult(client->Start());
                struct StopClient {
                    IAudioClient *client;
                    ~StopClient() {
                        client->Stop();
                    }
                } stopClient{client.get()};
                if (!signaled) {
                    ready.set_value();
                    signaled = true;
                }
                recoveryAttempts = 0;
                std::vector<float> converted, resampled;
                const bool needsConvert =
                    srcRate != sampleRate || srcChannels != channels || !srcIsFloat || srcBits != 32;
                while (!stopping) {
                    UINT32 packet = 0;
                    check_hresult(capture->GetNextPacketSize(&packet));
                    if (packet == 0) {
                        Sleep(5);
                        continue;
                    }
                    BYTE *data = nullptr;
                    UINT32 frames = 0;
                    DWORD flags = 0;
                    UINT64 position = 0, qpc = 0;
                    check_hresult(capture->GetBuffer(&data, &frames, &flags, &position, &qpc));
                    struct Release {
                        IAudioCaptureClient *capture;
                        UINT32 frames;
                        ~Release() {
                            capture->ReleaseBuffer(frames);
                        }
                    } release{capture.get(), frames};
                    const float *samples = nullptr;
                    UINT32 outFrames = frames;
                    if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                        outFrames = srcRate == sampleRate
                                        ? frames
                                        : UINT32(std::max<qint64>(
                                              1, std::llround(double(frames) * sampleRate / srcRate)));
                        resampled.assign(size_t(outFrames) * channels, 0.0f);
                        samples = resampled.data();
                    } else if (!needsConvert) {
                        samples = reinterpret_cast<const float *>(data);
                    } else {
                        // Decode native mix format to interleaved stereo float32.
                        converted.resize(size_t(frames) * channels);
                        for (UINT32 f = 0; f < frames; ++f) {
                            const auto readCh = [&](int ch) -> float {
                                const int idx = int(f) * srcChannels + std::min(ch, srcChannels - 1);
                                if (srcIsFloat && srcBits == 32)
                                    return reinterpret_cast<const float *>(data)[idx];
                                if (!srcIsFloat && srcBits == 16)
                                    return float(reinterpret_cast<const qint16 *>(data)[idx]) / 32768.0f;
                                if (!srcIsFloat && srcBits == 32)
                                    return float(double(reinterpret_cast<const qint32 *>(data)[idx]) /
                                                 2147483648.0);
                                return 0.0f;
                            };
                            const float l = readCh(0);
                            const float r = srcChannels >= 2 ? readCh(1) : l;
                            converted[size_t(f) * 2] = std::isfinite(l) ? l : 0.0f;
                            converted[size_t(f) * 2 + 1] = std::isfinite(r) ? r : 0.0f;
                        }
                        if (srcRate == sampleRate) {
                            samples = converted.data();
                        } else {
                            outFrames = UINT32(std::max<qint64>(
                                1, std::llround(double(frames) * sampleRate / srcRate)));
                            resampled.resize(size_t(outFrames) * channels);
                            const double ratio = double(frames) / double(outFrames);
                            for (UINT32 o = 0; o < outFrames; ++o) {
                                const double pos = o * ratio;
                                const UINT32 i0 = std::min(UINT32(pos), frames > 0 ? frames - 1 : 0u);
                                const UINT32 i1 = std::min(i0 + 1, frames > 0 ? frames - 1 : 0u);
                                const float frac = float(pos - double(i0));
                                resampled[size_t(o) * 2] =
                                    converted[size_t(i0) * 2] * (1.0f - frac) +
                                    converted[size_t(i1) * 2] * frac;
                                resampled[size_t(o) * 2 + 1] =
                                    converted[size_t(i0) * 2 + 1] * (1.0f - frac) +
                                    converted[size_t(i1) * 2 + 1] * frac;
                            }
                            samples = resampled.data();
                        }
                    }
                    level = inputLevel(samples, qsizetype(outFrames) * channels).value_or(0);
                    const double raw = (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) || qpc == 0
                                           ? qpcSeconds()
                                           : double(qpc) / 1e7;
                    std::optional<QString> failure;
                    {
                        QMutexLocker lock(&mutex);
                        failure = appendLocked(samples, outFrames, raw);
                    }
                    if (failure) failRecording(*failure);
                }
            } catch (const winrt::hresult_error &error) {
                // Attempt quick recovery when WASAPI invalidates the stream due to
                // a sample-rate/format switch (e.g. Bluetooth HFP/A2DP mode change).
                if (signaled && !stopping && error.code() == AUDCLNT_E_DEVICE_INVALIDATED &&
                    recoveryAttempts < 3) {
                    ++recoveryAttempts;
                    {
                        QMutexLocker lock(&mutex);
                        skipsNextInterval = true;
                    }
                    level = 0;
                    Sleep(DWORD(150 * recoveryAttempts));
                    continue;
                }
                const QString message =
                    error.code() == AUDCLNT_E_DEVICE_INVALIDATED
                        ? QStringLiteral("麦克风已断开，已保留断连前录音")
                        : QString::fromStdWString(std::wstring(error.message()));
                if (!signaled)
                    ready.set_exception(std::make_exception_ptr(failed(message)));
                else
                    failRecording(message);
                signaled = true;
                break;
            }
        }
        level = 0;
        if (!signaled)
            ready.set_exception(std::make_exception_ptr(failed(QStringLiteral("无法配置所选麦克风"))));
    }
    void ensureRunning(const QString &endpoint) {
        if (worker.joinable() && endpoint == deviceId && !stopping) return;
        stopThread();
        stopping = false;
        deviceId = endpoint;
        std::promise<void> ready;
        auto started = ready.get_future();
        worker = std::thread([this, endpoint, ready = std::move(ready)]() mutable {
            run(endpoint, std::move(ready));
        });
        started.get();
    }
    void stopThread() {
        if (!worker.joinable()) return;
        stopping = true;
        worker.join();
    }
};

WindowsMicrophoneRecorder::WindowsMicrophoneRecorder() : m_state(std::make_shared<State>()) {}

WindowsMicrophoneRecorder::~WindowsMicrophoneRecorder() {
    m_state->stopThread();
}

void WindowsMicrophoneRecorder::setUnexpectedStop(UnexpectedStop handler) {
    QMutexLocker lock(&m_state->mutex);
    m_state->unexpectedStop = std::move(handler);
}

void WindowsMicrophoneRecorder::startMonitoring(const QString &deviceId) {
    {
        QMutexLocker lock(&m_state->mutex);
        if (m_state->ownsRecording() && deviceId != m_state->deviceId)
            throw failed(QStringLiteral("录制期间不能更换麦克风"));
        m_state->monitoring = true;
    }
    m_state->ensureRunning(deviceId);
}

void WindowsMicrophoneRecorder::stopMonitoring() {
    {
        QMutexLocker lock(&m_state->mutex);
        m_state->monitoring = false;
        if (m_state->ownsRecording()) return;
    }
    m_state->stopThread();
}

double WindowsMicrophoneRecorder::normalizedInputLevel() const {
    return m_state->level;
}

void WindowsMicrophoneRecorder::start(const QString &outputPath, const QString &deviceId) {
    std::future<void> first;
    {
        QMutexLocker lock(&m_state->mutex);
        if (m_state->ownsRecording()) throw failed(QStringLiteral("上一次麦克风录制尚未结束"));
    }
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (const winrt::hresult_error &) {
    }
    QFile::remove(outputPath);
    std::shared_ptr<ExportMediaWriter> writer;
    try {
        writer = std::make_shared<ExportMediaWriter>(outputPath, std::nullopt, ExportAudioFormat{});
    } catch (const std::exception &) {
        throw failed(QStringLiteral("无法创建麦克风 AAC 音轨"));
    }
    {
        QMutexLocker lock(&m_state->mutex);
        m_state->resetRecordingLocked();
        m_state->lastCompleted.reset();
        m_state->writer = writer;
        m_state->firstSample = std::make_shared<std::promise<void>>();
        first = m_state->firstSample->get_future();
        m_state->activity = State::Activity::starting;
    }
    auto cleanupFailedStart = [&] {
        {
            QMutexLocker lock(&m_state->mutex);
            m_state->resetRecordingLocked();
        }
        writer.reset();
        if (!m_state->monitoring) m_state->stopThread();
        for (int attempt = 0; attempt < 5; ++attempt) {
            if (!QFile::exists(outputPath) || QFile::remove(outputPath))
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(30 * (attempt + 1)));
        }
    };
    try {
        m_state->ensureRunning(deviceId);
    } catch (...) {
        cleanupFailedStart();
        throw;
    }
    if (first.wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
        cleanupFailedStart();
        throw failed(QStringLiteral("5 秒内没有收到并写入首个有效音频样本"));
    }
    try {
        first.get();
    } catch (...) {
        cleanupFailedStart();
        throw;
    }
}

void WindowsMicrophoneRecorder::stop() {
    std::shared_ptr<ExportMediaWriter> writer;
    {
        QMutexLocker lock(&m_state->mutex);
        if (!m_state->ownsRecording()) return;
        m_state->lastCompleted = m_state->diagnosticsLocked();
        writer = std::move(m_state->writer);
        m_state->resetRecordingLocked();
    }
    if (!m_state->monitoring) m_state->stopThread();
    auto done = std::make_shared<std::promise<std::optional<QString>>>();
    auto finished = done->get_future();
    std::thread([w = std::move(writer), done]() mutable {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            if (w)
                w->finish();
            w.reset();
            done->set_value(std::nullopt);
        } catch (const std::exception &error) {
            w.reset();
            done->set_value(QString::fromUtf8(error.what()));
        } catch (const winrt::hresult_error &) {
            w.reset();
            done->set_value(QStringLiteral("麦克风文件没有完成封装"));
        } catch (...) {
            w.reset();
            done->set_value(QStringLiteral("麦克风文件封装发生未知错误"));
        }
    }).detach();
    if (finished.wait_for(std::chrono::seconds(10)) != std::future_status::ready)
        throw failed(QStringLiteral("10 秒内没有完成音频文件封装"));
    if (const auto error = finished.get()) throw failed(*error);
}

void WindowsMicrophoneRecorder::pause() {
    QMutexLocker lock(&m_state->mutex);
    auto &s = *m_state;
    if (s.activity != State::Activity::recording || s.paused) return;
    s.paused = true;
    s.skipsNextInterval = true; // a deliberate pause is not a delivery stall
    if (s.lastRaw) s.expectedResumeRaw = *s.lastRaw + s.lastRawDuration;
    s.pauseStartedAt = qpcSeconds();
}

void WindowsMicrophoneRecorder::resume() {
    QMutexLocker lock(&m_state->mutex);
    auto &s = *m_state;
    if (s.activity != State::Activity::recording || !s.paused) return;
    if (s.pauseStartedAt) s.accumulatedPause += std::max(qpcSeconds() - *s.pauseStartedAt, 0.0);
    s.pauseStartedAt.reset();
    s.paused = false;
    s.awaitingResume = s.expectedResumeRaw.has_value();
}

std::optional<double> WindowsMicrophoneRecorder::recordedSourceTime(double hostTime) const {
    QMutexLocker lock(&m_state->mutex);
    const auto &s = *m_state;
    if (!s.ownsRecording() || !s.firstRecordedHostTime) return std::nullopt;
    double paused = s.accumulatedPause;
    if (s.pauseStartedAt && hostTime > *s.pauseStartedAt) paused += hostTime - *s.pauseStartedAt;
    return std::max(hostTime - *s.firstRecordedHostTime - paused, 0.0);
}

std::optional<double> WindowsMicrophoneRecorder::recordingStartedAt() const {
    QMutexLocker lock(&m_state->mutex);
    return m_state->startedAt;
}

std::optional<AudioCaptureDiagnostics> WindowsMicrophoneRecorder::captureDiagnostics() const {
    QMutexLocker lock(&m_state->mutex);
    if (auto current = m_state->diagnosticsLocked()) return current;
    return m_state->lastCompleted;
}
} // namespace dogsc
