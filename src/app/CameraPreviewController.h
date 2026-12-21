#pragma once
#include "core/CameraBeauty.h"
#include "platform/windows/WindowsCameraPreview.h"
#include "platform/windows/WindowsFaceRegionTracker.h"
#include <QElapsedTimer>
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QQuickPaintedItem>
#include <QPointer>
#include <QTimer>
namespace dogsc {

// The live camera bubble's state. During setup it reads the camera itself;
// during a take the recorder owns the device and hands frames over. Frames
// may arrive on any thread; only the newest one is kept.
class CameraPreviewController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY changed)
    Q_PROPERTY(QSize sourceSize READ sourceSize NOTIFY changed)
  public:
    struct Request {
        bool operator==(const Request &) const = default;
        QString deviceId, deviceName;
        std::optional<CameraCaptureResolution> resolution;
    };
    struct Dependencies {
        std::function<void(const Request &, WindowsCameraPreview::Callbacks)> start;
        std::function<void()> stop;
    };
    // Without dependencies the camera is read through WindowsCameraPreview.
    explicit CameraPreviewController(Dependencies = {}, QObject *parent = nullptr);
    ~CameraPreviewController() override;
    // "hidden", "connecting", "live" or "disconnected".
    QString state() const {
        return m_state;
    }
    QString deviceName() const {
        return m_deviceName;
    }
    QSize sourceSize() const {
        return m_sourceSize;
    }
    QImage frame() const;
    CameraBeautySettings beauty() const;
    void setBeauty(const CameraBeautySettings &);

    // Setup: preview this camera, or nothing.
    void setRequest(const std::optional<Request> &);
    // A take: the device is released here, before the recorder opens it,
    // and frames come from deliver() until endRecording().
    void beginRecording(const QString &deviceName);
    void endRecording();
    bool recording() const {
        return m_recording;
    }
    // Any thread.
    void deliver(const QImage &frame, QSize source);
    // The device stopped delivering: say so for 1.2 s, then hide.
    void showDisconnected();
  signals:
    void changed();
    void frameChanged();
    void formatChanged(QSize size, double frameRate);

  private:
    void setState(const QString &);
    void stopReader();
    void present(quint64 generation);
    Dependencies m_dependencies;
    std::unique_ptr<WindowsCameraPreview> m_reader;
    std::optional<Request> m_request;
    bool m_recording = false;
    QString m_state = QStringLiteral("hidden"), m_deviceName;
    QSize m_sourceSize;
    QTimer m_disconnectTimer;
    mutable QMutex m_frameMutex;
    QImage m_rawFrame, m_frame, m_pending;
    CameraBeautySettings m_beauty;
    std::unique_ptr<WindowsFaceRegionTracker> m_faceTracker;
    QElapsedTimer m_beautyClock;
    QSize m_pendingSource;
    quint64 m_generation = 0, m_pendingGeneration = 0;
    bool m_presentQueued = false;
};

// Paints the controller's newest frame filling the item, mirrored on request.
// The picture overscans by 10 % so a camera that delivers slightly short of
// its buffer never leaves flat empty edges in a round bubble.
class CameraPreviewImage : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(dogsc::CameraPreviewController *controller READ controller WRITE setController NOTIFY changed)
    Q_PROPERTY(bool mirrored READ mirrored WRITE setMirrored NOTIFY changed)
    // The aperture's corner radius; half the side makes a circle.
    Q_PROPERTY(qreal radius READ radius WRITE setRadius NOTIFY changed)
    // False (default): aspect-fill with overscan for floating bubble.
    // True: aspect-fit showing full camera frame (used by Camera Studio).
    Q_PROPERTY(bool contain READ contain WRITE setContain NOTIFY changed)
  public:
    explicit CameraPreviewImage(QQuickItem *parent = nullptr);
    CameraPreviewController *controller() const {
        return m_controller;
    }
    void setController(CameraPreviewController *);
    bool mirrored() const {
        return m_mirrored;
    }
    void setMirrored(bool);
    qreal radius() const {
        return m_radius;
    }
    void setRadius(qreal);
    bool contain() const {
        return m_contain;
    }
    void setContain(bool);
    void paint(QPainter *) override;
    // Some cameras put a landscape picture inside a portrait buffer; the
    // centre band is scaled up so its bars are not shown.
    static double correctionScale(QSize source);
    static QRectF fillRect(QSizeF image, QSizeF bounds, QSize source);
    static QRectF fitRect(QSizeF image, QSizeF bounds);
  signals:
    void changed();

  private:
    QPointer<CameraPreviewController> m_controller;
    bool m_mirrored = true;
    qreal m_radius = 0;
    bool m_contain = false;
};
} // namespace dogsc
