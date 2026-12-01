import QtQuick

// A titled list of notes and actions; an action closes the popover first.
Column {
    id: root
    property string title
    // [{ kind: "info" | "separator" | "action", title, isOn, enabled, handler }]
    property var items: []
    signal dismissRequested()
    spacing: 2

    Text {
        leftPadding: 8
        topPadding: 4
        bottomPadding: 6
        text: qsTr(root.title)
        font.family: theme.fontFamily
        font.pointSize: 9
        font.weight: Font.Medium
        color: theme.muted
    }
    Repeater {
        model: root.items
        Item {
            id: entry
            required property var modelData
            width: root.width
            height: modelData.kind === "separator" ? 11 : modelData.kind === "info" ? note.implicitHeight : row.implicitHeight
            Rectangle {
                visible: entry.modelData.kind === "separator"
                x: 8; y: 5; width: parent.width - 16; height: 1
                color: Qt.alpha(theme.chrome, 0.09)
            }
            Text {
                id: note
                visible: entry.modelData.kind === "info"
                width: parent.width
                leftPadding: 8
                rightPadding: 8
                topPadding: 3
                bottomPadding: 3
                text: visible ? qsTr(entry.modelData.title) : ""
                wrapMode: Text.Wrap
                font.family: theme.fontFamily
                font.pointSize: 9
                color: theme.muted
            }
            RecorderChoiceRow {
                id: row
                visible: entry.modelData.kind === "action"
                width: parent.width
                title: visible ? entry.modelData.title : ""
                badge: visible && entry.modelData.badge ? entry.modelData.badge : ""
                selected: entry.modelData.isOn === true
                enabled: entry.modelData.enabled !== false
                onClicked: {
                    const handler = entry.modelData.handler
                    if (entry.modelData.keepOpen !== true)
                        root.dismissRequested()
                    Qt.callLater(handler)
                }
            }
        }
    }
}
