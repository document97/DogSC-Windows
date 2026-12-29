// Ports DogSCApp/EditorEffectTransfer.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "EditorClipClipboard.h"
#include "storage/ProjectStore.h"
#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QUuid>
#include <algorithm>
#include <cmath>

namespace dogsc {
namespace {

constexpr const char *kClipboardMimeType = "application/x-dogsc-timeline-clip-v2";
constexpr int kMaxPayloadBytes = 65536;

void preservePlacement(const TransitionTiming &target, TransitionTiming &copied) {
    copied.startTime = target.startTime;
    copied.duration = target.duration;
    copied.leadInDuration = copied.preferredLeadInDuration.value_or(copied.leadInDuration);
    copied.returnDuration = copied.preferredReturnDuration.value_or(copied.returnDuration);
    copied.preferredLeadInDuration = copied.leadInDuration;
    copied.preferredReturnDuration = copied.returnDuration;
    copied.leadInProgressOffset = 0.0;
    copied.returnProgressOffset = 0.0;
}

void fitReturn(TransitionTiming &timing, double gap, double defaultTransition) {
    if (gap > zoomAdjacencyTolerance && gap < timing.returnDuration) {
        timing.preserveTransitionIntent(defaultTransition);
        timing.returnDuration = gap;
    }
}

void fitReturnBesideSuccessor(ProjectTimeline &timeline,
                              const std::optional<EditorSelection> &selection,
                              bool includePredecessor, double defaultTransition) {
    if (!selection)
        return;
    auto targetIndices = [includePredecessor](int selected) -> QVector<int> {
        if (selected < 0)
            return {};
        if (includePredecessor && selected > 0)
            return {selected - 1, selected};
        return {selected};
    };

    switch (selection->kind) {
    case EditorSelection::Kind::zoom: {
        std::stable_sort(timeline.zoomClips.begin(), timeline.zoomClips.end(),
                         [](const ZoomClip &a, const ZoomClip &b) {
                             return a.startTime < b.startTime;
                         });
        int idx = -1;
        for (int i = 0; i < timeline.zoomClips.size(); ++i)
            if (timeline.zoomClips[i].id == selection->id) { idx = i; break; }
        for (int i : targetIndices(idx)) {
            if (i + 1 < timeline.zoomClips.size()) {
                const double gap = timeline.zoomClips[i + 1].startTime - timeline.zoomClips[i].endTime;
                if (gap > zoomAdjacencyTolerance && gap < timeline.zoomClips[i].exitDuration) {
                    timeline.zoomClips[i].preserveTransitionIntent(defaultTransition);
                    timeline.zoomClips[i].exitDuration = gap;
                }
            }
        }
        break;
    }
    case EditorSelection::Kind::screenMotion: {
        std::stable_sort(timeline.screenMotionClips.begin(), timeline.screenMotionClips.end(),
                         [](const ScreenMotionClip &a, const ScreenMotionClip &b) {
                             return a.timing.startTime < b.timing.startTime;
                         });
        int idx = -1;
        for (int i = 0; i < timeline.screenMotionClips.size(); ++i)
            if (timeline.screenMotionClips[i].id == selection->id) { idx = i; break; }
        for (int i : targetIndices(idx)) {
            if (i + 1 < timeline.screenMotionClips.size()) {
                const double gap = timeline.screenMotionClips[i + 1].timing.startTime -
                                   timeline.screenMotionClips[i].timing.endTime();
                fitReturn(timeline.screenMotionClips[i].timing, gap, defaultTransition);
            }
        }
        break;
    }
    case EditorSelection::Kind::cameraMotion: {
        std::stable_sort(timeline.cameraMotionClips.begin(), timeline.cameraMotionClips.end(),
                         [](const CameraMotionClip &a, const CameraMotionClip &b) {
                             return a.timing.startTime < b.timing.startTime;
                         });
        int idx = -1;
        for (int i = 0; i < timeline.cameraMotionClips.size(); ++i)
            if (timeline.cameraMotionClips[i].id == selection->id) { idx = i; break; }
        for (int i : targetIndices(idx)) {
            if (i + 1 < timeline.cameraMotionClips.size()) {
                const double gap = timeline.cameraMotionClips[i + 1].timing.startTime -
                                   timeline.cameraMotionClips[i].timing.endTime();
                fitReturn(timeline.cameraMotionClips[i].timing, gap, defaultTransition);
            }
        }
        break;
    }
    default:
        break;
    }
}

void requireSpace(double start, double length, const QVector<std::pair<double, double>> &intervals) {
    for (const auto &[s, e] : intervals) {
        if (start < e - 1e-6 && start + length > s + 1e-6)
            throw EditorClipPasteError(
                "此处已有同轨道动画，无法粘贴完整片段。请在足够长的空白处粘贴。");
    }
}

double chooseInsertionTime(const QVector<std::pair<double, double>> &intervals, bool exclusive,
                           double length, double proposed, double outputDuration,
                           double frameDuration, double edgeTolerance) {
    if (!std::isfinite(proposed) || !std::isfinite(frameDuration) || frameDuration <= 0.0)
        return proposed;
    const double tol = std::max(edgeTolerance, frameDuration * 0.5);
    QVector<double> candidates = {0.0, outputDuration - length};
    for (const auto &[s, e] : intervals) {
        candidates.push_back(e);
        candidates.push_back(s - length);
    }
    std::optional<double> best;
    double bestDist = 1e18;
    for (double start : candidates) {
        if (!std::isfinite(start) || start < 0.0 || start + length > outputDuration + 1e-6)
            continue;
        const double dist = std::abs(start - proposed);
        if (dist > tol)
            continue;
        if (exclusive) {
            bool overlaps = false;
            for (const auto &[s, e] : intervals) {
                if (start < e - 1e-6 && start + length > s + 1e-6) {
                    overlaps = true;
                    break;
                }
            }
            if (overlaps)
                continue;
        }
        if (dist < bestDist) {
            bestDist = dist;
            best = start;
        }
    }
    if (best)
        return *best;
    return std::round(proposed / frameDuration) * frameDuration;
}

} // namespace

double EditorClipClipboard::CopiedPayload::duration() const {
    return std::visit(
        [](const auto &c) -> double {
            using T = std::decay_t<decltype(c)>;
            if constexpr (std::is_same_v<T, ZoomClip>)
                return c.duration();
            else
                return c.timing.duration;
        },
        clip);
}

bool EditorClipClipboard::CopiedPayload::supportsAttributes(
    const std::optional<EditorSelection> &selection) const {
    if (!selection)
        return false;
    return std::visit(
        [&](const auto &c) -> bool {
            using T = std::decay_t<decltype(c)>;
            if constexpr (std::is_same_v<T, ZoomClip>)
                return selection->kind == EditorSelection::Kind::zoom;
            else if constexpr (std::is_same_v<T, ScreenMotionClip>)
                return selection->kind == EditorSelection::Kind::screenMotion;
            else if constexpr (std::is_same_v<T, CameraMotionClip>)
                return selection->kind == EditorSelection::Kind::cameraMotion;
            else if constexpr (std::is_same_v<T, MosaicClip>)
                return selection->kind == EditorSelection::Kind::mosaic;
            else
                return selection->kind == EditorSelection::Kind::sticker;
        },
        clip);
}

EditorClipClipboard &EditorClipClipboard::shared() {
    static EditorClipClipboard instance;
    return instance;
}

bool EditorClipClipboard::isClipSelection(const std::optional<EditorSelection> &selection) {
    if (!selection)
        return false;
    using K = EditorSelection::Kind;
    switch (selection->kind) {
    case K::zoom:
    case K::screenMotion:
    case K::cameraMotion:
    case K::mosaic:
    case K::sticker:
        return true;
    default:
        return false;
    }
}

bool EditorClipClipboard::hasClip() const {
    return readCopied().has_value();
}

bool EditorClipClipboard::supportsAttributes(const std::optional<EditorSelection> &selection) const {
    const auto copied = readCopied();
    return copied && copied->supportsAttributes(selection);
}

void EditorClipClipboard::clear() {
    m_localFallback.clear();
    if (auto *cb = QGuiApplication::clipboard()) {
        if (const auto *mime = cb->mimeData(); mime && mime->hasFormat(QString::fromLatin1(kClipboardMimeType)))
            cb->clear();
    }
}

void EditorClipClipboard::writePayload(const QByteArray &jsonBytes) {
    m_localFallback = jsonBytes;
    if (auto *cb = QGuiApplication::clipboard()) {
        auto *mime = new QMimeData();
        mime->setData(QString::fromLatin1(kClipboardMimeType), jsonBytes);
        cb->setMimeData(mime);
    }
}

QByteArray EditorClipClipboard::readRawPayload() const {
    if (const auto *cb = QGuiApplication::clipboard()) {
        if (const auto *mime = cb->mimeData()) {
            const QString fmt = QString::fromLatin1(kClipboardMimeType);
            if (mime->hasFormat(fmt)) {
                const QByteArray data = mime->data(fmt);
                if (!data.isEmpty() && data.size() < kMaxPayloadBytes)
                    return data;
            }
        }
    }
    if (!m_localFallback.isEmpty() && m_localFallback.size() < kMaxPayloadBytes)
        return m_localFallback;
    return {};
}

std::optional<EditorClipClipboard::CopiedPayload> EditorClipClipboard::readCopied() const {
    const QByteArray raw = readRawPayload();
    if (raw.isEmpty())
        return std::nullopt;
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return std::nullopt;
    const QJsonObject root = doc.object();
    const QString kind = root.value(QStringLiteral("kind")).toString();
    const QJsonObject payload = root.value(QStringLiteral("payload")).toObject();
    const QString stickerPath = root.value(QStringLiteral("stickerSourcePath")).toString();
    try {
        if (kind == QLatin1String("zoom"))
            return CopiedPayload{ZoomClip::decode(payload), {}};
        if (kind == QLatin1String("screen"))
            return CopiedPayload{ScreenMotionClip::decode(payload), {}};
        if (kind == QLatin1String("camera"))
            return CopiedPayload{CameraMotionClip::decode(payload), {}};
        if (kind == QLatin1String("mosaic"))
            return CopiedPayload{MosaicClip::decode(payload), {}};
        if (kind == QLatin1String("sticker"))
            return CopiedPayload{StickerClip::decode(payload), stickerPath};
    } catch (...) {
        return std::nullopt;
    }
    return std::nullopt;
}

void EditorClipClipboard::copy(EditorStore *store, const std::optional<EditorSelection> &selection,
                               const EditorSessionContext &context) {
    if (!store || !selection)
        return;
    store->commitInteraction();
    const auto &tl = store->project().timeline;
    QJsonObject obj;
    using K = EditorSelection::Kind;
    switch (selection->kind) {
    case K::zoom:
        for (const auto &c : tl.zoomClips) {
            if (c.id == selection->id) {
                obj.insert(QStringLiteral("kind"), QStringLiteral("zoom"));
                obj.insert(QStringLiteral("payload"), c.encode());
                break;
            }
        }
        break;
    case K::screenMotion:
        for (const auto &c : tl.screenMotionClips) {
            if (c.id == selection->id) {
                obj.insert(QStringLiteral("kind"), QStringLiteral("screen"));
                obj.insert(QStringLiteral("payload"), c.encode());
                break;
            }
        }
        break;
    case K::cameraMotion:
        for (const auto &c : tl.cameraMotionClips) {
            if (c.id == selection->id) {
                obj.insert(QStringLiteral("kind"), QStringLiteral("camera"));
                obj.insert(QStringLiteral("payload"), c.encode());
                break;
            }
        }
        break;
    case K::mosaic:
        for (const auto &c : tl.mosaicClips) {
            if (c.id == selection->id) {
                obj.insert(QStringLiteral("kind"), QStringLiteral("mosaic"));
                obj.insert(QStringLiteral("payload"), c.encode());
                break;
            }
        }
        break;
    case K::sticker:
        for (const auto &c : tl.stickerClips) {
            if (c.id == selection->id) {
                obj.insert(QStringLiteral("kind"), QStringLiteral("sticker"));
                obj.insert(QStringLiteral("payload"), c.encode());
                obj.insert(QStringLiteral("stickerSourcePath"),
                           context.resources.resolve(c.relativePath));
                break;
            }
        }
        break;
    default:
        return;
    }
    if (!obj.contains(QStringLiteral("kind")))
        return;
    writePayload(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

bool EditorClipClipboard::pasteAttributes(EditorStore *store,
                                          const std::optional<EditorSelection> &selection) {
    if (!store || !selection)
        return false;
    const auto copied = readCopied();
    if (!copied || !copied->supportsAttributes(selection))
        return false;
    store->commitInteraction();
    ProjectTimeline tl = store->project().timeline;
    bool updated = false;

    std::visit(
        [&](const auto &src) {
            using T = std::decay_t<decltype(src)>;
            if constexpr (std::is_same_v<T, ZoomClip>) {
                for (auto &dst : tl.zoomClips) {
                    if (dst.id == selection->id) {
                        ZoomClip c = src;
                        c.id = dst.id;
                        c.startTime = dst.startTime;
                        c.endTime = dst.endTime;
                        c.enterDuration = src.preferredEnterDuration.value_or(src.enterDuration);
                        c.exitDuration = src.preferredExitDuration.value_or(src.exitDuration);
                        c.preferredEnterDuration = c.enterDuration;
                        c.preferredExitDuration = c.exitDuration;
                        c.enterProgressOffset = 0.0;
                        c.exitProgressOffset = 0.0;
                        dst = c;
                        updated = true;
                        break;
                    }
                }
            } else if constexpr (std::is_same_v<T, ScreenMotionClip>) {
                for (auto &dst : tl.screenMotionClips) {
                    if (dst.id == selection->id) {
                        ScreenMotionClip c = src;
                        c.id = dst.id;
                        c.groupID = dst.groupID;
                        preservePlacement(dst.timing, c.timing);
                        dst = c;
                        updated = true;
                        break;
                    }
                }
            } else if constexpr (std::is_same_v<T, CameraMotionClip>) {
                for (auto &dst : tl.cameraMotionClips) {
                    if (dst.id == selection->id) {
                        CameraMotionClip c = src;
                        c.id = dst.id;
                        c.groupID = dst.groupID;
                        preservePlacement(dst.timing, c.timing);
                        dst = c;
                        updated = true;
                        break;
                    }
                }
            } else if constexpr (std::is_same_v<T, MosaicClip>) {
                for (auto &dst : tl.mosaicClips) {
                    if (dst.id == selection->id) {
                        MosaicClip c = src;
                        c.id = dst.id;
                        c.timing = dst.timing;
                        dst = c;
                        updated = true;
                        break;
                    }
                }
            } else if constexpr (std::is_same_v<T, StickerClip>) {
                for (auto &dst : tl.stickerClips) {
                    if (dst.id == selection->id) {
                        StickerClip c = src;
                        c.id = dst.id;
                        c.timing = dst.timing;
                        c.relativePath = dst.relativePath;
                        c.layerIndex = dst.layerIndex;
                        dst = c;
                        updated = true;
                        break;
                    }
                }
            }
        },
        copied->clip);

    if (!updated)
        return false;
    fitReturnBesideSuccessor(tl, selection, false,
                             store->project().motion.defaultZoomTransitionDuration);
    if (const auto cmd = ProjectCommand::replacing(store->project().timeline, tl))
        store->perform(*cmd, QStringLiteral("粘贴属性"));
    store->setSelection(selection);
    return true;
}

QVariantList EditorClipClipboard::availableAttributes() const {
    const auto copied = readCopied();
    if (!copied)
        return {};
    auto makeAttr = [](const QString &key, const QString &label) {
        return QVariantMap{{QStringLiteral("key"), key},
                           {QStringLiteral("label"), label},
                           {QStringLiteral("checked"), true}};
    };
    QVariantList out;
    std::visit(
        [&](const auto &c) {
            using T = std::decay_t<decltype(c)>;
            if constexpr (std::is_same_v<T, ZoomClip>) {
                out.push_back(makeAttr(QStringLiteral("scale"), QStringLiteral("放大倍率")));
                out.push_back(makeAttr(QStringLiteral("focus"), QStringLiteral("焦点位置")));
                out.push_back(makeAttr(QStringLiteral("optics"), QStringLiteral("景深与镜头质感")));
                out.push_back(makeAttr(QStringLiteral("easing"), QStringLiteral("缓动与过渡时长")));
            } else if constexpr (std::is_same_v<T, ScreenMotionClip>) {
                out.push_back(makeAttr(QStringLiteral("pose"), QStringLiteral("3D 姿态与位移")));
                out.push_back(makeAttr(QStringLiteral("optics"), QStringLiteral("景深与镜头质感")));
                out.push_back(makeAttr(QStringLiteral("easing"), QStringLiteral("缓动与过渡时长")));
            } else if constexpr (std::is_same_v<T, CameraMotionClip>) {
                out.push_back(makeAttr(QStringLiteral("layout"), QStringLiteral("位置与尺寸")));
                out.push_back(makeAttr(QStringLiteral("easing"), QStringLiteral("缓动与过渡时长")));
            } else if constexpr (std::is_same_v<T, MosaicClip>) {
                out.push_back(makeAttr(QStringLiteral("style"), QStringLiteral("效果样式与强度")));
                out.push_back(makeAttr(QStringLiteral("shape"), QStringLiteral("区域与圆角")));
                out.push_back(makeAttr(QStringLiteral("transition"), QStringLiteral("出入场动画")));
            } else if constexpr (std::is_same_v<T, StickerClip>) {
                out.push_back(makeAttr(QStringLiteral("position"), QStringLiteral("位置与缩放旋转")));
                out.push_back(makeAttr(QStringLiteral("appearance"), QStringLiteral("透明度、圆角与阴影")));
                out.push_back(makeAttr(QStringLiteral("animation"), QStringLiteral("出入场动效")));
            }
        },
        copied->clip);
    return out;
}

int EditorClipClipboard::pasteSelectedAttributes(EditorStore *store,
                                                 const QVector<EditorSelection> &targets,
                                                 const QStringList &attributeKeys) {
    if (!store || targets.isEmpty() || attributeKeys.isEmpty())
        return 0;
    const auto copied = readCopied();
    if (!copied)
        return 0;
    QSet<QString> keys(attributeKeys.cbegin(), attributeKeys.cend());
    const auto hasKey = [&](const char *k) { return keys.contains(QString::fromLatin1(k)); };

    store->commitInteraction();
    ProjectTimeline tl = store->project().timeline;
    int updatedCount = 0;
    QVector<EditorSelection> appliedTargets;

    for (const auto &target : targets) {
        if (!copied->supportsAttributes(target))
            continue;
        std::visit(
            [&](const auto &src) {
                using T = std::decay_t<decltype(src)>;
                if constexpr (std::is_same_v<T, ZoomClip>) {
                    for (auto &dst : tl.zoomClips) {
                        if (dst.id != target.id)
                            continue;
                        if (hasKey("scale")) {
                            dst.scale = src.scale;
                            dst.paceMode = src.paceMode;
                        }
                        if (hasKey("focus")) {
                            dst.focus = src.focus;
                            dst.origin = src.origin;
                        }
                        if (hasKey("optics")) {
                            dst.focusEffect = src.focusEffect;
                            dst.lens = src.lens;
                            dst.lensComponents = src.lensComponents;
                        }
                        if (hasKey("easing")) {
                            dst.easing = src.easing;
                            dst.customCurve = src.customCurve;
                            dst.enterDuration = src.preferredEnterDuration.value_or(src.enterDuration);
                            dst.exitDuration = src.preferredExitDuration.value_or(src.exitDuration);
                            dst.preferredEnterDuration = dst.enterDuration;
                            dst.preferredExitDuration = dst.exitDuration;
                            dst.enterProgressOffset = 0.0;
                            dst.exitProgressOffset = 0.0;
                        }
                        ++updatedCount;
                        appliedTargets.push_back(target);
                        break;
                    }
                } else if constexpr (std::is_same_v<T, ScreenMotionClip>) {
                    for (auto &dst : tl.screenMotionClips) {
                        if (dst.id != target.id)
                            continue;
                        if (hasKey("pose")) {
                            dst.target = src.target;
                            dst.origin = src.origin;
                        }
                        if (hasKey("optics")) {
                            dst.focusEffect = src.focusEffect;
                            dst.lens = src.lens;
                            dst.lensComponents = src.lensComponents;
                        }
                        if (hasKey("easing")) {
                            dst.timing.easing = src.timing.easing;
                            dst.timing.customCurve = src.timing.customCurve;
                            dst.timing.leadInDuration =
                                src.timing.preferredLeadInDuration.value_or(src.timing.leadInDuration);
                            dst.timing.returnDuration =
                                src.timing.preferredReturnDuration.value_or(src.timing.returnDuration);
                            dst.timing.preferredLeadInDuration = dst.timing.leadInDuration;
                            dst.timing.preferredReturnDuration = dst.timing.returnDuration;
                        }
                        ++updatedCount;
                        appliedTargets.push_back(target);
                        break;
                    }
                } else if constexpr (std::is_same_v<T, CameraMotionClip>) {
                    for (auto &dst : tl.cameraMotionClips) {
                        if (dst.id != target.id)
                            continue;
                        if (hasKey("layout")) {
                            dst.target = src.target;
                        }
                        if (hasKey("easing")) {
                            dst.timing.easing = src.timing.easing;
                            dst.timing.customCurve = src.timing.customCurve;
                            dst.timing.leadInDuration =
                                src.timing.preferredLeadInDuration.value_or(src.timing.leadInDuration);
                            dst.timing.returnDuration =
                                src.timing.preferredReturnDuration.value_or(src.timing.returnDuration);
                        }
                        ++updatedCount;
                        appliedTargets.push_back(target);
                        break;
                    }
                } else if constexpr (std::is_same_v<T, MosaicClip>) {
                    for (auto &dst : tl.mosaicClips) {
                        if (dst.id != target.id)
                            continue;
                        if (hasKey("style")) {
                            dst.style = src.style;
                            dst.intensity = src.intensity;
                            dst.spotlightDimming = src.spotlightDimming;
                        }
                        if (hasKey("shape")) {
                            dst.sourceRect = src.sourceRect;
                            dst.cornerRadius = src.cornerRadius;
                        }
                        if (hasKey("transition")) {
                            dst.transitionStyle = src.transitionStyle;
                            dst.transitionInDuration = src.transitionInDuration;
                            dst.transitionOutDuration = src.transitionOutDuration;
                        }
                        ++updatedCount;
                        appliedTargets.push_back(target);
                        break;
                    }
                } else if constexpr (std::is_same_v<T, StickerClip>) {
                    for (auto &dst : tl.stickerClips) {
                        if (dst.id != target.id)
                            continue;
                        if (hasKey("position")) {
                            dst.position = src.position;
                            dst.width = src.width;
                            dst.rotationDegrees = src.rotationDegrees;
                            dst.aboveCamera = src.aboveCamera;
                        }
                        if (hasKey("appearance")) {
                            dst.opacity = src.opacity;
                            dst.cornerRadius = src.cornerRadius;
                            dst.borderWidth = src.borderWidth;
                            dst.borderColor = src.borderColor;
                            dst.shadowOpacity = src.shadowOpacity;
                            dst.shadowRadius = src.shadowRadius;
                            dst.shadowOffsetX = src.shadowOffsetX;
                            dst.shadowOffsetY = src.shadowOffsetY;
                            dst.backdropBlur = src.backdropBlur;
                            dst.backdropBlurIncludesCamera = src.backdropBlurIncludesCamera;
                            dst.hidesScreen = src.hidesScreen;
                            dst.hidesCamera = src.hidesCamera;
                        }
                        if (hasKey("animation")) {
                            dst.animation = src.animation;
                            dst.animationCurve = src.animationCurve;
                            dst.exitAnimation = src.exitAnimation;
                            dst.enterDuration = src.enterDuration;
                            dst.exitDuration = src.exitDuration;
                        }
                        ++updatedCount;
                        appliedTargets.push_back(target);
                        break;
                    }
                }
            },
            copied->clip);
    }

    if (updatedCount == 0)
        return 0;
    for (const auto &applied : appliedTargets) {
        fitReturnBesideSuccessor(tl, applied, false,
                                 store->project().motion.defaultZoomTransitionDuration);
    }
    if (const auto cmd = ProjectCommand::replacing(store->project().timeline, tl))
        store->perform(*cmd, QStringLiteral("选择性粘贴属性"));
    return updatedCount;
}

std::optional<EditorPastedClipResult>
EditorClipClipboard::pasteClip(EditorStore *store, const EditorSessionContext &context,
                               double proposedTime, double outputDuration, double frameDuration,
                               double edgeTolerance) {
    if (!store)
        return std::nullopt;
    const auto copied = readCopied();
    if (!copied)
        return std::nullopt;
    store->commitInteraction();
    ProjectTimeline tl = store->project().timeline;
    const double length = copied->duration();

    QVector<std::pair<double, double>> intervals;
    bool exclusive = true;
    std::visit(
        [&](const auto &c) {
            using T = std::decay_t<decltype(c)>;
            if constexpr (std::is_same_v<T, ZoomClip>) {
                for (const auto &x : tl.zoomClips) intervals.push_back({x.startTime, x.endTime});
                exclusive = true;
            } else if constexpr (std::is_same_v<T, ScreenMotionClip>) {
                for (const auto &x : tl.screenMotionClips)
                    intervals.push_back({x.timing.startTime, x.timing.endTime()});
                exclusive = true;
            } else if constexpr (std::is_same_v<T, CameraMotionClip>) {
                for (const auto &x : tl.cameraMotionClips)
                    intervals.push_back({x.timing.startTime, x.timing.endTime()});
                exclusive = true;
            } else if constexpr (std::is_same_v<T, MosaicClip>) {
                for (const auto &x : tl.mosaicClips)
                    intervals.push_back({x.timing.startTime, x.timing.endTime()});
                exclusive = false;
            } else {
                for (const auto &x : tl.stickerClips)
                    intervals.push_back({x.timing.startTime, x.timing.endTime()});
                exclusive = false;
            }
        },
        copied->clip);

    const double time = chooseInsertionTime(intervals, exclusive, length, proposedTime,
                                            outputDuration, frameDuration, edgeTolerance);
    if (!std::isfinite(time) || !std::isfinite(length) || time < 0.0 || length <= 0.0 ||
        time + length > outputDuration + 1e-6) {
        throw EditorClipPasteError(
            "此位置到片尾的时长不足，无法粘贴完整片段。请选择更靠前的位置。");
    }

    const QString newId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    EditorSelection sel;
    std::visit(
        [&](const auto &src) {
            using T = std::decay_t<decltype(src)>;
            if constexpr (std::is_same_v<T, ZoomClip>) {
                requireSpace(time, length, intervals);
                ZoomClip c = src;
                c.id = newId;
                c.startTime = time;
                c.endTime = time + length;
                tl.zoomClips.push_back(c);
                std::stable_sort(tl.zoomClips.begin(), tl.zoomClips.end(),
                                 [](const ZoomClip &a, const ZoomClip &b) {
                                     return a.startTime < b.startTime;
                                 });
                sel = EditorSelection{EditorSelection::Kind::zoom, newId};
            } else if constexpr (std::is_same_v<T, ScreenMotionClip>) {
                requireSpace(time, length, intervals);
                ScreenMotionClip c = src;
                c.id = newId;
                c.groupID.reset();
                c.timing.startTime = time;
                tl.screenMotionClips.push_back(c);
                std::stable_sort(tl.screenMotionClips.begin(), tl.screenMotionClips.end(),
                                 [](const ScreenMotionClip &a, const ScreenMotionClip &b) {
                                     return a.timing.startTime < b.timing.startTime;
                                 });
                sel = EditorSelection{EditorSelection::Kind::screenMotion, newId};
            } else if constexpr (std::is_same_v<T, CameraMotionClip>) {
                if (!context.media.camera.has_value())
                    throw EditorClipPasteError("当前项目没有摄像头素材，无法粘贴摄像运动片段。");
                requireSpace(time, length, intervals);
                CameraMotionClip c = src;
                c.id = newId;
                c.groupID.reset();
                c.timing.startTime = time;
                tl.cameraMotionClips.push_back(c);
                std::stable_sort(tl.cameraMotionClips.begin(), tl.cameraMotionClips.end(),
                                 [](const CameraMotionClip &a, const CameraMotionClip &b) {
                                     return a.timing.startTime < b.timing.startTime;
                                 });
                sel = EditorSelection{EditorSelection::Kind::cameraMotion, newId};
            } else if constexpr (std::is_same_v<T, MosaicClip>) {
                MosaicClip c = src;
                c.id = newId;
                c.timing.startTime = time;
                tl.mosaicClips.push_back(c);
                sel = EditorSelection{EditorSelection::Kind::mosaic, newId};
            } else {
                StickerClip c = src;
                const QString srcPath = copied->stickerSourcePath;
                if (srcPath.isEmpty() || !QFileInfo::exists(srcPath))
                    throw EditorClipPasteError("复制的贴图源文件已不可用，请重新复制该贴图。");
                const QString dstPath = context.resources.resolve(c.relativePath);
                if (dstPath.isEmpty() ||
                    QDir::cleanPath(dstPath).compare(QDir::cleanPath(srcPath),
                                                     Qt::CaseInsensitive) != 0) {
                    if (!context.resources.session)
                        throw EditorClipPasteError("复制的贴图源文件已不可用，请重新复制该贴图。");
                    const auto imported = ProjectStore::importAsset(
                        srcPath, QStringLiteral("overlay"), *context.resources.session);
                    c.relativePath = imported.relativePath;
                }
                c.id = newId;
                c.timing.startTime = time;
                qint64 maxLayer = -1;
                for (const auto &existing : tl.stickerClips)
                    maxLayer = std::max(maxLayer, existing.layerIndex);
                c.layerIndex = maxLayer + 1;
                tl.stickerClips.push_back(c);
                sel = EditorSelection{EditorSelection::Kind::sticker, newId};
            }
        },
        copied->clip);

    fitReturnBesideSuccessor(tl, sel, true, store->project().motion.defaultZoomTransitionDuration);
    if (const auto cmd = ProjectCommand::replacing(store->project().timeline, tl))
        store->perform(*cmd, QStringLiteral("粘贴片段"));
    store->setSelection(sel);
    return EditorPastedClipResult{sel, time};
}

} // namespace dogsc
