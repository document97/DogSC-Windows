import QtQuick
import QtQuick.Controls.Basic
import DogSC

// CameraStudio.swift CameraBeautyControls: reusable beauty toggle + smoothing
// and whitening sliders shared by RecorderInputPopover and CameraStudioWindow.
Column {
    id: root
    width: parent ? parent.width : 260
    spacing: 4

    Item {
        width: parent.width
        height: 34
        Row {
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 7
            AppLineIcon {
                width: 14; height: 14
                anchors.verticalCenter: parent.verticalCenter
                kind: "sparkle"
                color: recorder.beautyEnabled ? theme.positiveInk : theme.muted
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("美颜")
                font.family: theme.fontFamily
                font.pointSize: 9.25
                font.weight: Font.Medium
                color: theme.ink
            }
        }
        SettingsToggle {
            objectName: "cameraBeauty.toggle"
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            compact: true
            checked: recorder.beautyEnabled
            accessibleName: "美颜"
            onToggled: value => recorder.beautyEnabled = value
        }
    }

    BeautySliderRow {
        visible: recorder.beautyEnabled
        width: parent.width
        title: qsTr("磨皮")
        value: recorder.beautySmoothing
        onMovedValue: v => recorder.beautySmoothing = v
    }

    BeautySliderRow {
        visible: recorder.beautyEnabled
        width: parent.width
        title: qsTr("美白")
        value: recorder.beautyWhitening
        onMovedValue: v => recorder.beautyWhitening = v
    }

    component BeautySliderRow: Item {
        id: rowItem
        property string title
        property real value: 0
        signal movedValue(real v)
        height: 28

        Text {
            id: labelText
            anchors.left: parent.left
            anchors.leftMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            width: 34
            text: rowItem.title
            font.family: theme.fontFamily
            font.pointSize: 8.5
            color: theme.muted
        }

        Slider {
            id: slider
            anchors.left: labelText.right
            anchors.leftMargin: 6
            anchors.right: pctText.left
            anchors.rightMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            from: 0
            to: 1
            stepSize: 0.01
            value: rowItem.value
            onMoved: rowItem.movedValue(value)
            background: Rectangle {
                x: slider.leftPadding
                y: slider.topPadding + slider.availableHeight / 2 - height / 2
                width: slider.availableWidth
                height: 4
                radius: 2
                color: Qt.alpha(theme.chrome, 0.16)
                Rectangle {
                    width: slider.visualPosition * parent.width
                    height: parent.height
                    radius: 2
                    color: theme.positiveInk
                }
            }
            handle: Rectangle {
                x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
                y: slider.topPadding + slider.availableHeight / 2 - height / 2
                width: 13
                height: 13
                radius: 6.5
                color: theme.ink
                border.width: 1
                border.color: Qt.alpha(theme.base, 0.45)
            }
        }

        Text {
            id: pctText
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            width: 34
            horizontalAlignment: Text.AlignRight
            text: Math.round(rowItem.value * 100) + "%"
            font.family: theme.fontFamily
            font.pointSize: 8.25
            font.features: { "tnum": 1 }
            color: theme.muted
        }
    }
}
