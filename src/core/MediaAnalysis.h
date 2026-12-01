// DogSCApp/MediaAnalysis.swift timestamped PCM accumulator and inventory.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "Primitives.h"
#include <functional>
#include <span>
namespace dogsc {
struct MediaAssetInventory {
    double duration = 0;
    std::optional<double> videoWidth, videoHeight;
    std::optional<MediaTimeRange> videoTimeRange, audioTimeRange;
    std::optional<double> videoFrameRate;
    bool hasVideo() const { return videoTimeRange.has_value(); }
    bool hasAudio() const { return audioTimeRange.has_value(); }
};
enum class MediaAnalysisErrorKind {
    missingAudioTrack, cannotReadAudio, unsupportedAudioFormat, invalidAudioTimeRange, readerFailed
};
class MediaAnalysisError : public std::runtime_error {
  public:
    explicit MediaAnalysisError(MediaAnalysisErrorKind, QString detail = {});
    MediaAnalysisErrorKind kind() const { return m_kind; }
  private:
    MediaAnalysisErrorKind m_kind;
};
class MediaAnalysisCancelled : public std::runtime_error {
  public:
    MediaAnalysisCancelled() : std::runtime_error("媒体分析已取消。") {}
};
class TimestampedWaveformAccumulator {
  public:
    explicit TimestampedWaveformAccumulator(MediaTimeRange, qsizetype sampleCount);
    const MediaTimeRange &timeRange() const { return m_timeRange; }
    const QVector<double> &peaks() const { return m_peaks; }
    void record(double peak, double presentationTime);
    void record(std::span<const qint16> interleavedPCM, qsizetype channels, double sampleRate,
                double presentationTime,
                const std::function<bool()> &cancelled = [] { return false; });
    QVector<double> normalizedSamples() const;
  private:
    MediaTimeRange m_timeRange;
    QVector<double> m_peaks;
    static qsizetype frameBoundary(double time, double presentationTime, double sampleRate,
                                    qsizetype frameCount);
};
} // namespace dogsc
