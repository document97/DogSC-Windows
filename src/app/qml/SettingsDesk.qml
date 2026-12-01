import QtQuick

// The user's own desktop wallpaper, or a soft gradient when there is none.
// `coarse` shows it pixelated, as a low-resolution preview would.
Item {
    id: root
    property bool coarse: false
    clip: true
    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: Qt.rgba(.42, .52, .70, 1) }
            GradientStop { position: 1; color: Qt.rgba(.70, .55, .62, 1) }
        }
    }
    Image {
        anchors.fill: parent
        source: settings.desktopPicture
        sourceSize.width: 1100
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        opacity: status === Image.Ready ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 180 } }
    }
    Image {
        anchors.fill: parent
        source: settings.desktopPicture
        sourceSize.width: 34
        fillMode: Image.PreserveAspectCrop
        smooth: false
        asynchronous: true
        opacity: root.coarse && status === Image.Ready ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 300 } }
    }
}
