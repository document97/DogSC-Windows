#pragma once
#include "platform/windows/CaptureCatalog.h"
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QTimer>
#include <functional>
#include <optional>
namespace dogsc {

// The window picker: hovering frames the front-most window under the
// pointer, a click locks it, and the locked window can start the take. Once
// recording, the same frame becomes a click-through guide that follows the
// window. All geometry is in Qt logical coordinates.
class CaptureWindowSelector : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(bool recordingHighlight READ recordingHighlight NOTIFY changed)
    Q_PROPERTY(bool locked READ locked NOTIFY changed)
    Q_PROPERTY(bool hasTarget READ hasTarget NOTIFY changed)
    Q_PROPERTY(QRectF target READ target NOTIFY changed)
    Q_PROPERTY(bool controlsVisible READ controlsVisible NOTIFY changed)
    Q_PROPERTY(QString appName READ appName NOTIFY changed)
    Q_PROPERTY(QString detail READ detail NOTIFY changed)
    Q_PROPERTY(QString appIdentifier READ appIdentifier NOTIFY changed)
  public:
    struct Dependencies {
        std::function<QVector<CaptureWindowInfo>()> catalog;
        std::function<std::optional<quint32>(const QPointF &)> frontmostAt;
        std::function<std::optional<QRectF>(quint32)> geometry;
        std::function<QPointF()> pointer;
        int pollMs = 75;
        // A recording guide does not need hover precision.
        int recordingPollMs = 250;
    };
    static Dependencies liveDependencies();
    explicit CaptureWindowSelector(Dependencies = liveDependencies(), QObject *parent = nullptr);

    using Selection = std::function<void(const CaptureWindowInfo &, quint64 token)>;
    Selection onSelect, onStart;
    std::function<void(quint64 token)> onUnlock, onCancel;

    void start(quint64 token);
    void stop();
    // Turns the frame on `windowId` into the recording guide; stops when the
    // window cannot be found.
    void lockForRecording(quint32 windowId);
    // One polling step; the timer calls it, tests call it directly.
    void tick();

    Q_INVOKABLE void click(const QPointF &point);
    Q_INVOKABLE void startSelected();
    Q_INVOKABLE void cancel();
    // Whether the overlay on this screen carries the card (most of the target).
    Q_INVOKABLE bool carriesControls(const QRectF &screenGeometry) const;

    bool active() const {
        return m_token.has_value();
    }
    bool recordingHighlight() const {
        return m_recordingHighlight;
    }
    bool locked() const {
        return m_selectedId.has_value();
    }
    bool hasTarget() const {
        return m_target.has_value();
    }
    QRectF target() const {
        return m_target.value_or(QRectF());
    }
    bool controlsVisible() const;
    QString appName() const;
    QString detail() const;
    QString appIdentifier() const;
    std::optional<quint32> hoveredId() const {
        return m_hovered ? std::optional(m_hovered->id) : std::nullopt;
    }

  signals:
    void changed();

  private:
    std::optional<CaptureWindowInfo> catalogWindow(quint32 id) const;
    void refreshHover(bool force);
    void unlockMissingSelection();
    void present(const std::optional<CaptureWindowInfo> &, const std::optional<QRectF> &, bool force = false);
    Dependencies m_dependencies;
    QTimer m_timer;
    std::optional<quint64> m_token;
    QVector<CaptureWindowInfo> m_windows;
    std::optional<CaptureWindowInfo> m_hovered;
    std::optional<quint32> m_selectedId;
    std::optional<QRectF> m_target;
    bool m_recordingHighlight = false;
    int m_refreshCounter = 0;
};
} // namespace dogsc
