import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import DogSC

// Collapsible left Media Library drawer (Batch C: Multi-Recording & Media Assets).
Rectangle {
    id: root
    readonly property var lib: editor.library
    property string activeTab: "recordings" // "recordings" | "media"

    color: theme.base

    function sourceColor(idx) {
        const palette = ["#3B82F6", "#10B981", "#F59E0B", "#EC4899", "#8B5CF6", "#06B6D4"]
        if (idx === undefined || idx < 0) return theme.platinumAccent
        return palette[idx % palette.length]
    }

    FolderDialog {
        id: importProjectDialog
        title: qsTr("导入已有录屏项目到当前工程")
        acceptLabel: qsTr("导入")
        currentFolder: "file:///" + settings.projectsFolder
        onAccepted: lib.importRecordingProjectUrl(selectedFolder)
    }

    FileDialog {
        id: importMediaDialog
        title: qsTr("导入视频、音频或图片到媒体库")
        nameFilters: [
            qsTr("所有支持的媒体 (*.mp4 *.mov *.m4v *.mkv *.webm *.avi *.mp3 *.wav *.m4a *.aac *.flac *.png *.jpg *.jpeg *.webp *.bmp)"),
            qsTr("视频文件 (*.mp4 *.mov *.m4v *.mkv *.webm *.avi)"),
            qsTr("音频文件 (*.mp3 *.wav *.m4a *.aac *.flac)"),
            qsTr("图片文件 (*.png *.jpg *.jpeg *.webp *.bmp)")
        ]
        onAccepted: lib.importMediaFileUrl(selectedFile)
    }

    FileDialog {
        id: reconnectMediaDialog
        property string targetAssetId: ""
        title: qsTr("重新定位缺失的媒体文件")
        nameFilters: [
            qsTr("所有支持的媒体 (*.mp4 *.mov *.m4v *.mkv *.webm *.avi *.mp3 *.wav *.m4a *.aac *.flac *.png *.jpg *.jpeg *.webp *.bmp)"),
            qsTr("所有文件 (*)")
        ]
        onAccepted: if (targetAssetId.length > 0) lib.reconnectMediaAssetUrl(targetAssetId, selectedFile)
    }

    Column {
        anchors.fill: parent
        spacing: 0

        // Header.
        Item {
            width: parent.width
            height: 44
            Row {
                anchors.left: parent.left; anchors.leftMargin: 14
                anchors.verticalCenter: parent.verticalCenter
                spacing: 7
                AppLineIcon { anchors.verticalCenter: parent.verticalCenter; width: 15; height: 15; kind: "box"; color: theme.primaryText }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("媒体库")
                    font.family: theme.fontFamily; font.pointSize: 10.5; font.weight: Font.DemiBold
                    color: theme.primaryText
                }
            }
            Item {
                anchors.right: parent.right; anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                width: 26; height: 26
                Rectangle { anchors.fill: parent; radius: 7; color: Qt.alpha(theme.chrome, closeLibMa.containsMouse ? 0.08 : 0) }
                AppLineIcon { anchors.centerIn: parent; width: 12; height: 12; kind: "close"; color: theme.secondaryText }
                MouseArea { id: closeLibMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: lib.panelVisible = false }
            }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.hairline }
        }

        // Segmented tabs: 录屏素材 | 外部媒体.
        Item {
            width: parent.width
            height: 42
            EditorSegmentedControl {
                anchors.left: parent.left; anchors.right: parent.right
                anchors.leftMargin: 10; anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                currentId: root.activeTab
                options: [
                    { id: "recordings", title: qsTr("录屏 (%1)").arg(lib.recordingSourceCount) },
                    { id: "media", title: qsTr("媒体 (%1)").arg(lib.mediaAssetCount) }
                ]
                onSelected: id => root.activeTab = id
            }
        }

        // Lightweight status banner (duplicate locate / reconnect feedback).
        Rectangle {
            visible: lib.statusMessage.length > 0
            width: parent.width - 20
            x: 10
            height: visible ? statusRow.implicitHeight + 10 : 0
            radius: 7
            color: Qt.alpha(theme.platinumAccent, 0.12)
            border.width: 1; border.color: Qt.alpha(theme.platinumAccent, 0.28)
            Row {
                id: statusRow
                anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 8; spacing: 6
                Text {
                    width: parent.width - 22
                    anchors.verticalCenter: parent.verticalCenter
                    text: lib.statusMessage
                    font.family: theme.fontFamily; font.pointSize: 7.75; color: theme.primaryText
                    wrapMode: Text.WordWrap
                }
                AppLineIcon {
                    width: 11; height: 11; anchors.verticalCenter: parent.verticalCenter
                    kind: "close"; color: theme.secondaryText
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: lib.clearStatusMessage() }
                }
            }
        }

        // Scrollable asset cards.
        Flickable {
            id: listScroll
            width: parent.width
            height: Math.max(parent.height - 44 - 42 - 52 - (lib.statusMessage.length > 0 ? 34 : 0), 80)
            contentWidth: width
            contentHeight: cardsCol.implicitHeight + 16
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; width: 5 }

            Column {
                id: cardsCol
                x: 10; y: 6
                width: Math.max(listScroll.width - 20, 120)
                spacing: 8

                // Recordings list.
                Repeater {
                    model: root.activeTab === "recordings" ? lib.recordingSources : []
                    delegate: Rectangle {
                        id: recCard
                        required property var modelData
                        width: cardsCol.width
                        height: recInner.implicitHeight + 16
                        radius: 10
                        color: theme.cardFill
                        border.width: 1; border.color: Qt.alpha(theme.chrome, 0.08)

                        Column {
                            id: recInner
                            x: 10; y: 8
                            width: parent.width - 20
                            spacing: 6

                            Row {
                                width: parent.width; spacing: 6
                                Rectangle {
                                    width: 8; height: 8; radius: 4
                                    anchors.verticalCenter: parent.verticalCenter
                                    color: root.sourceColor(recCard.modelData.colorIndex)
                                }
                                Text {
                                    width: parent.width - 56
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: recCard.modelData.title || qsTr("录屏")
                                    elide: Text.ElideRight
                                    font.family: theme.fontFamily; font.pointSize: 8.75; font.weight: Font.Medium
                                    color: theme.primaryText
                                }
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: recCard.modelData.durationText || ""
                                    font.family: "Consolas"; font.pointSize: 7.75
                                    color: theme.tertiaryText
                                }
                            }

                            Row {
                                width: parent.width; spacing: 6
                                Rectangle {
                                    height: 18; width: badgeLbl.implicitWidth + 10; radius: 5
                                    color: Qt.alpha(theme.chrome, 0.07)
                                    Text {
                                        id: badgeLbl; anchors.centerIn: parent
                                        text: recCard.modelData.isPrimary ? qsTr("主录屏") : qsTr("已导入")
                                        font.family: theme.fontFamily; font.pointSize: 7.25; color: theme.secondaryText
                                    }
                                }
                                AppLineIcon { visible: !!recCard.modelData.hasCamera; anchors.verticalCenter: parent.verticalCenter; width: 12; height: 12; kind: "camera"; color: theme.tertiaryText }
                                AppLineIcon { visible: !!recCard.modelData.hasMicrophone; anchors.verticalCenter: parent.verticalCenter; width: 12; height: 12; kind: "microphone"; color: theme.tertiaryText }
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: qsTr("已用 %1 段").arg(recCard.modelData.usageCount || 0)
                                    font.family: theme.fontFamily; font.pointSize: 7.5; color: theme.tertiaryText
                                }
                            }

                            Row {
                                width: parent.width; spacing: 5
                                readonly property real btnSpace: recCard.modelData.isPrimary ? (parent.width - 5) : (parent.width - 34)
                                Rectangle {
                                    height: 24; width: Math.floor(parent.btnSpace * 0.56); radius: 6
                                    color: Qt.alpha(theme.platinumAccent, addRecMa.containsMouse ? 0.22 : 0.12)
                                    Text { anchors.centerIn: parent; text: qsTr("+ 主轨"); font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.Medium; color: theme.platinumAccent }
                                    MouseArea { id: addRecMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: lib.insertRecordingToTimeline(recCard.modelData.id) }
                                }
                                Rectangle {
                                    height: 24; width: Math.floor(parent.btnSpace * 0.44); radius: 6
                                    color: Qt.alpha("#8B5CF6", pipRecMa.containsMouse ? 0.24 : 0.14)
                                    Text { anchors.centerIn: parent; text: qsTr("+ 画中画"); font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.Medium; color: "#8B5CF6" }
                                    MouseArea { id: pipRecMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: lib.insertRecordingToOverlayTrack(recCard.modelData.id) }
                                }
                                Rectangle {
                                    visible: !recCard.modelData.isPrimary
                                    width: 24; height: 24; radius: 6
                                    color: Qt.alpha("#EF4444", rmRecMa.containsMouse ? 0.20 : 0.10)
                                    AppLineIcon { anchors.centerIn: parent; width: 12; height: 12; kind: "trash"; color: "#EF4444" }
                                    MouseArea { id: rmRecMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: lib.removeRecordingSource(recCard.modelData.id) }
                                }
                            }
                        }
                    }
                }

                // Built-in Mono Soundtracks section (shown in Media tab).
                Column {
                    visible: root.activeTab === "media" && (lib.builtInSoundtracks || []).length > 0
                    width: cardsCol.width
                    spacing: 6

                    Text {
                        text: qsTr("内置配乐 · Mono")
                        font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.DemiBold
                        color: theme.secondaryText
                        topPadding: 2
                    }

                    Repeater {
                        model: root.activeTab === "media" ? (lib.builtInSoundtracks || []) : []
                        delegate: Rectangle {
                            id: cueCard
                            required property var modelData
                            readonly property bool isPlaying: lib.auditioningSoundtrackId === modelData.id
                            width: cardsCol.width
                            height: 40
                            radius: 8
                            color: isPlaying ? Qt.alpha(theme.platinumAccent, 0.12) : theme.cardFill
                            border.width: 1
                            border.color: isPlaying ? Qt.alpha(theme.platinumAccent, 0.45) : Qt.alpha(theme.chrome, 0.08)

                            Row {
                                anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 8
                                spacing: 6
                                Rectangle {
                                    width: 24; height: 24; radius: 12
                                    anchors.verticalCenter: parent.verticalCenter
                                    color: cueCard.isPlaying ? Qt.alpha(theme.platinumAccent, 0.28) : Qt.alpha(theme.chrome, cuePlayMa.containsMouse ? 0.14 : 0.07)
                                    AppLineIcon {
                                        anchors.centerIn: parent; width: 11; height: 11
                                        kind: cueCard.isPlaying ? "pause" : "play"
                                        color: cueCard.isPlaying ? theme.platinumAccent : theme.primaryText
                                    }
                                    MouseArea {
                                        id: cuePlayMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                        enabled: !!cueCard.modelData.available
                                        onClicked: lib.auditionBuiltInSoundtrack(cueCard.modelData.id)
                                    }
                                }
                                Column {
                                    width: Math.max(parent.width - 104, 40)
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 1
                                    Text {
                                        width: parent.width; elide: Text.ElideRight
                                        text: cueCard.modelData.title || ""
                                        font.family: theme.fontFamily; font.pointSize: 8.25; font.weight: Font.Medium
                                        color: theme.primaryText
                                    }
                                    Text {
                                        text: cueCard.modelData.kindLabel || ""
                                        font.family: theme.fontFamily; font.pointSize: 7
                                        color: theme.tertiaryText
                                    }
                                }
                                Rectangle {
                                    width: 64; height: 24; radius: 6
                                    anchors.verticalCenter: parent.verticalCenter
                                    color: Qt.alpha("#10B981", cueAddMa.containsMouse ? 0.26 : 0.15)
                                    Text {
                                        anchors.centerIn: parent
                                        text: qsTr("+ 音频轨")
                                        font.family: theme.fontFamily; font.pointSize: 7.5; font.weight: Font.Medium
                                        color: "#10B981"
                                    }
                                    MouseArea {
                                        id: cueAddMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                        enabled: !!cueCard.modelData.available
                                        onClicked: lib.addBuiltInSoundtrackToTimeline(cueCard.modelData.id)
                                    }
                                }
                            }
                        }
                    }

                    Text {
                        visible: lib.mediaAssetCount > 0
                        text: qsTr("外部媒体")
                        font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.DemiBold
                        color: theme.secondaryText
                        topPadding: 4
                    }
                }

                // Title Style Presets shelf (portable PNG artwork with glyph-shaped shadows).
                Column {
                    visible: root.activeTab === "media" && (lib.titlePresets || []).length > 0
                    width: cardsCol.width
                    spacing: 6
                    Text {
                        text: qsTr("标题样式（便携可再编辑）")
                        font.family: theme.fontFamily; font.pixelSize: 11; font.weight: Font.DemiBold
                        color: theme.secondaryText
                    }
                    Flow {
                        width: parent.width
                        spacing: 6
                        Repeater {
                            model: root.activeTab === "media" ? (lib.titlePresets || []) : []
                            delegate: Rectangle {
                                required property var modelData
                                height: 24
                                width: presetLbl.implicitWidth + 16
                                radius: 12
                                color: presetMa.containsMouse ? Qt.alpha(theme.platinumAccent, 0.22) : theme.cardFill
                                border.width: 1
                                border.color: Qt.alpha(theme.chrome, 0.12)
                                Text {
                                    id: presetLbl
                                    anchors.centerIn: parent
                                    text: "+ " + (modelData.name || "")
                                    font.family: theme.fontFamily; font.pixelSize: 11; font.weight: Font.Medium
                                    color: theme.primaryText
                                }
                                MouseArea {
                                    id: presetMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                    onClicked: lib.insertTitlePreset(modelData.id, modelData.sampleText || "")
                                }
                            }
                        }
                    }
                }

                // Recent Recordings quick import.
                Column {
                    visible: root.activeTab === "recordings" && (lib.recentRecordings || []).length > 0
                    width: cardsCol.width
                    spacing: 6
                    Row {
                        width: parent.width
                        Text {
                            width: parent.width - 42
                            text: qsTr("最近录制")
                            font.family: theme.fontFamily; font.pixelSize: 11; font.weight: Font.DemiBold
                            color: theme.secondaryText
                        }
                        Text {
                            text: qsTr("刷新")
                            font.family: theme.fontFamily; font.pixelSize: 11
                            color: theme.platinumAccent
                            MouseArea {
                                anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                onClicked: lib.refreshRecentRecordings()
                            }
                        }
                    }
                    Repeater {
                        model: root.activeTab === "recordings" ? (lib.recentRecordings || []) : []
                        delegate: Rectangle {
                            required property var modelData
                            width: cardsCol.width; height: 36; radius: 8
                            color: recImportMa.containsMouse ? Qt.alpha(theme.platinumAccent, 0.12) : theme.cardFill
                            border.width: 1; border.color: Qt.alpha(theme.chrome, 0.08)
                            Row {
                                anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10; spacing: 6
                                Text {
                                    width: parent.width - 78
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.title || ""
                                    elide: Text.ElideRight
                                    font.family: theme.fontFamily; font.pixelSize: 11; font.weight: Font.Medium
                                    color: theme.primaryText
                                }
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.modifiedText || ""
                                    font.family: "Consolas"; font.pixelSize: 10
                                    color: theme.tertiaryText
                                }
                            }
                            MouseArea {
                                id: recImportMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                onClicked: lib.importRecentRecording(modelData.path)
                            }
                        }
                    }
                }

                // Media Folders filter chips.
                Flow {
                    visible: root.activeTab === "media"
                    width: cardsCol.width
                    spacing: 5
                    Rectangle {
                        height: 22; width: allFolderLbl.implicitWidth + 14; radius: 11
                        color: lib.activeFolderId === "" ? Qt.alpha(theme.platinumAccent, 0.24) : theme.cardFill
                        border.width: 1; border.color: lib.activeFolderId === "" ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.10)
                        Text { id: allFolderLbl; anchors.centerIn: parent; text: qsTr("全部"); font.family: theme.fontFamily; font.pixelSize: 11; color: theme.primaryText }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: lib.activeFolderId = "" }
                    }
                    Repeater {
                        model: root.activeTab === "media" ? (lib.mediaFolders || []) : []
                        delegate: Rectangle {
                            required property var modelData
                            height: 22; width: fLbl.implicitWidth + 14; radius: 11
                            color: modelData.active ? Qt.alpha(theme.platinumAccent, 0.24) : theme.cardFill
                            border.width: 1; border.color: modelData.active ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.10)
                            Text { id: fLbl; anchors.centerIn: parent; text: modelData.name + " (" + modelData.count + ")"; font.family: theme.fontFamily; font.pixelSize: 11; color: theme.primaryText }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: lib.activeFolderId = modelData.id }
                        }
                    }
                    Rectangle {
                        height: 22; width: newFolderLbl.implicitWidth + 14; radius: 11
                        color: newFolderMa.containsMouse ? Qt.alpha(theme.chrome, 0.14) : theme.cardFill
                        border.width: 1; border.color: Qt.alpha(theme.chrome, 0.10)
                        Text { id: newFolderLbl; anchors.centerIn: parent; text: qsTr("+ 文件夹"); font.family: theme.fontFamily; font.pixelSize: 11; color: theme.secondaryText }
                        MouseArea {
                            id: newFolderMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                            onClicked: lib.createMediaFolder(qsTr("素材夹 %1").arg((lib.mediaFolders || []).length + 1))
                        }
                    }
                }

                // External Media Assets list.
                Text {
                    visible: root.activeTab === "media" && lib.mediaAssetCount === 0
                    width: cardsCol.width
                    topPadding: 14
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("尚未导入外部媒体\n点击下方按钮导入视频、音频或图片")
                    font.family: theme.fontFamily; font.pointSize: 8.5
                    color: theme.tertiaryText
                    lineHeight: 1.5
                }

                Repeater {
                    model: root.activeTab === "media" ? lib.mediaAssets : []
                    delegate: Rectangle {
                        id: assetCard
                        required property var modelData
                        width: cardsCol.width
                        height: assetInner.implicitHeight + 16
                        radius: 10
                        color: assetCard.modelData.highlighted ? Qt.alpha(theme.platinumAccent, 0.10) : theme.cardFill
                        border.width: assetCard.modelData.highlighted ? 1.5 : 1
                        border.color: assetCard.modelData.missing ? Qt.alpha("#F59E0B", 0.72)
                                    : assetCard.modelData.highlighted ? theme.platinumAccent
                                    : Qt.alpha(theme.chrome, 0.08)

                        Column {
                            id: assetInner
                            x: 10; y: 8
                            width: parent.width - 20
                            spacing: 6

                            Row {
                                width: parent.width; spacing: 6
                                AppLineIcon {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 13; height: 13
                                    kind: assetCard.modelData.kind === "audio" ? "waveform"
                                        : assetCard.modelData.kind === "image" ? "photoAdd" : "film"
                                    color: assetCard.modelData.missing ? "#F59E0B"
                                         : assetCard.modelData.kind === "audio" ? "#10B981"
                                         : assetCard.modelData.kind === "image" ? theme.trackOverlayStroke : "#8B5CF6"
                                }
                                Text {
                                    width: parent.width - (assetCard.modelData.missing ? 74 : 58)
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: assetCard.modelData.name || ""
                                    elide: Text.ElideRight
                                    font.family: theme.fontFamily; font.pointSize: 8.75; font.weight: Font.Medium
                                    color: theme.primaryText
                                }
                                Rectangle {
                                    visible: !!assetCard.modelData.missing
                                    anchors.verticalCenter: parent.verticalCenter
                                    height: 17; width: missLbl.implicitWidth + 8; radius: 4
                                    color: Qt.alpha("#F59E0B", 0.18)
                                    Text {
                                        id: missLbl; anchors.centerIn: parent
                                        text: qsTr("缺失")
                                        font.family: theme.fontFamily; font.pointSize: 7.25; font.weight: Font.Medium
                                        color: theme.amberInk
                                    }
                                }
                                Text {
                                    visible: !assetCard.modelData.missing
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: assetCard.modelData.durationText || ""
                                    font.family: "Consolas"; font.pointSize: 7.75; color: theme.tertiaryText
                                }
                            }

                            // Compact in/out range pre-trimming bar for video & audio assets.
                            Row {
                                visible: !assetCard.modelData.missing && assetCard.modelData.kind !== "image" && (assetCard.modelData.duration || 0) > 0.4
                                width: parent.width
                                spacing: 6
                                Rectangle {
                                    id: trimTrack
                                    width: parent.width - (assetCard.modelData.hasTrimRange ? 36 : 0)
                                    height: 16
                                    radius: 4
                                    color: Qt.alpha(theme.chrome, 0.08)
                                    readonly property real dur: Math.max(assetCard.modelData.duration || 1, 0.2)
                                    readonly property real inRatio: Math.max(0, Math.min(0.95, (assetCard.modelData.trimIn || 0) / dur))
                                    readonly property real outRatio: Math.max(inRatio + 0.05, Math.min(1, (assetCard.modelData.trimOut || dur) / dur))
                                    Rectangle {
                                        x: trimTrack.width * trimTrack.inRatio
                                        width: Math.max(6, trimTrack.width * (trimTrack.outRatio - trimTrack.inRatio))
                                        height: parent.height
                                        radius: 4
                                        color: Qt.alpha(theme.platinumAccent, 0.35)
                                        border.width: 1
                                        border.color: theme.platinumAccent
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: function(mouse) {
                                            const ratio = Math.max(0, Math.min(1, mouse.x / Math.max(trimTrack.width, 1)))
                                            const t = ratio * trimTrack.dur
                                            const curIn = assetCard.modelData.trimIn || 0
                                            const curOut = assetCard.modelData.trimOut || trimTrack.dur
                                            if (Math.abs(t - curIn) <= Math.abs(t - curOut))
                                                lib.setAssetTrimRange(assetCard.modelData.id, Math.min(t, curOut - 0.1), curOut)
                                            else
                                                lib.setAssetTrimRange(assetCard.modelData.id, curIn, Math.max(t, curIn + 0.1))
                                        }
                                    }
                                }
                                Text {
                                    visible: !!assetCard.modelData.hasTrimRange
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: qsTr("重置")
                                    font.family: theme.fontFamily; font.pixelSize: 10
                                    color: theme.platinumAccent
                                    MouseArea {
                                        anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                        onClicked: lib.clearAssetTrimRange(assetCard.modelData.id)
                                    }
                                }
                            }

                            Row {
                                width: parent.width; spacing: 5
                                Rectangle {
                                    visible: !!assetCard.modelData.missing
                                    height: 24; width: parent.width - 30; radius: 6
                                    color: Qt.alpha("#F59E0B", reconMa.containsMouse ? 0.26 : 0.16)
                                    Text { anchors.centerIn: parent; text: qsTr("重新定位文件…"); font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.Medium; color: theme.amberInk }
                                    MouseArea {
                                        id: reconMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            reconnectMediaDialog.targetAssetId = assetCard.modelData.id
                                            reconnectMediaDialog.open()
                                        }
                                    }
                                }
                                Rectangle {
                                    visible: !assetCard.modelData.missing && assetCard.modelData.kind === "video"
                                    height: 24; width: Math.floor((parent.width - 34) / 2); radius: 6
                                    color: Qt.alpha("#8B5CF6", pipMa.containsMouse ? 0.24 : 0.14)
                                    Text { anchors.centerIn: parent; text: qsTr("画中画"); font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.Medium; color: "#8B5CF6" }
                                    MouseArea { id: pipMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: lib.addMediaAssetToTimeline(assetCard.modelData.id, "overlay") }
                                }
                                Rectangle {
                                    visible: !assetCard.modelData.missing && assetCard.modelData.kind === "video"
                                    height: 24; width: Math.floor((parent.width - 34) / 2); radius: 6
                                    color: Qt.alpha(theme.platinumAccent, mainMa.containsMouse ? 0.22 : 0.12)
                                    Text { anchors.centerIn: parent; text: qsTr("加入主轨"); font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.Medium; color: theme.platinumAccent }
                                    MouseArea { id: mainMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: lib.addMediaAssetToTimeline(assetCard.modelData.id, "primary") }
                                }
                                Rectangle {
                                    visible: !assetCard.modelData.missing && assetCard.modelData.kind === "audio"
                                    height: 24; width: parent.width - 30; radius: 6
                                    color: Qt.alpha("#10B981", audAddMa.containsMouse ? 0.24 : 0.14)
                                    Text { anchors.centerIn: parent; text: qsTr("+ 加入音频轨"); font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.Medium; color: "#10B981" }
                                    MouseArea { id: audAddMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: lib.addMediaAssetToTimeline(assetCard.modelData.id, "audio") }
                                }
                                Rectangle {
                                    visible: !assetCard.modelData.missing && assetCard.modelData.kind === "image"
                                    height: 24; width: parent.width - 30; radius: 6
                                    color: Qt.alpha(theme.trackOverlayStroke, imgAddMa.containsMouse ? 0.24 : 0.14)
                                    Text { anchors.centerIn: parent; text: qsTr("+ 加入贴图"); font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.Medium; color: theme.trackOverlayStroke }
                                    MouseArea { id: imgAddMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: lib.addMediaAssetToTimeline(assetCard.modelData.id, "overlay") }
                                }
                                Rectangle {
                                    width: 24; height: 24; radius: 6
                                    color: Qt.alpha("#EF4444", rmAstMa.containsMouse ? 0.20 : 0.10)
                                    AppLineIcon { anchors.centerIn: parent; width: 12; height: 12; kind: "trash"; color: "#EF4444" }
                                    MouseArea { id: rmAstMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: lib.removeMediaAsset(assetCard.modelData.id) }
                                }
                            }
                        }
                    }
                }
            }
        }

        // Footer import button.
        Item {
            width: parent.width
            height: 52
            Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: theme.hairline }
            Rectangle {
                anchors.fill: parent; anchors.margins: 10
                radius: 9
                color: Qt.alpha(theme.platinumAccent, impBtnMa.containsMouse ? 0.22 : 0.13)
                border.width: 1; border.color: Qt.alpha(theme.platinumAccent, 0.35)
                Row {
                    anchors.centerIn: parent; spacing: 6
                    AppLineIcon { anchors.verticalCenter: parent.verticalCenter; width: 13; height: 13; kind: "plus"; color: theme.platinumAccent }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.activeTab === "recordings" ? qsTr("导入录屏项目…") : qsTr("导入视频 / 音频 / 图片…")
                        font.family: theme.fontFamily; font.pointSize: 8.75; font.weight: Font.Medium
                        color: theme.platinumAccent
                    }
                }
                MouseArea {
                    id: impBtnMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                    enabled: !lib.isImporting
                    onClicked: root.activeTab === "recordings" ? importProjectDialog.open() : importMediaDialog.open()
                }
            }
        }
    }

    Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: theme.hairline }
}
