import QtQuick
import DogSC

// One choice in a popover: a radio dot for alternatives, otherwise a tick.
Item {
    id: root
    property string title
    property string subtitle
    property string badge
    property bool selected: false
    property bool alternative: false
    property bool translatesTitle: true
    signal clicked()
    implicitHeight: Math.max(36, column.implicitHeight + 14)
    opacity: enabled ? 1 : 0.4
    activeFocusOnTab: true
    Accessible.role: alternative ? Accessible.RadioButton : Accessible.CheckBox
    Accessible.name: translatesTitle ? qsTr(title) : title
    Accessible.checked: selected
    Accessible.onPressAction: if (enabled) root.clicked()
    Keys.onSpacePressed: if (enabled) root.clicked()

    Rectangle {
        anchors.fill: parent
        radius: 10
        color: area.containsMouse && root.enabled ? Qt.alpha(theme.chrome, 0.08) : "transparent"
        Behavior on color { enabled: !theme.reducesMotion; ColorAnimation { duration: 180 } }
    }
    Row {
        id: row
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        anchors.verticalCenter: parent.verticalCenter
        spacing: 11
        Item {
            visible: root.alternative
            width: 15
            height: 15
            anchors.verticalCenter: parent.verticalCenter
            Rectangle {
                anchors.fill: parent
                radius: 7.5
                color: "transparent"
                border.width: 1.5
                border.color: root.selected ? theme.ink : theme.faint
            }
            Rectangle {
                anchors.centerIn: parent
                width: 7
                height: 7
                radius: 3.5
                color: theme.ink
                scale: root.selected ? 1 : 0.01
                opacity: root.selected ? 1 : 0
                Behavior on scale { enabled: !theme.reducesMotion; NumberAnimation { duration: 200 } }
            }
        }
        Column {
            id: column
            width: row.width - (root.alternative ? 26 : 0) - (root.alternative ? 0 : 24) - (badgePill.visible ? badgePill.width + row.spacing : 0)
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Text {
                width: parent.width
                text: root.translatesTitle ? qsTr(root.title) : root.title
                font.family: theme.fontFamily
                font.pointSize: 9.75
                font.weight: root.selected ? Font.Medium : Font.Normal
                color: root.selected || !root.alternative ? theme.ink : theme.muted
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }
            Text {
                visible: root.subtitle.length > 0
                width: parent.width
                text: root.subtitle
                font.family: theme.fontFamily
                font.pointSize: 8.25
                color: theme.faint
                maximumLineCount: 2
                elide: Text.ElideRight
                wrapMode: Text.Wrap
            }
        }
        Rectangle {
            id: badgePill
            visible: root.badge.length > 0
            anchors.verticalCenter: parent.verticalCenter
            width: badgeLabel.implicitWidth + 10
            height: 18
            radius: height / 2
            color: Qt.alpha(theme.chrome, 0.12)
            Text {
                id: badgeLabel
                anchors.centerIn: parent
                text: qsTr(root.badge)
                font.family: theme.fontFamily
                font.pointSize: 7.5
                font.weight: Font.Medium
                color: theme.muted
            }
        }
        RecorderGlyph {
            visible: !root.alternative
            width: 13
            height: 13
            anchors.verticalCenter: parent.verticalCenter
            kind: "check"
            color: theme.ink
            opacity: root.selected ? 1 : 0
            scale: root.selected ? 1 : 0.4
            Behavior on scale { enabled: !theme.reducesMotion; NumberAnimation { duration: 200 } }
        }
    }
    FocusRing { anchors.fill: parent; shapeRadius: 10; shown: root.activeFocus }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        onClicked: if (root.enabled) root.clicked()
    }
}
