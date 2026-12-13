#include "ExportMediaWriter.h"
#include "editor/EditorExport.h"
#include <QtConcurrent>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
#include <windows.h>
#include <codecapi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <winrt/base.h>
namespace dogsc {
using winrt::com_ptr;
namespace {
void check(HRESULT result, const char *what) {
    if (FAILED(result))
        throw ExportError::failed(
            QString("%1（0x%2）").arg(what).arg(quint32(result), 8, 16, QChar('0')));
}
struct MediaFoundationRuntime {
    MediaFoundationRuntime() {
        check(MFStartup(MF_VERSION), "Media Foundation 无法启动");
    }
    ~MediaFoundationRuntime() {
        MFShutdown();
    }
};
// Premultiplying by alpha composites the straight colour over black, like
// rendering a premultiplied image into an opaque encoder buffer.
inline void pixel(const uchar *p, int &r, int &g, int &b) {
    const int a = p[3];
    if (a == 255) {
        r = p[0], g = p[1], b = p[2];
    } else {
        r = (p[0] * a + 127) / 255, g = (p[1] * a + 127) / 255, b = (p[2] * a + 127) / 255;
    }
}
} // namespace

void convertToNv12(const QImage &source, QSize encoded, uchar *destination) {
    const QImage image = source.format() == QImage::Format_RGBA8888
                             ? source
                             : source.convertToFormat(QImage::Format_RGBA8888);
    const int width = encoded.width(), height = encoded.height();
    const int lastX = image.width() - 1, lastY = image.height() - 1;
    uchar *luma = destination;
    uchar *chroma = destination + size_t(width) * height;
    // Fixed-point BT.709 limited range (coefficients scaled by 256).
    const auto rows = [&](int pairBegin, int pairEnd) {
        for (int pair = pairBegin; pair < pairEnd; ++pair) {
            const int y0 = pair * 2;
            const uchar *top = image.constScanLine(std::min(y0, lastY));
            const uchar *bottom = image.constScanLine(std::min(y0 + 1, lastY));
            uchar *yTop = luma + size_t(y0) * width;
            uchar *yBottom = luma + size_t(y0 + 1) * width;
            uchar *uv = chroma + size_t(pair) * width;
            for (int x = 0; x < width; x += 2) {
                int rs = 0, gs = 0, bs = 0;
                const int xs[2] = {std::min(x, lastX), std::min(x + 1, lastX)};
                for (int dy = 0; dy < 2; ++dy) {
                    const uchar *row = dy ? bottom : top;
                    uchar *out = dy ? yBottom : yTop;
                    for (int dx = 0; dx < 2; ++dx) {
                        int r, g, b;
                        pixel(row + xs[dx] * 4, r, g, b);
                        out[x + dx] = uchar(((47 * r + 157 * g + 16 * b + 128) >> 8) + 16);
                        rs += r, gs += g, bs += b;
                    }
                }
                rs = (rs + 2) / 4, gs = (gs + 2) / 4, bs = (bs + 2) / 4;
                uv[x] = uchar(std::clamp(((-26 * rs - 86 * gs + 112 * bs + 128) >> 8) + 128, 16, 240));
                uv[x + 1] =
                    uchar(std::clamp(((112 * rs - 102 * gs - 10 * bs + 128) >> 8) + 128, 16, 240));
            }
        }
    };
    const int pairs = height / 2;
    constexpr int chunk = 64;
    if (pairs <= chunk) {
        rows(0, pairs);
        return;
    }
    QVector<int> starts;
    for (int begin = 0; begin < pairs; begin += chunk)
        starts.push_back(begin);
    QtConcurrent::blockingMap(starts, [&](int begin) { rows(begin, std::min(begin + chunk, pairs)); });
}

struct ExportMediaWriter::State {
    MediaFoundationRuntime runtime;
    com_ptr<IMFSinkWriter> writer;
    std::optional<DWORD> videoStream, audioStream;
    QSize size;
    bool finished = false;
};

ExportMediaWriter::ExportMediaWriter(const QString &path, std::optional<ExportVideoFormat> video,
                                     std::optional<ExportAudioFormat> audio)
    : d(std::make_unique<State>()) {
    com_ptr<IMFAttributes> attributes;
    check(MFCreateAttributes(attributes.put(), 4), "无法创建编码器属性");
    check(attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE), "编码器属性");
    check(attributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE), "编码器属性");
    check(attributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4),
          "编码器属性");
    // MF_MPEG4SINK_MOOV_BEFORE_MDAT wrote files without a valid media data
    // box here; the header is relocated after finishing instead
    // (relocateIsoMovieHeader).
    const auto filename = path.toStdWString();
    check(MFCreateSinkWriterFromURL(filename.c_str(), nullptr, attributes.get(), d->writer.put()),
          "无法创建输出文件");

    if (video) {
        const bool hevc = video->codec == ExportVideoCodec::hevc;
        d->size = QSize((video->size.width() + 1) & ~1, (video->size.height() + 1) & ~1);
        const UINT32 width = d->size.width(), height = d->size.height();
        const auto describe = [&](IMFMediaType *type, const GUID &subtype) {
            check(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), "视频格式");
            check(type->SetGUID(MF_MT_SUBTYPE, subtype), "视频格式");
            check(type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive), "视频格式");
            check(MFSetAttributeSize(type, MF_MT_FRAME_SIZE, width, height), "视频格式");
            check(MFSetAttributeRatio(type, MF_MT_FRAME_RATE, video->frameRate, 1), "视频格式");
            check(MFSetAttributeRatio(type, MF_MT_PIXEL_ASPECT_RATIO, 1, 1), "视频格式");
            check(type->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709), "视频格式");
            check(type->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_sRGB), "视频格式");
            check(type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709), "视频格式");
            check(type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235), "视频格式");
        };
        com_ptr<IMFMediaType> output, input;
        check(MFCreateMediaType(output.put()), "视频格式");
        describe(output.get(), hevc ? MFVideoFormat_HEVC : MFVideoFormat_H264);
        check(output->SetUINT32(MF_MT_AVG_BITRATE, UINT32(video->bitrate)), "视频格式");
        check(output->SetUINT32(MF_MT_MPEG2_PROFILE, hevc ? UINT32(eAVEncH265VProfile_Main_420_8)
                                                          : UINT32(eAVEncH264VProfile_High)),
              "视频格式");
        DWORD stream = 0;
        if (FAILED(d->writer->AddStream(output.get(), &stream)))
            throw ExportError::failed(hevc ? "无法创建 HEVC 视频编码轨（系统缺少 HEVC 编码器）"
                                           : "无法创建硬件视频编码轨");
        check(MFCreateMediaType(input.put()), "视频格式");
        describe(input.get(), MFVideoFormat_NV12);
        com_ptr<IMFAttributes> encoding;
        check(MFCreateAttributes(encoding.put(), 6), "编码参数");
        check(encoding->SetUINT32(CODECAPI_AVEncCommonRateControlMode,
                                  eAVEncCommonRateControlMode_UnconstrainedVBR),
              "编码参数");
        check(encoding->SetUINT32(CODECAPI_AVEncCommonMeanBitRate, UINT32(video->bitrate)),
              "编码参数");
        check(encoding->SetUINT32(CODECAPI_AVEncMPVGOPSize, UINT32(video->frameRate * 2)),
              "编码参数");
        // AVVideoAllowFrameReorderingKey: false.
        check(encoding->SetUINT32(CODECAPI_AVEncMPVDefaultBPictureCount, 0), "编码参数");
        // Favor high encode throughput when hardware encoder supports it (0=speed, 100=quality).
        encoding->SetUINT32(CODECAPI_AVEncCommonQualityVsSpeed, 35);
        if (FAILED(d->writer->SetInputMediaType(stream, input.get(), encoding.get()))) {
            // Retry with default encoder attributes for strict hardware/software MFT drivers.
            if (FAILED(d->writer->SetInputMediaType(stream, input.get(), nullptr)))
                throw ExportError::failed("无法创建硬件视频编码轨");
        }
        d->videoStream = stream;
    }
    if (audio) {
        // v0.2.1: negotiate a supported AAC bitrate downward if the OS encoder
        // rejects the preferred rate on constrained formats/devices.
        const int candidates[3] = {audio->bitrate, std::min(audio->bitrate, 128000), 96000};
        std::optional<DWORD> createdStream;
        for (int idx = 0; idx < 3 && !createdStream; ++idx) {
            if (idx > 0 && candidates[idx] == candidates[idx - 1])
                continue;
            com_ptr<IMFMediaType> output, input;
            check(MFCreateMediaType(output.put()), "音频格式");
            check(output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio), "音频格式");
            check(output->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC), "音频格式");
            check(output->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16), "音频格式");
            check(output->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, ExportAudioFormat::sampleRate),
                  "音频格式");
            check(output->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, ExportAudioFormat::channels), "音频格式");
            check(output->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, UINT32(candidates[idx] / 8)),
                  "音频格式");
            DWORD stream = 0;
            if (FAILED(d->writer->AddStream(output.get(), &stream)))
                continue;
            check(MFCreateMediaType(input.put()), "音频格式");
            check(input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio), "音频格式");
            check(input->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM), "音频格式");
            check(input->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16), "音频格式");
            check(input->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, ExportAudioFormat::sampleRate),
                  "音频格式");
            check(input->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, ExportAudioFormat::channels), "音频格式");
            check(input->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 2 * ExportAudioFormat::channels),
                  "音频格式");
            check(input->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,
                                   2 * ExportAudioFormat::channels * ExportAudioFormat::sampleRate),
                  "音频格式");
            if (SUCCEEDED(d->writer->SetInputMediaType(stream, input.get(), nullptr)))
                createdStream = stream;
        }
        if (!createdStream)
            throw ExportError::failed("无法创建 AAC 混音编码轨");
        d->audioStream = *createdStream;
    }
    check(d->writer->BeginWriting(), "编码器无法启动");
}

ExportMediaWriter::~ExportMediaWriter() = default;

QSize ExportMediaWriter::encodedSize() const {
    return d->size;
}

void ExportMediaWriter::appendVideo(const QImage &frame, qint64 time, qint64 duration) {
    if (!d->videoStream || d->finished)
        throw ExportError::failed("视频编码器已失效");
    const DWORD bytes = DWORD(d->size.width()) * d->size.height() * 3 / 2;
    com_ptr<IMFMediaBuffer> buffer;
    check(MFCreateMemoryBuffer(bytes, buffer.put()), "无法分配视频帧");
    BYTE *destination = nullptr;
    check(buffer->Lock(&destination, nullptr, nullptr), "无法分配视频帧");
    convertToNv12(frame, d->size, destination);
    buffer->Unlock();
    check(buffer->SetCurrentLength(bytes), "无法分配视频帧");
    com_ptr<IMFSample> sample;
    check(MFCreateSample(sample.put()), "无法分配视频帧");
    check(sample->AddBuffer(buffer.get()), "无法分配视频帧");
    check(sample->SetSampleTime(time), "写入视频帧失败");
    check(sample->SetSampleDuration(std::max<qint64>(duration, 1)), "写入视频帧失败");
    check(d->writer->WriteSample(*d->videoStream, sample.get()), "写入视频帧失败");
}

void ExportMediaWriter::appendNv12(const uchar *nv12, qint64 time, qint64 duration) {
    if (!d->videoStream || d->finished || !nv12)
        throw ExportError::failed("视频编码器已失效");
    const DWORD bytes = DWORD(d->size.width()) * d->size.height() * 3 / 2;
    com_ptr<IMFMediaBuffer> buffer;
    check(MFCreateMemoryBuffer(bytes, buffer.put()), "无法分配视频帧");
    BYTE *destination = nullptr;
    check(buffer->Lock(&destination, nullptr, nullptr), "无法分配视频帧");
    std::memcpy(destination, nv12, bytes);
    buffer->Unlock();
    check(buffer->SetCurrentLength(bytes), "无法分配视频帧");
    com_ptr<IMFSample> sample;
    check(MFCreateSample(sample.put()), "无法分配视频帧");
    check(sample->AddBuffer(buffer.get()), "无法分配视频帧");
    check(sample->SetSampleTime(time), "写入视频帧失败");
    check(sample->SetSampleDuration(std::max<qint64>(duration, 1)), "写入视频帧失败");
    check(d->writer->WriteSample(*d->videoStream, sample.get()), "写入视频帧失败");
}

void ExportMediaWriter::appendAudio(const float *interleaved, int frames, qint64 time) {
    if (!d->audioStream || d->finished)
        throw ExportError::failed("写入音频失败");
    if (frames <= 0)
        return;
    const int count = frames * ExportAudioFormat::channels;
    const DWORD bytes = DWORD(count) * sizeof(qint16);
    com_ptr<IMFMediaBuffer> buffer;
    check(MFCreateMemoryBuffer(bytes, buffer.put()), "写入音频失败");
    BYTE *destination = nullptr;
    check(buffer->Lock(&destination, nullptr, nullptr), "写入音频失败");
    auto *pcm = reinterpret_cast<qint16 *>(destination);
    for (int i = 0; i < count; ++i) {
        const float v = std::isfinite(interleaved[i]) ? std::clamp(interleaved[i], -1.0f, 1.0f) : 0;
        pcm[i] = qint16(std::lround(v * 32767.0f));
    }
    buffer->Unlock();
    check(buffer->SetCurrentLength(bytes), "写入音频失败");
    com_ptr<IMFSample> sample;
    check(MFCreateSample(sample.put()), "写入音频失败");
    check(sample->AddBuffer(buffer.get()), "写入音频失败");
    check(sample->SetSampleTime(time), "写入音频失败");
    check(sample->SetSampleDuration(qint64(frames) * 10000000 / ExportAudioFormat::sampleRate),
          "写入音频失败");
    check(d->writer->WriteSample(*d->audioStream, sample.get()), "写入音频失败");
}

void ExportMediaWriter::finish() {
    if (d->finished)
        return;
    d->finished = true;
    check(d->writer->Finalize(), "编码器结束异常");
    // Releasing the sink closes the file for the header relocation.
    d->writer = nullptr;
}
} // namespace dogsc
