#include "VideoWriter.h"
#include "MfByteStreamUtil.h"
#include <algorithm>
#include <cstring>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <stdexcept>
#include <windows.h>
#include <winrt/base.h>
namespace dogsc {
using winrt::check_hresult;
using winrt::com_ptr;
qint64 hostTime100ns() {
    LARGE_INTEGER ticks{}, frequency{};
    QueryPerformanceCounter(&ticks);
    QueryPerformanceFrequency(&frequency);
    return static_cast<qint64>(static_cast<long double>(ticks.QuadPart) * 10000000 /
                               frequency.QuadPart);
}
struct VideoWriter::State {
    struct Runtime {
        Runtime() {
            check_hresult(MFStartup(MF_VERSION));
        }
        ~Runtime() {
            MFShutdown();
        }
    } runtime;
    com_ptr<IMFSinkWriter> writer;
    DWORD stream = 0;
    QSize size;
    com_ptr<IMFSample> pending;
    VideoStatistics stats;
    qint64 pendingTime = 0;
    bool finished = false;
    void flush(qint64 nextTime) {
        if (!pending)
            return;
        check_hresult(pending->SetSampleDuration(std::max(nextTime - pendingTime, qint64(1))));
        check_hresult(writer->WriteSample(stream, pending.get()));
        pending = nullptr;
    }
};
VideoWriter::VideoWriter(const QString &path, QSize size) : m_state(std::make_unique<State>()) {
    auto &s = *m_state;
    s.size = QSize((size.width() + 1) & ~1, (size.height() + 1) & ~1);
    if (size.isEmpty() || size.width() > 8192 || size.height() > 8192)
        throw std::invalid_argument("无效的录制尺寸");
    com_ptr<IMFAttributes> attributes;
    check_hresult(MFCreateAttributes(attributes.put(), 2));
    check_hresult(attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE));
    check_hresult(createMfSinkWriter(path, attributes.get(), s.writer.put()));
    auto tagColor = [](IMFMediaType *type) {
        check_hresult(type->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709));
        check_hresult(type->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709));
        check_hresult(type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709));
        check_hresult(type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235));
    };
    com_ptr<IMFMediaType> output, input;
    check_hresult(MFCreateMediaType(output.put()));
    check_hresult(output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    check_hresult(output->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264));
    check_hresult(output->SetUINT32(MF_MT_AVG_BITRATE, 12000000));
    check_hresult(output->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    check_hresult(
        MFSetAttributeSize(output.get(), MF_MT_FRAME_SIZE, s.size.width(), s.size.height()));
    check_hresult(MFSetAttributeRatio(output.get(), MF_MT_FRAME_RATE, 60, 1));
    check_hresult(MFSetAttributeRatio(output.get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    tagColor(output.get());
    check_hresult(s.writer->AddStream(output.get(), &s.stream));
    check_hresult(MFCreateMediaType(input.put()));
    check_hresult(input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    check_hresult(input->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
    check_hresult(input->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    tagColor(input.get());
    check_hresult(
        MFSetAttributeSize(input.get(), MF_MT_FRAME_SIZE, s.size.width(), s.size.height()));
    check_hresult(MFSetAttributeRatio(input.get(), MF_MT_FRAME_RATE, 60, 1));
    check_hresult(MFSetAttributeRatio(input.get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    check_hresult(s.writer->SetInputMediaType(s.stream, input.get(), nullptr));
    check_hresult(s.writer->BeginWriting());
}
VideoWriter::~VideoWriter() = default;
void VideoWriter::append(const QImage &source, qint64 time) {
    auto &s = *m_state;
    if (s.finished || source.isNull())
        return;
    if (s.stats.frames > 0 && time <= s.stats.lastHostTime)
        return;
    if (s.stats.frames == 0)
        s.stats.firstHostTime = time;
    s.flush(time - s.stats.firstHostTime);
    QImage image = source;
    if (image.size() != s.size)
        image = image.scaled(s.size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (image.format() != QImage::Format_RGB32)
        image = image.convertToFormat(QImage::Format_RGB32);
    const int width = s.size.width(), height = s.size.height();
    const DWORD bytes = static_cast<DWORD>(width * height * 3 / 2);
    com_ptr<IMFMediaBuffer> buffer;
    check_hresult(MFCreateMemoryBuffer(bytes, buffer.put()));
    BYTE *dest = nullptr;
    check_hresult(buffer->Lock(&dest, nullptr, nullptr));
    // Limited-range BT.709; NV12 is top-down, avoiding RGB stride ambiguity.
    for (int y = 0; y < height; ++y) {
        auto row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < width; ++x)
            dest[y * width + x] = static_cast<BYTE>(
                ((47 * qRed(row[x]) + 157 * qGreen(row[x]) + 16 * qBlue(row[x]) + 128) >> 8) + 16);
    }
    BYTE *uv = dest + width * height;
    for (int y = 0; y < height; y += 2) {
        auto top = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        auto bottom = reinterpret_cast<const QRgb *>(image.constScanLine(y + 1));
        for (int x = 0; x < width; x += 2) {
            int r = (qRed(top[x]) + qRed(top[x + 1]) + qRed(bottom[x]) + qRed(bottom[x + 1]) + 2) / 4;
            int g =
                (qGreen(top[x]) + qGreen(top[x + 1]) + qGreen(bottom[x]) + qGreen(bottom[x + 1]) + 2) /
                4;
            int b =
                (qBlue(top[x]) + qBlue(top[x + 1]) + qBlue(bottom[x]) + qBlue(bottom[x + 1]) + 2) / 4;
            uv[(y / 2) * width + x] = static_cast<BYTE>(
                std::clamp(((-26 * r - 86 * g + 112 * b + 128) >> 8) + 128, 16, 240));
            uv[(y / 2) * width + x + 1] = static_cast<BYTE>(
                std::clamp(((112 * r - 102 * g - 10 * b + 128) >> 8) + 128, 16, 240));
        }
    }
    check_hresult(buffer->Unlock());
    check_hresult(buffer->SetCurrentLength(bytes));
    check_hresult(MFCreateSample(s.pending.put()));
    check_hresult(s.pending->AddBuffer(buffer.get()));
    s.pendingTime = time - s.stats.firstHostTime;
    check_hresult(s.pending->SetSampleTime(s.pendingTime));
    s.stats.lastHostTime = time;
    ++s.stats.frames;
}
VideoStatistics VideoWriter::finish(qint64 stopTime) {
    auto &s = *m_state;
    if (s.finished)
        return s.stats;
    if (s.stats.frames == 0)
        throw std::runtime_error("录制没有收到屏幕帧");
    const qint64 end = std::max(stopTime, s.stats.lastHostTime + 1) - s.stats.firstHostTime;
    struct ReleaseGuard {
        State &state;
        ~ReleaseGuard() {
            state.writer = nullptr;
            state.finished = true;
        }
    } releaseGuard{s};
    s.flush(end);
    check_hresult(s.writer->Finalize());
    s.stats.duration = end / 10000000.0;
    return s.stats;
}
} // namespace dogsc
