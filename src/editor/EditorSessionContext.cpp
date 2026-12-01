#include "EditorSessionContext.h"
#include <QDir>
#include <QFileInfo>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#endif
namespace dogsc {
EditorMediaFileVersion EditorMediaFileVersion::read(const QString &path) {
    EditorMediaFileVersion result;
    result.standardizedPath = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    QFileInfo info(result.standardizedPath);
    if (info.exists()) {
        result.fileSize = static_cast<quint64>(info.size());
        result.modificationDate = info.lastModified().toUTC();
    }
#ifdef Q_OS_WIN
    const auto native = QDir::toNativeSeparators(result.standardizedPath);
    const auto handle = CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()), FILE_READ_ATTRIBUTES,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
        BY_HANDLE_FILE_INFORMATION attributes{};
        if (GetFileInformationByHandle(handle, &attributes)) {
            result.fileSystemNumber = attributes.dwVolumeSerialNumber;
            result.fileNumber =
                (quint64(attributes.nFileIndexHigh) << 32) | attributes.nFileIndexLow;
        }
        CloseHandle(handle);
    }
#endif
    return result;
}
std::optional<EditorMediaInput> EditorMediaInput::fromPath(const QString &path) {
    if (path.isEmpty())
        return {};
    auto version = EditorMediaFileVersion::read(path);
    return EditorMediaInput{version.standardizedPath, std::move(version)};
}
EditorProjectIdentity::EditorProjectIdentity(const QString &path) {
    if (!path.isEmpty())
        packageTitle = QFileInfo(path).completeBaseName().trimmed();
}
QString EditorProjectIdentity::displayTitle(const QString &title) const {
    const auto authored = title.trimmed();
    if (!authored.isEmpty() && authored != "未命名录制")
        return authored;
    return !packageTitle.isEmpty() ? packageTitle
           : authored.isEmpty()    ? QString("未命名录制")
                                   : authored;
}
QString EditorWallpaperResolver::resolve(const QString &relative) const {
    return session ? ProjectStore::resolve(relative, *session) : QString{};
}
QString EditorWallpaperResolver::resolve(const BackgroundSource &source) const {
    using K = BackgroundSource::Kind;
    switch (source.kind) {
    case K::projectImage:
    case K::projectVideo:
        return resolve(source.value);
    case K::systemImage:
    case K::systemVideo:
        return QFileInfo::exists(source.value) ? source.value : QString{};
    default:
        return {};
    }
}
} // namespace dogsc
