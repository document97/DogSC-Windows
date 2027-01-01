#include "StickerTransition.h"
#include <QSet>
#include <QVarLengthArray>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
namespace dogsc {
namespace {
constexpr double endpointTolerance = .0000001;
}
void StickerBackdropScene::merge(const StickerBackdropScene &other) {
    screenSuppression = std::max(screenSuppression, other.screenSuppression);
    cameraSuppression = std::max(cameraSuppression, other.cameraSuppression);
    screenBlur = std::max(screenBlur, other.screenBlur);
    cameraBlur = std::max(cameraBlur, other.cameraBlur);
}
StickerBackdropScene StickerBackdropScene::interpolated(const StickerBackdropScene &other,
                                                        double t) const {
    auto mix = [t](double a, double b) { return a + (b - a) * t; };
    return {mix(screenSuppression, other.screenSuppression),
            mix(cameraSuppression, other.cameraSuppression), mix(screenBlur, other.screenBlur),
            mix(cameraBlur, other.cameraBlur)};
}
StickerBackdropScene StickerBackdropScene::fromClip(const StickerClip &c, double visibility) {
    return {c.hidesScreen ? visibility : 0, c.hidesCamera ? visibility : 0,
            c.hidesScreen ? 0 : std::max(c.backdropBlur, 0.0) * visibility,
            c.backdropBlurIncludesCamera ? std::max(c.backdropBlur, 0.0) * visibility : 0};
}
double StickerTransitionTrack::Entry::joinEnterDuration() const {
    return clip.animation == StickerAnimationPreset::none ? 0 : enterDuration;
}
double StickerTransitionTrack::Entry::joinExitDuration() const {
    return clip.exitAnimation.value_or(automaticStickerExit(clip.animation)) ==
                   StickerAnimationPreset::none
               ? 0
               : exitDuration;
}
double StickerTransitionTrack::Join::progress(double time) const {
    if (!(end > start))
        return time >= end ? 1 : 0;
    return std::clamp((time - start) / (end - start), 0.0, 1.0);
}
StickerTransitionTrack::StickerTransitionTrack(QVector<StickerClip> clips) {
    clips.erase(std::remove_if(clips.begin(), clips.end(),
                               [](const auto &c) {
                                   return !std::isfinite(c.timing.startTime) ||
                                          !std::isfinite(c.timing.duration) ||
                                          c.timing.duration <= 0;
                               }),
                clips.end());
    std::stable_sort(clips.begin(), clips.end(), [](const auto &a, const auto &b) {
        return a.layerIndex == b.layerIndex ? a.id.toUpper() < b.id.toUpper()
                                            : a.layerIndex < b.layerIndex;
    });
    for (auto &c : clips) {
        const double enter = std::max(c.enterDuration, 0.0), exit = std::max(c.exitDuration, 0.0),
                     total = enter + exit;
        const double scale = total > c.timing.duration && total > 0 ? c.timing.duration / total : 1;
        m_entries.push_back(
            {std::move(c), enter * scale, exit * scale, std::nullopt, std::nullopt});
    }
    struct Endpoint {
        double time;
        qsizetype index;
        bool isStart;
    };
    QVector<Endpoint> endpoints;
    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        endpoints.push_back({m_entries[i].clip.timing.startTime, i, true});
        endpoints.push_back({m_entries[i].clip.timing.endTime(), i, false});
    }
    std::stable_sort(endpoints.begin(), endpoints.end(),
                     [](const auto &a, const auto &b) { return a.time < b.time; });
    qsizetype cursor = 0;
    while (cursor < endpoints.size()) {
        const double boundary = endpoints[cursor].time;
        QVector<qsizetype> outgoing, incoming;
        do {
            const auto &e = endpoints[cursor++];
            (e.isStart ? incoming : outgoing).push_back(e.index);
        } while (cursor < endpoints.size() &&
                 endpoints[cursor].time - boundary <= endpointTolerance);
        QSet<qsizetype> shared;
        for (const auto i : outgoing)
            if (incoming.contains(i))
                shared.insert(i);
        outgoing.erase(std::remove_if(outgoing.begin(), outgoing.end(),
                                      [&](auto i) { return shared.contains(i); }),
                       outgoing.end());
        incoming.erase(std::remove_if(incoming.begin(), incoming.end(),
                                      [&](auto i) { return shared.contains(i); }),
                       incoming.end());
        if (outgoing.isEmpty() || incoming.isEmpty())
            continue;
        double before = m_entries[outgoing[0]].joinExitDuration(),
               after = m_entries[incoming[0]].joinEnterDuration(),
               firstEnd = m_entries[outgoing[0]].clip.timing.endTime(),
               lastStart = m_entries[incoming[0]].clip.timing.startTime;
        StickerBackdropScene from, to;
        for (const auto i : outgoing) {
            before = std::min(before, m_entries[i].joinExitDuration());
            firstEnd = std::min(firstEnd, m_entries[i].clip.timing.endTime());
            from.merge(StickerBackdropScene::fromClip(m_entries[i].clip, 1));
        }
        for (const auto i : incoming) {
            after = std::min(after, m_entries[i].joinEnterDuration());
            lastStart = std::max(lastStart, m_entries[i].clip.timing.startTime);
            to.merge(StickerBackdropScene::fromClip(m_entries[i].clip, 1));
        }
        const qsizetype join = m_joins.size(),
                        curveIndex = *std::max_element(incoming.cbegin(), incoming.cend());
        m_joins.push_back({firstEnd - before, lastStart + after, from, to,
                           m_entries[curveIndex].clip.animationCurve});
        for (const auto i : outgoing)
            m_entries[i].exitJoin = join;
        for (const auto i : incoming)
            m_entries[i].entryJoin = join;
    }
    QVector<qsizetype> ordered(m_entries.size());
    std::iota(ordered.begin(), ordered.end(), qsizetype(0));
    std::stable_sort(ordered.begin(), ordered.end(), [&](auto a, auto b) {
        const auto &x = m_entries[a].clip.timing, &y = m_entries[b].clip.timing;
        return x.startTime == y.startTime ? x.endTime() < y.endTime() : x.startTime < y.startTime;
    });
    for (qsizetype offset = 0; offset < ordered.size(); ++offset) {
        const auto &outgoing = m_entries[ordered[offset]];
        for (qsizetype j = offset + 1; j < ordered.size(); ++j) {
            const auto &incoming = m_entries[ordered[j]];
            if (!(incoming.clip.timing.startTime <
                  outgoing.clip.timing.endTime() - endpointTolerance))
                break;
            if (!(incoming.clip.timing.endTime() > outgoing.clip.timing.endTime()))
                continue;
            const double start = outgoing.clip.timing.endTime() - outgoing.joinExitDuration(),
                         end = incoming.clip.timing.startTime + incoming.joinEnterDuration();
            if (!(end > start))
                continue;
            const auto from = StickerBackdropScene::fromClip(outgoing.clip, 1),
                       to = StickerBackdropScene::fromClip(incoming.clip, 1);
            StickerBackdropScene treatment{std::min(from.screenSuppression, to.screenSuppression),
                                           std::min(from.cameraSuppression, to.cameraSuppression),
                                           std::min(from.screenBlur, to.screenBlur),
                                           std::min(from.cameraBlur, to.cameraBlur)};
            if (!(treatment == StickerBackdropScene{}))
                m_bridges.push_back({start, end, treatment});
        }
    }

    auto buildSpanIndex = [](QVector<SpanRef> &order, QVector<double> &prefixMax) {
        std::stable_sort(order.begin(), order.end(), [](const SpanRef &a, const SpanRef &b) {
            return a.start < b.start;
        });
        prefixMax.resize(order.size());
        double maxEnd = -std::numeric_limits<double>::infinity();
        for (qsizetype i = 0; i < order.size(); ++i) {
            maxEnd = std::max(maxEnd, order[i].end);
            prefixMax[i] = maxEnd;
        }
    };
    m_bridgeOrder.reserve(m_bridges.size());
    for (qsizetype i = 0; i < m_bridges.size(); ++i)
        m_bridgeOrder.push_back({m_bridges[i].start, m_bridges[i].end, i});
    buildSpanIndex(m_bridgeOrder, m_bridgePrefixMaxEnd);

    m_joinOrder.reserve(m_joins.size());
    for (qsizetype i = 0; i < m_joins.size(); ++i)
        m_joinOrder.push_back({m_joins[i].start, m_joins[i].end, i});
    buildSpanIndex(m_joinOrder, m_joinPrefixMaxEnd);

    m_entryOrder.reserve(m_entries.size());
    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        const auto &e = m_entries[i];
        double s = e.clip.timing.startTime;
        double end = e.clip.timing.endTime();
        if (e.entryJoin) {
            s = std::min(s, m_joins[*e.entryJoin].start);
            end = std::max(end, m_joins[*e.entryJoin].end);
        }
        if (e.exitJoin) {
            s = std::min(s, m_joins[*e.exitJoin].start);
            end = std::max(end, m_joins[*e.exitJoin].end);
        }
        m_entryOrder.push_back({s, end, i});
    }
    buildSpanIndex(m_entryOrder, m_entryPrefixMaxEnd);
}
bool StickerTransitionTrack::hasJoinedEntry(const QString &id) const {
    return std::any_of(m_entries.cbegin(), m_entries.cend(),
                       [&](const auto &e) { return e.clip.id == id && e.entryJoin; });
}
StickerTrackSample StickerTransitionTrack::sample(double time, bool suppressesInitialEntry) const {
    StickerTrackSample result;
    if (!std::isfinite(time))
        return result;

    auto visitIndex = [&](const QVector<SpanRef> &order, const QVector<double> &prefixMax,
                          auto &&fn) {
        if (order.isEmpty())
            return;
        auto upper = std::upper_bound(order.begin(), order.end(), time,
                                      [](double t, const SpanRef &s) { return t < s.start; });
        if (upper == order.begin())
            return;
        qsizetype pos = upper - order.begin() - 1;
        QVarLengthArray<qsizetype, 8> hits;
        for (;;) {
            if (time < order[pos].end)
                hits.push_back(order[pos].index);
            if (pos <= 0 || prefixMax[pos - 1] <= time)
                break;
            --pos;
        }
        std::sort(hits.begin(), hits.end());
        for (const qsizetype idx : hits)
            fn(idx);
    };

    visitIndex(m_bridgeOrder, m_bridgePrefixMaxEnd, [&](qsizetype idx) {
        const auto &b = m_bridges[idx];
        if (b.contains(time))
            result.backdrop.merge(b.treatment);
    });
    visitIndex(m_joinOrder, m_joinPrefixMaxEnd, [&](qsizetype idx) {
        const auto &j = m_joins[idx];
        if (j.contains(time))
            result.backdrop.merge(j.outgoing.interpolated(
                j.incoming, elementMotionProgress(j.progress(time), j.curve)));
    });
    visitIndex(m_entryOrder, m_entryPrefixMaxEnd, [&](qsizetype idx) {
        const auto &e = m_entries[idx];
        const auto &c = e.clip;
        const Join *entry = e.entryJoin ? &m_joins[*e.entryJoin] : nullptr,
                   *exit = e.exitJoin ? &m_joins[*e.exitJoin] : nullptr;
        const bool joinedEntry = entry && entry->contains(time),
                   joinedExit = exit && exit->contains(time);
        if (!(c.timing.contains(time) || joinedEntry || joinedExit))
            return;
        const double local = std::max(time - c.timing.startTime, 0.0),
                     remaining = std::max(c.timing.endTime() - time, 0.0);
        const bool suppress = suppressesInitialEntry && c.timing.startTime <= .0001;
        const double linearEnter =
            entry ? entry->progress(time)
                  : (suppress ? 1
                              : (e.enterDuration > 0 ? std::min(local / e.enterDuration, 1.0) : 1));
        const double linearExit =
            exit ? 1 - exit->progress(time)
                 : (e.exitDuration > 0 ? std::min(remaining / e.exitDuration, 1.0) : 1);
        const double entering = elementMotionProgress(linearEnter, c.animationCurve),
                     exiting = elementMotionProgress(linearExit, c.animationCurve);
        const auto exitPreset = c.exitAnimation.value_or(automaticStickerExit(c.animation));
        const double visibility =
            std::min(c.animation == StickerAnimationPreset::none ? 1 : entering,
                     exitPreset == StickerAnimationPreset::none ? 1 : exiting);
        const bool isExiting =
            exit ? time >= exit->start : (e.exitDuration > 0 && remaining < e.exitDuration);
        if (!joinedEntry && !joinedExit)
            result.backdrop.merge(StickerBackdropScene::fromClip(c, visibility));
        result.stickers.push_back(
            {c, visibility, isExiting ? exitPreset : c.animation, isExiting ? exiting : entering});
    });
    return result;
}
} // namespace dogsc
