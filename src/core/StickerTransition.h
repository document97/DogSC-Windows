// RecorderCore/StickerTransition.swift. Copyright (c) 2026 神烦老狗. MIT.
#pragma once
#include "ProjectTimeline.h"
namespace dogsc {
struct StickerBackdropScene {
    double screenSuppression = 0, cameraSuppression = 0, screenBlur = 0, cameraBlur = 0;
    void merge(const StickerBackdropScene &other);
    StickerBackdropScene interpolated(const StickerBackdropScene &other, double progress) const;
    static StickerBackdropScene fromClip(const StickerClip &clip, double visibility);
    bool operator==(const StickerBackdropScene &) const = default;
};
struct StickerTransitionSample {
    StickerClip clip;
    double visibility = 0;
    StickerAnimationPreset preset = StickerAnimationPreset::none;
    double progress = 0;
};
struct StickerTrackSample {
    QVector<StickerTransitionSample> stickers;
    StickerBackdropScene backdrop;
};
class StickerTransitionTrack {
  public:
    explicit StickerTransitionTrack(QVector<StickerClip> clips);
    bool hasJoinedEntry(const QString &id) const;
    StickerTrackSample sample(double time, bool suppressesInitialEntry = false) const;

  private:
    struct Entry {
        StickerClip clip;
        double enterDuration = 0, exitDuration = 0;
        std::optional<qsizetype> entryJoin, exitJoin;
        double joinEnterDuration() const;
        double joinExitDuration() const;
    };
    struct Join {
        double start = 0, end = 0;
        StickerBackdropScene outgoing, incoming;
        ElementMotionCurve curve = ElementMotionCurve::swift;
        bool contains(double time) const {
            return time >= start && time < end;
        }
        double progress(double time) const;
    };
    struct Bridge {
        double start = 0, end = 0;
        StickerBackdropScene treatment;
        bool contains(double time) const {
            return time >= start && time < end;
        }
    };
    struct SpanRef {
        double start = 0, end = 0;
        qsizetype index = 0;
    };
    QVector<Entry> m_entries;
    QVector<Join> m_joins;
    QVector<Bridge> m_bridges;
    QVector<SpanRef> m_entryOrder;
    QVector<double> m_entryPrefixMaxEnd;
    QVector<SpanRef> m_joinOrder;
    QVector<double> m_joinPrefixMaxEnd;
    QVector<SpanRef> m_bridgeOrder;
    QVector<double> m_bridgePrefixMaxEnd;
};
} // namespace dogsc
