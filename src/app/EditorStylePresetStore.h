// DogSCApp/EditorStylePresetStore.swift & SavedLayoutPreset persistence.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "core/RecorderProject.h"
#include <QSettings>
#include <QSize>
#include <QString>
#include <QVector>
#include <memory>
#include <optional>

namespace dogsc {

struct ScenePresetBackgroundAsset {
    QString relativeFilename;
    bool isVideo = false;

    bool operator==(const ScenePresetBackgroundAsset &) const = default;
    QString resolvedPath(const QString &assetsDir) const;
    bool isAvailable(const QString &assetsDir) const;
    std::optional<BackgroundSource> availableSource(const QString &assetsDir) const;

    static std::optional<ScenePresetBackgroundAsset> retain(const QString &sourcePath, bool isVideo,
                                                            const QString &assetsDir);
    QJsonObject encode() const;
    static std::optional<ScenePresetBackgroundAsset> decode(const QJsonObject &obj);
};

struct EditorStylePreset {
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    QString name;
    CanvasStyle canvas;
    CameraStyle camera;
    MotionStyle motion;
    CursorStyle cursor;
    bool includesBackground = true;
    std::optional<int> formatVersion = 2;
    std::optional<QSize> sourceDimensions;
    std::optional<AudioStyle> audio;
    std::optional<OpeningSequence> opening;
    std::optional<ScenePresetBackgroundAsset> backgroundAsset;

    bool operator==(const EditorStylePreset &) const = default;
    bool includesCrop() const {
        return formatVersion.value_or(1) >= 2;
    }

    static EditorStylePreset fromProject(const QString &name, const RecorderProject &project,
                                         std::optional<QSize> sourceDimensions = std::nullopt,
                                         std::optional<double> zoomCreationScale = std::nullopt,
                                         const QString &idOverride = {});

    RecorderProject applying(const RecorderProject &baseline, const QString &assetsDir,
                             std::optional<BackgroundSource> backgroundOverride = std::nullopt) const;

    bool matchesConfiguration(const RecorderProject &project,
                              std::optional<double> zoomCreationScale = std::nullopt) const;

    bool hasAvailableBackground(const QString &assetsDir) const;

    QJsonObject encode() const;
    static std::optional<EditorStylePreset> decode(const QJsonObject &obj);
};

struct SavedCameraLayoutPreset {
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    QString name;
    CameraMotionState cameraTarget;
    ScreenMotionState screenTarget;
    bool operator==(const SavedCameraLayoutPreset &) const = default;
    QJsonObject encode() const;
    static std::optional<SavedCameraLayoutPreset> decode(const QJsonObject &obj);
};

class EditorStylePresetStore {
  public:
    explicit EditorStylePresetStore(QString settingsFilePath = {}, QString assetsDirectory = {});

    QString assetsDirectory() const {
        return m_assetsDir;
    }

    QVector<EditorStylePreset> load() const;
    bool save(const QVector<EditorStylePreset> &presets);

    std::optional<QString> defaultPresetId() const;
    void setDefaultPresetId(const std::optional<QString> &id);

    void rememberLastUsedStyle(const RecorderProject &project);
    RecorderProject applyingLastUsedStyle(const RecorderProject &project) const;

    QVector<SavedCameraLayoutPreset> loadCameraLayoutPresets() const;
    bool saveCameraLayoutPresets(const QVector<SavedCameraLayoutPreset> &presets);

  private:
    std::unique_ptr<QSettings> makeSettings() const;
    QString m_settingsPath;
    QString m_assetsDir;
};

} // namespace dogsc
