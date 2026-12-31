#include "EditorExport.h"
#include "core/ExportPolicy.h"
#include <QDir>
#include <QFileInfo>
#include <QUuid>
#include <cmath>
#include <limits>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#endif
namespace dogsc {
namespace {
QByteArray utf8(const QString &value) {
    return value.toUtf8();
}
QString exportErrorText(ExportError::Kind kind, ExportAssetRole role, ExportMediaKind media,
                        const QString &path, const QString &reason) {
    using K = ExportError::Kind;
    const auto name = exportAssetRoleDisplayName(role);
    switch (kind) {
    case K::cancelled:
        return "已取消导出。";
    case K::cannotCreateSession:
        return "无法创建导出会话。";
    case K::noAudioToExport:
        return "当前剪辑没有可导出的声音。";
    case K::missingAssetReference:
        return QString("项目声明录制了%1，但项目中没有对应的素材路径。请恢复素材后重试。").arg(name);
    case K::missingAssetFile:
        return QString("%1素材不存在：%2。请恢复或重新定位素材后再导出。").arg(name, path);
    case K::unreadableAsset:
        return QString("无法读取%1素材 %2：%3").arg(name, path, reason);
    case K::missingMediaTrack:
        return QString("%1素材中没有可用的%2轨，导出已停止以避免静默丢失内容。")
            .arg(name, exportMediaKindDisplayName(media));
    case K::invalidVideoGeometry:
        return QString("%1素材的显示方向或尺寸无效，无法安全导出。").arg(name);
    case K::unusableMediaRange:
        return QString("%1素材在成片时间线上没有可用内容，导出已停止。").arg(name);
    case K::cannotReadMediaTrack:
        return QString("无法为%1素材创建%2读取器，导出已停止。")
            .arg(name, exportMediaKindDisplayName(media));
    case K::exportFailed:
        return QString("导出失败：%1").arg(reason);
    }
    return {};
}
QString requestErrorText(EditorExportRequestError::Kind kind, ExportAssetRole role,
                         const QString &value) {
    using K = EditorExportRequestError::Kind;
    const auto name = exportAssetRoleDisplayName(role);
    switch (kind) {
    case K::editorSessionMismatch:
        return "导出素材不属于当前编辑会话，请等待预览重新准备。";
    case K::mediaGenerationMismatch:
        return "导出素材已经被新的编辑代次取代，请重新导出。";
    case K::sourceSequenceMismatch:
        return "剪辑时间线已变化，请等待预览更新后重试。";
    case K::mediaManifestMismatch:
        return "项目素材清单已变化，请等待预览更新后重试。";
    case K::missingAssetReference:
        return QString("项目需要%1素材，但当前编辑会话没有对应文件。").arg(name);
    case K::missingAssetFile:
        return QString("%1素材不存在：%2。").arg(name, value);
    case K::nonFileAsset:
        return QString("%1素材不是可用的本地文件：%2。").arg(name, value);
    case K::assetVersionChanged:
        return QString("%1素材在导出前已变化：%2。请重新打开或刷新项目。").arg(name, value);
    case K::invalidOutputURL:
        return QString("导出位置不是本地文件路径：%1。").arg(value);
    case K::outputCollidesWithInput:
        return QString("导出位置不能覆盖项目素材：%1。").arg(value);
    case K::invalidOutputRange:
        return "所选片段已经变化，无法确定有效的导出范围。请重新选择片段。";
    }
    return {};
}
QString standardized(const QString &path) {
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}
void validateExistingLocalFile(const QString &path, ExportAssetRole role) {
    using K = EditorExportRequestError::Kind;
    if (path.isEmpty() || path.contains("://"))
        throw EditorExportRequestError(K::nonFileAsset, role, path);
    const QFileInfo info(path);
    if (!info.exists())
        throw EditorExportRequestError(K::missingAssetFile, role, path);
    if (info.isDir())
        throw EditorExportRequestError(K::nonFileAsset, role, path);
}
EditorExportAsset requiredAsset(const std::optional<EditorMediaInput> &input,
                                ExportAssetRole role) {
    if (!input)
        throw EditorExportRequestError(EditorExportRequestError::Kind::missingAssetReference, role);
    return EditorExportAsset::fromInput(*input);
}
} // namespace

QString exportAssetRoleDisplayName(ExportAssetRole role) {
    switch (role) {
    case ExportAssetRole::screenRecording:
        return "主录屏";
    case ExportAssetRole::cameraRecording:
        return "摄像头";
    case ExportAssetRole::microphoneRecording:
        return "麦克风";
    case ExportAssetRole::wallpaper:
        return "背景素材";
    case ExportAssetRole::sticker:
        return "贴图";
    case ExportAssetRole::videoOverlay:
        return "画中画视频";
    case ExportAssetRole::externalAudio:
        return "外接音频";
    }
    return {};
}
QString exportMediaKindDisplayName(ExportMediaKind kind) {
    return kind == ExportMediaKind::video ? "视频" : "音频";
}
ExportError::ExportError(Kind kind, ExportAssetRole role, ExportMediaKind media,
                         const QString &path, const QString &reason)
    : std::runtime_error(utf8(exportErrorText(kind, role, media, path, reason)).toStdString()),
      m_kind(kind), m_role(role), m_media(media), m_path(path), m_reason(reason) {}
QString exportFileExtension(ExportOutputKind kind) {
    return kind == ExportOutputKind::video ? "mp4" : "m4a";
}
EditorExportRequestError::EditorExportRequestError(Kind kind, ExportAssetRole role,
                                                   const QString &value)
    : std::runtime_error(utf8(requestErrorText(kind, role, value)).toStdString()), m_kind(kind),
      m_role(role), m_value(value) {}

// MARK: - Assets

EditorExportAsset EditorExportAsset::fromInput(const EditorMediaInput &input) {
    return {standardized(input.path), input.version};
}
EditorExportAsset EditorExportAsset::existing(const QString &path, ExportAssetRole role) {
    const auto standardizedPath = standardized(path);
    validateExistingLocalFile(standardizedPath, role);
    return {standardizedPath, EditorMediaFileVersion::read(standardizedPath)};
}
void EditorExportAsset::validateCurrentVersion(ExportAssetRole role) const {
    validateExistingLocalFile(path, role);
    if (!(EditorMediaFileVersion::read(path) == version))
        throw EditorExportRequestError(EditorExportRequestError::Kind::assetVersionChanged, role,
                                       path);
}
void EditorExportAssets::validateCurrentVersions() const {
    source.validateCurrentVersion(ExportAssetRole::screenRecording);
    if (camera)
        camera->validateCurrentVersion(ExportAssetRole::cameraRecording);
    if (microphone)
        microphone->validateCurrentVersion(ExportAssetRole::microphoneRecording);
    if (wallpaper)
        wallpaper->validateCurrentVersion(ExportAssetRole::wallpaper);
    for (const auto &sticker : stickers)
        sticker.validateCurrentVersion(ExportAssetRole::sticker);
}
QStringList EditorExportAssets::inputPaths() const {
    QStringList paths{source.path};
    for (const auto *asset : {&camera, &microphone, &wallpaper})
        if (*asset)
            paths << (*asset)->path;
    for (const auto &sticker : stickers)
        paths << sticker.path;
    return paths;
}

// MARK: - Request builder

namespace EditorExportRequestBuilder {
EditorExportRequest make(const QString &editorSessionID, quint64 mediaGeneration,
                         const RecorderProject &project, const EditorPreparedMedia &preparedMedia,
                         const std::optional<QString> &wallpaperPath,
                         const QHash<QString, QString> &stickerPaths, const QString &outputPath,
                         ExportOutputKind outputKind, std::optional<MediaTimeRange> outputRange) {
    using K = EditorExportRequestError::Kind;
    const auto &prepared = preparedMedia.request;
    if (prepared.editorSessionID != editorSessionID)
        throw EditorExportRequestError(K::editorSessionMismatch);
    if (preparedMedia.generation != mediaGeneration)
        throw EditorExportRequestError(K::mediaGenerationMismatch);
    if (!(prepared.sourceSequence == project.timeline.sourceSequence))
        throw EditorExportRequestError(K::sourceSequenceMismatch);
    if (!prepared.matchesPreparationManifest(project.media))
        throw EditorExportRequestError(K::mediaManifestMismatch);
    if (!project.media)
        throw EditorExportRequestError(K::missingAssetReference, ExportAssetRole::screenRecording);

    const RequiredProjectMedia required(project);
    const bool video = outputKind == ExportOutputKind::video;
    EditorExportAssets assets{requiredAsset(prepared.source, ExportAssetRole::screenRecording)};
    if (video && required.cameraVideo)
        assets.camera = requiredAsset(prepared.camera, ExportAssetRole::cameraRecording);
    if (required.microphoneAudio)
        assets.microphone = requiredAsset(prepared.microphone, ExportAssetRole::microphoneRecording);
    if (video && (required.backgroundImage || required.backgroundVideo)) {
        if (!wallpaperPath || wallpaperPath->isEmpty())
            throw EditorExportRequestError(K::missingAssetReference, ExportAssetRole::wallpaper);
        assets.wallpaper = EditorExportAsset::existing(*wallpaperPath, ExportAssetRole::wallpaper);
    }
    if (video)
        for (const auto &clip : project.timeline.stickerClips) {
            if (assets.stickers.contains(clip.relativePath))
                continue;
            const auto path = stickerPaths.value(clip.relativePath);
            if (path.isEmpty())
                throw EditorExportRequestError(K::missingAssetReference, ExportAssetRole::sticker);
            assets.stickers.insert(clip.relativePath,
                                   EditorExportAsset::existing(path, ExportAssetRole::sticker));
        }
    // Reject a replacement that occurred after preview preparation.
    assets.validateCurrentVersions();

    if (outputPath.isEmpty() || outputPath.contains("://"))
        throw EditorExportRequestError(K::invalidOutputURL, {}, outputPath);
    const auto resolvedOutput = standardized(outputPath);
    if (QFileInfo(resolvedOutput).suffix().toLower() != exportFileExtension(outputKind))
        throw EditorExportRequestError(K::invalidOutputURL, {},
                                       QString("音视频类型与扩展名不匹配：%1").arg(resolvedOutput));
    if (ExportFileTransaction::collides(resolvedOutput, assets.inputPaths()))
        throw EditorExportRequestError(K::outputCollidesWithInput, {}, resolvedOutput);

    const auto &inventories = preparedMedia.payload->inventories;
    if (!inventories.source.videoTimeRange)
        throw EditorExportRequestError(K::mediaManifestMismatch);
    // Preserve the prepared plan (which carries extraDurations & per-segment sourcePathOverride)
    // unless camera timing was updated independently of preparation.
    std::shared_ptr<const ProjectTimelineMediaPlan> plan;
    if (prepared.mediaManifest == project.media) {
        plan = std::make_shared<const ProjectTimelineMediaPlan>(preparedMedia.payload->plan);
    } else {
        QHash<QString, double> extraDurations;
        for (const auto &s : project.additionalSources)
            if (s.duration > 0)
                extraDurations.insert(s.id, s.duration);
        auto rebuilt = std::make_shared<ProjectTimelineMediaPlan>(
            project.timeline.sourceSequence.segments, project.media,
            *inventories.source.videoTimeRange, inventories.source.audioTimeRange,
            inventories.camera.videoTimeRange, inventories.microphone.audioTimeRange,
            prepared.pointerEvents, extraDurations);
        // Copy any resolved per-segment path overrides from the prepared plan.
        auto copyOverrides = [](const TimelineMediaPlan &from, TimelineMediaPlan &to) {
            QHash<QString, QString> paths;
            for (const auto &s : from.slices())
                if (!s.sourcePathOverride.isEmpty())
                    paths.insert(s.segmentId, s.sourcePathOverride);
            for (auto &s : to.mutableSlices())
                if (const auto it = paths.constFind(s.segmentId); it != paths.cend())
                    s.sourcePathOverride = it.value();
        };
        copyOverrides(preparedMedia.payload->plan.primary, rebuilt->primary);
        if (preparedMedia.payload->plan.systemAudio && rebuilt->systemAudio)
            copyOverrides(*preparedMedia.payload->plan.systemAudio, *rebuilt->systemAudio);
        if (preparedMedia.payload->plan.camera && rebuilt->camera)
            copyOverrides(*preparedMedia.payload->plan.camera, *rebuilt->camera);
        if (preparedMedia.payload->plan.microphone && rebuilt->microphone)
            copyOverrides(*preparedMedia.payload->plan.microphone, *rebuilt->microphone);
        plan = std::move(rebuilt);
    }
    std::optional<MediaTimeRange> validatedRange;
    if (outputRange) {
        const double duration = plan->primary.outputDuration();
        const double ulp = std::nextafter(duration, std::numeric_limits<double>::infinity()) - duration;
        const double tolerance = std::max(ulp * 8, 0.000001);
        const double start = std::max(outputRange->start, 0.0);
        const double end = std::min(outputRange->end(), duration);
        const auto range = MediaTimeRange::create(start, end - start);
        if (outputRange->start < -tolerance || outputRange->end() > duration + tolerance || !range)
            throw EditorExportRequestError(K::invalidOutputRange);
        validatedRange = range;
    }
    return {editorSessionID, mediaGeneration, project,       std::move(plan),
            std::move(assets), resolvedOutput, outputKind, validatedRange};
}

QString makeDefaultOutputPath(const RecorderProject &project, const QString &directory,
                              const QString &preferredProjectName, ExportOutputKind outputKind,
                              const QDateTime &now) {
    const auto stamp = now.toString("yyyy-MM-dd-HH-mm-ss");
    const auto projectName = fileNameComponent(preferredProjectName);
    QString baseName;
    if (outputKind == ExportOutputKind::video) {
        const auto fps = QString::number(project.exportSettings.frameRate);
        baseName = projectName ? QString("%1-%2fps").arg(*projectName, fps)
                               : QString("成片-%1-%2fps").arg(stamp, fps);
    } else {
        baseName = projectName ? QString("%1-音频").arg(*projectName) : QString("音频-%1").arg(stamp);
    }
    return makeOutputPath(directory, baseName, outputKind);
}

QString makeOutputPath(const QString &folder, const QString &baseName, ExportOutputKind kind) {
    const auto name = fileNameComponent(baseName);
    if (!name)
        throw EditorExportRequestError(EditorExportRequestError::Kind::invalidOutputURL, {},
                                       baseName);
    if (!QDir().mkpath(folder))
        throw EditorExportRequestError(EditorExportRequestError::Kind::invalidOutputURL, {},
                                       folder);
    const QDir dir(folder);
    const auto extension = exportFileExtension(kind);
    auto candidate = dir.filePath(QString("%1.%2").arg(*name, extension));
    for (int suffix = 2; QFileInfo::exists(candidate); ++suffix)
        candidate = dir.filePath(QString("%1-%2.%3").arg(*name).arg(suffix).arg(extension));
    return QDir::cleanPath(candidate);
}

std::optional<QString> fileNameComponent(const QString &value) {
    const auto trimmed = value.trimmed();
    if (trimmed.isEmpty())
        return std::nullopt;
    // The original forbids / and : plus newlines and control characters;
    // Windows file names also reject \ * ? " < > |.
    QStringList pieces;
    QString piece;
    for (const QChar c : trimmed) {
        if (QStringLiteral("/:\\*?\"<>|").contains(c) || c.category() == QChar::Other_Control ||
            c == QChar::LineSeparator || c == QChar::ParagraphSeparator) {
            pieces << piece;
            piece.clear();
        } else {
            piece += c;
        }
    }
    pieces << piece;
    QStringList cleaned;
    for (const auto &part : pieces)
        if (const auto t = part.trimmed(); !t.isEmpty())
            cleaned << t;
    if (cleaned.isEmpty())
        return std::nullopt;
    return cleaned.join('-');
}
} // namespace EditorExportRequestBuilder

// MARK: - File transaction

namespace ExportFileTransaction {
namespace {
QString canonicalPath(const QString &path) {
    const QFileInfo info(path);
    const auto canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? standardized(path) : canonical;
}
} // namespace
bool collides(const QString &outputPath, const QStringList &inputPaths) {
    const auto output = canonicalPath(outputPath);
    // NTFS names compare case-insensitively.
    for (const auto &input : inputPaths)
        if (canonicalPath(input).compare(output, Qt::CaseInsensitive) == 0)
            return true;
    return false;
}
QString makeTemporaryPath(const QString &finalPath) {
    const QFileInfo info(finalPath);
    const auto extension = info.suffix().isEmpty() ? QString("mp4") : info.suffix();
    const auto shortBase = info.completeBaseName().left(32);
    const auto shortId = QUuid::createUuid().toString(QUuid::WithoutBraces).left(12).toLower();
    return QDir(info.absolutePath())
        .filePath(QString(".%1.dogsc-export-%2.tmp.%3").arg(shortBase, shortId, extension));
}
void promote(const QString &temporaryPath, const QString &finalPath) {
#ifdef Q_OS_WIN
    const auto from = QDir::toNativeSeparators(temporaryPath).toStdWString();
    const auto to = QDir::toNativeSeparators(finalPath).toStdWString();
    DWORD lastErr = ERROR_SUCCESS;
    for (int attempt = 0; attempt < 8; ++attempt) {
        const BOOL ok = MoveFileExW(from.c_str(), to.c_str(),
                                    MOVEFILE_WRITE_THROUGH | MOVEFILE_REPLACE_EXISTING);
        if (ok)
            return;
        lastErr = GetLastError();
        if (lastErr != ERROR_SHARING_VIOLATION && lastErr != ERROR_ACCESS_DENIED &&
            lastErr != ERROR_LOCK_VIOLATION) {
            break;
        }
        Sleep(25u * static_cast<DWORD>(attempt + 1));
    }
    throw std::runtime_error(
        QString("系统错误 %1").arg(lastErr).toStdString());
#else
    QFile::remove(finalPath);
    if (!QFile::rename(temporaryPath, finalPath))
        throw std::runtime_error("rename failed");
#endif
}
} // namespace ExportFileTransaction

// MARK: - Status

QString exportStageTitle(ExportStage stage, bool audioOnly) {
    switch (stage) {
    case ExportStage::preparing:
        return "正在准备素材";
    case ExportStage::processing:
        return audioOnly ? "正在处理音频" : "正在合成与编码";
    case ExportStage::finishing:
        return "正在完成文件";
    case ExportStage::cancelling:
        return "正在取消导出";
    }
    return {};
}
QString ExportStatus::elapsedLabel() const {
    return QString("已用时 %1").arg(durationText(elapsed));
}
QString ExportStatus::remainingLabel() const {
    if (stage == ExportStage::cancelling)
        return "正在释放导出资源…";
    if (secondsWithoutProgress >= 20)
        return "暂未收到新进度，可继续等待或取消后重试";
    if (stage == ExportStage::finishing)
        return "正在写入最终文件…";
    if (!remaining)
        return "正在估算剩余时间…";
    return QString("预计剩余约 %1").arg(durationText(*remaining));
}
QString ExportStatus::durationText(double seconds) {
    const int value = std::max(int(std::isfinite(seconds) ? std::ceil(seconds) : 0), 0);
    if (value >= 3600)
        return QString("%1:%2:%3")
            .arg(value / 3600)
            .arg((value / 60) % 60, 2, 10, QChar('0'))
            .arg(value % 60, 2, 10, QChar('0'));
    return QString("%1:%2").arg(value / 60).arg(value % 60, 2, 10, QChar('0'));
}
void ExportTimeEstimator::restart(double elapsed, double progress) {
    m_samples.clear();
    m_lastProgress = progress;
    m_lastAdvance = elapsed;
}
ExportTimeEstimator::Estimate ExportTimeEstimator::sample(double elapsed, double progress) {
    if (progress > m_lastProgress + 0.000001) {
        m_lastProgress = progress;
        m_lastAdvance = elapsed;
    }
    m_samples.push_back({elapsed, progress});
    m_samples.removeIf([&](const Sample &s) { return s.time < elapsed - 24; });
    const double idle = std::max(elapsed - m_lastAdvance, 0.0);
    if (idle >= 5 || progress < 0.03 || progress >= 1 || m_samples.isEmpty())
        return {std::nullopt, idle};
    const auto first = m_samples.front();
    if (elapsed - first.time < 10)
        return {std::nullopt, idle};
    const auto middle = std::find_if(m_samples.cbegin(), m_samples.cend(), [&](const Sample &s) {
        return s.time >= (first.time + elapsed) / 2;
    });
    if (middle == m_samples.cend())
        return {std::nullopt, idle};
    const double firstRate =
        (middle->progress - first.progress) / std::max(middle->time - first.time, 0.001);
    const double lastRate = (progress - middle->progress) / std::max(elapsed - middle->time, 0.001);
    // Effects can change encoding speed substantially. Hide an estimate when
    // the recent and earlier halves disagree.
    if (!(firstRate > 0) || !(lastRate > 0) || lastRate / firstRate < 0.65 ||
        lastRate / firstRate > 1.55)
        return {std::nullopt, idle};
    const double rate = (progress - first.progress) / (elapsed - first.time);
    const double estimate = (1 - progress) / rate;
    if (!std::isfinite(estimate) || estimate <= 0)
        return {std::nullopt, idle};
    return {std::ceil(estimate / 5) * 5, idle};
}

bool ExportProgressCoalescer::submit(double value) {
    if (!m_active)
        return false;
    m_latest = std::isfinite(value) ? std::clamp(value, 0.0, 1.0) : 0.0;
    if (m_scheduled)
        return false;
    m_scheduled = true;
    return true;
}
std::optional<double> ExportProgressCoalescer::takePendingForDelivery() {
    if (!m_active || !m_scheduled) {
        m_scheduled = false;
        m_latest.reset();
        return std::nullopt;
    }
    m_scheduled = false;
    return std::exchange(m_latest, std::nullopt);
}
void ExportProgressCoalescer::invalidate() {
    m_active = false;
    m_latest.reset();
    m_scheduled = false;
}

// MARK: - Watchdog

ExportActivityWatchdog::ExportActivityWatchdog(std::function<void()> onStall, double timeout)
    : m_onStall(std::move(onStall)), m_timeout(timeout),
      m_lastProgress(std::chrono::steady_clock::now()) {
    m_thread = std::thread([this] { run(); });
}
ExportActivityWatchdog::~ExportActivityWatchdog() {
    cancel();
    if (m_thread.joinable())
        m_thread.join();
}
void ExportActivityWatchdog::recordProgress() {
    std::lock_guard lock(m_mutex);
    m_lastProgress = std::chrono::steady_clock::now();
}
void ExportActivityWatchdog::cancel() {
    {
        std::lock_guard lock(m_mutex);
        m_stopped = true;
    }
    m_wake.notify_all();
}
void ExportActivityWatchdog::run() {
    using namespace std::chrono;
    const auto interval = duration<double>(std::min(m_timeout / 2, 2.0));
    std::unique_lock lock(m_mutex);
    while (!m_stopped) {
        m_wake.wait_for(lock, interval, [this] { return m_stopped; });
        if (m_stopped)
            return;
        const double elapsed = duration<double>(steady_clock::now() - m_lastProgress).count();
        if (elapsed >= m_timeout) {
            m_stopped = true;
            lock.unlock();
            m_onStall();
            return;
        }
    }
}
} // namespace dogsc
