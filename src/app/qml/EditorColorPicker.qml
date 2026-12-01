import QtQuick
import QtQuick.Controls
import DogSC

// EditorColorPalette.swift & EditorHexColorInput.swift: swatches + hex input.
Item {
    id: root
    property string title: qsTr("颜色")
    property string hexColor: "#FFFFFF"
    property bool showsReset: false
    property bool isDefault: false
    property var swatches: ["#FFFFFF", "#111827", "#7C5CFC", "#38BDF8", "#10B981", "#F97316", "#EC4899"]

    signal colorPicked(string hex)
    signal resetClicked()

    width: parent ? parent.width : 284
    implicitHeight: col.implicitHeight

    Column {
        id: col
        width: parent.width
        spacing: 7

        Item {
            width: parent.width
            height: 20
            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                text: root.title
                font.family: theme.fontFamily
                font.pointSize: 8.75
                color: theme.secondaryText
            }
            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                Rectangle {
                    width: 76; height: 22; radius: 6
                    color: theme.controlWell
                    border.width: 1
                    border.color: hexInput.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.12)
                    TextInput {
                        id: hexInput
                        readonly property string syncedHex: root.hexColor.toUpperCase()
                        anchors.fill: parent
                        anchors.leftMargin: 6; anchors.rightMargin: 6
                        verticalAlignment: TextInput.AlignVCenter
                        text: syncedHex
                        onSyncedHexChanged: if (!activeFocus) text = syncedHex
                        font.family: "Consolas"
                        font.pointSize: 8.25
                        color: theme.primaryText
                        selectByMouse: true
                        onAccepted: {
                            root.colorPicked(text)
                            focus = false
                        }
                        onEditingFinished: root.colorPicked(text)
                    }
                }
                Rectangle {
                    visible: root.showsReset
                    width: 22; height: 22; radius: 6
                    color: Qt.alpha(theme.chrome, resetMouse.containsMouse ? 0.10 : 0.05)
                    opacity: root.isDefault ? 0.4 : 1.0
                    AppLineIcon { anchors.centerIn: parent; width: 12; height: 12; kind: "undo"; color: theme.secondaryText }
                    MouseArea {
                        id: resetMouse
                        anchors.fill: parent
                        enabled: !root.isDefault
                        hoverEnabled: true
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: root.resetClicked()
                    }
                }
            }
        }

        Row {
            spacing: 7
            Repeater {
                model: root.swatches
                delegate: Item {
                    required property string modelData
                    readonly property bool isSel: modelData.toUpperCase() === root.hexColor.toUpperCase() && !root.isDefault
                    width: 22; height: 22
                    Rectangle {
                        anchors.fill: parent
                        radius: 11
                        color: "transparent"
                        border.width: isSel ? 1.5 : 0
                        border.color: theme.platinumAccent
                    }
                    Rectangle {
                        anchors.centerIn: parent
                        width: 16; height: 16; radius: 8
                        color: modelData
                        border.width: 1
                        border.color: Qt.alpha(theme.chrome, 0.2)
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.colorPicked(modelData)
                    }
                }
            }
        }
    }
}
