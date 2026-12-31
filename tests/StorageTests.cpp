#include "storage/FragmentedMp4Repair.h"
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
    void packageLockPreventsConcurrentAccessAndHasFiniteStaleTime() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const auto session = ProjectStore::createSession(folder.path(), "locktest");
        QString err;
        auto first = ProjectStore::acquirePackageLock(session.packagePath, 50, &err);
        QVERIFY(first != nullptr);
        QVERIFY(err.isEmpty());
        QVERIFY(first->staleLockTime() > 0);
        auto second = ProjectStore::acquirePackageLock(session.packagePath, 50, &err);
        QVERIFY(second == nullptr);
        QVERIFY(!err.isEmpty());
        first.reset();
        err.clear();
        auto third = ProjectStore::acquirePackageLock(session.packagePath, 50, &err);
        QVERIFY(third != nullptr);
        QVERIFY(err.isEmpty());
    }
    void moveSessionRejectsLockedSameVolumeWithoutGhostCopy() {
#ifndef Q_OS_WIN
        QSKIP("Same-volume open-handle directory lock semantics are Windows-specific.");
#else
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const auto session = ProjectStore::createSession(folder.path(), "lockedmove");
        write(session.screenRecordingPath(), "screen payload");
        const QString dest = QDir(folder.path()).filePath("lockedmove-dest.dogscproject");
        QFile held(session.screenRecordingPath());
        QVERIFY(held.open(QIODevice::ReadWrite));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, ProjectStore::moveSession(session, dest));
        QVERIFY(!QFileInfo::exists(dest));
        QVERIFY(QFileInfo::exists(session.packagePath));
        held.close();
        const auto moved = ProjectStore::moveSession(session, dest);
        QCOMPARE(read(moved.screenRecordingPath()), QByteArray("screen payload"));
        QVERIFY(!QFileInfo::exists(session.packagePath));
#endif
    }
    void fragmentedMp4RepairStreamsTruncatedMdatAndSurvivesMalformedZeroByteBoxes() {
        auto u32 = [](quint32 v) {
            QByteArray b(4, '\0');
            b[0] = char((v >> 24) & 0xff);
            b[1] = char((v >> 16) & 0xff);
            b[2] = char((v >> 8) & 0xff);
            b[3] = char(v & 0xff);
            return b;
        };
        auto box = [&](const char *type, const QByteArray &payload) {
            return u32(quint32(8 + payload.size())) + QByteArray(type, 4) + payload;
        };
        QTemporaryDir folder;
        QVERIFY(folder.isValid());

        // 1. Valid fragmented MP4 with truncated trailing fragment.
        QByteArray mvhdPayload(100, '\0');
        // v0: timescale at offset 12 = 1000
        mvhdPayload[14] = char(0x03);
        mvhdPayload[15] = char(0xe8);
        QByteArray tkhdPayload(84, '\0');
        tkhdPayload[15] = 1; // track id = 1
        QByteArray mdhdPayload(24, '\0');
        mdhdPayload[14] = char(0x03);
        mdhdPayload[15] = char(0xe8); // timescale = 1000
        QByteArray trexPayload(24, '\0');
        trexPayload[7] = 1; // track id = 1
        const QByteArray moov = box(
            "moov",
            box("mvhd", mvhdPayload) +
                box("trak", box("tkhd", tkhdPayload) + box("mdia", box("mdhd", mdhdPayload))) +
                box("mvex", box("trex", trexPayload)));
        QByteArray tfhdPayload(8, '\0');
        tfhdPayload[7] = 1;
        QByteArray tfdtPayload(8, '\0');
        QByteArray trunPayload = u32(0x00000100u) + u32(1) + u32(500); // 1 sample, duration 500
        const QByteArray goodMoof =
            box("moof", box("traf", box("tfhd", tfhdPayload) + box("tfdt", tfdtPayload) +
                                        box("trun", trunPayload)));
        const QByteArray goodMdat = box("mdat", QByteArray("abcd"));
        const QByteArray truncatedTail = u32(1000) + QByteArray("mdat", 4) + QByteArray("partial");
        const QString goodPath = QDir(folder.path()).filePath("good.mp4");
        write(goodPath, box("ftyp", QByteArray("isom")) + moov + goodMoof + goodMdat + goodMoof +
                            truncatedTail);
        const auto repaired = repairInterruptedFragmentedMp4WithStatus(goodPath);
        QCOMPARE(repaired.status, FragmentedMp4RepairStatus::Repaired);
        QVERIFY(repaired.result.has_value());
        QCOMPARE(repaired.result->fragments, 1);
        QVERIFY(repaired.result->removedTrailingBytes > 0);
        QVERIFY(std::abs(repaired.result->duration - 0.5) < 0.01);

        // 2. Malformed 0-byte mvhd must fail cleanly without crashing or altering original file.
        const QByteArray badMvhdBytes =
            box("ftyp", QByteArray("isom")) + box("moov", box("mvhd", {}) + box("mvex", {}));
        const QString badMvhdPath = QDir(folder.path()).filePath("bad_mvhd.mp4");
        write(badMvhdPath, badMvhdBytes);
        const auto badOutcome = repairInterruptedFragmentedMp4WithStatus(badMvhdPath);
        QCOMPARE(badOutcome.status, FragmentedMp4RepairStatus::Failed);
        QVERIFY(!badOutcome.result.has_value());
        QCOMPARE(read(badMvhdPath), badMvhdBytes);

        // 3. Malformed 0-byte tfdt box must not crash.
        const QByteArray zeroTfdtMoof =
            box("moof", box("traf", box("tfhd", tfhdPayload) + box("tfdt", {}) +
                                        box("trun", trunPayload)));
        const QString zeroTfdtPath = QDir(folder.path()).filePath("zero_tfdt.mp4");
        write(zeroTfdtPath, box("ftyp", QByteArray("isom")) + moov + zeroTfdtMoof + goodMdat);
        const auto tfdtOutcome = repairInterruptedFragmentedMp4WithStatus(zeroTfdtPath);
        QCOMPARE(tfdtOutcome.status, FragmentedMp4RepairStatus::Repaired);
        QVERIFY(tfdtOutcome.result.has_value());
    }

    void driveRootWorkingProjectAndResolveBoundary() {
        QVERIFY(ProjectStore::isWorkingProject(QStringLiteral("D:/proj.dogscproject"),
                                               QStringLiteral("D:/")));
        QVERIFY(ProjectStore::isWorkingProject(QStringLiteral("D:\\proj.dogscproject"),
                                               QStringLiteral("D:\\")));
        QVERIFY(!ProjectStore::isWorkingProject(QStringLiteral("E:/proj.dogscproject"),
                                                QStringLiteral("D:/")));

        // ProjectStore::resolve() requires an existing canonical file inside the drive root.
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString probeFile = temp.filePath(QStringLiteral("probe.mp4"));
        {
            QFile f(probeFile);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("ok");
        }
        const QString canonicalProbe = QFileInfo(probeFile).canonicalFilePath();
        QVERIFY(canonicalProbe.size() > 3 && canonicalProbe[1] == QLatin1Char(':') &&
                canonicalProbe[2] == QLatin1Char('/'));
        const QString driveRoot = canonicalProbe.left(3);
        const QString relFromDriveRoot = QDir(driveRoot).relativeFilePath(canonicalProbe);
        const RecordingSession rootSession(driveRoot);
        const QString resolved = ProjectStore::resolve(relFromDriveRoot, rootSession);
        QCOMPARE(QDir::cleanPath(resolved).toCaseFolded(),
                 QDir::cleanPath(canonicalProbe).toCaseFolded());
        QVERIFY(ProjectStore::resolve(QStringLiteral("../escape.mp4"), rootSession).isEmpty());
    }
};
QTEST_GUILESS_MAIN(StorageTests)
#include "StorageTests.moc"
