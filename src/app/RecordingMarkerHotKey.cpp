#include "RecordingMarkerHotKey.h"
#include <QCoreApplication>
#include <windows.h>
namespace dogsc {
namespace {
constexpr int hotKeyId = 0x444D; // "DM"
}

RecordingMarkerHotKey::RecordingMarkerHotKey(std::function<void()> onPressed)
    : m_onPressed(std::move(onPressed)) {}

RecordingMarkerHotKey::~RecordingMarkerHotKey() {
    setRegistered(false);
}

bool RecordingMarkerHotKey::setRegistered(bool registered) {
    if (!registered) {
        if (m_registered)
            UnregisterHotKey(nullptr, hotKeyId);
        m_registered = false;
        if (m_filterInstalled && QCoreApplication::instance())
            QCoreApplication::instance()->removeNativeEventFilter(this);
        m_filterInstalled = false;
        return false;
    }
    if (m_registered)
        return true;
    // WM_HOTKEY for a thread hot key arrives in this (the GUI) thread's queue.
    m_registered = RegisterHotKey(nullptr, hotKeyId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'M');
    if (m_registered && !m_filterInstalled && QCoreApplication::instance()) {
        QCoreApplication::instance()->installNativeEventFilter(this);
        m_filterInstalled = true;
    }
    return m_registered;
}

bool RecordingMarkerHotKey::nativeEventFilter(const QByteArray &eventType, void *message,
                                              qintptr *) {
    if (eventType != "windows_generic_MSG")
        return false;
    const auto *msg = static_cast<MSG *>(message);
    if (msg->message != WM_HOTKEY || msg->wParam != hotKeyId)
        return false;
    if (m_onPressed)
        m_onPressed();
    return true;
}
} // namespace dogsc
