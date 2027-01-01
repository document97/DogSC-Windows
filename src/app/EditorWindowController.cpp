#include "EditorWindowController.h"
#include "platform/windows/CursorAssetLibrary.h"
#include "platform/windows/MediaAnalyzer.h"
#include "platform/windows/PlaybackEngine.h"
#include "platform/windows/ThumbnailFrameDecoder.h"
#include "platform/windows/TimelinePreviewMedia.h"
#include "platform/windows/WallpaperImageLoading.h"
#include "storage/ProjectMediaExchange.h"
#include <QBuffer>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QMimeData>
#include <QScreen>
#include <QThread>
#include <QtConcurrentRun>
#include <algorithm>
#include <cmath>
#ifdef Q_OS_WIN
#include <winrt/base.h>
#endif
namespace dogsc {
namespace {
QString trText(const char *key) {
    return QCoreApplication::translate("DogSC", key);
}

QString aspectRatioKey(CanvasAspectRatio ratio) {
    switch (ratio) {
    case CanvasAspectRatio::adaptive: return QStringLiteral("adaptive");
    case CanvasAspectRatio::landscape: return QStringLiteral("landscape");
    case CanvasAspectRatio::standard: return QStringLiteral("standard");
    case CanvasAspectRatio::portrait: return QStringLiteral("portrait");
    case CanvasAspectRatio::square: return QStringLiteral("square");
    case CanvasAspectRatio::standardPortrait: return QStringLiteral("standardPortrait");
    case CanvasAspectRatio::cinema: return QStringLiteral("cinema");
    case CanvasAspectRatio::cinemaPortrait: return QStringLiteral("cinemaPortrait");
    case CanvasAspectRatio::custom: return QStringLiteral("custom");
    }
    return QStringLiteral("adaptive");
}

CanvasAspectRatio basePresetRatio(CanvasAspectRatio ratio) {
    switch (ratio) {
    case CanvasAspectRatio::portrait: return CanvasAspectRatio::landscape;
    case CanvasAspectRatio::standardPortrait: return CanvasAspectRatio::standard;
    case CanvasAspectRatio::cinemaPortrait: return CanvasAspectRatio::cinema;
    default: return ratio;
    }
}

CanvasAspectRatio orientedRatio(CanvasAspectRatio base, bool portrait) {
    if (!portrait)
        return base;
    switch (base) {
    case CanvasAspectRatio::landscape: return CanvasAspectRatio::portrait;
    case CanvasAspectRatio::standard: return CanvasAspectRatio::standardPortrait;
    case CanvasAspectRatio::cinema: return CanvasAspectRatio::cinemaPortrait;
    default: return base;
    }
}

QImage makeFrostedCopy(const QImage &source) {
    if (source.isNull() || source.width() <= 0 || source.height() <= 0)
        return {};
    const int width = 40;
    const int height = std::max(int(std::lround(40.0 * source.height() / source.width())), 1);
    return source.scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

QStringList imageExtensions() {
    return {QStringLiteral("png"),  QStringLiteral("jpg"),  QStringLiteral("jpeg"),
            QStringLiteral("webp"), QStringLiteral("bmp"),  QStringLiteral("gif"),
            QStringLiteral("tif"),  QStringLiteral("tiff"), QStringLiteral("heic")};
}

QStringList videoExtensions() {
    return {QStringLiteral("mp4"), QStringLiteral("mov"), QStringLiteral("m4v"),
            QStringLiteral("webm"), QStringLiteral("mkv"), QStringLiteral("avi")};
}
} // namespace

EditorWindowController::EditorWindowController(AppPreferences *preferences, QString workingFolder,
                                               Dependencies dependencies, QObject *parent)
    : QObject(parent), m_preferences(preferences), m_workingFolder(std::move(workingFolder)),
      m_deps(std::move(dependencies)) {
    if (!m_deps.prepareMedia)
        m_deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &cancel) {
            return prepareTimelinePreviewMedia(req, cancel);
        };
    if (!m_deps.thumbnailFactory)
        m_deps.thumbnailFactory = windowsThumbnailDecoderFactory();
    if (!m_deps.transportFactory)
        m_deps.transportFactory = windowsPlaybackTransportFactory();
    if (!m_deps.pausedFrameDecoder)
        m_deps.pausedFrameDecoder = windowsPausedFrameDecoder();
    if (!m_deps.trashPath)
        m_deps.trashPath = [](const QString &path) { return QFile::moveToTrash(path); };
    if (!m_deps.probeCameraReplacement)
        m_deps.probeCameraReplacement = [](const QString &path) -> std::optional<double> {
            const auto probe = MediaAnalyzer::probe(path);
            if (!probe.video)
                return std::nullopt;
            if (probe.video->timeRange && probe.video->timeRange->duration > 0.01)
                return probe.video->timeRange->duration;
            return probe.assetDuration > 0.01 ? std::optional<double>(probe.assetDuration)
                                              : std::nullopt;
        };

    auto *document = new ProjectDocument(RecorderProject{}, this);
    auto *persistence = new ProjectSessionPersistenceController(
        m_deps.persistenceBackend, m_deps.autosaveDelay, this);
    m_workspace = std::make_unique<ProjectWorkspace>(document, persistence, this);
    m_controller = std::make_unique<ProjectEditorController>(
        m_workspace.get(), m_preferences, m_workingFolder, m_deps.loader, this);
    m_timeline = std::make_unique<EditorTimelineController>(m_preferences, this);
    connect(m_timeline.get(), &EditorTimelineController::errorOccurred, this,
            &EditorWindowController::reportError);
    m_inspector = std::make_unique<EditorInspectorController>(this, m_preferences);
    connect(m_inspector.get(), &EditorInspectorController::errorOccurred, this,
            &EditorWindowController::reportError);
    m_exporter = std::make_unique<EditorExportController>(this, m_preferences, m_deps.revealPath,
                                                          this);
    m_library = std::make_unique<EditorLibraryController>(this);
    connect(m_library.get(), &EditorLibraryController::errorOccurred, this,
            &EditorWindowController::reportError);
    m_aiAssistant = std::make_unique<EditorAiAssistantController>(this, preferences, this);
    connect(m_exporter.get(), &EditorExportController::stateChanged, this, [this] {
        if (m_controller && isOpen())
            m_controller->setOperationState(AppPhase::editor, m_exporter->isExporting(),
                                            m_isMediaExchangeRunning);
        emit mediaExchangeChanged();
    });
    m_canvasOverlay = std::make_unique<EditorCanvasInteractionController>(this, this);
    connect(m_canvasOverlay.get(), &EditorCanvasInteractionController::errorOccurred, this,
            &EditorWindowController::reportError);
    m_tour = std::make_unique<FirstUseTourController>(
        FirstUseTourController::Kind::editor, m_preferences ? m_preferences->settings() : nullptr,
        this);

    m_undoToastTimer.setSingleShot(true);
    m_undoToastTimer.setInterval(1400);
    connect(&m_undoToastTimer, &QTimer::timeout, this, [this] {
        m_undoToastActionName.clear();
        m_undoToastId = 0;
        emit undoToastChanged();
    });

    connect(m_workspace->persistence(), &ProjectSessionPersistenceController::stateChanged, this,
            [this] { emit persistenceChanged(); });

    connect(m_controller.get(), &ProjectEditorController::stateChanged, this, [this] {
        if (!m_controller->errorMessage().isEmpty() &&
            m_controller->errorRevision() != m_errorRevision) {
            m_errorMessage = m_controller->errorMessage();
            m_errorRevision = m_controller->errorRevision();
            emit noticeChanged();
        }
        emit sessionChanged();
        emit mediaExchangeChanged();
        if (m_controller->phase() == AppPhase::editor)
            emit presentWindowRequested();
        else if (m_controller->phase() == AppPhase::setup && !m_context)
            emit closeWindowRequested();
    });
    connect(m_controller.get(), &ProjectEditorController::contextChanged, this,
            &EditorWindowController::onContextChanged);
    connect(m_controller.get(), &ProjectEditorController::bringCurrentWindowFront, this,
            &EditorWindowController::presentWindowRequested);

    if (m_preferences) {
        connect(m_preferences, &AppPreferences::changed, this, [this](const QString &key) {
            if (key == QLatin1String("editor.previewResolutionMode")) {
                emit preferencesChanged();
                syncPreviewSurface();
            }
        });
    }
}

EditorWindowController::~EditorWindowController() {
    shutdown();
}

void EditorWindowController::shutdown() {
    if (m_canvasOverlay)
        m_canvasOverlay->unbind();
    if (m_exporter)
        m_exporter->unbind();
    if (m_library)
        m_library->unbind();
    if (m_aiAssistant)
        m_aiAssistant->unbind();
    if (m_inspector)
        m_inspector->unbind();
    if (m_timeline)
        m_timeline->unbind();
    m_undoToastTimer.stop();
    m_planCache.invalidate();
    if (m_previewSurface)
        m_previewSurface->surface().invalidate();
    if (m_sleepCovered) {
        m_sleepCovered = false;
        emit sleepChanged();
    }
    if (m_playbackController)
        m_playbackController->invalidate();
    if (m_mediaSession)
        m_mediaSession->invalidate();
    m_playbackController.reset();
    m_mediaSession.reset();
    m_context.reset();
}

bool EditorWindowController::isOpen() const {
    return m_controller && m_controller->phase() == AppPhase::editor && m_context &&
           m_context->editor;
}

bool EditorWindowController::isOpening() const {
    return m_controller && m_controller->phase() == AppPhase::finishing &&
           m_controller->transitionStage() == RecorderTransitionStage::openingEditor;
}

QString EditorWindowController::phase() const {
    if (!m_controller)
        return QStringLiteral("setup");
    switch (m_controller->phase()) {
    case AppPhase::setup: return QStringLiteral("setup");
    case AppPhase::preparing: return QStringLiteral("preparing");
    case AppPhase::recording: return QStringLiteral("recording");
    case AppPhase::finishing: return QStringLiteral("finishing");
    case AppPhase::recordingComplete: return QStringLiteral("recordingComplete");
    case AppPhase::editor: return QStringLiteral("editor");
    }
    return QStringLiteral("setup");
}

QString EditorWindowController::transitionTitle() const {
    return m_controller ? recorderTransitionTitle(m_controller->transitionStage()) : QString{};
}

EditorStore *EditorWindowController::editorStore() const {
    return m_context ? m_context->editor.data() : nullptr;
}

const RecorderProject *EditorWindowController::currentProject() const {
    if (auto *store = editorStore())
        return &store->project();
    return nullptr;
}

const RecorderProject *EditorWindowController::currentPreviewProject() const {
    if (auto *store = editorStore())
        return &store->previewProject();
    return nullptr;
}

QString EditorWindowController::projectTitle() const {
    if (!m_context || !currentProject())
        return trText("未命名录制");
    return m_context->identity.displayTitle(currentProject()->title);
}

QString EditorWindowController::packagePath() const {
    if (!m_context || !m_context->resources.session)
        return {};
    return m_context->resources.session->packagePath;
}

bool EditorWindowController::hasSourceMedia() const {
    return m_context && m_context->media.source.has_value();
}

bool EditorWindowController::hasCameraMedia() const {
    const auto *project = currentProject();
    return project && project->media && project->media->camera.has_value();
}

QString EditorWindowController::persistenceState() const {
    const auto status = m_workspace ? m_workspace->persistence()->status()
                                    : ProjectPersistenceStatus::clean;
    const bool hasDraft = editorStore() && editorStore()->hasInteraction();
    return editorPersistenceBadgeKey(editorPersistenceBadgeState(status, hasDraft));
}

QString EditorWindowController::persistenceTitle() const {
    const auto status = m_workspace ? m_workspace->persistence()->status()
                                    : ProjectPersistenceStatus::clean;
    const bool hasDraft = editorStore() && editorStore()->hasInteraction();
    return editorPersistenceBadgeTitleKey(editorPersistenceBadgeState(status, hasDraft));
}

QString EditorWindowController::persistenceAccessibility() const {
    const auto status = m_workspace ? m_workspace->persistence()->status()
                                    : ProjectPersistenceStatus::clean;
    const bool hasDraft = editorStore() && editorStore()->hasInteraction();
    return editorPersistenceBadgeAccessibilityKey(editorPersistenceBadgeState(status, hasDraft));
}

QString EditorWindowController::persistenceIdentifier() const {
    const auto status = m_workspace ? m_workspace->persistence()->status()
                                    : ProjectPersistenceStatus::clean;
    const bool hasDraft = editorStore() && editorStore()->hasInteraction();
    return editorPersistenceBadgeIdentifier(editorPersistenceBadgeState(status, hasDraft));
}

QString EditorWindowController::persistenceFailureMessage() const {
    return m_workspace ? m_workspace->persistence()->failureMessage() : QString{};
}

bool EditorWindowController::canUndo() const {
    return editorStore() && editorStore()->canUndo();
}

bool EditorWindowController::canRedo() const {
    return editorStore() && editorStore()->canRedo();
}

QString EditorWindowController::undoActionName() const {
    return editorStore() ? editorStore()->undoActionName() : QString{};
}

QString EditorWindowController::redoActionName() const {
    return editorStore() ? editorStore()->redoActionName() : QString{};
}

QString EditorWindowController::noticeTitle() const {
    return m_errorMessage.isEmpty()
               ? QString{}
               : EditorTransientNoticeContent::fromMessage(m_errorMessage).title;
}

QString EditorWindowController::noticeDetail() const {
    return m_errorMessage.isEmpty()
               ? QString{}
               : EditorTransientNoticeContent::fromMessage(m_errorMessage).detail;
}

double EditorWindowController::noticeLifetime() const {
    return m_errorMessage.isEmpty()
               ? 5.0
               : EditorTransientNoticeContent::fromMessage(m_errorMessage).lifetimeSeconds;
}

QString EditorWindowController::selectedInspector() const {
    const auto sel = editorStore() ? editorStore()->selection() : std::nullopt;
    const auto tab = m_explicitInspectorTab.value_or(EditorInspectorRouting::tabForSelection(sel));
    return editorInspectorTabId(tab);
}

bool EditorWindowController::cameraAvailable() const {
    return m_mediaSession && m_mediaSession->inventories().camera.hasVideo();
}

bool EditorWindowController::audioAvailable() const {
    if (!m_mediaSession)
        return false;
    const auto inv = m_mediaSession->inventories();
    return inv.source.hasAudio() || inv.microphone.hasAudio();
}

bool EditorWindowController::cursorAvailable() const {
    return m_context && !m_context->media.pointerEvents.isEmpty();
}

QVariantList EditorWindowController::inspectorTabs() const {
    QVariantList result;
    const EditorInspectorTab tabs[] = {
        EditorInspectorTab::frame,  EditorInspectorTab::opening, EditorInspectorTab::zoom,
        EditorInspectorTab::cursor, EditorInspectorTab::camera,  EditorInspectorTab::audio};
    for (auto tab : tabs) {
        bool avail = true;
        QString disabledTip;
        if (tab == EditorInspectorTab::camera) {
            avail = cameraAvailable();
            disabledTip = QStringLiteral("当前项目没有摄像头素材");
        } else if (tab == EditorInspectorTab::audio) {
            avail = audioAvailable();
            disabledTip = QStringLiteral("当前项目没有系统声音或麦克风素材");
        } else if (tab == EditorInspectorTab::cursor) {
            avail = cursorAvailable();
            disabledTip = QStringLiteral("当前项目没有记录鼠标事件");
        }
        result.push_back(QVariantMap{
            {QStringLiteral("id"), editorInspectorTabId(tab)},
            {QStringLiteral("label"), editorInspectorTabLabel(tab)},
            {QStringLiteral("icon"), editorInspectorTabLineIcon(tab)},
            {QStringLiteral("available"), avail},
            {QStringLiteral("disabledHelp"), disabledTip},
        });
    }
    return result;
}

EditorCropPresentation EditorWindowController::cropPresentation() const {
    const auto *store = editorStore();
    return EditorCropPresentation::fromInteraction(store ? store->interaction()
                                                         : std::optional<EditorInteractionDraft>{});
}

bool EditorWindowController::isCropping() const {
    return cropPresentation().isActive();
}

QVariantMap EditorWindowController::cropDraftMap() const {
    NormalizedCrop crop;
    if (const auto *project = currentPreviewProject())
        crop = project->canvas.crop.clamped();
    return QVariantMap{{QStringLiteral("x"), crop.x},
                       {QStringLiteral("y"), crop.y},
                       {QStringLiteral("width"), crop.width},
                       {QStringLiteral("height"), crop.height}};
}

QString EditorWindowController::canvasAspectRatioId() const {
    const auto *project = currentProject();
    return project ? aspectRatioKey(basePresetRatio(project->canvas.aspectRatio))
                   : QStringLiteral("adaptive");
}

QString EditorWindowController::canvasAspectRatioLabel() const {
    const auto *project = currentProject();
    return project ? aspectRatioLabel(project->canvas.aspectRatio) : QStringLiteral("适应");
}

bool EditorWindowController::canvasAspectIsPortrait() const {
    const auto *project = currentProject();
    if (!project)
        return false;
    return project->canvas.fixedAspectRatio().value_or(1.0) < 1.0;
}

double EditorWindowController::canvasCustomWidth() const {
    const auto *project = currentProject();
    return project ? project->canvas.customWidth : 16.0;
}

double EditorWindowController::canvasCustomHeight() const {
    const auto *project = currentProject();
    return project ? project->canvas.customHeight : 9.0;
}

QSizeF EditorWindowController::sourcePixelSize() const {
    if (m_mediaSession) {
        const auto s = m_mediaSession->sourceDisplaySize();
        if (s.width() > 0 && s.height() > 0)
            return s;
    }
    return QSizeF(1920.0, 1080.0);
}

double EditorWindowController::sourceAspectRatio() const {
    const auto s = sourcePixelSize();
    return std::max(s.width() / std::max(s.height(), 1.0), 0.01);
}

double EditorWindowController::stageAspectRatio() const {
    const auto *project = currentPreviewProject();
    if (!project)
        return 16.0 / 9.0;
    CanvasStyle canvas = project->canvas;
    if (isCropping()) {
        canvas.aspectRatio = CanvasAspectRatio::adaptive;
        canvas.crop = NormalizedCrop{};
    }
    return EditorWorkspaceGeometry::aspectRatio(canvas, sourcePixelSize());
}

QString EditorWindowController::previewResolutionMode() const {
    return (m_preferences && m_preferences->previewResolutionMode() == EditorPreviewResolutionMode::low)
               ? QStringLiteral("low")
               : QStringLiteral("full");
}

QString EditorWindowController::previewFullLabel() const {
    return editorPreviewResolutionLabel(EditorPreviewResolutionMode::full);
}

QString EditorWindowController::previewFullDetail() const {
    return editorPreviewResolutionDetail(EditorPreviewResolutionMode::full);
}

QString EditorWindowController::previewLowLabel() const {
    return editorPreviewResolutionLabel(EditorPreviewResolutionMode::low);
}

QString EditorWindowController::previewLowDetail() const {
    return editorPreviewResolutionDetail(EditorPreviewResolutionMode::low);
}

bool EditorWindowController::isPlaying() const {
    return m_playbackController && m_playbackController->isPlaying();
}

bool EditorWindowController::canPlay() const {
    return m_playbackController && m_playbackController->canPlay();
}

double EditorWindowController::monitorPlaybackRate() const {
    return m_playbackController ? double(m_playbackController->playbackRate()) : 1.0;
}

bool EditorWindowController::loopPlaybackEnabled() const {
    return m_playbackController && m_playbackController->loopPlaybackEnabled();
}

bool EditorWindowController::seekAutoPlayEnabled() const {
    return m_playbackController && m_playbackController->seekAutoPlayEnabled();
}

void EditorWindowController::setMonitorPlaybackRate(double rate) {
    if (!m_playbackController)
        return;
    m_playbackController->setPlaybackRate(float(rate));
    emit playbackChanged();
}

void EditorWindowController::cycleMonitorPlaybackRate() {
    static constexpr double kRates[] = {0.5, 0.75, 1.0, 1.25, 1.5, 2.0};
    const double cur = monitorPlaybackRate();
    double next = kRates[0];
    for (int i = 0; i < 6; ++i) {
        if (std::abs(cur - kRates[i]) < 0.05) {
            next = kRates[(i + 1) % 6];
            break;
        }
    }
    setMonitorPlaybackRate(next);
}

void EditorWindowController::setLoopPlaybackEnabled(bool enabled) {
    if (!m_playbackController)
        return;
    m_playbackController->setLoopPlaybackEnabled(enabled);
    emit playbackChanged();
}

void EditorWindowController::toggleLoopPlayback() {
    setLoopPlaybackEnabled(!loopPlaybackEnabled());
}

void EditorWindowController::setSeekAutoPlayEnabled(bool enabled) {
    if (!m_playbackController)
        return;
    m_playbackController->setSeekAutoPlayEnabled(enabled);
    emit playbackChanged();
}

void EditorWindowController::toggleSeekAutoPlay() {
    setSeekAutoPlayEnabled(!seekAutoPlayEnabled());
}

double EditorWindowController::outputTime() const {
    return m_playbackController ? m_playbackController->outputTime() : 0.0;
}

double EditorWindowController::outputDuration() const {
    return m_mediaSession ? m_mediaSession->outputDuration() : 0.0;
}

QString EditorWindowController::currentTimeText() const {
    return m_cachedCurrentTimeText;
}

QString EditorWindowController::durationText() const {
    return EditorTransportFormat::timestamp(outputDuration());
}

bool EditorWindowController::previewStatusVisible() const {
    if (!m_mediaSession || !m_playbackController)
        return isOpen();
    return !(m_mediaSession->lifecycle() == EditorMediaLifecycle::ready &&
             m_playbackController->lifecycle().kind == EditorPlaybackLifecycle::Kind::ready);
}

QString EditorWindowController::previewStatusTitle() const {
    if (!m_mediaSession || !m_playbackController)
        return QStringLiteral("正在载入项目");
    const auto media = m_mediaSession->lifecycle();
    const auto play = m_playbackController->lifecycle().kind;
    if (play == EditorPlaybackLifecycle::Kind::failed)
        return QStringLiteral("预览准备失败");
    if (media == EditorMediaLifecycle::empty)
        return QStringLiteral("正在载入项目");
    if (media == EditorMediaLifecycle::preparing)
        return m_mediaSession->prepared().has_value() ? QStringLiteral("正在更新预览")
                                                      : QStringLiteral("正在准备预览");
    if (media == EditorMediaLifecycle::failed)
        return QStringLiteral("预览准备失败");
    if (play == EditorPlaybackLifecycle::Kind::empty ||
        play == EditorPlaybackLifecycle::Kind::preparing)
        return QStringLiteral("正在准备首帧");
    return {};
}

QString EditorWindowController::previewStatusDetail() const {
    if (!m_mediaSession || !m_playbackController)
        return QStringLiteral("准备录屏、摄像头和声音素材");
    const auto media = m_mediaSession->lifecycle();
    const auto &play = m_playbackController->lifecycle();
    if (play.kind == EditorPlaybackLifecycle::Kind::failed)
        return play.message;
    if (media == EditorMediaLifecycle::empty)
        return QStringLiteral("准备录屏、摄像头和声音素材");
    if (media == EditorMediaLifecycle::preparing)
        return m_mediaSession->prepared().has_value()
                   ? QStringLiteral("当前画面保持可见，更新完成后自动切换")
                   : QStringLiteral("首帧就绪后会自动显示");
    if (media == EditorMediaLifecycle::failed)
        return m_mediaSession->errorMessage().isEmpty() ? QStringLiteral("无法读取当前项目素材")
                                                        : m_mediaSession->errorMessage();
    if (play.kind == EditorPlaybackLifecycle::Kind::empty ||
        play.kind == EditorPlaybackLifecycle::Kind::preparing)
        return QStringLiteral("画面就绪后再启用播放，避免出现黑闪");
    return {};
}

bool EditorWindowController::previewStatusShowsProgress() const {
    if (!m_mediaSession || !m_playbackController)
        return true;
    const auto media = m_mediaSession->lifecycle();
    const auto play = m_playbackController->lifecycle().kind;
    return play != EditorPlaybackLifecycle::Kind::failed && media != EditorMediaLifecycle::failed;
}

bool EditorWindowController::previewStatusBlocking() const {
    if (!m_mediaSession || !m_playbackController)
        return true;
    const auto media = m_mediaSession->lifecycle();
    const auto play = m_playbackController->lifecycle().kind;
    if (play == EditorPlaybackLifecycle::Kind::failed || media == EditorMediaLifecycle::empty ||
        media == EditorMediaLifecycle::failed)
        return true;
    if (media == EditorMediaLifecycle::preparing)
        return !m_mediaSession->prepared().has_value();
    if (play == EditorPlaybackLifecycle::Kind::empty ||
        play == EditorPlaybackLifecycle::Kind::preparing)
        return !m_playbackController->endpoints().has_value();
    return false;
}

void EditorWindowController::openProject(const QString &path) {
    if (m_isCrossingSaveBarrier || path.isEmpty())
        return;
    m_controller->requestOpenProject(path);
}

void EditorWindowController::openProjectUrl(const QUrl &url) {
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    openProject(path);
}

void EditorWindowController::presentEditor() {
    refreshRecentProjects();
    emit presentWindowRequested();
}

void EditorWindowController::importVideoUrl(const QUrl &url) {
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    importVideoFile(path);
}

void EditorWindowController::importVideoFile(const QString &filePath) {
    if (filePath.isEmpty() || m_isMediaExchangeRunning ||
        (m_exporter && m_exporter->isExporting()))
        return;
    const QString savedFolder = m_preferences ? m_preferences->savedProjectsFolder() : m_workingFolder;
    const auto probeFn = m_deps.probeCameraReplacement;
    m_isMediaExchangeRunning = true;
    if (m_controller && isOpen())
        m_controller->setOperationState(AppPhase::editor, false, true);
    emit mediaExchangeChanged();
    emit presentWindowRequested();

    struct ImportResult {
        QString packagePath;
        QString error;
    };
    auto *watcher = new QFutureWatcher<ImportResult>(this);
    connect(watcher, &QFutureWatcher<ImportResult>::finished, this, [this, watcher] {
        const auto res = watcher->result();
        watcher->deleteLater();
        m_isMediaExchangeRunning = false;
        if (m_controller && isOpen())
            m_controller->setOperationState(AppPhase::editor,
                                            m_exporter && m_exporter->isExporting(), false);
        emit mediaExchangeChanged();
        if (!res.error.isEmpty() || res.packagePath.isEmpty()) {
            reportError(QStringLiteral("导入视频失败：") + res.error);
            return;
        }
        const QString pkg = res.packagePath;
        closeForReplacement([this, pkg](bool ok) {
            if (ok)
                openProject(pkg);
        });
    });
    watcher->setFuture(QtConcurrent::run([filePath, savedFolder, probeFn]() -> ImportResult {
        try {
            return {ProjectMediaExchange::importVideoAsProject(filePath, savedFolder, probeFn), {}};
        } catch (const std::exception &e) {
            return {{}, QString::fromUtf8(e.what())};
#ifdef Q_OS_WIN
        } catch (const winrt::hresult_error &e) {
            return {{}, QString::fromWCharArray(e.message().c_str())};
#endif
        } catch (...) {
            return {{}, QStringLiteral("未知错误")};
        }
    }));
}

void EditorWindowController::handleDroppedUrls(const QList<QUrl> &urls) {
    emit presentWindowRequested();
    bool handledAny = false;
    for (const QUrl &url : urls) {
        if (!url.isLocalFile())
            continue;
        const QString local = url.toLocalFile();
        const QFileInfo info(local);
        if (info.isDir()) {
            const QString ext = info.suffix().toLower();
            const QDir dir(local);
            if (ext == QLatin1String("dogsc") || ext == QLatin1String("dogscproject") ||
                QFileInfo::exists(dir.filePath(QStringLiteral("project.json"))) ||
                QFileInfo::exists(dir.filePath(QStringLiteral("project.previous.json")))) {
                closeForReplacement([this, local](bool ok) {
                    if (ok)
                        openProject(local);
                });
                return;
            }
            continue;
        }
        const QString ext = info.suffix().toLower();
        if (videoExtensions().contains(ext)) {
            importVideoFile(local);
            return;
        }
        if (imageExtensions().contains(ext) && isOpen()) {
            addStickerFromFile(local);
            handledAny = true;
        }
    }
    if (!handledAny)
        reportError(QStringLiteral("支持拖入 .dogscproject / .dogsc 项目文件夹、视频文件（MP4/MOV/M4V/MKV/WebM/AVI）或贴图图片。"));
}

void EditorWindowController::refreshRecentProjects() {
    const QString saved = m_preferences ? m_preferences->savedProjectsFolder() : QString{};
    const auto snapshot = ProjectCatalogSnapshot::load(saved, m_workingFolder, 6);
    QVariantList list;
    const QString cur = QDir::cleanPath(packagePath());
    for (const auto &entry : snapshot.recent) {
        if (!cur.isEmpty() && QDir::cleanPath(entry.path).compare(cur, Qt::CaseInsensitive) == 0)
            continue;
        list.append(QVariantMap{
            {QStringLiteral("path"), entry.path},
            {QStringLiteral("title"), entry.title},
        });
    }
    if (list != m_recentProjects) {
        m_recentProjects = std::move(list);
        emit recentProjectsChanged();
    }
}

void EditorWindowController::requestClose() {
    if (m_isCrossingSaveBarrier || m_isDeletingProject)
        return;
    if (m_library && m_library->isImporting()) {
        reportError(QStringLiteral("正在导入媒体文件，请稍后再关闭项目。"));
        return;
    }
    if (!isOpen()) {
        emit closeWindowRequested();
        return;
    }
    resolveExternalAction();
    m_controller->closeProject([this](ProjectPersistenceResult result) {
        if (result.error.isEmpty() && result.detachedSession)
            emit closeWindowRequested();
    });
}

void EditorWindowController::closeForReplacement(std::function<void(bool)> completion) {
    if (!isOpen()) {
        if (completion)
            completion(true);
        return;
    }
    if (m_isCrossingSaveBarrier || m_isDeletingProject || (m_library && m_library->isImporting())) {
        reportError(QStringLiteral("请先完成当前项目的打开、保存、导入或导出操作。"));
        if (completion)
            completion(false);
        return;
    }
    resolveExternalAction();
    m_isCrossingSaveBarrier = true;
    m_controller->closeProject([this, done = std::move(completion)](ProjectPersistenceResult res) {
        m_isCrossingSaveBarrier = false;
        const bool ok = res.error.isEmpty() && res.detachedSession.has_value();
        if (ok)
            emit closeWindowRequested();
        if (done)
            done(ok);
    });
}

void EditorWindowController::flushForTermination(std::function<void(bool)> completion) {
    if (!isOpen()) {
        if (completion)
            completion(true);
        return;
    }
    if (m_isCrossingSaveBarrier) {
        reportError(QStringLiteral("请先完成当前项目的打开、保存或导出操作。"));
        if (completion)
            completion(false);
        return;
    }
    resolveExternalAction();
    m_isCrossingSaveBarrier = true;
    m_controller->save([this, done = std::move(completion)](ProjectPersistenceResult res) {
        m_isCrossingSaveBarrier = false;
        const bool ok = res.error.isEmpty();
        if (!ok)
            reportError(QStringLiteral("保存项目失败：") + res.error);
        if (done)
            done(ok);
    });
}

void EditorWindowController::saveNow() {
    if (!isOpen())
        return;
    const QPointer<EditorWindowController> weak(this);
    m_controller->save([weak](ProjectPersistenceResult result) {
        if (weak && !result.error.isEmpty())
            weak->reportError(QStringLiteral("保存失败：") + result.error);
    });
}

bool EditorWindowController::canExportSourceMedia() const {
    return isOpen() && !m_isMediaExchangeRunning && hasSourceMedia();
}

bool EditorWindowController::canReplaceCamera() const {
    return isOpen() && !m_isMediaExchangeRunning && !(m_exporter && m_exporter->isExporting()) &&
           currentProject() && currentProject()->media && currentProject()->media->camera.has_value();
}

void EditorWindowController::exportSourceMediaToUrl(const QUrl &url) {
    exportSourceMediaToDirectory(url.isLocalFile() ? url.toLocalFile() : url.toString());
}

void EditorWindowController::exportSourceMediaToDirectory(const QString &parentFolder) {
    if (!canExportSourceMedia() || parentFolder.isEmpty() || !m_context || !m_context->media.source)
        return;
    ProjectSourceMediaFiles sources;
    sources.screen = m_context->media.source->path;
    sources.camera = m_context->media.camera ? m_context->media.camera->path : QString{};
    sources.microphone = m_context->media.microphone ? m_context->media.microphone->path : QString{};
    const QString title = projectTitle();

    m_isMediaExchangeRunning = true;
    if (m_controller)
        m_controller->setOperationState(AppPhase::editor, m_exporter && m_exporter->isExporting(),
                                        true);
    emit mediaExchangeChanged();

    struct ExportResult {
        QString folder;
        QString error;
    };
    auto *watcher = new QFutureWatcher<ExportResult>(this);
    connect(watcher, &QFutureWatcher<ExportResult>::finished, this, [this, watcher] {
        const auto res = watcher->result();
        watcher->deleteLater();
        m_isMediaExchangeRunning = false;
        if (m_controller && isOpen())
            m_controller->setOperationState(AppPhase::editor,
                                            m_exporter && m_exporter->isExporting(), false);
        emit mediaExchangeChanged();
        if (!res.error.isEmpty()) {
            reportError(QStringLiteral("导出源文件失败：") + res.error);
            return;
        }
        if (m_deps.revealPath)
            m_deps.revealPath(res.folder);
        emit sourceMediaExported(res.folder);
    });
    watcher->setFuture(QtConcurrent::run([sources, title, parentFolder]() -> ExportResult {
        try {
            return {ProjectMediaExchange::exportSources(sources, title, parentFolder), {}};
        } catch (const std::exception &e) {
            return {{}, QString::fromUtf8(e.what())};
#ifdef Q_OS_WIN
        } catch (const winrt::hresult_error &e) {
            return {{}, QString::fromWCharArray(e.message().c_str())};
#endif
        } catch (...) {
            return {{}, QStringLiteral("未知错误")};
        }
    }));
}

void EditorWindowController::replaceCameraFromUrl(const QUrl &url) {
    replaceCameraFromFile(url.isLocalFile() ? url.toLocalFile() : url.toString());
}

void EditorWindowController::replaceCameraFromFile(const QString &filePath) {
    if (!canReplaceCamera() || filePath.isEmpty() || !m_context || !m_context->resources.session)
        return;
    const QString expectedSessionId = m_context->id;
    const QString expectedPackage = QDir::cleanPath(m_context->resources.session->packagePath);
    const RecordingSession session = *m_context->resources.session;
    const auto probeFn = m_deps.probeCameraReplacement;

    m_isMediaExchangeRunning = true;
    if (m_controller)
        m_controller->setOperationState(AppPhase::editor, m_exporter && m_exporter->isExporting(),
                                        true);
    emit mediaExchangeChanged();

    struct ReplaceResult {
        std::optional<ImportedCameraMedia> imported;
        QString error;
    };
    auto *watcher = new QFutureWatcher<ReplaceResult>(this);
    connect(watcher, &QFutureWatcher<ReplaceResult>::finished, this,
            [this, watcher, expectedSessionId, expectedPackage] {
                const auto res = watcher->result();
                watcher->deleteLater();
                m_isMediaExchangeRunning = false;
                if (m_controller && isOpen())
                    m_controller->setOperationState(
                        AppPhase::editor, m_exporter && m_exporter->isExporting(), false);
                emit mediaExchangeChanged();

                if (!res.error.isEmpty() || !res.imported) {
                    reportError(QStringLiteral("替换摄像头文件失败：") + res.error);
                    return;
                }
                if (!m_context || !m_context->resources.session ||
                    m_context->id != expectedSessionId ||
                    QDir::cleanPath(m_context->resources.session->packagePath)
                            .compare(expectedPackage, Qt::CaseInsensitive) != 0 ||
                    !currentProject() || !currentProject()->media) {
                    QDir(res.imported->folderPath).removeRecursively();
                    return;
                }

                QString oldReplacementDir;
                if (currentProject()->media->camera) {
                    const QString prevRel = currentProject()->media->camera->relativePath;
                    if (prevRel.startsWith(QStringLiteral("media/camera-replacement-"),
                                           Qt::CaseInsensitive) &&
                        prevRel.compare(res.imported->cameraRelativePath, Qt::CaseInsensitive) != 0) {
                        const QString prevAbs =
                            m_context->resources.session->recordingPath(prevRel);
                        oldReplacementDir = QFileInfo(prevAbs).absolutePath();
                    }
                }

                RecorderProject replacement = *currentProject();
                replacement.media->camera = MediaReference{res.imported->cameraRelativePath};
                if (m_workspace && m_workspace->document())
                    m_workspace->document()->replace(replacement);

                auto updatedCtx = std::make_shared<EditorSessionContext>(*m_context);
                updatedCtx->media.camera = EditorMediaInput::fromPath(res.imported->cameraPath);
                updatedCtx->mediaRevision += 1;
                m_context = std::move(updatedCtx);

                if (m_exporter)
                    m_exporter->bind(editorStore(), m_mediaSession.get(), packagePath());
                syncMediaPreparation();
                if (!oldReplacementDir.isEmpty())
                    QDir(oldReplacementDir).removeRecursively();
                saveNow();
                emit sessionChanged();
                emit projectChanged();
                emit cameraReplaced(res.imported->cameraPath);
            });
    watcher->setFuture(QtConcurrent::run([filePath, session, probeFn]() -> ReplaceResult {
        try {
            ProjectMediaExchange::inspectCameraReplacement(filePath, probeFn);
            return {ProjectMediaExchange::importCameraReplacement(filePath, session), {}};
        } catch (const std::exception &e) {
            return {std::nullopt, QString::fromUtf8(e.what())};
#ifdef Q_OS_WIN
        } catch (const winrt::hresult_error &e) {
            return {std::nullopt, QString::fromWCharArray(e.message().c_str())};
#endif
        } catch (...) {
            return {std::nullopt, QStringLiteral("未知错误")};
        }
    }));
}

void EditorWindowController::revealProject() {
    const QString path = packagePath();
    if (path.isEmpty())
        return;
    if (m_deps.revealPath)
        m_deps.revealPath(path);
}

QString EditorWindowController::resolvedProjectsFolderPath() const {
    const QString pkg = packagePath();
    if (!pkg.isEmpty())
        return QFileInfo(pkg).absolutePath();
    if (m_preferences)
        return m_preferences->savedProjectsFolder();
    return {};
}

QString EditorWindowController::resolvedExportFolderPath() const {
    if (m_exporter) {
        const QString completed = m_exporter->completedExportPath();
        if (!completed.isEmpty())
            return QFileInfo(completed).absolutePath();
        const QString outDir = m_exporter->outputDirectory();
        if (!outDir.isEmpty())
            return outDir;
    }
    if (m_preferences)
        return m_preferences->exportDirectory();
    return {};
}

void EditorWindowController::openProjectsFolder() {
    const QString dir = resolvedProjectsFolderPath();
    if (dir.isEmpty())
        return;
    QDir().mkpath(dir);
    if (m_deps.revealPath)
        m_deps.revealPath(dir);
}

void EditorWindowController::openExportFolder() {
    const QString dir = resolvedExportFolderPath();
    if (dir.isEmpty())
        return;
    QDir().mkpath(dir);
    if (m_deps.revealPath)
        m_deps.revealPath(dir);
}

void EditorWindowController::deleteProject() {
    if (!isOpen() || isCropping() || m_isDeletingProject)
        return;
    if ((m_exporter && m_exporter->isExporting()) || m_isMediaExchangeRunning ||
        (m_library && m_library->isImporting())) {
        reportError(QStringLiteral("当前正在导出、导入或处理媒体文件，请稍后再删除项目。"));
        return;
    }
    const QString path = packagePath();
    if (path.isEmpty())
        return;
    QPointer<EditorWindowController> weakSelf(this);
    const auto performTrash = [weakSelf, path] {
        if (!weakSelf || weakSelf->m_isDeletingProject)
            return;
        weakSelf->m_isDeletingProject = true;
        weakSelf->resolveExternalAction();
        weakSelf->m_workspace->persistence()->invalidateCurrentSession([weakSelf, path](ProjectPersistenceResult) {
            if (!weakSelf)
                return;
            if (weakSelf->m_controller)
                weakSelf->m_controller->releasePackageLock();
            // On Windows, any open IMFSourceReader / VideoReader handle inside the
            // .dogscproject folder blocks IFileOperation::DeleteItem (moveToTrash). Release
            // all playback, preview, thumbnail and waveform handles BEFORE trashing.
            if (weakSelf->m_canvasOverlay)
                weakSelf->m_canvasOverlay->unbind();
            if (weakSelf->m_exporter)
                weakSelf->m_exporter->unbind();
            if (weakSelf->m_library)
                weakSelf->m_library->unbind();
            if (weakSelf->m_aiAssistant)
                weakSelf->m_aiAssistant->unbind();
            if (weakSelf->m_inspector)
                weakSelf->m_inspector->unbind();
            if (weakSelf->m_timeline)
                weakSelf->m_timeline->unbind();
            weakSelf->m_planCache.invalidate();
            if (weakSelf->m_previewSurface)
                weakSelf->m_previewSurface->surface().invalidate();
            if (weakSelf->m_playbackController) {
                weakSelf->m_playbackController->invalidate();
                weakSelf->m_playbackController.reset();
            }
            if (weakSelf->m_mediaSession) {
                weakSelf->m_mediaSession->invalidate();
                weakSelf->m_mediaSession.reset();
            }

            const auto trashFn = weakSelf->m_deps.trashPath;
            auto *watcher = new QFutureWatcher<bool>(weakSelf);
            QObject::connect(watcher, &QFutureWatcher<bool>::finished, weakSelf,
                             [weakSelf, watcher] {
                                 const bool trashed = watcher->result();
                                 watcher->deleteLater();
                                 if (!weakSelf)
                                     return;
                                 weakSelf->m_isDeletingProject = false;
                                 if (!trashed) {
                                     // Restore package lock and editor bindings if trashing failed.
                                     if (weakSelf->m_controller)
                                         weakSelf->m_controller->reacquirePackageLock();
                                     weakSelf->onContextChanged();
                                     weakSelf->reportError(QStringLiteral(
                                         "无法将项目移到回收站，请确认没有其他程序正在占用该项目文件。"));
                                     return;
                                 }
                                 weakSelf->m_context.reset();
                                 if (weakSelf->m_controller)
                                     weakSelf->m_controller->setOperationState(AppPhase::setup);
                                 emit weakSelf->sessionChanged();
                                 emit weakSelf->closeWindowRequested();
                             });
            watcher->setFuture(QtConcurrent::run([path, trashFn]() -> bool {
                ProjectStore::waitForPendingStaging(std::chrono::milliseconds(1500));
                if (!trashFn)
                    return false;
                for (int attempt = 0; attempt < 10; ++attempt) {
                    if (trashFn(path))
                        return true;
                    QThread::msleep(50);
                }
                return false;
            }));
        });
    };
    if (!m_dialogs) {
        performTrash();
        return;
    }
    AppDialog dialog;
    dialog.title = trText("将当前项目移到回收站？");
    dialog.message = trText("项目包及其录制素材将移到回收站。");
    dialog.itemTitle = projectTitle();
    dialog.layout = AppDialog::Layout::projectDecision;
    dialog.actions = {
        {QStringLiteral("cancel"), trText("取消"), AppDialog::Action::Role::cancel},
        {QStringLiteral("trash"), trText("移到回收站"), AppDialog::Action::Role::destructive},
    };
    m_dialogs->present(std::move(dialog), [performTrash](const AppDialog::Response &response) {
        if (response.actionID == QStringLiteral("trash"))
            performTrash();
    });
}

void EditorWindowController::renameProject(const QString &newTitle) {
    auto *store = editorStore();
    if (!store)
        return;
    const QString trimmed = newTitle.trimmed();
    if (trimmed.isEmpty() || trimmed == store->project().title)
        return;
    RecorderProject renamed = store->project();
    renamed.title = trimmed;
    try {
        if (const auto cmd = ProjectCommand::replacing(store->project(), renamed))
            store->perform(*cmd, QStringLiteral("重命名项目"));
        // Relocate saved .dogscproject folder to match title when idle; flushAndMove()
        // saves and moves atomically, avoiding a concurrent saveNow() + moveProject() race.
        bool startedMove = false;
        if (m_context && m_context->resources.session &&
            !(m_exporter && m_exporter->isExporting()) && !m_isMediaExchangeRunning &&
            !m_isDeletingProject && !(m_library && m_library->isImporting())) {
            const QString currentPath = m_context->resources.session->packagePath;
            if (!ProjectStore::isWorkingProject(currentPath, m_workingFolder)) {
                const QFileInfo info(currentPath);
                QString base = ProjectStore::sanitizedPackageBaseName(trimmed);
                if (base.isEmpty())
                    base = QStringLiteral("未命名录制");
                const QString target =
                    info.dir().filePath(base + QStringLiteral(".dogscproject"));
                if (QDir::cleanPath(target).compare(QDir::cleanPath(currentPath),
                                                    Qt::CaseInsensitive) != 0) {
                    if (QFileInfo::exists(target)) {
                        reportError(QStringLiteral("已更新项目标题，但同名项目目录已存在，未重命名文件夹。"));
                    } else {
                        // Release all open handles inside the package before renaming on Windows.
                        if (m_canvasOverlay)
                            m_canvasOverlay->unbind();
                        if (m_exporter)
                            m_exporter->unbind();
                        if (m_library)
                            m_library->unbind();
                        if (m_aiAssistant)
                            m_aiAssistant->unbind();
                        if (m_inspector)
                            m_inspector->unbind();
                        if (m_timeline)
                            m_timeline->unbind();
                        m_planCache.invalidate();
                        if (m_previewSurface)
                            m_previewSurface->surface().invalidate();
                        if (m_playbackController) {
                            m_playbackController->invalidate();
                            m_playbackController.reset();
                        }
                        if (m_mediaSession) {
                            m_mediaSession->invalidate();
                            m_mediaSession.reset();
                        }
                        const QPointer<EditorWindowController> weak(this);
                        m_controller->moveProject(
                            target, [weak](ProjectPersistenceResult result) {
                                if (!weak)
                                    return;
                                if (!result.move.has_value()) {
                                    weak->onContextChanged();
                                    if (!result.error.isEmpty()) {
                                        weak->reportError(QStringLiteral("重命名项目目录失败：") +
                                                          result.error);
                                    }
                                }
                            });
                        startedMove = true;
                    }
                }
            }
        }
        if (!startedMove)
            saveNow();
    } catch (const std::exception &e) {
        reportError(QString::fromUtf8(e.what()));
    }
}

void EditorWindowController::undo() {
    auto *store = editorStore();
    if (!store || isCropping() || !store->canUndo())
        return;
    const QString name = store->undoActionName();
    if (store->undo())
        presentUndoToast(false, name);
}

void EditorWindowController::redo() {
    auto *store = editorStore();
    if (!store || isCropping() || !store->canRedo())
        return;
    const QString name = store->redoActionName();
    if (store->redo())
        presentUndoToast(true, name);
}

void EditorWindowController::presentUndoToast(bool redo, const QString &actionName) {
    m_undoToastId = (m_undoToastId % 100000) + 1;
    m_undoToastIsRedo = redo;
    m_undoToastActionName = actionName;
    emit undoToastChanged();
    m_undoToastTimer.start();
}

void EditorWindowController::reportError(const QString &message) {
    if (message.isEmpty())
        return;
    m_errorMessage = message;
    ++m_errorRevision;
    emit noticeChanged();
}

void EditorWindowController::clearError() {
    if (m_errorMessage.isEmpty())
        return;
    m_errorMessage.clear();
    emit noticeChanged();
}

void EditorWindowController::reportPersistenceFailure() {
    const QString msg = persistenceFailureMessage();
    if (!msg.isEmpty())
        reportError(QStringLiteral("自动保存失败：") + msg);
}

void EditorWindowController::selectInspector(const QString &tabId) {
    auto *store = editorStore();
    if (!store || isCropping())
        return;
    const auto tab = editorInspectorTabFromId(tabId);
    if (!tab)
        return;
    const bool wasFrameTab = selectedInspector() == QLatin1String("frame");
    m_explicitInspectorTab = *tab;
    using K = EditorSelection::Kind;
    switch (*tab) {
    case EditorInspectorTab::frame:
        if (wasFrameTab || !store->selection() || store->selection()->kind != K::primarySegment)
            store->setSelection(EditorSelection{K::canvas});
        break;
    case EditorInspectorTab::opening:
        store->setSelection(EditorSelection{K::canvas});
        break;
    case EditorInspectorTab::zoom:
        if (!store->selection() || store->selection()->kind != K::zoom)
            store->setSelection(EditorSelection{K::zoomTrack});
        break;
    case EditorInspectorTab::cursor:
        store->setSelection(EditorSelection{K::cursor});
        break;
    case EditorInspectorTab::camera:
        store->setSelection(EditorSelection{K::camera});
        break;
    case EditorInspectorTab::audio:
        if (!store->selection() || store->selection()->kind != K::primarySegment) {
            const bool sourceHasAudio = m_mediaSession && m_mediaSession->inventories().source.hasAudio();
            store->setSelection(EditorSelection{
                K::audio, {}, sourceHasAudio ? EditorAudioTrack::system : EditorAudioTrack::microphone});
        }
        break;
    }
    emit selectionChanged();
    if (m_inspector)
        m_inspector->notifyProjectOrSelectionChanged();
}

void EditorWindowController::selectCanvas() {
    auto *store = editorStore();
    if (!store || isCropping())
        return;
    store->setSelection(EditorSelection{EditorSelection::Kind::canvas});
}

void EditorWindowController::clearSelection() {
    auto *store = editorStore();
    if (!store || isCropping())
        return;
    store->setSelection(std::nullopt);
}

void EditorWindowController::setAspectRatioPreset(const QString &presetId) {
    auto *store = editorStore();
    if (!store || !cropPresentation().permits(EditorCropToolbarAction::changeCanvasAspectRatio))
        return;
    CanvasAspectRatio base = CanvasAspectRatio::adaptive;
    if (presetId == QLatin1String("adaptive")) base = CanvasAspectRatio::adaptive;
    else if (presetId == QLatin1String("landscape")) base = CanvasAspectRatio::landscape;
    else if (presetId == QLatin1String("standard")) base = CanvasAspectRatio::standard;
    else if (presetId == QLatin1String("cinema")) base = CanvasAspectRatio::cinema;
    else if (presetId == QLatin1String("square")) base = CanvasAspectRatio::square;
    else if (presetId == QLatin1String("custom")) base = CanvasAspectRatio::custom;
    else return;

    CanvasStyle next = store->project().canvas;
    const bool keepPortrait = canvasAspectIsPortrait();
    next.aspectRatio = (base == CanvasAspectRatio::adaptive || base == CanvasAspectRatio::square ||
                        base == CanvasAspectRatio::custom)
                           ? base
                           : orientedRatio(base, keepPortrait);
    try {
        if (const auto cmd = ProjectCommand::replacing(store->project().canvas, next))
            store->perform(*cmd, QStringLiteral("调整画布比例"));
    } catch (const std::exception &e) {
        reportError(QString::fromUtf8(e.what()));
    }
}

void EditorWindowController::setAspectOrientation(bool portrait) {
    auto *store = editorStore();
    if (!store || !cropPresentation().permits(EditorCropToolbarAction::changeCanvasAspectRatio))
        return;
    CanvasStyle next = store->project().canvas;
    const auto base = basePresetRatio(next.aspectRatio);
    next.aspectRatio = orientedRatio(base, portrait);
    try {
        if (const auto cmd = ProjectCommand::replacing(store->project().canvas, next))
            store->perform(*cmd, QStringLiteral("调整画布比例"));
    } catch (const std::exception &e) {
        reportError(QString::fromUtf8(e.what()));
    }
}

bool EditorWindowController::isValidCustomAspectRatio(double width, double height) const {
    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0.0 || height <= 0.0)
        return false;
    const double ratio = width / height;
    return ratio >= 0.1 && ratio <= 10.0;
}

bool EditorWindowController::setCustomAspectRatio(double width, double height) {
    auto *store = editorStore();
    if (!store || !cropPresentation().permits(EditorCropToolbarAction::changeCanvasAspectRatio))
        return false;
    if (!isValidCustomAspectRatio(width, height))
        return false;
    CanvasStyle next = store->project().canvas;
    next.customWidth = width;
    next.customHeight = height;
    next.aspectRatio = CanvasAspectRatio::custom;
    try {
        if (const auto cmd = ProjectCommand::replacing(store->project().canvas, next))
            store->perform(*cmd, QStringLiteral("调整画布比例"));
        return true;
    } catch (const std::exception &e) {
        reportError(QString::fromUtf8(e.what()));
        return false;
    }
}

void EditorWindowController::beginCrop() {
    auto *store = editorStore();
    if (!store || !cropPresentation().permits(EditorCropToolbarAction::beginCrop))
        return;
    if (m_playbackController) {
        m_playbackController->endHoverPreview();
        m_playbackController->pause();
    }
    store->beginInteraction(EditorTool::crop, EditorSelection{EditorSelection::Kind::crop});
    emit projectChanged();
    emit persistenceChanged();
    syncPreviewSurface();
}

void EditorWindowController::beginCropDrag() {
    if (!isCropping())
        return;
    if (const auto *project = currentPreviewProject())
        m_cropDragOrigin = project->canvas.crop.clamped();
}

void EditorWindowController::updateCropMove(double dx, double dy) {
    auto *store = editorStore();
    if (!store || !isCropping())
        return;
    if (!m_cropDragOrigin)
        m_cropDragOrigin = store->previewProject().canvas.crop.clamped();
    const auto moved = EditorCropGeometry::movedCrop(*m_cropDragOrigin, dx, dy);
    store->updateInteraction([moved](RecorderProject &p) { p.canvas.crop = moved; });
}

void EditorWindowController::updateCropResize(const QString &handle, double dx, double dy) {
    auto *store = editorStore();
    if (!store || !isCropping())
        return;
    const auto parsed = EditorCropGeometry::handleFromName(handle);
    if (!parsed)
        return;
    if (!m_cropDragOrigin)
        m_cropDragOrigin = store->previewProject().canvas.crop.clamped();
    const QSizeF srcPx = sourcePixelSize();
    auto resized = EditorCropGeometry::resizedCrop(*m_cropDragOrigin, *parsed, dx, dy, srcPx);
    // v0.4.5: Follow the current canvas fixed aspect ratio during crop resize;
    // when the canvas is set to adaptive, allow free-form cropping.
    const auto &canvas = store->previewProject().canvas;
    double targetCanvasAspect = 0.0;
    switch (canvas.aspectRatio) {
    case CanvasAspectRatio::landscape: targetCanvasAspect = 16.0 / 9.0; break;
    case CanvasAspectRatio::standard: targetCanvasAspect = 4.0 / 3.0; break;
    case CanvasAspectRatio::portrait: targetCanvasAspect = 9.0 / 16.0; break;
    case CanvasAspectRatio::square: targetCanvasAspect = 1.0; break;
    case CanvasAspectRatio::standardPortrait: targetCanvasAspect = 3.0 / 4.0; break;
    case CanvasAspectRatio::cinema: targetCanvasAspect = 21.0 / 9.0; break;
    case CanvasAspectRatio::cinemaPortrait: targetCanvasAspect = 9.0 / 21.0; break;
    case CanvasAspectRatio::custom:
        if (canvas.customWidth > 0 && canvas.customHeight > 0)
            targetCanvasAspect = canvas.customWidth / canvas.customHeight;
        break;
    case CanvasAspectRatio::adaptive:
    default:
        break;
    }
    if (targetCanvasAspect > 0.0 && srcPx.width() > 1.0 && srcPx.height() > 1.0) {
        const double srcAspect = srcPx.width() / srcPx.height();
        const double normRatio = targetCanvasAspect / srcAspect; // desired width / height in normalized coords
        const bool verticalOnly = (handle == QLatin1String("top") || handle == QLatin1String("bottom"));
        if (verticalOnly) {
            const double desiredW = std::clamp(resized.height * normRatio, 0.02, 1.0);
            const double cx = m_cropDragOrigin->x + m_cropDragOrigin->width * 0.5;
            resized.width = desiredW;
            resized.x = std::clamp(cx - desiredW * 0.5, 0.0, 1.0 - desiredW);
            resized.height = resized.width / normRatio;
            if (handle == QLatin1String("top"))
                resized.y = std::clamp(m_cropDragOrigin->y + m_cropDragOrigin->height - resized.height, 0.0, 1.0 - resized.height);
        } else {
            const double desiredH = std::clamp(resized.width / normRatio, 0.02, 1.0);
            const bool anchorBottom = (handle == QLatin1String("topLeft") || handle == QLatin1String("topRight"));
            const bool anchorCenterY = (handle == QLatin1String("left") || handle == QLatin1String("right"));
            resized.height = desiredH;
            if (anchorBottom)
                resized.y = std::clamp(m_cropDragOrigin->y + m_cropDragOrigin->height - desiredH, 0.0, 1.0 - desiredH);
            else if (anchorCenterY)
                resized.y = std::clamp(m_cropDragOrigin->y + (m_cropDragOrigin->height - desiredH) * 0.5, 0.0, 1.0 - desiredH);
            else if (resized.y + resized.height > 1.0)
                resized.height = 1.0 - resized.y;
            resized.width = std::clamp(resized.height * normRatio, 0.02, 1.0);
            if (handle == QLatin1String("left") || handle == QLatin1String("topLeft") || handle == QLatin1String("bottomLeft"))
                resized.x = std::clamp(m_cropDragOrigin->x + m_cropDragOrigin->width - resized.width, 0.0, 1.0 - resized.width);
            else if (resized.x + resized.width > 1.0)
                resized.x = 1.0 - resized.width;
        }
        resized = resized.clamped();
    }
    store->updateInteraction([resized](RecorderProject &p) { p.canvas.crop = resized; });
}

void EditorWindowController::endCropDrag() {
    m_cropDragOrigin.reset();
}

void EditorWindowController::resetCrop() {
    auto *store = editorStore();
    if (!store || !cropPresentation().permits(EditorCropToolbarAction::resetCrop))
        return;
    m_cropDragOrigin.reset();
    store->updateInteraction([](RecorderProject &p) { p.canvas.crop = NormalizedCrop{}; });
}

void EditorWindowController::discardCrop() {
    auto *store = editorStore();
    if (!store || !cropPresentation().permits(EditorCropToolbarAction::cancelCrop))
        return;
    m_cropDragOrigin.reset();
    store->cancelInteraction();
    store->setSelection(EditorSelection{EditorSelection::Kind::screen});
    emit projectChanged();
    emit persistenceChanged();
    syncPreviewSurface();
}

void EditorWindowController::confirmCrop() {
    auto *store = editorStore();
    if (!store || !cropPresentation().permits(EditorCropToolbarAction::confirmCrop))
        return;
    m_cropDragOrigin.reset();
    try {
        store->commitInteraction(QStringLiteral("裁切屏幕"));
    } catch (const std::exception &e) {
        store->cancelInteraction();
        reportError(QString::fromUtf8(e.what()));
    }
    store->setSelection(EditorSelection{EditorSelection::Kind::screen});
    emit projectChanged();
    emit persistenceChanged();
    syncPreviewSurface();
}

void EditorWindowController::setPreviewResolutionMode(const QString &mode) {
    if (!m_preferences)
        return;
    if (mode == QLatin1String("low") || mode == QLatin1String("full"))
        m_preferences->setValue(QStringLiteral("editor.previewResolutionMode"), mode);
}

void EditorWindowController::toggleAppearance(bool currentlyDark) {
    if (!m_preferences)
        return;
    m_preferences->setValue(QStringLiteral("app.appearance"),
                            currentlyDark ? QStringLiteral("light") : QStringLiteral("dark"));
}

void EditorWindowController::togglePlayback() {
    if (m_playbackController && !isCropping())
        m_playbackController->togglePlayback();
}

void EditorWindowController::togglePlaybackFromSpace() {
    if (m_playbackController && !isCropping())
        m_playbackController->togglePlaybackFromUserIntent();
}

void EditorWindowController::stepFrames(int frames) {
    if (!m_playbackController || isCropping())
        return;
    const int fps = currentProject() ? std::max(currentProject()->capture.captureFrameRate, 1) : 60;
    const double duration = std::max(outputDuration(), 0.0);
    const double target = std::clamp(outputTime() + double(frames) / double(fps), 0.0, duration);
    m_playbackController->seek(target, true);
}

void EditorWindowController::seekTo(double seconds) {
    if (!m_playbackController || isCropping())
        return;
    const double target = std::clamp(seconds, 0.0, std::max(outputDuration(), 0.0));
    const bool autoPlay = seekAutoPlayEnabled();
    m_playbackController->seek(target, true, autoPlay, !autoPlay);
}

void EditorWindowController::beginScrubbing() {
    if (m_playbackController && !isCropping())
        m_playbackController->beginScrubbing();
}

void EditorWindowController::updateScrubbing(double seconds) {
    if (m_playbackController && !isCropping())
        m_playbackController->updateScrubbing(std::clamp(seconds, 0.0, std::max(outputDuration(), 0.0)));
}

void EditorWindowController::endScrubbing() {
    if (m_playbackController)
        m_playbackController->endScrubbing();
}

void EditorWindowController::updateHoverPreview(double seconds) {
    if (!m_playbackController || isCropping() || isPlaying())
        return;
    if (m_preferences && !m_preferences->timelineHoverPreviewEnabled())
        return;
    m_playbackController->updateHoverPreview(std::clamp(seconds, 0.0, std::max(outputDuration(), 0.0)));
}

void EditorWindowController::endHoverPreview() {
    if (m_playbackController)
        m_playbackController->endHoverPreview();
}

double EditorWindowController::overlayInsertionTime() const {
    const double duration = std::max(outputDuration(), 0.0);
    const double minimumVisibleDuration = std::min(0.25, duration);
    return std::clamp(outputTime(), 0.0, std::max(duration - minimumVisibleDuration, 0.0));
}

void EditorWindowController::addMosaicAtPlayhead() {
    auto *store = editorStore();
    if (!store || isCropping() || outputDuration() <= 0.0)
        return;
    const double t = overlayInsertionTime();
    if (m_playbackController)
        m_playbackController->seek(t, true);
    try {
        store->addMosaic(t, outputDuration());
    } catch (const std::exception &e) {
        reportError(QString::fromUtf8(e.what()));
    }
}

void EditorWindowController::addStickerFromUrl(const QUrl &url) {
    addStickerFromFile(url.isLocalFile() ? url.toLocalFile() : url.toString());
}

void EditorWindowController::addStickerFromFile(const QString &filePath) {
    if (filePath.isEmpty() || !m_context || !m_context->resources.session || isCropping() ||
        outputDuration() <= 0.0)
        return;
    const RecordingSession session = *m_context->resources.session;
    std::optional<ImportedProjectAsset> imported;
    try {
        imported = ProjectStore::importAsset(filePath, QStringLiteral("overlay"), session);
        commitSticker(imported->relativePath);
    } catch (const std::exception &e) {
        if (imported) {
            try {
                ProjectStore::discardImportedAsset(*imported, session);
            } catch (const std::exception &) {
            }
        }
        reportError(QString::fromUtf8(e.what()));
    }
}

QString EditorWindowController::importBackgroundAssetFile(const QString &filePath) {
    if (filePath.isEmpty() || !m_context || !m_context->resources.session)
        return {};
    try {
        const QString ext = QFileInfo(filePath).suffix().toLower();
        const QString prefix = videoExtensions().contains(ext) ? QStringLiteral("background-video")
                                                               : QStringLiteral("wallpaper");
        const auto imported =
            ProjectStore::importAsset(filePath, prefix, *m_context->resources.session);
        return imported.relativePath;
    } catch (const std::exception &e) {
        reportError(QString::fromUtf8(e.what()));
        return {};
    }
}

bool EditorWindowController::canPasteOverlayImage() const {
    const auto *cb = QGuiApplication::clipboard();
    if (!cb)
        return false;
    const auto *mime = cb->mimeData();
    if (!mime)
        return false;
    if (mime->hasImage())
        return true;
    if (mime->hasUrls()) {
        for (const auto &url : mime->urls()) {
            if (!url.isLocalFile())
                continue;
            const QString ext = QFileInfo(url.toLocalFile()).suffix().toLower();
            if (imageExtensions().contains(ext))
                return true;
        }
    }
    return false;
}

void EditorWindowController::pasteOverlayImage() {
    if (!m_context || !m_context->resources.session || isCropping() || outputDuration() <= 0.0)
        return;
    const auto *cb = QGuiApplication::clipboard();
    const auto *mime = cb ? cb->mimeData() : nullptr;
    if (!mime)
        return;
    try {
        if (mime->hasImage()) {
            const QImage img = cb->image();
            if (!img.isNull()) {
                QByteArray bytes;
                QBuffer buffer(&bytes);
                buffer.open(QIODevice::WriteOnly);
                if (img.save(&buffer, "PNG")) {
                    const auto session = *m_context->resources.session;
                    const auto imported =
                        ProjectStore::importOverlay(bytes, QStringLiteral("png"), session);
                    try {
                        commitSticker(imported.relativePath);
                    } catch (...) {
                        ProjectStore::discardImportedAsset(imported, session);
                        throw;
                    }
                    return;
                }
            }
        }
        if (mime->hasUrls()) {
            for (const auto &url : mime->urls()) {
                if (!url.isLocalFile())
                    continue;
                const QString path = url.toLocalFile();
                if (imageExtensions().contains(QFileInfo(path).suffix().toLower())) {
                    addStickerFromFile(path);
                    return;
                }
            }
        }
    } catch (const std::exception &e) {
        reportError(QString::fromUtf8(e.what()));
    }
}

void EditorWindowController::commitSticker(const QString &relativePath) {
    auto *store = editorStore();
    if (!store)
        return;
    const double t = overlayInsertionTime();
    if (m_playbackController)
        m_playbackController->seek(t, true);
    store->addSticker(relativePath, t, outputDuration());
}

void EditorWindowController::requestExport() {
    if (!isOpen() || isCropping())
        return;
    clearError();
    resolveExternalAction();
    emit exportSheetRequested();
}

void EditorWindowController::requestShortcutCheatsheet() {
    if (!isOpen() || isCropping())
        return;
    emit shortcutCheatsheetRequested();
}

void EditorWindowController::toggleRecorderBar() {
    emit toggleRecorderBarRequested();
}

void EditorWindowController::openShortcutsSettings() {
    emit openShortcutsSettingsRequested();
}

void EditorWindowController::attachPreviewSurface(QObject *surfaceObj) {
    auto *item = qobject_cast<PreviewSurfaceItem *>(surfaceObj);
    if (m_previewSurface == item)
        return;
    if (m_previewSurface) {
        disconnect(&m_previewSurface->surface(), nullptr, this, nullptr);
        m_previewSurface->surface().invalidate();
    }
    m_previewSurface = item;
    if (!m_previewSurface)
        return;
    m_previewSurface->setSuspendsWhenApplicationInactive(m_deps.suspendsWhenInactive);
    m_previewSurface->surface().setHandlesSleepCover(true);
    connect(&m_previewSurface->surface(), &SharedPreviewSurface::sleepCoverRequested, this,
            [this](bool covered) {
                const bool effective = covered && isOpen() && canPlay();
                if (m_sleepCovered == effective) {
                    m_previewSurface->surface().sleepCoverTransitionFinished(covered);
                    return;
                }
                m_sleepCovered = effective;
                emit sleepChanged();
                if (covered && !effective)
                    m_previewSurface->surface().sleepCoverTransitionFinished(true);
            });
    syncPreviewSurface();
}

void EditorWindowController::updatePreviewViewport(double width, double height,
                                                   double displayScale) {
    const QSizeF next(std::max(width, 2.0), std::max(height, 2.0));
    const double scale = std::max(displayScale, 1.0);
    if (std::abs(next.width() - m_canvasPointSize.width()) < 0.5 &&
        std::abs(next.height() - m_canvasPointSize.height()) < 0.5 &&
        std::abs(scale - m_displayScale) < 0.01)
        return;
    m_canvasPointSize = next;
    m_displayScale = scale;
    if (m_canvasOverlay)
        m_canvasOverlay->updateViewportSize(m_canvasPointSize);
    if (m_previewSurface)
        m_previewSurface->surface().setViewGeometry(m_canvasPointSize, m_displayScale);
    syncPreviewSurface();
}

void EditorWindowController::setWindowActive(bool active) {
    if (m_isEditorActive == active)
        return;
    m_isEditorActive = active;
    if (!active)
        m_planCache.invalidate();
    if (m_playbackController)
        m_playbackController->setPreviewActive(active);
    emit activityChanged();
    if (active) {
        if (m_previewSurface)
            m_previewSurface->refreshWindowState(true);
        syncPreviewSurface();
    }
}

void EditorWindowController::resignWindowKey() {
    resolveExternalAction();
}

void EditorWindowController::finishSleepCoverTransition(bool covered) {
    if (m_previewSurface)
        m_previewSurface->surface().sleepCoverTransitionFinished(covered);
}

void EditorWindowController::resolveExternalAction() {
    auto *store = editorStore();
    if (!store)
        return;
    const bool wasCropping = isCropping();
    try {
        store->prepareForExternalAction();
    } catch (const std::exception &e) {
        reportError(QString::fromUtf8(e.what()));
    }
    if (wasCropping && store->selection() &&
        store->selection()->kind == EditorSelection::Kind::crop) {
        store->setSelection(EditorSelection{EditorSelection::Kind::screen});
    }
}

QVariantMap EditorWindowController::computeLayout(double windowWidth, double windowHeight,
                                                  double screenWidth, double screenHeight,
                                                  double preferredTimelineHeight) const {
    EditorWorkspaceLayout layout;
    layout.size = QSizeF(windowWidth, windowHeight);
    if (screenWidth > 0 && screenHeight > 0)
        layout.screenSize = QSizeF(screenWidth, screenHeight);
    const std::optional<double> pref =
        preferredTimelineHeight > 0 ? std::optional<double>(preferredTimelineHeight) : std::nullopt;
    const double bodyHeight = std::max(windowHeight - EditorChromeMetrics::titleBarHeight - 1.0, 200.0);
    return QVariantMap{
        {QStringLiteral("compression"), layout.compression()},
        {QStringLiteral("isCompact"), layout.isCompact()},
        {QStringLiteral("stageInset"), layout.value(32.0, 16.0)},
        {QStringLiteral("hudReserve"), layout.value(84.0, 72.0)},
        {QStringLiteral("titleMaxWidth"), layout.value(420.0, 260.0)},
        {QStringLiteral("inspectorWidth"), EditorChromeMetrics::inspectorMinWidth},
        {QStringLiteral("timelineHeight"), layout.timelineHeight(pref, bodyHeight)},
    };
}

QVariantMap EditorWindowController::fittedCropSourceRect(double canvasWidth,
                                                         double canvasHeight) const {
    const QSizeF available(std::max(canvasWidth - 36.0, 2.0), std::max(canvasHeight - 36.0, 2.0));
    const QSizeF source = EditorWorkspaceGeometry::aspectFittedSize(sourceAspectRatio(), available);
    return QVariantMap{
        {QStringLiteral("x"), (canvasWidth - source.width()) / 2.0},
        {QStringLiteral("y"), (canvasHeight - source.height()) / 2.0},
        {QStringLiteral("width"), source.width()},
        {QStringLiteral("height"), source.height()},
    };
}

void EditorWindowController::onContextChanged() {
    m_planCache.invalidate();
    m_latestEvaluation.reset();
    m_latestPlanCacheHandle.reset();
    m_latestCropFrame.reset();
    m_trackCache.reset();
    m_loadedWallpaperSource.reset();
    m_resolvedWallpaperImage = {};
    m_resolvedWallpaperVideoPath.clear();
    m_resolvedStickerImages.clear();
    ++m_wallpaperLoadGen;
    ++m_stickerLoadGen;
    m_explicitInspectorTab.reset();
    m_cropDragOrigin.reset();
    m_frostedSourceKey = 0;
    m_frostedRestingImage = {};
    ++m_restingCoverRevision;
    m_lastDisplayedCentiseconds = -1;
    m_cachedCurrentTimeText = QStringLiteral("00:00.00");

    if (m_canvasOverlay)
        m_canvasOverlay->unbind();
    if (m_exporter)
        m_exporter->unbind();
    if (m_library)
        m_library->unbind();
    if (m_aiAssistant)
        m_aiAssistant->unbind();
    if (m_inspector)
        m_inspector->unbind();
    if (m_timeline)
        m_timeline->unbind();
    if (m_previewSurface)
        m_previewSurface->surface().invalidate();
    if (m_sleepCovered) {
        m_sleepCovered = false;
        emit sleepChanged();
    }
    if (m_playbackController)
        m_playbackController->invalidate();
    if (m_mediaSession)
        m_mediaSession->invalidate();
    m_playbackController.reset();
    m_mediaSession.reset();

    m_context = m_controller ? m_controller->context() : nullptr;
    if (m_context && m_context->editor) {
        attachStore(m_context->editor.data());
        m_mediaSession = std::make_unique<EditorMediaSession>(m_deps.prepareMedia,
                                                              m_deps.thumbnailFactory, this);
        m_playbackController = std::make_unique<EditorPlaybackController>(
            m_deps.transportFactory, m_deps.pausedFrameDecoder, editorPlaybackUptime, this);
        m_playbackController->setPreviewActive(m_isEditorActive);

        connect(m_mediaSession.get(), &EditorMediaSession::stateChanged, this, [this] {
            emit mediaChanged();
            emit inspectorTabsChanged();
            emit projectChanged();
            if (m_timeline)
                m_timeline->refreshFromMedia();
            syncPlaybackInstallation();
            prewarmPointerTrack();
            syncPreviewSurface();
        });
        connect(m_mediaSession.get(), &EditorMediaSession::cameraTimingChanged, this, [this] {
            if (!m_mediaSession->cameraTimingErrorMessage().isEmpty())
                reportError(m_mediaSession->cameraTimingErrorMessage());
            syncPlaybackInstallation();
            syncPreviewSurface();
        });
        connect(m_playbackController.get(), &EditorPlaybackController::stateChanged, this, [this] {
            emit playbackChanged();
            emit mediaChanged();
            syncPreviewSurface();
        });
        connect(m_playbackController.get(), &EditorPlaybackController::framesChanged, this, [this] {
            updateFrostedRestingCover();
            syncPreviewSurface();
        });
        connect(m_playbackController.get(), &EditorPlaybackController::timelineChanged, this,
                [this](const EditorPlaybackTimelineSnapshot &snap) {
                    const double clamped =
                        EditorPlaybackClockPolicy::clampedTime(snap.outputTime, snap.duration);
                    const int cs = std::max(int(std::floor(clamped * 100.0)), 0);
                    if (cs != m_lastDisplayedCentiseconds) {
                        m_lastDisplayedCentiseconds = cs;
                        m_cachedCurrentTimeText = EditorTransportFormat::timestamp(clamped);
                        emit timeChanged();
                        if (m_timeline)
                            m_timeline->notifyPlaybackTimeChanged();
                    }
                });

        if (!m_context->editor->selection())
            m_context->editor->setSelection(EditorSelection{EditorSelection::Kind::canvas});
        if (m_timeline)
            m_timeline->bind(m_context, m_context->editor.data(), m_mediaSession.get(),
                             m_playbackController.get());
        if (m_inspector)
            m_inspector->bind(m_context->editor.data(), m_mediaSession.get(),
                              m_playbackController.get(), m_timeline.get(), packagePath());
        if (m_exporter)
            m_exporter->bind(m_context->editor.data(), m_mediaSession.get(), packagePath());
        if (m_library)
            m_library->bind(m_context->editor.data(), m_mediaSession.get(),
                            m_playbackController.get(), m_timeline.get(), packagePath());
        if (m_aiAssistant)
            m_aiAssistant->bind(m_context->editor.data(), m_mediaSession.get(),
                                m_playbackController.get(), m_timeline.get(), packagePath());
        if (m_canvasOverlay) {
            m_canvasOverlay->updateViewportSize(m_canvasPointSize);
            m_canvasOverlay->bind(m_context->editor.data(), m_mediaSession.get(),
                                  m_playbackController.get());
        }
        syncMediaPreparation();
        syncWallpaperAndStickers();
        if (m_previewSurface)
            m_previewSurface->refreshWindowState(true);
    }

    emit sessionChanged();
    emit projectChanged();
    emit persistenceChanged();
    emit historyChanged();
    emit selectionChanged();
    emit mediaChanged();
    emit inspectorTabsChanged();
    emit playbackChanged();
    emit timeChanged();
    emit restingCoverChanged();
}

void EditorWindowController::attachStore(EditorStore *store) {
    ++m_evalProjectRevision;
    connect(store, &EditorStore::committed, this, [this, store] {
        ++m_evalProjectRevision;
        if (m_workspace)
            m_workspace->persistence()->scheduleAutosave(store->project());
        emit projectChanged();
        emit persistenceChanged();
        emit historyChanged();
        if (m_timeline)
            m_timeline->refreshFromProject();
        if (m_library)
            m_library->refresh();
        syncMediaPreparation();
        syncAudioToPlayback();
        syncWallpaperAndStickers();
        syncPreviewSurface();
    });
    connect(store, &EditorStore::previewChanged, this, [this] {
        ++m_evalProjectRevision;
        emit projectChanged();
        emit persistenceChanged();
        if (m_timeline)
            m_timeline->refreshFromProject();
        syncAudioToPlayback();
        syncWallpaperAndStickers();
        syncPreviewSurface();
    });
    connect(store, &EditorStore::selectionChanged, this, [this, store] {
        ++m_evalProjectRevision;
        m_explicitInspectorTab = EditorInspectorRouting::explicitTabAfterSelectionChange(
            store->selection(), m_explicitInspectorTab);
        emit selectionChanged();
        emit projectChanged();
        if (m_timeline)
            m_timeline->refreshFromProject();
        syncPreviewSurface();
    });
    connect(store, &EditorStore::historyChanged, this, [this] { emit historyChanged(); });
    connect(store, &EditorStore::interactionCommitFailed, this,
            [this](const QString &reason) { reportError(reason); });
}

EditorMediaRequest
EditorWindowController::buildMediaRequest(const EditorSessionContext &ctx,
                                          const RecorderProject &project) const {
    EditorMediaRequest req;
    req.editorSessionID = ctx.id;
    req.source = ctx.media.source;
    req.camera = ctx.media.camera;
    req.microphone = ctx.media.microphone;
    req.sourceSequence = project.timeline.sourceSequence;
    req.mediaManifest = project.media;
    req.pointerEvents = ctx.media.pointerEvents;
    req.packagePath = packagePath();
    req.additionalSources = project.additionalSources;
    return req;
}

EditorCameraTimingRequest
EditorWindowController::buildCameraTimingRequest(const EditorSessionContext &ctx,
                                                 const RecorderProject &project) const {
    EditorCameraTimingRequest req;
    req.editorSessionID = ctx.id;
    req.sourceSequence = project.timeline.sourceSequence;
    if (project.media)
        req.cameraReference = project.media->camera;
    return req;
}

void EditorWindowController::syncMediaPreparation() {
    if (!m_context || !m_mediaSession || !currentProject())
        return;
    m_mediaSession->prepare(buildMediaRequest(*m_context, *currentProject()));
    m_mediaSession->updateCameraTiming(buildCameraTimingRequest(*m_context, *currentProject()));
}

void EditorWindowController::syncPlaybackInstallation() {
    if (!m_mediaSession || !m_playbackController || !currentProject())
        return;
    const auto &project = *currentProject();
    m_playbackController->install(m_mediaSession->prepared(), project.audio,
                                  project.timeline.primarySegmentAudioOverrides,
                                  project.capture.captureFrameRate, std::nullopt,
                                  m_mediaSession->cameraTimingRevision());
    syncAudioToPlayback();
}

void EditorWindowController::syncAudioToPlayback() {
    if (!m_playbackController || !currentPreviewProject())
        return;
    const auto &project = *currentPreviewProject();
    m_playbackController->updateAudio(project.audio, project.timeline.primarySegmentAudioOverrides);
    m_playbackController->updateAudioClips(project.timeline.audioClips, packagePath());
    QVector<std::pair<double, double>> subRanges;
    subRanges.reserve(project.timeline.subtitleCues.size());
    for (const auto &cue : project.timeline.subtitleCues)
        if (cue.timing.duration > 0)
            subRanges.push_back({cue.timing.startTime, cue.timing.endTime()});
    m_playbackController->updateSpeechRanges(subRanges);
    QVector<InteractionSoundEvent> interactionEvents;
    if (project.audio.interactionSound.isActive() && m_mediaSession &&
        m_mediaSession->prepared()) {
        interactionEvents = collectInteractionSoundEvents(
            project, m_mediaSession->prepared()->plan().pointer.mappedGroups(),
            m_mediaSession->prepared()->plan().timeline.duration());
    }
    m_playbackController->updateInteractionSound(project.audio.interactionSound, interactionEvents);
}

void EditorWindowController::prewarmPointerTrack() {
    if (!m_mediaSession || m_mediaSession->lifecycle() != EditorMediaLifecycle::ready ||
        !m_mediaSession->prepared() || !currentProject())
        return;
    const auto motion = currentProject()->motion;
    if (motion.cursor != CursorMotionStyle::smooth)
        return;
    const auto payload = m_mediaSession->prepared()->payload;
    (void)QtConcurrent::run([payload, motion] {
        // Warm pointer spring cache off the GUI thread.
        payload->plan.pointer.evaluation(0.0, motion, CursorStyle{});
    });
}

RecorderProject
EditorWindowController::overlayAuthoringProject(const RecorderProject &project, double playbackTime,
                                                const StickerTransitionTrack &stickerTrack) const {
    if (isPlaying() || !editorStore() || !editorStore()->selection())
        return project;
    const double frameDuration = 1.0 / double(std::max(project.exportSettings.frameRate, 1));
    const auto sel = *editorStore()->selection();
    if (sel.kind == EditorSelection::Kind::sticker) {
        const auto it = std::find_if(project.timeline.stickerClips.cbegin(),
                                     project.timeline.stickerClips.cend(),
                                     [&](const StickerClip &c) { return c.id == sel.id; });
        if (it == project.timeline.stickerClips.cend() ||
            !it->timing.contains(playbackTime) ||
            playbackTime - it->timing.startTime > frameDuration + 0.0001)
            return project;
        RecorderProject authored = project;
        for (auto &candidate : authored.timeline.stickerClips) {
            if (!stickerTrack.hasJoinedEntry(candidate.id) &&
                candidate.timing.contains(playbackTime) &&
                playbackTime - candidate.timing.startTime <= frameDuration + 0.0001)
                candidate.enterDuration = 0.0;
        }
        return authored;
    }
    if (sel.kind == EditorSelection::Kind::mosaic) {
        for (int i = 0; i < project.timeline.mosaicClips.size(); ++i) {
            const auto &clip = project.timeline.mosaicClips[i];
            if (clip.id == sel.id && clip.timing.contains(playbackTime) &&
                playbackTime - clip.timing.startTime <= frameDuration + 0.0001) {
                RecorderProject authored = project;
                authored.timeline.mosaicClips[i].transitionInDuration = 0.0;
                return authored;
            }
        }
    }
    return project;
}

RecorderProject EditorWindowController::cropSourceProject(const RecorderProject &project) const {
    RecorderProject crop = project;
    crop.canvas = CanvasStyle{};
    crop.canvas.aspectRatio = CanvasAspectRatio::adaptive;
    crop.canvas.backgroundSource = {BackgroundSource::Kind::pattern, QStringLiteral("黑曜石网格")};
    crop.canvas.padding = 0.0;
    crop.canvas.contentScale = 1.0;
    crop.canvas.contentPosition = {0.5, 0.5};
    crop.canvas.crop = NormalizedCrop{};
    crop.canvas.cornerRadius = 0.0;
    crop.canvas.borderWidth = 0.0;
    crop.canvas.shadowStrength = 0.0;
    crop.canvas.backgroundBlur = 0.0;
    crop.canvas.insetOpacity = 0.0;
    crop.timeline.zoomClips.clear();
    crop.timeline.screenMotionClips.clear();
    crop.timeline.cameraMotionClips.clear();
    crop.timeline.mosaicClips.clear();
    crop.timeline.stickerClips.clear();
    crop.openingSequence.isEnabled = false;
    crop.camera.isHidden = true;
    crop.cursorStyle.assetId = QStringLiteral("system.hidden");
    return crop;
}

void EditorWindowController::syncWallpaperAndStickers() {
    if (!m_context || !currentPreviewProject())
        return;
    const auto &project = *currentPreviewProject();
    const auto &source = project.canvas.backgroundSource;
    if (!m_loadedWallpaperSource || *m_loadedWallpaperSource != source) {
        m_loadedWallpaperSource = source;
        const QString resolved = m_context->resources.resolve(source);
        if (resolved.isEmpty()) {
            m_resolvedWallpaperImage = {};
            m_resolvedWallpaperVideoPath.clear();
        } else if (source.isVideo()) {
            m_resolvedWallpaperVideoPath = resolved;
            m_resolvedWallpaperImage = {};
        } else {
            m_resolvedWallpaperVideoPath.clear();
            const quint64 gen = ++m_wallpaperLoadGen;
            auto *watcher = new QFutureWatcher<QImage>(this);
            connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, gen] {
                const QImage img = watcher->result();
                watcher->deleteLater();
                if (gen != m_wallpaperLoadGen)
                    return;
                m_resolvedWallpaperImage = img;
                syncPreviewSurface();
            });
            watcher->setFuture(WallpaperFullImageLoader::image(resolved));
        }
    }

    QSet<QString> needed;
    for (const auto &clip : project.timeline.stickerClips)
        needed.insert(clip.relativePath);
    bool pruned = false;
    for (auto it = m_resolvedStickerImages.begin(); it != m_resolvedStickerImages.end();) {
        if (!needed.contains(it.key())) {
            it = m_resolvedStickerImages.erase(it);
            pruned = true;
        } else {
            ++it;
        }
    }
    if (pruned && m_canvasOverlay)
        m_canvasOverlay->updateStickerSizes(m_resolvedStickerImages);
    QStringList missing;
    for (const auto &rel : needed)
        if (!m_resolvedStickerImages.contains(rel))
            missing.push_back(rel);
    if (!missing.isEmpty()) {
        const quint64 gen = ++m_stickerLoadGen;
        const auto resolver = m_context->resources;
        auto *watcher = new QFutureWatcher<QHash<QString, QImage>>(this);
        connect(watcher, &QFutureWatcher<QHash<QString, QImage>>::finished, this,
                [this, watcher, gen] {
                    const auto loaded = watcher->result();
                    watcher->deleteLater();
                    if (gen != m_stickerLoadGen)
                        return;
                    for (auto it = loaded.begin(); it != loaded.end(); ++it)
                        m_resolvedStickerImages.insert(it.key(), it.value());
                    if (m_canvasOverlay)
                        m_canvasOverlay->updateStickerSizes(m_resolvedStickerImages);
                    syncPreviewSurface();
                });
        watcher->setFuture(QtConcurrent::run([missing, resolver] {
            QHash<QString, QImage> out;
            for (const auto &rel : missing) {
                const QString path = resolver.resolve(rel);
                if (!path.isEmpty()) {
                    const QImage img = WallpaperFullImageLoader::decode(path);
                    if (!img.isNull())
                        out.insert(rel, img);
                }
            }
            return out;
        }));
    }
}

void EditorWindowController::updateFrostedRestingCover() {
    if (!m_playbackController || !m_playbackController->pausedScreenImage()) {
        if (!m_frostedRestingImage.isNull()) {
            m_frostedSourceKey = 0;
            m_frostedRestingImage = {};
            ++m_restingCoverRevision;
            emit restingCoverChanged();
        }
        return;
    }
    const QImage &paused = *m_playbackController->pausedScreenImage();
    if (paused.cacheKey() == m_frostedSourceKey)
        return;
    m_frostedSourceKey = paused.cacheKey();
    m_frostedRestingImage = makeFrostedCopy(paused);
    ++m_restingCoverRevision;
    emit restingCoverChanged();
}

void EditorWindowController::syncPreviewSurface() {
    if (!m_previewSurface || !m_playbackController || !m_mediaSession || !currentPreviewProject())
        return;
    const auto &project = *currentPreviewProject();
    const double duration = m_mediaSession->outputDuration();
    const auto activeTick = m_playbackController->hoverRenderTick()
                                ? m_playbackController->hoverRenderTick()
                                : m_playbackController->stationaryRenderTick();
    const double playbackTime = activeTick ? activeTick->outputTime : outputTime();
    const bool cropping = isCropping();

    if (!m_trackCache)
        m_trackCache = std::make_unique<EditorCanvasPlaybackTrackCache>(project);
    const auto tracks = m_trackCache->tracks(project, duration);

    SharedPreviewPlaybackFrame frame;
    QVector<FrameRenderPlan> prewarmPlans;

    if (cropping) {
        const QSizeF available(std::max(m_canvasPointSize.width() - 36.0, 2.0),
                               std::max(m_canvasPointSize.height() - 36.0, 2.0));
        const QSizeF sourceSize =
            EditorWorkspaceGeometry::aspectFittedSize(sourceAspectRatio(), available);
        const RecorderProject normalized = cropSourceProject(project);
        frame = m_cropSourceFrameCache.frame(normalized, sourceSize, sourceAspectRatio(), [&] {
            FrameSceneRequest req;
            req.time = 0.0;
            req.canvasSize = sourceSize;
            req.sourceAspectRatio = sourceAspectRatio();
            const FrameScene scene = evaluateFrameScene(normalized, req);
            return SharedPreviewPlaybackFrame{
                FrameRenderPlan{scene.time, 0.0, normalized.exportSettings.frameRate, scene},
                scene};
        });
        m_latestCropFrame = frame;
        m_latestEvaluation.reset();
        m_latestPlanCacheHandle.reset();
    } else {
        m_latestCropFrame.reset();
        const RecorderProject evaluated = overlayAuthoringProject(project, playbackTime, tracks->stickers);
        const QSizeF srcPixels = sourcePixelSize();
        const double srcAspect = sourceAspectRatio();
        const QSize sourceCanvasDim = evaluated.canvas.pixelDimensions(
            CanvasResolution::source, srcAspect,
            QSize(std::max(int(std::lround(srcPixels.width())), 2),
                  std::max(int(std::lround(srcPixels.height())), 2)));
        const auto mode = m_preferences ? m_preferences->previewResolutionMode()
                                        : EditorPreviewResolutionMode::full;
        QSizeF fullPreviewCap(sourceCanvasDim.width(), sourceCanvasDim.height());
        // Two-tier display-adaptive preview ceiling:
        // - Standard displays (< 3840px physical long edge): 1K tier (cap 1920px)
        // - 4K/5K/6K/8K displays (>= 3840px physical long edge): 4K tier (cap 3840px)
        // Within the active tier, rasterize 1:1 to the physical preview viewport size.
        double maxScreenPhysEdge = 0.0;
        for (QScreen *screen : QGuiApplication::screens()) {
            if (!screen)
                continue;
            const QSize sz = screen->size();
            const double dpr = std::max(screen->devicePixelRatio(), 1.0);
            maxScreenPhysEdge = std::max(maxScreenPhysEdge, std::max(sz.width(), sz.height()) * dpr);
        }
        const double displayTierCap = (maxScreenPhysEdge >= 3839.0) ? 3840.0 : 1920.0;
        const double viewportPhysMax =
            std::max(m_canvasPointSize.width(), m_canvasPointSize.height()) *
            std::max(m_displayScale, 1.0);
        const double previewMaxDim = std::clamp(std::ceil(viewportPhysMax), 1280.0, displayTierCap);
        const double srcMaxDim = std::max(fullPreviewCap.width(), fullPreviewCap.height());
        if (srcMaxDim > previewMaxDim && srcMaxDim > 0.0) {
            const double scale = previewMaxDim / srcMaxDim;
            fullPreviewCap = QSizeF(std::max(std::round(fullPreviewCap.width() * scale), 2.0),
                                    std::max(std::round(fullPreviewCap.height() * scale), 2.0));
        }
        const QSizeF rasterSize = previewRasterSize(
            m_canvasPointSize, m_displayScale, mode, fullPreviewCap);

        auto eval = std::make_shared<CanvasPlaybackEvaluationContext>();
        eval->project = evaluated;
        const auto curSel = editorStore() ? editorStore()->selection() : std::nullopt;
        const bool timeDependentAuthoring =
            curSel && (curSel->kind == EditorSelection::Kind::sticker ||
                       curSel->kind == EditorSelection::Kind::mosaic);
        eval->projectRevision = timeDependentAuthoring ? 0 : m_evalProjectRevision;
        eval->outputDuration = duration;
        eval->frameRate = evaluated.exportSettings.frameRate;
        eval->rasterCanvasSize = rasterSize;
        eval->sourceAspectRatio = srcAspect;
        if (cameraAvailable() && m_mediaSession->cameraDisplaySize())
            eval->cameraSourceSize = m_mediaSession->cameraDisplaySize();
        if (const auto &prepared = m_mediaSession->prepared()) {
            eval->cameraPlan = prepared->payload->plan.camera;
            eval->pointerTrack = std::shared_ptr<const ProjectPointerTrack>(
                prepared->payload, &prepared->payload->plan.pointer);
        }
        if (const auto *resolvedCursor =
                CursorAssetLibrary::resolvedAsset(evaluated.cursorStyle.assetId))
            eval->cursorMetrics = resolvedCursor->metrics;
        eval->cursorMetricsByAssetId = CursorAssetLibrary::metricsByAssetId();
        eval->tracks = m_trackCache->tracks(evaluated, duration);

        frame = eval->frame(playbackTime);
        m_latestEvaluation = eval;
        if (!isPlaying() && !(editorStore() && editorStore()->hasInteraction()) && m_isEditorActive)
            prewarmPlans = m_effectPrewarmCache.plans(playbackTime, *eval);
        m_latestPlanCacheHandle = m_planCache.prepare(
            outputTime(), *eval, isPlaying(),
            (editorStore() && editorStore()->hasInteraction()) || !m_isEditorActive);
    }

    const QPointer<EditorWindowController> weak(this);
    m_previewSurface->surface().configurePlayback(
        m_playbackController.get(),
        [weak, fallback = frame](const EditorPlaybackRenderTick &tick) -> SharedPreviewPlaybackFrame {
            if (!weak)
                return fallback;
            if (weak->m_latestCropFrame)
                return *weak->m_latestCropFrame;
            if (!weak->m_latestEvaluation)
                return fallback;
            if (weak->m_latestPlanCacheHandle) {
                if (auto cached = weak->m_planCache.frame(tick.outputTime, *weak->m_latestPlanCacheHandle))
                    return weak->m_latestEvaluation->refreshingCursor(*cached, tick.outputTime);
            }
            return weak->m_latestEvaluation->playbackFrame(tick.outputTime);
        });

    SharedPreviewInputs inputs;
    if (const auto &ep = m_playbackController->endpoints()) {
        inputs.screenOutput = ep->screenOutput;
        inputs.cameraOutput = ep->cameraOutput;
    }
    inputs.cameraContentCrop = m_mediaSession->cameraContentCrop();
    inputs.renderTick = activeTick;
    inputs.usesPausedFrame =
        !m_playbackController->isPlaying() && !m_playbackController->hoverPreviewTime().has_value();
    inputs.renderPlan = frame.renderPlan;
    inputs.semanticScene = frame.semanticScene;
    inputs.effectPrewarmPlans = prewarmPlans;
    inputs.pausedScreenImage = m_playbackController->pausedScreenImage();
    inputs.pausedCameraImage = m_playbackController->pausedCameraImage();
    if (!cropping && !m_resolvedWallpaperImage.isNull())
        inputs.wallpaperImage = m_resolvedWallpaperImage;
    if (!cropping) {
        inputs.wallpaperVideoPath = m_resolvedWallpaperVideoPath;
        inputs.stickerImages = m_resolvedStickerImages;
        inputs.packagePath = packagePath();
    }
    inputs.suppressCameraContent = cropping;
    inputs.suppressScreenContent = false;
    m_previewSurface->surface().update(inputs);
}

} // namespace dogsc
