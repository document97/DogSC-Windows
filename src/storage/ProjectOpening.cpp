#include "ProjectOpening.h"
#include "FragmentedMp4Repair.h"
#include "core/AutoZoomPlanner.h"
#include "core/ProjectEditing.h"
#include <QDir>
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
    QSet<QString> relocatedDeclarations;
    const auto relocate = [&](QString &value, const QStringList &directories) {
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
    // AVFoundation reads an interrupted fragmented movie as is; Media Foundation
    // needs the partial last fragment cut and a real duration in the header.
    if (interrupted)
        for (const QString &recorded : {screen, camera})
            if (!recorded.isEmpty()) repairInterruptedFragmentedMp4(recorded);
    QStringList warnings;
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
        return QFileInfo::exists(QDir(fi.absoluteFilePath()).filePath(QStringLiteral("project.json")));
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
            const QDateTime mtime = jsonInfo.exists() ? jsonInfo.lastModified() : fi.lastModified();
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

    QSet<QString> seenRecoverable;
    for (const auto &entry : savedItems) {
        if (entry.recoverable && !seenRecoverable.contains(entry.path)) {
            seenRecoverable.insert(entry.path);
            out.recoverable.push_back(entry);
        }
    }
    for (const auto &entry : scanDir(workingFolder)) {
        if (entry.recoverable && !seenRecoverable.contains(entry.path)) {
            seenRecoverable.insert(entry.path);
            out.recoverable.push_back(entry);
        }
    }
    return out;
}
} // namespace dogsc
