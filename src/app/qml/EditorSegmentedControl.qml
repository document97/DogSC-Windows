import QtQuick
import DogSC

// EditorControls.swift: EditorSegmentedControl with raised pill thumb.
Rectangle {
    id: root
    // Array of { id: "...", title: "...", icon: "" }
    property var options: []
    property string currentId: ""
    property bool enabledControl: true
    signal selected(string id)

    width: parent ? parent.width : 284
    height: 30
    radius: 9
    color: theme.controlWell
    border.width: 1
    border.color: Qt.alpha(theme.chrome, 0.07)
    opacity: enabledControl ? 1.0 : 0.45

    Row {
        anchors.fill: parent
        anchors.margins: 2
        spacing: 2

        Repeater {
            model: root.options
            delegate: Item {
                required property var modelData
                readonly property bool isSelected: modelData.id === root.currentId
                width: root.options.length > 0
                    ? Math.floor((root.width - 4 - Math.max(root.options.length - 1, 0) * 2) / root.options.length)
                    : 60
                height: parent.height

                Rectangle {
                    anchors.fill: parent
                    radius: 7
                    color: isSelected
                        ? theme.panelRaised
                        : Qt.alpha(theme.chrome, segMouse.containsMouse ? 0.06 : 0)
                    border.width: isSelected ? 1 : 0
                    border.color: Qt.alpha(theme.chrome, 0.12)
                }

                Row {
                    anchors.centerIn: parent
                    spacing: 4
                    AppLineIcon {
                        visible: !!modelData.icon && modelData.icon.length > 0
                        width: 12; height: 12
                        anchors.verticalCenter: parent.verticalCenter
                        kind: modelData.icon || ""
                        color: isSelected ? theme.primaryText : theme.secondaryText
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.title || ""
                        font.family: theme.fontFamily
                        font.pointSize: 8.5
                        font.weight: isSelected ? Font.DemiBold : Font.Normal
                        color: isSelected ? theme.primaryText : theme.secondaryText
                        elide: Text.ElideRight
                    }
                }

                MouseArea {
                    id: segMouse
                    anchors.fill: parent
                    enabled: root.enabledControl
                    hoverEnabled: true
                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: root.selected(modelData.id)
                }
            }
        }
    }
}
