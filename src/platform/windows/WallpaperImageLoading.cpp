#include "WallpaperImageLoading.h"
#include <QThreadPool>
#include <QtConcurrent>
#include <cmath>
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
namespace dogsc {
namespace {
using Microsoft::WRL::ComPtr;
struct ComScope {
    bool owned;
    ComScope() {
        const auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        owned = SUCCEEDED(hr);
    }
    ~ComScope() {
        if (owned)
            CoUninitialize();
    }
};
QImage oriented(QImage image, int orientation) {
    switch (orientation) {
    case 2:
        return image.flipped(Qt::Horizontal);
    case 3:
        return image.transformed(QTransform().rotate(180));
    case 4:
        return image.flipped(Qt::Vertical);
    case 5:
        return image.flipped(Qt::Horizontal).transformed(QTransform().rotate(270));
    case 6:
        return image.transformed(QTransform().rotate(90));
    case 7:
        return image.flipped(Qt::Horizontal).transformed(QTransform().rotate(90));
    case 8:
        return image.transformed(QTransform().rotate(270));
    default:
        return image;
    }
}
QImage decodeImage(const QString &path, int maximumPixelSize) {
    ComScope com;
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))))
        return {};
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(reinterpret_cast<LPCWSTR>(path.utf16()), nullptr,
                                                  GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                                  &decoder)))
        return {};
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame)))
        return {};
    int orientation = 1;
    ComPtr<IWICMetadataQueryReader> metadata;
    if (SUCCEEDED(frame->GetMetadataQueryReader(&metadata))) {
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(metadata->GetMetadataByName(L"System.Photo.Orientation", &value)) &&
            value.vt == VT_UI2)
            orientation = value.uiVal;
        PropVariantClear(&value);
    }
    UINT width = 0, height = 0;
    frame->GetSize(&width, &height);
    if (!width || !height)
        return {};
    ComPtr<IWICBitmapSource> source = frame;
    if (maximumPixelSize > 0 && std::max(width, height) > UINT(maximumPixelSize)) {
        const double scale = double(maximumPixelSize) / std::max(width, height);
        const UINT w = std::max(UINT(std::lround(width * scale)), 1u),
                   h = std::max(UINT(std::lround(height * scale)), 1u);
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
            SUCCEEDED(scaler->Initialize(source.Get(), w, h, WICBitmapInterpolationModeFant))) {
            source = scaler;
            width = w;
            height = h;
        }
    }
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(source.Get(), GUID_WICPixelFormat32bppBGRA,
                                     WICBitmapDitherTypeNone, nullptr, 0,
                                     WICBitmapPaletteTypeCustom)))
        return {};
    QImage image(int(width), int(height), QImage::Format_ARGB32);
    if (image.isNull() ||
        FAILED(converter->CopyPixels(nullptr, UINT(image.bytesPerLine()),
                                     UINT(image.sizeInBytes()), image.bits())))
        return {};
    return oriented(image, orientation);
}
} // namespace
namespace WallpaperThumbnailDecoder {
QImage image(const QString &path, int maximumPixelSize, std::optional<double> aspectRatio) {
    if (maximumPixelSize <= 0)
        return {};
    auto thumbnail = decodeImage(path, maximumPixelSize);
    if (thumbnail.isNull())
        return {};
    if (aspectRatio && *aspectRatio > 0) {
        const double width = thumbnail.width(), height = thumbnail.height();
        const double cropWidth = std::min(width, height * *aspectRatio);
        const double cropHeight = std::min(height, width / *aspectRatio);
        thumbnail = thumbnail.copy(QRectF((width - cropWidth) / 2, (height - cropHeight) / 2,
                                          cropWidth, cropHeight)
                                       .toRect());
    }
    return thumbnail;
}
qint64 decodedByteCost(const QImage &image) {
    return qint64(std::max(image.width(), 0)) * std::max(image.height(), 0) * 4;
}
} // namespace WallpaperThumbnailDecoder
namespace WallpaperThumbnailLoader {
QFuture<QImage> image(const QString &path, int maximumPixelSize,
                      std::optional<double> aspectRatio) {
    return QtConcurrent::run(QThreadPool::globalInstance(), [=] {
        return WallpaperThumbnailDecoder::image(path, maximumPixelSize, aspectRatio);
    });
}
} // namespace WallpaperThumbnailLoader
namespace WallpaperFullImageLoader {
QImage decode(const QString &path) {
    return decodeImage(path, 0);
}
QFuture<QImage> image(const QString &path) {
    return QtConcurrent::run(QThreadPool::globalInstance(), [=] { return decode(path); });
}
} // namespace WallpaperFullImageLoader
} // namespace dogsc
