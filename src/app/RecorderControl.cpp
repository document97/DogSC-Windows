#include "RecorderControl.h"
#include "AppLocalization.h"
#include <QCoreApplication>
#include <cmath>
namespace dogsc {
QString appLocalized(const QString &source) {
    return QCoreApplication::translate("DogSC", source.toUtf8().constData());
}
namespace {
std::string resolutionMessage(CaptureInputDeviceRole role, bool requested) {
    if (role == CaptureInputDeviceRole::camera)
        return requested ? "所选摄像头已断开或不可用，请重新选择。" : "没有找到可用的摄像头。";
    return requested ? "所选麦克风已断开或不可用，请重新选择。" : "没有找到可用的麦克风。";
}
} // namespace

CaptureInputDeviceResolutionError::CaptureInputDeviceResolutionError(
    CaptureInputDeviceRole role, std::optional<QString> requestedId)
    : std::runtime_error(resolutionMessage(role, requestedId.has_value())), role(role),
      requestedId(std::move(requestedId)) {}

CaptureInputDeviceInfo resolveInputDevice(CaptureInputDeviceRole role,
                                          const std::optional<QString> &requestedId,
                                          const QVector<CaptureInputDeviceInfo> &candidates) {
    for (const auto &candidate : candidates)
        if (requestedId ? candidate.id == *requestedId : candidate.isDefault)
            return candidate;
    throw CaptureInputDeviceResolutionError(role, requestedId);
}

QString RecordingQualityWarning::helpText() const {
    const QString separator = appLocalized(QStringLiteral("；"));
    return QStringList{title, recentDroppedFramesText, recentWriteHealthText, droppedFramesText,
                       appLocalized(QStringLiteral("这是画面写入提示，与麦克风录音无关。"))}
        .join(separator);
}

RecordingQualityWarning RecordingQualityWarning::make(qint64 recentWrittenFrames,
                                                      qint64 recentDroppedFrames,
                                                      double recentElapsed,
                                                      qint64 totalDroppedFrames) {
    const qint64 recentTotal = std::max<qint64>(recentWrittenFrames + recentDroppedFrames, 1);
    const double dropRatio = double(recentDroppedFrames) / double(recentTotal);
    return {appLocalized(QStringLiteral("画面写入出现丢帧")),
            appFormat(appLocalized(QStringLiteral("最近 %.1f 秒明确丢弃 %d 帧")),
                      {std::max(recentElapsed, 0.0), recentDroppedFrames}),
            appFormat(appLocalized(QStringLiteral("同期成功写入 %d 帧 · 丢弃比例 %.1f%%")),
                      {recentWrittenFrames, dropRatio * 100}),
            appFormat(appLocalized(QStringLiteral("本次录制累计明确丢弃 %ld 帧")),
                      {totalDroppedFrames})};
}

void RecordingQualityWarningMonitor::consume(const std::optional<FrameRateMeasurement> &measurement,
                                             bool isPaused) {
    if (!measurement) {
        *this = {};
        return;
    }
    if (isPaused) {
        m_previous = measurement;
        m_consecutiveDropWindows = 0;
        return;
    }
    if (!m_previous || measurement->elapsed < m_previous->elapsed ||
        measurement->deliveredFrames < m_previous->deliveredFrames ||
        measurement->writerDroppedFrames < m_previous->writerDroppedFrames) {
        m_previous = measurement;
        m_consecutiveDropWindows = 0;
        return;
    }
    const double recentElapsed = measurement->elapsed - m_previous->elapsed;
    const qint64 recentWritten = measurement->deliveredFrames - m_previous->deliveredFrames;
    const qint64 recentDropped = measurement->writerDroppedFrames - m_previous->writerDroppedFrames;
    m_previous = measurement;
    if (recentDropped <= 0) {
        m_consecutiveDropWindows = 0;
        if (!m_warning)
            return;
        if (++m_healthyWindowsAfterWarning >= 5) {
            m_warning.reset();
            m_healthyWindowsAfterWarning = 0;
        }
        return;
    }
    ++m_consecutiveDropWindows;
    m_healthyWindowsAfterWarning = 0;
    const double ratio =
        double(recentDropped) / double(std::max<qint64>(recentWritten + recentDropped, 1));
    const bool burst = recentDropped >= 3 || (recentDropped >= 2 && ratio >= 0.05);
    if (!m_warning && !burst && m_consecutiveDropWindows < 2)
        return;
    m_warning = RecordingQualityWarning::make(recentWritten, recentDropped, recentElapsed,
                                              measurement->writerDroppedFrames);
}

bool appendRecordingMarker(QVector<RecordingMarker> &markers, double sourceTime) {
    if (!std::isfinite(sourceTime))
        return false;
    if (!markers.isEmpty() && sourceTime - markers.last().sourceTime < 0.3)
        return false;
    qint64 number = 0;
    for (const auto &marker : markers)
        number = std::max(number, marker.number);
    RecordingMarker marker;
    marker.sourceTime = sourceTime;
    marker.number = number + 1;
    markers.append(marker);
    return true;
}
} // namespace dogsc
