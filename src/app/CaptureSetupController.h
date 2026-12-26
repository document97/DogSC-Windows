#pragma once
#include "platform/windows/CaptureCatalog.h"
#include <QObject>
#include <functional>
namespace dogsc {
enum class CaptureAreaSelectionOutcomeKind { cancelled, displayUnavailable, selected };
struct CaptureAreaSelectionOutcome {
    CaptureAreaSelectionOutcomeKind kind = CaptureAreaSelectionOutcomeKind::cancelled;
    std::optional<quint32> requestedDisplayId; // displayUnavailable
    CaptureDisplayInfo display;                // selected
    NormalizedRect rect;                       // selected
};

// The on-screen pickers (display highlight, window hover, area drag). They
// report back through the callbacks with the token of the session they serve.
class CaptureSetupSelectorPresenting {
  public:
    virtual ~CaptureSetupSelectorPresenting() = default;
    std::function<void(const CaptureDisplayInfo &, quint64)> onDisplaySelect, onDisplayStart;
    std::function<void(const CaptureWindowInfo &, quint64)> onWindowSelect, onWindowStart;
    std::function<void(quint64)> onDisplayCancel, onWindowUnlock, onWindowCancel;
    std::function<void(const NormalizedRect &)> onAreaSelectionChanged;
    using AreaCompletion = std::function<void(quint64, const CaptureAreaSelectionOutcome &)>;
    virtual void startDisplay(const QVector<CaptureDisplayInfo> &, quint64 token) = 0;
    virtual void startWindow(quint64 token) = 0;
    virtual void startArea(std::optional<quint32> displayId, quint64 token, AreaCompletion) = 0;
    virtual void stopAll(bool preservingRetiringSelections) = 0;
    virtual void beginRecordingPresentation(const CaptureConfiguration &) = 0;
};

struct CaptureSetupProviders {
    std::function<QVector<CaptureDisplayInfo>()> displays = CaptureCatalog::displays;
    std::function<QVector<CaptureWindowInfo>()> windows = CaptureCatalog::windows;
    std::function<CaptureReadiness(int, CaptureCodec, std::optional<quint32>)> readiness;
};

// CaptureSetupController: the setup island's source choice. Choosing a source
// opens its picker; the picker confirms a target (or the user cancels, which
// restores the previous target); a start request goes to onStartRequested.
class CaptureSetupController : public QObject {
    Q_OBJECT
  public:
    CaptureSetupController(CaptureConfiguration, CaptureSetupSelectorPresenting *,
                           CaptureSetupProviders, QObject *parent = nullptr);
    const CaptureConfiguration &configuration() const {
        return m_configuration;
    }
    const QVector<CaptureDisplayInfo> &availableDisplays() const {
        return m_displays;
    }
    const QVector<CaptureWindowInfo> &availableWindows() const {
        return m_windows;
    }
    const CaptureReadiness &readiness() const {
        return m_readiness;
    }
    std::optional<CaptureSource> selectedSource() const {
        return m_selection.state().selectedSource();
    }
    const std::optional<CaptureSelectionTarget> &target() const {
        return m_selection.state().target;
    }
    std::optional<quint64> selectionToken() const {
        const auto &session = m_selection.state().session;
        return session ? std::optional(session->token) : std::nullopt;
    }
    bool canStartRecording() const {
        return m_selection.state().canStartRecording();
    }
    bool automaticallyCreatesZooms() const {
        return m_automaticallyCreatesZooms;
    }

    std::function<void()> onStartRequested, onSelectionPresentationEnded, onFocusRestorationRequested;
    std::function<void(const std::optional<QString> &)> onError;
    std::function<void(CaptureSource)> onSelectionPresentationStarted;
    std::function<std::optional<quint32>()> recorderDisplayId;

    void selectSource(CaptureSource);
    void replaceConfiguration(const CaptureConfiguration &);
    void setResolutionLimit(CaptureResolutionLimit);
    void setCaptureCodec(CaptureCodec);
    void setCaptureFrameRate(int fps);
    void setWindowCaptureCompactHevc(bool enabled);
    void setRecordsKeyboardHints(bool enabled);
    void setSystemAudio(bool enabled, std::optional<SystemAudioScope> = {},
                        std::optional<quint32> processId = {},
                        std::optional<QString> appName = {});
    const QVector<CaptureWindowInfo> &windows() const {
        return m_windows;
    }
    void setCamera(const std::optional<CaptureInputDeviceInfo> &);
    void setCameraCaptureResolution(const std::optional<CameraCaptureResolution> &);
    bool clearCamera(const std::optional<QString> &ifMatching);
    void setMicrophone(const std::optional<CaptureInputDeviceInfo> &);
    bool clearMicrophone(const std::optional<QString> &ifMatching);
    void setSurfaceVisibility(std::optional<bool> hidesDesktopFiles, std::optional<bool> hidesDock);
    void refreshReadiness();
    void refreshWindows();
    RecordingPlan makeRecordingPlan(QRectF pointerCaptureFrame) const;
    void beginRecordingPresentation(const RecordingPlan &);
    void stopPresentation(bool preservingRetiringSelections = false);
    void recordingStartDidNotProceed();
    void reset();
  signals:
    void changed();

  private:
    void wirePresenter();
    void completeAreaSelection(quint64 token, const CaptureAreaSelectionOutcome &);
    bool confirm(const CaptureSelectionTarget &, quint64 token);
    void requestStart(quint64 token);
    void cancel(quint64 token, std::optional<QString> errorMessage = {});
    void restoreFocus(bool allowingSelectedSource);
    void publish(CaptureConfiguration);
    static CaptureConfiguration product(CaptureConfiguration);
    static void clearTarget(CaptureSource, CaptureConfiguration &);
    void error(const std::optional<QString> &message) {
        if (onError)
            onError(message);
    }

    CaptureConfiguration m_configuration;
    CaptureSetupSelectorPresenting *m_presenter;
    CaptureSetupProviders m_providers;
    CaptureSelectionCoordinator m_selection;
    QVector<CaptureDisplayInfo> m_displays;
    QVector<CaptureWindowInfo> m_windows;
    CaptureReadiness m_readiness;
    bool m_automaticallyCreatesZooms = true;
    quint64 m_focusGeneration = 0;
    std::optional<quint64> m_startRequestedToken, m_baselineToken;
    std::optional<CaptureConfiguration> m_baselineConfiguration;
    std::optional<CaptureSelectionTarget> m_baselineTarget;
    std::optional<CaptureSource> m_presentationSource;
};
} // namespace dogsc
