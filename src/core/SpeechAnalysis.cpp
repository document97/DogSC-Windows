#include "SpeechAnalysis.h"
#include <QSet>
#include <algorithm>
#include <cmath>

namespace dogsc {
namespace {

constexpr double kMinLinearAmplitude = 1e-6;

double linearToDb(double amplitude) {
    return 20.0 * std::log10(std::max(amplitude, kMinLinearAmplitude));
}

QString normalizeUtterance(const QString &text) {
    QString out;
    out.reserve(text.size());
    for (const QChar ch : text) {
        if (ch.isLetterOrNumber())
            out.append(ch.toLower());
        else if (ch.isSpace() && !out.isEmpty() && out.back() != QLatin1Char(' '))
            out.append(QLatin1Char(' '));
    }
    return out.trimmed();
}

QStringList tokenizeUtterance(const QString &normalized) {
    QStringList tokens;
    QString latinWord;
    auto flushLatin = [&] {
        if (!latinWord.isEmpty()) {
            tokens.append(latinWord);
            latinWord.clear();
        }
    };
    for (const QChar ch : normalized) {
        if (ch.isSpace()) {
            flushLatin();
            continue;
        }
        if (ch.unicode() >= 0x4E00 && ch.unicode() <= 0x9FFF) {
            flushLatin();
            tokens.append(QString(ch));
        } else {
            latinWord.append(ch);
        }
    }
    flushLatin();
    return tokens;
}

double computeUtteranceSimilarity(const QString &aText, const QString &bText, bool *isFalseStart) {
    const QString aNorm = normalizeUtterance(aText);
    const QString bNorm = normalizeUtterance(bText);
    if (aNorm.isEmpty() || bNorm.isEmpty())
        return 0.0;
    if (aNorm == bNorm) {
        if (isFalseStart)
            *isFalseStart = false;
        return 1.0;
    }

    const QStringList aTokens = tokenizeUtterance(aNorm);
    const QStringList bTokens = tokenizeUtterance(bNorm);
    if (aTokens.isEmpty() || bTokens.isEmpty())
        return 0.0;

    // Prefix / false-start check: shorter first cue starts the second cue cleanly.
    const int minLen = std::min(aTokens.size(), bTokens.size());
    int prefixMatches = 0;
    while (prefixMatches < minLen && aTokens[prefixMatches] == bTokens[prefixMatches])
        ++prefixMatches;

    double prefixScore = 0.0;
    if (aTokens.size() >= 2 && aTokens.size() <= bTokens.size() &&
        prefixMatches >= std::max(2, static_cast<int>(std::ceil(aTokens.size() * 0.7)))) {
        prefixScore = static_cast<double>(prefixMatches) / static_cast<double>(aTokens.size());
        if (isFalseStart)
            *isFalseStart = (bTokens.size() > aTokens.size());
    }

    QSet<QString> aSet(aTokens.begin(), aTokens.end());
    QSet<QString> bSet(bTokens.begin(), bTokens.end());
    int intersection = 0;
    for (const QString &tok : aSet) {
        if (bSet.contains(tok))
            ++intersection;
    }
    const int unionCount = aSet.size() + bSet.size() - intersection;
    const double jaccard =
        unionCount > 0 ? static_cast<double>(intersection) / static_cast<double>(unionCount) : 0.0;

    if (prefixScore > jaccard)
        return prefixScore;
    if (isFalseStart)
        *isFalseStart = false;
    return jaccard;
}

double overlapRatio(const OverlayTiming &a, const OverlayTiming &b) {
    const double start = std::max(a.startTime, b.startTime);
    const double end = std::min(a.endTime(), b.endTime());
    if (end <= start)
        return 0.0;
    const double minDur = std::min(a.duration, b.duration);
    return minDur > 1e-6 ? (end - start) / minDur : 0.0;
}

} // namespace

QJsonObject SpeechPauseCandidate::toJson() const {
    return QJsonObject{
        {QStringLiteral("start"), start},
        {QStringLiteral("end"), end},
        {QStringLiteral("duration"), duration},
        {QStringLiteral("confidence"), confidence},
        {QStringLiteral("rmsDb"), rmsDb},
    };
}

QJsonObject SpeechRepeatCandidate::toJson() const {
    return QJsonObject{
        {QStringLiteral("firstCueId"), firstCueId},
        {QStringLiteral("secondCueId"), secondCueId},
        {QStringLiteral("similarity"), similarity},
        {QStringLiteral("suggestedCutStart"), suggestedCutStart},
        {QStringLiteral("suggestedCutEnd"), suggestedCutEnd},
        {QStringLiteral("reason"), reason},
    };
}

QVector<SpeechPauseCandidate> SpeechAnalysis::analyzePausesFromWaveform(
    const QVector<float> &samples, int sampleRate, double minPauseSeconds, double noiseFloorDb) {
    QVector<SpeechPauseCandidate> results;
    if (samples.isEmpty() || sampleRate <= 0)
        return results;

    const double minPause = std::max(0.12, minPauseSeconds);
    const int hopSamples = std::max(1, static_cast<int>(std::round(sampleRate * 0.020))); // 20 ms
    const int winSamples = std::max(hopSamples, static_cast<int>(std::round(sampleRate * 0.030)));
    const int totalSamples = samples.size();
    const double totalDuration = static_cast<double>(totalSamples) / static_cast<double>(sampleRate);

    QVector<double> frameDb;
    QVector<double> frameTime;
    for (int offset = 0; offset < totalSamples; offset += hopSamples) {
        const int end = std::min(totalSamples, offset + winSamples);
        double sumSq = 0.0;
        for (int i = offset; i < end; ++i) {
            const double s = static_cast<double>(samples[i]);
            sumSq += s * s;
        }
        const double rms = std::sqrt(sumSq / static_cast<double>(std::max(1, end - offset)));
        frameDb.append(linearToDb(rms));
        frameTime.append(static_cast<double>(offset) / static_cast<double>(sampleRate));
    }

    const double hopSec = static_cast<double>(hopSamples) / static_cast<double>(sampleRate);
    int runStart = -1;
    for (int i = 0; i <= frameDb.size(); ++i) {
        const bool silent = (i < frameDb.size()) && (frameDb[i] <= noiseFloorDb);
        if (silent) {
            if (runStart < 0)
                runStart = i;
        } else if (runStart >= 0) {
            const double rawStart = frameTime[runStart];
            const double rawEnd = std::min(totalDuration, frameTime[i - 1] + hopSec);
            const double rawDur = rawEnd - rawStart;
            if (rawDur >= minPause) {
                // Speech-edge tightening: leave a tiny breathing margin when bounded by speech.
                const double leadGuard = (runStart > 0 && rawDur > 0.25) ? 0.035 : 0.0;
                const double tailGuard = (i < frameDb.size() && rawDur > 0.25) ? 0.035 : 0.0;
                const double start = rawStart + leadGuard;
                const double end = std::max(start + 0.05, rawEnd - tailGuard);
                double sumDb = 0.0;
                for (int k = runStart; k < i; ++k)
                    sumDb += frameDb[k];
                const double avgDb = sumDb / static_cast<double>(std::max(1, i - runStart));
                const double depthFactor = std::clamp((noiseFloorDb - avgDb) / 18.0, 0.2, 1.0);
                const double durFactor = std::clamp((end - start) / (minPause * 2.0), 0.35, 1.0);
                SpeechPauseCandidate c;
                c.start = start;
                c.end = end;
                c.duration = end - start;
                c.rmsDb = avgDb;
                c.confidence = std::clamp(0.55 * depthFactor + 0.45 * durFactor, 0.0, 1.0);
                results.append(c);
            }
            runStart = -1;
        }
    }
    return results;
}

QVector<SpeechPauseCandidate> SpeechAnalysis::analyzePausesFromPeaks(
    const QVector<float> &peaks, double durationSeconds, double minPauseSeconds,
    double noiseFloorDb) {
    QVector<SpeechPauseCandidate> results;
    if (peaks.isEmpty() || durationSeconds <= 0.0)
        return results;

    const double minPause = std::max(0.12, minPauseSeconds);
    const double binSec = durationSeconds / static_cast<double>(peaks.size());
    int runStart = -1;
    for (int i = 0; i <= peaks.size(); ++i) {
        const double db = (i < peaks.size()) ? linearToDb(std::abs(peaks[i])) : 0.0;
        const bool silent = (i < peaks.size()) && (db <= noiseFloorDb);
        if (silent) {
            if (runStart < 0)
                runStart = i;
        } else if (runStart >= 0) {
            const double start = runStart * binSec;
            const double end = std::min(durationSeconds, i * binSec);
            const double dur = end - start;
            if (dur >= minPause) {
                double sumDb = 0.0;
                for (int k = runStart; k < i; ++k)
                    sumDb += linearToDb(std::abs(peaks[k]));
                const double avgDb = sumDb / static_cast<double>(std::max(1, i - runStart));
                const double depthFactor = std::clamp((noiseFloorDb - avgDb) / 18.0, 0.2, 1.0);
                const double durFactor = std::clamp(dur / (minPause * 2.0), 0.35, 1.0);
                SpeechPauseCandidate c;
                c.start = start;
                c.end = end;
                c.duration = dur;
                c.rmsDb = avgDb;
                c.confidence = std::clamp(0.55 * depthFactor + 0.45 * durFactor, 0.0, 1.0);
                results.append(c);
            }
            runStart = -1;
        }
    }
    return results;
}

QVector<SpeechRepeatCandidate> SpeechAnalysis::detectRepeatedTakes(
    const QVector<SubtitleCue> &cues, double minSimilarity, double maxGapSeconds) {
    QVector<SpeechRepeatCandidate> results;
    if (cues.size() < 2)
        return results;

    QVector<SubtitleCue> sorted = cues;
    std::sort(sorted.begin(), sorted.end(), [](const SubtitleCue &a, const SubtitleCue &b) {
        return a.timing.startTime < b.timing.startTime;
    });

    for (int i = 0; i < sorted.size(); ++i) {
        const int maxJ = std::min(static_cast<int>(sorted.size()) - 1, i + 3);
        double bestSim = 0.0;
        int bestJ = -1;
        bool bestFalseStart = false;
        for (int j = i + 1; j <= maxJ; ++j) {
            const double gap = sorted[j].timing.startTime - sorted[i].timing.endTime();
            if (gap > maxGapSeconds)
                break;
            bool falseStart = false;
            const double sim =
                computeUtteranceSimilarity(sorted[i].text, sorted[j].text, &falseStart);
            if (sim >= minSimilarity && sim > bestSim) {
                bestSim = sim;
                bestJ = j;
                bestFalseStart = falseStart;
            }
        }
        if (bestJ >= 0) {
            SpeechRepeatCandidate rep;
            rep.firstCueId = sorted[i].id;
            rep.secondCueId = sorted[bestJ].id;
            rep.similarity = bestSim;
            rep.suggestedCutStart = sorted[i].timing.startTime;
            rep.suggestedCutEnd = sorted[i].timing.endTime();
            rep.reason = bestFalseStart ? QStringLiteral("口误起头重说") : QStringLiteral("重复片段/重录");
            results.append(rep);
        }
    }
    return results;
}

QVector<SubtitleCue> SpeechAnalysis::alignSubtitlesPreservingEdits(
    const QVector<SubtitleCue> &existingCues, const QVector<SubtitleCue> &incomingCues) {
    QVector<SubtitleCue> preserved;
    for (const auto &cue : existingCues) {
        if (cue.manuallyEdited)
            preserved.append(cue);
    }

    QVector<SubtitleCue> merged = preserved;
    for (const auto &inc : incomingCues) {
        bool conflictsWithManual = false;
        for (const auto &man : preserved) {
            if (man.id == inc.id || overlapRatio(man.timing, inc.timing) >= 0.45) {
                conflictsWithManual = true;
                break;
            }
        }
        if (!conflictsWithManual)
            merged.append(inc);
    }

    std::sort(merged.begin(), merged.end(), [](const SubtitleCue &a, const SubtitleCue &b) {
        if (std::abs(a.timing.startTime - b.timing.startTime) > 1e-6)
            return a.timing.startTime < b.timing.startTime;
        return a.id < b.id;
    });
    return merged;
}

QJsonArray SpeechAnalysis::pausesToJson(const QVector<SpeechPauseCandidate> &pauses) {
    QJsonArray arr;
    for (const auto &p : pauses)
        arr.append(p.toJson());
    return arr;
}

QJsonArray SpeechAnalysis::repeatsToJson(const QVector<SpeechRepeatCandidate> &repeats) {
    QJsonArray arr;
    for (const auto &r : repeats)
        arr.append(r.toJson());
    return arr;
}

} // namespace dogsc
