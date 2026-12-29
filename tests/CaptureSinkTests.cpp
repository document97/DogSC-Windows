#include "platform/windows/CaptureMediaSink.h"
#include "platform/windows/D3D11HardwareAdapter.h"
#include "platform/windows/DesktopSurfaceMask.h"
#include "platform/windows/ExportMediaWriter.h"
#include "platform/windows/FragmentedMp4Sink.h"
#include "platform/windows/SystemAudioCapture.h"
#include "platform/windows/WindowsScreenRecorder.h"
#include "platform/windows/WindowsMicrophoneRecorder.h"
#include "platform/windows/RecordingSessionController.h"
#include "platform/windows/CaptureCatalog.h"
#include "app/RecorderModel.h"
#include "editor/AppPreferences.h"
#include "storage/ProjectStore.h"
#include "platform/windows/VideoReader.h"
#include "storage/FragmentedMp4Repair.h"
#include "storage/ProjectOpening.h"
#include <QRegularExpression>
#include <QColor>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>
#include <objbase.h>
#include <winrt/base.h>
#include <cmath>
#include <mutex>
#include <thread>
using namespace dogsc;

namespace {
winrt::com_ptr<ID3D11Device> makeDevice() {
    winrt::com_ptr<ID3D11Device> device;
    D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                      D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr,
                      0, D3D11_SDK_VERSION, device.put(), nullptr, nullptr);
    return device;
}
std::shared_ptr<D3D11CaptureFrame> solidFrame(ID3D11Device *device, QSize size, const float rgba[4]) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = UINT(size.width());
    desc.Height = UINT(size.height());
    desc.MipLevels = desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    auto frame = std::make_shared<D3D11CaptureFrame>();
    device->CreateTexture2D(&desc, nullptr, frame->texture.put());
    winrt::com_ptr<ID3D11RenderTargetView> view;
    device->CreateRenderTargetView(frame->texture.get(), nullptr, view.put());
    winrt::com_ptr<ID3D11DeviceContext> context;
    device->GetImmediateContext(context.put());
    context->ClearRenderTargetView(view.get(), rgba);
    return frame;
}
QString probe(const QString &path, const QStringList &arguments) {
    QProcess process;
    process.start("ffprobe", QStringList{"-v", "error"} + arguments + QStringList{path});
    process.waitForFinished(30000);
    return QString::fromUtf8(process.readAllStandardOutput()).remove(QChar(13)).trimmed();
}
} // namespace

class CaptureSinkTests : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    }
    void recordsHardwareVideoAndSystemAudioIntoFragmentedMp4() {
        if (qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST"))
            QSKIP("No hardware video encoder on headless CI; local capture verification required");
        try {
            record(CaptureCodec::h264);
        } catch (const std::exception &e) {
            QFAIL(e.what());
        }
    }
    // HEVC goes through our own fragmented writer (MF's rejects it).
    void recordsHevcIntoFragmentedMp4() {
        if (qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST"))
            QSKIP("No hardware video encoder on headless CI; local capture verification required");
        try {
            record(CaptureCodec::hevc);
        } catch (const std::exception &e) {
            QFAIL(e.what());
        }
    }
    // Sparse VFR frames over 5s must keep exact real-world PTS in both HEVC and H.264
    // (no burst speedup followed by multi-second freeze before the next keyframe).
    void sparseVfrCapturePreservesPresentationTimestampsForHevcAndH264() {
        if (qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST"))
            QSKIP("No hardware video encoder on headless CI; local capture verification required");
        const auto device = makeDevice();
        if (!device) QSKIP("no hardware D3D11 device");
        const float red[4] = {1, 0, 0, 1}, green[4] = {0, 1, 0, 1}, blue[4] = {0, 0, 1, 1};
        const auto fRed = solidFrame(device.get(), {640, 360}, red);
        const auto fGreen = solidFrame(device.get(), {640, 360}, green);
        const auto fBlue = solidFrame(device.get(), {640, 360}, blue);
        for (const CaptureCodec codec : {CaptureCodec::hevc, CaptureCodec::h264}) {
            QTemporaryDir dir;
            const QString path = dir.filePath(codec == CaptureCodec::hevc ? "vfr-hevc.mp4" : "vfr-h264.mp4");
            CaptureOutput output(
                makeMediaFoundationCaptureSink({path, device, {640, 360}, 60, codec, std::nullopt}),
                60, {}, {});
            const double times[] = {0.0, 0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 3.5, 4.0, 4.5, 5.0};
            for (int i = 0; i < 11; ++i) {
                output.submitVideo({100.0 + times[i], true, i < 4 ? fRed : (i < 8 ? fGreen : fBlue)});
                output.drain();
            }
            const auto measurement = output.finish();
            QVERIFY(measurement);
            QCOMPARE(measurement->deliveredFrames, 11);
            VideoReader reader(path);
            QVERIFY2(reader.duration() >= 4.95 && reader.duration() <= 5.2,
                     qPrintable(QString::number(reader.duration())));
            const auto atRed = reader.frameAt(0.2);
            const auto atGreen = reader.frameAt(2.2);
            const auto atBlue = reader.frameAt(4.2);
            QVERIFY(atRed && atGreen && atBlue);
            const QColor cRed = atRed->image.pixelColor(320, 180);
            const QColor cGreen = atGreen->image.pixelColor(320, 180);
            const QColor cBlue = atBlue->image.pixelColor(320, 180);
            QVERIFY2(cRed.red() > 200 && cRed.green() < 60 && cRed.blue() < 60,
                     qPrintable(QStringLiteral("red@0.2s: %1").arg(cRed.name())));
            QVERIFY2(cGreen.green() > 200 && cGreen.red() < 60 && cGreen.blue() < 60,
                     qPrintable(QStringLiteral("green@2.2s: %1").arg(cGreen.name())));
            QVERIFY2(cBlue.blue() > 200 && cBlue.red() < 60 && cBlue.green() < 60,
                     qPrintable(QStringLiteral("blue@4.2s: %1").arg(cBlue.name())));
        }
    }
  private:
    void record(CaptureCodec codec) {
        const auto device = makeDevice();
        if (!device) QSKIP("no hardware D3D11 device");
        QTemporaryDir dir;
        const QString path = dir.filePath("screen-0001.mp4");
        const CaptureAudioFormat audio{48000, 2, 32, true};
        // Source is wider than the output: the sink letterboxes it.
        const float red[4] = {1, 0, 0, 1}, blue[4] = {0, 0, 1, 1};
        const auto first = solidFrame(device.get(), {800, 300}, red);
        const auto second = solidFrame(device.get(), {800, 300}, blue);
        CaptureOutput output(
            makeMediaFoundationCaptureSink({path, device, {640, 360}, 30, codec, audio}),
            30, {}, {});
        const double start = 5000;
        const int chunk = 480; // 10 ms
        int written = 0;
        for (int i = 0; i < 60; ++i) {
            output.submitVideo({start + i / 30.0, true, i < 30 ? first : second});
            output.drain();
            while (written * chunk < (i + 1) * 1600) {
                auto pcm = std::make_shared<PcmCaptureBuffer>();
                pcm->data.resize(chunk * 2 * sizeof(float));
                auto *samples = reinterpret_cast<float *>(pcm->data.data());
                for (int f = 0; f < chunk; ++f)
                    samples[2 * f] = samples[2 * f + 1] =
                        0.125f * float(std::sin(2 * M_PI * 440 * (written * chunk + f) / 48000.0));
                output.submitAudio({start + written * chunk / 48000.0, audio, true, pcm});
                ++written;
                output.drain();
            }
        }
        QCOMPARE(output.waitForFirstFrame(), output.waitForFirstFrame());
        const auto measurement = output.finish();
        QVERIFY(measurement);
        QCOMPARE(measurement->deliveredFrames, 60);
        const auto diagnostics = output.currentAudioDiagnostics();
        QCOMPARE(diagnostics->appendedSampleBuffers, written);
        if (qEnvironmentVariableIsSet("DOGSC_KEEP_CAPTURE"))
            QFile::copy(path, qEnvironmentVariable("DOGSC_KEEP_CAPTURE"));

        QCOMPARE(probe(path, {"-select_streams", "v:0", "-count_frames", "-show_entries",
                              "stream=codec_name,width,height,nb_read_frames", "-of", "csv=p=0"}),
                 QStringLiteral("%1,640,360,60").arg(codec == CaptureCodec::hevc ? "hevc" : "h264"));
        QCOMPARE(probe(path, {"-select_streams", "a:0", "-show_entries",
                              "stream=codec_name,sample_rate,channels", "-of", "csv=p=0"}),
                 QStringLiteral("aac,48000,2"));
        // 800x300 fits as 640x240 at y=60: black bars, then BT.709 limited-range colour.
        auto pixel = [&](int frameIndex, int x, int y) {
            QProcess ffmpeg;
            ffmpeg.start("ffmpeg", {"-v", "error", "-i", path, "-vf",
                                    QStringLiteral("select=eq(n\\,%1),crop=2:2:%2:%3")
                                        .arg(frameIndex).arg(x).arg(y),
                                    "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"});
            ffmpeg.waitForFinished(30000);
            const QByteArray rgb = ffmpeg.readAllStandardOutput();
            return rgb.size() >= 3 ? QColor(uchar(rgb[0]), uchar(rgb[1]), uchar(rgb[2])) : QColor();
        };
        const QColor bar = pixel(10, 320, 10), reddish = pixel(10, 320, 180), blueish = pixel(45, 320, 180);
        QVERIFY2(bar.red() < 24 && bar.green() < 24 && bar.blue() < 24, qPrintable(bar.name()));
        QVERIFY2(reddish.red() > 220 && reddish.green() < 40 && reddish.blue() < 40,
                 qPrintable(reddish.name()));
        QVERIFY2(blueish.blue() > 220 && blueish.red() < 40 && blueish.green() < 40,
                 qPrintable(blueish.name()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY2(file.readAll().contains("moof"), "recording must be fragmented");
        file.close();
        // A crash mid-write leaves a truncated file: the complete fragments before
        // the cut must still decode.
        const QString crashed = dir.filePath("crashed.mp4");
        QVERIFY(QFile::copy(path, crashed));
        QFile cut(crashed);
        QVERIFY(cut.resize(cut.size() * 2 / 3));
        auto frames = [&](const QString &file) {
            return probe(file, {"-select_streams", "v:0", "-count_frames", "-show_entries",
                                "stream=nb_read_frames", "-of", "csv=p=0"});
        };
        const QString survivedText = frames(crashed);
        QVERIFY2(survivedText.toInt() >= 15,
                 qPrintable(QStringLiteral("%1 of %2 bytes: %3")
                                .arg(cut.size())
                                .arg(QFileInfo(path).size())
                                .arg(survivedText)));
        // Recovery cuts the partial fragment and writes the real duration so the
        // editor's Media Foundation reader can open the crashed take.
        const auto repaired = repairInterruptedFragmentedMp4(crashed);
        QVERIFY(repaired);
        QVERIFY(repaired->removedTrailingBytes > 0);
        // Only complete fragments are kept, so the duration matches their frames.
        const int kept = frames(crashed).toInt();
        QVERIFY(kept >= 15);
        QVERIFY2(std::abs(repaired->duration - kept / 30.0) < 0.05,
                 qPrintable(QStringLiteral("%1 s for %2 frames").arg(repaired->duration).arg(kept)));
        try {
            VideoReader recovered(crashed);
            QVERIFY(std::abs(recovered.duration() - repaired->duration) < 0.1);
            QVERIFY(recovered.frameAt(0.2));
        } catch (const std::exception &e) {
            QFAIL(e.what());
        } catch (const winrt::hresult_error &e) {
            QFAIL(qPrintable(QStringLiteral("recovered take: 0x%1")
                                 .arg(quint32(e.code()), 8, 16, QLatin1Char('0'))));
        }
        QVERIFY(!repairInterruptedFragmentedMp4(dir.filePath("missing.mp4")));
        // The editor decodes through Media Foundation, so it must read this file too.
        std::optional<DecodedVideoFrame> late;
        try {
            VideoReader reader(path);
            QCOMPARE(reader.size(), QSize(640, 360));
            late = reader.frameAt(1.5);
        } catch (const std::exception &e) {
            QFAIL(e.what());
        } catch (const winrt::hresult_error &e) {
            QFAIL(qPrintable(QStringLiteral("0x%1 %2")
                                 .arg(quint32(e.code()), 8, 16, QLatin1Char('0'))
                                 .arg(QString::fromStdWString(std::wstring(e.message())))));
        }
        QVERIFY(late);
        const QColor shown = late->image.pixelColor(320, 180);
        QVERIFY2(shown.blue() > 200 && shown.red() < 60, qPrintable(shown.name()));
    }
  private slots:
    // Nothing is played: the test only listens and must stay silent.
    void systemLoopbackKeepsAContinuousClockWhileSilent() {
        std::mutex mutex;
        QVector<CaptureAudioSample> samples;
        SystemAudioCapture capture;
        try {
            capture.start(std::nullopt, [&](CaptureAudioSample sample) {
                std::lock_guard lock(mutex);
                samples << sample;
            });
        } catch (const std::exception &e) {
            QSKIP(e.what());
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        capture.stop();
        QVERIFY(!capture.error());
        QVERIFY(samples.size() > 2);
        double covered = 0;
        for (qsizetype i = 0; i < samples.size(); ++i) {
            QCOMPARE(samples[i].format, SystemAudioCapture::format);
            const auto *pcm = static_cast<const PcmCaptureBuffer *>(samples[i].payload.get());
            const double duration = pcm->data.size() / 8 / 48000.0;
            covered += duration;
            if (i > 0) QVERIFY(samples[i].hostTime >= samples[i - 1].hostTime);
        }
        QVERIFY2(covered > 0.35, qPrintable(QString::number(covered)));
    }
    // Records the primary display for about a second; the file is temporary.
    void recordsTheDisplayWithSystemAudioThroughTheRecorder() {
        if (qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST"))
            QSKIP("No interactive desktop / hardware encoder on headless CI; local capture verification required");
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
        const auto match = QRegularExpression(QStringLiteral("DISPLAY(\\d+)$"))
                               .match(QString::fromWCharArray(info.szDevice));
        QVERIFY(match.hasMatch());
        const CaptureSelectionTarget target{
            CaptureSelectionTarget::Display{match.captured(1).toUInt(), QStringLiteral("主显示器")}};
        CaptureConfiguration configuration;
        configuration.captureCodec = CaptureCodec::h264;
        configuration.captureFrameRate = 30;
        configuration.captureResolutionLimit = CaptureResolutionLimit::fullHD;
        configuration = target.materializing(configuration);
        RecordingRunState runs;
        const auto run = runs.begin(RecordingPlan::make(target, configuration, {}));
        QTemporaryDir dir;
        const QString path = dir.filePath("screen-0001.mp4");
        WindowsScreenRecorder recorder;
        std::atomic<int> unexpected{0};
        try {
            const auto started =
                recorder.start(run, path, [&](const QUuid &, const QString &) { ++unexpected; });
            QVERIFY(started.encodedSize.width() <= 1920);
            QVERIFY(started.firstFrameWallTime > 0);
            QVERIFY_THROWS_EXCEPTION(ScreenRecorderError, recorder.start(run, path, {}));
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            recorder.setPaused(run.id, true);
            QVERIFY(!recorder.recordedSourceTime(started.firstFrameHostTime + 1));
            recorder.setPaused(run.id, false);
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            const auto stopped = recorder.stop(run.id);
            QVERIFY(stopped.measurement && stopped.measurement->deliveredFrames >= 1);
        } catch (const std::exception &e) {
            QFAIL(e.what());
        }
        QCOMPARE(unexpected.load(), 0);
        QVERIFY_THROWS_EXCEPTION(ScreenRecorderError, recorder.stop(run.id));
        QCOMPARE(probe(path, {"-select_streams", "v:0", "-show_entries", "stream=codec_name",
                              "-of", "csv=p=0"}),
                 QStringLiteral("h264"));
        QCOMPARE(probe(path, {"-select_streams", "a:0", "-show_entries", "stream=codec_name",
                              "-of", "csv=p=0"}),
                 QStringLiteral("aac"));
    }
    void microphoneLevelMatchesTheOriginalMeterCurve() {
        QCOMPARE(WindowsMicrophoneRecorder::normalizedLevel(-60), 0.0);
        QCOMPARE(WindowsMicrophoneRecorder::normalizedLevel(0), 1.0);
        QVERIFY(qAbs(WindowsMicrophoneRecorder::normalizedLevel(-26) - std::pow(0.5, 0.62)) < 1e-12);
        const float half[4] = {0.5f, -0.5f, 0.5f, -0.5f};
        QVERIFY(qAbs(*WindowsMicrophoneRecorder::inputLevel(half, 4) -
                     WindowsMicrophoneRecorder::normalizedLevel(20 * std::log10(0.5))) < 1e-9);
        QVERIFY(!WindowsMicrophoneRecorder::inputLevel(half, 0));
    }
    // Opt-in: records the default microphone into a temporary file.
    void microphoneRecordsAacThroughPause() {
        if (!qEnvironmentVariableIsSet("DOGSC_TEST_MICROPHONE"))
            QSKIP("set DOGSC_TEST_MICROPHONE=1 to record the default microphone");
        QTemporaryDir dir;
        const QString path = dir.filePath("microphone.m4a");
        WindowsMicrophoneRecorder microphone;
        try {
            microphone.start(path);
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            microphone.pause();
            QVERIFY(microphone.recordedSourceTime(1e12));
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            microphone.resume();
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            microphone.stop();
        } catch (const std::exception &e) {
            QFAIL(e.what());
        }
        QVERIFY(microphone.captureDiagnostics()->appendedSampleBuffers > 0);
        const double duration = probe(path, {"-show_entries", "format=duration", "-of", "csv=p=0"}).toDouble();
        QVERIFY2(duration > 0.4 && duration < 0.9, qPrintable(QString::number(duration)));
    }
    // Full lifecycle on the primary display: session, pointer, screen, pause, stop, save.
    void controllerRecordsSavesAndCompletesTheRecoveryManifest() {
        if (qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST"))
            QSKIP("No interactive desktop / hardware encoder on headless CI; local capture verification required");
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
        const auto match = QRegularExpression(QStringLiteral("DISPLAY(\\d+)$"))
                               .match(QString::fromWCharArray(info.szDevice));
        const CaptureSelectionTarget target{
            CaptureSelectionTarget::Display{match.captured(1).toUInt(), QStringLiteral("主显示器")}};
        CaptureConfiguration configuration;
        configuration.captureFrameRate = 30; // default HEVC: our own fragmented writer
        configuration.captureResolutionLimit = CaptureResolutionLimit::fullHD;
        configuration = target.materializing(configuration);
        const RECT &m = info.rcMonitor;
        const auto plan = RecordingPlan::make(
            target, configuration, QRectF(m.left, m.top, m.right - m.left, m.bottom - m.top));
        QTemporaryDir working;
        WindowsScreenRecorder screen;
        WindowsCameraRecorder camera;
        WindowsMicrophoneRecorder microphone;
        PointerEventRecorder pointer;
        RecordingSessionController controller(screen, camera, microphone, pointer);
        std::optional<RecordingSessionController::Finished> result;
        try {
            RecorderProject project;
            project.title = QStringLiteral("控制器测试");
            const auto started = controller.start(plan, working.path(), project);
            QVERIFY(started.run.hasStarted(RecordingStartedTrack::screen));
            QVERIFY(started.run.hasStarted(RecordingStartedTrack::pointer));
            QCOMPARE(ProjectStore::recoveryManifest(started.session.packagePath)->state,
                     QStringLiteral("recording"));
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            controller.setPaused(true);
            QCOMPARE(ProjectStore::recoveryManifest(started.session.packagePath)->state,
                     QStringLiteral("paused"));
            controller.setPaused(false);
            controller.heartbeat();
            // Long enough for several one-second fragments (the crash check below).
            std::this_thread::sleep_for(std::chrono::milliseconds(2500));
            result = controller.stop();
        } catch (const std::exception &e) {
            QFAIL(e.what());
        }
        QVERIFY(!controller.activeRunId());
        QVERIFY(result);
        const auto &finished = *result;
        QVERIFY2(finished.warnings.isEmpty(), qPrintable(finished.warnings.join('|')));
        QVERIFY(finished.recordingPath);
        QVERIFY(finished.project.media);
        QVERIFY(!finished.project.media->microphone);
        QCOMPARE(finished.project.media->pointerEvents->startOffset, 0.0);
        const auto manifest = ProjectStore::recoveryManifest(finished.session.packagePath);
        QCOMPARE(manifest->state, QStringLiteral("complete"));
        QVERIFY(!ProjectStore::isRecoverableProject(finished.session.packagePath));
        const auto loaded = ProjectStore::loadProject(finished.session.packagePath);
        QCOMPARE(loaded.project.title, QStringLiteral("控制器测试"));
        QVERIFY(QFileInfo(finished.session.pointerEventsPath()).isFile());
        {
            // Simulate a crash of this take: the manifest still says recording and
            // the screen file ends in a partial fragment. Opening repairs it.
            RecordingRecoveryJournal journal;
            journal.persist(RecordingRecoverySnapshot{QStringLiteral("recording"),
                                                      finished.session, 60});
            QVERIFY(ProjectStore::isRecoverableProject(finished.session.packagePath));
            QFile screenFile(*finished.recordingPath);
            const qint64 full = screenFile.size();
            QVERIFY(screenFile.resize(full * 3 / 4));
            const auto opened =
                ProjectOpenSnapshot::load(finished.session.packagePath, working.path());
            QVERIFY(opened.wasInterrupted);
            QVERIFY(QFileInfo(*finished.recordingPath).size() < full * 3 / 4);
            try {
                VideoReader recovered(opened.recordingPath);
                QVERIFY(recovered.duration() > 0.2);
            } catch (const winrt::hresult_error &e) {
                QFAIL(qPrintable(QStringLiteral("0x%1").arg(quint32(e.code()), 8, 16, QLatin1Char('0'))));
            }
            journal.persist(RecordingRecoverySnapshot{QStringLiteral("complete"),
                                                      finished.session, 60});
        }
        const QString saved = QDir(working.path()).filePath("saved");
        const auto kept =
            RecordingSessionController::keepCompleted(finished.project, finished.session, saved);
        QVERIFY(!QFileInfo::exists(finished.session.packagePath));
        QCOMPARE(QFileInfo(kept.packagePath).absolutePath(), QFileInfo(saved).absoluteFilePath());
        QCOMPARE(ProjectStore::loadProject(kept.packagePath).project.title,
                 QStringLiteral("控制器测试"));
        QVERIFY(QFileInfo(kept.pointerEventsPath()).isFile());
    }
    void catalogsListDisplaysAndWindowsWithStableIds() {
        const auto displays = CaptureCatalog::displays();
        QVERIFY(!displays.isEmpty());
        QVERIFY(displays.first().isPrimary);
        QVERIFY(displays.first().pixelSize.width() > 0);
        for (const auto &window : CaptureCatalog::windows()) {
            QVERIFY(window.id != 0);
            QVERIFY(!window.title.isEmpty());
            QCOMPARE(CaptureCatalog::window(window.id).value_or(CaptureWindowInfo{}).id, window.id);
        }
        QVERIFY(!CaptureCatalog::window(0));
        for (const auto &camera : CaptureCatalog::cameras()) QVERIFY(!camera.id.isEmpty());
        for (const auto &microphone : CaptureCatalog::microphones()) QVERIFY(!microphone.id.isEmpty());
    }
    // Opt-in: records the first camera for about a second into a temporary file.
    void cameraRecordsAlignedH264() {
        if (!qEnvironmentVariableIsSet("DOGSC_TEST_CAMERA"))
            QSKIP("set DOGSC_TEST_CAMERA=1 to record the first camera");
        const auto cameras = CaptureCatalog::cameras();
        if (cameras.isEmpty()) QSKIP("no camera");
        if (WindowsCameraRecorder::supportedResolutions(cameras.first().id).isEmpty()) {
            WindowsCameraRecorder denied;
            try {
                denied.start(QDir::temp().filePath("dogsc-denied.mov"), cameras.first().id);
            } catch (const CameraRecorderError &e) {
                if (e.kind == CameraRecorderError::Kind::permissionDenied)
                    QSKIP("camera access is blocked by Windows privacy settings");
                QFAIL(e.what());
            }
            QFAIL("camera formats were empty but the camera opened");
        }
        QTemporaryDir dir;
        const QString path = dir.filePath("camera-0001.mov");
        WindowsCameraRecorder camera;
        try {
            camera.start(path, cameras.first().id);
            QVERIFY(camera.recordedSourceTime(1e12));
            std::this_thread::sleep_for(std::chrono::milliseconds(800));
            camera.stop();
        } catch (const std::exception &e) {
            QFAIL(e.what());
        }
        QCOMPARE(probe(path, {"-select_streams", "v:0", "-show_entries", "stream=codec_name",
                              "-of", "csv=p=0"}),
                 QStringLiteral("h264"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY2(file.readAll().contains("moof"), "camera recording must be fragmented");
        const auto diagnostics = camera.captureDiagnostics();
        QVERIFY(diagnostics);
        QVERIFY(diagnostics->receivedFrames > 0);
        QCOMPARE(diagnostics->appendedFrames, diagnostics->receivedFrames);
        QCOMPARE(diagnostics->finalPlaneCount, std::optional(2));
    }
    void pointerFrameFollowsTheConfiguredTarget() {
        const auto primary = CaptureCatalog::display(std::nullopt);
        QVERIFY(primary);
        CaptureConfiguration configuration;
        configuration.source = CaptureSource::display;
        QCOMPARE(CaptureCatalog::pointerCaptureFrame(configuration), QRectF(primary->frame));
        configuration.source = CaptureSource::area;
        configuration.displayId = primary->id;
        configuration.area = NormalizedRect{.25, .5, .5, .25};
        const QRectF f(primary->frame);
        QCOMPARE(CaptureCatalog::pointerCaptureFrame(configuration),
                 QRectF(f.x() + f.width() * .25, f.y() + f.height() * .5, f.width() * .5,
                        f.height() * .25));
        configuration.displayId = 999;
        try {
            CaptureCatalog::pointerCaptureFrame(configuration);
            QFAIL("missing display must fail");
        } catch (const RecordingPlanError &e) {
            QCOMPARE(e.kind, RecordingPlanError::Kind::displayUnavailable);
        }
        configuration.source = CaptureSource::window;
        configuration.windowId = 0;
        try {
            CaptureCatalog::pointerCaptureFrame(configuration);
            QFAIL("closed window must fail");
        } catch (const RecordingPlanError &e) {
            QCOMPARE(e.kind, RecordingPlanError::Kind::windowUnavailable);
        }
        const auto windows = CaptureCatalog::windows();
        if (!windows.isEmpty()) {
            configuration.windowId = windows.first().id;
            QCOMPARE(CaptureCatalog::pointerCaptureFrame(configuration).size(),
                     QSizeF(windows.first().frame.size()));
        }
        const auto readiness = CaptureCatalog::readiness(60, CaptureCodec::hevc, std::nullopt,
                                                         QDir::temp().filePath("dogsc-missing/a/b"));
        QVERIFY(readiness.availableDiskBytes.value_or(0) > 0);
        QVERIFY(readiness.estimatedOneMinuteBytes > 0);
    }
    void recorderModelRecordsTwoTakesAndSavesThemThroughTheWorkerPool() {
        if (qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST"))
            QSKIP("No interactive desktop / hardware encoder on headless CI; local capture verification required");
        QTemporaryDir root;
        QSettings store(root.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences preferences(&store);
        preferences.setSavedProjectsFolder(root.filePath("saved"));
        preferences.setValue(CaptureDevicePreferenceKey::systemAudioEnabled, false);
        RecorderModel::Dependencies dependencies;
        dependencies.registersMarkerHotKey = false;
        RecorderModel model(&preferences, root.filePath("work"), dependencies);
        QVERIFY(!model.canStartRecording());
        QVERIFY(!model.configuration().recordsSystemAudio);
        for (int take = 0; take < 2; ++take) {
            model.selectCaptureSource(QStringLiteral("display"));
            QCOMPARE(model.selector()->source(), QStringLiteral("display"));
            const auto displays = model.selector()->displays();
            QVERIFY(!displays.isEmpty());
            const quint32 displayId = displays.first().toMap().value("id").toUInt();
            model.selector()->chooseDisplay(displayId);
            QVERIFY(model.canStartRecording());
            model.selector()->startDisplay(displayId);
            QCOMPARE(model.phase(), QStringLiteral("preparing"));
            QTRY_VERIFY_WITH_TIMEOUT(model.phase() != QStringLiteral("preparing"), 15000);
            QVERIFY2(model.errorMessage().isEmpty(), qPrintable(QString::number(take) + model.errorMessage()));
            QCOMPARE(model.phase(), QStringLiteral("recording"));
            model.toggleRecordingPause();
            QTRY_VERIFY(model.paused());
            QVERIFY(!model.canAddMarker());
            model.toggleRecordingPause();
            QTRY_VERIFY(!model.paused() && !model.pauseTransitioning());
            QTest::qWait(take == 0 ? 2300 : 700); // first take crosses one heartbeat
            model.addRecordingMarker();
            QCOMPARE(model.markerCount(), 1);
            model.addRecordingMarker(); // a repeat within 0.3 s is ignored
            QCOMPARE(model.markerCount(), 1);
            QVERIFY(model.elapsedRecordingTime() > 0.3);
            model.stopRecording();
            QTRY_COMPARE_WITH_TIMEOUT(model.phase(), QStringLiteral("recordingComplete"), 20000);
            QVERIFY2(model.errorMessage().isEmpty(), qPrintable(model.errorMessage()));
            // The take waits in the working folder until the user decides.
            const QString working = model.projectPath();
            QVERIFY(working.startsWith(root.filePath("work")));
            QVERIFY(model.completedTitle().startsWith(QStringLiteral("屏幕 · ")));
            QTRY_VERIFY_WITH_TIMEOUT(!model.completedPreviewLoading(), 10000);
            QVERIFY(model.completedPreview().startsWith(QStringLiteral("image://completion/")));
            QVERIFY2(model.completedMetadata().contains(QStringLiteral(" × ")), qPrintable(model.completedMetadata()));
            QSignalSpy editor(&model, &RecorderModel::editorRequested);
            if (take == 1) {
                // A saved folder that cannot hold projects keeps the card and says why.
                preferences.setSavedProjectsFolder(root.filePath("blocker"));
                QVERIFY(QDir(root.filePath("blocker")).removeRecursively());
                QFile blocker(root.filePath("blocker"));
                QVERIFY(blocker.open(QIODevice::WriteOnly));
                blocker.close();
                model.saveCompletedRecording();
                QVERIFY(model.resolvingCompleted());
                QTRY_VERIFY_WITH_TIMEOUT(!model.resolvingCompleted(), 10000);
                QCOMPARE(model.phase(), QStringLiteral("recordingComplete"));
                QVERIFY2(model.errorMessage().startsWith(QStringLiteral("保存项目失败：")), qPrintable(model.errorMessage()));
                QVERIFY(QFileInfo::exists(working));
                preferences.setSavedProjectsFolder(root.filePath("saved"));
                model.editCompletedRecording();
            } else {
                model.saveCompletedRecording();
            }
            QTRY_COMPARE_WITH_TIMEOUT(model.phase(), QStringLiteral("setup"), 10000);
            QVERIFY2(model.errorMessage().isEmpty(), qPrintable(model.errorMessage()));
            QVERIFY(model.completedPreview().isEmpty());
            const QString saved = model.projectPath();
            QVERIFY(saved.startsWith(root.filePath("saved")));
            QVERIFY(!QFileInfo::exists(working));
            QCOMPARE(editor.size(), take == 1 ? 1 : 0);
            if (take == 1)
                QCOMPARE(editor.first().first().toString(), saved);
            QVERIFY(QFileInfo(RecordingSession(saved).screenRecordingPath()).isFile());
            const auto opened = ProjectStore::loadProject(saved);
            QCOMPARE(opened.project.recordingMarkers.size(), 1);
            QVERIFY(opened.project.title.startsWith(QStringLiteral("屏幕 · ")));
            // Discarding is not exercised here: it would fill the real recycle bin.
        }
    }
    // Experimental U4 verification: record primary display for ~1 s with hidesDock enabled
    // and verify the first frame's taskbar pixels match the synthesized clean wallpaper.
    void hidingTaskbarReplacesTaskbarPixelsWithCleanWallpaper() {
        if (qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST"))
            QSKIP("No interactive desktop; local taskbar mask capture verification required");
        const HMONITOR primary = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        QVERIFY(GetMonitorInfoW(primary, &info));
        const auto match = QRegularExpression(QStringLiteral("DISPLAY(\\d+)$"))
                               .match(QString::fromWCharArray(info.szDevice));
        QVERIFY(match.hasMatch());
        const QRect monitorRect(info.rcMonitor.left, info.rcMonitor.top,
                                info.rcMonitor.right - info.rcMonitor.left,
                                info.rcMonitor.bottom - info.rcMonitor.top);
        const auto bars = DesktopSurfaceWin::queryTaskbarRects();
        QRect primaryBar;
        for (const QRect &bar : bars) {
            const QRect hit = bar.intersected(monitorRect);
            if (hit.width() >= 40 && hit.height() >= 16) {
                primaryBar = hit;
                break;
            }
        }
        if (primaryBar.isEmpty())
            QSKIP("No visible taskbar on the primary display");

        const QImage expectedWallpaper =
            renderCleanDesktopWallpaper(DesktopSurfaceWin::queryMonitorWallpaper(primary));
        QVERIFY(!expectedWallpaper.isNull());

        const CaptureSelectionTarget target{
            CaptureSelectionTarget::Display{match.captured(1).toUInt(), QStringLiteral("主显示器")}};
        CaptureConfiguration configuration;
        configuration.captureFrameRate = 30;
        configuration.captureResolutionLimit = CaptureResolutionLimit::native;
        configuration.recordsSystemAudio = false;
        configuration.hidesDock = true;
        configuration = target.materializing(configuration);
        const auto plan = RecordingPlan::make(target, configuration, QRectF(monitorRect));
        QTemporaryDir dir;
        const QString outPath = dir.filePath("masked-taskbar.mp4");
        WindowsScreenRecorder recorder;
        RecordingRun run;
        run.id = QUuid::createUuid();
        run.plan = plan;
        try {
            recorder.start(run, outPath, {});
            std::this_thread::sleep_for(std::chrono::milliseconds(1000));
            recorder.stop(run.id);
        } catch (const std::exception &e) {
            QFAIL(e.what());
        }
        VideoReader reader(outPath);
        const auto first = reader.frameAt(0.0, 0.5);
        QVERIFY(first.has_value());
        const QImage frame = first->image;
        QVERIFY(!frame.isNull());
        const double sx = double(frame.width()) / std::max(expectedWallpaper.width(), 1);
        const double sy = double(frame.height()) / std::max(expectedWallpaper.height(), 1);
        const QRect localBar(primaryBar.left() - monitorRect.left(),
                             primaryBar.top() - monitorRect.top(), primaryBar.width(),
                             primaryBar.height());
        // Sample 5 interior points along the taskbar strip (avoiding 4px borders for YUV chroma subsampling).
        double totalDiff = 0;
        int samples = 0;
        for (int i = 1; i <= 5; ++i) {
            const int wx = std::clamp(localBar.left() + localBar.width() * i / 6, 4,
                                      expectedWallpaper.width() - 5);
            const int wy = std::clamp(localBar.center().y(), 4, expectedWallpaper.height() - 5);
            const int fx = std::clamp(int(std::lround(wx * sx)), 0, frame.width() - 1);
            const int fy = std::clamp(int(std::lround(wy * sy)), 0, frame.height() - 1);
            const QColor exp = expectedWallpaper.pixelColor(wx, wy);
            const QColor got = frame.pixelColor(fx, fy);
            totalDiff += (std::abs(exp.red() - got.red()) + std::abs(exp.green() - got.green()) +
                          std::abs(exp.blue() - got.blue())) /
                         3.0;
            ++samples;
        }
        const double meanDiff = totalDiff / std::max(samples, 1);
        QVERIFY2(meanDiff < 22.0, qPrintable(QStringLiteral("taskbar mean RGB diff=%1").arg(meanDiff)));
    }

    // Verifies NVIDIA NVENC / Intel QSV patterns where VPS/SPS/PPS arrive either
    // out-of-band (MF_MT_MPEG_SEQUENCE_HEADER) or in a separate non-keyframe sample
    // before the first IDR slice.
    void fragmentedMp4CachesOutOfBandAndPreKeyframeParameterSets() {
        const QByteArray startCode("\0\0\0\1", 4);
        // Minimal synthetic HEVC VPS (32), SPS (33, >= 15 bytes RBSP), PPS (34), IDR (19).
        // Valid HEVC NAL headers have nuh_temporal_id_plus1 = 1 (byte[1] = 0x01) and end with 0x80.
        QByteArray hevcVps(8, '\x11');
        hevcVps[0] = char(32 << 1);
        hevcVps[1] = '\x01';
        hevcVps[7] = '\x80';
        QByteArray hevcSps(18, '\x11');
        hevcSps[0] = char(33 << 1);
        hevcSps[1] = '\x01';
        hevcSps[2] = '\x01';
        hevcSps[3] = '\x01'; // general_profile_idc = 1 (Main)
        hevcSps[17] = '\x80';
        QByteArray hevcPps(6, '\x11');
        hevcPps[0] = char(34 << 1);
        hevcPps[1] = '\x01';
        hevcPps[5] = '\x80';
        QByteArray hevcIdr(12, '\x55');
        hevcIdr[0] = char(19 << 1);
        hevcIdr[1] = '\x01';

        const QByteArray hevcPsStream = startCode + hevcVps + startCode + hevcSps + startCode + hevcPps;
        const QByteArray hevcIdrOnly = startCode + hevcIdr;

        // Minimal synthetic H.264 SPS (7, High profile 100), PPS (8), IDR (5).
        QByteArray avcSps("\x67\x64\x00\x28\xac\xd9", 6);
        QByteArray avcPps("\x68\xeb\xe3\xcb", 4);
        QByteArray avcIdr("\x65\x88\x84\x00\x33", 5);
        const QByteArray avcPsStream = startCode + avcSps + startCode + avcPps;
        const QByteArray avcIdrOnly = startCode + avcIdr;

        QTemporaryDir dir;
        // Case 1: Out-of-band sequence header (MF_MT_MPEG_SEQUENCE_HEADER) + IDR slice only.
        {
            const QString path = dir.filePath("oob-hevc.mp4");
            FragmentedMp4Writer writer(
                path, {QSize(1920, 1080), FragmentedMp4Writer::VideoCodec::hevc}, std::nullopt);
            writer.supplyCodecPrivateData(hevcPsStream);
            writer.addVideo(hevcIdrOnly, 0, 166667, true);
            writer.addVideo(hevcIdrOnly, 15000000, 166667, true);
            writer.finish();
            QVERIFY(!writer.failed());
            QFile f(path);
            QVERIFY(f.open(QIODevice::ReadOnly));
            const QByteArray bytes = f.readAll();
            QVERIFY(bytes.contains("hvcC"));
            QVERIFY(bytes.contains("moof"));
        }
        // Case 2: Separate pre-keyframe parameter-set sample + IDR slice only (HEVC & H.264).
        {
            const QString hevcPath = dir.filePath("split-hevc.mp4");
            FragmentedMp4Writer hevcWriter(
                hevcPath, {QSize(1920, 1080), FragmentedMp4Writer::VideoCodec::hevc}, std::nullopt);
            hevcWriter.addVideo(hevcPsStream, 0, 1, false);
            hevcWriter.addVideo(hevcIdrOnly, 0, 166667, true);
            hevcWriter.finish();
            QVERIFY(!hevcWriter.failed());
            QFile f(hevcPath);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QVERIFY(f.readAll().contains("hvcC"));

            const QString avcPath = dir.filePath("split-h264.mp4");
            FragmentedMp4Writer avcWriter(
                avcPath, {QSize(1920, 1080), FragmentedMp4Writer::VideoCodec::h264}, std::nullopt);
            avcWriter.addVideo(avcPsStream, 0, 1, false);
            avcWriter.addVideo(avcIdrOnly, 0, 166667, true);
            avcWriter.finish();
            QVERIFY(!avcWriter.failed());
            QFile af(avcPath);
            QVERIFY(af.open(QIODevice::ReadOnly));
            QVERIFY(af.readAll().contains("avcC"));
        }
    }

    void hardwareAdapterAndExportD3D11Roundtrip() {
        if (qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST"))
            QSKIP("No hardware GPU on headless CI; local hardware verification required");
        const HMONITOR primary = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
        const auto adapters = enumerateHardwareAdapters(primary, MFVideoFormat_HEVC);
        QVERIFY(!adapters.isEmpty());
        for (const auto &a : adapters) {
            QVERIFY(a.vendorId != 0x1414); // Never Microsoft Basic Render Driver
        }
        const auto capDev = createHardwareVideoDevice(
            {HardwareVideoWorkload::capture, primary, MFVideoFormat_HEVC});
        const auto decDev = createHardwareVideoDevice({HardwareVideoWorkload::decode, primary});
        const auto encDev = createHardwareVideoDevice(
            {HardwareVideoWorkload::encode, nullptr, MFVideoFormat_HEVC});
        QVERIFY(capDev && capDev->device && capDev->videoDevice);
        QVERIFY(decDev && decDev->device && decDev->videoDevice);
        QVERIFY(encDev && encDev->device && encDev->videoDevice);
        QVERIFY(capDev->featureLevel >= D3D_FEATURE_LEVEL_11_0);

        // Verify hardware D3D11 ExportMediaWriter + hardware DXVA VideoReader roundtrip
        // for both HEVC and H.264.
        QTemporaryDir dir;
        QImage redImg(640, 360, QImage::Format_RGBA8888);
        redImg.fill(QColor(230, 30, 30));
        QImage blueImg(640, 360, QImage::Format_RGBA8888);
        blueImg.fill(QColor(30, 40, 230));
        std::vector<uchar> redNv12(640 * 360 * 3 / 2);
        std::vector<uchar> blueNv12(640 * 360 * 3 / 2);
        convertToNv12(redImg, {640, 360}, redNv12.data());
        convertToNv12(blueImg, {640, 360}, blueNv12.data());

        for (const ExportVideoCodec codec : {ExportVideoCodec::hevc, ExportVideoCodec::h264}) {
            const QString outPath =
                dir.filePath(codec == ExportVideoCodec::hevc ? "hw-hevc.mp4" : "hw-h264.mp4");
            {
                ExportMediaWriter writer(
                    outPath,
                    ExportVideoFormat{{640, 360}, 60, 12000000, codec},
                    std::nullopt);
                QVERIFY(writer.usesHardwareD3D());
                const qint64 step = 10000000 / 60;
                for (int i = 0; i < 60; ++i)
                    writer.appendNv12(i < 30 ? redNv12.data() : blueNv12.data(), i * step, step);
                writer.finish();
            }
            VideoReader reader(outPath);
            QVERIFY(reader.usesHardwareDecode());
            const auto first = reader.frameAt(0.1);
            const auto second = reader.frameAt(0.75);
            QVERIFY(first && second);
            const QColor c1 = first->image.pixelColor(320, 180);
            const QColor c2 = second->image.pixelColor(320, 180);
            QVERIFY2(c1.red() > 180 && c1.blue() < 80, qPrintable(c1.name()));
            QVERIFY2(c2.blue() > 180 && c2.red() < 80, qPrintable(c2.name()));
        }
    }

    void phase16VideoReaderHardwareScaleAndSharedGpuHandoffContract() {
        if (qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST"))
            QSKIP("No hardware GPU on headless CI; local hardware verification required");

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString outPath = dir.filePath(QStringLiteral("phase16-1280x720.mp4"));
        QImage greenImg(1280, 720, QImage::Format_RGBA8888);
        greenImg.fill(QColor(35, 220, 60));
        std::vector<uchar> greenNv12(1280 * 720 * 3 / 2);
        convertToNv12(greenImg, {1280, 720}, greenNv12.data());
        {
            ExportMediaWriter writer(
                outPath,
                ExportVideoFormat{{1280, 720}, 60, 12000000, ExportVideoCodec::h264},
                std::nullopt);
            QVERIFY(writer.usesHardwareD3D());
            const qint64 step = 10000000 / 60;
            for (int i = 0; i < 30; ++i)
                writer.appendNv12(greenNv12.data(), i * step, step);
            writer.finish();
        }

        VideoReader reader(outPath);
        reader.setMaxOutputSize(QSize(640, 360));
        reader.setSharedGpuOutputEnabled(true);
        const auto shared = reader.frameAt(0.1);
        QVERIFY(shared.has_value());
        if (reader.usesHardwareDecode()) {
            QVERIFY(shared->gpuFrame && shared->gpuFrame->isValid());
            QVERIFY(shared->image.isNull());
            QCOMPARE(shared->gpuFrame->size, QSize(640, 360));
            QVERIFY(shared->gpuFrame->adapterLuid != 0);
        } else {
            QVERIFY(!shared->image.isNull());
            QVERIFY(shared->image.width() <= 640 && shared->image.height() <= 360);
        }

        // Switching back to CPU output mode still honors hardware downscale target size.
        reader.setSharedGpuOutputEnabled(false);
        const auto cpuFrame = reader.frameAt(0.2);
        QVERIFY(cpuFrame.has_value());
        QVERIFY(!cpuFrame->image.isNull());
        QCOMPARE(cpuFrame->image.size(), QSize(640, 360));
        const QColor c = cpuFrame->image.pixelColor(320, 180);
        QVERIFY2(c.green() > 170 && c.red() < 90 && c.blue() < 110, qPrintable(c.name()));
    }
};
QTEST_GUILESS_MAIN(CaptureSinkTests)
#include "CaptureSinkTests.moc"
