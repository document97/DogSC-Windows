import QtQuick
import QtQuick.Window
import DogSC

// The settings window: a navigation island over one page island whose
// height follows the page, within the screen's room.
Window {
    id: window
    readonly property real contentWidth: 560
    readonly property real maximumContentHeight: Math.min(640, Math.max((screen ? screen.desktopAvailableHeight : 740) - 100, 420))
    readonly property real topInset: maximumContentHeight < 520 ? 34 : 44
    readonly property real chromeHeight: topInset + 56 + 18 + 30
    readonly property var sections: [
        { id: "general", label: "通用", icon: "settings" },
        { id: "editor", label: "编辑器", icon: "sliders" },
        { id: "recording", label: "录制", icon: "record" },
        { id: "shortcuts", label: "快捷键", icon: "keyboard" },
        { id: "ai", label: "AI", icon: "sparkle" },
        { id: "permissions", label: "权限", icon: "shield" },
        { id: "about", label: "关于", icon: "info" }
    ]
    property string hoveredSection
    property real pageHeight: 0
    readonly property real islandHeight: Math.min(pageHeight + 16, Math.max(160, maximumContentHeight - chromeHeight))

    title: "DogSC " + qsTr("设置")
    width: contentWidth
    minimumWidth: contentWidth
    maximumWidth: contentWidth
    height: pageHeight > 0 ? chromeHeight + islandHeight : 540
    minimumHeight: 240
    maximumHeight: maximumContentHeight
    color: theme.canvas
    flags: Qt.Window | Qt.WindowTitleHint | Qt.WindowCloseButtonHint | Qt.WindowMinimizeButtonHint
    Behavior on height { enabled: !theme.reducesMotion && window.visible; NumberAnimation { duration: 210; easing.type: Easing.OutCubic } }

    property bool restoringScroll: false
    function restoreSectionScroll() {
        restoringScroll = true
        const saved = settings.sectionScrollY(settings.section)
        const maxY = Math.max(0, pages.contentHeight - pages.height)
        pages.contentY = Math.max(0, Math.min(saved, maxY))
        restoringScroll = false
    }

    function show(section) {
        if (section)
            settings.section = section
        if (!visible) {
            const area = screen ? Qt.rect(screen.virtualX, screen.virtualY, screen.desktopAvailableWidth, screen.desktopAvailableHeight)
                                : Qt.rect(0, 0, 1280, 800)
            x = area.x + (area.width - width) / 2
            y = area.y + (area.height - 540) / 2
        }
        visible = true
        if (visibility === Window.Minimized)
            showNormal()
        raise()
        requestActivate()
        Qt.callLater(window.restoreSectionScroll)
        language.refreshFromPreferences()
        settings.refreshPermissions()
    }
    onVisibleChanged: {
        settings.settingsWindowOpen = visible
        if (visible) {
            raise()
            requestActivate()
        }
    }
    onActiveChanged: if (active) { language.refreshFromPreferences(); settings.refreshPermissions() }

    Shortcut { sequence: "Esc"; onActivated: supportOverlay.visible ? supportOverlay.visible = false : window.close() }
    Shortcut { sequences: [StandardKey.Close]; onActivated: window.close() }

    // Navigation island.
    Rectangle {
        id: navigation
        anchors.horizontalCenter: parent.horizontalCenter
        y: window.topInset
        height: 56
        width: navRow.implicitWidth + 12
        radius: 28
        color: theme.base
        border.width: 1
        border.color: theme.edgeBottom
        Row {
            id: navRow
            x: 6
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Repeater {
                model: window.sections
                delegate: Item {
                    id: tab
                    required property var modelData
                    readonly property bool isSelected: settings.section === modelData.id
                    readonly property bool hovered: window.hoveredSection === modelData.id
                    objectName: "settings.section." + modelData.id
                    width: isSelected ? tabContent.implicitWidth + 30 : 44
                    height: 44
                    activeFocusOnTab: true
                    Accessible.role: Accessible.PageTab
                    Accessible.name: qsTr(modelData.label)
                    Accessible.selected: isSelected
                    Keys.onSpacePressed: settings.section = modelData.id
                    Keys.onReturnPressed: settings.section = modelData.id
                    Behavior on width { enabled: !theme.reducesMotion; NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
                    Rectangle {
                        anchors.fill: parent
                        radius: height / 2
                        color: tab.isSelected ? theme.selection : tab.hovered ? Qt.alpha(theme.chrome, 0.045) : "transparent"
                        Behavior on color { ColorAnimation { duration: 130 } }
                    }
                    Row {
                        id: tabContent
                        anchors.centerIn: parent
                        spacing: 7
                        AppLineIcon {
                            width: 17; height: 17
                            anchors.verticalCenter: parent.verticalCenter
                            kind: tab.modelData.icon
                            color: tab.isSelected || tab.hovered ? theme.ink : theme.muted
                            Rectangle {
                                visible: tab.modelData.id === "permissions" && !settings.requiredPermissionsReady
                                x: parent.width - 3; y: -2
                                width: 6; height: 6; radius: 3
                                color: theme.recording
                                border.width: 1.5
                                border.color: theme.base
                            }
                        }
                        Text {
                            visible: tab.isSelected
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr(tab.modelData.label)
                            font.pointSize: 9.75
                            font.weight: Font.DemiBold
                            color: theme.ink
                            opacity: tab.isSelected ? 1 : 0
                            Behavior on opacity { NumberAnimation { duration: 240 } }
                        }
                    }
                    FocusRing { shown: tab.activeFocus }
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onContainsMouseChanged: window.hoveredSection = containsMouse ? tab.modelData.id
                                                : (window.hoveredSection === tab.modelData.id ? "" : window.hoveredSection)
                        onClicked: settings.section = tab.modelData.id
                    }
                    ToolTipText { hovered: window.hoveredSection === tab.modelData.id && !tab.isSelected; text: qsTr(tab.modelData.label) }
                }
            }
        }
    }

    // Page island.
    Rectangle {
        id: island
        anchors.horizontalCenter: parent.horizontalCenter
        y: window.topInset + 56 + 18
        width: 496
        height: Math.max(window.islandHeight, 1)
        radius: 26
        color: theme.base
        border.width: 1
        border.color: theme.edgeBottom
        clip: true
        opacity: window.pageHeight > 0 ? 1 : 0
        Behavior on height { enabled: !theme.reducesMotion; NumberAnimation { duration: 210; easing.type: Easing.OutCubic } }
        Flickable {
            id: pages
            anchors.fill: parent
            anchors.margins: 1
            contentWidth: width
            contentHeight: pageLoader.height + 16
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            onContentYChanged: {
                if (!window.restoringScroll && pageLoader.status === Loader.Ready)
                    settings.setSectionScrollY(settings.section, contentY)
            }
            Loader {
                id: pageLoader
                objectName: "settings.page"
                x: 8
                y: 8
                width: pages.width - 16
                onLoaded: {
                    item.width = Qt.binding(() => pageLoader.width)
                    Qt.callLater(window.restoreSectionScroll)
                }
                onHeightChanged: if (height > 0) window.pageHeight = height
                source: "Settings" + settings.section.charAt(0).toUpperCase() + settings.section.slice(1) + "Page.qml"
                opacity: status === Loader.Ready ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: 140 } }
                Connections {
                    target: pageLoader.item
                    ignoreUnknownSignals: true
                    function onSupportRequested() { supportOverlay.visible = true }
                }
            }
        }
    }
    Connections {
        target: settings
        function onSectionChanged() { Qt.callLater(window.restoreSectionScroll) }
    }

    // The appreciation sheet, over a dimmed window.
    Rectangle {
        id: supportOverlay
        visible: false
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, 0.35)
        MouseArea { anchors.fill: parent; onClicked: supportOverlay.visible = false }
        AppSupportSheet {
            anchors.centerIn: parent
            scale: Math.min(1, (window.width - 24) / width, (window.height - 24) / height)
            onDismissed: supportOverlay.visible = false
        }
    }
}
