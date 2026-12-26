import QtQuick
import DogSC

// The take itself: a breathing point, the running time and the voice, then
// marker, memo, pause, more and the one solid stop control.
Item {
    id: root
    property Window window
    property RecorderPopover popover
    property string pendingAction
    readonly property var configuration: recorder.configuration
    readonly property var warning: recorder.qualityWarning
    signal confirmRequested(string action)
    implicitWidth: row.implicitWidth + 22
    implicitHeight: 48

    function anchorOf(item) {
        const p = item.mapToGlobal(0, 0)
        return Qt.rect(p.x, p.y, item.width, item.height)
    }

    Row {
        id: row
        anchors.left: parent.left
        anchors.leftMargin: 16
        anchors.verticalCenter: parent.verticalCenter
        spacing: 0
        Row {
            spacing: 9
            rightPadding: 12
            anchors.verticalCenter: parent.verticalCenter
            // A live take breathes; a paused one holds still in amber.
            Rectangle {
                id: indicator
                readonly property bool breathes: !recorder.paused && !theme.reducesMotion
                width: 8
                height: 8
                radius: 4
                anchors.verticalCenter: parent.verticalCenter
                color: recorder.paused ? Qt.rgba(0.95, 0.62, 0.2, 1) : theme.recording
                SequentialAnimation on opacity {
                    running: indicator.breathes
                    loops: Animation.Infinite
                    NumberAnimation { to: 0.32; duration: 900; easing.type: Easing.InOutQuad }
                    NumberAnimation { to: 1; duration: 900; easing.type: Easing.InOutQuad }
                    onRunningChanged: if (!running) indicator.opacity = 1
                }
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(46, implicitWidth)
                text: recorder.elapsedText
                font.family: theme.fontFamily
                font.pointSize: 11.25
                font.weight: Font.DemiBold
                font.features: { "tnum": 1 }
                color: recorder.paused ? theme.muted : theme.ink
                Accessible.name: qsTr(recorder.paused ? "已暂停" : "录制中")
            }
            RecorderLevelWave {
                visible: root.configuration.recordsMicrophone
                bars: true
                active: !recorder.paused
                width: 16
                height: 14
                anchors.verticalCenter: parent.verticalCenter
            }
            RecorderIconButton {
                id: warningButton
                visible: root.warning.title !== undefined
                width: 24
                height: 28
                anchors.verticalCenter: parent.verticalCenter
                title: root.warning.help || ""
                glyph: "warning"
                glyphSize: 12
                glyphColor: "#ff9f0a"
                onClicked: root.popover.toggle("recording-quality", root.anchorOf(warningButton), 290, qualityPanel)
            }
            RecorderIconButton {
                id: micNoticeButton
                objectName: "recording.microphone.notice"
                visible: recorder.microphoneNotice.length > 0
                width: 24
                height: 28
                anchors.verticalCenter: parent.verticalCenter
                title: recorder.microphoneNotice
                glyph: "micOff"
                glyphSize: 12
                glyphColor: "#ff9f0a"
                onClicked: root.popover.toggle("microphone-notice", root.anchorOf(micNoticeButton), 280, micNoticePanel)
            }
        }
        RecorderIconButton {
            id: markerButton
            width: 36
            height: 36
            anchors.verticalCenter: parent.verticalCenter
            glyph: "bookmark"
            glyphSize: 13
            enabled: recorder.canAddMarker
            title: recorder.markerShortcutAvailable ? "添加录制标记（Ctrl+Alt+M）；保存到项目，不会录入画面"
                                                    : "添加录制标记；全局快捷键不可用，请使用此按钮"
            Accessible.name: qsTr("添加录制标记")
            onClicked: recorder.addRecordingMarker()
            Text {
                visible: recorder.markerCount > 0
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.rightMargin: 3
                anchors.topMargin: 2
                text: recorder.markerCount
                font.pointSize: 6.75
                font.bold: true
                color: theme.ink
            }
        }
        RecorderIconButton {
            width: 36
            height: 36
            anchors.verticalCenter: parent.verticalCenter
            glyph: "note"
            glyphSize: 14
            glyphColor: recorderMemo.visible ? theme.ink : theme.muted
            selected: recorderMemo.visible
            title: "备忘录"
            Accessible.name: qsTr(recorderMemo.visible ? "收起备忘录" : "打开备忘录")
            onClicked: recorderMemo.toggle()
        }
        RecorderIconButton {
            width: 36
            height: 36
            anchors.verticalCenter: parent.verticalCenter
            glyph: recorder.paused ? "play" : "pause"
            glyphSize: 13
            enabled: !recorder.pauseTransitioning
            title: recorder.paused ? "继续录制" : "暂停录制"
            onClicked: recorder.toggleRecordingPause()
        }
        RecorderIconButton {
            id: moreButton
            width: 32
            height: 36
            anchors.verticalCenter: parent.verticalCenter
            glyph: "ellipsis"
            glyphSize: 14
            glyphColor: theme.muted
            title: "更多录制操作"
            onClicked: root.popover.toggle("recording-more", root.anchorOf(moreButton), 290, morePanel)
        }
        Item {
            width: 42
            height: 36
            anchors.verticalCenter: parent.verticalCenter
            RecorderIconButton {
                x: 6
                width: 36
                height: 36
                title: "结束录制"
                highlightOpacity: 0
                Rectangle { anchors.fill: parent; radius: 18; color: theme.recording }
                Rectangle { anchors.centerIn: parent; width: 11; height: 11; radius: 2.5; color: "white" }
                onClicked: recorder.stopRecording()
            }
        }
        RecorderDragGrip { window: root.window; anchors.verticalCenter: parent.verticalCenter }
    }

    Component {
        id: qualityPanel
        RecorderActionList {
            title: root.warning.title || ""
            items: [
                { kind: "info", title: root.warning.recentDroppedFrames || "" },
                { kind: "info", title: root.warning.recentWriteHealth || "" },
                { kind: "info", title: root.warning.droppedFrames || "" },
                { kind: "separator" },
                { kind: "info", title: "可变帧率的正常降帧不会触发此提示" },
                { kind: "info", title: "这是画面写入提示，与录音无关" }
            ]
            onDismissRequested: root.popover.dismiss()
        }
    }
    Component {
        id: morePanel
        RecorderActionList {
            title: "录制操作"
            items: {
                const list = []
                if (root.configuration.source !== "window") {
                    list.push({
                        kind: "action",
                        title: "录制画面中隐藏桌面文件",
                        badge: "实验性",
                        isOn: root.configuration.hidesDesktopFiles === true,
                        keepOpen: true,
                        handler: () => recorder.setHidesDesktopFiles(!(root.configuration.hidesDesktopFiles === true))
                    })
                    list.push({
                        kind: "action",
                        title: "录制画面中隐藏任务栏",
                        badge: "实验性",
                        isOn: root.configuration.hidesDock === true,
                        keepOpen: true,
                        handler: () => recorder.setHidesDock(!(root.configuration.hidesDock === true))
                    })
                    list.push({ kind: "separator" })
                }
                list.push({
                    kind: "action",
                    title: "重新录制…",
                    enabled: !recorder.pauseTransitioning,
                    handler: () => root.confirmRequested("restart")
                })
                list.push({
                    kind: "action",
                    title: "丢弃这次录制…",
                    enabled: !recorder.pauseTransitioning,
                    handler: () => root.confirmRequested("discard")
                })
                return list
            }
            onDismissRequested: root.popover.dismiss()
        }
    }

    Component {
        id: micNoticePanel
        Column {
            spacing: 8
            padding: 12
            Text {
                width: 256
                text: qsTr("麦克风状态提醒")
                font.family: theme.fontFamily
                font.pixelSize: 12
                font.weight: Font.DemiBold
                color: theme.ink
            }
            Text {
                width: 256
                text: recorder.microphoneNotice
                wrapMode: Text.Wrap
                font.family: theme.fontFamily
                font.pixelSize: 11
                color: theme.muted
            }
            RecorderPillButton {
                width: 256
                kind: "soft"
                text: qsTr("知道了")
                onClicked: {
                    recorder.clearMicrophoneNotice()
                    root.popover.dismiss()
                }
            }
        }
    }
}
