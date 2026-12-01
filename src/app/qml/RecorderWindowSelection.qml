import QtQuick
import QtQuick.Shapes
import QtQuick.Window
import DogSC

// One dimming panel per screen while a window is chosen. The window under the
// pointer is a hole in the dimmer with a white frame; a click locks it and the
// card on the screen that shows most of it starts the take. While recording,
// the same frame stays as a click-through guide.
Instantiator {
    id: root
    property Window island
    readonly property var selector: recorder.selector.windowSelector
    readonly property bool shown: selector.active || (selector.recordingHighlight && selector.hasTarget)
    Connections {
        target: root.selector
        function onChanged() {
            if (root.selector.recordingHighlight && root.island && root.island.visible)
                Qt.callLater(function() { if (root.island.visible) root.island.raise() })
        }
    }
    model: Qt.application.screens

    delegate: Window {
        id: panel
        required property var modelData
        readonly property rect bounds: Qt.rect(0, 0, width, height)
        readonly property rect localTarget: Qt.rect(root.selector.target.x - x, root.selector.target.y - y,
                                                    root.selector.target.width, root.selector.target.height)
        readonly property bool carriesCard: root.selector.controlsVisible
                                            && root.selector.carriesControls(Qt.rect(x, y, width, height))
        screen: modelData
        x: modelData.virtualX
        y: modelData.virtualY
        width: modelData.width
        height: modelData.height
        flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.NoDropShadowWindowHint
               | (root.selector.recordingHighlight ? Qt.WindowTransparentForInput : 0)
        color: "transparent"
        visible: root.shown
        onVisibleChanged: {
            if (!visible || !root.selector.active) return
            const p = recorderWindows.cursorPosition()
            if (p.x >= x && p.x < x + width && p.y >= y && p.y < y + height) requestActivate()
        }

        Shape {
            anchors.fill: parent
            ShapePath {
                fillRule: ShapePath.OddEvenFill
                strokeWidth: -1
                fillColor: Qt.rgba(0, 0, 0, root.selector.recordingHighlight ? 0.58 : 0.42)
                Behavior on fillColor { enabled: !theme.reducesMotion; ColorAnimation { duration: 180 } }
                PathRectangle { x: 0; y: 0; width: panel.width; height: panel.height }
                PathRectangle {
                    x: root.selector.hasTarget ? panel.localTarget.x - 1 : 0
                    y: root.selector.hasTarget ? panel.localTarget.y - 1 : 0
                    width: root.selector.hasTarget ? panel.localTarget.width + 2 : 0
                    height: root.selector.hasTarget ? panel.localTarget.height + 2 : 0
                    radius: 9
                }
            }
        }
        Rectangle {
            id: outline
            visible: root.selector.hasTarget
            x: panel.localTarget.x + 1.5
            y: panel.localTarget.y + 1.5
            width: Math.max(0, panel.localTarget.width - 3)
            height: Math.max(0, panel.localTarget.height - 3)
            radius: 9
            color: "transparent"
            border.color: Qt.rgba(1, 1, 1, 0.95)
            border.width: root.selector.locked || root.selector.recordingHighlight ? 3 : 2
            // The frame glides from one window to the next.
            Behavior on x { enabled: !theme.reducesMotion && !root.selector.recordingHighlight; NumberAnimation { duration: 260; easing.type: Easing.OutQuint } }
            Behavior on y { enabled: !theme.reducesMotion && !root.selector.recordingHighlight; NumberAnimation { duration: 260; easing.type: Easing.OutQuint } }
            Behavior on width { enabled: !theme.reducesMotion && !root.selector.recordingHighlight; NumberAnimation { duration: 260; easing.type: Easing.OutQuint } }
            Behavior on height { enabled: !theme.reducesMotion && !root.selector.recordingHighlight; NumberAnimation { duration: 260; easing.type: Easing.OutQuint } }
        }
        // Locking rings once around the frame.
        Rectangle {
            id: ring
            x: outline.x; y: outline.y; width: outline.width; height: outline.height
            radius: 9
            color: "transparent"
            border.color: "white"
            opacity: 0
            Connections {
                target: root.selector
                function onLockedChanged() {
                    if (root.selector.locked && !theme.reducesMotion && !root.selector.recordingHighlight) lockRing.restart()
                }
            }
            ParallelAnimation {
                id: lockRing
                NumberAnimation { target: ring; property: "border.width"; from: 3; to: 16; duration: 500; easing.type: Easing.OutExpo }
                NumberAnimation { target: ring; property: "opacity"; from: 0.55; to: 0; duration: 500; easing.type: Easing.OutExpo }
            }
        }

        MouseArea {
            anchors.fill: parent
            enabled: root.selector.active
            onClicked: mouse => root.selector.click(Qt.point(panel.x + mouse.x, panel.y + mouse.y))
        }

        RecorderSurface {
            id: card
            readonly property rect frame: selectionGeometry.windowCardFrame(panel.localTarget, panel.bounds)
            visible: opacity > 0
            opacity: panel.carriesCard ? 1 : 0
            Behavior on opacity { enabled: !theme.reducesMotion; NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
            x: frame.x; y: frame.y; width: frame.width; height: frame.height
            radius: 30
            Image {
                x: 16; y: 15; width: 30; height: 30
                sourceSize: Qt.size(60, 60)
                source: root.selector.appIdentifier ? "image://appicon/" + encodeURIComponent(root.selector.appIdentifier) : ""
            }
            Column {
                x: 56; y: 13; width: 150
                spacing: 1
                Text {
                    width: parent.width
                    text: root.selector.appName
                    elide: Text.ElideRight
                    font.family: theme.fontFamily
                    font.pointSize: 9.75
                    font.weight: Font.DemiBold
                    color: theme.ink
                }
                Text {
                    width: parent.width
                    text: root.selector.detail
                    elide: Text.ElideRight
                    font.family: theme.fontFamily
                    font.pointSize: 8.25
                    color: Qt.alpha(theme.ink, 0.56)
                }
            }
            RecorderPillButton {
                x: 214; y: 8; width: 62; height: 44
                text: "取消"
                onClicked: root.selector.cancel()
            }
            Rectangle {
                id: start
                x: card.width - 152; y: 8; width: 144; height: 44
                radius: 22
                color: root.selector.locked ? Qt.rgba(1, 0.27, 0.23, 1) : Qt.alpha(theme.chrome, startArea.containsMouse ? 0.14 : 0.1)
                Text {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    textFormat: Text.StyledText
                    elide: Text.ElideRight
                    text: root.selector.locked
                          ? "● " + qsTr("开始录制（窗口选择）") + " <font size='1' color='#9effffff'>Ctrl+R</font>"
                          : qsTr("单击窗口以锁定")
                    font.family: theme.fontFamily
                    font.pointSize: 9
                    font.weight: Font.DemiBold
                    color: root.selector.locked ? "white" : Qt.alpha(theme.ink, 0.56)
                }
                MouseArea {
                    id: startArea
                    anchors.fill: parent
                    hoverEnabled: true
                    enabled: root.selector.locked
                    onClicked: root.selector.startSelected()
                }
            }
        }

        Shortcut { enabled: root.selector.active; sequences: [StandardKey.Cancel]; onActivated: root.selector.cancel() }
        Shortcut { enabled: root.selector.active; sequence: "Ctrl+R"; onActivated: root.selector.startSelected() }
    }
}
