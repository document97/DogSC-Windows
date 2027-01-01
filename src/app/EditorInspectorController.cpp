// Ports EditorInspectorView.swift, EditorBackgroundInspector.swift,
// EditorOverlayInspector.swift, EditorFocusEffectInspector.swift,
// MotionInspectorViews.swift, EditorInspectorMediaControls.swift,
// and EditorScenePresets.swift into a QML-facing controller.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "EditorInspectorController.h"
#include "AppLocalization.h"
#include "EditorPresentation.h"
#include "EditorWindowController.h"
#include "core/HtmlMotionEditing.h"
#include "core/InteractionSound.h"
#include "core/KeyboardHints.h"
#include "core/ProjectEditing.h"
#include "core/Timeline.h"
#include "core/TitleArtworkRenderer.h"
#include "platform/windows/CursorAssetLibrary.h"
#include "platform/windows/LiveDesktopWallpaperCapture.h"
#include "render/WebView2HtmlRenderer.h"
#include "storage/ProjectStore.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QUrl>
#include <QtConcurrent>
#include <algorithm>
#include <cmath>
#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#endif

namespace dogsc {
namespace {

QString trText(const char *source) {
    return QCoreApplication::translate("DogSC", source);
}

QString fmtTimecode(double seconds) {
    const double safe = std::max(std::isfinite(seconds) ? seconds : 0.0, 0.0);
    const int cs = std::max(int(std::floor(safe * 100.0)), 0);
    const int m = cs / 6000;
    const int s = (cs / 100) % 60;
    const int f = cs % 100;
    return QStringLiteral("%1:%2.%3")
        .arg(m)
        .arg(s, 2, 10, QLatin1Char('0'))
        .arg(f, 2, 10, QLatin1Char('0'));
}

QString fmtRate(double rate) {
    if (std::abs(std::round(rate) - rate) < 0.0001)
        return QString::number(int(std::round(rate))) + QStringLiteral("×");
    return QString::number(rate, 'f', 2).remove(QRegularExpression(QStringLiteral("\\.?0+$"))) +
           QStringLiteral("×");
}

QString screenFrameId(ScreenFrameStyle s) {
    switch (s) {
    case ScreenFrameStyle::none: return QStringLiteral("none");
    case ScreenFrameStyle::windowLight: return QStringLiteral("windowLight");
    case ScreenFrameStyle::windowDark: return QStringLiteral("windowDark");
    case ScreenFrameStyle::browserLight: return QStringLiteral("browserLight");
    case ScreenFrameStyle::browserDark: return QStringLiteral("browserDark");
    case ScreenFrameStyle::devicePhone: return QStringLiteral("devicePhone");
    case ScreenFrameStyle::deviceTablet: return QStringLiteral("deviceTablet");
    case ScreenFrameStyle::devicePhonePortrait: return QStringLiteral("devicePhonePortrait");
    case ScreenFrameStyle::devicePhoneLandscape: return QStringLiteral("devicePhoneLandscape");
    case ScreenFrameStyle::deviceTabletPortrait: return QStringLiteral("deviceTabletPortrait");
    case ScreenFrameStyle::deviceTabletLandscape: return QStringLiteral("deviceTabletLandscape");
    }
    return QStringLiteral("none");
}

ScreenFrameStyle screenFrameFromId(const QString &id) {
    if (id == QLatin1String("windowLight")) return ScreenFrameStyle::windowLight;
    if (id == QLatin1String("windowDark")) return ScreenFrameStyle::windowDark;
    if (id == QLatin1String("browserLight")) return ScreenFrameStyle::browserLight;
    if (id == QLatin1String("browserDark")) return ScreenFrameStyle::browserDark;
    if (id == QLatin1String("devicePhone")) return ScreenFrameStyle::devicePhone;
    if (id == QLatin1String("deviceTablet")) return ScreenFrameStyle::deviceTablet;
    if (id == QLatin1String("devicePhonePortrait")) return ScreenFrameStyle::devicePhonePortrait;
    if (id == QLatin1String("devicePhoneLandscape")) return ScreenFrameStyle::devicePhoneLandscape;
    if (id == QLatin1String("deviceTabletPortrait")) return ScreenFrameStyle::deviceTabletPortrait;
    if (id == QLatin1String("deviceTabletLandscape")) return ScreenFrameStyle::deviceTabletLandscape;
    return ScreenFrameStyle::none;
}

bool screenFrameHasToolbar(ScreenFrameStyle s) {
    return s == ScreenFrameStyle::windowLight || s == ScreenFrameStyle::windowDark ||
           s == ScreenFrameStyle::browserLight || s == ScreenFrameStyle::browserDark;
}

bool screenFrameIsBrowser(ScreenFrameStyle s) {
    return s == ScreenFrameStyle::browserLight || s == ScreenFrameStyle::browserDark;
}

QString cameraShapeId(CameraShape s) {
    switch (s) {
    case CameraShape::square: return QStringLiteral("square");
    case CameraShape::horizontal: return QStringLiteral("horizontal");
    case CameraShape::vertical: return QStringLiteral("vertical");
    case CameraShape::original: return QStringLiteral("original");
    case CameraShape::circle: return QStringLiteral("circle");
    }
    return QStringLiteral("square");
}

CameraShape cameraShapeFromId(const QString &id) {
    if (id == QLatin1String("horizontal")) return CameraShape::horizontal;
    if (id == QLatin1String("vertical")) return CameraShape::vertical;
    if (id == QLatin1String("original")) return CameraShape::original;
    if (id == QLatin1String("circle")) return CameraShape::circle;
    return CameraShape::square;
}

QString openingPresetId(OpeningSequencePreset p) {
    switch (p) {
    case OpeningSequencePreset::converge: return QStringLiteral("converge");
    case OpeningSequencePreset::sideSlide: return QStringLiteral("sideSlide");
    case OpeningSequencePreset::light3D: return QStringLiteral("light3D");
    }
    return QStringLiteral("light3D");
}

OpeningSequencePreset openingPresetFromId(const QString &id) {
    if (id == QLatin1String("converge")) return OpeningSequencePreset::converge;
    if (id == QLatin1String("sideSlide")) return OpeningSequencePreset::sideSlide;
    return OpeningSequencePreset::light3D;
}

QString motionCurveId(ElementMotionCurve c) {
    switch (c) {
    case ElementMotionCurve::smooth: return QStringLiteral("smooth");
    case ElementMotionCurve::swift: return QStringLiteral("swift");
    case ElementMotionCurve::gentle: return QStringLiteral("gentle");
    }
    return QStringLiteral("swift");
}

ElementMotionCurve motionCurveFromId(const QString &id) {
    if (id == QLatin1String("smooth")) return ElementMotionCurve::smooth;
    if (id == QLatin1String("gentle")) return ElementMotionCurve::gentle;
    return ElementMotionCurve::swift;
}

QString openingElementId(OpeningSequenceElement e) {
    switch (e) {
    case OpeningSequenceElement::screen: return QStringLiteral("screen");
    case OpeningSequenceElement::camera: return QStringLiteral("camera");
    case OpeningSequenceElement::stickers: return QStringLiteral("stickers");
    }
    return QStringLiteral("screen");
}

OpeningSequenceElement openingElementFromId(const QString &id) {
    if (id == QLatin1String("camera")) return OpeningSequenceElement::camera;
    if (id == QLatin1String("stickers")) return OpeningSequenceElement::stickers;
    return OpeningSequenceElement::screen;
}

QString openingElementLabel(OpeningSequenceElement e) {
    switch (e) {
    case OpeningSequenceElement::screen: return trText("屏幕画面");
    case OpeningSequenceElement::camera: return trText("摄像头");
    case OpeningSequenceElement::stickers: return trText("贴图");
    }
    return {};
}

QString openingElementIcon(OpeningSequenceElement e) {
    switch (e) {
    case OpeningSequenceElement::screen: return QStringLiteral("monitor");
    case OpeningSequenceElement::camera: return QStringLiteral("video");
    case OpeningSequenceElement::stickers: return QStringLiteral("image");
    }
    return QStringLiteral("monitor");
}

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

StickerAnimationPreset stickerAnimFromId(const QString &id) {
    if (id == QLatin1String("none")) return StickerAnimationPreset::none;
    if (id == QLatin1String("fade")) return StickerAnimationPreset::fade;
    if (id == QLatin1String("slideLeft")) return StickerAnimationPreset::slideLeft;
    if (id == QLatin1String("slideRight")) return StickerAnimationPreset::slideRight;
    if (id == QLatin1String("slideUp")) return StickerAnimationPreset::slideUp;
    if (id == QLatin1String("slideDown")) return StickerAnimationPreset::slideDown;
    if (id == QLatin1String("slideTopLeft")) return StickerAnimationPreset::slideTopLeft;
    if (id == QLatin1String("slideTopRight")) return StickerAnimationPreset::slideTopRight;
    if (id == QLatin1String("slideBottomLeft")) return StickerAnimationPreset::slideBottomLeft;
    if (id == QLatin1String("slideBottomRight")) return StickerAnimationPreset::slideBottomRight;
    return StickerAnimationPreset::pop;
}

QString clickStyleId(CursorClickEffectStyle s) {
    switch (s) {
    case CursorClickEffectStyle::none: return QStringLiteral("none");
    case CursorClickEffectStyle::ripple: return QStringLiteral("ripple");
    case CursorClickEffectStyle::glow: return QStringLiteral("glow");
    case CursorClickEffectStyle::pulse: return QStringLiteral("pulse");
    case CursorClickEffectStyle::burst: return QStringLiteral("burst");
    }
    return QStringLiteral("ripple");
}

CursorClickEffectStyle clickStyleFromId(const QString &id) {
    if (id == QLatin1String("none")) return CursorClickEffectStyle::none;
    if (id == QLatin1String("glow")) return CursorClickEffectStyle::glow;
    if (id == QLatin1String("pulse")) return CursorClickEffectStyle::pulse;
    if (id == QLatin1String("burst")) return CursorClickEffectStyle::burst;
    return CursorClickEffectStyle::ripple;
}

QString cursorMotionId(CursorMotionStyle s) {
    switch (s) {
    case CursorMotionStyle::smooth: return QStringLiteral("smooth");
    case CursorMotionStyle::medium: return QStringLiteral("medium");
    case CursorMotionStyle::rapid: return QStringLiteral("rapid");
    case CursorMotionStyle::none: return QStringLiteral("none");
    }
    return QStringLiteral("smooth");
}

CursorMotionStyle cursorMotionFromId(const QString &id) {
    if (id == QLatin1String("medium")) return CursorMotionStyle::medium;
    if (id == QLatin1String("rapid")) return CursorMotionStyle::rapid;
    if (id == QLatin1String("none")) return CursorMotionStyle::none;
    return CursorMotionStyle::smooth;
}

QString focusTargetId(FocusEffectTarget t) {
    switch (t) {
    case FocusEffectTarget::animation: return QStringLiteral("animation");
    case FocusEffectTarget::pointer: return QStringLiteral("pointer");
    case FocusEffectTarget::fixed: return QStringLiteral("fixed");
    }
    return QStringLiteral("animation");
}

FocusEffectTarget focusTargetFromId(const QString &id) {
    if (id == QLatin1String("pointer")) return FocusEffectTarget::pointer;
    if (id == QLatin1String("fixed")) return FocusEffectTarget::fixed;
    return FocusEffectTarget::animation;
}

EditorInteractionCommandScope scopeFromName(const QString &name) {
    if (name == QLatin1String("canvas")) return EditorInteractionCommandScope::canvas;
    if (name == QLatin1String("camera")) return EditorInteractionCommandScope::camera;
    if (name == QLatin1String("audio")) return EditorInteractionCommandScope::audio;
    if (name == QLatin1String("cursor")) return EditorInteractionCommandScope::cursor;
    if (name == QLatin1String("motion")) return EditorInteractionCommandScope::motion;
    if (name == QLatin1String("project")) return EditorInteractionCommandScope::project;
    return EditorInteractionCommandScope::selection;
}

double maxDurationAfterMotion(const QString &clipId, const QVector<std::pair<QString, TransitionTiming>> &clips,
                              double fallback) {
    std::optional<TransitionTiming> current;
    for (const auto &c : clips) {
        if (c.first == clipId) {
            current = c.second;
            break;
        }
    }
    if (!current)
        return std::max(fallback, 0.08);
    double nextStart = std::numeric_limits<double>::infinity();
    for (const auto &c : clips) {
        if (c.first == clipId)
            continue;
        if (c.second.startTime > current->startTime + 1e-6 && c.second.startTime < nextStart)
            nextStart = c.second.startTime;
    }
    if (!std::isfinite(nextStart))
        return std::max(std::max(fallback, current->duration), 0.08);
    return std::max(nextStart - current->startTime, 0.08);
}

QString normalizedWallpaperPath(const QString &path) {
    if (path.isEmpty())
        return {};
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath()).toLower();
}

} // namespace

EditorInspectorController::EditorInspectorController(EditorWindowController *owner,
                                                     AppPreferences *preferences,
                                                     EditorStylePresetStore presetStore,
                                                     SystemWallpaperRoots wallpaperRoots,
                                                     QObject *parent)
    : QObject(parent), m_owner(owner), m_preferences(preferences),
      m_wallpapers(std::make_unique<SystemWallpaperCatalog>(std::move(wallpaperRoots), this)),
      m_presetStore(std::move(presetStore)) {
    connect(this, &EditorInspectorController::stateChanged, this, [this] {
        m_hasCachedPlaybackState = false;
        emit primarySegmentChanged();
        emit cameraSyncChanged();
        emit audioChanged();
    });
    connect(m_wallpapers.get(), &SystemWallpaperCatalog::changed, this, [this] {
        emit wallpapersChanged();
        emit stateChanged();
    });
    m_presets = m_presetStore.load();
    m_defaultPresetId = m_presetStore.defaultPresetId().value_or(QString{});
    m_cameraLayoutPresets = m_presetStore.loadCameraLayoutPresets();
}

EditorInspectorController::~EditorInspectorController() {
    unbind();
}

void EditorInspectorController::bind(EditorStore *store, EditorMediaSession *media,
                                     EditorPlaybackController *playback,
                                     EditorTimelineController *timeline, QString packagePath) {
    unbind();
    m_store = store;
    m_media = media;
    m_playback = playback;
    m_timeline = timeline;
    m_packagePath = std::move(packagePath);
    m_activePresetId.clear();
    m_activePresetSnapshot.reset();
    if (m_store) {
        connect(m_store, &EditorStore::previewChanged, this,
                &EditorInspectorController::notifyProjectOrSelectionChanged);
        connect(m_store, &EditorStore::committed, this, [this] {
            notifyProjectOrSelectionChanged();
            emit presetsChanged();
        });
        connect(m_store, &EditorStore::selectionChanged, this, [this] {
            syncSubNavigationWithSelection();
            emit stateChanged();
        });
    }
    if (m_media) {
        connect(m_media, &EditorMediaSession::stateChanged, this,
                &EditorInspectorController::stateChanged);
    }
    if (m_playback) {
        connect(m_playback, &EditorPlaybackController::timelineChanged, this,
                [this](const EditorPlaybackTimelineSnapshot &) { onPlaybackTimeChanged(); });
    }
    if (m_timeline) {
        connect(m_timeline, &EditorTimelineController::selectionOrTimeChanged, this, [this] {
            if (m_timeline && m_timeline->isNotifyingPlaybackTime())
                return;
            emit stateChanged();
        });
    }
    if (m_timeline) {
        connect(m_timeline, &EditorTimelineController::visibilityChanged, this,
                &EditorInspectorController::stateChanged);
        connect(m_timeline, &EditorTimelineController::timelineChanged, this,
                &EditorInspectorController::stateChanged);
    }
    syncSubNavigationWithSelection();
    syncBackgroundTabWithProject();
    emit stateChanged();
    emit navChanged();
    emit presetsChanged();
}

void EditorInspectorController::unbind() {
    stopInteractionSoundAudition();
    if (m_store)
        disconnect(m_store, nullptr, this, nullptr);
    if (m_media)
        disconnect(m_media, nullptr, this, nullptr);
    if (m_playback)
        disconnect(m_playback, nullptr, this, nullptr);
    if (m_timeline)
        disconnect(m_timeline, nullptr, this, nullptr);
    m_store = nullptr;
    m_media = nullptr;
    m_playback = nullptr;
    m_timeline = nullptr;
    m_packagePath.clear();
    m_hasCachedPlaybackState = false;
}

void EditorInspectorController::onPlaybackTimeChanged() {
    const double pt = playbackTime();
    const auto *p = previewProject();
    const auto *plan = m_media ? m_media->mediaPlan() : nullptr;

    bool nextPrimaryCanSplit = false;
    bool nextAudioOutsideSeg = false;
    if (const auto segId = selectedPrimarySegmentId(); segId && plan) {
        const double fps = std::max(double(p ? p->capture.captureFrameRate : 60), 1.0);
        const double frameDur = 1.0 / fps;
        const auto &segs = plan->timeline.segments();
        for (const auto &seg : segs) {
            if (seg.id == *segId) {
                nextPrimaryCanSplit =
                    (pt - seg.outputStart >= frameDur) && (seg.outputEnd() - pt >= frameDur);
                nextAudioOutsideSeg =
                    (pt < seg.outputStart - 0.001 || pt >= seg.outputEnd() + 0.001);
                break;
            }
        }
    }

    bool nextCamHasSourceTime = m_cachedCamSyncHasSourceTime;
    bool nextCamHasAnchor = m_cachedCamSyncHasAnchor;
    int nextCamTotalMs = m_cachedCamSyncTotalMs;
    const bool trackCameraSync = (activePanel() == QLatin1String("camera"));
    if (trackCameraSync) {
        const auto ref = (p && p->media && p->media->camera) ? p->media->camera : std::nullopt;
        const double offset = ref ? ref->startOffset : 0.0;
        const QVector<SyncAnchor> anchors = ref ? ref->syncAnchors : QVector<SyncAnchor>{};
        std::optional<double> srcTime;
        if (plan)
            srcTime = plan->timeline.sourceTime(pt);
        const double camFps =
            (m_media && m_media->inventories().camera.videoFrameRate.has_value())
                ? std::max(*m_media->inventories().camera.videoFrameRate, 1.0)
                : 25.0;
        const double tol = std::max(0.5 / camFps, 0.020);
        double anchorOffset = 0.0;
        bool hasAtPlayhead = false;
        if (srcTime) {
            anchorOffset = MediaSyncAnchorCurve(anchors).offset(*srcTime);
            for (const auto &a : anchors) {
                if (std::abs(a.sourceTime - *srcTime) <= tol) {
                    hasAtPlayhead = true;
                    break;
                }
            }
        }
        nextCamHasSourceTime = srcTime.has_value();
        nextCamHasAnchor = hasAtPlayhead;
        nextCamTotalMs = int(std::lround((offset + anchorOffset) * 1000.0));
    }

    const bool wasCached = m_hasCachedPlaybackState;
    const bool primaryChanged = !wasCached || (nextPrimaryCanSplit != m_cachedPrimaryCanSplit);
    const bool audioOutsideChanged = !wasCached || (nextAudioOutsideSeg != m_cachedAudioOutsideSeg);
    const bool camChanged = trackCameraSync &&
                            (!wasCached || nextCamHasSourceTime != m_cachedCamSyncHasSourceTime ||
                             nextCamHasAnchor != m_cachedCamSyncHasAnchor ||
                             nextCamTotalMs != m_cachedCamSyncTotalMs);

    m_cachedPrimaryCanSplit = nextPrimaryCanSplit;
    m_cachedAudioOutsideSeg = nextAudioOutsideSeg;
    if (trackCameraSync) {
        m_cachedCamSyncHasSourceTime = nextCamHasSourceTime;
        m_cachedCamSyncHasAnchor = nextCamHasAnchor;
        m_cachedCamSyncTotalMs = nextCamTotalMs;
    }
    m_hasCachedPlaybackState = true;

    if (primaryChanged)
        emit primarySegmentChanged();
    if (audioOutsideChanged)
        emit audioChanged();
    if (camChanged)
        emit cameraSyncChanged();
}

void EditorInspectorController::notifyProjectOrSelectionChanged() {
    syncBackgroundTabWithProject();
    emit stateChanged();
}

const RecorderProject *EditorInspectorController::previewProject() const {
    return m_store ? &m_store->previewProject() : nullptr;
}

const RecorderProject *EditorInspectorController::committedProject() const {
    return m_store ? &m_store->project() : nullptr;
}

double EditorInspectorController::fullSourceDuration() const {
    return m_timeline ? m_timeline->fullSourceDuration() : 0.0;
}

double EditorInspectorController::outputDuration() const {
    return m_media ? m_media->outputDuration() : 0.0;
}

double EditorInspectorController::playbackTime() const {
    return m_playback ? m_playback->outputTime() : 0.0;
}

std::optional<QString> EditorInspectorController::selectedPrimarySegmentId() const {
    if (!m_store)
        return std::nullopt;
    const auto sel = m_store->selection();
    if (sel && sel->kind == EditorSelection::Kind::primarySegment)
        return sel->id;
    return std::nullopt;
}

void EditorInspectorController::syncSubNavigationWithSelection() {
    if (!m_store)
        return;
    const auto sel = m_store->selection();
    if (!sel)
        return;
    bool changed = false;
    switch (sel->kind) {
    case EditorSelection::Kind::screen:
        if (m_frameSubTab != QLatin1String("layout")) {
            m_frameSubTab = QStringLiteral("layout");
            changed = true;
        }
        break;
    case EditorSelection::Kind::screenMotionTrack:
    case EditorSelection::Kind::screenMotion:
        if (m_motionMode != QLatin1String("screen3D")) {
            m_motionMode = QStringLiteral("screen3D");
            changed = true;
        }
        break;
    case EditorSelection::Kind::zoomTrack:
    case EditorSelection::Kind::zoom:
        if (m_motionMode != QLatin1String("zoom")) {
            m_motionMode = QStringLiteral("zoom");
            changed = true;
        }
        break;
    default:
        break;
    }
    if (changed)
        emit navChanged();
}

void EditorInspectorController::syncBackgroundTabWithProject() {
    const auto *p = previewProject();
    if (!p)
        return;
    QString next;
    switch (p->canvas.backgroundSource.kind) {
    case BackgroundSource::Kind::systemImage:
    case BackgroundSource::Kind::systemVideo:
        next = QStringLiteral("wallpaper");
        break;
    case BackgroundSource::Kind::pattern:
        next = QStringLiteral("pattern");
        break;
    case BackgroundSource::Kind::dynamicFlow:
        next = QStringLiteral("dynamic");
        break;
    case BackgroundSource::Kind::projectImage:
    case BackgroundSource::Kind::projectVideo:
        next = QStringLiteral("image");
        break;
    }
    if (!next.isEmpty() && next != m_backgroundTab) {
        m_backgroundTab = next;
        emit navChanged();
    }
}

QString EditorInspectorController::headerTitle() const {
    if (m_owner && m_owner->isCropping())
        return trText("裁切");
    const QString tab = m_owner ? m_owner->selectedInspector() : QStringLiteral("frame");
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (sel && sel->kind == EditorSelection::Kind::primarySegment && tab != QLatin1String("frame")) {
        if (tab == QLatin1String("audio")) return trText("声音");
        if (tab == QLatin1String("opening")) return trText("开场");
        if (tab == QLatin1String("zoom")) return trText("运镜");
        if (tab == QLatin1String("cursor")) return trText("光标");
        if (tab == QLatin1String("camera")) return trText("摄像头");
    }
    if (tab == QLatin1String("opening") &&
        (!sel || sel->kind == EditorSelection::Kind::canvas))
        return trText("开场");
    if (sel) {
        switch (sel->kind) {
        case EditorSelection::Kind::canvas: return trText("画面");
        case EditorSelection::Kind::screen: return trText("屏幕素材");
        case EditorSelection::Kind::primarySegment: return trText("片段");
        case EditorSelection::Kind::zoomTrack:
        case EditorSelection::Kind::zoom:
        case EditorSelection::Kind::screenMotionTrack:
        case EditorSelection::Kind::screenMotion: return trText("运镜");
        case EditorSelection::Kind::cursor: return trText("光标");
        case EditorSelection::Kind::camera:
        case EditorSelection::Kind::cameraMotion: return trText("摄像头");
        case EditorSelection::Kind::audio: return trText("声音");
        case EditorSelection::Kind::crop: return trText("裁切");
        case EditorSelection::Kind::mosaic: {
            if (const auto *p = previewProject()) {
                for (const auto &c : p->timeline.mosaicClips) {
                    if (c.id == sel->id)
                        return c.style == MosaicEffectStyle::spotlight ? trText("突出") : trText("柔化");
                }
            }
            return trText("区域效果");
        }
        case EditorSelection::Kind::sticker: return trText("贴图");
        case EditorSelection::Kind::videoClip: return trText("画中画视频");
        case EditorSelection::Kind::audioClip: return trText("音频片段");
        case EditorSelection::Kind::subtitle: return trText("字幕");
        case EditorSelection::Kind::animation: return trText("动效卡片");
        }
    }
    if (tab == QLatin1String("opening")) return trText("开场");
    if (tab == QLatin1String("zoom")) return trText("运镜");
    if (tab == QLatin1String("cursor")) return trText("光标");
    if (tab == QLatin1String("camera")) return trText("摄像头");
    if (tab == QLatin1String("audio")) return trText("声音");
    return trText("画面");
}

QString EditorInspectorController::headerScope() const {
    if (m_owner && m_owner->isCropping())
        return trText("屏幕素材");
    const QString tab = m_owner ? m_owner->selectedInspector() : QStringLiteral("frame");
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (tab == QLatin1String("audio") && sel && sel->kind == EditorSelection::Kind::primarySegment) {
        const auto info = primarySegmentMap();
        if (info.value(QStringLiteral("exists")).toBool())
            return trText("第 %1 段").arg(info.value(QStringLiteral("index")).toInt() + 1);
    }
    if (tab == QLatin1String("opening") &&
        (!sel || sel->kind == EditorSelection::Kind::canvas))
        return trText("全片");
    if (sel) {
        switch (sel->kind) {
        case EditorSelection::Kind::canvas: return trText("全片");
        case EditorSelection::Kind::screen: return trText("全片基础布局");
        case EditorSelection::Kind::primarySegment: return trText("当前片段");
        case EditorSelection::Kind::zoomTrack: return trText("缩放");
        case EditorSelection::Kind::zoom: return trText("缩放片段");
        case EditorSelection::Kind::screenMotionTrack: return trText("屏幕 3D");
        case EditorSelection::Kind::screenMotion: return trText("屏幕 3D 片段");
        case EditorSelection::Kind::cursor: return trText("全片");
        case EditorSelection::Kind::camera: return trText("全片基础布局");
        case EditorSelection::Kind::cameraMotion: return trText("动画目标");
        case EditorSelection::Kind::audio: return trText("全片");
        case EditorSelection::Kind::crop: return trText("屏幕素材");
        case EditorSelection::Kind::mosaic: return trText("选中区域");
        case EditorSelection::Kind::sticker: return trText("选中图片");
        case EditorSelection::Kind::videoClip: return trText("画中画视频");
        case EditorSelection::Kind::audioClip: return trText("音频片段");
        case EditorSelection::Kind::subtitle: return trText("字幕片段");
        case EditorSelection::Kind::animation: return trText("动效叠加");
        }
    }
    return trText("全片");
}

QString EditorInspectorController::activePanel() const {
    if (m_owner && m_owner->isCropping())
        return QStringLiteral("crop");
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    const QString tab = m_owner ? m_owner->selectedInspector() : QStringLiteral("frame");
    if (sel && sel->kind == EditorSelection::Kind::mosaic)
        return QStringLiteral("mosaic");
    if (sel && sel->kind == EditorSelection::Kind::sticker)
        return QStringLiteral("sticker");
    if (sel && sel->kind == EditorSelection::Kind::videoClip)
        return QStringLiteral("videoClip");
    if (sel && sel->kind == EditorSelection::Kind::audioClip)
        return QStringLiteral("audioClip");
    if (sel && sel->kind == EditorSelection::Kind::subtitle)
        return QStringLiteral("subtitle");
    if (sel && sel->kind == EditorSelection::Kind::animation)
        return QStringLiteral("animation");
    if (sel && sel->kind == EditorSelection::Kind::primarySegment && tab == QLatin1String("frame"))
        return QStringLiteral("primarySegment");
    return tab;
}

bool EditorInspectorController::showsFrameSubNav() const {
    if (!m_owner || m_owner->isCropping())
        return false;
    if (m_owner->selectedInspector() != QLatin1String("frame"))
        return false;
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    return !sel || sel->kind == EditorSelection::Kind::canvas ||
           sel->kind == EditorSelection::Kind::screen;
}

void EditorInspectorController::setFrameSubTab(const QString &tab) {
    if (tab != QLatin1String("background") && tab != QLatin1String("layout") &&
        tab != QLatin1String("mockup") && tab != QLatin1String("effects"))
        return;
    if (m_frameSubTab == tab)
        return;
    m_frameSubTab = tab;
    if (tab == QLatin1String("background"))
        loadWallpapersIfNeeded();
    emit navChanged();
    emit stateChanged();
}

void EditorInspectorController::setMotionMode(const QString &mode) {
    if (mode != QLatin1String("zoom") && mode != QLatin1String("screen3D"))
        return;
    if (m_motionMode != mode) {
        m_motionMode = mode;
        emit navChanged();
    }
    if (!m_store)
        return;
    const auto sel = m_store->selection();
    if (mode == QLatin1String("zoom")) {
        if (!sel || (sel->kind != EditorSelection::Kind::zoom &&
                     sel->kind != EditorSelection::Kind::zoomTrack))
            m_store->setSelection(EditorSelection{EditorSelection::Kind::zoomTrack});
    } else {
        if (!sel || (sel->kind != EditorSelection::Kind::screenMotion &&
                     sel->kind != EditorSelection::Kind::screenMotionTrack))
            m_store->setSelection(EditorSelection{EditorSelection::Kind::screenMotionTrack});
    }
}

void EditorInspectorController::setBackgroundTab(const QString &tab) {
    if (tab != QLatin1String("wallpaper") && tab != QLatin1String("pattern") &&
        tab != QLatin1String("dynamic") && tab != QLatin1String("image"))
        return;
    if (m_backgroundTab == tab)
        return;
    m_backgroundTab = tab;
    if (tab == QLatin1String("wallpaper"))
        loadWallpapersIfNeeded();
    emit navChanged();
}

bool EditorInspectorController::showsBackgroundBlurFooter() const {
    if (!showsFrameSubNav() || m_frameSubTab != QLatin1String("background"))
        return false;
    const auto *p = previewProject();
    if (!p)
        return false;
    const auto k = p->canvas.backgroundSource.kind;
    return k == BackgroundSource::Kind::systemImage || k == BackgroundSource::Kind::systemVideo ||
           k == BackgroundSource::Kind::projectImage || k == BackgroundSource::Kind::projectVideo;
}

QVariantMap EditorInspectorController::cropInfo() const {
    const auto *p = previewProject();
    const QSizeF px = m_owner ? m_owner->sourcePixelSize() : QSizeF(1920, 1080);
    const double w = std::max(px.width(), 1.0);
    const double h = std::max(px.height(), 1.0);
    const NormalizedCrop crop = p ? p->canvas.crop.clamped() : NormalizedCrop{};
    const double left = crop.x;
    const double right = std::max(1.0 - (crop.x + crop.width), 0.0);
    const double top = crop.y;
    const double bottom = std::max(1.0 - (crop.y + crop.height), 0.0);
    const double minX = std::clamp(24.0 / w, 0.001, 0.5);
    const double minY = std::clamp(24.0 / h, 0.001, 0.5);
    const int leftPx = std::max(int(std::lround(left * w)), 0);
    const int rightPx = std::max(int(std::lround(right * w)), 0);
    const int topPx = std::max(int(std::lround(top * h)), 0);
    const int bottomPx = std::max(int(std::lround(bottom * h)), 0);
    const int croppedW = std::max(int(std::lround(crop.width * w)), 1);
    const int croppedH = std::max(int(std::lround(crop.height * h)), 1);
    return QVariantMap{
        {QStringLiteral("leftPx"), leftPx},
        {QStringLiteral("rightPx"), rightPx},
        {QStringLiteral("topPx"), topPx},
        {QStringLiteral("bottomPx"), bottomPx},
        {QStringLiteral("maxLeftPx"), std::max(int(std::floor((1.0 - right - minX) * w)), 0)},
        {QStringLiteral("maxRightPx"), std::max(int(std::floor((1.0 - left - minX) * w)), 0)},
        {QStringLiteral("maxTopPx"), std::max(int(std::floor((1.0 - bottom - minY) * h)), 0)},
        {QStringLiteral("maxBottomPx"), std::max(int(std::floor((1.0 - top - minY) * h)), 0)},
        {QStringLiteral("sizeText"), QStringLiteral("%1 × %2 px").arg(croppedW).arg(croppedH)},
    };
}

QVariantMap EditorInspectorController::canvasMap() const {
    const auto *p = previewProject();
    const CanvasStyle c = p ? p->canvas : CanvasStyle{};
    const auto defaults = screenFrameDefaults(c.screenFrame);
    QString bgKind = QStringLiteral("pattern");
    switch (c.backgroundSource.kind) {
    case BackgroundSource::Kind::pattern: bgKind = QStringLiteral("pattern"); break;
    case BackgroundSource::Kind::dynamicFlow: bgKind = QStringLiteral("dynamic"); break;
    case BackgroundSource::Kind::systemImage: bgKind = QStringLiteral("systemImage"); break;
    case BackgroundSource::Kind::systemVideo: bgKind = QStringLiteral("systemVideo"); break;
    case BackgroundSource::Kind::projectImage: bgKind = QStringLiteral("projectImage"); break;
    case BackgroundSource::Kind::projectVideo: bgKind = QStringLiteral("projectVideo"); break;
    }
    return QVariantMap{
        {QStringLiteral("backgroundKind"), bgKind},
        {QStringLiteral("backgroundValue"), c.backgroundSource.value},
        {QStringLiteral("usesWallpaperMedia"),
         c.backgroundSource.isImage() || c.backgroundSource.isVideo()},
        {QStringLiteral("padding"), c.padding},
        {QStringLiteral("cornerRadius"),
         c.screenFrame == ScreenFrameStyle::none
             ? c.cornerRadius
             : c.screenFrameContentCornerRadius.value_or(defaults.contentRadius)},
        {QStringLiteral("borderWidth"), c.borderWidth},
        {QStringLiteral("borderColor"), c.borderColor.hexString()},
        {QStringLiteral("insetOpacity"), c.insetOpacity},
        {QStringLiteral("shadowStrength"), c.shadowStrength},
        {QStringLiteral("backgroundBlur"), c.backgroundBlur},
        {QStringLiteral("contentX"), c.contentPosition.x},
        {QStringLiteral("contentY"), c.contentPosition.y},
        {QStringLiteral("contentScale"), c.contentScale},
        {QStringLiteral("patternScale"), c.patternScale},
        {QStringLiteral("patternOpacity"), c.patternOpacity},
        {QStringLiteral("screenFrame"), screenFrameId(c.screenFrame)},
        {QStringLiteral("hasScreenFrame"), c.screenFrame != ScreenFrameStyle::none},
        {QStringLiteral("hasScreenFrameToolbar"), screenFrameHasToolbar(c.screenFrame)},
        {QStringLiteral("isBrowserFrame"), screenFrameIsBrowser(c.screenFrame)},
        {QStringLiteral("screenFrameScale"), c.screenFrameScale},
        {QStringLiteral("screenFrameToolbarScale"), c.screenFrameToolbarScale},
        {QStringLiteral("screenFrameOuterCornerRadius"),
         c.screenFrameOuterCornerRadius.value_or(defaults.outerRadius)},
        {QStringLiteral("screenFrameTitle"), c.screenFrameTitle},
        {QStringLiteral("screenFrameBrowserAddress"), c.screenFrameBrowserAddress},
        {QStringLiteral("pictureLook"), PictureColor::lookId(c.pictureColor.look)},
        {QStringLiteral("pictureSaturation"), c.pictureColor.saturation},
        {QStringLiteral("pictureBrightness"), c.pictureColor.brightness},
        {QStringLiteral("pictureContrast"), c.pictureColor.contrast},
        {QStringLiteral("pictureWarmth"), c.pictureColor.warmth},
        {QStringLiteral("pictureColorIsNeutral"), c.pictureColor.isNeutral()},
        {QStringLiteral("lensScope"), screenEffectScopeId(c.lens.editingScope())},
        {QStringLiteral("lensDepth"), c.lens.depth},
        {QStringLiteral("lensDiagonalFocus"), c.lens.usesDiagonalFocus},
        {QStringLiteral("lensFocusDirection"), c.lens.focusDirection},
        {QStringLiteral("lensFocusAngle"), c.lens.focusAngle},
        {QStringLiteral("lensVignette"), c.lens.vignette},
        {QStringLiteral("lensMotionBlur"), c.lens.motionBlur},
        {QStringLiteral("lensMotionBlurStrength"), c.lens.motionBlurStrength},
        {QStringLiteral("lensTexture"),
         c.lens.texture ? lensTextureId(*c.lens.texture) : QStringLiteral("none")},
        {QStringLiteral("lensTextureStrength"), c.lens.textureStrength},
        {QStringLiteral("lensScanlineStrength"), c.lens.scanlineStrength},
        {QStringLiteral("lensHasEffects"), !c.lens.isDefault()},
        {QStringLiteral("screenEffectClips"), [&]() {
             QVariantList clips;
             if (p) {
                 for (const auto &clip : p->timeline.screenEffectClips) {
                     clips.append(QVariantMap{
                         {QStringLiteral("id"), clip.id},
                         {QStringLiteral("startTime"), clip.startTime},
                         {QStringLiteral("duration"), clip.duration},
                         {QStringLiteral("texture"), clip.lens.texture
                                                        ? lensTextureId(*clip.lens.texture)
                                                        : QStringLiteral("none")},
                         {QStringLiteral("depth"), clip.lens.depth},
                         {QStringLiteral("vignette"), clip.lens.vignette},
                         {QStringLiteral("rangeText"),
                          QStringLiteral("%1s – %2s")
                              .arg(clip.startTime, 0, 'f', 1)
                              .arg(clip.endTime(), 0, 'f', 1)},
                     });
                 }
             }
             return clips;
         }()},
    };
}

QVariantList EditorInspectorController::builtInSceneLooksList() const {
    QVariantList out;
    for (const auto &look : builtInSceneLooks()) {
        out.append(QVariantMap{
            {QStringLiteral("id"), look.key},
            {QStringLiteral("title"), look.title},
            {QStringLiteral("uuid"), look.presetUuid},
        });
    }
    return out;
}

QVariantList EditorInspectorController::groupListToVariant(
    const QVector<SystemWallpaperGroup> &groups) const {
    QVariantList out;
    const QString selNorm = normalizedWallpaperPath(selectedWallpaperPath());
    for (const auto &g : groups) {
        const auto pref = g.preferredAsset();
        if (!pref)
            continue;
        bool isSelected = false;
        QVariantList variants;
        for (const auto &a : g.assets) {
            const bool aSel = !selNorm.isEmpty() && normalizedWallpaperPath(a.path) == selNorm;
            if (aSel)
                isSelected = true;
            variants.append(QVariantMap{
                {QStringLiteral("id"), a.id},
                {QStringLiteral("name"), a.variantName},
                {QStringLiteral("path"), a.path},
                {QStringLiteral("isVideo"), a.isVideo()},
                {QStringLiteral("selected"), aSel},
            });
        }
        out.append(QVariantMap{
            {QStringLiteral("id"), g.id},
            {QStringLiteral("name"), g.isCurrentDesktop ? trText("当前桌面") : g.name},
            {QStringLiteral("isCurrentDesktop"), g.isCurrentDesktop},
            {QStringLiteral("path"), pref->path},
            {QStringLiteral("isVideo"), pref->isVideo()},
            {QStringLiteral("selected"), isSelected},
            {QStringLiteral("variants"), variants},
        });
    }
    return out;
}

QVariantList EditorInspectorController::wallpaperGroups() const {
    if (!m_wallpapers)
        return {};
    QVector<SystemWallpaperGroup> groups;
    const auto current = m_wallpapers->currentDesktopGroup();
    if (current)
        groups.append(*current);
    for (const auto &g : m_wallpapers->imageGroups()) {
        if (!current || g.id != current->id)
            groups.append(g);
    }
    return groupListToVariant(groups);
}

QVariantList EditorInspectorController::wallpaperVideoGroups() const {
    if (!m_wallpapers)
        return {};
    return groupListToVariant(m_wallpapers->videoGroups());
}

bool EditorInspectorController::wallpapersLoading() const {
    return m_wallpapers && m_wallpapers->isLoading();
}

QString EditorInspectorController::currentDesktopIssue() const {
    return m_wallpapers ? m_wallpapers->currentDesktopIssue().value_or(QString{}) : QString{};
}

QString EditorInspectorController::selectedWallpaperPath() const {
    const auto *p = previewProject();
    if (!p)
        return {};
    if (p->canvas.backgroundSource.kind == BackgroundSource::Kind::systemImage ||
        p->canvas.backgroundSource.kind == BackgroundSource::Kind::systemVideo)
        return p->canvas.backgroundSource.value;
    return {};
}

QVariantMap EditorInspectorController::primarySegmentMap() const {
    const auto segId = selectedPrimarySegmentId();
    const auto *p = previewProject();
    if (!segId || !p)
        return {{QStringLiteral("exists"), false}};
    std::optional<TimelineMap> liveMap;
    const double srcDur = fullSourceDuration();
    if (srcDur > 0.0) {
        try {
            QHash<QString, double> durations;
            durations.insert(QString::fromLatin1(kPrimaryRecordingSourceId), srcDur);
            for (const auto &s : p->additionalSources)
                if (s.duration > 0.0)
                    durations.insert(s.id, s.duration);
            liveMap.emplace(durations, p->timeline.sourceSequence.segments);
        } catch (...) {
        }
    }
    const auto *plan = m_media ? m_media->mediaPlan() : nullptr;
    if (!liveMap && !plan)
        return {{QStringLiteral("exists"), false}};
    const auto &map = liveMap ? *liveMap : plan->timeline;
    const auto &segs = map.segments();
    int idx = -1;
    for (int i = 0; i < segs.size(); ++i) {
        if (segs[i].id == *segId) {
            idx = i;
            break;
        }
    }
    if (idx < 0)
        return {{QStringLiteral("exists"), false}};
    const auto &seg = segs[idx];
    const double fps = std::max(double(p ? p->capture.captureFrameRate : 60), 1.0);
    const double frameDur = 1.0 / fps;
    const double pt = playbackTime();
    const bool canSplit = (pt - seg.outputStart >= frameDur) && (seg.outputEnd() - pt >= frameDur);
    constexpr double kGapTol = 1e-4;
    bool hasBeforeGap = false;
    double beforeGap = 0;
    bool hasAfterGap = false;
    double afterGap = 0;
    bool canMergeNext = false;
    if (idx > 0) {
        const auto &prev = segs[idx - 1];
        if (seg.sourceStart - prev.sourceEnd() > kGapTol) {
            hasBeforeGap = true;
            beforeGap = seg.sourceStart - prev.sourceEnd();
        }
    }
    if (idx + 1 < segs.size()) {
        const auto &next = segs[idx + 1];
        if (next.sourceStart - seg.sourceEnd() > kGapTol) {
            hasAfterGap = true;
            afterGap = next.sourceStart - seg.sourceEnd();
        } else if (std::abs(next.sourceStart - seg.sourceEnd()) <= kGapTol) {
            canMergeNext = true;
        }
    }
    const bool hasLeadingGap = idx == 0 && seg.sourceStart > kGapTol;
    const double leadingGap = hasLeadingGap ? seg.sourceStart : 0.0;
    const double fullSrc = fullSourceDuration();
    const bool hasTrailingGap = idx == segs.size() - 1 && (fullSrc - seg.sourceEnd()) > kGapTol;
    const double trailingGap = hasTrailingGap ? (fullSrc - seg.sourceEnd()) : 0.0;

    const bool hasSceneStyle = p && p->timeline.segmentSceneStyles.contains(seg.id);
    const CanvasStyle &effCanvas =
        hasSceneStyle ? p->timeline.segmentSceneStyles.value(seg.id).canvas
                      : (p ? p->canvas : CanvasStyle{});
    const CameraStyle &effCamera =
        hasSceneStyle ? p->timeline.segmentSceneStyles.value(seg.id).camera
                      : (p ? p->camera : CameraStyle{});
    QString transitionKind = QStringLiteral("smoothSettle");
    double transitionDuration = 0.24;
    if (p && p->timeline.segmentTransitions.contains(seg.id)) {
        const auto tr = p->timeline.segmentTransitions.value(seg.id);
        transitionKind = tr.kind == SegmentTransitionKind::none        ? QStringLiteral("none")
                       : tr.kind == SegmentTransitionKind::dipToBlack  ? QStringLiteral("dipToBlack")
                                                                       : QStringLiteral("smoothSettle");
        transitionDuration = tr.duration;
    }
    return QVariantMap{
        {QStringLiteral("exists"), true},
        {QStringLiteral("id"), seg.id},
        {QStringLiteral("index"), idx},
        {QStringLiteral("total"), int(segs.size())},
        {QStringLiteral("playbackRate"), seg.playbackRate},
        {QStringLiteral("rateText"), fmtRate(seg.playbackRate)},
        {QStringLiteral("outputDurationText"), fmtTimecode(seg.outputDuration())},
        {QStringLiteral("outputRangeText"),
         fmtTimecode(seg.outputStart) + QStringLiteral(" – ") + fmtTimecode(seg.outputEnd())},
        {QStringLiteral("sourceRangeText"),
         fmtTimecode(seg.sourceStart) + QStringLiteral(" – ") + fmtTimecode(seg.sourceEnd())},
        {QStringLiteral("canSplit"), canSplit},
        {QStringLiteral("canDelete"), segs.size() > 1},
        {QStringLiteral("hasBeforeGap"), hasBeforeGap},
        {QStringLiteral("beforeGapText"), fmtTimecode(beforeGap)},
        {QStringLiteral("hasAfterGap"), hasAfterGap},
        {QStringLiteral("afterGapText"), fmtTimecode(afterGap)},
        {QStringLiteral("canMergeNext"), canMergeNext},
        {QStringLiteral("hasLeadingGap"), hasLeadingGap},
        {QStringLiteral("leadingGapText"), fmtTimecode(leadingGap)},
        {QStringLiteral("hasTrailingGap"), hasTrailingGap},
        {QStringLiteral("trailingGapText"), fmtTimecode(trailingGap)},
        {QStringLiteral("hasSceneStyle"), hasSceneStyle},
        {QStringLiteral("sceneStylePadding"), effCanvas.padding},
        {QStringLiteral("sceneStyleCornerRadius"), effCanvas.cornerRadius},
        {QStringLiteral("sceneStyleBackgroundBlur"), effCanvas.backgroundBlur},
        {QStringLiteral("sceneStyleCameraHidden"), effCamera.isHidden},
        {QStringLiteral("sceneStyleCameraSize"), effCamera.size},
        {QStringLiteral("sceneStyleCameraRoundness"), effCamera.roundness},
        {QStringLiteral("canConfigureTransition"), idx > 0},
        {QStringLiteral("transitionKind"), transitionKind},
        {QStringLiteral("transitionDuration"), transitionDuration},
        {QStringLiteral("mediaQuarterTurns"), seg.mediaRotation ? seg.mediaRotation->quarterTurns : 0},
        {QStringLiteral("mediaLevelDegrees"), seg.mediaRotation ? seg.mediaRotation->adjustment : 0.0},
    };
}

QVariantMap EditorInspectorController::mosaicMap() const {
    const auto *p = previewProject();
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!p || !sel || sel->kind != EditorSelection::Kind::mosaic)
        return {{QStringLiteral("exists"), false}};
    for (const auto &c : p->timeline.mosaicClips) {
        if (c.id == sel->id) {
            QString trans = QStringLiteral("none");
            if (c.transitionStyle == MosaicTransitionStyle::linear)
                trans = QStringLiteral("linear");
            else if (c.transitionStyle == MosaicTransitionStyle::smooth)
                trans = QStringLiteral("smooth");
            return QVariantMap{
                {QStringLiteral("exists"), true},
                {QStringLiteral("id"), c.id},
                {QStringLiteral("style"),
                 c.style == MosaicEffectStyle::spotlight ? QStringLiteral("spotlight")
                                                         : QStringLiteral("blur")},
                {QStringLiteral("intensity"), c.intensity},
                {QStringLiteral("spotlightDimming"), c.spotlightDimming},
                {QStringLiteral("cornerRadius"), c.cornerRadius},
                {QStringLiteral("transitionStyle"), trans},
                {QStringLiteral("transitionIn"), c.transitionInDuration},
                {QStringLiteral("transitionOut"), c.transitionOutDuration},
                {QStringLiteral("centerX"), c.sourceRect.x + c.sourceRect.width * 0.5},
                {QStringLiteral("centerY"), c.sourceRect.y + c.sourceRect.height * 0.5},
                {QStringLiteral("width"), c.sourceRect.width},
                {QStringLiteral("height"), c.sourceRect.height},
            };
        }
    }
    return {{QStringLiteral("exists"), false}};
}

QVariantMap EditorInspectorController::stickerMap() const {
    const auto *p = previewProject();
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!p || !sel || sel->kind != EditorSelection::Kind::sticker)
        return {{QStringLiteral("exists"), false}};
    for (const auto &c : p->timeline.stickerClips) {
        if (c.id == sel->id) {
            auto ordered = p->timeline.stickerClips;
            std::sort(ordered.begin(), ordered.end(), [](const StickerClip &a, const StickerClip &b) {
                return a.layerIndex == b.layerIndex ? a.id < b.id : a.layerIndex < b.layerIndex;
            });
            int rank = 0;
            for (int i = 0; i < ordered.size(); ++i) {
                if (ordered[i].id == c.id) {
                    rank = i;
                    break;
                }
            }
            return QVariantMap{
                {QStringLiteral("exists"), true},
                {QStringLiteral("id"), c.id},
                {QStringLiteral("x"), c.position.x},
                {QStringLiteral("y"), c.position.y},
                {QStringLiteral("width"), c.width},
                {QStringLiteral("rotationDegrees"), c.rotationDegrees},
                {QStringLiteral("opacity"), c.opacity},
                {QStringLiteral("cornerRadius"), c.cornerRadius},
                {QStringLiteral("borderWidth"), c.borderWidth},
                {QStringLiteral("borderColor"), c.borderColor.hexString()},
                {QStringLiteral("shadowOpacity"), c.shadowOpacity},
                {QStringLiteral("shadowRadius"), c.shadowRadius},
                {QStringLiteral("backdropBlur"), c.backdropBlur},
                {QStringLiteral("backdropBlurIncludesCamera"), c.backdropBlurIncludesCamera},
                {QStringLiteral("hidesScreen"), c.hidesScreen},
                {QStringLiteral("hidesCamera"), c.hidesCamera},
                {QStringLiteral("animationCurve"), motionCurveId(c.animationCurve)},
                {QStringLiteral("animation"), stickerAnimId(c.animation)},
                {QStringLiteral("exitAnimation"),
                 c.exitAnimation ? stickerAnimId(*c.exitAnimation) : QStringLiteral("auto")},
                {QStringLiteral("enterDuration"), c.enterDuration},
                {QStringLiteral("exitDuration"), c.exitDuration},
                {QStringLiteral("layerRank"), rank},
                {QStringLiteral("layerCount"), int(ordered.size())},
                {QStringLiteral("aboveCamera"), c.aboveCamera},
                {QStringLiteral("isTitle"), c.isTitle()},
                {QStringLiteral("titleText"), c.titleSpec ? c.titleSpec->text : QString()},
                {QStringLiteral("titleSubtitle"), c.titleSpec ? c.titleSpec->subtitle : QString()},
                {QStringLiteral("titlePreset"), c.titleSpec ? c.titleSpec->preset : QStringLiteral("clean")},
                {QStringLiteral("titleFontWeight"), c.titleSpec ? c.titleSpec->fontWeight : 700},
                {QStringLiteral("titleTextColor"), c.titleSpec ? c.titleSpec->textColor.hexString() : QStringLiteral("#FFFFFF")},
                {QStringLiteral("titleAccentColor"), c.titleSpec ? c.titleSpec->accentColor.hexString() : QStringLiteral("#3B82F6")},
                {QStringLiteral("titleAlignment"), c.titleSpec ? c.titleSpec->alignment : QStringLiteral("center")},
                {QStringLiteral("titleGlyphShadowEnabled"), c.titleSpec ? c.titleSpec->glyphShadowEnabled : true},
                {QStringLiteral("titleGlyphShadowRadius"), c.titleSpec ? c.titleSpec->glyphShadowRadius : 18.0},
            };
        }
    }
    return {{QStringLiteral("exists"), false}};
}

QVariantMap EditorInspectorController::videoClipMap() const {
    const auto *p = previewProject();
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!p || !sel || sel->kind != EditorSelection::Kind::videoClip)
        return {{QStringLiteral("exists"), false}};
    for (const auto &c : p->timeline.videoClips) {
        if (c.id == sel->id) {
            return QVariantMap{
                {QStringLiteral("exists"), true},
                {QStringLiteral("id"), c.id},
                {QStringLiteral("name"), c.name.isEmpty() ? QStringLiteral("画中画视频") : c.name},
                {QStringLiteral("x"), c.position.x},
                {QStringLiteral("y"), c.position.y},
                {QStringLiteral("width"), c.width},
                {QStringLiteral("opacity"), c.opacity},
                {QStringLiteral("cornerRadius"), c.cornerRadius},
                {QStringLiteral("rotationDegrees"), c.rotationDegrees},
                {QStringLiteral("mediaQuarterTurns"), c.mediaRotation ? c.mediaRotation->quarterTurns : 0},
                {QStringLiteral("mediaLevelDegrees"), c.mediaRotation ? c.mediaRotation->adjustment : 0.0},
                {QStringLiteral("playbackRate"), c.playbackRate},
                {QStringLiteral("volume"), c.volume},
                {QStringLiteral("aboveCamera"), c.aboveCamera},
            };
        }
    }
    return {{QStringLiteral("exists"), false}};
}

QVariantMap EditorInspectorController::audioClipMap() const {
    const auto *p = previewProject();
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!p || !sel || sel->kind != EditorSelection::Kind::audioClip)
        return {{QStringLiteral("exists"), false}};
    for (const auto &c : p->timeline.audioClips) {
        if (c.id == sel->id) {
            const bool isDetached = c.videoOrigin && !c.videoOrigin->group.isEmpty();
            return QVariantMap{
                {QStringLiteral("exists"), true},
                {QStringLiteral("id"), c.id},
                {QStringLiteral("name"), c.name.isEmpty() ? QStringLiteral("音频片段") : c.name},
                {QStringLiteral("volume"), c.volume},
                {QStringLiteral("isMuted"), c.isMuted},
                {QStringLiteral("ducksUnderSpeech"), c.ducksUnderSpeech},
                {QStringLiteral("fadeIn"), c.fadeIn},
                {QStringLiteral("fadeOut"), c.fadeOut},
                {QStringLiteral("playbackRate"), c.playbackRate},
                {QStringLiteral("duration"), c.timing.duration},
                {QStringLiteral("isDetached"), isDetached},
            };
        }
    }
    return {{QStringLiteral("exists"), false}};
}

QVariantMap EditorInspectorController::subtitleMap() const {
    const auto *p = previewProject();
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    const SubtitleStyle style =
        (p && p->timeline.subtitleStyle) ? *p->timeline.subtitleStyle : SubtitleStyle{};
    auto posId = [](SubtitlePosition pos) {
        switch (pos) {
        case SubtitlePosition::top: return QStringLiteral("top");
        case SubtitlePosition::center: return QStringLiteral("center");
        case SubtitlePosition::bottom: return QStringLiteral("bottom");
        }
        return QStringLiteral("bottom");
    };
    auto fontId = [](SubtitleFont f) {
        switch (f) {
        case SubtitleFont::rounded: return QStringLiteral("rounded");
        case SubtitleFont::serif: return QStringLiteral("serif");
        case SubtitleFont::mono: return QStringLiteral("mono");
        case SubtitleFont::system: return QStringLiteral("system");
        }
        return QStringLiteral("system");
    };
    auto entranceId = [](SubtitleEntrance e) {
        switch (e) {
        case SubtitleEntrance::none: return QStringLiteral("none");
        case SubtitleEntrance::fade: return QStringLiteral("fade");
        case SubtitleEntrance::rise: return QStringLiteral("rise");
        case SubtitleEntrance::pop: return QStringLiteral("pop");
        case SubtitleEntrance::typewriter: return QStringLiteral("typewriter");
        }
        return QStringLiteral("fade");
    };
    QVariantMap out{
        {QStringLiteral("exists"), false},
        {QStringLiteral("cueCount"), p ? int(p->timeline.subtitleCues.size()) : 0},
        {QStringLiteral("fontScale"), style.fontScale},
        {QStringLiteral("bottomMargin"), style.bottomMargin},
        {QStringLiteral("textColor"), style.textColor.hexString()},
        {QStringLiteral("backgroundColor"), style.backgroundColor.hexString()},
        {QStringLiteral("backgroundOpacity"), style.backgroundOpacity},
        {QStringLiteral("strokeColor"), style.strokeColor.hexString()},
        {QStringLiteral("strokeWidth"), style.strokeWidth},
        {QStringLiteral("position"), posId(style.position)},
        {QStringLiteral("font"), fontId(style.font)},
        {QStringLiteral("bold"), style.bold},
        {QStringLiteral("showsSecondary"), style.showsSecondary},
        {QStringLiteral("entrance"), entranceId(style.entrance)},
    };
    if (!p || !sel || sel->kind != EditorSelection::Kind::subtitle)
        return out;
    for (const auto &c : p->timeline.subtitleCues) {
        if (c.id == sel->id) {
            out[QStringLiteral("exists")] = true;
            out[QStringLiteral("id")] = c.id;
            out[QStringLiteral("text")] = c.text;
            out[QStringLiteral("secondaryText")] = c.secondaryText.value_or(QString{});
            out[QStringLiteral("startTime")] = c.timing.startTime;
            out[QStringLiteral("endTime")] = c.timing.endTime();
            out[QStringLiteral("duration")] = c.timing.duration;
            out[QStringLiteral("rangeText")] = fmtTimecode(c.timing.startTime) +
                                               QStringLiteral(" – ") +
                                               fmtTimecode(c.timing.endTime());
            return out;
        }
    }
    return out;
}

QVariantMap EditorInspectorController::animationMap() const {
    const auto *p = previewProject();
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!p || !sel || sel->kind != EditorSelection::Kind::animation)
        return {{QStringLiteral("exists"), false}};
    for (const auto &c : p->timeline.animationClips) {
        if (c.id == sel->id) {
            QString tmpl = QStringLiteral("lowerThird");
            switch (c.templateKind) {
            case AnimationTemplate::lowerThird: tmpl = QStringLiteral("lowerThird"); break;
            case AnimationTemplate::headline: tmpl = QStringLiteral("headline"); break;
            case AnimationTemplate::calloutBadge: tmpl = QStringLiteral("calloutBadge"); break;
            case AnimationTemplate::stepCounter: tmpl = QStringLiteral("stepCounter"); break;
            case AnimationTemplate::quoteCard: tmpl = QStringLiteral("quoteCard"); break;
            case AnimationTemplate::customHtml: tmpl = QStringLiteral("customHtml"); break;
            }
            return QVariantMap{
                {QStringLiteral("exists"), true},
                {QStringLiteral("id"), c.id},
                {QStringLiteral("templateKind"), tmpl},
                {QStringLiteral("title"), c.title},
                {QStringLiteral("subtitle"), c.subtitle},
                {QStringLiteral("badgeText"), c.badgeText},
                {QStringLiteral("htmlSource"),
                 c.htmlSource.isEmpty()
                     ? WebView2HtmlRenderer::defaultSampleHtml(c.title, c.subtitle)
                     : c.htmlSource},
                {QStringLiteral("positionX"), c.position.x},
                {QStringLiteral("positionY"), c.position.y},
                {QStringLiteral("width"), c.width},
                {QStringLiteral("opacity"), c.opacity},
                {QStringLiteral("rotationDegrees"), c.rotationDegrees},
                {QStringLiteral("accentColor"), c.accentColor.hexString()},
                {QStringLiteral("backgroundColor"), c.backgroundColor.hexString()},
                {QStringLiteral("textColor"), c.textColor.hexString()},
                {QStringLiteral("backgroundOpacity"), c.backgroundOpacity},
                {QStringLiteral("enterDuration"), c.enterDuration},
                {QStringLiteral("exitDuration"), c.exitDuration},
                {QStringLiteral("aboveCamera"), c.aboveCamera},
                {QStringLiteral("startTime"), c.timing.startTime},
                {QStringLiteral("endTime"), c.timing.endTime()},
                {QStringLiteral("duration"), c.timing.duration},
            };
        }
    }
    return {{QStringLiteral("exists"), false}};
}

QVariantMap EditorInspectorController::openingMap() const {
    const auto *p = previewProject();
    const OpeningSequence seq = p ? p->openingSequence : OpeningSequence{};
    const bool hasCam = m_owner && m_owner->cameraAvailable() && p && !p->camera.isHidden;
    bool hasOpeningSticker = false;
    if (p) {
        for (const auto &s : p->timeline.stickerClips) {
            if (s.timing.startTime <= 0.0001 && s.timing.endTime() > 0.0001) {
                hasOpeningSticker = true;
                break;
            }
        }
    }
    const auto participants = seq.participatingElements(hasCam, hasOpeningSticker);
    QVariantList elements;
    for (int i = 0; i < seq.elementOrder.size(); ++i) {
        const auto el = seq.elementOrder[i];
        elements.append(QVariantMap{
            {QStringLiteral("id"), openingElementId(el)},
            {QStringLiteral("index"), i},
            {QStringLiteral("title"), openingElementLabel(el)},
            {QStringLiteral("icon"), openingElementIcon(el)},
            {QStringLiteral("included"), seq.includedElements.contains(el)},
            {QStringLiteral("participating"), participants.contains(el)},
        });
    }
    return QVariantMap{
        {QStringLiteral("enabled"), seq.isEnabled},
        {QStringLiteral("preset"), openingPresetId(seq.preset)},
        {QStringLiteral("curve"), motionCurveId(seq.motionCurve)},
        {QStringLiteral("duration"), seq.duration},
        {QStringLiteral("stagger"), seq.stagger},
        {QStringLiteral("maxStagger"), seq.maximumStagger(int(seq.includedElements.size()))},
        {QStringLiteral("participantCount"), int(participants.size())},
        {QStringLiteral("elements"), elements},
    };
}

QVariantMap EditorInspectorController::zoomMap() const {
    const auto *p = previewProject();
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    const bool showsTrack = m_timeline && m_timeline->showsZoomTrack();
    const int zoomCount = p ? int(p->timeline.zoomClips.size()) : 0;
    if (!p || !sel || sel->kind != EditorSelection::Kind::zoom) {
        return QVariantMap{
            {QStringLiteral("exists"), false},
            {QStringLiteral("missingSelected"), sel && sel->kind == EditorSelection::Kind::zoom},
            {QStringLiteral("showsTrack"), showsTrack},
            {QStringLiteral("zoomCount"), zoomCount},
        };
    }
    const auto resolvedZooms = resolveZoomTransitions(p->timeline.zoomClips, outputDuration());
    for (const auto &z : p->timeline.zoomClips) {
        if (z.id == sel->id) {
            const auto &fe = z.focusEffect;
            bool constrained = false;
            double effEnter = z.enterDuration;
            double effExit = z.exitDuration;
            for (const auto &rz : resolvedZooms) {
                if (rz.id == z.id) {
                    effEnter = rz.enterDuration;
                    effExit = rz.exitDuration;
                    constrained = std::abs(rz.enterDuration - z.requestedEnterDuration()) > 0.001 ||
                                  std::abs(rz.exitDuration - z.requestedExitDuration()) > 0.001 ||
                                  std::abs(rz.endTime - z.endTime) > 0.001;
                    break;
                }
            }
            return QVariantMap{
                {QStringLiteral("exists"), true},
                {QStringLiteral("id"), z.id},
                {QStringLiteral("origin"),
                 z.origin == ZoomOrigin::automatic ? QStringLiteral("automatic")
                                                   : QStringLiteral("manual")},
                {QStringLiteral("paceMode"),
                 z.paceMode == MotionPaceMode::slowPush ? QStringLiteral("slowPush")
                                                        : QStringLiteral("hold")},
                {QStringLiteral("scale"), z.scale},
                {QStringLiteral("focusX"), z.focus.x},
                {QStringLiteral("focusY"), z.focus.y},
                {QStringLiteral("enterDuration"), z.enterDuration},
                {QStringLiteral("exitDuration"), z.exitDuration},
                {QStringLiteral("transitionConstrained"), constrained},
                {QStringLiteral("effectiveEnterText"),
                 QStringLiteral("%1s").arg(effEnter, 0, 'f', 2)},
                {QStringLiteral("effectiveExitText"),
                 QStringLiteral("%1s").arg(effExit, 0, 'f', 2)},
                {QStringLiteral("startTime"), z.startTime},
                {QStringLiteral("duration"), z.duration()},
                {QStringLiteral("maxStart"), std::max(outputDuration() - 0.16, 0.0)},
                {QStringLiteral("maxDuration"), std::max(outputDuration(), 0.16)},
                {QStringLiteral("zoomCount"), zoomCount},
                {QStringLiteral("showsTrack"), showsTrack},
                {QStringLiteral("focusEffectEnabled"), fe.has_value()},
                {QStringLiteral("focusEffectTarget"),
                 fe ? focusTargetId(fe->target) : QStringLiteral("animation")},
                {QStringLiteral("focusEffectCenterX"), fe ? fe->center.x : 0.5},
                {QStringLiteral("focusEffectCenterY"), fe ? fe->center.y : 0.5},
                {QStringLiteral("focusEffectSize"), fe ? fe->size : 0.45},
                {QStringLiteral("focusEffectBlur"), fe ? fe->blur : 0.35},
                {QStringLiteral("focusEffectSoftness"), fe ? fe->softness : 0.5},
                {QStringLiteral("focusEffectDimming"), fe ? fe->dimming : 0.18},
            };
        }
    }
    return QVariantMap{
        {QStringLiteral("exists"), false},
        {QStringLiteral("missingSelected"), true},
        {QStringLiteral("showsTrack"), showsTrack},
        {QStringLiteral("zoomCount"), zoomCount},
    };
}

QVariantMap EditorInspectorController::screenMotionMap() const {
    const auto *p = previewProject();
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    const bool hasClips = p && !p->timeline.screenMotionClips.isEmpty();
    const bool showsTrack = m_timeline && m_timeline->showsScreenMotionTrack();
    if (!p || !sel || sel->kind != EditorSelection::Kind::screenMotion) {
        return QVariantMap{
            {QStringLiteral("exists"), false},
            {QStringLiteral("missingSelected"),
             sel && sel->kind == EditorSelection::Kind::screenMotion},
            {QStringLiteral("hasClips"), hasClips},
            {QStringLiteral("showsTrack"), showsTrack},
        };
    }
    QVector<std::pair<QString, TransitionTiming>> timings;
    for (const auto &c : p->timeline.screenMotionClips)
        timings.append({c.id, c.timing});
    for (const auto &c : p->timeline.screenMotionClips) {
        if (c.id == sel->id) {
            const auto &fe = c.focusEffect;
            return QVariantMap{
                {QStringLiteral("exists"), true},
                {QStringLiteral("id"), c.id},
                {QStringLiteral("origin"),
                 c.origin == ZoomOrigin::automatic ? QStringLiteral("automatic")
                                                   : QStringLiteral("manual")},
                {QStringLiteral("dynamicTilt"), c.dynamicTilt},
                {QStringLiteral("paceMode"),
                 c.paceMode == MotionPaceMode::slowPush ? QStringLiteral("slowPush")
                                                        : QStringLiteral("hold")},
                {QStringLiteral("x"), c.target.position.x},
                {QStringLiteral("y"), c.target.position.y},
                {QStringLiteral("scale"), c.target.scale},
                {QStringLiteral("rotationX"), c.target.rotationX},
                {QStringLiteral("rotationY"), c.target.rotationY},
                {QStringLiteral("rotationZ"), c.target.rotationZ},
                {QStringLiteral("perspective"), c.target.perspective},
                {QStringLiteral("startTimeText"), fmtTimecode(c.timing.startTime)},
                {QStringLiteral("duration"), c.timing.duration},
                {QStringLiteral("leadInDuration"),
                 std::min(c.timing.leadInDuration, c.timing.duration)},
                {QStringLiteral("maxDuration"), maxDurationAfterMotion(c.id, timings, 3.0)},
                {QStringLiteral("focusEffectEnabled"), fe.has_value()},
                {QStringLiteral("focusEffectAngle"), fe ? fe->angleDegrees.value_or(0.0) : 0.0},
                {QStringLiteral("focusEffectSize"), fe ? fe->size : 0.45},
                {QStringLiteral("focusEffectBlur"), fe ? fe->blur : 0.35},
                {QStringLiteral("focusEffectSoftness"), fe ? fe->softness : 0.5},
                {QStringLiteral("hasDefaultStyle"), p->motion.defaultScreenMotion.has_value()},
            };
        }
    }
    return QVariantMap{
        {QStringLiteral("exists"), false},
        {QStringLiteral("missingSelected"), true},
        {QStringLiteral("hasClips"), hasClips},
        {QStringLiteral("showsTrack"), showsTrack},
    };
}

QVariantMap EditorInspectorController::motionDefaultsMap() const {
    const auto *p = previewProject();
    const MotionStyle m = p ? p->motion : MotionStyle{};
    return QVariantMap{
        {QStringLiteral("defaultZoomTransitionDuration"), m.defaultZoomTransitionDuration},
        {QStringLiteral("cursorMotionStyle"), cursorMotionId(m.cursor)},
        {QStringLiteral("cursorSpringMass"), m.cursorSpringMass},
        {QStringLiteral("cursorSpringStiffness"), m.cursorSpringStiffness},
        {QStringLiteral("cursorSpringDamping"), m.cursorSpringDamping},
    };
}

QVariantMap EditorInspectorController::cursorMap() const {
    const auto *p = previewProject();
    const CursorStyle c = p ? p->cursorStyle : CursorStyle{};
    const MotionStyle m = p ? p->motion : MotionStyle{};
    const bool hasPtr = p && p->media && p->media->pointerEvents.has_value();
    const double advance =
        hasPtr ? (p->media->pointerEvents->sourceStartTime - p->media->pointerEvents->startOffset)
               : 0.0;
    const int advanceMs = int(std::lround(advance * 1000.0));
    QString timingLabel = QStringLiteral("0 ms");
    if (std::abs(advance) >= 0.0005) {
        timingLabel = (advance > 0 ? trText("提前 %1 ms") : trText("延后 %1 ms"))
                          .arg(std::abs(advanceMs));
    }
    const HexColor defClick = [&]() {
        if (const auto *asset = CursorAssetLibrary::resolvedAsset(c.assetId))
            return asset->metrics.clickColor;
        return CursorAssetLibrary::defaultClickColor;
    }();
    return QVariantMap{
        {QStringLiteral("assetId"), c.assetId},
        {QStringLiteral("isVisible"), c.effectivelyVisible()},
        {QStringLiteral("isHidden"), !c.effectivelyVisible()},
        {QStringLiteral("size"), c.size},
        {QStringLiteral("pressesOnClick"), c.pressesOnClick},
        {QStringLiteral("timeOffset"), c.timeOffset},
        {QStringLiteral("timeOffsetMs"), int(std::lround(c.timeOffset * 1000.0))},
        {QStringLiteral("hideWhenIdle"), c.hideWhenIdle},
        {QStringLiteral("idleDelay"), c.idleDelay},
        {QStringLiteral("hasPointerEvents"), hasPtr},
        {QStringLiteral("timingAdvanceMs"), advanceMs},
        {QStringLiteral("timingLabel"), timingLabel},
        {QStringLiteral("clickStyle"), clickStyleId(c.clickEffectStyle)},
        {QStringLiteral("clickColor"), c.clickColor ? c.clickColor->hexString() : defClick.hexString()},
        {QStringLiteral("clickColorIsDefault"), !c.clickColor.has_value()},
        {QStringLiteral("clickOpacity"), c.clickOpacity},
        {QStringLiteral("clickScale"), c.clickScale},
        {QStringLiteral("motionStyle"), cursorMotionId(m.cursor)},
        {QStringLiteral("motionTiltStrength"), c.motionTiltStrength},
        {QStringLiteral("springMass"), m.cursorSpringMass},
        {QStringLiteral("springStiffness"), m.cursorSpringStiffness},
        {QStringLiteral("springDamping"), m.cursorSpringDamping},
        {QStringLiteral("kbHintsVisible"), p ? p->canvas.keyboardHints.isVisible : true},
        {QStringLiteral("kbHintsScale"), p ? p->canvas.keyboardHints.scale : 1.0},
        {QStringLiteral("kbHintsOpacity"), p ? p->canvas.keyboardHints.opacity : 1.0},
        {QStringLiteral("kbHintsBgOpacity"),
         p ? p->canvas.keyboardHints.backgroundOpacity
           : KeyboardHintStyle::defaultBackgroundOpacity},
        {QStringLiteral("hasKeyboardEvents"),
         m_media && m_media->prepared() &&
             std::any_of(m_media->prepared()->request.pointerEvents.cbegin(),
                         m_media->prepared()->request.pointerEvents.cend(), [](const PointerEvent &ev) {
                             return ev.kind == QLatin1String("key_typing") ||
                                    ev.kind == QLatin1String("key_shortcut");
                         })},
    };
}

QVariantList EditorInspectorController::cursorAssetsList() const {
    QVariantList out;
    for (const auto &asset : CursorAssetLibrary::availableAssets()) {
        out.append(QVariantMap{
            {QStringLiteral("id"), asset.id},
            {QStringLiteral("title"),
             QCoreApplication::translate("DogSC", asset.displayName.toUtf8().constData())},
        });
    }
    return out;
}

QVariantMap EditorInspectorController::cameraMap() const {
    const auto *p = previewProject();
    const CameraStyle c = p ? p->camera : CameraStyle{};
    const bool hasCam = m_owner && m_owner->cameraAvailable();
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    return QVariantMap{
        {QStringLiteral("available"), hasCam},
        {QStringLiteral("editingMotion"),
         sel && sel->kind == EditorSelection::Kind::cameraMotion},
        {QStringLiteral("visible"), !c.isHidden},
        {QStringLiteral("shape"), cameraShapeId(c.shape)},
        {QStringLiteral("x"), c.position.x},
        {QStringLiteral("y"), c.position.y},
        {QStringLiteral("size"), c.size},
        {QStringLiteral("roundness"), c.roundness},
        {QStringLiteral("borderWidth"), c.borderWidth},
        {QStringLiteral("shadowStrength"), c.shadowStrength},
        {QStringLiteral("mirrored"), c.isMirrored},
        {QStringLiteral("scaleDuringZoom"), c.scaleDuringZoom},
        {QStringLiteral("contentX"), c.contentPosition.x},
        {QStringLiteral("contentY"), c.contentPosition.y},
        {QStringLiteral("contentScale"), c.contentScale},
    };
}

QVariantMap EditorInspectorController::cameraMotionMap() const {
    const auto *p = previewProject();
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!p || !sel || sel->kind != EditorSelection::Kind::cameraMotion)
        return {{QStringLiteral("exists"), false}};
    QVector<std::pair<QString, TransitionTiming>> timings;
    for (const auto &c : p->timeline.cameraMotionClips)
        timings.append({c.id, c.timing});
    for (const auto &c : p->timeline.cameraMotionClips) {
        if (c.id == sel->id) {
            return QVariantMap{
                {QStringLiteral("exists"), true},
                {QStringLiteral("id"), c.id},
                {QStringLiteral("visible"), c.target.opacity > 0.001},
                {QStringLiteral("opacity"), c.target.opacity},
                {QStringLiteral("layout"),
                 c.target.layout.fullscreen ? QStringLiteral("fullscreen") : QStringLiteral("shape")},
                {QStringLiteral("shape"), cameraShapeId(c.target.layout.shape)},
                {QStringLiteral("x"), c.target.position.x},
                {QStringLiteral("y"), c.target.position.y},
                {QStringLiteral("size"), c.target.size},
                {QStringLiteral("roundness"), c.target.roundness},
                {QStringLiteral("startTimeText"), fmtTimecode(c.timing.startTime)},
                {QStringLiteral("duration"), c.timing.duration},
                {QStringLiteral("leadInDuration"),
                 std::min(c.timing.leadInDuration, c.timing.duration)},
                {QStringLiteral("maxDuration"), maxDurationAfterMotion(c.id, timings, 3.0)},
            };
        }
    }
    return {{QStringLiteral("exists"), false}};
}

QVariantMap EditorInspectorController::cameraSyncMap() const {
    const auto *p = committedProject();
    double offset = 0.0;
    QVector<SyncAnchor> anchors;
    if (p && p->media && p->media->camera) {
        const double micStart = p->media->microphone ? p->media->microphone->sourceStartTime : 0.0;
        offset = p->media->camera->sourceStartTime - micStart;
        anchors = p->media->camera->syncAnchors;
    }
    const int offsetMs = int(std::lround(offset * 1000.0));
    const QString offsetLabel =
        (offsetMs >= 0 ? QStringLiteral("+") : QString{}) + QString::number(offsetMs) + QStringLiteral(" ms");
    const bool unmodified = std::abs(offset) < 0.0005 && anchors.isEmpty();
    QString summary;
    if (unmodified)
        summary = trText("同步正常");
    else if (anchors.isEmpty())
        summary = trText("已应用 %1").arg(offsetLabel);
    else
        summary = trText("已应用 %1 · %2 个分段点").arg(offsetLabel).arg(anchors.size());

    std::optional<double> srcTime;
    if (const auto *plan = m_media ? m_media->mediaPlan() : nullptr)
        srcTime = plan->timeline.sourceTime(playbackTime());
    const double camFps =
        (m_media && m_media->inventories().camera.videoFrameRate.has_value())
            ? std::max(*m_media->inventories().camera.videoFrameRate, 1.0)
            : 25.0;
    const double tol = std::max(0.5 / camFps, 0.020);
    double anchorOffset = 0.0;
    bool hasAtPlayhead = false;
    if (srcTime) {
        anchorOffset = MediaSyncAnchorCurve(anchors).offset(*srcTime);
        for (const auto &a : anchors) {
            if (std::abs(a.sourceTime - *srcTime) <= tol) {
                hasAtPlayhead = true;
                break;
            }
        }
    }
    const int totalMs = int(std::lround((offset + anchorOffset) * 1000.0));
    const QString totalLabel =
        (totalMs >= 0 ? QStringLiteral("+") : QString{}) + QString::number(totalMs) + QStringLiteral(" ms");
    return QVariantMap{
        {QStringLiteral("offsetMs"), offsetMs},
        {QStringLiteral("offsetLabel"), offsetLabel},
        {QStringLiteral("summaryLabel"), summary},
        {QStringLiteral("unmodified"), unmodified},
        {QStringLiteral("anchorCount"), int(anchors.size())},
        {QStringLiteral("totalOffsetLabel"), totalLabel},
        {QStringLiteral("hasSourceTime"), srcTime.has_value()},
        {QStringLiteral("hasAnchorAtPlayhead"), hasAtPlayhead},
    };
}

QVariantList EditorInspectorController::cameraLayoutPresetsList() const {
    QVariantList out;
    for (const auto &p : m_cameraLayoutPresets) {
        out.append(QVariantMap{
            {QStringLiteral("id"), p.id},
            {QStringLiteral("name"), p.name},
        });
    }
    return out;
}

QVariantMap EditorInspectorController::audioMap() const {
    const auto *p = previewProject();
    const bool srcAudio = m_media && m_media->inventories().source.hasAudio();
    const bool micAudio = m_media && m_media->inventories().microphone.hasAudio();
    const auto segId = selectedPrimarySegmentId();
    const AudioStyle base = p ? p->audio : AudioStyle{};
    double sysVol = base.systemVolume;
    bool sysMute = base.isSystemMuted;
    double micVol = base.microphoneVolume;
    bool micMute = base.isMicrophoneMuted;
    bool hasOverride = false;
    int segIndex = -1;
    int segTotal = 0;
    QString segRangeText;
    bool outsideSeg = false;
    if (segId && p) {
        const auto info = primarySegmentMap();
        if (info.value(QStringLiteral("exists")).toBool()) {
            segIndex = info.value(QStringLiteral("index")).toInt();
            segTotal = info.value(QStringLiteral("total")).toInt();
        }
        if (m_media && m_media->mediaPlan()) {
            for (const auto &seg : m_media->mediaPlan()->timeline.segments()) {
                if (seg.id == *segId) {
                    segRangeText = QStringLiteral("%1 – %2")
                                       .arg(fmtTimecode(seg.outputStart), fmtTimecode(seg.outputEnd()));
                    const double t = playbackTime();
                    outsideSeg = (t < seg.outputStart - 0.001 || t >= seg.outputEnd() + 0.001);
                    break;
                }
            }
        }
        const auto it = p->timeline.primarySegmentAudioOverrides.constFind(*segId);
        if (it != p->timeline.primarySegmentAudioOverrides.constEnd()) {
            hasOverride = !it->isEmpty();
            if (it->systemVolume) sysVol = *it->systemVolume;
            if (it->isSystemMuted) sysMute = *it->isSystemMuted;
            if (it->microphoneVolume) micVol = *it->microphoneVolume;
            if (it->isMicrophoneMuted) micMute = *it->isMicrophoneMuted;
        }
    }
    const InteractionSoundMix &isound = base.interactionSound;
    const bool hasKbEvents =
        m_media && m_media->prepared() &&
        std::any_of(m_media->prepared()->request.pointerEvents.cbegin(),
                    m_media->prepared()->request.pointerEvents.cend(), [](const PointerEvent &ev) {
                        return ev.kind == QLatin1String("key_typing") ||
                               ev.kind == QLatin1String("key_shortcut");
                    });
    return QVariantMap{
        {QStringLiteral("sourceHasAudio"), srcAudio},
        {QStringLiteral("microphoneHasAudio"), micAudio},
        {QStringLiteral("anyAudio"), srcAudio || micAudio},
        {QStringLiteral("isSegmentScope"), segId.has_value() && segIndex >= 0},
        {QStringLiteral("segmentIndex"), segIndex},
        {QStringLiteral("segmentTotal"), segTotal},
        {QStringLiteral("segmentRangeText"), segRangeText},
        {QStringLiteral("playheadOutsideSegment"), outsideSeg},
        {QStringLiteral("hasSegmentOverride"), hasOverride},
        {QStringLiteral("systemVolume"), sysVol},
        {QStringLiteral("systemMuted"), sysMute},
        {QStringLiteral("microphoneVolume"), micVol},
        {QStringLiteral("microphoneMuted"), micMute},
        {QStringLiteral("typingEnabled"), isound.typingEnabled},
        {QStringLiteral("typingVoice"), isound.typingEnabled
                                            ? InteractionSoundMix::typingId(isound.typing)
                                            : QStringLiteral("off")},
        {QStringLiteral("typingVolume"), isound.typingVolume},
        {QStringLiteral("clickEnabled"), isound.clickEnabled},
        {QStringLiteral("clickVoice"), isound.clickEnabled
                                           ? InteractionSoundMix::clickId(isound.click)
                                           : QStringLiteral("off")},
        {QStringLiteral("clickVolume"), isound.clickVolume},
        {QStringLiteral("motionEnabled"), isound.motionEnabled},
        {QStringLiteral("motionVoice"), isound.motionEnabled
                                            ? InteractionSoundMix::motionId(isound.motion)
                                            : QStringLiteral("off")},
        {QStringLiteral("motionVolume"), isound.motionVolume},
        {QStringLiteral("hasKeyboardEvents"), hasKbEvents},
    };
}

QVariantList EditorInspectorController::interactionSoundVoices() const {
    auto makeEntry = [](const QString &category, const QString &id, const QString &voiceKey,
                        const QString &title) {
        QVariantList bars;
        for (double v : InteractionSoundBank::waveformPreviewBars(voiceKey, 16))
            bars.append(v);
        return QVariantMap{
            {QStringLiteral("category"), category},
            {QStringLiteral("id"), id},
            {QStringLiteral("voiceKey"), voiceKey},
            {QStringLiteral("title"), title},
            {QStringLiteral("bars"), bars},
        };
    };
    return QVariantList{
        makeEntry(QStringLiteral("typing"), QStringLiteral("felt"), QStringLiteral("typing.felt"),
                  trText("毛毡")),
        makeEntry(QStringLiteral("typing"), QStringLiteral("walnut"),
                  QStringLiteral("typing.walnut"), trText("胡桃")),
        makeEntry(QStringLiteral("typing"), QStringLiteral("laptop"),
                  QStringLiteral("typing.laptop"), trText("轻薄本")),
        makeEntry(QStringLiteral("typing"), QStringLiteral("typewriter"),
                  QStringLiteral("typing.typewriter"), trText("打字机")),
        makeEntry(QStringLiteral("click"), QStringLiteral("quiet"), QStringLiteral("click.quiet"),
                  trText("静音微动")),
        makeEntry(QStringLiteral("click"), QStringLiteral("crisp"), QStringLiteral("click.crisp"),
                  trText("清脆微动")),
        makeEntry(QStringLiteral("click"), QStringLiteral("trackpad"),
                  QStringLiteral("click.trackpad"), trText("触控板")),
        makeEntry(QStringLiteral("motion"), QStringLiteral("original"),
                  QStringLiteral("motion.original.push"), trText("原生推进")),
        makeEntry(QStringLiteral("motion"), QStringLiteral("bass"),
                  QStringLiteral("motion.bass.push"), trText("低频推进")),
    };
}

QVariantList EditorInspectorController::stylePresetsList() const {
    QVariantList out;
    for (const auto &p : m_presets) {
        out.append(QVariantMap{
            {QStringLiteral("id"), p.id},
            {QStringLiteral("name"), p.name},
            {QStringLiteral("isActive"), p.id == m_activePresetId},
            {QStringLiteral("isDefault"), p.id == m_defaultPresetId},
            {QStringLiteral("includesCrop"), p.includesCrop()},
            {QStringLiteral("hasAvailableBackground"),
             p.hasAvailableBackground(m_presetStore.assetsDirectory())},
        });
    }
    return out;
}

QString EditorInspectorController::activeStylePresetName() const {
    for (const auto &p : m_presets) {
        if (p.id == m_activePresetId)
            return p.name;
    }
    return {};
}

bool EditorInspectorController::scenePresetIsModified() const {
    if (!m_activePresetSnapshot || !committedProject())
        return false;
    const auto zoomScale =
        m_preferences ? std::optional<double>(m_preferences->rememberedZoomCreationScale())
                      : std::nullopt;
    return !m_activePresetSnapshot->matchesConfiguration(*committedProject(), zoomScale);
}

// MARK: - Continuous interactions & command helpers

void EditorInspectorController::beginContinuousEdit(const QString &scope) {
    if (!m_store)
        return;
    m_store->beginContinuousInteraction(scopeFromName(scope), m_store->selection());
}

void EditorInspectorController::commitContinuousEdit(const QString &actionName) {
    if (!m_store || !m_store->hasInteraction())
        return;
    try {
        m_store->commitInteraction(actionName.isEmpty() ? std::nullopt
                                                        : std::optional<QString>(actionName));
    } catch (const std::exception &e) {
        m_store->cancelInteraction();
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorInspectorController::cancelContinuousEdit() {
    if (m_store)
        m_store->cancelInteraction();
}

void EditorInspectorController::performCommand(const ProjectCommand &cmd, const QString &actionName) {
    if (!m_store)
        return;
    try {
        m_store->perform(cmd, actionName);
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorInspectorController::mutateCanvas(const std::function<void(CanvasStyle &)> &fn,
                                             bool live, const QString &actionName) {
    if (!m_store)
        return;
    if (live) {
        m_store->beginContinuousInteraction(EditorInteractionCommandScope::canvas);
        m_store->updateInteraction([fn](RecorderProject &p) { fn(p.canvas); });
    } else {
        const auto before = m_store->project().canvas;
        auto after = before;
        fn(after);
        if (auto cmd = ProjectCommand::replacing(before, after))
            performCommand(*cmd, actionName);
    }
}

void EditorInspectorController::mutateCamera(const std::function<void(CameraStyle &)> &fn,
                                             bool live, const QString &actionName) {
    if (!m_store)
        return;
    if (live) {
        m_store->beginContinuousInteraction(EditorInteractionCommandScope::camera);
        m_store->updateInteraction([fn](RecorderProject &p) { fn(p.camera); });
    } else {
        const auto before = m_store->project().camera;
        auto after = before;
        fn(after);
        if (auto cmd = ProjectCommand::replacing(before, after))
            performCommand(*cmd, actionName);
    }
}

void EditorInspectorController::mutateCursor(const std::function<void(CursorStyle &)> &fn,
                                             bool live, const QString &actionName) {
    if (!m_store)
        return;
    if (live) {
        m_store->beginContinuousInteraction(EditorInteractionCommandScope::cursor);
        m_store->updateInteraction([fn](RecorderProject &p) { fn(p.cursorStyle); });
    } else {
        const auto before = m_store->project().cursorStyle;
        auto after = before;
        fn(after);
        if (auto cmd = ProjectCommand::replacing(before, after))
            performCommand(*cmd, actionName);
    }
}

void EditorInspectorController::mutateMotion(const std::function<void(MotionStyle &)> &fn,
                                             bool live, const QString &actionName) {
    if (!m_store)
        return;
    if (live) {
        m_store->beginContinuousInteraction(EditorInteractionCommandScope::motion);
        m_store->updateInteraction([fn](RecorderProject &p) { fn(p.motion); });
    } else {
        const auto before = m_store->project().motion;
        auto after = before;
        fn(after);
        if (auto cmd = ProjectCommand::replacing(before, after))
            performCommand(*cmd, actionName);
    }
}

void EditorInspectorController::mutateOpening(const std::function<void(OpeningSequence &)> &fn,
                                              bool live, const QString &actionName) {
    if (!m_store)
        return;
    if (live) {
        m_store->beginContinuousInteraction(EditorInteractionCommandScope::project);
        m_store->updateInteraction([fn](RecorderProject &p) {
            fn(p.openingSequence);
            p.openingSequence.normalizeTiming();
        });
    } else {
        const auto before = m_store->project().openingSequence;
        auto after = before;
        fn(after);
        after.normalizeTiming();
        if (auto cmd = ProjectCommand::replacing(before, after))
            performCommand(*cmd, actionName);
    }
}

void EditorInspectorController::mutateTimelineSelection(
    const std::function<void(ProjectTimeline &)> &fn, bool live, const QString &actionName) {
    if (!m_store)
        return;
    if (live) {
        m_store->beginContinuousInteraction(EditorInteractionCommandScope::selection,
                                            m_store->selection());
        m_store->updateInteraction([fn](RecorderProject &p) { fn(p.timeline); });
    } else {
        auto tl = m_store->project().timeline;
        fn(tl);
        try {
            m_store->replaceTimeline(tl, actionName);
        } catch (const std::exception &e) {
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    }
}

// MARK: - Background & Wallpaper actions

void EditorInspectorController::loadWallpapersIfNeeded() {
    if (m_wallpapers)
        m_wallpapers->loadIfNeeded();
}

void EditorInspectorController::refreshWallpapers() {
    if (m_wallpapers)
        m_wallpapers->refresh();
}

void EditorInspectorController::selectSystemWallpaper(const QString &path, bool isVideo) {
    if (path.isEmpty())
        return;
    mutateCanvas(
        [path, isVideo](CanvasStyle &c) {
            c.backgroundSource.kind =
                isVideo ? BackgroundSource::Kind::systemVideo : BackgroundSource::Kind::systemImage;
            c.backgroundSource.value = path;
        },
        false, isVideo ? QStringLiteral("选择屏保视频") : QStringLiteral("选择系统壁纸"));
}

void EditorInspectorController::captureCurrentDesktopWallpaperStatic() {
    if (m_capturingDesktopWallpaper || !m_store || !m_owner)
        return;
    m_capturingDesktopWallpaper = true;
    m_desktopWallpaperCaptureStatus = QStringLiteral("正在捕获当前桌面壁纸…");
    emit wallpapersChanged();
    QPointer<EditorInspectorController> self(this);
    (void)QtConcurrent::run([self] {
        QString err;
        const QImage img = LiveDesktopWallpaperCapture::captureStaticImage(&err);
        QString tempPath;
        if (!img.isNull()) {
            tempPath = QDir::temp().filePath(
                QStringLiteral("dogsc_desktop_wp_%1.png")
                    .arg(QDateTime::currentMSecsSinceEpoch()));
            if (!img.save(tempPath, "PNG")) {
                tempPath.clear();
                err = QStringLiteral("保存桌面壁纸图片失败。");
            }
        }
        QMetaObject::invokeMethod(
            self,
            [self, tempPath, err] {
                if (!self)
                    return;
                self->m_capturingDesktopWallpaper = false;
                self->m_desktopWallpaperCaptureStatus.clear();
                emit self->wallpapersChanged();
                if (!tempPath.isEmpty()) {
                    self->chooseCustomWallpaperFile(tempPath);
                    QFile::remove(tempPath);
                } else if (!err.isEmpty()) {
                    emit self->errorOccurred(err);
                }
            },
            Qt::QueuedConnection);
    });
}

void EditorInspectorController::captureCurrentDesktopWallpaperDynamic() {
    if (m_capturingDesktopWallpaper || !m_store || !m_owner)
        return;
    m_capturingDesktopWallpaper = true;
    m_desktopWallpaperCaptureStatus = QStringLiteral("正在录制当前动态壁纸… 0%");
    m_desktopCaptureCancel->store(false, std::memory_order_relaxed);
    emit wallpapersChanged();
    QPointer<EditorInspectorController> self(this);
    auto cancel = m_desktopCaptureCancel;
    (void)QtConcurrent::run([self, cancel] {
        QString err;
        const QString tempPath = QDir::temp().filePath(
            QStringLiteral("dogsc_desktop_live_wp_%1.mp4")
                .arg(QDateTime::currentMSecsSinceEpoch()));
        int lastPct = -1;
        const bool ok = LiveDesktopWallpaperCapture::captureDynamicVideo(
            tempPath, 6.0, 30,
            [self, &lastPct](double progress) {
                const int pct = std::clamp(int(std::lround(progress * 100.0)), 0, 100);
                if (pct == lastPct)
                    return;
                lastPct = pct;
                QMetaObject::invokeMethod(
                    self,
                    [self, pct] {
                        if (!self || !self->m_capturingDesktopWallpaper)
                            return;
                        self->m_desktopWallpaperCaptureStatus =
                            QStringLiteral("正在录制当前动态壁纸… %1%").arg(pct);
                        emit self->wallpapersChanged();
                    },
                    Qt::QueuedConnection);
            },
            cancel.get(), &err);
        QMetaObject::invokeMethod(
            self,
            [self, ok, tempPath, err] {
                if (!self) {
                    QFile::remove(tempPath);
                    return;
                }
                self->m_capturingDesktopWallpaper = false;
                self->m_desktopWallpaperCaptureStatus.clear();
                emit self->wallpapersChanged();
                if (ok && QFileInfo::exists(tempPath)) {
                    self->chooseCustomWallpaperFile(tempPath);
                } else if (!err.isEmpty()) {
                    emit self->errorOccurred(err);
                }
                QFile::remove(tempPath);
            },
            Qt::QueuedConnection);
    });
}

void EditorInspectorController::chooseCustomWallpaperUrl(const QUrl &url) {
    chooseCustomWallpaperFile(url.isLocalFile() ? url.toLocalFile() : url.toString());
}

void EditorInspectorController::chooseCustomWallpaperFile(const QString &filePath) {
    if (filePath.isEmpty() || !m_store)
        return;
    const bool isVideo = SystemWallpaperLibrary::isVideoPath(filePath);
    if (SystemWallpaperLibrary::isSystemManagedMediaPath(filePath)) {
        selectSystemWallpaper(filePath, isVideo);
        return;
    }
    if (!m_owner)
        return;
    const QString relPath = m_owner->importBackgroundAssetFile(filePath);
    if (relPath.isEmpty())
        return;
    mutateCanvas(
        [relPath, isVideo](CanvasStyle &c) {
            c.backgroundSource.kind = isVideo ? BackgroundSource::Kind::projectVideo
                                              : BackgroundSource::Kind::projectImage;
            c.backgroundSource.value = relPath;
        },
        false, QStringLiteral("选择自定义壁纸"));
}

void EditorInspectorController::selectBackgroundPattern(const QString &presetName) {
    if (presetName.isEmpty())
        return;
    mutateCanvas(
        [presetName](CanvasStyle &c) {
            c.backgroundSource.kind = BackgroundSource::Kind::pattern;
            c.backgroundSource.value = presetName;
        },
        false, QStringLiteral("选择纹理网格"));
}

void EditorInspectorController::selectDynamicBackground(const QString &presetName) {
    if (presetName.isEmpty())
        return;
    mutateCanvas(
        [presetName](CanvasStyle &c) {
            c.backgroundSource.kind = BackgroundSource::Kind::dynamicFlow;
            c.backgroundSource.value = presetName;
        },
        false, QStringLiteral("选择动态背景"));
}

// MARK: - Canvas layout & mockup

void EditorInspectorController::setCanvasNumber(const QString &field, double value, bool live,
                                                const QString &actionName) {
    if (!std::isfinite(value))
        return;
    mutateCanvas(
        [field, value](CanvasStyle &c) {
            if (field == QLatin1String("padding"))
                c.padding = std::clamp(value, 0.0, 360.0);
            else if (field == QLatin1String("cornerRadius")) {
                const double v = std::clamp(value, 0.0, 160.0);
                if (c.screenFrame == ScreenFrameStyle::none)
                    c.cornerRadius = v;
                else
                    c.screenFrameContentCornerRadius = v;
            } else if (field == QLatin1String("borderWidth"))
                c.borderWidth = std::clamp(value, 0.0, 40.0);
            else if (field == QLatin1String("insetOpacity"))
                c.insetOpacity = std::clamp(value, 0.0, 1.0);
            else if (field == QLatin1String("shadowStrength"))
                c.shadowStrength = std::clamp(value, 0.0, 1.0);
            else if (field == QLatin1String("backgroundBlur"))
                c.backgroundBlur = std::clamp(value, 0.0, 60.0);
            else if (field == QLatin1String("contentScale"))
                c.contentScale = std::clamp(value, 0.25, 4.0);
            else if (field == QLatin1String("patternScale"))
                c.patternScale = std::clamp(value, 0.5, 5.0);
            else if (field == QLatin1String("patternOpacity"))
                c.patternOpacity = std::clamp(value, 0.0, 1.0);
            else if (field == QLatin1String("screenFrameScale"))
                c.screenFrameScale = std::clamp(value, 0.6, 1.6);
            else if (field == QLatin1String("screenFrameToolbarScale"))
                c.screenFrameToolbarScale = std::clamp(value, 0.65, 1.6);
            else if (field == QLatin1String("screenFrameOuterCornerRadius"))
                c.screenFrameOuterCornerRadius = std::clamp(value, 0.0, 160.0);
        },
        live, actionName);
}

void EditorInspectorController::setCanvasPosition(double x, double y, bool live) {
    mutateCanvas(
        [x, y](CanvasStyle &c) {
            c.contentPosition = {std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0)};
        },
        live, QStringLiteral("移动屏幕素材"));
}

void EditorInspectorController::resetScreenLayout() {
    mutateCanvas(
        [](CanvasStyle &c) {
            c.contentScale = 1.0;
            c.contentPosition = {0.5, 0.5};
        },
        false, QStringLiteral("居中屏幕素材"));
}

void EditorInspectorController::setCanvasBorderColor(const QString &hex, bool live) {
    const auto parsed = HexColor::parse(hex);
    if (!parsed)
        return;
    mutateCanvas([parsed](CanvasStyle &c) { c.borderColor = *parsed; }, live,
                 QStringLiteral("调整描边颜色"));
}

void EditorInspectorController::setScreenFrameStyle(const QString &styleId) {
    const auto style = screenFrameFromId(styleId);
    mutateCanvas([style](CanvasStyle &c) { c.applyScreenFrameStyle(style); }, false,
                 QStringLiteral("切换屏幕样机"));
}

void EditorInspectorController::resetScreenFrameDefaults() {
    mutateCanvas(
        [](CanvasStyle &c) {
            const QString keptTitle = c.screenFrameTitle;
            const QString keptAddr = c.screenFrameBrowserAddress;
            c.applyScreenFrameStyle(c.screenFrame);
            c.screenFrameTitle = keptTitle;
            c.screenFrameBrowserAddress = keptAddr;
        },
        false, QStringLiteral("还原样机默认外观"));
}

void EditorInspectorController::seekSelectedAudioSegment() {
    const auto segId = selectedPrimarySegmentId();
    if (!segId || !m_media || !m_media->mediaPlan() || !m_playback)
        return;
    for (const auto &seg : m_media->mediaPlan()->timeline.segments()) {
        if (seg.id == *segId) {
            m_playback->seek(seg.outputStart, true);
            return;
        }
    }
}

void EditorInspectorController::setScreenFrameText(const QString &field, const QString &text) {
    mutateCanvas(
        [field, text](CanvasStyle &c) {
            if (field == QLatin1String("title"))
                c.screenFrameTitle = text;
            else if (field == QLatin1String("address"))
                c.screenFrameBrowserAddress = text;
        },
        false, QStringLiteral("修改样机标题"));
}

// MARK: - Screen optics, lens textures, picture color & built-in scene looks

void EditorInspectorController::applyBuiltInSceneLook(const QString &lookId) {
    if (!m_store)
        return;
    const auto parsed = parseSceneLookId(lookId);
    if (!parsed)
        return;
    const auto &cur = m_store->project();
    const bool cameraOnly = cur.capture.source == CaptureSource::cameraOnly || !cur.media ||
                            cur.media->screen.relativePath.isEmpty();
    const RecorderProject updated = applySceneLook(cur, *parsed, cameraOnly);
    if (auto cmd = ProjectCommand::replacing(cur, updated))
        performCommand(*cmd, QStringLiteral("应用内置场景风格"));
}

void EditorInspectorController::setPictureColorLook(const QString &lookId) {
    const auto parsed = PictureColor::parseLook(lookId);
    if (!parsed)
        return;
    mutateCanvas([look = *parsed](CanvasStyle &c) { c.pictureColor.look = look; }, false,
                 QStringLiteral("切换画面调色风格"));
}

void EditorInspectorController::setPictureColorNumber(const QString &field, double value, bool live,
                                                      const QString &actionName) {
    if (!std::isfinite(value))
        return;
    mutateCanvas(
        [field, value](CanvasStyle &c) {
            if (field == QLatin1String("saturation"))
                c.pictureColor.saturation = std::clamp(value, 0.0, 1.8);
            else if (field == QLatin1String("brightness"))
                c.pictureColor.brightness = std::clamp(value, -0.5, 0.5);
            else if (field == QLatin1String("contrast"))
                c.pictureColor.contrast = std::clamp(value, 0.5, 1.5);
            else if (field == QLatin1String("warmth"))
                c.pictureColor.warmth = std::clamp(value, -1.0, 1.0);
        },
        live, actionName);
}

void EditorInspectorController::resetPictureColor() {
    mutateCanvas([](CanvasStyle &c) { c.pictureColor = PictureColor{}; }, false,
                 QStringLiteral("还原画面调色"));
}

void EditorInspectorController::setScreenLensScope(const QString &scopeId) {
    const auto parsed = parseScreenEffectScope(scopeId);
    if (!parsed)
        return;
    mutateCanvas([scope = *parsed](CanvasStyle &c) { c.lens.effectScope = scope; }, false,
                 QStringLiteral("切换画面特效范围"));
}

void EditorInspectorController::setScreenLensTexture(const QString &textureId) {
    const auto parsed = textureId == QLatin1String("none") ? std::optional<LensTexture>{}
                                                           : parseLensTexture(textureId);
    if (textureId != QLatin1String("none") && !parsed)
        return;
    mutateCanvas([tex = parsed](CanvasStyle &c) { c.lens.texture = tex; }, false,
                 QStringLiteral("切换镜头质感"));
}

void EditorInspectorController::setScreenLensBool(const QString &field, bool value,
                                                  const QString &actionName) {
    mutateCanvas(
        [field, value](CanvasStyle &c) {
            if (field == QLatin1String("usesDiagonalFocus"))
                c.lens.usesDiagonalFocus = value;
            else if (field == QLatin1String("motionBlur"))
                c.lens.motionBlur = value;
            else if (field == QLatin1String("tracksCursor"))
                c.lens.tracksCursor = value;
        },
        false, actionName);
}

void EditorInspectorController::setScreenLensNumber(const QString &field, double value, bool live,
                                                    const QString &actionName) {
    if (!std::isfinite(value))
        return;
    mutateCanvas(
        [field, value](CanvasStyle &c) {
            if (field == QLatin1String("depth"))
                c.lens.depth = std::clamp(value, 0.0, 1.0);
            else if (field == QLatin1String("focusDirection"))
                c.lens.focusDirection = std::clamp(value, -1.0, 1.0);
            else if (field == QLatin1String("focusAngle"))
                c.lens.focusAngle = std::clamp(value, -90.0, 90.0);
            else if (field == QLatin1String("vignette"))
                c.lens.vignette = std::clamp(value, 0.0, 1.0);
            else if (field == QLatin1String("motionBlurStrength"))
                c.lens.motionBlurStrength = std::clamp(value, 0.0, 1.0);
            else if (field == QLatin1String("textureStrength"))
                c.lens.textureStrength = std::clamp(value, 0.0, 1.0);
            else if (field == QLatin1String("scanlineStrength"))
                c.lens.scanlineStrength = std::clamp(value, 0.0, 1.0);
        },
        live, actionName);
    if (!live && m_preferences && field == QLatin1String("vignette")) {
        const double v = std::clamp(value, 0.0, 1.0);
        m_preferences->rememberShotVignette(v > 1e-4 ? std::optional<double>(v) : std::nullopt);
    }
}

void EditorInspectorController::resetScreenLens() {
    mutateCanvas([](CanvasStyle &c) { c.lens = RecordingLens{}; }, false,
                 QStringLiteral("还原画面特效"));
}

void EditorInspectorController::addScreenEffectClipAtPlayhead() {
    if (!m_store)
        return;
    const double outDur = std::max(outputDuration(), 0.5);
    const double start = std::clamp(playbackTime(), 0.0, std::max(outDur - 0.5, 0.0));
    const double dur = std::clamp(2.5, 0.25, std::max(outDur - start, 0.25));
    auto project = m_store->project();
    ScreenEffectClip clip;
    clip.startTime = start;
    clip.duration = dur;
    clip.lens = project.canvas.lens;
    if (!clip.lens.hasScreenEffects()) {
        clip.lens.depth = 0.45;
        clip.lens.vignette = 0.25;
    }
    clip.components = LensComponents::appearance;
    project.timeline.screenEffectClips.append(clip);
    if (auto cmd = ProjectCommand::replacing(m_store->project(), project))
        performCommand(*cmd, QStringLiteral("添加画面特效片段"));
}

void EditorInspectorController::deleteScreenEffectClip(const QString &clipId) {
    if (!m_store || clipId.isEmpty())
        return;
    auto project = m_store->project();
    auto &clips = project.timeline.screenEffectClips;
    const int before = clips.size();
    clips.erase(std::remove_if(clips.begin(), clips.end(),
                               [&clipId](const ScreenEffectClip &c) { return c.id == clipId; }),
                clips.end());
    if (clips.size() == before)
        return;
    if (auto cmd = ProjectCommand::replacing(m_store->project(), project))
        performCommand(*cmd, QStringLiteral("删除画面特效片段"));
}

// MARK: - Crop numeric steppers

void EditorInspectorController::setCropEdgePixels(const QString &edge, int pixels) {
    if (!m_store || !m_owner || !m_owner->isCropping())
        return;
    const QSizeF px = m_owner->sourcePixelSize();
    const bool horiz = edge == QLatin1String("left") || edge == QLatin1String("right");
    const double dim = std::max(horiz ? px.width() : px.height(), 1.0);
    const double norm = std::clamp(double(pixels) / dim, 0.0, 1.0);
    const auto cur = m_store->previewProject().canvas.crop.clamped();
    double left = cur.x;
    double right = std::max(1.0 - (cur.x + cur.width), 0.0);
    double top = cur.y;
    double bottom = std::max(1.0 - (cur.y + cur.height), 0.0);
    const double minSpan = std::clamp(24.0 / dim, 0.001, 0.5);
    if (edge == QLatin1String("left"))
        left = std::min(norm, std::max(1.0 - right - minSpan, 0.0));
    else if (edge == QLatin1String("right"))
        right = std::min(norm, std::max(1.0 - left - minSpan, 0.0));
    else if (edge == QLatin1String("top"))
        top = std::min(norm, std::max(1.0 - bottom - minSpan, 0.0));
    else if (edge == QLatin1String("bottom"))
        bottom = std::min(norm, std::max(1.0 - top - minSpan, 0.0));
    const auto next = NormalizedCrop::fromEdges(left, right, top, bottom);
    m_store->updateInteraction([next](RecorderProject &p) { p.canvas.crop = next; });
}

void EditorInspectorController::adjustCropEdgePixels(const QString &edge, int delta) {
    const auto info = cropInfo();
    int current = 0;
    int maxVal = 0;
    if (edge == QLatin1String("left")) {
        current = info.value(QStringLiteral("leftPx")).toInt();
        maxVal = info.value(QStringLiteral("maxLeftPx")).toInt();
    } else if (edge == QLatin1String("right")) {
        current = info.value(QStringLiteral("rightPx")).toInt();
        maxVal = info.value(QStringLiteral("maxRightPx")).toInt();
    } else if (edge == QLatin1String("top")) {
        current = info.value(QStringLiteral("topPx")).toInt();
        maxVal = info.value(QStringLiteral("maxTopPx")).toInt();
    } else if (edge == QLatin1String("bottom")) {
        current = info.value(QStringLiteral("bottomPx")).toInt();
        maxVal = info.value(QStringLiteral("maxBottomPx")).toInt();
    }
    setCropEdgePixels(edge, std::clamp(current + delta, 0, maxVal));
}

bool EditorInspectorController::setCropEdgeText(const QString &edge, const QString &text) {
    QString norm = text.trimmed().toLower();
    norm.replace(QStringLiteral("，"), QStringLiteral("."));
    norm.replace(QStringLiteral(","), QStringLiteral("."));
    for (const char *tok : {"像素", "pixels", "pixel", "px"})
        norm.replace(QString::fromUtf8(tok), QString{});
    norm = norm.trimmed();
    bool ok = false;
    const double v = norm.toDouble(&ok);
    if (!ok || !std::isfinite(v))
        return false;
    setCropEdgePixels(edge, std::max(int(std::lround(v)), 0));
    return true;
}

// MARK: - Primary Segment Inspector

void EditorInspectorController::setSelectedSegmentRate(double rate) {
    const auto segId = selectedPrimarySegmentId();
    if (!segId || !m_timeline)
        return;
    m_timeline->setPrimarySegmentRate(*segId, rate);
}

void EditorInspectorController::splitSelectedSegment() {
    if (m_timeline)
        m_timeline->splitAtPlayhead();
}

void EditorInspectorController::restoreSelectedSegmentGap(const QString &which) {
    const auto segId = selectedPrimarySegmentId();
    const auto *plan = m_media ? m_media->mediaPlan() : nullptr;
    if (!segId || !m_store || !plan)
        return;
    const auto &map = plan->timeline;
    const auto &segs = map.segments();
    int idx = -1;
    for (int i = 0; i < segs.size(); ++i) {
        if (segs[i].id == *segId) {
            idx = i;
            break;
        }
    }
    if (idx < 0)
        return;
    const QString restoredId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    try {
        if (which == QLatin1String("leading")) {
            m_store->replaceTimeline(
                restorePrimaryLeadingGap(m_store->project().timeline, restoredId,
                                         fullSourceDuration()),
                QStringLiteral("还原开头剪切"));
        } else if (which == QLatin1String("trailing")) {
            m_store->replaceTimeline(
                restorePrimaryTrailingGap(m_store->project().timeline, restoredId,
                                          fullSourceDuration()),
                QStringLiteral("还原结尾剪切"));
        } else if (which == QLatin1String("before") && idx > 0 && m_timeline) {
            m_timeline->restoreCutGap(segs[idx - 1].id, *segId);
        } else if (which == QLatin1String("after") && idx + 1 < segs.size() && m_timeline) {
            m_timeline->restoreCutGap(*segId, segs[idx + 1].id);
        }
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorInspectorController::mergeSelectedSegmentWithNext() {
    const auto segId = selectedPrimarySegmentId();
    const auto *plan = m_media ? m_media->mediaPlan() : nullptr;
    if (!segId || !m_timeline || !plan)
        return;
    const auto &segs = plan->timeline.segments();
    for (int i = 0; i + 1 < segs.size(); ++i) {
        if (segs[i].id == *segId) {
            m_timeline->mergeAdjacentSegments(segs[i].id, segs[i + 1].id);
            return;
        }
    }
}

void EditorInspectorController::deleteSelectedSegment() {
    if (m_timeline)
        m_timeline->deleteSelection();
}

void EditorInspectorController::enableSelectedSegmentSceneStyle() {
    const auto segId = selectedPrimarySegmentId();
    if (!segId || !m_store)
        return;
    const auto &proj = m_store->project();
    if (proj.timeline.segmentSceneStyles.contains(*segId))
        return;
    auto tl = proj.timeline;
    tl.segmentSceneStyles[*segId] =
        SegmentSceneStyle::capture(proj.canvas, proj.camera, proj.cursorStyle, proj.motion);
    try {
        m_store->replaceTimeline(tl, QStringLiteral("启用片段独立外观"));
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorInspectorController::resetSelectedSegmentSceneStyle() {
    const auto segId = selectedPrimarySegmentId();
    if (!segId || !m_store)
        return;
    auto tl = m_store->project().timeline;
    if (!tl.segmentSceneStyles.remove(*segId))
        return;
    try {
        m_store->replaceTimeline(tl, QStringLiteral("恢复片段跟随全局外观"));
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorInspectorController::setSelectedSegmentStyleNumber(const QString &field, double value,
                                                              bool live,
                                                              const QString &actionName) {
    const auto segId = selectedPrimarySegmentId();
    if (!segId || !m_store || !std::isfinite(value))
        return;
    const QString id = *segId;
    const auto &baseProj = m_store->project();
    const auto fallbackStyle = SegmentSceneStyle::capture(baseProj.canvas, baseProj.camera,
                                                          baseProj.cursorStyle, baseProj.motion);
    mutateTimelineSelection(
        [id, field, value, fallbackStyle](ProjectTimeline &tl) {
            if (!tl.segmentSceneStyles.contains(id))
                tl.segmentSceneStyles[id] = fallbackStyle;
            auto &st = tl.segmentSceneStyles[id];
            if (field == QLatin1String("padding"))
                st.canvas.padding = std::clamp(value, 0.0, 400.0);
            else if (field == QLatin1String("cornerRadius"))
                st.canvas.cornerRadius = std::clamp(value, 0.0, 200.0);
            else if (field == QLatin1String("backgroundBlur"))
                st.canvas.backgroundBlur = std::clamp(value, 0.0, 60.0);
            else if (field == QLatin1String("cameraSize"))
                st.camera.size = std::clamp(value, 0.05, 0.8);
            else if (field == QLatin1String("cameraRoundness"))
                st.camera.roundness = std::clamp(value, 0.0, 1.0);
        },
        live, actionName.isEmpty() ? QStringLiteral("调整片段外观") : actionName);
}

void EditorInspectorController::setSelectedSegmentCameraHidden(bool hidden) {
    const auto segId = selectedPrimarySegmentId();
    if (!segId || !m_store)
        return;
    const QString id = *segId;
    const auto &baseProj = m_store->project();
    const auto fallbackStyle = SegmentSceneStyle::capture(baseProj.canvas, baseProj.camera,
                                                          baseProj.cursorStyle, baseProj.motion);
    mutateTimelineSelection(
        [id, hidden, fallbackStyle](ProjectTimeline &tl) {
            if (!tl.segmentSceneStyles.contains(id))
                tl.segmentSceneStyles[id] = fallbackStyle;
            tl.segmentSceneStyles[id].camera.isHidden = hidden;
        },
        false, hidden ? QStringLiteral("当前片段隐藏摄像头") : QStringLiteral("当前片段显示摄像头"));
}

void EditorInspectorController::setSelectedSegmentTransition(const QString &kind, double duration) {
    const auto segId = selectedPrimarySegmentId();
    if (!segId || !m_store)
        return;
    const QString id = *segId;
    SegmentTransition tr;
    if (kind == QLatin1String("none"))
        tr.kind = SegmentTransitionKind::none;
    else if (kind == QLatin1String("dipToBlack"))
        tr.kind = SegmentTransitionKind::dipToBlack;
    else
        tr.kind = SegmentTransitionKind::smoothSettle;
    tr.duration = std::clamp(std::isfinite(duration) ? duration : 0.24, 0.05, 2.0);
    mutateTimelineSelection(
        [id, tr](ProjectTimeline &tl) { tl.segmentTransitions[id] = tr; }, false,
        QStringLiteral("调整片段入场过渡"));
}

void EditorInspectorController::setSelectedSubtitleText(const QString &text,
                                                        const QString &secondaryText) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::subtitle)
        return;
    const QString id = sel->id;
    mutateTimelineSelection(
        [id, text, secondaryText](ProjectTimeline &tl) {
            for (auto &c : tl.subtitleCues) {
                if (c.id == id) {
                    c.text = text;
                    const QString sec = secondaryText.trimmed();
                    c.secondaryText = sec.isEmpty() ? std::nullopt : std::optional<QString>(sec);
                    break;
                }
            }
        },
        false, QStringLiteral("编辑字幕文字"));
}

void EditorInspectorController::setSubtitleStyleNumber(const QString &field, double value,
                                                       bool live, const QString &actionName) {
    if (!m_store || !std::isfinite(value))
        return;
    mutateTimelineSelection(
        [field, value](ProjectTimeline &tl) {
            if (!tl.subtitleStyle)
                tl.subtitleStyle = SubtitleStyle{};
            auto &st = *tl.subtitleStyle;
            if (field == QLatin1String("fontScale"))
                st.fontScale = std::clamp(value, 0.015, 0.12);
            else if (field == QLatin1String("bottomMargin"))
                st.bottomMargin = std::clamp(value, 0.01, 0.45);
            else if (field == QLatin1String("backgroundOpacity"))
                st.backgroundOpacity = std::clamp(value, 0.0, 1.0);
            else if (field == QLatin1String("strokeWidth"))
                st.strokeWidth = std::clamp(value, 0.0, 8.0);
        },
        live, actionName.isEmpty() ? QStringLiteral("调整字幕样式") : actionName);
}

void EditorInspectorController::setSubtitleStyleString(const QString &field, const QString &value,
                                                       const QString &actionName) {
    if (!m_store)
        return;
    mutateTimelineSelection(
        [field, value](ProjectTimeline &tl) {
            if (!tl.subtitleStyle)
                tl.subtitleStyle = SubtitleStyle{};
            auto &st = *tl.subtitleStyle;
            if (field == QLatin1String("position")) {
                if (value == QLatin1String("top")) st.position = SubtitlePosition::top;
                else if (value == QLatin1String("center")) st.position = SubtitlePosition::center;
                else st.position = SubtitlePosition::bottom;
            } else if (field == QLatin1String("font")) {
                if (value == QLatin1String("rounded")) st.font = SubtitleFont::rounded;
                else if (value == QLatin1String("serif")) st.font = SubtitleFont::serif;
                else if (value == QLatin1String("mono")) st.font = SubtitleFont::mono;
                else st.font = SubtitleFont::system;
            } else if (field == QLatin1String("entrance")) {
                if (value == QLatin1String("none")) st.entrance = SubtitleEntrance::none;
                else if (value == QLatin1String("rise")) st.entrance = SubtitleEntrance::rise;
                else if (value == QLatin1String("pop")) st.entrance = SubtitleEntrance::pop;
                else if (value == QLatin1String("typewriter"))
                    st.entrance = SubtitleEntrance::typewriter;
                else st.entrance = SubtitleEntrance::fade;
            }
        },
        false, actionName.isEmpty() ? QStringLiteral("调整字幕样式") : actionName);
}

void EditorInspectorController::setSubtitleStyleBool(const QString &field, bool value,
                                                     const QString &actionName) {
    if (!m_store)
        return;
    mutateTimelineSelection(
        [field, value](ProjectTimeline &tl) {
            if (!tl.subtitleStyle)
                tl.subtitleStyle = SubtitleStyle{};
            auto &st = *tl.subtitleStyle;
            if (field == QLatin1String("bold"))
                st.bold = value;
            else if (field == QLatin1String("showsSecondary"))
                st.showsSecondary = value;
        },
        false, actionName.isEmpty() ? QStringLiteral("调整字幕样式") : actionName);
}

void EditorInspectorController::setSubtitleStyleColor(const QString &field, const QString &hex,
                                                      bool live) {
    if (!m_store)
        return;
    const auto parsed = HexColor::parse(hex);
    if (!parsed)
        return;
    const HexColor c = *parsed;
    mutateTimelineSelection(
        [field, c](ProjectTimeline &tl) {
            if (!tl.subtitleStyle)
                tl.subtitleStyle = SubtitleStyle{};
            auto &st = *tl.subtitleStyle;
            if (field == QLatin1String("backgroundColor"))
                st.backgroundColor = c;
            else if (field == QLatin1String("strokeColor"))
                st.strokeColor = c;
            else
                st.textColor = c;
        },
        live, QStringLiteral("调整字幕颜色"));
}

// MARK: - Mosaic & Sticker Inspector

void EditorInspectorController::setMosaicStyle(const QString &style) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::mosaic)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, style](ProjectTimeline &tl) {
            for (auto &c : tl.mosaicClips) {
                if (c.id == id) {
                    c.style = style == QLatin1String("spotlight") ? MosaicEffectStyle::spotlight
                                                                  : MosaicEffectStyle::blur;
                    break;
                }
            }
        },
        false, QStringLiteral("调整区域效果"));
}

void EditorInspectorController::setMosaicTransitionStyle(const QString &style) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::mosaic)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, style](ProjectTimeline &tl) {
            for (auto &c : tl.mosaicClips) {
                if (c.id == id) {
                    if (style == QLatin1String("linear"))
                        c.transitionStyle = MosaicTransitionStyle::linear;
                    else if (style == QLatin1String("smooth"))
                        c.transitionStyle = MosaicTransitionStyle::smooth;
                    else
                        c.transitionStyle = MosaicTransitionStyle::none;
                    break;
                }
            }
        },
        false, QStringLiteral("调整区域效果过渡"));
}

void EditorInspectorController::setMosaicNumber(const QString &field, double value, bool live,
                                                const QString &actionName) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::mosaic || !std::isfinite(value))
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, field, value](ProjectTimeline &tl) {
            for (auto &c : tl.mosaicClips) {
                if (c.id != id)
                    continue;
                if (field == QLatin1String("intensity"))
                    c.intensity = std::clamp(value, 0.0, 1.0);
                else if (field == QLatin1String("spotlightDimming"))
                    c.spotlightDimming = std::clamp(value, 0.0, 0.75);
                else if (field == QLatin1String("cornerRadius"))
                    c.cornerRadius = std::clamp(value, 0.0, 0.5);
                else if (field == QLatin1String("transitionIn"))
                    c.transitionInDuration = std::clamp(value, 0.0, 2.0);
                else if (field == QLatin1String("transitionOut"))
                    c.transitionOutDuration = std::clamp(value, 0.0, 2.0);
                else if (field == QLatin1String("width")) {
                    c.sourceRect.width = std::clamp(value, 0.01, 1.0);
                    c.sourceRect = c.sourceRect.clamped();
                } else if (field == QLatin1String("height")) {
                    c.sourceRect.height = std::clamp(value, 0.01, 1.0);
                    c.sourceRect = c.sourceRect.clamped();
                }
                break;
            }
        },
        live, actionName);
}

void EditorInspectorController::setMosaicCenter(double x, double y, bool live) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::mosaic)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, x, y](ProjectTimeline &tl) {
            for (auto &c : tl.mosaicClips) {
                if (c.id == id) {
                    c.sourceRect.x = std::clamp(x - c.sourceRect.width * 0.5, 0.0,
                                                std::max(1.0 - c.sourceRect.width, 0.0));
                    c.sourceRect.y = std::clamp(y - c.sourceRect.height * 0.5, 0.0,
                                                std::max(1.0 - c.sourceRect.height, 0.0));
                    c.sourceRect = c.sourceRect.clamped();
                    break;
                }
            }
        },
        live, QStringLiteral("移动效果区域"));
}

void EditorInspectorController::removeSelectedOverlay() {
    if (!m_store)
        return;
    try {
        m_store->removeSelectedOverlay();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorInspectorController::setStickerNumber(const QString &field, double value, bool live,
                                                 const QString &actionName) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::sticker || !std::isfinite(value))
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, field, value](ProjectTimeline &tl) {
            for (auto &c : tl.stickerClips) {
                if (c.id != id)
                    continue;
                if (field == QLatin1String("width")) c.width = std::clamp(value, 0.02, 1.5);
                else if (field == QLatin1String("rotationDegrees"))
                    c.rotationDegrees = std::clamp(value, -180.0, 180.0);
                else if (field == QLatin1String("opacity")) c.opacity = std::clamp(value, 0.0, 1.0);
                else if (field == QLatin1String("cornerRadius"))
                    c.cornerRadius = std::clamp(value, 0.0, 160.0);
                else if (field == QLatin1String("borderWidth"))
                    c.borderWidth = std::clamp(value, 0.0, 40.0);
                else if (field == QLatin1String("shadowOpacity"))
                    c.shadowOpacity = std::clamp(value, 0.0, 1.0);
                else if (field == QLatin1String("shadowRadius"))
                    c.shadowRadius = std::clamp(value, 0.0, 80.0);
                else if (field == QLatin1String("backdropBlur"))
                    c.backdropBlur = std::clamp(value, 0.0, 60.0);
                else if (field == QLatin1String("enterDuration"))
                    c.enterDuration = std::clamp(value, 0.0, 2.0);
                else if (field == QLatin1String("exitDuration"))
                    c.exitDuration = std::clamp(value, 0.0, 2.0);
                break;
            }
        },
        live, actionName);
}

void EditorInspectorController::setStickerPosition(double x, double y, bool live) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::sticker)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, x, y](ProjectTimeline &tl) {
            for (auto &c : tl.stickerClips) {
                if (c.id == id) {
                    c.position = {std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0)};
                    break;
                }
            }
        },
        live, QStringLiteral("移动贴图"));
}

void EditorInspectorController::setStickerBool(const QString &field, bool value,
                                               const QString &actionName) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::sticker)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, field, value](ProjectTimeline &tl) {
            for (auto &c : tl.stickerClips) {
                if (c.id != id)
                    continue;
                if (field == QLatin1String("backdropBlurIncludesCamera"))
                    c.backdropBlurIncludesCamera = value;
                else if (field == QLatin1String("hidesScreen"))
                    c.hidesScreen = value;
                else if (field == QLatin1String("hidesCamera"))
                    c.hidesCamera = value;
                else if (field == QLatin1String("aboveCamera"))
                    c.aboveCamera = value;
                break;
            }
        },
        false, actionName);
}

void EditorInspectorController::setVideoClipNumber(const QString &field, double value, bool live,
                                                   const QString &actionName) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::videoClip)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, field, value](ProjectTimeline &tl) {
            for (auto &c : tl.videoClips) {
                if (c.id != id)
                    continue;
                if (field == QLatin1String("width")) c.width = std::clamp(value, 0.05, 1.5);
                else if (field == QLatin1String("opacity")) c.opacity = std::clamp(value, 0.0, 1.0);
                else if (field == QLatin1String("cornerRadius")) c.cornerRadius = std::clamp(value, 0.0, 200.0);
                else if (field == QLatin1String("rotationDegrees")) c.rotationDegrees = std::clamp(value, -180.0, 180.0);
                else if (field == QLatin1String("playbackRate")) c.playbackRate = std::clamp(value, 0.25, 4.0);
                else if (field == QLatin1String("volume")) c.volume = std::clamp(value, 0.0, 2.0);
                break;
            }
        },
        live, actionName);
}

void EditorInspectorController::setVideoClipPosition(double x, double y, bool live) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::videoClip)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, x, y](ProjectTimeline &tl) {
            for (auto &c : tl.videoClips) {
                if (c.id == id) {
                    c.position = {std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0)};
                    break;
                }
            }
        },
        live, QStringLiteral("移动画中画视频"));
}

void EditorInspectorController::setVideoClipAboveCamera(bool aboveCamera) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::videoClip)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, aboveCamera](ProjectTimeline &tl) {
            for (auto &c : tl.videoClips)
                if (c.id == id) { c.aboveCamera = aboveCamera; break; }
        },
        false, aboveCamera ? QStringLiteral("置于摄像头上方") : QStringLiteral("置于摄像头下方"));
}

void EditorInspectorController::rotateSelectedSegment(int deltaTurns) {
    const auto segId = selectedPrimarySegmentId();
    if (!segId)
        return;
    const double fullDur = fullSourceDuration();
    mutateTimelineSelection(
        [id = *segId, deltaTurns, fullDur](ProjectTimeline &tl) {
            if (!tl.sourceSequence.segments) {
                Segment full;
                full.id = id;
                full.sourceStart = 0.0;
                full.sourceDuration = std::max(fullDur, 0.05);
                full.playbackRate = 1.0;
                tl.sourceSequence.segments = QVector<Segment>{full};
            }
            for (auto &seg : *tl.sourceSequence.segments) {
                if (seg.id != id)
                    continue;
                const auto cur = seg.mediaRotation.value_or(MediaRotation{});
                seg.mediaRotation = MediaRotation(cur.quarterTurns + deltaTurns, cur.adjustment).nonIdentity();
                break;
            }
        },
        false, QStringLiteral("旋转画面"));
}

void EditorInspectorController::setSelectedSegmentLevel(double degrees, bool live) {
    const auto segId = selectedPrimarySegmentId();
    if (!segId)
        return;
    const double fullDur = fullSourceDuration();
    mutateTimelineSelection(
        [id = *segId, degrees, fullDur](ProjectTimeline &tl) {
            if (!tl.sourceSequence.segments) {
                Segment full;
                full.id = id;
                full.sourceStart = 0.0;
                full.sourceDuration = std::max(fullDur, 0.05);
                full.playbackRate = 1.0;
                tl.sourceSequence.segments = QVector<Segment>{full};
            }
            for (auto &seg : *tl.sourceSequence.segments) {
                if (seg.id != id)
                    continue;
                const auto cur = seg.mediaRotation.value_or(MediaRotation{});
                seg.mediaRotation = MediaRotation(cur.quarterTurns, degrees).nonIdentity();
                break;
            }
        },
        live, QStringLiteral("调平画面"));
}

void EditorInspectorController::resetSelectedSegmentRotation() {
    const auto segId = selectedPrimarySegmentId();
    if (!segId)
        return;
    mutateTimelineSelection(
        [id = *segId](ProjectTimeline &tl) {
            if (!tl.sourceSequence.segments)
                return;
            for (auto &seg : *tl.sourceSequence.segments) {
                if (seg.id == id) {
                    seg.mediaRotation.reset();
                    break;
                }
            }
        },
        false, QStringLiteral("重置旋转"));
}

void EditorInspectorController::rotateVideoClip(int deltaTurns) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::videoClip)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, deltaTurns](ProjectTimeline &tl) {
            for (auto &c : tl.videoClips) {
                if (c.id != id)
                    continue;
                const auto cur = c.mediaRotation.value_or(MediaRotation{});
                c.mediaRotation = MediaRotation(cur.quarterTurns + deltaTurns, cur.adjustment).nonIdentity();
                break;
            }
        },
        false, QStringLiteral("旋转画中画视频"));
}

void EditorInspectorController::setVideoClipLevel(double degrees, bool live) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::videoClip)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, degrees](ProjectTimeline &tl) {
            for (auto &c : tl.videoClips) {
                if (c.id != id)
                    continue;
                const auto cur = c.mediaRotation.value_or(MediaRotation{});
                c.mediaRotation = MediaRotation(cur.quarterTurns, degrees).nonIdentity();
                break;
            }
        },
        live, QStringLiteral("调平画中画视频"));
}

void EditorInspectorController::resetVideoClipRotation() {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::videoClip)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id](ProjectTimeline &tl) {
            for (auto &c : tl.videoClips) {
                if (c.id == id) {
                    c.mediaRotation.reset();
                    break;
                }
            }
        },
        false, QStringLiteral("重置画中画旋转"));
}

void EditorInspectorController::setSelectedAudioClipNumber(const QString &field, double value,
                                                           bool live, const QString &actionName) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::audioClip)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, field, value](ProjectTimeline &tl) {
            for (auto &c : tl.audioClips) {
                if (c.id != id)
                    continue;
                if (field == QLatin1String("volume")) c.volume = std::clamp(value, 0.0, 2.0);
                else if (field == QLatin1String("fadeIn")) c.fadeIn = std::clamp(value, 0.0, c.timing.duration * 0.5);
                else if (field == QLatin1String("fadeOut")) c.fadeOut = std::clamp(value, 0.0, c.timing.duration * 0.5);
                break;
            }
        },
        live, actionName);
}

void EditorInspectorController::setSelectedAudioClipMuted(bool muted) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::audioClip)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, muted](ProjectTimeline &tl) {
            for (auto &c : tl.audioClips)
                if (c.id == id) { c.isMuted = muted; break; }
        },
        false, muted ? QStringLiteral("静音音频片段") : QStringLiteral("取消静音音频片段"));
}

void EditorInspectorController::setSelectedAudioClipDucksUnderSpeech(bool ducks) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::audioClip)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, ducks](ProjectTimeline &tl) {
            for (auto &c : tl.audioClips)
                if (c.id == id) { c.ducksUnderSpeech = ducks; break; }
        },
        false, ducks ? QStringLiteral("开启人声自动避让") : QStringLiteral("关闭人声自动避让"));
}

void EditorInspectorController::setAnimationText(const QString &title, const QString &subtitle,
                                                 const QString &badgeText) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::animation)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, title, subtitle, badgeText](ProjectTimeline &tl) {
            for (auto &c : tl.animationClips) {
                if (c.id == id) {
                    c.title = title;
                    c.subtitle = subtitle;
                    c.badgeText = badgeText;
                    break;
                }
            }
        },
        false, QStringLiteral("修改动效文案"));
}

void EditorInspectorController::setAnimationTemplate(const QString &templateId) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::animation)
        return;
    AnimationTemplate tmpl = AnimationTemplate::lowerThird;
    if (templateId == QLatin1String("headline")) tmpl = AnimationTemplate::headline;
    else if (templateId == QLatin1String("calloutBadge")) tmpl = AnimationTemplate::calloutBadge;
    else if (templateId == QLatin1String("stepCounter")) tmpl = AnimationTemplate::stepCounter;
    else if (templateId == QLatin1String("quoteCard")) tmpl = AnimationTemplate::quoteCard;
    else if (templateId == QLatin1String("customHtml")) tmpl = AnimationTemplate::customHtml;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, tmpl](ProjectTimeline &tl) {
            for (auto &c : tl.animationClips) {
                if (c.id == id) {
                    c.templateKind = tmpl;
                    if (tmpl == AnimationTemplate::customHtml && c.htmlSource.trimmed().isEmpty())
                        c.htmlSource = WebView2HtmlRenderer::defaultSampleHtml(c.title, c.subtitle);
                    break;
                }
            }
        },
        false, QStringLiteral("切换动效模板"));
}

bool EditorInspectorController::webView2Available() const {
    return WebView2HtmlRenderer::isRuntimeAvailable();
}

QString EditorInspectorController::webView2MissingHint() const {
    return WebView2HtmlRenderer::missingRuntimeHint();
}

QString EditorInspectorController::webView2DownloadUrl() const {
    return WebView2HtmlRenderer::downloadUrl();
}

void EditorInspectorController::setAnimationHtmlSource(const QString &htmlSource) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::animation)
        return;
    const auto id = sel->id;
    WebView2HtmlRenderer::shared().clearCache();
    mutateTimelineSelection(
        [id, htmlSource](ProjectTimeline &tl) {
            for (auto &c : tl.animationClips) {
                if (c.id == id) {
                    c.templateKind = AnimationTemplate::customHtml;
                    c.htmlSource = htmlSource;
                    break;
                }
            }
        },
        false, QStringLiteral("更新 HTML 动效代码"));
}

void EditorInspectorController::applyAnimationHtmlPreset(const QString &preset) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::animation)
        return;
    const QString title = animationMap().value(QStringLiteral("title")).toString();
    const QString sub = animationMap().value(QStringLiteral("subtitle")).toString();
    QString html;
    if (preset == QLatin1String("badge")) {
        html = QStringLiteral(
                   "<!DOCTYPE html><html><head><meta charset='utf-8'><style>"
                   "html,body{margin:0;width:100vw;height:100vh;background:transparent;display:flex;"
                   "align-items:center;justify-content:center;font-family:'Microsoft YaHei UI',sans-serif;}"
                   ".pill{padding:12px 24px;border-radius:999px;background:rgba(15,23,42,0.92);"
                   "border:2px solid #34D399;color:#ECFDF5;font-size:22px;font-weight:700;"
                   "display:flex;align-items:center;gap:12px;box-shadow:0 8px 24px rgba(0,0,0,0.35);}"
                   ".dot{width:12px;height:12px;border-radius:50%%;background:#34D399;}"
                   "</style></head><body><div class='pill'><div id='d' class='dot'></div><span>%1</span></div>"
                   "<script>window.__dogscSetTime=function(t){var s=1+0.35*Math.sin(t*6);"
                   "document.getElementById('d').style.transform='scale('+s+')';};</script></body></html>")
                   .arg(title.toHtmlEscaped());
    } else if (preset == QLatin1String("progress")) {
        html = QStringLiteral(
                   "<!DOCTYPE html><html><head><meta charset='utf-8'><style>"
                   "html,body{margin:0;width:100vw;height:100vh;background:transparent;display:flex;"
                   "align-items:center;justify-content:center;font-family:'Microsoft YaHei UI',sans-serif;}"
                   ".box{width:92vw;padding:14px 18px;border-radius:14px;background:rgba(17,24,39,0.92);"
                   "border:1.5px solid rgba(168,85,247,0.7);color:#fff;}"
                   ".row{display:flex;justify-content:space-between;font-size:18px;font-weight:700;margin-bottom:10px;}"
                   ".track{height:10px;border-radius:5px;background:rgba(255,255,255,0.14);overflow:hidden;}"
                   ".fill{height:100%%;background:linear-gradient(90deg,#38BDF8,#A855F7);width:0%%;}"
                   "</style></head><body><div class='box'><div class='row'><span>%1</span><span id='pct'>0%%</span></div>"
                   "<div class='track'><div id='f' class='fill'></div></div></div>"
                   "<script>window.__dogscSetTime=function(t,p,d){var r=d>0?Math.min(Math.max(t/d,0),1):p;"
                   "var v=Math.round(r*100);document.getElementById('f').style.width=v+'%%';"
                   "document.getElementById('pct').textContent=v+'%%';};</script></body></html>")
                   .arg(title.toHtmlEscaped());
    } else {
        html = WebView2HtmlRenderer::defaultSampleHtml(title, sub);
    }
    setAnimationHtmlSource(html);
}

void EditorInspectorController::setAnimationNumber(const QString &field, double value, bool live,
                                                   const QString &actionName) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::animation || !std::isfinite(value))
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, field, value](ProjectTimeline &tl) {
            for (auto &c : tl.animationClips) {
                if (c.id != id)
                    continue;
                if (field == QLatin1String("width")) c.width = std::clamp(value, 0.12, 1.2);
                else if (field == QLatin1String("opacity")) c.opacity = std::clamp(value, 0.0, 1.0);
                else if (field == QLatin1String("backgroundOpacity"))
                    c.backgroundOpacity = std::clamp(value, 0.0, 1.0);
                else if (field == QLatin1String("rotationDegrees"))
                    c.rotationDegrees = std::clamp(value, -180.0, 180.0);
                else if (field == QLatin1String("enterDuration"))
                    c.enterDuration = std::clamp(value, 0.0, 2.0);
                else if (field == QLatin1String("exitDuration"))
                    c.exitDuration = std::clamp(value, 0.0, 2.0);
                break;
            }
        },
        live, actionName);
}

void EditorInspectorController::setAnimationPosition(double x, double y, bool live) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::animation)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, x, y](ProjectTimeline &tl) {
            for (auto &c : tl.animationClips) {
                if (c.id == id) {
                    c.position = {std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0)};
                    break;
                }
            }
        },
        live, QStringLiteral("移动动效卡片"));
}

void EditorInspectorController::setAnimationColor(const QString &field, const QString &hex,
                                                  bool live) {
    const auto parsed = HexColor::parse(hex);
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!parsed || !sel || sel->kind != EditorSelection::Kind::animation)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, field, parsed](ProjectTimeline &tl) {
            for (auto &c : tl.animationClips) {
                if (c.id != id)
                    continue;
                if (field == QLatin1String("accentColor")) c.accentColor = *parsed;
                else if (field == QLatin1String("backgroundColor")) c.backgroundColor = *parsed;
                else if (field == QLatin1String("textColor")) c.textColor = *parsed;
                break;
            }
        },
        live, QStringLiteral("调整动效配色"));
}

void EditorInspectorController::setAnimationAboveCamera(bool aboveCamera) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::animation)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, aboveCamera](ProjectTimeline &tl) {
            for (auto &c : tl.animationClips)
                if (c.id == id) { c.aboveCamera = aboveCamera; break; }
        },
        false, aboveCamera ? QStringLiteral("置于摄像头上方") : QStringLiteral("置于摄像头下方"));
}

void EditorInspectorController::setStickerBorderColor(const QString &hex, bool live) {
    const auto parsed = HexColor::parse(hex);
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!parsed || !sel || sel->kind != EditorSelection::Kind::sticker)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, parsed](ProjectTimeline &tl) {
            for (auto &c : tl.stickerClips) {
                if (c.id == id) {
                    c.borderColor = *parsed;
                    break;
                }
            }
        },
        live, QStringLiteral("调整贴图描边"));
}

void EditorInspectorController::setStickerAnimationCurve(const QString &curve) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::sticker)
        return;
    const auto id = sel->id;
    const auto c = motionCurveFromId(curve);
    mutateTimelineSelection(
        [id, c](ProjectTimeline &tl) {
            for (auto &clip : tl.stickerClips) {
                if (clip.id == id) {
                    clip.animationCurve = c;
                    break;
                }
            }
        },
        false, QStringLiteral("调整贴图动效节奏"));
}

void EditorInspectorController::setStickerAnimation(const QString &preset, bool isExit) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::sticker)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, preset, isExit](ProjectTimeline &tl) {
            for (auto &clip : tl.stickerClips) {
                if (clip.id != id)
                    continue;
                if (isExit) {
                    if (preset == QLatin1String("auto"))
                        clip.exitAnimation.reset();
                    else
                        clip.exitAnimation = stickerAnimFromId(preset);
                } else {
                    clip.animation = stickerAnimFromId(preset);
                }
                break;
            }
        },
        false, isExit ? QStringLiteral("调整贴图退场方式") : QStringLiteral("调整贴图入场方式"));
}

void EditorInspectorController::moveStickerLayer(const QString &move) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::sticker || !m_store)
        return;
    const auto id = sel->id;
    auto tl = m_store->project().timeline;
    auto ordered = tl.stickerClips;
    std::sort(ordered.begin(), ordered.end(), [](const StickerClip &a, const StickerClip &b) {
        return a.layerIndex == b.layerIndex ? a.id < b.id : a.layerIndex < b.layerIndex;
    });
    QStringList ids;
    for (const auto &c : ordered)
        ids.append(c.id);
    const qsizetype src = ids.indexOf(id);
    if (src < 0 || ids.size() <= 1)
        return;
    qsizetype dst = src;
    if (move == QLatin1String("bottom")) dst = 0;
    else if (move == QLatin1String("backward")) dst = std::max<qsizetype>(src - 1, 0);
    else if (move == QLatin1String("forward")) dst = std::min<qsizetype>(src + 1, ids.size() - 1);
    else if (move == QLatin1String("top")) dst = ids.size() - 1;
    if (dst == src)
        return;
    ids.removeAt(src);
    ids.insert(dst, id);
    for (auto &c : tl.stickerClips)
        c.layerIndex = ids.indexOf(c.id);
    try {
        m_store->replaceTimeline(tl, QStringLiteral("调整贴图层级"));
        m_store->setSelection(EditorSelection{EditorSelection::Kind::sticker, id});
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

// MARK: - Opening Inspector

void EditorInspectorController::setOpeningEnabled(bool enabled) {
    mutateOpening([enabled](OpeningSequence &s) { s.isEnabled = enabled; }, false,
                  enabled ? QStringLiteral("启用全局开场") : QStringLiteral("关闭全局开场"));
}

void EditorInspectorController::setOpeningPreset(const QString &preset) {
    const auto p = openingPresetFromId(preset);
    mutateOpening([p](OpeningSequence &s) { s.preset = p; }, false, QStringLiteral("更换开场方式"));
}

void EditorInspectorController::setOpeningCurve(const QString &curve) {
    const auto c = motionCurveFromId(curve);
    mutateOpening([c](OpeningSequence &s) { s.motionCurve = c; }, false,
                  QStringLiteral("调整开场节奏"));
}

void EditorInspectorController::setOpeningNumber(const QString &field, double value, bool live,
                                                 const QString &actionName) {
    if (!std::isfinite(value))
        return;
    mutateOpening(
        [field, value](OpeningSequence &s) {
            if (field == QLatin1String("duration"))
                s.duration = std::clamp(value, 0.4, 8.0);
            else if (field == QLatin1String("stagger"))
                s.stagger = std::clamp(value, 0.0, s.maximumStagger(int(s.includedElements.size())));
        },
        live, actionName);
}

void EditorInspectorController::toggleOpeningElement(const QString &elementId) {
    const auto el = openingElementFromId(elementId);
    const auto *p = committedProject();
    const bool currentlyIn = p && p->openingSequence.includedElements.contains(el);
    mutateOpening(
        [el, currentlyIn](OpeningSequence &s) {
            s.includedElements.removeAll(el);
            if (!currentlyIn)
                s.includedElements.append(el);
        },
        false, currentlyIn ? QStringLiteral("移出开场元素") : QStringLiteral("加入开场元素"));
}

void EditorInspectorController::moveOpeningElement(const QString &elementId, int offset) {
    const auto el = openingElementFromId(elementId);
    mutateOpening(
        [el, offset](OpeningSequence &s) {
            const qsizetype src = s.elementOrder.indexOf(el);
            if (src < 0)
                return;
            const qsizetype dst = std::clamp<qsizetype>(src + offset, 0, s.elementOrder.size() - 1);
            if (dst == src)
                return;
            s.elementOrder.removeAt(src);
            s.elementOrder.insert(dst, el);
        },
        false, QStringLiteral("调整开场顺序"));
}

void EditorInspectorController::previewOpening() {
    if (m_playback)
        m_playback->seek(0.0, true, true);
}

// MARK: - Zoom & Screen 3D Inspector

void EditorInspectorController::setZoomOrigin(const QString &origin) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::zoom)
        return;
    const auto id = sel->id;
    const auto o = origin == QLatin1String("automatic") ? ZoomOrigin::automatic : ZoomOrigin::manual;
    mutateTimelineSelection(
        [id, o](ProjectTimeline &tl) {
            for (auto &z : tl.zoomClips) {
                if (z.id == id) {
                    z.origin = o;
                    break;
                }
            }
        },
        false, o == ZoomOrigin::automatic ? QStringLiteral("切换自动跟随") : QStringLiteral("切换手动定位"));
}

void EditorInspectorController::setZoomNumber(const QString &field, double value, bool live,
                                              const QString &actionName) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::zoom || !std::isfinite(value))
        return;
    const auto id = sel->id;
    const double dur = std::max(outputDuration(), 0.16);
    mutateTimelineSelection(
        [id, field, value, dur](ProjectTimeline &tl) {
            for (auto &z : tl.zoomClips) {
                if (z.id != id)
                    continue;
                if (field == QLatin1String("scale"))
                    z.scale = std::clamp(value, 1.0, 6.0);
                else if (field == QLatin1String("enterDuration")) {
                    const double v = std::clamp(value, 0.0, 3.0);
                    z.enterDuration = v;
                    z.preferredEnterDuration = v;
                    z.enterProgressOffset = 0;
                } else if (field == QLatin1String("exitDuration")) {
                    const double v = std::clamp(value, 0.0, 3.0);
                    z.exitDuration = v;
                    z.preferredExitDuration = v;
                    z.exitProgressOffset = 0;
                } else if (field == QLatin1String("startTime")) {
                    const double len = std::max(z.duration(), 0.16);
                    z.startTime = std::clamp(value, 0.0, std::max(dur - len, 0.0));
                    z.endTime = std::min(z.startTime + len, dur);
                } else if (field == QLatin1String("duration")) {
                    const double len = std::clamp(value, 0.16, std::max(dur - z.startTime, 0.16));
                    z.endTime = std::min(z.startTime + len, dur);
                }
                z.normalize();
                break;
            }
        },
        live, actionName);
}

void EditorInspectorController::setZoomFocus(double x, double y, bool live) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::zoom)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, x, y](ProjectTimeline &tl) {
            for (auto &z : tl.zoomClips) {
                if (z.id == id) {
                    z.origin = ZoomOrigin::manual;
                    z.focus = {std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0)};
                    break;
                }
            }
        },
        live, QStringLiteral("调整缩放焦点"));
}

void EditorInspectorController::centerZoomFocus() {
    setZoomFocus(0.5, 0.5, false);
}

void EditorInspectorController::applySelectedZoomScaleToAll() {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::zoom || !m_store)
        return;
    double scale = 1.6;
    bool found = false;
    for (const auto &z : m_store->project().timeline.zoomClips) {
        if (z.id == sel->id) {
            scale = z.scale;
            found = true;
            break;
        }
    }
    if (!found)
        return;
    mutateTimelineSelection(
        [scale](ProjectTimeline &tl) {
            for (auto &z : tl.zoomClips)
                z.scale = scale;
        },
        false, QStringLiteral("应用倍率到全部缩放"));
}

void EditorInspectorController::deleteSelectedZoom() {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::zoom || !m_store)
        return;
    try {
        m_store->perform(ProjectCommand::removingZoom(m_store->project(), sel->id),
                         QStringLiteral("删除缩放"));
        m_store->setSelection(EditorSelection{EditorSelection::Kind::zoomTrack});
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorInspectorController::setFocusEffectEnabled(bool enabled) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel)
        return;
    const auto kind = sel->kind;
    const auto id = sel->id;
    mutateTimelineSelection(
        [kind, id, enabled](ProjectTimeline &tl) {
            if (kind == EditorSelection::Kind::zoom) {
                for (auto &z : tl.zoomClips) {
                    if (z.id == id) {
                        z.focusEffect = enabled ? std::optional<FocusEffect>(FocusEffect{})
                                                : std::nullopt;
                        break;
                    }
                }
            } else if (kind == EditorSelection::Kind::screenMotion) {
                for (auto &c : tl.screenMotionClips) {
                    if (c.id == id) {
                        c.focusEffect = enabled ? std::optional<FocusEffect>(FocusEffect::linear())
                                                : std::nullopt;
                        break;
                    }
                }
            }
        },
        false, QStringLiteral("调整聚焦"));
}

void EditorInspectorController::setFocusEffectTarget(const QString &target) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::zoom)
        return;
    const auto id = sel->id;
    const auto t = focusTargetFromId(target);
    mutateTimelineSelection(
        [id, t](ProjectTimeline &tl) {
            for (auto &z : tl.zoomClips) {
                if (z.id == id && z.focusEffect) {
                    z.focusEffect->target = t;
                    break;
                }
            }
        },
        false, QStringLiteral("调整聚焦"));
}

void EditorInspectorController::setFocusEffectCenter(double x, double y, bool live) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::zoom)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, x, y](ProjectTimeline &tl) {
            for (auto &z : tl.zoomClips) {
                if (z.id == id && z.focusEffect) {
                    z.focusEffect->center = {std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0)};
                    break;
                }
            }
        },
        live, QStringLiteral("调整聚焦"));
}

void EditorInspectorController::setFocusEffectNumber(const QString &field, double value,
                                                     bool live) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || !std::isfinite(value))
        return;
    const auto kind = sel->kind;
    const auto id = sel->id;
    mutateTimelineSelection(
        [kind, id, field, value](ProjectTimeline &tl) {
            auto apply = [&](std::optional<FocusEffect> &fe) {
                if (!fe)
                    return;
                if (field == QLatin1String("angle"))
                    fe->angleDegrees = FocusEffect::normalizedAngle(value);
                else if (field == QLatin1String("size"))
                    fe->size = std::clamp(value, 0.1, 1.0);
                else if (field == QLatin1String("blur"))
                    fe->blur = std::clamp(value, 0.0, 1.0);
                else if (field == QLatin1String("softness"))
                    fe->softness = std::clamp(value, 0.0, 1.0);
                else if (field == QLatin1String("dimming"))
                    fe->dimming = std::clamp(value, 0.0, 1.0);
            };
            if (kind == EditorSelection::Kind::zoom) {
                for (auto &z : tl.zoomClips) {
                    if (z.id == id) {
                        apply(z.focusEffect);
                        break;
                    }
                }
            } else if (kind == EditorSelection::Kind::screenMotion) {
                for (auto &c : tl.screenMotionClips) {
                    if (c.id == id) {
                        apply(c.focusEffect);
                        break;
                    }
                }
            }
        },
        live, QStringLiteral("调整聚焦"));
    if (!live && m_preferences && m_store) {
        const auto &tl = m_store->project().timeline;
        if (kind == EditorSelection::Kind::zoom) {
            for (const auto &z : tl.zoomClips) {
                if (z.id == id) {
                    m_preferences->rememberShotFocusEffect(z.focusEffect);
                    break;
                }
            }
        } else if (kind == EditorSelection::Kind::screenMotion) {
            for (const auto &c : tl.screenMotionClips) {
                if (c.id == id) {
                    m_preferences->rememberShotFocusEffect(c.focusEffect);
                    break;
                }
            }
        }
    }
}

void EditorInspectorController::addScreenMotionAtPlayhead() {
    if (!m_timeline)
        return;
    const double t = playbackTime();
    const double dur = std::max(outputDuration(), 0.2);
    const double endT = std::min(t + 1.8, dur);
    m_timeline->createMotionRange(QStringLiteral("screen"), t, std::max(endT, t + 0.16));
}

void EditorInspectorController::setZoomPaceMode(const QString &mode) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::zoom)
        return;
    const auto id = sel->id;
    const auto pace = (mode == QLatin1String("slowPush") || mode == QStringLiteral("缓缓推进"))
                          ? MotionPaceMode::slowPush
                          : MotionPaceMode::hold;
    mutateTimelineSelection(
        [id, pace](ProjectTimeline &tl) {
            for (auto &z : tl.zoomClips) {
                if (z.id == id) {
                    z.paceMode = pace;
                    break;
                }
            }
        },
        false, QStringLiteral("切换缩放推进模式"));
}

void EditorInspectorController::setScreenMotionOrigin(const QString &origin) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::screenMotion)
        return;
    const auto id = sel->id;
    const auto nextOrigin = origin == QLatin1String("automatic") ? ZoomOrigin::automatic
                                                                 : ZoomOrigin::manual;
    mutateTimelineSelection(
        [id, nextOrigin](ProjectTimeline &tl) {
            for (auto &c : tl.screenMotionClips) {
                if (c.id == id) {
                    c.origin = nextOrigin;
                    break;
                }
            }
        },
        false, QStringLiteral("切换 3D 跟随模式"));
}

void EditorInspectorController::setScreenMotionDynamicTilt(bool enabled) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::screenMotion)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, enabled](ProjectTimeline &tl) {
            for (auto &c : tl.screenMotionClips) {
                if (c.id == id) {
                    c.dynamicTilt = enabled;
                    break;
                }
            }
        },
        false, QStringLiteral("切换 3D 动态视差"));
}

void EditorInspectorController::setScreenMotionPaceMode(const QString &mode) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::screenMotion)
        return;
    const auto id = sel->id;
    const auto pace = (mode == QLatin1String("slowPush") || mode == QStringLiteral("缓缓推进"))
                          ? MotionPaceMode::slowPush
                          : MotionPaceMode::hold;
    mutateTimelineSelection(
        [id, pace](ProjectTimeline &tl) {
            for (auto &c : tl.screenMotionClips) {
                if (c.id == id) {
                    c.paceMode = pace;
                    break;
                }
            }
        },
        false, QStringLiteral("切换 3D 推进模式"));
}

void EditorInspectorController::setScreenMotionPosition(double x, double y, bool live) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::screenMotion)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, x, y](ProjectTimeline &tl) {
            for (auto &c : tl.screenMotionClips) {
                if (c.id == id) {
                    c.target.position = {std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0)};
                    break;
                }
            }
        },
        live, QStringLiteral("调整屏幕 3D 位置"));
}

void EditorInspectorController::setScreenMotionTilt(double rotX, double rotY, bool live) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::screenMotion)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, rotX, rotY](ProjectTimeline &tl) {
            for (auto &c : tl.screenMotionClips) {
                if (c.id == id) {
                    c.target.rotationX = std::clamp(rotX, -30.0, 30.0);
                    c.target.rotationY = std::clamp(rotY, -30.0, 30.0);
                    break;
                }
            }
        },
        live, QStringLiteral("调整屏幕 3D 倾斜"));
}

void EditorInspectorController::setScreenMotionNumber(const QString &field, double value, bool live,
                                                      const QString &actionName) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::screenMotion || !std::isfinite(value))
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, field, value](ProjectTimeline &tl) {
            for (auto &c : tl.screenMotionClips) {
                if (c.id != id)
                    continue;
                if (field == QLatin1String("scale"))
                    c.target.scale = std::clamp(value, 0.25, 4.0);
                else if (field == QLatin1String("rotationZ"))
                    c.target.rotationZ = std::clamp(value, -30.0, 30.0);
                else if (field == QLatin1String("perspective"))
                    c.target.perspective = std::clamp(value, 0.0, 2.0);
                else if (field == QLatin1String("duration"))
                    c.timing.duration = std::max(value, 0.08);
                else if (field == QLatin1String("leadInDuration")) {
                    const double v = std::clamp(value, 0.0, c.timing.duration);
                    c.timing.leadInDuration = v;
                    c.timing.preferredLeadInDuration = v;
                    c.timing.leadInProgressOffset = 0;
                }
                break;
            }
        },
        live, actionName);
}

void EditorInspectorController::returnToScreenBase() {
    if (m_store)
        m_store->setSelection(EditorSelection{EditorSelection::Kind::screen});
}

void EditorInspectorController::saveSelectedScreenMotionAsDefault() {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::screenMotion || !m_store)
        return;
    for (const auto &c : m_store->project().timeline.screenMotionClips) {
        if (c.id == sel->id) {
            const auto style = ScreenMotionCreationStyle::fromClip(c);
            if (!style.isValid())
                return;
            const QJsonObject encoded = style.encode();
            if (m_preferences)
                m_preferences->rememberScreenMotionCreationStyle(encoded);
            mutateMotion([encoded](MotionStyle &m) { m.defaultScreenMotion = encoded; }, false,
                         QStringLiteral("设为默认屏幕 3D 样式"));
            return;
        }
    }
}

void EditorInspectorController::clearDefaultScreenMotion() {
    if (!m_store)
        return;
    mutateMotion([](MotionStyle &m) { m.defaultScreenMotion.reset(); }, false,
                 QStringLiteral("清除默认屏幕 3D 样式"));
}

void EditorInspectorController::deleteSelectedScreenMotion() {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::screenMotion || !m_store)
        return;
    try {
        const auto tl = removingScreenMotion(m_store->project().timeline, sel->id,
                                             m_store->project().motion.defaultZoomTransitionDuration);
        m_store->replaceTimeline(tl, QStringLiteral("删除屏幕 3D"));
        m_store->setSelection(EditorSelection{EditorSelection::Kind::screen});
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorInspectorController::setMotionNumber(const QString &field, double value, bool live,
                                                const QString &actionName) {
    if (!std::isfinite(value))
        return;
    mutateMotion(
        [field, value](MotionStyle &m) {
            if (field == QLatin1String("defaultZoomTransitionDuration"))
                m.defaultZoomTransitionDuration = std::clamp(value, 0.0, 3.0);
            else if (field == QLatin1String("cursorSpringMass"))
                m.cursorSpringMass = std::clamp(value, 0.2, 8.0);
            else if (field == QLatin1String("cursorSpringStiffness"))
                m.cursorSpringStiffness = std::clamp(value, 40.0, 1200.0);
            else if (field == QLatin1String("cursorSpringDamping"))
                m.cursorSpringDamping = std::clamp(value, 4.0, 220.0);
        },
        live, actionName);
}

void EditorInspectorController::setCursorMotionStyle(const QString &style) {
    const auto s = cursorMotionFromId(style);
    mutateMotion([s](MotionStyle &m) { m.cursor = s; }, false, QStringLiteral("调整光标动画"));
}

// MARK: - Cursor Inspector

void EditorInspectorController::setCursorAsset(const QString &assetId) {
    mutateCursor(
        [assetId](CursorStyle &c) {
            if (assetId == QLatin1String("system.hidden")) {
                c.setVisible(false);
            } else {
                c.assetId = assetId;
                c.isVisible = true;
            }
        },
        false, QStringLiteral("调整光标样式"));
}

void EditorInspectorController::setCursorNumber(const QString &field, double value, bool live,
                                                const QString &actionName) {
    if (!std::isfinite(value))
        return;
    mutateCursor(
        [field, value](CursorStyle &c) {
            if (field == QLatin1String("size")) c.size = std::clamp(value, 0.25, 6.0);
            else if (field == QLatin1String("idleDelay")) c.idleDelay = std::clamp(value, 0.2, 8.0);
            else if (field == QLatin1String("timeOffset"))
                c.timeOffset = std::clamp(value, -0.5, 0.5);
            else if (field == QLatin1String("clickOpacity"))
                c.clickOpacity = std::clamp(value, 0.1, 1.0);
            else if (field == QLatin1String("clickScale"))
                c.clickScale = std::clamp(value, 0.5, 2.0);
            else if (field == QLatin1String("motionTiltStrength"))
                c.motionTiltStrength = std::clamp(value, 0.0, 4.0);
        },
        live, actionName);
}

void EditorInspectorController::setCursorVisible(bool visible) {
    mutateCursor([visible](CursorStyle &c) { c.setVisible(visible); }, false,
                 QStringLiteral("切换光标显示"));
}

void EditorInspectorController::setCursorPressesOnClick(bool presses) {
    mutateCursor([presses](CursorStyle &c) { c.pressesOnClick = presses; }, false,
                 QStringLiteral("切换点击按压缩放"));
}

void EditorInspectorController::setCursorHideWhenIdle(bool hide) {
    mutateCursor([hide](CursorStyle &c) { c.hideWhenIdle = hide; }, false,
                 QStringLiteral("切换静止隐藏"));
}

void EditorInspectorController::saveCursorStyleAsDefault() {
    const auto *p = previewProject();
    if (!p || !m_preferences)
        return;
    m_preferences->rememberRecordingCursorStyle(p->cursorStyle);
}

void EditorInspectorController::adjustCursorTimingMs(int deltaMs) {
    if (!m_store)
        return;
    auto project = m_store->project();
    if (!project.media || !project.media->pointerEvents)
        return;
    auto &ref = *project.media->pointerEvents;
    const double delta = double(deltaMs) / 1000.0;
    const double advance = std::clamp(ref.sourceStartTime - ref.startOffset + delta, -1.0, 1.0);
    ref.sourceStartTime = std::max(advance, 0.0);
    ref.startOffset = std::max(-advance, 0.0);
    if (auto cmd = ProjectCommand::replacing(m_store->project(), project))
        performCommand(*cmd, QStringLiteral("校准光标时间"));
}

void EditorInspectorController::resetCursorTiming() {
    if (!m_store)
        return;
    const auto &project = m_store->project();
    if (!project.media || !project.media->pointerEvents)
        return;
    const auto &ref = *project.media->pointerEvents;
    const double adv = ref.sourceStartTime - ref.startOffset;
    adjustCursorTimingMs(-int(std::lround(adv * 1000.0)));
}

void EditorInspectorController::setCursorClickStyle(const QString &style) {
    const auto s = clickStyleFromId(style);
    mutateCursor([s](CursorStyle &c) { c.clickEffectStyle = s; }, false,
                 QStringLiteral("调整点击动画样式"));
}

void EditorInspectorController::setCursorClickColor(const QString &hex, bool live) {
    const auto parsed = HexColor::parse(hex);
    if (!parsed)
        return;
    mutateCursor([parsed](CursorStyle &c) { c.clickColor = *parsed; }, live,
                 QStringLiteral("调整点击动画颜色"));
}

void EditorInspectorController::resetCursorClickColor() {
    mutateCursor([](CursorStyle &c) { c.clickColor.reset(); }, false,
                 QStringLiteral("调整点击动画颜色"));
}

void EditorInspectorController::setKeyboardHintsVisible(bool visible) {
    mutateCanvas([visible](CanvasStyle &c) { c.keyboardHints.isVisible = visible; }, false,
                 QStringLiteral("切换键盘提示显示"));
}

void EditorInspectorController::setKeyboardHintsNumber(const QString &field, double value,
                                                       bool live, const QString &actionName) {
    if (!std::isfinite(value))
        return;
    mutateCanvas(
        [field, value](CanvasStyle &c) {
            if (field == QLatin1String("scale"))
                c.keyboardHints.scale =
                    std::clamp(value, KeyboardHintStyle::minScale, KeyboardHintStyle::maxScale);
            else if (field == QLatin1String("opacity"))
                c.keyboardHints.opacity = std::clamp(value, 0.0, 1.0);
            else if (field == QLatin1String("backgroundOpacity"))
                c.keyboardHints.backgroundOpacity = std::clamp(value, 0.0, 1.0);
        },
        live, actionName);
}

// MARK: - Camera, Camera Motion & Camera Sync

void EditorInspectorController::setCameraVisible(bool visible) {
    mutateCamera([visible](CameraStyle &c) { c.isHidden = !visible; }, false,
                 QStringLiteral("切换摄像头显示"));
}

void EditorInspectorController::setCameraShape(const QString &shape) {
    const auto s = cameraShapeFromId(shape);
    mutateCamera([s](CameraStyle &c) { c.shape = s; }, false, QStringLiteral("调整摄像头形状"));
}

void EditorInspectorController::setCameraPosition(double x, double y, bool live) {
    mutateCamera(
        [x, y](CameraStyle &c) {
            c.position = {std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0)};
        },
        live, QStringLiteral("移动摄像头"));
}

void EditorInspectorController::setCameraContentPosition(double x, double y, bool live) {
    mutateCamera(
        [x, y](CameraStyle &c) {
            c.contentPosition = {std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0)};
        },
        live, QStringLiteral("调整蒙版内取景"));
}

void EditorInspectorController::resetCameraFraming() {
    mutateCamera(
        [](CameraStyle &c) {
            c.contentPosition = {0.5, 0.5};
            c.contentScale = 1.0;
        },
        false, QStringLiteral("重置蒙版内取景"));
}

void EditorInspectorController::setCameraNumber(const QString &field, double value, bool live,
                                                const QString &actionName) {
    if (!std::isfinite(value))
        return;
    mutateCamera(
        [field, value](CameraStyle &c) {
            if (field == QLatin1String("size")) c.size = std::clamp(value, 0.05, 0.8);
            else if (field == QLatin1String("roundness")) c.roundness = std::clamp(value, 0.0, 1.0);
            else if (field == QLatin1String("borderWidth"))
                c.borderWidth = std::clamp(value, 0.0, 18.0);
            else if (field == QLatin1String("shadowStrength"))
                c.shadowStrength = std::clamp(value, 0.0, 1.0);
            else if (field == QLatin1String("scaleDuringZoom"))
                c.scaleDuringZoom = std::clamp(value, 0.35, 1.25);
            else if (field == QLatin1String("contentScale"))
                c.contentScale = std::clamp(value, 1.0, 3.0);
        },
        live, actionName);
}

void EditorInspectorController::setCameraMirrored(bool mirrored) {
    mutateCamera([mirrored](CameraStyle &c) { c.isMirrored = mirrored; }, false,
                 QStringLiteral("切换摄像头镜像"));
}

void EditorInspectorController::addCameraMotionAtPlayhead() {
    if (!m_timeline)
        return;
    const double t = playbackTime();
    const double dur = std::max(outputDuration(), 0.2);
    m_timeline->createMotionRange(QStringLiteral("camera"), t, std::min(t + 1.8, dur));
}

void EditorInspectorController::insertCameraLayoutPreset(const QString &kind) {
    if (!m_store)
        return;
    const auto &project = m_store->project();
    const double t = playbackTime();
    const double dur = std::max(outputDuration(), 0.2);
    CameraMotionClip clip;
    clip.timing.startTime = std::clamp(t, 0.0, std::max(dur - 0.16, 0.0));
    clip.timing.duration = std::min(1.8, std::max(dur - clip.timing.startTime, 0.16));
    clip.timing.leadInDuration =
        std::min(project.motion.defaultZoomTransitionDuration, clip.timing.duration);
    clip.timing.preferredLeadInDuration = clip.timing.leadInDuration;
    if (kind == QLatin1String("fullscreen")) {
        clip.target.layout = {true, project.camera.shape};
        clip.target.position = {0.5, 0.5};
        clip.target.size = 1.0;
        clip.target.roundness = project.camera.roundness;
        clip.target.opacity = 1.0;
    } else {
        clip.target.layout = {false, project.camera.shape};
        clip.target.position = project.camera.position;
        clip.target.size = project.camera.size;
        clip.target.roundness = project.camera.roundness;
        clip.target.opacity = 1.0;
    }
    try {
        const auto tl = insertingCameraMotion(project.timeline, clip);
        m_store->replaceTimeline(tl, QStringLiteral("添加摄像头动画"));
        m_store->setSelection(EditorSelection{EditorSelection::Kind::cameraMotion, clip.id});
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorInspectorController::saveCameraLayoutPreset(const QString &name) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty() || !committedProject())
        return;
    const auto &p = *committedProject();
    SavedCameraLayoutPreset preset;
    preset.name = trimmed;
    preset.cameraTarget = {{false, p.camera.shape}, p.camera.position, p.camera.size,
                           p.camera.roundness, p.camera.isHidden ? 0.0 : 1.0};
    preset.screenTarget = {p.canvas.contentPosition, p.canvas.contentScale, 0, 0, 0, 0.65};
    bool replaced = false;
    for (auto &existing : m_cameraLayoutPresets) {
        if (existing.name.compare(trimmed, Qt::CaseInsensitive) == 0) {
            preset.id = existing.id;
            existing = preset;
            replaced = true;
            break;
        }
    }
    if (!replaced)
        m_cameraLayoutPresets.append(preset);
    m_presetStore.saveCameraLayoutPresets(m_cameraLayoutPresets);
    emit presetsChanged();
}

void EditorInspectorController::applyCameraLayoutPreset(const QString &id) {
    if (!m_store)
        return;
    for (const auto &preset : m_cameraLayoutPresets) {
        if (preset.id != id)
            continue;
        const auto &project = m_store->project();
        const double t = playbackTime();
        const double dur = std::max(outputDuration(), 0.2);
        CameraMotionClip clip;
        clip.timing.startTime = std::clamp(t, 0.0, std::max(dur - 0.16, 0.0));
        clip.timing.duration = std::min(1.8, std::max(dur - clip.timing.startTime, 0.16));
        clip.timing.leadInDuration =
            std::min(project.motion.defaultZoomTransitionDuration, clip.timing.duration);
        clip.timing.preferredLeadInDuration = clip.timing.leadInDuration;
        clip.target = preset.cameraTarget;
        try {
            const auto tl = insertingCameraMotion(project.timeline, clip);
            m_store->replaceTimeline(tl, QStringLiteral("应用布局预设"));
            m_store->setSelection(EditorSelection{EditorSelection::Kind::cameraMotion, clip.id});
        } catch (const std::exception &e) {
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
        return;
    }
}

void EditorInspectorController::deleteCameraLayoutPreset(const QString &id) {
    const auto oldSize = m_cameraLayoutPresets.size();
    m_cameraLayoutPresets.erase(
        std::remove_if(m_cameraLayoutPresets.begin(), m_cameraLayoutPresets.end(),
                       [&](const SavedCameraLayoutPreset &p) { return p.id == id; }),
        m_cameraLayoutPresets.end());
    if (m_cameraLayoutPresets.size() != oldSize) {
        m_presetStore.saveCameraLayoutPresets(m_cameraLayoutPresets);
        emit presetsChanged();
    }
}

void EditorInspectorController::setCameraMotionVisible(bool visible) {
    setCameraMotionNumber(QStringLiteral("opacity"), visible ? 1.0 : 0.0, false,
                          QStringLiteral("调整摄像运动"));
}

void EditorInspectorController::setCameraMotionLayout(const QString &layout) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::cameraMotion || !m_store)
        return;
    const auto id = sel->id;
    const auto baseShape = m_store->project().camera.shape;
    mutateTimelineSelection(
        [id, layout, baseShape](ProjectTimeline &tl) {
            for (auto &c : tl.cameraMotionClips) {
                if (c.id == id) {
                    c.target.layout.fullscreen = (layout == QLatin1String("fullscreen"));
                    if (!c.target.layout.fullscreen)
                        c.target.layout.shape = baseShape;
                    break;
                }
            }
        },
        false, QStringLiteral("调整摄像运动"));
}

void EditorInspectorController::setCameraMotionShape(const QString &shape) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::cameraMotion)
        return;
    const auto id = sel->id;
    const auto s = cameraShapeFromId(shape);
    mutateTimelineSelection(
        [id, s](ProjectTimeline &tl) {
            for (auto &c : tl.cameraMotionClips) {
                if (c.id == id) {
                    c.target.layout = {false, s};
                    break;
                }
            }
        },
        false, QStringLiteral("调整摄像运动"));
}

void EditorInspectorController::setCameraMotionPosition(double x, double y, bool live) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::cameraMotion)
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, x, y](ProjectTimeline &tl) {
            for (auto &c : tl.cameraMotionClips) {
                if (c.id == id) {
                    c.target.position = {std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0)};
                    break;
                }
            }
        },
        live, QStringLiteral("调整摄像运动位置"));
}

void EditorInspectorController::setCameraMotionNumber(const QString &field, double value, bool live,
                                                      const QString &actionName) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::cameraMotion || !std::isfinite(value))
        return;
    const auto id = sel->id;
    mutateTimelineSelection(
        [id, field, value](ProjectTimeline &tl) {
            for (auto &c : tl.cameraMotionClips) {
                if (c.id != id)
                    continue;
                if (field == QLatin1String("opacity")) c.target.opacity = std::clamp(value, 0.0, 1.0);
                else if (field == QLatin1String("size")) c.target.size = std::clamp(value, 0.05, 1.0);
                else if (field == QLatin1String("roundness"))
                    c.target.roundness = std::clamp(value, 0.0, 1.0);
                else if (field == QLatin1String("duration"))
                    c.timing.duration = std::max(value, 0.08);
                else if (field == QLatin1String("leadInDuration")) {
                    const double v = std::clamp(value, 0.0, c.timing.duration);
                    c.timing.leadInDuration = v;
                    c.timing.preferredLeadInDuration = v;
                    c.timing.leadInProgressOffset = 0;
                }
                break;
            }
        },
        live, actionName);
}

void EditorInspectorController::returnToCameraBase() {
    if (m_store)
        m_store->setSelection(EditorSelection{EditorSelection::Kind::camera});
}

void EditorInspectorController::deleteSelectedCameraMotion() {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!sel || sel->kind != EditorSelection::Kind::cameraMotion || !m_store)
        return;
    try {
        const auto tl = removingCameraMotion(m_store->project().timeline, sel->id,
                                             m_store->project().motion.defaultZoomTransitionDuration);
        m_store->replaceTimeline(tl, QStringLiteral("删除摄像运动"));
        m_store->setSelection(EditorSelection{EditorSelection::Kind::camera});
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorInspectorController::adjustCameraSyncMs(int deltaMs) {
    if (!m_store)
        return;
    auto project = m_store->project();
    if (!project.media || !project.media->camera)
        return;
    project.media->camera->sourceStartTime =
        std::max(project.media->camera->sourceStartTime + double(deltaMs) / 1000.0, 0.0);
    if (auto cmd = ProjectCommand::replacing(m_store->project(), project)) {
        performCommand(*cmd, QStringLiteral("校准摄像头音画同步"));
        if (m_playback)
            m_playback->scheduleCameraSyncAudition(playbackTime());
    }
}

void EditorInspectorController::adjustCameraSyncFrames(int frames) {
    const double camFps =
        (m_media && m_media->inventories().camera.videoFrameRate.has_value())
            ? std::max(*m_media->inventories().camera.videoFrameRate, 1.0)
            : 25.0;
    adjustCameraSyncMs(int(std::lround((double(frames) / camFps) * 1000.0)));
}

void EditorInspectorController::resetCameraSync() {
    if (!m_store)
        return;
    auto project = m_store->project();
    if (!project.media || !project.media->camera)
        return;
    project.media->camera->sourceStartTime =
        project.media->microphone ? project.media->microphone->sourceStartTime : 0.0;
    if (auto cmd = ProjectCommand::replacing(m_store->project(), project)) {
        performCommand(*cmd, QStringLiteral("归零摄像头音画同步"));
        if (m_playback)
            m_playback->scheduleCameraSyncAudition(playbackTime());
    }
}

void EditorInspectorController::adjustCameraAnchorMs(int deltaMs) {
    const auto *plan = m_media ? m_media->mediaPlan() : nullptr;
    if (!m_store || !plan)
        return;
    const auto srcTime = plan->timeline.sourceTime(playbackTime());
    if (!srcTime)
        return;
    auto project = m_store->project();
    if (!project.media || !project.media->camera)
        return;
    auto &anchors = project.media->camera->syncAnchors;
    const double camFps =
        m_media->inventories().camera.videoFrameRate.value_or(25.0);
    const double tol = std::max(0.5 / std::max(camFps, 1.0), 0.020);
    const double delta = double(deltaMs) / 1000.0;
    int bestIdx = -1;
    double bestDist = tol + 1.0;
    for (int i = 0; i < anchors.size(); ++i) {
        const double d = std::abs(anchors[i].sourceTime - *srcTime);
        if (d <= tol && d < bestDist) {
            bestDist = d;
            bestIdx = i;
        }
    }
    if (bestIdx >= 0) {
        anchors[bestIdx].offset = std::clamp(anchors[bestIdx].offset + delta, -10.0, 10.0);
    } else {
        const double curOff = MediaSyncAnchorCurve(anchors).offset(*srcTime);
        anchors.append(SyncAnchor{*srcTime, std::clamp(curOff + delta, -10.0, 10.0)});
    }
    if (auto cmd = ProjectCommand::replacing(m_store->project(), project)) {
        performCommand(*cmd, QStringLiteral("调整摄像头分段同步"));
        if (m_playback)
            m_playback->scheduleCameraSyncAudition(playbackTime());
    }
}

void EditorInspectorController::removeCameraAnchorAtPlayhead() {
    const auto *plan = m_media ? m_media->mediaPlan() : nullptr;
    if (!m_store || !plan)
        return;
    const auto srcTime = plan->timeline.sourceTime(playbackTime());
    if (!srcTime)
        return;
    auto project = m_store->project();
    if (!project.media || !project.media->camera)
        return;
    auto &anchors = project.media->camera->syncAnchors;
    const double camFps = m_media->inventories().camera.videoFrameRate.value_or(25.0);
    const double tol = std::max(0.5 / std::max(camFps, 1.0), 0.020);
    int bestIdx = -1;
    double bestDist = tol + 1.0;
    for (int i = 0; i < anchors.size(); ++i) {
        const double d = std::abs(anchors[i].sourceTime - *srcTime);
        if (d <= tol && d < bestDist) {
            bestDist = d;
            bestIdx = i;
        }
    }
    if (bestIdx < 0)
        return;
    anchors.removeAt(bestIdx);
    if (auto cmd = ProjectCommand::replacing(m_store->project(), project)) {
        performCommand(*cmd, QStringLiteral("删除摄像头同步点"));
        if (m_playback)
            m_playback->scheduleCameraSyncAudition(playbackTime());
    }
}

// MARK: - Audio Inspector

void EditorInspectorController::setAudioVolume(bool microphone, double value, bool live) {
    if (!m_store || !std::isfinite(value))
        return;
    const double clamped = std::clamp(value, 0.0, 1.0);
    const auto segId = selectedPrimarySegmentId();
    if (segId) {
        const QString id = *segId;
        const QString action =
            microphone ? QStringLiteral("调整当前片段麦克风") : QStringLiteral("调整当前片段系统声音");
        if (live) {
            m_store->beginContinuousInteraction(EditorInteractionCommandScope::selection,
                                                m_store->selection());
            m_store->updateInteraction([id, microphone, clamped](RecorderProject &p) {
                auto ov = p.timeline.primarySegmentAudioOverrides.value(id);
                if (microphone) ov.microphoneVolume = clamped;
                else ov.systemVolume = clamped;
                p.timeline = settingSegmentAudio(p.timeline, id, ov);
            });
        } else {
            auto ov = m_store->project().timeline.primarySegmentAudioOverrides.value(id);
            if (microphone) ov.microphoneVolume = clamped;
            else ov.systemVolume = clamped;
            try {
                m_store->replaceTimeline(settingSegmentAudio(m_store->project().timeline, id, ov),
                                         action);
            } catch (const std::exception &e) {
                emit errorOccurred(QString::fromUtf8(e.what()));
            }
        }
        return;
    }
    const QString action =
        microphone ? QStringLiteral("调整麦克风音量") : QStringLiteral("调整系统声音音量");
    if (live) {
        m_store->beginContinuousInteraction(EditorInteractionCommandScope::audio);
        m_store->updateInteraction([microphone, clamped](RecorderProject &p) {
            if (microphone) p.audio.microphoneVolume = clamped;
            else p.audio.systemVolume = clamped;
        });
    } else {
        const auto before = m_store->project().audio;
        auto after = before;
        if (microphone) after.microphoneVolume = clamped;
        else after.systemVolume = clamped;
        if (auto cmd = ProjectCommand::replacing(before, after))
            performCommand(*cmd, action);
    }
}

void EditorInspectorController::setAudioMuted(bool microphone, bool muted) {
    if (!m_store)
        return;
    const auto segId = selectedPrimarySegmentId();
    if (segId) {
        const QString id = *segId;
        auto ov = m_store->project().timeline.primarySegmentAudioOverrides.value(id);
        if (microphone) ov.isMicrophoneMuted = muted;
        else ov.isSystemMuted = muted;
        try {
            m_store->replaceTimeline(
                settingSegmentAudio(m_store->project().timeline, id, ov),
                microphone ? QStringLiteral("切换当前片段麦克风") : QStringLiteral("切换当前片段系统声音"));
        } catch (const std::exception &e) {
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
        return;
    }
    const auto before = m_store->project().audio;
    auto after = before;
    if (microphone) after.isMicrophoneMuted = muted;
    else after.isSystemMuted = muted;
    if (auto cmd = ProjectCommand::replacing(before, after))
        performCommand(*cmd, microphone ? QStringLiteral("切换麦克风") : QStringLiteral("切换系统声音"));
}

void EditorInspectorController::resetSelectedSegmentAudio() {
    const auto segId = selectedPrimarySegmentId();
    if (!segId || !m_store)
        return;
    try {
        m_store->replaceTimeline(
            settingSegmentAudio(m_store->project().timeline, *segId, PrimarySegmentAudioOverrides{}),
            QStringLiteral("恢复全片声音设置"));
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorInspectorController::setInteractionSoundVoice(const QString &category,
                                                         const QString &voiceId) {
    if (!m_store)
        return;
    const auto before = m_store->project().audio;
    auto after = before;
    const bool turnOff = (voiceId == QLatin1String("off") || voiceId.isEmpty());
    if (category == QLatin1String("typing")) {
        if (turnOff) {
            after.interactionSound.typingEnabled = false;
        } else if (auto v = InteractionSoundMix::parseTyping(voiceId)) {
            after.interactionSound.typing = *v;
            after.interactionSound.typingEnabled = true;
        }
    } else if (category == QLatin1String("click")) {
        if (turnOff) {
            after.interactionSound.clickEnabled = false;
        } else if (auto v = InteractionSoundMix::parseClick(voiceId)) {
            after.interactionSound.click = *v;
            after.interactionSound.clickEnabled = true;
        }
    } else if (category == QLatin1String("motion")) {
        if (turnOff) {
            after.interactionSound.motionEnabled = false;
        } else if (auto v = InteractionSoundMix::parseMotion(voiceId)) {
            after.interactionSound.motion = *v;
            after.interactionSound.motionEnabled = true;
        }
    } else {
        return;
    }
    if (auto cmd = ProjectCommand::replacing(before, after))
        performCommand(*cmd, QStringLiteral("调整交互音效"));
}

void EditorInspectorController::setInteractionSoundVolume(const QString &category, double value,
                                                          bool live) {
    if (!m_store || !std::isfinite(value))
        return;
    const double clamped = std::clamp(value, 0.0, 1.0);
    auto apply = [category, clamped](AudioStyle &a) {
        if (category == QLatin1String("typing"))
            a.interactionSound.typingVolume = clamped;
        else if (category == QLatin1String("click"))
            a.interactionSound.clickVolume = clamped;
        else if (category == QLatin1String("motion"))
            a.interactionSound.motionVolume = clamped;
    };
    if (live) {
        m_store->beginContinuousInteraction(EditorInteractionCommandScope::audio);
        m_store->updateInteraction([apply](RecorderProject &p) { apply(p.audio); });
    } else {
        const auto before = m_store->project().audio;
        auto after = before;
        apply(after);
        if (auto cmd = ProjectCommand::replacing(before, after))
            performCommand(*cmd, QStringLiteral("调整交互音效音量"));
    }
}

void EditorInspectorController::startInteractionSoundAudition(const QString &voiceKey) {
    if (voiceKey.isEmpty()) {
        stopInteractionSoundAudition();
        return;
    }
    if (m_auditioningVoice == voiceKey && m_auditionTimer && m_auditionTimer->isActive())
        return;
    stopInteractionSoundAudition();
    m_auditionWavBuffer = InteractionSoundBank::wavBytesForVoice(voiceKey);
    m_auditioningVoice = voiceKey;
    m_auditionProgress = 0.05;
    const int pcmBytes = std::max(int(m_auditionWavBuffer.size()) - 44, 0);
    const double rawMs = (double(pcmBytes) / double(InteractionSoundBank::sampleRate * 4)) * 1000.0;
    m_auditionDurationMs = std::clamp(rawMs > 1.0 ? rawMs : 360.0, 260.0, 950.0);
    m_auditionStartMs = QDateTime::currentMSecsSinceEpoch();
    emit auditionChanged();

#ifdef _WIN32
    const QString platform = QGuiApplication::platformName();
    if (!m_auditionWavBuffer.isEmpty() && platform != QLatin1String("offscreen") &&
        platform != QLatin1String("minimal")) {
        PlaySoundW(reinterpret_cast<LPCWSTR>(m_auditionWavBuffer.constData()), nullptr,
                   SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    }
#endif
    if (!m_auditionTimer) {
        m_auditionTimer = new QTimer(this);
        m_auditionTimer->setInterval(33);
        connect(m_auditionTimer, &QTimer::timeout, this, [this] {
            const double elapsed =
                double(QDateTime::currentMSecsSinceEpoch() - m_auditionStartMs);
            const double p = std::clamp(elapsed / std::max(m_auditionDurationMs, 1.0), 0.0, 1.0);
            m_auditionProgress = p;
            emit auditionChanged();
            if (p >= 1.0)
                stopInteractionSoundAudition();
        });
    }
    m_auditionTimer->start();
}

void EditorInspectorController::stopInteractionSoundAudition() {
    if (m_auditionTimer)
        m_auditionTimer->stop();
#ifdef _WIN32
    const QString platform = QGuiApplication::platformName();
    if (!m_auditioningVoice.isEmpty() && platform != QLatin1String("offscreen") &&
        platform != QLatin1String("minimal")) {
        PlaySoundW(nullptr, nullptr, 0);
    }
#endif
    if (!m_auditioningVoice.isEmpty() || m_auditionProgress > 0.0) {
        m_auditioningVoice.clear();
        m_auditionProgress = 0.0;
        emit auditionChanged();
    }
    m_auditionWavBuffer.clear();
}

// MARK: - Scene / Style Presets

QString EditorInspectorController::nextStylePresetName() const {
    const QString prefix = trText("场景");
    for (int i = 1; i < 1000; ++i) {
        const QString cand = QStringLiteral("%1 %2").arg(prefix).arg(i);
        if (!isStylePresetNameConflicting(cand))
            return cand;
    }
    return prefix;
}

bool EditorInspectorController::isStylePresetNameConflicting(const QString &name,
                                                             const QString &updatingId) const {
    const QString trimmed = name.trimmed();
    for (const auto &p : m_presets) {
        if (p.id != updatingId && p.name.compare(trimmed, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

bool EditorInspectorController::saveStylePreset(const QString &name, const QString &updatingId) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty() || isStylePresetNameConflicting(trimmed, updatingId) || !committedProject())
        return false;
    const auto &project = *committedProject();
    const QSizeF px = m_owner ? m_owner->sourcePixelSize() : QSizeF{};
    std::optional<QSize> dims;
    if (px.width() > 0 && px.height() > 0)
        dims = QSize(int(std::lround(px.width())), int(std::lround(px.height())));
    const auto zoomScale =
        m_preferences ? std::optional<double>(m_preferences->rememberedZoomCreationScale())
                      : std::nullopt;
    auto snapshot =
        EditorStylePreset::fromProject(trimmed, project, dims, zoomScale, updatingId);

    const auto bgKind = project.canvas.backgroundSource.kind;
    if (bgKind == BackgroundSource::Kind::systemImage || bgKind == BackgroundSource::Kind::systemVideo ||
        bgKind == BackgroundSource::Kind::projectImage || bgKind == BackgroundSource::Kind::projectVideo) {
        QString srcPath;
        if (bgKind == BackgroundSource::Kind::systemImage ||
            bgKind == BackgroundSource::Kind::systemVideo) {
            srcPath = project.canvas.backgroundSource.value;
        } else if (!m_packagePath.isEmpty()) {
            srcPath = QDir(m_packagePath).filePath(project.canvas.backgroundSource.value);
        }
        if (!srcPath.isEmpty() && QFileInfo::exists(srcPath)) {
            if (auto retained = ScenePresetBackgroundAsset::retain(
                    srcPath, project.canvas.backgroundSource.isVideo(),
                    m_presetStore.assetsDirectory())) {
                snapshot.backgroundAsset = *retained;
                snapshot.includesBackground = true;
            }
        }
    }

    auto updated = m_presets;
    bool replaced = false;
    for (auto &existing : updated) {
        if (existing.id == snapshot.id) {
            existing = snapshot;
            replaced = true;
            break;
        }
    }
    if (!replaced)
        updated.append(snapshot);
    if (!m_presetStore.save(updated)) {
        emit errorOccurred(trText("预设未保存。请确认背景文件可读取后重试。"));
        return false;
    }
    m_presets = updated;
    m_activePresetId = snapshot.id;
    m_activePresetSnapshot =
        EditorStylePreset::fromProject(trimmed, project, dims, zoomScale, snapshot.id);
    m_activePresetSnapshot->backgroundAsset = snapshot.backgroundAsset;
    emit presetsChanged();
    return true;
}

bool EditorInspectorController::applyStylePreset(const QString &presetId) {
    if (!m_store)
        return false;
    std::optional<EditorStylePreset> found;
    for (const auto &p : m_presets) {
        if (p.id == presetId) {
            found = p;
            break;
        }
    }
    if (!found)
        return false;
    const auto baseline = m_store->project();
    std::optional<BackgroundSource> bgOverride;
    if (found->backgroundAsset && found->backgroundAsset->isAvailable(m_presetStore.assetsDirectory()) &&
        m_owner) {
        const QString srcPath =
            found->backgroundAsset->resolvedPath(m_presetStore.assetsDirectory());
        const QString relPath = m_owner->importBackgroundAssetFile(srcPath);
        if (!relPath.isEmpty()) {
            BackgroundSource s;
            s.kind = found->backgroundAsset->isVideo ? BackgroundSource::Kind::projectVideo
                                                     : BackgroundSource::Kind::projectImage;
            s.value = relPath;
            bgOverride = s;
        }
    }
    const auto result = found->applying(baseline, m_presetStore.assetsDirectory(), bgOverride);
    QVector<std::optional<ProjectCommand>> batch{
        ProjectCommand::replacing(baseline.canvas, result.canvas),
        ProjectCommand::replacing(baseline.camera, result.camera),
        ProjectCommand::replacing(baseline.cursorStyle, result.cursorStyle),
        ProjectCommand::replacing(baseline.motion, result.motion),
        ProjectCommand::replacing(baseline.audio, result.audio),
        ProjectCommand::replacing(baseline.openingSequence, result.openingSequence),
    };
    try {
        m_store->performBatch(batch,
                              trText("应用场景预设") + QStringLiteral("“%1”").arg(found->name));
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return false;
    }
    const auto zoomScale =
        m_preferences ? std::optional<double>(m_preferences->rememberedZoomCreationScale())
                      : std::nullopt;
    m_activePresetId = found->id;
    m_activePresetSnapshot = EditorStylePreset::fromProject(found->name, m_store->project(),
                                                            std::nullopt, zoomScale, found->id);
    m_activePresetSnapshot->backgroundAsset = found->backgroundAsset;
    emit presetsChanged();
    return true;
}

void EditorInspectorController::deleteStylePreset(const QString &presetId) {
    QVector<EditorStylePreset> updated;
    for (const auto &p : m_presets) {
        if (p.id != presetId)
            updated.append(p);
    }
    if (updated.size() == m_presets.size())
        return;
    if (!m_presetStore.save(updated)) {
        emit errorOccurred(trText("删除预设失败。"));
        return;
    }
    m_presets = updated;
    if (m_defaultPresetId == presetId)
        setDefaultStylePreset({});
    if (m_activePresetId == presetId) {
        m_activePresetId.clear();
        m_activePresetSnapshot.reset();
    }
    emit presetsChanged();
}

void EditorInspectorController::setDefaultStylePreset(const QString &presetId) {
    m_defaultPresetId = presetId;
    m_presetStore.setDefaultPresetId(presetId.isEmpty() ? std::nullopt
                                                        : std::optional<QString>(presetId));
    emit presetsChanged();
}

bool EditorInspectorController::updateSelectedTitleSpec(const QVariantMap &patch) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!m_store || !sel || sel->kind != EditorSelection::Kind::sticker || m_packagePath.isEmpty())
        return false;
    const QString id = sel->id;
    bool updated = false;
    QString renderedRelPath;
    EditableTitleSpec updatedSpec;
    for (const auto &c : m_store->project().timeline.stickerClips) {
        if (c.id == id && c.titleSpec) {
            updatedSpec = *c.titleSpec;
            if (patch.contains(QStringLiteral("preset"))) {
                const QString nextPreset = patch.value(QStringLiteral("preset")).toString();
                const QString keepText = updatedSpec.text;
                const QString keepSub = updatedSpec.subtitle;
                updatedSpec = TitleArtworkRenderer::defaultSpecForPreset(nextPreset, keepText);
                updatedSpec.subtitle = keepSub;
            }
            if (patch.contains(QStringLiteral("text")))
                updatedSpec.text = patch.value(QStringLiteral("text")).toString();
            if (patch.contains(QStringLiteral("subtitle")))
                updatedSpec.subtitle = patch.value(QStringLiteral("subtitle")).toString();
            if (patch.contains(QStringLiteral("fontWeight")))
                updatedSpec.fontWeight = std::clamp(patch.value(QStringLiteral("fontWeight")).toInt(), 400, 900);
            if (patch.contains(QStringLiteral("textColor"))) {
                if (const auto col = HexColor::parse(patch.value(QStringLiteral("textColor")).toString()))
                    updatedSpec.textColor = *col;
            }
            if (patch.contains(QStringLiteral("accentColor"))) {
                if (const auto col = HexColor::parse(patch.value(QStringLiteral("accentColor")).toString()))
                    updatedSpec.accentColor = *col;
            }
            if (patch.contains(QStringLiteral("alignment")))
                updatedSpec.alignment = patch.value(QStringLiteral("alignment")).toString();
            if (patch.contains(QStringLiteral("glyphShadowEnabled")))
                updatedSpec.glyphShadowEnabled = patch.value(QStringLiteral("glyphShadowEnabled")).toBool();
            if (patch.contains(QStringLiteral("glyphShadowRadius")))
                updatedSpec.glyphShadowRadius = std::clamp(patch.value(QStringLiteral("glyphShadowRadius")).toDouble(), 0.0, 96.0);
            renderedRelPath = c.relativePath.isEmpty()
                                  ? QStringLiteral("media/titles/%1.png").arg(c.id.toLower())
                                  : c.relativePath;
            updated = true;
            break;
        }
    }
    if (!updated)
        return false;
    const QString absPath = QDir(m_packagePath).filePath(renderedRelPath);
    if (!TitleArtworkRenderer::writePng(updatedSpec, absPath))
        return false;
    mutateTimelineSelection(
        [id, updatedSpec, renderedRelPath](ProjectTimeline &tl) {
            for (auto &c : tl.stickerClips) {
                if (c.id == id) {
                    c.titleSpec = updatedSpec;
                    c.relativePath = renderedRelPath;
                    break;
                }
            }
        },
        false, QStringLiteral("编辑标题样式"));
    return true;
}

QVariantList EditorInspectorController::motionEditableTexts() const {
    QVariantList out;
    const auto *p = previewProject();
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!p || !sel || sel->kind != EditorSelection::Kind::animation)
        return out;
    for (const auto &c : p->timeline.animationClips) {
        if (c.id == sel->id && c.templateKind == AnimationTemplate::customHtml) {
            for (const auto &item : HtmlMotionEditing::parseEditableTexts(c.htmlSource)) {
                out.push_back(QVariantMap{
                    {QStringLiteral("id"), item.id},
                    {QStringLiteral("label"), item.label},
                    {QStringLiteral("text"), item.text},
                });
            }
            break;
        }
    }
    return out;
}

QVariantList EditorInspectorController::motionColorSwatches() const {
    QVariantList out;
    const auto *p = previewProject();
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!p || !sel || sel->kind != EditorSelection::Kind::animation)
        return out;
    for (const auto &c : p->timeline.animationClips) {
        if (c.id == sel->id && c.templateKind == AnimationTemplate::customHtml) {
            for (const auto &sw : HtmlMotionEditing::parseColorSwatches(c.htmlSource)) {
                out.push_back(QVariantMap{
                    {QStringLiteral("id"), sw.id},
                    {QStringLiteral("label"), sw.label},
                    {QStringLiteral("hexColor"), sw.hexColor},
                    {QStringLiteral("count"), sw.occurrenceCount},
                });
            }
            break;
        }
    }
    return out;
}

bool EditorInspectorController::updateMotionText(const QString &paramId, const QString &text) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!m_store || !sel || sel->kind != EditorSelection::Kind::animation)
        return false;
    const QString id = sel->id;
    bool changed = false;
    QString nextHtml;
    for (const auto &c : m_store->project().timeline.animationClips) {
        if (c.id == id && c.templateKind == AnimationTemplate::customHtml) {
            nextHtml = HtmlMotionEditing::applyTextEdit(c.htmlSource, paramId, text);
            changed = (nextHtml != c.htmlSource);
            break;
        }
    }
    if (!changed)
        return false;
    WebView2HtmlRenderer::shared().clearCache();
    mutateTimelineSelection(
        [id, nextHtml](ProjectTimeline &tl) {
            for (auto &c : tl.animationClips) {
                if (c.id == id) {
                    c.htmlSource = nextHtml;
                    break;
                }
            }
        },
        false, QStringLiteral("编辑动效文本"));
    return true;
}

bool EditorInspectorController::updateMotionColorSwatch(const QString &swatchId,
                                                        const QString &hexColor) {
    const auto sel = m_store ? m_store->selection() : std::nullopt;
    if (!m_store || !sel || sel->kind != EditorSelection::Kind::animation)
        return false;
    const QString id = sel->id;
    bool changed = false;
    QString nextHtml;
    for (const auto &c : m_store->project().timeline.animationClips) {
        if (c.id == id && c.templateKind == AnimationTemplate::customHtml) {
            nextHtml = HtmlMotionEditing::applyColorSwatchEdit(c.htmlSource, swatchId, hexColor);
            changed = (nextHtml != c.htmlSource);
            break;
        }
    }
    if (!changed)
        return false;
    WebView2HtmlRenderer::shared().clearCache();
    mutateTimelineSelection(
        [id, nextHtml](ProjectTimeline &tl) {
            for (auto &c : tl.animationClips) {
                if (c.id == id) {
                    c.htmlSource = nextHtml;
                    break;
                }
            }
        },
        false, QStringLiteral("编辑动效配色"));
    return true;
}

QString EditorInspectorController::batchSelectionKind() const {
    if (!m_timeline)
        return {};
    const auto &sel = m_timeline->multiSelection();
    if (sel.size() < 2)
        return {};
    const auto firstKind = sel.first().kind;
    for (int i = 1; i < sel.size(); ++i) {
        if (sel[i].kind != firstKind)
            return {};
    }
    using K = EditorSelection::Kind;
    switch (firstKind) {
    case K::zoom: return QStringLiteral("zoom");
    case K::screenMotion: return QStringLiteral("screenMotion");
    case K::cameraMotion: return QStringLiteral("cameraMotion");
    case K::sticker: return QStringLiteral("sticker");
    case K::audio:
    case K::audioClip: return QStringLiteral("audio");
    case K::subtitle: return QStringLiteral("subtitle");
    case K::videoClip: return QStringLiteral("video");
    default: return {};
    }
}

int EditorInspectorController::batchSelectionCount() const {
    if (batchSelectionKind().isEmpty() || !m_timeline)
        return 0;
    return m_timeline->multiSelection().size();
}

int EditorInspectorController::applyBatchProperty(const QString &propertyKey,
                                                  const QVariant &value) {
    if (!m_store || !m_timeline)
        return 0;
    const QString kind = batchSelectionKind();
    if (kind.isEmpty())
        return 0;
    QSet<QString> ids;
    for (const auto &s : m_timeline->multiSelection())
        ids.insert(s.id);
    if (ids.size() < 2)
        return 0;

    ProjectTimeline tl = m_store->project().timeline;
    int updated = 0;
    const double numVal = value.toDouble();
    const bool boolVal = value.toBool();
    const QString strVal = value.toString();

    if (kind == QLatin1String("zoom")) {
        for (auto &z : tl.zoomClips) {
            if (!ids.contains(z.id))
                continue;
            if (propertyKey == QLatin1String("scale") && std::isfinite(numVal)) {
                z.scale = std::clamp(numVal, 1.0, 6.0);
                ++updated;
            } else if (propertyKey == QLatin1String("enterDuration") && std::isfinite(numVal)) {
                z.enterDuration = std::clamp(numVal, 0.0, 4.0);
                z.preferredEnterDuration = z.enterDuration;
                ++updated;
            } else if (propertyKey == QLatin1String("exitDuration") && std::isfinite(numVal)) {
                z.exitDuration = std::clamp(numVal, 0.0, 4.0);
                z.preferredExitDuration = z.exitDuration;
                ++updated;
            } else if (propertyKey == QLatin1String("easing")) {
                if (strVal == QLatin1String("linear"))
                    z.easing = ZoomEasingPreset::linear;
                else if (strVal == QLatin1String("quadratic") || strVal == QLatin1String("easeInOut"))
                    z.easing = ZoomEasingPreset::quadratic;
                else if (strVal == QLatin1String("cubic") || strVal == QLatin1String("easeOut"))
                    z.easing = ZoomEasingPreset::cubic;
                else if (strVal == QLatin1String("quintic"))
                    z.easing = ZoomEasingPreset::quintic;
                else if (strVal == QLatin1String("spring"))
                    z.easing = ZoomEasingPreset::spring;
                ++updated;
            } else if (propertyKey == QLatin1String("focusBlur") && std::isfinite(numVal)) {
                FocusEffect fe = z.focusEffect.value_or(FocusEffect{});
                fe.blur = std::clamp(numVal, 0.0, 1.0);
                z.focusEffect = fe;
                ++updated;
            }
        }
    } else if (kind == QLatin1String("screenMotion")) {
        for (auto &c : tl.screenMotionClips) {
            if (!ids.contains(c.id))
                continue;
            if (propertyKey == QLatin1String("scale") && std::isfinite(numVal)) {
                c.target.scale = std::clamp(numVal, 0.5, 4.0);
                ++updated;
            } else if (propertyKey == QLatin1String("tiltX") && std::isfinite(numVal)) {
                c.target.rotationX = std::clamp(numVal, -45.0, 45.0);
                ++updated;
            } else if (propertyKey == QLatin1String("tiltY") && std::isfinite(numVal)) {
                c.target.rotationY = std::clamp(numVal, -45.0, 45.0);
                ++updated;
            } else if (propertyKey == QLatin1String("focusBlur") && std::isfinite(numVal)) {
                FocusEffect fe = c.focusEffect.value_or(FocusEffect::linear());
                fe.blur = std::clamp(numVal, 0.0, 1.0);
                c.focusEffect = fe;
                ++updated;
            }
        }
    } else if (kind == QLatin1String("cameraMotion")) {
        for (auto &c : tl.cameraMotionClips) {
            if (!ids.contains(c.id))
                continue;
            if (propertyKey == QLatin1String("size") && std::isfinite(numVal)) {
                c.target.size = std::clamp(numVal, 0.1, 1.0);
                ++updated;
            } else if (propertyKey == QLatin1String("cornerRadius") && std::isfinite(numVal)) {
                c.target.roundness = std::clamp(numVal, 0.0, 1.0);
                ++updated;
            }
        }
    } else if (kind == QLatin1String("sticker")) {
        for (auto &c : tl.stickerClips) {
            if (!ids.contains(c.id))
                continue;
            if (propertyKey == QLatin1String("opacity") && std::isfinite(numVal)) {
                c.opacity = std::clamp(numVal, 0.0, 1.0);
                ++updated;
            } else if (propertyKey == QLatin1String("width") && std::isfinite(numVal)) {
                c.width = std::clamp(numVal, 0.04, 1.5);
                ++updated;
            } else if (propertyKey == QLatin1String("cornerRadius") && std::isfinite(numVal)) {
                c.cornerRadius = std::clamp(numVal, 0.0, 64.0);
                ++updated;
            } else if (propertyKey == QLatin1String("aboveCamera")) {
                c.aboveCamera = boolVal;
                ++updated;
            }
        }
    } else if (kind == QLatin1String("audio")) {
        for (auto &c : tl.audioClips) {
            if (!ids.contains(c.id))
                continue;
            if (propertyKey == QLatin1String("volume") && std::isfinite(numVal)) {
                c.volume = std::clamp(numVal, 0.0, 2.0);
                ++updated;
            } else if (propertyKey == QLatin1String("fadeIn") && std::isfinite(numVal)) {
                c.fadeIn = std::clamp(numVal, 0.0, 5.0);
                ++updated;
            } else if (propertyKey == QLatin1String("fadeOut") && std::isfinite(numVal)) {
                c.fadeOut = std::clamp(numVal, 0.0, 5.0);
                ++updated;
            } else if (propertyKey == QLatin1String("muted")) {
                c.isMuted = boolVal;
                ++updated;
            }
        }
    } else if (kind == QLatin1String("video")) {
        for (auto &c : tl.videoClips) {
            if (!ids.contains(c.id))
                continue;
            if (propertyKey == QLatin1String("opacity") && std::isfinite(numVal)) {
                c.opacity = std::clamp(numVal, 0.0, 1.0);
                ++updated;
            } else if (propertyKey == QLatin1String("width") && std::isfinite(numVal)) {
                c.width = std::clamp(numVal, 0.1, 1.0);
                ++updated;
            } else if (propertyKey == QLatin1String("cornerRadius") && std::isfinite(numVal)) {
                c.cornerRadius = std::clamp(numVal, 0.0, 64.0);
                ++updated;
            } else if (propertyKey == QLatin1String("playbackRate") && std::isfinite(numVal)) {
                c.playbackRate = std::clamp(numVal, 0.25, 4.0);
                ++updated;
            }
        }
    } else if (kind == QLatin1String("subtitle")) {
        // Subtitles share global style; allow batch update of fontScale or bottomMargin.
        SubtitleStyle st = tl.subtitleStyle.value_or(SubtitleStyle{});
        if (propertyKey == QLatin1String("fontSize") && std::isfinite(numVal)) {
            st.fontScale = std::clamp(numVal > 1.0 ? numVal / 1080.0 : numVal, 0.015, 0.12);
            tl.subtitleStyle = st;
            updated = ids.size();
        } else if (propertyKey == QLatin1String("yPosition") && std::isfinite(numVal)) {
            st.bottomMargin = std::clamp(numVal, 0.01, 0.45);
            tl.subtitleStyle = st;
            updated = ids.size();
        }
    }

    if (updated == 0)
        return 0;
    try {
        if (const auto cmd = ProjectCommand::replacing(m_store->project().timeline, tl)) {
            performCommand(*cmd, QStringLiteral("批量调整 %1 个片段").arg(updated));
        }
        emit stateChanged();
        return updated;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return 0;
    }
}
} // namespace dogsc
