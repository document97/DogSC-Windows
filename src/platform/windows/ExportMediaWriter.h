// The AVAssetWriter of DogSCApp/DirectExportPipeline.swift and the M4A
// session of AudioOnlyExportPipeline.swift: one Media Foundation sink writer
// producing an MPEG-4 file with an H.264/HEVC video stream (BT.709 primaries
// and matrix, sRGB transfer, no frame reordering) and a 48 kHz stereo AAC
// stream at the shared export bitrate.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "core/ExportPolicy.h"
#include <QImage>
#include <QString>
#include <memory>
#include <optional>
namespace dogsc {
struct ExportVideoFormat {
    QSize size;
    int frameRate = 60;
    int bitrate = 0;
    ExportVideoCodec codec = ExportVideoCodec::h264;
};
struct ExportAudioFormat {
    static constexpr int sampleRate = 48000, channels = 2;
    int bitrate = exportAudioBitrate;
};
class ExportMediaWriter {
  public:
    // Throws ExportError. The calling thread must be in a COM apartment.
    ExportMediaWriter(const QString &path, std::optional<ExportVideoFormat>,
                      std::optional<ExportAudioFormat>);
    ~ExportMediaWriter();
    ExportMediaWriter(const ExportMediaWriter &) = delete;
    ExportMediaWriter &operator=(const ExportMediaWriter &) = delete;
    // Straight-alpha sRGB RGBA8888 (D3D11ImagePipeline::readback), encoded as
    // composited over black. Times are in 100 ns units.
    void appendVideo(const QImage &frame, qint64 time, qint64 duration);
    // Pre-converted limited-range BT.709 NV12 buffer (encodedSize().width() *
    // encodedSize().height() * 3 / 2 bytes, e.g. from D3D11ImagePipeline::readbackNv12).
    void appendNv12(const uchar *nv12, qint64 time, qint64 duration);
    // Interleaved stereo float frames at 48 kHz, starting at `time`.
    void appendAudio(const float *interleaved, int frames, qint64 time);
    // Writes the index; the file is incomplete without it.
    void finish();
    QSize encodedSize() const;
    bool usesHardwareD3D() const;

  private:
    struct State;
    std::unique_ptr<State> d;
};
// Limited-range BT.709 4:2:0 planes for the given straight-alpha RGBA8888
// picture over black; odd sizes repeat the last column/row. Exposed for tests.
void convertToNv12(const QImage &rgba, QSize encoded, uchar *destination);
} // namespace dogsc
