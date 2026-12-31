#include "AgentMediaDownloader.h"
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <algorithm>
#include <memory>

namespace dogsc {
namespace {

QString sanitizeBaseName(const QString &raw) {
    QString base = QFileInfo(raw).completeBaseName().trimmed();
    base.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_\\-\\u4E00-\\u9FFF]+")),
                 QStringLiteral("_"));
    base = base.left(48);
    if (base.isEmpty())
        base = QStringLiteral("media_") +
               QUuid::createUuid().toString(QUuid::WithoutBraces).left(8).toLower();
    return base;
}

QByteArray userAgentHeader() {
    return QByteArray("DogSC-Windows/") + QByteArray(DOGSC_VERSION);
}

AgentMediaDownloader::DownloadResult finalizeDownload(const QByteArray &buffer, bool timedOut,
                                                      bool abortedForSize,
                                                      QNetworkReply::NetworkError netErr,
                                                      const QString &netErrStr, int httpStatus,
                                                      const QUrl &url, const QString &packageDir,
                                                      AgentMediaDownloader::MediaKind kind,
                                                      const QString &preferredName, int timeoutMs) {
    AgentMediaDownloader::DownloadResult res;
    if (timedOut) {
        res.error = QStringLiteral("下载超时（超过 %1 秒）").arg(std::max(1, timeoutMs / 1000));
        return res;
    }
    if (abortedForSize) {
        res.error = QStringLiteral("文件超过 25 MB 安全上限");
        return res;
    }
    if (netErr != QNetworkReply::NoError || (httpStatus >= 400 && httpStatus > 0)) {
        res.error = QStringLiteral("下载失败 (HTTP %1): %2").arg(httpStatus).arg(netErrStr);
        return res;
    }

    const QString hintName =
        !preferredName.trimmed().isEmpty() ? preferredName.trimmed() : url.fileName();
    const QString ext = AgentMediaDownloader::detectValidExtension(buffer, kind, hintName);
    if (ext.isEmpty()) {
        res.error = (kind == AgentMediaDownloader::MediaKind::image)
                        ? QStringLiteral("下载内容未通过图片格式校验（支持 PNG/JPG/WEBP/GIF/SVG）")
                        : QStringLiteral("下载内容未通过音频格式校验（支持 WAV/MP3/M4A/OGG/FLAC）");
        return res;
    }

    const QString relDir = QStringLiteral("media/downloaded");
    const QString absDir = QDir(packageDir).filePath(relDir);
    if (!QDir().mkpath(absDir)) {
        res.error = QStringLiteral("无法创建下载目录");
        return res;
    }

    const QString uniqueBase =
        sanitizeBaseName(hintName) + QLatin1Char('_') +
        QUuid::createUuid().toString(QUuid::WithoutBraces).left(6).toLower();
    const QString fileName = uniqueBase + QLatin1Char('.') + ext;
    const QString absPath = QDir(absDir).filePath(fileName);

    QSaveFile out(absPath);
    out.setDirectWriteFallback(false);
    if (!out.open(QIODevice::WriteOnly) || out.write(buffer) != buffer.size() || !out.commit()) {
        res.error = QStringLiteral("写入本地文件失败：%1").arg(out.errorString());
        return res;
    }

    res.ok = true;
    res.localPath = absPath;
    res.relativePath = relDir + QLatin1Char('/') + fileName;
    res.detectedExt = ext;
    res.bytes = buffer.size();
    return res;
}

} // namespace

QString AgentMediaDownloader::detectValidExtension(const QByteArray &data, MediaKind kind,
                                                   const QString &hintFileName) {
    if (data.size() < 4)
        return {};
    const auto *b = reinterpret_cast<const unsigned char *>(data.constData());

    if (kind == MediaKind::image) {
        // PNG: 89 50 4E 47 0D 0A 1A 0A
        if (data.size() >= 8 && b[0] == 0x89 && b[1] == 0x50 && b[2] == 0x4E && b[3] == 0x47)
            return QStringLiteral("png");
        // JPEG: FF D8 FF
        if (b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF)
            return QStringLiteral("jpg");
        // GIF: GIF87a / GIF89a
        if (data.startsWith("GIF87a") || data.startsWith("GIF89a"))
            return QStringLiteral("gif");
        // WEBP: RIFF....WEBP
        if (data.size() >= 12 && data.startsWith("RIFF") && data.mid(8, 4) == "WEBP")
            return QStringLiteral("webp");
        // SVG: text XML containing <svg
        const QByteArray head = data.left(512).trimmed().toLower();
        if (head.contains("<svg"))
            return QStringLiteral("svg");
        return {};
    }

    // Audio
    // WAV: RIFF....WAVE
    if (data.size() >= 12 && data.startsWith("RIFF") && data.mid(8, 4) == "WAVE")
        return QStringLiteral("wav");
    // MP3: ID3 or MPEG frame sync FF FB / FF F3 / FF F2
    if (data.startsWith("ID3") ||
        (b[0] == 0xFF && (b[1] == 0xFB || b[1] == 0xF3 || b[1] == 0xF2 || b[1] == 0xFA)))
        return QStringLiteral("mp3");
    // OGG: OggS
    if (data.startsWith("OggS"))
        return QStringLiteral("ogg");
    // FLAC: fLaC
    if (data.startsWith("fLaC"))
        return QStringLiteral("flac");
    // M4A / MP4 audio: ....ftyp
    if (data.size() >= 12 && data.mid(4, 4) == "ftyp")
        return QStringLiteral("m4a");

    const QString hintExt = QFileInfo(hintFileName).suffix().toLower();
    if (hintExt == QLatin1String("mp3") || hintExt == QLatin1String("wav") ||
        hintExt == QLatin1String("m4a") || hintExt == QLatin1String("ogg") ||
        hintExt == QLatin1String("flac")) {
        // Reject obvious HTML error pages masquerading as audio.
        const QByteArray head = data.left(128).trimmed().toLower();
        if (!head.startsWith("<!doctype") && !head.startsWith("<html"))
            return hintExt;
    }
    return {};
}

AgentMediaDownloader::DownloadResult AgentMediaDownloader::downloadToPackage(
    const QString &urlString, const QString &packageDir, MediaKind kind,
    const QString &preferredName, int timeoutMs) {
    DownloadResult res;
    const QUrl url(urlString.trimmed());
    const QString scheme = url.scheme().toLower();
    if (!url.isValid() || (scheme != QLatin1String("http") && scheme != QLatin1String("https"))) {
        res.error = QStringLiteral("仅允许 http/https 链接");
        return res;
    }
    if (packageDir.trimmed().isEmpty()) {
        res.error = QStringLiteral("未提供有效工程目录");
        return res;
    }

    QNetworkAccessManager nam;
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", userAgentHeader());

    QNetworkReply *reply = nam.get(req);
    QByteArray buffer;
    bool abortedForSize = false;
    bool timedOut = false;

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);

    QObject::connect(reply, &QNetworkReply::readyRead, &loop, [&] {
        const QByteArray chunk = reply->readAll();
        if (buffer.size() + chunk.size() > kMaxDownloadBytes) {
            abortedForSize = true;
            reply->abort();
            return;
        }
        buffer.append(chunk);
    });
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
        timedOut = true;
        reply->abort();
        loop.quit();
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);

    timer.start(std::clamp(timeoutMs, 1000, 60000));
    loop.exec();
    timer.stop();

    if (!abortedForSize && !timedOut) {
        const QByteArray tail = reply->readAll();
        if (buffer.size() + tail.size() > kMaxDownloadBytes)
            abortedForSize = true;
        else
            buffer.append(tail);
    }

    const auto netErr = reply->error();
    const QString netErrStr = reply->errorString();
    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    reply->deleteLater();

    return finalizeDownload(buffer, timedOut, abortedForSize, netErr, netErrStr, httpStatus, url,
                            packageDir, kind, preferredName, timeoutMs);
}

void AgentMediaDownloader::downloadToPackageAsync(QNetworkAccessManager *nam,
                                                  const QString &urlString,
                                                  const QString &packageDir, MediaKind kind,
                                                  const QString &preferredName, int timeoutMs,
                                                  std::function<void(DownloadResult)> onDone) {
    auto finishImmediate = [&](const QString &err) {
        DownloadResult res;
        res.error = err;
        if (onDone)
            onDone(std::move(res));
    };
    if (!nam) {
        finishImmediate(QStringLiteral("网络管理器不可用"));
        return;
    }
    const QUrl url(urlString.trimmed());
    const QString scheme = url.scheme().toLower();
    if (!url.isValid() || (scheme != QLatin1String("http") && scheme != QLatin1String("https"))) {
        finishImmediate(QStringLiteral("仅允许 http/https 链接"));
        return;
    }
    if (packageDir.trimmed().isEmpty()) {
        finishImmediate(QStringLiteral("未提供有效工程目录"));
        return;
    }

    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", userAgentHeader());

    QNetworkReply *reply = nam->get(req);
    QPointer<QNetworkReply> weakReply(reply);
    auto *timer = new QTimer(reply);
    timer->setSingleShot(true);

    struct AsyncState {
        QByteArray buffer;
        bool abortedForSize = false;
        bool timedOut = false;
        bool completed = false;
        std::function<void(DownloadResult)> onDone;
    };
    auto state = std::make_shared<AsyncState>();
    state->onDone = std::move(onDone);

    const int clampedTimeout = std::clamp(timeoutMs, 1000, 60000);

    auto complete = [state, weakReply, timer, url, packageDir, kind, preferredName,
                     clampedTimeout]() {
        if (state->completed)
            return;
        state->completed = true;
        if (timer)
            timer->stop();
        QNetworkReply::NetworkError netErr = QNetworkReply::UnknownNetworkError;
        QString netErrStr;
        int httpStatus = 0;
        if (weakReply) {
            if (!state->abortedForSize && !state->timedOut) {
                const QByteArray tail = weakReply->readAll();
                if (state->buffer.size() + tail.size() > kMaxDownloadBytes)
                    state->abortedForSize = true;
                else
                    state->buffer.append(tail);
            }
            netErr = weakReply->error();
            netErrStr = weakReply->errorString();
            httpStatus = weakReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            weakReply->deleteLater();
        }
        auto cb = std::move(state->onDone);
        if (cb) {
            cb(finalizeDownload(state->buffer, state->timedOut, state->abortedForSize, netErr,
                                netErrStr, httpStatus, url, packageDir, kind, preferredName,
                                clampedTimeout));
        }
    };

    QObject::connect(reply, &QNetworkReply::readyRead, reply, [state, weakReply]() {
        if (!weakReply || state->completed)
            return;
        const QByteArray chunk = weakReply->readAll();
        if (state->buffer.size() + chunk.size() > kMaxDownloadBytes) {
            state->abortedForSize = true;
            weakReply->abort();
            return;
        }
        state->buffer.append(chunk);
    });
    QObject::connect(timer, &QTimer::timeout, reply, [state, weakReply, complete]() {
        if (state->completed)
            return;
        state->timedOut = true;
        if (weakReply)
            weakReply->abort();
        complete();
    });
    QObject::connect(reply, &QNetworkReply::finished, reply, complete);
    timer->start(clampedTimeout);
}

} // namespace dogsc
