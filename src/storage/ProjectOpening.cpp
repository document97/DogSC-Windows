#include "ProjectOpening.h"
#include "FragmentedMp4Repair.h"
#include "core/AutoZoomPlanner.h"
#include "core/ProjectEditing.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QFileInfo>
#include <QSet>
#include <cmath>
namespace dogsc {
MotionStyle upgradedLegacyMotionDefaults(MotionStyle m) {
    const auto near = [](double a, double b) { return std::abs(a - b) < .000001; };
    if (near(m.screenSpringMass, 1) && near(m.screenSpringStiffness, 180) &&
        near(m.screenSpringDamping, 24)) {
        m.screenSpringMass = 2.4;
        m.screenSpringStiffness = 210;
        m.screenSpringDamping = 42;
    }
    if (near(m.cursorSpringMass, 1) && near(m.cursorSpringStiffness, 260) &&
        near(m.cursorSpringDamping, 30)) {
        m.cursorSpringMass = 2.8;
        m.cursorSpringStiffness = 450;
        m.cursorSpringDamping = 66;
    }
    if (m.defaultZoomEasing == ZoomEasingPreset::cubic &&
        near(m.defaultZoomTransitionDuration, .55)) {
        m.defaultZoomEasing = ZoomEasingPreset::spring;
        m.defaultZoomTransitionDuration = .7;
    } else if (m.defaultZoomEasing == ZoomEasingPreset::spring &&
               near(m.defaultZoomTransitionDuration, .6))
        m.defaultZoomTransitionDuration = .7;
    return m;
}
ProjectOpenSnapshot ProjectOpenSnapshot::load(const QString &path, const QString &workingFolder,
                                              const std::function<bool()> &cancelled) {
    const auto check = [&] {
        if (cancelled())
            throw ProjectOpenCancelled();
    };
    check();
    const QFileInfo input(path);
    const auto normalized = QDir::cleanPath(
        input.fileName() == "project.json" ? input.absolutePath() : input.absoluteFilePath());
    const bool interrupted = ProjectStore::isRecoverableProject(normalized);
    const auto loaded = ProjectStore::loadProject(normalized);
    auto p = loaded.project;
    const auto isBundledResource = [](const QString &pStr) {
        return pStr.startsWith(QLatin1String(":/")) ||
               pStr.startsWith(QLatin1String("qrc:/"), Qt::CaseInsensitive);
    };
    const auto isPackageRelativePath = [&](const QString &pStr) {
        return !pStr.isEmpty() && !isBundledResource(pStr) && !QFileInfo(pStr).isAbsolute();
    };
    const auto isMediaPathMissing = [&](const QString &pStr) {
        if (pStr.isEmpty() || isBundledResource(pStr))
            return false;
        if (QFileInfo(pStr).isAbsolute())
            return !QFileInfo::exists(pStr);
        return ProjectStore::resolve(pStr, loaded.session).isEmpty();
    };
    QSet<QString> relocatedDeclarations;
    const auto relocate = [&](QString &value, const QStringList &directories) {
        if (!isPackageRelativePath(value))
            return;
        if (!ProjectStore::resolve(value, loaded.session).isEmpty())
            return;
        const auto repaired =
            ProjectStore::relocatedRelativePath(value, loaded.session, directories);
        if (!repaired.isEmpty()) {
            relocatedDeclarations.insert(value + " → " + repaired);
            value = repaired;
        }
    };
    if (p.media) {
        relocate(p.media->screen.relativePath, {"media"});
        if (p.media->camera)
            relocate(p.media->camera->relativePath, {"media"});
        if (p.media->microphone)
            relocate(p.media->microphone->relativePath, {"media"});
        if (p.media->pointerEvents)
            relocate(p.media->pointerEvents->relativePath, {"events"});
    }
    auto &background = p.canvas.backgroundSource;
    if (background.kind == BackgroundSource::Kind::projectImage ||
        background.kind == BackgroundSource::Kind::projectVideo)
        relocate(background.value, {"assets"});
    for (auto &sticker : p.timeline.stickerClips)
        relocate(sticker.relativePath, {"assets"});
    for (auto &asset : p.timeline.mediaAssets)
        relocate(asset.relativePath, {"media", "assets"});
    for (auto &clip : p.timeline.videoClips)
        relocate(clip.sourcePath, {"media", "assets"});
    for (auto &clip : p.timeline.audioClips)
        relocate(clip.sourcePath, {"media", "assets"});
    for (auto &anim : p.timeline.animationClips)
        relocate(anim.sourcePath, {"media", "assets"});
    if (p.timeline.sourceSequence.segments) {
        for (auto &seg : *p.timeline.sourceSequence.segments)
            relocate(seg.mediaPath, {"media", "assets"});
    }
    for (auto &src : p.additionalSources) {
        relocate(src.media.screen.relativePath, {"media"});
        if (src.media.camera)
            relocate(src.media.camera->relativePath, {"media"});
        if (src.media.microphone)
            relocate(src.media.microphone->relativePath, {"media"});
        if (src.media.pointerEvents)
            relocate(src.media.pointerEvents->relativePath, {"media", "events"});
    }
    check();
    const auto resolve = [&](const std::optional<MediaReference> &reference) {
        return reference ? ProjectStore::resolve(reference->relativePath, loaded.session)
                         : QString{};
    };
    const auto screen =
        p.media ? ProjectStore::resolve(p.media->screen.relativePath, loaded.session) : QString{};
    const QString proxySuffix = "-timestamp-repaired.mov";
    if (p.media && p.media->camera && p.media->camera->relativePath.endsWith(proxySuffix)) {
        auto &camera = *p.media->camera;
        const auto original = camera.relativePath.chopped(proxySuffix.size()) + ".mov";
        if (!ProjectStore::resolve(original, loaded.session).isEmpty()) {
            camera.relativePath = original;
            camera.sourceTimeScale.reset();
            camera.sourceEndTime.reset();
        }
    }
    const auto camera = p.media ? resolve(p.media->camera) : QString{};
    const auto microphone = p.media ? resolve(p.media->microphone) : QString{};
    QStringList warnings;
    // AVFoundation reads an interrupted fragmented movie as is; Media Foundation
    // needs the partial last fragment cut and a real duration in the header.
    if (interrupted) {
        auto repairLock = ProjectStore::acquirePackageLock(loaded.session.packagePath, 100);
        if (!repairLock) {
            warnings << QStringLiteral("项目目录正被其他实例占用，已跳过中断录制自动修复。");
        } else {
            bool anyRepairFailed = false;
            for (const QString &recorded : {screen, camera, microphone}) {
                if (recorded.isEmpty())
                    continue;
                const auto outcome = repairInterruptedFragmentedMp4WithStatus(recorded);
                if (outcome.status == FragmentedMp4RepairStatus::Failed) {
                    anyRepairFailed = true;
                    warnings << QStringLiteral("中断媒体文件修复失败（%1）：%2")
                                    .arg(QFileInfo(recorded).fileName(),
                                         outcome.error.isEmpty() ? QStringLiteral("未知错误")
                                                                 : outcome.error);
                }
            }
            // Only mark recovery/manifest.json as recovered when every file repaired cleanly.
            if (!anyRepairFailed) {
                const QString manifestPath = loaded.session.recoveryManifestPath();
                QFile mf(manifestPath);
                if (mf.open(QIODevice::ReadOnly)) {
                    const auto doc = QJsonDocument::fromJson(mf.readAll());
                    mf.close();
                    if (doc.isObject()) {
                        QJsonObject obj = doc.object();
                        obj[QStringLiteral("state")] = QStringLiteral("recovered");
                        const QByteArray outBytes =
                            QJsonDocument(obj).toJson(QJsonDocument::Indented);
                        QSaveFile outMf(manifestPath);
                        outMf.setDirectWriteFallback(false);
                        if (outMf.open(QIODevice::WriteOnly) &&
                            outMf.write(outBytes) == outBytes.size())
                            outMf.commit();
                        else
                            outMf.cancelWriting();
                    }
                }
            }
        }
    }
    if (loaded.recoveredFromPreviousRevision)
        warnings << "项目主文件损坏，已恢复到上一个完整保存版本。";
    if (!relocatedDeclarations.isEmpty())
        warnings
            << QString("已在项目包内安全重新定位 %1 项素材。").arg(relocatedDeclarations.size());
    if (!p.media)
        warnings << "项目没有主录屏素材引用。";
    else if (screen.isEmpty())
        warnings << "项目引用的主录屏素材不存在或路径无效。";
    if (p.media && p.media->camera && camera.isEmpty())
        warnings << "项目引用的摄像头素材不存在或路径无效。";
    if (p.media && p.media->microphone && microphone.isEmpty())
        warnings << "项目引用的麦克风素材不存在或路径无效。";
    if ((background.kind == BackgroundSource::Kind::projectImage ||
         background.kind == BackgroundSource::Kind::projectVideo) &&
        ProjectStore::resolve(background.value, loaded.session).isEmpty())
        warnings << "项目引用的背景素材不存在或路径无效。";
    if ((background.kind == BackgroundSource::Kind::systemImage ||
         background.kind == BackgroundSource::Kind::systemVideo) &&
        !QFileInfo::exists(background.value))
        warnings << "该系统背景在当前设备上不存在。";
    QSet<QString> missingStickers;
    for (const auto &sticker : p.timeline.stickerClips)
        if (ProjectStore::resolve(sticker.relativePath, loaded.session).isEmpty())
            missingStickers.insert(sticker.relativePath);
    if (!missingStickers.isEmpty())
        warnings << QString("有 %1 项贴图素材不存在或路径无效。").arg(missingStickers.size());
    QSet<QString> missingTimelineMedia;
    for (const auto &asset : p.timeline.mediaAssets)
        if (isMediaPathMissing(asset.relativePath))
            missingTimelineMedia.insert(asset.relativePath);
    for (const auto &clip : p.timeline.videoClips)
        if (isMediaPathMissing(clip.sourcePath))
            missingTimelineMedia.insert(clip.sourcePath);
    for (const auto &clip : p.timeline.audioClips)
        if (isMediaPathMissing(clip.sourcePath))
            missingTimelineMedia.insert(clip.sourcePath);
    for (const auto &anim : p.timeline.animationClips)
        if (isMediaPathMissing(anim.sourcePath))
            missingTimelineMedia.insert(anim.sourcePath);
    if (p.timeline.sourceSequence.segments) {
        for (const auto &seg : *p.timeline.sourceSequence.segments)
            if (isMediaPathMissing(seg.mediaPath))
                missingTimelineMedia.insert(seg.mediaPath);
    }
    for (const auto &src : p.additionalSources)
        if (isMediaPathMissing(src.media.screen.relativePath))
            missingTimelineMedia.insert(src.media.screen.relativePath);
    if (!missingTimelineMedia.isEmpty())
        warnings << QString("有 %1 项时间线/媒体库素材不存在或路径无效。")
                        .arg(missingTimelineMedia.size());
    QVector<PointerEvent> events;
    try {
        events = ProjectStore::loadPointerEvents(p, loaded.session);
    } catch (const std::exception &error) {
        warnings << QString("鼠标事件轨损坏：%1").arg(QString::fromUtf8(error.what()));
    }
    check();
    const auto originalMotion = p.motion;
    const auto originalTrack = p.timeline.zoomClips;
    auto regrouped = AutoZoomPlanner::repairingLegacyAutomaticAnimations(
        originalTrack, events, originalMotion.defaultZoomEasing,
        originalMotion.defaultZoomTransitionDuration);
    p.motion = upgradedLegacyMotionDefaults(originalMotion);
    if (regrouped != originalTrack &&
        p.motion.defaultZoomEasing != originalMotion.defaultZoomEasing)
        for (auto &clip : regrouped)
            if (clip.origin == ZoomOrigin::automatic &&
                clip.easing == originalMotion.defaultZoomEasing)
                clip.easing = p.motion.defaultZoomEasing;
    p.timeline.zoomClips = std::move(regrouped);
    p.timeline =
        repairingPersistedRippleTransitions(p.timeline, p.motion.defaultZoomTransitionDuration);
    check();
    return {normalized,
            loaded.session,
            std::move(p),
            screen,
            camera,
            microphone,
            std::move(events),
            interrupted,
            !ProjectStore::isWorkingProject(normalized, workingFolder),
            warnings};
}

ProjectCatalogSnapshot ProjectCatalogSnapshot::load(const QString &savedFolder,
                                                    const QString &workingFolder,
                                                    int recentLimit) {
    ProjectCatalogSnapshot out;
    const auto isPackageDir = [](const QFileInfo &fi) {
        if (!fi.isDir())
            return false;
        const QString ext = fi.suffix().toLower();
        if (ext != QLatin1String("dogsc") && ext != QLatin1String("dogscproject") &&
            ext != QLatin1String("silkyproject"))
            return false;
        const QDir pkgDir(fi.absoluteFilePath());
        return QFileInfo::exists(pkgDir.filePath(QStringLiteral("project.json"))) ||
               QFileInfo::exists(pkgDir.filePath(QStringLiteral("project.previous.json")));
    };

    auto scanDir = [&](const QString &folder) -> QVector<ProjectCatalogEntry> {
        QVector<ProjectCatalogEntry> items;
        if (folder.isEmpty())
            return items;
        QDir dir(folder);
        if (!dir.exists())
            return items;
        const auto entries =
            dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
        for (const auto &fi : entries) {
            if (!isPackageDir(fi))
                continue;
            const QString pkgPath = QDir::cleanPath(fi.absoluteFilePath());
            QString title = fi.completeBaseName();
            if (title.isEmpty())
                title = fi.fileName();
            const QFileInfo jsonInfo(QDir(pkgPath).filePath(QStringLiteral("project.json")));
            const QFileInfo prevInfo(QDir(pkgPath).filePath(QStringLiteral("project.previous.json")));
            const QDateTime mtime = jsonInfo.exists()   ? jsonInfo.lastModified()
                                    : prevInfo.exists() ? prevInfo.lastModified()
                                                        : fi.lastModified();
            items.push_back(
                {pkgPath, title, mtime, ProjectStore::isRecoverableProject(pkgPath)});
        }
        std::stable_sort(items.begin(), items.end(),
                         [](const ProjectCatalogEntry &a, const ProjectCatalogEntry &b) {
                             return a.modifiedAt > b.modifiedAt;
                         });
        return items;
    };

    const auto savedItems = scanDir(savedFolder);
    const int cap = std::max(recentLimit, 0);
    for (int i = 0; i < savedItems.size() && i < cap; ++i)
        out.recent.push_back(savedItems[i]);

    auto canonicalKey = [](const QString &p) {
        QString key = QDir::cleanPath(p);
#ifdef Q_OS_WIN
        key = key.toCaseFolded();
#endif
        return key;
    };
    QSet<QString> seenRecoverable;
    for (const auto &entry : savedItems) {
        const QString key = canonicalKey(entry.path);
        if (entry.recoverable && !seenRecoverable.contains(key)) {
            seenRecoverable.insert(key);
            out.recoverable.push_back(entry);
        }
    }
    for (const auto &entry : scanDir(workingFolder)) {
        const QString key = canonicalKey(entry.path);
        if (entry.recoverable && !seenRecoverable.contains(key)) {
            seenRecoverable.insert(key);
            out.recoverable.push_back(entry);
        }
    }
    return out;
}
} // namespace dogsc
