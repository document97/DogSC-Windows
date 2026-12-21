// The Qt Quick host of SharedPreviewSurface: the CAMetalLayer-backed NSView of
// DogSCApp/SharedRenderedPreviewSurface.swift becomes a QQuickRhiItem that
// composes with the shared Direct3D 11 renderer on Qt Quick's own device, and
// the Core Animation cursor layers become one scene-graph overlay item.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "SharedPreviewSurface.h"
#include <QElapsedTimer>
#include <QQuickRhiItem>
#include <QTimer>
#include <mutex>
namespace dogsc {
class PreviewCursorOverlayItem : public QQuickItem {
    Q_OBJECT
  public:
    explicit PreviewCursorOverlayItem(QQuickItem *parent = nullptr);
    void setOverlay(const PreviewCursorOverlay &);
    const PreviewCursorOverlay &overlay() const {
        return m_overlay;
    }

  protected:
    QSGNode *updatePaintNode(QSGNode *, UpdatePaintNodeData *) override;

  private:
    PreviewCursorOverlay m_overlay;
    bool m_dirty = false;
    std::array<qint64, 5> m_textureKeys{};
};

// Render-thread completions travel through this channel; the item closes it
// before it is destroyed, so a late render never touches a dead surface.
struct PreviewSurfaceChannel {
    std::mutex mutex;
    QObject *receiver = nullptr; // lives on the GUI thread
    SharedPreviewSurface *surface = nullptr;
    void post(std::function<void(SharedPreviewSurface &)> work);
};

class PreviewSurfaceItem : public QQuickRhiItem, public SharedPreviewRenderBackend {
    Q_OBJECT
  public:
    explicit PreviewSurfaceItem(QQuickItem *parent = nullptr);
    ~PreviewSurfaceItem() override;
    SharedPreviewSurface &surface() {
        return *m_surface;
    }
    PreviewCursorOverlayItem &cursorOverlay() {
        return *m_overlay;
    }
    // The editor follows the original and sleeps while the application is
    // inactive; an embedding that must keep presenting can opt out.
    void setSuspendsWhenApplicationInactive(bool suspends);
    // Re-publish the host window's current visibility/active state (needed
    // after surface().invalidate() when switching/importing a project in an
    // already-visible editor window).
    void refreshWindowState(bool explicitForeground = false);
    // Statistics for diagnostics and tests.
    quint64 presentedFrameCount() const {
        return m_presentedFrames.load();
    }

    // SharedPreviewRenderBackend.
    bool isReady() const override;
    void setSurfaceVisible(bool) override;
    void setDrawablePixelSize(QSize) override;
    void submit(std::shared_ptr<const PreviewRenderJob>) override;
    void updateCursorOverlay(const PreviewCursorOverlay &) override;
    void retire(quint64 generation) override;
    void reinstall() override;
    void clearCaches() override;
    void startDisplayLink(bool running) override;

  protected:
    QQuickRhiItemRenderer *createRenderer() override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void itemChange(ItemChange, const ItemChangeData &) override;
    void releaseResources() override;

  private:
    friend class PreviewSurfaceRenderer;
    QObject m_receiver;
    std::shared_ptr<PreviewSurfaceChannel> m_channel;
    std::unique_ptr<SharedPreviewSurface> m_surface;
    PreviewCursorOverlayItem *m_overlay = nullptr;
    // Consumed by the renderer's synchronize (GUI thread blocked).
    QVector<std::shared_ptr<const PreviewRenderJob>> m_pendingJobs;
    bool m_hidden = true;
    std::optional<quint64> m_pendingRetirement;
    bool m_pendingReinstall = false, m_pendingClearCaches = false;
    std::atomic_bool m_deviceIsD3D11{true};
    std::atomic<quint64> m_presentedFrames{0};
    bool m_displayLinkRunning = false;
    bool m_suspendsWhenInactive = true;
    QElapsedTimer m_lastTick;
    QTimer m_throttleTimer;
    QMetaObject::Connection m_animatingConnection, m_visibilityConnection, m_stateConnection;
    void attachWindow(QQuickWindow *);
    void publishWindowState(bool explicitForeground = false);
    void displayLinkFired();
};
} // namespace dogsc
