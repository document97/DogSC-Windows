// Interactive visual inspector widgets: EditorZoomEnvelopeItem
// (ports EditorZoomEnvelope.swift). Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include <QColor>
#include <QQuickPaintedItem>

namespace dogsc {

class EditorZoomEnvelopeItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(double zoomScale READ zoomScale WRITE setZoomScale NOTIFY changed)
    Q_PROPERTY(double duration READ duration WRITE setDuration NOTIFY changed)
    Q_PROPERTY(double enterDuration READ enterDuration WRITE setEnterDuration NOTIFY changed)
    Q_PROPERTY(double exitDuration READ exitDuration WRITE setExitDuration NOTIFY changed)
    Q_PROPERTY(double startTime READ startTime WRITE setStartTime NOTIFY changed)
    Q_PROPERTY(double playbackTime READ playbackTime WRITE setPlaybackTime NOTIFY changed)
    Q_PROPERTY(QColor accentColor READ accentColor WRITE setAccentColor NOTIFY changed)
    Q_PROPERTY(QColor surfaceColor READ surfaceColor WRITE setSurfaceColor NOTIFY changed)
    Q_PROPERTY(QColor chromeColor READ chromeColor WRITE setChromeColor NOTIFY changed)
    Q_PROPERTY(QColor textColor READ textColor WRITE setTextColor NOTIFY changed)

  public:
    explicit EditorZoomEnvelopeItem(QQuickItem *parent = nullptr);
    void paint(QPainter *painter) override;

    double zoomScale() const { return m_scale; }
    void setZoomScale(double v);
    double duration() const { return m_duration; }
    void setDuration(double v);
    double enterDuration() const { return m_enterDuration; }
    void setEnterDuration(double v);
    double exitDuration() const { return m_exitDuration; }
    void setExitDuration(double v);
    double startTime() const { return m_startTime; }
    void setStartTime(double v);
    double playbackTime() const { return m_playbackTime; }
    void setPlaybackTime(double v);
    QColor accentColor() const { return m_accentColor; }
    void setAccentColor(const QColor &c);
    QColor surfaceColor() const { return m_surfaceColor; }
    void setSurfaceColor(const QColor &c);
    QColor chromeColor() const { return m_chromeColor; }
    void setChromeColor(const QColor &c);
    QColor textColor() const { return m_textColor; }
    void setTextColor(const QColor &c);

    // Log-scale plot mapping helpers (1x..6x)
    Q_INVOKABLE QString hitTestNode(double x, double y) const;
    Q_INVOKABLE double timeForX(double x, double totalDuration) const;
    Q_INVOKABLE double magnificationForY(double y) const;

  signals:
    void changed();

  private:
    QRectF plotRect() const;
    double xForTime(double t, const QRectF &plot, double total) const;
    double yForMag(double m, const QRectF &plot) const;
    double sampleMag(double relT) const;

    double m_scale = 1.6;
    double m_duration = 2.0;
    double m_enterDuration = 0.7;
    double m_exitDuration = 0.7;
    double m_startTime = 0.0;
    double m_playbackTime = 0.0;
    QColor m_accentColor{0xE5, 0x9B, 0x3D};
    QColor m_surfaceColor{0x1E, 0x20, 0x24};
    QColor m_chromeColor{0xFF, 0xFF, 0xFF};
    QColor m_textColor{0x9C, 0xA3, 0xAF};
};

} // namespace dogsc
