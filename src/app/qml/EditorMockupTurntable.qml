import QtQuick
import DogSC

// Ports DogSCApp/EditorMockupTurntable.swift: revolving 3D-feel ring carousel
// of screen mockup styles with drag-to-spin momentum, side-card click, arrows,
// animated style title, and capsule page dots.
Column {
    id: root
    objectName: "editor.inspector.mockup-turntable"
    width: parent ? parent.width : 284
    spacing: 10

    property string selectedStyle: "none"
    signal styleSelected(string styleId)

    readonly property var styles: [
        { id: "none", name: qsTr("无边框"), kind: "none" },
        { id: "windowLight", name: qsTr("macOS 窗口·浅色"), kind: "windowLight" },
        { id: "windowDark", name: qsTr("macOS 窗口·深色"), kind: "windowDark" },
        { id: "browserLight", name: qsTr("浏览器·浅色"), kind: "browserLight" },
        { id: "browserDark", name: qsTr("浏览器·深色"), kind: "browserDark" },
        { id: "devicePhonePortrait", name: qsTr("手机·竖屏"), kind: "phoneP" },
        { id: "devicePhoneLandscape", name: qsTr("手机·横屏"), kind: "phoneL" },
        { id: "deviceTabletPortrait", name: qsTr("平板·竖屏"), kind: "tabletP" },
        { id: "deviceTabletLandscape", name: qsTr("平板·横屏"), kind: "tabletL" }
    ]

    readonly property int selectedIndex: {
        for (let i = 0; i < styles.length; ++i)
            if (styles[i].id === selectedStyle) return i
        return 0
    }

    property real rotationPos: 0
    property bool dragging: false

    Component.onCompleted: rotationPos = selectedIndex
    onSelectedIndexChanged: {
        if (!dragging) {
            const delta = wrapped(selectedIndex - rotationPos)
            if (Math.abs(delta) > 0.01) rotationPos = rotationPos + delta
        }
    }

    Behavior on rotationPos {
        enabled: !root.dragging
        NumberAnimation { duration: 280; easing.type: Easing.OutCubic }
    }

    function wrapped(v) {
        const n = styles.length
        return v - n * Math.round(v / n)
    }

    function settleAt(target) {
        const n = styles.length
        const rounded = Math.round(target)
        rotationPos = rounded
        const idx = ((rounded % n) + n) % n
        if (idx !== selectedIndex) styleSelected(styles[idx].id)
    }

    // Revolving stage
    Item {
        id: ringStage
        width: parent.width
        height: 112
        clip: true

        MouseArea {
            anchors.fill: parent
            property real startX: 0
            property real startRot: 0
            property real lastDx: 0
            onPressed: mouse => {
                startX = mouse.x
                startRot = root.rotationPos
                lastDx = 0
                root.dragging = true
            }
            onPositionChanged: mouse => {
                if (!pressed) return
                lastDx = mouse.x - startX
                root.rotationPos = startRot - (lastDx / 78.0)
            }
            onReleased: {
                root.dragging = false
                if (Math.abs(lastDx) >= 4) root.settleAt(startRot - (lastDx / 78.0) * 1.15)
                else root.settleAt(Math.round(root.rotationPos))
            }
            onCanceled: {
                root.dragging = false
                root.settleAt(Math.round(root.rotationPos))
            }
        }

        Repeater {
            model: root.styles
            delegate: Item {
                id: cardWrap
                required property int index
                required property var modelData
                readonly property real offset: root.wrapped(index - root.rotationPos)
                readonly property real rad: (offset * 360.0 / root.styles.length) * Math.PI / 180.0
                readonly property real facing: Math.cos(rad)
                readonly property bool isFront: Math.abs(offset) < 0.5
                readonly property real cardScale: 0.72 + 0.28 * Math.max(facing, 0)

                width: 138
                height: 86
                scale: cardScale
                x: Math.round((ringStage.width - width) * 0.5 + Math.sin(rad) * 106.0)
                y: Math.round((ringStage.height - height) * 0.5)
                opacity: Math.max(0, Math.min(1, facing * 1.25 + 0.05))
                z: Math.round((facing + 1.0) * 50)
                visible: opacity > 0.04

                Rectangle {
                    anchors.fill: parent
                    radius: 11
                    color: theme.panelRaised
                    border.width: cardWrap.isFront ? 1.5 : 1
                    border.color: cardWrap.isFront ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.12)

                    // Stylized miniature frame preview inside turntable card
                    Rectangle {
                        readonly property string k: cardWrap.modelData.kind
                        readonly property bool isDev: k.indexOf("phone") === 0 || k.indexOf("tablet") === 0
                        readonly property bool isPort: k === "phoneP" || k === "tabletP"
                        readonly property bool isWin: k === "windowLight" || k === "windowDark"
                        readonly property bool isBr: k === "browserLight" || k === "browserDark"
                        readonly property bool darkBar: k === "windowDark" || k === "browserDark"
                        anchors.centerIn: parent
                        width: k === "phoneP" ? 32 : (k === "tabletP" ? 44 : 96)
                        height: isPort ? 62 : 56
                        radius: isDev ? 8 : 5
                        clip: true
                        color: isDev ? "#151518" : "#1E293B"
                        border.width: isDev ? 2.5 : 1
                        border.color: isDev ? "#52525B" : Qt.alpha(theme.chrome, 0.20)

                        Rectangle {
                            visible: parent.isWin || parent.isBr
                            width: parent.width; height: 10
                            color: parent.darkBar ? "#2B2B2E" : "#F3F4F6"
                            Row {
                                anchors.left: parent.left; anchors.leftMargin: 4
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 2.5
                                Rectangle { width: 3.5; height: 3.5; radius: 1.75; color: "#FF5F56" }
                                Rectangle { width: 3.5; height: 3.5; radius: 1.75; color: "#FFBD2E" }
                                Rectangle { width: 3.5; height: 3.5; radius: 1.75; color: "#27C93F" }
                            }
                            Rectangle {
                                visible: parent.parent.isBr
                                anchors.centerIn: parent
                                width: 38; height: 4; radius: 2
                                color: parent.parent.darkBar ? Qt.rgba(1, 1, 1, 0.16) : Qt.rgba(0, 0, 0, 0.10)
                            }
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        enabled: cardWrap.facing > 0.25 && !cardWrap.isFront
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: root.settleAt(root.rotationPos + cardWrap.offset)
                    }
                }
            }
        }

        // Left / right circular arrows
        Rectangle {
            width: 28; height: 28; radius: 14; z: 120
            anchors.left: parent.left; anchors.leftMargin: 2; anchors.verticalCenter: parent.verticalCenter
            color: Qt.alpha(theme.chrome, leftArMa.containsMouse ? 0.14 : 0.08)
            AppLineIcon { anchors.centerIn: parent; width: 11; height: 11; kind: "chevronLeft"; color: theme.secondaryText }
            MouseArea { id: leftArMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: root.settleAt(Math.round(root.rotationPos - 1)) }
        }
        Rectangle {
            width: 28; height: 28; radius: 14; z: 120
            anchors.right: parent.right; anchors.rightMargin: 2; anchors.verticalCenter: parent.verticalCenter
            color: Qt.alpha(theme.chrome, rightArMa.containsMouse ? 0.14 : 0.08)
            AppLineIcon { anchors.centerIn: parent; width: 11; height: 11; kind: "chevron"; color: theme.secondaryText }
            MouseArea { id: rightArMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: root.settleAt(Math.round(root.rotationPos + 1)) }
        }
    }

    // Selected style title + capsule indicator dots
    Column {
        width: parent.width
        spacing: 6
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: root.styles[root.selectedIndex] ? root.styles[root.selectedIndex].name : ""
            font.family: theme.fontFamily
            font.pointSize: 9.75
            font.weight: Font.DemiBold
            color: theme.primaryText
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 5
            Repeater {
                model: root.styles.length
                delegate: Rectangle {
                    required property int index
                    readonly property bool cur: index === root.selectedIndex
                    width: cur ? 16 : 5
                    height: 5; radius: 2.5
                    color: cur ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.18)
                    Behavior on width { NumberAnimation { duration: 180 } }
                }
            }
        }
    }
}
