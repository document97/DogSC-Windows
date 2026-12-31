// DogSCApp/EditorStylePresetStore.swift & SavedLayoutPreset persistence.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "EditorStylePresetStore.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QUuid>
#include "storage/ProjectStore.h"
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>

namespace dogsc {
namespace {

constexpr auto kStylePresetsKey = "editor-style-presets-v1";
constexpr auto kLastUsedStyleKey = "editor-last-used-style-v1";
constexpr auto kDefaultPresetIdKey = "editor-scene-preset.default-id";
constexpr auto kCameraLayoutPresetsKey = "editor-camera-layout-presets-v1";

bool backgroundFileExists(const BackgroundSource &source) {
    switch (source.kind) {
    case BackgroundSource::Kind::systemImage:
    case BackgroundSource::Kind::systemVideo:
        return !source.value.isEmpty() && QFileInfo::exists(source.value);
    case BackgroundSource::Kind::projectImage:
    case BackgroundSource::Kind::projectVideo:
        return false;
    case BackgroundSource::Kind::pattern:
    case BackgroundSource::Kind::dynamicFlow:
        return true;
    }
    return false;
}

QString defaultAssetsDir() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return QDir(base).filePath(QStringLiteral("ScenePresetBackgrounds"));
}

} // namespace

QString ScenePresetBackgroundAsset::resolvedPath(const QString &assetsDir) const {
    if (relativeFilename.isEmpty() || assetsDir.isEmpty())
        return {};
    return QDir(assetsDir).filePath(relativeFilename);
}

bool ScenePresetBackgroundAsset::isAvailable(const QString &assetsDir) const {
    const QString path = resolvedPath(assetsDir);
    return !path.isEmpty() && QFileInfo::exists(path);
}

std::optional<BackgroundSource>
ScenePresetBackgroundAsset::availableSource(const QString &assetsDir) const {
    if (!isAvailable(assetsDir))
        return std::nullopt;
    BackgroundSource src;
    src.kind = isVideo ? BackgroundSource::Kind::systemVideo : BackgroundSource::Kind::systemImage;
    src.value = resolvedPath(assetsDir);
    return src;
}

std::optional<ScenePresetBackgroundAsset>
ScenePresetBackgroundAsset::retain(const QString &sourcePath, bool isVideo,
                                   const QString &assetsDir) {
    QFile src(sourcePath);
    if (!src.open(QIODevice::ReadOnly))
        return std::nullopt;
    QCryptographicHash hasher(QCryptographicHash::Sha256);
    if (!hasher.addData(&src))
        return std::nullopt;
    src.close();

    QDir dir(assetsDir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral(".")))
        return std::nullopt;

    const QFileInfo srcInfo(sourcePath);
    const QString ext = srcInfo.suffix().toLower();
    const QString hashHex = QString::fromLatin1(hasher.result().toHex().left(24));
    const QString fileName = ext.isEmpty() ? hashHex : (hashHex + QLatin1Char('.') + ext);
    const QString dstPath = dir.filePath(fileName);
    const QFileInfo dstInfo(dstPath);
    if (!dstInfo.exists() || !dstInfo.isFile() || dstInfo.size() != srcInfo.size()) {
        const QString tempPath = dir.filePath(
            QStringLiteral(".preset-%1.tmp")
                .arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(12)));
        if (!QFile::copy(sourcePath, tempPath) ||
            !ProjectStore::replaceFileAtomically(tempPath, dstPath)) {
            QFile::remove(tempPath);
            return std::nullopt;
        }
    }
    return ScenePresetBackgroundAsset{fileName, isVideo};
}

QJsonObject ScenePresetBackgroundAsset::encode() const {
    return QJsonObject{
        {QStringLiteral("relativeFilename"), relativeFilename},
        {QStringLiteral("isVideo"), isVideo},
    };
}

std::optional<ScenePresetBackgroundAsset>
ScenePresetBackgroundAsset::decode(const QJsonObject &obj) {
    const QString filename = obj.value(QStringLiteral("relativeFilename")).toString();
    if (filename.isEmpty())
        return std::nullopt;
    return ScenePresetBackgroundAsset{filename, obj.value(QStringLiteral("isVideo")).toBool(false)};
}

EditorStylePreset EditorStylePreset::fromProject(const QString &name,
                                                 const RecorderProject &project,
                                                 std::optional<QSize> sourceDimensions,
                                                 std::optional<double> zoomCreationScale,
                                                 const QString &idOverride) {
    EditorStylePreset preset;
    if (!idOverride.isEmpty())
        preset.id = idOverride;
    preset.name = name;
    preset.canvas = project.canvas;
    preset.camera = project.camera;
    preset.motion = project.motion;
    if (!preset.motion.defaultZoomScale.has_value())
        preset.motion.defaultZoomScale = zoomCreationScale;
    preset.cursor = project.cursorStyle;
    preset.audio = project.audio;
    preset.opening = project.openingSequence;
    preset.formatVersion = 2;
    preset.sourceDimensions = sourceDimensions;
    preset.includesBackground =
        project.canvas.backgroundSource.kind != BackgroundSource::Kind::projectImage &&
        project.canvas.backgroundSource.kind != BackgroundSource::Kind::projectVideo;
    return preset;
}

RecorderProject
EditorStylePreset::applying(const RecorderProject &baseline, const QString &assetsDir,
                            std::optional<BackgroundSource> backgroundOverride) const {
    RecorderProject result = baseline;
    CanvasStyle appliedCanvas = canvas;
    if (!includesCrop())
        appliedCanvas.crop = baseline.canvas.crop;
    if (backgroundOverride.has_value()) {
        appliedCanvas.backgroundSource = *backgroundOverride;
    } else if (!includesBackground || backgroundAsset.has_value() ||
               !backgroundFileExists(appliedCanvas.backgroundSource)) {
        if (backgroundAsset && backgroundAsset->isAvailable(assetsDir)) {
            if (auto src = backgroundAsset->availableSource(assetsDir))
                appliedCanvas.backgroundSource = *src;
            else
                appliedCanvas.backgroundSource = baseline.canvas.backgroundSource;
        } else {
            appliedCanvas.backgroundSource = baseline.canvas.backgroundSource;
        }
    }
    result.canvas = appliedCanvas;
    result.camera = camera;
    if (!includesCrop())
        result.camera.isHidden = baseline.camera.isHidden;
    result.motion = motion;
    if (!result.motion.defaultZoomScale.has_value())
        result.motion.defaultZoomScale = baseline.motion.defaultZoomScale;
    result.cursorStyle = cursor;
    if (audio.has_value())
        result.audio = *audio;
    if (opening.has_value())
        result.openingSequence = *opening;
    return result;
}

bool EditorStylePreset::matchesConfiguration(const RecorderProject &project,
                                             std::optional<double> zoomCreationScale) const {
    const auto current = fromProject(name, project, std::nullopt, zoomCreationScale, id);
    return canvas == current.canvas && camera == current.camera && motion == current.motion &&
           cursor == current.cursor && audio == current.audio && opening == current.opening;
}

bool EditorStylePreset::hasAvailableBackground(const QString &assetsDir) const {
    if (backgroundAsset.has_value())
        return backgroundAsset->isAvailable(assetsDir);
    return includesBackground && backgroundFileExists(canvas.backgroundSource);
}

QJsonObject EditorStylePreset::encode() const {
    QJsonObject obj;
    obj.insert(QStringLiteral("id"), id);
    obj.insert(QStringLiteral("name"), name);
    obj.insert(QStringLiteral("canvas"), canvas.encode());
    obj.insert(QStringLiteral("camera"), camera.encode());
    obj.insert(QStringLiteral("motion"), motion.encode());
    obj.insert(QStringLiteral("cursor"), cursor.encode());
    obj.insert(QStringLiteral("includesBackground"), includesBackground);
    if (formatVersion.has_value())
        obj.insert(QStringLiteral("formatVersion"), *formatVersion);
    if (sourceDimensions.has_value()) {
        obj.insert(QStringLiteral("sourceDimensions"),
                   QJsonObject{{QStringLiteral("width"), sourceDimensions->width()},
                               {QStringLiteral("height"), sourceDimensions->height()}});
    }
    if (audio.has_value())
        obj.insert(QStringLiteral("audio"), audio->encode());
    if (opening.has_value())
        obj.insert(QStringLiteral("opening"), opening->encode());
    if (backgroundAsset.has_value())
        obj.insert(QStringLiteral("backgroundAsset"), backgroundAsset->encode());
    return obj;
}

std::optional<EditorStylePreset> EditorStylePreset::decode(const QJsonObject &obj) {
    try {
        const QString id = obj.value(QStringLiteral("id")).toString();
        const QString name = obj.value(QStringLiteral("name")).toString();
        if (id.isEmpty() || name.isEmpty())
            return std::nullopt;
        EditorStylePreset preset;
        preset.id = id;
        preset.name = name;
        preset.canvas = CanvasStyle::decode(obj.value(QStringLiteral("canvas")).toObject());
        preset.camera = CameraStyle::decode(obj.value(QStringLiteral("camera")).toObject());
        preset.motion = MotionStyle::decode(obj.value(QStringLiteral("motion")).toObject());
        preset.cursor = CursorStyle::decode(obj.value(QStringLiteral("cursor")).toObject());
        preset.includesBackground = obj.value(QStringLiteral("includesBackground")).toBool(true);
        if (obj.contains(QStringLiteral("formatVersion")))
            preset.formatVersion = obj.value(QStringLiteral("formatVersion")).toInt(1);
        else
            preset.formatVersion = std::nullopt;
        if (obj.contains(QStringLiteral("sourceDimensions"))) {
            const auto d = obj.value(QStringLiteral("sourceDimensions")).toObject();
            const int w = d.value(QStringLiteral("width")).toInt();
            const int h = d.value(QStringLiteral("height")).toInt();
            if (w > 0 && h > 0)
                preset.sourceDimensions = QSize(w, h);
        }
        if (obj.contains(QStringLiteral("audio")))
            preset.audio = AudioStyle::decode(obj.value(QStringLiteral("audio")).toObject());
        if (obj.contains(QStringLiteral("opening")))
            preset.opening = OpeningSequence::decode(obj.value(QStringLiteral("opening")).toObject());
        if (obj.contains(QStringLiteral("backgroundAsset")))
            preset.backgroundAsset = ScenePresetBackgroundAsset::decode(
                obj.value(QStringLiteral("backgroundAsset")).toObject());
        return preset;
    } catch (...) {
        return std::nullopt;
    }
}

QJsonObject SavedCameraLayoutPreset::encode() const {
    return QJsonObject{
        {QStringLiteral("id"), id},
        {QStringLiteral("name"), name},
        {QStringLiteral("cameraTarget"), cameraTarget.encode()},
        {QStringLiteral("screenTarget"), screenTarget.encode()},
    };
}

std::optional<SavedCameraLayoutPreset> SavedCameraLayoutPreset::decode(const QJsonObject &obj) {
    const QString name = obj.value(QStringLiteral("name")).toString();
    if (name.isEmpty())
        return std::nullopt;
    SavedCameraLayoutPreset preset;
    const QString id = obj.value(QStringLiteral("id")).toString();
    if (!id.isEmpty())
        preset.id = id;
    preset.name = name;
    preset.cameraTarget = CameraMotionState::decode(obj.value(QStringLiteral("cameraTarget")).toObject());
    preset.screenTarget = ScreenMotionState::decode(obj.value(QStringLiteral("screenTarget")).toObject());
    return preset;
}

EditorStylePresetStore::EditorStylePresetStore(QString settingsFilePath, QString assetsDirectory)
    : m_settingsPath(std::move(settingsFilePath)),
      m_assetsDir(assetsDirectory.isEmpty() ? defaultAssetsDir() : std::move(assetsDirectory)) {}

std::unique_ptr<QSettings> EditorStylePresetStore::makeSettings() const {
    if (!m_settingsPath.isEmpty())
        return std::make_unique<QSettings>(m_settingsPath, QSettings::IniFormat);
    return std::make_unique<QSettings>(QStringLiteral("cn.laogou.dogsc"), QStringLiteral("DogSC"));
}

QVector<EditorStylePreset> EditorStylePresetStore::load() const {
    auto s = makeSettings();
    const QByteArray raw = s->value(QLatin1String(kStylePresetsKey)).toByteArray();
    if (raw.isEmpty())
        return {};
    const auto doc = QJsonDocument::fromJson(raw);
    if (!doc.isArray())
        return {};
    QVector<EditorStylePreset> out;
    for (const auto &item : doc.array()) {
        if (auto preset = EditorStylePreset::decode(item.toObject()))
            out.append(std::move(*preset));
    }
    return out;
}

bool EditorStylePresetStore::save(const QVector<EditorStylePreset> &presets) {
    QJsonArray arr;
    for (const auto &p : presets)
        arr.append(p.encode());
    auto s = makeSettings();
    s->setValue(QLatin1String(kStylePresetsKey),
                QJsonDocument(arr).toJson(QJsonDocument::Compact));
    s->sync();
    return s->status() == QSettings::NoError;
}

std::optional<QString> EditorStylePresetStore::defaultPresetId() const {
    auto s = makeSettings();
    const QString v = s->value(QLatin1String(kDefaultPresetIdKey)).toString();
    return v.isEmpty() ? std::nullopt : std::optional<QString>(v);
}

void EditorStylePresetStore::setDefaultPresetId(const std::optional<QString> &id) {
    auto s = makeSettings();
    if (id.has_value() && !id->isEmpty())
        s->setValue(QLatin1String(kDefaultPresetIdKey), *id);
    else
        s->remove(QLatin1String(kDefaultPresetIdKey));
    s->sync();
}

void EditorStylePresetStore::rememberLastUsedStyle(const RecorderProject &project) {
    auto snapshot = EditorStylePreset::fromProject(QStringLiteral("上次使用"), project);
    snapshot.formatVersion = 1;
    auto s = makeSettings();
    s->setValue(QLatin1String(kLastUsedStyleKey),
                QJsonDocument(snapshot.encode()).toJson(QJsonDocument::Compact));
    s->sync();
}

RecorderProject EditorStylePresetStore::applyingLastUsedStyle(const RecorderProject &project) const {
    if (const auto defId = defaultPresetId()) {
        for (const auto &preset : load()) {
            if (preset.id == *defId) {
                return preset.applying(project, m_assetsDir,
                                       preset.backgroundAsset
                                           ? preset.backgroundAsset->availableSource(m_assetsDir)
                                           : std::nullopt);
            }
        }
    }
    auto s = makeSettings();
    const QByteArray raw = s->value(QLatin1String(kLastUsedStyleKey)).toByteArray();
    if (raw.isEmpty())
        return project;
    const auto doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject())
        return project;
    if (auto snapshot = EditorStylePreset::decode(doc.object()))
        return snapshot->applying(project, m_assetsDir);
    return project;
}

QVector<SavedCameraLayoutPreset> EditorStylePresetStore::loadCameraLayoutPresets() const {
    auto s = makeSettings();
    const QByteArray raw = s->value(QLatin1String(kCameraLayoutPresetsKey)).toByteArray();
    if (raw.isEmpty())
        return {};
    const auto doc = QJsonDocument::fromJson(raw);
    if (!doc.isArray())
        return {};
    QVector<SavedCameraLayoutPreset> out;
    for (const auto &item : doc.array()) {
        if (auto p = SavedCameraLayoutPreset::decode(item.toObject()))
            out.append(std::move(*p));
    }
    return out;
}

bool EditorStylePresetStore::saveCameraLayoutPresets(
    const QVector<SavedCameraLayoutPreset> &presets) {
    QJsonArray arr;
    for (const auto &p : presets)
        arr.append(p.encode());
    auto s = makeSettings();
    s->setValue(QLatin1String(kCameraLayoutPresetsKey),
                QJsonDocument(arr).toJson(QJsonDocument::Compact));
    s->sync();
    return s->status() == QSettings::NoError;
}

} // namespace dogsc
