#include "CameraPreviewController.h"
#include <QPainter>
#include <QPainterPath>
namespace dogsc {

CameraPreviewController::CameraPreviewController(Dependencies dependencies, QObject *parent)
    : QObject(parent), m_dependencies(std::move(dependencies)) {
    if (!m_dependencies.start || !m_dependencies.stop) {
        m_reader = std::make_unique<WindowsCameraPreview>();
        m_dependencies.start = [this](const Request &request, WindowsCameraPreview::Callbacks callbacks) {
            m_reader->start(request.deviceId, request.resolution, std::move(callbacks));
        };
        m_dependencies.stop = [this] { m_reader->stop(); };
    }
    m_disconnectTimer.setSingleShot(true);
    m_disconnectTimer.setInterval(1200);
    connect(&m_disconnectTimer, &QTimer::timeout, this, [this] {
        if (m_state == QLatin1String("disconnected"))
            setState(QStringLiteral("hidden"));
    });
}

CameraPreviewController::~CameraPreviewController() {
    m_dependencies.stop();
}

QImage CameraPreviewController::frame() const {
    QMutexLocker lock(&m_frameMutex);
    return m_frame;
}

CameraBeautySettings CameraPreviewController::beauty() const {
    QMutexLocker lock(&m_frameMutex);
    return m_beauty;
}

void CameraPreviewController::setBeauty(const CameraBeautySettings &beauty) {
    const auto normalized = beauty.clamped();
    QImage rawCopy;
    {
        QMutexLocker lock(&m_frameMutex);
        if (m_beauty == normalized)
            return;
        m_beauty = normalized;
        rawCopy = m_rawFrame;
    }
    if (!rawCopy.isNull()) {
        QVector<CameraBeautyFaceRegion> regions;
        if (normalized.isEnabled()) {
            if (!m_faceTracker)
                m_faceTracker = std::make_unique<WindowsFaceRegionTracker>();
            if (!m_beautyClock.isValid())
                m_beautyClock.start();
            const double nowSeconds = double(m_beautyClock.elapsed()) * 0.001;
            m_faceTracker->submitFrame(rawCopy, nowSeconds);
            regions = m_faceTracker->regionsAt(nowSeconds);
        }
        const QImage processed =
            normalized.isEnabled() ? applyCameraBeauty(rawCopy, normalized, regions) : rawCopy;
        {
            QMutexLocker lock(&m_frameMutex);
            m_frame = processed;
        }
        emit frameChanged();
    }
}

void CameraPreviewController::setState(const QString &state) {
    if (m_state == state)
        return;
    m_state = state;
    if (state == QLatin1String("hidden")) {
        QMutexLocker lock(&m_frameMutex);
        m_rawFrame = {};
        m_frame = {};
        if (m_faceTracker)
            m_faceTracker->reset();
    }
    emit changed();
}

void CameraPreviewController::stopReader() {
    {
        QMutexLocker lock(&m_frameMutex);
        ++m_generation;
        m_pending = {};
        if (m_faceTracker)
            m_faceTracker->reset();
    }
    m_dependencies.stop();
}

void CameraPreviewController::setRequest(const std::optional<Request> &request) {
    if (m_recording || m_request == request)
        return;
    m_request = request;
    m_disconnectTimer.stop();
    stopReader();
    if (!request) {
        setState(QStringLiteral("hidden"));
        return;
    }
    m_deviceName = request->deviceName;
    m_sourceSize = {};
    setState(QStringLiteral("connecting"));
    emit changed();
    quint64 generation;
    {
        QMutexLocker lock(&m_frameMutex);
        m_frame = {};
        generation = m_generation;
    }
    QPointer<CameraPreviewController> self(this);
    WindowsCameraPreview::Callbacks callbacks;
    callbacks.format = [self, generation](QSize size, double frameRate) {
        QMetaObject::invokeMethod(
            self, [self, generation, size, frameRate] {
                if (!self || self->m_generation != generation)
                    return;
                self->m_sourceSize = size;
                emit self->formatChanged(size, frameRate);
                emit self->changed();
            },
            Qt::QueuedConnection);
    };
    callbacks.frame = [this, generation](const QImage &frame, QSize source) {
        QMutexLocker lock(&m_frameMutex);
        if (m_generation != generation)
            return;
        m_pending = frame;
        m_pendingSource = source;
        m_pendingGeneration = generation;
        if (!m_presentQueued) {
            m_presentQueued = true;
            QMetaObject::invokeMethod(this, [this, generation] { present(generation); }, Qt::QueuedConnection);
        }
    };
    callbacks.failed = [self, generation](const QString &) {
        QMetaObject::invokeMethod(
            self, [self, generation] {
                if (self && self->m_generation == generation)
                    self->showDisconnected();
            },
            Qt::QueuedConnection);
    };
    m_dependencies.start(*request, std::move(callbacks));
}

void CameraPreviewController::beginRecording(const QString &deviceName) {
    m_disconnectTimer.stop();
    stopReader();
    m_request.reset();
    m_deviceName = deviceName;
    {
        QMutexLocker lock(&m_frameMutex);
        m_recording = true;
    }
    if (m_state != QLatin1String("live"))
        setState(QStringLiteral("connecting"));
    emit changed();
}

void CameraPreviewController::endRecording() {
    if (!m_recording)
        return;
    {
        QMutexLocker lock(&m_frameMutex);
        m_recording = false;
        ++m_generation;
        m_pending = {};
    }
    m_request.reset();
    setState(QStringLiteral("hidden"));
}

void CameraPreviewController::deliver(const QImage &frame, QSize source) {
    QMutexLocker lock(&m_frameMutex);
    if (!m_recording)
        return;
    m_pending = frame;
    m_pendingSource = source;
    m_pendingGeneration = m_generation;
    if (!m_presentQueued) {
        m_presentQueued = true;
        const quint64 generation = m_generation;
        QMetaObject::invokeMethod(this, [this, generation] { present(generation); }, Qt::QueuedConnection);
    }
}

void CameraPreviewController::present(quint64) {
    QSize source;
    QImage nextRaw;
    CameraBeautySettings beauty;
    {
        QMutexLocker lock(&m_frameMutex);
        m_presentQueued = false;
        if (m_pending.isNull() || m_pendingGeneration != m_generation)
            return;
        nextRaw = std::exchange(m_pending, QImage());
        m_rawFrame = nextRaw;
        beauty = m_beauty;
        source = m_pendingSource;
    }
    QVector<CameraBeautyFaceRegion> regions;
    if (beauty.isEnabled()) {
        if (!m_faceTracker)
            m_faceTracker = std::make_unique<WindowsFaceRegionTracker>();
        if (!m_beautyClock.isValid())
            m_beautyClock.start();
        const double nowSeconds = double(m_beautyClock.elapsed()) * 0.001;
        m_faceTracker->submitFrame(nextRaw, nowSeconds);
        regions = m_faceTracker->regionsAt(nowSeconds);
    }
    const QImage processed =
        beauty.isEnabled() ? applyCameraBeauty(nextRaw, beauty, regions) : nextRaw;
    {
        QMutexLocker lock(&m_frameMutex);
        m_frame = processed;
    }
    if (source != m_sourceSize) {
        m_sourceSize = source;
        emit changed();
    }
    setState(QStringLiteral("live"));
    emit frameChanged();
}

void CameraPreviewController::showDisconnected() {
    stopReader();
    setState(QStringLiteral("disconnected"));
    m_disconnectTimer.start();
}

CameraPreviewImage::CameraPreviewImage(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
}

void CameraPreviewImage::setController(CameraPreviewController *controller) {
    if (m_controller == controller)
        return;
    if (m_controller)
        disconnect(m_controller, nullptr, this, nullptr);
    m_controller = controller;
    if (controller)
        connect(controller, &CameraPreviewController::frameChanged, this, [this] { update(); });
    emit changed();
    update();
}

void CameraPreviewImage::setMirrored(bool mirrored) {
    if (m_mirrored == mirrored)
        return;
    m_mirrored = mirrored;
    emit changed();
    update();
}

void CameraPreviewImage::setRadius(qreal radius) {
    if (qFuzzyCompare(m_radius, radius))
        return;
    m_radius = radius;
    emit changed();
    update();
}

void CameraPreviewImage::setContain(bool contain) {
    if (m_contain == contain)
        return;
    m_contain = contain;
    emit changed();
    update();
}

double CameraPreviewImage::correctionScale(QSize source) {
    if (source.width() <= 0 || source.height() <= source.width())
        return 1;
    return double(source.height()) / source.width() * 1.04;
}

QRectF CameraPreviewImage::fillRect(QSizeF image, QSizeF bounds, QSize source) {
    if (image.isEmpty() || bounds.isEmpty())
        return {};
    const double scale = std::max(bounds.width() / image.width(), bounds.height() / image.height()) *
                         correctionScale(source) * 1.1;
    const QSizeF size = image * scale;
    return QRectF(QPointF((bounds.width() - size.width()) / 2, (bounds.height() - size.height()) / 2), size);
}

QRectF CameraPreviewImage::fitRect(QSizeF image, QSizeF bounds) {
    if (image.isEmpty() || bounds.isEmpty())
        return {};
    const double scale = std::min(bounds.width() / image.width(), bounds.height() / image.height());
    const QSizeF size = image * scale;
    return QRectF(QPointF((bounds.width() - size.width()) / 2, (bounds.height() - size.height()) / 2), size);
}

void CameraPreviewImage::paint(QPainter *painter) {
    // Opaque inside the aperture: where the picture does not reach, the
    // bubble is still a whole shape.
    QPainterPath aperture;
    aperture.addRoundedRect(QRectF(0, 0, width(), height()), m_radius, m_radius);
    painter->setRenderHint(QPainter::Antialiasing);
    painter->fillPath(aperture, Qt::black);
    const QImage image = m_controller ? m_controller->frame() : QImage();
    if (image.isNull())
        return;
    painter->setClipPath(aperture);
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    if (m_mirrored) {
        painter->translate(width(), 0);
        painter->scale(-1, 1);
    }
    const QRectF dest = m_contain ? fitRect(image.size(), size())
                                  : fillRect(image.size(), size(), m_controller->sourceSize());
    painter->drawImage(dest, image);
}
} // namespace dogsc
