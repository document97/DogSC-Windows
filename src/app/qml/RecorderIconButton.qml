import QtQuick
import DogSC

// A round first-click target on the island: one glyph, a soft hover shade
// and a short pressed settle. Custom content can replace the glyph.
Item {
    id: root
    property string glyph
    property color glyphColor: theme.ink
    property real glyphSize: 16
    property string title
    property real highlightOpacity: 0.05
    property bool selected: false
    property alias hovered: area.containsMouse
    readonly property bool pressed: area.pressed && enabled
    default property alias content: holder.data
    signal clicked()
    implicitWidth: 44
    implicitHeight: 44
    opacity: enabled ? 1 : 0.4
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: qsTr(title)
    Accessible.onPressAction: if (enabled) root.clicked()
    Keys.onSpacePressed: if (enabled) root.clicked()
    Keys.onReturnPressed: if (enabled) root.clicked()

    Rectangle {
        anchors.fill: parent
        anchors.margins: root.selected ? 3 : 0
        radius: width / 2
        color: root.selected ? theme.selection
                             : Qt.alpha(theme.chrome, root.pressed ? root.highlightOpacity * 2
                                                     : area.containsMouse && root.enabled ? root.highlightOpacity : 0)
        Behavior on color { enabled: !theme.reducesMotion; ColorAnimation { duration: 150 } }
    }
    Item {
        id: holder
        anchors.fill: parent
        scale: root.pressed && !theme.reducesMotion ? 0.94 : 1
        Behavior on scale { enabled: !theme.reducesMotion; NumberAnimation { duration: 130; easing.type: Easing.OutCubic } }
        RecorderGlyph {
            visible: root.glyph.length > 0
            anchors.centerIn: parent
            width: root.glyphSize
            height: root.glyphSize
            kind: root.glyph
            color: root.glyphColor
        }
    }
    FocusRing { anchors.fill: parent; shown: root.activeFocus }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        onClicked: if (root.enabled) root.clicked()
    }
    ToolTipText { hovered: area.containsMouse; text: qsTr(root.title) }
}
