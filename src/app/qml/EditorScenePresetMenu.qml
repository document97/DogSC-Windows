import QtQuick
import QtQuick.Controls
import DogSC

// EditorScenePresets.swift: toolbar Scene Preset trigger button + popover list
// + save/update naming popup.
Item {
    id: root
    readonly property var insp: editor.inspector
    readonly property var presets: insp.stylePresets
    property string updatingId: ""
    property string nameDraft: ""

    height: 30
    width: triggerRow.implicitWidth + 22
    opacity: editor.isCropping ? 0.4 : 1.0

    function openSaveDialog(presetId, initialName) {
        updatingId = presetId || ""
        nameDraft = initialName || insp.nextStylePresetName()
        nameField.text = nameDraft
        savePopup.open()
        nameField.forceActiveFocus()
        nameField.selectAll()
    }

    Rectangle {
        anchors.fill: parent
        radius: 15
        color: Qt.alpha(theme.chrome,
                        triggerMouse.pressed ? 0.12
                        : presetPopover.opened ? 0.10
                        : triggerMouse.containsMouse ? 0.07 : 0)
    }

    Row {
        id: triggerRow
        anchors.centerIn: parent
        spacing: 5
        AppLineIcon { width: 14; height: 14; anchors.verticalCenter: parent.verticalCenter; kind: "layers"; color: theme.secondaryText }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: root.presets.length === 0
                ? qsTr("保存场景")
                : (insp.activeStylePresetName.length > 0 ? insp.activeStylePresetName : qsTr("场景预设"))
            font.family: theme.fontFamily
            font.pointSize: 8.75
            font.weight: Font.Medium
            color: theme.primaryText
        }
        Rectangle {
            visible: insp.scenePresetIsModified
            width: 6; height: 6; radius: 3
            anchors.verticalCenter: parent.verticalCenter
            color: theme.amberAccent
        }
        AppLineIcon {
            visible: root.presets.length > 0
            width: 9; height: 9
            anchors.verticalCenter: parent.verticalCenter
            kind: "chevronDown"
            color: theme.secondaryText
        }
    }

    MouseArea {
        id: triggerMouse
        anchors.fill: parent
        enabled: !editor.isCropping
        hoverEnabled: true
        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: {
            if (root.presets.length === 0) root.openSaveDialog("", "")
            else if (presetPopover.opened) presetPopover.close()
            else presetPopover.open()
        }
    }

    Popup {
        id: presetPopover
        x: Math.round(root.width - width)
        y: root.height + 6
        width: 300
        padding: 14
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        background: Rectangle {
            radius: 14
            color: theme.panelSurface
            border.width: 1
            border.color: theme.hairline
        }

        contentItem: Column {
            spacing: 10

            Item {
                width: parent.width; height: 26
                Text {
                    anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("场景预设")
                    font.family: theme.fontFamily; font.pointSize: 10; font.weight: Font.DemiBold; color: theme.primaryText
                }
                Rectangle {
                    anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                    width: 26; height: 26; radius: 8
                    color: Qt.alpha(theme.chrome, addPMa.containsMouse ? 0.12 : 0.06)
                    AppLineIcon { anchors.centerIn: parent; width: 12; height: 12; kind: "plus"; color: theme.primaryText }
                    MouseArea {
                        id: addPMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                        onClicked: { presetPopover.close(); root.openSaveDialog("", "") }
                    }
                }
            }

            Flickable {
                width: parent.width
                height: Math.min(presetListCol.implicitHeight, 260)
                contentWidth: width
                contentHeight: presetListCol.implicitHeight
                clip: true

                Column {
                    id: presetListCol
                    width: parent.width
                    spacing: 6

                    Repeater {
                        model: root.presets
                        delegate: Rectangle {
                            required property var modelData
                            width: parent.width
                            height: 62
                            radius: 10
                            color: theme.cardFill
                            border.width: modelData.isActive ? 1.5 : 1
                            border.color: modelData.isActive ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.08)

                            Column {
                                anchors.fill: parent
                                anchors.margins: 8
                                spacing: 4
                                Item {
                                    width: parent.width; height: 24
                                    Row {
                                        anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; spacing: 6
                                        AppLineIcon { width: 13; height: 13; anchors.verticalCenter: parent.verticalCenter; kind: "layers"; color: modelData.isActive ? theme.primaryText : theme.secondaryText }
                                        Text { anchors.verticalCenter: parent.verticalCenter; text: modelData.name; font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium; color: theme.primaryText }
                                    }
                                    AppLineIcon {
                                        visible: !!modelData.isActive
                                        anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                                        width: 12; height: 12; kind: "check"; color: theme.platinumAccent
                                    }
                                    MouseArea {
                                        anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                        onClicked: { presetPopover.close(); insp.applyStylePreset(modelData.id) }
                                    }
                                }
                                Item {
                                    width: parent.width; height: 18
                                    Text {
                                        anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter
                                        text: modelData.isDefault ? qsTr("新录制默认") : qsTr("设为新录制默认")
                                        font.family: theme.fontFamily; font.pointSize: 8
                                        color: modelData.isDefault ? theme.platinumAccent : theme.tertiaryText
                                        MouseArea {
                                            anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                            onClicked: insp.setDefaultStylePreset(modelData.isDefault ? "" : modelData.id)
                                        }
                                    }
                                    AppLineIcon {
                                        anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                                        width: 12; height: 12; kind: "trash"; color: theme.tertiaryText
                                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.deleteStylePreset(modelData.id) }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            Rectangle {
                visible: insp.activeStylePresetId.length > 0
                width: parent.width; height: 30; radius: 8
                color: Qt.alpha(theme.chrome, updPMa.containsMouse ? 0.10 : 0.06)
                Text { anchors.centerIn: parent; text: qsTr("更新此预设…"); font.family: theme.fontFamily; font.pointSize: 8.75; color: theme.primaryText }
                MouseArea {
                    id: updPMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                    onClicked: { presetPopover.close(); root.openSaveDialog(insp.activeStylePresetId, insp.activeStylePresetName) }
                }
            }

            Text {
                width: parent.width
                text: insp.defaultStylePresetId.length === 0 ? qsTr("新录制沿用上次外观") : qsTr("新录制将应用已选默认场景")
                font.family: theme.fontFamily; font.pointSize: 8; color: theme.tertiaryText
            }
        }
    }

    Popup {
        id: savePopup
        x: Math.round(root.width - width)
        y: root.height + 6
        width: 280
        padding: 14
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        background: Rectangle {
            radius: 14
            color: theme.panelSurface
            border.width: 1
            border.color: theme.hairline
        }

        contentItem: Column {
            spacing: 10
            Text {
                text: root.updatingId.length > 0 ? qsTr("更新场景预设") : qsTr("保存场景预设")
                font.family: theme.fontFamily; font.pointSize: 9.75; font.weight: Font.DemiBold; color: theme.primaryText
            }
            Rectangle {
                width: parent.width; height: 30; radius: 8
                color: theme.controlWell
                border.width: 1; border.color: nameField.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.14)
                TextInput {
                    id: nameField
                    anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 8
                    verticalAlignment: TextInput.AlignVCenter
                    text: root.nameDraft
                    onTextEdited: root.nameDraft = text
                    font.family: theme.fontFamily; font.pointSize: 9; color: theme.primaryText
                    selectByMouse: true
                    onAccepted: {
                        if (insp.saveStylePreset(root.nameDraft, root.updatingId))
                            savePopup.close()
                    }
                }
            }
            Text {
                visible: insp.isStylePresetNameConflicting(root.nameDraft, root.updatingId)
                text: qsTr("已有同名场景预设")
                font.family: theme.fontFamily; font.pointSize: 8; color: "#EF4444"
            }
            Row {
                anchors.right: parent.right; spacing: 8
                Rectangle {
                    width: 56; height: 28; radius: 8; color: Qt.alpha(theme.chrome, 0.06)
                    Text { anchors.centerIn: parent; text: qsTr("取消"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: savePopup.close() }
                }
                Rectangle {
                    readonly property bool valid: root.nameDraft.trim().length > 0 && !insp.isStylePresetNameConflicting(root.nameDraft, root.updatingId)
                    width: 64; height: 28; radius: 8
                    color: theme.platinumAccent
                    opacity: valid ? 1.0 : 0.4
                    Text { anchors.centerIn: parent; text: qsTr("保存"); font.family: theme.fontFamily; font.pointSize: 8.5; font.weight: Font.DemiBold; color: theme.onAccent }
                    MouseArea {
                        anchors.fill: parent; enabled: parent.valid; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: {
                            if (insp.saveStylePreset(root.nameDraft, root.updatingId))
                                savePopup.close()
                        }
                    }
                }
            }
        }
    }
}
