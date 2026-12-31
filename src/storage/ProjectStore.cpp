#include "ProjectStore.h"
#include "core/JsonContract.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStorageInfo>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#endif
namespace dogsc {
namespace {
class FutureProjectVersion : public std::invalid_argument {
  public:
    explicit FutureProjectVersion(qint64 version)
        : std::invalid_argument(
              QString("项目版本 %1 来自更新的应用；为避免损坏项目已停止打开或写入。")
                  .arg(version)
                  .toStdString()) {}
};
[[noreturn]] void fail(const QString &message) {
    throw std::runtime_error(message.toStdString());
}
QString pathKey(QString path) {
    path = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef Q_OS_WIN
    path = path.toCaseFolded();
#endif
    return path;
}
QString joined(const QString &root, const QString &child) {
    return QDir(root).filePath(child);
}
bool inside(const QString &child, const QString &root) {
    const QString r = pathKey(root);
    const QString prefix = r.endsWith(QLatin1Char('/')) ? r : (r + QLatin1Char('/'));
    return pathKey(child).startsWith(prefix);
}
void mkdir(const QString &path) {
    if (!QDir().mkpath(path))
        fail("无法创建目录：" + path);
}
QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        fail(file.errorString() + "：" + path);
    auto bytes = file.readAll();
    if (file.error() != QFileDevice::NoError)
        fail(file.errorString());
    return bytes;
}
void atomicWrite(const QString &path, const QByteArray &bytes) {
    QString lastError;
    for (int attempt = 0; attempt < 5; ++attempt) {
        QSaveFile file(path);
        file.setDirectWriteFallback(false);
        if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() &&
            file.commit()) {
            return;
        }
        lastError = file.errorString();
        QThread::msleep(25u * static_cast<unsigned long>(attempt + 1));
    }
    fail(lastError + "：" + path);
}
QJsonObject object(const QByteArray &bytes) {
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject())
        fail("项目 JSON 无效：" + error.errorString());
    return doc.object();
}
RecorderProject decode(const QByteArray &bytes) {
    auto project = RecorderProject::decode(object(bytes));
    validateProject(project);
    return project;
}
bool validRelative(const QString &path) {
    if (path.isEmpty() || path.contains('\\') || path.contains(':') || path.contains(QChar(0)) ||
        QDir::isAbsolutePath(path))
        return false;
    for (const auto &component : path.split('/'))
        if (component == "..")
            return false;
    return true;
}
void publish(const QString &staged, const QString &destination, bool replace = true) {
    if (!replace && QFileInfo::exists(destination))
        fail("目标文件已存在：" + destination);
    QString err;
    if (!ProjectStore::replaceFileAtomically(staged, destination, &err))
        fail(err.isEmpty() ? ("无法原子发布文件：" + destination) : err);
}
std::mutex g_pendingStagingMutex;
std::condition_variable g_pendingStagingCv;
int g_pendingStagingCount = 0;

qint64 directorySizeBytes(const QString &dirPath) {
    qint64 total = 0;
    QDirIterator it(dirPath, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}

bool copyDirectoryRecursively(const QString &srcDir, const QString &dstDir, QString *errOut) {
    if (!QDir().mkpath(dstDir)) {
        if (errOut) *errOut = QStringLiteral("无法创建目录：") + dstDir;
        return false;
    }
    QDir dir(srcDir);
    const auto entries = dir.entryInfoList(
        QDir::Dirs | QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const auto &entry : entries) {
        if (entry.isSymLink())
            continue;
        const QString name = entry.fileName();
        if (name.compare(QStringLiteral(".dogsc.lock"), Qt::CaseInsensitive) == 0)
            continue;
        const QString target = QDir(dstDir).filePath(name);
        if (entry.isDir()) {
            if (!copyDirectoryRecursively(entry.absoluteFilePath(), target, errOut))
                return false;
        } else {
            if (!QFile::copy(entry.absoluteFilePath(), target)) {
                if (errOut) *errOut = QStringLiteral("无法复制文件：") + entry.absoluteFilePath();
                return false;
            }
        }
    }
    return true;
}

bool renameDirWithRetry(const QString &from, const QString &to, bool *crossDevice = nullptr,
                        unsigned long *winErrOut = nullptr) {
    if (crossDevice)
        *crossDevice = false;
    if (winErrOut)
        *winErrOut = 0;
#ifdef Q_OS_WIN
    const auto srcW = QDir::toNativeSeparators(from).toStdWString();
    const auto dstW = QDir::toNativeSeparators(to).toStdWString();
    DWORD lastErr = ERROR_SUCCESS;
    for (int attempt = 0; attempt < 10; ++attempt) {
        if (MoveFileExW(srcW.c_str(), dstW.c_str(), MOVEFILE_WRITE_THROUGH))
            return true;
        lastErr = GetLastError();
        if (lastErr == ERROR_NOT_SAME_DEVICE) {
            if (crossDevice)
                *crossDevice = true;
            if (winErrOut)
                *winErrOut = lastErr;
            return false;
        }
        if (lastErr != ERROR_SHARING_VIOLATION && lastErr != ERROR_ACCESS_DENIED &&
            lastErr != ERROR_LOCK_VIOLATION) {
            break;
        }
        QThread::msleep(std::min<unsigned long>(200u, 40u * static_cast<unsigned long>(attempt + 1)));
    }
    if (winErrOut)
        *winErrOut = lastErr;
    return false;
#else
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (QDir().rename(from, to))
            return true;
        QThread::msleep(40u * static_cast<unsigned long>(attempt + 1));
    }
    if (crossDevice)
        *crossDevice = true;
    return false;
#endif
}

bool moveToTrashWithRetry(const QString &path) {
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (!QFileInfo::exists(path) || QFile::moveToTrash(path))
            return true;
        QThread::msleep(40u * static_cast<unsigned long>(attempt + 1));
    }
    return false;
}

void removeDirBestEffortWithRetry(const QString &path) {
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (!QFileInfo::exists(path) || QDir(path).removeRecursively())
            return;
        QThread::msleep(40u * static_cast<unsigned long>(attempt + 1));
    }
}
QString uniquePackage(const QString &folder, const QString &base) {
    auto path = joined(folder, base + ".dogscproject");
    int suffix = 2;
    while (QFileInfo::exists(path))
        path = joined(folder, base + "-" + QString::number(suffix++) + ".dogscproject");
    return path;
}
QJsonObject encodePointer(const PointerEvent &event) {
    if (!std::isfinite(event.time) || !std::isfinite(event.location.x()) ||
        !std::isfinite(event.location.y()))
        fail("光标事件包含非有限数值。");
    static const QStringList kinds{"move", "leftClick", "rightClick", "key_typing",
                                   "key_shortcut"},
        modifiers{"command", "option", "control", "shift", "capsLock", "function"};
    if (!kinds.contains(event.kind))
        fail("光标事件类型无效。");
    QJsonArray values;
    for (const auto &m : event.modifiers) {
        if (!modifiers.contains(m))
            fail("光标修饰键无效。");
        values.push_back(m);
    }
    QJsonObject value{
        {"time", event.time},
        {"location", QJsonObject{{"x", event.location.x()}, {"y", event.location.y()}}},
        {"kind", event.kind},
        {"modifiers", values}};
    if (!event.cursorAsset.isEmpty())
        value["cursorAssetID"] = event.cursorAsset;
    if (event.kind == QLatin1String("key_shortcut") && !event.keyboardShortcut.trimmed().isEmpty())
        value["keyboardShortcut"] = event.keyboardShortcut.trimmed();
    return value;
}
QVector<PointerEvent> readPointers(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        fail(file.errorString());
    QVector<PointerEvent> events;
    while (!file.atEnd()) {
        const auto rawLine = file.readLine();
        const bool hasNewline = rawLine.endsWith('\n');
        const auto line = rawLine.trimmed();
        if (line.isEmpty())
            continue;
        try {
            const auto o = object(line);
            PointerEvent event;
            event.time = json::requiredNumber(o, "time");
            const auto point = json::object(o, "location");
            event.location = {json::requiredNumber(point, "x"), json::requiredNumber(point, "y")};
            event.kind = json::requiredString(o, "kind");
            if (json::present(o, "modifiers"))
                for (const auto &m : json::array(o, "modifiers")) {
                    if (!m.isString())
                        fail("光标修饰键类型无效。");
                    event.modifiers.push_back(m.toString());
                }
            if (json::present(o, "cursorAssetID"))
                event.cursorAsset = json::requiredString(o, "cursorAssetID");
            if (event.kind == QLatin1String("key_shortcut") && json::present(o, "keyboardShortcut"))
                event.keyboardShortcut = json::requiredString(o, "keyboardShortcut").trimmed();
            (void)encodePointer(event);
            events.push_back(event);
        } catch (const std::exception &) {
            // Only tolerate an unterminated partial JSONL line left at EOF by a mid-write crash;
            // complete newline-terminated corrupt or schema-invalid lines must still report errors.
            if (!hasNewline && file.atEnd())
                break;
            throw;
        }
    }
    if (file.error() != QFileDevice::NoError)
        fail(file.errorString());
    return events;
}
QString stageWithTimeout(ProjectRepository::Stage stage, RecorderProject project,
                         RecordingSession session, std::chrono::milliseconds timeout,
                         std::function<void(const QString &)> cleanup) {
    struct Gate {
        std::mutex mutex;
        std::condition_variable wake;
        bool resolved = false, abandoned = false;
        QString path;
        std::exception_ptr error;
    };
    auto gate = std::make_shared<Gate>();
    {
        std::lock_guard pendingLock(g_pendingStagingMutex);
        ++g_pendingStagingCount;
    }
    std::thread([gate, cleanup = std::move(cleanup), stage = std::move(stage),
                 project = std::move(project), session = std::move(session)] {
        struct PendingGuard {
            ~PendingGuard() {
                {
                    std::lock_guard pendingLock(g_pendingStagingMutex);
                    --g_pendingStagingCount;
                }
                g_pendingStagingCv.notify_all();
            }
        } pendingGuard;
        QString path;
        std::exception_ptr error;
        try {
            path = stage(project, session);
        } catch (...) {
            error = std::current_exception();
        }
        std::unique_lock lock(gate->mutex);
        if (gate->abandoned) {
            lock.unlock();
            if (!path.isEmpty())
                cleanup(path);
            return;
        }
        gate->path = std::move(path);
        gate->error = error;
        gate->resolved = true;
        lock.unlock();
        gate->wake.notify_one();
    }).detach();
    std::unique_lock lock(gate->mutex);
    if (!gate->wake.wait_for(lock, timeout, [&] { return gate->resolved; })) {
        gate->abandoned = true;
        fail("项目文件写入超时，已终止本次保存；素材文件不会受影响。");
    }
    if (gate->error)
        std::rethrow_exception(gate->error);
    return gate->path;
}
} // namespace
RecordingSession::RecordingSession(QString path)
    : packagePath(QDir::cleanPath(QFileInfo(path).absoluteFilePath())) {}
QString RecordingSession::recordingPath(const QString &relative) const {
    return joined(packagePath, relative);
}
QString RecordingSession::screenRecordingPath() const {
    return recordingPath("media/screen-0001.mp4");
}
QString RecordingSession::deviceRecordingPath() const {
    return recordingPath("media/device-0001.mov");
}
QString RecordingSession::cameraRecordingPath() const {
    return recordingPath("media/camera-0001.mov");
}
QString RecordingSession::microphoneRecordingPath() const {
    return recordingPath("media/microphone.m4a");
}
QString RecordingSession::pointerEventsPath() const {
    return recordingPath("events/pointer.jsonl");
}
QString RecordingSession::recoveryManifestPath() const {
    return recordingPath("recovery/manifest.json");
}
QString RecordingSession::recordingDiagnosticsPath() const {
    return recordingPath("recovery/recording-performance.jsonl");
}
bool ProjectStore::replaceFileAtomically(const QString &sourcePath, const QString &destinationPath,
                                         QString *errorMessage) {
#ifdef Q_OS_WIN
    const auto from = QDir::toNativeSeparators(sourcePath).toStdWString();
    const auto to = QDir::toNativeSeparators(destinationPath).toStdWString();
    DWORD lastErr = ERROR_SUCCESS;
    for (int attempt = 0; attempt < 8; ++attempt) {
        const BOOL ok = MoveFileExW(from.c_str(), to.c_str(),
                                    MOVEFILE_WRITE_THROUGH | MOVEFILE_REPLACE_EXISTING);
        if (ok)
            return true;
        lastErr = GetLastError();
        if (lastErr != ERROR_SHARING_VIOLATION && lastErr != ERROR_ACCESS_DENIED &&
            lastErr != ERROR_LOCK_VIOLATION) {
            break;
        }
        QThread::msleep(25u * static_cast<unsigned long>(attempt + 1));
    }
    if (errorMessage)
        *errorMessage = QStringLiteral("无法原子发布文件（Windows 错误 %1）：%2")
                            .arg(lastErr)
                            .arg(destinationPath);
    return false;
#else
    if (QFileInfo::exists(destinationPath)) {
        QFile src(sourcePath);
        if (!src.open(QIODevice::ReadOnly)) {
            if (errorMessage) *errorMessage = src.errorString();
            return false;
        }
        const QByteArray bytes = src.readAll();
        src.close();
        QSaveFile dst(destinationPath);
        dst.setDirectWriteFallback(false);
        if (!dst.open(QIODevice::WriteOnly) || dst.write(bytes) != bytes.size() || !dst.commit()) {
            if (errorMessage) *errorMessage = dst.errorString();
            return false;
        }
        QFile::remove(sourcePath);
        return true;
    }
    if (!QFile::rename(sourcePath, destinationPath)) {
        if (errorMessage) *errorMessage = QStringLiteral("无法发布文件：") + destinationPath;
        return false;
    }
    return true;
#endif
}

std::unique_ptr<QLockFile> ProjectStore::acquirePackageLock(const QString &packagePath,
                                                            int timeoutMs, QString *errorMessage) {
    if (packagePath.isEmpty() || !QFileInfo(packagePath).isDir())
        return nullptr;
    auto lock = std::make_unique<QLockFile>(joined(packagePath, QStringLiteral(".dogsc.lock")));
    lock->setStaleLockTime(60 * 60 * 1000);
    if (!lock->tryLock(timeoutMs)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("项目正被其他窗口或进程占用：%1").arg(packagePath);
        return nullptr;
    }
    return lock;
}

void ProjectStore::waitForPendingStaging(std::chrono::milliseconds timeout) {
    std::unique_lock lock(g_pendingStagingMutex);
    g_pendingStagingCv.wait_for(lock, timeout, [] { return g_pendingStagingCount == 0; });
}

QString ProjectStore::sanitizedPackageBaseName(QString title) {
    const QString invalid = "/:\\?%*|\"<>";
    for (auto &ch : title)
        if (invalid.contains(ch) || ch.unicode() < 32)
            ch = '-';
    title = title.trimmed();
    if (title.size() > 80)
        title = title.left(80).trimmed();
    while (title.endsWith('.') || title.endsWith(' '))
        title.chop(1);
    const auto first = title.section('.', 0, 0).toUpper();
    static const QStringList reserved{
        "CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7",
        "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    if (reserved.contains(first))
        title.prepend('_');
    return title;
}
RecordingSession ProjectStore::createSession(const QString &folder, QString title, QDateTime date) {
    title = sanitizedPackageBaseName(title);
    if (title.isEmpty())
        title = "录屏-" + date.toString("yyyy-MM-dd-HH-mm-ss");
    RecordingSession session(uniquePackage(folder, title));
    for (const auto &name : {"media", "events", "recovery"})
        mkdir(session.recordingPath(name));
    return session;
}
QString ProjectStore::automaticSaveDestination(const QString &folder, const RecorderProject &p,
                                               const RecordingSession &s) {
    mkdir(folder);
    auto title = p.title.trimmed();
    if (title.isEmpty() || title == "未命名录制")
        title = QFileInfo(s.packagePath).completeBaseName();
    title = sanitizedPackageBaseName(title);
    if (title.isEmpty())
        title = QFileInfo(s.packagePath).completeBaseName();
    return uniquePackage(folder, title);
}
RecordingSession ProjectStore::moveSession(const RecordingSession &s, QString destination) {
    if (!destination.endsWith(".dogscproject", Qt::CaseInsensitive))
        destination += ".dogscproject";
    destination = QFileInfo(destination).absoluteFilePath();
    if (pathKey(destination) == pathKey(s.packagePath))
        return s;
    if (inside(destination, s.packagePath) || inside(s.packagePath, destination))
        fail("项目移动路径不能互相包含。");
    waitForPendingStaging(std::chrono::milliseconds(1500));
    const QString destParent = QFileInfo(destination).absolutePath();
    mkdir(destParent);

    const auto failSameVolumeRename = [&](unsigned long winErr) {
#ifdef Q_OS_WIN
        if (winErr == ERROR_SHARING_VIOLATION || winErr == ERROR_ACCESS_DENIED ||
            winErr == ERROR_LOCK_VIOLATION) {
            fail("项目目录正被其他程序占用，无法移动。");
        }
#else
        Q_UNUSED(winErr);
#endif
        fail("无法移动项目包：" + destination);
    };

    bool crossDevice = false;
    unsigned long winErr = 0;
    // Fast path: destination does not exist and same-volume rename succeeds.
    if (!QFileInfo::exists(destination)) {
        if (renameDirWithRetry(s.packagePath, destination, &crossDevice, &winErr))
            return RecordingSession(destination);
        if (!crossDevice)
            failSameVolumeRename(winErr);
    }

    // Stage into destination's parent directory first so existing destination is never deleted before move succeeds.
    const QString staging =
        joined(destParent, QStringLiteral(".dogsc-move-%1.tmp")
                               .arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(12)));
    bool movedViaRename = false;
    if (!crossDevice) {
        movedViaRename = renameDirWithRetry(s.packagePath, staging, &crossDevice, &winErr);
        if (!movedViaRename && !crossDevice)
            failSameVolumeRename(winErr);
    }
    if (!movedViaRename) {
        const qint64 needed = directorySizeBytes(s.packagePath);
        const QStorageInfo storage(destParent);
        if (storage.isValid() && storage.bytesAvailable() >= 0 &&
            storage.bytesAvailable() < needed + (16LL * 1024 * 1024)) {
            fail("目标磁盘可用空间不足，无法移动项目包。");
        }
        QString copyErr;
        if (!copyDirectoryRecursively(s.packagePath, staging, &copyErr)) {
            removeDirBestEffortWithRetry(staging);
            fail(copyErr.isEmpty() ? ("无法跨卷复制项目包：" + destination) : copyErr);
        }
    }

    if (QFileInfo::exists(destination) && !moveToTrashWithRetry(destination)) {
        if (movedViaRename)
            renameDirWithRetry(staging, s.packagePath);
        else
            removeDirBestEffortWithRetry(staging);
        fail("无法将现有目标项目移到回收站。");
    }
    if (!renameDirWithRetry(staging, destination)) {
        if (movedViaRename)
            renameDirWithRetry(staging, s.packagePath);
        else
            removeDirBestEffortWithRetry(staging);
        fail("无法移动项目包：" + destination);
    }
    if (!movedViaRename)
        removeDirBestEffortWithRetry(s.packagePath);
    return RecordingSession(destination);
}
QString ProjectStore::stageProject(const RecorderProject &p, const RecordingSession &s) {
    validateProject(p);
    const auto path = s.recordingPath(
        ".project-save-" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".json.tmp");
    atomicWrite(path, QJsonDocument(p.encode()).toJson(QJsonDocument::Indented));
    return path;
}
void ProjectStore::commitStagedProject(const QString &path, const RecordingSession &s) {
    const QFileInfo staged(path);
    if (pathKey(staged.absolutePath()) != pathKey(s.packagePath) ||
        !staged.fileName().startsWith(".project-save-") ||
        !staged.fileName().endsWith(".json.tmp") || staged.isSymLink())
        fail("项目暂存文件路径无效。");
    // Check the complete incoming revision before publishing, including after a worker timeout.
    (void)decode(read(path));
    const auto destination = s.recordingPath("project.json");
    std::optional<QByteArray> goodPrevious;
    try {
        auto bytes = read(destination);
        (void)decode(bytes);
        goodPrevious = bytes;
    } catch (const std::exception &) {
    }
    if (goodPrevious)
        atomicWrite(s.recordingPath("project.previous.json"), *goodPrevious);
    publish(path, destination);
}
void ProjectStore::discardStagedProject(const QString &path) noexcept {
    QFile::remove(path);
}
void ProjectStore::saveProject(const RecorderProject &p, const RecordingSession &s) {
    const auto path = stageProject(p, s);
    try {
        commitStagedProject(path, s);
    } catch (...) {
        discardStagedProject(path);
        throw;
    }
}
ProjectLoadResult ProjectStore::loadProject(const QString &path) {
    const RecordingSession session(path);
    std::exception_ptr primary;
    try {
        const auto bytes = read(session.recordingPath("project.json"));
        qint64 version = 1;
        try {
            version = json::requiredInteger(object(bytes), "version");
        } catch (const std::exception &) {
        }
        if (version > currentProjectVersion) {
            // Future schema is not corruption; never expose a fallback for autosave to overwrite
            // it.
            throw FutureProjectVersion(version);
        }
        if (version < currentProjectVersion) {
            const auto backup =
                session.recordingPath(QString("project-v%1-before-migration.json").arg(version));
            if (!QFileInfo::exists(backup)) {
                const auto temp = session.recordingPath(
                    ".migration-backup-" + QUuid::createUuid().toString(QUuid::WithoutBraces) +
                    ".tmp");
                atomicWrite(temp, bytes);
                try {
                    publish(temp, backup, false);
                } catch (...) {
                    QFile::remove(temp);
                    if (!QFileInfo::exists(backup))
                        throw;
                }
            }
        }
        return {decode(bytes), session, false};
    } catch (const FutureProjectVersion &) {
        throw;
    } catch (...) {
        primary = std::current_exception();
    }
    try {
        return {decode(read(session.recordingPath("project.previous.json"))), session, true};
    } catch (...) {
        std::rethrow_exception(primary);
    }
}
QString ProjectStore::resolve(const QString &relative, const RecordingSession &s) {
    if (!validRelative(relative))
        return {};
    const auto root = QFileInfo(s.packagePath).canonicalFilePath();
    const auto candidate = QFileInfo(s.recordingPath(relative)).canonicalFilePath();
    return !root.isEmpty() && !candidate.isEmpty() && inside(candidate, root) ? candidate
                                                                              : QString{};
}
QString ProjectStore::relocatedRelativePath(const QString &stale, const RecordingSession &s,
                                            const QStringList &directories) {
    if (!resolve(stale, s).isEmpty())
        return stale;
    const auto filename = QFileInfo(stale).fileName();
    if (filename.isEmpty() || filename == "." || filename == "..")
        return {};
    QSet<QString> matches;
    for (const auto &directory : directories) {
        if (directory.isEmpty() || directory.contains('/') || directory.contains('\\') ||
            directory.contains(':') || directory == "." || directory == "..")
            continue;
        const auto root = resolve(directory, s);
        if (root.isEmpty())
            continue;
        QDirIterator it(root, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            const auto info = it.fileInfo();
#ifdef Q_OS_WIN
            const bool nameMatches =
                info.fileName().compare(filename, Qt::CaseInsensitive) == 0;
#else
            const bool nameMatches = info.fileName() == filename;
#endif
            if (!nameMatches || info.isSymLink() || !info.isFile())
                continue;
            const auto relative = QDir(s.packagePath).relativeFilePath(info.absoluteFilePath());
            if (resolve(relative, s).isEmpty())
                continue;
            matches.insert(relative);
            if (matches.size() > 1)
                return {};
        }
    }
    return matches.isEmpty() ? QString{} : *matches.cbegin();
}
ImportedProjectAsset ProjectStore::importAsset(const QString &source, const QString &prefix,
                                               const RecordingSession &s) {
    if (!QStringList{"wallpaper", "background-video", "overlay"}.contains(prefix))
        fail("素材类型无效。");
    const QFileInfo srcInfo(source);
    if (!srcInfo.exists() || !srcInfo.isFile())
        fail("项目素材文件不存在：" + source);
    const auto assets = s.recordingPath("assets");
    mkdir(assets);
    const QStorageInfo storage(assets);
    if (storage.isValid() && storage.bytesAvailable() >= 0 &&
        storage.bytesAvailable() < srcInfo.size() + (1024LL * 1024)) {
        fail("目标磁盘可用空间不足，无法导入素材。");
    }
    auto extension = srcInfo.suffix().toLower();
    if (extension.isEmpty())
        extension = "png";
    const auto filename =
        prefix + "-" + QUuid::createUuid().toString(QUuid::WithoutBraces) + "." + extension;
    const auto destination = joined(assets, filename);
    const auto tempDest =
        joined(assets, QStringLiteral(".asset-%1.tmp")
                           .arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(12)));
    if (!QFile::copy(source, tempDest)) {
        QFile::remove(tempDest);
        fail("无法复制项目素材：" + source);
    }
    QString err;
    if (!replaceFileAtomically(tempDest, destination, &err)) {
        QFile::remove(tempDest);
        fail(err.isEmpty() ? ("无法发布项目素材：" + destination) : err);
    }
    return {"assets/" + filename, destination};
}
ImportedProjectAsset ProjectStore::importOverlay(const QByteArray &bytes, QString extension,
                                                 const RecordingSession &s) {
    mkdir(s.recordingPath("assets"));
    extension = extension.toLower() == "jpg" ? "jpg" : "png";
    const auto name =
        "overlay-" + QUuid::createUuid().toString(QUuid::WithoutBraces) + "." + extension;
    const auto relative = "assets/" + name;
    const auto path = s.recordingPath(relative);
    atomicWrite(path, bytes);
    return {relative, path};
}
void ProjectStore::discardImportedAsset(const ImportedProjectAsset &a, const RecordingSession &s) {
    const auto parts = a.relativePath.split('/');
    if (!validRelative(a.relativePath) || parts.size() != 2 || parts[0] != "assets" ||
        pathKey(s.recordingPath(a.relativePath)) != pathKey(a.path))
        fail("项目素材的回滚路径无效。");
    const auto assets = resolve("assets", s), target = resolve(a.relativePath, s);
    if (target.isEmpty()) {
        if (QFileInfo::exists(a.path))
            fail("项目素材的回滚路径无效。");
        return;
    }
    if (assets.isEmpty() || pathKey(QFileInfo(target).absolutePath()) != pathKey(assets))
        fail("项目素材的回滚路径无效。");
    if (!QFile::remove(target))
        fail("无法回滚导入的项目素材。");
}
void ProjectStore::savePointerEvents(const QVector<PointerEvent> &events, const RecordingSession &s,
                                     const std::function<bool()> &cancelled) {
    mkdir(QFileInfo(s.pointerEventsPath()).absolutePath());
    QSaveFile file(s.pointerEventsPath());
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        fail(file.errorString());
    QByteArray buffer;
    buffer.reserve(1049600);
    for (qsizetype i = 0; i < events.size(); ++i) {
        if (i % 4096 == 0 && cancelled())
            fail("光标保存已取消。");
        buffer += QJsonDocument(encodePointer(events[i])).toJson(QJsonDocument::Compact);
        buffer += '\n';
        if (buffer.size() >= 1048576) {
            if (file.write(buffer) != buffer.size())
                fail(file.errorString());
            buffer.clear();
        }
    }
    if (cancelled())
        fail("光标保存已取消。");
    if (file.write(buffer) != buffer.size() || !file.commit())
        fail(file.errorString());
}
QVector<PointerEvent> ProjectStore::loadPointerEvents(const RecordingSession &s) {
    return QFileInfo::exists(s.pointerEventsPath()) ? readPointers(s.pointerEventsPath())
                                                    : QVector<PointerEvent>{};
}
QVector<PointerEvent> ProjectStore::loadPointerEvents(const RecorderProject &p,
                                                      const RecordingSession &s) {
    if (!p.media || !p.media->pointerEvents)
        return {};
    const auto path = resolve(p.media->pointerEvents->relativePath, s);
    if (path.isEmpty())
        fail("光标素材文件不存在。");
    return readPointers(path);
}
ProjectRepository::ProjectRepository(Stage stage, std::chrono::milliseconds timeout)
    : m_stage(std::move(stage)), m_timeout(timeout) {}
std::optional<ProjectSaveReceipt> ProjectRepository::save(const RecorderProject &p,
                                                          const RecordingSession &s, const QUuid &e,
                                                          qint64 r) {
    return persist(p, s, e, r, nullptr, nullptr);
}
std::optional<ProjectSaveReceipt> ProjectRepository::flush(const RecorderProject &p,
                                                           const RecordingSession &s,
                                                           const QUuid &e, qint64 r) {
    return save(p, s, e, r);
}
ProjectMoveReceipt ProjectRepository::flushAndMove(const RecorderProject &p,
                                                   const RecordingSession &s, const QUuid &e,
                                                   qint64 r, QString destination) {
    RecordingSession moved(s);
    const auto receipt = persist(p, s, e, r, &destination, &moved);
    if (!receipt)
        fail("项目保存会话已经关闭。");
    return {moved, *receipt};
}
void ProjectRepository::invalidate(const QUuid &epoch) {
    QMutexLocker lock(&m_mutex);
    if (!m_invalidated.contains(epoch)) {
        m_invalidated.insert(epoch);
        m_invalidatedOrder.push_back(epoch);
    }
    m_epochs.remove(epoch);
    while (m_invalidatedOrder.size() > 64)
        m_invalidated.remove(m_invalidatedOrder.takeFirst());
}
std::optional<ProjectSaveReceipt>
ProjectRepository::persist(const RecorderProject &p, const RecordingSession &s, const QUuid &epoch,
                           qint64 revision, const QString *destination, RecordingSession *moved) {
    QString active;
    std::shared_ptr<StageLocation> stagingLocation;
    {
        QMutexLocker lock(&m_mutex);
        if (m_invalidated.contains(epoch))
            return std::nullopt;
        auto state = m_epochs.value(epoch);
        const auto requested = pathKey(s.packagePath);
        if (state.packagePath.isEmpty()) {
            state.packagePath = s.packagePath;
            state.knownPaths.insert(requested);
            state.stagingLocation = std::make_shared<StageLocation>(s.packagePath);
        } else if (!state.knownPaths.contains(requested)) {
            if (!QFileInfo::exists(s.packagePath))
                return ProjectSaveReceipt{state.revision, false};
            fail("项目保存会话与当前项目不一致。");
        }
        m_epochs.insert(epoch, state);
        active = state.packagePath;
        stagingLocation = state.stagingLocation;
        if (revision <= state.revision && !destination)
            return ProjectSaveReceipt{state.revision, false};
    }
    const auto discardStage = [stagingLocation, active](const QString &path) {
        ProjectStore::discardStagedProject(path);
        QMutexLocker lock(&stagingLocation->mutex);
        if (pathKey(stagingLocation->path) != pathKey(active))
            ProjectStore::discardStagedProject(
                joined(stagingLocation->path, QFileInfo(path).fileName()));
    };
    QString staged;
    try {
        staged = stageWithTimeout(m_stage, p, RecordingSession(active), m_timeout, discardStage);
    } catch (...) {
        QMutexLocker lock(&m_mutex);
        if (m_invalidated.contains(epoch))
            return std::nullopt;
        if (!QFileInfo::exists(active))
            return ProjectSaveReceipt{m_epochs.value(epoch).revision, false};
        throw;
    }
    QMutexLocker lock(&m_mutex);
    const auto discard = [&] { discardStage(staged); };
    if (m_invalidated.contains(epoch) || !m_epochs.contains(epoch)) {
        discard();
        return std::nullopt;
    }
    auto &current = m_epochs[epoch];
    if (pathKey(current.packagePath) != pathKey(active)) {
        discard();
        if (destination) {
            QMutexLocker locationLock(&current.stagingLocation->mutex);
            *moved = ProjectStore::moveSession(RecordingSession(current.packagePath), *destination);
            current.knownPaths.remove(pathKey(current.packagePath));
            current.packagePath = moved->packagePath;
            current.knownPaths.insert(pathKey(current.packagePath));
            current.stagingLocation->path = current.packagePath;
        }
        return ProjectSaveReceipt{current.revision, false};
    }
    ProjectSaveReceipt receipt{current.revision, false};
    if (revision > current.revision) {
        try {
            ProjectStore::commitStagedProject(staged, RecordingSession(active));
        } catch (...) {
            discard();
            throw;
        }
        current.revision = revision;
        receipt = {revision, true};
    } else
        discard();
    if (destination) {
        QMutexLocker locationLock(&current.stagingLocation->mutex);
        *moved = ProjectStore::moveSession(RecordingSession(active), *destination);
        current.packagePath = moved->packagePath;
        current.stagingLocation->path = current.packagePath;
        current.knownPaths.remove(pathKey(active));
        current.knownPaths.insert(pathKey(moved->packagePath));
    }
    return receipt;
}
namespace RecordingProjectNaming {
QString title(const CaptureConfiguration &configuration, const QDateTime &createdAt) {
    const auto firstNonempty = [](std::initializer_list<std::optional<QString>> values) {
        for (const auto &value : values)
            if (value && !value->trimmed().isEmpty())
                return std::optional(value->trimmed());
        return std::optional<QString>();
    };
    QString source;
    switch (configuration.source) {
    case CaptureSource::display:
        source = QStringLiteral("屏幕");
        break;
    case CaptureSource::window:
        source = firstNonempty({configuration.selectedApplicationName, configuration.windowName})
                     .value_or(QStringLiteral("窗口"));
        break;
    case CaptureSource::area:
        source = QStringLiteral("区域");
        break;
    case CaptureSource::device:
        source = firstNonempty({configuration.deviceName}).value_or(QStringLiteral("iOS 设备"));
        break;
    case CaptureSource::cameraOnly:
        source = firstNonempty({configuration.cameraDeviceName}).value_or(QStringLiteral("摄像头录制"));
        break;
    }
    return source + QStringLiteral(" · ") + createdAt.toString(QStringLiteral("yyyy-MM-dd HH-mm-ss"));
}

bool isAutomaticTitle(const QString &title, const CaptureConfiguration &configuration,
                      const QDateTime &createdAt) {
    return title.trimmed() == RecordingProjectNaming::title(configuration, createdAt);
}
} // namespace RecordingProjectNaming
} // namespace dogsc
