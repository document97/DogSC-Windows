// SRT subtitle parser and exporter (ported from PostProductionModel.swift SubtitleSRT).
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "SubtitleSrt.h"
#include <QRegularExpression>
#include <QStringList>
#include <algorithm>
#include <cmath>

namespace dogsc::SubtitleSrt {

namespace {
QString stripSimpleTags(const QString &text) {
    static const QRegularExpression kTagRe(QStringLiteral("<\\/?[a-zA-Z][^>]*>"));
    QString out = text;
    out.remove(kTagRe);
    return out;
}
} // namespace

QString formatTimestamp(double seconds) {
    const double safe = std::isfinite(seconds) ? std::max(seconds, 0.0) : 0.0;
    const qint64 totalMs = qRound64(safe * 1000.0);
    const qint64 hours = totalMs / 3600000;
    const qint64 minutes = (totalMs / 60000) % 60;
    const qint64 secs = (totalMs / 1000) % 60;
    const qint64 ms = totalMs % 1000;
    return QStringLiteral("%1:%2:%3,%4")
        .arg(hours, 2, 10, QLatin1Char('0'))
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(secs, 2, 10, QLatin1Char('0'))
        .arg(ms, 3, 10, QLatin1Char('0'));
}

std::optional<double> parseTimestamp(const QString &text) {
    // Strip trailing cue settings (e.g. WebVTT position tokens after a space)
    QString trimmed = text.trimmed();
    const qsizetype sp = trimmed.indexOf(QLatin1Char(' '));
    if (sp > 0)
        trimmed = trimmed.left(sp);
    trimmed.replace(QLatin1Char(','), QLatin1Char('.'));
    const QStringList parts = trimmed.split(QLatin1Char(':'), Qt::SkipEmptyParts);
    bool ok1 = false, ok2 = false, ok3 = false;
    if (parts.size() == 3) {
        const double h = parts[0].toDouble(&ok1);
        const double m = parts[1].toDouble(&ok2);
        const double s = parts[2].toDouble(&ok3);
        if (!ok1 || !ok2 || !ok3 || !std::isfinite(h) || !std::isfinite(m) || !std::isfinite(s) ||
            h < 0 || m < 0 || s < 0)
            return std::nullopt;
        return h * 3600.0 + m * 60.0 + s;
    }
    if (parts.size() == 2) {
        const double m = parts[0].toDouble(&ok1);
        const double s = parts[1].toDouble(&ok2);
        if (!ok1 || !ok2 || !std::isfinite(m) || !std::isfinite(s) || m < 0 || s < 0)
            return std::nullopt;
        return m * 60.0 + s;
    }
    return std::nullopt;
}

QVector<SubtitleCue> parse(const QString &srtContent) {
    QString normalized = srtContent;
    if (normalized.startsWith(QChar(0xFEFF)))
        normalized.remove(0, 1);
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    QVector<SubtitleCue> cues;
    const QStringList allLines = normalized.split(QLatin1Char('\n'));
    QStringList block;
    auto flushBlock = [&]() {
        if (block.isEmpty())
            return;
        qsizetype arrowIdx = -1;
        for (qsizetype i = 0; i < block.size(); ++i) {
            if (block[i].contains(QStringLiteral("-->"))) {
                arrowIdx = i;
                break;
            }
        }
        if (arrowIdx >= 0) {
            const QStringList parts = block[arrowIdx].split(QStringLiteral("-->"));
            if (parts.size() == 2) {
                const auto start = parseTimestamp(parts[0]);
                const auto end = parseTimestamp(parts[1]);
                if (start && end && *end > *start + 0.001) {
                    QStringList textLines;
                    for (qsizetype i = arrowIdx + 1; i < block.size(); ++i) {
                        const QString line = stripSimpleTags(block[i]).trimmed();
                        if (!line.isEmpty())
                            textLines.push_back(line);
                    }
                    const QString joined = textLines.join(QLatin1Char('\n'));
                    if (!joined.isEmpty()) {
                        SubtitleCue cue;
                        cue.timing = OverlayTiming{*start, *end - *start};
                        cue.text = joined;
                        cues.push_back(std::move(cue));
                    }
                }
            }
        }
        block.clear();
    };

    for (const QString &line : allLines) {
        if (line.trimmed().isEmpty()) {
            flushBlock();
        } else {
            block.push_back(line);
        }
    }
    flushBlock();

    std::stable_sort(cues.begin(), cues.end(), [](const SubtitleCue &a, const SubtitleCue &b) {
        return a.timing.startTime < b.timing.startTime;
    });
    return cues;
}

QString format(const QVector<SubtitleCue> &cues, bool secondary) {
    QVector<SubtitleCue> sorted = cues;
    std::stable_sort(sorted.begin(), sorted.end(), [](const SubtitleCue &a, const SubtitleCue &b) {
        return a.timing.startTime == b.timing.startTime ? a.id < b.id
                                                        : a.timing.startTime < b.timing.startTime;
    });
    QStringList blocks;
    int index = 0;
    for (const auto &cue : sorted) {
        const QString text =
            secondary ? cue.secondaryText.value_or(QString{}).trimmed() : cue.text.trimmed();
        if (text.isEmpty() || cue.timing.duration <= 0.0)
            continue;
        ++index;
        blocks.push_back(QStringLiteral("%1\n%2 --> %3\n%4\n")
                             .arg(index)
                             .arg(formatTimestamp(cue.timing.startTime),
                                  formatTimestamp(cue.timing.endTime()), text));
    }
    return blocks.join(QLatin1Char('\n'));
}

} // namespace dogsc::SubtitleSrt
