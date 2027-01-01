// Ports RecorderCore/MediaRotation.swift. Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include <QJsonObject>
#include <algorithm>
#include <cmath>
#include <optional>
#include "Geometry.h"

namespace dogsc {

// A clip-local correction applied after the source crop and before canvas
// placement. Quarter turns keep the whole frame. Straightening fills the
// resulting rectangle, without changing its aspect as the slider moves.
struct MediaRotation {
    static constexpr double kMinAdjustment = -45.0;
    static constexpr double kMaxAdjustment = 45.0;

    int quarterTurns = 0;
    double adjustment = 0.0;

    constexpr MediaRotation() = default;
    MediaRotation(int turns, double degrees) {
        quarterTurns = ((turns % 4) + 4) % 4;
        const double clamped =
            std::isfinite(degrees) ? std::clamp(degrees, kMinAdjustment, kMaxAdjustment) : 0.0;
        adjustment = std::round(clamped * 10.0) / 10.0;
        if (adjustment == -0.0)
            adjustment = 0.0;
    }

    bool operator==(const MediaRotation &) const = default;

    bool isIdentity() const {
        return quarterTurns == 0 && std::abs(adjustment) < 1e-6;
    }
    std::optional<MediaRotation> nonIdentity() const {
        return isIdentity() ? std::nullopt : std::optional<MediaRotation>(*this);
    }
    bool swapsAxes() const {
        return (quarterTurns % 2) != 0;
    }
    double totalDegrees() const {
        return double(quarterTurns) * 90.0 + adjustment;
    }

    // Input and output use top-left normalized coordinates (0..1).
    struct Transform {
        double sourceAspect = 1.0;
        bool swapsAxes = false;
        double cosine = 1.0;
        double sine = 0.0;

        bool operator==(const Transform &) const = default;

        Transform() = default;
        Transform(const MediaRotation &rotation, double aspect) {
            sourceAspect = (std::isfinite(aspect) && aspect > 0.0) ? aspect : 1.0;
            swapsAxes = rotation.swapsAxes();
            constexpr double kPi = 3.14159265358979323846;
            const double angle = rotation.adjustment * kPi / 180.0;
            const double c = std::cos(angle);
            const double s = std::sin(angle);
            // Maximum of the two inverse-rotated box extents so straightening
            // fills the frame without changing its aspect ratio.
            const double scale = c + std::abs(s) * std::max(sourceAspect, 1.0 / sourceAspect);
            switch (rotation.quarterTurns) {
            case 1:
                cosine = -s * scale;
                sine = c * scale;
                break;
            case 2:
                cosine = -c * scale;
                sine = -s * scale;
                break;
            case 3:
                cosine = s * scale;
                sine = -c * scale;
                break;
            default:
                cosine = c * scale;
                sine = s * scale;
                break;
            }
        }

        double outputAspect() const {
            return swapsAxes ? (1.0 / sourceAspect) : sourceAspect;
        }

        CompositionPoint forward(CompositionPoint point) const {
            const double x = (point.x - 0.5) * sourceAspect;
            const double y = point.y - 0.5;
            return {0.5 + (cosine * x - sine * y) / (swapsAxes ? 1.0 : sourceAspect),
                    0.5 + (sine * x + cosine * y) / (swapsAxes ? sourceAspect : 1.0)};
        }

        CompositionPoint inverse(CompositionPoint point) const {
            const double x = (point.x - 0.5) * (swapsAxes ? 1.0 : sourceAspect);
            const double y = (point.y - 0.5) * (swapsAxes ? sourceAspect : 1.0);
            const double det = cosine * cosine + sine * sine;
            if (det <= 1e-12)
                return point;
            return {0.5 + (cosine * x + sine * y) / (sourceAspect * det),
                    0.5 + (-sine * x + cosine * y) / det};
        }
    };

    static std::optional<MediaRotation> decodeOptional(const QJsonObject &obj) {
        if (obj.isEmpty())
            return std::nullopt;
        const int turns = obj.value(QStringLiteral("quarterTurns")).toInt(0);
        const double adj = obj.value(QStringLiteral("adjustment")).toDouble(0.0);
        return MediaRotation(turns, adj).nonIdentity();
    }

    QJsonObject encode() const {
        return QJsonObject{
            {QStringLiteral("quarterTurns"), quarterTurns},
            {QStringLiteral("adjustment"), adjustment},
        };
    }
};

} // namespace dogsc
