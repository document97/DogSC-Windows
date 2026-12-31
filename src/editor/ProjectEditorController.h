// AppModel+ProjectCommands.swift project-open, move and editor save boundaries.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "AppPreferences.h"
#include "EditorSessionContext.h"
#include "storage/ProjectOpening.h"
#include <atomic>
namespace dogsc {
enum class AppPhase { setup, preparing, recording, finishing, recordingComplete, editor };
QString recorderTransitionTitle(RecorderTransitionStage);
// Owns the source's editor lifecycle slice. Recording orchestration and native
// windows use the same workspace; they are integrated separately.
class ProjectEditorController : public QObject {
    Q_OBJECT
  public:
    using Loader = std::function<ProjectOpenSnapshot(const QString &, const QString &,
                                                     const std::function<bool()> &)>;
    explicit ProjectEditorController(ProjectWorkspace *, AppPreferences *, QString workingFolder,
                                     Loader = ProjectOpenSnapshot::load, QObject *parent = nullptr);
    ~ProjectEditorController() override;
    AppPhase phase() const {
        return m_phase;
    }
    RecorderTransitionStage transitionStage() const {
        return m_stage;
    }
    const QString &errorMessage() const {
        return m_error;
    }
    quint64 errorRevision() const {
        return m_errorRevision;
    }
    std::shared_ptr<const EditorSessionContext> context() const {
        return m_context;
    }
    const CaptureConfiguration &nextCaptureConfiguration() const {
        return m_nextCapture;
    }
    void setNextCaptureConfiguration(const CaptureConfiguration &);
    void setOperationState(AppPhase, bool exporting = false, bool mediaExchange = false);
    void requestOpenProject(const QString &path);
    void cancelOpening();
    void save(ProjectSessionPersistenceController::Completion = {});
    void moveProject(const QString &destination,
                     ProjectSessionPersistenceController::Completion = {});
    void closeProject(ProjectSessionPersistenceController::Completion = {});
    void releasePackageLock();
    void reacquirePackageLock();
    void setErrorMessage(QString);
  signals:
    void stateChanged();
    void contextChanged();
    void bringCurrentWindowFront();
    void suspendLiveInputs();
    void resetCaptureSelection();
    void resumeLiveInputsForSetup();
    void resetExportResult();

  private:
    QPointer<ProjectWorkspace> m_workspace;
    QPointer<AppPreferences> m_preferences;
    QString m_workingFolder;
    Loader m_loader;
    AppPhase m_phase = AppPhase::setup;
    RecorderTransitionStage m_stage = RecorderTransitionStage::idle;
    bool m_exporting = false, m_mediaExchange = false, m_opening = false, m_openSaveBarrier = false;
    QString m_error;
    quint64 m_errorRevision = 0, m_openGeneration = 0;
    std::shared_ptr<std::atomic<bool>> m_openCancelled;
    std::unique_ptr<QLockFile> m_packageLock;
    std::shared_ptr<const EditorSessionContext> m_context;
    CaptureConfiguration m_nextCapture;
    void beginLoad(const QString &, quint64 generation);
    void publish(ProjectOpenSnapshot);
    void relocateContext(const RecordingSession &);
    bool prepareEditorAction();
    void setPhase(AppPhase, RecorderTransitionStage);
};
} // namespace dogsc
