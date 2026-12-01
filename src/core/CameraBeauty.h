// Ports DogSCApp/CameraBeautyRenderer.swift skin-masked smoothing & whitening
// for live camera preview, editor preview, and export on Windows.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "ProjectStyle.h"
#include <QImage>

namespace dogsc {

// Evaluates the smoothstepped YCbCr skin-tone mask weight [0, 1] matching
// upstream CameraBeautyRenderer's 32^3 CIColorCube.
float cameraBeautySkinWeight(int r, int g, int b);

// Evaluates the upstream 5-point tone-curve whitening lift for one channel [0, 1].
float cameraBeautyToneCurve(float x, float whitening);

// Applies skin-masked edge-preserving smoothing and tone-curve whitening to a
// camera frame. Returns the input image unchanged if !settings.isEnabled().
QImage applyCameraBeauty(const QImage &source, const CameraBeautySettings &settings);

} // namespace dogsc
