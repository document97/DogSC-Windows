import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import DogSC

Column {
    id: page
    property bool isPlayingSound: false
    leftPadding: 6
    rightPadding: 6
    bottomPadding: 6
    readonly property real innerWidth: width - 12

    function playSound() {
        isPlayingSound = true
        settings.playSampleSound()
        bell.ring()
        ripple.start()
        soundReset.restart()
    }
    Timer { id: soundReset; interval: 800; onTriggered: page.isPlayingSound = false }

    FolderDialog {
        id: projectsDialog
        title: qsTr("选择项目自动保存位置")
        acceptLabel: qsTr("选择")
        currentFolder: "file:///" + settings.projectsFolder
        onAccepted: settings.chooseProjectsFolder(selectedFolder)
    }
    FolderDialog {
        id: exportDialog
        title: qsTr("选择成片导出位置")
        acceptLabel: qsTr("选择")
        currentFolder: "file:///" + settings.exportFolder
        onAccepted: settings.chooseExportFolder(selectedFolder)
    }

    SettingsCaption { key: "存储位置"; width: page.innerWidth }
    Row {
        width: page.innerWidth
        SettingsFolderTile {
            objectName: "settings.projects-folder"
            width: (page.innerWidth - 22) / 2
            title: "项目目录"
            path: settings.projectsFolder
            onReveal: settings.reveal(settings.projectsFolder)
            onChange: projectsDialog.open()
        }
        Item {
            width: 22
            height: 140
            Accessible.ignored: true
            Row {
                anchors.centerIn: parent
                Rectangle { width: 5; height: 1.5; radius: 1; color: theme.faint; anchors.verticalCenter: parent.verticalCenter }
                AppLineIcon { width: 10; height: 10; kind: "chevron"; color: theme.faint }
            }
        }
        SettingsFolderTile {
            objectName: "settings.export-folder"
            width: (page.innerWidth - 22) / 2
            exportKind: true
            title: "导出目录"
            path: settings.exportFolder
            onReveal: settings.reveal(settings.exportFolder)
            onChange: exportDialog.open()
        }
    }
    Text {
        visible: settings.fileLocationError.length > 0
        width: page.innerWidth
        leftPadding: 8
        rightPadding: 8
        topPadding: 8
        text: settings.fileLocationError
        font.pointSize: 8.25
        color: theme.destructiveInk
        wrapMode: Text.Wrap
    }

    SettingsCaption { key: "偏好"; width: page.innerWidth }
    Grid {
        width: page.innerWidth
        columns: 2
        columnSpacing: 8
        rowSpacing: 8
        SettingsPreferenceTile {
            width: (page.innerWidth - 8) / 2
            height: 124
            title: "界面语言"
            artwork: Component { AppLineIcon { width: 22; height: 22; kind: "globe"; color: theme.muted } }
            control: Component {
                Item {
                    id: languageButton
                    objectName: "settings.interface-language"
                    height: 26
                    activeFocusOnTab: true
                    Accessible.role: Accessible.ComboBox
                    Accessible.name: qsTr("界面语言")
                    Accessible.description: language.labels[language.selection]
                    Keys.onSpacePressed: languageMenu.open()
                    Rectangle {
                        anchors.fill: parent
                        radius: height / 2
                        color: theme.thumb
                        border.width: theme.dark ? 0 : 0.5
                        border.color: theme.thumbShadow
                    }
                    Text {
                        x: 11
                        width: parent.width - 34
                        anchors.verticalCenter: parent.verticalCenter
                        text: language.labels[language.selection]
                        font.pointSize: 9
                        font.weight: Font.Medium
                        color: theme.ink
                        elide: Text.ElideRight
                    }
                    Column {
                        anchors.right: parent.right
                        anchors.rightMargin: 11
                        anchors.verticalCenter: parent.verticalCenter
                        AppLineIcon { width: 8; height: 8; kind: "chevronUp"; color: theme.faint }
                        AppLineIcon { width: 8; height: 8; kind: "chevronDown"; color: theme.faint }
                    }
                    FocusRing { shown: languageButton.activeFocus }
                    MouseArea {
                        id: languageArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            const list = []
                            const labels = language.labels
                            for (let i = 0; i < labels.length; ++i) {
                                const idx = i
                                list.push({
                                    text: labels[idx],
                                    checked: idx === language.selection,
                                    action: function() { language.select(idx) }
                                })
                            }
                            languageMenu.openBelow(languageButton, list)
                        }
                    }
                    ToolTipText { hovered: languageArea.containsMouse; text: qsTr("切换后立即生效，无需重新打开 DogSC") }
                    EditorContextMenu {
                        id: languageMenu
                        parent: Overlay.overlay
                    }
                }
            }
        }
        SettingsPreferenceTile {
            width: (page.innerWidth - 8) / 2
            height: 124
            title: "导出完成提示音"
            artwork: Component {
                AppLineIcon {
                    id: bellIcon
                    width: 22; height: 22
                    kind: "bell"
                    color: settings.soundEnabled ? theme.muted : theme.faint
                    transformOrigin: Item.Top
                    Component.onCompleted: bell.target = bellIcon
                }
            }
            control: Component {
                Item {
                    height: 30
                    Item {
                        width: 30; height: 30
                        SettingsCircleButton {
                            anchors.fill: parent
                            icon: "speaker"
                            toolTip: qsTr("试听导出完成提示音")
                            iconColor: page.isPlayingSound ? theme.positiveInk : theme.ink
                            onClicked: page.playSound()
                        }
                        Rectangle {
                            id: rippleRing
                            anchors.centerIn: parent
                            width: 30; height: 30; radius: 15
                            color: "transparent"
                            border.width: 1.5
                            border.color: theme.positiveInk
                            opacity: 0
                            Component.onCompleted: ripple.target = rippleRing
                        }
                    }
                    SettingsToggle {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        checked: settings.soundEnabled
                        accessibleName: "导出完成提示音"
                        onToggled: checked => settings.soundEnabled = checked
                    }
                }
            }
        }
        SettingsPreferenceTile {
            width: (page.innerWidth - 8) / 2
            height: 124
            title: "防多开"
            artwork: Component {
                AppLineIcon {
                    width: 22; height: 22
                    kind: "shield"
                    color: settings.singleInstanceEnabled ? theme.muted : theme.faint
                }
            }
            control: Component {
                Item {
                    id: singleInstWrap
                    height: 30
                    Text {
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 52
                        text: settings.singleInstanceEnabled ? qsTr("重复启动时唤醒已有窗口") : qsTr("允许同时打开多个实例")
                        font.pointSize: 8
                        color: theme.muted
                        elide: Text.ElideRight
                    }
                    SettingsToggle {
                        objectName: "settings.single-instance"
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        checked: settings.singleInstanceEnabled
                        accessibleName: "防多开"
                        onToggled: checked => settings.singleInstanceEnabled = checked
                    }
                }
            }
        }
        SettingsPreferenceTile {
            width: (page.innerWidth - 8) / 2
            height: 124
            title: "首次使用引导"
            artwork: Component { AppLineIcon { width: 22; height: 22; kind: "sparkle"; color: theme.muted } }
            control: Component {
                SettingsPillButton {
                    objectName: "settings.first-launch-guide"
                    compact: true
                    text: qsTr("重新开始")
                    enabled: settings.guideAvailable
                    onClicked: settings.requestFirstLaunchGuide()
                }
            }
        }
    }

    // The bell swings when the sample plays; the ripple spreads from the button.
    SequentialAnimation {
        id: bell
        property Item target
        function ring() { if (target && !theme.reducesMotion) restart() }
        NumberAnimation { target: bell.target; property: "rotation"; to: 16; duration: 80 }
        NumberAnimation { target: bell.target; property: "rotation"; to: -13; duration: 120 }
        NumberAnimation { target: bell.target; property: "rotation"; to: 9; duration: 120 }
        NumberAnimation { target: bell.target; property: "rotation"; to: -5; duration: 120 }
        NumberAnimation { target: bell.target; property: "rotation"; to: 0; duration: 300; easing.type: Easing.OutBack }
    }
    ParallelAnimation {
        id: ripple
        property Item target
        NumberAnimation { target: ripple.target; property: "scale"; from: 1; to: theme.reducesMotion ? 1 : 1.6; duration: 700 }
        NumberAnimation { target: ripple.target; property: "opacity"; from: 0.8; to: 0; duration: 700 }
    }
}
