import QtQuick
import QtQuick.Shapes

Rectangle {
    id: root
    property int granted: 0
    property int total: 0
    property bool requiredReady: false
    property real progress: 0
    readonly property color tint: requiredReady ? theme.positiveInk : theme.amberInk
    implicitHeight: Math.max(74, message.implicitHeight + 28)
    radius: 18
    color: Qt.alpha(tint, requiredReady ? 0.08 : 0.10)
    Component.onCompleted: progress = granted / Math.max(total, 1)
    onGrantedChanged: progress = granted / Math.max(total, 1)
    Behavior on progress {
        enabled: !theme.reducesMotion
        NumberAnimation { duration: 500; easing.type: Easing.OutCubic }
    }
    Accessible.role: Accessible.StaticText
    Accessible.name: ring.label + " " + message.text

    Item {
        id: ring
        readonly property string label: root.granted + "/" + root.total
        x: 14
        width: 46
        height: 46
        anchors.verticalCenter: parent.verticalCenter
        Shape {
            anchors.fill: parent
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeColor: Qt.alpha(theme.chrome, 0.08)
                strokeWidth: 4
                fillColor: "transparent"
                PathAngleArc { centerX: 23; centerY: 23; radiusX: 21; radiusY: 21; startAngle: 0; sweepAngle: 360 }
            }
            ShapePath {
                strokeColor: root.tint
                strokeWidth: 4
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                PathAngleArc {
                    centerX: 23; centerY: 23; radiusX: 21; radiusY: 21
                    startAngle: -90
                    sweepAngle: 360 * root.progress
                }
            }
        }
        Text {
            anchors.centerIn: parent
            text: ring.label
            font.pointSize: 9
            font.weight: Font.DemiBold
            color: theme.ink
        }
    }
    Text {
        id: message
        x: 14 + 46 + 14
        width: root.width - x - 14
        anchors.verticalCenter: parent.verticalCenter
        text: root.requiredReady ? qsTr("录制所需权限已就绪")
                                 : qsTr("录制所需权限尚未就绪，请在系统设置中检查相关权限。")
        font.pointSize: 9.375
        font.weight: Font.Medium
        color: theme.ink
        wrapMode: Text.Wrap
    }
}
