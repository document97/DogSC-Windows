// SRT subtitle parser and exporter (ported from PostProductionModel.swift SubtitleSRT).
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "ProjectTimeline.h"
#include <QString>
#include <QVector>
#include <optional>

namespace dogsc {
namespace SubtitleSrt {

QString formatTimestamp(double seconds);
std::optional<double> parseTimestamp(const QString &text);
QVector<SubtitleCue> parse(const QString &srtContent);
QString format(const QVector<SubtitleCue> &cues, bool secondary = false);

} // namespace SubtitleSrt
} // namespace dogsc
