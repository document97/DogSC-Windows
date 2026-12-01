// Sampling and retention rules of DogSCApp/EditorTimelineFilmstrip.swift.
// The view (canvas, reveal animation and load task) is ported with the
// timeline UI; these functions are its non-visual contract.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include <QHash>
#include <QImage>
#include <QSet>
#include <QSizeF>
#include <QVector>
#include <optional>
namespace dogsc {
namespace TimelineFilmstrip {
// Cross-fade of a replaced picture and the load task's pacing.
constexpr double revealDuration = 0.18;
constexpr int priorityLoadDelayMs = 45;
constexpr int bufferedLoadDelayMs = 180;
constexpr int loadAttempts = 3;
constexpr int retryDelaysMs[] = {300, 1200};
constexpr int publishBatch = 3;
// Source pictures are decoded inside this bound (session filmstrip decoder).
inline const QSizeF decodeSize{220, 140};

struct Sample {
    qint64 timeValue = 0;      // 1/600 s source time
    qint64 toleranceValue = 0; // 1/600 s
    bool operator==(const Sample &) const = default;
};
struct Tile {
    int index = 0;
    double origin = 0, width = 0;
    Sample sample;
};
// Height-sized tiles following the source aspect, only inside the buffered
// viewport. Times snap to a 1/15 s grid and stay inside the retained clip.
QVector<Tile> visibleTiles(QSizeF size, double sourceStart, double sourceDuration,
                           double visibleLower, double visibleUpper, QSizeF sourceDisplaySize);
struct LoadOrder {
    QVector<Sample> samples; // priority tiles first, unique by time
    QSet<qint64> priorityTimes;
};
LoadOrder loadOrder(const QVector<Tile> &tiles, double priorityLower, double priorityUpper);
// The exact picture, otherwise the closest one (earlier time wins a tie).
std::optional<qint64> nearestTime(qint64 time, const QList<qint64> &available);
// Frames whose source time lies inside [sourceStart, sourceStart + duration).
QHash<qint64, QImage> compatibleFrames(const QHash<qint64, QImage> &frames, double sourceStart,
                                       double sourceDuration);
// The viewport plus a bounded fallback reservoir: priority, then requested,
// then others, each nearest to the request centre; at most 160.
QVector<qint64> retainedTimes(const QList<qint64> &decoded, const LoadOrder &order);
} // namespace TimelineFilmstrip
} // namespace dogsc
