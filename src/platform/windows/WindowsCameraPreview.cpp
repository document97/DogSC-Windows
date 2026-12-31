#include "WindowsCameraPreview.h"
#include <QElapsedTimer>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <winrt/base.h>
namespace dogsc {
namespace CameraPreviewFrames {
QImage fromNv12(const uchar *data, int stride, int width, int height, int maxEdge) {
    if (!data || width <= 0 || height <= 0 || stride < width)
        return {};
    const int step = std::max(1, int(std::ceil(double(std::max(width, height)) / maxEdge)));
    const int outWidth = width / step, outHeight = height / step;
    if (outWidth <= 0 || outHeight <= 0)
        return {};
    QImage image(outWidth, outHeight, QImage::Format_RGB32);
    const uchar *chroma = data + qsizetype(stride) * height;
    for (int y = 0; y < outHeight; ++y) {
        const int sy = y * step;
        const uchar *luma = data + qsizetype(stride) * sy;
        const uchar *uv = chroma + qsizetype(stride) * (sy / 2);
        auto *out = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < outWidth; ++x) {
            const int sx = x * step;
            // BT.601 limited range, the camera default.
            const int c = std::max(int(luma[sx]) - 16, 0) * 298;
            const int d = int(uv[sx & ~1]) - 128, e = int(uv[(sx & ~1) + 1]) - 128;
            const auto clamp = [](int v) { return std::clamp((v + 128) >> 8, 0, 255); };
            out[x] = qRgb(clamp(c + 409 * e), clamp(c - 100 * d - 208 * e), clamp(c + 516 * d));
        }
    }
    return image;
}

std::optional<int> preferredFormatIndex(const QVector<QSize> &dimensions, bool prefersLandscape) {
    QVector<int> valid;
    for (int i = 0; i < dimensions.size(); ++i)
        if (dimensions[i].width() > 0 && dimensions[i].height() > 0)
            valid << i;
    if (valid.isEmpty())
        return std::nullopt;
    const auto pixels = [&](int i) { return qint64(dimensions[i].width()) * dimensions[i].height(); };
    const auto highest = [&](const QVector<int> &candidates) {
        return *std::max_element(candidates.cbegin(), candidates.cend(),
                                 [&](int a, int b) { return pixels(a) < pixels(b); });
    };
    if (!prefersLandscape)
        return highest(valid);
    QVector<int> landscape, withinCap;
    for (int i : valid)
        if (dimensions[i].width() >= dimensions[i].height())
            landscape << i;
    if (landscape.isEmpty())
        return highest(valid);
    for (int i : landscape)
        if (pixels(i) <= qint64(1920 * 1080 * 1.05))
            withinCap << i;
    return highest(withinCap.isEmpty() ? landscape : withinCap);
}
} // namespace CameraPreviewFrames

namespace {
using winrt::check_hresult;
using winrt::com_ptr;
struct NativeFormat {
    com_ptr<IMFMediaType> type;
    QSize size;
    double fps = 0;
};
} // namespace

struct WindowsCameraPreview::State {
    std::thread worker;
    std::atomic<bool> stopping = false;

    void run(QString deviceId, std::optional<CameraCaptureResolution> requested, Callbacks callbacks) {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            check_hresult(MFStartup(MF_VERSION));
            struct Shutdown {
                ~Shutdown() {
                    MFShutdown();
                }
            } shutdown;
            com_ptr<IMFAttributes> attributes;
            check_hresult(MFCreateAttributes(attributes.put(), 2));
            check_hresult(attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                                              MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID));
            check_hresult(attributes->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK,
                                                reinterpret_cast<LPCWSTR>(deviceId.utf16())));
            com_ptr<IMFMediaSource> source;
            check_hresult(MFCreateDeviceSource(attributes.get(), source.put()));
            struct SourceShutdown {
                IMFMediaSource *source;
                ~SourceShutdown() {
                    source->Shutdown();
                }
            } sourceShutdown{source.get()};
            com_ptr<IMFAttributes> readerAttributes;
            check_hresult(MFCreateAttributes(readerAttributes.put(), 1));
            readerAttributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
            com_ptr<IMFSourceReader> reader;
            check_hresult(
                MFCreateSourceReaderFromMediaSource(source.get(), readerAttributes.get(), reader.put()));

            std::vector<NativeFormat> formats;
            for (DWORD i = 0;; ++i) {
                com_ptr<IMFMediaType> type;
                if (FAILED(reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, i, type.put())))
                    break;
                UINT32 width = 0, height = 0, numerator = 0, denominator = 1;
                MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &width, &height);
                MFGetAttributeRatio(type.get(), MF_MT_FRAME_RATE, &numerator, &denominator);
                formats.push_back({type, QSize(int(width), int(height)),
                                   denominator ? double(numerator) / denominator : 0});
            }
            QVector<QSize> sizes;
            for (const auto &format : formats)
                sizes << format.size;
            std::optional<QSize> size;
            if (requested && sizes.contains(QSize(requested->width, requested->height)))
                size = QSize(requested->width, requested->height);
            else if (const auto index = CameraPreviewFrames::preferredFormatIndex(sizes))
                size = sizes[*index];
            if (!size)
                throw std::runtime_error("摄像头没有可用的视频格式");
            // That size at its fastest rate up to 60 fps.
            const NativeFormat *chosen = nullptr;
            for (const auto &format : formats)
                if (format.size == *size &&
                    (!chosen || std::min(format.fps, 60.0) > std::min(chosen->fps, 60.0)))
                    chosen = &format;
            check_hresult(
                reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, chosen->type.get()));
            com_ptr<IMFMediaType> nv12;
            check_hresult(MFCreateMediaType(nv12.put()));
            nv12->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            nv12->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
            MFSetAttributeSize(nv12.get(), MF_MT_FRAME_SIZE, UINT32(size->width()), UINT32(size->height()));
            check_hresult(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, nv12.get()));
            if (callbacks.format)
                callbacks.format(*size, chosen->fps);

            QElapsedTimer sinceLast;
            while (!stopping) {
                DWORD index = 0, flags = 0;
                LONGLONG timestamp = 0;
                com_ptr<IMFSample> sample;
                check_hresult(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &index, &flags,
                                                 &timestamp, sample.put()));
                if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR))
                    throw std::runtime_error("摄像头已断开");
                // The bubble refreshes at most 30 times a second.
                if (!sample || stopping || (sinceLast.isValid() && sinceLast.elapsed() < 30))
                    continue;
                sinceLast.start();
                com_ptr<IMFMediaBuffer> buffer;
                if (FAILED(sample->GetBufferByIndex(0, buffer.put())))
                    continue;
                QImage image;
                if (const auto planar = buffer.try_as<IMF2DBuffer>()) {
                    BYTE *scanline = nullptr;
                    LONG pitch = 0;
                    if (SUCCEEDED(planar->Lock2D(&scanline, &pitch))) {
                        if (pitch > 0)
                            image = CameraPreviewFrames::fromNv12(scanline, int(pitch), size->width(),
                                                                  size->height());
                        planar->Unlock2D();
                    }
                } else {
                    BYTE *data = nullptr;
                    DWORD length = 0;
                    if (SUCCEEDED(buffer->Lock(&data, nullptr, &length))) {
                        if (length >= DWORD(size->width() * size->height() * 3 / 2))
                            image = CameraPreviewFrames::fromNv12(data, size->width(), size->width(),
                                                                  size->height());
                        buffer->Unlock();
                    }
                }
                if (!image.isNull() && callbacks.frame)
                    callbacks.frame(image, *size);
            }
        } catch (...) {
            if (stopping || !callbacks.failed)
                return;
            QString message;
            try {
                throw;
            } catch (const winrt::hresult_error &e) {
                message = e.code() == E_ACCESSDENIED ? QStringLiteral("没有摄像头采集权限。")
                                                     : QString::fromStdWString(std::wstring(e.message()));
            } catch (const std::exception &e) {
                message = QString::fromUtf8(e.what());
            } catch (...) {
                message = QStringLiteral("摄像头预览发生未知错误。");
            }
            callbacks.failed(message);
        }
    }
};

WindowsCameraPreview::WindowsCameraPreview() = default;

WindowsCameraPreview::~WindowsCameraPreview() {
    stop();
}

void WindowsCameraPreview::start(const QString &deviceId, std::optional<CameraCaptureResolution> requested,
                                 Callbacks callbacks) {
    stop();
    QMutexLocker lock(&m_mutex);
    m_state = std::make_shared<State>();
    m_state->worker = std::thread([state = m_state, deviceId, requested, callbacks = std::move(callbacks)] {
        state->run(deviceId, requested, callbacks);
    });
}

void WindowsCameraPreview::stop() {
    QMutexLocker lock(&m_mutex);
    if (!m_state)
        return;
    m_state->stopping = true;
    if (m_state->worker.joinable())
        m_state->worker.join();
    m_state.reset();
}
} // namespace dogsc
