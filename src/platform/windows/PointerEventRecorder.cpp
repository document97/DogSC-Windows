#include "PointerEventRecorder.h"
#include "VideoWriter.h"
#include <atomic>
#include <dwmapi.h>
#include <future>
#include <thread>
#include <windows.h>
namespace dogsc {
namespace {
double clockSeconds() {
    return double(hostTime100ns()) / 10000000;
}
QString assetFor(HCURSOR cursor) {
    struct Item {
        LPCWSTR resource;
        const char *asset;
    };
    const Item items[]{{IDC_ARROW, "system.arrow"},
                       {IDC_HAND, "system.pointing-hand"},
                       {IDC_CROSS, "system.crosshair"},
                       {IDC_IBEAM, "system.ibeam"},
                       {IDC_NO, "system.not-allowed"}};
    for (const auto &item : items)
        if (cursor == LoadCursorW(nullptr, item.resource))
            return QString::fromLatin1(item.asset);
    return {}; // Unknown shapes keep the last recognised asset, as in the source.
}
QStringList modifiers() {
    QStringList list;
    if ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000)
        list.push_back("command");
    if (GetAsyncKeyState(VK_MENU) & 0x8000)
        list.push_back("option");
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000)
        list.push_back("control");
    if (GetAsyncKeyState(VK_SHIFT) & 0x8000)
        list.push_back("shift");
    if (GetKeyState(VK_CAPITAL) & 1)
        list.push_back("capsLock");
    return list;
}
bool isModifierVirtualKey(DWORD vk) {
    return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_CONTROL ||
           vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_MENU || vk == VK_LMENU ||
           vk == VK_RMENU || vk == VK_LWIN || vk == VK_RWIN || vk == VK_CAPITAL;
}
QString specialKeyName(DWORD vk) {
    switch (vk) {
    case VK_ESCAPE: return QStringLiteral("Esc");
    case VK_RETURN: return QStringLiteral("Enter");
    case VK_TAB: return QStringLiteral("Tab");
    case VK_BACK: return QStringLiteral("Backspace");
    case VK_DELETE: return QStringLiteral("Delete");
    case VK_UP: return QStringLiteral("↑");
    case VK_DOWN: return QStringLiteral("↓");
    case VK_LEFT: return QStringLiteral("←");
    case VK_RIGHT: return QStringLiteral("→");
    case VK_HOME: return QStringLiteral("Home");
    case VK_END: return QStringLiteral("End");
    case VK_PRIOR: return QStringLiteral("PgUp");
    case VK_NEXT: return QStringLiteral("PgDn");
    case VK_SPACE: return QStringLiteral("Space");
    default:
        if (vk >= VK_F1 && vk <= VK_F12)
            return QStringLiteral("F%1").arg(vk - VK_F1 + 1);
        return {};
    }
}
QString shortcutKeyName(DWORD vk) {
    const QString special = specialKeyName(vk);
    if (!special.isEmpty())
        return special;
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
        return QString(QChar(static_cast<ushort>(vk)));
    return {};
}
} // namespace
struct PointerEventRecorder::State {
    PointerRecordingBuffer buffer;
    FrameProvider provider;
    std::thread thread;
    std::atomic<DWORD> threadId = 0;
    std::atomic<bool> stopping = false;
    bool recordKeyboardHints = false;
    HWND targetWindowHwnd = nullptr;
    QMutex mutex;
    QString error;
    static thread_local State *current;
    void fail(const QString &reason) {
        QMutexLocker lock(&mutex);
        error = reason;
        stopping = true;
    }
    static LRESULT CALLBACK hook(int code, WPARAM type, LPARAM raw) {
        if (code >= 0 && current) {
            const auto &event = *reinterpret_cast<const MSLLHOOKSTRUCT *>(raw);
            QString kind;
            if (type == WM_MOUSEMOVE)
                kind = "move";
            else if (type == WM_LBUTTONDOWN)
                kind = "leftClick";
            else if (type == WM_RBUTTONDOWN)
                kind = "rightClick";
            try {
                if (!kind.isEmpty())
                    current->buffer.receive(clockSeconds(),
                                            {double(event.pt.x), double(event.pt.y)}, kind,
                                            modifiers());
            } catch (const std::exception &e) {
                current->fail("指针事件记录失败：" + QString::fromUtf8(e.what()));
            } catch (...) {
                current->fail("指针事件记录发生未知错误。");
            }
        }
        return CallNextHookEx(nullptr, code, type, raw);
    }
    static bool foregroundBelongsToTarget(HWND target) {
        if (!target || !IsWindow(target))
            return true;
        HWND fg = GetForegroundWindow();
        if (!fg)
            return false;
        if (fg == target)
            return true;
        if (GetAncestor(fg, GA_ROOTOWNER) == target || GetAncestor(fg, GA_ROOT) == target)
            return true;
        return GetWindow(fg, GW_OWNER) == target;
    }
    static LRESULT CALLBACK keyboardHook(int code, WPARAM type, LPARAM raw) {
        if (code >= 0 && current && current->recordKeyboardHints &&
            (type == WM_KEYDOWN || type == WM_SYSKEYDOWN) &&
            foregroundBelongsToTarget(current->targetWindowHwnd)) {
            const auto &kb = *reinterpret_cast<const KBDLLHOOKSTRUCT *>(raw);
            const DWORD vk = kb.vkCode;
            if (!isModifierVirtualKey(vk)) {
                const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
                const bool win =
                    ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) != 0;
                const bool hasCommandMod = ctrl || alt || win;
                const QString special = specialKeyName(vk);
                const bool isSpecialStandalone = !special.isEmpty() && vk != VK_SPACE;
                try {
                    if (hasCommandMod || isSpecialStandalone) {
                        const QString keyName = shortcutKeyName(vk);
                        if (!keyName.isEmpty()) {
                            QStringList parts;
                            if (ctrl) parts.push_back(QStringLiteral("Ctrl"));
                            if (alt) parts.push_back(QStringLiteral("Alt"));
                            if (win) parts.push_back(QStringLiteral("Win"));
                            if (shift) parts.push_back(QStringLiteral("Shift"));
                            parts.push_back(keyName);
                            current->buffer.receiveKeyboardShortcut(
                                clockSeconds(), parts.join(QStringLiteral(" + ")));
                        }
                    } else {
                        // Privacy red line: NEVER record plain typed characters or vkCode.
                        current->buffer.receiveKeyboardTyping(clockSeconds());
                    }
                } catch (...) {
                    // Never disrupt global input on hook errors.
                }
            }
        }
        return CallNextHookEx(nullptr, code, type, raw);
    }
    void shape() {
        CURSORINFO info{sizeof(CURSORINFO)};
        if (!GetCursorInfo(&info))
            return;
        const auto asset = assetFor(info.hCursor);
        if (!asset.isEmpty())
            buffer.shapeChanged(clockSeconds(),
                                {double(info.ptScreenPos.x), double(info.ptScreenPos.y)}, asset);
    }
    void run(std::shared_ptr<std::promise<bool>> startup) {
        MSG message;
        PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
        threadId = GetCurrentThreadId();
        current = this;
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        const auto mouse = SetWindowsHookExW(WH_MOUSE_LL, hook, GetModuleHandleW(nullptr), 0);
        if (!mouse) {
            {
                QMutexLocker lock(&mutex);
                error = QString("无法安装全局指针监听（Windows 错误 %1）。").arg(GetLastError());
            }
            current = nullptr;
            threadId = 0;
            startup->set_value(false);
            return;
        }
        HHOOK keyboard = nullptr;
        if (recordKeyboardHints) {
            keyboard =
                SetWindowsHookExW(WH_KEYBOARD_LL, keyboardHook, GetModuleHandleW(nullptr), 0);
        }
        const auto shapeTimer = SetTimer(nullptr, 0, 33, nullptr),
                   frameTimer = SetTimer(nullptr, 0, 250, nullptr);
        const bool timersReady = shapeTimer && frameTimer;
        if (!timersReady)
            fail(QString("无法启动指针观察定时器（Windows 错误 %1）。").arg(GetLastError()));
        startup->set_value(timersReady);
        try {
            while (!stopping) {
                const auto status = GetMessageW(&message, nullptr, 0, 0);
                if (status <= 0) {
                    if (status < 0)
                        fail(QString("指针消息循环失败（Windows 错误 %1）。").arg(GetLastError()));
                    break;
                }
                if (message.message == WM_TIMER) {
                    if (message.wParam == shapeTimer)
                        shape();
                    if (message.wParam == frameTimer)
                        if (auto frame = provider())
                            buffer.updateCaptureFrame(*frame);
                } else if (message.message == WM_APP + 1)
                    shape();
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        } catch (const std::exception &e) {
            fail("更新录制指针范围失败：" + QString::fromUtf8(e.what()));
        } catch (...) {
            fail("指针观察线程发生未知错误。");
        }
        if (shapeTimer)
            KillTimer(nullptr, shapeTimer);
        if (frameTimer)
            KillTimer(nullptr, frameTimer);
        if (keyboard)
            UnhookWindowsHookEx(keyboard);
        UnhookWindowsHookEx(mouse);
        current = nullptr;
        threadId = 0;
    }
};
thread_local PointerEventRecorder::State *PointerEventRecorder::State::current = nullptr;
PointerEventRecorder::PointerEventRecorder() : d(std::make_unique<State>()) {}
PointerEventRecorder::~PointerEventRecorder() {
    (void)stop();
}
std::optional<PointerRecordingStart> PointerEventRecorder::start(FrameProvider provider,
                                                                 bool recordKeyboardHints,
                                                                 quintptr targetWindowHandle) {
    (void)stop();
    d->recordKeyboardHints = recordKeyboardHints;
    d->targetWindowHwnd = reinterpret_cast<HWND>(targetWindowHandle);
    {
        QMutexLocker lock(&d->mutex);
        d->error.clear();
    }
    std::optional<CompositionRect> frame;
    try {
        frame = provider ? provider() : std::nullopt;
    } catch (const std::exception &e) {
        d->fail("读取录制范围失败：" + QString::fromUtf8(e.what()));
        return std::nullopt;
    } catch (...) {
        d->fail("读取录制范围发生未知错误。");
        return std::nullopt;
    }
    POINT point;
    if (!frame || !GetCursorPos(&point)) {
        QMutexLocker lock(&d->mutex);
        d->error = "无法取得录制范围或指针位置。";
        return std::nullopt;
    }
    CURSORINFO info{sizeof(CURSORINFO)};
    QString asset;
    if (GetCursorInfo(&info))
        asset = assetFor(info.hCursor);
    if (asset.isEmpty())
        asset = "system.arrow";
    const PointerRecordingStart epoch{QDateTime::currentDateTimeUtc(), hostTime100ns()};
    if (!d->buffer.start(double(epoch.hostTime100ns) / 10000000, *frame,
                         {double(point.x), double(point.y)}, asset))
        return std::nullopt;
    d->provider = std::move(provider);
    d->stopping = false;
    auto promise = std::make_shared<std::promise<bool>>();
    auto ready = promise->get_future();
    try {
        d->thread = std::thread([state = d.get(), promise] { state->run(promise); });
    } catch (const std::exception &e) {
        (void)d->buffer.stop();
        d->provider = {};
        d->fail("启动指针观察线程失败：" + QString::fromUtf8(e.what()));
        return std::nullopt;
    }
    if (ready.wait_for(std::chrono::seconds(1)) != std::future_status::ready) {
        (void)stop();
        QMutexLocker lock(&d->mutex);
        d->error = "全局指针监听启动超时。";
        return std::nullopt;
    }
    if (!ready.get()) {
        (void)stop();
        return std::nullopt;
    }
    return epoch;
}
QVector<PointerEvent> PointerEventRecorder::stop() {
    d->stopping = true;
    const auto id = d->threadId.load();
    if (id)
        PostThreadMessageW(id, WM_QUIT, 0, 0);
    if (d->thread.joinable())
        d->thread.join();
    d->provider = {};
    return d->buffer.stop();
}
void PointerEventRecorder::pause() {
    d->buffer.pause(clockSeconds());
}
void PointerEventRecorder::resume() {
    d->buffer.resume(clockSeconds());
    if (auto id = d->threadId.load())
        PostThreadMessageW(id, WM_APP + 1, 0, 0);
}
QString PointerEventRecorder::error() const {
    QMutexLocker lock(&d->mutex);
    return d->error;
}
PointerEventRecorder::FrameProvider PointerEventRecorder::fixed(CompositionRect frame) {
    return [frame] { return std::optional(frame); };
}
PointerEventRecorder::FrameProvider PointerEventRecorder::trackedWindow(quintptr handle) {
    return [handle]() -> std::optional<CompositionRect> {
        const auto window = reinterpret_cast<HWND>(handle);
        RECT rect;
        if (!IsWindow(window) || IsIconic(window))
            return std::nullopt;
        if (FAILED(
                DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect))) &&
            !GetWindowRect(window, &rect))
            return std::nullopt;
        return CompositionRect{double(rect.left), double(rect.top), double(rect.right - rect.left),
                               double(rect.bottom - rect.top)};
    };
}
} // namespace dogsc
