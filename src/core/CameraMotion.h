// RecorderCore/CameraMotion.swift evaluator. Copyright (c) 2026 神烦老狗. MIT.
#pragma once
#include "ProjectTimeline.h"
namespace dogsc {
struct CameraMotionSample {
    CompositionPoint position;
    double size = 0, aspectRatio = 1, cornerFraction = 0, fullscreenProgress = 0, opacity = 1;
};
class CameraMotionTrack {
  public:
    explicit CameraMotionTrack(QVector<CameraMotionClip> clips);
    const QVector<CameraMotionClip> &clips() const {
        return m_clips;
    }
    CameraMotionSample sample(double time, const CameraMotionState &base, double cameraAspectRatio,
                              double canvasAspectRatio, const MotionStyle &motion = {}) const;

  private:
    QVector<CameraMotionClip> m_clips;
    bool m_indexed = false;
    bool touchesNext(qsizetype index) const;
    std::optional<CameraMotionSample> returnFalloff(qsizetype index, const CameraMotionSample &base,
                                                    double time, double cameraAspect,
                                                    double canvasAspect,
                                                    const MotionStyle &motion) const;
    CameraMotionSample scanningSample(double time, const CameraMotionSample &base,
                                      double cameraAspect, double canvasAspect,
                                      const MotionStyle &motion) const;
};
} // namespace dogsc
