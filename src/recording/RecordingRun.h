#pragma once
#include "core/CaptureConfiguration.h"
#include "core/MediaTimeline.h"
#include <QRectF>
#include <QSet>
#include <QUuid>
#include <stdexcept>
#include <variant>
namespace dogsc {
// A confirmed source target. Only this value may materialize a target.
struct CaptureSelectionTarget {
    struct Display {
        bool operator==(const Display &) const = default;
        quint32 id = 0;
        QString name;
    };
    struct Window {
        bool operator==(const Window &) const = default;
        quint32 id = 0;
        QString name;
        std::optional<QString> applicationBundleIdentifier, applicationName;
    };
    struct Area {
        bool operator==(const Area &) const = default;
        std::optional<quint32> displayId;
        std::optional<QString> displayName;
        NormalizedRect rect;
    };
    struct CameraOnly {
        bool operator==(const CameraOnly &) const = default;
    };
    bool operator==(const CaptureSelectionTarget &) const = default;
    // iOS device recording is not offered on Windows; CaptureSource::device
    // remains only so projects recorded on macOS still open.
    std::variant<Display, Window, Area, CameraOnly> value;
    CaptureSource source() const;
    CaptureConfiguration materializing(CaptureConfiguration base) const;
};
struct RecordingPlanError : std::runtime_error {
    enum class Kind {
        targetDoesNotMatchConfiguration,
        invalidDisplay,
        invalidWindow,
        invalidArea,
        displayUnavailable,
        windowUnavailable,
        missingCamera,
        missingMicrophone
    };
    Kind kind;
    explicit RecordingPlanError(Kind);
    static QString message(Kind);
};
enum class CaptureInputDeviceRole { camera, microphone };
struct CaptureInputDeviceRequest {
    bool operator==(const CaptureInputDeviceRequest &) const = default;
    CaptureInputDeviceRole role;
    QString uniqueId;
};
// Planned exactly once at the setup -> preparing boundary; every track
// decision remains a value snapshot for the complete lifetime of the run.
struct RecordingPlan {
    bool operator==(const RecordingPlan &) const = default;
    CaptureSelectionTarget target;
    CaptureConfiguration configuration;
    QVector<CaptureInputDeviceRequest> inputDeviceRequests;
    QRectF pointerCaptureFrame;
    bool automaticallyCreatesZooms = true;
    // Throws RecordingPlanError.
    static RecordingPlan make(const CaptureSelectionTarget &, const CaptureConfiguration &,
                              QRectF pointerCaptureFrame, bool automaticallyCreatesZooms = true);
    static RecordingPlan makeCameraOnly(const CaptureConfiguration &inputs);
    QString primaryRecordingRelativePath() const;
    MediaManifest initialMediaManifest() const;
    void validateAvailability(const QSet<quint32> &displayIds,
                              const QSet<quint32> &windowIds) const;
};
enum class RecordingStartedTrack : quint8 {
    screen = 1 << 0,
    camera = 1 << 2,
    microphone = 1 << 3,
    pointer = 1 << 4
};
struct RecordingRun {
    bool operator==(const RecordingRun &) const = default;
    QUuid id;
    RecordingPlan plan;
    quint8 startedTracks = 0;
    bool hasStarted(RecordingStartedTrack track) const {
        return startedTracks & quint8(track);
    }
};
// Replacing an active run makes every late completion carrying its previous
// ID unable to mutate the new run.
class RecordingRunState {
  public:
    RecordingRun begin(const RecordingPlan &, QUuid id = QUuid::createUuid());
    bool isCurrent(const QUuid &id) const;
    bool markStarted(RecordingStartedTrack, const QUuid &id);
    std::optional<RecordingRun> end(const QUuid &id);
    const std::optional<RecordingRun> &active() const {
        return m_active;
    }

  private:
    std::optional<RecordingRun> m_active;
};
} // namespace dogsc
