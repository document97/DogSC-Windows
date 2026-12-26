import QtQuick
import QtQuick.Controls.Basic
import DogSC

// Collapsible in-editor AI Editing Assistant drawer: per-project persistent chat,
// local Agent Bridge status + copy, quick editing chips, and one-click undo.
Rectangle {
    id: root
    readonly property var ai: editor.aiAssistant
    color: theme.base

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

        // 2b. AI Provider switcher (Built-in SSE / Claude Code CLI / Codex CLI / Antigravity / Custom CLI)
        Item {
            width: parent.width
            height: ai.cliUpdateMessage.length > 0 ? 54 : 34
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

        Rectangle { width: parent.width; height: 1; color: theme.hairline }

        // 2c. Live turn step-progress pills
        Item {
            visible: ai.turnProgressSteps.length > 0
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
        Rectangle { visible: ai.turnProgressSteps.length > 0; width: parent.width; height: 1; color: theme.hairline }

        // 3. Quick-action chips
        Item {
            width: parent.width
            height: chipFlow.implicitHeight + 16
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

        Rectangle { width: parent.width; height: 1; color: theme.hairline }

        // 4. Conversation transcript
        Item {
            width: parent.width
            height: Math.max(
                parent.height - 44 - 1 - 32 - 1 - 34 - 1 - (chipFlow.implicitHeight + 16) - 1
                - (ai.canUndoLastEdit ? 34 : 0) - 24 - 58,
                80
            )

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
                        }
                    }
                }
            }
        }

        // 5. Undo last AI edit bar
        Item {
            visible: ai.canUndoLastEdit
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
            width: parent.width
            height: 24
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
            width: parent.width
            height: 58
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
    }
}
