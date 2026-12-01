// DogSCApp/SystemWallpaperLibrary.swift on Windows. The macOS desktop-picture,
// ExtensionKit and Aerial roots become the Windows wallpaper, theme and
// current-desktop locations. Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "core/ProjectStyle.h"
#include <QFuture>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QThreadPool>
#include <QTimer>
#include <list>
#include <mutex>
namespace dogsc {
struct SystemWallpaperAsset {
    enum class Kind { current, systemImage, screenSaverVideo };
    QString id, name, path;
    Kind kind = Kind::systemImage;
    QString familyName, variantName;
    std::optional<quint32> variantColorRGB;
    bool isVideo() const;
    bool operator==(const SystemWallpaperAsset &) const = default;
};
struct SystemWallpaperGroup {
    QString id, name;
    QVector<SystemWallpaperAsset> assets;
    bool isCurrentDesktop = false;
    std::optional<SystemWallpaperAsset> preferredAsset() const {
        if (assets.isEmpty())
            return std::nullopt;
        return assets.first();
    }
};
struct WallpaperDescriptor {
    QString family, variant;
    bool operator==(const WallpaperDescriptor &) const = default;
};
// Where the scan looks; tests substitute a temporary tree.
struct SystemWallpaperRoots {
    QStringList imageRoots;          // listed one level deep
    QStringList recursiveImageRoots; // walked, posters and small files skipped
    QStringList videoRoots;
    QStringList managedRoots;        // system media that stays a local reference
    std::optional<QString> currentDesktop;
    // Ask Windows for the live desktop during the scan (tests pin the above).
    bool resolvesCurrentDesktop = false;
    static SystemWallpaperRoots windows();
};
struct SystemWallpaperScanResult {
    QVector<SystemWallpaperAsset> assets;
    std::optional<QString> currentDesktopIssue;
    QString changeToken;
};
namespace SystemWallpaperLibrary {
bool isVideoPath(const QString &path);
// Windows-managed wallpaper files remain local references. A user-selected
// image elsewhere can be copied into the project, but system artwork must not
// silently become a redistributed project asset because it is the desktop.
bool isSystemManagedMediaPath(const QString &path,
                              const SystemWallpaperRoots &roots = SystemWallpaperRoots::windows());
// The primary monitor's wallpaper file, if the desktop shows one.
std::optional<QString> currentDesktopPath();
std::optional<BackgroundSource> currentBackgroundSource();
// Blocking filesystem scan: call it on a worker.
SystemWallpaperScanResult scan(const SystemWallpaperRoots &roots = SystemWallpaperRoots::windows());
QString changeToken(const SystemWallpaperRoots &roots = SystemWallpaperRoots::windows());
WallpaperDescriptor wallpaperDescriptor(const QString &rawName, bool isVideo);
int variantSortRank(const QString &variant);
std::optional<quint32> variantColorRGB(const QString &variant);
QVector<SystemWallpaperGroup> groupedAssets(const QVector<SystemWallpaperAsset> &);
} // namespace SystemWallpaperLibrary

// SystemWallpaperCatalog: published scan state with a two-second change poll.
class SystemWallpaperCatalog : public QObject {
    Q_OBJECT
  public:
    explicit SystemWallpaperCatalog(SystemWallpaperRoots roots = SystemWallpaperRoots::windows(),
                                    QObject *parent = nullptr);
    ~SystemWallpaperCatalog() override;
    const QVector<SystemWallpaperAsset> &assets() const {
        return m_assets;
    }
    bool isLoading() const {
        return m_loading;
    }
    std::optional<QString> currentDesktopIssue() const {
        return m_issue;
    }
    std::optional<SystemWallpaperGroup> currentDesktopGroup() const;
    QVector<SystemWallpaperGroup> imageGroups() const;
    QVector<SystemWallpaperGroup> videoGroups() const;
    void loadIfNeeded();
    void refresh();
    void startMonitoring(int intervalMilliseconds = 2000);
    void stopMonitoring();
  signals:
    void changed();

  private:
    SystemWallpaperRoots m_roots;
    QVector<SystemWallpaperAsset> m_assets;
    std::optional<QString> m_issue;
    QString m_token;
    bool m_loading = false, m_loaded = false, m_checking = false;
    QTimer m_monitor;
};

// System still images and videos can be 4K/6K, but the picker draws a card of
// roughly 92x54 points: one bounded, path-keyed cache shared with the canvas.
class SystemWallpaperThumbnailLoader {
  public:
    SystemWallpaperThumbnailLoader();
    static SystemWallpaperThumbnailLoader &shared();
    std::optional<QImage> cachedImage(const QString &path) const;
    QFuture<QImage> image(const SystemWallpaperAsset &);
    QFuture<QImage> image(const QString &path, bool isVideo);
    qsizetype cachedCount() const;
    void clear();

  private:
    struct Entry {
        QImage image;
        qint64 cost = 0;
    };
    mutable std::mutex m_mutex;
    std::list<QString> m_order; // most recent first
    QHash<QString, Entry> m_cache;
    qint64 m_cost = 0;
    QThreadPool m_videoGate; // two background video decoders at most
    void insert(const QString &key, const QImage &);
};
} // namespace dogsc
