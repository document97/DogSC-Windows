// Windows adapter for DogSCApp/MediaAnalysis.swift MediaAnalyzer.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "core/MediaAnalysis.h"
#include <QSizeF>
#include <QString>
#include <array>
#include <functional>
namespace dogsc {
// A present track whose range is not numeric keeps timeRange empty so callers
// can tell "absent" from "invalid" (TimelinePreviewMediaError semantics).
struct MediaTrackProbe {
    std::optional<MediaTimeRange> timeRange;
    std::optional<QSizeF> displaySize; // naturalSize through preferredTransform
    std::optional<double> nominalFrameRate;
    std::array<double, 4> transform{1, 0, 0, 1}; // preferredTransform [a b c d]
};
struct MediaFileProbe {
    double assetDuration = 0; // 0 when unknown, like a non-finite AVAsset duration
    std::optional<MediaTrackProbe> video, audio; // first track of each kind
};
// Blocking; run on a worker. Timeline availability comes from the files that
// exist, never from the recorder toggles used when the project was created.
namespace MediaAnalyzer {
MediaFileProbe probe(const QString &path);
MediaAssetInventory inspect(const QString &path);
// Normalized peaks from the actual PCM stream, bucketed by presentation time.
// Silence stays zero. Throws MediaAnalysisError or MediaAnalysisCancelled.
QVector<double> waveform(const QString &path, qsizetype sampleCount = 160,
                         const std::function<bool()> &cancelled = [] { return false; });
} // namespace MediaAnalyzer
} // namespace dogsc
