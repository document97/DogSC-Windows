#include "BackgroundPattern.h"
#include <QColorSpace>
#include <QPainter>
#include <QPainterPath>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace dogsc {
namespace {
QColor gray(double value, double alpha = 1) {
    return QColor::fromRgbF(value, value, value, alpha);
}
} // namespace
BackgroundPatternPreset backgroundPatternPreset(const QString &label) {
    const QStringList labels{"黑曜石网格", "工程白网格", "暗夜星阵", "建筑极简点", "立体等角网"};
    const auto index = labels.indexOf(label);
    if (index < 0)
        throw std::invalid_argument(("无效背景图案：" + label).toStdString());
    return static_cast<BackgroundPatternPreset>(index);
}
BackgroundPatternPalette backgroundPatternPalette(BackgroundPatternPreset preset) {
    switch (preset) {
    case BackgroundPatternPreset::obsidianGrid:
        return {gray(.060), gray(.24), {}};
    case BackgroundPatternPreset::engineeringWhiteGrid:
        return {gray(.970), gray(.79), {}};
    case BackgroundPatternPreset::midnightDots:
        return {gray(.065), {}, QColor::fromRgbF(.76f, .68f, .54f, .90f)};
    case BackgroundPatternPreset::architecturalDots:
        return {gray(.975), {}, gray(.58, .75)};
    case BackgroundPatternPreset::isometricMesh:
        return {gray(.075), QColor::fromRgbF(.31f, .29f, .26f), {}};
    }
    throw std::invalid_argument("无效背景图案枚举。");
}
BackgroundPatternTilePlan backgroundPatternTilePlan(BackgroundPatternPreset preset, QSizeF canvas,
                                                    double scale, double opacity) {
    if (!std::isfinite(canvas.width()) || !std::isfinite(canvas.height()) ||
        !std::isfinite(scale) || !std::isfinite(opacity))
        throw std::invalid_argument("背景图案参数必须为有限数值。");
    const auto palette = backgroundPatternPalette(preset);
    constexpr double fractions[]{.0425, .040, .032, .030, .050};
    const double shortEdge = std::max(std::min(canvas.width(), canvas.height()), 2.0);
    const double requested = std::max(shortEdge * fractions[static_cast<int>(preset)] * scale, 9.0);
    const double tile = std::round(requested * 2) / 2;
    const double alpha = std::round(std::clamp(opacity, 0.0, 1.0) * 100) / 100;
    // Source allocation failure leaves the authored solid background. The
    // Windows texture limit similarly declines an unrepresentable tile.
    const int pixels = tile <= 8192 ? std::max(static_cast<int>(std::ceil(tile * 2)), 2) : 0;
    return {preset, requested, tile, alpha, pixels, palette};
}
QString BackgroundPatternTilePlan::cacheKey() const {
    return QString("%1|%2|%3")
        .arg(static_cast<int>(preset))
        .arg(tileSize, 0, 'f', 1)
        .arg(opacity, 0, 'f', 2);
}
QImage makeBackgroundPatternTile(const BackgroundPatternTilePlan &plan) {
    if (plan.pixelTileSize <= 0 || plan.opacity <= 0)
        return {};
    QImage image(plan.pixelTileSize, plan.pixelTileSize, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return {};
    image.fill(Qt::transparent);
    image.setColorSpace(QColorSpace::SRgb);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(2, 2);
    const double lineWidth = std::max(plan.tileSize * .008, .75);
    if (plan.palette.stroke) {
        auto color = *plan.palette.stroke;
        color.setAlphaF(color.alphaF() * plan.opacity);
        painter.setPen(QPen(color, lineWidth, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
        painter.setBrush(Qt::NoBrush);
        if (plan.preset == BackgroundPatternPreset::isometricMesh) {
            QPainterPath path;
            path.moveTo(0, 0);
            path.lineTo(plan.tileSize, plan.tileSize);
            path.moveTo(0, plan.tileSize);
            path.lineTo(plan.tileSize, 0);
            painter.drawPath(path);
        } else {
            const double inset = lineWidth / 2;
            painter.drawRect(QRectF(inset, inset, std::max(plan.tileSize - lineWidth, 1.0),
                                    std::max(plan.tileSize - lineWidth, 1.0)));
        }
    }
    if (plan.palette.dot) {
        auto color = *plan.palette.dot;
        color.setAlphaF(color.alphaF() * plan.opacity);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        const bool dotPreset = plan.preset == BackgroundPatternPreset::midnightDots ||
                               plan.preset == BackgroundPatternPreset::architecturalDots;
        const double radius = std::max(plan.tileSize * (dotPreset ? .026 : .014), .8);
        painter.drawEllipse(
            QRectF(plan.tileSize / 2 - radius, plan.tileSize / 2 - radius, radius * 2, radius * 2));
    }
    return image;
}
} // namespace dogsc
