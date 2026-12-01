import QtQuick

// Ports DogSCApp/EditorInspectorKnobs.swift (EditorTransactionalKnob):
// 270-degree swept arc rotary console dial supporting drag, Shift fine mode,
// mouse wheel, and inline exact value entry.
Column {
    id: root
    objectName: "editor.inspector.rotary-knob"
    spacing: 4

    property string title: ""
    property real value: 0
    property real minValue: -45
    property real maxValue: 45
    property string format: "degrees" // degrees, percent, multiplier, points
    property color accentColor: theme.platinumAccent
    property bool enabledControl: true
    property bool editingValue: false

    signal beginEdit()
    signal valueMoved(real newValue)
    signal endEdit()
    signal cancelEdit()

    readonly property real norm: {
        const span = maxValue - minValue
        return span > 0 ? Math.min(Math.max((value - minValue) / span, 0), 1) : 0
    }

    function formatValue(v) {
        if (format === "degrees") return v.toFixed(1).replace(/\.0$/, "") + "°"
        if (format === "percent") return Math.round(v * 100) + "%"
        if (format === "multiplier") return v.toFixed(2).replace(/\.?0+$/, "") + "×"
        return Math.round(v) + " pt"
    }

    function commitTyped(txt) {
        editingValue = false
        const parsed = Number(String(txt).replace(/[%pt×x°\s]/gi, ""))
        if (!isFinite(parsed)) return
        const scaled = format === "percent" ? parsed / 100.0 : parsed
        const clamped = Math.min(Math.max(scaled, minValue), maxValue)
        if (Math.abs(clamped - value) > 1e-6) {
            beginEdit(); valueMoved(clamped); endEdit()
        }
    }

    opacity: enabledControl ? 1.0 : 0.42

    // Dial canvas + interactive hit area
    Item {
        id: dialWrap
        anchors.horizontalCenter: parent.horizontalCenter
        width: 64; height: 64

        onWidthChanged: arcCanvas.requestPaint()
        Connections {
            target: root
            function onNormChanged() { arcCanvas.requestPaint() }
        }

        Canvas {
            id: arcCanvas
            anchors.fill: parent
            onPaint: {
                const ctx = getContext("2d")
                ctx.clearRect(0, 0, width, height)
                const cx = width * 0.5, cy = height * 0.5
                const rad = 26
                const startA = 135 * Math.PI / 180
                const sweep = 270 * Math.PI / 180
                ctx.lineCap = "round"
                ctx.lineWidth = 3.5

                // Background arc
                ctx.beginPath()
                ctx.arc(cx, cy, rad, startA, startA + sweep)
                ctx.strokeStyle = Qt.alpha(theme.chrome, 0.12)
                ctx.stroke()

                // Active arc
                if (root.norm > 0.004) {
                    ctx.beginPath()
                    ctx.arc(cx, cy, rad, startA, startA + sweep * root.norm)
                    ctx.strokeStyle = root.accentColor
                    ctx.stroke()
                }
            }
        }

        // Physical circular knob body + rotating indicator needle
        Rectangle {
            anchors.centerIn: parent
            width: 42; height: 42; radius: 21
            color: theme.panelRaised
            border.width: 1
            border.color: Qt.alpha(theme.chrome, (knobMa.pressed || knobMa.containsMouse) ? 0.24 : 0.12)
            scale: knobMa.pressed ? 1.05 : 1.0
            Behavior on scale { NumberAnimation { duration: 100 } }

            Item {
                anchors.fill: parent
                rotation: -135 + 270 * root.norm
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 4; width: 3; height: 9; radius: 1.5
                    color: root.accentColor
                }
            }
        }

        MouseArea {
            id: knobMa
            anchors.fill: parent
            enabled: root.enabledControl && !root.editingValue
            hoverEnabled: true
            cursorShape: enabled ? Qt.SizeVerCursor : Qt.ArrowCursor
            property real startY: 0
            property real startNorm: 0
            property bool dragging: false
            onPressed: mouse => {
                startY = mouse.y
                startNorm = root.norm
                dragging = true
                root.beginEdit()
            }
            onPositionChanged: mouse => {
                if (!dragging) return
                const fine = (mouse.modifiers & Qt.ShiftModifier) !== 0
                const sensitivity = fine ? 360.0 : 120.0
                const nextNorm = Math.min(Math.max(startNorm + (startY - mouse.y) / sensitivity, 0), 1)
                const nextVal = root.minValue + nextNorm * (root.maxValue - root.minValue)
                root.valueMoved(nextVal)
                if (typeof consoleHud !== "undefined" && consoleHud && root.title.length > 0)
                    consoleHud.show(root.title, root.formatValue(nextVal))
            }
            onReleased: {
                if (dragging) {
                    dragging = false
                    root.endEdit()
                    if (typeof consoleHud !== "undefined" && consoleHud) consoleHud.release()
                }
            }
            onCanceled: {
                if (dragging) {
                    dragging = false
                    root.cancelEdit()
                    if (typeof consoleHud !== "undefined" && consoleHud) consoleHud.release()
                }
            }
            onWheel: wheel => {
                if (!enabled) return
                const fine = (wheel.modifiers & Qt.ShiftModifier) !== 0
                const step = (fine ? 0.005 : 0.025) * (wheel.angleDelta.y > 0 ? 1 : -1)
                const nextNorm = Math.min(Math.max(root.norm + step, 0), 1)
                const nextVal = root.minValue + nextNorm * (root.maxValue - root.minValue)
                root.beginEdit()
                root.valueMoved(nextVal)
                root.endEdit()
                if (typeof consoleHud !== "undefined" && consoleHud && root.title.length > 0) {
                    consoleHud.show(root.title, root.formatValue(nextVal))
                    consoleHud.release()
                }
            }
        }
    }

    // Inline editable readout
    Item {
        anchors.horizontalCenter: parent.horizontalCenter
        width: 58; height: 18
        Text {
            visible: !root.editingValue
            anchors.centerIn: parent
            text: root.formatValue(root.value)
            font.family: "Consolas"; font.pointSize: 8.25
            color: knobMa.pressed ? theme.primaryText : theme.secondaryText
        }
        MouseArea {
            visible: !root.editingValue
            anchors.fill: parent; enabled: root.enabledControl
            cursorShape: Qt.IBeamCursor
            onClicked: {
                root.editingValue = true
                knobInput.text = root.format === "percent" ? String(Math.round(root.value * 100)) : root.value.toFixed(1).replace(/\.0$/, "")
                knobInput.forceActiveFocus(); knobInput.selectAll()
            }
        }
        Rectangle {
            visible: root.editingValue
            anchors.fill: parent; radius: 4
            color: theme.controlWell; border.width: 1; border.color: theme.platinumAccent
            TextInput {
                id: knobInput
                anchors.fill: parent; anchors.leftMargin: 4; anchors.rightMargin: 4
                horizontalAlignment: TextInput.AlignHCenter; verticalAlignment: TextInput.AlignVCenter
                font.family: "Consolas"; font.pointSize: 8; color: theme.primaryText
                onAccepted: root.commitTyped(text)
                Keys.onEscapePressed: root.editingValue = false
                onActiveFocusChanged: if (!activeFocus && root.editingValue) root.commitTyped(text)
            }
        }
    }

    Text {
        anchors.horizontalCenter: parent.horizontalCenter
        text: root.title
        font.family: theme.fontFamily
        font.pointSize: 8.25
        color: theme.secondaryText
    }
}
