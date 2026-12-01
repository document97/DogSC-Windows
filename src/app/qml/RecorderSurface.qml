import QtQuick

// The one surface: a solid shape with a machined top edge (a 1 px rim that
// fades from the lit top tone to the bottom tone).
Rectangle {
    id: root
    property real surfaceOpacity: 1
    radius: height / 2
    antialiasing: true
    gradient: Gradient {
        GradientStop { position: 0; color: theme.edgeTop }
        GradientStop { position: 1; color: theme.edgeBottom }
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: 1
        radius: Math.max(0, root.radius - 1)
        antialiasing: true
        color: Qt.alpha(theme.base, root.surfaceOpacity)
    }
}
