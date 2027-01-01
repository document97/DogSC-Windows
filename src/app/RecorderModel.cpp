#include "RecorderModel.h"
#include "AppDialog.h"
#include "AppLocalization.h"
#include "editor/AppPreferences.h"
#include "editor/EditorExport.h"
#include "export/DirectExportPipeline.h"
#include "platform/windows/VideoReader.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <QtGui/qscreen_platform.h>
#include <windows.h>
namespace dogsc {
namespace {
QString sourceName(CaptureSource source) {
    switch (source) {
    case CaptureSource::display:
        return QStringLiteral("display");
    case CaptureSource::window:
        return QStringLiteral("window");
    case CaptureSource::area:
        return QStringLiteral("area");
    case CaptureSource::device:
        return QStringLiteral("device");
    case CaptureSource::cameraOnly:
        return QStringLiteral("cameraOnly");
    }
    return {};
}

std::optional<CaptureSource> sourceNamed(const QString &name) {
    for (auto source : {CaptureSource::display, CaptureSource::window, CaptureSource::area})
        if (sourceName(source) == name)
            return source;
    return std::nullopt;
}

QString describe(const std::exception_ptr &error) {
    try {
        std::rethrow_exception(error);
    } catch (const std::exception &e) {
        return QString::fromUtf8(e.what());
    } catch (...) {
        return QStringLiteral("未知错误");
    }
}

QVariantList deviceList(const QVector<CaptureInputDeviceInfo> &devices) {
    QVariantList result;
    for (const auto &device : devices)
        result << QVariantMap{{"id", device.id}, {"name", device.name}, {"isDefault", device.isDefault}};
    return result;
}

std::optional<CaptureInputDeviceInfo> deviceWithId(const QVector<CaptureInputDeviceInfo> &devices,
                                                   const std::optional<QString> &id) {
    if (!id)
        return std::nullopt;
    for (const auto &device : devices)
        if (device.id == *id)
            return device;
    return std::nullopt;
}

QString resolutionLimitName(CaptureResolutionLimit limit) {
    switch (limit) {
    case CaptureResolutionLimit::native:
        return QStringLiteral("原始分辨率");
    case CaptureResolutionLimit::uhd:
        return QStringLiteral("最高 4K");
    case CaptureResolutionLimit::fullHD:
        return QStringLiteral("最高 1080p");
    }
    return {};
}

QString codecName(CaptureCodec codec) {
    return codec == CaptureCodec::h264 ? QStringLiteral("H.264") : QStringLiteral("HEVC");
}

QString stageTitle(RecorderTransitionStage stage) {
    switch (stage) {
    case RecorderTransitionStage::idle:
        return QStringLiteral("正在处理…");
    case RecorderTransitionStage::checkingPermissions:
        return QStringLiteral("正在检查设备与权限…");
    case RecorderTransitionStage::creatingProject:
        return QStringLiteral("正在创建录制项目…");
    case RecorderTransitionStage::startingCamera:
        return QStringLiteral("正在启动摄像头…");
    case RecorderTransitionStage::startingMicrophone:
        return QStringLiteral("正在启动麦克风…");
    case RecorderTransitionStage::startingPrimaryCapture:
        return QStringLiteral("正在等待首个屏幕帧…");
    case RecorderTransitionStage::aligningTimeline:
        return QStringLiteral("正在对齐各轨时间轴…");
    case RecorderTransitionStage::finalizingTracks:
        return QStringLiteral("正在结束所有录制轨道…");
    case RecorderTransitionStage::validatingRecording:
        return QStringLiteral("正在校验录制素材…");
    case RecorderTransitionStage::savingProject:
        return QStringLiteral("正在保存项目…");
    case RecorderTransitionStage::discardingRecording:
        return QStringLiteral("正在安全丢弃录制…");
    case RecorderTransitionStage::openingEditor:
        return QStringLiteral("正在打开编辑器…");
    }
    return {};
}

// Until the live camera preview lands, the format is the one the camera is
// configured to deliver: the chosen resolution or its native default.
std::optional<CameraRuntimeFormat> probeCameraFormat(const QString &deviceId,
                                                     std::optional<CameraCaptureResolution> requested) {
    const auto supported = WindowsCameraRecorder::supportedResolutions(deviceId);
    if (supported.isEmpty())
        return std::nullopt;
    const auto resolution = requested && supported.contains(*requested) ? *requested : supported.first();
    return CameraRuntimeFormat{resolution.width, resolution.height, 30};
}
} // namespace

QVariantList RecorderSelectorBridge::windows() const {
    QVariantList result;
    for (const auto &window : m_windows)
        result << QVariantMap{{"id", window.id},
                              {"title", window.title},
                              {"application", window.applicationName},
                              {"x", window.frame.x()},
                              {"y", window.frame.y()},
                              {"width", window.frame.width()},
                              {"height", window.frame.height()}};
    return result;
}

std::optional<CaptureDisplayInfo> RecorderSelectorBridge::display(quint32 id) const {
    for (const auto &display : m_displays)
        if (display.id == id)
            return display;
    return std::nullopt;
}

void RecorderSelectorBridge::open(const QString &source, quint64 token) {
    m_source = source;
    m_token = token;
    emit changed();
}

void RecorderSelectorBridge::setDisplays(const QVector<CaptureDisplayInfo> &displays) {
    m_displays = displays;
    m_displayList.clear();
    for (const auto &display : displays)
        m_displayList << QVariantMap{{"id", display.id},
                                     {"name", display.name},
                                     {"isPrimary", display.isPrimary},
                                     {"width", display.pixelSize.width()},
                                     {"height", display.pixelSize.height()},
                                     {"refreshRate", display.refreshRate.value_or(0)}};
}

void RecorderSelectorBridge::startDisplay(const QVector<CaptureDisplayInfo> &displays, quint64 token) {
    setDisplays(displays);
    m_selectedDisplayId.reset();
    open(QStringLiteral("display"), token);
    // With one display there is nothing to choose between: frame it at once
    // so the island already offers the take.
    if (displays.size() == 1)
        QTimer::singleShot(0, this, [this, token, id = displays.first().id] {
            if (m_token == token && m_source == QLatin1String("display"))
                chooseDisplay(id);
        });
}

void RecorderSelectorBridge::refreshDisplays() {
    if (m_source != QLatin1String("display") || !m_token)
        return;
    const auto displays = displaysProvider ? displaysProvider() : QVector<CaptureDisplayInfo>{};
    const bool selectedGone =
        m_selectedDisplayId && std::none_of(displays.cbegin(), displays.cend(), [&](const auto &d) {
            return d.id == *m_selectedDisplayId;
        });
    if (displays.isEmpty() || selectedGone)
        return cancel();
    setDisplays(displays);
    emit changed();
}

RecorderSelectorBridge::RecorderSelectorBridge(QObject *parent) : QObject(parent) {
    if (auto *gui = qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        connect(gui, &QGuiApplication::screenAdded, this, &RecorderSelectorBridge::refreshDisplays);
        connect(gui, &QGuiApplication::screenRemoved, this, &RecorderSelectorBridge::refreshDisplays);
    }
    // The controller installs its callbacks after construction; forward at
    // call time.
    m_windowSelector.onSelect = [this](const CaptureWindowInfo &window, quint64 token) {
        if (onWindowSelect)
            onWindowSelect(window, token);
    };
    m_windowSelector.onStart = [this](const CaptureWindowInfo &window, quint64 token) {
        if (onWindowStart)
            onWindowStart(window, token);
    };
    m_windowSelector.onUnlock = [this](quint64 token) {
        if (onWindowUnlock)
            onWindowUnlock(token);
    };
    m_windowSelector.onCancel = [this](quint64 token) {
        if (onWindowCancel)
            onWindowCancel(token);
    };
}

void RecorderSelectorBridge::startWindow(quint64 token) {
    open(QStringLiteral("window"), token);
    m_windowSelector.start(token);
}

void RecorderSelectorBridge::startArea(std::optional<quint32> displayId, quint64 token,
                                       AreaCompletion completion) {
    m_displays = CaptureCatalog::displays();
    const auto primary = std::find_if(m_displays.cbegin(), m_displays.cend(),
                                      [](const CaptureDisplayInfo &d) { return d.isPrimary; });
    // A requested display that is gone stays requested: completion reports it.
    m_areaDisplayId = displayId ? displayId
                                : primary != m_displays.cend() ? std::optional(primary->id)
                                                                : std::nullopt;
    m_areaCompletion = std::move(completion);
    if (!m_areaDisplayId || !display(*m_areaDisplayId)) {
        auto done = std::move(m_areaCompletion);
        m_areaCompletion = {};
        if (done)
            done(token, {CaptureAreaSelectionOutcomeKind::displayUnavailable, displayId, {}, {}});
        return;
    }
    open(QStringLiteral("area"), token);
}

void RecorderSelectorBridge::stopAll(bool) {
    m_windowSelector.stop();
    m_token.reset();
    m_areaCompletion = {};
    m_areaDisplayId.reset();
    m_selectedDisplayId.reset();
    m_recordingOverlay.clear();
    if (!m_source.isEmpty()) {
        m_source.clear();
    }
    emit changed();
}

void RecorderSelectorBridge::beginRecordingPresentation(const CaptureConfiguration &configuration) {
    // The pickers close without cancelling; the recording frame takes over.
    m_token.reset();
    m_areaCompletion = {};
    m_source.clear();
    m_selectedDisplayId.reset();
    m_recordingOverlay.clear();
    if (configuration.source == CaptureSource::area && configuration.area) {
        const auto &area = *configuration.area;
        m_recordingOverlay = {{"source", QStringLiteral("area")},
                              {"displayId", configuration.displayId.value_or(0)},
                              {"x", area.x},
                              {"y", area.y},
                              {"width", area.width},
                              {"height", area.height}};
    }
    if (configuration.source == CaptureSource::window && configuration.windowId)
        m_windowSelector.lockForRecording(*configuration.windowId);
    else
        m_windowSelector.stop();
    emit changed();
}

void RecorderSelectorBridge::chooseDisplay(quint32 id) {
    const auto d = display(id);
    if (!d || !m_token)
        return;
    m_selectedDisplayId = id;
    emit changed();
    if (onDisplaySelect)
        onDisplaySelect(*d, *m_token);
}

void RecorderSelectorBridge::startSelectedDisplay() {
    if (m_selectedDisplayId)
        startDisplay(*m_selectedDisplayId);
}

void RecorderSelectorBridge::startDisplay(quint32 id) {
    if (const auto d = display(id); d && m_token && onDisplayStart)
        onDisplayStart(*d, *m_token);
}

void RecorderSelectorBridge::chooseWindow(quint32 id) {
    if (!m_token || !onWindowSelect)
        return;
    for (const auto &window : m_windows)
        if (window.id == id)
            return onWindowSelect(window, *m_token);
}

void RecorderSelectorBridge::startWindow(quint32 id) {
    if (!m_token || !onWindowStart)
        return;
    for (const auto &window : m_windows)
        if (window.id == id)
            return onWindowStart(window, *m_token);
}

void RecorderSelectorBridge::unlockWindow() {
    if (m_token && onWindowUnlock)
        onWindowUnlock(*m_token);
}

void RecorderSelectorBridge::areaChanged(double x, double y, double width, double height) {
    if (m_token && onAreaSelectionChanged)
        onAreaSelectionChanged(NormalizedRect{x, y, width, height});
}

void RecorderSelectorBridge::finishArea(quint32 displayId, double x, double y, double width,
                                        double height) {
    if (!m_token || !m_areaCompletion)
        return;
    const auto token = *m_token;
    auto done = std::move(m_areaCompletion);
    m_areaCompletion = {};
    CaptureAreaSelectionOutcome outcome;
    if (const auto d = display(displayId)) {
        outcome.kind = CaptureAreaSelectionOutcomeKind::selected;
        outcome.display = *d;
        outcome.rect = NormalizedRect{x, y, width, height}.constrained();
    } else {
        outcome.kind = CaptureAreaSelectionOutcomeKind::displayUnavailable;
        outcome.requestedDisplayId = displayId;
    }
    done(token, outcome);
}

void RecorderSelectorBridge::cancel() {
    if (!m_token)
        return;
    const auto token = *m_token;
    if (m_source == QLatin1String("area") && m_areaCompletion) {
        auto done = std::move(m_areaCompletion);
        m_areaCompletion = {};
        return done(token, {});
    }
    if (m_source == QLatin1String("display") && onDisplayCancel)
        onDisplayCancel(token);
    else if (m_source == QLatin1String("window") && onWindowCancel)
        onWindowCancel(token);
}

QString RecorderSelectorBridge::screenNameFor(quint32 displayId) const {
    const QScreen *screen = screenFor(displayId);
    return screen ? screen->name() : QString();
}

QScreen *RecorderSelectorBridge::screenFor(quint32 displayId) const {
    const QString device = QStringLiteral("\\\\.\\DISPLAY%1").arg(displayId);
    for (QScreen *screen : QGuiApplication::screens()) {
        const auto *native = screen->nativeInterface<QNativeInterface::QWindowsScreen>();
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (native && GetMonitorInfoW(native->handle(), &info) &&
            QString::fromWCharArray(info.szDevice) == device)
            return screen;
    }
    return nullptr;
}

RecorderModel::RecorderModel(AppPreferences *preferences, QString workingFolder, QObject *parent)
    : RecorderModel(preferences, std::move(workingFolder), Dependencies{}, parent) {}

RecorderModel::RecorderModel(AppPreferences *preferences, QString workingFolder,
                             Dependencies dependencies, QObject *parent)
    : QObject(parent), m_preferences(preferences), m_workingFolder(std::move(workingFolder)),
      m_dependencies(std::move(dependencies)), m_cameraPreview(m_dependencies.cameraPreview),
      m_controller(m_screen, m_camera, m_microphone, m_pointer),
      m_setup(CaptureConfiguration{}, &m_selector,
              [this] {
                  auto providers = m_dependencies.setup;
                  if (!providers.readiness)
                      providers.readiness = [folder = m_workingFolder](int rate, CaptureCodec codec,
                                                                       std::optional<quint32> id) {
                          return CaptureCatalog::readiness(rate, codec, id, folder);
                      };
                  return providers;
              }()),
      m_deviceLifecycle([this] { refreshCaptureDevices(); }, m_dependencies.deviceRefreshDelaysMs),
      m_markerHotKey([this] { addRecordingMarker(); }) {
    initialize();
}

void RecorderModel::initialize() {
    if (!m_dependencies.cameraFormatProbe)
        m_dependencies.cameraFormatProbe = probeCameraFormat;
    if (!m_dependencies.startMicrophoneMonitoring)
        m_dependencies.startMicrophoneMonitoring = [this](const QString &id) {
            m_microphone.startMonitoring(id);
        };
    if (!m_dependencies.stopMicrophoneMonitoring)
        m_dependencies.stopMicrophoneMonitoring = [this](const QString &) {
            m_microphone.stopMonitoring();
        };
    if (!m_dependencies.microphoneLevel)
        m_dependencies.microphoneLevel = [this] { return m_microphone.normalizedInputLevel(); };
    if (!m_dependencies.completionPreview)
        m_dependencies.completionPreview = [](const QString &path) {
            CompletionPreview preview;
            VideoReader reader(path);
            if (const double duration = reader.duration(); duration > 0)
                preview.duration = duration;
            if (const QSize size = reader.size(); !size.isEmpty())
                preview.size = size;
            if (const auto frame = reader.frameAt(0, 0.5))
                preview.image = frame->image.scaled(QSize(960, 540), Qt::KeepAspectRatio, Qt::SmoothTransformation);
            return preview;
        };
    m_camera.setPreviewSink([this](const QImage &frame, QSize source) { m_cameraPreview.deliver(frame, source); });
    connect(this, &RecorderModel::changed, this, &RecorderModel::updateCameraPreview);
    // The live camera states its real format; it replaces the configured guess.
    connect(&m_cameraPreview, &CameraPreviewController::formatChanged, this, [this](QSize size, double frameRate) {
        const CameraRuntimeFormat format{size.width(), size.height(), frameRate > 0 ? frameRate : 30};
        if (m_phase == Phase::setup && m_cameraFormat != format) {
            m_cameraFormat = format;
            emit changed();
        }
    });

    if (m_preferences) {
        m_mode = m_preferences->value(QStringLiteral("recorder.capture-mode"), m_mode).toString();
        m_cameraMirrored = m_preferences->value(QStringLiteral("recording.camera-mirrored"), true).toBool();
        m_beauty = CameraBeautySettings{
                       m_preferences->value(QStringLiteral("recording.camera-beauty.smoothing"), 0.0).toDouble(),
                       m_preferences->value(QStringLiteral("recording.camera-beauty.whitening"), 0.0).toDouble()}
                       .clamped();
        m_cameraPreview.setBeauty(m_beauty);
        const bool hidesFiles = m_preferences->defaultHidesDesktopFiles();
        const bool hidesDock = m_preferences->defaultHidesDock();
        if (hidesFiles || hidesDock)
            m_setup.setSurfaceVisibility(hidesFiles, hidesDock);
        if (m_preferences->windowCaptureCompactHevc())
            m_setup.setWindowCaptureCompactHevc(true);
        if (m_preferences->recordsKeyboardHints())
            m_setup.setRecordsKeyboardHints(true);
        const int savedFps =
            m_preferences->value(QStringLiteral("recording.capture-frame-rate"), 60).toInt();
        if (isSupportedFrameRate(savedFps))
            m_setup.setCaptureFrameRate(savedFps);
        connect(m_preferences, &AppPreferences::changed, this, [this](const QString &key) {
            if (key == QLatin1String("recorder.countdown.enabled") ||
                key == QLatin1String("recorder.camera-preview.enabled")) {
                emit changed();
            } else if (key == QLatin1String("recorder.window-compact-hevc")) {
                if (m_phase == Phase::setup)
                    m_setup.setWindowCaptureCompactHevc(m_preferences->windowCaptureCompactHevc());
                emit changed();
            } else if (key == QLatin1String("recording.records-keyboard-hints")) {
                if (m_phase == Phase::setup)
                    m_setup.setRecordsKeyboardHints(m_preferences->recordsKeyboardHints());
                emit changed();
            } else if (m_phase == Phase::setup &&
                       (key == QLatin1String("recording.hides-desktop-files") ||
                        key == QLatin1String("recording.hides-dock"))) {
                m_setup.setSurfaceVisibility(m_preferences->defaultHidesDesktopFiles(),
                                             m_preferences->defaultHidesDock());
                emit changed();
            }
        });
    }
    if (!sourceNamed(m_mode))
        m_mode = QStringLiteral("display");

    m_pool.setMaxThreadCount(1);
    m_heartbeat.setInterval(2000);
    connect(&m_heartbeat, &QTimer::timeout, this, [this] {
        m_pool.start([this] {
            try {
                m_controller.heartbeat();
            } catch (...) {
                // The next heartbeat retries; recording itself is unaffected.
            }
        });
    });
    m_clock.setInterval(500);
    connect(&m_clock, &QTimer::timeout, this, &RecorderModel::elapsedChanged);
    m_countdownTimer.setInterval(std::max(1, m_dependencies.countdownTickMs));
    connect(&m_countdownTimer, &QTimer::timeout, this, [this] {
        if (m_phase != Phase::setup || m_countdownSeconds <= 0) {
            m_countdownTimer.stop();
            m_countdownSeconds = 0;
            emit changed();
            return;
        }
        --m_countdownSeconds;
        if (m_countdownSeconds <= 0) {
            m_countdownTimer.stop();
            m_countdownSeconds = 0;
            emit changed();
            beginCaptureNow();
            return;
        }
        emit changed();
    });
    m_qualityTimer.setInterval(1000);
    connect(&m_qualityTimer, &QTimer::timeout, this, &RecorderModel::sampleQuality);
    // Fast meter updates stay outside `changed` so the island is not rebuilt
    // every 55 ms.
    m_levelTimer.setInterval(55);
    connect(&m_levelTimer, &QTimer::timeout, this, [this] {
        const double live = std::clamp(m_dependencies.microphoneLevel(), 0.0, 1.0);
        const double next = std::max(live, m_microphoneLevel * 0.72);
        if (std::abs(next - m_microphoneLevel) < 0.002 && next != 0)
            return;
        m_microphoneLevel = next < 0.002 ? 0 : next;
        emit microphoneLevelChanged();
    });

    connect(&m_setup, &CaptureSetupController::changed, this, &RecorderModel::changed);
    m_setup.onError = [this](const std::optional<QString> &message) {
        setErrorMessage(message.value_or(QString()));
    };
    m_setup.onStartRequested = [this] { startRecording(); };
    m_setup.onSelectionPresentationStarted = [this](CaptureSource source) {
        emit selectionPresentationStarted(sourceName(source));
    };
    m_setup.onSelectionPresentationEnded = [this] { emit selectionPresentationEnded(); };
    m_setup.onFocusRestorationRequested = [this] {
        if (m_phase == Phase::setup)
            emit focusRestorationRequested();
    };
    connect(&m_setup, &CaptureSetupController::changed, this,
            [this] { m_selector.setWindows(m_setup.availableWindows()); });
    m_controller.onStage = [this](RecorderTransitionStage stage) {
        QMetaObject::invokeMethod(this, [this, stage] { setStage(stage); });
    };
    m_controller.onMicrophoneInterruption = [this](const QString &message) {
        QMetaObject::invokeMethod(this, [this, message] {
            reportMicrophoneNotice(message, QStringLiteral("warning"));
        });
    };
    m_takeReviewTimer.setInterval(50);
    connect(&m_takeReviewTimer, &QTimer::timeout, this, [this] {
        if (!m_takeReviewPlaying) {
            m_takeReviewTimer.stop();
            return;
        }
        const double next = m_takeReviewPosition + 0.05;
        if (m_takeReviewDuration > 0.0 && next >= m_takeReviewDuration) {
            m_takeReviewPosition = 0.0;
            m_takeReviewPlaying = false;
            m_takeReviewTimer.stop();
        } else {
            m_takeReviewPosition = next;
        }
        emit takeReviewChanged();
    });
    applySavedSystemAudioPreference();
    m_deviceLifecycle.start();
}

RecorderModel::~RecorderModel() {
    m_markerHotKey.setRegistered(false);
    m_deviceLifecycle.stop();
    m_heartbeat.stop();
    m_pool.waitForDone();
    if (m_controller.activeRunId()) {
        try {
            m_controller.stop(m_markers);
        } catch (...) {
        }
    }
    m_dependencies.stopMicrophoneMonitoring(QString());
}

QString RecorderModel::phase() const {
    switch (m_phase) {
    case Phase::setup:
        return QStringLiteral("setup");
    case Phase::preparing:
        return QStringLiteral("preparing");
    case Phase::recording:
        return QStringLiteral("recording");
    case Phase::finishing:
        return QStringLiteral("finishing");
    case Phase::recordingComplete:
        return QStringLiteral("recordingComplete");
    }
    return {};
}

QString RecorderModel::transitionTitle() const {
    if (m_directExportingCompleted)
        return appLocalized(QStringLiteral("正在直出 MP4…"));
    return appLocalized(stageTitle(m_stage));
}

void RecorderModel::setPhase(Phase phase) {
    if (m_phase == phase)
        return;
    m_phase = phase;
    m_markerShortcutAvailable =
        m_dependencies.registersMarkerHotKey && m_markerHotKey.setRegistered(phase == Phase::recording);
    emit changed();
}

void RecorderModel::setStage(RecorderTransitionStage stage) {
    if (m_stage == stage)
        return;
    m_stage = stage;
    emit changed();
}

QString RecorderModel::mode() const {
    if (const auto selected = m_setup.selectedSource())
        return sourceName(*selected);
    return m_mode;
}

void RecorderModel::setMode(const QString &mode) {
    if (!sourceNamed(mode) || m_mode == mode)
        return;
    m_mode = mode;
    if (m_preferences)
        m_preferences->setValue(QStringLiteral("recorder.capture-mode"), mode);
    emit changed();
}

// Display, window and area roll in a ring; device capture is not offered.
void RecorderModel::rollMode(int step) {
    static const QStringList ring{QStringLiteral("display"), QStringLiteral("window"),
                                  QStringLiteral("area")};
    const int index = ring.indexOf(mode());
    if (step == 0 || index < 0)
        return;
    const int count = int(ring.size());
    setMode(ring[((index + step) % count + count) % count]);
}

QString RecorderModel::selectedSource() const {
    const auto source = m_setup.selectedSource();
    return source ? sourceName(*source) : QString();
}

QString RecorderModel::confirmedSource() const {
    const auto &target = m_setup.target();
    return target ? sourceName(target->source()) : QString();
}

RecorderStartAvailability RecorderModel::startAvailability() const {
    const bool hasTarget = m_cameraStudioOpen ? m_setup.configuration().recordsCamera
                                              : m_setup.canStartRecording();
    return dogsc::startAvailability(
        hasTarget, cameraReadiness(m_setup.configuration().recordsCamera, m_cameraFormat));
}

QString RecorderModel::startAvailabilityName() const {
    switch (startAvailability()) {
    case RecorderStartAvailability::needsCaptureTarget:
        return QStringLiteral("needsCaptureTarget");
    case RecorderStartAvailability::preparingCamera:
        return QStringLiteral("preparingCamera");
    case RecorderStartAvailability::ready:
        return QStringLiteral("ready");
    }
    return {};
}

QVariantList RecorderModel::cameras() const {
    return deviceList(m_cameras);
}

QVariantList RecorderModel::microphones() const {
    return deviceList(m_microphones);
}

QVariantList RecorderModel::cameraResolutions() const {
    QVariantList result;
    for (const auto &resolution : m_cameraResolutions)
        result << QVariantMap{{"width", resolution.width},
                              {"height", resolution.height},
                              {"label", resolution.label()}};
    return result;
}

QVariantMap RecorderModel::configurationMap() const {
    const auto &c = m_setup.configuration();
    return {{"source", sourceName(c.source)},
            {"recordsCamera", c.recordsCamera},
            {"cameraId", c.cameraDeviceId.value_or(QString())},
            {"cameraName", c.cameraDeviceName.value_or(QString())},
            {"cameraResolutionWidth", c.cameraCaptureResolution ? c.cameraCaptureResolution->width : 0},
            {"cameraResolutionHeight", c.cameraCaptureResolution ? c.cameraCaptureResolution->height : 0},
            {"recordsMicrophone", c.recordsMicrophone},
            {"microphoneId", c.microphoneDeviceId.value_or(QString())},
            {"recordsSystemAudio", c.recordsSystemAudio},
            {"systemAudioScope", c.systemAudioScope == SystemAudioScope::selectedApplication
                                     ? QStringLiteral("selectedApplication")
                                     : (c.systemAudioScope == SystemAudioScope::excludeApplication
                                            ? QStringLiteral("excludeApplication")
                                            : QStringLiteral("all"))},
            {"systemAudioProcessId", c.systemAudioProcessId ? QVariant(qulonglong(*c.systemAudioProcessId)) : QVariant(0)},
            {"systemAudioAppName", c.systemAudioAppName.value_or(QString())},
            {"selectedApplicationName", c.selectedApplicationName.value_or(QString())},
            {"hasSelectedApplication", c.selectedApplicationBundleIdentifier.has_value()},
            {"captureCodec", codecName(c.captureCodec)},
            {"captureFrameRate", c.captureFrameRate},
            {"resolutionLimit", resolutionLimitName(c.captureResolutionLimit)},
            {"windowCaptureCompactHevc", c.windowCaptureCompactHevc},
            {"hidesDesktopFiles", c.hidesDesktopFiles},
            {"hidesDock", c.hidesDock},
            {"targetName", c.source == CaptureSource::window ? c.windowName.value_or(QString())
                                                              : c.displayName.value_or(QString())}};
}

QString RecorderModel::cameraFormatLabel() const {
    if (!m_cameraFormat)
        return {};
    const CameraCaptureResolution resolution{m_cameraFormat->width, m_cameraFormat->height};
    return QStringLiteral("%1 · %2 · %3 FPS")
        .arg(resolution.resolutionLabel(), resolution.aspectRatioLabel())
        .arg(m_cameraFormat->frameRate, 0, 'f', 1);
}

void RecorderModel::setCameraMirrored(bool mirrored) {
    if (m_cameraMirrored == mirrored)
        return;
    m_cameraMirrored = mirrored;
    if (m_preferences)
        m_preferences->setValue(QStringLiteral("recording.camera-mirrored"), mirrored);
    emit changed();
}

void RecorderModel::applyBeauty(const CameraBeautySettings &beauty) {
    const auto clamped = beauty.clamped();
    if (m_beauty == clamped)
        return;
    m_beauty = clamped;
    m_cameraPreview.setBeauty(m_beauty);
    if (m_preferences) {
        m_preferences->setValue(QStringLiteral("recording.camera-beauty.smoothing"), m_beauty.smoothing);
        m_preferences->setValue(QStringLiteral("recording.camera-beauty.whitening"), m_beauty.whitening);
        if (m_beauty.isEnabled()) {
            m_preferences->setValue(QStringLiteral("recording.camera-last-enabled-beauty.smoothing"),
                                    m_beauty.smoothing);
            m_preferences->setValue(QStringLiteral("recording.camera-last-enabled-beauty.whitening"),
                                    m_beauty.whitening);
        }
    }
    emit changed();
}

void RecorderModel::setBeautyEnabled(bool enabled) {
    if (enabled) {
        double smooth = 0.25, white = 0.10;
        if (m_preferences) {
            smooth = m_preferences
                         ->value(QStringLiteral("recording.camera-last-enabled-beauty.smoothing"), 0.25)
                         .toDouble();
            white = m_preferences
                        ->value(QStringLiteral("recording.camera-last-enabled-beauty.whitening"), 0.10)
                        .toDouble();
            if (smooth <= 0 && white <= 0) {
                smooth = 0.25;
                white = 0.10;
            }
        }
        applyBeauty({smooth, white});
    } else {
        if (m_beauty.isEnabled() && m_preferences) {
            m_preferences->setValue(QStringLiteral("recording.camera-last-enabled-beauty.smoothing"),
                                    m_beauty.smoothing);
            m_preferences->setValue(QStringLiteral("recording.camera-last-enabled-beauty.whitening"),
                                    m_beauty.whitening);
        }
        applyBeauty({0.0, 0.0});
    }
}

void RecorderModel::setBeautySmoothing(double value) {
    applyBeauty({value, m_beauty.whitening});
}

void RecorderModel::setBeautyWhitening(double value) {
    applyBeauty({m_beauty.smoothing, value});
}

std::optional<CaptureInputDeviceInfo> RecorderModel::preferredStudioCamera() const {
    if (m_preferences) {
        const auto preferred = m_preferences->value(CaptureDevicePreferenceKey::cameraId).toString();
        if (const auto device = deviceWithId(m_cameras, preferred))
            return device;
    }
    return m_cameras.isEmpty() ? std::nullopt : std::optional(m_cameras.first());
}

void RecorderModel::openCameraStudio() {
    if (m_phase != Phase::setup || m_cameraStudioOpen)
        return;
    const auto &c = m_setup.configuration();
    m_cameraBeforeStudioId = c.recordsCamera ? c.cameraDeviceId : std::nullopt;
    m_resolutionBeforeStudio = c.cameraCaptureResolution;
    m_cameraStudioOpen = true;
    m_setup.stopPresentation();
    if (!c.recordsCamera) {
        if (const auto device = preferredStudioCamera())
            selectCameraDevice(device, true);
    }
    refreshCaptureDevices();
    emit changed();
}

void RecorderModel::leaveCameraStudio() {
    if (!m_cameraStudioOpen)
        return;
    if (m_phase == Phase::recording) {
        stopRecording();
        return;
    }
    if (m_phase == Phase::preparing || m_phase == Phase::finishing)
        return;
    const auto priorDevice = deviceWithId(m_cameras, m_cameraBeforeStudioId);
    const auto priorResolution = m_resolutionBeforeStudio;
    const auto &c = m_setup.configuration();
    const bool canReuse = priorDevice.has_value() && c.cameraDeviceId == priorDevice->id &&
                          c.cameraCaptureResolution == priorResolution && m_cameraFormat.has_value();
    m_cameraStudioOpen = false;
    m_cameraBeforeStudioId.reset();
    m_resolutionBeforeStudio.reset();
    m_setup.setCamera(priorDevice);
    m_setup.setCameraCaptureResolution(priorResolution);
    if (m_phase == Phase::setup && !canReuse)
        selectCameraDevice(priorDevice, false);
    emit changed();
}

QString RecorderModel::destinationName() const {
    return m_preferences ? QFileInfo(m_preferences->savedProjectsFolder()).fileName() : QString();
}

void RecorderModel::setTitleDraft(const QString &title) {
    if (m_titleDraft == title)
        return;
    m_titleDraft = title;
    emit changed();
}

QString RecorderModel::frameRateWarning() const {
    return m_setup.readiness().frameRateWarningText().value_or(QString());
}

double RecorderModel::elapsedRecordingTime() const {
    if (!m_elapsed.isValid())
        return 0;
    const qint64 now = m_elapsed.elapsed();
    const qint64 paused = m_pausedMilliseconds + (m_paused ? now - m_pauseStartedAt : 0);
    return std::max(0.0, double(now - paused) / 1000);
}

// Past an hour "75:03" stops reading as a duration.
QString RecorderModel::elapsedText() const {
    const int seconds = int(elapsedRecordingTime());
    if (seconds >= 3600)
        return QString::asprintf("%d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60);
    return QString::asprintf("%02d:%02d", seconds / 60, seconds % 60);
}

bool RecorderModel::canAddMarker() const {
    return m_phase == Phase::recording && !m_paused && !m_pauseTransitioning;
}

QVariantMap RecorderModel::qualityWarning() const {
    const auto &warning = m_quality.warning();
    if (!warning)
        return {};
    return {{"title", warning->title},
            {"recentDroppedFrames", warning->recentDroppedFramesText},
            {"recentWriteHealth", warning->recentWriteHealthText},
            {"droppedFrames", warning->droppedFramesText},
            {"help", warning->helpText()}};
}

void RecorderModel::setErrorMessage(const QString &message) {
    if (m_error == message)
        return;
    m_error = message;
    emit changed();
    if (!m_error.isEmpty() && m_phase == Phase::setup)
        QTimer::singleShot(0, this, &RecorderModel::presentErrorDialog);
}

void RecorderModel::presentErrorDialog() {
    if (!m_dialogs || m_errorDialogShown || m_error.isEmpty() || m_phase != Phase::setup)
        return;
    using Role = AppDialog::Action::Role;
    AppDialog dialog;
    dialog.title = QStringLiteral("操作未完成");
    dialog.message = m_error;
    const QString recovery = errorRecovery();
    if (recovery == QLatin1String("projectFolder"))
        dialog.actions = {{QStringLiteral("cancel"), QStringLiteral("取消"), Role::cancel},
                          {QStringLiteral("default"), QStringLiteral("使用默认位置"), Role::secondary},
                          {QStringLiteral("choose"), QStringLiteral("重新选择文件夹…"), Role::primary}};
    else if (recovery == QLatin1String("camera"))
        dialog.actions = {{QStringLiteral("cancel"), QStringLiteral("暂不使用摄像头"), Role::cancel},
                          {QStringLiteral("settings"), QStringLiteral("打开系统设置"), Role::primary}};
    else if (recovery == QLatin1String("microphone"))
        dialog.actions = {{QStringLiteral("cancel"), QStringLiteral("暂不使用麦克风"), Role::cancel},
                          {QStringLiteral("settings"), QStringLiteral("打开系统设置"), Role::primary}};
    else
        dialog.actions = {{QStringLiteral("acknowledge"), QStringLiteral("知道了"), Role::primary}};
    m_errorDialogShown = true;
    QPointer<RecorderModel> self(this);
    m_dialogs->present(dialog, [self, recovery](const AppDialog::Response &response) {
        if (!self)
            return;
        self->m_errorDialogShown = false;
        self->setErrorMessage({});
        const auto id = response.actionID.value_or(QStringLiteral("cancel"));
        if (recovery == QLatin1String("projectFolder")) {
            if (id == QLatin1String("default") && self->useDefaultProjectsFolder)
                self->useDefaultProjectsFolder();
            else if (id == QLatin1String("choose"))
                emit self->chooseProjectsFolderRequested();
        } else if (recovery == QLatin1String("camera") || recovery == QLatin1String("microphone")) {
            const bool camera = recovery == QLatin1String("camera");
            if (id == QLatin1String("settings")) {
                if (self->openPrivacySettings)
                    self->openPrivacySettings(camera ? QStringLiteral("webcam") : QStringLiteral("microphone"));
            } else if (camera) {
                self->selectCamera({});
            } else {
                self->selectMicrophone({});
            }
        }
    });
}

void RecorderModel::confirmAbandon(const QString &action) {
    if (m_phase != Phase::recording || !m_dialogs)
        return;
    using Role = AppDialog::Action::Role;
    const bool restarting = action == QLatin1String("restart");
    AppDialog dialog;
    dialog.title = restarting ? QStringLiteral("停止当前录制并重新开始？")
                              : QStringLiteral("将这次录制移到回收站？");
    dialog.message = restarting ? QStringLiteral("当前录制将移到回收站，随后使用相同设置重新开始。")
                                : QStringLiteral("当前录制和相关素材将移到回收站，随后返回录制条。");
    dialog.actions = {{QStringLiteral("cancel"), QStringLiteral("取消"), Role::cancel},
                      {QStringLiteral("confirm"),
                       restarting ? QStringLiteral("重新录制") : QStringLiteral("移到回收站"),
                       Role::destructive}};
    QPointer<RecorderModel> self(this);
    const auto runId = m_runId;
    m_dialogs->present(dialog, [self, restarting, runId](const AppDialog::Response &response) {
        if (!self || response.actionID != QStringLiteral("confirm") || self->m_runId != runId)
            return;
        self->abandon(restarting);
    });
}

QString RecorderModel::errorRecovery() const {
    if (m_error.startsWith(QStringLiteral("保存目录不可用")))
        return QStringLiteral("projectFolder");
    if (m_error.startsWith(QStringLiteral("没有摄像头采集权限")))
        return QStringLiteral("camera");
    if (m_error.startsWith(QStringLiteral("没有麦克风权限")))
        return QStringLiteral("microphone");
    return {};
}

void RecorderModel::setRecorderDisplayId(std::function<std::optional<quint32>()> provider) {
    m_setup.recorderDisplayId = std::move(provider);
}

void RecorderModel::selectCaptureSource(const QString &name) {
    const auto source = sourceNamed(name);
    if (!source || m_phase != Phase::setup)
        return;
    setMode(name);
    m_setup.selectSource(*source);
}

// Device catalogs are read off the main thread; the newest read wins.
void RecorderModel::refreshCaptureDevices() {
    const auto generation = ++m_catalogGeneration;
    QPointer<RecorderModel> self(this);
    auto cameras = m_dependencies.cameras;
    auto microphones = m_dependencies.microphones;
    QThreadPool::globalInstance()->start([self, generation, cameras, microphones] {
        auto cameraList = cameras();
        auto microphoneList = microphones();
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, generation, cameraList = std::move(cameraList),
             microphoneList = std::move(microphoneList)]() mutable {
                if (self && self->m_catalogGeneration == generation)
                    self->applyDeviceCatalog(std::move(cameraList), std::move(microphoneList));
            },
            Qt::QueuedConnection);
    });
}

void RecorderModel::applyDeviceCatalog(QVector<CaptureInputDeviceInfo> cameras,
                                       QVector<CaptureInputDeviceInfo> microphones) {
    const bool listsChanged = m_cameras != cameras || m_microphones != microphones;
    m_cameras = std::move(cameras);
    m_microphones = std::move(microphones);
    const auto &c = m_setup.configuration();
    if (c.recordsCamera && !deviceWithId(m_cameras, c.cameraDeviceId)) {
        m_deviceLifecycle.begin(CaptureDeviceOperationDomain::camera);
        m_cameraFormat.reset();
        m_cameraResolutions.clear();
        m_setup.clearCamera(c.cameraDeviceId);
    }
    if (m_setup.configuration().recordsMicrophone &&
        !deviceWithId(m_microphones, m_setup.configuration().microphoneDeviceId)) {
        m_deviceLifecycle.begin(CaptureDeviceOperationDomain::microphone);
        stopMicrophoneMeter();
        m_setup.clearMicrophone(m_setup.configuration().microphoneDeviceId);
    }
    restorePreferredCaptureDevices();
    if (m_phase == Phase::setup && m_cameraStudioOpen && !m_setup.configuration().recordsCamera) {
        if (const auto camera = preferredStudioCamera())
            selectCameraDevice(camera, false);
    }
    const auto &current = m_setup.configuration();
    if (m_phase == Phase::setup && current.recordsCamera && deviceWithId(m_cameras, current.cameraDeviceId))
        refreshCameraResolutions(current.cameraDeviceId);
    else if (!current.recordsCamera && !m_cameraResolutions.isEmpty())
        m_cameraResolutions.clear();
    if (listsChanged)
        emit devicesChanged();
    emit changed();
}

void RecorderModel::restorePreferredCaptureDevices() {
    if (m_phase != Phase::setup || !m_preferences)
        return;
    const auto &c = m_setup.configuration();
    if (!c.recordsCamera &&
        m_preferences->value(CaptureDevicePreferenceKey::cameraEnabled, false).toBool()) {
        const auto preferred = m_preferences->value(CaptureDevicePreferenceKey::cameraId).toString();
        if (const auto device = deviceWithId(m_cameras, preferred))
            selectCameraDevice(device, false);
    }
    if (!m_setup.configuration().recordsMicrophone && m_preferences->defaultMicrophoneEnabled()) {
        const auto preferred = m_preferences->value(CaptureDevicePreferenceKey::microphoneId).toString();
        auto device = deviceWithId(m_microphones, preferred);
        if (!device && !m_microphones.isEmpty())
            device = m_microphones.first();
        if (device)
            selectMicrophoneDevice(device, false);
    }
}

void RecorderModel::selectCamera(const QString &id) {
    if (id.isEmpty())
        return selectCameraDevice(std::nullopt, true);
    if (const auto device = deviceWithId(m_cameras, id))
        selectCameraDevice(device, true);
}

void RecorderModel::selectCameraDevice(const std::optional<CaptureInputDeviceInfo> &device,
                                       bool clearingError) {
    const auto operation = m_deviceLifecycle.begin(CaptureDeviceOperationDomain::camera);
    m_setup.setCamera(device);
    m_cameraFormat.reset();
    refreshCameraResolutions(device ? std::optional(device->id) : std::nullopt);
    if (m_preferences && !m_cameraStudioOpen) {
        m_preferences->setValue(CaptureDevicePreferenceKey::cameraEnabled, device.has_value());
        if (device) {
            m_preferences->setValue(CaptureDevicePreferenceKey::cameraId, device->id);
            m_preferences->setValue(CaptureDevicePreferenceKey::cameraName, device->name);
        } else {
            m_preferences->setValue(CaptureDevicePreferenceKey::cameraId, QVariant());
            m_preferences->setValue(CaptureDevicePreferenceKey::cameraName, QVariant());
        }
    }
    if (clearingError)
        setErrorMessage({});
    if (device)
        startCameraProbe(*device, operation);
    emit changed();
}

void RecorderModel::selectCameraCaptureResolution(int width, int height) {
    const auto &c = m_setup.configuration();
    const auto device = deviceWithId(m_cameras, c.cameraDeviceId);
    if (m_phase != Phase::setup || !device)
        return;
    const auto operation = m_deviceLifecycle.begin(CaptureDeviceOperationDomain::camera);
    m_setup.setCameraCaptureResolution(width > 0 && height > 0
                                           ? std::optional(CameraCaptureResolution{width, height})
                                           : std::nullopt);
    m_cameraFormat.reset();
    setErrorMessage({});
    startCameraProbe(*device, operation);
    emit changed();
}

void RecorderModel::startCameraProbe(const CaptureInputDeviceInfo &device,
                                     CaptureDeviceOperationToken operation) {
    QPointer<RecorderModel> self(this);
    const auto probe = m_dependencies.cameraFormatProbe;
    const auto requested = m_setup.configuration().cameraCaptureResolution;
    QThreadPool::globalInstance()->start([self, probe, device, requested, operation] {
        std::optional<CameraRuntimeFormat> format;
        std::optional<QString> error;
        try {
            format = probe(device.id, requested);
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, device, operation, format, error] {
                if (!self || !self->m_deviceLifecycle.isCurrent(operation) ||
                    self->m_setup.configuration().cameraDeviceId != device.id)
                    return;
                if (error) {
                    self->m_setup.clearCamera(device.id);
                    self->setErrorMessage(*error);
                    return;
                }
                self->m_cameraFormat = format;
                emit self->changed();
            },
            Qt::QueuedConnection);
    });
}

void RecorderModel::refreshCameraResolutions(const std::optional<QString> &deviceId) {
    if (m_cameraResolutionDeviceId != deviceId) {
        m_cameraResolutionDeviceId = deviceId;
        m_cameraResolutions.clear();
        emit devicesChanged();
    }
    if (!deviceId)
        return;
    QPointer<RecorderModel> self(this);
    const auto query = m_dependencies.cameraResolutions;
    QThreadPool::globalInstance()->start([self, query, id = *deviceId] {
        auto resolutions = query(id);
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, id, resolutions = std::move(resolutions)] {
                if (!self || !self->m_setup.configuration().recordsCamera ||
                    self->m_setup.configuration().cameraDeviceId != id ||
                    self->m_cameraResolutions == resolutions)
                    return;
                self->m_cameraResolutions = resolutions;
                emit self->devicesChanged();
            },
            Qt::QueuedConnection);
    });
}

void RecorderModel::selectMicrophone(const QString &id) {
    if (id.isEmpty())
        return selectMicrophoneDevice(std::nullopt, true);
    if (const auto device = deviceWithId(m_microphones, id))
        selectMicrophoneDevice(device, true);
}

void RecorderModel::selectMicrophoneDevice(const std::optional<CaptureInputDeviceInfo> &device,
                                           bool clearingError) {
    m_deviceLifecycle.begin(CaptureDeviceOperationDomain::microphone);
    stopMicrophoneMeter();
    m_setup.setMicrophone(device);
    if (m_preferences) {
        m_preferences->setValue(CaptureDevicePreferenceKey::microphoneEnabled, device.has_value());
        if (device) {
            m_preferences->setValue(CaptureDevicePreferenceKey::microphoneId, device->id);
            m_preferences->setValue(CaptureDevicePreferenceKey::microphoneName, device->name);
        }
    }
    if (clearingError)
        setErrorMessage({});
    if (device)
        startMicrophoneMeter(device->id);
}

void RecorderModel::startMicrophoneMeter(const QString &deviceId) {
    const auto operation = m_deviceLifecycle.begin(CaptureDeviceOperationDomain::microphone);
    m_monitoredMicrophone = deviceId;
    QPointer<RecorderModel> self(this);
    const auto start = m_dependencies.startMicrophoneMonitoring;
    m_pool.start([self, start, deviceId, operation] {
        std::optional<QString> error;
        try {
            start(deviceId);
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, deviceId, operation, error] {
                if (!self || !self->m_deviceLifecycle.isCurrent(operation) ||
                    self->m_setup.configuration().microphoneDeviceId != deviceId)
                    return;
                if (error) {
                    self->m_setup.clearMicrophone(deviceId);
                    self->stopMicrophoneMeter();
                    self->setErrorMessage(*error);
                    return;
                }
                self->m_levelTimer.start();
            },
            Qt::QueuedConnection);
    });
}

void RecorderModel::stopMicrophoneMeter() {
    m_levelTimer.stop();
    if (m_microphoneLevel != 0) {
        m_microphoneLevel = 0;
        emit microphoneLevelChanged();
    }
    if (!m_monitoredMicrophone)
        return;
    m_monitoredMicrophone.reset();
    const auto stop = m_dependencies.stopMicrophoneMonitoring;
    m_pool.start([stop] { stop(QString()); });
}

// One preference drives the island, Settings and the tray. While a take runs
// it only affects the next recording.
void RecorderModel::setDefaultMicrophoneRecordingEnabled(bool enabled) {
    if (m_preferences)
        m_preferences->setValue(CaptureDevicePreferenceKey::microphoneEnabled, enabled);
    if (m_phase != Phase::setup)
        return;
    if (!enabled) {
        if (m_setup.configuration().recordsMicrophone)
            selectMicrophoneDevice(std::nullopt, true);
        return;
    }
    const auto &c = m_setup.configuration();
    if (c.recordsMicrophone && deviceWithId(m_microphones, c.microphoneDeviceId))
        return;
    const auto preferred = m_preferences
                               ? m_preferences->value(CaptureDevicePreferenceKey::microphoneId).toString()
                               : QString();
    auto device = deviceWithId(m_microphones, preferred);
    if (!device && !m_microphones.isEmpty())
        device = m_microphones.first();
    if (device)
        selectMicrophoneDevice(device, true);
}

void RecorderModel::setDefaultSystemAudioRecordingEnabled(bool enabled, const QString &scope) {
    std::optional<SystemAudioScope> value;
    if (scope == QLatin1String("all"))
        value = SystemAudioScope::all;
    else if (scope == QLatin1String("selectedApplication"))
        value = SystemAudioScope::selectedApplication;
    else if (scope == QLatin1String("excludeApplication"))
        value = SystemAudioScope::excludeApplication;
    if (m_preferences) {
        m_preferences->setValue(CaptureDevicePreferenceKey::systemAudioEnabled, enabled);
        if (value)
            m_preferences->setValue(CaptureDevicePreferenceKey::systemAudioScope,
                                    *value == SystemAudioScope::all ? QStringLiteral("全部系统声音")
                                    : (*value == SystemAudioScope::excludeApplication
                                           ? QStringLiteral("排除指定 App")
                                           : QStringLiteral("所选窗口 App")));
    }
    if (m_phase == Phase::setup)
        m_setup.setSystemAudio(enabled, value);
}

void RecorderModel::refreshAudioApps() {
    m_setup.refreshWindows();
    emit devicesChanged();
}

QVariantList RecorderModel::audioApps() const {
    QVariantList out;
    QSet<quint32> seenPids;
    for (const auto &w : m_setup.windows()) {
        if (w.processId == 0 || seenPids.contains(w.processId))
            continue;
        seenPids.insert(w.processId);
        const QString name = !w.applicationName.isEmpty() ? w.applicationName : w.title;
        if (name.isEmpty())
            continue;
        out.append(QVariantMap{
            {QStringLiteral("pid"), qulonglong(w.processId)},
            {QStringLiteral("name"), name},
        });
    }
    return out;
}

void RecorderModel::selectSystemAudioApp(quint32 processId, const QString &appName,
                                         const QString &scope) {
    const auto resolvedScope = scope == QLatin1String("excludeApplication")
                                   ? SystemAudioScope::excludeApplication
                                   : SystemAudioScope::selectedApplication;
    if (m_preferences) {
        m_preferences->setValue(CaptureDevicePreferenceKey::systemAudioEnabled, true);
        m_preferences->setValue(CaptureDevicePreferenceKey::systemAudioScope,
                                resolvedScope == SystemAudioScope::excludeApplication
                                    ? QStringLiteral("排除指定 App")
                                    : QStringLiteral("所选窗口 App"));
    }
    if (m_phase == Phase::setup)
        m_setup.setSystemAudio(true, resolvedScope, processId, appName);
}

void RecorderModel::applySavedSystemAudioPreference() {
    if (!m_preferences)
        return;
    auto scope = m_preferences->defaultSystemAudioScope();
    if (scope == SystemAudioScope::selectedApplication &&
        !m_setup.configuration().selectedApplicationBundleIdentifier)
        scope = SystemAudioScope::all;
    m_setup.setSystemAudio(m_preferences->defaultSystemAudioEnabled(), scope);
}

void RecorderModel::setCaptureCodec(const QString &name) {
    m_setup.setCaptureCodec(name == QLatin1String("H.264") ? CaptureCodec::h264 : CaptureCodec::hevc);
}

void RecorderModel::setCaptureFrameRate(int fps) {
    if (!isSupportedFrameRate(fps))
        return;
    if (m_preferences)
        m_preferences->setValue(QStringLiteral("recording.capture-frame-rate"), fps);
    m_setup.setCaptureFrameRate(fps);
}

void RecorderModel::setResolutionLimit(const QString &name) {
    for (auto limit : {CaptureResolutionLimit::native, CaptureResolutionLimit::uhd,
                       CaptureResolutionLimit::fullHD})
        if (resolutionLimitName(limit) == name)
            return m_setup.setResolutionLimit(limit);
}

bool RecorderModel::countdownEnabled() const {
    return m_preferences && m_preferences->recordingCountdownEnabled();
}

void RecorderModel::setCountdownEnabled(bool enabled) {
    if (m_preferences)
        m_preferences->setRecordingCountdownEnabled(enabled);
    if (!enabled && countingDown())
        cancelCountdown();
    else
        emit changed();
}

bool RecorderModel::floatingCameraPreviewEnabled() const {
    return !m_preferences || m_preferences->floatingCameraPreviewEnabled();
}

void RecorderModel::setFloatingCameraPreviewEnabled(bool enabled) {
    if (m_preferences)
        m_preferences->setFloatingCameraPreviewEnabled(enabled);
    emit changed();
}

bool RecorderModel::windowCaptureCompactHevc() const {
    return m_setup.configuration().windowCaptureCompactHevc;
}

void RecorderModel::setWindowCaptureCompactHevc(bool enabled) {
    if (m_preferences)
        m_preferences->setWindowCaptureCompactHevc(enabled);
    m_setup.setWindowCaptureCompactHevc(enabled);
    emit changed();
}

bool RecorderModel::recordsKeyboardHints() const {
    return m_setup.configuration().recordsKeyboardHints;
}

void RecorderModel::setRecordsKeyboardHints(bool enabled) {
    if (m_preferences)
        m_preferences->setRecordsKeyboardHints(enabled);
    m_setup.setRecordsKeyboardHints(enabled);
    emit changed();
}

qint64 RecorderModel::estimatedOneMinuteBytes() const {
    const auto &r = m_setup.readiness();
    const auto &c = m_setup.configuration();
    const bool isWindowMode =
        c.source == CaptureSource::window || m_mode == QLatin1String("window");
    if (isWindowMode && c.captureCodec == CaptureCodec::hevc && c.windowCaptureCompactHevc) {
        const qint64 audioBytes = qint64(192'000.0 * 60.0 / 8.0);
        const qint64 videoBytes = std::max<qint64>(0, r.estimatedOneMinuteBytes - audioBytes);
        const qint64 compactVideo = std::max<qint64>(
            qint64(std::llround(double(videoBytes) * CaptureReadiness::kCompactWindowHevcBitrateFactor)),
            qint64(1'500'000.0 * 60.0 / 8.0));
        return compactVideo + audioBytes;
    }
    return r.estimatedOneMinuteBytes;
}

QString RecorderModel::storageEstimateText() const {
    const auto &r = m_setup.readiness();
    auto formatBytes = [](qint64 bytes) -> QString {
        const double mb = double(std::max<qint64>(0, bytes)) / (1024.0 * 1024.0);
        if (mb >= 1024.0)
            return QString::number(mb / 1024.0, 'f', 1) + QStringLiteral(" GB");
        return QString::number(std::max(1, int(std::round(mb)))) + QStringLiteral(" MB");
    };
    const QString perMin = formatBytes(estimatedOneMinuteBytes()) + QStringLiteral("/分钟");
    if (r.availableDiskBytes && *r.availableDiskBytes > 0)
        return QStringLiteral("主轨估算 %1 · 可用 %2").arg(perMin, formatBytes(*r.availableDiskBytes));
    return QStringLiteral("主轨估算 %1").arg(perMin);
}

void RecorderModel::setHidesDesktopFiles(bool enabled) {
    if (m_preferences)
        m_preferences->setDefaultHidesDesktopFiles(enabled);
    m_setup.setSurfaceVisibility(enabled, std::nullopt);
    if ((m_phase == Phase::recording || m_phase == Phase::preparing) && m_runId) {
        const auto &c = m_setup.configuration();
        m_controller.setSurfaceVisibility(*m_runId, c.hidesDesktopFiles, c.hidesDock);
    }
}

void RecorderModel::setHidesDock(bool enabled) {
    if (m_preferences)
        m_preferences->setDefaultHidesDock(enabled);
    m_setup.setSurfaceVisibility(std::nullopt, enabled);
    if ((m_phase == Phase::recording || m_phase == Phase::preparing) && m_runId) {
        const auto &c = m_setup.configuration();
        m_controller.setSurfaceVisibility(*m_runId, c.hidesDesktopFiles, c.hidesDock);
    }
}

void RecorderModel::refreshCaptureReadiness() {
    m_setup.refreshReadiness();
}

void RecorderModel::savedFolderChanged() {
    emit changed();
}

void RecorderModel::suspendLiveInputs() {
    m_deviceLifecycle.begin(CaptureDeviceOperationDomain::camera);
    m_deviceLifecycle.stop();
    m_cameraFormat.reset();
    stopMicrophoneMeter();
}

void RecorderModel::resumeLiveInputsForSetup() {
    m_deviceLifecycle.start();
    const auto &c = m_setup.configuration();
    if (const auto camera = deviceWithId(m_cameras, c.cameraDeviceId); c.recordsCamera && camera)
        startCameraProbe(*camera, m_deviceLifecycle.begin(CaptureDeviceOperationDomain::camera));
    if (c.recordsMicrophone && c.microphoneDeviceId)
        startMicrophoneMeter(*c.microphoneDeviceId);
}

void RecorderModel::cancelCountdown() {
    if (m_countdownSeconds <= 0 && !m_countdownTimer.isActive())
        return;
    m_countdownTimer.stop();
    m_countdownSeconds = 0;
    if (m_phase == Phase::setup && !m_cameraStudioOpen)
        m_setup.recordingStartDidNotProceed();
    emit changed();
}

void RecorderModel::startRecording() {
    if (m_phase != Phase::setup || countingDown())
        return;
    if (countdownEnabled()) {
        switch (startAvailability()) {
        case RecorderStartAvailability::needsCaptureTarget:
            return setErrorMessage(m_cameraStudioOpen ? QStringLiteral("未发现可用摄像头设备。")
                                                      : QStringLiteral("请先选择显示器、窗口、区域或设备。"));
        case RecorderStartAvailability::preparingCamera:
            return setErrorMessage(
                QStringLiteral("摄像头正在建立实时画面并确认分辨率与帧率，请稍候再开始录制。"));
        case RecorderStartAvailability::ready:
            break;
        }
        m_setup.refreshReadiness();
        if (const auto message = m_setup.readiness().insufficientDiskMessage())
            return setErrorMessage(*message);
        setErrorMessage({});
        m_countdownSeconds = 3;
        m_countdownTimer.start(std::max(1, m_dependencies.countdownTickMs));
        emit changed();
        return;
    }
    beginCaptureNow();
}

void RecorderModel::beginCaptureNow() {
    if (m_phase != Phase::setup)
        return;
    struct DidNotProceed {
        RecorderModel *model;
        ~DidNotProceed() {
            if (model->m_phase == Phase::setup && !model->m_cameraStudioOpen)
                model->m_setup.recordingStartDidNotProceed();
        }
    } guard{this};
    switch (startAvailability()) {
    case RecorderStartAvailability::needsCaptureTarget:
        return setErrorMessage(m_cameraStudioOpen ? QStringLiteral("未发现可用摄像头设备。")
                                                  : QStringLiteral("请先选择显示器、窗口、区域或设备。"));
    case RecorderStartAvailability::preparingCamera:
        return setErrorMessage(
            QStringLiteral("摄像头正在建立实时画面并确认分辨率与帧率，请稍候再开始录制。"));
    case RecorderStartAvailability::ready:
        break;
    }
    m_setup.refreshReadiness();
    std::optional<RecordingPlan> plan;
    try {
        if (m_cameraStudioOpen) {
            plan = RecordingPlan::makeCameraOnly(m_setup.configuration());
        } else {
            plan = m_setup.makeRecordingPlan(CaptureCatalog::pointerCaptureFrame(m_setup.configuration()));
            QSet<quint32> displayIds, windowIds;
            for (const auto &display : m_setup.availableDisplays())
                displayIds.insert(display.id);
            for (const auto &window : CaptureCatalog::windows())
                windowIds.insert(window.id);
            plan->validateAvailability(displayIds, windowIds);
        }
    } catch (const std::exception &e) {
        return setErrorMessage(QString::fromUtf8(e.what()));
    }
    if (const auto message = m_setup.readiness().insufficientDiskMessage())
        return setErrorMessage(*message);

    // The recorder owns the microphone stream during the take.
    if (plan->configuration.recordsMicrophone) {
        m_deviceLifecycle.begin(CaptureDeviceOperationDomain::microphone);
        stopMicrophoneMeter();
    }
    // The recorder opens the camera; the bubble lets go of it first.
    if (plan->configuration.recordsCamera)
        m_cameraPreview.beginRecording(plan->configuration.cameraDeviceName.value_or(QString()));
    if (!m_cameraStudioOpen)
        m_setup.beginRecordingPresentation(*plan);
    m_stage = RecorderTransitionStage::checkingPermissions;
    setErrorMessage({});
    m_paused = false;
    m_pausedMilliseconds = 0;
    m_markers.clear();
    m_quality = {};
    setPhase(Phase::preparing);

    RecorderProject project;
    project.capture = plan->configuration;
    project.exportSettings.frameRate = plan->configuration.captureFrameRate;
    if (m_preferences) {
        project.exportSettings.videoCodec = m_preferences->defaultExportVideoCodec();
        project.exportSettings.quality = m_preferences->defaultExportQuality();
        m_preferences->applyNewRecordingCursorDefaults(project);
    } else {
        project.cursorStyle.size = CursorStyle::recordingDefaultSize;
    }
    const auto createdAt = QDateTime::currentDateTime();
    project.title = RecordingProjectNaming::title(plan->configuration, createdAt);
    if (const auto custom = m_titleDraft.trimmed(); !custom.isEmpty())
        project.title = custom.left(120);
    project.camera.isMirrored = m_cameraMirrored;
    project.camera.beauty = m_beauty;
    if (plan->configuration.source == CaptureSource::cameraOnly) {
        project.canvas.padding = 0;
        project.canvas.cornerRadius = 0;
    }
    clearMicrophoneNotice();
    QPointer<RecorderModel> self(this);
    m_pool.start([this, self, plan = *plan, project] {
        std::optional<QUuid> runId;
        std::exception_ptr error;
        try {
            runId = m_controller
                        .start(plan, m_workingFolder, project,
                               [self](const QUuid &id, const QString &message) {
                                   QMetaObject::invokeMethod(
                                       QCoreApplication::instance(),
                                       [self, id, message] {
                                           if (self)
                                               self->handleUnexpectedStop(id, message);
                                       },
                                       Qt::QueuedConnection);
                               })
                        .run.id;
        } catch (...) {
            error = std::current_exception();
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, runId, error] {
                if (!self)
                    return;
                if (error) {
                    self->m_setup.stopPresentation();
                    self->m_stage = RecorderTransitionStage::idle;
                    self->setErrorMessage(describe(error));
                    self->resumeLiveInputsForSetup();
                    self->setPhase(Phase::setup);
                    return;
                }
                self->m_runId = runId;
                self->m_elapsed.start();
                self->m_heartbeat.start();
                self->m_clock.start();
                self->m_qualityTimer.start();
                self->m_stage = RecorderTransitionStage::idle;
                self->setPhase(Phase::recording);
                if (self->m_setup.configuration().recordsMicrophone)
                    self->m_levelTimer.start();
            },
            Qt::QueuedConnection);
    });
}

void RecorderModel::updateCameraPreview() {
    const auto &c = m_setup.configuration();
    const bool wanted = floatingCameraPreviewEnabled() && c.recordsCamera && c.cameraDeviceId &&
                        !c.cameraDeviceId->isEmpty();
    switch (m_phase) {
    case Phase::setup:
        m_cameraPreview.endRecording();
        m_cameraPreview.setRequest(
            wanted ? std::optional(CameraPreviewController::Request{
                         *c.cameraDeviceId, c.cameraDeviceName.value_or(QString()), c.cameraCaptureResolution})
                   : std::nullopt);
        break;
    case Phase::preparing:
    case Phase::recording:
        if (!wanted)
            m_cameraPreview.setRequest(std::nullopt);
        else if (!m_cameraPreview.recording())
            m_cameraPreview.beginRecording(c.cameraDeviceName.value_or(QString()));
        break;
    case Phase::finishing:
    case Phase::recordingComplete:
        m_cameraPreview.endRecording();
        m_cameraPreview.setRequest(std::nullopt);
        break;
    }
}
void RecorderModel::handleUnexpectedStop(const QUuid &runId, const QString &message) {
    if (m_runId != runId)
        return;
    setErrorMessage(appFormat(
        appLocalized(QStringLiteral("录制意外停止，正在安全结束并保留已经写入的素材：%@")), {message}));
    stopRecording();
}

void RecorderModel::toggleRecordingPause() {
    if (m_phase != Phase::recording || m_pauseTransitioning)
        return;
    const bool paused = !m_paused;
    m_pauseTransitioning = true;
    emit changed();
    QPointer<RecorderModel> self(this);
    m_pool.start([this, self, paused] {
        m_controller.setPaused(paused);
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, paused] {
                if (!self)
                    return;
                if (paused)
                    self->m_pauseStartedAt = self->m_elapsed.elapsed();
                else
                    self->m_pausedMilliseconds += self->m_elapsed.elapsed() - self->m_pauseStartedAt;
                self->m_paused = paused;
                self->m_pauseTransitioning = false;
                emit self->changed();
                emit self->elapsedChanged();
                if (self->m_stopRequestedDuringPause) {
                    self->m_stopRequestedDuringPause = false;
                    self->stopRecording();
                }
            },
            Qt::QueuedConnection);
    });
}

void RecorderModel::addRecordingMarker() {
    if (!canAddMarker())
        return;
    const auto sourceTime = m_controller.currentSourceTime();
    if (sourceTime && appendRecordingMarker(m_markers, *sourceTime))
        emit changed();
}

void RecorderModel::sampleQuality() {
    const auto before = m_quality.warning();
    m_quality.consume(m_controller.liveMeasurement(), m_paused);
    if (m_quality.warning() != before)
        emit changed();
}

void RecorderModel::stopRecording() {
    if (m_phase != Phase::recording || !m_runId)
        return;
    if (m_pauseTransitioning) {
        m_stopRequestedDuringPause = true;
        return;
    }
    m_stopRequestedDuringPause = false;
    suspendLiveInputs();
    m_setup.stopPresentation();
    m_heartbeat.stop();
    m_clock.stop();
    m_qualityTimer.stop();
    if (m_paused)
        m_pausedMilliseconds += m_elapsed.elapsed() - m_pauseStartedAt;
    m_paused = false;
    m_stage = RecorderTransitionStage::finalizingTracks;
    setPhase(Phase::finishing);
    QPointer<RecorderModel> self(this);
    m_pool.start([this, self, markers = m_markers] {
        std::optional<RecordingSessionController::Finished> finished;
        std::exception_ptr error;
        try {
            finished = m_controller.stop(markers);
        } catch (...) {
            error = std::current_exception();
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, finished = std::move(finished), error]() mutable {
                if (!self)
                    return;
                self->m_runId.reset();
                if (error) {
                    self->setErrorMessage(describe(error));
                    self->m_stage = RecorderTransitionStage::idle;
                    self->resumeLiveInputsForSetup();
                    self->setPhase(Phase::setup);
                    return;
                }
                self->finishRecording(std::move(*finished));
            },
            Qt::QueuedConnection);
    });
}

void RecorderModel::finishRecording(RecordingSessionController::Finished finished) {
    QStringList problems = finished.warnings;
    // The take stays in the working folder until the card's Save or Edit.
    const QString completedPath = finished.session.packagePath;
    const bool cameraOnly = finished.project.capture.source == CaptureSource::cameraOnly;
    QStringList missing;
    if (!cameraOnly && finished.project.capture.recordsCamera &&
        !(finished.project.media && finished.project.media->camera))
        missing << appLocalized(QStringLiteral("摄像头"));
    if (finished.project.capture.recordsMicrophone &&
        !(finished.project.media && finished.project.media->microphone))
        missing << appLocalized(QStringLiteral("麦克风"));
    const QString separator = appLocalized(QStringLiteral("；"));
    if (finished.recordingPath) {
        if (!missing.isEmpty())
            problems.prepend(
                (cameraOnly ? QStringLiteral("摄像头录制已保存，但%1轨道未成功写入。")
                            : QStringLiteral("屏幕录制已保存，但%1轨道未成功写入。"))
                    .arg(missing.join(QStringLiteral("和"))));
        setErrorMessage(problems.join(separator));
    } else if (!problems.isEmpty()) {
        setErrorMessage(problems.join(separator));
    } else {
        setErrorMessage(QStringLiteral("录制文件没有可播放的视频轨道，已保留临时项目供恢复。"));
    }
    m_stage = RecorderTransitionStage::idle;
    if (finished.recordingPath) {
        m_completedPath = completedPath;
        m_takeReviewHasCamera = finished.project.media && finished.project.media->camera.has_value();
        m_takeReviewPosition = 0.0;
        m_takeReviewDuration = 0.0;
        m_takeReviewPlaying = false;
        m_takeReviewTimer.stop();
        m_completed = std::move(finished);
        setPhase(Phase::recordingComplete);
        emit takeReviewChanged();
        loadCompletionPreview();
    } else {
        resumeLiveInputsForSetup();
        setPhase(Phase::setup);
    }
}

void RecorderModel::finishCompletedRecording() {
    if (m_phase != Phase::recordingComplete)
        return;
    stopTakeReview();
    clearMicrophoneNotice();
    m_completed.reset();
    m_resolvingCompleted = false;
    m_directExportingCompleted = false;
    ++m_completionPreviewSerial;
    m_completionPreview = {};
    m_completionPreviewLoading = false;
    m_takeReviewHasCamera = false;
    m_takeReviewDuration = 0.0;
    emit completionPreviewChanged();
    emit takeReviewChanged();
    m_titleDraft.clear();
    resumeLiveInputsForSetup();
    setPhase(Phase::setup);
}

void RecorderModel::discardCompletedRecording() {
    if (m_phase != Phase::recordingComplete || !m_completed || m_resolvingCompleted)
        return;
    m_resolvingCompleted = true;
    emit changed();
    const QString pkgPath = m_completed->session.packagePath;
    const auto previewGate = m_completionPreviewGate;
    QPointer<RecorderModel> weak(this);
    auto *watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [weak, watcher] {
        const bool trashed = watcher->result();
        watcher->deleteLater();
        if (!weak)
            return;
        if (!trashed) {
            weak->m_resolvingCompleted = false;
            weak->appendCompletedError(appFormat(appLocalized(QStringLiteral("无法删除项目：%@")),
                                                 {appLocalized(QStringLiteral("无法将录制移到回收站。"))}));
            emit weak->changed();
            return;
        }
        weak->m_completedPath.clear();
        // Warnings were on the card; they do not follow the user back to setup.
        weak->setErrorMessage({});
        weak->finishCompletedRecording();
    });
    watcher->setFuture(QtConcurrent::run([pkgPath, previewGate]() -> bool {
        if (previewGate) {
            std::unique_lock lock(previewGate->mutex);
            previewGate->cv.wait_for(lock, std::chrono::milliseconds(1500),
                                     [&] { return previewGate->inFlight == 0; });
        }
        for (int attempt = 0; attempt < 10; ++attempt) {
            if (QFile::moveToTrash(pkgPath))
                return true;
            QThread::msleep(50);
        }
        return false;
    }));
}

void RecorderModel::saveCompletedRecording() {
    persistCompletedRecording(false);
}

void RecorderModel::editCompletedRecording() {
    persistCompletedRecording(true);
}

bool RecorderModel::renameCompletedRecording(const QString &newTitle) {
    if (m_phase != Phase::recordingComplete || !m_completed || m_resolvingCompleted)
        return false;
    const QString trimmed = newTitle.trimmed();
    if (trimmed.isEmpty() || trimmed == m_completed->project.title)
        return false;
    m_completed->project.title = trimmed;
    emit changed();
    return true;
}

bool RecorderModel::canDirectExportRaw() const {
    if (m_phase != Phase::recordingComplete || !m_completed || !m_completed->recordingPath)
        return false;
    const QFileInfo info(*m_completed->recordingPath);
    return info.isFile() &&
           info.suffix().compare(QStringLiteral("mp4"), Qt::CaseInsensitive) == 0;
}

void RecorderModel::directExportCompletedRecording() {
    if (!canDirectExportRaw() || m_resolvingCompleted)
        return;
    m_resolvingCompleted = true;
    m_directExportingCompleted = true;
    emit changed();

    const QString sourcePath = *m_completed->recordingPath;
    const RecorderProject project = m_completed->project;
    const QString exportDir =
        m_preferences ? m_preferences->exportDirectory()
                      : QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    const bool playSound = !m_preferences || m_preferences->exportCompletionSoundEnabled();
    QPointer<RecorderModel> self(this);
    m_pool.start([self, sourcePath, project, exportDir, playSound] {
        QString finalPath;
        QString error;
        QString tempPath;
        try {
            if (EditorExportRequestBuilder::fileNameComponent(project.title)) {
                finalPath = EditorExportRequestBuilder::makeOutputPath(
                    exportDir, project.title, ExportOutputKind::video);
            } else {
                finalPath = EditorExportRequestBuilder::makeDefaultOutputPath(
                    project, exportDir, {}, ExportOutputKind::video);
            }
            tempPath = ExportFileTransaction::makeTemporaryPath(finalPath);
            DirectExportPipeline::copyRawSource(sourcePath, tempPath);
            ExportFileTransaction::promote(tempPath, finalPath);
        } catch (const std::exception &e) {
            if (!tempPath.isEmpty())
                QFile::remove(tempPath);
            finalPath.clear();
            error = QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, finalPath, error, playSound] {
                if (!self || self->m_phase != Phase::recordingComplete)
                    return;
                self->m_resolvingCompleted = false;
                self->m_directExportingCompleted = false;
                if (finalPath.isEmpty()) {
                    self->appendCompletedError(
                        appFormat(appLocalized(QStringLiteral("直出 MP4 失败：%@")), {error}));
                    return;
                }
                self->m_lastDirectExportPath = finalPath;
                self->setErrorMessage({});
#ifdef _WIN32
                if (playSound)
                    MessageBeep(MB_OK);
#endif
                if (self->revealPath)
                    self->revealPath(finalPath);
                self->finishCompletedRecording();
                emit self->directExportCompleted(finalPath);
            },
            Qt::QueuedConnection);
    });
}

void RecorderModel::persistCompletedRecording(bool thenEdit) {
    if (m_phase != Phase::recordingComplete || !m_completed || m_resolvingCompleted)
        return;
    m_resolvingCompleted = true;
    m_stage = thenEdit ? RecorderTransitionStage::openingEditor : RecorderTransitionStage::savingProject;
    emit changed();
    const auto project = m_completed->project;
    const auto session = m_completed->session;
    const QString working = m_workingFolder;
    const QString saved = m_preferences ? m_preferences->savedProjectsFolder() : QString();
    const auto previewGate = m_completionPreviewGate;
    QPointer<RecorderModel> self(this);
    m_pool.start([self, project, session, working, saved, thenEdit, previewGate] {
        if (previewGate) {
            std::unique_lock lock(previewGate->mutex);
            previewGate->cv.wait_for(lock, std::chrono::milliseconds(1500),
                                     [&] { return previewGate->inFlight == 0; });
        }
        std::optional<RecordingSession> kept;
        QString error;
        try {
            kept = ProjectStore::isWorkingProject(session.packagePath, working) && !saved.isEmpty()
                       ? RecordingSessionController::keepCompleted(project, session, saved)
                       : session;
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, kept, error, thenEdit] {
                if (!self || self->m_phase != Phase::recordingComplete)
                    return;
                self->m_resolvingCompleted = false;
                self->m_stage = RecorderTransitionStage::idle;
                if (!kept) {
                    self->appendCompletedError(
                        appFormat(appLocalized(QStringLiteral("保存项目失败：%@")), {error}));
                    return;
                }
                self->m_completedPath = kept->packagePath;
                self->setErrorMessage({});
                const QString path = kept->packagePath;
                self->finishCompletedRecording();
                if (thenEdit)
                    emit self->editorRequested(path);
            },
            Qt::QueuedConnection);
    });
}

void RecorderModel::appendCompletedError(const QString &message) {
    if (!m_error.isEmpty() && m_error != message)
        setErrorMessage(m_error + QStringLiteral("\n\n") + message);
    else
        setErrorMessage(message);
}

QString CompletionPreview::metadata() const {
    QStringList values;
    if (duration && std::isfinite(*duration)) {
        const int seconds = int(std::max(*duration, 0.0));
        values << QStringLiteral("%1:%2").arg(seconds / 60, 2, 10, QLatin1Char('0')).arg(seconds % 60, 2, 10, QLatin1Char('0'));
    }
    if (size)
        values << QStringLiteral("%1 × %2").arg(size->width()).arg(size->height());
    return values.isEmpty() ? appLocalized(QStringLiteral("屏幕录制")) : values.join(QStringLiteral(" · "));
}

QString RecorderModel::completedPreview() const {
    return m_completionPreview.image.isNull()
               ? QString()
               : QStringLiteral("image://completion/%1").arg(m_completionPreviewSerial);
}

QString RecorderModel::completedMetadata() const {
    return m_completionPreview.metadata();
}

void RecorderModel::waitForCompletionPreview(int timeoutMs) {
    if (!m_completionPreviewGate)
        return;
    std::unique_lock lock(m_completionPreviewGate->mutex);
    m_completionPreviewGate->cv.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                                         [&] { return m_completionPreviewGate->inFlight == 0; });
}

void RecorderModel::loadCompletionPreview() {
    const quint64 serial = ++m_completionPreviewSerial;
    m_completionPreview = {};
    m_completionPreviewLoading = m_completed && m_completed->recordingPath && m_dependencies.completionPreview;
    emit completionPreviewChanged();
    if (!m_completionPreviewLoading)
        return;
    const auto previewGate = m_completionPreviewGate;
    {
        std::lock_guard lock(previewGate->mutex);
        ++previewGate->inFlight;
    }
    QPointer<RecorderModel> self(this);
    QThreadPool::globalInstance()->start(
        [self, serial, previewGate, load = m_dependencies.completionPreview,
         path = *m_completed->recordingPath] {
            CompletionPreview preview;
            {
                struct GateGuard {
                    std::shared_ptr<CompletionPreviewGate> g;
                    ~GateGuard() {
                        if (!g) return;
                        {
                            std::lock_guard lock(g->mutex);
                            if (g->inFlight > 0) --g->inFlight;
                        }
                        g->cv.notify_all();
                    }
                } guard{previewGate};
                try {
                    preview = load(path);
                } catch (...) {
                    // A missing thumbnail never blocks saving or editing.
                }
            }
            QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [self, serial, preview] {
                    if (!self || self->m_completionPreviewSerial != serial)
                        return;
                    self->m_completionPreview = preview;
                    self->m_completionPreviewLoading = false;
                    if (preview.duration && std::isfinite(*preview.duration) && *preview.duration > 0.0) {
                        self->m_takeReviewDuration = *preview.duration;
                        emit self->takeReviewChanged();
                    }
                    emit self->completionPreviewChanged();
                },
                Qt::QueuedConnection);
        });
}

void RecorderModel::reportMicrophoneNotice(const QString &message, const QString &severity) {
    const QString trimmed = message.trimmed();
    const QString normalizedSeverity = severity.trimmed().isEmpty() ? QStringLiteral("warning") : severity.trimmed();
    if (m_microphoneNotice == trimmed && m_microphoneNoticeSeverity == normalizedSeverity)
        return;
    m_microphoneNotice = trimmed;
    m_microphoneNoticeSeverity = trimmed.isEmpty() ? QString() : normalizedSeverity;
    emit microphoneNoticeChanged();
}

void RecorderModel::clearMicrophoneNotice() {
    if (m_microphoneNotice.isEmpty() && m_microphoneNoticeSeverity.isEmpty())
        return;
    m_microphoneNotice.clear();
    m_microphoneNoticeSeverity.clear();
    emit microphoneNoticeChanged();
}

void RecorderModel::toggleTakeReviewPlayback() {
    if (m_phase != Phase::recordingComplete || !m_completed)
        return;
    m_takeReviewPlaying = !m_takeReviewPlaying;
    if (m_takeReviewPlaying) {
        if (m_takeReviewDuration > 0.0 && m_takeReviewPosition >= m_takeReviewDuration)
            m_takeReviewPosition = 0.0;
        m_takeReviewTimer.start();
    } else {
        m_takeReviewTimer.stop();
    }
    emit takeReviewChanged();
}

void RecorderModel::seekTakeReview(double seconds) {
    if (m_phase != Phase::recordingComplete || !m_completed || !std::isfinite(seconds))
        return;
    const double clamped = m_takeReviewDuration > 0.0
                               ? std::clamp(seconds, 0.0, m_takeReviewDuration)
                               : std::max(0.0, seconds);
    if (qFuzzyCompare(m_takeReviewPosition + 1.0, clamped + 1.0))
        return;
    m_takeReviewPosition = clamped;
    emit takeReviewChanged();
}

void RecorderModel::stopTakeReview() {
    const bool changedState = m_takeReviewPlaying || m_takeReviewPosition != 0.0;
    m_takeReviewPlaying = false;
    m_takeReviewPosition = 0.0;
    m_takeReviewTimer.stop();
    if (changedState)
        emit takeReviewChanged();
}

void RecorderModel::returnToSetupPreservingTake() {
    if (m_phase != Phase::recordingComplete || !m_completed || m_resolvingCompleted)
        return;
    // Explicitly preserve the take package on disk rather than discarding or overwriting it.
    m_preservedTakePath = m_completed->session.packagePath;
    setErrorMessage({});
    finishCompletedRecording();
}

void RecorderModel::presentCompletedTakeForReview(const RecordingSession &session,
                                                  const RecorderProject &project,
                                                  const QString &recordingPath,
                                                  double durationSeconds) {
    RecordingSessionController::Finished finished{session, project, {}, recordingPath, {}};
    m_completedPath = session.packagePath;
    m_takeReviewHasCamera = project.media && project.media->camera.has_value();
    m_takeReviewPosition = 0.0;
    m_takeReviewDuration = std::max(0.0, durationSeconds);
    m_takeReviewPlaying = false;
    m_takeReviewTimer.stop();
    m_completed = std::move(finished);
    setPhase(Phase::recordingComplete);
    emit takeReviewChanged();
}

void RecorderModel::restartCurrentRecording() {
    abandon(true);
}

void RecorderModel::discardCurrentRecording() {
    abandon(false);
}

void RecorderModel::abandon(bool restart) {
    if (m_phase != Phase::recording || m_pauseTransitioning || !m_runId)
        return;
    suspendLiveInputs();
    m_setup.stopPresentation();
    m_heartbeat.stop();
    m_clock.stop();
    m_qualityTimer.stop();
    m_paused = false;
    m_stage = RecorderTransitionStage::discardingRecording;
    setPhase(Phase::finishing);
    QPointer<RecorderModel> self(this);
    m_pool.start([this, self, restart] {
        QStringList problems;
        try {
            problems = m_controller.discard(restart);
        } catch (const std::exception &e) {
            problems << QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, restart, problems] {
                if (!self)
                    return;
                self->m_runId.reset();
                self->m_markers.clear();
                self->m_elapsed.invalidate();
                if (!restart && !self->m_cameraStudioOpen)
                    self->m_setup.reset();
                self->resumeLiveInputsForSetup();
                self->m_stage = RecorderTransitionStage::idle;
                self->setPhase(Phase::setup);
                if (!problems.isEmpty())
                    self->setErrorMessage(problems.join(appLocalized(QStringLiteral("；"))));
                // The same target and inputs start again once the island is back.
                if (restart)
                    QTimer::singleShot(0, self, [self] {
                        if (self)
                            self->startRecording();
                    });
            },
            Qt::QueuedConnection);
    });
}
} // namespace dogsc
