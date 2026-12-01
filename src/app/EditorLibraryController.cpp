// Media Library & Multi-Recording Timeline controller (Batch C).
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "EditorLibraryController.h"
#include "EditorTimelineController.h"
#include "core/ProjectEditing.h"
#include "platform/windows/MediaAnalyzer.h"
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QUuid>
#include <algorithm>
#include <cmath>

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
    m_store = nullptr;
    m_media = nullptr;
    m_playback = nullptr;
    m_timeline = nullptr;
    m_packagePath.clear();
    m_isImporting = false;
    emit libraryChanged();
    emit stateChanged();
}

void EditorLibraryController::refresh() {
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
        result.push_back(QVariantMap{
            {QStringLiteral("id"), a.id},
            {QStringLiteral("name"), a.name},
            {QStringLiteral("kind"), kindKeyFor(a.kind)},
            {QStringLiteral("kindLabel"), kindLabelFor(a.kind)},
            {QStringLiteral("relativePath"), a.relativePath},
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
    m_isImporting = true;
    emit stateChanged();
    try {
        const ProjectMediaAsset asset = ProjectMediaExchange::importMediaAssetIntoPackage(
            m_packagePath, filePath, m_mediaProber);
        auto tl = m_store->project().timeline;
        tl.mediaAssets.push_back(asset);
        m_store->replaceTimeline(tl, QStringLiteral("导入媒体到媒体库"));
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

} // namespace dogsc
