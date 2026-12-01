import QtQuick
import DogSC

// EditorTransientNotice.swift: ephemeral top-right feedback card with a
// linear countdown bar and manual dismiss button.
Item {
    id: root
    property string title: ""
    property string detail: ""
    property real lifetime: 5.0
    property int revision: 0
    signal dismissed()

    property real remaining: 1.0

    visible: detail.length > 0
    implicitWidth: 352
    implicitHeight: cardColumn.implicitHeight + 28
    width: 352
    height: implicitHeight

    onRevisionChanged: restartCountdown()
    onVisibleChanged: if (visible) restartCountdown(); else { countdownAnim.stop(); dismissTimer.stop() }

    function restartCountdown() {
        countdownAnim.stop()
        dismissTimer.stop()
        remaining = 1.0
        if (!visible) return
        const ms = Math.max(Math.round(lifetime * 1000), 1000)
        if (!theme.reducesMotion) {
            countdownAnim.duration = ms
            countdownAnim.start()
        }
        dismissTimer.interval = ms
        dismissTimer.start()
    }

    NumberAnimation {
        id: countdownAnim
        target: root
        property: "remaining"
        from: 1.0
        to: 0.0
    }
    Timer {
        id: dismissTimer
        repeat: false
        onTriggered: root.dismissed()
    }

    Rectangle {
        anchors.fill: parent
        radius: 16
        color: theme.base
        border.width: 1
        border.color: theme.islandOutline
    }

    Column {
        id: cardColumn
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 14
        spacing: 12

        Row {
            width: parent.width
            spacing: 11

            Rectangle {
                width: 30; height: 30; radius: 15
                color: Qt.alpha(theme.chrome, 0.06)
                AppLineIcon {
                    anchors.centerIn: parent
                    width: 15; height: 15
                    kind: "info"
                    color: Qt.alpha(theme.primaryText, 0.85)
                }
            }

            Column {
                width: parent.width - 30 - 24 - 22
                spacing: 4
                Text {
                    width: parent.width
                    text: root.title
                    font.family: theme.fontFamily
                    font.pointSize: 9.75
                    font.weight: Font.DemiBold
                    color: Qt.alpha(theme.chrome, 0.86)
                    wrapMode: Text.WordWrap
                }
                Text {
                    width: parent.width
                    text: root.detail
                    font.family: theme.fontFamily
                    font.pointSize: 9
                    color: Qt.alpha(theme.chrome, 0.56)
                    wrapMode: Text.WordWrap
                }
            }

            Item {
                width: 24; height: 24
                Rectangle {
                    anchors.fill: parent; radius: 12
                    color: Qt.alpha(theme.chrome, closeArea.containsMouse ? 0.10 : 0)
                }
                AppLineIcon {
                    anchors.centerIn: parent
                    width: 12; height: 12
                    kind: "close"
                    color: theme.secondaryText
                }
                MouseArea {
                    id: closeArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.dismissed()
                }
            }
        }

        Item {
            width: parent.width - 41
            x: 41
            height: 2
            Rectangle {
                anchors.fill: parent
                radius: 1
                color: Qt.alpha(theme.chrome, 0.045)
            }
            Rectangle {
                height: parent.height
                width: parent.width * root.remaining
                radius: 1
                color: Qt.alpha(theme.chrome, 0.28)
            }
        }
    }
}
