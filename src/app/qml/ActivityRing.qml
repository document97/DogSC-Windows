import QtQuick

// Shared adaptive circular activity / progress ring (Mono Design System).
// Supports indeterminate spinning (respecting theme.reducesMotion) and determinate 0..1 progress.
Item {
    id: root
    property int size: 18
    property real strokeWidth: 2.2
    property bool indeterminate: true
    property real progress: 0.0
    property color color: theme.focusRingBlue
    property color trackColor: Qt.alpha(theme.chrome, 0.14)

    width: size
    height: size
    implicitWidth: size
    implicitHeight: size

    property real spinAngle: 0.0

    NumberAnimation on spinAngle {
        running: root.visible && root.indeterminate && !theme.reducesMotion
        from: 0
        to: 360
        duration: 1050
        loops: Animation.Infinite
    }

    onProgressChanged: ringCanvas.requestPaint()
    onIndeterminateChanged: ringCanvas.requestPaint()
    onSpinAngleChanged: ringCanvas.requestPaint()
    onColorChanged: ringCanvas.requestPaint()
    onTrackColorChanged: ringCanvas.requestPaint()
    onWidthChanged: ringCanvas.requestPaint()
    onHeightChanged: ringCanvas.requestPaint()

    Canvas {
        id: ringCanvas
        anchors.fill: parent
        renderStrategy: Canvas.Cooperative
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            var w = width
            var h = height
            if (w <= 2 || h <= 2)
                return
            var cx = w * 0.5
            var cy = h * 0.5
            var sw = Math.max(1.0, Math.min(root.strokeWidth, Math.min(w, h) * 0.3))
            var r = Math.max(1.0, Math.min(w, h) * 0.5 - sw * 0.5 - 0.5)

            // Track ring
            ctx.beginPath()
            ctx.arc(cx, cy, r, 0, Math.PI * 2, false)
            ctx.lineWidth = sw
            ctx.strokeStyle = root.trackColor
            ctx.stroke()

            // Active arc
            var startRad = -Math.PI * 0.5
            var sweepRad = 0
            if (root.indeterminate) {
                var deg = theme.reducesMotion ? 0 : root.spinAngle
                startRad = (deg - 90) * Math.PI / 180.0
                sweepRad = Math.PI * 0.65
            } else {
                var p = Math.max(0.0, Math.min(1.0, root.progress))
                sweepRad = p * Math.PI * 2.0
            }
            if (sweepRad > 0.01) {
                ctx.beginPath()
                ctx.arc(cx, cy, r, startRad, startRad + sweepRad, false)
                ctx.lineWidth = sw
                ctx.lineCap = "round"
                ctx.strokeStyle = root.color
                ctx.stroke()
            }
        }
    }
}
