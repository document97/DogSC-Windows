// RecorderCore/FrameScene.swift. Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include <QVarLengthArray>
#include <algorithm>
#include <cmath>
#include <limits>
#include "CompositionScene.h"
#include "CursorGeometry.h"
#include "ElementOpening.h"
#include "FocusScene.h"
#include "FrameDecoration.h"
#include "StickerTransition.h"
namespace dogsc {
enum class FrameColorSpace { linearSRGB, sRGB };
struct FrameColorContract {
    bool operator==(const FrameColorContract &) const = default;
    FrameColorSpace workingSpace = FrameColorSpace::linearSRGB, outputSpace = FrameColorSpace::sRGB;
    bool isHDR = false;
};
struct FrameShadow {
    bool operator==(const FrameShadow &) const = default;
    HexColor color{HexColor::black};
    double opacity = 0, radius = 0;
    CompositionPoint offset;
};
struct FrameBackgroundScene {
    bool operator==(const FrameBackgroundScene &) const = default;
    BackgroundSource source;
    double blurRadius = 0, patternScale = 1, patternOpacity = 1;
};
struct FrameMosaicScene {
    bool operator==(const FrameMosaicScene &) const = default;
    NormalizedOverlayRect sourceRect;
    double cornerRadius = 0;
    MosaicEffectStyle style = MosaicEffectStyle::blur;
    double intensity = 0, spotlightDimming = .22, transitionProgress = 1;
};
struct FrameScreenScene {
    bool operator==(const FrameScreenScene &) const = default;
    NormalizedCrop sourceCrop;
    std::optional<MediaRotation::Transform> mediaTransform;
    CompositionRect fittedRect, baseRect, finalRect;
    ProjectedScreenQuad projectedQuad;
    double cornerRadius = 0, borderWidth = 0;
    HexColor borderColor;
    double borderOpacity = 0;
    std::optional<FrameShadow> shadow;
    std::optional<FrameScreenChromeScene> decoration;
    QVector<FrameMosaicScene> mosaics;
    std::optional<FrameFocusScene> focusEffect;
    double opacity = 1;
    CameraBeautySettings beauty;
    ScreenLook screenLook;
    ScreenExposure screenExposure;
    PictureColor pictureColor;
    CompositionPoint opticsFocus{0.5, 0.5};
    double opticsMagnification = 1.0;
    CompositionRect projectionRect() const {
        return decoration ? decoration->outerRect : finalRect;
    }
    CompositionPoint contentPointForSource(CompositionPoint point) const {
        const auto crop = sourceCrop.clamped();
        const CompositionPoint local{(point.x - crop.x) / crop.width,
                                     (point.y - crop.y) / crop.height};
        return mediaTransform ? mediaTransform->forward(local) : local;
    }
    CompositionPoint sourcePointForContent(CompositionPoint point) const {
        const auto crop = sourceCrop.clamped();
        const CompositionPoint local = mediaTransform ? mediaTransform->inverse(point) : point;
        return {crop.x + local.x * crop.width, crop.y + local.y * crop.height};
    }
};
struct FrameCameraScene {
    bool operator==(const FrameCameraScene &) const = default;
    CompositionRect rect;
    std::optional<CameraContentFillLayout> contentFill;
    double cornerRadius = 0, borderWidth = 0;
    HexColor borderColor{HexColor::white};
    std::optional<FrameShadow> shadow;
    double opacity = 1;
    bool isMirrored = false;
    CameraBeautySettings beauty;
    PictureColor pictureColor;
};
enum class FrameCursorAttachment { screen };
struct FrameCursorScene {
    bool operator==(const FrameCursorScene &) const = default;
    QString assetId;
    CursorAssetMetrics metrics;
    CompositionPoint normalizedScreenPosition;
    CursorRenderLayout layout;
    bool isClicking = false;
    std::optional<PointerClickPhase> clickPhase;
    CursorClickEffectStyle clickStyle = CursorClickEffectStyle::ripple;
    std::optional<HexColor> clickColor;
    double clickOpacity = .8, clickScale = 1, rotationRadians = 0;
    std::optional<FrameShadow> shadow;
    FrameCursorAttachment attachment = FrameCursorAttachment::screen;
    double pressScale = 1.0;
    HexColor effectiveClickColor() const {
        return clickColor.value_or(metrics.clickColor);
    }
};
struct FrameStickerScene {
    bool operator==(const FrameStickerScene &) const = default;
    QString id, relativePath;
    CompositionPoint position;
    double width = 0, rotationRadians = 0, opacity = 0, scale = 1;
    CompositionPoint offset;
    double cornerRadius = 0, borderWidth = 0;
    HexColor borderColor;
    double shadowOpacity = 0, shadowRadius = 0;
    CompositionPoint shadowOffset;
    double backdropBlur = 0;
    bool backdropBlurIncludesCamera = false, hidesScreen = false, hidesCamera = false;
    double transitionProgress = 0;
    qint64 layerIndex = 0;
    bool aboveCamera = true;
};
struct FrameVideoOverlayScene {
    bool operator==(const FrameVideoOverlayScene &) const = default;
    QString id, sourcePath;
    double sourceTime = 0;
    CompositionPoint position{.5, .5};
    double width = .42, rotationRadians = 0, opacity = 1, cornerRadius = 18;
    std::optional<MediaRotation> mediaRotation;
    qint64 layerIndex = 0;
    bool aboveCamera = true;
};
struct FrameSubtitleScene {
    bool operator==(const FrameSubtitleScene &) const = default;
    QString id;
    QString text;
    std::optional<QString> secondaryText;
    SubtitleStyle style;
    double opacity = 1;
    double offsetY = 0;
    double scale = 1;
    double progress = 1;
};
struct FrameAnimationScene {
    bool operator==(const FrameAnimationScene &) const = default;
    QString id;
    AnimationTemplate templateKind = AnimationTemplate::lowerThird;
    QString title;
    QString subtitle;
    QString badgeText;
    QString htmlSource;
    CompositionPoint position{.5, .82};
    double width = .44, rotationRadians = 0, opacity = 1;
    HexColor accentColor{0x38BDF8};
    HexColor backgroundColor{0x111827};
    HexColor textColor{HexColor::white};
    double backgroundOpacity = .88;
    double enterProgress = 1, exitProgress = 1, localTime = 0, duration = 3.0;
    qint64 layerIndex = 0;
    bool aboveCamera = true;
};
enum class FrameLayerRole { background, screen, cursor, spotlight, camera, stickers, subtitles };
struct FrameScene {
    bool operator==(const FrameScene &) const = default;
    double time = 0;
    QSizeF canvasSize;
    FrameColorContract color;
    FrameBackgroundScene background;
    FrameScreenScene screen;
    std::optional<FrameCameraScene> camera;
    std::optional<FrameCursorScene> cursor;
    QVector<FrameStickerScene> stickers;
    StickerBackdropScene stickerBackdrop;
    QVector<FrameLayerRole> layerOrder;
    QVector<FrameVideoOverlayScene> videoOverlays;
    QVector<FrameSubtitleScene> subtitles;
    double transitionFadeBlack = 0;
    QVector<FrameAnimationScene> animations;
    std::optional<FrameKeyboardHintScene> keyboardHint;
};
template <typename Clip>
class SortedIntervalTrack {
  public:
    SortedIntervalTrack() = default;
    explicit SortedIntervalTrack(QVector<Clip> clips) {
        m_items.reserve(clips.size());
        for (qsizetype i = 0; i < clips.size(); ++i) {
            const double s = clips[i].timing.startTime;
            const double e = clips[i].timing.endTime();
            m_items.push_back({s, e, i, std::move(clips[i])});
        }
        std::stable_sort(m_items.begin(), m_items.end(),
                         [](const Entry &a, const Entry &b) { return a.start < b.start; });
        m_prefixMaxEnd.resize(m_items.size());
        double maxEnd = -std::numeric_limits<double>::infinity();
        for (qsizetype i = 0; i < m_items.size(); ++i) {
            maxEnd = std::max(maxEnd, m_items[i].end);
            m_prefixMaxEnd[i] = maxEnd;
        }
    }
    template <typename Fn>
    void visitActive(double time, Fn &&fn) const {
        if (!std::isfinite(time) || m_items.isEmpty())
            return;
        auto upper = std::upper_bound(m_items.begin(), m_items.end(), time,
                                      [](double t, const Entry &e) { return t < e.start; });
        if (upper == m_items.begin())
            return;
        qsizetype pos = upper - m_items.begin() - 1;
        QVarLengthArray<qsizetype, 8> hits;
        for (;;) {
            if (m_items[pos].clip.timing.contains(time))
                hits.push_back(pos);
            if (pos <= 0 || m_prefixMaxEnd[pos - 1] < time)
                break;
            --pos;
        }
        std::sort(hits.begin(), hits.end(), [&](qsizetype a, qsizetype b) {
            return m_items[a].originalIndex < m_items[b].originalIndex;
        });
        for (const qsizetype idx : hits)
            fn(m_items[idx].clip);
    }
    bool isEmpty() const { return m_items.isEmpty(); }
    qsizetype size() const { return m_items.size(); }

  private:
    struct Entry {
        double start = 0;
        double end = 0;
        qsizetype originalIndex = 0;
        Clip clip;
    };
    QVector<Entry> m_items;
    QVector<double> m_prefixMaxEnd;
};
struct FrameSceneRequest {
    double time = 0;
    std::optional<double> outputDuration;
    QSizeF canvasSize{1920, 1080};
    double sourceAspectRatio = 16.0 / 9;
    std::optional<QSizeF> cameraSourceSize;
    const ProjectPointerTrack *pointerTrack = nullptr;
    std::optional<PointerTrackEvaluation> pointerEvaluation;
    std::optional<CursorAssetMetrics> cursorMetrics;
    QHash<QString, CursorAssetMetrics> cursorMetricsByAssetId;
    const ZoomTrack *zoomTrack = nullptr;
    const ScreenMotionTrack *screenMotionTrack = nullptr;
    const CameraMotionTrack *cameraMotionTrack = nullptr;
    const StickerTransitionTrack *stickerTrack = nullptr;
    const SortedIntervalTrack<MosaicClip> *mosaicTrack = nullptr;
    const SortedIntervalTrack<VideoClip> *videoOverlayTrack = nullptr;
    const SortedIntervalTrack<AnimationClip> *animationTrack = nullptr;
    const SortedIntervalTrack<SubtitleCue> *subtitleTrack = nullptr;
    FrameColorContract color;
};
struct FrameRenderPlan {
    bool operator==(const FrameRenderPlan &) const = default;
    double presentationTime = 0, outputDuration = 0;
    int frameRate = 60;
    FrameScene scene;
};
FrameScene evaluateFrameScene(const RecorderProject &project, const FrameSceneRequest &request);
FrameRenderPlan evaluateFrameRenderPlan(const RecorderProject &project, FrameSceneRequest request,
                                        double outputDuration, int frameRate,
                                        const TimelineMediaPlan *cameraTimeline = nullptr);
FrameRenderPlan refreshingFrameCursor(const FrameRenderPlan &plan, double presentationTime,
                                      const RecorderProject &project,
                                      const ProjectPointerTrack *pointerTrack,
                                      std::optional<CursorAssetMetrics> metrics,
                                      const QHash<QString, CursorAssetMetrics> &metricsByAssetId,
                                      const ZoomTrack &zoomTrack);
} // namespace dogsc
