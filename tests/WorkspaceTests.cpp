#include "editor/ProjectWorkspace.h"
#include <QSemaphore>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>
#include <atomic>
using namespace dogsc;
namespace {
class ControlledRepository final : public ProjectSessionPersisting {
    ProjectRepository m_repository;

  public:
    QSemaphore started, release, invalidating, releaseInvalidation;
    std::atomic<int> saves{0}, active{0}, maxActive{0};
    std::atomic<bool> holdInvalidation{false};
    std::optional<ProjectSaveReceipt> save(const RecorderProject &p, const RecordingSession &s,
                                           const QUuid &epoch, qint64 revision) override {
        ++saves;
        const int current = ++active;
        int old = maxActive.load();
        while (old < current && !maxActive.compare_exchange_weak(old, current)) {
        }
        if (p.title == "blocked") {
            started.release();
            release.tryAcquire(1, 3000);
        }
        --active;
        if (p.title == "failure")
            throw std::runtime_error("磁盘写入测试失败");
        return m_repository.save(p, s, epoch, revision);
    }
    std::optional<ProjectSaveReceipt> flush(const RecorderProject &p, const RecordingSession &s,
                                            const QUuid &epoch, qint64 revision) override {
        if (p.title == "failure")
            throw std::runtime_error("磁盘写入测试失败");
        return m_repository.flush(p, s, epoch, revision);
    }
    ProjectMoveReceipt flushAndMove(const RecorderProject &p, const RecordingSession &s,
                                    const QUuid &epoch, qint64 revision,
                                    const QString &destination) override {
        return m_repository.flushAndMove(p, s, epoch, revision, destination);
    }
    void invalidate(const QUuid &epoch) override {
        if (holdInvalidation) {
            invalidating.release();
            releaseInvalidation.tryAcquire(1, 3000);
        }
        m_repository.invalidate(epoch);
    }
};
} // namespace
class WorkspaceTests : public QObject {
    Q_OBJECT
  private slots:
    void autosaveBoundsOneWriterAndOneLatestSnapshotWithoutBlockingTheOwnerThread() {
        QTemporaryDir folder;
        const auto s = ProjectStore::createSession(folder.path(), "bounded");
        auto backend = std::make_shared<ControlledRepository>();
        ProjectSessionPersistenceController controller(backend, std::chrono::milliseconds(0));
        controller.activate(s, false);
        RecorderProject p;
        p.title = "blocked";
        controller.scheduleAutosave(p);
        QTRY_VERIFY_WITH_TIMEOUT(backend->started.available() == 1, 2000);
        for (int i = 0; i < 30; ++i) {
            p.title = QString("revision-%1").arg(i);
            controller.scheduleAutosave(p);
        }
        QCOMPARE(backend->saves.load(), 1);
        QCOMPARE(controller.status(), ProjectPersistenceStatus::saving);
        bool ownerThreadResponded = false;
        QTimer::singleShot(0, [&] { ownerThreadResponded = true; });
        QTRY_VERIFY(ownerThreadResponded);
        backend->release.release();
        QTRY_COMPARE_WITH_TIMEOUT(controller.status(), ProjectPersistenceStatus::clean, 3000);
        QCOMPARE(backend->saves.load(), 2);
        QCOMPARE(backend->maxActive.load(), 1);
        QCOMPARE(ProjectStore::loadProject(s.packagePath).project.title, QString("revision-29"));
        QVERIFY(!controller.isSaved());
    }
    void flushBypassesOldWriterAndLateCompletionDoesNotChangeCleanStatus() {
        QTemporaryDir folder;
        const auto s = ProjectStore::createSession(folder.path(), "flush");
        auto backend = std::make_shared<ControlledRepository>();
        ProjectSessionPersistenceController controller(backend, std::chrono::milliseconds(0));
        controller.activate(s, true);
        RecorderProject p;
        p.title = "blocked";
        controller.scheduleAutosave(p);
        QTRY_VERIFY_WITH_TIMEOUT(backend->started.available() == 1, 2000);
        p.title = "manual";
        int callbacks = 0;
        ProjectPersistenceResult result;
        controller.flush(p, [&](ProjectPersistenceResult value) {
            QVERIFY(QThread::currentThread() == controller.thread());
            result = std::move(value);
            ++callbacks;
        });
        QTRY_COMPARE_WITH_TIMEOUT(callbacks, 1, 2000);
        QVERIFY(result.error.isEmpty() && result.save && result.save->didWrite);
        QCOMPARE(controller.status(), ProjectPersistenceStatus::clean);
        QCOMPARE(ProjectStore::loadProject(s.packagePath).project.title, p.title);
        backend->release.release();
        QTRY_COMPARE_WITH_TIMEOUT(backend->active.load(), 0, 2000);
        QCoreApplication::processEvents();
        QCOMPARE(controller.status(), ProjectPersistenceStatus::clean);
        QCOMPARE(ProjectStore::loadProject(s.packagePath).project.title, p.title);
    }
    void failedAutosaveReleasesTheWriterAndALaterEditCanRetry() {
        QTemporaryDir folder;
        const auto s = ProjectStore::createSession(folder.path(), "failure");
        auto backend = std::make_shared<ControlledRepository>();
        ProjectSessionPersistenceController controller(backend, std::chrono::milliseconds(0));
        controller.activate(s, true);
        QSignalSpy failures(&controller, &ProjectSessionPersistenceController::failure);
        RecorderProject p;
        p.title = "failure";
        controller.scheduleAutosave(p);
        QTRY_COMPARE_WITH_TIMEOUT(controller.status(), ProjectPersistenceStatus::failed, 2000);
        QCOMPARE(failures.size(), 1);
        QCOMPARE(controller.failureMessage(), QString("磁盘写入测试失败"));
        p.title = "retried";
        controller.scheduleAutosave(p);
        QTRY_COMPARE_WITH_TIMEOUT(controller.status(), ProjectPersistenceStatus::clean, 2000);
        QVERIFY(controller.failureMessage().isEmpty());
        QCOMPARE(ProjectStore::loadProject(s.packagePath).project.title, p.title);
    }
    void sessionSwitchIgnoresOldCompletionAndPreservesTheNewPendingWrite() {
        QTemporaryDir folder;
        const auto first = ProjectStore::createSession(folder.path(), "first");
        const auto second = ProjectStore::createSession(folder.path(), "second");
        auto backend = std::make_shared<ControlledRepository>();
        ProjectSessionPersistenceController controller(backend, std::chrono::milliseconds(0));
        controller.activate(first, false);
        RecorderProject p;
        p.title = "blocked";
        controller.scheduleAutosave(p);
        QTRY_VERIFY_WITH_TIMEOUT(backend->started.available() == 1, 2000);
        controller.activate(second, true);
        p.title = "new project";
        controller.scheduleAutosave(p);
        QTRY_COMPARE_WITH_TIMEOUT(controller.status(), ProjectPersistenceStatus::clean, 2000);
        backend->release.release();
        QTRY_COMPARE_WITH_TIMEOUT(backend->active.load(), 0, 2000);
        QCoreApplication::processEvents();
        QCOMPARE(controller.session()->packagePath, second.packagePath);
        QVERIFY(controller.isSaved());
        QCOMPARE(ProjectStore::loadProject(second.packagePath).project.title, p.title);
        QCOMPARE(controller.status(), ProjectPersistenceStatus::clean);
    }
    void closeWaitsForInvalidationAndRefusesEditsBeforeDetaching() {
        QTemporaryDir folder;
        const auto s = ProjectStore::createSession(folder.path(), "close");
        auto backend = std::make_shared<ControlledRepository>();
        backend->holdInvalidation = true;
        ProjectSessionPersistenceController controller(backend, std::chrono::milliseconds(0));
        controller.activate(s, false);
        RecorderProject p;
        p.title = "final snapshot";
        std::optional<ProjectPersistenceResult> result;
        controller.flushAndInvalidate(p, [&](auto value) { result = std::move(value); });
        QTRY_VERIFY_WITH_TIMEOUT(backend->invalidating.available() == 1, 2000);
        QVERIFY(controller.session());
        QVERIFY(!result);
        QCOMPARE(controller.status(), ProjectPersistenceStatus::saving);
        p.title = "must not save during close";
        controller.scheduleAutosave(p);
        backend->releaseInvalidation.release();
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 2000);
        QVERIFY(result->error.isEmpty() && result->detachedSession);
        QCOMPARE(result->detachedSession->packagePath, s.packagePath);
        QVERIFY(!controller.session());
        QCOMPARE(controller.status(), ProjectPersistenceStatus::clean);
        QVERIFY(controller.isSaved());
        QCOMPARE(ProjectStore::loadProject(s.packagePath).project.title, QString("final snapshot"));
        QCOMPARE(backend->saves.load(), 0);
    }
    void failedCloseRetainsSessionAndAllowsEditingAgain() {
        QTemporaryDir folder;
        const auto s = ProjectStore::createSession(folder.path(), "failed close");
        auto backend = std::make_shared<ControlledRepository>();
        ProjectSessionPersistenceController controller(backend, std::chrono::milliseconds(0));
        controller.activate(s, false);
        RecorderProject p;
        p.title = "failure";
        std::optional<ProjectPersistenceResult> result;
        controller.flushAndInvalidate(p, [&](auto value) { result = std::move(value); });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 2000);
        QVERIFY(!result->error.isEmpty());
        QVERIFY(controller.session());
        QCOMPARE(controller.status(), ProjectPersistenceStatus::failed);
        p.title = "retry";
        controller.scheduleAutosave(p);
        QTRY_COMPARE_WITH_TIMEOUT(controller.status(), ProjectPersistenceStatus::clean, 2000);
        QCOMPARE(ProjectStore::loadProject(s.packagePath).project.title, p.title);
    }
    void movingKeepsTheEpochAndFurtherAutosavesTargetTheNewPackage() {
        QTemporaryDir folder;
        const auto s = ProjectStore::createSession(folder.path(), "move");
        auto backend = std::make_shared<ControlledRepository>();
        ProjectSessionPersistenceController controller(backend, std::chrono::milliseconds(0));
        controller.activate(s, false);
        RecorderProject p;
        p.title = "move snapshot";
        std::optional<ProjectPersistenceResult> result;
        controller.move(p, QDir(folder.path()).filePath("saved"),
                        [&](auto value) { result = std::move(value); });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 2000);
        QVERIFY(result->move && result->error.isEmpty());
        const auto moved = result->move->session;
        QCOMPARE(controller.session()->packagePath, moved.packagePath);
        QVERIFY(controller.isSaved());
        QVERIFY(!QFileInfo::exists(s.packagePath));
        p.title = "edit after move";
        controller.scheduleAutosave(p);
        QTRY_COMPARE_WITH_TIMEOUT(controller.status(), ProjectPersistenceStatus::clean, 2000);
        QCOMPARE(ProjectStore::loadProject(moved.packagePath).project.title, p.title);
    }
    void workspaceSchedulesOnlyPublishedDocumentChanges() {
        QTemporaryDir folder;
        const auto s = ProjectStore::createSession(folder.path(), "document");
        auto backend = std::make_shared<ControlledRepository>();
        ProjectSessionPersistenceController controller(backend, std::chrono::milliseconds(0));
        ProjectDocument document(RecorderProject{});
        ProjectWorkspace workspace(&document, &controller);
        EditorStore editor(&document);
        controller.activate(s, true);
        QSignalSpy changes(&workspace, &ProjectWorkspace::changed);
        editor.beginInteraction(EditorTool::moveScreen, {EditorSelection::Kind::screen});
        editor.updateCanvasPosition({.4, .6}, {EditorCanvasEditScope::Kind::screenBase});
        QCoreApplication::processEvents();
        QCOMPARE(backend->saves.load(), 0);
        editor.commitInteraction("移动屏幕");
        QTRY_COMPARE_WITH_TIMEOUT(controller.status(), ProjectPersistenceStatus::clean, 2000);
        QCOMPARE(backend->saves.load(), 1);
        QCOMPARE(ProjectStore::loadProject(s.packagePath).project.canvas.contentPosition,
                 CompositionPoint(.4, .6));
        QVERIFY(!changes.isEmpty());
        QVERIFY(!document.replace(document.project()));
        QCoreApplication::processEvents();
        QCOMPARE(backend->saves.load(), 1);
    }
};
QTEST_GUILESS_MAIN(WorkspaceTests)
#include "WorkspaceTests.moc"
