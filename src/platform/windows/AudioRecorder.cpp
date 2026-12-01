#include "AudioRecorder.h"
#include "VideoWriter.h"
#include <QDataStream>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <algorithm>
#include <atomic>
#include <audioclient.h>
#include <future>
#include <mmdeviceapi.h>
#include <thread>
#include <windows.h>
#include <winrt/base.h>
namespace dogsc {
using winrt::check_hresult;
using winrt::com_ptr;
struct AudioRecorder::State {
    mutable QMutex mutex;
    std::thread worker;
    std::atomic<bool> stopping = false;
    QString error;
    AudioStatistics stats;
    void fail(const QString &s) {
        QMutexLocker lock(&mutex);
        error = s;
    }
    void run(QString path, bool loopback, std::promise<bool> ready) {
        bool signaled = false;
        auto signal = [&](bool value) {
            if (!signaled) {
                ready.set_value(value);
                signaled = true;
            }
        };
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            com_ptr<IMMDeviceEnumerator> enumerator;
            check_hresult(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                           __uuidof(IMMDeviceEnumerator), enumerator.put_void()));
            com_ptr<IMMDevice> device;
            check_hresult(enumerator->GetDefaultAudioEndpoint(loopback ? eRender : eCapture,
                                                              eConsole, device.put()));
            com_ptr<IAudioClient> client;
            check_hresult(
                device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.put_void()));
            WAVEFORMATEX *allocated = nullptr;
            check_hresult(client->GetMixFormat(&allocated));
            const QByteArray format(reinterpret_cast<const char *>(allocated),
                                    sizeof(WAVEFORMATEX) + allocated->cbSize);
            CoTaskMemFree(allocated);
            const auto *mix = reinterpret_cast<const WAVEFORMATEX *>(format.constData());
            check_hresult(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                             loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0, 1000000,
                                             0, mix, nullptr));
            com_ptr<IAudioCaptureClient> capture;
            check_hresult(client->GetService(__uuidof(IAudioCaptureClient), capture.put_void()));
            QFile file(path);
            if (!file.open(QIODevice::ReadWrite))
                throw std::runtime_error(file.errorString().toStdString());
            QDataStream stream(&file);
            stream.setByteOrder(QDataStream::LittleEndian);
            auto raw = [&](const char *bytes, qint64 count) {
                if (file.write(bytes, count) != count)
                    throw std::runtime_error("写入音频失败");
            };
            raw("RIFF", 4);
            stream << quint32(0);
            raw("WAVEfmt ", 8);
            stream << quint32(format.size());
            raw(format.constData(), format.size());
            if (format.size() % 2)
                raw("\0", 1);
            raw("data", 4);
            const qint64 lengthOffset = file.pos();
            stream << quint32(0);
            const qint64 dataOffset = file.pos();
            const qint64 origin = hostTime100ns();
            {
                QMutexLocker lock(&mutex);
                stats = {origin, 0, static_cast<int>(mix->nSamplesPerSec),
                         static_cast<int>(mix->nChannels)};
            }
            check_hresult(client->Start());
            struct StopClient {
                IAudioClient *client;
                ~StopClient() {
                    client->Stop();
                }
            } stopClient{client.get()};
            signal(true);
            qint64 written = 0;
            const QByteArray silence(4096 * mix->nBlockAlign, '\0');
            auto pad = [&](qint64 frames) {
                while (frames > 0) {
                    const auto n = std::min(frames, qint64(4096));
                    raw(silence.constData(), n * mix->nBlockAlign);
                    written += n;
                    frames -= n;
                }
            };
            while (!stopping) {
                UINT32 packet = 0;
                check_hresult(capture->GetNextPacketSize(&packet));
                while (packet > 0) {
                    BYTE *data = nullptr;
                    UINT32 frames = 0;
                    DWORD flags = 0;
                    UINT64 position = 0, qpc = 0;
                    check_hresult(capture->GetBuffer(&data, &frames, &flags, &position, &qpc));
                    // Release every packet before asking for the next one.
                    {
                        struct ReleasePacket {
                            IAudioCaptureClient *capture;
                            UINT32 frames;
                            ~ReleasePacket() {
                                capture->ReleaseBuffer(frames);
                            }
                        } release{capture.get(), frames};
                        qint64 target = written;
                        if (!(flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR))
                            target = std::max(
                                qint64(0),
                                static_cast<qint64>((static_cast<long double>(qpc) - origin) *
                                                    mix->nSamplesPerSec / 10000000));
                        if (target > written)
                            pad(target - written);
                        const qint64 skip = std::clamp(written - target, qint64(0), qint64(frames));
                        const qint64 retained = frames - skip;
                        if (flags & AUDCLNT_BUFFERFLAGS_SILENT)
                            pad(retained);
                        else if (retained > 0) {
                            raw(reinterpret_cast<const char *>(data) + skip * mix->nBlockAlign,
                                retained * mix->nBlockAlign);
                            written += retained;
                        }
                    }
                    {
                        QMutexLocker lock(&mutex);
                        stats.frames = written;
                    }
                    if (written * mix->nBlockAlign > 0xf0000000LL)
                        throw std::runtime_error("音频 WAV 接近 4 GiB，需切换分段/RF64 管线");
                    if ((written % mix->nSamplesPerSec) < frames) {
                        const auto current = file.pos();
                        file.seek(4);
                        stream << quint32(current - 8);
                        file.seek(lengthOffset);
                        stream << quint32(current - dataOffset);
                        file.seek(current);
                        file.flush();
                    }
                    check_hresult(capture->GetNextPacketSize(&packet));
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            const qint64 end =
                static_cast<qint64>((static_cast<long double>(hostTime100ns() - origin)) *
                                    mix->nSamplesPerSec / 10000000);
            if (end > written)
                pad(end - written);
            {
                QMutexLocker lock(&mutex);
                stats.frames = written;
            }
            const qint64 length = file.size();
            file.seek(4);
            stream << quint32(length - 8);
            file.seek(lengthOffset);
            stream << quint32(length - dataOffset);
            file.flush();
            file.close();
        } catch (const winrt::hresult_error &ex) {
            fail(QString::fromWCharArray(ex.message().c_str()));
            signal(false);
        } catch (const std::exception &ex) {
            fail(QString::fromUtf8(ex.what()));
            signal(false);
        }
    }
};
AudioRecorder::AudioRecorder() = default;
AudioRecorder::~AudioRecorder() {
    stop();
}
bool AudioRecorder::start(const QString &path, bool loopback) {
    stop();
    m_state = std::make_shared<State>();
    std::promise<bool> ready;
    auto result = ready.get_future();
    auto state = m_state;
    state->worker = std::thread([state, path, loopback, ready = std::move(ready)]() mutable {
        state->run(path, loopback, std::move(ready));
    });
    return result.get();
}
void AudioRecorder::stop() {
    if (m_state) {
        m_state->stopping = true;
        if (m_state->worker.joinable())
            m_state->worker.join();
    }
}
QString AudioRecorder::error() const {
    if (!m_state)
        return {};
    QMutexLocker lock(&m_state->mutex);
    return m_state->error;
}
AudioStatistics AudioRecorder::statistics() const {
    if (!m_state)
        return {};
    QMutexLocker lock(&m_state->mutex);
    return m_state->stats;
}
} // namespace dogsc
