// RecorderCore/ExportPolicy.swift. Copyright (c) 2026 神烦老狗. MIT.
#pragma once
#include "Primitives.h" // exportVideoBitrate
#include "RecorderProject.h"
namespace dogsc {
struct RequiredProjectMedia {
    bool screenVideo = true, systemAudio = false, cameraVideo = false, microphoneAudio = false,
         backgroundImage = false, backgroundVideo = false;
    explicit RequiredProjectMedia(const RecorderProject &project);
};
constexpr int exportAudioBitrate = 192000;
ExportVideoCodec exportVideoCodec(int width, int height);
// v0.2.0 ExportEncodingPolicy.videoBitrate: pixel-interpolated delivery target
// scaled by quality tier (compact 0.6x / high 1.0x / maximum 1.5x) and codec (HEVC 0.75x).
int exportDeliveryVideoBitrate(int width, int height, int frameRate,
                               ExportVideoCodec codec = ExportVideoCodec::h264,
                               ExportQuality quality = ExportQuality::high);
} // namespace dogsc
