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

    Item { width: 1; height: 2 }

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
                                anchors.right: keyCap.left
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

                            Rectangle {
                                id: keyCap
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                width: keyText.implicitWidth + 16
                                height: 22
                                radius: 6
                                color: theme.raisedSurface
                                border.width: 1
                                border.color: theme.subtleDivider

                                Text {
                                    id: keyText
                                    anchors.centerIn: parent
                                    text: modelData.keys
                                    font.pixelSize: 11
                                    font.weight: Font.DemiBold
                                    color: theme.ink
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
