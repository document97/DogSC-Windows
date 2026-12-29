#include "SharedFrameBackground.h"
#include <algorithm>
#include <cmath>
namespace dogsc {
SharedFrameBackground::SharedFrameBackground(D3D11ImagePipeline &gpu)
    : m_gpu(gpu), m_thread(QThread::currentThreadId()) {}
void SharedFrameBackground::checkThread() const {
    if (QThread::currentThreadId() != m_thread)
        throw std::logic_error("背景纹理只能在所属渲染线程生成。");
}
void SharedFrameBackground::resetCache() {
    checkThread();
    m_tiles.clear();
    m_cost = 0;
}
GpuImage SharedFrameBackground::tile(const BackgroundPatternTilePlan &plan) {
    const auto key = plan.cacheKey();
    if (auto found = m_tiles.find(key); found != m_tiles.end()) {
        found->used = ++m_tick;
        return found->image;
    }
    const auto raster = makeBackgroundPatternTile(plan);
    if (raster.isNull())
        return {};
    const auto image = m_gpu.upload(raster);
    const qint64 cost = std::max(qint64(image.size.width()) * image.size.height() * 8, qint64(1));
    constexpr qint64 budget = 64 * 1024 * 1024;
    // A single oversized tile may be used by this frame, but cannot evict and
    // then permanently exceed the cache's authored byte budget.
    if (cost > budget)
        return image;
    while (!m_tiles.isEmpty() && (m_tiles.size() >= 48 || m_cost + cost > budget)) {
        auto oldest = m_tiles.begin();
        for (auto it = m_tiles.begin(); it != m_tiles.end(); ++it)
            if (it->used < oldest->used)
                oldest = it;
        m_cost -= oldest->bytes;
        m_tiles.erase(oldest);
    }
    m_tiles.insert(key, CachedTile{image, cost, ++m_tick});
    m_cost += cost;
    return image;
}
GpuImage SharedFrameBackground::pattern(BackgroundPatternPreset preset, QSize canvas, double scale,
                                        double opacity, QPointF translation) {
    checkThread();
    const auto plan = backgroundPatternTilePlan(preset, canvas, scale, opacity);
    const auto base = m_gpu.composite(canvas, {}, plan.palette.background);
    if (plan.opacity <= 0)
        return base;
    const auto overlay = tile(plan);
    return overlay.view
               ? m_gpu.repeatOverlay(base, overlay, {plan.tileSize, plan.tileSize}, translation)
               : base;
}
GpuImage SharedFrameBackground::wallpaper(const GpuImage &source, QSize canvas, double blur) {
    checkThread();
    if (!source.view || source.size.width() <= 0 || source.size.height() <= 0 ||
        !std::isfinite(blur))
        throw std::invalid_argument("无效背景媒体或模糊参数。");
    const double scale = std::max(double(canvas.width()) / source.size.width(),
                                  double(canvas.height()) / source.size.height());
    const double scaledWidth = source.size.width() * scale,
                 scaledHeight = source.size.height() * scale;
    GpuLayer layer;
    layer.image = source;
    layer.destination = {(canvas.width() - scaledWidth) / 2, (canvas.height() - scaledHeight) / 2,
                         scaledWidth, scaledHeight};
    const CompositionRect logicalCanvas{0, 0, double(canvas.width()), double(canvas.height())};
    QSize workSize = canvas;
    if (blur > 6.0 && canvas.width() >= 128 && canvas.height() >= 128) {
        const double factor = blur > 24.0 ? 0.25 : 0.5;
        workSize = QSize(std::max(64, int(std::lround(canvas.width() * factor))),
                         std::max(64, int(std::lround(canvas.height() * factor))));
    }
    auto filled = m_gpu.transparentFrame(workSize, logicalCanvas);
    m_gpu.draw(filled, layer, D3D11ImagePipeline::Blend::replace);
    return blur > 0.01 ? m_gpu.blur(filled, blur, true) : filled;
}
GpuImage SharedFrameBackground::render(const FrameBackgroundScene &scene, QSize canvas,
                                       std::optional<GpuImage> source, double time) {
    checkThread();
    const auto kind = scene.source.kind;
    if ((scene.source.isImage() || scene.source.isVideo()) && source && source->view)
        return wallpaper(*source, canvas, scene.blurRadius);
    if (kind == BackgroundSource::Kind::pattern)
        return pattern(backgroundPatternPreset(scene.source.value), canvas, scene.patternScale,
                       scene.patternOpacity);
    if (kind == BackgroundSource::Kind::dynamicFlow) {
        if (!std::isfinite(time))
            throw std::invalid_argument("动态背景时间必须为有限数值。");
        const bool grid = scene.source.value == "赛博微流网格";
        if (grid || scene.source.value == "星辉漫步点阵") {
            const auto preset = grid ? BackgroundPatternPreset::obsidianGrid
                                     : BackgroundPatternPreset::midnightDots;
            const auto plan =
                backgroundPatternTilePlan(preset, canvas, scene.patternScale, scene.patternOpacity);
            // The source computes translation from the unquantized requested
            // tile size. Core Image's positive Y becomes negative top-left Y.
            const QPointF shift{
                std::fmod(time * plan.requestedSize * (grid ? .10 : .07), plan.requestedSize),
                -std::fmod(time * plan.requestedSize * (grid ? .065 : .04), plan.requestedSize)};
            // The source's movedGrid has an opaque authored base. Compositing
            // it over the radial glow therefore leaves exactly movedGrid.
            return pattern(preset, canvas, scene.patternScale, scene.patternOpacity, shift);
        }
        // 极光流体星云: a diagonal base and three drifting Gaussian blobs.
        const double alpha = std::clamp(scene.patternOpacity, 0.0, 1.0);
        const double w = canvas.width(), h = canvas.height(), shortEdge = std::min(w, h);
        GpuLayer base;
        base.unbounded = true;
        base.gradient = GpuGradient{GpuGradient::Kind::linear,  {0, h}, {w, 0}, 0, 0,
                                    QColor::fromRgbF(.025f, .085f, .20f),
                                    QColor::fromRgbF(.015f, .028f, .075f)};
        QVector<GpuLayer> layers{base};
        struct Phase {
            double x, y, radius;
            QColor color;
        };
        const Phase phases[3]{
            {.19, .27, .56, QColor::fromRgbF(.08f, .42f, .96f, float(.82 * alpha))},
            {.14, .22, .42, QColor::fromRgbF(.08f, .83f, .96f, float(.62 * alpha))},
            {.11, .17, .32, QColor::fromRgbF(.90f, .97f, 1.0f, float(.70 * alpha))}};
        for (int index = 0; index < 3; ++index) {
            const auto &phase = phases[index];
            const double offset = index * 2.18;
            // Core Image's positive Y becomes negative top-left Y.
            const QPointF center(w / 2 + std::cos(time * phase.x + offset) * w * .36,
                                 h / 2 - std::sin(time * phase.y + offset * .73) * h * .34);
            GpuLayer blob;
            blob.unbounded = true;
            blob.gradient = GpuGradient{GpuGradient::Kind::gaussian,
                                        center,
                                        {},
                                        shortEdge * phase.radius * scene.patternScale,
                                        0,
                                        phase.color,
                                        Qt::transparent};
            layers.push_back(blob);
        }
        return m_gpu.composite(canvas, layers);
    }
    return m_gpu.composite(canvas, {}, QColor::fromRgb(0x2d3342));
}
} // namespace dogsc
