import QtQuick
import QtQuick.Shapes
import QtQuick.Window
import DogSC

// Drawing a region on one display: the desktop dims, a drag cuts the region
// out, eight handles resize it and dragging inside moves it. Once a region
// settles, one toolbar offers shape presets, the size in pixels, cancel and
// start. Return starts, Esc cancels.
Window {
    id: root
    readonly property var selector: recorder.selector
    readonly property bool active: selector.source === "area"
    property var targetScreen: null
    readonly property rect bounds: Qt.rect(0, 0, width, height)
    readonly property rect availableBounds: {
        if (!targetScreen || width <= 0 || height <= 0) return bounds
        const avail = recorderWindows.availableGeometryAt(Qt.point(x + width / 2, y + height / 2))
        if (avail.width <= 0 || avail.height <= 0) return bounds
        const lx = Math.max(0, avail.x - x)
        const ly = Math.max(0, avail.y - y)
        const rx = Math.min(width, avail.x + avail.width - x)
        const ry = Math.min(height, avail.y + avail.height - y)
        return (rx > lx && ry > ly) ? Qt.rect(lx, ly, rx - lx, ry - ly) : bounds
    }
    readonly property real ui: selectionGeometry.areaInterfaceScale(bounds)
    readonly property real bar: selectionGeometry.areaToolbarScale(availableBounds)
    readonly property real pixelRatio: targetScreen ? targetScreen.devicePixelRatio : 1
    readonly property var presets: [{ title: "自由", aspect: 0 }, { title: "16:9", aspect: 16 / 9 },
                                    { title: "4:3", aspect: 4 / 3 }, { title: "1:1", aspect: 1 },
                                    { title: "9:16", aspect: 9 / 16 }]

    // The confirmed region; the shown one may still be gliding towards it.
    property rect selection: Qt.rect(0, 0, 0, 0)
    property bool hasRegion: false
    readonly property bool valid: hasRegion && selection.width >= 24 && selection.height >= 24
    property string drag: ""
    property point anchor
    property point grabOffset
    property int handle: -1
    property rect original
    property int preset: 0
    property bool linked: false
    property bool gliding: false
    property real sx: selection.x
    property real sy: selection.y
    property real sw: selection.width
    property real sh: selection.height
    Behavior on sx { enabled: root.gliding; NumberAnimation { duration: 320; easing.type: Easing.OutCubic } }
    Behavior on sy { enabled: root.gliding; NumberAnimation { duration: 320; easing.type: Easing.OutCubic } }
    Behavior on sw { enabled: root.gliding; NumberAnimation { duration: 320; easing.type: Easing.OutCubic } }
    Behavior on sh { enabled: root.gliding; NumberAnimation { duration: 320; easing.type: Easing.OutCubic } }
    readonly property rect shown: Qt.rect(sx, sy, sw, sh)

    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.NoDropShadowWindowHint
    color: "transparent"
    title: "DogSC Area"
    visible: false

    onActiveChanged: {
        if (!active) { hide(); return }
        const name = selector.screenNameFor(selector.areaDisplayId)
        targetScreen = null
        for (const s of Qt.application.screens) if (s.name === name) targetScreen = s
        if (targetScreen) {
            screen = targetScreen
            x = targetScreen.virtualX; y = targetScreen.virtualY
            width = targetScreen.width; height = targetScreen.height
        }
        reset()
        show()
        raise()
        requestActivate()
    }
    function reset() {
        gliding = false
        hasRegion = false
        drag = ""
        preset = 0
        linked = false
        selection = Qt.rect(0, 0, 0, 0)
        syncFields()
    }
    function aspect() { return presets[preset].aspect }
    function pixels(v) { return Math.round(v * pixelRatio) }
    function syncFields() {
        widthField.text = hasRegion ? pixels(selection.width) : ""
        heightField.text = hasRegion ? pixels(selection.height) : ""
    }
    function integral(r) {
        const x0 = Math.floor(r.x), y0 = Math.floor(r.y)
        return Qt.rect(x0, y0, Math.ceil(r.x + r.width) - x0, Math.ceil(r.y + r.height) - y0)
    }
    // Explicit size choices glide from what is on screen now.
    function glideTo(r, updateFields) {
        gliding = !theme.reducesMotion && valid
        selection = r
        hasRegion = true
        if (updateFields !== false) syncFields()
        glideEnd.restart()
        announce()
    }
    function announce() {
        if (!valid || width <= 0 || height <= 0) return
        selector.areaChanged(selection.x / width, selection.y / height, selection.width / width,
                             selection.height / height)
    }
    function choosePreset(index) {
        if (index === preset) return
        preset = index
        linked = presets[index].aspect > 0
        if (presets[index].aspect > 0)
            glideTo(hasRegion ? selectionGeometry.aspectRect(aspect(), selection, bounds)
                              : selectionGeometry.centeredRect(aspect(), bounds))
    }
    function applyManualSize() {
        let w = parseInt(widthField.text), h = parseInt(heightField.text)
        if (!(w >= 64) || !(h >= 64)) return
        if (linked && aspect() > 0) {
            h = Math.max(Math.round(w / aspect()), 64)
            heightField.text = h
        } else {
            preset = 0
        }
        const r = selectionGeometry.manualRect(w, h, pixelRatio, hasRegion ? selection : Qt.rect(0, 0, 0, 0), bounds)
        if (r.width > 0) glideTo(r, false)
    }
    function confirm() {
        if (!valid) return
        selector.finishArea(selector.areaDisplayId, selection.x / width, selection.y / height,
                            selection.width / width, selection.height / height)
    }
    Timer { id: glideEnd; interval: 340; onTriggered: root.gliding = false }

    // The desktop dims; the region is a clear cut-out.
    Shape {
        anchors.fill: parent
        ShapePath {
            fillRule: ShapePath.OddEvenFill
            strokeWidth: -1
            fillColor: Qt.rgba(0, 0, 0, 0.25)
            PathRectangle { x: 0; y: 0; width: root.width; height: root.height }
            PathRectangle { x: root.sx; y: root.sy; width: root.hasRegion ? root.sw : 0; height: root.hasRegion ? root.sh : 0 }
        }
    }
    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.CrossCursor
        onPressed: mouse => {
            root.gliding = false
            glideEnd.stop()
            const p = Qt.point(mouse.x, mouse.y)
            const h = root.hasRegion ? selectionGeometry.handleNear(p, root.selection, root.ui) : -1
            if (h >= 0) {
                root.drag = "resize"; root.handle = h; root.original = root.selection
            } else if (root.hasRegion && mouse.x >= root.selection.x && mouse.x <= root.selection.x + root.selection.width
                       && mouse.y >= root.selection.y && mouse.y <= root.selection.y + root.selection.height) {
                root.drag = "move"; root.grabOffset = Qt.point(mouse.x - root.selection.x, mouse.y - root.selection.y)
            } else {
                root.drag = "create"; root.anchor = p
                root.hasRegion = false
                root.selection = Qt.rect(p.x, p.y, 0, 0)
            }
            root.syncFields()
        }
        onPositionChanged: mouse => {
            const p = Qt.point(mouse.x, mouse.y)
            if (root.drag === "create") {
                root.selection = selectionGeometry.dragRect(root.anchor, p, root.aspect(), root.bounds)
                root.hasRegion = true
            } else if (root.drag === "move") {
                root.selection = selectionGeometry.movedRect(root.selection, Qt.point(p.x - root.grabOffset.x, p.y - root.grabOffset.y), root.bounds)
            } else if (root.drag === "resize") {
                root.selection = selectionGeometry.resizedRect(root.original, root.handle, p, root.aspect(), root.bounds)
            } else {
                return
            }
            root.syncFields()
        }
        onReleased: {
            const was = root.drag
            root.drag = ""
            if (!was) return
            if (!root.valid) {
                root.hasRegion = false
                root.selection = Qt.rect(0, 0, 0, 0)
                root.syncFields()
                return
            }
            root.selection = root.integral(root.selection)
            root.syncFields()
            root.announce()
        }
    }

    // The region: a white frame, a faint inner line and eight handles.
    Item {
        visible: root.hasRegion
        x: root.sx; y: root.sy; width: root.sw; height: root.sh
        Rectangle {
            anchors.fill: parent
            color: "transparent"
            border.color: Qt.rgba(1, 1, 1, 0.96)
            border.width: 3 * root.ui
        }
        Rectangle {
            anchors.fill: parent
            anchors.margins: 3 * root.ui
            color: "transparent"
            border.color: Qt.rgba(1, 1, 1, 0.44)
            border.width: Math.max(root.ui, 1)
        }
        Repeater {
            model: 8
            Rectangle {
                required property int index
                readonly property point at: selectionGeometry.handlePoint(index, Qt.rect(0, 0, root.sw, root.sh))
                x: at.x - width / 2; y: at.y - height / 2
                width: 16 * root.ui; height: width; radius: width / 2
                color: Qt.rgba(1, 1, 1, 0.98)
                border.color: Qt.rgba(0, 0, 0, 0.18)
                border.width: 1
            }
        }
        Rectangle {
            anchors.centerIn: parent
            width: sizeText.implicitWidth + 28 * root.ui
            height: 32 * root.ui
            radius: 9 * root.ui
            color: Qt.rgba(0, 0, 0, 0.78)
            Text {
                id: sizeText
                anchors.centerIn: parent
                text: root.pixels(root.selection.width) + " × " + root.pixels(root.selection.height)
                font.family: theme.fontFamily
                font.pixelSize: Math.max(1, 12.5 * root.ui)
                font.weight: Font.DemiBold
                font.features: { "tnum": 1 }
                color: "white"
            }
        }
    }

    // Keyboard hint pill: before selection shows drag hint; once a valid region
    // exists shows Space-to-record hint and dodges the floating toolbar.
    RecorderSurface {
        id: escapeHintCard
        readonly property bool ready: root.valid && root.drag === ""
        readonly property real hintW: Math.min(hintRow.implicitWidth + 44 * root.ui, Math.max(root.availableBounds.width, 80))
        readonly property real hintH: 44 * root.ui
        readonly property real centerX: root.availableBounds.x + (root.availableBounds.width - hintW) / 2
        readonly property real centerY: root.availableBounds.y + (root.availableBounds.height - hintH) / 2
        readonly property real topY: root.availableBounds.y + 12 * root.ui
        function overlapsToolbar(hy) {
            if (!ready || !toolbar.visible) return false
            const pad = 12 * root.ui
            return !(centerX + hintW <= toolbar.x - pad || centerX >= toolbar.x + toolbar.width + pad ||
                     hy + hintH <= toolbar.y - pad || hy >= toolbar.y + toolbar.height + pad)
        }
        readonly property bool shiftedTop: ready && overlapsToolbar(centerY)
        readonly property real resolvedY: shiftedTop ? topY : centerY
        visible: root.drag === "" && !(shiftedTop && overlapsToolbar(topY))
        x: Math.round(centerX)
        y: Math.round(resolvedY)
        width: hintW
        height: hintH
        radius: height / 2
        Accessible.name: qsTr(ready ? "按空格开始录制，按 Esc 取消" : "拖动选择录制区域，按 Esc 取消")
        Row {
            id: hintRow
            anchors.centerIn: parent
            spacing: 12 * root.ui
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr(escapeHintCard.ready ? "按空格开始录制" : "拖动选择录制区域")
                font.family: theme.fontFamily
                font.pixelSize: Math.max(1, 13 * root.ui)
                font.weight: Font.DemiBold
                color: theme.ink
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: "esc"
                font.pixelSize: Math.max(1, 11 * root.ui)
                font.weight: Font.DemiBold
                color: Qt.alpha(theme.ink, 0.56)
            }
        }
    }

    // One row on one surface: shapes, size, then the two actions.
    RecorderSurface {
        id: toolbar
        objectName: "areaSelection.toolbar"
        readonly property real s: root.bar
        readonly property rect frame: selectionGeometry.areaToolbarFrame(root.shown, root.availableBounds, s)
        visible: opacity > 0
        opacity: root.valid && root.drag !== "create" ? 1 : 0
        Behavior on opacity { enabled: !theme.reducesMotion; NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
        x: frame.x; y: frame.y; width: frame.width; height: frame.height
        radius: 30 * s
        MouseArea { anchors.fill: parent }

        Rectangle {
            x: [12, 60, 108, 156, 204][root.preset] * toolbar.s
            y: 14 * toolbar.s; width: 46 * toolbar.s; height: 32 * toolbar.s
            radius: height / 2
            color: theme.selection
            Behavior on x { enabled: !theme.reducesMotion; NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }
        }
        Repeater {
            model: root.presets
            Item {
                id: presetButton
                required property int index
                required property var modelData
                objectName: "areaSelection.preset." + index
                x: [12, 60, 108, 156, 204][index] * toolbar.s
                y: 14 * toolbar.s; width: 46 * toolbar.s; height: 32 * toolbar.s
                Accessible.role: Accessible.Button
                Accessible.name: qsTr(modelData.title)
                Text {
                    anchors.centerIn: parent
                    text: qsTr(presetButton.modelData.title)
                    font.family: theme.fontFamily
                    font.pixelSize: Math.max(1, 12 * toolbar.s)
                    font.weight: Font.DemiBold
                    color: Qt.alpha(theme.ink, root.preset === presetButton.index || presetArea.containsMouse ? 1 : 0.65)
                }
                MouseArea {
                    id: presetArea
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: root.choosePreset(presetButton.index)
                }
            }
        }
        Rectangle {
            x: 262 * toolbar.s; y: 14 * toolbar.s; width: 172 * toolbar.s; height: 32 * toolbar.s
            radius: 16 * toolbar.s
            color: Qt.alpha(theme.chrome, theme.dark ? 0.14 : 0.09)
            border.width: 1
            border.color: Qt.alpha(theme.ink, theme.dark ? 0.16 : 0.10)
        }
        SizeField {
            id: widthField
            x: 270 * toolbar.s
            Accessible.name: qsTr("录制区域宽度（像素）")
        }
        SizeField {
            id: heightField
            x: 366 * toolbar.s
            Accessible.name: qsTr("录制区域高度（像素）")
        }
        Item {
            objectName: "areaSelection.link"
            x: 334 * toolbar.s; y: 16 * toolbar.s; width: 28 * toolbar.s; height: 28 * toolbar.s
            Accessible.role: Accessible.CheckBox
            Accessible.name: qsTr("锁定宽高比例")
            Accessible.checked: root.linked
            Accessible.description: qsTr(root.linked ? "宽高比例已锁定" : "宽高比例未锁定")
            RecorderGlyph {
                anchors.centerIn: parent
                width: 16 * toolbar.s; height: width
                kind: "link"
                color: Qt.alpha(theme.ink, root.linked ? 1 : 0.55)
            }
            MouseArea { anchors.fill: parent; onClicked: root.linked = !root.linked }
        }
        RecorderPillButton {
            x: 444 * toolbar.s; y: 8 * toolbar.s
            width: 62; height: 44
            scale: toolbar.s
            transformOrigin: Item.TopLeft
            text: "取消"
            onClicked: root.selector.cancel()
        }
        Rectangle {
            id: confirmButton
            objectName: "areaSelection.start"
            x: 510 * toolbar.s; y: 8 * toolbar.s; width: 124 * toolbar.s; height: 44 * toolbar.s
            radius: 22 * toolbar.s
            opacity: root.valid ? 1 : 0.46
            color: Qt.rgba(1, 0.27, 0.23, confirmArea.pressed ? 0.78 : confirmArea.containsMouse ? 0.92 : 1)
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("开始录制")
            Text {
                anchors.centerIn: parent
                text: qsTr("开始录制")
                font.family: theme.fontFamily
                font.pixelSize: Math.max(1, 13 * toolbar.s)
                font.weight: Font.DemiBold
                color: "white"
            }
            MouseArea {
                id: confirmArea
                anchors.fill: parent
                hoverEnabled: true
                onClicked: root.confirm()
            }
        }
    }
    component SizeField: TextInput {
        y: 14 * toolbar.s
        width: 60 * toolbar.s
        height: 32 * toolbar.s
        horizontalAlignment: TextInput.AlignHCenter
        verticalAlignment: TextInput.AlignVCenter
        validator: IntValidator { bottom: 0; top: 99999 }
        selectByMouse: true
        font.family: theme.fontFamily
        font.pixelSize: Math.max(1, 14 * toolbar.s)
        font.weight: Font.DemiBold
        font.features: { "tnum": 1 }
        color: theme.ink
        selectionColor: Qt.alpha(theme.ink, 0.25)
        // Typing a size and pressing Return applies it.
        onAccepted: root.applyManualSize()
    }
    Shortcut { enabled: root.active; sequences: [StandardKey.Cancel]; onActivated: root.selector.cancel() }
    Shortcut {
        enabled: root.active && !widthField.activeFocus && !heightField.activeFocus
        sequences: ["Return", "Enter"]
        onActivated: root.confirm()
    }
    Shortcut {
        enabled: root.active && root.valid && root.drag === "" && !widthField.activeFocus && !heightField.activeFocus
        sequence: "Space"
        onActivated: root.confirm()
    }
}
