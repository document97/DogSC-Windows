import QtQuick

// A small editor window over the user's desktop: it follows the chosen
// appearance, blurs its stage for the low preview mode and bumps on reset.
Rectangle {
    id: root
    property bool dark: true
    property bool sharp: true
    property string qualityNote
    property bool resetPulse: false
    readonly property color chromeColor: Qt.rgba(dark ? .115 : .985, dark ? .115 : .985, dark ? .115 : .985, 1)
    readonly property color panel: dark ? Qt.rgba(.19, .19, .19, 1) : Qt.rgba(.925, .925, .925, 1)
    readonly property color line: dark ? Qt.rgba(.30, .30, .30, 1) : Qt.rgba(.80, .80, .80, 1)
    readonly property color stage: dark ? Qt.rgba(.05, .05, .05, 1) : Qt.rgba(.88, .88, .88, 1)
    height: 238
    radius: 18
    clip: true
    color: "transparent"
    Accessible.ignored: true
    onResetPulseChanged: if (resetPulse && !theme.reducesMotion) pulse.restart()

    SettingsDesk { anchors.fill: parent }
    Rectangle { anchors.fill: parent; color: Qt.rgba(0, 0, 0, root.dark ? 0.18 : 0.04) }
    // The Windows taskbar along the bottom of the desk.
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 15
        color: root.dark ? Qt.rgba(.1, .1, .12, .82) : Qt.rgba(.95, .95, .97, .82)
        Row {
            anchors.centerIn: parent
            spacing: 4
            Repeater {
                model: 5
                Rectangle {
                    required property int index
                    width: 8; height: 8; radius: 2
                    color: index === 0 ? Qt.rgba(.25, .55, .95, 1) : Qt.alpha(root.dark ? "white" : "black", 0.35)
                }
            }
        }
    }
    Rectangle {
        id: window
        x: 40
        y: 22
        width: root.width - 80
        height: root.height - 22 - 26
        radius: 10
        color: root.chromeColor
        border.width: 0.5
        border.color: Qt.rgba(1, 1, 1, root.dark ? 0.10 : 0.5)
        Behavior on color { ColorAnimation { duration: 300 } }
        SequentialAnimation on scale {
            id: pulse
            running: false
            NumberAnimation { to: 0.94; duration: 140; easing.type: Easing.InOutCubic }
            NumberAnimation { to: 1; duration: 500; easing.type: Easing.OutBack }
        }
        // Title bar with the caption buttons on the right.
        Item {
            id: titleBar
            width: parent.width
            height: 22
            Rectangle { anchors.centerIn: parent; width: 54; height: 5; radius: 2.5; color: root.line }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 9
                anchors.verticalCenter: parent.verticalCenter
                spacing: 7
                Rectangle { width: 6; height: 1.2; color: root.line; anchors.verticalCenter: parent.verticalCenter }
                Rectangle { width: 6; height: 6; color: "transparent"; border.width: 1.2; border.color: root.line }
                Text { text: "×"; font.pointSize: 6.75; color: root.line; anchors.verticalCenter: parent.verticalCenter }
            }
        }
        Row {
            x: 6
            y: titleBar.height
            spacing: 6
            Rectangle {
                id: stageArea
                width: window.width - 12 - 6 - 88
                height: window.height - titleBar.height - 38
                radius: 5
                color: root.stage
                clip: true
                SettingsDesk {
                    x: 16; y: 10
                    width: parent.width - 32
                    height: parent.height - 20
                    coarse: !root.sharp
                }
                Rectangle {
                    x: 6
                    y: parent.height - height - 6
                    height: 15
                    width: note.implicitWidth + 12
                    radius: height / 2
                    color: Qt.rgba(0, 0, 0, 0.55)
                    Text {
                        id: note
                        anchors.centerIn: parent
                        text: root.qualityNote
                        font.pointSize: 6.75
                        font.weight: Font.DemiBold
                        color: "white"
                    }
                }
            }
            Rectangle {
                width: 88
                height: stageArea.height
                radius: 5
                color: Qt.alpha(root.panel, 0.45)
                Column {
                    x: 7; y: 7
                    spacing: 7
                    Rectangle { width: 40; height: 4; radius: 2; color: root.line }
                    Rectangle { width: 74; height: 18; radius: 3; color: root.panel }
                    Rectangle { width: 52; height: 4; radius: 2; color: Qt.alpha(root.line, 0.7) }
                    Item {
                        width: 74; height: 8
                        Rectangle { width: 74; height: 3; radius: 1.5; color: root.panel; anchors.verticalCenter: parent.verticalCenter }
                        Rectangle { width: 34; height: 3; radius: 1.5; color: theme.mint; anchors.verticalCenter: parent.verticalCenter }
                        Rectangle { x: 30; width: 8; height: 8; radius: 4; color: "white" }
                    }
                    Rectangle { width: 34; height: 4; radius: 2; color: Qt.alpha(root.line, 0.7) }
                    Row {
                        spacing: 4
                        Rectangle { width: 35; height: 16; radius: 3; color: root.panel }
                        Rectangle { width: 35; height: 16; radius: 3; color: root.panel }
                    }
                }
            }
        }
        Rectangle {
            x: 6
            width: window.width - 12
            y: window.height - 32
            height: 26
            radius: 4
            color: Qt.alpha(root.panel, 0.6)
            clip: true
            Row {
                x: 4; y: 4
                spacing: 3
                Rectangle { width: 120; height: 18; radius: 3; color: Qt.rgba(.36, .55, .95, .85) }
                Rectangle { width: 70; height: 18; radius: 3; color: Qt.rgba(.30, .78, .55, .85) }
                Rectangle { width: 96; height: 18; radius: 3; color: Qt.rgba(.98, .66, .30, .85) }
            }
            Rectangle { x: 150; width: 1.5; height: parent.height; color: root.dark ? Qt.rgba(.95, .95, .95, 1) : Qt.rgba(.15, .15, .15, 1) }
        }
    }
}
