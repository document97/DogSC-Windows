#include "core/AutoZoomPlanner.h"
#include "storage/ProjectOpening.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>
using namespace dogsc;
namespace {
void write(const QString &path, const QByteArray &bytes) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        throw std::runtime_error("fixture directory failed");
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size())
        throw std::runtime_error("fixture write failed");
}
QByteArray read(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        throw std::runtime_error("fixture read failed");
    return f.readAll();
}
QJsonObject manifest(const QString &state = "recording") {
    return {{"state", state},
            {"updatedAt", "2026-10-09T00:00:00Z"},
            {"screenFile", "media/screen-0001.mp4"},
            {"targetFrameRate", 60},
            {"containerMode", "fragmented-mp4"},
            {"fragmentIntervalSeconds", 2},
            {"screenFileSize", 999999}};
}
} // namespace
class OpeningTests : public QObject {
    Q_OBJECT
  private slots:
    void recoveryUsesActualBytesAndStrictSchemaRatherThanCachedSize() {
        QTemporaryDir folder;
        const auto s = ProjectStore::createSession(folder.path(), "recovery");
        const auto save = [&](const QJsonObject &o) {
            write(s.recoveryManifestPath(), QJsonDocument(o).toJson());
        };
        save(manifest());
        QVERIFY(!ProjectStore::isRecoverableProject(s.packagePath));
        write(s.screenRecordingPath(), QByteArray(1024, 's'));
        QCOMPARE(ProjectStore::recoveryManifest(s.packagePath)->fileSize, 1024);
        QVERIFY(!ProjectStore::isRecoverableProject(s.packagePath));
        write(s.screenRecordingPath(), QByteArray(1025, 's'));
        for (const auto &state : {"recording", "paused", "failed"}) {
            save(manifest(state));
            QVERIFY(ProjectStore::isRecoverableProject(s.packagePath));
        }
        save(manifest("finished"));
        QVERIFY(!ProjectStore::isRecoverableProject(s.packagePath));
        auto o = manifest();
        o.remove("targetFrameRate");
        save(o);
        QVERIFY(!ProjectStore::recoveryManifest(s.packagePath));
        o = manifest();
        o["receivedFrames"] = 1.5;
        save(o);
        QVERIFY(!ProjectStore::recoveryManifest(s.packagePath));
        o = manifest();
        o["screenFile"] = "../outside.mp4";
        save(o);
        QVERIFY(!ProjectStore::recoveryManifest(s.packagePath));
        o = manifest();
        o["systemAudioDiagnostics"] = QJsonObject{{"receivedSampleBuffers", 2}};
        save(o);
        QVERIFY(!ProjectStore::recoveryManifest(s.packagePath));
        QJsonObject camera;
        for (const auto &key :
             {"receivedFrames", "appendedFrames", "systemLateDrops", "systemOutOfBufferDrops",
              "systemDiscontinuityDrops", "systemUnknownDrops", "encoderBackpressureDrops",
              "nonMonotonicTimestampDrops", "normalizedFrames", "formatChanges", "elapsed",
              "maximumFrameInterval"})
            camera[key] = 0;
        o = manifest();
        o["cameraDiagnostics"] = camera;
        save(o);
        const auto info = ProjectStore::recoveryManifest(s.packagePath);
        QVERIFY(info && info->cameraDiagnostics);
        QCOMPARE(info->cameraDiagnostics->value("invalidSampleDrops").toInt(), 0);
        camera["initialPixelFormat"] = -1;
        o["cameraDiagnostics"] = camera;
        save(o);
        QVERIFY(!ProjectStore::recoveryManifest(s.packagePath));
    }
    void openingRelocatesOnlyWithinAllowedDirectoriesAndDoesNotRewriteTheFile() {
        QTemporaryDir folder;
        const auto s = ProjectStore::createSession(folder.path(), "open");
        RecorderProject p;
        p.media = MediaManifest{};
        p.media->screen.relativePath = "old/screen.mp4";
        p.media->pointerEvents = MediaReference{"old/pointer.jsonl"};
        p.canvas.backgroundSource = {BackgroundSource::Kind::projectImage, "old/bg.png"};
        StickerClip sticker;
        sticker.relativePath = "old/sticker.png";
        p.timeline.stickerClips = {sticker};
        write(s.recordingPath("media/nested/screen.mp4"), "media fixture");
        write(s.recordingPath("assets/bg.png"), "background fixture");
        write(s.recordingPath("assets/sticker.png"), "sticker fixture");
        ProjectStore::savePointerEvents({{.5, {.2, .4}, "move", {}, {}}}, s);
        ProjectStore::saveProject(p, s);
        const auto bytes = read(s.recordingPath("project.json"));
        const auto opened =
            ProjectOpenSnapshot::load(s.recordingPath("project.json"), folder.path());
        QCOMPARE(opened.normalizedPath, s.packagePath);
        QVERIFY(!opened.isSaved);
        QCOMPARE(opened.project.media->screen.relativePath, QString("media/nested/screen.mp4"));
        QCOMPARE(opened.project.media->pointerEvents->relativePath,
                 QString("events/pointer.jsonl"));
        QCOMPARE(opened.project.canvas.backgroundSource.value, QString("assets/bg.png"));
        QCOMPARE(opened.project.timeline.stickerClips[0].relativePath,
                 QString("assets/sticker.png"));
        QCOMPARE(opened.warnings, QStringList{"已在项目包内安全重新定位 4 项素材。"});
        QCOMPARE(opened.pointerEvents.size(), 1);
        QVERIFY(!opened.recordingPath.isEmpty());
        QCOMPARE(read(s.recordingPath("project.json")), bytes);
        QVERIFY(!ProjectStore::isWorkingProject(s.packagePath, folder.path() + "-suffix"));
        QVERIFY(!ProjectStore::isWorkingProject(s.packagePath, {}));
        QVERIFY(ProjectOpenSnapshot::load(s.packagePath, folder.path() + "-other").isSaved);
        // The same filename in two safe locations is deliberately ambiguous.
        write(s.recordingPath("media/other/screen.mp4"), "second fixture");
        const auto ambiguous = ProjectOpenSnapshot::load(s.packagePath, folder.path());
        QCOMPARE(ambiguous.project.media->screen.relativePath, QString("old/screen.mp4"));
        QVERIFY(ambiguous.recordingPath.isEmpty());
        QVERIFY(ambiguous.warnings.contains("项目引用的主录屏素材不存在或路径无效。"));
    }
    void cameraProxyIsRevertedOnlyWhenTheUntouchedRecordingExists() {
        QTemporaryDir folder;
        const auto s = ProjectStore::createSession(folder.path(), "camera");
        RecorderProject p;
        p.media = MediaManifest{};
        p.media->screen.relativePath = "media/screen-0001.mp4";
        p.media->camera =
            MediaReference{"media/camera-0001-timestamp-repaired.mov",       .2, .3, 1.02, 5,
                           {{1, .4, "11111111-1111-1111-1111-111111111111"}}};
        write(s.cameraRecordingPath(), "original camera fixture");
        write(s.recordingPath(p.media->camera->relativePath), "proxy fixture");
        ProjectStore::saveProject(p, s);
        const auto opened = ProjectOpenSnapshot::load(s.packagePath, folder.path());
        const auto &camera = *opened.project.media->camera;
        QCOMPARE(camera.relativePath, QString("media/camera-0001.mov"));
        QCOMPARE(camera.startOffset, .2);
        QCOMPARE(camera.sourceStartTime, .3);
        QCOMPARE(camera.syncAnchors, p.media->camera->syncAnchors);
        QVERIFY(!camera.sourceTimeScale && !camera.sourceEndTime);
        QVERIFY(QFile::remove(s.cameraRecordingPath()));
        const auto retained = ProjectOpenSnapshot::load(s.packagePath, folder.path());
        QCOMPARE(retained.project.media->camera, p.media->camera);
    }
    void warningsAreOrderedDeduplicatedAndPointerCorruptionDoesNotHideTheProject() {
        QTemporaryDir folder;
        const auto s = ProjectStore::createSession(folder.path(), "warnings");
        RecorderProject p;
        p.media = MediaManifest{};
        p.media->screen.relativePath = "media/missing.mp4";
        p.media->camera = MediaReference{"media/missing.mov"};
        p.media->microphone = MediaReference{"media/missing.m4a"};
        p.media->pointerEvents = MediaReference{"events/pointer.jsonl"};
        p.canvas.backgroundSource = {BackgroundSource::Kind::projectVideo, "assets/missing.mp4"};
        StickerClip sticker;
        sticker.relativePath = "assets/missing.png";
        p.timeline.stickerClips = {sticker};
        sticker.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
        p.timeline.stickerClips.push_back(sticker);
        ProjectStore::saveProject(p, s);
        ProjectStore::saveProject(p, s);
        write(s.recordingPath("project.json"), "{truncated");
        write(s.pointerEventsPath(), "{bad json}\n");
        const auto opened = ProjectOpenSnapshot::load(s.packagePath, folder.path());
        QCOMPARE(opened.warnings.size(), 7);
        QCOMPARE(opened.warnings[0], QString("项目主文件损坏，已恢复到上一个完整保存版本。"));
        QCOMPARE(opened.warnings[1], QString("项目引用的主录屏素材不存在或路径无效。"));
        QCOMPARE(opened.warnings[2], QString("项目引用的摄像头素材不存在或路径无效。"));
        QCOMPARE(opened.warnings[3], QString("项目引用的麦克风素材不存在或路径无效。"));
        QCOMPARE(opened.warnings[4], QString("项目引用的背景素材不存在或路径无效。"));
        QCOMPARE(opened.warnings[5], QString("有 1 项贴图素材不存在或路径无效。"));
        QVERIFY(opened.warnings[6].startsWith("鼠标事件轨损坏："));
        QVERIFY(opened.pointerEvents.isEmpty());
    }
    void cancellationAndLegacyMotionUpgradesPreserveAuthoredValues() {
        QTemporaryDir folder;
        const auto s = ProjectStore::createSession(folder.path(), "legacy");
        RecorderProject p;
        p.motion.screenSpringMass = 1;
        p.motion.screenSpringStiffness = 180;
        p.motion.screenSpringDamping = 24;
        p.motion.cursorSpringMass = 1;
        p.motion.cursorSpringStiffness = 260;
        p.motion.cursorSpringDamping = 30;
        p.motion.defaultZoomEasing = ZoomEasingPreset::cubic;
        p.motion.defaultZoomTransitionDuration = .55;
        ProjectStore::saveProject(p, s);
        const auto bytes = read(s.recordingPath("project.json"));
        QCOMPARE(ProjectStore::loadProject(s.packagePath).project.motion, p.motion);
        const auto opened = ProjectOpenSnapshot::load(s.packagePath, folder.path());
        QCOMPARE(opened.project.motion.screenSpringMass, 2.4);
        QCOMPARE(opened.project.motion.cursorSpringStiffness, 450.0);
        QCOMPARE(opened.project.motion.defaultZoomEasing, ZoomEasingPreset::spring);
        QCOMPARE(opened.project.motion.defaultZoomTransitionDuration, .7);
        auto authored = p.motion;
        authored.screenSpringMass = 1.01;
        authored.cursorSpringDamping = 31;
        authored.defaultZoomTransitionDuration = .56;
        QCOMPARE(upgradedLegacyMotionDefaults(authored), authored);
        QVERIFY_THROWS_EXCEPTION(
            ProjectOpenCancelled,
            ProjectOpenSnapshot::load(s.packagePath, folder.path(), [] { return true; }));
        int checks = 0;
        QVERIFY_THROWS_EXCEPTION(
            ProjectOpenCancelled,
            ProjectOpenSnapshot::load(s.packagePath, folder.path(), [&] { return ++checks == 3; }));
        QCOMPARE(read(s.recordingPath("project.json")), bytes);
    }
    void timelineClipsAdditionalSourcesAndBundledResourcesRelocateWithoutFalseWarnings() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const auto s = ProjectStore::createSession(folder.path(), "relocate-all");
        write(s.screenRecordingPath(), "screen");
        write(s.recordingPath("media/vclip.mp4"), "video");
        write(s.recordingPath("media/aclip.m4a"), "audio");
        write(s.recordingPath("assets/anim.webp"), "anim");
        write(s.recordingPath("media/extra-screen.mp4"), "extra");
        const QString externalAudio = QDir(folder.path()).filePath("external-music.wav");
        write(externalAudio, "wav");

        RecorderProject p;
        p.media = MediaManifest{MediaReference{"media/screen-0001.mp4"}};
        VideoClip vc;
        vc.sourcePath = "stale/vclip.mp4";
        vc.timing = {0, 2};
        p.timeline.videoClips.push_back(vc);

        AudioClip ac;
        ac.sourcePath = "stale/aclip.m4a";
        ac.timing = {0, 2};
        p.timeline.audioClips.push_back(ac);

        AudioClip extAc;
        extAc.sourcePath = externalAudio;
        extAc.timing = {2, 2};
        p.timeline.audioClips.push_back(extAc);

        AudioClip bundledAc;
        bundledAc.sourcePath = ":/audio/builtin.wav";
        bundledAc.timing = {4, 1};
        p.timeline.audioClips.push_back(bundledAc);

        AnimationClip anim;
        anim.sourcePath = "old/anim.webp";
        anim.timing = {0, 1};
        p.timeline.animationClips.push_back(anim);

        RecordingSource extraSrc;
        extraSrc.title = "Extra";
        extraSrc.media = MediaManifest{MediaReference{"wrong/extra-screen.mp4"}};
        p.additionalSources.push_back(extraSrc);

        ProjectStore::saveProject(p, s);
        const auto opened = ProjectOpenSnapshot::load(s.packagePath, folder.path());
        QCOMPARE(opened.project.timeline.videoClips[0].sourcePath, QString("media/vclip.mp4"));
        QCOMPARE(opened.project.timeline.audioClips[0].sourcePath, QString("media/aclip.m4a"));
        QCOMPARE(opened.project.timeline.audioClips[1].sourcePath, externalAudio);
        QCOMPARE(opened.project.timeline.audioClips[2].sourcePath, QString(":/audio/builtin.wav"));
        QCOMPARE(opened.project.timeline.animationClips[0].sourcePath, QString("assets/anim.webp"));
        QCOMPARE(opened.project.additionalSources[0].media.screen.relativePath,
                 QString("media/extra-screen.mp4"));
        // Only the relocation notice should appear — zero false missing-asset warnings.
        QCOMPARE(opened.warnings.size(), 1);
        QVERIFY(opened.warnings[0].contains("重新定位"));
    }
    void recoveryManifestStaysRecordingWhenMp4RepairFails() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const auto s = ProjectStore::createSession(folder.path(), "failed-repair");
        // Write a malformed fragmented MP4 (> 1024 B) with a 0-byte mvhd box so repair fails cleanly.
        auto u32 = [](quint32 v) {
            QByteArray b(4, '\0');
            b[0] = char((v >> 24) & 0xff);
            b[1] = char((v >> 16) & 0xff);
            b[2] = char((v >> 8) & 0xff);
            b[3] = char(v & 0xff);
            return b;
        };
        auto box = [&](const char *type, const QByteArray &payload) {
            return u32(quint32(8 + payload.size())) + QByteArray(type, 4) + payload;
        };
        write(s.screenRecordingPath(),
              box("ftyp", QByteArray("isom")) +
                  box("moov", box("mvhd", {}) + box("mvex", {})) +
                  box("free", QByteArray(1200, '\0')));
        write(s.recoveryManifestPath(), QJsonDocument(manifest("recording")).toJson());
        RecorderProject p;
        p.media = MediaManifest{MediaReference{"media/screen-0001.mp4"}};
        ProjectStore::saveProject(p, s);

        const auto opened = ProjectOpenSnapshot::load(s.packagePath, folder.path());
        QVERIFY(opened.wasInterrupted);
        const auto afterDoc = QJsonDocument::fromJson(read(s.recoveryManifestPath())).object();
        QCOMPARE(afterDoc.value("state").toString(), QString("recording"));
        bool hasRepairFailWarning = false;
        for (const auto &w : opened.warnings) {
            if (w.contains("修复失败"))
                hasRepairFailWarning = true;
        }
        QVERIFY(hasRepairFailWarning);
    }
};
QTEST_GUILESS_MAIN(OpeningTests)
#include "OpeningTests.moc"
