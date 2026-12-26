import QtQuick
import DogSC

// EditorCanvasOverlayInteraction.swift & EditorCanvasOverlayQuickControls.swift:
// Direct canvas manipulation overlay over the preview monitor frame for Screen,
// Camera, Mosaic and Sticker targets, plus smart snap guide lines and floating
// quick controls pill.
Item {
    id: root
    readonly property var ov: editor.canvasOverlay
    readonly property var insp: editor.inspector
    visible: !editor.isCropping && editor.open

    // Ctrl + Wheel scales the currently selected overlay target (or screen canvas).
    WheelHandler {
        acceptedModifiers: Qt.ControlModifier
        onWheel: event => {
            if (!ov.cameraFramingMode) {
                if (ov.scaleSelectedTargetByWheel(event.angleDelta.y, true))
                    event.accepted = true
            }
        }
    }

    // Floating HTML Motion quick text & color swatch bar on the canvas when selected.
    Rectangle {
        id: htmlMotionQuickBar
        z: 50
        readonly property bool hasHtmlParams: (insp.animation.templateKind || "") === "customHtml" &&
            ((insp.motionEditableTexts || []).length > 0 || (insp.motionColorSwatches || []).length > 0)
        visible: hasHtmlParams && !ov.cameraFramingMode
        anchors.horizontalCenter: parent.horizontalCenter
        y: 12
        width: Math.min(parent.width - 24, htmlQuickRow.implicitWidth + 20)
        height: 36
        radius: 18
        color: Qt.alpha("#0F172A", 0.90)
        border.width: 1
        border.color: Qt.alpha(theme.chrome, 0.22)
        Row {
            id: htmlQuickRow
            anchors.centerIn: parent
            spacing: 8
            Repeater {
                model: (insp.motionEditableTexts || []).slice(0, 2)
                delegate: Rectangle {
                    required property var modelData
                    width: 112; height: 24; radius: 12
                    anchors.verticalCenter: parent.verticalCenter
                    color: Qt.alpha("#FFFFFF", 0.10)
                    border.width: 1; border.color: Qt.alpha("#FFFFFF", 0.18)
                    TextInput {
                        anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 8
                        verticalAlignment: TextInput.AlignVCenter
                        text: modelData.text || ""
                        font.family: theme.fontFamily; font.pixelSize: 11
                        color: "#F8FAFC"; selectByMouse: true
                        onEditingFinished: insp.updateMotionText(modelData.id, text)
                    }
                }
            }
            Repeater {
                model: (insp.motionColorSwatches || []).slice(0, 4)
                delegate: Rectangle {
                    required property var modelData
                    width: 18; height: 18; radius: 9
                    anchors.verticalCenter: parent.verticalCenter
                    color: modelData.hexColor || "#38BDF8"
                    border.width: 1.5; border.color: "#FFFFFF"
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

    // 1. Screen selection visual frame (lowest layer)
    Item {
        visible: !!ov.screenTarget.visible
        x: ov.screenTarget.x || 0
        y: ov.screenTarget.y || 0
        width: Math.max(ov.screenTarget.width || 0, 1)
        height: Math.max(ov.screenTarget.height || 0, 1)
        z: 1

        Rectangle {
            anchors.fill: parent
            color: (ov.screenTarget.selected || canvasPointerMa.hoveredKind === "screen")
                ? Qt.alpha(theme.trackScreenMotionFill, canvasPointerMa.activeKind === "screen" ? 0.05 : 0.02)
                : "transparent"
            border.width: ov.screenTarget.selected ? 1.5 : (canvasPointerMa.hoveredKind === "screen" ? 1 : 0)
            border.color: Qt.alpha(theme.trackScreenMotionFill, ov.screenTarget.selected ? 0.88 : 0.45)
        }
    }

    // 2. Mosaic visuals (pure visuals; pointer gestures live on persistent canvasPointerMa)
    Repeater {
        model: ov.mosaicTargets
        delegate: Item {
            id: mosItem
            required property var modelData
            readonly property bool isHot: canvasPointerMa.hoveredKind === "mosaic" && canvasPointerMa.hoveredId === modelData.id
            x: modelData.x || 0
            y: modelData.y || 0
            width: Math.max(modelData.width || 0, 4)
            height: Math.max(modelData.height || 0, 4)
            z: modelData.selected ? 20 : 10

            Rectangle {
                anchors.fill: parent
                color: (modelData.selected || mosItem.isHot)
                    ? Qt.alpha(theme.trackOverlayFill, (canvasPointerMa.activeKind === "mosaic" && canvasPointerMa.activeId === modelData.id) ? 0.08 : 0.03)
                    : "transparent"
                border.width: modelData.selected ? 1.75 : (mosItem.isHot ? 1 : 0)
                border.color: Qt.alpha(theme.trackOverlayFill, modelData.selected ? 0.92 : 0.50)
            }

            Repeater {
                model: modelData.selected ? ["topLeft", "topRight", "bottomRight", "bottomLeft"] : []
                delegate: Rectangle {
                    required property string modelData
                    readonly property bool isRight: modelData === "topRight" || modelData === "bottomRight"
                    readonly property bool isBottom: modelData === "bottomLeft" || modelData === "bottomRight"
                    width: 12; height: 12; radius: 6
                    x: (isRight ? mosItem.width : 0) - 6
                    y: (isBottom ? mosItem.height : 0) - 6
                    color: theme.trackOverlayFill
                    border.width: 2; border.color: "#FFFFFF"
                }
            }
        }
    }

    // 3. Camera visual frame + 4 corner handles
    Item {
        id: camItem
        visible: !!ov.cameraTarget.visible
        x: ov.cameraTarget.x || 0
        y: ov.cameraTarget.y || 0
        width: Math.max(ov.cameraTarget.width || 0, 8)
        height: Math.max(ov.cameraTarget.height || 0, 8)
        z: ov.cameraTarget.selected ? 25 : 15

        Rectangle {
            anchors.fill: parent
            radius: Math.min(ov.cameraTarget.cornerRadius || 0, Math.min(width, height) * 0.5)
            color: ov.cameraFramingMode
                ? Qt.alpha("#F59E0B", 0.08)
                : ((ov.cameraTarget.selected || canvasPointerMa.hoveredKind === "camera")
                    ? Qt.alpha(theme.trackCameraMotionFill, canvasPointerMa.activeKind === "camera" ? 0.06 : 0.025)
                    : "transparent")
            border.width: ov.cameraFramingMode ? 2.5 : (ov.cameraTarget.selected ? 1.75 : (canvasPointerMa.hoveredKind === "camera" ? 1 : 0))
            border.color: ov.cameraFramingMode ? "#F59E0B" : Qt.alpha(theme.trackCameraMotionFill, ov.cameraTarget.selected ? 0.92 : 0.48)
        }

        Rectangle {
            visible: ov.cameraFramingMode
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.top
            anchors.bottomMargin: 8
            height: 22; radius: 11
            width: framingHintText.implicitWidth + 16
            color: Qt.alpha("#18181B", 0.88)
            border.width: 1; border.color: Qt.alpha("#F59E0B", 0.7)
            Text {
                id: framingHintText
                anchors.centerIn: parent
                text: qsTr("取景模式 · 拖拽平移 / 滚轮缩放")
                font.family: theme.fontFamily; font.pointSize: 8; color: "#FDE68A"
            }
        }

        Repeater {
            model: (ov.cameraTarget.selected && !ov.cameraFramingMode) ? ["topLeft", "topRight", "bottomRight", "bottomLeft"] : []
            delegate: Rectangle {
                required property string modelData
                readonly property bool isRight: modelData === "topRight" || modelData === "bottomRight"
                readonly property bool isBottom: modelData === "bottomLeft" || modelData === "bottomRight"
                width: 12; height: 12; radius: 6
                x: (isRight ? camItem.width : 0) - 6
                y: (isBottom ? camItem.height : 0) - 6
                color: theme.trackCameraMotionFill
                border.width: 2; border.color: "#FFFFFF"
            }
        }
    }

    // 3b. 3D Screen Anchor & Zoom Focus Puck visual
    Item {
        id: focusPuckItem
        visible: !!ov.focusPuckTarget.visible
        x: (ov.focusPuckTarget.x || 0) - 14
        y: (ov.focusPuckTarget.y || 0) - 14
        width: 28; height: 28
        z: 50
        Rectangle {
            anchors.fill: parent; radius: 14
            color: Qt.alpha(ov.focusPuckTarget.kind === "screenMotion" ? theme.trackScreenMotionStroke : theme.trackZoomStroke, 0.24)
            border.width: 2
            border.color: ov.focusPuckTarget.kind === "screenMotion" ? theme.trackScreenMotionStroke : theme.trackZoomStroke
        }
        Rectangle {
            anchors.centerIn: parent; width: 6; height: 6; radius: 3; color: "#FFFFFF"
        }
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.top: parent.bottom; anchors.topMargin: 4
            height: 18; radius: 9
            width: puckLabel.implicitWidth + 12
            color: Qt.alpha("#18181B", 0.85)
            Text {
                id: puckLabel; anchors.centerIn: parent
                text: ov.focusPuckTarget.label || ""
                font.family: theme.fontFamily; font.pointSize: 7.5; color: "#FFFFFF"
            }
        }
    }

    // 4. Sticker visuals (pure visuals; pointer gestures live on persistent canvasPointerMa)
    Repeater {
        model: ov.stickerTargets
        delegate: Item {
            id: stkItem
            required property var modelData
            readonly property bool isHot: canvasPointerMa.hoveredKind === "sticker" && canvasPointerMa.hoveredId === modelData.id
            width: Math.max(modelData.width || 0, 12)
            height: Math.max(modelData.height || 0, 12)
            x: (modelData.cx || 0) - width * 0.5
            y: (modelData.cy || 0) - height * 0.5
            rotation: modelData.rotationDegrees || 0
            z: modelData.selected ? 40 : (30 + (modelData.layerIndex || 0))

            Rectangle {
                anchors.fill: parent; radius: 6
                color: (modelData.selected || stkItem.isHot)
                    ? Qt.alpha(theme.trackOverlayFill, (canvasPointerMa.activeKind === "sticker" && canvasPointerMa.activeId === modelData.id) ? 0.08 : 0.025)
                    : "transparent"
                border.width: modelData.selected ? 1.75 : (stkItem.isHot ? 1 : 0)
                border.color: Qt.alpha(theme.trackOverlayFill, modelData.selected ? 0.92 : 0.50)
            }

            Repeater {
                model: modelData.selected ? ["topLeft", "topRight", "bottomRight", "bottomLeft"] : []
                delegate: Rectangle {
                    required property string modelData
                    readonly property bool isRight: modelData === "topRight" || modelData === "bottomRight"
                    readonly property bool isBottom: modelData === "bottomLeft" || modelData === "bottomRight"
                    width: 12; height: 12; radius: 6
                    x: (isRight ? stkItem.width : 0) - 6
                    y: (isBottom ? stkItem.height : 0) - 6
                    color: theme.trackOverlayFill
                    border.width: 2; border.color: "#FFFFFF"
                }
            }

            // Rotation stem + circular handle above top edge
            Rectangle {
                visible: !!modelData.selected
                width: 1.5; height: 22
                x: stkItem.width * 0.5 - 0.75; y: -22
                color: theme.trackOverlayFill
            }
            Rectangle {
                visible: !!modelData.selected
                width: 18; height: 18; radius: 9
                x: stkItem.width * 0.5 - 9; y: -32
                color: theme.trackOverlayFill
                border.width: 2; border.color: "#FFFFFF"
                AppLineIcon { anchors.centerIn: parent; width: 10; height: 10; kind: "undo"; color: "#FFFFFF" }
            }
        }
    }

    // 4b. PiP Video overlay visuals (direct canvas move / corner-resize / rotate)
    Repeater {
        model: ov.videoOverlayTargets
        delegate: Item {
            id: vidItem
            required property var modelData
            readonly property bool isHot: canvasPointerMa.hoveredKind === "videoClip" && canvasPointerMa.hoveredId === modelData.id
            width: Math.max(modelData.width || 0, 16)
            height: Math.max(modelData.height || 0, 12)
            x: (modelData.cx || 0) - width * 0.5
            y: (modelData.cy || 0) - height * 0.5
            rotation: modelData.rotationDegrees || 0
            z: modelData.selected ? 41 : (31 + (modelData.layerIndex || 0))

            Rectangle {
                anchors.fill: parent; radius: 8
                color: (modelData.selected || vidItem.isHot)
                    ? Qt.alpha(theme.platinumAccent, (canvasPointerMa.activeKind === "videoClip" && canvasPointerMa.activeId === modelData.id) ? 0.10 : 0.03)
                    : "transparent"
                border.width: modelData.selected ? 1.75 : (vidItem.isHot ? 1 : 0)
                border.color: Qt.alpha(theme.platinumAccent, modelData.selected ? 0.95 : 0.55)
            }

            Repeater {
                model: modelData.selected ? ["topLeft", "topRight", "bottomRight", "bottomLeft"] : []
                delegate: Rectangle {
                    required property string modelData
                    readonly property bool isRight: modelData === "topRight" || modelData === "bottomRight"
                    readonly property bool isBottom: modelData === "bottomLeft" || modelData === "bottomRight"
                    width: 12; height: 12; radius: 6
                    x: (isRight ? vidItem.width : 0) - 6
                    y: (isBottom ? vidItem.height : 0) - 6
                    color: theme.platinumAccent
                    border.width: 2; border.color: "#FFFFFF"
                }
            }

            Rectangle {
                visible: !!modelData.selected
                width: 1.5; height: 22
                x: vidItem.width * 0.5 - 0.75; y: -22
                color: theme.platinumAccent
            }
            Rectangle {
                visible: !!modelData.selected
                width: 18; height: 18; radius: 9
                x: vidItem.width * 0.5 - 9; y: -32
                color: theme.platinumAccent
                border.width: 2; border.color: "#FFFFFF"
                AppLineIcon { anchors.centerIn: parent; width: 10; height: 10; kind: "undo"; color: "#FFFFFF" }
            }
        }
    }

    // 4c. Motion Graphics AnimationClip visuals (direct canvas move / corner-resize / rotate)
    Repeater {
        model: ov.animationTargets
        delegate: Item {
            id: animItem
            required property var modelData
            readonly property bool isHot: canvasPointerMa.hoveredKind === "animation" && canvasPointerMa.hoveredId === modelData.id
            width: Math.max(modelData.width || 0, 20)
            height: Math.max(modelData.height || 0, 14)
            x: (modelData.cx || 0) - width * 0.5
            y: (modelData.cy || 0) - height * 0.5
            rotation: modelData.rotationDegrees || 0
            z: modelData.selected ? 41 : (32 + (modelData.layerIndex || 0))

            Rectangle {
                anchors.fill: parent; radius: 8
                color: (modelData.selected || animItem.isHot)
                    ? Qt.alpha("#38BDF8", (canvasPointerMa.activeKind === "animation" && canvasPointerMa.activeId === modelData.id) ? 0.12 : 0.04)
                    : "transparent"
                border.width: modelData.selected ? 1.75 : (animItem.isHot ? 1 : 0)
                border.color: Qt.alpha("#38BDF8", modelData.selected ? 0.95 : 0.60)
            }

            Repeater {
                model: modelData.selected ? ["topLeft", "topRight", "bottomRight", "bottomLeft"] : []
                delegate: Rectangle {
                    required property string modelData
                    readonly property bool isRight: modelData === "topRight" || modelData === "bottomRight"
                    readonly property bool isBottom: modelData === "bottomLeft" || modelData === "bottomRight"
                    width: 12; height: 12; radius: 6
                    x: (isRight ? animItem.width : 0) - 6
                    y: (isBottom ? animItem.height : 0) - 6
                    color: "#38BDF8"
                    border.width: 2; border.color: "#FFFFFF"
                }
            }

            Rectangle {
                visible: !!modelData.selected
                width: 1.5; height: 22
                x: animItem.width * 0.5 - 0.75; y: -22
                color: "#38BDF8"
            }
            Rectangle {
                visible: !!modelData.selected
                width: 18; height: 18; radius: 9
                x: animItem.width * 0.5 - 9; y: -32
                color: "#38BDF8"
                border.width: 2; border.color: "#FFFFFF"
                AppLineIcon { anchors.centerIn: parent; width: 10; height: 10; kind: "undo"; color: "#FFFFFF" }
            }
        }
    }

    // Persistent canvas-level pointer handler: lives OUTSIDE all Repeaters so
    // overlayChanged() never destroys the active MouseArea mid-drag/resize/rotate.
    MouseArea {
        id: canvasPointerMa
        anchors.fill: parent
        z: 42
        hoverEnabled: true
        preventStealing: true

        property string hoveredKind: ""
        property string hoveredId: ""
        property string hoveredHandle: ""

        property string activeKind: ""
        property string activeId: ""
        property string activeMode: ""   // "move", "resize", "rotate"
        property string activeHandle: ""
        property real sx: 0
        property real sy: 0
        property real cx: 0
        property real cy: 0
        property real baseR: 1
        property real baseAngle: 0
        property bool dragged: false

        function toStickerLocal(px, py, s) {
            const dx = px - (s.cx || 0)
            const dy = py - (s.cy || 0)
            const rad = -((s.rotationDegrees || 0) * Math.PI / 180.0)
            const c = Math.cos(rad), sn = Math.sin(rad)
            return { x: dx * c - dy * sn, y: dx * sn + dy * c }
        }

        function hitCornerRect(px, py, rx, ry, rw, rh) {
            const handles = [
                { name: "topLeft", hx: rx, hy: ry },
                { name: "topRight", hx: rx + rw, hy: ry },
                { name: "bottomRight", hx: rx + rw, hy: ry + rh },
                { name: "bottomLeft", hx: rx, hy: ry + rh }
            ]
            for (let i = 0; i < handles.length; ++i) {
                if (Math.hypot(px - handles[i].hx, py - handles[i].hy) <= 12)
                    return handles[i].name
            }
            return ""
        }

        function hitTest(px, py) {
            // 00. 3D Screen Anchor / Zoom Focus Puck (highest priority when visible)
            const puck = ov.focusPuckTarget
            if (puck && puck.visible && Math.hypot(px - (puck.x || 0), py - (puck.y || 0)) <= 18)
                return { kind: "focusPuck", id: puck.clipId || "", mode: "move", handle: "", item: puck }
            // 0a. Selected AnimationClip: rotation knob & corner handles first
            const anims = ov.animationTargets || []
            for (let i = anims.length - 1; i >= 0; --i) {
                const a = anims[i]
                if (!a.selected) continue
                const w = Math.max(a.width || 0, 20), h = Math.max(a.height || 0, 14)
                const loc = toStickerLocal(px, py, a)
                if (Math.hypot(loc.x, loc.y - (-h * 0.5 - 23)) <= 14)
                    return { kind: "animation", id: a.id, mode: "rotate", handle: "rotate", item: a }
                const hc = hitCornerRect(loc.x, loc.y, -w * 0.5, -h * 0.5, w, h)
                if (hc !== "")
                    return { kind: "animation", id: a.id, mode: "resize", handle: hc, item: a }
            }
            for (let pass = 0; pass < 2; ++pass) {
                for (let i = anims.length - 1; i >= 0; --i) {
                    const a = anims[i]
                    if ((pass === 0) !== (!!a.selected)) continue
                    const w = Math.max(a.width || 0, 20), h = Math.max(a.height || 0, 14)
                    const loc = toStickerLocal(px, py, a)
                    if (Math.abs(loc.x) <= w * 0.5 && Math.abs(loc.y) <= h * 0.5)
                        return { kind: "animation", id: a.id, mode: "move", handle: "", item: a }
                }
            }
            // 0. Selected PiP VideoClip: rotation knob & corner handles first
            const videos = ov.videoOverlayTargets || []
            for (let i = videos.length - 1; i >= 0; --i) {
                const v = videos[i]
                if (!v.selected) continue
                const w = Math.max(v.width || 0, 16), h = Math.max(v.height || 0, 12)
                const loc = toStickerLocal(px, py, v)
                if (Math.hypot(loc.x, loc.y - (-h * 0.5 - 23)) <= 14)
                    return { kind: "videoClip", id: v.id, mode: "rotate", handle: "rotate", item: v }
                const hc = hitCornerRect(loc.x, loc.y, -w * 0.5, -h * 0.5, w, h)
                if (hc !== "")
                    return { kind: "videoClip", id: v.id, mode: "resize", handle: hc, item: v }
            }
            // 0b. PiP VideoClip bodies
            for (let pass = 0; pass < 2; ++pass) {
                for (let i = videos.length - 1; i >= 0; --i) {
                    const v = videos[i]
                    if ((pass === 0) !== (!!v.selected)) continue
                    const w = Math.max(v.width || 0, 16), h = Math.max(v.height || 0, 12)
                    const loc = toStickerLocal(px, py, v)
                    if (Math.abs(loc.x) <= w * 0.5 && Math.abs(loc.y) <= h * 0.5)
                        return { kind: "videoClip", id: v.id, mode: "move", handle: "", item: v }
                }
            }
            // 1. Selected stickers: rotation knob & corner handles first (highest z)
            const stickers = ov.stickerTargets || []
            for (let i = stickers.length - 1; i >= 0; --i) {
                const s = stickers[i]
                if (!s.selected) continue
                const w = Math.max(s.width || 0, 12), h = Math.max(s.height || 0, 12)
                const loc = toStickerLocal(px, py, s)
                if (Math.hypot(loc.x, loc.y - (-h * 0.5 - 23)) <= 14)
                    return { kind: "sticker", id: s.id, mode: "rotate", handle: "rotate", item: s }
                const hc = hitCornerRect(loc.x, loc.y, -w * 0.5, -h * 0.5, w, h)
                if (hc !== "")
                    return { kind: "sticker", id: s.id, mode: "resize", handle: hc, item: s }
            }
            // 2. Sticker bodies (selected first, then top-most layerIndex)
            let bestSticker = null
            for (let pass = 0; pass < 2; ++pass) {
                for (let i = stickers.length - 1; i >= 0; --i) {
                    const s = stickers[i]
                    if ((pass === 0) !== (!!s.selected)) continue
                    const w = Math.max(s.width || 0, 12), h = Math.max(s.height || 0, 12)
                    const loc = toStickerLocal(px, py, s)
                    if (Math.abs(loc.x) <= w * 0.5 && Math.abs(loc.y) <= h * 0.5) {
                        if (!bestSticker || (s.layerIndex || 0) >= (bestSticker.layerIndex || 0))
                            bestSticker = s
                    }
                }
                if (bestSticker)
                    return { kind: "sticker", id: bestSticker.id, mode: "move", handle: "", item: bestSticker }
            }
            // 3. Camera corner handles & body (or mask live framing pan)
            const cam = ov.cameraTarget
            if (cam && cam.visible) {
                const cx0 = cam.x || 0, cy0 = cam.y || 0
                const cw = Math.max(cam.width || 0, 8), ch = Math.max(cam.height || 0, 8)
                if (ov.cameraFramingMode) {
                    if (px >= cx0 && px <= cx0 + cw && py >= cy0 && py <= cy0 + ch)
                        return { kind: "cameraFraming", id: "camera", mode: "move", handle: "", item: cam }
                } else {
                    if (cam.selected) {
                        const hc = hitCornerRect(px, py, cx0, cy0, cw, ch)
                        if (hc !== "")
                            return { kind: "camera", id: "camera", mode: "resize", handle: hc, item: cam }
                    }
                    if (px >= cx0 && px <= cx0 + cw && py >= cy0 && py <= cy0 + ch)
                        return { kind: "camera", id: "camera", mode: "move", handle: "", item: cam }
                }
            }
            // 4. Mosaic corner handles & bodies
            const mosaics = ov.mosaicTargets || []
            for (let i = mosaics.length - 1; i >= 0; --i) {
                const m = mosaics[i]
                if (!m.selected) continue
                const mx = m.x || 0, my = m.y || 0
                const mw = Math.max(m.width || 0, 4), mh = Math.max(m.height || 0, 4)
                const hc = hitCornerRect(px, py, mx, my, mw, mh)
                if (hc !== "")
                    return { kind: "mosaic", id: m.id, mode: "resize", handle: hc, item: m }
            }
            for (let pass = 0; pass < 2; ++pass) {
                for (let i = mosaics.length - 1; i >= 0; --i) {
                    const m = mosaics[i]
                    if ((pass === 0) !== (!!m.selected)) continue
                    const mx = m.x || 0, my = m.y || 0
                    const mw = Math.max(m.width || 0, 4), mh = Math.max(m.height || 0, 4)
                    if (px >= mx && px <= mx + mw && py >= my && py <= my + mh)
                        return { kind: "mosaic", id: m.id, mode: "move", handle: "", item: m }
                }
            }
            // 5. Screen body
            const scr = ov.screenTarget
            if (scr && scr.visible) {
                const sx0 = scr.x || 0, sy0 = scr.y || 0
                const sw = Math.max(scr.width || 0, 1), sh = Math.max(scr.height || 0, 1)
                if (px >= sx0 && px <= sx0 + sw && py >= sy0 && py <= sy0 + sh)
                    return { kind: "screen", id: "screen", mode: "move", handle: "", item: scr }
            }
            return null
        }

        cursorShape: {
            if (activeMode === "rotate" || hoveredHandle === "rotate") return Qt.PointingHandCursor
            if (activeMode === "resize" || (hoveredHandle !== "" && hoveredHandle !== "rotate")) {
                const h = activeHandle !== "" ? activeHandle : hoveredHandle
                if (activeKind === "sticker" || hoveredKind === "sticker" || activeKind === "videoClip" || hoveredKind === "videoClip" || activeKind === "animation" || hoveredKind === "animation") return Qt.SizeAllCursor
                return (h === "topLeft" || h === "bottomRight") ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
            }
            if (activeMode === "move") return Qt.ClosedHandCursor
            if (hoveredKind === "screen") return ov.screenTarget.selected ? Qt.OpenHandCursor : Qt.PointingHandCursor
            if (hoveredKind !== "") return Qt.OpenHandCursor
            return Qt.ArrowCursor
        }

        function finishActive(commit) {
            if (activeKind === "") return
            if (activeKind === "animation") {
                if (activeMode === "rotate") ov.endAnimationRotate(commit)
                else if (activeMode === "resize") ov.endAnimationResize(commit)
                else if (dragged) ov.endAnimationDrag(commit)
                else if (commit) ov.selectAnimation(activeId)
            } else if (activeKind === "videoClip") {
                if (activeMode === "rotate") ov.endVideoOverlayRotate(commit)
                else if (activeMode === "resize") ov.endVideoOverlayResize(commit)
                else if (dragged) ov.endVideoOverlayDrag(commit)
                else if (commit) ov.selectVideoOverlay(activeId)
            } else if (activeKind === "sticker") {
                if (activeMode === "rotate") ov.endStickerRotate(commit)
                else if (activeMode === "resize") ov.endStickerResize(commit)
                else if (dragged) ov.endStickerDrag(commit)
                else if (commit) ov.selectSticker(activeId)
            } else if (activeKind === "focusPuck") {
                if (dragged) ov.endFocusPuckDrag(commit)
            } else if (activeKind === "cameraFraming") {
                if (dragged) ov.endCameraFramingPan(commit)
            } else if (activeKind === "camera") {
                if (activeMode === "resize") ov.endCameraResize(commit)
                else if (dragged) ov.endCameraDrag(commit)
                else if (commit) ov.selectCamera()
            } else if (activeKind === "mosaic") {
                if (activeMode === "resize") ov.endMosaicResize(commit)
                else if (dragged) ov.endMosaicDrag(commit)
                else if (commit) ov.selectMosaic(activeId)
            } else if (activeKind === "screen") {
                if (dragged) ov.endScreenDrag(commit)
                else if (commit) ov.selectScreen()
            }
            activeKind = ""; activeId = ""; activeMode = ""; activeHandle = ""; dragged = false
        }

        onPressed: mouse => {
            const hit = hitTest(mouse.x, mouse.y)
            if (ov.cameraFramingMode && (!hit || hit.kind !== "cameraFraming"))
                ov.exitCameraFramingMode()
            if (!hit) {
                mouse.accepted = false
                return
            }
            activeKind = hit.kind
            activeId = hit.id
            activeMode = hit.mode
            activeHandle = hit.handle
            sx = mouse.x; sy = mouse.y
            dragged = false
            if (hit.kind === "animation" && hit.mode === "rotate") {
                cx = hit.item.cx || 0; cy = hit.item.cy || 0
                baseAngle = Math.atan2(mouse.y - cy, mouse.x - cx)
                dragged = true
                ov.beginAnimationRotate(hit.id)
            } else if (hit.kind === "animation" && hit.mode === "resize") {
                cx = hit.item.cx || 0; cy = hit.item.cy || 0
                baseR = Math.max(Math.hypot(mouse.x - cx, mouse.y - cy), 1)
                dragged = true
                ov.beginAnimationResize(hit.id)
            } else if (hit.kind === "videoClip" && hit.mode === "rotate") {
                cx = hit.item.cx || 0; cy = hit.item.cy || 0
                baseAngle = Math.atan2(mouse.y - cy, mouse.x - cx)
                dragged = true
                ov.beginVideoOverlayRotate(hit.id)
            } else if (hit.kind === "videoClip" && hit.mode === "resize") {
                cx = hit.item.cx || 0; cy = hit.item.cy || 0
                baseR = Math.max(Math.hypot(mouse.x - cx, mouse.y - cy), 1)
                dragged = true
                ov.beginVideoOverlayResize(hit.id)
            } else if (hit.kind === "sticker" && hit.mode === "rotate") {
                cx = hit.item.cx || 0; cy = hit.item.cy || 0
                baseAngle = Math.atan2(mouse.y - cy, mouse.x - cx)
                dragged = true
                ov.beginStickerRotate(hit.id)
            } else if (hit.kind === "sticker" && hit.mode === "resize") {
                cx = hit.item.cx || 0; cy = hit.item.cy || 0
                baseR = Math.max(Math.hypot(mouse.x - cx, mouse.y - cy), 1)
                dragged = true
                ov.beginStickerResize(hit.id)
            } else if (hit.kind === "camera" && hit.mode === "resize") {
                cx = (hit.item.x || 0) + Math.max(hit.item.width || 0, 8) * 0.5
                cy = (hit.item.y || 0) + Math.max(hit.item.height || 0, 8) * 0.5
                baseR = Math.max(Math.hypot(mouse.x - cx, mouse.y - cy), 1)
                dragged = true
                ov.beginCameraResize()
            } else if (hit.kind === "mosaic" && hit.mode === "resize") {
                dragged = true
                ov.beginMosaicResize(hit.id, hit.handle)
            }
        }

        onPositionChanged: mouse => {
            if (activeKind !== "") {
                const dx = mouse.x - sx, dy = mouse.y - sy
                if (activeKind === "animation") {
                    if (activeMode === "rotate") {
                        const a = Math.atan2(mouse.y - cy, mouse.x - cx)
                        ov.updateAnimationRotate((a - baseAngle) * 180.0 / Math.PI)
                    } else if (activeMode === "resize") {
                        ov.updateAnimationResize(Math.hypot(mouse.x - cx, mouse.y - cy) / baseR)
                    } else {
                        if (!dragged && Math.hypot(dx, dy) >= 2) { dragged = true; ov.beginAnimationDrag(activeId) }
                        if (dragged) ov.updateAnimationDrag(dx, dy)
                    }
                } else if (activeKind === "videoClip") {
                    if (activeMode === "rotate") {
                        const a = Math.atan2(mouse.y - cy, mouse.x - cx)
                        ov.updateVideoOverlayRotate((a - baseAngle) * 180.0 / Math.PI)
                    } else if (activeMode === "resize") {
                        ov.updateVideoOverlayResize(Math.hypot(mouse.x - cx, mouse.y - cy) / baseR)
                    } else {
                        if (!dragged && Math.hypot(dx, dy) >= 2) { dragged = true; ov.beginVideoOverlayDrag(activeId) }
                        if (dragged) ov.updateVideoOverlayDrag(dx, dy)
                    }
                } else if (activeKind === "sticker") {
                    if (activeMode === "rotate") {
                        const a = Math.atan2(mouse.y - cy, mouse.x - cx)
                        ov.updateStickerRotate((a - baseAngle) * 180.0 / Math.PI)
                    } else if (activeMode === "resize") {
                        ov.updateStickerResize(Math.hypot(mouse.x - cx, mouse.y - cy) / baseR)
                    } else {
                        if (!dragged && Math.hypot(dx, dy) >= 2) { dragged = true; ov.beginStickerDrag(activeId) }
                        if (dragged) ov.updateStickerDrag(dx, dy)
                    }
                } else if (activeKind === "focusPuck") {
                    if (!dragged && Math.hypot(dx, dy) >= 2) { dragged = true; ov.beginFocusPuckDrag() }
                    if (dragged) ov.updateFocusPuckDrag(dx, dy)
                } else if (activeKind === "cameraFraming") {
                    if (!dragged && Math.hypot(dx, dy) >= 2) { dragged = true; ov.beginCameraFramingPan() }
                    if (dragged) ov.updateCameraFramingPan(dx, dy)
                } else if (activeKind === "camera") {
                    if (activeMode === "resize") {
                        ov.updateCameraResize(Math.hypot(mouse.x - cx, mouse.y - cy) / baseR)
                    } else {
                        if (!dragged && Math.hypot(dx, dy) >= 2) { dragged = true; ov.beginCameraDrag() }
                        if (dragged) ov.updateCameraDrag(dx, dy)
                    }
                } else if (activeKind === "mosaic") {
                    if (activeMode === "resize") {
                        ov.updateMosaicResize(dx, dy)
                    } else {
                        if (!dragged && Math.hypot(dx, dy) >= 2) { dragged = true; ov.beginMosaicDrag(activeId) }
                        if (dragged) ov.updateMosaicDrag(dx, dy)
                    }
                } else if (activeKind === "screen") {
                    if (!dragged && Math.hypot(dx, dy) >= 3) { dragged = true; ov.beginScreenDrag() }
                    if (dragged) ov.updateScreenDrag(dx, dy)
                }
                return
            }
            const hit = hitTest(mouse.x, mouse.y)
            hoveredKind = hit ? hit.kind : ""
            hoveredId = hit ? hit.id : ""
            hoveredHandle = hit ? hit.handle : ""
        }

        onDoubleClicked: mouse => {
            const cam = ov.cameraTarget
            if (cam && cam.visible) {
                const cx0 = cam.x || 0, cy0 = cam.y || 0
                const cw = Math.max(cam.width || 0, 8), ch = Math.max(cam.height || 0, 8)
                if (mouse.x >= cx0 && mouse.x <= cx0 + cw && mouse.y >= cy0 && mouse.y <= cy0 + ch) {
                    finishActive(false)
                    if (ov.cameraFramingMode) ov.exitCameraFramingMode()
                    else ov.enterCameraFramingMode()
                    mouse.accepted = true
                    return
                }
            }
        }

        onWheel: wheel => {
            if (ov.cameraFramingMode) {
                const cam = ov.cameraTarget
                if (cam && cam.visible) {
                    const cx0 = cam.x || 0, cy0 = cam.y || 0
                    const cw = Math.max(cam.width || 0, 8), ch = Math.max(cam.height || 0, 8)
                    if (wheel.x >= cx0 && wheel.x <= cx0 + cw && wheel.y >= cy0 && wheel.y <= cy0 + ch) {
                        ov.adjustCameraFramingScale(wheel.angleDelta.y / 120.0)
                        wheel.accepted = true
                        return
                    }
                }
            }
            wheel.accepted = false
        }

        onReleased: finishActive(true)
        onCanceled: finishActive(false)
        onExited: if (activeKind === "") { hoveredKind = ""; hoveredId = ""; hoveredHandle = "" }
    }

    // 5. Linear Focus Direct Canvas Overlay (EditorLinearFocusCanvasOverlay.swift)
    Item {
        id: linearFocusLayer
        objectName: "editor.canvas.linear-focus"
        anchors.fill: parent
        visible: !!ov.linearFocusTarget.visible
        z: 45

        readonly property var lf: ov.linearFocusTarget
        property string hoveredRole: ""
        property bool dragging: false

        function distToSeg(px, py, seg) {
            if (!seg || !seg.valid) return 1e9
            const vx = seg.x2 - seg.x1, vy = seg.y2 - seg.y1
            const len2 = vx * vx + vy * vy
            if (len2 < 1e-4) return Math.hypot(px - seg.x1, py - seg.y1)
            const t = Math.min(Math.max(((px - seg.x1) * vx + (py - seg.y1) * vy) / len2, 0), 1)
            return Math.hypot(px - (seg.x1 + t * vx), py - (seg.y1 + t * vy))
        }

        function pointInPoly(px, py, poly) {
            if (!poly || poly.length < 3) return false
            let inside = false
            for (let i = 0, j = poly.length - 1; i < poly.length; j = i++) {
                const xi = poly[i].x, yi = poly[i].y
                const xj = poly[j].x, yj = poly[j].y
                const hit = ((yi > py) !== (yj > py)) &&
                            (px < (xj - xi) * (py - yi) / ((yj - yi) || 1e-6) + xi)
                if (hit) inside = !inside
            }
            return inside
        }

        function hitRole(px, py) {
            const thresh = 7
            if (distToSeg(px, py, lf.innerNeg) <= thresh) return "region:-1"
            if (distToSeg(px, py, lf.innerPos) <= thresh) return "region:1"
            if (distToSeg(px, py, lf.outerNeg) <= thresh) return "feather:-1"
            if (distToSeg(px, py, lf.outerPos) <= thresh) return "feather:1"
            if (pointInPoly(px, py, lf.bandPolygon)) return "position"
            return ""
        }

        Canvas {
            id: lfCanvas
            anchors.fill: parent
            onPaint: {
                const ctx = getContext("2d")
                ctx.clearRect(0, 0, width, height)
                const drawGuide = (seg, dashed, role) => {
                    if (!seg || !seg.valid) return
                    const hot = linearFocusLayer.hoveredRole === role
                    const lw = hot ? 1.5 : 1.0
                    ctx.save()
                    if (dashed) ctx.setLineDash([4, 6])
                    else ctx.setLineDash([])
                    ctx.beginPath()
                    ctx.moveTo(seg.x1, seg.y1)
                    ctx.lineTo(seg.x2, seg.y2)
                    ctx.strokeStyle = "rgba(0,0,0,0.38)"
                    ctx.lineWidth = lw + 1.0
                    ctx.stroke()
                    ctx.strokeStyle = hot ? "rgba(255,255,255,1.0)" : "rgba(255,255,255,0.82)"
                    ctx.lineWidth = lw
                    ctx.stroke()
                    ctx.restore()
                }
                drawGuide(linearFocusLayer.lf.innerNeg, false, "region:-1")
                drawGuide(linearFocusLayer.lf.innerPos, false, "region:1")
                drawGuide(linearFocusLayer.lf.outerNeg, true, "feather:-1")
                drawGuide(linearFocusLayer.lf.outerPos, true, "feather:1")
            }
            Connections {
                target: ov
                function onOverlayChanged() { lfCanvas.requestPaint() }
            }
            Connections {
                target: linearFocusLayer
                function onHoveredRoleChanged() { lfCanvas.requestPaint() }
            }
        }

        // Band & guide-line drag hit layer (passes clicks outside band/lines through)
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            propagateComposedEvents: true
            property string activeRole: ""
            cursorShape: activeRole !== "" || linearFocusLayer.hoveredRole !== ""
                         ? Qt.OpenHandCursor : Qt.ArrowCursor
            onPositionChanged: mouse => {
                if (activeRole !== "") {
                    ov.updateLinearFocusDrag(mouse.x, mouse.y)
                    return
                }
                linearFocusLayer.hoveredRole = linearFocusLayer.hitRole(mouse.x, mouse.y)
            }
            onExited: if (activeRole === "") linearFocusLayer.hoveredRole = ""
            onPressed: mouse => {
                const role = linearFocusLayer.hitRole(mouse.x, mouse.y)
                if (role === "") {
                    mouse.accepted = false
                    return
                }
                activeRole = role
                linearFocusLayer.dragging = true
                ov.beginLinearFocusDrag(role, mouse.x, mouse.y)
            }
            onReleased: {
                if (activeRole !== "") {
                    activeRole = ""
                    linearFocusLayer.dragging = false
                    ov.endLinearFocusDrag(true)
                }
            }
            onCanceled: {
                if (activeRole !== "") {
                    activeRole = ""
                    linearFocusLayer.dragging = false
                    ov.endLinearFocusDrag(false)
                }
            }
        }

        // Center "+" move handle
        Item {
            width: 28; height: 28
            x: (linearFocusLayer.lf.centerX || 0) - 14
            y: (linearFocusLayer.lf.centerY || 0) - 14
            opacity: (linearFocusLayer.hoveredRole === "position" || linearFocusLayer.dragging) ? 1.0 : 0.72
            AppLineIcon {
                anchors.centerIn: parent; width: 15; height: 15
                kind: "plus"; color: "#FFFFFF"
                rotation: linearFocusLayer.lf.centerAngle || 0
            }
            MouseArea {
                anchors.fill: parent; hoverEnabled: true
                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                onEntered: linearFocusLayer.hoveredRole = "position"
                onExited: if (!pressed) linearFocusLayer.hoveredRole = ""
                onPressed: mouse => {
                    const g = mapToItem(linearFocusLayer, mouse.x, mouse.y)
                    linearFocusLayer.dragging = true
                    ov.beginLinearFocusDrag("position", g.x, g.y)
                }
                onPositionChanged: mouse => {
                    if (!pressed) return
                    const g = mapToItem(linearFocusLayer, mouse.x, mouse.y)
                    ov.updateLinearFocusDrag(g.x, g.y)
                }
                onReleased: { linearFocusLayer.dragging = false; ov.endLinearFocusDrag(true) }
                onCanceled: { linearFocusLayer.dragging = false; ov.endLinearFocusDrag(false) }
            }
        }

        // Circular rotation handle (EditorLinearFocusRotationHandle.swift)
        Rectangle {
            width: 28; height: 28; radius: 14
            x: (linearFocusLayer.lf.rotX || 0) - 14
            y: (linearFocusLayer.lf.rotY || 0) - 14
            readonly property bool active: linearFocusLayer.hoveredRole === "direction" || linearFocusLayer.dragging
            color: active ? Qt.rgba(0.13, 0.13, 0.13, 0.94) : Qt.rgba(0.19, 0.19, 0.19, 0.94)
            border.width: 1
            border.color: Qt.rgba(1, 1, 1, active ? 0.85 : 0.60)
            AppLineIcon {
                anchors.centerIn: parent; width: 15; height: 15
                kind: "undo"; color: "#FFFFFF"
                rotation: linearFocusLayer.lf.rotAngle || 0
            }
            MouseArea {
                anchors.fill: parent; hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onEntered: linearFocusLayer.hoveredRole = "direction"
                onExited: if (!pressed) linearFocusLayer.hoveredRole = ""
                onPressed: mouse => {
                    const g = mapToItem(linearFocusLayer, mouse.x, mouse.y)
                    linearFocusLayer.dragging = true
                    ov.beginLinearFocusDrag("direction", g.x, g.y)
                }
                onPositionChanged: mouse => {
                    if (!pressed) return
                    const g = mapToItem(linearFocusLayer, mouse.x, mouse.y)
                    ov.updateLinearFocusDrag(g.x, g.y)
                }
                onReleased: { linearFocusLayer.dragging = false; ov.endLinearFocusDrag(true) }
                onCanceled: { linearFocusLayer.dragging = false; ov.endLinearFocusDrag(false) }
            }
        }
    }

    // 6. Smart alignment snap guide lines + contrast halo + intersection dot + live drag readout HUD
    Rectangle {
        visible: ov.snapGuideX >= 0
        x: Math.round(root.width * Math.max(ov.snapGuideX, 0)) - 1
        y: 0; width: 3; height: root.height
        color: theme.dark ? Qt.rgba(0, 0, 0, 0.45) : Qt.rgba(1, 1, 1, 0.72)
        z: 49
    }
    Rectangle {
        visible: ov.snapGuideX >= 0
        x: Math.round(root.width * Math.max(ov.snapGuideX, 0))
        y: 0; width: 1; height: root.height
        color: theme.platinumAccent
        opacity: 0.92
        z: 50
    }
    Rectangle {
        visible: ov.snapGuideY >= 0
        x: 0
        y: Math.round(root.height * Math.max(ov.snapGuideY, 0)) - 1
        width: root.width; height: 3
        color: theme.dark ? Qt.rgba(0, 0, 0, 0.45) : Qt.rgba(1, 1, 1, 0.72)
        z: 49
    }
    Rectangle {
        visible: ov.snapGuideY >= 0
        x: 0
        y: Math.round(root.height * Math.max(ov.snapGuideY, 0))
        width: root.width; height: 1
        color: theme.platinumAccent
        opacity: 0.92
        z: 50
    }
    Rectangle {
        visible: ov.snapGuideX >= 0 && ov.snapGuideY >= 0
        width: 8; height: 8; radius: 4
        x: Math.round(root.width * Math.max(ov.snapGuideX, 0)) - 4
        y: Math.round(root.height * Math.max(ov.snapGuideY, 0)) - 4
        color: theme.base
        border.width: 1.5
        border.color: theme.platinumAccent
        z: 51
    }

    // Equal-spacing indicators between 3+ overlays (CanvasGapMarks)
    Repeater {
        model: ov.spacingGuides || []
        delegate: Item {
            required property var modelData
            readonly property bool isHoriz: modelData.orientation === "horizontal"
            readonly property real x0: isHoriz ? root.width * modelData.startNorm : root.width * modelData.axisNorm
            readonly property real x1: isHoriz ? root.width * modelData.endNorm : root.width * modelData.axisNorm
            readonly property real y0: isHoriz ? root.height * modelData.axisNorm : root.height * modelData.startNorm
            readonly property real y1: isHoriz ? root.height * modelData.axisNorm : root.height * modelData.endNorm
            z: 52

            Rectangle {
                x: Math.round(Math.min(x0, x1))
                y: Math.round(Math.min(y0, y1))
                width: isHoriz ? Math.max(1, Math.round(Math.abs(x1 - x0))) : 1.5
                height: isHoriz ? 1.5 : Math.max(1, Math.round(Math.abs(y1 - y0)))
                color: theme.platinumAccent
            }
            Rectangle {
                x: Math.round(x0) - (isHoriz ? 0 : 3)
                y: Math.round(y0) - (isHoriz ? 3 : 0)
                width: isHoriz ? 1.5 : 7
                height: isHoriz ? 7 : 1.5
                color: theme.platinumAccent
            }
            Rectangle {
                x: Math.round(x1) - (isHoriz ? 0 : 3)
                y: Math.round(y1) - (isHoriz ? 3 : 0)
                width: isHoriz ? 1.5 : 7
                height: isHoriz ? 7 : 1.5
                color: theme.platinumAccent
            }
            Rectangle {
                x: Math.round((x0 + x1) * 0.5 - width * 0.5)
                y: Math.round((y0 + y1) * 0.5 - height * 0.5) - (isHoriz ? 11 : 0)
                height: 16; radius: 8
                width: gapText.implicitWidth + 10
                color: Qt.rgba(0.11, 0.12, 0.13, 0.90)
                border.width: 1; border.color: Qt.alpha(theme.platinumAccent, 0.65)
                Text {
                    id: gapText
                    anchors.centerIn: parent
                    text: modelData.label || ""
                    font.family: theme.fontFamily
                    font.pointSize: 7.5
                    color: "#FFFFFF"
                }
            }
        }
    }

    // Live drag readout pill (EditorCanvasDragFeedback.swift)
    Rectangle {
        id: dragHud
        objectName: "editor.canvas.drag-readout"
        visible: !!ov.dragReadout.visible
        z: 65
        height: 32
        width: dragHudRow.implicitWidth + 24
        radius: 9
        color: Qt.rgba(0.11, 0.12, 0.13, 0.96)
        border.width: 1
        border.color: Qt.rgba(1, 1, 1, 0.20)
        x: Math.round((root.width - width) * 0.5)
        y: ((ov.dragReadout.objectY || 0.5) > 0.65) ? 10 : Math.max(root.height - height - 10, 10)
        Row {
            id: dragHudRow
            anchors.centerIn: parent
            spacing: 7
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: ov.dragReadout.title || ""
                font.family: theme.fontFamily
                font.pointSize: 8.75
                font.weight: Font.DemiBold
                color: Qt.rgba(1, 1, 1, 0.82)
            }
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 1; height: 13
                color: Qt.rgba(1, 1, 1, 0.25)
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: ov.dragReadout.value || ""
                font.family: "Consolas"
                font.pointSize: 8.75
                font.weight: Font.DemiBold
                color: "#FFFFFF"
            }
        }
    }

    // 6. Floating Quick Controls Pill for selected Mosaic / Sticker
    Rectangle {
        id: quickPill
        objectName: "editor.canvas.quickbar"
        readonly property string kind: ov.selectedQuickBar.kind || ""
        visible: kind === "mosaic" || kind === "sticker" || kind === "videoClip" || kind === "animation"
        z: 60
        height: 36
        width: quickRow.implicitWidth + 16
        radius: 18
        color: theme.panelSurface
        border.width: 1
        border.color: theme.hairline
        x: Math.min(Math.max(Math.round((ov.selectedQuickBar.anchorX || 0) - width * 0.5), 8), Math.max(root.width - width - 8, 8))
        y: {
            const topCand = Math.round((ov.selectedQuickBar.anchorTop || 0) - height - 10)
            if (topCand >= 8) return topCand
            const botCand = Math.round((ov.selectedQuickBar.anchorBottom || 0) + 10)
            return Math.min(botCand, Math.max(root.height - height - 8, 8))
        }

        Row {
            id: quickRow
            anchors.centerIn: parent
            spacing: 8

            // Mosaic quick toggles
            Row {
                visible: quickPill.kind === "mosaic"
                spacing: 4
                Rectangle {
                    height: 24; width: blurT.implicitWidth + 16; radius: 12
                    color: (ov.selectedQuickBar.style === "blur") ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.06)
                    Text { id: blurT; anchors.centerIn: parent; text: qsTr("柔化"); font.family: theme.fontFamily; font.pointSize: 8.25; color: (ov.selectedQuickBar.style === "blur") ? theme.onAccent : theme.primaryText }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.setMosaicStyle("blur") }
                }
                Rectangle {
                    height: 24; width: spotT.implicitWidth + 16; radius: 12
                    color: (ov.selectedQuickBar.style === "spotlight") ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.06)
                    Text { id: spotT; anchors.centerIn: parent; text: qsTr("突出"); font.family: theme.fontFamily; font.pointSize: 8.25; color: (ov.selectedQuickBar.style === "spotlight") ? theme.onAccent : theme.primaryText }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.setMosaicStyle("spotlight") }
                }
            }

            // Sticker quick toggles
            Row {
                visible: quickPill.kind === "sticker"
                spacing: 6
                Rectangle {
                    height: 24; width: bgOnlyT.implicitWidth + 16; radius: 12
                    color: ov.selectedQuickBar.hidesScreen ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.06)
                    Text { id: bgOnlyT; anchors.centerIn: parent; text: qsTr("仅背景"); font.family: theme.fontFamily; font.pointSize: 8.25; color: ov.selectedQuickBar.hidesScreen ? theme.onAccent : theme.primaryText }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.setStickerBool("hidesScreen", !ov.selectedQuickBar.hidesScreen, qsTr("切换贴图仅背景")) }
                }
            }

            // PiP Video quick toggles
            Row {
                visible: quickPill.kind === "videoClip"
                spacing: 6
                Rectangle {
                    height: 24; width: pipCamT.implicitWidth + 16; radius: 12
                    color: ov.selectedQuickBar.aboveCamera !== false ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.06)
                    Text { id: pipCamT; anchors.centerIn: parent; text: qsTr("置顶摄像头"); font.family: theme.fontFamily; font.pointSize: 8.25; color: ov.selectedQuickBar.aboveCamera !== false ? theme.onAccent : theme.primaryText }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.setVideoClipAboveCamera(!(ov.selectedQuickBar.aboveCamera !== false)) }
                }
            }

            // Animation quick toggles
            Row {
                visible: quickPill.kind === "animation"
                spacing: 6
                Rectangle {
                    height: 24; width: animCamT.implicitWidth + 16; radius: 12
                    color: ov.selectedQuickBar.aboveCamera !== false ? "#38BDF8" : Qt.alpha(theme.chrome, 0.06)
                    Text { id: animCamT; anchors.centerIn: parent; text: qsTr("置顶摄像头"); font.family: theme.fontFamily; font.pointSize: 8.25; color: ov.selectedQuickBar.aboveCamera !== false ? "#0B0F19" : theme.primaryText }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: insp.setAnimationAboveCamera(!(ov.selectedQuickBar.aboveCamera !== false)) }
                }
            }

            // Delete overlay button
            Rectangle {
                width: 24; height: 24; radius: 12
                color: Qt.alpha("#EF4444", qDelMa.containsMouse ? 0.18 : 0.10)
                AppLineIcon { anchors.centerIn: parent; width: 12; height: 12; kind: "trash"; color: "#EF4444" }
                MouseArea { id: qDelMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: (quickPill.kind === "videoClip" || quickPill.kind === "animation") ? editor.timeline.deleteSelection() : insp.removeSelectedOverlay() }
            }
        }
    }
}
