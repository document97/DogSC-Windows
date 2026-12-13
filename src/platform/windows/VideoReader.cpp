// Windows adapter for serial AVAssetReader frame selection semantics.
#include "VideoReader.h"
#include "core/IsoMediaTracks.h"
#include <QRect>
#include <cmath>
#include <cstring>
#include <limits>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <windows.h>
#include <winrt/base.h>
namespace dogsc {
using winrt::check_hresult;
using winrt::com_ptr;
namespace {
constexpr DWORD videoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
constexpr DWORD allStreams = static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS);
constexpr DWORD mediaSource = static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE);
} // namespace
struct VideoReader::State {
    struct Runtime {
        Runtime() {
            check_hresult(MFStartup(MF_VERSION));
        }
        ~Runtime() {
            MFShutdown();
        }
    } runtime;
    com_ptr<IMFSourceReader> reader;
    QSize size;
    // Decoded buffers cover the coded size (H.264 rounds up to 16 lines);
    // only the display aperture is picture, as AVFoundation reports it.
    QRect aperture;
    LONG stride = 0;
    qint64 duration = 0;
    // MPEG-4 sources report media-timeline stamps; callers use the movie
    // timeline AVFoundation reports (see IsoMediaTracks).
    qint64 mediaOffset = 0;
    std::optional<DecodedVideoFrame> current, next;
    double lastRequest = -1;
    bool exhausted = false;
    std::function<bool()> interrupted;
    void checkInterruption() const {
        if (interrupted && interrupted())
            throw VideoReaderInterrupted();
    }
    void updateType() {
        com_ptr<IMFMediaType> type;
        check_hresult(reader->GetCurrentMediaType(videoStream, type.put()));
        UINT32 width = 0, height = 0;
        check_hresult(MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &width, &height));
        if (width == 0 || height == 0 || width > 16384 || height > 16384)
            throw std::runtime_error("无效的视频帧尺寸");
        size = {static_cast<int>(width), static_cast<int>(height)};
        aperture = QRect(QPoint(), size);
        MFVideoArea area{};
        for (const GUID &key : {MF_MT_MINIMUM_DISPLAY_APERTURE, MF_MT_GEOMETRIC_APERTURE}) {
            if (FAILED(type->GetBlob(key, reinterpret_cast<UINT8 *>(&area), sizeof(area), nullptr)))
                continue;
            const QRect candidate(area.OffsetX.value, area.OffsetY.value, int(area.Area.cx),
                                  int(area.Area.cy));
            if (!candidate.isEmpty() && QRect(QPoint(), size).contains(candidate)) {
                aperture = candidate;
                break;
            }
        }
        UINT32 encodedStride = 0;
        if (SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &encodedStride)))
            stride = static_cast<LONG>(encodedStride);
        else
            check_hresult(
                MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1, width, &stride));
    }
    std::optional<DecodedVideoFrame> read() {
        if (exhausted)
            return std::nullopt;
        for (unsigned attempts = 0; attempts < 65536; ++attempts) {
            checkInterruption();
            DWORD stream = 0, flags = 0;
            LONGLONG timestamp = 0;
            com_ptr<IMFSample> sample;
            check_hresult(
                reader->ReadSample(videoStream, 0, &stream, &flags, &timestamp, sample.put()));
            if (flags & MF_SOURCE_READERF_ERROR)
                throw std::runtime_error("视频解码器报告错误");
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
                updateType();
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                exhausted = true;
            if (!sample) {
                if (exhausted)
                    return std::nullopt;
                continue;
            }
            com_ptr<IMFMediaBuffer> buffer;
            check_hresult(sample->ConvertToContiguousBuffer(buffer.put()));
            QImage image(size, QImage::Format_RGB32);
            if (image.isNull())
                throw std::runtime_error("无法分配解码帧");
            auto twoD = buffer.try_as<IMF2DBuffer>();
            if (twoD) {
                BYTE *top = nullptr;
                LONG pitch = 0;
                check_hresult(twoD->Lock2D(&top, &pitch));
                struct Unlock {
                    IMF2DBuffer *b;
                    ~Unlock() {
                        b->Unlock2D();
                    }
                } unlock{twoD.get()};
                if (std::abs(qint64(pitch)) < qint64(size.width()) * 4)
                    throw std::runtime_error("无效的视频帧行跨度");
                for (int y = 0; y < size.height(); ++y)
                    std::memcpy(image.scanLine(y), top + qint64(y) * pitch,
                                size_t(size.width()) * 4);
            } else {
                BYTE *bytes = nullptr;
                DWORD length = 0;
                check_hresult(buffer->Lock(&bytes, nullptr, &length));
                struct Unlock {
                    IMFMediaBuffer *b;
                    ~Unlock() {
                        b->Unlock();
                    }
                } unlock{buffer.get()};
                const qint64 pitch = std::abs(qint64(stride));
                if (pitch < qint64(size.width()) * 4 ||
                    pitch * (size.height() - 1) + qint64(size.width()) * 4 > length)
                    throw std::runtime_error("视频帧缓冲区不完整");
                const BYTE *top = stride < 0 ? bytes + pitch * (size.height() - 1) : bytes;
                for (int y = 0; y < size.height(); ++y)
                    std::memcpy(image.scanLine(y), top + qint64(y) * stride,
                                size_t(size.width()) * 4);
            }
            if (aperture != image.rect())
                image = image.copy(aperture);
            return DecodedVideoFrame{std::move(image), timestamp + mediaOffset};
        }
        throw std::runtime_error("视频解码没有产生有效帧");
    }
    void seek(qint64 time) {
        PROPVARIANT position{};
        position.vt = VT_I8;
        position.hVal.QuadPart = std::max(time - mediaOffset, qint64(0));
        check_hresult(reader->SetCurrentPosition(GUID_NULL, position));
        exhausted = false;
        current.reset();
        next = read();
    }
};
VideoReader::VideoReader(const QString &path) : m_state(std::make_unique<State>()) {
    auto &s = *m_state;
    const auto filename = path.toStdWString();
    auto initReader = [&](bool enableHardware) -> HRESULT {
        com_ptr<IMFAttributes> attributes;
        HRESULT hr = MFCreateAttributes(attributes.put(), enableHardware ? 2 : 1);
        if (FAILED(hr))
            return hr;
        hr = attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        if (FAILED(hr))
            return hr;
        if (enableHardware)
            attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        com_ptr<IMFSourceReader> candidate;
        hr = MFCreateSourceReaderFromURL(filename.c_str(), attributes.get(), candidate.put());
        if (FAILED(hr))
            return hr;
        hr = candidate->SetStreamSelection(allStreams, FALSE);
        if (FAILED(hr))
            return hr;
        hr = candidate->SetStreamSelection(videoStream, TRUE);
        if (FAILED(hr))
            return hr;
        com_ptr<IMFMediaType> type;
        hr = MFCreateMediaType(type.put());
        if (FAILED(hr))
            return hr;
        type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        hr = candidate->SetCurrentMediaType(videoStream, nullptr, type.get());
        if (FAILED(hr))
            return hr;
        s.reader = std::move(candidate);
        return S_OK;
    };
    HRESULT hr = initReader(true);
    if (FAILED(hr))
        hr = initReader(false);
    check_hresult(hr);
    s.updateType();
    PROPVARIANT length{};
    check_hresult(s.reader->GetPresentationAttribute(mediaSource, MF_PD_DURATION, &length));
    if (length.vt != VT_UI8 ||
        length.uhVal.QuadPart > quint64(std::numeric_limits<qint64>::max())) {
        PropVariantClear(&length);
        throw std::runtime_error("无效的视频时长");
    }
    s.duration = static_cast<qint64>(length.uhVal.QuadPart);
    PropVariantClear(&length);
    if (s.duration <= 0)
        throw std::runtime_error("视频没有可用时长");
    if (const auto tracks = readIsoMovieTracks(path))
        for (const auto &track : *tracks)
            if (track.kind == IsoMediaTrack::Kind::video) {
                s.mediaOffset = std::llround(track.mediaToMovieOffset * 1e7);
                if (track.timeRange)
                    s.duration = std::max(s.duration, std::llround(track.timeRange->end() * 1e7));
                break;
            }
    s.next = s.read();
}
VideoReader::~VideoReader() = default;
double VideoReader::duration() const {
    return m_state->duration / 10000000.0;
}
QSize VideoReader::size() const {
    return m_state->aperture.size();
}
void VideoReader::setInterruption(std::function<bool()> interrupted) {
    m_state->interrupted = std::move(interrupted);
}
std::optional<DecodedVideoFrame> VideoReader::frameAt(double time, double tolerance) {
    auto &s = *m_state;
    if (!std::isfinite(time) || time < 0 || duration() <= 0 || time >= duration())
        return std::nullopt;
    s.checkInterruption();
    const qint64 target =
        std::clamp<qint64>(static_cast<qint64>(time * 10000000), 0, std::max<qint64>(s.duration - 1, 0));
    const qint64 slack =
        std::isfinite(tolerance) && tolerance > 0 ? std::llround(tolerance * 1e7) : 0;
    if (s.exhausted && s.current && time >= s.lastRequest - 1e-4) {
        s.lastRequest = time;
        return s.current;
    }
    // Backward requests reseek; far-forward ones (thumbnails, filmstrips, large cuts)
    // seek instead of decoding every intermediate frame.
    const bool needSeek =
        time < s.lastRequest - 1e-4 ||
        (s.next && target - s.next->presentationTime100ns > 20000000) ||
        (!s.current && !s.next && s.exhausted);
    if (needSeek) {
        s.seek(target);
        // Seeking past the last keyframe on Windows MF can land directly at EOF.
        // Step back progressively so cut boundaries near EOF always yield a valid frame.
        if (!s.next) {
            for (const qint64 back : {qint64(5000000), qint64(20000000), target}) {
                const qint64 fallbackPos = std::max<qint64>(target - back, 0);
                s.seek(fallbackPos);
                if (s.next)
                    break;
                if (fallbackPos == 0)
                    break;
            }
        }
    }
    s.lastRequest = time;
    // A seek lands on a key frame; within tolerance it is the answer.
    if (slack && !s.current && s.next &&
        std::abs(s.next->presentationTime100ns - target) <= slack)
        return s.next;
    while (s.next && s.next->presentationTime100ns <= target + 5000) {
        if (slack && s.current && s.current->presentationTime100ns >= target - slack)
            break;
        s.current = std::move(s.next);
        s.next = s.read();
    }
    // Same initial-frame fallback used by the author's wallpaper reader.
    return s.current ? s.current : s.next;
}
std::optional<DecodedVideoFrame> VideoReader::nextFrame() {
    auto &s = *m_state;
    s.checkInterruption();
    if (!s.next)
        return std::nullopt;
    s.current = std::move(s.next);
    s.next = s.read();
    s.lastRequest = s.current->presentationTime100ns / 10000000.0;
    return s.current;
}
std::optional<DecodedVideoFrame> VideoReader::loopingFrameAt(double time) {
    const double safe = std::max(std::isfinite(time) ? time : 0, 0.0);
    return frameAt(std::fmod(safe, duration()));
}
} // namespace dogsc
