#pragma once
#include <QByteArray>
#include <QString>
#include <functional>

class QNetworkAccessManager;

namespace dogsc {

class AgentMediaDownloader {
  public:
    enum class MediaKind { image, audio };

    struct DownloadResult {
        bool ok = false;
        QString localPath;
        QString relativePath;
        QString detectedExt;
        qint64 bytes = 0;
        QString error;
    };

    static constexpr qint64 kMaxDownloadBytes = 25 * 1024 * 1024; // 25 MB
    static constexpr int kDefaultTimeoutMs = 15000;

    // Validates magic bytes / header against expected media kind and returns canonical extension (or empty).
    static QString detectValidExtension(const QByteArray &data, MediaKind kind,
                                        const QString &hintFileName = {});

    // Downloads an http/https URL into <packageDir>/media/downloaded/ with size, timeout, and magic-byte guards.
    static DownloadResult downloadToPackage(const QString &urlString, const QString &packageDir,
                                            MediaKind kind, const QString &preferredName = {},
                                            int timeoutMs = kDefaultTimeoutMs);

    // Non-blocking variant using caller-owned QNetworkAccessManager (no nested QEventLoop).
    static void downloadToPackageAsync(QNetworkAccessManager *nam, const QString &urlString,
                                       const QString &packageDir, MediaKind kind,
                                       const QString &preferredName, int timeoutMs,
                                       std::function<void(DownloadResult)> onDone);
};

} // namespace dogsc
