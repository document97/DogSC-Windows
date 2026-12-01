import QtQuick
import DogSC

// EditorCanvasPreview.swift cropEditor: outside dimming, rule-of-thirds grid,
// 8 L-bracket / edge bar handles and bottom Esc hint capsule.
Item {
    id: root
    property var cropDraft: ({ x: 0, y: 0, width: 1, height: 1 })
    property real sourceX: 0
    property real sourceY: 0
    property real sourceWidth: width
    property real sourceHeight: height
    property bool dragging: false

    signal dragStarted()
    signal moved(real dx, real dy)
    signal resized(string handle, real dx, real dy)
    signal dragEnded()

    readonly property real selX: sourceX + cropDraft.x * sourceWidth
    readonly property real selY: sourceY + cropDraft.y * sourceHeight
    readonly property real selW: Math.max(cropDraft.width * sourceWidth, 1)
    readonly property real selH: Math.max(cropDraft.height * sourceHeight, 1)

    // Four dimming strips outside the crop rectangle.
    Rectangle {
        x: root.sourceX; y: root.sourceY
        width: root.sourceWidth; height: Math.max(root.selY - root.sourceY, 0)
        color: Qt.rgba(0, 0, 0, 0.57)
    }
    Rectangle {
        x: root.sourceX; y: root.selY + root.selH
        width: root.sourceWidth; height: Math.max((root.sourceY + root.sourceHeight) - (root.selY + root.selH), 0)
        color: Qt.rgba(0, 0, 0, 0.57)
    }
    Rectangle {
        x: root.sourceX; y: root.selY
        width: Math.max(root.selX - root.sourceX, 0); height: root.selH
        color: Qt.rgba(0, 0, 0, 0.57)
    }
    Rectangle {
        x: root.selX + root.selW; y: root.selY
        width: Math.max((root.sourceX + root.sourceWidth) - (root.selX + root.selW), 0); height: root.selH
        color: Qt.rgba(0, 0, 0, 0.57)
    }

    // Moveable crop frame with rule-of-thirds grid.
    Rectangle {
        id: frame
        x: root.selX; y: root.selY
        width: root.selW; height: root.selH
        color: "transparent"
        radius: 2
        border.width: 1
        border.color: Qt.rgba(1, 1, 1, 0.92)

        Repeater {
            model: [1 / 3, 2 / 3]
            Rectangle {
                required property real modelData
                x: frame.width * modelData; y: 0; width: 1; height: frame.height
                color: Qt.rgba(1, 1, 1, root.dragging ? 0.60 : 0.28)
            }
        }
        Repeater {
            model: [1 / 3, 2 / 3]
            Rectangle {
                required property real modelData
                x: 0; y: frame.height * modelData; width: frame.width; height: 1
                color: Qt.rgba(1, 1, 1, root.dragging ? 0.60 : 0.28)
            }
        }

        MouseArea {
            anchors.fill: parent
            cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
            property point startGlobal
            onPressed: mouse => {
                startGlobal = mapToItem(root, mouse.x, mouse.y)
                root.dragging = true
                root.dragStarted()
            }
            onPositionChanged: mouse => {
                if (!pressed) return
                const cur = mapToItem(root, mouse.x, mouse.y)
                root.moved((cur.x - startGlobal.x) / Math.max(root.sourceWidth, 1),
                           (cur.y - startGlobal.y) / Math.max(root.sourceHeight, 1))
            }
            onReleased: { root.dragging = false; root.dragEnded() }
            onCanceled: { root.dragging = false; root.dragEnded() }
        }
    }

    // Eight resize handles.
    Repeater {
        model: [
            { name: "topLeft", fx: 0, fy: 0, cursor: Qt.SizeFDiagCursor },
            { name: "top", fx: 0.5, fy: 0, cursor: Qt.SizeVerCursor },
            { name: "topRight", fx: 1, fy: 0, cursor: Qt.SizeBDiagCursor },
            { name: "right", fx: 1, fy: 0.5, cursor: Qt.SizeHorCursor },
            { name: "bottomRight", fx: 1, fy: 1, cursor: Qt.SizeFDiagCursor },
            { name: "bottom", fx: 0.5, fy: 1, cursor: Qt.SizeVerCursor },
            { name: "bottomLeft", fx: 0, fy: 1, cursor: Qt.SizeBDiagCursor },
            { name: "left", fx: 0, fy: 0.5, cursor: Qt.SizeHorCursor }
        ]
        delegate: Item {
            id: handleItem
            required property var modelData
            width: 30; height: 30
            x: root.selX + root.selW * modelData.fx - width / 2
            y: root.selY + root.selH * modelData.fy - height / 2

            EditorCropHandleGlyph {
                anchors.fill: parent
                handle: handleItem.modelData.name
            }

            MouseArea {
                anchors.fill: parent
                cursorShape: handleItem.modelData.cursor
                property point startGlobal
                onPressed: mouse => {
                    startGlobal = mapToItem(root, mouse.x, mouse.y)
                    root.dragging = true
                    root.dragStarted()
                }
                onPositionChanged: mouse => {
                    if (!pressed) return
                    const cur = mapToItem(root, mouse.x, mouse.y)
                    root.resized(handleItem.modelData.name,
                                 (cur.x - startGlobal.x) / Math.max(root.sourceWidth, 1),
                                 (cur.y - startGlobal.y) / Math.max(root.sourceHeight, 1))
                }
                onReleased: { root.dragging = false; root.dragEnded() }
                onCanceled: { root.dragging = false; root.dragEnded() }
            }
        }
    }

    // Bottom hint capsule.
    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        y: root.height - 42
        height: 32
        width: hintRow.implicitWidth + 26
        radius: 16
        color: Qt.rgba(0, 0, 0, 0.62)
        Row {
            id: hintRow
            anchors.centerIn: parent
            spacing: 8
            AppLineIcon { width: 13; height: 13; anchors.verticalCenter: parent.verticalCenter; kind: "crop"; color: "#FFFFFF" }
            Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("拖动边缘或四角裁切"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium; color: "#FFFFFF" }
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: escLabel.implicitWidth + 12; height: 18; radius: 5
                color: Qt.rgba(1, 1, 1, 0.16)
                Text { id: escLabel; anchors.centerIn: parent; text: "Esc"; font.family: theme.fontFamily; font.pointSize: 8.25; font.weight: Font.DemiBold; color: "#FFFFFF" }
            }
            Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("取消"); font.family: theme.fontFamily; font.pointSize: 9; font.weight: Font.Medium; color: Qt.rgba(1, 1, 1, 0.70) }
        }
    }
}
