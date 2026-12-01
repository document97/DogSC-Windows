// DogSCApp/CameraLetterboxAnalysis.swift pure detection logic.
// 摄像头素材的黑边检测与裁剪：按内容亮度估计真实画面包围盒，
// 预览与导出共用同一份检测结果。
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "ProjectStyle.h"
#include <QImage>
#include <QRectF>
#include <QSizeF>
#include <optional>
namespace dogsc::CameraLetterboxAnalysis {
// Normalized top-left-origin content box of one decoded frame, or nullopt when
// there is no trustworthy letterbox (bars < 3% or content < 20%).
std::optional<NormalizedCrop> contentBounds(const QImage &image);
// Median crop of the largest near-identical group; one corrupt or dark frame
// cannot move the whole project's camera framing.
std::optional<NormalizedCrop> stableCrop(const QVector<NormalizedCrop> &candidates);
// Pixel rectangle in a top-left-origin image (Qt/D3D). Core Image needed a
// y flip; the normalized crop already shares this origin.
QRectF pixelCropRect(QSizeF sourceSize, const NormalizedCrop &crop);
// Geometry (PIP aspect) must use the size after removing the bars.
std::optional<QSizeF> croppedDisplaySize(std::optional<QSizeF> size,
                                         const std::optional<NormalizedCrop> &crop);
// The nine sampling fractions 0.1 ... 0.9 used against the asset duration.
QVector<double> samplingFractions();
} // namespace dogsc::CameraLetterboxAnalysis
