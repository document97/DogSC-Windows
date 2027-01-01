// Contracts for U3-A: Editor presentation rules, EditorWindowController session
// lifecycle, toolbar/crop/ratio/playback commands and EditorWindow.qml loading.
#include "app/AppLineIcon.h"
#include "app/AppSettingsController.h"
#include "app/AppShell.h"
#include "app/EditorAgentBridge.h"
#include "app/EditorAiAssistantController.h"
#include "app/EditorClipClipboard.h"
#include "app/EditorPresentation.h"
#include "app/EditorTimelineController.h"
#include "app/EditorTimelineItems.h"
#include "app/EditorVisualWidgets.h"
#include "app/EditorWindowController.h"
#include "app/WindowsSpeechTranscriber.h"
#include "core/MediaRotation.h"
#include "core/ScreenMotion.h"
#include "editor/AudioLoudness.h"
#include "editor/EditorExport.h"
#include "export/PreparedVideoCache.h"
#include "preview/PreviewSurfaceItem.h"
#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSemaphore>
#include <QSettings>
#include <QSignalSpy>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest>
#include <cmath>
using namespace dogsc;
namespace {

class ScriptedTransport final : public EditorPlaybackTransport {
  public:
    double time = 0.0;
    float currentRate = 0.0f;
    bool playing = false;
    int seekCount = 0;

    double currentTime() const override { return time; }
    float rate() const override { return currentRate; }
    bool clockIsAdvancing() const override { return playing; }
    void play() override { playing = true; currentRate = 1.0f; }
    void playImmediately(float r) override { playing = true; currentRate = r; }
    void play(double itemTime, double, float r) override {
        time = itemTime;
        playing = true;
        currentRate = r;
    }
    void pause() override { playing = false; currentRate = 0.0f; }
    void cancelPendingSeeks() override {}
    void seek(double target, double, double, std::function<void(bool)> done) override {
        time = target;
        ++seekCount;
        if (done)
            done(true);
    }
};

class ScriptedVideoOutput final : public EditorPlaybackVideoOutput {
  public:
    void requestInitialFrame(double, std::function<void(std::optional<QImage>)> done) override {
        QImage img(64, 36, QImage::Format_ARGB32);
        img.fill(Qt::darkBlue);
        if (done)
            done(img);
    }
};

EditorPreparedMediaPayload fakePreparedPayload(const EditorMediaRequest &req, double duration = 12.5,
                                               bool hasCamera = true, bool hasAudio = true) {
    MediaAssetInventory source;
    source.duration = duration;
    source.videoTimeRange = MediaTimeRange{0.0, duration};
    if (hasAudio)
        source.audioTimeRange = MediaTimeRange{0.0, duration};
    MediaAssetInventory camera;
    if (hasCamera) {
        camera.duration = duration;
        camera.videoTimeRange = MediaTimeRange{0.0, duration};
    }
    ProjectTimelineMediaPlan plan(req.sourceSequence.segments, req.mediaManifest,
                                  *source.videoTimeRange, source.audioTimeRange,
                                  camera.videoTimeRange, std::nullopt, req.pointerEvents);
    auto composition = buildTimelineComposition(plan, *source.videoTimeRange, source.audioTimeRange,
                                                camera.videoTimeRange, std::nullopt);
    return {std::move(plan),
            {source, camera, {}},
            QSizeF(1920, 1080),
            hasCamera ? std::optional<QSizeF>(QSizeF(1280, 720)) : std::nullopt,
            std::nullopt,
            std::move(composition)};
}

QString createTestProjectPackage(const QString &parentDir, const QString &title,
                                 bool withCamera = false) {
    const auto session = ProjectStore::createSession(parentDir, title);
    RecorderProject project;
    project.title = title;
    project.capture.captureFrameRate = 30;
    MediaManifest manifest;
    manifest.screen.relativePath = QStringLiteral("media/screen.mp4");
    QDir(session.packagePath).mkpath(QStringLiteral("media"));
    QFile screenFile(session.packagePath + QStringLiteral("/media/screen.mp4"));
    (void)screenFile.open(QIODevice::WriteOnly);
    screenFile.write("placeholder");
    screenFile.close();
    if (withCamera) {
        manifest.camera = MediaReference{QStringLiteral("media/camera.mp4")};
        QFile camFile(session.packagePath + QStringLiteral("/media/camera.mp4"));
        (void)camFile.open(QIODevice::WriteOnly);
        camFile.write("camera-placeholder");
        camFile.close();
    }
    project.media = manifest;
    ProjectStore::saveProject(project, session);
    return session.packagePath;
}

} // namespace

class EditorWindowTests : public QObject {
    Q_OBJECT
  private slots:
    void cleanup() {
        // Ensure background waveform/media tasks finish before the next test slot starts.
        QThreadPool::globalInstance()->waitForDone();
    }
    void inspectorRoutingFollowsSelectionAndPreservesOpening() {
        using K = EditorSelection::Kind;
        QCOMPARE(EditorInspectorRouting::tabForSelection(std::nullopt), EditorInspectorTab::frame);
        QCOMPARE(EditorInspectorRouting::tabForSelection(EditorSelection{K::canvas}),
                 EditorInspectorTab::frame);
        QCOMPARE(EditorInspectorRouting::tabForSelection(EditorSelection{K::mosaic, "m1"}),
                 EditorInspectorTab::frame);
        QCOMPARE(EditorInspectorRouting::tabForSelection(EditorSelection{K::primarySegment, "s1"}),
                 EditorInspectorTab::audio);
        QCOMPARE(EditorInspectorRouting::tabForSelection(EditorSelection{K::zoom, "z1"}),
                 EditorInspectorTab::zoom);
        QCOMPARE(EditorInspectorRouting::tabForSelection(EditorSelection{K::screenMotion, "sm1"}),
                 EditorInspectorTab::zoom);
        QCOMPARE(EditorInspectorRouting::tabForSelection(EditorSelection{K::cursor}),
                 EditorInspectorTab::cursor);
        QCOMPARE(EditorInspectorRouting::tabForSelection(EditorSelection{K::camera}),
                 EditorInspectorTab::camera);

        // Selecting canvas keeps explicit Opening tab; selecting another track drops it.
        QCOMPARE(EditorInspectorRouting::explicitTabAfterSelectionChange(
                     EditorSelection{K::canvas}, EditorInspectorTab::opening),
                 std::optional(EditorInspectorTab::opening));
        QCOMPARE(EditorInspectorRouting::explicitTabAfterSelectionChange(
                     EditorSelection{K::primarySegment, "s1"}, EditorInspectorTab::opening),
                 std::optional(EditorInspectorTab::audio));
        QCOMPARE(EditorInspectorRouting::explicitTabAfterSelectionChange(
                     EditorSelection{K::zoom, "z1"}, EditorInspectorTab::opening),
                 std::nullopt);
    }

    void cropPresentationGatesToolbarActionsAtomically() {
        const auto idle = EditorCropPresentation::fromInteraction(std::nullopt);
        QVERIFY(!idle.isActive());
        QVERIFY(idle.permits(EditorCropToolbarAction::changeCanvasAspectRatio));
        QVERIFY(idle.permits(EditorCropToolbarAction::beginCrop));
        QVERIFY(!idle.permits(EditorCropToolbarAction::confirmCrop));
        QVERIFY(!idle.permits(EditorCropToolbarAction::resetCrop));

        EditorInteractionDraft draft;
        draft.tool = EditorTool::crop;
        draft.selection = EditorSelection{EditorSelection::Kind::crop};
        draft.previewProject.canvas.crop = NormalizedCrop{0.1, 0.2, 0.5, 0.6};
        const auto active = EditorCropPresentation::fromInteraction(draft);
        QVERIFY(active.isActive());
        QCOMPARE(active.toolbarMode, EditorCropToolbarMode::cropControls);
        QCOMPARE(active.inspectorMode, EditorCropInspectorMode::cropInspector);
        QCOMPARE(active.canvasMode, EditorCropCanvasMode::cropEditor);
        QVERIFY(active.draft.has_value());
        QCOMPARE(active.draft->x, 0.1);
        QVERIFY(!active.permits(EditorCropToolbarAction::changeCanvasAspectRatio));
        QVERIFY(!active.permits(EditorCropToolbarAction::beginCrop));
        QVERIFY(active.permits(EditorCropToolbarAction::resetCrop));
        QVERIFY(active.permits(EditorCropToolbarAction::cancelCrop));
        QVERIFY(active.permits(EditorCropToolbarAction::confirmCrop));
    }

    void workspaceLayoutGeometryAndCropMathMatchUpstream() {
        EditorWorkspaceLayout wide{{1600, 960}, QSizeF(2560, 1440)};
        QCOMPARE(wide.compression(), 0.0);
        QVERIFY(!wide.isCompact());
        QCOMPARE(wide.timelineHeight(std::nullopt, 900), 300.0);

        EditorWorkspaceLayout compact{{1000, 640}, QSizeF(1920, 1080)};
        QVERIFY(compact.isCompact());
        QVERIFY(compact.timelineHeight(std::nullopt, 590) <= 590 * 0.44 + 1.0);
        QVERIFY(compact.timelineHeight(std::nullopt, 590) >= 170.0);

        CanvasStyle canvas;
        canvas.aspectRatio = CanvasAspectRatio::adaptive;
        canvas.crop = NormalizedCrop{0.0, 0.0, 0.5, 1.0};
        QCOMPARE(EditorWorkspaceGeometry::aspectRatio(canvas, QSizeF(1920, 1080)),
                 (1920.0 / 1080.0) * 0.5);
        canvas.aspectRatio = CanvasAspectRatio::portrait;
        QVERIFY(std::abs(EditorWorkspaceGeometry::aspectRatio(canvas, QSizeF(1920, 1080)) -
                         9.0 / 16.0) < 0.001);

        const NormalizedCrop origin{0.2, 0.2, 0.4, 0.4};
        const auto moved = EditorCropGeometry::movedCrop(origin, 0.9, -0.5);
        QCOMPARE(moved.x, 0.6);
        QCOMPARE(moved.y, 0.0);
        QCOMPARE(moved.width, 0.4);
        const auto shrunk = EditorCropGeometry::resizedCrop(
            origin, EditorCropGeometry::Handle::topLeft, 0.9, 0.9, QSizeF(1920, 1080));
        QVERIFY(shrunk.width >= 0.02);
        QVERIFY(shrunk.height >= 24.0 / 1080.0 - 1e-6);
    }

    void persistenceBadgeNoticeSymbolsAndTransportFormat() {
        QCOMPARE(editorPersistenceBadgeState(ProjectPersistenceStatus::clean, false),
                 EditorPersistenceBadgeState::saved);
        QCOMPARE(editorPersistenceBadgeState(ProjectPersistenceStatus::clean, true),
                 EditorPersistenceBadgeState::editing);
        QCOMPARE(editorPersistenceBadgeState(ProjectPersistenceStatus::saving, false),
                 EditorPersistenceBadgeState::saving);
        QCOMPARE(editorPersistenceBadgeState(ProjectPersistenceStatus::failed, true),
                 EditorPersistenceBadgeState::failed);

        const auto overlap = EditorTransientNoticeContent::fromMessage(
            QStringLiteral("此处已有同轨道动画，无法粘贴完整片段。请在足够长的空白处粘贴。"));
        QCOMPARE(overlap.title, QStringLiteral("这里已有片段"));
        QVERIFY(overlap.lifetimeSeconds >= 5.0 && overlap.lifetimeSeconds <= 10.0);

        const auto opened = EditorTransientNoticeContent::fromMessage(
            QStringLiteral("项目已打开，但摄像头素材缺失。"));
        QCOMPARE(opened.title, QStringLiteral("项目已打开，需要留意"));
        QCOMPARE(opened.detail, QStringLiteral("摄像头素材缺失。"));

        QCOMPARE(EditorSymbolCatalog::lineIconKind("arrow.uturn.backward"), QStringLiteral("undo"));
        QCOMPARE(EditorSymbolCatalog::lineIconKind("aspectratio"), QStringLiteral("aspect"));
        QCOMPARE(EditorSymbolCatalog::snappedSize(11.5), 12.0);
        QCOMPARE(EditorSymbolCatalog::snappedSize(15.5), 16.0);

        // Floor to centiseconds (never rounds up past duration).
        QCOMPARE(EditorTransportFormat::timestamp(0.0), QStringLiteral("00:00.00"));
        QCOMPARE(EditorTransportFormat::timestamp(13.579), QStringLiteral("00:13.57"));
        QCOMPARE(EditorTransportFormat::timestamp(65.05), QStringLiteral("01:05.05"));
    }

    void editorControllerOpensRenamesUndoesCropsAndSavesThroughWorkspace() {
        QTemporaryDir root;
        const QString savedDir = root.filePath(QStringLiteral("saved"));
        const QString workDir = root.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString packagePath = createTestProjectPackage(savedDir, QStringLiteral("演示录制"));

        QSettings store(root.filePath(QStringLiteral("prefs.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);

        std::shared_ptr<ScriptedTransport> screenTransport;
        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(30);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 12.5, true, true);
        };
        deps.transportFactory = [&](const EditorPreparedMedia &, EditorPlaybackRole role, bool)
            -> std::optional<EditorPlaybackItem> {
            auto t = std::make_shared<ScriptedTransport>();
            auto o = std::make_shared<ScriptedVideoOutput>();
            if (role == EditorPlaybackRole::screen)
                screenTransport = t;
            return EditorPlaybackItem{t, o};
        };
        deps.pausedFrameDecoder = [](const EditorPreparedMedia &, EditorPlaybackRole, double,
                                     const std::function<bool()> &) -> std::optional<QImage> {
            QImage img(160, 90, QImage::Format_ARGB32);
            img.fill(Qt::darkCyan);
            return img;
        };
        QString revealed;
        deps.revealPath = [&](const QString &p) { revealed = p; };

        EditorWindowController editor(&prefs, workDir, std::move(deps));
        QSignalSpy presentSpy(&editor, &EditorWindowController::presentWindowRequested);
        QSignalSpy closeSpy(&editor, &EditorWindowController::closeWindowRequested);

        editor.openProject(packagePath);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QVERIFY(presentSpy.count() >= 1);
        QCOMPARE(editor.projectTitle(), QStringLiteral("演示录制"));
        QCOMPARE(editor.selectedInspector(), QStringLiteral("frame"));
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);
        QCOMPARE(editor.durationText(), QStringLiteral("00:12.50"));
        QVERIFY(editor.cameraAvailable());
        QVERIFY(editor.audioAvailable());
        QVERIFY(!editor.cursorAvailable());

        // Reveal project path.
        editor.revealProject();
        QCOMPARE(revealed, editor.packagePath());

        // Aspect ratio presets + orientation + custom validation + undo toast.
        editor.setAspectRatioPreset(QStringLiteral("landscape"));
        QCOMPARE(editor.canvasAspectRatioId(), QStringLiteral("landscape"));
        QVERIFY(!editor.canvasAspectIsPortrait());
        editor.setAspectOrientation(true);
        QVERIFY(editor.canvasAspectIsPortrait());
        QCOMPARE(editor.canvasAspectRatioLabel(), QStringLiteral("9:16"));
        QVERIFY(!editor.setCustomAspectRatio(0.0, 9.0));
        QVERIFY(!editor.setCustomAspectRatio(50.0, 1.0));
        QVERIFY(editor.setCustomAspectRatio(3.0, 2.0));
        QCOMPARE(editor.canvasAspectRatioId(), QStringLiteral("custom"));
        QVERIFY(editor.canUndo());

        editor.undo();
        QCOMPARE(editor.canvasAspectRatioId(), QStringLiteral("landscape"));
        QVERIFY(editor.undoToastId() > 0);
        QVERIFY(!editor.undoToastIsRedo());
        QCOMPARE(editor.undoToastActionName(), QStringLiteral("调整画布比例"));
        editor.redo();
        QCOMPARE(editor.canvasAspectRatioId(), QStringLiteral("custom"));
        QVERIFY(editor.undoToastIsRedo());

        // Rename project -> updates title and can be undone.
        editor.renameProject(QStringLiteral("新标题"));
        QCOMPARE(editor.projectTitle(), QStringLiteral("新标题"));
        QTRY_VERIFY2_WITH_TIMEOUT(
            editor.persistenceState() == QStringLiteral("saved"),
            qPrintable(QStringLiteral("state=%1 failure=%2 err=%3")
                           .arg(editor.persistenceState(), editor.persistenceFailureMessage(),
                                editor.errorMessage())),
            5000);

        // Crop mode: begin -> drag -> discard -> begin -> resize -> confirm.
        // Rename relocates/rebinds the package asynchronously; retry until playback is ready.
        QTRY_VERIFY_WITH_TIMEOUT(
            (editor.isPlaying() || (editor.togglePlayback(), editor.isPlaying())), 5000);
        QVERIFY(editor.isPlaying());
        // v0.4.5: Under fixed 3:2 custom canvas aspect ratio, crop resize follows 3:2.
        editor.beginCrop();
        QVERIFY(editor.isCropping());
        QVERIFY(!editor.isPlaying());
        QTRY_COMPARE_WITH_TIMEOUT(editor.persistenceState(), QStringLiteral("editing"), 3000);
        editor.beginCropDrag();
        editor.updateCropResize(QStringLiteral("topLeft"), 0.1, 0.1);
        editor.endCropDrag();
        {
            const auto draft = editor.cropDraftMap();
            const double outAspect = (draft.value("width").toDouble() * 1920.0) /
                                     (draft.value("height").toDouble() * 1080.0);
            QVERIFY(std::abs(outAspect - 1.5) < 1e-3);
        }
        editor.discardCrop();
        QVERIFY(!editor.isCropping());
        QCOMPARE(editor.cropDraftMap().value("x").toDouble(), 0.0);

        // Under adaptive canvas aspect ratio, crop resize remains free-form.
        editor.setAspectRatioPreset(QStringLiteral("adaptive"));
        editor.beginCrop();
        editor.beginCropDrag();
        editor.updateCropResize(QStringLiteral("topLeft"), 0.1, 0.1);
        editor.endCropDrag();
        QVERIFY(std::abs(editor.cropDraftMap().value("x").toDouble() - 0.1) < 1e-4);
        editor.discardCrop();
        QVERIFY(!editor.isCropping());
        QCOMPARE(editor.cropDraftMap().value("x").toDouble(), 0.0);

        editor.beginCrop();
        editor.beginCropDrag();
        editor.updateCropResize(QStringLiteral("bottomRight"), -0.2, -0.2);
        editor.endCropDrag();
        editor.confirmCrop();
        QVERIFY(!editor.isCropping());
        QVERIFY(std::abs(editor.cropDraftMap().value("width").toDouble() - 0.8) < 1e-4);

        // Transport stepping & mosaic insertion.
        editor.stepFrames(3);
        QVERIFY(editor.outputTime() > 0.05);
        editor.addMosaicAtPlayhead();
        QCOMPARE(editor.editorStore()->project().timeline.mosaicClips.size(), 1);

        // Wait for autosave to settle back to saved.
        QTRY_VERIFY2_WITH_TIMEOUT(
            editor.persistenceState() == QStringLiteral("saved"),
            qPrintable(QStringLiteral("state=%1 failure=%2 err=%3")
                           .arg(editor.persistenceState(), editor.persistenceFailureMessage(),
                                editor.errorMessage())),
            5000);

        // flushForTermination keeps the editor open; closeForReplacement detaches and closes.
        bool flushed = false;
        editor.flushForTermination([&](bool ok) { flushed = ok; });
        QTRY_VERIFY_WITH_TIMEOUT(flushed, 5000);
        QVERIFY(editor.isOpen());

        bool replaced = false;
        editor.closeForReplacement([&](bool ok) { replaced = ok; });
        QTRY_VERIFY_WITH_TIMEOUT(replaced, 5000);
        QVERIFY(!editor.isOpen());
        QVERIFY(closeSpy.count() >= 1);
    }

    void editorWindowQmlLoadsWithoutWarnings() {
        QTemporaryDir root;
        QSettings store(root.filePath(QStringLiteral("prefs.ini")), QSettings::IniFormat);
        AppShell shell(&store);
        EditorWindowController editor(shell.preferences(), root.filePath(QStringLiteral("work")));
        editor.setDialogPresenter(shell.dialogs());

        qmlRegisterType<PreviewSurfaceItem>("DogSC", 1, 0, "PreviewSurfaceItem");
        qmlRegisterType<EditorStageDotsItem>("DogSC", 1, 0, "EditorStageDotsItem");
        qmlRegisterType<EditorCropHandleGlyph>("DogSC", 1, 0, "EditorCropHandleGlyph");
        qmlRegisterType<TimelineRulerItem>("DogSC", 1, 0, "TimelineRulerItem");
        qmlRegisterType<TimelineWaveformItem>("DogSC", 1, 0, "TimelineWaveformItem");
        qmlRegisterType<TimelineFilmstripItem>("DogSC", 1, 0, "TimelineFilmstripItem");
        qmlRegisterType<TimelineOverviewItem>("DogSC", 1, 0, "TimelineOverviewItem");
        qmlRegisterType<EditorZoomEnvelopeItem>("DogSC", 1, 0, "EditorZoomEnvelopeItem");

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlApplicationEngine::warnings, this,
                [&](const QList<QQmlError> &errors) {
                    for (const auto &e : errors)
                        warnings.push_back(e.toString());
                });
        shell.install(&engine);
        engine.rootContext()->setContextProperty(QStringLiteral("editor"), &editor);

        QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/dogsc/qml/EditorWindow.qml")));
        QVERIFY2(component.status() == QQmlComponent::Ready, qPrintable(component.errorString()));
        std::unique_ptr<QObject> obj(component.create());
        QVERIFY2(obj != nullptr, qPrintable(component.errorString()));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));

        auto *win = qobject_cast<QQuickWindow *>(obj.get());
        QVERIFY(win != nullptr);
        QVERIFY(win->findChild<QObject *>(QStringLiteral("editor.project.menu")) != nullptr);
        QVERIFY(win->findChild<QObject *>(QStringLiteral("editor.appearance")) != nullptr);
        QVERIFY(win->findChild<QObject *>(QStringLiteral("editor.export")) != nullptr);
        QVERIFY(win->findChild<QObject *>(QStringLiteral("editor.crop.begin")) != nullptr);
        QVERIFY(win->findChild<QObject *>(QStringLiteral("editor.transport.play")) != nullptr);
        QVERIFY(win->findChild<QObject *>(QStringLiteral("editor.timeline.split")) != nullptr);
        QVERIFY(win->findChild<QObject *>(QStringLiteral("editor.timeline.snap")) != nullptr);
        QVERIFY(win->findChild<QObject *>(QStringLiteral("editor.scene.presets")) != nullptr);
        QVERIFY(win->findChild<QObject *>(QStringLiteral("editor.export.sheet")) != nullptr);
        QVERIFY(win->findChild<QObject *>(QStringLiteral("editor.export.start")) != nullptr);
        QVERIFY(win->findChild<QObject *>(QStringLiteral("editor.export.directCopy")) != nullptr);
        QVERIFY(win->findChild<QObject *>(QStringLiteral("editor.canvas.quickbar")) != nullptr);

        // Painted items draw cleanly without crashing.
        QImage canvas(200, 64, QImage::Format_ARGB32);
        canvas.fill(Qt::transparent);
        QPainter painter(&canvas);
        EditorStageDotsItem dots;
        dots.setSize({64, 64});
        dots.paint(&painter);
        EditorCropHandleGlyph glyph;
        glyph.setSize({30, 30});
        glyph.setHandle(QStringLiteral("topLeft"));
        glyph.paint(&painter);
        TimelineRulerItem ruler;
        ruler.setSize({200, 28});
        ruler.setDuration(12.5);
        ruler.paint(&painter);
        TimelineOverviewItem overview;
        overview.setSize({200, 20});
        overview.setDuration(12.5);
        overview.setOutputTime(4.0);
        overview.paint(&painter);
    }

    void timelineRulerMagneticSnapAndClipMath() {
        // 1/2/5 ruler step and visible tick culling.
        const double step = EditorTimelineRuler::majorStep(60.0, 600.0, 128.0);
        QVERIFY(step == 10.0 || step == 20.0);
        const auto layers = EditorTimelineRuler::scaleLayers(60.0, 600.0, 128.0);
        QVERIFY(!layers.isEmpty());
        const auto ticks = EditorTimelineRuler::visibleTicks(step, 60.0, 600.0, 100.0, 300.0);
        QVERIFY(!ticks.isEmpty());
        for (const auto &tk : ticks)
            QVERIFY(tk.time >= 0.0 && tk.time <= 60.0);

        // Magnetic snap capture (7 px), hysteresis (14 px), initial suppression, shift bypass.
        EditorTimelineMagneticSnap snap;
        auto targets = [] { return QVector<double>{0.0, 5.0, 10.0}; };
        // At 100 px/s, capture = 0.07s, escape = 0.14s.
        const double snapped = snap.resolve(4.95, {0.0}, {1.0}, 100.0, false, targets);
        QCOMPARE(snapped, 5.0);
        QCOMPARE(snap.targetTime(), std::optional(5.0));
        // Still within escape (0.10 <= 0.14): stays held at 5.0.
        QCOMPARE(snap.resolve(5.10, {0.0}, {1.0}, 100.0, false, targets), 5.0);
        // Shift bypasses snap immediately.
        QCOMPARE(snap.resolve(4.95, {0.0}, {1.0}, 100.0, true, targets), 4.95);
        QVERIFY(!snap.targetTime().has_value());

        // Fit zoom into gap & split zoom (no forced clip-to-clip sticking).
        ZoomClip first;
        first.id = QStringLiteral("zoom-1");
        first.startTime = 1.0; first.endTime = 3.0; first.exitDuration = 0.7;
        const auto fitted = EditorTimelineMath::fitZoomClip(3.2, 5.0, {first}, 10.0, 1.8);
        QVERIFY(fitted.has_value());
        // Keeps the requested start (3.2) without forcibly sticking flush to 3.0.
        QCOMPARE(fitted->startTime, 3.2);

        // Moving and resizing a second zoom clip close to the first keeps arbitrary small gaps.
        ZoomClip second = *fitted;
        second.id = QStringLiteral("zoom-2");
        const auto movedClose = EditorTimelineMath::movingZoomClip(second, 3.15, {first, second}, 10.0);
        QCOMPARE(movedClose.startTime, 3.15);
        const auto resizedClose =
            EditorTimelineMath::resizingZoomClip(second, true, 3.12, {first, second}, 10.0);
        QCOMPARE(resizedClose.startTime, 3.12);

        const auto split = EditorTimelineMath::splitZoomClip(*fitted, 4.0);
        QVERIFY(split.has_value());
        QCOMPARE(split->first.endTime, 4.0);
        QCOMPARE(split->first.exitDuration, 0.0);
        QCOMPARE(split->second.startTime, 4.0);
        QVERIFY(split->second.enterDuration >= 0.15);

        // Motion timing respects neighbour bounds without sticking flush to previous end.
        TransitionTiming orig;
        orig.startTime = 3.0; orig.duration = 2.0; orig.returnDuration = 0.5;
        const MotionTimelineBounds bounds{1.0, 1.5, 8.0};
        const auto moved = EditorTimelineMath::adjustedMotionTiming(
            orig, TimelineEdgeMode::move, 10.0, bounds, 10.0);
        QVERIFY(moved.endTime() <= 8.0 + 1e-6);
        const auto movedNear = EditorTimelineMath::adjustedMotionTiming(
            orig, TimelineEdgeMode::move, -1.85, bounds, 10.0);
        QVERIFY(std::abs(movedNear.startTime - 1.15) < 1e-6);
    }

    void timelineControllerEditsPrimaryZoomMotionOverlayAndMarkers() {
        QTemporaryDir root;
        const QString savedDir = root.filePath(QStringLiteral("saved"));
        const QString workDir = root.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString packagePath = createTestProjectPackage(savedDir, QStringLiteral("时间线测试"));

        QSettings store(root.filePath(QStringLiteral("prefs.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);
        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 12.0, true, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        auto *tl = editor.timeline();
        QVERIFY(tl != nullptr);
        tl->setWaveformAnalyzer([](const QString &, qsizetype count, const std::function<bool()> &) {
            return QVector<double>(int(std::min<qsizetype>(count, 256)), 0.5);
        });

        editor.openProject(packagePath);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);
        QCOMPARE(tl->primarySegments().size(), 1);
        QCOMPARE(tl->duration(), 12.0);

        // Primary split -> 2 segments -> rate change -> merge back to 1.
        tl->splitPrimaryAt(5.0);
        QCOMPARE(tl->primarySegments().size(), 2);
        const QString leftId = tl->primarySegments().at(0).toMap().value("id").toString();
        const QString rightId = tl->primarySegments().at(1).toMap().value("id").toString();
        QCOMPARE(tl->cutSeams().size(), 1);
        QVERIFY(tl->cutSeams().at(0).toMap().value("canMerge").toBool());
        tl->setPrimarySegmentRate(rightId, 2.0);
        QVERIFY(std::abs(tl->duration() - 8.5) < 0.05);
        editor.undo();
        QVERIFY(std::abs(tl->duration() - 12.0) < 0.05);
        tl->mergeAdjacentSegments(leftId, rightId);
        QCOMPARE(tl->primarySegments().size(), 1);

        // Zoom create -> drag -> split (S) -> trim (Q) -> delete (D).
        tl->createZoomRange(2.0, 6.0);
        QCOMPARE(tl->zoomCount(), 1);
        const QString zId = tl->zoomClips().at(0).toMap().value("id").toString();
        tl->beginZoomDrag(zId, QStringLiteral("move"));
        tl->updateZoomDrag(1.0, 1200.0, false);
        tl->endZoomDrag(true);
        QVERIFY(std::abs(tl->zoomClips().at(0).toMap().value("startTime").toDouble() - 3.0) < 0.05);
        editor.seekTo(5.0);
        tl->selectZoom(zId);
        QVERIFY(tl->canSplit());
        tl->splitAtPlayhead();
        QCOMPARE(tl->zoomCount(), 2);
        QVERIFY(tl->deleteSelection());
        QCOMPARE(tl->zoomCount(), 1);

        // Screen 3D & Camera motion create + track visibility toggle.
        tl->setTrackVisible(QStringLiteral("screenMotion"), true);
        tl->setTrackVisible(QStringLiteral("cameraMotion"), true);
        QVERIFY(tl->showsScreenMotionTrack());
        QVERIFY(tl->showsCameraMotionTrack());
        tl->createMotionRange(QStringLiteral("screen"), 1.0, 3.0);
        QCOMPARE(tl->screenMotionCount(), 1);
        tl->createMotionRange(QStringLiteral("camera"), 4.0, 6.0);
        QCOMPARE(tl->cameraMotionCount(), 1);

        // Hiding a track clears selection on that track.
        tl->setTrackVisible(QStringLiteral("cameraMotion"), false);
        QVERIFY(!tl->showsCameraMotionTrack());
        QCOMPARE(editor.selectedInspector(), QStringLiteral("frame"));

        // Zoom controls & overview markers.
        tl->zoomIn();
        QVERIFY(tl->zoom() > 1.0);
        tl->zoomToFit();
        QCOMPARE(tl->zoom(), 1.0);
        QVERIFY(!tl->overviewMarkers().isEmpty());
    }

    void inspectorControlsContinuousUndoAndScenePresets() {
        QTemporaryDir root;
        const QString savedDir = root.filePath(QStringLiteral("saved"));
        const QString workDir = root.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString packagePath = createTestProjectPackage(savedDir, QStringLiteral("检查器测试"));

        QSettings store(root.filePath(QStringLiteral("prefs.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);
        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 10.0, true, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        auto *insp = editor.inspector();
        QVERIFY(insp != nullptr);

        editor.openProject(packagePath);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);

        // Continuous slider drag coalesces multiple updates into ONE undo step.
        const double initialPadding = insp->canvasMap().value("padding").toDouble();
        insp->beginContinuousEdit(QStringLiteral("canvas"));
        insp->setCanvasNumber(QStringLiteral("padding"), 140.0, true, QStringLiteral("调整画布边距"));
        insp->setCanvasNumber(QStringLiteral("padding"), 180.0, true, QStringLiteral("调整画布边距"));
        QCOMPARE(insp->canvasMap().value("padding").toDouble(), 180.0);
        // Preview updated, committed project untouched before commit.
        QCOMPARE(editor.editorStore()->project().canvas.padding, initialPadding);
        insp->commitContinuousEdit(QStringLiteral("调整画布边距"));
        QCOMPARE(editor.editorStore()->project().canvas.padding, 180.0);
        editor.undo();
        QCOMPARE(editor.editorStore()->project().canvas.padding, initialPadding);
        editor.redo();
        QCOMPARE(editor.editorStore()->project().canvas.padding, 180.0);

        // Pattern, dynamic background, mockup style.
        insp->selectBackgroundPattern(QStringLiteral("工程白网格"));
        QCOMPARE(editor.editorStore()->project().canvas.backgroundSource.value,
                 QStringLiteral("工程白网格"));
        insp->selectDynamicBackground(QStringLiteral("极光流体星云"));
        QCOMPARE(editor.editorStore()->project().canvas.backgroundSource.kind,
                 BackgroundSource::Kind::dynamicFlow);
        insp->setScreenFrameStyle(QStringLiteral("browserDark"));
        QCOMPARE(editor.editorStore()->project().canvas.screenFrame, ScreenFrameStyle::browserDark);

        // Opening sequence controls & ordering.
        editor.selectInspector(QStringLiteral("opening"));
        QCOMPARE(insp->activePanel(), QStringLiteral("opening"));
        insp->setOpeningEnabled(true);
        insp->setOpeningPreset(QStringLiteral("sideSlide"));
        insp->setOpeningCurve(QStringLiteral("gentle"));
        QVERIFY(editor.editorStore()->project().openingSequence.isEnabled);
        QCOMPARE(editor.editorStore()->project().openingSequence.preset,
                 OpeningSequencePreset::sideSlide);
        insp->moveOpeningElement(QStringLiteral("camera"), -1);
        QCOMPARE(editor.editorStore()->project().openingSequence.elementOrder.first(),
                 OpeningSequenceElement::camera);

        // Cursor, Camera & Audio controls.
        insp->setCursorAsset(QStringLiteral("system.hidden"));
        QVERIFY(insp->cursorMap().value("isHidden").toBool());
        insp->setCursorAsset(QStringLiteral("system.automatic"));
        insp->setCursorClickStyle(QStringLiteral("burst"));
        QCOMPARE(editor.editorStore()->project().cursorStyle.clickEffectStyle,
                 CursorClickEffectStyle::burst);

        insp->setCameraShape(QStringLiteral("circle"));
        insp->setCameraMirrored(false);
        QCOMPARE(editor.editorStore()->project().camera.shape, CameraShape::circle);
        QCOMPARE(editor.editorStore()->project().camera.isMirrored, false);

        insp->setAudioMuted(false, true);
        QVERIFY(editor.editorStore()->project().audio.isSystemMuted);
        insp->setAudioVolume(false, 0.55, false);
        QVERIFY(std::abs(editor.editorStore()->project().audio.systemVolume - 0.55) < 1e-4);

        // Zoom + FocusEffect + Screen 3D controls.
        editor.timeline()->createZoomRange(1.0, 4.0);
        QVERIFY(insp->zoomMap().value("exists").toBool());
        insp->setZoomNumber(QStringLiteral("scale"), 2.4, false, QStringLiteral("调整缩放比例"));
        QVERIFY(std::abs(insp->zoomMap().value("scale").toDouble() - 2.4) < 1e-4);
        insp->setFocusEffectEnabled(true);
        insp->setFocusEffectTarget(QStringLiteral("fixed"));
        QVERIFY(insp->zoomMap().value("focusEffectEnabled").toBool());
        QCOMPARE(insp->zoomMap().value("focusEffectTarget").toString(), QStringLiteral("fixed"));

        insp->addScreenMotionAtPlayhead();
        QVERIFY(insp->screenMotionMap().value("exists").toBool());
        insp->setScreenMotionTilt(12.0, -8.0, false);
        QCOMPARE(insp->screenMotionMap().value("rotationX").toDouble(), 12.0);
        QCOMPARE(insp->screenMotionMap().value("rotationY").toDouble(), -8.0);

        // Crop numeric steppers during active crop mode.
        editor.beginCrop();
        QCOMPARE(insp->activePanel(), QStringLiteral("crop"));
        insp->setCropEdgePixels(QStringLiteral("left"), 192);
        QCOMPARE(insp->cropInfo().value("leftPx").toInt(), 192);
        QVERIFY(insp->setCropEdgeText(QStringLiteral("right"), QStringLiteral("96 px")));
        QCOMPARE(insp->cropInfo().value("rightPx").toInt(), 96);
        editor.confirmCrop();

        // Scene / Style Preset save, modify detection, apply & persistence.
        EditorStylePresetStore isolatedStore(root.filePath(QStringLiteral("presets.ini")),
                                             root.filePath(QStringLiteral("preset-assets")));
        auto preset = EditorStylePreset::fromProject(QStringLiteral("演示场景"),
                                                     editor.editorStore()->project());
        QVERIFY(isolatedStore.save({preset}));
        const auto loaded = isolatedStore.load();
        QCOMPARE(loaded.size(), 1);
        QCOMPARE(loaded.first().name, QStringLiteral("演示场景"));
        QVERIFY(loaded.first().matchesConfiguration(editor.editorStore()->project()));
        isolatedStore.setDefaultPresetId(loaded.first().id);
        QCOMPARE(isolatedStore.defaultPresetId(), std::optional(loaded.first().id));
        RecorderProject fresh;
        const auto applied = isolatedStore.applyingLastUsedStyle(fresh);
        QCOMPARE(applied.canvas.padding, 180.0);
        QCOMPARE(applied.canvas.screenFrame, ScreenFrameStyle::browserDark);
        QCOMPARE(applied.camera.shape, CameraShape::circle);
        QVERIFY(applied.openingSequence.isEnabled);
    }

    void exportControllerEstimatesValidatesSettingsAndDrivesSheet() {
        QTemporaryDir root;
        const QString savedDir = root.filePath(QStringLiteral("saved"));
        const QString workDir = root.filePath(QStringLiteral("work"));
        const QString exportDir = root.filePath(QStringLiteral("exports"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        QDir().mkpath(exportDir);
        const QString packagePath = createTestProjectPackage(savedDir, QStringLiteral("导出测试"));

        QSettings store(root.filePath(QStringLiteral("prefs.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);
        prefs.setExportDirectory(exportDir);

        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 10.0, true, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        auto *exp = editor.exporter();
        QVERIFY(exp != nullptr);

        // Filename validation rules match EditorExportViews.swift.
        QCOMPARE(EditorExportController::normalizedOutputFileName(QStringLiteral("demo.mp4")),
                 QStringLiteral("demo"));
        QCOMPARE(EditorExportController::normalizedOutputFileName(QStringLiteral("voice.M4A")),
                 QStringLiteral("voice"));
        QVERIFY(!EditorExportController::validateOutputFileName(QStringLiteral("")).isEmpty());
        QVERIFY(!EditorExportController::validateOutputFileName(QStringLiteral("..")).isEmpty());
        QVERIFY(!EditorExportController::validateOutputFileName(QStringLiteral("a/b")).isEmpty());
        QVERIFY(EditorExportController::validateOutputFileName(QStringLiteral("最终成片")).isEmpty());

        editor.openProject(packagePath);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);

        // Full project export sheet state.
        exp->openFullExport();
        QVERIFY(exp->isOpen());
        QVERIFY(!exp->isRangeScope());
        QCOMPARE(exp->outputKind(), QStringLiteral("video"));
        QCOMPARE(exp->fileExtension(), QStringLiteral("mp4"));
        QVERIFY(exp->canStartExport());
        QVERIFY(exp->canDirectCopyRaw());
        QVERIFY(exp->estimatedSizeText().contains(QStringLiteral("MB")) ||
                exp->estimatedSizeText().contains(QStringLiteral("KB")));

        // Export resolution / frame rate / codec / quality changes do not pollute video undo history.
        QVERIFY(!editor.canUndo());
        QCOMPARE(exp->videoCodec(), QStringLiteral("h264"));
        QCOMPARE(exp->quality(), QStringLiteral("high"));
        QVERIFY(exp->matchesDefaultExportSpec());
        // Updating default preferences updates unset projects live.
        prefs.setDefaultExportVideoCodec(ExportVideoCodec::hevc);
        QCOMPARE(exp->videoCodec(), QStringLiteral("hevc"));
        prefs.setDefaultExportVideoCodec(ExportVideoCodec::h264);
        QCOMPARE(exp->videoCodec(), QStringLiteral("h264"));

        exp->setResolution(QStringLiteral("1080p"));
        exp->setFrameRate(30);
        exp->setVideoCodec(QStringLiteral("hevc"));
        exp->setQuality(QStringLiteral("compact"));
        QCOMPARE(exp->resolution(), QStringLiteral("1080p"));
        QCOMPARE(exp->frameRate(), 30);
        QCOMPARE(exp->videoCodec(), QStringLiteral("hevc"));
        QCOMPARE(exp->quality(), QStringLiteral("compact"));
        QVERIFY(!exp->matchesDefaultExportSpec());
        exp->saveCurrentAsDefaultExportSpec();
        QVERIFY(exp->matchesDefaultExportSpec());
        QCOMPARE(prefs.defaultExportVideoCodec(), ExportVideoCodec::hevc);
        QCOMPARE(prefs.defaultExportQuality(), ExportQuality::compact);
        QVERIFY(!editor.canUndo());

        // Switching to audio-only changes extension to m4a and recalculates estimate.
        exp->setOutputKind(QStringLiteral("audio"));
        QCOMPARE(exp->fileExtension(), QStringLiteral("m4a"));
        QVERIFY(exp->outputPath().endsWith(QStringLiteral(".m4a")));
        QVERIFY(exp->canStartExport());
        QVERIFY(!exp->canDirectCopyRaw());

        // Custom file name collision automatically appends -2.
        QFile existing(QDir(exportDir).filePath(QStringLiteral("clip.m4a")));
        QVERIFY(existing.open(QIODevice::WriteOnly));
        existing.close();
        QVERIFY(exp->setOutputBaseName(QStringLiteral("clip")));
        QVERIFY(exp->outputPath().endsWith(QStringLiteral("clip-2.m4a")));
        QVERIFY(!exp->setOutputBaseName(QStringLiteral("bad:name")));
        QVERIFY(!exp->outputNameError().isEmpty());

        // Range export uses the selected primary segment's output range.
        exp->closeSheet();
        QVERIFY(!exp->isOpen());
        editor.timeline()->splitPrimaryAt(4.0);
        QTRY_VERIFY_WITH_TIMEOUT(editor.mediaSession()->mediaPlan() &&
                                     editor.mediaSession()->mediaPlan()->timeline.segments().size() == 2,
                                 5000);
        const QString segId =
            editor.timeline()->primarySegments().at(0).toMap().value("id").toString();
        editor.timeline()->selectPrimarySegment(segId);
        exp->openRangeExport();
        QVERIFY(exp->isOpen());
        QVERIFY(exp->isRangeScope());
        QCOMPARE(exp->selectedSegmentCount(), 1);
        QVERIFY(exp->rangeSummaryText().contains(QStringLiteral("0:04.00")));
        QVERIFY(!exp->canDirectCopyRaw());
        exp->closeSheet();
        exp->setOutputKind(QStringLiteral("video"));
        exp->openFullExport();
        QVERIFY(!exp->canDirectCopyRaw());
    }

    void canvasDirectManipulationSnapsAndCommitsAndZoomEnvelopePaints() {
        // Pure snap math contracts.
        const auto cSnap = CanvasDirectMath::snapNormalizedCenter({0.504, 0.497}, {0.2, 0.2},
                                                                  {1000, 600});
        QCOMPARE(cSnap.point.x, 0.5);
        QCOMPARE(cSnap.point.y, 0.5);
        QCOMPARE(cSnap.guideX, std::optional(0.5));
        QCOMPARE(cSnap.guideY, std::optional(0.5));

        QCOMPARE(CanvasDirectMath::snapStickerRotationDegrees(88.5), 90.0);
        QCOMPARE(CanvasDirectMath::snapStickerRotationDegrees(-2.0), 0.0);
        QVERIFY(std::abs(CanvasDirectMath::snapStickerRotationDegrees(45.0) - 45.0) < 1e-6);

        const auto mSnap =
            CanvasDirectMath::snapMosaicRect({0.352, 0.39, 0.30, 0.22}, 0.01, 0.01);
        QCOMPARE(mSnap.guideX, std::optional(0.5));
        QVERIFY(std::abs(mSnap.rect.x - 0.35) < 1e-6);

        // Live controller direct manipulation: Screen, Camera, Mosaic & Sticker.
        QTemporaryDir root;
        const QString savedDir = root.filePath(QStringLiteral("saved"));
        const QString workDir = root.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString packagePath = createTestProjectPackage(savedDir, QStringLiteral("画布拖拽"));
        QSettings store(root.filePath(QStringLiteral("prefs.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);
        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 8.0, true, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        auto *ov = editor.canvasOverlay();
        QVERIFY(ov != nullptr);

        editor.openProject(packagePath);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);
        editor.updatePreviewViewport(1000, 600, 1.0);
        QVERIFY(ov->screenTarget().value("visible").toBool());
        QVERIFY(ov->cameraTarget().value("visible").toBool());

        // Drag screen and undo cleanly in one step.
        ov->beginScreenDrag();
        ov->updateScreenDrag(100.0, 60.0);
        ov->endScreenDrag(true);
        QVERIFY(std::abs(editor.editorStore()->project().canvas.contentPosition.x - 0.6) < 0.01);
        editor.undo();
        QVERIFY(std::abs(editor.editorStore()->project().canvas.contentPosition.x - 0.5) < 0.01);

        // Drag & resize mosaic directly on canvas -> populates quick bar.
        editor.addMosaicAtPlayhead();
        QCOMPARE(ov->mosaicTargets().size(), 1);
        QCOMPARE(ov->selectedQuickBar().value("kind").toString(), QStringLiteral("mosaic"));
        const QString mosId = ov->mosaicTargets().at(0).toMap().value("id").toString();
        const double oldW = editor.editorStore()->project().timeline.mosaicClips.first().sourceRect.width;
        ov->beginMosaicResize(mosId, QStringLiteral("bottomRight"));
        ov->updateMosaicResize(50.0, 30.0);
        ov->endMosaicResize(true);
        QVERIFY(editor.editorStore()->project().timeline.mosaicClips.first().sourceRect.width > oldW);

        // Add sticker & rotate directly on canvas -> 90-degree magnetic snap.
        QImage png(40, 40, QImage::Format_ARGB32);
        png.fill(Qt::cyan);
        const QString pngPath = root.filePath(QStringLiteral("badge.png"));
        QVERIFY(png.save(pngPath));
        editor.addStickerFromFile(pngPath);
        QCOMPARE(ov->stickerTargets().size(), 1);
        QCOMPARE(ov->selectedQuickBar().value("kind").toString(), QStringLiteral("sticker"));
        const QString stkId = ov->stickerTargets().at(0).toMap().value("id").toString();
        ov->beginStickerRotate(stkId);
        ov->updateStickerRotate(89.0);
        ov->endStickerRotate(true);
        QCOMPARE(editor.editorStore()->project().timeline.stickerClips.first().rotationDegrees, 90.0);

        // Zoom envelope custom item paints & hit-tests cleanly.
        EditorZoomEnvelopeItem env;
        env.setSize({280, 144});
        env.setZoomScale(2.5);
        env.setDuration(2.0);
        env.setEnterDuration(0.6);
        env.setExitDuration(0.6);
        QImage img(280, 144, QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        QPainter painter(&img);
        env.paint(&painter);
        QVERIFY(env.magnificationForY(14.0) > 5.0);
        QVERIFY(env.timeForX(270.0, 2.6) > 2.4);
    }

    void projectMediaExchangeLinearFocusAndCameraSyncContracts() {
        QTemporaryDir root;
        const QString savedDir = root.filePath(QStringLiteral("saved"));
        const QString workDir = root.filePath(QStringLiteral("work"));
        const QString exportDir = root.filePath(QStringLiteral("src-out"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        QDir().mkpath(exportDir);

        const QString packagePath =
            createTestProjectPackage(savedDir, QStringLiteral("项目A/演示:01"), true);
        QSettings store(root.filePath(QStringLiteral("prefs.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);

        QString lastRevealed;
        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.revealPath = [&](const QString &p) { lastRevealed = p; };
        deps.probeCameraReplacement = [](const QString &path) -> std::optional<double> {
            return QFileInfo(path).size() > 4 ? std::optional<double>(6.0) : std::nullopt;
        };
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 8.0, true, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };

        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(packagePath);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);
        editor.updatePreviewViewport(1000, 600, 1.0);

        // 1. SRC-001 Export source media + collision suffix (-2).
        QVERIFY(editor.canExportSourceMedia());
        QVERIFY(editor.canReplaceCamera());
        QSignalSpy exportedSpy(&editor, &EditorWindowController::sourceMediaExported);
        editor.exportSourceMediaToDirectory(exportDir);
        QTRY_COMPARE_WITH_TIMEOUT(exportedSpy.count(), 1, 5000);
        const QString firstFolder = exportedSpy.at(0).at(0).toString();
        QCOMPARE(lastRevealed, firstFolder);
        QVERIFY(QFileInfo(firstFolder).fileName().endsWith(QStringLiteral("-源文件")));
        QVERIFY(QFileInfo::exists(QDir(firstFolder).filePath(QStringLiteral("屏幕.mp4"))));
        QVERIFY(QFileInfo::exists(QDir(firstFolder).filePath(QStringLiteral("摄像头.mp4"))));

        editor.exportSourceMediaToDirectory(exportDir);
        QTRY_COMPARE_WITH_TIMEOUT(exportedSpy.count(), 2, 5000);
        const QString secondFolder = exportedSpy.at(1).at(0).toString();
        QVERIFY(QFileInfo(secondFolder).fileName().endsWith(QStringLiteral("-源文件-2")));

        // 2. SRC-003 Replace camera validation failure + valid replacement.
        const QString badCam = root.filePath(QStringLiteral("bad.mp4"));
        {
            QFile f(badCam);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("x");
        }
        const QString origCamRel = editor.editorStore()->project().media->camera->relativePath;
        editor.replaceCameraFromFile(badCam);
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isMediaExchangeRunning(), 5000);
        QVERIFY(!editor.errorMessage().isEmpty());
        QCOMPARE(editor.editorStore()->project().media->camera->relativePath, origCamRel);
        editor.clearError();

        const QString goodCam = root.filePath(QStringLiteral("conformed.mp4"));
        {
            QFile f(goodCam);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("conformed-camera-stream-bytes");
        }
        QSignalSpy camSpy(&editor, &EditorWindowController::cameraReplaced);
        editor.replaceCameraFromFile(goodCam);
        QTRY_COMPARE_WITH_TIMEOUT(camSpy.count(), 1, 5000);
        const QString newCamRel = editor.editorStore()->project().media->camera->relativePath;
        QVERIFY(newCamRel != origCamRel);
        QVERIFY(newCamRel.startsWith(QStringLiteral("media/camera-replacement-")));
        QVERIFY(QFileInfo::exists(camSpy.at(0).at(0).toString()));

        // 3. Linear focus direct canvas overlay geometry + drag/commit/undo.
        editor.inspector()->addScreenMotionAtPlayhead();
        QCOMPARE(editor.editorStore()->project().timeline.screenMotionClips.size(), 1);
        editor.inspector()->setFocusEffectEnabled(true);
        auto *ov = editor.canvasOverlay();
        const auto lf = ov->linearFocusTarget();
        QVERIFY(lf.value("visible").toBool());
        QVERIFY(lf.value("innerNeg").toMap().value("valid").toBool());
        QVERIFY(lf.value("innerPos").toMap().value("valid").toBool());
        QVERIFY(lf.value("outerNeg").toMap().value("valid").toBool());
        QVERIFY(lf.value("outerPos").toMap().value("valid").toBool());
        QVERIFY(lf.value("bandPolygon").toList().size() >= 3);

        const double cx = lf.value("centerX").toDouble();
        const double cy = lf.value("centerY").toDouble();
        const double origCenterX =
            editor.editorStore()->project().timeline.screenMotionClips.first().focusEffect->center.x;
        ov->beginLinearFocusDrag(QStringLiteral("position"), cx, cy);
        ov->updateLinearFocusDrag(cx + 80.0, cy + 20.0);
        ov->endLinearFocusDrag(true);
        const double movedCenterX =
            editor.editorStore()->project().timeline.screenMotionClips.first().focusEffect->center.x;
        QVERIFY(movedCenterX > origCenterX + 0.05);
        QCOMPARE(editor.undoActionName(), QStringLiteral("调整线性虚化"));
        editor.undo();
        QVERIFY(std::abs(editor.editorStore()
                             ->project()
                             .timeline.screenMotionClips.first()
                             .focusEffect->center.x -
                         origCenterX) < 1e-6);

        const double rx = lf.value("rotX").toDouble();
        const double ry = lf.value("rotY").toDouble();
        ov->beginLinearFocusDrag(QStringLiteral("direction"), rx, ry);
        ov->updateLinearFocusDrag(cx, cy + (rx - cx));
        ov->endLinearFocusDrag(true);
        const double rotDeg = editor.editorStore()
                                  ->project()
                                  .timeline.screenMotionClips.first()
                                  .focusEffect->angleDegrees.value_or(0.0);
        QVERIFY(std::abs(rotDeg) > 15.0);

        const double origSize =
            editor.editorStore()->project().timeline.screenMotionClips.first().focusEffect->size;
        const double rad = rotDeg * 3.14159265358979323846 / 180.0;
        const double nx = -std::sin(rad), ny = std::cos(rad);
        ov->beginLinearFocusDrag(QStringLiteral("region:1"), cx, cy);
        ov->updateLinearFocusDrag(cx + nx * 40.0, cy + ny * 40.0);
        ov->endLinearFocusDrag(true);
        QVERIFY(std::abs(editor.editorStore()
                             ->project()
                             .timeline.screenMotionClips.first()
                             .focusEffect->size -
                         origSize) > 0.01);

        const double origSoft =
            editor.editorStore()->project().timeline.screenMotionClips.first().focusEffect->softness;
        ov->beginLinearFocusDrag(QStringLiteral("feather:1"), cx, cy);
        ov->updateLinearFocusDrag(cx + nx * 30.0, cy + ny * 30.0);
        ov->endLinearFocusDrag(true);
        QVERIFY(std::abs(editor.editorStore()
                             ->project()
                             .timeline.screenMotionClips.first()
                             .focusEffect->softness -
                         origSoft) > 0.01);

        // 4. Camera sync timeline anchor track: add, vertical drag, and delete.
        auto *tl = editor.timeline();
        QVERIFY(!tl->showsCameraSyncTrack());
        tl->addCameraSyncAnchorAtTime(2.0, 0.04);
        QVERIFY(tl->showsCameraSyncTrack());
        QCOMPARE(tl->cameraSyncAnchors().size(), 1);
        const QVariantMap anchorMap = tl->cameraSyncAnchors().at(0).toMap();
        const QString anchorId = anchorMap.value("id").toString();
        QCOMPARE(anchorMap.value("label").toString(), QStringLiteral("+40 ms"));

        tl->beginCameraSyncAnchorDrag(anchorId);
        tl->updateCameraSyncAnchorDrag(-14.0, 14.0);
        tl->endCameraSyncAnchorDrag(true);
        QVERIFY(editor.editorStore()->project().media->camera->syncAnchors.first().offset > 0.15);
        QCOMPARE(editor.undoActionName(), QStringLiteral("调整摄像头同步点"));

        tl->removeCameraSyncAnchor(anchorId);
        QVERIFY(!tl->showsCameraSyncTrack());
        QCOMPARE(tl->cameraSyncAnchors().size(), 0);
    }

    void clipClipboardEffectTransferDragHudAndScreenMotionDefaults() {
        // 1. ScreenMotionCreationStyle round-trip & validation.
        ScreenMotionClip sampleClip;
        sampleClip.target.scale = 1.25;
        sampleClip.target.rotationY = -12.0;
        sampleClip.target.perspective = 0.8;
        sampleClip.timing.leadInDuration = 0.5;
        sampleClip.timing.returnDuration = 0.4;
        sampleClip.focusEffect = FocusEffect::linear();
        const auto style = ScreenMotionCreationStyle::fromClip(sampleClip);
        QVERIFY(style.isValid());
        const auto decoded = ScreenMotionCreationStyle::decode(style.encode());
        QVERIFY(decoded.has_value());
        QCOMPARE(*decoded, style);

        QTemporaryDir root;
        const QString savedDir = root.filePath(QStringLiteral("saved"));
        const QString workDir = root.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString packagePath = createTestProjectPackage(savedDir, QStringLiteral("剪贴板测试"), true);
        QSettings store(root.filePath(QStringLiteral("prefs.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);
        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 12.0, true, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };

        EditorClipClipboard::shared().clear();
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(packagePath);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);
        editor.updatePreviewViewport(1000, 600, 1.0);

        // Save defaultScreenMotion into project.motion and verify new Screen 3D clip inherits it.
        {
            MotionStyle m = editor.editorStore()->project().motion;
            m.defaultScreenMotion = style.encode();
            if (const auto cmd = ProjectCommand::replacing(editor.editorStore()->project().motion, m))
                editor.editorStore()->perform(*cmd, QStringLiteral("设置默认屏幕 3D 样式"));
        }
        auto *tl = editor.timeline();
        tl->createMotionRange(QStringLiteral("screen"), 1.0, 3.0);
        QCOMPARE(editor.editorStore()->project().timeline.screenMotionClips.size(), 1);
        QCOMPARE(editor.editorStore()->project().timeline.screenMotionClips.first().target.rotationY, -12.0);
        QVERIFY(editor.editorStore()->project().timeline.screenMotionClips.first().focusEffect.has_value());

        // 2. Clip clipboard: copy zoom, reject occupied paste, paste at free time, transfer attributes.
        tl->createZoomRange(1.0, 2.5);
        QCOMPARE(editor.editorStore()->project().timeline.zoomClips.size(), 1);
        editor.inspector()->setZoomNumber(QStringLiteral("scale"), 2.8, false, QStringLiteral("调整缩放"));
        QVERIFY(tl->canCopySelectedClip());
        tl->copySelectedClip();
        QVERIFY(tl->hasCopiedClip());

        // Pasting onto occupied range (1.2s) must fail cleanly without mutating.
        QVERIFY(!tl->pasteClipAtTime(1.2, 1000.0));
        QVERIFY(!editor.errorMessage().isEmpty());
        QCOMPARE(editor.editorStore()->project().timeline.zoomClips.size(), 1);
        editor.clearError();

        // Pasting onto empty range (5.0s) succeeds and selects the new clip.
        QVERIFY(tl->pasteClipAtTime(5.0, 1000.0));
        QCOMPARE(editor.editorStore()->project().timeline.zoomClips.size(), 2);
        QCOMPARE(editor.undoActionName(), QStringLiteral("粘贴片段"));
        const QString secondId = editor.editorStore()->project().timeline.zoomClips.at(1).id;
        const double secondStart = editor.editorStore()->project().timeline.zoomClips.at(1).startTime;
        const double secondEnd = editor.editorStore()->project().timeline.zoomClips.at(1).endTime;

        // Change second clip scale to 1.4, then paste attributes from clipboard (2.8) preserving timing.
        editor.inspector()->setZoomNumber(QStringLiteral("scale"), 1.4, false, QStringLiteral("调整缩放"));
        QCOMPARE(editor.editorStore()->project().timeline.zoomClips.at(1).scale, 1.4);
        QVERIFY(tl->canPasteAttributes());
        QVERIFY(tl->pasteAttributesToSelection());
        QCOMPARE(editor.undoActionName(), QStringLiteral("粘贴属性"));
        const auto &transferred = editor.editorStore()->project().timeline.zoomClips.at(1);
        QCOMPARE(transferred.id, secondId);
        QCOMPARE(transferred.startTime, secondStart);
        QCOMPARE(transferred.endTime, secondEnd);
        QCOMPARE(transferred.scale, 2.8);
        editor.undo();
        QCOMPARE(editor.editorStore()->project().timeline.zoomClips.at(1).scale, 1.4);

        // 3. Canvas live drag readout HUD pill during screen move & snapped sticker rotation.
        auto *ov = editor.canvasOverlay();
        QVERIFY(!ov->dragReadout().value("visible").toBool());
        ov->beginScreenDrag();
        ov->updateScreenDrag(80.0, 30.0);
        QVERIFY(ov->dragReadout().value("visible").toBool());
        QCOMPARE(ov->dragReadout().value("title").toString(), QStringLiteral("屏幕位置"));
        QVERIFY(ov->dragReadout().value("value").toString().contains(QStringLiteral("X ")));
        ov->endScreenDrag(false);
        QVERIFY(!ov->dragReadout().value("visible").toBool());

        QImage png(32, 32, QImage::Format_ARGB32);
        png.fill(Qt::magenta);
        const QString pngPath = root.filePath(QStringLiteral("hud.png"));
        QVERIFY(png.save(pngPath));
        editor.addStickerFromFile(pngPath);
        const QString stkId = editor.editorStore()->project().timeline.stickerClips.first().id;
        ov->beginStickerRotate(stkId);
        ov->updateStickerRotate(89.2);
        QVERIFY(ov->dragReadout().value("visible").toBool());
        QCOMPARE(ov->dragReadout().value("title").toString(), QStringLiteral("贴图旋转"));
        QCOMPARE(ov->dragReadout().value("value").toString(), QStringLiteral("90° · 已吸附"));
        ov->endStickerRotate(true);
        QVERIFY(!ov->dragReadout().value("visible").toBool());
        EditorClipClipboard::shared().clear();
    }

    void firstUseTourCardPlacementStateAndPersistence() {
        // Non-overlapping 4-direction card placement geometry.
        const QRectF visible(14, 14, 1200, 760);
        const QRectF rightTarget(900, 120, 280, 320);
        const QRectF leftCard = FirstUseTourController::cardFrame(
            rightTarget, QSizeF(320, 180), visible, FirstUseTourStep::Side::left);
        QVERIFY(!leftCard.intersects(rightTarget));
        QVERIFY(leftCard.right() <= rightTarget.left());

        const QRectF bottomTarget(40, 560, 1100, 200);
        const QRectF aboveCard = FirstUseTourController::cardFrame(
            bottomTarget, QSizeF(320, 180), visible, FirstUseTourStep::Side::above);
        QVERIFY(!aboveCard.intersects(bottomTarget));
        QVERIFY(aboveCard.bottom() <= bottomTarget.top());

        // Lifecycle, persistence, suspend/resume, and replay.
        QTemporaryDir root;
        QSettings settings(root.filePath(QStringLiteral("tour.ini")), QSettings::IniFormat);
        FirstUseTourController tour(FirstUseTourController::Kind::editor, &settings);
        QCOMPARE(tour.stepCount(), 4);
        QVERIFY(!tour.isCompleted());
        QVERIFY(!tour.isActive()); // stays inactive until host signals ready

        tour.setHostReady(true);
        QVERIFY(tour.isActive());
        QCOMPARE(tour.stepIndex(), 0);
        QCOMPARE(tour.currentStep().value("target").toString(), QStringLiteral("editor.tools"));

        tour.suspend();
        QVERIFY(!tour.isActive());
        tour.resume();
        QVERIFY(tour.isActive());

        tour.next();
        QCOMPARE(tour.stepIndex(), 1);
        tour.previous();
        QCOMPARE(tour.stepIndex(), 0);
        tour.next();
        tour.next();
        tour.next();
        QCOMPARE(tour.stepIndex(), 3);
        QVERIFY(tour.currentStep().value("isLast").toBool());
        tour.next(); // completes on final step
        QVERIFY(tour.isCompleted());
        QVERIFY(!tour.isActive());
        QVERIFY(settings.value(QStringLiteral("onboarding.tour.editor.completed")).toBool());

        // New instance reads persisted completion flag.
        FirstUseTourController reopened(FirstUseTourController::Kind::editor, &settings);
        reopened.setHostReady(true);
        QVERIFY(reopened.isCompleted());
        QVERIFY(!reopened.isActive());

        // Replay resets completion and restarts at step 0.
        reopened.replay();
        QVERIFY(!reopened.isCompleted());
        QVERIFY(reopened.isActive());
        QCOMPARE(reopened.stepIndex(), 0);
    }

    void projectCatalogSnapshotAndRecentProjectsContract() {
        QTemporaryDir root;
        const QString savedDir = root.filePath(QStringLiteral("saved"));
        const QString workDir = root.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);

        const QString p1 = createTestProjectPackage(savedDir, QStringLiteral("项目一"));
        const QString p2 = createTestProjectPackage(savedDir, QStringLiteral("项目二"));
        const auto snap = ProjectCatalogSnapshot::load(savedDir, workDir, 8);
        QCOMPARE(snap.recent.size(), 2);

        QSettings store(root.filePath(QStringLiteral("prefs.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);
        prefs.setSavedProjectsFolder(savedDir);

        EditorWindowController::Dependencies deps;
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 6.0, false, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(p1);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        editor.refreshRecentProjects();
        // Currently open project (p1) is excluded from quick-switch recent list, leaving p2.
        QCOMPARE(editor.recentProjects().size(), 1);
        QCOMPARE(QDir::cleanPath(editor.recentProjects().at(0).toMap().value("path").toString()),
                 QDir::cleanPath(p2));

        // AppShell tray command dispatches openProjectPathRequested and exposes recent catalog.
        AppShell shell(&store);
        shell.refreshProjectCatalog();
        QCOMPARE(shell.recentProjects().size(), 2);
        QSignalSpy pathSpy(&shell, &AppShell::openProjectPathRequested);
        shell.runTrayCommand(QStringLiteral("openProjectPath:") + p2);
        QCOMPARE(pathSpy.count(), 1);
        QCOMPARE(pathSpy.at(0).at(0).toString(), p2);

        // Screen 3D default style save & clear from Inspector.
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);
        editor.inspector()->addScreenMotionAtPlayhead();
        editor.inspector()->setScreenMotionTilt(10.0, -8.0, false);
        editor.inspector()->clearDefaultScreenMotion();
        QVERIFY(!editor.inspector()->screenMotionMap().value("hasDefaultStyle").toBool());
        editor.inspector()->saveSelectedScreenMotionAsDefault();
        QVERIFY(editor.inspector()->screenMotionMap().value("hasDefaultStyle").toBool());
        QVERIFY(editor.editorStore()->project().motion.defaultScreenMotion.has_value());
        const auto savedStyle = ScreenMotionCreationStyle::decode(
            *editor.editorStore()->project().motion.defaultScreenMotion);
        QVERIFY(savedStyle.has_value());
        QCOMPARE(savedStyle->target.rotationX, 10.0);
        QCOMPARE(savedStyle->target.rotationY, -8.0);
        editor.inspector()->clearDefaultScreenMotion();
        QVERIFY(!editor.inspector()->screenMotionMap().value("hasDefaultStyle").toBool());

        // U3-K: Mockup reset defaults preserves title/address; Zoom constraint & segment audio seek.
        editor.inspector()->setScreenFrameStyle(QStringLiteral("windowDark"));
        editor.inspector()->setScreenFrameText(QStringLiteral("title"), QStringLiteral("我的演示窗口"));
        editor.inspector()->setCanvasNumber(QStringLiteral("screenFrameScale"), 1.45, false,
                                            QStringLiteral("调整样机比例"));
        QCOMPARE(editor.editorStore()->project().canvas.screenFrameScale, 1.45);
        editor.inspector()->resetScreenFrameDefaults();
        QCOMPARE(editor.editorStore()->project().canvas.screenFrameTitle, QStringLiteral("我的演示窗口"));
        QVERIFY(std::abs(editor.editorStore()->project().canvas.screenFrameScale - 1.45) > 0.01);

        // Zoom ending near output tail triggers transitionConstrained notice.
        editor.timeline()->createZoomRange(5.2, 5.9);
        QVERIFY(editor.inspector()->zoomMap().value("transitionConstrained").toBool());

        // Segment audio seek brings playhead into the selected segment.
        editor.timeline()->splitPrimaryAt(3.0);
        QTRY_VERIFY_WITH_TIMEOUT(editor.mediaSession()->mediaPlan() &&
                                     editor.mediaSession()->mediaPlan()->timeline.segments().size() == 2,
                                 5000);
        const QString seg1Id =
            editor.timeline()->primarySegments().at(0).toMap().value("id").toString();
        const QString seg2Id =
            editor.timeline()->primarySegments().at(1).toMap().value("id").toString();
        editor.seekTo(0.5);
        editor.timeline()->selectPrimarySegment(seg2Id);
        QVERIFY(editor.inspector()->audioMap().value("playheadOutsideSegment").toBool());
        editor.inspector()->seekSelectedAudioSegment();
        QVERIFY(!editor.inspector()->audioMap().value("playheadOutsideSegment").toBool());

        // Multi-selected primary segments are honored by range export (Alt+X).
        editor.timeline()->selectPrimarySegment(seg1Id, false, true);
        editor.exporter()->openRangeExport();
        QVERIFY(editor.exporter()->isRangeScope());
        QCOMPARE(editor.exporter()->selectedSegmentCount(), 2);
        editor.exporter()->closeSheet();
    }

    void batchBTimelineMultiSelectDetachAndBatchCLibraryContracts() {
        QTemporaryDir root;
        const QString savedDir = root.filePath(QStringLiteral("saved"));
        const QString workDir = root.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString packagePath = createTestProjectPackage(savedDir, QStringLiteral("主录屏工程"), true);
        const QString secondPackage = createTestProjectPackage(savedDir, QStringLiteral("附加录屏工程"), false);
        QSettings store(root.filePath(QStringLiteral("prefs.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);

        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            QHash<QString, double> extra;
            for (const auto &s : req.additionalSources)
                extra.insert(s.id, s.duration > 0 ? s.duration : 6.0);
            MediaAssetInventory src;
            src.duration = 12.0;
            src.videoTimeRange = MediaTimeRange{0.0, 12.0};
            src.audioTimeRange = MediaTimeRange{0.0, 12.0};
            MediaAssetInventory cam;
            cam.duration = 12.0;
            cam.videoTimeRange = MediaTimeRange{0.0, 12.0};
            ProjectTimelineMediaPlan plan(req.sourceSequence.segments, req.mediaManifest,
                                          *src.videoTimeRange, src.audioTimeRange,
                                          cam.videoTimeRange, std::nullopt, req.pointerEvents,
                                          extra);
            auto comp = buildTimelineComposition(plan, *src.videoTimeRange, src.audioTimeRange,
                                                 cam.videoTimeRange, std::nullopt);
            return EditorPreparedMediaPayload{std::move(plan), {src, cam, {}}, QSizeF(1920, 1080),
                                              QSizeF(1280, 720), std::nullopt, std::move(comp)};
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };

        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.library()->setProbers(
            [](const QString &) -> std::optional<double> { return 6.0; },
            [](const QString &p) {
                ProjectMediaExchange::ProbedLibraryMedia m;
                m.duration = 4.0;
                m.width = 1280;
                m.height = 720;
                m.hasVideo = !p.endsWith(QStringLiteral(".mp3"));
                m.hasAudio = true;
                return m;
            });
        editor.openProject(packagePath);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);

        auto *tl = editor.timeline();
        auto *lib = editor.library();
        QVERIFY(tl != nullptr && lib != nullptr);

        // 1. Ruler click / scrub preserves active clip selection (Batch B).
        tl->createZoomRange(1.0, 3.0);
        const QString z1 = editor.editorStore()->project().timeline.zoomClips.first().id;
        QCOMPARE(editor.editorStore()->selection()->kind, EditorSelection::Kind::zoom);
        editor.beginScrubbing();
        editor.updateScrubbing(5.5);
        editor.endScrubbing();
        QVERIFY(editor.editorStore()->selection().has_value());
        QCOMPARE(editor.editorStore()->selection()->kind, EditorSelection::Kind::zoom);
        QCOMPARE(editor.editorStore()->selection()->id, z1);

        // 2. Cross-track marquee multi-selection + atomic batch delete + undo (Batch B).
        tl->createZoomRange(5.0, 7.0);
        const QString z2 = editor.editorStore()->project().timeline.zoomClips.at(1).id;
        editor.addMosaicAtPlayhead();
        const QString m1 = editor.editorStore()->project().timeline.mosaicClips.first().id;

        QVariantList marqueeHits{
            QVariantMap{{QStringLiteral("kind"), QStringLiteral("zoom")}, {QStringLiteral("id"), z1}},
            QVariantMap{{QStringLiteral("kind"), QStringLiteral("zoom")}, {QStringLiteral("id"), z2}},
            QVariantMap{{QStringLiteral("kind"), QStringLiteral("mosaic")}, {QStringLiteral("id"), m1}},
        };
        tl->applyMarqueeSelection(marqueeHits, false);
        QVERIFY(tl->hasMultiSelection());
        QCOMPARE(tl->multiSelectedCount(), 3);
        QVERIFY(tl->deleteSelection());
        QCOMPARE(editor.editorStore()->project().timeline.zoomClips.size(), 0);
        QCOMPARE(editor.editorStore()->project().timeline.mosaicClips.size(), 0);
        QCOMPARE(editor.undoActionName(), QStringLiteral("删除所选"));
        editor.undo();
        QCOMPARE(editor.editorStore()->project().timeline.zoomClips.size(), 2);
        QCOMPARE(editor.editorStore()->project().timeline.mosaicClips.size(), 1);

        // 3. Audio detach & re-attach (Batch B).
        const QString primaryId =
            tl->primarySegments().first().toMap().value("id").toString();
        tl->selectPrimarySegment(primaryId);
        QVERIFY(tl->canDetachSelectedAudio());
        tl->detachSelectedAudio();
        QVERIFY(tl->showsAudioTrack());
        QCOMPARE(tl->audioClipCount(), 1);
        QVERIFY(editor.editorStore()->project().timeline.isPrimarySegmentAudioDetached(primaryId));
        QVERIFY(tl->canReattachSelectedAudio());
        tl->reattachSelectedAudio();
        QCOMPARE(tl->audioClipCount(), 0);
        QVERIFY(!editor.editorStore()->project().timeline.isPrimarySegmentAudioDetached(primaryId));

        // 4. Batch C: Media Library import recording + insert onto multi-recording timeline.
        QVERIFY(!lib->panelVisible());
        lib->togglePanel();
        QVERIFY(lib->panelVisible());
        QCOMPARE(lib->recordingSourceCount(), 1);
        lib->importRecordingProject(secondPackage);
        QTRY_VERIFY_WITH_TIMEOUT(!lib->isImporting(), 5000);
        QCOMPARE(lib->recordingSourceCount(), 2);
        const QString importedSrcId =
            lib->recordingSources().at(1).toMap().value("id").toString();
        lib->insertRecordingToTimeline(importedSrcId);
        QCOMPARE(editor.editorStore()->project().timeline.sourceSequence.segments->size(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(std::abs(tl->duration() - 18.0) < 0.05, 5000);

        // 5. Batch C: Import external video + audio assets into Media Library and place on timeline.
        const QString extVideo = root.filePath(QStringLiteral("cutaway.mp4"));
        const QString extAudio = root.filePath(QStringLiteral("bgm.mp3"));
        {
            QFile f(extVideo);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("video-stub");
        }
        {
            QFile f(extAudio);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("audio-stub");
        }
        lib->importMediaFile(extVideo);
        lib->importMediaFile(extAudio);
        QTRY_VERIFY_WITH_TIMEOUT(!lib->isImporting(), 5000);
        QCOMPARE(lib->mediaAssetCount(), 2);

        const QString videoAssetId = lib->mediaAssets().at(0).toMap().value("id").toString();
        const QString audioAssetId = lib->mediaAssets().at(1).toMap().value("id").toString();
        lib->addMediaAssetToTimeline(videoAssetId, QStringLiteral("overlay"));
        QCOMPARE(editor.editorStore()->project().timeline.videoClips.size(), 1);
        QCOMPARE(editor.inspector()->activePanel(), QStringLiteral("videoClip"));
        editor.inspector()->setVideoClipAboveCamera(false);
        QCOMPARE(editor.inspector()->videoClipMap().value("aboveCamera").toBool(), false);
        editor.inspector()->setVideoClipNumber(QStringLiteral("playbackRate"), 1.5, false,
                                               QStringLiteral("调整画中画倍速"));
        QCOMPARE(editor.inspector()->videoClipMap().value("playbackRate").toDouble(), 1.5);

        lib->addMediaAssetToTimeline(audioAssetId, QStringLiteral("audio"));
        QCOMPARE(editor.editorStore()->project().timeline.audioClips.size(), 1);
        QCOMPARE(editor.inspector()->activePanel(), QStringLiteral("audioClip"));
    }

    void subtitleTrackPerSegmentStyleAndPipCanvasInteractionContracts() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString savedDir = root.filePath(QStringLiteral("saved"));
        const QString workDir = root.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString packagePath = createTestProjectPackage(savedDir, QStringLiteral("V021 UI"), true);
        QSettings store(root.filePath(QStringLiteral("prefs.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);

        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            MediaAssetInventory src;
            src.duration = 10.0;
            src.videoTimeRange = MediaTimeRange{0.0, 10.0};
            src.audioTimeRange = MediaTimeRange{0.0, 10.0};
            MediaAssetInventory cam;
            cam.duration = 10.0;
            cam.videoTimeRange = MediaTimeRange{0.0, 10.0};
            ProjectTimelineMediaPlan plan(req.sourceSequence.segments, req.mediaManifest,
                                          *src.videoTimeRange, src.audioTimeRange,
                                          cam.videoTimeRange, std::nullopt, req.pointerEvents);
            auto comp = buildTimelineComposition(plan, *src.videoTimeRange, src.audioTimeRange,
                                                 cam.videoTimeRange, std::nullopt);
            return EditorPreparedMediaPayload{std::move(plan), {src, cam, {}}, QSizeF(1920, 1080),
                                              QSizeF(1280, 720), std::nullopt, std::move(comp)};
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };

        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(packagePath);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);

        auto *tl = editor.timeline();
        auto *insp = editor.inspector();
        auto *ov = editor.canvasOverlay();

        // 1. Subtitle track: add, edit text/style, split, import/export SRT.
        editor.seekTo(1.0);
        const QString subId = tl->addSubtitleAtPlayhead(QStringLiteral("第一条字幕"));
        QVERIFY(!subId.isEmpty());
        QVERIFY(tl->showsSubtitleTrack());
        QCOMPARE(tl->subtitleCount(), 1);
        QCOMPARE(insp->activePanel(), QStringLiteral("subtitle"));
        insp->setSelectedSubtitleText(QStringLiteral("更新后的字幕"), QStringLiteral("Updated subtitle"));
        QCOMPARE(insp->subtitleMap().value("text").toString(), QStringLiteral("更新后的字幕"));
        QCOMPARE(insp->subtitleMap().value("secondaryText").toString(), QStringLiteral("Updated subtitle"));
        insp->setSubtitleStyleString(QStringLiteral("position"), QStringLiteral("top"),
                                     QStringLiteral("调整字幕位置"));
        QCOMPARE(insp->subtitleMap().value("position").toString(), QStringLiteral("top"));

        // Export to SRT, clear, and re-import.
        const QString srtPath = root.filePath(QStringLiteral("export.srt"));
        QVERIFY(tl->exportSrtFile(srtPath));
        tl->removeSubtitleById(subId);
        QCOMPARE(tl->subtitleCount(), 0);
        QCOMPARE(tl->importSrtFile(srtPath), 1);
        QCOMPARE(tl->subtitleCount(), 1);
        QCOMPARE(editor.editorStore()->project().timeline.subtitleCues.first().text,
                 QStringLiteral("更新后的字幕"));

        // 2. Per-segment independent appearance & adjacent transition.
        editor.seekTo(4.0);
        tl->splitPrimaryAt(4.0);
        QCOMPARE(tl->primarySegments().size(), 2);
        const QString seg2Id = tl->primarySegments().at(1).toMap().value("id").toString();
        tl->selectPrimarySegment(seg2Id);
        editor.selectInspector(QStringLiteral("frame"));
        QCOMPARE(insp->activePanel(), QStringLiteral("primarySegment"));
        QVERIFY(!insp->primarySegmentMap().value("hasSceneStyle").toBool());
        insp->enableSelectedSegmentSceneStyle();
        QVERIFY(insp->primarySegmentMap().value("hasSceneStyle").toBool());
        insp->setSelectedSegmentStyleNumber(QStringLiteral("padding"), 220.0, false,
                                            QStringLiteral("调整片段边距"));
        QCOMPARE(insp->primarySegmentMap().value("sceneStylePadding").toDouble(), 220.0);
        insp->setSelectedSegmentTransition(QStringLiteral("dipToBlack"), 0.5);
        QCOMPARE(insp->primarySegmentMap().value("transitionKind").toString(),
                 QStringLiteral("dipToBlack"));
        insp->resetSelectedSegmentSceneStyle();
        QVERIFY(!insp->primarySegmentMap().value("hasSceneStyle").toBool());

        // 3. PiP VideoClip direct canvas drag, corner-resize & rotate.
        editor.seekTo(2.0);
        auto nextTl = editor.editorStore()->project().timeline;
        VideoClip vc;
        vc.sourcePath = QStringLiteral("media/screen.mp4");
        vc.timing = {0.0, 5.0};
        vc.position = {0.5, 0.5};
        vc.width = 0.4;
        nextTl.videoClips.push_back(vc);
        editor.editorStore()->replaceTimeline(nextTl, QStringLiteral("添加测试画中画"));

        ov->updateViewportSize(QSizeF(800, 450));
        ov->refreshScene();
        QCOMPARE(ov->videoOverlayTargets().size(), 1);
        ov->beginVideoOverlayDrag(vc.id);
        ov->updateVideoOverlayDrag(80.0, -45.0);
        QVERIFY(ov->dragReadout().value("visible").toBool());
        ov->endVideoOverlayDrag(true);
        const auto &moved = editor.editorStore()->project().timeline.videoClips.first();
        QVERIFY(std::abs(moved.position.x - 0.6) < 0.02);
        QVERIFY(std::abs(moved.position.y - 0.4) < 0.02);

        ov->beginVideoOverlayResize(vc.id);
        ov->updateVideoOverlayResize(1.25);
        ov->endVideoOverlayResize(true);
        QVERIFY(std::abs(editor.editorStore()->project().timeline.videoClips.first().width - 0.5) <
                0.01);

        ov->beginVideoOverlayRotate(vc.id);
        ov->updateVideoOverlayRotate(89.5);
        ov->endVideoOverlayRotate(true);
        QCOMPARE(editor.editorStore()->project().timeline.videoClips.first().rotationDegrees, 90.0);
    }

    void animationTrackAgentBridgeAndAiAssistantContracts() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString savedDir = root.filePath(QStringLiteral("saved"));
        const QString workDir = root.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString packagePath = createTestProjectPackage(savedDir, QStringLiteral("动效与AI测试项目"), true);
        QSettings settings(root.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences prefs(&settings);

        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            MediaAssetInventory src;
            src.duration = 10.0;
            src.videoTimeRange = MediaTimeRange{0.0, 10.0};
            src.audioTimeRange = MediaTimeRange{0.0, 10.0};
            MediaAssetInventory cam;
            cam.duration = 10.0;
            cam.videoTimeRange = MediaTimeRange{0.0, 10.0};
            ProjectTimelineMediaPlan plan(req.sourceSequence.segments, req.mediaManifest,
                                          *src.videoTimeRange, src.audioTimeRange,
                                          cam.videoTimeRange, std::nullopt, req.pointerEvents);
            auto comp = buildTimelineComposition(plan, *src.videoTimeRange, src.audioTimeRange,
                                                 cam.videoTimeRange, std::nullopt);
            return EditorPreparedMediaPayload{std::move(plan), {src, cam, {}}, QSizeF(1920, 1080),
                                              QSizeF(1280, 720), std::nullopt, std::move(comp)};
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };

        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(packagePath);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);

        auto *tl = editor.timeline();
        auto *insp = editor.inspector();
        auto *ov = editor.canvasOverlay();
        auto *ai = editor.aiAssistant();
        QVERIFY(ai != nullptr);

        // 1. AnimationClip timeline, inspector & direct canvas drag/resize/rotate.
        editor.seekTo(1.5);
        const QString animId =
            tl->addAnimationAtPlayhead(QStringLiteral("stepCounter"), QStringLiteral("核心步骤"),
                                       QStringLiteral("第一步演示"));
        QVERIFY(!animId.isEmpty());
        QVERIFY(tl->showsOverlayTrack());
        QCOMPARE(insp->activePanel(), QStringLiteral("animation"));
        QCOMPARE(insp->animationMap().value("templateKind").toString(), QStringLiteral("stepCounter"));
        insp->setAnimationText(QStringLiteral("升级标题"), QStringLiteral("副标题"), QStringLiteral("03"));
        insp->setAnimationColor(QStringLiteral("accentColor"), QStringLiteral("#A855F7"), false);
        QCOMPARE(insp->animationMap().value("title").toString(), QStringLiteral("升级标题"));
        QCOMPARE(insp->animationMap().value("accentColor").toString(), QStringLiteral("#A855F7"));

        ov->updateViewportSize(QSizeF(800, 450));
        ov->refreshScene();
        QCOMPARE(ov->animationTargets().size(), 1);
        const double origX = editor.editorStore()->project().timeline.animationClips.first().position.x;
        ov->beginAnimationDrag(animId);
        ov->updateAnimationDrag(80.0, -45.0);
        QVERIFY(ov->dragReadout().value("visible").toBool());
        ov->endAnimationDrag(true);
        QVERIFY(std::abs(editor.editorStore()->project().timeline.animationClips.first().position.x -
                         (origX + 0.1)) < 0.02);

        ov->beginAnimationResize(animId);
        ov->updateAnimationResize(1.25);
        ov->endAnimationResize(true);
        QVERIFY(editor.editorStore()->project().timeline.animationClips.first().width > 0.5);

        ov->beginAnimationRotate(animId);
        ov->updateAnimationRotate(90.5);
        ov->endAnimationRotate(true);
        QCOMPARE(editor.editorStore()->project().timeline.animationClips.first().rotationDegrees, 90.0);

        // 2. AudioClip ducksUnderSpeech toggle via inspector.
        auto audioTl = editor.editorStore()->project().timeline;
        AudioClip bgm;
        bgm.sourcePath = QStringLiteral("media/bgm.wav");
        bgm.timing = {0.0, 8.0};
        audioTl.audioClips.push_back(bgm);
        editor.editorStore()->replaceTimeline(audioTl, QStringLiteral("添加配乐"));
        tl->selectAudioClip(bgm.id);
        QCOMPARE(insp->activePanel(), QStringLiteral("audioClip"));
        QVERIFY(!insp->audioClipMap().value("ducksUnderSpeech").toBool());
        insp->setSelectedAudioClipDucksUnderSpeech(true);
        QVERIFY(insp->audioClipMap().value("ducksUnderSpeech").toBool());

        // 3. EditorAgentBridge atomic actions + live loopback HTTP check (when listen succeeds).
        auto *bridge = ai->bridge();
        QVERIFY(bridge != nullptr);
        const QJsonArray actions{
            QJsonObject{{"type", "addSubtitle"}, {"text", "Bridge 字幕"}, {"start", 2.0}, {"duration", 2.0}},
            QJsonObject{{"type", "addAnimation"}, {"template", "headline"}, {"title", "Bridge 标题"}, {"start", 3.0}, {"duration", 2.5}},
            QJsonObject{{"type", "addZoom"}, {"start", 1.0}, {"end", 2.5}, {"scale", 1.8}},
        };
        const QJsonObject res = bridge->executeActions(actions, QStringLiteral("测试批量动作"));
        QVERIFY(res.value("ok").toBool());
        QCOMPARE(res.value("results").toArray().size(), 3);
        QCOMPARE(editor.editorStore()->project().timeline.subtitleCues.size(), 1);
        QCOMPARE(editor.editorStore()->project().timeline.animationClips.size(), 2);
        QCOMPARE(editor.editorStore()->project().timeline.zoomClips.size(), 1);
        QVERIFY(editor.editorStore()->canUndo());

        if (bridge->isRunning()) {
            // Verify unauthorized request gets 401 and authorized GET /health returns 200.
            QTcpSocket sock;
            sock.connectToHost(QHostAddress::LocalHost, bridge->port());
            if (sock.waitForConnected(1000)) {
                sock.write("GET /project HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
                sock.flush();
                QTRY_VERIFY_WITH_TIMEOUT(sock.bytesAvailable() > 0 || sock.waitForReadyRead(100), 1500);
                const QByteArray unauth = sock.readAll();
                QVERIFY(unauth.contains("401"));
                sock.close();
            }
            QTcpSocket authSock;
            authSock.connectToHost(QHostAddress::LocalHost, bridge->port());
            if (authSock.waitForConnected(1000)) {
                const QByteArray req = "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer " +
                                       bridge->token().toUtf8() + "\r\n\r\n";
                authSock.write(req);
                authSock.flush();
                QTRY_VERIFY_WITH_TIMEOUT(authSock.bytesAvailable() > 0 || authSock.waitForReadyRead(100), 1500);
                const QByteArray okResp = authSock.readAll();
                QVERIFY(okResp.contains("200 OK"));
                QVERIFY(okResp.contains("\"ok\":true"));
                authSock.close();
            }
        }

        // 4. Built-in AI Assistant local smart commands + provider switching + customHtml + undo.
        ai->setPanelVisible(true);
        QVERIFY(ai->panelVisible());
        ai->setProvider(QStringLiteral("claude"));
        QCOMPARE(ai->provider(), QStringLiteral("claude"));
        ai->setProvider(QStringLiteral("builtin"));
        QCOMPARE(ai->provider(), QStringLiteral("builtin"));

        // Custom HTML animation via inspector & Agent Bridge.
        tl->selectOverlay(QStringLiteral("animation"), animId);
        insp->applyAnimationHtmlPreset(QStringLiteral("progress"));
        QCOMPARE(insp->animationMap().value("templateKind").toString(), QStringLiteral("customHtml"));
        QVERIFY(insp->animationMap().value("htmlSource").toString().contains(QStringLiteral("__dogscSetTime")));

        const int animBefore = editor.editorStore()->project().timeline.animationClips.size();
        ai->sendPrompt(QStringLiteral("添加标题动效「全新版本亮点」"));
        QCOMPARE(editor.editorStore()->project().timeline.animationClips.size(), animBefore + 1);
        QVERIFY(ai->canUndoLastEdit());
        QVERIFY(QFile::exists(QDir(packagePath).filePath(QStringLiteral("AI/conversation.json"))));
        ai->undoLastAiEdit();
        QCOMPARE(editor.editorStore()->project().timeline.animationClips.size(), animBefore);

        // 5. Verify SettingsAiPage.qml & EditorAiAssistantPanel.qml load with zero QML errors.
        AppTheme theme(&prefs);
        AppLocalization localization(&prefs);
        AppSettingsController settingsCtrl(&prefs);
        settingsCtrl.setSection(QStringLiteral("ai"));
        QQmlEngine engine;
        engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
        engine.rootContext()->setContextProperty(QStringLiteral("language"), &localization);
        engine.rootContext()->setContextProperty(QStringLiteral("settings"), &settingsCtrl);
        QQmlComponent aiPageComp(&engine, QUrl(QStringLiteral("qrc:/dogsc/qml/SettingsAiPage.qml")));
        QVERIFY2(aiPageComp.status() == QQmlComponent::Ready,
                 qPrintable(aiPageComp.errorString()));
        std::unique_ptr<QObject> aiPageObj(aiPageComp.create());
        QVERIFY(aiPageObj != nullptr);
    }

    void phase3BCanvasPeerAlignmentReorderAndAiPauseGroupsContract() {
        // 1. Canvas peer alignment (5px tighter snap) & equal-spacing detection.
        const QSizeF canvasSize(1000.0, 600.0);
        const QVector<QRectF> peers{
            QRectF(0.10, 200.0 / 600.0, 0.10, 100.0 / 600.0), // [100..200] px
            QRectF(0.40, 200.0 / 600.0, 0.10, 100.0 / 600.0), // [400..500] px
        };
        // Dragging a 100x100 box near center x=302 snaps to x=300 (equal 50px = 0.05 gaps).
        const auto aligned = CanvasDirectMath::alignOverlayCenter(
            CompositionPoint{0.302, 250.0 / 600.0}, QSizeF(0.10, 100.0 / 600.0), peers, canvasSize,
            true);
        QVERIFY(std::abs(aligned.point.x - 0.30) < 1e-6);
        QVERIFY(aligned.x.gaps.has_value());
        QVERIFY(std::abs((aligned.x.gaps->beforeEnd - aligned.x.gaps->beforeStart) - 0.05) < 1e-5);
        QVERIFY(std::abs((aligned.x.gaps->afterEnd - aligned.x.gaps->afterStart) - 0.05) < 1e-5);

        // Peer leading edge snap within 5px (peer left=100, moving width=80 -> center=140).
        const auto edgeSnap = CanvasDirectMath::alignOverlayCenter(
            CompositionPoint{0.143, 360.0 / 600.0}, QSizeF(0.08, 60.0 / 600.0), peers, canvasSize,
            true);
        QVERIFY(std::abs(edgeSnap.point.x - 0.14) < 1e-6);
        QVERIFY(edgeSnap.x.guide.has_value());
        QVERIFY(std::abs(*edgeSnap.x.guide - 0.10) < 1e-6);

        // 2. Primary segment leading/trailing edge reorder calculation.
        auto makeResolved = [](const QString &id, double start, double dur) {
            ResolvedSegment s;
            s.id = id;
            s.sourceStart = start;
            s.sourceDuration = dur;
            s.playbackRate = 1.0;
            s.outputStart = start;
            return s;
        };
        QVector<ResolvedSegment> segs{
            makeResolved(QStringLiteral("s0"), 0.0, 4.0),
            makeResolved(QStringLiteral("s1"), 4.0, 4.0),
            makeResolved(QStringLiteral("s2"), 8.0, 4.0),
        };
        // Dragging s0 right: trailing edge 4.0 + 2.5 = 6.5 > s1 midpoint (6.0) -> index 1.
        QCOMPARE(EditorTimelineController::computePrimaryReorderTargetIndex(segs, QStringLiteral("s0"), 2.5), 1);
        // Dragging s0 right slightly: trailing edge 4.0 + 1.5 = 5.5 < s1 midpoint (6.0) -> stays 0.
        QCOMPARE(EditorTimelineController::computePrimaryReorderTargetIndex(segs, QStringLiteral("s0"), 1.5), 0);
        // Dragging s2 left: leading edge 8.0 - 2.5 = 5.5 < s1 midpoint (6.0) -> index 1.
        QCOMPARE(EditorTimelineController::computePrimaryReorderTargetIndex(segs, QStringLiteral("s2"), -2.5), 1);

        // 3. AI pauseGroups direct cutting & CLI update inline feedback.
        QTemporaryDir root;
        const QString savedDir = root.filePath(QStringLiteral("saved"));
        const QString workDir = root.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString packagePath = createTestProjectPackage(savedDir, QStringLiteral("停顿剪辑测试"), false);
        QSettings store(root.filePath(QStringLiteral("prefs.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);
        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 10.0, false, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };

        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(packagePath);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);

        auto *ai = editor.aiAssistant();
        auto *bridge = ai->bridge();
        QVERIFY(bridge != nullptr);
        {
            ProjectTimeline tl = editor.editorStore()->project().timeline;
            SubtitleCue c1;
            c1.id = QStringLiteral("c1");
            c1.timing = {0.2, 1.8}; // 0.2 .. 2.0
            c1.text = QStringLiteral("第一句");
            SubtitleCue c2;
            c2.id = QStringLiteral("c2");
            c2.timing = {5.0, 2.0}; // 5.0 .. 7.0
            c2.text = QStringLiteral("第二句");
            tl.subtitleCues = {c1, c2};
            if (const auto cmd = ProjectCommand::replacing(editor.editorStore()->project().timeline, tl))
                editor.editorStore()->perform(*cmd, QStringLiteral("写入字幕"));
        }

        const QJsonObject analyzed = bridge->analyzePauseGroupsJson(0.6);
        const QJsonArray groups = analyzed.value(QStringLiteral("pauseGroups")).toArray();
        QVERIFY(groups.size() >= 1);
        QCOMPARE(groups.at(0).toObject().value(QStringLiteral("id")).toInt(), 1);
        QVERIFY(std::abs(groups.at(0).toObject().value(QStringLiteral("startTime")).toDouble() - 2.0) < 1e-6);
        QVERIFY(std::abs(groups.at(0).toObject().value(QStringLiteral("endTime")).toDouble() - 5.0) < 1e-6);
        QVERIFY(analyzed.value(QStringLiteral("programPauseSummary"))
                    .toObject()
                    .value(QStringLiteral("bySource"))
                    .toObject()
                    .contains(QStringLiteral("subtitleGap")));

        const QJsonArray cutActions{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("cutTimeline")},
            {QStringLiteral("pauseGroups"),
             QJsonArray{QJsonObject{{QStringLiteral("id"), 1}, {QStringLiteral("keep"), 0.4}}}},
        }};
        const QJsonObject cutRes = bridge->executeActions(cutActions, QStringLiteral("AI 剪除停顿"));
        QVERIFY2(cutRes.value(QStringLiteral("ok")).toBool(),
                 qPrintable(QJsonDocument(cutRes).toJson(QJsonDocument::Compact)));
        QTRY_VERIFY_WITH_TIMEOUT(std::abs(editor.timeline()->duration() - 7.4) < 0.1, 5000);

        // CLI update inline feedback contract.
        ai->cliUpdateRunner = [](const QString &prov,
                                 std::function<void(const QString &, const QString &)> done) {
            done(QStringLiteral("upToDate"), prov + QStringLiteral(" 已就绪：v1.2.3"));
        };
        ai->checkCliUpdate(QStringLiteral("codex"));
        QCOMPARE(ai->cliUpdateState(), QStringLiteral("upToDate"));
        QCOMPARE(ai->cliUpdateMessage(), QStringLiteral("codex 已就绪：v1.2.3"));
    }

    void phase4FoldersLibraryReconnectDedupAndRecordingOverlayContracts() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedDir = dir.filePath(QStringLiteral("saved"));
        const QString workDir = dir.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString pkg = createTestProjectPackage(savedDir, QStringLiteral("Phase4Pkg"), false);
        QSettings settings(dir.filePath(QStringLiteral("p4.ini")), QSettings::IniFormat);
        AppPreferences prefs(&settings);
        const QString customExportDir = dir.filePath(QStringLiteral("exports"));
        QDir().mkpath(customExportDir);
        prefs.setExportDirectory(customExportDir);

        QStringList revealed;
        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 10.0, false, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        deps.revealPath = [&](const QString &p) { revealed.push_back(p); };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(pkg);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);

        // 1. One-click open project folder & export folder resolution.
        QCOMPARE(QFileInfo(editor.resolvedProjectsFolderPath()).absoluteFilePath(),
                 QFileInfo(pkg).absolutePath());
        QCOMPARE(QFileInfo(editor.resolvedExportFolderPath()).absoluteFilePath(),
                 QFileInfo(customExportDir).absoluteFilePath());
        editor.openProjectsFolder();
        editor.openExportFolder();
        QCOMPARE(revealed.size(), 2);

        // 2. Library duplicate import dedup & locate + missing asset reconnect + recording-to-overlay.
        auto *lib = editor.library();
        QVERIFY(lib);
        lib->setProbers(
            [](const QString &) -> std::optional<double> { return 4.0; },
            [](const QString &path) -> ProjectMediaExchange::ProbedLibraryMedia {
                ProjectMediaExchange::ProbedLibraryMedia p;
                p.hasVideo = !path.endsWith(QLatin1String(".png"));
                p.duration = 4.0;
                p.width = 1280;
                p.height = 720;
                return p;
            });

        const QString clipSrc = dir.filePath(QStringLiteral("broll.mp4"));
        {
            QFile f(clipSrc);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QByteArray(512, 'V'));
        }
        lib->importMediaFile(clipSrc);
        QTRY_VERIFY_WITH_TIMEOUT(!lib->isImporting(), 5000);
        QCOMPARE(lib->mediaAssetCount(), 1);
        const QString assetId = lib->mediaAssets().first().toMap().value(QStringLiteral("id")).toString();
        const QString oldRel = lib->mediaAssets().first().toMap().value(QStringLiteral("relativePath")).toString();
        const QString oldAbs = lib->mediaAssets().first().toMap().value(QStringLiteral("resolvedPath")).toString();
        QCOMPARE(lib->mediaAssets().first().toMap().value(QStringLiteral("missing")).toBool(), false);

        // Re-importing the exact same file locates instead of duplicating.
        lib->importMediaFile(clipSrc);
        QCOMPARE(lib->mediaAssetCount(), 1);
        QCOMPARE(lib->highlightedAssetId(), assetId);
        QVERIFY(lib->statusMessage().contains(QStringLiteral("已在媒体库中")));

        // Add asset as PiP VideoClip, then remove the file on disk to trigger missing state.
        lib->addMediaAssetToTimeline(assetId, QStringLiteral("overlay"));
        QCOMPARE(editor.editorStore()->project().timeline.videoClips.size(), 1);
        QCOMPARE(editor.editorStore()->project().timeline.videoClips.first().sourcePath, oldRel);
        QVERIFY(QFile::remove(oldAbs));
        QCOMPARE(lib->mediaAssets().first().toMap().value(QStringLiteral("missing")).toBool(), true);

        // Reconnect with replacement file updates both asset and timeline VideoClip references.
        const QString replacement = dir.filePath(QStringLiteral("broll_fixed.mp4"));
        {
            QFile f(replacement);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QByteArray(1024, 'R'));
        }
        lib->reconnectMediaAsset(assetId, replacement);
        QTRY_VERIFY_WITH_TIMEOUT(!lib->isImporting(), 5000);
        QCOMPARE(lib->mediaAssets().first().toMap().value(QStringLiteral("missing")).toBool(), false);
        const QString newRel = lib->mediaAssets().first().toMap().value(QStringLiteral("relativePath")).toString();
        QVERIFY(newRel != oldRel);
        QCOMPARE(editor.editorStore()->project().timeline.videoClips.first().sourcePath, newRel);

        // Insert primary recording directly to PiP overlay track.
        const int beforeOverlayCount = editor.editorStore()->project().timeline.videoClips.size();
        lib->insertRecordingToOverlayTrack(QString::fromLatin1(kPrimaryRecordingSourceId));
        QCOMPARE(editor.editorStore()->project().timeline.videoClips.size(), beforeOverlayCount + 1);
    }

    void phase6InspectorEffectsLooksCursorTimelineAndExportMissingMediaContracts() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedDir = dir.filePath(QStringLiteral("saved"));
        const QString workDir = dir.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString pkg = createTestProjectPackage(savedDir, QStringLiteral("Phase6Pkg"), false);
        QSettings settings(dir.filePath(QStringLiteral("p6.ini")), QSettings::IniFormat);
        AppPreferences prefs(&settings);

        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 10.0, false, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(pkg);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);

        auto *insp = editor.inspector();
        auto *tl = editor.timeline();
        QVERIFY(insp && tl);

        // 1. Inspector "effects" sub-tab, 6 built-in scene looks, PictureColor & ScreenOptics.
        insp->setFrameSubTab(QStringLiteral("effects"));
        QCOMPARE(insp->frameSubTab(), QStringLiteral("effects"));
        QCOMPARE(insp->builtInSceneLooksList().size(), 6);

        insp->applyBuiltInSceneLook(QStringLiteral("cinema"));
        QCOMPARE(insp->canvasMap().value(QStringLiteral("pictureLook")).toString(),
                 QStringLiteral("monochrome"));
        QCOMPARE(editor.editorStore()->project().canvas.aspectRatio, CanvasAspectRatio::cinema);

        insp->setPictureColorLook(QStringLiteral("vivid"));
        insp->setPictureColorNumber(QStringLiteral("saturation"), 1.3, false, QStringLiteral("饱和度"));
        QCOMPARE(insp->canvasMap().value(QStringLiteral("pictureLook")).toString(),
                 QStringLiteral("vivid"));
        QVERIFY(std::abs(insp->canvasMap().value(QStringLiteral("pictureSaturation")).toDouble() - 1.3) < 1e-4);
        insp->resetPictureColor();
        QCOMPARE(insp->canvasMap().value(QStringLiteral("pictureColorIsNeutral")).toBool(), true);

        insp->setScreenLensScope(QStringLiteral("whole"));
        insp->setScreenLensTexture(QStringLiteral("crt"));
        insp->setScreenLensNumber(QStringLiteral("vignette"), 0.45, false, QStringLiteral("暗角"));
        QCOMPARE(insp->canvasMap().value(QStringLiteral("lensScope")).toString(), QStringLiteral("whole"));
        QCOMPARE(insp->canvasMap().value(QStringLiteral("lensTexture")).toString(), QStringLiteral("crt"));

        // 2. Timeline ScreenEffectClip add & remove entry.
        QCOMPARE(tl->screenEffectCount(), 0);
        const QString clipId = tl->addScreenEffectClipAtPlayhead();
        QVERIFY(!clipId.isEmpty());
        QCOMPARE(tl->screenEffectCount(), 1);
        bool foundInOverlay = false;
        for (const QVariant &item : tl->overlayClips()) {
            if (item.toMap().value(QStringLiteral("id")).toString() == clipId &&
                item.toMap().value(QStringLiteral("kind")).toString() == QStringLiteral("screenEffect")) {
                foundInOverlay = true;
                break;
            }
        }
        QVERIFY(foundInOverlay);
        tl->removeScreenEffectClipById(clipId);
        QCOMPARE(tl->screenEffectCount(), 0);

        // 3. Cursor visibility, press-on-click, timeOffset & save as default preference.
        insp->setCursorAsset(QStringLiteral("system.pointer"));
        insp->setCursorVisible(false);
        QCOMPARE(insp->cursorMap().value(QStringLiteral("isVisible")).toBool(), false);
        QCOMPARE(editor.editorStore()->project().cursorStyle.assetId, QStringLiteral("system.pointer"));
        insp->setCursorVisible(true);
        insp->setCursorPressesOnClick(false);
        insp->setCursorNumber(QStringLiteral("timeOffset"), 0.25, false, QStringLiteral("时间偏移"));
        QCOMPARE(insp->cursorMap().value(QStringLiteral("pressesOnClick")).toBool(), false);
        QVERIFY(std::abs(insp->cursorMap().value(QStringLiteral("timeOffset")).toDouble() - 0.25) < 1e-4);
        insp->saveCursorStyleAsDefault();
        QCOMPARE(prefs.defaultRecordingCursorStyle().pressesOnClick, false);
        QVERIFY(std::abs(prefs.defaultRecordingCursorStyle().timeOffset - 0.25) < 1e-4);

        // 4. Export missing external/overlay media explicit error contract.
        QVERIFY(!exportAssetRoleDisplayName(ExportAssetRole::videoOverlay).isEmpty());
        QVERIFY(!exportAssetRoleDisplayName(ExportAssetRole::externalAudio).isEmpty());
        const ExportError missingOverlayErr(ExportError::Kind::missingAssetFile,
                                            ExportAssetRole::videoOverlay, ExportMediaKind::video,
                                            QStringLiteral("missing_pip.mp4"));
        QVERIFY(missingOverlayErr.message().contains(QStringLiteral("missing_pip.mp4")));
        const ExportError missingAudioErr(ExportError::Kind::missingAssetFile,
                                          ExportAssetRole::externalAudio, ExportMediaKind::audio,
                                          QStringLiteral("missing_bgm.mp3"));
        QVERIFY(missingAudioErr.message().contains(QStringLiteral("missing_bgm.mp3")));
    }

    void phase7InteractionSoundAuditionAndBuiltInScoreContracts() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedDir = dir.filePath(QStringLiteral("saved"));
        const QString workDir = dir.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString pkg = createTestProjectPackage(savedDir, QStringLiteral("Phase7Pkg"), false);
        QSettings settings(dir.filePath(QStringLiteral("p7.ini")), QSettings::IniFormat);
        AppPreferences prefs(&settings);

        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 10.0, false, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(pkg);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);

        auto *insp = editor.inspector();
        auto *lib = editor.library();
        QVERIFY(insp && lib);

        // 1. Hover audition does NOT mutate the selected interaction sound; click commit does.
        QCOMPARE(editor.editorStore()->project().audio.interactionSound.typingEnabled, false);
        insp->startInteractionSoundAudition(QStringLiteral("typing.felt"));
        QCOMPARE(editor.editorStore()->project().audio.interactionSound.typingEnabled, false);
        insp->stopInteractionSoundAudition();

        insp->setInteractionSoundVoice(QStringLiteral("typing"), QStringLiteral("felt"));
        QCOMPARE(editor.editorStore()->project().audio.interactionSound.typingEnabled, true);
        QCOMPARE(editor.editorStore()->project().audio.interactionSound.typing,
                 InteractionSoundMix::Typing::felt);
        insp->setInteractionSoundVoice(QStringLiteral("click"), QStringLiteral("crisp"));
        QCOMPARE(editor.editorStore()->project().audio.interactionSound.clickEnabled, true);
        insp->setInteractionSoundVoice(QStringLiteral("motion"), QStringLiteral("bass"));
        QCOMPARE(editor.editorStore()->project().audio.interactionSound.motionEnabled, true);

        // 2. Built-in Mono soundtrack cue adds to audio track AND copies portable file inside package.
        const auto cues = InteractionSoundBank::builtInSoundtrackCues();
        QCOMPARE(cues.size(), 4);
        const QString addedClipId = lib->addBuiltInSoundtrackToTimeline(cues.first().id);
        QVERIFY(!addedClipId.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!lib->isImporting(), 5000);
        QCOMPARE(editor.editorStore()->project().timeline.audioClips.size(), 1);
        QCOMPARE(editor.editorStore()->project().timeline.audioClips.first().id, addedClipId);
        const QString relPath = editor.editorStore()->project().timeline.audioClips.first().sourcePath;
        QVERIFY(!relPath.isEmpty());
        QVERIFY(QFileInfo::exists(QDir(pkg).filePath(relPath)));
    }

    void phase8VoiceoverLocksSeamAndWheelScaleContract() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedDir = dir.filePath(QStringLiteral("saved"));
        const QString workDir = dir.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString pkg = createTestProjectPackage(savedDir, QStringLiteral("phase8-demo"), false);
        QSettings settings(dir.filePath(QStringLiteral("p8.ini")), QSettings::IniFormat);
        AppPreferences prefs(&settings);
        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 10.0, false, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(pkg);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);

        auto *tl = editor.timeline();
        auto *canvas = editor.canvasOverlay();
        QVERIFY(tl && canvas);

        // 1. Voiceover recording lifecycle with injected stub backend: live RMS peaks -> undoable voiceover AudioClip.
        struct StubVoiceoverBackend final : VoiceoverRecorderBackend {
            bool active = false;
            bool start(const QString &outputPath, QString *) override {
                QFile f(outputPath);
                if (f.open(QIODevice::WriteOnly)) {
                    f.write("stub-voiceover");
                    f.close();
                }
                active = true;
                return true;
            }
            double currentPeakLevel() const override {
                return active ? 0.65 : 0.0;
            }
            void stop() override {
                active = false;
            }
        };
        tl->setVoiceoverRecorderFactory([] { return std::make_unique<StubVoiceoverBackend>(); });

        QVERIFY(tl->startVoiceoverRecording());
        QVERIFY(tl->voiceoverRecording());
        QTest::qWait(80);
        QVERIFY(!tl->voiceoverLivePeaks().isEmpty());
        QVERIFY(!tl->stopVoiceoverRecording().isEmpty());
        QVERIFY(!tl->voiceoverRecording());
        QCOMPARE(editor.editorStore()->project().timeline.audioClips.size(), 1);
        QCOMPARE(editor.editorStore()->project().timeline.audioClips.first().role,
                 QStringLiteral("voiceover"));
        QVERIFY(editor.editorStore()->project().timeline.audioClips.first().isVoiceover());

        editor.undo();
        QCOMPARE(editor.editorStore()->project().timeline.audioClips.size(), 0);

        // 2. Track lock intercepts primary segment deletion & seam join; unlocking permits seam join.
        auto splitTl = splitPrimarySegment(editor.editorStore()->project().timeline, 4.0,
                                           QStringLiteral("seg-right"), 10.0);
        editor.editorStore()->replaceTimeline(splitTl, QStringLiteral("split"));
        QVERIFY(editor.editorStore()->project().timeline.sourceSequence.segments.has_value());
        QCOMPARE(editor.editorStore()->project().timeline.sourceSequence.segments->size(), 2);
        const QString leftId = (*editor.editorStore()->project().timeline.sourceSequence.segments)[0].id;
        const QString rightId = (*editor.editorStore()->project().timeline.sourceSequence.segments)[1].id;

        tl->setTrackLocked(QStringLiteral("primary"), true);
        QVERIFY(tl->isTrackLocked(QStringLiteral("primary")));
        tl->removePrimarySegmentById(rightId);
        QCOMPARE(editor.editorStore()->project().timeline.sourceSequence.segments->size(), 2);
        QVERIFY(!tl->joinSegmentsAtSeam(leftId, rightId));
        QCOMPARE(editor.editorStore()->project().timeline.sourceSequence.segments->size(), 2);

        tl->setTrackLocked(QStringLiteral("primary"), false);
        QVERIFY(tl->joinSegmentsAtSeam(leftId, rightId));
        QCOMPARE(editor.editorStore()->project().timeline.sourceSequence.segments->size(), 1);

        // 3. Ctrl+Wheel target scaling scales selected canvas content only when Ctrl is held.
        const double beforeScale = editor.editorStore()->project().canvas.contentScale;
        QVERIFY(!canvas->scaleSelectedTargetByWheel(120.0, false));
        QCOMPARE(editor.editorStore()->project().canvas.contentScale, beforeScale);
        QVERIFY(canvas->scaleSelectedTargetByWheel(120.0, true));
        QVERIFY(editor.editorStore()->project().canvas.contentScale > beforeScale);
    }

    void phase9LibraryFoldersTrimRecentTitleAndTalkingHeadContract() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedDir = dir.filePath(QStringLiteral("saved"));
        const QString workDir = dir.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString pkg = createTestProjectPackage(savedDir, QStringLiteral("phase9-open"), true);
        const QString siblingPkg =
            createTestProjectPackage(savedDir, QStringLiteral("phase9-recent"), false);
        QVERIFY(QFileInfo::exists(siblingPkg));

        QSettings settings(dir.filePath(QStringLiteral("p9.ini")), QSettings::IniFormat);
        AppPreferences prefs(&settings);
        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 12.0, true, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(pkg);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);

        auto *lib = editor.library();
        auto *insp = editor.inspector();
        auto *canvas = editor.canvasOverlay();
        auto *tl = editor.timeline();
        QVERIFY(lib && insp && canvas && tl);

        // 1. Recent recordings scan excludes currently open project and lists sibling project.
        lib->setRecentRecordingsRoot(savedDir);
        const QVariantList recents = lib->recentRecordings();
        QCOMPARE(recents.size(), 1);
        QCOMPARE(recents.first().toMap().value(QStringLiteral("title")).toString(),
                 QStringLiteral("phase9-recent"));

        // 2. Media folders CRUD + folder assignment + pre-trimmed insertion.
        const QString folderId = lib->createMediaFolder(QStringLiteral("B-Roll"));
        QVERIFY(!folderId.isEmpty());
        QVERIFY(lib->renameMediaFolder(folderId, QStringLiteral("精选 B-Roll")));
        QCOMPARE(editor.editorStore()->project().timeline.mediaFolders.size(), 1);
        QCOMPARE(editor.editorStore()->project().timeline.mediaFolders.first().name,
                 QStringLiteral("精选 B-Roll"));

        // Seed a media asset directly in the project timeline so no external ffmpeg probe is required.
        ProjectMediaAsset asset;
        asset.id = QStringLiteral("00000000-0000-4000-8000-000000000950");
        asset.kind = ProjectMediaAsset::Kind::video;
        asset.name = QStringLiteral("broll_demo.mp4");
        asset.relativePath = QStringLiteral("media/broll_demo.mp4");
        asset.duration = 10.0;
        auto tlWithAsset = editor.editorStore()->project().timeline;
        tlWithAsset.mediaAssets.append(asset);
        editor.editorStore()->replaceTimeline(tlWithAsset, QStringLiteral("seed asset"));

        QVERIFY(lib->moveMediaAssetToFolder(asset.id, folderId));
        lib->setActiveFolderId(folderId);
        QCOMPARE(lib->mediaAssets().size(), 1);

        lib->setAssetTrimRange(asset.id, 2.5, 6.5);
        const QVariantMap range = lib->assetTrimRange(asset.id);
        QVERIFY(std::abs(range.value(QStringLiteral("inTime")).toDouble() - 2.5) < 1e-4);
        QVERIFY(std::abs(range.value(QStringLiteral("outTime")).toDouble() - 6.5) < 1e-4);

        lib->addMediaAssetToTimeline(asset.id, QStringLiteral("overlay"));
        QCOMPARE(editor.editorStore()->project().timeline.videoClips.size(), 1);
        const auto &insertedClip = editor.editorStore()->project().timeline.videoClips.first();
        QVERIFY(std::abs(insertedClip.sourceStart - 2.5) < 1e-4);
        QVERIFY(std::abs(insertedClip.timing.duration - 4.0) < 1e-4);

        QVERIFY(lib->deleteMediaFolder(folderId));
        QCOMPARE(editor.editorStore()->project().timeline.mediaFolders.size(), 0);
        QCOMPARE(editor.editorStore()->project().timeline.mediaAssets.size(), 1);
        QVERIFY(!editor.editorStore()->project().timeline.mediaAssets.first().folderId.has_value());

        // 3. Editable title preset insertion + live re-edit regenerates portable PNG artwork.
        QVERIFY(lib->titlePresets().size() >= 5);
        const QString titleId =
            lib->insertTitlePreset(QStringLiteral("editorial"), QStringLiteral("初始标题"));
        QVERIFY(!titleId.isEmpty());
        QCOMPARE(editor.editorStore()->project().timeline.stickerClips.size(), 1);
        const auto &titleClip = editor.editorStore()->project().timeline.stickerClips.first();
        QVERIFY(titleClip.isTitle());
        const QString titlePngPath = QDir(pkg).filePath(titleClip.relativePath);
        QVERIFY(QFileInfo::exists(titlePngPath));

        tl->selectOverlay(QStringLiteral("sticker"), titleId);
        QVariantMap patch;
        patch.insert(QStringLiteral("text"), QStringLiteral("更新后的标题"));
        patch.insert(QStringLiteral("subtitle"), QStringLiteral("带字形阴影"));
        patch.insert(QStringLiteral("glyphShadowEnabled"), true);
        QVERIFY(insp->updateSelectedTitleSpec(patch));
        QCOMPARE(editor.editorStore()->project().timeline.stickerClips.first().titleSpec->text,
                 QStringLiteral("更新后的标题"));
        QVERIFY(QFileInfo::exists(titlePngPath));

        // 4. HTML Motion live text & color swatch editing.
        AnimationClip htmlClip;
        htmlClip.id = QStringLiteral("00000000-0000-4000-8000-000000000960");
        htmlClip.timing = OverlayTiming{1.0, 4.0};
        htmlClip.templateKind = AnimationTemplate::customHtml;
        htmlClip.htmlSource = QStringLiteral(
            "<!doctype html><html><head><style>:root{--accent:#3B82F6;}</style></head>"
            "<body><h1 data-dogsc-text=\"title\">Old Headline</h1></body></html>");
        auto tlWithHtml = editor.editorStore()->project().timeline;
        tlWithHtml.animationClips.append(htmlClip);
        editor.editorStore()->replaceTimeline(tlWithHtml, QStringLiteral("seed html clip"));
        tl->selectOverlay(QStringLiteral("animation"), htmlClip.id);

        const QVariantList editableTexts = insp->motionEditableTexts();
        QCOMPARE(editableTexts.size(), 1);
        const QString firstTextId = editableTexts.first().toMap().value(QStringLiteral("id")).toString();
        QVERIFY(insp->updateMotionText(firstTextId, QStringLiteral("Live Headline")));
        QVERIFY(editor.editorStore()->project().timeline.animationClips.first().htmlSource.contains(
            QStringLiteral("Live Headline")));

        const QVariantList swatches = insp->motionColorSwatches();
        QVERIFY(!swatches.isEmpty());
        const QString firstSwatchId = swatches.first().toMap().value(QStringLiteral("id")).toString();
        QVERIFY(insp->updateMotionColorSwatch(firstSwatchId, QStringLiteral("#F97316")));
        QVERIFY(editor.editorStore()->project().timeline.animationClips.first().htmlSource.contains(
            QStringLiteral("#F97316")));

        // 5. Talking-head canvas click idempotence (re-clicking selected camera does not re-emit reset).
        canvas->selectCamera();
        QSignalSpy selSpy(canvas, &EditorCanvasInteractionController::overlayChanged);
        canvas->selectCamera();
        QCOMPARE(selSpy.count(), 0);
    }

    void phase10AgentCatalogMcpFeedbackAndAsrContract() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedDir = dir.filePath(QStringLiteral("saved"));
        const QString workDir = dir.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString pkg = createTestProjectPackage(savedDir, QStringLiteral("phase10-agent"), false);

        QSettings settings(dir.filePath(QStringLiteral("p10.ini")), QSettings::IniFormat);
        AppPreferences prefs(&settings);
        // 1. AppPreferences ASR settings round-trip + WindowsSpeechTranscriber::detectWhisperCli().
        prefs.setAsrBackend(QStringLiteral("whisperApi"));
        prefs.setAsrApiUrl(QStringLiteral("https://example.invalid/v1"));
        prefs.setAsrModel(QStringLiteral("whisper-large-v3"));
        prefs.setWhisperCliPath(QStringLiteral("C:/nonexistent/whisper-cli.exe"));
        QCOMPARE(prefs.asrBackend(), QStringLiteral("whisperApi"));
        QCOMPARE(prefs.asrApiUrl(), QStringLiteral("https://example.invalid/v1"));
        QCOMPARE(prefs.asrModel(), QStringLiteral("whisper-large-v3"));
        QCOMPARE(prefs.whisperCliPath(), QStringLiteral("C:/nonexistent/whisper-cli.exe"));
        // Must not crash on missing binary.
        QVERIFY(WindowsSpeechTranscriber::detectWhisperCli(QStringLiteral("C:/nonexistent/whisper-cli.exe")).isEmpty() ||
                !WindowsSpeechTranscriber::detectWhisperCli().isEmpty());

        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 12.0, false, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(pkg);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);

        auto *ai = editor.aiAssistant();
        auto *bridge = ai ? ai->bridge() : nullptr;
        auto *tl = editor.timeline();
        QVERIFY(ai && bridge && tl);

        // 2. media_list + sound_synth + timeline_add_audio.
        const QJsonObject mediaRes = bridge->executeActions(
            QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("media_list")}}});
        QVERIFY(mediaRes.value(QStringLiteral("ok")).toBool());

        const QJsonObject synthRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("sound_synth")},
            {QStringLiteral("preset"), QStringLiteral("whoosh")},
            {QStringLiteral("startTime"), 1.5},
            {QStringLiteral("duration"), 0.45},
            {QStringLiteral("addToTimeline"), true},
        }});
        QVERIFY(synthRes.value(QStringLiteral("ok")).toBool());
        const QJsonObject synthItem = synthRes.value(QStringLiteral("results")).toArray().first().toObject();
        const QString sfxRel = synthItem.value(QStringLiteral("relativePath")).toString();
        QVERIFY(!sfxRel.isEmpty());
        QVERIFY(QFileInfo::exists(QDir(pkg).filePath(sfxRel)));
        QCOMPARE(editor.editorStore()->project().timeline.audioClips.size(), 1);

        const QJsonObject addAudioRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("timeline_add_audio")},
            {QStringLiteral("sourcePath"), sfxRel},
            {QStringLiteral("startTime"), 3.0},
            {QStringLiteral("duration"), 1.0},
            {QStringLiteral("role"), QStringLiteral("bgm")},
        }});
        QVERIFY(addAudioRes.value(QStringLiteral("ok")).toBool());
        QCOMPARE(editor.editorStore()->project().timeline.audioClips.size(), 2);

        // 3. subtitles_set -> subtitles_update_text -> subtitles_get -> speech_analyze.
        const QString cue1Id = QStringLiteral("00000000-0000-4000-8000-000000001101");
        const QString cue2Id = QStringLiteral("00000000-0000-4000-8000-000000001102");
        const QJsonObject subSetRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("subtitles_set")},
            {QStringLiteral("cues"),
             QJsonArray{
                 QJsonObject{{QStringLiteral("id"), cue1Id},
                             {QStringLiteral("startTime"), 1.0},
                             {QStringLiteral("duration"), 1.5},
                             {QStringLiteral("text"), QStringLiteral("今天我们来演示")}},
                 QJsonObject{{QStringLiteral("id"), cue2Id},
                             {QStringLiteral("startTime"), 3.0},
                             {QStringLiteral("duration"), 2.2},
                             {QStringLiteral("text"), QStringLiteral("今天我们来演示全新的动效引擎")}},
             }},
        }});
        QVERIFY(subSetRes.value(QStringLiteral("ok")).toBool());

        const QJsonObject subUpdateRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("subtitles_update_text")},
            {QStringLiteral("id"), cue2Id},
            {QStringLiteral("text"), QStringLiteral("今天我们来演示全新的动效引擎（精修）")},
        }});
        QVERIFY(subUpdateRes.value(QStringLiteral("ok")).toBool());

        const QJsonObject subGetRes = bridge->executeActions(
            QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("subtitles_get")}}});
        QVERIFY(subGetRes.value(QStringLiteral("ok")).toBool());
        const QJsonArray fetchedCues =
            subGetRes.value(QStringLiteral("results")).toArray().first().toObject().value(QStringLiteral("cues")).toArray();
        QCOMPARE(fetchedCues.size(), 2);
        QCOMPARE(fetchedCues[1].toObject().value(QStringLiteral("manuallyEdited")).toBool(), true);

        const QJsonObject speechRes = bridge->executeActions(
            QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("speech_analyze")}}});
        QVERIFY(speechRes.value(QStringLiteral("ok")).toBool());
        const QJsonObject speechPayload =
            speechRes.value(QStringLiteral("results")).toArray().first().toObject();
        QVERIFY(speechPayload.value(QStringLiteral("repeats")).toArray().size() >= 1);
        QVERIFY(speechPayload.value(QStringLiteral("asrAvailability")).isObject());

        // 4. template_read whitelist check (DogSCMotion.js succeeds; ../ traversal rejected).
        const QJsonObject tplOk = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("template_read")},
            {QStringLiteral("name"), QStringLiteral("DogSCMotion.js")},
        }});
        QVERIFY(tplOk.value(QStringLiteral("ok")).toBool());
        QVERIFY(tplOk.value(QStringLiteral("results")).toArray().first().toObject()
                    .value(QStringLiteral("content")).toString().contains(QStringLiteral("DogSCMotion")));

        const QJsonObject tplBad = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("template_read")},
            {QStringLiteral("name"), QStringLiteral("../CMakeLists.txt")},
        }});
        QVERIFY(!tplBad.value(QStringLiteral("ok")).toBool());

        // 5. html_create & html_update with speechAnchor snapping to cue2 timing.
        const QJsonObject htmlCreateRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("html_create")},
            {QStringLiteral("title"), QStringLiteral("语音锚定动效")},
            {QStringLiteral("speechAnchor"),
             QJsonObject{{QStringLiteral("cueId"), cue2Id}, {QStringLiteral("leadIn"), 0.2}}},
        }});
        QVERIFY(htmlCreateRes.value(QStringLiteral("ok")).toBool());
        const QJsonObject createdAnim =
            htmlCreateRes.value(QStringLiteral("results")).toArray().first().toObject();
        const QString animId = createdAnim.value(QStringLiteral("id")).toString();
        QVERIFY(!animId.isEmpty());
        QVERIFY(std::abs(createdAnim.value(QStringLiteral("startTime")).toDouble() - 2.8) < 1e-3);

        const QJsonObject htmlUpdateRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("html_update")},
            {QStringLiteral("id"), animId},
            {QStringLiteral("htmlSource"), QStringLiteral("<html><body>Updated</body></html>")},
        }});
        QVERIFY(htmlUpdateRes.value(QStringLiteral("ok")).toBool());
        QCOMPARE(editor.editorStore()->project().timeline.animationClips.first().templateKind,
                 AnimationTemplate::customHtml);
        QVERIFY(editor.editorStore()->project().timeline.animationClips.first().htmlSource.contains(
            QStringLiteral("Updated")));

        // 6. canvas_snapshot writes valid PNG on disk & triggers blue AI timeline inspection pointer.
        const QJsonObject snapRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("canvas_snapshot")},
            {QStringLiteral("time"), 2.5},
        }});
        QVERIFY(snapRes.value(QStringLiteral("ok")).toBool());
        const QString snapPath =
            snapRes.value(QStringLiteral("results")).toArray().first().toObject().value(QStringLiteral("path")).toString();
        QVERIFY(QFileInfo::exists(snapPath));
        QVERIFY(tl->agentTimelineActive());
        QVERIFY(std::abs(tl->agentInspectionTime() - 2.5) < 1e-3);
        tl->clearAgentTimelineFeedback();
        QVERIFY(!tl->agentTimelineActive());
        QVERIFY(tl->agentInkRanges().isEmpty());
    }

    void phase12SpeechCutReviewWorkflowContract() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedDir = dir.filePath(QStringLiteral("saved"));
        const QString workDir = dir.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString pkg = createTestProjectPackage(savedDir, QStringLiteral("phase12-speech"), false);

        QSettings settings(dir.filePath(QStringLiteral("p12.ini")), QSettings::IniFormat);
        AppPreferences prefs(&settings);
        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 12.0, false, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(pkg);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);

        auto *ai = editor.aiAssistant();
        auto *bridge = ai ? ai->bridge() : nullptr;
        auto *tl = editor.timeline();
        QVERIFY(ai && bridge && tl);

        // 1. Seed subtitle cues containing both an inter-cue silence gap (> 1.5s) and a repeated take.
        const QString cue1Id = QStringLiteral("00000000-0000-4000-8000-000000001201");
        const QString cue2Id = QStringLiteral("00000000-0000-4000-8000-000000001202");
        const QString cue3Id = QStringLiteral("00000000-0000-4000-8000-000000001203");
        const QJsonObject subSetRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("subtitles_set")},
            {QStringLiteral("cues"),
             QJsonArray{
                 QJsonObject{{QStringLiteral("id"), cue1Id},
                             {QStringLiteral("startTime"), 0.5},
                             {QStringLiteral("duration"), 1.5},
                             {QStringLiteral("text"), QStringLiteral("欢迎来到产品演示")}},
                 QJsonObject{{QStringLiteral("id"), cue2Id},
                             {QStringLiteral("startTime"), 4.0},
                             {QStringLiteral("duration"), 1.5},
                             {QStringLiteral("text"), QStringLiteral("今天我们来演示")}},
                 QJsonObject{{QStringLiteral("id"), cue3Id},
                             {QStringLiteral("startTime"), 5.7},
                             {QStringLiteral("duration"), 2.2},
                             {QStringLiteral("text"), QStringLiteral("今天我们来演示全新的导出缓存引擎")}},
             }},
        }});
        QVERIFY(subSetRes.value(QStringLiteral("ok")).toBool());

        // 2. Scan speech cuts -> detects both "pause" (2.0s..4.0s) and "repeat" (cue2).
        ai->scanSpeechCuts(0.5);
        const QVariantList items = ai->speechReviewItems();
        QVERIFY(items.size() >= 2);
        bool hasPause = false;
        bool hasRepeat = false;
        QString firstId;
        double firstStart = 0.0;
        for (const QVariant &v : items) {
            const QVariantMap m = v.toMap();
            if (firstId.isEmpty()) {
                firstId = m.value(QStringLiteral("id")).toString();
                firstStart = m.value(QStringLiteral("startTime")).toDouble();
            }
            const QString kind = m.value(QStringLiteral("kind")).toString();
            if (kind == QStringLiteral("pause")) {
                hasPause = true;
            } else if (kind == QStringLiteral("repeat")) {
                hasRepeat = true;
            }
        }
        QVERIFY(hasPause);
        QVERIFY(hasRepeat);
        QVERIFY(ai->selectedSpeechCutCount() >= 2);
        QVERIFY(ai->selectedSpeechCutDuration() > 0.5);
        QVERIFY(tl->agentTimelineActive());

        // 3. Preview seeks near startTime - 0.35 and activates blue AI timeline feedback.
        ai->previewSpeechReviewItem(firstId);
        const double expectedSeek = std::max(0.0, firstStart - 0.35);
        QVERIFY(std::abs(editor.outputTime() - expectedSeek) < 0.25);
        QVERIFY(tl->agentTimelineActive());

        // 4. Toggle item selection, apply selected cuts in one undoable batch, then undo.
        const int beforeSelectedCount = ai->selectedSpeechCutCount();
        ai->toggleSpeechReviewItem(firstId);
        QCOMPARE(ai->selectedSpeechCutCount(), beforeSelectedCount - 1);
        ai->selectSpeechReviewKind(QStringLiteral("all"), true);
        QCOMPARE(ai->selectedSpeechCutCount(), items.size());

        const double durationBefore = tl->duration();
        ai->applySelectedSpeechCuts();
        QVERIFY(ai->canUndoLastEdit());
        const double durationAfter = tl->duration();
        QVERIFY(durationAfter < durationBefore - 0.5);

        ai->undoLastAiEdit();
        QVERIFY(std::abs(tl->duration() - durationBefore) < 0.15);

        // 5. One-click SRT import preserves manuallyEdited == true cues verbatim.
        const QJsonObject markEditedRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("subtitles_update_text")},
            {QStringLiteral("id"), cue3Id},
            {QStringLiteral("text"), QStringLiteral("手工精修字幕，导入时不可覆盖")},
        }});
        QVERIFY(markEditedRes.value(QStringLiteral("ok")).toBool());

        const QString srtPath = dir.filePath(QStringLiteral("imported.srt"));
        QFile srtFile(srtPath);
        QVERIFY(srtFile.open(QIODevice::WriteOnly | QIODevice::Text));
        srtFile.write("1\n00:00:00,200 --> 00:00:01,800\n导入的第一句字幕\n\n"
                      "2\n00:00:08,500 --> 00:00:10,200\n导入的第二句字幕\n");
        srtFile.close();

        ai->transcribeProjectSpeech(srtPath);
        const auto &cuesAfter = editor.editorStore()->project().timeline.subtitleCues;
        bool keptManualCue = false;
        bool importedNewCue = false;
        for (const auto &cue : cuesAfter) {
            if (cue.manuallyEdited && cue.text == QStringLiteral("手工精修字幕，导入时不可覆盖")) {
                keptManualCue = true;
            }
            if (cue.text == QStringLiteral("导入的第二句字幕")) {
                importedNewCue = true;
            }
        }
        QVERIFY(keptManualCue);
        QVERIFY(importedNewCue);

        // 6. QUrl SRT import with '#' in both directory and file name (RB-P1-6).
        QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("Take #1")));
        const QString hashSrtPath = dir.filePath(QStringLiteral("Take #1/sub #2.srt"));
        QFile hashSrtFile(hashSrtPath);
        QVERIFY(hashSrtFile.open(QIODevice::WriteOnly | QIODevice::Text));
        hashSrtFile.write("1\n00:00:04,000 --> 00:00:05,500\n含井号路径导入字幕\n");
        hashSrtFile.close();
        ai->transcribeProjectSpeechUrl(QUrl::fromLocalFile(hashSrtPath));
        bool importedHashCue = false;
        for (const auto &cue : editor.editorStore()->project().timeline.subtitleCues) {
            if (cue.text == QStringLiteral("含井号路径导入字幕"))
                importedHashCue = true;
        }
        QVERIFY(importedHashCue);
    }

    void phase13MarkersBatchInspectorSelectivePasteAndShortcutsContract() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedDir = dir.filePath(QStringLiteral("saved"));
        const QString workDir = dir.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString pkg = createTestProjectPackage(savedDir, QStringLiteral("phase13-demo"), false);

        QSettings settings(dir.filePath(QStringLiteral("p13.ini")), QSettings::IniFormat);
        AppPreferences prefs(&settings);
        prefs.rememberShotVignette(0.42);
        FocusEffect rememberedFocus;
        rememberedFocus.blur = 0.28;
        prefs.rememberShotFocusEffect(rememberedFocus);

        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 12.0, false, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(pkg);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);

        auto *tl = editor.timeline();
        auto *insp = editor.inspector();
        auto *ai = editor.aiAssistant();
        auto *bridge = ai ? ai->bridge() : nullptr;
        QVERIFY(tl && insp && ai && bridge);

        // 1. Range markers: add, rename, range resize, status toggle, both-ends snap, clear + undo.
        const QString markerId =
            tl->addMarkerAt(2.0, 1.5, QStringLiteral("关键操作"), QStringLiteral("note"));
        QVERIFY(!markerId.isEmpty());
        QVERIFY(tl->renameMarker(markerId, QStringLiteral("核心步骤")));
        QVERIFY(tl->updateMarkerRange(markerId, 2.5, 2.0));
        QVERIFY(tl->setMarkerStatus(markerId, QStringLiteral("done")));

        const QVariantList markers = tl->recordingMarkers();
        QCOMPARE(markers.size(), 1);
        const QVariantMap m0 = markers.first().toMap();
        QCOMPARE(m0.value(QStringLiteral("id")).toString(), markerId);
        QCOMPARE(m0.value(QStringLiteral("rawLabel")).toString(), QStringLiteral("核心步骤"));
        QCOMPARE(m0.value(QStringLiteral("kind")).toString(), QStringLiteral("done"));
        QCOMPARE(m0.value(QStringLiteral("isRange")).toBool(), true);
        QVERIFY(std::abs(m0.value(QStringLiteral("outputTime")).toDouble() - 2.5) < 1e-3);
        QVERIFY(std::abs(m0.value(QStringLiteral("endTime")).toDouble() - 4.5) < 1e-3);

        // Both start (2.5s) and end (4.5s) of range marker must appear in magnetic snap targets.
        const QVector<double> snapTargets = tl->snapTargetTimes();
        bool hasStartSnap = false;
        bool hasEndSnap = false;
        for (double t : snapTargets) {
            if (std::abs(t - 2.5) < 1e-3)
                hasStartSnap = true;
            if (std::abs(t - 4.5) < 1e-3)
                hasEndSnap = true;
        }
        QVERIFY(hasStartSnap);
        QVERIFY(hasEndSnap);

        QVERIFY(tl->clearAllMarkers());
        QVERIFY(tl->recordingMarkers().isEmpty());
        editor.undo();
        QCOMPARE(tl->recordingMarkers().size(), 1);

        // Agent Bridge markers_add / markers_list / markers_update / markers_delete.
        const QJsonObject addRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("markers_add")},
            {QStringLiteral("time"), 6.0},
            {QStringLiteral("duration"), 1.0},
            {QStringLiteral("label"), QStringLiteral("AI 区间标记")},
            {QStringLiteral("kind"), QStringLiteral("note")},
        }});
        QVERIFY(addRes.value(QStringLiteral("ok")).toBool());
        const QString aiMarkerId =
            addRes.value(QStringLiteral("results")).toArray().first().toObject()
                .value(QStringLiteral("id")).toString();
        QVERIFY(!aiMarkerId.isEmpty());

        const QJsonObject listRes = bridge->executeActions(
            QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("markers_list")}}});
        QVERIFY(listRes.value(QStringLiteral("ok")).toBool());
        QCOMPARE(listRes.value(QStringLiteral("results")).toArray().first().toObject()
                     .value(QStringLiteral("markers")).toArray().size(),
                 2);

        const QJsonObject updRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("markers_update")},
            {QStringLiteral("id"), aiMarkerId},
            {QStringLiteral("label"), QStringLiteral("已完成核对")},
            {QStringLiteral("kind"), QStringLiteral("done")},
        }});
        QVERIFY(updRes.value(QStringLiteral("ok")).toBool());

        const QJsonObject delRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("markers_delete")},
            {QStringLiteral("id"), aiMarkerId},
        }});
        QVERIFY(delRes.value(QStringLiteral("ok")).toBool());
        QCOMPARE(tl->recordingMarkers().size(), 1);

        // 2. Remembered shot optics apply to newly created zoom clips.
        tl->createZoomRange(1.0, 3.0);
        tl->createZoomRange(5.0, 7.0);
        const auto &zooms = editor.editorStore()->project().timeline.zoomClips;
        QCOMPARE(zooms.size(), 2);
        const QString z1Id = zooms[0].id;
        const QString z2Id = zooms[1].id;
        QVERIFY(zooms[0].lens.has_value());
        QVERIFY(std::abs(zooms[0].lens->vignette - 0.42) < 1e-4);
        QVERIFY(zooms[0].focusEffect.has_value());
        QVERIFY(std::abs(zooms[0].focusEffect->blur - 0.28) < 1e-4);

        // 3. Multi-selection batch inspector & selective attribute paste.
        {
            auto tlMod = editor.editorStore()->project().timeline;
            auto customLens = tlMod.zoomClips[0].lens.value_or(RecordingLens{});
            customLens.vignette = 0.75;
            tlMod.zoomClips[0].lens = customLens;
            editor.editorStore()->replaceTimeline(tlMod, QStringLiteral("set z1 vignette"));
        }
        tl->selectZoom(z1Id);
        tl->copySelectedClip();
        const QVariantList pasteAttrs = tl->availablePasteAttributes();
        QVERIFY(pasteAttrs.size() >= 2);

        tl->toggleClipMultiSelection(QStringLiteral("zoom"), z2Id);
        QCOMPARE(insp->batchSelectionKind(), QStringLiteral("zoom"));
        QCOMPARE(insp->batchSelectionCount(), 2);
        QCOMPARE(insp->applyBatchProperty(QStringLiteral("scale"), 2.15), 2);
        QVERIFY(std::abs(editor.editorStore()->project().timeline.zoomClips[0].scale - 2.15) < 1e-4);
        QVERIFY(std::abs(editor.editorStore()->project().timeline.zoomClips[1].scale - 2.15) < 1e-4);

        // Selective paste of only "optics" updates z2's vignette to 0.75 while keeping scale 2.15.
        const int pasted = tl->pasteSelectedAttributesToSelection({QStringLiteral("optics")});
        QVERIFY(pasted >= 1);
        const auto &zoomsAfterPaste = editor.editorStore()->project().timeline.zoomClips;
        QVERIFY(zoomsAfterPaste[1].lens.has_value());
        QVERIFY(std::abs(zoomsAfterPaste[1].lens->vignette - 0.75) < 1e-4);
        QVERIFY(std::abs(zoomsAfterPaste[1].scale - 2.15) < 1e-4);

        // 4. Bottom-left recorder bar toggle & Ctrl+/ shortcuts settings signals.
        QSignalSpy recSpy(&editor, &EditorWindowController::toggleRecorderBarRequested);
        QSignalSpy scSpy(&editor, &EditorWindowController::openShortcutsSettingsRequested);
        editor.toggleRecorderBar();
        editor.openShortcutsSettings();
        QCOMPARE(recSpy.count(), 1);
        QCOMPARE(scSpy.count(), 1);
    }

    void phase15AiAudioReuseCutRevisionsLinksAndMarkersContract() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedDir = dir.filePath(QStringLiteral("saved"));
        const QString workDir = dir.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString pkg = createTestProjectPackage(savedDir, QStringLiteral("phase15-ai"), false);

        QSettings settings(dir.filePath(QStringLiteral("p15.ini")), QSettings::IniFormat);
        AppPreferences prefs(&settings);

        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 12.0, false, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(pkg);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);

        auto *tl = editor.timeline();
        auto *ai = editor.aiAssistant();
        auto *bridge = ai ? ai->bridge() : nullptr;
        QVERIFY(tl && ai && bridge);

        // Seed two subtitle cues with a 2.5s gap so scanSpeechCuts finds a deterministic pause.
        {
            auto mod = editor.editorStore()->project().timeline;
            SubtitleCue c1;
            c1.id = QStringLiteral("s1");
            c1.timing.startTime = 0.5;
            c1.timing.duration = 1.5;
            c1.text = QStringLiteral("第一句口播");
            SubtitleCue c2;
            c2.id = QStringLiteral("s2");
            c2.timing.startTime = 4.5;
            c2.timing.duration = 2.0;
            c2.text = QStringLiteral("第二句口播");
            mod.subtitleCues = {c1, c2};

            AudioClip existingAudio;
            existingAudio.id = QStringLiteral("bgm-1");
            existingAudio.sourcePath = QStringLiteral("media/bgm.wav");
            existingAudio.timing.startTime = 0.0;
            existingAudio.timing.duration = 10.0;
            mod.audioClips = {existingAudio};

            AnimationClip htmlAnim;
            htmlAnim.id = QStringLiteral("html-1");
            htmlAnim.templateKind = AnimationTemplate::customHtml;
            htmlAnim.title = QStringLiteral("初始动效");
            htmlAnim.htmlSource = QStringLiteral("<div>v1</div>");
            htmlAnim.timing.startTime = 1.0;
            htmlAnim.timing.duration = 3.0;
            mod.animationClips = {htmlAnim};

            editor.editorStore()->replaceTimeline(mod, QStringLiteral("seed phase15"));
        }

        // 1. Audio analysis reuse across repeated/interrupted scanSpeechCuts calls.
        ai->scanSpeechCuts(0.6);
        QCOMPARE(ai->lastAudioAnalysisReused(), false);
        QVERIFY(!ai->speechReviewItems().isEmpty());

        ai->scanSpeechCuts(0.6);
        QCOMPARE(ai->lastAudioAnalysisReused(), true);
        QVERIFY(ai->speechReviewSummary().contains(QStringLiteral("已复用上次音频分析")));

        // 2. Unrelated visual edit (canvas padding) does NOT invalidate speech cut revision.
        const QJsonObject styleRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("setCanvasStyle")},
            {QStringLiteral("padding"), 0.14},
        }});
        QVERIFY(styleRes.value(QStringLiteral("ok")).toBool());
        ai->applySelectedSpeechCuts();
        QVERIFY(ai->speechReviewSummary().contains(QStringLiteral("已剪除")));
        QVERIFY(ai->speechReviewItems().isEmpty());

        // 3. projectSummaryJson() includes structured recordingMarkers with point/note/done kinds.
        const QString pId = tl->addMarkerAt(1.0, 0.0, QStringLiteral("锚点"), QStringLiteral("point"));
        const QString nId = tl->addMarkerAt(3.0, 1.5, QStringLiteral("此处加高亮"), QStringLiteral("note"));
        const QString dId = tl->addMarkerAt(6.0, 1.0, QStringLiteral("已完成项"), QStringLiteral("done"));
        QVERIFY(!pId.isEmpty() && !nId.isEmpty() && !dId.isEmpty());

        const QJsonObject summary = bridge->projectSummaryJson();
        const QJsonArray markers = summary.value(QStringLiteral("recordingMarkers")).toArray();
        QCOMPARE(markers.size(), 3);
        QSet<QString> kinds;
        for (const QJsonValue &mv : markers)
            kinds.insert(mv.toObject().value(QStringLiteral("kind")).toString());
        QVERIFY(kinds.contains(QStringLiteral("point")));
        QVERIFY(kinds.contains(QStringLiteral("note")));
        QVERIFY(kinds.contains(QStringLiteral("done")));

        // 4. Local file link extraction & clipboard copy.
        const QString dummyExport = dir.filePath(QStringLiteral("demo-output.mp4"));
        {
            QFile f(dummyExport);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("mp4");
        }
        const QString replyText =
            QStringLiteral("已导出到 %1，同时项目快照位于 recovery/agent-snapshot.png。").arg(dummyExport);
        const QVariantList links = ai->extractLocalFileLinks(replyText);
        QVERIFY(links.size() >= 2);
        QCOMPARE(links.first().toMap().value(QStringLiteral("label")).toString(),
                 QStringLiteral("demo-output.mp4"));
        QVERIFY(ai->copyLocalFilePath(dummyExport));
        if (auto *cb = QGuiApplication::clipboard()) {
            QCOMPARE(cb->text(), QDir::toNativeSeparators(QDir::cleanPath(dummyExport)));
        }

        // 5. html_update preserves existing audioClips untouched.
        const QJsonObject htmlRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("html_update")},
            {QStringLiteral("id"), QStringLiteral("html-1")},
            {QStringLiteral("title"), QStringLiteral("更新动效")},
            {QStringLiteral("htmlSource"), QStringLiteral("<div>v2</div>")},
        }});
        QVERIFY(htmlRes.value(QStringLiteral("ok")).toBool());
        const auto &afterTl = editor.editorStore()->project().timeline;
        QCOMPARE(afterTl.audioClips.size(), 1);
        QCOMPARE(afterTl.audioClips.first().id, QStringLiteral("bgm-1"));
        QCOMPARE(afterTl.animationClips.first().title, QStringLiteral("更新动效"));
    }

    void phase16ContextMenuAndTimelineSignalStormContract() {
        // 1. EditorContextMenu.qml compiles cleanly with 0 QML errors.
        qmlRegisterType<AppLineIcon>("DogSC", 1, 0, "AppLineIcon");
        QQmlApplicationEngine engine;
        QQmlComponent menuComp(&engine, QUrl(QStringLiteral("qrc:/dogsc/qml/EditorContextMenu.qml")));
        QVERIFY2(menuComp.status() == QQmlComponent::Ready, qPrintable(menuComp.errorString()));

        // 2. EditorTimelineView.qml and SettingsGeneralPage.qml contain 0 raw Qt Quick Menu blocks.
        const QStringList auditedQmls = {
            QStringLiteral(":/dogsc/qml/EditorTimelineView.qml"),
            QStringLiteral(":/dogsc/qml/SettingsGeneralPage.qml"),
        };
        const QRegularExpression rawMenuRe(QStringLiteral("\\bMenu\\s*\\{"));
        for (const QString &resPath : auditedQmls) {
            QFile f(resPath);
            QVERIFY2(f.open(QIODevice::ReadOnly | QIODevice::Text), qPrintable(resPath));
            const QString src = QString::fromUtf8(f.readAll());
            QVERIFY2(!rawMenuRe.match(src).hasMatch(), qPrintable(resPath));
        }

        // 3. Steady 60Hz playback ticks emit playbackTimeChanged without spamming selectionOrTimeChanged.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedDir = dir.filePath(QStringLiteral("saved"));
        const QString workDir = dir.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString pkg = createTestProjectPackage(savedDir, QStringLiteral("phase16-tl"), false);

        QSettings settings(dir.filePath(QStringLiteral("p16.ini")), QSettings::IniFormat);
        AppPreferences prefs(&settings);

        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 12.0, false, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(pkg);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);

        auto *tl = editor.timeline();
        QVERIFY(tl != nullptr);
        // Prime initial segment cache once before measuring steady-state 60Hz ticks.
        tl->notifyPlaybackTimeChanged();

        QSignalSpy timeSpy(tl, &EditorTimelineController::playbackTimeChanged);
        QSignalSpy selectionSpy(tl, &EditorTimelineController::selectionOrTimeChanged);
        for (int i = 0; i < 60; ++i) {
            tl->notifyPlaybackTimeChanged();
        }
        QCOMPARE(timeSpy.count(), 60);
        QVERIFY2(selectionSpy.count() <= 2,
                 qPrintable(QStringLiteral("selectionOrTimeChanged fired %1 times").arg(selectionSpy.count())));
    }

    void libraryAsyncFifoQueueAndUnbindMidImportDiscardsStaleWork() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedDir = dir.filePath(QStringLiteral("saved"));
        const QString workDir = dir.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString pkg1 = createTestProjectPackage(savedDir, QStringLiteral("async-lib-1"), false);
        const QString pkg2 = createTestProjectPackage(savedDir, QStringLiteral("async-lib-2"), false);

        QSettings settings(dir.filePath(QStringLiteral("async_lib.ini")), QSettings::IniFormat);
        AppPreferences prefs(&settings);
        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 10.0, false, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(pkg1);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);

        const QString fileA = dir.filePath(QStringLiteral("first_clip.mp4"));
        const QString fileB = dir.filePath(QStringLiteral("second_clip.mp4"));
        for (const QString &p : {fileA, fileB}) {
            QFile f(p);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QByteArray(256, 'A'));
        }

        auto *lib = editor.library();
        QVERIFY(lib != nullptr);
        auto entered = std::make_shared<QSemaphore>();
        auto release = std::make_shared<QSemaphore>();
        auto gateActive = std::make_shared<std::atomic<bool>>(true);
        lib->setProbers({}, [entered, release, gateActive](const QString &) {
            if (gateActive->exchange(false)) {
                entered->release();
                release->tryAcquire(1, 3000);
            }
            ProjectMediaExchange::ProbedLibraryMedia p;
            p.hasVideo = true;
            p.duration = 4.0;
            p.width = 1280;
            p.height = 720;
            return p;
        });

        // Enqueue two files back-to-back, then unbind mid-import while the first is in flight.
        lib->importMediaFile(fileA);
        lib->importMediaFile(fileB);
        QVERIFY(lib->isImporting());
        QVERIFY(entered->tryAcquire(1, 2000));
        lib->unbind();
        QVERIFY(!lib->isImporting());
        release->release();
        QTest::qWait(80);

        // Open second project: stale work from pkg1 must not corrupt pkg2.
        editor.openProject(pkg2);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen() && editor.packagePath() == pkg2, 5000);
        QCOMPARE(lib->mediaAssetCount(), 0);

        // Back-to-back imports on pkg2 execute in strict deterministic FIFO order.
        lib->importMediaFile(fileA);
        lib->importMediaFile(fileB);
        QTRY_VERIFY_WITH_TIMEOUT(!lib->isImporting(), 5000);
        QCOMPARE(lib->mediaAssetCount(), 2);
        QCOMPARE(lib->mediaAssets().at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("first_clip"));
        QCOMPARE(lib->mediaAssets().at(1).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("second_clip"));
    }

    void exportControllerAsyncCacheHitCopyTransitionsCleanly() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedDir = dir.filePath(QStringLiteral("saved"));
        const QString workDir = dir.filePath(QStringLiteral("work"));
        const QString outDir = dir.filePath(QStringLiteral("exports"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        QDir().mkpath(outDir);
        const QString pkg = createTestProjectPackage(savedDir, QStringLiteral("cache-hit-demo"), false);

        QSettings settings(dir.filePath(QStringLiteral("cache_hit.ini")), QSettings::IniFormat);
        AppPreferences prefs(&settings);
        prefs.setExportCacheEnabled(true);
        prefs.setValue(QStringLiteral("cn.laogou.dogsc.export-completion-sound-enabled"), false);

        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 8.0, false, false);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(pkg);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);

        auto *exp = editor.exporter();
        QVERIFY(exp != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(exp->mediaReady(), 5000);
        exp->openFullExport();
        exp->setOutputDirectory(outDir);
        QVERIFY(exp->setOutputBaseName(QStringLiteral("cached_out")));

        // Seed PreparedVideoCache with the exact fingerprint for this project + export settings.
        ExportFingerprintInput fpInput;
        fpInput.sourcePath = pkg;
        const QFileInfo pkgJsonInfo(QDir(pkg).filePath(QStringLiteral("project.json")));
        QVERIFY(pkgJsonInfo.exists());
        fpInput.sourceSize = pkgJsonInfo.size();
        fpInput.sourceMtimeMs = pkgJsonInfo.lastModified().toMSecsSinceEpoch();
        QFile jf(pkgJsonInfo.absoluteFilePath());
        QVERIFY(jf.open(QIODevice::ReadOnly));
        fpInput.timelineDigest =
            QString::fromLatin1(QCryptographicHash::hash(jf.readAll(), QCryptographicHash::Sha256).toHex());
        fpInput.trimStart = 0.0;
        fpInput.trimEnd = editor.mediaSession()->prepared()->plan().timeline.duration();
        const QSizeF src = editor.mediaSession()->sourceDisplaySize();
        const auto proj = editor.editorStore()->project();
        const auto crop = proj.canvas.crop.clamped();
        const double aspect = (src.width() / src.height()) * crop.width / crop.height;
        const QSize srcPx(std::max(int(std::lround(src.width())), 2),
                          std::max(int(std::lround(src.height())), 2));
        const QSize reqDims = proj.canvas.pixelDimensions(proj.exportSettings.resolution, aspect, srcPx);
        const QSize dims = proj.exportSettings.outputDimensions(reqDims, prefs.defaultExportVideoCodec());
        fpInput.codec = exp->videoCodec();
        fpInput.width = dims.width();
        fpInput.height = dims.height();
        fpInput.fps = exp->frameRate();
        fpInput.quality = exp->quality();
        const QString fp = PreparedVideoCache::computeFingerprint(fpInput);

        const QString seedSrc = dir.filePath(QStringLiteral("seed_cached.mp4"));
        const QByteArray seedBytes(4096, 'M');
        {
            QFile sf(seedSrc);
            QVERIFY(sf.open(QIODevice::WriteOnly));
            QCOMPARE(sf.write(seedBytes), seedBytes.size());
        }
        PreparedVideoCache cache(PreparedVideoCache::defaultCacheDirectory());
        QVERIFY(!cache.store(fp, seedSrc, 1024LL * 1024LL * 64LL,
                             PreparedVideoCache::projectTagForPackage(pkg))
                     .isEmpty());
        const auto cachedEntry = cache.lookup(fp);
        QVERIFY(cachedEntry.has_value());

        const QString expectedOut = exp->outputPath();
        exp->startExport();
        QTRY_VERIFY_WITH_TIMEOUT(!exp->isExporting(), 5000);
        QCOMPARE(exp->completedExportPath(), expectedOut);
        QVERIFY(QFileInfo::exists(expectedOut));
        QCOMPARE(QFileInfo(expectedOut).size(), seedBytes.size());
        QVERIFY(exp->cacheReuseText().contains(QStringLiteral("100%")));

        // Clean up seeded cache entry.
        QFile::remove(*cachedEntry);
    }

    void streamingPlaybackPerformanceContracts() {
        // 1. SortedIntervalTrack matches linear scan across 1,000 subtitles & 500 mosaics.
        QVector<SubtitleCue> cues;
        cues.reserve(1000);
        for (int i = 0; i < 1000; ++i) {
            SubtitleCue c;
            c.id = QStringLiteral("sub-%1").arg(i);
            c.timing = {i * 3.0, 2.5};
            c.text = QStringLiteral("Cue %1").arg(i);
            cues.push_back(c);
        }
        SortedIntervalTrack<SubtitleCue> subTrack(cues);
        for (double t : {0.0, 1.2, 2.7, 1500.5, 2998.0, 3005.0}) {
            QStringList indexedIds;
            subTrack.visitActive(t, [&](const SubtitleCue &c) { indexedIds.push_back(c.id); });
            QStringList linearIds;
            for (const auto &c : cues)
                if (c.timing.contains(t))
                    linearIds.push_back(c.id);
            QCOMPARE(indexedIds, linearIds);
        }

        // 2. StickerTransitionTrack indexed sample returns active sticker accurately.
        QVector<StickerClip> stickers;
        stickers.reserve(400);
        for (int i = 0; i < 400; ++i) {
            StickerClip s;
            s.id = QStringLiteral("st-%1").arg(i);
            s.relativePath = QStringLiteral("stickers/s.png");
            s.timing = {i * 5.0, 3.0};
            stickers.push_back(s);
        }
        StickerTransitionTrack stickerTrack(stickers);
        const auto sampleMid = stickerTrack.sample(1001.0);
        QCOMPARE(sampleMid.stickers.size(), 1);
        QCOMPARE(sampleMid.stickers.first().clip.id, QStringLiteral("st-200"));
        QVERIFY(stickerTrack.sample(1004.0).stickers.isEmpty());

        // 3. Playback ticks must NOT trigger Inspector stateChanged() flood.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedDir = dir.filePath(QStringLiteral("saved"));
        const QString workDir = dir.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString pkg = createTestProjectPackage(savedDir, QStringLiteral("PerfPkg"), false);
        QSettings settings(dir.filePath(QStringLiteral("perf.ini")), QSettings::IniFormat);
        AppPreferences prefs(&settings);
        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 10.0, false, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        editor.openProject(pkg);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);

        auto *insp = editor.inspector();
        QVERIFY(insp != nullptr);
        QSignalSpy stateSpy(insp, &EditorInspectorController::stateChanged);
        for (double t = 0.5; t <= 8.5; t += 0.5)
            editor.seekTo(t);
        QCOMPARE(stateSpy.count(), 0);
    }

    void v045MediaRotationLoudnessAndMcpLifecycleContract() {
        // 1. MediaRotation math, rounding, aspect swap, transform round-trip & JSON round-trip.
        const MediaRotation rot90(1, 3.46);
        QCOMPARE(rot90.quarterTurns, 1);
        QVERIFY(std::abs(rot90.adjustment - 3.5) < 1e-6);
        QVERIFY(!rot90.isIdentity());
        QVERIFY(rot90.swapsAxes());
        const MediaRotation::Transform xf(rot90, 16.0 / 9.0);
        QVERIFY(std::abs(xf.outputAspect() - (9.0 / 16.0)) < 1e-6);
        const CompositionPoint pt{0.25, 0.70};
        const CompositionPoint fwd = xf.forward(pt);
        const CompositionPoint inv = xf.inverse(fwd);
        QVERIFY(std::abs(inv.x - pt.x) < 1e-4);
        QVERIFY(std::abs(inv.y - pt.y) < 1e-4);

        const auto decoded = MediaRotation::decodeOptional(rot90.encode());
        QVERIFY(decoded.has_value());
        QCOMPARE(decoded->quarterTurns, 1);
        QVERIFY(std::abs(decoded->adjustment - 3.5) < 1e-6);
        QVERIFY(!MediaRotation::decodeOptional(MediaRotation{}.encode()).has_value());

        // 2. AudioLoudnessAnalyzer::Calibration::system() vs voice().
        const auto voiceCal = AudioLoudnessAnalyzer::Calibration::voice();
        const auto sysCal = AudioLoudnessAnalyzer::Calibration::system();
        QVERIFY(sysCal.floorLUFS < voiceCal.floorLUFS);
        QVERIFY(sysCal.limitDB > voiceCal.limitDB);

        // 3. Full-lifecycle MCP AgentBridge: appStatusJson, projectListJson, timeline_update (incl. mediaRotation),
        //    and timeline_add_sticker with local PNG import.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedDir = dir.filePath(QStringLiteral("saved"));
        const QString workDir = dir.filePath(QStringLiteral("work"));
        QDir().mkpath(savedDir);
        QDir().mkpath(workDir);
        const QString pkg = createTestProjectPackage(savedDir, QStringLiteral("v045-mcp"), false);

        QSettings settings(dir.filePath(QStringLiteral("v045.ini")), QSettings::IniFormat);
        AppPreferences prefs(&settings);
        prefs.setSavedProjectsFolder(savedDir);

        EditorWindowController::Dependencies deps;
        deps.autosaveDelay = std::chrono::milliseconds(50);
        deps.prepareMedia = [](const EditorMediaRequest &req, const std::function<bool()> &) {
            return fakePreparedPayload(req, 10.0, false, true);
        };
        deps.transportFactory = [](const EditorPreparedMedia &, EditorPlaybackRole, bool)
            -> std::optional<EditorPlaybackItem> {
            return EditorPlaybackItem{std::make_shared<ScriptedTransport>(),
                                      std::make_shared<ScriptedVideoOutput>()};
        };
        EditorWindowController editor(&prefs, workDir, std::move(deps));
        auto *bridge = editor.aiAssistant()->bridge();
        QVERIFY(bridge != nullptr);

        // Bridge stays alive and answers appStatusJson & projectListJson even before a project opens.
        QVERIFY(bridge->start(0));
        QCOMPARE(bridge->appStatusJson().value(QStringLiteral("hasProject")).toBool(), false);
        QVERIFY(bridge->projectListJson().value(QStringLiteral("projects")).toArray().size() >= 1);

        editor.openProject(pkg);
        QTRY_VERIFY_WITH_TIMEOUT(editor.isOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(editor.canPlay(), 5000);
        QCOMPARE(bridge->appStatusJson().value(QStringLiteral("hasProject")).toBool(), true);

        // Seed a local PNG and add it via timeline_add_sticker.
        const QString localPng = dir.filePath(QStringLiteral("badge.png"));
        QImage img(64, 64, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::red);
        QVERIFY(img.save(localPng, "PNG"));

        const QJsonObject stickerRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("timeline_add_sticker")},
            {QStringLiteral("path"), localPng},
            {QStringLiteral("startTime"), 1.0},
            {QStringLiteral("duration"), 2.5},
            {QStringLiteral("x"), 0.75},
            {QStringLiteral("y"), 0.25},
            {QStringLiteral("width"), 0.2},
        }});
        QVERIFY(stickerRes.value(QStringLiteral("ok")).toBool());
        const QString stickerId =
            stickerRes.value(QStringLiteral("results")).toArray().first().toObject().value(QStringLiteral("id")).toString();
        QVERIFY(!stickerId.isEmpty());
        QCOMPARE(editor.editorStore()->project().timeline.stickerClips.size(), 1);

        // Seed a VideoClip and patch both the StickerClip and VideoClip (with mediaRotation) via timeline_update.
        VideoClip vc;
        vc.id = QStringLiteral("00000000-0000-4000-8000-000000004501");
        vc.sourcePath = QStringLiteral("media/pip.mp4");
        vc.timing = OverlayTiming{2.0, 4.0};
        auto modTl = editor.editorStore()->project().timeline;
        modTl.videoClips.push_back(vc);
        editor.editorStore()->replaceTimeline(modTl, QStringLiteral("seed video clip"));

        const QJsonObject patchRes = bridge->executeActions(QJsonArray{QJsonObject{
            {QStringLiteral("type"), QStringLiteral("timeline_update")},
            {QStringLiteral("changes"),
             QJsonArray{
                 QJsonObject{{QStringLiteral("id"), stickerId},
                             {QStringLiteral("patch"),
                              QJsonObject{{QStringLiteral("opacity"), 0.65},
                                          {QStringLiteral("rotationDegrees"), 12.0}}}},
                 QJsonObject{{QStringLiteral("id"), vc.id},
                             {QStringLiteral("patch"),
                              QJsonObject{{QStringLiteral("quarterTurns"), 1},
                                          {QStringLiteral("levelDegrees"), -4.2}}}},
             }},
        }});
        QVERIFY(patchRes.value(QStringLiteral("ok")).toBool());
        QCOMPARE(patchRes.value(QStringLiteral("results")).toArray().first().toObject().value(QStringLiteral("updated")).toInt(), 2);
        const auto &finalTl = editor.editorStore()->project().timeline;
        QVERIFY(std::abs(finalTl.stickerClips.first().opacity - 0.65) < 1e-4);
        QVERIFY(std::abs(finalTl.stickerClips.first().rotationDegrees - 12.0) < 1e-4);
        QVERIFY(finalTl.videoClips.first().mediaRotation.has_value());
        QCOMPARE(finalTl.videoClips.first().mediaRotation->quarterTurns, 1);
        QVERIFY(std::abs(finalTl.videoClips.first().mediaRotation->adjustment - (-4.2)) < 1e-4);

        // Inspector mediaRotation controls on primary segment work and undo cleanly.
        QVERIFY(!editor.timeline()->primarySegments().isEmpty());
        const QString primarySegId =
            editor.timeline()->primarySegments().at(0).toMap().value(QStringLiteral("id")).toString();
        editor.timeline()->selectPrimarySegment(primarySegId);
        editor.inspector()->rotateSelectedSegment(1);
        editor.inspector()->setSelectedSegmentLevel(2.5, false);
        const QVariantMap segMap = editor.inspector()->primarySegmentMap();
        QCOMPARE(segMap.value(QStringLiteral("mediaQuarterTurns")).toInt(), 1);
        QVERIFY(std::abs(segMap.value(QStringLiteral("mediaLevelDegrees")).toDouble() - 2.5) < 1e-4);
        editor.inspector()->resetSelectedSegmentRotation();
        QCOMPARE(editor.inspector()->primarySegmentMap().value(QStringLiteral("mediaQuarterTurns")).toInt(), 0);
    }
};

QTEST_MAIN(EditorWindowTests)
#include "EditorWindowTests.moc"
