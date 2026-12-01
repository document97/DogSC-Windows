import QtQuick

// Six dots; dragging them moves the island.
Item {
    id: root
    property Window window
    implicitWidth: 22
    implicitHeight: 40
    Accessible.role: Accessible.Grip
    Accessible.name: qsTr("拖动录制条")
    Row {
        anchors.centerIn: parent
        spacing: 3
        Repeater {
            model: 2
            Column {
                spacing: 3
                Repeater {
                    model: 3
                    Rectangle { width: 2; height: 2; radius: 1; color: theme.faint }
                }
            }
        }
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.OpenHandCursor
        onPressed: if (root.window) root.window.startSystemMove()
    }
    ToolTipText { hovered: area.containsMouse; text: qsTr("拖动录制条") }
}
