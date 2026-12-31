#include "FragmentedMp4Repair.h"
#include "storage/ProjectStore.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QStorageInfo>
#include <QUuid>
#include <algorithm>
#include <cmath>
namespace dogsc {
namespace {
constexpr qint64 kMaxMetadataBoxBytes = 64LL * 1024 * 1024;
constexpr qint64 kCopyChunkBytes = 1024LL * 1024;

struct Reader {
    const QByteArray &data;
    quint64 u(qsizetype at, int bytes) const {
        if (at < 0 || at + bytes > data.size())
            return 0;
        quint64 value = 0;
        for (int i = 0; i < bytes; ++i) value = value << 8 | quint8(data[at + i]);
        return value;
    }
};
struct Box {
    QByteArray type;
    qint64 start = 0, payload = 0, end = 0; // payload: after size/type
};
// Child boxes of [from, to) inside an in-memory buffer.
QVector<Box> boxes(const QByteArray &data, qsizetype from, qsizetype to) {
    QVector<Box> result;
    const Reader r{data};
    for (qsizetype at = from; at + 8 <= to;) {
        quint64 size = r.u(at, 4);
        qsizetype header = 8;
        if (size == 1) {
            if (at + 16 > to) break;
            size = r.u(at + 8, 8);
            header = 16;
        } else if (size == 0) {
            size = quint64(to - at);
        }
        if (size < quint64(header) || at + qsizetype(size) > to) break;
        result << Box{data.mid(at + 4, 4), at, at + header, at + qsizetype(size)};
        at += qsizetype(size);
    }
    return result;
}
std::optional<Box> child(const QByteArray &data, const Box &parent, const char *type) {
    for (const auto &b : boxes(data, qsizetype(parent.payload), qsizetype(parent.end)))
        if (b.type == type) return b;
    return std::nullopt;
}
quint64 readBigEndian(const char *p, int bytes) {
    quint64 value = 0;
    for (int i = 0; i < bytes; ++i)
        value = (value << 8) | quint8(p[i]);
    return value;
}
QVector<Box> scanTopLevelBoxes(QFile &file, qint64 totalSize) {
    QVector<Box> result;
    char hdr[16];
    for (qint64 at = 0; at + 8 <= totalSize;) {
        if (!file.seek(at) || file.read(hdr, 8) != 8)
            break;
        quint64 size = readBigEndian(hdr, 4);
        qint64 header = 8;
        if (size == 1) {
            if (at + 16 > totalSize || file.read(hdr + 8, 8) != 8)
                break;
            size = readBigEndian(hdr + 8, 8);
            header = 16;
        } else if (size == 0) {
            size = quint64(totalSize - at);
        }
        if (size < quint64(header) || size > quint64(totalSize - at))
            break;
        result << Box{QByteArray(hdr + 4, 4), at, at + header, at + qint64(size)};
        at += qint64(size);
    }
    return result;
}
QByteArray readSlice(QFile &file, qint64 offset, qint64 length) {
    if (length <= 0 || length > kMaxMetadataBoxBytes)
        return {};
    if (!file.seek(offset))
        return {};
    QByteArray buf = file.read(length);
    return buf.size() == length ? buf : QByteArray{};
}
struct TrackInfo {
    quint64 timescale = 0, defaultDuration = 0, decodeTime = 0;
};
} // namespace

FragmentedMp4RepairOutcome repairInterruptedFragmentedMp4WithStatus(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {FragmentedMp4RepairStatus::Failed, std::nullopt, file.errorString()};
    const qint64 totalSize = file.size();
    const auto top = scanTopLevelBoxes(file, totalSize);
    const auto moovIt = std::find_if(top.begin(), top.end(), [](const Box &b) { return b.type == "moov"; });
    if (moovIt == top.end())
        return {FragmentedMp4RepairStatus::NotNeeded, std::nullopt, {}};
    const Box moovFileBox = *moovIt;
    const QByteArray moovData = readSlice(file, moovFileBox.start, moovFileBox.end - moovFileBox.start);
    if (moovData.isEmpty())
        return {FragmentedMp4RepairStatus::Failed, std::nullopt, QStringLiteral("无法读取 moov 元数据块。")};
    const Reader mr{moovData};
    const Box moov{moovFileBox.type, 0, moovFileBox.payload - moovFileBox.start, moovData.size()};
    const auto mvhd = child(moovData, moov, "mvhd");
    const auto mvex = child(moovData, moov, "mvex");
    if (!mvhd || !mvex)
        return {FragmentedMp4RepairStatus::NotNeeded, std::nullopt, {}}; // not fragmented
    if (mvhd->payload >= mvhd->end || mvhd->end > moovData.size())
        return {FragmentedMp4RepairStatus::Failed, std::nullopt, QStringLiteral("mvhd 元数据块损坏。")};
    const bool mvhdV1 = mr.u(qsizetype(mvhd->payload), 1) == 1;
    const qint64 mvhdMinBytes = mvhdV1 ? 32 : 20;
    if (mvhd->end - mvhd->payload < mvhdMinBytes)
        return {FragmentedMp4RepairStatus::Failed, std::nullopt, QStringLiteral("mvhd 元数据块长度不足。")};
    const quint64 movieTimescale = mr.u(qsizetype(mvhd->payload) + (mvhdV1 ? 20 : 12), 4);
    if (!movieTimescale)
        return {FragmentedMp4RepairStatus::Failed, std::nullopt, QStringLiteral("mvhd timescale 为零。")};

    QHash<quint64, TrackInfo> tracks;
    for (const auto &trak : boxes(moovData, qsizetype(moov.payload), qsizetype(moov.end))) {
        if (trak.type != "trak") continue;
        const auto tkhd = child(moovData, trak, "tkhd");
        const auto mdia = child(moovData, trak, "mdia");
        const auto mdhd = mdia ? child(moovData, *mdia, "mdhd") : std::nullopt;
        if (!tkhd || !mdhd) continue;
        if (tkhd->payload >= tkhd->end || tkhd->end > moovData.size() ||
            mdhd->payload >= mdhd->end || mdhd->end > moovData.size()) {
            continue;
        }
        const bool tkhdV1 = mr.u(qsizetype(tkhd->payload), 1) == 1;
        const bool mdhdV1 = mr.u(qsizetype(mdhd->payload), 1) == 1;
        if (tkhd->end - tkhd->payload < (tkhdV1 ? 24 : 16) ||
            mdhd->end - mdhd->payload < (mdhdV1 ? 24 : 16)) {
            continue;
        }
        const quint64 id = mr.u(qsizetype(tkhd->payload) + (tkhdV1 ? 20 : 12), 4);
        tracks[id].timescale = mr.u(qsizetype(mdhd->payload) + (mdhdV1 ? 20 : 12), 4);
    }
    for (const auto &trex : boxes(moovData, qsizetype(mvex->payload), qsizetype(mvex->end))) {
        if (trex.type == "trex" && trex.end - trex.payload >= 16)
            tracks[mr.u(qsizetype(trex.payload) + 4, 4)].defaultDuration = mr.u(qsizetype(trex.payload) + 12, 4);
    }

    // Keep complete moof+mdat pairs; stream only small moof headers, never read mdat into RAM.
    double end = 0;
    qint64 keepUntil = moovFileBox.end;
    int fragments = 0;
    bool sawMoof = false;
    for (qsizetype i = 0; i < top.size(); ++i) {
        if (top[i].type != "moof" || top[i].start < moovFileBox.end) continue;
        sawMoof = true;
        if (i + 1 >= top.size() || top[i + 1].type != "mdat") break;
        const QByteArray moofData = readSlice(file, top[i].start, top[i].end - top[i].start);
        if (moofData.isEmpty()) break;
        const Reader fr{moofData};
        const qsizetype moofPayload = qsizetype(top[i].payload - top[i].start);
        for (const auto &traf : boxes(moofData, moofPayload, moofData.size())) {
            if (traf.type != "traf") continue;
            const auto tfhd = child(moofData, traf, "tfhd");
            const auto tfdt = child(moofData, traf, "tfdt");
            if (!tfhd || tfhd->end - tfhd->payload < 8) continue;
            const quint64 id = fr.u(qsizetype(tfhd->payload) + 4, 4);
            const quint32 tfhdFlags = quint32(fr.u(qsizetype(tfhd->payload) + 1, 3));
            qsizetype field = qsizetype(tfhd->payload) + 8;
            if (tfhdFlags & 0x01) field += 8; // base data offset
            if (tfhdFlags & 0x02) field += 4; // sample description index
            quint64 defaultDuration = tracks.value(id).defaultDuration;
            if ((tfhdFlags & 0x08) && field + 4 <= tfhd->end) defaultDuration = fr.u(field, 4);
            // Without tfdt a fragment continues where the track's previous one ended.
            quint64 time = tracks.value(id).decodeTime;
            if (tfdt && tfdt->payload < tfdt->end && tfdt->end <= moofData.size()) {
                const bool tfdtV1 = fr.u(qsizetype(tfdt->payload), 1) == 1;
                if (tfdt->end - tfdt->payload >= (tfdtV1 ? 12 : 8))
                    time = fr.u(qsizetype(tfdt->payload) + 4, tfdtV1 ? 8 : 4);
            }
            for (const auto &trun : boxes(moofData, qsizetype(traf.payload), qsizetype(traf.end))) {
                if (trun.type != "trun" || trun.end - trun.payload < 8) continue;
                const quint32 flags = quint32(fr.u(qsizetype(trun.payload) + 1, 3));
                const quint64 count = fr.u(qsizetype(trun.payload) + 4, 4);
                qsizetype at = qsizetype(trun.payload) + 8;
                if (flags & 0x001) at += 4; // data offset
                if (flags & 0x004) at += 4; // first sample flags
                const int perSample = (flags & 0x100 ? 4 : 0) + (flags & 0x200 ? 4 : 0) +
                                      (flags & 0x400 ? 4 : 0) + (flags & 0x800 ? 4 : 0);
                for (quint64 s = 0; s < count && at + perSample <= trun.end; ++s, at += perSample)
                    time += flags & 0x100 ? fr.u(at, 4) : defaultDuration;
            }
            tracks[id].decodeTime = time;
            if (const quint64 scale = tracks.value(id).timescale)
                end = std::max(end, double(time) / double(scale));
        }
        keepUntil = top[i + 1].end;
        ++fragments;
        ++i;
    }
    if (!fragments) {
        return {sawMoof ? FragmentedMp4RepairStatus::Failed : FragmentedMp4RepairStatus::NotNeeded,
                std::nullopt,
                sawMoof ? QStringLiteral("未找到完整的 MP4 分片数据。") : QString{}};
    }

    const quint64 duration = quint64(std::llround(end * double(movieTimescale)));
    const qint64 mvhdDurationOffset = moovFileBox.start + mvhd->payload + (mvhdV1 ? 24 : 16);
    const int mvhdDurationBytes = mvhdV1 ? 8 : 4;
    const auto mehd = child(moovData, *mvex, "mehd");
    qint64 mehdDurationOffset = -1;
    int mehdDurationBytes = 0;
    if (mehd && mehd->payload < mehd->end && mehd->end <= moovData.size()) {
        const bool mehdV1 = mr.u(qsizetype(mehd->payload), 1) == 1;
        if (mehd->end - mehd->payload >= (mehdV1 ? 12 : 8)) {
            mehdDurationOffset = moovFileBox.start + mehd->payload + 4;
            mehdDurationBytes = mehdV1 ? 8 : 4;
        }
    }

    // Copy [0, keepUntil) to a sibling temp file, patch durations there, flush, then atomically replace.
    const QFileInfo fi(path);
    const QString parentDir = fi.absolutePath();
    const QStorageInfo storage(parentDir);
    if (storage.isValid() && storage.bytesAvailable() >= 0 &&
        storage.bytesAvailable() < keepUntil + (1024LL * 1024)) {
        return {FragmentedMp4RepairStatus::Failed, std::nullopt, QStringLiteral("磁盘空间不足，无法修复中断的媒体文件。")};
    }
    const QString tempPath = QDir(parentDir).filePath(
        QStringLiteral(".dogsc-repair-%1.tmp")
            .arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(12)));
    QFile out(tempPath);
    if (!out.open(QIODevice::ReadWrite | QIODevice::Truncate)) {
        return {FragmentedMp4RepairStatus::Failed, std::nullopt, out.errorString()};
    }
    bool ok = file.seek(0);
    QByteArray chunk;
    chunk.resize(int(kCopyChunkBytes));
    qint64 remaining = keepUntil;
    while (ok && remaining > 0) {
        const qint64 toRead = std::min(remaining, kCopyChunkBytes);
        const qint64 got = file.read(chunk.data(), toRead);
        if (got != toRead || out.write(chunk.constData(), got) != got) {
            ok = false;
            break;
        }
        remaining -= got;
    }
    file.close();

    auto patch = [&](qint64 at, quint64 value, int bytes) {
        QByteArray encoded(bytes, '\0');
        for (int b = 0; b < bytes; ++b) encoded[bytes - 1 - b] = char((value >> (8 * b)) & 0xff);
        return out.seek(at) && out.write(encoded) == bytes;
    };
    ok = ok && patch(mvhdDurationOffset, duration, mvhdDurationBytes);
    if (mehdDurationOffset >= 0)
        ok = ok && patch(mehdDurationOffset, duration, mehdDurationBytes);
    ok = ok && out.flush() && out.error() == QFileDevice::NoError;
    const QString writeErr = out.errorString();
    out.close();
    if (!ok || !ProjectStore::replaceFileAtomically(tempPath, path)) {
        QFile::remove(tempPath);
        return {FragmentedMp4RepairStatus::Failed, std::nullopt,
                !ok ? writeErr : QStringLiteral("替换修复后的媒体文件失败。")};
    }
    return {FragmentedMp4RepairStatus::Repaired,
            FragmentedMp4RepairResult{end, totalSize - keepUntil, fragments},
            {}};
}

std::optional<FragmentedMp4RepairResult> repairInterruptedFragmentedMp4(const QString &path) {
    return repairInterruptedFragmentedMp4WithStatus(path).result;
}
} // namespace dogsc
