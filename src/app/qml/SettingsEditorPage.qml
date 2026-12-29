import QtQuick
import DogSC

Column {
    id: page
    leftPadding: 6
    rightPadding: 6
    bottomPadding: 4
    readonly property real innerWidth: width - 12
    readonly property bool showsDark: settings.appearance === "dark"
                                      || (settings.appearance === "system" && theme.dark)
    readonly property var previewOptions: [
        { value: "low", label: "清晰预览", help: "播放更流畅" },
        { value: "full", label: "完整分辨率", help: "保留素材细节" }
    ]
    Component.onCompleted: settings.refreshDesktopPicture()

    Item { width: 1; height: 6 }
    SettingsEditorMiniature {
        width: page.innerWidth
        dark: page.showsDark
        sharp: settings.previewMode === "full"
        qualityNote: qsTr(settings.previewMode === "low" ? "播放更流畅" : "保留素材细节")
        resetPulse: settings.didResetWindowState
    }
    Item { width: 1; height: 8 }
    SettingsControlLine {
        width: page.innerWidth
        title: "外观"
        SettingsSegmented {
            width: parent.width
            accessibleName: "外观偏好"
            options: [
                { value: "system", label: "跟随系统", icon: "appearance" },
                { value: "light", label: "浅色", icon: "sun" },
                { value: "dark", label: "深色", icon: "moon" }
            ]
            selection: settings.appearance
            onSelected: value => settings.appearance = value
        }
    }
    SettingsControlLine {
        width: page.innerWidth
        title: "预览画质"
        SettingsSegmented {
            width: parent.width
            accessibleName: "预览画质"
            options: page.previewOptions
            selection: settings.previewMode
            onSelected: value => settings.previewMode = value
        }
    }
    SettingsControlLine {
        width: page.innerWidth
        title: "默认导出编码"
        SettingsSegmented {
            width: parent.width
            accessibleName: "默认导出编码"
            options: [
                { value: "h264", label: "H.264", help: "兼容性最好" },
                { value: "hevc", label: "HEVC", help: "体积更小" }
            ]
            selection: settings.defaultExportCodec
            onSelected: value => settings.defaultExportCodec = value
        }
    }
    SettingsControlLine {
        width: page.innerWidth
        title: "默认导出质量"
        SettingsSegmented {
            width: parent.width
            accessibleName: "默认导出质量"
            options: [
                { value: "compact", label: "体积优先" },
                { value: "high", label: "高质量" },
                { value: "maximum", label: "极致" }
            ]
            selection: settings.defaultExportQuality
            onSelected: value => settings.defaultExportQuality = value
        }
    }
    SettingsControlLine {
        width: page.innerWidth
        title: "编辑窗口布局"
        Item {
            width: parent.width
            height: 30
            Text {
                anchors.right: resetButton.left
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                visible: settings.didResetWindowState
                text: qsTr("已恢复默认大小与位置")
                font.pointSize: 8.25
                font.weight: Font.Medium
                color: theme.positiveInk
            }
            SettingsPillButton {
                id: resetButton
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                compact: true
                text: qsTr(settings.didResetWindowState ? "已重置" : "重置布局")
                textColor: settings.didResetWindowState ? theme.positiveInk : theme.ink
                Accessible.name: qsTr(settings.didResetWindowState ? "编辑窗口布局已重置" : "重置编辑窗口布局")
                leading: Component {
                    AppLineIcon {
                        width: 12; height: 12
                        kind: settings.didResetWindowState ? "check" : "refresh"
                        color: settings.didResetWindowState ? theme.positiveInk : theme.ink
                    }
                }
                onClicked: settings.resetEditorWindowState()
            }
        }
    }
    SettingsControlLine {
        width: page.innerWidth
        title: "导出缓存"
        Item {
            width: parent.width
            height: 30
            Text {
                anchors.left: parent.left
                anchors.right: cacheToggle.left
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("复用相同规格的导出成片，加速重复导出")
                font.pixelSize: 11
                color: theme.muted
                elide: Text.ElideRight
            }
            SettingsToggle {
                id: cacheToggle
                objectName: "settings.editor.export-cache-enabled"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                accessibleName: "启用导出缓存"
                checked: settings.exportCacheEnabled
                onToggled: checked => settings.exportCacheEnabled = checked
            }
        }
    }
    SettingsControlLine {
        visible: settings.exportCacheEnabled
        width: page.innerWidth
        title: "缓存上限"
        SettingsSegmented {
            width: parent.width
            accessibleName: "导出缓存上限"
            options: [
                { value: "512", label: "512 MB" },
                { value: "2048", label: "2 GB" },
                { value: "4096", label: "4 GB" },
                { value: "8192", label: "8 GB" }
            ]
            selection: String(settings.exportCacheLimitMB)
            onSelected: value => settings.exportCacheLimitMB = Number(value)
        }
    }
    SettingsControlLine {
        width: page.innerWidth
        title: "缓存占用"
        Item {
            width: parent.width
            height: 30
            Text {
                objectName: "settings.editor.export-cache-usage"
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                text: settings.exportCacheUsageText
                font.pixelSize: 12
                font.weight: Font.Medium
                color: theme.ink
            }
            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8
                SettingsPillButton {
                    objectName: "settings.editor.export-cache-clear-others"
                    compact: true
                    enabled: settings.exportCacheUsageBytes > 0
                    text: qsTr("清理其他项目")
                    onClicked: settings.clearOtherProjectsExportCache()
                }
                SettingsPillButton {
                    objectName: "settings.editor.export-cache-clear"
                    compact: true
                    enabled: settings.exportCacheUsageBytes > 0
                    text: qsTr("清理缓存")
                    onClicked: settings.clearExportCache()
                }
            }
        }
    }
}
