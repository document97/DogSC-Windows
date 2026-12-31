#include "core/AutoZoomPlanner.h"
#include "core/BackgroundPattern.h"
#include "core/CameraBeauty.h"
#include "core/CameraLetterbox.h"
#include "core/CameraMotion.h"
#include "core/CaptureConfiguration.h"
#include "core/CompositionScene.h"
#include "core/CursorGeometry.h"
#include "core/ElementOpening.h"
#include "core/ExportPolicy.h"
#include "core/FocusScene.h"
#include "core/FrameDecoration.h"
#include "core/FrameScene.h"
#include "core/HtmlMotionEditing.h"
#include "core/MediaAnalysis.h"
#include "core/Geometry.h"
#include "core/IsoMediaTracks.h"
#include "core/MediaTimeline.h"
#include "core/PointerRecording.h"
#include "core/PointerTrack.h"
#include "core/Primitives.h"
#include "core/ProjectEditing.h"
#include "core/ProjectPointerTrack.h"
#include "core/ProjectStyle.h"
#include "core/ProjectTimeline.h"
#include "core/ProjectValidator.h"
#include "core/SubtitleSrt.h"
#include "core/RecorderProject.h"
#include "core/RecordingHandoff.h"
#include "core/ScreenMotion.h"
#include "core/SoundSynth.h"
#include "core/SpeechAnalysis.h"
#include "core/StickerTransition.h"
#include "core/Timeline.h"
#include "core/Zoom.h"
#include <QPainter>
#include <QtEndian>
#include <QtTest>
#include <atomic>
#include <cmath>
#include <future>
#include <limits>
using namespace dogsc;
namespace {
QByteArray be32(quint32 value) {
    QByteArray bytes(4, 0);
    qToBigEndian(value, bytes.data());
    return bytes;
}
QByteArray box(const char *type, const QByteArray &payload) {
    return be32(quint32(payload.size() + 8)) + QByteArray(type, 4) + payload;
}
QByteArray fullBox(const char *type, const QByteArray &payload) {
    return box(type, be32(0) + payload);
}
// Version-0 tkhd with a 2x2 fixed matrix and 16.16 natural size.
QByteArray tkhd(quint32 duration, qint32 a, qint32 b, qint32 c, qint32 d, quint32 w,
                       quint32 h) {
    QByteArray p = be32(0) + be32(0) + be32(1) + be32(0) + be32(duration) +
                   QByteArray(16, 0);
    for (const qint32 v : {a, b, 0, c, d, 0, 0, 0, 0x40000000})
        p += be32(quint32(v));
    return fullBox("tkhd", p + be32(w << 16) + be32(h << 16));
}
QByteArray mdia(const char *handler, quint32 scale, quint32 duration,
                       quint32 samples) {
    const QByteArray mdhd = fullBox("mdhd", be32(0) + be32(0) + be32(scale) + be32(duration) +
                                                be32(0));
    const QByteArray hdlr = fullBox("hdlr", be32(0) + QByteArray(handler, 4) +
                                                QByteArray(12, 0));
    const QByteArray stts = fullBox("stts", be32(1) + be32(samples) + be32(1));
    return box("mdia", mdhd + hdlr + box("minf", box("stbl", stts)));
}
} // namespace
class CoreTests : public QObject {
    Q_OBJECT
  private slots:
    void patternTilesKeepAuthoredDensityQuantizationAndTransparentOverlay() {
        using P = BackgroundPatternPreset;
        const auto grid = backgroundPatternTilePlan(P::obsidianGrid, {1920, 1080}, 1, .746);
        QCOMPARE(grid.requestedSize, 45.9);
        QCOMPARE(grid.tileSize, 46.0);
        QCOMPARE(grid.pixelTileSize, 92);
        QCOMPARE(grid.opacity, .75);
        const auto small = backgroundPatternTilePlan(P::midnightDots, {10, 5}, .01, .001);
        QCOMPARE(small.tileSize, 9.0);
        QCOMPARE(small.opacity, 0.0);
        QVERIFY(makeBackgroundPatternTile(small).isNull());
        const auto dots = backgroundPatternTilePlan(P::architecturalDots, {1000, 1000}, 1, 1);
        const auto raster = makeBackgroundPatternTile(dots);
        QCOMPARE(raster.size(), QSize(60, 60));
        for (int x = 0; x < raster.width(); ++x) {
            QCOMPARE(raster.pixelColor(x, 0).alpha(), 0);
            QCOMPARE(raster.pixelColor(x, raster.height() - 1).alpha(), 0);
        }
        for (int y = 0; y < raster.height(); ++y) {
            QCOMPARE(raster.pixelColor(0, y).alpha(), 0);
            QCOMPARE(raster.pixelColor(raster.width() - 1, y).alpha(), 0);
        }
        QVERIFY(raster.pixelColor(30, 30).alpha() > 0);
        QCOMPARE(backgroundPatternPreset("立体等角网"), P::isometricMesh);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, backgroundPatternPreset("invented"));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 backgroundPatternTilePlan(P::obsidianGrid, {1920, 1080},
                                                           std::numeric_limits<double>::infinity(),
                                                           1));
    }
    void backgroundTileDensityScalesWithTheCanvasRatherThanWindowDpi() {
        using P = BackgroundPatternPreset;
        const auto preview = backgroundPatternTilePlan(P::engineeringWhiteGrid, {800, 450}, 1, 1);
        const auto exported =
            backgroundPatternTilePlan(P::engineeringWhiteGrid, {3840, 2160}, 1, 1);
        QCOMPARE(preview.tileSize, 18.0);
        QCOMPARE(exported.tileSize, 86.5);
        QCOMPARE(preview.requestedSize / 450, exported.requestedSize / 2160);
        const auto anotherScale =
            backgroundPatternTilePlan(P::engineeringWhiteGrid, {800, 450}, 2, 1);
        QCOMPARE(anotherScale.tileSize, 36.0);
        const auto opaque = backgroundPatternTilePlan(P::engineeringWhiteGrid, {800, 450}, 1, 1);
        const auto faint = backgroundPatternTilePlan(P::engineeringWhiteGrid, {800, 450}, 1, .5);
        QVERIFY(opaque.cacheKey() != faint.cacheKey());
        const auto equalBucket =
            backgroundPatternTilePlan(P::engineeringWhiteGrid, {800, 450}, 1, .501);
        QCOMPARE(equalBucket.cacheKey(), faint.cacheKey());
    }
    void persistedRippleRepairOnlyTargetsConsumedReturnsAtRealGaps() {
        ProjectTimeline t;
        t.sourceSequence.segments = QVector<Segment>{{"a", 0, 2, 1}, {"b", 4, 4, 1}};
        ZoomClip zoom;
        zoom.startTime = 0;
        zoom.endTime = 2;
        zoom.exitDuration = 0;
        zoom.exitProgressOffset = 1;
        t.zoomClips = {zoom};
        ScreenMotionClip screen;
        screen.timing = {0, 2, .7, 0};
        screen.timing.returnProgressOffset = 1;
        t.screenMotionClips = {screen};
        CameraMotionClip camera;
        camera.timing = screen.timing;
        t.cameraMotionClips = {camera};
        const auto repaired = repairingPersistedRippleTransitions(t);
        QCOMPARE(repaired.zoomClips[0].exitDuration, .7);
        QCOMPARE(repaired.screenMotionClips[0].timing.returnDuration, .7);
        QCOMPARE(repaired.cameraMotionClips[0].timing.returnProgressOffset, 0.0);
        QCOMPARE(repairingPersistedRippleTransitions(repaired).encode(), repaired.encode());
        auto noGap = t;
        (*noGap.sourceSequence.segments)[1].sourceStart = 2;
        QCOMPARE(repairingPersistedRippleTransitions(noGap).encode(), noGap.encode());
        auto intentional = t;
        intentional.zoomClips[0].exitProgressOffset = 0;
        QCOMPARE(repairingPersistedRippleTransitions(intentional).zoomClips[0].exitDuration, 0.0);
        auto successor = zoom;
        successor.id = "successor";
        successor.startTime = 2;
        successor.endTime = 3;
        t.zoomClips.push_back(successor);
        QCOMPARE(repairingPersistedRippleTransitions(t).zoomClips[0].exitDuration, 0.0);
        QVERIFY(repaired.sourceSequence == t.sourceSequence);
    }
    void motionRemovalRestoresPreferredReturnAndRejectsInvalidReplacement() {
        ProjectTimeline t;
        ScreenMotionClip first;
        first.id = "first";
        first.timing = {0, 2, .7, 0};
        first.timing.preferredReturnDuration = 1.2;
        first.timing.returnProgressOffset = .5;
        auto next = first;
        next.id = "next";
        next.timing = {2, 2, .7, 0};
        auto last = next;
        last.id = "last";
        last.timing.startTime = 5;
        t = insertingScreenMotion(t, last);
        t = insertingScreenMotion(t, first);
        t = insertingScreenMotion(t, next);
        QCOMPARE(t.screenMotionClips[0].id, QString("first"));
        const auto removed = removingScreenMotion(t, "next");
        QCOMPARE(removed.screenMotionClips[0].timing.returnDuration, 1.2);
        QCOMPARE(removed.screenMotionClips[0].timing.returnProgressOffset, 0.0);
        QCOMPARE(removed.screenMotionClips[0].timing.preferredReturnDuration.value(), 1.2);
        auto edited = first;
        edited.target.scale = 2;
        QCOMPARE(replacingScreenMotion(t, "first", edited).screenMotionClips[0].target.scale, 2.0);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, insertingScreenMotion(t, first));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, replacingScreenMotion(t, "last", edited));
        edited.timing.duration = 3;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, replacingScreenMotion(t, "first", edited));
        CameraMotionClip cameraA;
        cameraA.id = "a";
        cameraA.timing = first.timing;
        auto cameraB = cameraA;
        cameraB.id = "b";
        cameraB.timing = next.timing;
        ProjectTimeline cameraTimeline;
        cameraTimeline = insertingCameraMotion(cameraTimeline, cameraA);
        cameraTimeline = insertingCameraMotion(cameraTimeline, cameraB);
        QCOMPARE(
            removingCameraMotion(cameraTimeline, "b").cameraMotionClips[0].timing.returnDuration,
            1.2);
        cameraA.target.opacity = .4;
        QCOMPARE(
            replacingCameraMotion(cameraTimeline, "a", cameraA).cameraMotionClips[0].target.opacity,
            .4);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 removingCameraMotion(cameraTimeline, "missing"));
    }
    void rippleCutsRestoreAuthoredPhasesAtTheNearSide() {
        ProjectTimeline t;
        t.sourceSequence.segments =
            QVector<Segment>{{"a", 0, 2, 1}, {"b", 2, 2, 1}, {"c", 4, 4, 1}};
        t.primarySegmentAudioOverrides["b"].isSystemMuted = true;
        ZoomClip zoom;
        zoom.startTime = 1;
        zoom.endTime = 5;
        zoom.enterDuration = 3;
        zoom.exitDuration = 1;
        zoom.enterProgressOffset = .2;
        t.zoomClips = {zoom};
        ScreenMotionClip screen;
        screen.timing = {1, 4, 3, .2};
        screen.timing.returnDuration = 1;
        t.screenMotionClips = {screen};
        CameraMotionClip camera;
        camera.timing = screen.timing;
        t.cameraMotionClips = {camera};
        MosaicClip mosaic;
        mosaic.timing = {1, 4};
        t.mosaicClips = {mosaic};
        StickerClip sticker;
        sticker.relativePath = "assets/image.png";
        sticker.timing = {1, 4};
        sticker.enterDuration = 4;
        sticker.exitDuration = 3;
        t.stickerClips = {sticker};
        const auto cut = removePrimarySegment(t, "b", 8);
        QCOMPARE(TimelineMap(8, cut.sourceSequence.segments).duration(), 6.0);
        QVERIFY(!cut.primarySegmentAudioOverrides.contains("b"));
        QCOMPARE(cut.zoomClips[0].startTime, 1.0);
        QCOMPARE(cut.zoomClips[0].endTime, 3.0);
        QCOMPARE(cut.zoomClips[0].enterDuration, 2.0);
        QCOMPARE(cut.zoomClips[0].enterProgressOffset, .2);
        QCOMPARE(cut.zoomClips[0].exitDuration, 1.0);
        QCOMPARE(cut.screenMotionClips[0].timing.duration, 2.0);
        QCOMPARE(cut.screenMotionClips[0].timing.leadInDuration, 2.0);
        QCOMPARE(cut.cameraMotionClips[0].timing.leadInProgressOffset, .2);
        QCOMPARE(cut.mosaicClips[0].timing.duration, 2.0);
        QCOMPARE(cut.stickerClips[0].timing.duration, 2.0);
        QCOMPARE(cut.stickerClips[0].enterDuration, 4.0);
        QCOMPARE(cut.stickerClips[0].exitDuration, 3.0);
        const auto restored = restorePrimaryGap(cut, "a", "c", "restored", 8);
        QCOMPARE(TimelineMap(8, restored.sourceSequence.segments).duration(), 8.0);
        QCOMPARE(restored.zoomClips[0].endTime, 5.0);
        QCOMPARE(restored.screenMotionClips[0].timing.duration, 4.0);
        QCOMPARE(restored.cameraMotionClips[0].timing.duration, 4.0);
        QCOMPARE(restored.mosaicClips[0].timing.duration, 4.0);
        QCOMPARE(restored.stickerClips[0].timing.duration, 4.0);
        // Restoration inserts source material without rewriting authored transition windows.
        QCOMPARE(restored.zoomClips[0].enterDuration, 2.0);
        QCOMPARE(t.zoomClips[0].endTime, 5.0);
    }
    void rippleJunctionRestartsADeletedEntranceAndPreservesZeroReturns() {
        ProjectTimeline t;
        t.sourceSequence.segments =
            QVector<Segment>{{"a", 0, 2, 1}, {"b", 2, 2, 1}, {"c", 4, 4, 1}};
        ZoomClip zoom;
        zoom.startTime = 3;
        zoom.endTime = 6;
        zoom.enterDuration = 2;
        zoom.enterProgressOffset = .4;
        t.zoomClips = {zoom};
        ScreenMotionClip screen;
        screen.timing = {3, 3, 2, .4};
        t.screenMotionClips = {screen};
        auto cut = removePrimarySegment(t, "b", 8);
        QCOMPARE(cut.zoomClips[0].startTime, 2.0);
        QCOMPARE(cut.zoomClips[0].enterDuration, 2.0);
        QCOMPARE(cut.zoomClips[0].enterProgressOffset, 0.0);
        QCOMPARE(cut.screenMotionClips[0].timing.leadInProgressOffset, 0.0);
        QCOMPARE(cut.screenMotionClips[0].timing.returnDuration, 0.0);
        QCOMPARE(cut.screenMotionClips[0].timing.preferredReturnDuration.value(), 0.0);
        // Removing the formerly adjacent successor revives the source's default return.
        screen.timing = {0, 2, .7, 0};
        auto successor = screen;
        successor.id = "successor";
        successor.timing.startTime = 2;
        t.screenMotionClips = {screen, successor};
        t.zoomClips.clear();
        cut = removePrimarySegment(t, "b", 8);
        QCOMPARE(cut.screenMotionClips.size(), 1);
        QCOMPARE(cut.screenMotionClips[0].timing.returnDuration, .7);
        QCOMPARE(cut.screenMotionClips[0].timing.returnProgressOffset, 0.0);
    }
    void tailCutKeepsTransitionIntentButCutsVisibleOverlays() {
        ProjectTimeline t;
        t.sourceSequence.segments = QVector<Segment>{{"a", 0, 4, 1}, {"b", 4, 2, 1}};
        ZoomClip zoom;
        zoom.startTime = 1;
        zoom.endTime = 5;
        zoom.enterDuration = 2;
        t.zoomClips = {zoom};
        ScreenMotionClip screen;
        screen.timing = {1, 4, 2, 0};
        t.screenMotionClips = {screen};
        MosaicClip mosaic;
        mosaic.timing = {1, 4};
        t.mosaicClips = {mosaic};
        StickerClip sticker;
        sticker.relativePath = "assets/s.png";
        sticker.timing = {1, 4};
        sticker.enterDuration = 4;
        t.stickerClips = {sticker};
        const auto cut = removePrimarySegment(t, "b", 6);
        QCOMPARE(cut.zoomClips[0].endTime, 5.0);
        QCOMPARE(cut.screenMotionClips[0].timing.duration, 4.0);
        QCOMPARE(cut.mosaicClips[0].timing.duration, 3.0);
        QCOMPARE(cut.stickerClips[0].timing.duration, 3.0);
        QCOMPARE(cut.stickerClips[0].enterDuration, 4.0);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, removePrimarySegment(cut, "a", 6));
    }
    void expandingTrimUsesSourceNeighborsEvenAfterReordering() {
        ProjectTimeline t;
        t.sourceSequence.segments = QVector<Segment>{{"b", 6, 2, 2}, {"a", 2, 2, 1}};
        StickerClip sticker;
        sticker.relativePath = "assets/s.png";
        sticker.timing = {.5, 2};
        sticker.enterDuration = 4;
        t.stickerClips = {sticker};
        const auto expanded = trimPrimarySegment(t, "b", RecordingSegmentTrimEdge::left, -.5, 10);
        QCOMPARE(expanded.sourceSequence.segments->at(0).sourceStart, 5.0);
        QCOMPARE(expanded.sourceSequence.segments->at(0).sourceDuration, 3.0);
        QCOMPARE(expanded.stickerClips[0].timing.startTime, 1.0);
        QCOMPARE(expanded.stickerClips[0].enterDuration, 4.0);
        // A two-second expansion would overlap a retained source interval, despite its output
        // order.
        QVERIFY_THROWS_EXCEPTION(
            std::invalid_argument,
            trimPrimarySegment(t, "b", RecordingSegmentTrimEdge::left, -2, 10));
        const auto shrunk = trimPrimarySegment(t, "b", RecordingSegmentTrimEdge::right, .5, 10);
        QCOMPARE(shrunk.sourceSequence.segments->at(0).sourceDuration, 1.0);
        QCOMPARE(shrunk.stickerClips[0].timing.startTime, .5);
        QCOMPARE(shrunk.stickerClips[0].timing.duration, 1.5);
        QCOMPARE(trimPrimarySegment(t, "b", RecordingSegmentTrimEdge::right, 1, 10).encode(),
                 t.encode());
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 trimPrimarySegment(t, "b", RecordingSegmentTrimEdge::left,
                                                    std::numeric_limits<double>::quiet_NaN(), 10));
        QCOMPARE(t.sourceSequence.segments->at(0).sourceStart, 6.0);
    }
    void restoringBoundaryGapsCopiesAudioAndOnlyShiftsAtTheJunction() {
        ProjectTimeline t;
        t.sourceSequence.segments = QVector<Segment>{{"a", 2, 2, 2}, {"b", 6, 2, 1}};
        t.primarySegmentAudioOverrides["a"].microphoneVolume = .3;
        t.primarySegmentAudioOverrides["b"].isMicrophoneMuted = true;
        MosaicClip mosaic;
        mosaic.timing = {1, 1};
        t.mosaicClips = {mosaic};
        const auto middle = restorePrimaryGap(t, "a", "b", "middle", 10);
        QCOMPARE(middle.sourceSequence.segments->at(1), Segment({"middle", 4, 2, 1}));
        QCOMPARE(middle.mosaicClips[0].timing.startTime, 3.0);
        QCOMPARE(middle.primarySegmentAudioOverrides["middle"].microphoneVolume.value(), .3);
        const auto leading = restorePrimaryLeadingGap(middle, "lead", 10);
        QCOMPARE(leading.sourceSequence.segments->first(), Segment({"lead", 0, 2, 1}));
        QCOMPARE(leading.mosaicClips[0].timing.startTime, 5.0);
        const auto trailing = restorePrimaryTrailingGap(leading, "tail", 10);
        QCOMPARE(trailing.sourceSequence.segments->last(), Segment({"tail", 8, 2, 1}));
        QCOMPARE(trailing.mosaicClips[0].timing.startTime, 5.0);
        QCOMPARE(trailing.primarySegmentAudioOverrides["tail"].isMicrophoneMuted.value(), true);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 restorePrimaryLeadingGap(trailing, "another", 10));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, restorePrimaryGap(t, "a", "b", "a", 10));
    }
    void mergingStructuralSplitsRequiresMatchingAudioAndRate() {
        ProjectTimeline t;
        t.sourceSequence.segments = QVector<Segment>{{"a", 0, 2, 2}, {"b", 2, 2, 2}};
        t.primarySegmentAudioOverrides["a"].isSystemMuted = true;
        t.primarySegmentAudioOverrides["b"].isSystemMuted = true;
        MosaicClip mosaic;
        mosaic.timing = {.5, 1};
        t.mosaicClips = {mosaic};
        const auto merged = mergeAdjacentPrimarySegments(t, "a", "b", 4);
        QCOMPARE(merged.sourceSequence.segments->size(), 1);
        QCOMPARE(merged.sourceSequence.segments->first().sourceDuration, 4.0);
        QCOMPARE(merged.mosaicClips[0].timing.startTime, .5);
        QCOMPARE(merged.primarySegmentAudioOverrides.size(), 1);
        auto wrong = t;
        wrong.primarySegmentAudioOverrides["b"].isSystemMuted = false;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 mergeAdjacentPrimarySegments(wrong, "a", "b", 4));
        wrong = t;
        wrong.sourceSequence.segments->last().playbackRate = 1;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 mergeAdjacentPrimarySegments(wrong, "a", "b", 4));
        wrong = t;
        wrong.sourceSequence.segments->last().sourceStart = 3;
        wrong.sourceSequence.segments->last().sourceDuration = 1;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 mergeAdjacentPrimarySegments(wrong, "a", "b", 4));
    }
    void reorderingMovesStartOwnedEffectsAndResolvesNewOverlaps() {
        ProjectTimeline t;
        t.sourceSequence.segments =
            QVector<Segment>{{"a", 0, 4, 1}, {"b", 4, 4, 1}, {"c", 8, 4, 1}};
        t.primarySegmentAudioOverrides["c"].systemVolume = .4;
        ZoomClip a;
        a.id = "za";
        a.startTime = 1;
        a.endTime = 7;
        a.exitDuration = 0;
        auto c = a;
        c.id = "zc";
        c.startTime = 9;
        c.endTime = 10;
        t.zoomClips = {a, c};
        ScreenMotionClip sa;
        sa.id = "sa";
        sa.timing = {1, 6, .7, 0};
        auto sc = sa;
        sc.id = "sc";
        sc.timing = {9, 1, .7, 0};
        t.screenMotionClips = {sa, sc};
        CameraMotionClip ca;
        ca.id = "ca";
        ca.timing = sa.timing;
        auto cc = ca;
        cc.id = "cc";
        cc.timing = sc.timing;
        t.cameraMotionClips = {ca, cc};
        MosaicClip mosaic;
        mosaic.timing = {9, 3};
        t.mosaicClips = {mosaic};
        StickerClip sticker;
        sticker.relativePath = "assets/s.png";
        sticker.timing = {9, 3};
        sticker.enterDuration = 4;
        sticker.exitDuration = 4;
        t.stickerClips = {sticker};
        const auto moved = movePrimarySegment(t, "c", 1, 12);
        QCOMPARE(moved.sourceSequence.segments->at(1).id, QString("c"));
        QCOMPARE(moved.zoomClips[0].endTime, 5.0);
        QCOMPARE(moved.zoomClips[1].startTime, 5.0);
        QCOMPARE(moved.screenMotionClips[0].timing.duration, 4.0);
        QCOMPARE(moved.cameraMotionClips[1].timing.startTime, 5.0);
        QCOMPARE(moved.mosaicClips[0].timing.startTime, 5.0);
        QCOMPARE(moved.stickerClips[0].timing.startTime, 5.0);
        QCOMPARE(moved.stickerClips[0].enterDuration, 4.0);
        QCOMPARE(moved.primarySegmentAudioOverrides["c"].systemVolume.value(), .4);
        QCOMPARE(TimelineMap(12, moved.sourceSequence.segments).sourceTime(5).value(), 9.0);
        QCOMPARE(movePrimarySegment(t, "a", -10, 12).encode(), t.encode());
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, movePrimarySegment(t, "missing", 0, 12));
    }
    void automaticZoomUsesOneEnvelopeForAContinuousInteraction() {
        const QVector<PointerEvent> events{
            {1, {.2, .2}, "leftClick", {}, {}},   {1.3, {.25, .25}, "rightClick", {}, {}},
            {1.5, {.9, .9}, "leftClick", {}, {}}, {2.5, {.8, .9}, "move", {}, {}},
            {3.4, {.7, .9}, "move", {}, {}},      {6, {.4, .4}, "leftClick", {}, {}}};
        const auto clips = AutoZoomPlanner::makeAnimations(events);
        QCOMPARE(clips.size(), 2);
        QVERIFY(std::abs(clips[0].startTime - .874) < 1e-10);
        QVERIFY(std::abs(clips[0].endTime - 3.95) < 1e-10);
        QVERIFY(std::abs(clips[0].focus.x - .225) < 1e-10);
        QCOMPARE(clips[0].easing, ZoomEasingPreset::spring);
        QVERIFY(clips[0].effectEndTime() <= clips[1].startTime);
        const QVector<PointerClick> clicks{{1, {.2, .2}}, {1.3, {.25, .25}}, {1.5, {.9, .9}}};
        const auto segmented = AutoZoomPlanner::makeAnimations(clicks);
        QCOMPARE(segmented.size(), 2);
        QCOMPARE(segmented[0].exitDuration, 0.0);
        QCOMPARE(segmented[0].endTime, segmented[1].startTime);
        const auto bounded = AutoZoomPlanner::clipped(clips, 2);
        QCOMPARE(bounded.size(), 1);
        QCOMPARE(bounded[0].endTime, 2.0);
        QCOMPARE(bounded[0].exitDuration, 0.0);
    }
    void automaticZoomRepairRecognizesOnlyUntouchedPlannerTracks() {
        const QVector<PointerEvent> events{{1, {.2, .2}, "leftClick", {}, {}},
                                           {1.5, {.9, .9}, "leftClick", {}, {}}};
        const QVector<PointerClick> clicks{{1, {.2, .2}}, {1.5, {.9, .9}}};
        AutoZoomSettings legacy;
        legacy.enterDuration = .42;
        legacy.exitDuration = .44;
        legacy.easing = ZoomEasingPreset::cubic;
        const auto original = AutoZoomPlanner::makeAnimations(clicks, legacy);
        const auto upgraded = AutoZoomPlanner::repairingLegacyAutomaticAnimations(
            original, events, ZoomEasingPreset::spring, .7);
        QCOMPARE(upgraded.size(), 1);
        QCOMPARE(upgraded[0].easing, ZoomEasingPreset::spring);
        QCOMPARE(upgraded[0].enterDuration, .7);
        auto edited = original;
        edited[0].focus.x = .3;
        const auto retained = AutoZoomPlanner::repairingLegacyAutomaticAnimations(
            edited, events, ZoomEasingPreset::spring, .7);
        QCOMPARE(retained.size(), edited.size());
        QCOMPARE(retained[0].encode(), edited[0].encode());
        edited = original;
        edited[0].origin = ZoomOrigin::manual;
        const auto manual = AutoZoomPlanner::repairingLegacyAutomaticAnimations(edited, events);
        QCOMPARE(manual[0].encode(), edited[0].encode());
        const auto segmented = AutoZoomPlanner::makeAnimations(clicks);
        const auto bounded = AutoZoomPlanner::clipped(segmented, 1.9);
        const auto repaired = AutoZoomPlanner::repairingLegacyAutomaticAnimations(
            bounded, events, ZoomEasingPreset::spring, .7);
        QCOMPARE(repaired.size(), 1);
        QCOMPARE(repaired[0].endTime, 1.9);
        QCOMPARE(repaired[0].id, bounded[0].id);
        QCOMPARE(repaired[0].exitDuration, 0.0);
    }
    void pointerFinalizationAlignsBeforePlanningAndHonorsCancellation() {
        const QVector<PointerEvent> events{{0, {.1, .1}, "move", {}, {}},
                                           {1, {.2, .2}, "leftClick", {}, {}}};
        const auto result =
            finalizeRecordingPointer(events, .5, .25, true, ZoomEasingPreset::spring, .7);
        QCOMPARE(result.events[1].time, 1.25);
        QCOMPARE(result.automaticZoomAnimations.size(), 1);
        QVERIFY(std::abs(result.automaticZoomAnimations[0].startTime - 1.124) < 1e-10);
        QVERIFY(finalizeRecordingPointer(events, 0, 0, false, ZoomEasingPreset::spring, .7)
                    .automaticZoomAnimations.isEmpty());
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,
                                 finalizeRecordingPointer(events, 0, 0, true,
                                                          ZoomEasingPreset::spring, .7,
                                                          [] { return true; }));
    }
    void recordingPointerKeepsClickPrecisionAndPauseClock() {
        PointerRecordingBuffer buffer;
        QVERIFY(buffer.start(100, {-200, 50, 400, 200}, {-100, 100}, "system.arrow"));
        buffer.receive(100.1, {0, 150}, "move");
        buffer.receive(100.101, {10, 150}, "move");                   // below 1/240 s: move omitted
        buffer.receive(100.101, {10, 150}, "leftClick", {"control"}); // clicks never throttled
        buffer.pause(100.2);
        buffer.receive(100.5, {100, 100}, "rightClick");
        buffer.shapeChanged(100.5, {100, 100}, "system.ibeam");
        buffer.resume(102.2);
        buffer.shapeChanged(102.3, {100, 100}, "system.ibeam");
        buffer.receive(102.31, {300, -100}, "rightClick");
        const auto events = buffer.stop();
        QCOMPARE(events.size(), 5);
        QCOMPARE(events[0].time, 0.0);
        QCOMPARE(events[0].location, QPointF(.25, .25));
        QCOMPARE(events[2].kind, QString("leftClick"));
        QCOMPARE(events[2].modifiers, QStringList{"control"});
        QVERIFY(std::abs(events[3].time - .3) < 1e-10);
        QCOMPARE(events[3].cursorAsset, QString("system.ibeam"));
        QCOMPARE(events[4].location, QPointF(1, 0));
        QCOMPARE(events[4].kind, QString("rightClick"));
        QVERIFY(buffer.stop().isEmpty());
    }
    void recordingPointerTracksWindowGeometryAndSortsExceptionalOrder() {
        PointerRecordingBuffer buffer;
        QVERIFY(buffer.start(0, {0, 0, 100, 100}, {0, 0}, "system.arrow"));
        buffer.receive(2, {20, 20}, "leftClick");
        buffer.updateCaptureFrame({100, 200, 200, 100});
        buffer.updateCaptureFrame({0, 0, 0, 0}); // invalid refresh retains last valid frame
        buffer.receive(1, {200, 250}, "rightClick");
        buffer.shapeChanged(1, {200, 250}, "system.pointing-hand");
        const auto events = buffer.stop();
        QCOMPARE(events.size(), 4);
        QCOMPARE(events[1].time, 1.0);
        QCOMPARE(events[1].kind, QString("rightClick"));
        QCOMPARE(events[1].location, QPointF(.5, .5));
        QCOMPARE(events[2].time, 1.0);
        QCOMPARE(events[2].cursorAsset, QString("system.pointing-hand"));
        QCOMPARE(events[3].time, 2.0);
        QVERIFY(!PointerRecordingBuffer::normalized({1, 1}, {0, 0, 0, 100}));
        QVERIFY(!buffer.start(std::numeric_limits<double>::infinity(), {0, 0, 100, 100}, {1, 1},
                              "system.arrow"));
    }
    void cursorRefreshKeepsVideoPhaseAndCropMembership() {
        RecorderProject project;
        project.motion.cursor = CursorMotionStyle::none;
        project.canvas.crop = {.25, .25, .5, .5};
        ProjectPointerTrack pointer(TimelineMap(3), {{0, {.3, .4}, "move", "system.arrow", {}},
                                                     {1, {.6, .4}, "leftClick", "system.hand", {}},
                                                     {2, {.9, .4}, "move", "system.arrow", {}}});
        FrameSceneRequest request;
        request.time = .5;
        request.pointerTrack = &pointer;
        request.cursorMetrics = CursorAssetMetrics({.1, .1}, {22, 44}, HexColor{HexColor::white});
        request.cursorMetricsByAssetId.insert(
            "system.hand", CursorAssetMetrics({.4, .2}, {30, 60}, HexColor{HexColor::white}, 44));
        const auto plan = evaluateFrameRenderPlan(project, request, 3, 60);
        QVERIFY(plan.scene.cursor);
        const ZoomTrack zoom(project.timeline.zoomClips);
        const auto refreshed =
            refreshingFrameCursor(plan, 1, project, &pointer, request.cursorMetrics,
                                  request.cursorMetricsByAssetId, zoom);
        QCOMPARE(refreshed.presentationTime, 1.0);
        QCOMPARE(refreshed.scene.time, .5);
        QCOMPARE(refreshed.scene.screen.finalRect, plan.scene.screen.finalRect);
        QVERIFY(refreshed.scene.cursor);
        QCOMPARE(refreshed.scene.cursor->assetId, QString("system.hand"));
        QCOMPARE(refreshed.scene.cursor->normalizedScreenPosition.x, .7);
        QVERIFY(refreshed.scene.cursor->isClicking);
        const auto outside =
            refreshingFrameCursor(plan, 2, project, &pointer, request.cursorMetrics,
                                  request.cursorMetricsByAssetId, zoom);
        QVERIFY(!outside.scene.cursor);
        QVERIFY(!outside.scene.layerOrder.contains(FrameLayerRole::cursor));
    }
    void framePlanUsesMediaBoundaryAndStableOpeningRoster() {
        RecorderProject project;
        project.media = MediaManifest{};
        project.media->camera = MediaReference{};
        project.openingSequence.isEnabled = true;
        project.openingSequence.elementOrder = {OpeningSequenceElement::camera,
                                                OpeningSequenceElement::screen};
        project.canvas.screenFrame = ScreenFrameStyle::browserDark;
        FrameSceneRequest request;
        request.time = .3;
        request.cameraSourceSize = QSizeF(1920, 1080);
        const TimelineMap map(3);
        MediaReference reference;
        reference.startOffset = 1;
        const TimelineMediaPlan camera(map, MediaTimelinePlacement(reference, 0, 2, 3));
        const auto missing = evaluateFrameRenderPlan(project, request, 3, 60, &camera);
        QVERIFY(!missing.scene.camera);
        const auto present = evaluateFrameRenderPlan(project, request, 3, 60);
        QVERIFY(present.scene.camera);
        QCOMPARE(missing.scene.screen.finalRect, present.scene.screen.finalRect);
        QCOMPARE(missing.scene.screen.opacity, present.scene.screen.opacity);
        request.time = std::nextafter(1.0, 0.0);
        QVERIFY(evaluateFrameRenderPlan(project, request, 3, 60, &camera).scene.camera);
        request.time = 3;
        QVERIFY(!evaluateFrameRenderPlan(project, request, 3, 60, &camera).scene.camera);
        const auto &screen = present.scene.screen;
        QVERIFY(screen.decoration);
        const auto mapper = screen.projectedQuad.projector(screen.projectionRect());
        QVERIFY(mapper);
        const CompositionPoint center{screen.finalRect.x + screen.finalRect.width / 2,
                                      screen.finalRect.y + screen.finalRect.height / 2};
        const auto mapped = mapper->project(center);
        QVERIFY(mapped);
        const auto back = mapper->unproject(*mapped);
        QVERIFY(back);
        QVERIFY(std::abs(back->x - center.x) < 1e-8);
        QVERIFY(std::abs(back->y - center.y) < 1e-8);
    }
    void preparedFrameTracksPreserveLayerOrderAndGeometry() {
        RecorderProject project;
        project.timeline.screenMotionClips.push_back(ScreenMotionClip{});
        FrameSceneRequest request;
        request.time = .4;
        request.cameraSourceSize = QSizeF(1280, 720);
        request.pointerEvaluation =
            PointerTrackEvaluation{QPointF(.5, .5), PointerSample{QPointF(.5, .5), false,
                                                                  std::nullopt, 0, "system.arrow"}};
        request.cursorMetrics = CursorAssetMetrics({0, 0}, {22, 44}, HexColor{HexColor::white});
        const auto implicit = evaluateFrameScene(project, request);
        const ZoomTrack zoom(project.timeline.zoomClips);
        const ScreenMotionTrack screen(project.timeline.screenMotionClips);
        const CameraMotionTrack camera(project.timeline.cameraMotionClips);
        const StickerTransitionTrack stickers(project.timeline.stickerClips);
        request.zoomTrack = &zoom;
        request.screenMotionTrack = &screen;
        request.cameraMotionTrack = &camera;
        request.stickerTrack = &stickers;
        const auto prepared = evaluateFrameScene(project, request);
        QCOMPARE(prepared.screen.finalRect, implicit.screen.finalRect);
        QVERIFY(prepared.camera && implicit.camera);
        QCOMPARE(prepared.camera->rect, implicit.camera->rect);
        QCOMPARE(prepared.layerOrder, implicit.layerOrder);
        QCOMPARE(prepared.layerOrder,
                 QVector<FrameLayerRole>({FrameLayerRole::background, FrameLayerRole::screen,
                                          FrameLayerRole::cursor, FrameLayerRole::camera}));
    }
    void cursorShapesShareClickSizeAndKeepTheirHotspots() {
        CursorAssetMetrics arrow({.1, .2}, {20, 40}, HexColor{HexColor::white});
        CursorAssetMetrics hand({.4, .3}, {30, 60}, HexColor{HexColor::white}, 40);
        const auto a = cursorLayout({100, 200}, 1080, 1, arrow),
                   h = cursorLayout({100, 200}, 1080, 1, hand);
        QVERIFY(a && h);
        QCOMPARE(a->clickEffectHeight, h->clickEffectHeight);
        QCOMPARE(h->size.height(), 66.0);
        QCOMPARE(a->size.height(), 44.0);
        QVERIFY(std::abs(h->origin.x + h->size.width() * .4 - 100) < 1e-10);
        QVERIFY(std::abs(h->origin.y + h->size.height() * .3 - 200) < 1e-10);
        const auto ripple = cursorClickGeometry(CursorClickEffectStyle::ripple, 0, 44);
        QVERIFY(ripple && ripple->secondaryIsFilled);
        QCOMPARE(ripple->primaryDiameter, 44 * .45);
        for (int i = 1; i <= 4; ++i) {
            const auto end = cursorClickGeometry(static_cast<CursorClickEffectStyle>(i), 1, 44);
            QVERIFY(end);
            QCOMPARE(end->primaryOpacity, 0.0);
            QCOMPARE(end->secondaryOpacity, 0.0);
            QCOMPARE(end->accentOpacity, 0.0);
        }
        QVERIFY(!cursorClickGeometry(CursorClickEffectStyle::none, .5, 44));
        QVERIFY(!cursorClickGeometry(CursorClickEffectStyle::ripple, -1, 44));
    }
    void frameFocusAndChromeKeepAuthoredDefaults() {
        ScreenMotionClip screen;
        screen.timing = {0, 1, .5};
        screen.timing.easing = ZoomEasingPreset::linear;
        screen.focusEffect = FocusEffect{};
        ZoomClip zoom;
        zoom.startTime = 0;
        zoom.endTime = 1;
        zoom.focusEffect = FocusEffect{};
        const auto focus = evaluateFocusScene(zoom, screen, {.2, .3}, {}, std::nullopt, .25, {});
        QVERIFY(focus);
        QCOMPARE(focus->effect.shape.value(), FocusEffectShape::linear);
        QCOMPARE(focus->effect.target, FocusEffectTarget::fixed);
        QCOMPARE(focus->effect.dimming, 0.0);
        QVERIFY(std::abs(focus->progress - .5) < 1e-8);
        QVERIFY(evaluateFocusScene(std::nullopt, screen, {.2, .3}, {}, std::nullopt, 3, {}));
        QVERIFY(!evaluateFocusScene(zoom, std::nullopt, {.2, .3}, {}, std::nullopt, 3, {}));
        RecorderProject project;
        project.canvas.screenFrame = ScreenFrameStyle::browserDark;
        const auto geometry = evaluateComposition(project, 0, 1920, 1080, 16.0 / 9);
        const auto decoration = evaluateScreenDecoration(project.canvas, geometry.screen, 1);
        QVERIFY(decoration);
        QCOMPARE(decoration->surfaceColor.rgb24, quint32(0x222327));
        QCOMPARE(decoration->outerRect.y, geometry.screen.finalRect.y - 46);
        QCOMPARE(decoration->kind, FrameScreenChromeKind::browser);
        QCOMPARE(overlayEffectProgress({0, 2}, MosaicTransitionStyle::smooth, .5, .5, .25), .5);
    }
    void elementOpeningsUseStableRosterAndOffCanvasTravel() {
        OpeningSequence sequence;
        sequence.isEnabled = true;
        const QVector<OpeningSequenceElement> roster{OpeningSequenceElement::screen,
                                                     OpeningSequenceElement::camera,
                                                     OpeningSequenceElement::stickers};
        const auto screen = openingSample(OpeningSequenceElement::screen, sequence, roster, 0, 1920,
                                          1080),
                   camera = openingSample(OpeningSequenceElement::camera, sequence, roster, 0, 1920,
                                          1080);
        QCOMPARE(screen.opacity, 0.0);
        QCOMPARE(screen.rotationY, -22.0);
        QCOMPARE(camera.opacity, 0.0);
        QVERIFY(camera.offset.x > 1920);
        const auto ended = openingSample(OpeningSequenceElement::screen, sequence, roster,
                                         sequence.duration, 1920, 1080);
        QCOMPARE(ended.scale, 1.0);
        QCOMPARE(ended.opacity, 1.0);
        QCOMPARE(ended.rotationY, 0.0);
        const auto sticker =
            stickerAnimationTransform(StickerAnimationPreset::slideLeft, 0, {.5, .5}, 3);
        QVERIFY(.5 + sticker.offset.x + 1.5 < 0);
        QCOMPARE(stickerAnimationTransform(StickerAnimationPreset::pop, 1, {.5, .5}, .3).scale,
                 1.0);
    }
    void compositionGeometryScalesIdenticallyForPreviewAndExport() {
        RecorderProject p;
        p.canvas.screenFrame = ScreenFrameStyle::browserLight;
        p.canvas.contentPosition = {0, 0};
        p.canvas.borderWidth = 8;
        const auto a = evaluateComposition(p, 0, 1920, 1080, 16.0 / 9, 16.0 / 9,
                                           canonicalStyleScale(1920, 1080));
        const auto b = evaluateComposition(p, 0, 3840, 2160, 16.0 / 9, 16.0 / 9,
                                           canonicalStyleScale(3840, 2160));
        QVERIFY(std::abs(a.screen.finalRect.x * 2 - b.screen.finalRect.x) < 1e-8);
        QVERIFY(std::abs(a.screen.finalRect.y * 2 - b.screen.finalRect.y) < 1e-8);
        QCOMPARE(a.screen.finalBorderWidth * 2, b.screen.finalBorderWidth);
        QCOMPARE(a.camera->rect.width * 2, b.camera->rect.width);
        QCOMPARE(a.camera->borderWidth * 2, b.camera->borderWidth);
        // Near edges include the outer border and the asymmetric browser toolbar.
        QVERIFY(std::abs(a.screen.baseRect.x - 8) < 1e-8);
        QVERIFY(std::abs(a.screen.baseRect.y - 54) < 1e-8);
        p.canvas.screenFrame = ScreenFrameStyle::none;
        p.canvas.padding = 0;
        p.canvas.borderWidth = 0;
        const auto covered = evaluateComposition(p, 0, 1920, 1080, 16.0 / 9);
        QCOMPARE(covered.screen.finalCornerRadius, 0.0);
        CameraMotionSample full{{1, 1}, 1, 16.0 / 9, 0, 1, 1};
        const auto camera = evaluateCamera(p.camera, full, 1, 1920, 1080);
        QCOMPARE(camera.rect, CompositionRect({0, 0, 1920, 1080}));
        QCOMPARE(camera.borderWidth, 0.0);
    }
    void splittingAndRetimingPreserveAuthoredAnimationDurations() {
        ProjectTimeline t;
        t.sourceSequence.segments = QVector<Segment>{{"a", 0, 8, 2}, {"b", 8, 2, 1}};
        t.primarySegmentAudioOverrides["a"].isSystemMuted = true;
        ZoomClip zoom;
        zoom.startTime = 2;
        zoom.endTime = 3;
        zoom.enterDuration = .7;
        t.zoomClips = {zoom};
        StickerClip sticker;
        sticker.relativePath = "assets/picture.png";
        sticker.timing = {5, 2};
        t.stickerClips = {sticker};
        const auto split = splitPrimarySegment(t, 1, "right", 10);
        QCOMPARE(split.sourceSequence.segments->size(), 3);
        QCOMPARE(split.sourceSequence.segments->at(0).sourceDuration, 2.0);
        QCOMPARE(split.sourceSequence.segments->at(1).sourceStart, 2.0);
        QCOMPARE(split.primarySegmentAudioOverrides["right"].isSystemMuted.value(), true);
        QCOMPARE(TimelineMap(10, split.sourceSequence.segments).duration(), 6.0);
        QCOMPARE(split.zoomClips[0].startTime, 2.0);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, splitPrimarySegment(t, 4, "right", 10));
        const auto fast = settingPlaybackRate(t, "a", 4, 10);
        QCOMPARE(TimelineMap(10, fast.sourceSequence.segments).duration(), 4.0);
        QCOMPARE(fast.zoomClips[0].startTime, 1.0);
        QCOMPARE(fast.zoomClips[0].duration(), 1.0);
        QCOMPARE(fast.zoomClips[0].enterDuration, .7);
        QCOMPARE(fast.stickerClips[0].timing.startTime, 3.0);
        QCOMPARE(fast.stickerClips[0].timing.duration, 2.0);
        QCOMPARE(settingPlaybackRate(t, "a", 500, 10).sourceSequence.segments->at(0).playbackRate,
                 100.0);
        QCOMPARE(t.sourceSequence.segments->at(0).playbackRate, 2.0);
        const auto cleared = settingSegmentAudio(t, "a", {});
        QVERIFY(cleared.primarySegmentAudioOverrides.isEmpty());
    }
    void joinedStickersKeepBackdropHiddenAcrossTheHandoff() {
        StickerClip a;
        a.id = "a";
        a.timing = {0, 2};
        a.relativePath = "assets/a.png";
        a.animation = StickerAnimationPreset::fade;
        a.animationCurve = ElementMotionCurve::smooth;
        a.enterDuration = .5;
        a.exitDuration = .5;
        a.hidesScreen = true;
        a.hidesCamera = true;
        auto b = a;
        b.id = "b";
        b.timing.startTime = 2;
        b.layerIndex = 1;
        StickerTransitionTrack joined({a, b});
        QVERIFY(joined.hasJoinedEntry("b"));
        const auto atBoundary = joined.sample(2);
        QCOMPARE(atBoundary.stickers.size(), 2);
        QCOMPARE(atBoundary.stickers[0].visibility, .5);
        QCOMPARE(atBoundary.stickers[1].visibility, .5);
        QCOMPARE(atBoundary.backdrop.screenSuppression, 1.0);
        QCOMPARE(atBoundary.backdrop.cameraSuppression, 1.0);
        QCOMPARE(atBoundary.backdrop.screenBlur, 0.0);
        b.timing.startTime = 1.9;
        const auto crossing = StickerTransitionTrack({a, b}).sample(1.95);
        QCOMPARE(crossing.backdrop.screenSuppression, 1.0);
        b.timing.startTime = 2.001;
        QVERIFY(!StickerTransitionTrack({a, b}).hasJoinedEntry("b"));
        const auto suppressed = StickerTransitionTrack({a}).sample(0, true);
        QCOMPARE(suppressed.stickers[0].visibility, 1.0);
        a.timing.duration = .1;
        a.enterDuration = 1;
        a.exitDuration = 1;
        const auto shortClip = StickerTransitionTrack({a}).sample(.05);
        QCOMPARE(shortClip.stickers[0].visibility, 1.0);
    }
    void exportRequiresMediaAccordingToEditsRatherThanCaptureSwitches() {
        RecorderProject p;
        p.capture.recordsSystemAudio = false;
        p.audio.isSystemMuted = true;
        p.timeline.sourceSequence.segments = QVector<Segment>{{"retained", 0, 3, 1}};
        p.media = MediaManifest{};
        p.media->camera = MediaReference{};
        p.media->microphone = MediaReference{};
        p.audio.isMicrophoneMuted = true;
        auto muted = RequiredProjectMedia(p);
        QVERIFY(!muted.systemAudio && !muted.microphoneAudio);
        p.timeline.primarySegmentAudioOverrides["retained"].isSystemMuted = false;
        p.timeline.primarySegmentAudioOverrides["retained"].isMicrophoneMuted = false;
        auto audible = RequiredProjectMedia(p);
        QVERIFY(audible.systemAudio && audible.microphoneAudio);
        QVERIFY(audible.cameraVideo);
        p.camera.isHidden = true;
        p.media->microphone.reset();
        auto missing = RequiredProjectMedia(p);
        QVERIFY(!missing.cameraVideo && !missing.microphoneAudio);
        p.canvas.backgroundSource.kind = BackgroundSource::Kind::projectVideo;
        QVERIFY(RequiredProjectMedia(p).backgroundVideo);
    }
    void validationRejectsInvalidEditsWithoutClampingThem() {
        RecorderProject p;
        validateProject(p);
        p.canvas.padding = -1;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, validateProject(p));
        QCOMPARE(p.canvas.padding, -1.0);
        p.canvas.padding = 100;
        p.timeline.sourceSequence.segments = QVector<Segment>{{"a", 0, 2, 1}, {"b", 1, 2, 1}};
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, validateTimeline(p.timeline));
        p.timeline.sourceSequence.segments = QVector<Segment>{{"a", 3, 2, 2}, {"b", 0, 2, 1}};
        validateTimeline(p.timeline, 5);
        p.timeline.primarySegmentAudioOverrides["a"].systemVolume = 1.5;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, validateTimeline(p.timeline));
        QCOMPARE(p.timeline.primarySegmentAudioOverrides["a"].systemVolume.value(), 1.5);
        p.timeline.primarySegmentAudioOverrides.clear();
        ZoomClip a;
        a.id = "a";
        a.startTime = 0;
        a.endTime = 1;
        a.exitDuration = .5;
        ZoomClip b = a;
        b.id = "b";
        b.startTime = 1.1;
        b.endTime = 2;
        p.timeline.zoomClips = {a, b};
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, validateTimeline(p.timeline));
        p.timeline.zoomClips[1].startTime = 1.005;
        validateTimeline(p.timeline);
        p.timeline.zoomClips[1].startTime = 1.5;
        validateTimeline(p.timeline);
        MosaicClip mosaic;
        mosaic.sourceRect.x = .99;
        p.timeline.mosaicClips = {mosaic};
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, validateTimeline(p.timeline));
        p.timeline.mosaicClips.clear();
        StickerClip sticker;
        sticker.relativePath = "assets/../image.png";
        p.timeline.stickerClips = {sticker};
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, validateTimeline(p.timeline));
        p.timeline.stickerClips[0].relativePath = "assets/image.png";
        validateProject(p);
        p.motion.screenSpringMass = std::numeric_limits<double>::quiet_NaN();
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, validateProject(p));
    }
    void projectPointerBridgesCutsButKeepsClicksExact() {
        TimelineMap map(5, QVector<Segment>{{"a", 0, 1, 1}, {"b", 3, 1, 1}});
        ProjectPointerTrack track(map, {{0, {.1, .1}},
                                        {.9, {.1, .1}},
                                        {2, {.9, .9}},
                                        {3.1, {.8, .8}, "leftClick"},
                                        {3.8, {.8, .8}}});
        MotionStyle motion;
        motion.cursor = CursorMotionStyle::none;
        const auto beforeBridge = track.evaluation(.5, motion),
                   atCut = track.evaluation(1, motion), half = track.evaluation(1.05, motion),
                   atClick = track.evaluation(1.1, motion);
        QVERIFY(beforeBridge.position && atCut.position && half.position && atClick.position);
        QVERIFY(std::abs(beforeBridge.position->x() - .1) < 1e-9);
        // C1 Hermite bridge borrows pre-cut lead time so the cursor glides smoothly across t=1.
        QVERIFY(atCut.position->x() > .1 && atCut.position->x() < .8);
        QVERIFY(half.position->x() > atCut.position->x() && half.position->x() < .8);
        QVERIFY(std::abs(atClick.position->x() - .8) < 1e-9);
        QVERIFY(atClick.cursor && atClick.cursor->isClicking);
        ZoomClip automatic;
        automatic.origin = ZoomOrigin::automatic;
        automatic.startTime = 1;
        automatic.endTime = 2;
        QVERIFY(track.automaticEntryStartsAfterCut(automatic));
        ZoomClip hardCut = automatic;
        hardCut.enterDuration = 0;
        const auto unbridged = track.evaluation(1, motion, {}, hardCut);
        QVERIFY(unbridged.position && unbridged.position->x() > .8);
        const auto entry = track.automaticCameraFocus(1, automatic);
        QVERIFY(std::abs(entry.x - .8) < 1e-9);
        QVERIFY(!track.evaluation(2, motion).position);
    }
    void automaticFocusKeepsRestAreaAndEvictsInspectorVariants() {
        TimelineMap map(4);
        ProjectPointerTrack track(
            map,
            {{0, {.5, .5}}, {1, {.54, .52}}, {2, {.54, .52}}, {3, {.9, .52}}, {3.9, {.9, .52}}});
        ZoomClip clip;
        clip.origin = ZoomOrigin::automatic;
        clip.startTime = 0;
        clip.endTime = 4;
        clip.scale = 2;
        clip.enterDuration = 0;
        const auto resting = track.automaticCameraFocus(2, clip),
                   following = track.automaticCameraFocus(3.9, clip);
        QCOMPARE(resting.x, .5);
        QCOMPARE(resting.y, .5);
        // Stable-region following stops once the pointer lies in the new rest area.
        QVERIFY(following.x > .75 && following.x < .85);
        QCOMPARE(following.y, .5);
        MotionStyle motion;
        for (int i = 0; i < 7; ++i) {
            motion.screenSpringMass = 2.0 + i * .1;
            (void)track.automaticCameraFocus(2, clip, motion);
        }
        QCOMPARE(track.cachedCameraVariantCount(), size_t(4));
        CursorStyle cursor;
        cursor.hideWhenIdle = true;
        cursor.idleDelay = .2;
        ProjectPointerTrack idle(map, {{0, {.5, .5}}, {2, {.5, .5}}});
        QVERIFY(!idle.evaluation(2.5, {}, cursor).cursor);
    }
    void screenMotionKeepsPixelOffsetsAndProjectionPivotsContinuous() {
        ScreenMotionState base;
        base.position = {.2, .4};
        base.scale = 1;
        base.rotationZ = 350;
        ScreenMotionClip a;
        a.timing = {0, 1, 1};
        a.timing.easing = ZoomEasingPreset::linear;
        a.target.position = {.8, .6};
        a.target.scale = 3;
        a.target.rotationZ = 10;
        ScreenAnchorViewport viewport{1000, 600, 500, 300, 10, 20, 0, 0, 0};
        ScreenMotionTrack track({a});
        const auto start = track.sampleLayout(0, base, {}, viewport),
                   end = track.sampleLayout(1, base, {}, viewport);
        const auto halfway = track.sampleLayout(.5, base, {}, viewport);
        QVERIFY(start.manualOffset && end.manualOffset && halfway.manualOffset);
        QVERIFY(std::abs(halfway.manualOffset->x -
                         (start.manualOffset->x + end.manualOffset->x) / 2) < 1e-4);
        QVERIFY(std::abs(halfway.manualOffset->y -
                         (start.manualOffset->y + end.manualOffset->y) / 2) < 1e-4);
        // The content crosses canvas width at scale 2; no division-by-zero jump.
        QVERIFY(std::isfinite(halfway.state.position.x));
        QVERIFY(std::abs(halfway.state.rotationZ - 360) < 1e-4);
        QCOMPARE(halfway.projectionAnchor.x, .8);
        auto b = a;
        b.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        b.timing.startTime = 1.005;
        b.target.position = {.1, .2};
        b.target.rotationZ = 20;
        a.timing.returnDuration = 1;
        ScreenMotionTrack chained({a, b});
        const auto gap = chained.sampleLayout(1.002, base, {}, viewport);
        QCOMPARE(gap.state.scale, 3.0);
        QCOMPARE(gap.projectionAnchor.x, .8);
        const auto next = chained.sampleLayout(1.505, base, {}, viewport);
        QVERIFY(std::abs(next.projectionAnchor.x - .45) < 1e-4);
        QCOMPARE(ScreenMotionTrack({a}).sampleLayout(3, base, {}, viewport).state.scale, 1.0);
        QVERIFY(!ScreenMotionTrack({a}).activeClip(2));
    }
    void projectSchemaMigrationPreservesMarkersAndMedia() {
        const QString id = "AABBCCDD-1234-4567-89AB-0123456789AB";
        QJsonObject minimal{
            {"version", 23},
            {"createdAt", "2026-10-08T12:34:56Z"},
            {"exportSettings", QJsonObject{{"frameRate", 60}, {"resolution", "原始素材"}}},
            {"timeline", QJsonObject{}},
            {"recordingMarkers",
             QJsonArray{QJsonObject{{"id", id}, {"sourceTime", 2}, {"number", 1}},
                        QJsonObject{{"id", id}, {"sourceTime", 3}, {"number", 2}},
                        QJsonObject{{"id", "12345678-1234-4567-89AB-0123456789AB"},
                                    {"sourceTime", -1},
                                    {"number", 0}}}}};
        auto p = RecorderProject::decode(minimal);
        QCOMPARE(p.version, 27);
        QCOMPARE(p.recordingMarkers.size(), 1);
        QCOMPARE(p.createdAt.toUTC().toString(Qt::ISODate), QString("2026-10-08T12:34:56Z"));
        QCOMPARE(p.title, QString("未命名录制"));
        QVERIFY(!p.media);
        auto encoded = p.encode();
        QCOMPARE(encoded["version"].toInt(), 27);
        QCOMPARE(RecorderProject::decode(encoded).encode(), encoded);
        minimal["version"] = 28;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, RecorderProject::decode(minimal));
        minimal["version"] = 22;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, RecorderProject::decode(minimal));
        minimal["version"] = 27;
        minimal["canvas"] = QJsonValue::Null;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, RecorderProject::decode(minimal));
        minimal.remove("canvas");
        minimal.remove("timeline");
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, RecorderProject::decode(minimal));
        p.version = 28;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, p.encode());
        auto media = decodeMediaManifest(
            {{"screen", QJsonObject{{"relativePath", "recordings/screen.mov"}}},
             {"camera",
              QJsonObject{{"relativePath", "recordings/camera.mov"},
                          {"startOffset", -4},
                          {"sourceTimeScale", 0},
                          {"sourceEndTime", -2},
                          {"syncAnchors", QJsonArray{QJsonObject{
                                              {"id", id}, {"sourceTime", -3}, {"offset", 20}}}}}}});
        QCOMPARE(media.camera->startOffset, 0.0);
        QVERIFY(!media.camera->sourceTimeScale);
        QCOMPARE(media.camera->syncAnchors[0].sourceTime, 0.0);
        QCOMPARE(media.camera->syncAnchors[0].offset, 10.0);
        QCOMPARE(encodeMediaManifest(decodeMediaManifest(encodeMediaManifest(media))),
                 encodeMediaManifest(media));
        QVERIFY_THROWS_EXCEPTION(
            std::invalid_argument,
            decodeMediaManifest({{"camera", QJsonObject{{"relativePath", "camera.mov"}}}}));
    }
    void cameraMotionChainsAndReturnsWithoutSubframeFlashes() {
        CameraMotionState base;
        base.position = {0, 0};
        base.size = .2;
        CameraMotionClip a;
        a.timing = {0, 1, 1};
        a.timing.easing = ZoomEasingPreset::linear;
        a.timing.returnDuration = 1;
        a.target.position = {1, 1};
        a.target.size = .8;
        CameraMotionClip b = a;
        b.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        b.timing.startTime = 1.005;
        b.target.position = {0, 1};
        b.target.layout.fullscreen = true;
        CameraMotionTrack chained({b, a});
        const auto gap = chained.sample(1.002, base, 16.0 / 9, 16.0 / 9);
        QCOMPARE(gap.position.x, 1.0);
        QCOMPARE(gap.size, .8);
        const auto half = chained.sample(1.505, base, 16.0 / 9, 16.0 / 9);
        QVERIFY(std::abs(half.position.x - .5) < 1e-5);
        QVERIFY(std::abs(half.fullscreenProgress - .5) < 1e-5);
        CameraMotionTrack single({a});
        const auto returning = single.sample(1.5, base, 16.0 / 9, 16.0 / 9);
        QVERIFY(std::abs(returning.position.x - .5) < 1e-5);
        QCOMPARE(single.sample(2.1, base, 16.0 / 9, 16.0 / 9).position.x, 0.0);
        a.timing.returnDuration = 0;
        QCOMPARE(CameraMotionTrack({a}).sample(9, base, 16.0 / 9, 16.0 / 9).position.x, 1.0);
        a.target.opacity = 0;
        const auto hidden = CameraMotionTrack({a}).sample(.5, base, 16.0 / 9, 16.0 / 9);
        QCOMPARE(hidden.position.x, 0.0);
        QCOMPARE(hidden.size, .2);
        QVERIFY(std::abs(hidden.opacity - .5) < 1e-5);
        base.opacity = 0;
        a.target.opacity = 1;
        const auto visible = CameraMotionTrack({a}).sample(.5, base, 16.0 / 9, 16.0 / 9);
        QCOMPARE(visible.position.x, 1.0);
        QCOMPARE(visible.size, .8);
        QVERIFY(std::abs(visible.opacity - .5) < 1e-5);
    }
    void timelineWireFormatPreservesUUIDAudioAndEveryTrack() {
        const QString id = "AABBCCDD-1234-4567-89AB-0123456789AB";
        ProjectTimeline t;
        t.sourceSequence.segments = QVector<Segment>{{id, 2, 8, 4}};
        PrimarySegmentAudioOverrides audio;
        audio.isSystemMuted = false;
        audio.microphoneVolume = .35;
        t.primarySegmentAudioOverrides[id] = audio;
        t.zoomClips.push_back(ZoomClip{});
        t.screenMotionClips.push_back(ScreenMotionClip{});
        t.cameraMotionClips.push_back(CameraMotionClip{});
        t.mosaicClips.push_back(MosaicClip{});
        t.stickerClips.push_back(StickerClip{});
        t.stickerClips[0].relativePath = "assets/贴图.png";
        t.stickerClips[0].layerIndex = 17;
        const auto encoded = t.encode();
        QVERIFY(encoded["primarySegmentAudioOverrides"].isArray());
        const auto values = encoded["primarySegmentAudioOverrides"].toArray();
        QCOMPARE(values[0].toString(), id);
        QCOMPARE(values[1].toObject()["isSystemMuted"].toBool(true), false);
        QCOMPARE(ProjectTimeline::decode(encoded).encode(), encoded);
        QCOMPARE(ProjectTimeline::decode({}).sourceSequence.encode(),
                 QJsonObject({{"kind", "fullRecording"}}));
        QVERIFY_THROWS_EXCEPTION(
            std::invalid_argument,
            ProjectTimeline::decode({{"primarySegmentAudioOverrides", QJsonObject{}}}));
        QVERIFY_THROWS_EXCEPTION(
            std::invalid_argument,
            ProjectTimeline::decode({{"primarySegmentAudioOverrides", QJsonArray{id}}}));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 ProjectTimeline::decode({{"mosaicClips", QJsonArray{42}}}));
        // Decode-time repair is only applied where the original custom decoder applies it.
        auto source = t.sourceSequence.encode();
        auto segments = source["segments"].toArray();
        auto segment = segments[0].toObject();
        segment["playbackRate"] = -3;
        segments[0] = segment;
        source["segments"] = segments;
        QCOMPARE(SourceSequence::decode(source).segments->at(0).playbackRate, 1.0);
        QCOMPARE(PrimarySegmentAudioOverrides::decode({{"systemVolume", 1.5}}).systemVolume.value(),
                 1.5);
    }
    void typedClipsRetainLegacyDefaultsAndRejectMissingRequiredFields() {
        auto timing = TransitionTiming::decode({{"startTime", 2},
                                                {"duration", 3},
                                                {"returnDuration", 7},
                                                {"leadInProgressOffset", -1}});
        QCOMPARE(timing.leadInDuration, .55);
        QCOMPARE(timing.returnDuration, 5.0);
        QCOMPARE(timing.leadInProgressOffset, 0.0);
        timing.returnDuration = 0;
        timing.preserveTransitionIntent();
        QCOMPARE(timing.preferredReturnDuration.value(), .7);
        QCOMPARE(TransitionTiming::decode(timing.encode()).encode(), timing.encode());
        MosaicClip mosaic;
        auto old = mosaic.encode();
        old["style"] = "pixelBlocks";
        old.remove("transitionStyle");
        QCOMPARE(MosaicClip::decode(old).style, MosaicEffectStyle::blur);
        old["style"] = "spotlight";
        QCOMPARE(MosaicClip::decode(old).transitionStyle, MosaicTransitionStyle::smooth);
        old.remove("sourceRect");
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, MosaicClip::decode(old));
        StickerClip sticker;
        auto legacy = sticker.encode();
        legacy.remove("animationCurve");
        legacy.remove("hidesScreen");
        const auto decoded = StickerClip::decode(legacy);
        QCOMPARE(decoded.animationCurve, ElementMotionCurve::swift);
        QVERIFY(!decoded.hidesScreen);
        legacy["layerIndex"] = 2.5;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, StickerClip::decode(legacy));
        for (int i = 0; i <= 10; ++i) {
            const auto animation = static_cast<StickerAnimationPreset>(i);
            QCOMPARE(automaticStickerExit(automaticStickerExit(animation)), animation);
        }
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, ScreenMotionState::decode({}));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, CameraMotionState::decode({}));
        const auto rect = NormalizedOverlayRect{.9, -1, 3, -2}.clamped();
        QCOMPARE(rect.x, 0.0);
        QCOMPARE(rect.y, 0.0);
        QCOMPARE(rect.width, 1.0);
        QCOMPARE(rect.height, .01);
        QVERIFY(OverlayTiming({2, 3}).contains(2));
        QVERIFY(!OverlayTiming({2, 3}).contains(5));
    }
    void zoomDecodeAndFramingRespectSourceAnchors() {
        auto clip = ZoomClip::decode(
            {{"startTime", 1}, {"endTime", 3}, {"focus", QJsonObject{{"x", 0}, {"y", 1}}}});
        QCOMPARE(clip.enterDuration, .55);
        QCOMPARE(clip.focus.x, 0.0);
        QCOMPARE(clip.focus.y, 1.0);
        auto viewport = ZoomViewportTransform::make({2, {0, 1}, 1, 2, std::nullopt});
        const auto focus = viewport.applying({0, 1});
        QVERIFY(std::abs(focus.x - .3) < 1e-12);
        QVERIFY(std::abs(focus.y - .7) < 1e-12);
        auto cropped =
            ZoomViewportTransform::make({2, {0, 1}, 1, 2, std::nullopt}, {.2, .2, .5, .5});
        QCOMPARE(cropped.translation.x, viewport.translation.x);
        QCOMPARE(cropped.translation.y, viewport.translation.y);
        auto covered = ZoomViewportTransform::make({1, {0, 0}, 1, 1, std::nullopt}, {},
                                                   CompositionRect{0, 0, 1, 1});
        QCOMPARE(covered.translation.x, 0.0);
        QCOMPARE(covered.translation.y, 0.0);
        QCOMPARE(ZoomClip::decode(clip.encode()).encode(), clip.encode());
    }
    void touchingManualZoomsInterpolateFramedEndpoints() {
        ZoomClip a;
        a.id = "a";
        a.startTime = 0;
        a.endTime = 1;
        a.scale = 2;
        a.focus = {0, 0};
        a.easing = ZoomEasingPreset::linear;
        ZoomClip b;
        b.id = "b";
        b.startTime = 1;
        b.endTime = 3;
        b.scale = 3;
        b.focus = {1, 1};
        b.easing = ZoomEasingPreset::linear;
        b.enterDuration = 1;
        ZoomTrack track({a, b});
        const auto start = track.sample(1);
        QCOMPARE(start.scale, 2.0);
        QCOMPARE(start.focus.x, 0.0);
        const auto middle = track.sample(1.5);
        QVERIFY(middle.manualViewportTransition);
        QVERIFY(std::abs(middle.scale - 2.5) < 1e-5);
        auto viewport = ZoomViewportTransform::make(middle);
        const auto from = ZoomViewportTransform::make({2, {0, 0}, 1, 2, std::nullopt}),
                   to = ZoomViewportTransform::make({3, {1, 1}, 1, 3, std::nullopt});
        QVERIFY(std::abs(viewport.translation.x - (from.translation.x + to.translation.x) / 2) <
                1e-5);
        QCOMPARE(track.activeClip(1)->id, QString("b"));
        QCOMPARE(track.adjacentPrevious(b)->id, QString("a"));
    }
    void trimmingTheOutputTailDoesNotEraseAuthoredZoomContent() {
        ZoomClip clip;
        clip.startTime = 2;
        clip.endTime = 5;
        clip.exitProgressOffset = .5;
        ZoomTrack authored({clip});
        auto bounded = authored.bounded(4);
        const auto &resolved = bounded.animations()[0];
        QVERIFY(std::abs(resolved.endTime - 3.3) < 1e-12);
        QCOMPARE(resolved.exitDuration, .7);
        QCOMPARE(resolved.exitProgressOffset, 0.0);
        QCOMPARE(authored.animations()[0].endTime, 5.0);
        QCOMPARE(bounded.bounded(8).animations()[0].endTime, 5.0);
        auto linear = zoomEasedProgress(.25, ZoomEasingPreset::linear);
        QVERIFY(std::abs(linear - .25) < 1e-5);
        QCOMPARE(zoomEasedProgress(0, ZoomEasingPreset::spring), 0.0);
        QCOMPARE(zoomEasedProgress(1, ZoomEasingPreset::spring), 1.0);
        auto effect = FocusEffect::linear();
        QVERIFY(effect.isValid());
        QCOMPARE(effect.dimming, 0.0);
        QCOMPARE(FocusEffect::normalizedAngle(-90), 270.0);
        effect.size = .01;
        QVERIFY(!effect.isValid());
    }
    void recordingChoicesKeepTheOriginalDecodeDefaults() {
        QCOMPARE(CaptureConfiguration{}.captureCodec, CaptureCodec::hevc);
        QCOMPARE(CaptureConfiguration::decode({}).captureCodec, CaptureCodec::h264);
        auto capture = CaptureConfiguration::decode(
            {{"source", "自选区域"},
             {"captureCodec", "ProRes 422"},
             {"windowID", 4294967295.0},
             {"cameraCaptureResolution", QJsonObject{{"width", 1280}, {"height", 720}}}});
        QCOMPARE(capture.source, CaptureSource::area);
        QCOMPARE(capture.captureCodec, CaptureCodec::proRes422);
        QCOMPARE(*capture.windowId, std::numeric_limits<quint32>::max());
        QCOMPARE(capture.cameraCaptureResolution->label(), QString("720p · 16:9 · 1280×720"));
        QCOMPARE(CaptureConfiguration::decode(capture.encode()).encode(), capture.encode());
        QCOMPARE(h264Compatible({7680, 4320}), QSize(4096, 2304));
        QCOMPARE(applyCaptureResolutionLimit({2160, 3840}, CaptureResolutionLimit::fullHD),
                 QSize(1080, 1920));
        QCOMPARE(applyCaptureResolutionLimit({1280, 720}, CaptureResolutionLimit::uhd),
                 QSize(1280, 720));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 CaptureConfiguration::decode({{"windowID", -1}}));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 CaptureConfiguration::decode({{"captureFrameRate", 15}}));
        for (int rate : {24, 30, 45, 60, 90, 120, 165}) {
            QCOMPARE(CaptureConfiguration::decode({{"captureFrameRate", rate}}).captureFrameRate,
                     rate);
            QCOMPARE(ExportSettings::decode({{"frameRate", rate}, {"resolution", "4K"}}).frameRate,
                     rate);
        }
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 ExportSettings::decode({{"frameRate", 60}}));
        // Phase 4: windowCaptureCompactHevc JSON backwards compatibility & round-trip.
        QCOMPARE(CaptureConfiguration::decode({}).windowCaptureCompactHevc, false);
        CaptureConfiguration compactCfg;
        compactCfg.source = CaptureSource::window;
        compactCfg.captureCodec = CaptureCodec::hevc;
        compactCfg.windowCaptureCompactHevc = true;
        const auto encodedCompact = compactCfg.encode();
        QCOMPARE(encodedCompact.value(QStringLiteral("windowCaptureCompactHevc")).toBool(), true);
        QCOMPARE(CaptureConfiguration::decode(encodedCompact).windowCaptureCompactHevc, true);
    }
    void frameGapDiagnosticsRetainConsecutiveStalls() {
        QVector<double> intervals{.02, .04, .06, .03, -1, std::numeric_limits<double>::quiet_NaN()};
        const auto diagnostics = FrameIntervalDiagnostics::consuming(intervals);
        QCOMPARE(diagnostics.sampleCount, qsizetype(4));
        QCOMPARE(diagnostics.over33Milliseconds, qsizetype(2));
        QCOMPARE(diagnostics.maximumConsecutiveOver33Milliseconds, qsizetype(2));
        QCOMPARE(diagnostics.over50Milliseconds, qsizetype(1));
        QVERIFY(std::abs(diagnostics.p50 - .035) < 1e-12);
        QCOMPARE(intervals[0], .02);
        FrameRateMeasurement measurement;
        measurement.target = 60;
        measurement.deliveredFrames = 31;
        measurement.receivedFrames = 31;
        measurement.elapsed = 1;
        QCOMPARE(measurement.actualFramesPerSecond(), 30.0);
        QCOMPARE(measurement.estimatedDroppedFrames(), qint64(30));
        measurement.writerDroppedFrames = 40;
        QCOMPARE(measurement.estimatedDroppedFrames(), qint64(40));
    }
    void pointerRemainsCausalAcrossIdleGaps() {
        PointerTrack track({{0, {.1, .2}, "move", "system.arrow", {}},
                            {1, {.9, .8}, "move", "system.pointing-hand", {}}});
        MotionStyle motion;
        motion.cursor = CursorMotionStyle::none;
        QCOMPARE(*track.samplePosition(.9, motion), QPointF(.1, .2));
        QCOMPARE(*track.samplePosition(1, motion), QPointF(.9, .8));
        QVERIFY(!track.samplePosition(-.1, motion));
        QVERIFY(!track.samplePosition(std::numeric_limits<double>::quiet_NaN(), motion));
        CursorStyle hidden;
        hidden.assetId = "system.hidden";
        auto eval = track.evaluation(.5, motion, hidden);
        QVERIFY(eval.position);
        QVERIFY(!eval.cursor);
        hidden.assetId = "system.arrow";
        hidden.hideWhenIdle = true;
        hidden.idleDelay = .2;
        QVERIFY(!track.evaluation(.5, motion, hidden).cursor);
        QVERIFY(track.evaluation(1, motion, hidden).cursor);
        PointerTrack slow({{0, {.1, .2}, "move", {}, {}}, {.4, {.12, .2}, "move", {}, {}}});
        QCOMPARE(*slow.samplePosition(.2, motion), QPointF(.11, .2));
    }
    void pointerSpringReachesEveryClickAndKeepsTheCacheBounded() {
        PointerTrack track({{0, {.1, .2}, "move", "system.arrow", {}},
                            {.01, {.2, .3}, "move", {}, {}},
                            {.037, {.4, .5}, "leftClick", "system.pointing-hand", {}},
                            {.071, {.7, .8}, "rightClick", {}, {}},
                            {.09, {.8, .9}, "move", {}, {}}});
        MotionStyle motion;
        auto first = track.evaluation(.037, motion);
        QVERIFY(first.cursor);
        QCOMPARE(*first.position, QPointF(.4, .5));
        QCOMPARE(first.cursor->clickPhase->kind, QString("leftClick"));
        QCOMPARE(first.cursor->recordedCursorAssetId, QString("system.pointing-hand"));
        auto second = track.evaluation(.071, motion);
        QCOMPARE(*second.position, QPointF(.7, .8));
        QVERIFY(std::isfinite(second.cursor->rotationRadians));
        for (int i = 0; i < 10; ++i) {
            motion.cursorSpringMass = 2 + i * .1;
            track.prewarmCursorSpring(motion);
        }
        QCOMPARE(track.cachedSpringVariantCount(), size_t(2));
        PointerTrack cancelled({{0, {.1, .1}, "move", {}, {}}, {60, {.9, .9}, "move", {}, {}}});
        cancelled.prewarmCursorSpring(motion, [] { return true; });
        QCOMPARE(cancelled.cachedSpringVariantCount(), size_t(0));
    }
    void nonUniformPointerKnotsDoNotOvershootOrReverse() {
        PointerTrack track({{0, {.1, .1}, "move", {}, {}},
                            {.1, {.11, .1}, "move", {}, {}},
                            {.101, {.9, .1}, "move", {}, {}},
                            {.11, {.91, .1}, "move", {}, {}}});
        MotionStyle motion;
        motion.cursor = CursorMotionStyle::rapid;
        double previous = .11;
        for (int i = 0; i <= 100; ++i) {
            const auto p = track.samplePosition(.1 + .001 * i / 100, motion);
            QVERIFY(p);
            QVERIFY(p->x() >= previous - 1e-12);
            QVERIFY(p->x() <= .9 + 1e-12);
            previous = p->x();
        }
        QCOMPARE(track.eventsInRange(.1, .101).size(), 2);
    }
    void concurrentCacheRequestsShareOneBuildAndCancellationDoesNotPoisonIt() {
        BoundedCache<int, int> cache(2);
        std::atomic<int> builds = 0;
        std::promise<void> release;
        const auto ready = release.get_future().share();
        auto build = [&] {
            ++builds;
            ready.wait();
            return 42;
        };
        auto a = std::async(std::launch::async, [&] { return cache.value(1, build); });
        auto b = std::async(std::launch::async, [&] { return cache.value(1, build); });
        release.set_value();
        QCOMPARE(a.get(), 42);
        QCOMPARE(b.get(), 42);
        QCOMPARE(builds.load(), 1);
        QVERIFY(!cache.valueIfBuilt(2, [] { return std::optional<int>{}; }));
        QCOMPARE(cache.count(), size_t(1));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, cache.value(2, []() -> int {
            throw std::runtime_error("failed build");
        }));
        QCOMPARE(cache.value(2, [] { return 7; }), 7);
    }
    void sourceCanvasDefaultsAndNativeDimensions() {
        const auto defaults = CanvasStyle::decode({});
        QCOMPARE(defaults.padding, 100.0);
        QCOMPARE(defaults.cornerRadius, 24.0);
        QCOMPARE(defaults.backgroundSource.value, QString("黑曜石网格"));
        QCOMPARE(defaults.insetOpacity, .125);
        CanvasStyle canvas;
        canvas.crop = {.1, .1, .5, .5};
        QCOMPARE(canvas.pixelDimensions(CanvasResolution::source, std::nullopt, QSize{3840, 2160}),
                 QSize(1920, 1080));
        canvas.aspectRatio = CanvasAspectRatio::square;
        QCOMPARE(canvas.pixelDimensions(CanvasResolution::source, std::nullopt, QSize{3840, 2160}),
                 QSize(1080, 1080));
        canvas.aspectRatio = CanvasAspectRatio::portrait;
        QCOMPARE(canvas.pixelDimensions(CanvasResolution::fullHD), QSize(1080, 1920));
        canvas.aspectRatio = CanvasAspectRatio::cinema;
        QCOMPARE(canvas.pixelDimensions(CanvasResolution::ultraHD), QSize(3840, 1606));
        canvas.aspectRatio = CanvasAspectRatio::adaptive;
        QCOMPARE(canvas.pixelDimensions(CanvasResolution::fullHD, .5), QSize(960, 1920));
        auto crop = NormalizedCrop::fromEdges(.2, .1, .3, .2);
        QVERIFY(std::abs(crop.width - .7) < 1e-12);
        QCOMPARE(crop.height, .5);
    }
    void styleAliasesStrictTypesAndFrameChanges() {
        auto canvas = CanvasStyle::decode(
            {{"screenFrame", "cyberNeon"}, {"patternOpacity", 2}, {"borderHex", "aabbcc"}});
        QCOMPARE(canvas.screenFrame, ScreenFrameStyle::windowDark);
        QCOMPARE(canvas.patternOpacity, 1.0);
        QCOMPARE(canvas.encode()["borderHex"].toString(), QString("#AABBCC"));
        canvas.screenFrameTitle = "保留标题";
        canvas.padding = 137;
        canvas.applyScreenFrameStyle(ScreenFrameStyle::devicePhone);
        QCOMPARE(canvas.screenFrameTitle, QString("保留标题"));
        QCOMPARE(canvas.padding, 137.0);
        QCOMPARE(canvas.screenFrameScale, .9);
        QCOMPARE(canvas.cornerRadius, 40.0);
        QCOMPARE(*canvas.screenFrameOuterCornerRadius, 64.0);
        QCOMPARE(CameraStyle::decode({{"shape", "圆角矩形"}}).shape, CameraShape::horizontal);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 CanvasStyle::decode({{"padding", "not a number"}}));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 CanvasStyle::decode({{"screenFrame", "unrecognized"}}));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 CameraStyle::decode({{"position", QJsonObject{{"x", .5}}}}));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 CursorStyle::decode({{"clickEffectStyle", "unrecognized"}}));
    }
    void openingKeepsAllEnabledElementsInsideItsDuration() {
        const auto opening = OpeningSequence::decode(
            {{"duration", .4},
             {"stagger", 1.2},
             {"includedElements", QJsonArray{"屏幕", "摄像头", "贴图", "屏幕"}},
             {"elementOrder", QJsonArray{"贴图"}}});
        QCOMPARE(opening.includedElements.size(), 3);
        QCOMPARE(opening.elementOrder.size(), 3);
        QCOMPARE(opening.elementOrder[0], OpeningSequenceElement::stickers);
        QVERIFY(std::abs(opening.stagger - .11) < 1e-12);
        auto onlyOne = OpeningSequence::decode(
            {{"duration", .4}, {"stagger", 1.2}, {"includedElements", QJsonArray{"屏幕"}}});
        QCOMPARE(onlyOne.stagger, 1.2);
        const auto serialized = opening.encode();
        QCOMPARE(OpeningSequence::decode(serialized).encode(), serialized);
    }
    void cursorLegacySettingsAndEffectDurations() {
        auto legacy = CursorStyle::decode({{"appearance", "指向手势"},
                                           {"showsClickEffect", false},
                                           {"size", 12},
                                           {"motionTiltStrength", 1}});
        QCOMPARE(legacy.assetId, QString("system.pointing-hand"));
        QCOMPARE(legacy.size, 6.0);
        QCOMPARE(legacy.motionTiltStrength, 2.0);
        QCOMPARE(legacy.clickEffectDuration(), 0.0);
        legacy.setShowsClickEffect(true);
        QCOMPARE(legacy.clickEffectDuration(), .36);
        auto glow = CursorStyle::decode(
            {{"showsClickEffect", false}, {"clickEffectStyle", "glow"}, {"clickColor", "123456"}});
        QCOMPARE(glow.clickEffectDuration(), .32);
        QVERIFY(glow.showsClickEffect());
        QCOMPARE(glow.encode()["clickColor"].toString(), QString("#123456"));
        QCOMPARE(AudioStyle::decode({{"systemVolume", 2}, {"microphoneVolume", -.5}}).systemVolume,
                 1.0);
        QCOMPARE(MotionStyle::decode({{"defaultZoomTransitionDuration", 10}})
                     .defaultZoomTransitionDuration,
                 5.0);
    }
    void reorderedRetimedCuts() {
        TimelineMap map(10, QVector<Segment>{{"b", 6, 4, 2}, {"a", 0, 2, .5}});
        QCOMPARE(map.duration(), 6.0);
        QCOMPARE(*map.sourceTime(1), 8.0);
        QCOMPARE(*map.sourceTime(2), 0.0);
        QCOMPARE(*map.outputTime(1), 4.0);
        QVERIFY(!map.outputTime(3));
        QVERIFY(!map.sourceTime(6));
        QVERIFY(!map.sourceTime(std::numeric_limits<double>::quiet_NaN()));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, TimelineMap(10, QVector<Segment>{}));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 TimelineMap(10, QVector<Segment>{{"a", 0, 3, 1}, {"b", 2, 4, 1}}));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 TimelineMap(10, QVector<Segment>{{"a", 0, 3, 1}, {"a", 4, 2, 1}}));
    }
    void cutSeedsRetainMetadataWithoutInventingClicks() {
        TimelineMap map(10, QVector<Segment>{{"b", 6, 2, 2}, {"a", 0, 2, 1}});
        PointerEvent initial{0, {1, 2}, "move", "arrow", {"shift"}};
        PointerEvent click{5, {50, 60}, "leftClick", "hand", {"command"}};
        auto groups = map.mapPointerEvents({click, initial, {7, {70, 80}, "rightClick", {}, {}}});
        QCOMPARE(groups.size(), 2);
        QCOMPARE(groups[0].events.size(), 2);
        QCOMPARE(groups[0].events[0].time, 0.0);
        QCOMPARE(groups[0].events[0].kind, QString("move"));
        QCOMPARE(groups[0].events[0].cursorAsset, QString("hand"));
        QCOMPARE(groups[0].events[0].modifiers, QStringList{"command"});
        QCOMPARE(groups[0].events[1].time, .5);
        QCOMPARE(groups[1].events[0].time, 1.0);
    }
    void outputUsesIntegerPresentationTimes() {
        OutputFrameSchedule exact(1, 60);
        QCOMPARE(exact.count(), qint64(60));
        QCOMPARE(exact.frame(59)->value, qint64(88500));
        QVERIFY(!exact.frame(60));
        OutputFrameSchedule rounded(std::nextafter(1.0, 2.0), 60);
        QCOMPARE(rounded.count(), qint64(60));
        OutputFrameSchedule partial(1.001, 60);
        QCOMPARE(partial.count(), qint64(61));
        OutputFrameSchedule empty(0, 30);
        QCOMPARE(empty.count(), qint64(0));
        for (int rate : {24, 30, 45, 60, 90, 120, 165}) {
            OutputFrameSchedule s(1, rate);
            QCOMPARE(s.count(), qint64(rate));
            QCOMPARE(s.frame(rate - 1)->value + s.frameTicks(), qint64(s.timescale()));
        }
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, OutputFrameSchedule(1, 15));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, OutputFrameSchedule(-1, 30));
    }
    void auxiliaryClockAndPointerPreroll() {
        MediaSyncAnchorCurve curve({{4, .4, "a"}, {8, -.4, "b"}});
        QCOMPARE(curve.offset(-1), 0.0);
        QCOMPARE(curve.offset(2), .2);
        QVERIFY(std::abs(curve.offset(6)) < 1e-12);
        QCOMPARE(curve.offset(10), -.4);
        QCOMPARE(*inferAuxiliaryRate(0, 10.2, 0, 10), 1.02);
        QVERIFY(!inferAuxiliaryRate(0, 3, 0, 10));
        auto events = alignPointerTimeline(
            {{1, {10, 10}, "leftClick", "hand", {"shift"}}, {3, {30, 30}, "move", {}, {}}}, 0, 2);
        QCOMPARE(events.size(), 2);
        QCOMPARE(events[0].time, 0.0);
        QCOMPARE(events[0].kind, QString("move"));
        QCOMPARE(events[0].modifiers, QStringList{"shift"});
        QCOMPARE(events[1].time, 1.0);
    }
    void auxiliaryPlansRespectRealGapsAndRationalCuts() {
        TimelineMap map(10, QVector<Segment>{{"a", 0, 3, 1}, {"b", 5, 3, 2}});
        MediaReference ref;
        ref.startOffset = 1;
        ref.sourceStartTime = 2;
        ref.sourceTimeScale = 1.01;
        MediaTimelinePlacement placement(ref, 0, 12, 10);
        TimelineMediaPlan auxiliary(map, placement);
        QVERIFY(!auxiliary.sourceTime(.5));
        QCOMPARE(*auxiliary.sourceTime(1), 2.0);
        QCOMPARE(auxiliary.slices().size(), 2);
        QCOMPARE(auxiliary.slices()[1].sourceTimeScale, 2.02);
        QVERIFY(std::abs(*auxiliary.sourceTime(3) - (2 + 4 * 1.01)) < 1e-12);
        QVERIFY(!auxiliary.sourceTime(4.5));
        TimelineMap fractions(4, QVector<Segment>{{"a", .1, .2, 1}, {"b", 1, .2, 1}});
        MediaTimelinePlacement full(MediaReference{}, 0, 4, 4);
        TimelineMediaPlan exact(fractions, full);
        QCOMPARE(exact.slices()[0].duration, .2);
        QCOMPARE(exact.slices()[1].outputStart, .2);
        QCOMPARE(exact.slice(std::nextafter(.2, 0))->segmentId, QString("b"));
        QCOMPARE(*exact.sourceTime(std::nextafter(.2, 0)), 1.0);
    }
    void unavailableLeadAndSyncKnotsUseTheOriginalClock() {
        MediaReference ref;
        ref.sourceTimeScale = 2;
        MediaTimelinePlacement lead(ref, 2, 8, 10);
        QCOMPARE(lead.timelineStart, 2.0);
        QCOMPARE(lead.sourceStart, 2.0);
        QCOMPARE(lead.playableDuration, 4.0);
        TimelineMap map(8);
        MediaTimelinePlacement full(MediaReference{}, 0, 12, 8);
        TimelineMediaPlan corrected(map, full, {{4, .4, "a"}, {8, -.4, "b"}},
                                    MediaTimeRange{0, 12});
        QCOMPARE(corrected.slices().size(), 2);
        QCOMPARE(corrected.slices()[0].sourceTimeScale, 1.1);
        QVERIFY(std::abs(*corrected.sourceTime(6) - 6) < 1e-12);
        MediaManifest manifest;
        manifest.camera = MediaReference{};
        manifest.pointerEvents = MediaReference{};
        manifest.pointerEvents->sourceStartTime = 2;
        ProjectTimelineMediaPlan combined(
            std::nullopt, manifest, {5, 8}, MediaTimeRange{6, 7}, MediaTimeRange{0, 8},
            std::nullopt, {{1, {10, 10}, "leftClick", {}, {}}, {3, {30, 30}, "move", {}, {}}});
        QCOMPARE(combined.primarySourceTimeOffset, 5.0);
        QVERIFY(!combined.systemAudio->sourceTime(.5));
        QCOMPARE(*combined.systemAudio->sourceTime(1), 6.0);
        QVERIFY(combined.camera);
        QCOMPARE(combined.pointer.segments()[0].track.events()[0].time, 0.0);
        QCOMPARE(combined.pointer.segments()[0].track.events()[0].kind, QString("move"));
    }
    void projectiveMappingRoundTripsAndHitsEdges() {
        CompositionRect source{10, 20, 1920, 1080};
        auto identity = projectScreen(source, 0, 0, 0, 1);
        QCOMPARE(identity.topLeft.x, 10.0);
        QCOMPARE(identity.bottomRight.y, 1100.0);
        auto quad = projectScreen(source, 23, -17, 11, 1.2);
        auto mapper = quad.projector(source);
        QVERIFY(mapper);
        for (auto point :
             std::array<CompositionPoint, 4>{{{10, 20}, {1930, 1100}, {970, 560}, {-100, 400}}}) {
            auto mapped = mapper->project(point);
            QVERIFY(mapped);
            auto back = mapper->unproject(*mapped);
            QVERIFY(back);
            QVERIFY(std::abs(back->x - point.x) < 1e-8);
            QVERIFY(std::abs(back->y - point.y) < 1e-8);
        }
        QVERIFY(quad.contains(quad.center()));
        QVERIFY(quad.contains(quad.topLeft));
        QVERIFY(!quad.contains({-10000, -10000}));
        ProjectedScreenQuad degenerate{{0, 0}, {1, 0}, {2, 0}, {3, 0}};
        QVERIFY(!degenerate.contains({1, 0}));
        QVERIFY(!quad.projector({0, 0, 0, 100}));
    }
    void cameraFillPreservesSourceGeometry() {
        auto fill = cameraContentFill(1920, 1080, {10, 20, 300, 300}, {.25, .75}, 2);
        QVERIFY(fill);
        QVERIFY(fill->destination.width >= 300);
        QVERIFY(fill->destination.height >= 300);
        auto corner = fill->destinationPoint({fill->visibleSource.x, fill->visibleSource.y}, false);
        QVERIFY(std::abs(corner.x - 10) < 1e-9);
        QVERIFY(std::abs(corner.y - 20) < 1e-9);
        auto mirrored = fill->destinationPoint({100, 50}, true);
        auto corresponding = fill->destinationPoint({1820, 50}, false);
        QCOMPARE(mirrored.x, corresponding.x);
        QCOMPARE(mirrored.y, corresponding.y);
        QVERIFY(!cameraContentFill(0, 1080, {0, 0, 300, 300}));
    }
    void authoredCurvesColorsAndHalfOpenRanges() {
        QCOMPARE(HexColor::parse(" #aB12fF ")->hexString(), QString("#AB12FF"));
        QVERIFY(!HexColor::parse("#123"));
        QVERIFY(!HexColor::parse("FF0011FF"));
        auto range = MediaTimeRange::create(2, 4);
        QVERIFY(range);
        QCOMPARE(*range->bucketIndex(4, 4), 2);
        QVERIFY(!range->bucketIndex(6, 4));
        QVERIFY(!range->bucketIndex(1, 4));
        ZoomBezierCurve linear(0, 0, 1, 1);
        for (int i = 0; i <= 100; ++i)
            QVERIFY(std::abs(linear.value(i / 100.0) - i / 100.0) < 1e-5);
        QCOMPARE(elementMotionProgress(.5, ElementMotionCurve::smooth), .5);
        QCOMPARE(elementMotionProgress(.5, ElementMotionCurve::swift), .9375);
        QCOMPARE(elementMotionProgress(.5, ElementMotionCurve::gentle), .875);
        QCOMPARE(customAspectRatio(0, 1), 16.0 / 9);
        QCOMPARE(customAspectRatio(100, 1), 10.0);
        QCOMPARE(exportVideoBitrate(1920, 1080, 60), qint64(20736000));
        QCOMPARE(exportVideoBitrate(3840, 2160, 120), qint64(130000000));
    }
    void workspaceCompressionAccountsForScreenPressure() {
        EditorWorkspaceLayout spacious{{1800, 1000}, QSizeF{2560, 1440}};
        QCOMPARE(spacious.compression(), 0.0);
        QCOMPARE(spacious.toolbarHeight(), 72.0);
        EditorWorkspaceLayout constrained{{1800, 1000}, QSizeF{1408, 940}};
        QCOMPARE(constrained.compression(), 1.0);
        QCOMPARE(constrained.toolbarHeight(), 56.0);
        QCOMPARE(constrained.inspectorWidth(), 384 * .86);
        QVERIFY(constrained.timelineHeight(1000, 600) <= 600 * .44);
        EditorWorkspaceLayout medium{{1260, 710}, std::nullopt};
        QCOMPARE(medium.compression(), .5);
        QCOMPARE(medium.toolbarHeight(), 64.0);
    }
    void isoTrackRangesFollowEditListsAndPreferredTransform() {
        const QByteArray mvhd = fullBox("mvhd", be32(0) + be32(0) + be32(1000) + be32(3000) +
                                                    QByteArray(80, 0));
        // Rotated 90 degrees: a=0 b=1 c=-1 d=0, natural 1920x1080, 60 samples/2 s.
        const QByteArray video =
            box("trak", tkhd(2000, 0, 0x10000, -0x10000, 0, 1920, 1080) +
                            mdia("vide", 600, 1200, 60));
        // Leading empty edit (media_time -1) of 1 s, then 2 s of media.
        const QByteArray elst = fullBox("elst", be32(2) + be32(1000) + be32(0xffffffffu) +
                                                    be32(0x10000) + be32(2000) + be32(1024) +
                                                    be32(0x10000));
        const QByteArray audio = box("trak", tkhd(3000, 0x10000, 0, 0, 0x10000, 0, 0) +
                                                 box("edts", elst) +
                                                 mdia("soun", 48000, 96000, 94));
        const auto tracks = parseIsoMovieTracks(mvhd + video + audio);
        QVERIFY(tracks && tracks->size() == 2);
        const auto &v = (*tracks)[0];
        QCOMPARE(v.kind, IsoMediaTrack::Kind::video);
        QCOMPARE(v.timeRange->start, 0.0);
        QCOMPARE(v.timeRange->duration, 2.0);
        QCOMPARE(v.displayedWidth, std::optional<double>(1080));
        QCOMPARE(v.displayedHeight, std::optional<double>(1920));
        QCOMPARE(v.nominalFrameRate, std::optional<double>(30));
        QCOMPARE(v.transform, (std::array<double, 4>{0, 1, -1, 0}));
        const auto &a = (*tracks)[1];
        QCOMPARE(a.kind, IsoMediaTrack::Kind::audio);
        QCOMPARE(a.timeRange->start, 1.0);
        QCOMPARE(a.timeRange->duration, 2.0);
        QVERIFY(!a.displayedWidth && !a.nominalFrameRate);
        // Media time 1024/48000 is shown at movie time 1 s.
        QCOMPARE(a.mediaToMovieOffset, 1 - 1024 / 48000.);
        QCOMPARE(a.mediaEditCount, 1);
        QCOMPARE(v.mediaToMovieOffset, 0.0);
        // Truncated boxes are rejected rather than read past their parent.
        QVERIFY(!parseIsoMovieTracks(mvhd.left(12)));
        const auto truncated = parseIsoMovieTracks(mvhd + video.left(video.size() - 9));
        QVERIFY(truncated && truncated->size() == 0);
        // Fragmented MP4 (mvex/mehd): tkhd and mdhd durations are 0; movie/mehd supplies the range.
        const QByteArray fragVideo =
            box("trak", tkhd(0, 0x10000, 0, 0, 0x10000, 1920, 1080) + mdia("vide", 10000000, 0, 0));
        const QByteArray fragAudio =
            box("trak", tkhd(0, 0x10000, 0, 0, 0x10000, 0, 0) + mdia("soun", 48000, 0, 0));
        const QByteArray mehdV1 = box("mehd", QByteArray("\x01\x00\x00\x00", 4) + be32(0) + be32(4500));
        const QByteArray mvex = box("mvex", mehdV1);
        const auto fragTracks = parseIsoMovieTracks(mvhd + fragVideo + fragAudio + mvex);
        QVERIFY(fragTracks && fragTracks->size() == 2);
        QVERIFY((*fragTracks)[0].isFragmented && (*fragTracks)[0].timeRange.has_value());
        QCOMPARE((*fragTracks)[0].timeRange->start, 0.0);
        QCOMPARE((*fragTracks)[0].timeRange->duration, 4.5);
        QVERIFY((*fragTracks)[1].isFragmented && (*fragTracks)[1].timeRange.has_value());
        QCOMPARE((*fragTracks)[1].timeRange->duration, 4.5);
    }    void cameraLetterboxFindsBarsButNotDarkOrFullFrames() {
        namespace L = CameraLetterboxAnalysis;
        const auto near = [](double actual, double expected) {
            return std::abs(actual - expected) <= 2.5 / 360;
        };
        // Pillarbox: 15% black on both sides of a flat grey picture.
        QImage pillar(640, 360, QImage::Format_RGB32);
        pillar.fill(Qt::black);
        QPainter(&pillar).fillRect(96, 0, 448, 360, QColor(128, 128, 128));
        const auto pillarCrop = L::contentBounds(pillar);
        QVERIFY(pillarCrop);
        QVERIFY(near(pillarCrop->x, 55.0 / 360));
        QVERIFY(near(pillarCrop->x + pillarCrop->width, 305.0 / 360));
        QCOMPARE(pillarCrop->y, 0.0);
        QCOMPARE(pillarCrop->height, 1.0);
        // Portrait container: textured landscape band in the centre, bright
        // flat padding above/below is not camera content.
        QImage portrait(360, 640, QImage::Format_RGB32);
        portrait.fill(QColor(200, 200, 200));
        for (int y = 224; y < 416; ++y)
            for (int x = 0; x < 360; ++x)
                portrait.setPixel(x, y, ((x / 3 + y / 5) % 2) ? qRgb(240, 90, 40) : qRgb(20, 60, 30));
        const auto band = L::contentBounds(portrait);
        QVERIFY(band);
        QCOMPARE(band->x, 0.0);
        QCOMPARE(band->width, 1.0);
        QVERIFY(std::abs(band->y - 224.0 / 640) < .015);
        QVERIFY(std::abs(band->y + band->height - 416.0 / 640) < .015);
        QImage dark(320, 180, QImage::Format_RGB32);
        dark.fill(QColor(3, 3, 3));
        QVERIFY(!L::contentBounds(dark));
        QImage full(320, 180, QImage::Format_RGB32);
        full.fill(QColor(90, 90, 90));
        QVERIFY(!L::contentBounds(full));
        QVERIFY(!L::contentBounds(QImage()));
    }
    void cameraLetterboxStableCropIgnoresOutliers() {
        namespace L = CameraLetterboxAnalysis;
        QVERIFY(!L::stableCrop({}));
        const QVector<NormalizedCrop> samples{{0, .30, 1, .40}, {0, .31, 1, .39},
                                              {0, .29, 1, .41}, {0, 0, 1, 1},
                                              {.4, .4, .2, .2}};
        QCOMPARE(L::stableCrop(samples), std::optional(NormalizedCrop{0, .30, 1, .40}));
        // Equal-sized groups prefer the smaller median area.
        QCOMPARE(L::stableCrop({{0, 0, 1, 1}, {0, .3, 1, .4}}),
                 std::optional(NormalizedCrop{0, .3, 1, .4}));
        QCOMPARE(L::samplingFractions().size(), qsizetype(9));
        QCOMPARE(L::samplingFractions().front(), .1);
        QVERIFY(std::abs(L::samplingFractions().back() - .9) < 1e-12);
        const NormalizedCrop crop{.1, .25, .8, .5};
        QCOMPARE(L::pixelCropRect({1000, 400}, crop), QRectF(100, 100, 800, 200));
        QCOMPARE(L::croppedDisplaySize(QSizeF(1000, 400), crop), std::optional(QSizeF(800, 200)));
        QCOMPARE(L::croppedDisplaySize(QSizeF(1000, 400), std::nullopt),
                 std::optional(QSizeF(1000, 400)));
        QVERIFY(!L::croppedDisplaySize(std::nullopt, crop));
    }    void openingRosterKeepsAuthoredOrderAndFirstFrameStickers() {
        using E = OpeningSequenceElement;
        OpeningSequence opening;
        opening.elementOrder = {E::stickers, E::camera, E::screen};
        opening.includedElements = {E::screen, E::stickers};
        // Available ignores inclusion (the inspector lists every candidate).
        QCOMPARE(opening.availableElements(true, true), (QVector<E>{E::stickers, E::camera, E::screen}));
        QCOMPARE(opening.availableElements(false, false), QVector<E>{E::screen});
        QCOMPARE(opening.participatingElements(true, true), (QVector<E>{E::stickers, E::screen}));
        QCOMPARE(opening.participatingElements(true, false), QVector<E>{E::screen});
    }    void waveformAccumulatorKeepsTimestampGapsAndExactBucketEdges() {
        // MediaAnalysis.swift: buckets come from presentation time, never from
        // a running sample index, so an absent span stays silent.
        TimestampedWaveformAccumulator gap(*MediaTimeRange::create(0, 4), 4);
        const std::vector<qint16> loud(48000, 16384);
        gap.record(loud, 1, 48000, 0);
        gap.record(loud, 1, 48000, 2);
        QCOMPARE(gap.peaks(), (QVector<double>{.5, 0, .5, 0}));
        // Frame 4800 at 48 kHz begins bucket 1 exactly; it must not leak back.
        TimestampedWaveformAccumulator edge(*MediaTimeRange::create(0, .2), 2);
        std::vector<qint16> stereo(9600 * 2, 0);
        for (int frame = 0; frame < 9600; ++frame) {
            stereo[size_t(frame) * 2] = frame < 4800 ? 1000 : 0;
            stereo[size_t(frame) * 2 + 1] = frame < 4800 ? 0 : -2000;
        }
        stereo[4799 * 2 + 1] = 0;
        edge.record(stereo, 2, 48000, 0);
        QCOMPARE(edge.peaks(), (QVector<double>{1000 / 32768., 2000 / 32768.}));
        // A track whose first audio sample starts later than zero clips by range.
        TimestampedWaveformAccumulator offset(*MediaTimeRange::create(1, 1), 2);
        const std::vector<qint16> full(2000, -32768);
        offset.record(full, 1, 1000, 0);
        QCOMPARE(offset.peaks(), (QVector<double>{1, 1}));
        TimestampedWaveformAccumulator outside(*MediaTimeRange::create(1, 1), 2);
        outside.record(full, 1, 1000, 2);
        outside.record(full, 1, 1000, std::nan(""));
        outside.record(full, 0, 1000, 1);
        QCOMPARE(outside.peaks(), (QVector<double>{0, 0}));
    }
    void waveformNormalizationAndCancellation() {
        TimestampedWaveformAccumulator accumulator(*MediaTimeRange::create(0, 1), 4);
        accumulator.record(.012, .1);
        accumulator.record(1, .3);
        accumulator.record(.506, .6);
        accumulator.record(-1, .9);
        accumulator.record(2, 1);
        const auto samples = accumulator.normalizedSamples();
        QCOMPARE(samples[0], 0.0);
        QCOMPARE(samples[1], 1.0);
        QVERIFY(std::abs(samples[2] - std::pow(.494 / .988, .95)) < 1e-12);
        QCOMPARE(samples[3], 0.0); // silence has no manufactured minimum bar
        QCOMPARE(TimestampedWaveformAccumulator(*MediaTimeRange::create(0, 1), 0).peaks().size(),
                 qsizetype(1));
        TimestampedWaveformAccumulator cancelled(*MediaTimeRange::create(0, 1), 160);
        const std::vector<qint16> pcm(48000, 1);
        QVERIFY_THROWS_EXCEPTION(MediaAnalysisCancelled,
                                 cancelled.record(pcm, 1, 48000, 0, [] { return true; }));
    }
    void exportCodecQualityTiersAndDimensions() {
        // Default unset videoCodec/quality preserves backwards-compatible JSON and falls back cleanly.
        ExportSettings defaults;
        QVERIFY(!defaults.videoCodec.has_value());
        QVERIFY(!defaults.quality.has_value());
        QCOMPARE(defaults.resolvedVideoCodec(), ExportVideoCodec::h264);
        QCOMPARE(defaults.resolvedQuality(), ExportQuality::high);
        QCOMPARE(defaults.resolvedVideoCodec(ExportVideoCodec::hevc), ExportVideoCodec::hevc);
        QCOMPARE(defaults.resolvedQuality(ExportQuality::maximum), ExportQuality::maximum);
        const auto encodedDefault = defaults.encode();
        QVERIFY(!encodedDefault.contains("videoCodec"));
        QVERIFY(!encodedDefault.contains("quality"));
        QCOMPARE(ExportSettings::decode(encodedDefault), defaults);

        // Explicit codec & quality round-trip.
        ExportSettings custom;
        custom.videoCodec = ExportVideoCodec::hevc;
        custom.quality = ExportQuality::compact;
        QCOMPARE(ExportSettings::decode(custom.encode()), custom);

        // H.264 caps output dimensions to 4096 even pixels; HEVC restores native pixels.
        ExportSettings h264Settings;
        h264Settings.videoCodec = ExportVideoCodec::h264;
        const QSize clamped = h264Settings.outputDimensions({5120, 2880});
        QCOMPARE(clamped.width(), 4096);
        QCOMPARE(clamped.height(), 2304);
        QCOMPARE(clamped.width() % 2, 0);
        QCOMPARE(clamped.height() % 2, 0);
        QCOMPARE(custom.outputDimensions({5120, 2880}), QSize(5120, 2880));

        // Quality & codec delivery bitrate scaling.
        const int compactH264 =
            exportDeliveryVideoBitrate(1920, 1080, 60, ExportVideoCodec::h264, ExportQuality::compact);
        const int highH264 =
            exportDeliveryVideoBitrate(1920, 1080, 60, ExportVideoCodec::h264, ExportQuality::high);
        const int maxH264 =
            exportDeliveryVideoBitrate(1920, 1080, 60, ExportVideoCodec::h264, ExportQuality::maximum);
        const int highHevc =
            exportDeliveryVideoBitrate(1920, 1080, 60, ExportVideoCodec::hevc, ExportQuality::high);
        QVERIFY(compactH264 < highH264);
        QVERIFY(highH264 < maxH264);
        QVERIFY(highHevc < highH264);
        QVERIFY(std::abs(double(highHevc) / double(highH264) - 0.75) < 0.01);
    }
    void cameraBeautyAndCameraOnlyConfigContracts() {
        // CaptureSource::cameraOnly round-trip and helper.
        CaptureConfiguration cfg;
        cfg.source = CaptureSource::cameraOnly;
        cfg.recordsCamera = true;
        cfg.cameraDeviceId = QStringLiteral("cam-0");
        QVERIFY(!capturesDesktop(cfg.source));
        QVERIFY(capturesDesktop(CaptureSource::display));
        const auto encodedCfg = cfg.encode();
        QCOMPARE(encodedCfg.value("source").toString(), QStringLiteral("仅摄像头"));
        QCOMPARE(CaptureConfiguration::decode(encodedCfg).source, CaptureSource::cameraOnly);

        // CameraStyle omits beauty key when disabled, persists when enabled.
        CameraStyle style;
        QVERIFY(!style.beauty.isEnabled());
        QVERIFY(!style.encode().contains("beauty"));
        style.beauty = {0.45, 0.30};
        QVERIFY(style.beauty.isEnabled());
        const auto encodedStyle = style.encode();
        QVERIFY(encodedStyle.contains("beauty"));
        QCOMPARE(CameraStyle::decode(encodedStyle).beauty, style.beauty);

        // Skin weight distinguishes skin tone from pure blue background.
        QVERIFY(cameraBeautySkinWeight(215, 165, 138) > 0.7f);
        QVERIFY(cameraBeautySkinWeight(20, 40, 220) < 0.02f);

        // applyCameraBeauty lifts skin region brightness while preserving blue background.
        QImage frame(32, 32, QImage::Format_ARGB32);
        frame.fill(QColor(20, 40, 220));
        for (int y = 8; y < 24; ++y)
            for (int x = 8; x < 24; ++x)
                frame.setPixelColor(x, y, QColor(180, 130, 108));
        const QImage beautified = applyCameraBeauty(frame, {0.35, 0.50});
        QCOMPARE(beautified.pixelColor(2, 2), QColor(20, 40, 220));
        QVERIFY(beautified.pixelColor(16, 16).red() > 180);
        QVERIFY(beautified.pixelColor(16, 16).green() > 130);
    }
    void batchBCDataModelsAndDetachReattachContracts() {
        // 1. Backwards-compatible JSON: empty optional collections are omitted.
        RecorderProject legacy;
        const auto legacyJson = legacy.encode();
        QVERIFY(!legacyJson.contains("additionalSources"));
        const auto legacyTl = legacyJson.value("timeline").toObject();
        QVERIFY(!legacyTl.contains("audioClips"));
        QVERIFY(!legacyTl.contains("videoClips"));
        QVERIFY(!legacyTl.contains("mediaAssets"));

        // 2. Multi-recording TimelineMap & RecordingSource JSON round-trip.
        RecordingSource extra;
        extra.title = QStringLiteral("第二段录屏");
        extra.media.screen = MediaReference{QStringLiteral("media/sources/extra/screen.mp4")};
        extra.colorIndex = 1;
        extra.duration = 6.0;

        RecorderProject multi;
        multi.additionalSources.push_back(extra);
        Segment segPrimary{QStringLiteral("00000000-0000-4000-8000-000000000010"), 0.0, 5.0, 1.0};
        Segment segExtra{QStringLiteral("00000000-0000-4000-8000-000000000011"), 0.0, 6.0, 1.0};
        segExtra.sourceId = extra.id;
        multi.timeline.sourceSequence.segments = QVector<Segment>{segPrimary, segExtra};

        QHash<QString, double> durations{
            {QString::fromLatin1(kPrimaryRecordingSourceId), 5.0},
            {extra.id, 6.0},
        };
        TimelineMap map(durations, multi.timeline.sourceSequence.segments);
        QCOMPARE(map.segments().size(), 2);
        QCOMPARE(map.duration(), 11.0);
        QCOMPARE(map.segments()[1].outputStart, 5.0);
        QCOMPARE(map.segments()[1].sourceId, extra.id);

        // 3. AudioClip, VideoClip, ProjectMediaAsset & StickerClip::aboveCamera round-trip.
        VideoClip vc;
        vc.name = QStringLiteral("画中画");
        vc.sourcePath = QStringLiteral("media/library/pip.mp4");
        vc.timing = {1.0, 3.0};
        vc.playbackRate = 1.5;
        vc.cornerRadius = 24.0;
        vc.aboveCamera = false;
        multi.timeline.videoClips.push_back(vc);

        ProjectMediaAsset asset;
        asset.name = QStringLiteral("bgm");
        asset.relativePath = QStringLiteral("media/library/bgm.mp3");
        asset.kind = ProjectMediaAsset::Kind::audio;
        asset.duration = 20.0;
        multi.timeline.mediaAssets.push_back(asset);

        StickerClip st;
        st.relativePath = QStringLiteral("assets/logo.png");
        st.timing = {0.5, 2.0};
        st.aboveCamera = false;
        multi.timeline.stickerClips.push_back(st);

        // 4. Detach & Re-attach primary segment audio.
        AudioClip detached;
        detached.sourcePath = QStringLiteral("media/screen.mp4");
        detached.timing = {0.0, 5.0};
        const QString detachedId =
            multi.timeline.detachPrimarySegmentAudio(segPrimary.id, map, {detached});
        QVERIFY(!detachedId.isEmpty());
        QVERIFY(multi.timeline.isPrimarySegmentAudioDetached(segPrimary.id));
        QCOMPARE(multi.timeline.audioClips.size(), 1);
        const QString groupId = multi.timeline.detachedGroupForPrimarySegment(segPrimary.id);
        QVERIFY(!groupId.isEmpty());

        validateProject(multi);
        const RecorderProject decoded = RecorderProject::decode(multi.encode());
        QCOMPARE(decoded.additionalSources.size(), 1);
        QCOMPARE(decoded.additionalSources[0].id, extra.id);
        QCOMPARE(decoded.timeline.videoClips.size(), 1);
        QCOMPARE(decoded.timeline.videoClips[0].aboveCamera, false);
        QCOMPARE(decoded.timeline.videoClips[0].playbackRate, 1.5);
        QCOMPARE(decoded.timeline.stickerClips[0].aboveCamera, false);
        QCOMPARE(decoded.timeline.audioClips.size(), 1);
        QVERIFY(decoded.timeline.isPrimarySegmentAudioDetached(segPrimary.id));
        QCOMPARE(decoded.timeline.mediaAssets.size(), 1);

        // FrameScene evaluates VideoClip overlay and respects aboveCamera=false.
        FrameSceneRequest req;
        req.time = 2.0;
        req.outputDuration = 11.0;
        const FrameScene scene = evaluateFrameScene(decoded, req);
        QCOMPARE(scene.videoOverlays.size(), 1);
        QCOMPARE(scene.videoOverlays[0].aboveCamera, false);
        QVERIFY(std::abs(scene.videoOverlays[0].sourceTime - 1.5) < 1e-6);

        // Re-attach restores native audio and removes detached clip.
        QVERIFY(multi.timeline.reattachVideoAudio(groupId));
        QVERIFY(!multi.timeline.isPrimarySegmentAudioDetached(segPrimary.id));
        QVERIFY(multi.timeline.audioClips.isEmpty());
    }
    void subtitleSrtAndPerSegmentAppearanceTransitionContracts() {
        // 1. Legacy JSON omits subtitle/segmentSceneStyles/segmentTransitions when empty.
        const QJsonObject legacyTl = RecorderProject().timeline.encode();
        QVERIFY(!legacyTl.contains("subtitleCues"));
        QVERIFY(!legacyTl.contains("subtitleStyle"));
        QVERIFY(!legacyTl.contains("segmentSceneStyles"));
        QVERIFY(!legacyTl.contains("segmentTransitions"));

        // 2. SRT parse & format round-trip (UTF-8 BOM, CRLF, multi-line, HTML tag strip).
        const QString sampleSrt = QString::fromUtf8(
            "\xEF\xBB\xBF"
            "1\r\n"
            "00:00:01,250 --> 00:00:03,750\r\n"
            "<i>你好，DogSC</i>\r\n"
            "第二行内容\r\n"
            "\r\n"
            "2\r\n"
            "00:01:05.000 --> 00:01:08.500\r\n"
            "Second cue\r\n");
        const auto parsed = SubtitleSrt::parse(sampleSrt);
        QCOMPARE(parsed.size(), 2);
        QVERIFY(std::abs(parsed[0].timing.startTime - 1.25) < 1e-6);
        QVERIFY(std::abs(parsed[0].timing.duration - 2.50) < 1e-6);
        QCOMPARE(parsed[0].text, QStringLiteral("你好，DogSC\n第二行内容"));
        QVERIFY(std::abs(parsed[1].timing.startTime - 65.0) < 1e-6);
        QVERIFY(std::abs(parsed[1].timing.duration - 3.5) < 1e-6);
        const QString formatted = SubtitleSrt::format(parsed);
        const auto reparsed = SubtitleSrt::parse(formatted);
        QCOMPARE(reparsed.size(), 2);
        QCOMPARE(reparsed[0].text, parsed[0].text);
        QVERIFY(std::abs(reparsed[1].timing.endTime() - 68.5) < 1e-3);

        // 3. Per-segment independent appearance + 240ms canvas / 360ms camera smoothstep settling.
        RecorderProject project;
        project.canvas.padding = 100.0;
        project.canvas.cornerRadius = 20.0;
        project.canvas.aspectRatio = CanvasAspectRatio::landscape;
        project.camera.size = 0.20;
        Segment seg1{QStringLiteral("00000000-0000-4000-8000-000000000101"), 0.0, 4.0, 1.0};
        Segment seg2{QStringLiteral("00000000-0000-4000-8000-000000000102"), 4.0, 4.0, 1.0};
        project.timeline.sourceSequence.segments = QVector<Segment>{seg1, seg2};
        auto seg2Style = SegmentSceneStyle::capture(project.canvas, project.camera,
                                                    project.cursorStyle, project.motion);
        seg2Style.canvas.padding = 200.0;
        seg2Style.canvas.cornerRadius = 60.0;
        seg2Style.canvas.aspectRatio = CanvasAspectRatio::portrait; // must be ignored on apply
        seg2Style.camera.size = 0.50;
        project.timeline.segmentSceneStyles[seg2.id] = seg2Style;
        project.timeline.subtitleCues = parsed;
        SubtitleStyle st;
        st.fontScale = 0.05;
        st.position = SubtitlePosition::top;
        project.timeline.subtitleStyle = st;

        validateProject(project);
        const RecorderProject decoded = RecorderProject::decode(project.encode());
        QCOMPARE(decoded.timeline.subtitleCues.size(), 2);
        QVERIFY(decoded.timeline.subtitleStyle.has_value());
        QCOMPARE(decoded.timeline.subtitleStyle->position, SubtitlePosition::top);
        QVERIFY(decoded.timeline.segmentSceneStyles.contains(seg2.id));

        // Halfway through 240ms canvas settle (t = 4.12s): smoothstep(0.5) = 0.5 -> padding = 150.
        const auto midCanvas = decoded.resolvedSceneAt(4.12, 8.0);
        QCOMPARE(midCanvas.project.canvas.aspectRatio, CanvasAspectRatio::landscape);
        QVERIFY(std::abs(midCanvas.project.canvas.padding - 150.0) < 0.5);
        QVERIFY(std::abs(midCanvas.project.canvas.cornerRadius - 40.0) < 0.5);
        // Camera settles over 360ms (t = 4.18s -> smoothstep(0.5) = 0.5 -> size = 0.35).
        const auto midCamera = decoded.resolvedSceneAt(4.18, 8.0);
        QVERIFY(std::abs(midCamera.project.camera.size - 0.35) < 0.01);
        // After transition settles (t = 5.0s): exact seg2 values.
        const auto settled = decoded.resolvedSceneAt(5.0, 8.0);
        QVERIFY(std::abs(settled.project.canvas.padding - 200.0) < 1e-6);
        QVERIFY(std::abs(settled.project.camera.size - 0.50) < 1e-6);

        // 4. Dip-to-black transition peaks across the cut seam.
        RecorderProject dipProj = decoded;
        dipProj.timeline.segmentTransitions[seg2.id] =
            SegmentTransition{SegmentTransitionKind::dipToBlack, 0.40};
        QCOMPARE(dipProj.resolvedSceneAt(3.5, 8.0).transitionFadeBlack, 0.0);
        QVERIFY(dipProj.resolvedSceneAt(3.99, 8.0).transitionFadeBlack > 0.9);
        QVERIFY(dipProj.resolvedSceneAt(4.01, 8.0).transitionFadeBlack > 0.9);
        QCOMPARE(dipProj.resolvedSceneAt(4.5, 8.0).transitionFadeBlack, 0.0);

        // 5. Splitting seg2 copies its SegmentSceneStyle to the right half.
        const ProjectTimeline splitTl = splitPrimarySegment(
            decoded.timeline, 6.0, QStringLiteral("00000000-0000-4000-8000-000000000103"), 8.0);
        QVERIFY(splitTl.segmentSceneStyles.contains(
            QStringLiteral("00000000-0000-4000-8000-000000000103")));
    }

    void animationClipAndSpeechDuckingJsonAndSceneContracts() {
        // Default timeline omits animationClips; default AudioClip omits ducksUnderSpeech.
        ProjectTimeline emptyTl;
        QVERIFY(!emptyTl.encode().contains(QStringLiteral("animationClips")));
        AudioClip defaultAudio;
        defaultAudio.sourcePath = QStringLiteral("media/bgm.wav");
        QVERIFY(!defaultAudio.encode().contains(QStringLiteral("ducksUnderSpeech")));

        // Round-trip AnimationClip + AudioClip::ducksUnderSpeech.
        RecorderProject project;
        AnimationClip anim;
        anim.timing = OverlayTiming{1.0, 3.0};
        anim.templateKind = AnimationTemplate::stepCounter;
        anim.title = QStringLiteral("核心步骤");
        anim.subtitle = QStringLiteral("动效卡片副标题");
        anim.badgeText = QStringLiteral("02");
        anim.position = {0.42, 0.78};
        anim.width = 0.50;
        anim.opacity = 0.92;
        anim.rotationDegrees = 12.0;
        anim.accentColor = HexColor{0xA855F7};
        anim.aboveCamera = false;
        project.timeline.animationClips.push_back(anim);

        AudioClip bgm = defaultAudio;
        bgm.ducksUnderSpeech = true;
        project.timeline.audioClips.push_back(bgm);

        validateProject(project);
        const RecorderProject decoded = RecorderProject::decode(project.encode());
        QCOMPARE(decoded.timeline.animationClips.size(), 1);
        const auto &da = decoded.timeline.animationClips.first();
        QCOMPARE(da.templateKind, AnimationTemplate::stepCounter);
        QCOMPARE(da.title, QStringLiteral("核心步骤"));
        QCOMPARE(da.subtitle, QStringLiteral("动效卡片副标题"));
        QCOMPARE(da.badgeText, QStringLiteral("02"));
        QCOMPARE(da.accentColor.rgb24, 0xA855F7u);
        QVERIFY(!da.aboveCamera);
        QCOMPARE(decoded.timeline.audioClips.size(), 1);
        QVERIFY(decoded.timeline.audioClips.first().ducksUnderSpeech);

        // FrameScene evaluates active animation clip with enter/exit progress.
        FrameSceneRequest req;
        req.time = 2.0;
        req.outputDuration = 6.0;
        req.canvasSize = {1280, 720};
        const FrameScene active = evaluateFrameScene(decoded, req);
        QCOMPARE(active.animations.size(), 1);
        QVERIFY(active.layerOrder.contains(FrameLayerRole::stickers));
        QVERIFY(active.animations.first().enterProgress > 0.99);
        QVERIFY(active.animations.first().opacity > 0.9);

        req.time = 0.2;
        const FrameScene before = evaluateFrameScene(decoded, req);
        QVERIFY(before.animations.isEmpty());
    }

    void freezeFramePrimaryAndOverlayContracts() {
        // 1. Default JSON omits isFreezeFrame for backwards compatibility.
        VideoClip defaultVc;
        defaultVc.sourcePath = QStringLiteral("media/pip.mp4");
        QVERIFY(!defaultVc.encode().contains(QStringLiteral("isFreezeFrame")));

        // 2. Primary segment freeze frame: splits at playhead and holds source time without drift.
        RecorderProject project;
        const ProjectTimeline mat = materializedTimeline(project.timeline, 10.0);
        QVERIFY(mat.sourceSequence.segments.has_value() && !mat.sourceSequence.segments->isEmpty());
        const QString segId = mat.sourceSequence.segments->first().id;
        const QString freezeId = QStringLiteral("00000000-0000-4000-8000-000000000210");
        const QString rightId = QStringLiteral("00000000-0000-4000-8000-000000000211");
        const ProjectTimeline fr =
            freezePrimarySegment(mat, segId, 4.0, 2.0, freezeId, rightId, 10.0);
        QVERIFY(fr.sourceSequence.segments.has_value());
        QCOMPARE(fr.sourceSequence.segments->size(), 3);
        const auto &freezeSeg = (*fr.sourceSequence.segments)[1];
        QVERIFY(freezeSeg.isFreezeFrame);
        QCOMPARE(freezeSeg.id, freezeId);

        const TimelineMap map(10.0, fr.sourceSequence.segments);
        QVERIFY(std::abs(map.duration() - 12.0) < 1e-6);
        QVERIFY(std::abs(map.sourceTime(4.0).value_or(-1.0) - 4.0) < 1e-6);
        QVERIFY(std::abs(map.sourceTime(5.0).value_or(-1.0) - 4.0) < 1e-6);
        QVERIFY(std::abs(map.sourceTime(5.9).value_or(-1.0) - 4.0) < 1e-6);
        QVERIFY(std::abs(map.sourceTime(7.0).value_or(-1.0) - 5.0) < 1e-6);

        // MediaTimeline: primary & camera include freeze slice; audio excludes freeze slice.
        const TimelineMediaPlan primaryPlan(map);
        QCOMPARE(primaryPlan.slices().size(), 3);
        QVERIFY(primaryPlan.slices()[1].isFreezeFrame);
        QCOMPARE(primaryPlan.slices()[1].sourceTimeScale, 0.0);

        MediaReference auxRef;
        auxRef.relativePath = QStringLiteral("media/cam.mp4");
        const MediaTimelinePlacement auxPlace(auxRef, 0.0, 10.0, 10.0);
        const TimelineMediaPlan camPlan(map, auxPlace, {}, std::nullopt, true);
        QCOMPARE(camPlan.slices().size(), 3);
        QVERIFY(camPlan.slices()[1].isFreezeFrame);

        const TimelineMediaPlan audPlan(map, auxPlace, {}, std::nullopt, false);
        QCOMPARE(audPlan.slices().size(), 2);

        // 3. Overlay video freeze frame + resize + FrameScene constant source hold + JSON round-trip.
        project.timeline = fr;
        VideoClip vc;
        vc.id = QStringLiteral("00000000-0000-4000-8000-000000000201");
        vc.sourcePath = QStringLiteral("media/overlay.mp4");
        vc.timing = OverlayTiming{1.0, 5.0};
        vc.sourceStart = 0.0;
        project.timeline.videoClips.push_back(vc);

        const QString ovFreezeId = QStringLiteral("00000000-0000-4000-8000-000000000212");
        const QString ovRightId = QStringLiteral("00000000-0000-4000-8000-000000000213");
        const ProjectTimeline ovFr =
            freezeVideoOverlay(project.timeline, vc.id, 3.0, 1.5, ovFreezeId, ovRightId);
        QCOMPARE(ovFr.videoClips.size(), 3);
        const ProjectTimeline resizedTl = resizeVideoOverlayFreeze(ovFr, ovFreezeId, 2.5);

        project.timeline = resizedTl;
        validateProject(project);
        const RecorderProject decoded = RecorderProject::decode(project.encode());
        QVERIFY(decoded.timeline.sourceSequence.segments.has_value());
        QCOMPARE(decoded.timeline.sourceSequence.segments->size(), 3);
        QVERIFY((*decoded.timeline.sourceSequence.segments)[1].isFreezeFrame);
        QCOMPARE(decoded.timeline.videoClips.size(), 3);

        const VideoClip *frozenVc = nullptr;
        for (const auto &c : decoded.timeline.videoClips) {
            if (c.id == ovFreezeId) {
                frozenVc = &c;
                break;
            }
        }
        QVERIFY(frozenVc != nullptr);
        QVERIFY(frozenVc->isFreezeFrame);
        QVERIFY(std::abs(frozenVc->timing.duration - 2.5) < 1e-6);

        FrameSceneRequest req;
        req.outputDuration = 12.0;
        req.canvasSize = {1280, 720};
        req.time = 3.2;
        const FrameScene s1 = evaluateFrameScene(decoded, req);
        req.time = 5.2;
        const FrameScene s2 = evaluateFrameScene(decoded, req);
        QCOMPARE(s1.videoOverlays.size(), 1);
        QCOMPARE(s2.videoOverlays.size(), 1);
        QVERIFY(std::abs(s1.videoOverlays.first().sourceTime - frozenVc->sourceStart) < 1e-6);
        QVERIFY(std::abs(s2.videoOverlays.first().sourceTime - frozenVc->sourceStart) < 1e-6);
    }

    void slowPushInAnd3DAutoFollowContracts() {
        // 1. Default JSON omits paceMode / origin / dynamicTilt.
        ZoomClip defaultZoom;
        QVERIFY(!defaultZoom.encode().contains(QStringLiteral("paceMode")));
        ScreenMotionClip defaultSm;
        const QJsonObject smDefaultJson = defaultSm.encode();
        QVERIFY(!smDefaultJson.contains(QStringLiteral("paceMode")));
        QVERIFY(!smDefaultJson.contains(QStringLiteral("origin")));
        QVERIFY(!smDefaultJson.contains(QStringLiteral("dynamicTilt")));

        // 2. ZoomClip slowPush monotonically pushes in across the clip.
        ZoomClip zc;
        zc.startTime = 0.0;
        zc.endTime = 4.0;
        zc.scale = 2.0;
        zc.focus = {0.5, 0.5};
        zc.paceMode = MotionPaceMode::slowPush;
        const ZoomClip decodedZoom = ZoomClip::decode(zc.encode());
        QCOMPARE(decodedZoom.paceMode, MotionPaceMode::slowPush);

        ZoomTrack zTrack({decodedZoom}, 6.0);
        const double zEarly = zTrack.sample(0.6).scale;
        const double zMid = zTrack.sample(2.0).scale;
        const double zLate = zTrack.sample(3.4).scale;
        QVERIFY(zEarly > 1.0);
        QVERIFY(zMid > zEarly);
        QVERIFY(zLate > zMid);
        QVERIFY(zLate <= 2.01);

        // 3. ScreenMotionClip automatic follow + dynamicTilt + slowPush JSON & evaluation.
        ScreenMotionClip sm;
        sm.timing = TransitionTiming{0.0, 4.0, 0.4, 0.4};
        sm.origin = ZoomOrigin::automatic;
        sm.dynamicTilt = true;
        sm.paceMode = MotionPaceMode::slowPush;
        sm.target.scale = 1.8;
        sm.target.rotationX = 4.0;
        sm.target.rotationY = 5.0;
        const ScreenMotionClip decodedSm = ScreenMotionClip::decode(sm.encode());
        QCOMPARE(decodedSm.origin, ZoomOrigin::automatic);
        QVERIFY(decodedSm.dynamicTilt);
        QCOMPARE(decodedSm.paceMode, MotionPaceMode::slowPush);

        ScreenMotionTrack smTrack({decodedSm});
        const ScreenMotionState base;
        const CompositionPoint autoFocus{0.82, 0.22};
        const auto lEarly =
            smTrack.sampleLayout(0.6, base, {}, std::nullopt, autoFocus).state;
        const auto lLate =
            smTrack.sampleLayout(3.4, base, {}, std::nullopt, autoFocus).state;
        QVERIFY(lLate.scale > lEarly.scale);
        QVERIFY(std::abs(lLate.rotationY - 5.0) > 0.1 || std::abs(lLate.rotationX - 4.0) > 0.1);
    }

    void cameraMaskLiveFramingContracts() {
        RecorderProject project;
        project.camera.isHidden = false;
        project.camera.isMirrored = true;
        project.camera.contentPosition = {0.25, 0.75};
        project.camera.contentScale = 1.75;

        validateProject(project);
        const RecorderProject decoded = RecorderProject::decode(project.encode());
        QVERIFY(std::abs(decoded.camera.contentPosition.x - 0.25) < 1e-6);
        QVERIFY(std::abs(decoded.camera.contentPosition.y - 0.75) < 1e-6);
        QVERIFY(std::abs(decoded.camera.contentScale - 1.75) < 1e-6);

        FrameSceneRequest req;
        req.time = 1.0;
        req.outputDuration = 5.0;
        req.canvasSize = {1280, 720};
        req.cameraSourceSize = QSizeF{1920, 1080};
        const FrameScene scene = evaluateFrameScene(decoded, req);
        QVERIFY(scene.camera.has_value());
        QVERIFY(scene.camera->contentFill.has_value());
        // Mirrored camera flips x: 1.0 - 0.25 = 0.75
        const auto expectedFill =
            cameraContentFill(1920, 1080, scene.camera->rect, {0.75, 0.75}, 1.75);
        QVERIFY(expectedFill.has_value());
        QCOMPARE(*scene.camera->contentFill, *expectedFill);
    }
    void subtitleCuesStayGluedWhenPrimarySegmentsReorder() {
        ProjectTimeline tl;
        tl.sourceSequence.segments = QVector<Segment>{
            {QStringLiteral("seg-1"), 0.0, 4.0, 1.0},
            {QStringLiteral("seg-2"), 4.0, 6.0, 1.0},
        };
        SubtitleCue cue;
        cue.id = QStringLiteral("cue-2");
        cue.timing.startTime = 5.0;
        cue.timing.duration = 2.0;
        cue.text = QStringLiteral("第二段口播");
        tl.subtitleCues.push_back(cue);

        const ProjectTimeline reordered =
            movePrimarySegment(tl, QStringLiteral("seg-2"), 0, 10.0);
        QVERIFY(reordered.sourceSequence.segments.has_value());
        QCOMPARE(reordered.sourceSequence.segments->at(0).id, QStringLiteral("seg-2"));
        QCOMPARE(reordered.sourceSequence.segments->at(1).id, QStringLiteral("seg-1"));
        QCOMPARE(reordered.subtitleCues.size(), 1);
        QVERIFY(std::abs(reordered.subtitleCues.first().timing.startTime - 1.0) < 1e-6);
        QVERIFY(std::abs(reordered.subtitleCues.first().timing.duration - 2.0) < 1e-6);
    }

    void naturalCameraBeautyRegionMaskAndContinuityContracts() {
        // 1. Dark-feature protection (eyes/brows/lashes with luma < 0.055) and 0,0 identity.
        QVERIFY(cameraBeautySkinWeight(10, 8, 7) < 0.001f);
        QVERIFY(cameraBeautySkinWeight(205, 160, 134) > 0.85f);

        QImage frame(96, 96, QImage::Format_ARGB32);
        const QColor beigeWall(190, 148, 120);
        const QColor darkEye(10, 8, 7);
        frame.fill(beigeWall);
        for (int y = 34; y < 39; ++y)
            for (int x = 44; x < 52; ++x)
                frame.setPixelColor(x, y, darkEye);

        const QImage identity = applyCameraBeauty(frame, {0.0, 0.0});
        QCOMPARE(identity, frame);

        // 2. Soft face + neck region mask protects identical-color background 100%.
        CameraBeautyFaceRegion face;
        face.centerX = 0.5f;
        face.centerY = 0.42f;
        face.radiusX = 0.18f;
        face.radiusY = 0.22f;
        face.opacity = 1.0f;
        const QVector<CameraBeautyFaceRegion> regions{face};
        QVERIFY(cameraBeautyFaceMaskWeight(0.5f, 0.42f, regions) > 0.99f);
        QVERIFY(cameraBeautyFaceMaskWeight(0.5f, 0.665f, regions) > 0.5f); // neck bridge
        QCOMPARE(cameraBeautyFaceMaskWeight(0.05f, 0.05f, regions), 0.0f);

        const QImage masked = applyCameraBeauty(frame, {0.55, 0.65}, regions);
        // Background skin-colored wood wall stays pixel-identical outside the mask.
        QCOMPARE(masked.pixelColor(4, 4), beigeWall);
        QCOMPARE(masked.pixelColor(90, 10), beigeWall);
        // Dark eye/brow pixels inside the face stay protected.
        QCOMPARE(masked.pixelColor(48, 36), darkEye);
        // Face cheek and neck bridge skin are lifted cleanly without clipping.
        const QColor faceOut = masked.pixelColor(48, 48);
        const QColor neckOut = masked.pixelColor(48, 64);
        QVERIFY(faceOut.red() > beigeWall.red());
        QVERIFY(faceOut.blue() > beigeWall.blue());
        QVERIFY(neckOut.red() > beigeWall.red());
        // Cool-rosy de-yellowing: blue channel lifts more than green relative to headroom.
        const double bLift = double(faceOut.blue() - beigeWall.blue()) / double(255 - beigeWall.blue());
        const double gLift = double(faceOut.green() - beigeWall.green()) / double(255 - beigeWall.green());
        QVERIFY(bLift > gLift);

        // 3. Temporal continuity: immediate first frame, EMA smoothing, occlusion grace, fade-out.
        CameraBeautyRegionContinuity continuity;
        const auto r0 = continuity.update(0.0, regions);
        QCOMPARE(r0.size(), 1);
        QVERIFY(std::abs(r0.first().opacity - 1.0f) < 1e-4f);

        CameraBeautyFaceRegion jittered = face;
        jittered.centerX = 0.56f;
        const auto r1 = continuity.update(0.033, QVector<CameraBeautyFaceRegion>{jittered});
        QCOMPARE(r1.size(), 1);
        QVERIFY(r1.first().centerX > face.centerX && r1.first().centerX < jittered.centerX);

        // Brief occlusion (0.35s < 0.45s grace): keeps full opacity.
        const auto rGrace = continuity.update(0.38, QVector<CameraBeautyFaceRegion>{});
        QCOMPARE(rGrace.size(), 1);
        QVERIFY(rGrace.first().opacity > 0.9f);

        // Prolonged loss (> 0.8s): fades smoothly and clears track.
        QVector<CameraBeautyFaceRegion> rLoss = rGrace;
        for (double t = 0.50; t <= 1.60; t += 0.05)
            rLoss = continuity.update(t, QVector<CameraBeautyFaceRegion>{});
        QVERIFY(rLoss.isEmpty());
    }

    void phase6ScreenOpticsColorGradingAndCursorContracts() {
        // 1. 4-level ScreenLook evaluation & legacy shotsOnly backward compatibility.
        const QJsonObject legacyLensJson{
            {QStringLiteral("vignette"), 0.5},
            {QStringLiteral("depth"), 0.4},
        };
        const RecordingLens legacyLens = RecordingLens::decode(legacyLensJson);
        QVERIFY(!legacyLens.effectScope.has_value());
        QCOMPARE(legacyLens.editingScope(), ScreenEffectScope::shotsOnly);

        // Outside shots (shotWeight=0), shotsOnly yields inactive look; inside shot (shotWeight=1) activates.
        const ScreenLook outsideShot =
            evaluateScreenLook(legacyLens, 0.0, std::nullopt, LensComponents::none, {}, 1.0, 10.0);
        QVERIFY(!outsideShot.isActive());
        const ScreenLook insideShot =
            evaluateScreenLook(legacyLens, 1.0, std::nullopt, LensComponents::none, {}, 1.0, 10.0);
        QVERIFY(insideShot.hasVignette());
        QVERIFY(std::abs(insideShot.vignette - 0.5) < 1e-4);

        // Whole scope stays active even when shotWeight == 0.
        RecordingLens wholeLens = legacyLens;
        wholeLens.effectScope = ScreenEffectScope::whole;
        const ScreenLook wholeLook =
            evaluateScreenLook(wholeLens, 0.0, std::nullopt, LensComponents::none, {}, 1.0, 10.0);
        QVERIFY(wholeLook.hasVignette());
        QVERIFY(std::abs(wholeLook.vignette - 0.5) < 1e-4);

        // Per-shot override replaces texture component while inside shot.
        RecordingLens shotOverride;
        shotOverride.texture = LensTexture::crt;
        shotOverride.textureStrength = 0.8;
        const ScreenLook withOverride = evaluateScreenLook(
            wholeLens, 1.0, shotOverride, LensComponents::texture, {}, 1.0, 10.0);
        QCOMPARE(withOverride.texture, std::optional<LensTexture>(LensTexture::crt));
        QVERIFY(std::abs(withOverride.textureStrength - 0.8) < 1e-4);

        // Timeline ScreenEffectClip with Hermite edge feathering overrides at clip center.
        ScreenEffectClip clip;
        clip.startTime = 2.0;
        clip.duration = 2.0;
        clip.lens.texture = LensTexture::prism;
        clip.lens.textureStrength = 0.9;
        clip.lens.vignette = 0.7;
        clip.components = LensComponents::appearance;
        QCOMPARE(clip.edgeWeight(1.5, 10.0), 0.0);
        QVERIFY(clip.edgeWeight(3.0, 10.0) > 0.99);
        const ScreenLook clipLook = evaluateScreenLook(
            wholeLens, 0.0, std::nullopt, LensComponents::none, {clip}, 3.0, 10.0);
        QCOMPARE(clipLook.texture, std::optional<LensTexture>(LensTexture::prism));
        QVERIFY(std::abs(clipLook.vignette - 0.7) < 1e-4);

        // 2. Per-scene PictureColor JSON round-trip & 6 built-in scene looks.
        PictureColor neutral;
        QVERIFY(neutral.isNeutral());
        QVERIFY(!CanvasStyle{}.encode().contains(QStringLiteral("pictureColor")));

        PictureColor graded;
        graded.look = PictureColor::Look::vivid;
        graded.saturation = 1.25;
        graded.brightness = 0.08;
        graded.contrast = 1.12;
        graded.warmth = -0.15;
        QVERIFY(!graded.isNeutral());
        const PictureColor decodedColor = PictureColor::decode(graded.encode());
        QCOMPARE(decodedColor, graded);

        const auto looks = builtInSceneLooks();
        QCOMPARE(looks.size(), 6);
        RecorderProject baseProj;
        const RecorderProject cinemaProj = applySceneLook(baseProj, SceneLookId::cinema, false);
        QCOMPARE(cinemaProj.canvas.pictureColor.look, PictureColor::Look::monochrome);
        QCOMPARE(cinemaProj.canvas.aspectRatio, CanvasAspectRatio::cinema);

        // 3. CursorStyle timeOffset, isVisible, pressesOnClick & legacy default preservation.
        const CursorStyle legacyCursor = CursorStyle::decode(QJsonObject{});
        QCOMPARE(legacyCursor.size, CursorStyle::legacyDefaultSize);
        QCOMPARE(legacyCursor.isVisible, true);
        QCOMPARE(legacyCursor.pressesOnClick, true);
        QCOMPARE(legacyCursor.timeOffset, 0.0);

        CursorStyle customCursor;
        customCursor.assetId = QStringLiteral("system.pointer");
        customCursor.setVisible(false);
        customCursor.pressesOnClick = false;
        customCursor.timeOffset = -0.25;
        QCOMPARE(customCursor.effectivelyVisible(), false);
        QCOMPARE(customCursor.assetId, QStringLiteral("system.pointer"));
        const CursorStyle roundTrippedCursor = CursorStyle::decode(customCursor.encode());
        QCOMPARE(roundTrippedCursor, customCursor);
    }

    void keyboardHintsAndInteractionSoundCore() {
        // 1. Privacy: typing activity NEVER stores text; shortcut stores canonical label.
        const auto typingAct = KeyboardActivity::typing();
        QVERIFY(typingAct.isTyping());
        QVERIFY(typingAct.shortcut.isEmpty());
        const auto shortcutAct = KeyboardActivity::fromShortcut(QStringLiteral("Ctrl + C"));
        QVERIFY(shortcutAct.isShortcut());
        QCOMPARE(shortcutAct.shortcut, QStringLiteral("Ctrl + C"));

        // 2. Marker building & 1.8s typing burst visual merge.
        PointerGroup grp;
        grp.segmentId = QStringLiteral("seg1");
        grp.outputStart = 0.0;
        grp.outputDuration = 10.0;
        grp.events = {
            PointerEvent{1.00, {0.5, 0.5}, QStringLiteral("key_typing"), {}, {}, {}},
            PointerEvent{1.40, {0.5, 0.5}, QStringLiteral("key_typing"), {}, {}, {}},
            PointerEvent{5.00, {0.5, 0.5}, QStringLiteral("key_shortcut"), {}, {}, QStringLiteral("Ctrl + C")},
            PointerEvent{6.00, {0.5, 0.5}, QStringLiteral("leftClick"), {}, {}, {}},
        };
        const auto markers = buildKeyboardMarkers({grp});
        QCOMPARE(markers.size(), 3);
        QVERIFY(markers[0].activity.isTyping());
        QVERIFY(!markers[0].joinsPrevious);
        QVERIFY(markers[1].activity.isTyping());
        QVERIFY(markers[1].joinsPrevious);
        QCOMPARE(markers[2].activity.shortcut, QStringLiteral("Ctrl + C"));

        // 3. Evaluate pill visibility, hide/mute/remove edits & JSON round-trip.
        KeyboardHintStyle style;
        const auto activeHint = evaluateKeyboardHint(markers, KeyboardHintEdits{}, style, 5.2);
        QVERIFY(activeHint.has_value());
        QCOMPARE(activeHint->activity.shortcut, QStringLiteral("Ctrl + C"));
        QVERIFY(activeHint->effectiveOpacity() > 0.5);

        KeyboardHintEdits edits;
        edits.setEditByKey(markers[2].key(), KeyboardHintEdit{true, false, false});
        QVERIFY(!evaluateKeyboardHint(markers, edits, style, 5.2).has_value());
        edits.setEditByKey(markers[0].key(), KeyboardHintEdit{false, true, false});
        const auto decodedEdits = KeyboardHintEdits::decode(edits.encode());
        QCOMPARE(decodedEdits, edits);

        // 4. InteractionSoundMix omitted from AudioStyle JSON when default; round-trips when active.
        QVERIFY(!AudioStyle{}.encode().contains(QStringLiteral("interactionSound")));
        InteractionSoundMix mix;
        mix.typingEnabled = true;
        mix.typing = InteractionSoundMix::Typing::felt;
        mix.clickEnabled = true;
        mix.click = InteractionSoundMix::Click::crisp;
        mix.motionEnabled = true;
        mix.motion = InteractionSoundMix::Motion::original;
        const auto decodedMix = InteractionSoundMix::decode(mix.encode());
        QCOMPARE(decodedMix, mix);

        // 5. Event collection covers typing (respecting muted edit), click, and zoom motion push/release.
        RecorderProject proj;
        proj.audio.interactionSound = mix;
        proj.timeline.keyboardHintEdits = edits; // markers[0] is muted!
        ZoomClip zc;
        zc.startTime = 2.0;
        zc.endTime = 3.5;
        zc.scale = 1.6;
        proj.timeline.zoomClips = {zc};
        const auto events = collectInteractionSoundEvents(proj, {grp}, 10.0);
        int typingCount = 0, clickCount = 0, pushCount = 0, relCount = 0;
        for (const auto &ev : events) {
            if (ev.kind == InteractionSoundEventKind::typing) ++typingCount;
            else if (ev.kind == InteractionSoundEventKind::click) ++clickCount;
            else if (ev.kind == InteractionSoundEventKind::motionPush) ++pushCount;
            else if (ev.kind == InteractionSoundEventKind::motionRelease) ++relCount;
        }
        // markers[0] was muted -> 2 remaining keyboard strokes (1.40 typing + 5.00 shortcut)
        QCOMPARE(typingCount, 2);
        QCOMPARE(clickCount, 1);
        QCOMPARE(pushCount, 1);
        QCOMPARE(relCount, 1);
    }

    void phase8TrackLocksMarkersAndSeamContract() {
        // 1. TimelineTrackLocks omitted from JSON when empty; round-trips when populated.
        ProjectTimeline defaultTimeline;
        QVERIFY(defaultTimeline.trackLocks.isEmpty());
        QVERIFY(!defaultTimeline.encode().contains(QStringLiteral("trackLocks")));

        TimelineTrackLocks locks;
        locks.setLocked(QStringLiteral("zoom"), true);
        locks.setLocked(QStringLiteral("audio"), true);
        locks.setLocked(QStringLiteral("subtitles"), true);
        QCOMPARE(locks.isLocked(QStringLiteral("zoom")), true);
        QCOMPARE(locks.isLocked(QStringLiteral("audio")), true);
        QCOMPARE(locks.isLocked(QStringLiteral("subtitles")), true);
        QCOMPARE(locks.isLocked(QStringLiteral("primary")), false);
        const auto decodedLocks = TimelineTrackLocks::decode(locks.encode());
        QCOMPARE(decodedLocks, locks);

        // 2. Ripple deletion skips locked zoom & audio tracks while still rippling unlocked tracks.
        ProjectTimeline tl = materializedTimeline(ProjectTimeline{}, 12.0);
        tl = splitPrimarySegment(tl, 4.0, QStringLiteral("seg-mid"), 12.0);
        tl = splitPrimarySegment(tl, 8.0, QStringLiteral("seg-right"), 12.0);
        ZoomClip z;
        z.id = QStringLiteral("z-1");
        z.startTime = 9.0;
        z.endTime = 11.0;
        z.scale = 1.6;
        tl.zoomClips = {z};
        AudioClip a;
        a.id = QStringLiteral("a-1");
        a.role = QStringLiteral("voiceover");
        a.sourcePath = QStringLiteral("media/voiceover/a.m4a");
        a.timing = {9.0, 2.0};
        tl.audioClips = {a};
        SubtitleCue sub;
        sub.id = QStringLiteral("s-1");
        sub.timing = {9.0, 2.0};
        sub.text = QStringLiteral("subtitle");
        tl.subtitleCues = {sub};

        tl.trackLocks.zoom = true;
        tl.trackLocks.audio = true;
        tl.trackLocks.subtitles = false;

        const ProjectTimeline afterRemove = removePrimarySegment(tl, QStringLiteral("seg-mid"), 12.0);
        QVERIFY(afterRemove.sourceSequence.segments.has_value());
        QCOMPARE(afterRemove.sourceSequence.segments->size(), 2);
        // Locked zoom & audio remain untouched at 9.0s; unlocked subtitle ripples by -4.0s to 5.0s.
        QCOMPARE(afterRemove.zoomClips.size(), 1);
        QVERIFY(std::abs(afterRemove.zoomClips.first().startTime - 9.0) < 1e-4);
        QCOMPARE(afterRemove.audioClips.size(), 1);
        QVERIFY(std::abs(afterRemove.audioClips.first().timing.startTime - 9.0) < 1e-4);
        QCOMPARE(afterRemove.audioClips.first().isVoiceover(), true);
        QCOMPARE(afterRemove.subtitleCues.size(), 1);
        QVERIFY(std::abs(afterRemove.subtitleCues.first().timing.startTime - 5.0) < 1e-4);

        // 3. Source-aware RecordingMarker round-trips label, sourceId, and sourceTime.
        RecordingMarker m;
        m.id = QStringLiteral("00000000-0000-4000-8000-000000000101");
        m.sourceTime = 3.25;
        m.number = 1;
        m.sourceId = QStringLiteral("00000000-0000-4000-8000-000000000202");
        m.label = QStringLiteral("关键演示");
        RecorderProject markerProj;
        markerProj.createdAt = QDateTime::currentDateTimeUtc();
        markerProj.recordingMarkers = {m};
        const auto decodedMarkerProj = RecorderProject::decode(markerProj.encode());
        QCOMPARE(decodedMarkerProj.recordingMarkers.size(), 1);
        QCOMPARE(decodedMarkerProj.recordingMarkers.first(), m);

        // 4. Seam inspection, gap recovery, and adjacent join enforce same resolvedSourceId.
        const auto &afterSegs = *afterRemove.sourceSequence.segments;
        const QString leftId = afterSegs[0].id;
        const QString rightId = afterSegs[1].id;
        const auto gapSeam = inspectPrimarySeam(afterRemove, leftId, rightId, 12.0);
        QCOMPARE(gapSeam.sameSource, true);
        QCOMPARE(gapSeam.canJoin, false);
        QCOMPARE(gapSeam.canRecoverGap, true);
        QVERIFY(std::abs(gapSeam.gapDuration - 4.0) < 1e-4);

        const ProjectTimeline recovered =
            restorePrimaryGap(afterRemove, leftId, rightId, QStringLiteral("seg-restored"), 12.0);
        QVERIFY(recovered.sourceSequence.segments.has_value());
        QCOMPARE(recovered.sourceSequence.segments->size(), 3);
        const auto flushSeam = inspectPrimarySeam(recovered, leftId, QStringLiteral("seg-restored"), 12.0);
        QCOMPARE(flushSeam.sameSource, true);
        QCOMPARE(flushSeam.canJoin, true);
        QCOMPARE(flushSeam.canRecoverGap, false);

        const ProjectTimeline joined =
            mergeAdjacentPrimarySegments(recovered, leftId, QStringLiteral("seg-restored"), 12.0);
        QVERIFY(joined.sourceSequence.segments.has_value());
        QCOMPARE(joined.sourceSequence.segments->size(), 2);

        // Different sourceId seam must disallow both join and gap recovery.
        ProjectTimeline crossSource = recovered;
        (*crossSource.sourceSequence.segments)[1].sourceId = QStringLiteral("other-source");
        const auto &crossSegs = *crossSource.sourceSequence.segments;
        const auto crossSeam =
            inspectPrimarySeam(crossSource, crossSegs[0].id, crossSegs[1].id, 12.0);
        QCOMPARE(crossSeam.sameSource, false);
        QCOMPARE(crossSeam.canJoin, false);
        QCOMPARE(crossSeam.canRecoverGap, false);
    }

    void phase9MediaFoldersTitleStyleAndHtmlEditingContract() {
        // 1. MediaFolder + ProjectMediaAsset::folderId JSON round-trip & backward compatibility.
        RecorderProject proj;
        proj.createdAt = QDateTime::currentDateTimeUtc();
        MediaFolder folder;
        folder.id = QStringLiteral("00000000-0000-4000-8000-000000000901");
        folder.name = QStringLiteral("B-Roll 素材");
        proj.timeline.mediaFolders = {folder};

        ProjectMediaAsset asset;
        asset.id = QStringLiteral("00000000-0000-4000-8000-000000000902");
        asset.kind = ProjectMediaAsset::Kind::video;
        asset.name = QStringLiteral("clip_01.mp4");
        asset.relativePath = QStringLiteral("media/clip_01.mp4");
        asset.duration = 8.5;
        asset.folderId = folder.id;
        proj.timeline.mediaAssets = {asset};

        // 2. EditableTitleSpec on StickerClip JSON round-trip.
        StickerClip titleClip;
        titleClip.id = QStringLiteral("00000000-0000-4000-8000-000000000903");
        titleClip.relativePath = QStringLiteral("media/titles/00000000-0000-4000-8000-000000000903.png");
        titleClip.timing = OverlayTiming{1.0, 4.0};
        EditableTitleSpec spec;
        spec.text = QStringLiteral("DogSC Phase 9");
        spec.subtitle = QStringLiteral("Portable Title Artwork");
        spec.preset = QStringLiteral("editorial");
        spec.fontWeight = 800;
        spec.textColor = HexColor{0xFFFFFF};
        spec.accentColor = HexColor{0x38BDF8};
        spec.alignment = QStringLiteral("left");
        spec.glyphShadowEnabled = true;
        spec.glyphShadowRadius = 22.0;
        titleClip.titleSpec = spec;
        QCOMPARE(titleClip.isTitle(), true);

        StickerClip plainSticker;
        plainSticker.id = QStringLiteral("00000000-0000-4000-8000-000000000904");
        plainSticker.relativePath = QStringLiteral("media/logo.png");
        plainSticker.timing = OverlayTiming{0.5, 2.0};
        QCOMPARE(plainSticker.isTitle(), false);
        proj.timeline.stickerClips = {titleClip, plainSticker};

        const QJsonObject encoded = proj.encode();
        const auto decoded = RecorderProject::decode(encoded);
        QCOMPARE(decoded.timeline.mediaFolders.size(), 1);
        QCOMPARE(decoded.timeline.mediaFolders.first(), folder);
        QCOMPARE(decoded.timeline.mediaAssets.size(), 1);
        QCOMPARE(decoded.timeline.mediaAssets.first().folderId, std::optional<QString>(folder.id));
        QCOMPARE(decoded.timeline.stickerClips.size(), 2);
        QCOMPARE(decoded.timeline.stickerClips[0].isTitle(), true);
        QCOMPARE(*decoded.timeline.stickerClips[0].titleSpec, spec);
        QCOMPARE(decoded.timeline.stickerClips[1].isTitle(), false);
        QVERIFY(!decoded.timeline.stickerClips[1].encode().contains(QStringLiteral("titleSpec")));

        // Empty mediaFolders / folderId are omitted for v0.3.1 JSON compatibility.
        ProjectTimeline emptyTl;
        QVERIFY(!emptyTl.encode().contains(QStringLiteral("mediaFolders")));

        // 3. HtmlMotionEditing: editable text + grouped color swatch round-trip preserving <script> & rgba alpha.
        const QString sampleHtml = QStringLiteral(
            "<!doctype html><html><head><style>"
            ":root { --accent: #3B82F6; --accent-dup: #3b82f6; --surface: #111827; }"
            ".card { background: rgba(59, 130, 246, 0.35); color: var(--accent); }"
            "</style></head><body>"
            "<h1 data-dogsc-text=\"headline\">Original Title</h1>"
            "<p data-dogsc-text=\"subtitle\">Sub Copy</p>"
            "<script>window.render = function(t){ return t * 2; };</script>"
            "</body></html>");

        const auto texts = HtmlMotionEditing::parseEditableTexts(sampleHtml);
        QCOMPARE(texts.size(), 2);
        QCOMPARE(texts[0].id, QStringLiteral("text:headline"));
        QCOMPARE(texts[0].text, QStringLiteral("Original Title"));
        QCOMPARE(texts[1].id, QStringLiteral("text:subtitle"));

        const QString updatedTextHtml =
            HtmlMotionEditing::applyTextEdit(sampleHtml, texts[0].id, QStringLiteral("Updated & Live"));
        QVERIFY(updatedTextHtml.contains(QStringLiteral("Updated &amp; Live")));
        QVERIFY(updatedTextHtml.contains(QStringLiteral("window.render = function(t){ return t * 2; };")));

        const auto swatches = HtmlMotionEditing::parseColorSwatches(updatedTextHtml);
        QVERIFY(swatches.size() >= 2);
        // Identical #3B82F6 / #3b82f6 collapse into one shared swatch.
        int accentSwatchIdx = -1;
        for (int i = 0; i < swatches.size(); ++i) {
            if (swatches[i].hexColor == QStringLiteral("#3B82F6")) {
                accentSwatchIdx = i;
                break;
            }
        }
        QVERIFY(accentSwatchIdx >= 0);
        QVERIFY(swatches[accentSwatchIdx].cssVariables.size() >= 2);

        const QString recoloredHtml = HtmlMotionEditing::applyColorSwatchEdit(
            updatedTextHtml, swatches[accentSwatchIdx].id, QStringLiteral("#22C55E"));
        QVERIFY(recoloredHtml.contains(QStringLiteral("#22C55E")));
        QVERIFY(recoloredHtml.contains(QStringLiteral("rgba(34, 197, 94, 0.35)")));
        QVERIFY(recoloredHtml.contains(QStringLiteral("window.render = function(t){ return t * 2; };")));
    }

    void phase10SpeechAnalysisAndSoundSynthContract() {
        // 1. SpeechAnalysis::analyzePausesFromWaveform detects silence between two spoken tones.
        constexpr int kSampleRate = 16000;
        QVector<float> pcm(kSampleRate * 3, 0.0f); // 3.0s total: [0..1s] tone, [1..2s] silence, [2..3s] tone
        for (int i = 0; i < kSampleRate; ++i) {
            const float s = 0.45f * std::sin(2.0f * 3.1415926f * 440.0f * i / kSampleRate);
            pcm[i] = s;
            pcm[kSampleRate * 2 + i] = s;
        }
        const auto pauses = SpeechAnalysis::analyzePausesFromWaveform(pcm, kSampleRate, 0.45, -38.0);
        QCOMPARE(pauses.size(), 1);
        QVERIFY(pauses.first().start >= 0.95 && pauses.first().start <= 1.15);
        QVERIFY(pauses.first().end >= 1.85 && pauses.first().end <= 2.05);
        QVERIFY(pauses.first().duration >= 0.80);
        QVERIFY(pauses.first().confidence > 0.5);

        // 2. SpeechAnalysis::detectRepeatedTakes flags both Chinese false starts and English retakes.
        SubtitleCue zh1;
        zh1.id = QStringLiteral("00000000-0000-4000-8000-000000001001");
        zh1.timing = OverlayTiming{0.5, 1.2};
        zh1.text = QStringLiteral("今天我们来演示");
        SubtitleCue zh2;
        zh2.id = QStringLiteral("00000000-0000-4000-8000-000000001002");
        zh2.timing = OverlayTiming{2.0, 2.5};
        zh2.text = QStringLiteral("今天我们来演示全新的语音剪辑功能");

        SubtitleCue en1;
        en1.id = QStringLiteral("00000000-0000-4000-8000-000000001003");
        en1.timing = OverlayTiming{12.0, 1.5};
        en1.text = QStringLiteral("Let us open the timeline editor now");
        SubtitleCue en2;
        en2.id = QStringLiteral("00000000-0000-4000-8000-000000001004");
        en2.timing = OverlayTiming{14.0, 1.8};
        en2.text = QStringLiteral("Let us open the timeline editor now!");

        const auto repeats = SpeechAnalysis::detectRepeatedTakes({zh1, zh2, en1, en2});
        QCOMPARE(repeats.size(), 2);
        QCOMPARE(repeats[0].firstCueId, zh1.id);
        QCOMPARE(repeats[0].secondCueId, zh2.id);
        QCOMPARE(repeats[1].firstCueId, en1.id);
        QCOMPARE(repeats[1].secondCueId, en2.id);

        // 3. SpeechAnalysis::alignSubtitlesPreservingEdits keeps manuallyEdited cues verbatim.
        SubtitleCue manual = zh2;
        manual.text = QStringLiteral("手动精修字幕（不可覆盖）");
        manual.manuallyEdited = true;
        SubtitleCue unedited = zh1;
        unedited.manuallyEdited = false;

        SubtitleCue incomingOverlap = zh2;
        incomingOverlap.text = QStringLiteral("ASR 自动识别版本");
        SubtitleCue incomingFresh;
        incomingFresh.id = QStringLiteral("00000000-0000-4000-8000-000000001005");
        incomingFresh.timing = OverlayTiming{6.0, 1.5};
        incomingFresh.text = QStringLiteral("新增字幕条");

        const auto aligned = SpeechAnalysis::alignSubtitlesPreservingEdits(
            {unedited, manual}, {incomingOverlap, incomingFresh});
        QCOMPARE(aligned.size(), 2);
        QCOMPARE(aligned[0].id, manual.id);
        QCOMPARE(aligned[0].text, QStringLiteral("手动精修字幕（不可覆盖）"));
        QCOMPARE(aligned[0].manuallyEdited, true);
        QCOMPARE(aligned[1].id, incomingFresh.id);

        // 4. SoundSynth::writeWavFile produces valid RIFF/WAVE headers & non-zero PCM for multiple presets.
        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());
        for (const QString &preset : {QStringLiteral("whoosh"), QStringLiteral("pop"), QStringLiteral("chime")}) {
            SoundSynthParams params;
            params.preset = preset;
            const QString wavPath = tmpDir.filePath(preset + QStringLiteral(".wav"));
            QString err;
            QVERIFY2(SoundSynth::writeWavFile(wavPath, params, &err), qPrintable(err));
            QFile f(wavPath);
            QVERIFY(f.open(QIODevice::ReadOnly));
            const QByteArray bytes = f.readAll();
            QVERIFY(bytes.size() > 44);
            QCOMPARE(bytes.mid(0, 4), QByteArray("RIFF"));
            QCOMPARE(bytes.mid(8, 4), QByteArray("WAVE"));
            QCOMPARE(bytes.mid(12, 4), QByteArray("fmt "));
            QCOMPARE(bytes.mid(36, 4), QByteArray("data"));
            bool hasNonZero = false;
            for (qsizetype i = 44; i < bytes.size(); ++i) {
                if (bytes[i] != 0) {
                    hasNonZero = true;
                    break;
                }
            }
            QVERIFY(hasNonZero);
        }
    }

    void phase13RangeMarkersAndRecordingHandoffContract() {
        // 1. RecordingMarker v0.4.0 point compatibility: omits duration/kind when default.
        RecordingMarker pointMarker;
        pointMarker.id = QStringLiteral("00000000-0000-4000-8000-000000001301");
        pointMarker.sourceTime = 2.0;
        pointMarker.number = 1;
        pointMarker.label = QStringLiteral("要点");
        QVERIFY(!pointMarker.isRange());
        QCOMPARE(pointMarker.resolvedKind(), QStringLiteral("point"));
        QCOMPARE(pointMarker.sourceEndTime(), 2.0);
        RecorderProject pointProj;
        pointProj.createdAt = QDateTime::currentDateTimeUtc();
        pointProj.recordingMarkers = {pointMarker};
        const QJsonObject pointProjJson = pointProj.encode();
        const QJsonObject pointJson =
            pointProjJson.value(QStringLiteral("recordingMarkers")).toArray().first().toObject();
        QVERIFY(!pointJson.contains(QStringLiteral("duration")));
        QVERIFY(!pointJson.contains(QStringLiteral("kind")));
        QCOMPARE(RecorderProject::decode(pointProjJson).recordingMarkers.first(), pointMarker);

        // Legacy alias fields (name / noteState) decode cleanly.
        QJsonObject legacyProjJson = pointProjJson;
        legacyProjJson.insert(
            QStringLiteral("recordingMarkers"),
            QJsonArray{QJsonObject{
                {QStringLiteral("id"), QStringLiteral("00000000-0000-4000-8000-000000001302")},
                {QStringLiteral("sourceTime"), 4.5},
                {QStringLiteral("duration"), 1.5},
                {QStringLiteral("number"), 2},
                {QStringLiteral("name"), QStringLiteral("需重录")},
                {QStringLiteral("noteState"), QStringLiteral("done")},
            }});
        const RecordingMarker decodedAlias =
            RecorderProject::decode(legacyProjJson).recordingMarkers.first();
        QVERIFY(decodedAlias.isRange());
        QCOMPARE(decodedAlias.label, QStringLiteral("需重录"));
        QCOMPARE(decodedAlias.resolvedKind(), QStringLiteral("done"));
        QVERIFY(std::abs(decodedAlias.sourceEndTime() - 6.0) < 1e-6);

        // Range marker round-trips through RecorderProject.
        RecordingMarker rangeMarker;
        rangeMarker.id = QStringLiteral("00000000-0000-4000-8000-000000001303");
        rangeMarker.sourceTime = 3.0;
        rangeMarker.duration = 2.5;
        rangeMarker.number = 3;
        rangeMarker.label = QStringLiteral("高光片段");
        rangeMarker.kind = QStringLiteral("note");
        QVERIFY(rangeMarker.isRange());
        QVERIFY(std::abs(rangeMarker.sourceEndTime() - 5.5) < 1e-6);
        RecorderProject proj;
        proj.createdAt = QDateTime::currentDateTimeUtc();
        proj.recordingMarkers = {pointMarker, rangeMarker};
        const RecorderProject decodedProj = RecorderProject::decode(proj.encode());
        QCOMPARE(decodedProj.recordingMarkers.size(), 2);
        QCOMPARE(decodedProj.recordingMarkers[1], rangeMarker);

        // 2. Cross-recording boundary detection & zoom handoff continuity.
        RecorderProject crossProj;
        crossProj.createdAt = QDateTime::currentDateTimeUtc();
        Segment segA;
        segA.id = QStringLiteral("seg-a");
        segA.sourceStart = 0.0;
        segA.sourceDuration = 5.0;
        segA.playbackRate = 1.0;
        segA.sourceId = QStringLiteral("rec-1");
        Segment segB;
        segB.id = QStringLiteral("seg-b");
        segB.sourceStart = 0.0;
        segB.sourceDuration = 5.0;
        segB.playbackRate = 1.0;
        segB.sourceId = QStringLiteral("rec-2");
        crossProj.timeline.sourceSequence.segments = QVector<Segment>{segA, segB};

        ZoomClip zoomExit;
        zoomExit.id = QStringLiteral("z-exit");
        zoomExit.startTime = 2.0;
        zoomExit.endTime = 5.0;
        zoomExit.scale = 2.0;
        zoomExit.focus = {0.35, 0.35};
        crossProj.timeline.zoomClips = {zoomExit};

        const RecordingSegmentBoundary boundary = recordingSegmentBoundaryAt(crossProj.timeline, 5.05);
        QVERIFY(boundary.changesRecording());
        QVERIFY(std::abs(boundary.start - 5.0) < 1e-6);

        FrameSceneRequest req;
        req.outputDuration = 10.0;
        req.canvasSize = {1280, 720};
        req.sourceAspectRatio = 16.0 / 9.0;
        req.time = 5.04;
        const FrameScene rightAfterCut = evaluateFrameScene(crossProj, req);
        // Without cross-source handoff, scale at 5.04 would snap directly to ~1.0; handoff keeps it smoothly bridged.
        const double effectiveScale = rightAfterCut.screen.fittedRect.width > 1e-6
                                          ? rightAfterCut.screen.finalRect.width /
                                                rightAfterCut.screen.fittedRect.width
                                          : rightAfterCut.screen.opticsMagnification;
        QVERIFY(effectiveScale > 1.05 || rightAfterCut.screen.opticsMagnification > 1.05);
    }

    void isoMediaTracksTruncatedTailDoesNotHang() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("truncated_tail.mp4"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        // Valid 12-byte ftyp box followed by a truncated 3-byte trailing box header (< 8 bytes).
        QByteArray data;
        data.append("\x00\x00\x00\x0c", 4);
        data.append("ftyp", 4);
        data.append("isom", 4);
        data.append("\x00\x00\x00", 3);
        QCOMPARE(f.write(data), data.size());
        f.close();

        QVERIFY(!readIsoMovieTracks(path).has_value());
        QVERIFY(!relocateIsoMovieHeader(path));
    }
};
QTEST_GUILESS_MAIN(CoreTests)
#include "CoreTests.moc"
