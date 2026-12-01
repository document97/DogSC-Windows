import QtQuick
import DogSC

// EditorPersistenceIndicator.swift: one 26 pt capsule beside the project title.
// Reserves the widest status label so saving/saved transitions never shift toolbar controls.
Item {
    id: root
    property string stateKey: "saved"
    property string failureMessage: ""
    signal inspectFailureRequested()

    readonly property bool isFailed: stateKey === "failed"
    readonly property string labelText: stateKey === "saving" ? qsTr("正在保存")
                                      : stateKey === "editing" ? qsTr("编辑中")
                                      : stateKey === "failed" ? qsTr("保存失败")
                                      : qsTr("已保存")
    readonly property real maxLabelWidth: Math.max(mSaved.implicitWidth, mSaving.implicitWidth,
                                                   mEditing.implicitWidth, mFailed.implicitWidth)

    implicitHeight: 26
    implicitWidth: Math.ceil(11 + 12 + 7 + maxLabelWidth + 11)
    objectName: "editor.persistence." + stateKey
    Accessible.role: isFailed ? Accessible.Button : Accessible.StaticText
    Accessible.name: qsTr(stateKey === "saving" ? "正在保存项目"
                        : stateKey === "editing" ? "正在编辑项目"
                        : stateKey === "failed" ? "查看自动保存失败原因"
                        : "项目已自动保存")

    // Hidden measurements keep the capsule advance stable across languages.
    Text { id: mSaved; visible: false; text: qsTr("已保存"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium }
    Text { id: mSaving; visible: false; text: qsTr("正在保存"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium }
    Text { id: mEditing; visible: false; text: qsTr("编辑中"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium }
    Text { id: mFailed; visible: false; text: qsTr("保存失败"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium }

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: root.isFailed ? Qt.alpha(theme.amberInk, 0.10) : Qt.alpha(theme.chrome, 0.045)
        border.width: 1
        border.color: root.isFailed ? Qt.alpha(theme.amberInk, 0.25) : Qt.alpha(theme.chrome, 0.06)
        Behavior on color { enabled: !theme.reducesMotion; ColorAnimation { duration: 160 } }
    }

    Row {
        anchors.verticalCenter: parent.verticalCenter
        x: 11
        spacing: 7

        Item {
            width: 12
            height: 12
            anchors.verticalCenter: parent.verticalCenter

            AppLineIcon {
                anchors.centerIn: parent
                width: 12; height: 12
                visible: root.stateKey === "saved"
                kind: "check"
                color: theme.positiveInk
            }
            AppLineIcon {
                anchors.centerIn: parent
                width: 11; height: 11
                visible: root.stateKey === "editing"
                kind: "pencil"
                color: theme.secondaryText
            }
            AppLineIcon {
                anchors.centerIn: parent
                width: 12; height: 12
                visible: root.stateKey === "failed"
                kind: "warning"
                color: theme.amberInk
            }
            Rectangle {
                id: dot
                anchors.centerIn: parent
                width: 6; height: 6; radius: 3
                visible: root.stateKey === "saving"
                color: theme.platinumAccent
                SequentialAnimation on opacity {
                    running: dot.visible && !theme.reducesMotion
                    loops: Animation.Infinite
                    NumberAnimation { from: 0.45; to: 1.0; duration: 800; easing.type: Easing.InOutSine }
                    NumberAnimation { from: 1.0; to: 0.45; duration: 800; easing.type: Easing.InOutSine }
                }
            }
        }

        Text {
            width: root.maxLabelWidth
            anchors.verticalCenter: parent.verticalCenter
            text: root.labelText
            font.family: theme.fontFamily
            font.pointSize: 9
            font.weight: Font.Medium
            color: root.isFailed ? theme.amberInk : theme.secondaryText
        }
    }

    MouseArea {
        anchors.fill: parent
        enabled: root.isFailed
        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: root.inspectFailureRequested()
    }
}
