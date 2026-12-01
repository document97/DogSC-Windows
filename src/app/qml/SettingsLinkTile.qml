import QtQuick
import DogSC

Item {
    id: root
    property string icon
    property string title
    property string trailingIcon: "external"
    signal clicked()
    implicitHeight: 100
    activeFocusOnTab: true
    Accessible.role: Accessible.Link
    Accessible.name: qsTr(title)
    Keys.onSpacePressed: clicked()
    scale: area.pressed && !theme.reducesMotion ? 0.97 : 1
    Behavior on scale { NumberAnimation { duration: 140 } }
    SettingsTile { anchors.fill: parent; hovered: area.containsMouse }
    FocusRing { shown: root.activeFocus; shapeRadius: 18 }
    AppLineIcon {
        x: 12; y: 12; width: 22; height: 22
        kind: root.icon
        color: area.containsMouse ? theme.ink : theme.muted
    }
    AppLineIcon {
        readonly property bool nudged: area.containsMouse && !theme.reducesMotion
        x: root.width - 23 + (nudged ? 2 : 0)
        y: 12 + (nudged && root.trailingIcon === "external" ? -2 : 0)
        width: 11; height: 11
        kind: root.trailingIcon
        color: area.containsMouse ? theme.muted : theme.faint
        Behavior on x { NumberAnimation { duration: 220 } }
        Behavior on y { NumberAnimation { duration: 220 } }
    }
    Text {
        x: 12
        width: root.width - 24
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 12
        text: qsTr(root.title)
        font.pointSize: 9.375
        font.weight: Font.DemiBold
        color: theme.ink
        wrapMode: Text.Wrap
        maximumLineCount: 2
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
    }
}
