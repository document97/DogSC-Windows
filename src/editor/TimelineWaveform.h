// DogSCApp/EditorTimelineWaveformCache.swift, EditorTimelineMergedWaveform.swift
// and the EditorTimelineWaveformData/Loader types of EditorTimelineView.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "EditorSessionContext.h"
#include "TimelinePresentation.h"
#include "core/MediaTimeline.h"
#include <QPainterPath>
#include <functional>
#include <mutex>
namespace dogsc {
struct EditorTimelineWaveformData {
    EditorMediaFileVersion version;
    MediaTimeRange sourceRange;
    QVector<double> samples;
    double displayGain = 1;
    EditorTimelineWaveformData(EditorMediaFileVersion, MediaTimeRange, QVector<double>);
    bool operator==(const EditorTimelineWaveformData &) const = default;
};

// Small, source-versioned waveform cache shared by editor generations. It lives
// in the user cache directory, never in the project package, so a cache failure
// can never damage or dirty authored data. Thread-safe like the Swift actor.
class EditorTimelineWaveformCache {
  public:
    explicit EditorTimelineWaveformCache(QString directory = {}, int entryLimit = 24);
    static EditorTimelineWaveformCache &shared();
    std::optional<QVector<double>> samples(const EditorMediaInput &, MediaTimeRange sourceRange,
                                           qsizetype sampleCount);
    void store(const QVector<double> &, const EditorMediaInput &, MediaTimeRange sourceRange,
               qsizetype sampleCount);
    QString directory() const {
        return m_directory;
    }
    QString cachePath(const EditorMediaInput &, MediaTimeRange, qsizetype sampleCount) const;

  private:
    void removeOverflowEntries();
    QString m_directory;
    int m_entryLimit;
    std::mutex m_mutex;
};

namespace EditorTimelineWaveformLoader {
// Platform decoder (MediaAnalyzer::waveform on Windows); throws on failure.
using Analyze = std::function<QVector<double>(const QString &path, qsizetype sampleCount,
                                              const std::function<bool()> &cancelled)>;
qsizetype sampleCount(MediaTimeRange sourceRange);
std::optional<EditorTimelineWaveformData>
load(const std::optional<EditorMediaInput> &, std::optional<MediaTimeRange> sourceRange,
     const std::optional<EditorTimelineWaveformData> &cached, const Analyze &,
     EditorTimelineWaveformCache &cache = EditorTimelineWaveformCache::shared(),
     const std::function<bool()> &cancelled = [] { return false; });
} // namespace EditorTimelineWaveformLoader

// Both committed and draft waveforms use the same immutable audio placement;
// pixel sampling reads cached PCM peaks and never reloads the recording.
struct WaveformEnvelopeChannel {
    EditorTimelineWaveformData data;
    TimelineMediaPlan plan;
    QVector<TimelineWaveformGainRange> gains;
    double amplitude(double outputTime) const;
    bool operator==(const WaveformEnvelopeChannel &) const;
};
struct WaveformEnvelopeRequest {
    QVector<WaveformEnvelopeChannel> channels;
    qsizetype count = 2;
    double start = 0, duration = 0;
    // EditorTimelineMergedWaveform.request: one envelope cell per 2 px.
    static WaveformEnvelopeRequest merged(const std::optional<EditorTimelineWaveformData> &system,
                                          const std::optional<EditorTimelineWaveformData> &mic,
                                          const std::optional<TimelineMediaPlan> &systemPlan,
                                          const std::optional<TimelineMediaPlan> &micPlan,
                                          const QVector<TimelineWaveformGainRange> &systemGains,
                                          const QVector<TimelineWaveformGainRange> &micGains,
                                          double width, double outputStart, double outputDuration);
    // nullopt only when cancelled; no channels yields an empty envelope.
    std::optional<QVector<double>>
    sample(const std::function<bool()> &cancelled = [] { return false; }) const;
    bool operator==(const WaveformEnvelopeRequest &) const = default;
};
// One immutable envelope per visible window; the lock never covers media state.
class WaveformEnvelopeCache {
  public:
    std::optional<QVector<double>>
    samples(const WaveformEnvelopeRequest &,
            const std::function<bool()> &cancelled = [] { return false; });

  private:
    std::mutex m_mutex;
    std::optional<WaveformEnvelopeRequest> m_request;
    std::optional<QVector<double>> m_values;
};
// WaveformEnvelopeShape; expansion animates 0 (compact band) to 1 (expanded).
QPainterPath waveformEnvelopePath(const QVector<double> &samples, double expansion,
                                  const QRectF &rect);
} // namespace dogsc
