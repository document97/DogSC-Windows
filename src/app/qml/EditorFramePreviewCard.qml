import QtQuick

// Ports DogSCApp/EditorFramePreview.swift: live miniature frame preview at the
// top of the Frame inspector reflecting padding, corner radius, border stroke,
// shadow, content position, background style and mockup frame chrome.
Rectangle {
    id: root
    objectName: "editor.inspector.frame-preview"
    width: parent ? parent.width : 284
    height: 146
    radius: 14
    clip: true
    color: theme.controlWell
    border.width: 1
    border.color: Qt.alpha(theme.chrome, 0.09)

    required property var canvasInfo

    readonly property string bgKind: canvasInfo.backgroundKind || "gradient"
    readonly property string frameId: canvasInfo.screenFrame || "none"
    readonly property bool isWindow: frameId === "windowLight" || frameId === "windowDark"
    readonly property bool isBrowser: frameId === "browserLight" || frameId === "browserDark"
    readonly property bool isDevice: frameId.indexOf("device") === 0
    readonly property bool isDarkChrome: frameId === "windowDark" || frameId === "browserDark"

    // Background layer approximation matching solid / gradient / pattern / dynamic / wallpaper
    Rectangle {
        anchors.fill: parent
        color: {
            if (root.bgKind === "solid") return canvasInfo.solidColor || "#2D3342"
            if (root.bgKind === "dynamic") return "#172033"
            if (root.bgKind === "pattern") return "#1B1E26"
            return canvasInfo.gradientStart || "#1E293B"
        }
        gradient: (root.bgKind === "gradient" || root.bgKind === "dynamic") ? bgGrad : null
        Gradient {
            id: bgGrad
            GradientStop { position: 0.0; color: root.bgKind === "dynamic" ? "#1E3A5F" : (canvasInfo.gradientStart || "#2563EB") }
            GradientStop { position: 1.0; color: root.bgKind === "dynamic" ? "#3B1D5A" : (canvasInfo.gradientEnd || "#7C3AED") }
        }
    }

    // Subtle grid dots when pattern background is selected
    Canvas {
        visible: root.bgKind === "pattern"
        anchors.fill: parent
        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            ctx.strokeStyle = "rgba(255,255,255,0.08)"
            ctx.lineWidth = 1
            for (let x = 14; x < width; x += 14) { ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke() }
            for (let y = 14; y < height; y += 14) { ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke() }
        }
    }

    // Wallpaper preview image when wallpaper is active
    Image {
        visible: root.bgKind === "wallpaper" && (canvasInfo.wallpaperPath || "").length > 0
        anchors.fill: parent
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        source: visible ? ("image://wallpaper-thumb/" + encodeURIComponent(canvasInfo.wallpaperPath || "")) : ""
    }

    // Miniature screen card positioned with live padding, mockup chrome, border & shadow
    Item {
        id: stageArea
        anchors.fill: parent

        readonly property real padNorm: Math.min(Math.max((canvasInfo.padding || 0) / 360.0, 0), 1)
        readonly property real margin: Math.min(14 + padNorm * (height * 0.26), Math.min(width, height) * 0.42)
        readonly property real barH: (root.isWindow || root.isBrowser) ? 11 : 0
        readonly property real bezel: root.isDevice ? 4.5 : 0
        readonly property real scaleVal: root.frameId === "none" ? 1.0 : Math.min(Math.max(canvasInfo.screenFrameScale || 1.0, 0.6), 1.6)
        readonly property real availW: Math.max(width - margin * 2 - bezel * 2, 24)
        readonly property real availH: Math.max(height - margin * 2 - barH - bezel * 2, 16)
        readonly property real baseW: Math.min(availW, availH * (16.0 / 9.0))
        readonly property real baseH: baseW * (9.0 / 16.0)
        readonly property real contentW: Math.min(baseW * scaleVal, availW)
        readonly property real contentH: Math.min(baseH * scaleVal, availH)
        readonly property real totalW: contentW + bezel * 2
        readonly property real totalH: contentH + barH + bezel * 2
        readonly property real freeW: Math.max(width - totalW, 0)
        readonly property real freeH: Math.max(height - totalH, 0)
        readonly property real posX: Math.min(Math.max(canvasInfo.contentX !== undefined ? canvasInfo.contentX : 0.5, 0), 1)
        readonly property real posY: Math.min(Math.max(canvasInfo.contentY !== undefined ? canvasInfo.contentY : 0.5, 0), 1)
        readonly property real cardRadius: root.isDevice ? bezel * 2.5 : (root.frameId === "none" ? (3 + Math.min(Math.max((canvasInfo.cornerRadius || 0) / 160.0, 0), 1) * 9) : 6)

        // Drop shadow proxy
        Rectangle {
            x: mockCard.x
            y: mockCard.y + 4
            width: mockCard.width
            height: mockCard.height
            radius: mockCard.radius
            color: Qt.rgba(0, 0, 0, 0.14 + 0.36 * Math.min(Math.max(canvasInfo.shadowStrength || 0, 0), 1))
        }

        Rectangle {
            id: mockCard
            width: stageArea.totalW
            height: stageArea.totalH
            x: stageArea.freeW * stageArea.posX
            y: stageArea.freeH * stageArea.posY
            radius: stageArea.cardRadius
            clip: true
            color: root.isDevice ? "#1A1A1A" : "#111827"
            border.width: Math.min(Math.max(canvasInfo.borderWidth || 0, 0), 40) * 0.25 + (root.isDevice ? 0.75 : 0)
            border.color: root.isDevice ? Qt.rgba(1, 1, 1, 0.30) : (canvasInfo.borderColor || "#FFFFFF")

            Behavior on width { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
            Behavior on height { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
            Behavior on x { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
            Behavior on y { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }

            Column {
                anchors.fill: parent
                anchors.margins: stageArea.bezel
                spacing: 0

                // Window / Browser miniature chrome bar
                Rectangle {
                    visible: stageArea.barH > 0
                    width: parent.width
                    height: stageArea.barH
                    color: root.isDarkChrome ? "#2B2B2E" : "#F4F4F6"
                    Row {
                        anchors.left: parent.left; anchors.leftMargin: 5
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 3
                        Rectangle { width: 4; height: 4; radius: 2; color: "#FF5F56" }
                        Rectangle { width: 4; height: 4; radius: 2; color: "#FFBD2E" }
                        Rectangle { width: 4; height: 4; radius: 2; color: "#27C93F" }
                    }
                    Rectangle {
                        visible: root.isBrowser
                        anchors.centerIn: parent
                        width: Math.max(parent.width * 0.44, 24)
                        height: 5; radius: 2.5
                        color: root.isDarkChrome ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(0, 0, 0, 0.08)
                    }
                }

                // Miniature screen content surface
                Rectangle {
                    width: parent.width
                    height: Math.max(parent.height - stageArea.barH, 4)
                    radius: root.isDevice ? 3 : 0
                    gradient: Gradient {
                        GradientStop { position: 0.0; color: "#1F2937" }
                        GradientStop { position: 1.0; color: "#0F172A" }
                    }
                    // Subtle UI wireframe lines inside the mini screen
                    Rectangle {
                        x: parent.width * 0.12; y: parent.height * 0.22
                        width: parent.width * 0.42; height: 3; radius: 1.5
                        color: Qt.rgba(1, 1, 1, 0.22)
                    }
                    Rectangle {
                        x: parent.width * 0.12; y: parent.height * 0.42
                        width: parent.width * 0.64; height: 3; radius: 1.5
                        color: Qt.rgba(1, 1, 1, 0.12)
                    }
                }
            }
        }
    }
}
