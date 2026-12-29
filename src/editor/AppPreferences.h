// DogSCApp/AppPreferences.swift. Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "EditorStore.h"
#include <QSettings>
namespace dogsc {
enum class AppAppearancePreference { system, light, dark };
// v0.1.7 AppLanguagePreference. Raw values match the stored language codes.
enum class AppLanguagePreference { system, simplifiedChinese, english };
AppLanguagePreference appLanguagePreference(const std::optional<QStringList> &preferredLanguages);
std::optional<QStringList> preferredLanguages(AppLanguagePreference);
enum class RecordingCameraPreviewShape { circle, roundedSquare, sourceAspect };
enum class EditorPreviewResolutionMode { low, full };
enum EditorTimelineTrackVisibility : qint64 {
    zoomVisible = 1 << 0,
    screenMotionVisible = 1 << 1,
    cameraMotionVisible = 1 << 2,
    mosaicVisible = 1 << 3,
    stickerVisible = 1 << 4,
    overlaysVisible = mosaicVisible | stickerVisible
};
class AppPreferences : public QObject {
    Q_OBJECT
  public:
    explicit AppPreferences(QSettings *, QObject *parent = nullptr);
    AppAppearancePreference appearance() const;
    // The app-scoped override only; absence means Follow System.
    std::optional<QStringList> applicationLanguageOverride() const;
    AppLanguagePreference languagePreference() const;
    void setLanguagePreference(AppLanguagePreference);
    bool exportCompletionSoundEnabled() const;
    bool singleInstanceEnabled() const;
    QString aiApiBaseUrl() const;
    void setAiApiBaseUrl(const QString &);
    QString aiApiKey() const;
    void setAiApiKey(const QString &);
    QString aiModel() const;
    void setAiModel(const QString &);
    bool agentBridgeEnabled() const;
    void setAgentBridgeEnabled(bool);
    QString aiProvider() const;
    void setAiProvider(const QString &);
    QString aiCustomCliCommand() const;
    void setAiCustomCliCommand(const QString &);
    QString asrBackend() const; // auto | whisperApi | whisperCli
    void setAsrBackend(const QString &);
    QString asrApiUrl() const;
    void setAsrApiUrl(const QString &);
    QString asrModel() const;
    void setAsrModel(const QString &);
    QString whisperCliPath() const;
    void setWhisperCliPath(const QString &);
    bool autoCheckUpdatesEnabled() const;
    void setAutoCheckUpdatesEnabled(bool);
    ExportVideoCodec defaultExportVideoCodec() const;
    void setDefaultExportVideoCodec(ExportVideoCodec);
    ExportQuality defaultExportQuality() const;
    void setDefaultExportQuality(ExportQuality);
    bool exportCacheEnabled() const;
    void setExportCacheEnabled(bool);
    int exportCacheLimitMB() const;
    void setExportCacheLimitMB(int);
    bool recordingCountdownEnabled() const;
    void setRecordingCountdownEnabled(bool);
    bool floatingCameraPreviewEnabled() const;
    void setFloatingCameraPreviewEnabled(bool);
    bool defaultHidesDesktopFiles() const;
    void setDefaultHidesDesktopFiles(bool);
    bool defaultHidesDock() const;
    void setDefaultHidesDock(bool);
    bool windowCaptureCompactHevc() const;
    void setWindowCaptureCompactHevc(bool);
    bool recordsKeyboardHints() const;
    void setRecordsKeyboardHints(bool);
    bool timelineHoverPreviewEnabled() const;
    RecordingCameraPreviewShape cameraPreviewShape() const;
    EditorPreviewResolutionMode previewResolutionMode() const;
    bool defaultSystemAudioEnabled() const;
    bool defaultMicrophoneEnabled() const;
    SystemAudioScope defaultSystemAudioScope() const;
    // ProjectStore.savedProjectsFolder: a chosen folder that still exists,
    // otherwise Videos/DogSC/项目.
    QString savedProjectsFolder() const;
    void setSavedProjectsFolder(const QString &);
    static QString workingProjectsFolder();
    QString exportDirectory() const;
    void setExportDirectory(const QString &);
    void rememberExportDirectory(const QString &);
    static QString projectPresentationIdentity(const RecorderProject &);
    qint64 timelineTrackVisibility(const RecorderProject &);
    void rememberTimelineTrackVisibility(qint64, const RecorderProject &);
    double timelineZoom(const RecorderProject &) const;
    void rememberTimelineZoom(double, const RecorderProject &);
    double rememberedZoomCreationScale() const;
    void rememberZoomCreationScale(double);
    std::optional<QJsonObject> rememberedScreenMotionCreationStyle() const;
    void rememberScreenMotionCreationStyle(const QJsonObject &);
    // Phase 13: Remember last user-adjusted shot optics (DoF blur / vignette) for new zoom & 3D clips.
    std::optional<FocusEffect> rememberedShotFocusEffect() const;
    void rememberShotFocusEffect(const std::optional<FocusEffect> &);
    std::optional<double> rememberedShotVignette() const;
    void rememberShotVignette(std::optional<double>);
    // Phase 13: Customizable Windows keyboard shortcuts (actionId -> keySequence string).
    QVariantMap customShortcuts() const;
    QString customShortcut(const QString &actionId, const QString &fallback = {}) const;
    void setCustomShortcut(const QString &actionId, const QString &keySequence);
    void resetCustomShortcut(const QString &actionId);
    void resetAllCustomShortcuts();
    void applyRememberedStickerCreationDefaults(StickerClip &) const;
    void rememberStickerCreationDefaults(const StickerClip &);
    CursorStyle defaultRecordingCursorStyle() const;
    void rememberRecordingCursorStyle(const CursorStyle &);
    void clearRememberedRecordingCursorStyle();
    void applyNewRecordingCursorDefaults(RecorderProject &) const;
    void bind(EditorStore *);
    void resetRememberedEditorWindowState();
    // Settings controls use the author's stable keys and receive one notification.
    QSettings *settings() const {
        return m_settings;
    }
    QVariant value(const QString &, const QVariant &fallback = {}) const;
    void setValue(const QString &, const QVariant &);
  signals:
    void changed(const QString &key);

  private:
    QPointer<QSettings> m_settings;
    StickerClip stickerCreationDefaults() const;
};
QSizeF previewRasterSize(QSizeF points, double displayScale, EditorPreviewResolutionMode,
                         std::optional<QSizeF> fullResolution = {});
QSize previewDrawablePixelSize(QSizeF rasterCanvas, double maximumDimension = 16384);
} // namespace dogsc
