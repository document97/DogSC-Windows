#pragma once
#include "recording/CaptureOutput.h"
#include <QSize>
#include <d3d11.h>
#include <winrt/base.h>
namespace dogsc {
// CaptureVideoSample::payload for the Media Foundation sink: a BGRA frame
// surface on the sink's device. The sink scales it aspect-fit into the
// encoded size and converts to NV12 on the GPU.
struct D3D11CaptureFrame {
    winrt::com_ptr<ID3D11Texture2D> texture;
};
// CaptureAudioSample::payload: interleaved PCM in the sample's declared format.
struct PcmCaptureBuffer {
    QByteArray data;
};
struct CaptureSinkOptions {
    QString path;
    winrt::com_ptr<ID3D11Device> device;
    QSize size;
    int frameRate = 60;
    CaptureCodec codec = CaptureCodec::hevc;
    // System audio is encoded as AAC 192 kbps at this rate and channel count.
    std::optional<CaptureAudioFormat> audio;
    bool compactWindowHevc = false;
};
// Hardware H.264/HEVC into fragmented MP4 so an interrupted recording stays
// recoverable. Keyframes every second, no B-frames. Throws ScreenRecorderError.
std::unique_ptr<CaptureSampleSink> makeMediaFoundationCaptureSink(const CaptureSinkOptions &);
} // namespace dogsc
