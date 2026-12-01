#include "recording/RecordingRun.h"
#include "recording/ScreenRecorderRunSafety.h"
#include "recording/RecordingTrackFinalizer.h"
#include "recording/RecordingDiagnostics.h"
#include "recording/CaptureOutput.h"
#include "recording/CaptureSelection.h"
#include "recording/CameraCaptureDiagnostics.h"
#include <QTemporaryDir>
#include <atomic>
#include <thread>
#include <QtTest>
using namespace dogsc;

namespace {
struct FakeSink : CaptureSampleSink {
    struct Shared {
        std::mutex mutex;
        QVector<double> video, audio;
        std::optional<double> started;
        bool failVideo = false, refuseAudio = false, cancelled = false, finished = false;
    };
    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
    bool audio = true, broken = false;
    bool hasAudio() const override { return audio; }
    bool start(double t) override { shared->started = t; return true; }
    bool failed() const override { return broken; }
    std::optional<QString> error() const override {
        return broken ? std::optional(QStringLiteral("设备已移除")) : std::nullopt;
    }
    bool readyForVideo() override { return true; }
    bool appendVideo(const CaptureVideoSample &, double t) override {
        if (shared->failVideo) { broken = true; return false; }
        std::lock_guard lock(shared->mutex);
        shared->video << t;
        return true;
    }
    bool readyForAudio() override { return true; }
    bool appendAudio(const CaptureAudioSample &, double t) override {
        if (shared->refuseAudio) return false;
        std::lock_guard lock(shared->mutex);
        shared->audio << t;
        return true;
    }
    bool finish() override { shared->finished = true; return true; }
    void cancel() override { shared->cancelled = true; }
};
CaptureVideoSample frame(double t, bool complete = true) { return {t, complete, {}}; }
CaptureAudioSample sound(double t, int rate = 48000) { return {t, {rate, 2, 32, true}, true, {}}; }
} // namespace

class RecordingTests : public QObject {
    Q_OBJECT
  private:
    static CaptureSelectionTarget display(quint32 id = 7) {
        return {CaptureSelectionTarget::Display{id, QStringLiteral("内建显示器")}};
    }
    template <class F> static RecordingPlanError::Kind kindOf(F &&f) {
        try {
            f();
        } catch (const RecordingPlanError &e) {
            return e.kind;
        }
        qFatal("expected RecordingPlanError");
        return {};
    }
  private slots:
    void planRejectsATargetThatDoesNotMatchTheConfiguration() {
        const auto target = display();
        CaptureConfiguration configuration = target.materializing({});
        configuration.displayId = 8;
        QCOMPARE(kindOf([&] { RecordingPlan::make(target, configuration, {}); }),
                 RecordingPlanError::Kind::targetDoesNotMatchConfiguration);
        QCOMPARE(QString::fromStdString(RecordingPlanError(
                     RecordingPlanError::Kind::targetDoesNotMatchConfiguration).what()),
                 QStringLiteral("录制目标已变更，请重新选择显示器、窗口或区域。"));
    }
    void planValidatesTargetsAndEnabledInputs() {
        const auto zero = display(0);
        QCOMPARE(kindOf([&] { RecordingPlan::make(zero, zero.materializing({}), {}); }),
                 RecordingPlanError::Kind::invalidDisplay);
        CaptureSelectionTarget area{CaptureSelectionTarget::Area{std::nullopt, std::nullopt, {}}};
        QCOMPARE(kindOf([&] { RecordingPlan::make(area, area.materializing({}), {}); }),
                 RecordingPlanError::Kind::invalidArea);
        CaptureConfiguration camera;
        camera.recordsCamera = true;
        camera = display().materializing(camera);
        QCOMPARE(kindOf([&] { RecordingPlan::make(display(), camera, {}); }),
                 RecordingPlanError::Kind::missingCamera);
        CaptureConfiguration microphone;
        microphone.recordsMicrophone = true;
        microphone.microphoneDeviceId = QString();
        microphone = display().materializing(microphone);
        QCOMPARE(kindOf([&] { RecordingPlan::make(display(), microphone, {}); }),
                 RecordingPlanError::Kind::missingMicrophone);
    }
    void materializingDropsSelectedApplicationAudioWithoutAnApplication() {
        CaptureConfiguration base;
        base.systemAudioScope = SystemAudioScope::selectedApplication;
        base.displayName = QStringLiteral("stale");
        CaptureSelectionTarget window{
            CaptureSelectionTarget::Window{3, QStringLiteral("Notes"), std::nullopt, std::nullopt}};
        auto result = window.materializing(base);
        QCOMPARE(result.source, CaptureSource::window);
        QCOMPARE(result.systemAudioScope, SystemAudioScope::all);
        QVERIFY(!result.displayName);
        CaptureSelectionTarget app{CaptureSelectionTarget::Window{
            3, QStringLiteral("Notes"), QStringLiteral("notes.exe"), QStringLiteral("Notes")}};
        QCOMPARE(app.materializing(base).systemAudioScope, SystemAudioScope::selectedApplication);
        CaptureSelectionTarget area{CaptureSelectionTarget::Area{1, std::nullopt, {0.5, 0.5, 1, 1}}};
        result = area.materializing(base);
        QCOMPARE(result.systemAudioScope, SystemAudioScope::all);
        QCOMPARE(*result.area, (NormalizedRect{0.5, 0.5, 1, 1}).constrained());
    }
    void planFreezesExactInputRequestsAndTheInitialManifest() {
        CaptureConfiguration configuration;
        configuration.recordsCamera = true;
        configuration.cameraDeviceId = QStringLiteral("cam");
        configuration.recordsMicrophone = true;
        configuration.microphoneDeviceId = QStringLiteral("mic");
        configuration.captureCodec = CaptureCodec::h264;
        configuration = display().materializing(configuration);
        const auto plan = RecordingPlan::make(display(), configuration, QRectF(0, 0, 100, 50));
        QCOMPARE(plan.inputDeviceRequests,
                 (QVector<CaptureInputDeviceRequest>{
                     {CaptureInputDeviceRole::camera, QStringLiteral("cam")},
                     {CaptureInputDeviceRole::microphone, QStringLiteral("mic")}}));
        const auto manifest = plan.initialMediaManifest();
        QCOMPARE(manifest.screen.relativePath, QStringLiteral("media/screen-0001.mp4"));
        QCOMPARE(manifest.camera->relativePath, QStringLiteral("media/camera-0001.mov"));
        QCOMPARE(manifest.microphone->relativePath, QStringLiteral("media/microphone.m4a"));
        QCOMPARE(manifest.pointerEvents->relativePath, QStringLiteral("events/pointer.jsonl"));
    }
    void availabilityIsCheckedAgainstLiveCatalogs() {
        const auto plan = RecordingPlan::make(display(), display().materializing({}), {});
        plan.validateAvailability({7}, {});
        QCOMPARE(kindOf([&] { plan.validateAvailability({8}, {7}); }),
                 RecordingPlanError::Kind::displayUnavailable);
        CaptureSelectionTarget window{CaptureSelectionTarget::Window{9, {}, {}, {}}};
        const auto windowPlan = RecordingPlan::make(window, window.materializing({}), {});
        QCOMPARE(kindOf([&] { windowPlan.validateAvailability({9}, {}); }),
                 RecordingPlanError::Kind::windowUnavailable);
    }
    void staleRunIdsCannotMutateANewerRun() {
        const auto plan = RecordingPlan::make(display(), display().materializing({}), {});
        RecordingRunState state;
        const auto first = state.begin(plan);
        QVERIFY(state.markStarted(RecordingStartedTrack::pointer, first.id));
        const auto second = state.begin(plan);
        QVERIFY(!state.markStarted(RecordingStartedTrack::screen, first.id));
        QVERIFY(!state.end(first.id));
        QVERIFY(state.markStarted(RecordingStartedTrack::screen, second.id));
        const auto ended = state.end(second.id);
        QVERIFY(ended && ended->hasStarted(RecordingStartedTrack::screen));
        QVERIFY(!ended->hasStarted(RecordingStartedTrack::pointer));
        QVERIFY(!state.active());
    }
    void runSafetyRejectsLateCallbacksFromAnEndedRun() {
        ScreenRecorderRunSafetyState state;
        const QUuid runId = QUuid::createUuid();
        const auto token = std::get<ScreenRecorderRunToken>(state.begin(runId));
        QCOMPARE(std::get<ScreenRecorderRunAlreadyActive>(state.begin(QUuid::createUuid())).runId,
                 runId);
        QVERIFY(state.registerStreams(1, 2, token));
        QCOMPARE(*state.role(1, token), ScreenRecorderStreamRole::primary);
        QCOMPARE(*state.role(2, token), ScreenRecorderStreamRole::secondary);
        QVERIFY(!state.role(3, token));
        QVERIFY(!state.claimTerminal(QStringLiteral("early"), token));
        QVERIFY(state.markCapturing(token));
        QCOMPARE(*state.tokenForDelegate(2), token);
        QVERIFY(state.claimTerminal(QStringLiteral("stream stopped"), token));
        QVERIFY(!state.claimTerminal(QStringLiteral("second"), token));
        QVERIFY(!state.tokenForDelegate(1));
        QCOMPARE(*state.terminalError(runId), QStringLiteral("stream stopped"));
        QCOMPARE(*state.beginStopping(runId), token);
        QVERIFY(!state.beginStopping(runId));
        QVERIFY(state.end(token));
        QVERIFY(!state.end(token));
        const auto next = std::get<ScreenRecorderRunToken>(state.begin(runId));
        QVERIFY(next.streamGeneration > token.streamGeneration);
        QVERIFY(!state.markCapturing(token));
    }
    void deferredStartFailureBlocksCapturing() {
        ScreenRecorderRunSafetyState state;
        const auto token = std::get<ScreenRecorderRunToken>(state.begin(QUuid::createUuid()));
        QVERIFY(state.deferTerminalDuringStart(QStringLiteral("lost"), token));
        QVERIFY(!state.deferTerminalDuringStart(QStringLiteral("again"), token));
        QVERIFY(!state.markCapturing(token));
        QCOMPARE(*state.lifecycle(token), ScreenRecorderRunLifecycle::starting);
    }
    void onlyTheLatestSurfaceUpdateApplies() {
        ScreenRecorderRunSafetyState state;
        const QUuid runId = QUuid::createUuid();
        const auto token = std::get<ScreenRecorderRunToken>(state.begin(runId));
        state.registerStreams(5, std::nullopt, token);
        QVERIFY(!state.makeSurfaceUpdate(runId));
        state.markCapturing(token);
        const auto first = *state.makeSurfaceUpdate(runId);
        const auto second = *state.makeSurfaceUpdate(runId);
        QCOMPARE(state.surfaceUpdateDecision(first, false), ScreenRecorderSurfaceUpdateDecision::stale);
        QCOMPARE(state.surfaceUpdateDecision(second, true),
                 ScreenRecorderSurfaceUpdateDecision::cancelled);
        QCOMPARE(state.surfaceUpdateDecision(second, false),
                 ScreenRecorderSurfaceUpdateDecision::apply);
        state.beginStopping(runId);
        QCOMPARE(state.surfaceUpdateDecision(second, false),
                 ScreenRecorderSurfaceUpdateDecision::stale);
    }
    void captureOutputTerminalFailureKeepsTheFirstStage() {
        CaptureOutputTerminalState terminal;
        QVERIFY(terminal.claim(CaptureOutputTerminalStage::videoAppend));
        QVERIFY(!terminal.claim(CaptureOutputTerminalStage::audioAppend));
        const CaptureOutputTerminalFailure failure{*terminal.stage, QStringLiteral("磁盘已满")};
        QCOMPARE(failure.errorCode(), 2);
        QCOMPARE(failure.message(), QStringLiteral("写入视频帧失败：磁盘已满"));
    }
    void finalizerFreezesPointerFirstAndCollectsEveryTrackFailure() {
        std::atomic<int> order{0};
        int pointerOrder = -1, screenOrder = -1;
        RecordingTrackFinalizer finalizer({
            [&](const QUuid &) {
                pointerOrder = order++;
                return QVector<PointerEvent>(2);
            },
            [&](const QUuid &) {
                screenOrder = order++;
                return std::optional<QString>(QStringLiteral("screen.mp4"));
            },
            [](const QUuid &) {},
            [](const QUuid &) { throw std::runtime_error("设备已拔出"); },
        });
        const QUuid id = QUuid::createUuid();
        const RecordingTrackFinalizationRequest request{
            id,
            quint8(quint8(RecordingStartedTrack::screen) | quint8(RecordingStartedTrack::pointer) |
                   quint8(RecordingStartedTrack::microphone)),
            RecordingTrackFinalizationIntent::commit()};
        const auto result = finalizer.finalize(request, id);
        QCOMPARE(pointerOrder, 0);
        QCOMPARE(screenOrder, 1);
        QCOMPARE(result.pointerEvents.size(), 2);
        QCOMPARE(result.outcomes.size(), 2);
        QCOMPARE(*result.outputPath(RecordingTrackStopTarget::screen), QStringLiteral("screen.mp4"));
        QCOMPARE(result.failures().size(), 1);
        QCOMPARE(result.failures()[0].errorDescription(),
                 QStringLiteral("麦克风轨道停止失败：设备已拔出"));
        QCOMPARE(RecordingPreparationRollbackError(QStringLiteral("启动失败"), result.failures()).what(),
                 std::string("启动失败；麦克风轨道停止失败：设备已拔出"));
    }
    void finalizerSharesOneResultPerRunAndRefusesConflicts() {
        std::atomic<int> screenStops{0};
        std::promise<void> release;
        auto released = release.get_future().share();
        RecordingTrackFinalizer finalizer({
            [](const QUuid &) { return QVector<PointerEvent>{}; },
            [&](const QUuid &) {
                ++screenStops;
                released.wait();
                return std::optional<QString>();
            },
            {}, {},
        });
        const QUuid id = QUuid::createUuid();
        const RecordingTrackFinalizationRequest request{
            id, quint8(RecordingStartedTrack::screen), RecordingTrackFinalizationIntent::commit()};
        auto kindOfCall = [&](const RecordingTrackFinalizationRequest &r, std::optional<QUuid> current) {
            try {
                finalizer.finalize(r, current);
            } catch (const RecordingTrackFinalizerError &e) {
                return int(e.kind);
            }
            return -1;
        };
        QCOMPARE(kindOfCall(request, QUuid::createUuid()),
                 int(RecordingTrackFinalizerError::Kind::staleRun));
        std::thread first([&] { finalizer.finalize(request, id); });
        while (screenStops == 0) std::this_thread::yield();
        auto discard = request;
        discard.intent = RecordingTrackFinalizationIntent::discard(false);
        QCOMPARE(kindOfCall(discard, id), int(RecordingTrackFinalizerError::Kind::intentConflict));
        auto other = request;
        other.runId = QUuid::createUuid();
        QCOMPARE(kindOfCall(other, other.runId),
                 int(RecordingTrackFinalizerError::Kind::anotherRunFinalizing));
        std::thread second([&] { finalizer.finalize(request, std::nullopt); });
        release.set_value();
        first.join();
        second.join();
        QCOMPARE(screenStops.load(), 1);
        finalizer.finalize(request, std::nullopt);
        QCOMPARE(screenStops.load(), 1);
        QCOMPARE(kindOfCall(discard, id), int(RecordingTrackFinalizerError::Kind::intentConflict));
    }
    void performanceSummaryKeepsPeaksMinimaAndWorstThermalState() {
        const auto a = RecordingPerformanceSample::make(1, 30, 140, 100, std::nullopt, 500,
                                                        RecordingThermalState::fair);
        QCOMPARE(a.systemCPUPercent, 100.0);
        const auto b = RecordingPerformanceSample::make(qQNaN(), 50, 20, 80, 7, 300,
                                                        RecordingThermalState::unknown);
        QCOMPARE(b.elapsed, 0.0);
        const auto summary = RecordingPerformanceSummary::from({a, b});
        QCOMPARE(summary.sampleCount, 2);
        QCOMPARE(summary.peakProcessCPUPercent, 50.0);
        QCOMPARE(summary.peakProcessResidentBytes, quint64(100));
        QCOMPARE(*summary.peakProcessMetalAllocatedBytes, quint64(7));
        QCOMPARE(*summary.minimumAvailableDiskBytes, qint64(300));
        QCOMPARE(summary.worstThermalState, RecordingThermalState::fair);
        QCOMPARE(RecordingPerformanceSummary::from(QVector<RecordingPerformanceSample>{})
                     .worstThermalState,
                 RecordingThermalState::unknown);
    }
    void recoveryJournalWritesAManifestTheStoreCanRecover() {
        QTemporaryDir dir;
        const RecordingSession session(dir.filePath("take.dogsc"));
        QDir().mkpath(session.recordingPath("media"));
        QFile screen(session.recordingPath("media/screen-0001.mp4"));
        QVERIFY(screen.open(QIODevice::WriteOnly));
        screen.write(QByteArray(4096, 'x'));
        screen.close();
        RecordingPerformanceMonitor monitor(session.packagePath);
        FrameRateMeasurement measurement;
        measurement.receivedFrames = 120;
        measurement.deliveredFrames = 118;
        measurement.elapsed = 2;
        RecordingRecoverySnapshot snapshot{QStringLiteral("recording"), session, 60, measurement};
        snapshot.systemAudioDiagnostics = QJsonObject{
            {"receivedSampleBuffers", 10}, {"appendedSampleBuffers", 10}, {"ingressDrops", 0},
            {"writerBackpressureDrops", 0}, {"invalidTimestampDrops", 0},
            {"nonMonotonicTimestampDrops", 0}, {"formatChangeDrops", 0}, {"otherDrops", 0},
            {"elapsed", 2.0}, {"maximumSampleInterval", 0.02}};
        snapshot.performanceMonitor = &monitor;
        snapshot.appendsPerformanceSample = true;
        RecordingRecoveryJournal journal;
        journal.persist(snapshot);
        journal.persist(snapshot);
        const auto info = ProjectStore::recoveryManifest(session.packagePath);
        QVERIFY(info);
        QCOMPARE(info->state, QStringLiteral("recording"));
        QCOMPARE(info->fileSize, qint64(4096));
        QCOMPARE(*info->performanceDiagnosticsFile,
                 QStringLiteral("recovery/recording-performance.jsonl"));
        QCOMPARE(info->performanceSummary->value("sampleCount").toInt(), 2);
        QVERIFY(info->systemAudioDiagnostics);
        QVERIFY(ProjectStore::isRecoverableProject(session.packagePath));
        QFile lines(session.recordingDiagnosticsPath());
        QVERIFY(lines.open(QIODevice::ReadOnly));
        QCOMPARE(lines.readAll().count('\n'), 2);
        snapshot.state = QStringLiteral("completed");
        snapshot.performanceMonitor = nullptr;
        journal.persist(snapshot);
        QVERIFY(!ProjectStore::isRecoverableProject(session.packagePath));
    }
    void captureOutputClosesPausedGapsAndPublishesMarkerOffsets() {
        auto sink = std::make_unique<FakeSink>();
        auto shared = sink->shared;
        double wall = 1000;
        CaptureOutput output(std::move(sink), 10, {}, {}, [&] { return wall; });
        QVERIFY(!output.recordedSourceTime(100));
        output.submitVideo(frame(100.0));
        output.submitVideo(frame(100.1));
        output.submitVideo(frame(100.05)); // non-monotonic
        output.submitVideo(frame(100.15, false)); // idle
        output.submitVideo(frame(100.2));
        output.drain();
        QCOMPARE(*output.recordedSourceTime(100.5), 0.5);
        wall = 1001;
        output.setPaused(true);
        QVERIFY(!output.recordedSourceTime(100.5));
        output.submitVideo(frame(100.5));
        output.submitAudio(sound(100.5));
        wall = 1003;
        output.setPaused(false);
        output.submitVideo(frame(102.0));
        output.submitVideo(frame(102.1));
        output.drain();
        QCOMPARE(shared->video.size(), 5);
        QVERIFY(qAbs(shared->video[3] - 0.3) < 1e-9);
        QVERIFY(qAbs(shared->video[4] - 0.4) < 1e-9);
        QVERIFY(qAbs(*output.recordedSourceTime(102.5) - 0.8) < 1e-9);
        QCOMPARE(*output.firstFrameHostTime(), 100.0);
        wall = 1004;
        const auto measurement = output.finish();
        QVERIFY(shared->finished);
        QCOMPARE(measurement->receivedFrames, 5);
        QCOMPARE(measurement->writerDroppedFrames, 1);
        QCOMPARE(measurement->idleFrames, 1);
        QCOMPARE(measurement->elapsed, 2.0); // 4 s wall minus 2 s paused
        QCOMPARE(measurement->intervalDiagnostics.sampleCount, 4);
    }
    void systemAudioDegradesInsteadOfFailingTheVideo() {
        auto sink = std::make_unique<FakeSink>();
        auto shared = sink->shared;
        CaptureOutput output(std::move(sink), 30, {}, {});
        output.submitAudio(sound(9.9)); // before the session starts: ignored
        output.submitVideo(frame(10.0));
        output.submitAudio(sound(10.0));
        output.submitAudio(sound(10.02));
        output.submitAudio(sound(10.01)); // non-monotonic
        output.submitAudio(sound(10.04, 44100)); // format change
        output.submitAudio(sound(10.06));
        output.submitVideo(frame(10.1));
        output.drain();
        auto diagnostics = *output.currentAudioDiagnostics();
        QCOMPARE(diagnostics.receivedSampleBuffers, 5);
        QCOMPARE(diagnostics.appendedSampleBuffers, 2);
        QCOMPARE(diagnostics.nonMonotonicTimestampDrops, 1);
        QCOMPARE(diagnostics.formatChangeDrops, 1);
        QCOMPARE(diagnostics.otherDrops, 1);
        QCOMPARE(output.droppedAudioSamples(), 3);
        QCOMPARE(shared->video.size(), 2);
        QVERIFY(!output.currentTerminalError());

        auto lagging = std::make_unique<FakeSink>();
        auto lagShared = lagging->shared;
        CaptureOutput lagOutput(std::move(lagging), 30, {}, {});
        lagOutput.submitVideo(frame(0));
        lagOutput.submitVideo(frame(3));
        lagOutput.submitAudio(sound(0.5)); // 2.5 s behind video
        lagOutput.submitAudio(sound(3));
        lagOutput.drain();
        QVERIFY(lagShared->audio.isEmpty());
        QCOMPARE(lagOutput.currentAudioDiagnostics()->otherDrops, 2);
    }
    void writerFailureIsTerminalOnceAndFailsFinish() {
        auto sink = std::make_unique<FakeSink>();
        sink->shared->failVideo = true;
        auto shared = sink->shared;
        std::atomic<int> events{0};
        QString message;
        CaptureOutput output(std::move(sink), 30, {}, [&](const CaptureOutputTerminalEvent &e) {
            ++events;
            message = e.message;
        });
        output.submitVideo(frame(1));
        output.submitVideo(frame(2));
        output.drain();
        QCOMPARE(events.load(), 1);
        QCOMPARE(message, QStringLiteral("写入视频帧失败：设备已移除"));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, output.waitForFirstFrame());
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, output.finish());
        QVERIFY(shared->cancelled);
    }
    void firstFrameWaitAndEmptyFinishReportNoFrames() {
        CaptureOutput empty(std::make_unique<FakeSink>(), 30, {}, {});
        try {
            empty.waitForFirstFrame(std::chrono::milliseconds(30));
            QFAIL("expected noFrames");
        } catch (const ScreenRecorderError &e) {
            QCOMPARE(e.kind, ScreenRecorderError::Kind::noFrames);
        }
        try {
            empty.finish();
            QFAIL("expected noFrames");
        } catch (const ScreenRecorderError &e) {
            QCOMPARE(e.kind, ScreenRecorderError::Kind::noFrames);
        }
        CaptureOutput output(std::make_unique<FakeSink>(), 30, {}, {}, [] { return 42.0; });
        std::thread late([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            output.submitVideo(frame(5));
        });
        QCOMPARE(output.waitForFirstFrame(std::chrono::seconds(5)), 42.0);
        late.join();
        QCOMPARE(output.waitForFirstFrame(), 42.0);
    }
    void selectionTokensRejectStaleSelectorCallbacks() {
        CaptureSelectionCoordinator coordinator;
        int changes = 0;
        coordinator.onStateChange = [&](const CaptureSelectionState &) { ++changes; };
        const auto first = coordinator.choose(CaptureSource::display);
        const CaptureSelectionTarget display{CaptureSelectionTarget::Display{1, "A"}};
        const CaptureSelectionTarget window{CaptureSelectionTarget::Window{7, "W", {}, {}}};
        QVERIFY(!coordinator.confirm(window, first.token)); // source mismatch
        QVERIFY(coordinator.confirm(display, first.token));
        QVERIFY(coordinator.state().canStartRecording());
        const auto second = coordinator.choose(CaptureSource::window);
        QVERIFY(second.token != first.token);
        QVERIFY(!coordinator.state().canStartRecording());
        QVERIFY(!coordinator.confirm(display, first.token));
        QVERIFY(!coordinator.cancel(first.token));
        QVERIFY(coordinator.confirm(window, second.token));
        QVERIFY(coordinator.unlock(second.token));
        QCOMPARE(coordinator.state().selectedSource(), std::optional(CaptureSource::window));
        QVERIFY(!coordinator.unlock(second.token)); // already selecting
        QVERIFY(coordinator.cancel(second.token));
        QVERIFY(coordinator.state().isIdle());
        QVERIFY(!coordinator.reset());
        QCOMPARE(changes, 6);
        QVERIFY(coordinator.choose(CaptureSource::area).token > second.token);
    }
    void readinessEstimatesOneMinuteAndWarnsHonestly() {
        const auto ok = CaptureReadiness::make({2560, 1440}, 60, 60, CaptureCodec::hevc,
                                               qint64(10) << 30);
        // 2560x1440@60 -> clamp(pixels*60/6, 12M, 100M) = 36.864 Mbps (+192 kbps audio).
        QCOMPARE(ok.estimatedOneMinuteBytes, qint64((36'864'000 + 192'000) * 60.0 / 8));
        QVERIFY(ok.hasSufficientDisk());
        QVERIFY(!ok.insufficientDiskMessage());
        QVERIFY(!ok.frameRateWarningText());
        const auto h264 = CaptureReadiness::make({5120, 2880}, 60, 60, CaptureCodec::h264, {});
        QCOMPARE(h264.estimatedOneMinuteBytes,
                 CaptureReadiness::estimatedRecordingBytes({4096, 2304}, 60, CaptureCodec::h264, 60));
        QVERIFY(h264.hasSufficientDisk()); // unknown free space never blocks
        const auto prores = CaptureReadiness::make({1280, 720}, 30, 60, CaptureCodec::proRes422, 1000);
        QCOMPARE(prores.estimatedOneMinuteBytes, qint64((110'592'000 + 192'000) * 60.0 / 8));
        QVERIFY(!prores.hasSufficientDisk());
        QVERIFY(prores.insufficientDiskMessage()->contains("1 分钟"));
        QVERIFY(prores.frameRateWarningText()->contains("仅报告 30 Hz"));
    }
    void cameraDiagnosticsCountRunsDropsAndFormatChanges() {
        const quint32 nv12 = 0x3231564e; // 'NV12'
        const CameraFrameLayout hd{1280, 720, nv12, 2, {1280, 1280}};
        const CameraFrameLayout fhd{1920, 1080, nv12, 2, {1920, 1920}};
        QVERIFY(hd.isStructurallyValid());
        QVERIFY(!CameraFrameLayout({1280, 720, nv12, 1, {1280}}).isStructurallyValid());
        CameraCaptureDiagnosticsRecorder recorder;
        QVERIFY(!recorder.snapshot());
        recorder.beginRecording();
        QVERIFY(!recorder.snapshot()); // nothing happened yet
        recorder.update([&](auto &d) {
            d.recordReceived(10.0, hd);
            d.recordAppendedFrame();
            d.recordReceived(10.1, hd);
            d.recordAppendedFrame();
            d.recordReceived(10.25, hd);
            d.recordReceived(10.3, {0, 0, nv12, 2, {0, 0}}); // invalid: ignored
            d.recordNonMonotonicTimestampDrop();
            d.recordSystemDrop(10.4, CameraSystemDropReason::discontinuity);
            d.beginNewIntervalRun(); // pause: 10.0 -> 10.4 = 0.4 s
            d.recordReceived(20.0, fhd);
            d.recordReceived(20.5, fhd);
            d.recordAppendedFrame();
        });
        auto live = recorder.snapshot();
        QVERIFY(live);
        QCOMPARE(live->receivedFrames, 5);
        QCOMPARE(live->appendedFrames, 3);
        QCOMPARE(live->formatChanges, 1);
        QCOMPARE(live->initialWidth, std::optional(1280));
        QCOMPARE(live->finalHeight, std::optional(1080));
        QCOMPARE(live->systemDroppedFrames(), 1);
        QCOMPARE(live->applicationDroppedFrames(), 1);
        QVERIFY(qFuzzyCompare(live->elapsed, 0.9));
        QVERIFY(qFuzzyCompare(live->maximumFrameInterval, 0.5)); // the pause gap is not a stall
        recorder.finishRecording();
        recorder.update([](auto &d) { d.recordAppendedFrame(); }); // after stop: ignored
        QCOMPARE(recorder.snapshot(), live);
        const auto json = live->encode();
        QCOMPARE(json["finalBytesPerRow"].toArray().size(), 2);
        QCOMPARE(CameraCaptureDiagnostics::decode(json), *live);
        QCOMPARE(CameraCaptureDiagnostics::decode({{"receivedFrames", 3}}).invalidSampleDrops, 0);
        recorder.beginRecording();
        QVERIFY(!recorder.snapshot());
    }
    void cameraOnlyRecordingPlanContracts() {
        CaptureConfiguration missingCam;
        missingCam.recordsCamera = false;
        QVERIFY_THROWS_EXCEPTION(RecordingPlanError, RecordingPlan::makeCameraOnly(missingCam));

        CaptureConfiguration cfg;
        cfg.recordsCamera = true;
        cfg.cameraDeviceId = QStringLiteral("usb-cam-1");
        cfg.cameraDeviceName = QStringLiteral("Studio Cam");
        cfg.recordsMicrophone = true;
        cfg.microphoneDeviceId = QStringLiteral("usb-mic-1");
        cfg.recordsSystemAudio = true; // must be forced off for camera-only

        const auto plan = RecordingPlan::makeCameraOnly(cfg);
        QCOMPARE(plan.configuration.source, CaptureSource::cameraOnly);
        QCOMPARE(plan.configuration.recordsSystemAudio, false);
        QCOMPARE(plan.automaticallyCreatesZooms, false);
        QCOMPARE(plan.primaryRecordingRelativePath(), QStringLiteral("media/camera-0001.mov"));
        const auto manifest = plan.initialMediaManifest();
        QCOMPARE(manifest.screen.relativePath, QStringLiteral("media/camera-0001.mov"));
        QVERIFY(!manifest.camera.has_value());
        QVERIFY(!manifest.pointerEvents.has_value());
        QVERIFY(manifest.microphone.has_value());
        // Camera-only plans require no displays or windows.
        plan.validateAvailability({}, {});
    }
};
QTEST_GUILESS_MAIN(RecordingTests)
#include "RecordingTests.moc"
