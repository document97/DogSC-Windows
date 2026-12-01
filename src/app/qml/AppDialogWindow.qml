import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Window
import DogSC

// Presents dialogs.current as the original's card; Return chooses the
// default action, Escape the cancel action.
Window {
    id: window
    readonly property var dialog: dialogs.current
    readonly property bool compact: dialog.layout !== undefined && dialog.layout !== "standard"
    readonly property bool recordingDecision: dialog.layout === "recordingDecision"
    readonly property real inset: compact ? 20 : 22
    visible: dialogs.active
    title: dialog.title ? qsTr(dialog.title) : "DogSC"
    flags: Qt.Dialog | Qt.FramelessWindowHint
    modality: Qt.ApplicationModal
    color: "transparent"
    width: 360 + 24
    height: card.implicitHeight + 24
    onVisibleChanged: if (visible) {
        input.text = dialog.input || ""
        const area = screen ? Qt.rect(screen.virtualX, screen.virtualY, screen.desktopAvailableWidth, screen.desktopAvailableHeight)
                            : Qt.rect(0, 0, 1280, 800)
        x = area.x + (area.width - width) / 2
        y = area.y + (area.height - height) / 3
        requestActivate()
        if (dialog.hasInput) input.forceActiveFocus()
        else card.forceActiveFocus()
    }
    onDialogChanged: input.text = dialog.input || ""

    Rectangle {
        id: card
        objectName: "app.dialog.card"
        x: 12; y: 12
        width: 360
        implicitHeight: information.implicitHeight + actionsColumn.implicitHeight + window.inset + (window.compact ? 18 : 22)
                        + (window.recordingDecision ? 16 : window.inset)
        height: implicitHeight
        radius: 28
        color: theme.base
        border.width: 0.75
        border.color: Qt.alpha(theme.chrome, 0.1)
        focus: true
        Accessible.role: Accessible.Dialog
        Accessible.name: qsTr(window.dialog.title || "")
        Keys.onEscapePressed: dialogs.cancel(input.text)
        Keys.onReturnPressed: dialogs.chooseDefault(input.text)

        Column {
            id: information
            x: window.inset
            y: window.inset
            width: card.width - 2 * window.inset
            Image {
                visible: !!window.dialog.showsAppIcon
                width: 44; height: visible ? 44 : 0
                source: "image://dogsc/appicon"
                sourceSize: Qt.size(88, 88)
            }
            Item { width: 1; height: window.dialog.showsAppIcon ? 12 : 0 }
            Row {
                width: parent.width
                spacing: 12
                SettingsCircleButton {
                    visible: window.recordingDecision && window.dialog.cancelActionID
                    width: 26; height: 26
                    icon: "arrowLeft"
                    iconColor: theme.ink
                    toolTip: qsTr("返回录制结果")
                    onClicked: dialogs.cancel(input.text)
                }
                Text {
                    width: parent.width - (window.compact && window.dialog.cancelActionID ? 38 : 0)
                    text: qsTr(window.dialog.title || "")
                    font.pixelSize: window.compact ? 16 : 17
                    font.weight: Font.DemiBold
                    color: theme.ink
                    wrapMode: Text.Wrap
                    anchors.verticalCenter: parent.verticalCenter
                }
                SettingsCircleButton {
                    visible: window.dialog.layout === "projectDecision" && window.dialog.cancelActionID
                    width: 26; height: 26
                    icon: "close"
                    iconColor: theme.ink
                    toolTip: qsTr("取消关闭项目")
                    onClicked: dialogs.cancel(input.text)
                }
            }
            Item { width: 1; height: 8 }
            Flickable {
                width: parent.width
                height: Math.min(message.implicitHeight, 180)
                contentHeight: message.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                TextEdit {
                    id: message
                    width: parent.width
                    text: qsTr(window.dialog.message || "")
                    readOnly: true
                    selectByMouse: true
                    wrapMode: Text.Wrap
                    font.pixelSize: window.compact ? 12 : 13
                    color: theme.muted
                }
            }
            Text {
                visible: !!window.dialog.itemTitle
                width: parent.width
                topPadding: window.compact ? 10 : 12
                text: window.dialog.itemTitle || ""
                font.pixelSize: window.compact ? 12 : 13
                font.weight: Font.Medium
                color: window.compact ? theme.muted : theme.ink
                elide: Text.ElideMiddle
                maximumLineCount: window.compact ? 1 : 2
                wrapMode: Text.Wrap
            }
            Item { width: 1; height: window.dialog.hasInput ? 16 : 0 }
            TextField {
                id: input
                objectName: "app.dialog.input"
                visible: !!window.dialog.hasInput
                width: parent.width
                height: visible ? 40 : 0
                placeholderText: qsTr(window.dialog.inputPlaceholder || "")
                font.pointSize: 10.5
                color: theme.ink
                leftPadding: 14
                rightPadding: 14
                background: Rectangle { radius: 20; color: Qt.alpha(theme.chrome, input.activeFocus ? 0.09 : 0.06) }
                onAccepted: dialogs.chooseDefault(text)
                Keys.onEscapePressed: dialogs.cancel(text)
            }
        }
        Grid {
            id: actionsColumn
            x: window.recordingDecision ? 16 : window.inset
            y: information.y + information.implicitHeight + (window.compact ? 18 : 22)
            width: card.width - 2 * x
            columns: window.dialog.stacked ? 1 : Math.max(1, (window.dialog.actions || []).length)
            spacing: 8
            Repeater {
                model: window.dialog.actions || []
                delegate: Item {
                    id: action
                    required property var modelData
                    readonly property bool enabledNow: !modelData.requiresInput || input.text.trim().length > 0
                    readonly property bool primary: modelData.role === "primary"
                    readonly property bool destructive: modelData.role === "destructive"
                    objectName: "app.dialog.action." + modelData.id
                    width: window.dialog.stacked ? actionsColumn.width
                                                 : (actionsColumn.width - (actionsColumn.columns - 1) * 8) / actionsColumn.columns
                    height: 40
                    opacity: enabledNow ? 1 : 0.38
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr(modelData.title)
                    Keys.onSpacePressed: if (enabledNow) dialogs.choose(modelData.id, input.text)
                    scale: area.pressed && enabledNow && !theme.reducesMotion ? 0.97 : 1
                    Behavior on scale { NumberAnimation { duration: 120 } }
                    Rectangle {
                        anchors.fill: parent
                        radius: 20
                        color: action.primary ? theme.primaryFill
                             : action.destructive ? Qt.alpha(theme.destructiveInk, 0.12)
                             : Qt.alpha(theme.chrome, 0.07)
                        Rectangle {
                            anchors.fill: parent
                            radius: 20
                            color: Qt.alpha(theme.chrome, action.enabledNow && (area.containsMouse || area.pressed) ? 0.07 : 0)
                        }
                    }
                    Text {
                        anchors.centerIn: parent
                        width: parent.width - 28
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight
                        text: qsTr(action.modelData.title)
                        font.pointSize: 9.75
                        font.weight: Font.DemiBold
                        color: action.primary ? theme.onPrimary : action.destructive ? theme.destructiveInk : theme.ink
                    }
                    FocusRing { shown: action.activeFocus }
                    MouseArea {
                        id: area
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: action.enabledNow
                        cursorShape: Qt.PointingHandCursor
                        onClicked: dialogs.choose(action.modelData.id, input.text)
                    }
                }
            }
        }
    }
}
