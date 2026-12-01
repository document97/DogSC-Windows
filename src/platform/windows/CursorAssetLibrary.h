// DogSCApp/CursorAssetLibrary.swift on Windows. Copyright (c) 2026 神烦老狗. MIT.
#pragma once
#include "core/CursorGeometry.h"
#include <QHash>
#include <QImage>
#include <QVector>
#include <functional>
#include <optional>
namespace dogsc {
struct CursorRenderSource {
    QImage image;
    CursorAssetMetrics metrics;
};
// One cursor style. System styles read the user's current Windows cursor
// scheme at runtime (no bundled images), so they follow the system look.
class ResolvedCursorAsset {
  public:
    // Supersampled source height covering 8K canvases at 6x style size.
    static constexpr int sourceRenderPixelHeight = 1088;
    QString id, displayName;
    CursorAssetMetrics metrics{{0, 0}, {1, 1}, HexColor{}};
    bool isHidden() const {
        return id == QStringLiteral("system.hidden");
    }
    bool hasImage() const {
        return bool(m_draw);
    }
    // The artwork at an exact pixel size. Bitmap cursors are never upscaled
    // past their best native size; the result is then smaller than asked.
    QImage rasterizedPixelImage(int width, int height) const;
    std::optional<CursorRenderSource> renderSource() const;
    // Largest pixel dimension the artwork exists at natively (0: vector).
    int maxNativePixel() const {
        return m_maxNativePixel;
    }

  private:
    friend struct CursorAssetFactory;
    std::function<QImage(int width, int height)> m_draw;
    int m_maxNativePixel = 0;
};
namespace CursorAssetLibrary {
// New cursor effects follow the editor's warm neutral visual language.
inline const HexColor defaultClickColor{0xEDA647};
// Every runtime style, resolved once per process.
const QVector<ResolvedCursorAsset> &renderAssets();
// The inspector's deliberately small choice: 系统, 触控圆点, 始终隐藏.
QVector<ResolvedCursorAsset> availableAssets();
// Metrics for recorded system shapes (no hidden/automatic entries).
const QHash<QString, CursorAssetMetrics> &metricsByAssetId();
// Unknown or removed IDs fall back to the system arrow.
const ResolvedCursorAsset *resolvedAsset(const QString &id);
} // namespace CursorAssetLibrary
} // namespace dogsc
