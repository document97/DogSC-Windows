// Off-screen transparent HTML/CSS/SVG/JS renderer using Windows WebView2 Runtime.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "WebView2HtmlRenderer.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QStandardPaths>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <list>
#include <mutex>
#include <objbase.h>
#include <shlwapi.h>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <windows.h>

namespace dogsc {
namespace {

// Official immutable WebView2 COM ABI declarations (matches WebView2.h 1.0).
struct COREWEBVIEW2_COLOR {
    BYTE A;
    BYTE R;
    BYTE G;
    BYTE B;
};
struct EventRegistrationToken {
    __int64 value;
};
enum COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT : int {
    COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG = 0,
    COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_JPEG = 1,
};

struct ICoreWebView2;
struct ICoreWebView2Controller;
struct ICoreWebView2Controller2;
struct ICoreWebView2Environment;

static const GUID kIID_ICoreWebView2Controller2 = {
    0xc979903e, 0xd4ca, 0x4228, {0x92, 0xeb, 0x47, 0xee, 0x3f, 0xa9, 0x6e, 0xab}};
static const GUID kIID_EnvCompleted = {
    0x4e8a3389, 0xc9d8, 0x4bd2, {0xb6, 0xb5, 0x12, 0x4f, 0xee, 0x6c, 0xc1, 0x4d}};
static const GUID kIID_CtrlCompleted = {
    0x6c4819f3, 0xc9b7, 0x4260, {0x81, 0x27, 0xc9, 0xf5, 0xbd, 0xe7, 0xf6, 0x8c}};
static const GUID kIID_NavCompleted = {
    0xd33a35bf, 0x1c49, 0x4f98, {0x93, 0xab, 0x00, 0x6e, 0x05, 0x33, 0xfe, 0x1c}};
static const GUID kIID_ScriptCompleted = {
    0x49511172, 0xcc67, 0x4bca, {0x99, 0x23, 0x13, 0x71, 0x12, 0xf4, 0xc4, 0xcc}};
static const GUID kIID_CaptureCompleted = {
    0x697e05e9, 0x3d8f, 0x45fa, {0x96, 0xf4, 0x8f, 0xfe, 0x1e, 0xde, 0xda, 0xf5}};

struct ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode,
                                             ICoreWebView2Environment *createdEnvironment) = 0;
};
struct ICoreWebView2CreateCoreWebView2ControllerCompletedHandler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode,
                                             ICoreWebView2Controller *createdController) = 0;
};
struct ICoreWebView2NavigationCompletedEventHandler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2 *sender, IUnknown *args) = 0;
};
struct ICoreWebView2ExecuteScriptCompletedHandler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, LPCWSTR resultObjectAsJson) = 0;
};
struct ICoreWebView2CapturePreviewCompletedHandler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode) = 0;
};

struct ICoreWebView2Environment : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateCoreWebView2Controller(
        HWND parentWindow,
        ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateWebResourceResponse(IStream *, int, LPCWSTR, LPCWSTR,
                                                                IUnknown **) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_BrowserVersionString(LPWSTR *versionInfo) = 0;
};

struct ICoreWebView2Controller : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE get_IsVisible(BOOL *) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsVisible(BOOL) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Bounds(RECT *) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Bounds(RECT) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ZoomFactor(double *) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_ZoomFactor(double) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_ZoomFactorChanged(IUnknown *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_ZoomFactorChanged(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetBoundsAndZoomFactor(RECT, double) = 0;
    virtual HRESULT STDMETHODCALLTYPE MoveFocus(int) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_MoveFocusRequested(IUnknown *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_MoveFocusRequested(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_GotFocus(IUnknown *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_GotFocus(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_LostFocus(IUnknown *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_LostFocus(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_AcceleratorKeyPressed(IUnknown *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_AcceleratorKeyPressed(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ParentWindow(HWND *) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_ParentWindow(HWND) = 0;
    virtual HRESULT STDMETHODCALLTYPE NotifyParentWindowPositionChanged() = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_CoreWebView2(ICoreWebView2 **) = 0;
};

struct ICoreWebView2Controller2 : ICoreWebView2Controller {
    virtual HRESULT STDMETHODCALLTYPE get_DefaultBackgroundColor(COREWEBVIEW2_COLOR *) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_DefaultBackgroundColor(COREWEBVIEW2_COLOR) = 0;
};

struct ICoreWebView2 : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE get_Settings(IUnknown **) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Source(LPWSTR *) = 0;
    virtual HRESULT STDMETHODCALLTYPE Navigate(LPCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE NavigateToString(LPCWSTR htmlContent) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_NavigationStarting(IUnknown *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_NavigationStarting(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_ContentLoading(IUnknown *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_ContentLoading(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_SourceChanged(IUnknown *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_SourceChanged(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_HistoryChanged(IUnknown *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_HistoryChanged(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_NavigationCompleted(
        ICoreWebView2NavigationCompletedEventHandler *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_NavigationCompleted(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_FrameNavigationStarting(IUnknown *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_FrameNavigationStarting(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_FrameNavigationCompleted(IUnknown *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_FrameNavigationCompleted(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_ScriptDialogOpening(IUnknown *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_ScriptDialogOpening(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_PermissionRequested(IUnknown *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_PermissionRequested(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_ProcessFailed(IUnknown *, EventRegistrationToken *) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_ProcessFailed(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddScriptToExecuteOnDocumentCreated(LPCWSTR, IUnknown *) = 0;
    virtual HRESULT STDMETHODCALLTYPE RemoveScriptToExecuteOnDocumentCreated(LPCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE ExecuteScript(
        LPCWSTR javaScript, ICoreWebView2ExecuteScriptCompletedHandler *handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE CapturePreview(
        COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT imageFormat, IStream *imageStream,
        ICoreWebView2CapturePreviewCompletedHandler *handler) = 0;
};

using CreateEnvInternalFn = HRESULT(STDAPICALLTYPE *)(
    bool checkRunning, int runtimeType, PCWSTR userDataFolder, IUnknown *environmentOptions,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *handler);

template <class Iface, const GUID &Iid, class Fn>
class CallbackCom final : public Iface {
  public:
    explicit CallbackCom(Fn fn) : m_fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, Iid)) {
            *ppv = static_cast<Iface *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = --m_ref;
        if (n == 0) delete this;
        return n;
    }
    template <class... Args>
    HRESULT invokeImpl(Args &&...args) {
        return m_fn(std::forward<Args>(args)...);
    }

  protected:
    std::atomic<ULONG> m_ref{1};
    Fn m_fn;
};

#define DEFINE_WV2_CALLBACK(Name, Base, Iid, Sig, Call)                                            \
    template <class Fn>                                                                            \
    class Name final : public Base {                                                               \
      public:                                                                                      \
        explicit Name(Fn fn) : m_fn(std::move(fn)) {}                                              \
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {               \
            if (!ppv) return E_POINTER;                                                            \
            if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, Iid)) {                         \
                *ppv = static_cast<Base *>(this);                                                  \
                AddRef();                                                                          \
                return S_OK;                                                                       \
            }                                                                                      \
            *ppv = nullptr;                                                                        \
            return E_NOINTERFACE;                                                                  \
        }                                                                                          \
        ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }                              \
        ULONG STDMETHODCALLTYPE Release() override {                                               \
            const ULONG n = --m_ref;                                                               \
            if (n == 0) delete this;                                                               \
            return n;                                                                              \
        }                                                                                          \
        HRESULT STDMETHODCALLTYPE Invoke Sig override { return m_fn Call; }                        \
                                                                                                   \
      private:                                                                                     \
        std::atomic<ULONG> m_ref{1};                                                               \
        Fn m_fn;                                                                                   \
    };

DEFINE_WV2_CALLBACK(EnvCallback, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
                    kIID_EnvCompleted, (HRESULT hr, ICoreWebView2Environment *env), (hr, env))
DEFINE_WV2_CALLBACK(CtrlCallback, ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
                    kIID_CtrlCompleted, (HRESULT hr, ICoreWebView2Controller *ctrl), (hr, ctrl))
DEFINE_WV2_CALLBACK(NavCallback, ICoreWebView2NavigationCompletedEventHandler, kIID_NavCompleted,
                    (ICoreWebView2 * s, IUnknown *a), (s, a))
DEFINE_WV2_CALLBACK(ScriptCallback, ICoreWebView2ExecuteScriptCompletedHandler, kIID_ScriptCompleted,
                    (HRESULT hr, LPCWSTR json), (hr, json))
DEFINE_WV2_CALLBACK(CaptureCallback, ICoreWebView2CapturePreviewCompletedHandler,
                    kIID_CaptureCompleted, (HRESULT hr), (hr))

QString readRegString(HKEY root, const wchar_t *subKey, const wchar_t *valueName) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subKey, 0, KEY_READ | KEY_WOW64_32KEY, &key) != ERROR_SUCCESS) {
        if (RegOpenKeyExW(root, subKey, 0, KEY_READ, &key) != ERROR_SUCCESS)
            return {};
    }
    wchar_t buf[512]{};
    DWORD bytes = sizeof(buf);
    DWORD type = 0;
    QString out;
    if (RegQueryValueExW(key, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &bytes) ==
            ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ)) {
        out = QString::fromWCharArray(buf);
    }
    RegCloseKey(key);
    return out;
}

QString findEmbeddedBrowserDllUncached(QString *outVersion = nullptr) {
    static constexpr wchar_t kClientKey[] =
        L"SOFTWARE\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}";
    QString ver = readRegString(HKEY_LOCAL_MACHINE, kClientKey, L"pv");
    if (ver.isEmpty() || ver == QLatin1String("0.0.0.0"))
        ver = readRegString(HKEY_CURRENT_USER, kClientKey, L"pv");

    const QStringList roots = {
        QStringLiteral("C:/Program Files (x86)/Microsoft/EdgeWebView/Application"),
        QStringLiteral("C:/Program Files/Microsoft/EdgeWebView/Application"),
        QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
            .filePath(QStringLiteral("Microsoft/EdgeWebView/Application")),
    };
    if (!ver.isEmpty() && ver != QLatin1String("0.0.0.0")) {
        for (const QString &r : roots) {
            const QString dll = QDir(r).filePath(ver + QStringLiteral("/EBWebView/x64/EmbeddedBrowserWebView.dll"));
            if (QFileInfo::exists(dll)) {
                if (outVersion) *outVersion = ver;
                return dll;
            }
        }
    }
    // Fallback scan for any installed version folder.
    for (const QString &r : roots) {
        QDir dir(r);
        if (!dir.exists()) continue;
        const auto subs = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
        for (const QString &sub : subs) {
            const QString dll = dir.filePath(sub + QStringLiteral("/EBWebView/x64/EmbeddedBrowserWebView.dll"));
            if (QFileInfo::exists(dll)) {
                if (outVersion) *outVersion = sub;
                return dll;
            }
        }
    }
    return {};
}

QString findEmbeddedBrowserDll(QString *outVersion = nullptr) {
    static std::mutex cacheMutex;
    static QString cachedDll;
    static QString cachedVersion;
    static ULONGLONG lastMissTick = 0;
    std::lock_guard lock(cacheMutex);
    if (!cachedDll.isEmpty()) {
        if (outVersion)
            *outVersion = cachedVersion;
        return cachedDll;
    }
    const ULONGLONG now = GetTickCount64();
    if (lastMissTick != 0 && (now - lastMissTick) < 10000ULL)
        return {};
    QString ver;
    const QString dll = findEmbeddedBrowserDllUncached(&ver);
    if (!dll.isEmpty()) {
        cachedDll = dll;
        cachedVersion = ver;
        lastMissTick = 0;
        if (outVersion)
            *outVersion = cachedVersion;
        return cachedDll;
    }
    lastMissTick = now;
    return {};
}

constexpr UINT kMsgRenderTask = WM_APP + 101;
constexpr UINT kMsgShutdown = WM_APP + 102;

void cleanupStaleWebView2ProfileDirs(const QString &parentDir, DWORD currentPid) {
    QDir dir(parentDir);
    if (!dir.exists())
        return;
    const auto entries =
        dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const auto &entry : entries) {
        const QString name = entry.fileName();
        if (!name.startsWith(QLatin1String("pid-")))
            continue;
        bool ok = false;
        const DWORD pid = static_cast<DWORD>(name.mid(4).toULong(&ok));
        if (!ok || pid == 0 || pid == currentPid)
            continue;
        bool alive = false;
        if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            DWORD code = 0;
            alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
            CloseHandle(h);
        } else if (GetLastError() == ERROR_ACCESS_DENIED) {
            alive = true;
        }
        if (!alive)
            QDir(entry.absoluteFilePath()).removeRecursively();
    }
}

} // namespace

struct WebView2HtmlRenderer::Impl {
    struct Request {
        QString html;
        int width = 512;
        int height = 160;
        double localTime = 0.0;
        double progress = 1.0;
        double duration = 3.0;
        QString cacheKey;
        bool asyncWarm = false;
        std::function<void(const QString &, const QImage &)> onComplete;
        std::mutex mutex;
        std::condition_variable cv;
        bool done = false;
        QImage result;
        QString error;
    };

    struct CacheEntry {
        std::string key;
        QImage image;
        size_t bytes = 0;
    };
    mutable std::mutex cacheMutex;
    std::list<CacheEntry> cacheLru;
    std::unordered_map<std::string, std::list<CacheEntry>::iterator> cacheIndex;
    size_t cacheBytes = 0;
    size_t cacheMaxBytes = 96 * 1024 * 1024;
    quint64 cacheHits = 0;
    quint64 cacheMisses = 0;
    quint64 cacheEvictions = 0;
    QString diskCacheRoot;
    QString diskProjectTag;
    QString userDataDir;

    std::mutex lifecycleMutex;
    std::mutex queueMutex;
    std::deque<std::shared_ptr<Request>> queue;
    std::unordered_set<std::string> inFlightWarmKeys;
    std::thread worker;
    std::atomic<DWORD> workerThreadId{0};
    std::atomic<bool> started{false};
    std::atomic<bool> shuttingDown{false};
    std::mutex errMutex;
    QString lastError;

    // Owned strictly on the STA worker thread:
    HMODULE dll = nullptr;
    HWND hostHwnd = nullptr;
    ICoreWebView2Environment *env = nullptr;
    ICoreWebView2Controller *ctrl = nullptr;
    ICoreWebView2 *webview = nullptr;
    QString loadedHtml;
    int currentW = 0;
    int currentH = 0;
    double lastLocalTime = -1.0;

    void setLastError(const QString &e) {
        std::lock_guard lock(errMutex);
        lastError = e;
    }

    void pumpUntil(const std::function<bool()> &predicate, int timeoutMs) {
        const ULONGLONG deadline = GetTickCount64() + ULONGLONG(std::max(timeoutMs, 100));
        MSG msg{};
        while (!predicate() && !shuttingDown.load()) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT || msg.message == kMsgShutdown)
                    return;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (predicate())
                break;
            const ULONGLONG now = GetTickCount64();
            if (now >= deadline)
                break;
            const DWORD waitMs = DWORD(std::min<ULONGLONG>(deadline - now, 15));
            MsgWaitForMultipleObjects(0, nullptr, FALSE, waitMs, QS_ALLINPUT);
        }
    }

    bool initOnWorkerThread() {
        auto cleanup = qScopeGuard([&] { cleanupOnWorker(); });
        const QString dllPath = findEmbeddedBrowserDll();
        if (dllPath.isEmpty()) {
            setLastError(WebView2HtmlRenderer::missingRuntimeHint());
            return false;
        }
        dll = LoadLibraryW(reinterpret_cast<LPCWSTR>(dllPath.utf16()));
        if (!dll) {
            setLastError(QStringLiteral("无法加载 WebView2 运行库：%1").arg(dllPath));
            return false;
        }
        auto createEnv = reinterpret_cast<CreateEnvInternalFn>(
            GetProcAddress(dll, "CreateWebViewEnvironmentWithOptionsInternal"));
        if (!createEnv) {
            setLastError(QStringLiteral("WebView2 运行库版本不兼容。"));
            return false;
        }

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"DogSC_WebView2_OffscreenHost";
        RegisterClassExW(&wc);
        hostHwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"",
                                   WS_POPUP, -32000, -32000, 640, 240, nullptr, nullptr,
                                   wc.hInstance, nullptr);
        if (!hostHwnd) {
            setLastError(QStringLiteral("无法创建 WebView2 离屏宿主窗口。"));
            return false;
        }
        ShowWindow(hostHwnd, SW_SHOWNOACTIVATE);

        QString cacheRoot =
            QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if (cacheRoot.isEmpty())
            cacheRoot = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
        const DWORD currentPid = GetCurrentProcessId();
        const QString cacheParent = QDir(cacheRoot).filePath(QStringLiteral("WebView2Cache"));
        cleanupStaleWebView2ProfileDirs(cacheParent, currentPid);
        const QString userData =
            QDir(cacheParent).filePath(QStringLiteral("pid-%1").arg(currentPid));
        if (!QDir().mkpath(userData)) {
            setLastError(QStringLiteral("无法创建 WebView2 用户数据目录。"));
            return false;
        }
        {
            std::lock_guard lock(lifecycleMutex);
            userDataDir = userData;
        }

        struct EnvState {
            bool done = false;
            HRESULT hr = E_FAIL;
            ICoreWebView2Environment *env = nullptr;
            ~EnvState() {
                if (env)
                    env->Release();
            }
        };
        auto envState = std::make_shared<EnvState>();
        auto *envCb = new EnvCallback([envState](HRESULT hr, ICoreWebView2Environment *e) -> HRESULT {
            envState->hr = hr;
            if (SUCCEEDED(hr) && e) {
                envState->env = e;
                envState->env->AddRef();
            }
            envState->done = true;
            return S_OK;
        });
        // runtimeType = 0 selects the installed Evergreen WebView2 Runtime (msedgewebview2.exe).
        const HRESULT callHr = createEnv(true, 0, reinterpret_cast<LPCWSTR>(userData.utf16()),
                                         nullptr, envCb);
        envCb->Release();
        if (FAILED(callHr)) {
            setLastError(QStringLiteral("初始化 WebView2 环境失败 (0x%1)").arg(quint32(callHr), 0, 16));
            return false;
        }
        pumpUntil([&] { return envState->done; }, 6000);
        if (!envState->env || FAILED(envState->hr)) {
            setLastError(QStringLiteral("创建 WebView2 环境超时或失败 (0x%1)").arg(quint32(envState->hr), 0, 16));
            return false;
        }
        env = envState->env;
        env->AddRef();

        struct CtrlState {
            bool done = false;
            HRESULT hr = E_FAIL;
            ICoreWebView2Controller *ctrl = nullptr;
            ~CtrlState() {
                if (ctrl)
                    ctrl->Release();
            }
        };
        auto ctrlState = std::make_shared<CtrlState>();
        auto *ctrlCb = new CtrlCallback([ctrlState](HRESULT hr, ICoreWebView2Controller *c) -> HRESULT {
            ctrlState->hr = hr;
            if (SUCCEEDED(hr) && c) {
                ctrlState->ctrl = c;
                ctrlState->ctrl->AddRef();
            }
            ctrlState->done = true;
            return S_OK;
        });
        env->CreateCoreWebView2Controller(hostHwnd, ctrlCb);
        ctrlCb->Release();
        pumpUntil([&] { return ctrlState->done; }, 6000);
        if (!ctrlState->ctrl || FAILED(ctrlState->hr)) {
            setLastError(QStringLiteral("创建 WebView2 控制器失败 (0x%1)").arg(quint32(ctrlState->hr), 0, 16));
            return false;
        }
        ctrl = ctrlState->ctrl;
        ctrl->AddRef();

        ctrl->get_CoreWebView2(&webview);
        if (!webview) {
            setLastError(QStringLiteral("无法获取 ICoreWebView2 实例。"));
            return false;
        }
        // Enable true alpha-transparent background via ICoreWebView2Controller2.
        ICoreWebView2Controller2 *ctrl2 = nullptr;
        if (SUCCEEDED(ctrl->QueryInterface(kIID_ICoreWebView2Controller2,
                                           reinterpret_cast<void **>(&ctrl2))) &&
            ctrl2) {
            ctrl2->put_DefaultBackgroundColor(COREWEBVIEW2_COLOR{0, 0, 0, 0});
            ctrl2->Release();
        }
        ctrl->put_IsVisible(TRUE);
        cleanup.dismiss();
        return true;
    }

    QImage renderOnWorker(const Request &req) {
        if (!webview && !initOnWorkerThread())
            return {};
        const int w = std::clamp(req.width, 32, 2048);
        const int h = std::clamp(req.height, 24, 1536);
        if (w != currentW || h != currentH) {
            SetWindowPos(hostHwnd, nullptr, -32000, -32000, w, h,
                         SWP_NOACTIVATE | SWP_NOZORDER);
            ctrl->put_Bounds(RECT{0, 0, w, h});
            currentW = w;
            currentH = h;
        }

        if (loadedHtml != req.html) {
            const QString injectedHtml = WebView2HtmlRenderer::injectMotionRuntime(req.html);
            auto navDone = std::make_shared<bool>(false);
            EventRegistrationToken tok{};
            auto *navCb = new NavCallback([navDone](ICoreWebView2 *, IUnknown *) -> HRESULT {
                *navDone = true;
                return S_OK;
            });
            webview->add_NavigationCompleted(navCb, &tok);
            webview->NavigateToString(reinterpret_cast<LPCWSTR>(injectedHtml.utf16()));
            pumpUntil([&] { return *navDone; }, 4000);
            webview->remove_NavigationCompleted(tok);
            navCb->Release();
            loadedHtml = req.html;
            lastLocalTime = -1.0;
        }

        // Drive deterministic animation timeline via DogSCMotion / __dogscSetTime / CSS animations.
        // On backwards scrub or re-entry, revive finished/idle CSS animations cleanly.
        const bool reentered = lastLocalTime >= 0.0 && req.localTime < lastLocalTime - 0.05;
        lastLocalTime = req.localTime;
        const QString js = QStringLiteral(
                               "(function(){"
                               "try{"
                               "if(window.DogSCMotion && typeof window.DogSCMotion.__setClock==='function'){"
                               "window.DogSCMotion.__setClock(%1,%2,%3,%5);"
                               "}"
                               "if(typeof window.__dogscSetTime==='function'){"
                               "window.__dogscSetTime(%1,%2,%3,%5);"
                               "}else if(typeof window.render==='function'){"
                               "window.render(%1,%2,%3);"
                               "}else if(document.getAnimations){"
                               "document.getAnimations().forEach(function(a){"
                               "if(a.playState==='finished'||a.playState==='idle'){a.play();}"
                               "a.pause();a.currentTime=%4;});"
                               "}}catch(e){}return 1;})();")
                               .arg(req.localTime, 0, 'f', 4)
                               .arg(req.progress, 0, 'f', 4)
                               .arg(req.duration, 0, 'f', 4)
                               .arg(req.localTime * 1000.0, 0, 'f', 2)
                               .arg(reentered ? QStringLiteral("true") : QStringLiteral("false"));
        auto scriptDone = std::make_shared<bool>(false);
        auto *scCb = new ScriptCallback([scriptDone](HRESULT, LPCWSTR) -> HRESULT {
            *scriptDone = true;
            return S_OK;
        });
        webview->ExecuteScript(reinterpret_cast<LPCWSTR>(js.utf16()), scCb);
        scCb->Release();
        pumpUntil([&] { return *scriptDone; }, 1200);

        IStream *stream = nullptr;
        if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) || !stream)
            return {};
        struct CapState {
            bool done = false;
            HRESULT hr = E_FAIL;
        };
        auto capState = std::make_shared<CapState>();
        auto *capCb = new CaptureCallback([capState](HRESULT hr) -> HRESULT {
            capState->hr = hr;
            capState->done = true;
            return S_OK;
        });
        webview->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, stream, capCb);
        capCb->Release();
        pumpUntil([&] { return capState->done; }, 2500);

        QImage result;
        if (capState->done && SUCCEEDED(capState->hr)) {
            HGLOBAL hg = nullptr;
            if (SUCCEEDED(GetHGlobalFromStream(stream, &hg)) && hg) {
                STATSTG st{};
                stream->Stat(&st, STATFLAG_NONAME);
                const auto size = qsizetype(st.cbSize.QuadPart);
                if (size > 0) {
                    if (void *ptr = GlobalLock(hg)) {
                        QImage decoded;
                        if (decoded.loadFromData(static_cast<const uchar *>(ptr), int(size), "PNG")) {
                            result = decoded.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                        }
                        GlobalUnlock(hg);
                    }
                }
            }
        }
        stream->Release();
        return result;
    }

    void cleanupOnWorker() {
        if (ctrl) {
            ctrl->Close();
            ctrl->Release();
            ctrl = nullptr;
        }
        if (webview) {
            webview->Release();
            webview = nullptr;
        }
        if (env) {
            env->Release();
            env = nullptr;
        }
        if (hostHwnd) {
            DestroyWindow(hostHwnd);
            hostHwnd = nullptr;
        }
        loadedHtml.clear();
        lastLocalTime = -1.0;
        // Intentionally do not FreeLibrary(EmbeddedBrowserWebView.dll): Chromium COM worker
        // threads may still unwind asynchronously after ICoreWebView2Controller::Close().
        dll = nullptr;
    }

    void runWorkerLoop() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        workerThreadId.store(GetCurrentThreadId());
        MSG msg{};
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE); // create thread message queue
        started.store(true);

        while (!shuttingDown.load()) {
            std::shared_ptr<Request> req;
            {
                std::lock_guard lock(queueMutex);
                if (!queue.empty()) {
                    req = queue.front();
                    queue.pop_front();
                }
            }
            if (req) {
                QImage img = renderOnWorker(*req);
                if (req->asyncWarm) {
                    if (!img.isNull() && req->onComplete)
                        req->onComplete(req->cacheKey, img);
                    std::lock_guard lock(queueMutex);
                    inFlightWarmKeys.erase(req->cacheKey.toStdString());
                    continue;
                }
                {
                    std::lock_guard lock(req->mutex);
                    req->result = std::move(img);
                    req->done = true;
                }
                req->cv.notify_all();
                continue;
            }
            if (shuttingDown.load())
                break;
            const BOOL r = GetMessageW(&msg, nullptr, 0, 0);
            if (r <= 0 || msg.message == kMsgShutdown || msg.message == WM_QUIT ||
                shuttingDown.load())
                break;
            if (msg.message != kMsgRenderTask) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }

        // Wake any callers still waiting in render() during shutdown.
        {
            std::deque<std::shared_ptr<Request>> pending;
            {
                std::lock_guard lock(queueMutex);
                pending.swap(queue);
                inFlightWarmKeys.clear();
            }
            for (auto &req : pending) {
                {
                    std::lock_guard lock(req->mutex);
                    req->done = true;
                }
                req->cv.notify_all();
            }
        }

        cleanupOnWorker();
        CoUninitialize();
    }

    bool ensureStarted() {
        std::lock_guard lock(lifecycleMutex);
        if (shuttingDown.load())
            return false;
        if (worker.joinable())
            return true;
        started.store(false);
        worker = std::thread([this] { runWorkerLoop(); });
        while (!started.load())
            Sleep(2);
        return true;
    }
};

WebView2HtmlRenderer::WebView2HtmlRenderer() : m_impl(std::make_unique<Impl>()) {}
WebView2HtmlRenderer::~WebView2HtmlRenderer() { shutdown(); }

WebView2HtmlRenderer &WebView2HtmlRenderer::shared() {
    static WebView2HtmlRenderer instance;
    return instance;
}

bool WebView2HtmlRenderer::isRuntimeAvailable() {
    return !findEmbeddedBrowserDll().isEmpty();
}

QString WebView2HtmlRenderer::runtimeVersion() {
    QString ver;
    findEmbeddedBrowserDll(&ver);
    return ver;
}

QString WebView2HtmlRenderer::runtimeDllPath() {
    return findEmbeddedBrowserDll();
}

QString WebView2HtmlRenderer::missingRuntimeHint() {
    return QStringLiteral(
        "未检测到 Microsoft Edge WebView2 Runtime，请安装后启用自定义 HTML/CSS/JS 动效。");
}

QString WebView2HtmlRenderer::downloadUrl() {
    return QStringLiteral("https://go.microsoft.com/fwlink/p/?LinkId=2124703");
}

QString WebView2HtmlRenderer::defaultSampleHtml(const QString &title, const QString &subtitle) {
    const QString safeTitle = title.toHtmlEscaped();
    const QString safeSub = subtitle.toHtmlEscaped();
    return QStringLiteral(
               "<!DOCTYPE html><html><head><meta charset='utf-8'><style>"
               ":root{--accent:#38BDF8;--accent-end:#A855F7;--surface:rgba(15,23,42,0.92);--ink:#F8FAFC;}"
               "html,body{margin:0;padding:0;width:100vw;height:100vh;background:transparent;"
               "overflow:hidden;font-family:'Microsoft YaHei UI','Segoe UI',sans-serif;}"
               ".card{box-sizing:border-box;width:calc(100vw - 8px);height:calc(100vh - 8px);"
               "margin:4px;padding:14px 20px;border-radius:16px;"
               "background:linear-gradient(135deg,var(--surface),rgba(30,41,59,0.88));"
               "border:1.5px solid var(--accent);display:flex;flex-direction:column;"
               "justify-content:center;gap:4px;position:relative;overflow:hidden;}"
               ".bar{position:absolute;left:0;top:0;bottom:0;width:6px;"
               "background:linear-gradient(180deg,var(--accent),var(--accent-end));}"
               ".title{color:var(--ink);font-size:26px;font-weight:700;padding-left:10px;}"
               ".sub{color:rgba(226,232,240,0.78);font-size:15px;padding-left:10px;}"
               ".prog{position:absolute;left:14px;right:14px;bottom:8px;height:3px;border-radius:2px;"
               "background:rgba(255,255,255,0.12);}"
               ".prog-fill{height:100%%;width:100%%;border-radius:2px;"
               "background:linear-gradient(90deg,var(--accent),var(--accent-end));transform-origin:left center;}"
               "</style></head><body>"
               "<div class='card'><div class='bar'></div>"
               "<div class='title' data-dogsc-text='title'>%1</div>"
               "<div class='sub' data-dogsc-text='subtitle'>%2</div>"
               "<div class='prog'><div id='pf' class='prog-fill'></div></div></div>"
               "<script>window.__dogscSetTime=function(t,p,d){"
               "var el=document.getElementById('pf');"
               "if(el){var r=d>0?Math.min(Math.max(t/d,0),1):p;el.style.transform='scaleX('+r+')';}"
               "};</script></body></html>")
        .arg(safeTitle, safeSub);
}

QString WebView2HtmlRenderer::loadMotionRuntimeScript() {
    static const QString cached = [] {
        QStringList candidates;
        const QString appDir = QCoreApplication::applicationDirPath();
        if (!appDir.isEmpty())
            candidates << QDir(appDir).filePath(QStringLiteral("resources/agent/DogSCMotion.js"));
        candidates << QDir::current().filePath(QStringLiteral("resources/agent/DogSCMotion.js"));
#ifdef DOGSC_SOURCE_DIR
        candidates << QDir(QStringLiteral(DOGSC_SOURCE_DIR))
                          .filePath(QStringLiteral("resources/agent/DogSCMotion.js"));
#endif
        for (const QString &path : candidates) {
            QFile f(path);
            if (f.exists() && f.open(QIODevice::ReadOnly)) {
                const QString body = QString::fromUtf8(f.readAll());
                if (!body.trimmed().isEmpty())
                    return body;
            }
        }
        return QStringLiteral(
            "window.DogSCMotion=window.DogSCMotion||{clock:{time:0,progress:0,duration:0,reentered:false},"
            "__setClock:function(t,p,d,r){this.clock={time:t,progress:p,duration:d,reentered:!!r};}};");
    }();
    return cached;
}

QString WebView2HtmlRenderer::injectMotionRuntime(const QString &html) {
    if (html.trimmed().isEmpty())
        return html;
    if (html.contains(QLatin1String("__DOGSC_MOTION_RUNTIME_INJECTED__")))
        return html;
    const QString runtime = loadMotionRuntimeScript();
    const QString bridge = QStringLiteral(
        "\n;(function(){/*__DOGSC_MOTION_RUNTIME_INJECTED__*/"
        "if(typeof DogSCMotion!=='undefined'&&!window.DogSCMotion){window.DogSCMotion=DogSCMotion;}"
        "window.DogSCMotion=window.DogSCMotion||{};"
        "window.DogSCMotion.clock=window.DogSCMotion.clock||{time:0,progress:0,duration:0,reentered:false};"
        "window.DogSCMotion.__setClock=function(t,p,d,r){this.clock={time:t,progress:p,duration:d,reentered:!!r};};"
        "})();\n");
    const QString tag = QStringLiteral("<script>") + runtime + bridge + QStringLiteral("</script>");
    static const QRegularExpression headRe(QStringLiteral("<head\\b[^>]*>"),
                                           QRegularExpression::CaseInsensitiveOption);
    const auto m = headRe.match(html);
    if (m.hasMatch()) {
        QString out = html;
        out.insert(m.capturedEnd(), tag);
        return out;
    }
    return tag + html;
}

QString WebView2HtmlRenderer::makeCacheKey(const QString &html, int width, int height,
                                           double localTime, double fpsBucket,
                                           double playbackRate) {
    const double fps = std::clamp(fpsBucket, 1.0, 240.0);
    const qint64 bucket = qRound64(std::max(0.0, localTime) * fps);
    const double safeRate =
        (std::isfinite(playbackRate) && playbackRate > 0.0) ? playbackRate : 1.0;
    const QByteArray digest =
        QCryptographicHash::hash(html.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QStringLiteral("%1|%2x%3|%4|%5")
        .arg(QString::fromLatin1(digest.left(24)))
        .arg(width)
        .arg(height)
        .arg(bucket)
        .arg(QString::number(safeRate, 'f', 3));
}

void WebView2HtmlRenderer::setDiskCacheDirectory(const QString &cacheRootDir,
                                                 const QString &projectTag) {
    std::lock_guard lock(m_impl->cacheMutex);
    m_impl->diskCacheRoot = cacheRootDir.trimmed();
    m_impl->diskProjectTag = projectTag.trimmed();
}

QString WebView2HtmlRenderer::diskCacheDirectory() const {
    std::lock_guard lock(m_impl->cacheMutex);
    return m_impl->diskCacheRoot;
}

QImage WebView2HtmlRenderer::getCachedFrame(const QString &key) {
    const std::string stdKey = key.toStdString();
    std::lock_guard lock(m_impl->cacheMutex);
    auto it = m_impl->cacheIndex.find(stdKey);
    if (it == m_impl->cacheIndex.end()) {
        ++m_impl->cacheMisses;
        return {};
    }
    m_impl->cacheLru.splice(m_impl->cacheLru.begin(), m_impl->cacheLru, it->second);
    ++m_impl->cacheHits;
    return it->second->image;
}

void WebView2HtmlRenderer::putCachedFrame(const QString &key, const QImage &image) {
    if (key.isEmpty() || image.isNull())
        return;
    const size_t imgBytes = size_t(std::max<qsizetype>(image.sizeInBytes(), 1));
    const std::string stdKey = key.toStdString();
    std::lock_guard lock(m_impl->cacheMutex);
    if (imgBytes > m_impl->cacheMaxBytes)
        return;
    auto existing = m_impl->cacheIndex.find(stdKey);
    if (existing != m_impl->cacheIndex.end()) {
        m_impl->cacheBytes -= existing->second->bytes;
        m_impl->cacheLru.erase(existing->second);
        m_impl->cacheIndex.erase(existing);
    }
    while (!m_impl->cacheLru.empty() && m_impl->cacheBytes + imgBytes > m_impl->cacheMaxBytes) {
        const auto &oldest = m_impl->cacheLru.back();
        m_impl->cacheBytes -= oldest.bytes;
        m_impl->cacheIndex.erase(oldest.key);
        m_impl->cacheLru.pop_back();
        ++m_impl->cacheEvictions;
    }
    m_impl->cacheLru.push_front(Impl::CacheEntry{stdKey, image, imgBytes});
    m_impl->cacheIndex[stdKey] = m_impl->cacheLru.begin();
    m_impl->cacheBytes += imgBytes;
}

void WebView2HtmlRenderer::clearCache() {
    std::lock_guard lock(m_impl->cacheMutex);
    m_impl->cacheLru.clear();
    m_impl->cacheIndex.clear();
    m_impl->cacheBytes = 0;
}

void WebView2HtmlRenderer::setMaxCacheBytes(size_t maxBytes) {
    std::lock_guard lock(m_impl->cacheMutex);
    m_impl->cacheMaxBytes = std::max<size_t>(maxBytes, 1024);
    while (!m_impl->cacheLru.empty() && m_impl->cacheBytes > m_impl->cacheMaxBytes) {
        const auto &oldest = m_impl->cacheLru.back();
        m_impl->cacheBytes -= oldest.bytes;
        m_impl->cacheIndex.erase(oldest.key);
        m_impl->cacheLru.pop_back();
        ++m_impl->cacheEvictions;
    }
}

WebView2HtmlRenderer::CacheStats WebView2HtmlRenderer::cacheStats() const {
    std::lock_guard lock(m_impl->cacheMutex);
    return CacheStats{m_impl->cacheLru.size(), m_impl->cacheBytes, m_impl->cacheMaxBytes,
                      m_impl->cacheHits,       m_impl->cacheMisses, m_impl->cacheEvictions};
}

QImage WebView2HtmlRenderer::render(const QString &html, int width, int height, double localTime,
                                    double progress, double duration, int timeoutMs,
                                    double playbackRate) {
    if (html.trimmed().isEmpty())
        return {};
    const QString cacheKey = makeCacheKey(html, width, height, localTime, 60.0, playbackRate);
    if (QImage cached = getCachedFrame(cacheKey); !cached.isNull())
        return cached;
    QString diskPath;
    QString projectTag;
    {
        std::lock_guard lock(m_impl->cacheMutex);
        if (!m_impl->diskCacheRoot.isEmpty()) {
            const QByteArray fp =
                QCryptographicHash::hash(cacheKey.toUtf8(), QCryptographicHash::Sha256).toHex();
            diskPath = QDir(m_impl->diskCacheRoot)
                           .filePath(QStringLiteral("motion/") + QString::fromLatin1(fp) +
                                     QStringLiteral(".dmotion"));
            projectTag = m_impl->diskProjectTag;
        }
    }
    if (!diskPath.isEmpty() && QFileInfo::exists(diskPath)) {
        QImage diskImg(diskPath, "PNG");
        if (!diskImg.isNull()) {
            diskImg = diskImg.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            putCachedFrame(cacheKey, diskImg);
            return diskImg;
        }
    }
    if (qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST") || !isRuntimeAvailable())
        return {};
    if (!m_impl->ensureStarted())
        return {};
    auto req = std::make_shared<Impl::Request>();
    req->html = html;
    req->width = width;
    req->height = height;
    req->localTime = localTime;
    req->progress = progress;
    req->duration = duration;
    {
        std::lock_guard lock(m_impl->queueMutex);
        if (m_impl->shuttingDown.load())
            return {};
        m_impl->queue.push_back(req);
    }
    const DWORD tid = m_impl->workerThreadId.load();
    if (tid != 0)
        PostThreadMessageW(tid, kMsgRenderTask, 0, 0);

    std::unique_lock lock(req->mutex);
    if (!req->cv.wait_for(lock, std::chrono::milliseconds(std::max(timeoutMs, 500)),
                          [&] { return req->done; })) {
        return {};
    }
    if (!req->result.isNull()) {
        putCachedFrame(cacheKey, req->result);
        if (!diskPath.isEmpty()) {
            if (QDir().mkpath(QFileInfo(diskPath).absolutePath())) {
                QSaveFile imgOut(diskPath);
                imgOut.setDirectWriteFallback(false);
                if (imgOut.open(QIODevice::WriteOnly) && req->result.save(&imgOut, "PNG") &&
                    imgOut.commit()) {
                    if (!projectTag.isEmpty()) {
                        QSaveFile meta(diskPath + QStringLiteral(".meta"));
                        meta.setDirectWriteFallback(false);
                        const QByteArray tagBytes = projectTag.toUtf8();
                        if (meta.open(QIODevice::WriteOnly) &&
                            meta.write(tagBytes) == tagBytes.size()) {
                            meta.commit();
                        }
                    }
                }
            }
        }
    }
    return req->result;
}

QImage WebView2HtmlRenderer::tryGetCached(const QString &html, int width, int height,
                                          double localTime, double playbackRate) {
    if (html.trimmed().isEmpty())
        return {};
    const QString cacheKey = makeCacheKey(html, width, height, localTime, 60.0, playbackRate);
    if (QImage cached = getCachedFrame(cacheKey); !cached.isNull())
        return cached;
    QString diskPath;
    {
        std::lock_guard lock(m_impl->cacheMutex);
        if (!m_impl->diskCacheRoot.isEmpty()) {
            const QByteArray fp =
                QCryptographicHash::hash(cacheKey.toUtf8(), QCryptographicHash::Sha256).toHex();
            diskPath = QDir(m_impl->diskCacheRoot)
                           .filePath(QStringLiteral("motion/") + QString::fromLatin1(fp) +
                                     QStringLiteral(".dmotion"));
        }
    }
    if (!diskPath.isEmpty() && QFileInfo::exists(diskPath)) {
        QImage diskImg(diskPath, "PNG");
        if (!diskImg.isNull()) {
            diskImg = diskImg.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            putCachedFrame(cacheKey, diskImg);
            return diskImg;
        }
    }
    return {};
}

void WebView2HtmlRenderer::warmAsync(const QString &html, int width, int height, double localTime,
                                     double progress, double duration, double playbackRate) {
    if (html.trimmed().isEmpty())
        return;
    const QString cacheKey = makeCacheKey(html, width, height, localTime, 60.0, playbackRate);
    if (!getCachedFrame(cacheKey).isNull())
        return;
    if (qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST") || !isRuntimeAvailable())
        return;
    if (!m_impl->ensureStarted())
        return;
    const std::string keyUtf8 = cacheKey.toStdString();
    auto req = std::make_shared<Impl::Request>();
    req->html = html;
    req->width = width;
    req->height = height;
    req->localTime = localTime;
    req->progress = progress;
    req->duration = duration;
    req->cacheKey = cacheKey;
    req->asyncWarm = true;
    req->onComplete = [this](const QString &key, const QImage &img) {
        putCachedFrame(key, img);
    };
    {
        std::lock_guard lock(m_impl->queueMutex);
        if (m_impl->shuttingDown.load() || m_impl->inFlightWarmKeys.count(keyUtf8) > 0 ||
            m_impl->queue.size() >= 8)
            return;
        m_impl->inFlightWarmKeys.insert(keyUtf8);
        m_impl->queue.push_back(std::move(req));
    }
    const DWORD tid = m_impl->workerThreadId.load();
    if (tid != 0)
        PostThreadMessageW(tid, kMsgRenderTask, 0, 0);
}

QString WebView2HtmlRenderer::lastError() const {
    std::lock_guard lock(m_impl->errMutex);
    return m_impl->lastError;
}

void WebView2HtmlRenderer::shutdown() {
    if (!m_impl)
        return;
    std::thread toJoin;
    {
        std::lock_guard lock(m_impl->lifecycleMutex);
        if (!m_impl->worker.joinable())
            return;
        m_impl->shuttingDown.store(true);
        const DWORD tid = m_impl->workerThreadId.load();
        if (tid != 0) {
            PostThreadMessageW(tid, kMsgShutdown, 0, 0);
            PostThreadMessageW(tid, WM_QUIT, 0, 0);
        }
        toJoin = std::move(m_impl->worker);
    }
    if (toJoin.joinable())
        toJoin.join();
    m_impl->workerThreadId.store(0);
    QString profileDir;
    {
        std::lock_guard lock(m_impl->lifecycleMutex);
        profileDir = std::move(m_impl->userDataDir);
    }
    if (!profileDir.isEmpty()) {
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (!QFileInfo::exists(profileDir) || QDir(profileDir).removeRecursively())
                break;
            Sleep(50);
        }
    }
}

} // namespace dogsc
