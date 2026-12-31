#include "SystemAudioCapture.h"
#include "CaptureMediaSink.h"
#include <QMutex>
#include <atomic>
#include <future>
#include <thread>
#include <windows.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <mmdeviceapi.h>
#include <winrt/base.h>
namespace dogsc {
namespace {
using winrt::check_hresult;
using winrt::com_ptr;

struct ActivationHandler
    : winrt::implements<ActivationHandler, IActivateAudioInterfaceCompletionHandler> {
    std::promise<com_ptr<IAudioClient>> result;
    HRESULT __stdcall ActivateCompleted(IActivateAudioInterfaceAsyncOperation *operation) noexcept final {
        try {
            if (!operation) {
                result.set_exception(std::make_exception_ptr(
                    std::runtime_error("无法打开所选应用的声音")));
                return S_OK;
            }
            HRESULT activated = E_FAIL;
            com_ptr<IUnknown> unknown;
            const HRESULT hr = operation->GetActivateResult(&activated, unknown.put());
            if (FAILED(hr) || FAILED(activated) || !unknown) {
                result.set_exception(std::make_exception_ptr(
                    std::runtime_error("无法打开所选应用的声音")));
                return S_OK;
            }
            auto client = unknown.try_as<IAudioClient>();
            if (!client) {
                result.set_exception(std::make_exception_ptr(
                    std::runtime_error("所选应用的音频接口不受支持（E_NOINTERFACE）")));
                return S_OK;
            }
            result.set_value(std::move(client));
        } catch (...) {
            try {
                result.set_exception(std::current_exception());
            } catch (...) {
            }
        }
        return S_OK;
    }
};

com_ptr<IAudioClient> processLoopbackClient(quint32 processId, bool excludeProcess) {
    AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = processId;
    params.ProcessLoopbackParams.ProcessLoopbackMode =
        excludeProcess ? PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE
                       : PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
    PROPVARIANT variant{};
    variant.vt = VT_BLOB;
    variant.blob.cbSize = sizeof(params);
    variant.blob.pBlobData = reinterpret_cast<BYTE *>(&params);
    auto handler = winrt::make_self<ActivationHandler>();
    auto future = handler->result.get_future();
    com_ptr<IActivateAudioInterfaceAsyncOperation> operation;
    check_hresult(ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK,
                                              __uuidof(IAudioClient), &variant, handler.get(),
                                              operation.put()));
    if (future.wait_for(std::chrono::seconds(5)) != std::future_status::ready)
        throw std::runtime_error("打开所选应用的声音超时");
    return future.get();
}

com_ptr<IAudioClient> endpointLoopbackClient() {
    com_ptr<IMMDeviceEnumerator> enumerator;
    check_hresult(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), enumerator.put_void()));
    com_ptr<IMMDevice> device;
    check_hresult(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.put()));
    com_ptr<IAudioClient> client;
    check_hresult(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.put_void()));
    return client;
}

double qpcSeconds() {
    LARGE_INTEGER counter, frequency;
    QueryPerformanceCounter(&counter);
    QueryPerformanceFrequency(&frequency);
    return double(counter.QuadPart) / double(frequency.QuadPart);
}
} // namespace

struct SystemAudioCapture::State {
    std::thread worker;
    std::atomic<bool> stopping = false;
    mutable QMutex mutex;
    std::optional<QString> error;

    void run(std::optional<quint32> processId, bool excludeProcess, Sink sink,
             std::promise<void> ready) {
        bool signaled = false;
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            const auto client = processId ? processLoopbackClient(*processId, excludeProcess)
                                          : endpointLoopbackClient();
            WAVEFORMATEX wave{};
            wave.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            wave.nChannels = WORD(format.channels);
            wave.nSamplesPerSec = DWORD(format.sampleRate);
            wave.wBitsPerSample = WORD(format.bitsPerSample);
            wave.nBlockAlign = WORD(wave.nChannels * wave.wBitsPerSample / 8);
            wave.nAvgBytesPerSec = wave.nSamplesPerSec * wave.nBlockAlign;
            HANDLE readyEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            struct CloseEvent {
                HANDLE h = nullptr;
                ~CloseEvent() {
                    if (h) CloseHandle(h);
                }
            } closeEvent{readyEvent};
            bool eventDriven = false;
            const DWORD baseFlags = AUDCLNT_STREAMFLAGS_LOOPBACK |
                                    AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                    AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
            HRESULT initHr = E_FAIL;
            if (readyEvent) {
                initHr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                            baseFlags | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                            2000000, 0, &wave, nullptr);
            }
            if (SUCCEEDED(initHr)) {
                eventDriven = SUCCEEDED(client->SetEventHandle(readyEvent));
            } else {
                check_hresult(client->Initialize(AUDCLNT_SHAREMODE_SHARED, baseFlags,
                                                 2000000, 0, &wave, nullptr));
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
            ready.set_value();
            signaled = true;

            const int block = wave.nBlockAlign;
            std::optional<double> nextTime; // host time just after the last delivered frame
            auto deliver = [&](const BYTE *data, qint64 frames, double time) {
                auto pcm = std::make_shared<PcmCaptureBuffer>();
                if (data)
                    pcm->data = QByteArray(reinterpret_cast<const char *>(data), frames * block);
                else
                    pcm->data = QByteArray(frames * block, '\0');
                sink({time, format, true, pcm});
                nextTime = time + double(frames) / format.sampleRate;
            };
            // Loopback is silent (no packets) while nothing plays; keep time moving.
            auto fillSilenceUntil = [&](double until) {
                if (!nextTime) return;
                while (until - *nextTime >= 0.01) {
                    const qint64 frames = std::min<qint64>(
                        qint64((until - *nextTime) * format.sampleRate), format.sampleRate / 10);
                    deliver(nullptr, frames, *nextTime);
                }
            };
            while (!stopping) {
                UINT32 packet = 0;
                check_hresult(capture->GetNextPacketSize(&packet));
                if (packet == 0) {
                    if (!nextTime) nextTime = qpcSeconds();
                    // Only fill what is clearly late, so real packets are not overtaken.
                    fillSilenceUntil(qpcSeconds() - 0.1);
                    if (eventDriven)
                        WaitForSingleObject(readyEvent, 10);
                    else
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
                double time = (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) || qpc == 0
                                  ? nextTime.value_or(qpcSeconds())
                                  : double(qpc) / 1e7;
                if (nextTime) {
                    fillSilenceUntil(time);
                    // Small jitter: stay contiguous instead of overlapping.
                    if (std::abs(time - *nextTime) < 0.01) time = *nextTime;
                }
                deliver(flags & AUDCLNT_BUFFERFLAGS_SILENT ? nullptr : data, frames, time);
            }
        } catch (const std::exception &e) {
            QMutexLocker lock(&mutex);
            error = QString::fromUtf8(e.what());
        } catch (const winrt::hresult_error &e) {
            QMutexLocker lock(&mutex);
            error = QString::fromStdWString(std::wstring(e.message()));
        }
        if (!signaled) ready.set_exception(std::make_exception_ptr(std::runtime_error(
                           error.value_or(QStringLiteral("无法录制系统声音")).toStdString())));
    }
};

SystemAudioCapture::SystemAudioCapture() : m_state(std::make_shared<State>()) {}

SystemAudioCapture::~SystemAudioCapture() {
    stop();
}

void SystemAudioCapture::start(std::optional<quint32> processId, Sink sink, bool excludeProcess) {
    stop();
    m_state = std::make_shared<State>();
    std::promise<void> ready;
    auto started = ready.get_future();
    m_state->worker = std::thread([state = m_state, processId, excludeProcess,
                                   sink = std::move(sink), ready = std::move(ready)]() mutable {
        state->run(processId, excludeProcess, std::move(sink), std::move(ready));
    });
    try {
        started.get();
    } catch (...) {
        stop();
        throw;
    }
}

void SystemAudioCapture::stop() {
    if (!m_state || !m_state->worker.joinable()) return;
    m_state->stopping = true;
    m_state->worker.join();
}

std::optional<QString> SystemAudioCapture::error() const {
    QMutexLocker lock(&m_state->mutex);
    return m_state->error;
}
} // namespace dogsc
