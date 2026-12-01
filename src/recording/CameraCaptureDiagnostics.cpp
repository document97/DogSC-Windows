#include "CameraCaptureDiagnostics.h"
#include <QJsonArray>
#include <algorithm>
namespace dogsc {
namespace {
constexpr quint32 fourcc(char a, char b, char c, char d) {
    return quint32(quint8(a)) | quint32(quint8(b)) << 8 | quint32(quint8(c)) << 16 |
           quint32(quint8(d)) << 24;
}
QJsonArray array(const QVector<int> &values) {
    QJsonArray result;
    for (int value : values) result.append(value);
    return result;
}
std::optional<int> optionalInt(const QJsonObject &o, const char *key) {
    return o.contains(key) ? std::optional(o[key].toInt()) : std::nullopt;
}
std::optional<QVector<int>> optionalRows(const QJsonObject &o, const char *key) {
    if (!o[key].isArray()) return std::nullopt;
    QVector<int> rows;
    for (const auto &value : o[key].toArray()) rows << value.toInt();
    return rows;
}
} // namespace

// Metadata only: scanning pixels on the capture thread would itself drop frames.
bool CameraFrameLayout::isStructurallyValid() const {
    if (width <= 0 || height <= 0 || bytesPerRow.isEmpty() ||
        std::any_of(bytesPerRow.begin(), bytesPerRow.end(), [](int row) { return row <= 0; }))
        return false;
    switch (pixelFormat) {
    case fourcc('N', 'V', '1', '2'):
        return planeCount == 2 && bytesPerRow.size() == 2 && bytesPerRow[0] >= width &&
               bytesPerRow[1] >= width;
    case fourcc('B', 'G', 'R', 'A'):
        return planeCount == 0 && bytesPerRow[0] >= width * 4;
    default:
        return planeCount == 0 || planeCount == bytesPerRow.size();
    }
}

QJsonObject CameraCaptureDiagnostics::encode() const {
    QJsonObject o{{"receivedFrames", double(receivedFrames)},
                  {"appendedFrames", double(appendedFrames)},
                  {"systemLateDrops", double(systemLateDrops)},
                  {"systemOutOfBufferDrops", double(systemOutOfBufferDrops)},
                  {"systemDiscontinuityDrops", double(systemDiscontinuityDrops)},
                  {"systemUnknownDrops", double(systemUnknownDrops)},
                  {"encoderBackpressureDrops", double(encoderBackpressureDrops)},
                  {"nonMonotonicTimestampDrops", double(nonMonotonicTimestampDrops)},
                  {"invalidSampleDrops", double(invalidSampleDrops)},
                  {"normalizedFrames", double(normalizedFrames)},
                  {"formatChanges", double(formatChanges)},
                  {"elapsed", elapsed},
                  {"maximumFrameInterval", maximumFrameInterval},
                  {"sessionInterruptionCount", double(sessionInterruptionCount)},
                  {"sessionRuntimeErrorCount", double(sessionRuntimeErrorCount)}};
    if (initialWidth) o["initialWidth"] = *initialWidth;
    if (initialHeight) o["initialHeight"] = *initialHeight;
    if (finalWidth) o["finalWidth"] = *finalWidth;
    if (finalHeight) o["finalHeight"] = *finalHeight;
    if (initialPixelFormat) o["initialPixelFormat"] = double(*initialPixelFormat);
    if (finalPixelFormat) o["finalPixelFormat"] = double(*finalPixelFormat);
    if (initialPlaneCount) o["initialPlaneCount"] = *initialPlaneCount;
    if (finalPlaneCount) o["finalPlaneCount"] = *finalPlaneCount;
    if (initialBytesPerRow) o["initialBytesPerRow"] = array(*initialBytesPerRow);
    if (finalBytesPerRow) o["finalBytesPerRow"] = array(*finalBytesPerRow);
    return o;
}

CameraCaptureDiagnostics CameraCaptureDiagnostics::decode(const QJsonObject &o) {
    CameraCaptureDiagnostics d;
    auto count = [&](const char *key) { return qint64(o[key].toDouble()); };
    d.receivedFrames = count("receivedFrames");
    d.appendedFrames = count("appendedFrames");
    d.systemLateDrops = count("systemLateDrops");
    d.systemOutOfBufferDrops = count("systemOutOfBufferDrops");
    d.systemDiscontinuityDrops = count("systemDiscontinuityDrops");
    d.systemUnknownDrops = count("systemUnknownDrops");
    d.encoderBackpressureDrops = count("encoderBackpressureDrops");
    d.nonMonotonicTimestampDrops = count("nonMonotonicTimestampDrops");
    d.invalidSampleDrops = count("invalidSampleDrops");
    d.normalizedFrames = count("normalizedFrames");
    d.formatChanges = count("formatChanges");
    d.initialWidth = optionalInt(o, "initialWidth");
    d.initialHeight = optionalInt(o, "initialHeight");
    d.finalWidth = optionalInt(o, "finalWidth");
    d.finalHeight = optionalInt(o, "finalHeight");
    if (o.contains("initialPixelFormat"))
        d.initialPixelFormat = quint32(o["initialPixelFormat"].toDouble());
    if (o.contains("finalPixelFormat")) d.finalPixelFormat = quint32(o["finalPixelFormat"].toDouble());
    d.initialPlaneCount = optionalInt(o, "initialPlaneCount");
    d.finalPlaneCount = optionalInt(o, "finalPlaneCount");
    d.initialBytesPerRow = optionalRows(o, "initialBytesPerRow");
    d.finalBytesPerRow = optionalRows(o, "finalBytesPerRow");
    d.elapsed = o["elapsed"].toDouble();
    d.maximumFrameInterval = o["maximumFrameInterval"].toDouble();
    d.sessionInterruptionCount = count("sessionInterruptionCount");
    d.sessionRuntimeErrorCount = count("sessionRuntimeErrorCount");
    return d;
}

void CameraCaptureDiagnosticsAccumulator::recordReceived(double hostTime,
                                                         const CameraFrameLayout &layout) {
    if (!std::isfinite(hostTime) || !layout.isStructurallyValid()) return;
    recordEvent(hostTime);
    if (m_lastReceived && hostTime > *m_lastReceived)
        m_value.maximumFrameInterval =
            std::max(m_value.maximumFrameInterval, hostTime - *m_lastReceived);
    m_lastReceived = hostTime;
    ++m_value.receivedFrames;
    auto &v = m_value;
    if (!v.initialWidth || !v.initialHeight) {
        v.initialWidth = layout.width;
        v.initialHeight = layout.height;
        v.initialPixelFormat = layout.pixelFormat;
        v.initialPlaneCount = layout.planeCount;
        v.initialBytesPerRow = layout.bytesPerRow;
    } else if (v.finalWidth != layout.width || v.finalHeight != layout.height ||
               v.finalPixelFormat != layout.pixelFormat || v.finalPlaneCount != layout.planeCount ||
               v.finalBytesPerRow != layout.bytesPerRow) {
        ++v.formatChanges;
    }
    v.finalWidth = layout.width;
    v.finalHeight = layout.height;
    v.finalPixelFormat = layout.pixelFormat;
    v.finalPlaneCount = layout.planeCount;
    v.finalBytesPerRow = layout.bytesPerRow;
}

void CameraCaptureDiagnosticsAccumulator::recordSystemDrop(std::optional<double> hostTime,
                                                           CameraSystemDropReason reason) {
    if (hostTime && std::isfinite(*hostTime)) recordEvent(*hostTime);
    switch (reason) {
    case CameraSystemDropReason::late:
        ++m_value.systemLateDrops;
        break;
    case CameraSystemDropReason::outOfBuffers:
        ++m_value.systemOutOfBufferDrops;
        break;
    case CameraSystemDropReason::discontinuity:
        ++m_value.systemDiscontinuityDrops;
        break;
    case CameraSystemDropReason::unknown:
        ++m_value.systemUnknownDrops;
        break;
    }
}

void CameraCaptureDiagnosticsAccumulator::beginNewIntervalRun() {
    finishCurrentIntervalRun();
    m_lastReceived.reset();
}

std::optional<CameraCaptureDiagnostics> CameraCaptureDiagnosticsAccumulator::snapshot() const {
    const auto &v = m_value;
    if (v.receivedFrames == 0 && v.appendedFrames == 0 && v.systemDroppedFrames() == 0 &&
        v.applicationDroppedFrames() == 0 && v.sessionInterruptionCount == 0 &&
        v.sessionRuntimeErrorCount == 0)
        return std::nullopt;
    CameraCaptureDiagnostics result = v;
    const double currentRun = m_runFirst && m_runLast ? std::max(*m_runLast - *m_runFirst, 0.0) : 0;
    result.elapsed = m_accumulatedElapsed + currentRun;
    return result;
}

void CameraCaptureDiagnosticsAccumulator::recordEvent(double hostTime) {
    if (!m_runFirst) m_runFirst = hostTime;
    m_runLast = std::max(m_runLast.value_or(hostTime), hostTime);
}

void CameraCaptureDiagnosticsAccumulator::finishCurrentIntervalRun() {
    if (m_runFirst && m_runLast) m_accumulatedElapsed += std::max(*m_runLast - *m_runFirst, 0.0);
    m_runFirst.reset();
    m_runLast.reset();
}

void CameraCaptureDiagnosticsRecorder::beginRecording() {
    QMutexLocker lock(&m_mutex);
    m_current.emplace();
    m_lastCompleted.reset();
}

void CameraCaptureDiagnosticsRecorder::finishRecording() {
    QMutexLocker lock(&m_mutex);
    if (m_current)
        if (const auto completed = m_current->snapshot()) m_lastCompleted = completed;
    m_current.reset();
}

std::optional<CameraCaptureDiagnostics> CameraCaptureDiagnosticsRecorder::snapshot() const {
    QMutexLocker lock(&m_mutex);
    if (m_current)
        if (auto current = m_current->snapshot()) return current;
    return m_lastCompleted;
}
} // namespace dogsc
