import QtQuick
import DogSC

// Ports DogSCApp/FirstUseTour.swift & FirstUseTourHighlight.swift:
// Even-odd dimmed spotlight cutout + floating studio tour callout card.
Item {
    id: root
    objectName: "editor.first-use-tour"
    anchors.fill: parent
    z: 200

    required property var tour
    property var targetItems: ({})
    readonly property var step: tour ? tour.currentStep : ({})
    readonly property bool shown: !!(tour && tour.active && targetItem && targetItem.visible && targetItem.width > 0 && targetItem.height > 0)
    visible: shown

    readonly property var targetItem: {
        const key = step.target || ""
        return targetItems && key ? targetItems[key] : null
    }

    readonly property rect targetRect: {
        if (!targetItem) return Qt.rect(0, 0, 0, 0)
        const p = targetItem.mapToItem(root, 0, 0)
        return Qt.rect(p.x, p.y, targetItem.width, targetItem.height)
    }

    readonly property var cardRect: {
        if (!tour || !shown) return { x: 20, y: 20, width: 320, height: 176 }
        return tour.computeCardFrame(
            targetRect.x, targetRect.y, targetRect.width, targetRect.height,
            320, Math.max(cardBox.implicitHeight, 168), root.width, root.height
        )
    }

    onTargetRectChanged: shadeCanvas.requestPaint()
    onWidthChanged: shadeCanvas.requestPaint()
    onHeightChanged: shadeCanvas.requestPaint()
    onVisibleChanged: if (visible) shadeCanvas.requestPaint()

    // Passive spotlight dimmer with rounded cutout (does not block target clicks)
    Canvas {
        id: shadeCanvas
        anchors.fill: parent
        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            if (!root.shown) return
            const r = root.targetRect
            const pad = 4
            const x = r.x - pad, y = r.y - pad
            const w = r.width + pad * 2, h = r.height + pad * 2
            const rad = Math.min(12, Math.min(w, h) * 0.25)

            const traceRounded = () => {
                ctx.moveTo(x + rad, y)
                ctx.lineTo(x + w - rad, y)
                ctx.quadraticCurveTo(x + w, y, x + w, y + rad)
                ctx.lineTo(x + w, y + h - rad)
                ctx.quadraticCurveTo(x + w, y + h, x + w - rad, y + h)
                ctx.lineTo(x + rad, y + h)
                ctx.quadraticCurveTo(x, y + h, x, y + h - rad)
                ctx.lineTo(x, y + rad)
                ctx.quadraticCurveTo(x, y, x + rad, y)
                ctx.closePath()
            }

            ctx.save()
            ctx.fillStyle = "rgba(10, 10, 10, 0.48)"
            ctx.fillRect(0, 0, width, height)
            ctx.globalCompositeOperation = "destination-out"
            ctx.beginPath()
            traceRounded()
            ctx.fill()
            ctx.restore()

            ctx.save()
            ctx.beginPath()
            traceRounded()
            ctx.strokeStyle = "rgba(255, 255, 255, 0.86)"
            ctx.lineWidth = 1.5
            ctx.stroke()
            ctx.restore()
        }
    }

    // Studio callout card (FirstUseTourCard)
    Rectangle {
        id: cardBox
        width: 320
        implicitHeight: cardCol.implicitHeight + 36
        height: implicitHeight
        x: root.cardRect.x
        y: root.cardRect.y
        radius: 16
        color: theme.panelSurface
        border.width: 1
        border.color: Qt.alpha(theme.chrome, 0.16)

        Behavior on x { NumberAnimation { duration: 240; easing.type: Easing.OutCubic } }
        Behavior on y { NumberAnimation { duration: 240; easing.type: Easing.OutCubic } }

        Column {
            id: cardCol
            anchors.left: parent.left; anchors.right: parent.right
            anchors.top: parent.top; anchors.margins: 18
            spacing: 0

            Row {
                spacing: 11
                Rectangle {
                    width: 30; height: 30; radius: 9
                    color: Qt.alpha(theme.chrome, 0.12)
                    AppLineIcon {
                        anchors.centerIn: parent; width: 15; height: 15
                        kind: root.step.symbol || "sliders"
                        color: theme.primaryText
                    }
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.step.title || ""
                    font.family: theme.fontFamily
                    font.pointSize: 10.5
                    font.weight: Font.DemiBold
                    color: theme.primaryText
                }
            }

            Text {
                width: parent.width
                topPadding: 12
                text: root.step.detail || ""
                font.family: theme.fontFamily
                font.pointSize: 9
                color: theme.secondaryText
                wrapMode: Text.WordWrap
                lineHeight: 1.35
            }

            Item {
                width: parent.width
                height: 48

                // Step progress capsules
                Row {
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 12
                    spacing: 5
                    Repeater {
                        model: root.tour ? root.tour.stepCount : 0
                        delegate: Rectangle {
                            required property int index
                            readonly property bool cur: root.tour && index === root.tour.stepIndex
                            width: cur ? 16 : 5
                            height: 5
                            radius: 2.5
                            color: Qt.alpha(theme.chrome, cur ? 0.92 : 0.24)
                            Behavior on width { NumberAnimation { duration: 180 } }
                        }
                    }
                }

                Row {
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    spacing: 6

                    Rectangle {
                        height: 30; width: skipTxt.implicitWidth + 14; radius: 9
                        color: Qt.alpha(theme.chrome, skipMa.pressed ? 0.16 : skipMa.containsMouse ? 0.10 : 0)
                        Text { id: skipTxt; anchors.centerIn: parent; text: qsTr("跳过引导"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
                        MouseArea { id: skipMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: root.tour.skip() }
                    }

                    Rectangle {
                        visible: root.tour && root.tour.stepIndex > 0
                        width: 28; height: 30; radius: 9
                        color: Qt.alpha(theme.chrome, prevMa.pressed ? 0.16 : prevMa.containsMouse ? 0.10 : 0.05)
                        AppLineIcon { anchors.centerIn: parent; width: 11; height: 11; kind: "chevronLeft"; color: theme.primaryText }
                        MouseArea { id: prevMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: root.tour.previous() }
                    }

                    Rectangle {
                        height: 30; width: nextRow.implicitWidth + 22; radius: 9
                        color: nextMa.pressed ? Qt.alpha(theme.platinumAccent, 0.82) : theme.platinumAccent
                        Row {
                            id: nextRow
                            anchors.centerIn: parent; spacing: 5
                            Text {
                                text: root.step.isLast ? qsTr("知道了") : qsTr("下一步")
                                font.family: theme.fontFamily; font.pointSize: 8.75; font.weight: Font.Medium
                                color: theme.onAccent
                            }
                            AppLineIcon {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 11; height: 11
                                kind: root.step.isLast ? "check" : "chevron"
                                color: theme.onAccent
                            }
                        }
                        MouseArea { id: nextMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: root.tour.next() }
                    }
                }
            }
        }
    }
}
