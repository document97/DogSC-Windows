import QtQuick

// EditorBarSlider.swift: studio filled-bar continuous slider with value readout
// and transactional drag signals (beginEdit / valueMoved / endEdit / cancelEdit).
Item {
    id: root
    property string title: ""
    property real value: 0
    property real minValue: 0
    property real maxValue: 1
    property string format: "percent" // percent, points, seconds, multiplier, degrees, decimal1, decimal2
    property bool enabledControl: true

    signal beginEdit()
    signal valueMoved(real newValue)
    signal endEdit()
    signal cancelEdit()

    width: parent ? parent.width : 284
    implicitHeight: title.length > 0 ? 48 : 30
    opacity: enabledControl ? 1.0 : 0.45

    // EditorSliderScale.swift: logarithmic travel for multiplier/seconds/points on non-negative ranges.
    readonly property real scaleKnee: {
        const span = maxValue - minValue
        if (span <= 0 || minValue < 0) return 0
        if (format === "multiplier") return 1.0
        if (format === "seconds") return 0.5
        if (format === "points") return Math.max(span / 8.0, 1.0)
        return 0
    }

    function fractionForValue(v) {
        const span = maxValue - minValue
        if (span <= 0 || !isFinite(v)) return 0
        const delta = Math.min(Math.max(v - minValue, 0), span)
        if (scaleKnee > 0) {
            const k = Math.max(scaleKnee, 1e-6)
            return Math.log1p(delta / k) / Math.log1p(span / k)
        }
        return delta / span
    }

    function valueForFraction(f) {
        const clamped = Math.min(Math.max(f, 0), 1)
        const span = maxValue - minValue
        if (span <= 0) return minValue
        if (scaleKnee > 0) {
            const k = Math.max(scaleKnee, 1e-6)
            return Math.min(minValue + k * Math.expm1(clamped * Math.log1p(span / k)), maxValue)
        }
        return minValue + clamped * span
    }

    function scaleTickFractions(trackWidth) {
        const span = maxValue - minValue
        if (span <= 0 || trackWidth < 80) return []
        const candidates = []
        if (scaleKnee > 0) {
            for (let exp = -3; exp <= 6; ++exp) {
                const mults = [1.0, 2.0, 5.0]
                for (let i = 0; i < mults.length; ++i) {
                    const mark = mults[i] * Math.pow(10, exp)
                    if (mark > minValue && mark < maxValue) candidates.push(mark)
                }
            }
        } else {
            const rawStep = span / 4.0
            const mag = Math.pow(10, Math.floor(Math.log10(rawStep)))
            const units = [1.0, 2.0, 5.0, 10.0]
            let unit = 10.0
            for (let i = 0; i < units.length; ++i) {
                if (units[i] * mag >= rawStep) { unit = units[i]; break }
            }
            const step = unit * mag
            let mark = Math.ceil(minValue / step) * step
            while (mark < maxValue) {
                if (mark > minValue) candidates.push(mark)
                mark += step
            }
        }
        candidates.sort((a, b) => a - b)
        const result = []
        let prevX = 0
        for (let i = 0; i < candidates.length; ++i) {
            const f = fractionForValue(candidates[i])
            const x = f * trackWidth
            if (x - prevX >= 38 && trackWidth - x >= 38) {
                result.push(f)
                prevX = x
            }
        }
        return result
    }

    readonly property real norm: fractionForValue(value)

    property bool editingValue: false

    function formatValue(v) {
        if (format === "percent") return Math.round(v * 100) + "%"
        if (format === "points") return Math.round(v) + " pt"
        if (format === "seconds") return v.toFixed(2).replace(/\.?0+$/, "") + "s"
        if (format === "multiplier") return v.toFixed(2).replace(/\.?0+$/, "") + "×"
        if (format === "degrees") return v.toFixed(1).replace(/\.0$/, "") + "°"
        if (format === "decimal1") return v.toFixed(1)
        return v.toFixed(2)
    }

    function rawEditText(v) {
        if (format === "percent") return String(Math.round(v * 100))
        if (format === "points") return String(Math.round(v))
        if (format === "degrees") return v.toFixed(1).replace(/\.0$/, "")
        if (format === "decimal1") return v.toFixed(1)
        return v.toFixed(2).replace(/\.?0+$/, "")
    }

    function commitTypedValue(text) {
        editingValue = false
        const cleaned = String(text).replace(/[%pt×x°s\s]/gi, "")
        const parsed = Number(cleaned)
        if (!isFinite(parsed)) return
        const scaled = (format === "percent") ? (parsed / 100.0) : parsed
        const clamped = Math.min(Math.max(scaled, minValue), maxValue)
        if (Math.abs(clamped - value) > 1e-6) {
            beginEdit()
            valueMoved(clamped)
            endEdit()
        }
    }

    Column {
        anchors.fill: parent
        spacing: 5

        Item {
            visible: root.title.length > 0
            width: parent.width
            height: visible ? 18 : 0
            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                text: root.title
                font.family: theme.fontFamily
                font.pointSize: 8.75
                color: theme.secondaryText
            }
            Item {
                visible: !root.editingValue
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: valLabel.implicitWidth + 8
                height: 18
                Rectangle {
                    anchors.fill: parent; radius: 4
                    color: Qt.alpha(theme.chrome, valClick.containsMouse && root.enabledControl ? 0.08 : 0)
                }
                Text {
                    id: valLabel
                    anchors.centerIn: parent
                    text: root.formatValue(root.value)
                    font.family: "Consolas"
                    font.pointSize: 8.5
                    color: dragArea.pressed ? theme.primaryText : theme.secondaryText
                }
                MouseArea {
                    id: valClick
                    anchors.fill: parent
                    enabled: root.enabledControl
                    hoverEnabled: true
                    cursorShape: enabled ? Qt.IBeamCursor : Qt.ArrowCursor
                    onClicked: {
                        root.editingValue = true
                        valInput.text = root.rawEditText(root.value)
                        valInput.forceActiveFocus()
                        valInput.selectAll()
                    }
                }
            }
            Rectangle {
                visible: root.editingValue
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: 66; height: 18; radius: 4
                color: theme.controlWell
                border.width: 1; border.color: Qt.alpha(theme.platinumAccent, 0.65)
                TextInput {
                    id: valInput
                    anchors.fill: parent; anchors.leftMargin: 5; anchors.rightMargin: 5
                    verticalAlignment: TextInput.AlignVCenter
                    horizontalAlignment: TextInput.AlignRight
                    font.family: "Consolas"; font.pointSize: 8.25
                    color: theme.primaryText
                    selectionColor: theme.selection
                    selectedTextColor: theme.primaryText
                    onAccepted: root.commitTypedValue(text)
                    Keys.onEscapePressed: root.editingValue = false
                    onActiveFocusChanged: if (!activeFocus && root.editingValue) root.commitTypedValue(text)
                }
            }
        }

        Rectangle {
            id: track
            width: parent.width
            height: 26
            radius: 8
            color: theme.controlWell
            border.width: 1
            border.color: dragArea.pressed
                ? Qt.alpha(theme.platinumAccent, 0.55)
                : Qt.alpha(theme.chrome, dragArea.containsMouse ? 0.14 : 0.08)
            clip: true

            Rectangle {
                height: parent.height
                width: Math.max(0, Math.round(parent.width * root.norm))
                radius: 7
                color: Qt.alpha(theme.platinumAccent, dragArea.pressed ? 0.28 : 0.18)
            }

            Repeater {
                model: root.scaleTickFractions(track.width)
                delegate: Rectangle {
                    required property real modelData
                    x: Math.round(track.width * modelData)
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 3
                    width: 1
                    height: 5
                    color: Qt.alpha(theme.chrome, 0.14)
                }
            }

            Rectangle {
                width: 3
                height: 14
                radius: 1.5
                anchors.verticalCenter: parent.verticalCenter
                x: Math.min(Math.max(Math.round(parent.width * root.norm) - 1, 3), Math.max(parent.width - 6, 3))
                color: theme.platinumAccent
            }

            MouseArea {
                id: dragArea
                anchors.fill: parent
                enabled: root.enabledControl
                hoverEnabled: true
                preventStealing: true
                acceptedButtons: Qt.LeftButton
                cursorShape: enabled ? Qt.SizeHorCursor : Qt.ArrowCursor
                property bool dragging: false

                function emitForX(mx) {
                    const frac = Math.min(Math.max(mx / Math.max(track.width, 1), 0), 1)
                    const nextVal = root.valueForFraction(frac)
                    root.valueMoved(nextVal)
                    if (typeof consoleHud !== "undefined" && consoleHud && root.title.length > 0)
                        consoleHud.show(root.title, root.formatValue(nextVal))
                }
                onPressed: mouse => {
                    mouse.accepted = true
                    dragging = true
                    root.beginEdit()
                    emitForX(mouse.x)
                }
                onPositionChanged: mouse => {
                    if (dragging) {
                        mouse.accepted = true
                        emitForX(mouse.x)
                    }
                }
                onReleased: mouse => {
                    if (!dragging) return
                    emitForX(mouse.x)
                    dragging = false
                    root.endEdit()
                    if (typeof consoleHud !== "undefined" && consoleHud) consoleHud.release()
                }
                onCanceled: {
                    if (!dragging) return
                    dragging = false
                    root.cancelEdit()
                    if (typeof consoleHud !== "undefined" && consoleHud) consoleHud.release()
                }
            }
        }
    }
}
