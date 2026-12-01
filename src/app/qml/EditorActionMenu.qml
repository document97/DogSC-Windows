import QtQuick
import QtQuick.Controls
import DogSC

// EditorActionMenu.swift: readable action card popup with eyebrow header,
// optional icon tiles, detail copy and trailing selection checkmark.
Popup {
    id: root
    property string title: ""
    property var items: []
    signal triggered(string actionId)

    padding: 8
    width: 288
    modal: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

    background: Rectangle {
        radius: 14
        color: theme.base
        border.width: 1
        border.color: theme.islandOutline
        Rectangle {
            anchors.fill: parent
            anchors.margins: 1
            radius: 13
            color: "transparent"
            border.width: 1
            border.color: Qt.alpha(theme.edgeTop, 0.35)
        }
    }

    contentItem: Column {
        width: root.availableWidth
        spacing: 4

        Text {
            visible: root.title.length > 0
            text: qsTr(root.title)
            font.family: theme.fontFamily
            font.pointSize: 8.25
            font.weight: Font.DemiBold
            font.letterSpacing: 0.5
            color: theme.popoverSecondaryText
            leftPadding: 12
            topPadding: 6
            bottomPadding: 4
        }

        Flickable {
            width: parent.width
            height: Math.min(listColumn.implicitHeight, 360)
            contentHeight: listColumn.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: listColumn
                width: parent.width
                spacing: 4

                Repeater {
                    model: root.items
                    delegate: Item {
                        id: rowItem
                        required property var modelData
                        readonly property bool isSeparator: modelData.separator === true
                        readonly property bool isEnabled: modelData.enabled !== false
                        readonly property bool isOn: modelData.isOn === true
                        readonly property bool hasDetail: (modelData.detail || "").length > 0
                        width: listColumn.width
                        height: isSeparator ? 7 : (hasDetail ? 52 : 36)

                        Rectangle {
                            visible: rowItem.isSeparator
                            anchors.verticalCenter: parent.verticalCenter
                            x: 10; width: parent.width - 20; height: 1
                            color: theme.hairline
                        }

                        Rectangle {
                            visible: !rowItem.isSeparator
                            anchors.fill: parent
                            radius: 10
                            color: Qt.alpha(theme.chrome,
                                            rowArea.pressed && rowItem.isEnabled ? 0.12
                                            : rowArea.containsMouse && rowItem.isEnabled ? 0.07
                                            : rowItem.isOn ? 0.045 : 0)
                            border.width: rowArea.containsMouse && rowItem.isEnabled ? 1 : 0
                            border.color: Qt.alpha(theme.chrome, 0.06)
                            Behavior on color { enabled: !theme.reducesMotion; ColorAnimation { duration: 140 } }
                        }

                        Row {
                            visible: !rowItem.isSeparator
                            anchors.fill: parent
                            anchors.leftMargin: 12 + (rowArea.containsMouse && rowItem.isEnabled && !theme.reducesMotion ? 2 : 0)
                            anchors.rightMargin: 12
                            spacing: 12
                            opacity: rowItem.isEnabled ? 1.0 : 0.35
                            Behavior on anchors.leftMargin { enabled: !theme.reducesMotion; NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }

                            Rectangle {
                                visible: (rowItem.modelData.icon || "").length > 0
                                width: 30; height: 30; radius: 8
                                anchors.verticalCenter: parent.verticalCenter
                                color: Qt.alpha(theme.chrome, 0.06)
                                AppLineIcon {
                                    anchors.centerIn: parent
                                    width: 15; height: 15
                                    kind: rowItem.modelData.icon || ""
                                    color: theme.ink
                                }
                            }

                            Column {
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width - ((rowItem.modelData.icon || "").length > 0 ? 42 : 0) - 24
                                spacing: 2
                                Text {
                                    width: parent.width
                                    text: qsTr(rowItem.modelData.title || "")
                                    font.family: theme.fontFamily
                                    font.pointSize: 9.75
                                    color: theme.ink
                                    elide: Text.ElideMiddle
                                }
                                Text {
                                    visible: rowItem.hasDetail
                                    width: parent.width
                                    text: qsTr(rowItem.modelData.detail || "")
                                    font.family: theme.fontFamily
                                    font.pointSize: 8.75
                                    color: theme.popoverSecondaryText
                                    elide: Text.ElideRight
                                }
                            }

                            AppLineIcon {
                                width: 15; height: 15
                                anchors.verticalCenter: parent.verticalCenter
                                visible: rowItem.isOn
                                kind: "check"
                                color: theme.platinumAccent
                            }
                        }

                        MouseArea {
                            id: rowArea
                            anchors.fill: parent
                            enabled: !rowItem.isSeparator && rowItem.isEnabled
                            hoverEnabled: true
                            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                            onClicked: {
                                root.close()
                                root.triggered(rowItem.modelData.id || "")
                            }
                        }
                    }
                }
            }
        }
    }
}
