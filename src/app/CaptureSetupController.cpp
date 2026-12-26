#include "CaptureSetupController.h"
#include <QPointer>
#include <QTimer>
namespace dogsc {
namespace {
QString pickerLabel(const CaptureWindowInfo &window) {
    return window.title.isEmpty() ? window.applicationName
                                  : window.applicationName + QStringLiteral(" · ") + window.title;
}
} // namespace

CaptureSetupController::CaptureSetupController(CaptureConfiguration configuration,
                                               CaptureSetupSelectorPresenting *presenter,
                                               CaptureSetupProviders providers, QObject *parent)
    : QObject(parent), m_configuration(product(std::move(configuration))), m_presenter(presenter),
      m_providers(std::move(providers)) {
    m_displays = m_providers.displays();
    if (m_providers.readiness)
        m_readiness = m_providers.readiness(m_configuration.captureFrameRate,
                                            m_configuration.captureCodec,
                                            m_configuration.displayId);
    m_selection.onStateChange = [this](const CaptureSelectionState &) { emit changed(); };
    wirePresenter();
}

void CaptureSetupController::selectSource(CaptureSource source) {
    ++m_focusGeneration;
    const auto baselineConfiguration = m_configuration;
    const auto baselineTarget = m_selection.state().target;
    const auto session = m_selection.choose(source);
    m_baselineToken = session.token;
    m_baselineConfiguration = baselineConfiguration;
    m_baselineTarget = baselineTarget;
    m_startRequestedToken.reset();
    stopPresentation();
    // Resolve the originating screen before hiding the setup window.
    const auto requestedDisplayId = recorderDisplayId ? recorderDisplayId() : std::nullopt;
    m_presentationSource = source;
    if (onSelectionPresentationStarted)
        onSelectionPresentationStarted(source);
    auto updated = m_configuration;
    updated.source = source;
    if (source != CaptureSource::window) {
        updated.selectedApplicationBundleIdentifier.reset();
        updated.selectedApplicationName.reset();
        if (updated.systemAudioScope == SystemAudioScope::selectedApplication &&
            !updated.systemAudioProcessId)
            updated.systemAudioScope = SystemAudioScope::all;
    }
    clearTarget(source, updated);
    publish(updated);
    error(std::nullopt);
    switch (source) {
    case CaptureSource::display:
        m_displays = m_providers.displays();
        emit changed();
        m_presenter->startDisplay(m_displays, session.token);
        break;
    case CaptureSource::window:
        refreshWindows();
        m_presenter->startWindow(session.token);
        break;
    case CaptureSource::area: {
        m_displays = m_providers.displays();
        emit changed();
        QPointer<CaptureSetupController> self(this);
        m_presenter->startArea(requestedDisplayId, session.token,
                               [self](quint64 token, const CaptureAreaSelectionOutcome &outcome) {
                                   if (self)
                                       self->completeAreaSelection(token, outcome);
                               });
        break;
    }
    case CaptureSource::device:
        break;
    }
}

void CaptureSetupController::replaceConfiguration(const CaptureConfiguration &replacement) {
    publish(replacement);
    refreshReadiness();
}

void CaptureSetupController::setResolutionLimit(CaptureResolutionLimit limit) {
    auto updated = m_configuration;
    updated.captureResolutionLimit = limit;
    publish(updated);
    refreshReadiness();
}

void CaptureSetupController::setCaptureCodec(CaptureCodec codec) {
    auto updated = m_configuration;
    updated.captureCodec = codec;
    publish(updated);
    refreshReadiness();
}

void CaptureSetupController::setCaptureFrameRate(int fps) {
    if (!isSupportedFrameRate(fps))
        return;
    auto updated = m_configuration;
    updated.captureFrameRate = fps;
    publish(updated);
    refreshReadiness();
}

void CaptureSetupController::setWindowCaptureCompactHevc(bool enabled) {
    if (m_configuration.windowCaptureCompactHevc == enabled)
        return;
    auto updated = m_configuration;
    updated.windowCaptureCompactHevc = enabled;
    publish(updated);
    refreshReadiness();
}

void CaptureSetupController::setRecordsKeyboardHints(bool enabled) {
    if (m_configuration.recordsKeyboardHints == enabled)
        return;
    auto updated = m_configuration;
    updated.recordsKeyboardHints = enabled;
    publish(updated);
}

void CaptureSetupController::setSystemAudio(bool enabled, std::optional<SystemAudioScope> scope,
                                            std::optional<quint32> processId,
                                            std::optional<QString> appName) {
    auto updated = m_configuration;
    updated.recordsSystemAudio = enabled;
    if (scope) {
        updated.systemAudioScope = *scope;
        if (*scope == SystemAudioScope::all) {
            updated.systemAudioProcessId.reset();
            updated.systemAudioAppName.reset();
        } else if (processId) {
            updated.systemAudioProcessId = processId;
            updated.systemAudioAppName = appName;
        }
    }
    publish(updated);
}

void CaptureSetupController::setCamera(const std::optional<CaptureInputDeviceInfo> &device) {
    auto updated = m_configuration;
    const auto id = device ? std::optional(device->id) : std::nullopt;
    const bool deviceChanged = updated.cameraDeviceId != id;
    updated.recordsCamera = device.has_value();
    updated.cameraDeviceId = id;
    updated.cameraDeviceName = device ? std::optional(device->name) : std::nullopt;
    if (!device || deviceChanged)
        updated.cameraCaptureResolution.reset();
    publish(updated);
}

void CaptureSetupController::setCameraCaptureResolution(
    const std::optional<CameraCaptureResolution> &resolution) {
    if (!m_configuration.recordsCamera)
        return;
    auto updated = m_configuration;
    updated.cameraCaptureResolution = resolution;
    publish(updated);
}

bool CaptureSetupController::clearCamera(const std::optional<QString> &ifMatching) {
    if (m_configuration.cameraDeviceId != ifMatching)
        return false;
    setCamera(std::nullopt);
    return true;
}

void CaptureSetupController::setMicrophone(const std::optional<CaptureInputDeviceInfo> &device) {
    auto updated = m_configuration;
    updated.recordsMicrophone = device.has_value();
    updated.microphoneDeviceId = device ? std::optional(device->id) : std::nullopt;
    updated.microphoneDeviceName = device ? std::optional(device->name) : std::nullopt;
    publish(updated);
}

bool CaptureSetupController::clearMicrophone(const std::optional<QString> &ifMatching) {
    if (m_configuration.microphoneDeviceId != ifMatching)
        return false;
    setMicrophone(std::nullopt);
    return true;
}

void CaptureSetupController::setSurfaceVisibility(std::optional<bool> hidesDesktopFiles,
                                                  std::optional<bool> hidesDock) {
    auto updated = m_configuration;
    if (hidesDesktopFiles)
        updated.hidesDesktopFiles = *hidesDesktopFiles;
    if (hidesDock)
        updated.hidesDock = *hidesDock;
    publish(updated);
}

void CaptureSetupController::refreshReadiness() {
    m_displays = m_providers.displays();
    if (m_providers.readiness)
        m_readiness = m_providers.readiness(m_configuration.captureFrameRate,
                                            m_configuration.captureCodec,
                                            m_configuration.displayId);
    emit changed();
}

void CaptureSetupController::refreshWindows() {
    const auto token = selectionToken();
    if (!token)
        return;
    try {
        m_windows = m_providers.windows();
        emit changed();
    } catch (const std::exception &e) {
        if (m_selection.isCurrent(*token) && selectedSource() == CaptureSource::window)
            error(QStringLiteral("读取窗口列表失败：%1").arg(QString::fromUtf8(e.what())));
    }
}

RecordingPlan CaptureSetupController::makeRecordingPlan(QRectF pointerCaptureFrame) const {
    if (!target())
        throw RecordingPlanError(RecordingPlanError::Kind::targetDoesNotMatchConfiguration);
    return RecordingPlan::make(*target(), m_configuration, pointerCaptureFrame,
                               m_automaticallyCreatesZooms);
}

void CaptureSetupController::beginRecordingPresentation(const RecordingPlan &plan) {
    m_presenter->beginRecordingPresentation(plan.configuration);
}

void CaptureSetupController::stopPresentation(bool preservingRetiringSelections) {
    m_presenter->stopAll(preservingRetiringSelections);
    if (m_presentationSource) {
        m_presentationSource.reset();
        if (onSelectionPresentationEnded)
            onSelectionPresentationEnded();
    }
}

// The selector may already have closed before the synchronous preflight
// refuses to start. Keep the confirmed target available to retry.
void CaptureSetupController::recordingStartDidNotProceed() {
    if (!m_startRequestedToken)
        return;
    m_startRequestedToken.reset();
    stopPresentation();
    restoreFocus(true);
}

void CaptureSetupController::reset() {
    ++m_focusGeneration;
    m_startRequestedToken.reset();
    m_baselineToken.reset();
    m_baselineConfiguration.reset();
    m_baselineTarget.reset();
    m_selection.reset();
    // Invalidate the session before closing the pickers: a picker that reports
    // cancellation while stopping must already be stale.
    stopPresentation();
}

void CaptureSetupController::wirePresenter() {
    auto *p = m_presenter;
    p->onAreaSelectionChanged = [this](const NormalizedRect &rect) {
        // A finished drag takes effect at once so the start button is live.
        auto updated = m_configuration;
        updated.source = CaptureSource::area;
        updated.area = rect.constrained();
        publish(updated);
    };
    p->onDisplaySelect = [this](const CaptureDisplayInfo &display, quint64 token) {
        confirm({CaptureSelectionTarget::Display{display.id, display.name}}, token);
    };
    p->onDisplayStart = [this](const CaptureDisplayInfo &display, quint64 token) {
        if (confirm({CaptureSelectionTarget::Display{display.id, display.name}}, token))
            requestStart(token);
    };
    p->onDisplayCancel = [this](quint64 token) { cancel(token); };
    const auto confirmWindow = [this](const CaptureWindowInfo &window, quint64 token) {
        m_windows.removeIf([&](const CaptureWindowInfo &w) { return w.id == window.id; });
        m_windows.append(window);
        return confirm({CaptureSelectionTarget::Window{window.id, pickerLabel(window),
                                                       window.applicationIdentifier,
                                                       window.applicationName}},
                       token);
    };
    p->onWindowSelect = [confirmWindow](const CaptureWindowInfo &window, quint64 token) {
        confirmWindow(window, token);
    };
    p->onWindowStart = [this, confirmWindow](const CaptureWindowInfo &window, quint64 token) {
        if (confirmWindow(window, token))
            requestStart(token);
    };
    p->onWindowUnlock = [this](quint64 token) {
        if (!m_selection.unlock(token))
            return;
        auto updated = m_configuration;
        clearTarget(CaptureSource::window, updated);
        publish(updated);
        error(std::nullopt);
    };
    p->onWindowCancel = [this](quint64 token) { cancel(token); };
}

void CaptureSetupController::completeAreaSelection(quint64 token,
                                                   const CaptureAreaSelectionOutcome &outcome) {
    if (!m_selection.isCurrent(token))
        return;
    switch (outcome.kind) {
    case CaptureAreaSelectionOutcomeKind::cancelled:
        cancel(token);
        break;
    case CaptureAreaSelectionOutcomeKind::displayUnavailable:
        cancel(token, outcome.requestedDisplayId
                          ? QStringLiteral("用于区域录制的显示器已断开，请重新选择。")
                          : QStringLiteral("没有找到可用于区域录制的显示器。"));
        break;
    case CaptureAreaSelectionOutcomeKind::selected:
        // The start button (and Enter) go straight into recording; the
        // recording overlay takes over so the selection never disappears.
        if (confirm({CaptureSelectionTarget::Area{outcome.display.id, outcome.display.name,
                                                  outcome.rect}},
                    token))
            requestStart(token);
        break;
    }
}

bool CaptureSetupController::confirm(const CaptureSelectionTarget &target, quint64 token) {
    if (!m_selection.isCurrent(token) || selectedSource() != target.source())
        return false;
    if (m_selection.state().target != target && !m_selection.confirm(target, token))
        return false;
    publish(target.materializing(m_configuration));
    if (target.source() == CaptureSource::display || target.source() == CaptureSource::area)
        refreshReadiness();
    error(std::nullopt);
    return true;
}

void CaptureSetupController::requestStart(quint64 token) {
    if (!m_selection.isCurrent(token) || !target() || m_startRequestedToken == token)
        return;
    m_startRequestedToken = token;
    if (m_baselineToken == token) {
        m_baselineToken.reset();
        m_baselineConfiguration.reset();
        m_baselineTarget.reset();
    }
    if (onStartRequested)
        onStartRequested();
}

void CaptureSetupController::cancel(quint64 token, std::optional<QString> errorMessage) {
    const auto source = selectedSource();
    if (!source || !m_selection.cancel(token))
        return;
    m_startRequestedToken.reset();
    const bool ownsBaseline = m_baselineToken == token;
    const auto baselineConfiguration =
        ownsBaseline ? m_baselineConfiguration : std::optional<CaptureConfiguration>();
    const auto baselineTarget =
        ownsBaseline ? m_baselineTarget : std::optional<CaptureSelectionTarget>();
    m_baselineToken.reset();
    m_baselineConfiguration.reset();
    m_baselineTarget.reset();
    stopPresentation(true);
    if (baselineConfiguration) {
        publish(*baselineConfiguration);
    } else {
        auto updated = m_configuration;
        clearTarget(*source, updated);
        publish(updated);
    }
    if (baselineTarget) {
        const auto restored = m_selection.choose(baselineTarget->source());
        m_selection.confirm(*baselineTarget, restored.token);
    }
    refreshReadiness();
    error(errorMessage);
    restoreFocus(baselineTarget.has_value());
}

void CaptureSetupController::restoreFocus(bool allowingSelectedSource) {
    const auto generation = ++m_focusGeneration;
    QPointer<CaptureSetupController> self(this);
    QTimer::singleShot(0, this, [self, generation, allowingSelectedSource] {
        if (!self || self->m_focusGeneration != generation ||
            (!allowingSelectedSource && self->selectedSource()))
            return;
        if (self->onFocusRestorationRequested)
            self->onFocusRestorationRequested();
    });
}

void CaptureSetupController::publish(CaptureConfiguration replacement) {
    auto normalized = product(std::move(replacement));
    if (normalized == m_configuration)
        return;
    m_configuration = std::move(normalized);
    emit changed();
}

// Normalize unsupported capture frame rates to 60 fps while preserving all
// supported capture rates (24, 30, 45, 60, 90, 120, 165 fps).
CaptureConfiguration CaptureSetupController::product(CaptureConfiguration configuration) {
    if (!isSupportedFrameRate(configuration.captureFrameRate))
        configuration.captureFrameRate = 60;
    return configuration;
}

void CaptureSetupController::clearTarget(CaptureSource source, CaptureConfiguration &c) {
    switch (source) {
    case CaptureSource::display:
        c.displayId.reset();
        c.displayName.reset();
        break;
    case CaptureSource::window:
        c.windowId.reset();
        c.windowName.reset();
        c.selectedApplicationBundleIdentifier.reset();
        c.selectedApplicationName.reset();
        break;
    case CaptureSource::area:
        c.area.reset();
        break;
    case CaptureSource::device:
        c.deviceId.reset();
        c.deviceName.reset();
        break;
    }
}
} // namespace dogsc
