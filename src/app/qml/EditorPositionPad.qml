import QtQuick
import DogSC

// EditorPositionPad.swift & EditorTiltPad.swift: interactive 2D puck pad for
// normalized positions (0..1) or 3D tilt angles (-30..30 degrees).
Item {
    id: root
    property string title: ""
    property real valueX: 0.5
    property real valueY: 0.5
    property real minX: 0.0
    property real maxX: 1.0
    property real minY: 0.0
    property real maxY: 1.0
    property real centerX: (minX + maxX) * 0.5
    property real centerY: (minY + maxY) * 0.5
    property string format: "percent" // percent or degrees
    property real padHeight: 112

    signal beginEdit()
    signal moved(real xVal, real yVal)
    signal endEdit()
    signal cancelEdit()
    signal resetRequested()

    width: parent ? parent.width : 284
    implicitHeight: col.implicitHeight

    readonly property real normX: (maxX > minX) ? Math.min(Math.max((valueX - minX) / (maxX - minX), 0), 1) : 0.5
    readonly property real normY: (maxY > minY) ? Math.min(Math.max((valueY - minY) / (maxY - minY), 0), 1) : 0.5

    function fmt(v) {
        if (format === "degrees") return v.toFixed(1).replace(/\.0$/, "") + "°"
        return Math.round(v * 100) + "%"
    }

    Column {
        id: col
        width: parent.width
        spacing: 6

        Item {
            width: parent.width
            height: 18
            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                text: root.title
                font.family: theme.fontFamily
                font.pointSize: 8.75
                color: theme.secondaryText
            }
            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "X " + root.fmt(root.valueX) + " · Y " + root.fmt(root.valueY)
                    font.family: "Consolas"
                    font.pointSize: 8.25
                    color: theme.tertiaryText
                }
                Rectangle {
                    width: 20; height: 18; radius: 5
                    color: Qt.alpha(theme.chrome, resetArea.containsMouse ? 0.10 : 0.05)
                    AppLineIcon { anchors.centerIn: parent; width: 11; height: 11; kind: "undo"; color: theme.secondaryText }
                    MouseArea {
                        id: resetArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            root.resetRequested()
                            root.moved(root.centerX, root.centerY)
                            root.endEdit()
                        }
                    }
                }
            }
        }

        Rectangle {
            id: pad
            width: parent.width
            height: root.padHeight
            radius: 10
            color: theme.controlWell
            border.width: 1
            border.color: padMouse.pressed
                ? Qt.alpha(theme.platinumAccent, 0.55)
                : Qt.alpha(theme.chrome, padMouse.containsMouse ? 0.16 : 0.08)
            clip: true

            // Center axes hairlines
            Rectangle {
                x: Math.round(parent.width * 0.5)
                y: 8; width: 1; height: parent.height - 16
                color: Qt.alpha(theme.chrome, 0.10)
            }
            Rectangle {
                x: 8; y: Math.round(parent.height * 0.5)
                width: parent.width - 16; height: 1
                color: Qt.alpha(theme.chrome, 0.10)
            }

            // Active crosshairs
            Rectangle {
                visible: padMouse.pressed
                x: Math.round(8 + root.normX * (parent.width - 16))
                y: 0; width: 1; height: parent.height
                color: Qt.alpha(theme.platinumAccent, 0.45)
            }
            Rectangle {
                visible: padMouse.pressed
                x: 0; y: Math.round(8 + root.normY * (parent.height - 16))
                width: parent.width; height: 1
                color: Qt.alpha(theme.platinumAccent, 0.45)
            }

            // Paper disc + ink pip puck
            Rectangle {
                width: 18; height: 18; radius: 9
                x: Math.round(8 + root.normX * (parent.width - 16) - width * 0.5)
                y: Math.round(8 + root.normY * (parent.height - 16) - height * 0.5)
                color: "#FFFFFF"
                border.width: 1
                border.color: Qt.rgba(0, 0, 0, 0.25)
                scale: padMouse.pressed ? 1.12 : 1.0
                Rectangle {
                    anchors.centerIn: parent
                    width: 6; height: 6; radius: 3
                    color: "#1F1F1F"
                }
            }

            MouseArea {
                id: padMouse
                anchors.fill: parent
                hoverEnabled: true
                preventStealing: true
                acceptedButtons: Qt.LeftButton
                cursorShape: Qt.CrossCursor
                property bool dragging: false

                function emitAt(mx, my) {
                    const nx = Math.min(Math.max((mx - 8) / Math.max(pad.width - 16, 1), 0), 1)
                    const ny = Math.min(Math.max((my - 8) / Math.max(pad.height - 16, 1), 0), 1)
                    root.moved(root.minX + nx * (root.maxX - root.minX),
                               root.minY + ny * (root.maxY - root.minY))
                }
                onPressed: mouse => {
                    mouse.accepted = true
                    dragging = true
                    root.beginEdit()
                    emitAt(mouse.x, mouse.y)
                }
                onPositionChanged: mouse => {
                    if (dragging) {
                        mouse.accepted = true
                        emitAt(mouse.x, mouse.y)
                    }
                }
                onReleased: mouse => {
                    if (!dragging) return
                    mouse.accepted = true
                    emitAt(mouse.x, mouse.y)
                    dragging = false
                    root.endEdit()
                }
                onCanceled: {
                    if (!dragging) return
                    dragging = false
                    root.cancelEdit()
                }
            }
        }
    }
}
