#include "FragmentedMp4Sink.h"
#include <QMutex>
#include <QScopeGuard>
#include <algorithm>
#include <limits>
#include <mfapi.h>
#include <mferror.h>
#include <optional>
#include <utility>
namespace dogsc {
namespace {
constexpr qint64 timescale = 10'000'000; // 100 ns, the Media Foundation clock
constexpr quint32 videoTrackId = 1, audioTrackId = 2;

struct Bytes {
    QByteArray data;
    Bytes &u8(quint32 v) {
        data.append(char(v & 0xff));
        return *this;
    }
    Bytes &u16(quint32 v) {
        return u8(v >> 8).u8(v);
    }
    Bytes &u24(quint32 v) {
        return u8(v >> 16).u16(v);
    }
    Bytes &u32(quint32 v) {
        return u16(v >> 16).u16(v);
    }
    Bytes &u64(quint64 v) {
        return u32(quint32(v >> 32)).u32(quint32(v));
    }
    Bytes &zeros(int count) {
        data.append(count, '\0');
        return *this;
    }
    Bytes &raw(const QByteArray &bytes) {
        data.append(bytes);
        return *this;
    }
};
QByteArray box(const char *type, const QByteArray &payload) {
    Bytes b;
    b.u32(quint32(8 + payload.size())).raw(QByteArray(type, 4)).raw(payload);
    return b.data;
}
QByteArray fullBox(const char *type, quint8 version, quint32 flags, const QByteArray &payload) {
    Bytes b;
    b.u8(version).u24(flags).raw(payload);
    return box(type, b.data);
}
Bytes &matrix(Bytes &b) {
    return b.u32(0x00010000).u32(0).u32(0).u32(0).u32(0x00010000).u32(0).u32(0).u32(0).u32(
        0x40000000);
}
QByteArray emptyTables() {
    Bytes empty;
    empty.u32(0);
    Bytes stsz;
    stsz.u32(0).u32(0);
    return fullBox("stts", 0, 0, empty.data) + fullBox("stsc", 0, 0, empty.data) +
           fullBox("stsz", 0, 0, stsz.data) + fullBox("stco", 0, 0, empty.data);
}
QByteArray track(quint32 id, bool video, QSize size, QByteArray sampleEntry) {
    Bytes tkhd;
    tkhd.u32(0).u32(0).u32(id).u32(0).u32(0).zeros(8).u16(0).u16(0).u16(video ? 0 : 0x0100).u16(0);
    matrix(tkhd).u32(quint32(size.width()) << 16).u32(quint32(size.height()) << 16);
    Bytes mdhd;
    mdhd.u32(0).u32(0).u32(quint32(timescale)).u32(0).u16(0x55c4).u16(0); // "und"
    Bytes hdlr;
    hdlr.u32(0).raw(video ? "vide" : "soun").zeros(12).raw(video ? "Video" : "Sound").u8(0);
    Bytes header;
    if (video)
        header.u16(0).zeros(6);
    else
        header.u16(0).u16(0);
    Bytes dref;
    dref.u32(1).raw(fullBox("url ", 0, 1, {}));
    Bytes stsd;
    stsd.u32(1).raw(sampleEntry);
    const QByteArray minf =
        box("minf", fullBox(video ? "vmhd" : "smhd", 0, video ? 1 : 0, header.data) +
                        box("dinf", fullBox("dref", 0, 0, dref.data)) +
                        box("stbl", fullBox("stsd", 0, 0, stsd.data) + emptyTables()));
    return box("trak", fullBox("tkhd", 0, 3, tkhd.data) +
                           box("mdia", fullBox("mdhd", 0, 0, mdhd.data) +
                                           fullBox("hdlr", 0, 0, hdlr.data) + minf));
}
QByteArray descriptor(quint8 tag, const QByteArray &payload) {
    Bytes b;
    b.u8(tag).u8(quint32(payload.size())).raw(payload);
    return b.data;
}
// AAC-LC AudioSpecificConfig.
QByteArray audioSpecificConfig(int sampleRate, int channels) {
    static const int rates[] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                22050, 16000, 12000, 11025, 8000,  7350};
    int index = 3;
    for (int i = 0; i < 13; ++i)
        if (rates[i] == sampleRate) index = i;
    Bytes b;
    b.u16(quint32(2 << 11 | index << 7 | channels << 3));
    return b.data;
}
QByteArray removeEmulationPrevention(const QByteArray &nal) {
    QByteArray result;
    int zeros = 0;
    for (char c : nal) {
        if (zeros >= 2 && c == 3) {
            zeros = 0;
            continue;
        }
        zeros = c == 0 ? zeros + 1 : 0;
        result.append(c);
    }
    return result;
}
int hevcNalType(const QByteArray &nal) {
    return nal.isEmpty() ? -1 : (quint8(nal[0]) >> 1) & 0x3f;
}
int avcNalType(const QByteArray &nal) {
    return nal.isEmpty() ? -1 : quint8(nal[0]) & 0x1f;
}
} // namespace

QVector<QByteArray> FragmentedMp4Writer::nalUnits(const QByteArray &data) {
    QVector<QByteArray> result;
    // Detect Annex-B even if a hardware MFT prepends extra leading zero padding.
    bool annexB = false;
    for (qsizetype i = 0; i + 2 < data.size() && i < 8; ++i) {
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
            annexB = true;
            break;
        }
        if (data[i] != 0)
            break;
    }
    if (!annexB) {
        for (qsizetype at = 0; at + 4 <= data.size();) {
            const quint32 length = quint32(quint8(data[at])) << 24 |
                                   quint32(quint8(data[at + 1])) << 16 |
                                   quint32(quint8(data[at + 2])) << 8 | quint8(data[at + 3]);
            at += 4;
            if (length == 0 || at + qsizetype(length) > data.size()) break;
            result << data.mid(at, length);
            at += length;
        }
        return result;
    }
    qsizetype start = -1;
    for (qsizetype i = 0; i + 2 < data.size();) {
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
            if (start >= 0) {
                qsizetype end = i;
                while (end > start && data[end - 1] == 0) --end; // 4-byte start codes
                result << data.mid(start, end - start);
            }
            i += 3;
            start = i;
        } else {
            ++i;
        }
    }
    if (start >= 0 && start < data.size()) result << data.mid(start);
    return result;
}

QByteArray FragmentedMp4Writer::hevcConfiguration(const QVector<QByteArray> &parameterSets) {
    QVector<QByteArray> vps, sps, pps;
    for (const auto &nal : parameterSets) {
        switch (hevcNalType(nal)) {
        case 32: vps << nal; break;
        case 33: sps << nal; break;
        case 34: pps << nal; break;
        }
    }
    if (vps.isEmpty() || sps.isEmpty() || pps.isEmpty()) return {};
    // SPS RBSP: 2-byte NAL header, 1 byte of ids/sub-layers, then the 12-byte
    // general profile_tier_level copied verbatim into the record.
    const QByteArray rbsp = removeEmulationPrevention(sps.first());
    if (rbsp.size() < 15) return {};
    const int subLayers = ((quint8(rbsp[2]) >> 1) & 7) + 1;
    const bool nested = quint8(rbsp[2]) & 1;
    Bytes b;
    b.u8(1).raw(rbsp.mid(3, 12));
    b.u16(0xf000).u8(0xfc).u8(0xfd).u8(0xf8).u8(0xf8); // 4:2:0, 8-bit (Main)
    b.u16(0).u8(quint32(subLayers << 3 | (nested ? 4 : 0) | 3));
    b.u8(3);
    const std::initializer_list<std::pair<int, QVector<QByteArray> *>> arrays{
        {32, &vps}, {33, &sps}, {34, &pps}};
    for (const auto &[type, nals] : arrays) {
        b.u8(quint32(0x80 | type)).u16(quint32(nals->size()));
        for (const auto &nal : *nals) b.u16(quint32(nal.size())).raw(nal);
    }
    return b.data;
}

QByteArray FragmentedMp4Writer::avcConfiguration(const QVector<QByteArray> &parameterSets) {
    QVector<QByteArray> sps, pps;
    for (const auto &nal : parameterSets) {
        switch (avcNalType(nal)) {
        case 7: sps << nal; break;
        case 8: pps << nal; break;
        }
    }
    if (sps.isEmpty() || pps.isEmpty() || sps.first().size() < 4) return {};
    const QByteArray &s0 = sps.first();
    const quint8 profile = quint8(s0[1]);
    const quint8 compat = quint8(s0[2]);
    const quint8 level = quint8(s0[3]);
    Bytes b;
    b.u8(1).u8(profile).u8(compat).u8(level).u8(0xff);
    const int spsCount = std::min<int>(int(sps.size()), 31);
    b.u8(quint32(0xe0 | spsCount));
    for (int i = 0; i < spsCount; ++i)
        b.u16(quint32(sps[i].size())).raw(sps[i]);
    const int ppsCount = std::min<int>(int(pps.size()), 255);
    b.u8(quint32(ppsCount));
    for (int i = 0; i < ppsCount; ++i)
        b.u16(quint32(pps[i].size())).raw(pps[i]);
    if (profile == 100 || profile == 110 || profile == 122 || profile == 244) {
        // ISO/IEC 14496-15 High profile chroma_format (4:2:0) and 8-bit depth fields.
        b.u8(0xfd).u8(0xf8).u8(0xf8).u8(0x00);
    }
    return b.data;
}

FragmentedMp4Writer::FragmentedMp4Writer(const QString &path, VideoTrack video,
                                         std::optional<AudioTrack> audio, double fragmentSeconds)
    : m_file(path), m_video(video), m_audio(audio),
      m_fragmentTicks(qint64(fragmentSeconds * timescale)) {
    m_failed = !m_file.open(QIODevice::WriteOnly | QIODevice::Truncate);
    if (!m_failed)
        m_ioThread = std::thread([this] { ioWorkerLoop(); });
}

FragmentedMp4Writer::~FragmentedMp4Writer() {
    drainIoThread();
    if (m_file.isOpen())
        m_file.close();
}

void FragmentedMp4Writer::ioWorkerLoop() {
    // Keep background disk I/O below normal priority so fragment flushes never
    // preempt active games or the hardware capture/encode pipeline.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        WriteBatch batch;
        {
            std::unique_lock lock(m_ioMutex);
            m_ioCv.wait(lock, [this] { return m_ioStopping || !m_ioQueue.empty(); });
            if (m_ioQueue.empty()) break;
            batch = std::move(m_ioQueue.front());
            m_ioQueue.pop_front();
        }
        if (m_ioFailed.load(std::memory_order_relaxed)) continue;
        for (const QByteArray &chunk : batch.chunks) {
            if (chunk.isEmpty()) continue;
            if (m_file.write(chunk) != chunk.size()) {
                m_ioFailed.store(true, std::memory_order_relaxed);
                break;
            }
        }
        if (batch.flushAfter && !m_ioFailed.load(std::memory_order_relaxed) && !m_file.flush())
            m_ioFailed.store(true, std::memory_order_relaxed);
    }
}

void FragmentedMp4Writer::drainIoThread() {
    {
        std::lock_guard lock(m_ioMutex);
        m_ioStopping = true;
    }
    m_ioCv.notify_all();
    if (m_ioThread.joinable()) m_ioThread.join();
    if (m_ioFailed.load(std::memory_order_relaxed)) m_failed = true;
    if (m_file.isOpen() && !m_failed && (!m_file.flush() || m_file.error() != QFileDevice::NoError))
        m_failed = true;
}

void FragmentedMp4Writer::enqueueWrite(QVector<QByteArray> chunks, bool flushAfter) {
    if (failed() || chunks.isEmpty()) return;
    if (!m_ioThread.joinable()) {
        for (const QByteArray &chunk : chunks) {
            if (!chunk.isEmpty() && m_file.write(chunk) != chunk.size()) {
                m_failed = true;
                return;
            }
        }
        if (flushAfter && !m_file.flush()) m_failed = true;
        return;
    }
    {
        std::lock_guard lock(m_ioMutex);
        m_ioQueue.push_back(WriteBatch{std::move(chunks), flushAfter});
    }
    m_ioCv.notify_one();
}

void FragmentedMp4Writer::write(const QByteArray &bytes) {
    if (failed() || bytes.isEmpty()) return;
    QVector<QByteArray> chunks;
    chunks.push_back(bytes);
    enqueueWrite(std::move(chunks), true);
}

void FragmentedMp4Writer::supplyCodecPrivateData(const QByteArray &data) {
    if (data.isEmpty())
        return;
    const bool isH264 = m_video.codec == VideoCodec::h264;
    for (const auto &nal : nalUnits(data)) {
        const bool isPs = isH264 ? (avcNalType(nal) == 7 || avcNalType(nal) == 8)
                                 : (hevcNalType(nal) >= 32 && hevcNalType(nal) <= 34);
        if (isPs && !m_cachedParameterSets.contains(nal))
            m_cachedParameterSets << nal;
    }
}

void FragmentedMp4Writer::addVideo(const QByteArray &data, qint64 time, qint64 duration,
                                   bool keyframe) {
    QByteArray sample;
    sample.reserve(data.size() + 32);
    QVector<QByteArray> inBandParameterSets;
    const bool isH264 = m_video.codec == VideoCodec::h264;
    bool hasSlice = false;
    for (const auto &nal : nalUnits(data)) {
        if (isH264) {
            const int type = avcNalType(nal);
            if (type == 7 || type == 8) {
                inBandParameterSets << nal;
                if (!m_cachedParameterSets.contains(nal))
                    m_cachedParameterSets << nal;
            }
            if (type == 5) keyframe = true;
            if (type >= 1 && type <= 5) hasSlice = true;
        } else {
            const int type = hevcNalType(nal);
            if (type >= 32 && type <= 34) {
                inBandParameterSets << nal;
                if (!m_cachedParameterSets.contains(nal))
                    m_cachedParameterSets << nal;
            }
            // Full ITU-T H.265 IRAP range (BLA 16..18, IDR 19..20, CRA 21).
            if (type >= 16 && type <= 21) keyframe = true;
            if (type >= 0 && type <= 31) hasSlice = true;
        }
        // Parameter sets stay in band as well, so every fragment decodes independently.
        const quint32 len = quint32(nal.size());
        const char hdr[4] = {char(len >> 24), char(len >> 16), char(len >> 8), char(len)};
        sample.append(hdr, 4);
        sample.append(nal);
    }
    // Some hardware MFTs (NVIDIA NVENC / Intel QSV) emit a parameter-set-only sample
    // before the first IDR; we cached its VPS/SPS/PPS above and wait for the IDR slice.
    if (!hasSlice) return;
    if (!m_headerWritten) {
        if (!keyframe) return; // nothing decodes before the first keyframe
        const auto &psSource =
            !inBandParameterSets.isEmpty() ? inBandParameterSets : m_cachedParameterSets;
        m_codecConfiguration =
            isH264 ? avcConfiguration(psSource) : hevcConfiguration(psSource);
        if (m_codecConfiguration.isEmpty() && !inBandParameterSets.isEmpty())
            m_codecConfiguration = isH264 ? avcConfiguration(m_cachedParameterSets)
                                          : hevcConfiguration(m_cachedParameterSets);
        if (m_codecConfiguration.isEmpty()) {
            m_failed = true;
            return;
        }
        writeHeader();
    }
    // If an encoder omits in-band VPS/SPS/PPS on an IDR frame (common on NVENC/QSV),
    // prepend the cached parameter sets so every fragment stays independently decodable.
    if (keyframe && inBandParameterSets.isEmpty() && !m_cachedParameterSets.isEmpty()) {
        QByteArray prefix;
        for (const auto &nal : m_cachedParameterSets) {
            Bytes b;
            b.u32(quint32(nal.size())).raw(nal);
            prefix += b.data;
        }
        sample.prepend(prefix);
    }
    // Span by timestamps: encoder sample durations can be missing or fixed-rate on VFR sources.
    if (keyframe && !m_pendingVideo.isEmpty() &&
        time - m_pendingVideo.first().time >= m_fragmentTicks)
        flushFragment(time);
    m_pendingVideo << Sample{sample, time, std::max<qint64>(duration, 1), keyframe};
    m_endTime = std::max(m_endTime, time + std::max<qint64>(duration, 1));
}

void FragmentedMp4Writer::addAudio(const QByteArray &data, qint64 time, qint64 duration) {
    if (!m_audio) return;
    m_pendingAudio << Sample{data, time, duration, true};
    m_endTime = std::max(m_endTime, time + duration);
}

void FragmentedMp4Writer::finish() {
    if (m_headerWritten && m_file.isOpen()) {
        flushFragment();
        drainIoThread();
        const qint64 end = m_file.pos();
        const quint64 milliseconds = quint64(std::max<qint64>(m_endTime, 0) / 10'000);
        Bytes mvhd, mehd;
        mvhd.u32(quint32(milliseconds));
        mehd.u64(milliseconds);
        if (!failed())
            m_failed = !m_file.seek(m_mvhdDurationAt) || m_file.write(mvhd.data) != 4 ||
                       !m_file.seek(m_mehdDurationAt) || m_file.write(mehd.data) != 8 ||
                       !m_file.seek(end) || !m_file.flush();
    } else {
        drainIoThread();
    }
    m_file.close();
}

void FragmentedMp4Writer::writeHeader() {
    Bytes ftyp;
    ftyp.raw("iso6").u32(1).raw("iso6").raw("mp41").raw("dash").raw("cmfc");
    Bytes mvhd;
    mvhd.u32(0).u32(0).u32(1000).u32(0).u32(0x00010000).u16(0x0100).zeros(10);
    matrix(mvhd).zeros(24).u32(m_audio ? 3 : 2);

    Bytes visual;
    visual.zeros(6).u16(1).u16(0).u16(0).zeros(12);
    visual.u16(quint32(m_video.size.width())).u16(quint32(m_video.size.height()));
    visual.u32(0x00480000).u32(0x00480000).u32(0).u16(1).zeros(32).u16(0x0018).u16(0xffff);
    const bool isH264 = m_video.codec == VideoCodec::h264;
    visual.raw(box(isH264 ? "avcC" : "hvcC", m_codecConfiguration));
    QByteArray tracks =
        track(videoTrackId, true, m_video.size, box(isH264 ? "avc1" : "hev1", visual.data));
    Bytes trex;
    trex.u32(videoTrackId).u32(1).u32(0).u32(0).u32(0);
    // mehd starts at zero (a crash leaves an open-ended movie) and finish()
    // patches the real length; Media Foundation requires a duration to open it.
    Bytes mehd;
    mehd.u64(0);
    QByteArray mvex = fullBox("mehd", 1, 0, mehd.data) + fullBox("trex", 0, 0, trex.data);
    if (m_audio) {
        Bytes decoder;
        decoder.u8(0x40).u8(0x15).u24(0).u32(192000).u32(192000);
        decoder.raw(descriptor(0x05, audioSpecificConfig(m_audio->sampleRate, m_audio->channels)));
        Bytes es;
        es.u16(audioTrackId).u8(0).raw(descriptor(0x04, decoder.data)).raw(
            descriptor(0x06, QByteArray(1, '\x02')));
        Bytes sound;
        sound.zeros(6).u16(1).zeros(8).u16(quint32(m_audio->channels)).u16(16).u16(0).u16(0);
        sound.u32(quint32(m_audio->sampleRate) << 16);
        sound.raw(fullBox("esds", 0, 0, descriptor(0x03, es.data)));
        tracks += track(audioTrackId, false, {}, box("mp4a", sound.data));
        Bytes audioTrex;
        audioTrex.u32(audioTrackId).u32(1).u32(0).u32(0).u32(0);
        mvex += fullBox("trex", 0, 0, audioTrex.data);
    }
    const QByteArray header = box("ftyp", ftyp.data) +
                              box("moov", fullBox("mvhd", 0, 0, mvhd.data) + tracks + box("mvex", mvex));
    m_mvhdDurationAt = header.indexOf("mvhd") + 4 + 4 + 12; // after creation/modification/timescale
    m_mehdDurationAt = header.indexOf("mehd") + 4 + 4;
    write(header);
    m_headerWritten = true;
}

void FragmentedMp4Writer::flushFragment(std::optional<qint64> until) {
    QVector<Sample> laterAudio;
    if (until)
        while (!m_pendingAudio.isEmpty() && m_pendingAudio.last().time >= *until)
            laterAudio.prepend(m_pendingAudio.takeLast());
    const auto keepLater = qScopeGuard([&] { m_pendingAudio = laterAudio; });
    if (m_pendingVideo.isEmpty() && m_pendingAudio.isEmpty()) return;
    struct Run {
        quint32 id;
        QVector<Sample> *samples;
    };
    QVector<Run> runs;
    if (!m_pendingVideo.isEmpty()) runs << Run{videoTrackId, &m_pendingVideo};
    if (!m_pendingAudio.isEmpty()) runs << Run{audioTrackId, &m_pendingAudio};
    // traf = header + tfhd(16) + tfdt v1(20) + trun(header, count, data offset,
    // then duration/size/flags per sample).
    auto trafSize = [](const Run &run) {
        return 8 + 16 + 20 + (12 + 4 + 4 + 12 * run.samples->size());
    };
    qsizetype moofSize = 8 + 16;
    qsizetype totalSamples = 0;
    for (const auto &run : runs) {
        moofSize += trafSize(run);
        totalSamples += run.samples->size();
    }
    QByteArray trafs;
    QVector<QByteArray> chunks;
    chunks.reserve(2 + totalSamples);
    chunks.push_back({}); // slot 0: moof
    chunks.push_back({}); // slot 1: mdat header
    quint64 payloadSize = 0;
    for (const auto &run : runs) {
        Bytes tfhd;
        tfhd.u32(run.id);
        Bytes tfdt;
        tfdt.u64(quint64(std::max<qint64>(run.samples->first().time, 0)));
        Bytes trun;
        trun.u32(quint32(run.samples->size()))
            .u32(quint32(moofSize + 8 + payloadSize));
        const qsizetype count = run.samples->size();
        const bool isVideo = run.id == videoTrackId;
        qint64 cursor = std::max<qint64>(run.samples->first().time, 0);
        for (qsizetype i = 0; i < count; ++i) {
            auto &sample = (*run.samples)[i];
            qint64 dur = std::max<qint64>(sample.duration, 1);
            if (isVideo) {
                // Derive true VFR sample duration from monotonic presentation timestamps
                // so sparse screen captures never compress frames into a burst followed by
                // a multi-second freeze before the next keyframe fragment.
                if (i + 1 < count) {
                    const qint64 delta = (*run.samples)[i + 1].time - sample.time;
                    if (delta > 0) dur = delta;
                } else if (until && *until > sample.time) {
                    dur = *until - sample.time;
                } else if (!until && m_endTime > sample.time) {
                    dur = std::max(dur, m_endTime - sample.time);
                }
            }
            dur = std::clamp<qint64>(dur, 1, qint64(std::numeric_limits<quint32>::max()));
            trun.u32(quint32(dur))
                .u32(quint32(sample.data.size()))
                .u32(sample.sync ? 0x02000000 : 0x01010000);
            payloadSize += quint64(sample.data.size());
            chunks.push_back(std::move(sample.data));
            cursor += dur;
        }
        m_endTime = std::max(m_endTime, cursor);
        trafs += box("traf", fullBox("tfhd", 0, 0x020000, tfhd.data) +
                                 fullBox("tfdt", 1, 0, tfdt.data) +
                                 fullBox("trun", 0, 0x000701, trun.data));
    }
    Bytes mfhd;
    mfhd.u32(++m_sequence);
    const QByteArray moof = box("moof", fullBox("mfhd", 0, 0, mfhd.data) + trafs);
    if (moof.size() != moofSize) {
        m_failed = true; // data offsets would point at the wrong bytes
        return;
    }
    Bytes mdatHeader;
    mdatHeader.u32(quint32(8 + payloadSize)).raw("mdat");
    chunks[0] = moof;
    chunks[1] = mdatHeader.data;
    enqueueWrite(std::move(chunks), true);
    m_pendingVideo.clear();
}

namespace {
class Mp4MediaSink;
// Base interfaces are listed too: C++/WinRT only answers QueryInterface for listed ones.
class Mp4StreamSink : public winrt::implements<Mp4StreamSink, IMFStreamSink, IMFMediaEventGenerator,
                                               IMFMediaTypeHandler> {
  public:
    Mp4StreamSink(Mp4MediaSink *owner, DWORD id, IMFMediaType *type) : m_owner(owner), m_id(id) {
        m_type.copy_from(type);
        winrt::check_hresult(MFCreateEventQueue(m_queue.put()));
    }
    void shutdown() {
        if (m_queue) m_queue->Shutdown();
    }
    void queue(MediaEventType type) {
        m_queue->QueueEventParamVar(type, GUID_NULL, S_OK, nullptr);
    }
    // IMFMediaEventGenerator
    HRESULT STDMETHODCALLTYPE GetEvent(DWORD flags, IMFMediaEvent **event) override {
        return m_queue->GetEvent(flags, event);
    }
    HRESULT STDMETHODCALLTYPE BeginGetEvent(IMFAsyncCallback *callback, IUnknown *state) override {
        return m_queue->BeginGetEvent(callback, state);
    }
    HRESULT STDMETHODCALLTYPE EndGetEvent(IMFAsyncResult *result, IMFMediaEvent **event) override {
        return m_queue->EndGetEvent(result, event);
    }
    HRESULT STDMETHODCALLTYPE QueueEvent(MediaEventType type, REFGUID extended, HRESULT status,
                                         const PROPVARIANT *value) override {
        return m_queue->QueueEventParamVar(type, extended, status, value);
    }
    // IMFStreamSink
    HRESULT STDMETHODCALLTYPE GetMediaSink(IMFMediaSink **sink) override;
    HRESULT STDMETHODCALLTYPE GetIdentifier(DWORD *id) override {
        *id = m_id;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetMediaTypeHandler(IMFMediaTypeHandler **handler) override {
        *handler = static_cast<IMFMediaTypeHandler *>(this);
        AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ProcessSample(IMFSample *sample) override;
    HRESULT STDMETHODCALLTYPE PlaceMarker(MFSTREAMSINK_MARKER_TYPE, const PROPVARIANT *,
                                          const PROPVARIANT *context) override {
        return m_queue->QueueEventParamVar(MEStreamSinkMarker, GUID_NULL, S_OK, context);
    }
    HRESULT STDMETHODCALLTYPE Flush() override {
        return S_OK;
    }
    // IMFMediaTypeHandler: the stream accepts exactly its configured type.
    HRESULT STDMETHODCALLTYPE IsMediaTypeSupported(IMFMediaType *type,
                                                   IMFMediaType **closest) override {
        if (closest) *closest = nullptr;
        GUID major{}, subtype{}, ownMajor{}, ownSubtype{};
        type->GetGUID(MF_MT_MAJOR_TYPE, &major);
        type->GetGUID(MF_MT_SUBTYPE, &subtype);
        m_type->GetGUID(MF_MT_MAJOR_TYPE, &ownMajor);
        m_type->GetGUID(MF_MT_SUBTYPE, &ownSubtype);
        return major == ownMajor && subtype == ownSubtype ? S_OK : MF_E_INVALIDMEDIATYPE;
    }
    HRESULT STDMETHODCALLTYPE GetMediaTypeCount(DWORD *count) override {
        *count = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetMediaTypeByIndex(DWORD index, IMFMediaType **type) override {
        if (index) return MF_E_NO_MORE_TYPES;
        m_type.copy_to(type);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetCurrentMediaType(IMFMediaType *type) override;
    HRESULT STDMETHODCALLTYPE GetCurrentMediaType(IMFMediaType **type) override {
        m_type.copy_to(type);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetMajorType(GUID *major) override {
        return m_type->GetGUID(MF_MT_MAJOR_TYPE, major);
    }

  private:
    Mp4MediaSink *m_owner;
    DWORD m_id;
    winrt::com_ptr<IMFMediaType> m_type;
    winrt::com_ptr<IMFMediaEventQueue> m_queue;
};

class Mp4MediaSink : public winrt::implements<Mp4MediaSink, IMFFinalizableMediaSink, IMFMediaSink,
                                              IMFClockStateSink> {
  public:
    Mp4MediaSink(const QString &path, IMFMediaType *video, IMFMediaType *audio) {
        UINT32 width = 0, height = 0;
        MFGetAttributeSize(video, MF_MT_FRAME_SIZE, &width, &height);
        GUID subtype{};
        video->GetGUID(MF_MT_SUBTYPE, &subtype);
        const auto codec = subtype == MFVideoFormat_H264 ? FragmentedMp4Writer::VideoCodec::h264
                                                         : FragmentedMp4Writer::VideoCodec::hevc;
        std::optional<FragmentedMp4Writer::AudioTrack> audioTrack;
        if (audio)
            audioTrack = FragmentedMp4Writer::AudioTrack{
                int(MFGetAttributeUINT32(audio, MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000)),
                int(MFGetAttributeUINT32(audio, MF_MT_AUDIO_NUM_CHANNELS, 2))};
        m_writer.emplace(path, FragmentedMp4Writer::VideoTrack{QSize(int(width), int(height)), codec},
                         audioTrack);
        absorbSequenceHeader(video);
        m_streams.push_back(winrt::make_self<Mp4StreamSink>(this, 0, video));
        if (audio) m_streams.push_back(winrt::make_self<Mp4StreamSink>(this, 1, audio));
    }
    void absorbSequenceHeader(IMFMediaType *type) {
        if (!type) return;
        UINT32 blobSize = 0;
        if (FAILED(type->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &blobSize)) || blobSize == 0)
            return;
        QByteArray header(int(blobSize), Qt::Uninitialized);
        if (SUCCEEDED(type->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER,
                                    reinterpret_cast<UINT8 *>(header.data()), blobSize,
                                    &blobSize))) {
            header.resize(int(blobSize));
            QMutexLocker lock(&m_mutex);
            if (m_writer) m_writer->supplyCodecPrivateData(header);
        }
    }
    HRESULT write(DWORD stream, IMFSample *sample) {
        winrt::com_ptr<IMFMediaBuffer> buffer;
        if (FAILED(sample->ConvertToContiguousBuffer(buffer.put()))) return E_FAIL;
        BYTE *data = nullptr;
        DWORD length = 0;
        if (FAILED(buffer->Lock(&data, nullptr, &length))) return E_FAIL;
        const QByteArray bytes(reinterpret_cast<const char *>(data), qsizetype(length));
        buffer->Unlock();
        LONGLONG time = 0, duration = 0;
        sample->GetSampleTime(&time);
        sample->GetSampleDuration(&duration);
        QMutexLocker lock(&m_mutex);
        if (m_shutDown || !m_writer) return MF_E_SHUTDOWN;
        if (stream == 0)
            m_writer->addVideo(bytes, time, duration,
                               MFGetAttributeUINT32(sample, MFSampleExtension_CleanPoint, 0));
        else
            m_writer->addAudio(bytes, time, duration);
        return m_writer->failed() ? MF_E_SINK_NO_SAMPLES_PROCESSED : S_OK;
    }
    // IMFMediaSink
    HRESULT STDMETHODCALLTYPE GetCharacteristics(DWORD *characteristics) override {
        *characteristics = MEDIASINK_FIXED_STREAMS | MEDIASINK_RATELESS;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE AddStreamSink(DWORD, IMFMediaType *, IMFStreamSink **) override {
        return MF_E_STREAMSINKS_FIXED;
    }
    HRESULT STDMETHODCALLTYPE RemoveStreamSink(DWORD) override {
        return MF_E_STREAMSINKS_FIXED;
    }
    HRESULT STDMETHODCALLTYPE GetStreamSinkCount(DWORD *count) override {
        *count = DWORD(m_streams.size());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStreamSinkByIndex(DWORD index, IMFStreamSink **stream) override {
        if (index >= m_streams.size()) return MF_E_INVALIDINDEX;
        m_streams[index].as<IMFStreamSink>().copy_to(stream);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStreamSinkById(DWORD id, IMFStreamSink **stream) override {
        return GetStreamSinkByIndex(id, stream);
    }
    HRESULT STDMETHODCALLTYPE SetPresentationClock(IMFPresentationClock *clock) override {
        QMutexLocker lock(&m_mutex);
        if (m_shutDown) return MF_E_SHUTDOWN;
        if (m_clock) m_clock->RemoveClockStateSink(this);
        m_clock.copy_from(clock);
        if (m_clock) m_clock->AddClockStateSink(this);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPresentationClock(IMFPresentationClock **clock) override {
        QMutexLocker lock(&m_mutex);
        if (m_shutDown) return MF_E_SHUTDOWN;
        if (!m_clock) return MF_E_NO_CLOCK;
        m_clock.copy_to(clock);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Shutdown() override {
        winrt::com_ptr<IMFPresentationClock> clock;
        {
            QMutexLocker lock(&m_mutex);
            if (m_shutDown) return S_OK;
            m_shutDown = true;
            clock = std::exchange(m_clock, nullptr);
            if (m_writer) m_writer->finish();
        }
        for (auto &stream : m_streams) stream->shutdown();
        if (clock) clock->RemoveClockStateSink(this);
        return S_OK;
    }
    // IMFFinalizableMediaSink: flush the last fragment, then complete inline.
    HRESULT STDMETHODCALLTYPE BeginFinalize(IMFAsyncCallback *callback, IUnknown *state) override {
        bool failed = true;
        {
            QMutexLocker lock(&m_mutex);
            if (m_writer) {
                m_writer->finish();
                failed = m_writer->failed();
            }
        }
        winrt::com_ptr<IMFAsyncResult> result;
        if (FAILED(MFCreateAsyncResult(nullptr, callback, state, result.put()))) return E_FAIL;
        result->SetStatus(failed ? E_FAIL : S_OK);
        return MFInvokeCallback(result.get());
    }
    HRESULT STDMETHODCALLTYPE EndFinalize(IMFAsyncResult *result) override {
        return result->GetStatus();
    }
    // IMFClockStateSink
    HRESULT STDMETHODCALLTYPE OnClockStart(MFTIME, LONGLONG) override {
        for (auto &stream : m_streams) {
            stream->queue(MEStreamSinkStarted);
            stream->queue(MEStreamSinkRequestSample);
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnClockStop(MFTIME) override {
        for (auto &stream : m_streams) stream->queue(MEStreamSinkStopped);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnClockPause(MFTIME) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnClockRestart(MFTIME) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnClockSetRate(MFTIME, float) override {
        return S_OK;
    }

  private:
    QMutex m_mutex;
    bool m_shutDown = false;
    std::optional<FragmentedMp4Writer> m_writer;
    std::vector<winrt::com_ptr<Mp4StreamSink>> m_streams;
    winrt::com_ptr<IMFPresentationClock> m_clock;
};

HRESULT Mp4StreamSink::GetMediaSink(IMFMediaSink **sink) {
    *sink = static_cast<IMFFinalizableMediaSink *>(m_owner);
    m_owner->AddRef();
    return S_OK;
}

HRESULT Mp4StreamSink::SetCurrentMediaType(IMFMediaType *type) {
    if (const HRESULT hr = IsMediaTypeSupported(type, nullptr); FAILED(hr)) return hr;
    m_type.copy_from(type);
    if (m_id == 0 && m_owner) m_owner->absorbSequenceHeader(type);
    return S_OK;
}

HRESULT Mp4StreamSink::ProcessSample(IMFSample *sample) {
    const HRESULT hr = m_owner->write(m_id, sample);
    if (SUCCEEDED(hr)) queue(MEStreamSinkRequestSample);
    return hr;
}
} // namespace

winrt::com_ptr<IMFMediaSink> makeFragmentedMp4MediaSink(const QString &path,
                                                        IMFMediaType *videoType,
                                                        IMFMediaType *audioType) {
    return winrt::make<Mp4MediaSink>(path, videoType, audioType).as<IMFMediaSink>();
}
} // namespace dogsc
