// FrameScene.swift openingSample/openingRect/stickerAnimationTransform.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "ProjectTimeline.h"
namespace dogsc {
struct OpeningSample {
    double opacity = 1, scale = 1;
    CompositionPoint offset;
    double rotationX = 0, rotationY = 0, perspective = 0, remaining = 0;
};
OpeningSample openingSample(OpeningSequenceElement element, const OpeningSequence &sequence,
                            const QVector<OpeningSequenceElement> &active, double time,
                            double canvasWidth, double canvasHeight);
CompositionRect openingRect(CompositionRect rect, const OpeningSample &sample);
struct StickerAnimationTransform {
    double scale = 1;
    CompositionPoint offset;
};
StickerAnimationTransform stickerAnimationTransform(StickerAnimationPreset preset, double progress,
                                                    CompositionPoint position, double width);
} // namespace dogsc
