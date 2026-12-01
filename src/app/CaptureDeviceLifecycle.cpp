#include "CaptureDeviceLifecycle.h"
#include <windows.h>
#include <cfgmgr32.h>
namespace dogsc {
namespace {
struct RegistrationContext {
    CaptureDeviceLifecycle *owner;
    quint64 sessionId;
};

DWORD CALLBACK deviceInterfaceChanged(HCMNOTIFICATION, PVOID context, CM_NOTIFY_ACTION action,
                                      PCM_NOTIFY_EVENT_DATA, DWORD) {
    if (action != CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL &&
        action != CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL)
        return ERROR_SUCCESS;
    const auto *registration = static_cast<RegistrationContext *>(context);
    auto *owner = registration->owner;
    const auto sessionId = registration->sessionId;
    QMetaObject::invokeMethod(
        owner, [owner, sessionId] { owner->connectionChanged(sessionId); }, Qt::QueuedConnection);
    return ERROR_SUCCESS;
}
} // namespace

CaptureDeviceLifecycle::CaptureDeviceLifecycle(std::function<void()> refreshCatalog,
                                               QVector<int> refreshDelaysMs, QObject *parent)
    : QObject(parent), m_refreshCatalog(std::move(refreshCatalog)),
      m_delays(std::move(refreshDelaysMs)) {
    m_burst.setSingleShot(true);
}

CaptureDeviceLifecycle::~CaptureDeviceLifecycle() {
    unregister();
}

void CaptureDeviceLifecycle::start() {
    if (m_sessionId)
        return;
    m_sessionId = ++m_nextSessionId;
    // Every device-interface class: cameras and audio endpoints both arrive
    // as interfaces, and the catalog refresh decides what changed.
    CM_NOTIFY_FILTER filter{};
    filter.cbSize = sizeof(filter);
    filter.Flags = CM_NOTIFY_FILTER_FLAG_ALL_INTERFACE_CLASSES;
    filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
    auto *context = new RegistrationContext{this, m_sessionId};
    HCMNOTIFICATION handle = nullptr;
    if (CM_Register_Notification(&filter, context, deviceInterfaceChanged, &handle) ==
        CR_SUCCESS) {
        m_registration = new std::pair<HCMNOTIFICATION, RegistrationContext *>(handle, context);
    } else {
        delete context;
    }
    if (m_refreshCatalog)
        m_refreshCatalog();
}

void CaptureDeviceLifecycle::stop() {
    m_sessionId = 0;
    unregister();
    m_burst.stop();
    m_burst.disconnect(this);
    m_generations.begin(CaptureDeviceOperationDomain::catalogRefresh);
}

void CaptureDeviceLifecycle::unregister() {
    if (!m_registration)
        return;
    auto *registration = static_cast<std::pair<HCMNOTIFICATION, RegistrationContext *> *>(
        m_registration);
    // Waits for callbacks in flight, so the context can be freed afterwards.
    CM_Unregister_Notification(registration->first);
    delete registration->second;
    delete registration;
    m_registration = nullptr;
}

// A notification can already be queued when stop() unregisters; reject it,
// including one from an earlier start() after a fast stop/start cycle.
void CaptureDeviceLifecycle::connectionChanged(quint64 sessionId) {
    if (!m_sessionId || sessionId != m_sessionId)
        return;
    scheduleCatalogRefresh();
}

void CaptureDeviceLifecycle::scheduleCatalogRefresh() {
    m_burst.stop();
    m_burst.disconnect(this);
    runBurstStep(m_generations.begin(CaptureDeviceOperationDomain::catalogRefresh), 0);
}

// The delays are cumulative: each step waits its delay after the previous one.
void CaptureDeviceLifecycle::runBurstStep(CaptureDeviceOperationToken operation, int index) {
    if (index >= m_delays.size())
        return;
    m_burst.disconnect(this);
    connect(&m_burst, &QTimer::timeout, this, [this, operation, index] {
        if (!m_generations.isCurrent(operation))
            return;
        if (m_refreshCatalog)
            m_refreshCatalog();
        runBurstStep(operation, index + 1);
    });
    m_burst.start(m_delays[index]);
}
} // namespace dogsc
