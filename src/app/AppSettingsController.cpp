#include "AppSettingsController.h"
#include "export/PreparedVideoCache.h"
#include "platform/windows/SystemWallpaperLibrary.h"
#include "storage/ProjectStore.h"
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <cmath>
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
    installerLauncher = [this](const QString &path) -> bool {
        if (path.isEmpty() || !QFileInfo::exists(path))
            return false;
        if (path.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive)) {
            reveal(path);
            return true;
        }
        return QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    };
    connect(preferences, &AppPreferences::changed, this, &AppSettingsController::changed);
    refreshPermissions();
    refreshExportCacheUsage();
}

AppSettingsController::~AppSettingsController() {
    cancelUpdateDownload();
}

void AppSettingsController::setSection(const QString &section) {
    if (std::exchange(m_section, section) == section)
        return;
    emit sectionChanged();
    if (section == QLatin1String("permissions"))
        refreshPermissions();
    else if (section == QLatin1String("editor"))
        refreshExportCacheUsage();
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
    m_updateInstallerUrl.clear();
    m_updateAssetName.clear();
    m_updateAssetSizeBytes = 0;
    m_updateDownloadError.clear();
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
    if (m_updateDownloadUrl.isEmpty()) {
        const QString repo = QStringLiteral(DOGSC_UPDATE_REPO).trimmed();
        if (!repo.isEmpty())
            m_updateDownloadUrl = QStringLiteral("https:" "//github.com/%1/releases").arg(repo);
    }

    // Select best Windows installer asset (.exe setup preferred, fallback .zip).
    int bestScore = -1;
    const QJsonArray assets = obj.value(QStringLiteral("assets")).toArray();
    for (const QJsonValue &val : assets) {
        const QJsonObject asset = val.toObject();
        const QString name = asset.value(QStringLiteral("name")).toString().trimmed();
        const QString dlUrl = asset.value(QStringLiteral("browser_download_url")).toString().trimmed();
        if (name.isEmpty() || dlUrl.isEmpty())
            continue;
        const QString lower = name.toLower();
        int score = -1;
        if (lower.endsWith(QLatin1String(".exe"))) {
            score = 10;
            if (lower.contains(QLatin1String("setup")) || lower.contains(QLatin1String("installer")))
                score += 10;
            if (lower.contains(QLatin1String("win")) || lower.contains(QLatin1String("x64")))
                score += 3;
        } else if (lower.endsWith(QLatin1String(".zip")) &&
                   (lower.contains(QLatin1String("win")) || lower.contains(QLatin1String("x64")) ||
                    lower.contains(QLatin1String("dogsc")))) {
            score = 5;
        }
        if (score > bestScore) {
            bestScore = score;
            m_updateInstallerUrl = dlUrl;
            m_updateAssetName = name;
            m_updateAssetSizeBytes = asset.value(QStringLiteral("size")).toInteger(0);
        }
    }

    bool offerNow = false;
    if (compareSemver(QStringLiteral(DOGSC_VERSION), tag) < 0) {
        m_updateAvailable = true;
        m_updateStatusText = QStringLiteral("发现新版本 %1（当前 v%2）").arg(tag, QStringLiteral(DOGSC_VERSION));
        if (m_dismissedUpdateVersion != tag) {
            if (m_updatePresentationDeferred) {
                m_pendingUpdateOffer = true;
                m_updateOfferVisible = false;
            } else {
                m_pendingUpdateOffer = false;
                m_updateOfferVisible = true;
                offerNow = true;
            }
        }
    } else {
        m_updateAvailable = false;
        m_pendingUpdateOffer = false;
        m_updateOfferVisible = false;
        m_updateStatusText = QStringLiteral("已是最新版本（v%1）").arg(QStringLiteral(DOGSC_VERSION));
    }
    emit updateChanged();
    if (offerNow)
        emit updateOfferReady();
}

QString AppSettingsController::updateDownloadPercentText() const {
    const int pct = int(std::lround(std::clamp(m_updateDownloadProgress, 0.0, 1.0) * 100.0));
    return QStringLiteral("%1%").arg(pct);
}

void AppSettingsController::setUpdatePresentationDeferred(bool deferred) {
    if (m_updatePresentationDeferred == deferred)
        return;
    m_updatePresentationDeferred = deferred;
    bool offerNow = false;
    if (deferred) {
        if (m_updateOfferVisible && m_updateAvailable &&
            m_dismissedUpdateVersion != m_latestVersion) {
            m_pendingUpdateOffer = true;
        }
        m_updateOfferVisible = false;
    } else if (m_pendingUpdateOffer && m_updateAvailable &&
               m_dismissedUpdateVersion != m_latestVersion) {
        m_pendingUpdateOffer = false;
        m_updateOfferVisible = true;
        offerNow = true;
    }
    emit updateChanged();
    if (offerNow)
        emit updateOfferReady();
}

void AppSettingsController::scheduleAutomaticUpdateChecks(int startupDelayMs, int dailyIntervalMs) {
    m_startupUpdateTimer.stop();
    m_dailyUpdateTimer.stop();
    m_startupUpdateTimer.disconnect(this);
    m_dailyUpdateTimer.disconnect(this);

    auto runAutoCheck = [this]() {
        if (autoCheckUpdates() && !m_checkingUpdates && !m_downloadingUpdate)
            checkForUpdates();
    };
    m_startupUpdateTimer.setSingleShot(true);
    connect(&m_startupUpdateTimer, &QTimer::timeout, this, runAutoCheck);
    if (startupDelayMs >= 0)
        m_startupUpdateTimer.start(startupDelayMs);

    m_dailyUpdateTimer.setSingleShot(false);
    connect(&m_dailyUpdateTimer, &QTimer::timeout, this, runAutoCheck);
    if (dailyIntervalMs > 0)
        m_dailyUpdateTimer.start(dailyIntervalMs);
}

void AppSettingsController::dismissUpdateOffer() {
    m_dismissedUpdateVersion = m_latestVersion;
    m_pendingUpdateOffer = false;
    if (m_updateOfferVisible) {
        m_updateOfferVisible = false;
        emit updateChanged();
    }
}

void AppSettingsController::acceptUpdateOffer() {
    if (!m_downloadedUpdatePath.isEmpty()) {
        installDownloadedUpdate();
        return;
    }
    if (!m_updateInstallerUrl.isEmpty()) {
        downloadUpdate();
        return;
    }
    openUpdateDownload();
}

void AppSettingsController::openUpdateDownload() {
    QString url = m_updateDownloadUrl;
    if (url.isEmpty()) {
        const QString repo = QStringLiteral(DOGSC_UPDATE_REPO).trimmed();
        if (!repo.isEmpty())
            url = QStringLiteral("https:" "//github.com/%1/releases").arg(repo);
    }
    if (!url.isEmpty())
        QDesktopServices::openUrl(QUrl(url));
}

QString AppSettingsController::resolvedUpdateDownloadDir() const {
    if (!m_updateDownloadDir.isEmpty())
        return m_updateDownloadDir;
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    return QDir(base.isEmpty() ? QDir::tempPath() : base).filePath(QStringLiteral("DogSC/updates"));
}

void AppSettingsController::setUpdateDownloadDirectory(const QString &dir) {
    m_updateDownloadDir = dir;
}

void AppSettingsController::downloadUpdate() {
    if (m_downloadingUpdate || m_updateInstallerUrl.isEmpty())
        return;
    const QString dir = resolvedUpdateDownloadDir();
    if (!QDir().mkpath(dir)) {
        m_updateDownloadError = QStringLiteral("无法创建更新下载目录：%1").arg(dir);
        emit updateChanged();
        return;
    }
    const QString safeName = m_updateAssetName.isEmpty() ? QStringLiteral("DogSC-Setup.exe") : QFileInfo(m_updateAssetName).fileName();
    const QString destPath = QDir(dir).filePath(safeName);

    const quint64 gen = ++m_downloadGeneration;
    m_downloadingUpdate = true;
    m_updateDownloadProgress = 0.0;
    m_downloadedUpdatePath.clear();
    m_updateDownloadError.clear();
    emit updateChanged();

    QPointer<AppSettingsController> weak(this);
    auto onProgress = [weak, gen](double p) {
        if (!weak || weak->m_downloadGeneration != gen || !weak->m_downloadingUpdate)
            return;
        weak->m_updateDownloadProgress = std::clamp(p, 0.0, 1.0);
        emit weak->updateChanged();
    };
    auto onFinished = [weak, gen](const QString &savedPath, const QString &err) {
        if (!weak || weak->m_downloadGeneration != gen)
            return;
        weak->m_downloadingUpdate = false;
        if (!err.isEmpty()) {
            weak->m_updateDownloadError = err;
            weak->m_downloadedUpdatePath.clear();
        } else {
            weak->m_updateDownloadProgress = 1.0;
            weak->m_downloadedUpdatePath = savedPath;
            weak->m_updateDownloadError.clear();
        }
        emit weak->updateChanged();
    };

    if (updateDownloader) {
        updateDownloader(m_updateInstallerUrl, destPath, std::move(onProgress), std::move(onFinished));
        return;
    }

    QNetworkRequest req(QUrl{m_updateInstallerUrl});
    req.setRawHeader("User-Agent", QByteArray("DogSC/") + QByteArray(DOGSC_VERSION));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(30000);
    QNetworkReply *reply = m_nam.get(req);
    m_activeDownloadReply = reply;
    const QString tempPath = QDir(QFileInfo(destPath).absolutePath())
                                 .filePath(QStringLiteral(".dogsc-update-%1.part")
                                               .arg(QUuid::createUuid()
                                                        .toString(QUuid::WithoutBraces)
                                                        .left(12)));
    auto tempFile = std::make_shared<QFile>(tempPath);
    auto writeFailed = std::make_shared<bool>(false);
    auto writeErr = std::make_shared<QString>();
    if (!tempFile->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        reply->abort();
        reply->deleteLater();
        m_activeDownloadReply = nullptr;
        onFinished({}, QStringLiteral("无法写入更新安装包：%1").arg(tempFile->errorString()));
        return;
    }
    connect(reply, &QNetworkReply::readyRead, this, [reply, tempFile, writeFailed, writeErr]() {
        if (*writeFailed || !tempFile->isOpen())
            return;
        const QByteArray chunk = reply->readAll();
        if (!chunk.isEmpty() && tempFile->write(chunk) != chunk.size()) {
            *writeFailed = true;
            *writeErr = tempFile->errorString();
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::downloadProgress, this, [onProgress](qint64 received, qint64 total) {
        if (total > 0)
            onProgress(double(received) / double(total));
    });
    connect(reply, &QNetworkReply::finished, this,
            [weak, gen, reply, tempFile, writeFailed, writeErr, destPath, onFinished]() {
        if (weak && weak->m_activeDownloadReply == reply)
            weak->m_activeDownloadReply = nullptr;
        if (tempFile->isOpen()) {
            if (!*writeFailed) {
                const QByteArray tail = reply->readAll();
                if (!tail.isEmpty() && tempFile->write(tail) != tail.size()) {
                    *writeFailed = true;
                    *writeErr = tempFile->errorString();
                }
            }
            if (!*writeFailed && (!tempFile->flush() || tempFile->error() != QFileDevice::NoError)) {
                *writeFailed = true;
                *writeErr = tempFile->errorString();
            }
            tempFile->close();
        }
        const auto netErr = reply->error();
        const QString errStr = reply->errorString();
        reply->deleteLater();
        if (!weak || weak->m_downloadGeneration != gen) {
            QFile::remove(tempFile->fileName());
            return;
        }
        if (*writeFailed) {
            QFile::remove(tempFile->fileName());
            onFinished({}, QStringLiteral("写入更新安装包失败：%1")
                               .arg(writeErr->isEmpty() ? QStringLiteral("磁盘写入错误") : *writeErr));
            return;
        }
        if (netErr == QNetworkReply::OperationCanceledError) {
            QFile::remove(tempFile->fileName());
            weak->m_downloadingUpdate = false;
            weak->m_updateDownloadProgress = 0.0;
            emit weak->updateChanged();
            return;
        }
        if (netErr != QNetworkReply::NoError) {
            QFile::remove(tempFile->fileName());
            onFinished({}, QStringLiteral("下载失败：%1").arg(errStr));
            return;
        }
        QString replaceErr;
        if (!ProjectStore::replaceFileAtomically(tempFile->fileName(), destPath, &replaceErr)) {
            QFile::remove(tempFile->fileName());
            onFinished({}, replaceErr.isEmpty() ? QStringLiteral("保存更新文件失败") : replaceErr);
            return;
        }
        onFinished(destPath, {});
    });
}

void AppSettingsController::cancelUpdateDownload() {
    ++m_downloadGeneration;
    if (m_activeDownloadReply) {
        m_activeDownloadReply->abort();
        m_activeDownloadReply = nullptr;
    }
    if (m_downloadingUpdate) {
        m_downloadingUpdate = false;
        m_updateDownloadProgress = 0.0;
        emit updateChanged();
    }
}

bool AppSettingsController::installDownloadedUpdate() {
    if (m_downloadedUpdatePath.isEmpty() || !QFileInfo::exists(m_downloadedUpdatePath))
        return false;
    if (installerLauncher)
        return installerLauncher(m_downloadedUpdatePath);
    return QDesktopServices::openUrl(QUrl::fromLocalFile(m_downloadedUpdatePath));
}

QString AppSettingsController::resolvedExportCacheRoot() const {
    return m_exportCacheRoot.isEmpty() ? PreparedVideoCache::defaultCacheDirectory() : m_exportCacheRoot;
}

void AppSettingsController::setExportCacheRoot(const QString &dir) {
    m_exportCacheRoot = dir;
    refreshExportCacheUsage();
}

void AppSettingsController::setExportCacheEnabled(bool enabled) {
    m_preferences->setExportCacheEnabled(enabled);
}

void AppSettingsController::setExportCacheLimitMB(int limitMB) {
    m_preferences->setExportCacheLimitMB(limitMB);
    PreparedVideoCache cache(resolvedExportCacheRoot());
    cache.pruneToLimit(qint64(m_preferences->exportCacheLimitMB()) * 1024LL * 1024LL);
    refreshExportCacheUsage();
}

void AppSettingsController::refreshExportCacheUsage() {
    const PreparedVideoCache cache(resolvedExportCacheRoot());
    const qint64 bytes = cache.totalBytes();
    const QString text = PreparedVideoCache::formatByteSize(bytes);
    if (bytes != m_exportCacheUsageBytes || text != m_exportCacheUsageText) {
        m_exportCacheUsageBytes = bytes;
        m_exportCacheUsageText = text;
        emit exportCacheChanged();
    }
}

void AppSettingsController::clearExportCache() {
    PreparedVideoCache cache(resolvedExportCacheRoot());
    cache.clear();
    refreshExportCacheUsage();
}

void AppSettingsController::setActiveProjectPackagePath(const QString &packagePath) {
    const QString cleaned = packagePath.trimmed();
    if (m_activeProjectPackagePath == cleaned)
        return;
    m_activeProjectPackagePath = cleaned;
    emit exportCacheChanged();
}

qint64 AppSettingsController::clearOtherProjectsExportCache(const QString &currentPackagePath) {
    const QString pkg =
        currentPackagePath.trimmed().isEmpty() ? m_activeProjectPackagePath : currentPackagePath.trimmed();
    const QString keepTag = PreparedVideoCache::projectTagForPackage(pkg);
    PreparedVideoCache cache(resolvedExportCacheRoot());
    const qint64 freed = cache.clearOtherProjects(keepTag);
    refreshExportCacheUsage();
    return freed;
}

bool AppSettingsController::hasCustomShortcuts() const {
    return m_preferences && !m_preferences->customShortcuts().isEmpty();
}

void AppSettingsController::setSettingsWindowOpen(bool open) {
    if (m_settingsWindowOpen == open)
        return;
    m_settingsWindowOpen = open;
    emit changed();
}

void AppSettingsController::setCustomShortcut(const QString &actionId, const QString &keySequence) {
    if (!m_preferences || actionId.trimmed().isEmpty())
        return;
    m_preferences->setCustomShortcut(actionId, keySequence);
    emit changed();
}

void AppSettingsController::resetCustomShortcut(const QString &actionId) {
    if (!m_preferences || actionId.trimmed().isEmpty())
        return;
    m_preferences->resetCustomShortcut(actionId);
    emit changed();
}

void AppSettingsController::resetAllCustomShortcuts() {
    if (!m_preferences)
        return;
    m_preferences->resetAllCustomShortcuts();
    emit changed();
}

QString AppSettingsController::shortcutForAction(const QString &actionId,
                                                 const QString &fallback) const {
    const QString custom = m_preferences ? m_preferences->customShortcut(actionId, QString{}) : QString{};
    if (!custom.isEmpty())
        return custom;
    if (!fallback.isEmpty())
        return fallback;
    for (const QVariant &groupVar : shortcutGroups()) {
        for (const QVariant &itemVar : groupVar.toMap().value(QStringLiteral("items")).toList()) {
            const QVariantMap item = itemVar.toMap();
            if (item.value(QStringLiteral("id")).toString() == actionId)
                return item.value(QStringLiteral("keys")).toString();
        }
    }
    return fallback;
}

QVariantList AppSettingsController::shortcutGroups() const {
    const QVariantMap custom = m_preferences ? m_preferences->customShortcuts() : QVariantMap{};
    auto item = [&custom](const char *id, const char *action, const char *defaultKeys,
                          const char *note = "", bool editable = true) -> QVariantMap {
        const QString idStr = QString::fromLatin1(id);
        const QString defStr = QString::fromUtf8(defaultKeys);
        const QString overrideStr = custom.value(idStr).toString().trimmed();
        const bool isCustom = editable && !overrideStr.isEmpty() && overrideStr != defStr;
        return {
            {QStringLiteral("id"), idStr},
            {QStringLiteral("action"), QString::fromUtf8(action)},
            {QStringLiteral("keys"), isCustom ? overrideStr : defStr},
            {QStringLiteral("defaultKeys"), defStr},
            {QStringLiteral("isCustom"), isCustom},
            {QStringLiteral("editable"), editable},
            {QStringLiteral("note"), QString::fromUtf8(note)},
        };
    };
    auto group = [](const char *id, const char *title, QVariantList items) -> QVariantMap {
        return {
            {QStringLiteral("id"), QString::fromUtf8(id)},
            {QStringLiteral("title"), QString::fromUtf8(title)},
            {QStringLiteral("items"), std::move(items)},
        };
    };
    return {
        group("recording", "录制与全局", {
            item("record.toggle", "开始 / 停止录制", "Alt + Shift + R", "全局热键", true),
            item("record.marker", "录制中标记重点", "Ctrl + Shift + M", "在时间轴写入标记点", true),
            item("record.escape", "退出选区 / 隐藏浮窗", "Esc", "", false),
        }),
        group("timeline", "编辑与时间轴", {
            item("editor.togglePlayback", "播放 / 暂停", "Space", "", true),
            item("editor.stepFrame", "上一帧 / 下一帧", "Left / Right", "", false),
            item("editor.split", "在播放头处切分", "S", "", true),
            item("editor.undo", "撤销", "Ctrl + Z", "", false),
            item("editor.redo", "重做", "Ctrl + Y", "", false),
            item("editor.copy", "复制选中片段", "Ctrl + C", "", false),
            item("editor.paste", "粘贴片段", "Ctrl + V", "", false),
            item("editor.pasteAttributes", "选择性粘贴属性", "Ctrl + Shift + V", "支持多选同类片段", true),
            item("editor.delete", "删除选中片段", "Delete", "", true),
            item("editor.zoomTimeline", "放大 / 缩小时间轴", "Ctrl + = / Ctrl + -", "", false),
            item("editor.fitTimeline", "适配整个时间轴", "Ctrl + 0", "", true),
        }),
        group("canvas", "画布与导出", {
            item("canvas.zoom", "缩放预览画布", "Ctrl + Wheel", "", false),
            item("canvas.reset", "重置画布视图", "Shift + 0", "", true),
            item("editor.export", "打开导出面板", "Ctrl + E", "", true),
            item("editor.toggleAi", "打开 AI 助手", "Ctrl + Shift + A", "", true),
        }),
        group("window", "项目与窗口", {
            item("window.newRecording", "新建录制", "Ctrl + N", "", true),
            item("window.save", "保存项目", "Ctrl + S", "", false),
            item("window.shortcuts", "快捷键设置", "Ctrl + /", "", false),
            item("window.settings", "打开设置", "Ctrl + ,", "", false),
            item("window.close", "关闭当前窗口", "Ctrl + W", "", false),
        }),
    };
}

void AppSettingsController::playExportCompletionSound() {
#ifdef Q_OS_WIN
    if (!PlaySoundW(L"Notification.Default", nullptr, SND_ALIAS | SND_ASYNC | SND_NODEFAULT))
        PlaySoundW(L"SystemAsterisk", nullptr, SND_ALIAS | SND_ASYNC | SND_NODEFAULT);
#endif
}
} // namespace dogsc
