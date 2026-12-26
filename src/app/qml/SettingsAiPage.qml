import QtQuick
import QtQuick.Controls.Basic
import DogSC

Column {
    id: page
    leftPadding: 6
    rightPadding: 6
    bottomPadding: 8
    spacing: 10
    readonly property real innerWidth: width - 12
    property bool showApiKey: false

    SettingsCaption { key: "AI 模型接口（OpenAI 兼容）"; width: page.innerWidth }

    Rectangle {
        width: page.innerWidth
        height: apiCol.implicitHeight + 28
        radius: 16
        color: Qt.alpha(theme.chrome, 0.045)
        border.width: 1
        border.color: Qt.alpha(theme.chrome, 0.09)

        Column {
            id: apiCol
            x: 14; y: 14
            width: parent.width - 28
            spacing: 10

            // Quick provider presets
            Row {
                spacing: 6
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("快捷预设")
                    font.pointSize: 8.5
                    color: theme.muted
                }
                Repeater {
                    model: [
                        { label: "OpenAI", url: "https://api.openai.com/v1", model: "gpt-4o-mini" },
                        { label: "DeepSeek", url: "https://api.deepseek.com/v1", model: "deepseek-chat" },
                        { label: "Ollama 本地", url: "http://127.0.0.1:11434/v1", model: "qwen2.5:14b" }
                    ]
                    delegate: Rectangle {
                        required property var modelData
                        height: 24; width: presetTxt.implicitWidth + 16; radius: 12
                        color: Qt.alpha(theme.chrome, pMa.containsMouse ? 0.14 : 0.07)
                        Text {
                            id: presetTxt
                            anchors.centerIn: parent
                            text: modelData.label
                            font.pointSize: 8.25
                            color: theme.ink
                        }
                        MouseArea {
                            id: pMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                settings.aiApiBaseUrl = modelData.url
                                settings.aiModel = modelData.model
                            }
                        }
                    }
                }
            }

            // API Base URL
            Column {
                width: parent.width; spacing: 4
                Text { text: qsTr("API Base URL"); font.pointSize: 8.5; color: theme.muted }
                Rectangle {
                    width: parent.width; height: 32; radius: 8
                    color: theme.thumb
                    border.width: 1
                    border.color: baseUrlInput.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.14)
                    TextInput {
                        id: baseUrlInput
                        objectName: "settings.ai.base-url"
                        anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10
                        verticalAlignment: TextInput.AlignVCenter
                        text: settings.aiApiBaseUrl
                        onTextChanged: if (activeFocus && text !== settings.aiApiBaseUrl) settings.aiApiBaseUrl = text
                        font.family: "Consolas"; font.pointSize: 8.75
                        color: theme.ink
                        selectByMouse: true
                        clip: true
                    }
                }
            }

            // Model name
            Column {
                width: parent.width; spacing: 4
                Text { text: qsTr("模型名称"); font.pointSize: 8.5; color: theme.muted }
                Rectangle {
                    width: parent.width; height: 32; radius: 8
                    color: theme.thumb
                    border.width: 1
                    border.color: modelInput.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.14)
                    TextInput {
                        id: modelInput
                        objectName: "settings.ai.model"
                        anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10
                        verticalAlignment: TextInput.AlignVCenter
                        text: settings.aiModel
                        onTextChanged: if (activeFocus && text !== settings.aiModel) settings.aiModel = text
                        font.family: "Consolas"; font.pointSize: 8.75
                        color: theme.ink
                        selectByMouse: true
                        clip: true
                    }
                }
            }

            // API Key
            Column {
                width: parent.width; spacing: 4
                Text { text: qsTr("API Key（本地 Ollama 可留空）"); font.pointSize: 8.5; color: theme.muted }
                Rectangle {
                    width: parent.width; height: 32; radius: 8
                    color: theme.thumb
                    border.width: 1
                    border.color: apiKeyInput.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.14)
                    TextInput {
                        id: apiKeyInput
                        objectName: "settings.ai.api-key"
                        anchors.left: parent.left; anchors.right: eyeBtn.left
                        anchors.top: parent.top; anchors.bottom: parent.bottom
                        anchors.leftMargin: 10; anchors.rightMargin: 6
                        verticalAlignment: TextInput.AlignVCenter
                        echoMode: page.showApiKey ? TextInput.Normal : TextInput.Password
                        text: settings.aiApiKey
                        onTextChanged: if (activeFocus && text !== settings.aiApiKey) settings.aiApiKey = text
                        font.family: "Consolas"; font.pointSize: 8.75
                        color: theme.ink
                        selectByMouse: true
                        clip: true
                    }
                    Item {
                        id: eyeBtn
                        anchors.right: parent.right; anchors.rightMargin: 4
                        anchors.verticalCenter: parent.verticalCenter
                        width: 26; height: 26
                        AppLineIcon {
                            anchors.centerIn: parent; width: 14; height: 14
                            kind: page.showApiKey ? "eyeOff" : "eye"
                            color: theme.muted
                        }
                        MouseArea {
                            anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                            onClicked: page.showApiKey = !page.showApiKey
                        }
                    }
                }
            }

            Text {
                width: parent.width
                text: qsTr("未配置 API Key 时，编辑器内 AI 助手仍可使用内置本地快捷指令引擎直接完成动效、字幕、放大、切段与人声避让操作。")
                font.pointSize: 8
                color: theme.muted
                wrapMode: Text.WordWrap
            }
        }
    }

    SettingsCaption { key: "本地 Agent Bridge（外部 AI 客户端接入）"; width: page.innerWidth }

    Rectangle {
        width: page.innerWidth
        height: bridgeCol.implicitHeight + 28
        radius: 16
        color: Qt.alpha(theme.chrome, 0.045)
        border.width: 1
        border.color: Qt.alpha(theme.chrome, 0.09)

        Column {
            id: bridgeCol
            x: 14; y: 14
            width: parent.width - 28
            spacing: 10

            Item {
                width: parent.width; height: 30
                Column {
                    anchors.left: parent.left
                    anchors.right: bridgeToggle.left
                    anchors.rightMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 2
                    Text { text: qsTr("启用本地 HTTP Agent Bridge"); font.pointSize: 9.25; font.weight: Font.Medium; color: theme.ink }
                    Text { text: qsTr("仅监听 127.0.0.1 并强制随机 Bearer Token 鉴权"); font.pointSize: 8; color: theme.muted }
                }
                SettingsToggle {
                    id: bridgeToggle
                    objectName: "settings.ai.bridge"
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    checked: settings.agentBridgeEnabled
                    accessibleName: "启用本地 HTTP Agent Bridge"
                    onToggled: checked => settings.agentBridgeEnabled = checked
                }
            }

            Item {
                width: parent.width; height: 28
                Text {
                    anchors.left: parent.left
                    anchors.right: revealBridgeBtn.left
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: settings.agentBridgeDiscoveryPath
                    font.family: "Consolas"; font.pointSize: 8
                    color: theme.muted
                    elide: Text.ElideMiddle
                }
                SettingsPillButton {
                    id: revealBridgeBtn
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    compact: true
                    text: qsTr("打开位置")
                    onClicked: settings.reveal(settings.agentBridgeDiscoveryPath)
                }
            }

            Column {
                width: parent.width; spacing: 4
                Text { text: qsTr("自定义托管 CLI 命令（可选，如 claude -p / codex exec）"); font.pointSize: 8.25; color: theme.muted }
                Rectangle {
                    width: parent.width; height: 32; radius: 8
                    color: theme.thumb
                    border.width: 1
                    border.color: cliCmdInput.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.14)
                    TextInput {
                        id: cliCmdInput
                        objectName: "settings.ai.custom-cli"
                        anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10
                        verticalAlignment: TextInput.AlignVCenter
                        text: settings.aiCustomCliCommand
                        onTextChanged: if (activeFocus && text !== settings.aiCustomCliCommand) settings.aiCustomCliCommand = text
                        font.family: "Consolas"; font.pointSize: 8.5
                        color: theme.ink
                        selectByMouse: true
                        clip: true
                    }
                }
            }

            Text {
                width: parent.width
                text: qsTr("同目录附带独立命令行与 MCP Server：运行 dogsc-cli.exe mcp 可直接在 Claude Code / Codex / Antigravity 中注册为工具。")
                font.pointSize: 8
                color: theme.muted
                wrapMode: Text.WordWrap
            }
        }
    }

    Rectangle {
        width: page.innerWidth
        height: asrCol.implicitHeight + 28
        radius: 16
        color: Qt.alpha(theme.chrome, 0.045)
        border.width: 1
        border.color: Qt.alpha(theme.chrome, 0.09)

        Column {
            id: asrCol
            x: 14; y: 14
            width: parent.width - 28
            spacing: 10
            Text {
                text: qsTr("语音识别与字幕对齐（零臃肿 ASR）")
                font.pixelSize: 13
                font.weight: Font.DemiBold
                color: theme.ink
            }
            Text {
                width: parent.width
                text: qsTr("不内置大型模型权重：优先复用本机已安装的 whisper-cli / faster-whisper，或调用兼容 OpenAI /audio/transcriptions 的 Whisper API，并支持本地 SRT 导入。")
                font.pixelSize: 11
                color: theme.muted
                wrapMode: Text.WordWrap
            }
            Row {
                spacing: 6
                Repeater {
                    model: [
                        { id: "auto", label: qsTr("自动检测") },
                        { id: "whisperApi", label: qsTr("Whisper API") },
                        { id: "whisperCli", label: qsTr("本地 Whisper CLI") }
                    ]
                    SettingsPillButton {
                        compact: true
                        text: modelData.label
                        prominent: settings.asrBackend === modelData.id
                        onClicked: settings.asrBackend = modelData.id
                    }
                }
            }
            Column {
                width: parent.width; spacing: 4
                Text { text: qsTr("Whisper API 地址（留空则沿用上方 AI Base URL）"); font.pixelSize: 11; color: theme.muted }
                Rectangle {
                    width: parent.width; height: 32; radius: 8
                    color: theme.thumb
                    border.width: 1
                    border.color: asrApiUrlInput.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.14)
                    TextInput {
                        id: asrApiUrlInput
                        objectName: "settings.ai.asr-api-url"
                        anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10
                        verticalAlignment: TextInput.AlignVCenter
                        text: settings.asrApiUrl
                        onTextChanged: if (activeFocus && text !== settings.asrApiUrl) settings.asrApiUrl = text
                        font.family: "Consolas"; font.pixelSize: 12
                        color: theme.ink
                        selectByMouse: true
                        clip: true
                    }
                }
            }
            Row {
                width: parent.width; spacing: 10
                Column {
                    width: (parent.width - 10) * 0.42; spacing: 4
                    Text { text: qsTr("ASR 模型名"); font.pixelSize: 11; color: theme.muted }
                    Rectangle {
                        width: parent.width; height: 32; radius: 8
                        color: theme.thumb
                        border.width: 1
                        border.color: asrModelInput.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.14)
                        TextInput {
                            id: asrModelInput
                            objectName: "settings.ai.asr-model"
                            anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10
                            verticalAlignment: TextInput.AlignVCenter
                            text: settings.asrModel
                            onTextChanged: if (activeFocus && text !== settings.asrModel) settings.asrModel = text
                            font.family: "Consolas"; font.pixelSize: 12
                            color: theme.ink
                            selectByMouse: true
                            clip: true
                        }
                    }
                }
                Column {
                    width: (parent.width - 10) * 0.58; spacing: 4
                    Text { text: qsTr("本地 whisper-cli 路径（可选，留空自动探测 PATH）"); font.pixelSize: 11; color: theme.muted }
                    Rectangle {
                        width: parent.width; height: 32; radius: 8
                        color: theme.thumb
                        border.width: 1
                        border.color: whisperCliInput.activeFocus ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.14)
                        TextInput {
                            id: whisperCliInput
                            objectName: "settings.ai.whisper-cli-path"
                            anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10
                            verticalAlignment: TextInput.AlignVCenter
                            text: settings.whisperCliPath
                            onTextChanged: if (activeFocus && text !== settings.whisperCliPath) settings.whisperCliPath = text
                            font.family: "Consolas"; font.pixelSize: 12
                            color: theme.ink
                            selectByMouse: true
                            clip: true
                        }
                    }
                }
            }
        }
    }
}
