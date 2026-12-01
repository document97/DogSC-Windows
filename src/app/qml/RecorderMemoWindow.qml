import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Window

// The teleprompter beside the island: what to say, readable while recording.
Window {
    id: root
    property Window island
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
    color: "transparent"
    title: qsTr("备忘录")
    visible: recorderMemo.visible
    minimumWidth: 300
    minimumHeight: 280

    function place() {
        if (!island) return
        const islandRect = Qt.rect(island.x, island.y, island.width, island.height)
        const frame = recorderMemo.frame(islandRect, recorderWindows.availableGeometryAt(Qt.point(island.x, island.y)))
        x = frame.x; y = frame.y; width = frame.width; height = frame.height
    }
    onVisibleChanged: if (visible) place()
    // Moves and resizes are saved once they settle.
    onXChanged: saveTimer.restart()
    onYChanged: saveTimer.restart()
    onWidthChanged: saveTimer.restart()
    onHeightChanged: saveTimer.restart()
    Timer {
        id: saveTimer
        interval: 400
        onTriggered: if (root.visible) recorderMemo.saveFrame(Qt.rect(root.x, root.y, root.width, root.height))
    }
    onClosing: close => { close.accepted = false; recorderMemo.visible = false }

    RecorderSurface {
        anchors.fill: parent
        radius: 22
        surfaceOpacity: recorderMemo.opacity

        Row {
            id: header
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 6
            height: 40
            layoutDirection: Qt.RightToLeft
            spacing: 0
            RecorderIconButton {
                width: 30; height: 30
                anchors.verticalCenter: parent.verticalCenter
                glyph: "close"; glyphSize: 11; glyphColor: theme.muted
                title: "收起备忘录"
                onClicked: recorderMemo.visible = false
            }
            Slider {
                id: opacitySlider
                width: 58
                height: 20
                leftPadding: 8
                rightPadding: 8
                anchors.verticalCenter: parent.verticalCenter
                from: 0.55; to: 1
                background: Rectangle {
                    x: opacitySlider.leftPadding
                    y: (opacitySlider.height - height) / 2
                    width: opacitySlider.availableWidth
                    height: 3
                    radius: 1.5
                    color: Qt.alpha(theme.chrome, 0.15)
                    Rectangle {
                        width: opacitySlider.visualPosition * parent.width
                        height: parent.height
                        radius: 1.5
                        color: Qt.alpha(theme.chrome, 0.7)
                    }
                }
                handle: Rectangle {
                    x: opacitySlider.leftPadding + opacitySlider.visualPosition * opacitySlider.availableWidth - width / 2
                    y: (opacitySlider.height - height) / 2
                    width: 12
                    height: 12
                    radius: 6
                    color: theme.ink
                }
                value: recorderMemo.opacity
                onMoved: recorderMemo.opacity = value
                Accessible.name: qsTr("备忘录背景不透明度")
                ToolTipText { hovered: parent.hovered; text: qsTr("背景不透明度") }
            }
            RecorderIconButton {
                width: 30; height: 30
                anchors.verticalCenter: parent.verticalCenter
                glyph: "textLarger"; glyphSize: 15; glyphColor: theme.muted
                title: "放大备忘录字号"
                enabled: recorderMemo.fontSize < 40
                onClicked: recorderMemo.fontSize = Math.min(40, recorderMemo.fontSize + 2)
            }
            RecorderIconButton {
                width: 30; height: 30
                anchors.verticalCenter: parent.verticalCenter
                glyph: "textSmaller"; glyphSize: 15; glyphColor: theme.muted
                title: "缩小备忘录字号"
                enabled: recorderMemo.fontSize > 8
                onClicked: recorderMemo.fontSize = Math.max(8, recorderMemo.fontSize - 2)
            }
            // The rest of the header moves the window.
            Item {
                width: header.width - 30 * 3 - 58
                height: parent.height
                MouseArea {
                    anchors.fill: parent
                    onPressed: root.startSystemMove()
                }
            }
        }
        ScrollView {
            anchors.fill: parent
            anchors.topMargin: 46
            anchors.leftMargin: 6
            anchors.rightMargin: 6
            anchors.bottomMargin: 10
            TextArea {
                id: text
                text: recorderMemo.text
                readOnly: false
                wrapMode: TextEdit.Wrap
                color: theme.ink
                selectedTextColor: theme.onPrimary
                selectionColor: Qt.alpha(theme.chrome, 0.35)
                font.family: theme.fontFamily
                font.pointSize: recorderMemo.fontSize * 0.75
                leftPadding: 14
                rightPadding: 14
                topPadding: 14
                placeholderText: qsTr("写下或粘贴要讲的内容…")
                placeholderTextColor: theme.faint
                background: null
                Accessible.name: qsTr("备忘录文稿")
                onTextChanged: if (text !== recorderMemo.text) recorderMemo.text = text
            }
        }
        // Bottom-right corner resizes.
        MouseArea {
            width: 18; height: 18
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            cursorShape: Qt.SizeFDiagCursor
            onPressed: root.startSystemResize(Qt.RightEdge | Qt.BottomEdge)
        }
    }
    Shortcut { sequences: [StandardKey.Cancel]; onActivated: recorderMemo.visible = false }
}
