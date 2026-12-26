#pragma once
#include "ProjectTimeline.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

namespace dogsc {

struct SpeechPauseCandidate {
    bool operator==(const SpeechPauseCandidate &) const = default;
    double start = 0.0;
    double end = 0.0;
    double duration = 0.0;
    double confidence = 0.0;
    double rmsDb = -90.0;
    QJsonObject toJson() const;
};

struct SpeechRepeatCandidate {
    bool operator==(const SpeechRepeatCandidate &) const = default;
    QString firstCueId;
    QString secondCueId;
    double similarity = 0.0;
    double suggestedCutStart = 0.0;
    double suggestedCutEnd = 0.0;
    QString reason;
    QJsonObject toJson() const;
};

class SpeechAnalysis {
  public:
    // Detects silence/breath pauses from raw mono float PCM samples (-1.0 .. 1.0).
    static QVector<SpeechPauseCandidate> analyzePausesFromWaveform(const QVector<float> &samples,
                                                                   int sampleRate,
                                                                   double minPauseSeconds = 0.45,
                                                                   double noiseFloorDb = -38.0);

    // Detects silence/breath pauses from normalized waveform envelope peaks (0.0 .. 1.0).
    static QVector<SpeechPauseCandidate> analyzePausesFromPeaks(const QVector<float> &peaks,
                                                                double durationSeconds,
                                                                double minPauseSeconds = 0.45,
                                                                double noiseFloorDb = -34.0);

    // Compares adjacent/nearby subtitle utterances (Chinese & English) to flag retakes/false starts.
    static QVector<SpeechRepeatCandidate> detectRepeatedTakes(const QVector<SubtitleCue> &cues,
                                                              double minSimilarity = 0.55,
                                                              double maxGapSeconds = 8.0);

    // Merges incoming ASR/SRT cues while preserving any manually edited existing cues verbatim.
    static QVector<SubtitleCue> alignSubtitlesPreservingEdits(
        const QVector<SubtitleCue> &existingCues, const QVector<SubtitleCue> &incomingCues);

    static QJsonArray pausesToJson(const QVector<SpeechPauseCandidate> &pauses);
    static QJsonArray repeatsToJson(const QVector<SpeechRepeatCandidate> &repeats);
};

} // namespace dogsc
