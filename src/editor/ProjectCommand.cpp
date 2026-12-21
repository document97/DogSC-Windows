#include "ProjectCommand.h"
#include <algorithm>
namespace dogsc {
namespace {
template <class> constexpr bool replacement = false;
template <class Value> constexpr bool replacement<DomainReplacement<Value>> = true;
QString errorMessage(ProjectCommandErrorKind kind, const QString &domain, const QString &reason) {
    switch (kind) {
    case ProjectCommandErrorKind::staleState:
        return "无法应用命令：" + domain + " 已被其他编辑修改。";
    case ProjectCommandErrorKind::duplicateZoom:
        return "无法添加缩放：轨道中已存在相同片段。";
    case ProjectCommandErrorKind::missingZoom:
        return "无法修改缩放：片段已不存在，请重新选择后再试。";
    case ProjectCommandErrorKind::mismatchedZoom:
        return "无法替换缩放：片段已发生变化，请重新选择后再试。";
    case ProjectCommandErrorKind::invalidTimeline:
        return "时间线无效：" + reason;
    case ProjectCommandErrorKind::invalidProjectDomain:
        return domain + "参数无效：" + reason;
    }
    return reason;
}
template <class Value> constexpr QStringView domainName() {
    if constexpr (std::is_same_v<Value, CanvasStyle>)
        return u"画布";
    else if constexpr (std::is_same_v<Value, CameraStyle>)
        return u"摄像头";
    else if constexpr (std::is_same_v<Value, AudioStyle>)
        return u"音频";
    else if constexpr (std::is_same_v<Value, CursorStyle>)
        return u"光标";
    else if constexpr (std::is_same_v<Value, MotionStyle>)
        return u"动画手感";
    else if constexpr (std::is_same_v<Value, OpeningSequence>)
        return u"开场";
    else if constexpr (std::is_same_v<Value, ExportSettings>)
        return u"导出设置";
    else if constexpr (std::is_same_v<Value, ProjectTimeline>)
        return u"时间线";
    else if constexpr (std::is_same_v<Value, RecorderProject>)
        return u"项目";
    else
        return u"缩放片段";
}
template <class Value> auto &domain(RecorderProject &project) {
    if constexpr (std::is_same_v<Value, CanvasStyle>)
        return project.canvas;
    else if constexpr (std::is_same_v<Value, CameraStyle>)
        return project.camera;
    else if constexpr (std::is_same_v<Value, AudioStyle>)
        return project.audio;
    else if constexpr (std::is_same_v<Value, CursorStyle>)
        return project.cursorStyle;
    else if constexpr (std::is_same_v<Value, MotionStyle>)
        return project.motion;
    else if constexpr (std::is_same_v<Value, OpeningSequence>)
        return project.openingSequence;
    else if constexpr (std::is_same_v<Value, ExportSettings>)
        return project.exportSettings;
    else if constexpr (std::is_same_v<Value, ProjectTimeline>)
        return project.timeline;
    else
        return project;
}
void sortZoom(QVector<ZoomClip> &clips) {
    std::stable_sort(clips.begin(), clips.end(), [](const auto &a, const auto &b) {
        return a.startTime == b.startTime ? a.id.toUpper() < b.id.toUpper()
                                          : a.startTime < b.startTime;
    });
}
qsizetype zoomIndex(const RecorderProject &project, const QString &id) {
    for (qsizetype i = 0; i < project.timeline.zoomClips.size(); ++i)
        if (project.timeline.zoomClips[i].id == id)
            return i;
    throw ProjectCommandError(ProjectCommandErrorKind::missingZoom, id);
}
void validateCommandTimeline(const ProjectTimeline &timeline) {
    try {
        validateTimeline(timeline);
    } catch (const std::invalid_argument &e) {
        throw ProjectCommandError(ProjectCommandErrorKind::invalidTimeline, "时间线",
                                  QString::fromUtf8(e.what()));
    }
}
void validateCommandProject(const RecorderProject &project, const QString &name) {
    try {
        validateProject(project);
    } catch (const std::invalid_argument &e) {
        throw ProjectCommandError(ProjectCommandErrorKind::invalidProjectDomain, name,
                                  QString::fromUtf8(e.what()));
    }
}
template <class Value>
void applyReplacement(const DomainReplacement<Value> &command, RecorderProject &project) {
    const auto name = domainName<Value>().toString();
    auto &current = domain<Value>(project);
    if (!(current == command.before))
        throw ProjectCommandError(ProjectCommandErrorKind::staleState, name);
    if constexpr (std::is_same_v<Value, ProjectTimeline>)
        validateCommandTimeline(command.after);
    else if constexpr (std::is_same_v<Value, RecorderProject>)
        validateCommandProject(command.after, name);
    else if constexpr (std::is_same_v<Value, OpeningSequence>) {
        auto candidate = project;
        candidate.openingSequence = command.after;
        validateCommandProject(candidate, name);
    } else if constexpr (!std::is_same_v<Value, ExportSettings>) {
        // Source validates these domains alone. A default project isolates validation from
        // unrelated, possibly legacy domains; no serialization round-trip is involved.
        RecorderProject isolated;
        domain<Value>(isolated) = command.after;
        validateCommandProject(isolated, name);
    }
    current = command.after;
}
} // namespace
ProjectCommandError::ProjectCommandError(ProjectCommandErrorKind kind, const QString &domain,
                                         const QString &reason)
    : std::invalid_argument(errorMessage(kind, domain, reason).toStdString()), kind(kind),
      domain(domain), reason(reason) {}
ProjectCommand ProjectCommand::inverse() const {
    return std::visit(
        [](const auto &command) -> ProjectCommand {
            using Type = std::decay_t<decltype(command)>;
            if constexpr (replacement<Type>)
                return {Type{command.after, command.before}};
            else if constexpr (std::is_same_v<Type, InsertZoomCommand>)
                return {RemoveZoomCommand{command.clip}};
            else if constexpr (std::is_same_v<Type, RemoveZoomCommand>)
                return {InsertZoomCommand{command.clip}};
            else {
                QVector<ProjectCommand> inverse;
                for (auto it = command.crbegin(); it != command.crend(); ++it)
                    inverse.push_back(it->inverse());
                return {inverse};
            }
        },
        payload);
}
QString ProjectCommand::defaultActionName() const {
    return std::visit(
        [](const auto &command) -> QString {
            using Type = std::decay_t<decltype(command)>;
            if constexpr (std::is_same_v<Type, DomainReplacement<ZoomClip>>)
                return "调整缩放";
            else if constexpr (replacement<Type>)
                return "调整" + domainName<std::decay_t<decltype(command.before)>>().toString();
            else if constexpr (std::is_same_v<Type, InsertZoomCommand>)
                return "添加缩放";
            else if constexpr (std::is_same_v<Type, RemoveZoomCommand>)
                return "删除缩放";
            else
                return "批量调整";
        },
        payload);
}
std::optional<ProjectCommand>
ProjectCommand::batching(const QVector<std::optional<ProjectCommand>> &commands) {
    QVector<ProjectCommand> flattened;
    const auto flatten = [&](const auto &self, const ProjectCommand &command) -> void {
        if (const auto children = std::get_if<QVector<ProjectCommand>>(&command.payload)) {
            for (const auto &child : *children)
                self(self, child);
        } else
            flattened.push_back(command);
    };
    for (const auto &command : commands)
        if (command)
            flatten(flatten, *command);
    if (flattened.isEmpty())
        return std::nullopt;
    if (flattened.size() == 1)
        return flattened.first();
    return ProjectCommand{flattened};
}
ProjectCommand ProjectCommand::insertingZoom(const RecorderProject &project, const ZoomClip &clip) {
    if (std::any_of(project.timeline.zoomClips.cbegin(), project.timeline.zoomClips.cend(),
                    [&](const auto &existing) { return existing.id == clip.id; }))
        throw ProjectCommandError(ProjectCommandErrorKind::duplicateZoom, clip.id);
    return {InsertZoomCommand{clip}};
}
void removeZoomClipsFromTimeline(ProjectTimeline &timeline, const QSet<QString> &ids,
                                 double defaultReturn) {
    if (ids.isEmpty())
        return;
    auto ordered = timeline.zoomClips;
    sortZoom(ordered);
    QSet<QString> predecessors;
    for (qsizetype i = 0; i + 1 < ordered.size(); ++i) {
        if (ids.contains(ordered[i + 1].id))
            predecessors.insert(ordered[i].id);
    }
    QVector<ZoomClip> remaining;
    remaining.reserve(ordered.size());
    for (const auto &clip : ordered) {
        if (!ids.contains(clip.id))
            remaining.push_back(clip);
    }
    for (qsizetype i = 0; i < remaining.size(); ++i) {
        if (!predecessors.contains(remaining[i].id))
            continue;
        auto clip = remaining[i];
        const double gap = (i + 1 < remaining.size())
                               ? (remaining[i + 1].startTime - clip.endTime)
                               : std::numeric_limits<double>::infinity();
        if (!(gap > zoomAdjacencyTolerance))
            continue;
        const double requested = clip.requestedExitDuration(defaultReturn);
        const double fitted = std::min(requested, gap);
        if (std::abs(fitted - clip.exitDuration) <= 1e-6)
            continue;
        clip.preserveTransitionIntent(defaultReturn);
        if (fitted > clip.exitDuration)
            clip.exitProgressOffset = 0;
        clip.exitDuration = fitted;
        remaining[i] = clip;
    }
    timeline.zoomClips = std::move(remaining);
}
ProjectCommand ProjectCommand::removingZoom(const RecorderProject &project, const QString &id) {
    const auto it = std::find_if(project.timeline.zoomClips.cbegin(),
                                 project.timeline.zoomClips.cend(),
                                 [&](const auto &c) { return c.id == id; });
    if (it == project.timeline.zoomClips.cend())
        throw ProjectCommandError(ProjectCommandErrorKind::missingZoom, id);
    auto timeline = project.timeline;
    removeZoomClipsFromTimeline(timeline, {id}, project.motion.defaultZoomTransitionDuration);
    return replacing(project.timeline, timeline).value_or(ProjectCommand{RemoveZoomCommand{*it}});
}
std::optional<ProjectCommand> ProjectCommand::replacingZoom(const RecorderProject &project,
                                                            const QString &id,
                                                            const ZoomClip &clip) {
    if (clip.id != id)
        throw ProjectCommandError(ProjectCommandErrorKind::mismatchedZoom, id);
    return replacing(project.timeline.zoomClips[zoomIndex(project, id)], clip);
}
void applyProjectCommand(const ProjectCommand &command, RecorderProject &project) {
    std::visit(
        [&](const auto &payload) {
            using Type = std::decay_t<decltype(payload)>;
            if constexpr (std::is_same_v<Type, QVector<ProjectCommand>>) {
                auto candidate = project;
                for (const auto &child : payload)
                    applyProjectCommand(child, candidate);
                validateCommandProject(candidate, "项目");
                project = candidate;
            } else if constexpr (std::is_same_v<Type, InsertZoomCommand>) {
                ProjectTimeline isolated;
                isolated.zoomClips = {payload.clip};
                validateCommandTimeline(isolated);
                (void)ProjectCommand::insertingZoom(project, payload.clip);
                auto timeline = project.timeline;
                timeline.zoomClips.push_back(payload.clip);
                validateCommandTimeline(timeline);
                sortZoom(timeline.zoomClips);
                project.timeline = timeline;
            } else if constexpr (std::is_same_v<Type, RemoveZoomCommand>) {
                const auto index = zoomIndex(project, payload.clip.id);
                if (!(project.timeline.zoomClips[index] == payload.clip))
                    throw ProjectCommandError(ProjectCommandErrorKind::staleState, "缩放片段");
                auto timeline = project.timeline;
                timeline.zoomClips.removeAt(index);
                validateCommandTimeline(timeline);
                project.timeline = timeline;
            } else if constexpr (std::is_same_v<Type, DomainReplacement<ZoomClip>>) {
                if (payload.before.id != payload.after.id)
                    throw ProjectCommandError(ProjectCommandErrorKind::mismatchedZoom,
                                              payload.before.id);
                ProjectTimeline isolated;
                isolated.zoomClips = {payload.after};
                validateCommandTimeline(isolated);
                const auto index = zoomIndex(project, payload.before.id);
                if (!(project.timeline.zoomClips[index] == payload.before))
                    throw ProjectCommandError(ProjectCommandErrorKind::staleState, "缩放片段");
                auto timeline = project.timeline;
                timeline.zoomClips[index] = payload.after;
                validateCommandTimeline(timeline);
                sortZoom(timeline.zoomClips);
                project.timeline = timeline;
            } else
                applyReplacement(payload, project);
        },
        command.payload);
}
} // namespace dogsc
