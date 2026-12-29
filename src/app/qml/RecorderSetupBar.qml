import QtQuick
import DogSC

// The idle island. One wheel chooses what to record, three glyphs say which
// inputs are live, and the red button goes and frames it. Everything else
// lives behind the ellipsis.
Item {
    id: root
    property Window window
    property RecorderPopover popover
    property bool rollsForward: true
    readonly property string mode: recorder.mode
    readonly property var configuration: recorder.configuration
    implicitWidth: row.implicitWidth + 16
    implicitHeight: 56

    function label(mode) {
        return mode === "window" ? "窗口" : mode === "area" ? "区域" : "显示器"
    }
    function glyph(mode) {
        return mode === "window" ? "modeWindow" : mode === "area" ? "modeArea" : "modeDisplay"
    }
    function roll(step) {
        if (step === 0) return
        rollsForward = step > 0
        popover.dismiss()
        recorder.rollMode(step)
    }
    function anchorOf(item) {
        const p = item.mapToGlobal(0, 0)
        return Qt.rect(p.x, p.y, item.width, item.height)
    }
    function openPopover(id, item, width, component) {
        popover.toggle(id, anchorOf(item), width, component)
    }

    Row {
        id: row
        anchors.left: parent.left
        anchors.leftMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        spacing: 0

        // One mode at a time: scroll, the arrow keys or a click roll on.
        Item {
            id: wheel
            width: wheelContent.implicitWidth + 25
            height: 40
            anchors.verticalCenter: parent.verticalCenter
            activeFocusOnTab: true
            Accessible.role: Accessible.SpinBox
            Accessible.name: qsTr("开始录制")
            Accessible.description: qsTr(root.label(root.mode))
            Accessible.onIncreaseAction: root.roll(1)
            Accessible.onDecreaseAction: root.roll(-1)
            Keys.onDownPressed: root.roll(1)
            Keys.onRightPressed: root.roll(1)
            Keys.onUpPressed: root.roll(-1)
            Keys.onLeftPressed: root.roll(-1)
            Behavior on width { enabled: !theme.reducesMotion; NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
            Rectangle {
                anchors.fill: parent
                radius: height / 2
                color: Qt.alpha(theme.chrome, wheelArea.containsMouse ? 0.11 : 0.08)
            }
            Item {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 11
                clip: true
                Row {
                    id: wheelContent
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 8
                    Row {
                        id: modeLabel
                        spacing: 8
                        anchors.verticalCenter: parent.verticalCenter
                        RecorderGlyph {
                            width: 18
                            height: 18
                            anchors.verticalCenter: parent.verticalCenter
                            kind: root.glyph(root.mode)
                            color: theme.ink
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr(root.label(root.mode))
                            font.family: theme.fontFamily
                            font.pointSize: 9.75
                            font.weight: Font.DemiBold
                            color: theme.ink
                        }
                        // The new name rolls in from the side it travels.
                        Connections {
                            target: root
                            function onModeChanged() {
                                if (theme.reducesMotion) return
                                rollIn.from = root.rollsForward ? 14 : -14
                                rollIn.restart()
                            }
                        }
                        transform: Translate { id: shift }
                        NumberAnimation { id: rollIn; target: shift; property: "y"; to: 0; duration: 260; easing.type: Easing.OutCubic }
                    }
                    RecorderGlyph {
                        width: 9
                        height: 9
                        anchors.verticalCenter: parent.verticalCenter
                        kind: "chevronUpDown"
                        color: theme.faint
                    }
                }
            }
            FocusRing { anchors.fill: parent; shown: wheel.activeFocus }
            MouseArea {
                id: wheelArea
                property real travel: 0
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: mouse => {
                    wheel.forceActiveFocus()
                    // Phase 13: top/up arrow selects previous mode; bottom/down arrow, icon, or name selects next mode.
                    if (mouse.x >= wheel.width - 26 && mouse.y < wheel.height / 2)
                        root.roll(-1)
                    else
                        root.roll(1)
                }
                // A mouse wheel reports notches; a precision pad many small steps.
                onWheel: wheel => {
                    travel += wheel.pixelDelta.y !== 0 ? wheel.pixelDelta.y : wheel.angleDelta.y / 120 * 14
                    while (travel >= 26) { travel -= 26; root.roll(-1) }
                    while (travel <= -26) { travel += 26; root.roll(1) }
                }
            }
            ToolTipText { hovered: wheelArea.containsMouse; text: qsTr(root.label(root.mode)) }
        }

        Row {
            leftPadding: 6
            anchors.verticalCenter: parent.verticalCenter
            RecorderIconButton {
                id: microphoneButton
                objectName: "recorder.microphone"
                title: "麦克风"
                RecorderLevelRing { anchors.centerIn: parent; enabled: root.configuration.recordsMicrophone }
                RecorderGlyph {
                    anchors.centerIn: parent
                    width: 16; height: 16
                    kind: root.configuration.recordsMicrophone ? "microphone" : "microphoneOff"
                    color: root.configuration.recordsMicrophone ? theme.ink : theme.faint
                }
                onClicked: root.openPopover("microphone", microphoneButton, 290, microphonePanel)
            }
            RecorderIconButton {
                id: cameraButton
                objectName: "recorder.camera"
                title: "摄像头"
                glyph: root.configuration.recordsCamera ? "video" : "videoOff"
                glyphColor: root.configuration.recordsCamera ? theme.ink : theme.faint
                onClicked: root.openPopover("camera", cameraButton, 290, cameraPanel)
            }
            RecorderIconButton {
                id: audioButton
                objectName: "recorder.system-audio"
                title: "系统声音"
                glyph: root.configuration.recordsSystemAudio ? "speaker" : "speakerOff"
                glyphColor: root.configuration.recordsSystemAudio ? theme.ink : theme.faint
                onClicked: root.openPopover("system-audio", audioButton, 290, audioPanel)
            }
        }
        RecorderIconButton {
            id: editorButton
            objectName: "recorder.editor"
            anchors.verticalCenter: parent.verticalCenter
            title: "打开编辑器"
            glyph: "wand"
            glyphColor: theme.muted
            glyphSize: 15
            onClicked: { root.popover.dismiss(); appShell.runTrayCommand("openEditor") }
        }
        RecorderIconButton {
            id: saveButton
                objectName: "recorder.destination"
            anchors.verticalCenter: parent.verticalCenter
            title: "保存与录制配置"
            glyph: "ellipsis"
            glyphColor: theme.muted
            glyphSize: 15
            onClicked: root.openPopover("destination", saveButton, 300, savePanel)
        }
        Item {
            width: 48
            height: 44
            anchors.verticalCenter: parent.verticalCenter
            RecorderIconButton {
                id: recordButton
                objectName: "recorder.record"
                x: 4
                title: recorder.countingDown ? "点击取消倒计时" : "开始录制"
                highlightOpacity: 0
                Rectangle { anchors.centerIn: parent; width: 36; height: 36; radius: 18; color: theme.recording }
                Rectangle {
                    visible: !recorder.countingDown
                    anchors.centerIn: parent; width: 12; height: 12; radius: 6; color: "white"
                }
                Text {
                    visible: recorder.countingDown
                    anchors.centerIn: parent
                    text: String(recorder.countdownSeconds)
                    color: "white"
                    font.family: theme.fontFamily
                    font.pointSize: 13
                    font.weight: Font.Bold
                }
                onClicked: {
                    root.popover.dismiss()
                    if (recorder.countingDown)
                        recorder.cancelCountdown()
                    else
                        recorder.selectCaptureSource(root.mode)
                }
            }
        }
        RecorderDragGrip { window: root.window; anchors.verticalCenter: parent.verticalCenter }
    }

    Component { id: microphonePanel; RecorderInputPopover { kind: "microphone"; onDismissRequested: root.popover.dismiss() } }
    Component { id: cameraPanel; RecorderInputPopover { kind: "camera"; onDismissRequested: root.popover.dismiss() } }
    Component { id: audioPanel; RecorderInputPopover { kind: "systemAudio"; onDismissRequested: root.popover.dismiss() } }
    Component { id: savePanel; RecorderSavePopover { onDismissRequested: root.popover.dismiss() } }
}
