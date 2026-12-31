#include "AppPreferences.h"
#include "TimelinePresentation.h"
#include "core/JsonContract.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>
#include <QUuid>
#include <cmath>
namespace dogsc {
namespace {
const QString stickerKey = "editor.sticker.last-used-creation-defaults.v1";
const QString scaleKey = "editor.zoom.last-used-creation-scale.v1";
const QString screenKey = "editor.screenMotionCreationStyle";
const QString exportKey = "cn.laogou.dogsc.export-directory";
const QStringList stickerFields{"animation",
                                "animationCurve",
                                "exitAnimation",
                                "enterDuration",
                                "exitDuration",
                                "backdropBlur",
                                "backdropBlurIncludesCamera",
                                "hidesScreen",
                                "hidesCamera"};
double normalized(double v, double fallback, double maximum) {
    return std::clamp(std::isfinite(v) ? v : fallback, 0.0, maximum);
}
void normalize(StickerClip &c) {
    c.enterDuration = normalized(c.enterDuration, .7, 2);
    c.exitDuration = normalized(c.exitDuration, .22, 2);
    c.backdropBlur = normalized(c.backdropBlur, 20, 60);
}
QJsonObject intent(StickerClip c) {
    normalize(c);
    const auto full = c.encode();
    QJsonObject result{{"version", 1}};
    for (const auto &key : stickerFields)
        if (full.contains(key))
            result[key] = full[key];
    return result;
}
bool screenStyleValid(const QJsonObject &style) {
    try {
        RecorderProject isolated;
        isolated.motion.defaultScreenMotion = style;
        validateProject(isolated);
        return true;
    } catch (const std::exception &) {
        return false;
    }
}
} // namespace
AppPreferences::AppPreferences(QSettings *settings, QObject *parent)
    : QObject(parent), m_settings(settings) {
    if (!settings || settings->thread() != thread())
        throw std::invalid_argument("偏好设置需要同线程的持久化存储。");
}
QVariant AppPreferences::value(const QString &key, const QVariant &fallback) const {
    if (!m_settings || QThread::currentThread() != thread())
        throw std::logic_error("偏好设置存储不可用或调用线程无效。");
    return m_settings->value(key, fallback);
}
void AppPreferences::setValue(const QString &key, const QVariant &v) {
    if (value(key) == v)
        return;
    m_settings->setValue(key, v);
    emit changed(key);
}
AppAppearancePreference AppPreferences::appearance() const {
    // v0.1.7: an unset or unknown value is dark; "system" stays explicit.
    const auto raw = value("app.appearance").toString();
    return raw == "light"    ? AppAppearancePreference::light
           : raw == "system" ? AppAppearancePreference::system
                             : AppAppearancePreference::dark;
}
AppLanguagePreference appLanguagePreference(const std::optional<QStringList> &preferred) {
    if (!preferred || preferred->isEmpty())
        return AppLanguagePreference::system;
    const QString language = preferred->first().toLower();
    if (language == "en" || language.startsWith("en-"))
        return AppLanguagePreference::english;
    if (language == "zh-hans" || language.startsWith("zh-hans-") || language == "zh-cn" ||
        language == "zh-sg")
        return AppLanguagePreference::simplifiedChinese;
    return AppLanguagePreference::system;
}
std::optional<QStringList> preferredLanguages(AppLanguagePreference preference) {
    switch (preference) {
    case AppLanguagePreference::simplifiedChinese: return QStringList{"zh-Hans"};
    case AppLanguagePreference::english: return QStringList{"en"};
    case AppLanguagePreference::system: break;
    }
    return std::nullopt;
}
std::optional<QStringList> AppPreferences::applicationLanguageOverride() const {
    // Same key the original keeps in its own defaults domain ("AppleLanguages").
    const auto stored = value("AppleLanguages");
    if (!stored.isValid())
        return std::nullopt;
    return stored.toStringList();
}
AppLanguagePreference AppPreferences::languagePreference() const {
    return appLanguagePreference(applicationLanguageOverride());
}
void AppPreferences::setLanguagePreference(AppLanguagePreference preference) {
    if (const auto languages = preferredLanguages(preference)) {
        setValue("AppleLanguages", *languages);
    } else if (m_settings->contains("AppleLanguages")) {
        m_settings->remove("AppleLanguages");
        emit changed("AppleLanguages");
    }
}
bool AppPreferences::exportCompletionSoundEnabled() const {
    return value("cn.laogou.dogsc.export-completion-sound-enabled", true).toBool();
}
bool AppPreferences::singleInstanceEnabled() const {
    return value("app.single-instance.enabled", true).toBool();
}
QString AppPreferences::aiApiBaseUrl() const {
    const QString stored = value("ai.api.base-url", "https://api.openai.com/v1").toString().trimmed();
    return stored.isEmpty() ? QStringLiteral("https://api.openai.com/v1") : stored;
}
void AppPreferences::setAiApiBaseUrl(const QString &url) {
    setValue("ai.api.base-url", url.trimmed());
}
QString AppPreferences::aiApiKey() const {
    return value("ai.api.key", "").toString().trimmed();
}
void AppPreferences::setAiApiKey(const QString &key) {
    setValue("ai.api.key", key.trimmed());
}
QString AppPreferences::aiModel() const {
    const QString stored = value("ai.api.model", "gpt-4o-mini").toString().trimmed();
    return stored.isEmpty() ? QStringLiteral("gpt-4o-mini") : stored;
}
void AppPreferences::setAiModel(const QString &model) {
    setValue("ai.api.model", model.trimmed());
}
bool AppPreferences::agentBridgeEnabled() const {
    return value("ai.agent-bridge.enabled", true).toBool();
}
void AppPreferences::setAgentBridgeEnabled(bool enabled) {
    setValue("ai.agent-bridge.enabled", enabled);
}
QString AppPreferences::aiProvider() const {
    const QString raw = value("ai.provider", "builtin").toString().trimmed();
    if (raw == "claude" || raw == "codex" || raw == "antigravity" || raw == "customCli")
        return raw;
    return QStringLiteral("builtin");
}
void AppPreferences::setAiProvider(const QString &provider) {
    const QString p = (provider == "claude" || provider == "codex" || provider == "antigravity" ||
                       provider == "customCli")
                          ? provider
                          : QStringLiteral("builtin");
    setValue("ai.provider", p);
}
QString AppPreferences::aiCustomCliCommand() const {
    return value("ai.custom-cli-command", "").toString().trimmed();
}
void AppPreferences::setAiCustomCliCommand(const QString &cmd) {
    setValue("ai.custom-cli-command", cmd.trimmed());
}
QString AppPreferences::asrBackend() const {
    const QString raw = value("ai.asr.backend", "auto").toString().trimmed();
    if (raw == "whisperApi" || raw == "whisperCli")
        return raw;
    return QStringLiteral("auto");
}
void AppPreferences::setAsrBackend(const QString &backend) {
    const QString b =
        (backend == "whisperApi" || backend == "whisperCli") ? backend : QStringLiteral("auto");
    setValue("ai.asr.backend", b);
}
QString AppPreferences::asrApiUrl() const {
    return value("ai.asr.api-url", "").toString().trimmed();
}
void AppPreferences::setAsrApiUrl(const QString &url) {
    setValue("ai.asr.api-url", url.trimmed());
}
QString AppPreferences::asrModel() const {
    const QString stored = value("ai.asr.model", "whisper-1").toString().trimmed();
    return stored.isEmpty() ? QStringLiteral("whisper-1") : stored;
}
void AppPreferences::setAsrModel(const QString &model) {
    setValue("ai.asr.model", model.trimmed());
}
QString AppPreferences::whisperCliPath() const {
    return value("ai.asr.whisper-cli-path", "").toString().trimmed();
}
void AppPreferences::setWhisperCliPath(const QString &path) {
    setValue("ai.asr.whisper-cli-path", path.trimmed());
}
bool AppPreferences::autoCheckUpdatesEnabled() const {
    return value("app.updates.auto-check", true).toBool();
}
void AppPreferences::setAutoCheckUpdatesEnabled(bool enabled) {
    setValue("app.updates.auto-check", enabled);
}
ExportVideoCodec AppPreferences::defaultExportVideoCodec() const {
    return value("export.default-video-codec", "h264").toString() == "hevc"
               ? ExportVideoCodec::hevc
               : ExportVideoCodec::h264;
}
void AppPreferences::setDefaultExportVideoCodec(ExportVideoCodec codec) {
    setValue("export.default-video-codec",
             codec == ExportVideoCodec::hevc ? QStringLiteral("hevc") : QStringLiteral("h264"));
}
ExportQuality AppPreferences::defaultExportQuality() const {
    const auto raw = value("export.default-quality", "high").toString();
    return raw == "compact"   ? ExportQuality::compact
           : raw == "maximum" ? ExportQuality::maximum
                              : ExportQuality::high;
}
void AppPreferences::setDefaultExportQuality(ExportQuality quality) {
    setValue("export.default-quality",
             quality == ExportQuality::compact   ? QStringLiteral("compact")
             : quality == ExportQuality::maximum ? QStringLiteral("maximum")
                                                 : QStringLiteral("high"));
}
bool AppPreferences::exportCacheEnabled() const {
    return value("export.cache.enabled", true).toBool();
}
void AppPreferences::setExportCacheEnabled(bool enabled) {
    setValue("export.cache.enabled", enabled);
}
int AppPreferences::exportCacheLimitMB() const {
    return std::clamp(value("export.cache.limit-mb", 2048).toInt(), 256, 32768);
}
void AppPreferences::setExportCacheLimitMB(int limitMB) {
    setValue("export.cache.limit-mb", std::clamp(limitMB, 256, 32768));
}
bool AppPreferences::recordingCountdownEnabled() const {
    return value("recorder.countdown.enabled", false).toBool();
}
void AppPreferences::setRecordingCountdownEnabled(bool enabled) {
    setValue("recorder.countdown.enabled", enabled);
}
bool AppPreferences::floatingCameraPreviewEnabled() const {
    return value("recorder.camera-preview.enabled", true).toBool();
}
void AppPreferences::setFloatingCameraPreviewEnabled(bool enabled) {
    setValue("recorder.camera-preview.enabled", enabled);
}
bool AppPreferences::defaultHidesDesktopFiles() const {
    return value("recording.hides-desktop-files", false).toBool();
}
void AppPreferences::setDefaultHidesDesktopFiles(bool enabled) {
    setValue("recording.hides-desktop-files", enabled);
}
bool AppPreferences::defaultHidesDock() const {
    return value("recording.hides-dock", false).toBool();
}
void AppPreferences::setDefaultHidesDock(bool enabled) {
    setValue("recording.hides-dock", enabled);
}
bool AppPreferences::windowCaptureCompactHevc() const {
    return value("recorder.window-compact-hevc", false).toBool();
}
void AppPreferences::setWindowCaptureCompactHevc(bool enabled) {
    setValue("recorder.window-compact-hevc", enabled);
}
bool AppPreferences::recordsKeyboardHints() const {
    return value("recording.records-keyboard-hints", false).toBool();
}
void AppPreferences::setRecordsKeyboardHints(bool enabled) {
    setValue("recording.records-keyboard-hints", enabled);
}
bool AppPreferences::timelineHoverPreviewEnabled() const {
    return value("editor.timeline.hover-preview-enabled", false).toBool();
}
RecordingCameraPreviewShape AppPreferences::cameraPreviewShape() const {
    const auto raw = value("recording.cameraPreviewShape").toString();
    return raw == "roundedSquare"  ? RecordingCameraPreviewShape::roundedSquare
           : raw == "sourceAspect" ? RecordingCameraPreviewShape::sourceAspect
                                   : RecordingCameraPreviewShape::circle;
}
EditorPreviewResolutionMode AppPreferences::previewResolutionMode() const {
    return value("editor.previewResolutionMode", "full").toString() == "low"
               ? EditorPreviewResolutionMode::low
               : EditorPreviewResolutionMode::full;
}
bool AppPreferences::defaultSystemAudioEnabled() const {
    return value("capture.system-audio.enabled", true).toBool();
}
bool AppPreferences::defaultMicrophoneEnabled() const {
    return value("capture.microphone.enabled", false).toBool();
}
SystemAudioScope AppPreferences::defaultSystemAudioScope() const {
    return value("capture.system-audio.scope").toString() == "所选窗口 App"
               ? SystemAudioScope::selectedApplication
               : SystemAudioScope::all;
}
namespace {
QString ensureWritableDirectory(const QString &rawPath, const QString &label) {
    const QString trimmed = rawPath.trimmed();
    if (trimmed.isEmpty())
        throw std::runtime_error((label + "路径不能为空").toStdString());
    const QString folder = QDir::cleanPath(QFileInfo(trimmed).absoluteFilePath());
    const QFileInfo fi(folder);
    if (fi.exists() && !fi.isDir())
        throw std::runtime_error((label + "路径已被文件占用：" + folder).toStdString());
    if (!fi.exists() && !QDir().mkpath(folder))
        throw std::runtime_error(("无法创建" + label + "：" + folder).toStdString());
    const QString probe = QDir(folder).filePath(
        QStringLiteral(".dogsc-write-probe-%1.tmp")
            .arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(8)));
    QFile f(probe);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        throw std::runtime_error((label + "不可写：" + folder).toStdString());
    }
    f.close();
    QFile::remove(probe);
    return folder;
}
} // namespace
QString AppPreferences::savedProjectsFolder() const {
    const auto stored = value("cn.laogou.dogsc.projects-folder").toString();
    if (!stored.isEmpty() && QFileInfo(stored).isDir())
        return stored;
    auto movies = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    if (movies.isEmpty())
        movies = QDir::tempPath();
    return QDir(movies).filePath("DogSC/项目");
}
void AppPreferences::setSavedProjectsFolder(const QString &path) {
    const auto folder = ensureWritableDirectory(path, QStringLiteral("项目目录"));
    setValue("cn.laogou.dogsc.projects-folder", folder);
}
QString AppPreferences::workingProjectsFolder() {
    auto support = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (support.isEmpty())
        support = QDir(QDir::tempPath()).filePath("DogSC");
    return QDir(support).filePath("未保存项目");
}
QString AppPreferences::exportDirectory() const {
    const auto stored = value(exportKey).toString();
    if (!stored.isEmpty() && QFileInfo(stored).isDir())
        return stored;
    auto movies = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    if (movies.isEmpty())
        movies = QDir::tempPath();
    return QDir(movies).filePath("DogSC/导出");
}
void AppPreferences::rememberExportDirectory(const QString &path) {
    if (path.trimmed().isEmpty())
        return;
    setValue(exportKey, QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
}
void AppPreferences::setExportDirectory(const QString &path) {
    const auto folder = ensureWritableDirectory(path, QStringLiteral("导出目录"));
    rememberExportDirectory(folder);
}
QString AppPreferences::projectPresentationIdentity(const RecorderProject &p) {
    // Swift Date's reference epoch is 2001-01-01, not Unix's 1970-01-01.
    const double seconds = static_cast<double>(p.createdAt.toMSecsSinceEpoch()) / 1000 - 978307200;
    return QString::number(static_cast<qint64>(std::floor(seconds)));
}
qint64 AppPreferences::timelineTrackVisibility(const RecorderProject &p) {
    const QString stable = "editor.timeline.visible-tracks.v2." + projectPresentationIdentity(p);
    if (value(stable).isValid())
        return value(stable).toLongLong();
    const QString prefix = "editor.timeline.visible-tracks.";
    const auto second = projectPresentationIdentity(p).toLongLong();
    std::optional<QPair<QString, qint64>> latest;
    const QRegularExpression integer("^[+-]?[0-9]+$");
    for (const auto &key : m_settings->allKeys()) {
        if (!key.startsWith(prefix))
            continue;
        const auto suffix = key.mid(prefix.size());
        bool ok = false;
        const auto milliseconds = suffix.toLongLong(&ok);
        if (ok && integer.match(suffix).hasMatch() && milliseconds / 1000 == second &&
            (!latest || milliseconds > latest->second))
            latest = QPair{key, milliseconds};
    }
    if (latest) {
        const auto visibility = value(latest->first).toLongLong();
        setValue(stable, visibility);
        return visibility;
    }
    return zoomVisible;
}
void AppPreferences::rememberTimelineTrackVisibility(qint64 visibility, const RecorderProject &p) {
    setValue("editor.timeline.visible-tracks.v2." + projectPresentationIdentity(p), visibility);
}
double AppPreferences::timelineZoom(const RecorderProject &p) const {
    return clampedTimelineZoom(
        value("editor.timeline.zoom.v1." + projectPresentationIdentity(p), 1).toDouble());
}
void AppPreferences::rememberTimelineZoom(double zoom, const RecorderProject &p) {
    setValue("editor.timeline.zoom.v1." + projectPresentationIdentity(p),
             clampedTimelineZoom(zoom));
}
double AppPreferences::rememberedZoomCreationScale() const {
    const double stored = value(scaleKey, 1.6).toDouble();
    return std::clamp(std::isfinite(stored) ? stored : 1.6, 1.0, 6.0);
}
void AppPreferences::rememberZoomCreationScale(double scale) {
    if (std::isfinite(scale))
        setValue(scaleKey, std::clamp(scale, 1.0, 6.0));
}
std::optional<QJsonObject> AppPreferences::rememberedScreenMotionCreationStyle() const {
    const auto document = QJsonDocument::fromJson(value(screenKey).toByteArray());
    if (document.isObject() && screenStyleValid(document.object()))
        return document.object();
    return {};
}
void AppPreferences::rememberScreenMotionCreationStyle(const QJsonObject &style) {
    if (screenStyleValid(style))
        setValue(screenKey, QJsonDocument(style).toJson(QJsonDocument::Compact));
}
std::optional<FocusEffect> AppPreferences::rememberedShotFocusEffect() const {
    const auto raw = value(QStringLiteral("editor.shot-optics.focus-effect.v1")).toByteArray();
    if (raw.isEmpty())
        return std::nullopt;
    const auto doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject())
        return std::nullopt;
    try {
        auto eff = FocusEffect::decode(doc.object());
        if (eff.isValid())
            return eff;
    } catch (const std::exception &) {
    }
    return std::nullopt;
}
void AppPreferences::rememberShotFocusEffect(const std::optional<FocusEffect> &effect) {
    const QString key = QStringLiteral("editor.shot-optics.focus-effect.v1");
    if (!effect || !effect->isValid()) {
        if (m_settings) {
            m_settings->remove(key);
            emit changed(key);
        }
        return;
    }
    setValue(key, QJsonDocument(effect->encode()).toJson(QJsonDocument::Compact));
}
std::optional<double> AppPreferences::rememberedShotVignette() const {
    const QVariant v = value(QStringLiteral("editor.shot-optics.vignette.v1"));
    if (!v.isValid())
        return std::nullopt;
    const double d = v.toDouble();
    if (!std::isfinite(d) || d <= 0.0)
        return std::nullopt;
    return std::clamp(d, 0.0, 1.0);
}
void AppPreferences::rememberShotVignette(std::optional<double> vignette) {
    const QString key = QStringLiteral("editor.shot-optics.vignette.v1");
    if (!vignette || !std::isfinite(*vignette) || *vignette <= 0.0) {
        if (m_settings) {
            m_settings->remove(key);
            emit changed(key);
        }
        return;
    }
    setValue(key, std::clamp(*vignette, 0.0, 1.0));
}
QVariantMap AppPreferences::customShortcuts() const {
    const auto raw = value(QStringLiteral("shortcuts.custom.v1")).toByteArray();
    if (raw.isEmpty())
        return {};
    const auto doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject())
        return {};
    return doc.object().toVariantMap();
}
QString AppPreferences::customShortcut(const QString &actionId, const QString &fallback) const {
    const auto map = customShortcuts();
    const QString custom = map.value(actionId).toString().trimmed();
    return custom.isEmpty() ? fallback : custom;
}
void AppPreferences::setCustomShortcut(const QString &actionId, const QString &keySequence) {
    const QString id = actionId.trimmed();
    if (id.isEmpty())
        return;
    QVariantMap map = customShortcuts();
    const QString seq = keySequence.trimmed();
    if (seq.isEmpty()) {
        map.remove(id);
    } else {
        map.insert(id, seq);
    }
    setValue(QStringLiteral("shortcuts.custom.v1"),
             QJsonDocument(QJsonObject::fromVariantMap(map)).toJson(QJsonDocument::Compact));
}
void AppPreferences::resetCustomShortcut(const QString &actionId) {
    setCustomShortcut(actionId, {});
}
void AppPreferences::resetAllCustomShortcuts() {
    const QString key = QStringLiteral("shortcuts.custom.v1");
    if (m_settings) {
        m_settings->remove(key);
        emit changed(key);
    }
}
StickerClip AppPreferences::stickerCreationDefaults() const {
    try {
        const auto document = QJsonDocument::fromJson(value(stickerKey).toByteArray());
        if (!document.isObject())
            return {};
        const auto o = document.object();
        if (json::requiredInteger(o, "version") != 1)
            return {};
        (void)json::requiredString(o, "animation");
        for (const auto &key : {"enterDuration", "exitDuration", "backdropBlur"})
            (void)json::requiredNumber(o, key);
        for (const auto &key : {"backdropBlurIncludesCamera", "hidesScreen", "hidesCamera"}) {
            if (!json::present(o, key))
                json::fail(key);
            (void)json::boolean(o, key, false);
        }
        // Decode only creation fields; geometry and ordering never enter settings.
        auto full = StickerClip{}.encode();
        for (const auto &key : stickerFields)
            if (o.contains(key))
                full[key] = o[key];
        auto result = StickerClip::decode(full);
        normalize(result);
        return result;
    } catch (const std::exception &) {
        return {};
    }
}
void AppPreferences::applyRememberedStickerCreationDefaults(StickerClip &clip) const {
    const auto defaults = stickerCreationDefaults();
    clip.animation = defaults.animation;
    clip.animationCurve = defaults.animationCurve;
    clip.exitAnimation = defaults.exitAnimation;
    clip.enterDuration = defaults.enterDuration;
    clip.exitDuration = defaults.exitDuration;
    clip.backdropBlur = defaults.backdropBlur;
    clip.backdropBlurIncludesCamera = defaults.backdropBlurIncludesCamera;
    clip.hidesScreen = defaults.hidesScreen;
    clip.hidesCamera = defaults.hidesCamera;
}
CursorStyle AppPreferences::defaultRecordingCursorStyle() const {
    const auto raw = value("recording.cursor-style.v1").toByteArray();
    if (!raw.isEmpty()) {
        const auto doc = QJsonDocument::fromJson(raw);
        if (doc.isObject()) {
            try {
                return CursorStyle::decode(doc.object());
            } catch (const std::exception &) {
            }
        }
    }
    CursorStyle defaults;
    defaults.size = CursorStyle::recordingDefaultSize;
    return defaults;
}
void AppPreferences::rememberRecordingCursorStyle(const CursorStyle &style) {
    setValue("recording.cursor-style.v1",
             QJsonDocument(style.encode()).toJson(QJsonDocument::Compact));
}
void AppPreferences::clearRememberedRecordingCursorStyle() {
    if (m_settings) {
        m_settings->remove("recording.cursor-style.v1");
        emit changed("recording.cursor-style.v1");
    }
}
void AppPreferences::applyNewRecordingCursorDefaults(RecorderProject &project) const {
    project.cursorStyle = defaultRecordingCursorStyle();
}
void AppPreferences::rememberStickerCreationDefaults(const StickerClip &clip) {
    setValue(stickerKey, QJsonDocument(intent(clip)).toJson(QJsonDocument::Compact));
}
void AppPreferences::bind(EditorStore *editor) {
    if (!editor || editor->thread() != thread())
        throw std::invalid_argument("编辑器与偏好设置必须在同一线程。");
    const QPointer<AppPreferences> weak(this);
    editor->setStickerCreationDefaultsProvider([weak](StickerClip &clip) {
        if (weak)
            weak->applyRememberedStickerCreationDefaults(clip);
    });
    connect(editor, &EditorStore::zoomCreationScaleRemembered, this,
            &AppPreferences::rememberZoomCreationScale);
    connect(editor, &EditorStore::screenMotionCreationStyleRemembered, this,
            &AppPreferences::rememberScreenMotionCreationStyle);
    connect(editor, &EditorStore::stickerCreationDefaultsChanged, this,
            [this, editor](const QString &id) {
                for (const auto &clip : editor->project().timeline.stickerClips)
                    if (clip.id == id) {
                        rememberStickerCreationDefaults(clip);
                        return;
                    }
            });
}
void AppPreferences::resetRememberedEditorWindowState() {
    (void)value("cn.laogou.dogsc.editor-window-full-screen");
    for (const auto &key : {"NSWindow Frame cn.laogou.dogsc.editor-window-frame",
                            "cn.laogou.dogsc.editor-window-full-screen"}) {
        m_settings->remove(key);
        emit changed(key);
    }
}
QSizeF previewRasterSize(QSizeF points, double, EditorPreviewResolutionMode mode,
                         std::optional<QSizeF> full) {
    const QSizeF low{std::max(std::ceil(points.width()), 2.0),
                     std::max(std::ceil(points.height()), 2.0)};
    if (mode != EditorPreviewResolutionMode::full || !full || !std::isfinite(full->width()) ||
        !std::isfinite(full->height()) || full->width() <= 0 || full->height() <= 0)
        return low;
    return {std::max(full->width(), 2.0), std::max(full->height(), 2.0)};
}
QSize previewDrawablePixelSize(QSizeF canvas, double maximum) {
    const double width = std::max(canvas.width(), 2.0), height = std::max(canvas.height(), 2.0);
    const double scale = std::min(std::max(maximum, 2.0) / std::max(width, height), 1.0);
    return {static_cast<int>(std::max(std::round(width * scale), 2.0)),
            static_cast<int>(std::max(std::round(height * scale), 2.0))};
}
} // namespace dogsc
