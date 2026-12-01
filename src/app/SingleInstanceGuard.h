// Windows single-instance guard using a kernel mutex + hidden message-only
// window (WM_COPYDATA) so a second launch wakes the existing instance and
// hands off any CLI file/project path with zero extra runtime dependencies.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include <QObject>
#include <QString>

namespace dogsc {

class SingleInstanceGuard : public QObject {
    Q_OBJECT
  public:
    explicit SingleInstanceGuard(QString key = QStringLiteral("default"), QObject *parent = nullptr);
    ~SingleInstanceGuard() override;

    // Attempts to become the primary instance for `key`.
    // Returns true if this process now owns the instance lock (or already owned it).
    // Returns false if another instance already owns the lock, after signaling
    // that instance to bring itself to the foreground (forwarding `payload`).
    bool tryAcquireOrActivateExisting(const QString &payload = {});

    // Releases the mutex and message window so subsequent launches are allowed
    // (used when the user disables single-instance mode live in Settings).
    void release();

    bool isActive() const {
        return m_active;
    }

  signals:
    void activationRequested(const QString &payload);

  private:
    QString m_key;
    bool m_active = false;
    void *m_mutex = nullptr;
    void *m_hwnd = nullptr;

    void createMessageWindow();
    void destroyMessageWindow();
    bool notifyExistingInstance(const QString &payload) const;
};

} // namespace dogsc
