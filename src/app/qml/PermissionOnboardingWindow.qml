import QtQuick
import QtQuick.Window
import DogSC

// 准备好录制: the first-run page that stands in for the recorder. The same
// live page sits beneath the introduction from its first frame; its content
// waits out of sight and rises in reading order as the brand docks.
Window {
    id: root
    // "blank" while the title plays, "settling" as the page rises, "settled".
    property string introStage: "settled"
    property bool animatesIntro: false
    property bool introAnimating: false
    property bool positioned: false

    title: qsTr("开始使用 %1").arg("DogSC")
    width: 640
    height: 440
    minimumWidth: width; maximumWidth: width
    minimumHeight: height; maximumHeight: height
    color: theme.canvas
    flags: Qt.Window | Qt.WindowTitleHint | Qt.WindowCloseButtonHint | Qt.WindowMinimizeButtonHint
    visible: false

    function present(playIntroduction) {
        if (visible || introduction.presenting) {
            bringToFront()
            return
        }
        if (!positioned) {
            const area = recorderWindows.availableGeometryAt(recorderWindows.cursorPosition())
            x = Math.round(area.x + (area.width - width) / 2)
            y = Math.round(area.y + (area.height - height) / 2)
            positioned = true
        }
        if (playIntroduction && !theme.reducesMotion) {
            animatesIntro = false
            introStage = "blank"
            introAnimating = true
            // Lay out the real page once; it stays invisible until the hand-off.
            opacity = 0
            show()
            introduction.play()
        } else {
            onboarding.markIntroductionSeen()
            introStage = "settled"
            introAnimating = false
            opacity = 1
            show()
            raise()
            requestActivate()
        }
    }
    function bringToFront() {
        if (introduction.presenting) return
        if (visibility === Window.Minimized) showNormal()
        show()
        raise()
        requestActivate()
    }

    PermissionIntroduction {
        id: introduction
        destination: root
        onHandOffStarted: pageFade.restart()
        onPageRevealed: { root.animatesIntro = true; root.introStage = "settling" }
        onFinished: activate => {
            pageFade.stop()
            root.opacity = 1
            onboarding.markIntroductionSeen()
            root.animatesIntro = false
            root.introStage = "settled"
            root.introAnimating = false
            if (activate && Qt.application.state === Qt.ApplicationActive) {
                root.raise()
                root.requestActivate()
            }
        }
    }
    NumberAnimation {
        id: pageFade
        target: root; property: "opacity"
        to: 1; duration: 500
        easing.type: Easing.BezierSpline
        easing.bezierCurve: [0, 0, 0.58, 1, 1, 1]
    }

    Connections {
        target: onboarding
        function onPresentRequested(playIntroduction) { root.present(playIntroduction) }
        function onChanged() {
            if (!onboarding.visible && (root.visible || introduction.presenting)) {
                introduction.cancel()
                root.hide()
            }
        }
    }
    Connections {
        target: appShell
        function onShowMainWindowRequested() { if (onboarding.visible) root.present(false) }
    }
    onClosing: {
        introduction.cancel()
        onboarding.dismiss()
    }
    Shortcut { sequences: [StandardKey.Cancel]; onActivated: root.close() }

    component Reveal: Item {
        property int order: 0
        readonly property bool shown: root.introStage !== "blank"
        opacity: shown ? 1 : 0
        transform: Translate {
            y: shown ? 0 : 16
            Behavior on y {
                enabled: root.animatesIntro
                SequentialAnimation {
                    PauseAnimation { duration: order * 70 }
                    NumberAnimation { duration: 620; easing.type: Easing.OutCubic }
                }
            }
        }
        Behavior on opacity {
            enabled: root.animatesIntro
            SequentialAnimation {
                PauseAnimation { duration: order * 70 }
                NumberAnimation { duration: 620; easing.type: Easing.OutCubic }
            }
        }
    }

    Item {
        id: page
        objectName: "permission.gate"
        anchors.fill: parent
        anchors.leftMargin: 36
        anchors.rightMargin: 36
        anchors.topMargin: 26
        anchors.bottomMargin: 28
        enabled: !root.introAnimating
        Accessible.role: Accessible.Pane
        Accessible.name: qsTr("准备好录制")

        Row {
            id: brand
            spacing: 9
            opacity: root.introAnimating ? 0 : 1
            Image {
                width: 32; height: 32
                source: "image://dogsc/appicon"
                sourceSize: Qt.size(64, 64)
                smooth: true
                mipmap: true
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: "DogSC"
                font.family: theme.fontFamily
                font.pixelSize: 15
                font.weight: Font.DemiBold
                color: theme.ink
            }
        }

        Reveal {
            id: heading
            order: 0
            y: brand.height + 18
            width: parent.width
            height: headingColumn.implicitHeight
            Column {
                id: headingColumn
                spacing: 5
                Text {
                    text: qsTr("准备好录制")
                    font.family: theme.fontFamily
                    font.pixelSize: 26
                    font.weight: Font.DemiBold
                    color: theme.ink
                }
                Text {
                    text: qsTr("完成以下授权，开始录制")
                    font.family: theme.fontFamily
                    font.pixelSize: 14
                    color: theme.muted
                }
            }
        }

        Reveal {
            id: card
            order: 1
            y: heading.y + heading.height + 22
            width: parent.width
            height: 76
            Rectangle {
                anchors.fill: parent
                anchors.topMargin: 6
                anchors.bottomMargin: -6
                radius: 15
                color: theme.lift
                opacity: 0.5
                layer.enabled: true
            }
            Rectangle {
                anchors.fill: parent
                radius: 15
                color: theme.base
                border.width: 0
            }
            Rectangle {
                anchors.fill: parent
                radius: 15
                color: "transparent"
                border.width: 1
                border.color: theme.edgeTop
                Rectangle {
                    anchors.fill: parent
                    radius: 15
                    color: "transparent"
                    border.width: 1
                    border.color: theme.edgeBottom
                    opacity: 0.6
                }
            }
            Row {
                x: 18
                anchors.verticalCenter: parent.verticalCenter
                spacing: 14
                Rectangle {
                    width: 40; height: 40; radius: 11
                    color: Qt.alpha(theme.chrome, 0.07)
                    AppLineIcon {
                        anchors.centerIn: parent
                        width: 20; height: 20
                        kind: "display"
                        color: theme.ink
                    }
                }
                Column {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 5
                    Text {
                        text: qsTr("屏幕录制")
                        font.family: theme.fontFamily
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                        color: theme.ink
                    }
                    Text {
                        text: qsTr("录制屏幕、窗口或区域")
                        font.family: theme.fontFamily
                        font.pixelSize: 12
                        color: theme.muted
                    }
                }
            }
            Row {
                objectName: "permission.screen.status"
                anchors.right: parent.right
                anchors.rightMargin: 18
                anchors.verticalCenter: parent.verticalCenter
                width: 92
                spacing: 5
                visible: onboarding.screenGranted
                Accessible.role: Accessible.StaticText
                Accessible.name: qsTr("已授权")
                AppLineIcon {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 14; height: 14
                    kind: "checkCircle"
                    color: theme.positiveInk
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("已授权")
                    font.family: theme.fontFamily
                    font.pixelSize: 12
                    font.weight: Font.Medium
                    color: theme.positiveInk
                }
            }
            Text {
                anchors.right: parent.right
                anchors.rightMargin: 18
                anchors.verticalCenter: parent.verticalCenter
                visible: !onboarding.screenGranted
                text: qsTr("此 Windows 版本不支持屏幕录制")
                font.family: theme.fontFamily
                font.pixelSize: 12
                font.weight: Font.Medium
                color: theme.amberInk
            }
        }

        Reveal {
            id: notes
            order: 2
            y: card.y + card.height + 20
            width: parent.width
            height: notesRow.implicitHeight
            Row {
                id: notesRow
                spacing: 20
                Repeater {
                    model: [{ icon: "checkCircle", text: "返回后自动检查" },
                            { icon: "camera", text: "摄像头和麦克风在启用时再授权" }]
                    Row {
                        required property var modelData
                        spacing: 6
                        AppLineIcon {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 14; height: 14
                            kind: parent.modelData.icon
                            color: theme.muted
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr(parent.modelData.text)
                            font.family: theme.fontFamily
                            font.pixelSize: 12
                            color: theme.muted
                        }
                    }
                }
            }
        }

        Reveal {
            order: 3
            visible: onboarding.ready
            y: parent.height - height
            width: parent.width
            height: 34
            Rectangle {
                id: enter
                objectName: "permission.finish"
                anchors.fill: parent
                radius: 10
                color: Qt.alpha(theme.primaryFill, enterArea.pressed ? 0.82 : enterArea.containsMouse ? 1 : 0.94)
                scale: enterArea.pressed && !theme.reducesMotion ? 0.98 : 1
                Behavior on scale { enabled: !theme.reducesMotion; NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
                activeFocusOnTab: true
                Accessible.role: Accessible.Button
                Accessible.name: label.text
                Accessible.onPressAction: onboarding.complete()
                Keys.onSpacePressed: onboarding.complete()
                Row {
                    anchors.centerIn: parent
                    spacing: 8
                    Text {
                        id: label
                        anchors.verticalCenter: parent.verticalCenter
                        text: onboarding.review ? qsTr("完成") : qsTr("进入 DogSC")
                        font.family: theme.fontFamily
                        font.pixelSize: 13
                        font.weight: Font.DemiBold
                        color: theme.onPrimary
                    }
                    AppLineIcon {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 13; height: 13
                        kind: "arrowRight"
                        color: theme.onPrimary
                    }
                }
                FocusRing { shapeRadius: 10; shown: enter.activeFocus }
                MouseArea {
                    id: enterArea
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: onboarding.complete()
                }
            }
        }
    }
    Shortcut {
        enabled: root.visible && !root.introAnimating && onboarding.ready
        sequences: ["Return", "Enter"]
        onActivated: onboarding.complete()
    }
}
