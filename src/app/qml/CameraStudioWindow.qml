import QtQuick
import QtQuick.Window
import QtQuick.Controls.Basic
import DogSC

// CameraStudio.swift: dedicated camera-only recording studio with full-frame
// mirrored/beautified preview, centered-line teleprompter overlay, live mic
// meter, and camera settings popover.
Window {
    id: root
    objectName: "recorder.cameraStudio"
    readonly property string phase: recorder.phase
    readonly property var configuration: recorder.configuration
    readonly property bool ready: phase === "setup" && recorder.canStartRecording
    readonly property bool recording: phase === "recording"
    readonly property bool busy: phase === "preparing" || phase === "finishing"
    property bool settingsOpen: false
    property bool cameraMenuOpen: false
    property bool micMenuOpen: false
    property bool positioned: false

    title: qsTr("摄像头录制") + " — DogSC"
    width: 760
    height: 556
    minimumWidth: 420
    minimumHeight: 340
    color: theme.base
    flags: Qt.Window | Qt.WindowTitleHint | Qt.WindowSystemMenuHint | Qt.WindowCloseButtonHint
           | Qt.WindowMinimizeButtonHint | Qt.WindowMaximizeButtonHint
    visible: recorder.cameraStudioOpen && phase !== "recordingComplete"

    onVisibleChanged: {
        if (visible) {
            if (!positioned) {
                const area = recorderWindows.availableGeometryAt(recorderWindows.cursorPosition())
                if (area.width > 0 && area.height > 0) {
                    x = Math.round(area.x + (area.width - width) / 2)
                    y = Math.round(area.y + (area.height - height) / 2)
                }
                positioned = true
            }
            raise()
            requestActivate()
        } else {
            settingsOpen = false
            cameraMenuOpen = false
            micMenuOpen = false
        }
    }

    onPhaseChanged: {
        if (phase !== "setup") {
            settingsOpen = false
            cameraMenuOpen = false
            micMenuOpen = false
        }
    }

    onClosing: close => {
        if (recording) {
            close.accepted = false
            recorder.stopRecording()
        } else if (busy) {
            close.accepted = false
        } else {
            recorder.leaveCameraStudio()
        }
    }

    function dismissMenus() {
        settingsOpen = false
        cameraMenuOpen = false
        micMenuOpen = false
    }

    // Keyboard shortcuts inside Camera Studio
    Shortcut {
        enabled: root.visible && studioPrompter.open && !studioPrompter.editing
        sequence: "Up"
        onActivated: studioPrompter.stepPrevious()
    }
    Shortcut {
        enabled: root.visible && studioPrompter.open && !studioPrompter.editing
        sequence: "Down"
        onActivated: studioPrompter.stepNext()
    }
    Shortcut {
        enabled: root.visible && !studioPrompter.editing
        sequence: "Esc"
        onActivated: {
            if (root.settingsOpen || root.cameraMenuOpen || root.micMenuOpen)
                root.dismissMenus()
        }
    }

    Column {
        anchors.fill: parent
        spacing: 0

        // 1. Header (58 px)
        Item {
            width: parent.width
            height: 58

            Column {
                anchors.centerIn: parent
                spacing: 2
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("摄像头录制")
                    font.family: theme.fontFamily
                    font.pointSize: 11.5
                    font.weight: Font.DemiBold
                    color: theme.ink
                }
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    height: 22
                    width: camPickRow.implicitWidth + 16
                    radius: 6
                    color: (root.phase === "setup" && (camPickMa.containsMouse || root.cameraMenuOpen))
                           ? Qt.alpha(theme.chrome, 0.09) : "transparent"
                    opacity: root.phase === "setup" && recorder.cameras.length > 0 ? 1.0 : 0.55
                    Row {
                        id: camPickRow
                        anchors.centerIn: parent
                        spacing: 5
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: root.configuration.cameraName.length > 0
                                  ? root.configuration.cameraName : qsTr("选择摄像头")
                            font.family: theme.fontFamily
                            font.pointSize: 8.75
                            font.weight: Font.Medium
                            color: theme.muted
                            elide: Text.ElideMiddle
                            width: Math.min(implicitWidth, 240)
                        }
                        AppLineIcon {
                            width: 10; height: 10
                            anchors.verticalCenter: parent.verticalCenter
                            kind: "chevronDown"
                            color: theme.muted
                        }
                    }
                    MouseArea {
                        id: camPickMa
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: root.phase === "setup" && recorder.cameras.length > 0
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: {
                            const next = !root.cameraMenuOpen
                            root.dismissMenus()
                            root.cameraMenuOpen = next
                        }
                    }
                }
            }
        }

        // 2. Center Camera Preview Stage + Teleprompter Overlay
        Item {
            id: stage
            width: parent.width
            height: Math.max(120, parent.height - 58 - 70)

            Rectangle {
                anchors.fill: parent
                color: "black"
            }

            CameraPreviewImage {
                objectName: "cameraStudio.preview"
                anchors.fill: parent
                controller: recorder.cameraPreview
                mirrored: recorder.cameraMirrored
                contain: true
                radius: 0
            }

            // Dismiss open popovers when clicking the preview stage.
            MouseArea {
                visible: root.settingsOpen || root.cameraMenuOpen || root.micMenuOpen
                anchors.fill: parent
                z: 4
                onClicked: root.dismissMenus()
            }

            // Error / Connecting / No-device overlays
            Rectangle {
                visible: recorder.errorMessage.length > 0 && root.phase === "setup"
                anchors.centerIn: parent
                z: 5
                width: Math.min(stage.width - 40, errText.implicitWidth + 32)
                height: errText.implicitHeight + 24
                radius: 10
                color: Qt.rgba(0, 0, 0, 0.72)
                Text {
                    id: errText
                    anchors.centerIn: parent
                    width: parent.width - 28
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: recorder.errorMessage
                    font.family: theme.fontFamily
                    font.pointSize: 9.5
                    color: "white"
                }
            }

            Column {
                visible: recorder.errorMessage.length === 0 && recorder.cameraPreview.state !== "live" && !root.busy
                anchors.centerIn: parent
                spacing: 8
                BusyIndicatorDots {
                    visible: root.configuration.recordsCamera
                    anchors.horizontalCenter: parent.horizontalCenter
                    color: "white"
                }
                Row {
                    visible: !root.configuration.recordsCamera
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: 6
                    AppLineIcon { width: 16; height: 16; anchors.verticalCenter: parent.verticalCenter; kind: "cameraOff"; color: "white" }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("未发现设备")
                        font.family: theme.fontFamily
                        font.pointSize: 10
                        color: "white"
                    }
                }
            }

            // Centered-line teleprompter overlay
            StudioPrompterOverlay {
                anchors.fill: parent
                z: 6
            }
        }

        // 3. Footer Control Bar (70 px)
        Item {
            width: parent.width
            height: 70

            // Left: Microphone selector + 4-bar live input meter
            Row {
                anchors.left: parent.left
                anchors.leftMargin: 18
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8

                Rectangle {
                    width: 32; height: 32; radius: 8
                    anchors.verticalCenter: parent.verticalCenter
                    color: (root.phase === "setup" && (micMa.containsMouse || root.micMenuOpen))
                           ? Qt.alpha(theme.chrome, 0.1) : "transparent"
                    opacity: root.phase === "setup" ? 1.0 : 0.65
                    RecorderGlyph {
                        anchors.centerIn: parent
                        width: 16; height: 16
                        kind: root.configuration.recordsMicrophone ? "microphone" : "microphoneOff"
                        color: root.configuration.recordsMicrophone ? theme.ink : theme.muted
                    }
                    MouseArea {
                        id: micMa
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: root.phase === "setup"
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: {
                            const next = !root.micMenuOpen
                            root.dismissMenus()
                            root.micMenuOpen = next
                        }
                    }
                    ToolTipText {
                        hovered: micMa.containsMouse
                        text: root.configuration.recordsMicrophone ? qsTr("麦克风") : qsTr("麦克风已关闭")
                    }
                }

                // 4-bar live microphone level meter (StudioMicrophoneMeter)
                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 3
                    readonly property real activeLevel: (root.configuration.recordsMicrophone && !recorder.paused)
                                                        ? recorder.microphoneLevel : 0
                    Repeater {
                        model: 4
                        Rectangle {
                            required property int index
                            width: 7; height: 12; radius: 2
                            color: parent.activeLevel > (index / 4.0 + 0.02)
                                   ? "#34D399" : Qt.alpha(theme.chrome, 0.18)
                        }
                    }
                }
            }

            // Center: Start / Pause + Stop / Busy
            Row {
                visible: root.busy
                anchors.centerIn: parent
                spacing: 8
                BusyIndicatorDots { anchors.verticalCenter: parent.verticalCenter; color: theme.ink }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: recorder.transitionTitle
                    font.family: theme.fontFamily
                    font.pointSize: 9.5
                    color: theme.ink
                }
            }

            Row {
                visible: !root.busy
                anchors.centerIn: parent
                spacing: 10

                // Pause / Resume button during recording
                Rectangle {
                    visible: root.recording
                    width: 36; height: 36; radius: 10
                    anchors.verticalCenter: parent.verticalCenter
                    color: Qt.alpha(theme.chrome, pauseMa.containsMouse ? 0.14 : 0.08)
                    opacity: recorder.pauseTransitioning ? 0.45 : 1.0
                    AppLineIcon {
                        anchors.centerIn: parent
                        width: 14; height: 14
                        kind: recorder.paused ? "play" : "pause"
                        color: theme.ink
                    }
                    MouseArea {
                        id: pauseMa
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: !recorder.pauseTransitioning
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: recorder.toggleRecordingPause()
                    }
                    ToolTipText { hovered: pauseMa.containsMouse; text: qsTr(recorder.paused ? "继续录制" : "暂停录制") }
                }

                // Primary red Start / Stop button
                Rectangle {
                    objectName: "cameraStudio.recordButton"
                    height: 40
                    width: recBtnRow.implicitWidth + 36
                    radius: 12
                    color: theme.recording
                    opacity: (root.recording || root.ready) ? (recBtnMa.pressed ? 0.82 : 1.0) : 0.48
                    Row {
                        id: recBtnRow
                        anchors.centerIn: parent
                        spacing: 8
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: root.recording ? 11 : 10
                            height: root.recording ? 11 : 10
                            radius: root.recording ? 2.5 : 5
                            color: "white"
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: root.recording ? recorder.elapsedText : qsTr("开始录制")
                            font.family: theme.fontFamily
                            font.pointSize: 10.75
                            font.weight: Font.DemiBold
                            font.features: { "tnum": 1 }
                            color: "white"
                        }
                    }
                    MouseArea {
                        id: recBtnMa
                        anchors.fill: parent
                        enabled: root.recording || root.ready
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: {
                            root.dismissMenus()
                            if (root.recording) recorder.stopRecording()
                            else recorder.startRecording()
                        }
                    }
                }
            }

            // Right: Teleprompter toggle + Mirror & Settings (setup) OR Restart & Discard (recording)
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 18
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4

                // Teleprompter toggle
                StudioIconBtn {
                    objectName: "cameraStudio.prompterButton"
                    iconKind: "list"
                    active: studioPrompter.open
                    accentWhenActive: true
                    tip: qsTr("提词器")
                    onTriggered: {
                        root.dismissMenus()
                        studioPrompter.open = !studioPrompter.open
                    }
                }

                // Mirror toggle (setup)
                StudioIconBtn {
                    visible: root.phase === "setup"
                    useRecorderGlyph: true
                    iconKind: "mirror"
                    active: recorder.cameraMirrored
                    accentWhenActive: true
                    tip: qsTr("镜像画面")
                    onTriggered: recorder.cameraMirrored = !recorder.cameraMirrored
                }

                // Camera settings popover (setup)
                StudioIconBtn {
                    objectName: "cameraStudio.settingsButton"
                    visible: root.phase === "setup"
                    iconKind: "settings"
                    active: root.settingsOpen
                    accentWhenActive: false
                    tip: qsTr("摄像头设置")
                    onTriggered: {
                        const next = !root.settingsOpen
                        root.dismissMenus()
                        root.settingsOpen = next
                    }
                }

                // Restart & Discard take buttons (recording)
                StudioIconBtn {
                    visible: root.recording
                    useRecorderGlyph: true
                    iconKind: "restart"
                    enabledBtn: !recorder.pauseTransitioning
                    tip: qsTr("重新录制")
                    onTriggered: recorder.confirmAbandon("restart")
                }
                StudioIconBtn {
                    visible: root.recording
                    iconKind: "trash"
                    enabledBtn: !recorder.pauseTransitioning
                    tip: qsTr("丢弃录制")
                    onTriggered: recorder.confirmAbandon("discard")
                }
            }
        }
    }

    // Floating dropdown: Camera device menu
    Rectangle {
        visible: root.cameraMenuOpen
        z: 20
        anchors.horizontalCenter: parent.horizontalCenter
        y: 54
        width: 260
        height: camMenuCol.implicitHeight + 12
        radius: 12
        color: theme.base
        border.width: 1
        border.color: Qt.alpha(theme.chrome, 0.16)
        Column {
            id: camMenuCol
            anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
            anchors.margins: 6
            spacing: 2
            Repeater {
                model: recorder.cameras
                RecorderChoiceRow {
                    required property var modelData
                    width: parent.width
                    title: modelData.name
                    translatesTitle: false
                    alternative: true
                    selected: root.configuration.cameraId === modelData.id
                    onClicked: {
                        recorder.selectCamera(modelData.id)
                        root.cameraMenuOpen = false
                    }
                }
            }
        }
    }

    // Floating dropdown: Microphone device menu
    Rectangle {
        visible: root.micMenuOpen
        z: 20
        x: 18
        y: Math.max(12, root.height - 74 - height)
        width: 260
        height: micMenuCol.implicitHeight + 12
        radius: 12
        color: theme.base
        border.width: 1
        border.color: Qt.alpha(theme.chrome, 0.16)
        Column {
            id: micMenuCol
            anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
            anchors.margins: 6
            spacing: 2
            RecorderChoiceRow {
                width: parent.width
                title: "关闭"
                alternative: true
                selected: !root.configuration.recordsMicrophone
                onClicked: {
                    recorder.selectMicrophone("")
                    root.micMenuOpen = false
                }
            }
            Repeater {
                model: recorder.microphones
                RecorderChoiceRow {
                    required property var modelData
                    width: parent.width
                    title: modelData.name
                    translatesTitle: false
                    alternative: true
                    selected: root.configuration.recordsMicrophone && root.configuration.microphoneId === modelData.id
                    onClicked: {
                        recorder.selectMicrophone(modelData.id)
                        root.micMenuOpen = false
                    }
                }
            }
        }
    }

    // Floating popover: Camera Beauty & Capture Resolution settings
    Rectangle {
        objectName: "cameraStudio.settingsPopover"
        visible: root.settingsOpen
        z: 20
        x: Math.max(12, root.width - width - 18)
        y: Math.max(12, root.height - 74 - height)
        width: 288
        height: Math.min(settingsCol.implicitHeight + 24, root.height - 100)
        radius: 14
        color: theme.base
        border.width: 1
        border.color: Qt.alpha(theme.chrome, 0.16)

        Flickable {
            anchors.fill: parent
            anchors.margins: 12
            contentWidth: width
            contentHeight: settingsCol.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: settingsCol
                width: parent.width
                spacing: 8

                Text {
                    text: qsTr("摄像头设置")
                    font.family: theme.fontFamily
                    font.pointSize: 10.5
                    font.weight: Font.DemiBold
                    color: theme.ink
                }

                CameraBeautyControls { width: parent.width }

                Rectangle { width: parent.width; height: 1; color: Qt.alpha(theme.chrome, 0.1) }

                Item {
                    width: parent.width
                    height: 18
                    Text {
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("采集分辨率")
                        font.family: theme.fontFamily
                        font.pointSize: 8.75
                        font.weight: Font.Medium
                        color: theme.ink
                    }
                    Text {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        visible: recorder.cameraFormatLabel.length > 0
                        text: recorder.cameraFormatLabel
                        font.family: theme.fontFamily
                        font.pointSize: 8
                        font.features: { "tnum": 1 }
                        color: theme.muted
                    }
                }

                Column {
                    width: parent.width
                    spacing: 2
                    RecorderChoiceRow {
                        width: parent.width
                        title: "自动"
                        alternative: true
                        selected: root.configuration.cameraResolutionWidth === 0
                        onClicked: recorder.selectCameraCaptureResolution(0, 0)
                    }
                    Repeater {
                        model: recorder.cameraResolutions
                        RecorderChoiceRow {
                            required property var modelData
                            width: parent.width
                            title: modelData.label
                            translatesTitle: false
                            alternative: true
                            selected: root.configuration.cameraResolutionWidth === modelData.width
                                      && root.configuration.cameraResolutionHeight === modelData.height
                            onClicked: recorder.selectCameraCaptureResolution(modelData.width, modelData.height)
                        }
                    }
                }
            }
        }
    }

    component StudioIconBtn: Item {
        id: sbtn
        property string iconKind
        property bool useRecorderGlyph: false
        property bool active: false
        property bool accentWhenActive: false
        property bool enabledBtn: true
        property string tip
        signal triggered()
        width: 32; height: 32
        opacity: enabledBtn ? 1.0 : 0.42
        Rectangle {
            anchors.fill: parent
            radius: 8
            color: sbtn.active ? theme.selection
                 : (sbtnMa.containsMouse && sbtn.enabledBtn ? Qt.alpha(theme.chrome, 0.09) : "transparent")
        }
        AppLineIcon {
            visible: !sbtn.useRecorderGlyph
            anchors.centerIn: parent
            width: 15; height: 15
            kind: sbtn.iconKind
            color: (sbtn.active && sbtn.accentWhenActive) ? theme.positiveInk : theme.ink
        }
        RecorderGlyph {
            visible: sbtn.useRecorderGlyph
            anchors.centerIn: parent
            width: 15; height: 15
            kind: sbtn.iconKind
            color: (sbtn.active && sbtn.accentWhenActive) ? theme.positiveInk : theme.ink
        }
        MouseArea {
            id: sbtnMa
            anchors.fill: parent
            hoverEnabled: true
            enabled: sbtn.enabledBtn
            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: sbtn.triggered()
        }
        ToolTipText { hovered: sbtnMa.containsMouse && sbtn.enabledBtn; text: sbtn.tip }
    }
}
