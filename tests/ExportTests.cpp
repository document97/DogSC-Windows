// Export contracts: the request/file/status policies on the CPU, then real
// MP4 and M4A files rendered from ffmpeg fixtures through the D3D11
// compositor and Media Foundation, inspected by decoding them again.
#include "core/ExportPolicy.h"
#include "export/VideoExporter.h"
#include "platform/windows/MediaAnalyzer.h"
#include "platform/windows/PlaybackEngine.h"
#include "platform/windows/TimelinePreviewMedia.h"
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <winrt/base.h>
using namespace dogsc;
namespace {
bool ffmpeg(const QStringList &arguments) {
    const auto program = QStandardPaths::findExecutable("ffmpeg");
    if (program.isEmpty())
        return false;
    QProcess process;
    process.start(program, QStringList{"-hide_banner", "-loglevel", "error", "-y"} + arguments);
    return process.waitForFinished(60000) && process.exitCode() == 0;
}
// "codec_type,codec_name,width,height,nb_read_frames" lines from ffprobe.
QStringList ffprobeStreams(const QString &path) {
    const auto program = QStandardPaths::findExecutable("ffprobe");
    if (program.isEmpty())
        return {};
    QProcess process;
    process.start(program, {"-v", "error", "-count_frames", "-show_entries",
                            "stream=codec_type,codec_name,width,height,nb_read_frames,sample_rate,"
                            "channels",
                            "-of", "csv=p=0", path});
    process.waitForFinished(60000);
    return QString::fromUtf8(process.readAllStandardOutput())
        .remove(QChar(13))
        .split(QChar(10), Qt::SkipEmptyParts);
}
QStringList topLevelBoxes(const QString &path) {
    QFile file(path);
    QStringList boxes;
    if (!file.open(QIODevice::ReadOnly))
        return boxes;
    qint64 offset = 0;
    while (offset + 8 <= file.size() && boxes.size() < 16) {
        file.seek(offset);
        const auto header = file.read(16);
        quint64 size = qFromBigEndian<quint32>(header.constData());
        if (size == 1)
            size = qFromBigEndian<quint64>(header.constData() + 8);
        boxes << QString::fromLatin1(header.mid(4, 4));
        if (size < 8)
            break;
        offset += qint64(size);
    }
    return boxes;
}
QColor centre(const QImage &image) {
    return image.pixelColor(image.width() / 2, image.height() / 2);
}
bool reddish(QColor c) {
    return c.red() > 170 && c.green() < 90 && c.blue() < 90;
}
bool bluish(QColor c) {
    return c.blue() > 170 && c.red() < 90 && c.green() < 90;
}
double rms(const QString &path, double start, double seconds) {
    MediaFoundationAudioSource source(path, 48000, 2);
    source.seek(start);
    std::vector<float> samples(size_t(seconds * 48000) * 2);
    const int read = source.read(samples.data(), int(samples.size() / 2));
    double sum = 0;
    for (int i = 0; i < read * 2; ++i)
        sum += samples[i] * samples[i];
    return read ? std::sqrt(sum / (read * 2)) : 0;
}

// One prepared editor generation over a fixture, as the editor hands it to
// the request builder.
struct Prepared {
    RecorderProject project;
    EditorPreparedMedia media;
};
Prepared prepare(const QString &sourcePath, std::optional<QVector<Segment>> segments = {}) {
    Prepared result;
    MediaManifest manifest;
    manifest.screen.relativePath = "media/source.mp4";
    result.project.media = manifest;
    result.project.timeline.sourceSequence.segments = segments;
    result.project.exportSettings.frameRate = 30;
    EditorMediaRequest request;
    request.editorSessionID = "export";
    request.source = EditorMediaInput::fromPath(sourcePath);
    request.sourceSequence = result.project.timeline.sourceSequence;
    request.mediaManifest = manifest;
    auto payload = prepareTimelinePreviewMedia(request, [] { return false; });
    result.media = EditorPreparedMedia{
        1, request, std::make_shared<const EditorPreparedMediaPayload>(std::move(payload))};
    return result;
}
EditorExportRequest requestFor(const Prepared &prepared, const QString &output,
                               ExportOutputKind kind = ExportOutputKind::video,
                               std::optional<MediaTimeRange> range = std::nullopt) {
    return EditorExportRequestBuilder::make("export", 1, prepared.project, prepared.media,
                                            std::nullopt, {}, output, kind, range);
}
// Runs one export; a failure surfaces its message instead of aborting.
#define EXPORT_OK(request, callbacks)                                                                  do {                                                                                                   try {                                                                                                  VideoExporter::performExport(request, {}, callbacks);                                          } catch (const std::exception &error) {                                                                QFAIL(error.what());                                                                           }                                                                                              } while (false)
} // namespace

class ExportTests : public QObject {
    Q_OBJECT
    QTemporaryDir m_folder;
    QString m_source, m_colours;

  private slots:
    void initTestCase() {
        QVERIFY(m_folder.isValid());
        // DOGSC_KEEP_EXPORTS=1 keeps the rendered files for inspection.
        if (!qEnvironmentVariableIsEmpty("DOGSC_KEEP_EXPORTS")) {
            m_folder.setAutoRemove(false);
            qInfo() << "exports kept in" << m_folder.path();
        }
        m_source = m_folder.filePath("source.mp4");
        m_colours = m_folder.filePath("colours.mp4");
        if (!ffmpeg({"-f", "lavfi", "-i", "testsrc2=s=640x360:r=30:d=2", "-f", "lavfi", "-i",
                     "sine=frequency=440:sample_rate=48000:duration=2", "-c:v", "libx264",
                     "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", m_source}) ||
            !ffmpeg({"-f", "lavfi", "-i", "color=c=red:s=320x180:r=30:d=1", "-f", "lavfi", "-i",
                     "color=c=blue:s=320x180:r=30:d=1", "-filter_complex",
                     "[0:v][1:v]concat=n=2:v=1:a=0", "-c:v", "libx264", "-pix_fmt", "yuv420p",
                     m_colours}))
            m_source.clear();
    }

    // MARK: - Policies

    void encodingPolicyMatchesTheOriginal() {
        QCOMPARE(exportVideoBitrate(1920, 1080, 60), qint64(20736000));
        QCOMPARE(exportVideoBitrate(640, 360, 30), qint64(12000000)); // floor
        QCOMPARE(exportVideoBitrate(1920, 1080, 120), qint64(41472000));
        QCOMPARE(exportVideoBitrate(3840, 2160, 120), qint64(130000000)); // 4K ceiling
        QCOMPARE(exportVideoBitrate(2560, 1440, 120), qint64(73728000));
        QCOMPARE(exportVideoBitrate(2560, 1440, 240), qint64(100000000)); // 1440p ceiling
        QCOMPARE(exportVideoCodec(3840, 2160), ExportVideoCodec::h264);
        QCOMPARE(exportVideoCodec(4096, 2304), ExportVideoCodec::h264);
        QCOMPARE(exportVideoCodec(5120, 2880), ExportVideoCodec::hevc);
    }
    void fileTransactionNeverDestroysTheTarget() {
        const auto final = m_folder.filePath("成片.mp4");
        const auto temporary = ExportFileTransaction::makeTemporaryPath(final);
        QVERIFY2(QFileInfo(temporary).fileName().startsWith(".成片.dogsc-export-"),
                 qPrintable(temporary));
        QVERIFY(temporary.endsWith(".tmp.mp4"));
        QCOMPARE(QFileInfo(temporary).absolutePath(), QFileInfo(final).absolutePath());
        QVERIFY(ExportFileTransaction::makeTemporaryPath(m_folder.filePath("x")).endsWith(".tmp.mp4"));
        {
            QFile f(final);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("old");
            QFile t(temporary);
            QVERIFY(t.open(QIODevice::WriteOnly));
            t.write("new");
        }
        ExportFileTransaction::promote(temporary, final);
        QVERIFY(!QFile::exists(temporary));
        QFile f(final);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("new"));
        // Aliases of an input are rejected, including a different case.
        QVERIFY(ExportFileTransaction::collides(final.toUpper(), {final}));
        QVERIFY(ExportFileTransaction::collides(m_folder.filePath("a/../成片.mp4"), {final}));
        QVERIFY(!ExportFileTransaction::collides(m_folder.filePath("b.mp4"), {final}));
    }
    void outputNamesAreCleanedAndNeverOverwrite() {
        using namespace EditorExportRequestBuilder;
        QCOMPARE(*fileNameComponent("  我的/录屏:第一版  "), QString("我的-录屏-第一版"));
        QCOMPARE(*fileNameComponent("a\nb"), QString("a-b"));
        QCOMPARE(*fileNameComponent("a*b?c\"d<e>f|g\\h"), QString("a-b-c-d-e-f-g-h"));
        QVERIFY(!fileNameComponent(" / : ").has_value());
        const auto folder = m_folder.filePath("exports");
        const auto first = makeOutputPath(folder, "演示", ExportOutputKind::video);
        QCOMPARE(QFileInfo(first).fileName(), QString("演示.mp4"));
        QVERIFY(QFile(first).open(QIODevice::WriteOnly));
        QCOMPARE(QFileInfo(makeOutputPath(folder, "演示", ExportOutputKind::video)).fileName(),
                 QString("演示-2.mp4"));
        QCOMPARE(QFileInfo(makeOutputPath(folder, "演示", ExportOutputKind::audio)).fileName(),
                 QString("演示.m4a"));
        RecorderProject project;
        project.exportSettings.frameRate = 60;
        const QDateTime at(QDate(2026, 10, 25), QTime(9, 8, 7));
        QCOMPARE(QFileInfo(makeDefaultOutputPath(project, folder, {}, ExportOutputKind::video, at))
                     .fileName(),
                 QString("成片-2026-10-25-09-08-07-60fps.mp4"));
        QCOMPARE(QFileInfo(makeDefaultOutputPath(project, folder, "课程", ExportOutputKind::audio, at))
                     .fileName(),
                 QString("课程-音频.m4a"));
        QVERIFY_THROWS_EXCEPTION(EditorExportRequestError,
                                 makeOutputPath(folder, "  ", ExportOutputKind::video));
    }
    void statusLabelsAndEstimates() {
        QCOMPARE(ExportStatus::durationText(0), QString("0:00"));
        QCOMPARE(ExportStatus::durationText(61.2), QString("1:02"));
        QCOMPARE(ExportStatus::durationText(3725), QString("1:02:05"));
        QCOMPARE(ExportStatus::durationText(-3), QString("0:00"));
        ExportStatus status;
        QCOMPARE(status.title(), QString("正在准备素材"));
        QCOMPARE(status.remainingLabel(), QString("正在估算剩余时间…"));
        status.stage = ExportStage::processing;
        QCOMPARE(status.title(), QString("正在合成与编码"));
        status.audioOnly = true;
        QCOMPARE(status.title(), QString("正在处理音频"));
        status.remaining = 125;
        QCOMPARE(status.remainingLabel(), QString("预计剩余约 2:05"));
        status.secondsWithoutProgress = 20;
        QCOMPARE(status.remainingLabel(), QString("暂未收到新进度，可继续等待或取消后重试"));
        status.stage = ExportStage::cancelling;
        QCOMPARE(status.remainingLabel(), QString("正在释放导出资源…"));
        QCOMPARE(status.elapsedLabel(), QString("已用时 0:00"));

        // A steady 1 %/s job: no estimate in the first 10 s, then the
        // remainder rounded up to 5 s.
        ExportTimeEstimator estimator;
        std::optional<double> remaining;
        for (int second = 0; second <= 11; ++second) {
            const auto estimate = estimator.sample(second, 0.03 + second * 0.01);
            if (second < 10)
                QVERIFY(!estimate.remaining);
            remaining = estimate.remaining;
            QCOMPARE(estimate.idle, 0.0);
        }
        QCOMPARE(remaining, std::optional(90.0)); // (1 - .14) / .01 = 86, up to 90
        // A stall reports idle time and withholds the estimate.
        auto stalled = estimator.sample(18, 0.14);
        QCOMPARE(stalled.idle, 7.0);
        QVERIFY(!stalled.remaining);
        // A sudden speed change hides the countdown.
        ExportTimeEstimator changing;
        for (int second = 0; second <= 6; ++second)
            changing.sample(second, 0.03 + second * 0.01);
        for (int second = 7; second <= 14; ++second)
            remaining = changing.sample(second, 0.09 + (second - 6) * 0.04).remaining;
        QVERIFY(!remaining);
    }
    void progressCoalescerKeepsTheNewestValue() {
        ExportProgressCoalescer coalescer;
        QVERIFY(coalescer.submit(.1));
        QVERIFY(!coalescer.submit(.2));
        QVERIFY(!coalescer.submit(7)); // clamped
        QCOMPARE(coalescer.takePendingForDelivery(), std::optional(1.0));
        QVERIFY(!coalescer.takePendingForDelivery());
        QVERIFY(coalescer.submit(std::nan("")));
        QCOMPARE(coalescer.latestValue(), std::optional(0.0));
        coalescer.invalidate();
        QVERIFY(!coalescer.submit(.5));
        QVERIFY(!coalescer.takePendingForDelivery());
    }
    void cameraCutContinuityAndWatchdog() {
        using ExportCameraCutContinuity::frame;
        QCOMPARE(frame<int>(1, 2), std::optional(2));
        QCOMPARE(frame<int>(1, std::nullopt), std::optional(1));
        QCOMPARE(frame<int>(std::nullopt, std::nullopt), std::optional<int>());

        std::atomic_int stalls = 0;
        {
            ExportActivityWatchdog alive([&] { ++stalls; }, 0.4);
            for (int i = 0; i < 8; ++i) {
                QTest::qSleep(100);
                alive.recordProgress();
            }
        }
        QCOMPARE(stalls.load(), 0);
        ExportActivityWatchdog stalled([&] { ++stalls; }, 0.2);
        QTRY_COMPARE_WITH_TIMEOUT(stalls.load(), 1, 3000);
        QTest::qSleep(300);
        QCOMPARE(stalls.load(), 1); // reported once
    }
    void errorsCarryTheOriginalMessages() {
        const ExportError missing(ExportError::Kind::missingAssetFile,
                                  ExportAssetRole::cameraRecording, {}, "C:/a.mp4");
        QCOMPARE(missing.message(), QString("摄像头素材不存在：C:/a.mp4。请恢复或重新定位素材后再导出。"));
        QCOMPARE(ExportError(ExportError::Kind::missingMediaTrack, ExportAssetRole::microphoneRecording,
                             ExportMediaKind::audio)
                     .message(),
                 QString("麦克风素材中没有可用的音频轨，导出已停止以避免静默丢失内容。"));
        QCOMPARE(ExportError::failed("x").message(), QString("导出失败：x"));
        QCOMPARE(EditorExportRequestError(EditorExportRequestError::Kind::invalidOutputRange).message(),
                 QString("所选片段已经变化，无法确定有效的导出范围。请重新选择片段。"));
    }

    // MARK: - Request builder

    void requestBuilderFreezesAValidatedSnapshot() {
        if (m_source.isEmpty())
            QSKIP("ffmpeg is required to author the export fixtures");
        auto prepared = prepare(m_source);
        const auto output = m_folder.filePath("request.mp4");
        const auto request = requestFor(prepared, output);
        QCOMPARE(request.assets.source.path, QDir::cleanPath(m_source));
        QVERIFY(!request.assets.camera && !request.assets.wallpaper);
        QCOMPARE(request.outputPath, QDir::cleanPath(output));
        QVERIFY(qAbs(request.mediaPlan->primary.outputDuration() - 2) < .05);

        using K = EditorExportRequestError::Kind;
        const auto failure = [&](auto &&call) -> std::optional<K> {
            try {
                call();
            } catch (const EditorExportRequestError &error) {
                return error.kind();
            }
            return std::nullopt;
        };
        QCOMPARE(failure([&] {
                     EditorExportRequestBuilder::make("other", 1, prepared.project, prepared.media,
                                                      std::nullopt, {}, output);
                 }),
                 std::optional(K::editorSessionMismatch));
        QCOMPARE(failure([&] {
                     EditorExportRequestBuilder::make("export", 2, prepared.project, prepared.media,
                                                      std::nullopt, {}, output);
                 }),
                 std::optional(K::mediaGenerationMismatch));
        QCOMPARE(failure([&] { requestFor(prepared, m_folder.filePath("wrong.m4a")); }),
                 std::optional(K::invalidOutputURL));
        QCOMPARE(failure([&] { requestFor(prepared, m_source); }),
                 std::optional(K::outputCollidesWithInput));
        QCOMPARE(failure([&] {
                     requestFor(prepared, output, ExportOutputKind::video, MediaTimeRange{1.5, 1});
                 }),
                 std::optional(K::invalidOutputRange));
        // A range inside float noise of the end is clamped, not rejected.
        const auto ranged = requestFor(prepared, output, ExportOutputKind::video,
                                       MediaTimeRange{0.5, request.mediaPlan->primary.outputDuration() - 0.5});
        QVERIFY(ranged.outputRange.has_value());
        // An image background must name its file.
        auto withImage = prepared;
        withImage.project.canvas.backgroundSource.kind = BackgroundSource::Kind::projectImage;
        QCOMPARE(failure([&] { requestFor(withImage, output); }),
                 std::optional(K::missingAssetReference));
        // A sticker clip needs its image.
        auto withSticker = prepared;
        StickerClip sticker;
        sticker.relativePath = "stickers/a.png";
        withSticker.project.timeline.stickerClips.push_back(sticker);
        QCOMPARE(failure([&] { requestFor(withSticker, output); }),
                 std::optional(K::missingAssetReference));
        // The source edited after preparation is a different generation.
        const auto copy = m_folder.filePath("copy.mp4");
        QVERIFY(QFile::copy(m_source, copy));
        auto replaced = prepare(copy);
        {
            QFile file(copy);
            QVERIFY(file.open(QIODevice::Append));
            file.write("tail");
        }
        QCOMPARE(failure([&] { requestFor(replaced, output); }),
                 std::optional(K::assetVersionChanged));
    }

    // MARK: - Real files

    void exportsComposedVideoWithMixedAudio() {
        if (m_source.isEmpty())
            QSKIP("ffmpeg is required to author the export fixtures");
        const auto prepared = prepare(m_source);
        const auto output = m_folder.filePath("full.mp4");
        QVector<double> progress;
        QVector<ExportStage> stages;
        ExportCallbacks callbacks;
        callbacks.progress = [&](double value) { progress << value; };
        callbacks.stage = [&](ExportStage stage) { stages << stage; };
        QElapsedTimer timer;
        timer.start();
        EXPORT_OK(requestFor(prepared, output), callbacks);
        qInfo() << "exported 2 s at 30 fps in" << timer.elapsed() << "ms";
        QCOMPARE(stages, (QVector<ExportStage>{ExportStage::processing, ExportStage::finishing,
                                               ExportStage::finishing}));
        QVERIFY(!progress.isEmpty());
        QCOMPARE(progress.last(), 1.0);
        QVERIFY(std::is_sorted(progress.cbegin(), progress.cend()));
        // No temporary sibling survives a successful export.
        QCOMPARE(QDir(m_folder.path()).entryList({"*.tmp.*"}, QDir::Files | QDir::Hidden).size(), 0);

        const auto probe = MediaAnalyzer::probe(output);
        QVERIFY(probe.video && probe.audio);
        QCOMPARE(probe.video->displaySize, std::optional(QSizeF(640, 360)));
        QVERIFY(qAbs(probe.video->timeRange->duration - 2) < .05);
        QVERIFY(qAbs(probe.audio->timeRange->duration - 2) < .05);
        // The movie header precedes the media data (network-optimized).
        const auto boxes = topLevelBoxes(output);
        QVERIFY2(boxes.indexOf("moov") >= 0 && boxes.indexOf("moov") < boxes.indexOf("mdat"),
                 qPrintable(boxes.join(',')));
        const auto streams = ffprobeStreams(output);
        if (!streams.isEmpty()) {
            QVERIFY2(streams.contains("h264,video,640,360,60"), qPrintable(streams.join('|')));
            QVERIFY2(std::any_of(streams.cbegin(), streams.cend(),
                                 [](const QString &s) { return s.startsWith("aac,audio,48000,2,"); }),
                     qPrintable(streams.join('|')));
        }
        // The composed frame shows the screen card, not black, and the mix
        // carries the recorded tone.
        VideoReader reader(output);
        const auto frame = reader.frameAt(1.0);
        QVERIFY(frame);
        const auto c = centre(frame->image);
        QVERIFY2(c.lightness() > 30, qPrintable(c.name()));
        // The default system volume 0.82 is applied exactly once.
        QVERIFY2(qAbs(rms(output, .5, 1) - .82 * rms(m_source, .5, 1)) < .004,
                 qPrintable(QString::number(rms(output, .5, 1))));
    }
    void cutsAndRangesFollowTheOutputClock() {
        if (m_source.isEmpty())
            QSKIP("ffmpeg is required to author the export fixtures");
        // Red for the first second, blue for the second; keep 0.2-0.6 and
        // 1.3-1.7, so the cut lands at 0.4 s of output.
        const QVector<Segment> segments{{"a", 0.2, 0.4, 1}, {"b", 1.3, 0.4, 1}};
        const auto prepared = prepare(m_colours, segments);
        const auto output = m_folder.filePath("cut.mp4");
        EXPORT_OK(requestFor(prepared, output), {});
        VideoReader reader(output);
        QVERIFY(qAbs(reader.duration() - 0.8) < .05);
        for (const double t : {0.05, 0.35}) {
            const auto c = centre(reader.frameAt(t)->image);
            QVERIFY2(reddish(c), qPrintable(QString("%1 %2").arg(t).arg(c.name())));
        }
        for (const double t : {0.41, 0.75}) {
            const auto c = centre(reader.frameAt(t)->image);
            QVERIFY2(bluish(c), qPrintable(QString("%1 %2").arg(t).arg(c.name())));
        }
        // A ranged export starts the file at zero on the selection.
        const auto ranged = m_folder.filePath("ranged.mp4");
        EXPORT_OK(requestFor(prepared, ranged, ExportOutputKind::video, MediaTimeRange{0.3, 0.3}), {});
        VideoReader rangedReader(ranged);
        QVERIFY(qAbs(rangedReader.duration() - 0.3) < .05);
        QVERIFY(reddish(centre(rangedReader.frameAt(0.02)->image)));
        QVERIFY(bluish(centre(rangedReader.frameAt(0.25)->image)));
        const auto streams = ffprobeStreams(ranged);
        if (!streams.isEmpty())
            QVERIFY2(streams.contains("h264,video,320,180,9"), qPrintable(streams.join('|')));
    }
    void audioOnlyExportWritesAnM4A() {
        if (m_source.isEmpty())
            QSKIP("ffmpeg is required to author the export fixtures");
        const auto prepared = prepare(m_source);
        const auto output = m_folder.filePath("sound.m4a");
        QVector<double> progress;
        ExportCallbacks callbacks;
        callbacks.progress = [&](double value) { progress << value; };
        EXPORT_OK(requestFor(prepared, output, ExportOutputKind::audio), callbacks);
        QCOMPARE(progress.first(), 0.0);
        QCOMPARE(progress.last(), 1.0);
        const auto probe = MediaAnalyzer::probe(output);
        QVERIFY(!probe.video);
        QVERIFY(probe.audio && qAbs(probe.audio->timeRange->duration - 2) < .05);
        QVERIFY2(qAbs(rms(output, .5, 1) - .82 * rms(m_source, .5, 1)) < .004,
                 qPrintable(QString::number(rms(output, .5, 1))));
        // A silent edit has nothing to export.
        auto muted = prepared;
        muted.project.audio.isSystemMuted = true;
        try {
            VideoExporter::performExport(requestFor(muted, m_folder.filePath("muted.m4a"),
                                                    ExportOutputKind::audio),
                                         {}, {});
            QFAIL("expected noAudioToExport");
        } catch (const ExportError &error) {
            QCOMPARE(error.kind(), ExportError::Kind::noAudioToExport);
        }
        QVERIFY(!QFile::exists(m_folder.filePath("muted.m4a")));
    }
    void cancellationKeepsTheExistingFile() {
        if (m_source.isEmpty())
            QSKIP("ffmpeg is required to author the export fixtures");
        const auto prepared = prepare(m_source);
        const auto output = m_folder.filePath("keep.mp4");
        {
            QFile file(output);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("previous export");
        }
        bool cancel = false;
        ExportCallbacks callbacks;
        callbacks.progress = [&](double) { cancel = true; };
        callbacks.cancelled = [&] { return cancel; };
        try {
            VideoExporter::performExport(requestFor(prepared, output), {}, callbacks);
            QFAIL("expected cancellation");
        } catch (const ExportError &error) {
            QCOMPARE(error.kind(), ExportError::Kind::cancelled);
        }
        QFile file(output);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("previous export"));
        QCOMPARE(QDir(m_folder.path()).entryList({"*.tmp.*"}, QDir::Files | QDir::Hidden).size(), 0);
    }
    void exporterPublishesResultsOnTheGuiThread() {
        if (m_source.isEmpty())
            QSKIP("ffmpeg is required to author the export fixtures");
        const auto prepared = prepare(m_source);
        const auto output = m_folder.filePath("exporter.mp4");
        VideoExporter exporter;
        int sounds = 0;
        exporter.setCompletionSound([&] { ++sounds; });
        QSignalSpy finished(&exporter, &VideoExporter::finished);
        exporter.startExport(requestFor(prepared, output));
        QVERIFY(exporter.isExporting());
        exporter.startExport(requestFor(prepared, output)); // ignored while busy
        QVERIFY(finished.wait(60000));
        QVERIFY(!exporter.isExporting());
        QCOMPARE(exporter.errorMessage(), QString());
        QCOMPARE(exporter.lastExportPath(), QDir::cleanPath(output));
        QCOMPARE(exporter.exportProgress(), 1.0);
        QCOMPARE(sounds, 1);
        QCOMPARE(finished.size(), 1);
        exporter.resetResultForNewEditorSession();
        QCOMPARE(exporter.lastExportPath(), QString());

        // A cancelled job reports no error and leaves no file.
        const auto cancelled = m_folder.filePath("cancelled.mp4");
        exporter.startExport(requestFor(prepared, cancelled));
        exporter.cancelExport();
        QCOMPARE(exporter.status().stage, ExportStage::cancelling);
        QVERIFY(finished.wait(60000));
        QCOMPARE(exporter.errorMessage(), QString());
        QCOMPARE(exporter.lastExportPath(), QString());
        QVERIFY(!QFile::exists(cancelled));
        QCOMPARE(sounds, 1);
    }
};
int main(int argc, char **argv) {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    QGuiApplication app(argc, argv);
    ExportTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "ExportTests.moc"
