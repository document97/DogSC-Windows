// Contracts of DogSCApp/EditorPlaybackController.swift and its scrubbing,
// paused-frame, hover and timeline-observer extensions, driven through a
// scripted transport whose seeks land when the test says so.
#include "editor/EditorPlaybackController.h"
#include <QSignalSpy>
#include <QtTest>
using namespace dogsc;
namespace {
struct Seek {
    double time, toleranceBefore, toleranceAfter;
    std::function<void(bool)> completion;
};
class ScriptedTransport final : public EditorPlaybackTransport {
  public:
    QString name;
    double time = 0;
    float playbackRate = 0;
    QVector<Seek> pending;
    QVector<Seek> history;
    QStringList calls;
    QVector<double> hostTimes;
    std::function<void()> didPlayToEnd;
    std::function<void(QString)> failed;
    AudioStyle audio;
    int audioUpdates = 0;

    double currentTime() const override {
        return time;
    }
    float rate() const override {
        return playbackRate;
    }
    bool clockIsAdvancing() const override {
        return playbackRate != 0;
    }
    void play() override {
        playbackRate = 1;
        calls << "play";
    }
    void playImmediately(float rate) override {
        playbackRate = rate;
        calls << QString("playImmediately %1").arg(rate);
    }
    void play(double itemTime, double hostTime, float rate) override {
        time = itemTime;
        playbackRate = rate;
        hostTimes << hostTime;
        calls << QString("playAt %1").arg(itemTime);
    }
    void pause() override {
        playbackRate = 0;
        calls << "pause";
    }
    void cancelPendingSeeks() override {
        // Cancelled seeks complete with `false` on a later turn.
        for (auto &seek : pending)
            QMetaObject::invokeMethod(
                qApp, [completion = seek.completion] { completion(false); }, Qt::QueuedConnection);
        pending.clear();
    }
    void seek(double target, double before, double after,
              std::function<void(bool)> completion) override {
        pending.push_back({target, before, after, std::move(completion)});
        history.push_back({target, before, after, {}});
    }
    void setAudio(const AudioStyle &style,
                  const QMap<QString, PrimarySegmentAudioOverrides> &) override {
        audio = style;
        ++audioUpdates;
    }
    void setEventHandlers(std::function<void()> end, std::function<void(QString)> failure) override {
        didPlayToEnd = std::move(end);
        failed = std::move(failure);
    }
    // Lands the oldest pending seek.
    bool land(bool finished = true) {
        if (pending.isEmpty())
            return false;
        auto seek = pending.takeFirst();
        if (finished)
            time = seek.time;
        seek.completion(finished);
        return true;
    }
};
class ScriptedOutput final : public EditorPlaybackVideoOutput {
  public:
    QString label;
    int requests = 0;
    void requestInitialFrame(double time,
                             std::function<void(std::optional<QImage>)> completion) override {
        ++requests;
        QImage image(4, 4, QImage::Format_RGB32);
        image.setText("label", label);
        image.setText("time", QString::number(time));
        completion(image);
    }
};
struct Rig {
    QVector<std::shared_ptr<ScriptedTransport>> screens, cameras;
    QVector<std::shared_ptr<ScriptedOutput>> screenOutputs, cameraOutputs;
    QVector<std::pair<EditorPlaybackRole, double>> pausedRequests;
    double uptime = 100;
    EditorPlaybackController controller{
        [this](const EditorPreparedMedia &, EditorPlaybackRole role, bool muted) {
            auto transport = std::make_shared<ScriptedTransport>();
            auto output = std::make_shared<ScriptedOutput>();
            const bool camera = role == EditorPlaybackRole::camera;
            transport->name = camera ? "camera" : "screen";
            output->label = QString("%1-%2").arg(transport->name).arg(
                camera ? cameras.size() : screens.size());
            Q_ASSERT(muted == camera);
            (camera ? cameras : screens) << transport;
            (camera ? cameraOutputs : screenOutputs) << output;
            return std::optional(EditorPlaybackItem{transport, output});
        },
        [this](const EditorPreparedMedia &, EditorPlaybackRole role, double time,
               const std::function<bool()> &) {
            QImage image(2, 2, QImage::Format_RGB32);
            image.setText("paused", QString("%1@%2")
                                        .arg(role == EditorPlaybackRole::camera ? "camera" : "screen")
                                        .arg(time));
            return std::optional(image);
        },
        [this] { return uptime; }};
    ScriptedTransport &screen() {
        return *screens.last();
    }
    ScriptedTransport &camera() {
        return *cameras.last();
    }
};
EditorPreparedMedia media(quint64 generation, double duration = 10,
                          std::optional<MediaTimeRange> cameraRange = MediaTimeRange{0, 4},
                          double cameraOffset = 0) {
    EditorMediaRequest request;
    request.editorSessionID = "editor";
    request.source = EditorMediaInput{"screen.mp4", {}};
    MediaManifest manifest;
    manifest.screen.relativePath = "media/screen.mp4";
    if (cameraRange) {
        request.camera = EditorMediaInput{"camera.mp4", {}};
        MediaReference camera;
        camera.relativePath = "media/camera.mp4";
        camera.startOffset = cameraOffset;
        manifest.camera = camera;
    }
    request.mediaManifest = manifest;
    EditorPreparedMediaPayload payload{
        ProjectTimelineMediaPlan(std::nullopt, manifest, {0, duration}, std::nullopt, cameraRange),
        {},
        QSizeF(1920, 1080),
        std::nullopt,
        std::nullopt};
    payload.inventories.camera.videoFrameRate = 25;
    return {generation, request, std::make_shared<const EditorPreparedMediaPayload>(payload)};
}
QString pausedLabel(const std::optional<QImage> &image) {
    return image ? image->text("paused") + image->text("label") : QString("none");
}
void installReady(Rig &rig, const EditorPreparedMedia &prepared, double initialTime = 0) {
    rig.controller.install(prepared, {}, {}, 30, initialTime);
    QVERIFY(rig.screen().land());
    if (prepared.plan().camera && prepared.plan().camera->contains(initialTime))
        QVERIFY(rig.camera().land());
    QCOMPARE(rig.controller.lifecycle(), EditorPlaybackLifecycle::ready(prepared.generation));
}
} // namespace

class PlaybackControllerTests : public QObject {
    Q_OBJECT
  private slots:
    void clockAndCameraSyncPolicies() {
        using namespace EditorPlaybackClockPolicy;
        QCOMPARE(clampedTime(qQNaN(), 5), 0.0);
        QCOMPARE(clampedTime(7, 5), 5.0);
        QCOMPARE(clampedTime(-1, -3), 0.0);
        QCOMPARE(resolvedTime(2, 0, 0, 50, 1, true, 10), 2.0); // master wins
        QCOMPARE(resolvedTime(qQNaN(), 1, 10, 10.5, 1, true, 10), 1.5);
        QCOMPARE(resolvedTime(qQNaN(), 1, 10, 10.5, 1, false, 10), 1.0);
        QCOMPARE(resolvedTime(-1, 9.8, 10, 11, 1, true, 10), 10.0);
        using K = EditorCameraSyncAction::Kind;
        using EditorCameraSyncPolicy::action;
        QCOMPARE(action(1, false, 1, 1, 1, 25, false, false).kind, K::pauseAndHide);
        QCOMPARE(action(1, true, 1, 1, 1, 25, true, false).kind, K::waitForPendingSeek);
        // 25 FPS: 1.5 frames = 60 ms tolerance, seeking at half of it.
        QCOMPARE(action(1, true, 1.059, 1, 1, 25, false, false).kind, K::none);
        QCOMPARE(action(1, true, 1.061, 1, 1, 25, false, false),
                 (EditorCameraSyncAction{K::seek, 1, .03}));
        // Fast cameras never drop below the 40 ms floor.
        QCOMPARE(action(1, true, 1.039, 1, 1, 120, false, false).kind, K::none);
        QCOMPARE(action(1, true, qQNaN(), 1, 1, 25, false, false).kind, K::seek);
        QCOMPARE(action(1, true, 1, 1, 1, 25, true, true).kind, K::seek);
        QCOMPARE(action(1, true, 1, 0, 1, 25, false, false),
                 (EditorCameraSyncAction{K::matchRate, 0, 0, 0}));
        QCOMPARE(action(1, true, 1, 0, 0, 25, false, false).kind, K::none);
        QCOMPARE(action(1, true, 1, 1, 0, 25, false, false),
                 (EditorCameraSyncAction{K::matchRate, 0, 0, 1}));
        EditorScrubSeekCoalescer coalescer;
        coalescer.update(1);
        coalescer.update(2);
        QCOMPARE(coalescer.takePending(), std::optional(2.0));
        QVERIFY(!coalescer.takePending());
    }
    void installWaitsForExactSeeksAndTheFirstPictures() {
        Rig rig;
        QSignalSpy timeline(&rig.controller, &EditorPlaybackController::timelineChanged);
        rig.controller.install(std::nullopt, {}, {}, 30);
        QCOMPARE(rig.controller.lifecycle().kind, EditorPlaybackLifecycle::Kind::preparing);
        AudioStyle audio;
        audio.systemVolume = .5;
        rig.controller.install(media(1), audio, {}, 30, 1.25);
        QCOMPARE(rig.controller.lifecycle().kind, EditorPlaybackLifecycle::Kind::preparing);
        QCOMPARE(rig.screen().audio.systemVolume, .5);
        QVERIFY(!rig.controller.endpoints());
        // The camera is only seeked after the master, then both pictures load.
        QVERIFY(rig.cameras.size() == 1 && rig.camera().pending.isEmpty());
        QVERIFY(rig.screen().land());
        QCOMPARE(rig.camera().pending.size(), 1);
        QCOMPARE(rig.camera().pending.first().time, 1.25);
        QVERIFY(!rig.controller.endpoints());
        QVERIFY(rig.camera().land());
        QCOMPARE(rig.controller.lifecycle(), EditorPlaybackLifecycle::ready(1));
        QCOMPARE(rig.controller.endpoints()->generation, 1u);
        QCOMPARE(rig.controller.duration(), 10.0);
        QCOMPARE(rig.controller.outputTime(), 1.25);
        QVERIFY(rig.controller.canPlay());
        // v0.1.8: Initial decoded pair is installed directly without redundant paused re-decode.
        QCOMPARE(pausedLabel(rig.controller.pausedScreenImage()), QString("screen-0"));
        QCOMPARE(pausedLabel(rig.controller.pausedCameraImage()), QString("camera-0"));
        QVERIFY(!timeline.isEmpty());
        QCOMPARE(timeline.last().first().value<EditorPlaybackTimelineSnapshot>().duration, 10.0);
        // An end notification rewinds to the start.
        rig.screen().didPlayToEnd();
        QTRY_COMPARE(rig.controller.outputTime(), 0.0);
        // A playback failure is surfaced and stops the transport.
        rig.screen().failed("解码失败");
        QTRY_COMPARE(rig.controller.lifecycle(), EditorPlaybackLifecycle::failed("解码失败"));
        QCOMPARE(rig.controller.errorMessage(), QString("解码失败"));
    }
    void aReplacementHoldsTheLastGenerationUntilReady() {
        Rig rig;
        installReady(rig, media(1), 2);
        rig.controller.play();
        QVERIFY(rig.controller.isPlaying());
        rig.screen().time = 3.5; // the master advanced
        auto &first = rig.screen();
        rig.controller.install(media(2), {}, {}, 30);
        QCOMPARE(rig.controller.lifecycle().kind, EditorPlaybackLifecycle::Kind::preparing);
        QVERIFY(!rig.controller.isPlaying());
        QCOMPARE(rig.controller.outputTime(), 3.5);
        QCOMPARE(rig.controller.endpoints()->generation, 1u); // still renderable
        QCOMPARE(first.playbackRate, 0.f);
        QCOMPARE(rig.screen().pending.first().time, 3.5);
        QVERIFY(rig.screen().land());
        QVERIFY(rig.camera().land());
        QCOMPARE(rig.controller.endpoints()->generation, 2u);
        // A superseded install never swaps in and pauses immediately without seeking camera.
        rig.controller.install(media(3), {}, {}, 30);
        const auto stale = rig.screens.last();
        const auto staleCamera = rig.cameras.last();
        rig.controller.install(media(4), {}, {}, 30);
        QVERIFY(stale->land());
        QVERIFY(staleCamera->pending.isEmpty());
        QCOMPARE(stale->calls.last(), QString("pause"));
        QCOMPARE(rig.controller.endpoints()->generation, 2u);
        QVERIFY(rig.screen().land());
        QVERIFY(rig.camera().land());
        QCOMPARE(rig.controller.endpoints()->generation, 4u);
    }
    void sameGenerationCameraTimingReplacesOnlyTheCamera() {
        Rig rig;
        installReady(rig, media(1), 1);
        const auto screen = rig.screens.last();
        const auto screenOutput = rig.controller.endpoints()->screenOutput;
        rig.controller.install(media(1, 10, MediaTimeRange{0, 4}, .5), {}, {}, 30, std::nullopt, 7);
        QCOMPARE(rig.screens.size(), 1);
        QCOMPARE(rig.cameras.size(), 2);
        QCOMPARE(rig.camera().pending.first().time, 1.0);
        QVERIFY(rig.camera().land());
        QCOMPARE(rig.controller.endpoints()->screenOutput, screenOutput);
        QCOMPARE(rig.controller.endpoints()->cameraOutput, rig.cameraOutputs.last());
        QCOMPARE(rig.controller.cameraTimingRevision(), 7u);
        QCOMPARE(rig.controller.lifecycle(), EditorPlaybackLifecycle::ready(1));
        // Unchanged camera timing only updates the audio mix.
        AudioStyle audio;
        audio.isMicrophoneMuted = true;
        rig.controller.install(media(1, 10, MediaTimeRange{0, 4}, .5), audio, {}, 30);
        QCOMPARE(rig.cameras.size(), 2);
        QVERIFY(screen->audio.isMicrophoneMuted);
    }
    void playStartsCameraAndMasterOnOneHostEdge() {
        Rig rig;
        installReady(rig, media(1), 1);
        QTRY_VERIFY(rig.controller.pausedScreenImage().has_value());
        rig.controller.play();
        QVERIFY(rig.controller.isPlaying());
        // SYNC-001: the master waits for the camera's exact seek.
        QCOMPARE(rig.screen().playbackRate, 0.f);
        QCOMPARE(rig.camera().pending.size(), 1);
        rig.uptime = 200;
        QVERIFY(rig.camera().land());
        QCOMPARE(rig.screen().hostTimes, QVector<double>{200.015});
        QCOMPARE(rig.camera().hostTimes, QVector<double>{200.015});
        QVERIFY(!rig.controller.pausedScreenImage());
        // Pause samples the master clock and keeps the reveal intent.
        QSignalSpy timeline(&rig.controller, &EditorPlaybackController::timelineChanged);
        rig.screen().time = 2.5;
        rig.controller.pause(false);
        QVERIFY(!rig.controller.isPlaying());
        QCOMPARE(rig.controller.outputTime(), 2.5);
        QVERIFY(!timeline.first().first().value<EditorPlaybackTimelineSnapshot>().allowsViewportReveal);
        QVERIFY(rig.controller.timelineSnapshot().allowsViewportReveal);
        QTRY_COMPARE(pausedLabel(rig.controller.pausedScreenImage()), QString("screen@2.5"));
        // Without camera coverage the master starts at once.
        rig.controller.seek(6);
        QVERIFY(rig.screen().land());
        rig.controller.play();
        QCOMPARE(rig.screen().calls.last(), QString("play"));
        // At the end, play rewinds and resumes after the exact seek.
        rig.controller.seek(10);
        QVERIFY(rig.screen().land());
        rig.controller.play();
        QCOMPARE(rig.screen().pending.first().time, 0.0);
        QVERIFY(rig.screen().land());
        QVERIFY(rig.controller.isPlaying());
        QVERIFY(rig.camera().land());
        QCOMPARE(rig.screen().calls.last(), QString("playAt 0"));
    }
    void staleSeekCompletionsAreIgnored() {
        Rig rig;
        installReady(rig, media(1, 10, std::nullopt));
        rig.controller.seek(2);
        rig.controller.seek(5);
        QCOMPARE(rig.controller.outputTime(), 5.0);
        QTest::qWait(1); // cancelled completion of the first seek arrives
        QVERIFY(rig.screen().land());
        QCOMPARE(rig.controller.outputTime(), 5.0);
        QTRY_COMPARE(pausedLabel(rig.controller.pausedScreenImage()), QString("screen@5"));
        QVERIFY(!rig.controller.pausedCameraImage());
    }
    void scrubbingKeepsOneSeekInFlightAndEndsExactly() {
        Rig rig;
        installReady(rig, media(1, 10, std::nullopt));
        rig.controller.updateScrubbing(1);
        QVERIFY(rig.controller.scrubIsActive());
        rig.controller.updateScrubbing(2);
        rig.controller.updateScrubbing(3);
        QCOMPARE(rig.controller.outputTime(), 3.0);
        QCOMPARE(rig.screen().pending.size(), 1);
        QCOMPARE(rig.screen().pending.first().time, 1.0);
        const auto before = rig.controller.discontinuityID();
        QVERIFY(rig.screen().land());
        QCOMPARE(rig.controller.stationaryRenderTick()->outputTime, 1.0);
        QVERIFY(rig.controller.discontinuityID() > before);
        // The landing chases the latest target, never pulling the clock back.
        QCOMPARE(rig.screen().pending.first().time, 3.0);
        QCOMPARE(rig.controller.outputTime(), 3.0);
        rig.controller.updateScrubbing(4);
        rig.controller.endScrubbing();
        QVERIFY(!rig.controller.scrubIsActive());
        // The in-flight scrub seek is cancelled; one exact seek remains.
        QCOMPARE(rig.screen().pending.size(), 1);
        QCOMPARE(rig.screen().pending.first().time, 4.0);
        QVERIFY(rig.screen().land());
        QTRY_COMPARE(pausedLabel(rig.controller.pausedScreenImage()), QString("screen@4"));
    }
    void hoverPreviewLeavesTheLogicalClockAlone() {
        Rig rig;
        installReady(rig, media(1), 1);
        QSignalSpy timeline(&rig.controller, &EditorPlaybackController::timelineChanged);
        rig.controller.updateHoverPreview(2);
        rig.controller.updateHoverPreview(3);
        QVERIFY(rig.screen().pending.isEmpty()); // deferred to the next turn
        QTRY_COMPARE(rig.screen().pending.size(), 1);
        QCOMPARE(rig.screen().pending.first().time, 3.0);
        QVERIFY(!rig.controller.hoverPreviewTime());
        QVERIFY(rig.screen().land());
        QCOMPARE(rig.controller.hoverPreviewTime(), std::optional(3.0));
        QCOMPARE(rig.controller.hoverRenderTick()->outputTime, 3.0);
        QCOMPARE(rig.controller.outputTime(), 1.0);
        QVERIFY(timeline.isEmpty());
        // Leaving returns the transport to the playhead.
        rig.controller.endHoverPreview();
        QVERIFY(!rig.controller.hoverPreviewTime());
        QCOMPARE(rig.screen().pending.last().time, 1.0);
        // Hover is ignored while playing.
        rig.controller.play();
        rig.controller.updateHoverPreview(5);
        QTest::qWait(5);
        QVERIFY(!rig.controller.hoverPreviewTime());
    }
    void spaceDuringPreparationIsDeferred() {
        Rig rig;
        rig.controller.install(media(1, 10, std::nullopt), {}, {}, 30);
        rig.controller.togglePlaybackFromUserIntent();
        rig.controller.togglePlaybackFromUserIntent();
        rig.controller.togglePlaybackFromUserIntent();
        QVERIFY(rig.screen().land());
        QVERIFY(rig.controller.isPlaying());
        QCOMPARE(rig.screen().calls.last(), QString("play"));
        rig.controller.setPreviewActive(false);
        QVERIFY(!rig.controller.isPlaying());
        rig.controller.play();
        QVERIFY(!rig.controller.isPlaying());
    }
    void renderTicksDriveTheCameraAndTheTimeline() {
        Rig rig;
        installReady(rig, media(1), 3.9);
        rig.controller.play();
        QVERIFY(rig.camera().land());
        QSignalSpy timeline(&rig.controller, &EditorPlaybackController::timelineChanged);
        rig.screen().time = 3.95;
        rig.camera().time = 3.95;
        auto tick = rig.controller.renderTick();
        QCOMPARE(tick->outputTime, 3.95);
        QVERIFY(tick->cameraIsAvailable && tick->isPlaying);
        QVERIFY(timeline.isEmpty()); // deferred until the frame is queued
        rig.controller.flushDeferredTimelineNotification();
        QCOMPARE(timeline.size(), 1);
        // Leaving the camera range is a discontinuity and hides the camera.
        rig.screen().time = 4.2;
        const auto before = tick->discontinuityID;
        tick = rig.controller.renderTick();
        QVERIFY(!tick->cameraIsAvailable);
        QVERIFY(tick->discontinuityID > before);
        QCOMPARE(rig.camera().calls.last(), QString("pause"));
        // A display item time wins over the transport sample.
        QCOMPARE(rig.controller.renderTick(4.5)->outputTime, 4.5);
        // Camera drift beyond 1.5 frames is repaired with a tolerant seek.
        rig.controller.seek(1, false);
        QVERIFY(rig.screen().land());
        if (!rig.camera().pending.isEmpty())
            QVERIFY(rig.camera().land());
        QTest::qWait(1);
        rig.screen().time = 1.0;
        rig.camera().time = 1.2;
        rig.camera().pending.clear();
        rig.controller.renderTick();
        QCOMPARE(rig.camera().pending.size(), 1);
        QCOMPARE(rig.camera().pending.first().toleranceBefore, .03);
        rig.uptime = 300;
        rig.screen().time = 1.1;
        QVERIFY(rig.camera().land());
        QCOMPARE(rig.camera().hostTimes.last(), 300.01);
        QCOMPARE(rig.camera().calls.last(), QString("playAt 1.1"));
    }
    void cameraSyncAuditionReviewsTheInstalledTiming() {
        Rig rig;
        installReady(rig, media(1), 2);
        rig.controller.scheduleCameraSyncAudition(2);
        QVERIFY(rig.controller.cameraSyncAuditionIsActive());
        QVERIFY(rig.screen().pending.isEmpty()); // waits for the new camera timing
        rig.controller.install(media(1, 10, MediaTimeRange{0, 4}, .2), {}, {}, 30, std::nullopt, 1);
        QVERIFY(rig.camera().land());
        QCOMPARE(rig.screen().pending.last().time, 1.65);
        while (!rig.screen().pending.isEmpty())
            rig.screen().land();
        QVERIFY(rig.controller.isPlaying());
        QVERIFY(rig.camera().land());
        rig.screen().time = 3.24;
        rig.controller.renderTick();
        QTRY_VERIFY_WITH_TIMEOUT(!rig.controller.isPlaying(), 2000);
        QCOMPARE(rig.screen().pending.last().time, 2.0);
        QVERIFY(!rig.controller.cameraSyncAuditionIsActive());
        // Cancelling while waiting leaves nothing behind.
        rig.controller.scheduleCameraSyncAudition(1);
        rig.controller.cancelCameraSyncAudition();
        QVERIFY(!rig.controller.cameraSyncAuditionIsActive());
        rig.controller.invalidate();
        QCOMPARE(rig.controller.lifecycle().kind, EditorPlaybackLifecycle::Kind::empty);
        QVERIFY(!rig.controller.endpoints());
        QCOMPARE(rig.controller.outputTime(), 0.0);
    }

    void phase8MonitorSpeedAndLoopPlaybackContract() {
        Rig rig;
        installReady(rig, media(1, 6.0));

        // 1. Default playback rate is 1.0x and clamps cleanly to [0.5x, 2.0x].
        QCOMPARE(rig.controller.playbackRate(), 1.0f);
        rig.controller.setPlaybackRate(3.5f);
        QCOMPARE(rig.controller.playbackRate(), 2.0f);
        rig.controller.setPlaybackRate(0.1f);
        QCOMPARE(rig.controller.playbackRate(), 0.5f);
        rig.controller.setPlaybackRate(1.5f);
        QCOMPARE(rig.controller.playbackRate(), 1.5f);

        // 2. Starting playback propagates the configured rate; live rate change updates transport immediately.
        rig.controller.togglePlayback();
        QVERIFY(rig.controller.isPlaying());
        QVERIFY(rig.camera().land());
        QCOMPARE(rig.screen().playbackRate, 1.5f);
        QCOMPARE(rig.camera().playbackRate, 1.5f);
        rig.controller.setPlaybackRate(2.0f);
        QCOMPARE(rig.screen().playbackRate, 2.0f);

        // 3. Loop playback enabled wraps didPlayToEnd back to 0.0 while keeping playback active.
        QCOMPARE(rig.controller.loopPlaybackEnabled(), false);
        rig.controller.setLoopPlaybackEnabled(true);
        QCOMPARE(rig.controller.loopPlaybackEnabled(), true);
        rig.screen().pending.clear();
        rig.screen().didPlayToEnd();
        QTRY_VERIFY(!rig.screen().pending.isEmpty());
        QCOMPARE(rig.screen().pending.last().time, 0.0);
        QVERIFY(rig.screen().land());
        QVERIFY(rig.controller.isPlaying());
        QVERIFY(rig.camera().land());

        // 4. Disabling loop playback stops cleanly at end.
        rig.controller.setLoopPlaybackEnabled(false);
        rig.screen().didPlayToEnd();
        QTRY_VERIFY(!rig.controller.isPlaying());
    }
};
QTEST_GUILESS_MAIN(PlaybackControllerTests)
#include "PlaybackControllerTests.moc"
