import QtQuick
import QtQuick.Effects
import QtQuick.Window
import DogSC

// A finished take stays outside the editor until the user chooses its next
// step: its first frame, what it is called, Save and Edit. Closing never
// discards silently; it turns the card into "keep this recording?".
Window {
    id: root
    property Window island
    readonly property bool active: recorder.phase === "recordingComplete"
    readonly property bool resolving: recorder.resolvingCompleted
    property bool deciding: false
    property rect area: Qt.rect(0, 0, 1280, 720)
    readonly property real cardWidth: Math.min(336, area.width - 40)
    readonly property real previewHeight: Math.min((cardWidth - 16) * 9 / 16, Math.max(48, area.height - 350))
    readonly property Item page: deciding ? decision : result
    // The card grows and shrinks upwards from a fixed bottom edge.
    property real bottomEdge: 0
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.NoDropShadowWindowHint
    color: "transparent"
    title: qsTr("录制完成")
    width: cardWidth
    height: Math.ceil(page.implicitHeight)
    visible: false

    onActiveChanged: {
        if (!active) { deciding = false; hide(); return }
        const anchor = island ? Qt.point(island.x + island.width / 2, island.y + island.height / 2)
                              : recorderWindows.cursorPosition()
        area = recorderWindows.availableGeometryAt(anchor)
        deciding = false
        x = area.x + area.width - 28 - cardWidth
        bottomEdge = area.y + area.height - 28
        y = bottomEdge - height
        surface.x = theme.reducesMotion ? 0 : cardWidth + 28
        surface.opacity = theme.reducesMotion ? 0 : 1
        show()
        arrived = false
        entrance.restart()
    }
    onHeightChanged: if (visible) y = bottomEdge - height
    onYChanged: if (visible) bottomEdge = y + height
    property bool arrived: false

    function requestClose() {
        if (resolving) return
        if (deciding) { deciding = false; return }
        deciding = true
        requestActivate()
    }

    ParallelAnimation {
        id: entrance
        // Clicks wait until the card has settled where it is drawn.
        NumberAnimation {
            target: surface; property: theme.reducesMotion ? "opacity" : "x"
            to: theme.reducesMotion ? 1 : 0
            duration: theme.reducesMotion ? 140 : 380
            easing.type: Easing.BezierSpline
            easing.bezierCurve: [0.22, 0.72, 0.18, 1, 1, 1]
        }
        onFinished: root.arrived = true
    }

    Item {
        id: surface
        width: root.width
        height: root.height
        enabled: root.arrived && !root.resolving
        RecorderSurface {
            anchors.fill: parent
            radius: 28
        }
        MouseArea {
            anchors.fill: parent
            onPressed: root.startSystemMove()
        }

        // The take itself.
        Column {
            id: result
            width: parent.width
            padding: 8
            opacity: root.deciding ? 0 : 1
            visible: opacity > 0
            Behavior on opacity { enabled: !theme.reducesMotion; NumberAnimation { duration: 180 } }
            Item {
                width: root.cardWidth - 16
                height: root.previewHeight
                Rectangle {
                    id: previewMask
                    anchors.fill: parent
                    radius: 20
                    color: Qt.alpha(theme.chrome, 0.1)
                    layer.enabled: true
                }
                Image {
                    id: still
                    anchors.fill: parent
                    source: recorder.completedPreview
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    visible: false
                }
                MultiEffect {
                    anchors.fill: parent
                    source: still
                    maskEnabled: true
                    maskSource: previewMask
                    opacity: still.status === Image.Ready ? 1 : 0
                    scale: still.status === Image.Ready || theme.reducesMotion ? 1 : 1.04
                    Behavior on opacity { enabled: !theme.reducesMotion; NumberAnimation { duration: 300 } }
                    Behavior on scale { enabled: !theme.reducesMotion; NumberAnimation { duration: 300; easing.type: Easing.OutCubic } }
                }
                BusyIndicatorDots {
                    anchors.centerIn: parent
                    visible: recorder.completedPreviewLoading
                    color: theme.muted
                }
                RecorderGlyph {
                    anchors.centerIn: parent
                    width: 20; height: 20
                    visible: !recorder.completedPreviewLoading && !recorder.completedPreview
                    kind: "video"
                    color: theme.faint
                    Accessible.name: qsTr("预览暂不可用")
                }
                Rectangle {
                    x: 10
                    y: 10
                    visible: recorder.takeReviewHasCamera
                    width: dualBadgeText.implicitWidth + 14
                    height: dualBadgeText.implicitHeight + 6
                    radius: height / 2
                    color: theme.mediaOverlay
                    Text {
                        id: dualBadgeText
                        anchors.centerIn: parent
                        text: qsTr("含摄像头双轨")
                        font.family: theme.fontFamily
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                        color: theme.mediaInk
                    }
                }
                Rectangle {
                    objectName: "recording.completion.reviewBar"
                    x: 10
                    y: parent.height - height - 10
                    width: parent.width - 20
                    height: 28
                    radius: 14
                    color: theme.mediaOverlay
                    Row {
                        anchors.fill: parent
                        anchors.leftMargin: 6
                        anchors.rightMargin: 10
                        spacing: 8
                        Rectangle {
                            objectName: "recording.completion.playToggle"
                            width: 20; height: 20; radius: 10
                            anchors.verticalCenter: parent.verticalCenter
                            color: Qt.alpha(theme.mediaInk, playToggleArea.containsMouse ? 0.24 : 0.14)
                            Text {
                                anchors.centerIn: parent
                                text: recorder.takeReviewPlaying ? "❚❚" : "▶"
                                font.pixelSize: 9
                                color: theme.mediaInk
                            }
                            MouseArea {
                                id: playToggleArea
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: recorder.toggleTakeReviewPlayback()
                            }
                        }
                        Item {
                            width: Math.max(40, parent.width - 20 - metadata.implicitWidth - 32)
                            height: 16
                            anchors.verticalCenter: parent.verticalCenter
                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width
                                height: 3
                                radius: 1.5
                                color: Qt.alpha(theme.mediaInk, 0.26)
                                Rectangle {
                                    height: parent.height
                                    radius: 1.5
                                    width: recorder.takeReviewDuration > 0
                                           ? Math.max(0, Math.min(parent.width, parent.width * (recorder.takeReviewPosition / recorder.takeReviewDuration)))
                                           : 0
                                    color: theme.mediaInk
                                }
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: function(mouse) {
                                    if (recorder.takeReviewDuration > 0 && width > 0)
                                        recorder.seekTakeReview(recorder.takeReviewDuration * Math.max(0, Math.min(1, mouse.x / width)))
                                }
                            }
                        }
                        Text {
                            id: metadata
                            anchors.verticalCenter: parent.verticalCenter
                            text: recorder.completedMetadata
                            font.family: theme.fontFamily
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            font.features: { "tnum": 1 }
                            color: theme.mediaInk
                        }
                    }
                }
                Rectangle {
                    objectName: "recording.completion.close"
                    x: parent.width - width - 10; y: 10
                    width: 26; height: 26; radius: 13
                    color: theme.mediaOverlay
                    opacity: root.resolving ? 0.4 : closeArea.pressed ? 0.8 : 1
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr("关闭录制结果")
                    RecorderGlyph {
                        anchors.centerIn: parent
                        width: 10; height: 10
                        kind: "close"
                        color: theme.mediaInk
                    }
                    MouseArea {
                        id: closeArea
                        anchors.fill: parent
                        onClicked: root.requestClose()
                    }
                }
            }
            Row {
                leftPadding: 10
                rightPadding: 10
                topPadding: 14
                spacing: 8
                RecorderGlyph {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 14; height: 14
                    kind: "check"
                    color: theme.mint
                    scale: root.arrived || theme.reducesMotion ? 1 : 0.3
                    opacity: root.arrived ? 1 : 0
                    Behavior on scale { enabled: !theme.reducesMotion; SpringAnimation { spring: 4; damping: 0.3 } }
                    Behavior on opacity { NumberAnimation { duration: 200 } }
                    Accessible.name: qsTr("录制完成")
                }
                Item {
                    id: titleBox
                    width: root.cardWidth - 16 - 20 - 22
                    height: 24
                    anchors.verticalCenter: parent.verticalCenter
                    property bool editing: false

                    function commitRename() {
                        if (!editing) return
                        editing = false
                        const next = titleEdit.text.trim()
                        if (next.length > 0 && next !== recorder.completedTitle)
                            recorder.renameCompletedRecording(next)
                    }

                    Text {
                        visible: !titleBox.editing
                        anchors.fill: parent
                        verticalAlignment: Text.AlignVCenter
                        text: recorder.completedTitle
                        elide: Text.ElideMiddle
                        font.family: theme.fontFamily
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                        color: titleHoverMa.containsMouse ? theme.platinumAccent : theme.ink
                        MouseArea {
                            id: titleHoverMa
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.IBeamCursor
                            onClicked: {
                                titleEdit.text = recorder.completedTitle
                                titleBox.editing = true
                                root.requestActivate()
                                titleEdit.forceActiveFocus()
                                titleEdit.selectAll()
                            }
                        }
                    }

                    Rectangle {
                        visible: titleBox.editing
                        anchors.fill: parent
                        radius: 6
                        color: Qt.alpha(theme.chrome, 0.10)
                        border.width: 1
                        border.color: theme.platinumAccent
                        TextInput {
                            id: titleEdit
                            anchors.fill: parent
                            anchors.leftMargin: 6
                            anchors.rightMargin: 6
                            verticalAlignment: Text.AlignVCenter
                            font.family: theme.fontFamily
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            color: theme.ink
                            selectionColor: Qt.alpha(theme.platinumAccent, 0.35)
                            selectByMouse: true
                            clip: true
                            onAccepted: titleBox.commitRename()
                            onActiveFocusChanged: if (!activeFocus && titleBox.editing) titleBox.commitRename()
                            Keys.onEscapePressed: {
                                titleBox.editing = false
                            }
                        }
                    }
                }
            }
            Item {
                visible: recorder.errorMessage.length > 0
                width: root.cardWidth - 16
                height: visible ? 64 : 0
                Flickable {
                    x: 10; y: 8
                    width: parent.width - 20
                    height: 56
                    contentHeight: errorText.implicitHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    TextEdit {
                        id: errorText
                        width: parent.width
                        text: recorder.errorMessage
                        readOnly: true
                        selectByMouse: true
                        wrapMode: Text.Wrap
                        font.family: theme.fontFamily
                        font.pixelSize: 12
                        color: theme.muted
                    }
                }
            }
            Item { width: 1; height: 14 }
            Column {
                spacing: 8
                Row {
                    spacing: 8
                    RecorderPillButton {
                        objectName: "recording.completion.save"
                        width: (root.cardWidth - 16 - 8) / 2
                        kind: "soft"
                        text: root.resolving ? recorder.transitionTitle : "保存项目"
                        onClicked: recorder.saveCompletedRecording()
                    }
                    RecorderPillButton {
                        objectName: "recording.completion.edit"
                        width: (root.cardWidth - 16 - 8) / 2
                        kind: "primary"
                        text: "进入编辑 →"
                        onClicked: recorder.editCompletedRecording()
                    }
                }
                RecorderPillButton {
                    objectName: "recording.completion.directExport"
                    visible: recorder.canDirectExportRaw
                    width: root.cardWidth - 16
                    kind: "soft"
                    text: root.resolving ? recorder.transitionTitle : "直出 MP4"
                    onClicked: recorder.directExportCompletedRecording()
                }
                RecorderPillButton {
                    objectName: "recording.completion.preserveReturn"
                    width: root.cardWidth - 16
                    kind: "soft"
                    text: qsTr("保留并返回设置")
                    onClicked: recorder.returnToSetupPreservingTake()
                }
            }
        }

        // Keep this recording? Shown in the same card, never as a second window.
        Item {
            id: decision
            objectName: "recording.completion.decision"
            width: parent.width
            implicitHeight: decisionInfo.implicitHeight + 20 + 18 + 40 + 16
            opacity: root.deciding ? 1 : 0
            visible: opacity > 0
            Behavior on opacity { enabled: !theme.reducesMotion; NumberAnimation { duration: 180 } }
            Column {
                id: decisionInfo
                x: 20; y: 20
                width: parent.width - 40
                Row {
                    spacing: 12
                    SettingsCircleButton {
                        width: 26; height: 26
                        icon: "arrowLeft"
                        iconColor: theme.ink
                        toolTip: qsTr("返回录制结果")
                        onClicked: root.deciding = false
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("保留这次录制吗？")
                        font.family: theme.fontFamily
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                        color: theme.ink
                    }
                }
                Item { width: 1; height: 8 }
                Text {
                    width: parent.width
                    text: qsTr("保存项目以便稍后编辑，或将这次录制移到回收站。")
                    wrapMode: Text.Wrap
                    font.family: theme.fontFamily
                    font.pixelSize: 12
                    color: theme.muted
                }
                Text {
                    width: parent.width
                    topPadding: 10
                    text: recorder.completedTitle
                    elide: Text.ElideMiddle
                    font.family: theme.fontFamily
                    font.pixelSize: 12
                    font.weight: Font.Medium
                    color: theme.muted
                }
            }
            Row {
                x: 16
                y: decisionInfo.y + decisionInfo.implicitHeight + 18
                spacing: 8
                Repeater {
                    model: [{ id: "cancel", title: "取消", role: "cancel" },
                            { id: "delete", title: "移到回收站", role: "destructive" },
                            { id: "save", title: "保存项目", role: "primary" }]
                    Rectangle {
                        id: choice
                        required property var modelData
                        objectName: "recording.completion.decision." + modelData.id
                        width: (root.cardWidth - 32 - 16) / 3
                        height: 40
                        radius: 20
                        color: modelData.role === "primary" ? theme.primaryFill
                             : modelData.role === "destructive" ? Qt.alpha(theme.destructiveInk, 0.12)
                             : Qt.alpha(theme.chrome, 0.07)
                        Accessible.role: Accessible.Button
                        Accessible.name: qsTr(modelData.title)
                        Rectangle {
                            anchors.fill: parent
                            radius: 20
                            color: Qt.alpha(theme.chrome, choiceArea.containsMouse || choiceArea.pressed ? 0.07 : 0)
                        }
                        Text {
                            anchors.centerIn: parent
                            width: parent.width - 16
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
                            text: root.resolving && choice.modelData.role !== "cancel" ? recorder.transitionTitle
                                                                                         : qsTr(choice.modelData.title)
                            font.family: theme.fontFamily
                            font.pointSize: 9.75
                            font.weight: Font.DemiBold
                            color: choice.modelData.role === "primary" ? theme.onPrimary
                                 : choice.modelData.role === "destructive" ? theme.destructiveInk : theme.ink
                        }
                        MouseArea {
                            id: choiceArea
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: root.choose(choice.modelData.id)
                        }
                    }
                }
            }
        }
    }

    function choose(id) {
        if (resolving) return
        if (id === "save") recorder.saveCompletedRecording()
        else if (id === "delete") recorder.discardCompletedRecording()
        else deciding = false
    }

    Shortcut { enabled: root.active; sequences: [StandardKey.Cancel]; onActivated: root.requestClose() }
    Shortcut { enabled: root.active; sequence: "Ctrl+W"; onActivated: root.requestClose() }
    Shortcut {
        enabled: root.active && !root.resolving
        sequences: ["Return", "Enter"]
        onActivated: root.deciding ? root.choose("save") : recorder.editCompletedRecording()
    }
}
