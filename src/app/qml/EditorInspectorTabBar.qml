import QtQuick
import DogSC

// EditorInspectorTabBar.swift: six evenly spaced icon tabs at the top of the
// inspector column; only the active task expands to show its label inside a
// solid platinum pill.
Item {
    id: root
    property string selectedTab: "frame"
    property var tabs: []
    property bool cropping: false
    signal tabSelected(string tabId)

    property string hoveredTab: ""

    implicitHeight: 60
    height: 60
    opacity: cropping ? 0.45 : 1.0
    enabled: !cropping

    Row {
        anchors.centerIn: parent
        spacing: 2

        Repeater {
            model: root.tabs
            delegate: Item {
                id: btn
                required property var modelData
                readonly property bool selected: root.selectedTab === modelData.id
                readonly property bool available: modelData.available !== false
                readonly property bool hovered: root.hoveredTab === modelData.id && !selected && available
                objectName: "editor.workspace.tool." + modelData.id
                height: 44
                width: selected ? Math.max(44, contentRow.implicitWidth + 30) : 44
                opacity: available ? 1.0 : 0.35
                Accessible.role: Accessible.PageTab
                Accessible.name: qsTr(modelData.label)
                Accessible.selected: selected

                Behavior on width { enabled: !theme.reducesMotion; NumberAnimation { duration: 320; easing.type: Easing.OutCubic } }

                Rectangle {
                    anchors.fill: parent
                    radius: height / 2
                    color: btn.selected ? theme.platinumAccent
                         : btn.hovered ? Qt.alpha(theme.chrome, 0.06)
                         : "transparent"
                    Behavior on color { enabled: !theme.reducesMotion; ColorAnimation { duration: 150 } }
                }

                Row {
                    id: contentRow
                    anchors.centerIn: parent
                    spacing: 7
                    AppLineIcon {
                        width: 17; height: 17
                        anchors.verticalCenter: parent.verticalCenter
                        kind: btn.modelData.icon
                        color: btn.selected ? theme.onAccent
                             : btn.hovered ? theme.primaryText : theme.secondaryText
                    }
                    Text {
                        visible: btn.selected
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr(btn.modelData.label)
                        font.family: theme.fontFamily
                        font.pointSize: 9.75
                        font.weight: Font.DemiBold
                        color: theme.onAccent
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    enabled: btn.available && !root.cropping
                    hoverEnabled: true
                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onEntered: root.hoveredTab = btn.modelData.id
                    onExited: if (root.hoveredTab === btn.modelData.id) root.hoveredTab = ""
                    onClicked: if (!btn.selected) root.tabSelected(btn.modelData.id)
                }
            }
        }
    }
}
