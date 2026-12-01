import QtQuick
import DogSC

// A folder whose front flap tips open and lifts a sheet on hover.
Item {
    id: root
    property bool exportKind: false
    property bool open: false
    readonly property bool lift: open && !theme.reducesMotion
    readonly property color back: exportKind ? (theme.dark ? Qt.rgba(.13, .40, .27, 1) : Qt.rgba(.15, .48, .32, 1))
                                             : (theme.dark ? Qt.rgba(.30, .30, .30, 1) : Qt.rgba(.58, .58, .58, 1))
    readonly property color front: exportKind ? (theme.dark ? Qt.rgba(.22, .58, .40, 1) : Qt.rgba(.25, .64, .44, 1))
                                              : (theme.dark ? Qt.rgba(.44, .44, .44, 1) : Qt.rgba(.70, .70, .70, 1))
    width: 42
    height: 36
    Accessible.ignored: true
    Rectangle { x: 0; y: 2; width: 17; height: 8; radius: 3; color: root.back }
    Rectangle { x: 0; y: 6; width: 42; height: 30; radius: 6; color: root.back }
    Rectangle {
        x: 5
        width: 32
        height: 22
        radius: 3
        color: theme.dark ? Qt.rgba(.9, .9, .9, 1) : "white"
        y: 36 - 22 - (root.lift ? 12 : 7)
        Behavior on y { NumberAnimation { duration: 300; easing.type: Easing.OutCubic } }
    }
    Rectangle {
        y: 12
        width: 42
        height: 24
        radius: 6
        color: root.front
        border.width: 1
        border.color: Qt.rgba(1, 1, 1, 0.25)
        transform: Rotation {
            origin.x: 21
            origin.y: 24
            axis { x: 1; y: 0; z: 0 }
            angle: root.lift ? -28 : 0
            Behavior on angle { NumberAnimation { duration: 300; easing.type: Easing.OutCubic } }
        }
        AppLineIcon {
            anchors.centerIn: parent
            width: 12; height: 12
            kind: root.exportKind ? "share" : "film"
            color: "white"
        }
    }
}
