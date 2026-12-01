// Contracts of the Windows TimelinePreviewCompositionLoader.prepare counterpart
// against real encoded files, plus the camera letterbox analysis cache.
#include "platform/windows/PlaybackEngine.h"
#include "platform/windows/ThumbnailFrameDecoder.h"
#include "platform/windows/TimelinePreviewMedia.h"
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <atomic>
#include <numbers>
#include <winrt/base.h>
using namespace dogsc;

class MediaPreparationTests : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    bool m_fixtures = false;
    QString path(const QString &name) const {
        return m_dir.filePath(name);
    }
    bool ffmpeg(const QStringList &arguments) {
        QProcess process;
        process.start(QStandardPaths::findExecutable("ffmpeg"),
                      QStringList{"-hide_banner", "-loglevel", "error", "-y"} + arguments);
        return process.waitForFinished(60000) && process.exitCode() == 0;
    }
    EditorMediaRequest request(bool camera, bool microphone) const {
        EditorMediaRequest r;
        r.editorSessionID = "session";
        r.source = EditorMediaInput::fromPath(path("source.mp4"));
        MediaManifest manifest;
        manifest.screen.relativePath = "media/source.mp4";
        if (camera) {
            r.camera = EditorMediaInput::fromPath(path("camera.mp4"));
            manifest.camera = MediaReference{};
            manifest.camera->relativePath = "media/camera.mp4";
        }
        if (microphone) {
            r.microphone = EditorMediaInput::fromPath(path("microphone.wav"));
            manifest.microphone = MediaReference{};
            manifest.microphone->relativePath = "media/microphone.wav";
        }
        r.mediaManifest = manifest;
        return r;
    }
    static QString failure(const EditorMediaRequest &r) {
        try {
            prepareTimelinePreviewMedia(r, [] { return false; });
        } catch (const std::exception &error) {
            return QString::fromUtf8(error.what());
        }
        return {};
    }

  private slots:
    void initTestCase() {
        if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
            return;
        // Screen: textured video with system audio. Camera: a landscape noise
        // band inside a portrait frame with flat grey padding (rows 220-419).
        m_fixtures =
            ffmpeg({"-f", "lavfi", "-i", "testsrc2=s=320x180:r=30:d=2", "-f", "lavfi", "-i",
                    "sine=frequency=440:sample_rate=48000:duration=2", "-c:v", "libx264",
                    "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", path("source.mp4")}) &&
            ffmpeg({"-f", "lavfi", "-i", "nullsrc=s=360x200:r=30:d=2", "-vf",
                    "geq=lum='random(1)*255':cb=128:cr=128,pad=360:640:0:220:color=gray",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", path("camera.mp4")}) &&
            ffmpeg({"-f", "lavfi", "-i", "sine=frequency=220:sample_rate=48000:duration=2",
                    path("microphone.wav")});
    }
    void errorsFollowTheOriginalOrderAndMessages() {
        if (!m_fixtures)
            QSKIP("ffmpeg is required to author media fixtures");
        auto missing = request(false, false);
        missing.source = EditorMediaInput::fromPath(path("absent.mp4"));
        QCOMPARE(failure(missing), QString("找不到主录屏素材，无法构建剪辑预览。"));
        missing.source.reset();
        QCOMPARE(failure(missing), QString("找不到主录屏素材，无法构建剪辑预览。"));
        auto audioOnly = request(false, false);
        audioOnly.source = EditorMediaInput::fromPath(path("microphone.wav"));
        QCOMPARE(failure(audioOnly), QString("主录屏素材中没有可用轨道。"));
        auto camera = request(true, false);
        camera.camera = EditorMediaInput::fromPath(path("absent-camera.mp4"));
        QCOMPARE(failure(camera), QString("项目声明包含摄像头，但素材文件不可用。"));
        // The screen track is loaded before declared companions are checked.
        audioOnly.mediaManifest = camera.mediaManifest;
        audioOnly.camera = camera.camera;
        QCOMPARE(failure(audioOnly), QString("主录屏素材中没有可用轨道。"));
        auto microphone = request(false, true);
        microphone.microphone.reset();
        QCOMPARE(failure(microphone), QString("项目声明包含麦克风，但素材文件不可用。"));
        // A declared microphone file without audio is a missing track.
        auto silent = request(false, true);
        silent.microphone = EditorMediaInput::fromPath(path("camera.mp4"));
        QCOMPARE(failure(silent), QString("麦克风素材中没有可用轨道。"));
        // Undeclared companions are ignored even when their inputs are absent.
        auto undeclared = request(false, false);
        undeclared.camera = EditorMediaInput::fromPath(path("absent-camera.mp4"));
        QVERIFY(failure(undeclared).isEmpty());
        QVERIFY_THROWS_EXCEPTION(EditorMediaPreparationCancelled,
                                 prepareTimelinePreviewMedia(request(false, false),
                                                             [] { return true; }));
    }
    void preparesInventoriesPlanAndCroppedCamera() {
        if (!m_fixtures)
            QSKIP("ffmpeg is required to author media fixtures");
        const auto payload = prepareTimelinePreviewMedia(request(true, true), [] { return false; });
        const auto &source = payload.inventories.source;
        QVERIFY(source.hasVideo() && source.hasAudio());
        QCOMPARE(source.videoWidth, std::optional<double>(320));
        QCOMPARE(source.videoHeight, std::optional<double>(180));
        QVERIFY(!source.videoFrameRate); // the preview inventory omits it
        QVERIFY(std::abs(source.videoTimeRange->duration - 2) < .05);
        QCOMPARE(payload.sourceDisplaySize, QSizeF(320, 180));
        const auto &camera = payload.inventories.camera;
        QVERIFY(camera.hasVideo() && !camera.hasAudio());
        QCOMPARE(camera.videoWidth, std::optional<double>(360));
        QCOMPARE(camera.videoHeight, std::optional<double>(640));
        QVERIFY(payload.cameraContentCrop);
        const auto crop = *payload.cameraContentCrop;
        qInfo() << "camera crop" << crop.x << crop.y << crop.width << crop.height;
        QCOMPARE(crop.x, 0.0);
        QCOMPARE(crop.width, 1.0);
        QVERIFY(std::abs(crop.y - 220.0 / 640) < .02);
        QVERIFY(std::abs(crop.y + crop.height - 420.0 / 640) < .02);
        QCOMPARE(payload.cameraDisplaySize, std::optional(QSizeF(360, 640 * crop.height)));
        const auto &microphone = payload.inventories.microphone;
        QVERIFY(!microphone.hasVideo() && microphone.hasAudio());
        QVERIFY(std::abs(microphone.duration - 2) < .01);
        QVERIFY(std::abs(payload.plan.primary.outputDuration() - source.videoTimeRange->duration) <
                1e-9);
        QVERIFY(payload.plan.systemAudio && payload.plan.camera && payload.plan.microphone);
        QVERIFY(payload.composition && payload.composition->systemAudio &&
                payload.composition->camera && payload.composition->microphone);
    }
    void editorMediaSessionPreparesRealFiles() {
        if (!m_fixtures)
            QSKIP("ffmpeg is required to author media fixtures");
        EditorMediaSession session(
            [](const EditorMediaRequest &r, const std::function<bool()> &cancelled) {
                return prepareTimelinePreviewMedia(r, cancelled);
            });
        session.prepare(request(true, false));
        QTRY_COMPARE_WITH_TIMEOUT(session.lifecycle(), EditorMediaLifecycle::ready, 30000);
        QCOMPARE(session.sourceDisplaySize(), QSizeF(320, 180));
        QVERIFY(session.cameraContentCrop());
        auto broken = request(true, false);
        broken.camera = EditorMediaInput::fromPath(path("absent-camera.mp4"));
        session.prepare(broken);
        QTRY_COMPARE_WITH_TIMEOUT(session.lifecycle(), EditorMediaLifecycle::failed, 30000);
        QCOMPARE(session.errorMessage(), QString("项目声明包含摄像头，但素材文件不可用。"));
    }
    void thumbnailsDecodeRealFramesOffTheUiThread() {
        if (!m_fixtures)
            QSKIP("ffmpeg is required to author media fixtures");
        EditorMediaSession session(
            [](const EditorMediaRequest &r, const std::function<bool()> &cancelled) {
                return prepareTimelinePreviewMedia(r, cancelled);
            },
            windowsThumbnailDecoderFactory());
        session.prepare(request(false, false));
        QTRY_COMPARE_WITH_TIMEOUT(session.lifecycle(), EditorMediaLifecycle::ready, 30000);
        const auto await = [](QFuture<std::optional<QImage>> future) {
            QDeadlineTimer deadline(20000);
            while (!future.isFinished() && !deadline.hasExpired())
                QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            return future.isFinished() ? future.result() : std::nullopt;
        };
        // The bound only scales down: a 320 x 180 recording stays native.
        const auto poster = await(session.thumbnail(1));
        QVERIFY(poster);
        QCOMPARE(poster->size(), QSize(320, 180));
        QVERIFY(await(session.thumbnail(session.outputDuration())));
        QVERIFY(await(session.thumbnail(0, QSizeF(160, 160))));
        QCOMPARE(await(session.thumbnail(0, QSizeF(160, 160)))->size(), QSize(160, 90));
        // Filmstrip pictures fit 220 x 140 and are kept by file time.
        const auto picture = await(session.filmstripThumbnail(.5, .05));
        QVERIFY(picture);
        QVERIFY(picture->width() == 220 && std::abs(picture->height() - 124) <= 1);
        QVERIFY(await(session.filmstripThumbnail(1.9, 0)));
        QCOMPARE(session.filmstripCachedFrames(0, 2).size(), 2);
        // testsrc2 frames differ over time; distant samples are not the same picture.
        QVERIFY(*await(session.filmstripThumbnail(.1, 0)) != *await(session.filmstripThumbnail(1.5, 0)));
    }
    void audioSourceSeeksSampleAccurately() {
        if (!m_fixtures)
            QSKIP("ffmpeg is required to author media fixtures");
        // ffmpeg's sine source: amplitude 1/8, zero phase at t = 0.
        const auto check = [](const QString &file, double frequency, double tolerance,
                              double startTolerance) {
            MediaFoundationAudioSource source(file, 48000, 2);
            for (const double start : {0.5 + 1 / (4 * frequency), 1.25, 0.0}) {
                source.seek(start);
                std::vector<float> samples(2 * 480);
                QCOMPARE(source.read(samples.data(), 480), 480);
                double error = 0;
                for (int i = 0; i < 480; ++i) {
                    const double expected =
                        .125 * std::sin(2 * std::numbers::pi * frequency * (start + i / 48000.0));
                    error = std::max(error, std::abs(samples[size_t(i) * 2] - expected));
                    QCOMPARE(samples[size_t(i) * 2], samples[size_t(i) * 2 + 1]);
                }
                QVERIFY2(error < (start == 0 ? startTolerance : tolerance), qPrintable(QString("%1 at %2: error %3")
                                                          .arg(file).arg(start).arg(error)));
            }
            // Past the end the source simply runs out.
            source.seek(5);
            std::vector<float> tail(2 * 10);
            QCOMPARE(source.read(tail.data(), 10), 0);
        };
        check(path("microphone.wav"), 220, .002, .002);
        // AAC with its priming edit list lands on the movie timeline too. The
        // first encoded frame itself deviates by ~0.033 (ffmpeg decodes the
        // same), so the stream start gets the codec's own margin.
        check(path("source.mp4"), 440, .01, .04);
    }
    void playbackEngineRunsOnTheMasterClock() {
        if (!m_fixtures)
            QSKIP("ffmpeg is required to author media fixtures");
        EditorMediaSession session(
            [](const EditorMediaRequest &r, const std::function<bool()> &cancelled) {
                return prepareTimelinePreviewMedia(r, cancelled);
            });
        session.prepare(request(true, true));
        QTRY_COMPARE_WITH_TIMEOUT(session.lifecycle(), EditorMediaLifecycle::ready, 30000);
        EditorPlaybackController controller(windowsPlaybackTransportFactory(),
                                            windowsPausedFrameDecoder());
        AudioStyle silent; // keep the test machine quiet; the clock still runs
        silent.systemVolume = 0;
        silent.microphoneVolume = 0;
        controller.install(session.prepared(), silent, {}, 30, .5);
        QTRY_COMPARE_WITH_TIMEOUT(controller.lifecycle().kind, EditorPlaybackLifecycle::Kind::ready,
                                  20000);
        QTRY_VERIFY_WITH_TIMEOUT(controller.pausedScreenImage().has_value(), 10000);
        QCOMPARE(controller.pausedScreenImage()->size(), QSize(320, 180));
        QTRY_VERIFY_WITH_TIMEOUT(controller.pausedCameraImage().has_value(), 10000);
        auto *screen =
            dynamic_cast<WindowsPlaybackVideoOutput *>(controller.endpoints()->screenOutput.get());
        auto *camera =
            dynamic_cast<WindowsPlaybackVideoOutput *>(controller.endpoints()->cameraOutput.get());
        QVERIFY(screen && camera);
        QCOMPARE(screen->frame(.5)->image.size(), QSize(320, 180));
        QCOMPARE(camera->frame(.5)->image.size(), QSize(360, 640));
        // Playback advances on the transport clock and pictures keep up.
        controller.play();
        QTRY_VERIFY_WITH_TIMEOUT(controller.isPlaying(), 5000);
        QTest::qWait(600);
        const auto tick = controller.renderTick();
        QVERIFY(tick && tick->isPlaying);
        qInfo() << "after 600 ms the clock is at" << tick->outputTime;
        QVERIFY(tick->outputTime > .8 && tick->outputTime < 1.3);
        const auto picture = screen->frame(tick->outputTime);
        QVERIFY(picture);
        qInfo() << "screen picture lags by" << tick->outputTime - picture->outputTime;
        QVERIFY(std::abs(tick->outputTime - picture->outputTime) < .1);
        controller.pause();
        const double paused = controller.outputTime();
        QTest::qWait(100);
        QCOMPARE(controller.renderTick()->outputTime, paused);
        // An exact seek lands its picture.
        controller.seek(1.5);
        QTRY_COMPARE_WITH_TIMEOUT(screen->frame(1.5)->outputTime, 1.5, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(controller.pausedScreenImage().has_value(), 5000);
        // Reaching the end rewinds to the start.
        const double end = controller.duration();
        controller.seek(end - .2);
        QTest::qWait(200);
        controller.play();
        QTRY_VERIFY_WITH_TIMEOUT(controller.isPlaying(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isPlaying(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(controller.outputTime(), 0.0, 5000);
        controller.invalidate();
    }
    void letterboxCacheSharesWorkAndFollowsFileVersions() {
        QTemporaryDir folder;
        const auto write = [&](const QString &name, const QByteArray &bytes) {
            QFile file(folder.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            file.write(bytes);
        };
        for (int index = 0; index < 10; ++index)
            write(QString("camera-%1.mp4").arg(index), "x");
        std::atomic<int> analyses = 0;
        QSemaphore started, release;
        CameraLetterboxAnalysisCache cache(
            [&](const QString &path) -> std::optional<NormalizedCrop> {
                ++analyses;
                if (path.endsWith("camera-0.mp4")) {
                    started.release();
                    release.acquire();
                }
                if (path.endsWith("camera-9.mp4"))
                    return std::nullopt;
                return NormalizedCrop{0, .25, 1, .5};
            },
            8);
        const QString first = folder.filePath("camera-0.mp4");
        // A caller that arrives while the analysis runs waits for the same result.
        auto a = std::async(std::launch::async, [&] { return cache.value(first); });
        QVERIFY(started.tryAcquire(1, 5000));
        auto b = std::async(std::launch::async, [&] { return cache.value(first); });
        release.release();
        const auto shared = a.get();
        QCOMPARE(shared, std::optional(NormalizedCrop{0, .25, 1, .5}));
        QCOMPARE(b.get(), shared);
        QCOMPARE(analyses.load(), 1);
        // nil is cached too.
        QVERIFY(!cache.value(folder.filePath("camera-9.mp4")));
        QVERIFY(!cache.value(folder.filePath("camera-9.mp4")));
        QCOMPARE(analyses.load(), 2);
        // Replacing pixels at the same path is a new version.
        QTest::qWait(20);
        write("camera-9.mp4", "longer");
        QVERIFY(!cache.value(folder.filePath("camera-9.mp4")));
        QCOMPARE(analyses.load(), 3);
        // Beyond eight versions the oldest is analysed again.
        for (int index = 1; index <= 8; ++index)
            cache.value(folder.filePath(QString("camera-%1.mp4").arg(index)));
        const int before = analyses.load();
        cache.value(folder.filePath("camera-8.mp4"));
        QCOMPARE(analyses.load(), before);
        release.release(); // camera-0 would block again if re-analysed
        cache.value(first);
        QCOMPARE(analyses.load(), before + 1);
    }
};
int main(int argc, char **argv) {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    QCoreApplication app(argc, argv);
    MediaPreparationTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "MediaPreparationTests.moc"
