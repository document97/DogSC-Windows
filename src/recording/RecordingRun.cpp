#include "recording/RecordingRun.h"
#include <cmath>
namespace dogsc {
namespace {
template <class... Ts> struct Overloaded : Ts... {
    using Ts::operator()...;
};
} // namespace

CaptureSource CaptureSelectionTarget::source() const {
    return std::visit(Overloaded{[](const Display &) { return CaptureSource::display; },
                                 [](const Window &) { return CaptureSource::window; },
                                 [](const Area &) { return CaptureSource::area; },
                                 [](const CameraOnly &) { return CaptureSource::cameraOnly; }},
                      value);
}

CaptureConfiguration CaptureSelectionTarget::materializing(CaptureConfiguration result) const {
    result.source = source();
    result.displayId.reset();
    result.displayName.reset();
    result.windowId.reset();
    result.windowName.reset();
    result.selectedApplicationBundleIdentifier.reset();
    result.selectedApplicationName.reset();
    result.area.reset();
    result.deviceId.reset();
    result.deviceName.reset();
    std::visit(Overloaded{[&](const Display &d) {
                              result.displayId = d.id;
                              result.displayName = d.name;
                          },
                          [&](const Window &w) {
                              result.windowId = w.id;
                              result.windowName = w.name;
                              result.selectedApplicationBundleIdentifier =
                                  w.applicationBundleIdentifier;
                              result.selectedApplicationName = w.applicationName;
                              if (result.systemAudioScope == SystemAudioScope::selectedApplication &&
                                  !w.applicationBundleIdentifier && !result.systemAudioProcessId)
                                  result.systemAudioScope = SystemAudioScope::all;
                          },
                          [&](const Area &a) {
                              result.displayId = a.displayId;
                              result.displayName = a.displayName;
                              result.area = a.rect.constrained();
                              if (!result.systemAudioProcessId)
                                  result.systemAudioScope = SystemAudioScope::all;
                          },
                          [&](const CameraOnly &) {
                              result.recordsSystemAudio = false;
                              result.systemAudioScope = SystemAudioScope::all;
                              result.recordsCamera = true;
                          }},
               value);
    return result;
}

RecordingPlanError::RecordingPlanError(Kind kind)
    : std::runtime_error(message(kind).toStdString()), kind(kind) {}

QString RecordingPlanError::message(Kind kind) {
    switch (kind) {
    case Kind::targetDoesNotMatchConfiguration:
        return QStringLiteral("录制目标已变更，请重新选择显示器、窗口或区域。");
    case Kind::invalidDisplay:
        return QStringLiteral("请先选择要录制的显示器。");
    case Kind::invalidWindow:
        return QStringLiteral("请先选择要录制的窗口。");
    case Kind::invalidArea:
        return QStringLiteral("请先拖动选择要录制的区域。");
    case Kind::displayUnavailable:
        return QStringLiteral("已选择的显示器已断开，请重新选择。");
    case Kind::windowUnavailable:
        return QStringLiteral("已选择的窗口已关闭，请重新选择。");
    case Kind::missingCamera:
        return QStringLiteral("已开启摄像头，但没有选择可用的摄像头。");
    case Kind::missingMicrophone:
        return QStringLiteral("已开启麦克风，但没有选择可用的麦克风。");
    }
    return {};
}

RecordingPlan RecordingPlan::make(const CaptureSelectionTarget &target,
                                  const CaptureConfiguration &configuration,
                                  QRectF pointerCaptureFrame, bool automaticallyCreatesZooms) {
    using K = RecordingPlanError::Kind;
    if (target.materializing(configuration) != configuration)
        throw RecordingPlanError(K::targetDoesNotMatchConfiguration);
    std::visit(Overloaded{[](const CaptureSelectionTarget::Display &d) {
                              if (d.id == 0) throw RecordingPlanError(K::invalidDisplay);
                          },
                          [](const CaptureSelectionTarget::Window &w) {
                              if (w.id == 0) throw RecordingPlanError(K::invalidWindow);
                          },
                          [](const CaptureSelectionTarget::Area &a) {
                              const auto &r = a.rect;
                              if (!a.displayId || r != r.constrained() || !std::isfinite(r.x) ||
                                  !std::isfinite(r.y) || !std::isfinite(r.width) ||
                                  !std::isfinite(r.height))
                                  throw RecordingPlanError(K::invalidArea);
                          },
                          [](const CaptureSelectionTarget::CameraOnly &) {}},
               target.value);
    if (configuration.recordsCamera && configuration.cameraDeviceId.value_or(QString()).isEmpty())
        throw RecordingPlanError(K::missingCamera);
    if (configuration.recordsMicrophone &&
        configuration.microphoneDeviceId.value_or(QString()).isEmpty())
        throw RecordingPlanError(K::missingMicrophone);
    RecordingPlan plan{target, configuration, {}, pointerCaptureFrame, automaticallyCreatesZooms};
    if (configuration.recordsCamera)
        plan.inputDeviceRequests.append(
            {CaptureInputDeviceRole::camera, *configuration.cameraDeviceId});
    if (configuration.recordsMicrophone)
        plan.inputDeviceRequests.append(
            {CaptureInputDeviceRole::microphone, *configuration.microphoneDeviceId});
    return plan;
}

RecordingPlan RecordingPlan::makeCameraOnly(const CaptureConfiguration &inputs) {
    using K = RecordingPlanError::Kind;
    if (!inputs.recordsCamera || inputs.cameraDeviceId.value_or(QString()).isEmpty())
        throw RecordingPlanError(K::missingCamera);
    CaptureConfiguration config;
    config.source = CaptureSource::cameraOnly;
    config.captureFrameRate = inputs.captureFrameRate;
    config.captureCodec = inputs.captureCodec;
    config.captureResolutionLimit = inputs.captureResolutionLimit;
    config.recordsSystemAudio = false;
    config.systemAudioScope = SystemAudioScope::all;
    config.recordsCamera = true;
    config.cameraDeviceId = inputs.cameraDeviceId;
    config.cameraDeviceName = inputs.cameraDeviceName;
    config.cameraCaptureResolution = inputs.cameraCaptureResolution;
    config.recordsMicrophone = inputs.recordsMicrophone;
    config.microphoneDeviceId = inputs.microphoneDeviceId;
    config.microphoneDeviceName = inputs.microphoneDeviceName;
    return make(CaptureSelectionTarget{CaptureSelectionTarget::CameraOnly{}}, config, QRectF(),
                false);
}

QString RecordingPlan::primaryRecordingRelativePath() const {
    if (configuration.source == CaptureSource::cameraOnly)
        return QStringLiteral("media/camera-0001.mov");
    return configuration.captureCodec == CaptureCodec::proRes422
               ? QStringLiteral("media/screen-0001.mov")
               : QStringLiteral("media/screen-0001.mp4");
}

MediaManifest RecordingPlan::initialMediaManifest() const {
    MediaManifest manifest;
    manifest.screen.relativePath = primaryRecordingRelativePath();
    if (configuration.source != CaptureSource::cameraOnly && configuration.recordsCamera)
        manifest.camera = MediaReference{QStringLiteral("media/camera-0001.mov")};
    if (configuration.recordsMicrophone)
        manifest.microphone = MediaReference{QStringLiteral("media/microphone.m4a")};
    if (configuration.source != CaptureSource::cameraOnly)
        manifest.pointerEvents = MediaReference{QStringLiteral("events/pointer.jsonl")};
    return manifest;
}

void RecordingPlan::validateAvailability(const QSet<quint32> &displayIds,
                                         const QSet<quint32> &windowIds) const {
    using K = RecordingPlanError::Kind;
    std::visit(Overloaded{[&](const CaptureSelectionTarget::Display &d) {
                              if (!displayIds.contains(d.id))
                                  throw RecordingPlanError(K::displayUnavailable);
                          },
                          [&](const CaptureSelectionTarget::Area &a) {
                              if (!a.displayId || !displayIds.contains(*a.displayId))
                                  throw RecordingPlanError(K::displayUnavailable);
                          },
                          [&](const CaptureSelectionTarget::Window &w) {
                              if (!windowIds.contains(w.id))
                                  throw RecordingPlanError(K::windowUnavailable);
                          },
                          [](const CaptureSelectionTarget::CameraOnly &) {}},
               target.value);
}

RecordingRun RecordingRunState::begin(const RecordingPlan &plan, QUuid id) {
    m_active = RecordingRun{id, plan, 0};
    return *m_active;
}

bool RecordingRunState::isCurrent(const QUuid &id) const {
    return m_active && m_active->id == id;
}

bool RecordingRunState::markStarted(RecordingStartedTrack track, const QUuid &id) {
    if (!isCurrent(id)) return false;
    m_active->startedTracks |= quint8(track);
    return true;
}

std::optional<RecordingRun> RecordingRunState::end(const QUuid &id) {
    if (!isCurrent(id)) return std::nullopt;
    return std::exchange(m_active, std::nullopt);
}
} // namespace dogsc
