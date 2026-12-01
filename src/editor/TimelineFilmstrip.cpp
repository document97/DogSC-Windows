#include "TimelineFilmstrip.h"
#include <algorithm>
#include <cmath>
namespace dogsc::TimelineFilmstrip {
QVector<Tile> visibleTiles(QSizeF size, double sourceStart, double sourceDuration,
                           double visibleLower, double visibleUpper, QSizeF sourceSize) {
    if (!std::isfinite(size.width()) || size.width() <= 0 || !std::isfinite(size.height()) ||
        size.height() <= 0 || !std::isfinite(sourceStart) || !std::isfinite(sourceDuration) ||
        sourceDuration <= 0 || visibleUpper <= 0 || visibleLower >= size.width())
        return {};
    const double aspect = std::isfinite(sourceSize.width()) && std::isfinite(sourceSize.height()) &&
                                  sourceSize.width() > 0 && sourceSize.height() > 0
                              ? sourceSize.width() / sourceSize.height()
                              : 16.0 / 9.0;
    // Full tiles follow the source aspect. Short clips/tails crop the same
    // full-height picture horizontally instead of shrinking its height.
    const double tileWidth = std::max(size.height() * aspect, 40.0);
    const int first = std::max(int(std::floor(std::max(visibleLower, 0.0) / tileWidth)), 0);
    const int end = int(std::ceil(std::min(visibleUpper, size.width()) / tileWidth));
    QVector<Tile> tiles;
    if (end <= first)
        return tiles;
    const qint64 firstTimeValue = qint64(std::ceil(sourceStart * 600));
    const qint64 lastTimeValue =
        std::max(firstTimeValue, qint64(std::floor((sourceStart + sourceDuration) * 600)) - 1);
    for (int index = first; index < end; ++index) {
        const double origin = index * tileWidth;
        const double width = std::min(tileWidth, size.width() - origin);
        const double rawTime = sourceStart + sourceDuration * ((origin + width / 2) / size.width());
        // A small, stable source-time grid improves reuse during zoom/trim.
        const qint64 timeValue =
            std::clamp(qint64(std::round(rawTime * 15)) * 40, firstTimeValue, lastTimeValue);
        const double time = double(timeValue) / 600;
        const double tolerance =
            std::max(std::min({0.12, sourceDuration * (width / size.width()) / 4,
                               time - sourceStart, sourceStart + sourceDuration - time}),
                     0.0);
        // A 20 ms tolerance bucket ignores subpixel layout changes; rounding
        // down keeps the picture in bounds.
        const qint64 toleranceValue = qint64(std::floor(tolerance * 50)) * 12;
        tiles.push_back({index, origin, width, {timeValue, toleranceValue}});
    }
    return tiles;
}

LoadOrder loadOrder(const QVector<Tile> &tiles, double priorityLower, double priorityUpper) {
    QVector<Tile> ordered;
    QSet<int> priorityIndices;
    LoadOrder order;
    for (const auto &tile : tiles)
        if (tile.origin + tile.width > priorityLower && tile.origin < priorityUpper) {
            ordered.push_back(tile);
            priorityIndices.insert(tile.index);
            order.priorityTimes.insert(tile.sample.timeValue);
        }
    for (const auto &tile : tiles)
        if (!priorityIndices.contains(tile.index))
            ordered.push_back(tile);
    QSet<qint64> seen;
    for (const auto &tile : ordered)
        if (!seen.contains(tile.sample.timeValue)) {
            seen.insert(tile.sample.timeValue);
            order.samples.push_back(tile.sample);
        }
    return order;
}

std::optional<qint64> nearestTime(qint64 time, const QList<qint64> &available) {
    if (available.contains(time))
        return time;
    std::optional<qint64> best;
    for (const qint64 candidate : available) {
        if (!best) {
            best = candidate;
            continue;
        }
        const double left = std::abs(double(candidate) - double(time));
        const double right = std::abs(double(*best) - double(time));
        if (left < right || (left == right && candidate < *best))
            best = candidate;
    }
    return best;
}

QHash<qint64, QImage> compatibleFrames(const QHash<qint64, QImage> &frames, double sourceStart,
                                       double sourceDuration) {
    QHash<qint64, QImage> result;
    for (auto it = frames.cbegin(); it != frames.cend(); ++it) {
        const double time = double(it.key()) / 600;
        if (time >= sourceStart && time < sourceStart + sourceDuration)
            result.insert(it.key(), it.value());
    }
    return result;
}

QVector<qint64> retainedTimes(const QList<qint64> &decoded, const LoadOrder &order) {
    QSet<qint64> requested;
    double center = 0;
    for (const auto &sample : order.samples) {
        requested.insert(sample.timeValue);
        center += double(sample.timeValue);
    }
    if (!order.samples.isEmpty())
        center /= order.samples.size();
    const int limit = std::min(std::max(int(requested.size()) * 2, 32), 160);
    const auto rank = [&](qint64 time) {
        return order.priorityTimes.contains(time) ? 0 : (requested.contains(time) ? 1 : 2);
    };
    QVector<qint64> times(decoded.cbegin(), decoded.cend());
    std::sort(times.begin(), times.end(), [&](qint64 lhs, qint64 rhs) {
        if (rank(lhs) != rank(rhs))
            return rank(lhs) < rank(rhs);
        const double left = std::abs(double(lhs) - center);
        const double right = std::abs(double(rhs) - center);
        return left == right ? lhs < rhs : left < right;
    });
    if (times.size() > limit)
        times.resize(limit);
    return times;
}
} // namespace dogsc::TimelineFilmstrip
