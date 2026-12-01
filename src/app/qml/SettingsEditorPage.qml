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
}
