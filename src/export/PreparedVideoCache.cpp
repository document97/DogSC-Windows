#include "PreparedVideoCache.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <vector>

namespace dogsc {
namespace {

QString sanitizeFingerprint(const QString &fp) {
    QString clean = fp.trimmed().toLower();
    clean.remove(QRegularExpression(QStringLiteral("[^a-f0-9_-]")));
    return clean.left(64);
}

} // namespace

QString PreparedVideoCache::defaultCacheDirectory() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    if (base.isEmpty())
        base = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    return QDir(base).filePath(QStringLiteral("DogSC/cache/export"));
}

QString PreparedVideoCache::computeFingerprint(const ExportFingerprintInput &in) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    auto feed = [&](const QString &key, const QString &val) {
        hash.addData(key.toUtf8());
        hash.addData("=");
        hash.addData(val.toUtf8());
        hash.addData("\n");
    };
    feed(QStringLiteral("src"), QDir::fromNativeSeparators(in.sourcePath.trimmed()));
    feed(QStringLiteral("size"), QString::number(in.sourceSize));
    feed(QStringLiteral("mtime"), QString::number(in.sourceMtimeMs));
    feed(QStringLiteral("trimStart"), QString::number(in.trimStart, 'f', 4));
    feed(QStringLiteral("trimEnd"), QString::number(in.trimEnd, 'f', 4));
    feed(QStringLiteral("codec"), in.codec.trimmed().toLower());
    feed(QStringLiteral("width"), QString::number(in.width));
    feed(QStringLiteral("height"), QString::number(in.height));
    feed(QStringLiteral("fps"), QString::number(in.fps));
    feed(QStringLiteral("quality"), in.quality.trimmed().toLower());
    feed(QStringLiteral("timeline"), in.timelineDigest);
    return QString::fromLatin1(hash.result().toHex());
}

QString PreparedVideoCache::formatByteSize(qint64 bytes) {
    const double b = static_cast<double>(std::max<qint64>(0, bytes));
    if (b < 1024.0)
        return QStringLiteral("%1 B").arg(static_cast<qint64>(b));
    if (b < 1024.0 * 1024.0)
        return QStringLiteral("%1 KB").arg(b / 1024.0, 0, 'f', 1);
    if (b < 1024.0 * 1024.0 * 1024.0)
        return QStringLiteral("%1 MB").arg(b / (1024.0 * 1024.0), 0, 'f', 1);
    return QStringLiteral("%1 GB").arg(b / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
}

PreparedVideoCache::PreparedVideoCache(const QString &rootDir)
    : m_rootDir(rootDir.trimmed().isEmpty() ? defaultCacheDirectory() : rootDir.trimmed()) {}

QString PreparedVideoCache::entryPathFor(const QString &fingerprint, const QString &ext) const {
    const QString clean = sanitizeFingerprint(fingerprint);
    if (clean.isEmpty())
        return {};
    const QString safeExt = ext.trimmed().isEmpty() ? QStringLiteral("mp4") : ext.trimmed().toLower();
    return QDir(m_rootDir).filePath(clean + QLatin1Char('.') + safeExt);
}

std::optional<QString> PreparedVideoCache::lookup(const QString &fingerprint) const {
    const QString clean = sanitizeFingerprint(fingerprint);
    if (clean.isEmpty())
        return std::nullopt;
    const QDir dir(m_rootDir);
    if (!dir.exists())
        return std::nullopt;

    const QFileInfoList matches = dir.entryInfoList(
        QStringList{clean + QStringLiteral(".*")}, QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo &fi : matches) {
        if (fi.suffix().compare(QLatin1String("tmp"), Qt::CaseInsensitive) == 0)
            continue;
        if (fi.size() <= 0)
            continue;
        // Touch mtime for LRU freshness.
        QFile f(fi.absoluteFilePath());
        if (f.open(QIODevice::ReadWrite | QIODevice::ExistingOnly)) {
            f.setFileTime(QDateTime::currentDateTimeUtc(), QFileDevice::FileModificationTime);
            f.close();
        }
        return fi.absoluteFilePath();
    }
    return std::nullopt;
}

QString PreparedVideoCache::store(const QString &fingerprint, const QString &sourceFilePath,
                                  qint64 maxBytes) {
    const QString clean = sanitizeFingerprint(fingerprint);
    const QFileInfo srcInfo(sourceFilePath);
    if (clean.isEmpty() || !srcInfo.exists() || !srcInfo.isFile() || srcInfo.size() <= 0)
        return {};

    if (!QDir().mkpath(m_rootDir))
        return {};

    const QString ext = srcInfo.suffix().isEmpty() ? QStringLiteral("mp4") : srcInfo.suffix().toLower();
    const QString targetPath = entryPathFor(clean, ext);
    const QString tempPath =
        QDir(m_rootDir).filePath(clean + QLatin1Char('_') +
                                 QUuid::createUuid().toString(QUuid::WithoutBraces).left(8) +
                                 QStringLiteral(".tmp"));

    if (!QFile::copy(sourceFilePath, tempPath))
        return {};

    if (QFile::exists(targetPath))
        QFile::remove(targetPath);
    if (!QFile::rename(tempPath, targetPath)) {
        QFile::remove(tempPath);
        return {};
    }

    QFile f(targetPath);
    if (f.open(QIODevice::ReadWrite | QIODevice::ExistingOnly)) {
        f.setFileTime(QDateTime::currentDateTimeUtc(), QFileDevice::FileModificationTime);
        f.close();
    }

    if (maxBytes > 0)
        pruneToLimit(maxBytes);
    return QFileInfo::exists(targetPath) ? targetPath : QString{};
}

int PreparedVideoCache::pruneToLimit(qint64 maxBytes) {
    const QDir dir(m_rootDir);
    if (!dir.exists())
        return 0;

    const qint64 budget = std::max<qint64>(0, maxBytes);
    struct CacheItem {
        QString path;
        qint64 size = 0;
        qint64 mtimeMs = 0;
    };
    std::vector<CacheItem> items;
    qint64 total = 0;
    for (const QFileInfo &fi : dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot)) {
        if (fi.suffix().compare(QLatin1String("tmp"), Qt::CaseInsensitive) == 0) {
            QFile::remove(fi.absoluteFilePath());
            continue;
        }
        items.push_back(CacheItem{fi.absoluteFilePath(), fi.size(), fi.lastModified().toMSecsSinceEpoch()});
        total += fi.size();
    }
    if (total <= budget)
        return 0;

    // Sort oldest-used first (LRU).
    std::sort(items.begin(), items.end(), [](const CacheItem &a, const CacheItem &b) {
        if (a.mtimeMs != b.mtimeMs)
            return a.mtimeMs < b.mtimeMs;
        return a.path < b.path;
    });

    int removed = 0;
    for (const auto &it : items) {
        if (total <= budget)
            break;
        if (QFile::remove(it.path)) {
            total -= it.size;
            ++removed;
        }
    }
    return removed;
}

qint64 PreparedVideoCache::totalBytes() const {
    const QDir dir(m_rootDir);
    if (!dir.exists())
        return 0;
    qint64 total = 0;
    for (const QFileInfo &fi : dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot)) {
        if (fi.suffix().compare(QLatin1String("tmp"), Qt::CaseInsensitive) != 0)
            total += fi.size();
    }
    return total;
}

int PreparedVideoCache::entryCount() const {
    const QDir dir(m_rootDir);
    if (!dir.exists())
        return 0;
    int count = 0;
    for (const QFileInfo &fi : dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot)) {
        if (fi.suffix().compare(QLatin1String("tmp"), Qt::CaseInsensitive) != 0)
            ++count;
    }
    return count;
}

bool PreparedVideoCache::clear() {
    const QDir dir(m_rootDir);
    if (!dir.exists())
        return true;
    bool allOk = true;
    for (const QFileInfo &fi : dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot)) {
        if (!QFile::remove(fi.absoluteFilePath()))
            allOk = false;
    }
    return allOk;
}

} // namespace dogsc
