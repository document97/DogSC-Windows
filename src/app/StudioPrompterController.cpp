#include "StudioPrompterController.h"
#include "StudioPrompterSpeech.h"
#include <QFont>
#include <QFontMetricsF>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <vector>

namespace dogsc {
namespace {

constexpr auto kPrompterOpenKey = "cameraStudio.prompter.open";
constexpr auto kPrompterXKey = "cameraStudio.prompter.x";
constexpr auto kPrompterYKey = "cameraStudio.prompter.y";
constexpr auto kPrompterLineCountKey = "cameraStudio.prompter.lineCount";
constexpr auto kPrompterWarnKey = "cameraStudio.prompter.warn";
constexpr auto kPrompterAutoScrollKey = "cameraStudio.prompter.autoScroll";
constexpr auto kPrompterVoiceFollowKey = "cameraStudio.prompter.voiceFollow";
constexpr auto kPrompterSpeedKey = "cameraStudio.prompter.speed";

struct ReadingBreaks {
    QVector<int> sentences;
    QVector<int> clauses;
    QVector<int> words;

    explicit ReadingBreaks(const QString &text) {
        static const QRegularExpression punctuation(
            QStringLiteral("([。！？!?；;\\r\\n]+|[.]+(?=\\s|$)|…+)[”’」』）)\"]*|[，：:]|(?<!\\d),|,(?!\\d)"));
        static const QRegularExpression quantity(
            QStringLiteral("[0-9０-９]+(?:[.,][0-9０-９]+)*(?:[ \\t]*[十百千万亿萬億]+)?(?:[ \\t]*[%％]|[ \\t]+[A-Za-z]+)?"));

        QSet<int> sentenceSet, clauseSet, wordSet;
        auto it = punctuation.globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            const int end = int(m.capturedEnd(0));
            if (m.capturedLength(1) > 0)
                sentenceSet.insert(end);
            else
                clauseSet.insert(end);
        }
        sentenceSet.insert(int(text.size()));

        // Word-end boundaries: after CJK ideographs, after whitespace, or at end of ASCII word runs.
        for (int i = 0; i < int(text.size()); ++i) {
            const QChar ch = text.at(i);
            if (ch.isSpace()) {
                wordSet.insert(i + 1);
            } else if (ch.unicode() >= 0x2E80) {
                wordSet.insert(i + 1);
            } else if (i + 1 < int(text.size())) {
                const QChar next = text.at(i + 1);
                if (ch.isLetterOrNumber() && !next.isLetterOrNumber())
                    wordSet.insert(i + 1);
            }
        }
        wordSet.insert(int(text.size()));

        // Keep quantities + magnitude + unit together when they fit on a fresh line.
        auto qIt = quantity.globalMatch(text);
        while (qIt.hasNext()) {
            const auto m = qIt.next();
            for (int pos = int(m.capturedStart(0)) + 1; pos < int(m.capturedEnd(0)); ++pos)
                wordSet.remove(pos);
            wordSet.insert(int(m.capturedStart(0)));
        }

        sentences = QVector<int>(sentenceSet.cbegin(), sentenceSet.cend());
        clauses = QVector<int>(clauseSet.cbegin(), clauseSet.cend());
        words = QVector<int>(wordSet.cbegin(), wordSet.cend());
        std::sort(sentences.begin(), sentences.end());
        std::sort(clauses.begin(), clauses.end());
        std::sort(words.begin(), words.end());
    }

    int end(int start, int limit) const {
        auto sIt = std::upper_bound(sentences.cbegin(), sentences.cend(), start);
        if (sIt != sentences.cend() && *sIt <= limit)
            return *sIt;
        auto cIt = std::upper_bound(clauses.cbegin(), clauses.cend(), limit);
        if (cIt != clauses.cbegin() && *(--cIt) > start)
            return *cIt;
        auto wIt = std::upper_bound(words.cbegin(), words.cend(), limit);
        if (wIt != words.cbegin() && *(--wIt) > start)
            return *wIt;
        return limit;
    }
};

struct SpeechAlignment {
    int rank = 0;
    int heardStart = 0;
    int heardEnd = 0;
    bool completed = false;

    struct Cell {
        int score = 0;
        int matches = 0;
        int start = 0;
    };

    static std::optional<SpeechAlignment> best(const QString &cue, const QString &heard,
                                               int heardOffset, int distance) {
        if (cue.isEmpty())
            return std::nullopt;
        const bool hasNonAscii = std::any_of(cue.cbegin(), cue.cend(),
                                             [](QChar c) { return c.unicode() > 127; });
        const int cueLen = int(cue.size());
        const int heardLen = int(heard.size()) - heardOffset;
        const int required = distance == 0 ? std::min(cueLen, hasNonAscii ? 4 : 7)
                                           : (hasNonAscii ? (distance == 1 ? 4 : 5) : 8);
        if (cueLen < required || heardLen < required)
            return std::nullopt;

        std::vector<Cell> previous(size_t(cueLen) + 1);
        std::vector<Cell> row(size_t(cueLen) + 1);
        std::optional<SpeechAlignment> bestMatch;

        for (int i = heardOffset; i < int(heard.size()); ++i) {
            std::fill(row.begin(), row.end(), Cell{});
            for (int j = 0; j < cueLen; ++j) {
                const bool equal = heard.at(i) == cue.at(j);
                Cell aligned = previous[size_t(j)];
                if (aligned.score == 0)
                    aligned.start = i;
                aligned.score += equal ? 3 : -2;
                if (equal)
                    aligned.matches += 1;

                const int lag = int(heard.size()) - i - 1;
                if (lag <= 2 && aligned.matches >= required && aligned.score >= required * 2 &&
                    aligned.matches * 3 >= (i + 1 - aligned.start) * 2) {
                    const bool completed = j == cueLen - 1;
                    const int rank = aligned.score - lag * 3 + (completed ? 1 : 0);
                    if (!bestMatch || rank > bestMatch->rank)
                        bestMatch = SpeechAlignment{rank, aligned.start, i + 1, completed};
                }

                const Cell &gap = previous[size_t(j + 1)].score > row[size_t(j)].score
                                      ? previous[size_t(j + 1)]
                                      : row[size_t(j)];
                if (gap.score - 2 > aligned.score) {
                    aligned = gap;
                    aligned.score -= 2;
                }
                row[size_t(j + 1)] = aligned.score > 0 ? aligned : Cell{};
            }
            std::swap(previous, row);
        }
        return bestMatch;
    }
};

} // namespace

QString StudioPrompterScript::normalizeSpoken(const QString &text) {
    QString out;
    out.reserve(text.size());
    const QString folded = text.normalized(QString::NormalizationForm_KC).toLower();
    for (const QChar ch : folded) {
        if (ch.isLetter() || ch.isNumber())
            out.append(ch);
    }
    return out;
}

StudioPrompterScript StudioPrompterScript::layout(const QString &text, double widthPx,
                                                  double fontSizePx) {
    StudioPrompterScript result;
    result.m_source = text;
    if (text.isEmpty())
        return result;

    const double safeFont = std::clamp(std::isfinite(fontSizePx) ? fontSizePx : 20.0, 10.0, 48.0);
    const double maxWidth = std::max(1.0, std::min(std::max(widthPx - 2.0, 1.0), safeFont * 20.0));
    QFont font(QStringLiteral("Microsoft YaHei UI"));
    font.setPixelSize(int(std::lround(safeFont)));
    font.setWeight(QFont::DemiBold);
    const QFontMetricsF metrics(font);
    const ReadingBreaks breaks(text);

    int offset = 0;
    const int length = int(text.size());
    while (offset < length) {
        // Advance through leading blank lines cleanly.
        if (text.at(offset) == QLatin1Char('\r') || text.at(offset) == QLatin1Char('\n')) {
            ++offset;
            continue;
        }
        // Binary search the maximum character slice that fits in maxWidth (stop at newline).
        int hardEnd = offset;
        while (hardEnd < length && text.at(hardEnd) != QLatin1Char('\r') &&
               text.at(hardEnd) != QLatin1Char('\n'))
            ++hardEnd;
        if (hardEnd == offset) {
            ++offset;
            continue;
        }
        int lo = 1;
        int hi = hardEnd - offset;
        int bestFit = 1;
        while (lo <= hi) {
            const int mid = lo + (hi - lo) / 2;
            const double adv = metrics.horizontalAdvance(text.mid(offset, mid));
            if (adv <= maxWidth) {
                bestFit = mid;
                lo = mid + 1;
            } else {
                hi = mid - 1;
            }
        }
        int fitEnd = std::min(length, offset + std::max(1, bestFit));
        // Avoid splitting a UTF-16 surrogate pair.
        if (fitEnd < length && text.at(fitEnd - 1).isHighSurrogate())
            ++fitEnd;
        const int limit = std::max(offset + 1, breaks.end(offset, fitEnd));
        const QString literal = text.mid(offset, limit - offset).trimmed();
        if (!literal.isEmpty()) {
            result.m_lines.push_back(
                StudioPrompterLine{offset, literal, normalizeSpoken(literal)});
        }
        offset = limit;
    }
    return result;
}

int StudioPrompterScript::lineAtOffset(int offset) const {
    int chosen = 0;
    for (int i = 0; i < int(m_lines.size()); ++i) {
        if (m_lines[i].offset <= offset)
            chosen = i;
        else
            break;
    }
    return chosen;
}

QVector<int> StudioPrompterCursor::visibleLineIndices(int rowCount) const {
    const int rows = std::clamp(rowCount, 1, 3);
    const int first = m_index - (rows >= 3 ? 1 : 0);
    QVector<int> out;
    out.reserve(rows);
    for (int i = 0; i < rows; ++i)
        out.push_back(first + i);
    return out;
}

void StudioPrompterCursor::newUtterance() {
    m_consumed = 0;
    m_lastHypothesis.clear();
    m_offScript = false;
}

void StudioPrompterCursor::seek(int index) {
    m_index = std::max(0, index);
    m_consumed = int(m_lastHypothesis.size());
    m_offScript = false;
}

void StudioPrompterCursor::hear(const QString &text, const StudioPrompterScript &script) {
    const QString heard = StudioPrompterScript::normalizeSpoken(text);
    const auto &lines = script.lines();
    if (heard.isEmpty() || heard == m_lastHypothesis || m_index < 0 ||
        m_index >= int(lines.size()))
        return;

    if (heard.size() < m_lastHypothesis.size()) {
        const int prefixLen = int(std::min<qsizetype>(4, heard.size()));
        if (heard.left(prefixLen) != m_lastHypothesis.left(prefixLen))
            m_consumed = 0;
        m_consumed = std::min(m_consumed, int(heard.size()));
    }
    m_lastHypothesis = heard;
    const int start = std::max(m_consumed, int(heard.size()) - 64);
    if (start >= int(heard.size()))
        return;

    std::optional<SpeechAlignment> best;
    int bestLine = m_index;
    const int searchEnd = std::min(m_index + 5, int(lines.size()));
    for (int line = m_index; line < searchEnd; ++line) {
        if (const auto match =
                SpeechAlignment::best(lines[line].spoken, heard, start, line - m_index);
            match && (!best || match->rank > best->rank)) {
            best = match;
            bestLine = line;
        }
    }
    if (m_index > 0) {
        if (const auto prev =
                SpeechAlignment::best(lines[m_index - 1].spoken, heard, start, 1);
            prev && (!best || prev->rank > best->rank)) {
            best = prev;
            bestLine = m_index - 1;
        }
    }
    if (!best) {
        m_offScript = m_index + 1 < int(lines.size()) &&
                      int(heard.size()) - m_consumed > int(lines[m_index].spoken.size()) + 8;
        return;
    }
    m_offScript = false;
    m_index = bestLine;
    if (best->completed) {
        m_index = std::min(m_index + 1, int(lines.size()) - 1);
        m_consumed = best->heardEnd;
    } else {
        m_consumed = std::max(m_consumed, best->heardStart);
    }
    while (m_index + 1 < int(lines.size()) && lines[m_index].spoken.isEmpty())
        ++m_index;
}

StudioPrompterController::StudioPrompterController(RecorderMemoStore *memo,
                                                   AppPreferences *preferences,
                                                   RecorderModel *recorder, QObject *parent)
    : QObject(parent), m_memo(memo), m_preferences(preferences), m_recorder(recorder) {
    if (m_preferences) {
        m_open = m_preferences->value(kPrompterOpenKey, false).toBool();
        m_horizontal = std::clamp(m_preferences->value(kPrompterXKey, 0.5).toDouble(), 0.0, 1.0);
        m_vertical = std::clamp(m_preferences->value(kPrompterYKey, 0.04).toDouble(), 0.0, 1.0);
        m_lineCount = std::clamp(m_preferences->value(kPrompterLineCountKey, 3).toInt(), 1, 3);
        m_warnsOffScript = m_preferences->value(kPrompterWarnKey, false).toBool();
        m_autoScrollEnabled = m_preferences->value(kPrompterAutoScrollKey, true).toBool();
        m_voiceFollowEnabled = m_preferences->value(kPrompterVoiceFollowKey, false).toBool();
        m_speedCharsPerSec =
            std::clamp(m_preferences->value(kPrompterSpeedKey, 4.5).toDouble(), 2.0, 12.0);
    }
    m_autoScrollTimer.setSingleShot(true);
    connect(&m_autoScrollTimer, &QTimer::timeout, this, [this] {
        if (!canStepNext()) {
            m_manualAutoScroll = false;
            emit changed();
            return;
        }
        m_cursor.seek(m_cursor.index() + 1);
        emit changed();
        scheduleNextAutoStep();
    });
    if (m_memo) {
        connect(m_memo, &RecorderMemoStore::changed, this, [this] { rebuildLayout(); });
    }
    if (m_recorder) {
        m_lastPhase = m_recorder->phase();
        connect(m_recorder, &RecorderModel::changed, this,
                &StudioPrompterController::handleRecorderChanged);
    }
    rebuildLayout();
    syncVoiceFollow();
}

StudioPrompterController::~StudioPrompterController() {
    if (m_speechEngine)
        m_speechEngine->stop();
}

void StudioPrompterController::setOpen(bool open) {
    if (m_open == open)
        return;
    m_open = open;
    if (m_preferences)
        m_preferences->setValue(kPrompterOpenKey, m_open);
    if (m_open) {
        if (m_memo && m_memo->text().trimmed().isEmpty())
            m_editing = true;
    } else {
        m_editing = false;
        m_manualAutoScroll = false;
        if (m_memo)
            m_memo->save();
    }
    rebuildLayout();
    syncAutoScrollTimer();
    syncVoiceFollow();
    emit changed();
}

void StudioPrompterController::setHorizontal(double value) {
    value = std::clamp(std::isfinite(value) ? value : 0.5, 0.0, 1.0);
    if (qFuzzyCompare(m_horizontal, value))
        return;
    m_horizontal = value;
    if (m_preferences)
        m_preferences->setValue(kPrompterXKey, m_horizontal);
    emit changed();
}

void StudioPrompterController::setVertical(double value) {
    value = std::clamp(std::isfinite(value) ? value : 0.04, 0.0, 1.0);
    if (qFuzzyCompare(m_vertical, value))
        return;
    m_vertical = value;
    if (m_preferences)
        m_preferences->setValue(kPrompterYKey, m_vertical);
    emit changed();
}

void StudioPrompterController::setLineCount(int count) {
    count = std::clamp(count, 1, 3);
    if (m_lineCount == count)
        return;
    m_lineCount = count;
    if (m_preferences)
        m_preferences->setValue(kPrompterLineCountKey, m_lineCount);
    emit changed();
}

void StudioPrompterController::setEditing(bool editing) {
    if (m_editing == editing)
        return;
    m_editing = editing;
    if (!m_editing && m_memo)
        m_memo->save();
    rebuildLayout();
    syncAutoScrollTimer();
    syncVoiceFollow();
    emit changed();
}

void StudioPrompterController::setAutoScrollEnabled(bool enabled) {
    if (m_autoScrollEnabled == enabled)
        return;
    m_autoScrollEnabled = enabled;
    if (!enabled)
        m_manualAutoScroll = false;
    if (m_preferences)
        m_preferences->setValue(kPrompterAutoScrollKey, m_autoScrollEnabled);
    syncAutoScrollTimer();
    emit changed();
}

void StudioPrompterController::setVoiceFollowEnabled(bool enabled) {
    if (m_voiceFollowEnabled == enabled)
        return;
    m_voiceFollowEnabled = enabled;
    m_voiceStatusText.clear();
    if (m_preferences)
        m_preferences->setValue(kPrompterVoiceFollowKey, m_voiceFollowEnabled);
    syncVoiceFollow();
    emit changed();
}

void StudioPrompterController::setSpeedCharsPerSec(double cps) {
    cps = std::clamp(std::isfinite(cps) ? cps : 4.5, 2.0, 12.0);
    if (qFuzzyCompare(m_speedCharsPerSec, cps))
        return;
    m_speedCharsPerSec = cps;
    if (m_preferences)
        m_preferences->setValue(kPrompterSpeedKey, m_speedCharsPerSec);
    if (m_autoScrollTimer.isActive())
        scheduleNextAutoStep();
    emit changed();
}

void StudioPrompterController::setWarnsOffScript(bool warn) {
    if (m_warnsOffScript == warn)
        return;
    m_warnsOffScript = warn;
    if (m_preferences)
        m_preferences->setValue(kPrompterWarnKey, m_warnsOffScript);
    emit changed();
}

int StudioPrompterController::currentOffset() const {
    const auto &lines = m_script.lines();
    if (lines.isEmpty())
        return 0;
    return lines[std::clamp(m_cursor.index(), 0, int(lines.size()) - 1)].offset;
}

QVariantList StudioPrompterController::visibleLines() const {
    QVariantList out;
    const auto &lines = m_script.lines();
    const auto indices = m_cursor.visibleLineIndices(m_lineCount);
    for (int idx : indices) {
        const bool valid = idx >= 0 && idx < int(lines.size());
        out.push_back(QVariantMap{
            {"index", idx},
            {"text", valid ? lines[idx].text : QString()},
            {"isCurrent", valid && idx == m_cursor.index()},
            {"isEmpty", !valid},
        });
    }
    return out;
}

void StudioPrompterController::updateLayout(double widthPx, double fontSizePx) {
    const double w = std::max(widthPx, 80.0);
    const double f = std::clamp(fontSizePx, 12.0, 40.0);
    if (std::abs(w - m_layoutWidth) < 2.0 && std::abs(f - m_layoutFontSize) < 0.25)
        return;
    m_layoutWidth = w;
    m_layoutFontSize = f;
    rebuildLayout();
}

void StudioPrompterController::stepPrevious() {
    if (!canStepPrevious())
        return;
    m_cursor.seek(m_cursor.index() - 1);
    if (m_autoScrollTimer.isActive())
        scheduleNextAutoStep();
    emit changed();
}

void StudioPrompterController::stepNext() {
    if (!canStepNext())
        return;
    m_cursor.seek(m_cursor.index() + 1);
    if (m_autoScrollTimer.isActive())
        scheduleNextAutoStep();
    emit changed();
}

void StudioPrompterController::seekToOffset(int offset) {
    m_requestedOffset = std::max(0, offset);
    m_editing = false;
    if (m_memo)
        m_memo->save();
    rebuildLayout();
    syncAutoScrollTimer();
    syncVoiceFollow();
    emit changed();
}

void StudioPrompterController::resetToTop() {
    m_cursor.seek(0);
    if (m_autoScrollTimer.isActive())
        scheduleNextAutoStep();
    emit changed();
}

void StudioPrompterController::toggleAutoScrollRunning() {
    if (m_autoScrollTimer.isActive()) {
        m_manualAutoScroll = false;
        m_autoScrollTimer.stop();
    } else if (m_open && !m_editing && canStepNext()) {
        m_manualAutoScroll = true;
        scheduleNextAutoStep();
    }
    emit changed();
}

void StudioPrompterController::feedSpeechHypothesis(const QString &text) {
    if (!m_open || m_editing || m_script.lines().isEmpty())
        return;
    const int before = m_cursor.index();
    const bool beforeOff = m_cursor.offScript();
    m_cursor.hear(text, m_script);
    if (m_cursor.index() != before || m_cursor.offScript() != beforeOff)
        emit changed();
}

void StudioPrompterController::rebuildLayout() {
    const QString text = m_memo ? m_memo->text() : QString();
    const auto oldLines = m_script.lines();
    const std::optional<StudioPrompterLine> oldLine =
        (!oldLines.isEmpty() && m_cursor.index() >= 0 && m_cursor.index() < int(oldLines.size()))
            ? std::optional(oldLines[m_cursor.index()])
            : std::nullopt;

    const auto updated = StudioPrompterScript::layout(text, m_layoutWidth, m_layoutFontSize);
    int index = updated.lineAtOffset(m_requestedOffset.value_or(oldLine ? oldLine->offset : 0));
    if (!m_requestedOffset && updated.source() != m_script.source() && oldLine &&
        !updated.lines().isEmpty() && updated.lines()[index].text != oldLine->text) {
        int nearestDist = std::numeric_limits<int>::max();
        for (int i = 0; i < int(updated.lines().size()); ++i) {
            if (updated.lines()[i].text == oldLine->text) {
                const int d = std::abs(updated.lines()[i].offset - oldLine->offset);
                if (d < nearestDist) {
                    nearestDist = d;
                    index = i;
                }
            }
        }
    }
    m_requestedOffset.reset();
    m_script = updated;
    m_cursor.seek(updated.lines().isEmpty() ? 0 : std::clamp(index, 0, int(updated.lines().size()) - 1));
    emit changed();
}

void StudioPrompterController::scheduleNextAutoStep() {
    m_autoScrollTimer.stop();
    const auto &lines = m_script.lines();
    if (!m_open || m_editing || lines.isEmpty() || !canStepNext())
        return;
    const int idx = std::clamp(m_cursor.index(), 0, int(lines.size()) - 1);
    const int chars = std::max(4, int(lines[idx].text.size()));
    const int ms = std::clamp(int(std::lround(double(chars) / m_speedCharsPerSec * 1000.0)), 650, 12000);
    m_autoScrollTimer.start(ms);
}

void StudioPrompterController::syncAutoScrollTimer() {
    const bool recordingActive = m_recorder && m_recorder->cameraStudioOpen() &&
                                 m_recorder->phase() == QLatin1String("recording") &&
                                 !m_recorder->paused();
    const bool shouldRun =
        m_open && !m_editing && canStepNext() &&
        ((recordingActive && m_autoScrollEnabled) || m_manualAutoScroll);
    if (shouldRun) {
        if (!m_autoScrollTimer.isActive())
            scheduleNextAutoStep();
    } else if (m_autoScrollTimer.isActive()) {
        m_autoScrollTimer.stop();
    }
}

void StudioPrompterController::syncVoiceFollow() {
    const bool wantActive = m_open && !m_editing && m_voiceFollowEnabled;
    if (wantActive) {
        if (!m_speechEngine) {
            m_speechEngine = std::make_unique<StudioPrompterSpeechEngine>(this);
            connect(m_speechEngine.get(), &StudioPrompterSpeechEngine::listeningStarted, this,
                    [this] {
                        m_voiceFollowActive = true;
                        m_voiceStatusText.clear();
                        emit changed();
                    });
            connect(m_speechEngine.get(), &StudioPrompterSpeechEngine::hypothesisRecognized, this,
                    [this](const QString &text, bool isFinal) {
                        feedSpeechHypothesis(text);
                        if (isFinal)
                            m_cursor.newUtterance();
                    });
            connect(m_speechEngine.get(), &StudioPrompterSpeechEngine::unavailable, this,
                    [this](const QString &reason) {
                        m_voiceFollowActive = false;
                        m_voiceStatusText = reason;
                        emit changed();
                    });
        }
        if (!m_speechEngine->isRunning())
            m_speechEngine->start();
    } else {
        if (m_speechEngine && m_speechEngine->isRunning())
            m_speechEngine->stop();
        m_voiceFollowActive = false;
    }
}

void StudioPrompterController::handleRecorderChanged() {
    if (!m_recorder)
        return;
    const QString phase = m_recorder->phase();
    if (phase == QLatin1String("finishing") &&
        m_recorder->transitionTitle().contains(QStringLiteral("丢弃")))
        m_wasDiscarding = true;
    if (phase != m_lastPhase) {
        if (phase == QLatin1String("preparing")) {
            m_takeStartOffset = currentOffset();
            m_wasDiscarding = false;
        } else if (phase == QLatin1String("setup") && m_wasDiscarding && m_takeStartOffset) {
            m_cursor.seek(m_script.lineAtOffset(*m_takeStartOffset));
            m_wasDiscarding = false;
        } else if (phase == QLatin1String("recordingComplete")) {
            m_manualAutoScroll = false;
            m_wasDiscarding = false;
        }
        m_lastPhase = phase;
    }
    syncAutoScrollTimer();
    emit changed();
}

} // namespace dogsc
