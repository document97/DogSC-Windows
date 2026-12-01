import QtQuick
import DogSC

// "请我喝杯咖啡": the author's appreciation code, when the build carries it.
Rectangle {
    id: sheet
    signal dismissed()
    width: 448
    height: column.implicitHeight + 48
    radius: 18
    color: theme.base
    border.width: 0.75
    border.color: Qt.alpha(theme.chrome, 0.1)
    focus: true
    Keys.onEscapePressed: dismissed()
    Column {
        id: column
        x: 24; y: 24
        width: sheet.width - 48
        spacing: 16
        Item {
            width: parent.width
            height: 28
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("请我喝杯咖啡")
                font.pointSize: 12
                font.weight: Font.Medium
                color: theme.ink
            }
            SettingsCircleButton {
                anchors.right: parent.right
                width: 28; height: 28
                icon: "close"
                toolTip: qsTr("关闭赞赏码")
                onClicked: sheet.dismissed()
            }
        }
        Item {
            width: 400; height: 400
            anchors.horizontalCenter: parent.horizontalCenter
            Image {
                id: code
                anchors.fill: parent
                source: appLinks.appreciationImage
                fillMode: Image.PreserveAspectFit
                visible: status === Image.Ready
                Accessible.name: qsTr("赞赏码")
                Accessible.description: qsTr("使用手机扫描图片中的赞赏码")
            }
            Text {
                visible: code.status !== Image.Ready
                anchors.centerIn: parent
                text: qsTr("赞赏码暂时无法显示")
                color: theme.muted
                font.pointSize: 9.75
            }
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("免费开源 · 自愿支持")
            font.pointSize: 9
            color: theme.muted
        }
    }
}
