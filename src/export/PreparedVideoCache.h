#pragma once
#include "core/RecorderProject.h"
#include <QByteArray>
#include <QString>
#include <QImage>
#include <QVector>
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

// Exact output-frame GOP span, ported from upstream PreparedVideoSpan.
struct PreparedVideoSpan {
    double start = 0.0;
    double duration = 0.0;
    int firstFrame = 0;
    int frameCount = 0;

    bool operator==(const PreparedVideoSpan &) const = default;
    double end() const { return start + duration; }

    // Splits [startingAt, totalFrames) into 10-second GOP spans (step = fps * 10),
    // folding any < 1 second tail into the preceding span.
    static QVector<PreparedVideoSpan> split(double duration, int fps, int startingAt = 0);
};

struct ExportSpanCacheStats {
    int totalSpans = 0;
    int cachedSpanHits = 0;
    int renderedSpanMisses = 0;
};

struct SpanFingerprintInput {
    QString sourcePath;
    qint64 sourceSize = 0;
    qint64 sourceMtimeMs = 0;
    QString cameraPath;
    qint64 cameraSize = 0;
    qint64 cameraMtimeMs = 0;
    PreparedVideoSpan span;
    int width = 0;
    int height = 0;
    int fps = 0;
    QString codec;
    QString quality;
    QString spanSceneDigest;
};

class PreparedVideoCache {
  public:
    static QString defaultCacheDirectory();
    static QString projectTagForPackage(const QString &packagePath);
    static QString computeFingerprint(const ExportFingerprintInput &input);
    static QString computeSpanFingerprint(const SpanFingerprintInput &input);
    static QString computeProjectSpanDigest(const RecorderProject &project,
                                            const PreparedVideoSpan &span);
    // Subtitle- & audio-independent HTML motion frame cache key.
    static QString computeMotionFrameFingerprint(const QString &htmlSource, int width, int height,
                                                 double localTimeSeconds, double playbackRate = 1.0);
    static QString formatByteSize(qint64 bytes);

    explicit PreparedVideoCache(const QString &rootDir = defaultCacheDirectory());

    QString rootDirectory() const { return m_rootDir; }

    // Whole-export MP4 cache (O(1) copy fast-path).
    std::optional<QString> lookup(const QString &fingerprint) const;
    QString store(const QString &fingerprint, const QString &sourceFilePath,
                  qint64 maxBytes = 2048LL * 1024 * 1024,
                  const QString &projectTag = QString());

    // Span-level compressed NV12 frame archive (<root>/spans/<fp>.dspan).
    QString spanEntryPathFor(const QString &spanFingerprint) const;
    bool hasSpan(const QString &spanFingerprint) const;
    bool storeSpanFrames(const QString &spanFingerprint, int width, int height, int fps,
                         const QVector<QByteArray> &nv12Frames,
                         qint64 maxBytes = 2048LL * 1024 * 1024,
                         const QString &projectTag = QString());
    std::optional<QVector<QByteArray>> loadSpanFrames(const QString &spanFingerprint,
                                                      int expectedWidth, int expectedHeight,
                                                      int expectedFrameCount) const;

    // Subtitle-independent HTML motion frame disk cache (<root>/motion/<fp>.dmotion).
    QString motionEntryPathFor(const QString &motionFingerprint) const;
    bool hasMotionFrame(const QString &motionFingerprint) const;
    bool storeMotionFrame(const QString &motionFingerprint, const QImage &argbFrame,
                          qint64 maxBytes = 2048LL * 1024 * 1024,
                          const QString &projectTag = QString());
    std::optional<QImage> loadMotionFrame(const QString &motionFingerprint) const;

    // Per-project selective pruning ("清理其他项目") & cancel-retention disk guard.
    qint64 otherProjectsBytes(const QString &keepProjectTag) const;
    qint64 clearOtherProjects(const QString &keepProjectTag);
    bool hasEnoughDiskSpace(qint64 minFreeBytes = 1024LL * 1024 * 1024) const;

    // Evicts oldest-used cached entries (MP4, span, motion) until totalBytes() <= maxBytes.
    int pruneToLimit(qint64 maxBytes);

    qint64 totalBytes() const;
    int entryCount() const;
    bool clear();

  private:
    QString entryPathFor(const QString &fingerprint, const QString &ext = QStringLiteral("mp4")) const;
    QString spansDirectory() const;
    QString motionDirectory() const;
    static QString metaPathFor(const QString &entryPath);
    static void writeProjectMeta(const QString &entryPath, const QString &projectTag);
    static QString readProjectMeta(const QString &entryPath);
    static bool removeEntryWithMeta(const QString &entryPath);
    QVector<QString> allCacheFilePaths() const;
    QString m_rootDir;
};

} // namespace dogsc
