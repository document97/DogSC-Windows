// CPU contracts of the preview surface: evaluation caches, presentation
// policies and the surface state machine against a recording backend.
#include "preview/SharedPreviewSurface.h"
#include <QSignalSpy>
#include <QtTest>
#include <numbers>
using namespace dogsc;
namespace {
constexpr QSizeF canvasSize(640, 360);
QImage solid(QSize size, QColor color) {
    QImage image(size, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}
FrameScene sceneFor(const RecorderProject &project, double time = 0) {
    FrameSceneRequest request;
    request.time = time;
    request.canvasSize = canvasSize;
    request.sourceAspectRatio = 16.0 / 9;
    return evaluateFrameScene(project, request);
}
FrameRenderPlan planFor(const FrameScene &scene) {
    return {scene.time, 10, 60, scene};
}
FrameCursorScene cursorAt(CompositionPoint pointer) {
    const CursorAssetMetrics metrics({0, 0}, {22, 44}, HexColor{0xEDA647});
    const auto layout = cursorLayout(pointer, canvasSize.height(), 2, metrics);
    return FrameCursorScene{"system.arrow", metrics, {.5, .5}, *layout};
}
CanvasPlaybackEvaluationContext evaluationFor(const RecorderProject &project, double duration) {
    CanvasPlaybackEvaluationContext context;
    context.project = project;
    context.outputDuration = duration;
    context.rasterCanvasSize = canvasSize;
    EditorCanvasPlaybackTrackCache cache(project);
    context.tracks = cache.tracks(project, duration);
    return context;
}
class RecordingBackend final : public SharedPreviewRenderBackend {
  public:
    bool ready = true, visible = false, displayLink = false;
    QSize drawable;
    QVector<std::shared_ptr<const PreviewRenderJob>> jobs;
    QVector<quint64> retirements;
    int reinstalls = 0, cacheClears = 0;
    PreviewCursorOverlay overlay;
    bool isReady() const override {
        return ready;
    }
    void setSurfaceVisible(bool value) override {
        visible = value;
    }
    void setDrawablePixelSize(QSize size) override {
        drawable = size;
    }
    void submit(std::shared_ptr<const PreviewRenderJob> job) override {
        jobs.push_back(std::move(job));
    }
    void updateCursorOverlay(const PreviewCursorOverlay &value) override {
        overlay = value;
    }
    void retire(quint64 generation) override {
        retirements.push_back(generation);
    }
    void reinstall() override {
        ++reinstalls;
    }
    void clearCaches() override {
        ++cacheClears;
    }
    void startDisplayLink(bool running) override {
        displayLink = running;
    }
};
class StillOutput final : public WindowsPlaybackVideoOutput {
  public:
    std::optional<PlaybackVideoFrame> picture;
    std::optional<PlaybackVideoFrame> frame(double) override {
        return picture;
    }
};
SharedPreviewSurface::WindowState visibleWindow() {
    return {true, false, true, true};
}
SharedPreviewInputs pausedInputs(const FrameScene &scene, const QImage &screen) {
    SharedPreviewInputs inputs;
    inputs.renderTick = EditorPlaybackRenderTick{1, 0, scene.time, false, false};
    inputs.usesPausedFrame = true;
    inputs.renderPlan = planFor(scene);
    inputs.semanticScene = scene;
    inputs.pausedScreenImage = screen;
    return inputs;
}
} // namespace

class PreviewSurfaceTests : public QObject {
    Q_OBJECT
  private slots:
    void animationCadenceAndPrewarmFollowAuthoredIntervals() {
        QCOMPARE(PreviewAnimationCadence::sampleTime(1.0 / 120 + .0001), 1.0 / 60);
        QCOMPARE(PreviewAnimationCadence::sampleTime(-3), 0.0);
        QCOMPARE(PreviewAnimationCadence::sampleTime(NAN), 0.0);
        RecorderProject project;
        ZoomClip zoom;
        zoom.startTime = 2;
        zoom.endTime = 3;
        project.timeline.zoomClips = {zoom};
        project.openingSequence.isEnabled = true;
        const auto evaluation = evaluationFor(project, 20);
        const auto intervals = PreviewAnimationPreparation::intervals(evaluation);
        QCOMPARE(intervals.size(), 2);
        QVERIFY(intervals[0].isOpening);
        // Opening: middle and 82%; zoom: half its 0.6 s entry.
        const auto times = PreviewAnimationPreparation::prewarmTimes(0, evaluation);
        QCOMPARE(times, (QVector<double>{1.1, 2.2 * .82, 2.3}));
        const auto range = EditorCanvasPlaybackPlanCache::animationFrameRange(2.5, evaluation);
        QVERIFY(range);
        QCOMPARE(range->first, 150);  // max(now, start - 0.2) on the 60 Hz grid
        // ceil((3 + 0.7 + 0.2) * 60): the sum is 3.9000000000000004, as in Swift.
        QCOMPARE(range->second, 235);
        QVERIFY(!EditorCanvasPlaybackPlanCache::animationFrameRange(19, evaluation));
    }
    void trackCacheRebuildsOnlyChangedTracks() {
        RecorderProject project;
        EditorCanvasPlaybackTrackCache cache(project);
        const auto first = cache.tracks(project, 10);
        QCOMPARE(cache.tracks(project, 10), first);
        StickerClip sticker;
        sticker.relativePath = "stickers/a.png";
        project.timeline.stickerClips = {sticker};
        const auto second = cache.tracks(project, 10);
        QVERIFY(second != first);
        QCOMPARE(second->zoom.animations(), first->zoom.animations());
    }
    void playbackPlanCachePreparesWhileStationary() {
        RecorderProject project;
        ZoomClip zoom;
        zoom.startTime = 1;
        zoom.endTime = 1.5;
        project.timeline.zoomClips = {zoom};
        const auto evaluation = evaluationFor(project, 10);
        EditorCanvasPlaybackPlanCache cache(0);
        const auto handle = cache.prepare(.9, evaluation, false, false);
        QVERIFY(handle);
        QTRY_VERIFY(!cache.isPreparing());
        QCoreApplication::processEvents(); // the last queued batch
        QCOMPARE(cache.cachedFrameCount(), 145 - 54 + 1); // 1.5 + 0.7 + 0.2 rounds up
        const auto cached = cache.frame(1.25, *handle);
        QVERIFY(cached);
        const auto direct = evaluation.frame(1.25);
        QVERIFY(cached->renderPlan.scene == direct.renderPlan.scene);
        // Playing keeps prepared entries; out-of-range reads miss.
        const auto playing = cache.prepare(1.0, evaluation, true, false);
        QVERIFY(playing && *playing == *handle);
        QVERIFY(!cache.frame(9, *handle));
        // Another evaluation context retires every entry.
        auto changed = evaluation;
        changed.frameRate = 30;
        cache.prepare(1.0, changed, true, false);
        QVERIFY(!cache.frame(1.25, *handle));
        QCOMPARE(cache.cachedFrameCount(), 0);
    }
    void presentationPoliciesMatchTheOriginal() {
        using namespace PreviewRenderBackpressurePolicy;
        QCOMPARE(maximumInFlight(true, 3), 1);
        QCOMPARE(maximumInFlight(false, 3), 3);
        QCOMPARE(maximumInFlight(false, 0), 1);
        QVERIFY(shouldDiscardBeforeRendering(true, 4, 5));
        QVERIFY(!shouldDiscardBeforeRendering(false, 4, 5));
        QVERIFY(!shouldPresent(3, 4));
        using namespace PreviewCameraFrameContinuityPolicy;
        QVERIFY(canUseCachedFrame(1, 2, 1, 2, false));
        QVERIFY(canUseCachedFrame(1, 1, 1, 2, true));
        QVERIFY(!canUseCachedFrame(1, 1, 1, 2, false));
        QVERIFY(!canUseCachedFrame(0, 2, 1, 2, true));
        QVERIFY(PreviewPresentationVisibilityPolicy::shouldSuspend(true, false, true, false));
        QVERIFY(!PreviewPresentationVisibilityPolicy::shouldSuspend(true, false, true, true));
        QVERIFY(PreviewLayerRetirementPolicy::shouldFinalize(3, 3, true, true));
        QVERIFY(!PreviewLayerRetirementPolicy::shouldFinalize(2, 3, true, true));
        QCOMPARE(PreviewCursorContentsSignature::pixelDimension(110.00000000000003), 110);
        QCOMPARE(PreviewCursorContentsSignature::pixelDimension(-1), 1);
    }
    void cursorSeparationKeepsTheVisualOrder() {
        RecorderProject project;
        auto scene = sceneFor(project);
        scene.cursor = cursorAt({100, 100});
        scene.layerOrder = {FrameLayerRole::background, FrameLayerRole::screen,
                            FrameLayerRole::cursor};
        QVERIFY(SharedPreviewFramePipeline::canSeparateCursor(planFor(scene)));
        const auto raster = SharedPreviewFramePipeline::rasterPlan(planFor(scene));
        QVERIFY(!raster.scene.cursor);
        QVERIFY(!raster.scene.layerOrder.contains(FrameLayerRole::cursor));
        QCOMPARE(raster.presentationTime, 0.0);
        // A later camera over the pointer, a spotlight or a hidden screen keep
        // the cursor inside the composite.
        auto camera = scene;
        camera.camera = FrameCameraScene{};
        camera.camera->rect = {90, 90, 80, 80};
        camera.layerOrder.push_back(FrameLayerRole::camera);
        QVERIFY(!SharedPreviewFramePipeline::canSeparateCursor(planFor(camera)));
        camera.camera->rect = {500, 250, 80, 80};
        QVERIFY(SharedPreviewFramePipeline::canSeparateCursor(planFor(camera)));
        auto spotlight = scene;
        spotlight.layerOrder.push_back(FrameLayerRole::spotlight);
        QVERIFY(!SharedPreviewFramePipeline::canSeparateCursor(planFor(spotlight)));
        auto suppressed = scene;
        suppressed.stickerBackdrop.screenSuppression = .5;
        QVERIFY(!SharedPreviewFramePipeline::canSeparateCursor(planFor(suppressed)));
    }
    void visualSignatureIgnoresProvenanceButNotAnimatedBackgrounds() {
        RecorderProject project;
        auto scene = sceneFor(project);
        PreviewVisualSignature a{planFor(scene), false, 1, 1, {640, 360}, scene.color};
        auto later = a;
        later.plan.scene.time = 4;
        later.plan.presentationTime = 4;
        QVERIFY(a == later);
        auto moved = a;
        moved.plan.scene.cursor = cursorAt({10, 10});
        QVERIFY(!(a == moved));
        moved.separatesCursor = a.separatesCursor = true;
        QVERIFY(a == moved);
        auto flow = a;
        flow.plan.scene.background.source.kind = BackgroundSource::Kind::dynamicFlow;
        auto flowLater = flow;
        flowLater.plan.scene.time = 1;
        QVERIFY(!(flow == flowLater));
    }
    void pausedFramesSubmitOnceAndCoalesceBehindOneInFlight() {
        RecordingBackend backend;
        SharedPreviewSurface surface(backend);
        surface.setViewGeometry({320, 180}, 2);
        RecorderProject project;
        const auto scene = sceneFor(project);
        const auto screen = solid({160, 90}, Qt::red);
        surface.update(pausedInputs(scene, screen));
        QCOMPARE(backend.jobs.size(), 0); // suspended until a visible window
        surface.windowStateChanged(visibleWindow());
        QCOMPARE(backend.jobs.size(), 1);
        QVERIFY(backend.visible);
        QCOMPARE(backend.drawable, QSize(640, 360));
        const auto &job = *backend.jobs[0];
        QVERIFY(job.isPausedFrame);
        QCOMPARE(job.resources.screen.cacheKey(), screen.cacheKey());
        QVERIFY(job.resources.usesPreparedBackground);
        // The same visual state is not rendered again.
        surface.update(pausedInputs(scene, screen));
        QCOMPARE(backend.jobs.size(), 1);
        // A paused frame admits one job in flight: newer edits only mark dirty.
        auto edited = scene;
        edited.screen.cornerRadius += 4;
        surface.update(pausedInputs(edited, screen));
        auto edited2 = edited;
        edited2.screen.cornerRadius += 4;
        surface.update(pausedInputs(edited2, screen));
        QCOMPARE(backend.jobs.size(), 1);
        QVERIFY(surface.isRenderDirty());
        surface.finishRenderSubmission(job, true);
        QCOMPARE(backend.jobs.size(), 2);
        QCOMPARE(backend.jobs[1]->plan.scene.screen.cornerRadius, edited2.screen.cornerRadius);
        QSignalSpy applied(&surface, &SharedPreviewSurface::screenContentApplied);
        surface.finishRenderCompletion(*backend.jobs[1], true);
        QCOMPARE(applied.count(), 1);
    }
    void playbackKeepsThreeFramesInFlight() {
        RecordingBackend backend;
        SharedPreviewSurface surface(backend);
        surface.windowStateChanged(visibleWindow());
        RecorderProject project;
        auto output = std::make_shared<StillOutput>();
        surface.configurePlayback(nullptr, [&](const EditorPlaybackRenderTick &tick) {
            const auto scene = sceneFor(project, tick.outputTime);
            return SharedPreviewPlaybackFrame{planFor(scene), scene};
        });
        for (int index = 0; index < 5; ++index) {
            output->picture = PlaybackVideoFrame{solid({16, 9}, QColor(index * 40, 0, 0)),
                                                 index / 60.0};
            SharedPreviewInputs inputs;
            inputs.screenOutput = output;
            inputs.renderTick = EditorPlaybackRenderTick{1, 0, index / 60.0, false, true};
            const auto scene = sceneFor(project, index / 60.0);
            inputs.renderPlan = planFor(scene);
            inputs.semanticScene = scene;
            surface.update(inputs);
        }
        QCOMPARE(backend.jobs.size(), 3);
        QVERIFY(!backend.jobs[0]->isPausedFrame);
        // One stationary epoch for the continuous interval.
        QCOMPARE(backend.jobs[2]->presentationEpochID, backend.jobs[0]->presentationEpochID);
        QVERIFY(surface.isRenderDirty());
        surface.finishRenderSubmission(*backend.jobs[0], true);
        QCOMPARE(backend.jobs.size(), 4);
        QCOMPARE(backend.jobs[3]->resources.screen.pixelColor(0, 0).red(), 160);
    }
    void missingMediaHidesInsteadOfShowingBlack() {
        RecordingBackend backend;
        SharedPreviewSurface surface(backend);
        surface.windowStateChanged(visibleWindow());
        RecorderProject project;
        const auto scene = sceneFor(project);
        auto inputs = pausedInputs(scene, {});
        inputs.pausedScreenImage.reset();
        surface.update(inputs);
        QVERIFY(backend.jobs.isEmpty());
        QVERIFY(!backend.visible);
        // A camera bubble that is expected but not decoded holds the frame.
        auto camera = scene;
        camera.camera = FrameCameraScene{};
        camera.camera->rect = {500, 250, 80, 80};
        auto withCamera = pausedInputs(camera, solid({16, 9}, Qt::red));
        withCamera.renderTick->cameraIsAvailable = true;
        surface.update(withCamera);
        QVERIFY(backend.jobs.isEmpty());
        withCamera.pausedCameraImage = solid({8, 8}, Qt::blue);
        surface.update(withCamera);
        QCOMPARE(backend.jobs.size(), 1);
        QVERIFY(backend.jobs[0]->resources.camera.has_value());
    }
    void separatedCursorTravelsInTheOverlay() {
        RecordingBackend backend;
        SharedPreviewSurface surface(backend);
        surface.setViewGeometry({320, 180}, 1);
        surface.windowStateChanged(visibleWindow());
        RecorderProject project;
        auto scene = sceneFor(project);
        scene.cursor = cursorAt({320, 180});
        scene.cursor->isClicking = true;
        scene.cursor->clickPhase = PointerClickPhase{.3, .1, .3, "down"};
        scene.layerOrder.push_back(FrameLayerRole::cursor);
        surface.update(pausedInputs(scene, solid({16, 9}, Qt::red)));
        QCOMPARE(backend.jobs.size(), 1);
        QVERIFY(!backend.jobs[0]->resources.cursor); // drawn by the overlay instead
        const auto &image = backend.overlay.image;
        QVERIFY(image.visible);
        QVERIFY(!image.image.isNull());
        // The hotspot lands on the pointer in view points (half the canvas).
        const auto hotspot = image.transform.map(QPointF(0, 0));
        QVERIFY(std::abs(hotspot.x() - 160) < 1.5 && std::abs(hotspot.y() - 90) < 1.5);
        QVERIFY(backend.overlay.primary.visible);
        // Moving only the cursor redraws only the overlay.
        auto moved = scene;
        moved.cursor = cursorAt({330, 180});
        surface.update(pausedInputs(moved, backend.jobs[0]->resources.screen));
        QCOMPARE(backend.jobs.size(), 1);
        QVERIFY(std::abs(backend.overlay.image.transform.map(QPointF(0, 0)).x() - 165) < 1.5);
    }
    void suspensionRetiresAndResumptionReinstalls() {
        RecordingBackend backend;
        SharedPreviewSurface surface(backend);
        surface.setHandlesSleepCover(true);
        QSignalSpy cover(&surface, &SharedPreviewSurface::sleepCoverRequested);
        surface.windowStateChanged(visibleWindow());
        RecorderProject project;
        surface.update(pausedInputs(sceneFor(project), solid({16, 9}, Qt::red)));
        QCOMPARE(backend.jobs.size(), 1);
        surface.finishRenderSubmission(*backend.jobs[0], true);
        const auto epoch = surface.presentationEpochID();
        surface.windowStateChanged({true, true, false, true}); // minimized
        QVERIFY(surface.presentationIsSuspended());
        QVERIFY(surface.presentationEpochID() > epoch);
        // Nothing can show a transition: retire at once.
        QCOMPARE(backend.retirements.size(), 1);
        QVERIFY(!backend.visible);
        QTRY_COMPARE(cover.count(), 1);
        QVERIFY(cover.at(0).at(0).toBool());
        surface.windowStateChanged(visibleWindow());
        QCOMPARE(backend.reinstalls, 2); // first attach and this resumption
        QCOMPARE(backend.jobs.size(), 2); // the first resumed frame
        surface.finishRetirement(backend.retirements[0]); // a stale retirement
        QVERIFY(!surface.isRetired());
        surface.finishRenderSubmission(*backend.jobs[1], true);
        surface.finishRenderCompletion(*backend.jobs[1], true);
        QTRY_COMPARE(cover.count(), 2);
        QVERIFY(!cover.at(1).at(0).toBool());
        // A visible but inactive window fades the cover in before retiring.
        surface.windowStateChanged({true, false, true, false});
        QTRY_COMPARE(cover.count(), 3);
        QCOMPARE(backend.retirements.size(), 1);
        surface.sleepCoverTransitionFinished(true);
        QCOMPARE(backend.retirements.size(), 2);
        surface.finishRetirement(backend.retirements[1]);
        QVERIFY(surface.isRetired());
    }
    void wallpaperVideoLoopsOnTheOutputClock() {
        QCOMPARE(PreviewWallpaperVideoPlayback::localTime(12.5, 5), 2.5);
        QCOMPARE(PreviewWallpaperVideoPlayback::localTime(-1, 5), 4.0);
        QCOMPARE(PreviewWallpaperVideoPlayback::localTime(3, 0), 0.0);
    }
    void phase4OverlayCacheLifecycleAndAnimationReEntryContracts() {
        RecordingBackend backend;
        SharedPreviewSurface surface(backend);
        surface.windowStateChanged(visibleWindow());
        RecorderProject project;
        AnimationClip anim;
        anim.templateKind = AnimationTemplate::lowerThird;
        anim.title = QStringLiteral("阶段四动效");
        anim.timing = OverlayTiming{1.0, 2.0};
        project.timeline.animationClips.push_back(anim);

        // Leave animation range -> re-enter animation range -> scene evaluates cleanly with opacity > 0.
        auto makeReq = [](double t) {
            FrameSceneRequest req;
            req.time = t;
            req.outputDuration = 6.0;
            req.canvasSize = {320, 180};
            req.sourceAspectRatio = 16.0 / 9.0;
            return req;
        };
        const FrameScene inRange1 = evaluateFrameScene(project, makeReq(1.5));
        QCOMPARE(inRange1.animations.size(), 1);
        QVERIFY(inRange1.animations.first().opacity > 0.5);

        const FrameScene outOfRange = evaluateFrameScene(project, makeReq(4.0));
        QCOMPARE(outOfRange.animations.size(), 0);

        const FrameScene reEntered = evaluateFrameScene(project, makeReq(1.2));
        QCOMPARE(reEntered.animations.size(), 1);
        QVERIFY(reEntered.animations.first().opacity > 0.1);
        QVERIFY(std::abs(reEntered.animations.first().localTime - 0.2) < 1e-6);

        // Overlay cache lifecycle: clearOverlayCaches & invalidate always leave reader/frame counts at 0.
        surface.update(pausedInputs(inRange1, solid({16, 9}, Qt::blue)));
        surface.clearOverlayCaches();
        QCOMPARE(surface.videoOverlayReaderCount(), 0);
        QCOMPARE(surface.videoOverlayCachedFrameCount(), 0);
        surface.invalidate();
        QCOMPARE(surface.videoOverlayReaderCount(), 0);
        QCOMPARE(surface.videoOverlayCachedFrameCount(), 0);
    }
};
QTEST_MAIN(PreviewSurfaceTests)
#include "PreviewSurfaceTests.moc"
