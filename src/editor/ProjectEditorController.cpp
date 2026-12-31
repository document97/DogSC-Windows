#include "ProjectEditorController.h"
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QSignalBlocker>
#include <QThread>
#include <QtConcurrentRun>
namespace dogsc {
namespace {
struct OpenResult {
    std::optional<ProjectOpenSnapshot> snapshot;
    QString error;
    bool cancelled = false;
};
void complete(const ProjectSessionPersistenceController::Completion &callback,
              ProjectPersistenceResult result = {}) {
    if (callback)
        callback(std::move(result));
}
} // namespace
QString recorderTransitionTitle(RecorderTransitionStage stage) {
    const QStringList titles{"正在处理…",           "正在检查设备与权限…",   "正在创建录制项目…",
                             "正在启动摄像头…",     "正在启动麦克风…",       "正在等待首个屏幕帧…",
                             "正在对齐各轨时间轴…", "正在结束所有录制轨道…", "正在校验录制素材…",
                             "正在保存项目…",       "正在安全丢弃录制…",     "正在打开编辑器…"};
    return titles.at(static_cast<int>(stage));
}
ProjectEditorController::ProjectEditorController(ProjectWorkspace *workspace,
                                                 AppPreferences *preferences, QString workingFolder,
                                                 Loader loader, QObject *parent)
    : QObject(parent), m_workspace(workspace), m_preferences(preferences),
      m_workingFolder(std::move(workingFolder)), m_loader(std::move(loader)) {
    if (!workspace || !preferences || workspace->thread() != thread() ||
        preferences->thread() != thread() || !m_loader)
        throw std::invalid_argument("项目控制器需要同线程工作区、偏好设置及加载器。");
    connect(workspace, &ProjectWorkspace::failure, this, &ProjectEditorController::setErrorMessage);
}
ProjectEditorController::~ProjectEditorController() {
    if (m_openCancelled)
        *m_openCancelled = true;
}
void ProjectEditorController::setPhase(AppPhase phase, RecorderTransitionStage stage) {
    if (m_phase == phase && m_stage == stage)
        return;
    m_phase = phase;
    m_stage = stage;
    emit stateChanged();
}
void ProjectEditorController::setErrorMessage(QString message) {
    m_error = std::move(message);
    ++m_errorRevision;
    emit stateChanged();
}
void ProjectEditorController::setNextCaptureConfiguration(
    const CaptureConfiguration &configuration) {
    m_nextCapture = configuration;
    emit stateChanged();
}
void ProjectEditorController::setOperationState(AppPhase phase, bool exporting,
                                                bool mediaExchange) {
    m_exporting = exporting;
    m_mediaExchange = mediaExchange;
    setPhase(phase, m_stage);
}
bool ProjectEditorController::prepareEditorAction() {
    if (!m_workspace || !m_preferences)
        return false;
    try {
        if (m_context && m_context->editor)
            m_context->editor->prepareForExternalAction();
        return true;
    } catch (const std::exception &error) {
        setErrorMessage(QString::fromUtf8(error.what()));
        return false;
    }
}
void ProjectEditorController::requestOpenProject(const QString &path) {
    if (m_exporting || m_mediaExchange) {
        setErrorMessage("请先完成当前项目的打开、保存或导出操作。");
        return;
    }
    if (m_phase == AppPhase::recordingComplete) {
        emit bringCurrentWindowFront();
        return;
    }
    if (m_phase != AppPhase::setup && m_phase != AppPhase::editor) {
        setErrorMessage("录制准备、录制或写入期间不能打开其他项目。请先结束当前操作。");
        return;
    }
    if (m_opening || !prepareEditorAction())
        return;
    const bool flushOld =
        m_phase == AppPhase::editor && m_workspace->persistence()->session().has_value();
    m_opening = true;
    const auto generation = ++m_openGeneration;
    m_openCancelled = std::make_shared<std::atomic<bool>>(false);
    setPhase(AppPhase::finishing, RecorderTransitionStage::openingEditor);
    if (flushOld) {
        m_openSaveBarrier = true;
        const QPointer<ProjectEditorController> weak(this);
        m_workspace->persistence()->flushAndInvalidate(
            m_workspace->document()->project(),
            [weak, path, generation](ProjectPersistenceResult result) {
                if (!weak || weak->m_openGeneration != generation || !weak->m_opening)
                    return;
                weak->m_openSaveBarrier = false;
                if (!result.error.isEmpty() || !result.detachedSession) {
                    weak->m_opening = false;
                    weak->setErrorMessage(
                        "打开新项目前无法安全保存当前项目：" +
                        (result.error.isEmpty() ? "无法完成保存。" : result.error));
                    weak->setPhase(AppPhase::editor, RecorderTransitionStage::idle);
                    return;
                }
                if (*weak->m_openCancelled) {
                    weak->m_opening = false;
                    weak->setPhase(AppPhase::setup, RecorderTransitionStage::idle);
                    emit weak->resumeLiveInputsForSetup();
                    return;
                }
                weak->beginLoad(path, generation);
            });
    } else {
        beginLoad(path, generation);
    }
}
void ProjectEditorController::beginLoad(const QString &path, quint64 generation) {
    if (!m_opening || generation != m_openGeneration || *m_openCancelled)
        return;
    emit suspendLiveInputs();
    emit resetCaptureSelection();
    auto *watcher = new QFutureWatcher<OpenResult>(this);
    connect(watcher, &QFutureWatcher<OpenResult>::finished, this, [this, watcher, generation] {
        const auto result = watcher->result();
        watcher->deleteLater();
        if (!m_opening || generation != m_openGeneration || *m_openCancelled)
            return;
        m_opening = false;
        if (result.cancelled)
            return;
        if (!result.error.isEmpty() || !result.snapshot) {
            setErrorMessage(result.error.isEmpty() ? "项目打开失败。" : result.error);
            emit resumeLiveInputsForSetup();
            setPhase(AppPhase::setup, RecorderTransitionStage::idle);
            return;
        }
        publish(*result.snapshot);
    });
    const auto cancelled = m_openCancelled;
    const auto loader = m_loader;
    const auto workingFolder = m_workingFolder;
    watcher->setFuture(QtConcurrent::run([loader, path, workingFolder, cancelled] {
        OpenResult result;
        try {
            result.snapshot =
                loader(path, workingFolder, [cancelled] { return cancelled->load(); });
            result.cancelled = *cancelled;
        } catch (const ProjectOpenCancelled &) {
            result.cancelled = true;
        } catch (const std::exception &error) {
            result.error = QString::fromUtf8(error.what());
        } catch (...) {
            result.error = "项目打开被意外中断。";
        }
        return result;
    }));
}
void ProjectEditorController::publish(ProjectOpenSnapshot snapshot) {
    if (!m_workspace || !m_preferences)
        return;
    // Every immutable dependency is assembled before contextChanged. Views bind
    // to this generation, not to piecemeal workspace/session publication signals.
    const auto oldEditor = m_context ? m_context->editor : QPointer<EditorStore>{};
    const auto canonicalKey = [](const QString &p) {
        const QString canon = QFileInfo(p).canonicalFilePath();
        return QDir::cleanPath(canon.isEmpty() ? QFileInfo(p).absoluteFilePath() : canon);
    };
    const QString currentPath = (m_context && m_context->resources.session)
                                    ? m_context->resources.session->packagePath
                                    : QString{};
    const bool samePackage =
        !currentPath.isEmpty() &&
        canonicalKey(currentPath).compare(canonicalKey(snapshot.session.packagePath),
                                          Qt::CaseInsensitive) == 0;
    if (!samePackage || !m_packageLock) {
        m_packageLock.reset();
        QString lockError;
        m_packageLock =
            ProjectStore::acquirePackageLock(snapshot.session.packagePath, 100, &lockError);
        if (!m_packageLock && !lockError.isEmpty()) {
            m_workspace->persistence()->invalidateCurrentSession();
            m_context.reset();
            emit contextChanged();
            setErrorMessage(lockError);
            setPhase(AppPhase::setup, RecorderTransitionStage::idle);
            emit resumeLiveInputsForSetup();
            if (oldEditor)
                oldEditor->deleteLater();
            return;
        }
    }
    bool documentChanged = false;
    {
        const QSignalBlocker documentSignals(m_workspace->document());
        const QSignalBlocker persistenceSignals(m_workspace->persistence());
        m_workspace->persistence()->activate(snapshot.session, snapshot.isSaved);
        documentChanged = m_workspace->document()->replace(snapshot.project);
    }
    auto *editor = new EditorStore(m_workspace->document(), true, this);
    m_preferences->bind(editor);
    auto context = std::make_shared<EditorSessionContext>();
    context->id = editor->sessionId();
    context->document = m_workspace->document();
    context->editor = editor;
    context->identity = EditorProjectIdentity(snapshot.normalizedPath);
    context->media = {EditorMediaInput::fromPath(snapshot.recordingPath),
                      EditorMediaInput::fromPath(snapshot.cameraRecordingPath),
                      EditorMediaInput::fromPath(snapshot.microphoneRecordingPath),
                      std::move(snapshot.pointerEvents)};
    context->resources.session = snapshot.session;
    m_context = std::move(context);
    const auto currentCodec = m_nextCapture.captureCodec;
    m_nextCapture = snapshot.project.capture;
    m_nextCapture.captureCodec = currentCodec;
    m_error =
        snapshot.warnings.isEmpty() ? QString{} : "项目已打开，但" + snapshot.warnings.join(' ');
    ++m_errorRevision;
    emit resetExportResult();
    emit contextChanged();
    setPhase(AppPhase::editor, RecorderTransitionStage::idle);
    emit m_workspace->persistence()->stateChanged();
    if (documentChanged)
        emit m_workspace->document()->projectChanged();
    if (oldEditor)
        oldEditor->deleteLater();
}
void ProjectEditorController::cancelOpening() {
    if (!m_opening)
        return;
    *m_openCancelled = true;
    // A filesystem save barrier is already in progress. Keep the finishing
    // phase until its callback confirms detachment; cancellation is not approval
    // to let edits race a closing epoch.
    if (m_openSaveBarrier)
        return;
    ++m_openGeneration;
    m_opening = false;
    setPhase(m_workspace && m_workspace->persistence()->session() && m_context ? AppPhase::editor
                                                                               : AppPhase::setup,
             RecorderTransitionStage::idle);
}
void ProjectEditorController::save(ProjectSessionPersistenceController::Completion callback) {
    if (m_phase != AppPhase::editor || m_mediaExchange || m_exporting || !prepareEditorAction()) {
        complete(callback);
        return;
    }
    const QPointer<ProjectEditorController> weak(this);
    m_mediaExchange = true;
    m_workspace->persistence()->flush(
        m_workspace->document()->project(),
        [weak, callback = std::move(callback)](ProjectPersistenceResult result) {
            if (!weak)
                return;
            weak->m_mediaExchange = false;
            complete(callback, std::move(result));
        });
}
void ProjectEditorController::relocateContext(const RecordingSession &session) {
    if (!m_context || !m_workspace)
        return;
    auto context = std::make_shared<EditorSessionContext>(*m_context);
    const auto &project = m_workspace->document()->project();
    const auto resolve = [&](const std::optional<MediaReference> &reference) {
        return reference ? ProjectStore::resolve(reference->relativePath, session) : QString{};
    };
    context->media.source = EditorMediaInput::fromPath(
        project.media ? ProjectStore::resolve(project.media->screen.relativePath, session)
                      : QString{});
    context->media.camera =
        EditorMediaInput::fromPath(project.media ? resolve(project.media->camera) : QString{});
    context->media.microphone =
        EditorMediaInput::fromPath(project.media ? resolve(project.media->microphone) : QString{});
    context->identity = EditorProjectIdentity(session.packagePath);
    context->resources.session = session;
    ++context->mediaRevision;
    m_context = std::move(context);
    m_packageLock = ProjectStore::acquirePackageLock(session.packagePath, 100);
    emit contextChanged();
}
void ProjectEditorController::releasePackageLock() {
    m_packageLock.reset();
}
void ProjectEditorController::reacquirePackageLock() {
    if (!m_packageLock && m_context && m_context->resources.session)
        m_packageLock = ProjectStore::acquirePackageLock(m_context->resources.session->packagePath, 100);
}
void ProjectEditorController::moveProject(
    const QString &destination, ProjectSessionPersistenceController::Completion callback) {
    if (m_phase != AppPhase::editor || m_mediaExchange || m_exporting || !prepareEditorAction()) {
        complete(callback);
        return;
    }
    m_mediaExchange = true;
    const QString originalPath =
        (m_context && m_context->resources.session) ? m_context->resources.session->packagePath : QString{};
    // Release .dogsc.lock before moving the directory so Windows does not reject rename.
    m_packageLock.reset();
    const QPointer<ProjectEditorController> weak(this);
    m_workspace->persistence()->move(
        m_workspace->document()->project(), destination,
        [weak, originalPath, callback = std::move(callback)](ProjectPersistenceResult result) {
            if (!weak)
                return;
            weak->m_mediaExchange = false;
            if (result.move) {
                weak->relocateContext(result.move->session);
            } else {
                if (!originalPath.isEmpty())
                    weak->m_packageLock = ProjectStore::acquirePackageLock(originalPath, 100);
                if (!result.error.isEmpty())
                    weak->setErrorMessage("移动项目失败：" + result.error);
            }
            complete(callback, std::move(result));
        });
}
void ProjectEditorController::closeProject(
    ProjectSessionPersistenceController::Completion callback) {
    if (m_phase != AppPhase::editor || m_mediaExchange || m_exporting || !prepareEditorAction()) {
        complete(callback);
        return;
    }
    const QPointer<ProjectEditorController> weak(this);
    setPhase(AppPhase::finishing, RecorderTransitionStage::savingProject);
    m_workspace->persistence()->flushAndInvalidate(
        m_workspace->document()->project(),
        [weak, callback = std::move(callback)](ProjectPersistenceResult result) {
            if (!weak)
                return;
            if (result.detachedSession && result.error.isEmpty()) {
                ProjectStore::waitForPendingStaging(std::chrono::milliseconds(1500));
                weak->m_packageLock.reset();
                const auto editor =
                    weak->m_context ? weak->m_context->editor : QPointer<EditorStore>{};
                weak->m_context.reset();
                emit weak->contextChanged();
                weak->setPhase(AppPhase::setup, RecorderTransitionStage::idle);
                emit weak->resumeLiveInputsForSetup();
                if (editor)
                    editor->deleteLater();
            } else {
                if (!result.error.isEmpty())
                    weak->setErrorMessage("保存项目失败：" + result.error);
                weak->setPhase(AppPhase::editor, RecorderTransitionStage::idle);
            }
            complete(callback, std::move(result));
        });
}
} // namespace dogsc
