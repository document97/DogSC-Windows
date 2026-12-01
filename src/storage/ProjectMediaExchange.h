// Ports DogSCApp/ProjectMediaExchange.swift (SRC-001 source export & SRC-003 camera replacement).
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "storage/ProjectStore.h"
#include <QString>
#include <functional>
#include <optional>
#include <stdexcept>

namespace dogsc {

struct ProjectSourceMediaFiles {
    QString screen;
    QString camera;
    QString microphone;
};

struct ImportedCameraMedia {
    QString folderPath;
    QString cameraRelativePath;
    QString cameraPath;
};

class ProjectMediaExchangeError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

namespace ProjectMediaExchange {

QString sanitizedFilename(const QString &value);
QString uniqueExportFolder(const QString &parentFolder, const QString &baseName);

// SRC-001: Copy raw screen / camera / microphone source files into
// <parentFolder>/<sanitizedTitle>-源文件 (or -2, -3...) without re-encoding.
// Returns the created folder path. Cleans up partial directory on failure.
QString exportSources(const ProjectSourceMediaFiles &sources, const QString &projectTitle,
                      const QString &parentFolder);

// SRC-003: Validate that a replacement camera file exists and contains a usable
// video track (duration > 0.01s). Uses `probeVideoDuration` when provided.
double inspectCameraReplacement(
    const QString &cameraPath,
    const std::function<std::optional<double>(const QString &)> &probeVideoDuration = {});

// SRC-003: Copy an externally conformed camera file into
// <package>/media/camera-replacement-<uuid>/camera.<ext>.
ImportedCameraMedia importCameraReplacement(const QString &cameraPath,
                                            const RecordingSession &session);

// Import a standalone external video file (MP4/MOV/M4V/MKV/WebM/AVI) as a new
// .dogsc project package inside `savedFolder`. Returns the new package path.
QString importVideoAsProject(
    const QString &videoPath, const QString &savedFolder,
    const std::function<std::optional<double>(const QString &)> &probeVideoDuration = {});

struct ProbedLibraryMedia {
    double duration = 0;
    int width = 0;
    int height = 0;
    bool hasVideo = false;
    bool hasAudio = false;
};

// Import an existing .dogsc / .dogscproject package as an additional RecordingSource
// inside `targetPackagePath/media/sources/<newSourceId>/...`.
RecordingSource importRecordingProjectIntoPackage(
    const QString &targetPackagePath, const QString &sourceProjectPath, int nextColorIndex,
    const std::function<std::optional<double>(const QString &)> &probeVideoDuration = {});

// Import an external video/audio/image file into `targetPackagePath/media/library/<id>.<ext>`.
ProjectMediaAsset importMediaAssetIntoPackage(
    const QString &targetPackagePath, const QString &filePath,
    const std::function<ProbedLibraryMedia(const QString &)> &probeMedia = {});

// Resolve a package-relative or absolute path inside a project package.
QString resolvePackageMediaPath(const QString &packagePath, const QString &path);

} // namespace ProjectMediaExchange
} // namespace dogsc
