import QtQuick
import QtQuick.Controls
import DogSC

// EditorCanvasRatioSelector.swift: toolbar entry button + 320 pt popover with
// 3x2 preset grid, landscape/portrait orientation toggle and custom ratio entry.
Item {
    id: root
    property string ratioId: "adaptive"
    property string ratioLabel: "适应"
    property bool portrait: false
    property real customWidth: 16
    property real customHeight: 9
    property bool enabledActions: true

    signal presetSelected(string presetId)
    signal orientationSelected(bool isPortrait)
    signal customRatioApplied(real widthValue, real heightValue)

    property bool editingCustom: false
    property string widthText: "16"
    property string heightText: "9"
    readonly property string selectedPreset: editingCustom ? "custom" : ratioId
    readonly property bool customValid: {
        const w = Number(widthText)
        const h = Number(heightText)
        return isFinite(w) && isFinite(h) && w > 0 && h > 0 && (w / h) >= 0.1 && (w / h) <= 10.0
    }

    implicitHeight: 30
    implicitWidth: Math.ceil(entryRow.implicitWidth + 20)
    objectName: "editor.canvas.aspect-ratio"

    function formatNumber(v) {
        return Number(v).toFixed(3).replace(/\.?0+$/, "")
    }
    function openPopover() {
        editingCustom = ratioId === "custom"
        widthText = formatNumber(customWidth)
        heightText = formatNumber(customHeight)
        popover.open()
    }

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: Qt.alpha(theme.chrome,
                        entryArea.pressed ? 0.12
                        : popover.opened ? 0.10
                        : entryArea.containsMouse ? 0.07 : 0)
        Behavior on color { enabled: !theme.reducesMotion; ColorAnimation { duration: 140 } }
    }

    Row {
        id: entryRow
        anchors.centerIn: parent
        spacing: 7
        AppLineIcon {
            width: 13; height: 13
            anchors.verticalCenter: parent.verticalCenter
            kind: "aspect"
            color: theme.secondaryText
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr(root.ratioLabel)
            font.family: theme.fontFamily
            font.pointSize: 9
            font.weight: Font.Medium
            color: theme.secondaryText
        }
        AppLineIcon {
            width: 10; height: 10
            anchors.verticalCenter: parent.verticalCenter
            kind: "chevronDown"
            color: theme.tertiaryText
        }
    }

    MouseArea {
        id: entryArea
        anchors.fill: parent
        enabled: root.enabledActions
        hoverEnabled: true
        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: popover.opened ? popover.close() : root.openPopover()
    }

    Popup {
        id: popover
        x: Math.round((root.width - width) / 2)
        y: -height - 8
        width: 320
        padding: 16
        modal: false
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

        background: Rectangle {
            radius: 16
            color: theme.base
            border.width: 1
            border.color: theme.islandOutline
        }

        contentItem: Column {
            width: popover.availableWidth
            spacing: 14

            Row {
                width: parent.width
                Text {
                    width: parent.width - 26
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("画布比例")
                    font.family: theme.fontFamily
                    font.pointSize: 10.5
                    font.weight: Font.DemiBold
                    color: theme.primaryText
                }
                Item {
                    width: 26; height: 26
                    Rectangle {
                        anchors.fill: parent; radius: 8
                        color: Qt.alpha(theme.chrome, closeArea.containsMouse ? 0.08 : 0)
                    }
                    AppLineIcon { anchors.centerIn: parent; width: 13; height: 13; kind: "close"; color: theme.secondaryText }
                    MouseArea { id: closeArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: popover.close() }
                }
            }

            Grid {
                width: parent.width
                columns: 3
                spacing: 8
                Repeater {
                    model: [
                        { id: "adaptive", label: "适应", icon: "expand", aspect: 1 },
                        { id: "landscape", label: "16:9", icon: "", aspect: 16 / 9 },
                        { id: "standard", label: "4:3", icon: "", aspect: 4 / 3 },
                        { id: "cinema", label: "电影", icon: "", aspect: 2.39 },
                        { id: "square", label: "1:1", icon: "", aspect: 1 },
                        { id: "custom", label: "自定义", icon: "sliders", aspect: 1 }
                    ]
                    delegate: Item {
                        id: tile
                        required property var modelData
                        readonly property bool selected: root.selectedPreset === modelData.id
                        readonly property real boxH: Math.min(22, 30 / modelData.aspect)
                        readonly property real boxW: boxH * modelData.aspect
                        width: (parent.width - 16) / 3
                        height: 68

                        Rectangle {
                            anchors.fill: parent
                            radius: 10
                            color: tile.selected ? theme.selection : theme.cardFill
                            border.width: tile.selected ? 1.5 : (tileArea.containsMouse ? 1 : 0)
                            border.color: tile.selected ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.12)
                        }

                        Column {
                            anchors.centerIn: parent
                            spacing: 7
                            Item {
                                width: 34; height: 24
                                anchors.horizontalCenter: parent.horizontalCenter
                                AppLineIcon {
                                    visible: tile.modelData.icon.length > 0
                                    anchors.centerIn: parent
                                    width: 15; height: 15
                                    kind: tile.modelData.icon
                                    color: theme.primaryText
                                }
                                Rectangle {
                                    visible: tile.modelData.icon.length === 0
                                    anchors.centerIn: parent
                                    width: tile.boxW; height: tile.boxH
                                    radius: 3
                                    color: "transparent"
                                    border.width: 1.3
                                    border.color: theme.primaryText
                                }
                            }
                            Text {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: qsTr(tile.modelData.label)
                                font.family: theme.fontFamily
                                font.pointSize: 9
                                font.weight: tile.selected ? Font.Medium : Font.Normal
                                color: theme.primaryText
                            }
                        }

                        MouseArea {
                            id: tileArea
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                if (tile.modelData.id === "custom") {
                                    root.editingCustom = true
                                } else {
                                    root.editingCustom = false
                                    root.presetSelected(tile.modelData.id)
                                }
                            }
                        }
                    }
                }
            }

            // Custom ratio inputs.
            Column {
                visible: root.editingCustom
                width: parent.width
                spacing: 8
                Row {
                    width: parent.width
                    spacing: 8
                    Rectangle {
                        width: parent.width - applyBtn.width - 8
                        height: 32
                        radius: 8
                        color: theme.controlWell
                        Row {
                            anchors.fill: parent
                            anchors.leftMargin: 8; anchors.rightMargin: 8
                            spacing: 6
                            TextInput {
                                width: (parent.width - 18) / 2
                                height: parent.height
                                verticalAlignment: TextInput.AlignVCenter
                                horizontalAlignment: TextInput.AlignHCenter
                                text: root.widthText
                                onTextEdited: root.widthText = text
                                color: theme.primaryText
                                selectionColor: theme.selection
                                selectedTextColor: theme.primaryText
                                font.family: theme.fontFamily
                                font.pointSize: 9.75
                                font.weight: Font.Medium
                                selectByMouse: true
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: ":"
                                color: theme.secondaryText
                            }
                            TextInput {
                                width: (parent.width - 18) / 2
                                height: parent.height
                                verticalAlignment: TextInput.AlignVCenter
                                horizontalAlignment: TextInput.AlignHCenter
                                text: root.heightText
                                onTextEdited: root.heightText = text
                                color: theme.primaryText
                                selectionColor: theme.selection
                                selectedTextColor: theme.primaryText
                                font.family: theme.fontFamily
                                font.pointSize: 9.75
                                font.weight: Font.Medium
                                selectByMouse: true
                            }
                        }
                    }
                    Rectangle {
                        id: applyBtn
                        width: 60; height: 32; radius: 8
                        color: root.customValid ? Qt.alpha(theme.chrome, applyArea.containsMouse ? 0.14 : 0.08) : Qt.alpha(theme.chrome, 0.04)
                        opacity: root.customValid ? 1.0 : 0.4
                        Text {
                            anchors.centerIn: parent
                            text: qsTr("应用")
                            font.family: theme.fontFamily
                            font.pointSize: 9
                            font.weight: Font.Medium
                            color: theme.primaryText
                        }
                        MouseArea {
                            id: applyArea
                            anchors.fill: parent
                            enabled: root.customValid
                            hoverEnabled: true
                            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                            onClicked: root.customRatioApplied(Number(root.widthText), Number(root.heightText))
                        }
                    }
                }
                Text {
                    width: parent.width
                    text: qsTr("输入宽高比例，例如 3:2（支持 1:10 至 10:1）")
                    font.family: theme.fontFamily
                    font.pointSize: 8.25
                    color: theme.popoverSecondaryText
                    wrapMode: Text.WordWrap
                }
            }

            // Landscape / portrait switch.
            Rectangle {
                visible: !root.editingCustom && root.selectedPreset !== "adaptive" && root.selectedPreset !== "square"
                width: parent.width
                height: 36
                radius: 10
                color: theme.controlWell
                Row {
                    anchors.fill: parent
                    anchors.margins: 2
                    spacing: 4
                    Repeater {
                        model: [
                            { title: "横向", icon: "shapeWide", isPortrait: false },
                            { title: "竖向", icon: "portrait", isPortrait: true }
                        ]
                        delegate: Item {
                            id: orientBtn
                            required property var modelData
                            readonly property bool active: root.portrait === modelData.isPortrait
                            width: (parent.width - 4) / 2
                            height: parent.height
                            Rectangle {
                                anchors.fill: parent
                                radius: 8
                                color: orientBtn.active ? theme.thumb : (orientArea.containsMouse ? Qt.alpha(theme.chrome, 0.05) : "transparent")
                            }
                            Row {
                                anchors.centerIn: parent
                                spacing: 6
                                AppLineIcon {
                                    width: 14; height: 14
                                    anchors.verticalCenter: parent.verticalCenter
                                    kind: orientBtn.modelData.icon
                                    color: orientBtn.active ? theme.primaryText : theme.secondaryText
                                }
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: qsTr(orientBtn.modelData.title)
                                    font.family: theme.fontFamily
                                    font.pointSize: 9
                                    font.weight: Font.Medium
                                    color: orientBtn.active ? theme.primaryText : theme.secondaryText
                                }
                            }
                            MouseArea {
                                id: orientArea
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.orientationSelected(orientBtn.modelData.isPortrait)
                            }
                        }
                    }
                }
            }
        }
    }
}
