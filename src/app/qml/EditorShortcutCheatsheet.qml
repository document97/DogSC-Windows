import QtQuick
import QtQuick.Controls
import DogSC

// EditorShortcutCheatsheet.swift: modal cheatsheet of editor keyboard & gesture shortcuts
// (Windows Ctrl/Alt equivalents of macOS Command/Option).
Popup {
    id: root
    anchors.centerIn: Overlay.overlay
    width: 520
    height: 480
    padding: 0
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    readonly property var groups: [
        {
            title: "播放与浏览",
            entries: [
                { keys: "空格", action: "播放 / 暂停" },
                { keys: "← / →", action: "向前 / 向后移动 1 帧" },
                { keys: "Shift + ← / →", action: "向前 / 向后移动 5 帧" },
                { keys: "悬停时间线", action: "预览所指帧，不移动播放头" },
                { keys: "拖动总览条", action: "快速定位播放头与可视范围" },
                { keys: "滚轮", action: "以指针为锚缩放时间线" }
            ]
        },
        {
            title: "剪辑",
            entries: [
                { keys: "S", action: "在播放头分割选中动画；未选动画时分割主片段" },
                { keys: "Q", action: "修剪动画起点；未选动画时波纹删除前段" },
                { keys: "W", action: "修剪动画终点；未选动画时波纹删除后段" },
                { keys: "D / Delete", action: "删除当前选中项" },
                { keys: "Shift / Ctrl 点击主片段", action: "连续选择 / 增减选择主片段" },
                { keys: "Alt 点击主片段", action: "在点击处直接切分" }
            ]
        },
        {
            title: "运镜与轨道",
            entries: [
                { keys: "Ctrl+C / Ctrl+V", action: "复制效果片段 / 在鼠标所指位置粘贴副本" },
                { keys: "Ctrl+Shift+V", action: "向选中的同类组件粘贴属性，保留位置与时长" },
                { keys: "拖动缩放轨空白", action: "创建缩放片段" },
                { keys: "拖动运动轨空白", action: "创建屏幕 3D / 摄像运动" }
            ]
        },
        {
            title: "通用",
            entries: [
                { keys: "Ctrl+Z", action: "撤销" },
                { keys: "Ctrl+Shift+Z", action: "重做" },
                { keys: "Ctrl+O", action: "打开项目" },
                { keys: "Ctrl+E", action: "导出成片" },
                { keys: "Alt+X", action: "导出选中的主片段范围" },
                { keys: "Ctrl+,", action: "设置" },
                { keys: "Esc", action: "取消裁切 / 中止时间线拖动" }
            ]
        }
    ]

    background: Rectangle {
        radius: 18
        color: theme.base
        border.width: 1
        border.color: theme.islandOutline
    }

    contentItem: Column {
        anchors.fill: parent
        spacing: 0

        Item {
            width: parent.width
            height: 52
            Text {
                anchors.verticalCenter: parent.verticalCenter
                x: 20
                text: qsTr("快捷键速查")
                font.family: theme.fontFamily
                font.pointSize: 11.25
                font.weight: Font.DemiBold
                color: theme.primaryText
            }
            Item {
                width: 28; height: 28
                anchors.verticalCenter: parent.verticalCenter
                anchors.right: parent.right
                anchors.rightMargin: 16
                Rectangle {
                    anchors.fill: parent; radius: 14
                    color: Qt.alpha(theme.chrome, closeBtnArea.containsMouse ? 0.08 : 0)
                }
                AppLineIcon { anchors.centerIn: parent; width: 13; height: 13; kind: "close"; color: theme.secondaryText }
                MouseArea { id: closeBtnArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: root.close() }
            }
        }

        Rectangle { width: parent.width; height: 1; color: theme.hairline }

        Flickable {
            width: parent.width
            height: parent.height - 53
            contentHeight: listCol.implicitHeight + 36
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: listCol
                x: 18; y: 18
                width: parent.width - 36
                spacing: 16

                Repeater {
                    model: root.groups
                    delegate: Column {
                        required property var modelData
                        width: listCol.width
                        spacing: 8

                        Text {
                            text: qsTr(modelData.title)
                            font.family: theme.fontFamily
                            font.pointSize: 8.5
                            font.weight: Font.DemiBold
                            color: theme.tertiaryText
                        }

                        Rectangle {
                            width: parent.width
                            height: entriesCol.implicitHeight + 20
                            radius: 14
                            color: theme.cardFill
                            Column {
                                id: entriesCol
                                x: 12; y: 10
                                width: parent.width - 24
                                spacing: 8
                                Repeater {
                                    model: modelData.entries
                                    delegate: Row {
                                        required property var modelData
                                        width: entriesCol.width
                                        spacing: 12
                                        Item {
                                            width: 148
                                            height: keyPill.height
                                            Rectangle {
                                                id: keyPill
                                                height: 24
                                                width: keyText.implicitWidth + 16
                                                radius: 6
                                                color: theme.base
                                                border.width: 1
                                                border.color: Qt.alpha(theme.chrome, 0.12)
                                                Text {
                                                    id: keyText
                                                    anchors.centerIn: parent
                                                    text: qsTr(modelData.keys)
                                                    font.family: "Consolas"
                                                    font.pointSize: 8.5
                                                    font.weight: Font.Medium
                                                    color: theme.primaryText
                                                }
                                            }
                                        }
                                        Text {
                                            width: parent.width - 160
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: qsTr(modelData.action)
                                            font.family: theme.fontFamily
                                            font.pointSize: 9
                                            color: theme.primaryText
                                            wrapMode: Text.WordWrap
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
