// Ports DogSCApp/EditorExportViews.swift (EditorExportEstimate + ExportSheet
// state machine) wired to VideoExporter and EditorExportRequestBuilder.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "EditorExportController.h"
#include "EditorWindowController.h"
#include "core/ExportPolicy.h"
#include "export/PreparedVideoCache.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <cmath>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace dogsc {
namespace {

QString trText(const char *s) {
    return QCoreApplication::translate("DogSC", s);
}

QString resolutionId(CanvasResolution r) {
    switch (r) {
    case CanvasResolution::source: return QStringLiteral("source");
    case CanvasResolution::fullHD: return QStringLiteral("1080p");
    case CanvasResolution::quadHD: return QStringLiteral("1440p");
    case CanvasResolution::ultraHD: return QStringLiteral("4K");
    }
    return QStringLiteral("source");
}

CanvasResolution resolutionFromId(const QString &id) {
    if (id == QLatin1String("1080p")) return CanvasResolution::fullHD;
    if (id == QLatin1String("1440p")) return CanvasResolution::quadHD;
    if (id == QLatin1String("4K")) return CanvasResolution::ultraHD;
    return CanvasResolution::source;
}

} // namespace

std::optional<EditorExportEstimate>
EditorExportEstimate::make(const ProjectTimelineMediaPlan &mediaPlan, QSizeF sourceDisplaySize,
                           const RecorderProject &project, ExportOutputKind outputKind,
                           bool includesAudio, std::optional<MediaTimeRange> outputRange,
                           ExportVideoCodec defaultCodec, ExportQuality defaultQuality) {
    const double dur = outputRange ? outputRange->duration : mediaPlan.primary.outputDuration();
    if (!std::isfinite(dur) || dur <= 0.0)
        return std::nullopt;
    qint64 totalBps = 0;
    if (outputKind == ExportOutputKind::audio) {
        if (!includesAudio)
            return std::nullopt;
        totalBps = exportAudioBitrate;
    } else {
        if (!std::isfinite(sourceDisplaySize.width()) || !std::isfinite(sourceDisplaySize.height()) ||
            sourceDisplaySize.width() <= 0.0 || sourceDisplaySize.height() <= 0.0)
            return std::nullopt;
        const double srcAspect = sourceDisplaySize.width() / sourceDisplaySize.height();
        const auto crop = project.canvas.crop.clamped();
        const double croppedAspect = srcAspect * crop.width / crop.height;
        const QSize srcPx(std::max(int(std::lround(sourceDisplaySize.width())), 2),
                          std::max(int(std::lround(sourceDisplaySize.height())), 2));
        const QSize requestedDims = project.canvas.pixelDimensions(project.exportSettings.resolution,
                                                                   croppedAspect, srcPx);
        const QSize dims = project.exportSettings.outputDimensions(requestedDims, defaultCodec);
        const auto codec = project.exportSettings.resolvedVideoCodec(defaultCodec);
        const auto quality = project.exportSettings.resolvedQuality(defaultQuality);
        totalBps = qint64(exportDeliveryVideoBitrate(dims.width(), dims.height(),
                                                     project.exportSettings.frameRate, codec,
                                                     quality)) +
                   (includesAudio ? exportAudioBitrate : 0);
    }
    const double bytes = double(totalBps) * dur / 8.0;
    if (!std::isfinite(bytes) || bytes < 0.0 || bytes > double(std::numeric_limits<qint64>::max()))
        return std::nullopt;
    return EditorExportEstimate{dur, qint64(bytes)};
}

EditorExportController::EditorExportController(EditorWindowController *owner,
                                               AppPreferences *preferences,
                                               std::function<void(const QString &)> revealPath,
                                               QObject *parent)
    : QObject(parent), m_owner(owner), m_preferences(preferences),
      m_revealPath(std::move(revealPath)), m_exporter(std::make_unique<VideoExporter>(this)) {
    m_exporter->setCompletionSound([this] {
#ifdef _WIN32
        const bool play = !m_preferences || m_preferences->exportCompletionSoundEnabled();
        if (play)
            MessageBeep(MB_OK);
#endif
    });
    if (m_preferences) {
        connect(m_preferences, &AppPreferences::changed, this, [this](const QString &key) {
            if (key == QLatin1String("export.default-video-codec") ||
                key == QLatin1String("export.default-quality"))
                emit stateChanged();
        });
    }
    connect(m_exporter.get(), &VideoExporter::changed, this, &EditorExportController::stateChanged);
    connect(m_exporter.get(), &VideoExporter::finished, this, [this] {
        if (m_exporter && !m_exporter->lastExportPath().isEmpty() && m_exporter->errorMessage().isEmpty() &&
            !m_activeExportFingerprint.isEmpty() && m_preferences && m_preferences->exportCacheEnabled()) {
            const QString fp = m_activeExportFingerprint;
            const QString exportedPath = m_exporter->lastExportPath();
            const qint64 limitBytes = qint64(m_preferences->exportCacheLimitMB()) * 1024LL * 1024LL;
            const QString projectTag = PreparedVideoCache::projectTagForPackage(m_packagePath);
            const QString cacheDir = PreparedVideoCache::defaultCacheDirectory();
            (void)QtConcurrent::run([fp, exportedPath, limitBytes, projectTag, cacheDir] {
                try {
                    PreparedVideoCache cache(cacheDir);
                    cache.store(fp, exportedPath, limitBytes, projectTag);
                } catch (...) {
                }
            });
        }
        m_activeExportFingerprint.clear();
        emit stateChanged();
    });
}

EditorExportController::~EditorExportController() {
    unbind();
}

void EditorExportController::bind(EditorStore *store, EditorMediaSession *media,
                                  QString packagePath) {
    unbind();
    m_store = store;
    m_media = media;
    m_packagePath = std::move(packagePath);
    m_open = false;
    m_customBaseName.reset();
    m_outputNameError.clear();
    m_requestErrorMessage.clear();
    m_activeExportFingerprint.clear();
    m_cachedCompletedPath.clear();
    m_exporter->resetResultForNewEditorSession();
    if (m_store) {
        connect(m_store, &EditorStore::committed, this, [this] {
            resetCompletionIfNeeded();
            if (!m_customBaseName && m_outputKind == ExportOutputKind::video && !isExporting())
                refreshSuggestedOutputPath();
            emit stateChanged();
        });
    }
    if (m_media) {
        connect(m_media, &EditorMediaSession::stateChanged, this,
                &EditorExportController::stateChanged);
    }
    emit stateChanged();
}

void EditorExportController::unbind() {
    if (m_cacheCopyCancelled)
        m_cacheCopyCancelled->store(true);
    ++m_cacheOpGeneration;
    m_isCacheCopying = false;
    if (m_exporter && m_exporter->isExporting())
        m_exporter->cancelExport();
    if (m_store)
        disconnect(m_store, nullptr, this, nullptr);
    if (m_media)
        disconnect(m_media, nullptr, this, nullptr);
    m_store = nullptr;
    m_media = nullptr;
    m_packagePath.clear();
    m_open = false;
    emit stateChanged();
}

QString EditorExportController::projectDisplayName() const {
    return m_owner ? m_owner->projectTitle() : trText("未命名录制");
}

QString EditorExportController::suggestedProjectName() const {
    if (!m_scope.outputRange())
        return projectDisplayName();
    return projectDisplayName() + QStringLiteral("-") + trText("选区");
}

QString EditorExportController::rangeSummaryText() const {
    const auto r = m_scope.outputRange();
    if (!r)
        return {};
    return QStringLiteral("%1 – %2  ·  %3 %4")
        .arg(formatExportTimecode(r->start), formatExportTimecode(r->end()), trText("时长"),
             formatExportTimecode(r->duration));
}

QString EditorExportController::outputKind() const {
    return m_outputKind == ExportOutputKind::audio ? QStringLiteral("audio") : QStringLiteral("video");
}

QString EditorExportController::fileExtension() const {
    return exportFileExtension(m_outputKind);
}

QString EditorExportController::outputBaseName() const {
    if (m_selectedOutputPath.isEmpty())
        return projectDisplayName();
    return QFileInfo(m_selectedOutputPath).completeBaseName();
}

QString EditorExportController::outputDirectory() const {
    if (!m_selectedOutputPath.isEmpty())
        return QDir::toNativeSeparators(QFileInfo(m_selectedOutputPath).absolutePath());
    if (m_outputDirectory)
        return QDir::toNativeSeparators(*m_outputDirectory);
    if (m_preferences)
        return QDir::toNativeSeparators(m_preferences->exportDirectory());
    return {};
}

ExportVideoCodec EditorExportController::defaultVideoCodec() const {
    return m_preferences ? m_preferences->defaultExportVideoCodec() : ExportVideoCodec::h264;
}

ExportQuality EditorExportController::defaultQuality() const {
    return m_preferences ? m_preferences->defaultExportQuality() : ExportQuality::high;
}

ExportVideoCodec EditorExportController::resolvedVideoCodec() const {
    if (!m_store)
        return defaultVideoCodec();
    return m_store->project().exportSettings.resolvedVideoCodec(defaultVideoCodec());
}

ExportQuality EditorExportController::resolvedQuality() const {
    if (!m_store)
        return defaultQuality();
    return m_store->project().exportSettings.resolvedQuality(defaultQuality());
}

QString EditorExportController::resolution() const {
    if (!m_store)
        return QStringLiteral("source");
    return resolutionId(m_store->project().exportSettings.resolution);
}

int EditorExportController::frameRate() const {
    return m_store ? m_store->project().exportSettings.frameRate : 60;
}

QString EditorExportController::videoCodec() const {
    return resolvedVideoCodec() == ExportVideoCodec::hevc ? QStringLiteral("hevc")
                                                          : QStringLiteral("h264");
}

QString EditorExportController::videoCodecLabel() const {
    return exportVideoCodecLabel(resolvedVideoCodec());
}

QString EditorExportController::quality() const {
    switch (resolvedQuality()) {
    case ExportQuality::compact: return QStringLiteral("compact");
    case ExportQuality::maximum: return QStringLiteral("maximum");
    case ExportQuality::high: break;
    }
    return QStringLiteral("high");
}

QString EditorExportController::qualityLabel() const {
    return trText(resolvedQuality() == ExportQuality::compact   ? "体积优先"
                  : resolvedQuality() == ExportQuality::maximum ? "极致"
                                                                : "高质量");
}

QString EditorExportController::qualityDetail() const {
    return trText(resolvedQuality() == ExportQuality::compact   ? "文件更小，适合快速分享"
                  : resolvedQuality() == ExportQuality::maximum ? "保留更多细节，文件更大"
                                                                : "兼顾画质和文件大小");
}

bool EditorExportController::matchesDefaultExportSpec() const {
    return resolvedVideoCodec() == defaultVideoCodec() && resolvedQuality() == defaultQuality();
}

QString EditorExportController::dimensionsText() const {
    if (!m_media || !m_store)
        return trText("准备中");
    const QSizeF src = m_media->sourceDisplaySize();
    if (src.width() <= 0 || src.height() <= 0)
        return trText("准备中");
    const auto &canvas = m_store->project().canvas;
    const auto crop = canvas.crop.clamped();
    const double aspect = (src.width() / src.height()) * crop.width / crop.height;
    const QSize srcPx(std::max(int(std::lround(src.width())), 2),
                      std::max(int(std::lround(src.height())), 2));
    const QSize requestedDims =
        canvas.pixelDimensions(m_store->project().exportSettings.resolution, aspect, srcPx);
    const QSize dims =
        m_store->project().exportSettings.outputDimensions(requestedDims, defaultVideoCodec());
    return QStringLiteral("%1 × %2").arg(dims.width()).arg(dims.height());
}

QString EditorExportController::durationText() const {
    const double dur =
        m_scope.outputRange() ? m_scope.outputRange()->duration : (m_media ? m_media->outputDuration() : 0.0);
    return formatExportTimecode(dur);
}

QString EditorExportController::estimatedSizeText() const {
    if (!m_media || !m_store)
        return {};
    const auto *plan = m_media->mediaPlan();
    if (!plan)
        return {};
    const auto est = EditorExportEstimate::make(
        *plan, m_media->sourceDisplaySize(), m_store->project(), m_outputKind,
        preparedMixHasAudio(), m_scope.outputRange(), defaultVideoCodec(), defaultQuality());
    if (!est)
        return {};
    return trText("预计大小 · 约 %1").arg(formatByteCount(est->byteCount));
}

QString EditorExportController::summaryText() const {
    const QString time = durationText();
    if (m_outputKind == ExportOutputKind::audio)
        return QStringLiteral("M4A · %1").arg(time);
    return QStringLiteral("%1 px · %2 fps · %3 · %4 · %5 · MP4")
        .arg(dimensionsText())
        .arg(frameRate())
        .arg(videoCodecLabel(), qualityLabel(), time);
}

bool EditorExportController::preparedMixHasAudio() const {
    if (!m_media)
        return false;
    const auto inv = m_media->inventories();
    if (inv.source.hasAudio() || inv.microphone.hasAudio())
        return true;
    if (m_store) {
        for (const auto &c : m_store->project().timeline.audioClips)
            if (!c.isMuted && c.volume > 1e-6 && c.timing.duration > 0)
                return true;
    }
    return false;
}

bool EditorExportController::mediaReady() const {
    if (!m_media || !m_store)
        return false;
    if (m_media->lifecycle() != EditorMediaLifecycle::ready)
        return false;
    const auto &prepared = m_media->prepared();
    if (!prepared)
        return false;
    return prepared->request.sourceSequence == m_store->project().timeline.sourceSequence;
}

QString EditorExportController::mediaErrorMessage() const {
    return m_media ? m_media->errorMessage() : QString{};
}

QString EditorExportController::disabledExportReason() const {
    if (isExporting())
        return {};
    if (!mediaReady()) {
        return mediaErrorMessage().isEmpty() ? trText("预览素材准备完成后即可导出")
                                             : trText("请先解决上方的素材错误");
    }
    if (!m_outputNameError.isEmpty())
        return m_outputNameError;
    if (m_selectedOutputPath.isEmpty())
        return trText("请先选择保存位置");
    if (m_outputKind == ExportOutputKind::audio && !preparedMixHasAudio())
        return trText("当前剪辑没有可导出的声音");
    return {};
}

bool EditorExportController::canStartExport() const {
    return !isExporting() && disabledExportReason().isEmpty();
}

bool EditorExportController::canDirectCopyRaw() const {
    if (!m_store || !m_media || !mediaReady())
        return false;
    if (m_outputKind != ExportOutputKind::video || m_scope.outputRange().has_value())
        return false;
    const auto &prepared = m_media->prepared();
    if (!prepared || !prepared->request.source)
        return false;
    const QFileInfo srcInfo(prepared->request.source->path);
    if (!srcInfo.isFile() ||
        srcInfo.suffix().compare(QStringLiteral("mp4"), Qt::CaseInsensitive) != 0)
        return false;
    const auto &project = m_store->project();
    const auto &tl = project.timeline;
    if (tl.sourceSequence.segments.has_value())
        return false;
    const auto crop = project.canvas.crop.clamped();
    if (std::abs(crop.x) > 1e-5 || std::abs(crop.y) > 1e-5 ||
        std::abs(crop.width - 1.0) > 1e-5 || std::abs(crop.height - 1.0) > 1e-5)
        return false;
    if (project.openingSequence.isEnabled)
        return false;
    if (!tl.zoomClips.isEmpty() || !tl.screenMotionClips.isEmpty() ||
        !tl.cameraMotionClips.isEmpty() || !tl.mosaicClips.isEmpty() ||
        !tl.stickerClips.isEmpty() || !tl.audioClips.isEmpty() || !tl.videoClips.isEmpty() ||
        !tl.subtitleCues.isEmpty() || !tl.animationClips.isEmpty() ||
        !tl.segmentSceneStyles.isEmpty() || !tl.segmentTransitions.isEmpty() ||
        !tl.primarySegmentAudioOverrides.isEmpty())
        return false;
    const RequiredProjectMedia required(project);
    if (required.cameraVideo || required.microphoneAudio)
        return false;
    return true;
}

QString EditorExportController::exportActionTitle() const {
    if (!m_scope.outputRange()) {
        return m_outputKind == ExportOutputKind::video ? trText("开始导出视频")
                                                       : trText("开始导出音频");
    }
    return m_outputKind == ExportOutputKind::video ? trText("开始导出选区视频")
                                                   : trText("开始导出选区音频");
}

bool EditorExportController::isExporting() const {
    return m_isCacheCopying || (m_exporter && m_exporter->isExporting());
}

double EditorExportController::exportProgress() const {
    if (m_isCacheCopying)
        return 0.5;
    return m_exporter ? std::clamp(m_exporter->exportProgress(), 0.0, 0.99) : 0.0;
}

QString EditorExportController::statusTitle() const {
    if (m_isCacheCopying)
        return trText("正在复制缓存视频…");
    return m_exporter ? m_exporter->status().title() : QString{};
}

QString EditorExportController::elapsedLabel() const {
    return m_exporter ? m_exporter->status().elapsedLabel() : QString{};
}

QString EditorExportController::remainingLabel() const {
    return m_exporter ? m_exporter->status().remainingLabel() : QString{};
}

QString EditorExportController::cacheReuseText() const {
    if (!m_cachedCompletedPath.isEmpty())
        return trText("已复用缓存 100%");
    if (m_exporter && m_exporter->cacheReuseRatio() > 0.0) {
        const int pct = std::clamp(int(std::lround(m_exporter->cacheReuseRatio() * 100.0)), 1, 100);
        return trText("已复用缓存 %1%").arg(pct);
    }
    return {};
}

QString EditorExportController::completedExportPath() const {
    if (m_isCacheCopying || !m_exporter || m_exporter->isExporting() ||
        !m_exporter->errorMessage().isEmpty() || !m_requestErrorMessage.isEmpty())
        return {};
    if (!m_cachedCompletedPath.isEmpty())
        return m_cachedCompletedPath;
    return m_exporter->lastExportPath();
}

QString EditorExportController::errorMessage() const {
    if (m_exporter && !m_exporter->errorMessage().isEmpty())
        return m_exporter->errorMessage();
    return m_requestErrorMessage;
}

QString EditorExportController::normalizedOutputFileName(const QString &text) {
    QString name = text.trimmed();
    for (const QString &ext : {QStringLiteral("mp4"), QStringLiteral("m4a")}) {
        const QString suffix = QLatin1Char('.') + ext;
        if (name.endsWith(suffix, Qt::CaseInsensitive)) {
            name.chop(suffix.size());
            break;
        }
    }
    return name.trimmed();
}

QString EditorExportController::validateOutputFileName(const QString &text) {
    const QString name = normalizedOutputFileName(text);
    if (name.isEmpty())
        return trText("请输入文件名。");
    if (name == QLatin1String(".") || name == QLatin1String(".."))
        return trText("文件名不能是 . 或 ..。");
    static const QString kForbidden = QStringLiteral("/\\:*?\"<>|\r\n");
    for (const QChar ch : name) {
        if (kForbidden.contains(ch) || ch.category() == QChar::Other_Control)
            return trText("文件名不能包含非法字符或换行。");
    }
    return {};
}

QString EditorExportController::formatByteCount(qint64 bytes) {
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    const double kb = double(bytes) / 1024.0;
    if (kb < 1024.0)
        return QStringLiteral("%1 KB").arg(kb, 0, 'f', 1);
    const double mb = kb / 1024.0;
    if (mb < 1024.0)
        return QStringLiteral("%1 MB").arg(mb, 0, 'f', 1);
    return QStringLiteral("%1 GB").arg(mb / 1024.0, 0, 'f', 2);
}

QString EditorExportController::formatExportTimecode(double seconds) {
    const double safe = std::max(std::isfinite(seconds) ? seconds : 0.0, 0.0);
    const int mins = int(safe) / 60;
    const double rem = safe - double(mins * 60);
    return QStringLiteral("%1:%2").arg(mins).arg(rem, 5, 'f', 2, QLatin1Char('0'));
}

void EditorExportController::openFullExport() {
    if (!m_store)
        return;
    m_scope = EditorExportScope::fullProject();
    m_customBaseName.reset();
    m_outputNameError.clear();
    m_requestErrorMessage.clear();
    m_exporter->resetResultForNewExportSelection();
    refreshSuggestedOutputPath();
    m_open = true;
    emit stateChanged();
}

void EditorExportController::openRangeExport() {
    if (!m_store || !m_media)
        return;
    const auto sel = m_store->selection();
    const auto *plan = m_media->mediaPlan();
    if (!plan || !sel || sel->kind != EditorSelection::Kind::primarySegment) {
        openFullExport();
        return;
    }
    QSet<QString> ids;
    if (m_owner && m_owner->timeline())
        ids = m_owner->timeline()->selectedPrimaryIds();
    if (ids.isEmpty())
        ids.insert(sel->id);

    bool found = false;
    double rangeStart = 0.0;
    double rangeEnd = 0.0;
    int count = 0;
    for (const auto &seg : plan->timeline.segments()) {
        if (!ids.contains(seg.id))
            continue;
        if (!found) {
            rangeStart = seg.outputStart;
            rangeEnd = seg.outputEnd();
            found = true;
        } else {
            rangeStart = std::min(rangeStart, seg.outputStart);
            rangeEnd = std::max(rangeEnd, seg.outputEnd());
        }
        ++count;
    }
    if (found && count > 0) {
        if (auto range = MediaTimeRange::create(rangeStart, std::max(rangeEnd - rangeStart, 0.0))) {
            m_scope = EditorExportScope::timelineRange(*range, count);
            m_customBaseName.reset();
            m_outputNameError.clear();
            m_requestErrorMessage.clear();
            m_exporter->resetResultForNewExportSelection();
            refreshSuggestedOutputPath();
            m_open = true;
            emit stateChanged();
            return;
        }
    }
    openFullExport();
}

void EditorExportController::closeSheet() {
    if (isExporting())
        return;
    if (!m_open)
        return;
    m_open = false;
    emit stateChanged();
}

void EditorExportController::setOutputKind(const QString &kind) {
    if (isExporting())
        return;
    const auto next =
        kind == QLatin1String("audio") ? ExportOutputKind::audio : ExportOutputKind::video;
    if (next == m_outputKind)
        return;
    m_outputKind = next;
    m_exporter->resetResultForNewExportSelection();
    refreshSuggestedOutputPath();
    emit stateChanged();
}

void EditorExportController::setResolution(const QString &resolutionId) {
    if (!m_store || isExporting())
        return;
    auto settings = m_store->project().exportSettings;
    settings.resolution = resolutionFromId(resolutionId);
    try {
        m_store->replaceExportSettings(settings, QStringLiteral("调整导出分辨率"));
        m_requestErrorMessage.clear();
    } catch (const std::exception &e) {
        m_requestErrorMessage = QString::fromUtf8(e.what());
    }
    emit stateChanged();
}

void EditorExportController::setFrameRate(int fps) {
    if (!m_store || isExporting())
        return;
    if (!isSupportedFrameRate(fps))
        return;
    auto settings = m_store->project().exportSettings;
    settings.frameRate = fps;
    try {
        m_store->replaceExportSettings(settings, QStringLiteral("调整导出帧率"));
        m_requestErrorMessage.clear();
    } catch (const std::exception &e) {
        m_requestErrorMessage = QString::fromUtf8(e.what());
    }
    emit stateChanged();
}

void EditorExportController::setVideoCodec(const QString &codecId) {
    if (!m_store || isExporting())
        return;
    ExportVideoCodec next = ExportVideoCodec::h264;
    if (codecId == QLatin1String("hevc"))
        next = ExportVideoCodec::hevc;
    else if (codecId != QLatin1String("h264"))
        return;
    auto settings = m_store->project().exportSettings;
    settings.videoCodec = next;
    try {
        m_store->replaceExportSettings(settings, QStringLiteral("调整导出编码"));
        m_requestErrorMessage.clear();
    } catch (const std::exception &e) {
        m_requestErrorMessage = QString::fromUtf8(e.what());
    }
    emit stateChanged();
}

void EditorExportController::setQuality(const QString &qualityId) {
    if (!m_store || isExporting())
        return;
    ExportQuality next = ExportQuality::high;
    if (qualityId == QLatin1String("compact"))
        next = ExportQuality::compact;
    else if (qualityId == QLatin1String("maximum"))
        next = ExportQuality::maximum;
    else if (qualityId != QLatin1String("high"))
        return;
    auto settings = m_store->project().exportSettings;
    settings.quality = next;
    try {
        m_store->replaceExportSettings(settings, QStringLiteral("调整导出质量"));
        m_requestErrorMessage.clear();
    } catch (const std::exception &e) {
        m_requestErrorMessage = QString::fromUtf8(e.what());
    }
    emit stateChanged();
}

void EditorExportController::saveCurrentAsDefaultExportSpec() {
    if (!m_preferences || isExporting())
        return;
    m_preferences->setDefaultExportVideoCodec(resolvedVideoCodec());
    m_preferences->setDefaultExportQuality(resolvedQuality());
    emit stateChanged();
}

bool EditorExportController::setOutputBaseName(const QString &name) {
    if (isExporting())
        return false;
    const QString err = validateOutputFileName(name);
    m_outputNameError = err;
    if (!err.isEmpty()) {
        emit stateChanged();
        return false;
    }
    m_customBaseName = normalizedOutputFileName(name);
    resetCompletionIfNeeded();
    refreshSuggestedOutputPath();
    emit stateChanged();
    return !m_selectedOutputPath.isEmpty();
}

void EditorExportController::setOutputDirectoryUrl(const QUrl &url) {
    setOutputDirectory(url.isLocalFile() ? url.toLocalFile() : url.toString());
}

void EditorExportController::setOutputDirectory(const QString &folderPath) {
    if (isExporting() || folderPath.isEmpty())
        return;
    m_outputDirectory = folderPath;
    if (m_preferences)
        m_preferences->rememberExportDirectory(folderPath);
    resetCompletionIfNeeded();
    refreshSuggestedOutputPath();
    emit stateChanged();
}

void EditorExportController::refreshSuggestedOutputPath() {
    if (!m_store)
        return;
    const QString dir = m_outputDirectory.value_or(
        m_preferences ? m_preferences->exportDirectory()
                      : QStandardPaths::writableLocation(QStandardPaths::MoviesLocation));
    try {
        if (m_customBaseName) {
            m_selectedOutputPath =
                EditorExportRequestBuilder::makeOutputPath(dir, *m_customBaseName, m_outputKind);
        } else {
            m_selectedOutputPath = EditorExportRequestBuilder::makeDefaultOutputPath(
                m_store->project(), dir, suggestedProjectName(), m_outputKind);
        }
        m_requestErrorMessage.clear();
    } catch (const std::exception &e) {
        m_selectedOutputPath.clear();
        m_requestErrorMessage = QString::fromUtf8(e.what());
    }
}

void EditorExportController::resetCompletionIfNeeded() {
    m_cachedCompletedPath.clear();
    if (m_exporter && !m_exporter->isExporting() && !m_exporter->lastExportPath().isEmpty())
        m_exporter->resetResultForNewExportSelection();
}

std::optional<QString>
EditorExportController::resolveWallpaperPath(const BackgroundSource &src) const {
    if (src.kind == BackgroundSource::Kind::systemImage ||
        src.kind == BackgroundSource::Kind::systemVideo)
        return src.value.isEmpty() ? std::nullopt : std::optional<QString>(src.value);
    if (src.kind == BackgroundSource::Kind::projectImage ||
        src.kind == BackgroundSource::Kind::projectVideo) {
        if (m_packagePath.isEmpty() || src.value.isEmpty())
            return std::nullopt;
        return QDir(m_packagePath).filePath(src.value);
    }
    return std::nullopt;
}

QHash<QString, QString>
EditorExportController::resolveStickerPaths(const RecorderProject &project) const {
    QHash<QString, QString> out;
    if (m_packagePath.isEmpty())
        return out;
    const QDir pkg(m_packagePath);
    for (const auto &clip : project.timeline.stickerClips) {
        if (!clip.relativePath.isEmpty())
            out.insert(clip.relativePath, pkg.filePath(clip.relativePath));
    }
    return out;
}

void EditorExportController::startExport() {
    if (!m_store || !m_media || isExporting())
        return;
    m_requestErrorMessage.clear();
    m_cachedCompletedPath.clear();
    m_activeExportFingerprint.clear();
    m_store->prepareForExternalAction();
    const auto &prepared = m_media->prepared();
    if (!prepared) {
        m_requestErrorMessage =
            m_media->errorMessage().isEmpty() ? trText("导出素材尚未准备完成。") : m_media->errorMessage();
        emit stateChanged();
        return;
    }
    if (m_selectedOutputPath.isEmpty()) {
        m_requestErrorMessage = trText("请先选择导出保存位置。");
        emit stateChanged();
        return;
    }
    try {
        auto project = m_store->project();
        project.exportSettings.videoCodec = resolvedVideoCodec();
        project.exportSettings.quality = resolvedQuality();
        auto req = EditorExportRequestBuilder::make(
            m_store->sessionId(), prepared->generation, project, *prepared,
            resolveWallpaperPath(project.canvas.backgroundSource), resolveStickerPaths(project),
            m_selectedOutputPath, m_outputKind, m_scope.outputRange());
        req.packagePath = m_packagePath;
        if (m_outputKind == ExportOutputKind::video && m_preferences && m_preferences->exportCacheEnabled()) {
            ExportFingerprintInput fpInput;
            fpInput.sourcePath = m_packagePath;
            const QFileInfo pkgJsonInfo(QDir(m_packagePath).filePath(QStringLiteral("project.json")));
            if (pkgJsonInfo.exists()) {
                fpInput.sourceSize = pkgJsonInfo.size();
                fpInput.sourceMtimeMs = pkgJsonInfo.lastModified().toMSecsSinceEpoch();
                QFile jf(pkgJsonInfo.absoluteFilePath());
                if (jf.open(QIODevice::ReadOnly))
                    fpInput.timelineDigest = QString::fromLatin1(
                        QCryptographicHash::hash(jf.readAll(), QCryptographicHash::Sha256).toHex());
            }
            if (req.outputRange) {
                fpInput.trimStart = req.outputRange->start;
                fpInput.trimEnd = req.outputRange->start + req.outputRange->duration;
            } else {
                fpInput.trimStart = 0.0;
                fpInput.trimEnd = req.mediaPlan ? req.mediaPlan->timeline.duration() : 0.0;
            }
            const QSizeF src = m_media ? m_media->sourceDisplaySize() : QSizeF{};
            QSize dims;
            if (src.width() > 0 && src.height() > 0) {
                const auto &canvas = req.project.canvas;
                const auto crop = canvas.crop.clamped();
                const double aspect = (src.width() / src.height()) * crop.width / crop.height;
                const QSize srcPx(std::max(int(std::lround(src.width())), 2),
                                  std::max(int(std::lround(src.height())), 2));
                const QSize requestedDims =
                    canvas.pixelDimensions(req.project.exportSettings.resolution, aspect, srcPx);
                dims = req.project.exportSettings.outputDimensions(requestedDims,
                                                                   defaultVideoCodec());
            }
            fpInput.codec = videoCodec();
            fpInput.width = dims.width();
            fpInput.height = dims.height();
            fpInput.fps = frameRate();
            fpInput.quality = quality();
            if (!fpInput.timelineDigest.isEmpty()) {
                const QString fp = PreparedVideoCache::computeFingerprint(fpInput);
                PreparedVideoCache cache(PreparedVideoCache::defaultCacheDirectory());
                if (const auto hit = cache.lookup(fp); hit && QFileInfo::exists(*hit)) {
                    const QString srcHit = *hit;
                    const QString destPath = m_selectedOutputPath;
                    const quint64 gen = ++m_cacheOpGeneration;
                    auto cancelled = std::make_shared<std::atomic<bool>>(false);
                    m_cacheCopyCancelled = cancelled;
                    m_isCacheCopying = true;
                    m_cachedCompletedPath.clear();
                    emit stateChanged();

                    enum class CacheCopyStatus { copied, cancelled, failed };
                    QPointer<EditorExportController> weak(this);
                    auto *watcher = new QFutureWatcher<CacheCopyStatus>(this);
                    connect(watcher, &QFutureWatcher<CacheCopyStatus>::finished, this,
                            [weak, watcher, gen, destPath, fp, fallbackReq = req] {
                                const CacheCopyStatus status = watcher->result();
                                watcher->deleteLater();
                                if (!weak || weak->m_cacheOpGeneration != gen)
                                    return;
                                weak->m_isCacheCopying = false;
                                if (status == CacheCopyStatus::copied) {
                                    weak->m_cachedCompletedPath = destPath;
#ifdef _WIN32
                                    if (!weak->m_preferences ||
                                        weak->m_preferences->exportCompletionSoundEnabled()) {
                                        MessageBeep(MB_OK);
                                    }
#endif
                                    emit weak->stateChanged();
                                    return;
                                }
                                if (status == CacheCopyStatus::cancelled) {
                                    emit weak->stateChanged();
                                    return;
                                }
                                if (weak->m_store && weak->m_media && weak->m_exporter) {
                                    weak->m_activeExportFingerprint = fp;
                                    weak->m_exporter->startExport(fallbackReq);
                                }
                                emit weak->stateChanged();
                            });
                    watcher->setFuture(QtConcurrent::run([srcHit, destPath, cancelled]() -> CacheCopyStatus {
                        const QString tmpOut = ExportFileTransaction::makeTemporaryPath(destPath);
                        try {
                            QFile in(srcHit);
                            QFile out(tmpOut);
                            if (!in.open(QIODevice::ReadOnly) ||
                                !out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                                QFile::remove(tmpOut);
                                return CacheCopyStatus::failed;
                            }
                            constexpr qint64 kChunkBytes = 4LL * 1024 * 1024;
                            std::vector<char> buf(static_cast<size_t>(kChunkBytes));
                            while (!in.atEnd()) {
                                if (cancelled && cancelled->load()) {
                                    out.close();
                                    QFile::remove(tmpOut);
                                    return CacheCopyStatus::cancelled;
                                }
                                const qint64 n = in.read(buf.data(), kChunkBytes);
                                if (n < 0) {
                                    out.close();
                                    QFile::remove(tmpOut);
                                    return CacheCopyStatus::failed;
                                }
                                if (n > 0 && out.write(buf.data(), n) != n) {
                                    out.close();
                                    QFile::remove(tmpOut);
                                    return CacheCopyStatus::failed;
                                }
                            }
                            if (cancelled && cancelled->load()) {
                                out.close();
                                QFile::remove(tmpOut);
                                return CacheCopyStatus::cancelled;
                            }
                            if (!out.flush() || out.error() != QFileDevice::NoError) {
                                out.close();
                                QFile::remove(tmpOut);
                                return CacheCopyStatus::failed;
                            }
                            out.close();
                            in.close();
                            ExportFileTransaction::promote(tmpOut, destPath);
                            return CacheCopyStatus::copied;
                        } catch (...) {
                            QFile::remove(tmpOut);
                            return CacheCopyStatus::failed;
                        }
                    }));
                    return;
                }
                m_activeExportFingerprint = fp;
            }
        }
        m_exporter->startExport(req);
    } catch (const std::exception &e) {
        m_requestErrorMessage = QString::fromUtf8(e.what());
    }
    emit stateChanged();
}

void EditorExportController::startDirectCopyRaw() {
    if (!m_store || !m_media || isExporting() || !canDirectCopyRaw())
        return;
    m_requestErrorMessage.clear();
    m_store->prepareForExternalAction();
    const auto &prepared = m_media->prepared();
    if (!prepared || !mediaReady()) {
        m_requestErrorMessage =
            m_media->errorMessage().isEmpty() ? trText("导出素材尚未准备完成。") : m_media->errorMessage();
        emit stateChanged();
        return;
    }
    if (m_selectedOutputPath.isEmpty()) {
        m_requestErrorMessage = trText("请先选择导出保存位置。");
        emit stateChanged();
        return;
    }
    try {
        auto project = m_store->project();
        project.exportSettings.videoCodec = resolvedVideoCodec();
        project.exportSettings.quality = resolvedQuality();
        auto req = EditorExportRequestBuilder::make(
            m_store->sessionId(), prepared->generation, project, *prepared,
            resolveWallpaperPath(project.canvas.backgroundSource), resolveStickerPaths(project),
            m_selectedOutputPath, ExportOutputKind::video, std::nullopt);
        req.packagePath = m_packagePath;
        req.directCopyRaw = true;
        m_exporter->startExport(req);
    } catch (const std::exception &e) {
        m_requestErrorMessage = QString::fromUtf8(e.what());
    }
    emit stateChanged();
}

void EditorExportController::cancelExport() {
    if (m_isCacheCopying) {
        if (m_cacheCopyCancelled)
            m_cacheCopyCancelled->store(true);
        ++m_cacheOpGeneration;
        m_isCacheCopying = false;
        emit stateChanged();
    }
    if (m_exporter && m_exporter->isExporting())
        m_exporter->cancelExport();
}

void EditorExportController::revealExportedFile() {
    const QString path = completedExportPath();
    if (!path.isEmpty() && m_revealPath)
        m_revealPath(path);
}

void EditorExportController::openExportFolder() {
    QString dir = outputDirectory();
    if (dir.isEmpty() && m_preferences)
        dir = m_preferences->exportDirectory();
    if (dir.isEmpty())
        return;
    QDir().mkpath(dir);
    if (m_revealPath)
        m_revealPath(dir);
}

} // namespace dogsc
