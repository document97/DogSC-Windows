// Track facts that DogSCApp/MediaAnalysis.swift loads from AVAssetTrack:
// timeRange (edit-list aware), naturalSize applied through preferredTransform,
// and nominalFrameRate. Media Foundation exposes none of these per track, so
// ISO BMFF / QuickTime movie boxes are read directly.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "Primitives.h"
#include <QByteArray>
#include <QString>
#include <array>
#include <optional>
namespace dogsc {
struct IsoMediaTrack {
    enum class Kind { video, audio, other };
    Kind kind = Kind::other;
    std::optional<MediaTimeRange> timeRange;
    std::optional<double> displayedWidth, displayedHeight;
    std::optional<double> nominalFrameRate;
    // preferredTransform 2x2 part [a b c d]; translation does not change pixels.
    std::array<double, 4> transform{1, 0, 0, 1};
    // Media Foundation timestamps stay on the media timeline; add this to map them
    // onto the movie timeline that AVFoundation reports (leading empty edits and
    // the first edit's media start). Exact only when there is one media edit.
    double mediaToMovieOffset = 0;
    int mediaEditCount = 0;
    // True when `moov` carries an `mvex` box (fragmented ISO-BMFF/fMP4), where
    // per-track tkhd/mdhd durations are legally zero and length lives in mvex/moof.
    bool isFragmented = false;
};
// Parses the payload of a `moov` box (without its 8/16-byte header). Returns
// nullopt when the structure is malformed or carries no movie timescale.
std::optional<QVector<IsoMediaTrack>> parseIsoMovieTracks(const QByteArray &moovPayload);
// Locates the top-level `moov` box of a file; nullopt for non-ISO containers.
std::optional<QVector<IsoMediaTrack>> readIsoMovieTracks(const QString &path);
// AVAssetWriter's shouldOptimizeForNetworkUse: moves a trailing top-level
// `moov` in front of the first `mdat`, shifting every chunk offset (stco /
// co64) by its size. Returns false and leaves the file untouched when the
// header already leads or the layout is not understood; throws
// std::runtime_error when the rewrite itself fails.
bool relocateIsoMovieHeader(const QString &path);
} // namespace dogsc
