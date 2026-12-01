import QtQuick
import QtQuick.Shapes
import QtQuick.Window
import DogSC

// Choosing a display is framing it: a viewfinder closes in from beyond the
// screen's edges, and a small island at the foot names the display and starts
// the take. Clicking anywhere on a display also chooses it.
Instantiator {
    id: root
    readonly property var selector: recorder.selector
    readonly property bool active: selector.source === "display"
    model: active ? selector.displays : []

    delegate: Window {
        id: panel
        required property var modelData
        readonly property bool selected: root.selector.selectedDisplayId === modelData.id
        property bool arrived: false
        property real inset: arrived ? (selected ? 20 : 34) : -80
        property real arm: selected ? 54 : 38
        // The QML screen whose name matches the display, or null while it is gone.
        readonly property var target: {
            const name = root.selector.screenNameFor(modelData.id)
            for (const s of Qt.application.screens) if (s.name === name) return s
            return null
        }
        screen: target
        x: target ? target.virtualX : 0
        y: target ? target.virtualY : 0
        width: target ? target.width : 0
        height: target ? target.height : 0
        flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.NoDropShadowWindowHint
        color: "transparent"
        visible: target !== null
        Component.onCompleted: {
            const p = recorderWindows.cursorPosition()
            if (p.x >= x && p.x < x + width && p.y >= y && p.y < y + height) requestActivate()
            arrived = true
        }

        Behavior on inset { enabled: !theme.reducesMotion; NumberAnimation { duration: 420; easing.type: Easing.OutBack; easing.overshoot: 0.8 } }
        Behavior on arm { enabled: !theme.reducesMotion; NumberAnimation { duration: 320; easing.type: Easing.OutCubic } }

        Rectangle {
            anchors.fill: parent
            color: Qt.rgba(0, 0, 0, panel.arrived ? (panel.selected ? 0.08 : 0.26) : 0)
            Behavior on color { enabled: !theme.reducesMotion; ColorAnimation { duration: 320 } }
        }
        MouseArea {
            anchors.fill: parent
            onClicked: if (!panel.selected) root.selector.chooseDisplay(panel.modelData.id)
        }
        Shape {
            id: viewfinder
            anchors.fill: parent
            preferredRendererType: Shape.CurveRenderer
            readonly property real r: 16
            readonly property real x0: panel.inset
            readonly property real y0: panel.inset
            readonly property real x1: width - panel.inset
            readonly property real y1: height - panel.inset
            ShapePath {
                strokeColor: Qt.rgba(1, 1, 1, panel.selected ? 1 : 0.62)
                strokeWidth: panel.selected ? 3 : 2
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                joinStyle: ShapePath.RoundJoin
                startX: viewfinder.x0; startY: viewfinder.y0 + panel.arm
                PathLine { x: viewfinder.x0; y: viewfinder.y0 + viewfinder.r }
                PathArc { x: viewfinder.x0 + viewfinder.r; y: viewfinder.y0; radiusX: viewfinder.r; radiusY: viewfinder.r }
                PathLine { x: viewfinder.x0 + panel.arm; y: viewfinder.y0 }
                PathMove { x: viewfinder.x1; y: viewfinder.y0 + panel.arm }
                PathLine { x: viewfinder.x1; y: viewfinder.y0 + viewfinder.r }
                PathArc { x: viewfinder.x1 - viewfinder.r; y: viewfinder.y0; radiusX: viewfinder.r; radiusY: viewfinder.r; direction: PathArc.Counterclockwise }
                PathLine { x: viewfinder.x1 - panel.arm; y: viewfinder.y0 }
                PathMove { x: viewfinder.x1; y: viewfinder.y1 - panel.arm }
                PathLine { x: viewfinder.x1; y: viewfinder.y1 - viewfinder.r }
                PathArc { x: viewfinder.x1 - viewfinder.r; y: viewfinder.y1; radiusX: viewfinder.r; radiusY: viewfinder.r }
                PathLine { x: viewfinder.x1 - panel.arm; y: viewfinder.y1 }
                PathMove { x: viewfinder.x0; y: viewfinder.y1 - panel.arm }
                PathLine { x: viewfinder.x0; y: viewfinder.y1 - viewfinder.r }
                PathArc { x: viewfinder.x0 + viewfinder.r; y: viewfinder.y1; radiusX: viewfinder.r; radiusY: viewfinder.r; direction: PathArc.Counterclockwise }
                PathLine { x: viewfinder.x0 + panel.arm; y: viewfinder.y1 }
            }
        }

        RecorderSurface {
            id: island
            objectName: "displaySelection.island"
            width: row.implicitWidth + 16
            height: row.implicitHeight + 16
            x: (panel.width - width) / 2
            y: panel.height - 132 - height + (panel.arrived || theme.reducesMotion ? 0 : 36)
            opacity: panel.arrived ? 1 : 0
            scale: panel.arrived || theme.reducesMotion ? 1 : 0.94
            radius: 30
            Behavior on y { enabled: !theme.reducesMotion; NumberAnimation { duration: 420; easing.type: Easing.OutBack; easing.overshoot: 0.8 } }
            Behavior on opacity { enabled: !theme.reducesMotion; NumberAnimation { duration: 260 } }
            Behavior on scale { enabled: !theme.reducesMotion; NumberAnimation { duration: 420; easing.type: Easing.OutBack; easing.overshoot: 0.8 } }
            Row {
                id: row
                anchors.centerIn: parent
                spacing: 6
                Column {
                    anchors.verticalCenter: parent.verticalCenter
                    leftPadding: 24
                    rightPadding: 18
                    spacing: 2
                    Text {
                        // The size has its own line below.
                        text: panel.modelData.name.replace(/ · \d+ × \d+$/, "")
                        font.family: theme.fontFamily
                        font.pointSize: 10.5
                        font.weight: Font.DemiBold
                        color: theme.ink
                    }
                    Text {
                        text: panel.modelData.width + " × " + panel.modelData.height
                              + (panel.modelData.refreshRate ? " · " + panel.modelData.refreshRate + " Hz" : "")
                        font.family: theme.fontFamily
                        font.pointSize: 8.25
                        font.weight: Font.Medium
                        font.features: { "tnum": 1 }
                        color: theme.muted
                    }
                }
                RecorderPillButton {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "取消"
                    hint: "esc"
                    onClicked: root.selector.cancel()
                }
                // Both labels take part in sizing, so choosing never pushes
                // the island wider while the pill is releasing.
                Item {
                    anchors.verticalCenter: parent.verticalCenter
                    implicitWidth: Math.max(choose.implicitWidth, start.implicitWidth)
                    implicitHeight: 44
                    RecorderPillButton {
                        id: choose
                        objectName: "displaySelection.choose"
                        anchors.fill: parent
                        kind: "primary"
                        text: "选择此显示器"
                        visible: opacity > 0
                        opacity: panel.selected ? 0 : 1
                        Behavior on opacity { enabled: !theme.reducesMotion; NumberAnimation { duration: 160 } }
                        onClicked: root.selector.chooseDisplay(panel.modelData.id)
                    }
                    RecorderPillButton {
                        id: start
                        objectName: "displaySelection.start"
                        anchors.fill: parent
                        kind: "record"
                        text: "开始录制"
                        hint: "Ctrl+R"
                        visible: opacity > 0
                        opacity: panel.selected ? 1 : 0
                        Behavior on opacity { enabled: !theme.reducesMotion; NumberAnimation { duration: 160 } }
                        onClicked: root.selector.startSelectedDisplay()
                    }
                }
            }
        }

        Shortcut { sequences: [StandardKey.Cancel]; onActivated: root.selector.cancel() }
        Shortcut { sequence: "Ctrl+R"; onActivated: root.selector.startSelectedDisplay() }
    }
}
