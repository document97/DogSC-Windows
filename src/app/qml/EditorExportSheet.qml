import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import DogSC

// EditorExportViews.swift: modal export sheet (820 pt wide) wired to
// VideoExporter via editor.exporter.
Item {
    id: root
    readonly property var exp: editor.exporter
    property bool editingName: false
    property string nameDraft: ""

    anchors.fill: parent
    visible: exp.open
    z: 30
    onVisibleChanged: if (!visible) editingName = false

    FolderDialog {
        id: exportFolderDialog
        title: qsTr("选择导出文件夹")
        acceptLabel: qsTr("选择")
        onAccepted: exp.setOutputDirectoryUrl(selectedFolder)
    }

    // Dimmed backdrop (dismissible when not exporting).
    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, 0.48)
        MouseArea {
            anchors.fill: parent
            onClicked: if (!exp.isExporting) exp.closeSheet()
        }
    }

    // Center modal sheet.
    Rectangle {
        id: sheet
        objectName: "editor.export.sheet"
        anchors.centerIn: parent
        width: Math.min(820, parent.width - 40)
        height: Math.min(sheetCol.implicitHeight, parent.height - 40)
        radius: 18
        color: theme.panelSurface
        border.width: 1
        border.color: theme.hairline

        MouseArea { anchors.fill: parent } // swallow clicks inside card

        Column {
            id: sheetCol
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: 0

            // 1. Header
            Item {
                width: parent.width
                height: 58
                Row {
                    anchors.left: parent.left
                    anchors.leftMargin: 24
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 10
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: exp.isRangeScope ? qsTr("导出选区") : qsTr("导出作品")
                        font.family: theme.fontFamily
                        font.pointSize: 13
                        font.weight: Font.DemiBold
                        color: theme.primaryText
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: editor.projectTitle
                        font.family: theme.fontFamily
                        font.pointSize: 9.25
                        color: theme.tertiaryText
                        elide: Text.ElideMiddle
                        width: Math.min(implicitWidth, 380)
                    }
                }
                Rectangle {
                    anchors.right: parent.right
                    anchors.rightMargin: 20
                    anchors.verticalCenter: parent.verticalCenter
                    width: 28; height: 28; radius: 14
                    color: Qt.alpha(theme.chrome, closeMa.containsMouse && !exp.isExporting ? 0.12 : 0.05)
                    opacity: exp.isExporting ? 0.35 : 1.0
                    AppLineIcon { anchors.centerIn: parent; width: 12; height: 12; kind: "close"; color: theme.secondaryText }
                    MouseArea {
                        id: closeMa; anchors.fill: parent; enabled: !exp.isExporting; hoverEnabled: true
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: exp.closeSheet()
                    }
                }
            }

            // 2. Two-column content
            Item {
                width: parent.width
                height: Math.max(leftCol.implicitHeight, rightCard.implicitHeight) + 12

                // Left column: destination, output kind, video specs
                Column {
                    id: leftCol
                    x: 24
                    width: Math.min(380, Math.round((parent.width - 64) * 0.52))
                    spacing: 14

                    // Destination card
                    Column {
                        width: parent.width; spacing: 6
                        Text { text: qsTr("文件"); font.family: theme.fontFamily; font.pointSize: 8.75; font.weight: Font.Medium; color: theme.tertiaryText }
                        Rectangle {
                            width: parent.width; height: 78; radius: 12; color: theme.cardFill
                            Column {
                                anchors.fill: parent; anchors.margins: 4; spacing: 2
                                // Filename row
                                Rectangle {
                                    width: parent.width; height: 34; radius: 8
                                    color: root.editingName ? Qt.alpha(theme.chrome, 0.07) : Qt.alpha(theme.chrome, nameMa.containsMouse ? 0.05 : 0)
                                    Row {
                                        anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10; spacing: 6
                                        TextInput {
                                            id: fileNameInput
                                            visible: root.editingName
                                            width: parent.width - 48; height: parent.height
                                            verticalAlignment: TextInput.AlignVCenter
                                            text: root.nameDraft
                                            onTextEdited: root.nameDraft = text
                                            font.family: theme.fontFamily; font.pointSize: 9.5; color: theme.primaryText
                                            selectByMouse: true
                                            onAccepted: {
                                                if (exp.setOutputBaseName(root.nameDraft))
                                                    root.editingName = false
                                            }
                                            onEditingFinished: {
                                                if (root.editingName && exp.setOutputBaseName(root.nameDraft))
                                                    root.editingName = false
                                            }
                                        }
                                        Text {
                                            visible: !root.editingName
                                            width: parent.width - 60; anchors.verticalCenter: parent.verticalCenter
                                            text: exp.outputBaseName
                                            font.family: theme.fontFamily; font.pointSize: 9.5; font.weight: Font.Medium; color: theme.primaryText
                                            elide: Text.ElideMiddle
                                        }
                                        Text {
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: "." + exp.fileExtension
                                            font.family: "Consolas"; font.pointSize: 8.75; color: theme.tertiaryText
                                        }
                                        AppLineIcon {
                                            visible: !root.editingName
                                            width: 12; height: 12; anchors.verticalCenter: parent.verticalCenter
                                            kind: "pencil"; color: theme.tertiaryText
                                        }
                                    }
                                    MouseArea {
                                        id: nameMa; anchors.fill: parent; visible: !root.editingName
                                        enabled: !exp.isExporting; hoverEnabled: true
                                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                        onClicked: {
                                            root.nameDraft = exp.outputBaseName
                                            fileNameInput.text = root.nameDraft
                                            root.editingName = true
                                            fileNameInput.forceActiveFocus()
                                            fileNameInput.selectAll()
                                        }
                                    }
                                }
                                // Folder row
                                Row {
                                    width: parent.width; height: 34; spacing: 6
                                    Rectangle {
                                        width: parent.width - openExportDirBtn.width - 6; height: 34; radius: 8
                                        color: Qt.alpha(theme.chrome, dirMa.containsMouse && !exp.isExporting ? 0.06 : 0)
                                        Row {
                                            anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10; spacing: 8
                                            AppLineIcon { width: 13; height: 13; anchors.verticalCenter: parent.verticalCenter; kind: "folder"; color: theme.secondaryText }
                                            Text {
                                                width: parent.width - 36; anchors.verticalCenter: parent.verticalCenter
                                                text: exp.outputDirectory.length > 0 ? exp.outputDirectory : qsTr("选择保存位置")
                                                font.family: theme.fontFamily; font.pointSize: 8.75; color: theme.secondaryText
                                                elide: Text.ElideMiddle
                                            }
                                            AppLineIcon { width: 10; height: 10; anchors.verticalCenter: parent.verticalCenter; kind: "chevron"; color: theme.tertiaryText }
                                        }
                                        MouseArea {
                                            id: dirMa; anchors.fill: parent; enabled: !exp.isExporting; hoverEnabled: true
                                            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                            onClicked: exportFolderDialog.open()
                                        }
                                    }
                                    Rectangle {
                                        id: openExportDirBtn
                                        width: openExportDirText.implicitWidth + 16; height: 34; radius: 8
                                        color: Qt.alpha(theme.chrome, openDirMa.containsMouse ? 0.12 : 0.06)
                                        Text {
                                            id: openExportDirText
                                            anchors.centerIn: parent
                                            text: qsTr("打开")
                                            font.family: theme.fontFamily; font.pointSize: 8.25; font.weight: Font.Medium
                                            color: theme.secondaryText
                                        }
                                        MouseArea {
                                            id: openDirMa; anchors.fill: parent; hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: exp.openExportFolder()
                                        }
                                    }
                                }
                            }
                        }
                        Text {
                            visible: exp.outputNameError.length > 0
                            text: exp.outputNameError
                            font.family: theme.fontFamily; font.pointSize: 8.25; color: "#EF4444"
                        }
                    }

                    // Output kind
                    Column {
                        width: parent.width; spacing: 6
                        Text { text: qsTr("导出内容"); font.family: theme.fontFamily; font.pointSize: 8.75; font.weight: Font.Medium; color: theme.tertiaryText }
                        EditorSegmentedControl {
                            currentId: exp.outputKind
                            enabledControl: !exp.isExporting
                            options: [
                                { id: "video", title: qsTr("视频成片"), icon: "film" },
                                { id: "audio", title: qsTr("仅音频"), icon: "waveform" }
                            ]
                            onSelected: id => exp.setOutputKind(id)
                        }
                    }

                    // Video specs
                    Column {
                        visible: exp.outputKind === "video"
                        width: parent.width; spacing: 6
                        Item {
                            width: parent.width; height: 18
                            Text {
                                anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter
                                text: qsTr("规格")
                                font.family: theme.fontFamily; font.pointSize: 8.75; font.weight: Font.Medium; color: theme.tertiaryText
                            }
                            Rectangle {
                                anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                                height: 20; width: defaultSpecLabel.implicitWidth + 14; radius: 10
                                color: exp.matchesDefaultExportSpec
                                       ? Qt.alpha(theme.chrome, 0.04)
                                       : Qt.alpha(theme.chrome, defaultSpecMa.containsMouse && !exp.isExporting ? 0.14 : 0.08)
                                Text {
                                    id: defaultSpecLabel
                                    anchors.centerIn: parent
                                    text: exp.matchesDefaultExportSpec ? qsTr("已是默认规格") : qsTr("设为默认")
                                    font.family: theme.fontFamily; font.pointSize: 7.75; font.weight: Font.Medium
                                    color: exp.matchesDefaultExportSpec ? theme.tertiaryText : theme.primaryText
                                }
                                MouseArea {
                                    id: defaultSpecMa
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    enabled: !exp.isExporting && !exp.matchesDefaultExportSpec
                                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                    onClicked: exp.saveCurrentAsDefaultExportSpec()
                                }
                            }
                        }
                        Rectangle {
                            width: parent.width; height: specCol.implicitHeight + 22; radius: 12; color: theme.cardFill
                            Column {
                                id: specCol
                                anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; anchors.margins: 11
                                spacing: 9
                                Column {
                                    width: parent.width; spacing: 4
                                    Text { text: qsTr("分辨率"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
                                    EditorSegmentedControl {
                                        currentId: exp.resolution
                                        enabledControl: !exp.isExporting
                                        options: [
                                            { id: "source", title: qsTr("原始素材") },
                                            { id: "1080p", title: "1080p" },
                                            { id: "1440p", title: "1440p" },
                                            { id: "4K", title: "4K" }
                                        ]
                                        onSelected: id => exp.setResolution(id)
                                    }
                                }
                                Column {
                                    width: parent.width; spacing: 4
                                    Text { text: qsTr("帧率"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
                                    EditorSegmentedControl {
                                        currentId: String(exp.frameRate)
                                        enabledControl: !exp.isExporting
                                        options: [
                                            { id: "24", title: "24" },
                                            { id: "30", title: "30" },
                                            { id: "45", title: "45" },
                                            { id: "60", title: "60" },
                                            { id: "90", title: "90" },
                                            { id: "120", title: "120" },
                                            { id: "165", title: "165" }
                                        ]
                                        onSelected: id => exp.setFrameRate(Number(id))
                                    }
                                }
                                Column {
                                    width: parent.width; spacing: 4
                                    Text { text: qsTr("视频编码"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
                                    EditorSegmentedControl {
                                        currentId: exp.videoCodec
                                        enabledControl: !exp.isExporting
                                        options: [
                                            { id: "h264", title: "H.264" },
                                            { id: "hevc", title: "HEVC" }
                                        ]
                                        onSelected: id => exp.setVideoCodec(id)
                                    }
                                }
                                Column {
                                    width: parent.width; spacing: 4
                                    Item {
                                        width: parent.width; height: 15
                                        Text { anchors.left: parent.left; text: qsTr("导出质量"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
                                        Text { anchors.right: parent.right; text: exp.qualityDetail; font.family: theme.fontFamily; font.pointSize: 7.75; color: theme.tertiaryText }
                                    }
                                    EditorSegmentedControl {
                                        currentId: exp.quality
                                        enabledControl: !exp.isExporting
                                        options: [
                                            { id: "compact", title: qsTr("体积优先") },
                                            { id: "high", title: qsTr("高质量") },
                                            { id: "maximum", title: qsTr("极致") }
                                        ]
                                        onSelected: id => exp.setQuality(id)
                                    }
                                }
                            }
                        }
                    }

                    Text {
                        visible: exp.outputKind === "audio"
                        width: parent.width
                        text: qsTr("导出剪辑后的系统声音与麦克风混音。")
                        font.family: theme.fontFamily; font.pointSize: 8.75; color: theme.secondaryText; wrapMode: Text.WordWrap
                    }
                }

                // Right column: preview & summary card
                Rectangle {
                    id: rightCard
                    x: leftCol.x + leftCol.width + 16
                    width: Math.max(parent.width - x - 24, 180)
                    implicitHeight: Math.max(rightCol.implicitHeight + 28, 340)
                    height: implicitHeight
                    radius: 14
                    color: theme.cardFill
                    Behavior on height { enabled: !theme.reducesMotion; NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }

                    Column {
                        id: rightCol
                        anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; anchors.margins: 14
                        spacing: 12

                        Rectangle {
                            width: parent.width
                            height: exp.isRangeScope ? 156 : 186
                            radius: 10
                            color: theme.canvas
                            clip: true
                            Image {
                                visible: exp.outputKind === "video" && editor.hasRestingCover
                                anchors.fill: parent
                                source: editor.hasRestingCover ? ("image://editor-resting/" + editor.restingCoverRevision) : ""
                                fillMode: Image.PreserveAspectFit
                                cache: false
                            }
                            Column {
                                visible: exp.outputKind === "audio" || !editor.hasRestingCover
                                anchors.centerIn: parent
                                spacing: 8
                                AppLineIcon {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    width: 34; height: 34
                                    kind: exp.outputKind === "audio" ? "waveform" : "film"
                                    color: theme.platinumMuted
                                }
                                Text {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    text: exp.outputKind === "audio" ? "M4A" : "MP4"
                                    font.family: "Consolas"; font.pointSize: 9.5; color: theme.secondaryText
                                }
                            }
                        }

                        Column {
                            width: parent.width; spacing: 2
                            Repeater {
                                model: [
                                    { label: qsTr("格式"), val: exp.outputKind === "video" ? ("MP4 · " + exp.videoCodecLabel) : "M4A", show: true },
                                    { label: qsTr("画质"), val: exp.qualityLabel, show: exp.outputKind === "video" },
                                    { label: qsTr("分辨率"), val: exp.dimensionsText, show: exp.outputKind === "video" },
                                    { label: qsTr("帧率"), val: exp.frameRate + " fps", show: exp.outputKind === "video" },
                                    { label: qsTr("时长"), val: exp.durationText, show: true }
                                ]
                                delegate: Item {
                                    required property var modelData
                                    visible: modelData.show
                                    width: parent.width; height: visible ? 26 : 0
                                    Text { anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; text: modelData.label; font.family: theme.fontFamily; font.pointSize: 8.75; color: theme.secondaryText }
                                    Text { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; text: modelData.val; font.family: "Consolas"; font.pointSize: 8.75; color: theme.primaryText }
                                }
                            }
                        }

                        Column {
                            visible: exp.isRangeScope
                            width: parent.width; spacing: 3
                            Text { text: qsTr("已选择 %1 个主片段").arg(exp.selectedSegmentCount); font.family: theme.fontFamily; font.pointSize: 8.75; font.weight: Font.Medium; color: theme.primaryText }
                            Text { text: exp.rangeSummaryText; font.family: "Consolas"; font.pointSize: 8; color: theme.secondaryText }
                        }
                    }
                }
            }

            // 3. Footer (Completed state OR Idle/Exporting state)
            Item {
                width: parent.width
                implicitHeight: footerCol.implicitHeight + 34

                Column {
                    id: footerCol
                    anchors.left: parent.left; anchors.right: parent.right
                    anchors.leftMargin: 24; anchors.rightMargin: 24
                    anchors.top: parent.top; anchors.topMargin: 12
                    spacing: 12

                    // Progress / error status box
                    Rectangle {
                        visible: exp.isExporting || exp.errorMessage.length > 0
                        width: parent.width
                        height: statusInner.implicitHeight + 20
                        radius: 12
                        color: theme.cardFill
                        Column {
                            id: statusInner
                            anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; anchors.margins: 10
                            spacing: 7
                            Item {
                                visible: exp.isExporting
                                width: parent.width; height: 20
                                Row {
                                    anchors.left: parent.left
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 8
                                    ActivityRing {
                                        anchors.verticalCenter: parent.verticalCenter
                                        size: 15
                                        strokeWidth: 2
                                        indeterminate: exp.exportProgress <= 0
                                        progress: exp.exportProgress
                                        color: theme.platinumAccent
                                    }
                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: exp.statusTitle
                                        font.family: theme.fontFamily
                                        font.pointSize: 8.75
                                        font.weight: Font.Medium
                                        color: theme.primaryText
                                    }
                                    Text {
                                        visible: exp.cacheReuseText.length > 0
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: exp.cacheReuseText
                                        font.family: theme.fontFamily
                                        font.pixelSize: 11
                                        font.weight: Font.Medium
                                        color: "#22C55E"
                                    }
                                }
                                Text {
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: Math.round(exp.exportProgress * 100) + "%"
                                    font.family: "Consolas"
                                    font.pointSize: 8.75
                                    font.weight: Font.DemiBold
                                    color: theme.primaryText
                                }
                            }
                            Rectangle {
                                visible: exp.isExporting
                                width: parent.width; height: 5; radius: 2.5; color: theme.controlWell
                                Rectangle {
                                    height: parent.height; radius: 2.5
                                    width: exp.exportProgress > 0 ? Math.max(parent.width * exp.exportProgress, 8) : 0
                                    color: theme.platinumAccent
                                }
                            }
                            Item {
                                visible: exp.isExporting
                                width: parent.width; height: 16
                                Text { anchors.left: parent.left; text: exp.elapsedLabel; font.family: "Consolas"; font.pointSize: 8; color: theme.secondaryText }
                                Text { anchors.right: parent.right; text: exp.remainingLabel; font.family: theme.fontFamily; font.pointSize: 8; color: theme.secondaryText }
                            }
                            Text {
                                visible: exp.errorMessage.length > 0
                                width: parent.width
                                text: exp.errorMessage
                                font.family: theme.fontFamily; font.pointSize: 8.5; color: "#EF4444"; wrapMode: Text.WordWrap
                            }
                        }
                    }

                    // Completed bar
                    Item {
                        visible: exp.completedExportPath.length > 0
                        width: parent.width; height: 36
                        Row {
                            anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; spacing: 8
                            AppLineIcon { width: 16; height: 16; anchors.verticalCenter: parent.verticalCenter; kind: "checkCircle"; color: theme.success }
                            Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("导出完成"); font.family: theme.fontFamily; font.pointSize: 9.75; font.weight: Font.Medium; color: theme.primaryText }
                        }
                        Row {
                            anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; spacing: 10
                            Rectangle {
                                height: 32; width: revRow.implicitWidth + 22; radius: 16
                                color: Qt.alpha(theme.chrome, revMa.containsMouse ? 0.12 : 0.07)
                                Row {
                                    id: revRow; anchors.centerIn: parent; spacing: 6
                                    AppLineIcon { width: 14; height: 14; anchors.verticalCenter: parent.verticalCenter; kind: "folder"; color: theme.primaryText }
                                    Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("在资源管理器中显示"); font.family: theme.fontFamily; font.pointSize: 8.75; color: theme.primaryText }
                                }
                                MouseArea { id: revMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: exp.revealExportedFile() }
                            }
                            Rectangle {
                                height: 32; width: 72; radius: 16; color: theme.platinumAccent
                                Text { anchors.centerIn: parent; text: qsTr("完成"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.DemiBold; color: theme.onAccent }
                                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: exp.closeSheet() }
                            }
                        }
                    }

                    // Active / idle bar
                    Item {
                        visible: exp.completedExportPath.length === 0
                        width: parent.width; height: 36
                        Text {
                            anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter
                            text: exp.disabledExportReason.length > 0 ? exp.disabledExportReason : exp.estimatedSizeText
                            font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText
                        }
                        Row {
                            anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; spacing: 10
                            Rectangle {
                                visible: !exp.isExporting
                                height: 32; width: 68; radius: 16
                                color: Qt.alpha(theme.chrome, canMa.containsMouse ? 0.12 : 0.06)
                                Text { anchors.centerIn: parent; text: qsTr("取消"); font.family: theme.fontFamily; font.pointSize: 9; color: theme.primaryText }
                                MouseArea { id: canMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: exp.closeSheet() }
                            }
                            Rectangle {
                                objectName: "editor.export.directCopy"
                                visible: !exp.isExporting && exp.canDirectCopyRaw
                                height: 32; width: directCopyRow.implicitWidth + 22; radius: 16
                                color: Qt.alpha(theme.chrome, directCopyMa.containsMouse && exp.canStartExport ? 0.14 : 0.08)
                                opacity: exp.canStartExport ? 1.0 : 0.42
                                Row {
                                    id: directCopyRow; anchors.centerIn: parent; spacing: 6
                                    AppLineIcon { width: 13; height: 13; anchors.verticalCenter: parent.verticalCenter; kind: "film"; color: theme.primaryText }
                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: qsTr("无裁剪直出原视频")
                                        font.family: theme.fontFamily; font.pointSize: 8.75; font.weight: Font.Medium; color: theme.primaryText
                                    }
                                }
                                MouseArea {
                                    id: directCopyMa
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    enabled: exp.canStartExport && exp.canDirectCopyRaw
                                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                    onClicked: {
                                        if (root.editingName) {
                                            if (!exp.setOutputBaseName(root.nameDraft))
                                                return
                                            root.editingName = false
                                        }
                                        exp.startDirectCopyRaw()
                                    }
                                }
                            }
                            Rectangle {
                                objectName: "editor.export.start"
                                height: 32; width: actRow.implicitWidth + 28; radius: 16
                                color: theme.platinumAccent
                                opacity: (exp.isExporting || exp.canStartExport) ? 1.0 : 0.42
                                Row {
                                    id: actRow; anchors.centerIn: parent; spacing: 6
                                    AppLineIcon { width: 14; height: 14; anchors.verticalCenter: parent.verticalCenter; kind: exp.isExporting ? "stop" : "share"; color: theme.onAccent }
                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: exp.isExporting ? qsTr("取消导出") : exp.exportActionTitle
                                        font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.DemiBold; color: theme.onAccent
                                    }
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    enabled: exp.isExporting || exp.canStartExport
                                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                    onClicked: {
                                        if (exp.isExporting) {
                                            exp.cancelExport()
                                        } else {
                                            if (root.editingName) {
                                                if (!exp.setOutputBaseName(root.nameDraft))
                                                    return
                                                root.editingName = false
                                            }
                                            exp.startExport()
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
