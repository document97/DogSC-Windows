// Ports DogSCApp/ProjectMediaExchange.swift (SRC-001 source export & SRC-003 camera replacement).
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "storage/ProjectMediaExchange.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QUuid>
#include <cmath>

namespace dogsc {
namespace {

QString normalizedPathKey(const QString &path) {
    const QFileInfo fi(path);
    QString p = fi.canonicalFilePath();
    if (p.isEmpty())
        p = QDir::cleanPath(fi.absoluteFilePath());
#ifdef Q_OS_WIN
    p = p.toCaseFolded();
#endif
    return p;
}

void copyFileAtomically(const QString &sourcePath, const QString &destPath) {
    const QFileInfo srcInfo(sourcePath);
    if (!srcInfo.exists() || !srcInfo.isFile())
        throw ProjectMediaExchangeError(
            QStringLiteral("源媒体文件不存在：%1").arg(sourcePath).toUtf8().constData());
    if (normalizedPathKey(sourcePath) == normalizedPathKey(destPath))
        return;
    const QString destDir = QFileInfo(destPath).absolutePath();
    const QStorageInfo storage(destDir);
    if (storage.isValid() && storage.bytesAvailable() >= 0 &&
        storage.bytesAvailable() < srcInfo.size() + (1024LL * 1024)) {
        throw ProjectMediaExchangeError("目标磁盘可用空间不足，无法复制媒体文件。");
    }
    const QString tempPath = QDir(destDir).filePath(
        QStringLiteral(".dogsc-copy-%1.tmp")
            .arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(12)));
    if (!QFile::copy(sourcePath, tempPath)) {
        QFile::remove(tempPath);
        throw ProjectMediaExchangeError(
            QStringLiteral("无法复制媒体文件到：%1").arg(destPath).toUtf8().constData());
    }
    QString err;
    if (!ProjectStore::replaceFileAtomically(tempPath, destPath, &err)) {
        QFile::remove(tempPath);
        throw ProjectMediaExchangeError(
            (err.isEmpty() ? QStringLiteral("无法发布媒体文件到：%1").arg(destPath) : err)
                .toUtf8()
                .constData());
    }
}

QString copyMediaFile(const QString &sourcePath, const QString &destFolder,
                      const QString &baseName) {
    QFileInfo srcInfo(sourcePath);
    if (!srcInfo.exists() || !srcInfo.isFile())
        throw ProjectMediaExchangeError(
            QStringLiteral("源媒体文件不存在：%1").arg(sourcePath).toUtf8().constData());

    const QString fallback =
        (baseName == QLatin1String("麦克风") || baseName == QLatin1String("microphone"))
            ? QStringLiteral("m4a")
            : QStringLiteral("mp4");
    const QString ext = srcInfo.suffix().isEmpty() ? fallback : srcInfo.suffix().toLower();
    const QString destPath = QDir(destFolder).filePath(baseName + QLatin1Char('.') + ext);
    copyFileAtomically(sourcePath, destPath);
    return destPath;
}

} // namespace

namespace ProjectMediaExchange {

QString sanitizedFilename(const QString &value) {
    QString out = value;
    for (auto &ch : out) {
        if (ch.unicode() < 32)
            ch = QLatin1Char('-');
    }
    out.replace(QRegularExpression(QStringLiteral("[/:\\\\*?\"<>|]")), QStringLiteral("-"));
    out = out.trimmed();
    if (out.size() > 80)
        out = out.left(80).trimmed();
    while (!out.isEmpty() && (out.endsWith(QLatin1Char('.')) || out.endsWith(QLatin1Char(' '))))
        out.chop(1);
    if (out.isEmpty())
        return QStringLiteral("未命名录制");
    const QString first = out.section(QLatin1Char('.'), 0, 0).toUpper();
    static const QStringList kReserved{
        QStringLiteral("CON"),  QStringLiteral("PRN"),  QStringLiteral("AUX"),
        QStringLiteral("NUL"),  QStringLiteral("COM1"), QStringLiteral("COM2"),
        QStringLiteral("COM3"), QStringLiteral("COM4"), QStringLiteral("COM5"),
        QStringLiteral("COM6"), QStringLiteral("COM7"), QStringLiteral("COM8"),
        QStringLiteral("COM9"), QStringLiteral("LPT1"), QStringLiteral("LPT2"),
        QStringLiteral("LPT3"), QStringLiteral("LPT4"), QStringLiteral("LPT5"),
        QStringLiteral("LPT6"), QStringLiteral("LPT7"), QStringLiteral("LPT8"),
        QStringLiteral("LPT9")};
    if (kReserved.contains(first))
        out.prepend(QLatin1Char('_'));
    return out;
}

QString uniqueExportFolder(const QString &parentFolder, const QString &baseName) {
    QDir parent(parentFolder);
    QString candidate = parent.filePath(baseName);
    int suffix = 2;
    while (QFileInfo::exists(candidate)) {
        candidate = parent.filePath(QStringLiteral("%1-%2").arg(baseName).arg(suffix));
        ++suffix;
    }
    return candidate;
}

QString exportSources(const ProjectSourceMediaFiles &sources, const QString &projectTitle,
                      const QString &parentFolder) {
    if (sources.screen.isEmpty())
        throw ProjectMediaExchangeError("项目没有可导出的屏幕源文件。");
    if (parentFolder.isEmpty())
        throw ProjectMediaExchangeError("导出目标文件夹无效。");

    QDir parent(parentFolder);
    if (!parent.exists() && !QDir().mkpath(parentFolder))
        throw ProjectMediaExchangeError("无法创建导出目标文件夹。");

    const QString folder =
        uniqueExportFolder(parentFolder, sanitizedFilename(projectTitle) + QStringLiteral("-源文件"));
    if (!QDir().mkpath(folder))
        throw ProjectMediaExchangeError("无法创建源文件导出目录。");

    try {
        copyMediaFile(sources.screen, folder, QStringLiteral("屏幕"));
        if (!sources.camera.isEmpty())
            copyMediaFile(sources.camera, folder, QStringLiteral("摄像头"));
        if (!sources.microphone.isEmpty())
            copyMediaFile(sources.microphone, folder, QStringLiteral("麦克风"));
        return folder;
    } catch (...) {
        QDir(folder).removeRecursively();
        throw;
    }
}

double inspectCameraReplacement(
    const QString &cameraPath,
    const std::function<std::optional<double>(const QString &)> &probeVideoDuration) {
    const QFileInfo info(cameraPath);
    if (cameraPath.isEmpty() || !info.exists() || !info.isFile())
        throw ProjectMediaExchangeError(
            QStringLiteral("选择的文件不存在：%1").arg(cameraPath).toUtf8().constData());

    if (probeVideoDuration) {
        const auto duration = probeVideoDuration(cameraPath);
        if (!duration || !std::isfinite(*duration) || *duration <= 0.01)
            throw ProjectMediaExchangeError(QStringLiteral("%1 没有可用的视频轨。")
                                                .arg(info.fileName())
                                                .toUtf8()
                                                .constData());
        return *duration;
    }

    if (info.size() <= 0)
        throw ProjectMediaExchangeError(
            QStringLiteral("%1 没有可用的视频轨。").arg(info.fileName()).toUtf8().constData());
    return 1.0;
}

ImportedCameraMedia importCameraReplacement(const QString &cameraPath,
                                            const RecordingSession &session) {
    const QString folderName = QStringLiteral("camera-replacement-%1")
                                   .arg(QUuid::createUuid().toString(QUuid::WithoutBraces).toLower());
    const QString folder =
        QDir(session.packagePath).filePath(QStringLiteral("media/%1").arg(folderName));
    if (!QDir().mkpath(folder))
        throw ProjectMediaExchangeError("无法在项目包内创建摄像头替换目录。");

    try {
        const QString copiedPath = copyMediaFile(cameraPath, folder, QStringLiteral("camera"));
        const QString fileName = QFileInfo(copiedPath).fileName();
        return ImportedCameraMedia{
            folder,
            QStringLiteral("media/%1/%2").arg(folderName, fileName),
            copiedPath,
        };
    } catch (...) {
        QDir(folder).removeRecursively();
        throw;
    }
}

QString importVideoAsProject(
    const QString &videoPath, const QString &savedFolder,
    const std::function<std::optional<double>(const QString &)> &probeVideoDuration) {
    inspectCameraReplacement(videoPath, probeVideoDuration);
    if (savedFolder.isEmpty())
        throw ProjectMediaExchangeError("项目保存目录无效。");
    if (!QDir().mkpath(savedFolder))
        throw ProjectMediaExchangeError("无法创建项目保存目录。");

    const QFileInfo srcInfo(videoPath);
    const QString title = srcInfo.completeBaseName().trimmed().isEmpty()
                              ? QStringLiteral("导入视频")
                              : srcInfo.completeBaseName().trimmed().left(120);
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const RecordingSession session = ProjectStore::createSession(savedFolder, title, now);
    const QString mediaDir = QDir(session.packagePath).filePath(QStringLiteral("media"));
    if (!QDir().mkpath(mediaDir)) {
        QDir(session.packagePath).removeRecursively();
        throw ProjectMediaExchangeError("无法在项目包内创建媒体目录。");
    }
    try {
        const QString copiedPath = copyMediaFile(videoPath, mediaDir, QStringLiteral("screen"));
        const QString relativeScreen =
            QStringLiteral("media/") + QFileInfo(copiedPath).fileName();
        RecorderProject project;
        project.title = title;
        project.createdAt = now;
        MediaManifest manifest;
        manifest.screen = MediaReference{relativeScreen};
        project.media = manifest;
        ProjectStore::saveProject(project, session);
        return session.packagePath;
    } catch (...) {
        QDir(session.packagePath).removeRecursively();
        throw;
    }
}

QString resolvePackageMediaPath(const QString &packagePath, const QString &path) {
    if (path.isEmpty())
        return {};
    const QFileInfo info(path);
    if (info.isAbsolute())
        return QDir::cleanPath(path);
    if (packagePath.isEmpty())
        return path;
    return QDir::cleanPath(QDir(packagePath).filePath(path));
}

RecordingSource importRecordingProjectIntoPackage(
    const QString &targetPackagePath, const QString &sourceProjectPath, int nextColorIndex,
    const std::function<std::optional<double>(const QString &)> &probeVideoDuration) {
    if (targetPackagePath.isEmpty())
        throw ProjectMediaExchangeError("当前项目包路径无效，无法导入录屏项目。");
    const QFileInfo srcInfo(sourceProjectPath);
    if (!srcInfo.exists())
        throw ProjectMediaExchangeError("找不到要导入的录屏项目。");
    const QString srcPackage = srcInfo.isDir() ? srcInfo.absoluteFilePath() : srcInfo.absolutePath();
    if (normalizedPathKey(srcPackage) == normalizedPathKey(targetPackagePath))
        throw ProjectMediaExchangeError("不能将当前工程包导入自身。");
    const RecorderProject imported = ProjectStore::loadProject(srcPackage).project;
    if (!imported.media)
        throw ProjectMediaExchangeError("该录屏项目不包含可用的屏幕录像。");

    const QString newId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    const QString relDir = QStringLiteral("media/sources/%1").arg(newId.toLower());
    const QString destDir = QDir(targetPackagePath).filePath(relDir);
    if (!QDir().mkpath(destDir))
        throw ProjectMediaExchangeError("无法在项目包内创建录屏源目录。");

    try {
        auto copyRef = [&](const MediaReference &ref, const QString &baseName) -> MediaReference {
            const QString srcFile = resolvePackageMediaPath(srcPackage, ref.relativePath);
            const QString copied = copyMediaFile(srcFile, destDir, baseName);
            MediaReference out = ref;
            out.relativePath = relDir + QLatin1Char('/') + QFileInfo(copied).fileName();
            return out;
        };

        RecordingSource src;
        src.id = newId;
        src.title = imported.title.trimmed().isEmpty() ? QFileInfo(srcPackage).completeBaseName()
                                                       : imported.title;
        src.capture = imported.capture;
        src.crop = imported.canvas.crop;
        src.colorIndex = std::max(nextColorIndex, 0);
        src.media.screen = copyRef(imported.media->screen, QStringLiteral("screen"));
        if (imported.media->camera)
            src.media.camera = copyRef(*imported.media->camera, QStringLiteral("camera"));
        if (imported.media->microphone)
            src.media.microphone = copyRef(*imported.media->microphone, QStringLiteral("microphone"));
        if (imported.media->pointerEvents)
            src.media.pointerEvents =
                copyRef(*imported.media->pointerEvents, QStringLiteral("pointer"));

        const QString copiedScreen = resolvePackageMediaPath(targetPackagePath, src.media.screen.relativePath);
        if (probeVideoDuration) {
            const auto dur = probeVideoDuration(copiedScreen);
            if (!dur || !std::isfinite(*dur) || *dur <= 0.01)
                throw ProjectMediaExchangeError("导入的录屏项目缺少有效的视频时长。");
            src.duration = *dur;
        } else {
            src.duration = 5.0;
        }
        return src;
    } catch (...) {
        QDir(destDir).removeRecursively();
        throw;
    }
}

ProjectMediaAsset importMediaAssetIntoPackage(
    const QString &targetPackagePath, const QString &filePath,
    const std::function<ProbedLibraryMedia(const QString &)> &probeMedia) {
    if (targetPackagePath.isEmpty())
        throw ProjectMediaExchangeError("当前项目包路径无效，无法导入媒体资源。");
    const QFileInfo srcInfo(filePath);
    if (!srcInfo.exists() || !srcInfo.isFile())
        throw ProjectMediaExchangeError(
            QStringLiteral("找不到要导入的媒体文件：%1").arg(filePath).toUtf8().constData());

    const QString ext = srcInfo.suffix().toLower();
    static const QStringList kImages{QStringLiteral("png"), QStringLiteral("jpg"),
                                     QStringLiteral("jpeg"), QStringLiteral("webp"),
                                     QStringLiteral("bmp"), QStringLiteral("gif")};
    static const QStringList kAudios{QStringLiteral("mp3"), QStringLiteral("wav"),
                                     QStringLiteral("m4a"), QStringLiteral("aac"),
                                     QStringLiteral("flac"), QStringLiteral("ogg")};

    ProjectMediaAsset::Kind kind = ProjectMediaAsset::Kind::video;
    if (kImages.contains(ext))
        kind = ProjectMediaAsset::Kind::image;
    else if (kAudios.contains(ext))
        kind = ProjectMediaAsset::Kind::audio;

    ProbedLibraryMedia probed;
    if (probeMedia)
        probed = probeMedia(filePath);
    if (kind == ProjectMediaAsset::Kind::video && probeMedia && !probed.hasVideo && probed.hasAudio)
        kind = ProjectMediaAsset::Kind::audio;
    if ((kind == ProjectMediaAsset::Kind::video || kind == ProjectMediaAsset::Kind::audio) &&
        probeMedia && probed.duration <= 0.01) {
        throw ProjectMediaExchangeError("该媒体文件无法解码或时长无效。");
    }

    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    const QString relDir = QStringLiteral("media/library");
    const QString destDir = QDir(targetPackagePath).filePath(relDir);
    if (!QDir().mkpath(destDir))
        throw ProjectMediaExchangeError("无法在项目包内创建媒体库目录。");

    const QString destName = id.toLower() + (ext.isEmpty() ? QString{} : QLatin1Char('.') + ext);
    const QString destPath = QDir(destDir).filePath(destName);
    copyFileAtomically(filePath, destPath);

    ProjectMediaAsset asset;
    asset.id = id;
    asset.name = srcInfo.completeBaseName().trimmed().isEmpty() ? srcInfo.fileName()
                                                               : srcInfo.completeBaseName().trimmed();
    asset.relativePath = relDir + QLatin1Char('/') + destName;
    asset.kind = kind;
    asset.duration = kind == ProjectMediaAsset::Kind::image ? 3.0
                                                            : (probed.duration > 0 ? probed.duration : 5.0);
    asset.width = probed.width;
    asset.height = probed.height;
    return asset;
}

} // namespace ProjectMediaExchange
} // namespace dogsc
