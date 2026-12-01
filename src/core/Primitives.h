// Source-corresponding pure contracts; see docs/source-map.json. MIT.
#pragma once
#include "Geometry.h"
#include "Timeline.h"
#include <QSizeF>
#include <QString>
#include <algorithm>
#include <optional>
namespace dogsc {
struct HexColor {
    bool operator==(const HexColor &) const = default;
    quint32 rgb24 = 0;
    static std::optional<HexColor> parse(const QString &source);
    QString hexString() const;
    static constexpr quint32 white = 0xffffff, black = 0, defaultBackground = 0x2d3342;
};
struct MediaTimeRange {
    double start = 0, duration = 0;
    bool operator==(const MediaTimeRange &) const = default;
    static std::optional<MediaTimeRange> create(double start, double duration);
    double end() const {
        return start + duration;
    }
    std::optional<int> bucketIndex(double timestamp, int bucketCount) const;
};
struct ZoomBezierCurve {
    double x1 = 0, y1 = 0, x2 = 1, y2 = 1;
    ZoomBezierCurve(double x1, double y1, double x2, double y2);
    CompositionPoint point(double parameter) const;
    double value(double normalizedTime) const;
    bool operator==(const ZoomBezierCurve &) const = default;
};
enum class ElementMotionCurve { smooth, swift, gentle };
enum class RecorderTransitionStage {
    idle,
    checkingPermissions,
    creatingProject,
    startingCamera,
    startingMicrophone,
    startingPrimaryCapture,
    aligningTimeline,
    finalizingTracks,
    validatingRecording,
    savingProject,
    discardingRecording,
    openingEditor
};
double elementMotionProgress(double linearProgress, ElementMotionCurve curve);
QVector<PointerEvent> alignPointerTimeline(QVector<PointerEvent> events, double startOffset,
                                           double sourceStartTime);
double customAspectRatio(double width, double height);
qint64 exportVideoBitrate(int width, int height, int fps);
struct EditorWorkspaceLayout {
    QSizeF size;
    std::optional<QSizeF> screenSize;
    double compression() const;
    double value(double regular, double compact) const;
    bool isCompact() const {
        return compression() > 0;
    }
    double chromeScale() const {
        return value(1, .86);
    }
    double toolbarHeight() const {
        return value(72, 56);
    }
    double outerInset() const {
        return value(16, 10);
    }
    double timelineGap() const {
        return value(12, 8);
    }
    double surfaceRadius() const {
        return 20 * chromeScale();
    }
    double inspectorLogicalWidth() const {
        return value(std::clamp(size.width() * .23, 384.0, 432.0), 384);
    }
    double inspectorWidth() const {
        return inspectorLogicalWidth() * chromeScale();
    }
    double railWidth() const {
        return 72 * chromeScale();
    }
    double workspaceEdge() const {
        return value(40, 12);
    }
    double workspaceGap() const {
        return value(60, 16);
    }
    double canvasToolbarOffset() const {
        return 46 * chromeScale();
    }
    bool compactTimelineControls() const {
        return isCompact() && size.width() < 1320;
    }
    bool iconOnlyTimelineControls() const {
        return isCompact() && size.width() < 1120;
    }
    double timelineHeight(std::optional<double> preferred, double availableHeight) const;
};
} // namespace dogsc
