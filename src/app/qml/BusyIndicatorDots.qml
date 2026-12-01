import QtQuick

// A small progress cue: three dots taking turns.
Row {
    id: root
    property color color: theme.muted
    property int phase: 0
    spacing: 4
    Repeater {
        model: 3
        Rectangle {
            required property int index
            width: 5
            height: 5
            radius: 2.5
            color: root.color
            opacity: theme.reducesMotion ? 0.7 : index === root.phase ? 1 : 0.3
            Behavior on opacity { enabled: !theme.reducesMotion; NumberAnimation { duration: 180 } }
        }
    }
    Timer {
        interval: 260
        repeat: true
        running: root.visible && !theme.reducesMotion
        onTriggered: root.phase = (root.phase + 1) % 3
    }
}
