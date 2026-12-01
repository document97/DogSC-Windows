#pragma once
#include "RecorderControl.h"
#include <QObject>
#include <QTimer>
namespace dogsc {
// Owns device connection observation and the refresh burst after a change;
// the recorder model applies each refreshed catalog. Cameras and microphones
// can announce themselves before every endpoint is queryable, hence the burst.
class CaptureDeviceLifecycle : public QObject {
    Q_OBJECT
  public:
    explicit CaptureDeviceLifecycle(std::function<void()> refreshCatalog,
                                    QVector<int> refreshDelaysMs = {0, 250, 500, 1000, 2000,
                                                                    3000, 5000},
                                    QObject *parent = nullptr);
    ~CaptureDeviceLifecycle() override;
    void start();
    void stop();
    bool isObserving() const {
        return m_sessionId != 0;
    }
    CaptureDeviceOperationToken begin(CaptureDeviceOperationDomain domain) {
        return m_generations.begin(domain);
    }
    bool isCurrent(const CaptureDeviceOperationToken &token) const {
        return m_generations.isCurrent(token);
    }
    void scheduleCatalogRefresh();
    // A device arrived or left; delivered on the main thread.
    void connectionChanged(quint64 sessionId);

  private:
    void runBurstStep(CaptureDeviceOperationToken operation, int index);
    void unregister();
    std::function<void()> m_refreshCatalog;
    QVector<int> m_delays;
    CaptureDeviceGenerationState m_generations;
    QTimer m_burst;
    quint64 m_sessionId = 0, m_nextSessionId = 0;
    void *m_registration = nullptr;
};
} // namespace dogsc
