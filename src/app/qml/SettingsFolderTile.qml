import QtQuick

Item {
    id: root
    property bool exportKind: false
    property string title
    property string path
    signal change()
    signal reveal()
    readonly property string displayName: {
        const parts = path.replace(/[\\/]+$/, "").split(/[\\/]/)
        return parts[parts.length - 1] || path
    }
    readonly property string parentPath: {
        const nativePath = path.replace(/\//g, "\\").replace(/\\+$/, "")
        const cut = nativePath.lastIndexOf("\\")
        const parent = cut > 0 ? nativePath.slice(0, cut) : nativePath
        const home = homeFolder.replace(/\//g, "\\")
        return home && parent.toLowerCase().startsWith(home.toLowerCase()) ? "~" + parent.slice(home.length) : parent
    }
    implicitHeight: 140
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: qsTr("在资源管理器中显示%@").replace("%@", qsTr(root.title))
    Accessible.description: root.path
    Keys.onSpacePressed: root.reveal()
    scale: tileArea.pressed && !theme.reducesMotion ? 0.98 : 1
    Behavior on scale { NumberAnimation { duration: 140 } }

    SettingsTile { anchors.fill: parent; hovered: tileArea.containsMouse }
    FocusRing { shown: root.activeFocus; shapeRadius: 18 }
    MouseArea {
        id: tileArea
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.reveal()
    }
    ToolTipText { hovered: tileArea.containsMouse; text: qsTr("在资源管理器中显示") }
    SettingsFolderArtwork { x: 14; y: 14; exportKind: root.exportKind; open: tileArea.containsMouse }
    Column {
        x: 14
        width: root.width - 28
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 14
        spacing: 2
        Text { text: qsTr(root.title); font.pointSize: 8.25; font.weight: Font.Medium; color: theme.muted }
        Text {
            width: parent.width
            text: root.displayName
            font.pointSize: 11.25
            font.weight: Font.DemiBold
            color: theme.ink
            elide: Text.ElideMiddle
        }
        Text {
            width: parent.width
            text: root.parentPath
            font.pointSize: 7.875
            color: theme.faint
            elide: Text.ElideLeft
        }
    }
    SettingsPillButton {
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 10
        compact: true
        text: qsTr("更改…")
        Accessible.name: qsTr("更改%@").replace("%@", qsTr(root.title))
        onClicked: root.change()
    }
}
