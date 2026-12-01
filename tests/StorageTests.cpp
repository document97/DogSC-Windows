#include "storage/ProjectStore.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QtTest>
#include <future>
using namespace dogsc;
namespace {
void write(const QString &path, const QByteArray &bytes) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size())
        throw std::runtime_error("test fixture write failed");
}
QByteArray read(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        throw std::runtime_error("test fixture read failed");
    return f.readAll();
}
struct StageGate {
    QSemaphore started, release, finished;
};
} // namespace
class StorageTests : public QObject {
    Q_OBJECT
  private slots:
    void rollingSnapshotSurvivesCorruptPrimaryAndFutureVersionIsNeverRecovered() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const auto session = ProjectStore::createSession(folder.path(), "录制/演示");
        RecorderProject project;
        project.title = "first";
        ProjectStore::saveProject(project, session);
        const auto first = read(session.recordingPath("project.json"));
        project.title = "second";
        ProjectStore::saveProject(project, session);
        QCOMPARE(read(session.recordingPath("project.previous.json")), first);
        write(session.recordingPath("project.json"), "{truncated");
        const auto recovered = ProjectStore::loadProject(session.packagePath);
        QVERIFY(recovered.recoveredFromPreviousRevision);
        QCOMPARE(recovered.project.title, QString("first"));
        project.title = "third";
        ProjectStore::saveProject(project, session);
        QCOMPARE(read(session.recordingPath("project.previous.json")), first);
        auto future = project.encode();
        future["version"] = currentProjectVersion + 1;
        const auto bytes = QJsonDocument(future).toJson();
        write(session.recordingPath("project.json"), bytes);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 ProjectStore::loadProject(session.packagePath));
        QCOMPARE(read(session.recordingPath("project.json")), bytes);
    }
    void migrationBackupPreservesExactOriginalBytesAndFirstBackupWins() {
        QTemporaryDir folder;
        const auto session = ProjectStore::createSession(folder.path(), "migration");
        RecorderProject project;
        auto legacy = project.encode();
        legacy["version"] = 23;
        const auto original = QJsonDocument(legacy).toJson(QJsonDocument::Compact) + "\n";
        write(session.recordingPath("project.json"), original);
        const auto loaded = ProjectStore::loadProject(session.packagePath);
        QVERIFY(!loaded.recoveredFromPreviousRevision);
        QCOMPARE(loaded.project.version, currentProjectVersion);
        const auto backup = session.recordingPath("project-v23-before-migration.json");
        QCOMPARE(read(backup), original);
        legacy["title"] = "changed";
        write(session.recordingPath("project.json"), QJsonDocument(legacy).toJson());
        (void)ProjectStore::loadProject(session.packagePath);
        QCOMPARE(read(backup), original);
        legacy["version"] = 1;
        const auto unsupported = QJsonDocument(legacy).toJson();
        write(session.recordingPath("project.json"), unsupported);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 ProjectStore::loadProject(session.packagePath));
        QCOMPARE(read(session.recordingPath("project-v1-before-migration.json")), unsupported);
    }
    void pointerJsonlKeepsModifiersAssetsAndCancellationKeepsPreviousFile() {
        QTemporaryDir folder;
        const auto session = ProjectStore::createSession(folder.path(), "pointer");
        const QVector<PointerEvent> events{
            {.2, {.3, .4}, "leftClick", "system.hand", {"control", "shift"}},
            {1, {.7, .8}, "move", {}, {}}};
        ProjectStore::savePointerEvents(events, session);
        const auto previous = read(session.pointerEventsPath());
        const auto loaded = ProjectStore::loadPointerEvents(session);
        QCOMPARE(loaded.size(), 2);
        QCOMPARE(loaded[0].cursorAsset, events[0].cursorAsset);
        QCOMPARE(loaded[0].modifiers, events[0].modifiers);
        QCOMPARE(loaded[0].location, events[0].location);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,
                                 ProjectStore::savePointerEvents({}, session, [] { return true; }));
        QCOMPARE(read(session.pointerEventsPath()), previous);
        write(session.pointerEventsPath(), "\n" + previous + "\n");
        QCOMPARE(ProjectStore::loadPointerEvents(session).size(), 2);
        write(session.pointerEventsPath(),
              "{\"time\":0,\"location\":{\"x\":0,\"y\":0},\"kind\":\"unknown\"}\n");
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, ProjectStore::loadPointerEvents(session));
    }
    void assetResolutionAndRollbackStayInsideThePackage() {
        QTemporaryDir folder;
        const auto session = ProjectStore::createSession(folder.path(), "assets");
        const auto imported = ProjectStore::importOverlay("fixture", "PNG", session);
        QCOMPARE(read(imported.path), QByteArray("fixture"));
        QVERIFY(!ProjectStore::resolve(imported.relativePath, session).isEmpty());
        QVERIFY(ProjectStore::resolve("../outside.png", session).isEmpty());
        QVERIFY(ProjectStore::resolve("assets\\..\\outside.png", session).isEmpty());
        QVERIFY(ProjectStore::resolve("C:/outside.png", session).isEmpty());
        QVERIFY(ProjectStore::resolve(imported.relativePath + ":stream", session).isEmpty());
        QCOMPARE(ProjectStore::relocatedRelativePath("stale/" + QFileInfo(imported.path).fileName(),
                                                     session, {"assets"}),
                 imported.relativePath);
        QDir().mkpath(session.recordingPath("media"));
        const auto duplicate =
            session.recordingPath("media/" + QFileInfo(imported.path).fileName());
        write(duplicate, "duplicate");
        QVERIFY(ProjectStore::relocatedRelativePath("stale/" + QFileInfo(imported.path).fileName(),
                                                    session, {"assets", "media"})
                    .isEmpty());
        auto wrong = imported;
        wrong.path = duplicate;
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,
                                 ProjectStore::discardImportedAsset(wrong, session));
        QVERIFY(QFileInfo::exists(imported.path));
        ProjectStore::discardImportedAsset(imported, session);
        QVERIFY(!QFileInfo::exists(imported.path));
        ProjectStore::discardImportedAsset(imported, session);
        QVERIFY(QFileInfo::exists(duplicate));
    }
    void newestRevisionWinsEvenWhenOlderStagingFinishesLast() {
        QTemporaryDir folder;
        const auto session = ProjectStore::createSession(folder.path(), "ordered");
        auto gate = std::make_shared<StageGate>();
        ProjectRepository repository([gate](const RecorderProject &p, const RecordingSession &s) {
            const auto path = ProjectStore::stageProject(p, s);
            if (p.title == "old") {
                gate->started.release();
                gate->release.tryAcquire(1, 3000);
            }
            return path;
        });
        RecorderProject old;
        old.title = "old";
        RecorderProject recent = old;
        recent.title = "new";
        const auto epoch = QUuid::createUuid();
        auto pending =
            std::async(std::launch::async, [&] { return repository.save(old, session, epoch, 1); });
        QVERIFY(gate->started.tryAcquire(1, 2000));
        const auto saved = repository.save(recent, session, epoch, 2);
        QVERIFY(saved && saved->didWrite);
        gate->release.release();
        const auto outdated = pending.get();
        QVERIFY(outdated && !outdated->didWrite);
        QCOMPARE(outdated->committedRevision, qint64(2));
        QCOMPARE(ProjectStore::loadProject(session.packagePath).project.title, QString("new"));
        QVERIFY(
            QDir(session.packagePath).entryList({"*.tmp"}, QDir::Files | QDir::Hidden).isEmpty());
    }
    void invalidatingASessionRejectsInFlightAndLaterSaves() {
        QTemporaryDir folder;
        const auto session = ProjectStore::createSession(folder.path(), "closed");
        auto gate = std::make_shared<StageGate>();
        ProjectRepository repository([gate](const RecorderProject &p, const RecordingSession &s) {
            const auto path = ProjectStore::stageProject(p, s);
            gate->started.release();
            gate->release.tryAcquire(1, 3000);
            return path;
        });
        RecorderProject p;
        const auto epoch = QUuid::createUuid();
        auto pending =
            std::async(std::launch::async, [&] { return repository.save(p, session, epoch, 1); });
        QVERIFY(gate->started.tryAcquire(1, 2000));
        repository.invalidate(epoch);
        gate->release.release();
        QVERIFY(!pending.get());
        QVERIFY(!repository.save(p, session, epoch, 99));
        QVERIFY(!QFileInfo::exists(session.recordingPath("project.json")));
        QVERIFY(
            QDir(session.packagePath).entryList({"*.tmp"}, QDir::Files | QDir::Hidden).isEmpty());
    }
    void movingAProjectRejectsTheOldPathAndPreservesMedia() {
        QTemporaryDir folder;
        const auto session = ProjectStore::createSession(folder.path(), "before");
        write(session.screenRecordingPath(), "media bytes");
        ProjectRepository repository;
        RecorderProject project;
        const auto epoch = QUuid::createUuid();
        const auto saved = repository.save(project, session, epoch, 1);
        QVERIFY(saved && saved->didWrite);
        const auto moved = repository.flushAndMove(project, session, epoch, 2,
                                                   QDir(folder.path()).filePath("after"));
        QVERIFY(moved.save.didWrite);
        QVERIFY(!QFileInfo::exists(session.packagePath));
        QCOMPARE(read(moved.session.screenRecordingPath()), QByteArray("media bytes"));
        const auto late = repository.save(project, session, epoch, 3);
        QVERIFY(late && !late->didWrite);
        QVERIFY(!QFileInfo::exists(session.packagePath));
        project.title = "after move";
        QVERIFY(repository.save(project, moved.session, epoch, 4)->didWrite);
        QCOMPARE(ProjectStore::loadProject(moved.session.packagePath).project.title, project.title);
    }
    void stagingTimeoutHasATerminalResultAndRemovesTheLateFile() {
        QTemporaryDir folder;
        const auto session = ProjectStore::createSession(folder.path(), "timeout");
        auto gate = std::make_shared<StageGate>();
        ProjectRepository repository(
            [gate](const RecorderProject &p, const RecordingSession &s) {
                gate->started.release();
                gate->release.tryAcquire(1, 3000);
                const auto path = ProjectStore::stageProject(p, s);
                gate->finished.release();
                return path;
            },
            std::chrono::milliseconds(20));
        RecorderProject p;
        QElapsedTimer timer;
        timer.start();
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,
                                 repository.save(p, session, QUuid::createUuid(), 1));
        QVERIFY(timer.elapsed() < 1000);
        gate->release.release();
        QVERIFY(gate->finished.tryAcquire(1, 2000));
        QTRY_VERIFY_WITH_TIMEOUT(
            QDir(session.packagePath).entryList({"*.tmp"}, QDir::Files | QDir::Hidden).isEmpty(),
            1000);
        QVERIFY(!QFileInfo::exists(session.recordingPath("project.json")));
    }
    void movingWhileOlderSaveIsStagingDoesNotPublishOrLeaveItsFile() {
        QTemporaryDir folder;
        const auto session = ProjectStore::createSession(folder.path(), "moving");
        auto gate = std::make_shared<StageGate>();
        ProjectRepository repository([gate](const RecorderProject &p, const RecordingSession &s) {
            const auto staged = ProjectStore::stageProject(p, s);
            if (p.title == "old") {
                gate->started.release();
                gate->release.tryAcquire(1, 3000);
            }
            return staged;
        });
        RecorderProject old;
        old.title = "old";
        auto current = old;
        current.title = "new";
        const auto epoch = QUuid::createUuid();
        auto pending =
            std::async(std::launch::async, [&] { return repository.save(old, session, epoch, 1); });
        QVERIFY(gate->started.tryAcquire(1, 2000));
        const auto moved = repository.flushAndMove(current, session, epoch, 2,
                                                   QDir(folder.path()).filePath("moved"));
        gate->release.release();
        const auto late = pending.get();
        QVERIFY(late && !late->didWrite);
        QCOMPARE(ProjectStore::loadProject(moved.session.packagePath).project.title, current.title);
        QVERIFY(QDir(moved.session.packagePath)
                    .entryList({"*.tmp"}, QDir::Files | QDir::Hidden)
                    .isEmpty());
        QVERIFY(!QFileInfo::exists(session.packagePath));
    }
    void timedOutStageIsCleanedAfterTheProjectMoves() {
        QTemporaryDir folder;
        const auto session = ProjectStore::createSession(folder.path(), "timeout moving");
        auto gate = std::make_shared<StageGate>();
        ProjectRepository repository(
            [gate](const RecorderProject &p, const RecordingSession &s) {
                const auto staged = ProjectStore::stageProject(p, s);
                if (p.title == "slow") {
                    gate->started.release();
                    gate->release.tryAcquire(1, 3000);
                    gate->finished.release();
                }
                return staged;
            },
            std::chrono::milliseconds(30));
        RecorderProject slow;
        slow.title = "slow";
        auto current = slow;
        current.title = "current";
        const auto epoch = QUuid::createUuid();
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, repository.save(slow, session, epoch, 1));
        const auto moved = repository.flushAndMove(current, session, epoch, 2,
                                                   QDir(folder.path()).filePath("moved"));
        gate->release.release();
        QVERIFY(gate->finished.tryAcquire(1, 2000));
        QTRY_VERIFY_WITH_TIMEOUT(QDir(moved.session.packagePath)
                                     .entryList({"*.tmp"}, QDir::Files | QDir::Hidden)
                                     .isEmpty(),
                                 1000);
        QCOMPARE(ProjectStore::loadProject(moved.session.packagePath).project.title, current.title);
    }
};
QTEST_GUILESS_MAIN(StorageTests)
#include "StorageTests.moc"
