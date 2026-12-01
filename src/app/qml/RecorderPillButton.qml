import QtQuick

// The three weights of action on an island: the take itself (record), an
// ordinary confirmation (primary), and everything quieter (soft, quiet).
Item {
    id: root
    property string kind: "quiet"
    property string text
    property string hint
    signal clicked()
    readonly property bool pressed: area.pressed && enabled
    implicitWidth: label.implicitWidth + (kind === "quiet" ? 28 : 36)
    implicitHeight: 44
    opacity: enabled ? 1 : 0.4
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: qsTr(text)
    Accessible.onPressAction: if (enabled) root.clicked()
    Keys.onSpacePressed: if (enabled) root.clicked()
    Keys.onReturnPressed: if (enabled) root.clicked()
    scale: pressed && !theme.reducesMotion ? 0.96 : 1
    Behavior on scale { enabled: !theme.reducesMotion; NumberAnimation { duration: 140 } }

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        readonly property real state: root.pressed ? 2 : area.containsMouse && root.enabled ? 1 : 0
        color: root.kind === "record" ? Qt.alpha(theme.recording, [1, 0.9, 0.78][state])
             : root.kind === "primary" ? Qt.alpha(theme.primaryFill, [0.96, 0.9, 0.78][state])
             : root.kind === "soft" ? Qt.alpha(theme.chrome, [0.1, 0.15, 0.2][state])
             : Qt.alpha(theme.chrome, [0, 0.09, 0.14][state])
        Behavior on color { enabled: !theme.reducesMotion; ColorAnimation { duration: 180 } }
    }
    Row {
        id: label
        anchors.centerIn: parent
        spacing: root.kind === "record" ? 8 : 7
        Rectangle {
            visible: root.kind === "record"
            width: 8; height: 8; radius: 4
            color: "white"
            anchors.verticalCenter: parent.verticalCenter
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr(root.text)
            font.family: theme.fontFamily
            font.pointSize: 9.75
            font.weight: Font.DemiBold
            color: root.kind === "record" ? "white"
                 : root.kind === "primary" ? theme.onPrimary
                 : root.kind === "soft" ? theme.ink : Qt.alpha(theme.ink, 0.78)
        }
        Text {
            visible: root.hint.length > 0
            anchors.verticalCenter: parent.verticalCenter
            text: root.hint
            font.pointSize: 7.875
            font.weight: Font.DemiBold
            opacity: 0.62
            color: root.kind === "record" ? "white" : Qt.alpha(theme.ink, 0.78)
        }
    }
    FocusRing { anchors.fill: parent; shown: root.activeFocus }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        onClicked: if (root.enabled) root.clicked()
    }
}
