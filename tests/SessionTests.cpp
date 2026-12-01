#include "editor/ProjectEditorController.h"
#include <QFile>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QtTest>
using namespace dogsc;
namespace {
void write(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
        throw std::runtime_error("fixture write failed");
}
RecordingSession fixture(const QString &folder, const QString &title) {
    const auto s = ProjectStore::createSession(folder, title);
    RecorderProject p;
    p.title = title;
    p.capture.captureCodec = CaptureCodec::proRes422;
    p.media = MediaManifest{};
    p.media->screen.relativePath = "media/screen-0001.mp4";
    write(s.screenRecordingPath(), "screen fixture");
    ProjectStore::saveProject(p, s);
    return s;
}
struct Gate {
    QSemaphore started, release, done;
};
} // namespace
class SessionTests : public QObject {
    Q_OBJECT
  private slots:
    void openedSnapshotPublishesOneCoherentGenerationAndPreservesNextRecordingCodec() {
        QTemporaryDir folder;
        const auto s = fixture(folder.path(), "first");
        QSettings settings(folder.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences preferences(&settings);
        ProjectWorkspace workspace;
        ProjectEditorController controller(&workspace, &preferences, folder.path());
        CaptureConfiguration next;
        next.captureCodec = CaptureCodec::h264;
        controller.setNextCaptureConfiguration(next);
        int coherentPublications = 0;
        connect(workspace.document(), &ProjectDocument::projectChanged, this, [&] {
            QVERIFY(controller.context());
            QCOMPARE(controller.context()->resources.session->packagePath, s.packagePath);
            QCOMPARE(controller.context()->media.source->path,
                     ProjectStore::resolve("media/screen-0001.mp4", s));
            QCOMPARE(controller.context()->document->project().title, QString("first"));
            ++coherentPublications;
        });
        QSignalSpy contexts(&controller, &ProjectEditorController::contextChanged);
        QSignalSpy suspended(&controller, &ProjectEditorController::suspendLiveInputs);
        controller.requestOpenProject(s.recordingPath("project.json"));
        QCOMPARE(controller.phase(), AppPhase::finishing);
        QCOMPARE(controller.transitionStage(), RecorderTransitionStage::openingEditor);
        QTRY_COMPARE_WITH_TIMEOUT(controller.phase(), AppPhase::editor, 2000);
        QCOMPARE(contexts.size(), 1);
        QCOMPARE(suspended.size(), 1);
        QCOMPARE(coherentPublications, 1);
        QVERIFY(controller.errorMessage().isEmpty());
        QCOMPARE(controller.nextCaptureConfiguration().captureCodec, CaptureCodec::h264);
        QCOMPARE(workspace.document()->project().capture.captureCodec, CaptureCodec::proRes422);
        QVERIFY(!controller.context()->editor->canUndo());
    }
    void switchingProjectsFlushesTheCommittedGestureAndStartsANewUndoHistory() {
        QTemporaryDir folder;
        const auto first = fixture(folder.path(), "first");
        const auto second = fixture(folder.path(), "second");
        QSettings settings(folder.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences preferences(&settings);
        ProjectWorkspace workspace;
        ProjectEditorController controller(&workspace, &preferences, folder.path());
        controller.requestOpenProject(first.packagePath);
        QTRY_COMPARE_WITH_TIMEOUT(controller.phase(), AppPhase::editor, 2000);
        const auto firstId = controller.context()->id;
        auto *editor = controller.context()->editor.data();
        editor->beginContinuousInteraction(EditorInteractionCommandScope::canvas,
                                           EditorSelection{EditorSelection::Kind::screen},
                                           QString("调整位置"));
        editor->updateCanvasPosition({.3, .6}, {EditorCanvasEditScope::Kind::screenBase});
        QVERIFY(editor->hasInteraction());
        controller.requestOpenProject(second.packagePath);
        QTRY_VERIFY_WITH_TIMEOUT(
            controller.phase() == AppPhase::editor && controller.context()->id != firstId, 3000);
        QCOMPARE(ProjectStore::loadProject(first.packagePath).project.canvas.contentPosition,
                 CompositionPoint(.3, .6));
        QCOMPARE(workspace.document()->project().title, QString("second"));
        QVERIFY(!controller.context()->editor->canUndo());
        QCOMPARE(controller.context()->resources.session->packagePath, second.packagePath);
        QCOMPARE(controller.context()->mediaRevision, quint64(0));
    }
    void packageMoveReplacesPinnedMediaAndResolversWhileKeepingEditorHistory() {
        QTemporaryDir folder;
        const auto s = fixture(folder.path(), "move");
        const auto asset = ProjectStore::importOverlay("wallpaper fixture", "png", s);
        QSettings settings(folder.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences preferences(&settings);
        ProjectWorkspace workspace;
        ProjectEditorController controller(&workspace, &preferences, folder.path());
        controller.requestOpenProject(s.packagePath);
        QTRY_COMPARE_WITH_TIMEOUT(controller.phase(), AppPhase::editor, 2000);
        const auto pinned = controller.context();
        auto canvas = workspace.document()->project().canvas;
        canvas.contentScale = .9;
        pinned->editor->perform(
            *ProjectCommand::replacing(workspace.document()->project().canvas, canvas));
        QVERIFY(pinned->editor->canUndo());
        QVERIFY(!pinned->resources.resolve(asset.relativePath).isEmpty());
        std::optional<ProjectPersistenceResult> result;
        controller.moveProject(folder.filePath("renamed.dogscproject"),
                               [&](auto value) { result = std::move(value); });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 3000);
        QVERIFY(result->move && result->error.isEmpty());
        const auto moved = controller.context();
        QCOMPARE(moved->id, pinned->id);
        QCOMPARE(moved->mediaRevision, quint64(1));
        QCOMPARE(moved->editor, pinned->editor);
        QVERIFY(moved->editor->canUndo());
        QCOMPARE(moved->media.source->path,
                 ProjectStore::resolve("media/screen-0001.mp4", result->move->session));
        QVERIFY(moved->media.source->path != pinned->media.source->path);
        QVERIFY(!moved->resources.resolve(asset.relativePath).isEmpty());
        QVERIFY(pinned->resources.resolve(asset.relativePath).isEmpty());
        QCOMPARE(ProjectStore::loadProject(result->move->session.packagePath)
                     .project.canvas.contentScale,
                 .9);
    }
    void cancellationCannotPublishALateLoaderOverANewerProject() {
        QTemporaryDir folder;
        const auto first = fixture(folder.path(), "slow");
        const auto second = fixture(folder.path(), "new");
        QSettings settings(folder.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences preferences(&settings);
        ProjectWorkspace workspace;
        const auto gate = std::make_shared<Gate>();
        ProjectEditorController controller(
            &workspace, &preferences, folder.path(),
            [gate, first](const QString &path, const QString &working,
                          const std::function<bool()> &cancelled) {
                if (path == first.packagePath) {
                    gate->started.release();
                    gate->release.tryAcquire(1, 3000);
                    // Deliberately complete despite cancellation to exercise the
                    // host's generation guard independently of cooperative loaders.
                    const auto result = ProjectOpenSnapshot::load(path, working);
                    gate->done.release();
                    return result;
                }
                return ProjectOpenSnapshot::load(path, working, cancelled);
            });
        controller.requestOpenProject(first.packagePath);
        QTRY_VERIFY_WITH_TIMEOUT(gate->started.available() == 1, 2000);
        controller.cancelOpening();
        QCOMPARE(controller.phase(), AppPhase::setup);
        controller.requestOpenProject(second.packagePath);
        QTRY_COMPARE_WITH_TIMEOUT(controller.phase(), AppPhase::editor, 2000);
        const auto currentId = controller.context()->id;
        gate->release.release();
        QTRY_VERIFY_WITH_TIMEOUT(gate->done.available() == 1, 2000);
        QCoreApplication::processEvents();
        QCOMPARE(controller.context()->id, currentId);
        QCOMPARE(workspace.document()->project().title, QString("new"));
        QCOMPARE(controller.context()->resources.session->packagePath, second.packagePath);
    }
    void activeRecordingAndExportStatesRejectProjectReplacement() {
        QTemporaryDir folder;
        QSettings settings(folder.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences preferences(&settings);
        ProjectWorkspace workspace;
        ProjectEditorController controller(&workspace, &preferences, folder.path());
        for (const auto phase : {AppPhase::preparing, AppPhase::recording, AppPhase::finishing}) {
            controller.setOperationState(phase);
            controller.requestOpenProject("missing");
            QCOMPARE(controller.phase(), phase);
            QCOMPARE(controller.errorMessage(),
                     QString("录制准备、录制或写入期间不能打开其他项目。请先结束当前操作。"));
        }
        QSignalSpy front(&controller, &ProjectEditorController::bringCurrentWindowFront);
        controller.setOperationState(AppPhase::recordingComplete);
        controller.requestOpenProject("missing");
        QCOMPARE(front.size(), 1);
        controller.setOperationState(AppPhase::editor, true);
        controller.requestOpenProject("missing");
        QCOMPARE(controller.errorMessage(), QString("请先完成当前项目的打开、保存或导出操作。"));
        const auto revision = controller.errorRevision();
        controller.requestOpenProject("missing");
        QCOMPARE(controller.errorRevision(), revision + 1);
        QVERIFY(!controller.context());
    }
    void identityIsPresentationOnlyAndFileVersionsInvalidateReplacedMedia() {
        QTemporaryDir folder;
        const EditorProjectIdentity identity(folder.filePath("Sample Project.dogscproject"));
        QCOMPARE(identity.displayTitle("未命名录制"), QString("Sample Project"));
        QCOMPARE(identity.displayTitle("  authored  "), QString("authored"));
        QCOMPARE(EditorProjectIdentity{}.displayTitle(" "), QString("未命名录制"));
        const auto file = folder.filePath("media.bin");
        write(file, "first");
        const auto before = EditorMediaInput::fromPath(file);
        QVERIFY(before && before->version.fileSize);
        write(file, "replacement with different bytes");
        const auto after = EditorMediaInput::fromPath(file);
        QVERIFY(before != after);
        QCOMPARE(before->path, after->path);
        QVERIFY(!EditorMediaInput::fromPath({}));
        const auto absent = EditorMediaInput::fromPath(folder.filePath("absent"));
        QVERIFY(absent && !absent->version.fileSize);
    }
};
QTEST_GUILESS_MAIN(SessionTests)
#include "SessionTests.moc"
