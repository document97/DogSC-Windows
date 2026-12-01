// DogSCApp/EditorSessionContext.swift and EditorMediaSession.swift file identity.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "ProjectWorkspace.h"
namespace dogsc {
struct EditorMediaFileVersion {
    QString standardizedPath;
    std::optional<quint64> fileSystemNumber, fileNumber, fileSize;
    std::optional<QDateTime> modificationDate;
    bool operator==(const EditorMediaFileVersion &) const = default;
    static EditorMediaFileVersion read(const QString &path);
};
struct EditorMediaInput {
    QString path;
    EditorMediaFileVersion version;
    bool operator==(const EditorMediaInput &) const = default;
    static std::optional<EditorMediaInput> fromPath(const QString &);
};
struct EditorSessionMediaInputs {
    std::optional<EditorMediaInput> source, camera, microphone;
    QVector<PointerEvent> pointerEvents;
};
struct EditorProjectIdentity {
    QString packageTitle;
    explicit EditorProjectIdentity(const QString &packagePath = {});
    QString displayTitle(const QString &projectTitle) const;
};
struct EditorWallpaperResolver {
    std::optional<RecordingSession> session;
    QString resolve(const BackgroundSource &) const;
    QString resolve(const QString &relativePath) const;
};
// Immutable media/package dependencies. Authored state remains solely in document.
struct EditorSessionContext {
    QString id;
    quint64 mediaRevision = 0;
    QPointer<ProjectDocument> document;
    QPointer<EditorStore> editor;
    EditorProjectIdentity identity;
    EditorSessionMediaInputs media;
    EditorWallpaperResolver resources;
};
} // namespace dogsc
