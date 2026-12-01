#include "EditorStore.h"
#include <QThread>
#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>
namespace dogsc {
namespace {
auto stickerCreationIntent(const StickerClip &clip) {
    const auto normalized = [](double value, double fallback, double maximum) {
        return std::clamp(std::isfinite(value) ? value : fallback, 0.0, maximum);
    };
    return std::tuple(clip.animation, clip.animationCurve, clip.exitAnimation,
                      normalized(clip.enterDuration, .7, 2), normalized(clip.exitDuration, .22, 2),
                      normalized(clip.backdropBlur, 20, 60), clip.backdropBlurIncludesCamera,
                      clip.hidesScreen, clip.hidesCamera);
}
EditorSelection fallbackSelection(EditorInteractionCommandScope scope) {
    using K = EditorSelection::Kind;
    switch (scope) {
    case EditorInteractionCommandScope::camera:
        return {K::camera};
    case EditorInteractionCommandScope::audio:
        return {K::audio};
    case EditorInteractionCommandScope::cursor:
        return {K::cursor};
    case EditorInteractionCommandScope::motion:
        return {K::zoomTrack};
    default:
        return {K::canvas};
    }
}
template <class Clip> const Clip *findClip(const QVector<Clip> &clips, const QString &id) {
    const auto it =
        std::find_if(clips.cbegin(), clips.cend(), [&](const auto &clip) { return clip.id == id; });
    return it == clips.cend() ? nullptr : &*it;
}
template <class Clip> Clip *findClip(QVector<Clip> &clips, const QString &id) {
    const auto it =
        std::find_if(clips.begin(), clips.end(), [&](const auto &clip) { return clip.id == id; });
    return it == clips.end() ? nullptr : &*it;
}
QJsonObject screenCreationStyle(const ScreenMotionClip &clip) {
    const auto timing = clip.timing.encode();
    QJsonObject result{{"target", clip.target.encode()},
                       {"easing", timing["easing"]},
                       {"customCurve", timing["customCurve"]},
                       {"leadInDuration", clip.timing.requestedLeadInDuration()},
                       {"returnDuration", clip.timing.requestedReturnDuration()}};
    if (clip.focusEffect)
        result["focusEffect"] = clip.focusEffect->encode();
    return result;
}
std::optional<EditorSelection> restorableSelection(std::optional<EditorSelection> selection) {
    if (selection && selection->kind == EditorSelection::Kind::crop)
        return EditorSelection{EditorSelection::Kind::screen};
    return selection;
}
} // namespace
EditorCanvasEditScope
EditorCanvasEditScope::fromSelection(std::optional<EditorSelection> selection) {
    if (!selection)
        return {};
    switch (selection->kind) {
    case EditorSelection::Kind::screen:
        return {Kind::screenBase};
    case EditorSelection::Kind::screenMotion:
        return {Kind::screenMotion, selection->id};
    case EditorSelection::Kind::camera:
        return {Kind::cameraBase};
    case EditorSelection::Kind::cameraMotion:
        return {Kind::cameraMotion, selection->id};
    default:
        return {};
    }
}
std::optional<EditorSelection> EditorCanvasEditScope::selection() const {
    switch (kind) {
    case Kind::screenBase:
        return EditorSelection{EditorSelection::Kind::screen};
    case Kind::screenMotion:
        return EditorSelection{EditorSelection::Kind::screenMotion, id};
    case Kind::cameraBase:
        return EditorSelection{EditorSelection::Kind::camera};
    case Kind::cameraMotion:
        return EditorSelection{EditorSelection::Kind::cameraMotion, id};
    default:
        return std::nullopt;
    }
}
std::optional<EditorTool>
EditorCanvasEditScope::tool(EditorCanvasInteractionOperation operation) const {
    switch (kind) {
    case Kind::screenBase:
        return operation == EditorCanvasInteractionOperation::move ? EditorTool::moveScreen
                                                                   : EditorTool::scaleScreen;
    case Kind::screenMotion:
        return EditorTool::editScreenMotion;
    case Kind::cameraBase:
        return operation == EditorCanvasInteractionOperation::move ? EditorTool::moveCamera
                                                                   : EditorTool::resizeCamera;
    case Kind::cameraMotion:
        return EditorTool::editCameraMotion;
    default:
        return std::nullopt;
    }
}
std::optional<CompositionPoint>
EditorCanvasEditScope::position(const RecorderProject &project) const {
    switch (kind) {
    case Kind::screenBase:
        return project.canvas.contentPosition;
    case Kind::cameraBase:
        return project.camera.position;
    case Kind::screenMotion:
        if (const auto c = findClip(project.timeline.screenMotionClips, id))
            return c->target.position;
        break;
    case Kind::cameraMotion:
        if (const auto c = findClip(project.timeline.cameraMotionClips, id))
            return c->target.position;
        break;
    default:
        break;
    }
    return std::nullopt;
}
std::optional<double> EditorCanvasEditScope::scale(const RecorderProject &project) const {
    switch (kind) {
    case Kind::screenBase:
        return project.canvas.contentScale;
    case Kind::cameraBase:
        return project.camera.size;
    case Kind::screenMotion:
        if (const auto c = findClip(project.timeline.screenMotionClips, id))
            return c->target.scale;
        break;
    case Kind::cameraMotion:
        if (const auto c = findClip(project.timeline.cameraMotionClips, id))
            return c->target.size;
        break;
    default:
        break;
    }
    return std::nullopt;
}
bool EditorCanvasEditScope::setPosition(RecorderProject &project, CompositionPoint point) const {
    switch (kind) {
    case Kind::screenBase:
        project.canvas.contentPosition = point;
        return true;
    case Kind::cameraBase:
        project.camera.position = point;
        return true;
    case Kind::screenMotion:
        if (auto c = findClip(project.timeline.screenMotionClips, id)) {
            c->target.position = point;
            return true;
        }
        break;
    case Kind::cameraMotion:
        if (auto c = findClip(project.timeline.cameraMotionClips, id)) {
            c->target.position = point;
            return true;
        }
        break;
    default:
        break;
    }
    return false;
}
bool EditorCanvasEditScope::setScale(RecorderProject &project, double scale) const {
    switch (kind) {
    case Kind::screenBase:
        project.canvas.contentScale = scale;
        return true;
    case Kind::cameraBase:
        project.camera.size = scale;
        return true;
    case Kind::screenMotion:
        if (auto c = findClip(project.timeline.screenMotionClips, id)) {
            c->target.scale = scale;
            return true;
        }
        break;
    case Kind::cameraMotion:
        if (auto c = findClip(project.timeline.cameraMotionClips, id)) {
            c->target.size = scale;
            return true;
        }
        break;
    default:
        break;
    }
    return false;
}
std::optional<ProjectCommand> committingInteraction(const EditorInteractionDraft &draft) {
    const auto &before = draft.baselineProject, &after = draft.previewProject;
    switch (draft.commandScope) {
    case EditorInteractionCommandScope::project:
        return ProjectCommand::replacing(before, after);
    case EditorInteractionCommandScope::canvas:
        return ProjectCommand::replacing(before.canvas, after.canvas);
    case EditorInteractionCommandScope::camera:
        return ProjectCommand::replacing(before.camera, after.camera);
    case EditorInteractionCommandScope::audio:
        return ProjectCommand::replacing(before.audio, after.audio);
    case EditorInteractionCommandScope::cursor:
        return ProjectCommand::replacing(before.cursorStyle, after.cursorStyle);
    case EditorInteractionCommandScope::motion:
        return ProjectCommand::replacing(before.motion, after.motion);
    case EditorInteractionCommandScope::selection:
        break;
    }
    using K = EditorSelection::Kind;
    switch (draft.selection.kind) {
    case K::canvas:
    case K::screen:
    case K::crop:
        return ProjectCommand::replacing(before.canvas, after.canvas);
    case K::camera:
        return ProjectCommand::replacing(before.camera, after.camera);
    case K::audio:
        return ProjectCommand::replacing(before.audio, after.audio);
    case K::cursor:
        return ProjectCommand::replacing(before.cursorStyle, after.cursorStyle);
    case K::zoomTrack:
    case K::screenMotionTrack:
        return std::nullopt;
    case K::primarySegment:
    case K::mosaic:
    case K::sticker:
    case K::videoClip:
    case K::audioClip:
    case K::subtitle:
    case K::animation:
        return ProjectCommand::replacing(before.timeline, after.timeline);
    case K::zoom: {
        if (before.timeline.zoomClips == after.timeline.zoomClips)
            return std::nullopt;
        auto isolated = before.timeline;
        isolated.zoomClips = after.timeline.zoomClips;
        return ProjectCommand::replacing(before.timeline, isolated);
    }
    case K::screenMotion: {
        const auto edited = findClip(after.timeline.screenMotionClips, draft.selection.id);
        if (!edited)
            throw ProjectCommandError(ProjectCommandErrorKind::invalidTimeline, "时间线",
                                      "屏幕 3D 草稿不完整。");
        return ProjectCommand::replacing(
            before.timeline, replacingScreenMotion(before.timeline, draft.selection.id, *edited));
    }
    case K::cameraMotion: {
        const auto edited = findClip(after.timeline.cameraMotionClips, draft.selection.id);
        if (!edited)
            throw ProjectCommandError(ProjectCommandErrorKind::invalidTimeline, "时间线",
                                      "摄像运动草稿不完整。");
        return ProjectCommand::replacing(
            before.timeline, replacingCameraMotion(before.timeline, draft.selection.id, *edited));
    }
    }
    return std::nullopt;
}
ProjectDocument::ProjectDocument(RecorderProject project, QObject *parent)
    : QObject(parent), m_project(std::move(project)) {}
bool ProjectDocument::replace(const RecorderProject &project) {
    if (QThread::currentThread() != thread())
        throw std::logic_error("ProjectDocument must publish on its owner thread.");
    if (project == m_project)
        return false;
    m_project = project;
    emit projectChanged();
    return true;
}
EditorStore::EditorStore(ProjectDocument *document, bool undoEnabled, QObject *parent)
    : QObject(parent), m_document(document), m_undoEnabled(undoEnabled) {
    if (!document || document->thread() != thread())
        throw std::invalid_argument("EditorStore requires a document on its owner thread.");
    connect(document, &ProjectDocument::projectChanged, this, [this] {
        endInteraction();
        emit previewChanged();
    });
}
void EditorStore::checkThread() const {
    if (QThread::currentThread() != thread())
        throw std::logic_error("EditorStore must edit on its owner thread.");
}
const RecorderProject &EditorStore::project() const {
    if (!m_document)
        throw std::logic_error("Editor document has closed.");
    return m_document->project();
}
const RecorderProject &EditorStore::previewProject() const {
    return m_interaction ? m_interaction->previewProject : project();
}
QString EditorStore::undoActionName() const {
    return canUndo() ? m_undo.last().name : QString();
}
QString EditorStore::redoActionName() const {
    return canRedo() ? m_redo.last().name : QString();
}
void EditorStore::setSelection(std::optional<EditorSelection> selection) {
    checkThread();
    if (selection == m_selection)
        return;
    resolveInteractionBeforeReplacement();
    m_selection = selection;
    emit selectionChanged();
}
void EditorStore::beginInteraction(EditorTool tool, EditorSelection selection,
                                   EditorInteractionCommandScope scope,
                                   std::optional<QString> policy) {
    checkThread();
    resolveInteractionBeforeReplacement();
    setSelection(selection);
    m_interaction =
        EditorInteractionDraft{QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper(),
                               tool,
                               selection,
                               scope,
                               policy,
                               project(),
                               project()};
    emit previewChanged();
}
bool EditorStore::beginContinuousInteraction(EditorInteractionCommandScope scope,
                                             std::optional<EditorSelection> selection,
                                             std::optional<QString> policy) {
    checkThread();
    const auto resolved = selection.value_or(m_selection.value_or(fallbackSelection(scope)));
    if (m_interaction && m_interaction->commandScope == scope &&
        m_interaction->selection == resolved) {
        if (policy && policy != m_interaction->commitWhenReplacedAs) {
            m_interaction->commitWhenReplacedAs = policy;
            emit previewChanged();
        }
        return true;
    }
    beginInteraction(EditorTool::select, resolved, scope, policy);
    return true;
}
void EditorStore::setContinuousInteractionReplacementPolicy(
    EditorInteractionCommandScope scope, std::optional<EditorSelection> selection,
    std::optional<QString> policy) {
    checkThread();
    const auto resolved = selection.value_or(m_selection.value_or(fallbackSelection(scope)));
    if (!m_interaction || m_interaction->commandScope != scope ||
        m_interaction->selection != resolved || m_interaction->commitWhenReplacedAs == policy)
        return;
    m_interaction->commitWhenReplacedAs = policy;
    emit previewChanged();
}
bool EditorStore::beginCanvasInteraction(EditorCanvasEditScope scope,
                                         EditorCanvasInteractionOperation operation) {
    checkThread();
    const auto selection = scope.selection();
    const auto tool = scope.tool(operation);
    if (!selection || !tool || !scope.position(project()) || !scope.scale(project()))
        return false;
    beginInteraction(*tool, *selection);
    return true;
}
void EditorStore::updateCanvasPosition(CompositionPoint position, EditorCanvasEditScope scope) {
    updateInteraction([&](auto &project) { scope.setPosition(project, position); });
}
void EditorStore::updateCanvasScale(double scale, EditorCanvasEditScope scope) {
    updateInteraction([&](auto &project) { scope.setScale(project, scale); });
}
void EditorStore::updateInteraction(const std::function<void(RecorderProject &)> &update) {
    checkThread();
    if (!m_interaction)
        return;
    auto draft = *m_interaction;
    update(draft.previewProject);
    m_interaction = draft;
    emit previewChanged();
}
void EditorStore::endInteraction() {
    if (m_interaction) {
        m_interaction.reset();
        emit previewChanged();
    }
}
void EditorStore::cancelInteraction() {
    checkThread();
    endInteraction();
}
void EditorStore::resolveInteractionBeforeReplacement() {
    if (!m_interaction)
        return;
    const auto name = m_interaction->commitWhenReplacedAs;
    if (!name) {
        endInteraction();
        return;
    }
    try {
        commitInteraction(name);
    } catch (const std::exception &e) {
        endInteraction();
        emit interactionCommitFailed(QString::fromUtf8(e.what()));
    }
}
EditorExternalActionPreparation EditorStore::prepareForExternalAction() {
    checkThread();
    if (!m_interaction)
        return EditorExternalActionPreparation::ready;
    if (m_interaction->commitWhenReplacedAs) {
        resolveInteractionBeforeReplacement();
        return EditorExternalActionPreparation::committedDraft;
    }
    endInteraction();
    return EditorExternalActionPreparation::cancelledDraft;
}
bool EditorStore::commitInteraction(std::optional<QString> name) {
    checkThread();
    if (!m_interaction)
        return false;
    const auto command = committingInteraction(*m_interaction);
    if (!command) {
        endInteraction();
        return false;
    }
    perform(*command, name);
    return true;
}
EditorStore::HistoryStep EditorStore::apply(const ProjectCommand &command, const QString &name,
                                            bool restoring,
                                            std::optional<EditorSelection> restored) {
    checkThread();
    const auto previousSelection = restorableSelection(m_selection);
    auto applied = command;
    auto next = project();
    applyProjectCommand(command, next);
    std::optional<double> rememberedScale;
    std::optional<QJsonObject> rememberedScreen;
    std::optional<QString> rememberedSticker;
    if (previousSelection) {
        const auto &selection = *previousSelection;
        if (selection.kind == EditorSelection::Kind::sticker) {
            const auto before = findClip(project().timeline.stickerClips, selection.id);
            const auto after = findClip(next.timeline.stickerClips, selection.id);
            if (before && after && stickerCreationIntent(*before) != stickerCreationIntent(*after))
                rememberedSticker = selection.id;
        }
        if (!restoring && selection.kind == EditorSelection::Kind::zoom) {
            const auto before = findClip(project().timeline.zoomClips, selection.id);
            const auto after = findClip(next.timeline.zoomClips, selection.id);
            if (before && after && std::abs(before->scale - after->scale) > .000001) {
                auto motion = next.motion;
                motion.defaultZoomScale = after->scale;
                if (auto defaults = ProjectCommand::replacing(next.motion, motion)) {
                    applyProjectCommand(*defaults, next);
                    applied = *ProjectCommand::batching({applied, defaults});
                }
                rememberedScale = after->scale;
            }
        }
        if (!restoring && selection.kind == EditorSelection::Kind::screenMotion &&
            project().timeline.sourceSequence == next.timeline.sourceSequence) {
            const auto before = findClip(project().timeline.screenMotionClips, selection.id);
            const auto after = findClip(next.timeline.screenMotionClips, selection.id);
            if (before && after) {
                const auto style = screenCreationStyle(*after);
                if (style != screenCreationStyle(*before)) {
                    auto motion = next.motion;
                    motion.defaultScreenMotion = style;
                    auto defaults =
                        ProjectCommand{DomainReplacement<MotionStyle>{next.motion, motion}};
                    applyProjectCommand(defaults, next);
                    applied = *ProjectCommand::batching({applied, defaults});
                    rememberedScreen = style;
                }
            }
        }
    }
    // Observers see the committed snapshot only after the old preview is gone.
    endInteraction();
    m_document->replace(next);
    ++m_revision;
    if (restoring && m_selection != restored) {
        m_selection = restored;
        emit selectionChanged();
    }
    emit committed();
    if (rememberedScale)
        emit zoomCreationScaleRemembered(*rememberedScale);
    if (rememberedScreen)
        emit screenMotionCreationStyleRemembered(*rememberedScreen);
    if (rememberedSticker)
        emit stickerCreationDefaultsChanged(*rememberedSticker);
    return {applied.inverse(), name, previousSelection};
}
void EditorStore::perform(const ProjectCommand &command, std::optional<QString> name) {
    auto inverse = apply(command, name.value_or(command.defaultActionName()));
    if (m_undoEnabled) {
        m_undo.push_back(inverse);
        m_redo.clear();
        emit historyChanged();
    }
}
void EditorStore::performBatch(const QVector<std::optional<ProjectCommand>> &commands,
                               const QString &name) {
    if (auto command = ProjectCommand::batching(commands))
        perform(*command, name);
}
void EditorStore::replaceExportSettings(const ExportSettings &settings,
                                        std::optional<QString> name) {
    if (auto command = ProjectCommand::replacing(project().exportSettings, settings))
        (void)apply(*command, name.value_or("调整导出设置"));
}
bool EditorStore::undo() {
    checkThread();
    if (!canUndo())
        return false;
    const auto step = m_undo.last();
    const auto inverse = apply(step.command, step.name, true, step.selection);
    m_undo.removeLast();
    m_redo.push_back(inverse);
    emit historyChanged();
    return true;
}
void EditorStore::replaceTimeline(const ProjectTimeline &timeline, std::optional<QString> name) {
    checkThread();
    if (auto command = ProjectCommand::replacing(project().timeline, timeline))
        perform(*command, name);
}
QString EditorStore::addMosaic(double time, double duration, const QString &name) {
    checkThread();
    const double minimum = std::min(.25, std::max(duration, 0.0));
    const double start = std::min(std::max(time, 0.0), std::max(duration - minimum, 0.0));
    MosaicClip clip;
    clip.timing = {start, std::max(std::min(3.0, duration - start), minimum)};
    auto timeline = project().timeline;
    timeline.mosaicClips.push_back(clip);
    replaceTimeline(timeline, name);
    setSelection(EditorSelection{EditorSelection::Kind::mosaic, clip.id});
    return clip.id;
}
QString EditorStore::addSticker(const QString &path, double time, double duration,
                                std::optional<double> preferred, const QString &name) {
    checkThread();
    const double minimum = std::min(.25, std::max(duration, 0.0));
    const double start = std::min(std::max(time, 0.0), std::max(duration - minimum, 0.0));
    QVector<StickerClip> active;
    qint64 highestLayer = -1;
    for (const auto &clip : project().timeline.stickerClips) {
        highestLayer = std::max(highestLayer, clip.layerIndex);
        if (clip.timing.contains(start))
            active.push_back(clip);
    }
    const CompositionPoint candidates[]{{.5, .5}, {.2, .22}, {.8, .22}, {.2, .78}, {.8, .78},
                                        {.5, .2}, {.5, .8},  {.18, .5}, {.82, .5}};
    CompositionPoint position = candidates[0];
    double best = -1;
    if (!active.isEmpty())
        for (const auto candidate : candidates) {
            double clearance = std::numeric_limits<double>::infinity();
            for (const auto &clip : active)
                clearance = std::min(clearance, std::hypot(candidate.x - clip.position.x,
                                                           candidate.y - clip.position.y));
            // Swift max(by:) keeps the first candidate on a tie.
            if (clearance > best) {
                best = clearance;
                position = candidate;
            }
        }
    if (highestLayer == std::numeric_limits<qint64>::max())
        throw ProjectCommandError(ProjectCommandErrorKind::invalidTimeline, "时间线",
                                  "贴图层级已超过支持范围。");
    StickerClip clip;
    clip.relativePath = path;
    clip.position = position;
    clip.width = active.isEmpty() ? .38 : .28;
    clip.layerIndex = highestLayer + 1;
    clip.timing = {start, std::max(std::min(preferred.value_or(3), duration - start), minimum)};
    if (m_stickerDefaults)
        m_stickerDefaults(clip);
    auto timeline = project().timeline;
    timeline.stickerClips.push_back(clip);
    replaceTimeline(timeline, name);
    setSelection(EditorSelection{EditorSelection::Kind::sticker, clip.id});
    return clip.id;
}
void EditorStore::removeSelectedOverlay(const QString &name) {
    checkThread();
    if (!m_selection)
        return;
    auto timeline = project().timeline;
    const auto id = m_selection->id;
    if (m_selection->kind == EditorSelection::Kind::mosaic)
        timeline.mosaicClips.removeIf([&](const auto &clip) { return clip.id == id; });
    else if (m_selection->kind == EditorSelection::Kind::sticker)
        timeline.stickerClips.removeIf([&](const auto &clip) { return clip.id == id; });
    else if (m_selection->kind == EditorSelection::Kind::videoClip)
        timeline.videoClips.removeIf([&](const auto &clip) { return clip.id == id; });
    else if (m_selection->kind == EditorSelection::Kind::animation)
        timeline.animationClips.removeIf([&](const auto &clip) { return clip.id == id; });
    else
        return;
    replaceTimeline(timeline, name);
    setSelection(EditorSelection{EditorSelection::Kind::canvas});
}
void EditorStore::setStickerCreationDefaultsProvider(std::function<void(StickerClip &)> provider) {
    checkThread();
    m_stickerDefaults = std::move(provider);
}
bool EditorStore::redo() {
    checkThread();
    if (!canRedo())
        return false;
    const auto step = m_redo.last();
    const auto inverse = apply(step.command, step.name, true, step.selection);
    m_redo.removeLast();
    m_undo.push_back(inverse);
    emit historyChanged();
    return true;
}
void EditorStore::setUndoEnabled(bool enabled) {
    checkThread();
    if (m_undoEnabled == enabled)
        return;
    m_undoEnabled = enabled;
    m_undo.clear();
    m_redo.clear();
    emit historyChanged();
}
} // namespace dogsc
