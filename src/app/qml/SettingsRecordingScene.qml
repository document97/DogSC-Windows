import QtQuick
import QtQuick.Shapes
import DogSC

// A recording in progress over the user's desktop: the viewfinder, the
// camera bubble in the chosen shape and the bar with the default inputs.
Rectangle {
    id: root
    property bool systemAudio: true
    property bool microphone: false
    property string shape: "circle"
    height: 236
    radius: 18
    clip: true
    color: "transparent"
    Accessible.ignored: true

    SettingsDesk { anchors.fill: parent }
    Rectangle {
        x: 34; y: 30
        width: 210; height: 108
        radius: 9
        color: theme.base
        Column {
            x: 12; y: 12
            spacing: 6
            Row {
                spacing: 3
                Repeater { model: 3; Rectangle { width: 5; height: 5; radius: 2.5; color: Qt.alpha(theme.ink, 0.18) } }
            }
            Rectangle { width: 96; height: 5; radius: 2.5; color: Qt.alpha(theme.ink, 0.12) }
            Rectangle { width: 140; height: 5; radius: 2.5; color: Qt.alpha(theme.ink, 0.08) }
            Rectangle { width: 74; height: 5; radius: 2.5; color: Qt.alpha(theme.ink, 0.08) }
        }
    }
    // Viewfinder corners.
    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: Qt.rgba(1, 1, 1, 0.92)
            strokeWidth: 2.5
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            PathMove { x: 10; y: 28 }
            PathLine { x: 10; y: 20 }
            PathArc { x: 20; y: 10; radiusX: 10; radiusY: 10 }
            PathLine { x: 28; y: 10 }
            PathMove { x: root.width - 28; y: 10 }
            PathLine { x: root.width - 20; y: 10 }
            PathArc { x: root.width - 10; y: 20; radiusX: 10; radiusY: 10 }
            PathLine { x: root.width - 10; y: 28 }
            PathMove { x: root.width - 10; y: root.height - 28 }
            PathLine { x: root.width - 10; y: root.height - 20 }
            PathArc { x: root.width - 20; y: root.height - 10; radiusX: 10; radiusY: 10 }
            PathLine { x: root.width - 28; y: root.height - 10 }
            PathMove { x: 28; y: root.height - 10 }
            PathLine { x: 20; y: root.height - 10 }
            PathArc { x: 10; y: root.height - 20; radiusX: 10; radiusY: 10 }
            PathLine { x: 10; y: root.height - 28 }
        }
    }
    // Camera bubble.
    Rectangle {
        id: bubble
        readonly property bool wide: root.shape === "sourceAspect"
        width: wide ? 100 : 62
        height: wide ? 57 : 62
        radius: root.shape === "circle" ? 31 : root.shape === "roundedSquare" ? 15 : 10
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.rightMargin: 24
        anchors.bottomMargin: 22
        clip: true
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.rgba(.86, .78, .70, 1) }
            GradientStop { position: 1; color: Qt.rgba(.56, .50, .48, 1) }
        }
        Behavior on width { enabled: !theme.reducesMotion; NumberAnimation { duration: 450; easing.type: Easing.OutBack } }
        Behavior on height { enabled: !theme.reducesMotion; NumberAnimation { duration: 450; easing.type: Easing.OutBack } }
        Behavior on radius { enabled: !theme.reducesMotion; NumberAnimation { duration: 450 } }
        Item {
            width: 46; height: 46
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            Rectangle { x: 14.26; y: 6.44; width: 17.48; height: 17.48; radius: 8.74; color: Qt.rgba(.24, .27, .34, 1) }
            Rectangle {
                x: 4.6; y: 29.44; width: 36.8; height: 27.6; radius: 17.48
                gradient: Gradient {
                    GradientStop { position: 0; color: Qt.rgba(.24, .27, .34, 1) }
                    GradientStop { position: 1; color: Qt.rgba(.14, .15, .20, 1) }
                }
            }
        }
        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: "transparent"
            border.width: 2
            border.color: Qt.rgba(1, 1, 1, 0.9)
        }
    }
    // The mini recorder bar.
    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 20
        width: bar.implicitWidth + 10
        height: 34
        radius: 17
        color: theme.base
        border.width: 1
        border.color: Qt.alpha(theme.chrome, 0.08)
        Row {
            id: bar
            x: 5
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Rectangle {
                width: modeRow.implicitWidth + 18
                height: 24
                radius: 12
                anchors.verticalCenter: parent.verticalCenter
                color: Qt.alpha(theme.chrome, 0.08)
                Row {
                    id: modeRow
                    anchors.centerIn: parent
                    spacing: 5
                    AppLineIcon { width: 11; height: 11; kind: "display"; color: theme.ink; anchors.verticalCenter: parent.verticalCenter }
                    Text { text: qsTr("显示器"); font.pointSize: 7.5; font.weight: Font.DemiBold; color: theme.ink }
                }
            }
            Item {
                width: 26; height: 28
                Rectangle {
                    anchors.centerIn: parent
                    width: 20; height: 20; radius: 10
                    color: "transparent"
                    border.width: 1
                    border.color: theme.mint
                    scale: root.microphone ? 1 : 0.6
                    opacity: root.microphone ? 1 : 0
                    Behavior on scale { NumberAnimation { duration: 300 } }
                    Behavior on opacity { NumberAnimation { duration: 300 } }
                }
                AppLineIcon {
                    anchors.centerIn: parent
                    width: 11; height: 11
                    kind: "microphone"
                    color: root.microphone ? theme.ink : theme.faint
                }
                Rectangle {
                    visible: !root.microphone
                    anchors.centerIn: parent
                    width: 13; height: 1.4; rotation: 45
                    color: theme.faint
                }
            }
            Item {
                width: 26; height: 28
                AppLineIcon {
                    anchors.centerIn: parent
                    width: 11; height: 11
                    kind: root.systemAudio ? "speaker" : "speakerOff"
                    color: root.systemAudio ? theme.ink : theme.faint
                }
            }
            Item {
                width: 28; height: 28
                Rectangle { anchors.centerIn: parent; width: 22; height: 22; radius: 11; color: theme.recording }
                Rectangle { anchors.centerIn: parent; width: 7; height: 7; radius: 3.5; color: "white" }
            }
        }
    }
}
