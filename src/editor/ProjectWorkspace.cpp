#include "ProjectWorkspace.h"
#include <QFutureWatcher>
#include <QThread>
#include <QtConcurrentRun>
#include <algorithm>
namespace dogsc {
namespace {
class RepositoryClient final : public ProjectSessionPersisting {
    ProjectRepository m_repository;

  public:
    std::optional<ProjectSaveReceipt> save(const RecorderProject &p, const RecordingSession &s,
                                           const QUuid &epoch, qint64 revision) override {
        return m_repository.save(p, s, epoch, revision);
    }
    std::optional<ProjectSaveReceipt> flush(const RecorderProject &p, const RecordingSession &s,
                                            const QUuid &epoch, qint64 revision) override {
        return m_repository.flush(p, s, epoch, revision);
    }
    ProjectMoveReceipt flushAndMove(const RecorderProject &p, const RecordingSession &s,
                                    const QUuid &epoch, qint64 revision,
                                    const QString &destination) override {
        return m_repository.flushAndMove(p, s, epoch, revision, destination);
    }
    void invalidate(const QUuid &epoch) override {
        m_repository.invalidate(epoch);
    }
};
void ownerThread(const QObject *object) {
    if (QThread::currentThread() != object->thread())
        throw std::logic_error("工作区状态只能在所属线程修改。");
}
template <class Work, class Finish> void run(QObject *owner, Work work, Finish finish) {
    auto *watcher = new QFutureWatcher<ProjectPersistenceResult>(owner);
    QObject::connect(watcher, &QFutureWatcher<ProjectPersistenceResult>::finished, owner,
                     [watcher, finish = std::move(finish)]() mutable {
                         const auto result = watcher->result();
                         watcher->deleteLater();
                         finish(result);
                     });
    watcher->setFuture(QtConcurrent::run([work = std::move(work)] {
        try {
            return work();
        } catch (const std::exception &error) {
            ProjectPersistenceResult result;
            result.error = QString::fromUtf8(error.what());
            return result;
        } catch (...) {
            ProjectPersistenceResult result;
            result.error = "自动保存被意外中断；本次编辑仍保留在内存中，请继续编辑或手动保存。";
            return result;
        }
    }));
}
void complete(const ProjectSessionPersistenceController::Completion &callback,
              ProjectPersistenceResult result = {}) {
    if (callback)
        callback(std::move(result));
}
} // namespace
ProjectSessionPersistenceController::ProjectSessionPersistenceController(
    std::shared_ptr<ProjectSessionPersisting> backend, std::chrono::milliseconds delay,
    QObject *parent)
    : QObject(parent),
      m_backend(backend ? std::move(backend) : std::make_shared<RepositoryClient>()) {
    m_debounce.setSingleShot(true);
    m_debounce.setTimerType(Qt::PreciseTimer);
    m_debounce.setInterval(static_cast<int>(std::clamp<qint64>(delay.count(), 0, 2147483647)));
    connect(&m_debounce, &QTimer::timeout, this,
            &ProjectSessionPersistenceController::beginAutosaveWrite);
}
ProjectSessionPersistenceController::~ProjectSessionPersistenceController() {
    cancelPipeline();
    if (!m_epoch.isNull()) {
        const auto backend = m_backend;
        const auto epoch = m_epoch;
        // The task retains no QObject. Repository invalidation is a worker barrier.
        (void)QtConcurrent::run([backend, epoch] { backend->invalidate(epoch); });
    }
}
void ProjectSessionPersistenceController::activate(const RecordingSession &session, bool saved) {
    ownerThread(this);
    const auto previous = m_epoch;
    cancelPipeline();
    m_session = session;
    m_epoch = QUuid::createUuid();
    m_revision = 0;
    m_terminatingEpoch = {};
    m_isSaved = saved;
    m_status = ProjectPersistenceStatus::clean;
    m_failure.clear();
    emit stateChanged();
    if (!previous.isNull()) {
        const auto backend = m_backend;
        (void)QtConcurrent::run([backend, previous] { backend->invalidate(previous); });
    }
}
void ProjectSessionPersistenceController::setStatus(ProjectPersistenceStatus status,
                                                    QString error) {
    if (m_status == status && m_failure == error)
        return;
    m_status = status;
    m_failure = std::move(error);
    emit stateChanged();
}
void ProjectSessionPersistenceController::report(const QString &message) {
    setStatus(ProjectPersistenceStatus::failed, message);
    emit failure(message);
}
std::optional<ProjectSessionPersistenceController::Request>
ProjectSessionPersistenceController::makeRequest(const RecorderProject &p) {
    if (!m_session || m_epoch.isNull())
        return {};
    return Request{p, *m_session, m_epoch, ++m_revision};
}
bool ProjectSessionPersistenceController::isCurrent(const Request &r) const {
    return m_epoch == r.epoch && m_terminatingEpoch.isNull();
}
bool ProjectSessionPersistenceController::isTerminating(const QUuid &epoch) const {
    return m_epoch == epoch && m_terminatingEpoch == epoch;
}
void ProjectSessionPersistenceController::cancelPipeline() {
    ++m_generation;
    m_debounce.stop();
    m_writerActive = false;
    m_pending.reset();
}
void ProjectSessionPersistenceController::scheduleAutosave(const RecorderProject &p) {
    ownerThread(this);
    if (!m_terminatingEpoch.isNull())
        return;
    const auto request = makeRequest(p);
    if (!request)
        return;
    m_pending = request;
    setStatus(ProjectPersistenceStatus::saving);
    scheduleDebounce();
}
void ProjectSessionPersistenceController::scheduleDebounce() {
    if (!m_writerActive && m_pending)
        m_debounce.start();
}
void ProjectSessionPersistenceController::beginAutosaveWrite() {
    if (m_writerActive || !m_pending || !isCurrent(*m_pending))
        return;
    const auto request = *m_pending;
    m_pending.reset();
    m_writerActive = true;
    const auto generation = m_generation;
    const auto backend = m_backend;
    run(
        this,
        [backend, request] {
            ProjectPersistenceResult result;
            result.save =
                backend->save(request.project, request.session, request.epoch, request.revision);
            return result;
        },
        [this, request, generation](const ProjectPersistenceResult &result) {
            if (generation != m_generation || !isCurrent(request))
                return;
            m_writerActive = false;
            if (!result.error.isEmpty()) {
                report(result.error);
                return;
            }
            if (!m_pending && result.save && result.save->committedRevision >= m_revision)
                setStatus(ProjectPersistenceStatus::clean);
            scheduleDebounce();
        });
}
void ProjectSessionPersistenceController::flush(const RecorderProject &p, Completion callback) {
    ownerThread(this);
    cancelPipeline();
    if (!m_terminatingEpoch.isNull()) {
        complete(callback);
        return;
    }
    perform(Operation::flush, makeRequest(p), {}, std::move(callback));
}
void ProjectSessionPersistenceController::move(const RecorderProject &p, const QString &destination,
                                               Completion callback) {
    ownerThread(this);
    cancelPipeline();
    if (!m_terminatingEpoch.isNull()) {
        complete(callback);
        return;
    }
    perform(Operation::move, makeRequest(p), destination, std::move(callback));
}
void ProjectSessionPersistenceController::moveAndInvalidate(const RecorderProject &p,
                                                            const QString &destination,
                                                            Completion callback) {
    ownerThread(this);
    cancelPipeline();
    if (!m_terminatingEpoch.isNull()) {
        complete(callback);
        return;
    }
    perform(Operation::moveAndInvalidate, makeRequest(p), destination, std::move(callback));
}
void ProjectSessionPersistenceController::flushAndInvalidate(const RecorderProject &p,
                                                             Completion callback) {
    ownerThread(this);
    cancelPipeline();
    if (!m_terminatingEpoch.isNull()) {
        complete(callback);
        return;
    }
    perform(Operation::flushAndInvalidate, makeRequest(p), {}, std::move(callback));
}
void ProjectSessionPersistenceController::invalidateCurrentSession(Completion callback) {
    ownerThread(this);
    cancelPipeline();
    if (!m_session || m_epoch.isNull()) {
        detach();
        complete(callback);
        return;
    }
    if (!m_terminatingEpoch.isNull()) {
        complete(callback);
        return;
    }
    perform(Operation::invalidate, Request{RecorderProject{}, *m_session, m_epoch, m_revision}, {},
            std::move(callback));
}
void ProjectSessionPersistenceController::detach() {
    cancelPipeline();
    m_session.reset();
    m_epoch = {};
    m_terminatingEpoch = {};
    m_revision = 0;
    m_isSaved = true;
    m_status = ProjectPersistenceStatus::clean;
    m_failure.clear();
    emit stateChanged();
}
void ProjectSessionPersistenceController::perform(Operation op, std::optional<Request> requested,
                                                  QString destination, Completion callback) {
    if (!requested) {
        complete(callback);
        return;
    }
    const auto r = *requested;
    const bool terminating = op == Operation::moveAndInvalidate ||
                             op == Operation::flushAndInvalidate || op == Operation::invalidate;
    if (terminating)
        m_terminatingEpoch = r.epoch;
    if (op != Operation::invalidate)
        setStatus(ProjectPersistenceStatus::saving);
    const auto backend = m_backend;
    run(
        this,
        [backend, r, op, destination] {
            ProjectPersistenceResult result;
            if (op == Operation::move || op == Operation::moveAndInvalidate) {
                result.move =
                    backend->flushAndMove(r.project, r.session, r.epoch, r.revision, destination);
                result.save = result.move->save;
            } else if (op != Operation::invalidate) {
                result.save = backend->flush(r.project, r.session, r.epoch, r.revision);
                if (!result.save)
                    throw std::runtime_error("项目保存会话已经关闭。");
            }
            // Invalidation is part of the same ordered operation, not a detached
            // fire-and-forget write. Destructive callers only receive a detached package.
            if (op == Operation::moveAndInvalidate || op == Operation::flushAndInvalidate ||
                op == Operation::invalidate) {
                backend->invalidate(r.epoch);
                result.detachedSession = result.move ? result.move->session : r.session;
            }
            return result;
        },
        [this, r, terminating,
         callback = std::move(callback)](const ProjectPersistenceResult &result) {
            if (!(terminating ? isTerminating(r.epoch) : isCurrent(r))) {
                complete(callback);
                return;
            }
            if (!result.error.isEmpty()) {
                if (terminating)
                    m_terminatingEpoch = {};
                report(result.error);
                complete(callback, result);
                return;
            }
            if (result.move) {
                m_session = result.move->session;
                m_isSaved = true;
                emit stateChanged();
            }
            if (result.save && result.save->committedRevision >= m_revision)
                setStatus(ProjectPersistenceStatus::clean);
            if (terminating)
                detach();
            complete(callback, result);
        });
}
ProjectWorkspace::ProjectWorkspace(ProjectDocument *document,
                                   ProjectSessionPersistenceController *persistence,
                                   QObject *parent)
    : QObject(parent), m_document(document), m_persistence(persistence) {
    if (!document || !persistence || document->thread() != thread() ||
        persistence->thread() != thread())
        throw std::invalid_argument("工作区需要同线程的项目文档与保存控制器。");
    connect(document, &ProjectDocument::projectChanged, this, [this] {
        if (m_persistence && m_document)
            m_persistence->scheduleAutosave(m_document->project());
        emit changed();
    });
    connect(persistence, &ProjectSessionPersistenceController::stateChanged, this,
            &ProjectWorkspace::changed);
    connect(persistence, &ProjectSessionPersistenceController::failure, this,
            &ProjectWorkspace::failure);
}
ProjectWorkspace::ProjectWorkspace(QObject *parent)
    : ProjectWorkspace(new ProjectDocument(RecorderProject{}),
                       new ProjectSessionPersistenceController, parent) {
    m_document->setParent(this);
    m_persistence->setParent(this);
}
} // namespace dogsc
