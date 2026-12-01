import QtQuick
import QtQuick.Shapes
import QtQuick.Window

// While an area is recorded, the rest of its display stays dimmed and the
// region keeps a dashed frame. Clicks pass through to the desktop.
Window {
    id: root
    property Window island
    readonly property var overlay: recorder.selector.recordingOverlay
    readonly property bool active: overlay.source === "area"
    onVisibleChanged: if (visible && island) Qt.callLater(function() { if (island.visible) island.raise() })
    readonly property var targetScreen: {
        if (!active) return null
        const name = recorder.selector.screenNameFor(overlay.displayId)
        for (const s of Qt.application.screens) if (s.name === name) return s
        return null
    }
    readonly property rect region: active ? Qt.rect(Math.round(overlay.x * width), Math.round(overlay.y * height),
                                                    Math.round(overlay.width * width), Math.round(overlay.height * height))
                                          : Qt.rect(0, 0, 0, 0)
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.NoDropShadowWindowHint
           | Qt.WindowTransparentForInput | Qt.WindowDoesNotAcceptFocus
    color: "transparent"
    visible: active && targetScreen !== null
    screen: targetScreen
    x: targetScreen ? targetScreen.virtualX : 0
    y: targetScreen ? targetScreen.virtualY : 0
    width: targetScreen ? targetScreen.width : 1
    height: targetScreen ? targetScreen.height : 1

    Shape {
        anchors.fill: parent
        ShapePath {
            fillRule: ShapePath.OddEvenFill
            strokeWidth: -1
            fillColor: Qt.rgba(0, 0, 0, 0.42)
            PathRectangle { x: 0; y: 0; width: root.width; height: root.height }
            PathRectangle { x: root.region.x; y: root.region.y; width: root.region.width; height: root.region.height }
        }
    }
    Rectangle {
        x: root.region.x; y: root.region.y; width: root.region.width; height: root.region.height
        color: "transparent"
        border.color: Qt.rgba(1, 1, 1, 0.96)
        border.width: 3
    }
    Shape {
        x: root.region.x; y: root.region.y; width: root.region.width; height: root.region.height
        ShapePath {
            strokeColor: Qt.rgba(1, 1, 1, 0.82)
            strokeWidth: 1
            strokeStyle: ShapePath.DashLine
            dashPattern: [7, 7]
            fillColor: "transparent"
            PathRectangle { x: 1.5; y: 1.5; width: root.region.width - 3; height: root.region.height - 3 }
        }
    }
}
