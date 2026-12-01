import QtQuick

// The last couple of seconds of the microphone, scrolling. A quiet room draws
// a resting line; speech draws itself. `bars` switches to the compact meter.
Item {
    id: root
    property bool bars: false
    property bool active: true
    property int count: bars ? 4 : 44
    property var samples: []
    readonly property real level: active ? Math.min(Math.max(recorder.microphoneLevel, 0), 1) : 0
    readonly property var response: [0.62, 1, 0.8, 0.5, 0.9, 0.7, 0.55, 0.95]
    Component.onCompleted: samples = new Array(count).fill(0)

    Timer {
        interval: 50
        repeat: true
        running: root.visible && !root.bars
        onTriggered: {
            const next = root.samples.slice(1)
            next.push(root.level)
            root.samples = next
        }
    }
    Row {
        anchors.centerIn: parent
        spacing: root.bars ? 2 : 2.5
        Repeater {
            model: root.count
            Rectangle {
                required property int index
                readonly property real value: root.bars
                    ? Math.min(1, root.level * 1.6 * root.response[index % root.response.length])
                    : (root.samples[index] || 0)
                readonly property real barWidth: root.bars ? 2.5
                    : Math.max(1, (root.width - 2.5 * (root.count - 1)) / root.count)
                width: barWidth
                height: root.bars ? 3 + (root.height - 3) * value : Math.max(2.5, root.height * Math.min(1, value * 1.5))
                radius: width / 2
                anchors.verticalCenter: parent ? parent.verticalCenter : undefined
                color: (root.bars ? root.level > 0.02 : value > 0.03) ? theme.mint : theme.faint
                opacity: root.bars ? 1 : 0.35 + 0.65 * index / (root.count - 1)
                Behavior on height { enabled: !theme.reducesMotion; NumberAnimation { duration: root.bars ? 120 : 50 } }
            }
        }
    }
}
