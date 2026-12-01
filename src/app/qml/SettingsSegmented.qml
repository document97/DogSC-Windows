import QtQuick
import DogSC

// A recessed track with a raised thumb under the chosen option.
// options: [{value, label, icon?, help?}]
Item {
    id: root
    property var options: []
    property string selection
    property string accessibleName
    signal selected(string value)
    readonly property int index: Math.max(0, options.findIndex(o => o.value === selection))
    property int hoveredIndex: -1
    implicitHeight: 38
    implicitWidth: row.implicitWidth + 6
    Accessible.role: Accessible.PageTabList
    Accessible.name: qsTr(accessibleName)

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: Qt.alpha(theme.chrome, 0.06)
    }
    Rectangle {
        readonly property real slot: (root.width - 6 - (root.options.length - 1) * 2) / Math.max(1, root.options.length)
        x: 3 + root.index * (slot + 2)
        y: 3
        width: slot
        height: root.height - 6
        radius: 16
        color: theme.thumb
        border.width: theme.dark ? 0 : 0.5
        border.color: theme.thumbShadow
        Behavior on x { enabled: !theme.reducesMotion; NumberAnimation { duration: 300; easing.type: Easing.OutCubic } }
    }
    Row {
        id: row
        x: 3
        y: 3
        spacing: 2
        Repeater {
            model: root.options
            delegate: Item {
                id: option
                required property var modelData
                required property int index
                readonly property bool isSelected: index === root.index
                width: (root.width - 6 - (root.options.length - 1) * 2) / Math.max(1, root.options.length)
                height: 32
                implicitWidth: content.implicitWidth + 24
                activeFocusOnTab: true
                Accessible.role: Accessible.PageTab
                Accessible.name: qsTr(modelData.label)
                Accessible.selected: isSelected
                Keys.onSpacePressed: root.selected(modelData.value)
                Row {
                    id: content
                    anchors.centerIn: parent
                    spacing: 6
                    AppLineIcon {
                        visible: !!option.modelData.icon
                        width: 15; height: 15
                        anchors.verticalCenter: parent.verticalCenter
                        kind: option.modelData.icon || ""
                        color: label.color
                    }
                    Text {
                        id: label
                        text: qsTr(option.modelData.label)
                        font.pointSize: 9
                        font.weight: Font.DemiBold
                        anchors.verticalCenter: parent.verticalCenter
                        color: option.isSelected ? theme.ink
                             : root.hoveredIndex === option.index ? Qt.alpha(theme.ink, 0.8) : theme.muted
                    }
                }
                FocusRing { shown: option.activeFocus }
                MouseArea {
                    id: optionArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onContainsMouseChanged: root.hoveredIndex = containsMouse ? option.index
                                                             : (root.hoveredIndex === option.index ? -1 : root.hoveredIndex)
                    onClicked: root.selected(option.modelData.value)
                }
                ToolTipText { hovered: optionArea.containsMouse; text: option.modelData.help ? qsTr(option.modelData.help) : "" }
            }
        }
    }
}
