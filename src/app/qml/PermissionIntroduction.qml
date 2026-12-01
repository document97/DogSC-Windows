import QtQuick
import QtQuick.Effects
import QtQuick.Shapes
import QtQuick.Window

// The opening title: one take on a darkened desktop. The icon pulls into
// focus, a hairline ring records one revolution around it and the wordmark
// rises from its baseline; then the stage clears while the brand docks into
// the real permission window. Every layer is a pure function of one clock,
// scheduled once; Esc or leaving the app ends it at once.
Window {
    id: root
    property Window destination
    property real clock: 0
    property bool presenting: false
    signal handOffStarted()
    signal pageRevealed()
    signal finished(bool activateDestination)

    readonly property real stageScale: Math.min(Math.max(height / 1000, 0.86), 1.3)
    readonly property real iconSize: 132 * stageScale
    readonly property real wordSize: 58 * stageScale
    readonly property point centre: Qt.point(width / 2, height / 2 - 26 * stageScale)
    readonly property point iconCentre: Qt.point(centre.x, centre.y - 64 * stageScale)
    readonly property real ringRadius: iconSize * 0.75
    readonly property real brandSize: 32
    readonly property point brandInset: Qt.point(36, 26)
    // Where the live header draws the brand, in this window's coordinates.
    readonly property point brandCentre: destination
        ? Qt.point(destination.x - x + brandInset.x + brandSize / 2, destination.y - y + brandInset.y + brandSize / 2)
        : Qt.point(width / 2, height / 2)

    flags: Qt.Window | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.NoDropShadowWindowHint
    color: "transparent"
    title: "DogSC Introduction"
    visible: false

    readonly property var arrive: bezier(0.16, 1, 0.3, 1)
    readonly property var sweep: bezier(0.62, 0, 0.3, 1)
    readonly property var dock: bezier(0.34, 0, 0.1, 1)
    readonly property var easeInOut: bezier(0.42, 0, 0.58, 1)
    readonly property var easeOut: bezier(0, 0, 0.58, 1)
    readonly property real settle: 2380

    function bezier(x1, y1, x2, y2) {
        return function(x) {
            if (x <= 0) return 0
            if (x >= 1) return 1
            let lo = 0, hi = 1, t = x
            for (let i = 0; i < 24; ++i) {
                t = (lo + hi) / 2
                const u = 1 - t
                const bx = 3 * x1 * t * u * u + 3 * x2 * t * t * u + t * t * t
                if (bx < x) lo = t; else hi = t
            }
            const u = 1 - t
            return 3 * y1 * t * u * u + 3 * y2 * t * t * u + t * t * t
        }
    }
    function at(start, duration, from, to, easing) {
        const p = Math.min(Math.max((clock - start) / duration, 0), 1)
        return from + (to - from) * (easing ? easing(p) : easeInOut(p))
    }

    function play() {
        if (presenting || !destination) return
        const cx = destination.x + destination.width / 2, cy = destination.y + destination.height / 2
        const screens = Qt.application.screens
        let target = screens[0]
        for (let i = 0; i < screens.length; ++i)
            if (cx >= screens[i].virtualX && cx < screens[i].virtualX + screens[i].width
                && cy >= screens[i].virtualY && cy < screens[i].virtualY + screens[i].height)
                target = screens[i]
        x = target.virtualX; y = target.virtualY
        width = target.width; height = target.height
        clock = 0
        fadeOut.stop()
        opacity = 1
        presenting = true
        show()
        raise()
        requestActivate()
        timeline.restart()
    }
    function skip() { finish(true, false) }
    function cancel() { if (presenting) finish(false, false) }
    function finish(activate, natural) {
        if (!presenting) return
        presenting = false
        timeline.stop()
        finished(activate)
        // Let the live header repaint beneath its docked copy first.
        if (natural && !theme.reducesMotion) fadeOut.restart()
        else hide()
    }

    NumberAnimation {
        id: timeline
        target: root; property: "clock"
        from: 0; to: 3380; duration: 3380
        onFinished: root.finish(true, true)
    }
    NumberAnimation {
        id: fadeOut
        target: root; property: "opacity"
        to: 0; duration: 160
        onFinished: root.hide()
    }
    property bool handedOff: false
    property bool revealed: false
    onClockChanged: {
        if (clock === 0) { handedOff = false; revealed = false; return }
        if (!handedOff && clock >= settle) { handedOff = true; handOffStarted() }
        if (!revealed && clock >= settle + 260) { revealed = true; pageRevealed() }
    }
    Connections {
        target: Qt.application
        function onStateChanged() { if (Qt.application.state !== Qt.ApplicationActive) root.cancel() }
    }

    // Darkened desktop with a vignette; the page window clears it.
    Item {
        id: glass
        anchors.fill: parent
        opacity: root.clock < root.settle ? root.at(0, 550, 0, 1, root.easeOut)
                                          : root.at(root.settle, 780, 1, 0, root.easeInOut)
        Rectangle { anchors.fill: parent; color: Qt.rgba(0.02, 0.02, 0.03, 0.66) }
        Shape {
            anchors.fill: parent
            ShapePath {
                strokeColor: "transparent"
                fillGradient: RadialGradient {
                    centerX: glass.width / 2; centerY: glass.height / 2
                    centerRadius: Math.hypot(glass.width, glass.height) * 0.58
                    focalX: centerX; focalY: centerY
                    GradientStop { position: 0.3; color: "transparent" }
                    GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 0.46) }
                }
                PathRectangle { width: glass.width; height: glass.height }
            }
        }
    }

    Shape {
        id: glow
        readonly property real side: 820 * root.stageScale
        x: root.centre.x - side / 2
        y: root.centre.y - 20 * root.stageScale - side / 2
        width: side; height: side
        opacity: root.clock < root.settle ? root.at(180, 1100, 0, 1) : root.at(root.settle, 500, 1, 0)
        ShapePath {
            strokeColor: "transparent"
            fillGradient: RadialGradient {
                centerX: glow.side / 2; centerY: glow.side / 2
                centerRadius: glow.side / 2
                focalX: centerX; focalY: centerY
                GradientStop { position: 0; color: Qt.rgba(0.86, 0.92, 1, 0.16) }
                GradientStop { position: 0.42; color: Qt.rgba(0.86, 0.92, 1, 0.045) }
                GradientStop { position: 1; color: "transparent" }
            }
            PathRectangle { width: glow.side; height: glow.side }
        }
    }

    // One revolution around the icon.
    Shape {
        id: ring
        readonly property real progress: root.at(480, 860, 0, 1, root.sweep)
        readonly property real side: root.ringRadius * 2 + 8 * root.stageScale
        x: root.iconCentre.x - side / 2
        y: root.iconCentre.y - side / 2
        width: side; height: side
        visible: progress > 0
        opacity: root.at(1380, 620, 1, 0)
        scale: root.at(1380, 620, 1, 1.08, root.arrive)
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: Qt.rgba(1, 1, 1, 0.36)
            strokeWidth: Math.max(1, 1.25 * root.stageScale)
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            PathAngleArc {
                centerX: ring.side / 2; centerY: ring.side / 2
                radiusX: root.ringRadius; radiusY: root.ringRadius
                startAngle: -90
                sweepAngle: 360 * ring.progress
            }
        }
    }

    // Blurred and sharp copies cross-fade: a focus pull.
    Item {
        id: icon
        readonly property real dockProgress: root.at(root.settle, 900, 0, 1, root.dock)
        width: root.iconSize; height: root.iconSize
        x: root.iconCentre.x + (root.brandCentre.x - root.iconCentre.x) * dockProgress - width / 2
        y: root.iconCentre.y + (root.brandCentre.y - root.iconCentre.y) * dockProgress - height / 2
        opacity: root.at(230, 400, 0, 1)
        scale: root.clock < root.settle ? root.at(230, 1000, 1.2, 1, root.arrive)
                                        : 1 + (root.brandSize / root.iconSize - 1) * dockProgress
        layer.enabled: true
        layer.effect: MultiEffect {
            shadowEnabled: true
            shadowColor: "black"
            shadowOpacity: root.at(root.settle, 450, 0.42, 0)
            shadowBlur: 1
            blurMax: Math.round(30 * root.stageScale)
            shadowVerticalOffset: 16 * root.stageScale
            autoPaddingEnabled: true
        }
        Image {
            id: iconImage
            anchors.fill: parent
            source: "image://dogsc/appicon"
            sourceSize: Qt.size(Math.max(256, Math.ceil(root.iconSize * Screen.devicePixelRatio)),
                                Math.max(256, Math.ceil(root.iconSize * Screen.devicePixelRatio)))
            fillMode: Image.PreserveAspectFit
            smooth: true
            mipmap: true
            opacity: root.at(440, 500, 0, 1)
        }
        MultiEffect {
            anchors.fill: parent
            source: iconImage
            blurEnabled: true
            blur: 1
            blurMax: Math.round(root.iconSize * 0.05 * 2.5)
            opacity: root.at(640, 420, 1, 0)
        }
    }

    // The stroke's leading point: the one colour on the stage.
    Rectangle {
        id: head
        readonly property real angle: (-90 + 360 * ring.progress) * Math.PI / 180
        readonly property real side: 7 * root.stageScale
        x: root.iconCentre.x + root.ringRadius * Math.cos(angle) - side / 2
        y: root.iconCentre.y + root.ringRadius * Math.sin(angle) - side / 2
        width: side; height: side; radius: side / 2
        color: theme.recording
        opacity: root.clock < 1420 ? root.at(480, 160, 0, 1) : root.at(1420, 360, 1, 0)
        layer.enabled: true
        layer.effect: MultiEffect {
            shadowEnabled: true
            shadowColor: theme.recording
            shadowOpacity: 0.95
            shadowBlur: 1
            blurMax: Math.round(18 * root.stageScale)
            shadowHorizontalOffset: 0
            shadowVerticalOffset: 0
            autoPaddingEnabled: true
        }
    }
    Rectangle {
        readonly property real side: 7 * root.stageScale * 2.2
        x: root.iconCentre.x - side / 2
        y: root.iconCentre.y - root.ringRadius - side / 2
        width: side; height: side; radius: side / 2
        color: "transparent"
        border.color: theme.recording
        border.width: Math.max(1, 1.25 * root.stageScale)
        opacity: root.clock < 1340 ? 0 : root.at(1340, 600, 0.8, 0)
        scale: root.at(1340, 600, 1, 4.2, root.arrive)
    }

    // The wordmark: each letter rises inside its own line box.
    Item {
        id: word
        readonly property real dockProgress: root.at(root.settle + 30, 900, 0, 1, root.dock)
        readonly property real dockScale: 15 / root.wordSize
        readonly property point rest: Qt.point(root.centre.x, root.centre.y + 62 * root.stageScale)
        readonly property point docked: Qt.point(root.brandCentre.x + root.brandSize / 2 + 9 + letters.width * dockScale / 2,
                                                 root.brandCentre.y)
        readonly property color ink: Qt.tint("white", Qt.alpha(theme.ink, root.at(root.settle + 220, 500, 0, 1)))
        width: letters.width
        height: letters.height
        x: rest.x + (docked.x - rest.x) * dockProgress - width / 2
        y: rest.y + (docked.y - rest.y) * dockProgress - height / 2
        scale: 1 + (dockScale - 1) * dockProgress
        clip: true
        Row {
            id: letters
            Repeater {
                model: ["D", "o", "g", "S", "C"]
                Text {
                    required property string modelData
                    required property int index
                    text: modelData
                    font.family: theme.fontFamily
                    font.pixelSize: root.wordSize
                    font.weight: Font.DemiBold
                    color: word.ink
                    transform: Translate {
                        y: root.at(1000 + index * 55, 700, 1, 0, root.arrive) * letters.height
                    }
                }
            }
        }
    }

    Text {
        readonly property bool wide: /[⺀-￿]/.test(text)
        x: root.centre.x - width / 2
        y: root.centre.y + 112 * root.stageScale - height / 2 + root.at(1440, 700, 9 * root.stageScale, 0, root.arrive)
        text: qsTr("丝滑录屏")
        font.family: theme.fontFamily
        font.pixelSize: 17 * root.stageScale
        font.letterSpacing: (wide ? 7 : 0.6) * root.stageScale
        color: Qt.rgba(1, 1, 1, 0.6)
        opacity: root.clock < root.settle ? root.at(1440, 500, 0, 1) : root.at(root.settle, 220, 1, 0)
    }
    Text {
        x: (root.width - width) / 2
        y: root.height - Math.max(40, root.height * 0.06) - height / 2
        text: qsTr("按 Esc 跳过")
        font.family: theme.fontFamily
        font.pixelSize: 12
        font.letterSpacing: 0.4
        color: Qt.rgba(1, 1, 1, 0.4)
        opacity: root.clock < root.settle ? root.at(780, 400, 0, 1) : root.at(root.settle, 200, 1, 0)
    }

    Item {
        anchors.fill: parent
        focus: true
        Accessible.role: Accessible.Animation
        Accessible.name: qsTr("DogSC 启动动画，按 Esc 跳过")
        Keys.onEscapePressed: root.skip()
    }
}
