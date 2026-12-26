import QtQuick
import DogSC

// Cursor, Camera (base + camera motion + sync) and Audio inspector pages.
Column {
    id: root
    readonly property var insp: editor.inspector
    readonly property string panel: insp.activePanel

    spacing: 12

    // -------------------------------------------------------------------------
    // 1. CURSOR PAGE
    // -------------------------------------------------------------------------
    Column {
        visible: root.panel === "cursor"
        width: parent.width
        spacing: 12

        EditorSectionCard {
            title: qsTr("光标样式")
            EditorToggleSwitch {
                title: qsTr("显示光标")
                checked: insp.cursor.isVisible !== undefined ? !!insp.cursor.isVisible : !insp.cursor.isHidden
                onToggled: v => insp.setCursorVisible(v)
            }
            EditorSegmentedControl {
                visible: !insp.cursor.isHidden
                currentId: insp.cursor.assetId || "system.automatic"
                options: insp.cursorAssets
                onSelected: id => insp.setCursorAsset(id)
            }
            EditorBarSlider {
                visible: !insp.cursor.isHidden
                title: qsTr("大小"); value: insp.cursor.size || 1.3; minValue: 0.25; maxValue: 6.0; format: "multiplier"
                onBeginEdit: insp.beginContinuousEdit("cursor")
                onValueMoved: v => insp.setCursorNumber("size", v, true, qsTr("调整光标大小"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整光标大小"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            EditorToggleSwitch {
                visible: !insp.cursor.isHidden
                title: qsTr("点击时按压缩放")
                checked: insp.cursor.pressesOnClick !== undefined ? !!insp.cursor.pressesOnClick : true
                onToggled: v => insp.setCursorPressesOnClick(v)
            }
            EditorToggleSwitch {
                visible: !insp.cursor.isHidden
                title: qsTr("静止后隐藏")
                checked: !!insp.cursor.hideWhenIdle
                onToggled: v => insp.setCursorHideWhenIdle(v)
            }
            EditorBarSlider {
                visible: !insp.cursor.isHidden && !!insp.cursor.hideWhenIdle
                title: qsTr("静止隐藏延迟"); value: insp.cursor.idleDelay || 1.2; minValue: 0.2; maxValue: 8.0; format: "seconds"
                onBeginEdit: insp.beginContinuousEdit("cursor")
                onValueMoved: v => insp.setCursorNumber("idleDelay", v, true, qsTr("调整静止隐藏延迟"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整静止隐藏延迟"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            Rectangle {
                visible: !insp.cursor.isHidden
                width: parent.width; height: 28; radius: 8
                color: Qt.alpha(theme.chrome, saveCursorDefMa.containsMouse ? 0.10 : 0.05)
                border.width: 1; border.color: Qt.alpha(theme.chrome, 0.08)
                Text { anchors.centerIn: parent; text: qsTr("设为新录制默认光标样式"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.primaryText }
                MouseArea { id: saveCursorDefMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.saveCursorStyleAsDefault() }
            }
        }

        EditorSectionCard {
            visible: !insp.cursor.isHidden && !!insp.cursor.hasPointerEvents
            title: qsTr("时间对齐")
            collapsible: true
            expanded: false
            detailText: insp.cursor.timingLabel || "0 ms"
            EditorBarSlider {
                title: qsTr("时间偏移（秒）")
                value: insp.cursor.timeOffset || 0.0
                minValue: -0.5; maxValue: 0.5; format: "decimal2"
                onBeginEdit: insp.beginContinuousEdit("cursor")
                onValueMoved: v => insp.setCursorNumber("timeOffset", v, true, qsTr("调整光标时间偏移"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整光标时间偏移"))
                onCancelEdit: insp.cancelContinuousEdit()
            }
            Row {
                width: parent.width; spacing: 6
                Repeater {
                    model: [
                        { label: "-10ms", delta: -10 },
                        { label: "+10ms", delta: 10 },
                        { label: qsTr("提前 100ms"), delta: 100 },
                        { label: qsTr("延后 100ms"), delta: -100 }
                    ]
                    delegate: Rectangle {
                        required property var modelData
                        width: Math.floor((parent.width - 18) / 4); height: 26; radius: 6
                        color: Qt.alpha(theme.chrome, ctMa.containsMouse ? 0.10 : 0.05)
                        Text { anchors.centerIn: parent; text: modelData.label; font.family: theme.fontFamily; font.pointSize: 7.75; color: theme.primaryText }
                        MouseArea { id: ctMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.adjustCursorTimingMs(modelData.delta) }
                    }
                }
            }
            Rectangle {
                width: parent.width; height: 26; radius: 6
                color: Qt.alpha(theme.chrome, 0.05)
                opacity: Math.abs(insp.cursor.timingAdvanceMs || 0) > 0 ? 1.0 : 0.4
                Text { anchors.centerIn: parent; text: qsTr("归零光标时间偏移"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
                MouseArea { anchors.fill: parent; enabled: Math.abs(insp.cursor.timingAdvanceMs || 0) > 0; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: insp.resetCursorTiming() }
            }
        }

        EditorSectionCard {
            visible: !insp.cursor.isHidden
            title: qsTr("点击反馈")
            EditorSegmentedControl {
                currentId: insp.cursor.clickStyle || "ripple"
                options: [
                    { id: "ripple", title: qsTr("涟漪") },
                    { id: "glow", title: qsTr("光晕") },
                    { id: "pulse", title: qsTr("双环") },
                    { id: "burst", title: qsTr("微闪") },
                    { id: "none", title: qsTr("无") }
                ]
                onSelected: id => insp.setCursorClickStyle(id)
            }
            Column {
                visible: (insp.cursor.clickStyle || "ripple") !== "none"
                width: parent.width; spacing: 10
                EditorColorPicker {
                    title: qsTr("颜色")
                    hexColor: insp.cursor.clickColor || "#EDA647"
                    showsReset: true
                    isDefault: !!insp.cursor.clickColorIsDefault
                    swatches: ["#7C5CFC", "#38BDF8", "#10B981", "#F97316", "#EC4899", "#FFFFFF"]
                    onColorPicked: hex => insp.setCursorClickColor(hex, false)
                    onResetClicked: insp.resetCursorClickColor()
                }
                EditorBarSlider {
                    title: qsTr("不透明度"); value: insp.cursor.clickOpacity || 0.8; minValue: 0.1; maxValue: 1.0; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("cursor")
                    onValueMoved: v => insp.setCursorNumber("clickOpacity", v, true, qsTr("调整点击不透明度"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整点击不透明度"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("范围"); value: insp.cursor.clickScale || 1.0; minValue: 0.5; maxValue: 2.0; format: "multiplier"
                    onBeginEdit: insp.beginContinuousEdit("cursor")
                    onValueMoved: v => insp.setCursorNumber("clickScale", v, true, qsTr("调整点击动画大小"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整点击动画大小"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
            }
        }

        EditorSectionCard {
            visible: !insp.cursor.isHidden
            title: qsTr("移动手感")
            collapsible: true
            expanded: false
            EditorSegmentedControl {
                currentId: insp.cursor.motionStyle || "smooth"
                options: [
                    { id: "smooth", title: qsTr("平滑") },
                    { id: "medium", title: qsTr("居中") },
                    { id: "rapid", title: qsTr("迅速") },
                    { id: "none", title: qsTr("线性") }
                ]
                onSelected: id => insp.setCursorMotionStyle(id)
            }
            Column {
                visible: (insp.cursor.motionStyle || "smooth") !== "none"
                width: parent.width; spacing: 8
                Text { text: qsTr("摆动强度"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
                EditorSegmentedControl {
                    currentId: String(insp.cursor.motionTiltStrength || 2)
                    options: [
                        { id: "2", title: "200%" },
                        { id: "2.5", title: "250%" },
                        { id: "3", title: "300%" },
                        { id: "3.5", title: "350%" },
                        { id: "4", title: "400%" }
                    ]
                    onSelected: id => insp.setCursorNumber("motionTiltStrength", Number(id), false, qsTr("调整光标摆动强度"))
                }
            }
            Column {
                visible: (insp.cursor.motionStyle || "smooth") === "smooth"
                width: parent.width; spacing: 8
                EditorBarSlider {
                    title: qsTr("光标质量"); value: insp.cursor.springMass || 2.8; minValue: 0.2; maxValue: 8.0; format: "decimal1"
                    onBeginEdit: insp.beginContinuousEdit("motion")
                    onValueMoved: v => insp.setMotionNumber("cursorSpringMass", v, true, qsTr("调整光标弹簧质量"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整光标弹簧质量"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("光标刚度"); value: insp.cursor.springStiffness || 450; minValue: 40; maxValue: 1200; format: "points"
                    onBeginEdit: insp.beginContinuousEdit("motion")
                    onValueMoved: v => insp.setMotionNumber("cursorSpringStiffness", v, true, qsTr("调整光标弹簧刚度"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整光标弹簧刚度"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("光标阻尼"); value: insp.cursor.springDamping || 66; minValue: 4; maxValue: 220; format: "points"
                    onBeginEdit: insp.beginContinuousEdit("motion")
                    onValueMoved: v => insp.setMotionNumber("cursorSpringDamping", v, true, qsTr("调整光标弹簧阻尼"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整光标弹簧阻尼"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 2. CAMERA PAGE
    // -------------------------------------------------------------------------
    Column {
        visible: root.panel === "camera"
        width: parent.width
        spacing: 12

        EditorSectionCard {
            visible: !insp.camera.available
            title: qsTr("没有摄像头轨")
            Text { width: parent.width; text: qsTr("这个项目没有可编辑的摄像头素材。"); font.family: theme.fontFamily; font.pointSize: 8.75; color: theme.secondaryText; wrapMode: Text.WordWrap }
        }

        // 2a. Selected Camera Motion Clip
        Column {
            visible: !!insp.camera.available && !!insp.cameraMotion.exists
            width: parent.width; spacing: 12

            EditorSectionCard {
                title: qsTr("目标状态")
                EditorToggleSwitch {
                    title: qsTr("显示摄像头")
                    checked: !!insp.cameraMotion.visible
                    onToggled: v => insp.setCameraMotionVisible(v)
                }
                EditorBarSlider {
                    title: qsTr("不透明度"); value: insp.cameraMotion.opacity !== undefined ? insp.cameraMotion.opacity : 1; minValue: 0; maxValue: 1; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setCameraMotionNumber("opacity", v, true, qsTr("调整摄像运动透明度"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整摄像运动透明度"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorSegmentedControl {
                    visible: !!insp.cameraMotion.visible
                    currentId: insp.cameraMotion.layout || "shape"
                    options: [
                        { id: "shape", title: qsTr("形状") },
                        { id: "fullscreen", title: qsTr("全屏") }
                    ]
                    onSelected: id => insp.setCameraMotionLayout(id)
                }
                EditorSegmentedControl {
                    visible: !!insp.cameraMotion.visible && (insp.cameraMotion.layout || "shape") === "shape"
                    currentId: insp.cameraMotion.shape || "square"
                    options: [
                        { id: "square", title: qsTr("方形") },
                        { id: "circle", title: qsTr("圆形") },
                        { id: "horizontal", title: qsTr("横屏") },
                        { id: "vertical", title: qsTr("竖屏") },
                        { id: "original", title: qsTr("原比") }
                    ]
                    onSelected: id => insp.setCameraMotionShape(id)
                }
            }

            EditorSectionCard {
                visible: !!insp.cameraMotion.visible && (insp.cameraMotion.layout || "shape") === "shape"
                title: qsTr("位置与尺寸")
                EditorPositionPad {
                    title: qsTr("目标位置")
                    valueX: insp.cameraMotion.x !== undefined ? insp.cameraMotion.x : 0.86
                    valueY: insp.cameraMotion.y !== undefined ? insp.cameraMotion.y : 0.82
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onMoved: (x, y) => insp.setCameraMotionPosition(x, y, true)
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整摄像运动位置"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("目标大小"); value: insp.cameraMotion.size || 0.35; minValue: 0.05; maxValue: 1.0; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setCameraMotionNumber("size", v, true, qsTr("调整摄像运动大小"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整摄像运动大小"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    visible: (insp.cameraMotion.shape || "square") !== "circle"
                    title: qsTr("圆角"); value: insp.cameraMotion.roundness || 0.5; minValue: 0; maxValue: 1; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setCameraMotionNumber("roundness", v, true, qsTr("调整摄像运动圆角"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整摄像运动圆角"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
            }

            EditorSectionCard {
                title: qsTr("动画时间")
                detailText: insp.cameraMotion.startTimeText || ""
                EditorBarSlider {
                    title: qsTr("过渡时长"); value: insp.cameraMotion.leadInDuration || 0; minValue: 0; maxValue: Math.max(insp.cameraMotion.duration || 0.1, 0.01); format: "seconds"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setCameraMotionNumber("leadInDuration", v, true, qsTr("调整摄像运动过渡"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整摄像运动过渡"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("时长"); value: insp.cameraMotion.duration || 0.7; minValue: 0.08; maxValue: Math.max(insp.cameraMotion.maxDuration || 3, 0.08); format: "seconds"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setCameraMotionNumber("duration", v, true, qsTr("调整摄像运动时长"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整摄像运动时长"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
            }

            Row {
                width: parent.width; spacing: 8
                Rectangle {
                    width: parent.width - 42; height: 32; radius: 8
                    color: Qt.alpha(theme.chrome, retCamMa.containsMouse ? 0.10 : 0.05)
                    Text { anchors.centerIn: parent; text: qsTr("返回摄像头初始状态"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
                    MouseArea { id: retCamMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.returnToCameraBase() }
                }
                Rectangle {
                    width: 34; height: 32; radius: 8
                    color: Qt.alpha("#EF4444", delCamMa.containsMouse ? 0.16 : 0.10)
                    AppLineIcon { anchors.centerIn: parent; width: 14; height: 14; kind: "trash"; color: "#EF4444" }
                    MouseArea { id: delCamMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.deleteSelectedCameraMotion() }
                }
            }
        }

        // 2b. Base Camera Controls
        Column {
            visible: !!insp.camera.available && !insp.cameraMotion.exists
            width: parent.width; spacing: 12

            EditorSectionCard {
                showsTitle: false
                EditorToggleSwitch {
                    title: qsTr("显示摄像头")
                    checked: !!insp.camera.visible
                    onToggled: v => insp.setCameraVisible(v)
                }
                Rectangle {
                    visible: !insp.camera.visible
                    width: parent.width; height: 34; radius: 17
                    color: theme.platinumAccent
                    Text { anchors.centerIn: parent; text: qsTr("在播放头添加出现动画"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.DemiBold; color: theme.onAccent }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.addCameraMotionAtPlayhead() }
                }
            }

            EditorSectionCard {
                visible: !!insp.camera.visible
                title: qsTr("位置与形状")
                EditorPositionPad {
                    title: qsTr("摄像头位置")
                    valueX: insp.camera.x !== undefined ? insp.camera.x : 0.96
                    valueY: insp.camera.y !== undefined ? insp.camera.y : 0.47
                    onBeginEdit: insp.beginContinuousEdit("camera")
                    onMoved: (x, y) => insp.setCameraPosition(x, y, true)
                    onEndEdit: insp.commitContinuousEdit(qsTr("移动摄像头"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorSegmentedControl {
                    currentId: insp.camera.shape || "square"
                    options: [
                        { id: "square", title: qsTr("方形") },
                        { id: "circle", title: qsTr("圆形") },
                        { id: "horizontal", title: qsTr("横屏") },
                        { id: "vertical", title: qsTr("竖屏") },
                        { id: "original", title: qsTr("原比") }
                    ]
                    onSelected: id => insp.setCameraShape(id)
                }
            }

            EditorSectionCard {
                visible: !!insp.camera.visible
                title: qsTr("外观")
                EditorBarSlider {
                    title: qsTr("摄像头大小"); value: insp.camera.size || 0.29; minValue: 0.05; maxValue: 0.8; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("camera")
                    onValueMoved: v => insp.setCameraNumber("size", v, true, qsTr("调整摄像头大小"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整摄像头大小"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    visible: (insp.camera.shape || "square") !== "circle"
                    title: qsTr("圆角程度"); value: insp.camera.roundness || 0.5; minValue: 0; maxValue: 1; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("camera")
                    onValueMoved: v => insp.setCameraNumber("roundness", v, true, qsTr("调整摄像头圆角"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整摄像头圆角"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("摄像头描边"); value: insp.camera.borderWidth || 0; minValue: 0; maxValue: 18; format: "points"
                    onBeginEdit: insp.beginContinuousEdit("camera")
                    onValueMoved: v => insp.setCameraNumber("borderWidth", v, true, qsTr("调整摄像头描边"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整摄像头描边"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("摄像头阴影"); value: insp.camera.shadowStrength || 0; minValue: 0; maxValue: 1; format: "percent"
                    onBeginEdit: insp.beginContinuousEdit("camera")
                    onValueMoved: v => insp.setCameraNumber("shadowStrength", v, true, qsTr("调整摄像头阴影"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整摄像头阴影"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorToggleSwitch {
                    title: qsTr("镜像摄像头")
                    checked: !!insp.camera.mirrored
                    onToggled: v => insp.setCameraMirrored(v)
                }
            }

            EditorSectionCard {
                visible: !!insp.camera.visible
                title: qsTr("播放头布局动画")
                Row {
                    width: parent.width; spacing: 6
                    Repeater {
                        model: [
                            { id: "current", title: qsTr("当前") },
                            { id: "fullscreen", title: qsTr("全屏") },
                            { id: "pip", title: qsTr("画中画") }
                        ]
                        delegate: Rectangle {
                            required property var modelData
                            width: Math.floor((parent.width - 12) / 3); height: 30; radius: 8
                            color: Qt.alpha(theme.chrome, camPma.containsMouse ? 0.10 : 0.05)
                            Text { anchors.centerIn: parent; text: modelData.title; font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.primaryText }
                            MouseArea {
                                id: camPma; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    if (modelData.id === "current") insp.addCameraMotionAtPlayhead()
                                    else insp.insertCameraLayoutPreset(modelData.id)
                                }
                            }
                        }
                    }
                }
            }

            EditorSectionCard {
                visible: !!insp.camera.visible
                title: qsTr("缩放联动")
                collapsible: true; expanded: false
                EditorBarSlider {
                    title: qsTr("屏幕放大时的摄像头倍率"); value: insp.camera.scaleDuringZoom || 0.7; minValue: 0.35; maxValue: 1.25; format: "multiplier"
                    onBeginEdit: insp.beginContinuousEdit("camera")
                    onValueMoved: v => insp.setCameraNumber("scaleDuringZoom", v, true, qsTr("调整摄像头缩放跟随"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整摄像头缩放跟随"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
            }

            EditorSectionCard {
                visible: !!insp.camera.visible
                title: qsTr("蒙版内取景")
                collapsible: true; expanded: false
                EditorPositionPad {
                    title: qsTr("取景位置")
                    valueX: insp.camera.contentX !== undefined ? insp.camera.contentX : 0.5
                    valueY: insp.camera.contentY !== undefined ? insp.camera.contentY : 0.5
                    onBeginEdit: insp.beginContinuousEdit("camera")
                    onMoved: (x, y) => insp.setCameraContentPosition(x, y, true)
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整蒙版内取景"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("蒙版内素材缩放"); value: insp.camera.contentScale || 1.0; minValue: 1.0; maxValue: 3.0; format: "multiplier"
                    onBeginEdit: insp.beginContinuousEdit("camera")
                    onValueMoved: v => insp.setCameraNumber("contentScale", v, true, qsTr("调整蒙版内素材缩放"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整蒙版内素材缩放"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                Rectangle {
                    width: parent.width; height: 26; radius: 7
                    color: Qt.alpha(theme.chrome, 0.05)
                    Text { anchors.centerIn: parent; text: qsTr("重置取景"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.resetCameraFraming() }
                }
            }

            EditorSectionCard {
                title: qsTr("音画同步")
                collapsible: true; expanded: false
                detailText: insp.cameraSync.summaryLabel || ""
                Item {
                    width: parent.width; height: 22
                    Text { anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; text: qsTr("全片偏移"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.primaryText }
                    Row {
                        anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; spacing: 8
                        Text { anchors.verticalCenter: parent.verticalCenter; text: insp.cameraSync.offsetLabel || "+0 ms"; font.family: "Consolas"; font.pointSize: 8.25; color: theme.secondaryText }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("归零"); font.family: theme.fontFamily; font.pointSize: 8.25
                            color: Math.abs(insp.cameraSync.offsetMs || 0) > 0 ? theme.platinumAccent : theme.tertiaryText
                            MouseArea { anchors.fill: parent; enabled: Math.abs(insp.cameraSync.offsetMs || 0) > 0; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: insp.resetCameraSync() }
                        }
                    }
                }
                Row {
                    width: parent.width; spacing: 6
                    Repeater {
                        model: [
                            { l: qsTr("延后 10ms"), fn: "ms", v: -10 },
                            { l: qsTr("提前 10ms"), fn: "ms", v: 10 },
                            { l: qsTr("延后 1帧"), fn: "fr", v: -1 },
                            { l: qsTr("提前 1帧"), fn: "fr", v: 1 }
                        ]
                        delegate: Rectangle {
                            required property var modelData
                            width: Math.floor((parent.width - 18) / 4); height: 26; radius: 6
                            color: Qt.alpha(theme.chrome, 0.06)
                            Text { anchors.centerIn: parent; text: modelData.l; font.family: theme.fontFamily; font.pointSize: 7.5; color: theme.primaryText }
                            MouseArea {
                                anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                onClicked: modelData.fn === "ms" ? insp.adjustCameraSyncMs(modelData.v) : insp.adjustCameraSyncFrames(modelData.v)
                            }
                        }
                    }
                }
                Rectangle {
                    visible: !!insp.cameraSync.hasSourceTime && !insp.cameraSync.hasAnchorAtPlayhead
                    width: parent.width; height: 28; radius: 7
                    color: Qt.alpha(theme.chrome, 0.06)
                    Text { anchors.centerIn: parent; text: qsTr("在播放头固定同步点"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.primaryText }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.adjustCameraAnchorMs(0) }
                }
                Row {
                    visible: !!insp.cameraSync.hasAnchorAtPlayhead
                    width: parent.width; spacing: 6
                    Rectangle {
                        width: Math.floor((parent.width - 12) / 3); height: 26; radius: 6; color: Qt.alpha(theme.chrome, 0.06)
                        Text { anchors.centerIn: parent; text: qsTr("点 -10ms"); font.family: theme.fontFamily; font.pointSize: 8; color: theme.primaryText }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.adjustCameraAnchorMs(-10) }
                    }
                    Rectangle {
                        width: Math.floor((parent.width - 12) / 3); height: 26; radius: 6; color: Qt.alpha(theme.chrome, 0.06)
                        Text { anchors.centerIn: parent; text: qsTr("点 +10ms"); font.family: theme.fontFamily; font.pointSize: 8; color: theme.primaryText }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.adjustCameraAnchorMs(10) }
                    }
                    Rectangle {
                        width: Math.floor((parent.width - 12) / 3); height: 26; radius: 6; color: Qt.alpha("#EF4444", 0.12)
                        Text { anchors.centerIn: parent; text: qsTr("删同步点"); font.family: theme.fontFamily; font.pointSize: 8; color: "#EF4444" }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.removeCameraAnchorAtPlayhead() }
                    }
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 3. AUDIO PAGE
    // -------------------------------------------------------------------------
    Column {
        visible: root.panel === "audio"
        width: parent.width
        spacing: 12

        EditorSectionCard {
            visible: !insp.audio.anyAudio && !insp.audio.isSegmentScope
            title: qsTr("没有音频轨")
            Text { width: parent.width; text: qsTr("这个项目中没有可编辑的系统声音或麦克风素材。"); font.family: theme.fontFamily; font.pointSize: 8.75; color: theme.secondaryText; wrapMode: Text.WordWrap }
        }

        EditorSectionCard {
            visible: !!insp.audio.anyAudio
            title: insp.audio.isSegmentScope ? qsTr("片段声音") : qsTr("调音台")
            detailText: insp.audio.isSegmentScope
                ? qsTr("第 %1 / %2 段").arg((insp.audio.segmentIndex || 0) + 1).arg(insp.audio.segmentTotal || 1)
                : ""

            // EditorSegmentMap (EditorInspectorArtwork.swift): miniature capsule strip showing which segment is selected.
            Rectangle {
                id: segmentMapBar
                visible: !!insp.audio.isSegmentScope && (editor.timeline.primarySegments || []).length > 1
                width: parent.width
                height: 14
                radius: 7
                color: Qt.alpha(theme.chrome, 0.06)
                Repeater {
                    model: editor.timeline.primarySegments || []
                    delegate: Rectangle {
                        required property var modelData
                        required property int index
                        readonly property real totalDur: Math.max(editor.timeline.duration || 0.001, 0.001)
                        readonly property bool isSel: index === (insp.audio.segmentIndex || 0)
                        x: Math.round(segmentMapBar.width * ((modelData.outputStart || 0) / totalDur)) + 1
                        width: Math.max(Math.round(segmentMapBar.width * ((modelData.outputDuration || 0) / totalDur)) - 2, 3)
                        height: isSel ? 12 : 7
                        radius: height / 2
                        anchors.verticalCenter: parent.verticalCenter
                        color: isSel ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.17)
                    }
                }
            }

            Row {
                width: parent.width
                spacing: 8
                EditorMixerStrip {
                    width: Math.floor((parent.width - 8) / 2)
                    title: qsTr("系统声音")
                    iconKind: "speaker"
                    available: !!insp.audio.sourceHasAudio
                    volume: insp.audio.systemVolume !== undefined ? insp.audio.systemVolume : 0.82
                    muted: !!insp.audio.systemMuted
                    accentColor: theme.platinumAccent
                    onBeginEdit: insp.beginContinuousEdit(insp.audio.isSegmentScope ? "selection" : "audio")
                    onVolumeMoved: v => insp.setAudioVolume(false, v, true)
                    onEndEdit: insp.commitContinuousEdit(insp.audio.isSegmentScope ? qsTr("调整当前片段系统声音") : qsTr("调整系统声音音量"))
                    onCancelEdit: insp.cancelContinuousEdit()
                    onToggleMute: insp.setAudioMuted(false, !insp.audio.systemMuted)
                }
                EditorMixerStrip {
                    width: Math.floor((parent.width - 8) / 2)
                    title: qsTr("麦克风")
                    iconKind: "microphone"
                    available: !!insp.audio.microphoneHasAudio
                    volume: insp.audio.microphoneVolume !== undefined ? insp.audio.microphoneVolume : 0.9
                    muted: !!insp.audio.microphoneMuted
                    accentColor: theme.trackCameraMotionStroke
                    onBeginEdit: insp.beginContinuousEdit(insp.audio.isSegmentScope ? "selection" : "audio")
                    onVolumeMoved: v => insp.setAudioVolume(true, v, true)
                    onEndEdit: insp.commitContinuousEdit(insp.audio.isSegmentScope ? qsTr("调整当前片段麦克风") : qsTr("调整麦克风音量"))
                    onCancelEdit: insp.cancelContinuousEdit()
                    onToggleMute: insp.setAudioMuted(true, !insp.audio.microphoneMuted)
                }
            }

            Row {
                visible: !!insp.audio.isSegmentScope
                width: parent.width; spacing: 8
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: insp.audio.segmentRangeText || ""
                    font.family: "Consolas"; font.pointSize: 8
                    color: theme.secondaryText
                }
                Rectangle {
                    height: 24; width: seekSegTxt.implicitWidth + 14; radius: 7
                    color: Qt.alpha(theme.chrome, seekSegMa.containsMouse ? 0.10 : 0.05)
                    Text { id: seekSegTxt; anchors.centerIn: parent; text: qsTr("定位到此段"); font.family: theme.fontFamily; font.pointSize: 8; color: theme.primaryText }
                    MouseArea { id: seekSegMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.seekSelectedAudioSegment() }
                }
            }

            Text {
                visible: !!insp.audio.isSegmentScope && !!insp.audio.playheadOutsideSegment
                width: parent.width
                text: qsTr("播放头在其他位置，当前调整仍只作用于选中片段。")
                font.family: theme.fontFamily; font.pointSize: 7.75
                color: theme.tertiaryText; wrapMode: Text.WordWrap
            }

            Rectangle {
                visible: !!insp.audio.isSegmentScope && !!insp.audio.hasSegmentOverride
                width: parent.width; height: 28; radius: 8
                color: Qt.alpha(theme.chrome, resetAudMa.containsMouse ? 0.10 : 0.05)
                Text { anchors.centerIn: parent; text: qsTr("恢复沿用全片音量"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
                MouseArea { id: resetAudMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.resetSelectedSegmentAudio() }
            }
        }
    }
}
