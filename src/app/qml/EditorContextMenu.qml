import QtQuick
import QtQuick.Controls
import DogSC

// Unified Mono-themed context menu replacing all raw Qt Quick Controls Menu popups.
// Supports viewport edge clamping, dynamic item filtering, separator collapsing,
// optional AppLineIcon, checkmarks, right-aligned shortcut hints, and danger styling.
Popup {
    id: root

    property var items: []
    property var normalizedItems: []
    property int minMenuWidth: 168
    property int maxMenuWidth: 280

    modal: false
    focus: true
    padding: 4
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    function normalizeItems(rawItems) {
        const out = []
        if (!rawItems || !rawItems.length) return out
        for (let i = 0; i < rawItems.length; ++i) {
            const it = rawItems[i]
            if (!it) continue
            if (it.visible === false) continue
            if (it.separator) {
                if (out.length === 0 || out[out.length - 1].separator) continue
                out.push({ separator: true })
            } else {
                out.push(it)
            }
        }
        while (out.length > 0 && out[out.length - 1].separator)
            out.pop()
        return out
    }

    function computeDesiredHeight(list) {
        let h = padding * 2
        for (let i = 0; i < list.length; ++i) {
            h += list[i].separator ? 9 : 28
            if (i > 0) h += 2
        }
        return Math.max(36, h)
    }

    function computeDesiredWidth(list) {
        let maxChars = 10
        for (let i = 0; i < list.length; ++i) {
            const it = list[i]
            if (it.separator) continue
            const tLen = (it.text || "").length
            const sLen = (it.shortcut || "").length
            const est = tLen * 11 + (sLen > 0 ? sLen * 7 + 22 : 0) + (it.icon || it.checked ? 24 : 0) + 28
            if (est > maxChars) maxChars = est
        }
        return Math.max(minMenuWidth, Math.min(maxMenuWidth, maxChars))
    }

    function clampAndOpen(targetX, targetY) {
        const hostW = parent ? parent.width : 1280
        const hostH = parent ? parent.height : 720
        const w = Math.max(implicitWidth, computeDesiredWidth(normalizedItems))
        const h = computeDesiredHeight(normalizedItems)
        width = w
        x = Math.max(6, Math.min(Math.round(targetX), Math.max(6, Math.round(hostW - w - 6))))
        y = Math.max(6, Math.min(Math.round(targetY), Math.max(6, Math.round(hostH - h - 6))))
        open()
    }

    function popupAt(anchorItem, localX, localY, menuItems) {
        items = menuItems || []
        normalizedItems = normalizeItems(items)
        if (normalizedItems.length === 0) {
            close()
            return
        }
        let pt = { x: localX, y: localY }
        if (anchorItem && parent)
            pt = anchorItem.mapToItem(parent, localX, localY)
        clampAndOpen(pt.x, pt.y)
    }

    function openBelow(anchorItem, menuItems) {
        items = menuItems || []
        normalizedItems = normalizeItems(items)
        if (normalizedItems.length === 0) {
            close()
            return
        }
        let pt = { x: 0, y: 0 }
        if (anchorItem && parent)
            pt = anchorItem.mapToItem(parent, 0, anchorItem.height + 4)
        clampAndOpen(pt.x, pt.y)
    }

    enter: Transition {
        NumberAnimation {
            property: "opacity"
            from: 0.0; to: 1.0
            duration: theme.reducesMotion ? 0 : 110
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            property: "scale"
            from: theme.reducesMotion ? 1.0 : 0.96; to: 1.0
            duration: theme.reducesMotion ? 0 : 110
            easing.type: Easing.OutCubic
        }
    }

    exit: Transition {
        NumberAnimation {
            property: "opacity"
            from: 1.0; to: 0.0
            duration: theme.reducesMotion ? 0 : 80
            easing.type: Easing.InCubic
        }
    }

    background: Rectangle {
        radius: 10
        color: theme.panelSurface
        border.width: 1
        border.color: Qt.alpha(theme.chrome, 0.16)
    }

    contentItem: Column {
        id: menuCol
        spacing: 2
        width: Math.max(root.minMenuWidth - root.padding * 2, root.width - root.padding * 2)

        Repeater {
            model: root.normalizedItems

            delegate: Item {
                id: rowHost
                required property var modelData
                readonly property bool isSep: Boolean(modelData.separator)
                readonly property bool isEnabled: modelData.enabled !== false
                readonly property bool isDanger: Boolean(modelData.danger)
                readonly property bool isChecked: Boolean(modelData.checked)
                readonly property string iconKind: modelData.icon || ""
                readonly property string shortcutText: modelData.shortcut || ""

                width: menuCol.width
                height: isSep ? 9 : 28

                Rectangle {
                    visible: rowHost.isSep
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: 6
                    anchors.rightMargin: 6
                    height: 1
                    color: theme.hairline
                }

                Rectangle {
                    visible: !rowHost.isSep
                    anchors.fill: parent
                    radius: 6
                    color: {
                        if (!rowHost.isEnabled) return "transparent"
                        if (rowMa.pressed) {
                            return rowHost.isDanger
                                   ? Qt.alpha(theme.recording, 0.22)
                                   : Qt.alpha(theme.chrome, 0.18)
                        }
                        if (rowMa.containsMouse) {
                            return rowHost.isDanger
                                   ? Qt.alpha(theme.recording, 0.14)
                                   : Qt.alpha(theme.chrome, 0.11)
                        }
                        return "transparent"
                    }
                    opacity: rowHost.isEnabled ? 1.0 : 0.42

                    Row {
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        spacing: 7

                        Item {
                            visible: rowHost.iconKind.length > 0 || rowHost.isChecked
                            width: 14; height: 14
                            anchors.verticalCenter: parent.verticalCenter

                            AppLineIcon {
                                visible: rowHost.iconKind.length > 0 && !rowHost.isChecked
                                anchors.centerIn: parent
                                width: 13; height: 13
                                kind: rowHost.iconKind
                                color: rowHost.isDanger ? theme.recording : theme.secondaryText
                            }
                            Text {
                                visible: rowHost.isChecked
                                anchors.centerIn: parent
                                text: "✓"
                                font.family: theme.fontFamily
                                font.pixelSize: 11
                                font.weight: Font.Bold
                                color: theme.platinumAccent
                            }
                        }

                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.max(40, parent.width
                                                - ((rowHost.iconKind.length > 0 || rowHost.isChecked) ? 21 : 0)
                                                - (shortcutLbl.visible ? shortcutLbl.implicitWidth + 10 : 0))
                            text: rowHost.modelData.text || ""
                            font.family: theme.fontFamily
                            font.pixelSize: 12
                            font.weight: rowHost.isChecked ? Font.Medium : Font.Normal
                            color: rowHost.isDanger ? theme.recording : theme.primaryText
                            elide: Text.ElideRight
                        }

                        Text {
                            id: shortcutLbl
                            visible: rowHost.shortcutText.length > 0
                            anchors.verticalCenter: parent.verticalCenter
                            text: rowHost.shortcutText
                            font.family: theme.fontFamily
                            font.pixelSize: 10
                            color: theme.muted
                        }
                    }

                    MouseArea {
                        id: rowMa
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: rowHost.isEnabled
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: {
                            const fn = rowHost.modelData.action
                            root.close()
                            if (typeof fn === "function") fn()
                        }
                    }
                }
            }
        }
    }
}
