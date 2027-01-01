import QtQuick
import QtQuick.Controls
import DogSC

// Frame (background/layout/mockup), Crop, Primary Segment, Mosaic & Sticker pages.
Column {
    id: root
    readonly property var insp: editor.inspector
    readonly property string panel: insp.activePanel
    readonly property var c: insp.canvas
    property bool showAllWallpapers: false

    signal chooseCustomWallpaper()
    signal requestImportSrt()
    signal requestExportSrt()

    spacing: 12

    // -------------------------------------------------------------------------
    // 1. CROP INSPECTOR
    // -------------------------------------------------------------------------
    Column {
        visible: root.panel === "crop"
        width: parent.width
        spacing: 12

        Text {
            width: parent.width
            text: qsTr("在画面上拖动边缘或四角，拖动框内可整体移动。")
            font.family: theme.fontFamily
            font.pointSize: 8.5
            color: theme.secondaryText
            wrapMode: Text.WordWrap
        }

        EditorSectionCard {
            title: qsTr("裁切像素")
            Grid {
                width: parent.width
                columns: 2
                columnSpacing: 8
                rowSpacing: 8
                Repeater {
                    model: [
                        { edge: "left", label: qsTr("左"), val: insp.cropInfo.leftPx || 0, max: insp.cropInfo.maxLeftPx || 0 },
                        { edge: "right", label: qsTr("右"), val: insp.cropInfo.rightPx || 0, max: insp.cropInfo.maxRightPx || 0 },
                        { edge: "top", label: qsTr("上"), val: insp.cropInfo.topPx || 0, max: insp.cropInfo.maxTopPx || 0 },
                        { edge: "bottom", label: qsTr("下"), val: insp.cropInfo.bottomPx || 0, max: insp.cropInfo.maxBottomPx || 0 }
                    ]
                    delegate: Column {
                        required property var modelData
                        width: Math.floor((parent.width - 8) / 2)
                        spacing: 4
                        Text {
                            text: modelData.label
                            font.family: theme.fontFamily
                            font.pointSize: 8.25
                            color: theme.secondaryText
                        }
                        Rectangle {
                            width: parent.width; height: 28; radius: 7
                            color: theme.controlWell
                            border.width: 1; border.color: Qt.alpha(theme.chrome, 0.10)
                            Row {
                                anchors.fill: parent
                                Item {
                                    width: 24; height: parent.height
                                    Text { anchors.centerIn: parent; text: "−"; color: modelData.val > 0 ? theme.primaryText : theme.tertiaryText }
                                    MouseArea {
                                        anchors.fill: parent; enabled: modelData.val > 0
                                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                        onClicked: insp.adjustCropEdgePixels(modelData.edge, -1)
                                    }
                                }
                                TextInput {
                                    width: parent.width - 48; height: parent.height
                                    horizontalAlignment: TextInput.AlignHCenter
                                    verticalAlignment: TextInput.AlignVCenter
                                    text: modelData.val + " px"
                                    font.family: "Consolas"; font.pointSize: 8.5
                                    color: theme.primaryText
                                    selectByMouse: true
                                    onAccepted: { insp.setCropEdgeText(modelData.edge, text); focus = false }
                                    onEditingFinished: insp.setCropEdgeText(modelData.edge, text)
                                }
                                Item {
                                    width: 24; height: parent.height
                                    Text { anchors.centerIn: parent; text: "+"; color: modelData.val < modelData.max ? theme.primaryText : theme.tertiaryText }
                                    MouseArea {
                                        anchors.fill: parent; enabled: modelData.val < modelData.max
                                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                        onClicked: insp.adjustCropEdgePixels(modelData.edge, 1)
                                    }
                                }
                            }
                        }
                    }
                }
            }
            Item {
                width: parent.width; height: 22
                Text { anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; text: qsTr("裁切后尺寸"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
                Text { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; text: insp.cropInfo.sizeText || ""; font.family: "Consolas"; font.pointSize: 8.5; color: theme.primaryText }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 2. PRIMARY SEGMENT INSPECTOR
    // -------------------------------------------------------------------------
    Column {
        visible: root.panel === "primarySegment"
        width: parent.width
        spacing: 12
        readonly property var seg: insp.primarySegment

        EditorSectionCard {
            visible: !!parent.seg.exists
            title: qsTr("片段信息")
            iconKind: "film"

            Item {
                width: parent.width; height: 24
                Row {
                    anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; spacing: 6
                    Text {
                        text: qsTr("第 %1 段").arg((insp.primarySegment.index || 0) + 1)
                        font.family: theme.fontFamily; font.pointSize: 9.5; font.weight: Font.DemiBold; color: theme.primaryText
                    }
                    Text {
                        text: qsTr("共 %1 段").arg(insp.primarySegment.total || 1)
                        font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText
                    }
                }
                Rectangle {
                    anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                    height: 22; width: rateBadge.implicitWidth + 14; radius: 6
                    color: Qt.alpha(theme.chrome, 0.08)
                    Text { id: rateBadge; anchors.centerIn: parent; text: insp.primarySegment.rateText || "1×"; font.family: "Consolas"; font.pointSize: 8.5; color: theme.primaryText }
                }
            }

            EditorSegmentedControl {
                currentId: String(insp.primarySegment.playbackRate || 1)
                options: [
                    { id: "0.5", title: "0.5×" },
                    { id: "1", title: "1×" },
                    { id: "1.5", title: "1.5×" },
                    { id: "2", title: "2×" },
                    { id: "4", title: "4×" }
                ]
                onSelected: id => insp.setSelectedSegmentRate(Number(id))
            }

            Repeater {
                model: [
                    { label: qsTr("输出时长"), val: insp.primarySegment.outputDurationText || "" },
                    { label: qsTr("输出区间"), val: insp.primarySegment.outputRangeText || "" },
                    { label: qsTr("源区间"), val: insp.primarySegment.sourceRangeText || "" }
                ]
                delegate: Item {
                    required property var modelData
                    width: parent.width; height: 18
                    Text { anchors.left: parent.left; text: modelData.label; font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
                    Text { anchors.right: parent.right; text: modelData.val; font.family: "Consolas"; font.pointSize: 8.25; color: theme.primaryText }
                }
            }
        }

        EditorSectionCard {
            visible: !!parent.seg.exists
            title: qsTr("片段操作")
            iconKind: "scissors"

            Repeater {
                model: [
                    { id: "split", title: qsTr("在播放头处分割"), icon: "scissors", show: true, enabled: !!insp.primarySegment.canSplit, danger: false },
                    { id: "leading", title: qsTr("还原开头剪切（已剪 %1）").arg(insp.primarySegment.leadingGapText || ""), icon: "undo", show: !!insp.primarySegment.hasLeadingGap, enabled: true, danger: false },
                    { id: "before", title: qsTr("还原之前的剪切（已剪 %1）").arg(insp.primarySegment.beforeGapText || ""), icon: "undo", show: !!insp.primarySegment.hasBeforeGap, enabled: true, danger: false },
                    { id: "after", title: qsTr("还原之后的剪切（已剪 %1）").arg(insp.primarySegment.afterGapText || ""), icon: "undo", show: !!insp.primarySegment.hasAfterGap, enabled: true, danger: false },
                    { id: "merge", title: qsTr("合并与下一片段"), icon: "link", show: !!insp.primarySegment.canMergeNext, enabled: true, danger: false },
                    { id: "trailing", title: qsTr("还原结尾剪切（已剪 %1）").arg(insp.primarySegment.trailingGapText || ""), icon: "undo", show: !!insp.primarySegment.hasTrailingGap, enabled: true, danger: false },
                    { id: "delete", title: qsTr("删除这个片段"), icon: "trash", show: true, enabled: !!insp.primarySegment.canDelete, danger: true }
                ]
                delegate: Rectangle {
                    required property var modelData
                    visible: modelData.show
                    width: parent.width; height: visible ? 32 : 0; radius: 8
                    color: Qt.alpha(modelData.danger ? "#EF4444" : theme.chrome, rowMa.containsMouse && modelData.enabled ? 0.10 : 0.04)
                    opacity: modelData.enabled ? 1.0 : 0.42
                    Row {
                        anchors.left: parent.left; anchors.leftMargin: 10; anchors.verticalCenter: parent.verticalCenter; spacing: 8
                        AppLineIcon { width: 13; height: 13; anchors.verticalCenter: parent.verticalCenter; kind: modelData.icon; color: modelData.danger ? "#EF4444" : theme.secondaryText }
                        Text { anchors.verticalCenter: parent.verticalCenter; text: modelData.title; font.family: theme.fontFamily; font.pointSize: 8.75; color: modelData.danger ? "#EF4444" : theme.primaryText }
                    }
                    MouseArea {
                        id: rowMa; anchors.fill: parent; enabled: modelData.enabled; hoverEnabled: true
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: {
                            if (modelData.id === "split") insp.splitSelectedSegment()
                            else if (modelData.id === "merge") insp.mergeSelectedSegmentWithNext()
                            else if (modelData.id === "delete") insp.deleteSelectedSegment()
                            else insp.restoreSelectedSegmentGap(modelData.id)
                        }
                    }
                }
            }
        }

        // Per-segment media rotation & straightening (v0.4.5)
        EditorSectionCard {
            visible: !!parent.seg.exists
            title: qsTr("旋转与调平")
            iconKind: "rotate"

            Row {
                width: parent.width
                spacing: 6
                Repeater {
                    model: [
                        { id: "ccw", label: qsTr("左转 90°") },
                        { id: "cw", label: qsTr("右转 90°") },
                        { id: "reset", label: qsTr("重置") }
                    ]
                    delegate: Rectangle {
                        required property var modelData
                        readonly property bool isReset: modelData.id === "reset"
                        readonly property bool hasRot: (insp.primarySegment.mediaQuarterTurns || 0) !== 0 || Math.abs(insp.primarySegment.mediaLevelDegrees || 0) > 0.01
                        width: Math.floor((parent.width - 12) / 3)
                        height: 28; radius: 7
                        color: rotBtnMa.containsMouse ? theme.panelRaised : theme.controlWell
                        border.width: 1
                        border.color: Qt.alpha(theme.chrome, 0.10)
                        opacity: (!isReset || hasRot) ? 1.0 : 0.45
                        Text {
                            anchors.centerIn: parent
                            text: modelData.label
                            font.family: theme.fontFamily; font.pointSize: 8.25
                            color: theme.primaryText
                        }
                        MouseArea {
                            id: rotBtnMa; anchors.fill: parent; hoverEnabled: true
                            enabled: !parent.isReset || parent.hasRot
                            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                            onClicked: {
                                if (modelData.id === "ccw") insp.rotateSelectedSegment(-1)
                                else if (modelData.id === "cw") insp.rotateSelectedSegment(1)
                                else insp.resetSelectedSegmentRotation()
                            }
                        }
                    }
                }
            }

            EditorBarSlider {
                title: qsTr("调平")
                value: insp.primarySegment.mediaLevelDegrees || 0
                minValue: -45; maxValue: 45; format: "degrees"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setSelectedSegmentLevel(v, true)
                onEndEdit: insp.commitContinuousEdit(qsTr("调平画面"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
        }

        // Per-segment independent appearance (SegmentSceneStyle)
        EditorSectionCard {
            visible: !!parent.seg.exists
            title: qsTr("片段独立外观")
            iconKind: "sparkle"

            EditorToggleSwitch {
                title: qsTr("使用独立外观（覆盖全局样式）")
                checked: !!insp.primarySegment.hasSceneStyle
                onToggled: v => v ? insp.enableSelectedSegmentSceneStyle() : insp.resetSelectedSegmentSceneStyle()
            }

            Column {
                visible: !!insp.primarySegment.hasSceneStyle
                width: parent.width
                spacing: 10

                EditorBarSlider {
                    title: qsTr("画布边距")
                    value: insp.primarySegment.sceneStylePadding !== undefined ? insp.primarySegment.sceneStylePadding : 100
                    minValue: 0; maxValue: 320; format: "points"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setSelectedSegmentStyleNumber("padding", v, true, qsTr("调整片段边距"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整片段边距"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("画面圆角")
                    value: insp.primarySegment.sceneStyleCornerRadius !== undefined ? insp.primarySegment.sceneStyleCornerRadius : 24
                    minValue: 0; maxValue: 160; format: "points"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setSelectedSegmentStyleNumber("cornerRadius", v, true, qsTr("调整片段圆角"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整片段圆角"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("背景模糊")
                    value: insp.primarySegment.sceneStyleBackgroundBlur || 0
                    minValue: 0; maxValue: 60; format: "points"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setSelectedSegmentStyleNumber("backgroundBlur", v, true, qsTr("调整片段背景模糊"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整片段背景模糊"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorToggleSwitch {
                    title: qsTr("本段隐藏摄像头")
                    checked: !!insp.primarySegment.sceneStyleCameraHidden
                    onToggled: v => insp.setSelectedSegmentCameraHidden(v)
                }
                EditorBarSlider {
                    visible: !insp.primarySegment.sceneStyleCameraHidden
                    title: qsTr("本段摄像头大小")
                    value: insp.primarySegment.sceneStyleCameraSize !== undefined ? insp.primarySegment.sceneStyleCameraSize : 0.29
                    minValue: 0.1; maxValue: 0.7; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setSelectedSegmentStyleNumber("cameraSize", v, true, qsTr("调整片段摄像头大小"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整片段摄像头大小"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
            }
        }

        // Adjacent segment transition (SegmentAppearanceTransition)
        EditorSectionCard {
            visible: !!parent.seg.exists && !!insp.primarySegment.canConfigureTransition
            title: qsTr("片段入场过渡")
            iconKind: "layers"

            EditorSegmentedControl {
                currentId: insp.primarySegment.transitionKind || "smoothSettle"
                options: [
                    { id: "none", title: qsTr("硬切") },
                    { id: "smoothSettle", title: qsTr("平滑过渡") },
                    { id: "dipToBlack", title: qsTr("黑场淡入") }
                ]
                onSelected: id => insp.setSelectedSegmentTransition(id, insp.primarySegment.transitionDuration || 0.24)
            }

            EditorBarSlider {
                visible: (insp.primarySegment.transitionKind || "smoothSettle") !== "none"
                title: qsTr("过渡时长")
                value: insp.primarySegment.transitionDuration !== undefined ? insp.primarySegment.transitionDuration : 0.24
                minValue: 0.1; maxValue: 1.5; format: "seconds"
                onValueMoved: v => insp.setSelectedSegmentTransition(insp.primarySegment.transitionKind || "smoothSettle", v)
            }
        }
    }

    // -------------------------------------------------------------------------
    // 3. MOSAIC INSPECTOR
    // -------------------------------------------------------------------------
    Column {
        visible: root.panel === "mosaic"
        width: parent.width
        spacing: 12
        readonly property var m: insp.mosaic

        EditorSectionCard {
            visible: !!parent.m.exists
            title: qsTr("区域效果")

            EditorSegmentedControl {
                currentId: insp.mosaic.style || "blur"
                options: [
                    { id: "blur", title: qsTr("柔化") },
                    { id: "spotlight", title: qsTr("突出") }
                ]
                onSelected: id => insp.setMosaicStyle(id)
            }

            EditorBarSlider {
                visible: (insp.mosaic.style || "blur") === "blur"
                title: qsTr("强度")
                value: insp.mosaic.intensity || 0.55; minValue: 0; maxValue: 1; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setMosaicNumber("intensity", v, true, qsTr("调整区域效果"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整区域效果"))
                onCancelEdit: insp.cancelContinuousEdit()
            }

            EditorBarSlider {
                visible: (insp.mosaic.style || "blur") === "spotlight"
                title: qsTr("暗度")
                value: insp.mosaic.spotlightDimming || 0.22; minValue: 0; maxValue: 0.75; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setMosaicNumber("spotlightDimming", v, true, qsTr("调整区域效果"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整区域效果"))
                onCancelEdit: insp.cancelContinuousEdit()
            }

            EditorBarSlider {
                title: qsTr("圆角")
                value: insp.mosaic.cornerRadius || 0.08; minValue: 0; maxValue: 0.5; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setMosaicNumber("cornerRadius", v, true, qsTr("调整区域效果"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整区域效果"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
        }

        EditorSectionCard {
            visible: !!parent.m.exists
            title: qsTr("过渡")

            EditorSegmentedControl {
                currentId: insp.mosaic.transitionStyle || "none"
                options: [
                    { id: "none", title: qsTr("无") },
                    { id: "linear", title: qsTr("线性") },
                    { id: "smooth", title: qsTr("平滑") }
                ]
                onSelected: id => insp.setMosaicTransitionStyle(id)
            }

            EditorBarSlider {
                visible: (insp.mosaic.transitionStyle || "none") !== "none"
                title: qsTr("进入时长")
                value: insp.mosaic.transitionIn || 0.3; minValue: 0; maxValue: 2; format: "seconds"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setMosaicNumber("transitionIn", v, true, qsTr("调整区域效果"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整区域效果"))
                onCancelEdit: insp.cancelContinuousEdit()
            }

            EditorBarSlider {
                visible: (insp.mosaic.transitionStyle || "none") !== "none"
                title: qsTr("退出时长")
                value: insp.mosaic.transitionOut || 0.3; minValue: 0; maxValue: 2; format: "seconds"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setMosaicNumber("transitionOut", v, true, qsTr("调整区域效果"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整区域效果"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
        }

        EditorSectionCard {
            visible: !!parent.m.exists
            title: qsTr("位置与尺寸")

            EditorPositionPad {
                title: qsTr("位置")
                valueX: insp.mosaic.centerX || 0.5; valueY: insp.mosaic.centerY || 0.5
                onBeginEdit: insp.beginContinuousEdit("selection")
                onMoved: (x, y) => insp.setMosaicCenter(x, y, true)
                onEndEdit: insp.commitContinuousEdit(qsTr("移动效果区域"))
                onCancelEdit: insp.cancelContinuousEdit()
            }

            EditorBarSlider {
                title: qsTr("宽度")
                value: insp.mosaic.width || 0.3; minValue: 0.01; maxValue: 1; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setMosaicNumber("width", v, true, qsTr("调整效果区域"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整效果区域"))
                onCancelEdit: insp.cancelContinuousEdit()
            }

            EditorBarSlider {
                title: qsTr("高度")
                value: insp.mosaic.height || 0.22; minValue: 0.01; maxValue: 1; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setMosaicNumber("height", v, true, qsTr("调整效果区域"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整效果区域"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
        }

        Rectangle {
            visible: !!parent.m.exists
            width: parent.width; height: 34; radius: 9
            color: Qt.alpha("#EF4444", delMosMa.containsMouse ? 0.16 : 0.10)
            Text {
                anchors.centerIn: parent
                text: (insp.mosaic.style === "spotlight") ? qsTr("删除突出") : qsTr("删除柔化")
                font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium; color: "#EF4444"
            }
            MouseArea { id: delMosMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.removeSelectedOverlay() }
        }
    }

    // -------------------------------------------------------------------------
    // 4. STICKER INSPECTOR
    // -------------------------------------------------------------------------
    Column {
        visible: root.panel === "sticker"
        width: parent.width
        spacing: 12
        readonly property var s: insp.sticker

        EditorSectionCard {
            visible: !!parent.s.exists && !!parent.s.isTitle
            title: qsTr("可编辑标题样式")
            Column {
                width: parent.width
                spacing: 8
                Rectangle {
                    width: parent.width; height: 30; radius: 7
                    color: theme.cardFill; border.width: 1; border.color: Qt.alpha(theme.chrome, 0.14)
                    TextInput {
                        anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 8
                        verticalAlignment: TextInput.AlignVCenter
                        text: insp.sticker.titleText || ""
                        font.family: theme.fontFamily; font.pixelSize: 12
                        color: theme.primaryText; selectByMouse: true
                        onEditingFinished: insp.updateSelectedTitleSpec({ text: text })
                    }
                }
                Flow {
                    width: parent.width; spacing: 5
                    Repeater {
                        model: [
                            { id: "clean", name: qsTr("纯净") },
                            { id: "editorial", name: qsTr("衬线") },
                            { id: "boldCard", name: qsTr("卡片") },
                            { id: "kinetic", name: qsTr("色条") },
                            { id: "glassPill", name: qsTr("胶囊") }
                        ]
                        delegate: Rectangle {
                            required property var modelData
                            readonly property bool active: (insp.sticker.titlePreset || "clean") === modelData.id
                            height: 22; width: tpLbl.implicitWidth + 14; radius: 11
                            color: active ? Qt.alpha(theme.platinumAccent, 0.24) : theme.cardFill
                            border.width: 1; border.color: active ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.12)
                            Text { id: tpLbl; anchors.centerIn: parent; text: modelData.name; font.family: theme.fontFamily; font.pixelSize: 11; color: theme.primaryText }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.updateSelectedTitleSpec({ preset: modelData.id }) }
                        }
                    }
                }
                EditorToggleSwitch {
                    title: qsTr("字形轮廓阴影")
                    checked: insp.sticker.titleGlyphShadowEnabled !== false
                    onToggled: v => insp.updateSelectedTitleSpec({ glyphShadowEnabled: v })
                }
            }
        }

        EditorSectionCard {
            visible: !!parent.s.exists
            title: qsTr("贴图布局")

            EditorPositionPad {
                title: qsTr("位置")
                valueX: insp.sticker.x || 0.5; valueY: insp.sticker.y || 0.5
                onBeginEdit: insp.beginContinuousEdit("selection")
                onMoved: (x, y) => insp.setStickerPosition(x, y, true)
                onEndEdit: insp.commitContinuousEdit(qsTr("移动贴图"))
                onCancelEdit: insp.cancelContinuousEdit()
            }

            EditorBarSlider {
                title: qsTr("宽度"); value: insp.sticker.width || 0.38; minValue: 0.02; maxValue: 1.5; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setStickerNumber("width", v, true, qsTr("调整贴图"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整贴图"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                title: qsTr("旋转"); value: insp.sticker.rotationDegrees || 0; minValue: -180; maxValue: 180; format: "degrees"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setStickerNumber("rotationDegrees", v, true, qsTr("调整贴图"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整贴图"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                title: qsTr("透明度"); value: insp.sticker.opacity !== undefined ? insp.sticker.opacity : 1; minValue: 0; maxValue: 1; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setStickerNumber("opacity", v, true, qsTr("调整贴图"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整贴图"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
        }

        EditorSectionCard {
            visible: !!parent.s.exists
            title: qsTr("层级")
            detailText: (parent.s.layerCount || 0) > 1
                ? qsTr("第 %1 / %2 层").arg((insp.sticker.layerRank || 0) + 1).arg(insp.sticker.layerCount || 1)
                : (insp.sticker.aboveCamera !== false ? qsTr("摄像头上方") : qsTr("摄像头下方"))
            EditorToggleSwitch {
                title: qsTr("显示在摄像头上方")
                checked: insp.sticker.aboveCamera !== false
                onToggled: v => insp.setStickerBool("aboveCamera", v, v ? qsTr("置于摄像头上方") : qsTr("置于摄像头下方"))
            }
            Row {
                visible: (insp.sticker.layerCount || 0) > 1
                width: parent.width; spacing: 6
                Repeater {
                    model: [
                        { id: "bottom", title: qsTr("置底"), en: (insp.sticker.layerRank || 0) > 0 },
                        { id: "backward", title: qsTr("下移"), en: (insp.sticker.layerRank || 0) > 0 },
                        { id: "forward", title: qsTr("上移"), en: (insp.sticker.layerRank || 0) < (insp.sticker.layerCount || 1) - 1 },
                        { id: "top", title: qsTr("置顶"), en: (insp.sticker.layerRank || 0) < (insp.sticker.layerCount || 1) - 1 }
                    ]
                    delegate: Rectangle {
                        required property var modelData
                        width: Math.floor((parent.width - 18) / 4); height: 28; radius: 7
                        color: Qt.alpha(theme.chrome, lMa.containsMouse && modelData.en ? 0.10 : 0.05)
                        opacity: modelData.en ? 1.0 : 0.35
                        Text { anchors.centerIn: parent; text: modelData.title; font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.primaryText }
                        MouseArea { id: lMa; anchors.fill: parent; enabled: modelData.en; hoverEnabled: true; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: insp.moveStickerLayer(modelData.id) }
                    }
                }
            }
        }

        EditorSectionCard {
            visible: !!parent.s.exists
            title: qsTr("外观")
            EditorBarSlider {
                title: qsTr("圆角"); value: insp.sticker.cornerRadius || 0; minValue: 0; maxValue: 160; format: "points"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setStickerNumber("cornerRadius", v, true, qsTr("调整贴图"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整贴图"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                title: qsTr("描边"); value: insp.sticker.borderWidth || 0; minValue: 0; maxValue: 40; format: "points"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setStickerNumber("borderWidth", v, true, qsTr("调整贴图"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整贴图"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorColorPicker {
                visible: (insp.sticker.borderWidth || 0) > 0
                title: qsTr("描边颜色")
                hexColor: insp.sticker.borderColor || "#FFFFFF"
                onColorPicked: hex => insp.setStickerBorderColor(hex, false)
            }
            EditorBarSlider {
                title: qsTr("阴影"); value: insp.sticker.shadowOpacity || 0; minValue: 0; maxValue: 1; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setStickerNumber("shadowOpacity", v, true, qsTr("调整贴图"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整贴图"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                title: qsTr("阴影柔化"); value: insp.sticker.shadowRadius || 0; minValue: 0; maxValue: 80; format: "points"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setStickerNumber("shadowRadius", v, true, qsTr("调整贴图"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整贴图"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
        }

        EditorSectionCard {
            visible: !!parent.s.exists
            title: qsTr("背景处理")
            EditorBarSlider {
                visible: !insp.sticker.hidesScreen
                title: qsTr("录屏虚化"); value: insp.sticker.backdropBlur || 0; minValue: 0; maxValue: 60; format: "points"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setStickerNumber("backdropBlur", v, true, qsTr("调整贴图"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整贴图"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorToggleSwitch {
                visible: !insp.sticker.hidesScreen && (insp.sticker.backdropBlur || 0) > 0.01
                title: qsTr("同时虚化摄像头")
                checked: !!insp.sticker.backdropBlurIncludesCamera
                onToggled: v => insp.setStickerBool("backdropBlurIncludesCamera", v, qsTr("调整贴图"))
            }
            EditorToggleSwitch {
                title: qsTr("贴图期间隐藏录屏画面")
                checked: !!insp.sticker.hidesScreen
                onToggled: v => insp.setStickerBool("hidesScreen", v, qsTr("调整贴图"))
            }
            EditorToggleSwitch {
                title: qsTr("贴图期间隐藏摄像头")
                checked: !!insp.sticker.hidesCamera
                onToggled: v => insp.setStickerBool("hidesCamera", v, qsTr("调整贴图"))
            }
        }

        EditorSectionCard {
            visible: !!parent.s.exists
            title: qsTr("出入场")
            EditorSegmentedControl {
                currentId: insp.sticker.animationCurve || "swift"
                options: [
                    { id: "smooth", title: qsTr("平滑") },
                    { id: "swift", title: qsTr("利落") },
                    { id: "gentle", title: qsTr("舒缓") }
                ]
                onSelected: id => insp.setStickerAnimationCurve(id)
            }
            Text { text: qsTr("入场方式"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
            Grid {
                width: parent.width; columns: 4; columnSpacing: 5; rowSpacing: 5
                Repeater {
                    model: [
                        { id: "none", t: qsTr("无") }, { id: "fade", t: qsTr("淡入") }, { id: "pop", t: qsTr("弹出") },
                        { id: "slideLeft", t: qsTr("从左") }, { id: "slideRight", t: qsTr("从右") }, { id: "slideUp", t: qsTr("从上") },
                        { id: "slideDown", t: qsTr("从下") }, { id: "slideTopLeft", t: qsTr("左上") }, { id: "slideTopRight", t: qsTr("右上") },
                        { id: "slideBottomLeft", t: qsTr("左下") }, { id: "slideBottomRight", t: qsTr("右下") }
                    ]
                    delegate: Rectangle {
                        required property var modelData
                        readonly property bool sel: modelData.id === (insp.sticker.animation || "pop")
                        width: Math.floor((parent.width - 15) / 4); height: 26; radius: 6
                        color: sel ? theme.panelRaised : theme.controlWell
                        border.width: 1; border.color: sel ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.08)
                        Text { anchors.centerIn: parent; text: modelData.t; font.family: theme.fontFamily; font.pointSize: 8; color: sel ? theme.primaryText : theme.secondaryText }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.setStickerAnimation(modelData.id, false) }
                    }
                }
            }
            EditorBarSlider {
                title: qsTr("入场时长"); value: insp.sticker.enterDuration || 0.7; minValue: 0; maxValue: 2; format: "seconds"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setStickerNumber("enterDuration", v, true, qsTr("调整贴图"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整贴图"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            Text { text: qsTr("退场方式"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
            Grid {
                width: parent.width; columns: 4; columnSpacing: 5; rowSpacing: 5
                Repeater {
                    model: [
                        { id: "auto", t: qsTr("反向") }, { id: "none", t: qsTr("无") }, { id: "fade", t: qsTr("淡出") },
                        { id: "pop", t: qsTr("收缩") }, { id: "slideLeft", t: qsTr("向左") }, { id: "slideRight", t: qsTr("向右") },
                        { id: "slideUp", t: qsTr("向上") }, { id: "slideDown", t: qsTr("向下") }
                    ]
                    delegate: Rectangle {
                        required property var modelData
                        readonly property bool sel: modelData.id === (insp.sticker.exitAnimation || "auto")
                        width: Math.floor((parent.width - 15) / 4); height: 26; radius: 6
                        color: sel ? theme.panelRaised : theme.controlWell
                        border.width: 1; border.color: sel ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.08)
                        Text { anchors.centerIn: parent; text: modelData.t; font.family: theme.fontFamily; font.pointSize: 8; color: sel ? theme.primaryText : theme.secondaryText }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.setStickerAnimation(modelData.id, true) }
                    }
                }
            }
            EditorBarSlider {
                title: qsTr("出场时长"); value: insp.sticker.exitDuration || 0.22; minValue: 0; maxValue: 2; format: "seconds"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setStickerNumber("exitDuration", v, true, qsTr("调整贴图"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整贴图"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
        }

        Rectangle {
            visible: !!parent.s.exists
            width: parent.width; height: 34; radius: 9
            color: Qt.alpha("#EF4444", delStkMa.containsMouse ? 0.16 : 0.10)
            Text { anchors.centerIn: parent; text: qsTr("删除贴图"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium; color: "#EF4444" }
            MouseArea { id: delStkMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.removeSelectedOverlay() }
        }
    }

    // -------------------------------------------------------------------------
    // 5. FRAME INSPECTOR (Background / Layout / Mockup)
    // -------------------------------------------------------------------------
    Column {
        visible: root.panel === "frame"
        width: parent.width
        spacing: 12

        // Live miniature preview reflecting background, padding, corners, border, shadow & mockup.
        EditorFramePreviewCard {
            width: parent.width
            canvasInfo: root.c
        }

        // 5a. BACKGROUND SUB-TAB
        EditorSectionCard {
            visible: insp.frameSubTab === "background"
            title: qsTr("背景素材")

            EditorSegmentedControl {
                currentId: insp.backgroundTab
                options: [
                    { id: "wallpaper", title: qsTr("壁纸") },
                    { id: "pattern", title: qsTr("网格") },
                    { id: "dynamic", title: qsTr("动效") },
                    { id: "image", title: qsTr("自定") }
                ]
                onSelected: id => insp.backgroundTab = id
            }

            // System wallpapers
            Column {
                visible: insp.backgroundTab === "wallpaper"
                width: parent.width
                spacing: 8

                Item {
                    width: parent.width; height: 22
                    Text { anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; text: qsTr("本机壁纸"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
                    Rectangle {
                        anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                        width: 24; height: 22; radius: 6
                        color: Qt.alpha(theme.chrome, refMa.containsMouse ? 0.10 : 0.05)
                        AppLineIcon { anchors.centerIn: parent; width: 12; height: 12; kind: "undo"; color: theme.secondaryText }
                        MouseArea { id: refMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.refreshWallpapers() }
                    }
                }

                // Current live/static desktop wallpaper capture (supports Wallpaper Engine, Lively, etc.)
                Row {
                    width: parent.width
                    spacing: 6
                    Rectangle {
                        width: Math.floor((parent.width - 6) / 2); height: 30; radius: 8
                        color: Qt.alpha(theme.chrome, curStaticMa.containsMouse && !insp.capturingDesktopWallpaper ? 0.11 : 0.06)
                        border.width: 1; border.color: Qt.alpha(theme.chrome, 0.10)
                        opacity: insp.capturingDesktopWallpaper ? 0.55 : 1.0
                        Text {
                            anchors.centerIn: parent
                            text: qsTr("当前壁纸（静态）")
                            font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.primaryText
                        }
                        MouseArea {
                            id: curStaticMa; anchors.fill: parent; hoverEnabled: true
                            enabled: !insp.capturingDesktopWallpaper
                            cursorShape: Qt.PointingHandCursor
                            onClicked: insp.captureCurrentDesktopWallpaperStatic()
                        }
                    }
                    Rectangle {
                        width: parent.width - Math.floor((parent.width - 6) / 2) - 6; height: 30; radius: 8
                        color: Qt.alpha(theme.chrome, curDynMa.containsMouse && !insp.capturingDesktopWallpaper ? 0.11 : 0.06)
                        border.width: 1; border.color: Qt.alpha(theme.chrome, 0.10)
                        opacity: insp.capturingDesktopWallpaper ? 0.55 : 1.0
                        Text {
                            anchors.centerIn: parent
                            text: qsTr("当前壁纸（动态）")
                            font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.primaryText
                        }
                        MouseArea {
                            id: curDynMa; anchors.fill: parent; hoverEnabled: true
                            enabled: !insp.capturingDesktopWallpaper
                            cursorShape: Qt.PointingHandCursor
                            onClicked: insp.captureCurrentDesktopWallpaperDynamic()
                        }
                    }
                }

                Text {
                    visible: insp.desktopWallpaperCaptureStatus.length > 0
                    width: parent.width
                    text: insp.desktopWallpaperCaptureStatus
                    font.family: theme.fontFamily; font.pointSize: 8; color: theme.platinumAccent
                    wrapMode: Text.WordWrap
                }

                // Signature expanding wallpaper slice accordion (EditorWallpaperAccordion.swift).
                EditorWallpaperAccordion {
                    visible: !root.showAllWallpapers && insp.wallpaperGroups.length > 0
                    width: parent.width
                    groups: insp.wallpaperGroups
                    onGroupSelected: (path, isVideo) => insp.selectSystemWallpaper(path, isVideo)
                }

                Grid {
                    visible: root.showAllWallpapers
                    width: parent.width
                    columns: 3
                    columnSpacing: 8
                    rowSpacing: 8
                    Repeater {
                        model: insp.wallpaperGroups
                        delegate: Column {
                            required property var modelData
                            width: Math.floor((parent.width - 16) / 3)
                            spacing: 4
                            Rectangle {
                                width: parent.width; height: Math.round(parent.width * 0.65); radius: 8
                                color: theme.controlWell
                                border.width: modelData.selected ? 2 : 1
                                border.color: modelData.selected ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.10)
                                clip: true
                                Image {
                                    anchors.fill: parent
                                    anchors.margins: 1
                                    source: modelData.path ? ("image://wallpaper-thumb/" + encodeURIComponent(modelData.path)) : ""
                                    fillMode: Image.PreserveAspectCrop
                                    asynchronous: true
                                    cache: true
                                }
                                MouseArea {
                                    anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                    onClicked: insp.selectSystemWallpaper(modelData.path, !!modelData.isVideo)
                                }
                            }
                            Text {
                                width: parent.width
                                text: modelData.name || ""
                                font.family: theme.fontFamily; font.pointSize: 7.75
                                color: theme.secondaryText
                                elide: Text.ElideRight
                                horizontalAlignment: Text.AlignHCenter
                            }
                        }
                    }
                }

                Rectangle {
                    visible: insp.wallpaperGroups.length > 6
                    width: parent.width; height: 28; radius: 8
                    color: Qt.alpha(theme.chrome, moreWpMa.containsMouse ? 0.08 : 0.04)
                    Text {
                        anchors.centerIn: parent
                        text: root.showAllWallpapers ? qsTr("收起全部壁纸") : qsTr("查看全部壁纸")
                        font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText
                    }
                    MouseArea { id: moreWpMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: root.showAllWallpapers = !root.showAllWallpapers }
                }

                Text {
                    visible: insp.wallpaperGroups.length === 0 && !insp.wallpapersLoading
                    width: parent.width
                    text: insp.currentDesktopIssue.length > 0 ? insp.currentDesktopIssue : qsTr("点击刷新或选择自定义背景图片。")
                    font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.tertiaryText; wrapMode: Text.WordWrap
                }
            }

            // Patterns (5 presets)
            Column {
                visible: insp.backgroundTab === "pattern"
                width: parent.width
                spacing: 10
                Grid {
                    width: parent.width; columns: 2; columnSpacing: 8; rowSpacing: 8
                    Repeater {
                        model: [
                            { id: "黑曜石网格", bg: "#101216", fg: "#3F4552" },
                            { id: "工程白网格", bg: "#F7F8FA", fg: "#C6CCD6" },
                            { id: "暗夜星阵", bg: "#111319", fg: "#C2AD8A" },
                            { id: "建筑极简点", bg: "#F8F9FA", fg: "#9499A3" },
                            { id: "立体等角网", bg: "#13151B", fg: "#524B42" }
                        ]
                        delegate: Rectangle {
                            required property var modelData
                            readonly property bool sel: root.c.backgroundKind === "pattern" && root.c.backgroundValue === modelData.id
                            width: Math.floor((parent.width - 8) / 2); height: 54; radius: 9
                            color: modelData.bg
                            border.width: sel ? 2 : 1
                            border.color: sel ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.14)
                            Rectangle {
                                anchors.left: parent.left; anchors.bottom: parent.bottom; anchors.margins: 6
                                height: 20; width: pLbl.implicitWidth + 12; radius: 10
                                color: Qt.rgba(0, 0, 0, 0.58)
                                Text { id: pLbl; anchors.centerIn: parent; text: qsTr(modelData.id); font.family: theme.fontFamily; font.pointSize: 8; color: "#FFFFFF" }
                            }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.selectBackgroundPattern(modelData.id) }
                        }
                    }
                }
                EditorBarSlider {
                    title: qsTr("图案大小"); value: root.c.patternScale || 1; minValue: 0.5; maxValue: 5.0; format: "multiplier"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setCanvasNumber("patternScale", v, true, qsTr("调整图案大小"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整图案大小"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("不透明度"); value: root.c.patternOpacity !== undefined ? root.c.patternOpacity : 1; minValue: 0; maxValue: 1; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setCanvasNumber("patternOpacity", v, true, qsTr("调整图案不透明度"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整图案不透明度"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
            }

            // Dynamic flow backgrounds (3 presets)
            Column {
                visible: insp.backgroundTab === "dynamic"
                width: parent.width
                spacing: 10
                Grid {
                    width: parent.width; columns: 2; columnSpacing: 8; rowSpacing: 8
                    Repeater {
                        model: [
                            { id: "赛博微流网格", title: qsTr("赛博网格"), c1: "#3D2B17", c2: "#0B0C0F" },
                            { id: "星辉漫步点阵", title: qsTr("星辉点阵"), c1: "#1A1B24", c2: "#0D0E14" },
                            { id: "极光流体星云", title: qsTr("极光流体"), c1: "#146BE8", c2: "#071633" }
                        ]
                        delegate: Rectangle {
                            required property var modelData
                            readonly property bool sel: root.c.backgroundKind === "dynamic" && root.c.backgroundValue === modelData.id
                            width: Math.floor((parent.width - 8) / 2); height: 54; radius: 9
                            gradient: Gradient {
                                GradientStop { position: 0; color: modelData.c1 }
                                GradientStop { position: 1; color: modelData.c2 }
                            }
                            border.width: sel ? 2 : 1
                            border.color: sel ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.14)
                            Rectangle {
                                anchors.left: parent.left; anchors.bottom: parent.bottom; anchors.margins: 6
                                height: 20; width: dLbl.implicitWidth + 12; radius: 10
                                color: Qt.rgba(0, 0, 0, 0.58)
                                Text { id: dLbl; anchors.centerIn: parent; text: modelData.title; font.family: theme.fontFamily; font.pointSize: 8; color: "#FFFFFF" }
                            }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.selectDynamicBackground(modelData.id) }
                        }
                    }
                }
                EditorBarSlider {
                    title: qsTr("图案大小"); value: root.c.patternScale || 1; minValue: 0.5; maxValue: 5.0; format: "multiplier"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setCanvasNumber("patternScale", v, true, qsTr("调整图案大小"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整图案大小"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("不透明度"); value: root.c.patternOpacity !== undefined ? root.c.patternOpacity : 1; minValue: 0; maxValue: 1; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setCanvasNumber("patternOpacity", v, true, qsTr("调整图案不透明度"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整图案不透明度"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
            }

            // Custom image/video background
            Column {
                visible: insp.backgroundTab === "image"
                width: parent.width
                spacing: 8
                Rectangle {
                    width: parent.width; height: 34; radius: 9
                    color: Qt.alpha(theme.chrome, customWpMa.containsMouse ? 0.10 : 0.06)
                    border.width: 1; border.color: Qt.alpha(theme.chrome, 0.10)
                    Row {
                        anchors.centerIn: parent; spacing: 6
                        AppLineIcon { width: 14; height: 14; anchors.verticalCenter: parent.verticalCenter; kind: "photoAdd"; color: theme.primaryText }
                        Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("选择图片或视频…"); font.family: theme.fontFamily; font.pointSize: 9; color: theme.primaryText }
                    }
                    MouseArea { id: customWpMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: root.chooseCustomWallpaper() }
                }
            }
        }

        // 5b. LAYOUT & APPEARANCE SUB-TAB
        Column {
            visible: insp.frameSubTab === "layout"
            width: parent.width
            spacing: 12

            EditorSectionCard {
                title: qsTr("画面与外观")
                EditorBarSlider {
                    title: qsTr("画布边距"); value: root.c.padding || 0; minValue: 0; maxValue: 360; format: "points"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setCanvasNumber("padding", v, true, qsTr("调整画布边距"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整画布边距"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: root.c.hasScreenFrame ? qsTr("内容圆角") : qsTr("画面圆角")
                    value: root.c.cornerRadius || 0; minValue: 0; maxValue: 160; format: "points"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setCanvasNumber("cornerRadius", v, true, qsTr("调整画面圆角"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整画面圆角"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("外描边"); value: root.c.borderWidth || 0; minValue: 0; maxValue: 40; format: "points"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setCanvasNumber("borderWidth", v, true, qsTr("调整屏幕描边"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整屏幕描边"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorColorPicker {
                    visible: (root.c.borderWidth || 0) > 0
                    title: qsTr("描边颜色")
                    hexColor: root.c.borderColor || "#FFFFFF"
                    onColorPicked: hex => insp.setCanvasBorderColor(hex, false)
                }
                EditorBarSlider {
                    visible: (root.c.borderWidth || 0) > 0
                    title: qsTr("描边不透明度"); value: root.c.insetOpacity || 0.125; minValue: 0; maxValue: 1; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setCanvasNumber("insetOpacity", v, true, qsTr("调整描边不透明度"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整描边不透明度"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("阴影强度"); value: root.c.shadowStrength || 0; minValue: 0; maxValue: 1; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setCanvasNumber("shadowStrength", v, true, qsTr("调整屏幕阴影"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整屏幕阴影"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
            }

            EditorSectionCard {
                title: qsTr("位置与大小")
                EditorPositionPad {
                    title: qsTr("素材位置")
                    valueX: root.c.contentX !== undefined ? root.c.contentX : 0.5
                    valueY: root.c.contentY !== undefined ? root.c.contentY : 0.5
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onMoved: (x, y) => insp.setCanvasPosition(x, y, true)
                    onEndEdit: insp.commitContinuousEdit(qsTr("移动屏幕素材"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("素材缩放"); value: root.c.contentScale || 1; minValue: 0.25; maxValue: 4.0; format: "multiplier"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setCanvasNumber("contentScale", v, true, qsTr("缩放屏幕素材"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("缩放屏幕素材"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                Rectangle {
                    width: parent.width; height: 28; radius: 8
                    color: Qt.alpha(theme.chrome, resetLayMa.containsMouse ? 0.08 : 0.04)
                    Text { anchors.centerIn: parent; text: qsTr("恢复位置与大小"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
                    MouseArea { id: resetLayMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.resetScreenLayout() }
                }
            }
        }

        // 5c. MOCKUP SUB-TAB
        EditorSectionCard {
            visible: insp.frameSubTab === "mockup"
            title: qsTr("样机")

            EditorMockupTurntable {
                width: parent.width
                selectedStyle: root.c.screenFrame || "none"
                onStyleSelected: id => insp.setScreenFrameStyle(id)
            }

            Item {
                visible: !!root.c.hasScreenFrame
                width: parent.width; height: 26
                Rectangle {
                    anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                    height: 24; width: rstStyleRow.implicitWidth + 16; radius: 12
                    color: Qt.alpha(theme.chrome, rstStyleMa.containsMouse ? 0.10 : 0.05)
                    Row {
                        id: rstStyleRow; anchors.centerIn: parent; spacing: 5
                        AppLineIcon { anchors.verticalCenter: parent.verticalCenter; width: 11; height: 11; kind: "undo"; color: theme.secondaryText }
                        Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("还原样式"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
                    }
                    MouseArea { id: rstStyleMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.resetScreenFrameDefaults() }
                }
            }

            EditorBarSlider {
                visible: !!root.c.hasScreenFrame
                title: qsTr("框体比例"); value: root.c.screenFrameScale || 1; minValue: 0.6; maxValue: 1.6; format: "multiplier"
                onBeginEdit: insp.beginContinuousEdit("canvas")
                onValueMoved: v => insp.setCanvasNumber("screenFrameScale", v, true, qsTr("调整屏幕样机大小"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整屏幕样机大小"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                visible: !!root.c.hasScreenFrameToolbar
                title: qsTr("顶栏高度"); value: root.c.screenFrameToolbarScale || 1; minValue: 0.65; maxValue: 1.6; format: "multiplier"
                onBeginEdit: insp.beginContinuousEdit("canvas")
                onValueMoved: v => insp.setCanvasNumber("screenFrameToolbarScale", v, true, qsTr("调整样机顶栏高度"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整样机顶栏高度"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                visible: !!root.c.hasScreenFrame
                title: qsTr("框体外圆角"); value: root.c.screenFrameOuterCornerRadius || 24; minValue: 0; maxValue: 160; format: "points"
                onBeginEdit: insp.beginContinuousEdit("canvas")
                onValueMoved: v => insp.setCanvasNumber("screenFrameOuterCornerRadius", v, true, qsTr("调整样机外圆角"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整样机外圆角"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            Column {
                visible: !!root.c.hasScreenFrameToolbar
                width: parent.width; spacing: 6
                Text { text: root.c.isBrowserFrame ? qsTr("地址栏") : qsTr("窗口标题"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
                Rectangle {
                    width: parent.width; height: 28; radius: 7; color: theme.controlWell
                    border.width: 1; border.color: frameTextField.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.10)
                    TextInput {
                        id: frameTextField
                        readonly property string syncedText: root.c.isBrowserFrame ? (root.c.screenFrameBrowserAddress || "") : (root.c.screenFrameTitle || "")
                        anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 8
                        verticalAlignment: TextInput.AlignVCenter
                        text: syncedText
                        onSyncedTextChanged: if (!activeFocus) text = syncedText
                        font.family: theme.fontFamily; font.pointSize: 8.75; color: theme.primaryText
                        selectByMouse: true
                        onAccepted: { insp.setScreenFrameText(root.c.isBrowserFrame ? "address" : "title", text); focus = false }
                        onEditingFinished: insp.setScreenFrameText(root.c.isBrowserFrame ? "address" : "title", text)
                    }
                }
            }
        }

        // 5d. EFFECTS, COLOR GRADING & SCENE LOOKS SUB-TAB
        Column {
            visible: insp.frameSubTab === "effects"
            width: parent.width
            spacing: 12

            EditorSectionCard {
                title: qsTr("内置场景风格")
                iconKind: "sparkle"

                Grid {
                    width: parent.width
                    columns: 3
                    columnSpacing: 6
                    rowSpacing: 6
                    Repeater {
                        model: insp.builtInSceneLooks
                        delegate: Rectangle {
                            required property var modelData
                            width: Math.floor((parent.width - 12) / 3)
                            height: 30
                            radius: 8
                            color: Qt.alpha(theme.chrome, lookMa.containsMouse ? 0.12 : 0.05)
                            border.width: 1
                            border.color: Qt.alpha(theme.chrome, 0.10)
                            Text {
                                anchors.centerIn: parent
                                text: modelData.title
                                font.family: theme.fontFamily
                                font.pointSize: 8.5
                                font.weight: Font.Medium
                                color: theme.primaryText
                            }
                            MouseArea {
                                id: lookMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: insp.applyBuiltInSceneLook(modelData.id)
                            }
                        }
                    }
                }
            }

            EditorSectionCard {
                title: qsTr("画面调色")
                iconKind: "sparkle"

                EditorSegmentedControl {
                    currentId: root.c.pictureLook || "natural"
                    options: [
                        { id: "natural", title: qsTr("自然") },
                        { id: "vivid", title: qsTr("鲜明") },
                        { id: "monochrome", title: qsTr("黑白") }
                    ]
                    onSelected: id => insp.setPictureColorLook(id)
                }

                EditorBarSlider {
                    visible: (root.c.pictureLook || "natural") !== "monochrome"
                    title: qsTr("饱和度")
                    value: root.c.pictureSaturation !== undefined ? root.c.pictureSaturation : 1.0
                    minValue: 0.0; maxValue: 1.8; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setPictureColorNumber("saturation", v, true, qsTr("调整画面饱和度"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整画面饱和度"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }

                EditorBarSlider {
                    title: qsTr("亮度")
                    value: root.c.pictureBrightness || 0.0
                    minValue: -0.5; maxValue: 0.5; format: "decimal2"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setPictureColorNumber("brightness", v, true, qsTr("调整画面亮度"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整画面亮度"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }

                EditorBarSlider {
                    title: qsTr("对比度")
                    value: root.c.pictureContrast !== undefined ? root.c.pictureContrast : 1.0
                    minValue: 0.5; maxValue: 1.5; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setPictureColorNumber("contrast", v, true, qsTr("调整画面对比度"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整画面对比度"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }

                EditorBarSlider {
                    title: qsTr("色温")
                    value: root.c.pictureWarmth || 0.0
                    minValue: -1.0; maxValue: 1.0; format: "decimal2"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setPictureColorNumber("warmth", v, true, qsTr("调整画面色温"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整画面色温"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }

                Rectangle {
                    visible: !root.c.pictureColorIsNeutral
                    width: parent.width; height: 28; radius: 8
                    color: Qt.alpha(theme.chrome, resetColorMa.containsMouse ? 0.10 : 0.05)
                    Text { anchors.centerIn: parent; text: qsTr("还原调色"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
                    MouseArea { id: resetColorMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.resetPictureColor() }
                }
            }

            EditorSectionCard {
                title: qsTr("画面特效与镜头质感")
                iconKind: "sparkle"

                EditorSegmentedControl {
                    currentId: root.c.lensScope || "whole"
                    options: [
                        { id: "whole", title: qsTr("全片生效") },
                        { id: "shotsOnly", title: qsTr("仅镜头段") }
                    ]
                    onSelected: id => insp.setScreenLensScope(id)
                }

                EditorBarSlider {
                    title: qsTr("景深模糊")
                    value: root.c.lensDepth || 0.0
                    minValue: 0.0; maxValue: 1.0; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setScreenLensNumber("depth", v, true, qsTr("调整景深模糊"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整景深模糊"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }

                EditorToggleSwitch {
                    visible: (root.c.lensDepth || 0) > 0.001
                    title: qsTr("对角线移轴景深")
                    checked: !!root.c.lensDiagonalFocus
                    onToggled: v => insp.setScreenLensBool("usesDiagonalFocus", v, qsTr("切换移轴景深"))
                }

                EditorBarSlider {
                    visible: (root.c.lensDepth || 0) > 0.001 && !!root.c.lensDiagonalFocus
                    title: qsTr("焦点偏移")
                    value: root.c.lensFocusDirection || 0.0
                    minValue: -1.0; maxValue: 1.0; format: "decimal2"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setScreenLensNumber("focusDirection", v, true, qsTr("调整焦点偏移"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整焦点偏移"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }

                EditorBarSlider {
                    visible: (root.c.lensDepth || 0) > 0.001 && !!root.c.lensDiagonalFocus
                    title: qsTr("移轴倾角")
                    value: root.c.lensFocusAngle || 0.0
                    minValue: -90.0; maxValue: 90.0; format: "degrees"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setScreenLensNumber("focusAngle", v, true, qsTr("调整移轴倾角"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整移轴倾角"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }

                EditorBarSlider {
                    title: qsTr("暗角强度")
                    value: root.c.lensVignette || 0.0
                    minValue: 0.0; maxValue: 1.0; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setScreenLensNumber("vignette", v, true, qsTr("调整暗角强度"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整暗角强度"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }

                EditorToggleSwitch {
                    title: qsTr("物理运动模糊")
                    checked: !!root.c.lensMotionBlur
                    onToggled: v => insp.setScreenLensBool("motionBlur", v, qsTr("切换物理运动模糊"))
                }

                EditorBarSlider {
                    visible: !!root.c.lensMotionBlur
                    title: qsTr("快门强度")
                    value: root.c.lensMotionBlurStrength !== undefined ? root.c.lensMotionBlurStrength : 0.6
                    minValue: 0.0; maxValue: 1.0; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setScreenLensNumber("motionBlurStrength", v, true, qsTr("调整快门强度"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整快门强度"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }

                Text {
                    text: qsTr("镜头质感")
                    font.family: theme.fontFamily
                    font.pointSize: 8.25
                    color: theme.secondaryText
                }

                Grid {
                    width: parent.width
                    columns: 4
                    columnSpacing: 6
                    rowSpacing: 6
                    Repeater {
                        model: [
                            { id: "none", title: qsTr("无") },
                            { id: "crt", title: "CRT" },
                            { id: "vhs", title: "VHS" },
                            { id: "fisheye", title: qsTr("鱼眼") },
                            { id: "film", title: qsTr("胶片") },
                            { id: "macro", title: qsTr("微距") },
                            { id: "prism", title: qsTr("棱镜") }
                        ]
                        delegate: Rectangle {
                            required property var modelData
                            readonly property bool sel: (root.c.lensTexture || "none") === modelData.id
                            width: Math.floor((parent.width - 18) / 4)
                            height: 28
                            radius: 7
                            color: sel ? Qt.alpha(theme.platinumAccent, 0.22) : Qt.alpha(theme.chrome, texMa.containsMouse ? 0.10 : 0.05)
                            border.width: sel ? 1.5 : 1
                            border.color: sel ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.10)
                            Text {
                                anchors.centerIn: parent
                                text: modelData.title
                                font.family: theme.fontFamily
                                font.pointSize: 8.25
                                color: sel ? theme.primaryText : theme.secondaryText
                            }
                            MouseArea {
                                id: texMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: insp.setScreenLensTexture(modelData.id)
                            }
                        }
                    }
                }

                EditorBarSlider {
                    visible: (root.c.lensTexture || "none") !== "none"
                    title: qsTr("质感强度")
                    value: root.c.lensTextureStrength !== undefined ? root.c.lensTextureStrength : 0.55
                    minValue: 0.0; maxValue: 1.0; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setScreenLensNumber("textureStrength", v, true, qsTr("调整镜头质感强度"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整镜头质感强度"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }

                EditorBarSlider {
                    visible: (root.c.lensTexture || "none") === "crt" || (root.c.lensTexture || "none") === "vhs"
                    title: qsTr("扫描线强度")
                    value: root.c.lensScanlineStrength !== undefined ? root.c.lensScanlineStrength : 0.45
                    minValue: 0.0; maxValue: 1.0; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("canvas")
                    onValueMoved: v => insp.setScreenLensNumber("scanlineStrength", v, true, qsTr("调整扫描线强度"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整扫描线强度"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }

                Rectangle {
                    visible: !!root.c.lensHasEffects
                    width: parent.width; height: 28; radius: 8
                    color: Qt.alpha(theme.chrome, resetLensMa.containsMouse ? 0.10 : 0.05)
                    Text { anchors.centerIn: parent; text: qsTr("还原画面特效"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
                    MouseArea { id: resetLensMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.resetScreenLens() }
                }
            }

            EditorSectionCard {
                title: qsTr("时间轴特效片段")
                iconKind: "film"

                Rectangle {
                    width: parent.width; height: 30; radius: 8
                    color: Qt.alpha(theme.chrome, addClipMa.containsMouse ? 0.12 : 0.06)
                    border.width: 1; border.color: Qt.alpha(theme.chrome, 0.10)
                    Text { anchors.centerIn: parent; text: qsTr("在播放头处添加特效片段"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.primaryText }
                    MouseArea { id: addClipMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.addScreenEffectClipAtPlayhead() }
                }

                Repeater {
                    model: root.c.screenEffectClips || []
                    delegate: Rectangle {
                        required property var modelData
                        width: parent.width; height: 30; radius: 7
                        color: Qt.alpha(theme.chrome, 0.04)
                        border.width: 1; border.color: Qt.alpha(theme.chrome, 0.08)
                        Text {
                            anchors.left: parent.left; anchors.leftMargin: 10; anchors.verticalCenter: parent.verticalCenter
                            text: modelData.rangeText + (modelData.texture !== "none" ? " · " + modelData.texture.toUpperCase() : "")
                            font.family: "Consolas"; font.pointSize: 8.25; color: theme.primaryText
                        }
                        Rectangle {
                            anchors.right: parent.right; anchors.rightMargin: 6; anchors.verticalCenter: parent.verticalCenter
                            width: 40; height: 22; radius: 5
                            color: Qt.alpha("#EF4444", delClipMa.containsMouse ? 0.22 : 0.10)
                            Text { anchors.centerIn: parent; text: qsTr("删除"); font.family: theme.fontFamily; font.pointSize: 7.75; color: "#EF4444" }
                            MouseArea { id: delClipMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.deleteScreenEffectClip(modelData.id) }
                        }
                    }
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 5. OVERLAY VIDEO CLIP INSPECTOR (PiP)
    // -------------------------------------------------------------------------
    Column {
        visible: root.panel === "videoClip"
        width: parent.width
        spacing: 12
        readonly property var vc: insp.videoClip

        EditorSectionCard {
            visible: !!parent.vc.exists
            title: parent.vc.name || qsTr("画中画视频")
            iconKind: "film"

            EditorPositionPad {
                title: qsTr("位置")
                valueX: insp.videoClip.x !== undefined ? insp.videoClip.x : 0.5
                valueY: insp.videoClip.y !== undefined ? insp.videoClip.y : 0.5
                onBeginEdit: insp.beginContinuousEdit("selection")
                onMoved: (x, y) => insp.setVideoClipPosition(x, y, true)
                onEndEdit: insp.commitContinuousEdit(qsTr("移动画中画视频"))
                onCancelEdit: insp.cancelContinuousEdit()
            }

            Text { text: qsTr("播放倍速"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
            EditorSegmentedControl {
                currentId: String(insp.videoClip.playbackRate || 1)
                options: [
                    { id: "0.5", title: "0.5×" },
                    { id: "1", title: "1×" },
                    { id: "1.5", title: "1.5×" },
                    { id: "2", title: "2×" }
                ]
                onSelected: id => insp.setVideoClipNumber("playbackRate", Number(id), false, qsTr("调整画中画倍速"))
            }

            EditorBarSlider {
                title: qsTr("宽度"); value: insp.videoClip.width || 0.42; minValue: 0.1; maxValue: 1.0; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setVideoClipNumber("width", v, true, qsTr("调整画中画宽度"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整画中画宽度"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                title: qsTr("圆角"); value: insp.videoClip.cornerRadius || 18; minValue: 0; maxValue: 160; format: "points"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setVideoClipNumber("cornerRadius", v, true, qsTr("调整画中画圆角"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整画中画圆角"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                title: qsTr("不透明度"); value: insp.videoClip.opacity !== undefined ? insp.videoClip.opacity : 1; minValue: 0; maxValue: 1; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setVideoClipNumber("opacity", v, true, qsTr("调整画中画透明度"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整画中画透明度"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            Row {
                width: parent.width
                spacing: 6
                Repeater {
                    model: [
                        { id: "ccw", label: qsTr("左转 90°") },
                        { id: "cw", label: qsTr("右转 90°") },
                        { id: "reset", label: qsTr("重置") }
                    ]
                    delegate: Rectangle {
                        required property var modelData
                        readonly property bool isReset: modelData.id === "reset"
                        readonly property bool hasRot: (insp.videoClip.mediaQuarterTurns || 0) !== 0 || Math.abs(insp.videoClip.mediaLevelDegrees || 0) > 0.01
                        width: Math.floor((parent.width - 12) / 3)
                        height: 28; radius: 7
                        color: vcRotMa.containsMouse ? theme.panelRaised : theme.controlWell
                        border.width: 1
                        border.color: Qt.alpha(theme.chrome, 0.10)
                        opacity: (!isReset || hasRot) ? 1.0 : 0.45
                        Text {
                            anchors.centerIn: parent
                            text: modelData.label
                            font.family: theme.fontFamily; font.pointSize: 8.25
                            color: theme.primaryText
                        }
                        MouseArea {
                            id: vcRotMa; anchors.fill: parent; hoverEnabled: true
                            enabled: !parent.isReset || parent.hasRot
                            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                            onClicked: {
                                if (modelData.id === "ccw") insp.rotateVideoClip(-1)
                                else if (modelData.id === "cw") insp.rotateVideoClip(1)
                                else insp.resetVideoClipRotation()
                            }
                        }
                    }
                }
            }
            EditorBarSlider {
                title: qsTr("调平")
                value: insp.videoClip.mediaLevelDegrees || 0
                minValue: -45; maxValue: 45; format: "degrees"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setVideoClipLevel(v, true)
                onEndEdit: insp.commitContinuousEdit(qsTr("调平画中画视频"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorToggleSwitch {
                title: qsTr("显示在摄像头上方")
                checked: insp.videoClip.aboveCamera !== false
                onToggled: v => insp.setVideoClipAboveCamera(v)
            }
        }

        Rectangle {
            visible: !!parent.vc.exists
            width: parent.width; height: 34; radius: 9
            color: Qt.alpha("#EF4444", delVcMa.containsMouse ? 0.16 : 0.10)
            Text { anchors.centerIn: parent; text: qsTr("删除画中画视频"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium; color: "#EF4444" }
            MouseArea { id: delVcMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: editor.timeline.deleteSelection() }
        }
    }

    // -------------------------------------------------------------------------
    // 6. AUDIO CLIP INSPECTOR (Detached & Imported Audio)
    // -------------------------------------------------------------------------
    Column {
        visible: root.panel === "audioClip"
        width: parent.width
        spacing: 12
        readonly property var ac: insp.audioClip

        EditorSectionCard {
            visible: !!parent.ac.exists
            title: parent.ac.name || qsTr("音频片段")
            iconKind: "waveform"

            EditorToggleSwitch {
                title: qsTr("静音")
                checked: !!insp.audioClip.isMuted
                onToggled: v => insp.setSelectedAudioClipMuted(v)
            }
            EditorToggleSwitch {
                title: qsTr("人声自动避让（自动检测人声与字幕区间）")
                checked: !!insp.audioClip.ducksUnderSpeech
                onToggled: v => insp.setSelectedAudioClipDucksUnderSpeech(v)
            }
            EditorBarSlider {
                title: qsTr("音量"); value: insp.audioClip.volume !== undefined ? insp.audioClip.volume : 1; minValue: 0; maxValue: 2; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setSelectedAudioClipNumber("volume", v, true, qsTr("调整音频片段音量"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整音频片段音量"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                title: qsTr("淡入时长"); value: insp.audioClip.fadeIn || 0; minValue: 0; maxValue: 5; format: "seconds"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setSelectedAudioClipNumber("fadeIn", v, true, qsTr("调整音频淡入"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整音频淡入"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                title: qsTr("淡出时长"); value: insp.audioClip.fadeOut || 0; minValue: 0; maxValue: 5; format: "seconds"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setSelectedAudioClipNumber("fadeOut", v, true, qsTr("调整音频淡出"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整音频淡出"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            Rectangle {
                visible: !!insp.audioClip.isDetached
                width: parent.width; height: 32; radius: 8
                color: Qt.alpha(theme.platinumAccent, reatMa.containsMouse ? 0.22 : 0.14)
                Text { anchors.centerIn: parent; text: qsTr("重新关联到原视频"); font.family: theme.fontFamily; font.pointSize: 8.75; font.weight: Font.Medium; color: theme.platinumAccent }
                MouseArea { id: reatMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: editor.timeline.reattachSelectedAudio() }
            }
        }

        Rectangle {
            visible: !!parent.ac.exists
            width: parent.width; height: 34; radius: 9
            color: Qt.alpha("#EF4444", delAcMa.containsMouse ? 0.16 : 0.10)
            Text { anchors.centerIn: parent; text: qsTr("删除音频片段"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium; color: "#EF4444" }
            MouseArea { id: delAcMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: editor.timeline.deleteSelection() }
        }
    }

    // -------------------------------------------------------------------------
    // 7. SUBTITLE INSPECTOR (Text, SRT Import/Export & Global Burn-In Style)
    // -------------------------------------------------------------------------
    Column {
        visible: root.panel === "subtitle"
        width: parent.width
        spacing: 12
        readonly property var sub: insp.subtitle

        EditorSectionCard {
            visible: !!parent.sub.exists
            title: qsTr("字幕内容")
            iconKind: "list"

            Item {
                width: parent.width; height: 18
                Text { anchors.left: parent.left; text: qsTr("时间区间"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
                Text { anchors.right: parent.right; text: insp.subtitle.rangeText || ""; font.family: "Consolas"; font.pointSize: 8.25; color: theme.primaryText }
            }

            Rectangle {
                width: parent.width; height: 68; radius: 8
                color: theme.controlWell
                border.width: 1
                border.color: subPrimaryEdit.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.12)
                TextEdit {
                    id: subPrimaryEdit
                    readonly property string syncedText: insp.subtitle.text || ""
                    anchors.fill: parent; anchors.margins: 8
                    text: syncedText
                    onSyncedTextChanged: if (!activeFocus) text = syncedText
                    font.family: theme.fontFamily; font.pointSize: 9.25
                    color: theme.primaryText
                    wrapMode: TextEdit.Wrap
                    selectByMouse: true
                    onEditingFinished: insp.setSelectedSubtitleText(text, subSecondaryEdit.text)
                }
            }

            Text { text: qsTr("副字幕（可选，双语显示在下方）"); font.family: theme.fontFamily; font.pointSize: 8; color: theme.secondaryText }
            Rectangle {
                width: parent.width; height: 32; radius: 8
                color: theme.controlWell
                border.width: 1
                border.color: subSecondaryEdit.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.12)
                TextInput {
                    id: subSecondaryEdit
                    readonly property string syncedText: insp.subtitle.secondaryText || ""
                    anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 8
                    verticalAlignment: TextInput.AlignVCenter
                    text: syncedText
                    onSyncedTextChanged: if (!activeFocus) text = syncedText
                    font.family: theme.fontFamily; font.pointSize: 8.5
                    color: theme.primaryText
                    selectByMouse: true
                    onAccepted: { insp.setSelectedSubtitleText(subPrimaryEdit.text, text); focus = false }
                    onEditingFinished: insp.setSelectedSubtitleText(subPrimaryEdit.text, text)
                }
            }

            Row {
                width: parent.width; spacing: 8
                Rectangle {
                    width: (parent.width - 8) / 2; height: 30; radius: 8
                    color: Qt.alpha(theme.chrome, subImpMa.containsMouse ? 0.14 : 0.08)
                    Text { anchors.centerIn: parent; text: qsTr("导入 SRT…"); font.family: theme.fontFamily; font.pointSize: 8.5; font.weight: Font.Medium; color: theme.primaryText }
                    MouseArea { id: subImpMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: root.requestImportSrt() }
                }
                Rectangle {
                    width: (parent.width - 8) / 2; height: 30; radius: 8
                    color: Qt.alpha(theme.chrome, subExpMa.containsMouse ? 0.14 : 0.08)
                    Text { anchors.centerIn: parent; text: qsTr("导出 SRT…"); font.family: theme.fontFamily; font.pointSize: 8.5; font.weight: Font.Medium; color: theme.primaryText }
                    MouseArea { id: subExpMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: root.requestExportSrt() }
                }
            }
        }

        EditorSectionCard {
            visible: !!parent.sub.exists
            title: qsTr("字幕样式（全片生效）")
            iconKind: "sliders"

            Text { text: qsTr("垂直位置"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
            EditorSegmentedControl {
                currentId: insp.subtitle.position || "bottom"
                options: [
                    { id: "bottom", title: qsTr("底部") },
                    { id: "center", title: qsTr("居中") },
                    { id: "top", title: qsTr("顶部") }
                ]
                onSelected: id => insp.setSubtitleStyleString("position", id, qsTr("调整字幕位置"))
            }

            Text { text: qsTr("入场动画"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
            EditorSegmentedControl {
                currentId: insp.subtitle.entrance || "fade"
                options: [
                    { id: "none", title: qsTr("无") },
                    { id: "fade", title: qsTr("淡入") },
                    { id: "rise", title: qsTr("上浮") },
                    { id: "pop", title: qsTr("弹出") },
                    { id: "typewriter", title: qsTr("打字") }
                ]
                onSelected: id => insp.setSubtitleStyleString("entrance", id, qsTr("调整字幕入场动画"))
            }

            EditorBarSlider {
                title: qsTr("字号")
                value: insp.subtitle.fontScale !== undefined ? insp.subtitle.fontScale : 0.038
                minValue: 0.02; maxValue: 0.08; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setSubtitleStyleNumber("fontScale", v, true, qsTr("调整字幕字号"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整字幕字号"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                title: qsTr("边缘距离")
                value: insp.subtitle.bottomMargin !== undefined ? insp.subtitle.bottomMargin : 0.06
                minValue: 0.02; maxValue: 0.30; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setSubtitleStyleNumber("bottomMargin", v, true, qsTr("调整字幕边距"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整字幕边距"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                title: qsTr("背景条不透明度")
                value: insp.subtitle.backgroundOpacity !== undefined ? insp.subtitle.backgroundOpacity : 0.72
                minValue: 0; maxValue: 1; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setSubtitleStyleNumber("backgroundOpacity", v, true, qsTr("调整字幕背景透明度"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整字幕背景透明度"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                title: qsTr("文字描边")
                value: insp.subtitle.strokeWidth || 0
                minValue: 0; maxValue: 6; format: "points"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setSubtitleStyleNumber("strokeWidth", v, true, qsTr("调整字幕描边"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整字幕描边"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorToggleSwitch {
                title: qsTr("粗体文字")
                checked: insp.subtitle.bold !== false
                onToggled: v => insp.setSubtitleStyleBool("bold", v, qsTr("切换字幕粗体"))
            }

            Row {
                spacing: 8
                Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("字色"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
                Repeater {
                    model: ["#FFFFFF", "#FDE047", "#38BDF8", "#FB7185", "#111827"]
                    delegate: Rectangle {
                        required property string modelData
                        width: 22; height: 22; radius: 11
                        color: modelData
                        border.width: (insp.subtitle.textColor || "#FFFFFF").toUpperCase() === modelData ? 2 : 1
                        border.color: (insp.subtitle.textColor || "#FFFFFF").toUpperCase() === modelData ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.3)
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.setSubtitleStyleColor("textColor", modelData, false) }
                    }
                }
            }
        }

        Rectangle {
            visible: !!parent.sub.exists
            width: parent.width; height: 34; radius: 9
            color: Qt.alpha("#EF4444", delSubMa.containsMouse ? 0.16 : 0.10)
            Text { anchors.centerIn: parent; text: qsTr("删除字幕"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium; color: "#EF4444" }
            MouseArea { id: delSubMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: editor.timeline.deleteSelection() }
        }
    }

    // -------------------------------------------------------------------------
    // 8. ANIMATION CLIP INSPECTOR (Dynamic Motion Graphics)
    // -------------------------------------------------------------------------
    Column {
        visible: root.panel === "animation"
        width: parent.width
        spacing: 12
        readonly property var anim: insp.animation

        EditorSectionCard {
            visible: !!parent.anim.exists
            title: qsTr("动效模板与文案")
            iconKind: "sparkle"

            Grid {
                width: parent.width; columns: 3; columnSpacing: 6; rowSpacing: 6
                Repeater {
                    model: [
                        { id: "lowerThird", title: qsTr("标题条") },
                        { id: "headline", title: qsTr("大标题") },
                        { id: "calloutBadge", title: qsTr("脉冲徽标") },
                        { id: "stepCounter", title: qsTr("步骤卡") },
                        { id: "quoteCard", title: qsTr("金句卡") },
                        { id: "customHtml", title: qsTr("HTML动效") }
                    ]
                    delegate: Rectangle {
                        required property var modelData
                        readonly property bool sel: modelData.id === (insp.animation.templateKind || "lowerThird")
                        width: Math.floor((parent.width - 12) / 3); height: 28; radius: 7
                        color: sel ? theme.panelRaised : theme.controlWell
                        border.width: 1
                        border.color: sel ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.08)
                        Text {
                            anchors.centerIn: parent; text: modelData.title
                            font.family: theme.fontFamily; font.pointSize: 8.25
                            color: sel ? theme.primaryText : theme.secondaryText
                        }
                        MouseArea {
                            anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                            onClicked: insp.setAnimationTemplate(modelData.id)
                        }
                    }
                }
            }

            Text { text: qsTr("主标题"); font.family: theme.fontFamily; font.pointSize: 8; color: theme.secondaryText }
            Rectangle {
                width: parent.width; height: 32; radius: 8
                color: theme.controlWell
                border.width: 1
                border.color: animTitleEdit.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.12)
                TextInput {
                    id: animTitleEdit
                    readonly property string syncedText: insp.animation.title || ""
                    anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 8
                    verticalAlignment: TextInput.AlignVCenter
                    text: syncedText
                    onSyncedTextChanged: if (!activeFocus) text = syncedText
                    font.family: theme.fontFamily; font.pointSize: 8.75
                    color: theme.primaryText
                    selectByMouse: true
                    onAccepted: { insp.setAnimationText(text, animSubEdit.text, animBadgeEdit.text); focus = false }
                    onEditingFinished: insp.setAnimationText(text, animSubEdit.text, animBadgeEdit.text)
                }
            }

            Text { text: qsTr("副标题（可选）"); font.family: theme.fontFamily; font.pointSize: 8; color: theme.secondaryText }
            Rectangle {
                width: parent.width; height: 32; radius: 8
                color: theme.controlWell
                border.width: 1
                border.color: animSubEdit.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.12)
                TextInput {
                    id: animSubEdit
                    readonly property string syncedText: insp.animation.subtitle || ""
                    anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 8
                    verticalAlignment: TextInput.AlignVCenter
                    text: syncedText
                    onSyncedTextChanged: if (!activeFocus) text = syncedText
                    font.family: theme.fontFamily; font.pointSize: 8.5
                    color: theme.primaryText
                    selectByMouse: true
                    onAccepted: { insp.setAnimationText(animTitleEdit.text, text, animBadgeEdit.text); focus = false }
                    onEditingFinished: insp.setAnimationText(animTitleEdit.text, text, animBadgeEdit.text)
                }
            }

            Text {
                visible: (insp.animation.templateKind || "") === "stepCounter"
                text: qsTr("步骤编号")
                font.family: theme.fontFamily; font.pointSize: 8; color: theme.secondaryText
            }
            Rectangle {
                visible: (insp.animation.templateKind || "") === "stepCounter"
                width: parent.width; height: 30; radius: 8
                color: theme.controlWell
                border.width: 1
                border.color: animBadgeEdit.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.12)
                TextInput {
                    id: animBadgeEdit
                    readonly property string syncedText: insp.animation.badgeText || "01"
                    anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 8
                    verticalAlignment: TextInput.AlignVCenter
                    text: syncedText
                    onSyncedTextChanged: if (!activeFocus) text = syncedText
                    font.family: "Consolas"; font.pointSize: 8.75
                    color: theme.primaryText
                    selectByMouse: true
                    onAccepted: { insp.setAnimationText(animTitleEdit.text, animSubEdit.text, text); focus = false }
                    onEditingFinished: insp.setAnimationText(animTitleEdit.text, animSubEdit.text, text)
                }
            }

            // Custom HTML/CSS/SVG/JS code editor (WebView2)
            Column {
                visible: (insp.animation.templateKind || "") === "customHtml"
                width: parent.width
                spacing: 8

                Rectangle {
                    visible: !insp.webView2Available
                    width: parent.width
                    height: wvWarnCol.implicitHeight + 16
                    radius: 8
                    color: Qt.alpha(theme.amberAccent, 0.14)
                    border.width: 1
                    border.color: Qt.alpha(theme.amberAccent, 0.45)
                    Column {
                        id: wvWarnCol
                        x: 10; y: 8
                        width: parent.width - 20
                        spacing: 6
                        Text {
                            width: parent.width
                            text: insp.webView2MissingHint
                            font.family: theme.fontFamily; font.pointSize: 8
                            color: theme.amberAccent
                            wrapMode: Text.WordWrap
                        }
                        Rectangle {
                            height: 24; width: dlWvTxt.implicitWidth + 16; radius: 6
                            color: theme.amberAccent
                            Text { id: dlWvTxt; anchors.centerIn: parent; text: qsTr("下载 WebView2 Runtime"); font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.DemiBold; color: "#0B0F19" }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: Qt.openUrlExternally(insp.webView2DownloadUrl) }
                        }
                    }
                }

                // Live HTML Motion editable text & grouped color swatches
                Column {
                    visible: (insp.motionEditableTexts || []).length > 0 || (insp.motionColorSwatches || []).length > 0
                    width: parent.width
                    spacing: 6
                    Text {
                        visible: (insp.motionEditableTexts || []).length > 0
                        text: qsTr("实时文本参数")
                        font.family: theme.fontFamily; font.pixelSize: 11; font.weight: Font.DemiBold
                        color: theme.secondaryText
                    }
                    Repeater {
                        model: insp.motionEditableTexts || []
                        delegate: Row {
                            required property var modelData
                            width: parent.width; spacing: 6
                            Text {
                                width: 58; anchors.verticalCenter: parent.verticalCenter
                                text: modelData.label || ""; elide: Text.ElideRight
                                font.family: theme.fontFamily; font.pixelSize: 11; color: theme.secondaryText
                            }
                            Rectangle {
                                width: parent.width - 64; height: 26; radius: 6
                                color: theme.cardFill; border.width: 1; border.color: Qt.alpha(theme.chrome, 0.14)
                                TextInput {
                                    anchors.fill: parent; anchors.leftMargin: 7; anchors.rightMargin: 7
                                    verticalAlignment: TextInput.AlignVCenter
                                    text: modelData.text || ""
                                    font.family: theme.fontFamily; font.pixelSize: 11; color: theme.primaryText; selectByMouse: true
                                    onEditingFinished: insp.updateMotionText(modelData.id, text)
                                }
                            }
                        }
                    }
                    Text {
                        visible: (insp.motionColorSwatches || []).length > 0
                        text: qsTr("实时主题色板")
                        font.family: theme.fontFamily; font.pixelSize: 11; font.weight: Font.DemiBold
                        color: theme.secondaryText
                    }
                    Flow {
                        visible: (insp.motionColorSwatches || []).length > 0
                        width: parent.width; spacing: 6
                        Repeater {
                            model: insp.motionColorSwatches || []
                            delegate: Rectangle {
                                required property var modelData
                                height: 24; width: swRow.implicitWidth + 12; radius: 12
                                color: theme.cardFill; border.width: 1; border.color: Qt.alpha(theme.chrome, 0.14)
                                Row {
                                    id: swRow; anchors.centerIn: parent; spacing: 5
                                    Rectangle { width: 12; height: 12; radius: 6; anchors.verticalCenter: parent.verticalCenter; color: modelData.hexColor || "#38BDF8"; border.width: 1; border.color: Qt.alpha("#FFFFFF", 0.35) }
                                    Text { anchors.verticalCenter: parent.verticalCenter; text: modelData.label || ""; font.family: theme.fontFamily; font.pixelSize: 10; color: theme.primaryText }
                                }
                                MouseArea {
                                    anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        const palette = ["#38BDF8", "#A855F7", "#10B981", "#F59E0B", "#EF4444", "#F8FAFC"]
                                        const cur = (modelData.hexColor || "").toUpperCase()
                                        const idx = palette.indexOf(cur)
                                        insp.updateMotionColorSwatch(modelData.id, palette[(idx + 1) % palette.length])
                                    }
                                }
                            }
                        }
                    }
                }

                Row {
                    spacing: 6
                    Repeater {
                        model: [
                            { id: "neon", label: qsTr("霓虹卡片") },
                            { id: "progress", label: qsTr("进度条") },
                            { id: "badge", label: qsTr("悬浮徽标") }
                        ]
                        delegate: Rectangle {
                            required property var modelData
                            height: 22; width: hpTxt.implicitWidth + 12; radius: 6
                            color: Qt.alpha(theme.chrome, hpMa.containsMouse ? 0.14 : 0.07)
                            Text { id: hpTxt; anchors.centerIn: parent; text: modelData.label; font.family: theme.fontFamily; font.pointSize: 7.75; color: theme.primaryText }
                            MouseArea { id: hpMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.applyAnimationHtmlPreset(modelData.id) }
                        }
                    }
                }

                Rectangle {
                    width: parent.width; height: 112; radius: 8
                    color: theme.controlWell
                    border.width: 1
                    border.color: htmlCodeEdit.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.12)
                    Flickable {
                        anchors.fill: parent; anchors.margins: 6
                        contentWidth: width; contentHeight: Math.max(height, htmlCodeEdit.implicitHeight)
                        clip: true
                        TextEdit {
                            id: htmlCodeEdit
                            readonly property string syncedHtml: insp.animation.htmlSource || ""
                            width: parent.width
                            text: syncedHtml
                            onSyncedHtmlChanged: if (!activeFocus) text = syncedHtml
                            font.family: "Consolas"; font.pointSize: 8
                            color: theme.primaryText
                            wrapMode: TextEdit.WrapAnywhere
                            selectByMouse: true
                        }
                    }
                }

                Rectangle {
                    width: parent.width; height: 28; radius: 7
                    color: Qt.alpha(theme.platinumAccent, applyHtmlMa.containsMouse ? 0.24 : 0.16)
                    Text { anchors.centerIn: parent; text: qsTr("应用 HTML 动效代码"); font.family: theme.fontFamily; font.pointSize: 8.5; font.weight: Font.Medium; color: theme.platinumAccent }
                    MouseArea { id: applyHtmlMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.setAnimationHtmlSource(htmlCodeEdit.text) }
                }
            }
        }

        EditorSectionCard {
            visible: !!parent.anim.exists
            title: qsTr("位置与外观")
            iconKind: "sliders"

            EditorPositionPad {
                title: qsTr("位置")
                valueX: insp.animation.positionX !== undefined ? insp.animation.positionX : 0.5
                valueY: insp.animation.positionY !== undefined ? insp.animation.positionY : 0.82
                onBeginEdit: insp.beginContinuousEdit("selection")
                onMoved: (x, y) => insp.setAnimationPosition(x, y, true)
                onEndEdit: insp.commitContinuousEdit(qsTr("移动动效卡片"))
                onCancelEdit: insp.cancelContinuousEdit()
            }

            EditorBarSlider {
                title: qsTr("宽度"); value: insp.animation.width || 0.44; minValue: 0.15; maxValue: 0.95; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setAnimationNumber("width", v, true, qsTr("调整动效大小"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整动效大小"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                title: qsTr("整体不透明度"); value: insp.animation.opacity !== undefined ? insp.animation.opacity : 1; minValue: 0; maxValue: 1; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setAnimationNumber("opacity", v, true, qsTr("调整动效透明度"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整动效透明度"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                title: qsTr("卡片背景不透明度"); value: insp.animation.backgroundOpacity !== undefined ? insp.animation.backgroundOpacity : 0.88; minValue: 0; maxValue: 1; format: "percent"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setAnimationNumber("backgroundOpacity", v, true, qsTr("调整动效背景透明度"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整动效背景透明度"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorBarSlider {
                title: qsTr("入场时长"); value: insp.animation.enterDuration !== undefined ? insp.animation.enterDuration : 0.45; minValue: 0; maxValue: 1.5; format: "seconds"
                onBeginEdit: insp.beginContinuousEdit("selection")
                onValueMoved: v => insp.setAnimationNumber("enterDuration", v, true, qsTr("调整动效入场时长"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整动效入场时长"))
                onCancelEdit: insp.cancelContinuousEdit()
            }

            Row {
                spacing: 8
                Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("强调色"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
                Repeater {
                    model: ["#38BDF8", "#A855F7", "#34D399", "#F59E0B", "#FB7185", "#FFFFFF"]
                    delegate: Rectangle {
                        required property string modelData
                        width: 22; height: 22; radius: 11
                        color: modelData
                        border.width: (insp.animation.accentColor || "#38BDF8").toUpperCase() === modelData ? 2 : 1
                        border.color: (insp.animation.accentColor || "#38BDF8").toUpperCase() === modelData ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.3)
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.setAnimationColor("accentColor", modelData, false) }
                    }
                }
            }

            EditorToggleSwitch {
                title: qsTr("显示在摄像头上方")
                checked: insp.animation.aboveCamera !== false
                onToggled: v => insp.setAnimationAboveCamera(v)
            }
        }

        Rectangle {
            visible: !!parent.anim.exists
            width: parent.width; height: 34; radius: 9
            color: Qt.alpha("#EF4444", delAnimMa.containsMouse ? 0.16 : 0.10)
            Text { anchors.centerIn: parent; text: qsTr("删除动效卡片"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium; color: "#EF4444" }
            MouseArea { id: delAnimMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: editor.timeline.deleteSelection() }
        }
    }
}
