// RecorderCore/CursorRenderGeometry.swift. Copyright (c) 2026 神烦老狗. MIT.
#pragma once
#include "ProjectStyle.h"
namespace dogsc {
struct CursorAssetMetrics {
    bool operator==(const CursorAssetMetrics &) const = default;
    CompositionPoint hotspot;
    QSizeF intrinsicSize;
    HexColor clickColor;
    double scaleReferenceHeight = 0;
    CursorAssetMetrics(CompositionPoint hotspot, QSizeF size, HexColor color,
                       std::optional<double> reference = std::nullopt)
        : hotspot(hotspot), intrinsicSize(size), clickColor(color),
          scaleReferenceHeight(reference.value_or(size.height())) {}
};
struct CursorRenderLayout {
    bool operator==(const CursorRenderLayout &) const = default;
    CompositionPoint origin;
    QSizeF size;
    CompositionPoint pointer;
    double clickDiameter = 0, clickLineWidth = 0, clickEffectHeight = 0;
};
struct CursorClickGeometryFrame {
    CursorClickEffectStyle style = CursorClickEffectStyle::none;
    double progress = 0, primaryDiameter = 0, primaryLineWidth = 0, primaryOpacity = 0;
    bool primaryIsFilled = false;
    double primaryGlowRadius = 0, secondaryDiameter = 0, secondaryLineWidth = 0,
           secondaryOpacity = 0;
    bool secondaryIsFilled = false;
    double secondaryGlowRadius = 0, accentOffset = 0, accentSize = 0, accentOpacity = 0,
           maxFootprintDiameter = 0;
};
std::optional<CursorRenderLayout> cursorLayout(CompositionPoint pointer, double canvasShortEdge,
                                               double styleSize, const CursorAssetMetrics &metrics);
std::optional<CursorClickGeometryFrame> cursorClickGeometry(CursorClickEffectStyle style,
                                                            double progress, double baseHeight,
                                                            double opacityMultiplier = 1,
                                                            double scaleMultiplier = 1);
} // namespace dogsc
