import QtQuick
import QtQuick.Controls.Basic
import DogSC

// Everything not needed for every take: where it goes, how it is encoded,
// the memo and the way out. Controls explain themselves.
Column {
    id: root
    signal dismissRequested()
    property bool expandedQuality: false
    property bool expandedFrameRate: false
    readonly property var configuration: recorder.configuration
    readonly property bool showsSurfaceVisibility:
        recorder.mode !== "window" && recorder.selectedSource !== "window" && recorder.confirmedSource !== "window"
    spacing: 4

    RecorderSaveActionRow {
        width: parent.width
        title: recorder.destinationName
        translatesTitle: false
        glyph: "folder"
        onClicked: { root.dismissRequested(); recorder.chooseProjectsFolderRequested() }
    }
    Item {
        width: parent.width
        height: 42
        TextField {
            id: titleField
            anchors.fill: parent
            anchors.margins: 4
            anchors.leftMargin: 6
            anchors.rightMargin: 6
            text: recorder.titleDraft
            placeholderText: qsTr("自动命名")
            placeholderTextColor: theme.faint
            color: theme.ink
            font.family: theme.fontFamily
            font.pointSize: 9.75
            leftPadding: 12
            rightPadding: 12
            Accessible.name: qsTr("文件名")
            background: Rectangle { radius: height / 2; color: Qt.alpha(theme.chrome, 0.08) }
            onTextEdited: recorder.titleDraft = text
        }
    }
    // HEVC or H.264; ProRes is not available on Windows.
    Item {
        width: parent.width
        height: 42
        Rectangle {
            id: codecTrack
            anchors.fill: parent
            anchors.margins: 4
            anchors.leftMargin: 6
            anchors.rightMargin: 6
            radius: height / 2
            color: Qt.alpha(theme.chrome, 0.06)
            Rectangle {
                readonly property int index: root.configuration.captureCodec === "H.264" ? 1 : 0
                x: 2 + index * (codecTrack.width - 4) / 2
                y: 2
                width: (codecTrack.width - 4) / 2
                height: codecTrack.height - 4
                radius: height / 2
                color: theme.selection
                Behavior on x { enabled: !theme.reducesMotion; NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }
            }
            Row {
                anchors.fill: parent
                anchors.margins: 2
                Repeater {
                    model: ["HEVC", "H.264"]
                    Item {
                        required property string modelData
                        readonly property bool selected: root.configuration.captureCodec === modelData
                        width: (codecTrack.width - 4) / 2
                        height: codecTrack.height - 4
                        activeFocusOnTab: true
                        Accessible.role: Accessible.RadioButton
                        Accessible.name: modelData
                        Accessible.checked: selected
                        Keys.onSpacePressed: recorder.setCaptureCodec(modelData)
                        Text {
                            anchors.centerIn: parent
                            text: modelData
                            font.family: theme.fontFamily
                            font.pointSize: 9
                            font.weight: Font.Medium
                            color: parent.selected ? theme.ink : theme.muted
                        }
                        FocusRing { anchors.fill: parent; shown: parent.activeFocus }
                        MouseArea { anchors.fill: parent; onClicked: recorder.setCaptureCodec(modelData) }
                    }
                }
            }
        }
    }
    RecorderSaveActionRow {
        width: parent.width
        title: root.configuration.resolutionLimit
        glyph: "quality"
        showsChevron: false
        Accessible.name: qsTr("画质")
        onClicked: root.expandedQuality = !root.expandedQuality
        RecorderGlyph {
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            width: 9
            height: 9
            kind: "chevronDown"
            color: theme.faint
            rotation: root.expandedQuality ? 180 : 0
            Behavior on rotation { enabled: !theme.reducesMotion; NumberAnimation { duration: 200 } }
        }
    }
    Column {
        visible: root.expandedQuality
        x: 20
        width: parent.width - 20
        spacing: 2
        Repeater {
            model: ["原始分辨率", "最高 4K", "最高 1080p"]
            RecorderChoiceRow {
                required property string modelData
                width: parent.width
                title: modelData
                alternative: true
                selected: root.configuration.resolutionLimit === modelData
                onClicked: { recorder.setResolutionLimit(modelData); root.expandedQuality = false }
            }
        }
    }
    RecorderSaveActionRow {
        objectName: "recorder.frame-rate"
        width: parent.width
        title: (root.configuration.captureFrameRate || 60) + " fps"
        translatesTitle: false
        glyph: "play"
        showsChevron: false
        Accessible.name: qsTr("录制帧率")
        onClicked: root.expandedFrameRate = !root.expandedFrameRate
        RecorderGlyph {
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            width: 9
            height: 9
            kind: "chevronDown"
            color: theme.faint
            rotation: root.expandedFrameRate ? 180 : 0
            Behavior on rotation { enabled: !theme.reducesMotion; NumberAnimation { duration: 200 } }
        }
    }
    Flow {
        visible: root.expandedFrameRate
        x: 12
        width: parent.width - 24
        spacing: 6
        Repeater {
            model: [24, 30, 45, 60, 90, 120, 165]
            Rectangle {
                required property int modelData
                readonly property bool selected: (root.configuration.captureFrameRate || 60) === modelData
                width: Math.floor((parent.width - 18) / 4)
                height: 28
                radius: 8
                color: selected ? theme.selection : Qt.alpha(theme.chrome, fpsMa.containsMouse ? 0.12 : 0.06)
                Text {
                    anchors.centerIn: parent
                    text: modelData + " fps"
                    font.family: theme.fontFamily
                    font.pointSize: 8.5
                    font.weight: parent.selected ? Font.DemiBold : Font.Normal
                    color: parent.selected ? theme.ink : theme.muted
                }
                MouseArea {
                    id: fpsMa
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: { recorder.setCaptureFrameRate(modelData); root.expandedFrameRate = false }
                }
            }
        }
    }
    Text {
        x: 12
        width: parent.width - 24
        text: recorder.storageEstimateText
        color: theme.muted
        font.family: theme.fontFamily
        font.pointSize: 8.5
        elide: Text.ElideRight
    }
    Rectangle { x: 8; width: parent.width - 16; height: 1; color: Qt.alpha(theme.chrome, 0.09) }
    RecorderChoiceRow {
        objectName: "recorder.countdown"
        width: parent.width
        title: "开录 3 秒倒计时"
        selected: recorder.countdownEnabled === true
        onClicked: recorder.countdownEnabled = !(recorder.countdownEnabled === true)
    }
    RecorderChoiceRow {
        objectName: "recorder.floating-preview"
        width: parent.width
        title: "悬浮摄像头预览"
        selected: recorder.floatingCameraPreviewEnabled === true
        onClicked: recorder.floatingCameraPreviewEnabled = !(recorder.floatingCameraPreviewEnabled === true)
    }
    RecorderChoiceRow {
        objectName: "recorder.window-compact-hevc"
        visible: root.configuration.captureCodec === "HEVC"
        width: parent.width
        title: "单窗口紧凑 HEVC 编码"
        badge: "省空间"
        selected: recorder.windowCaptureCompactHevc === true
        onClicked: recorder.windowCaptureCompactHevc = !(recorder.windowCaptureCompactHevc === true)
    }
    Rectangle {
        visible: root.showsSurfaceVisibility
        x: 8; width: parent.width - 16; height: 1; color: Qt.alpha(theme.chrome, 0.09)
    }
    RecorderChoiceRow {
        objectName: "recorder.hide-desktop-files"
        visible: root.showsSurfaceVisibility
        width: parent.width
        title: "录制画面中隐藏桌面文件"
        badge: "实验性"
        selected: root.configuration.hidesDesktopFiles === true
        onClicked: recorder.setHidesDesktopFiles(!(root.configuration.hidesDesktopFiles === true))
    }
    RecorderChoiceRow {
        objectName: "recorder.hide-taskbar"
        visible: root.showsSurfaceVisibility
        width: parent.width
        title: "录制画面中隐藏任务栏"
        badge: "实验性"
        selected: root.configuration.hidesDock === true
        onClicked: recorder.setHidesDock(!(root.configuration.hidesDock === true))
    }
    Rectangle { x: 8; width: parent.width - 16; height: 1; color: Qt.alpha(theme.chrome, 0.09) }
    RecorderSaveActionRow {
        width: parent.width
        title: "单独录制摄像头…"
        glyph: "video"
        showsChevron: false
        onClicked: { root.dismissRequested(); recorder.openCameraStudio() }
    }
    RecorderSaveActionRow {
        width: parent.width
        title: "打开编辑器"
        glyph: "wand"
        showsChevron: false
        onClicked: { root.dismissRequested(); appShell.runTrayCommand("openEditor") }
    }
    RecorderSaveActionRow {
        width: parent.width
        title: "打开项目…"
        glyph: "tray"
        showsChevron: false
        onClicked: { root.dismissRequested(); appShell.runTrayCommand("openProject") }
    }
    RecorderSaveActionRow {
        width: parent.width
        title: recorderMemo.visible ? "收起备忘录" : "打开备忘录"
        glyph: "note"
        showsChevron: false
        onClicked: { root.dismissRequested(); recorderMemo.toggle() }
    }
    Rectangle { x: 8; width: parent.width - 16; height: 1; color: Qt.alpha(theme.chrome, 0.09) }
    RecorderSaveActionRow {
        width: parent.width
        title: "退出DogSC"
        glyph: "power"
        showsChevron: false
        onClicked: { root.dismissRequested(); appShell.quitRequested() }
    }
    Text {
        visible: recorder.frameRateWarning.length > 0
        width: parent.width
        leftPadding: 8
        rightPadding: 8
        topPadding: 4
        text: recorder.frameRateWarning
        wrapMode: Text.Wrap
        font.family: theme.fontFamily
        font.pointSize: 8.25
        color: theme.muted
    }
}
