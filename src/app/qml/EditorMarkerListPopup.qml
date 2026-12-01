import QtQuick
import QtQuick.Controls
import DogSC

// Ports DogSCApp/EditorMarkerListControl.swift: borderless studio card showing
// numbered recording markers with jump-to-time and one-click delete.
Popup {
    id: popup
    objectName: "editor.recording-markers"
    padding: 0
    width: 304
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    property var markers: []
    signal seekRequested(string id)
    signal removeRequested(string id)

    background: Rectangle {
        radius: 16
        color: theme.panelSurface
        border.width: 1
        border.color: theme.hairline
    }

    contentItem: Column {
        width: popup.width
        spacing: 0

        // Header row: title + count + close button
        Item {
            width: parent.width
            height: 36
            Row {
                anchors.left: parent.left
                anchors.leftMargin: 16
                anchors.bottom: parent.bottom
                spacing: 8
                Text {
                    text: qsTr("录制标记")
                    font.family: theme.fontFamily
                    font.pointSize: 10.5
                    font.weight: Font.DemiBold
                    color: theme.primaryText
                }
                Text {
                    anchors.baseline: parent.children[0].baseline
                    text: String(popup.markers ? popup.markers.length : 0)
                    font.family: "Consolas"
                    font.pointSize: 8.5
                    color: theme.tertiaryText
                }
            }
            Item {
                width: 24; height: 24
                anchors.right: parent.right
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                anchors.verticalCenterOffset: 4
                Rectangle {
                    anchors.fill: parent; radius: 6
                    color: Qt.alpha(theme.chrome, closeMa.containsMouse ? 0.08 : 0)
                }
                AppLineIcon { anchors.centerIn: parent; width: 11; height: 11; kind: "close"; color: theme.tertiaryText }
                MouseArea {
                    id: closeMa
                    anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                    onClicked: popup.close()
                }
            }
        }

        // Subtitle
        Text {
            leftPadding: 16; rightPadding: 16; topPadding: 4; bottomPadding: 10
            text: qsTr("快速找回重点与重录位置")
            font.family: theme.fontFamily
            font.pointSize: 8.25
            color: theme.tertiaryText
        }

        // Empty state
        Text {
            visible: !popup.markers || popup.markers.length === 0
            width: parent.width
            leftPadding: 16; rightPadding: 16; topPadding: 8; bottomPadding: 14
            wrapMode: Text.WordWrap
            text: qsTr("标记所在素材已被剪掉，恢复剪辑后可重新定位")
            font.family: theme.fontFamily
            font.pointSize: 8.75
            color: theme.secondaryText
        }

        // Scrollable marker rows
        Flickable {
            visible: popup.markers && popup.markers.length > 0
            width: parent.width
            height: visible ? Math.min(popup.markers.length * 44, 260) : 0
            contentWidth: width
            contentHeight: rowsCol.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: rowsCol
                width: parent.width
                leftPadding: 7; rightPadding: 7
                spacing: 3

                Repeater {
                    model: popup.markers || []
                    delegate: Rectangle {
                        id: rowItem
                        required property var modelData
                        width: rowsCol.width - 14
                        height: 41
                        radius: 8
                        color: Qt.alpha(theme.chrome, rowMa.containsMouse || delMa.containsMouse ? 0.07 : 0)

                        Row {
                            anchors.left: parent.left
                            anchors.leftMargin: 10
                            anchors.right: delBtn.left
                            anchors.rightMargin: 4
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 8

                            AppLineIcon {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 13; height: 13
                                kind: "bookmark"
                                color: theme.amberInk
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                width: Math.max(parent.width - 104, 40)
                                elide: Text.ElideRight
                                text: rowItem.modelData.label || ""
                                font.family: theme.fontFamily
                                font.pointSize: 9
                                font.weight: Font.Medium
                                color: theme.primaryText
                            }
                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                height: 22
                                width: tsText.implicitWidth + 14
                                radius: 5
                                color: Qt.alpha(theme.chrome, 0.04)
                                Text {
                                    id: tsText
                                    anchors.centerIn: parent
                                    text: rowItem.modelData.timestamp || ""
                                    font.family: "Consolas"
                                    font.pointSize: 8.25
                                    font.weight: Font.Medium
                                    color: theme.secondaryText
                                }
                            }
                            AppLineIcon {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 10; height: 10
                                kind: "chevron"
                                color: theme.tertiaryText
                            }
                        }

                        MouseArea {
                            id: rowMa
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            anchors.right: delBtn.left
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                popup.close()
                                popup.seekRequested(rowItem.modelData.id)
                            }
                        }

                        Item {
                            id: delBtn
                            width: 26; height: 30
                            anchors.right: parent.right
                            anchors.rightMargin: 5
                            anchors.verticalCenter: parent.verticalCenter
                            AppLineIcon {
                                anchors.centerIn: parent
                                width: 12; height: 12
                                kind: "trash"
                                color: Qt.alpha(theme.chrome, delMa.containsMouse ? 0.72 : (rowMa.containsMouse ? 0.45 : 0.25))
                            }
                            MouseArea {
                                id: delMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: popup.removeRequested(rowItem.modelData.id)
                            }
                        }
                    }
                }
            }
        }

        // Divider + footer hint
        Rectangle {
            width: parent.width - 32
            x: 16
            height: 1
            color: theme.hairline
        }
        Text {
            leftPadding: 16; rightPadding: 16; topPadding: 10; bottomPadding: 11
            text: qsTr("点击定位 · 点删除图标移除")
            font.family: theme.fontFamily
            font.pointSize: 7.75
            color: theme.tertiaryText
        }
    }
}
