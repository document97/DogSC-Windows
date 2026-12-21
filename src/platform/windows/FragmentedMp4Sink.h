#pragma once
#include <QByteArray>
#include <QFile>
#include <QSize>
#include <QVector>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <unknwn.h>
#include <winrt/base.h>
#include <mfidl.h>
namespace dogsc {
// Minimal fragmented ISO BMFF writer for one HEVC or H.264 video track and an
// optional AAC track. The header is written once the first keyframe supplies the
// parameter sets; afterwards every flushed fragment leaves a playable file, so
// a crash keeps everything up to the last fragment.
class FragmentedMp4Writer {
  public:
    enum class VideoCodec { hevc, h264 };
    struct VideoTrack {
        QSize size;
        VideoCodec codec = VideoCodec::hevc;
    };
    struct AudioTrack {
        int sampleRate = 48000, channels = 2;
    };
    FragmentedMp4Writer(const QString &path, VideoTrack, std::optional<AudioTrack>,
                        double fragmentSeconds = 1);
    ~FragmentedMp4Writer();
    // Times are 100 ns units on one shared clock. Video data is Annex-B or
    // 4-byte length-prefixed HEVC/H.264; audio data is raw AAC.
    void addVideo(const QByteArray &data, qint64 time, qint64 duration, bool keyframe);
    // Supplies out-of-band sequence headers (e.g. MF_MT_MPEG_SEQUENCE_HEADER
    // from NVIDIA NVENC or Intel Quick Sync MFTs) as Annex-B or length-prefixed NALs.
    void supplyCodecPrivateData(const QByteArray &data);
    void addAudio(const QByteArray &data, qint64 time, qint64 duration);
    void finish(); // flushes the pending fragment; the file stays valid
    bool failed() const {
        return m_failed || m_ioFailed.load(std::memory_order_relaxed);
    }
    // Annex-B or length-prefixed bitstream to NAL units without prefixes.
    static QVector<QByteArray> nalUnits(const QByteArray &);
    // HEVCDecoderConfigurationRecord for VPS/SPS/PPS (empty when incomplete).
    static QByteArray hevcConfiguration(const QVector<QByteArray> &parameterSets);
    // AVCDecoderConfigurationRecord for SPS/PPS (empty when incomplete).
    static QByteArray avcConfiguration(const QVector<QByteArray> &parameterSets);

  private:
    struct Sample {
        QByteArray data;
        qint64 time = 0, duration = 0;
        bool sync = true;
    };
    struct WriteBatch {
        QVector<QByteArray> chunks;
        bool flushAfter = true;
    };
    void writeHeader();
    // Audio at or after `until` stays pending, so fragments end together.
    void flushFragment(std::optional<qint64> until = {});
    void write(const QByteArray &);
    void enqueueWrite(QVector<QByteArray> chunks, bool flushAfter = true);
    void ioWorkerLoop();
    void drainIoThread();
    QFile m_file;
    VideoTrack m_video;
    std::optional<AudioTrack> m_audio;
    qint64 m_fragmentTicks;
    QByteArray m_codecConfiguration;
    QVector<QByteArray> m_cachedParameterSets;
    bool m_headerWritten = false, m_failed = false;
    std::atomic<bool> m_ioFailed{false};
    quint32 m_sequence = 0;
    qint64 m_endTime = 0, m_mvhdDurationAt = 0, m_mehdDurationAt = 0;
    QVector<Sample> m_pendingVideo, m_pendingAudio;
    std::mutex m_ioMutex;
    std::condition_variable m_ioCv;
    std::deque<WriteBatch> m_ioQueue;
    bool m_ioStopping = false;
    std::thread m_ioThread;
};
// IMFMediaSink over FragmentedMp4Writer for MFCreateSinkWriterFromMediaSink.
// Stream 0 is video (HEVC or H.264); stream 1, when audioType is given, is AAC.
winrt::com_ptr<IMFMediaSink> makeFragmentedMp4MediaSink(const QString &path,
                                                        IMFMediaType *videoType,
                                                        IMFMediaType *audioType);
} // namespace dogsc
