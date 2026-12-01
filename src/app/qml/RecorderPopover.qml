import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Window

// One popover at a time beside the island: below its anchor when it fits,
// otherwise above. Clicking elsewhere, Esc or moving the island closes it.
Window {
    id: root
    property string popoverId
    property rect anchorRect
    property int popoverWidth: 290
    property Component content
    property bool arrived: false
    readonly property rect visibleArea: recorderWindows.availableGeometryAt(Qt.point(anchorRect.x + anchorRect.width / 2,
                                                                                      anchorRect.y + anchorRect.height / 2))
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.NoDropShadowWindowHint
    color: "transparent"
    visible: false

    function toggle(id, anchor, width, component) {
        if (visible && popoverId === id) { dismiss(); return }
        dismiss()
        popoverId = id
        anchorRect = anchor
        popoverWidth = width
        content = component
        place()
        arrived = false
        show()
        raise()
        requestActivate()
        arrived = true
    }
    function dismiss() {
        if (!visible && popoverId === "") return
        popoverId = ""
        hide()
        content = null
    }
    function place() {
        const wanted = Math.max(80, Math.ceil(loader.implicitHeight + 20))
        const frame = recorderWindows.popoverFrame(anchorRect, popoverWidth, wanted, visibleArea)
        x = frame.x; y = frame.y; width = frame.width; height = frame.height
    }
    onActiveChanged: if (!active && visible) dismiss()

    RecorderSurface {
        id: surface
        anchors.fill: parent
        radius: 18
        opacity: root.arrived ? 1 : 0
        Behavior on opacity { enabled: !theme.reducesMotion; NumberAnimation { duration: 180 } }
        Flickable {
            anchors.fill: parent
            anchors.margins: 10
            clip: true
            contentHeight: loader.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            Loader {
                id: loader
                width: parent.width
                sourceComponent: root.content
                onImplicitHeightChanged: if (root.visible) root.place()
                focus: true
            }
        }
    }
    Shortcut { sequences: [StandardKey.Cancel]; onActivated: root.dismiss() }
}
