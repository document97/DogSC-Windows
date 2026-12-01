#include "FragmentedMp4Repair.h"
#include <QFile>
#include <QHash>
#include <algorithm>
#include <cmath>
namespace dogsc {
namespace {
struct Reader {
    const QByteArray &data;
    quint64 u(qsizetype at, int bytes) const {
        quint64 value = 0;
        for (int i = 0; i < bytes; ++i) value = value << 8 | quint8(data[at + i]);
        return value;
    }
};
struct Box {
    QByteArray type;
    qsizetype start = 0, payload = 0, end = 0; // payload: after size/type
};
// Child boxes of [from, to); a box that runs past `to` ends the list.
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
    for (const auto &b : boxes(data, parent.payload, parent.end))
        if (b.type == type) return b;
    return std::nullopt;
}
struct TrackInfo {
    quint64 timescale = 0, defaultDuration = 0, decodeTime = 0;
};
} // namespace

std::optional<FragmentedMp4RepairResult> repairInterruptedFragmentedMp4(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return std::nullopt;
    const QByteArray data = file.readAll();
    file.close();
    const Reader r{data};
    const auto top = boxes(data, 0, data.size());
    const auto moovIt = std::find_if(top.begin(), top.end(), [](const Box &b) { return b.type == "moov"; });
    if (moovIt == top.end()) return std::nullopt;
    const Box moov = *moovIt;
    const auto mvhd = child(data, moov, "mvhd");
    const auto mvex = child(data, moov, "mvex");
    if (!mvhd || !mvex) return std::nullopt; // not fragmented
    const bool mvhdV1 = data[mvhd->payload] == 1;
    const quint64 movieTimescale = r.u(mvhd->payload + (mvhdV1 ? 20 : 12), 4);
    if (!movieTimescale) return std::nullopt;

    QHash<quint64, TrackInfo> tracks;
    for (const auto &trak : boxes(data, moov.payload, moov.end)) {
        if (trak.type != "trak") continue;
        const auto tkhd = child(data, trak, "tkhd");
        const auto mdia = child(data, trak, "mdia");
        const auto mdhd = mdia ? child(data, *mdia, "mdhd") : std::nullopt;
        if (!tkhd || !mdhd) continue;
        const quint64 id = r.u(tkhd->payload + (data[tkhd->payload] == 1 ? 20 : 12), 4);
        tracks[id].timescale = r.u(mdhd->payload + (data[mdhd->payload] == 1 ? 20 : 12), 4);
    }
    for (const auto &trex : boxes(data, mvex->payload, mvex->end))
        if (trex.type == "trex") tracks[r.u(trex.payload + 4, 4)].defaultDuration = r.u(trex.payload + 12, 4);

    // Keep complete moof+mdat pairs; anything after the last one is a partial write.
    double end = 0;
    qsizetype keepUntil = moov.end;
    int fragments = 0;
    for (qsizetype i = 0; i < top.size(); ++i) {
        if (top[i].type != "moof" || top[i].start < moov.end) continue;
        if (i + 1 >= top.size() || top[i + 1].type != "mdat") break;
        for (const auto &traf : boxes(data, top[i].payload, top[i].end)) {
            if (traf.type != "traf") continue;
            const auto tfhd = child(data, traf, "tfhd");
            const auto tfdt = child(data, traf, "tfdt");
            if (!tfhd) continue;
            const quint64 id = r.u(tfhd->payload + 4, 4);
            const quint32 tfhdFlags = quint32(r.u(tfhd->payload + 1, 3));
            qsizetype field = tfhd->payload + 8;
            if (tfhdFlags & 0x01) field += 8; // base data offset
            if (tfhdFlags & 0x02) field += 4; // sample description index
            quint64 defaultDuration = tracks.value(id).defaultDuration;
            if (tfhdFlags & 0x08) defaultDuration = r.u(field, 4);
            // Without tfdt a fragment continues where the track's previous one ended.
            quint64 time = tracks.value(id).decodeTime;
            if (tfdt) time = r.u(tfdt->payload + 4, data[tfdt->payload] == 1 ? 8 : 4);
            for (const auto &trun : boxes(data, traf.payload, traf.end)) {
                if (trun.type != "trun") continue;
                const quint32 flags = quint32(r.u(trun.payload + 1, 3));
                const quint64 count = r.u(trun.payload + 4, 4);
                qsizetype at = trun.payload + 8;
                if (flags & 0x001) at += 4; // data offset
                if (flags & 0x004) at += 4; // first sample flags
                const int perSample = (flags & 0x100 ? 4 : 0) + (flags & 0x200 ? 4 : 0) +
                                      (flags & 0x400 ? 4 : 0) + (flags & 0x800 ? 4 : 0);
                for (quint64 s = 0; s < count && at + perSample <= trun.end; ++s, at += perSample)
                    time += flags & 0x100 ? r.u(at, 4) : defaultDuration;
            }
            tracks[id].decodeTime = time;
            if (const quint64 scale = tracks.value(id).timescale)
                end = std::max(end, double(time) / double(scale));
        }
        keepUntil = top[i + 1].end;
        ++fragments;
        ++i;
    }
    if (!fragments) return std::nullopt;

    const quint64 duration = quint64(std::llround(end * double(movieTimescale)));
    if (!file.open(QIODevice::ReadWrite)) return std::nullopt;
    auto patch = [&](qsizetype at, quint64 value, int bytes) {
        QByteArray encoded(bytes, '\0');
        for (int b = 0; b < bytes; ++b) encoded[bytes - 1 - b] = char((value >> (8 * b)) & 0xff);
        return file.seek(at) && file.write(encoded) == bytes;
    };
    bool ok = patch(mvhd->payload + (mvhdV1 ? 24 : 16), duration, mvhdV1 ? 8 : 4);
    if (const auto mehd = child(data, *mvex, "mehd"))
        ok = ok && patch(mehd->payload + 4, duration, data[mehd->payload] == 1 ? 8 : 4);
    ok = ok && file.resize(keepUntil);
    file.close();
    if (!ok) return std::nullopt;
    return FragmentedMp4RepairResult{end, data.size() - keepUntil, fragments};
}
} // namespace dogsc
