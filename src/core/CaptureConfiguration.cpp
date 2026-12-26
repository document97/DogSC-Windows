#include "CaptureConfiguration.h"
#include "JsonContract.h"
#include <cmath>
#include <limits>
#include <numeric>
namespace dogsc {
namespace {
using namespace json;
const QStringList sources{"整块屏幕", "单个窗口", "自选区域", "iOS 设备", "仅摄像头"},
    audioScopes{"全部系统声音", "所选窗口 App", "排除指定 App"};
const QStringList codecs{"HEVC", "H.264", "ProRes 422"},
    limits{"原始分辨率", "最高 4K", "最高 1080p"}, resolutions{"原始素材", "1080p", "1440p", "4K"};
std::optional<QString> optionalString(const QJsonObject &o, const QString &key) {
    return present(o, key) ? std::optional{requiredString(o, key)} : std::nullopt;
}
std::optional<quint32> optionalId(const QJsonObject &o, const QString &key) {
    if (!present(o, key))
        return std::nullopt;
    const double value = requiredNumber(o, key);
    if (value < 0 || value > std::numeric_limits<quint32>::max() || std::floor(value) != value)
        fail(key);
    return static_cast<quint32>(value);
}
int integer(const QJsonObject &o, const QString &key) {
    const double value = requiredNumber(o, key);
    if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max() ||
        value != std::floor(value))
        fail(key);
    return static_cast<int>(value);
}
int fps(const QJsonObject &o, const QString &key, int fallback) {
    if (!present(o, key))
        return fallback;
    const int value = integer(o, key);
    if (!isSupportedFrameRate(value))
        fail(key);
    return value;
}
template <class T>
void optional(QJsonObject &o, const QString &key, const std::optional<T> &value) {
    if (value) {
        if constexpr (std::is_integral_v<T>)
            o[key] = qint64(*value);
        else
            o[key] = *value;
    }
}
double percentile(double p, const QVector<double> &sorted) {
    if (sorted.isEmpty())
        return 0;
    const double position = (sorted.size() - 1) * std::clamp(p, 0.0, 1.0);
    const auto lower = static_cast<qsizetype>(std::floor(position)),
               upper = static_cast<qsizetype>(std::ceil(position));
    const double fraction = position - lower;
    return sorted[lower] * (1 - fraction) + sorted[upper] * fraction;
}
} // namespace
NormalizedRect NormalizedRect::constrained() const {
    const double xx = std::clamp(x, 0.0, 1.0), yy = std::clamp(y, 0.0, 1.0);
    return {xx, yy, std::min(std::max(width, .02), 1 - xx),
            std::min(std::max(height, .02), 1 - yy)};
}
QSize h264Compatible(QSize source, QSize maximum) {
    const int width = std::max(source.width(), 2), height = std::max(source.height(), 2);
    const double scale =
        std::min({1.0, double(maximum.width()) / width, double(maximum.height()) / height});
    return {std::max(int(std::floor(width * scale)) / 2 * 2, 2),
            std::max(int(std::floor(height * scale)) / 2 * 2, 2)};
}
QSize applyCaptureResolutionLimit(QSize source, CaptureResolutionLimit limit) {
    if (limit == CaptureResolutionLimit::native)
        return source;
    const int longEdge = limit == CaptureResolutionLimit::uhd ? 3840 : 1920,
              shortEdge = limit == CaptureResolutionLimit::uhd ? 2160 : 1080;
    return h264Compatible(source, source.width() >= source.height() ? QSize{longEdge, shortEdge}
                                                                    : QSize{shortEdge, longEdge});
}
QString CameraCaptureResolution::id() const {
    return QString("%1x%2").arg(width).arg(height);
}
QString CameraCaptureResolution::resolutionLabel() const {
    if ((width == 3840 || width == 4096) && height == 2160)
        return "4K";
    if (width == 2560 && height == 1440)
        return "1440p";
    if (width == 1920 && height == 1080)
        return "1080p";
    if (width == 1280 && height == 720)
        return "720p";
    return QString("%1×%2").arg(width).arg(height);
}
QString CameraCaptureResolution::aspectRatioLabel() const {
    const qint64 divisor = std::gcd(std::max(std::abs(qint64(width)), qint64(1)),
                                    std::max(std::abs(qint64(height)), qint64(1)));
    return QString("%1:%2").arg(width / divisor).arg(height / divisor);
}
QString CameraCaptureResolution::label() const {
    return QString("%1 · %2 · %3×%4")
        .arg(resolutionLabel(), aspectRatioLabel())
        .arg(width)
        .arg(height);
}
CaptureConfiguration CaptureConfiguration::decode(const QJsonObject &o) {
    using namespace json;
    CaptureConfiguration result;
    result.source = enumeration(o, "source", sources, result.source);
    result.displayId = optionalId(o, "displayID");
    result.windowId = optionalId(o, "windowID");
    result.displayName = optionalString(o, "displayName");
    result.windowName = optionalString(o, "windowName");
    result.selectedApplicationBundleIdentifier =
        optionalString(o, "selectedApplicationBundleIdentifier");
    result.selectedApplicationName = optionalString(o, "selectedApplicationName");
    if (present(o, "area")) {
        const auto rect = object(o, "area");
        result.area = NormalizedRect{requiredNumber(rect, "x"), requiredNumber(rect, "y"),
                                     requiredNumber(rect, "width"), requiredNumber(rect, "height")};
    }
    result.deviceId = optionalString(o, "deviceID");
    result.deviceName = optionalString(o, "deviceName");
    result.captureFrameRate = fps(o, "captureFrameRate", 60);
    // The source constructor defaults to HEVC, but legacy decoding defaults to H.264.
    result.captureCodec = enumeration(o, "captureCodec", codecs, CaptureCodec::h264);
    result.captureResolutionLimit =
        enumeration(o, "captureResolutionLimit", limits, result.captureResolutionLimit);
    result.windowCaptureCompactHevc = boolean(o, "windowCaptureCompactHevc", false);
    result.recordsKeyboardHints = boolean(o, "recordsKeyboardHints", false);
    result.hidesDesktopFiles = boolean(o, "hidesDesktopFiles", false);
    result.hidesDock = boolean(o, "hidesDock", false);
    result.recordsSystemAudio = boolean(o, "recordsSystemAudio", true);
    result.systemAudioScope =
        enumeration(o, "systemAudioScope", audioScopes, result.systemAudioScope);
    result.systemAudioProcessId = optionalId(o, "systemAudioProcessID");
    result.systemAudioAppName = optionalString(o, "systemAudioAppName");
    result.recordsMicrophone = boolean(o, "recordsMicrophone", false);
    result.microphoneDeviceId = optionalString(o, "microphoneDeviceID");
    result.microphoneDeviceName = optionalString(o, "microphoneDeviceName");
    result.recordsCamera = boolean(o, "recordsCamera", false);
    result.cameraDeviceId = optionalString(o, "cameraDeviceID");
    result.cameraDeviceName = optionalString(o, "cameraDeviceName");
    if (present(o, "cameraCaptureResolution")) {
        const auto res = object(o, "cameraCaptureResolution");
        result.cameraCaptureResolution =
            CameraCaptureResolution{integer(res, "width"), integer(res, "height")};
    }
    return result;
}
QJsonObject CaptureConfiguration::encode() const {
    using namespace json;
    QJsonObject result{{"source", label(source, sources)},
                       {"captureFrameRate", captureFrameRate},
                       {"captureCodec", label(captureCodec, codecs)},
                       {"captureResolutionLimit", label(captureResolutionLimit, limits)},
                       {"hidesDesktopFiles", hidesDesktopFiles},
                       {"hidesDock", hidesDock},
                       {"recordsSystemAudio", recordsSystemAudio},
                       {"systemAudioScope", label(systemAudioScope, audioScopes)},
                       {"recordsMicrophone", recordsMicrophone},
                       {"recordsCamera", recordsCamera}};
    if (windowCaptureCompactHevc)
        result["windowCaptureCompactHevc"] = true;
    if (recordsKeyboardHints)
        result["recordsKeyboardHints"] = true;
    optional(result, "displayID", displayId);
    optional(result, "displayName", displayName);
    optional(result, "windowID", windowId);
    optional(result, "windowName", windowName);
    optional(result, "selectedApplicationBundleIdentifier", selectedApplicationBundleIdentifier);
    optional(result, "selectedApplicationName", selectedApplicationName);
    optional(result, "systemAudioProcessID", systemAudioProcessId);
    optional(result, "systemAudioAppName", systemAudioAppName);
    optional(result, "deviceID", deviceId);
    optional(result, "deviceName", deviceName);
    optional(result, "microphoneDeviceID", microphoneDeviceId);
    optional(result, "microphoneDeviceName", microphoneDeviceName);
    optional(result, "cameraDeviceID", cameraDeviceId);
    optional(result, "cameraDeviceName", cameraDeviceName);
    if (area)
        result["area"] = QJsonObject{
            {"x", area->x}, {"y", area->y}, {"width", area->width}, {"height", area->height}};
    if (cameraCaptureResolution)
        result["cameraCaptureResolution"] = QJsonObject{
            {"width", cameraCaptureResolution->width}, {"height", cameraCaptureResolution->height}};
    return result;
}
QString exportVideoCodecLabel(ExportVideoCodec codec) {
    return codec == ExportVideoCodec::hevc ? QStringLiteral("HEVC") : QStringLiteral("H.264");
}
QString exportQualityLabel(ExportQuality quality) {
    switch (quality) {
    case ExportQuality::compact: return QStringLiteral("体积优先");
    case ExportQuality::high: return QStringLiteral("高质量");
    case ExportQuality::maximum: return QStringLiteral("极致");
    }
    return QStringLiteral("高质量");
}
QString exportQualityDetail(ExportQuality quality) {
    switch (quality) {
    case ExportQuality::compact: return QStringLiteral("文件更小，适合快速分享");
    case ExportQuality::high: return QStringLiteral("兼顾画质和文件大小");
    case ExportQuality::maximum: return QStringLiteral("保留更多细节，文件更大");
    }
    return QStringLiteral("兼顾画质和文件大小");
}
QSize ExportSettings::outputDimensions(QSize requested, ExportVideoCodec fallbackCodec) const {
    if (resolvedVideoCodec(fallbackCodec) != ExportVideoCodec::h264 ||
        std::max(requested.width(), requested.height()) <= 4096)
        return requested;
    const double scale = 4096.0 / double(std::max(requested.width(), requested.height()));
    const auto even = [scale](int edge) {
        return std::max(2, int(std::llround(double(edge) * scale / 2.0)) * 2);
    };
    return {even(requested.width()), even(requested.height())};
}
ExportSettings ExportSettings::decode(const QJsonObject &o) {
    if (!json::present(o, "frameRate") || !json::present(o, "resolution"))
        json::fail("exportSettings");
    ExportSettings result;
    result.frameRate = fps(o, "frameRate", 60);
    result.resolution = json::enumeration(o, "resolution", resolutions, CanvasResolution::source);
    if (json::present(o, "videoCodec")) {
        const QString raw = o.value("videoCodec").toString();
        if (raw == QLatin1String("hevc"))
            result.videoCodec = ExportVideoCodec::hevc;
        else if (raw == QLatin1String("h264"))
            result.videoCodec = ExportVideoCodec::h264;
        else
            result.videoCodec = std::nullopt;
    } else {
        result.videoCodec = std::nullopt;
    }
    if (json::present(o, "quality")) {
        const QString raw = o.value("quality").toString();
        if (raw == QLatin1String("compact"))
            result.quality = ExportQuality::compact;
        else if (raw == QLatin1String("high"))
            result.quality = ExportQuality::high;
        else if (raw == QLatin1String("maximum"))
            result.quality = ExportQuality::maximum;
        else
            result.quality = std::nullopt;
    } else {
        result.quality = std::nullopt;
    }
    return result;
}
QJsonObject ExportSettings::encode() const {
    QJsonObject o{{"frameRate", frameRate}, {"resolution", resolutionLabel(resolution)}};
    if (videoCodec)
        o["videoCodec"] = (*videoCodec == ExportVideoCodec::hevc ? QStringLiteral("hevc")
                                                                 : QStringLiteral("h264"));
    if (quality)
        o["quality"] = *quality == ExportQuality::compact   ? QStringLiteral("compact")
                       : *quality == ExportQuality::maximum ? QStringLiteral("maximum")
                                                            : QStringLiteral("high");
    return o;
}
FrameIntervalDiagnostics FrameIntervalDiagnostics::consuming(QVector<double> &intervals) {
    FrameIntervalDiagnostics result;
    intervals.erase(std::remove_if(intervals.begin(), intervals.end(),
                                   [](double t) { return !std::isfinite(t) || t <= 0; }),
                    intervals.end());
    result.sampleCount = intervals.size();
    qsizetype run = 0;
    for (double t : intervals) {
        if (t > .025)
            ++result.over25Milliseconds;
        if (t > 1.0 / 30) {
            ++result.over33Milliseconds;
            ++run;
            result.maximumConsecutiveOver33Milliseconds =
                std::max(result.maximumConsecutiveOver33Milliseconds, run);
        } else
            run = 0;
        if (t > .05)
            ++result.over50Milliseconds;
    }
    std::sort(intervals.begin(), intervals.end());
    result.p50 = percentile(.5, intervals);
    result.p90 = percentile(.9, intervals);
    result.p95 = percentile(.95, intervals);
    result.p99 = percentile(.99, intervals);
    result.maximum = intervals.isEmpty() ? 0 : intervals.back();
    return result;
}
QJsonObject FrameIntervalDiagnostics::encode() const {
    return {{"sampleCount", qint64(sampleCount)},
            {"p50", p50},
            {"p90", p90},
            {"p95", p95},
            {"p99", p99},
            {"maximum", maximum},
            {"over25Milliseconds", qint64(over25Milliseconds)},
            {"over33Milliseconds", qint64(over33Milliseconds)},
            {"over50Milliseconds", qint64(over50Milliseconds)},
            {"maximumConsecutiveOver33Milliseconds", qint64(maximumConsecutiveOver33Milliseconds)}};
}
double FrameRateMeasurement::deliveryFramesPerSecond() const {
    return elapsed > 0 && receivedFrames + idleFrames > 1
               ? double(receivedFrames + idleFrames) / elapsed
               : 0;
}
double FrameRateMeasurement::actualFramesPerSecond() const {
    return elapsed > 0 && deliveredFrames > 1 ? double(deliveredFrames - 1) / elapsed : 0;
}
double FrameRateMeasurement::deliveryRatio() const {
    return target > 0 ? actualFramesPerSecond() / target : 0;
}
double FrameRateMeasurement::averageFrameInterval() const {
    return receivedFrames > 1 && elapsed > 0 ? elapsed / (receivedFrames - 1) : 0;
}
qint64 FrameRateMeasurement::estimatedDroppedFrames() const {
    const auto expected = qint64(std::round(elapsed * target)) + 1;
    return std::max(std::max(expected - deliveredFrames, qint64(0)), writerDroppedFrames);
}
double FrameRateMeasurement::droppedFrameRatio() const {
    const auto dropped = estimatedDroppedFrames(), expected = deliveredFrames + dropped;
    return expected > 0 ? double(dropped) / expected : 0;
}
} // namespace dogsc
