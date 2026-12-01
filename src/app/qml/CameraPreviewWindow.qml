import QtQuick
import QtQuick.Window
import DogSC

// The live camera bubble: a circle, a rounded square or the camera's own
// shape, floating at the right edge of the recorder's screen until moved.
// It says when the camera is still connecting and when it went away.
Window {
    id: root
    property Window island
    readonly property var preview: recorder.cameraPreview
    readonly property bool shown: preview.state !== "hidden" && !recorder.cameraStudioOpen
    readonly property string shape: settings.cameraShape
    readonly property real margin: 12
    readonly property real aspect: preview.sourceSize.width > 0 && preview.sourceSize.height > 0
                                   ? preview.sourceSize.width / preview.sourceSize.height : 16 / 9
    readonly property size bubble: shape !== "sourceAspect" ? Qt.size(240, 240)
                                   : aspect >= 1 ? Qt.size(288, Math.round(288 / aspect))
                                                 : Qt.size(Math.round(288 * aspect), 288)
    readonly property real radius: shape === "circle" ? Math.min(bubble.width, bubble.height) / 2
                                   : shape === "roundedSquare" ? 42
                                   : Math.min(28, Math.min(bubble.width, bubble.height) * 0.16)
    property bool positioned: false
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.NoDropShadowWindowHint
           | Qt.WindowDoesNotAcceptFocus
    color: "transparent"
    title: "DogSC Camera"
    width: bubble.width + 2 * margin
    height: bubble.height + 2 * margin
    visible: shown

    onShownChanged: if (shown && !positioned) place()
    // A new shape keeps the bubble's centre where it was.
    onBubbleChanged: {
        if (!positioned) return
        const cx = x + width / 2, cy = y + height / 2
        x = Math.round(cx - (bubble.width + 2 * margin) / 2)
        y = Math.round(cy - (bubble.height + 2 * margin) / 2)
    }
    function place() {
        const anchor = island ? Qt.point(island.x + island.width / 2, island.y + island.height / 2)
                              : recorderWindows.cursorPosition()
        const area = recorderWindows.availableGeometryAt(anchor)
        x = area.x + area.width - width - 24
        y = Math.round(area.y + (area.height - height) / 2)
        positioned = true
    }

    Item {
        id: aperture
        x: root.margin; y: root.margin
        width: root.bubble.width; height: root.bubble.height
        CameraPreviewImage {
            objectName: "cameraPreview.image"
            anchors.fill: parent
            controller: root.preview
            mirrored: recorder.cameraMirrored
            radius: root.radius
        }
        Rectangle {
            id: status
            anchors.fill: parent
            radius: root.radius
            visible: root.preview.state === "connecting" || root.preview.state === "disconnected"
            color: Qt.alpha(theme.base, 0.94)
            Column {
                anchors.centerIn: parent
                width: parent.width - 44
                spacing: 6
                BusyIndicatorDots {
                    visible: root.preview.state === "connecting"
                    anchors.horizontalCenter: parent.horizontalCenter
                    color: theme.ink
                }
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr(root.preview.state === "connecting" ? "正在连接" : "设备已断开")
                    font.family: theme.fontFamily
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    color: theme.ink
                }
                Text {
                    width: parent.width - 16
                    anchors.horizontalCenter: parent.horizontalCenter
                    horizontalAlignment: Text.AlignHCenter
                    text: root.preview.deviceName
                    elide: Text.ElideMiddle
                    font.family: theme.fontFamily
                    font.pixelSize: 11
                    font.weight: Font.Medium
                    color: Qt.alpha(theme.ink, 0.58)
                }
            }
        }
        Rectangle {
            anchors.fill: parent
            anchors.margins: 0.5
            radius: Math.max(0, root.radius - 0.5)
            color: "transparent"
            border.color: Qt.rgba(1, 1, 1, 0.22)
            border.width: 1
        }
    }
    // The bubble moves by dragging it anywhere.
    MouseArea {
        anchors.fill: parent
        onPressed: root.startSystemMove()
    }
}
