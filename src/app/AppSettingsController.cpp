#include "AppSettingsController.h"
#include "platform/windows/SystemWallpaperLibrary.h"
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#ifdef Q_OS_WIN
#include <windows.h>
#include <mmsystem.h>
#include <shlobj.h>
#endif
namespace dogsc {
namespace {
QString settingsLabel(const char *key) {
    return QCoreApplication::translate("DogSC", key);
}
QString consentValue(const QString &root, const QString &path) {
    QSettings registry(root + QStringLiteral("\\Software\\Microsoft\\Windows\\CurrentVersion\\"
                                             "CapabilityAccessManager\\ConsentStore\\") +
                           path,
                       QSettings::NativeFormat);
    return registry.value(QStringLiteral("Value")).toString();
}
} // namespace

QVariantMap permissionStatus(const CapabilityConsent &consent) {
    auto denies = [](const QString &v) { return v.compare(QLatin1String("Deny"), Qt::CaseInsensitive) == 0; };
    if (denies(consent.machine))
        return {{"status", "missing"}, {"label", settingsLabel("系统限制")}};
    if (denies(consent.user) || denies(consent.desktopApps))
        return {{"status", "missing"}, {"label", settingsLabel("未授权")}};
    return {{"status", "granted"}, {"label", settingsLabel("已授权")}};
}

CapabilityConsent readCapabilityConsent(const QString &capability) {
    return {consentValue(QStringLiteral("HKEY_LOCAL_MACHINE"), capability),
            consentValue(QStringLiteral("HKEY_CURRENT_USER"), capability),
            consentValue(QStringLiteral("HKEY_CURRENT_USER"), capability + QStringLiteral("\\NonPackaged"))};
}

AppSettingsController::AppSettingsController(AppPreferences *preferences, QObject *parent)
    : QObject(parent), m_preferences(preferences) {
    soundPlayer = playExportCompletionSound;
    revealer = [](const QString &path) {
#ifdef Q_OS_WIN
        const auto native = QDir::toNativeSeparators(path).toStdWString();
        if (PIDLIST_ABSOLUTE item = ILCreateFromPathW(native.c_str())) {
            SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
            ILFree(item);
            return;
        }
#endif
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
    };
    privacyOpener = [](const QString &pane) {
        QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:privacy-") + pane));
    };
    connect(preferences, &AppPreferences::changed, this, &AppSettingsController::changed);
    refreshPermissions();
}

void AppSettingsController::setSection(const QString &section) {
    if (std::exchange(m_section, section) == section)
        return;
    emit sectionChanged();
    if (section == QLatin1String("permissions"))
        refreshPermissions();
}

double AppSettingsController::sectionScrollY(const QString &section) const {
    return std::max(0.0, m_sectionScrollY.value(section, 0.0));
}

void AppSettingsController::setSectionScrollY(const QString &section, double y) {
    if (section.isEmpty() || !std::isfinite(y))
        return;
    m_sectionScrollY.insert(section, std::max(0.0, y));
}

void AppSettingsController::clearSectionScrollMemory() {
    m_sectionScrollY.clear();
}

void AppSettingsController::setSoundEnabled(bool enabled) {
    m_preferences->setValue(QStringLiteral("cn.laogou.dogsc.export-completion-sound-enabled"), enabled);
}
void AppSettingsController::setSingleInstanceEnabled(bool enabled) {
    m_preferences->setValue(QStringLiteral("app.single-instance.enabled"), enabled);
}
void AppSettingsController::setAiApiBaseUrl(const QString &url) {
    m_preferences->setAiApiBaseUrl(url);
}
void AppSettingsController::setAiApiKey(const QString &key) {
    m_preferences->setAiApiKey(key);
}
void AppSettingsController::setAiModel(const QString &model) {
    m_preferences->setAiModel(model);
}
void AppSettingsController::setAiProvider(const QString &provider) {
    m_preferences->setAiProvider(provider);
}
void AppSettingsController::setAiCustomCliCommand(const QString &cmd) {
    m_preferences->setAiCustomCliCommand(cmd);
}
void AppSettingsController::setAsrBackend(const QString &backend) {
    m_preferences->setAsrBackend(backend);
}
void AppSettingsController::setAsrApiUrl(const QString &url) {
    m_preferences->setAsrApiUrl(url);
}
void AppSettingsController::setAsrModel(const QString &model) {
    m_preferences->setAsrModel(model);
}
void AppSettingsController::setWhisperCliPath(const QString &path) {
    m_preferences->setWhisperCliPath(path);
}
void AppSettingsController::setAgentBridgeEnabled(bool enabled) {
    m_preferences->setAgentBridgeEnabled(enabled);
}
void AppSettingsController::setAutoCheckUpdates(bool enabled) {
    m_preferences->setAutoCheckUpdatesEnabled(enabled);
}
QString AppSettingsController::agentBridgeDiscoveryPath() const {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::HomeLocation))
        .filePath(QStringLiteral(".dogsc/bridge.json"));
}
QString AppSettingsController::appearance() const {
    switch (m_preferences->appearance()) {
    case AppAppearancePreference::light: return QStringLiteral("light");
    case AppAppearancePreference::system: return QStringLiteral("system");
    case AppAppearancePreference::dark: break;
    }
    return QStringLiteral("dark");
}
void AppSettingsController::setAppearance(const QString &value) {
    if (value == QLatin1String("light") || value == QLatin1String("dark") || value == QLatin1String("system"))
        m_preferences->setValue(QStringLiteral("app.appearance"), value);
}
QString AppSettingsController::previewMode() const {
    return m_preferences->previewResolutionMode() == EditorPreviewResolutionMode::low ? QStringLiteral("low")
                                                                                       : QStringLiteral("full");
}
void AppSettingsController::setPreviewMode(const QString &value) {
    if (value == QLatin1String("low") || value == QLatin1String("full"))
        m_preferences->setValue(QStringLiteral("editor.previewResolutionMode"), value);
}
QString AppSettingsController::defaultExportCodec() const {
    return m_preferences->defaultExportVideoCodec() == ExportVideoCodec::hevc
               ? QStringLiteral("hevc")
               : QStringLiteral("h264");
}
void AppSettingsController::setDefaultExportCodec(const QString &value) {
    if (value == QLatin1String("hevc"))
        m_preferences->setDefaultExportVideoCodec(ExportVideoCodec::hevc);
    else if (value == QLatin1String("h264"))
        m_preferences->setDefaultExportVideoCodec(ExportVideoCodec::h264);
}
QString AppSettingsController::defaultExportQuality() const {
    switch (m_preferences->defaultExportQuality()) {
    case ExportQuality::compact: return QStringLiteral("compact");
    case ExportQuality::maximum: return QStringLiteral("maximum");
    case ExportQuality::high: break;
    }
    return QStringLiteral("high");
}
void AppSettingsController::setDefaultExportQuality(const QString &value) {
    if (value == QLatin1String("compact"))
        m_preferences->setDefaultExportQuality(ExportQuality::compact);
    else if (value == QLatin1String("maximum"))
        m_preferences->setDefaultExportQuality(ExportQuality::maximum);
    else if (value == QLatin1String("high"))
        m_preferences->setDefaultExportQuality(ExportQuality::high);
}
void AppSettingsController::setRecordingCountdownEnabled(bool enabled) {
    m_preferences->setRecordingCountdownEnabled(enabled);
}
void AppSettingsController::setFloatingCameraPreviewEnabled(bool enabled) {
    m_preferences->setFloatingCameraPreviewEnabled(enabled);
}
void AppSettingsController::setHidesDesktopFiles(bool enabled) {
    m_preferences->setDefaultHidesDesktopFiles(enabled);
}
void AppSettingsController::setHidesDock(bool enabled) {
    m_preferences->setDefaultHidesDock(enabled);
}
void AppSettingsController::setWindowCaptureCompactHevc(bool enabled) {
    m_preferences->setWindowCaptureCompactHevc(enabled);
}
void AppSettingsController::setRecordsKeyboardHints(bool enabled) {
    m_preferences->setRecordsKeyboardHints(enabled);
}
QString AppSettingsController::cameraShape() const {
    switch (m_preferences->cameraPreviewShape()) {
    case RecordingCameraPreviewShape::roundedSquare: return QStringLiteral("roundedSquare");
    case RecordingCameraPreviewShape::sourceAspect: return QStringLiteral("sourceAspect");
    case RecordingCameraPreviewShape::circle: break;
    }
    return QStringLiteral("circle");
}
void AppSettingsController::setCameraShape(const QString &value) {
    if (value == QLatin1String("circle") || value == QLatin1String("roundedSquare") ||
        value == QLatin1String("sourceAspect"))
        m_preferences->setValue(QStringLiteral("recording.cameraPreviewShape"), value);
}
void AppSettingsController::setRecordsSystemAudio(bool enabled) {
    m_preferences->setValue(QStringLiteral("capture.system-audio.enabled"), enabled);
}
void AppSettingsController::setRecordsMicrophone(bool enabled) {
    m_preferences->setValue(QStringLiteral("capture.microphone.enabled"), enabled);
}
QString AppSettingsController::microphoneName() const {
    return m_preferences->value(QStringLiteral("capture.microphone.device-name")).toString();
}
void AppSettingsController::setGuideAvailable(bool available) {
    if (std::exchange(m_guideAvailable, available) != available)
        emit changed();
}

bool AppSettingsController::requiredPermissionsReady() const {
    for (const auto &item : m_permissions) {
        const auto map = item.toMap();
        if (map.value("required").toBool() && map.value("status").toString() != QLatin1String("granted"))
            return false;
    }
    return true;
}

void AppSettingsController::refreshPermissions() {
    // Windows grants screen and cursor capture to desktop apps; only camera
    // and microphone sit behind privacy switches.
    auto item = [&](const char *title, const char *icon, bool required, const QString &pane,
                    QVariantMap status) {
        status.insert({{"title", QString::fromUtf8(title)}, {"icon", icon}, {"required", required},
                       {"pane", pane}});
        return status;
    };
    const QVariantList next{
        item("屏幕录制", "display", true, QStringLiteral("screen"),
             {{"status", "granted"}, {"label", settingsLabel("已授权")}}),
        item("摄像头", "camera", false, QStringLiteral("webcam"),
             permissionStatus(consentReader(QStringLiteral("webcam")))),
        item("麦克风", "microphone", false, QStringLiteral("microphone"),
             permissionStatus(consentReader(QStringLiteral("microphone")))),
    };
    if (next != m_permissions) {
        m_permissions = next;
        emit permissionsChanged();
    }
}

void AppSettingsController::chooseProjectsFolder(const QUrl &url) {
    try {
        m_preferences->setSavedProjectsFolder(url.toLocalFile());
        m_fileLocationError.clear();
    } catch (const std::exception &error) {
        m_fileLocationError = settingsLabel("无法设置项目位置：%@").replace("%@", QString::fromUtf8(error.what()));
    }
    emit changed();
}

void AppSettingsController::chooseExportFolder(const QUrl &url) {
    try {
        m_preferences->setExportDirectory(url.toLocalFile());
        m_fileLocationError.clear();
    } catch (const std::exception &error) {
        m_fileLocationError = settingsLabel("无法设置导出位置：%@").replace("%@", QString::fromUtf8(error.what()));
    }
    emit changed();
}

void AppSettingsController::reveal(const QString &path) {
    const QFileInfo fi(path);
    if (!fi.exists()) {
        if (!fi.suffix().isEmpty())
            QDir().mkpath(fi.absolutePath());
        else
            QDir().mkpath(path);
    }
    if (revealer)
        revealer(path);
}

void AppSettingsController::playSampleSound() {
    if (soundPlayer)
        soundPlayer();
}

void AppSettingsController::resetEditorWindowState() {
    m_preferences->resetRememberedEditorWindowState();
    m_didResetWindowState = true;
    emit changed();
}

void AppSettingsController::openPrivacySettings(const QString &pane) {
    if (privacyOpener && pane != QLatin1String("screen"))
        privacyOpener(pane);
}

void AppSettingsController::refreshDesktopPicture() {
    QUrl next;
    if (const auto path = SystemWallpaperLibrary::currentDesktopPath();
        path && QFileInfo::exists(*path) && !SystemWallpaperLibrary::isVideoPath(*path))
        next = QUrl::fromLocalFile(*path);
    if (next != m_desktopPicture) {
        m_desktopPicture = next;
        emit desktopPictureChanged();
    }
}

QString AppSettingsController::versionDescription() const {
    return QStringLiteral("%1（%2）").arg(QStringLiteral(DOGSC_VERSION), QStringLiteral(DOGSC_BUILD));
}

QString AppSettingsController::updateAvailability() const {
    if (!m_updateStatusText.isEmpty())
        return m_updateStatusText;
    return QStringLiteral("从 GitHub Releases 检查 DogSC 最新版本");
}

int AppSettingsController::compareSemver(const QString &a, const QString &b) {
    auto parse = [](QString s) -> QVector<int> {
        s = s.trimmed();
        if (s.startsWith(QLatin1Char('v'), Qt::CaseInsensitive))
            s = s.mid(1);
        const qsizetype dash = s.indexOf(QLatin1Char('-'));
        if (dash >= 0)
            s = s.left(dash);
        QVector<int> parts;
        for (const QString &tok : s.split(QLatin1Char('.')))
            parts.push_back(tok.toInt());
        while (parts.size() < 3)
            parts.push_back(0);
        return parts;
    };
    const auto pa = parse(a);
    const auto pb = parse(b);
    const int n = int(std::max(pa.size(), pb.size()));
    for (int i = 0; i < n; ++i) {
        const int va = i < pa.size() ? pa[i] : 0;
        const int vb = i < pb.size() ? pb[i] : 0;
        if (va != vb)
            return va < vb ? -1 : 1;
    }
    return 0;
}

void AppSettingsController::checkForUpdates() {
    if (m_checkingUpdates)
        return;
    m_checkingUpdates = true;
    m_updateAvailable = false;
    m_updateStatusText = QStringLiteral("正在连接 GitHub 检查新版本…");
    emit updateChanged();

    auto complete = [this](const QByteArray &payload, const QString &err) {
        handleUpdatePayload(payload, err);
    };
    if (updateFetcher) {
        updateFetcher(std::move(complete));
        return;
    }
    const QString repo = QStringLiteral(DOGSC_UPDATE_REPO).trimmed();
    QNetworkRequest req(
        QUrl(QStringLiteral("https://api.github.com/repos/%1/releases/latest").arg(repo)));
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setRawHeader("User-Agent", QByteArray("DogSC/") + QByteArray(DOGSC_VERSION));
    req.setTransferTimeout(10000);
    QNetworkReply *reply = m_nam.get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        const QString err =
            reply->error() == QNetworkReply::NoError ? QString{} : reply->errorString();
        reply->deleteLater();
        handleUpdatePayload(body, err);
    });
}

void AppSettingsController::handleUpdatePayload(const QByteArray &payload, const QString &error) {
    m_checkingUpdates = false;
    if (!error.isEmpty()) {
        m_updateAvailable = false;
        m_updateStatusText = QStringLiteral("检查更新失败：%1").arg(error);
        emit updateChanged();
        return;
    }
    const QJsonObject obj = QJsonDocument::fromJson(payload).object();
    const QString tag = obj.value(QStringLiteral("tag_name")).toString().trimmed();
    if (tag.isEmpty()) {
        m_updateAvailable = false;
        m_updateStatusText = QStringLiteral("未找到可用发布版本信息");
        emit updateChanged();
        return;
    }
    m_latestVersion = tag;
    m_updateReleaseNotes = obj.value(QStringLiteral("body")).toString().trimmed();
    m_updateDownloadUrl = obj.value(QStringLiteral("html_url")).toString().trimmed();
    if (m_updateDownloadUrl.isEmpty())
        m_updateDownloadUrl = QStringLiteral("https://github.com/ShenfanLaogou/DogSC/releases");

    if (compareSemver(QStringLiteral(DOGSC_VERSION), tag) < 0) {
        m_updateAvailable = true;
        m_updateStatusText = QStringLiteral("发现新版本 %1（当前 v%2）").arg(tag, QStringLiteral(DOGSC_VERSION));
    } else {
        m_updateAvailable = false;
        m_updateStatusText = QStringLiteral("已是最新版本（v%1）").arg(QStringLiteral(DOGSC_VERSION));
    }
    emit updateChanged();
}

void AppSettingsController::openUpdateDownload() {
    const QString url = m_updateDownloadUrl.isEmpty()
                            ? QStringLiteral("https://github.com/ShenfanLaogou/DogSC/releases")
                            : m_updateDownloadUrl;
    QDesktopServices::openUrl(QUrl(url));
}

void AppSettingsController::playExportCompletionSound() {
#ifdef Q_OS_WIN
    if (!PlaySoundW(L"Notification.Default", nullptr, SND_ALIAS | SND_ASYNC | SND_NODEFAULT))
        PlaySoundW(L"SystemAsterisk", nullptr, SND_ALIAS | SND_ASYNC | SND_NODEFAULT);
#endif
}
} // namespace dogsc
