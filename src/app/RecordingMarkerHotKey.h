#pragma once
#include <QAbstractNativeEventFilter>
#include <functional>
namespace dogsc {
// Ctrl+Alt+M adds a recording marker from any application. A registered hot
// key needs no hook or extra permission; it exists only during a recording.
class RecordingMarkerHotKey : public QAbstractNativeEventFilter {
  public:
    explicit RecordingMarkerHotKey(std::function<void()> onPressed);
    ~RecordingMarkerHotKey() override;
    // Returns whether the shortcut is available (another app may own it).
    bool setRegistered(bool);
    bool isRegistered() const {
        return m_registered;
    }
    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

  private:
    std::function<void()> m_onPressed;
    bool m_registered = false, m_filterInstalled = false;
};
} // namespace dogsc
