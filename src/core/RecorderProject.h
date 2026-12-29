// RecorderCore/ProjectMediaModel.swift and RecordingMarker.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "CaptureConfiguration.h"
#include "MediaTimeline.h"
#include "ProjectTimeline.h"
#include <QDateTime>
namespace dogsc {
constexpr int minimumProjectVersion = 23, currentProjectVersion = 27;
MediaReference decodeMediaReference(const QJsonObject &);
QJsonObject encodeMediaReference(const MediaReference &);
MediaManifest decodeMediaManifest(const QJsonObject &);
QJsonObject encodeMediaManifest(const MediaManifest &);
struct RecordingMarker {
    bool operator==(const RecordingMarker &) const = default;
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    double sourceTime = 0;
    qint64 number = 1;
    QString sourceId;
    QString label;
    double duration = 0.0;
    QString kind; // empty or "point" | "note" | "done"

    bool isRange() const {
        return std::isfinite(duration) && duration > 1e-4;
    }
    double sourceEndTime() const {
        return sourceTime + std::max(0.0, std::isfinite(duration) ? duration : 0.0);
    }
    QString resolvedKind() const {
        return kind.isEmpty() ? QStringLiteral("point") : kind;
    }
};
struct RecordingSource {
    bool operator==(const RecordingSource &) const = default;
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    QString title = "导入录屏";
    CaptureConfiguration capture;
    MediaManifest media;
    NormalizedCrop crop;
    int colorIndex = 0;
    double duration = 0;
    static RecordingSource decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct ResolvedProjectScene;
struct RecorderProject {
    bool operator==(const RecorderProject &) const = default;
    int version = currentProjectVersion;
    QString title = "未命名录制";
    QDateTime createdAt = QDateTime::currentDateTimeUtc();
    CaptureConfiguration capture;
    CanvasStyle canvas;
    CameraStyle camera;
    AudioStyle audio;
    MotionStyle motion;
    OpeningSequence openingSequence;
    CursorStyle cursorStyle;
    ExportSettings exportSettings;
    ProjectTimeline timeline;
    std::optional<MediaManifest> media;
    QVector<RecordingSource> additionalSources;
    QVector<RecordingMarker> recordingMarkers;
    const RecordingSource *findAdditionalSource(const QString &sourceId) const;
    ResolvedProjectScene resolvedSceneAt(double outputTime, double fullSourceDuration = 0.0) const;
    // ProjectStore uses ISO 8601 dates in project.json; not Swift's numeric Date default.
    static RecorderProject decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct ResolvedProjectScene {
    RecorderProject project;
    double transitionFadeBlack = 0.0;
};
} // namespace dogsc
