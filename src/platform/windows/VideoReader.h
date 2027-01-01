#pragma once
#include "render/SharedGpuFrame.h"
#include <QImage>
#include <QSize>
#include <QString>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
namespace dogsc {
struct DecodedVideoFrame {
    QImage image;
    qint64 presentationTime100ns = 0;
    std::optional<SharedGpuFrame> gpuFrame;
};
// Thrown when the interruption predicate stops a decode; the reader must not
// be reused afterwards.
struct VideoReaderInterrupted : std::runtime_error {
    VideoReaderInterrupted() : std::runtime_error("视频解码已中断") {}
};
// Serial decoder for media analysis, thumbnails and deterministic frame checks.
// A worker owns the reader and its COM apartment; never call it on a UI callback.
class VideoReader {
  public:
    explicit VideoReader(const QString &path);
    ~VideoReader();
    VideoReader(const VideoReader &) = delete;
    VideoReader &operator=(const VideoReader &) = delete;
    double duration() const;
    QSize size() const;
    // Caps GPU VideoProcessor output size (aspect-preserving, even dimensions, never upscales).
    // Leave unset (default) for full native resolution (e.g. export).
    void setMaxOutputSize(QSize maxSize);
    // When enabled on a hardware-decoded reader, VideoProcessorBlt writes into a 3-slot
    // D3D11_RESOURCE_MISC_SHARED ring and returns DecodedVideoFrame::gpuFrame without
    // CPU staging readback. Falls back transparently to QImage on software decode.
    void setSharedGpuOutputEnabled(bool enabled);
    // `tolerance` (seconds) accepts a picture that close to the request, like
    // AVAssetImageGenerator's requested tolerances, so a seek can stop at a
    // nearby key frame instead of decoding forward to the exact time.
    std::optional<DecodedVideoFrame> frameAt(double sourceTime, double tolerance = 0);
    // Lands directly on the nearest keyframe at or before `sourceTime` in O(1) decode
    // (no intra-GOP forward scan) for instant scrubbing / looping background jumps.
    std::optional<DecodedVideoFrame> seekKeyframeAt(double sourceTime);
    // Polled between decoded samples; returning true throws VideoReaderInterrupted.
    void setInterruption(std::function<bool()> interrupted);
    std::optional<DecodedVideoFrame> loopingFrameAt(double outputTime);
    // The next frame in presentation order after the last returned one;
    // nothing at the end of the stream.
    std::optional<DecodedVideoFrame> nextFrame();
    // Timestamp (100 ns) of the already-buffered next sample without CPU pixel readback.
    std::optional<qint64> peekNextPresentationTime100ns() const;
    // Advances past the next sample without performing a GPU->CPU pixel readback.
    bool skipNextFrame();
    // True when backed by a D3D11 DXVA hardware decoder device manager.
    bool usesHardwareDecode() const;

  private:
    struct State;
    std::unique_ptr<State> m_state;
};
} // namespace dogsc
