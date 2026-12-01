import QtQuick
import DogSC

// EditorOpeningTimeline.swift: interactive staggered schedule bars for opening
// sequence elements. Dragging row 0 or any right edge adjusts total duration;
// dragging rows 1+ adjusts common stagger.
Item {
    id: root
    readonly property var insp: editor.inspector
    readonly property var elements: {
        const all = insp.opening.elements || []
        const out = []
        for (let i = 0; i < all.length; ++i) {
            if (all[i].participating) out.push(all[i])
        }
        return out
    }
    readonly property real totalDur: Math.max(insp.opening.duration || 2.2, 0.4)
    readonly property real stagger: Math.max(insp.opening.stagger || 0.16, 0)
    readonly property real domain: Math.max(totalDur, 1.0)
    readonly property real labelW: 58

    width: parent ? parent.width : 284
    implicitHeight: elements.length > 0 ? (18 + elements.length * 32) : 0
    visible: elements.length > 0

    Column {
        anchors.fill: parent
        spacing: 4

        // Time axis ticks
        Item {
            width: parent.width; height: 14
            readonly property real trackW: Math.max(width - root.labelW - 6, 40)
            Repeater {
                model: Math.floor(root.domain) + 1
                delegate: Text {
                    required property int index
                    x: root.labelW + 6 + (index / root.domain) * parent.trackW - implicitWidth * 0.5
                    text: index + "s"
                    font.family: "Consolas"; font.pointSize: 7.5; color: theme.tertiaryText
                }
            }
        }

        Repeater {
            model: root.elements
            delegate: Item {
                id: rowItem
                required property var modelData
                required property int index
                width: parent.width; height: 28

                readonly property real trackW: Math.max(width - root.labelW - 6, 40)
                readonly property real startT: Math.min(index * root.stagger, Math.max(root.totalDur - 0.15, 0))
                readonly property real endT: root.totalDur
                readonly property real barX: (startT / root.domain) * trackW
                readonly property real barW: Math.max(((endT - startT) / root.domain) * trackW, 18)

                Row {
                    anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; spacing: 4
                    width: root.labelW
                    AppLineIcon { width: 12; height: 12; anchors.verticalCenter: parent.verticalCenter; kind: modelData.icon || "display"; color: theme.secondaryText }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.title || ""
                        font.family: theme.fontFamily; font.pointSize: 8
                        color: theme.secondaryText
                        elide: Text.ElideRight
                        width: root.labelW - 18
                    }
                }

                Rectangle {
                    x: root.labelW + 6; y: 3
                    width: rowItem.trackW; height: 22; radius: 11
                    color: theme.controlWell
                    clip: true

                    Rectangle {
                        x: Math.round(rowItem.barX)
                        y: 2
                        width: Math.round(rowItem.barW)
                        height: 18; radius: 9
                        color: theme.platinumAccent
                        opacity: (openingTrackMa.activeRow === rowItem.index) ? 1.0 : 0.90

                        Text {
                            visible: parent.width > 64
                            anchors.left: parent.left; anchors.leftMargin: 8; anchors.verticalCenter: parent.verticalCenter
                            text: rowItem.startT.toFixed(1) + "–" + rowItem.endT.toFixed(1) + "s"
                            font.family: "Consolas"; font.pointSize: 7.5; font.weight: Font.DemiBold
                            color: theme.onAccent
                        }
                        Rectangle {
                            anchors.right: parent.right; anchors.rightMargin: 6; anchors.verticalCenter: parent.verticalCenter
                            width: 2; height: 8; radius: 1; color: Qt.alpha(theme.onAccent, 0.65)
                        }
                    }
                }
            }
        }
    }

    // Persistent track-level MouseArea outside the Repeater so inspectorChanged()
    // never cancels an in-progress duration/stagger drag.
    MouseArea {
        id: openingTrackMa
        x: root.labelW + 6
        y: 18
        width: Math.max(root.width - x, 40)
        height: Math.max(root.height - y, 0)
        z: 10
        hoverEnabled: true
        preventStealing: true

        property int activeRow: -1
        property int hoveredRow: -1
        property bool hoveredDurationEdge: false
        property real startX: 0
        property real baseDur: 2.2
        property real baseStagger: 0.16
        property bool editsDuration: true

        function barGeometry(rowIdx) {
            const startT = Math.min(rowIdx * root.stagger, Math.max(root.totalDur - 0.15, 0))
            const barX = (startT / root.domain) * width
            const barW = Math.max(((root.totalDur - startT) / root.domain) * width, 18)
            return { x: barX, right: barX + barW }
        }

        cursorShape: {
            if (activeRow >= 0) return editsDuration ? Qt.SizeHorCursor : Qt.ClosedHandCursor
            if (hoveredRow >= 0) return (hoveredRow === 0 || hoveredDurationEdge) ? Qt.SizeHorCursor : Qt.OpenHandCursor
            return Qt.ArrowCursor
        }

        onPressed: mouse => {
            const row = Math.floor(mouse.y / 32)
            if (row < 0 || row >= root.elements.length) {
                mouse.accepted = false
                return
            }
            const bar = barGeometry(row)
            if (mouse.x < bar.x - 4 || mouse.x > bar.right + 4) {
                mouse.accepted = false
                return
            }
            activeRow = row
            startX = mouse.x
            baseDur = root.totalDur
            baseStagger = root.stagger
            editsDuration = (row === 0 || mouse.x >= bar.right - 14)
            insp.beginContinuousEdit("project")
        }
        onPositionChanged: mouse => {
            if (activeRow >= 0) {
                const dt = ((mouse.x - startX) / Math.max(width, 1)) * root.domain
                if (editsDuration) {
                    insp.setOpeningNumber("duration", Math.min(Math.max(baseDur + dt, 0.4), 8.0), true, qsTr("调整开场总时长"))
                } else {
                    const nextStag = Math.max(baseStagger + dt / Math.max(activeRow, 1), 0)
                    insp.setOpeningNumber("stagger", nextStag, true, qsTr("调整开场元素间隔"))
                }
                return
            }
            const row = Math.floor(mouse.y / 32)
            if (row >= 0 && row < root.elements.length) {
                const bar = barGeometry(row)
                if (mouse.x >= bar.x - 4 && mouse.x <= bar.right + 4) {
                    hoveredRow = row
                    hoveredDurationEdge = (mouse.x >= bar.right - 14)
                    return
                }
            }
            hoveredRow = -1
            hoveredDurationEdge = false
        }
        onReleased: {
            if (activeRow >= 0) {
                activeRow = -1
                insp.commitContinuousEdit(qsTr("调整开场时序"))
            }
        }
        onCanceled: {
            if (activeRow >= 0) {
                activeRow = -1
                insp.cancelContinuousEdit()
            }
        }
        onExited: if (activeRow < 0) { hoveredRow = -1; hoveredDurationEdge = false }
    }
}
