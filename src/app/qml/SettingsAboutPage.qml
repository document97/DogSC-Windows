import QtQuick
import DogSC

Column {
    id: page
    leftPadding: 6
    rightPadding: 6
    bottomPadding: 6
    readonly property real innerWidth: width - 12
    property bool heroArrived: false
    signal supportRequested()
    Component.onCompleted: heroTimer.start()
    Timer { id: heroTimer; interval: 140; onTriggered: page.heroArrived = true }

    Column {
        width: page.innerWidth
        topPadding: 24
        bottomPadding: 22
        spacing: 12
        Image {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 76; height: 76
            source: "image://dogsc/appicon"
            sourceSize: Qt.size(152, 152)
            readonly property bool settled: page.heroArrived || theme.reducesMotion
            scale: settled ? 1 : 0.84
            transform: Translate { y: page.heroArrived || theme.reducesMotion ? 0 : 6 }
            Behavior on scale { NumberAnimation { duration: 450; easing.type: Easing.OutBack } }
            Accessible.ignored: true
        }
        Column {
            width: parent.width
            spacing: 5
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "DogSC"
                font.pointSize: 15.75
                font.weight: Font.DemiBold
                color: theme.ink
            }
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("丝滑、优雅的高性能屏幕录制工具")
                font.pointSize: 9
                color: theme.muted
                wrapMode: Text.Wrap
            }
        }
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: version.implicitWidth + 20
            height: 22
            radius: 11
            color: Qt.alpha(theme.chrome, 0.06)
            Text {
                id: version
                anchors.centerIn: parent
                text: settings.versionDescription
                font.pointSize: 7.875
                font.weight: Font.DemiBold
                color: theme.muted
            }
        }
    }
    Row {
        width: page.innerWidth
        spacing: 8
        SettingsLinkTile {
            width: (page.innerWidth - 8) / 2
            icon: "code"
            title: "开源仓库 (GitHub)"
            onClicked: Qt.openUrlExternally(appLinks.source)
        }
        SettingsLinkTile {
            width: (page.innerWidth - 8) / 2
            icon: "feedback"
            title: "反馈与建议"
            onClicked: Qt.openUrlExternally(appLinks.feedback)
        }
    }
    Item { width: 1; height: 8 }
    SettingsTile {
        width: page.innerWidth
        height: 56
        AppLineIcon {
            id: refreshIcon
            x: 14
            anchors.verticalCenter: parent.verticalCenter
            width: 18; height: 18
            kind: "refresh"
            color: theme.muted
        }
        Text {
            anchors.left: refreshIcon.right
            anchors.leftMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("自动检查更新")
            font.pointSize: 9.375
            font.weight: Font.DemiBold
            color: theme.ink
        }
        Row {
            anchors.right: parent.right
            anchors.rightMargin: 14
            anchors.verticalCenter: parent.verticalCenter
            spacing: 12
            SettingsPillButton {
                id: checkButton
                objectName: "settings.about.check-updates"
                anchors.verticalCenter: parent.verticalCenter
                compact: true
                text: settings.checkingUpdates ? qsTr("检查中…") : qsTr("检查更新")
                enabled: !settings.checkingUpdates
                Accessible.description: qsTr("从 GitHub Release 检查 DogSC 新版本")
                onClicked: settings.checkForUpdates()
                ToolTipText {
                    hovered: checkHover.hovered
                    text: settings.updateAvailability
                }
                HoverHandler { id: checkHover }
            }
            SettingsToggle {
                objectName: "settings.about.auto-updates"
                anchors.verticalCenter: parent.verticalCenter
                accessibleName: "自动检查更新"
                checked: settings.autoCheckUpdates
                enabled: true
                onToggled: checked => settings.autoCheckUpdates = checked
            }
        }
    }
    Item { visible: settings.updateStatusText.length > 0; width: 1; height: 8 }
    Rectangle {
        visible: settings.updateStatusText.length > 0
        width: page.innerWidth
        height: updCol.implicitHeight + 20
        radius: 14
        color: settings.updateAvailable ? Qt.alpha(theme.platinumAccent, 0.12) : Qt.alpha(theme.chrome, 0.045)
        border.width: 1
        border.color: settings.updateAvailable ? Qt.alpha(theme.platinumAccent, 0.45) : Qt.alpha(theme.chrome, 0.08)
        Column {
            id: updCol
            x: 14; y: 10
            width: parent.width - 28
            spacing: 6
            Item {
                width: parent.width; height: 24
                Text {
                    anchors.left: parent.left
                    anchors.right: dlBtn.visible ? dlBtn.left : parent.right
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: settings.updateStatusText
                    font.pointSize: 8.75
                    font.weight: Font.DemiBold
                    color: settings.updateAvailable ? theme.platinumAccent : theme.ink
                    elide: Text.ElideRight
                }
                SettingsPillButton {
                    id: dlBtn
                    visible: settings.updateAvailable
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    compact: true
                    text: qsTr("前往下载")
                    onClicked: settings.openUpdateDownload()
                }
            }
            Text {
                visible: settings.updateAvailable && settings.updateReleaseNotes.length > 0
                width: parent.width
                text: settings.updateReleaseNotes
                font.pointSize: 8
                color: theme.muted
                wrapMode: Text.WordWrap
                maximumLineCount: 4
                elide: Text.ElideRight
            }
        }
    }
}
