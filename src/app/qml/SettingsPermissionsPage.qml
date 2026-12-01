import QtQuick
import DogSC

Column {
    id: page
    leftPadding: 6
    rightPadding: 6
    bottomPadding: 6
    spacing: 8
    readonly property real innerWidth: width - 12

    Item { width: 1; height: 0 }
    SettingsPermissionSummary {
        width: page.innerWidth
        granted: settings.permissions.filter(p => p.status === "granted").length
        total: settings.permissions.length
        requiredReady: settings.requiredPermissionsReady
    }
    Grid {
        id: permissionGrid
        columns: Math.max(1, Math.min(3, settings.permissions.length))
        spacing: 8
        Repeater {
            model: settings.permissions
            delegate: SettingsTile {
                id: tile
                required property var modelData
                readonly property bool granted: modelData.status === "granted"
                readonly property bool missing: modelData.status === "missing"
                width: (page.innerWidth - 8 * (permissionGrid.columns - 1)) / permissionGrid.columns
                height: 132
                tint: missing && modelData.required ? theme.amberInk : "transparent"
                Accessible.role: Accessible.Grouping
                Accessible.name: qsTr(modelData.title)
                AppLineIcon {
                    x: 14; y: 14; width: 22; height: 22
                    kind: tile.modelData.icon
                    color: tile.granted ? theme.ink : theme.muted
                }
                Item {
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 14
                    width: 20; height: 20
                    Rectangle {
                        visible: tile.granted
                        anchors.fill: parent
                        radius: 10
                        color: theme.positiveInk
                        AppLineIcon { anchors.centerIn: parent; width: 12; height: 12; kind: "check"; color: "white" }
                    }
                    Rectangle {
                        visible: tile.modelData.status === "askLater"
                        anchors.fill: parent
                        radius: 10
                        color: "transparent"
                        border.width: 1.5
                        border.color: theme.faint
                    }
                    Text {
                        visible: tile.missing
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        text: tile.modelData.label
                        font.pointSize: 7.875
                        font.weight: Font.DemiBold
                        color: theme.destructiveInk
                    }
                }
                Column {
                    x: 14
                    width: tile.width - 28
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 14
                    spacing: 4
                    Row {
                        spacing: 6
                        Text {
                            text: qsTr(tile.modelData.title)
                            font.pointSize: 9.75
                            font.weight: Font.DemiBold
                            color: theme.ink
                        }
                        Rectangle {
                            visible: tile.modelData.required
                            anchors.verticalCenter: parent.verticalCenter
                            width: requiredText.implicitWidth + 10
                            height: 16
                            radius: 8
                            color: Qt.alpha(theme.chrome, 0.07)
                            Text {
                                id: requiredText
                                anchors.centerIn: parent
                                text: qsTr("必需")
                                font.pointSize: 7.125
                                font.weight: Font.DemiBold
                                color: theme.muted
                            }
                        }
                    }
                    Item {
                        width: parent.width
                        height: 26
                        Text {
                            visible: !tile.missing
                            anchors.verticalCenter: parent.verticalCenter
                            text: tile.granted ? qsTr("已授权") : tile.modelData.label
                            font.pointSize: 8.25
                            font.weight: Font.Medium
                            color: tile.granted ? theme.positiveInk : theme.faint
                        }
                        SettingsPillButton {
                            visible: tile.missing
                            prominent: true
                            compact: true
                            text: qsTr("前往授权")
                            Accessible.name: qsTr("前往授权：%@").replace("%@", qsTr(tile.modelData.title))
                            onClicked: settings.openPrivacySettings(tile.modelData.pane)
                        }
                    }
                }
            }
        }
    }
}
