import QtQuick
import QtQuick.Window
import QtQuick.Dialogs
import DogSC

// The recorder island: a borderless, always-on-top capsule whose content
// follows the phase. It resizes around its visual centre and never leaves
// the screen; while a capture target is being chosen it steps aside.
Window {
    id: root
    readonly property string phase: recorder.phase
    property bool selectionActive: false
    property bool positioned: false
    readonly property Item island: phase === "setup" ? setupBar
                                  : phase === "recording" ? recordingBar
                                  : progressBar
    readonly property int islandWidth: Math.ceil(island.implicitWidth)
    readonly property int islandHeight: island.implicitHeight
    readonly property bool yieldTopmostToSettings: phase === "setup" && typeof settings !== "undefined" && settings && settings.settingsWindowOpen
    flags: yieldTopmostToSettings
           ? (Qt.Tool | Qt.FramelessWindowHint | Qt.NoDropShadowWindowHint)
           : (Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.NoDropShadowWindowHint)
    color: "transparent"
    title: "DogSC"
    visible: false

    // A finished take is shown by the completion card alone; coming back from
    // it returns the island quietly, without taking focus.
    property string previousPhase: "setup"
    function present() {
        // The permission page or Camera Studio stands in for the floating island.
        if (onboarding.visible || recorder.cameraStudioOpen) { popover.dismiss(); hide(); return }
        if (phase === "recordingComplete") {
            selectionActive = false
            previousPhase = phase
            hide()
            return
        }
        // Matches upstream DogSCApp.swift: leaving setup ends selection hiding
        // so the floating progress/recording island always reappears above guides.
        if (phase !== "setup" && selectionActive) {
            selectionActive = false
            if (phase === "preparing" || phase === "recording")
                recorderMemo.resumeAfterSelection()
        }
        const fromCompletion = previousPhase === "recordingComplete"
        previousPhase = phase
        if (!positioned) {
            const frame = recorderWindows.initialPanelFrame(islandWidth, islandHeight)
            x = frame.x; y = frame.y; width = frame.width; height = frame.height
            positioned = true
        }
        resizeAroundCentre()
        if (!selectionActive) {
            show()
            if (!yieldTopmostToSettings) {
                raise()
                Qt.callLater(function() { if (root.visible && !root.yieldTopmostToSettings) root.raise() })
                if (phase === "setup" && !fromCompletion) requestActivate()
            }
        }
    }
    function resizeAroundCentre() {
        if (!positioned) return
        const frame = recorderWindows.panelFrame(Qt.rect(x, y, width, height), islandWidth, islandHeight,
                                                 recorderWindows.availableGeometryAt(Qt.point(x + width / 2, y + height / 2)))
        x = frame.x; y = frame.y; width = frame.width; height = frame.height
    }
    onIslandWidthChanged: resizeAroundCentre()
    onIslandHeightChanged: resizeAroundCentre()
    onPhaseChanged: { popover.dismiss(); present() }
    onXChanged: { popover.dismiss(); saveTimer.restart() }
    onYChanged: { popover.dismiss(); saveTimer.restart() }
    Timer {
        id: saveTimer
        interval: 400
        onTriggered: if (root.positioned) recorderWindows.savePanelFrame(Qt.rect(root.x, root.y, root.width, root.height))
    }

    Connections {
        target: recorder
        function onChanged() {
            if (recorder.cameraStudioOpen) {
                popover.dismiss()
                root.hide()
            } else if (!root.visible && !onboarding.visible && !root.selectionActive && root.phase !== "recordingComplete") {
                root.present()
            }
        }
        function onSelectionPresentationStarted(source) {
            root.selectionActive = true
            popover.dismiss()
            recorderMemo.suspendForSelection()
            root.hide()
        }
        function onSelectionPresentationEnded() {
            root.selectionActive = false
            recorderMemo.resumeAfterSelection()
            root.present()
        }
        function onFocusRestorationRequested() {
            root.present()
            root.requestActivate()
        }
    }
    Connections {
        target: recorder
        function onChooseProjectsFolderRequested() { folderDialog.open() }
    }
    FolderDialog {
        id: folderDialog
        title: qsTr("选择项目保存位置")
        acceptLabel: qsTr("选择")
        currentFolder: "file:///" + settings.projectsFolder
        onAccepted: {
            settings.chooseProjectsFolder(selectedFolder)
            if (settings.fileLocationError.length > 0) recorder.errorMessage = settings.fileLocationError
        }
    }
    Connections {
        target: appShell
        function onShowMainWindowRequested() {
            if (onboarding.visible) return
            root.present()
            root.requestActivate()
        }
    }
    Connections {
        target: onboarding
        function onChanged() { if (onboarding.visible && root.visible) root.present() }
        function onFinished(wasReview) {
            root.present()
            if (recorder.phase === "setup") root.requestActivate()
        }
    }
    Shortcut { sequence: "Ctrl+,"; context: Qt.ApplicationShortcut; onActivated: appShell.showSettings("") }

    RecorderSurface {
        anchors.fill: parent
        radius: height / 2
    }
    RecorderSetupBar {
        id: setupBar
        visible: root.phase === "setup"
        anchors.fill: parent
        window: root
        popover: popover
    }
    RecorderRecordingBar {
        id: recordingBar
        visible: root.phase === "recording"
        anchors.fill: parent
        window: root
        popover: popover
        onConfirmRequested: action => recorder.confirmAbandon(action)
    }
    // Preparing or finishing: what is happening right now.
    Item {
        id: progressBar
        visible: root.phase === "preparing" || root.phase === "finishing"
        anchors.fill: parent
        implicitWidth: Math.max(240, progressRow.implicitWidth + 40)
        implicitHeight: 48
        Row {
            id: progressRow
            anchors.centerIn: parent
            spacing: 10
            BusyIndicatorDots { anchors.verticalCenter: parent.verticalCenter; color: theme.ink }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: recorder.transitionTitle
                font.family: theme.fontFamily
                font.pointSize: 9.75
                font.weight: Font.Medium
                color: theme.ink
            }
        }
    }
    RecorderPopover { id: popover }
    RecorderDisplaySelection {}
    RecorderWindowSelection { island: root }
    RecorderAreaSelection {}
    RecorderAreaGuide { island: root }
    RecorderMemoWindow { island: root }
    CameraPreviewWindow { island: root }
    CameraStudioWindow {}
    RecordingCompletionWindow { island: root }
    PermissionOnboardingWindow {}
    UpdateOfferDialog {}
}
