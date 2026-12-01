import QtQuick

// Keyboard focus outline drawn just outside its parent's shape.
Rectangle {
    property bool shown: false
    property real shapeRadius: height / 2
    anchors.fill: parent
    anchors.margins: -3
    radius: shapeRadius + 3
    color: "transparent"
    border.width: 2
    border.color: Qt.alpha(theme.chrome, 0.40)
    visible: shown
}
