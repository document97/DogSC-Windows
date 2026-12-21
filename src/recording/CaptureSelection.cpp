#include "CaptureSelection.h"
#include "core/Primitives.h"
#include <QLocale>
namespace dogsc {
namespace {
QString fileSize(qint64 bytes) {
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeSIFormat);
}
} // namespace

std::optional<QString> CaptureReadiness::insufficientDiskMessage() const {
    if (!availableDiskBytes || hasSufficientDisk()) return std::nullopt;
    const qint64 available = std::max<qint64>(*availableDiskBytes, 0);
    return QStringLiteral("开始录制需预留约 1 分钟的空间（%1），当前可用 %2。请再释放约 %3 后重试。")
        .arg(fileSize(estimatedOneMinuteBytes), fileSize(available),
             fileSize(estimatedOneMinuteBytes - available));
}

std::optional<QString> CaptureReadiness::frameRateWarningText() const {
    if (displayCanShowTargetRate()) return std::nullopt;
    return QStringLiteral("目标为 %1 FPS，但显示器当前仅报告 %2 Hz；录制会保留实际帧率，不会补帧冒充。")
        .arg(targetFrameRate)
        .arg(*displayRefreshRate);
}

qint64 CaptureReadiness::estimatedRecordingBytes(QSize size, int frameRate, CaptureCodec codec,
                                                 double duration, bool compactWindowHevc) {
    // ProRes is a conservative planning estimate that intentionally stays large.
    qint64 video =
        codec == CaptureCodec::proRes422
            ? std::max<qint64>(qint64(size.width()) * size.height() * frameRate * 2, 100'000'000)
            : exportVideoBitrate(size.width(), size.height(), frameRate);
    if (codec == CaptureCodec::hevc && compactWindowHevc)
        video = std::max<qint64>(qint64(std::llround(double(video) * kCompactWindowHevcBitrateFactor)),
                                 1'500'000);
    return qint64(double(video + 192'000) * duration / 8);
}

CaptureReadiness CaptureReadiness::make(QSize displayPixelSize, std::optional<int> refreshRate,
                                        int targetFrameRate, CaptureCodec codec,
                                        std::optional<qint64> availableDiskBytes,
                                        bool compactWindowHevc) {
    const QSize size =
        codec == CaptureCodec::h264 ? h264Compatible(displayPixelSize) : displayPixelSize;
    return {availableDiskBytes,
            estimatedRecordingBytes(size, targetFrameRate, codec, 60, compactWindowHevc),
            refreshRate, targetFrameRate, codec};
}
} // namespace dogsc
