#include "ExportPolicy.h"
#include <algorithm>
namespace dogsc {
RequiredProjectMedia::RequiredProjectMedia(const RecorderProject &p) {
    QVector<QString> ids;
    if (p.timeline.sourceSequence.segments)
        for (const auto &s : *p.timeline.sourceSequence.segments)
            ids.push_back(s.id);
    else
        ids.push_back("00000000-0000-4000-8000-000000000001");
    for (const auto &id : ids) {
        const auto override = p.timeline.primarySegmentAudioOverrides.value(id);
        systemAudio |= !override.isSystemMuted.value_or(p.audio.isSystemMuted) &&
                       override.systemVolume.value_or(p.audio.systemVolume) > 0;
        microphoneAudio |= p.media && p.media->microphone &&
                           !override.isMicrophoneMuted.value_or(p.audio.isMicrophoneMuted) &&
                           override.microphoneVolume.value_or(p.audio.microphoneVolume) > 0;
    }
    cameraVideo = p.media && p.media->camera && !p.camera.isHidden;
    backgroundImage = p.canvas.backgroundSource.isImage();
    backgroundVideo = p.canvas.backgroundSource.isVideo();
}
ExportVideoCodec exportVideoCodec(int width, int height) {
    return std::max(width, height) > 4096 ? ExportVideoCodec::hevc : ExportVideoCodec::h264;
}
int exportDeliveryVideoBitrate(int width, int height, int frameRate, ExportVideoCodec codec,
                               ExportQuality quality) {
    struct Anchor {
        double pixels;
        double fps30;
        double fps60;
    };
    constexpr Anchor anchors[4] = {
        {1280.0 * 720.0, 5000000.0, 7500000.0},
        {1920.0 * 1080.0, 8000000.0, 12000000.0},
        {2560.0 * 1440.0, 16000000.0, 24000000.0},
        {3840.0 * 2160.0, 40000000.0, 55000000.0},
    };
    const double pixels = double(std::max(width, 1)) * double(std::max(height, 1));
    const double fps = double(std::max(frameRate, 1));
    const auto rate = [fps](const Anchor &a) {
        if (fps <= 30.0)
            return a.fps30 * fps / 30.0;
        if (fps >= 60.0)
            return a.fps60 * fps / 60.0;
        return a.fps30 + (a.fps60 - a.fps30) * (fps - 30.0) / 30.0;
    };
    double referenceRate = rate(anchors[0]) * pixels / anchors[0].pixels;
    int upperIndex = -1;
    for (int i = 0; i < 4; ++i) {
        if (anchors[i].pixels >= pixels) {
            upperIndex = i;
            break;
        }
    }
    if (upperIndex > 0) {
        const auto &lower = anchors[upperIndex - 1];
        const auto &upper = anchors[upperIndex];
        const double fraction = (pixels - lower.pixels) / (upper.pixels - lower.pixels);
        referenceRate = rate(lower) + (rate(upper) - rate(lower)) * fraction;
    } else if (upperIndex < 0) {
        const auto &last = anchors[3];
        referenceRate = rate(last) * pixels / last.pixels;
    }
    const double qualityScale = quality == ExportQuality::compact   ? 0.6
                                : quality == ExportQuality::maximum ? 1.5
                                                                    : 1.0;
    const double codecScale = codec == ExportVideoCodec::hevc ? 0.75 : 1.0;
    return int(std::llround(std::max(referenceRate * qualityScale * codecScale, 250000.0)));
}
} // namespace dogsc
