// Export contracts: the request/file/status policies on the CPU, then real
// MP4 and M4A files rendered from ffmpeg fixtures through the D3D11
// compositor and Media Foundation, inspected by decoding them again.
#include "core/ExportPolicy.h"
#include "export/PreparedVideoCache.h"
#include "export/TimelinePreviewCache.h"
#include "export/VideoExporter.h"
#include "platform/windows/ExportMediaWriter.h"
#include "platform/windows/MediaAnalyzer.h"
#include "platform/windows/PlaybackEngine.h"
#include "platform/windows/TimelinePreviewMedia.h"
#include "render/D3D11ImagePipeline.h"
#include "render/WebView2HtmlRenderer.h"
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

    void multiSegmentCutsTailTrimAndMiddleDeleteExportCleanly() {
        if (m_source.isEmpty())
            QSKIP("ffmpeg is required to author the export fixtures");
        // Multi-segment cut: keep [0.0, 0.45], delete middle [0.45, 0.85], keep [0.85, 1.15],
        // delete [1.15, 1.55], and keep [1.55, 2.00] all the way to EOF.
        const QVector<Segment> segments{
            {"s1", 0.0, 0.45, 1.0}, {"s2", 0.85, 0.30, 1.0}, {"s3", 1.55, 0.45, 1.0}};
        const auto prepared = prepare(m_colours, segments);
        const auto output = m_folder.filePath("multi-cut.mp4");
        EXPORT_OK(requestFor(prepared, output), {});
        {
            VideoReader reader(output);
            QVERIFY2(qAbs(reader.duration() - 1.20) < 0.06,
                     qPrintable(QString::number(reader.duration())));
            // s1 (0..0.45) is red; s2 covers 0.85..1.15 -> output 0.45..0.60 red, 0.60..0.75 blue;
            // s3 (0.75..1.20) is blue.
            QVERIFY(reddish(centre(reader.frameAt(0.10)->image)));
            QVERIFY(reddish(centre(reader.frameAt(0.50)->image)));
            QVERIFY(bluish(centre(reader.frameAt(0.68)->image)));
            QVERIFY(bluish(centre(reader.frameAt(1.10)->image)));
        }

        // Tail-only segment right near EOF (past the last keyframe).
        const QVector<Segment> tailOnly{{"tail", 1.75, 0.25, 1.0}};
        const auto tailPrepared = prepare(m_colours, tailOnly);
        const auto tailOutput = m_folder.filePath("tail-only.mp4");
        EXPORT_OK(requestFor(tailPrepared, tailOutput), {});
        {
            VideoReader reader(tailOutput);
            QVERIFY2(qAbs(reader.duration() - 0.25) < 0.06,
                     qPrintable(QString::number(reader.duration())));
            const auto f = reader.frameAt(0.10);
            QVERIFY(f);
            QVERIFY(bluish(centre(f->image)));
        }

        // Small probe-duration overshoot (<= 0.08 s) is clamped safely in TimelineComposition,
        // while a larger overshoot still throws sliceOutsideSource.
        {
            MediaManifest manifest;
            manifest.screen.relativePath = "media/source.mp4";
            const QVector<Segment> tinyOvershoot{{"a", 0.0, 2.04, 1.0}};
            const ProjectTimelineMediaPlan planTiny(tinyOvershoot, manifest, {0.0, 2.04});
            const auto bundle = buildTimelineComposition(planTiny, {0.0, 2.0}, std::nullopt,
                                                         std::nullopt, std::nullopt);
            QCOMPARE(bundle.primaryVideo.segments().size(), 1);
            QVERIFY(bundle.primaryVideo.segments().first().sourceDuration <= 2.0 + 1e-6);

            const QVector<Segment> hugeOvershoot{{"b", 0.0, 2.25, 1.0}};
            const ProjectTimelineMediaPlan planHuge(hugeOvershoot, manifest, {0.0, 2.25});
            QVERIFY_THROWS_EXCEPTION(
                TimelineCompositionError,
                buildTimelineComposition(planHuge, {0.0, 2.0}, std::nullopt, std::nullopt,
                                         std::nullopt));
        }

        // Deleting the time span covered by a shorter camera clip omits camera gracefully
        // instead of failing with unusableMediaRange.
        const QString shortCam = m_folder.filePath("short-cam.mp4");
        QVERIFY(ffmpeg({"-f", "lavfi", "-i", "color=c=green:s=160x90:r=30:d=0.5", "-c:v", "libx264",
                        "-pix_fmt", "yuv420p", shortCam}));
        {
            Prepared camCut;
            MediaManifest manifest;
            manifest.screen.relativePath = "media/source.mp4";
            manifest.camera = MediaReference{};
            manifest.camera->relativePath = "media/camera.mp4";
            camCut.project.media = manifest;
            // Only keep 1.2..1.8 s of the 2 s source, after the 0.5 s camera ends.
            camCut.project.timeline.sourceSequence.segments = QVector<Segment>{{"after", 1.2, 0.6, 1.0}};
            camCut.project.exportSettings.frameRate = 30;
            EditorMediaRequest req;
            req.editorSessionID = "export";
            req.source = EditorMediaInput::fromPath(m_colours);
            req.camera = EditorMediaInput::fromPath(shortCam);
            req.sourceSequence = camCut.project.timeline.sourceSequence;
            req.mediaManifest = manifest;
            auto payload = prepareTimelinePreviewMedia(req, [] { return false; });
            camCut.media = EditorPreparedMedia{
                1, req, std::make_shared<const EditorPreparedMediaPayload>(std::move(payload))};
            const QString camCutOut = m_folder.filePath("cut-no-cam.mp4");
            EXPORT_OK(requestFor(camCut, camCutOut), {});
            VideoReader reader(camCutOut);
            QVERIFY2(qAbs(reader.duration() - 0.6) < 0.06,
                     qPrintable(QString::number(reader.duration())));
            QVERIFY(bluish(centre(reader.frameAt(0.3)->image)));
        }
    }

    void gpuReadbackNv12MatchesCpuConvertToNv12() {
        D3D11ImagePipeline gpu;
        // Test both even (160x90) and odd (161x91 -> 162x92) dimensions, plus Format_RGB32
        // with zeroed X channel (verifying GPU shader forces alpha = 1).
        for (const QSize srcSize : {QSize(160, 90), QSize(161, 91)}) {
            QImage pattern(srcSize, QImage::Format_RGBA8888);
            for (int y = 0; y < srcSize.height(); ++y) {
                uchar *row = pattern.scanLine(y);
                for (int x = 0; x < srcSize.width(); ++x) {
                    int r = 0, g = 0, b = 0, a = 255;
                    if (y < srcSize.height() / 3) {
                        // Solid colour patches: black, white, red, green, blue, mid-grey.
                        const int band = (x * 6) / srcSize.width();
                        if (band == 1)
                            r = g = b = 255;
                        else if (band == 2)
                            r = 255;
                        else if (band == 3)
                            g = 255;
                        else if (band == 4)
                            b = 255;
                        else if (band == 5)
                            r = g = b = 128;
                    } else if (y < (srcSize.height() * 2) / 3) {
                        // Smooth RGB gradient.
                        r = (x * 255) / std::max(srcSize.width() - 1, 1);
                        g = ((y - srcSize.height() / 3) * 255) / std::max(srcSize.height() / 3, 1);
                        b = 255 - r;
                    } else {
                        // Translucent alpha over black.
                        r = 220;
                        g = 110;
                        b = 60;
                        a = (x * 255) / std::max(srcSize.width() - 1, 1);
                    }
                    row[x * 4 + 0] = uchar(r);
                    row[x * 4 + 1] = uchar(g);
                    row[x * 4 + 2] = uchar(b);
                    row[x * 4 + 3] = uchar(a);
                }
            }
            gpu.beginFrame();
            const GpuImage uploaded = gpu.uploadFrame(pattern);
            const QImage cpuRgba = gpu.readback(uploaded);
            const QSize encoded((srcSize.width() + 1) & ~1, (srcSize.height() + 1) & ~1);
            const size_t nv12Bytes = size_t(encoded.width()) * size_t(encoded.height()) * 3 / 2;
            std::vector<uchar> cpuNv12(nv12Bytes, 0);
            std::vector<uchar> gpuNv12(nv12Bytes, 0);
            convertToNv12(cpuRgba, encoded, cpuNv12.data());
            gpu.readbackNv12(uploaded, encoded, gpuNv12.data());

            int maxDiffY = 0, maxDiffUV = 0;
            double sumDiff = 0;
            const size_t yCount = size_t(encoded.width()) * size_t(encoded.height());
            for (size_t i = 0; i < nv12Bytes; ++i) {
                const int diff = std::abs(int(gpuNv12[i]) - int(cpuNv12[i]));
                sumDiff += diff;
                if (i < yCount)
                    maxDiffY = std::max(maxDiffY, diff);
                else
                    maxDiffUV = std::max(maxDiffUV, diff);
            }
            const double meanDiff = sumDiff / double(nv12Bytes);
            QVERIFY2(maxDiffY <= 2,
                     qPrintable(QString("Y maxDiff=%1 for %2x%3")
                                    .arg(maxDiffY)
                                    .arg(srcSize.width())
                                    .arg(srcSize.height())));
            QVERIFY2(maxDiffUV <= 2,
                     qPrintable(QString("UV maxDiff=%1 for %2x%3")
                                    .arg(maxDiffUV)
                                    .arg(srcSize.width())
                                    .arg(srcSize.height())));
            QVERIFY2(meanDiff < 0.5, qPrintable(QString("meanDiff=%1").arg(meanDiff)));
        }

        // Format_RGB32 with X byte explicitly zeroed must render as opaque (alpha = 1).
        QImage rgb32(64, 64, QImage::Format_RGB32);
        for (int y = 0; y < rgb32.height(); ++y) {
            uchar *row = rgb32.scanLine(y);
            for (int x = 0; x < rgb32.width(); ++x) {
                row[x * 4 + 0] = 40;  // B
                row[x * 4 + 1] = 180; // G
                row[x * 4 + 2] = 220; // R
                row[x * 4 + 3] = 0;   // X byte zeroed (as MF RGB32 often leaves it)
            }
        }
        gpu.beginFrame();
        const QImage out = gpu.readback(gpu.uploadFrame(rgb32));
        const QColor px = out.pixelColor(32, 32);
        QCOMPARE(px.alpha(), 255);
        QVERIFY(qAbs(px.red() - 220) <= 2);
        QVERIFY(qAbs(px.green() - 180) <= 2);
        QVERIFY(qAbs(px.blue() - 40) <= 2);
    }

    void fastCopyAndDirectCopyRawBypassReencoding() {
        if (m_source.isEmpty())
            QSKIP("ffmpeg is required to author the export fixtures");

        // 1. Auto fast-copy when no edits, no canvas styling, and 1.0 audio volume.
        auto clean = prepare(m_source);
        clean.project.canvas.padding = 0;
        clean.project.canvas.cornerRadius = 0;
        clean.project.canvas.borderWidth = 0;
        clean.project.canvas.shadowStrength = 0;
        clean.project.audio.systemVolume = 1.0;
        clean.project.exportSettings.resolution = CanvasResolution::source;
        clean.project.exportSettings.frameRate = 30;
        clean.project.exportSettings.videoCodec = ExportVideoCodec::h264;

        DirectExportJob job;
        job.project = clean.project;
        job.plan = std::make_shared<const ProjectTimelineMediaPlan>(clean.media.plan());
        job.sourcePath = m_source;
        job.canvasSize = QSize(640, 360);
        job.frameRate = 30;
        const auto srcProbe = MediaAnalyzer::probe(m_source);
        job.composition = buildTimelineComposition(*job.plan, *srcProbe.video->timeRange,
                                                   srcProbe.audio->timeRange, std::nullopt,
                                                   std::nullopt);
        QVERIFY(DirectExportPipeline::canFastCopy(job));

        // Disqualifiers flip canFastCopy to false.
        {
            auto withPad = job;
            withPad.project.canvas.padding = 24;
            QVERIFY(!DirectExportPipeline::canFastCopy(withPad));
            auto withCrop = job;
            withCrop.project.canvas.crop.width = 0.8;
            QVERIFY(!DirectExportPipeline::canFastCopy(withCrop));
            auto withVol = job;
            withVol.project.audio.systemVolume = 0.82;
            QVERIFY(!DirectExportPipeline::canFastCopy(withVol));
            auto withCut = job;
            withCut.project.timeline.sourceSequence.segments = QVector<Segment>{{"a", 0, 1, 1}};
            QVERIFY(!DirectExportPipeline::canFastCopy(withCut));
            auto withSub = job;
            withSub.project.timeline.subtitleCues.push_back(SubtitleCue{});
            QVERIFY(!DirectExportPipeline::canFastCopy(withSub));
            auto withHevc = job;
            withHevc.project.exportSettings.videoCodec = ExportVideoCodec::hevc;
            QVERIFY(!DirectExportPipeline::canFastCopy(withHevc));
            auto withRange = job;
            withRange.outputRange = MediaTimeRange{0.0, 1.0};
            QVERIFY(!DirectExportPipeline::canFastCopy(withRange));
        }

        const QString autoFastOut = m_folder.filePath("auto-fast.mp4");
        QVector<double> fastProgress;
        ExportCallbacks fastCb;
        fastCb.progress = [&](double v) { fastProgress << v; };
        EXPORT_OK(requestFor(clean, autoFastOut), fastCb);
        QVERIFY(!fastProgress.isEmpty());
        QCOMPARE(fastProgress.last(), 1.0);
        const auto autoBoxes = topLevelBoxes(autoFastOut);
        QVERIFY2(autoBoxes.indexOf("moov") >= 0 && autoBoxes.indexOf("moov") < autoBoxes.indexOf("mdat"),
                 qPrintable(autoBoxes.join(',')));
        // Exact source audio level preserved (no 0.82x re-mix).
        QVERIFY2(qAbs(rms(autoFastOut, 0.5, 1.0) - rms(m_source, 0.5, 1.0)) < 0.002,
                 qPrintable(QString::number(rms(autoFastOut, 0.5, 1.0))));

        // 2. Explicit directCopyRaw bypasses default editor canvas padding/volume/re-encoding.
        const auto styled = prepare(m_source); // default padding=100, systemVolume=0.82
        auto rawReq = requestFor(styled, m_folder.filePath("direct-raw.mp4"));
        rawReq.directCopyRaw = true;
        EXPORT_OK(rawReq, {});
        const auto rawProbe = MediaAnalyzer::probe(rawReq.outputPath);
        QVERIFY(rawProbe.video && rawProbe.audio);
        QCOMPARE(rawProbe.video->displaySize, std::optional(QSizeF(640, 360)));
        const auto rawBoxes = topLevelBoxes(rawReq.outputPath);
        QVERIFY2(rawBoxes.indexOf("moov") >= 0 && rawBoxes.indexOf("moov") < rawBoxes.indexOf("mdat"),
                 qPrintable(rawBoxes.join(',')));
        QVERIFY2(qAbs(rms(rawReq.outputPath, 0.5, 1.0) - rms(m_source, 0.5, 1.0)) < 0.002,
                 qPrintable(QString::number(rms(rawReq.outputPath, 0.5, 1.0))));
        QCOMPARE(QDir(m_folder.path()).entryList({"*.tmp.*"}, QDir::Files | QDir::Hidden).size(), 0);

        // 3. copyRawSource respects cancellation cleanly.
        const QString cancelledRaw = m_folder.filePath("cancelled-raw.mp4");
        ExportCallbacks cancelCb;
        cancelCb.cancelled = [] { return true; };
        try {
            DirectExportPipeline::copyRawSource(m_source, cancelledRaw, cancelCb);
            QFAIL("expected cancellation");
        } catch (const ExportError &error) {
            QCOMPARE(error.kind(), ExportError::Kind::cancelled);
        }
        QVERIFY(!QFile::exists(cancelledRaw));
    }

    void phase11PreparedVideoCacheContract() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // 1. Fingerprint determinism and sensitivity.
        ExportFingerprintInput a;
        a.sourcePath = QStringLiteral("C:/demo/project.dogsc");
        a.sourceSize = 102400;
        a.sourceMtimeMs = 1700000000000LL;
        a.trimStart = 0.0;
        a.trimEnd = 12.5;
        a.codec = QStringLiteral("h264");
        a.width = 1920;
        a.height = 1080;
        a.fps = 60;
        a.quality = QStringLiteral("high");
        a.timelineDigest = QStringLiteral("rev-1");

        const QString fp1 = PreparedVideoCache::computeFingerprint(a);
        const QString fp1Again = PreparedVideoCache::computeFingerprint(a);
        QCOMPARE(fp1, fp1Again);
        QCOMPARE(fp1.size(), 64);

        auto b = a;
        b.fps = 120;
        QVERIFY(PreparedVideoCache::computeFingerprint(b) != fp1);

        auto c = a;
        c.codec = QStringLiteral("hevc");
        QVERIFY(PreparedVideoCache::computeFingerprint(c) != fp1);

        auto d = a;
        d.timelineDigest = QStringLiteral("rev-2");
        QVERIFY(PreparedVideoCache::computeFingerprint(d) != fp1);

        // 2. Store + lookup + atomic content preservation.
        PreparedVideoCache cache(tempDir.filePath(QStringLiteral("export-cache")));
        QCOMPARE(cache.entryCount(), 0);
        QCOMPARE(cache.totalBytes(), 0);
        QVERIFY(!cache.lookup(fp1).has_value());

        const QString src1 = tempDir.filePath(QStringLiteral("src1.mp4"));
        const QString src2 = tempDir.filePath(QStringLiteral("src2.mp4"));
        const QString src3 = tempDir.filePath(QStringLiteral("src3.mp4"));
        auto writeBlob = [](const QString &path, int bytes, char fill) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QByteArray(bytes, fill));
        };
        writeBlob(src1, 4096, 'A');
        writeBlob(src2, 4096, 'B');
        writeBlob(src3, 4096, 'C');

        const QString stored1 = cache.store(fp1, src1, 1024 * 1024);
        QVERIFY(!stored1.isEmpty());
        QCOMPARE(cache.entryCount(), 1);
        QCOMPARE(cache.totalBytes(), 4096);

        const auto hit1 = cache.lookup(fp1);
        QVERIFY(hit1.has_value());
        QCOMPARE(*hit1, stored1);

        // 3. LRU eviction keeps most recently used entries under maxBytes.
        const QString fp2 = PreparedVideoCache::computeFingerprint(b);
        const QString fp3 = PreparedVideoCache::computeFingerprint(c);
        QThread::msleep(20);
        QVERIFY(!cache.store(fp2, src2, 1024 * 1024).isEmpty());
        QThread::msleep(20);
        // Touch fp1 so fp2 becomes the oldest.
        QVERIFY(cache.lookup(fp1).has_value());
        QThread::msleep(20);
        // Limit to 8192 bytes: storing fp3 (4096) should evict fp2 and retain fp1 + fp3.
        QVERIFY(!cache.store(fp3, src3, 8192).isEmpty());
        QCOMPARE(cache.entryCount(), 2);
        QCOMPARE(cache.totalBytes(), 8192);
        QVERIFY(cache.lookup(fp1).has_value());
        QVERIFY(!cache.lookup(fp2).has_value());
        QVERIFY(cache.lookup(fp3).has_value());

        // 4. Clear & byte formatting.
        QVERIFY(cache.clear());
        QCOMPARE(cache.entryCount(), 0);
        QCOMPARE(cache.totalBytes(), 0);
        QCOMPARE(PreparedVideoCache::formatByteSize(0), QStringLiteral("0 B"));
        QVERIFY(PreparedVideoCache::formatByteSize(2048).contains(QStringLiteral("KB")));
        QVERIFY(PreparedVideoCache::formatByteSize(5LL * 1024 * 1024).contains(QStringLiteral("MB")));
    }

    void phase12SpanSplitAndSegmentCacheReuseContract() {
        // 1. PreparedVideoSpan::split produces 10s GOP spans and folds tiny < 1s tails.
        const auto spans25 = PreparedVideoSpan::split(25.0, 30);
        QCOMPARE(spans25.size(), 3);
        QCOMPARE(spans25[0].firstFrame, 0);
        QCOMPARE(spans25[0].frameCount, 300);
        QCOMPARE(spans25[1].firstFrame, 300);
        QCOMPARE(spans25[1].frameCount, 300);
        QCOMPARE(spans25[2].firstFrame, 600);
        QCOMPARE(spans25[2].frameCount, 150);

        const auto spansTail = PreparedVideoSpan::split(20.2, 30);
        QCOMPARE(spansTail.size(), 2);
        QCOMPARE(spansTail[0].frameCount, 300);
        QCOMPARE(spansTail[1].frameCount, 306);

        // 2. Modifying an overlay/subtitle strictly inside Span 1 ([10s..20s]) leaves
        //    Span 0's fingerprint IDENTICAL while changing Span 1's fingerprint.
        const auto spans20 = PreparedVideoSpan::split(20.0, 30);
        QCOMPARE(spans20.size(), 2);

        RecorderProject projA;
        projA.exportSettings.frameRate = 30;
        SubtitleCue cue0;
        cue0.timing = OverlayTiming{1.0, 3.0};
        cue0.text = QStringLiteral("第一段字幕");
        projA.timeline.subtitleCues.push_back(cue0);

        RecorderProject projB = projA;
        SubtitleCue cue1;
        cue1.timing = OverlayTiming{12.0, 3.0};
        cue1.text = QStringLiteral("第二段新增字幕");
        projB.timeline.subtitleCues.push_back(cue1);
        ScreenEffectClip fx1;
        fx1.startTime = 11.5;
        fx1.duration = 4.0;
        projB.timeline.screenEffectClips.push_back(fx1);

        auto makeSpanFp = [&](const RecorderProject &p, const PreparedVideoSpan &sp) {
            SpanFingerprintInput in;
            in.sourcePath = QStringLiteral("C:/demo/source.mp4");
            in.sourceSize = 512000;
            in.sourceMtimeMs = 1700000000000LL;
            in.span = sp;
            in.width = 64;
            in.height = 36;
            in.fps = 30;
            in.codec = QStringLiteral("h264");
            in.quality = QStringLiteral("high");
            in.spanSceneDigest = PreparedVideoCache::computeProjectSpanDigest(p, sp);
            return PreparedVideoCache::computeSpanFingerprint(in);
        };

        const QString fpA0 = makeSpanFp(projA, spans20[0]);
        const QString fpA1 = makeSpanFp(projA, spans20[1]);
        const QString fpB0 = makeSpanFp(projB, spans20[0]);
        const QString fpB1 = makeSpanFp(projB, spans20[1]);
        QCOMPARE(fpA0, fpB0);
        QVERIFY(fpA1 != fpB1);

        // 3. Storing & loading span frames produces 1 HIT (Span 0) + 1 MISS (Span 1)
        //    when only Span 1 changes, and LRU prune/clear accounts for .dspan files.
        QTemporaryDir cacheDir;
        QVERIFY(cacheDir.isValid());
        PreparedVideoCache cache(cacheDir.filePath(QStringLiteral("spans-root")));

        const int w = 64, h = 36;
        const int nv12Size = w * h * 3 / 2;
        QVector<QByteArray> dummySpan0(spans20[0].frameCount, QByteArray(nv12Size, char(0x40)));
        QVector<QByteArray> dummySpan1(spans20[1].frameCount, QByteArray(nv12Size, char(0x80)));
        QVERIFY(cache.storeSpanFrames(fpA0, w, h, 30, dummySpan0, 64 * 1024 * 1024));
        QVERIFY(cache.storeSpanFrames(fpA1, w, h, 30, dummySpan1, 64 * 1024 * 1024));
        QCOMPARE(cache.entryCount(), 2);
        QVERIFY(cache.totalBytes() > 0);

        ExportSpanCacheStats stats;
        stats.totalSpans = 2;
        const auto hit0 = cache.loadSpanFrames(fpB0, w, h, spans20[0].frameCount);
        const auto hit1 = cache.loadSpanFrames(fpB1, w, h, spans20[1].frameCount);
        if (hit0.has_value())
            ++stats.cachedSpanHits;
        else
            ++stats.renderedSpanMisses;
        if (hit1.has_value())
            ++stats.cachedSpanHits;
        else
            ++stats.renderedSpanMisses;

        QCOMPARE(stats.cachedSpanHits, 1);
        QCOMPARE(stats.renderedSpanMisses, 1);
        QCOMPARE(hit0->size(), spans20[0].frameCount);
        QCOMPARE(hit0->first().size(), nv12Size);

        // LRU prune & clear account for .dspan files.
        QVERIFY(cache.clear());
        QCOMPARE(cache.entryCount(), 0);
        QCOMPARE(cache.totalBytes(), 0);
    }

    void phase14PreRenderReuseRatioCancelRetentionAndProjectPruneContract() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        PreparedVideoCache cache(dir.path());

        // 1. Subtitle-independent HTML motion frame disk cache & playbackRate-aware cache key.
        const QString html = QStringLiteral("<html><body><h1>Motion</h1></body></html>");
        const QString key1x = WebView2HtmlRenderer::makeCacheKey(html, 640, 360, 1.25, 1.0);
        const QString key2x = WebView2HtmlRenderer::makeCacheKey(html, 640, 360, 1.25, 2.0);
        QVERIFY(key1x != key2x);

        const QString motionFp =
            PreparedVideoCache::computeMotionFrameFingerprint(html, 64, 36, 0.5, 1.0);
        QCOMPARE(motionFp,
                 PreparedVideoCache::computeMotionFrameFingerprint(html, 64, 36, 0.5, 1.0));
        QVERIFY(motionFp !=
                PreparedVideoCache::computeMotionFrameFingerprint(html, 64, 36, 0.5, 2.0));

        QImage motionImg(64, 36, QImage::Format_ARGB32_Premultiplied);
        motionImg.fill(QColor(0x22, 0xC5, 0x5E, 0xFF));
        const QString tagA = PreparedVideoCache::projectTagForPackage(QStringLiteral("C:/proj/A.dogsc"));
        const QString tagB = PreparedVideoCache::projectTagForPackage(QStringLiteral("C:/proj/B.dogsc"));
        QVERIFY(tagA != tagB);

        QVERIFY(cache.storeMotionFrame(motionFp, motionImg, 64 * 1024 * 1024, tagA));
        QVERIFY(cache.hasMotionFrame(motionFp));
        const auto loadedMotion = cache.loadMotionFrame(motionFp);
        QVERIFY(loadedMotion.has_value());
        QCOMPARE(loadedMotion->size(), QSize(64, 36));

        // 2. Per-project tagging & "清理其他项目" selective pruning + cancel retention.
        const int w = 64, h = 36;
        const int nv12Size = w * h * 3 / 2;
        QVector<QByteArray> spanFrames(15, QByteArray(nv12Size, char(0x55)));
        QVERIFY(cache.storeSpanFrames(QStringLiteral("span_proj_a_0"), w, h, 30, spanFrames,
                                      64 * 1024 * 1024, tagA));
        QVERIFY(cache.storeSpanFrames(QStringLiteral("span_proj_b_0"), w, h, 30, spanFrames,
                                      64 * 1024 * 1024, tagB));
        QVERIFY(cache.hasSpan(QStringLiteral("span_proj_a_0")));
        QVERIFY(cache.hasSpan(QStringLiteral("span_proj_b_0")));
        QVERIFY(cache.otherProjectsBytes(tagA) > 0);

        const qint64 freed = cache.clearOtherProjects(tagA);
        QVERIFY(freed > 0);
        QVERIFY(cache.hasSpan(QStringLiteral("span_proj_a_0")));
        QVERIFY(cache.hasMotionFrame(motionFp));
        QVERIFY(!cache.hasSpan(QStringLiteral("span_proj_b_0")));
        QCOMPARE(cache.otherProjectsBytes(tagA), 0);
        // Disk space guard works cleanly on temp dir (1 byte threshold always passes).
        QVERIFY(cache.hasEnoughDiskSpace(1));

        // 3. TimelinePreviewCache selective range pre-render & visual edit invalidation.
        RecorderProject project;
        project.timeline.sourceSequence.segments =
            QVector<Segment>{{QStringLiteral("seg-1"), 0.0, 20.0, 1.0}};
        ZoomClip z;
        z.id = QStringLiteral("z1");
        z.startTime = 2.0;
        z.endTime = 6.0;
        z.scale = 1.5;
        project.timeline.zoomClips = {z};

        TimelinePreviewCache previewCache(dir.path());
        const QString fp0 = TimelinePreviewCache::computeRangeFingerprint(project, 2.0, 6.0);
        previewCache.beginRange(2.0, 6.0, fp0, 0.25);
        QVERIFY(previewCache.hasInProgressRange());
        QVERIFY(!previewCache.hasReadyFrameAt(4.0));
        previewCache.markRangeReady(2.0, 6.0, fp0, tagA);
        QVERIFY(!previewCache.hasInProgressRange());
        QVERIFY(previewCache.hasReadyFrameAt(4.0));
        QCOMPARE(previewCache.rangesForProject().size(), 1);

        // Unrelated edit outside [2..6s] does not invalidate [2..6s].
        ZoomClip zLate;
        zLate.id = QStringLiteral("z2");
        zLate.startTime = 12.0;
        zLate.endTime = 15.0;
        zLate.scale = 1.8;
        project.timeline.zoomClips.append(zLate);
        QCOMPARE(previewCache.invalidateStaleRanges(project), 0);
        QVERIFY(previewCache.hasReadyFrameAt(4.0));

        // Visual edit inside [2..6s] invalidates the cached range.
        project.timeline.zoomClips[0].scale = 2.2;
        QCOMPARE(previewCache.invalidateStaleRanges(project), 1);
        QVERIFY(!previewCache.hasReadyFrameAt(4.0));
        QCOMPARE(previewCache.rangesForProject().size(), 0);
    }

    void preparedVideoCacheReadsReadOnlyEntriesAndWritesMetaAtomically() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString cacheDir = dir.filePath(QStringLiteral("ro-cache"));
        PreparedVideoCache cache(cacheDir);
        const QString tag = PreparedVideoCache::projectTagForPackage(QStringLiteral("C:/proj/RO.dogsc"));
        auto readMeta = [](const QString &entryPath) -> QString {
            QFile mf(entryPath + QStringLiteral(".meta"));
            return mf.open(QIODevice::ReadOnly) ? QString::fromUtf8(mf.readAll()).trimmed()
                                                : QString{};
        };

        // 1. Store regular cache entry + .meta, make it read-only, verify lookup() succeeds.
        const QString srcFile = dir.filePath(QStringLiteral("rendered.mp4"));
        {
            QFile f(srcFile);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(QByteArray("mp4-payload")), qint64(11));
        }
        const QString videoFp = QStringLiteral("ro_video_fp_001");
        const QString entryPath = cache.store(videoFp, srcFile, 64 * 1024 * 1024, tag);
        QVERIFY(!entryPath.isEmpty());
        QCOMPARE(readMeta(entryPath), tag);
        QVERIFY(QFile::setPermissions(entryPath, QFileDevice::ReadOwner | QFileDevice::ReadUser |
                                                     QFileDevice::ReadGroup | QFileDevice::ReadOther));
        QCOMPARE(cache.lookup(videoFp), std::optional<QString>(entryPath));

        // 2. Store motion frame, make it read-only, verify loadMotionFrame() succeeds.
        QImage motionImg(32, 18, QImage::Format_ARGB32_Premultiplied);
        motionImg.fill(QColor(0x3B, 0x82, 0xF6, 0xFF));
        const QString motionFp = QStringLiteral("ro_motion_fp_001");
        QVERIFY(cache.storeMotionFrame(motionFp, motionImg, 64 * 1024 * 1024, tag));
        const QString motionPath = cache.motionEntryPathFor(motionFp);
        QCOMPARE(readMeta(motionPath), tag);
        QVERIFY(QFile::setPermissions(motionPath, QFileDevice::ReadOwner | QFileDevice::ReadUser |
                                                      QFileDevice::ReadGroup | QFileDevice::ReadOther));
        const auto loadedMotion = cache.loadMotionFrame(motionFp);
        QVERIFY(loadedMotion.has_value());
        QCOMPARE(loadedMotion->size(), QSize(32, 18));

        // 3. Store span frames, make it read-only, verify loadSpanFrames() succeeds.
        const int w = 32, h = 18;
        const int nv12Size = w * h * 3 / 2;
        QVector<QByteArray> spanFrames(4, QByteArray(nv12Size, char(0x33)));
        const QString spanFp = QStringLiteral("ro_span_fp_001");
        QVERIFY(cache.storeSpanFrames(spanFp, w, h, 30, spanFrames, 64 * 1024 * 1024, tag));
        const QString spanPath = cache.spanEntryPathFor(spanFp);
        QCOMPARE(readMeta(spanPath), tag);
        QVERIFY(QFile::setPermissions(spanPath, QFileDevice::ReadOwner | QFileDevice::ReadUser |
                                                    QFileDevice::ReadGroup | QFileDevice::ReadOther));
        const auto loadedSpan = cache.loadSpanFrames(spanFp, w, h, 4);
        QVERIFY(loadedSpan.has_value());
        QCOMPARE(loadedSpan->size(), 4);
        QCOMPARE(cache.otherProjectsBytes(tag), qint64(0));

        // Restore write permissions so QTemporaryDir cleans up cleanly on Windows.
        const auto rw = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadUser |
                        QFileDevice::WriteUser;
        QFile::setPermissions(entryPath, rw);
        QFile::setPermissions(motionPath, rw);
        QFile::setPermissions(spanPath, rw);
    }
};
int main(int argc, char **argv) {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    QGuiApplication app(argc, argv);
    ExportTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "ExportTests.moc"
