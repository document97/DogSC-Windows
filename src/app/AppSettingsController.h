#pragma once
#include "editor/AppPreferences.h"
#include <QNetworkAccessManager>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <functional>
class QNetworkReply;
namespace dogsc {
// Windows privacy switches for one capability ("webcam" or "microphone"):
// the device-wide switch, the user's switch and the desktop-apps switch.
struct CapabilityConsent {
    QString machine, user, desktopApps; // "Allow", "Deny" or empty
};
// "granted", or "missing" with 系统限制 / 未授权.
QVariantMap permissionStatus(const CapabilityConsent &);
CapabilityConsent readCapabilityConsent(const QString &capability);

// Backing for the settings window: every control reads and writes the same
// stored keys as the original, so recorder and editor observe the change.
class AppSettingsController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString section READ section WRITE setSection NOTIFY sectionChanged)
    Q_PROPERTY(QString projectsFolder READ projectsFolder NOTIFY changed)
    Q_PROPERTY(QUrl projectsFolderUrl READ projectsFolderUrl NOTIFY changed)
    Q_PROPERTY(QString exportFolder READ exportFolder NOTIFY changed)
    Q_PROPERTY(QUrl exportFolderUrl READ exportFolderUrl NOTIFY changed)
    Q_PROPERTY(QString fileLocationError READ fileLocationError NOTIFY changed)
    Q_PROPERTY(bool soundEnabled READ soundEnabled WRITE setSoundEnabled NOTIFY changed)
    Q_PROPERTY(bool singleInstanceEnabled READ singleInstanceEnabled WRITE setSingleInstanceEnabled NOTIFY changed)
    Q_PROPERTY(QString aiApiBaseUrl READ aiApiBaseUrl WRITE setAiApiBaseUrl NOTIFY changed)
    Q_PROPERTY(QString aiApiKey READ aiApiKey WRITE setAiApiKey NOTIFY changed)
    Q_PROPERTY(QString aiModel READ aiModel WRITE setAiModel NOTIFY changed)
    Q_PROPERTY(QString aiProvider READ aiProvider WRITE setAiProvider NOTIFY changed)
    Q_PROPERTY(QString aiCustomCliCommand READ aiCustomCliCommand WRITE setAiCustomCliCommand NOTIFY changed)
    Q_PROPERTY(QString asrBackend READ asrBackend WRITE setAsrBackend NOTIFY changed)
    Q_PROPERTY(QString asrApiUrl READ asrApiUrl WRITE setAsrApiUrl NOTIFY changed)
    Q_PROPERTY(QString asrModel READ asrModel WRITE setAsrModel NOTIFY changed)
    Q_PROPERTY(QString whisperCliPath READ whisperCliPath WRITE setWhisperCliPath NOTIFY changed)
    Q_PROPERTY(bool agentBridgeEnabled READ agentBridgeEnabled WRITE setAgentBridgeEnabled NOTIFY changed)
    Q_PROPERTY(QString agentBridgeDiscoveryPath READ agentBridgeDiscoveryPath CONSTANT)
    Q_PROPERTY(QString appearance READ appearance WRITE setAppearance NOTIFY changed)
    Q_PROPERTY(QString previewMode READ previewMode WRITE setPreviewMode NOTIFY changed)
    Q_PROPERTY(QString defaultExportCodec READ defaultExportCodec WRITE setDefaultExportCodec NOTIFY changed)
    Q_PROPERTY(QString defaultExportQuality READ defaultExportQuality WRITE setDefaultExportQuality NOTIFY changed)
    Q_PROPERTY(bool recordingCountdownEnabled READ recordingCountdownEnabled WRITE setRecordingCountdownEnabled NOTIFY changed)
    Q_PROPERTY(bool floatingCameraPreviewEnabled READ floatingCameraPreviewEnabled WRITE setFloatingCameraPreviewEnabled NOTIFY changed)
    Q_PROPERTY(bool hidesDesktopFiles READ hidesDesktopFiles WRITE setHidesDesktopFiles NOTIFY changed)
    Q_PROPERTY(bool hidesDock READ hidesDock WRITE setHidesDock NOTIFY changed)
    Q_PROPERTY(bool windowCaptureCompactHevc READ windowCaptureCompactHevc WRITE setWindowCaptureCompactHevc NOTIFY changed)
    Q_PROPERTY(bool recordsKeyboardHints READ recordsKeyboardHints WRITE setRecordsKeyboardHints NOTIFY changed)
    Q_PROPERTY(QString cameraShape READ cameraShape WRITE setCameraShape NOTIFY changed)
    Q_PROPERTY(bool recordsSystemAudio READ recordsSystemAudio WRITE setRecordsSystemAudio NOTIFY changed)
    Q_PROPERTY(bool recordsMicrophone READ recordsMicrophone WRITE setRecordsMicrophone NOTIFY changed)
    Q_PROPERTY(QString microphoneName READ microphoneName NOTIFY changed)
    Q_PROPERTY(bool didResetWindowState READ didResetWindowState NOTIFY changed)
    Q_PROPERTY(QVariantList permissions READ permissions NOTIFY permissionsChanged)
    Q_PROPERTY(bool requiredPermissionsReady READ requiredPermissionsReady NOTIFY permissionsChanged)
    Q_PROPERTY(QUrl desktopPicture READ desktopPicture NOTIFY desktopPictureChanged)
    Q_PROPERTY(QString versionDescription READ versionDescription CONSTANT)
    Q_PROPERTY(bool isFormalRelease READ isFormalRelease CONSTANT)
    Q_PROPERTY(QString updateAvailability READ updateAvailability NOTIFY updateChanged)
    Q_PROPERTY(bool autoCheckUpdates READ autoCheckUpdates WRITE setAutoCheckUpdates NOTIFY changed)
    Q_PROPERTY(bool checkingUpdates READ checkingUpdates NOTIFY updateChanged)
    Q_PROPERTY(bool updateAvailable READ updateAvailable NOTIFY updateChanged)
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY updateChanged)
    Q_PROPERTY(QString updateReleaseNotes READ updateReleaseNotes NOTIFY updateChanged)
    Q_PROPERTY(QString updateDownloadUrl READ updateDownloadUrl NOTIFY updateChanged)
    Q_PROPERTY(QString updateInstallerUrl READ updateInstallerUrl NOTIFY updateChanged)
    Q_PROPERTY(QString updateAssetName READ updateAssetName NOTIFY updateChanged)
    Q_PROPERTY(qint64 updateAssetSizeBytes READ updateAssetSizeBytes NOTIFY updateChanged)
    Q_PROPERTY(bool downloadingUpdate READ downloadingUpdate NOTIFY updateChanged)
    Q_PROPERTY(double updateDownloadProgress READ updateDownloadProgress NOTIFY updateChanged)
    Q_PROPERTY(QString updateDownloadPercentText READ updateDownloadPercentText NOTIFY updateChanged)
    Q_PROPERTY(QString downloadedUpdatePath READ downloadedUpdatePath NOTIFY updateChanged)
    Q_PROPERTY(QString updateDownloadError READ updateDownloadError NOTIFY updateChanged)
    Q_PROPERTY(QString updateStatusText READ updateStatusText NOTIFY updateChanged)
    Q_PROPERTY(bool updatePresentationDeferred READ updatePresentationDeferred WRITE setUpdatePresentationDeferred NOTIFY updateChanged)
    Q_PROPERTY(bool updateOfferVisible READ updateOfferVisible NOTIFY updateChanged)
    Q_PROPERTY(bool exportCacheEnabled READ exportCacheEnabled WRITE setExportCacheEnabled NOTIFY changed)
    Q_PROPERTY(int exportCacheLimitMB READ exportCacheLimitMB WRITE setExportCacheLimitMB NOTIFY changed)
    Q_PROPERTY(qint64 exportCacheUsageBytes READ exportCacheUsageBytes NOTIFY exportCacheChanged)
    Q_PROPERTY(QString exportCacheUsageText READ exportCacheUsageText NOTIFY exportCacheChanged)
    Q_PROPERTY(QString activeProjectPackagePath READ activeProjectPackagePath WRITE setActiveProjectPackagePath NOTIFY exportCacheChanged)
    Q_PROPERTY(QVariantList shortcutGroups READ shortcutGroups NOTIFY changed)
    Q_PROPERTY(bool hasCustomShortcuts READ hasCustomShortcuts NOTIFY changed)
    Q_PROPERTY(bool settingsWindowOpen READ settingsWindowOpen WRITE setSettingsWindowOpen NOTIFY changed)
    Q_PROPERTY(bool guideAvailable READ guideAvailable NOTIFY changed)
  public:
    using ConsentReader = std::function<CapabilityConsent(const QString &)>;
    using UpdateFetcher = std::function<void(std::function<void(QByteArray, QString)>)>;
    using UpdateDownloader = std::function<void(const QString &url, const QString &destPath,
                                                std::function<void(double)> onProgress,
                                                std::function<void(QString, QString)> onFinished)>;
    AppSettingsController(AppPreferences *, QObject *parent = nullptr);
    ~AppSettingsController() override;
    // Tests replace the system services; the defaults use Windows.
    ConsentReader consentReader = readCapabilityConsent;
    UpdateFetcher updateFetcher;
    UpdateDownloader updateDownloader;
    std::function<bool(const QString &)> installerLauncher;
    std::function<void()> soundPlayer;
    std::function<void(const QString &)> revealer, privacyOpener;
    static int compareSemver(const QString &a, const QString &b);

    QString section() const {
        return m_section;
    }
    void setSection(const QString &);
    QString projectsFolder() const {
        return m_preferences->savedProjectsFolder();
    }
    QUrl projectsFolderUrl() const {
        return QUrl::fromLocalFile(m_preferences->savedProjectsFolder());
    }
    QString exportFolder() const {
        return m_preferences->exportDirectory();
    }
    QUrl exportFolderUrl() const {
        return QUrl::fromLocalFile(m_preferences->exportDirectory());
    }
    QString fileLocationError() const {
        return m_fileLocationError;
    }
    bool soundEnabled() const {
        return m_preferences->exportCompletionSoundEnabled();
    }
    void setSoundEnabled(bool);
    bool singleInstanceEnabled() const {
        return m_preferences->singleInstanceEnabled();
    }
    void setSingleInstanceEnabled(bool);
    QString aiApiBaseUrl() const {
        return m_preferences->aiApiBaseUrl();
    }
    void setAiApiBaseUrl(const QString &);
    QString aiApiKey() const {
        return m_preferences->aiApiKey();
    }
    void setAiApiKey(const QString &);
    QString aiModel() const {
        return m_preferences->aiModel();
    }
    void setAiModel(const QString &);
    QString aiProvider() const {
        return m_preferences->aiProvider();
    }
    void setAiProvider(const QString &);
    QString aiCustomCliCommand() const {
        return m_preferences->aiCustomCliCommand();
    }
    void setAiCustomCliCommand(const QString &);
    QString asrBackend() const {
        return m_preferences->asrBackend();
    }
    void setAsrBackend(const QString &);
    QString asrApiUrl() const {
        return m_preferences->asrApiUrl();
    }
    void setAsrApiUrl(const QString &);
    QString asrModel() const {
        return m_preferences->asrModel();
    }
    void setAsrModel(const QString &);
    QString whisperCliPath() const {
        return m_preferences->whisperCliPath();
    }
    void setWhisperCliPath(const QString &);
    bool agentBridgeEnabled() const {
        return m_preferences->agentBridgeEnabled();
    }
    void setAgentBridgeEnabled(bool);
    QString agentBridgeDiscoveryPath() const;
    QString appearance() const;
    void setAppearance(const QString &);
    QString previewMode() const;
    void setPreviewMode(const QString &);
    QString defaultExportCodec() const;
    void setDefaultExportCodec(const QString &);
    QString defaultExportQuality() const;
    void setDefaultExportQuality(const QString &);
    bool recordingCountdownEnabled() const {
        return m_preferences->recordingCountdownEnabled();
    }
    void setRecordingCountdownEnabled(bool);
    bool floatingCameraPreviewEnabled() const {
        return m_preferences->floatingCameraPreviewEnabled();
    }
    void setFloatingCameraPreviewEnabled(bool);
    bool hidesDesktopFiles() const {
        return m_preferences->defaultHidesDesktopFiles();
    }
    void setHidesDesktopFiles(bool);
    bool hidesDock() const {
        return m_preferences->defaultHidesDock();
    }
    void setHidesDock(bool);
    bool windowCaptureCompactHevc() const {
        return m_preferences->windowCaptureCompactHevc();
    }
    void setWindowCaptureCompactHevc(bool);
    bool recordsKeyboardHints() const {
        return m_preferences->recordsKeyboardHints();
    }
    void setRecordsKeyboardHints(bool);
    QString cameraShape() const;
    void setCameraShape(const QString &);
    bool recordsSystemAudio() const {
        return m_preferences->defaultSystemAudioEnabled();
    }
    void setRecordsSystemAudio(bool);
    bool recordsMicrophone() const {
        return m_preferences->defaultMicrophoneEnabled();
    }
    void setRecordsMicrophone(bool);
    QString microphoneName() const;
    bool didResetWindowState() const {
        return m_didResetWindowState;
    }
    QVariantList permissions() const {
        return m_permissions;
    }
    bool requiredPermissionsReady() const;
    QUrl desktopPicture() const {
        return m_desktopPicture;
    }
    QString versionDescription() const;
    bool isFormalRelease() const {
        return true;
    }
    QString updateAvailability() const;
    bool autoCheckUpdates() const {
        return m_preferences->autoCheckUpdatesEnabled();
    }
    void setAutoCheckUpdates(bool);
    bool checkingUpdates() const {
        return m_checkingUpdates;
    }
    bool updateAvailable() const {
        return m_updateAvailable;
    }
    QString latestVersion() const {
        return m_latestVersion;
    }
    QString updateReleaseNotes() const {
        return m_updateReleaseNotes;
    }
    QString updateDownloadUrl() const {
        return m_updateDownloadUrl;
    }
    QString updateInstallerUrl() const {
        return m_updateInstallerUrl;
    }
    QString updateAssetName() const {
        return m_updateAssetName;
    }
    qint64 updateAssetSizeBytes() const {
        return m_updateAssetSizeBytes;
    }
    bool downloadingUpdate() const {
        return m_downloadingUpdate;
    }
    double updateDownloadProgress() const {
        return m_updateDownloadProgress;
    }
    QString updateDownloadPercentText() const;
    QString downloadedUpdatePath() const {
        return m_downloadedUpdatePath;
    }
    QString updateDownloadError() const {
        return m_updateDownloadError;
    }
    QString updateStatusText() const {
        return m_updateStatusText;
    }
    bool updatePresentationDeferred() const {
        return m_updatePresentationDeferred;
    }
    void setUpdatePresentationDeferred(bool deferred);
    bool updateOfferVisible() const {
        return m_updateOfferVisible;
    }
    bool exportCacheEnabled() const {
        return m_preferences->exportCacheEnabled();
    }
    void setExportCacheEnabled(bool);
    int exportCacheLimitMB() const {
        return m_preferences->exportCacheLimitMB();
    }
    void setExportCacheLimitMB(int);
    qint64 exportCacheUsageBytes() const {
        return m_exportCacheUsageBytes;
    }
    QString exportCacheUsageText() const {
        return m_exportCacheUsageText;
    }
    QString activeProjectPackagePath() const {
        return m_activeProjectPackagePath;
    }
    void setActiveProjectPackagePath(const QString &packagePath);
    QVariantList shortcutGroups() const;
    bool hasCustomShortcuts() const;
    bool settingsWindowOpen() const { return m_settingsWindowOpen; }
    void setSettingsWindowOpen(bool open);
    bool guideAvailable() const {
        return m_guideAvailable;
    }
    void setGuideAvailable(bool);
    void setExportCacheRoot(const QString &dir);
    void setUpdateDownloadDirectory(const QString &dir);

    Q_INVOKABLE void chooseProjectsFolder(const QUrl &);
    Q_INVOKABLE void chooseExportFolder(const QUrl &);
    Q_INVOKABLE void reveal(const QString &path);
    Q_INVOKABLE void playSampleSound();
    Q_INVOKABLE void resetEditorWindowState();
    Q_INVOKABLE void openPrivacySettings(const QString &pane);
    Q_INVOKABLE void refreshPermissions();
    Q_INVOKABLE void refreshDesktopPicture();
    Q_INVOKABLE void checkForUpdates();
    Q_INVOKABLE void scheduleAutomaticUpdateChecks(int startupDelayMs = 8000,
                                                   int dailyIntervalMs = 24 * 60 * 60 * 1000);
    Q_INVOKABLE void dismissUpdateOffer();
    Q_INVOKABLE void acceptUpdateOffer();
    Q_INVOKABLE void openUpdateDownload();
    Q_INVOKABLE void downloadUpdate();
    Q_INVOKABLE void cancelUpdateDownload();
    Q_INVOKABLE bool installDownloadedUpdate();
    Q_INVOKABLE void refreshExportCacheUsage();
    Q_INVOKABLE void clearExportCache();
    Q_INVOKABLE qint64 clearOtherProjectsExportCache(const QString &currentPackagePath = QString());
    Q_INVOKABLE double sectionScrollY(const QString &section) const;
    Q_INVOKABLE void setSectionScrollY(const QString &section, double y);
    Q_INVOKABLE void clearSectionScrollMemory();
    Q_INVOKABLE void setCustomShortcut(const QString &actionId, const QString &keySequence);
    Q_INVOKABLE void resetCustomShortcut(const QString &actionId);
    Q_INVOKABLE void resetAllCustomShortcuts();
    Q_INVOKABLE QString shortcutForAction(const QString &actionId, const QString &fallback = QString()) const;
    Q_INVOKABLE void requestFirstLaunchGuide() {
        emit firstLaunchGuideRequested();
    }
    // The export-completion chime, shared with the export flow.
    static void playExportCompletionSound();
  signals:
    void changed();
    void sectionChanged();
    void permissionsChanged();
    void desktopPictureChanged();
    void updateChanged();
    void updateOfferReady();
    void exportCacheChanged();
    void firstLaunchGuideRequested();

  private:
    void handleUpdatePayload(const QByteArray &payload, const QString &error);
    QString resolvedExportCacheRoot() const;
    QString resolvedUpdateDownloadDir() const;

    AppPreferences *m_preferences;
    QNetworkAccessManager m_nam;
    QPointer<QNetworkReply> m_activeDownloadReply;
    quint64 m_downloadGeneration = 0;
    QString m_section = QStringLiteral("general");
    QHash<QString, double> m_sectionScrollY;
    QString m_fileLocationError;
    bool m_didResetWindowState = false, m_guideAvailable = false, m_settingsWindowOpen = false;
    bool m_checkingUpdates = false, m_updateAvailable = false;
    bool m_downloadingUpdate = false;
    bool m_updatePresentationDeferred = false;
    bool m_updateOfferVisible = false;
    bool m_pendingUpdateOffer = false;
    double m_updateDownloadProgress = 0.0;
    qint64 m_updateAssetSizeBytes = 0;
    QString m_latestVersion, m_updateReleaseNotes, m_updateDownloadUrl, m_updateStatusText;
    QString m_updateInstallerUrl, m_updateAssetName, m_downloadedUpdatePath, m_updateDownloadError;
    QString m_dismissedUpdateVersion;
    QTimer m_startupUpdateTimer;
    QTimer m_dailyUpdateTimer;
    QString m_updateDownloadDir;
    QString m_exportCacheRoot;
    QString m_activeProjectPackagePath;
    qint64 m_exportCacheUsageBytes = 0;
    QString m_exportCacheUsageText;
    QVariantList m_permissions;
    QUrl m_desktopPicture;
};
} // namespace dogsc
