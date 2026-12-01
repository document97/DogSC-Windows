#include "CursorAssetLibrary.h"
#include <QFile>
#include <QPainter>
#include <QPainterPath>
#include <cmath>
#include <windows.h>
namespace dogsc {
namespace {
struct CursorRaster {
    QImage image; // straight ARGB32
    QPoint hotspot;
};
// The user's current scheme file for a cursor role, or empty for the
// built-in system resource.
QString schemeFile(const wchar_t *role) {
    wchar_t buffer[MAX_PATH * 2]{};
    DWORD size = sizeof(buffer);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Cursors", role,
                     RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, nullptr, buffer,
                     &size) != ERROR_SUCCESS ||
        !buffer[0])
        return {};
    wchar_t expanded[MAX_PATH * 2]{};
    if (!ExpandEnvironmentStringsW(buffer, expanded, DWORD(std::size(expanded))))
        return {};
    const auto path = QString::fromWCharArray(expanded);
    return QFile::exists(path) ? path : QString();
}
// Largest image in a .cur directory (a width byte of 0 means 256 px).
int largestCurEntry(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return 0;
    const auto header = file.read(6);
    if (header.size() < 6 || header[0] != 0 || header[1] != 0 || header[2] != 2)
        return 0;
    const int count = quint8(header[4]) | (quint8(header[5]) << 8);
    int best = 0;
    for (int i = 0; i < count; ++i) {
        const auto entry = file.read(16);
        if (entry.size() < 16)
            break;
        const int width = quint8(entry[0]) ? quint8(entry[0]) : 256;
        best = std::max(best, width);
    }
    return best;
}
std::optional<CursorRaster> rasterize(HCURSOR cursor) {
    ICONINFO info{};
    if (!cursor || !GetIconInfo(cursor, &info))
        return std::nullopt;
    CursorRaster raster;
    raster.hotspot = QPoint(int(info.xHotspot), int(info.yHotspot));
    HDC dc = GetDC(nullptr);
    auto bits = [&](HBITMAP bitmap, int &width, int &height) {
        BITMAP bm{};
        GetObjectW(bitmap, sizeof(bm), &bm);
        width = bm.bmWidth;
        height = bm.bmHeight;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = width;
        bi.bmiHeader.biHeight = -height;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        QImage image(width, height, QImage::Format_ARGB32);
        GetDIBits(dc, bitmap, 0, UINT(height), image.bits(), &bi, DIB_RGB_COLORS);
        return image;
    };
    int width = 0, height = 0, maskWidth = 0, maskHeight = 0;
    const auto mask = info.hbmMask ? bits(info.hbmMask, maskWidth, maskHeight) : QImage();
    if (info.hbmColor) {
        auto color = bits(info.hbmColor, width, height);
        bool hasAlpha = false;
        for (int y = 0; y < height && !hasAlpha; ++y) {
            const auto *line = reinterpret_cast<const QRgb *>(color.constScanLine(y));
            for (int x = 0; x < width; ++x)
                if (qAlpha(line[x])) {
                    hasAlpha = true;
                    break;
                }
        }
        if (!hasAlpha)
            for (int y = 0; y < height; ++y) {
                auto *line = reinterpret_cast<QRgb *>(color.scanLine(y));
                for (int x = 0; x < width; ++x) {
                    const bool transparent =
                        !mask.isNull() && y < mask.height() && qRed(mask.pixel(x, y)) > 127;
                    line[x] = transparent ? 0 : (line[x] | 0xff000000);
                }
            }
        raster.image = color;
    } else if (!mask.isNull()) {
        // Monochrome: AND plane above XOR plane. Inverting pixels draw black.
        height = maskHeight / 2;
        width = maskWidth;
        QImage image(width, height, QImage::Format_ARGB32);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
                const bool andBit = qRed(mask.pixel(x, y)) > 127;
                const bool xorBit = qRed(mask.pixel(x, y + height)) > 127;
                image.setPixel(x, y,
                               !andBit ? (xorBit ? 0xffffffff : 0xff000000)
                                       : (xorBit ? 0xff000000 : 0));
            }
        raster.image = image;
    }
    ReleaseDC(nullptr, dc);
    if (info.hbmColor)
        DeleteObject(info.hbmColor);
    if (info.hbmMask)
        DeleteObject(info.hbmMask);
    if (raster.image.isNull())
        return std::nullopt;
    return raster;
}
// Alpha box of the artwork, including any shadow baked into the scheme.
QRect alphaBoundingBox(const QImage &image, int minimumAlpha = 8) {
    int minX = image.width(), minY = image.height(), maxX = -1, maxY = -1;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x)
            if (qAlpha(line[x]) > minimumAlpha) {
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
            }
    }
    if (maxX < minX || maxY < minY)
        return {};
    return QRect(QPoint(minX, minY), QPoint(maxX, maxY));
}
// Separable Gaussian over a premultiplied image (a soft drop shadow).
QImage blurred(const QImage &source, double sigma) {
    if (sigma <= .01)
        return source;
    const int radius = int(std::ceil(sigma * 3));
    QVector<double> kernel(2 * radius + 1);
    double sum = 0;
    for (int i = -radius; i <= radius; ++i)
        sum += kernel[i + radius] = std::exp(-i * i / (2 * sigma * sigma));
    for (auto &k : kernel)
        k /= sum;
    auto pass = [&](const QImage &in, bool horizontal) {
        QImage out(in.size(), QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < in.height(); ++y)
            for (int x = 0; x < in.width(); ++x) {
                double c[4]{};
                for (int i = -radius; i <= radius; ++i) {
                    const int sx = horizontal ? x + i : x, sy = horizontal ? y : y + i;
                    if (sx < 0 || sy < 0 || sx >= in.width() || sy >= in.height())
                        continue;
                    const QRgb p = in.pixel(sx, sy);
                    const double k = kernel[i + radius];
                    c[0] += qRed(p) * k;
                    c[1] += qGreen(p) * k;
                    c[2] += qBlue(p) * k;
                    c[3] += qAlpha(p) * k;
                }
                out.setPixel(x, y, qRgba(qRound(c[0]), qRound(c[1]), qRound(c[2]), qRound(c[3])));
            }
        return out;
    };
    return pass(pass(source.convertToFormat(QImage::Format_ARGB32_Premultiplied), true), false);
}
} // namespace

struct CursorAssetFactory {
    struct System {
        const char *id;
        const char *displayName;
        const wchar_t *role;
        int ocr;
        quint32 clickColor;
    };
    static ResolvedCursorAsset system(const System &spec, std::optional<double> referenceHeight) {
        ResolvedCursorAsset asset;
        asset.id = QString::fromLatin1(spec.id);
        asset.displayName = QString::fromUtf8(spec.displayName);
        const auto file = schemeFile(spec.role);
        const int ocr = spec.ocr;
        auto load = [file, ocr](int size) -> std::optional<CursorRaster> {
            HANDLE handle = nullptr;
            if (!file.isEmpty())
                handle = LoadImageW(nullptr, reinterpret_cast<LPCWSTR>(file.utf16()),
                                    IMAGE_CURSOR, size, size, LR_LOADFROMFILE);
            if (!handle)
                handle = LoadImageW(nullptr, MAKEINTRESOURCEW(ocr), IMAGE_CURSOR, size, size,
                                    LR_DEFAULTCOLOR);
            if (!handle)
                return std::nullopt;
            auto raster = rasterize(static_cast<HCURSOR>(handle));
            DestroyCursor(static_cast<HCURSOR>(handle));
            return raster;
        };
        // Native sizes: the scheme file's largest image; built-in cursors are
        // measured at 128 px, the largest size Windows exposes for them.
        int native = file.endsWith(".cur", Qt::CaseInsensitive) ? largestCurEntry(file) : 0;
        if (native <= 0)
            native = 128;
        native = std::min(native, 256);
        const auto reference = load(native);
        const QRect box = reference ? alphaBoundingBox(reference->image) : QRect();
        if (!reference || box.isEmpty()) {
            asset.metrics = CursorAssetMetrics({0, 0}, {1, 1}, HexColor{spec.clickColor},
                                               referenceHeight);
            return asset;
        }
        // Metrics use the nominal 32 px cursor grid, cropped to the artwork.
        const double unit = 32.0 / reference->image.width();
        const double width = std::max(box.width() * unit, 1.0),
                     height = std::max(box.height() * unit, 1.0);
        asset.metrics = CursorAssetMetrics(
            {std::clamp((reference->hotspot.x() - box.x()) / double(box.width()), 0.0, 1.0),
             std::clamp((reference->hotspot.y() - box.y()) / double(box.height()), 0.0, 1.0)},
            {width, height}, HexColor{spec.clickColor}, referenceHeight.value_or(height));
        asset.m_maxNativePixel = std::max(box.width(), box.height());
        const QRectF normalizedBox(double(box.x()) / reference->image.width(),
                                   double(box.y()) / reference->image.height(),
                                   double(box.width()) / reference->image.width(),
                                   double(box.height()) / reference->image.height());
        asset.m_draw = [load, normalizedBox, native](int w, int h) -> QImage {
            // The cursor size whose artwork box covers the target height.
            const int needed = int(std::ceil(h / normalizedBox.height()));
            const auto raster = load(std::clamp(needed, 16, native));
            if (!raster)
                return {};
            const auto &img = raster->image;
            const QRect crop = QRectF(normalizedBox.x() * img.width(),
                                      normalizedBox.y() * img.height(),
                                      normalizedBox.width() * img.width(),
                                      normalizedBox.height() * img.height())
                                   .toAlignedRect()
                                   .intersected(img.rect());
            return img.copy(crop).scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        };
        return asset;
    }
    // Apple describes the iPadOS pointer as a 19 pt circle with adaptive
    // material; a recorded video keeps the same weight over light and dark
    // footage with a translucent neutral fill, bright rim and soft shadow.
    static ResolvedCursorAsset touchDot() {
        ResolvedCursorAsset asset;
        asset.id = QStringLiteral("system.touch-dot");
        asset.displayName = QStringLiteral("触控圆点");
        asset.metrics = CursorAssetMetrics({.5, .5}, {24, 24}, CursorAssetLibrary::defaultClickColor);
        asset.m_draw = [](int w, int h) {
            const double sx = w / 24.0, sy = h / 24.0;
            const QRectF dot(2.5, 2.5, 19, 19);
            QImage shadow(w, h, QImage::Format_ARGB32_Premultiplied);
            shadow.fill(Qt::transparent);
            {
                QPainter p(&shadow);
                p.setRenderHint(QPainter::Antialiasing);
                p.scale(sx, sy);
                p.setPen(Qt::NoPen);
                p.setBrush(QColor::fromRgbF(0, 0, 0, .38f));
                p.drawEllipse(dot.translated(0, .7));
            }
            QImage image = blurred(shadow, 1.2 * std::min(sx, sy));
            QPainter p(&image);
            p.setRenderHint(QPainter::Antialiasing);
            p.scale(sx, sy);
            // The fill covers its own shadow, as NSShadow draws beneath.
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor::fromRgbF(.72f, .72f, .72f, .88f));
            p.drawEllipse(dot);
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor::fromRgbF(1, 1, 1, .72f), 1.05));
            p.drawEllipse(dot);
            p.end();
            return image.convertToFormat(QImage::Format_ARGB32);
        };
        return asset;
    }
    static QVector<ResolvedCursorAsset> all() {
        const HexColor defaultColor = CursorAssetLibrary::defaultClickColor;
        // Windows has no grab cursor: the move cursor stands in for both hands.
        const System specs[]{
            {"system.arrow", "系统箭头", L"Arrow", 32512, defaultColor.rgb24},
            {"system.pointing-hand", "指向手势", L"Hand", 32649, defaultColor.rgb24},
            {"system.crosshair", "十字准星", L"Crosshair", 32515, defaultColor.rgb24},
            {"system.ibeam", "I 型光标", L"IBeam", 32513, defaultColor.rgb24},
            {"system.open-hand", "张开手", L"SizeAll", 32646, defaultColor.rgb24},
            {"system.closed-hand", "握拳手", L"SizeAll", 32646, defaultColor.rgb24},
            {"system.not-allowed", "禁止", L"No", 32648, 0xFF6464},
        };
        auto arrow = system(specs[0], std::nullopt);
        const double reference = std::max(arrow.metrics.intrinsicSize.height(), 1.0);
        arrow.metrics.scaleReferenceHeight = reference;
        auto automatic = arrow;
        automatic.id = QStringLiteral("system.automatic");
        automatic.displayName = QStringLiteral("系统");
        QVector<ResolvedCursorAsset> result{automatic, arrow};
        for (int i = 1; i < int(std::size(specs)); ++i)
            result.push_back(system(specs[i], reference));
        result.push_back(touchDot());
        ResolvedCursorAsset hidden;
        hidden.id = QStringLiteral("system.hidden");
        hidden.displayName = QStringLiteral("始终隐藏");
        hidden.metrics = CursorAssetMetrics({.5, .5}, {1, 1}, defaultColor);
        result.push_back(hidden);
        return result;
    }
};

QImage ResolvedCursorAsset::rasterizedPixelImage(int width, int height) const {
    if (width <= 0 || height <= 0 || !m_draw)
        return {};
    // Bitmap artwork is capped at its best native size: no blurry upscale.
    const double target = std::max(width, height);
    const double capped = m_maxNativePixel > 0 && target > m_maxNativePixel
                              ? m_maxNativePixel / target
                              : 1;
    return m_draw(std::max(int(std::ceil(width * capped)), 1),
                  std::max(int(std::ceil(height * capped)), 1));
}

std::optional<CursorRenderSource> ResolvedCursorAsset::renderSource() const {
    if (!m_draw)
        return std::nullopt;
    const double aspect = metrics.intrinsicSize.width() / std::max(metrics.intrinsicSize.height(), 1.0);
    const double width = std::max(1.0, sourceRenderPixelHeight * aspect);
    const auto image = rasterizedPixelImage(int(std::ceil(width)), sourceRenderPixelHeight);
    if (image.isNull())
        return std::nullopt;
    return CursorRenderSource{image, metrics};
}

namespace CursorAssetLibrary {
const QVector<ResolvedCursorAsset> &renderAssets() {
    // Playback can evaluate cursor overlays at 120 Hz; resolve once.
    static const auto assets = CursorAssetFactory::all();
    return assets;
}
QVector<ResolvedCursorAsset> availableAssets() {
    QVector<ResolvedCursorAsset> result;
    for (const auto &asset : renderAssets())
        if (asset.id == "system.automatic" || asset.id == "system.touch-dot" || asset.isHidden())
            result.push_back(asset);
    return result;
}
const QHash<QString, CursorAssetMetrics> &metricsByAssetId() {
    static const auto metrics = [] {
        QHash<QString, CursorAssetMetrics> result;
        for (const auto &asset : renderAssets())
            if (!asset.isHidden() && asset.id != "system.automatic")
                result.insert(asset.id, asset.metrics);
        return result;
    }();
    return metrics;
}
const ResolvedCursorAsset *resolvedAsset(const QString &id) {
    const auto &assets = renderAssets();
    for (const auto &asset : assets)
        if (asset.id == id)
            return &asset;
    for (const auto &asset : assets)
        if (asset.id == "system.arrow")
            return &asset;
    return nullptr;
}
} // namespace CursorAssetLibrary
} // namespace dogsc
