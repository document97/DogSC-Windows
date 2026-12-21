// DogSCApp/EditorStore.swift: ProjectCommand and ProjectReducer.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "core/ProjectEditing.h"
#include <QSet>
#include <variant>
namespace dogsc {
template <class Value> struct DomainReplacement {
    Value before, after;
    bool operator==(const DomainReplacement &) const = default;
};
struct InsertZoomCommand {
    ZoomClip clip;
    bool operator==(const InsertZoomCommand &) const = default;
};
struct RemoveZoomCommand {
    ZoomClip clip;
    bool operator==(const RemoveZoomCommand &) const = default;
};
struct ProjectCommand {
    using Payload =
        std::variant<DomainReplacement<CanvasStyle>, DomainReplacement<CameraStyle>,
                     DomainReplacement<AudioStyle>, DomainReplacement<CursorStyle>,
                     DomainReplacement<MotionStyle>, DomainReplacement<OpeningSequence>,
                     DomainReplacement<ExportSettings>, DomainReplacement<ProjectTimeline>,
                     DomainReplacement<RecorderProject>, InsertZoomCommand, RemoveZoomCommand,
                     DomainReplacement<ZoomClip>, QVector<ProjectCommand>>;
    Payload payload;
    bool operator==(const ProjectCommand &) const = default;
    ProjectCommand inverse() const;
    QString defaultActionName() const;
    static std::optional<ProjectCommand> batching(const QVector<std::optional<ProjectCommand>> &);
    static ProjectCommand insertingZoom(const RecorderProject &, const ZoomClip &);
    static ProjectCommand removingZoom(const RecorderProject &, const QString &id);
    static std::optional<ProjectCommand> replacingZoom(const RecorderProject &, const QString &id,
                                                       const ZoomClip &);
    template <class Value>
    static std::optional<ProjectCommand> replacing(const Value &before, const Value &after) {
        if (before == after)
            return std::nullopt;
        return ProjectCommand{DomainReplacement<Value>{before, after}};
    }
};
enum class ProjectCommandErrorKind {
    staleState,
    duplicateZoom,
    missingZoom,
    mismatchedZoom,
    invalidTimeline,
    invalidProjectDomain
};
class ProjectCommandError : public std::invalid_argument {
  public:
    ProjectCommandError(ProjectCommandErrorKind, const QString &domain, const QString &reason = {});
    ProjectCommandErrorKind kind;
    QString domain, reason;
};
void removeZoomClipsFromTimeline(ProjectTimeline &timeline, const QSet<QString> &ids,
                                 double defaultReturn);
void applyProjectCommand(const ProjectCommand &, RecorderProject &);
} // namespace dogsc
