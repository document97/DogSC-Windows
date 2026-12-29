import QtQuick
import QtQuick.Controls
import QtQuick.Window
import DogSC

// Compact Mono-themed floating update offer card.
// Shown on startup / daily check when an update is available and the user is
// neither recording nor exporting; never interrupts active work.
Window {
    id: root
    readonly property bool hasSettings: typeof settings !== "undefined" && settings !== null
    readonly property bool downloading: hasSettings && settings.downloadingUpdate
    readonly property bool downloaded: hasSettings && settings.downloadedUpdatePath.length > 0
    readonly property string notesText: hasSettings && settings.updateReleaseNotes.length > 0
                                        ? settings.updateReleaseNotes
                                        : qsTr("包含稳定性修复与性能优化。")

    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.NoDropShadowWindowHint
    color: "transparent"
    title: qsTr("发现新版本")
    visible: hasSettings && settings.updateOfferVisible
    width: 348
    height: Math.min(440, Math.max(180, cardCol.implicitHeight + 32))

    onVisibleChanged: {
        if (visible) {
            x = Math.max(16, Screen.desktopAvailableWidth - width - 24)
            y = Math.max(16, Screen.desktopAvailableHeight - height - 24)
            raise()
        }
    }

    Rectangle {
        id: card
        anchors.fill: parent
        radius: 14
        color: theme.panelSurface
        border.width: 1
        border.color: Qt.alpha(theme.chrome, 0.16)

        Column {
            id: cardCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 16
            spacing: 12

            // Header row
            Row {
                width: parent.width
                spacing: 8

                Rectangle {
                    width: 28; height: 28; radius: 8
                    color: Qt.alpha(theme.platinumAccent, 0.16)
                    border.width: 1
                    border.color: Qt.alpha(theme.platinumAccent, 0.35)
                    AppLineIcon {
                        anchors.centerIn: parent
                        width: 14; height: 14
                        kind: "sparkle"
                        color: theme.platinumAccent
                    }
                }

                Column {
                    width: parent.width - 36
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 2

                    Row {
                        spacing: 6
                        Text {
                            text: qsTr("发现新版本")
                            font.family: theme.fontFamily
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            color: theme.primaryText
                        }
                        Rectangle {
                            visible: root.hasSettings && settings.latestVersion.length > 0
                            height: 18
                            width: verTxt.implicitWidth + 10
                            radius: 9
                            anchors.verticalCenter: parent.verticalCenter
                            color: Qt.alpha(theme.platinumAccent, 0.18)
                            Text {
                                id: verTxt
                                anchors.centerIn: parent
                                text: root.hasSettings ? settings.latestVersion : ""
                                font.family: theme.fontFamily
                                font.pixelSize: 10
                                font.weight: Font.DemiBold
                                color: theme.platinumAccent
                            }
                        }
                    }

                    Text {
                        width: parent.width
                        text: root.hasSettings ? settings.updateStatusText : ""
                        font.family: theme.fontFamily
                        font.pixelSize: 11
                        color: theme.secondaryText
                        elide: Text.ElideRight
                    }
                }
            }

            // Scrollable release notes box
            Rectangle {
                width: parent.width
                height: Math.min(168, Math.max(48, notesBody.implicitHeight + 16))
                radius: 8
                color: theme.panelRaised
                border.width: 1
                border.color: theme.hairline

                Flickable {
                    id: notesFlick
                    anchors.fill: parent
                    anchors.margins: 8
                    clip: true
                    contentWidth: width
                    contentHeight: notesBody.implicitHeight
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; width: 4 }

                    Text {
                        id: notesBody
                        width: notesFlick.width
                        text: root.notesText
                        font.family: theme.fontFamily
                        font.pixelSize: 11
                        color: theme.secondaryText
                        wrapMode: Text.WordWrap
                        lineHeight: 1.35
                    }
                }
            }

            // Synced download progress block
            Column {
                visible: root.downloading || root.downloaded
                width: parent.width
                spacing: 6

                Row {
                    width: parent.width
                    spacing: 8
                    ActivityRing {
                        visible: root.downloading
                        size: 14
                        anchors.verticalCenter: parent.verticalCenter
                        indeterminate: true
                        color: theme.platinumAccent
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.downloaded ? qsTr("安装包已下载完成") : qsTr("正在下载更新…")
                        font.family: theme.fontFamily
                        font.pixelSize: 11
                        color: theme.primaryText
                    }
                    Item { width: Math.max(4, parent.width - 170); height: 1 }
                    Text {
                        objectName: "update.offer.percent"
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.hasSettings ? settings.updateDownloadPercentText : "0%"
                        font.family: theme.fontFamily
                        font.pixelSize: 11
                        font.weight: Font.DemiBold
                        color: theme.platinumAccent
                    }
                }

                Rectangle {
                    width: parent.width
                    height: 4
                    radius: 2
                    color: Qt.alpha(theme.chrome, 0.14)
                    Rectangle {
                        width: parent.width * (root.hasSettings ? Math.max(0, Math.min(1, settings.updateDownloadProgress)) : 0)
                        height: parent.height
                        radius: 2
                        color: theme.platinumAccent
                    }
                }
            }

            // Download error message if any
            Text {
                visible: root.hasSettings && settings.updateDownloadError.length > 0
                width: parent.width
                text: root.hasSettings ? settings.updateDownloadError : ""
                font.family: theme.fontFamily
                font.pixelSize: 11
                color: theme.recording
                wrapMode: Text.WordWrap
            }

            // Footer actions
            Row {
                width: parent.width
                spacing: 8
                layoutDirection: Qt.RightToLeft

                Rectangle {
                    objectName: "update.offer.accept"
                    height: 30
                    width: Math.max(88, acceptTxt.implicitWidth + 22)
                    radius: 8
                    color: root.downloading
                           ? Qt.alpha(theme.platinumAccent, 0.28)
                           : (acceptMa.containsMouse ? Qt.lighter(theme.platinumAccent, 1.08) : theme.platinumAccent)
                    Text {
                        id: acceptTxt
                        anchors.centerIn: parent
                        text: root.downloaded
                              ? qsTr("立即安装")
                              : (root.downloading ? qsTr("下载中…") : qsTr("立即更新"))
                        font.family: theme.fontFamily
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                        color: "#0B0D12"
                    }
                    MouseArea {
                        id: acceptMa
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: !root.downloading
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: if (root.hasSettings) settings.acceptUpdateOffer()
                    }
                }

                Rectangle {
                    objectName: "update.offer.later"
                    height: 30
                    width: Math.max(68, laterTxt.implicitWidth + 20)
                    radius: 8
                    color: laterMa.containsMouse ? Qt.alpha(theme.chrome, 0.14) : Qt.alpha(theme.chrome, 0.08)
                    border.width: 1
                    border.color: Qt.alpha(theme.chrome, 0.14)
                    Text {
                        id: laterTxt
                        anchors.centerIn: parent
                        text: qsTr("稍后")
                        font.family: theme.fontFamily
                        font.pixelSize: 12
                        color: theme.primaryText
                    }
                    MouseArea {
                        id: laterMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: if (root.hasSettings) settings.dismissUpdateOffer()
                    }
                }
            }
        }
    }
}
