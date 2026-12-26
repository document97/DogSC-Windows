// DogSCApp/PointerEventRecorder.swift buffer rules. Copyright (c) 2026 神烦老狗. MIT.
#pragma once
#include "Geometry.h"
#include "Timeline.h"
#include <QMutex>
#include <limits>
namespace dogsc {
class PointerRecordingBuffer {
  public:
    bool start(double hostTime, CompositionRect topLeftFrame, QPointF initialPointer,
               QString asset);
    void updateCaptureFrame(CompositionRect topLeftFrame);
    void receive(double hostTime, QPointF globalPointer, QString kind, QStringList modifiers = {});
    void receiveKeyboardShortcut(double hostTime, const QString &shortcut);
    // Privacy-first: takes NO text or keycode — only records an anonymous typing timestamp.
    void receiveKeyboardTyping(double hostTime);
    void shapeChanged(double hostTime, QPointF globalPointer, QString asset);
    void pause(double hostTime);
    void resume(double hostTime);
    QVector<PointerEvent> stop();
    static std::optional<QPointF> normalized(QPointF point, CompositionRect topLeftFrame);

  private:
    QMutex m_mutex;
    std::optional<double> m_started, m_paused;
    double m_pausedDuration = 0, m_lastMove = -std::numeric_limits<double>::infinity();
    CompositionRect m_frame;
    QString m_asset;
    QVector<PointerEvent> m_records;
    bool m_monotonic = true;
    void append(PointerEvent);
};
} // namespace dogsc
