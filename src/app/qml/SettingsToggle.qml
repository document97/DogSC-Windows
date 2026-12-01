import QtQuick

Item {
    id: root
    property bool checked: false
    property bool compact: false
    property string accessibleName
    signal toggled(bool checked)
    readonly property real knob: compact ? 16 : 20
    implicitWidth: compact ? 34 : 42
    implicitHeight: knob + 4
    opacity: enabled ? 1 : 0.4
    activeFocusOnTab: true
    Accessible.role: Accessible.CheckBox
    Accessible.name: qsTr(accessibleName)
    Accessible.checked: checked
    Accessible.onPressAction: flip()
    function flip() { if (enabled) root.toggled(!checked) }
    Keys.onSpacePressed: flip()

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: root.checked ? theme.positiveInk
                            : Qt.alpha(theme.chrome, area.containsMouse && root.enabled ? 0.17 : 0.12)
        Behavior on color { enabled: !theme.reducesMotion; ColorAnimation { duration: 200 } }
    }
    Rectangle {
        readonly property bool held: area.pressed && root.enabled && !theme.reducesMotion
        width: held ? root.knob * 1.25 : root.knob
        height: root.knob
        radius: height / 2
        y: 2
        x: root.checked ? root.width - width - 2 : 2
        color: "white"
        border.width: 0.5
        border.color: Qt.rgba(0, 0, 0, 0.12)
        Behavior on x { enabled: !theme.reducesMotion; NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
        Behavior on width { enabled: !theme.reducesMotion; NumberAnimation { duration: 120 } }
    }
    FocusRing { shown: root.activeFocus }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.flip()
    }
}
