// Media Library & Multi-Recording Timeline controller (Batch C).
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "EditorLibraryController.h"
#include "EditorTimelineController.h"
#include "core/InteractionSound.h"
#include "core/ProjectEditing.h"
#include "platform/windows/MediaAnalyzer.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImageReader>
#include <QUuid>
#include <algorithm>
#include <cmath>
#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#endif

namespace dogsc {
namespace {
QString formatShortDuration(double seconds) {
    if (!std::isfinite(seconds) || seconds <= 0.0)
        return QStringLiteral("0:00");
    const int total = int(std::lround(seconds));
    const int mins = total / 60;
    const int secs = total % 60;
    return QStringLiteral("%1:%2").arg(mins).arg(secs, 2, 10, QLatin1Char('0'));
}

QString kindLabelFor(ProjectMediaAsset::Kind kind) {
    switch (kind) {
    case ProjectMediaAsset::Kind::video: return QStringLiteral("视频");
    case ProjectMediaAsset::Kind::audio: return QStringLiteral("音频");
    case ProjectMediaAsset::Kind::image: return QStringLiteral("图片");
    }
    return QStringLiteral("视频");
}

QString kindKeyFor(ProjectMediaAsset::Kind kind) {
    switch (kind) {
    case ProjectMediaAsset::Kind::video: return QStringLiteral("video");
    case ProjectMediaAsset::Kind::audio: return QStringLiteral("audio");
    case ProjectMediaAsset::Kind::image: return QStringLiteral("image");
    }
    return QStringLiteral("video");
}

ProjectMediaExchange::ProbedLibraryMedia defaultProbeMedia(const QString &path) {
    ProjectMediaExchange::ProbedLibraryMedia out;
    QImageReader reader(path);
    if (reader.canRead()) {
        const QSize sz = reader.size();
        out.width = std::max(sz.width(), 0);
        out.height = std::max(sz.height(), 0);
        out.duration = 3.0;
        return out;
    }
    try {
        const auto probe = MediaAnalyzer::probe(path);
        out.hasVideo = probe.video.has_value();
        out.hasAudio = probe.audio.has_value();
        if (probe.video && probe.video->timeRange && probe.video->timeRange->duration > 0.01)
            out.duration = probe.video->timeRange->duration;
        else if (probe.audio && probe.audio->timeRange && probe.audio->timeRange->duration > 0.01)
            out.duration = probe.audio->timeRange->duration;
        else
            out.duration = std::max(probe.assetDuration, 0.0);
        if (probe.video && probe.video->displaySize) {
            out.width = int(std::lround(probe.video->displaySize->width()));
            out.height = int(std::lround(probe.video->displaySize->height()));
        }
    } catch (...) {
    }
    return out;
}

std::optional<double> defaultProbeVideoDuration(const QString &path) {
    try {
        const auto probe = MediaAnalyzer::probe(path);
        if (!probe.video)
            return std::nullopt;
        if (probe.video->timeRange && probe.video->timeRange->duration > 0.01)
            return probe.video->timeRange->duration;
        return probe.assetDuration > 0.01 ? std::optional<double>(probe.assetDuration)
                                          : std::nullopt;
    } catch (...) {
        return std::nullopt;
    }
}
} // namespace

EditorLibraryController::EditorLibraryController(QObject *parent) : QObject(parent) {
    m_videoProber = defaultProbeVideoDuration;
    m_mediaProber = defaultProbeMedia;
}

EditorLibraryController::~EditorLibraryController() {
    stopSoundtrackAudition();
}

void EditorLibraryController::setProbers(VideoDurationProber videoProber, MediaProber mediaProber) {
    if (videoProber)
        m_videoProber = std::move(videoProber);
    if (mediaProber)
        m_mediaProber = std::move(mediaProber);
}

void EditorLibraryController::bind(EditorStore *store, EditorMediaSession *media,
                                   EditorPlaybackController *playback,
                                   EditorTimelineController *timeline, QString packagePath) {
    m_store = store;
    m_media = media;
    m_playback = playback;
    m_timeline = timeline;
    m_packagePath = std::move(packagePath);
    emit libraryChanged();
    emit stateChanged();
}

void EditorLibraryController::unbind() {
    stopSoundtrackAudition();
    m_store = nullptr;
    m_media = nullptr;
    m_playback = nullptr;
    m_timeline = nullptr;
    m_packagePath.clear();
    m_highlightedAssetId.clear();
    m_statusMessage.clear();
    m_isImporting = false;
    emit libraryChanged();
    emit stateChanged();
}

void EditorLibraryController::refresh() {
    emit libraryChanged();
}

void EditorLibraryController::clearStatusMessage() {
    if (m_statusMessage.isEmpty())
        return;
    m_statusMessage.clear();
    emit libraryChanged();
}

void EditorLibraryController::setPanelVisible(bool visible) {
    if (m_panelVisible == visible)
        return;
    m_panelVisible = visible;
    emit stateChanged();
}

void EditorLibraryController::togglePanel() {
    setPanelVisible(!m_panelVisible);
}

double EditorLibraryController::primarySourceDuration() const {
    if (!m_media)
        return 0.0;
    const auto &inv = m_media->inventories().source;
    return inv.videoTimeRange ? inv.videoTimeRange->duration : inv.duration;
}

int EditorLibraryController::recordingSourceCount() const {
    if (!m_store)
        return 0;
    return 1 + int(m_store->project().additionalSources.size());
}

int EditorLibraryController::mediaAssetCount() const {
    return m_store ? int(m_store->project().timeline.mediaAssets.size()) : 0;
}

QVariantList EditorLibraryController::recordingSources() const {
    QVariantList result;
    if (!m_store)
        return result;
    const auto &project = m_store->project();
    const QString primaryId = QString::fromLatin1(kPrimaryRecordingSourceId);

    auto countUsage = [&](const QString &sourceId) -> int {
        if (!project.timeline.sourceSequence.segments)
            return sourceId == primaryId ? 1 : 0;
        int n = 0;
        for (const auto &seg : *project.timeline.sourceSequence.segments)
            if (!seg.isExternalMedia() && seg.resolvedSourceId() == sourceId)
                ++n;
        return n;
    };

    const double primaryDur = primarySourceDuration();
    result.push_back(QVariantMap{
        {QStringLiteral("id"), primaryId},
        {QStringLiteral("title"), project.title},
        {QStringLiteral("duration"), primaryDur},
        {QStringLiteral("durationText"), formatShortDuration(primaryDur)},
        {QStringLiteral("colorIndex"), -1},
        {QStringLiteral("hasCamera"), project.media && project.media->camera.has_value()},
        {QStringLiteral("hasMicrophone"), project.media && project.media->microphone.has_value()},
        {QStringLiteral("isPrimary"), true},
        {QStringLiteral("usageCount"), countUsage(primaryId)},
    });

    for (const auto &src : project.additionalSources) {
        result.push_back(QVariantMap{
            {QStringLiteral("id"), src.id},
            {QStringLiteral("title"), src.title},
            {QStringLiteral("duration"), src.duration},
            {QStringLiteral("durationText"), formatShortDuration(src.duration)},
            {QStringLiteral("colorIndex"), src.colorIndex},
            {QStringLiteral("hasCamera"), src.media.camera.has_value()},
            {QStringLiteral("hasMicrophone"), src.media.microphone.has_value()},
            {QStringLiteral("isPrimary"), false},
            {QStringLiteral("usageCount"), countUsage(src.id)},
        });
    }
    return result;
}

QVariantList EditorLibraryController::mediaAssets() const {
    QVariantList result;
    if (!m_store)
        return result;
    for (const auto &a : m_store->project().timeline.mediaAssets) {
        const QString res = (a.width > 0 && a.height > 0)
                                ? QStringLiteral("%1×%2").arg(a.width).arg(a.height)
                                : QString{};
        const QString resolved = m_packagePath.isEmpty()
                                     ? a.relativePath
                                     : ProjectMediaExchange::resolvePackageMediaPath(m_packagePath, a.relativePath);
        const bool missing = resolved.isEmpty() || !QFileInfo::exists(resolved);
        result.push_back(QVariantMap{
            {QStringLiteral("id"), a.id},
            {QStringLiteral("name"), a.name},
            {QStringLiteral("kind"), kindKeyFor(a.kind)},
            {QStringLiteral("kindLabel"), kindLabelFor(a.kind)},
            {QStringLiteral("relativePath"), a.relativePath},
            {QStringLiteral("resolvedPath"), resolved},
            {QStringLiteral("missing"), missing},
            {QStringLiteral("highlighted"), !m_highlightedAssetId.isEmpty() && a.id == m_highlightedAssetId},
            {QStringLiteral("duration"), a.duration},
            {QStringLiteral("durationText"), formatShortDuration(a.duration)},
            {QStringLiteral("resolutionText"), res},
        });
    }
    return result;
}

void EditorLibraryController::importRecordingProjectUrl(const QUrl &url) {
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    if (!path.isEmpty())
        importRecordingProject(path);
}

void EditorLibraryController::importRecordingProject(const QString &projectPath) {
    if (!m_store || m_packagePath.isEmpty() || projectPath.isEmpty())
        return;
    m_isImporting = true;
    emit stateChanged();
    try {
        int nextColor = 0;
        for (const auto &s : m_store->project().additionalSources)
            nextColor = std::max(nextColor, s.colorIndex + 1);
        const RecordingSource imported = ProjectMediaExchange::importRecordingProjectIntoPackage(
            m_packagePath, projectPath, nextColor, m_videoProber);
        RecorderProject next = m_store->project();
        next.additionalSources.push_back(imported);
        if (const auto cmd = ProjectCommand::replacing(m_store->project(), next))
            m_store->perform(*cmd, QStringLiteral("导入录屏项目"));
        emit libraryChanged();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
    m_isImporting = false;
    emit stateChanged();
}

void EditorLibraryController::importMediaFileUrl(const QUrl &url) {
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    if (!path.isEmpty())
        importMediaFile(path);
}

void EditorLibraryController::importMediaFile(const QString &filePath) {
    if (!m_store || m_packagePath.isEmpty() || filePath.isEmpty())
        return;
    const QFileInfo srcInfo(filePath);
    const QString srcCanon = srcInfo.canonicalFilePath();
    const QString srcFileName = srcInfo.fileName();
    const QString srcBaseName = srcInfo.completeBaseName();
    const qint64 srcSize = srcInfo.exists() ? srcInfo.size() : -1;

    for (const auto &existing : m_store->project().timeline.mediaAssets) {
        const QString existingPath =
            ProjectMediaExchange::resolvePackageMediaPath(m_packagePath, existing.relativePath);
        const QFileInfo existingInfo(existingPath);
        if (!existingInfo.exists())
            continue;
        const bool sameCanonical = !srcCanon.isEmpty() && existingInfo.canonicalFilePath() == srcCanon;
        const bool sameNameAndSize =
            srcSize > 0 && existingInfo.size() == srcSize &&
            (existing.name.compare(srcBaseName, Qt::CaseInsensitive) == 0 ||
             existing.name.compare(srcFileName, Qt::CaseInsensitive) == 0 ||
             existingInfo.fileName().compare(srcFileName, Qt::CaseInsensitive) == 0);
        if (sameCanonical || sameNameAndSize) {
            m_highlightedAssetId = existing.id;
            m_statusMessage = QStringLiteral("素材「%1」已在媒体库中，已为你定位").arg(existing.name);
            emit libraryChanged();
            return;
        }
    }

    m_isImporting = true;
    emit stateChanged();
    try {
        const ProjectMediaAsset asset = ProjectMediaExchange::importMediaAssetIntoPackage(
            m_packagePath, filePath, m_mediaProber);
        auto tl = m_store->project().timeline;
        tl.mediaAssets.push_back(asset);
        m_store->replaceTimeline(tl, QStringLiteral("导入媒体到媒体库"));
        m_highlightedAssetId = asset.id;
        m_statusMessage.clear();
        emit libraryChanged();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
    m_isImporting = false;
    emit stateChanged();
}

void EditorLibraryController::reconnectMediaAssetUrl(const QString &assetId, const QUrl &url) {
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    if (!path.isEmpty())
        reconnectMediaAsset(assetId, path);
}

void EditorLibraryController::reconnectMediaAsset(const QString &assetId,
                                                  const QString &newFilePath) {
    if (!m_store || m_packagePath.isEmpty() || assetId.isEmpty() || newFilePath.isEmpty())
        return;
    if (!QFileInfo::exists(newFilePath)) {
        emit errorOccurred(QStringLiteral("所选文件不存在，无法重新连接。"));
        return;
    }
    m_isImporting = true;
    emit stateChanged();
    try {
        auto tl = m_store->project().timeline;
        ProjectMediaAsset *target = nullptr;
        for (auto &a : tl.mediaAssets) {
            if (a.id == assetId) {
                target = &a;
                break;
            }
        }
        if (!target) {
            m_isImporting = false;
            emit stateChanged();
            return;
        }
        const ProjectMediaAsset imported = ProjectMediaExchange::importMediaAssetIntoPackage(
            m_packagePath, newFilePath, m_mediaProber);
        const QString oldRelPath = target->relativePath;
        target->relativePath = imported.relativePath;
        if (imported.duration > 0.0)
            target->duration = imported.duration;
        if (imported.width > 0 && imported.height > 0) {
            target->width = imported.width;
            target->height = imported.height;
        }
        for (auto &vc : tl.videoClips) {
            if (vc.sourcePath == oldRelPath)
                vc.sourcePath = imported.relativePath;
        }
        for (auto &ac : tl.audioClips) {
            if (ac.sourcePath == oldRelPath)
                ac.sourcePath = imported.relativePath;
        }
        for (auto &sc : tl.stickerClips) {
            if (sc.relativePath == oldRelPath)
                sc.relativePath = imported.relativePath;
        }
        if (tl.sourceSequence.segments) {
            for (auto &seg : *tl.sourceSequence.segments) {
                if (!seg.mediaPath.isEmpty() && seg.mediaPath == oldRelPath)
                    seg.mediaPath = imported.relativePath;
            }
        }
        m_store->replaceTimeline(tl, QStringLiteral("重新连接媒体素材"));
        m_highlightedAssetId = assetId;
        m_statusMessage = QStringLiteral("已重新连接「%1」").arg(target->name);
        emit libraryChanged();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
    m_isImporting = false;
    emit stateChanged();
}

void EditorLibraryController::insertRecordingToTimeline(const QString &sourceId) {
    if (!m_store || sourceId.isEmpty())
        return;
    const double primaryDur = primarySourceDuration();
    if (primaryDur <= 0.01)
        return;
    const auto &project = m_store->project();
    const QString primaryId = QString::fromLatin1(kPrimaryRecordingSourceId);
    double segDur = 0.0;
    QString srcField;
    if (sourceId == primaryId) {
        segDur = primaryDur;
    } else if (const auto *src = project.findAdditionalSource(sourceId)) {
        segDur = src->duration > 0.01 ? src->duration : 5.0;
        srcField = src->id;
    } else {
        return;
    }

    try {
        Segment newSeg;
        newSeg.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
        newSeg.sourceStart = 0.0;
        newSeg.sourceDuration = segDur;
        newSeg.playbackRate = 1.0;
        newSeg.sourceId = srcField;
        const auto next = appendPrimarySegment(project.timeline, newSeg, primaryDur);
        m_store->replaceTimeline(next, QStringLiteral("添加录屏到主时间线"));
        if (m_timeline)
            m_timeline->selectPrimarySegment(newSeg.id);
        emit libraryChanged();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorLibraryController::insertRecordingToOverlayTrack(const QString &sourceId) {
    if (!m_store || sourceId.isEmpty())
        return;
    const auto &project = m_store->project();
    const QString primaryId = QString::fromLatin1(kPrimaryRecordingSourceId);
    QString relPath;
    QString clipName;
    double srcDuration = 0.0;
    if (sourceId == primaryId) {
        if (!project.media)
            return;
        relPath = project.media->screen.relativePath;
        clipName = project.title.isEmpty() ? QStringLiteral("主录屏") : project.title;
        srcDuration = primarySourceDuration();
    } else if (const auto *src = project.findAdditionalSource(sourceId)) {
        relPath = src->media.screen.relativePath;
        clipName = src->title.isEmpty() ? QStringLiteral("录屏素材") : src->title;
        srcDuration = src->duration;
    } else {
        return;
    }
    if (relPath.isEmpty())
        return;

    const double outDur = std::max(m_media ? m_media->outputDuration() : primarySourceDuration(), 1.0);
    const double playhead = std::clamp(m_playback ? m_playback->outputTime() : 0.0, 0.0, std::max(outDur - 0.1, 0.0));
    try {
        auto tl = project.timeline;
        VideoClip clip;
        clip.name = clipName;
        clip.sourcePath = relPath;
        const double maxSpan = std::max(outDur - playhead, 0.25);
        const double clipDur = std::min(srcDuration > 0.1 ? srcDuration : 5.0, maxSpan);
        clip.timing = OverlayTiming{playhead, std::max(clipDur, 0.2)};
        clip.position = {0.74, 0.28};
        clip.width = 0.36;
        clip.cornerRadius = 18.0;
        clip.aboveCamera = true;
        tl.videoClips.push_back(clip);
        m_store->replaceTimeline(tl, QStringLiteral("添加录屏到画中画轨"));
        if (m_timeline) {
            m_timeline->setTrackVisible(QStringLiteral("overlays"), true);
            m_timeline->selectOverlay(QStringLiteral("video"), clip.id);
        }
        emit libraryChanged();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorLibraryController::removeRecordingSource(const QString &sourceId) {
    if (!m_store || sourceId.isEmpty() || sourceId == QLatin1String(kPrimaryRecordingSourceId))
        return;
    try {
        RecorderProject next = m_store->project();
        if (next.timeline.sourceSequence.segments) {
            QVector<Segment> kept;
            for (const auto &seg : *next.timeline.sourceSequence.segments) {
                if (seg.isExternalMedia() || seg.resolvedSourceId() != sourceId)
                    kept.push_back(seg);
            }
            if (kept.isEmpty()) {
                emit errorOccurred(QStringLiteral("无法移除唯一仍在主时间线上的录屏源。"));
                return;
            }
            next.timeline.sourceSequence.segments = kept;
        }
        next.additionalSources.removeIf(
            [&](const RecordingSource &s) { return s.id == sourceId; });
        next.recordingMarkers.removeIf(
            [&](const RecordingMarker &m) { return m.sourceId == sourceId; });
        if (const auto cmd = ProjectCommand::replacing(m_store->project(), next))
            m_store->perform(*cmd, QStringLiteral("移除录屏源"));
        emit libraryChanged();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorLibraryController::addMediaAssetToTimeline(const QString &assetId,
                                                      const QString &targetMode) {
    if (!m_store || assetId.isEmpty())
        return;
    const auto &project = m_store->project();
    const ProjectMediaAsset *asset = nullptr;
    for (const auto &a : project.timeline.mediaAssets) {
        if (a.id == assetId) {
            asset = &a;
            break;
        }
    }
    if (!asset)
        return;

    const double outDur =
        m_timeline ? std::max(m_timeline->duration(), 0.1) : std::max(primarySourceDuration(), 0.1);
    const double playhead = m_playback ? std::clamp(m_playback->outputTime(), 0.0, outDur) : 0.0;

    try {
        if (asset->kind == ProjectMediaAsset::Kind::image) {
            const QString id =
                m_store->addSticker(asset->relativePath, playhead, outDur, 3.0, QStringLiteral("添加媒体库贴图"));
            if (m_timeline) {
                m_timeline->setTrackVisible(QStringLiteral("overlays"), true);
                m_timeline->selectOverlay(QStringLiteral("sticker"), id);
            }
            return;
        }

        if (asset->kind == ProjectMediaAsset::Kind::audio || targetMode == QLatin1String("audio")) {
            auto tl = project.timeline;
            AudioClip clip;
            clip.name = asset->name;
            clip.sourcePath = asset->relativePath;
            const double maxSpan = std::max(outDur - playhead, 0.2);
            const double clipDur =
                std::min(asset->duration > 0.1 ? asset->duration : 5.0, maxSpan);
            clip.timing = OverlayTiming{playhead, std::max(clipDur, 0.1)};
            tl.audioClips.push_back(clip);
            m_store->replaceTimeline(tl, QStringLiteral("添加音频到时间线"));
            if (m_timeline) {
                m_timeline->setTrackVisible(QStringLiteral("audio"), true);
                m_timeline->selectAudioClip(clip.id);
            }
            return;
        }

        if (targetMode == QLatin1String("primary")) {
            const double primaryDur = primarySourceDuration();
            if (primaryDur <= 0.01)
                return;
            Segment seg;
            seg.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
            seg.sourceStart = 0.0;
            seg.sourceDuration = asset->duration > 0.1 ? asset->duration : 5.0;
            seg.playbackRate = 1.0;
            seg.mediaPath = asset->relativePath;
            seg.mediaName = asset->name;
            seg.mediaFileDuration = seg.sourceDuration;
            const auto next = appendPrimarySegment(project.timeline, seg, primaryDur);
            m_store->replaceTimeline(next, QStringLiteral("添加视频到主时间线"));
            if (m_timeline)
                m_timeline->selectPrimarySegment(seg.id);
            return;
        }

        // Default for video: add as PiP overlay VideoClip at playhead.
        auto tl = project.timeline;
        VideoClip clip;
        clip.name = asset->name;
        clip.sourcePath = asset->relativePath;
        const double maxSpan = std::max(outDur - playhead, 0.25);
        const double clipDur = std::min(asset->duration > 0.1 ? asset->duration : 5.0, maxSpan);
        clip.timing = OverlayTiming{playhead, std::max(clipDur, 0.2)};
        clip.position = {0.74, 0.28};
        clip.width = 0.36;
        clip.cornerRadius = 18.0;
        clip.aboveCamera = true;
        tl.videoClips.push_back(clip);
        m_store->replaceTimeline(tl, QStringLiteral("添加画中画视频"));
        if (m_timeline) {
            m_timeline->setTrackVisible(QStringLiteral("overlays"), true);
            m_timeline->selectOverlay(QStringLiteral("video"), clip.id);
        }
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorLibraryController::removeMediaAsset(const QString &assetId) {
    if (!m_store || assetId.isEmpty())
        return;
    try {
        auto tl = m_store->project().timeline;
        tl.mediaAssets.removeIf([&](const ProjectMediaAsset &a) { return a.id == assetId; });
        m_store->replaceTimeline(tl, QStringLiteral("从媒体库移除资源"));
        emit libraryChanged();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

QVariantList EditorLibraryController::builtInSoundtracks() const {
    QVariantList out;
    for (const auto &cue : InteractionSoundBank::builtInSoundtrackCues()) {
        out.append(QVariantMap{
            {QStringLiteral("id"), cue.id},
            {QStringLiteral("title"), cue.title},
            {QStringLiteral("fileName"), cue.fileName},
            {QStringLiteral("isMusic"), cue.isMusic},
            {QStringLiteral("kindLabel"), cue.isMusic ? QStringLiteral("配乐") : QStringLiteral("音效")},
            {QStringLiteral("available"), QFileInfo::exists(cue.resolvedPath)},
        });
    }
    return out;
}

void EditorLibraryController::auditionBuiltInSoundtrack(const QString &cueId) {
    if (cueId.isEmpty()) {
        stopSoundtrackAudition();
        return;
    }
    if (m_auditioningSoundtrackId == cueId) {
        stopSoundtrackAudition();
        return;
    }
    stopSoundtrackAudition();
    QString resolvedPath;
    for (const auto &cue : InteractionSoundBank::builtInSoundtrackCues()) {
        if (cue.id == cueId) {
            resolvedPath = cue.resolvedPath;
            break;
        }
    }
    if (resolvedPath.isEmpty() || !QFileInfo::exists(resolvedPath))
        return;
    m_auditioningSoundtrackId = cueId;
    emit auditionChanged();
#ifdef _WIN32
    const QString platform = QGuiApplication::platformName();
    if (platform != QLatin1String("offscreen") && platform != QLatin1String("minimal")) {
        const QString nativePath = QDir::toNativeSeparators(resolvedPath);
        const QString openCmd = QStringLiteral("open \"%1\" type mpegvideo alias dogsc_mono_audition").arg(nativePath);
        mciSendStringW(reinterpret_cast<LPCWSTR>(openCmd.utf16()), nullptr, 0, nullptr);
        mciSendStringW(L"play dogsc_mono_audition", nullptr, 0, nullptr);
    }
#endif
}

void EditorLibraryController::stopSoundtrackAudition() {
#ifdef _WIN32
    const QString platform = QGuiApplication::platformName();
    if (!m_auditioningSoundtrackId.isEmpty() && platform != QLatin1String("offscreen") &&
        platform != QLatin1String("minimal")) {
        mciSendStringW(L"stop dogsc_mono_audition", nullptr, 0, nullptr);
        mciSendStringW(L"close dogsc_mono_audition", nullptr, 0, nullptr);
    }
#endif
    if (!m_auditioningSoundtrackId.isEmpty()) {
        m_auditioningSoundtrackId.clear();
        emit auditionChanged();
    }
}

QString EditorLibraryController::addBuiltInSoundtrackToTimeline(const QString &cueId) {
    if (!m_store || cueId.isEmpty() || m_packagePath.isEmpty())
        return {};
    std::optional<BuiltInSoundtrackCue> found;
    for (const auto &cue : InteractionSoundBank::builtInSoundtrackCues()) {
        if (cue.id == cueId) {
            found = cue;
            break;
        }
    }
    if (!found || !QFileInfo::exists(found->resolvedPath)) {
        emit errorOccurred(QStringLiteral("未找到内置配乐文件。"));
        return {};
    }
    try {
        auto tl = m_store->project().timeline;
        const QString prefix = QStringLiteral("media/library/score-%1-").arg(found->id);
        QString relPath;
        double duration = 0.0;
        for (const auto &existing : tl.mediaAssets) {
            if (existing.kind == ProjectMediaAsset::Kind::audio &&
                existing.relativePath.startsWith(prefix) &&
                QFileInfo::exists(QDir(m_packagePath).filePath(existing.relativePath))) {
                relPath = existing.relativePath;
                duration = existing.duration;
                break;
            }
        }
        if (relPath.isEmpty()) {
            const QString libDir = QDir(m_packagePath).filePath(QStringLiteral("media/library"));
            QDir().mkpath(libDir);
            const QString shortId =
                QUuid::createUuid().toString(QUuid::WithoutBraces).left(8).toLower();
            const QString fileName =
                QStringLiteral("score-%1-%2.m4a").arg(found->id, shortId);
            relPath = QStringLiteral("media/library/%1").arg(fileName);
            const QString destPath = QDir(m_packagePath).filePath(relPath);
            if (!QFile::copy(found->resolvedPath, destPath)) {
                emit errorOccurred(QStringLiteral("复制内置配乐到工程包失败。"));
                return {};
            }
            if (m_mediaProber) {
                const auto probed = m_mediaProber(destPath);
                if (probed.duration > 0.05)
                    duration = probed.duration;
            }
            if (duration <= 0.05)
                duration = found->isMusic ? 12.0 : 2.5;
            ProjectMediaAsset asset;
            asset.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
            asset.kind = ProjectMediaAsset::Kind::audio;
            asset.name = found->title;
            asset.relativePath = relPath;
            asset.duration = duration;
            tl.mediaAssets.push_back(asset);
        }
        const double outDur =
            m_timeline ? std::max(m_timeline->duration(), 0.2) : std::max(primarySourceDuration(), 0.2);
        const double playhead = m_playback ? std::clamp(m_playback->outputTime(), 0.0, outDur) : 0.0;
        AudioClip clip;
        clip.name = found->title;
        clip.sourcePath = relPath;
        const double maxSpan = std::max(outDur - playhead, 0.2);
        const double clipDur = std::min(duration > 0.1 ? duration : 5.0, maxSpan);
        clip.timing = OverlayTiming{playhead, std::max(clipDur, 0.1)};
        clip.volume = found->isMusic ? 0.35 : 0.65;
        clip.ducksUnderSpeech = found->isMusic;
        tl.audioClips.push_back(clip);
        m_store->replaceTimeline(tl, QStringLiteral("添加内置配乐"));
        if (m_timeline) {
            m_timeline->setTrackVisible(QStringLiteral("audio"), true);
            m_timeline->selectAudioClip(clip.id);
        }
        m_statusMessage = QStringLiteral("已将内置配乐「%1」复制到工程包并加入音频轨").arg(found->title);
        emit libraryChanged();
        return clip.id;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return {};
    }
}

} // namespace dogsc
