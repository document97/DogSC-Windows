#pragma once
#include <QString>
#include <optional>

namespace dogsc {

struct ExportFingerprintInput {
    QString sourcePath;
    qint64 sourceSize = 0;
    qint64 sourceMtimeMs = 0;
    double trimStart = 0.0;
    double trimEnd = 0.0;
    QString codec;
    int width = 0;
    int height = 0;
    int fps = 0;
    QString quality;
    QString timelineDigest;
};

class PreparedVideoCache {
  public:
    static QString defaultCacheDirectory();
    static QString computeFingerprint(const ExportFingerprintInput &input);
    static QString formatByteSize(qint64 bytes);

    explicit PreparedVideoCache(const QString &rootDir = defaultCacheDirectory());

    QString rootDirectory() const { return m_rootDir; }

    // Returns cached file path on hit and updates mtime for LRU freshness.
    std::optional<QString> lookup(const QString &fingerprint) const;

    // Stores a copy of sourceFilePath under fingerprint atomically and prunes to maxBytes.
    QString store(const QString &fingerprint, const QString &sourceFilePath,
                  qint64 maxBytes = 2048LL * 1024 * 1024);

    // Evicts oldest-used cached entries until totalBytes() <= maxBytes. Returns number removed.
    int pruneToLimit(qint64 maxBytes);

    qint64 totalBytes() const;
    int entryCount() const;
    bool clear();

  private:
    QString entryPathFor(const QString &fingerprint, const QString &ext = QStringLiteral("mp4")) const;
    QString m_rootDir;
};

} // namespace dogsc
