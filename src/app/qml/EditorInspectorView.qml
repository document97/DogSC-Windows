import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import DogSC

// EditorInspectorView.swift: right studio inspector column with header title +
// scope pill, frame sub-navigation, scrollable content area and fixed wallpaper
// blur footer.
Item {
    id: root
    readonly property var insp: editor.inspector
    readonly property string panel: insp.activePanel

    FileDialog {
        id: customWallpaperDialog
        title: qsTr("选择背景图片或视频")
        nameFilters: [qsTr("图片或视频 (*.png *.jpg *.jpeg *.webp *.bmp *.heic *.mp4 *.mov *.m4v)")]
        onAccepted: insp.chooseCustomWallpaperUrl(selectedFile)
    }

    FileDialog {
        id: inspectorSrtImportDialog
        title: qsTr("导入 SRT 字幕")
        nameFilters: [qsTr("SRT 字幕 (*.srt *.vtt)")]
        onAccepted: editor.timeline.importSrtUrl(selectedFile)
    }

    FileDialog {
        id: inspectorSrtExportDialog
        title: qsTr("导出 SRT 字幕")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "srt"
        nameFilters: [qsTr("SRT 字幕 (*.srt)")]
        onAccepted: editor.timeline.exportSrtUrl(selectedFile)
    }

    Column {
        anchors.fill: parent
        spacing: 0

        // Inspector header: title + scope pill.
        Item {
            width: parent.width
            height: 46
            Row {
                anchors.left: parent.left
                anchors.leftMargin: 16
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: insp.headerTitle
                    font.family: theme.fontFamily
                    font.pointSize: 15
                    font.weight: Font.Bold
                    color: theme.primaryText
                }
            }
            Rectangle {
                visible: insp.headerScope.length > 0
                anchors.right: parent.right
                anchors.rightMargin: 14
                anchors.verticalCenter: parent.verticalCenter
                height: 22
                width: scopeText.implicitWidth + 16
                radius: 11
                color: Qt.alpha(theme.chrome, 0.06)
                Text {
                    id: scopeText
                    anchors.centerIn: parent
                    text: insp.headerScope
                    font.family: theme.fontFamily
                    font.pointSize: 8.25
                    font.weight: Font.Medium
                    color: theme.secondaryText
                }
            }
        }

        // Phase 13: Multi-selection homogeneous batch inspector bar.
        Rectangle {
            visible: insp.batchSelectionCount > 1 && insp.batchSelectionKind.length > 0
            width: parent.width - 28
            x: 14
            height: visible ? batchCol.implicitHeight + 16 : 0
            radius: 10
            color: Qt.alpha(theme.platinumAccent, 0.12)
            border.width: 1
            border.color: Qt.alpha(theme.platinumAccent, 0.35)

            Column {
                id: batchCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 8
                spacing: 6

                Row {
                    width: parent.width
                    spacing: 6
                    Text {
                        text: qsTr("批量编辑 · 已选 %1 个片段").arg(insp.batchSelectionCount)
                        font.family: theme.fontFamily
                        font.pixelSize: 11
                        font.weight: Font.DemiBold
                        color: theme.platinumAccent
                    }
                }

                // Homogeneous multi-selection quick batch chips (styled to match DogSC theme)
                Flow {
                    width: parent.width
                    spacing: 6
                    Repeater {
                        model: {
                            if (insp.batchSelectionKind === "zoom")
                                return [
                                    { label: "1.4×", prop: "scale", val: 1.4 },
                                    { label: "1.8×", prop: "scale", val: 1.8 },
                                    { label: "2.2×", prop: "scale", val: 2.2 },
                                    { label: qsTr("景深"), prop: "focusBlur", val: 0.45 }
                                ]
                            if (insp.batchSelectionKind === "screenMotion")
                                return [
                                    { label: "1.0×", prop: "scale", val: 1.0 },
                                    { label: "1.2×", prop: "scale", val: 1.2 },
                                    { label: qsTr("倾角 12°"), prop: "tiltY", val: 12.0 },
                                    { label: qsTr("景深"), prop: "focusBlur", val: 0.4 }
                                ]
                            if (insp.batchSelectionKind === "sticker" || insp.batchSelectionKind === "video")
                                return [
                                    { label: "50%", prop: "opacity", val: 0.5 },
                                    { label: "100%", prop: "opacity", val: 1.0 },
                                    { label: qsTr("圆角 16"), prop: "cornerRadius", val: 16.0 }
                                ]
                            if (insp.batchSelectionKind === "audio")
                                return [
                                    { label: "50%", prop: "volume", val: 0.5 },
                                    { label: "100%", prop: "volume", val: 1.0 },
                                    { label: qsTr("淡入 0.5s"), prop: "fadeIn", val: 0.5 }
                                ]
                            if (insp.batchSelectionKind === "cameraMotion")
                                return [
                                    { label: qsTr("小画幅"), prop: "size", val: 0.24 },
                                    { label: qsTr("大画幅"), prop: "size", val: 0.42 }
                                ]
                            return []
                        }
                        delegate: Rectangle {
                            required property var modelData
                            width: chipLbl.implicitWidth + 16
                            height: 24
                            radius: 7
                            color: Qt.alpha(theme.chrome, chipMa.pressed ? 0.16 : chipMa.containsMouse ? 0.11 : 0.06)
                            border.width: 1
                            border.color: Qt.alpha(theme.chrome, 0.10)
                            Text {
                                id: chipLbl
                                anchors.centerIn: parent
                                text: modelData.label
                                font.family: theme.fontFamily
                                font.pixelSize: 11
                                color: theme.primaryText
                            }
                            MouseArea {
                                id: chipMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: insp.applyBatchProperty(modelData.prop, modelData.val)
                            }
                        }
                    }
                }
            }
        }

        // Frame sub-navigation (背景 / 布局 / 样机).
        Item {
            visible: insp.showsFrameSubNav
            width: parent.width
            height: visible ? 38 : 0
            EditorSegmentedControl {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                anchors.verticalCenter: parent.verticalCenter
                currentId: insp.frameSubTab
                options: [
                    { id: "background", title: qsTr("背景"), icon: "photoAdd" },
                    { id: "layout", title: qsTr("布局"), icon: "layout" },
                    { id: "mockup", title: qsTr("样机"), icon: "display" },
                    { id: "effects", title: qsTr("特效"), icon: "sparkle" }
                ]
                onSelected: id => insp.frameSubTab = id
            }
        }

        // Scrollable inspector content.
        Flickable {
            id: scrollArea
            width: parent.width
            height: Math.max(
                parent.height - 46 - (insp.showsFrameSubNav ? 38 : 0) - (insp.showsBackgroundBlurFooter ? 68 : 0),
                60
            )
            contentWidth: width
            contentHeight: contentWrap.implicitHeight + 24
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; width: 5 }

            Column {
                id: contentWrap
                x: 14
                y: 8
                width: Math.max(scrollArea.width - 28, 120)
                spacing: 12

                EditorInspectorFramePage {
                    visible: root.panel === "crop" || root.panel === "primarySegment"
                          || root.panel === "mosaic" || root.panel === "sticker"
                          || root.panel === "videoClip" || root.panel === "audioClip"
                          || root.panel === "subtitle" || root.panel === "animation"
                          || root.panel === "frame"
                    width: parent.width
                    onChooseCustomWallpaper: customWallpaperDialog.open()
                    onRequestImportSrt: inspectorSrtImportDialog.open()
                    onRequestExportSrt: inspectorSrtExportDialog.open()
                }

                EditorInspectorMotionPage {
                    visible: root.panel === "opening" || root.panel === "zoom"
                    width: parent.width
                }

                EditorInspectorMediaPage {
                    visible: root.panel === "cursor" || root.panel === "camera" || root.panel === "audio"
                    width: parent.width
                }
            }
        }

        // Fixed wallpaper blur footer (EditorInspectorView.swift: showsBackgroundFooter).
        Rectangle {
            visible: insp.showsBackgroundBlurFooter
            width: parent.width
            height: visible ? 68 : 0
            color: theme.base

            Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: theme.hairline }

            EditorBarSlider {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                anchors.verticalCenter: parent.verticalCenter
                title: qsTr("背景模糊")
                value: insp.canvas.backgroundBlur || 0
                minValue: 0; maxValue: 60; format: "points"
                onBeginEdit: insp.beginContinuousEdit("canvas")
                onValueMoved: v => insp.setCanvasNumber("backgroundBlur", v, true, qsTr("调整背景模糊"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整背景模糊"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
        }
    }
}
