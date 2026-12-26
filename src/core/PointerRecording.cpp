#include "PointerRecording.h"
#include <algorithm>
#include <cmath>
namespace dogsc {
std::optional<QPointF> PointerRecordingBuffer::normalized(QPointF point, CompositionRect frame) {
    if (!std::isfinite(frame.x) || !std::isfinite(frame.y) || !std::isfinite(frame.width) ||
        !std::isfinite(frame.height) || frame.width <= 0 || frame.height <= 0 ||
        !std::isfinite(point.x()) || !std::isfinite(point.y()))
        return std::nullopt;
    return QPointF(std::clamp((point.x() - frame.x) / frame.width, 0.0, 1.0),
                   std::clamp((point.y() - frame.y) / frame.height, 0.0, 1.0));
}
bool PointerRecordingBuffer::start(double time, CompositionRect frame, QPointF initial,
                                   QString asset) {
    QMutexLocker lock(&m_mutex);
    m_records.clear();
    m_started.reset();
    m_paused.reset();
    m_pausedDuration = 0;
    m_lastMove = -std::numeric_limits<double>::infinity();
    m_monotonic = true;
    m_asset = std::move(asset);
    const auto point = normalized(initial, frame);
    if (!std::isfinite(time) || !point)
        return false;
    m_frame = frame;
    m_started = time;
    append({0, *point, "move", m_asset, {}});
    return true;
}
void PointerRecordingBuffer::append(PointerEvent event) {
    if (!m_records.isEmpty() && event.time < m_records.back().time)
        m_monotonic = false;
    m_records.push_back(std::move(event));
}
void PointerRecordingBuffer::updateCaptureFrame(CompositionRect frame) {
    if (!normalized({frame.x, frame.y}, frame))
        return;
    QMutexLocker lock(&m_mutex);
    m_frame = frame;
}
void PointerRecordingBuffer::receive(double timestamp, QPointF point, QString kind,
                                     QStringList modifiers) {
    QMutexLocker lock(&m_mutex);
    if (!m_started || m_paused)
        return;
    const double time = timestamp - *m_started - m_pausedDuration;
    if (!std::isfinite(time) || time < 0)
        return;
    if (kind == "move") {
        if (time - m_lastMove < 1.0 / 240)
            return;
        m_lastMove = time;
    } else if (kind != "leftClick" && kind != "rightClick")
        return;
    const auto location = normalized(point, m_frame);
    if (!location)
        return;
    append({time, *location, std::move(kind), m_asset, std::move(modifiers)});
}
void PointerRecordingBuffer::receiveKeyboardShortcut(double timestamp, const QString &shortcut) {
    const QString label = shortcut.trimmed();
    if (label.isEmpty())
        return;
    QMutexLocker lock(&m_mutex);
    if (!m_started || m_paused)
        return;
    const double time = timestamp - *m_started - m_pausedDuration;
    if (!std::isfinite(time) || time < 0)
        return;
    const QPointF loc = m_records.isEmpty() ? QPointF(0.5, 0.5) : m_records.back().location;
    PointerEvent ev;
    ev.time = time;
    ev.location = loc;
    ev.kind = QStringLiteral("key_shortcut");
    ev.keyboardShortcut = label;
    append(std::move(ev));
}
void PointerRecordingBuffer::receiveKeyboardTyping(double timestamp) {
    QMutexLocker lock(&m_mutex);
    if (!m_started || m_paused)
        return;
    const double time = timestamp - *m_started - m_pausedDuration;
    if (!std::isfinite(time) || time < 0)
        return;
    const QPointF loc = m_records.isEmpty() ? QPointF(0.5, 0.5) : m_records.back().location;
    PointerEvent ev;
    ev.time = time;
    ev.location = loc;
    ev.kind = QStringLiteral("key_typing");
    append(std::move(ev));
}
void PointerRecordingBuffer::shapeChanged(double timestamp, QPointF point, QString asset) {
    QMutexLocker lock(&m_mutex);
    if (!m_started || m_paused || asset == m_asset)
        return;
    const double time = timestamp - *m_started - m_pausedDuration;
    const auto normalizedPoint = normalized(point, m_frame);
    if (!std::isfinite(time) || time < 0 || !normalizedPoint)
        return;
    m_asset = std::move(asset);
    append({time, *normalizedPoint, "move", m_asset, {}});
}
void PointerRecordingBuffer::pause(double time) {
    QMutexLocker lock(&m_mutex);
    if (m_started && !m_paused && std::isfinite(time))
        m_paused = time;
}
void PointerRecordingBuffer::resume(double time) {
    QMutexLocker lock(&m_mutex);
    if (m_paused && std::isfinite(time)) {
        m_pausedDuration += std::max(time - *m_paused, 0.0);
        m_paused.reset();
    }
}
QVector<PointerEvent> PointerRecordingBuffer::stop() {
    QMutexLocker lock(&m_mutex);
    m_started.reset();
    m_paused.reset();
    m_asset.clear();
    if (!m_monotonic)
        std::stable_sort(m_records.begin(), m_records.end(),
                         [](const auto &a, const auto &b) { return a.time < b.time; });
    auto records = std::move(m_records);
    m_records = {};
    m_monotonic = true;
    return records;
}
} // namespace dogsc
