// The Qt Quick preview item on Qt Quick's own Direct3D 11 device: one small
// window, one composited frame read back from the scene graph.
#include "platform/windows/TimelinePreviewMedia.h"
#include "preview/PreviewSurfaceItem.h"
#include <QProcess>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <winrt/base.h>
using namespace dogsc;
namespace {
constexpr QSizeF canvasSize(320, 180);
QImage solid(QSize size, QColor color) {
    QImage image(size, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}
FrameScene sceneFor(const RecorderProject &project) {
    FrameSceneRequest request;
    request.canvasSize = canvasSize;
    request.sourceAspectRatio = 16.0 / 9;
    return evaluateFrameScene(project, request);
}
bool reddish(QColor c) {
    return c.red() > 200 && c.green() < 60 && c.blue() < 60;
}
bool ffmpeg(const QStringList &arguments) {
    const auto program = QStandardPaths::findExecutable("ffmpeg");
    if (program.isEmpty())
        return false;
    QProcess process;
    process.start(program, QStringList{"-hide_banner", "-loglevel", "error", "-y"} + arguments);
    return process.waitForFinished(60000) && process.exitCode() == 0;
}
// Mean luminance of the window's centre region: the screen card shows the
// colourful test pattern, never a black fallback.
int centreLuminance(const QImage &image) {
    qint64 sum = 0, count = 0;
    for (int y = image.height() * 2 / 5; y < image.height() * 3 / 5; y += 2)
        for (int x = image.width() * 2 / 5; x < image.width() * 3 / 5; x += 2) {
            const QColor c = image.pixelColor(x, y);
            sum += (c.red() * 2 + c.green() * 5 + c.blue()) / 8;
            ++count;
        }
    return count ? int(sum / count) : 0;
}
} // namespace

class PreviewItemTests : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() {
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);
    }
    void composesAndPresentsThroughQtQuick() {
        QQuickWindow window;
        window.setColor(Qt::black);
        window.resize(320, 180);
        auto *item = new PreviewSurfaceItem(window.contentItem());
        item->setSize({320, 180});
        // A background test run need not own the foreground; the activation
        // policy itself is covered by the CPU contracts.
        item->setSuspendsWhenApplicationInactive(false);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        RecorderProject project;
        project.canvas.backgroundSource.kind = BackgroundSource::Kind::pattern;
        const auto scene = sceneFor(project);
        SharedPreviewInputs inputs;
        inputs.renderTick = EditorPlaybackRenderTick{1, 0, 0, false, false};
        inputs.usesPausedFrame = true;
        inputs.renderPlan = {0, 10, 60, scene};
        inputs.semanticScene = scene;
        inputs.pausedScreenImage = solid({160, 90}, Qt::red);
        item->surface().update(inputs);
        QTRY_VERIFY_WITH_TIMEOUT(item->presentedFrameCount() > 0, 5000);
        QCOMPARE(item->fixedColorBufferWidth(), 320);
        const auto grabbed = window.grabWindow();
        QVERIFY(!grabbed.isNull());
        const auto scale = grabbed.width() / 320.0;
        const auto &screen = scene.screen.finalRect;
        const auto center = grabbed.pixelColor(int((screen.x + screen.width / 2) * scale),
                                               int((screen.y + screen.height / 2) * scale));
        QVERIFY2(reddish(center), qPrintable(center.name()));
        // Outside the screen card the authored background shows, not red.
        const auto corner = grabbed.pixelColor(int(2 * scale), int(2 * scale));
        QVERIFY2(!reddish(corner), qPrintable(corner.name()));

        // A separated pointer is drawn by the overlay above the surface.
        auto withCursor = scene;
        const CursorAssetMetrics metrics({0, 0}, {22, 44}, HexColor{0xEDA647});
        const auto layout = cursorLayout({160, 90}, 180, 2, metrics);
        withCursor.cursor = FrameCursorScene{"system.touch-dot", metrics, {.5, .5}, *layout};
        withCursor.layerOrder.push_back(FrameLayerRole::cursor);
        inputs.renderPlan = {0, 10, 60, withCursor};
        inputs.semanticScene = withCursor;
        const auto presented = item->presentedFrameCount();
        item->surface().update(inputs);
        QVERIFY(item->cursorOverlay().overlay().image.visible);
        QTest::qWait(100);
        // The base composite is unchanged: no second full-canvas render.
        QCOMPARE(item->presentedFrameCount(), presented);

        // Suspension releases the drawable down to the retirement size.
        item->surface().windowStateChanged({true, true, false, true});
        QTRY_VERIFY_WITH_TIMEOUT(item->surface().isRetired(), 5000);
        QCOMPARE(item->fixedColorBufferWidth(), 2);
        item->surface().windowStateChanged({true, false, true, true});
        QTRY_COMPARE_WITH_TIMEOUT(item->fixedColorBufferWidth(), 320, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(item->presentedFrameCount() > presented, 5000);
    }
    void playbackPresentsTheEngineAtDisplayCadence() {
        QTemporaryDir folder;
        const auto source = folder.filePath("source.mp4");
        if (!ffmpeg({"-f", "lavfi", "-i", "testsrc2=s=1280x720:r=30:d=3", "-f", "lavfi", "-i",
                     "sine=frequency=440:sample_rate=48000:duration=3", "-c:v", "libx264",
                     "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", source}))
            QSKIP("ffmpeg is required to author the playback fixture");
        EditorMediaRequest request;
        request.editorSessionID = "preview";
        request.source = EditorMediaInput::fromPath(source);
        MediaManifest manifest;
        manifest.screen.relativePath = "media/source.mp4";
        request.mediaManifest = manifest;
        EditorMediaSession session([](const EditorMediaRequest &r,
                                      const std::function<bool()> &cancelled) {
            return prepareTimelinePreviewMedia(r, cancelled);
        });
        session.prepare(request);
        QTRY_COMPARE_WITH_TIMEOUT(session.lifecycle(), EditorMediaLifecycle::ready, 30000);
        const auto prepared = *session.prepared();
        EditorPlaybackController controller(windowsPlaybackTransportFactory(),
                                            windowsPausedFrameDecoder());
        AudioStyle silent; // the clock runs; the test machine stays quiet
        silent.systemVolume = 0;
        silent.microphoneVolume = 0;
        controller.install(prepared, silent, {}, 30, 0);
        QTRY_COMPARE_WITH_TIMEOUT(controller.lifecycle().kind,
                                  EditorPlaybackLifecycle::Kind::ready, 20000);
        QTRY_VERIFY_WITH_TIMEOUT(controller.pausedScreenImage().has_value(), 10000);

        RecorderProject project;
        CanvasPlaybackEvaluationContext evaluation;
        evaluation.project = project;
        evaluation.outputDuration = prepared.outputDuration();
        evaluation.frameRate = 30;
        evaluation.rasterCanvasSize = {640, 360};
        evaluation.pointerTrack = std::shared_ptr<const ProjectPointerTrack>(
            prepared.payload, &prepared.payload->plan.pointer);
        EditorCanvasPlaybackTrackCache tracks(project);
        evaluation.tracks = tracks.tracks(project, evaluation.outputDuration);

        QQuickWindow window;
        window.setColor(Qt::black);
        window.resize(640, 360);
        auto *item = new PreviewSurfaceItem(window.contentItem());
        item->setSize({640, 360});
        item->setSuspendsWhenApplicationInactive(false);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto &surface = item->surface();
        surface.configurePlayback(&controller, [&](const EditorPlaybackRenderTick &tick) {
            return evaluation.playbackFrame(tick.outputTime);
        });
        const auto stationary = [&] {
            SharedPreviewInputs inputs;
            inputs.screenOutput = controller.endpoints()->screenOutput;
            inputs.renderTick = controller.stationaryRenderTick();
            inputs.usesPausedFrame = !controller.isPlaying();
            const auto frame = evaluation.frame(controller.outputTime());
            inputs.renderPlan = frame.renderPlan;
            inputs.semanticScene = frame.semanticScene;
            inputs.pausedScreenImage = controller.pausedScreenImage();
            return inputs;
        };
        surface.update(stationary());
        QTRY_VERIFY_WITH_TIMEOUT(item->presentedFrameCount() > 0, 5000);
        QVERIFY(centreLuminance(window.grabWindow()) > 40);

        controller.play();
        QTRY_VERIFY_WITH_TIMEOUT(controller.isPlaying(), 5000);
        surface.update(stationary());
        const auto before = item->presentedFrameCount();
        QElapsedTimer clock;
        clock.start();
        int darkest = 255;
        while (clock.elapsed() < 2000) {
            QTest::qWait(250);
            darkest = std::min(darkest, centreLuminance(window.grabWindow()));
        }
        const auto presented = item->presentedFrameCount() - before;
        const double seconds = clock.elapsed() / 1000.0;
        qInfo() << "presented" << presented << "frames in" << seconds << "s; clock at"
                << controller.outputTime() << "; darkest centre" << darkest;
        // The 30 fps source changes the composite about 30 times a second.
        QVERIFY2(presented >= 0.75 * 30 * seconds, qPrintable(QString::number(presented)));
        QVERIFY(darkest > 40);
        controller.pause();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isPlaying(), 5000);
        surface.update(stationary());
        QTest::qWait(200);
        QVERIFY(centreLuminance(window.grabWindow()) > 40);
        surface.invalidate();
        controller.invalidate();
    }
};
int main(int argc, char **argv) {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    QGuiApplication app(argc, argv);
    PreviewItemTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "PreviewItemTests.moc"
