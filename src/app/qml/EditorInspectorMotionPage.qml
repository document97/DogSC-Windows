import QtQuick
import DogSC

// Opening sequence + Motion (Zoom & Screen 3D + Focus Effect) inspector pages.
Column {
    id: root
    readonly property var insp: editor.inspector
    readonly property string panel: insp.activePanel

    spacing: 12

    // -------------------------------------------------------------------------
    // 1. OPENING SEQUENCE PAGE
    // -------------------------------------------------------------------------
    EditorSectionCard {
        visible: root.panel === "opening"
        showsTitle: false

        EditorToggleSwitch {
            title: qsTr("启用开场")
            checked: !!insp.opening.enabled
            onToggled: v => insp.setOpeningEnabled(v)
        }

        Column {
            visible: !!insp.opening.enabled
            width: parent.width
            spacing: 10

            Text { text: qsTr("方式"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
            EditorSegmentedControl {
                currentId: insp.opening.preset || "light3D"
                options: [
                    { id: "converge", title: qsTr("聚拢") },
                    { id: "sideSlide", title: qsTr("侧滑") },
                    { id: "light3D", title: qsTr("轻 3D") }
                ]
                onSelected: id => insp.setOpeningPreset(id)
            }

            Text { text: qsTr("节奏"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
            EditorSegmentedControl {
                currentId: insp.opening.curve || "swift"
                options: [
                    { id: "smooth", title: qsTr("平滑") },
                    { id: "swift", title: qsTr("利落") },
                    { id: "gentle", title: qsTr("舒缓") }
                ]
                onSelected: id => insp.setOpeningCurve(id)
            }

            Text { visible: (insp.opening.participantCount || 0) > 0; text: qsTr("时序"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
            EditorOpeningTimeline {
                width: parent.width
            }

            EditorBarSlider {
                title: qsTr("总时长"); value: insp.opening.duration || 2.2; minValue: 0.4; maxValue: 8.0; format: "seconds"
                onBeginEdit: insp.beginContinuousEdit("project")
                onValueMoved: v => insp.setOpeningNumber("duration", v, true, qsTr("调整开场总时长"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整开场总时长"))
                onCancelEdit: insp.cancelContinuousEdit()
            }

            EditorBarSlider {
                visible: (insp.opening.participantCount || 0) > 1
                title: qsTr("元素间隔")
                value: insp.opening.stagger || 0.16
                minValue: 0
                maxValue: Math.max(insp.opening.maxStagger || 0.5, 0.01)
                format: "seconds"
                onBeginEdit: insp.beginContinuousEdit("project")
                onValueMoved: v => insp.setOpeningNumber("stagger", v, true, qsTr("调整开场元素间隔"))
                onEndEdit: insp.commitContinuousEdit(qsTr("调整开场元素间隔"))
                onCancelEdit: insp.cancelContinuousEdit()
            }

            Text { text: qsTr("元素与顺序"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
            Column {
                width: parent.width; spacing: 6
                Repeater {
                    model: insp.opening.elements || []
                    delegate: Item {
                        required property var modelData
                        width: parent.width; height: 28
                        Row {
                            anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; spacing: 6
                            Rectangle {
                                width: 18; height: 18; radius: 9; anchors.verticalCenter: parent.verticalCenter
                                color: Qt.alpha(theme.chrome, 0.08)
                                Text { anchors.centerIn: parent; text: String(modelData.index + 1); font.family: "Consolas"; font.pointSize: 7.75; color: theme.secondaryText }
                            }
                            AppLineIcon { width: 13; height: 13; anchors.verticalCenter: parent.verticalCenter; kind: modelData.icon || "display"; color: theme.secondaryText }
                            Text { anchors.verticalCenter: parent.verticalCenter; text: modelData.title || ""; font.family: theme.fontFamily; font.pointSize: 8.75; color: theme.primaryText }
                        }
                        Row {
                            anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; spacing: 4
                            Rectangle {
                                width: 22; height: 22; radius: 6; color: Qt.alpha(theme.chrome, 0.06)
                                opacity: modelData.index > 0 ? 1.0 : 0.3
                                Text { anchors.centerIn: parent; text: "↑"; font.pointSize: 8.5; color: theme.secondaryText }
                                MouseArea { anchors.fill: parent; enabled: modelData.index > 0; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: insp.moveOpeningElement(modelData.id, -1) }
                            }
                            Rectangle {
                                width: 22; height: 22; radius: 6; color: Qt.alpha(theme.chrome, 0.06)
                                opacity: modelData.index < (insp.opening.elements.length - 1) ? 1.0 : 0.3
                                Text { anchors.centerIn: parent; text: "↓"; font.pointSize: 8.5; color: theme.secondaryText }
                                MouseArea { anchors.fill: parent; enabled: modelData.index < (insp.opening.elements.length - 1); cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: insp.moveOpeningElement(modelData.id, 1) }
                            }
                            Rectangle {
                                width: 32; height: 18; radius: 9; anchors.verticalCenter: parent.verticalCenter
                                color: modelData.included ? theme.platinumAccent : theme.controlWell
                                Rectangle {
                                    width: 12; height: 12; radius: 6; anchors.verticalCenter: parent.verticalCenter
                                    x: modelData.included ? parent.width - 15 : 3
                                    color: modelData.included ? theme.onAccent : theme.secondaryText
                                }
                                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.toggleOpeningElement(modelData.id) }
                            }
                        }
                    }
                }
            }

            Rectangle {
                width: parent.width; height: 32; radius: 8
                color: Qt.alpha(theme.chrome, prevOpenMa.containsMouse ? 0.10 : 0.06)
                Row {
                    anchors.centerIn: parent; spacing: 6
                    AppLineIcon { width: 12; height: 12; anchors.verticalCenter: parent.verticalCenter; kind: "play"; color: theme.primaryText }
                    Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("预览开场"); font.family: theme.fontFamily; font.pointSize: 8.75; color: theme.primaryText }
                }
                MouseArea { id: prevOpenMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.previewOpening() }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 2. MOTION PAGE (ZOOM & SCREEN 3D)
    // -------------------------------------------------------------------------
    Column {
        visible: root.panel === "zoom"
        width: parent.width
        spacing: 12

        // Mode switcher (缩放 / 屏幕 3D)
        EditorSectionCard {
            title: qsTr("运镜类型")
            EditorSegmentedControl {
                currentId: insp.motionMode
                options: [
                    { id: "zoom", title: qsTr("缩放"), icon: "zoom" },
                    { id: "screen3D", title: qsTr("屏幕 3D"), icon: "cube" }
                ]
                onSelected: id => insp.motionMode = id
            }
        }

        // 2a. ZOOM SELECTED CLIP
        Column {
            visible: insp.motionMode === "zoom" && !!insp.zoom.exists
            width: parent.width
            spacing: 12

            EditorSegmentedControl {
                currentId: insp.zoom.origin || "manual"
                options: [
                    { id: "automatic", title: qsTr("自动跟随") },
                    { id: "manual", title: qsTr("手动定位") }
                ]
                onSelected: id => insp.setZoomOrigin(id)
            }

            EditorSegmentedControl {
                currentId: insp.zoom.paceMode || "hold"
                options: [
                    { id: "hold", title: qsTr("定格聚焦") },
                    { id: "slowPush", title: qsTr("缓缓推进") }
                ]
                onSelected: id => insp.setZoomPaceMode(id)
            }

            EditorSectionCard {
                title: qsTr("缩放焦点")
                EditorPositionPad {
                    title: qsTr("焦点坐标")
                    valueX: insp.zoom.focusX !== undefined ? insp.zoom.focusX : 0.5
                    valueY: insp.zoom.focusY !== undefined ? insp.zoom.focusY : 0.5
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onMoved: (x, y) => insp.setZoomFocus(x, y, true)
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整缩放焦点"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                Text {
                    visible: insp.zoom.origin === "automatic"
                    width: parent.width
                    text: qsTr("录制鼠标位置 · 调整焦点切换为手动定位")
                    font.family: theme.fontFamily; font.pointSize: 8; color: theme.tertiaryText; wrapMode: Text.WordWrap
                }
            }

            EditorSectionCard {
                title: qsTr("缩放曲线")
                Item {
                    width: parent.width; height: 144
                    EditorZoomEnvelopeItem {
                        id: zoomEnv
                        anchors.fill: parent
                        zoomScale: insp.zoom.scale || 1.6
                        duration: insp.zoom.duration || 1.0
                        enterDuration: insp.zoom.enterDuration || 0.7
                        exitDuration: insp.zoom.exitDuration || 0.7
                        startTime: insp.zoom.startTime || 0
                        playbackTime: visible ? editor.outputTime : 0
                        accentColor: theme.trackZoomFill
                        surfaceColor: theme.panelSurface
                        chromeColor: theme.chrome
                        textColor: theme.tertiaryText
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        property string activeNode: ""
                        property real frozenTotal: 1.0
                        onPressed: mouse => {
                            activeNode = zoomEnv.hitTestNode(mouse.x, mouse.y)
                            if (activeNode.length > 0) {
                                frozenTotal = Math.max((insp.zoom.duration || 1.0) + (insp.zoom.exitDuration || 0), 0.1)
                                insp.beginContinuousEdit("selection")
                            }
                        }
                        onPositionChanged: mouse => {
                            if (!pressed || activeNode.length === 0) return
                            const t = zoomEnv.timeForX(mouse.x, frozenTotal)
                            const mag = zoomEnv.magnificationForY(mouse.y)
                            if (activeNode === "enterEnd") {
                                insp.setZoomNumber("enterDuration", Math.min(Math.max(t, 0), Math.min(insp.zoom.duration || 1, 3)), true, qsTr("调整缩放曲线"))
                                insp.setZoomNumber("scale", mag, true, qsTr("调整缩放曲线"))
                            } else if (activeNode === "holdEnd") {
                                insp.setZoomNumber("scale", mag, true, qsTr("调整缩放曲线"))
                            } else if (activeNode === "exitEnd") {
                                insp.setZoomNumber("exitDuration", Math.min(Math.max(t - (insp.zoom.duration || 1), 0), 3), true, qsTr("调整缩放曲线"))
                            }
                        }
                        onReleased: {
                            if (activeNode.length > 0) {
                                activeNode = ""
                                insp.commitContinuousEdit(qsTr("调整缩放曲线"))
                            }
                        }
                        onCanceled: {
                            if (activeNode.length > 0) {
                                activeNode = ""
                                insp.cancelContinuousEdit()
                            }
                        }
                    }
                }
                EditorZoomPhaseBar {
                    width: parent.width
                    duration: insp.zoom.duration || 1.0
                    enterDuration: insp.zoom.enterDuration || 0.7
                    exitDuration: insp.zoom.exitDuration || 0.7
                }
                EditorBarSlider {
                    title: qsTr("放大比例"); value: insp.zoom.scale || 1.6; minValue: 1.0; maxValue: 6.0; format: "multiplier"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setZoomNumber("scale", v, true, qsTr("调整缩放比例"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整缩放比例"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("进入时长"); value: insp.zoom.enterDuration || 0.7; minValue: 0; maxValue: 3.0; format: "seconds"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setZoomNumber("enterDuration", v, true, qsTr("调整缩放进入时长"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整缩放进入时长"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("退出时长"); value: insp.zoom.exitDuration || 0.7; minValue: 0; maxValue: 3.0; format: "seconds"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setZoomNumber("exitDuration", v, true, qsTr("调整缩放退出时长"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整缩放退出时长"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                Rectangle {
                    visible: !!insp.zoom.transitionConstrained
                    width: parent.width
                    height: zNoteCol.implicitHeight + 14
                    radius: 8
                    color: Qt.alpha(theme.trackZoomFill, 0.10)
                    border.width: 1; border.color: Qt.alpha(theme.trackZoomFill, 0.24)
                    Column {
                        id: zNoteCol
                        anchors.left: parent.left; anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: 10; anchors.rightMargin: 10
                        spacing: 3
                        Text {
                            text: qsTr("已按可用时间适配 · 实际进入 %1 · 退出 %2")
                                .arg(insp.zoom.effectiveEnterText || "")
                                .arg(insp.zoom.effectiveExitText || "")
                            font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.Medium
                            color: theme.primaryText; wrapMode: Text.WordWrap; width: parent.width
                        }
                        Text {
                            text: qsTr("保留上方设定；片尾前完成退出，相邻动画紧接时连续衔接。")
                            font.family: theme.fontFamily; font.pointSize: 7.75
                            color: theme.secondaryText; wrapMode: Text.WordWrap; width: parent.width
                        }
                    }
                }
                Text {
                    visible: !insp.zoom.transitionConstrained
                    text: qsTr("设定时长均可完整播放。")
                    font.family: theme.fontFamily; font.pointSize: 7.75
                    color: theme.tertiaryText
                }
                Rectangle {
                    width: parent.width; height: 30; radius: 8
                    color: Qt.alpha(theme.chrome, allScaleMa.containsMouse && (insp.zoom.zoomCount || 0) >= 2 ? 0.10 : 0.05)
                    opacity: (insp.zoom.zoomCount || 0) >= 2 ? 1.0 : 0.42
                    Text { anchors.centerIn: parent; text: qsTr("将倍率应用到全部缩放"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.primaryText }
                    MouseArea { id: allScaleMa; anchors.fill: parent; enabled: (insp.zoom.zoomCount || 0) >= 2; hoverEnabled: true; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: insp.applySelectedZoomScaleToAll() }
                }
            }

            EditorSectionCard {
                title: qsTr("片段时间")
                collapsible: true
                expanded: false
                EditorBarSlider {
                    title: qsTr("开始位置"); value: insp.zoom.startTime || 0; minValue: 0; maxValue: Math.max(insp.zoom.maxStart || 1, 0.01); format: "seconds"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setZoomNumber("startTime", v, true, qsTr("调整缩放时间"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整缩放时间"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("片段长度"); value: insp.zoom.duration || 1; minValue: 0.16; maxValue: Math.max(insp.zoom.maxDuration || 2, 0.16); format: "seconds"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setZoomNumber("duration", v, true, qsTr("调整缩放时长"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整缩放时长"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
            }

            // Focus Effect (Radial)
            EditorSectionCard {
                title: qsTr("聚焦")
                EditorToggleSwitch {
                    title: qsTr("启用")
                    checked: !!insp.zoom.focusEffectEnabled
                    onToggled: v => insp.setFocusEffectEnabled(v)
                }
                Column {
                    visible: !!insp.zoom.focusEffectEnabled
                    width: parent.width; spacing: 10
                    EditorSegmentedControl {
                        currentId: insp.zoom.focusEffectTarget || "animation"
                        options: [
                            { id: "animation", title: qsTr("随运镜") },
                            { id: "pointer", title: qsTr("随鼠标") },
                            { id: "fixed", title: qsTr("固定") }
                        ]
                        onSelected: id => insp.setFocusEffectTarget(id)
                    }
                    EditorPositionPad {
                        visible: insp.zoom.focusEffectTarget === "fixed"
                        title: qsTr("聚焦位置")
                        valueX: insp.zoom.focusEffectCenterX || 0.5; valueY: insp.zoom.focusEffectCenterY || 0.5
                        onBeginEdit: insp.beginContinuousEdit("selection")
                        onMoved: (x, y) => insp.setFocusEffectCenter(x, y, true)
                        onEndEdit: insp.commitContinuousEdit(qsTr("调整聚焦"))
                        onCancelEdit: insp.cancelContinuousEdit()
                    }
                    EditorBarSlider {
                        title: qsTr("清晰范围"); value: insp.zoom.focusEffectSize || 0.45; minValue: 0.1; maxValue: 1; format: "percent"
                        onBeginEdit: insp.beginContinuousEdit("selection")
                        onValueMoved: v => insp.setFocusEffectNumber("size", v, true)
                        onEndEdit: insp.commitContinuousEdit(qsTr("调整聚焦"))
                        onCancelEdit: insp.cancelContinuousEdit()
                    }
                    EditorBarSlider {
                        title: qsTr("模糊程度"); value: insp.zoom.focusEffectBlur || 0.35; minValue: 0; maxValue: 1; format: "percent"
                        onBeginEdit: insp.beginContinuousEdit("selection")
                        onValueMoved: v => insp.setFocusEffectNumber("blur", v, true)
                        onEndEdit: insp.commitContinuousEdit(qsTr("调整聚焦"))
                        onCancelEdit: insp.cancelContinuousEdit()
                    }
                    EditorBarSlider {
                        title: qsTr("羽化范围"); value: insp.zoom.focusEffectSoftness || 0.5; minValue: 0; maxValue: 1; format: "percent"
                        onBeginEdit: insp.beginContinuousEdit("selection")
                        onValueMoved: v => insp.setFocusEffectNumber("softness", v, true)
                        onEndEdit: insp.commitContinuousEdit(qsTr("调整聚焦"))
                        onCancelEdit: insp.cancelContinuousEdit()
                    }
                    EditorBarSlider {
                        title: qsTr("暗角"); value: insp.zoom.focusEffectDimming || 0.18; minValue: 0; maxValue: 1; format: "percent"
                        onBeginEdit: insp.beginContinuousEdit("selection")
                        onValueMoved: v => insp.setFocusEffectNumber("dimming", v, true)
                        onEndEdit: insp.commitContinuousEdit(qsTr("调整聚焦"))
                        onCancelEdit: insp.cancelContinuousEdit()
                    }
                }
            }

            Rectangle {
                width: parent.width; height: 34; radius: 9
                color: Qt.alpha("#EF4444", delZMa.containsMouse ? 0.16 : 0.10)
                Text { anchors.centerIn: parent; text: qsTr("删除片段"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium; color: "#EF4444" }
                MouseArea { id: delZMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.deleteSelectedZoom() }
            }
        }

        // 2b. ZOOM EMPTY / TRACK STATE
        Column {
            visible: insp.motionMode === "zoom" && !insp.zoom.exists
            width: parent.width
            spacing: 12

            EditorSectionCard {
                showsTitle: false
                Text {
                    width: parent.width
                    text: insp.zoom.showsTrack ? qsTr("在“缩放”轨道拖动创建；选中片段后在这里调整") : qsTr("缩放轨道已隐藏")
                    font.family: theme.fontFamily; font.pointSize: 8.75; color: theme.secondaryText; wrapMode: Text.WordWrap
                }
                Rectangle {
                    visible: !insp.zoom.showsTrack
                    width: parent.width; height: 30; radius: 8
                    color: Qt.alpha(theme.chrome, showZMa.containsMouse ? 0.10 : 0.06)
                    Text { anchors.centerIn: parent; text: qsTr("显示缩放轨道"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.primaryText }
                    MouseArea { id: showZMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: editor.timeline.setTrackVisible("zoom", true) }
                }
            }

            EditorSectionCard {
                title: qsTr("新动画过渡")
                collapsible: true
                expanded: false
                EditorBarSlider {
                    title: qsTr("过渡时长"); value: insp.motionDefaults.defaultZoomTransitionDuration || 0.7; minValue: 0; maxValue: 3.0; format: "seconds"
                    onBeginEdit: insp.beginContinuousEdit("motion")
                    onValueMoved: v => insp.setMotionNumber("defaultZoomTransitionDuration", v, true, qsTr("调整默认过渡时长"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整默认过渡时长"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
            }
        }

        // 2c. SCREEN 3D SELECTED CLIP
        Column {
            visible: insp.motionMode === "screen3D" && !!insp.screenMotion.exists
            width: parent.width
            spacing: 12

            EditorSegmentedControl {
                currentId: insp.screenMotion.origin || "manual"
                options: [
                    { id: "automatic", title: qsTr("自动跟随") },
                    { id: "manual", title: qsTr("手动定位") }
                ]
                onSelected: id => insp.setScreenMotionOrigin(id)
            }

            EditorSegmentedControl {
                currentId: insp.screenMotion.paceMode || "hold"
                options: [
                    { id: "hold", title: qsTr("定格姿态") },
                    { id: "slowPush", title: qsTr("缓缓推进") }
                ]
                onSelected: id => insp.setScreenMotionPaceMode(id)
            }

            EditorSectionCard {
                title: qsTr("构图")
                EditorToggleSwitch {
                    visible: insp.screenMotion.origin === "automatic"
                    title: qsTr("动态视差倾斜")
                    checked: !!insp.screenMotion.dynamicTilt
                    onToggled: v => insp.setScreenMotionDynamicTilt(v)
                }
                EditorPositionPad {
                    title: qsTr("缩放锚点")
                    valueX: insp.screenMotion.x !== undefined ? insp.screenMotion.x : 0.5
                    valueY: insp.screenMotion.y !== undefined ? insp.screenMotion.y : 0.5
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onMoved: (x, y) => insp.setScreenMotionPosition(x, y, true)
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整屏幕 3D 位置"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("目标大小"); value: insp.screenMotion.scale || 1; minValue: 0.25; maxValue: 4.0; format: "multiplier"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setScreenMotionNumber("scale", v, true, qsTr("调整屏幕 3D 大小"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整屏幕 3D 大小"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
            }

            EditorSectionCard {
                title: qsTr("空间姿态")
                Row {
                    width: parent.width
                    spacing: 0
                    EditorRotaryKnob {
                        width: Math.floor(parent.width / 3)
                        title: qsTr("俯仰")
                        value: insp.screenMotion.rotationX || 0
                        minValue: -30; maxValue: 30; format: "degrees"
                        accentColor: theme.trackScreenMotionStroke
                        onBeginEdit: insp.beginContinuousEdit("selection")
                        onValueMoved: v => insp.setScreenMotionTilt(v, insp.screenMotion.rotationY || 0, true)
                        onEndEdit: insp.commitContinuousEdit(qsTr("调整屏幕 3D 倾斜"))
                        onCancelEdit: insp.cancelContinuousEdit()
                    }
                    EditorRotaryKnob {
                        width: Math.floor(parent.width / 3)
                        title: qsTr("偏航")
                        value: insp.screenMotion.rotationY || 0
                        minValue: -30; maxValue: 30; format: "degrees"
                        accentColor: theme.trackScreenMotionStroke
                        onBeginEdit: insp.beginContinuousEdit("selection")
                        onValueMoved: v => insp.setScreenMotionTilt(insp.screenMotion.rotationX || 0, v, true)
                        onEndEdit: insp.commitContinuousEdit(qsTr("调整屏幕 3D 倾斜"))
                        onCancelEdit: insp.cancelContinuousEdit()
                    }
                    EditorRotaryKnob {
                        width: Math.floor(parent.width / 3)
                        title: qsTr("平面旋转")
                        value: insp.screenMotion.rotationZ || 0
                        minValue: -30; maxValue: 30; format: "degrees"
                        accentColor: theme.trackScreenMotionStroke
                        onBeginEdit: insp.beginContinuousEdit("selection")
                        onValueMoved: v => insp.setScreenMotionNumber("rotationZ", v, true, qsTr("调整屏幕平面旋转"))
                        onEndEdit: insp.commitContinuousEdit(qsTr("调整屏幕平面旋转"))
                        onCancelEdit: insp.cancelContinuousEdit()
                    }
                }
                EditorBarSlider {
                    title: qsTr("透视强度"); value: insp.screenMotion.perspective !== undefined ? insp.screenMotion.perspective : 0.65; minValue: 0; maxValue: 2; format: "decimal2"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setScreenMotionNumber("perspective", v, true, qsTr("调整屏幕透视"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整屏幕透视"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                Row {
                    width: parent.width; spacing: 6
                    Rectangle {
                        width: insp.screenMotion.hasDefaultStyle ? Math.floor((parent.width - 6) * 0.62) : parent.width
                        height: 28; radius: 8
                        color: Qt.alpha(theme.chrome, saveDefSmMa.containsMouse ? 0.10 : 0.05)
                        Text { anchors.centerIn: parent; text: qsTr("设为新建 3D 默认样式"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.primaryText }
                        MouseArea { id: saveDefSmMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.saveSelectedScreenMotionAsDefault() }
                    }
                    Rectangle {
                        visible: !!insp.screenMotion.hasDefaultStyle
                        width: Math.floor((parent.width - 6) * 0.38)
                        height: 28; radius: 8
                        color: Qt.alpha(theme.chrome, clrDefSmMa.containsMouse ? 0.10 : 0.04)
                        Text { anchors.centerIn: parent; text: qsTr("恢复默认"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
                        MouseArea { id: clrDefSmMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.clearDefaultScreenMotion() }
                    }
                }
            }

            EditorSectionCard {
                title: qsTr("线性虚化")
                EditorToggleSwitch {
                    title: qsTr("启用")
                    checked: !!insp.screenMotion.focusEffectEnabled
                    onToggled: v => insp.setFocusEffectEnabled(v)
                }
                Column {
                    visible: !!insp.screenMotion.focusEffectEnabled
                    width: parent.width; spacing: 10
                    EditorBarSlider {
                        title: qsTr("方向"); value: insp.screenMotion.focusEffectAngle || 0; minValue: 0; maxValue: 360; format: "degrees"
                        onBeginEdit: insp.beginContinuousEdit("selection")
                        onValueMoved: v => insp.setFocusEffectNumber("angle", v, true)
                        onEndEdit: insp.commitContinuousEdit(qsTr("调整聚焦"))
                        onCancelEdit: insp.cancelContinuousEdit()
                    }
                    EditorBarSlider {
                        title: qsTr("清晰范围"); value: insp.screenMotion.focusEffectSize || 0.45; minValue: 0.1; maxValue: 1; format: "percent"
                        onBeginEdit: insp.beginContinuousEdit("selection")
                        onValueMoved: v => insp.setFocusEffectNumber("size", v, true)
                        onEndEdit: insp.commitContinuousEdit(qsTr("调整聚焦"))
                        onCancelEdit: insp.cancelContinuousEdit()
                    }
                    EditorBarSlider {
                        title: qsTr("模糊程度"); value: insp.screenMotion.focusEffectBlur || 0.35; minValue: 0; maxValue: 1; format: "percent"
                        onBeginEdit: insp.beginContinuousEdit("selection")
                        onValueMoved: v => insp.setFocusEffectNumber("blur", v, true)
                        onEndEdit: insp.commitContinuousEdit(qsTr("调整聚焦"))
                        onCancelEdit: insp.cancelContinuousEdit()
                    }
                    EditorBarSlider {
                        title: qsTr("羽化范围"); value: insp.screenMotion.focusEffectSoftness || 0.5; minValue: 0; maxValue: 1; format: "percent"
                        onBeginEdit: insp.beginContinuousEdit("selection")
                        onValueMoved: v => insp.setFocusEffectNumber("softness", v, true)
                        onEndEdit: insp.commitContinuousEdit(qsTr("调整聚焦"))
                        onCancelEdit: insp.cancelContinuousEdit()
                    }
                }
            }

            EditorSectionCard {
                title: qsTr("动画时间")
                detailText: insp.screenMotion.startTimeText || ""
                EditorBarSlider {
                    title: qsTr("过渡时长")
                    value: insp.screenMotion.leadInDuration || 0
                    minValue: 0; maxValue: Math.max(insp.screenMotion.duration || 0.1, 0.01); format: "seconds"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setScreenMotionNumber("leadInDuration", v, true, qsTr("调整屏幕 3D 过渡"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整屏幕 3D 过渡"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
                EditorBarSlider {
                    title: qsTr("时长")
                    value: insp.screenMotion.duration || 0.7
                    minValue: 0.08; maxValue: Math.max(insp.screenMotion.maxDuration || 3, 0.08); format: "seconds"
                    onBeginEdit: insp.beginContinuousEdit("selection")
                    onValueMoved: v => insp.setScreenMotionNumber("duration", v, true, qsTr("调整屏幕 3D 时长"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整屏幕 3D 时长"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
            }

            Row {
                width: parent.width; spacing: 8
                Rectangle {
                    width: parent.width - 42; height: 32; radius: 8
                    color: Qt.alpha(theme.chrome, retS3dMa.containsMouse ? 0.10 : 0.05)
                    Text { anchors.centerIn: parent; text: qsTr("返回屏幕初始状态"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.secondaryText }
                    MouseArea { id: retS3dMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.returnToScreenBase() }
                }
                Rectangle {
                    width: 34; height: 32; radius: 8
                    color: Qt.alpha("#EF4444", delS3dMa.containsMouse ? 0.16 : 0.10)
                    AppLineIcon { anchors.centerIn: parent; width: 14; height: 14; kind: "trash"; color: "#EF4444" }
                    MouseArea { id: delS3dMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: insp.deleteSelectedScreenMotion() }
                }
            }
        }

        // 2d. SCREEN 3D EMPTY STATE
        Column {
            visible: insp.motionMode === "screen3D" && !insp.screenMotion.exists
            width: parent.width
            spacing: 12

            EditorSectionCard {
                showsTitle: false
                Rectangle {
                    width: parent.width; height: 34; radius: 17
                    color: theme.platinumAccent
                    Text { anchors.centerIn: parent; text: qsTr("在播放头添加屏幕 3D"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.DemiBold; color: theme.onAccent }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.addScreenMotionAtPlayhead() }
                }
                Rectangle {
                    visible: !!insp.screenMotion.hasClips && !insp.screenMotion.showsTrack
                    width: parent.width; height: 30; radius: 8
                    color: Qt.alpha(theme.chrome, showS3dMa.containsMouse ? 0.10 : 0.06)
                    Text { anchors.centerIn: parent; text: qsTr("显示屏幕 3D 轨道"); font.family: theme.fontFamily; font.pointSize: 8.5; color: theme.primaryText }
                    MouseArea { id: showS3dMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: editor.timeline.setTrackVisible("screenMotion", true) }
                }
            }

            EditorSectionCard {
                title: qsTr("新动画过渡")
                collapsible: true
                expanded: false
                EditorBarSlider {
                    title: qsTr("过渡时长"); value: insp.motionDefaults.defaultZoomTransitionDuration || 0.7; minValue: 0; maxValue: 3.0; format: "seconds"
                    onBeginEdit: insp.beginContinuousEdit("motion")
                    onValueMoved: v => insp.setMotionNumber("defaultZoomTransitionDuration", v, true, qsTr("调整默认过渡时长"))
                    onEndEdit: insp.commitContinuousEdit(qsTr("调整默认过渡时长"))
                    onCancelEdit: insp.cancelContinuousEdit()
                }
            }
        }
    }
}
