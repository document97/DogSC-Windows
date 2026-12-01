import QtQuick
import QtQuick.Controls.Basic
import DogSC

// StudioPrompter.swift: centered active-line teleprompter overlay inside Camera
// Studio, with draggable card placement, auto-scroll pacing, wheel/key stepping,
// and an in-place manuscript editor synced with RecorderMemoStore.
Item {
    id: root
    readonly property var prompter: studioPrompter
    readonly property bool shown: prompter && prompter.open
    readonly property real cardWidth: Math.min(Math.max(width * 0.54, 290), 560, Math.max(1, width - 16))
    readonly property real resolvedFont: Math.min(
        recorderMemo.fontSize + 2,
        Math.max(12, Math.floor((height - 76) / (Math.max(prompter ? prompter.lineCount : 3, 1) * 1.34)))
    )
    readonly property real lineHeight: Math.ceil(resolvedFont * 1.36)
    readonly property string noticeText: (prompter && prompter.voiceStatusText.length > 0)
                                         ? prompter.voiceStatusText
                                         : ((prompter && prompter.warnsOffScript && prompter.offScript)
                                            ? qsTr("未对上稿，可从附近一句接着读") : "")
    readonly property real cardHeight: 30 + (prompter ? prompter.lineCount : 3) * lineHeight + 12
                                       + (noticeText.length > 0 ? 19 : 0)
    readonly property real travelX: Math.max(0, width - cardWidth - 16)
    readonly property real travelY: Math.max(0, height - cardHeight - 16)

    property real dragDx: 0
    property real dragDy: 0
    property bool cardHovered: false

    visible: shown
    onCardWidthChanged: syncLayout()
    onResolvedFontChanged: syncLayout()
    onShownChanged: if (shown) syncLayout()
    Component.onCompleted: syncLayout()

    function syncLayout() {
        if (prompter && shown && !prompter.editing && cardWidth > 40)
            prompter.updateLayout(Math.floor(cardWidth - 36), resolvedFont)
    }

    // Floating reading card (non-editing mode).
    Rectangle {
        id: card
        objectName: "cameraStudio.prompter.card"
        visible: root.shown && prompter && !prompter.editing
        x: Math.round(8 + Math.min(Math.max(prompter.horizontal * root.travelX + root.dragDx, 0), root.travelX))
        y: Math.round(8 + Math.min(Math.max(prompter.vertical * root.travelY + root.dragDy, 0), root.travelY))
        width: root.cardWidth
        height: root.cardHeight
        radius: 12
        color: Qt.rgba(0, 0, 0, Math.min(0.92, recorderMemo.opacity * 0.82))
        border.width: 1
        border.color: Qt.rgba(1, 1, 1, 0.16)

        HoverHandler {
            onHoveredChanged: root.cardHovered = hovered
        }

        // Drag card anywhere & scroll wheel to step lines.
        MouseArea {
            id: dragArea
            anchors.fill: parent
            property real pressX: 0
            property real pressY: 0
            property bool dragging: false
            onPressed: mouse => {
                pressX = mouse.x
                pressY = mouse.y
                dragging = false
            }
            onPositionChanged: mouse => {
                if (!(mouse.buttons & Qt.LeftButton)) return
                const dx = mouse.x - pressX
                const dy = mouse.y - pressY
                if (!dragging && Math.hypot(dx, dy) >= 4)
                    dragging = true
                if (dragging) {
                    root.dragDx = dx
                    root.dragDy = dy
                }
            }
            onReleased: {
                if (dragging) {
                    if (root.travelX > 0)
                        prompter.horizontal = Math.min(Math.max(prompter.horizontal + root.dragDx / root.travelX, 0), 1)
                    if (root.travelY > 0)
                        prompter.vertical = Math.min(Math.max(prompter.vertical + root.dragDy / root.travelY, 0), 1)
                }
                root.dragDx = 0
                root.dragDy = 0
                dragging = false
            }
            onWheel: wheel => {
                if (wheel.angleDelta.y > 0) prompter.stepPrevious()
                else if (wheel.angleDelta.y < 0) prompter.stepNext()
            }
        }

        Column {
            anchors.fill: parent
            anchors.leftMargin: 18
            anchors.rightMargin: 18
            anchors.bottomMargin: 10
            spacing: 0

            // Header handle + controls
            Item {
                width: parent.width
                height: 30
                Rectangle {
                    anchors.centerIn: parent
                    width: 26; height: 3; radius: 1.5
                    color: Qt.rgba(1, 1, 1, 0.36)
                }
                Row {
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 2
                    opacity: root.cardHovered || prompter.autoScrollRunning ? 1.0 : 0.55
                    Behavior on opacity { enabled: !theme.reducesMotion; NumberAnimation { duration: 140 } }
                    PrompterIconBtn {
                        icon: "chevronUp"
                        tip: qsTr("上一行")
                        enabledBtn: prompter.canStepPrevious
                        onTriggered: prompter.stepPrevious()
                    }
                    PrompterIconBtn {
                        icon: "chevronDown"
                        tip: qsTr("下一行")
                        enabledBtn: prompter.canStepNext
                        onTriggered: prompter.stepNext()
                    }
                    PrompterIconBtn {
                        icon: prompter.autoScrollRunning ? "pause" : "play"
                        tip: prompter.autoScrollRunning ? qsTr("暂停滚屏") : qsTr("自动滚屏")
                        enabledBtn: prompter.totalLines > 1
                        activeAccent: prompter.autoScrollRunning
                        onTriggered: prompter.toggleAutoScrollRunning()
                    }
                    PrompterIconBtn {
                        icon: "microphone"
                        tip: prompter.voiceFollowActive
                             ? qsTr("语音跟随中（点击关闭）")
                             : (prompter.voiceFollowEnabled ? qsTr("关闭语音跟随") : qsTr("开启实时语音跟随"))
                        enabledBtn: true
                        activeAccent: prompter.voiceFollowEnabled
                        onTriggered: prompter.voiceFollowEnabled = !prompter.voiceFollowEnabled
                    }
                }
                Row {
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4
                    Text {
                        visible: prompter.totalLines > 0 && root.cardHovered
                        anchors.verticalCenter: parent.verticalCenter
                        text: (prompter.currentIndex + 1) + "/" + prompter.totalLines
                        font.family: theme.fontFamily
                        font.pixelSize: 10
                        font.features: { "tnum": 1 }
                        color: Qt.rgba(1, 1, 1, 0.55)
                    }
                    PrompterIconBtn {
                        icon: "pencil"
                        tip: qsTr("编辑稿件")
                        enabledBtn: true
                        onTriggered: prompter.editing = true
                    }
                }
            }

            // Cue lines (centered active line)
            Item {
                width: parent.width
                height: prompter.lineCount * root.lineHeight
                clip: true

                Item {
                    visible: prompter.totalLines === 0
                    anchors.fill: parent
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("写下或粘贴要讲的内容…")
                        font.family: theme.fontFamily
                        font.pixelSize: root.resolvedFont
                        color: Qt.rgba(1, 1, 1, 0.72)
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: prompter.editing = true
                    }
                }

                Column {
                    visible: prompter.totalLines > 0
                    width: parent.width
                    spacing: 0
                    Repeater {
                        model: prompter.visibleLines
                        delegate: Item {
                            required property var modelData
                            width: parent.width
                            height: root.lineHeight
                            Text {
                                visible: !modelData.isEmpty
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                text: modelData.text
                                font.family: theme.fontFamily
                                font.pixelSize: root.resolvedFont
                                font.weight: modelData.isCurrent ? Font.DemiBold : Font.Normal
                                color: Qt.rgba(1, 1, 1, modelData.isCurrent ? 1.0 : 0.58)
                                elide: Text.ElideRight
                                Behavior on color { enabled: !theme.reducesMotion; ColorAnimation { duration: 150 } }
                            }
                        }
                    }
                }
            }

            Text {
                visible: root.noticeText.length > 0
                width: parent.width
                height: 19
                verticalAlignment: Text.AlignVCenter
                text: root.noticeText
                font.family: theme.fontFamily
                font.pixelSize: 11
                color: Qt.rgba(1, 1, 1, 0.8)
                elide: Text.ElideRight
            }
        }
    }

    // In-place manuscript editor overlay.
    Rectangle {
        id: editorBackdrop
        visible: root.shown && prompter && prompter.editing
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, 0.24)
        MouseArea { anchors.fill: parent }

        Rectangle {
            objectName: "cameraStudio.prompter.editor"
            anchors.centerIn: parent
            width: Math.min(640, Math.max(420, root.width * 0.76), Math.max(240, root.width - 24))
            height: Math.min(460, Math.max(260, root.height * 0.84), Math.max(200, root.height - 20))
            radius: 16
            color: theme.base
            border.width: 1
            border.color: Qt.alpha(theme.chrome, 0.16)

            Column {
                anchors.fill: parent
                anchors.leftMargin: 18
                anchors.rightMargin: 18
                anchors.topMargin: 14
                anchors.bottomMargin: 12
                spacing: 0

                Item {
                    width: parent.width
                    height: 30
                    Text {
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("编辑稿件")
                        font.family: theme.fontFamily
                        font.pointSize: 12
                        font.weight: Font.DemiBold
                        color: theme.ink
                    }
                    Row {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 6
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("语音跟随")
                            font.family: theme.fontFamily
                            font.pointSize: 8.5
                            color: theme.muted
                        }
                        SettingsToggle {
                            anchors.verticalCenter: parent.verticalCenter
                            compact: true
                            checked: prompter.voiceFollowEnabled
                            accessibleName: "提词器语音跟随"
                            onToggled: v => prompter.voiceFollowEnabled = v
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("自动滚屏")
                            font.family: theme.fontFamily
                            font.pointSize: 8.5
                            color: theme.muted
                        }
                        SettingsToggle {
                            anchors.verticalCenter: parent.verticalCenter
                            compact: true
                            checked: prompter.autoScrollEnabled
                            accessibleName: "录制时自动滚屏"
                            onToggled: v => prompter.autoScrollEnabled = v
                        }
                        Rectangle {
                            visible: prompter.autoScrollEnabled
                            height: 24; width: speedRow.implicitWidth + 10; radius: 12
                            anchors.verticalCenter: parent.verticalCenter
                            color: Qt.alpha(theme.chrome, 0.08)
                            Row {
                                id: speedRow
                                anchors.centerIn: parent
                                spacing: 4
                                Text {
                                    text: "−"; color: theme.ink; font.pointSize: 9; font.weight: Font.Bold
                                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: prompter.speedCharsPerSec = Math.max(2.0, prompter.speedCharsPerSec - 0.5) }
                                }
                                Text {
                                    text: prompter.speedCharsPerSec.toFixed(1) + qsTr(" 字/秒")
                                    font.family: theme.fontFamily; font.pointSize: 8; color: theme.muted
                                    font.features: { "tnum": 1 }
                                }
                                Text {
                                    text: "+"; color: theme.ink; font.pointSize: 9; font.weight: Font.Bold
                                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: prompter.speedCharsPerSec = Math.min(12.0, prompter.speedCharsPerSec + 0.5) }
                                }
                            }
                        }
                    }
                }

                Rectangle { width: parent.width; height: 1; color: Qt.alpha(theme.chrome, 0.12) }

                Flickable {
                    id: editorFlick
                    width: parent.width
                    height: Math.max(80, parent.height - 30 - 1 - 1 - 44)
                    contentWidth: width
                    contentHeight: Math.max(height, scriptArea.implicitHeight + 16)
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                    TextArea {
                        id: scriptArea
                        width: editorFlick.width
                        height: Math.max(editorFlick.height, implicitHeight)
                        text: recorderMemo.text
                        placeholderText: qsTr("写下或粘贴要讲的内容…")
                        placeholderTextColor: theme.muted
                        color: theme.ink
                        wrapMode: TextArea.Wrap
                        selectByMouse: true
                        font.family: theme.fontFamily
                        font.pixelSize: 16
                        topPadding: 12
                        bottomPadding: 12
                        leftPadding: 4
                        rightPadding: 4
                        background: null
                        onTextChanged: if (text !== recorderMemo.text) recorderMemo.text = text
                        Keys.onPressed: event => {
                            if ((event.modifiers & Qt.ControlModifier) && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)) {
                                prompter.editing = false
                                event.accepted = true
                            }
                        }
                    }
                }

                Rectangle { width: parent.width; height: 1; color: Qt.alpha(theme.chrome, 0.12) }

                Item {
                    width: parent.width
                    height: 44
                    Row {
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 8
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("显示行数")
                            font.family: theme.fontFamily
                            font.pointSize: 8.5
                            font.weight: Font.Medium
                            color: theme.muted
                        }
                        Rectangle {
                            width: 96; height: 26; radius: 8
                            anchors.verticalCenter: parent.verticalCenter
                            color: Qt.alpha(theme.chrome, 0.08)
                            Row {
                                anchors.fill: parent
                                anchors.margins: 2
                                Repeater {
                                    model: [1, 2, 3]
                                    Rectangle {
                                        required property int modelData
                                        readonly property bool active: prompter.lineCount === modelData
                                        width: (parent.width) / 3
                                        height: parent.height
                                        radius: 6
                                        color: active ? theme.selection : "transparent"
                                        Text {
                                            anchors.centerIn: parent
                                            text: String(modelData)
                                            font.family: theme.fontFamily
                                            font.pointSize: 8.5
                                            font.weight: Font.Medium
                                            color: parent.active ? theme.ink : theme.muted
                                        }
                                        MouseArea {
                                            anchors.fill: parent
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: prompter.lineCount = modelData
                                        }
                                    }
                                }
                            }
                        }
                    }

                    Row {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 8
                        Rectangle {
                            height: 28; width: fromCursorTxt.implicitWidth + 20; radius: 8
                            color: Qt.alpha(theme.chrome, fromCursorMa.containsMouse && recorderMemo.text.length > 0 ? 0.12 : 0.06)
                            opacity: recorderMemo.text.length > 0 ? 1.0 : 0.45
                            Text {
                                id: fromCursorTxt
                                anchors.centerIn: parent
                                text: qsTr("从光标处读")
                                font.family: theme.fontFamily; font.pointSize: 8.75; color: theme.ink
                            }
                            MouseArea {
                                id: fromCursorMa
                                anchors.fill: parent
                                hoverEnabled: true
                                enabled: recorderMemo.text.length > 0
                                cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                onClicked: prompter.seekToOffset(scriptArea.cursorPosition)
                            }
                        }
                        Rectangle {
                            height: 28; width: doneTxt.implicitWidth + 24; radius: 8
                            color: theme.primaryFill
                            Text {
                                id: doneTxt
                                anchors.centerIn: parent
                                text: qsTr("完成")
                                font.family: theme.fontFamily; font.pointSize: 8.75; font.weight: Font.DemiBold
                                color: theme.onPrimary
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: prompter.editing = false
                            }
                        }
                    }
                }
            }
        }
    }

    component PrompterIconBtn: Item {
        id: btn
        property string icon
        property string tip
        property bool enabledBtn: true
        property bool activeAccent: false
        signal triggered()
        width: 24; height: 24
        opacity: enabledBtn ? 1.0 : 0.32
        Rectangle {
            anchors.fill: parent
            radius: 6
            color: btn.activeAccent ? Qt.rgba(0.2, 0.78, 0.55, 0.28)
                 : btnMa.containsMouse && btn.enabledBtn ? Qt.rgba(1, 1, 1, 0.14) : "transparent"
        }
        AppLineIcon {
            anchors.centerIn: parent
            width: 12; height: 12
            kind: btn.icon
            color: btn.activeAccent ? "#34D399" : "white"
        }
        MouseArea {
            id: btnMa
            anchors.fill: parent
            hoverEnabled: true
            enabled: btn.enabledBtn
            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: btn.triggered()
        }
        ToolTipText { hovered: btnMa.containsMouse && btn.enabledBtn; text: btn.tip }
    }
}
