// Media Library & Multi-Recording Timeline controller (Batch C).
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "EditorLibraryController.h"
#include "EditorTimelineController.h"
#include "core/InteractionSound.h"
#include "core/ProjectEditing.h"
#include "core/TitleArtworkRenderer.h"
#include "platform/windows/MediaAnalyzer.h"
#include "storage/ProjectStore.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStorageInfo>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <cmath>
#include <exception>
#include <optional>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#endif
#ifdef Q_OS_WIN
#include <winrt/base.h>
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

std::optional<ProjectMediaAsset> findDuplicateMediaAsset(const ProjectTimeline &tl,
                                                         const QString &packagePath,
                                                         const QString &filePath) {
    const QFileInfo srcInfo(filePath);
    const QString srcCanon = srcInfo.canonicalFilePath();
    const QString srcFileName = srcInfo.fileName();
    const QString srcBaseName = srcInfo.completeBaseName();
    const qint64 srcSize = srcInfo.exists() ? srcInfo.size() : -1;

    for (const auto &existing : tl.mediaAssets) {
        const QString existingPath =
            ProjectMediaExchange::resolvePackageMediaPath(packagePath, existing.relativePath);
        const QFileInfo existingInfo(existingPath);
        if (!existingInfo.exists())
            continue;
        const bool sameCanonical =
            !srcCanon.isEmpty() &&
            existingInfo.canonicalFilePath().compare(srcCanon, Qt::CaseInsensitive) == 0;
        const bool sameNameAndSize =
            srcSize > 0 && existingInfo.size() == srcSize &&
            (existing.name.compare(srcBaseName, Qt::CaseInsensitive) == 0 ||
             existing.name.compare(srcFileName, Qt::CaseInsensitive) == 0 ||
             existingInfo.fileName().compare(srcFileName, Qt::CaseInsensitive) == 0);
        if (sameCanonical || sameNameAndSize)
            return existing;
    }
    return std::nullopt;
}
} // namespace

EditorLibraryController::EditorLibraryController(QObject *parent) : QObject(parent) {
    m_videoProber = defaultProbeVideoDuration;
    m_mediaProber = defaultProbeMedia;
}

EditorLibraryController::~EditorLibraryController() {
    ++m_opGeneration;
    m_importQueue.clear();
    m_importingActive = false;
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
    ++m_opGeneration;
    m_importQueue.clear();
    m_importingActive = false;
    m_store = store;
    m_media = media;
    m_playback = playback;
    m_timeline = timeline;
    m_packagePath = std::move(packagePath);
    m_activeFolderId.clear();
    m_trimRanges.clear();
    refreshRecentRecordings();
    emit libraryChanged();
    emit stateChanged();
}

void EditorLibraryController::unbind() {
    ++m_opGeneration;
    m_importQueue.clear();
    m_importingActive = false;
    stopSoundtrackAudition();
    m_store = nullptr;
    m_media = nullptr;
    m_playback = nullptr;
    m_timeline = nullptr;
    m_packagePath.clear();
    m_activeFolderId.clear();
    m_trimRanges.clear();
    m_recentRecordings.clear();
    m_highlightedAssetId.clear();
    m_statusMessage.clear();
    emit recentRecordingsChanged();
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
    const auto primaryTrim = resolvedTrimRange(primaryId, primaryDur);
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
        {QStringLiteral("trimIn"), primaryTrim.first},
        {QStringLiteral("trimOut"), primaryTrim.second},
        {QStringLiteral("hasTrimRange"), m_trimRanges.contains(primaryId)},
    });

    for (const auto &src : project.additionalSources) {
        const auto trim = resolvedTrimRange(src.id, src.duration);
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
            {QStringLiteral("trimIn"), trim.first},
            {QStringLiteral("trimOut"), trim.second},
            {QStringLiteral("hasTrimRange"), m_trimRanges.contains(src.id)},
        });
    }
    return result;
}

QVariantList EditorLibraryController::mediaFolders() const {
    QVariantList result;
    if (!m_store)
        return result;
    const auto &tl = m_store->project().timeline;
    for (const auto &f : tl.mediaFolders) {
        int count = 0;
        for (const auto &a : tl.mediaAssets)
            if (a.folderId && *a.folderId == f.id)
                ++count;
        result.push_back(QVariantMap{
            {QStringLiteral("id"), f.id},
            {QStringLiteral("name"), f.name},
            {QStringLiteral("count"), count},
            {QStringLiteral("active"), m_activeFolderId == f.id},
        });
    }
    return result;
}

void EditorLibraryController::setActiveFolderId(const QString &folderId) {
    if (m_activeFolderId == folderId)
        return;
    m_activeFolderId = folderId;
    emit libraryChanged();
}

QVariantList EditorLibraryController::mediaAssets() const {
    QVariantList result;
    if (!m_store)
        return result;
    for (const auto &a : m_store->project().timeline.mediaAssets) {
        const QString fid = a.folderId.value_or(QString());
        if (!m_activeFolderId.isEmpty() && fid != m_activeFolderId)
            continue;
        const QString res = (a.width > 0 && a.height > 0)
                                ? QStringLiteral("%1×%2").arg(a.width).arg(a.height)
                                : QString{};
        const QString resolved = m_packagePath.isEmpty()
                                     ? a.relativePath
                                     : ProjectMediaExchange::resolvePackageMediaPath(m_packagePath, a.relativePath);
        const bool missing = resolved.isEmpty() || !QFileInfo::exists(resolved);
        const auto trim = resolvedTrimRange(a.id, a.duration);
        result.push_back(QVariantMap{
            {QStringLiteral("id"), a.id},
            {QStringLiteral("name"), a.name},
            {QStringLiteral("kind"), kindKeyFor(a.kind)},
            {QStringLiteral("kindLabel"), kindLabelFor(a.kind)},
            {QStringLiteral("relativePath"), a.relativePath},
            {QStringLiteral("resolvedPath"), resolved},
            {QStringLiteral("folderId"), fid},
            {QStringLiteral("missing"), missing},
            {QStringLiteral("highlighted"), !m_highlightedAssetId.isEmpty() && a.id == m_highlightedAssetId},
            {QStringLiteral("duration"), a.duration},
            {QStringLiteral("durationText"), formatShortDuration(a.duration)},
            {QStringLiteral("resolutionText"), res},
            {QStringLiteral("trimIn"), trim.first},
            {QStringLiteral("trimOut"), trim.second},
            {QStringLiteral("hasTrimRange"), m_trimRanges.contains(a.id)},
        });
    }
    return result;
}

void EditorLibraryController::importRecordingProjectUrl(const QUrl &url) {
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    if (!path.isEmpty())
        importRecordingProject(path);
}

void EditorLibraryController::enqueueImportTask(PendingImportTask task) {
    const bool wasImporting = isImporting();
    m_importQueue.push_back(std::move(task));
    if (!wasImporting)
        emit stateChanged();
    if (!m_importingActive)
        startNextImport();
}

void EditorLibraryController::startNextImport() {
    if (m_importingActive)
        return;
    if (m_importQueue.empty() || !m_store || m_packagePath.isEmpty()) {
        m_importQueue.clear();
        emit stateChanged();
        return;
    }
    const PendingImportTask task = std::move(m_importQueue.front());
    m_importQueue.pop_front();
    m_importingActive = true;
    emit stateChanged();

    const quint64 gen = m_opGeneration;
    const QString expectedPkg = m_packagePath;
    QPointer<EditorLibraryController> weak(this);

    if (task.kind == PendingImportTask::Kind::recordingProject) {
        int nextColor = 0;
        for (const auto &s : m_store->project().additionalSources)
            nextColor = std::max(nextColor, s.colorIndex + 1);
        const VideoDurationProber videoProber = m_videoProber;
        const QString sourceProjectPath = task.path;
        struct Result {
            std::optional<RecordingSource> source;
            QString error;
        };
        auto *watcher = new QFutureWatcher<Result>(this);
        connect(watcher, &QFutureWatcher<Result>::finished, this,
                [weak, watcher, gen, expectedPkg] {
                    const Result res = watcher->result();
                    watcher->deleteLater();
                    if (!weak || weak->m_opGeneration != gen || !weak->m_store ||
                        weak->m_packagePath != expectedPkg) {
                        if (res.source && !res.source->id.isEmpty()) {
                            const QString orphanDir = QDir(expectedPkg).filePath(
                                QStringLiteral("media/sources/%1").arg(res.source->id.toLower()));
                            QDir(orphanDir).removeRecursively();
                        }
                        return;
                    }
                    weak->m_importingActive = false;
                    if (!res.error.isEmpty() || !res.source) {
                        emit weak->errorOccurred(res.error);
                    } else {
                        try {
                            RecorderProject next = weak->m_store->project();
                            int freshColor = 0;
                            for (const auto &s : next.additionalSources)
                                freshColor = std::max(freshColor, s.colorIndex + 1);
                            RecordingSource imported = *res.source;
                            imported.colorIndex = freshColor;
                            next.additionalSources.push_back(imported);
                            if (const auto cmd = ProjectCommand::replacing(weak->m_store->project(), next))
                                weak->m_store->perform(*cmd, QStringLiteral("导入录屏项目"));
                            emit weak->libraryChanged();
                        } catch (const std::exception &e) {
                            emit weak->errorOccurred(QString::fromUtf8(e.what()));
                        }
                    }
                    weak->startNextImport();
                });
        watcher->setFuture(QtConcurrent::run([expectedPkg, sourceProjectPath, nextColor, videoProber]() -> Result {
            try {
                return {ProjectMediaExchange::importRecordingProjectIntoPackage(
                            expectedPkg, sourceProjectPath, nextColor, videoProber),
                        {}};
            } catch (const std::exception &e) {
                return {std::nullopt, QString::fromUtf8(e.what())};
#ifdef Q_OS_WIN
            } catch (const winrt::hresult_error &e) {
                return {std::nullopt, QString::fromWCharArray(e.message().c_str())};
#endif
            } catch (...) {
                return {std::nullopt, QStringLiteral("导入录屏项目时发生未知错误。")};
            }
        }));
        return;
    }

    if (task.kind == PendingImportTask::Kind::mediaFile) {
        const MediaProber mediaProber = m_mediaProber;
        const QString sourceFilePath = task.path;
        struct Result {
            std::optional<ProjectMediaAsset> asset;
            QString error;
        };
        auto *watcher = new QFutureWatcher<Result>(this);
        connect(watcher, &QFutureWatcher<Result>::finished, this,
                [weak, watcher, gen, expectedPkg, sourceFilePath] {
                    const Result res = watcher->result();
                    watcher->deleteLater();
                    if (!weak || weak->m_opGeneration != gen || !weak->m_store ||
                        weak->m_packagePath != expectedPkg) {
                        if (res.asset && !res.asset->relativePath.isEmpty())
                            QFile::remove(QDir(expectedPkg).filePath(res.asset->relativePath));
                        return;
                    }
                    weak->m_importingActive = false;
                    if (!res.error.isEmpty() || !res.asset) {
                        emit weak->errorOccurred(res.error);
                    } else {
                        try {
                            auto tl = weak->m_store->project().timeline;
                            if (const auto dup = findDuplicateMediaAsset(tl, expectedPkg, sourceFilePath)) {
                                if (!res.asset->relativePath.isEmpty())
                                    QFile::remove(QDir(expectedPkg).filePath(res.asset->relativePath));
                                weak->m_highlightedAssetId = dup->id;
                                weak->m_statusMessage =
                                    QStringLiteral("素材「%1」已在媒体库中，已为你定位").arg(dup->name);
                                emit weak->libraryChanged();
                            } else {
                                tl.mediaAssets.push_back(*res.asset);
                                weak->m_store->replaceTimeline(tl, QStringLiteral("导入媒体到媒体库"));
                                weak->m_highlightedAssetId = res.asset->id;
                                weak->m_statusMessage.clear();
                                emit weak->libraryChanged();
                            }
                        } catch (const std::exception &e) {
                            emit weak->errorOccurred(QString::fromUtf8(e.what()));
                        }
                    }
                    weak->startNextImport();
                });
        watcher->setFuture(QtConcurrent::run([expectedPkg, sourceFilePath, mediaProber]() -> Result {
            try {
                return {ProjectMediaExchange::importMediaAssetIntoPackage(
                            expectedPkg, sourceFilePath, mediaProber),
                        {}};
            } catch (const std::exception &e) {
                return {std::nullopt, QString::fromUtf8(e.what())};
#ifdef Q_OS_WIN
            } catch (const winrt::hresult_error &e) {
                return {std::nullopt, QString::fromWCharArray(e.message().c_str())};
#endif
            } catch (...) {
                return {std::nullopt, QStringLiteral("导入媒体文件时发生未知错误。")};
            }
        }));
        return;
    }

    if (task.kind == PendingImportTask::Kind::reconnectAsset) {
        const MediaProber mediaProber = m_mediaProber;
        const QString newFilePath = task.path;
        const QString assetId = task.assetId;
        struct Result {
            std::optional<ProjectMediaAsset> asset;
            QString error;
        };
        auto *watcher = new QFutureWatcher<Result>(this);
        connect(watcher, &QFutureWatcher<Result>::finished, this,
                [weak, watcher, gen, expectedPkg, assetId] {
                    const Result res = watcher->result();
                    watcher->deleteLater();
                    if (!weak || weak->m_opGeneration != gen || !weak->m_store ||
                        weak->m_packagePath != expectedPkg) {
                        if (res.asset && !res.asset->relativePath.isEmpty())
                            QFile::remove(QDir(expectedPkg).filePath(res.asset->relativePath));
                        return;
                    }
                    weak->m_importingActive = false;
                    if (!res.error.isEmpty() || !res.asset) {
                        emit weak->errorOccurred(res.error);
                    } else {
                        try {
                            auto tl = weak->m_store->project().timeline;
                            ProjectMediaAsset *target = nullptr;
                            for (auto &a : tl.mediaAssets) {
                                if (a.id == assetId) {
                                    target = &a;
                                    break;
                                }
                            }
                            if (!target) {
                                if (!res.asset->relativePath.isEmpty())
                                    QFile::remove(QDir(expectedPkg).filePath(res.asset->relativePath));
                            } else {
                                const ProjectMediaAsset &imported = *res.asset;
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
                                weak->m_store->replaceTimeline(tl, QStringLiteral("重新连接媒体素材"));
                                weak->m_highlightedAssetId = assetId;
                                weak->m_statusMessage = QStringLiteral("已重新连接「%1」").arg(target->name);
                                emit weak->libraryChanged();
                            }
                        } catch (const std::exception &e) {
                            emit weak->errorOccurred(QString::fromUtf8(e.what()));
                        }
                    }
                    weak->startNextImport();
                });
        watcher->setFuture(QtConcurrent::run([expectedPkg, newFilePath, mediaProber]() -> Result {
            try {
                return {ProjectMediaExchange::importMediaAssetIntoPackage(
                            expectedPkg, newFilePath, mediaProber),
                        {}};
            } catch (const std::exception &e) {
                return {std::nullopt, QString::fromUtf8(e.what())};
#ifdef Q_OS_WIN
            } catch (const winrt::hresult_error &e) {
                return {std::nullopt, QString::fromWCharArray(e.message().c_str())};
#endif
            } catch (...) {
                return {std::nullopt, QStringLiteral("重新连接媒体素材时发生未知错误。")};
            }
        }));
        return;
    }

    if (task.kind == PendingImportTask::Kind::builtInSoundtrack) {
        const MediaProber mediaProber = m_mediaProber;
        const QString srcPath = task.path;
        const QString cueId = task.soundtrackId;
        const QString cueTitle = task.soundtrackTitle;
        const bool isMusic = task.soundtrackIsMusic;
        const QString clipId = task.preallocatedClipId;
        struct Result {
            QString relPath;
            double duration = 0.0;
            QString error;
        };
        auto *watcher = new QFutureWatcher<Result>(this);
        connect(watcher, &QFutureWatcher<Result>::finished, this,
                [weak, watcher, gen, expectedPkg, cueId, cueTitle, isMusic, clipId] {
                    const Result res = watcher->result();
                    watcher->deleteLater();
                    if (!weak || weak->m_opGeneration != gen || !weak->m_store ||
                        weak->m_packagePath != expectedPkg) {
                        if (!res.relPath.isEmpty())
                            QFile::remove(QDir(expectedPkg).filePath(res.relPath));
                        return;
                    }
                    weak->m_importingActive = false;
                    if (!res.error.isEmpty() || res.relPath.isEmpty()) {
                        emit weak->errorOccurred(res.error);
                    } else {
                        try {
                            auto tl = weak->m_store->project().timeline;
                            const QString prefix = QStringLiteral("media/library/score-%1-").arg(cueId);
                            QString relPath;
                            double duration = res.duration;
                            for (const auto &existing : tl.mediaAssets) {
                                if (existing.kind == ProjectMediaAsset::Kind::audio &&
                                    existing.relativePath.startsWith(prefix) &&
                                    QFileInfo::exists(QDir(expectedPkg).filePath(existing.relativePath))) {
                                    relPath = existing.relativePath;
                                    duration = existing.duration;
                                    break;
                                }
                            }
                            if (!relPath.isEmpty()) {
                                if (relPath != res.relPath)
                                    QFile::remove(QDir(expectedPkg).filePath(res.relPath));
                            } else {
                                relPath = res.relPath;
                                ProjectMediaAsset asset;
                                asset.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
                                asset.kind = ProjectMediaAsset::Kind::audio;
                                asset.name = cueTitle;
                                asset.relativePath = relPath;
                                asset.duration = duration;
                                tl.mediaAssets.push_back(asset);
                            }
                            const double outDur =
                                weak->m_timeline ? std::max(weak->m_timeline->duration(), 0.2)
                                                 : std::max(weak->primarySourceDuration(), 0.2);
                            const double playhead =
                                weak->m_playback ? std::clamp(weak->m_playback->outputTime(), 0.0, outDur)
                                                 : 0.0;
                            AudioClip clip;
                            clip.id = clipId;
                            clip.name = cueTitle;
                            clip.sourcePath = relPath;
                            const double maxSpan = std::max(outDur - playhead, 0.2);
                            const double clipDur = std::min(duration > 0.1 ? duration : 5.0, maxSpan);
                            clip.timing = OverlayTiming{playhead, std::max(clipDur, 0.1)};
                            clip.volume = isMusic ? 0.35 : 0.65;
                            clip.ducksUnderSpeech = isMusic;
                            tl.audioClips.push_back(clip);
                            weak->m_store->replaceTimeline(tl, QStringLiteral("添加内置配乐"));
                            if (weak->m_timeline) {
                                weak->m_timeline->setTrackVisible(QStringLiteral("audio"), true);
                                weak->m_timeline->selectAudioClip(clip.id);
                            }
                            weak->m_statusMessage =
                                QStringLiteral("已将内置配乐「%1」复制到工程包并加入音频轨").arg(cueTitle);
                            emit weak->libraryChanged();
                        } catch (const std::exception &e) {
                            emit weak->errorOccurred(QString::fromUtf8(e.what()));
                        }
                    }
                    weak->startNextImport();
                });
        watcher->setFuture(QtConcurrent::run([expectedPkg, srcPath, cueId, isMusic, mediaProber]() -> Result {
            try {
                const QString libDir = QDir(expectedPkg).filePath(QStringLiteral("media/library"));
                if (!QDir().mkpath(libDir))
                    return {{}, 0.0, QStringLiteral("无法创建工程包媒体目录。")};
                const QFileInfo srcFi(srcPath);
                const QStorageInfo storage(libDir);
                if (storage.isValid() && storage.bytesAvailable() >= 0 &&
                    storage.bytesAvailable() < srcFi.size() + (1024LL * 1024)) {
                    return {{}, 0.0, QStringLiteral("磁盘可用空间不足，无法复制内置配乐。")};
                }
                const QString shortId =
                    QUuid::createUuid().toString(QUuid::WithoutBraces).left(8).toLower();
                const QString fileName = QStringLiteral("score-%1-%2.m4a").arg(cueId, shortId);
                const QString relPath = QStringLiteral("media/library/%1").arg(fileName);
                const QString destPath = QDir(expectedPkg).filePath(relPath);
                const QString tempPath =
                    QDir(libDir).filePath(QStringLiteral(".score-%1.tmp").arg(shortId));
                if (!QFile::copy(srcPath, tempPath) ||
                    !ProjectStore::replaceFileAtomically(tempPath, destPath)) {
                    QFile::remove(tempPath);
                    return {{}, 0.0, QStringLiteral("复制内置配乐到工程包失败。")};
                }
                double duration = 0.0;
                if (mediaProber) {
                    const auto probed = mediaProber(destPath);
                    if (probed.duration > 0.05)
                        duration = probed.duration;
                }
                if (duration <= 0.05)
                    duration = isMusic ? 12.0 : 2.5;
                return {relPath, duration, {}};
            } catch (const std::exception &e) {
                return {{}, 0.0, QString::fromUtf8(e.what())};
#ifdef Q_OS_WIN
            } catch (const winrt::hresult_error &e) {
                return {{}, 0.0, QString::fromWCharArray(e.message().c_str())};
#endif
            } catch (...) {
                return {{}, 0.0, QStringLiteral("复制内置配乐时发生未知错误。")};
            }
        }));
    }
}

void EditorLibraryController::importRecordingProject(const QString &projectPath) {
    if (!m_store || m_packagePath.isEmpty() || projectPath.isEmpty())
        return;
    PendingImportTask task;
    task.kind = PendingImportTask::Kind::recordingProject;
    task.path = projectPath;
    enqueueImportTask(std::move(task));
}

void EditorLibraryController::importMediaFileUrl(const QUrl &url) {
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    if (!path.isEmpty())
        importMediaFile(path);
}

void EditorLibraryController::importMediaFile(const QString &filePath) {
    if (!m_store || m_packagePath.isEmpty() || filePath.isEmpty())
        return;
    if (const auto dup = findDuplicateMediaAsset(m_store->project().timeline, m_packagePath, filePath)) {
        m_highlightedAssetId = dup->id;
        m_statusMessage = QStringLiteral("素材「%1」已在媒体库中，已为你定位").arg(dup->name);
        emit libraryChanged();
        return;
    }
    PendingImportTask task;
    task.kind = PendingImportTask::Kind::mediaFile;
    task.path = filePath;
    enqueueImportTask(std::move(task));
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
    const auto &assets = m_store->project().timeline.mediaAssets;
    const bool exists = std::any_of(assets.begin(), assets.end(),
                                    [&](const ProjectMediaAsset &a) { return a.id == assetId; });
    if (!exists)
        return;
    PendingImportTask task;
    task.kind = PendingImportTask::Kind::reconnectAsset;
    task.path = newFilePath;
    task.assetId = assetId;
    enqueueImportTask(std::move(task));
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
        const auto [trimIn, trimOut] = resolvedTrimRange(sourceId, segDur);
        Segment newSeg;
        newSeg.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
        newSeg.sourceStart = trimIn;
        newSeg.sourceDuration = std::max(trimOut - trimIn, 0.1);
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
        const double effectiveSrc = srcDuration > 0.1 ? srcDuration : 5.0;
        const auto [trimIn, trimOut] = resolvedTrimRange(sourceId, effectiveSrc);
        auto tl = project.timeline;
        VideoClip clip;
        clip.name = clipName;
        clip.sourcePath = relPath;
        clip.sourceStart = trimIn;
        const double maxSpan = std::max(outDur - playhead, 0.25);
        const double clipDur = std::min(std::max(trimOut - trimIn, 0.2), maxSpan);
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

        const double rawDur = asset->duration > 0.1 ? asset->duration : 5.0;
        const auto [trimIn, trimOut] = resolvedTrimRange(asset->id, rawDur);
        const double trimmedSpan = std::max(trimOut - trimIn, 0.1);

        if (asset->kind == ProjectMediaAsset::Kind::audio || targetMode == QLatin1String("audio")) {
            auto tl = project.timeline;
            AudioClip clip;
            clip.name = asset->name;
            clip.sourcePath = asset->relativePath;
            clip.sourceStart = trimIn;
            const double maxSpan = std::max(outDur - playhead, 0.2);
            const double clipDur = std::min(trimmedSpan, maxSpan);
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
            seg.sourceStart = trimIn;
            seg.sourceDuration = trimmedSpan;
            seg.playbackRate = 1.0;
            seg.mediaPath = asset->relativePath;
            seg.mediaName = asset->name;
            seg.mediaFileDuration = rawDur;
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
        clip.sourceStart = trimIn;
        const double maxSpan = std::max(outDur - playhead, 0.25);
        const double clipDur = std::min(trimmedSpan, maxSpan);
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
    const QString prefix = QStringLiteral("media/library/score-%1-").arg(found->id);
    auto tl = m_store->project().timeline;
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
    if (!relPath.isEmpty()) {
        try {
            const double outDur =
                m_timeline ? std::max(m_timeline->duration(), 0.2)
                           : std::max(primarySourceDuration(), 0.2);
            const double playhead =
                m_playback ? std::clamp(m_playback->outputTime(), 0.0, outDur) : 0.0;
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
            m_statusMessage = QStringLiteral("已将内置配乐「%1」加入音频轨").arg(found->title);
            emit libraryChanged();
            return clip.id;
        } catch (const std::exception &e) {
            emit errorOccurred(QString::fromUtf8(e.what()));
            return {};
        }
    }
    const QString clipId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    PendingImportTask task;
    task.kind = PendingImportTask::Kind::builtInSoundtrack;
    task.path = found->resolvedPath;
    task.soundtrackId = found->id;
    task.soundtrackTitle = found->title;
    task.soundtrackIsMusic = found->isMusic;
    task.preallocatedClipId = clipId;
    enqueueImportTask(std::move(task));
    return clipId;
}

std::pair<double, double> EditorLibraryController::resolvedTrimRange(const QString &itemId,
                                                                     double totalDuration) const {
    const double dur = std::max(totalDuration, 0.1);
    auto it = m_trimRanges.constFind(itemId);
    if (it == m_trimRanges.constEnd())
        return {0.0, dur};
    const double inT = std::clamp(it->first, 0.0, std::max(dur - 0.1, 0.0));
    const double outT = std::clamp(it->second, std::min(inT + 0.1, dur), dur);
    return {inT, std::max(outT, inT + 0.05)};
}

QString EditorLibraryController::createMediaFolder(const QString &name) {
    if (!m_store)
        return {};
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return {};
    auto tl = m_store->project().timeline;
    MediaFolder f;
    f.name = trimmed.left(48);
    tl.mediaFolders.push_back(f);
    m_store->replaceTimeline(tl, QStringLiteral("新建媒体文件夹"));
    emit libraryChanged();
    return f.id;
}

bool EditorLibraryController::renameMediaFolder(const QString &folderId, const QString &name) {
    if (!m_store || folderId.isEmpty())
        return false;
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return false;
    auto tl = m_store->project().timeline;
    bool found = false;
    for (auto &f : tl.mediaFolders) {
        if (f.id == folderId) {
            f.name = trimmed.left(48);
            found = true;
            break;
        }
    }
    if (!found)
        return false;
    m_store->replaceTimeline(tl, QStringLiteral("重命名媒体文件夹"));
    emit libraryChanged();
    return true;
}

bool EditorLibraryController::deleteMediaFolder(const QString &folderId) {
    if (!m_store || folderId.isEmpty())
        return false;
    auto tl = m_store->project().timeline;
    const qsizetype before = tl.mediaFolders.size();
    tl.mediaFolders.removeIf([&](const MediaFolder &f) { return f.id == folderId; });
    if (tl.mediaFolders.size() == before)
        return false;
    for (auto &a : tl.mediaAssets) {
        if (a.folderId && *a.folderId == folderId)
            a.folderId.reset();
    }
    if (m_activeFolderId == folderId)
        m_activeFolderId.clear();
    m_store->replaceTimeline(tl, QStringLiteral("删除媒体文件夹"));
    emit libraryChanged();
    return true;
}

bool EditorLibraryController::moveMediaAssetToFolder(const QString &assetId,
                                                     const QString &folderId) {
    if (!m_store || assetId.isEmpty())
        return false;
    auto tl = m_store->project().timeline;
    if (!folderId.isEmpty()) {
        bool folderExists = false;
        for (const auto &f : tl.mediaFolders)
            if (f.id == folderId)
                folderExists = true;
        if (!folderExists)
            return false;
    }
    bool moved = false;
    for (auto &a : tl.mediaAssets) {
        if (a.id == assetId) {
            if (folderId.isEmpty())
                a.folderId.reset();
            else
                a.folderId = folderId;
            moved = true;
            break;
        }
    }
    if (!moved)
        return false;
    m_store->replaceTimeline(tl, QStringLiteral("移动媒体素材到文件夹"));
    emit libraryChanged();
    return true;
}

void EditorLibraryController::setAssetTrimRange(const QString &itemId, double inTime,
                                                double outTime) {
    if (itemId.isEmpty() || !std::isfinite(inTime) || !std::isfinite(outTime))
        return;
    const double cleanIn = std::max(0.0, inTime);
    const double cleanOut = std::max(cleanIn + 0.1, outTime);
    m_trimRanges[itemId] = {cleanIn, cleanOut};
    emit libraryChanged();
}

void EditorLibraryController::clearAssetTrimRange(const QString &itemId) {
    if (m_trimRanges.remove(itemId) > 0)
        emit libraryChanged();
}

QVariantMap EditorLibraryController::assetTrimRange(const QString &itemId) const {
    auto it = m_trimRanges.constFind(itemId);
    if (it == m_trimRanges.constEnd()) {
        return QVariantMap{{QStringLiteral("hasRange"), false},
                           {QStringLiteral("inTime"), 0.0},
                           {QStringLiteral("outTime"), 0.0}};
    }
    return QVariantMap{{QStringLiteral("hasRange"), true},
                       {QStringLiteral("inTime"), it->first},
                       {QStringLiteral("outTime"), it->second}};
}

void EditorLibraryController::setRecentRecordingsRoot(const QString &rootFolder) {
    if (m_recentRecordingsRoot == rootFolder)
        return;
    m_recentRecordingsRoot = rootFolder;
    refreshRecentRecordings();
}

void EditorLibraryController::refreshRecentRecordings() {
    QVariantList out;
    const QString rootPath =
        !m_recentRecordingsRoot.isEmpty()
            ? m_recentRecordingsRoot
            : (m_packagePath.isEmpty() ? QString() : QFileInfo(m_packagePath).absolutePath());
    if (rootPath.isEmpty() || !QDir(rootPath).exists()) {
        m_recentRecordings = out;
        emit recentRecordingsChanged();
        return;
    }
    const QString currentCanonical = m_packagePath.isEmpty()
                                         ? QString()
                                         : QFileInfo(m_packagePath).canonicalFilePath();
    QDir rootDir(rootPath);
    const auto entries = rootDir.entryInfoList(
        QStringList{QStringLiteral("*.dogscproject"), QStringLiteral("*.dogsc")},
        QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
    constexpr qint64 kMaxRecentJsonBytes = 4LL * 1024 * 1024;
    for (const QFileInfo &entry : entries) {
        const QString pkgPath = entry.absoluteFilePath();
        if (!currentCanonical.isEmpty() &&
            entry.canonicalFilePath().compare(currentCanonical, Qt::CaseInsensitive) == 0)
            continue;
        const QDir pkgDir(pkgPath);
        QString jsonPath = pkgDir.filePath(QStringLiteral("project.json"));
        if (!QFileInfo::exists(jsonPath))
            jsonPath = pkgDir.filePath(QStringLiteral("project.previous.json"));
        if (!QFileInfo::exists(jsonPath))
            continue;
        QString title = entry.completeBaseName();
        bool hasCamera = false;
        QString durationText;
        QFile f(jsonPath);
        if (f.open(QIODevice::ReadOnly) && f.size() <= kMaxRecentJsonBytes) {
            const auto doc = QJsonDocument::fromJson(f.read(kMaxRecentJsonBytes));
            if (doc.isObject()) {
                const auto obj = doc.object();
                if (const QString t = obj.value(QStringLiteral("title")).toString().trimmed();
                    !t.isEmpty())
                    title = t;
                const auto mediaObj = obj.value(QStringLiteral("media")).toObject();
                hasCamera = mediaObj.contains(QStringLiteral("camera")) &&
                            mediaObj.value(QStringLiteral("camera")).isObject();
            }
        }
        out.push_back(QVariantMap{
            {QStringLiteral("path"), pkgPath},
            {QStringLiteral("title"), title},
            {QStringLiteral("modifiedText"),
             entry.lastModified().toString(QStringLiteral("MM-dd HH:mm"))},
            {QStringLiteral("durationText"), durationText},
            {QStringLiteral("hasCamera"), hasCamera},
        });
        if (out.size() >= 12)
            break;
    }
    m_recentRecordings = out;
    emit recentRecordingsChanged();
}

void EditorLibraryController::importRecentRecording(const QString &projectPath) {
    if (projectPath.trimmed().isEmpty())
        return;
    importRecordingProject(projectPath);
}

QVariantList EditorLibraryController::titlePresets() const {
    QVariantList out;
    for (const auto &p : TitleArtworkRenderer::builtInPresets()) {
        out.push_back(QVariantMap{
            {QStringLiteral("id"), p.id},
            {QStringLiteral("name"), p.name},
            {QStringLiteral("sampleText"), p.defaultSpec.text},
            {QStringLiteral("accentHex"), p.defaultSpec.accentColor.hexString()},
        });
    }
    return out;
}

QString EditorLibraryController::insertTitlePreset(const QString &presetId, const QString &text) {
    if (!m_store || m_packagePath.isEmpty())
        return {};
    try {
        const EditableTitleSpec spec = TitleArtworkRenderer::defaultSpecForPreset(presetId, text);
        StickerClip clip;
        clip.titleSpec = spec;
        clip.relativePath = QStringLiteral("media/titles/%1.png").arg(clip.id.toLower());
        const QString absPath = QDir(m_packagePath).filePath(clip.relativePath);
        if (!TitleArtworkRenderer::writePng(spec, absPath)) {
            emit errorOccurred(QStringLiteral("生成标题贴图失败。"));
            return {};
        }
        const double outDur =
            m_timeline ? std::max(m_timeline->duration(), 0.2) : std::max(primarySourceDuration(), 0.2);
        const double playhead = m_playback ? std::clamp(m_playback->outputTime(), 0.0, outDur) : 0.0;
        const double dur = std::min(3.5, std::max(outDur - playhead, 0.25));
        clip.timing = OverlayTiming{playhead, std::max(dur, 0.2)};
        clip.position = {0.5, 0.26};
        clip.width = 0.54;
        clip.cornerRadius = 0.0;
        clip.shadowOpacity = 0.0;
        clip.backdropBlur = 0.0;
        clip.aboveCamera = true;
        auto tl = m_store->project().timeline;
        tl.stickerClips.push_back(clip);
        m_store->replaceTimeline(tl, QStringLiteral("添加可编辑标题"));
        if (m_timeline) {
            m_timeline->setTrackVisible(QStringLiteral("overlays"), true);
            m_timeline->selectOverlay(QStringLiteral("sticker"), clip.id);
        }
        m_statusMessage = QStringLiteral("已添加可编辑标题「%1」").arg(spec.text);
        emit libraryChanged();
        return clip.id;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return {};
    }
}

} // namespace dogsc
