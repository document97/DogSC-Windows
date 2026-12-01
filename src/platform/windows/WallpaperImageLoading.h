// DogSCApp/WallpaperImageLoading.swift on Windows (WIC in place of ImageIO).
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include <QFuture>
#include <QImage>
#include <QString>
#include <optional>
namespace dogsc {
// Shared decoding for user-selected and Windows-managed wallpaper files.
// Deliberately contains no bundled wallpaper catalogue or product data.
namespace WallpaperThumbnailDecoder {
inline constexpr int defaultMaximumPixelSize = 320;
// Decodes through the Windows Imaging Component, honouring EXIF orientation;
// any installed WIC codec (HEIF, WebP, JPEG XR...) works. A positive maximum
// bounds the longer side; an aspect ratio then centre-crops the thumbnail.
QImage image(const QString &path, int maximumPixelSize = defaultMaximumPixelSize,
             std::optional<double> aspectRatio = std::nullopt);
qint64 decodedByteCost(const QImage &);
} // namespace WallpaperThumbnailDecoder
namespace WallpaperThumbnailLoader {
inline constexpr double gridCellAspectRatio = 92.0 / 50.0;
// Utility-priority background decode.
QFuture<QImage> image(const QString &path,
                      int maximumPixelSize = WallpaperThumbnailDecoder::defaultMaximumPixelSize,
                      std::optional<double> aspectRatio = gridCellAspectRatio);
} // namespace WallpaperThumbnailLoader
namespace WallpaperFullImageLoader {
// The full-resolution still, decoded off the UI thread.
QFuture<QImage> image(const QString &path);
QImage decode(const QString &path);
} // namespace WallpaperFullImageLoader
} // namespace dogsc
