import QtQuick
import DogSC

Column {
    id: page
    leftPadding: 6
    rightPadding: 6
    bottomPadding: 4
    readonly property real innerWidth: width - 12
    Component.onCompleted: settings.refreshDesktopPicture()

    Item { width: 1; height: 6 }
    SettingsRecordingScene {
        width: page.innerWidth
        systemAudio: settings.recordsSystemAudio
        microphone: settings.recordsMicrophone
        shape: settings.cameraShape
    }
    Item { width: 1; height: 8 }
    SettingsControlLine {
        width: page.innerWidth
        title: "默认音频输入"
        Row {
            width: parent.width
            spacing: 6
            SettingsInputChip {
                width: (parent.width - 6) / 2
                title: "系统声音"
                onIcon: "speaker"
                offIcon: "speakerOff"
                accessibleName: "默认录制系统声音"
                checked: settings.recordsSystemAudio
                onToggled: checked => settings.recordsSystemAudio = checked
            }
            SettingsInputChip {
                width: (parent.width - 6) / 2
                title: "麦克风"
                onIcon: "microphone"
                offIcon: "microphone"
                accessibleName: "默认录制麦克风声音"
                checked: settings.recordsMicrophone
                onToggled: checked => settings.recordsMicrophone = checked
            }
        }
    }
    Row {
        visible: settings.recordsMicrophone && settings.microphoneName.length > 0
        leftPadding: 124
        spacing: 5
        height: visible ? 18 : 0
        AppLineIcon { width: 10; height: 10; kind: "microphone"; color: theme.faint; anchors.verticalCenter: parent.verticalCenter }
        Text {
            width: page.innerWidth - 124 - 20
            text: settings.microphoneName
            font.pointSize: 8.25
            font.weight: Font.Medium
            color: theme.faint
            elide: Text.ElideMiddle
        }
    }
    SettingsControlLine {
        width: page.innerWidth
        title: "悬浮窗形状"
        SettingsSegmented {
            width: parent.width
            accessibleName: "悬浮窗形状"
            options: [
                { value: "circle", label: "圆形", icon: "shapeCircle" },
                { value: "roundedSquare", label: "圆角方形", icon: "shapeRounded" },
                { value: "sourceAspect", label: "画面比例", icon: "shapeWide" }
            ]
            selection: settings.cameraShape
            onSelected: value => settings.cameraShape = value
        }
    }
    SettingsControlLine {
        width: page.innerWidth
        title: "记录键盘提示"
        Row {
            width: parent.width
            spacing: 10
            SettingsToggle {
                anchors.verticalCenter: parent.verticalCenter
                accessibleName: "记录键盘提示"
                checked: settings.recordsKeyboardHints
                onToggled: checked => settings.recordsKeyboardHints = checked
            }
            Text {
                width: Math.max(40, parent.width - 52)
                anchors.verticalCenter: parent.verticalCenter
                text: "仅记录快捷键与打字节奏，绝不保存键入文字"
                font.pointSize: 8.25
                color: theme.faint
                wrapMode: Text.WordWrap
            }
        }
    }
}
