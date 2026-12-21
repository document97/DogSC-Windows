import QtQuick
import QtQuick.Window
import DogSC

// The tray's command menu, drawn on the recorder's own surface so it matches
// the island and its popovers. It opens above the pointer, like a shell
// menu, and closes when it loses focus, on Esc or after a command.
Window {
    id: root
    // As wide as the longest command, like a shell menu.
    readonly property int menuWidth: {
        let widest = 150
        for (let i = 0; i < commands.count; ++i) {
            const item = commands.itemAt(i)
            if (item) widest = Math.max(widest, item.naturalWidth)
        }
        return Math.ceil(widest + 12)
    }
    readonly property int menuHeight: Math.ceil(column.implicitHeight + 12)
    property bool arrived: false
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.NoDropShadowWindowHint
    color: "transparent"
    width: menuWidth
    height: menuHeight
    visible: false

    function popup(x, y) {
        root.x = x
        root.y = y
        arrived = false
        show()
        raise()
        requestActivate()
        arrived = true
    }
    function run(command) {
        hide()
        Qt.callLater(appShell.runTrayCommand, command)
    }
    onActiveChanged: if (!active && visible) hide()

    RecorderSurface {
        anchors.fill: parent
        radius: 12
        opacity: root.arrived ? 1 : 0
        Behavior on opacity { enabled: !theme.reducesMotion; NumberAnimation { duration: 120 } }

        Column {
            id: column
            anchors.fill: parent
            anchors.margins: 6
            Repeater {
                id: commands
                model: {
                    const items = [
                        { command: "open", title: "打开 DogSC", icon: "record" },
                        { command: "openEditor", title: "打开编辑器", icon: "film" },
                        { command: "openProject", title: "打开项目…", icon: "folder", shortcut: "Ctrl+O" },
                        { command: "openProjectsFolder", title: "打开项目文件夹", icon: "folder" },
                        { command: "openExportFolder", title: "打开导出文件夹", icon: "folder" }
                    ]
                    const recov = appShell.recoverableProjects || []
                    for (let i = 0; i < Math.min(recov.length, 2); ++i)
                        items.push({ command: "openProjectPath:" + recov[i].path, title: "恢复：" + recov[i].title, icon: "refresh" })
                    const rec = appShell.recentProjects || []
                    if (rec.length > 0) {
                        items.push({ separator: true })
                        for (let i = 0; i < Math.min(rec.length, 4); ++i)
                            items.push({ command: "openProjectPath:" + rec[i].path, title: rec[i].title, icon: "film" })
                    }
                    items.push({ separator: true })
                    items.push({ command: "settings", title: "设置…", icon: "settings", shortcut: "Ctrl+," })
                    items.push({ command: "guide", title: "首次使用引导…", icon: "sparkle", enabled: settings.guideAvailable })
                    items.push({ command: "about", title: "关于 DogSC", icon: "info" })
                    items.push({ separator: true })
                    items.push({ command: "quit", title: "退出 DogSC", icon: "close" })
                    return items
                }
                Item {
                    id: entry
                    required property var modelData
                    readonly property bool usable: modelData.enabled !== false
                    width: column.width
                    readonly property real naturalWidth: modelData.separator ? 0
                        : 10 + 16 + 10 + titleText.implicitWidth + (shortcutText.text ? 24 + shortcutText.implicitWidth : 0) + 10
                    height: modelData.separator ? 9 : 30
                    objectName: modelData.command ? "tray." + modelData.command : ""
                    Accessible.role: modelData.separator ? Accessible.Separator : Accessible.MenuItem
                    Accessible.name: modelData.separator ? "" : qsTr(modelData.title)
                    Accessible.onPressAction: if (usable) root.run(modelData.command)

                    Rectangle {
                        visible: entry.modelData.separator === true
                        x: 10; y: 4; width: parent.width - 20; height: 1
                        color: Qt.alpha(theme.chrome, 0.09)
                    }
                    Rectangle {
                        visible: !entry.modelData.separator
                        anchors.fill: parent
                        radius: 7
                        color: Qt.alpha(theme.chrome, area.pressed ? 0.1 : area.containsMouse && entry.usable ? 0.06 : 0)
                    }
                    Row {
                        visible: !entry.modelData.separator
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 10
                        opacity: entry.usable ? 1 : 0.4
                        AppLineIcon {
                            width: 16; height: 16
                            anchors.verticalCenter: parent.verticalCenter
                            kind: entry.modelData.icon || ""
                            color: theme.muted
                        }
                        Text {
                            id: titleText
                            width: parent.width - 26 - shortcutText.width - 10
                            anchors.verticalCenter: parent.verticalCenter
                            text: entry.modelData.title ? qsTr(entry.modelData.title) : ""
                            font.family: theme.fontFamily
                            font.pointSize: 9
                            color: theme.ink
                            elide: Text.ElideRight
                        }
                        Text {
                            id: shortcutText
                            anchors.verticalCenter: parent.verticalCenter
                            text: entry.modelData.shortcut || ""
                            font.family: theme.fontFamily
                            font.pointSize: 8
                            color: theme.faint
                        }
                    }
                    MouseArea {
                        id: area
                        anchors.fill: parent
                        enabled: !entry.modelData.separator
                        hoverEnabled: true
                        onClicked: if (entry.usable) root.run(entry.modelData.command)
                    }
                }
            }
        }
    }
    Shortcut { sequences: [StandardKey.Cancel]; onActivated: root.hide() }
}
