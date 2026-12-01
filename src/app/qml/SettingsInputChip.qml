import QtQuick
import DogSC

Item {
    id: root
    property string title
    property string onIcon
    property string offIcon
    property bool checked: false
    property string accessibleName
    signal toggled(bool checked)
    implicitHeight: 34
    implicitWidth: row.implicitWidth + 24
    activeFocusOnTab: true
    Accessible.role: Accessible.CheckBox
    Accessible.name: qsTr(accessibleName)
    Accessible.checked: checked
    Keys.onSpacePressed: toggled(!checked)
    scale: area.pressed && !theme.reducesMotion ? 0.95 : 1
    Behavior on scale { NumberAnimation { duration: 140 } }
    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: root.checked ? theme.thumb : Qt.alpha(theme.chrome, area.containsMouse ? 0.08 : 0.05)
        border.width: 1
        border.color: Qt.alpha(theme.positiveInk, root.checked ? 0.35 : 0)
        Behavior on color { ColorAnimation { duration: 200 } }
    }
    Row {
        id: row
        anchors.centerIn: parent
        spacing: 6
        AppLineIcon {
            width: 15; height: 15
            anchors.verticalCenter: parent.verticalCenter
            kind: root.checked ? root.onIcon : root.offIcon
            color: root.checked ? theme.positiveInk : theme.faint
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr(root.title)
            font.pointSize: 9
            font.weight: Font.DemiBold
            color: root.checked ? theme.ink : theme.muted
        }
    }
    FocusRing { shown: root.activeFocus }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.toggled(!root.checked)
    }
}
