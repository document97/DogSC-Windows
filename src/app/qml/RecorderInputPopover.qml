import QtQuick
import DogSC

// Microphone, camera or system sound: one switch, then its choices.
Column {
    id: root
    signal dismissRequested()
    property string kind
    readonly property var configuration: recorder.configuration
    readonly property string title: kind === "microphone" ? "麦克风" : kind === "camera" ? "摄像头" : "系统声音"
    readonly property bool isOn: kind === "microphone" ? configuration.recordsMicrophone
                                 : kind === "camera" ? configuration.recordsCamera
                                 : configuration.recordsSystemAudio
    property bool expandedResolution: false
    spacing: 4
    Component.onCompleted: {
        if (kind === "systemAudio") recorder.refreshAudioApps()
        else recorder.refreshCaptureDevices()
    }

    function setEnabled(value) {
        if (kind === "microphone") recorder.setDefaultMicrophoneRecordingEnabled(value)
        else if (kind === "camera") recorder.selectCamera(value && recorder.cameras.length > 0 ? recorder.cameras[0].id : "")
        else recorder.setDefaultSystemAudioRecordingEnabled(value)
    }

    Item {
        width: parent.width
        height: 40
        Text {
            anchors.left: parent.left
            anchors.leftMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr(root.title)
            font.family: theme.fontFamily
            font.pointSize: 11.25
            font.weight: Font.DemiBold
            color: theme.ink
        }
        SettingsToggle {
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            compact: true
            checked: root.isOn
            accessibleName: root.title
            onToggled: value => root.setEnabled(value)
        }
    }

    // Devices: microphones or cameras.
    Column {
        visible: root.kind !== "systemAudio"
        width: parent.width
        spacing: 2
        Text {
            visible: (root.kind === "microphone" ? recorder.microphones : recorder.cameras).length === 0
            leftPadding: 10
            topPadding: 8
            bottomPadding: 8
            text: qsTr("未发现设备")
            font.family: theme.fontFamily
            font.pointSize: 9.75
            color: theme.muted
        }
        Repeater {
            model: root.kind === "microphone" ? recorder.microphones : root.kind === "camera" ? recorder.cameras : []
            RecorderChoiceRow {
                required property var modelData
                width: parent.width
                title: modelData.name
                translatesTitle: false
                alternative: true
                selected: root.kind === "microphone" ? root.configuration.recordsMicrophone && root.configuration.microphoneId === modelData.id
                                                    : root.configuration.recordsCamera && root.configuration.cameraId === modelData.id
                onClicked: root.kind === "microphone" ? recorder.selectMicrophone(modelData.id) : recorder.selectCamera(modelData.id)
            }
        }
    }

    RecorderLevelWave {
        visible: root.kind === "microphone" && root.configuration.recordsMicrophone
        x: 10
        width: parent.width - 20
        height: 40
    }

    // The camera's picture state, mirror switch and capture resolution.
    Column {
        visible: root.kind === "camera" && root.configuration.recordsCamera
        width: parent.width
        spacing: 4
        Rectangle {
            x: 10
            width: parent.width - 20
            height: 152
            radius: 14
            color: Qt.alpha(theme.chrome, 0.06)
            clip: true
            CameraPreviewImage {
                anchors.fill: parent
                controller: recorder.cameraPreview
                mirrored: recorder.cameraMirrored
                radius: 14
            }
            BusyIndicatorDots {
                anchors.centerIn: parent
                visible: recorder.cameraPreview.state !== "live" && recorder.cameraFormatLabel.length === 0
            }
            Text {
                anchors.centerIn: parent
                visible: recorder.cameraPreview.state !== "live" && recorder.cameraFormatLabel.length > 0
                text: root.configuration.cameraName
                font.family: theme.fontFamily
                font.pointSize: 9
                color: theme.muted
            }
            Row {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 8
                spacing: 6
                RecorderIconButton {
                    width: 28
                    height: 28
                    glyph: "mirror"
                    glyphSize: 12
                    title: "镜像画面"
                    glyphColor: recorder.cameraMirrored ? theme.onPrimary : theme.mediaInk
                    Rectangle {
                        anchors.fill: parent
                        radius: 14
                        z: -1
                        color: recorder.cameraMirrored ? Qt.alpha(theme.primaryFill, 0.95) : theme.mediaOverlay
                    }
                    onClicked: recorder.cameraMirrored = !recorder.cameraMirrored
                }
            }
        }
        RecorderSaveActionRow {
            width: parent.width
            title: recorder.cameraFormatLabel.length > 0 ? recorder.cameraFormatLabel : "采集分辨率"
            translatesTitle: recorder.cameraFormatLabel.length === 0
            glyph: ""
            showsChevron: false
            detail: ""
            onClicked: root.expandedResolution = !root.expandedResolution
            RecorderGlyph {
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                width: 9
                height: 9
                kind: "chevronDown"
                color: theme.faint
                rotation: root.expandedResolution ? 180 : 0
                Behavior on rotation { enabled: !theme.reducesMotion; NumberAnimation { duration: 200 } }
            }
        }
        Column {
            visible: root.expandedResolution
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
        CameraBeautyControls { width: parent.width }
    }
    Column {
        visible: root.kind === "camera"
        width: parent.width
        spacing: 4
        Rectangle { x: 8; width: parent.width - 16; height: 1; color: Qt.alpha(theme.chrome, 0.09) }
        RecorderSaveActionRow {
            objectName: "recorder.camera.openStudio"
            width: parent.width
            title: "单独录制摄像头…"
            glyph: "video"
            showsChevron: false
            onClicked: {
                root.dismissRequested()
                recorder.openCameraStudio()
            }
        }
    }

    // System sound: everything, or only the chosen window's application.
    Column {
        visible: root.kind === "systemAudio"
        width: parent.width
        spacing: 2
        enabled: root.configuration.recordsSystemAudio
        opacity: enabled ? 1 : 0.4
        RecorderChoiceRow {
            width: parent.width
            title: "全部系统声音"
            alternative: true
            selected: root.configuration.systemAudioScope === "all"
            onClicked: recorder.setDefaultSystemAudioRecordingEnabled(true, "all")
        }
        RecorderChoiceRow {
            width: parent.width
            title: "所选窗口 App"
            subtitle: root.configuration.selectedApplicationName
            alternative: true
            enabled: root.configuration.hasSelectedApplication
            selected: root.configuration.systemAudioScope === "selectedApplication" && !root.configuration.systemAudioProcessId
            onClicked: recorder.setDefaultSystemAudioRecordingEnabled(true, "selectedApplication")
        }

        // Per-application WASAPI Process Loopback isolation (include or exclude any running app)
        Rectangle {
            visible: recorder.audioApps.length > 0
            width: parent.width; height: 1
            color: Qt.alpha(theme.chrome, 0.08)
        }
        Text {
            visible: recorder.audioApps.length > 0
            width: parent.width
            topPadding: 4; bottomPadding: 2
            leftPadding: 8
            text: root.configuration.systemAudioProcessId
                  ? ((root.configuration.systemAudioScope === "excludeApplication" ? qsTr("当前已排除：") : qsTr("当前仅录制：")) + (root.configuration.systemAudioAppName || ""))
                  : qsTr("按应用隔离（仅录或排除指定进程）")
            font.pointSize: 8
            color: theme.muted
            elide: Text.ElideRight
        }
        Flickable {
            visible: recorder.audioApps.length > 0
            width: parent.width
            height: Math.min(appListCol.implicitHeight, 132)
            contentWidth: width
            contentHeight: appListCol.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            Column {
                id: appListCol
                width: parent.width
                spacing: 2
                Repeater {
                    model: recorder.audioApps
                    delegate: Item {
                        required property var modelData
                        readonly property bool isInc: root.configuration.systemAudioScope === "selectedApplication" && root.configuration.systemAudioProcessId === modelData.pid
                        readonly property bool isExc: root.configuration.systemAudioScope === "excludeApplication" && root.configuration.systemAudioProcessId === modelData.pid
                        width: parent.width
                        height: 28
                        Text {
                            anchors.left: parent.left; anchors.leftMargin: 8
                            anchors.right: appBtns.left; anchors.rightMargin: 6
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData.name
                            font.pointSize: 8.5
                            color: (isInc || isExc) ? theme.ink : theme.muted
                            elide: Text.ElideRight
                        }
                        Row {
                            id: appBtns
                            anchors.right: parent.right; anchors.rightMargin: 6
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 4
                            Rectangle {
                                height: 20; width: incTxt.implicitWidth + 10; radius: 10
                                color: isInc ? theme.primaryFill : Qt.alpha(theme.chrome, 0.08)
                                Text { id: incTxt; anchors.centerIn: parent; text: qsTr("仅录"); font.pointSize: 7.5; color: isInc ? theme.onPrimary : theme.ink }
                                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: recorder.selectSystemAudioApp(modelData.pid, modelData.name, "selectedApplication") }
                            }
                            Rectangle {
                                height: 20; width: excTxt.implicitWidth + 10; radius: 10
                                color: isExc ? "#EF4444" : Qt.alpha(theme.chrome, 0.08)
                                Text { id: excTxt; anchors.centerIn: parent; text: qsTr("排除"); font.pointSize: 7.5; color: isExc ? "#FFFFFF" : theme.ink }
                                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: recorder.selectSystemAudioApp(modelData.pid, modelData.name, "excludeApplication") }
                            }
                        }
                    }
                }
            }
        }
    }
}
