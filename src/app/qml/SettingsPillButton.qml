import QtQuick

Item {
    id: root
    property string text
    property bool prominent: false
    property bool compact: false
    property color textColor: prominent ? theme.onPrimary : theme.ink
    property Component leading: null
    signal clicked()
    implicitWidth: row.implicitWidth + (compact ? 22 : 28)
    implicitHeight: compact ? 26 : 30
    opacity: enabled ? 1 : 0.4
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: text
    Accessible.onPressAction: if (enabled) clicked()
    Keys.onSpacePressed: if (enabled) clicked()
    Keys.onReturnPressed: if (enabled) clicked()
    scale: area.pressed && enabled && !theme.reducesMotion ? 0.95 : 1
    Behavior on scale { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: root.prominent
               ? Qt.alpha(theme.primaryFill, area.pressed ? 0.8 : area.containsMouse ? 0.92 : 0.98)
               : Qt.alpha(theme.chrome, area.pressed ? 0.15 : area.containsMouse && root.enabled ? 0.11 : 0.07)
        Behavior on color { ColorAnimation { duration: 160 } }
    }
    Row {
        id: row
        anchors.centerIn: parent
        spacing: 5
        Loader { sourceComponent: root.leading; anchors.verticalCenter: parent.verticalCenter; active: root.leading !== null }
        Text {
            text: root.text
            color: root.textColor
            font.pointSize: 9
            font.weight: Font.Medium
            anchors.verticalCenter: parent.verticalCenter
        }
    }
    FocusRing { shown: root.activeFocus }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        enabled: root.enabled
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
    }
}
