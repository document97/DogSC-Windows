#include "CameraLetterbox.h"
#include <algorithm>
#include <cmath>
#include <limits>
namespace dogsc::CameraLetterboxAnalysis {
namespace {
struct Range {
    int first = 0, last = 0;
};
// After downsampling, the first/last detected row may still blend bar and
// content. Inset one grid cell on a side that really has a bar; full-frame
// sides stay at 0/1.
std::pair<double, double> conservativeBounds(Range range, int count) {
    const double start = range.first == 0 ? 0 : (double(range.first) + 1) / count;
    const double end = range.last == count - 1 ? 1 : double(range.last) / count;
    return {start, end};
}
// Continuous textured horizontal band near the centre. Short low-detail gaps
// inside a face/background are bridged; large uniform padding stays outside.
std::optional<Range> centralDetailedBand(const QVector<double> &rowDetail) {
    const qsizetype count = rowDetail.size();
    if (count < 8)
        return std::nullopt;
    constexpr qsizetype radius = 2;
    QVector<double> smoothed(count);
    for (qsizetype index = 0; index < count; ++index) {
        const qsizetype lower = std::max(index - radius, qsizetype(0));
        const qsizetype upper = std::min(index + radius, count - 1);
        double sum = 0;
        for (qsizetype i = lower; i <= upper; ++i)
            sum += rowDetail[i];
        smoothed[index] = sum / double(upper - lower + 1);
    }
    auto sorted = smoothed;
    std::sort(sorted.begin(), sorted.end());
    const double median = sorted[count / 2];
    const double threshold = std::max(2.2, median * .45);
    const int allowedGap = std::max(int(double(count) * .012), 2);
    QVector<Range> runs;
    std::optional<int> start, lastActive;
    for (int index = 0; index < count; ++index) {
        if (!(smoothed[index] >= threshold))
            continue;
        if (lastActive && index - *lastActive - 1 > allowedGap && start) {
            runs.push_back({*start, *lastActive});
            start.reset();
        }
        if (!start)
            start = index;
        lastActive = index;
    }
    if (start && lastActive)
        runs.push_back({*start, *lastActive});
    const double centre = double(count - 1) / 2;
    const int minimumLength = int(double(count) * .08);
    std::optional<Range> best;
    const auto distance = [&](Range r) { return std::abs(double(r.first + r.last) / 2 - centre); };
    for (const auto run : runs) {
        if (run.last - run.first + 1 < minimumLength)
            continue;
        if (!best) {
            best = run;
            continue;
        }
        // Swift `min(by:)` keeps the first element unless a later one is
        // strictly preferred: nearer the centre, or equally near and longer.
        const double lhs = distance(run), rhs = distance(*best);
        const bool better = std::abs(lhs - rhs) > .001 ? lhs < rhs
                                                       : run.last - run.first > best->last - best->first;
        if (better)
            best = run;
    }
    return best;
}
double medianArea(const QVector<NormalizedCrop> &crops) {
    if (crops.isEmpty())
        return std::numeric_limits<double>::infinity();
    QVector<double> areas;
    for (const auto &crop : crops)
        areas.push_back(crop.width * crop.height);
    std::sort(areas.begin(), areas.end());
    return areas[areas.size() / 2];
}
} // namespace

std::optional<NormalizedCrop> contentBounds(const QImage &image) {
    if (image.isNull() || image.width() <= 0 || image.height() <= 0)
        return std::nullopt;
    const int gridWidth = std::min(image.width(), 360);
    const int gridHeight = std::max(
        int(std::round(double(image.height()) / double(image.width()) * double(gridWidth))), 1);
    // Same premultiplied 8-bit RGBA grid the Swift CGContext draws into.
    const QImage grid = image.convertToFormat(QImage::Format_RGBA8888_Premultiplied)
                            .scaled(gridWidth, gridHeight, Qt::IgnoreAspectRatio,
                                    Qt::SmoothTransformation);
    if (grid.isNull())
        return std::nullopt;
    QVector<double> rowLuma(gridHeight, 0), colLuma(gridWidth, 0), rowDetail(gridHeight, 0);
    for (int y = 0; y < gridHeight; ++y) {
        const uchar *pixels = grid.constScanLine(y);
        std::optional<double> previous;
        for (int x = 0; x < gridWidth; ++x) {
            const uchar *pixel = pixels + x * 4;
            const double luma = .2126 * pixel[0] + .7152 * pixel[1] + .0722 * pixel[2];
            rowLuma[y] += luma;
            colLuma[x] += luma;
            if (previous)
                rowDetail[y] += std::abs(luma - *previous);
            previous = luma;
        }
    }
    for (int y = 0; y < gridHeight; ++y) {
        rowLuma[y] /= double(gridWidth);
        rowDetail[y] /= double(std::max(gridWidth - 1, 1));
    }
    for (int x = 0; x < gridWidth; ++x)
        colLuma[x] /= double(gridHeight);

    // A portrait container can carry a real landscape camera band plus
    // black/grey padding. Prefer the textured band crossing the centre; keep
    // the luminance detector for flat content and pillarboxing.
    if (gridHeight > gridWidth) {
        if (const auto band = centralDetailedBand(rowDetail)) {
            const int bars = band->first + (gridHeight - 1 - band->last);
            const int contentHeight = band->last - band->first + 1;
            if (contentHeight >= int(std::ceil(double(gridHeight) * .2)) &&
                contentHeight <= int(std::floor(double(gridHeight) * .8)) &&
                double(bars) >= double(gridHeight) * .03) {
                const auto [start, end] = conservativeBounds(*band, gridHeight);
                return NormalizedCrop{0, start, 1, end - start}.clamped();
            }
        }
    }

    constexpr double threshold = 8;
    const auto contentRange = [](const QVector<double> &luma) -> std::optional<Range> {
        const auto first = std::find_if(luma.begin(), luma.end(), [](double v) { return v > threshold; });
        if (first == luma.end())
            return std::nullopt;
        const auto last = std::find_if(luma.rbegin(), luma.rend(), [](double v) { return v > threshold; });
        return Range{int(first - luma.begin()), int(luma.rend() - last - 1)};
    };
    // Row/column means dilute each other; either axis detecting content is
    // enough and the undetected axis is full-frame.
    const auto rows = contentRange(rowLuma);
    const auto cols = contentRange(colLuma);
    if (!rows && !cols)
        return std::nullopt;
    const Range rowRange = rows.value_or(Range{0, gridHeight - 1});
    const Range colRange = cols.value_or(Range{0, gridWidth - 1});
    const int contentWidth = colRange.last - colRange.first + 1;
    const int contentHeight = rowRange.last - rowRange.first + 1;
    const int horizontalBars = colRange.first + (gridWidth - 1 - colRange.last);
    const int verticalBars = rowRange.first + (gridHeight - 1 - rowRange.last);
    if (contentWidth < int(std::ceil(double(gridWidth) * .2)) ||
        contentHeight < int(std::ceil(double(gridHeight) * .2)) ||
        !(double(horizontalBars) >= double(gridWidth) * .03 ||
          double(verticalBars) >= double(gridHeight) * .03))
        return std::nullopt;
    const auto [left, right] = conservativeBounds(colRange, gridWidth);
    const auto [top, bottom] = conservativeBounds(rowRange, gridHeight);
    return NormalizedCrop{left, top, right - left, bottom - top}.clamped();
}

std::optional<NormalizedCrop> stableCrop(const QVector<NormalizedCrop> &candidates) {
    if (candidates.isEmpty())
        return std::nullopt;
    constexpr double tolerance = .065;
    QVector<NormalizedCrop> best;
    for (const auto &reference : candidates) {
        QVector<NormalizedCrop> cluster;
        for (const auto &candidate : candidates)
            if (std::abs(candidate.x - reference.x) <= tolerance &&
                std::abs(candidate.y - reference.y) <= tolerance &&
                std::abs(candidate.width - reference.width) <= tolerance &&
                std::abs(candidate.height - reference.height) <= tolerance)
                cluster.push_back(candidate);
        if (cluster.size() > best.size() ||
            (cluster.size() == best.size() && medianArea(cluster) < medianArea(best)))
            best = cluster;
    }
    if (best.isEmpty())
        return std::nullopt;
    const auto median = [&](double NormalizedCrop::*field) {
        QVector<double> values;
        for (const auto &crop : best)
            values.push_back(crop.*field);
        std::sort(values.begin(), values.end());
        return values[values.size() / 2];
    };
    return NormalizedCrop{median(&NormalizedCrop::x), median(&NormalizedCrop::y),
                          median(&NormalizedCrop::width), median(&NormalizedCrop::height)}
        .clamped();
}

QRectF pixelCropRect(QSizeF size, const NormalizedCrop &crop) {
    return {size.width() * crop.x, size.height() * crop.y, size.width() * crop.width,
            size.height() * crop.height};
}

std::optional<QSizeF> croppedDisplaySize(std::optional<QSizeF> size,
                                         const std::optional<NormalizedCrop> &crop) {
    if (!size || !crop)
        return size;
    return QSizeF(size->width() * crop->width, size->height() * crop->height);
}

QVector<double> samplingFractions() {
    // Swift stride(from: 0.1, through: 0.9, by: 0.1): nine samples, start + i * step.
    QVector<double> fractions;
    for (int index = 0; index < 9; ++index)
        fractions.push_back(.1 + double(index) * .1);
    return fractions;
}
} // namespace dogsc::CameraLetterboxAnalysis
