// RecorderCore/CaptureConfiguration.swift and ExportSettings.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "ProjectStyle.h"
namespace dogsc {
enum class CaptureSource { display, window, area, device, cameraOnly };
inline bool capturesDesktop(CaptureSource source) {
    return source == CaptureSource::display || source == CaptureSource::window ||
           source == CaptureSource::area;
}
enum class SystemAudioScope { all, selectedApplication, excludeApplication };
enum class CaptureCodec { hevc, h264, proRes422 };
enum class CaptureResolutionLimit { native, uhd, fullHD };
inline constexpr int supportedFrameRates[] = {24, 30, 45, 60, 90, 120, 165};
inline bool isSupportedFrameRate(int fps) {
    for (int candidate : supportedFrameRates)
        if (fps == candidate)
            return true;
    return false;
}
struct NormalizedRect {
    bool operator==(const NormalizedRect &) const = default;
    double x = 0, y = 0, width = 1, height = 1;
    NormalizedRect constrained() const;
};
QSize h264Compatible(QSize source, QSize maximum = {4096, 2304});
QSize applyCaptureResolutionLimit(QSize source, CaptureResolutionLimit limit);
struct CameraCaptureResolution {
    bool operator==(const CameraCaptureResolution &) const = default;
    int width = 0, height = 0;
    CameraCaptureResolution qualitySize() const {
        return {std::max(width, height), std::min(width, height)};
    }
    QString id() const;
    QString resolutionLabel() const;
    QString aspectRatioLabel() const;
    QString label() const;
};
struct CaptureConfiguration {
    bool operator==(const CaptureConfiguration &) const = default;
    CaptureSource source = CaptureSource::display;
    std::optional<quint32> displayId, windowId;
    std::optional<QString> displayName, windowName, selectedApplicationBundleIdentifier,
        selectedApplicationName;
    std::optional<NormalizedRect> area;
    std::optional<QString> deviceId, deviceName;
    int captureFrameRate = 60;
    CaptureCodec captureCodec = CaptureCodec::hevc;
    CaptureResolutionLimit captureResolutionLimit = CaptureResolutionLimit::native;
    bool windowCaptureCompactHevc = false;
    bool recordsKeyboardHints = false;
    bool hidesDesktopFiles = false, hidesDock = false, recordsSystemAudio = true;
    SystemAudioScope systemAudioScope = SystemAudioScope::all;
    std::optional<quint32> systemAudioProcessId;
    std::optional<QString> systemAudioAppName;
    bool recordsMicrophone = false;
    std::optional<QString> microphoneDeviceId, microphoneDeviceName;
    bool recordsCamera = false;
    std::optional<QString> cameraDeviceId, cameraDeviceName;
    std::optional<CameraCaptureResolution> cameraCaptureResolution;
    static CaptureConfiguration decode(const QJsonObject &object);
    QJsonObject encode() const;
};
enum class ExportVideoCodec { h264, hevc };
enum class ExportQuality { compact, high, maximum };
QString exportVideoCodecLabel(ExportVideoCodec codec);
QString exportQualityLabel(ExportQuality quality);
QString exportQualityDetail(ExportQuality quality);
struct ExportSettings {
    bool operator==(const ExportSettings &) const = default;
    int frameRate = 60;
    CanvasResolution resolution = CanvasResolution::source;
    // Optional so projects without an explicit per-project choice follow the
    // user's configurable default export codec & quality preferences.
    std::optional<ExportVideoCodec> videoCodec;
    std::optional<ExportQuality> quality;
    ExportVideoCodec resolvedVideoCodec(ExportVideoCodec fallback = ExportVideoCodec::h264) const {
        return videoCodec.value_or(fallback);
    }
    ExportQuality resolvedQuality(ExportQuality fallback = ExportQuality::high) const {
        return quality.value_or(fallback);
    }
    // H.264 caps output at 4096 max edge; switching back to HEVC restores native pixels.
    QSize outputDimensions(QSize requested,
                           ExportVideoCodec fallbackCodec = ExportVideoCodec::h264) const;
    static ExportSettings decode(const QJsonObject &object);
    QJsonObject encode() const;
};
struct FrameIntervalDiagnostics {
    qsizetype sampleCount = 0, over25Milliseconds = 0, over33Milliseconds = 0,
              over50Milliseconds = 0, maximumConsecutiveOver33Milliseconds = 0;
    double p50 = 0, p90 = 0, p95 = 0, p99 = 0, maximum = 0;
    static FrameIntervalDiagnostics consuming(QVector<double> &intervals);
    QJsonObject encode() const;
};
struct FrameRateMeasurement {
    int target = 60;
    qint64 receivedFrames = 0, deliveredFrames = 0, writerDroppedFrames = 0, idleFrames = 0;
    double elapsed = 0, maxFrameInterval = 0;
    FrameIntervalDiagnostics intervalDiagnostics;
    double deliveryFramesPerSecond() const;
    bool isMostlyIdle() const {
        return idleFrames > receivedFrames;
    }
    double actualFramesPerSecond() const;
    double deliveryRatio() const;
    double averageFrameInterval() const;
    qint64 estimatedDroppedFrames() const;
    double droppedFrameRatio() const;
};
} // namespace dogsc
