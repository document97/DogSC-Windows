// SharedFrameRenderer.swift patternTileSize/palette/makePatternTile.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include <QColor>
#include <QImage>
#include <QSizeF>
#include <optional>
namespace dogsc {
enum class BackgroundPatternPreset {
    obsidianGrid,
    engineeringWhiteGrid,
    midnightDots,
    architecturalDots,
    isometricMesh
};
BackgroundPatternPreset backgroundPatternPreset(const QString &label);
struct BackgroundPatternPalette {
    QColor background;
    std::optional<QColor> stroke, dot;
};
struct BackgroundPatternTilePlan {
    BackgroundPatternPreset preset;
    double requestedSize = 0, tileSize = 0, opacity = 0;
    int pixelTileSize = 0;
    BackgroundPatternPalette palette;
    QString cacheKey() const;
};
BackgroundPatternPalette backgroundPatternPalette(BackgroundPatternPreset);
BackgroundPatternTilePlan backgroundPatternTilePlan(BackgroundPatternPreset, QSizeF canvas,
                                                    double scale, double opacity);
QImage makeBackgroundPatternTile(const BackgroundPatternTilePlan &);
} // namespace dogsc
