#include "SystemWallpaperLibrary.h"
#include "VideoReader.h"
#include "WallpaperImageLoading.h"
#include <QCollator>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QtConcurrent>
#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>
namespace dogsc {
namespace {
using Microsoft::WRL::ComPtr;
using Kind = SystemWallpaperAsset::Kind;
const QSet<QString> &videoExtensions() {
    static const QSet<QString> value{"mov", "mp4", "m4v"};
    return value;
}
const QSet<QString> &imageExtensions() {
    static const QSet<QString> value{"heic", "heif", "jpg", "jpeg", "png", "bmp",
                                     "tif", "tiff", "webp", "jxr"};
    return value;
}
struct ComScope {
    bool owned;
    ComScope() : owned(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {}
    ~ComScope() {
        if (owned)
            CoUninitialize();
    }
};
QString environmentPath(const char *name, const QString &suffix) {
    const auto base = qEnvironmentVariable(name);
    return base.isEmpty() ? QString() : QDir::cleanPath(base + u'/' + suffix);
}
QString normalizedPath(const QString &path) {
    const QFileInfo info(path);
    const auto canonical = info.canonicalFilePath();
    return QDir::cleanPath(canonical.isEmpty() ? info.absoluteFilePath() : canonical);
}
QString kindName(Kind kind) {
    switch (kind) {
    case Kind::current:
        return QStringLiteral("current");
    case Kind::screenSaverVideo:
        return QStringLiteral("screenSaverVideo");
    case Kind::systemImage:
        break;
    }
    return QStringLiteral("systemImage");
}
// Windows stores one artwork per resolution in Web\4K ("img0_3840x2160").
QString strippingResolution(QString stem) {
    static const QRegularExpression resolution(QStringLiteral("_\\d+x\\d+$"));
    return stem.remove(resolution);
}
// The bundled Windows 11 bloom is "img0" (light) and "img19" (dark).
std::optional<QString> knownWindowsVariant(const QString &stem) {
    if (stem.compare(u"img0", Qt::CaseInsensitive) == 0)
        return QStringLiteral("浅色");
    if (stem.compare(u"img19", Qt::CaseInsensitive) == 0)
        return QStringLiteral("深色");
    return std::nullopt;
}
// The folder that names a wallpaper set: Web\Wallpaper\<set>\x.jpg and
// Themes\<theme>\DesktopBackground\x.jpg.
QString familyFolder(const QFileInfo &file) {
    auto directory = file.dir();
    if (directory.dirName().compare(u"DesktopBackground", Qt::CaseInsensitive) == 0)
        directory.cdUp();
    return directory.dirName();
}
WallpaperDescriptor descriptorForFile(const QFileInfo &file, bool isVideo, bool inSetFolder) {
    const auto stem = strippingResolution(file.completeBaseName());
    auto descriptor = SystemWallpaperLibrary::wallpaperDescriptor(stem, isVideo);
    if (const auto known = knownWindowsVariant(stem))
        return {familyFolder(file), *known};
    if (!inSetFolder)
        return descriptor;
    // Inside a set folder every file is one variant of that set; a generic
    // stem ("img13") stays the variant so siblings do not collapse together.
    const bool matchedSuffix = descriptor.variant != u"默认" && descriptor.variant != u"动态";
    return {familyFolder(file), matchedSuffix ? descriptor.variant : descriptor.family};
}
std::optional<QString> readablePath(const QString &path) {
    if (path.isEmpty())
        return std::nullopt;
    const QFileInfo info(path);
    if (!info.isFile() || !info.isReadable())
        return std::nullopt;
    return info.absoluteFilePath();
}
QString currentDesktopFromShell() {
    ComScope com;
    ComPtr<IDesktopWallpaper> wallpaper;
    if (FAILED(CoCreateInstance(__uuidof(DesktopWallpaper), nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(&wallpaper))))
        return {};
    // NSScreen.main: the monitor holding the taskbar is the first device path
    // the shell reports; a per-monitor wallpaper answers for that one.
    UINT count = 0;
    wallpaper->GetMonitorDevicePathCount(&count);
    LPWSTR monitor = nullptr;
    if (count > 0)
        wallpaper->GetMonitorDevicePathAt(0, &monitor);
    LPWSTR path = nullptr;
    QString result;
    if (SUCCEEDED(wallpaper->GetWallpaper(monitor, &path)) && path)
        result = QString::fromWCharArray(path);
    CoTaskMemFree(path);
    CoTaskMemFree(monitor);
    return result;
}
QString registryWallpaperValue() {
    const QSettings desktop(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Desktop"),
                            QSettings::NativeFormat);
    return desktop.value(QStringLiteral("WallPaper")).toString();
}
qint64 fileSize(const QString &path) {
    return QFileInfo(path).size();
}
} // namespace

bool SystemWallpaperAsset::isVideo() const {
    return kind == Kind::screenSaverVideo || SystemWallpaperLibrary::isVideoPath(path);
}

SystemWallpaperRoots SystemWallpaperRoots::windows() {
    SystemWallpaperRoots roots;
    const auto web = environmentPath("WINDIR", QStringLiteral("Web"));
    const auto localThemes = environmentPath("LOCALAPPDATA", QStringLiteral("Microsoft/Windows/Themes"));
    const auto roamingThemes = environmentPath("APPDATA", QStringLiteral("Microsoft/Windows/Themes"));
    if (!web.isEmpty()) {
        roots.imageRoots = {web + QStringLiteral("/Screen")};
        roots.recursiveImageRoots = {web + QStringLiteral("/Wallpaper"),
                                     web + QStringLiteral("/4K/Wallpaper")};
        roots.managedRoots = {web, environmentPath("WINDIR", QStringLiteral("Resources/Themes"))};
    }
    if (!localThemes.isEmpty())
        roots.recursiveImageRoots << localThemes;
    // Installed themes and Store wallpaper packs; neither may be redistributed.
    for (const auto &path : {localThemes, roamingThemes,
                             environmentPath("LOCALAPPDATA", QStringLiteral("Packages"))})
        if (!path.isEmpty())
            roots.managedRoots << path;
    roots.resolvesCurrentDesktop = true;
    return roots;
}

namespace SystemWallpaperLibrary {
bool isVideoPath(const QString &path) {
    return videoExtensions().contains(QFileInfo(path).suffix().toLower());
}

bool isSystemManagedMediaPath(const QString &path, const SystemWallpaperRoots &roots) {
    const auto resolved = normalizedPath(path);
    for (const auto &root : roots.managedRoots) {
        const auto prefix = normalizedPath(root) + u'/';
        if (resolved.startsWith(prefix, Qt::CaseInsensitive))
            return true;
    }
    return false;
}

std::optional<QString> currentDesktopPath() {
    // Solid colours and slideshows report an empty path; the transcoded copy
    // under Themes is what the shell actually paints for a deleted original.
    if (const auto path = readablePath(currentDesktopFromShell()))
        return path;
    if (const auto path = readablePath(registryWallpaperValue()))
        return path;
    const auto transcoded =
        environmentPath("APPDATA", QStringLiteral("Microsoft/Windows/Themes/TranscodedWallpaper"));
    if (!registryWallpaperValue().isEmpty())
        return readablePath(transcoded);
    return std::nullopt;
}

std::optional<BackgroundSource> currentBackgroundSource() {
    const auto path = currentDesktopPath();
    if (!path)
        return std::nullopt;
    BackgroundSource source;
    source.kind = isVideoPath(*path) ? BackgroundSource::Kind::systemVideo
                                     : BackgroundSource::Kind::systemImage;
    source.value = *path;
    return source;
}

SystemWallpaperScanResult scan(const SystemWallpaperRoots &roots) {
    QVector<SystemWallpaperAsset> results;
    QSet<QString> seen;
    const auto append = [&](const QString &path, Kind kind, std::optional<QString> name,
                            std::optional<QString> familyName,
                            std::optional<QString> variantName, bool inSetFolder) {
        const QFileInfo file(normalizedPath(path));
        const auto key = kindName(kind) + u':' + file.absoluteFilePath();
        if (!file.isFile() || !file.isReadable() || seen.contains(key.toLower()))
            return;
        seen.insert(key.toLower());
        const bool video = kind == Kind::screenSaverVideo || isVideoPath(file.filePath());
        const auto descriptor = descriptorForFile(file, video, inSetFolder);
        const auto variant = variantName.value_or(descriptor.variant);
        results.push_back({key, name.value_or(file.completeBaseName()), file.absoluteFilePath(),
                           kind, familyName.value_or(descriptor.family), variant,
                           variantColorRGB(variant)});
    };

    auto currentDesktop = roots.currentDesktop;
    if (!currentDesktop && roots.resolvesCurrentDesktop)
        currentDesktop = currentDesktopPath();
    if (currentDesktop) {
        const QFileInfo file(*currentDesktop);
        const auto descriptor = descriptorForFile(file, isVideoPath(*currentDesktop), false);
        append(*currentDesktop, Kind::current, QStringLiteral("当前桌面 · ") + descriptor.family,
               QStringLiteral("当前桌面"), descriptor.family + QStringLiteral(" · ") + descriptor.variant,
               false);
    }

    // Windows names lock-screen and set images "img100"; the folder is the set.
    for (const auto &root : roots.imageRoots) {
        auto children = QDir(root).entryInfoList(QDir::Files | QDir::Readable, QDir::Name);
        for (const auto &file : children)
            if (imageExtensions().contains(file.suffix().toLower()))
                append(file.filePath(), Kind::systemImage, std::nullopt, std::nullopt,
                       std::nullopt, true);
    }

    // Do not ingest picker posters or files whose name says thumbnail, nor
    // the shell's cached copies of the live desktop: none of them are usable
    // editor backgrounds and the latter duplicates the current-desktop card.
    for (const auto &root : roots.recursiveImageRoots) {
        QStringList files;
        QDirIterator iterator(root, QDir::Files, QDirIterator::Subdirectories);
        while (iterator.hasNext())
            files << iterator.next();
        files.sort(Qt::CaseInsensitive);
        for (const auto &path : files) {
            const QFileInfo file(path);
            const auto lowered = QDir::fromNativeSeparators(path).toLower();
            if (!imageExtensions().contains(file.suffix().toLower()) ||
                lowered.contains(u"/.thumbnails/") || lowered.contains(u"/cachedfiles/") ||
                file.completeBaseName().toLower().contains(u"thumbnail") ||
                file.size() <= 128 * 1024)
                continue;
            append(path, Kind::systemImage, std::nullopt, std::nullopt, std::nullopt,
                   QDir::cleanPath(file.absolutePath()).compare(QDir::cleanPath(root),
                                                                Qt::CaseInsensitive) != 0);
        }
    }

    for (const auto &root : roots.videoRoots) {
        QDirIterator iterator(root, QDir::Files, QDirIterator::Subdirectories);
        int accepted = 0;
        while (iterator.hasNext()) {
            const QFileInfo file(iterator.next());
            if (!videoExtensions().contains(file.suffix().toLower()) || file.size() <= 4096)
                continue;
            append(file.filePath(), Kind::screenSaverVideo, std::nullopt, std::nullopt,
                   std::nullopt, false);
            // Keep the inspector bounded; the custom-file picker remains
            // available for everything else.
            if (++accepted >= 120)
                break;
        }
    }
    SystemWallpaperScanResult result;
    result.assets = results;
    if (!currentDesktop)
        result.currentDesktopIssue =
            QStringLiteral("当前桌面是纯色、幻灯片或系统动态壁纸，暂时没有可安全导入的本地像素资源。");
    result.changeToken = changeToken(roots);
    return result;
}

QString changeToken(const SystemWallpaperRoots &roots) {
    QStringList parts;
    QStringList paths = roots.imageRoots + roots.recursiveImageRoots + roots.videoRoots;
    if (roots.currentDesktop)
        paths << *roots.currentDesktop;
    for (const auto &path : paths) {
        const QFileInfo info(path);
        parts << QStringLiteral("%1:%2:%3")
                     .arg(path)
                     .arg(info.exists() ? info.lastModified().toMSecsSinceEpoch() : 0)
                     .arg(info.exists() ? info.size() : 0);
    }
    if (roots.resolvesCurrentDesktop)
        parts << QStringLiteral("desktop:") + registryWallpaperValue();
    return parts.join(u'|');
}

WallpaperDescriptor wallpaperDescriptor(const QString &rawName, bool isVideo) {
    static const QRegularExpression camel(QStringLiteral("([a-z])([A-Z])"));
    QString spaced = rawName;
    spaced.replace(camel, QStringLiteral("\\1 \\2"));
    spaced.replace(u'_', u' ').replace(u'-', u' ').replace(QStringLiteral("  "), QStringLiteral(" "));
    spaced.replace(QStringLiteral("i Mac"), QStringLiteral("iMac"))
        .replace(QStringLiteral("Mac Book"), QStringLiteral("MacBook"));
    spaced = spaced.trimmed();
    static const std::pair<const char16_t *, const char16_t *> suffixes[] = {
        {u"Light Landscape", u"浅色 · 横向"}, {u"Dark Landscape", u"深色 · 横向"},
        {u"Light Portrait", u"浅色 · 纵向"}, {u"Dark Portrait", u"深色 · 纵向"},
        {u"Sky Blue", u"天蓝"}, {u"Space Gray Pro", u"深空灰 Pro"},
        {u"Electric Blue", u"电光蓝"}, {u"Rose Gold", u"玫瑰金"},
        {u"Light", u"浅色"}, {u"Dark", u"深色"}, {u"Silver", u"银色"},
        {u"Purple", u"紫色"}, {u"Yellow", u"黄色"}, {u"Orange", u"橙色"},
        {u"Magenta", u"洋红"}, {u"Green", u"绿色"}, {u"Blue", u"蓝色"},
        {u"Pink", u"粉色"}, {u"Red", u"红色"}, {u"Grey", u"灰色"},
        {u"Gray", u"灰色"}, {u"Black", u"黑色"}, {u"White", u"白色"},
    };
    for (const auto &[suffix, localized] : suffixes) {
        const auto ending = QStringLiteral(" ") + QString::fromUtf16(suffix);
        if (spaced.endsWith(ending))
            return {spaced.chopped(ending.size()), QString::fromUtf16(localized)};
    }
    return {spaced, isVideo ? QStringLiteral("动态") : QStringLiteral("默认")};
}

int variantSortRank(const QString &variant) {
    static const QStringList order{QStringLiteral("自动"),
                                   QStringLiteral("动态"),  QStringLiteral("蓝色"),
                                   QStringLiteral("天蓝"),  QStringLiteral("浅色"),
                                   QStringLiteral("深色"),  QStringLiteral("银色"),
                                   QStringLiteral("深空灰"), QStringLiteral("绿色"),
                                   QStringLiteral("黄色"),  QStringLiteral("橙色"),
                                   QStringLiteral("粉色"),  QStringLiteral("紫色"),
                                   QStringLiteral("红色"),  QStringLiteral("黑色"),
                                   QStringLiteral("白色"),  QStringLiteral("默认")};
    const auto normalized = variant.toLower();
    for (qsizetype index = 0; index < order.size(); ++index)
        if (normalized.contains(order[index]))
            return int(index);
    return int(order.size());
}

std::optional<quint32> variantColorRGB(const QString &variant) {
    const auto value = variant.toLower();
    const auto has = [&](const char16_t *text) { return value.contains(QString::fromUtf16(text)); };
    if (has(u"天蓝"))
        return 0x68B7EB;
    if (has(u"蓝"))
        return 0x4E78E8;
    if (has(u"粉"))
        return 0xEA81AD;
    if (has(u"紫"))
        return 0x8B6DD5;
    if (has(u"黄") || has(u"金"))
        return 0xE5BD54;
    if (has(u"橙"))
        return 0xE98C55;
    if (has(u"红"))
        return 0xD85956;
    if (has(u"绿"))
        return 0x65AA78;
    if (has(u"银") || has(u"浅色"))
        return 0xD7D9DA;
    if (has(u"灰"))
        return 0x707378;
    if (has(u"深色") || has(u"黑"))
        return 0x2D3036;
    return std::nullopt;
}

QVector<SystemWallpaperGroup> groupedAssets(const QVector<SystemWallpaperAsset> &source) {
    QCollator collator;
    collator.setNumericMode(true);
    QStringList familyOrder;
    QHash<QString, QVector<SystemWallpaperAsset>> families;
    for (const auto &asset : source) {
        const auto key = asset.familyName.toLower();
        if (!families.contains(key))
            familyOrder << key;
        families[key].push_back(asset);
    }
    QVector<SystemWallpaperGroup> groups;
    for (const auto &key : familyOrder) {
        // One asset per variant: the largest file, i.e. the best resolution.
        QStringList variantOrder;
        QHash<QString, SystemWallpaperAsset> largest;
        for (const auto &asset : families[key]) {
            const auto variant = asset.variantName.toLower();
            const auto existing = largest.constFind(variant);
            if (existing == largest.cend()) {
                variantOrder << variant;
                largest.insert(variant, asset);
            } else if (fileSize(existing->path) < fileSize(asset.path)) {
                largest.insert(variant, asset);
            }
        }
        QVector<SystemWallpaperAsset> sorted;
        for (const auto &variant : variantOrder)
            sorted.push_back(largest.value(variant));
        std::sort(sorted.begin(), sorted.end(), [&](const auto &left, const auto &right) {
            const int leftRank = variantSortRank(left.variantName);
            const int rightRank = variantSortRank(right.variantName);
            if (leftRank != rightRank)
                return leftRank < rightRank;
            if (left.variantName != right.variantName)
                return collator.compare(left.variantName, right.variantName) < 0;
            return left.path < right.path;
        });
        groups.push_back({QStringLiteral("group:") + key,
                          sorted.isEmpty() ? key : sorted.first().familyName, sorted, false});
    }
    std::sort(groups.begin(), groups.end(), [&](const auto &left, const auto &right) {
        return collator.compare(left.name, right.name) < 0;
    });
    return groups;
}
} // namespace SystemWallpaperLibrary

SystemWallpaperCatalog::SystemWallpaperCatalog(SystemWallpaperRoots roots, QObject *parent)
    : QObject(parent), m_roots(std::move(roots)) {
    connect(&m_monitor, &QTimer::timeout, this, [this] {
        if (m_checking || m_loading)
            return;
        m_checking = true;
        QtConcurrent::run([roots = m_roots] { return SystemWallpaperLibrary::changeToken(roots); })
            .then(this, [this](const QString &token) {
                m_checking = false;
                if (token != m_token)
                    refresh();
            });
    });
}

SystemWallpaperCatalog::~SystemWallpaperCatalog() = default;

std::optional<SystemWallpaperGroup> SystemWallpaperCatalog::currentDesktopGroup() const {
    QVector<SystemWallpaperAsset> current;
    for (const auto &asset : m_assets)
        if (asset.kind == SystemWallpaperAsset::Kind::current)
            current.push_back(asset);
    if (current.isEmpty())
        return std::nullopt;
    return SystemWallpaperGroup{QStringLiteral("current-desktop"), QStringLiteral("当前桌面"),
                                current, true};
}

QVector<SystemWallpaperGroup> SystemWallpaperCatalog::imageGroups() const {
    QVector<SystemWallpaperAsset> images;
    for (const auto &asset : m_assets)
        if (asset.kind == SystemWallpaperAsset::Kind::systemImage)
            images.push_back(asset);
    return SystemWallpaperLibrary::groupedAssets(images);
}

QVector<SystemWallpaperGroup> SystemWallpaperCatalog::videoGroups() const {
    QVector<SystemWallpaperAsset> videos;
    for (const auto &asset : m_assets)
        if (asset.kind == SystemWallpaperAsset::Kind::screenSaverVideo)
            videos.push_back(asset);
    return SystemWallpaperLibrary::groupedAssets(videos);
}

void SystemWallpaperCatalog::loadIfNeeded() {
    if (!m_loaded)
        refresh();
}

void SystemWallpaperCatalog::refresh() {
    if (m_loading)
        return;
    m_loading = true;
    emit changed();
    QtConcurrent::run([roots = m_roots] { return SystemWallpaperLibrary::scan(roots); })
        .then(this, [this](const SystemWallpaperScanResult &result) {
            m_assets = result.assets;
            m_loaded = true;
            m_issue = result.currentDesktopIssue;
            m_token = result.changeToken;
            m_loading = false;
            emit changed();
        });
}

void SystemWallpaperCatalog::startMonitoring(int intervalMilliseconds) {
    loadIfNeeded();
    m_monitor.start(intervalMilliseconds);
}

void SystemWallpaperCatalog::stopMonitoring() {
    m_monitor.stop();
}

SystemWallpaperThumbnailLoader::SystemWallpaperThumbnailLoader() {
    // A page can expose many local 4K movies at once; two background decoders
    // keep scrolling responsive without competing with live playback.
    m_videoGate.setMaxThreadCount(2);
}

SystemWallpaperThumbnailLoader &SystemWallpaperThumbnailLoader::shared() {
    static SystemWallpaperThumbnailLoader loader;
    return loader;
}

std::optional<QImage> SystemWallpaperThumbnailLoader::cachedImage(const QString &path) const {
    const auto key = normalizedPath(path);
    std::lock_guard lock(m_mutex);
    const auto found = m_cache.constFind(key);
    if (found == m_cache.cend())
        return std::nullopt;
    return found->image;
}

QFuture<QImage> SystemWallpaperThumbnailLoader::image(const SystemWallpaperAsset &asset) {
    return image(asset.path, asset.isVideo());
}

// The selected tile and canvas preview share one path-keyed cache, so a
// visible tile becomes an immediate poster instead of a repeated decode.
QFuture<QImage> SystemWallpaperThumbnailLoader::image(const QString &path, bool isVideo) {
    const auto key = normalizedPath(path);
    if (auto cached = cachedImage(key)) {
        std::lock_guard lock(m_mutex);
        m_order.remove(key);
        m_order.push_front(key);
        return QtFuture::makeReadyValueFuture(*cached);
    }
    if (!isVideo)
        return QtConcurrent::run(QThreadPool::globalInstance(), [this, key] {
            auto decoded = WallpaperThumbnailDecoder::image(key, 360, 92.0 / 54.0);
            insert(key, decoded);
            return decoded;
        });
    return QtConcurrent::run(&m_videoGate, [this, key] {
        ComScope com;
        QImage decoded;
        try {
            VideoReader reader(key);
            if (const auto frame = reader.frameAt(0, 1.0))
                decoded = frame->image.scaled(360, 220, Qt::KeepAspectRatio,
                                              Qt::SmoothTransformation);
        } catch (const std::exception &) {
            decoded = {};
        }
        insert(key, decoded);
        return decoded;
    });
}

qsizetype SystemWallpaperThumbnailLoader::cachedCount() const {
    std::lock_guard lock(m_mutex);
    return m_cache.size();
}

void SystemWallpaperThumbnailLoader::clear() {
    std::lock_guard lock(m_mutex);
    m_cache.clear();
    m_order.clear();
    m_cost = 0;
}

void SystemWallpaperThumbnailLoader::insert(const QString &key, const QImage &image) {
    if (image.isNull())
        return;
    constexpr qsizetype countLimit = 42;
    constexpr qint64 costLimit = 16 * 1024 * 1024;
    const auto cost = WallpaperThumbnailDecoder::decodedByteCost(image);
    std::lock_guard lock(m_mutex);
    if (const auto existing = m_cache.constFind(key); existing != m_cache.cend()) {
        m_cost -= existing->cost;
        m_order.remove(key);
    }
    m_cache.insert(key, {image, cost});
    m_order.push_front(key);
    m_cost += cost;
    while (!m_order.empty() && (m_cache.size() > countLimit || m_cost > costLimit)) {
        const auto evicted = m_order.back();
        m_order.pop_back();
        m_cost -= m_cache.value(evicted).cost;
        m_cache.remove(evicted);
    }
}
} // namespace dogsc
