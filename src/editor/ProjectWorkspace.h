// DogSCApp/ProjectWorkspace.swift and ProjectSessionPersistenceController.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "EditorStore.h"
#include "storage/ProjectStore.h"
#include <QTimer>
namespace dogsc {
enum class ProjectPersistenceStatus { clean, saving, failed };
// Repository calls execute on a worker. A fake backend can control publication
// barriers in tests without sleeping or replacing the controller's state logic.
class ProjectSessionPersisting {
  public:
    virtual ~ProjectSessionPersisting() = default;
    virtual std::optional<ProjectSaveReceipt>
    save(const RecorderProject &, const RecordingSession &, const QUuid &, qint64) = 0;
    virtual std::optional<ProjectSaveReceipt>
    flush(const RecorderProject &, const RecordingSession &, const QUuid &, qint64) = 0;
    virtual ProjectMoveReceipt flushAndMove(const RecorderProject &, const RecordingSession &,
                                            const QUuid &, qint64, const QString &) = 0;
    virtual void invalidate(const QUuid &) = 0;
};
struct ProjectPersistenceResult {
    std::optional<ProjectSaveReceipt> save;
    std::optional<ProjectMoveReceipt> move;
    std::optional<RecordingSession> detachedSession;
    QString error;
};
class ProjectSessionPersistenceController : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool isSaved READ isSaved NOTIFY stateChanged)
    Q_PROPERTY(int status READ statusValue NOTIFY stateChanged)
    Q_PROPERTY(QString failureMessage READ failureMessage NOTIFY stateChanged)
  public:
    using Completion = std::function<void(ProjectPersistenceResult)>;
    explicit ProjectSessionPersistenceController(
        std::shared_ptr<ProjectSessionPersisting> backend = {},
        std::chrono::milliseconds autosaveDelay = std::chrono::milliseconds(350),
        QObject *parent = nullptr);
    ~ProjectSessionPersistenceController() override;
    const std::optional<RecordingSession> &session() const {
        return m_session;
    }
    bool isSaved() const {
        return m_isSaved;
    }
    ProjectPersistenceStatus status() const {
        return m_status;
    }
    int statusValue() const {
        return static_cast<int>(m_status);
    }
    QString failureMessage() const {
        return m_failure;
    }
    void activate(const RecordingSession &, bool isSaved);
    void scheduleAutosave(const RecorderProject &);
    void flush(const RecorderProject &, Completion = {});
    void move(const RecorderProject &, const QString &destination, Completion = {});
    void moveAndInvalidate(const RecorderProject &, const QString &destination, Completion = {});
    void flushAndInvalidate(const RecorderProject &, Completion = {});
    void invalidateCurrentSession(Completion = {});
  signals:
    void stateChanged();
    void failure(const QString &message);

  private:
    struct Request {
        RecorderProject project;
        RecordingSession session;
        QUuid epoch;
        qint64 revision;
    };
    enum class Operation { flush, move, moveAndInvalidate, flushAndInvalidate, invalidate };
    std::shared_ptr<ProjectSessionPersisting> m_backend;
    QTimer m_debounce;
    std::optional<RecordingSession> m_session;
    QUuid m_epoch, m_terminatingEpoch;
    qint64 m_revision = 0;
    quint64 m_generation = 0;
    bool m_writerActive = false, m_isSaved = true;
    ProjectPersistenceStatus m_status = ProjectPersistenceStatus::clean;
    QString m_failure;
    std::optional<Request> m_pending;
    std::optional<Request> makeRequest(const RecorderProject &);
    bool isCurrent(const Request &) const;
    bool isTerminating(const QUuid &) const;
    void cancelPipeline();
    void scheduleDebounce();
    void beginAutosaveWrite();
    void perform(Operation, std::optional<Request>, QString destination, Completion);
    void setStatus(ProjectPersistenceStatus, QString failure = {});
    void report(const QString &);
    void detach();
};
class ProjectWorkspace : public QObject {
    Q_OBJECT
  public:
    explicit ProjectWorkspace(ProjectDocument *, ProjectSessionPersistenceController *,
                              QObject *parent = nullptr);
    explicit ProjectWorkspace(QObject *parent = nullptr);
    ProjectDocument *document() const {
        return m_document;
    }
    ProjectSessionPersistenceController *persistence() const {
        return m_persistence;
    }
  signals:
    void changed();
    void failure(const QString &);

  private:
    QPointer<ProjectDocument> m_document;
    QPointer<ProjectSessionPersistenceController> m_persistence;
};
} // namespace dogsc
