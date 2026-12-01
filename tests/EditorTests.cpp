#include "editor/EditorStore.h"
#include "editor/TimelinePresentation.h"
#include "editor/TimelineWaveform.h"
#include <QTemporaryDir>
#include <QtTest>
#include <limits>
using namespace dogsc;
class EditorTests : public QObject {
    Q_OBJECT
  private slots:
    void movingAnOldStickerDoesNotOverwriteCreationPreferences() {
        RecorderProject project;
        StickerClip clip;
        clip.relativePath = "assets/s.png";
        clip.timing = {0, 3};
        project.timeline.stickerClips = {clip};
        ProjectDocument document(project);
        EditorStore store(&document);
        store.setSelection(EditorSelection{EditorSelection::Kind::sticker, clip.id});
        QSignalSpy preferences(&store, &EditorStore::stickerCreationDefaultsChanged);
        auto edited = store.project().timeline;
        edited.stickerClips[0].position = {.2, .3};
        edited.stickerClips[0].width = .2;
        edited.stickerClips[0].rotationDegrees = 30;
        store.replaceTimeline(edited);
        QCOMPARE(preferences.count(), 0);
        edited = store.project().timeline;
        edited.stickerClips[0].enterDuration = 5;
        store.replaceTimeline(edited);
        QCOMPARE(preferences.count(), 1);
        edited = store.project().timeline;
        edited.stickerClips[0].enterDuration = 4;
        store.replaceTimeline(edited);
        QCOMPARE(preferences.count(), 1);
        QVERIFY(store.undo());
        QCOMPARE(preferences.count(), 1);
        QVERIFY(store.undo());
        QCOMPARE(preferences.count(), 2);
    }
    void viewportCullsLargeDocumentsAndRetainsOffscreenEdits() {
        QCOMPARE(
            visibleTimelineDocumentRange(1000000, CompositionRect{10000, 0, 1000, 100}, {0, 1}),
            TimelineRange({10000, 11000}));
        QCOMPARE(bufferedTimelineDocumentRange(1000000, {0, 1}), TimelineRange({0, 2400}));
        QCOMPARE(bufferedTimelineDocumentRange(1000000, {10000, 11000}),
                 TimelineRange({9500, 11500}));
        QCOMPARE(bufferedTimelineDocumentRange(1000000, {10020, 11020}),
                 TimelineRange({9500, 11500}));
        QCOMPARE(bufferedTimelineTimeRange(1000000, 1800, {10000, 11000}),
                 TimelineRange({17.1, 20.7}));
        QCOMPARE(timelineClipInteractionRange(9000, 100000, {10000, 11000}),
                 TimelineRange({1000, 2000}));
        QVector<OverlayTiming> intervals;
        QVector<double> points;
        for (int i = 0; i < 10000; ++i) {
            intervals.push_back({i * .5, .5});
            points.push_back(i * .5);
        }
        int comparisons = 0;
        const auto indices = visibleTimelineIntervalIndices(
            intervals, {100, 101},
            [&](const auto &clip) {
                ++comparisons;
                return clip.startTime;
            },
            [&](const auto &clip) {
                ++comparisons;
                return clip.endTime();
            },
            {9999, 201, 0, 0, -1, 10000});
        QCOMPARE(indices, QVector<qsizetype>({0, 199, 200, 201, 202, 9999}));
        QVERIFY(comparisons < 35);
        QCOMPARE(visibleTimelinePointIndices(points, {100, 101}, [](double time) { return time; }),
                 TimelineIndexRange({200, 203}));
        QCOMPARE(visibleTimelinePointIndices(QVector<double>{}, {100, 101},
                                             [](double time) { return time; }),
                 TimelineIndexRange());
    }
    void waveformUsesEditedMediaClockAndAStableSamplingWindow() {
        TimelineMap timeline(8, QVector<Segment>{{"a", 0, 2, 2}, {"b", 6, 2, 1}});
        TimelineMediaPlan plan(timeline);
        const QVector<double> samples{.1, .2, .3, .4, .5, .6, .7, .8};
        QCOMPARE(timelineWaveformPeak(samples, {0, 8}, plan, .5), .2);
        QCOMPARE(timelineWaveformPeak(samples, {0, 8}, plan, 1), .7);
        QCOMPARE(timelineWaveformPeak(samples, {0, 8}, plan, 3), 0.0);
        const auto window = timelineWaveformWindow(1000000, 1800, {10000, 11000});
        QCOMPARE(window.documentOriginX, 9500.0);
        QCOMPARE(window.width, 2000.0);
        QCOMPARE(window.outputStart, 17.1);
        QCOMPARE(window.outputDuration, 3.6);
        QCOMPARE(timelineWaveformWindow(1000000, 1800, {10020, 11020}), window);
        QVector<double> audible(90, .1);
        audible.push_back(1);
        audible.push_back(std::numeric_limits<double>::quiet_NaN());
        QVERIFY(std::abs(timelineWaveformDisplayGain(audible) - 9.18) < 1e-9);
        QCOMPARE(timelineWaveformDisplayGain({.01, .02, -1}), 1.0);
        const QVector<TimelineWaveformGainRange> volumes{{0, 1, .5}, {2, 3, 2}};
        QCOMPARE(timelineWaveformVolumeGain(.5, volumes), .5);
        QCOMPARE(timelineWaveformVolumeGain(1, volumes), 0.0);
        QCOMPARE(timelineWaveformVolumeGain(2, volumes), 1.0);
        QCOMPARE(timelineWaveformVolumeGain(3, volumes), 0.0);
        QCOMPARE(timelineClipWaveformBand({0, 0, 100, 56}), CompositionRect({0, 40, 100, 13}));
    }
    void timelineZoomIsClampedToThePolicyRange() {
        // v0.1.7 removed EditorTimelineControlsLayout; controls are a plain HStack.
        QCOMPARE(clampedTimelineZoom(std::numeric_limits<double>::infinity()), 1.0);
        QCOMPARE(clampedTimelineZoom(10000), 4096.0);
    }
    void zoomInputCoalescesDeltasAndFlushesFinalValueBeforeMouseUp() {
        TimelineZoomInputCoalescer coalescer([] { return 120; });
        int calls = 0;
        double target = 0;
        std::optional<double> pointer;
        const auto apply = [&](double zoom, std::optional<double> x) {
            ++calls;
            target = zoom;
            pointer = x;
        };
        coalescer.enqueueWheel(1, 1, 100, apply);
        coalescer.enqueueWheel(1, 1, 120, apply);
        QCOMPARE(calls, 0);
        coalescer.flush();
        QCOMPARE(calls, 1);
        QVERIFY(std::abs(target - 1.24 * 1.24) < 1e-12);
        QCOMPARE(pointer.value(), 120.0);
        coalescer.flush();
        QCOMPARE(calls, 1);
        coalescer.enqueueTarget(12, std::nullopt, apply);
        coalescer.enqueueTarget(20, 150, apply);
        coalescer.flush();
        QCOMPARE(calls, 2);
        QCOMPARE(target, 20.0);
        coalescer.enqueueTarget(100, std::nullopt, apply);
        coalescer.cancel();
        coalescer.flush();
        QCOMPARE(calls, 2);
        coalescer.enqueueTarget(24, std::nullopt, apply);
        QTRY_COMPARE_WITH_TIMEOUT(calls, 3, 200);
        QCOMPARE(target, 24.0);
        QVERIFY(!pointer);
    }
    void overlayPlacementFitsTheTailAndDeletionRestoresItsSelectionOnUndo() {
        ProjectDocument document(RecorderProject{});
        EditorStore store(&document);
        store.setStickerCreationDefaultsProvider([](StickerClip &clip) { clip.borderWidth = 4; });
        const auto firstId = store.addSticker("assets/first.png", 0, 5);
        QCOMPARE(store.project().timeline.stickerClips[0].position, CompositionPoint({.5, .5}));
        QCOMPARE(store.project().timeline.stickerClips[0].width, .38);
        QCOMPARE(store.project().timeline.stickerClips[0].borderWidth, 4.0);
        auto placed = store.project().timeline;
        placed.stickerClips[0].position = {.1, .1};
        store.replaceTimeline(placed);
        const auto secondId = store.addSticker("assets/second.png", 1, 5, 8);
        QCOMPARE(store.project().timeline.stickerClips[1].position, CompositionPoint({.8, .78}));
        QCOMPARE(store.project().timeline.stickerClips[1].width, .28);
        QCOMPARE(store.project().timeline.stickerClips[1].timing.duration, 4.0);
        QCOMPARE(store.project().timeline.stickerClips[1].layerIndex, qint64(1));
        store.removeSelectedOverlay();
        QCOMPARE(store.project().timeline.stickerClips.size(), 1);
        QCOMPARE(store.selection()->kind, EditorSelection::Kind::canvas);
        QVERIFY(store.undo());
        QCOMPARE(store.project().timeline.stickerClips.size(), 2);
        QCOMPARE(store.selection()->kind, EditorSelection::Kind::sticker);
        QCOMPARE(store.selection()->id, secondId);
        const auto mosaicId = store.addMosaic(100, .1);
        QCOMPARE(store.project().timeline.mosaicClips[0].timing.startTime, 0.0);
        QCOMPARE(store.project().timeline.mosaicClips[0].timing.duration, .1);
        QCOMPARE(store.selection()->id, mosaicId);
        QVERIFY(!store.canRedo());
        QVERIFY_THROWS_EXCEPTION(ProjectCommandError, store.addMosaic(0, 0));
        QCOMPARE(store.project().timeline.mosaicClips.size(), 1);
        QVERIFY_THROWS_EXCEPTION(ProjectCommandError, store.addSticker("../outside.png", 0, 5));
        QCOMPARE(store.project().timeline.stickerClips[0].id, firstId);
    }
    void batchFailsAtomicallyAndInverseRunsInReverseOrder() {
        RecorderProject project;
        const auto baseline = project;
        auto canvas = project.canvas;
        canvas.padding = 60;
        auto audio = project.audio;
        audio.systemVolume = .5;
        auto invalid = project.camera;
        invalid.size = -1;
        const auto bad =
            ProjectCommand::batching({ProjectCommand::replacing(project.canvas, canvas),
                                      ProjectCommand::replacing(project.camera, invalid)});
        QVERIFY_THROWS_EXCEPTION(ProjectCommandError, applyProjectCommand(*bad, project));
        QVERIFY(project == baseline);
        const auto first = ProjectCommand::replacing(project.canvas, canvas);
        auto secondCanvas = canvas;
        secondCanvas.padding = 40;
        const auto nested =
            ProjectCommand::batching({ProjectCommand::replacing(canvas, secondCanvas),
                                      ProjectCommand::replacing(project.audio, audio)});
        const auto batch = ProjectCommand::batching({first, std::nullopt, nested});
        QCOMPARE(std::get<QVector<ProjectCommand>>(batch->payload).size(), 3);
        applyProjectCommand(*batch, project);
        QCOMPARE(project.canvas.padding, 40.0);
        QCOMPARE(project.audio.systemVolume, .5);
        applyProjectCommand(batch->inverse(), project);
        QVERIFY(project == baseline);
        QVERIFY(!ProjectCommand::batching({std::nullopt}));
        QVERIFY(std::holds_alternative<DomainReplacement<CanvasStyle>>(
            ProjectCommand::batching({first})->payload));
    }
    void staleDomainCannotOverwriteANewerEdit() {
        RecorderProject project;
        auto camera = project.camera;
        camera.size = .4;
        const auto command = ProjectCommand::replacing(project.camera, camera);
        project.camera.size = .5;
        try {
            applyProjectCommand(*command, project);
            QFAIL("Stale command was accepted");
        } catch (const ProjectCommandError &e) {
            QCOMPARE(e.kind, ProjectCommandErrorKind::staleState);
            QCOMPARE(e.domain, QString("摄像头"));
        }
        QCOMPARE(project.camera.size, .5);
        // A stale value in another domain does not prevent an otherwise valid domain command.
        auto audio = project.audio;
        audio.systemVolume = .4;
        const auto independent = ProjectCommand::replacing(project.audio, audio);
        project.canvas.padding = -100;
        applyProjectCommand(*independent, project);
        QCOMPARE(project.audio.systemVolume, .4);
    }
    void commandsCompareAllFieldsIncludingOnesOmittedFromSerialization() {
        RecorderProject project;
        auto cursor = project.cursorStyle;
        cursor.motionTiltStrength = 4;
        QCOMPARE(cursor.encode(), project.cursorStyle.encode());
        QVERIFY(!(cursor == project.cursorStyle));
        const auto command = ProjectCommand::replacing(project.cursorStyle, cursor);
        QVERIFY(command);
        applyProjectCommand(*command, project);
        QCOMPARE(project.cursorStyle.motionTiltStrength, 4.0);
        applyProjectCommand(command->inverse(), project);
        QCOMPARE(project.cursorStyle.motionTiltStrength, 2.0);
        auto invalid = cursor;
        invalid.motionTiltStrength = 7;
        QVERIFY_THROWS_EXCEPTION(
            ProjectCommandError,
            applyProjectCommand(*ProjectCommand::replacing(project.cursorStyle, invalid), project));
        QCOMPARE(project.cursorStyle.motionTiltStrength, 2.0);
    }
    void zoomRemovalAndReturnRepairUndoTogether() {
        RecorderProject project;
        ZoomClip a;
        a.id = "a";
        a.startTime = 0;
        a.endTime = 2;
        a.exitDuration = 0;
        auto b = a;
        b.id = "b";
        b.startTime = 2;
        b.endTime = 4;
        project.timeline.zoomClips = {a, b};
        const auto baseline = project;
        const auto command = ProjectCommand::removingZoom(project, "b");
        QVERIFY(std::holds_alternative<DomainReplacement<ProjectTimeline>>(command.payload));
        applyProjectCommand(command, project);
        QCOMPARE(project.timeline.zoomClips.size(), 1);
        QCOMPARE(project.timeline.zoomClips[0].exitDuration, .7);
        applyProjectCommand(command.inverse(), project);
        QVERIFY(project == baseline);
        QVERIFY_THROWS_EXCEPTION(ProjectCommandError, ProjectCommand::insertingZoom(project, a));
        auto mismatched = a;
        mismatched.id = "wrong";
        QVERIFY_THROWS_EXCEPTION(ProjectCommandError,
                                 ProjectCommand::replacingZoom(project, "a", mismatched));
        auto changed = a;
        changed.scale = 2;
        const auto replacement = ProjectCommand::replacingZoom(project, "a", changed);
        project.timeline.zoomClips[0].focus.x = .4;
        QVERIFY_THROWS_EXCEPTION(ProjectCommandError, applyProjectCommand(*replacement, project));
    }
    void previewDoesNotPublishOrAutosaveUntilOneCommit() {
        RecorderProject project;
        ProjectDocument document(project);
        EditorStore store(&document);
        QSignalSpy published(&document, &ProjectDocument::projectChanged);
        QSignalSpy committed(&store, &EditorStore::committed);
        store.beginInteraction(EditorTool::moveScreen, {EditorSelection::Kind::screen});
        store.updateInteraction([](auto &p) { p.canvas.contentPosition = {.3, .4}; });
        QCOMPARE(store.previewProject().canvas.contentPosition, CompositionPoint({.3, .4}));
        QVERIFY(store.project() == project);
        QCOMPARE(store.revision(), quint64(0));
        QCOMPARE(published.count(), 0);
        store.updateInteraction([](auto &p) {
            p.canvas.contentPosition.x = .35;
            p.audio.systemVolume = .1;
        });
        bool oldPreviewGoneAtPublish = false;
        connect(&document, &ProjectDocument::projectChanged, &store, [&] {
            oldPreviewGoneAtPublish =
                !store.hasInteraction() && store.previewProject() == document.project();
        });
        QVERIFY(store.commitInteraction(QString("移动屏幕")));
        QVERIFY(oldPreviewGoneAtPublish);
        QCOMPARE(published.count(), 1);
        QCOMPARE(committed.count(), 1);
        QCOMPARE(store.revision(), quint64(1));
        QCOMPARE(store.project().canvas.contentPosition.x, .35);
        QCOMPARE(store.project().audio.systemVolume, .82);
        QCOMPARE(store.undoActionName(), QString("移动屏幕"));
        QVERIFY(store.undo());
        QVERIFY(store.project() == project);
        QVERIFY(!store.canUndo());
        QVERIFY(store.redo());
        QCOMPARE(store.project().canvas.contentPosition.x, .35);
    }
    void continuousBeginPreservesTheFirstValueAndUpgradesAutosavePolicy() {
        ProjectDocument document(RecorderProject{});
        EditorStore store(&document);
        store.beginContinuousInteraction(EditorInteractionCommandScope::canvas);
        const auto draftId = store.interaction()->id;
        store.updateInteraction([](auto &p) { p.canvas.padding = 72; });
        store.beginContinuousInteraction(EditorInteractionCommandScope::canvas, std::nullopt,
                                         QString("调整边距"));
        QCOMPARE(store.interaction()->id, draftId);
        QCOMPARE(store.previewProject().canvas.padding, 72.0);
        store.beginContinuousInteraction(EditorInteractionCommandScope::canvas);
        QCOMPARE(store.interaction()->commitWhenReplacedAs.value(), QString("调整边距"));
        store.setSelection(EditorSelection{EditorSelection::Kind::camera});
        QCOMPARE(store.project().canvas.padding, 72.0);
        QCOMPARE(store.revision(), quint64(1));
        QVERIFY(!store.hasInteraction());
        QVERIFY(store.canUndo());
        store.beginContinuousInteraction(EditorInteractionCommandScope::canvas,
                                         EditorSelection{EditorSelection::Kind::canvas},
                                         QString("文本"));
        store.updateInteraction([](auto &p) { p.canvas.screenFrameTitle = "last valid"; });
        store.setContinuousInteractionReplacementPolicy(
            EditorInteractionCommandScope::canvas, EditorSelection{EditorSelection::Kind::canvas},
            std::nullopt);
        store.setSelection(EditorSelection{EditorSelection::Kind::screen});
        QVERIFY(store.project().canvas.screenFrameTitle.isEmpty());
    }
    void replacementAndExternalActionsResolveTheDraftPolicy() {
        ProjectDocument document(RecorderProject{});
        EditorStore store(&document);
        store.beginInteraction(EditorTool::moveCamera, {EditorSelection::Kind::camera});
        store.updateInteraction([](auto &p) { p.camera.position.x = .1; });
        store.beginInteraction(EditorTool::moveCamera, {EditorSelection::Kind::camera});
        QCOMPARE(store.previewProject().camera.position.x, .96);
        store.updateInteraction([](auto &p) { p.camera.position.x = .2; });
        QCOMPARE(store.prepareForExternalAction(), EditorExternalActionPreparation::cancelledDraft);
        QCOMPARE(store.project().camera.position.x, .96);
        store.beginContinuousInteraction(EditorInteractionCommandScope::camera, std::nullopt,
                                         QString("设置摄像头"));
        store.updateInteraction([](auto &p) { p.camera.size = .4; });
        QCOMPARE(store.prepareForExternalAction(), EditorExternalActionPreparation::committedDraft);
        QCOMPARE(store.project().camera.size, .4);
        QCOMPARE(store.prepareForExternalAction(), EditorExternalActionPreparation::ready);
        QSignalSpy failed(&store, &EditorStore::interactionCommitFailed);
        store.beginContinuousInteraction(EditorInteractionCommandScope::camera, std::nullopt,
                                         QString("无效输入"));
        store.updateInteraction([](auto &p) { p.camera.size = -1; });
        store.setSelection(EditorSelection{EditorSelection::Kind::screen});
        QCOMPARE(failed.count(), 1);
        QCOMPARE(store.project().camera.size, .4);
        QVERIFY(!store.hasInteraction());
    }
    void motionCanvasScopeWritesOnlyTheSelectedTarget() {
        RecorderProject project;
        ScreenMotionClip motion;
        motion.id = "screen";
        motion.timing = {0, 2, .7, 0};
        auto other = motion;
        other.id = "other";
        other.timing.startTime = 2;
        project.timeline.screenMotionClips = {motion, other};
        ProjectDocument document(project);
        EditorStore store(&document);
        auto scope = EditorCanvasEditScope::fromSelection(
            EditorSelection{EditorSelection::Kind::screenMotion, "screen"});
        QCOMPARE(scope.tool(EditorCanvasInteractionOperation::resize).value(),
                 EditorTool::editScreenMotion);
        QVERIFY(store.beginCanvasInteraction(scope, EditorCanvasInteractionOperation::move));
        store.updateCanvasPosition({.3, .2}, scope);
        store.updateCanvasScale(1.8, scope);
        store.updateInteraction([](auto &p) {
            p.canvas.contentPosition.x = .1;
            p.timeline.screenMotionClips[1].target.scale = 3;
        });
        QVERIFY(store.commitInteraction());
        QCOMPARE(store.project().timeline.screenMotionClips[0].target.position,
                 CompositionPoint({.3, .2}));
        QCOMPARE(store.project().timeline.screenMotionClips[0].target.scale, 1.8);
        QCOMPARE(store.project().timeline.screenMotionClips[1].target.scale, 1.0);
        QCOMPARE(store.project().canvas.contentPosition.x, .5);
        QVERIFY(store.project().motion.defaultScreenMotion);
        QVERIFY(store.undo());
        QVERIFY(store.project() == project);
        QVERIFY(store.redo());
        QCOMPARE(store.project().timeline.screenMotionClips[0].target.scale, 1.8);
        auto unavailable = EditorCanvasEditScope::fromSelection(
            EditorSelection{EditorSelection::Kind::screenMotionTrack});
        QVERIFY(!store.beginCanvasInteraction(unavailable, EditorCanvasInteractionOperation::move));
        scope.id = "missing";
        QVERIFY(!store.beginCanvasInteraction(scope, EditorCanvasInteractionOperation::resize));
    }
    void zoomGestureCommitsItsNeighborsAndCreationDefaultAsOneUndo() {
        RecorderProject project;
        ZoomClip a;
        a.id = "a";
        a.startTime = 0;
        a.endTime = 2;
        a.exitDuration = 0;
        auto b = a;
        b.id = "b";
        b.startTime = 2;
        b.endTime = 4;
        project.timeline.zoomClips = {a, b};
        ProjectDocument document(project);
        EditorStore store(&document);
        QSignalSpy remembered(&store, &EditorStore::zoomCreationScaleRemembered);
        store.beginInteraction(EditorTool::editZoom, {EditorSelection::Kind::zoom, "a"});
        store.updateInteraction([](auto &p) {
            p.timeline.zoomClips[0].scale = 2;
            p.timeline.zoomClips[0].endTime = 1.8;
            p.timeline.zoomClips[1].startTime = 1.8;
            p.camera.size = .5;
        });
        QVERIFY(store.commitInteraction());
        QCOMPARE(store.project().motion.defaultZoomScale.value(), 2.0);
        QCOMPARE(store.project().timeline.zoomClips[1].startTime, 1.8);
        QCOMPARE(store.project().camera.size, project.camera.size);
        QCOMPARE(remembered.count(), 1);
        QVERIFY(store.undo());
        QVERIFY(store.project() == project);
        QVERIFY(store.redo());
        QCOMPARE(store.project().motion.defaultZoomScale.value(), 2.0);
        QCOMPARE(remembered.count(), 1);
    }
    void exportSettingsDoNotReplaceTheVisibleEditUndoStep() {
        ProjectDocument document(RecorderProject{});
        EditorStore store(&document);
        store.setSelection(EditorSelection{EditorSelection::Kind::crop});
        auto canvas = store.project().canvas;
        canvas.crop = {.1, .1, .8, .8};
        store.perform(*ProjectCommand::replacing(store.project().canvas, canvas),
                      QString("裁剪屏幕"));
        auto settings = store.project().exportSettings;
        settings.frameRate = 30;
        store.replaceExportSettings(settings);
        QCOMPARE(store.undoActionName(), QString("裁剪屏幕"));
        QVERIFY(store.undo());
        QCOMPARE(store.project().canvas.crop, NormalizedCrop());
        QCOMPARE(store.project().exportSettings.frameRate, 30);
        QCOMPARE(store.selection()->kind, EditorSelection::Kind::screen);
        QVERIFY(store.redo());
        QCOMPARE(store.project().canvas.crop, canvas.crop);
        QCOMPARE(store.selection()->kind, EditorSelection::Kind::screen);
        QVERIFY(!store.commitInteraction());
    }
    void externalDocumentChangesInvalidatePreviewAndStaleUndoIsRetained() {
        ProjectDocument document(RecorderProject{});
        EditorStore store(&document);
        auto canvas = store.project().canvas;
        canvas.padding = 50;
        store.perform(*ProjectCommand::replacing(store.project().canvas, canvas));
        store.beginInteraction(EditorTool::moveScreen, {EditorSelection::Kind::screen});
        store.updateInteraction([](auto &p) { p.canvas.padding = 25; });
        auto external = document.project();
        external.canvas.padding = 80;
        document.replace(external);
        QVERIFY(!store.hasInteraction());
        QCOMPARE(store.previewProject().canvas.padding, 80.0);
        QVERIFY_THROWS_EXCEPTION(ProjectCommandError, store.undo());
        QVERIFY(store.canUndo());
        QVERIFY(!store.canRedo());
        QCOMPARE(store.project().canvas.padding, 80.0);
        store.setUndoEnabled(false);
        QVERIFY(!store.canUndo());
        auto audio = store.project().audio;
        audio.systemVolume = .2;
        store.perform(*ProjectCommand::replacing(store.project().audio, audio));
        QVERIFY(!store.canUndo());
        QCOMPARE(store.project().audio.systemVolume, .2);
    }
    void noOpAndTrackSelectionsDoNotManufactureHistory() {
        ProjectDocument document(RecorderProject{});
        EditorStore store(&document);
        store.beginInteraction(EditorTool::select, {EditorSelection::Kind::canvas});
        QVERIFY(!store.commitInteraction());
        QVERIFY(!store.canUndo());
        QCOMPARE(store.revision(), quint64(0));
        store.beginInteraction(EditorTool::select, {EditorSelection::Kind::zoomTrack});
        store.updateInteraction([](auto &p) { p.motion.defaultZoomScale = 2; });
        QVERIFY(!store.commitInteraction());
        QVERIFY(!store.project().motion.defaultZoomScale);
        store.beginInteraction(EditorTool::select, {EditorSelection::Kind::zoomTrack},
                               EditorInteractionCommandScope::motion);
        store.updateInteraction([](auto &p) { p.motion.defaultZoomScale = 2; });
        QVERIFY(store.commitInteraction());
        QCOMPARE(store.project().motion.defaultZoomScale.value(), 2.0);
    }
    void waveformCacheIsVersionedValidatedAndBounded() {
        QTemporaryDir directory;
        QFile media(directory.filePath("voice.wav"));
        QVERIFY(media.open(QIODevice::WriteOnly));
        media.write("pcm");
        media.close();
        const auto input = *EditorMediaInput::fromPath(media.fileName());
        EditorTimelineWaveformCache cache(directory.filePath("cache"), 2);
        const MediaTimeRange range{0, 2};
        const QVector<double> samples{0, .25, 1};
        QVERIFY(!cache.samples(input, range, 3));
        cache.store({0, 2, 1}, input, range, 3);  // out of range: never stored
        cache.store({0, .5}, input, range, 3);    // wrong count
        QVERIFY(!QFileInfo::exists(cache.cachePath(input, range, 3)));
        cache.store(samples, input, range, 3);
        QCOMPARE(cache.samples(input, range, 3), std::optional(samples));
        // Range, count and file identity all separate entries.
        QVERIFY(cache.cachePath(input, range, 3) != cache.cachePath(input, {0, 2.5}, 3));
        QVERIFY(cache.cachePath(input, range, 3) != cache.cachePath(input, range, 4));
        auto edited = input;
        edited.version.fileSize = *input.version.fileSize + 1;
        QVERIFY(!cache.samples(edited, range, 3));
        // A corrupt entry is discarded, not trusted.
        const QString path = cache.cachePath(input, range, 3);
        QFile corrupt(path);
        QVERIFY(corrupt.open(QIODevice::WriteOnly | QIODevice::Truncate));
        corrupt.write("DGWFjunk");
        corrupt.close();
        QVERIFY(!cache.samples(input, range, 3));
        QVERIFY(!QFileInfo::exists(path));
        // Overflow removes the least recently used entries beyond the limit.
        cache.store(samples, input, {0, 1}, 3);
        cache.store(samples, input, {0, 2}, 3);
        const auto age = [&](MediaTimeRange r, int seconds) {
            QFile file(cache.cachePath(input, r, 3));
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime::currentDateTimeUtc().addSecs(-seconds),
                                     QFileDevice::FileModificationTime));
        };
        age({0, 1}, 300);
        age({0, 2}, 200);
        QVERIFY(cache.samples(input, {0, 1}, 3)); // touch: now most recent
        cache.store(samples, input, {0, 3}, 3);
        QVERIFY(QFileInfo::exists(cache.cachePath(input, {0, 1}, 3)));
        QVERIFY(!QFileInfo::exists(cache.cachePath(input, {0, 2}, 3)));
        QVERIFY(QFileInfo::exists(cache.cachePath(input, {0, 3}, 3)));
    }
    void waveformLoaderReusesDataAndNeverCachesFailures() {
        QCOMPARE(EditorTimelineWaveformLoader::sampleCount({0, 1}), qsizetype(1024));
        QCOMPARE(EditorTimelineWaveformLoader::sampleCount({0, 10.001}), qsizetype(2400));
        QCOMPARE(EditorTimelineWaveformLoader::sampleCount({0, 1000}), qsizetype(36000));
        QTemporaryDir directory;
        QFile media(directory.filePath("system.wav"));
        QVERIFY(media.open(QIODevice::WriteOnly));
        media.write("pcm");
        media.close();
        const auto input = EditorMediaInput::fromPath(media.fileName());
        EditorTimelineWaveformCache cache(directory.filePath("cache"));
        const MediaTimeRange range{0, 5};
        int decodes = 0;
        const auto analyze = [&](const QString &path, qsizetype count,
                                 const std::function<bool()> &) {
            ++decodes;
            if (path != input->path)
                throw std::runtime_error("wrong media");
            return QVector<double>(count, .4);
        };
        QVERIFY(!EditorTimelineWaveformLoader::load(std::nullopt, range, std::nullopt, analyze,
                                                    cache));
        QVERIFY(!EditorTimelineWaveformLoader::load(input, std::nullopt, std::nullopt, analyze,
                                                    cache));
        const auto first =
            EditorTimelineWaveformLoader::load(input, range, std::nullopt, analyze, cache);
        QVERIFY(first);
        QCOMPARE(first->samples.size(), qsizetype(1200));
        QCOMPARE(first->displayGain, timelineWaveformDisplayGain(first->samples));
        QCOMPARE(decodes, 1);
        QCOMPARE(EditorTimelineWaveformLoader::load(input, range, first, analyze, cache), first);
        // A new editor generation reads the disk cache instead of decoding again.
        QCOMPARE(EditorTimelineWaveformLoader::load(input, range, std::nullopt, analyze, cache),
                 first);
        QCOMPARE(decodes, 1);
        const MediaTimeRange other{0, 6};
        const auto failing = [](const QString &, qsizetype, const std::function<bool()> &)
            -> QVector<double> { throw std::runtime_error("decoder failed"); };
        QVERIFY(!EditorTimelineWaveformLoader::load(input, other, std::nullopt, failing, cache));
        QVERIFY(!EditorTimelineWaveformLoader::load(input, other, std::nullopt, analyze, cache,
                                                    [] { return true; }));
        QVERIFY(!cache.samples(*input, other, EditorTimelineWaveformLoader::sampleCount(other)));
    }
    void mergedWaveformEnvelopeRespectsClockGainAndCells() {
        const TimelineMediaPlan plan(TimelineMap(4, QVector<Segment>{{"a", 0, 4, 1}}));
        EditorMediaFileVersion version;
        version.standardizedPath = "C:/media/system.wav";
        const EditorTimelineWaveformData system(version, {0, 4}, {0, 0, .5, .5, .5, .5, .5, .5});
        version.standardizedPath = "C:/media/microphone.wav";
        const EditorTimelineWaveformData mic(version, {0, 4}, {.9, .9, 0, 0, 0, 0, 0, 0});
        const QVector<TimelineWaveformGainRange> muteTail{{0, 3, 1}, {3, 4, 0}};
        auto request = WaveformEnvelopeRequest::merged(system, mic, plan, std::nullopt, muteTail,
                                                       {}, 7, 0, 4);
        QCOMPARE(request.channels.size(), qsizetype(1)); // microphone has no plan
        QCOMPARE(request.count, qsizetype(4));
        QCOMPARE(WaveformEnvelopeRequest::merged(system, mic, plan, plan, {}, {}, 1, 0, 4).count,
                 qsizetype(2));
        QCOMPARE(WaveformEnvelopeRequest::merged(system, mic, plan, plan, {}, {}, 1e6, 0, 4).count,
                 qsizetype(4096));
        const double systemPeak = std::min(.5 * system.displayGain, 1.0);
        QCOMPARE(request.sample(), std::optional(QVector<double>{0, systemPeak, systemPeak, 0}));
        // volumeGain has no implicit unity: callers cover the timeline with ranges.
        const QVector<TimelineWaveformGainRange> unity{{0, 4, 1}};
        QCOMPARE(WaveformEnvelopeRequest::merged(system, mic, plan, plan, {}, {}, 7, 0, 4).sample(),
                 std::optional(QVector<double>(4, 0)));
        request = WaveformEnvelopeRequest::merged(system, mic, plan, plan, unity, unity, 7, 0, 4);
        const double micPeak = std::min(.9 * mic.displayGain, 1.0);
        QCOMPARE(request.sample(),
                 std::optional(QVector<double>{micPeak, systemPeak, systemPeak, systemPeak}));
        QVERIFY(!request.sample([] { return true; }));
        QCOMPARE(WaveformEnvelopeRequest{}.sample(), std::optional(QVector<double>{}));
        // Equality ignores sample storage but follows identity, clock and gains.
        auto moved = request;
        moved.channels[0].gains = muteTail;
        QVERIFY(moved != request);
        WaveformEnvelopeCache cache;
        QCOMPARE(cache.samples(request), request.sample());
        QCOMPARE(cache.samples(request, [] { return true; }), request.sample());
    }
    void waveformEnvelopePathFollowsCompactAndExpandedBands() {
        const QRectF rect(0, 0, 30, 40);
        QVERIFY(waveformEnvelopePath({0, 0, 0}, 0, rect).isEmpty());
        QVERIFY(waveformEnvelopePath({1}, 0, rect).isEmpty());
        const QVector<double> samples{0, .5, 1.5, 0};
        const auto band = timelineClipWaveformBand({0, 0, 30, 40});
        const double center = band.y + band.height / 2, compact = band.height * .38;
        const auto collapsed = waveformEnvelopePath(samples, 0, rect).boundingRect();
        QCOMPARE(collapsed.left(), 5.0);
        QCOMPARE(collapsed.right(), 25.0);
        // Boosted audio is held at 1 in the compact band.
        QVERIFY(std::abs(collapsed.top() - (center - compact)) < 1e-9);
        QVERIFY(std::abs(collapsed.bottom() - (center + compact)) < 1e-9);
        const auto expanded = waveformEnvelopePath(samples, 1, rect).boundingRect();
        QVERIFY(std::abs(expanded.top() - (20 - 1.5 * 12)) < 1e-9);
        QVERIFY(std::abs(expanded.bottom() - (20 + 1.5 * 12)) < 1e-9);
        // Separate audible runs stay separate filled shapes.
        const auto split = waveformEnvelopePath({.5, 0, .5, .5}, 0, rect);
        QCOMPARE(split.toSubpathPolygons().size(), qsizetype(2));
    }};
QTEST_GUILESS_MAIN(EditorTests)
#include "EditorTests.moc"
