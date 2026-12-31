#include "platform/windows/CaptureEngine.h"
#include "platform/windows/MediaAnalyzer.h"
#include "platform/windows/PointerEventRecorder.h"
#include "platform/windows/VideoReader.h"
#include "platform/windows/VideoWriter.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QProcess>
#include <QRasterWindow>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <atomic>
#include <winrt/base.h>
using namespace dogsc;
class TestWindow : public QRasterWindow {
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(0, 0, width(), height() / 2, Qt::red);
        painter.fillRect(0, height() / 2, width(), height() / 2, Qt::blue);
    }
};
class NativeTests : public QObject {
    Q_OBJECT
    static VideoStatistics writeVariableFixture(const QString &path) {
        VideoWriter writer(path, QSize(64, 64));
        QImage frame(64, 64, QImage::Format_RGB32);
        frame.fill(Qt::green);
        writer.append(frame, 100000000);
        frame.fill(Qt::blue);
        writer.append(frame, 102000000);
        frame.fill(Qt::red);
        writer.append(frame, 107000000);
        return writer.finish(110000000);
    }
    // 16-bit PCM WAV; only the header layout is fixed here, the samples are
    // the caller's, so the expected peaks are exact.
    static void writeWave(const QString &path, const std::vector<qint16> &interleaved,
                          quint16 channels, quint32 rate) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QDataStream out(&file);
        out.setByteOrder(QDataStream::LittleEndian);
        const quint32 bytes = quint32(interleaved.size() * 2);
        out.writeRawData("RIFF", 4);
        out << quint32(36 + bytes);
        out.writeRawData("WAVEfmt ", 8);
        out << quint32(16) << quint16(1) << channels << rate << quint32(rate * channels * 2)
            << quint16(channels * 2) << quint16(16);
        out.writeRawData("data", 4);
        out << bytes;
        for (const auto sample : interleaved)
            out << sample;
    }
  private slots:
    void waveformReadsRealPcmTimestampsFromWave() {
        QTemporaryDir directory;
        const QString path = directory.filePath("tone.wav");
        std::vector<qint16> pcm(96000 * 2, 0);
        for (size_t frame = 60000; frame < 96000; ++frame) {
            pcm[frame * 2] = 16384;
            pcm[frame * 2 + 1] = frame % 2 ? -16384 : 0;
        }
        writeWave(path, pcm, 2, 48000);
        const auto inventory = MediaAnalyzer::inspect(path);
        QVERIFY(!inventory.hasVideo());
        QVERIFY(inventory.hasAudio());
        QCOMPARE(inventory.audioTimeRange->start, 0.0);
        QVERIFY(std::abs(inventory.audioTimeRange->duration - 2) < 1e-6);
        QVERIFY(std::abs(inventory.duration - 2) < 1e-6);
        const auto peaks = MediaAnalyzer::waveform(path, 4);
        const double loud = std::pow((.5 - .012) / .988, .95);
        QCOMPARE(peaks.size(), qsizetype(4));
        QCOMPARE(peaks[0], 0.0);
        QCOMPARE(peaks[1], 0.0);
        QVERIFY(std::abs(peaks[2] - loud) < 1e-12);
        QVERIFY(std::abs(peaks[3] - loud) < 1e-12);
        std::atomic<int> polls = 0;
        QVERIFY_THROWS_EXCEPTION(MediaAnalysisCancelled,
                                 MediaAnalyzer::waveform(path, 4, [&] { return ++polls > 1; }));
    }
    void waveformHonorsEditListOffsetOfEncodedAudio() {
        const QString ffmpeg = QStandardPaths::findExecutable("ffmpeg");
        if (ffmpeg.isEmpty())
            QSKIP("ffmpeg is required to author an AAC edit-list fixture");
        QTemporaryDir directory;
        const QString path = directory.filePath("offset.m4a");
        QProcess process;
        process.start(ffmpeg, {"-hide_banner", "-loglevel", "error", "-y", "-itsoffset", "0.5",
                               "-f", "lavfi", "-i",
                               "sine=frequency=440:sample_rate=48000:duration=2", "-c:a",
                               "aac", path});
        QVERIFY(process.waitForFinished(30000));
        QCOMPARE(process.exitCode(), 0);
        const auto inventory = MediaAnalyzer::inspect(path);
        QVERIFY(inventory.hasAudio());
        qInfo() << "edit-list range" << inventory.audioTimeRange->start
                << inventory.audioTimeRange->duration << inventory.duration;
        QVERIFY(std::abs(inventory.audioTimeRange->start - .5) < .03);
        QVERIFY(std::abs(inventory.audioTimeRange->duration - 2) < .03);
        // lavfi sine has amplitude 1/8. Media Foundation timestamps start at 0
        // here; without the edit-list shift the final bucket would be silent.
        const auto peaks = MediaAnalyzer::waveform(path, 8);
        qInfo() << "edit-list peaks" << peaks;
        for (const double peak : peaks)
            QVERIFY(peak > .1 && peak < .2); // AAC onset may overshoot slightly
    }
    void encodedVideoInventoryHasNoAudioTrack() {
        QTemporaryDir directory;
        const QString path = directory.filePath("video.mp4");
        writeVariableFixture(path);
        const auto inventory = MediaAnalyzer::inspect(path);
        QVERIFY(inventory.hasVideo());
        QVERIFY(!inventory.hasAudio());
        QCOMPARE(inventory.videoWidth, std::optional<double>(64));
        QCOMPARE(inventory.videoHeight, std::optional<double>(64));
        QVERIFY(inventory.videoFrameRate && *inventory.videoFrameRate > 0);
        qInfo() << "video range" << inventory.videoTimeRange->start
                << inventory.videoTimeRange->duration << *inventory.videoFrameRate;
        QVERIFY(inventory.duration >= inventory.videoTimeRange->end());
        try {
            MediaAnalyzer::waveform(path);
            QFAIL("video-only media produced a waveform");
        } catch (const MediaAnalysisError &error) {
            QCOMPARE(error.kind(), MediaAnalysisErrorKind::missingAudioTrack);
        }
        const auto missing = MediaAnalyzer::inspect(directory.filePath("absent.mp4"));
        QVERIFY(!missing.hasVideo() && !missing.hasAudio() && missing.duration == 0);
    }    void pointerProviderStartupFailureIsContained() {
        PointerEventRecorder recorder;
        QVERIFY(!recorder.start([]() -> std::optional<CompositionRect> {
            throw std::runtime_error("test startup failure");
        }));
        QVERIFY(recorder.error().contains("test startup failure"));
        QVERIFY(recorder.stop().isEmpty());
    }
    void pointerProviderRefreshFailureIsContainedAndRecorderCanRestart() {
        if (qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST"))
            QSKIP("No interactive desktop; local hook failure recovery verification required");
        PointerEventRecorder recorder;
        std::atomic<int> samples = 0;
        QVERIFY(recorder.start([&]() -> std::optional<CompositionRect> {
            if (++samples > 1)
                throw std::runtime_error("test refresh failure");
            return CompositionRect{0, 0, 320, 240};
        }));
        QTRY_VERIFY_WITH_TIMEOUT(recorder.error().contains("test refresh failure"), 2000);
        QVERIFY(!recorder.stop().isEmpty());
        QVERIFY(recorder.start(PointerEventRecorder::fixed({0, 0, 320, 240})));
        QVERIFY(recorder.error().isEmpty());
        QVERIFY(!recorder.stop().isEmpty());
    }
    void pointerThreadStartsTracksWindowAndStopsWithoutInjectingInput() {
        if (qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST"))
            QSKIP("No interactive desktop; local pointer hook verification required");
        TestWindow window;
        window.resize(320, 240);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        PointerEventRecorder recorder;
        const auto epoch = recorder.start(PointerEventRecorder::trackedWindow(window.winId()));
        QVERIFY2(epoch.has_value(), qPrintable(recorder.error()));
        QVERIFY(epoch->hostTime100ns > 0);
        QVERIFY(epoch->wallTime.isValid());
        recorder.pause();
        recorder.resume();
        QTest::qWait(50);
        const auto events = recorder.stop();
        QVERIFY(!events.isEmpty());
        QCOMPARE(events[0].time, 0.0);
        QCOMPARE(events[0].kind, QString("move"));
        for (const auto &event : events) {
            QVERIFY(event.time >= 0);
            QVERIFY(event.location.x() >= 0 && event.location.x() <= 1);
            QVERIFY(event.location.y() >= 0 && event.location.y() <= 1);
        }
        QVERIFY(recorder.stop().isEmpty());
    }
    void captureOwnWindowAndEncodeRealTimestamps() {
        if (qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST"))
            QSKIP("No interactive desktop; local WGC verification required");
        QTemporaryDir dir;
        TestWindow window;
        window.resize(320, 240);
        window.setTitle("DogSC controlled capture test");
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        CaptureEngine capture;
        QVERIFY2(
            capture.start("window:" + QString::number(window.winId()), dir.filePath("screen.mp4")),
            qPrintable(capture.error()));
        QTRY_VERIFY_WITH_TIMEOUT(!capture.latest().image.isNull(), 8000);
        QTest::qWait(200);
        window.resize(400, 300);
        QTest::qWait(300);
        capture.stop();
        QVERIFY2(capture.error().isEmpty(), qPrintable(capture.error()));
        const auto stats = capture.statistics();
        QVERIFY(stats.frames >= 1);
        QVERIFY(stats.duration > 0.3);
        QVERIFY(QFileInfo(dir.filePath("screen.mp4")).size() > 0);
        auto image = capture.latest().image;
        QVERIFY(image.width() > 0);
        const QColor top = image.pixelColor(image.width() / 2, image.height() / 3),
                     bottom = image.pixelColor(image.width() / 2, image.height() * 2 / 3);
        QVERIFY(top.red() > 200);
        QVERIFY(bottom.blue() > 200);
    }
    void variableFrameDurations() {
        QTemporaryDir dir;
        const auto stats = writeVariableFixture(dir.filePath("variable.mp4"));
        QCOMPARE(stats.frames, quint64(3));
        QCOMPARE(stats.duration, 1.0);
        VideoReader reader(dir.filePath("variable.mp4"));
        QCOMPARE(reader.size(), QSize(64, 64));
        QVERIFY(std::abs(reader.duration() - 1) < .05);
        auto green = reader.frameAt(0);
        QVERIFY(green);
        QVERIFY(green->image.pixelColor(32, 32).green() > 180);
        auto blue = reader.frameAt(.45);
        QVERIFY(blue);
        QCOMPARE(blue->presentationTime100ns, qint64(2000000));
        QVERIFY(blue->image.pixelColor(32, 32).blue() > 180);
        auto red = reader.frameAt(.75);
        QVERIFY(red);
        QCOMPARE(red->presentationTime100ns, qint64(7000000));
        QVERIFY(red->image.pixelColor(32, 32).red() > 180);
        auto backward = reader.frameAt(.45);
        QVERIFY(backward);
        QCOMPARE(backward->presentationTime100ns, qint64(2000000));
        auto loop = reader.loopingFrameAt(1.45);
        QVERIFY(loop);
        QCOMPARE(loop->presentationTime100ns, qint64(2000000));
        QVERIFY(!reader.frameAt(1));
    }
    void ffprobeConfirmsMuxedFrameTimestamps() {
        const auto ffprobe = QStandardPaths::findExecutable("ffprobe");
        if (ffprobe.isEmpty())
            QSKIP("FFprobe unavailable; PTS probe skipped");
        QTemporaryDir dir;
        (void)writeVariableFixture(dir.filePath("variable.mp4"));
        QProcess probe;
        probe.start(ffprobe, {"-v", "error", "-select_streams", "v:0", "-show_frames",
                              "-show_entries", "frame=best_effort_timestamp_time", "-of", "json",
                              dir.filePath("variable.mp4")});
        QVERIFY(probe.waitForFinished(10000));
        QCOMPARE(probe.exitCode(), 0);
        const auto frames = QJsonDocument::fromJson(probe.readAllStandardOutput())
                                .object()
                                .value("frames")
                                .toArray();
        QCOMPARE(frames.size(), 3);
        QCOMPARE(frames[0].toObject().value("best_effort_timestamp_time").toString().toDouble(),
                 0.0);
        QCOMPARE(frames[1].toObject().value("best_effort_timestamp_time").toString().toDouble(),
                 0.2);
        QCOMPARE(frames[2].toObject().value("best_effort_timestamp_time").toString().toDouble(),
                 0.7);
    }
    void videoReaderUsesMovieTimelineAndSeeksForward() {
        const QString ffmpeg = QStandardPaths::findExecutable("ffmpeg");
        if (ffmpeg.isEmpty())
            QSKIP("ffmpeg is required to author an H.264 edit-list fixture");
        QTemporaryDir directory;
        const QString path = directory.filePath("offset.mp4");
        const QString plain = directory.filePath("plain.mp4");
        const auto run = [&](const QStringList &arguments) {
            QProcess process;
            process.start(ffmpeg, QStringList{"-hide_banner", "-loglevel", "error", "-y"} + arguments);
            return process.waitForFinished(30000) && process.exitCode() == 0;
        };
        // Red during media [0,1) and [4,5); a stream-copy remux then starts the
        // track 0.5 s into the movie (filters never see the shifted clock).
        QVERIFY(run({"-f", "lavfi", "-i", "color=c=blue:s=64x64:r=30:d=6", "-vf",
                     "drawbox=c=red:t=fill:enable='lt(t,1)+between(t,4,4.999)'", "-c:v",
                     "libx264", "-g", "30", "-pix_fmt", "yuv420p", plain}));
        QVERIFY(run({"-itsoffset", "0.5", "-i", plain, "-c", "copy", path}));
        const auto inventory = MediaAnalyzer::inspect(path);
        QVERIFY(std::abs(inventory.videoTimeRange->start - .5) < .05);
        QVERIFY(std::abs(*inventory.videoFrameRate - 30) < .01);
        VideoReader reader(path);
        const auto red = [&](double time) {
            const auto frame = reader.frameAt(time);
            if (!frame)
                return std::optional<bool>();
            const QRgb pixel = frame->image.pixel(32, 32);
            return std::optional<bool>(qRed(pixel) > 180 && qBlue(pixel) < 80);
        };
        QCOMPARE(red(1.3), std::optional(true));  // media 0.8 s
        QCOMPARE(red(1.7), std::optional(false)); // media 1.2 s
        QCOMPARE(red(4.8), std::optional(true));  // far-forward seek, media 4.3 s
        QCOMPARE(red(5.7), std::optional(false));
        QCOMPARE(red(0.9), std::optional(true));  // backward seek
        const auto frame = reader.frameAt(4.8);
        QVERIFY(frame && std::abs(frame->presentationTime100ns / 1e7 - 4.8) < 1.0 / 30 + 1e-6);
    }

    void videoWriterAndMediaAnalyzerHandleHashAndSpacePath() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("Take #1")));
        const QString path = dir.filePath(QStringLiteral("Take #1/clip #2.mp4"));
        const auto stats = writeVariableFixture(path);
        QCOMPARE(stats.frames, quint64(3));
        QVERIFY(QFileInfo(path).size() > 0);
        const auto probe = MediaAnalyzer::probe(path);
        QVERIFY(probe.video.has_value());
        QVERIFY(probe.assetDuration > 0.5);
        VideoReader reader(path);
        QCOMPARE(reader.size(), QSize(64, 64));
    }
};
int main(int argc, char **argv) {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    QGuiApplication app(argc, argv);
    NativeTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "NativeTests.moc"
