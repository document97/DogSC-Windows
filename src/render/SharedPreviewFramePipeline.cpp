#include "SharedPreviewFramePipeline.h"
#include <cmath>
#include <concepts>
namespace dogsc {
static_assert(std::equality_comparable<FrameScene>, "preview signatures compare whole scenes");
namespace {
bool layerOrdersMatch(const QVector<FrameLayerRole> &lhs, const QVector<FrameLayerRole> &rhs,
                      bool ignoringCursor) {
    if (!ignoringCursor)
        return lhs == rhs;
    qsizetype left = 0, right = 0;
    while (true) {
        while (left < lhs.size() && lhs[left] == FrameLayerRole::cursor)
            ++left;
        while (right < rhs.size() && rhs[right] == FrameLayerRole::cursor)
            ++right;
        if (left == lhs.size() || right == rhs.size())
            return left == lhs.size() && right == rhs.size();
        if (lhs[left] != rhs[right])
            return false;
        ++left;
        ++right;
    }
}
bool scenesMatchVisually(const FrameScene &lhs, const FrameScene &rhs, bool ignoringCursor) {
    if (!(lhs.canvasSize == rhs.canvasSize && lhs.color == rhs.color &&
          lhs.background == rhs.background && lhs.screen == rhs.screen &&
          lhs.camera == rhs.camera && lhs.stickers == rhs.stickers &&
          lhs.stickerBackdrop == rhs.stickerBackdrop))
        return false;
    if (!ignoringCursor && !(lhs.cursor == rhs.cursor))
        return false;
    return layerOrdersMatch(lhs.layerOrder, rhs.layerOrder, ignoringCursor);
}
QRectF unionRect(const QRectF &a, const QRectF &b) {
    return a.united(b);
}
// The authored camera is above the cursor. A separate cursor overlay is above
// the raster surface, so it is equivalent only while its complete footprint
// does not overlap that later camera layer.
bool cursorIntersectsLaterCamera(const FrameScene &scene) {
    if (!scene.cursor || !scene.camera || !(scene.camera->opacity > 0))
        return false;
    const auto cursorIndex = scene.layerOrder.indexOf(FrameLayerRole::cursor);
    const auto cameraIndex = scene.layerOrder.indexOf(FrameLayerRole::camera);
    if (cursorIndex < 0 || cameraIndex < 0 || cursorIndex >= cameraIndex)
        return false;
    const auto &cursor = *scene.cursor;
    const auto &layout = cursor.layout;
    QRectF cursorRect(layout.origin.x, layout.origin.y, layout.size.width(),
                      layout.size.height());
    if (cursor.isClicking) {
        const double footprint =
            std::max(layout.clickDiameter, layout.clickEffectHeight * 2.5) * cursor.clickScale;
        const double radius = footprint / 2;
        cursorRect = unionRect(cursorRect, QRectF(layout.pointer.x - radius,
                                                  layout.pointer.y - radius, radius * 2,
                                                  radius * 2));
    }
    if (cursor.shadow && cursor.shadow->opacity > 0) {
        const auto &shadow = *cursor.shadow;
        cursorRect = unionRect(cursorRect, cursorRect.translated(shadow.offset.x, shadow.offset.y)
                                               .adjusted(-shadow.radius, -shadow.radius,
                                                         shadow.radius, shadow.radius));
    }
    const auto &camera = *scene.camera;
    QRectF cameraRect = QRectF(camera.rect.x, camera.rect.y, camera.rect.width, camera.rect.height)
                            .adjusted(-camera.borderWidth, -camera.borderWidth,
                                      camera.borderWidth, camera.borderWidth);
    if (camera.shadow && camera.shadow->opacity > 0) {
        const auto &shadow = *camera.shadow;
        cameraRect = unionRect(cameraRect, cameraRect.translated(shadow.offset.x, shadow.offset.y)
                                               .adjusted(-shadow.radius, -shadow.radius,
                                                         shadow.radius, shadow.radius));
    }
    return cursorRect.intersects(cameraRect);
}
} // namespace

bool PreviewVisualSignature::operator==(const PreviewVisualSignature &other) const {
    if (separatesCursor != other.separatesCursor || contentRevision != other.contentRevision ||
        backingScale != other.backingScale ||
        destinationPixelSize != other.destinationPixelSize ||
        !(colorContract == other.colorContract) || plan.frameRate != other.plan.frameRate)
        return false;
    if (plan.scene.background.source.kind == BackgroundSource::Kind::dynamicFlow &&
        plan.scene.time != other.plan.scene.time)
        return false;
    return scenesMatchVisually(plan.scene, other.plan.scene, separatesCursor);
}

PreviewCursorOverlayAppearance::PreviewCursorOverlayAppearance(const FrameCursorScene &cursor)
    : assetId(cursor.assetId), shadow(cursor.shadow), clickColor(cursor.effectiveClickColor()),
      clickStyle(cursor.clickStyle), clickOpacity(cursor.clickOpacity),
      clickScale(cursor.clickScale), clickDiameter(cursor.layout.clickDiameter * cursor.clickScale),
      clickLineWidth(cursor.layout.clickLineWidth) {}

int PreviewCursorContentsSignature::pixelDimension(double value) {
    if (!std::isfinite(value) || !(value > 0))
        return 1;
    return std::max(int(std::ceil(value - .000001)), 1);
}

QImage PreviewCursorBitmapCache::image(const PreviewCursorContentsSignature &signature,
                                       const std::function<QImage()> &make) {
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it)
        if (it->signature == signature) {
            m_entries.splice(m_entries.end(), m_entries, it);
            return m_entries.back().image;
        }
    auto image = make();
    if (image.isNull())
        return image;
    Entry entry{signature, image};
    if (entry.cost() > costLimit)
        return image;
    while (!m_entries.empty() &&
           (int(m_entries.size()) >= countLimit || m_totalCost + entry.cost() > costLimit)) {
        m_totalCost -= m_entries.front().cost();
        m_entries.pop_front();
    }
    m_totalCost += entry.cost();
    m_entries.push_back(std::move(entry));
    return image;
}

void PreviewCursorBitmapCache::reset() {
    m_entries.clear();
    m_totalCost = 0;
}

namespace PreviewCameraFrameContinuityPolicy {
// A paused seek evaluates the destination scene immediately while the exact
// camera frame arrives asynchronously; the screen keeps its last pixel across
// that hand-off, so the camera does too. A media generation is a hard boundary.
bool canUseCachedFrame(std::optional<quint64> cachedMediaGeneration,
                       std::optional<quint64> cachedDiscontinuityID,
                       quint64 currentMediaGeneration, quint64 currentDiscontinuityID,
                       bool presentationIsPaused) {
    if (cachedMediaGeneration != currentMediaGeneration)
        return false;
    return cachedDiscontinuityID == currentDiscontinuityID || presentationIsPaused;
}
bool shouldHoldPresentedFrame(const FrameScene &scene, bool cameraIsExpected,
                              bool hasCameraFrame) {
    return cameraIsExpected && !hasCameraFrame && scene.camera && scene.camera->opacity > .001;
}
} // namespace PreviewCameraFrameContinuityPolicy

namespace PreviewPresentationVisibilityPolicy {
bool shouldSuspend(bool hasWindow, bool isMinimized, bool isVisible, bool isApplicationActive) {
    return !hasWindow || isMinimized || !isVisible || !isApplicationActive;
}
} // namespace PreviewPresentationVisibilityPolicy

namespace PreviewLayerRetirementPolicy {
bool shouldFinalize(quint64 requestedGeneration, quint64 latestGeneration, bool isSuspended,
                    bool ownsRequestedLayer) {
    return requestedGeneration == latestGeneration && isSuspended && ownsRequestedLayer;
}
} // namespace PreviewLayerRetirementPolicy

namespace PreviewRenderBackpressurePolicy {
int maximumInFlight(bool isPausedFrame, int playbackLimit) {
    return isPausedFrame ? 1 : std::max(playbackLimit, 1);
}
bool shouldDiscardBeforeRendering(bool isPausedFrame, quint64 generation,
                                  quint64 latestGeneration) {
    return isPausedFrame && generation != latestGeneration;
}
bool shouldPresent(quint64 jobEpochID, quint64 latestEpochID) {
    return jobEpochID == latestEpochID;
}
} // namespace PreviewRenderBackpressurePolicy

PreviewEffectPrewarmSignature::PreviewEffectPrewarmSignature(
    const FrameRenderPlan &plan, const SharedFrameRenderResources &resources, QSize size)
    : width(size.width()), height(size.height()) {
    const auto &scene = plan.scene;
    const auto &screen = scene.screen;
    const auto camera = scene.camera;
    const auto shadowOpacity = [](const std::optional<FrameShadow> &shadow) {
        return shadow ? shadow->opacity : 0.0;
    };
    branches = {
        !SharedFrameRenderer::isIdentityProjection(screen),
        screen.decoration.has_value(),
        screen.cornerRadius > 0,
        screen.borderWidth > 0,
        shadowOpacity(screen.shadow) > 0,
        screen.opacity > 0 && screen.opacity < 1,
        screen.focusEffect.has_value(),
        scene.cursor.has_value() && resources.cursor.has_value(),
        (camera ? camera->opacity : 0) > 0 && resources.camera.has_value(),
        (camera ? camera->borderWidth : 0) > 0,
        (camera ? shadowOpacity(camera->shadow) : 0) > 0,
        (camera ? camera->opacity : 1) < 1,
        scene.background.blurRadius > 0,
        scene.stickerBackdrop.screenBlur > 0,
        scene.stickerBackdrop.cameraBlur > 0,
        scene.stickerBackdrop.screenSuppression > 0,
        scene.stickerBackdrop.cameraSuppression > 0,
    };
    for (const auto &mosaic : screen.mosaics)
        mosaicStyles.push_back(int(mosaic.style));
    for (const auto &sticker : scene.stickers)
        stickerBranches.push_back({sticker.cornerRadius > 0, sticker.borderWidth > 0,
                                   sticker.shadowOpacity > 0, sticker.backdropBlur > 0,
                                   sticker.opacity < 1, std::abs(sticker.rotationRadians) > .001,
                                   resources.stickers.contains(sticker.relativePath),
                                   sticker.opacity > 0 && sticker.scale > 0});
}

namespace SharedPreviewFramePipeline {
bool canSeparateCursor(const FrameRenderPlan &plan) {
    const auto &scene = plan.scene;
    // The cursor is part of the suppressed recording: keep it in the shared
    // composite while stickers hide the screen.
    if (scene.stickerBackdrop.screenSuppression > 0)
        return false;
    // A separated cursor would stay sharp above the spotlight's dimming.
    if (scene.layerOrder.contains(FrameLayerRole::spotlight))
        return false;
    // CUR-002/PRE-002: a 3D screen still keeps its pointer separate; only a
    // later camera layer requires raster composition under perspective.
    return !SharedFrameRenderer::isIdentityProjection(scene.screen)
               ? !scene.camera.has_value()
               : !cursorIntersectsLaterCamera(scene);
}

FrameRenderPlan rasterPlan(const FrameRenderPlan &plan) {
    return rasterPlan(plan, canSeparateCursor(plan));
}

FrameRenderPlan rasterPlan(const FrameRenderPlan &plan, bool separatesCursor) {
    auto result = plan;
    result.presentationTime = 0;
    result.outputDuration = 0;
    // Keep the evaluated time: animated backgrounds use it as their phase.
    if (separatesCursor) {
        result.scene.cursor.reset();
        result.scene.layerOrder.removeAll(FrameLayerRole::cursor);
    }
    return result;
}

GpuImage render(SharedFrameRenderer &renderer, const FrameRenderPlan &plan,
                const SharedFrameRenderResources &resources) {
    return renderer.composite(plan, resources);
}

GpuImage destinationImage(D3D11ImagePipeline &gpu, const GpuImage &rendered, QSizeF canvasSize,
                          QSize destination) {
    const double scaleX = destination.width() / std::max(canvasSize.width(), 2.0);
    const double scaleY = destination.height() / std::max(canvasSize.height(), 2.0);
    // Presentation samples the canvas bilinearly into the drawable. A large
    // reduction is pre-filtered first (CILanczosScaleTransform) so text and
    // window chrome never alias.
    if (!(scaleX < 1 && scaleY < 1))
        return rendered;
    const double sigma = .5 * std::max(1 / scaleX, 1 / scaleY) - .5;
    return sigma > .35 ? gpu.blur(rendered, sigma, true) : rendered;
}
} // namespace SharedPreviewFramePipeline
} // namespace dogsc
