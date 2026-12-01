// Cursor and wallpaper libraries: CPU-only contracts (no GPU work).
#include "platform/windows/CursorAssetLibrary.h"
#include "platform/windows/SystemWallpaperLibrary.h"
#include "platform/windows/WallpaperImageLoading.h"
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
using namespace dogsc;
namespace {
void writeBytes(const QString &path, qint64 size) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray(size, 'x'));
}
int opaquePixels(const QImage &image) {
    int count = 0;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            count += qAlpha(image.pixel(x, y)) > 8;
    return count;
}
} // namespace
class AssetLibraryTests : public QObject {
    Q_OBJECT
  private slots:
    void inspectorOffersSystemTouchDotAndHidden() {
        QStringList ids;
        for (const auto &asset : CursorAssetLibrary::availableAssets())
            ids << asset.id;
        QCOMPARE(ids, (QStringList{"system.automatic", "system.touch-dot", "system.hidden"}));
        QCOMPARE(CursorAssetLibrary::resolvedAsset("removed.style")->id, QString("system.arrow"));
        const auto &metrics = CursorAssetLibrary::metricsByAssetId();
        QVERIFY(metrics.contains("system.arrow"));
        QVERIFY(metrics.contains("system.ibeam"));
        QVERIFY(!metrics.contains("system.hidden"));
        QVERIFY(!metrics.contains("system.automatic"));
        QVERIFY(!CursorAssetLibrary::resolvedAsset("system.hidden")->hasImage());
    }
    void systemArrowRastersWithHotspotInsideArtwork() {
        const auto *arrow = CursorAssetLibrary::resolvedAsset("system.arrow");
        QVERIFY(arrow->hasImage());
        const auto &m = arrow->metrics;
        QVERIFY(m.intrinsicSize.width() > 0 && m.intrinsicSize.height() > 0);
        QVERIFY(m.hotspot.x >= 0 && m.hotspot.x <= 1 && m.hotspot.y >= 0 && m.hotspot.y <= 1);
        // The arrow's tip is its hotspot: top-left quadrant of the artwork.
        QVERIFY(m.hotspot.x < .5 && m.hotspot.y < .5);
        const auto image = arrow->rasterizedPixelImage(64, 64);
        QVERIFY(!image.isNull());
        QVERIFY(image.width() <= 64 && image.height() <= 64);
        QVERIFY(opaquePixels(image) > image.width() * image.height() / 20);
        // Bitmap cursors are never upscaled past their native size.
        const auto huge = arrow->rasterizedPixelImage(4096, 4096);
        QVERIFY(std::max(huge.width(), huge.height()) <= std::max(arrow->maxNativePixel(), 4096));
        QVERIFY(arrow->renderSource().has_value());
    }
    void touchDotIsARoundVectorDot() {
        const auto *dot = CursorAssetLibrary::resolvedAsset("system.touch-dot");
        QCOMPARE(dot->id, QString("system.touch-dot"));
        const auto image = dot->rasterizedPixelImage(96, 96);
        QCOMPARE(image.size(), QSize(96, 96));
        QVERIFY(qAlpha(image.pixel(48, 48)) > 200);
        QVERIFY(qAlpha(image.pixel(1, 1)) < 40);
        QVERIFY(std::abs(dot->metrics.hotspot.x - .5) < .02);
    }
    void descriptorsLocalizeVariantSuffixes() {
        using SystemWallpaperLibrary::wallpaperDescriptor;
        QCOMPARE(wallpaperDescriptor("Sonoma Light", false), (WallpaperDescriptor{"Sonoma", "浅色"}));
        QCOMPARE(wallpaperDescriptor("MacBookProDark", false),
                 (WallpaperDescriptor{"MacBook Pro", "深色"}));
        QCOMPARE(wallpaperDescriptor("iMac_Sky-Blue", false), (WallpaperDescriptor{"iMac", "天蓝"}));
        QCOMPARE(wallpaperDescriptor("Glow", false), (WallpaperDescriptor{"Glow", "默认"}));
        QCOMPARE(wallpaperDescriptor("Glow", true), (WallpaperDescriptor{"Glow", "动态"}));
        QVERIFY(SystemWallpaperLibrary::variantSortRank("自动") <
                SystemWallpaperLibrary::variantSortRank("浅色 · 横向"));
        QCOMPARE(SystemWallpaperLibrary::variantSortRank("未知"), 17);
        QCOMPARE(SystemWallpaperLibrary::variantColorRGB("天蓝"), std::optional<quint32>(0x68B7EB));
        QCOMPARE(SystemWallpaperLibrary::variantColorRGB("深色"), std::optional<quint32>(0x2D3036));
        QCOMPARE(SystemWallpaperLibrary::variantColorRGB("默认"), std::nullopt);
    }
    void scanGroupsWindowsSetsAndKeepsLargestResolution() {
        QTemporaryDir dir;
        const auto root = dir.path();
        writeBytes(root + "/Wallpaper/Windows/img0.jpg", 200 * 1024);
        writeBytes(root + "/Wallpaper/Windows/img19.jpg", 210 * 1024);
        writeBytes(root + "/Wallpaper/Windows/thumbnail.jpg", 300 * 1024);
        writeBytes(root + "/Wallpaper/Windows/tiny.jpg", 1024);
        writeBytes(root + "/Wallpaper/Flow/img13.jpg", 200 * 1024);
        writeBytes(root + "/Wallpaper/Flow/img14.jpg", 200 * 1024);
        writeBytes(root + "/4K/Windows/img0_3840x2160.jpg", 900 * 1024);
        writeBytes(root + "/Screen/img100.jpg", 2048);
        writeBytes(root + "/Screen/notes.txt", 2048);
        writeBytes(root + "/Desk.png", 4096);
        SystemWallpaperRoots roots;
        roots.imageRoots = {root + "/Screen"};
        roots.recursiveImageRoots = {root + "/Wallpaper", root + "/4K"};
        roots.managedRoots = {root + "/Wallpaper"};
        roots.currentDesktop = root + "/Desk.png";
        const auto result = SystemWallpaperLibrary::scan(roots);
        QVERIFY(!result.currentDesktopIssue);
        QCOMPARE(result.assets.size(), 7);
        QCOMPARE(result.assets.first().kind, SystemWallpaperAsset::Kind::current);
        QCOMPARE(result.assets.first().familyName, QString("当前桌面"));
        QCOMPARE(result.assets.first().name, QString("当前桌面 · Desk"));

        QVector<SystemWallpaperAsset> images;
        for (const auto &asset : result.assets)
            if (asset.kind == SystemWallpaperAsset::Kind::systemImage)
                images << asset;
        const auto groups = SystemWallpaperLibrary::groupedAssets(images);
        QStringList names;
        for (const auto &group : groups)
            names << group.name;
        QCOMPARE(names, (QStringList{"Flow", "Screen", "Windows"}));
        const auto &windows = groups[2];
        QCOMPARE(windows.assets.size(), 2);
        QCOMPARE(windows.assets[0].variantName, QString("浅色"));
        QVERIFY(windows.assets[0].path.endsWith("img0_3840x2160.jpg"));
        QCOMPARE(windows.assets[0].variantColorRGB, std::optional<quint32>(0xD7D9DA));
        QCOMPARE(windows.assets[1].variantName, QString("深色"));
        QCOMPARE(groups[0].assets.size(), 2); // generic stems stay separate variants

        QVERIFY(SystemWallpaperLibrary::isSystemManagedMediaPath(windows.assets[1].path, roots));
        QVERIFY(!SystemWallpaperLibrary::isSystemManagedMediaPath(root + "/Desk.png", roots));
        QCOMPARE(SystemWallpaperLibrary::changeToken(roots), result.changeToken);
        roots.currentDesktop.reset();
        QVERIFY(SystemWallpaperLibrary::scan(roots).currentDesktopIssue.has_value());
    }
    void catalogPublishesScanResult() {
        QTemporaryDir dir;
        writeBytes(dir.path() + "/Screen/a.jpg", 2048);
        SystemWallpaperRoots roots;
        roots.imageRoots = {dir.path() + "/Screen"};
        SystemWallpaperCatalog catalog(roots);
        QSignalSpy changed(&catalog, &SystemWallpaperCatalog::changed);
        catalog.loadIfNeeded();
        QVERIFY(catalog.isLoading());
        QTRY_VERIFY(!catalog.isLoading());
        QCOMPARE(catalog.assets().size(), 1);
        QCOMPARE(catalog.imageGroups().size(), 1);
        QVERIFY(!catalog.currentDesktopGroup());
        QVERIFY(catalog.currentDesktopIssue().has_value());
        QCOMPARE(changed.count(), 2);
    }
    void wicThumbnailsBoundAndCrop() {
        QTemporaryDir dir;
        const auto path = dir.path() + "/wide.png";
        QImage source(400, 200, QImage::Format_ARGB32);
        source.fill(QColor(20, 120, 220));
        QVERIFY(source.save(path));
        const auto bounded = WallpaperThumbnailDecoder::image(path, 100);
        QCOMPARE(bounded.size(), QSize(100, 50));
        QCOMPARE(QColor(bounded.pixel(50, 25)).blue(), 220);
        const auto cropped = WallpaperThumbnailDecoder::image(path, 100, 1.0);
        QCOMPARE(cropped.size(), QSize(50, 50));
        QCOMPARE(WallpaperFullImageLoader::decode(path).size(), QSize(400, 200));
        QCOMPARE(WallpaperThumbnailDecoder::decodedByteCost(bounded), qint64(100 * 50 * 4));
        QVERIFY(WallpaperThumbnailDecoder::image(dir.path() + "/missing.png").isNull());
    }
    void thumbnailCacheIsSharedAndBounded() {
        QTemporaryDir dir;
        auto &loader = SystemWallpaperThumbnailLoader::shared();
        loader.clear();
        for (int index = 0; index < 44; ++index) {
            const auto path = dir.path() + QString("/t%1.png").arg(index);
            QImage image(16, 9, QImage::Format_ARGB32);
            image.fill(Qt::red);
            QVERIFY(image.save(path));
            auto future = loader.image(path, false);
            future.waitForFinished();
            QVERIFY(!future.result().isNull());
        }
        QCOMPARE(loader.cachedCount(), 42);
        QVERIFY(!loader.cachedImage(dir.path() + "/t0.png"));
        QVERIFY(loader.cachedImage(dir.path() + "/t43.png"));
        loader.clear();
    }
};
QTEST_MAIN(AssetLibraryTests)
#include "AssetLibraryTests.moc"
