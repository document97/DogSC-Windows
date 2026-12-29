import QtQuick
import DogSC

Column {
    id: page
    leftPadding: 6
    rightPadding: 6
    bottomPadding: 8
    spacing: 10
    readonly property real innerWidth: width - 12
    property string searchQuery: ""
    property string editingActionId: ""

    function formatCapturedShortcut(event) {
        if (event.key === Qt.Key_Control || event.key === Qt.Key_Shift ||
            event.key === Qt.Key_Alt || event.key === Qt.Key_Meta)
            return ""
        const parts = []
        if (event.modifiers & Qt.ControlModifier) parts.push("Ctrl")
        if (event.modifiers & Qt.AltModifier) parts.push("Alt")
        if (event.modifiers & Qt.ShiftModifier) parts.push("Shift")
        let keyName = ""
        if (event.key === Qt.Key_Space) keyName = "Space"
        else if (event.key === Qt.Key_Delete) keyName = "Delete"
        else if (event.key === Qt.Key_Backspace) keyName = "Backspace"
        else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) keyName = "Enter"
        else if (event.key === Qt.Key_Tab) keyName = "Tab"
        else if (event.key >= Qt.Key_F1 && event.key <= Qt.Key_F12) keyName = "F" + (event.key - Qt.Key_F1 + 1)
        else if (event.key >= Qt.Key_A && event.key <= Qt.Key_Z) keyName = String.fromCharCode(event.key)
        else if (event.key >= Qt.Key_0 && event.key <= Qt.Key_9) keyName = String.fromCharCode(event.key)
        else if (event.key === Qt.Key_Slash) keyName = "/"
        else if (event.key === Qt.Key_Comma) keyName = ","
        else if (event.key === Qt.Key_Period) keyName = "."
        else if (event.key === Qt.Key_Minus) keyName = "-"
        else if (event.key === Qt.Key_Equal) keyName = "="
        if (keyName.length === 0)
            return ""
        parts.push(keyName)
        return parts.join(" + ")
    }

    Item {
        id: shortcutCaptureItem
        width: 0; height: 0
        focus: page.editingActionId.length > 0
        Keys.onPressed: event => {
            if (page.editingActionId.length === 0)
                return
            if (event.key === Qt.Key_Escape) {
                page.editingActionId = ""
                event.accepted = true
                return
            }
            const seq = page.formatCapturedShortcut(event)
            if (seq.length > 0) {
                settings.setCustomShortcut(page.editingActionId, seq)
                page.editingActionId = ""
                event.accepted = true
            }
        }
    }

    function filteredGroups() {
        const q = searchQuery.trim().toLowerCase()
        const groups = settings.shortcutGroups || []
        if (q.length === 0)
            return groups
        const out = []
        for (let i = 0; i < groups.length; ++i) {
            const g = groups[i]
            const items = g.items || []
            const matched = []
            for (let j = 0; j < items.length; ++j) {
                const it = items[j]
                const hay = (it.action + " " + it.keys + " " + (it.note || "") + " " + g.title).toLowerCase()
                if (hay.indexOf(q) >= 0)
                    matched.push(it)
            }
            if (matched.length > 0)
                out.push({ id: g.id, title: g.title, items: matched })
        }
        return out
    }

    Row {
        width: page.innerWidth
        spacing: 8
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("点击快捷键徽标可自定义按键，Esc 取消")
            font.pixelSize: 11
            color: theme.muted
        }
        Item { width: Math.max(4, parent.width - 280); height: 1 }
        Rectangle {
            visible: settings.hasCustomShortcuts
            width: resetAllText.implicitWidth + 14
            height: 24
            radius: 7
            color: Qt.alpha(theme.chrome, resetAllMa.containsMouse ? 0.14 : 0.08)
            Text {
                id: resetAllText
                anchors.centerIn: parent
                text: qsTr("全部恢复默认")
                font.pixelSize: 11
                color: theme.ink
            }
            MouseArea {
                id: resetAllMa
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    page.editingActionId = ""
                    settings.resetAllCustomShortcuts()
                }
            }
        }
    }

    // Search bar
    Rectangle {
        width: page.innerWidth
        height: 36
        radius: 12
        color: theme.recessedSurface
        border.width: 1
        border.color: searchInput.activeFocus ? theme.focusRingBlue : theme.subtleDivider

        Row {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 10
            spacing: 8

            AppLineIcon {
                width: 14; height: 14
                anchors.verticalCenter: parent.verticalCenter
                kind: "search"
                color: theme.muted
            }

            TextInput {
                id: searchInput
                objectName: "settings.shortcuts.search"
                width: parent.width - 42
                anchors.verticalCenter: parent.verticalCenter
                color: theme.ink
                selectionColor: theme.selection
                font.pixelSize: 12
                clip: true
                text: page.searchQuery
                onTextChanged: page.searchQuery = text
                Text {
                    visible: searchInput.text.length === 0
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("搜索快捷键或操作名称…")
                    font.pixelSize: 12
                    color: theme.muted
                }
            }

            Item {
                width: 16; height: 16
                anchors.verticalCenter: parent.verticalCenter
                visible: page.searchQuery.length > 0
                AppLineIcon {
                    anchors.centerIn: parent
                    width: 12; height: 12
                    kind: "close"
                    color: theme.muted
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        page.searchQuery = ""
                        searchInput.text = ""
                    }
                }
            }
        }
    }

    Repeater {
        id: groupRepeater
        model: page.filteredGroups()
        delegate: Column {
            required property var modelData
            width: page.innerWidth
            spacing: 6

            Text {
                x: 4
                text: qsTr(modelData.title)
                font.pixelSize: 11
                font.weight: Font.DemiBold
                color: theme.muted
            }

            Rectangle {
                width: parent.width
                height: rowsCol.implicitHeight + 8
                radius: 14
                color: theme.recessedSurface
                border.width: 1
                border.color: theme.subtleDivider

                Column {
                    id: rowsCol
                    x: 12
                    y: 4
                    width: parent.width - 24

                    Repeater {
                        model: modelData.items
                        delegate: Item {
                            required property var modelData
                            required property int index
                            width: rowsCol.width
                            height: 36

                            Rectangle {
                                visible: index > 0
                                anchors.top: parent.top
                                anchors.left: parent.left
                                anchors.right: parent.right
                                height: 1
                                color: theme.subtleDivider
                            }

                            Row {
                                anchors.left: parent.left
                                anchors.right: rightControls.left
                                anchors.rightMargin: 10
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 6

                                Text {
                                    text: qsTr(modelData.action)
                                    font.pixelSize: 12
                                    font.weight: Font.Medium
                                    color: theme.ink
                                    elide: Text.ElideRight
                                }
                                Text {
                                    visible: (modelData.note || "").length > 0
                                    text: qsTr(modelData.note || "")
                                    font.pixelSize: 11
                                    color: theme.muted
                                    anchors.verticalCenter: parent.verticalCenter
                                    elide: Text.ElideRight
                                }
                            }

                            Row {
                                id: rightControls
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 6

                                Rectangle {
                                    visible: !!modelData.isCustom
                                    width: resetItemText.implicitWidth + 10
                                    height: 22
                                    radius: 6
                                    color: Qt.alpha(theme.chrome, resetItemMa.containsMouse ? 0.14 : 0.06)
                                    Text {
                                        id: resetItemText
                                        anchors.centerIn: parent
                                        text: qsTr("重置")
                                        font.pixelSize: 10
                                        color: theme.muted
                                    }
                                    MouseArea {
                                        id: resetItemMa
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: settings.resetCustomShortcut(modelData.id)
                                    }
                                }

                                Rectangle {
                                    id: keyCap
                                    readonly property bool recordingThis: page.editingActionId === modelData.id
                                    width: Math.max(keyText.implicitWidth + 16, recordingThis ? 96 : 0)
                                    height: 22
                                    radius: 6
                                    color: recordingThis ? Qt.alpha(theme.focusRingBlue, 0.18) : theme.raisedSurface
                                    border.width: 1
                                    border.color: recordingThis ? theme.focusRingBlue
                                                : modelData.isCustom ? theme.focusRingBlue
                                                : theme.subtleDivider

                                    Text {
                                        id: keyText
                                        anchors.centerIn: parent
                                        text: keyCap.recordingThis ? qsTr("请按键…") : modelData.keys
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                        color: keyCap.recordingThis ? theme.focusRingBlue : theme.ink
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        enabled: !!modelData.editable
                                        cursorShape: modelData.editable ? Qt.PointingHandCursor : Qt.ArrowCursor
                                        onClicked: {
                                            page.editingActionId = modelData.id
                                            shortcutCaptureItem.forceActiveFocus()
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Text {
        visible: page.filteredGroups().length === 0
        width: page.innerWidth
        horizontalAlignment: Text.AlignHCenter
        topPadding: 18
        bottomPadding: 18
        text: qsTr("未找到匹配的快捷键")
        font.pixelSize: 12
        color: theme.muted
    }
}
