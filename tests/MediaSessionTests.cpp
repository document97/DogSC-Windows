// Contracts of DogSCApp/EditorMediaSession.swift preparation lifecycle.
#include "editor/EditorMediaSession.h"
#include <QSemaphore>
#include <QtTest>
#include <atomic>
using namespace dogsc;
namespace {
MediaManifest manifest(double cameraOffset = 0) {
    MediaManifest m;
    m.screen.relativePath = "media/screen.mp4";
    MediaReference camera;
    camera.relativePath = "media/camera.mp4";
    camera.startOffset = cameraOffset;
    m.camera = camera;
    return m;
}
EditorMediaRequest request(const QString &session = "s1", double cameraOffset = 0) {
    EditorMediaRequest r;
    r.editorSessionID = session;
    r.mediaManifest = manifest(cameraOffset);
    r.pointerEvents = {{0.5, {10, 10}}, {1.0, {20, 20}}, {1.5, {30, 30}}};
    return r;
}
EditorPreparedMediaPayload payload(const EditorMediaRequest &r) {
    MediaAssetInventory source;
    source.duration = 10;
    source.videoTimeRange = MediaTimeRange{0, 10};
    source.audioTimeRange = MediaTimeRange{0, 10};
    MediaAssetInventory camera;
    camera.duration = 10;
    camera.videoTimeRange = MediaTimeRange{0, 10};
    ProjectTimelineMediaPlan plan(r.sourceSequence.segments, r.mediaManifest, *source.videoTimeRange,
                                  source.audioTimeRange, camera.videoTimeRange, std::nullopt,
                                  r.pointerEvents);
    auto composition = buildTimelineComposition(plan, *source.videoTimeRange, source.audioTimeRange,
                                                camera.videoTimeRange, std::nullopt);
    return {std::move(plan),       {source, camera, {}},          QSizeF(2560, 1440),
            QSizeF(720, 1280),     NormalizedCrop{0, .25, 1, .5}, std::move(composition)};
}
} // namespace

class MediaSessionTests : public QObject {
    Q_OBJECT
  private slots:
    void requestIdentityIgnoresCameraClockButNotStructure() {
        const auto base = request();
        QVERIFY(base == request("s1", 3)); // a sync nudge is not a new preparation
        QVERIFY(base.matchesPreparationManifest(manifest(7)));
        auto renamed = base;
        renamed.mediaManifest->camera->relativePath = "media/camera-2.mp4";
        QVERIFY(!(base == renamed));
        auto withoutCamera = base;
        withoutCamera.mediaManifest->camera.reset();
        QVERIFY(!(base == withoutCamera));
        auto noManifest = base;
        noManifest.mediaManifest.reset();
        QVERIFY(!(base == noManifest));
        auto middleEdit = base;
        middleEdit.pointerEvents[1].location = {21, 20}; // first/last unchanged
        QVERIFY(!(base == middleEdit));
        auto cut = base;
        cut.sourceSequence = {QVector<Segment>{{"a", 0, 4, 1}}};
        QVERIFY(!(base == cut));
        QVERIFY(!(base == request("s2")));
        QCOMPARE(base.updatingMediaManifest(manifest(2)).mediaManifest->camera->startOffset, 2.0);
    }
    void prepareDeduplicatesAndKeepsLastReadyWhileRebuilding() {
        std::atomic<int> calls = 0;
        QSemaphore release;
        EditorMediaSession session([&](const EditorMediaRequest &r, const std::function<bool()> &) {
            ++calls;
            release.acquire();
            return payload(r);
        });
        QCOMPARE(session.lifecycle(), EditorMediaLifecycle::empty);
        QCOMPARE(session.sourceDisplaySize(), QSizeF(1920, 1080));
        session.prepare(request());
        QCOMPARE(session.lifecycle(), EditorMediaLifecycle::preparing);
        session.prepare(request()); // identical while preparing: no second load
        release.release();
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::ready);
        QCOMPARE(calls.load(), 1);
        const quint64 first = session.prepared()->generation;
        QCOMPARE(session.sourceDisplaySize(), QSizeF(2560, 1440));
        QCOMPARE(session.cameraDisplaySize(), std::optional(QSizeF(720, 1280)));
        QCOMPARE(session.outputDuration(), 10.0);
        session.prepare(request("s1", 5)); // camera clock only: still ready
        QCOMPARE(calls.load(), 1);
        auto edited = request();
        edited.sourceSequence = {QVector<Segment>{{"a", 0, 4, 1}}};
        session.prepare(edited);
        QCOMPARE(session.lifecycle(), EditorMediaLifecycle::preparing);
        // An in-flight edit must not blank the preview or silence audio.
        QVERIFY(session.prepared() && session.prepared()->generation == first);
        QVERIFY(session.mediaPlan());
        release.release();
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::ready);
        QVERIFY(session.prepared()->generation > first);
        QCOMPARE(session.outputDuration(), 4.0);
        QCOMPARE(calls.load(), 2);
    }
    void staleCompletionNeverOverwritesNewerRequest() {
        QSemaphore firstStarted, releaseFirst;
        std::atomic<bool> firstSawCancellation = false;
        EditorMediaSession session(
            [&](const EditorMediaRequest &r, const std::function<bool()> &cancelled) {
                if (r.editorSessionID == "old") {
                    firstStarted.release();
                    releaseFirst.acquire();
                    firstSawCancellation = cancelled();
                    auto stale = payload(r);
                    stale.sourceDisplaySize = QSizeF(1, 1);
                    return stale;
                }
                return payload(r);
            });
        session.prepare(request("old"));
        QVERIFY(firstStarted.tryAcquire(1, 5000));
        session.prepare(request("new"));
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::ready);
        const auto generation = session.prepared()->generation;
        releaseFirst.release();
        QTRY_VERIFY(firstSawCancellation.load());
        QTest::qWait(50);
        QCOMPARE(session.prepared()->request.editorSessionID, QString("new"));
        QCOMPARE(session.prepared()->generation, generation);
        QCOMPARE(session.sourceDisplaySize(), QSizeF(2560, 1440));
    }
    void failureIsReportedAndRetriedButCancellationEmpties() {
        std::atomic<int> mode = 0; // 0 fail, 1 cancel, 2 succeed
        EditorMediaSession session([&](const EditorMediaRequest &r, const std::function<bool()> &) {
            if (mode == 0)
                throw std::runtime_error("找不到主录屏素材，无法构建剪辑预览。");
            if (mode == 1)
                throw EditorMediaPreparationCancelled{};
            return payload(r);
        });
        session.prepare(request());
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::failed);
        QCOMPARE(session.errorMessage(), QString("找不到主录屏素材，无法构建剪辑预览。"));
        QVERIFY(!session.prepared());
        mode = 1;
        session.prepare(request()); // the same request may retry after failure
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::empty);
        QVERIFY(session.errorMessage().isEmpty());
        mode = 2;
        session.prepare(request());
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::ready);
        session.invalidate();
        QCOMPARE(session.lifecycle(), EditorMediaLifecycle::empty);
        QVERIFY(!session.prepared());
        QVERIFY(!session.mediaPlan());
    }
    void cameraTimingRebuildsOnlyTheClock() {
        std::atomic<int> calls = 0;
        EditorMediaSession session([&](const EditorMediaRequest &r, const std::function<bool()> &) {
            ++calls;
            return payload(r);
        });
        // A timing request that arrives before media is ready is applied later.
        auto early = manifest(2).camera;
        session.updateCameraTiming({"s1", {}, early});
        session.prepare(request());
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::ready);
        QCOMPARE(session.cameraTimingRevision(), quint64(1));
        QCOMPARE(session.prepared()->request.mediaManifest->camera->startOffset, 2.0);
        const auto shifted = session.mediaPlan()->camera->sourceTime(5);
        auto later = manifest(3).camera;
        session.updateCameraTiming({"s1", {}, later});
        QCOMPARE(session.cameraTimingRevision(), quint64(2));
        QVERIFY(session.mediaPlan()->camera->sourceTime(5) != shifted);
        // The camera slice table follows the rebuilt clock.
        QCOMPARE(session.prepared()->payload->composition->camera->sourceTime(5),
                 session.mediaPlan()->camera->sourceTime(5));
        QCOMPARE(calls.load(), 1); // no file reopen
        // Identical, renamed, wrong-session or wrong-cut requests are ignored.
        session.updateCameraTiming({"s1", {}, later});
        auto renamed = later;
        renamed->relativePath = "media/other.mp4";
        session.updateCameraTiming({"s1", {}, renamed});
        session.updateCameraTiming({"s2", {}, manifest(4).camera});
        session.updateCameraTiming({"s1", {QVector<Segment>{{"a", 0, 4, 1}}}, manifest(4).camera});
        QCOMPARE(session.cameraTimingRevision(), quint64(2));
        QVERIFY(session.cameraTimingErrorMessage().isEmpty());
        QCOMPARE(session.prepared()->generation, session.lifecycleGeneration());
    }
    void compositionSlicesValidateAndMapToFileTime() {
        MediaManifest m;
        m.screen.relativePath = "media/screen.mp4";
        m.microphone = MediaReference{};
        m.microphone->relativePath = "media/microphone.wav";
        const QVector<Segment> cut{{"a", 2, 3, 1}, {"b", 6, 2, 2}};
        ProjectTimelineMediaPlan plan(cut, m, {.5, 10}, MediaTimeRange{.5, 10}, std::nullopt,
                                      MediaTimeRange{0, 12});
        const auto bundle = buildTimelineComposition(plan, {.5, 10}, MediaTimeRange{.5, 10},
                                                     std::nullopt, MediaTimeRange{0, 12});
        const auto &primary = bundle.primaryVideo.segments();
        QCOMPARE(primary.size(), 2);
        QCOMPARE(primary[0], (TimelineCompositionSegment{"a", 0, 3, 2.5, 3, 1}));
        QCOMPARE(primary[1], (TimelineCompositionSegment{"b", 3, 1, 6.5, 2, 2}));
        QCOMPARE(bundle.primaryVideo.sourceTime(3.5), std::optional(7.5));
        QVERIFY(!bundle.primaryVideo.sourceTime(4.5));
        QVERIFY(bundle.requiresAudioTimePitchProcessing); // segment b is retimed
        QVERIFY(bundle.systemAudio && bundle.microphone && !bundle.camera);
        // A clip beyond the file's usable range fails with the original text.
        try {
            buildTimelineComposition(plan, {.5, 6}, std::nullopt, std::nullopt, std::nullopt);
            QFAIL("expected a composition error");
        } catch (const TimelineCompositionError &error) {
            QCOMPARE(error.kind(), TimelineCompositionError::Kind::sliceOutsideSource);
            QCOMPARE(error.segmentID(), QString("b"));
            QCOMPARE(QString::fromUtf8(error.what()),
                     QString("主轨画面片段超出素材可用范围，请重新调整或还原该片段。"));
        }
        // A microphone clip outside its file is reported with its own role.
        try {
            buildTimelineComposition(plan, {.5, 10}, std::nullopt, std::nullopt, MediaTimeRange{0, 2});
            QFAIL("expected a composition error");
        } catch (const TimelineCompositionError &error) {
            QCOMPARE(error.role(), QString("麦克风"));
        }
        const ProjectTimelineMediaPlan uncut(std::nullopt, m, {0, 4});
        QVERIFY(!buildTimelineComposition(uncut, {0, 4}, std::nullopt, std::nullopt, std::nullopt)
                     .requiresAudioTimePitchProcessing);
    }
    void audioMixHoldsSegmentVolumesAndOverrides() {
        MediaManifest m;
        m.screen.relativePath = "media/screen.mp4";
        m.microphone = MediaReference{};
        m.microphone->relativePath = "media/microphone.wav";
        ProjectTimelineMediaPlan plan(QVector<Segment>{{"a", 0, 2, 1}, {"b", 4, 2, 1}}, m, {0, 10},
                                      MediaTimeRange{0, 10}, std::nullopt, MediaTimeRange{0, 10});
        const auto bundle = buildTimelineComposition(plan, {0, 10}, MediaTimeRange{0, 10},
                                                     std::nullopt, MediaTimeRange{0, 10});
        AudioStyle audio;
        audio.systemVolume = .8;
        audio.microphoneVolume = 1.7; // clamped to unity
        QMap<QString, PrimarySegmentAudioOverrides> overrides;
        overrides["b"].systemVolume = .2;
        overrides["b"].isMicrophoneMuted = true;
        const auto mix = timelineAudioMix(bundle, plan.timeline, audio, overrides);
        QVERIFY(mix && mix->hasSystemAudio && mix->hasMicrophone);
        QCOMPARE(mix->ranges.size(), 2);
        QCOMPARE(mix->systemGain(1), .8f);
        QCOMPARE(mix->microphoneGain(1), 1.f);
        QCOMPARE(mix->systemGain(2.5), .2f);
        QCOMPARE(mix->microphoneGain(2.5), 0.f);
        // A muted track stays muted unless a segment unmutes it explicitly.
        audio.isSystemMuted = true;
        overrides["a"].isSystemMuted = false;
        const auto muted = timelineAudioMix(bundle, plan.timeline, audio, overrides);
        QCOMPARE(muted->systemGain(1), .8f);
        QCOMPARE(muted->systemGain(2.5), 0.f);
        QCOMPARE(muted->systemVolume, 0.f);
        const ProjectTimelineMediaPlan silent(std::nullopt, std::nullopt, {0, 4});
        QVERIFY(!timelineAudioMix(
            buildTimelineComposition(silent, {0, 4}, std::nullopt, std::nullopt, std::nullopt),
            silent.timeline, audio, {}));
    }
    void cutOnlyRebuildsReuseSourceTracksWithoutReprobing() {
        QTemporaryDir dir;
        const QString screenPath = dir.filePath("screen.mp4");
        {
            QFile f(screenPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("v1");
        }
        std::atomic<int> calls = 0;
        EditorMediaSession session([&](const EditorMediaRequest &r, const std::function<bool()> &) {
            ++calls;
            auto p = payload(r);
            p.reusableSourceTracks = true;
            return p;
        });
        auto base = request();
        base.source = EditorMediaInput::fromPath(screenPath);
        session.prepare(base);
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::ready);
        QCOMPARE(calls.load(), 1);
        QCOMPARE(session.outputDuration(), 10.0);

        // Cut-only change in same session with unchanged file version reuses tracks (no 2nd probe).
        auto cut = base;
        cut.sourceSequence = {QVector<Segment>{{"a", 1, 3, 1}}};
        QVERIFY(cut.canReuseSourceTracks(base));
        session.prepare(cut);
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::ready);
        QCOMPARE(calls.load(), 1);
        QCOMPARE(session.outputDuration(), 3.0);

        // External in-place file modification invalidates reuse and forces a fresh probe.
        {
            QFile f(screenPath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("v2-modified-size");
        }
        auto cut2 = base;
        cut2.sourceSequence = {QVector<Segment>{{"b", 0, 2, 1}}};
        QVERIFY(!cut2.canReuseSourceTracks(cut));
        session.prepare(cut2);
        QTRY_COMPARE(session.lifecycle(), EditorMediaLifecycle::ready);
        QCOMPARE(calls.load(), 2);
        QCOMPARE(session.outputDuration(), 2.0);
    }
};
QTEST_GUILESS_MAIN(MediaSessionTests)
#include "MediaSessionTests.moc"
