import QtQuick
import DogSC

// Ports DogSCApp/EditorInspectorKnobs.swift (EditorMixerStrip & EditorMixerGhostStrip):
// Studio vertical audio fader strip with 14-segment LED scale, draggable thumb,
// inline percentage readout, and mute capsule (or ghost strip if unrecorded).
Rectangle {
    id: root
    objectName: "editor.inspector.mixer-strip"
    implicitHeight: available ? 252 : 252
    radius: 12
    color: available ? theme.panelSurface : "transparent"
    border.width: 1
    border.color: available ? theme.hairline : Qt.alpha(theme.chrome, 0.10)
    opacity: available && muted ? 0.72 : 1.0

    property string title: ""
    property string iconKind: "speaker"
    property bool available: true
    property real volume: 1.0
    property bool muted: false
    property color accentColor: theme.platinumAccent

    signal beginEdit()
    signal volumeMoved(real newVolume)
    signal endEdit()
    signal cancelEdit()
    signal toggleMute()

    readonly property real level: Math.min(Math.max(volume, 0), 1)
    readonly property real faderH: 142
    readonly property real capH: 28
    readonly property real travel: faderH - capH

    Column {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 10

        // Header
        Row {
            width: parent.width
            spacing: 6
            AppLineIcon {
                anchors.verticalCenter: parent.verticalCenter
                width: 13; height: 13
                kind: root.muted ? (root.iconKind === "speaker" ? "speakerOff" : root.iconKind) : root.iconKind
                color: (!root.available || root.muted) ? theme.tertiaryText : root.accentColor
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - 20
                elide: Text.ElideRight
                text: root.title
                font.family: theme.fontFamily
                font.pointSize: 8.75
                font.weight: Font.Medium
                color: root.available ? theme.primaryText : theme.secondaryText
            }
        }

        // Unrecorded ghost state
        Item {
            visible: !root.available
            width: parent.width
            height: root.faderH + 54
            Text {
                anchors.centerIn: parent
                text: qsTr("未录制")
                font.family: theme.fontFamily
                font.pointSize: 8.75
                color: theme.tertiaryText
            }
        }

        // Active fader + 14-segment LED ladder
        Row {
            visible: root.available
            anchors.horizontalCenter: parent.horizontalCenter
            height: root.faderH
            spacing: 14

            // 14-segment gain scale
            Column {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 3
                Repeater {
                    model: 14
                    delegate: Rectangle {
                        required property int index
                        readonly property int rank: 14 - index
                        readonly property bool lit: !root.muted && (rank / 14.0 <= root.level + 0.001)
                        width: 7; height: 6; radius: 1.5
                        color: lit ? root.accentColor : Qt.alpha(theme.chrome, 0.10)
                    }
                }
            }

            // Vertical fader track + thumb
            Item {
                id: faderArea
                width: 40; height: root.faderH

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 6; width: 5; height: parent.height - 12; radius: 2.5
                    color: Qt.alpha(theme.chrome, 0.10)
                }
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom; anchors.bottomMargin: 6
                    width: 5
                    height: Math.max(root.level * root.travel + root.capH * 0.5 - 6, 0)
                    radius: 2.5
                    color: Qt.alpha(root.accentColor, root.muted ? 0.25 : 0.90)
                }
                Rectangle {
                    id: faderCap
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 36; height: root.capH; radius: 9
                    y: (1.0 - root.level) * root.travel
                    color: theme.thumb
                    border.width: 1; border.color: Qt.alpha(theme.chrome, faderMa.pressed ? 0.28 : 0.12)
                    Rectangle {
                        anchors.centerIn: parent
                        width: 20; height: 2.5; radius: 1.25
                        color: theme.secondaryText
                    }
                }

                MouseArea {
                    id: faderMa
                    anchors.fill: parent
                    enabled: root.available && !root.muted
                    cursorShape: enabled ? Qt.SizeVerCursor : Qt.ArrowCursor
                    property bool dragging: false
                    function emitForY(my) {
                        const proposed = 1.0 - (my - root.capH * 0.5) / Math.max(root.travel, 1)
                        root.volumeMoved(Math.min(Math.max(proposed, 0), 1))
                    }
                    onPressed: mouse => { dragging = true; root.beginEdit(); emitForY(mouse.y) }
                    onPositionChanged: mouse => { if (dragging) emitForY(mouse.y) }
                    onReleased: mouse => { if (dragging) { emitForY(mouse.y); dragging = false; root.endEdit() } }
                    onCanceled: if (dragging) { dragging = false; root.cancelEdit() }
                }
            }
        }

        // Monospace percentage readout
        Text {
            visible: root.available
            anchors.horizontalCenter: parent.horizontalCenter
            text: Math.round(root.level * 100) + "%"
            font.family: "Consolas"
            font.pointSize: 8.75
            font.weight: Font.Medium
            color: root.muted ? theme.tertiaryText : theme.primaryText
        }

        // Mute capsule key
        Rectangle {
            visible: root.available
            width: parent.width; height: 28; radius: 14
            color: Qt.alpha(theme.chrome, root.muted ? 0.16 : (muteMa.containsMouse ? 0.10 : 0.06))
            Text {
                anchors.centerIn: parent
                text: root.muted ? qsTr("已静音") : qsTr("静音")
                font.family: theme.fontFamily
                font.pointSize: 8.5
                font.weight: root.muted ? Font.DemiBold : Font.Medium
                color: root.muted ? theme.primaryText : theme.secondaryText
            }
            MouseArea {
                id: muteMa
                anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                onClicked: root.toggleMute()
            }
        }
    }
}
