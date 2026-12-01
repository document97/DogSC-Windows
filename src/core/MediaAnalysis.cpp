#include "MediaAnalysis.h"
#include <algorithm>
#include <cmath>
#include <limits>
namespace dogsc {
namespace {
QString message(MediaAnalysisErrorKind kind, const QString &detail) {
    switch (kind) {
    case MediaAnalysisErrorKind::missingAudioTrack: return "媒体中没有可用的音频轨。";
    case MediaAnalysisErrorKind::cannotReadAudio: return "无法创建音频读取器。";
    case MediaAnalysisErrorKind::unsupportedAudioFormat: return "音频轨格式无法用于波形分析。";
    case MediaAnalysisErrorKind::invalidAudioTimeRange: return "音频轨的时间范围为空或无效。";
    case MediaAnalysisErrorKind::readerFailed: return "音频分析失败：" + detail;
    }
    return "音频分析失败。";
}
} // namespace
MediaAnalysisError::MediaAnalysisError(MediaAnalysisErrorKind kind, QString detail)
    : std::runtime_error(message(kind, detail).toStdString()), m_kind(kind) {}
TimestampedWaveformAccumulator::TimestampedWaveformAccumulator(MediaTimeRange range, qsizetype count)
    : m_timeRange(range), m_peaks(std::max(count, qsizetype(1)), 0) {}
void TimestampedWaveformAccumulator::record(double peak, double time) {
    if (!std::isfinite(peak) || peak < 0)
        return;
    const auto bucket = m_timeRange.bucketIndex(time, static_cast<int>(m_peaks.size()));
    if (bucket)
        m_peaks[*bucket] = std::max(m_peaks[*bucket], peak);
}
qsizetype TimestampedWaveformAccumulator::frameBoundary(double time, double presentationTime,
                                                        double sampleRate, qsizetype frameCount) {
    const double raw = (time - presentationTime) * sampleRate;
    if (raw <= 0)
        return 0;
    if (raw >= double(frameCount))
        return frameCount;
    const double tolerance = std::max(std::abs(raw), 1.0) *
                             std::numeric_limits<double>::epsilon() * 16;
    return static_cast<qsizetype>(std::clamp(std::ceil(raw - tolerance), 0.0, double(frameCount)));
}
void TimestampedWaveformAccumulator::record(std::span<const qint16> pcm, qsizetype channels,
                                            double rate, double time,
                                            const std::function<bool()> &cancelled) {
    if (channels <= 0 || !std::isfinite(rate) || rate <= 0 || !std::isfinite(time) || pcm.empty())
        return;
    const auto frameCount = static_cast<qsizetype>(pcm.size() / size_t(channels));
    if (frameCount <= 0)
        return;
    const double bufferEnd = time + double(frameCount) / rate;
    const double clippedStart = std::max(time, m_timeRange.start);
    const double clippedEnd = std::min(bufferEnd, m_timeRange.end());
    if (!(clippedStart < clippedEnd))
        return;
    const double bucketDuration = m_timeRange.duration / double(m_peaks.size());
    if (!std::isfinite(bucketDuration) || bucketDuration <= 0)
        return;
    const auto bucketAt = [&](double timestamp) {
        const auto raw = std::floor((timestamp - m_timeRange.start) / bucketDuration);
        return static_cast<qsizetype>(std::clamp(raw, 0.0, double(m_peaks.size() - 1)));
    };
    const auto first = bucketAt(clippedStart);
    const double finalIncludedTime = std::max(clippedStart, clippedEnd - .5 / rate);
    const auto last = bucketAt(finalIncludedTime);
    for (qsizetype bucket = first; bucket <= last; ++bucket) {
        if ((bucket & 63) == 0 && cancelled())
            throw MediaAnalysisCancelled();
        const double bucketStart = m_timeRange.start + double(bucket) * bucketDuration;
        const double bucketEnd = bucketStart + bucketDuration;
        const auto from = frameBoundary(bucketStart, time, rate, frameCount);
        const auto to = frameBoundary(bucketEnd, time, rate, frameCount);
        if (from >= to)
            continue;
        const auto sampleStart = from * channels;
        const auto sampleEnd = std::min(to * channels, static_cast<qsizetype>(pcm.size()));
        qint32 magnitude = 0;
        for (auto i = sampleStart; i < sampleEnd; ++i) {
            const auto sample = qint32(pcm[size_t(i)]);
            magnitude = std::max(magnitude, sample >= 0 ? sample : -sample);
        }
        m_peaks[bucket] = std::max(m_peaks[bucket], double(magnitude) / 32768);
    }
}
QVector<double> TimestampedWaveformAccumulator::normalizedSamples() const {
    QVector<double> result;
    result.reserve(m_peaks.size());
    for (const double peak : m_peaks) {
        if (peak <= .012) {
            result.push_back(0);
            continue;
        }
        const double elevated = (peak - .012) / (1 - .012);
        result.push_back(std::clamp(std::pow(elevated, .95), 0.0, 1.0));
    }
    return result;
}
} // namespace dogsc
