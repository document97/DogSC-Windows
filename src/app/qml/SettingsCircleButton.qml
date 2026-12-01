import QtQuick
import DogSC

Item {
    id: root
    property string icon
    property color iconColor: area.containsMouse ? theme.ink : theme.muted
    property string toolTip
    signal clicked()
    implicitWidth: 30
    implicitHeight: 30
    opacity: enabled ? 1 : 0.4
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: toolTip
    Keys.onSpacePressed: clicked()
    scale: area.pressed && !theme.reducesMotion ? 0.9 : 1
    Behavior on scale { NumberAnimation { duration: 140 } }
    Rectangle {
        anchors.fill: parent
        radius: width / 2
        color: Qt.alpha(theme.chrome, area.pressed ? 0.15 : area.containsMouse ? 0.11 : 0.07)
    }
    AppLineIcon { anchors.centerIn: parent; width: 14; height: 14; kind: root.icon; color: root.iconColor }
    FocusRing { shown: root.activeFocus }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
    }
}
