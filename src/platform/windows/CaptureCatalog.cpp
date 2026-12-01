#include "CaptureCatalog.h"
#include <QCollator>
#include <QFileInfo>
#include <QDir>
#include <QHash>
#include <QMutex>
#include <QRegularExpression>
#include <QStorageInfo>
#include <windows.h>


#include <dwmapi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mmdeviceapi.h>
#include <winrt/base.h>
namespace dogsc::CaptureCatalog {
namespace {
// PKEY_Device_FriendlyName (functiondiscoverykeys_devpkey.h needs the full Windows headers).
const PROPERTYKEY deviceFriendlyName{
    {0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
void ensureApartment() {
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (const winrt::hresult_error &) {
        // Already initialized (the GUI thread is STA): fine for these calls.
    }
}
std::optional<QRect> visibleFrame(HWND hwnd) {
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return std::nullopt;
    BOOL cloaked = FALSE;
    DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    if (cloaked) return std::nullopt;
    RECT rect{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect))))
        GetWindowRect(hwnd, &rect);
    if (rect.right - rect.left < 2 || rect.bottom - rect.top < 2) return std::nullopt;
    return QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
}

// The product name an executable describes itself with ("记事本"), which is
// what the original shows as the application name; the file name otherwise.
QString applicationDisplayName(const QString &path) {
    static QMutex mutex;
    static QHash<QString, QString> cache;
    QMutexLocker lock(&mutex);
    if (const auto cached = cache.constFind(path); cached != cache.constEnd()) return *cached;
    QString name;
    const std::wstring file = path.toStdWString();
    DWORD handle = 0;
    if (const DWORD size = GetFileVersionInfoSizeW(file.c_str(), &handle); size > 0) {
        QByteArray data(int(size), Qt::Uninitialized);
        struct Translation {
            WORD language, codePage;
        } *translations = nullptr;
        UINT length = 0;
        if (GetFileVersionInfoW(file.c_str(), 0, size, data.data()) &&
            VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation",
                           reinterpret_cast<void **>(&translations), &length) &&
            length >= sizeof(Translation)) {
            const auto key = QStringLiteral("\\StringFileInfo\\%1%2\\FileDescription")
                                 .arg(translations[0].language, 4, 16, QLatin1Char('0'))
                                 .arg(translations[0].codePage, 4, 16, QLatin1Char('0'))
                                 .toStdWString();
            wchar_t *value = nullptr;
            UINT valueLength = 0;
            if (VerQueryValueW(data.data(), key.c_str(), reinterpret_cast<void **>(&value),
                               &valueLength) &&
                valueLength > 1)
                name = QString::fromWCharArray(value).trimmed();
        }
    }
    if (name.isEmpty()) name = QFileInfo(path).completeBaseName();
    cache.insert(path, name);
    return name;
}

std::optional<CaptureWindowInfo> describe(HWND hwnd) {
    if (GetWindow(hwnd, GW_OWNER)) return std::nullopt;
    const auto frame = visibleFrame(hwnd);
    if (!frame) return std::nullopt;
    wchar_t title[512]{};
    if (GetWindowTextW(hwnd, title, 512) == 0) return std::nullopt;
    CaptureWindowInfo info;
    info.id = quint32(quintptr(hwnd));
    info.title = QString::fromWCharArray(title);
    info.frame = *frame;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    info.processId = pid;
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH]{};
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(process, 0, path, &size)) {
            info.applicationIdentifier = QString::fromWCharArray(path, int(size));
            info.applicationName = applicationDisplayName(info.applicationIdentifier);
        }
        CloseHandle(process);
    }
    if (info.applicationName.isEmpty()) info.applicationName = QStringLiteral("应用窗口");
    return info;
}
} // namespace

QVector<CaptureDisplayInfo> displays() {
    QVector<CaptureDisplayInfo> result;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM opaque) -> BOOL {
            MONITORINFOEXW info{};
            info.cbSize = sizeof(info);
            GetMonitorInfoW(monitor, &info);
            const QString device = QString::fromWCharArray(info.szDevice);
            const auto match = QRegularExpression(QStringLiteral("DISPLAY(\\d+)$")).match(device);
            if (!match.hasMatch()) return TRUE;
            CaptureDisplayInfo display;
            display.id = match.captured(1).toUInt();
            const RECT &r = info.rcMonitor;
            display.frame = QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
            display.isPrimary = info.dwFlags & MONITORINFOF_PRIMARY;
            DEVMODEW mode{};
            mode.dmSize = sizeof(mode);
            display.pixelSize = EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode)
                                    ? QSize(int(mode.dmPelsWidth), int(mode.dmPelsHeight))
                                    : display.frame.size();
            if (mode.dmDisplayFrequency > 1) display.refreshRate = int(mode.dmDisplayFrequency);
            DISPLAY_DEVICEW adapter{};
            adapter.cb = sizeof(adapter);
            const QString model = EnumDisplayDevicesW(info.szDevice, 0, &adapter, 0)
                                      ? QString::fromWCharArray(adapter.DeviceString)
                                      : QString();
            display.name = (model.isEmpty() ? QStringLiteral("显示器 %1").arg(display.id) : model) +
                           QStringLiteral(" · %1 × %2")
                               .arg(display.pixelSize.width())
                               .arg(display.pixelSize.height());
            reinterpret_cast<QVector<CaptureDisplayInfo> *>(opaque)->append(display);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&result));
    std::stable_sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
        return a.isPrimary != b.isPrimary ? a.isPrimary : a.id < b.id;
    });
    return result;
}

QVector<CaptureWindowInfo> windows() {
    QVector<CaptureWindowInfo> result;
    EnumWindows(
        [](HWND hwnd, LPARAM opaque) -> BOOL {
            auto info = describe(hwnd);
            // Like the original: nothing smaller than 160 × 100, never our own.
            if (info && info->processId != GetCurrentProcessId() && info->frame.width() >= 160 &&
                info->frame.height() >= 100)
                reinterpret_cast<QVector<CaptureWindowInfo> *>(opaque)->append(*info);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&result));
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    const auto label = [](const CaptureWindowInfo &w) {
        return w.title.isEmpty() ? w.applicationName : w.applicationName + QStringLiteral(" · ") + w.title;
    };
    std::stable_sort(result.begin(), result.end(), [&](const auto &a, const auto &b) {
        return collator.compare(label(a), label(b)) < 0;
    });
    return result;
}

std::optional<quint32> frontmostWindowAt(const QPoint &point) {
    // EnumWindows walks the z-order front to back. The first ordinary window
    // under the point is the answer, even when the catalog later rejects it:
    // a click never falls through to a window hidden behind another.
    struct Search {
        POINT point;
        std::optional<quint32> found;
    } search{{point.x(), point.y()}, std::nullopt};
    EnumWindows(
        [](HWND hwnd, LPARAM opaque) -> BOOL {
            auto &search = *reinterpret_cast<Search *>(opaque);
            const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            // Always-on-top bands (taskbar, overlays) and click-through layers
            // sit outside the ordinary window layer the original walks.
            if (exStyle & (WS_EX_TOPMOST | WS_EX_TRANSPARENT)) return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (pid == GetCurrentProcessId()) return TRUE;
            if (exStyle & WS_EX_LAYERED) {
                BYTE alpha = 255;
                DWORD flags = 0;
                if (GetLayeredWindowAttributes(hwnd, nullptr, &alpha, &flags) && (flags & LWA_ALPHA) &&
                    alpha < 3)
                    return TRUE;
            }
            const auto frame = visibleFrame(hwnd);
            if (!frame || !frame->contains(QPoint(search.point.x, search.point.y))) return TRUE;
            search.found = quint32(quintptr(hwnd));
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&search));
    return search.found;
}

std::optional<QRect> windowFrame(quint32 id) {
    const auto hwnd = reinterpret_cast<HWND>(quintptr(id));
    return id && IsWindow(hwnd) ? visibleFrame(hwnd) : std::nullopt;
}

std::optional<CaptureWindowInfo> window(quint32 id) {
    const auto hwnd = reinterpret_cast<HWND>(quintptr(id));
    return id && IsWindow(hwnd) ? describe(hwnd) : std::nullopt;
}

std::optional<CaptureDisplayInfo> display(std::optional<quint32> id) {
    for (const auto &candidate : displays())
        if (id ? candidate.id == *id : candidate.isPrimary) return candidate;
    return std::nullopt;
}

QRectF pointerCaptureFrame(const CaptureConfiguration &configuration) {
    auto screenFrame = [&] {
        const auto resolved = display(configuration.displayId);
        if (!resolved)
            throw RecordingPlanError(configuration.displayId
                                         ? RecordingPlanError::Kind::displayUnavailable
                                         : RecordingPlanError::Kind::invalidDisplay);
        return QRectF(resolved->frame);
    };
    switch (configuration.source) {
    case CaptureSource::display:
        return screenFrame();
    case CaptureSource::area: {
        const QRectF screen = screenFrame();
        if (!configuration.area) return screen;
        // Normalized areas are top-left based, like Windows screen space.
        const NormalizedRect area = configuration.area->constrained();
        return {screen.x() + area.x * screen.width(), screen.y() + area.y * screen.height(),
                area.width * screen.width(), area.height * screen.height()};
    }
    case CaptureSource::window: {
        const auto live = configuration.windowId ? window(*configuration.windowId) : std::nullopt;
        if (!live) throw RecordingPlanError(RecordingPlanError::Kind::windowUnavailable);
        // Re-read geometry for every run: the catalog entry may be minutes old.
        return QRectF(live->frame);
    }
    case CaptureSource::device:
        return {};
    }
    return {};
}

CaptureReadiness readiness(int targetFrameRate, CaptureCodec codec,
                           std::optional<quint32> displayId, const QString &workingFolder) {
    const auto resolved = display(displayId);
    // Walk to an existing ancestor on first launch.
    QString directory = QDir::cleanPath(QDir(workingFolder).absolutePath());
    while (!QDir(directory).exists()) {
        const QString parent = QFileInfo(directory).absolutePath();
        if (parent == directory) break;
        directory = parent;
    }
    const QStorageInfo storage(directory);
    std::optional<qint64> available;
    if (storage.isValid() && storage.isReady()) available = storage.bytesAvailable();
    return CaptureReadiness::make(resolved ? resolved->pixelSize : QSize(1920, 1080),
                                  resolved ? resolved->refreshRate : 60, targetFrameRate, codec,
                                  available);
}

QVector<CaptureInputDeviceInfo> cameras() {
    QVector<CaptureInputDeviceInfo> result;
    ensureApartment();
    if (FAILED(MFStartup(MF_VERSION))) return result;
    winrt::com_ptr<IMFAttributes> attributes;
    if (SUCCEEDED(MFCreateAttributes(attributes.put(), 1)) &&
        SUCCEEDED(attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                                      MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID))) {
        IMFActivate **devices = nullptr;
        UINT32 count = 0;
        if (SUCCEEDED(MFEnumDeviceSources(attributes.get(), &devices, &count))) {
            for (UINT32 i = 0; i < count; ++i) {
                wchar_t *name = nullptr, *link = nullptr;
                UINT32 length = 0;
                if (SUCCEEDED(devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME,
                                                             &name, &length)) &&
                    SUCCEEDED(devices[i]->GetAllocatedString(
                        MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &link, &length)))
                    result.append({QString::fromWCharArray(link), QString::fromWCharArray(name),
                                   i == 0});
                CoTaskMemFree(name);
                CoTaskMemFree(link);
                devices[i]->Release();
            }
            CoTaskMemFree(devices);
        }
    }
    MFShutdown();
    return result;
}

QVector<CaptureInputDeviceInfo> microphones() {
    QVector<CaptureInputDeviceInfo> result;
    ensureApartment();
    winrt::com_ptr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), enumerator.put_void())))
        return result;
    QString defaultId;
    winrt::com_ptr<IMMDevice> fallback;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, fallback.put()))) {
        wchar_t *id = nullptr;
        if (SUCCEEDED(fallback->GetId(&id))) defaultId = QString::fromWCharArray(id);
        CoTaskMemFree(id);
    }
    winrt::com_ptr<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, collection.put())))
        return result;
    UINT count = 0;
    collection->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        winrt::com_ptr<IMMDevice> device;
        if (FAILED(collection->Item(i, device.put()))) continue;
        wchar_t *id = nullptr;
        if (FAILED(device->GetId(&id))) continue;
        CaptureInputDeviceInfo info{QString::fromWCharArray(id), {}, false};
        CoTaskMemFree(id);
        info.isDefault = info.id == defaultId;
        winrt::com_ptr<IPropertyStore> properties;
        if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, properties.put()))) {
            PROPVARIANT name;
            PropVariantInit(&name);
            if (SUCCEEDED(properties->GetValue(deviceFriendlyName, &name)) &&
                name.vt == VT_LPWSTR)
                info.name = QString::fromWCharArray(name.pwszVal);
            PropVariantClear(&name);
        }
        result.append(info);
    }
    std::stable_sort(result.begin(), result.end(),
                     [](const auto &a, const auto &b) { return a.isDefault > b.isDefault; });
    return result;
}
} // namespace dogsc::CaptureCatalog
