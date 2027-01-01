// Ports DogSCApp/EditorCanvasOverlayInteraction.swift,
// EditorCanvasInteractionSupport.swift and EditorCanvasOverlayQuickControls.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "EditorCanvasInteractionController.h"
#include "EditorWindowController.h"
#include "core/CameraMotion.h"
#include "core/ScreenMotion.h"
#include "core/StickerTransition.h"
#include "core/Zoom.h"
#include <algorithm>
#include <cmath>

namespace dogsc {
namespace {

constexpr double kSnapPixels = 8.0;
constexpr double kPi = 3.14159265358979323846;

struct LinearFocusPlane {
    NormalizedCrop crop;
    CompositionRect plane;
    double shortEdge = 1.0;
    std::optional<ProjectedScreenPointMapper> mapper;

    static LinearFocusPlane make(const FrameScreenScene &screen, double sourceAspect) {
        LinearFocusPlane out;
        out.crop = screen.sourceCrop.clamped();
        const double w = out.crop.width * std::max(sourceAspect, 0.01);
        const double h = out.crop.height;
        const auto &base = screen.baseRect;
        const auto &fin = screen.finalRect;
        const double scale =
            std::min(base.width / std::max(w, 0.001), base.height / std::max(h, 0.001)) *
            fin.width / std::max(base.width, 0.001);
        out.plane = {fin.x + (fin.width - w * scale) * 0.5,
                     fin.y + (fin.height - h * scale) * 0.5, w * scale, h * scale};
        out.shortEdge = std::min(out.plane.width, out.plane.height);
        out.mapper = screen.projectedQuad.projector(screen.projectionRect());
        return out;
    }

    CompositionPoint centerPoint(const FocusEffect &eff) const {
        return {plane.x + (eff.center.x - crop.x) / std::max(crop.width, 1e-6) * plane.width,
                plane.y + (eff.center.y - crop.y) / std::max(crop.height, 1e-6) * plane.height};
    }

    CompositionPoint projectPoint(CompositionPoint p) const {
        if (mapper) {
            if (const auto res = mapper->project(p))
                return *res;
        }
        return p;
    }

    double projectedAngleDegrees(CompositionPoint p, CompositionPoint dir) const {
        const auto a = projectPoint(p);
        const auto b = projectPoint({p.x + dir.x * 2.0, p.y + dir.y * 2.0});
        return std::atan2(b.y - a.y, b.x - a.x) * 180.0 / kPi;
    }

    QVariantMap clippedLineMap(CompositionPoint pt, CompositionPoint tangent) const {
        double lower = -1e12, upper = 1e12;
        auto clipAxis = [&](double pos, double dir, double lo, double hi) -> bool {
            if (std::abs(dir) < 1e-5)
                return pos >= lo && pos <= hi;
            const double a = (lo - pos) / dir;
            const double b = (hi - pos) / dir;
            lower = std::max(lower, std::min(a, b));
            upper = std::min(upper, std::max(a, b));
            return true;
        };
        if (!clipAxis(pt.x, tangent.x, plane.x, plane.maxX()) ||
            !clipAxis(pt.y, tangent.y, plane.y, plane.maxY()) || lower > upper) {
            return {{QStringLiteral("valid"), false}};
        }
        const auto p0 = projectPoint({pt.x + tangent.x * lower, pt.y + tangent.y * lower});
        const auto p1 = projectPoint({pt.x + tangent.x * upper, pt.y + tangent.y * upper});
        return QVariantMap{
            {QStringLiteral("valid"), true},
            {QStringLiteral("x1"), p0.x},
            {QStringLiteral("y1"), p0.y},
            {QStringLiteral("x2"), p1.x},
            {QStringLiteral("y2"), p1.y},
        };
    }

    QVariantList clippedBandPolygon(CompositionPoint center, CompositionPoint normal,
                                    double radius) const {
        if (!mapper || plane.width <= 0.0 || plane.height <= 0.0)
            return {};
        QVector<CompositionPoint> verts = {
            {plane.x, plane.y},
            {plane.maxX(), plane.y},
            {plane.maxX(), plane.maxY()},
            {plane.x, plane.maxY()},
        };
        for (double side : {-1.0, 1.0}) {
            auto dist = [&](CompositionPoint p) {
                return ((p.x - center.x) * normal.x + (p.y - center.y) * normal.y) * side - radius;
            };
            if (verts.isEmpty())
                return {};
            QVector<CompositionPoint> clipped;
            CompositionPoint prev = verts.last();
            double prevDist = dist(prev);
            for (const auto &curr : verts) {
                const double currDist = dist(curr);
                if ((prevDist <= 0.0) != (currDist <= 0.0)) {
                    const double frac = prevDist / (prevDist - currDist);
                    clipped.push_back({prev.x + (curr.x - prev.x) * frac,
                                       prev.y + (curr.y - prev.y) * frac});
                }
                if (currDist <= 0.0)
                    clipped.push_back(curr);
                prev = curr;
                prevDist = currDist;
            }
            verts = std::move(clipped);
        }
        if (verts.size() < 3)
            return {};
        QVariantList out;
        out.reserve(verts.size());
        for (const auto &v : verts) {
            const auto p = projectPoint(v);
            out.append(QVariantMap{{QStringLiteral("x"), p.x}, {QStringLiteral("y"), p.y}});
        }
        return out;
    }
};

QString stickerAnimId(StickerAnimationPreset p) {
    switch (p) {
    case StickerAnimationPreset::none: return QStringLiteral("none");
    case StickerAnimationPreset::fade: return QStringLiteral("fade");
    case StickerAnimationPreset::pop: return QStringLiteral("pop");
    case StickerAnimationPreset::slideLeft: return QStringLiteral("slideLeft");
    case StickerAnimationPreset::slideRight: return QStringLiteral("slideRight");
    case StickerAnimationPreset::slideUp: return QStringLiteral("slideUp");
    case StickerAnimationPreset::slideDown: return QStringLiteral("slideDown");
    case StickerAnimationPreset::slideTopLeft: return QStringLiteral("slideTopLeft");
    case StickerAnimationPreset::slideTopRight: return QStringLiteral("slideTopRight");
    case StickerAnimationPreset::slideBottomLeft: return QStringLiteral("slideBottomLeft");
    case StickerAnimationPreset::slideBottomRight: return QStringLiteral("slideBottomRight");
    }
    return QStringLiteral("pop");
}

std::optional<ProjectedScreenQuad> mosaicQuadForClip(const MosaicClip &clip,
                                                     const FrameScreenScene &screen) {
    const auto crop = screen.sourceCrop.clamped();
    const auto src = clip.sourceRect.clamped();
    const double vx0 = std::max(src.x, crop.x);
    const double vy0 = std::max(src.y, crop.y);
    const double vx1 = std::min(src.x + src.width, crop.x + crop.width);
    const double vy1 = std::min(src.y + src.height, crop.y + crop.height);
    if (vx1 <= vx0 || vy1 <= vy0)
        return std::nullopt;
    const double lx0 = (vx0 - crop.x) / crop.width;
    const double ly0 = (vy0 - crop.y) / crop.height;
    const double lx1 = (vx1 - crop.x) / crop.width;
    const double ly1 = (vy1 - crop.y) / crop.height;
    const auto &c = screen.finalRect;
    const CompositionPoint authored[4] = {
        {c.x + c.width * lx0, c.y + c.height * ly0},
        {c.x + c.width * lx1, c.y + c.height * ly0},
        {c.x + c.width * lx1, c.y + c.height * ly1},
        {c.x + c.width * lx0, c.y + c.height * ly1},
    };
    const auto projRect = screen.projectionRect();
    CompositionPoint proj[4];
    for (int i = 0; i < 4; ++i) {
        const auto p = screen.projectedQuad.project(authored[i], projRect);
        if (!p)
            return std::nullopt;
        proj[i] = *p;
    }
    return ProjectedScreenQuad{proj[0], proj[1], proj[2], proj[3]};
}

} // namespace

namespace CanvasDirectMath {

double normalizedSnapThreshold(double axisTravel, double minLimit, double maxLimit) {
    if (!std::isfinite(axisTravel) || axisTravel <= 1.0)
        return maxLimit;
    return std::clamp(kSnapPixels / axisTravel, minLimit, maxLimit);
}

CanvasSnapResult snapNormalizedCenter(CompositionPoint proposed, QSizeF normalizedSize,
                                      QSizeF canvasSize) {
    const double halfW = normalizedSize.width() * 0.5;
    const double halfH = normalizedSize.height() * 0.5;
    auto snapAxis = [](double v, double half, double thresh) -> std::pair<double, std::optional<double>> {
        const std::pair<double, double> cands[3] = {{0.5, 0.5}, {half, 0.0}, {1.0 - half, 1.0}};
        for (const auto &[target, guide] : cands) {
            if (std::abs(v - target) <= thresh)
                return {target, guide};
        }
        return {std::clamp(v, std::min(half, 0.5), std::max(1.0 - half, 0.5)), std::nullopt};
    };
    const auto [x, gx] = snapAxis(proposed.x, halfW, normalizedSnapThreshold(canvasSize.width()));
    const auto [y, gy] = snapAxis(proposed.y, halfH, normalizedSnapThreshold(canvasSize.height()));
    return {{x, y}, gx, gy};
}

static CanvasAlignmentAxis alignAxis(double value, double extent, double cross, double crossExtent,
                                     const QVector<QRectF> &peers, bool vertical, double length,
                                     bool enabled) {
    const double half = extent * 0.5;
    const double lower = std::max(0.0, std::min(half, 1.0 - half));
    const double upper = 1.0 - lower;
    CanvasAlignmentAxis result{std::clamp(value, lower, upper), std::nullopt, std::nullopt};
    if (!enabled)
        return result;
    double distance = normalizedSnapThreshold(length);
    auto consider = [&](double target, std::optional<double> guide,
                        std::optional<CanvasAlignmentGaps> gaps = std::nullopt) {
        const double delta = std::abs(target - value);
        if (target < lower - 1e-8 || target > upper + 1e-8 || delta > distance)
            return;
        result = CanvasAlignmentAxis{target, guide, gaps};
        distance = delta - 1e-8;
    };
    consider(0.5, 0.5);
    consider(half, 0.0);
    consider(1.0 - half, 1.0);
    // Peer alignment uses a tighter capture radius than the artboard.
    distance = std::min(distance, 5.0 / std::max(length, 1.0));
    std::optional<double> before, after;
    for (const QRectF &rect : peers) {
        const double lo = vertical ? rect.top() : rect.left();
        const double hi = vertical ? rect.bottom() : rect.right();
        const double mid = (lo + hi) * 0.5;
        consider(mid, mid);
        consider(lo + half, lo);
        consider(hi - half, hi);
        const double crossMin = vertical ? rect.left() : rect.top();
        const double crossMax = vertical ? rect.right() : rect.bottom();
        if (crossMax > cross - crossExtent * 0.5 && crossMin < cross + crossExtent * 0.5) {
            if (hi <= value)
                before = before ? std::max(*before, hi) : hi;
            if (lo >= value)
                after = after ? std::min(*after, lo) : lo;
        }
    }
    if (before && after && (*after - *before) > extent) {
        const double mid = (*before + *after) * 0.5;
        const CanvasAlignmentGaps gaps{*before, mid - half, mid + half, *after};
        if (std::abs(result.position - mid) < 1e-8) {
            result.gaps = gaps;
        } else {
            consider(mid, std::nullopt, gaps);
        }
    }
    return result;
}

CanvasOverlayAlignmentResult alignOverlayCenter(CompositionPoint proposed, QSizeF normalizedSize,
                                                const QVector<QRectF> &peers, QSizeF canvasSize,
                                                bool enabled) {
    const double w = std::max(normalizedSize.width(), 0.0);
    const double h = std::max(normalizedSize.height(), 0.0);
    const auto hx = alignAxis(proposed.x, w, proposed.y, h, peers, false, canvasSize.width(), enabled);
    const auto vy = alignAxis(proposed.y, h, proposed.x, w, peers, true, canvasSize.height(), enabled);
    return {{hx.position, vy.position}, hx, vy};
}

MosaicSnapResult snapMosaicRect(NormalizedOverlayRect proposed, double thresholdX,
                                double thresholdY) {
    auto rect = proposed.clamped();
    std::optional<double> gx, gy;
    const double cx = rect.x + rect.width * 0.5;
    if (std::abs(cx - 0.5) <= thresholdX) {
        rect.x += 0.5 - cx;
        gx = 0.5;
    } else if (std::abs(rect.x) <= thresholdX) {
        rect.x = 0.0;
        gx = 0.0;
    } else if (std::abs(rect.x + rect.width - 1.0) <= thresholdX) {
        rect.x = 1.0 - rect.width;
        gx = 1.0;
    }
    const double cy = rect.y + rect.height * 0.5;
    if (std::abs(cy - 0.5) <= thresholdY) {
        rect.y += 0.5 - cy;
        gy = 0.5;
    } else if (std::abs(rect.y) <= thresholdY) {
        rect.y = 0.0;
        gy = 0.0;
    } else if (std::abs(rect.y + rect.height - 1.0) <= thresholdY) {
        rect.y = 1.0 - rect.height;
        gy = 1.0;
    }
    return {rect.clamped(), gx, gy};
}

MosaicSnapResult snapMosaicResize(NormalizedOverlayRect proposed, const QString &corner,
                                  double thresholdX, double thresholdY) {
    double left = proposed.x;
    double top = proposed.y;
    double right = proposed.x + proposed.width;
    double bottom = proposed.y + proposed.height;
    std::optional<double> gx, gy;
    const bool isLeft = (corner == QLatin1String("topLeft") || corner == QLatin1String("bottomLeft"));
    const bool isTop = (corner == QLatin1String("topLeft") || corner == QLatin1String("topRight"));
    const double xEdge = isLeft ? left : right;
    const double yEdge = isTop ? top : bottom;
    for (double anchor : {0.0, 0.5, 1.0}) {
        if (std::abs(xEdge - anchor) <= thresholdX) {
            if (isLeft) left = anchor; else right = anchor;
            gx = anchor;
            break;
        }
    }
    for (double anchor : {0.0, 0.5, 1.0}) {
        if (std::abs(yEdge - anchor) <= thresholdY) {
            if (isTop) top = anchor; else bottom = anchor;
            gy = anchor;
            break;
        }
    }
    if (right - left < 0.02) {
        if (isLeft) left = right - 0.02; else right = left + 0.02;
    }
    if (bottom - top < 0.02) {
        if (isTop) top = bottom - 0.02; else bottom = top + 0.02;
    }
    return {NormalizedOverlayRect{left, top, right - left, bottom - top}.clamped(), gx, gy};
}

double snapStickerRotationDegrees(double proposedDegrees) {
    double norm = std::fmod(proposedDegrees, 360.0);
    if (norm > 180.0) norm -= 360.0;
    if (norm < -180.0) norm += 360.0;
    constexpr double kAnchors[] = {-180.0, -90.0, 0.0, 90.0, 180.0};
    double best = norm;
    double bestDist = 4.0;
    for (double a : kAnchors) {
        const double d = std::abs(norm - a);
        if (d <= 3.0 && d < bestDist) {
            bestDist = d;
            best = a;
        }
    }
    return best;
}

CompositionPoint mosaicSourceDelta(double dx, double dy, const FrameScreenScene &screen) {
    const auto &q = screen.projectedQuad;
    const double ux = q.topRight.x - q.topLeft.x;
    const double uy = q.topRight.y - q.topLeft.y;
    const double vx = q.bottomLeft.x - q.topLeft.x;
    const double vy = q.bottomLeft.y - q.topLeft.y;
    const double det = ux * vy - uy * vx;
    if (std::abs(det) <= 1e-4)
        return {0.0, 0.0};
    const double lx = (dx * vy - dy * vx) / det;
    const double ly = (dy * ux - dx * uy) / det;
    const auto crop = screen.sourceCrop.clamped();
    return {lx * crop.width, ly * crop.height};
}

} // namespace CanvasDirectMath

EditorCanvasInteractionController::EditorCanvasInteractionController(EditorWindowController *owner,
                                                                     QObject *parent)
    : QObject(parent), m_owner(owner) {}

EditorCanvasInteractionController::~EditorCanvasInteractionController() {
    unbind();
}

void EditorCanvasInteractionController::bind(EditorStore *store, EditorMediaSession *media,
                                             EditorPlaybackController *playback) {
    unbind();
    m_store = store;
    m_media = media;
    m_playback = playback;
    if (m_store) {
        connect(m_store, &EditorStore::previewChanged, this,
                &EditorCanvasInteractionController::refreshScene);
        connect(m_store, &EditorStore::committed, this,
                &EditorCanvasInteractionController::refreshScene);
        connect(m_store, &EditorStore::selectionChanged, this,
                &EditorCanvasInteractionController::refreshScene);
    }
    if (m_media) {
        connect(m_media, &EditorMediaSession::stateChanged, this,
                &EditorCanvasInteractionController::refreshScene);
    }
    if (m_playback) {
        connect(m_playback, &EditorPlaybackController::timelineChanged, this,
                &EditorCanvasInteractionController::onPlaybackTimelineChanged);
    }
    m_wasPlaying = m_playback && m_playback->isPlaying();
    refreshScene();
}

void EditorCanvasInteractionController::unbind() {
    clearDragState();
    if (m_store) disconnect(m_store, nullptr, this, nullptr);
    if (m_media) disconnect(m_media, nullptr, this, nullptr);
    if (m_playback) disconnect(m_playback, nullptr, this, nullptr);
    m_store = nullptr;
    m_media = nullptr;
    m_playback = nullptr;
    m_trackCache.reset();
    m_wasPlaying = false;
    m_scene.reset();
    m_screenTarget.clear();
    m_cameraTarget.clear();
    m_mosaicTargets.clear();
    m_stickerTargets.clear();
    m_videoOverlayTargets.clear();
    m_animationTargets.clear();
    m_linearFocusTarget.clear();
    m_quickBar.clear();
    emit overlayChanged();
}

void EditorCanvasInteractionController::onPlaybackTimelineChanged(
    const EditorPlaybackTimelineSnapshot &snapshot) {
    if (snapshot.isPlaying && m_activeDragKind == ActiveDragKind::none) {
        m_wasPlaying = true;
        return;
    }
    m_wasPlaying = false;
    refreshScene();
}

void EditorCanvasInteractionController::updateViewportSize(QSizeF canvasPointSize) {
    if (canvasPointSize.width() <= 1.0 || canvasPointSize.height() <= 1.0)
        return;
    if (std::abs(canvasPointSize.width() - m_canvasSize.width()) < 0.5 &&
        std::abs(canvasPointSize.height() - m_canvasSize.height()) < 0.5)
        return;
    m_canvasSize = canvasPointSize;
    refreshScene();
}

void EditorCanvasInteractionController::updateStickerSizes(const QHash<QString, QImage> &images) {
    m_stickerImageSizes.clear();
    for (auto it = images.cbegin(); it != images.cend(); ++it) {
        if (!it.value().isNull())
            m_stickerImageSizes.insert(it.key(), it.value().size());
    }
    refreshScene();
}

void EditorCanvasInteractionController::setSnapGuides(std::optional<double> gx,
                                                      std::optional<double> gy,
                                                      QVariantList spacing) {
    if (m_snapGuideX == gx && m_snapGuideY == gy && m_spacingGuides == spacing)
        return;
    m_snapGuideX = gx;
    m_snapGuideY = gy;
    m_spacingGuides = std::move(spacing);
    emit snapChanged();
}

QVector<QRectF> EditorCanvasInteractionController::collectAlignmentPeers(
    const QString &excludeKind, const QString &excludeId) const {
    QVector<QRectF> peers;
    const double cw = std::max(m_canvasSize.width(), 1.0);
    const double ch = std::max(m_canvasSize.height(), 1.0);
    if (excludeKind != QLatin1String("camera") &&
        m_cameraTarget.value(QStringLiteral("visible")).toBool()) {
        const double x = m_cameraTarget.value(QStringLiteral("x")).toDouble() / cw;
        const double y = m_cameraTarget.value(QStringLiteral("y")).toDouble() / ch;
        const double w = m_cameraTarget.value(QStringLiteral("width")).toDouble() / cw;
        const double h = m_cameraTarget.value(QStringLiteral("height")).toDouble() / ch;
        if (w > 0.0 && h > 0.0)
            peers.push_back(QRectF(x, y, w, h));
    }
    auto addCenteredList = [&](const QVariantList &list, const QString &kind) {
        for (const QVariant &v : list) {
            const QVariantMap m = v.toMap();
            const QString id = m.value(QStringLiteral("id")).toString();
            if (kind == excludeKind && id == excludeId)
                continue;
            const double cx = m.value(QStringLiteral("cx")).toDouble() / cw;
            const double cy = m.value(QStringLiteral("cy")).toDouble() / ch;
            const double w = m.value(QStringLiteral("width")).toDouble() / cw;
            const double h = m.value(QStringLiteral("height")).toDouble() / ch;
            if (w > 0.0 && h > 0.0)
                peers.push_back(QRectF(cx - w * 0.5, cy - h * 0.5, w, h));
        }
    };
    addCenteredList(m_stickerTargets, QStringLiteral("sticker"));
    addCenteredList(m_videoOverlayTargets, QStringLiteral("videoClip"));
    addCenteredList(m_animationTargets, QStringLiteral("animation"));
    return peers;
}

QVariantList EditorCanvasInteractionController::buildSpacingGuides(
    const CanvasOverlayAlignmentResult &aligned) const {
    QVariantList out;
    auto appendGap = [&](const QString &orientation, double axisNorm, double startNorm,
                         double endNorm, double canvasLen) {
        if (endNorm - startNorm <= 1e-4)
            return;
        const int px = int(std::lround((endNorm - startNorm) * canvasLen));
        out.append(QVariantMap{
            {QStringLiteral("orientation"), orientation},
            {QStringLiteral("axisNorm"), axisNorm},
            {QStringLiteral("startNorm"), startNorm},
            {QStringLiteral("endNorm"), endNorm},
            {QStringLiteral("label"), QStringLiteral("%1 px").arg(px)},
        });
    };
    if (aligned.x.gaps) {
        appendGap(QStringLiteral("horizontal"), aligned.y.position, aligned.x.gaps->beforeStart,
                  aligned.x.gaps->beforeEnd, m_canvasSize.width());
        appendGap(QStringLiteral("horizontal"), aligned.y.position, aligned.x.gaps->afterStart,
                  aligned.x.gaps->afterEnd, m_canvasSize.width());
    }
    if (aligned.y.gaps) {
        appendGap(QStringLiteral("vertical"), aligned.x.position, aligned.y.gaps->beforeStart,
                  aligned.y.gaps->beforeEnd, m_canvasSize.height());
        appendGap(QStringLiteral("vertical"), aligned.x.position, aligned.y.gaps->afterStart,
                  aligned.y.gaps->afterEnd, m_canvasSize.height());
    }
    return out;
}

void EditorCanvasInteractionController::clearDragState() {
    m_activeScope = {};
    m_posOrigin.reset();
    m_scalarOrigin.reset();
    m_activeOverlayId.clear();
    m_activeCorner.clear();
    m_mosaicOrigin.reset();
    m_linearFocusClipId.clear();
    m_linearFocusRole.clear();
    m_linearFocusOrigin.reset();
    m_alignmentPeers.clear();
    m_activeDragKind = ActiveDragKind::none;
    setSnapGuides(std::nullopt, std::nullopt, {});
}

void EditorCanvasInteractionController::refreshScene() {
    if (!m_store || !m_owner || m_owner->isCropping()) {
        m_scene.reset();
        m_screenTarget = {{QStringLiteral("visible"), false}};
        m_cameraTarget = {{QStringLiteral("visible"), false}};
        m_mosaicTargets.clear();
        m_stickerTargets.clear();
        m_videoOverlayTargets.clear();
        m_animationTargets.clear();
        m_linearFocusTarget = {{QStringLiteral("visible"), false}};
        m_focusPuckTarget = {{QStringLiteral("visible"), false}};
        if (m_cameraFramingMode) {
            m_cameraFramingMode = false;
            emit cameraFramingModeChanged();
        }
        m_dragReadout = {{QStringLiteral("visible"), false}};
        m_quickBar = {{QStringLiteral("kind"), QStringLiteral("")}};
        emit overlayChanged();
        return;
    }

    const QVariantMap prevScreen = m_screenTarget;
    const QVariantMap prevCamera = m_cameraTarget;
    const QVariantList prevMosaics = m_mosaicTargets;
    const QVariantList prevStickers = m_stickerTargets;
    const QVariantList prevVideos = m_videoOverlayTargets;
    const QVariantList prevAnimations = m_animationTargets;
    const QVariantMap prevLinearFocus = m_linearFocusTarget;
    const QVariantMap prevFocusPuck = m_focusPuckTarget;
    const QVariantMap prevReadout = m_dragReadout;
    const QVariantMap prevQuickBar = m_quickBar;

    const auto &project = m_store->previewProject();
    const double t = m_playback ? m_playback->outputTime() : 0.0;
    const double dur = m_media ? m_media->outputDuration() : 0.0;

    if (!m_trackCache)
        m_trackCache = std::make_unique<EditorCanvasPlaybackTrackCache>(project);
    const auto tracks = m_trackCache->tracks(project, dur);

    FrameSceneRequest req;
    req.time = t;
    if (dur > 0.0) req.outputDuration = dur;
    req.canvasSize = m_canvasSize;
    req.sourceAspectRatio = m_owner->sourceAspectRatio();
    if (m_media && m_media->cameraDisplaySize())
        req.cameraSourceSize = m_media->cameraDisplaySize();
    req.zoomTrack = &tracks->zoom;
    req.screenMotionTrack = &tracks->screenMotion;
    req.cameraMotionTrack = &tracks->cameraMotion;
    req.stickerTrack = &tracks->stickers;
    req.mosaicTrack = &tracks->mosaics;
    req.videoOverlayTrack = &tracks->videoOverlays;
    req.animationTrack = &tracks->animations;
    req.subtitleTrack = &tracks->subtitles;

    m_scene = evaluateFrameScene(project, req);
    const auto &scene = *m_scene;
    const auto sel = m_store->selection();

    // Screen target
    const auto sBounds = scene.screen.projectedQuad.bounds();
    const bool screenSel = sel && (sel->kind == EditorSelection::Kind::screen ||
                                   sel->kind == EditorSelection::Kind::screenMotion);
    m_screenTarget = QVariantMap{
        {QStringLiteral("visible"), true},
        {QStringLiteral("x"), sBounds.x},
        {QStringLiteral("y"), sBounds.y},
        {QStringLiteral("width"), sBounds.width},
        {QStringLiteral("height"), sBounds.height},
        {QStringLiteral("selected"), screenSel},
    };

    // Camera target
    if (scene.camera && m_owner->cameraAvailable() && scene.camera->opacity > 0.01) {
        const auto &cr = scene.camera->rect;
        const bool camSel = sel && (sel->kind == EditorSelection::Kind::camera ||
                                    sel->kind == EditorSelection::Kind::cameraMotion);
        if (m_cameraFramingMode && !camSel) {
            m_cameraFramingMode = false;
            emit cameraFramingModeChanged();
        }
        m_cameraTarget = QVariantMap{
            {QStringLiteral("visible"), true},
            {QStringLiteral("x"), cr.x},
            {QStringLiteral("y"), cr.y},
            {QStringLiteral("width"), cr.width},
            {QStringLiteral("height"), cr.height},
            {QStringLiteral("cornerRadius"), scene.camera->cornerRadius},
            {QStringLiteral("selected"), camSel},
            {QStringLiteral("framingMode"), m_cameraFramingMode},
            {QStringLiteral("contentScale"), project.camera.contentScale},
        };
    } else {
        if (m_cameraFramingMode) {
            m_cameraFramingMode = false;
            emit cameraFramingModeChanged();
        }
        m_cameraTarget = {{QStringLiteral("visible"), false}};
    }

    // Mosaic targets
    m_mosaicTargets.clear();
    m_quickBar = {{QStringLiteral("kind"), QStringLiteral("")}};
    for (const auto &clip : project.timeline.mosaicClips) {
        if (!clip.timing.contains(t))
            continue;
        const auto quad = mosaicQuadForClip(clip, scene.screen);
        if (!quad)
            continue;
        const auto b = quad->bounds();
        const bool isSel = sel && sel->kind == EditorSelection::Kind::mosaic && sel->id == clip.id;
        m_mosaicTargets.append(QVariantMap{
            {QStringLiteral("id"), clip.id},
            {QStringLiteral("style"),
             clip.style == MosaicEffectStyle::spotlight ? QStringLiteral("spotlight")
                                                        : QStringLiteral("blur")},
            {QStringLiteral("x"), b.x},
            {QStringLiteral("y"), b.y},
            {QStringLiteral("width"), b.width},
            {QStringLiteral("height"), b.height},
            {QStringLiteral("selected"), isSel},
        });
        if (isSel) {
            m_quickBar = QVariantMap{
                {QStringLiteral("kind"), QStringLiteral("mosaic")},
                {QStringLiteral("id"), clip.id},
                {QStringLiteral("anchorX"), b.x + b.width * 0.5},
                {QStringLiteral("anchorTop"), b.y},
                {QStringLiteral("anchorBottom"), b.y + b.height},
                {QStringLiteral("style"),
                 clip.style == MosaicEffectStyle::spotlight ? QStringLiteral("spotlight")
                                                            : QStringLiteral("blur")},
                {QStringLiteral("intensity"), clip.intensity},
                {QStringLiteral("spotlightDimming"), clip.spotlightDimming},
                {QStringLiteral("cornerRadius"), clip.cornerRadius},
            };
        }
    }

    // Sticker targets (include active scene stickers plus any authored sticker
    // spanning the playhead whose entrance opacity is currently 0 so newly
    // inserted stickers can be grabbed immediately at their start frame).
    m_stickerTargets.clear();
    QSet<QString> emittedStickerIds;
    auto emitStickerTarget = [&](const QString &id, const QString &relPath, CompositionPoint pos,
                                 CompositionPoint off, double widthFrac, double scale, double deg,
                                 qint64 layerIdx, const StickerClip *authored) {
        const double w = m_canvasSize.width() * widthFrac * std::max(scale, 0.05);
        const QSizeF imgSize = m_stickerImageSizes.value(relPath, QSizeF(1, 1));
        const double h = w * std::max(imgSize.height(), 1.0) / std::max(imgSize.width(), 1.0);
        const double cx = m_canvasSize.width() * (pos.x + off.x);
        const double cy = m_canvasSize.height() * (pos.y + off.y);
        const bool isSel = sel && sel->kind == EditorSelection::Kind::sticker && sel->id == id;
        emittedStickerIds.insert(id);
        m_stickerTargets.append(QVariantMap{
            {QStringLiteral("id"), id},
            {QStringLiteral("cx"), cx},
            {QStringLiteral("cy"), cy},
            {QStringLiteral("width"), w},
            {QStringLiteral("height"), h},
            {QStringLiteral("rotationDegrees"), deg},
            {QStringLiteral("layerIndex"), int(layerIdx)},
            {QStringLiteral("selected"), isSel},
        });
        if (isSel) {
            m_quickBar = QVariantMap{
                {QStringLiteral("kind"), QStringLiteral("sticker")},
                {QStringLiteral("id"), id},
                {QStringLiteral("anchorX"), cx},
                {QStringLiteral("anchorTop"), cy - h * 0.5 - 28.0},
                {QStringLiteral("anchorBottom"), cy + h * 0.5},
                {QStringLiteral("animation"),
                 authored ? stickerAnimId(authored->animation) : QStringLiteral("pop")},
                {QStringLiteral("backdropBlur"), authored ? authored->backdropBlur : 20.0},
                {QStringLiteral("hidesScreen"), authored ? authored->hidesScreen : false},
            };
        }
    };
    for (const auto &st : scene.stickers) {
        const StickerClip *authored = nullptr;
        for (const auto &c : project.timeline.stickerClips) {
            if (c.id == st.id) {
                authored = &c;
                break;
            }
        }
        const double deg = st.rotationRadians * 180.0 / 3.14159265358979323846;
        emitStickerTarget(st.id, st.relativePath, st.position, st.offset, st.width, st.scale, deg,
                          st.layerIndex, authored);
    }
    for (const auto &c : project.timeline.stickerClips) {
        if (!emittedStickerIds.contains(c.id) && c.timing.contains(t)) {
            emitStickerTarget(c.id, c.relativePath, c.position, {0, 0}, c.width, 1.0,
                              c.rotationDegrees, c.layerIndex, &c);
        }
    }

    // PiP Video overlay targets (direct canvas move / corner-resize / rotate)
    m_videoOverlayTargets.clear();
    auto aspectForVideoPath = [&](const QString &path) -> double {
        for (const auto &a : project.timeline.mediaAssets) {
            if (a.relativePath == path && a.width > 0 && a.height > 0)
                return std::clamp(double(a.width) / double(a.height), 0.25, 4.0);
        }
        return 16.0 / 9.0;
    };
    for (const auto &vc : project.timeline.videoClips) {
        if (!vc.timing.contains(t))
            continue;
        const double w = m_canvasSize.width() * std::clamp(vc.width, 0.05, 1.5);
        const double h = w / aspectForVideoPath(vc.sourcePath);
        const double cx = m_canvasSize.width() * vc.position.x;
        const double cy = m_canvasSize.height() * vc.position.y;
        const bool isSel = sel && sel->kind == EditorSelection::Kind::videoClip && sel->id == vc.id;
        m_videoOverlayTargets.append(QVariantMap{
            {QStringLiteral("id"), vc.id},
            {QStringLiteral("cx"), cx},
            {QStringLiteral("cy"), cy},
            {QStringLiteral("width"), w},
            {QStringLiteral("height"), h},
            {QStringLiteral("rotationDegrees"), vc.rotationDegrees},
            {QStringLiteral("layerIndex"), int(vc.layerIndex)},
            {QStringLiteral("selected"), isSel},
        });
        if (isSel) {
            m_quickBar = QVariantMap{
                {QStringLiteral("kind"), QStringLiteral("videoClip")},
                {QStringLiteral("id"), vc.id},
                {QStringLiteral("anchorX"), cx},
                {QStringLiteral("anchorTop"), cy - h * 0.5 - 28.0},
                {QStringLiteral("anchorBottom"), cy + h * 0.5},
                {QStringLiteral("aboveCamera"), vc.aboveCamera},
            };
        }
    }

    // Motion Graphics AnimationClip targets (direct canvas move / corner-resize / rotate)
    m_animationTargets.clear();
    auto aspectRatioForAnimation = [](AnimationTemplate tmpl) -> double {
        switch (tmpl) {
        case AnimationTemplate::lowerThird: return 0.24;
        case AnimationTemplate::headline: return 0.30;
        case AnimationTemplate::calloutBadge: return 0.22;
        case AnimationTemplate::stepCounter: return 0.26;
        case AnimationTemplate::quoteCard: return 0.34;
        case AnimationTemplate::customHtml: return 0.34;
        }
        return 0.24;
    };
    for (const auto &ac : project.timeline.animationClips) {
        if (!ac.timing.contains(t))
            continue;
        const double w = std::clamp(m_canvasSize.width() * ac.width, 48.0, m_canvasSize.width() * 1.2);
        const double h = std::max(w * aspectRatioForAnimation(ac.templateKind), 28.0);
        const double cx = m_canvasSize.width() * ac.position.x;
        const double cy = m_canvasSize.height() * ac.position.y;
        const bool isSel = sel && sel->kind == EditorSelection::Kind::animation && sel->id == ac.id;
        m_animationTargets.append(QVariantMap{
            {QStringLiteral("id"), ac.id},
            {QStringLiteral("cx"), cx},
            {QStringLiteral("cy"), cy},
            {QStringLiteral("width"), w},
            {QStringLiteral("height"), h},
            {QStringLiteral("rotationDegrees"), ac.rotationDegrees},
            {QStringLiteral("layerIndex"), int(ac.layerIndex)},
            {QStringLiteral("selected"), isSel},
        });
        if (isSel) {
            m_quickBar = QVariantMap{
                {QStringLiteral("kind"), QStringLiteral("animation")},
                {QStringLiteral("id"), ac.id},
                {QStringLiteral("anchorX"), cx},
                {QStringLiteral("anchorTop"), cy - h * 0.5 - 28.0},
                {QStringLiteral("anchorBottom"), cy + h * 0.5},
                {QStringLiteral("aboveCamera"), ac.aboveCamera},
            };
        }
    }

    // Linear focus direct canvas overlay (EditorLinearFocusCanvasOverlay.swift)
    m_linearFocusTarget = {{QStringLiteral("visible"), false}};
    if (sel && sel->kind == EditorSelection::Kind::screenMotion) {
        for (const auto &clip : project.timeline.screenMotionClips) {
            if (clip.id == sel->id && clip.focusEffect &&
                clip.focusEffect->shape.value_or(FocusEffectShape::radial) ==
                    FocusEffectShape::linear) {
                const auto &eff = *clip.focusEffect;
                const auto lp = LinearFocusPlane::make(scene.screen, m_owner->sourceAspectRatio());
                if (lp.mapper && lp.plane.width > 1.0 && lp.plane.height > 1.0) {
                    const auto c = lp.centerPoint(eff);
                    const double rad = eff.angleDegrees.value_or(0.0) * kPi / 180.0;
                    const CompositionPoint tangent{std::cos(rad), std::sin(rad)};
                    const CompositionPoint normal{-tangent.y, tangent.x};
                    const double radius = eff.clearHalfWidth(lp.shortEdge);
                    const double feather = eff.featherWidth(lp.shortEdge);

                    auto clampHandle = [&](CompositionPoint pt) {
                        const auto p = lp.projectPoint(pt);
                        return CompositionPoint{
                            std::clamp(p.x, 18.0, std::max(m_canvasSize.width() - 18.0, 18.0)),
                            std::clamp(p.y, 18.0, std::max(m_canvasSize.height() - 18.0, 18.0)),
                        };
                    };
                    const CompositionPoint rotSrc{c.x + tangent.x * lp.shortEdge * 0.36,
                                                  c.y + tangent.y * lp.shortEdge * 0.36};
                    const auto centerHandle = clampHandle(c);
                    const auto rotHandle = clampHandle(rotSrc);
                    const CompositionPoint innerNegPt{c.x - normal.x * radius,
                                                      c.y - normal.y * radius};
                    const CompositionPoint innerPosPt{c.x + normal.x * radius,
                                                      c.y + normal.y * radius};
                    const CompositionPoint outerNegPt{c.x - normal.x * (radius + feather),
                                                      c.y - normal.y * (radius + feather)};
                    const CompositionPoint outerPosPt{c.x + normal.x * (radius + feather),
                                                      c.y + normal.y * (radius + feather)};

                    m_linearFocusTarget = QVariantMap{
                        {QStringLiteral("visible"), true},
                        {QStringLiteral("clipId"), clip.id},
                        {QStringLiteral("centerX"), centerHandle.x},
                        {QStringLiteral("centerY"), centerHandle.y},
                        {QStringLiteral("centerAngle"), lp.projectedAngleDegrees(c, tangent)},
                        {QStringLiteral("rotX"), rotHandle.x},
                        {QStringLiteral("rotY"), rotHandle.y},
                        {QStringLiteral("rotAngle"), lp.projectedAngleDegrees(rotSrc, tangent)},
                        {QStringLiteral("innerNeg"), lp.clippedLineMap(innerNegPt, tangent)},
                        {QStringLiteral("innerPos"), lp.clippedLineMap(innerPosPt, tangent)},
                        {QStringLiteral("outerNeg"), lp.clippedLineMap(outerNegPt, tangent)},
                        {QStringLiteral("outerPos"), lp.clippedLineMap(outerPosPt, tangent)},
                        {QStringLiteral("bandPolygon"), lp.clippedBandPolygon(c, normal, radius)},
                    };
                }
                break;
            }
        }
    }

    // 3D Screen Anchor & Zoom Focus Puck overlay
    m_focusPuckTarget = {{QStringLiteral("visible"), false}};
    auto projectSourcePoint = [&](CompositionPoint normPt) -> CompositionPoint {
        const auto &crop = scene.screen.sourceCrop;
        const double u = std::clamp((normPt.x - crop.x) / std::max(crop.width, 1e-6), 0.0, 1.0);
        const double v = std::clamp((normPt.y - crop.y) / std::max(crop.height, 1e-6), 0.0, 1.0);
        const auto &q = scene.screen.projectedQuad;
        const double topX = q.topLeft.x + (q.topRight.x - q.topLeft.x) * u;
        const double topY = q.topLeft.y + (q.topRight.y - q.topLeft.y) * u;
        const double botX = q.bottomLeft.x + (q.bottomRight.x - q.bottomLeft.x) * u;
        const double botY = q.bottomLeft.y + (q.bottomRight.y - q.bottomLeft.y) * u;
        return {
            std::clamp(topX + (botX - topX) * v, 14.0, std::max(m_canvasSize.width() - 14.0, 14.0)),
            std::clamp(topY + (botY - topY) * v, 14.0, std::max(m_canvasSize.height() - 14.0, 14.0)),
        };
    };
    if (sel && sel->kind == EditorSelection::Kind::screenMotion) {
        for (const auto &clip : project.timeline.screenMotionClips) {
            if (clip.id == sel->id) {
                const auto pt = projectSourcePoint(clip.target.position);
                m_focusPuckTarget = QVariantMap{
                    {QStringLiteral("visible"), true},
                    {QStringLiteral("kind"), QStringLiteral("screenMotion")},
                    {QStringLiteral("clipId"), clip.id},
                    {QStringLiteral("x"), pt.x},
                    {QStringLiteral("y"), pt.y},
                    {QStringLiteral("normX"), clip.target.position.x},
                    {QStringLiteral("normY"), clip.target.position.y},
                    {QStringLiteral("automatic"), clip.origin == ZoomOrigin::automatic},
                    {QStringLiteral("label"), QStringLiteral("3D 锚点")},
                };
                break;
            }
        }
    } else if (sel && sel->kind == EditorSelection::Kind::zoom) {
        for (const auto &clip : project.timeline.zoomClips) {
            if (clip.id == sel->id) {
                const auto pt = projectSourcePoint(clip.focus);
                m_focusPuckTarget = QVariantMap{
                    {QStringLiteral("visible"), true},
                    {QStringLiteral("kind"), QStringLiteral("zoom")},
                    {QStringLiteral("clipId"), clip.id},
                    {QStringLiteral("x"), pt.x},
                    {QStringLiteral("y"), pt.y},
                    {QStringLiteral("normX"), clip.focus.x},
                    {QStringLiteral("normY"), clip.focus.y},
                    {QStringLiteral("automatic"), clip.origin == ZoomOrigin::automatic},
                    {QStringLiteral("label"), QStringLiteral("缩放焦点")},
                };
                break;
            }
        }
    }

    // Live drag readout HUD pill (EditorCanvasDragFeedback.swift)
    m_dragReadout = {{QStringLiteral("visible"), false}};
    auto pct = [](double v) { return QStringLiteral("%1%").arg(int(std::lround(v * 100.0))); };
    auto setReadout = [&](const QString &title, const QString &value, double objY) {
        m_dragReadout = QVariantMap{
            {QStringLiteral("visible"), true},
            {QStringLiteral("title"), title},
            {QStringLiteral("value"), value},
            {QStringLiteral("objectY"), objY},
        };
    };
    switch (m_activeDragKind) {
    case ActiveDragKind::screenMove:
        if (const auto pos = m_activeScope.position(project))
            setReadout(QStringLiteral("屏幕位置"),
                       QStringLiteral("X %1 · Y %2").arg(pct(pos->x), pct(pos->y)), pos->y);
        break;
    case ActiveDragKind::cameraMove:
        if (const auto pos = m_activeScope.position(project))
            setReadout(QStringLiteral("摄像头位置"),
                       QStringLiteral("X %1 · Y %2").arg(pct(pos->x), pct(pos->y)), pos->y);
        break;
    case ActiveDragKind::cameraResize:
        if (const auto pos = m_activeScope.position(project);
            pos && m_activeScope.scale(project)) {
            setReadout(QStringLiteral("摄像头大小"), pct(*m_activeScope.scale(project)), pos->y);
        }
        break;
    case ActiveDragKind::cameraFramingPan:
        setReadout(QStringLiteral("蒙版取景"),
                   QStringLiteral("X %1 · Y %2 · %3%")
                       .arg(pct(project.camera.contentPosition.x),
                            pct(project.camera.contentPosition.y),
                            QString::number(int(std::lround(project.camera.contentScale * 100.0)))),
                   project.camera.position.y);
        break;
    case ActiveDragKind::focusPuckMove:
        if (m_focusPuckKind == QLatin1String("screenMotion")) {
            for (const auto &c : project.timeline.screenMotionClips) {
                if (c.id == m_activeOverlayId) {
                    setReadout(QStringLiteral("3D 锚点"),
                               QStringLiteral("X %1 · Y %2")
                                   .arg(pct(c.target.position.x), pct(c.target.position.y)),
                               c.target.position.y);
                    break;
                }
            }
        } else if (m_focusPuckKind == QLatin1String("zoom")) {
            for (const auto &c : project.timeline.zoomClips) {
                if (c.id == m_activeOverlayId) {
                    setReadout(QStringLiteral("缩放焦点"),
                               QStringLiteral("X %1 · Y %2").arg(pct(c.focus.x), pct(c.focus.y)),
                               c.focus.y);
                    break;
                }
            }
        }
        break;
    case ActiveDragKind::mosaicMove:
    case ActiveDragKind::mosaicResize:
        for (const auto &c : project.timeline.mosaicClips) {
            if (c.id == m_activeOverlayId) {
                const auto r = c.sourceRect.clamped();
                if (m_activeDragKind == ActiveDragKind::mosaicResize) {
                    setReadout(QStringLiteral("区域大小"),
                               QStringLiteral("W %1 · H %2").arg(pct(r.width), pct(r.height)),
                               r.y + r.height * 0.5);
                } else {
                    setReadout(QStringLiteral("区域位置"),
                               QStringLiteral("X %1 · Y %2")
                                   .arg(pct(r.x + r.width * 0.5), pct(r.y + r.height * 0.5)),
                               r.y + r.height * 0.5);
                }
                break;
            }
        }
        break;
    case ActiveDragKind::stickerMove:
    case ActiveDragKind::stickerResize:
    case ActiveDragKind::stickerRotate:
        for (const auto &c : project.timeline.stickerClips) {
            if (c.id == m_activeOverlayId) {
                if (m_activeDragKind == ActiveDragKind::stickerRotate) {
                    const double deg = c.rotationDegrees;
                    const bool snapped = std::abs(deg) < 0.001 || std::abs(deg - 90.0) < 0.001 ||
                                         std::abs(deg + 90.0) < 0.001 ||
                                         std::abs(deg - 180.0) < 0.001 ||
                                         std::abs(deg + 180.0) < 0.001;
                    setReadout(QStringLiteral("贴图旋转"),
                               snapped ? QStringLiteral("%1° · 已吸附").arg(int(std::lround(deg)))
                                       : QStringLiteral("%1°").arg(deg, 0, 'f', 1),
                               c.position.y);
                } else if (m_activeDragKind == ActiveDragKind::stickerResize) {
                    setReadout(QStringLiteral("贴图大小"),
                               QStringLiteral("W %1").arg(pct(c.width)), c.position.y);
                } else {
                    setReadout(QStringLiteral("贴图位置"),
                               QStringLiteral("X %1 · Y %2")
                                   .arg(pct(c.position.x), pct(c.position.y)),
                               c.position.y);
                }
                break;
            }
        }
        break;
    case ActiveDragKind::videoMove:
    case ActiveDragKind::videoResize:
    case ActiveDragKind::videoRotate:
        for (const auto &c : project.timeline.videoClips) {
            if (c.id == m_activeOverlayId) {
                if (m_activeDragKind == ActiveDragKind::videoRotate) {
                    const double deg = c.rotationDegrees;
                    const bool snapped = std::abs(deg) < 0.001 || std::abs(deg - 90.0) < 0.001 ||
                                         std::abs(deg + 90.0) < 0.001 ||
                                         std::abs(deg - 180.0) < 0.001 ||
                                         std::abs(deg + 180.0) < 0.001;
                    setReadout(QStringLiteral("画中画旋转"),
                               snapped ? QStringLiteral("%1° · 已吸附").arg(int(std::lround(deg)))
                                       : QStringLiteral("%1°").arg(deg, 0, 'f', 1),
                               c.position.y);
                } else if (m_activeDragKind == ActiveDragKind::videoResize) {
                    setReadout(QStringLiteral("画中画大小"),
                               QStringLiteral("W %1").arg(pct(c.width)), c.position.y);
                } else {
                    setReadout(QStringLiteral("画中画位置"),
                               QStringLiteral("X %1 · Y %2")
                                   .arg(pct(c.position.x), pct(c.position.y)),
                               c.position.y);
                }
                break;
            }
        }
        break;
    case ActiveDragKind::animationMove:
    case ActiveDragKind::animationResize:
    case ActiveDragKind::animationRotate:
        for (const auto &c : project.timeline.animationClips) {
            if (c.id == m_activeOverlayId) {
                if (m_activeDragKind == ActiveDragKind::animationRotate) {
                    const double deg = c.rotationDegrees;
                    const bool snapped = std::abs(deg) < 0.001 || std::abs(deg - 90.0) < 0.001 ||
                                         std::abs(deg + 90.0) < 0.001 ||
                                         std::abs(deg - 180.0) < 0.001 ||
                                         std::abs(deg + 180.0) < 0.001;
                    setReadout(QStringLiteral("动效旋转"),
                               snapped ? QStringLiteral("%1° · 已吸附").arg(int(std::lround(deg)))
                                       : QStringLiteral("%1°").arg(deg, 0, 'f', 1),
                               c.position.y);
                } else if (m_activeDragKind == ActiveDragKind::animationResize) {
                    setReadout(QStringLiteral("动效大小"),
                               QStringLiteral("W %1").arg(pct(c.width)), c.position.y);
                } else {
                    setReadout(QStringLiteral("动效位置"),
                               QStringLiteral("X %1 · Y %2")
                                   .arg(pct(c.position.x), pct(c.position.y)),
                               c.position.y);
                }
                break;
            }
        }
        break;
    case ActiveDragKind::none:
        break;
    }

    if (m_screenTarget != prevScreen || m_cameraTarget != prevCamera ||
        m_mosaicTargets != prevMosaics || m_stickerTargets != prevStickers ||
        m_videoOverlayTargets != prevVideos || m_animationTargets != prevAnimations ||
        m_linearFocusTarget != prevLinearFocus || m_focusPuckTarget != prevFocusPuck ||
        m_dragReadout != prevReadout || m_quickBar != prevQuickBar) {
        emit overlayChanged();
    }
}

EditorCanvasEditScope EditorCanvasInteractionController::activeScreenScope() const {
    if (!m_store)
        return {};
    const auto sel = m_store->selection();
    if (sel && sel->kind == EditorSelection::Kind::screenMotion)
        return EditorCanvasEditScope::fromSelection(sel);
    return EditorCanvasEditScope{EditorCanvasEditScope::Kind::screenBase, {}};
}

EditorCanvasEditScope EditorCanvasInteractionController::activeCameraScope() const {
    if (!m_store)
        return {};
    const auto sel = m_store->selection();
    if (sel && sel->kind == EditorSelection::Kind::cameraMotion)
        return EditorCanvasEditScope::fromSelection(sel);
    return EditorCanvasEditScope{EditorCanvasEditScope::Kind::cameraBase, {}};
}

// MARK: - Screen drag

void EditorCanvasInteractionController::selectScreen() {
    if (m_store)
        m_store->setSelection(EditorSelection{EditorSelection::Kind::screen});
}

void EditorCanvasInteractionController::beginScreenDrag() {
    if (!m_store)
        return;
    clearDragState();
    m_activeScope = activeScreenScope();
    m_posOrigin = m_activeScope.position(m_store->project());
    if (!m_posOrigin)
        return;
    m_activeDragKind = ActiveDragKind::screenMove;
    m_store->beginCanvasInteraction(m_activeScope, EditorCanvasInteractionOperation::move);
}

void EditorCanvasInteractionController::updateScreenDrag(double dx, double dy) {
    if (!m_store || !m_posOrigin)
        return;
    const CompositionPoint raw{m_posOrigin->x + dx / std::max(m_canvasSize.width(), 1.0),
                               m_posOrigin->y + dy / std::max(m_canvasSize.height(), 1.0)};
    const auto snapped = CanvasDirectMath::snapNormalizedCenter(raw, QSizeF(0, 0), m_canvasSize);
    setSnapGuides(snapped.guideX, snapped.guideY);
    m_store->updateCanvasPosition(snapped.point, m_activeScope);
}

void EditorCanvasInteractionController::endScreenDrag(bool commit) {
    if (!m_store || !m_posOrigin) {
        clearDragState();
        return;
    }
    const bool isMotion = m_activeScope.kind == EditorCanvasEditScope::Kind::screenMotion;
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(isMotion ? QStringLiteral("调整屏幕 3D 位置")
                                                : QStringLiteral("移动屏幕素材"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

// MARK: - Camera drag & resize

void EditorCanvasInteractionController::selectCamera() {
    if (!m_store)
        return;
    if (const auto sel = m_store->selection(); sel && sel->kind == EditorSelection::Kind::camera)
        return;
    m_store->setSelection(EditorSelection{EditorSelection::Kind::camera});
}

void EditorCanvasInteractionController::beginCameraDrag() {
    if (!m_store)
        return;
    clearDragState();
    m_activeScope = activeCameraScope();
    m_posOrigin = m_activeScope.position(m_store->project());
    if (!m_posOrigin)
        return;
    m_dragNormalizedSize = QSizeF(
        m_cameraTarget.value(QStringLiteral("width")).toDouble() / std::max(m_canvasSize.width(), 1.0),
        m_cameraTarget.value(QStringLiteral("height")).toDouble() / std::max(m_canvasSize.height(), 1.0));
    m_alignmentPeers = collectAlignmentPeers(QStringLiteral("camera"), {});
    m_activeDragKind = ActiveDragKind::cameraMove;
    m_store->beginCanvasInteraction(m_activeScope, EditorCanvasInteractionOperation::move);
}

void EditorCanvasInteractionController::updateCameraDrag(double dx, double dy) {
    if (!m_store || !m_posOrigin)
        return;
    const CompositionPoint raw{m_posOrigin->x + dx / std::max(m_canvasSize.width(), 1.0),
                               m_posOrigin->y + dy / std::max(m_canvasSize.height(), 1.0)};
    const auto aligned = CanvasDirectMath::alignOverlayCenter(raw, m_dragNormalizedSize,
                                                              m_alignmentPeers, m_canvasSize, true);
    setSnapGuides(aligned.x.guide, aligned.y.guide, buildSpacingGuides(aligned));
    m_store->updateCanvasPosition(aligned.point, m_activeScope);
}

void EditorCanvasInteractionController::endCameraDrag(bool commit) {
    if (!m_store || !m_posOrigin) {
        clearDragState();
        return;
    }
    const bool isMotion = m_activeScope.kind == EditorCanvasEditScope::Kind::cameraMotion;
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(isMotion ? QStringLiteral("调整摄像运动位置")
                                                : QStringLiteral("移动摄像头"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

void EditorCanvasInteractionController::beginCameraResize() {
    if (!m_store)
        return;
    clearDragState();
    m_activeScope = activeCameraScope();
    m_scalarOrigin = m_activeScope.scale(m_store->project());
    if (!m_scalarOrigin)
        return;
    m_activeDragKind = ActiveDragKind::cameraResize;
    m_store->beginCanvasInteraction(m_activeScope, EditorCanvasInteractionOperation::resize);
}

void EditorCanvasInteractionController::updateCameraResize(double scaleFactor) {
    if (!m_store || !m_scalarOrigin || !std::isfinite(scaleFactor))
        return;
    const double next = std::clamp(*m_scalarOrigin * scaleFactor, 0.05, 0.8);
    m_store->updateCanvasScale(next, m_activeScope);
}

void EditorCanvasInteractionController::endCameraResize(bool commit) {
    if (!m_store || !m_scalarOrigin) {
        clearDragState();
        return;
    }
    const bool isMotion = m_activeScope.kind == EditorCanvasEditScope::Kind::cameraMotion;
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(isMotion ? QStringLiteral("调整摄像运动大小")
                                                : QStringLiteral("调整摄像头大小"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

// MARK: - Mosaic move & 4-corner resize

void EditorCanvasInteractionController::selectMosaic(const QString &id) {
    if (m_store)
        m_store->setSelection(EditorSelection{EditorSelection::Kind::mosaic, id});
}

void EditorCanvasInteractionController::beginMosaicDrag(const QString &id) {
    if (!m_store)
        return;
    clearDragState();
    for (const auto &c : m_store->project().timeline.mosaicClips) {
        if (c.id == id) {
            m_activeOverlayId = id;
            m_mosaicOrigin = c.sourceRect;
            m_activeDragKind = ActiveDragKind::mosaicMove;
            m_store->beginInteraction(EditorTool::select,
                                      EditorSelection{EditorSelection::Kind::mosaic, id});
            return;
        }
    }
}

void EditorCanvasInteractionController::updateMosaicDrag(double dx, double dy) {
    if (!m_store || !m_mosaicOrigin || !m_scene)
        return;
    const auto delta = CanvasDirectMath::mosaicSourceDelta(dx, dy, m_scene->screen);
    const auto proposed = NormalizedOverlayRect{m_mosaicOrigin->x + delta.x,
                                                m_mosaicOrigin->y + delta.y,
                                                m_mosaicOrigin->width, m_mosaicOrigin->height}
                              .clamped();
    const auto &q = m_scene->screen.projectedQuad;
    const double tx = CanvasDirectMath::normalizedSnapThreshold(
        std::hypot(q.topRight.x - q.topLeft.x, q.topRight.y - q.topLeft.y) /
            std::max(m_scene->screen.sourceCrop.width, 0.001),
        0.003, 0.04);
    const double ty = CanvasDirectMath::normalizedSnapThreshold(
        std::hypot(q.bottomLeft.x - q.topLeft.x, q.bottomLeft.y - q.topLeft.y) /
            std::max(m_scene->screen.sourceCrop.height, 0.001),
        0.003, 0.04);
    const auto snapped = CanvasDirectMath::snapMosaicRect(proposed, tx, ty);
    setSnapGuides(snapped.guideX, snapped.guideY);
    const QString id = m_activeOverlayId;
    m_store->updateInteraction([id, rect = snapped.rect](RecorderProject &p) {
        for (auto &c : p.timeline.mosaicClips) {
            if (c.id == id) {
                c.sourceRect = rect;
                break;
            }
        }
    });
}

void EditorCanvasInteractionController::endMosaicDrag(bool commit) {
    if (!m_store || !m_mosaicOrigin) {
        clearDragState();
        return;
    }
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(QStringLiteral("移动打码区域"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

void EditorCanvasInteractionController::beginMosaicResize(const QString &id, const QString &corner) {
    if (!m_store)
        return;
    clearDragState();
    for (const auto &c : m_store->project().timeline.mosaicClips) {
        if (c.id == id) {
            m_activeOverlayId = id;
            m_activeCorner = corner;
            m_mosaicOrigin = c.sourceRect;
            m_activeDragKind = ActiveDragKind::mosaicResize;
            m_store->beginInteraction(EditorTool::select,
                                      EditorSelection{EditorSelection::Kind::mosaic, id});
            return;
        }
    }
}

void EditorCanvasInteractionController::updateMosaicResize(double dx, double dy) {
    if (!m_store || !m_mosaicOrigin || !m_scene)
        return;
    const auto delta = CanvasDirectMath::mosaicSourceDelta(dx, dy, m_scene->screen);
    double left = m_mosaicOrigin->x;
    double top = m_mosaicOrigin->y;
    double right = m_mosaicOrigin->x + m_mosaicOrigin->width;
    double bottom = m_mosaicOrigin->y + m_mosaicOrigin->height;
    const bool isLeft =
        (m_activeCorner == QLatin1String("topLeft") || m_activeCorner == QLatin1String("bottomLeft"));
    const bool isTop =
        (m_activeCorner == QLatin1String("topLeft") || m_activeCorner == QLatin1String("topRight"));
    if (isLeft) left = std::clamp(left + delta.x, 0.0, right - 0.02);
    else right = std::clamp(right + delta.x, left + 0.02, 1.0);
    if (isTop) top = std::clamp(top + delta.y, 0.0, bottom - 0.02);
    else bottom = std::clamp(bottom + delta.y, top + 0.02, 1.0);

    const auto &q = m_scene->screen.projectedQuad;
    const double tx = CanvasDirectMath::normalizedSnapThreshold(
        std::hypot(q.topRight.x - q.topLeft.x, q.topRight.y - q.topLeft.y) /
            std::max(m_scene->screen.sourceCrop.width, 0.001),
        0.003, 0.04);
    const double ty = CanvasDirectMath::normalizedSnapThreshold(
        std::hypot(q.bottomLeft.x - q.topLeft.x, q.bottomLeft.y - q.topLeft.y) /
            std::max(m_scene->screen.sourceCrop.height, 0.001),
        0.003, 0.04);
    const auto snapped = CanvasDirectMath::snapMosaicResize(
        NormalizedOverlayRect{left, top, right - left, bottom - top}, m_activeCorner, tx, ty);
    setSnapGuides(snapped.guideX, snapped.guideY);
    const QString id = m_activeOverlayId;
    m_store->updateInteraction([id, rect = snapped.rect](RecorderProject &p) {
        for (auto &c : p.timeline.mosaicClips) {
            if (c.id == id) {
                c.sourceRect = rect;
                break;
            }
        }
    });
}

void EditorCanvasInteractionController::endMosaicResize(bool commit) {
    if (!m_store || !m_mosaicOrigin) {
        clearDragState();
        return;
    }
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(QStringLiteral("调整打码大小"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

// MARK: - Sticker move, resize & rotate

void EditorCanvasInteractionController::selectSticker(const QString &id) {
    if (m_store)
        m_store->setSelection(EditorSelection{EditorSelection::Kind::sticker, id});
}

void EditorCanvasInteractionController::beginStickerDrag(const QString &id) {
    if (!m_store)
        return;
    clearDragState();
    for (const auto &c : m_store->project().timeline.stickerClips) {
        if (c.id == id) {
            m_activeOverlayId = id;
            m_posOrigin = c.position;
            const QSizeF imgSize = m_stickerImageSizes.value(c.relativePath, QSizeF(1, 1));
            const double wNorm = c.width;
            const double hNorm =
                (wNorm * m_canvasSize.width() * std::max(imgSize.height(), 1.0) /
                 std::max(imgSize.width(), 1.0)) /
                std::max(m_canvasSize.height(), 1.0);
            m_dragNormalizedSize = QSizeF(wNorm, hNorm);
            m_alignmentPeers = collectAlignmentPeers(QStringLiteral("sticker"), id);
            m_activeDragKind = ActiveDragKind::stickerMove;
            m_store->beginInteraction(EditorTool::select,
                                      EditorSelection{EditorSelection::Kind::sticker, id});
            return;
        }
    }
}

void EditorCanvasInteractionController::updateStickerDrag(double dx, double dy) {
    if (!m_store || !m_posOrigin)
        return;
    const CompositionPoint raw{m_posOrigin->x + dx / std::max(m_canvasSize.width(), 1.0),
                               m_posOrigin->y + dy / std::max(m_canvasSize.height(), 1.0)};
    const auto aligned = CanvasDirectMath::alignOverlayCenter(raw, m_dragNormalizedSize,
                                                              m_alignmentPeers, m_canvasSize, true);
    setSnapGuides(aligned.x.guide, aligned.y.guide, buildSpacingGuides(aligned));
    const QString id = m_activeOverlayId;
    m_store->updateInteraction([id, pt = aligned.point](RecorderProject &p) {
        for (auto &c : p.timeline.stickerClips) {
            if (c.id == id) {
                c.position = pt;
                break;
            }
        }
    });
}

void EditorCanvasInteractionController::endStickerDrag(bool commit) {
    if (!m_store || !m_posOrigin) {
        clearDragState();
        return;
    }
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(QStringLiteral("移动叠加内容"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

void EditorCanvasInteractionController::beginStickerResize(const QString &id) {
    if (!m_store)
        return;
    clearDragState();
    for (const auto &c : m_store->project().timeline.stickerClips) {
        if (c.id == id) {
            m_activeOverlayId = id;
            m_scalarOrigin = c.width;
            m_activeDragKind = ActiveDragKind::stickerResize;
            m_store->beginInteraction(EditorTool::select,
                                      EditorSelection{EditorSelection::Kind::sticker, id});
            return;
        }
    }
}

void EditorCanvasInteractionController::updateStickerResize(double radiusRatio) {
    if (!m_store || !m_scalarOrigin || !std::isfinite(radiusRatio))
        return;
    const double next = std::clamp(*m_scalarOrigin * radiusRatio, 0.03, 1.5);
    const QString id = m_activeOverlayId;
    m_store->updateInteraction([id, next](RecorderProject &p) {
        for (auto &c : p.timeline.stickerClips) {
            if (c.id == id) {
                c.width = next;
                break;
            }
        }
    });
}

void EditorCanvasInteractionController::endStickerResize(bool commit) {
    if (!m_store || !m_scalarOrigin) {
        clearDragState();
        return;
    }
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(QStringLiteral("调整贴图大小"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

void EditorCanvasInteractionController::beginStickerRotate(const QString &id) {
    if (!m_store)
        return;
    clearDragState();
    for (const auto &c : m_store->project().timeline.stickerClips) {
        if (c.id == id) {
            m_activeOverlayId = id;
            m_scalarOrigin = c.rotationDegrees;
            m_activeDragKind = ActiveDragKind::stickerRotate;
            m_store->beginInteraction(EditorTool::select,
                                      EditorSelection{EditorSelection::Kind::sticker, id});
            return;
        }
    }
}

void EditorCanvasInteractionController::updateStickerRotate(double deltaDegrees) {
    if (!m_store || !m_scalarOrigin || !std::isfinite(deltaDegrees))
        return;
    const double deg = CanvasDirectMath::snapStickerRotationDegrees(*m_scalarOrigin + deltaDegrees);
    const QString id = m_activeOverlayId;
    m_store->updateInteraction([id, deg](RecorderProject &p) {
        for (auto &c : p.timeline.stickerClips) {
            if (c.id == id) {
                c.rotationDegrees = deg;
                break;
            }
        }
    });
}

void EditorCanvasInteractionController::endStickerRotate(bool commit) {
    if (!m_store || !m_scalarOrigin) {
        clearDragState();
        return;
    }
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(QStringLiteral("旋转贴图"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

// MARK: - PiP VideoClip move, resize & rotate

void EditorCanvasInteractionController::selectVideoOverlay(const QString &id) {
    if (m_store)
        m_store->setSelection(EditorSelection{EditorSelection::Kind::videoClip, id});
}

void EditorCanvasInteractionController::beginVideoOverlayDrag(const QString &id) {
    if (!m_store)
        return;
    clearDragState();
    const auto &proj = m_store->project();
    for (const auto &c : proj.timeline.videoClips) {
        if (c.id == id) {
            m_activeOverlayId = id;
            m_posOrigin = c.position;
            double aspect = 16.0 / 9.0;
            for (const auto &a : proj.timeline.mediaAssets) {
                if (a.relativePath == c.sourcePath && a.width > 0 && a.height > 0) {
                    aspect = std::clamp(double(a.width) / double(a.height), 0.25, 4.0);
                    break;
                }
            }
            const double wNorm = c.width;
            const double hNorm =
                (wNorm * m_canvasSize.width() / aspect) / std::max(m_canvasSize.height(), 1.0);
            m_dragNormalizedSize = QSizeF(wNorm, hNorm);
            m_alignmentPeers = collectAlignmentPeers(QStringLiteral("videoClip"), id);
            m_activeDragKind = ActiveDragKind::videoMove;
            m_store->beginInteraction(EditorTool::select,
                                      EditorSelection{EditorSelection::Kind::videoClip, id});
            return;
        }
    }
}

void EditorCanvasInteractionController::updateVideoOverlayDrag(double dx, double dy) {
    if (!m_store || !m_posOrigin)
        return;
    const CompositionPoint raw{m_posOrigin->x + dx / std::max(m_canvasSize.width(), 1.0),
                               m_posOrigin->y + dy / std::max(m_canvasSize.height(), 1.0)};
    const auto aligned = CanvasDirectMath::alignOverlayCenter(raw, m_dragNormalizedSize,
                                                              m_alignmentPeers, m_canvasSize, true);
    setSnapGuides(aligned.x.guide, aligned.y.guide, buildSpacingGuides(aligned));
    const QString id = m_activeOverlayId;
    m_store->updateInteraction([id, pt = aligned.point](RecorderProject &p) {
        for (auto &c : p.timeline.videoClips) {
            if (c.id == id) {
                c.position = pt;
                break;
            }
        }
    });
}

void EditorCanvasInteractionController::endVideoOverlayDrag(bool commit) {
    if (!m_store || !m_posOrigin) {
        clearDragState();
        return;
    }
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(QStringLiteral("移动画中画视频"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

void EditorCanvasInteractionController::beginVideoOverlayResize(const QString &id) {
    if (!m_store)
        return;
    clearDragState();
    for (const auto &c : m_store->project().timeline.videoClips) {
        if (c.id == id) {
            m_activeOverlayId = id;
            m_scalarOrigin = c.width;
            m_activeDragKind = ActiveDragKind::videoResize;
            m_store->beginInteraction(EditorTool::select,
                                      EditorSelection{EditorSelection::Kind::videoClip, id});
            return;
        }
    }
}

void EditorCanvasInteractionController::updateVideoOverlayResize(double radiusRatio) {
    if (!m_store || !m_scalarOrigin || !std::isfinite(radiusRatio))
        return;
    const double next = std::clamp(*m_scalarOrigin * radiusRatio, 0.05, 1.5);
    const QString id = m_activeOverlayId;
    m_store->updateInteraction([id, next](RecorderProject &p) {
        for (auto &c : p.timeline.videoClips) {
            if (c.id == id) {
                c.width = next;
                break;
            }
        }
    });
}

void EditorCanvasInteractionController::endVideoOverlayResize(bool commit) {
    if (!m_store || !m_scalarOrigin) {
        clearDragState();
        return;
    }
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(QStringLiteral("调整画中画大小"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

void EditorCanvasInteractionController::beginVideoOverlayRotate(const QString &id) {
    if (!m_store)
        return;
    clearDragState();
    for (const auto &c : m_store->project().timeline.videoClips) {
        if (c.id == id) {
            m_activeOverlayId = id;
            m_scalarOrigin = c.rotationDegrees;
            m_activeDragKind = ActiveDragKind::videoRotate;
            m_store->beginInteraction(EditorTool::select,
                                      EditorSelection{EditorSelection::Kind::videoClip, id});
            return;
        }
    }
}

void EditorCanvasInteractionController::updateVideoOverlayRotate(double deltaDegrees) {
    if (!m_store || !m_scalarOrigin || !std::isfinite(deltaDegrees))
        return;
    const double deg = CanvasDirectMath::snapStickerRotationDegrees(*m_scalarOrigin + deltaDegrees);
    const QString id = m_activeOverlayId;
    m_store->updateInteraction([id, deg](RecorderProject &p) {
        for (auto &c : p.timeline.videoClips) {
            if (c.id == id) {
                c.rotationDegrees = deg;
                break;
            }
        }
    });
}

void EditorCanvasInteractionController::endVideoOverlayRotate(bool commit) {
    if (!m_store || !m_scalarOrigin) {
        clearDragState();
        return;
    }
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(QStringLiteral("旋转画中画视频"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

// MARK: - AnimationClip move, resize & rotate

void EditorCanvasInteractionController::selectAnimation(const QString &id) {
    if (m_store)
        m_store->setSelection(EditorSelection{EditorSelection::Kind::animation, id});
}

void EditorCanvasInteractionController::beginAnimationDrag(const QString &id) {
    if (!m_store)
        return;
    clearDragState();
    for (const auto &c : m_store->project().timeline.animationClips) {
        if (c.id == id) {
            m_activeOverlayId = id;
            m_posOrigin = c.position;
            const double wNorm = c.width;
            const double hNorm = (wNorm * m_canvasSize.width() * 0.26) / std::max(m_canvasSize.height(), 1.0);
            m_dragNormalizedSize = QSizeF(wNorm, hNorm);
            m_alignmentPeers = collectAlignmentPeers(QStringLiteral("animation"), id);
            m_activeDragKind = ActiveDragKind::animationMove;
            m_store->beginInteraction(EditorTool::select,
                                      EditorSelection{EditorSelection::Kind::animation, id});
            return;
        }
    }
}

void EditorCanvasInteractionController::updateAnimationDrag(double dx, double dy) {
    if (!m_store || !m_posOrigin)
        return;
    const CompositionPoint raw{m_posOrigin->x + dx / std::max(m_canvasSize.width(), 1.0),
                               m_posOrigin->y + dy / std::max(m_canvasSize.height(), 1.0)};
    const auto aligned = CanvasDirectMath::alignOverlayCenter(raw, m_dragNormalizedSize,
                                                              m_alignmentPeers, m_canvasSize, true);
    setSnapGuides(aligned.x.guide, aligned.y.guide, buildSpacingGuides(aligned));
    const QString id = m_activeOverlayId;
    m_store->updateInteraction([id, pt = aligned.point](RecorderProject &p) {
        for (auto &c : p.timeline.animationClips) {
            if (c.id == id) {
                c.position = pt;
                break;
            }
        }
    });
}

void EditorCanvasInteractionController::endAnimationDrag(bool commit) {
    if (!m_store || !m_posOrigin) {
        clearDragState();
        return;
    }
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(QStringLiteral("移动动效卡片"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

void EditorCanvasInteractionController::beginAnimationResize(const QString &id) {
    if (!m_store)
        return;
    clearDragState();
    for (const auto &c : m_store->project().timeline.animationClips) {
        if (c.id == id) {
            m_activeOverlayId = id;
            m_scalarOrigin = c.width;
            m_activeDragKind = ActiveDragKind::animationResize;
            m_store->beginInteraction(EditorTool::select,
                                      EditorSelection{EditorSelection::Kind::animation, id});
            return;
        }
    }
}

void EditorCanvasInteractionController::updateAnimationResize(double radiusRatio) {
    if (!m_store || !m_scalarOrigin || !std::isfinite(radiusRatio))
        return;
    const double next = std::clamp(*m_scalarOrigin * radiusRatio, 0.12, 1.2);
    const QString id = m_activeOverlayId;
    m_store->updateInteraction([id, next](RecorderProject &p) {
        for (auto &c : p.timeline.animationClips) {
            if (c.id == id) {
                c.width = next;
                break;
            }
        }
    });
}

void EditorCanvasInteractionController::endAnimationResize(bool commit) {
    if (!m_store || !m_scalarOrigin) {
        clearDragState();
        return;
    }
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(QStringLiteral("调整动效大小"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

void EditorCanvasInteractionController::beginAnimationRotate(const QString &id) {
    if (!m_store)
        return;
    clearDragState();
    for (const auto &c : m_store->project().timeline.animationClips) {
        if (c.id == id) {
            m_activeOverlayId = id;
            m_scalarOrigin = c.rotationDegrees;
            m_activeDragKind = ActiveDragKind::animationRotate;
            m_store->beginInteraction(EditorTool::select,
                                      EditorSelection{EditorSelection::Kind::animation, id});
            return;
        }
    }
}

void EditorCanvasInteractionController::updateAnimationRotate(double deltaDegrees) {
    if (!m_store || !m_scalarOrigin || !std::isfinite(deltaDegrees))
        return;
    const double deg = CanvasDirectMath::snapStickerRotationDegrees(*m_scalarOrigin + deltaDegrees);
    const QString id = m_activeOverlayId;
    m_store->updateInteraction([id, deg](RecorderProject &p) {
        for (auto &c : p.timeline.animationClips) {
            if (c.id == id) {
                c.rotationDegrees = deg;
                break;
            }
        }
    });
}

void EditorCanvasInteractionController::endAnimationRotate(bool commit) {
    if (!m_store || !m_scalarOrigin) {
        clearDragState();
        return;
    }
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(QStringLiteral("旋转动效卡片"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

void EditorCanvasInteractionController::beginLinearFocusDrag(const QString &role, double startX,
                                                             double startY) {
    if (!m_store || !m_owner || !m_scene)
        return;
    const auto sel = m_store->selection();
    if (!sel || sel->kind != EditorSelection::Kind::screenMotion)
        return;
    clearDragState();
    for (const auto &clip : m_store->project().timeline.screenMotionClips) {
        if (clip.id == sel->id && clip.focusEffect) {
            m_linearFocusClipId = clip.id;
            m_linearFocusRole = role;
            m_linearFocusOrigin = *clip.focusEffect;
            m_linearFocusStartCanvas = {startX, startY};
            m_store->beginInteraction(EditorTool::editScreenMotion, *sel,
                                      EditorInteractionCommandScope::selection);
            return;
        }
    }
}

void EditorCanvasInteractionController::updateLinearFocusDrag(double currentX, double currentY) {
    if (!m_store || !m_owner || !m_scene || !m_linearFocusOrigin)
        return;
    const auto lp = LinearFocusPlane::make(m_scene->screen, m_owner->sourceAspectRatio());
    if (!lp.mapper)
        return;
    const auto start = lp.mapper->unproject(m_linearFocusStartCanvas);
    const auto current = lp.mapper->unproject({currentX, currentY});
    if (!start || !current)
        return;

    FocusEffect updated = *m_linearFocusOrigin;
    const auto c = lp.centerPoint(updated);
    const double rad = updated.angleDegrees.value_or(0.0) * kPi / 180.0;
    const CompositionPoint t{std::cos(rad), std::sin(rad)};
    const double dx = current->x - start->x;
    const double dy = current->y - start->y;
    const double normalDelta = dx * -t.y + dy * t.x;

    updated.shape = FocusEffectShape::linear;
    updated.target = FocusEffectTarget::fixed;
    updated.dimming = 0.0;

    if (m_linearFocusRole == QLatin1String("position")) {
        updated.center = {
            std::clamp(updated.center.x + dx / std::max(lp.plane.width, 1.0) * lp.crop.width,
                       lp.crop.x, lp.crop.x + lp.crop.width),
            std::clamp(updated.center.y + dy / std::max(lp.plane.height, 1.0) * lp.crop.height,
                       lp.crop.y, lp.crop.y + lp.crop.height),
        };
    } else if (m_linearFocusRole == QLatin1String("direction")) {
        const double initial = std::atan2(start->y - c.y, start->x - c.x);
        const double currAngle = std::atan2(current->y - c.y, current->x - c.x);
        const double delta =
            std::atan2(std::sin(currAngle - initial), std::cos(currAngle - initial));
        updated.angleDegrees =
            FocusEffect::normalizedAngle(updated.angleDegrees.value_or(0.0) + delta * 180.0 / kPi);
    } else if (m_linearFocusRole == QLatin1String("region:-1") ||
               m_linearFocusRole == QLatin1String("region:1")) {
        const double side = m_linearFocusRole.endsWith(QLatin1String("-1")) ? -1.0 : 1.0;
        updated.size =
            std::clamp(updated.size + normalDelta * side * 2.0 / std::max(lp.shortEdge, 1.0), 0.1,
                       1.0);
    } else if (m_linearFocusRole == QLatin1String("feather:-1") ||
               m_linearFocusRole == QLatin1String("feather:1")) {
        const double side = m_linearFocusRole.endsWith(QLatin1String("-1")) ? -1.0 : 1.0;
        updated.softness =
            std::clamp(updated.softness + normalDelta * side / std::max(lp.shortEdge * 0.4, 1.0),
                       0.0, 1.0);
    }

    const QString clipId = m_linearFocusClipId;
    m_store->updateInteraction([clipId, updated](RecorderProject &p) {
        for (auto &clip : p.timeline.screenMotionClips) {
            if (clip.id == clipId) {
                clip.focusEffect = updated;
                break;
            }
        }
    });
}

void EditorCanvasInteractionController::endLinearFocusDrag(bool commit) {
    if (!m_store || !m_linearFocusOrigin) {
        clearDragState();
        return;
    }
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(QStringLiteral("调整线性虚化"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

// MARK: - 3D Screen Anchor & Zoom Focus Puck Drag

void EditorCanvasInteractionController::beginFocusPuckDrag() {
    if (!m_store || !m_focusPuckTarget.value(QStringLiteral("visible")).toBool())
        return;
    const QString kind = m_focusPuckTarget.value(QStringLiteral("kind")).toString();
    const QString clipId = m_focusPuckTarget.value(QStringLiteral("clipId")).toString();
    bool okX = false, okY = false;
    const double rawX = m_focusPuckTarget.value(QStringLiteral("normX")).toDouble(&okX);
    const double rawY = m_focusPuckTarget.value(QStringLiteral("normY")).toDouble(&okY);
    const double targetNormX = okX ? rawX : -1.0;
    const double targetNormY = okY ? rawY : -1.0;
    clearDragState();
    const auto &p = m_store->project();
    if (kind == QLatin1String("screenMotion")) {
        for (const auto &c : p.timeline.screenMotionClips) {
            if (c.id == clipId) {
                m_focusPuckKind = kind;
                m_activeOverlayId = clipId;
                // Anchor drag to actual rendered focus for automatic clips so first drag never jumps.
                if (c.origin == ZoomOrigin::automatic && targetNormX >= 0.0 && targetNormY >= 0.0) {
                    m_posOrigin = CompositionPoint{std::clamp(targetNormX, 0.0, 1.0),
                                                   std::clamp(targetNormY, 0.0, 1.0)};
                } else {
                    m_posOrigin = c.target.position;
                }
                m_activeDragKind = ActiveDragKind::focusPuckMove;
                m_store->beginInteraction(
                    EditorTool::editScreenMotion,
                    EditorSelection{EditorSelection::Kind::screenMotion, clipId},
                    EditorInteractionCommandScope::selection);
                return;
            }
        }
    } else if (kind == QLatin1String("zoom")) {
        for (const auto &c : p.timeline.zoomClips) {
            if (c.id == clipId) {
                m_focusPuckKind = kind;
                m_activeOverlayId = clipId;
                if (c.origin == ZoomOrigin::automatic && targetNormX >= 0.0 && targetNormY >= 0.0) {
                    m_posOrigin = CompositionPoint{std::clamp(targetNormX, 0.0, 1.0),
                                                   std::clamp(targetNormY, 0.0, 1.0)};
                } else if (c.origin == ZoomOrigin::automatic && m_scene) {
                    m_posOrigin = m_scene->screen.opticsFocus;
                } else {
                    m_posOrigin = c.focus;
                }
                m_activeDragKind = ActiveDragKind::focusPuckMove;
                m_store->beginInteraction(
                    EditorTool::select,
                    EditorSelection{EditorSelection::Kind::zoom, clipId},
                    EditorInteractionCommandScope::selection);
                return;
            }
        }
    }
}

void EditorCanvasInteractionController::updateFocusPuckDrag(double dx, double dy) {
    if (!m_store || !m_posOrigin || !m_scene || m_activeDragKind != ActiveDragKind::focusPuckMove)
        return;
    // Use baseRect (invariant to live zoom focus shifts) to avoid feedback-loop jumping on drag.
    const auto &refRect = m_scene->screen.baseRect.width > 1.0 ? m_scene->screen.baseRect
                                                               : m_scene->screen.finalRect;
    const auto crop = m_scene->screen.sourceCrop.clamped();
    const double scaleX = std::max(refRect.width, 1.0);
    const double scaleY = std::max(refRect.height, 1.0);
    const CompositionPoint delta{(dx / scaleX) * crop.width, (dy / scaleY) * crop.height};
    const CompositionPoint next{
        std::clamp(m_posOrigin->x + delta.x, 0.0, 1.0),
        std::clamp(m_posOrigin->y + delta.y, 0.0, 1.0),
    };
    const QString kind = m_focusPuckKind;
    const QString clipId = m_activeOverlayId;
    m_store->updateInteraction([kind, clipId, next](RecorderProject &p) {
        if (kind == QLatin1String("screenMotion")) {
            for (auto &c : p.timeline.screenMotionClips) {
                if (c.id == clipId) {
                    c.origin = ZoomOrigin::manual;
                    c.target.position = next;
                    break;
                }
            }
        } else if (kind == QLatin1String("zoom")) {
            for (auto &c : p.timeline.zoomClips) {
                if (c.id == clipId) {
                    c.origin = ZoomOrigin::manual;
                    c.focus = next;
                    break;
                }
            }
        }
    });
}

void EditorCanvasInteractionController::endFocusPuckDrag(bool commit) {
    if (!m_store || m_activeDragKind != ActiveDragKind::focusPuckMove) {
        clearDragState();
        return;
    }
    const bool isScreenMotion = (m_focusPuckKind == QLatin1String("screenMotion"));
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(isScreenMotion ? QStringLiteral("调整 3D 锚点")
                                                      : QStringLiteral("调整缩放焦点"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

// MARK: - Camera Mask Live Framing

void EditorCanvasInteractionController::enterCameraFramingMode() {
    if (!m_store || !m_cameraTarget.value(QStringLiteral("visible")).toBool())
        return;
    m_store->setSelection(EditorSelection{EditorSelection::Kind::camera, {}});
    if (!m_cameraFramingMode) {
        m_cameraFramingMode = true;
        emit cameraFramingModeChanged();
    }
    refreshScene();
}

void EditorCanvasInteractionController::exitCameraFramingMode() {
    if (!m_cameraFramingMode)
        return;
    m_cameraFramingMode = false;
    emit cameraFramingModeChanged();
    refreshScene();
}

void EditorCanvasInteractionController::beginCameraFramingPan() {
    if (!m_store || !m_cameraFramingMode)
        return;
    clearDragState();
    m_posOrigin = m_store->project().camera.contentPosition;
    m_activeDragKind = ActiveDragKind::cameraFramingPan;
    m_store->beginInteraction(EditorTool::select,
                              EditorSelection{EditorSelection::Kind::camera, {}},
                              EditorInteractionCommandScope::camera);
}

void EditorCanvasInteractionController::updateCameraFramingPan(double dx, double dy) {
    if (!m_store || !m_posOrigin || m_activeDragKind != ActiveDragKind::cameraFramingPan)
        return;
    const double camW = std::max(m_cameraTarget.value(QStringLiteral("width")).toDouble(), 24.0);
    const double camH = std::max(m_cameraTarget.value(QStringLiteral("height")).toDouble(), 24.0);
    const auto &cam = m_store->project().camera;
    const double scale = std::max(cam.contentScale, 1.0);
    const double mirrorSign = cam.isMirrored ? 1.0 : -1.0;
    const CompositionPoint next{
        std::clamp(m_posOrigin->x + (dx / camW) * mirrorSign / scale, 0.0, 1.0),
        std::clamp(m_posOrigin->y - (dy / camH) / scale, 0.0, 1.0),
    };
    m_store->updateInteraction([next](RecorderProject &p) {
        p.camera.contentPosition = next;
    });
}

void EditorCanvasInteractionController::endCameraFramingPan(bool commit) {
    if (!m_store || m_activeDragKind != ActiveDragKind::cameraFramingPan) {
        clearDragState();
        return;
    }
    clearDragState();
    if (commit) {
        try {
            m_store->commitInteraction(QStringLiteral("调整摄像头蒙版取景"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

void EditorCanvasInteractionController::adjustCameraFramingScale(double wheelDeltaSteps) {
    if (!m_store || !m_cameraFramingMode || !std::isfinite(wheelDeltaSteps))
        return;
    const double next =
        std::clamp(m_store->project().camera.contentScale + wheelDeltaSteps * 0.12, 1.0, 3.0);
    if (std::abs(next - m_store->project().camera.contentScale) < 1e-4)
        return;
    try {
        m_store->beginInteraction(EditorTool::select,
                                  EditorSelection{EditorSelection::Kind::camera, {}},
                                  EditorInteractionCommandScope::camera);
        m_store->updateInteraction([next](RecorderProject &p) { p.camera.contentScale = next; });
        m_store->commitInteraction(QStringLiteral("调整摄像头取景缩放"));
    } catch (const std::exception &e) {
        m_store->cancelInteraction();
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

bool EditorCanvasInteractionController::scaleSelectedTargetByWheel(double angleDeltaY,
                                                                   bool ctrlHeld) {
    if (!m_store || !ctrlHeld || !std::isfinite(angleDeltaY) || std::abs(angleDeltaY) < 1e-3)
        return false;
    const double steps = angleDeltaY / 120.0;
    const double factor = std::pow(1.08, steps);
    const auto sel = m_store->selection();
    RecorderProject next = m_store->project();
    QString actionName;
    bool changed = false;

    if (sel && sel->kind == EditorSelection::Kind::sticker) {
        for (auto &s : next.timeline.stickerClips) {
            if (s.id == sel->id) {
                const double w = std::clamp(s.width * factor, 0.06, 1.40);
                if (std::abs(w - s.width) > 1e-4) {
                    s.width = w;
                    changed = true;
                    actionName = QStringLiteral("滚轮缩放贴图");
                }
                break;
            }
        }
    } else if (sel && sel->kind == EditorSelection::Kind::videoClip) {
        for (auto &v : next.timeline.videoClips) {
            if (v.id == sel->id) {
                const double w = std::clamp(v.width * factor, 0.08, 1.40);
                if (std::abs(w - v.width) > 1e-4) {
                    v.width = w;
                    changed = true;
                    actionName = QStringLiteral("滚轮缩放画中画");
                }
                break;
            }
        }
    } else if (sel && sel->kind == EditorSelection::Kind::animation) {
        for (auto &a : next.timeline.animationClips) {
            if (a.id == sel->id) {
                const double w = std::clamp(a.width * factor, 0.12, 1.20);
                if (std::abs(w - a.width) > 1e-4) {
                    a.width = w;
                    changed = true;
                    actionName = QStringLiteral("滚轮缩放动效");
                }
                break;
            }
        }
    } else if (sel && sel->kind == EditorSelection::Kind::camera) {
        const double sz = std::clamp(next.camera.size * factor, 0.05, 0.80);
        if (std::abs(sz - next.camera.size) > 1e-4) {
            next.camera.size = sz;
            changed = true;
            actionName = QStringLiteral("滚轮缩放摄像头");
        }
    } else {
        const double sc = std::clamp(next.canvas.contentScale * factor, 0.20, 2.00);
        if (std::abs(sc - next.canvas.contentScale) > 1e-4) {
            next.canvas.contentScale = sc;
            changed = true;
            actionName = QStringLiteral("滚轮缩放画面");
        }
    }

    if (!changed)
        return false;
    try {
        if (const auto cmd = ProjectCommand::replacing(m_store->project(), next))
            m_store->perform(*cmd, actionName);
        return true;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return false;
    }
}

} // namespace dogsc
