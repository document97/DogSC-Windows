// Privacy-first keyboard hints model, timeline edits, and frame evaluation.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "KeyboardHints.h"
#include <QJsonValue>
#include <algorithm>
#include <cmath>

namespace dogsc {
namespace {

double clampFinite(double v, double lo, double hi, double fallback) {
    return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
}

double smoothEase(double t) {
    const double u = std::clamp(t, 0.0, 1.0);
    return u * u * (3.0 - 2.0 * u);
}

KeyboardActivity activityFromPointerEvent(const PointerEvent &ev) {
    if (ev.kind == QLatin1String("key_typing"))
        return KeyboardActivity::typing();
    if (ev.kind == QLatin1String("key_shortcut") && !ev.keyboardShortcut.trimmed().isEmpty())
        return KeyboardActivity::fromShortcut(ev.keyboardShortcut);
    return {};
}

} // namespace

bool KeyboardHintStyle::isDefault() const {
    return isVisible && std::abs(scale - 1.0) < 1e-4 && std::abs(opacity - 1.0) < 1e-4 &&
           std::abs(backgroundOpacity - defaultBackgroundOpacity) < 1e-4 &&
           std::abs(position.x - 0.96) < 1e-4 && std::abs(position.y - 0.95) < 1e-4;
}

bool KeyboardHintStyle::isValid() const {
    return std::isfinite(scale) && scale >= minScale && scale <= maxScale &&
           std::isfinite(opacity) && opacity >= 0.0 && opacity <= 1.0 &&
           std::isfinite(backgroundOpacity) && backgroundOpacity >= 0.0 &&
           backgroundOpacity <= 1.0 && std::isfinite(position.x) && std::isfinite(position.y);
}

KeyboardHintStyle KeyboardHintStyle::clamped() const {
    KeyboardHintStyle out = *this;
    out.scale = clampFinite(scale, minScale, maxScale, 1.0);
    out.opacity = clampFinite(opacity, 0.0, 1.0, 1.0);
    out.backgroundOpacity = clampFinite(backgroundOpacity, 0.0, 1.0, defaultBackgroundOpacity);
    out.position.x = clampFinite(position.x, 0.0, 1.0, 0.96);
    out.position.y = clampFinite(position.y, 0.0, 1.0, 0.95);
    return out;
}

KeyboardHintStyle KeyboardHintStyle::decode(const QJsonObject &object) {
    KeyboardHintStyle s;
    if (object.contains(QLatin1String("isVisible")))
        s.isVisible = object.value(QLatin1String("isVisible")).toBool(true);
    if (object.contains(QLatin1String("scale")))
        s.scale = object.value(QLatin1String("scale")).toDouble(1.0);
    if (object.contains(QLatin1String("opacity")))
        s.opacity = object.value(QLatin1String("opacity")).toDouble(1.0);
    if (object.contains(QLatin1String("backgroundOpacity")))
        s.backgroundOpacity =
            object.value(QLatin1String("backgroundOpacity")).toDouble(defaultBackgroundOpacity);
    if (object.contains(QLatin1String("position"))) {
        const QJsonObject pos = object.value(QLatin1String("position")).toObject();
        s.position.x = pos.value(QLatin1String("x")).toDouble(0.96);
        s.position.y = pos.value(QLatin1String("y")).toDouble(0.95);
    }
    return s.clamped();
}

QJsonObject KeyboardHintStyle::encode() const {
    const KeyboardHintStyle c = clamped();
    if (c.isDefault())
        return {};
    QJsonObject o;
    o.insert(QStringLiteral("isVisible"), c.isVisible);
    o.insert(QStringLiteral("scale"), c.scale);
    o.insert(QStringLiteral("opacity"), c.opacity);
    o.insert(QStringLiteral("backgroundOpacity"), c.backgroundOpacity);
    o.insert(QStringLiteral("position"),
             QJsonObject{{QStringLiteral("x"), c.position.x}, {QStringLiteral("y"), c.position.y}});
    return o;
}

qint64 KeyboardMarker::makeTick(double sourceTime) {
    if (!std::isfinite(sourceTime) || sourceTime < 0.0)
        return 0;
    return static_cast<qint64>(std::llround(sourceTime * 1'000'000.0));
}

QString KeyboardMarker::makeKey(const QString &segmentId, qint64 tick) {
    return segmentId + QLatin1Char(':') + QString::number(tick);
}

KeyboardHintEdit KeyboardHintEdit::decode(const QJsonObject &object) {
    KeyboardHintEdit e;
    e.hidden = object.value(QLatin1String("hidden")).toBool(false);
    e.muted = object.value(QLatin1String("muted")).toBool(false);
    e.removed = object.value(QLatin1String("removed")).toBool(false);
    return e;
}

QJsonObject KeyboardHintEdit::encode() const {
    QJsonObject o;
    if (hidden)
        o.insert(QStringLiteral("hidden"), true);
    if (muted)
        o.insert(QStringLiteral("muted"), true);
    if (removed)
        o.insert(QStringLiteral("removed"), true);
    return o;
}

std::optional<std::pair<QString, qint64>> KeyboardHintEdits::parseKey(const QString &markerKey) {
    const int sep = markerKey.lastIndexOf(QLatin1Char(':'));
    if (sep <= 0 || sep + 1 >= markerKey.size())
        return std::nullopt;
    bool ok = false;
    const qint64 tick = markerKey.mid(sep + 1).toLongLong(&ok);
    if (!ok)
        return std::nullopt;
    return std::make_pair(markerKey.left(sep), tick);
}

KeyboardHintEdit KeyboardHintEdits::editFor(const QString &segmentId, qint64 tick) const {
    const auto segIt = segments.constFind(segmentId);
    if (segIt == segments.constEnd())
        return {};
    return segIt->value(tick, KeyboardHintEdit{});
}

KeyboardHintEdit KeyboardHintEdits::editForKey(const QString &markerKey) const {
    const auto parsed = parseKey(markerKey);
    if (!parsed)
        return {};
    return editFor(parsed->first, parsed->second);
}

void KeyboardHintEdits::setEdit(const QString &segmentId, qint64 tick,
                                const KeyboardHintEdit &edit) {
    if (edit.isEmpty()) {
        auto segIt = segments.find(segmentId);
        if (segIt != segments.end()) {
            segIt->remove(tick);
            if (segIt->isEmpty())
                segments.erase(segIt);
        }
    } else {
        segments[segmentId][tick] = edit;
    }
}

void KeyboardHintEdits::setEditByKey(const QString &markerKey, const KeyboardHintEdit &edit) {
    const auto parsed = parseKey(markerKey);
    if (parsed)
        setEdit(parsed->first, parsed->second, edit);
}

QSet<QString> KeyboardHintEdits::silentMarkerKeys() const {
    QSet<QString> ids;
    for (auto segIt = segments.constBegin(); segIt != segments.constEnd(); ++segIt) {
        for (auto tickIt = segIt->constBegin(); tickIt != segIt->constEnd(); ++tickIt) {
            if (tickIt.value().suppressesSound())
                ids.insert(KeyboardMarker::makeKey(segIt.key(), tickIt.key()));
        }
    }
    return ids;
}

void KeyboardHintEdits::split(const QString &originalSegmentId, double sourceTime,
                              const QString &rightSegmentId) {
    auto it = segments.find(originalSegmentId);
    if (it == segments.end())
        return;
    const qint64 cut = KeyboardMarker::makeTick(sourceTime);
    QHash<qint64, KeyboardHintEdit> left, right;
    for (auto tickIt = it->constBegin(); tickIt != it->constEnd(); ++tickIt) {
        if (tickIt.key() < cut)
            left.insert(tickIt.key(), tickIt.value());
        else
            right.insert(tickIt.key(), tickIt.value());
    }
    if (left.isEmpty())
        segments.erase(it);
    else
        *it = std::move(left);
    if (!right.isEmpty())
        segments.insert(rightSegmentId, std::move(right));
}

void KeyboardHintEdits::merge(const QString &nextSegmentId, const QString &previousSegmentId) {
    if (nextSegmentId == previousSegmentId)
        return;
    auto nextIt = segments.find(nextSegmentId);
    if (nextIt == segments.end())
        return;
    auto &prevMap = segments[previousSegmentId];
    for (auto tickIt = nextIt->constBegin(); tickIt != nextIt->constEnd(); ++tickIt)
        prevMap.insert(tickIt.key(), tickIt.value());
    segments.erase(nextIt);
}

KeyboardHintEdits KeyboardHintEdits::decode(const QJsonObject &object) {
    KeyboardHintEdits edits;
    const QJsonObject segs = object.value(QLatin1String("segments")).toObject();
    for (auto segIt = segs.constBegin(); segIt != segs.constEnd(); ++segIt) {
        const QJsonObject tickMap = segIt.value().toObject();
        for (auto tickIt = tickMap.constBegin(); tickIt != tickMap.constEnd(); ++tickIt) {
            bool ok = false;
            const qint64 tick = tickIt.key().toLongLong(&ok);
            if (!ok)
                continue;
            const KeyboardHintEdit e = KeyboardHintEdit::decode(tickIt.value().toObject());
            if (!e.isEmpty())
                edits.segments[segIt.key()][tick] = e;
        }
    }
    return edits;
}

QJsonObject KeyboardHintEdits::encode() const {
    if (isEmpty())
        return {};
    QJsonObject segs;
    QStringList segKeys = segments.keys();
    segKeys.sort();
    for (const QString &segId : segKeys) {
        const auto &tickMap = segments.value(segId);
        if (tickMap.isEmpty())
            continue;
        QVector<qint64> ticks = tickMap.keys().toVector();
        std::sort(ticks.begin(), ticks.end());
        QJsonObject tickObj;
        for (qint64 tick : ticks) {
            const QJsonObject encoded = tickMap.value(tick).encode();
            if (!encoded.isEmpty())
                tickObj.insert(QString::number(tick), encoded);
        }
        if (!tickObj.isEmpty())
            segs.insert(segId, tickObj);
    }
    if (segs.isEmpty())
        return {};
    return QJsonObject{{QStringLiteral("segments"), segs}};
}

QVector<KeyboardMarker> buildKeyboardMarkers(const QVector<PointerGroup> &groups) {
    QVector<KeyboardMarker> result;
    for (const auto &group : groups) {
        const qsizetype segStartIdx = result.size();
        const double groupEnd = group.outputStart + group.outputDuration;
        for (const auto &ev : group.events) {
            const KeyboardActivity act = activityFromPointerEvent(ev);
            if (!act.isValid())
                continue;
            if (ev.time < group.outputStart - 1e-6 || ev.time >= groupEnd)
                continue;
            const double hold = act.isTyping() ? 1.25 : 1.05;
            KeyboardMarker marker;
            marker.segmentId = group.segmentId;
            marker.tick = KeyboardMarker::makeTick(ev.time);
            marker.activity = act;
            marker.startTime = ev.time;
            marker.endTime = std::min(ev.time + hold, groupEnd);
            if (result.size() > segStartIdx) {
                auto &prev = result.last();
                const bool joins =
                    act.isTyping() && prev.activity.isTyping() && (ev.time - prev.startTime) <= 1.8;
                if (joins) {
                    prev.endTime = ev.time;
                } else {
                    prev.endTime = std::min(prev.endTime, ev.time);
                }
                marker.joinsPrevious = joins;
            }
            result.push_back(std::move(marker));
        }
    }
    return result;
}

std::optional<FrameKeyboardHintScene> evaluateKeyboardHint(const QVector<KeyboardMarker> &markers,
                                                           const KeyboardHintEdits &edits,
                                                           const KeyboardHintStyle &style,
                                                           double outputTime) {
    const KeyboardHintStyle norm = style.clamped();
    if (!norm.isVisible || norm.opacity <= 1e-4 || markers.isEmpty() || !std::isfinite(outputTime))
        return std::nullopt;

    // Build contiguous visible windows, coalescing joined typing runs.
    struct Window {
        KeyboardActivity activity;
        double startTime = 0.0;
        double endTime = 0.0;
    };
    QVector<Window> windows;
    windows.reserve(markers.size());
    for (const auto &m : markers) {
        if (edits.editFor(m.segmentId, m.tick).suppressesPicture())
            continue;
        if (m.endTime <= m.startTime + 1e-4)
            continue;
        if (!windows.isEmpty() && m.joinsPrevious && windows.last().activity.isTyping() &&
            m.activity.isTyping() && std::abs(windows.last().endTime - m.startTime) < 1e-3) {
            windows.last().endTime = m.endTime;
        } else {
            windows.push_back(Window{m.activity, m.startTime, m.endTime});
        }
    }
    if (windows.isEmpty())
        return std::nullopt;

    // Binary search for the last window with startTime <= outputTime.
    qsizetype lo = 0, hi = windows.size();
    while (lo < hi) {
        const qsizetype mid = (lo + hi) / 2;
        if (windows[mid].startTime <= outputTime)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == 0)
        return std::nullopt;
    const Window &w = windows[lo - 1];
    if (outputTime >= w.endTime)
        return std::nullopt;

    const double span = std::max(w.endTime - w.startTime, 1e-4);
    const double enter = (outputTime - w.startTime) / std::min(0.39, span * 0.62);
    const double leave = (w.endTime - outputTime) / std::min(0.205, span * 0.32);
    const double eased = std::min(smoothEase(enter), 1.0 - smoothEase(1.0 - leave));
    const double phase = w.activity.isTyping() ? std::fmod(std::max(0.0, outputTime - w.startTime), 1.0) : 0.0;

    FrameKeyboardHintScene scene;
    scene.activity = w.activity;
    scene.visibility = eased;
    scene.typingPhase = phase;
    scene.style = norm;
    return scene;
}

} // namespace dogsc
