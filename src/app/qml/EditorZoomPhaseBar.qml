import QtQuick
import DogSC

// Ports DogSCApp/EditorZoomPhaseBar.swift: continuous capsule showing enter,
// hold, and exit phases of the selected Zoom clip with fine seams and icons.
Item {
    id: root
    objectName: "editor.inspector.zoom-phases"
    width: parent ? parent.width : 284
    height: 28

    property real duration: 2.0
    property real enterDuration: 0.7
    property real exitDuration: 0.7

    readonly property real total: Math.max(duration + exitDuration, 0.001)
    readonly property real enterFrac: Math.min(Math.max(enterDuration / total, 0), 1)
    readonly property real holdFrac: Math.max((duration - enterDuration) / total, 0)
    readonly property real enterW: width * enterFrac
    readonly property real holdW: width * holdFrac
    readonly property real exitW: Math.max(width - enterW - holdW, 0)

    onWidthChanged: phaseCanvas.requestPaint()
    onDurationChanged: phaseCanvas.requestPaint()
    onEnterDurationChanged: phaseCanvas.requestPaint()
    onExitDurationChanged: phaseCanvas.requestPaint()

    Canvas {
        id: phaseCanvas
        anchors.fill: parent
        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            if (width <= 2 || height <= 2) return
            const r = height * 0.5
            const grad = ctx.createLinearGradient(0, 0, width, 0)
            const s1 = Math.min(Math.max(root.enterFrac, 0), 1)
            const s2 = Math.min(Math.max(root.enterFrac + root.holdFrac, s1), 1)
            const soft = Qt.alpha(theme.trackZoomFill, 0.28)
            const full = Qt.alpha(theme.trackZoomFill, 0.90)
            grad.addColorStop(0.0, soft)
            grad.addColorStop(s1, full)
            grad.addColorStop(s2, full)
            grad.addColorStop(1.0, soft)

            ctx.beginPath()
            ctx.moveTo(r, 0.5)
            ctx.lineTo(width - r, 0.5)
            ctx.arcTo(width - 0.5, 0.5, width - 0.5, height - 0.5, r - 0.5)
            ctx.arcTo(width - 0.5, height - 0.5, width - r, height - 0.5, r - 0.5)
            ctx.lineTo(r, height - 0.5)
            ctx.arcTo(0.5, height - 0.5, 0.5, 0.5, r - 0.5)
            ctx.arcTo(0.5, 0.5, r, 0.5, r - 0.5)
            ctx.closePath()
            ctx.fillStyle = grad
            ctx.fill()
            ctx.strokeStyle = Qt.alpha(theme.trackZoomInk, 0.16)
            ctx.lineWidth = 0.75
            ctx.stroke()
        }
    }

    Row {
        anchors.fill: parent
        spacing: 0

        // Enter
        Item {
            width: Math.max(root.enterW - 1, 0); height: parent.height; clip: true
            Row {
                anchors.centerIn: parent; spacing: 4; opacity: parent.width > 54 ? 1 : 0
                AppLineIcon { anchors.verticalCenter: parent.verticalCenter; width: 10; height: 10; kind: "arrowDownRight"; color: theme.trackZoomInk }
                Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("进入"); font.family: theme.fontFamily; font.pointSize: 8.25; font.weight: Font.DemiBold; color: theme.trackZoomInk }
            }
        }
        Rectangle { width: 1; height: 14; anchors.verticalCenter: parent.verticalCenter; color: Qt.alpha(theme.trackZoomInk, (root.enterW > 0 && root.holdW > 0) ? 0.25 : 0) }
        // Hold
        Item {
            width: Math.max(root.holdW - 1, 0); height: parent.height; clip: true
            Row {
                anchors.centerIn: parent; spacing: 4; opacity: parent.width > 54 ? 1 : 0
                AppLineIcon { anchors.verticalCenter: parent.verticalCenter; width: 10; height: 10; kind: "target"; color: theme.trackZoomInk }
                Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("保持"); font.family: theme.fontFamily; font.pointSize: 8.25; font.weight: Font.DemiBold; color: theme.trackZoomInk }
            }
        }
        Rectangle { width: 1; height: 14; anchors.verticalCenter: parent.verticalCenter; color: Qt.alpha(theme.trackZoomInk, (root.exitW > 0 && root.holdW > 0) ? 0.25 : 0) }
        // Exit
        Item {
            width: Math.max(root.exitW - 1, 0); height: parent.height; clip: true
            Row {
                anchors.centerIn: parent; spacing: 4; opacity: parent.width > 54 ? 1 : 0
                AppLineIcon { anchors.verticalCenter: parent.verticalCenter; width: 10; height: 10; kind: "arrowUpLeft"; color: theme.trackZoomInk }
                Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("退出"); font.family: theme.fontFamily; font.pointSize: 8.25; font.weight: Font.DemiBold; color: theme.trackZoomInk }
            }
        }
    }
}
