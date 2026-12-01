// DogSCApp/EditorStore.swift and ProjectDocument.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "ProjectCommand.h"
#include <QObject>
#include <QPointer>
#include <functional>
namespace dogsc {
enum class EditorAudioTrack { system, microphone };
struct EditorSelection {
    enum class Kind {
        canvas,
        screen,
        primarySegment,
        crop,
        zoomTrack,
        zoom,
        screenMotionTrack,
        screenMotion,
        cursor,
        camera,
        cameraMotion,
        audio,
        mosaic,
        sticker,
        audioClip,
        videoClip,
        subtitle,
        animation
    };
    Kind kind = Kind::canvas;
    QString id;
    EditorAudioTrack audioTrack = EditorAudioTrack::system;
    bool operator==(const EditorSelection &) const = default;
};
enum class EditorTool {
    select,
    crop,
    moveScreen,
    scaleScreen,
    editZoom,
    editScreenMotion,
    moveCamera,
    resizeCamera,
    editCameraMotion
};
enum class EditorInteractionCommandScope {
    selection,
    project,
    canvas,
    camera,
    audio,
    cursor,
    motion
};
struct EditorInteractionDraft {
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    EditorTool tool = EditorTool::select;
    EditorSelection selection;
    EditorInteractionCommandScope commandScope = EditorInteractionCommandScope::selection;
    // nullopt is the author's cancel policy; a name is commit(actionName:).
    std::optional<QString> commitWhenReplacedAs;
    RecorderProject baselineProject, previewProject;
};
enum class EditorCanvasInteractionOperation { move, resize };
struct EditorCanvasEditScope {
    enum class Kind { screenBase, screenMotion, cameraBase, cameraMotion, unavailable };
    Kind kind = Kind::unavailable;
    QString id;
    static EditorCanvasEditScope fromSelection(std::optional<EditorSelection>);
    std::optional<EditorSelection> selection() const;
    std::optional<EditorTool> tool(EditorCanvasInteractionOperation) const;
    std::optional<CompositionPoint> position(const RecorderProject &) const;
    std::optional<double> scale(const RecorderProject &) const;
    bool setPosition(RecorderProject &, CompositionPoint) const;
    bool setScale(RecorderProject &, double) const;
};
enum class EditorExternalActionPreparation { ready, committedDraft, cancelledDraft };
std::optional<ProjectCommand> committingInteraction(const EditorInteractionDraft &);
class ProjectDocument : public QObject {
    Q_OBJECT
  public:
    explicit ProjectDocument(RecorderProject, QObject *parent = nullptr);
    const RecorderProject &project() const {
        return m_project;
    }
    bool replace(const RecorderProject &);
  signals:
    void projectChanged();

  private:
    RecorderProject m_project;
};
class EditorStore : public QObject {
    Q_OBJECT
    Q_PROPERTY(quint64 revision READ revision NOTIFY committed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(bool hasInteraction READ hasInteraction NOTIFY previewChanged)
  public:
    explicit EditorStore(ProjectDocument *, bool enablesUndo = true, QObject *parent = nullptr);
    const QString &sessionId() const {
        return m_sessionId;
    }
    const RecorderProject &project() const;
    const RecorderProject &previewProject() const;
    quint64 revision() const {
        return m_revision;
    }
    std::optional<EditorSelection> selection() const {
        return m_selection;
    }
    const std::optional<EditorInteractionDraft> &interaction() const {
        return m_interaction;
    }
    bool hasInteraction() const {
        return m_interaction.has_value();
    }
    bool canUndo() const {
        return !m_undo.isEmpty();
    }
    bool canRedo() const {
        return !m_redo.isEmpty();
    }
    QString undoActionName() const;
    QString redoActionName() const;
    void setSelection(std::optional<EditorSelection>);
    void beginInteraction(EditorTool, EditorSelection,
                          EditorInteractionCommandScope = EditorInteractionCommandScope::selection,
                          std::optional<QString> commitWhenReplacedAs = std::nullopt);
    bool beginContinuousInteraction(EditorInteractionCommandScope,
                                    std::optional<EditorSelection> = std::nullopt,
                                    std::optional<QString> commitWhenReplacedAs = std::nullopt);
    void setContinuousInteractionReplacementPolicy(EditorInteractionCommandScope,
                                                   std::optional<EditorSelection>,
                                                   std::optional<QString> commitWhenReplacedAs);
    bool beginCanvasInteraction(EditorCanvasEditScope, EditorCanvasInteractionOperation);
    void updateCanvasPosition(CompositionPoint, EditorCanvasEditScope);
    void updateCanvasScale(double, EditorCanvasEditScope);
    void updateInteraction(const std::function<void(RecorderProject &)> &);
    void cancelInteraction();
    EditorExternalActionPreparation prepareForExternalAction();
    bool commitInteraction(std::optional<QString> actionName = std::nullopt);
    void perform(const ProjectCommand &, std::optional<QString> actionName = std::nullopt);
    void performBatch(const QVector<std::optional<ProjectCommand>> &, const QString &actionName);
    void replaceExportSettings(const ExportSettings &,
                               std::optional<QString> actionName = std::nullopt);
    bool undo();
    void replaceTimeline(const ProjectTimeline &, std::optional<QString> actionName = std::nullopt);
    QString addMosaic(double time, double outputDuration, const QString &actionName = "添加柔化");
    QString addSticker(const QString &relativePath, double time, double outputDuration,
                       std::optional<double> preferredDuration = std::nullopt,
                       const QString &actionName = "添加贴图");
    void removeSelectedOverlay(const QString &actionName = "删除叠加内容");
    // AppPreferences is applied before publication, so defaults enter the undo snapshot.
    void setStickerCreationDefaultsProvider(std::function<void(StickerClip &)> provider);
    bool redo();
    void setUndoEnabled(bool);
  signals:
    void previewChanged();
    void selectionChanged();
    void committed();
    void historyChanged();
    void interactionCommitFailed(const QString &reason);
    void zoomCreationScaleRemembered(double scale);
    void screenMotionCreationStyleRemembered(const QJsonObject &style);
    void stickerCreationDefaultsChanged(const QString &id);

  private:
    struct HistoryStep {
        ProjectCommand command;
        QString name;
        std::optional<EditorSelection> selection;
    };
    QPointer<ProjectDocument> m_document;
    QString m_sessionId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    std::optional<EditorSelection> m_selection;
    std::optional<EditorInteractionDraft> m_interaction;
    quint64 m_revision = 0;
    bool m_undoEnabled;
    QVector<HistoryStep> m_undo, m_redo;
    std::function<void(StickerClip &)> m_stickerDefaults;
    void checkThread() const;
    void endInteraction();
    void resolveInteractionBeforeReplacement();
    HistoryStep apply(const ProjectCommand &, const QString &, bool restoringSelection = false,
                      std::optional<EditorSelection> restoredSelection = std::nullopt);
};
} // namespace dogsc
