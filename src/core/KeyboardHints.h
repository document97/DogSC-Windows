// Privacy-first keyboard hints model, timeline edits, and frame evaluation.
// Ports RecorderCore/KeyboardHints.swift and KeyboardHintTiming.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "Geometry.h"
#include "Timeline.h"
#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QVector>
#include <cstdint>
#include <optional>

namespace dogsc {

enum class KeyboardActivityKind { none, typing, shortcut };

struct KeyboardActivity {
    bool operator==(const KeyboardActivity &) const = default;

    KeyboardActivityKind kind = KeyboardActivityKind::none;
    // Only populated for `shortcut` (e.g. "Ctrl + C", "Esc").
    // Strictly empty for `typing` — plain typed text is NEVER stored.
    QString shortcut;

    bool isTyping() const { return kind == KeyboardActivityKind::typing; }
    bool isShortcut() const { return kind == KeyboardActivityKind::shortcut && !shortcut.isEmpty(); }
    bool isValid() const { return isTyping() || isShortcut(); }
    QString displayTitle() const {
        return isShortcut() ? shortcut : QStringLiteral("正在输入");
    }

    static KeyboardActivity typing() { return {KeyboardActivityKind::typing, {}}; }
    static KeyboardActivity fromShortcut(const QString &label) {
        const QString trimmed = label.trimmed();
        if (trimmed.isEmpty())
            return {};
        return {KeyboardActivityKind::shortcut, trimmed};
    }
};

struct KeyboardHintStyle {
    bool operator==(const KeyboardHintStyle &) const = default;

    static constexpr double minScale = 0.5;
    static constexpr double maxScale = 1.6;
    static constexpr double defaultBackgroundOpacity = 0.81;

    bool isVisible = true;
    double scale = 1.0;
    double opacity = 1.0;
    double backgroundOpacity = defaultBackgroundOpacity;
    CompositionPoint position{0.96, 0.95};

    bool isDefault() const;
    bool isValid() const;
    KeyboardHintStyle clamped() const;

    static KeyboardHintStyle decode(const QJsonObject &object);
    QJsonObject encode() const;
};

struct KeyboardMarker {
    bool operator==(const KeyboardMarker &) const = default;

    QString segmentId;
    qint64 tick = 0; // rounded sourceTime * 1_000_000
    KeyboardActivity activity;
    double startTime = 0.0;
    double endTime = 0.0;
    bool joinsPrevious = false;

    static qint64 makeTick(double sourceTime);
    static QString makeKey(const QString &segmentId, qint64 tick);
    QString key() const { return makeKey(segmentId, tick); }
};

struct KeyboardHintEdit {
    bool operator==(const KeyboardHintEdit &) const = default;

    bool hidden = false;
    bool muted = false;
    bool removed = false;

    bool suppressesPicture() const { return hidden || removed; }
    bool suppressesSound() const { return muted || removed; }
    bool isEmpty() const { return !hidden && !muted && !removed; }

    static KeyboardHintEdit decode(const QJsonObject &object);
    QJsonObject encode() const;
};

struct KeyboardHintEdits {
    bool operator==(const KeyboardHintEdits &) const = default;

    // segmentId -> (tick -> edit)
    QHash<QString, QHash<qint64, KeyboardHintEdit>> segments;

    KeyboardHintEdit editFor(const QString &segmentId, qint64 tick) const;
    KeyboardHintEdit editForKey(const QString &markerKey) const;
    void setEdit(const QString &segmentId, qint64 tick, const KeyboardHintEdit &edit);
    void setEditByKey(const QString &markerKey, const KeyboardHintEdit &edit);
    bool isEmpty() const { return segments.isEmpty(); }

    QSet<QString> silentMarkerKeys() const;
    void split(const QString &originalSegmentId, double sourceTime, const QString &rightSegmentId);
    void merge(const QString &nextSegmentId, const QString &previousSegmentId);

    static std::optional<std::pair<QString, qint64>> parseKey(const QString &markerKey);
    static KeyboardHintEdits decode(const QJsonObject &object);
    QJsonObject encode() const;
};

struct FrameKeyboardHintScene {
    bool operator==(const FrameKeyboardHintScene &) const = default;

    KeyboardActivity activity;
    double visibility = 1.0;  // 0..1 eased enter/leave envelope
    double typingPhase = 0.0; // 0..1 repeating animation phase when typing
    KeyboardHintStyle style;

    double effectiveOpacity() const { return visibility * style.opacity; }
};

// Extracts keyboard markers from mapped pointer groups, merging consecutive
// typing bursts within 1.8s visually without losing individual stroke timings.
QVector<KeyboardMarker> buildKeyboardMarkers(const QVector<PointerGroup> &groups);

// Evaluates the visible keyboard hint pill at `outputTime`, if any.
std::optional<FrameKeyboardHintScene> evaluateKeyboardHint(const QVector<KeyboardMarker> &markers,
                                                           const KeyboardHintEdits &edits,
                                                           const KeyboardHintStyle &style,
                                                           double outputTime);

} // namespace dogsc
