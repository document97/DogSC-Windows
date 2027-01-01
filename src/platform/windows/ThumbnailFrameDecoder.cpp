#include "ThumbnailFrameDecoder.h"
#include "MediaAnalyzer.h"
#include "VideoReader.h"
#include <QTransform>
#include <cmath>
#include <objbase.h>
namespace dogsc {
namespace {
// Leased decoders move between pool threads, so their Media Foundation
// objects live in the process MTA. Holding one MTA usage keeps that apartment
// alive even while no worker thread has initialized COM.
void keepMultithreadedApartment() {
    static const bool kept = [] {
        CO_MTA_USAGE_COOKIE cookie{};
        return SUCCEEDED(CoIncrementMTAUsage(&cookie));
    }();
    (void)kept;
}

class WindowsThumbnailFrameDecoder final : public EditorThumbnailFrameDecoder {
  public:
    WindowsThumbnailFrameDecoder(QString path, QSize maximumSize, double tolerance)
        : m_path(std::move(path)), m_maximumSize(maximumSize), m_tolerance(tolerance) {}

    QImage image(double assetTime, const std::function<bool()> &interrupted) override {
        keepMultithreadedApartment();
        if (!m_reader) {
            const auto probe = MediaAnalyzer::probe(m_path);
            if (!probe.video)
                throw std::runtime_error("素材中没有视频轨道。");
            const auto &m = probe.video->transform;
            m_transform = QTransform(m[0], m[1], m[2], m[3], 0, 0);
            m_reader = std::make_unique<VideoReader>(m_path);
            if (m_maximumSize.isValid() && m_maximumSize.width() > 0 && m_maximumSize.height() > 0)
                m_reader->setMaxOutputSize(m_maximumSize);
        }
        // The predicate refers to the caller's stack; never keep it.
        m_reader->setInterruption(interrupted);
        struct Clear {
            VideoReader &reader;
            ~Clear() {
                reader.setInterruption({});
            }
        } clear{*m_reader};
        // A request at the very end shows the last picture.
        const double duration = m_reader->duration();
        const double time = std::min(std::max(assetTime, 0.0), std::max(duration - 1e-4, 0.0));
        // Timeline filmstrip thumbnails pass a small tile-width tolerance (<= 0.12s) and small
        // output size (<= 320px): use O(1) keyframe seek so 4K/8K/16K thumbnails decode in
        // 1 frame instead of scanning 200+ frames per tile and starving live preview NVDEC.
        const bool fastKeyframe =
            m_tolerance >= 0.05 ||
            (m_maximumSize.isValid() && m_maximumSize.width() <= 320 && m_maximumSize.height() <= 320);
        const auto frame = fastKeyframe ? m_reader->seekKeyframeAt(time)
                                        : m_reader->frameAt(time, m_tolerance);
        if (!frame)
            throw std::runtime_error("无法解码缩略图。");
        QImage picture = m_transform.isIdentity()
                             ? frame->image
                             : frame->image.transformed(m_transform, Qt::SmoothTransformation);
        // maximumSize only scales down, preserving the aspect ratio.
        if (picture.width() > m_maximumSize.width() || picture.height() > m_maximumSize.height())
            picture = picture.scaled(m_maximumSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return picture;
    }

  private:
    QString m_path;
    QSize m_maximumSize;
    double m_tolerance;
    QTransform m_transform;
    std::unique_ptr<VideoReader> m_reader;
};
} // namespace

EditorThumbnailDecoderFactory windowsThumbnailDecoderFactory() {
    return [](const QString &path, QSize maximumSize, double tolerance)
               -> std::unique_ptr<EditorThumbnailFrameDecoder> {
        return std::make_unique<WindowsThumbnailFrameDecoder>(path, maximumSize, tolerance);
    };
}
} // namespace dogsc
