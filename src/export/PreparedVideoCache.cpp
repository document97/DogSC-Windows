#include "export/PreparedVideoCache.h"
#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QUuid>
#include <algorithm>
#include <cmath>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace dogsc {
namespace {
constexpr quint32 kSpanMagic = 0x4E505344u; // "DSPN"
constexpr quint32 kSpanVersion = 1u;

bool overlapsSpan(double itemStart, double itemEnd, double spanStart, double spanEnd) {
    constexpr double kMargin = 0.1;
    return itemEnd > (spanStart - kMargin) && itemStart < (spanEnd + kMargin);
}

void touchFileMtime(const QString &path) {
    // Avoid opening cached files ReadWrite on cache hits (which takes a write-share lock
    // on Windows and fails on read-only cache entries).
    Q_UNUSED(path);
}
} // namespace

QVector<PreparedVideoSpan> PreparedVideoSpan::split(double duration, int fps, int startingAt) {
    QVector<PreparedVideoSpan> spans;
    if (!std::isfinite(duration) || duration <= 0.0 || fps <= 0)
        return spans;
    const int totalFrames = std::max(1, int(std::llround(duration * double(fps))));
    if (startingAt < 0 || startingAt > totalFrames)
        return spans;
    const int step = fps * 10;
    int first = startingAt;
    while (first < totalFrames) {
        // Fold tiny < 1s tails into the previous span (exact upstream rule).
        const int last = (totalFrames - first < step + fps) ? totalFrames : (first + step);
        const int count = last - first;
        const double spanStart = double(first) / double(fps);
        const double spanEnd = (last == totalFrames) ? duration : (double(last) / double(fps));
        const double spanDuration = std::min(spanEnd - spanStart, double(count) / double(fps));
        spans.push_back(PreparedVideoSpan{spanStart, std::max(spanDuration, 0.0), first, count});
        first = last;
    }
    return spans;
}

QString PreparedVideoCache::defaultCacheDirectory() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    return QDir(base.isEmpty() ? QDir::tempPath() : base).filePath(QStringLiteral("DogSC/cache/export"));
}

QString PreparedVideoCache::projectTagForPackage(const QString &packagePath) {
    const QString cleaned = QDir::cleanPath(packagePath.trimmed());
    if (cleaned.isEmpty())
        return {};
    const QByteArray digest = QCryptographicHash::hash(cleaned.toLower().toUtf8(),
                                                       QCryptographicHash::Sha256);
    return QString::fromLatin1(digest.toHex().left(16));
}

QString PreparedVideoCache::computeMotionFrameFingerprint(const QString &htmlSource, int width,
                                                          int height, double localTimeSeconds,
                                                          double playbackRate) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    auto addField = [&hash](const QString &s) {
        const QByteArray utf8 = s.toUtf8();
        hash.addData(utf8);
        hash.addData(QByteArrayView("\0", 1));
    };
    const qint64 quantizedFrame = std::llround(
        (std::isfinite(localTimeSeconds) ? std::max(0.0, localTimeSeconds) : 0.0) * 60.0);
    const double safeRate =
        (std::isfinite(playbackRate) && playbackRate > 0.0) ? playbackRate : 1.0;
    addField(QStringLiteral("dogsc-motion-frame-v1"));
    addField(htmlSource);
    addField(QString::number(width));
    addField(QString::number(height));
    addField(QString::number(quantizedFrame));
    addField(QString::number(safeRate, 'f', 3));
    return QString::fromLatin1(hash.result().toHex());
}

QString PreparedVideoCache::computeFingerprint(const ExportFingerprintInput &input) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    auto addField = [&hash](const QString &s) {
        const QByteArray utf8 = s.toUtf8();
        hash.addData(utf8);
        hash.addData(QByteArrayView("\0", 1));
    };
    addField(QStringLiteral("dogsc-export-cache-v1"));
    addField(QDir::cleanPath(input.sourcePath));
    addField(QString::number(input.sourceSize));
    addField(QString::number(input.sourceMtimeMs));
    addField(QString::number(input.trimStart, 'f', 4));
    addField(QString::number(input.trimEnd, 'f', 4));
    addField(input.codec.toLower());
    addField(QString::number(input.width));
    addField(QString::number(input.height));
    addField(QString::number(input.fps));
    addField(input.quality.toLower());
    addField(input.timelineDigest);
    return QString::fromLatin1(hash.result().toHex());
}

QString PreparedVideoCache::computeSpanFingerprint(const SpanFingerprintInput &input) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    auto addField = [&hash](const QString &s) {
        const QByteArray utf8 = s.toUtf8();
        hash.addData(utf8);
        hash.addData(QByteArrayView("\0", 1));
    };
    addField(QStringLiteral("dogsc-span-cache-v1"));
    addField(QDir::cleanPath(input.sourcePath));
    addField(QString::number(input.sourceSize));
    addField(QString::number(input.sourceMtimeMs));
    addField(QDir::cleanPath(input.cameraPath));
    addField(QString::number(input.cameraSize));
    addField(QString::number(input.cameraMtimeMs));
    addField(QString::number(input.span.firstFrame));
    addField(QString::number(input.span.frameCount));
    addField(QString::number(input.span.start, 'f', 4));
    addField(QString::number(input.span.duration, 'f', 4));
    addField(QString::number(input.width));
    addField(QString::number(input.height));
    addField(QString::number(input.fps));
    addField(input.codec.toLower());
    addField(input.quality.toLower());
    addField(input.spanSceneDigest);
    return QString::fromLatin1(hash.result().toHex());
}

QString PreparedVideoCache::computeProjectSpanDigest(const RecorderProject &project,
                                                     const PreparedVideoSpan &span) {
    RecorderProject sliced = project;
    const double sStart = span.start;
    const double sEnd = span.end();

    auto filterVec = [&](auto &vec, auto startFn, auto endFn) {
        typename std::decay_t<decltype(vec)> kept;
        kept.reserve(vec.size());
        for (const auto &item : vec) {
            if (overlapsSpan(startFn(item), endFn(item), sStart, sEnd))
                kept.push_back(item);
        }
        vec = std::move(kept);
    };

    filterVec(sliced.timeline.zoomClips,
              [](const ZoomClip &c) { return c.startTime; },
              [](const ZoomClip &c) { return c.effectEndTime(); });
    filterVec(sliced.timeline.screenMotionClips,
              [](const ScreenMotionClip &c) { return c.timing.startTime; },
              [](const ScreenMotionClip &c) { return c.timing.effectEndTime(); });
    filterVec(sliced.timeline.cameraMotionClips,
              [](const CameraMotionClip &c) { return c.timing.startTime; },
              [](const CameraMotionClip &c) { return c.timing.effectEndTime(); });
    filterVec(sliced.timeline.mosaicClips,
              [](const MosaicClip &c) { return c.timing.startTime; },
              [](const MosaicClip &c) { return c.timing.endTime(); });
    filterVec(sliced.timeline.stickerClips,
              [](const StickerClip &c) { return c.timing.startTime; },
              [](const StickerClip &c) { return c.timing.endTime(); });
    filterVec(sliced.timeline.videoClips,
              [](const VideoClip &c) { return c.timing.startTime; },
              [](const VideoClip &c) { return c.timing.endTime(); });
    filterVec(sliced.timeline.subtitleCues,
              [](const SubtitleCue &c) { return c.timing.startTime; },
              [](const SubtitleCue &c) { return c.timing.endTime(); });
    filterVec(sliced.timeline.animationClips,
              [](const AnimationClip &c) { return c.timing.startTime; },
              [](const AnimationClip &c) { return c.timing.endTime(); });
    filterVec(sliced.timeline.screenEffectClips,
              [](const ScreenEffectClip &c) { return c.startTime; },
              [](const ScreenEffectClip &c) { return c.endTime(); });

    // Non-visual metadata does not change video frames.
    sliced.timeline.audioClips.clear();
    sliced.timeline.trackLocks = TimelineTrackLocks{};
    sliced.timeline.mediaFolders.clear();
    sliced.timeline.mediaAssets.clear();

    const QByteArray compactJson = QJsonDocument(sliced.encode()).toJson(QJsonDocument::Compact);
    return QString::fromLatin1(QCryptographicHash::hash(compactJson, QCryptographicHash::Sha256).toHex());
}

QString PreparedVideoCache::formatByteSize(qint64 bytes) {
    if (bytes <= 0)
        return QStringLiteral("0 B");
    const double b = double(bytes);
    if (b < 1024.0)
        return QStringLiteral("%1 B").arg(bytes);
    if (b < 1024.0 * 1024.0)
        return QStringLiteral("%1 KB").arg(b / 1024.0, 0, 'f', 1);
    if (b < 1024.0 * 1024.0 * 1024.0)
        return QStringLiteral("%1 MB").arg(b / (1024.0 * 1024.0), 0, 'f', 1);
    return QStringLiteral("%1 GB").arg(b / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
}

PreparedVideoCache::PreparedVideoCache(const QString &rootDir)
    : m_rootDir(rootDir.isEmpty() ? defaultCacheDirectory() : rootDir) {}

QString PreparedVideoCache::entryPathFor(const QString &fingerprint, const QString &ext) const {
    return QDir(m_rootDir).filePath(fingerprint + QLatin1Char('.') + ext);
}

QString PreparedVideoCache::spansDirectory() const {
    return QDir(m_rootDir).filePath(QStringLiteral("spans"));
}

QString PreparedVideoCache::motionDirectory() const {
    return QDir(m_rootDir).filePath(QStringLiteral("motion"));
}

QString PreparedVideoCache::spanEntryPathFor(const QString &spanFingerprint) const {
    return QDir(spansDirectory()).filePath(spanFingerprint + QStringLiteral(".dspan"));
}

QString PreparedVideoCache::motionEntryPathFor(const QString &motionFingerprint) const {
    return QDir(motionDirectory()).filePath(motionFingerprint + QStringLiteral(".dmotion"));
}

QString PreparedVideoCache::metaPathFor(const QString &entryPath) {
    return entryPath + QStringLiteral(".meta");
}

void PreparedVideoCache::writeProjectMeta(const QString &entryPath, const QString &projectTag) {
    if (entryPath.isEmpty() || projectTag.trimmed().isEmpty())
        return;
    const QByteArray bytes = projectTag.trimmed().toUtf8();
    QSaveFile f(metaPathFor(entryPath));
    f.setDirectWriteFallback(false);
    if (f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size())
        f.commit();
    else
        f.cancelWriting();
}

QString PreparedVideoCache::readProjectMeta(const QString &entryPath) {
    QFile f(metaPathFor(entryPath));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}

bool PreparedVideoCache::removeEntryWithMeta(const QString &entryPath) {
    QFile::remove(metaPathFor(entryPath));
    return QFile::remove(entryPath);
}

bool PreparedVideoCache::hasSpan(const QString &spanFingerprint) const {
    if (spanFingerprint.isEmpty())
        return false;
    const QFileInfo fi(spanEntryPathFor(spanFingerprint));
    return fi.exists() && fi.isFile() && fi.size() > 0;
}

std::optional<QString> PreparedVideoCache::lookup(const QString &fingerprint) const {
    if (fingerprint.isEmpty())
        return std::nullopt;
    const QString path = entryPathFor(fingerprint);
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile() || fi.size() <= 0)
        return std::nullopt;
    touchFileMtime(path);
    return path;
}

QString PreparedVideoCache::store(const QString &fingerprint, const QString &sourceFilePath,
                                  qint64 maxBytes, const QString &projectTag) {
    if (fingerprint.isEmpty() || sourceFilePath.isEmpty())
        return {};
    const QFileInfo srcInfo(sourceFilePath);
    if (!srcInfo.exists() || !srcInfo.isFile() || srcInfo.size() <= 0)
        return {};
    QDir().mkpath(m_rootDir);
    const QString targetPath = entryPathFor(fingerprint);
    const QString tempPath = QDir(m_rootDir).filePath(
        QStringLiteral(".cache-%1.tmp")
            .arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(12)));
    if (!QFile::copy(sourceFilePath, tempPath)) {
        QFile::remove(tempPath);
        return {};
    }
#ifdef Q_OS_WIN
    const auto fromW = QDir::toNativeSeparators(tempPath).toStdWString();
    const auto toW = QDir::toNativeSeparators(targetPath).toStdWString();
    bool promoted = false;
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (MoveFileExW(fromW.c_str(), toW.c_str(),
                        MOVEFILE_WRITE_THROUGH | MOVEFILE_REPLACE_EXISTING)) {
            promoted = true;
            break;
        }
        const DWORD err = GetLastError();
        if (err != ERROR_SHARING_VIOLATION && err != ERROR_ACCESS_DENIED &&
            err != ERROR_LOCK_VIOLATION)
            break;
        Sleep(25u * static_cast<DWORD>(attempt + 1));
    }
    if (!promoted) {
        QFile::remove(tempPath);
        return {};
    }
#else
    QFile::remove(targetPath);
    if (!QFile::rename(tempPath, targetPath)) {
        QFile::remove(tempPath);
        return {};
    }
#endif
    writeProjectMeta(targetPath, projectTag);
    if (maxBytes > 0)
        pruneToLimit(maxBytes);
    return targetPath;
}

bool PreparedVideoCache::storeSpanFrames(const QString &spanFingerprint, int width, int height,
                                         int fps, const QVector<QByteArray> &nv12Frames,
                                         qint64 maxBytes, const QString &projectTag) {
    if (spanFingerprint.isEmpty() || width <= 0 || height <= 0 || fps <= 0 || nv12Frames.isEmpty())
        return false;
    QDir().mkpath(spansDirectory());
    const QString targetPath = spanEntryPathFor(spanFingerprint);
    QSaveFile out(targetPath);
    out.setDirectWriteFallback(false);
    if (!out.open(QIODevice::WriteOnly))
        return false;
    QDataStream ds(&out);
    ds.setVersion(QDataStream::Qt_6_5);
    ds << kSpanMagic << kSpanVersion << qint32(width) << qint32(height) << qint32(fps)
       << qint32(nv12Frames.size());
    for (const QByteArray &raw : nv12Frames) {
        const QByteArray compressed = qCompress(raw, 1);
        ds << compressed;
    }
    if (ds.status() != QDataStream::Ok || !out.commit()) {
        out.cancelWriting();
        return false;
    }
    writeProjectMeta(targetPath, projectTag);
    if (maxBytes > 0)
        pruneToLimit(maxBytes);
    return true;
}

bool PreparedVideoCache::hasMotionFrame(const QString &motionFingerprint) const {
    if (motionFingerprint.isEmpty())
        return false;
    const QFileInfo fi(motionEntryPathFor(motionFingerprint));
    return fi.exists() && fi.isFile() && fi.size() > 0;
}

bool PreparedVideoCache::storeMotionFrame(const QString &motionFingerprint, const QImage &argbFrame,
                                          qint64 maxBytes, const QString &projectTag) {
    if (motionFingerprint.isEmpty() || argbFrame.isNull())
        return false;
    QDir().mkpath(motionDirectory());
    const QString targetPath = motionEntryPathFor(motionFingerprint);
    QSaveFile out(targetPath);
    out.setDirectWriteFallback(false);
    if (!out.open(QIODevice::WriteOnly) || !argbFrame.save(&out, "PNG") || !out.commit()) {
        out.cancelWriting();
        return false;
    }
    writeProjectMeta(targetPath, projectTag);
    if (maxBytes > 0)
        pruneToLimit(maxBytes);
    return true;
}

std::optional<QImage> PreparedVideoCache::loadMotionFrame(const QString &motionFingerprint) const {
    if (motionFingerprint.isEmpty())
        return std::nullopt;
    const QString path = motionEntryPathFor(motionFingerprint);
    QImage img(path, "PNG");
    if (img.isNull())
        return std::nullopt;
    touchFileMtime(path);
    return img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

std::optional<QVector<QByteArray>> PreparedVideoCache::loadSpanFrames(const QString &spanFingerprint,
                                                                      int expectedWidth,
                                                                      int expectedHeight,
                                                                      int expectedFrameCount) const {
    if (spanFingerprint.isEmpty() || expectedWidth <= 0 || expectedHeight <= 0 ||
        expectedFrameCount <= 0)
        return std::nullopt;
    const QString path = spanEntryPathFor(spanFingerprint);
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly))
        return std::nullopt;
    QDataStream ds(&in);
    ds.setVersion(QDataStream::Qt_6_5);
    quint32 magic = 0, version = 0;
    qint32 w = 0, h = 0, fps = 0, count = 0;
    ds >> magic >> version >> w >> h >> fps >> count;
    if (ds.status() != QDataStream::Ok || magic != kSpanMagic || version != kSpanVersion ||
        w != expectedWidth || h != expectedHeight || count != expectedFrameCount)
        return std::nullopt;
    const qint64 expectedNv12 = qint64(expectedWidth) * qint64(expectedHeight) * 3 / 2;
    QVector<QByteArray> frames;
    frames.reserve(count);
    for (int i = 0; i < count; ++i) {
        QByteArray compressed;
        ds >> compressed;
        if (ds.status() != QDataStream::Ok || compressed.isEmpty())
            return std::nullopt;
        QByteArray raw = qUncompress(compressed);
        if (raw.size() != expectedNv12)
            return std::nullopt;
        frames.push_back(std::move(raw));
    }
    in.close();
    touchFileMtime(path);
    return frames;
}

QVector<QString> PreparedVideoCache::allCacheFilePaths() const {
    QVector<QString> out;
    const QDir root(m_rootDir);
    if (root.exists()) {
        for (const QFileInfo &fi :
             root.entryInfoList(QStringList{QStringLiteral("*.mp4")}, QDir::Files))
            out.push_back(fi.absoluteFilePath());
    }
    const QDir spans(spansDirectory());
    if (spans.exists()) {
        for (const QFileInfo &fi :
             spans.entryInfoList(QStringList{QStringLiteral("*.dspan")}, QDir::Files))
            out.push_back(fi.absoluteFilePath());
    }
    const QDir motion(motionDirectory());
    if (motion.exists()) {
        for (const QFileInfo &fi :
             motion.entryInfoList(QStringList{QStringLiteral("*.dmotion")}, QDir::Files))
            out.push_back(fi.absoluteFilePath());
    }
    return out;
}

qint64 PreparedVideoCache::otherProjectsBytes(const QString &keepProjectTag) const {
    const QString keep = keepProjectTag.trimmed();
    qint64 total = 0;
    for (const QString &p : allCacheFilePaths()) {
        const QString owner = readProjectMeta(p);
        if (keep.isEmpty() || owner != keep)
            total += QFileInfo(p).size();
    }
    return total;
}

qint64 PreparedVideoCache::clearOtherProjects(const QString &keepProjectTag) {
    const QString keep = keepProjectTag.trimmed();
    qint64 freed = 0;
    for (const QString &p : allCacheFilePaths()) {
        const QString owner = readProjectMeta(p);
        if (keep.isEmpty() || owner != keep) {
            const qint64 sz = QFileInfo(p).size();
            if (removeEntryWithMeta(p))
                freed += sz;
        }
    }
    return freed;
}

bool PreparedVideoCache::hasEnoughDiskSpace(qint64 minFreeBytes) const {
    QDir().mkpath(m_rootDir);
    const QStorageInfo storage(m_rootDir);
    if (!storage.isValid() || !storage.isReady())
        return true;
    const qint64 avail = storage.bytesAvailable();
    return avail < 0 || avail >= minFreeBytes;
}

int PreparedVideoCache::pruneToLimit(qint64 maxBytes) {
    if (maxBytes <= 0)
        return 0;
    const QVector<QString> paths = allCacheFilePaths();
    QFileInfoList entries;
    entries.reserve(paths.size());
    qint64 total = 0;
    for (const QString &p : paths) {
        const QFileInfo fi(p);
        entries.push_back(fi);
        total += fi.size();
    }
    if (total <= maxBytes)
        return 0;
    std::sort(entries.begin(), entries.end(), [](const QFileInfo &a, const QFileInfo &b) {
        return a.lastModified() < b.lastModified();
    });
    int removed = 0;
    for (const QFileInfo &fi : entries) {
        if (total <= maxBytes)
            break;
        if (removeEntryWithMeta(fi.absoluteFilePath())) {
            total -= fi.size();
            ++removed;
        }
    }
    return removed;
}

qint64 PreparedVideoCache::totalBytes() const {
    qint64 total = 0;
    for (const QString &p : allCacheFilePaths())
        total += QFileInfo(p).size();
    return total;
}

int PreparedVideoCache::entryCount() const {
    return int(allCacheFilePaths().size());
}

bool PreparedVideoCache::clear() {
    bool ok = true;
    for (const QString &p : allCacheFilePaths()) {
        if (!removeEntryWithMeta(p))
            ok = false;
    }
    return ok;
}

} // namespace dogsc
