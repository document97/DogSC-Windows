import QtQuick

// The microphone shows that it can hear: a ring that opens with the live
// input level and rests when the room is quiet.
Rectangle {
    readonly property real level: enabled ? Math.min(Math.max(recorder.microphoneLevel, 0), 1) : 0
    width: 30
    height: 30
    radius: 15
    color: "transparent"
    border.width: 1.5
    border.color: theme.mint
    scale: 0.78 + 0.34 * level
    opacity: Math.min(1, level * 4)
    Behavior on scale { enabled: !theme.reducesMotion; SpringAnimation { spring: 4; damping: 0.4; epsilon: 0.005 } }
}
