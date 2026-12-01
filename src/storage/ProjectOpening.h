// DogSCApp/ProjectOpening.swift and LegacyMotionDefaultsUpgrade in AppModel.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "ProjectStore.h"
namespace dogsc {
MotionStyle upgradedLegacyMotionDefaults(MotionStyle);
class ProjectOpenCancelled : public std::runtime_error {
  public:
    ProjectOpenCancelled() : std::runtime_error("项目打开已取消。") {}
};
// Constructed entirely on a worker before the workspace publishes any field.
struct ProjectOpenSnapshot {
    QString normalizedPath;
    RecordingSession session;
    RecorderProject project;
    QString recordingPath, cameraRecordingPath, microphoneRecordingPath;
    QVector<PointerEvent> pointerEvents;
    bool wasInterrupted = false, isSaved = true;
    QStringList warnings;
    static ProjectOpenSnapshot load(
        const QString &path, const QString &workingProjectsFolder,
        const std::function<bool()> &cancelled = [] { return false; });
};

// Ports DogSCApp/ProjectCatalogSnapshot.swift: immutable catalog of recent
// saved projects and recoverable working projects loaded off the GUI thread.
struct ProjectCatalogEntry {
    QString path;
    QString title;
    QDateTime modifiedAt;
    bool recoverable = false;
    bool operator==(const ProjectCatalogEntry &) const = default;
};

struct ProjectCatalogSnapshot {
    QVector<ProjectCatalogEntry> recent;
    QVector<ProjectCatalogEntry> recoverable;
    bool operator==(const ProjectCatalogSnapshot &) const = default;

    static ProjectCatalogSnapshot load(const QString &savedFolder, const QString &workingFolder,
                                       int recentLimit = 8);
};
} // namespace dogsc
