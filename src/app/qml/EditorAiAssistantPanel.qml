import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import DogSC

// Collapsible in-editor AI Editing Assistant drawer: per-project persistent chat,
// interactive speech cut review, local Agent Bridge status + copy, and one-click undo.
Rectangle {
    id: root
    readonly property var ai: editor.aiAssistant
    property string activeTab: "chat"
    color: theme.base

    FileDialog {
        id: srtFileDialog
        title: qsTr("选择 SRT 字幕文件")
        nameFilters: [qsTr("字幕文件 (*.srt)")]
        onAccepted: ai.transcribeProjectSpeech(selectedFile.toString())
    }

    // Right hairline separator
    Rectangle {
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        width: 1
        color: theme.hairline
        z: 2
    }

    function submitInput() {
        const text = promptInput.text.trim()
        if (text.length === 0 || ai.busy)
            return
        promptInput.text = ""
        ai.sendPrompt(text)
    }

    Column {
        anchors.fill: parent
        anchors.rightMargin: 1
        spacing: 0

        // 1. Header
        Item {
            width: parent.width
            height: 44
            Row {
                anchors.left: parent.left
                anchors.leftMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                AppLineIcon {
                    width: 15; height: 15
                    anchors.verticalCenter: parent.verticalCenter
                    kind: "sparkle"
                    color: theme.platinumAccent
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("AI 剪辑助手")
                    font.family: theme.fontFamily
                    font.pointSize: 10
                    font.weight: Font.DemiBold
                    color: theme.primaryText
                }
            }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2

                Item {
                    width: 26; height: 26
                    Rectangle { anchors.fill: parent; radius: 13; color: Qt.alpha(theme.chrome, aiSetMa.containsMouse ? 0.08 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 13; height: 13; kind: "settings"; color: theme.secondaryText }
                    MouseArea {
                        id: aiSetMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                        onClicked: appShell.showSettings("ai")
                    }
                    ToolTipText { hovered: aiSetMa.containsMouse; text: qsTr("配置 AI 模型与接口") }
                }
                Item {
                    width: 26; height: 26
                    opacity: ai.messages.length > 0 ? 1.0 : 0.35
                    Rectangle { anchors.fill: parent; radius: 13; color: Qt.alpha(theme.chrome, aiClrMa.containsMouse ? 0.08 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 13; height: 13; kind: "trash"; color: theme.secondaryText }
                    MouseArea {
                        id: aiClrMa; anchors.fill: parent; hoverEnabled: true
                        enabled: ai.messages.length > 0
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: ai.clearConversation()
                    }
                    ToolTipText { hovered: aiClrMa.containsMouse && ai.messages.length > 0; text: qsTr("清空当前项目对话") }
                }
                Item {
                    width: 26; height: 26
                    Rectangle { anchors.fill: parent; radius: 13; color: Qt.alpha(theme.chrome, aiCloseMa.containsMouse ? 0.08 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 12; height: 12; kind: "close"; color: theme.secondaryText }
                    MouseArea {
                        id: aiCloseMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                        onClicked: ai.panelVisible = false
                    }
                }
            }
        }

        Rectangle { width: parent.width; height: 1; color: theme.hairline }

        // 2. Local Agent Bridge status strip
        Item {
            width: parent.width
            height: 32
            Row {
                anchors.left: parent.left
                anchors.leftMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                Rectangle {
                    width: 7; height: 7; radius: 3.5
                    anchors.verticalCenter: parent.verticalCenter
                    color: ai.bridgeRunning ? "#34D399" : theme.tertiaryText
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: ai.bridgeRunning ? ("Bridge 127.0.0.1:" + ai.bridgePort) : qsTr("Agent Bridge 未启用")
                    font.family: "Consolas"
                    font.pointSize: 8
                    color: theme.secondaryText
                }
            }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                Rectangle {
                    height: 20; width: asrBadgeTxt.implicitWidth + 12; radius: 10
                    color: Qt.rgba(0.23, 0.51, 0.96, 0.16)
                    border.width: 1
                    border.color: Qt.rgba(0.23, 0.51, 0.96, 0.42)
                    Text {
                        id: asrBadgeTxt
                        anchors.centerIn: parent
                        text: ai.asrAvailabilityBadge
                        font.family: theme.fontFamily
                        font.pixelSize: 10
                        color: "#93C5FD"
                    }
                }
                Rectangle {
                    visible: ai.bridgeRunning
                    height: 20; width: copyBridgeTxt.implicitWidth + 14; radius: 10
                    color: Qt.alpha(theme.chrome, copyBridgeMa.containsMouse ? 0.14 : 0.07)
                    Text {
                        id: copyBridgeTxt
                        anchors.centerIn: parent
                        text: qsTr("复制连接")
                        font.family: theme.fontFamily
                        font.pixelSize: 10
                        color: theme.primaryText
                    }
                    MouseArea {
                        id: copyBridgeMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                        onClicked: ai.copyBridgeInfo()
                    }
                }
            }
        }

        Rectangle { width: parent.width; height: 1; color: theme.hairline }

        // 2a. Mode tabs: 对话 | 口播精剪
        Item {
            width: parent.width
            height: 36
            Row {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                anchors.topMargin: 5
                anchors.bottomMargin: 5
                spacing: 6
                Repeater {
                    model: [
                        { id: "chat", label: qsTr("对话") },
                        { id: "speech", label: qsTr("口播精剪") }
                    ]
                    delegate: Rectangle {
                        required property var modelData
                        readonly property bool selected: root.activeTab === modelData.id
                        objectName: "editor.ai.tab." + modelData.id
                        width: Math.floor((parent.width - 6) / 2)
                        height: parent.height
                        radius: 8
                        color: selected ? theme.raisedSurface : theme.recessedSurface
                        border.width: 1
                        border.color: selected ? theme.focusRingBlue : theme.subtleDivider
                        Row {
                            anchors.centerIn: parent
                            spacing: 5
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: modelData.label
                                font.family: theme.fontFamily
                                font.pixelSize: 12
                                font.weight: selected ? Font.DemiBold : Font.Medium
                                color: selected ? theme.primaryText : theme.secondaryText
                            }
                            Rectangle {
                                visible: modelData.id === "speech" && ai.speechReviewItems.length > 0
                                anchors.verticalCenter: parent.verticalCenter
                                width: badgeNum.implicitWidth + 10
                                height: 16
                                radius: 8
                                color: Qt.rgba(0.23, 0.51, 0.96, 0.22)
                                Text {
                                    id: badgeNum
                                    anchors.centerIn: parent
                                    text: String(ai.speechReviewItems.length)
                                    font.family: "Consolas"
                                    font.pixelSize: 10
                                    font.weight: Font.DemiBold
                                    color: "#93C5FD"
                                }
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.activeTab = modelData.id
                        }
                    }
                }
            }
        }

        Rectangle { width: parent.width; height: 1; color: theme.hairline }

        // 2b. AI Provider switcher (Built-in SSE / Claude Code CLI / Codex CLI / Antigravity / Custom CLI)
        Item {
            visible: root.activeTab === "chat"
            width: parent.width
            height: visible ? (ai.cliUpdateMessage.length > 0 ? 54 : 34) : 0
            Column {
                anchors.left: parent.left; anchors.right: parent.right
                anchors.leftMargin: 10; anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4
                Row {
                    width: parent.width
                    spacing: 4
                    Repeater {
                        model: [
                            { id: "builtin", label: qsTr("内置/API") },
                            { id: "claude", label: "Claude" },
                            { id: "codex", label: "Codex" },
                            { id: "antigravity", label: "Agy" },
                            { id: "customCli", label: qsTr("自定") }
                        ]
                        delegate: Rectangle {
                            required property var modelData
                            readonly property bool active: ai.provider === modelData.id
                            height: 22
                            width: Math.floor((parent.width - 16) / 5)
                            radius: 6
                            color: active ? Qt.alpha(theme.platinumAccent, 0.22) : Qt.alpha(theme.chrome, 0.05)
                            border.width: 1
                            border.color: active ? Qt.alpha(theme.platinumAccent, 0.55) : Qt.alpha(theme.chrome, 0.08)
                            Text {
                                anchors.centerIn: parent
                                text: modelData.label
                                font.family: theme.fontFamily
                                font.pointSize: 7.5
                                font.weight: active ? Font.DemiBold : Font.Normal
                                color: active ? theme.platinumAccent : theme.secondaryText
                            }
                            MouseArea {
                                anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    ai.provider = modelData.id
                                    if (modelData.id === "claude" || modelData.id === "codex" || modelData.id === "antigravity")
                                        ai.checkCliUpdate(modelData.id)
                                }
                            }
                        }
                    }
                }
                Text {
                    visible: ai.cliUpdateMessage.length > 0
                    width: parent.width
                    text: ai.cliUpdateMessage
                    font.family: theme.fontFamily
                    font.pointSize: 7.5
                    color: ai.cliUpdateState === "failed" ? theme.recording : theme.secondaryText
                    elide: Text.ElideRight
                }
            }
        }

        Rectangle { visible: root.activeTab === "chat"; width: parent.width; height: 1; color: theme.hairline }

        // 2c. Live turn step-progress pills
        Item {
            visible: root.activeTab === "chat" && ai.turnProgressSteps.length > 0
            width: parent.width
            height: visible ? (stepCol.implicitHeight + 12) : 0
            Column {
                id: stepCol
                anchors.left: parent.left; anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: 10; anchors.rightMargin: 10; anchors.topMargin: 6
                spacing: 4
                Repeater {
                    model: ai.turnProgressSteps
                    delegate: Rectangle {
                        required property var modelData
                        width: parent.width
                        height: 24
                        radius: 6
                        color: Qt.rgba(0.23, 0.51, 0.96, modelData.state === "running" ? 0.16 : 0.08)
                        border.width: 1
                        border.color: Qt.rgba(0.23, 0.51, 0.96, modelData.state === "running" ? 0.45 : 0.22)
                        Row {
                            anchors.fill: parent
                            anchors.leftMargin: 8; anchors.rightMargin: 8
                            spacing: 6
                            Rectangle {
                                width: 6; height: 6; radius: 3
                                anchors.verticalCenter: parent.verticalCenter
                                color: modelData.state === "done" ? "#34D399"
                                       : (modelData.state === "error" ? "#F87171" : "#3B82F6")
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: modelData.title || ""
                                font.family: theme.fontFamily
                                font.pixelSize: 11
                                font.weight: Font.Medium
                                color: theme.primaryText
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                width: Math.max(0, parent.width - 120)
                                text: modelData.detail || ""
                                font.family: theme.fontFamily
                                font.pixelSize: 10
                                color: theme.secondaryText
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }
        }
        Rectangle { visible: root.activeTab === "chat" && ai.turnProgressSteps.length > 0; width: parent.width; height: 1; color: theme.hairline }

        // 3. Quick-action chips
        Item {
            visible: root.activeTab === "chat"
            width: parent.width
            height: visible ? (chipFlow.implicitHeight + 16) : 0
            Flow {
                id: chipFlow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                anchors.topMargin: 8
                spacing: 6
                Repeater {
                    model: [
                        { label: qsTr("标题动效"), prompt: "添加标题动效「核心亮点」" },
                        { label: qsTr("步骤卡片"), prompt: "添加步骤卡片「步骤 01」" },
                        { label: qsTr("添加字幕"), prompt: "添加字幕「这里重点关注一下」" },
                        { label: qsTr("重点放大"), prompt: "在此处添加 1.8 倍重点放大" },
                        { label: qsTr("2× 倍速"), prompt: "当前片段 2 倍速" },
                        { label: qsTr("清理字幕"), prompt: "清理字幕格式与重叠时间" },
                        { label: qsTr("人声避让"), prompt: "开启配乐人声避让" }
                    ]
                    delegate: Rectangle {
                        required property var modelData
                        height: 24
                        width: chipTxt.implicitWidth + 14
                        radius: 12
                        color: Qt.alpha(theme.chrome, chipMa.containsMouse ? 0.14 : 0.06)
                        border.width: 1
                        border.color: Qt.alpha(theme.chrome, 0.10)
                        Text {
                            id: chipTxt
                            anchors.centerIn: parent
                            text: modelData.label
                            font.family: theme.fontFamily
                            font.pointSize: 8
                            color: theme.primaryText
                        }
                        MouseArea {
                            id: chipMa; anchors.fill: parent; hoverEnabled: true
                            enabled: !ai.busy
                            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                            onClicked: ai.sendPrompt(modelData.prompt)
                        }
                    }
                }
            }
        }

        Rectangle { visible: root.activeTab === "chat"; width: parent.width; height: 1; color: theme.hairline }

        // 4. Conversation transcript
        Item {
            visible: root.activeTab === "chat"
            width: parent.width
            height: visible ? Math.max(
                parent.height - 44 - 1 - 32 - 1 - 36 - 1 - (ai.cliUpdateMessage.length > 0 ? 54 : 34) - 1
                - (ai.turnProgressSteps.length > 0 ? (stepCol.implicitHeight + 13) : 0)
                - (chipFlow.implicitHeight + 16) - 1
                - (ai.canUndoLastEdit ? 34 : 0) - 24 - 58,
                80
            ) : 0

            // Empty welcome state
            Column {
                visible: ai.messages.length === 0
                anchors.centerIn: parent
                width: parent.width - 36
                spacing: 8
                AppLineIcon {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 24; height: 24
                    kind: "sparkle"
                    color: theme.platinumAccent
                }
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("直接说想怎么剪")
                    font.family: theme.fontFamily
                    font.pointSize: 10
                    font.weight: Font.DemiBold
                    color: theme.primaryText
                }
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("支持离线快捷指令（加动效卡片、加字幕、放大、切段、调倍速、配乐避让、清理字幕），也可在「设置 → AI」配置 OpenAI 兼容模型。")
                    font.family: theme.fontFamily
                    font.pointSize: 8.25
                    color: theme.secondaryText
                    wrapMode: Text.WordWrap
                }
            }

            ListView {
                id: msgList
                visible: ai.messages.length > 0
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8
                clip: true
                model: ai.messages
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; width: 4 }
                onCountChanged: Qt.callLater(() => msgList.positionViewAtEnd())

                delegate: Item {
                    id: msgRow
                    required property var modelData
                    readonly property bool isUser: modelData.role === "user"
                    readonly property string summary: modelData.actionSummary || ""
                    width: msgList.width
                    height: bubble.height

                    Rectangle {
                        id: bubble
                        width: Math.min(msgRow.width - 18, Math.max(bubbleCol.implicitWidth + 20, 72))
                        height: bubbleCol.implicitHeight + 14
                        anchors.right: msgRow.isUser ? parent.right : undefined
                        anchors.left: msgRow.isUser ? undefined : parent.left
                        radius: 10
                        color: msgRow.isUser ? Qt.alpha(theme.platinumAccent, 0.20) : theme.panelRaised
                        border.width: 1
                        border.color: msgRow.isUser ? Qt.alpha(theme.platinumAccent, 0.42) : Qt.alpha(theme.chrome, 0.08)

                        Column {
                            id: bubbleCol
                            x: 10; y: 7
                            width: Math.min(msgRow.width - 38, Math.max(bodyText.implicitWidth, sumBadge.visible ? sumBadge.width : 0))
                            spacing: 6

                            Text {
                                id: bodyText
                                width: Math.min(msgRow.width - 38, implicitWidth)
                                text: msgRow.modelData.text || ""
                                font.family: theme.fontFamily
                                font.pointSize: 8.75
                                color: theme.primaryText
                                wrapMode: Text.WordWrap
                            }

                            Rectangle {
                                id: sumBadge
                                visible: msgRow.summary.length > 0
                                width: Math.min(msgRow.width - 38, sumText.implicitWidth + 14)
                                height: sumText.implicitHeight + 8
                                radius: 6
                                color: Qt.alpha("#34D399", 0.14)
                                border.width: 1
                                border.color: Qt.alpha("#34D399", 0.35)
                                Text {
                                    id: sumText
                                    x: 7; y: 4
                                    width: Math.min(msgRow.width - 52, implicitWidth)
                                    text: "✓ " + msgRow.summary
                                    font.family: theme.fontFamily
                                    font.pointSize: 7.75
                                    color: "#34D399"
                                    wrapMode: Text.WordWrap
                                }
                            }

                            Flow {
                                id: fileLinkFlow
                                readonly property var links: msgRow.isUser ? [] : ai.extractLocalFileLinks(msgRow.modelData.text || "")
                                visible: links.length > 0
                                width: Math.min(msgRow.width - 38, Math.max(implicitWidth, 160))
                                spacing: 4
                                Repeater {
                                    model: fileLinkFlow.links
                                    delegate: Rectangle {
                                        required property var modelData
                                        height: 22
                                        width: Math.min(msgRow.width - 42, linkRow.implicitWidth + 12)
                                        radius: 6
                                        color: Qt.alpha(theme.platinumAccent, linkMa.containsMouse ? 0.20 : 0.10)
                                        border.width: 1
                                        border.color: Qt.alpha(theme.platinumAccent, 0.35)
                                        Row {
                                            id: linkRow
                                            anchors.centerIn: parent
                                            spacing: 4
                                            Text {
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: modelData.label || ""
                                                font.family: theme.fontFamily
                                                font.pixelSize: 11
                                                font.underline: true
                                                color: theme.platinumAccent
                                                elide: Text.ElideMiddle
                                                width: Math.min(implicitWidth, msgRow.width - 96)
                                            }
                                            Text {
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "⋯"
                                                font.family: theme.fontFamily
                                                font.pixelSize: 11
                                                color: theme.secondaryText
                                            }
                                        }
                                        MouseArea {
                                            id: linkMa
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: (ev) => {
                                                if (ev.button === Qt.RightButton) {
                                                    fileLinkMenu.targetPath = modelData.path
                                                    fileLinkMenu.open()
                                                } else if (ev.x >= parent.width - 22) {
                                                    fileLinkMenu.targetPath = modelData.path
                                                    fileLinkMenu.open()
                                                } else {
                                                    ai.openLocalFile(modelData.path)
                                                }
                                            }
                                        }
                                        Popup {
                                            id: fileLinkMenu
                                            property string targetPath: ""
                                            x: 0; y: parent.height + 4
                                            width: 176
                                            padding: 4
                                            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
                                            background: Rectangle {
                                                radius: 8
                                                color: theme.panelRaised
                                                border.width: 1
                                                border.color: Qt.alpha(theme.chrome, 0.16)
                                            }
                                            contentItem: Column {
                                                spacing: 2
                                                Repeater {
                                                    model: [
                                                        { id: "open", label: qsTr("打开文件") },
                                                        { id: "reveal", label: qsTr("在资源管理器中显示") },
                                                        { id: "copy", label: qsTr("复制路径") }
                                                    ]
                                                    delegate: Rectangle {
                                                        required property var modelData
                                                        width: 168; height: 26; radius: 5
                                                        color: itemMa.containsMouse ? Qt.alpha(theme.chrome, 0.12) : "transparent"
                                                        Text {
                                                            anchors.verticalCenter: parent.verticalCenter
                                                            anchors.left: parent.left; anchors.leftMargin: 8
                                                            text: modelData.label
                                                            font.family: theme.fontFamily
                                                            font.pixelSize: 11
                                                            color: theme.primaryText
                                                        }
                                                        MouseArea {
                                                            id: itemMa
                                                            anchors.fill: parent
                                                            hoverEnabled: true
                                                            cursorShape: Qt.PointingHandCursor
                                                            onClicked: {
                                                                fileLinkMenu.close()
                                                                if (modelData.id === "open")
                                                                    ai.openLocalFile(fileLinkMenu.targetPath)
                                                                else if (modelData.id === "reveal")
                                                                    ai.revealLocalFile(fileLinkMenu.targetPath)
                                                                else if (modelData.id === "copy")
                                                                    ai.copyLocalFilePath(fileLinkMenu.targetPath)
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
                }
            }
        }

        // 5. Undo last AI edit bar
        Item {
            visible: root.activeTab === "chat" && ai.canUndoLastEdit
            width: parent.width
            height: visible ? 34 : 0
            Rectangle {
                anchors.left: parent.left; anchors.right: parent.right
                anchors.leftMargin: 10; anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                height: 26; radius: 8
                color: Qt.alpha(theme.amberAccent, undoAiMa.containsMouse ? 0.20 : 0.12)
                border.width: 1
                border.color: Qt.alpha(theme.amberAccent, 0.35)
                Row {
                    anchors.centerIn: parent; spacing: 6
                    AppLineIcon { width: 12; height: 12; anchors.verticalCenter: parent.verticalCenter; kind: "undo"; color: theme.amberAccent }
                    Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("撤销此次 AI 剪辑"); font.family: theme.fontFamily; font.pointSize: 8.25; font.weight: Font.Medium; color: theme.amberAccent }
                }
                MouseArea {
                    id: undoAiMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                    onClicked: ai.undoLastAiEdit()
                }
            }
        }

        // 6. Status line
        Text {
            visible: root.activeTab === "chat"
            width: parent.width
            height: visible ? 24 : 0
            leftPadding: 12; rightPadding: 12
            verticalAlignment: Text.AlignVCenter
            text: ai.statusText
            font.family: theme.fontFamily
            font.pointSize: 7.75
            color: theme.tertiaryText
            elide: Text.ElideRight
        }

        // 7. Input box + send button
        Item {
            visible: root.activeTab === "chat"
            width: parent.width
            height: visible ? 58 : 0
            Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: theme.hairline }

            Rectangle {
                anchors.left: parent.left
                anchors.right: sendBtn.left
                anchors.leftMargin: 10
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                height: 36
                radius: 10
                color: theme.controlWell
                border.width: 1
                border.color: promptInput.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.14)

                TextInput {
                    id: promptInput
                    objectName: "editor.ai.input"
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    verticalAlignment: TextInput.AlignVCenter
                    font.family: theme.fontFamily
                    font.pointSize: 8.75
                    color: theme.primaryText
                    selectByMouse: true
                    clip: true
                    onAccepted: root.submitInput()

                    Text {
                        visible: promptInput.text.length === 0
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("输入剪辑指令，回车发送…")
                        font.family: theme.fontFamily
                        font.pointSize: 8.5
                        color: theme.tertiaryText
                    }
                }
            }

            Rectangle {
                id: sendBtn
                objectName: "editor.ai.send"
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                width: 36; height: 36; radius: 10
                color: ai.busy ? Qt.alpha("#EF4444", 0.18)
                     : (promptInput.text.trim().length > 0 ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.08))
                AppLineIcon {
                    anchors.centerIn: parent
                    width: 15; height: 15
                    kind: ai.busy ? "stop" : "arrowRight"
                    color: ai.busy ? "#EF4444" : (promptInput.text.trim().length > 0 ? theme.onAccent : theme.tertiaryText)
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: ai.busy ? ai.cancelRequest() : root.submitInput()
                }
            }
        }

        // 8. Interactive Speech Cut Review view (口播精剪)
        Item {
            visible: root.activeTab === "speech"
            width: parent.width
            height: visible ? Math.max(parent.height - 44 - 1 - 32 - 1 - 36 - 1, 160) : 0

            Column {
                anchors.fill: parent
                spacing: 0

                // Top action bar: scan + transcribe + import SRT
                Item {
                    id: speechActionBar
                    width: parent.width
                    height: speechActionCol.implicitHeight + 16
                    Column {
                        id: speechActionCol
                        anchors.left: parent.left; anchors.right: parent.right
                        anchors.top: parent.top; anchors.margins: 10
                        spacing: 6
                        Rectangle {
                            objectName: "editor.ai.speech.scan"
                            width: parent.width
                            height: 30
                            radius: 8
                            color: theme.platinumAccent
                            opacity: ai.speechReviewScanning ? 0.65 : 1.0
                            Row {
                                anchors.centerIn: parent
                                spacing: 6
                                ActivityRing {
                                    visible: ai.speechReviewScanning
                                    anchors.verticalCenter: parent.verticalCenter
                                    size: 13; strokeWidth: 2; indeterminate: true; color: theme.onAccent
                                }
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: qsTr("扫描停顿与重复句")
                                    font.family: theme.fontFamily
                                    font.pixelSize: 12
                                    font.weight: Font.DemiBold
                                    color: theme.onAccent
                                }
                            }
                            MouseArea {
                                anchors.fill: parent
                                enabled: !ai.speechReviewScanning
                                cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                onClicked: ai.scanSpeechCuts()
                            }
                        }
                        Row {
                            width: parent.width
                            spacing: 6
                            Rectangle {
                                objectName: "editor.ai.speech.transcribe"
                                width: Math.floor((parent.width - 6) / 2)
                                height: 26
                                radius: 7
                                color: theme.recessedSurface
                                border.width: 1
                                border.color: theme.subtleDivider
                                Row {
                                    anchors.centerIn: parent
                                    spacing: 5
                                    ActivityRing {
                                        visible: ai.transcribingSpeech
                                        anchors.verticalCenter: parent.verticalCenter
                                        size: 12; strokeWidth: 2; indeterminate: true; color: theme.platinumAccent
                                    }
                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: qsTr("转写字幕")
                                        font.family: theme.fontFamily
                                        font.pixelSize: 11
                                        font.weight: Font.Medium
                                        color: theme.primaryText
                                    }
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    enabled: !ai.transcribingSpeech
                                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                    onClicked: ai.transcribeProjectSpeech()
                                }
                            }
                            Rectangle {
                                objectName: "editor.ai.speech.import-srt"
                                width: Math.floor((parent.width - 6) / 2)
                                height: 26
                                radius: 7
                                color: theme.recessedSurface
                                border.width: 1
                                border.color: theme.subtleDivider
                                Text {
                                    anchors.centerIn: parent
                                    text: qsTr("导入 SRT")
                                    font.family: theme.fontFamily
                                    font.pixelSize: 11
                                    font.weight: Font.Medium
                                    color: theme.primaryText
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    enabled: !ai.transcribingSpeech
                                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                    onClicked: srtFileDialog.open()
                                }
                            }
                        }
                    }
                }

                Rectangle { width: parent.width; height: 1; color: theme.hairline }

                // Batch filter & summary bar
                Item {
                    id: speechFilterBar
                    width: parent.width
                    height: speechFilterCol.implicitHeight + 12
                    Column {
                        id: speechFilterCol
                        anchors.left: parent.left; anchors.right: parent.right
                        anchors.top: parent.top; anchors.leftMargin: 10; anchors.rightMargin: 10; anchors.topMargin: 6
                        spacing: 5
                        Row {
                            width: parent.width
                            spacing: 5
                            Repeater {
                                model: [
                                    { kind: "pause", sel: true, label: qsTr("全选停顿") },
                                    { kind: "repeat", sel: true, label: qsTr("全选重复句") },
                                    { kind: "none", sel: false, label: qsTr("清空") }
                                ]
                                delegate: Rectangle {
                                    required property var modelData
                                    height: 22
                                    width: fTxt.implicitWidth + 14
                                    radius: 6
                                    color: theme.recessedSurface
                                    border.width: 1
                                    border.color: theme.subtleDivider
                                    Text {
                                        id: fTxt
                                        anchors.centerIn: parent
                                        text: modelData.label
                                        font.family: theme.fontFamily
                                        font.pixelSize: 11
                                        color: theme.secondaryText
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: ai.selectSpeechReviewKind(modelData.kind, modelData.sel)
                                    }
                                }
                            }
                        }
                        Text {
                            width: parent.width
                            text: ai.selectedSpeechCutCount > 0
                                  ? qsTr("已选 %1 处 · 共 %2s").arg(ai.selectedSpeechCutCount).arg(ai.selectedSpeechCutDuration.toFixed(1))
                                  : (ai.speechReviewSummary.length > 0 ? ai.speechReviewSummary : qsTr("点击上方「扫描停顿与重复句」开始分析口播停顿与重复重录片段。"))
                            font.family: theme.fontFamily
                            font.pixelSize: 11
                            color: theme.secondaryText
                            wrapMode: Text.WordWrap
                        }
                    }
                }

                Rectangle { width: parent.width; height: 1; color: theme.hairline }

                // Scrollable candidate review list
                Item {
                    width: parent.width
                    height: Math.max(parent.height - speechActionBar.height - speechFilterBar.height - speechFooterBar.height - 3, 60)
                    ListView {
                        id: speechList
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 6
                        clip: true
                        model: ai.speechReviewItems
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; width: 4 }
                        delegate: Rectangle {
                            required property var modelData
                            width: speechList.width
                            height: cardCol.implicitHeight + 14
                            radius: 10
                            color: modelData.selected ? theme.raisedSurface : theme.recessedSurface
                            border.width: 1
                            border.color: modelData.selected ? theme.focusRingBlue : theme.subtleDivider

                            Column {
                                id: cardCol
                                anchors.left: parent.left; anchors.right: parent.right
                                anchors.top: parent.top; anchors.margins: 8
                                spacing: 4
                                Item {
                                    width: parent.width; height: 20
                                    Row {
                                        anchors.left: parent.left
                                        anchors.verticalCenter: parent.verticalCenter
                                        spacing: 6
                                        Rectangle {
                                            height: 18; width: kindTxt.implicitWidth + 10; radius: 5
                                            color: modelData.kind === "repeat" ? Qt.rgba(0.96, 0.62, 0.04, 0.22) : Qt.rgba(0.23, 0.51, 0.96, 0.22)
                                            Text {
                                                id: kindTxt
                                                anchors.centerIn: parent
                                                text: modelData.kind === "repeat" ? qsTr("重复句") : qsTr("停顿")
                                                font.family: theme.fontFamily
                                                font.pixelSize: 10
                                                font.weight: Font.DemiBold
                                                color: modelData.kind === "repeat" ? "#FBBF24" : "#93C5FD"
                                            }
                                        }
                                        Text {
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: modelData.timecodeText || ""
                                            font.family: "Consolas"
                                            font.pixelSize: 11
                                            color: theme.secondaryText
                                        }
                                    }
                                    Row {
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        spacing: 4
                                        Rectangle {
                                            height: 20; width: prevTxt.implicitWidth + 12; radius: 6
                                            color: Qt.alpha(theme.chrome, 0.08)
                                            Text {
                                                id: prevTxt
                                                anchors.centerIn: parent
                                                text: qsTr("预览")
                                                font.family: theme.fontFamily
                                                font.pixelSize: 10
                                                color: theme.primaryText
                                            }
                                            MouseArea {
                                                anchors.fill: parent
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: ai.previewSpeechReviewItem(modelData.id)
                                            }
                                        }
                                        Rectangle {
                                            height: 20; width: selTxt.implicitWidth + 12; radius: 6
                                            color: modelData.selected ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.08)
                                            Text {
                                                id: selTxt
                                                anchors.centerIn: parent
                                                text: modelData.selected ? qsTr("剪除") : qsTr("保留")
                                                font.family: theme.fontFamily
                                                font.pixelSize: 10
                                                font.weight: Font.DemiBold
                                                color: modelData.selected ? theme.onAccent : theme.secondaryText
                                            }
                                            MouseArea {
                                                anchors.fill: parent
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: ai.toggleSpeechReviewItem(modelData.id)
                                            }
                                        }
                                    }
                                }
                                Text {
                                    width: parent.width
                                    text: modelData.title || ""
                                    font.family: theme.fontFamily
                                    font.pixelSize: 12
                                    font.weight: Font.Medium
                                    color: theme.primaryText
                                    elide: Text.ElideRight
                                }
                                Text {
                                    width: parent.width
                                    text: modelData.reason || ""
                                    font.family: theme.fontFamily
                                    font.pixelSize: 11
                                    color: theme.secondaryText
                                    wrapMode: Text.WordWrap
                                }
                            }
                        }
                    }
                }

                Rectangle { width: parent.width; height: 1; color: theme.hairline }

                // Bottom primary action bar
                Item {
                    id: speechFooterBar
                    width: parent.width
                    height: ai.canUndoLastEdit ? 76 : 46
                    Column {
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 6
                        Rectangle {
                            objectName: "editor.ai.speech.apply"
                            width: parent.width
                            height: 30
                            radius: 8
                            color: ai.selectedSpeechCutCount > 0 ? theme.platinumAccent : theme.recessedSurface
                            opacity: ai.selectedSpeechCutCount > 0 ? 1.0 : 0.55
                            Text {
                                anchors.centerIn: parent
                                text: qsTr("应用勾选剪除")
                                font.family: theme.fontFamily
                                font.pixelSize: 12
                                font.weight: Font.DemiBold
                                color: ai.selectedSpeechCutCount > 0 ? theme.onAccent : theme.secondaryText
                            }
                            MouseArea {
                                anchors.fill: parent
                                enabled: ai.selectedSpeechCutCount > 0
                                cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                onClicked: ai.applySelectedSpeechCuts()
                            }
                        }
                        Rectangle {
                            visible: ai.canUndoLastEdit
                            width: parent.width
                            height: 24
                            radius: 7
                            color: Qt.alpha(theme.amberAccent, 0.14)
                            border.width: 1
                            border.color: Qt.alpha(theme.amberAccent, 0.35)
                            Text {
                                anchors.centerIn: parent
                                text: qsTr("撤销上次剪辑")
                                font.family: theme.fontFamily
                                font.pixelSize: 11
                                font.weight: Font.Medium
                                color: theme.amberAccent
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: ai.undoLastAiEdit()
                            }
                        }
                    }
                }
            }
        }
    }
}
