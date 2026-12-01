import QtQuick
import DogSC

// A full-width row on the save popover; the whole row is one target.
Item {
    id: root
    property string title
    property string glyph
    property string detail
    property bool showsChevron: true
    property bool translatesTitle: true
    signal clicked()
    implicitHeight: 36
    opacity: enabled ? 1 : 0.4
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: translatesTitle ? qsTr(title) : title
    Accessible.onPressAction: if (enabled) root.clicked()
    Keys.onSpacePressed: if (enabled) root.clicked()
    Keys.onReturnPressed: if (enabled) root.clicked()

    Rectangle {
        anchors.fill: parent
        radius: 9
        color: Qt.alpha(theme.chrome, area.pressed ? 0.1 : area.containsMouse && root.enabled ? 0.05 : 0)
    }
    Row {
        anchors.fill: parent
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        spacing: 10
        scale: area.pressed && !theme.reducesMotion ? 0.98 : 1
        Behavior on scale { enabled: !theme.reducesMotion; NumberAnimation { duration: 130 } }
        RecorderGlyph {
            width: 18
            height: 14
            anchors.verticalCenter: parent.verticalCenter
            kind: root.glyph
            color: theme.muted
        }
        Text {
            width: parent.width - 28 - trailing.width - 10
            anchors.verticalCenter: parent.verticalCenter
            text: root.translatesTitle ? qsTr(root.title) : root.title
            font.family: theme.fontFamily
            font.pointSize: 9.75
            color: theme.ink
            elide: Text.ElideMiddle
        }
        Item {
            id: trailing
            width: detailText.visible ? detailText.implicitWidth : chevron.visible ? 9 : 0
            height: parent.height
            Text {
                id: detailText
                visible: root.detail.length > 0
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr(root.detail)
                font.family: theme.fontFamily
                font.pointSize: 8.25
                color: theme.muted
            }
            RecorderGlyph {
                id: chevron
                visible: !detailText.visible && root.showsChevron
                width: 9
                height: 9
                anchors.verticalCenter: parent.verticalCenter
                kind: "chevronRight"
                color: theme.faint
            }
        }
    }
    FocusRing { anchors.fill: parent; shapeRadius: 9; shown: root.activeFocus }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        onClicked: if (root.enabled) root.clicked()
    }
}
