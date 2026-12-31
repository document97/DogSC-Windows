// Windows counterpart of DogSCApp/TimelineCompositionBuilder.swift
// TimelinePreviewCompositionLoader.prepare and the file-level part of
// CameraLetterboxAnalysis.swift. There is no AVComposition on Windows: the
// prepared payload carries the shared media plan, which preview and export
// consume directly.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "editor/EditorMediaSession.h"
#include <functional>
#include <future>
#include <mutex>
#include <stdexcept>
namespace dogsc {
class TimelinePreviewMediaError : public std::runtime_error {
  public:
    enum class Kind { missingPrimaryRecording, missingDeclaredMedia, missingTrack, invalidTrackRange };
    TimelinePreviewMediaError(Kind, const QString &role = {});
    Kind kind() const {
        return m_kind;
    }
    QString role() const {
        return m_role;
    }

  private:
    Kind m_kind;
    QString m_role;
};

// Sync-point edits only change the camera clock, never its pixels. One
// analysis per file version is shared by every preparation generation,
// including callers that arrive while it is running; a nil result is cached
// too. At most eight versions are retained.
class CameraLetterboxAnalysisCache {
  public:
    using Analyzer = std::function<std::optional<NormalizedCrop>(const QString &path)>;
    using CancellableAnalyzer = std::function<std::optional<NormalizedCrop>(
        const QString &path, const std::function<bool()> &cancelled)>;
    explicit CameraLetterboxAnalysisCache(Analyzer analyzer, int limit = 8);
    explicit CameraLetterboxAnalysisCache(CancellableAnalyzer analyzer, int limit = 8);
    static CameraLetterboxAnalysisCache &shared();
    std::optional<NormalizedCrop> value(const QString &path,
                                        const std::function<bool()> &cancelled = {});

  private:
    CancellableAnalyzer m_analyzer;
    int m_limit;
    std::mutex m_mutex;
    std::map<QString, std::shared_future<std::optional<NormalizedCrop>>> m_tasks;
    QStringList m_order;
};

// Samples nine frames at 10%...90% of the asset duration with the preferred
// track transform applied and a 640 px bound, then picks the stable crop.
std::optional<NormalizedCrop> analyzeCameraLetterbox(const QString &path,
                                                     const std::function<bool()> &cancelled = {});

// Caches BS.1770-4 microphone calibration gain AND VAD speech activity ranges per
// file version in a single decode pass so preview and export apply identical
// vocal calibration and speech ducking without re-decoding.
struct MicrophoneAudioAnalysis {
    float calibrationGain = 1.0f;
    QVector<std::pair<double, double>> speechRanges;
};

class MicrophoneLoudnessCache {
  public:
    using Analyzer = std::function<float(const QString &path)>;
    using FullAnalyzer = std::function<MicrophoneAudioAnalysis(const QString &path)>;
    using CancellableFullAnalyzer = std::function<MicrophoneAudioAnalysis(
        const QString &path, const std::function<bool()> &cancelled)>;
    explicit MicrophoneLoudnessCache(Analyzer analyzer, int limit = 8);
    explicit MicrophoneLoudnessCache(FullAnalyzer analyzer, int limit = 8);
    explicit MicrophoneLoudnessCache(CancellableFullAnalyzer analyzer, int limit = 8);
    static MicrophoneLoudnessCache &shared();
    float gain(const QString &path, const std::function<bool()> &cancelled = {});
    QVector<std::pair<double, double>> speechRanges(const QString &path,
                                                    const std::function<bool()> &cancelled = {});
    MicrophoneAudioAnalysis analysis(const QString &path,
                                     const std::function<bool()> &cancelled = {});

  private:
    CancellableFullAnalyzer m_analyzer;
    int m_limit;
    std::mutex m_mutex;
    std::map<QString, std::shared_future<MicrophoneAudioAnalysis>> m_tasks;
    QStringList m_order;
};

MicrophoneAudioAnalysis analyzeMicrophoneAudio(const QString &path,
                                               const std::function<bool()> &cancelled = {});
float analyzeMicrophoneCalibrationGain(const QString &path,
                                       const std::function<bool()> &cancelled = {});

EditorPreparedMediaPayload
prepareTimelinePreviewMedia(const EditorMediaRequest &, const std::function<bool()> &cancelled,
                            CameraLetterboxAnalysisCache &letterbox =
                                CameraLetterboxAnalysisCache::shared(),
                            MicrophoneLoudnessCache &loudness = MicrophoneLoudnessCache::shared());
} // namespace dogsc
