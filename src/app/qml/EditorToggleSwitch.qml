import QtQuick

// EditorToggle: studio label + pill toggle switch row.
Item {
    id: root
    property string title: ""
    property bool checked: false
    property bool enabledControl: true
    signal toggled(bool value)

    width: parent ? parent.width : 284
    height: 28
    opacity: enabledControl ? 1.0 : 0.45

    Text {
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        text: root.title
        font.family: theme.fontFamily
        font.pointSize: 9
        color: theme.primaryText
    }

    Rectangle {
        id: pill
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: 36; height: 20; radius: 10
        color: root.checked ? theme.platinumAccent : theme.controlWell
        border.width: 1
        border.color: root.checked ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.16)

        Rectangle {
            width: 14; height: 14; radius: 7
            anchors.verticalCenter: parent.verticalCenter
            x: root.checked ? parent.width - width - 3 : 3
            color: root.checked ? theme.onAccent : theme.secondaryText
            Behavior on x { enabled: !theme.reducesMotion; NumberAnimation { duration: 130 } }
        }
    }

    MouseArea {
        anchors.fill: parent
        enabled: root.enabledControl
        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: root.toggled(!root.checked)
    }
}
