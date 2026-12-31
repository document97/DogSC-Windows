#include "SingleInstanceGuard.h"
#include <QByteArray>
#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>
#include <QThread>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace dogsc {
namespace {
#ifdef Q_OS_WIN
constexpr wchar_t kWindowClassName[] = L"DogSC_SingleInstance_MsgWnd";
constexpr ULONG_PTR kCopyDataSignature = 0x444F4753; // 'DOGS'

QString mutexNameFor(const QString &key) {
    return QStringLiteral("Local\\DogSC.SingleInstance.") + key;
}

QString windowTitleFor(const QString &key) {
    return QStringLiteral("DogSC.SingleInstance.Wnd.") + key;
}

LRESULT CALLBACK singleInstanceWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        const auto *cs = reinterpret_cast<const CREATESTRUCTW *>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    if (msg == WM_COPYDATA) {
        auto *guard = reinterpret_cast<SingleInstanceGuard *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        const auto *cds = reinterpret_cast<const COPYDATASTRUCT *>(lParam);
        if (guard && cds && cds->dwData == kCopyDataSignature) {
            QString payload;
            if (cds->lpData && cds->cbData > 0 && cds->cbData <= 65536) {
                payload = QString::fromUtf8(reinterpret_cast<const char *>(cds->lpData),
                                            int(cds->cbData));
            }
            QPointer<SingleInstanceGuard> weak(guard);
            QMetaObject::invokeMethod(
                guard,
                [weak, payload] {
                    if (weak)
                        emit weak->activationRequested(payload);
                },
                Qt::QueuedConnection);
            return TRUE;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ensureWindowClassRegistered() {
    static bool registered = false;
    if (registered)
        return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = singleInstanceWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kWindowClassName;
    if (RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS)
        registered = true;
}
#endif
} // namespace

SingleInstanceGuard::SingleInstanceGuard(QString key, QObject *parent)
    : QObject(parent), m_key(key.isEmpty() ? QStringLiteral("default") : std::move(key)) {}

SingleInstanceGuard::~SingleInstanceGuard() {
    release();
}

bool SingleInstanceGuard::tryAcquireOrActivateExisting(const QString &payload) {
    if (m_active)
        return true;
#ifdef Q_OS_WIN
    const std::wstring mutexName = mutexNameFor(m_key).toStdWString();
    for (int attempt = 0; attempt < 3; ++attempt) {
        HANDLE handle = CreateMutexW(nullptr, FALSE, mutexName.c_str());
        if (!handle)
            return true; // Fail open if OS cannot create mutex.
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(handle);
            if (notifyExistingInstance(payload))
                return false;
            // The previous instance may be in its shutdown window (message window already gone).
            QThread::msleep(120);
            continue;
        }
        m_mutex = handle;
        m_active = true;
        createMessageWindow();
        return true;
    }
    return false;
#else
    Q_UNUSED(payload);
    m_active = true;
    return true;
#endif
}

void SingleInstanceGuard::release() {
#ifdef Q_OS_WIN
    destroyMessageWindow();
    if (m_mutex) {
        CloseHandle(static_cast<HANDLE>(m_mutex));
        m_mutex = nullptr;
    }
#endif
    m_active = false;
}

void SingleInstanceGuard::createMessageWindow() {
#ifdef Q_OS_WIN
    if (m_hwnd)
        return;
    ensureWindowClassRegistered();
    const std::wstring title = windowTitleFor(m_key).toStdWString();
    HWND hwnd = CreateWindowExW(0, kWindowClassName, title.c_str(), 0, 0, 0, 0, 0, HWND_MESSAGE,
                                nullptr, GetModuleHandleW(nullptr), this);
    m_hwnd = hwnd;
#endif
}

void SingleInstanceGuard::destroyMessageWindow() {
#ifdef Q_OS_WIN
    if (m_hwnd) {
        DestroyWindow(static_cast<HWND>(m_hwnd));
        m_hwnd = nullptr;
    }
#endif
}

bool SingleInstanceGuard::notifyExistingInstance(const QString &payload) const {
#ifdef Q_OS_WIN
    const std::wstring title = windowTitleFor(m_key).toStdWString();
    HWND target = nullptr;
    for (int attempt = 0; attempt < 25 && !target; ++attempt) {
        target = FindWindowExW(HWND_MESSAGE, nullptr, kWindowClassName, title.c_str());
        if (!target)
            QThread::msleep(20);
    }
    if (!target)
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(target, &pid);
    if (pid != 0)
        AllowSetForegroundWindow(pid);
    const QByteArray utf8 = payload.toUtf8();
    COPYDATASTRUCT cds{};
    cds.dwData = kCopyDataSignature;
    cds.cbData = static_cast<DWORD>(utf8.size());
    cds.lpData = utf8.isEmpty() ? nullptr : const_cast<char *>(utf8.constData());
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(target, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds),
                               SMTO_ABORTIFHUNG, 2000, &result) != 0;
#else
    Q_UNUSED(payload);
    return false;
#endif
}

} // namespace dogsc
