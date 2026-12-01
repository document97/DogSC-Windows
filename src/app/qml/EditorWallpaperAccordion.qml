import QtQuick

// Ports DogSCApp/EditorWallpaperAccordion.swift: horizontal row of slim
// wallpaper slices where the hovered slice opens wide (weight 5), selected
// slice stays open (weight 3.4), and others compress to weight 1.
Item {
    id: root
    objectName: "editor.inspector.wallpaper-accordion"
    width: parent ? parent.width : 284
    height: 124

    property var groups: []
    property int hoveredIndex: -1
    signal groupSelected(string path, bool isVideo)

    readonly property int count: Math.min(groups ? groups.length : 0, 6)
    readonly property int selectedIndex: {
        for (let i = 0; i < count; ++i)
            if (groups[i] && groups[i].selected) return i
        return -1
    }

    function weightFor(idx) {
        if (hoveredIndex === idx) return 5.0
        if (hoveredIndex < 0 && selectedIndex === idx) return 3.4
        return 1.0
    }

    readonly property real totalWeight: {
        let sum = 0
        for (let i = 0; i < count; ++i) sum += weightFor(i)
        return Math.max(sum, 1.0)
    }

    Row {
        anchors.fill: parent
        spacing: 4
        Repeater {
            model: root.count
            delegate: Rectangle {
                id: slice
                required property int index
                readonly property var item: root.groups[index] || ({})
                readonly property bool isSel: !!item.selected
                readonly property bool isOpen: root.hoveredIndex === index || (root.hoveredIndex < 0 && isSel)
                readonly property real availW: Math.max(root.width - 4 * Math.max(root.count - 1, 0), 1)

                width: Math.max(availW * (root.weightFor(index) / root.totalWeight), 16)
                height: root.height
                radius: 14
                clip: true
                color: theme.controlWell
                opacity: isOpen ? 1.0 : 0.84
                border.width: isSel ? 2 : 1
                border.color: isSel ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.10)

                Behavior on width { NumberAnimation { duration: 240; easing.type: Easing.OutCubic } }
                Behavior on opacity { NumberAnimation { duration: 160 } }

                Image {
                    anchors.fill: parent
                    anchors.margins: 1
                    source: slice.item.path ? ("image://wallpaper-thumb/" + encodeURIComponent(slice.item.path)) : ""
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    cache: true
                }

                Rectangle {
                    anchors.left: parent.left; anchors.leftMargin: 7
                    anchors.bottom: parent.bottom; anchors.bottomMargin: 7
                    height: 22
                    width: Math.min(lblText.implicitWidth + 18, Math.max(parent.width - 14, 0))
                    radius: 11
                    color: Qt.rgba(0, 0, 0, 0.45)
                    opacity: (slice.isOpen && slice.width > 72) ? 1.0 : 0.0
                    visible: opacity > 0.02
                    Behavior on opacity { NumberAnimation { duration: 150 } }
                    Text {
                        id: lblText
                        anchors.centerIn: parent
                        width: parent.width - 14
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                        text: slice.item.name || ""
                        font.family: theme.fontFamily
                        font.pointSize: 8
                        font.weight: Font.DemiBold
                        color: "#FFFFFF"
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onEntered: root.hoveredIndex = slice.index
                    onExited: if (root.hoveredIndex === slice.index) root.hoveredIndex = -1
                    onClicked: root.groupSelected(slice.item.path || "", !!slice.item.isVideo)
                }
            }
        }
    }
}
