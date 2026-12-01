// SharedFrameRenderer.swift background lowering. MIT; see LICENSE.
#pragma once
#include "D3D11ImagePipeline.h"
#include "core/BackgroundPattern.h"
#include "core/FrameScene.h"
#include <QHash>
#include <QThread>
namespace dogsc {
// Lowering runs on the same render thread as its immediate GPU context.
// Returned textures are immutable and can be retained as prepared backgrounds.
class SharedFrameBackground {
  public:
    explicit SharedFrameBackground(D3D11ImagePipeline &);
    GpuImage pattern(BackgroundPatternPreset, QSize canvas, double scale = 1, double opacity = 1,
                     QPointF translation = {});
    GpuImage wallpaper(const GpuImage &, QSize canvas, double blurRadius = 0);
    GpuImage render(const FrameBackgroundScene &, QSize canvas,
                    std::optional<GpuImage> wallpaper = {}, double time = 0);
    void resetCache();
    qsizetype cachedTileCount() const {
        return m_tiles.size();
    }
    qint64 cachedTileBytes() const {
        return m_cost;
    }

  private:
    struct CachedTile {
        GpuImage image;
        qint64 bytes = 0;
        quint64 used = 0;
    };
    D3D11ImagePipeline &m_gpu;
    Qt::HANDLE m_thread;
    QHash<QString, CachedTile> m_tiles;
    qint64 m_cost = 0;
    quint64 m_tick = 0;
    GpuImage tile(const BackgroundPatternTilePlan &);
    void checkThread() const;
};
} // namespace dogsc
