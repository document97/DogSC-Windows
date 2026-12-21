// High-performance QQuickPaintedItem surfaces for the multi-track timeline:
// ruler with 1/2/5 scale layers & recording markers, merged PCM waveform
// envelope, filmstrip thumbnail strip, and interactive overview map.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "EditorTimelineController.h"
#include <QColor>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QVariantList>
namespace dogsc {

class TimelineRulerItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(double duration READ duration WRITE setDuration NOTIFY changed)
    Q_PROPERTY(double visibleStart READ visibleStart WRITE setVisibleStart NOTIFY changed)
    Q_PROPERTY(double visibleEnd READ visibleEnd WRITE setVisibleEnd NOTIFY changed)
    Q_PROPERTY(QColor tickColor READ tickColor WRITE setTickColor NOTIFY changed)
    Q_PROPERTY(QColor textColor READ textColor WRITE setTextColor NOTIFY changed)
    Q_PROPERTY(QVariantList markers READ markers WRITE setMarkers NOTIFY changed)
  public:
    explicit TimelineRulerItem(QQuickItem *parent = nullptr);
    double duration() const { return m_duration; }
    void setDuration(double v);
    double visibleStart() const { return m_visibleStart; }
    void setVisibleStart(double v);
    double visibleEnd() const { return m_visibleEnd; }
    void setVisibleEnd(double v);
    QColor tickColor() const { return m_tickColor; }
    void setTickColor(const QColor &c);
    QColor textColor() const { return m_textColor; }
    void setTextColor(const QColor &c);
    QVariantList markers() const { return m_markers; }
    void setMarkers(const QVariantList &m);
    void paint(QPainter *) override;
  signals:
    void changed();

  private:
    double m_duration = 0.0, m_visibleStart = 0.0, m_visibleEnd = 1000.0;
    QColor m_tickColor = QColor(255, 255, 255, 64);
    QColor m_textColor = QColor(255, 255, 255, 140);
    QVariantList m_markers;
};

class TimelineWaveformItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QObject *controller READ controller WRITE setController NOTIFY changed)
    Q_PROPERTY(double outputStart READ outputStart WRITE setOutputStart NOTIFY changed)
    Q_PROPERTY(double outputDuration READ outputDuration WRITE setOutputDuration NOTIFY changed)
    Q_PROPERTY(double expansion READ expansion WRITE setExpansion NOTIFY changed)
    Q_PROPERTY(QColor waveColor READ waveColor WRITE setWaveColor NOTIFY changed)
    Q_PROPERTY(int revision READ revision WRITE setRevision NOTIFY changed)
  public:
    explicit TimelineWaveformItem(QQuickItem *parent = nullptr);
    QObject *controller() const { return m_controller; }
    void setController(QObject *c);
    double outputStart() const { return m_outputStart; }
    void setOutputStart(double v);
    double outputDuration() const { return m_outputDuration; }
    void setOutputDuration(double v);
    double expansion() const { return m_expansion; }
    void setExpansion(double v);
    QColor waveColor() const { return m_waveColor; }
    void setWaveColor(const QColor &c);
    int revision() const { return m_revision; }
    void setRevision(int r);
    void paint(QPainter *) override;
  signals:
    void changed();

  private:
    QPointer<EditorTimelineController> m_controller;
    double m_outputStart = 0.0, m_outputDuration = 0.0, m_expansion = 0.0;
    QColor m_waveColor = QColor(255, 255, 255, 102);
    int m_revision = 0;
    QVector<double> m_fallbackSamples;
};

class TimelineFilmstripItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QObject *controller READ controller WRITE setController NOTIFY changed)
    Q_PROPERTY(double sourceStart READ sourceStart WRITE setSourceStart NOTIFY changed)
    Q_PROPERTY(double sourceDuration READ sourceDuration WRITE setSourceDuration NOTIFY changed)
    Q_PROPERTY(double visibleLower READ visibleLower WRITE setVisibleLower NOTIFY changed)
    Q_PROPERTY(double visibleUpper READ visibleUpper WRITE setVisibleUpper NOTIFY changed)
    Q_PROPERTY(int revision READ revision WRITE setRevision NOTIFY changed)
  public:
    explicit TimelineFilmstripItem(QQuickItem *parent = nullptr);
    QObject *controller() const { return m_controller; }
    void setController(QObject *c);
    double sourceStart() const { return m_sourceStart; }
    void setSourceStart(double v);
    double sourceDuration() const { return m_sourceDuration; }
    void setSourceDuration(double v);
    double visibleLower() const { return m_visibleLower; }
    void setVisibleLower(double v);
    double visibleUpper() const { return m_visibleUpper; }
    void setVisibleUpper(double v);
    int revision() const { return m_revision; }
    void setRevision(int r);
    void paint(QPainter *) override;
  signals:
    void changed();

  private:
    void scheduleDecode();
    QPointer<EditorTimelineController> m_controller;
    double m_sourceStart = 0.0, m_sourceDuration = 0.0;
    double m_visibleLower = 0.0, m_visibleUpper = 1000.0;
    int m_revision = 0;
    QHash<qint64, QImage> m_fallbackFrames;
};

class TimelineOverviewItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(double duration READ duration WRITE setDuration NOTIFY changed)
    Q_PROPERTY(double outputTime READ outputTime WRITE setOutputTime NOTIFY changed)
    Q_PROPERTY(double viewportStart READ viewportStart WRITE setViewportStart NOTIFY changed)
    Q_PROPERTY(double viewportWidth READ viewportWidth WRITE setViewportWidth NOTIFY changed)
    Q_PROPERTY(QVariantList markers READ markers WRITE setMarkers NOTIFY changed)
    Q_PROPERTY(QColor trackColor READ trackColor WRITE setTrackColor NOTIFY changed)
    Q_PROPERTY(QColor viewportFill READ viewportFill WRITE setViewportFill NOTIFY changed)
    Q_PROPERTY(QColor viewportBorder READ viewportBorder WRITE setViewportBorder NOTIFY changed)
    Q_PROPERTY(QColor playheadColor READ playheadColor WRITE setPlayheadColor NOTIFY changed)
  public:
    explicit TimelineOverviewItem(QQuickItem *parent = nullptr);
    double duration() const { return m_duration; }
    void setDuration(double v);
    double outputTime() const { return m_outputTime; }
    void setOutputTime(double v);
    double viewportStart() const { return m_viewportStart; }
    void setViewportStart(double v);
    double viewportWidth() const { return m_viewportWidth; }
    void setViewportWidth(double v);
    QVariantList markers() const { return m_markers; }
    void setMarkers(const QVariantList &m);
    QColor trackColor() const { return m_trackColor; }
    void setTrackColor(const QColor &c);
    QColor viewportFill() const { return m_viewportFill; }
    void setViewportFill(const QColor &c);
    QColor viewportBorder() const { return m_viewportBorder; }
    void setViewportBorder(const QColor &c);
    QColor playheadColor() const { return m_playheadColor; }
    void setPlayheadColor(const QColor &c);
    void paint(QPainter *) override;
  signals:
    void changed();

  private:
    double m_duration = 0.0, m_outputTime = 0.0;
    double m_viewportStart = 0.0, m_viewportWidth = 1.0;
    QVariantList m_markers;
    QColor m_trackColor = QColor(255, 255, 255, 16);
    QColor m_viewportFill = QColor(255, 255, 255, 36);
    QColor m_viewportBorder = QColor(255, 255, 255, 130);
    QColor m_playheadColor = QColor(255, 69, 59);
};

} // namespace dogsc
