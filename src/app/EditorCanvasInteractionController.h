// Ports DogSCApp/EditorCanvasOverlayInteraction.swift,
// EditorCanvasInteractionSupport.swift and EditorCanvasOverlayQuickControls.swift
// direct canvas manipulation & snap geometry for Screen, Camera, Mosaic & Sticker.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "core/FrameScene.h"
#include "editor/EditorMediaSession.h"
#include "editor/EditorPlaybackController.h"
#include "editor/EditorStore.h"
#include "editor/PreviewPlaybackEvaluation.h"
#include <memory>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QRectF>
#include <QSizeF>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>
#include <optional>

namespace dogsc {

class EditorWindowController;

// Pure snap & rotation geometry helpers (matching CanvasSnapMath &
// EditorCanvasOverlayInteraction.swift).
struct CanvasSnapResult {
    CompositionPoint point;
    std::optional<double> guideX;
    std::optional<double> guideY;
};

struct CanvasAlignmentGaps {
    double beforeStart = 0.0;
    double beforeEnd = 0.0;
    double afterStart = 0.0;
    double afterEnd = 0.0;
};

struct CanvasAlignmentAxis {
    double position = 0.5;
    std::optional<double> guide;
    std::optional<CanvasAlignmentGaps> gaps;
};

struct CanvasOverlayAlignmentResult {
    CompositionPoint point;
    CanvasAlignmentAxis x;
    CanvasAlignmentAxis y;
};

struct MosaicSnapResult {
    NormalizedOverlayRect rect;
    std::optional<double> guideX;
    std::optional<double> guideY;
};

namespace CanvasDirectMath {
double normalizedSnapThreshold(double axisTravel, double minLimit = 0.005, double maxLimit = 0.03);
CanvasSnapResult snapNormalizedCenter(CompositionPoint proposed, QSizeF normalizedSize,
                                      QSizeF canvasSize);
CanvasOverlayAlignmentResult alignOverlayCenter(CompositionPoint proposed, QSizeF normalizedSize,
                                                const QVector<QRectF> &peers, QSizeF canvasSize,
                                                bool enabled = true);
MosaicSnapResult snapMosaicRect(NormalizedOverlayRect proposed, double thresholdX,
                                double thresholdY);
MosaicSnapResult snapMosaicResize(NormalizedOverlayRect proposed, const QString &corner,
                                  double thresholdX, double thresholdY);
double snapStickerRotationDegrees(double proposedDegrees);
CompositionPoint mosaicSourceDelta(double dx, double dy, const FrameScreenScene &screen);
} // namespace CanvasDirectMath

class EditorCanvasInteractionController : public QObject {
    Q_OBJECT

    Q_PROPERTY(QVariantMap screenTarget READ screenTarget NOTIFY overlayChanged)
    Q_PROPERTY(QVariantMap cameraTarget READ cameraTarget NOTIFY overlayChanged)
    Q_PROPERTY(QVariantList mosaicTargets READ mosaicTargets NOTIFY overlayChanged)
    Q_PROPERTY(QVariantList stickerTargets READ stickerTargets NOTIFY overlayChanged)
    Q_PROPERTY(QVariantList videoOverlayTargets READ videoOverlayTargets NOTIFY overlayChanged)
    Q_PROPERTY(QVariantList animationTargets READ animationTargets NOTIFY overlayChanged)
    Q_PROPERTY(QVariantMap linearFocusTarget READ linearFocusTarget NOTIFY overlayChanged)
    Q_PROPERTY(QVariantMap focusPuckTarget READ focusPuckTarget NOTIFY overlayChanged)
    Q_PROPERTY(bool cameraFramingMode READ cameraFramingMode NOTIFY cameraFramingModeChanged)
    Q_PROPERTY(QVariantMap dragReadout READ dragReadout NOTIFY overlayChanged)
    Q_PROPERTY(QVariantMap selectedQuickBar READ selectedQuickBar NOTIFY overlayChanged)
    Q_PROPERTY(double snapGuideX READ snapGuideX NOTIFY snapChanged)
    Q_PROPERTY(double snapGuideY READ snapGuideY NOTIFY snapChanged)
    Q_PROPERTY(QVariantList spacingGuides READ spacingGuides NOTIFY snapChanged)

  public:
    explicit EditorCanvasInteractionController(EditorWindowController *owner,
                                               QObject *parent = nullptr);
    ~EditorCanvasInteractionController() override;

    void bind(EditorStore *store, EditorMediaSession *media, EditorPlaybackController *playback);
    void unbind();
    void updateViewportSize(QSizeF canvasPointSize);
    void updateStickerSizes(const QHash<QString, QImage> &images);
    void refreshScene();

    QVariantMap screenTarget() const {
        return m_screenTarget;
    }
    QVariantMap cameraTarget() const {
        return m_cameraTarget;
    }
    QVariantList mosaicTargets() const {
        return m_mosaicTargets;
    }
    QVariantList stickerTargets() const {
        return m_stickerTargets;
    }
    QVariantList videoOverlayTargets() const {
        return m_videoOverlayTargets;
    }
    QVariantList animationTargets() const {
        return m_animationTargets;
    }
    QVariantMap linearFocusTarget() const {
        return m_linearFocusTarget;
    }
    QVariantMap focusPuckTarget() const {
        return m_focusPuckTarget;
    }
    bool cameraFramingMode() const {
        return m_cameraFramingMode;
    }
    QVariantMap dragReadout() const {
        return m_dragReadout;
    }
    QVariantMap selectedQuickBar() const {
        return m_quickBar;
    }
    double snapGuideX() const {
        return m_snapGuideX.value_or(-1.0);
    }
    double snapGuideY() const {
        return m_snapGuideY.value_or(-1.0);
    }
    QVariantList spacingGuides() const {
        return m_spacingGuides;
    }

    // Screen & Camera direct drag/resize
    Q_INVOKABLE void selectScreen();
    Q_INVOKABLE void beginScreenDrag();
    Q_INVOKABLE void updateScreenDrag(double dx, double dy);
    Q_INVOKABLE void endScreenDrag(bool commit);

    Q_INVOKABLE void selectCamera();
    Q_INVOKABLE void beginCameraDrag();
    Q_INVOKABLE void updateCameraDrag(double dx, double dy);
    Q_INVOKABLE void endCameraDrag(bool commit);
    Q_INVOKABLE void beginCameraResize();
    Q_INVOKABLE void updateCameraResize(double scaleFactor);
    Q_INVOKABLE void endCameraResize(bool commit);

    // Mosaic direct move & 4-corner resize
    Q_INVOKABLE void selectMosaic(const QString &id);
    Q_INVOKABLE void beginMosaicDrag(const QString &id);
    Q_INVOKABLE void updateMosaicDrag(double dx, double dy);
    Q_INVOKABLE void endMosaicDrag(bool commit);
    Q_INVOKABLE void beginMosaicResize(const QString &id, const QString &corner);
    Q_INVOKABLE void updateMosaicResize(double dx, double dy);
    Q_INVOKABLE void endMosaicResize(bool commit);

    // Sticker direct move, proportional corner resize & rotation
    Q_INVOKABLE void selectSticker(const QString &id);
    Q_INVOKABLE void beginStickerDrag(const QString &id);
    Q_INVOKABLE void updateStickerDrag(double dx, double dy);
    Q_INVOKABLE void endStickerDrag(bool commit);
    Q_INVOKABLE void beginStickerResize(const QString &id);
    Q_INVOKABLE void updateStickerResize(double radiusRatio);
    Q_INVOKABLE void endStickerResize(bool commit);
    Q_INVOKABLE void beginStickerRotate(const QString &id);
    Q_INVOKABLE void updateStickerRotate(double deltaDegrees);
    Q_INVOKABLE void endStickerRotate(bool commit);

    // PiP VideoClip direct move, proportional corner resize & rotation
    Q_INVOKABLE void selectVideoOverlay(const QString &id);
    Q_INVOKABLE void beginVideoOverlayDrag(const QString &id);
    Q_INVOKABLE void updateVideoOverlayDrag(double dx, double dy);
    Q_INVOKABLE void endVideoOverlayDrag(bool commit);
    Q_INVOKABLE void beginVideoOverlayResize(const QString &id);
    Q_INVOKABLE void updateVideoOverlayResize(double radiusRatio);
    Q_INVOKABLE void endVideoOverlayResize(bool commit);
    Q_INVOKABLE void beginVideoOverlayRotate(const QString &id);
    Q_INVOKABLE void updateVideoOverlayRotate(double deltaDegrees);
    Q_INVOKABLE void endVideoOverlayRotate(bool commit);

    // Motion Graphics AnimationClip direct move, resize & rotate
    Q_INVOKABLE void selectAnimation(const QString &id);
    Q_INVOKABLE void beginAnimationDrag(const QString &id);
    Q_INVOKABLE void updateAnimationDrag(double dx, double dy);
    Q_INVOKABLE void endAnimationDrag(bool commit);
    Q_INVOKABLE void beginAnimationResize(const QString &id);
    Q_INVOKABLE void updateAnimationResize(double radiusRatio);
    Q_INVOKABLE void endAnimationResize(bool commit);
    Q_INVOKABLE void beginAnimationRotate(const QString &id);
    Q_INVOKABLE void updateAnimationRotate(double deltaDegrees);
    Q_INVOKABLE void endAnimationRotate(bool commit);

    // Linear focus direct canvas overlay (EditorLinearFocusCanvasOverlay.swift)
    Q_INVOKABLE void beginLinearFocusDrag(const QString &role, double startX, double startY);
    Q_INVOKABLE void updateLinearFocusDrag(double currentX, double currentY);
    Q_INVOKABLE void endLinearFocusDrag(bool commit);

    // 3D screen anchor & Zoom focus puck direct canvas drag
    Q_INVOKABLE void beginFocusPuckDrag();
    Q_INVOKABLE void updateFocusPuckDrag(double dx, double dy);
    Q_INVOKABLE void endFocusPuckDrag(bool commit);

    // Camera mask live framing (double-click camera to pan/wheel-zoom inside mask)
    Q_INVOKABLE void enterCameraFramingMode();
    Q_INVOKABLE void exitCameraFramingMode();
    Q_INVOKABLE void beginCameraFramingPan();
    Q_INVOKABLE void updateCameraFramingPan(double dx, double dy);
    Q_INVOKABLE void endCameraFramingPan(bool commit);
    Q_INVOKABLE void adjustCameraFramingScale(double wheelDeltaSteps);
    Q_INVOKABLE bool scaleSelectedTargetByWheel(double angleDeltaY, bool ctrlHeld);

  signals:
    void overlayChanged();
    void cameraFramingModeChanged();
    void snapChanged();
    void errorOccurred(const QString &message);

  private:
    void setSnapGuides(std::optional<double> gx, std::optional<double> gy,
                       QVariantList spacing = {});
    QVector<QRectF> collectAlignmentPeers(const QString &excludeKind,
                                          const QString &excludeId) const;
    QVariantList buildSpacingGuides(const CanvasOverlayAlignmentResult &aligned) const;
    void clearDragState();
    void onPlaybackTimelineChanged(const EditorPlaybackTimelineSnapshot &snapshot);
    EditorCanvasEditScope activeScreenScope() const;
    EditorCanvasEditScope activeCameraScope() const;

    QPointer<EditorWindowController> m_owner;
    QPointer<EditorStore> m_store;
    QPointer<EditorMediaSession> m_media;
    QPointer<EditorPlaybackController> m_playback;

    QSizeF m_canvasSize{640.0, 360.0};
    QHash<QString, QSizeF> m_stickerImageSizes;
    std::optional<FrameScene> m_scene;

    QVariantMap m_screenTarget;
    QVariantMap m_cameraTarget;
    QVariantList m_mosaicTargets;
    QVariantList m_stickerTargets;
    QVariantList m_videoOverlayTargets;
    QVariantList m_animationTargets;
    QVariantMap m_linearFocusTarget;
    QVariantMap m_focusPuckTarget;
    bool m_cameraFramingMode = false;
    QVariantMap m_dragReadout;
    QVariantMap m_quickBar;

    enum class ActiveDragKind {
        none,
        screenMove,
        cameraMove,
        cameraResize,
        cameraFramingPan,
        focusPuckMove,
        mosaicMove,
        mosaicResize,
        stickerMove,
        stickerResize,
        stickerRotate,
        videoMove,
        videoResize,
        videoRotate,
        animationMove,
        animationResize,
        animationRotate
    };
    ActiveDragKind m_activeDragKind = ActiveDragKind::none;
    QString m_focusPuckKind;

    std::optional<double> m_snapGuideX;
    std::optional<double> m_snapGuideY;
    QVariantList m_spacingGuides;
    QVector<QRectF> m_alignmentPeers;

    // Active drag origins
    EditorCanvasEditScope m_activeScope;
    std::optional<CompositionPoint> m_posOrigin;
    std::optional<double> m_scalarOrigin;
    QString m_activeOverlayId;
    QString m_activeCorner;
    std::optional<NormalizedOverlayRect> m_mosaicOrigin;
    QSizeF m_dragNormalizedSize;
    QString m_linearFocusClipId;
    QString m_linearFocusRole;
    std::optional<FocusEffect> m_linearFocusOrigin;
    CompositionPoint m_linearFocusStartCanvas;
    std::unique_ptr<EditorCanvasPlaybackTrackCache> m_trackCache;
    bool m_wasPlaying = false;
};

} // namespace dogsc
