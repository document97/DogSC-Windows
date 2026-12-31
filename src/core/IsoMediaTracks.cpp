#include "IsoMediaTracks.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#endif
namespace dogsc {
namespace {
constexpr qint64 maximumMovieBox = 64LL * 1024 * 1024;
struct Box {
    QByteArray type;
    QByteArrayView payload;
};
// Iterates sibling boxes; a malformed size stops the walk instead of reading
// beyond the parent.
class Boxes {
  public:
    explicit Boxes(QByteArrayView data) : m_data(data) {}
    std::optional<Box> next() {
        if (m_offset + 8 > m_data.size())
            return std::nullopt;
        const auto *bytes = reinterpret_cast<const uchar *>(m_data.data()) + m_offset;
        quint64 size = qFromBigEndian<quint32>(bytes);
        qsizetype header = 8;
        if (size == 1) {
            if (m_offset + 16 > m_data.size())
                return std::nullopt;
            size = qFromBigEndian<quint64>(bytes + 8);
            header = 16;
        } else if (size == 0) {
            size = quint64(m_data.size() - m_offset);
        }
        if (size < quint64(header) || size > quint64(m_data.size() - m_offset))
            return std::nullopt;
        Box box{QByteArray(m_data.data() + m_offset + 4, 4),
                m_data.sliced(m_offset + header, qsizetype(size) - header)};
        m_offset += qsizetype(size);
        return box;
    }
    std::optional<QByteArrayView> find(const char *type) {
        while (const auto box = next())
            if (box->type == type)
                return box->payload;
        return std::nullopt;
    }

  private:
    QByteArrayView m_data;
    qsizetype m_offset = 0;
};
std::optional<QByteArrayView> child(QByteArrayView parent, const char *type) {
    return Boxes(parent).find(type);
}
template <typename T> std::optional<T> read(QByteArrayView data, qsizetype offset) {
    if (offset < 0 || offset + qsizetype(sizeof(T)) > data.size())
        return std::nullopt;
    return qFromBigEndian<T>(reinterpret_cast<const uchar *>(data.data()) + offset);
}
double fixed16(qint32 value) {
    return double(value) / 65536.0;
}
struct Timescaled {
    quint32 timescale = 0;
    quint64 duration = 0;
};
// mvhd and mdhd share the version-dependent timescale/duration layout.
std::optional<Timescaled> header(QByteArrayView box) {
    const auto version = read<quint8>(box, 0);
    if (!version)
        return std::nullopt;
    if (*version == 1) {
        const auto scale = read<quint32>(box, 20);
        const auto duration = read<quint64>(box, 24);
        if (!scale || !duration)
            return std::nullopt;
        return Timescaled{*scale, *duration};
    }
    const auto scale = read<quint32>(box, 12);
    const auto duration = read<quint32>(box, 16);
    if (!scale || !duration)
        return std::nullopt;
    // All-ones marks an unknown duration in version 0.
    return Timescaled{*scale, *duration == 0xffffffffu ? 0 : quint64(*duration)};
}
struct TrackHeader {
    quint64 duration = 0;
    double matrix[4] = {1, 0, 0, 1};
    double width = 0, height = 0;
};
std::optional<TrackHeader> trackHeader(QByteArrayView box) {
    const auto version = read<quint8>(box, 0);
    if (!version)
        return std::nullopt;
    const bool wide = *version == 1;
    TrackHeader result;
    if (wide) {
        const auto duration = read<quint64>(box, 28);
        if (!duration)
            return std::nullopt;
        result.duration = *duration;
    } else {
        const auto duration = read<quint32>(box, 20);
        if (!duration)
            return std::nullopt;
        result.duration = *duration == 0xffffffffu ? 0 : *duration;
    }
    const qsizetype matrix = wide ? 52 : 40;
    const auto a = read<qint32>(box, matrix), b = read<qint32>(box, matrix + 4),
               c = read<qint32>(box, matrix + 12), d = read<qint32>(box, matrix + 16);
    const auto width = read<quint32>(box, matrix + 36), height = read<quint32>(box, matrix + 40);
    if (!a || !b || !c || !d || !width || !height)
        return std::nullopt;
    result.matrix[0] = fixed16(*a);
    result.matrix[1] = fixed16(*b);
    result.matrix[2] = fixed16(*c);
    result.matrix[3] = fixed16(*d);
    result.width = double(*width) / 65536.0;
    result.height = double(*height) / 65536.0;
    return result;
}
// AVAssetTrack.timeRange is expressed on the movie timeline: leading empty
// edits move the start, and the range ends after the final media edit.
struct EditList {
    std::optional<MediaTimeRange> range;
    qint64 firstMediaTime = 0;
    int mediaEdits = 0;
};
std::optional<EditList> editListRange(QByteArrayView elst, quint32 movieScale) {
    const auto version = read<quint8>(elst, 0);
    const auto count = read<quint32>(elst, 4);
    if (!version || !count || movieScale == 0)
        return std::nullopt;
    const qsizetype entrySize = *version == 1 ? 20 : 12;
    if (qint64(*count) * entrySize > elst.size() - 8)
        return std::nullopt;
    quint64 cursor = 0;
    std::optional<quint64> start;
    quint64 end = 0;
    EditList result;
    for (quint32 index = 0; index < *count; ++index) {
        const qsizetype offset = 8 + qsizetype(index) * entrySize;
        quint64 duration = 0;
        qint64 mediaTime = 0;
        if (*version == 1) {
            duration = *read<quint64>(elst, offset);
            mediaTime = *read<qint64>(elst, offset + 8);
        } else {
            duration = *read<quint32>(elst, offset);
            mediaTime = *read<qint32>(elst, offset + 4);
        }
        if (duration > std::numeric_limits<quint64>::max() - cursor)
            return std::nullopt;
        if (mediaTime != -1) {
            if (!start) {
                start = cursor;
                result.firstMediaTime = mediaTime;
            }
            ++result.mediaEdits;
            end = cursor + duration;
        }
        cursor += duration;
    }
    if (!start)
        return std::nullopt;
    result.range =
        MediaTimeRange::create(double(*start) / movieScale, double(end - *start) / movieScale);
    return result;
}
std::optional<quint64> sampleCount(QByteArrayView stbl) {
    const auto stts = child(stbl, "stts");
    if (!stts)
        return std::nullopt;
    const auto entries = read<quint32>(*stts, 4);
    if (!entries || qint64(*entries) * 8 > stts->size() - 8)
        return std::nullopt;
    quint64 total = 0;
    for (quint32 index = 0; index < *entries; ++index)
        total += *read<quint32>(*stts, 8 + qsizetype(index) * 8);
    return total;
}
std::optional<double> movieExtendsDuration(QByteArrayView mvex, quint32 movieScale) {
    if (movieScale == 0)
        return std::nullopt;
    const auto mehd = child(mvex, "mehd");
    if (!mehd)
        return std::nullopt;
    const auto version = read<quint8>(*mehd, 0);
    if (!version)
        return std::nullopt;
    if (*version == 1) {
        const auto dur = read<quint64>(*mehd, 4);
        if (dur && *dur > 0)
            return double(*dur) / movieScale;
    } else {
        const auto dur = read<quint32>(*mehd, 4);
        if (dur && *dur > 0 && *dur != 0xffffffffu)
            return double(*dur) / movieScale;
    }
    return std::nullopt;
}
std::optional<IsoMediaTrack> parseTrack(QByteArrayView trak, quint32 movieScale, bool isFragmented,
                                        std::optional<double> fragmentedDuration) {
    const auto tkhdBox = child(trak, "tkhd");
    const auto mdia = child(trak, "mdia");
    if (!tkhdBox || !mdia)
        return std::nullopt;
    const auto tkhd = trackHeader(*tkhdBox);
    const auto hdlr = child(*mdia, "hdlr");
    const auto mdhdBox = child(*mdia, "mdhd");
    if (!tkhd || !hdlr || hdlr->size() < 12 || !mdhdBox)
        return std::nullopt;
    const auto mdhd = header(*mdhdBox);
    if (!mdhd)
        return std::nullopt;
    IsoMediaTrack track;
    track.isFragmented = isFragmented;
    const auto handler = hdlr->sliced(8, 4);
    track.kind = handler == "vide"   ? IsoMediaTrack::Kind::video
                 : handler == "soun" ? IsoMediaTrack::Kind::audio
                                     : IsoMediaTrack::Kind::other;
    const auto edts = child(trak, "edts");
    const auto elst = edts ? child(*edts, "elst") : std::nullopt;
    if (const auto edits = elst ? editListRange(*elst, movieScale) : std::nullopt) {
        track.timeRange = edits->range;
        track.mediaEditCount = edits->mediaEdits;
        if (edits->range && mdhd->timescale > 0)
            track.mediaToMovieOffset =
                edits->range->start - double(edits->firstMediaTime) / mdhd->timescale;
    } else if (elst) {
        // A malformed edit list leaves the range unknown rather than guessed.
    } else if (tkhd->duration > 0)
        track.timeRange = MediaTimeRange::create(0, double(tkhd->duration) / movieScale);
    else if (mdhd->timescale > 0 && mdhd->duration > 0)
        track.timeRange = MediaTimeRange::create(0, double(mdhd->duration) / mdhd->timescale);
    else if (isFragmented && fragmentedDuration && *fragmentedDuration > 0)
        track.timeRange = MediaTimeRange::create(0, *fragmentedDuration);
    if (track.kind != IsoMediaTrack::Kind::video)
        return track;
    // CGRect(origin: .zero, size: naturalSize).applying(transform).standardized
    const double w = tkhd->width, h = tkhd->height;
    const auto &m = tkhd->matrix;
    track.transform = {m[0], m[1], m[2], m[3]};
    const double xs[] = {0, w * m[0], h * m[2], w * m[0] + h * m[2]};
    const double ys[] = {0, w * m[1], h * m[3], w * m[1] + h * m[3]};
    const auto [minX, maxX] = std::minmax_element(std::begin(xs), std::end(xs));
    const auto [minY, maxY] = std::minmax_element(std::begin(ys), std::end(ys));
    if (*maxX - *minX > 0 && *maxY - *minY > 0) {
        track.displayedWidth = std::round(*maxX - *minX);
        track.displayedHeight = std::round(*maxY - *minY);
    }
    const auto minf = child(*mdia, "minf");
    const auto stbl = minf ? child(*minf, "stbl") : std::nullopt;
    const auto samples = stbl ? sampleCount(*stbl) : std::nullopt;
    if (samples && *samples > 0 && mdhd->timescale > 0 && mdhd->duration > 0) {
        const double rate = double(*samples) * mdhd->timescale / double(mdhd->duration);
        if (std::isfinite(rate) && rate > 0)
            track.nominalFrameRate = rate;
    }
    return track;
}
} // namespace
std::optional<QVector<IsoMediaTrack>> parseIsoMovieTracks(const QByteArray &moov) {
    const auto mvhdBox = child(moov, "mvhd");
    const auto mvhd = mvhdBox ? header(*mvhdBox) : std::nullopt;
    if (!mvhd || mvhd->timescale == 0)
        return std::nullopt;
    const auto mvex = child(moov, "mvex");
    const bool isFragmented = mvex.has_value();
    std::optional<double> fragmentedDuration;
    if (mvex) {
        fragmentedDuration = movieExtendsDuration(*mvex, mvhd->timescale);
        if (!fragmentedDuration && mvhd->duration > 0)
            fragmentedDuration = double(mvhd->duration) / mvhd->timescale;
    }
    QVector<IsoMediaTrack> tracks;
    Boxes boxes(moov);
    while (const auto box = boxes.next()) {
        if (box->type != "trak")
            continue;
        if (auto track = parseTrack(box->payload, mvhd->timescale, isFragmented, fragmentedDuration))
            tracks.push_back(*track);
        else
            tracks.push_back({});
    }
    return tracks;
}
std::optional<QVector<IsoMediaTrack>> readIsoMovieTracks(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    const qint64 fileSize = file.size();
    qint64 offset = 0;
    while (offset + 8 <= fileSize) {
        if (!file.seek(offset))
            return std::nullopt;
        const QByteArray head = file.read(16);
        if (head.size() < 8)
            return std::nullopt;
        const auto *bytes = reinterpret_cast<const uchar *>(head.data());
        quint64 size = qFromBigEndian<quint32>(bytes);
        qint64 headerSize = 8;
        if (size == 1) {
            if (head.size() < 16)
                return std::nullopt;
            size = qFromBigEndian<quint64>(bytes + 8);
            headerSize = 16;
        } else if (size == 0) {
            size = quint64(fileSize - offset);
        }
        if (size < quint64(headerSize) || size > quint64(fileSize - offset))
            return std::nullopt;
        const QByteArray type = head.sliced(4, 4);
        // A non-ISO file (RIFF/WAVE etc.) has no plausible first box type.
        if (offset == 0 && type != "ftyp" && type != "moov" && type != "wide" &&
            type != "free" && type != "mdat" && type != "skip")
            return std::nullopt;
        if (type == "moov") {
            const qint64 payloadSize = qint64(size) - headerSize;
            if (payloadSize > maximumMovieBox || !file.seek(offset + headerSize))
                return std::nullopt;
            const QByteArray payload = file.read(payloadSize);
            if (payload.size() != payloadSize)
                return std::nullopt;
            return parseIsoMovieTracks(payload);
        }
        offset += qint64(size);
    }
    return std::nullopt;
}

namespace {
struct TopLevelBox {
    qint64 offset = 0, size = 0;
    QByteArray type;
};
std::optional<QVector<TopLevelBox>> topLevelBoxes(QFile &file) {
    QVector<TopLevelBox> boxes;
    const qint64 fileSize = file.size();
    qint64 offset = 0;
    while (offset + 8 <= fileSize) {
        if (!file.seek(offset))
            return std::nullopt;
        const QByteArray head = file.read(16);
        if (head.size() < 8)
            return std::nullopt;
        const auto *bytes = reinterpret_cast<const uchar *>(head.data());
        quint64 size = qFromBigEndian<quint32>(bytes);
        qint64 headerSize = 8;
        if (size == 1) {
            if (head.size() < 16)
                return std::nullopt;
            size = qFromBigEndian<quint64>(bytes + 8);
            headerSize = 16;
        } else if (size == 0) {
            size = quint64(fileSize - offset);
        }
        if (size < quint64(headerSize) || size > quint64(fileSize - offset))
            return std::nullopt;
        boxes.push_back({offset, qint64(size), head.sliced(4, 4)});
        offset += qint64(size);
    }
    return offset == fileSize ? std::optional(boxes) : std::nullopt;
}
// Adds `delta` to every chunk offset below `box`; false when a 32-bit
// offset would overflow or the structure is malformed.
bool shiftChunkOffsets(char *data, qint64 size, qint64 delta) {
    qint64 offset = 0;
    while (offset + 8 <= size) {
        auto *bytes = reinterpret_cast<uchar *>(data + offset);
        quint64 boxSize = qFromBigEndian<quint32>(bytes);
        qint64 header = 8;
        if (boxSize == 1) {
            if (offset + 16 > size)
                return false;
            boxSize = qFromBigEndian<quint64>(bytes + 8);
            header = 16;
        } else if (boxSize == 0) {
            boxSize = quint64(size - offset);
        }
        if (boxSize < quint64(header) || boxSize > quint64(size - offset))
            return false;
        const QByteArray type(data + offset + 4, 4);
        char *payload = data + offset + header;
        const qint64 payloadSize = qint64(boxSize) - header;
        if (type == "trak" || type == "mdia" || type == "minf" || type == "stbl") {
            if (!shiftChunkOffsets(payload, payloadSize, delta))
                return false;
        } else if (type == "stco" || type == "co64") {
            const bool wide = type == "co64";
            if (payloadSize < 8)
                return false;
            const quint32 count = qFromBigEndian<quint32>(payload + 4);
            const qint64 entry = wide ? 8 : 4;
            if (8 + qint64(count) * entry > payloadSize)
                return false;
            for (quint32 i = 0; i < count; ++i) {
                char *at = payload + 8 + i * entry;
                if (wide) {
                    qToBigEndian<quint64>(qFromBigEndian<quint64>(at) + quint64(delta), at);
                } else {
                    const quint64 shifted = quint64(qFromBigEndian<quint32>(at)) + quint64(delta);
                    if (shifted > std::numeric_limits<quint32>::max())
                        return false;
                    qToBigEndian<quint32>(quint32(shifted), at);
                }
            }
        }
        offset += qint64(boxSize);
    }
    return offset == size;
}
} // namespace

bool relocateIsoMovieHeader(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error("无法读取输出文件");
    const auto boxes = topLevelBoxes(file);
    if (!boxes)
        return false;
    const auto find = [&](const char *type) {
        return std::find_if(boxes->cbegin(), boxes->cend(),
                            [&](const TopLevelBox &box) { return box.type == type; });
    };
    const auto moov = find("moov"), mdat = find("mdat");
    if (moov == boxes->cend() || mdat == boxes->cend() || moov < mdat)
        return false;
    if (moov->size < 8 || moov->size > maximumMovieBox)
        return false;
    if (!file.seek(moov->offset))
        throw std::runtime_error("无法定位影片头");
    QByteArray header = file.read(moov->size);
    if (header.size() != moov->size)
        throw std::runtime_error("无法读取影片头");
    const qint64 headerSize = qFromBigEndian<quint32>(header.constData()) == 1 ? 16 : 8;
    if (header.size() < headerSize)
        return false;
    if (!shiftChunkOffsets(header.data() + headerSize, moov->size - headerSize, moov->size))
        return false;

    const QFileInfo fi(path);
    const QString relocated = QDir(fi.absolutePath()).filePath(
        QStringLiteral(".dogsc-faststart-%1.tmp")
            .arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(12)));
    QFile output(relocated);
    if (!output.open(QIODevice::WriteOnly | QIODevice::Truncate))
        throw std::runtime_error("无法创建重排文件");
    const auto copy = [&](qint64 from, qint64 to) {
        constexpr qint64 chunk = 4 << 20;
        if (!file.seek(from))
            throw std::runtime_error("无法定位输入文件");
        for (qint64 at = from; at < to;) {
            const QByteArray bytes = file.read(std::min(chunk, to - at));
            if (bytes.isEmpty() || output.write(bytes) != bytes.size())
                throw std::runtime_error("写入重排文件失败");
            at += bytes.size();
        }
    };
    try {
        copy(0, mdat->offset);
        if (output.write(header) != header.size())
            throw std::runtime_error("写入重排文件失败");
        copy(mdat->offset, moov->offset);
        copy(moov->offset + moov->size, file.size());
        if (!output.flush() || output.error() != QFileDevice::NoError)
            throw std::runtime_error("写入重排文件失败");
    } catch (...) {
        output.close();
        QFile::remove(relocated);
        throw;
    }
    output.close();
    file.close();
#ifdef Q_OS_WIN
    const auto fromW = QDir::toNativeSeparators(relocated).toStdWString();
    const auto toW = QDir::toNativeSeparators(path).toStdWString();
    bool replaced = false;
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (MoveFileExW(fromW.c_str(), toW.c_str(),
                        MOVEFILE_WRITE_THROUGH | MOVEFILE_REPLACE_EXISTING)) {
            replaced = true;
            break;
        }
        const DWORD err = GetLastError();
        if (err != ERROR_SHARING_VIOLATION && err != ERROR_ACCESS_DENIED &&
            err != ERROR_LOCK_VIOLATION)
            break;
        Sleep(25u * static_cast<DWORD>(attempt + 1));
    }
    if (!replaced) {
        QFile::remove(relocated);
        throw std::runtime_error("无法替换为重排文件");
    }
#else
    if (!QFile::remove(path) || !QFile::rename(relocated, path)) {
        QFile::remove(relocated);
        throw std::runtime_error("无法替换为重排文件");
    }
#endif
    return true;
}
} // namespace dogsc
