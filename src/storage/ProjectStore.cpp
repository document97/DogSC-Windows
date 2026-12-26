#include "ProjectStore.h"
#include "core/JsonContract.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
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
    return pathKey(child).startsWith(pathKey(root) + "/");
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
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        fail(file.errorString() + "：" + path);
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
#ifdef Q_OS_WIN
    const auto from = QDir::toNativeSeparators(staged), to = QDir::toNativeSeparators(destination);
    if (!MoveFileExW(reinterpret_cast<LPCWSTR>(from.utf16()), reinterpret_cast<LPCWSTR>(to.utf16()),
                     MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0)))
        fail(QString("无法原子发布文件（Windows 错误 %1）：%2")
                 .arg(GetLastError())
                 .arg(destination));
#else
    if (replace && QFileInfo::exists(destination))
        atomicWrite(destination, read(staged));
    else if (!QFile::rename(staged, destination))
        fail("无法发布文件：" + destination);
    if (QFileInfo::exists(staged))
        QFile::remove(staged);
#endif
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
        auto line = file.readLine();
        if (line.isEmpty() || line == "\n")
            continue;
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
    std::thread([gate, cleanup = std::move(cleanup), stage = std::move(stage),
                 project = std::move(project), session = std::move(session)] {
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
QString ProjectStore::sanitizedPackageBaseName(QString title) {
    const QString invalid = "/:\\?%*|\"<>";
    for (auto &ch : title)
        if (invalid.contains(ch) || ch.unicode() < 32)
            ch = '-';
    title = title.trimmed();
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
    mkdir(QFileInfo(destination).absolutePath());
    if (QFileInfo::exists(destination) && !QFile::moveToTrash(destination))
        fail("无法将现有目标项目移到回收站。");
    if (!QDir().rename(s.packagePath, destination))
        fail("无法移动项目包：" + destination);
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
            if (info.fileName() != filename || info.isSymLink() || !info.isFile())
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
    const auto assets = s.recordingPath("assets");
    mkdir(assets);
    auto extension = QFileInfo(source).suffix().toLower();
    if (extension.isEmpty())
        extension = "png";
    const auto filename =
        prefix + "-" + QUuid::createUuid().toString(QUuid::WithoutBraces) + "." + extension;
    const auto destination = joined(assets, filename);
    if (!QFile::copy(source, destination))
        fail("无法复制项目素材：" + source);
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
