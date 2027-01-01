import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Dialogs
import DogSC

// EditorView.swift: docked studio window with slim 46 pt title bar, dot-field
// preview stage + floating capsule HUD, 340 pt inspector column and bottom
// timeline dock. Panels meet at 1 px hairlines.
Window {
    id: root
    readonly property var layout: editor.computeLayout(
        width, height,
        screen ? screen.desktopAvailableWidth : 0,
        screen ? screen.desktopAvailableHeight : 0,
        preferredTimelineHeight
    )
    property real preferredTimelineHeight: 0
    property bool editingTitle: false
    property string titleDraft: ""
    property bool allowDirectClose: false

    // EditorConsoleHUD (EditorInspectorMotion.swift): live readout on preview stage
    // while dragging inspector sliders or knobs.
    QtObject {
        id: consoleHud
        property string label: ""
        property string value: ""
        property bool active: false
        function show(lbl, val) {
            label = lbl
            value = val
            active = true
            consoleHudTimer.interval = 1600
            consoleHudTimer.restart()
        }
        function release() {
            consoleHudTimer.interval = 900
            consoleHudTimer.restart()
        }
    }
    Timer {
        id: consoleHudTimer
        repeat: false
        onTriggered: consoleHud.active = false
    }

    title: (editor.open ? editor.projectTitle : qsTr("编辑器")) + " — DogSC"
    width: 1360
    height: 840
    minimumWidth: 840
    minimumHeight: 600
    color: theme.canvas
    visible: false

    function present() {
        if (!visible) {
            const area = screen
                ? Qt.rect(screen.virtualX, screen.virtualY, screen.desktopAvailableWidth, screen.desktopAvailableHeight)
                : Qt.rect(0, 0, 1440, 900)
            width = Math.min(1360, Math.max(840, area.width - 64))
            height = Math.min(840, Math.max(600, area.height - 64))
            x = area.x + Math.round((area.width - width) / 2)
            y = area.y + Math.round((area.height - height) / 2)
        }
        allowDirectClose = false
        show()
        if (visibility === Window.Minimized)
            showNormal()
        raise()
        requestActivate()
    }

    function beginTitleEdit() {
        if (editor.isCropping) return
        titleDraft = editor.projectTitle
        titleInput.text = titleDraft
        editingTitle = true
        titleInput.forceActiveFocus()
        titleInput.selectAll()
    }
    function commitTitleEdit() {
        if (!editingTitle) return
        const next = titleDraft
        editingTitle = false
        editor.renameProject(next)
    }
    function cancelTitleEdit() {
        if (!editingTitle) return
        editingTitle = false
        titleDraft = editor.projectTitle
    }

    onActiveChanged: {
        editor.setWindowActive(active)
        if (!active) {
            if (editingTitle) commitTitleEdit()
            editor.resignWindowKey()
        }
    }
    onClosing: close => {
        if (allowDirectClose || !editor.open) {
            allowDirectClose = false
            return
        }
        close.accepted = false
        if (editingTitle) commitTitleEdit()
        editor.requestClose()
    }

    Connections {
        target: editor
        function onPresentWindowRequested() { root.present() }
        function onCloseWindowRequested() {
            root.allowDirectClose = true
            root.hide()
        }
        function onShortcutCheatsheetRequested() { shortcutSheet.open() }
        function onExportSheetRequested() {
            editor.exporter.openFullExport()
        }
    }

    // Keyboard shortcuts (active when not typing in an input field and export sheet is closed).
    readonly property bool typingInInput: editingTitle || activeFocusItem instanceof TextInput
    readonly property bool shortcutsActive: root.visible && !root.typingInInput && !editor.exporter.open

    Shortcut {
        sequence: "Space"
        enabled: root.shortcutsActive && !shortcutSheet.opened
        onActivated: editor.togglePlaybackFromSpace()
    }
    Shortcut {
        sequence: "Left"
        enabled: root.shortcutsActive && !editor.isCropping
        onActivated: editor.stepFrames(-1)
    }
    Shortcut {
        sequence: "Right"
        enabled: root.shortcutsActive && !editor.isCropping
        onActivated: editor.stepFrames(1)
    }
    Shortcut {
        sequence: "Shift+Left"
        enabled: root.shortcutsActive && !editor.isCropping
        onActivated: editor.stepFrames(-5)
    }
    Shortcut {
        sequence: "Shift+Right"
        enabled: root.shortcutsActive && !editor.isCropping
        onActivated: editor.stepFrames(5)
    }
    Shortcut {
        sequences: [StandardKey.Undo]
        enabled: root.shortcutsActive && !editor.isCropping
        onActivated: editor.undo()
    }
    Shortcut {
        sequences: [StandardKey.Redo, "Ctrl+Shift+Z"]
        enabled: root.shortcutsActive && !editor.isCropping
        onActivated: editor.redo()
    }
    Shortcut {
        sequence: "Ctrl+O"
        enabled: root.visible && !editor.exporter.open && !editor.isCropping
        onActivated: openProjectDialog.open()
    }
    Shortcut {
        sequence: "Ctrl+E"
        enabled: root.visible && !editor.exporter.open && !editor.isCropping
        onActivated: editor.requestExport()
    }
    Shortcut {
        sequence: "Alt+X"
        enabled: root.shortcutsActive && !editor.isCropping
        onActivated: editor.exporter.openRangeExport()
    }
    Shortcut {
        sequence: "Ctrl+C"
        enabled: root.shortcutsActive && !editor.isCropping
        onActivated: if (editor.timeline.canCopySelectedClip) editor.timeline.copySelectedClip()
    }
    Shortcut {
        sequence: "Ctrl+V"
        enabled: root.shortcutsActive && !editor.isCropping
        onActivated: {
            if (editor.timeline.hasCopiedClip) editor.timeline.pasteClipAtPlayhead()
            else if (editor.canPasteOverlayImage()) editor.pasteOverlayImage()
        }
    }
    Shortcut {
        sequences: ["Ctrl+Shift+V", "Ctrl+Alt+V"]
        enabled: root.shortcutsActive && !editor.isCropping
        onActivated: root.openSelectivePastePopup()
    }
    Shortcut {
        sequences: ["Ctrl+/"]
        enabled: root.visible && !root.typingInInput
        onActivated: editor.openShortcutsSettings()
    }
    Shortcut {
        sequence: "S"
        enabled: root.shortcutsActive && !editor.isCropping
        onActivated: editor.timeline.splitAtPlayhead()
    }
    Shortcut {
        sequence: "Q"
        enabled: root.shortcutsActive && !editor.isCropping
        onActivated: editor.timeline.rippleTrimBeforePlayhead()
    }
    Shortcut {
        sequence: "W"
        enabled: root.shortcutsActive && !editor.isCropping
        onActivated: editor.timeline.rippleTrimAfterPlayhead()
    }
    Shortcut {
        sequences: ["D", StandardKey.Delete, "Backspace"]
        enabled: root.shortcutsActive && !editor.isCropping
        onActivated: editor.timeline.deleteSelection()
    }
    Shortcut {
        sequence: "Esc"
        enabled: root.visible
        onActivated: {
            if (editingTitle) cancelTitleEdit()
            else if (selectivePastePopup.opened) selectivePastePopup.close()
            else if (editor.tour && editor.tour.active) editor.tour.skip()
            else if (editor.exporter.open) { if (!editor.exporter.isExporting) editor.exporter.closeSheet() }
            else if (shortcutSheet.opened) shortcutSheet.close()
            else if (editor.isCropping) editor.discardCrop()
            else editor.timeline.cancelActiveGesture()
        }
    }

    FolderDialog {
        id: openProjectDialog
        title: qsTr("打开项目")
        acceptLabel: qsTr("打开")
        currentFolder: settings.projectsFolderUrl
        onAccepted: editor.openProjectUrl(selectedFolder)
    }

    FileDialog {
        id: stickerDialog
        title: qsTr("导入贴图")
        nameFilters: [qsTr("图片文件 (*.png *.jpg *.jpeg *.webp *.bmp *.gif *.heic)")]
        onAccepted: editor.addStickerFromUrl(selectedFile)
    }

    FolderDialog {
        id: exportSourceDialog
        title: qsTr("选择源文件导出文件夹")
        acceptLabel: qsTr("导出到这里")
        currentFolder: settings.exportFolderUrl
        onAccepted: editor.exportSourceMediaToUrl(selectedFolder)
    }


    FileDialog {
        id: importVideoDialog
        title: qsTr("导入视频文件到编辑器")
        nameFilters: [qsTr("视频文件 (*.mp4 *.mov *.m4v *.mkv *.webm *.avi)")]
        onAccepted: editor.importVideoUrl(selectedFile)
    }

    // Root vertical stack: title bar / hairline / workspace body.
    Column {
        anchors.fill: parent
        spacing: 0

        // 1. Slim studio title bar (46 pt).
        Rectangle {
            id: toolbar
            width: parent.width
            height: 46
            color: theme.base

            Row {
                anchors.left: parent.left
                anchors.leftMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4

                // Project menu trigger (folder + chevron).
                Item {
                    id: projectMenuBtn
                    objectName: "editor.project.menu"
                    width: 44; height: 30
                    anchors.verticalCenter: parent.verticalCenter
                    opacity: editor.isCropping ? 0.4 : 1.0
                    Rectangle {
                        anchors.fill: parent; radius: 15
                        color: Qt.alpha(theme.chrome,
                                        projMenuArea.pressed ? 0.12
                                        : projectMenu.opened ? 0.10
                                        : projMenuArea.containsMouse ? 0.07 : 0)
                    }
                    Row {
                        anchors.centerIn: parent
                        spacing: 3
                        AppLineIcon { width: 15; height: 15; anchors.verticalCenter: parent.verticalCenter; kind: "folder"; color: theme.secondaryText }
                        AppLineIcon { width: 9; height: 9; anchors.verticalCenter: parent.verticalCenter; kind: "chevronDown"; color: theme.secondaryText }
                    }
                    MouseArea {
                        id: projMenuArea
                        anchors.fill: parent
                        enabled: !editor.isCropping
                        hoverEnabled: true
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: {
                            if (!projectMenu.opened) editor.refreshRecentProjects()
                            projectMenu.opened ? projectMenu.close() : projectMenu.open()
                        }
                    }
                    EditorActionMenu {
                        id: projectMenu
                        x: 0; y: projectMenuBtn.height + 6
                        title: "项目"
                        items: {
                            const out = [
                                { id: "importVideo", title: "导入视频新建项目…", icon: "film" },
                                { id: "open", title: "打开项目…", icon: "folder" },
                                { id: "reveal", title: "在资源管理器中显示项目包", icon: "expand", enabled: editor.open },
                                { id: "openProjectsFolder", title: "打开项目文件夹", icon: "folder" },
                                { id: "openExportFolder", title: "打开导出文件夹", icon: "folder" }
                            ]
                            const rec = editor.recentProjects || []
                            if (rec.length > 0) {
                                out.push({ separator: true })
                                for (let i = 0; i < rec.length; ++i)
                                    out.push({ id: "recent:" + rec[i].path, title: rec[i].title, detail: "最近", icon: "film" })
                            }
                            out.push({ separator: true })
                            out.push({ id: "exportSource", title: "导出项目源文件…", enabled: editor.canExportSourceMedia })
                            out.push({ separator: true })
                            out.push({ id: "replayTour", title: "重播编辑器引导", enabled: editor.open })
                            return out
                        }
                        onTriggered: id => {
                            if (id === "importVideo") importVideoDialog.open()
                            else if (id === "open") openProjectDialog.open()
                            else if (id === "reveal") editor.revealProject()
                            else if (id === "openProjectsFolder") editor.openProjectsFolder()
                            else if (id === "openExportFolder") editor.openExportFolder()
                            else if (id.indexOf("recent:") === 0) editor.openProject(id.slice(7))
                            else if (id === "exportSource") exportSourceDialog.open()
                            else if (id === "replayTour" && editor.tour) { editor.tour.setHostReady(true); editor.tour.replay() }
                        }
                    }
                }

                // Inline project title / rename field.
                Item {
                    id: titleBox
                    anchors.verticalCenter: parent.verticalCenter
                    height: 28
                    width: Math.min(root.layout.titleMaxWidth - 48,
                                    root.editingTitle ? 220 : Math.max(90, titleDisplayRow.implicitWidth + 20))

                    Rectangle {
                        anchors.fill: parent
                        radius: 14
                        color: root.editingTitle ? theme.controlWell
                             : titleArea.containsMouse ? Qt.alpha(theme.chrome, 0.07) : "transparent"
                        border.width: root.editingTitle ? 1 : 0
                        border.color: Qt.alpha(theme.platinumAccent, 0.5)
                    }

                    Row {
                        id: titleDisplayRow
                        visible: !root.editingTitle
                        anchors.verticalCenter: parent.verticalCenter
                        x: 10
                        spacing: 8
                        Text {
                            width: Math.min(implicitWidth, titleBox.width - 36)
                            anchors.verticalCenter: parent.verticalCenter
                            text: editor.projectTitle
                            font.family: theme.fontFamily
                            font.pointSize: 9.75
                            font.weight: Font.Medium
                            color: theme.primaryText
                            elide: Text.ElideMiddle
                        }
                        AppLineIcon {
                            width: 11; height: 11
                            anchors.verticalCenter: parent.verticalCenter
                            kind: "pencil"
                            color: theme.tertiaryText
                        }
                    }

                    TextInput {
                        id: titleInput
                        visible: root.editingTitle
                        objectName: "editor.project.title-input"
                        anchors.fill: parent
                        anchors.leftMargin: 10; anchors.rightMargin: 10
                        verticalAlignment: TextInput.AlignVCenter
                        text: root.titleDraft
                        onTextEdited: root.titleDraft = text
                        color: theme.primaryText
                        selectionColor: theme.selection
                        selectedTextColor: theme.primaryText
                        font.family: theme.fontFamily
                        font.pointSize: 9.75
                        font.weight: Font.Medium
                        selectByMouse: true
                        onAccepted: root.commitTitleEdit()
                        onActiveFocusChanged: if (!activeFocus && root.editingTitle) root.commitTitleEdit()
                    }

                    MouseArea {
                        id: titleArea
                        anchors.fill: parent
                        visible: !root.editingTitle
                        enabled: !editor.isCropping
                        hoverEnabled: true
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: root.beginTitleEdit()
                    }
                }

                // Persistence badge.
                EditorPersistenceBadge {
                    anchors.verticalCenter: parent.verticalCenter
                    stateKey: editor.persistenceState
                    failureMessage: editor.persistenceFailureMessage
                    onInspectFailureRequested: editor.reportPersistenceFailure()
                }

                // Divider.
                Item {
                    width: 13; height: 30; anchors.verticalCenter: parent.verticalCenter
                    Rectangle { anchors.centerIn: parent; width: 1; height: 16; color: theme.hairline }
                }

                // Undo / Redo.
                Item {
                    width: 30; height: 30; anchors.verticalCenter: parent.verticalCenter
                    opacity: !editor.isCropping && editor.canUndo ? 1.0 : 0.35
                    Rectangle { anchors.fill: parent; radius: 15; color: Qt.alpha(theme.chrome, undoArea.pressed ? 0.12 : undoArea.containsMouse ? 0.07 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 16; height: 16; kind: "undo"; color: theme.secondaryText }
                    MouseArea {
                        id: undoArea; anchors.fill: parent; hoverEnabled: true
                        enabled: !editor.isCropping && editor.canUndo
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: editor.undo()
                    }
                }
                Item {
                    width: 30; height: 30; anchors.verticalCenter: parent.verticalCenter
                    opacity: !editor.isCropping && editor.canRedo ? 1.0 : 0.35
                    Rectangle { anchors.fill: parent; radius: 15; color: Qt.alpha(theme.chrome, redoArea.pressed ? 0.12 : redoArea.containsMouse ? 0.07 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 16; height: 16; kind: "redo"; color: theme.secondaryText }
                    MouseArea {
                        id: redoArea; anchors.fill: parent; hoverEnabled: true
                        enabled: !editor.isCropping && editor.canRedo
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: editor.redo()
                    }
                }

                // Divider + Media Library toggle (Batch C).
                Item {
                    width: 13; height: 30; anchors.verticalCenter: parent.verticalCenter
                    Rectangle { anchors.centerIn: parent; width: 1; height: 16; color: theme.hairline }
                }
                Item {
                    id: libToggleBtn
                    objectName: "editor.library.toggle"
                    anchors.verticalCenter: parent.verticalCenter
                    height: 28; width: libToggleRow.implicitWidth + 18
                    opacity: editor.isCropping ? 0.35 : 1.0
                    Rectangle {
                        anchors.fill: parent; radius: 14
                        color: editor.library.panelVisible ? Qt.alpha(theme.platinumAccent, 0.16)
                             : Qt.alpha(theme.chrome, libToggleArea.containsMouse ? 0.08 : 0.03)
                        border.width: editor.library.panelVisible ? 1 : 0
                        border.color: Qt.alpha(theme.platinumAccent, 0.45)
                    }
                    Row {
                        id: libToggleRow; anchors.centerIn: parent; spacing: 5
                        AppLineIcon {
                            anchors.verticalCenter: parent.verticalCenter; width: 14; height: 14; kind: "box"
                            color: editor.library.panelVisible ? theme.platinumAccent : theme.secondaryText
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("媒体库")
                            font.family: theme.fontFamily; font.pointSize: 8.75; font.weight: Font.Medium
                            color: editor.library.panelVisible ? theme.platinumAccent : theme.secondaryText
                        }
                    }
                    MouseArea {
                        id: libToggleArea; anchors.fill: parent; hoverEnabled: true
                        enabled: !editor.isCropping
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: editor.library.togglePanel()
                    }
                }
                Item {
                    id: aiToggleBtn
                    objectName: "editor.ai.toggle"
                    anchors.verticalCenter: parent.verticalCenter
                    height: 28; width: aiToggleRow.implicitWidth + 18
                    opacity: editor.isCropping ? 0.35 : 1.0
                    Rectangle {
                        anchors.fill: parent; radius: 14
                        color: editor.aiAssistant.panelVisible ? Qt.alpha(theme.platinumAccent, 0.16)
                             : Qt.alpha(theme.chrome, aiToggleArea.containsMouse ? 0.08 : 0.03)
                        border.width: editor.aiAssistant.panelVisible ? 1 : 0
                        border.color: Qt.alpha(theme.platinumAccent, 0.45)
                    }
                    Row {
                        id: aiToggleRow; anchors.centerIn: parent; spacing: 5
                        AppLineIcon {
                            anchors.verticalCenter: parent.verticalCenter; width: 14; height: 14; kind: "sparkle"
                            color: editor.aiAssistant.panelVisible ? theme.platinumAccent : theme.secondaryText
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("AI 助手")
                            font.family: theme.fontFamily; font.pointSize: 8.75; font.weight: Font.Medium
                            color: editor.aiAssistant.panelVisible ? theme.platinumAccent : theme.secondaryText
                        }
                    }
                    MouseArea {
                        id: aiToggleArea; anchors.fill: parent; hoverEnabled: true
                        enabled: !editor.isCropping
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: editor.aiAssistant.togglePanel()
                    }
                }
            }

            // Right toolbar group.
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4

                // Shortcuts cheatsheet.
                Item {
                    width: 30; height: 30; anchors.verticalCenter: parent.verticalCenter
                    opacity: editor.isCropping ? 0.35 : 1.0
                    Rectangle { anchors.fill: parent; radius: 15; color: Qt.alpha(theme.chrome, helpArea.pressed ? 0.12 : helpArea.containsMouse ? 0.07 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 16; height: 16; kind: "info"; color: theme.secondaryText }
                    MouseArea {
                        id: helpArea; anchors.fill: parent; hoverEnabled: true
                        enabled: !editor.isCropping
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: editor.requestShortcutCheatsheet()
                    }
                }

                // Appearance toggle (EditorAppearanceToggleButton.swift).
                Item {
                    objectName: "editor.appearance"
                    width: 30; height: 30; anchors.verticalCenter: parent.verticalCenter
                    Rectangle { anchors.fill: parent; radius: 15; color: Qt.alpha(theme.chrome, appArea.pressed ? 0.12 : appArea.containsMouse ? 0.07 : 0) }
                    AppLineIcon {
                        anchors.centerIn: parent; width: 16; height: 16
                        kind: theme.dark ? "moon" : "sun"
                        color: theme.secondaryText
                    }
                    MouseArea {
                        id: appArea; anchors.fill: parent; hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: editor.toggleAppearance(theme.dark)
                    }
                }

                // Settings.
                Item {
                    objectName: "editor.app-settings"
                    width: 30; height: 30; anchors.verticalCenter: parent.verticalCenter
                    Rectangle { anchors.fill: parent; radius: 15; color: Qt.alpha(theme.chrome, setArea.pressed ? 0.12 : setArea.containsMouse ? 0.07 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 16; height: 16; kind: "settings"; color: theme.secondaryText }
                    MouseArea {
                        id: setArea; anchors.fill: parent; hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: appShell.showSettings("")
                    }
                }

                // Delete project.
                Item {
                    objectName: "editor.project.delete"
                    width: 30; height: 30; anchors.verticalCenter: parent.verticalCenter
                    opacity: editor.isCropping || root.editingTitle ? 0.35 : 1.0
                    Rectangle { anchors.fill: parent; radius: 15; color: Qt.alpha(theme.chrome, delArea.pressed ? 0.12 : delArea.containsMouse ? 0.07 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 16; height: 16; kind: "trash"; color: theme.secondaryText }
                    MouseArea {
                        id: delArea; anchors.fill: parent; hoverEnabled: true
                        enabled: !editor.isCropping && !root.editingTitle
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: editor.deleteProject()
                    }
                }

                // Divider.
                Item {
                    width: 13; height: 30; anchors.verticalCenter: parent.verticalCenter
                    Rectangle { anchors.centerIn: parent; width: 1; height: 16; color: theme.hairline }
                }

                // Scene / style presets menu (EditorScenePresets.swift).
                EditorScenePresetMenu {
                    objectName: "editor.scene.presets"
                    anchors.verticalCenter: parent.verticalCenter
                }

                // Primary Export pill.
                Item {
                    id: exportBtn
                    objectName: "editor.export"
                    anchors.verticalCenter: parent.verticalCenter
                    height: 30
                    width: exportRow.implicitWidth + 28
                    opacity: editor.isCropping ? 0.4 : 1.0
                    scale: exportArea.pressed && !theme.reducesMotion ? 0.97 : 1.0
                    Behavior on scale { enabled: !theme.reducesMotion; NumberAnimation { duration: 120 } }
                    Rectangle {
                        anchors.fill: parent; radius: 15
                        color: theme.platinumAccent
                        opacity: exportArea.pressed ? 0.82 : 1.0
                    }
                    Rectangle {
                        anchors.fill: parent; radius: 15
                        color: Qt.alpha(theme.onAccent, exportArea.containsMouse && !exportArea.pressed ? 0.12 : 0)
                    }
                    Row {
                        id: exportRow
                        anchors.centerIn: parent
                        spacing: 6
                        AppLineIcon { width: 14; height: 14; anchors.verticalCenter: parent.verticalCenter; kind: "share"; color: theme.onAccent }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("导出")
                            font.family: theme.fontFamily
                            font.pointSize: 9.75
                            font.weight: Font.DemiBold
                            color: theme.onAccent
                        }
                    }
                    MouseArea {
                        id: exportArea; anchors.fill: parent; hoverEnabled: true
                        enabled: !editor.isCropping
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: editor.requestExport()
                    }
                }
            }
        }

        Rectangle { width: parent.width; height: 1; color: theme.hairline }

        // 2. Main workspace body: (Stage | Inspector) over Timeline dock.
        Item {
            id: bodyArea
            width: parent.width
            height: Math.max(parent.height - 47, 200)
            readonly property real timelineH: root.layout.timelineHeight
            readonly property real upperH: Math.max(height - timelineH - 1, 160)

            // Upper row: Optional Media Library drawer + Stage + Inspector column.
            Row {
                width: parent.width
                height: bodyArea.upperH
                spacing: 0

                readonly property real libW: editor.library.panelVisible ? 256 : 0
                readonly property real aiW: editor.aiAssistant.panelVisible ? 304 : 0

                EditorLibraryPanel {
                    id: libraryPanel
                    objectName: "editor.library.panel"
                    visible: editor.library.panelVisible
                    width: parent.libW
                    height: parent.height
                }

                EditorAiAssistantPanel {
                    id: aiAssistantPanel
                    objectName: "editor.ai.panel"
                    visible: editor.aiAssistant.panelVisible
                    width: parent.aiW
                    height: parent.height
                }

                // 2a. Preview stage.
                Item {
                    id: stage
                    width: Math.max(parent.width - parent.libW - parent.aiW - root.layout.inspectorWidth - 1, 240)
                    height: parent.height
                    clip: true

                    readonly property real stageInset: root.layout.stageInset
                    readonly property real hudReserve: root.layout.hudReserve
                    readonly property real ratio: Math.max(editor.stageAspectRatio, 0.01)
                    readonly property real availW: Math.max(width - stageInset * 2, 160)
                    readonly property real availH: Math.max(height - stageInset - hudReserve, 120)
                    readonly property real canvasW: Math.min(availW, availH * ratio)
                    readonly property real canvasH: canvasW / ratio

                    Rectangle { anchors.fill: parent; color: theme.canvas }
                    EditorStageDotsItem { anchors.fill: parent; dotColor: theme.stageDots }

                    // Clicking the empty dot field clears selection.
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            if (root.editingTitle) root.commitTitleEdit()
                            if (!editor.isCropping) editor.clearSelection()
                        }
                    }

                    // Centred monitor frame.
                    Item {
                        id: monitorFrame
                        width: Math.round(stage.canvasW)
                        height: Math.round(stage.canvasH)
                        x: Math.round((stage.width - width) / 2)
                        y: Math.round(stage.stageInset + Math.max(0, (stage.availH - height) / 2))

                        readonly property var cropSource: editor.fittedCropSourceRect(width, height)

                        onWidthChanged: editor.updatePreviewViewport(width, height, root.devicePixelRatio)
                        onHeightChanged: editor.updatePreviewViewport(width, height, root.devicePixelRatio)

                        // Static resting plate behind the GPU surface so sleep never exposes dots.
                        Rectangle {
                            anchors.fill: parent
                            radius: 10
                            gradient: Gradient {
                                GradientStop { position: 0.0; color: theme.panelRaised }
                                GradientStop { position: 1.0; color: theme.canvas }
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: if (!editor.isCropping) editor.selectCanvas()
                            }
                        }

                        // Live D3D11 shared preview surface.
                        PreviewSurfaceItem {
                            id: previewSurface
                            x: editor.isCropping ? Math.round(monitorFrame.cropSource.x) : 0
                            y: editor.isCropping ? Math.round(monitorFrame.cropSource.y) : 0
                            width: editor.isCropping ? Math.round(monitorFrame.cropSource.width) : parent.width
                            height: editor.isCropping ? Math.round(monitorFrame.cropSource.height) : parent.height
                            Component.onCompleted: {
                                editor.attachPreviewSurface(previewSurface)
                                editor.updatePreviewViewport(monitorFrame.width, monitorFrame.height, root.devicePixelRatio)
                            }
                            Component.onDestruction: editor.attachPreviewSurface(null)
                        }

                        // Direct canvas manipulation handles & quick controls (U3-E).
                        EditorCanvasOverlay {
                            anchors.fill: parent
                            z: 4
                        }

                        // Sleep resting cover (EditorCanvasRestingCover + EditorCanvasSleepPresentation).
                        Item {
                            id: sleepCover
                            anchors.fill: parent
                            opacity: editor.sleepCovered ? 1.0 : 0.0
                            visible: opacity > 0.001
                            Behavior on opacity {
                                enabled: !theme.reducesMotion
                                NumberAnimation {
                                    duration: 260
                                    easing.type: Easing.InOutQuad
                                    onRunningChanged: if (!running) editor.finishSleepCoverTransition(editor.sleepCovered)
                                }
                            }
                            onOpacityChanged: if (theme.reducesMotion) editor.finishSleepCoverTransition(editor.sleepCovered)

                            Rectangle {
                                anchors.fill: parent
                                radius: 10
                                gradient: Gradient {
                                    GradientStop { position: 0.0; color: theme.panelRaised }
                                    GradientStop { position: 1.0; color: theme.canvas }
                                }
                            }
                            Image {
                                anchors.fill: parent
                                visible: editor.hasRestingCover
                                source: editor.hasRestingCover ? "image://editor-resting/" + editor.restingCoverRevision : ""
                                fillMode: Image.PreserveAspectCrop
                                smooth: true
                            }
                            Rectangle {
                                anchors.fill: parent
                                radius: 10
                                color: Qt.alpha(theme.canvas, 0.5)
                            }
                            Rectangle {
                                anchors.centerIn: parent
                                height: 30
                                width: restRow.implicitWidth + 28
                                radius: 15
                                color: Qt.alpha(theme.base, 0.85)
                                border.width: 1
                                border.color: theme.islandOutline
                                Row {
                                    id: restRow
                                    anchors.centerIn: parent
                                    spacing: 6
                                    AppLineIcon { width: 11; height: 11; anchors.verticalCenter: parent.verticalCenter; kind: "pause"; color: theme.secondaryText }
                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: qsTr("预览已暂停")
                                        font.family: theme.fontFamily
                                        font.pointSize: 9
                                        font.weight: Font.Medium
                                        color: theme.secondaryText
                                    }
                                }
                            }
                        }

                        // Direct-manipulation crop overlay.
                        EditorCropOverlay {
                            anchors.fill: parent
                            visible: editor.isCropping
                            cropDraft: editor.cropDraft
                            sourceX: monitorFrame.cropSource.x
                            sourceY: monitorFrame.cropSource.y
                            sourceWidth: monitorFrame.cropSource.width
                            sourceHeight: monitorFrame.cropSource.height
                            onDragStarted: editor.beginCropDrag()
                            onMoved: (dx, dy) => editor.updateCropMove(dx, dy)
                            onResized: (handle, dx, dy) => editor.updateCropResize(handle, dx, dy)
                            onDragEnded: editor.endCropDrag()
                        }

                        // EditorConsoleHUDOverlay (EditorInspectorMotion.swift):
                        // 4 viewfinder corner brackets + bottom-left parameter capsule while adjusting inspector controls.
                        Item {
                            id: consoleHudOverlay
                            anchors.fill: parent
                            visible: opacity > 0.01
                            opacity: consoleHud.active ? 1.0 : 0.0
                            Behavior on opacity { enabled: !theme.reducesMotion; NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
                            property real inset: consoleHud.active ? 20 : 8
                            Behavior on inset { enabled: !theme.reducesMotion; NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }

                            Canvas {
                                id: hudBrackets
                                anchors.fill: parent
                                readonly property real curInset: consoleHudOverlay.inset
                                onCurInsetChanged: requestPaint()
                                onWidthChanged: requestPaint()
                                onHeightChanged: requestPaint()
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.clearRect(0, 0, width, height)
                                    const ins = curInset
                                    const arm = 14
                                    const r = 5
                                    ctx.strokeStyle = "rgba(255,255,255,0.92)"
                                    ctx.lineWidth = 2.2
                                    ctx.lineCap = "round"
                                    ctx.lineJoin = "round"
                                    // Top-left
                                    ctx.beginPath()
                                    ctx.moveTo(ins, ins + arm); ctx.lineTo(ins, ins + r)
                                    ctx.quadraticCurveTo(ins, ins, ins + r, ins); ctx.lineTo(ins + arm, ins)
                                    ctx.stroke()
                                    // Top-right
                                    ctx.beginPath()
                                    ctx.moveTo(width - ins - arm, ins); ctx.lineTo(width - ins - r, ins)
                                    ctx.quadraticCurveTo(width - ins, ins, width - ins, ins + r); ctx.lineTo(width - ins, ins + arm)
                                    ctx.stroke()
                                    // Bottom-left
                                    ctx.beginPath()
                                    ctx.moveTo(ins, height - ins - arm); ctx.lineTo(ins, height - ins - r)
                                    ctx.quadraticCurveTo(ins, height - ins, ins + r, height - ins); ctx.lineTo(ins + arm, height - ins)
                                    ctx.stroke()
                                    // Bottom-right
                                    ctx.beginPath()
                                    ctx.moveTo(width - ins - arm, height - ins); ctx.lineTo(width - ins - r, height - ins)
                                    ctx.quadraticCurveTo(width - ins, height - ins, width - ins, height - ins - r); ctx.lineTo(width - ins, height - ins - arm)
                                    ctx.stroke()
                                }
                            }

                            Rectangle {
                                anchors.left: parent.left
                                anchors.bottom: parent.bottom
                                anchors.leftMargin: consoleHudOverlay.inset + 4
                                anchors.bottomMargin: consoleHudOverlay.inset + 2
                                height: 28
                                width: hudPillRow.implicitWidth + 24
                                radius: 14
                                color: Qt.rgba(0, 0, 0, 0.58)
                                Row {
                                    id: hudPillRow
                                    anchors.centerIn: parent
                                    spacing: 7
                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: consoleHud.label
                                        font.family: theme.fontFamily
                                        font.pointSize: 9
                                        font.weight: Font.Medium
                                        color: Qt.rgba(1, 1, 1, 0.78)
                                    }
                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: consoleHud.value
                                        font.family: "Consolas"
                                        font.pointSize: 9
                                        font.weight: Font.DemiBold
                                        color: "#FFFFFF"
                                    }
                                }
                            }
                        }

                        // Monitor outer hairline.
                        Rectangle {
                            anchors.fill: parent
                            radius: 10
                            color: "transparent"
                            border.width: 1
                            border.color: Qt.alpha(theme.chrome, 0.08)
                        }

                        // Undo/Redo toast chip at top of monitor.
                        Rectangle {
                            visible: editor.undoToastId > 0
                            anchors.horizontalCenter: parent.horizontalCenter
                            y: 14
                            height: 30
                            width: toastRow.implicitWidth + 24
                            radius: 15
                            color: Qt.rgba(0, 0, 0, 0.62)
                            Row {
                                id: toastRow
                                anchors.centerIn: parent
                                spacing: 7
                                AppLineIcon {
                                    width: 13; height: 13
                                    anchors.verticalCenter: parent.verticalCenter
                                    kind: editor.undoToastIsRedo ? "redo" : "undo"
                                    color: "#FFFFFF"
                                }
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: qsTr(editor.undoToastIsRedo ? "重做" : "撤销")
                                    font.family: theme.fontFamily
                                    font.pointSize: 9
                                    font.weight: Font.DemiBold
                                    color: "#FFFFFF"
                                }
                                Text {
                                    visible: editor.undoToastActionName.length > 0
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: qsTr(editor.undoToastActionName)
                                    font.family: theme.fontFamily
                                    font.pointSize: 9
                                    color: Qt.rgba(1, 1, 1, 0.72)
                                }
                            }
                        }

                        // Preview preparation / failure status card.
                        Rectangle {
                            visible: editor.previewStatusVisible
                            anchors.centerIn: editor.previewStatusBlocking ? parent : undefined
                            anchors.top: editor.previewStatusBlocking ? undefined : parent.top
                            anchors.right: editor.previewStatusBlocking ? undefined : parent.right
                            anchors.margins: 14
                            width: Math.min(editor.previewStatusBlocking ? 320 : 280, parent.width - 28)
                            height: statusRow.implicitHeight + (editor.previewStatusBlocking ? 24 : 20)
                            radius: 11
                            color: theme.panelRaised
                            border.width: 1
                            border.color: Qt.alpha(theme.chrome, 0.08)

                            Row {
                                id: statusRow
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.leftMargin: 12; anchors.rightMargin: 12
                                spacing: 11

                                Rectangle {
                                    width: 32; height: 32; radius: 9
                                    anchors.verticalCenter: parent.verticalCenter
                                    color: Qt.alpha(editor.previewStatusShowsProgress ? theme.platinumAccent : theme.amberAccent,
                                                    editor.previewStatusShowsProgress ? 0.10 : 0.13)
                                    BusyIndicatorDots {
                                        visible: editor.previewStatusShowsProgress
                                        anchors.centerIn: parent
                                        color: theme.platinumAccent
                                    }
                                    AppLineIcon {
                                        visible: !editor.previewStatusShowsProgress
                                        anchors.centerIn: parent
                                        width: 16; height: 16
                                        kind: "warning"
                                        color: theme.amberAccent
                                    }
                                }

                                Column {
                                    width: parent.width - 43
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 3
                                    Text {
                                        width: parent.width
                                        text: qsTr(editor.previewStatusTitle)
                                        font.family: theme.fontFamily
                                        font.pointSize: 10
                                        font.weight: Font.Medium
                                        color: theme.primaryText
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        width: parent.width
                                        text: qsTr(editor.previewStatusDetail)
                                        font.family: theme.fontFamily
                                        font.pointSize: 8
                                        color: theme.secondaryText
                                        wrapMode: Text.WordWrap
                                        maximumLineCount: editor.previewStatusBlocking ? 3 : 2
                                    }
                                }
                            }
                        }
                    }

                    // Floating stage HUD capsule under the monitor.
                    Rectangle {
                        id: stageHud
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: Math.min(monitorFrame.y + monitorFrame.height + 16, stage.height - height - 12)
                        height: 44
                        width: hudRow.implicitWidth + 8
                        radius: 22
                        color: Qt.alpha(theme.base, 0.92)
                        border.width: 1
                        border.color: theme.islandOutline

                        Row {
                            id: hudRow
                            anchors.centerIn: parent
                            spacing: 2

                            // Crop mode controls.
                            Row {
                                visible: editor.isCropping
                                spacing: 4
                                anchors.verticalCenter: parent.verticalCenter

                                Rectangle {
                                    height: 30; radius: 15
                                    width: cropBadgeRow.implicitWidth + 20
                                    anchors.verticalCenter: parent.verticalCenter
                                    color: theme.selection
                                    Row {
                                        id: cropBadgeRow
                                        anchors.centerIn: parent
                                        spacing: 6
                                        AppLineIcon { width: 13; height: 13; anchors.verticalCenter: parent.verticalCenter; kind: "crop"; color: theme.primaryText }
                                        Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("裁切模式"); font.family: theme.fontFamily; font.pointSize: 8.5; font.weight: Font.DemiBold; color: theme.primaryText }
                                    }
                                }

                                // Reset / Cancel / Confirm crop buttons.
                                Item {
                                    height: 30; width: resetTxt.implicitWidth + 20; anchors.verticalCenter: parent.verticalCenter
                                    Rectangle { anchors.fill: parent; radius: 15; color: Qt.alpha(theme.chrome, resetArea.containsMouse ? 0.08 : 0) }
                                    Text { id: resetTxt; anchors.centerIn: parent; text: qsTr("清除裁切"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium; color: theme.secondaryText }
                                    MouseArea { id: resetArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: editor.resetCrop() }
                                }
                                Item {
                                    height: 30; width: cancelCropTxt.implicitWidth + 20; anchors.verticalCenter: parent.verticalCenter
                                    Rectangle { anchors.fill: parent; radius: 15; color: Qt.alpha(theme.chrome, cancelCropArea.containsMouse ? 0.08 : 0) }
                                    Text { id: cancelCropTxt; anchors.centerIn: parent; text: qsTr("取消"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium; color: theme.secondaryText }
                                    MouseArea { id: cancelCropArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: editor.discardCrop() }
                                }
                                Item {
                                    height: 30; width: confirmCropTxt.implicitWidth + 24; anchors.verticalCenter: parent.verticalCenter
                                    Rectangle { anchors.fill: parent; radius: 15; color: theme.platinumAccent; opacity: confirmCropArea.pressed ? 0.82 : 1.0 }
                                    Text { id: confirmCropTxt; anchors.centerIn: parent; text: qsTr("完成"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.DemiBold; color: theme.onAccent }
                                    MouseArea { id: confirmCropArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: editor.confirmCrop() }
                                }
                            }

                            // Standard canvas + transport controls.
                            Row {
                                visible: !editor.isCropping
                                spacing: 2
                                anchors.verticalCenter: parent.verticalCenter

                                EditorCanvasRatioSelector {
                                    anchors.verticalCenter: parent.verticalCenter
                                    ratioId: editor.canvasAspectRatio
                                    ratioLabel: editor.canvasAspectRatioLabel
                                    portrait: editor.canvasAspectIsPortrait
                                    customWidth: editor.canvasCustomWidth
                                    customHeight: editor.canvasCustomHeight
                                    onPresetSelected: id => editor.setAspectRatioPreset(id)
                                    onOrientationSelected: p => editor.setAspectOrientation(p)
                                    onCustomRatioApplied: (w, h) => editor.setCustomAspectRatio(w, h)
                                }

                                // Crop entry button.
                                Item {
                                    objectName: "editor.crop.begin"
                                    height: 30; width: cropEntryRow.implicitWidth + 20
                                    anchors.verticalCenter: parent.verticalCenter
                                    Rectangle { anchors.fill: parent; radius: 15; color: Qt.alpha(theme.chrome, cropBtnArea.pressed ? 0.12 : cropBtnArea.containsMouse ? 0.07 : 0) }
                                    Row {
                                        id: cropEntryRow; anchors.centerIn: parent; spacing: 6
                                        AppLineIcon { width: 14; height: 14; anchors.verticalCenter: parent.verticalCenter; kind: "crop"; color: theme.secondaryText }
                                        Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("裁切"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium; color: theme.secondaryText }
                                    }
                                    MouseArea { id: cropBtnArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: editor.beginCrop() }
                                }

                                // Add overlay (+) menu.
                                Item {
                                    id: addOverlayBtn
                                    property bool canPasteImage: false
                                    width: 30; height: 30; anchors.verticalCenter: parent.verticalCenter
                                    opacity: editor.outputDuration > 0 ? 1.0 : 0.35
                                    Rectangle { anchors.fill: parent; radius: 15; color: Qt.alpha(theme.chrome, addOverlayArea.pressed ? 0.12 : addOverlayMenu.opened ? 0.10 : addOverlayArea.containsMouse ? 0.07 : 0) }
                                    AppLineIcon { anchors.centerIn: parent; width: 16; height: 16; kind: "plus"; color: theme.secondaryText }
                                    MouseArea {
                                        id: addOverlayArea; anchors.fill: parent; hoverEnabled: true
                                        enabled: editor.outputDuration > 0
                                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                        onClicked: {
                                            if (addOverlayMenu.opened) {
                                                addOverlayMenu.close()
                                            } else {
                                                addOverlayBtn.canPasteImage = editor.canPasteOverlayImage()
                                                addOverlayMenu.open()
                                            }
                                        }
                                    }
                                    EditorActionMenu {
                                        id: addOverlayMenu
                                        x: -120; y: -height - 8
                                        title: "添加到画面"
                                        items: [
                                            { id: "mosaic", title: "柔化或突出", icon: "zoom" },
                                            { id: "animation", title: "动效标题卡片", icon: "sparkle" },
                                            { id: "subtitle", title: "添加字幕", icon: "list" },
                                            { id: "sticker", title: "导入贴图…", icon: "photoAdd" },
                                            { id: "paste", title: "粘贴图片", icon: "paste", enabled: addOverlayBtn.canPasteImage }
                                        ]
                                        onTriggered: id => {
                                            if (id === "mosaic") editor.addMosaicAtPlayhead()
                                            else if (id === "animation") editor.timeline.addAnimationAtPlayhead()
                                            else if (id === "subtitle") editor.timeline.addSubtitleAtPlayhead()
                                            else if (id === "sticker") stickerDialog.open()
                                            else if (id === "paste") editor.pasteOverlayImage()
                                        }
                                    }
                                }

                                // Preview options menu.
                                Item {
                                    id: previewOptBtn
                                    width: 30; height: 30; anchors.verticalCenter: parent.verticalCenter
                                    Rectangle { anchors.fill: parent; radius: 15; color: Qt.alpha(theme.chrome, prevOptArea.pressed ? 0.12 : previewOptMenu.opened ? 0.10 : prevOptArea.containsMouse ? 0.07 : 0) }
                                    AppLineIcon { anchors.centerIn: parent; width: 16; height: 16; kind: "sliders"; color: theme.secondaryText }
                                    MouseArea {
                                        id: prevOptArea; anchors.fill: parent; hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: previewOptMenu.opened ? previewOptMenu.close() : previewOptMenu.open()
                                    }
                                    EditorActionMenu {
                                        id: previewOptMenu
                                        x: -120; y: -height - 8
                                        title: "预览选项"
                                        items: [
                                            { id: "full", title: editor.previewFullLabel, detail: editor.previewFullDetail, isOn: editor.previewResolutionMode === "full" },
                                            { id: "low", title: editor.previewLowLabel, detail: editor.previewLowDetail, isOn: editor.previewResolutionMode === "low" }
                                        ]
                                        onTriggered: id => editor.setPreviewResolutionMode(id)
                                    }
                                }

                                // Divider.
                                Item {
                                    width: 13; height: 30; anchors.verticalCenter: parent.verticalCenter
                                    Rectangle { anchors.centerIn: parent; width: 1; height: 16; color: theme.hairline }
                                }

                                // Transport: Prev frame / Play-Pause / Next frame / Timecode.
                                Item {
                                    width: 32; height: 32; anchors.verticalCenter: parent.verticalCenter
                                    Rectangle { anchors.fill: parent; radius: 16; color: Qt.alpha(theme.chrome, prevFrameArea.pressed ? 0.12 : prevFrameArea.containsMouse ? 0.07 : 0) }
                                    AppLineIcon { anchors.centerIn: parent; width: 15; height: 15; kind: "previousFrame"; color: theme.secondaryText }
                                    MouseArea { id: prevFrameArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: editor.stepFrames(-1) }
                                }

                                Item {
                                    objectName: "editor.transport.play"
                                    width: 36; height: 36; anchors.verticalCenter: parent.verticalCenter
                                    opacity: editor.canPlay ? 1.0 : 0.4
                                    scale: playArea.pressed && editor.canPlay && !theme.reducesMotion ? 0.94 : 1.0
                                    Behavior on scale { enabled: !theme.reducesMotion; NumberAnimation { duration: 110 } }
                                    Rectangle { anchors.fill: parent; radius: 18; color: theme.platinumAccent }
                                    AppLineIcon {
                                        anchors.centerIn: parent; width: 15; height: 15
                                        kind: editor.isPlaying ? "pause" : "play"
                                        color: theme.onAccent
                                    }
                                    MouseArea {
                                        id: playArea; anchors.fill: parent; hoverEnabled: true
                                        enabled: editor.canPlay
                                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                        onClicked: editor.togglePlayback()
                                    }
                                }

                                Item {
                                    width: 32; height: 32; anchors.verticalCenter: parent.verticalCenter
                                    Rectangle { anchors.fill: parent; radius: 16; color: Qt.alpha(theme.chrome, nextFrameArea.pressed ? 0.12 : nextFrameArea.containsMouse ? 0.07 : 0) }
                                    AppLineIcon { anchors.centerIn: parent; width: 15; height: 15; kind: "nextFrame"; color: theme.secondaryText }
                                    MouseArea { id: nextFrameArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: editor.stepFrames(1) }
                                }

                                Row {
                                    anchors.verticalCenter: parent.verticalCenter
                                    leftPadding: 4; rightPadding: 10
                                    spacing: 5
                                    property bool editingTime: false
                                    function parseJumpTimestamp(raw) {
                                        var s = String(raw || "").trim().replace(/：/g, ":")
                                        if (s.length === 0) return NaN
                                        var parts = s.split(":")
                                        if (parts.length === 1) {
                                            var v = Number(parts[0])
                                            return isFinite(v) ? v : NaN
                                        }
                                        if (parts.length === 2) {
                                            var m = Number(parts[0]), sec = Number(parts[1])
                                            return (isFinite(m) && isFinite(sec)) ? (m * 60.0 + sec) : NaN
                                        }
                                        if (parts.length === 3) {
                                            var h = Number(parts[0]), mm = Number(parts[1]), ss = Number(parts[2])
                                            return (isFinite(h) && isFinite(mm) && isFinite(ss)) ? (h * 3600.0 + mm * 60.0 + ss) : NaN
                                        }
                                        return NaN
                                    }
                                    Rectangle {
                                        id: timeJumpBox
                                        width: 72; height: 22; radius: 6
                                        anchors.verticalCenter: parent.verticalCenter
                                        color: parent.editingTime
                                            ? Qt.alpha(theme.platinumAccent, 0.16)
                                            : Qt.alpha(theme.chrome, timeJumpMa.containsMouse ? 0.10 : 0.0)
                                        border.width: parent.editingTime ? 1 : 0
                                        border.color: Qt.alpha(theme.platinumAccent, 0.55)
                                        Text {
                                            anchors.fill: parent
                                            anchors.rightMargin: 4
                                            visible: !parent.parent.editingTime
                                            horizontalAlignment: Text.AlignRight
                                            verticalAlignment: Text.AlignVCenter
                                            text: editor.currentTimeText
                                            font.family: "Consolas"
                                            font.pointSize: 10
                                            font.weight: Font.DemiBold
                                            color: theme.primaryText
                                        }
                                        MouseArea {
                                            id: timeJumpMa
                                            anchors.fill: parent
                                            visible: !parent.parent.editingTime
                                            hoverEnabled: true
                                            cursorShape: Qt.IBeamCursor
                                            onClicked: {
                                                parent.parent.editingTime = true
                                                timeJumpInput.text = editor.currentTimeText
                                                timeJumpInput.forceActiveFocus()
                                                timeJumpInput.selectAll()
                                            }
                                        }
                                        TextInput {
                                            id: timeJumpInput
                                            anchors.fill: parent
                                            anchors.leftMargin: 4; anchors.rightMargin: 4
                                            visible: parent.parent.editingTime
                                            horizontalAlignment: Text.AlignRight
                                            verticalAlignment: Text.AlignVCenter
                                            font.family: "Consolas"
                                            font.pointSize: 10
                                            font.weight: Font.DemiBold
                                            color: theme.primaryText
                                            selectionColor: Qt.alpha(theme.platinumAccent, 0.45)
                                            selectByMouse: true
                                            clip: true
                                            onAccepted: {
                                                var parsed = parent.parent.parseJumpTimestamp(text)
                                                parent.parent.editingTime = false
                                                focus = false
                                                if (isFinite(parsed) && parsed >= 0)
                                                    editor.seekTo(parsed)
                                            }
                                            Keys.onEscapePressed: {
                                                parent.parent.editingTime = false
                                                focus = false
                                            }
                                            onActiveFocusChanged: {
                                                if (!activeFocus && parent.parent.editingTime)
                                                    parent.parent.editingTime = false
                                            }
                                        }
                                        ToolTipText {
                                            hovered: timeJumpMa.containsMouse && !parent.parent.editingTime
                                            text: qsTr("点击输入目标时刻精确跳转（如 01:30 或 90.5，回车确认）")
                                        }
                                    }
                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: "/ " + editor.durationText
                                        font.family: "Consolas"
                                        font.pointSize: 10
                                        color: theme.tertiaryText
                                    }
                                }

                                Rectangle {
                                    width: 1; height: 16; anchors.verticalCenter: parent.verticalCenter
                                    color: theme.hairline
                                }

                                // Independent monitor playback speed pill (0.5x – 2.0x; preview-only).
                                Rectangle {
                                    width: speedLbl.implicitWidth + 14; height: 24; radius: 12
                                    anchors.verticalCenter: parent.verticalCenter
                                    color: Math.abs((editor.monitorPlaybackRate || 1.0) - 1.0) > 0.01
                                        ? Qt.alpha(theme.platinumAccent, 0.22)
                                        : Qt.alpha(theme.chrome, speedMa.containsMouse ? 0.10 : 0.04)
                                    border.width: 1
                                    border.color: Math.abs((editor.monitorPlaybackRate || 1.0) - 1.0) > 0.01
                                        ? Qt.alpha(theme.platinumAccent, 0.50)
                                        : Qt.alpha(theme.chrome, 0.08)
                                    Text {
                                        id: speedLbl
                                        anchors.centerIn: parent
                                        text: Number(editor.monitorPlaybackRate || 1.0).toFixed(
                                            Math.abs((editor.monitorPlaybackRate || 1.0) % 1) < 0.01 ? 0
                                            : Math.abs(((editor.monitorPlaybackRate || 1.0) * 10) % 1) < 0.01 ? 1 : 2) + "×"
                                        font.family: "Consolas"; font.pointSize: 8.5; font.weight: Font.DemiBold
                                        color: Math.abs((editor.monitorPlaybackRate || 1.0) - 1.0) > 0.01
                                            ? theme.platinumAccent : theme.secondaryText
                                    }
                                    MouseArea {
                                        id: speedMa; anchors.fill: parent; hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: editor.cycleMonitorPlaybackRate()
                                    }
                                    ToolTipText { hovered: speedMa.containsMouse; text: qsTr("监视器预览倍速（仅影响预览，不影响导出）") }
                                }

                                // Independent monitor loop playback toggle.
                                Rectangle {
                                    width: 26; height: 24; radius: 12
                                    anchors.verticalCenter: parent.verticalCenter
                                    color: editor.loopPlaybackEnabled
                                        ? Qt.alpha(theme.platinumAccent, 0.22)
                                        : Qt.alpha(theme.chrome, loopMa.containsMouse ? 0.10 : 0.04)
                                    border.width: 1
                                    border.color: editor.loopPlaybackEnabled
                                        ? Qt.alpha(theme.platinumAccent, 0.50)
                                        : Qt.alpha(theme.chrome, 0.08)
                                    Text {
                                        anchors.centerIn: parent
                                        text: "↻"
                                        font.family: theme.fontFamily; font.pointSize: 10.5; font.weight: Font.DemiBold
                                        color: editor.loopPlaybackEnabled ? theme.platinumAccent : theme.secondaryText
                                    }
                                    MouseArea {
                                        id: loopMa; anchors.fill: parent; hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: editor.toggleLoopPlayback()
                                    }
                                    ToolTipText { hovered: loopMa.containsMouse; text: editor.loopPlaybackEnabled ? qsTr("循环播放：开") : qsTr("循环播放：关") }
                                }

                                // Timeline seek auto-play toggle: auto-play on timeline click vs pause.
                                Rectangle {
                                    width: seekPlayLbl.implicitWidth + 14; height: 24; radius: 12
                                    anchors.verticalCenter: parent.verticalCenter
                                    color: editor.seekAutoPlayEnabled
                                        ? Qt.alpha(theme.platinumAccent, 0.22)
                                        : Qt.alpha(theme.chrome, seekPlayMa.containsMouse ? 0.10 : 0.04)
                                    border.width: 1
                                    border.color: editor.seekAutoPlayEnabled
                                        ? Qt.alpha(theme.platinumAccent, 0.50)
                                        : Qt.alpha(theme.chrome, 0.08)
                                    Text {
                                        id: seekPlayLbl
                                        anchors.centerIn: parent
                                        text: qsTr("点播")
                                        font.family: theme.fontFamily; font.pointSize: 8.5; font.weight: Font.DemiBold
                                        color: editor.seekAutoPlayEnabled ? theme.platinumAccent : theme.secondaryText
                                    }
                                    MouseArea {
                                        id: seekPlayMa; anchors.fill: parent; hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: editor.toggleSeekAutoPlay()
                                    }
                                    ToolTipText {
                                        hovered: seekPlayMa.containsMouse
                                        text: editor.seekAutoPlayEnabled
                                            ? qsTr("点选时间自动播放：开（点击时间轴后自动开播）")
                                            : qsTr("点选时间自动播放：关（点击时间轴后保持暂停）")
                                    }
                                }
                            }
                        }
                    }
                }

                Rectangle { width: 1; height: parent.height; color: theme.hairline }

                // 2b. Right inspector column (340 pt).
                Rectangle {
                    id: inspectorColumn
                    width: root.layout.inspectorWidth
                    height: parent.height
                    color: theme.base

                    Column {
                        anchors.fill: parent
                        spacing: 0

                        EditorInspectorTabBar {
                            id: inspectorTabBar
                            width: parent.width
                            selectedTab: editor.selectedInspector
                            tabs: editor.inspectorTabs
                            cropping: editor.isCropping
                            onTabSelected: id => editor.selectInspector(id)
                        }

                        Rectangle { width: parent.width; height: 1; color: theme.hairline }

                        // Full right inspector view (U3-C: 6 task pages, crop, segment, mosaic, sticker).
                        EditorInspectorView {
                            id: inspectorPanel
                            width: parent.width
                            height: Math.max(parent.height - 61, 80)
                        }
                    }
                }
            }

            Rectangle {
                y: bodyArea.upperH
                width: parent.width
                height: 1
                color: timelineSplitterMa.containsMouse || timelineSplitterMa.pressed ? theme.platinumAccent : theme.hairline
                z: 10
                MouseArea {
                    id: timelineSplitterMa
                    x: 0; y: -3; width: parent.width; height: 7
                    hoverEnabled: true
                    cursorShape: Qt.SplitVCursor
                    property real startY: 0
                    property real startH: 0
                    onPressed: mouse => {
                        const g = mapToItem(bodyArea, mouse.x, mouse.y)
                        startY = g.y
                        startH = bodyArea.timelineH
                    }
                    onPositionChanged: mouse => {
                        if (!pressed) return
                        const g = mapToItem(bodyArea, mouse.x, mouse.y)
                        const maxH = Math.max(bodyArea.height - 180, 170)
                        root.preferredTimelineHeight = Math.min(Math.max(startH + (startY - g.y), 170), maxH)
                    }
                }
            }

            // 2c. Full multi-track timeline dock (U3-B).
            EditorTimelineView {
                id: timelineDock
                y: bodyArea.upperH + 1
                width: parent.width
                height: bodyArea.timelineH
                opacity: editor.isCropping ? 0.45 : 1.0
                enabled: !editor.isCropping
            }
        }
    }

    // Empty-editor landing card: lets users open the studio directly, drag & drop
    // external videos or .dogsc projects, or jump straight into recent projects.
    Rectangle {
        id: emptyLanding
        visible: !editor.open && !editor.opening
        anchors.fill: parent
        anchors.topMargin: 47
        z: 15
        color: theme.canvas

        EditorStageDotsItem {
            anchors.fill: parent
            dotColor: theme.stageDots
        }

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(520, parent.width - 64)
            height: landingCol.implicitHeight + 56
            radius: 18
            color: theme.panelRaised
            border.width: 1
            border.color: windowDropArea.containsDrag ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.14)

            Column {
                id: landingCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.margins: 32
                spacing: 16

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 56; height: 56; radius: 16
                    color: Qt.alpha(theme.platinumAccent, 0.14)
                    border.width: 1; border.color: Qt.alpha(theme.platinumAccent, 0.35)
                    AppLineIcon {
                        visible: !editor.isMediaExchangeRunning
                        anchors.centerIn: parent
                        width: 24; height: 24
                        kind: "film"
                        color: theme.platinumAccent
                    }
                    BusyIndicatorDots {
                        visible: editor.isMediaExchangeRunning
                        anchors.centerIn: parent
                        color: theme.platinumAccent
                    }
                }

                Column {
                    width: parent.width
                    spacing: 6
                    Text {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        text: editor.isMediaExchangeRunning
                            ? qsTr("正在导入视频并创建项目…")
                            : qsTr("拖入视频文件或 .dogsc 项目开始编辑")
                        font.family: theme.fontFamily
                        font.pointSize: 13
                        font.weight: Font.DemiBold
                        color: theme.primaryText
                        wrapMode: Text.WordWrap
                    }
                    Text {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        text: editor.isMediaExchangeRunning
                            ? qsTr("正在复制视频素材并准备预览，请稍候")
                            : qsTr("支持 MP4、MOV、M4V、MKV、WebM、AVI 直接导入为项目，也可打开已有录制项目")
                        font.family: theme.fontFamily
                        font.pointSize: 9
                        color: theme.secondaryText
                        wrapMode: Text.WordWrap
                    }
                }

                Row {
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: 10
                    opacity: editor.isMediaExchangeRunning ? 0.45 : 1.0
                    enabled: !editor.isMediaExchangeRunning

                    Rectangle {
                        width: importBtnRow.implicitWidth + 28
                        height: 36; radius: 10
                        color: importBtnArea.pressed ? Qt.alpha(theme.platinumAccent, 0.85) : theme.platinumAccent
                        Row {
                            id: importBtnRow
                            anchors.centerIn: parent
                            spacing: 7
                            AppLineIcon { width: 14; height: 14; anchors.verticalCenter: parent.verticalCenter; kind: "film"; color: theme.onAccent }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: qsTr("导入视频…")
                                font.family: theme.fontFamily
                                font.pointSize: 9.5
                                font.weight: Font.DemiBold
                                color: theme.onAccent
                            }
                        }
                        MouseArea {
                            id: importBtnArea
                            anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                            onClicked: importVideoDialog.open()
                        }
                    }

                    Rectangle {
                        width: openBtnRow.implicitWidth + 28
                        height: 36; radius: 10
                        color: Qt.alpha(theme.chrome, openBtnArea.pressed ? 0.14 : openBtnArea.containsMouse ? 0.10 : 0.06)
                        border.width: 1; border.color: Qt.alpha(theme.chrome, 0.12)
                        Row {
                            id: openBtnRow
                            anchors.centerIn: parent
                            spacing: 7
                            AppLineIcon { width: 14; height: 14; anchors.verticalCenter: parent.verticalCenter; kind: "folder"; color: theme.primaryText }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: qsTr("打开项目…")
                                font.family: theme.fontFamily
                                font.pointSize: 9.5
                                font.weight: Font.Medium
                                color: theme.primaryText
                            }
                        }
                        MouseArea {
                            id: openBtnArea
                            anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                            onClicked: openProjectDialog.open()
                        }
                    }
                }

                Column {
                    visible: (editor.recentProjects || []).length > 0
                    width: parent.width
                    spacing: 6
                    Rectangle { width: parent.width; height: 1; color: theme.hairline }
                    Text {
                        text: qsTr("最近项目")
                        font.family: theme.fontFamily
                        font.pointSize: 8.5
                        font.weight: Font.Medium
                        color: theme.tertiaryText
                    }
                    Repeater {
                        model: (editor.recentProjects || []).slice(0, 4)
                        delegate: Rectangle {
                            required property var modelData
                            width: parent.width; height: 34; radius: 8
                            color: Qt.alpha(theme.chrome, recItemArea.pressed ? 0.12 : recItemArea.containsMouse ? 0.08 : 0.03)
                            Row {
                                anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10
                                spacing: 8
                                AppLineIcon { width: 14; height: 14; anchors.verticalCenter: parent.verticalCenter; kind: "film"; color: theme.secondaryText }
                                Text {
                                    width: parent.width - 28
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.title || ""
                                    elide: Text.ElideMiddle
                                    font.family: theme.fontFamily
                                    font.pointSize: 9.25
                                    color: theme.primaryText
                                }
                            }
                            MouseArea {
                                id: recItemArea
                                anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                onClicked: editor.openProject(modelData.path)
                            }
                        }
                    }
                }
            }
        }
    }

    // Window-wide drag-and-drop handler for videos, .dogsc projects and sticker images.
    DropArea {
        id: windowDropArea
        anchors.fill: parent
        z: 30
        onEntered: drag => {
            if (drag.hasUrls) drag.acceptProposedAction()
            else drag.accepted = false
        }
        onDropped: drop => {
            if (drop.hasUrls) {
                drop.acceptProposedAction()
                editor.handleDroppedUrls(drop.urls)
            }
        }
        Rectangle {
            visible: windowDropArea.containsDrag
            anchors.fill: parent
            anchors.margins: 12
            radius: 14
            color: Qt.alpha(theme.platinumAccent, 0.10)
            border.width: 2
            border.color: theme.platinumAccent
            Rectangle {
                anchors.centerIn: parent
                height: 40; width: dropHintRow.implicitWidth + 32; radius: 20
                color: Qt.rgba(0, 0, 0, 0.78)
                Row {
                    id: dropHintRow
                    anchors.centerIn: parent
                    spacing: 8
                    AppLineIcon { width: 16; height: 16; anchors.verticalCenter: parent.verticalCenter; kind: "film"; color: "#FFFFFF" }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: editor.open
                            ? qsTr("松开以导入视频 / 打开项目 / 添加贴图")
                            : qsTr("松开以导入视频或打开项目")
                        font.family: theme.fontFamily
                        font.pointSize: 10
                        font.weight: Font.Medium
                        color: "#FFFFFF"
                    }
                }
            }
        }
    }

    // Floating top-right transient notice (EditorTransientNotice.swift).
    EditorTransientNotice {
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.topMargin: 58
        anchors.rightMargin: 12
        z: 20
        title: editor.noticeTitle
        detail: editor.noticeDetail
        lifetime: editor.noticeLifetime
        revision: Number(editor.errorRevision)
        onDismissed: editor.clearError()
    }

    function openSelectivePastePopup() {
        if (!editor.timeline.canPasteAttributes)
            return
        const attrs = editor.timeline.availablePasteAttributes()
        if (!attrs || attrs.length <= 1) {
            editor.timeline.pasteAttributesToSelection()
            return
        }
        selectivePastePopup.attributes = attrs
        let keys = []
        for (let i = 0; i < attrs.length; ++i)
            keys.push(attrs[i].key)
        selectivePastePopup.selectedKeys = keys
        selectivePastePopup.open()
    }

    // Compact bottom-left recorder bar toggle (keeps current editor project open).
    Rectangle {
        id: bottomLeftRecorderToggle
        visible: editor.open && !editor.isCropping
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.leftMargin: 10
        anchors.bottomMargin: 8
        z: 22
        height: 26
        width: bottomLeftRecorderRow.implicitWidth + 16
        radius: 13
        color: bottomLeftRecorderMa.containsMouse ? theme.raisedSurface : theme.panelRaised
        border.width: 1
        border.color: theme.hairline
        Row {
            id: bottomLeftRecorderRow
            anchors.centerIn: parent
            spacing: 6
            Rectangle {
                width: 8
                height: 8
                radius: 4
                anchors.verticalCenter: parent.verticalCenter
                color: "#E5484D"
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("录制")
                font.family: theme.fontFamily
                font.pixelSize: 11
                font.weight: Font.Medium
                color: theme.ink
            }
        }
        MouseArea {
            id: bottomLeftRecorderMa
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: editor.toggleRecorderBar()
        }
        ToolTipText { hovered: bottomLeftRecorderMa.containsMouse; text: qsTr("显示或隐藏录制条（保留当前编辑项目）") }
    }

    // Selective attribute paste dialog (Ctrl+Shift+V / Ctrl+Alt+V).
    Popup {
        id: selectivePastePopup
        property var attributes: []
        property var selectedKeys: []
        x: Math.round((root.width - width) / 2)
        y: Math.round((root.height - height) / 2)
        width: 280
        padding: 14
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle {
            radius: 12
            color: theme.base
            border.width: 1
            border.color: theme.hairline
        }
        function toggleKey(k) {
            const next = selectedKeys.slice()
            const idx = next.indexOf(k)
            if (idx >= 0) next.splice(idx, 1)
            else next.push(k)
            selectedKeys = next
        }
        contentItem: Column {
            spacing: 10
            Text {
                text: qsTr("选择要粘贴的属性")
                font.family: theme.fontFamily
                font.pixelSize: 13
                font.weight: Font.DemiBold
                color: theme.ink
            }
            Column {
                width: parent.width
                spacing: 6
                Repeater {
                    model: selectivePastePopup.attributes
                    delegate: Rectangle {
                        required property var modelData
                        readonly property bool checked: selectivePastePopup.selectedKeys.indexOf(modelData.key) >= 0
                        width: parent.width
                        height: 30
                        radius: 7
                        color: attrRowMa.containsMouse ? theme.raisedSurface : theme.panelRaised
                        border.width: 1
                        border.color: checked ? theme.platinumAccent : theme.hairline
                        Row {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            spacing: 8
                            Rectangle {
                                width: 14
                                height: 14
                                radius: 4
                                anchors.verticalCenter: parent.verticalCenter
                                color: checked ? theme.platinumAccent : "transparent"
                                border.width: 1
                                border.color: checked ? theme.platinumAccent : theme.muted
                                Text {
                                    visible: checked
                                    anchors.centerIn: parent
                                    text: "✓"
                                    font.pixelSize: 10
                                    font.weight: Font.Bold
                                    color: "#FFFFFF"
                                }
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: qsTr(modelData.label)
                                font.family: theme.fontFamily
                                font.pixelSize: 12
                                color: theme.ink
                            }
                        }
                        MouseArea {
                            id: attrRowMa
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: selectivePastePopup.toggleKey(modelData.key)
                        }
                    }
                }
            }
            Row {
                width: parent.width
                spacing: 8
                Rectangle {
                    height: 28
                    width: 56
                    radius: 7
                    color: selectAllMa.containsMouse ? theme.raisedSurface : theme.panelRaised
                    border.width: 1
                    border.color: theme.hairline
                    Text {
                        anchors.centerIn: parent
                        text: qsTr("全选")
                        font.family: theme.fontFamily
                        font.pixelSize: 11
                        color: theme.ink
                    }
                    MouseArea {
                        id: selectAllMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            let all = []
                            for (let i = 0; i < selectivePastePopup.attributes.length; ++i)
                                all.push(selectivePastePopup.attributes[i].key)
                            selectivePastePopup.selectedKeys = all
                        }
                    }
                }
                Item { width: parent.width - 196; height: 1 }
                Rectangle {
                    height: 28
                    width: 56
                    radius: 7
                    color: cancelPasteMa.containsMouse ? theme.raisedSurface : theme.panelRaised
                    border.width: 1
                    border.color: theme.hairline
                    Text {
                        anchors.centerIn: parent
                        text: qsTr("取消")
                        font.family: theme.fontFamily
                        font.pixelSize: 11
                        color: theme.muted
                    }
                    MouseArea {
                        id: cancelPasteMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: selectivePastePopup.close()
                    }
                }
                Rectangle {
                    height: 28
                    width: 68
                    radius: 7
                    opacity: selectivePastePopup.selectedKeys.length > 0 ? 1.0 : 0.45
                    color: theme.platinumAccent
                    Text {
                        anchors.centerIn: parent
                        text: qsTr("粘贴属性")
                        font.family: theme.fontFamily
                        font.pixelSize: 11
                        font.weight: Font.Medium
                        color: "#FFFFFF"
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: selectivePastePopup.selectedKeys.length > 0
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            editor.timeline.pasteSelectedAttributesToSelection(selectivePastePopup.selectedKeys)
                            selectivePastePopup.close()
                        }
                    }
                }
            }
        }
    }

    EditorShortcutCheatsheet {
        id: shortcutSheet
    }

    EditorExportSheet {
        id: exportSheet
    }

    FirstUseTourOverlay {
        id: editorTourOverlay
        tour: editor.tour
        targetItems: ({
            "editor.tools": inspectorTabBar,
            "editor.inspector": inspectorPanel,
            "editor.timeline": timelineDock,
            "editor.export": exportBtn
        })
    }
}
