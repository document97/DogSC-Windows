#include "ProjectValidator.h"
#include "JsonContract.h"
#include <QSet>
#include <QTextBoundaryFinder>
#include <algorithm>
#include <cmath>
namespace dogsc {
namespace {
constexpr double epsilon = 1.0 / 120000;
bool finite(double v, double lo, double hi) {
    return std::isfinite(v) && v >= lo && v <= hi;
}
bool normalized(CompositionPoint p) {
    return finite(p.x, 0, 1) && finite(p.y, 0, 1);
}
bool optionalRange(std::optional<double> v, double lo, double hi) {
    return !v || finite(*v, lo, hi);
}
[[noreturn]] void fail(const QString &reason) {
    throw std::invalid_argument(reason.toStdString());
}
void require(bool condition, const QString &reason) {
    if (!condition)
        fail(reason);
}
bool curveValid(const ZoomBezierCurve &c) {
    return std::isfinite(c.x1) && std::isfinite(c.y1) && std::isfinite(c.x2) && std::isfinite(c.y2);
}
bool timingValid(const OverlayTiming &t) {
    return std::isfinite(t.startTime) && t.startTime >= 0 && std::isfinite(t.duration) &&
           t.duration > 0 && std::isfinite(t.endTime());
}
bool timingValid(const TransitionTiming &t) {
    return timingValid(OverlayTiming{t.startTime, t.duration}) &&
           finite(t.leadInProgressOffset, 0, 1) && finite(t.returnProgressOffset, 0, 1) &&
           finite(t.leadInDuration, 0, 5) && finite(t.returnDuration, 0, 5) &&
           optionalRange(t.preferredLeadInDuration, 0, 5) &&
           optionalRange(t.preferredReturnDuration, 0, 5) && curveValid(t.customCurve);
}
template <class Clip, class Check>
void validateMotionClips(QVector<Clip> clips, const QString &track, Check check) {
    std::stable_sort(clips.begin(), clips.end(), [](const auto &a, const auto &b) {
        return a.timing.startTime == b.timing.startTime ? a.id.toUpper() < b.id.toUpper()
                                                        : a.timing.startTime < b.timing.startTime;
    });
    QSet<QString> ids;
    for (qsizetype i = 0; i < clips.size(); ++i) {
        const auto &c = clips[i];
        require(!ids.contains(c.id), track + "轨道中存在重复片段。");
        ids.insert(c.id);
        require(timingValid(c.timing) && check(c), track + "轨道中存在无效片段。");
        if (i > 0) {
            const auto &p = clips[i - 1].timing, &n = c.timing;
            require(n.startTime >= p.endTime() - epsilon &&
                        (n.startTime - p.endTime() <= zoomAdjacencyTolerance ||
                         n.startTime >= p.effectEndTime() - epsilon),
                    track + "轨道中的片段发生重叠。");
        }
    }
}
qsizetype characterCount(const QString &text) {
    QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, text);
    qsizetype count = 0;
    while (finder.toNextBoundary() >= 0)
        ++count;
    return count;
}
bool screenCreationValid(const QJsonObject &o) {
    using namespace json;
    const auto s = ScreenMotionState::decode(requiredObject(o, "target"));
    const auto c = requiredObject(o, "customCurve");
    for (double value : {s.position.x, s.position.y, s.scale, s.rotationX, s.rotationY, s.rotationZ,
                         s.perspective, requiredNumber(o, "leadInDuration"),
                         requiredNumber(o, "returnDuration"), requiredNumber(c, "x1"),
                         requiredNumber(c, "y1"), requiredNumber(c, "x2"), requiredNumber(c, "y2")})
        if (!std::isfinite(value))
            return false;
    if (present(o, "focusEffect") && !FocusEffect::decode(object(o, "focusEffect")).isValid())
        return false;
    // Easing is required by the original synthesized decoder too.
    (void)TransitionTiming::decode(
        {{"startTime", 0}, {"duration", 1}, {"easing", requiredString(o, "easing")}});
    return normalized(s.position) && s.scale > 0 && s.perspective >= 0 &&
           finite(requiredNumber(o, "leadInDuration"), 0, 5) &&
           finite(requiredNumber(o, "returnDuration"), 0, 5);
}
} // namespace
void validateTimeline(const ProjectTimeline &t, std::optional<double> fullSourceDuration) {
    if (fullSourceDuration)
        (void)TimelineMap(*fullSourceDuration, t.sourceSequence.segments);
    QSet<QString> segmentIds;
    if (t.sourceSequence.segments) {
        const auto &segments = *t.sourceSequence.segments;
        require(!segments.isEmpty(), "主录屏片段必须有效、不重复使用源素材且至少保留一段。");
        for (const auto &s : segments) {
            require(!segmentIds.contains(s.id), "主片段数据重复，无法继续编辑。");
            segmentIds.insert(s.id);
            require(std::isfinite(s.sourceStart) && s.sourceStart >= 0 &&
                        std::isfinite(s.sourceDuration) && s.sourceDuration > 0 &&
                        std::isfinite(s.playbackRate) && s.playbackRate > 0 &&
                        std::isfinite(s.sourceStart + s.sourceDuration),
                    "主录屏片段必须有效、不重复使用源素材且至少保留一段。");
        }
        // Validate every pair within the same recording source (external media and freeze frames can repeat).
        for (qsizetype i = 0; i < segments.size(); ++i) {
            if (segments[i].isExternalMedia() || segments[i].isFreezeFrame)
                continue;
            for (qsizetype j = 0; j < i; ++j) {
                if (segments[j].isExternalMedia() || segments[j].isFreezeFrame)
                    continue;
                const auto &a = segments[i], &b = segments[j];
                if (a.resolvedSourceId() != b.resolvedSourceId())
                    continue;
                require(!(a.sourceStart < b.sourceStart + b.sourceDuration - epsilon &&
                          a.sourceStart + a.sourceDuration > b.sourceStart + epsilon),
                        "主录屏片段不允许重复使用源素材。");
            }
        }
    } else
        segmentIds.insert("00000000-0000-4000-8000-000000000001");
    for (auto it = t.primarySegmentAudioOverrides.cbegin();
         it != t.primarySegmentAudioOverrides.cend(); ++it) {
        const auto &a = it.value();
        require(segmentIds.contains(it.key()) && !a.isEmpty() &&
                    optionalRange(a.systemVolume, 0, 1) && optionalRange(a.microphoneVolume, 0, 1),
                "当前片段的声音设置无效。");
    }
    auto zoom = t.zoomClips;
    std::stable_sort(zoom.begin(), zoom.end(), [](const auto &a, const auto &b) {
        return a.startTime == b.startTime ? a.id.toUpper() < b.id.toUpper()
                                          : a.startTime < b.startTime;
    });
    QSet<QString> zoomIds;
    for (qsizetype i = 0; i < zoom.size(); ++i) {
        const auto &c = zoom[i];
        require(!zoomIds.contains(c.id), "缩放轨道中存在重复片段。");
        zoomIds.insert(c.id);
        require(std::isfinite(c.startTime) && std::isfinite(c.endTime) && c.startTime >= 0 &&
                    c.endTime >= c.startTime && std::isfinite(c.scale) && c.scale >= 1 &&
                    normalized(c.focus) && finite(c.enterDuration, 0, 5) &&
                    finite(c.exitDuration, 0, 5) && finite(c.enterProgressOffset, 0, 1) &&
                    finite(c.exitProgressOffset, 0, 1) &&
                    optionalRange(c.preferredEnterDuration, 0, 5) &&
                    optionalRange(c.preferredExitDuration, 0, 5) && curveValid(c.customCurve) &&
                    (!c.focusEffect || c.focusEffect->isValid()) &&
                    (!c.lens || c.lens->isValid()),
                "缩放轨道中存在无效片段。");
        if (i > 0) {
            const auto &p = zoom[i - 1];
            require(c.startTime >= p.endTime - .0001 &&
                        (c.startTime - p.endTime <= zoomAdjacencyTolerance ||
                         c.startTime >= p.effectEndTime() - .0001),
                    "缩放轨道中的片段发生重叠。");
        }
    }
    validateMotionClips(t.screenMotionClips, "屏幕 3D", [](const auto &c) {
        const auto &s = c.target;
        return normalized(s.position) && std::isfinite(s.scale) && s.scale > 0 &&
               std::isfinite(s.rotationX) && std::isfinite(s.rotationY) &&
               std::isfinite(s.rotationZ) && std::isfinite(s.perspective) && s.perspective >= 0 &&
               (!c.focusEffect || c.focusEffect->isValid()) &&
               (!c.lens || c.lens->isValid());
    });
    validateMotionClips(t.cameraMotionClips, "摄像运动", [](const auto &c) {
        const auto &s = c.target;
        return normalized(s.position) && std::isfinite(s.size) && s.size > 0 &&
               finite(s.roundness, 0, 1) && finite(s.opacity, 0, 1);
    });
    QSet<QString> mosaicIds, stickerIds;
    for (const auto &c : t.mosaicClips) {
        require(!mosaicIds.contains(c.id), "打码轨道中存在重复片段。");
        mosaicIds.insert(c.id);
        const auto rect = c.sourceRect.clamped();
        require(timingValid(c.timing) && c.sourceRect.x == rect.x && c.sourceRect.y == rect.y &&
                    c.sourceRect.width == rect.width && c.sourceRect.height == rect.height &&
                    finite(c.cornerRadius, 0, .5) && finite(c.intensity, 0, 1) &&
                    finite(c.spotlightDimming, 0, .75) && finite(c.transitionInDuration, 0, 5) &&
                    finite(c.transitionOutDuration, 0, 5),
                "打码轨道中存在无效片段。");
    }
    for (const auto &c : t.stickerClips) {
        require(!stickerIds.contains(c.id), "贴图轨道中存在重复片段。");
        stickerIds.insert(c.id);
        require(timingValid(c.timing) && !c.relativePath.isEmpty() &&
                    !c.relativePath.startsWith('/') && !c.relativePath.split('/').contains("..") &&
                    normalized(c.position) && finite(c.width, .02, 1.5) &&
                    finite(c.rotationDegrees, -1080, 1080) && finite(c.opacity, 0, 1) &&
                    finite(c.cornerRadius, 0, 500) && finite(c.borderWidth, 0, 60) &&
                    finite(c.shadowOpacity, 0, 1) && finite(c.shadowRadius, 0, 160) &&
                    std::isfinite(c.shadowOffsetX) && std::isfinite(c.shadowOffsetY) &&
                    finite(c.enterDuration, 0, 5) && finite(c.exitDuration, 0, 5) &&
                    finite(c.backdropBlur, 0, 96),
                "贴图轨道中存在无效片段。");
    }
    QSet<QString> audioIds, videoIds, assetIds;
    for (const auto &c : t.audioClips) {
        require(!audioIds.contains(c.id), "音频轨道中存在重复片段。");
        audioIds.insert(c.id);
        require(timingValid(c.timing) && !c.sourcePath.isEmpty() &&
                    std::isfinite(c.sourceStart) && c.sourceStart >= 0 &&
                    finite(c.playbackRate, .1, 16) && finite(c.volume, 0, 2) &&
                    finite(c.fadeIn, 0, 30) && finite(c.fadeOut, 0, 30),
                "音频轨道中存在无效片段。");
    }
    for (const auto &c : t.videoClips) {
        require(!videoIds.contains(c.id), "画中画视频轨道中存在重复片段。");
        videoIds.insert(c.id);
        require(timingValid(c.timing) && !c.sourcePath.isEmpty() &&
                    std::isfinite(c.sourceStart) && c.sourceStart >= 0 &&
                    finite(c.playbackRate, .1, 16) && finite(c.volume, 0, 2) &&
                    normalized(c.position) && finite(c.width, .05, 1.5) &&
                    finite(c.opacity, 0, 1) && finite(c.cornerRadius, 0, 500) &&
                    finite(c.rotationDegrees, -1080, 1080),
                "画中画视频轨道中存在无效片段。");
    }
    QSet<QString> folderIds;
    for (const auto &f : t.mediaFolders) {
        require(!f.id.isEmpty() && !folderIds.contains(f.id) && !f.name.trimmed().isEmpty(),
                "媒体库文件夹中存在无效或重复项目。");
        folderIds.insert(f.id);
    }
    for (const auto &a : t.mediaAssets) {
        require(!assetIds.contains(a.id) && !a.relativePath.isEmpty(),
                "媒体库资源中存在无效或重复项目。");
        assetIds.insert(a.id);
    }
    QSet<QString> subtitleIds;
    for (const auto &c : t.subtitleCues) {
        require(!subtitleIds.contains(c.id), "字幕轨道中存在重复片段。");
        subtitleIds.insert(c.id);
        require(timingValid(c.timing), "字幕轨道中存在无效片段。");
    }
    if (t.subtitleStyle) {
        const auto &st = *t.subtitleStyle;
        require(finite(st.fontScale, .015, .12) && finite(st.bottomMargin, .01, .45) &&
                    finite(st.backgroundOpacity, 0, 1) && finite(st.strokeWidth, 0, 8),
                "字幕样式参数无效。");
    }
    QSet<QString> animIds;
    for (const auto &c : t.animationClips) {
        require(!animIds.contains(c.id), "动效轨道中存在重复片段。");
        animIds.insert(c.id);
        require(timingValid(c.timing) && normalized(c.position) && finite(c.width, .12, 1.2) &&
                    finite(c.opacity, 0, 1) && finite(c.rotationDegrees, -1080, 1080) &&
                    finite(c.backgroundOpacity, 0, 1) && finite(c.enterDuration, 0, 3) &&
                    finite(c.exitDuration, 0, 3) && finite(c.playbackRate, .1, 8),
                "动效轨道中存在无效片段。");
    }
    QSet<QString> screenEffectIds;
    for (const auto &c : t.screenEffectClips) {
        require(!screenEffectIds.contains(c.id), "画面特效轨道中存在重复片段。");
        screenEffectIds.insert(c.id);
        require(std::isfinite(c.startTime) && c.startTime >= 0 && std::isfinite(c.duration) &&
                    c.duration > 0 && std::isfinite(c.endTime()) && c.lens.isValid(),
                "画面特效轨道中存在无效片段。");
    }
    for (auto it = t.segmentSceneStyles.cbegin(); it != t.segmentSceneStyles.cend(); ++it) {
        require(segmentIds.contains(it.key()), "片段独立外观引用了不存在的主片段。");
    }
    for (auto it = t.segmentTransitions.cbegin(); it != t.segmentTransitions.cend(); ++it) {
        require(segmentIds.contains(it.key()) && finite(it->duration, .05, 2.0),
                "片段过渡设置无效。");
    }
}
void validateProject(const RecorderProject &p) {
    const auto &c = p.canvas;
    const auto crop = c.crop.clamped();
    require(finite(c.padding, 0, 1000) && finite(c.contentScale, .05, 8) &&
                normalized(c.contentPosition) && finite(c.cornerRadius, 0, 500) &&
                finite(c.borderWidth, 0, 60) && finite(c.shadowStrength, 0, 1) &&
                finite(c.backgroundBlur, 0, 96) && finite(c.insetOpacity, 0, 1) &&
                finite(c.screenFrameScale, .6, 1.6) &&
                finite(c.screenFrameToolbarScale, .65, 1.6) &&
                optionalRange(c.screenFrameOuterCornerRadius, 0, 160) &&
                optionalRange(c.screenFrameContentCornerRadius, 0, 160) &&
                characterCount(c.screenFrameTitle) <= 120 &&
                characterCount(c.screenFrameBrowserAddress) <= 240 && c.crop.x == crop.x &&
                c.crop.y == crop.y && c.crop.width == crop.width && c.crop.height == crop.height &&
                c.lens.isValid() && c.pictureColor.isValid(),
            "画布参数无效：包含越界、非有限或无效裁切/光学/调色值。");
    const auto &cam = p.camera;
    require(normalized(cam.position) && finite(cam.size, .01, 1) &&
                finite(cam.borderWidth, 0, 18) && finite(cam.shadowStrength, 0, 1) &&
                finite(cam.roundness, 0, 1) && finite(cam.scaleDuringZoom, .1, 2) &&
                normalized(cam.contentPosition) && finite(cam.contentScale, 1, 4),
            "摄像头参数无效：位置、大小或外观值超出可渲染范围。");
    require(finite(p.audio.systemVolume, 0, 1) && finite(p.audio.microphoneVolume, 0, 1),
            "音频参数无效：音量必须位于 0 到 1。");
    const auto &cursor = p.cursorStyle;
    require(!cursor.assetId.isEmpty() && finite(cursor.size, .25, 6) &&
                finite(cursor.idleDelay, .2, 8) && finite(cursor.motionTiltStrength, 2, 4) &&
                finite(cursor.timeOffset, -0.5, 0.5),
            "光标参数无效：尺寸、静止延迟、时间偏移或摆动强度超出支持范围。");
    const auto &motion = p.motion;
    require(optionalRange(motion.defaultZoomScale, 1, 6),
            "动画参数无效：新动画倍率必须在 1 到 6 倍之间。");
    if (motion.defaultScreenMotion)
        require(screenCreationValid(*motion.defaultScreenMotion),
                "动画参数无效：新屏幕 3D 动画的参数无法稳定求值。");
    require(finite(motion.screenSpringMass, .01, 20) &&
                finite(motion.screenSpringStiffness, 1, 5000) &&
                finite(motion.screenSpringDamping, .1, 1000) &&
                finite(motion.cursorSpringMass, .01, 20) &&
                finite(motion.cursorSpringStiffness, 1, 5000) &&
                finite(motion.cursorSpringDamping, .1, 1000) &&
                finite(motion.defaultZoomTransitionDuration, 0, 5),
            "动画参数无效：弹簧或默认过渡参数无法稳定求值。");
    const auto &opening = p.openingSequence;
    const QSet<OpeningSequenceElement> included(opening.includedElements.cbegin(),
                                                opening.includedElements.cend()),
        order(opening.elementOrder.cbegin(), opening.elementOrder.cend());
    require(finite(opening.duration, .4, 8) && finite(opening.stagger, 0, 1.2) &&
                opening.stagger <=
                    opening.maximumStagger(static_cast<int>(opening.includedElements.size())) +
                        .000001 &&
                included.size() == opening.includedElements.size() &&
                order == QSet<OpeningSequenceElement>{OpeningSequenceElement::screen,
                                                      OpeningSequenceElement::camera,
                                                      OpeningSequenceElement::stickers} &&
                opening.elementOrder.size() == 3,
            "开场编排参数无效：时长、间隔或元素顺序无效。");
    validateTimeline(p.timeline);
}
} // namespace dogsc
