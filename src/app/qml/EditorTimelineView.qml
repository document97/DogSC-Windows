import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import DogSC

// EditorTimelineView.swift: multi-track studio timeline with control bar,
// overview map, collapsible track headers, track visibility popover, 1/2/5
// ruler, filmstrip + merged waveform primary lane, four color-coded effect
// lanes, magnetic snap guide and playhead.
Item {
    id: root
    readonly property var tl: editor.timeline
    readonly property real duration: Math.max(tl.duration, 0.001)
    readonly property real labelColWidth: tl.labelsCollapsed ? 52 : 116
    readonly property real rulerH: 28
    readonly property real primaryH: 68
    readonly property real laneH: 34

    // Shared Mono-themed right-click context menu for all timeline lanes.
    EditorContextMenu {
        id: timelineContextMenu
        parent: Overlay.overlay
    }

    // Empty-lane drag creation preview state.
    property string createLane: ""
    property real createStart: 0
    property real createEnd: 0
    property real hoverDocX: -1

    // Cross-track marquee selection state (Batch B).
    property bool marqueeActive: false
    property bool marqueeAdditive: false
    property real marqueeStartX: 0
    property real marqueeStartY: 0
    property real marqueeCurrX: 0
    property real marqueeCurrY: 0

    function sourceAccentColor(colorIndex) {
        const palette = ["#3B82F6", "#10B981", "#F59E0B", "#EC4899", "#8B5CF6", "#06B6D4"]
        if (colorIndex === undefined || colorIndex < 0) return "transparent"
        return palette[colorIndex % palette.length]
    }

    function beginMarquee(docX, docY, additive) {
        marqueeActive = true
        marqueeAdditive = additive
        marqueeStartX = docX
        marqueeStartY = docY
        marqueeCurrX = docX
        marqueeCurrY = docY
    }

    function collectMarqueeHits() {
        const x0 = Math.min(marqueeStartX, marqueeCurrX)
        const x1 = Math.max(marqueeStartX, marqueeCurrX)
        const y0 = Math.min(marqueeStartY, marqueeCurrY)
        const y1 = Math.max(marqueeStartY, marqueeCurrY)
        const hits = []
        function testTrack(laneTop, laneHeight, list, kindKey, startKey, endKey) {
            if (!list || list.length === 0) return
            if (laneTop + laneHeight < y0 || laneTop > y1) return
            for (let i = 0; i < list.length; ++i) {
                const c = list[i]
                const cx0 = docXForTime(c[startKey])
                const cx1 = Math.max(docXForTime(c[endKey]), cx0 + 10)
                if (cx1 >= x0 && cx0 <= x1)
                    hits.push({ kind: kindKey === "" ? c.kind : kindKey, id: c.id })
            }
        }
        let y = rulerH
        testTrack(y, primaryH, tl.primarySegments, "primary", "outputStart", "outputEnd")
        y += primaryH
        if (tl.showsZoomTrack) {
            testTrack(y, laneH, tl.zoomClips, "zoom", "startTime", "endTime")
            y += laneH
        }
        if (tl.showsScreenMotionTrack) {
            testTrack(y, laneH, tl.screenMotionClips, "screenMotion", "startTime", "endTime")
            y += laneH
        }
        if (tl.showsCameraMotionTrack) {
            testTrack(y, laneH, tl.cameraMotionClips, "cameraMotion", "startTime", "endTime")
            y += laneH
        }
        if (tl.showsOverlayTrack) {
            testTrack(y, laneH, tl.overlayClips, "", "startTime", "endTime")
            y += laneH
        }
        if (tl.showsAudioTrack) {
            testTrack(y, laneH, tl.audioClips, "audio", "startTime", "endTime")
            y += laneH
        }
        if (tl.showsSubtitleTrack) {
            testTrack(y, laneH, tl.subtitleClips, "subtitle", "startTime", "endTime")
        }
        return hits
    }

    function updateMarquee(docX, docY) {
        if (!marqueeActive) return
        marqueeCurrX = docX
        marqueeCurrY = docY
        tl.applyMarqueeSelection(collectMarqueeHits(), marqueeAdditive)
    }

    function endMarquee() {
        if (!marqueeActive) return
        tl.applyMarqueeSelection(collectMarqueeHits(), marqueeAdditive)
        marqueeActive = false
    }

    function formatHoverTime(t) {
        const cs = Math.max(Math.floor(t * 100), 0)
        const m = Math.floor(cs / 6000)
        const s = Math.floor((cs / 100) % 60)
        const c = cs % 100
        return m + ":" + (s < 10 ? "0" : "") + s + "." + (c < 10 ? "0" : "") + c
    }

    // Viewport state synchronized with the horizontal Flickable.
    // Left/right breathing room makes selecting the exact head (00:00.00) and tail effortless.
    readonly property real viewportW: Math.max(trackScroll.width, 1)
    readonly property real trackPadLeft: 20
    readonly property real trackPadRight: 28
    readonly property real docWidth: Math.max(Math.round(viewportW * tl.zoom), viewportW)
    readonly property real trackSpanW: Math.max(docWidth - trackPadLeft - trackPadRight, 1)
    readonly property real visStartFrac: docWidth > 0 ? Math.min(Math.max(trackScroll.contentX / docWidth, 0), 1) : 0
    readonly property real visWidthFrac: docWidth > 0 ? Math.min(Math.max(viewportW / docWidth, 0), 1) : 1

    function timeForDocX(x) {
        return Math.min(Math.max((x - trackPadLeft) / Math.max(trackSpanW, 1), 0), 1) * tl.duration
    }
    function docXForTime(t) {
        return trackPadLeft + Math.min(Math.max(t / duration, 0), 1) * trackSpanW
    }
    function hitTestClip(list, docX) {
        if (!list || list.length === 0) return null
        for (let pass = 0; pass < 2; ++pass) {
            for (let i = 0; i < list.length; ++i) {
                const c = list[i]
                if ((pass === 0) !== (!!c.selected)) continue
                const x0 = docXForTime(c.startTime)
                const w = Math.max(docXForTime(c.endTime) - x0, 14)
                const x1 = x0 + w
                if (docX >= x0 - 4 && docX <= x1 + 4) {
                    const edgeBand = w >= 22 ? 8 : Math.min(5, w * 0.28)
                    let mode = "move"
                    if (docX <= x0 + edgeBand) mode = "leading"
                    else if (docX >= x1 - edgeBand) mode = "trailing"
                    return { clip: c, mode: mode }
                }
            }
        }
        return null
    }
    function hitTestSyncAnchor(list, docX) {
        if (!list || list.length === 0) return null
        let best = null
        let bestDist = 14
        for (let i = 0; i < list.length; ++i) {
            const d = Math.abs(docXForTime(list[i].outputTime) - docX)
            if (d <= bestDist) {
                bestDist = d
                best = list[i]
            }
        }
        return best
    }
    function applyAnchoredZoom(targetZoom, anchorViewportX) {
        const oldDoc = Math.max(docWidth, 1)
        const anchorFrac = Math.min(Math.max((trackScroll.contentX + anchorViewportX) / oldDoc, 0), 1)
        tl.setZoom(targetZoom)
        const newDoc = Math.max(viewportW * tl.zoom, viewportW)
        const maxX = Math.max(newDoc - viewportW, 0)
        trackScroll.contentX = Math.min(Math.max(anchorFrac * newDoc - anchorViewportX, 0), maxX)
    }

    FileDialog {
        id: srtImportDialog
        title: qsTr("导入 SRT 字幕")
        nameFilters: [qsTr("SRT 字幕 (*.srt *.vtt)")]
        onAccepted: tl.importSrtUrl(selectedFile)
    }

    FileDialog {
        id: srtExportDialog
        title: qsTr("导出 SRT 字幕")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "srt"
        nameFilters: [qsTr("SRT 字幕 (*.srt)")]
        onAccepted: tl.exportSrtUrl(selectedFile)
    }

    Rectangle { anchors.fill: parent; color: theme.base }

    Column {
        anchors.fill: parent
        spacing: 0

        // 1. Timeline control bar (38 pt).
        Item {
            id: controlBar
            width: parent.width
            height: 38

            // Left: editing actions (S / Q / W / D, Film/Wave, Markers, Snap, Hover).
            Row {
                anchors.left: parent.left
                anchors.leftMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2

                // Split (S).
                Item {
                    objectName: "editor.timeline.split"
                    width: 28; height: 28; opacity: tl.canSplit ? 1.0 : 0.35
                    Rectangle { anchors.fill: parent; radius: 7; color: Qt.alpha(theme.chrome, splitArea.pressed ? 0.12 : splitArea.containsMouse ? 0.07 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 15; height: 15; kind: "scissors"; color: theme.secondaryText }
                    MouseArea { id: splitArea; anchors.fill: parent; hoverEnabled: true; enabled: tl.canSplit; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: tl.splitAtPlayhead() }
                }
                // Freeze frame at playhead.
                Item {
                    objectName: "editor.timeline.freeze"
                    width: 28; height: 28; opacity: tl.canFreeze ? 1.0 : 0.35
                    Rectangle { anchors.fill: parent; radius: 7; color: Qt.alpha(theme.chrome, freezeArea.pressed ? 0.12 : freezeArea.containsMouse ? 0.07 : 0) }
                    Rectangle {
                        anchors.centerIn: parent; width: 13; height: 13; radius: 3
                        color: "transparent"; border.width: 1.5; border.color: theme.secondaryText
                        Row {
                            anchors.centerIn: parent; spacing: 2
                            Rectangle { width: 2; height: 6; radius: 1; color: theme.secondaryText }
                            Rectangle { width: 2; height: 6; radius: 1; color: theme.secondaryText }
                        }
                    }
                    MouseArea {
                        id: freezeArea; anchors.fill: parent; hoverEnabled: true; enabled: tl.canFreeze
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: tl.freezeAtPlayhead()
                    }
                    ToolTipText { hovered: freezeArea.containsMouse; text: qsTr("在播放头处定格") }
                }
                // Trim before (Q).
                Item {
                    objectName: "editor.timeline.trim-left"
                    width: 28; height: 28; opacity: tl.duration > 0 ? 1.0 : 0.35
                    Rectangle { anchors.fill: parent; radius: 7; color: Qt.alpha(theme.chrome, qArea.pressed ? 0.12 : qArea.containsMouse ? 0.07 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 15; height: 15; kind: "deleteLeft"; color: theme.secondaryText }
                    MouseArea { id: qArea; anchors.fill: parent; hoverEnabled: true; enabled: tl.duration > 0; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: tl.rippleTrimBeforePlayhead() }
                }
                // Trim after (W).
                Item {
                    objectName: "editor.timeline.trim-right"
                    width: 28; height: 28; opacity: tl.duration > 0 ? 1.0 : 0.35
                    Rectangle { anchors.fill: parent; radius: 7; color: Qt.alpha(theme.chrome, wArea.pressed ? 0.12 : wArea.containsMouse ? 0.07 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 15; height: 15; kind: "deleteRight"; color: theme.secondaryText }
                    MouseArea { id: wArea; anchors.fill: parent; hoverEnabled: true; enabled: tl.duration > 0; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: tl.rippleTrimAfterPlayhead() }
                }
                // Delete (D).
                Item {
                    objectName: "editor.timeline.delete"
                    width: 28; height: 28; opacity: tl.canDelete ? 1.0 : 0.35
                    Rectangle { anchors.fill: parent; radius: 7; color: Qt.alpha(theme.chrome, delTlArea.pressed ? 0.12 : delTlArea.containsMouse ? 0.07 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 15; height: 15; kind: "trash"; color: theme.secondaryText }
                    MouseArea { id: delTlArea; anchors.fill: parent; hoverEnabled: true; enabled: tl.canDelete; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: tl.deleteSelection() }
                }

                // Source-aware marker at playhead.
                Item {
                    objectName: "editor.timeline.add-marker"
                    width: 28; height: 28; opacity: tl.duration > 0 ? 1.0 : 0.35
                    Rectangle { anchors.fill: parent; radius: 7; color: Qt.alpha(theme.chrome, mkAddArea.pressed ? 0.12 : mkAddArea.containsMouse ? 0.07 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 14; height: 14; kind: "pin"; color: theme.secondaryText }
                    MouseArea { id: mkAddArea; anchors.fill: parent; hoverEnabled: true; enabled: tl.duration > 0; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: tl.addSourceAwareMarkerAtPlayhead() }
                    ToolTipText { hovered: mkAddArea.containsMouse; text: qsTr("在播放头添加源感知标记") }
                }

                // Voiceover record / stop toggle.
                Rectangle {
                    objectName: "editor.timeline.voiceover"
                    anchors.verticalCenter: parent.verticalCenter
                    width: voRow.implicitWidth + 14; height: 26; radius: 8
                    color: tl.voiceoverRecording ? Qt.alpha("#EF4444", 0.24) : Qt.alpha(theme.chrome, voArea.containsMouse ? 0.10 : 0.05)
                    border.width: 1; border.color: tl.voiceoverRecording ? "#EF4444" : Qt.alpha(theme.chrome, 0.10)
                    Row {
                        id: voRow; anchors.centerIn: parent; spacing: 4
                        AppLineIcon { anchors.verticalCenter: parent.verticalCenter; width: 12; height: 12; kind: "microphone"; color: tl.voiceoverRecording ? "#EF4444" : theme.secondaryText }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: tl.voiceoverRecording ? qsTr("停止旁白") : qsTr("补录旁白")
                            font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.Medium
                            color: tl.voiceoverRecording ? "#EF4444" : theme.primaryText
                        }
                    }
                    MouseArea {
                        id: voArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                        onClicked: tl.voiceoverRecording ? tl.stopVoiceoverRecording() : tl.startVoiceoverRecording()
                    }
                    ToolTipText { hovered: voArea.containsMouse; text: tl.voiceoverRecording ? qsTr("停止录制并生成旁白片段") : qsTr("边看画面边补录旁白") }
                }

                Item { width: 10; height: 28; Rectangle { anchors.centerIn: parent; width: 1; height: 14; color: theme.hairline } }

                // Filmstrip / Waveform clip mode toggle.
                Rectangle {
                    visible: tl.hasAudioWaveforms
                    anchors.verticalCenter: parent.verticalCenter
                    width: 56; height: 26; radius: 8
                    color: theme.controlWell
                    Row {
                        anchors.fill: parent; anchors.margins: 2; spacing: 2
                        Item {
                            width: 25; height: 22
                            Rectangle { anchors.fill: parent; radius: 6; color: !tl.usesWaveformClips ? theme.thumb : "transparent" }
                            AppLineIcon { anchors.centerIn: parent; width: 13; height: 13; kind: "film"; color: !tl.usesWaveformClips ? theme.primaryText : theme.secondaryText }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: tl.usesWaveformClips = false }
                        }
                        Item {
                            width: 25; height: 22
                            Rectangle { anchors.fill: parent; radius: 6; color: tl.usesWaveformClips ? theme.thumb : "transparent" }
                            AppLineIcon { anchors.centerIn: parent; width: 13; height: 13; kind: "waveform"; color: tl.usesWaveformClips ? theme.primaryText : theme.secondaryText }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: tl.usesWaveformClips = true }
                        }
                    }
                }

                // Recording markers card (EditorMarkerListControl.swift).
                Item {
                    id: markerBtn
                    objectName: "editor.timeline.markers-btn"
                    visible: tl.recordingMarkers.length > 0
                    width: markerRow.implicitWidth + 14; height: 28
                    Rectangle { anchors.fill: parent; radius: 7; color: markerPopup.opened ? theme.selection : Qt.alpha(theme.chrome, markerBtnArea.containsMouse ? 0.07 : 0) }
                    Row {
                        id: markerRow
                        anchors.centerIn: parent; spacing: 5
                        AppLineIcon { anchors.verticalCenter: parent.verticalCenter; width: 13; height: 13; kind: "bookmark"; color: theme.amberInk }
                        Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("标记"); font.family: theme.fontFamily; font.pointSize: 8.5; font.weight: Font.Medium; color: theme.secondaryText }
                    }
                    MouseArea { id: markerBtnArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: markerPopup.opened ? markerPopup.close() : markerPopup.open() }
                    EditorMarkerListPopup {
                        id: markerPopup
                        x: 0; y: -height - 8
                        markers: tl.recordingMarkers
                        onSeekRequested: id => tl.seekRecordingMarker(id)
                        onRemoveRequested: id => tl.removeRecordingMarker(id)
                    }
                }

                // Magnetic snap toggle.
                Item {
                    objectName: "editor.timeline.snap"
                    width: 28; height: 28
                    Rectangle {
                        anchors.fill: parent; radius: 7
                        color: tl.snappingEnabled ? theme.selection
                             : Qt.alpha(theme.chrome, snapArea.containsMouse ? 0.07 : 0)
                    }
                    AppLineIcon { anchors.centerIn: parent; width: 15; height: 15; kind: "magnet"; color: tl.snappingEnabled ? theme.primaryText : theme.secondaryText }
                    MouseArea { id: snapArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: tl.snappingEnabled = !tl.snappingEnabled }
                }

                // Hover preview (skimming) toggle.
                Item {
                    objectName: "editor.timeline.hover-preview"
                    width: 28; height: 28
                    Rectangle {
                        anchors.fill: parent; radius: 7
                        color: tl.hoverPreviewEnabled ? theme.selection
                             : Qt.alpha(theme.chrome, hoverOptArea.containsMouse ? 0.07 : 0)
                    }
                    AppLineIcon { anchors.centerIn: parent; width: 15; height: 15; kind: tl.hoverPreviewEnabled ? "eye" : "eyeOff"; color: tl.hoverPreviewEnabled ? theme.primaryText : theme.secondaryText }
                    MouseArea { id: hoverOptArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: tl.hoverPreviewEnabled = !tl.hoverPreviewEnabled }
                }

                // Detach / Re-attach audio quick button (Batch B).
                Rectangle {
                    visible: tl.canDetachSelectedAudio || tl.canReattachSelectedAudio
                    anchors.verticalCenter: parent.verticalCenter
                    height: 24; width: detachRow.implicitWidth + 14; radius: 7
                    color: Qt.alpha(theme.platinumAccent, detachQuickMa.containsMouse ? 0.22 : 0.12)
                    Row {
                        id: detachRow; anchors.centerIn: parent; spacing: 4
                        AppLineIcon { anchors.verticalCenter: parent.verticalCenter; width: 12; height: 12; kind: tl.canReattachSelectedAudio ? "link" : "waveform"; color: theme.platinumAccent }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: tl.canReattachSelectedAudio ? qsTr("关联音频") : qsTr("分离音频")
                            font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.Medium
                            color: theme.platinumAccent
                        }
                    }
                    MouseArea {
                        id: detachQuickMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                        onClicked: tl.canReattachSelectedAudio ? tl.reattachSelectedAudio() : tl.detachSelectedAudio()
                    }
                }

                // Cross-track multi-selection status pill (Batch B).
                Rectangle {
                    visible: tl.hasMultiSelection
                    anchors.verticalCenter: parent.verticalCenter
                    height: 24; width: multiSelRow.implicitWidth + 12; radius: 7
                    color: Qt.alpha(theme.platinumAccent, 0.16)
                    border.width: 1; border.color: Qt.alpha(theme.platinumAccent, 0.45)
                    Row {
                        id: multiSelRow; anchors.centerIn: parent; spacing: 6
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("已选 %1 项").arg(tl.multiSelectedCount)
                            font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.DemiBold
                            color: theme.platinumAccent
                        }
                        Item {
                            width: 14; height: 14; anchors.verticalCenter: parent.verticalCenter
                            AppLineIcon { anchors.centerIn: parent; width: 10; height: 10; kind: "close"; color: theme.platinumAccent }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: tl.clearMultiSelection() }
                        }
                    }
                }
            }

            // Center: interactive full-duration overview bar.
            Item {
                id: overviewWrap
                anchors.centerIn: parent
                width: Math.min(Math.max(controlBar.width - 460, 120), 340)
                height: 20
                visible: width >= 120

                TimelineOverviewItem {
                    anchors.fill: parent
                    duration: tl.duration
                    outputTime: editor.outputTime
                    viewportStart: root.visStartFrac
                    viewportWidth: root.visWidthFrac
                    markers: tl.overviewMarkers
                    trackColor: Qt.alpha(theme.chrome, overviewArea.containsMouse ? 0.07 : 0.04)
                    viewportFill: Qt.alpha(theme.chrome, overviewArea.pressed ? 0.24 : overviewArea.containsMouse ? 0.16 : 0.09)
                    viewportBorder: Qt.alpha(theme.chrome, overviewArea.pressed ? 0.80 : overviewArea.containsMouse ? 0.62 : 0.45)
                    playheadColor: theme.playhead
                }

                MouseArea {
                    id: overviewArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                    function scrubOverview(mx) {
                        const frac = Math.min(Math.max(mx / Math.max(width, 1), 0), 1)
                        editor.updateScrubbing(frac * tl.duration)
                        const maxX = Math.max(root.docWidth - root.viewportW, 0)
                        trackScroll.contentX = Math.min(Math.max(frac * root.docWidth - root.viewportW / 2, 0), maxX)
                    }
                    onPressed: mouse => { editor.beginScrubbing(); scrubOverview(mouse.x) }
                    onPositionChanged: mouse => { if (pressed) scrubOverview(mouse.x) }
                    onReleased: mouse => { scrubOverview(mouse.x); editor.endScrubbing() }
                }
            }

            // Right: Zoom controls (1x - 4096x).
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4

                Item {
                    width: 26; height: 26
                    opacity: tl.zoom > 1.001 ? 1.0 : 0.35
                    Rectangle { anchors.fill: parent; radius: 7; color: Qt.alpha(theme.chrome, zOutArea.containsMouse ? 0.07 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 13; height: 13; kind: "minus"; color: theme.secondaryText }
                    MouseArea { id: zOutArea; anchors.fill: parent; hoverEnabled: true; enabled: tl.zoom > 1.001; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: tl.zoomOut() }
                }
                Item {
                    height: 24; width: 52
                    Rectangle { anchors.fill: parent; radius: 6; color: Qt.alpha(theme.chrome, zFitArea.containsMouse ? 0.08 : 0.04) }
                    Text {
                        anchors.centerIn: parent
                        text: (tl.zoom >= 10 ? Math.round(tl.zoom) : tl.zoom.toFixed(1)) + "×"
                        font.family: "Consolas"; font.pointSize: 8.5; font.weight: Font.Medium
                        color: theme.secondaryText
                    }
                    MouseArea { id: zFitArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: tl.zoomToFit() }
                }
                Item {
                    width: 26; height: 26
                    opacity: tl.zoom < 4095 ? 1.0 : 0.35
                    Rectangle { anchors.fill: parent; radius: 7; color: Qt.alpha(theme.chrome, zInArea.containsMouse ? 0.07 : 0) }
                    AppLineIcon { anchors.centerIn: parent; width: 13; height: 13; kind: "plus"; color: theme.secondaryText }
                    MouseArea { id: zInArea; anchors.fill: parent; hoverEnabled: true; enabled: tl.zoom < 4095; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: tl.zoomIn() }
                }
            }
        }

        Rectangle { width: parent.width; height: 1; color: theme.hairline }

        // 2. Two-column track stack (left headers | right synchronized Flickable).
        Item {
            id: trackArea
            width: parent.width
            height: Math.max(parent.height - 39, 100)
            clip: true

            // Left track header column (vertically synced with trackScroll.contentY).
            Rectangle {
                id: labelCol
                width: root.labelColWidth
                height: parent.height
                color: theme.base
                clip: true
                Behavior on width { enabled: !theme.reducesMotion; NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }

                WheelHandler {
                    onWheel: event => {
                        const maxY = Math.max(trackScroll.contentHeight - trackScroll.height, 0)
                        if (maxY > 0 && event.angleDelta.y !== 0)
                            trackScroll.contentY = Math.min(Math.max(trackScroll.contentY - event.angleDelta.y * 0.4, 0), maxY)
                    }
                }

                Column {
                    width: parent.width
                    y: -trackScroll.contentY
                    spacing: 0

                    // Ruler header: Track visibility manager trigger.
                    Item {
                        id: trackMgrTrigger
                        width: parent.width
                        height: root.rulerH
                        Rectangle {
                            anchors.fill: parent; anchors.margins: 3; radius: 7
                            color: Qt.alpha(theme.chrome, trackVisPopup.opened ? 0.10 : trackMgrArea.containsMouse ? 0.07 : 0)
                        }
                        Row {
                            anchors.verticalCenter: parent.verticalCenter
                            x: tl.labelsCollapsed ? 18 : 10
                            spacing: 6
                            AppLineIcon { width: 14; height: 14; anchors.verticalCenter: parent.verticalCenter; kind: "layers"; color: theme.secondaryText }
                            Text {
                                visible: !tl.labelsCollapsed
                                anchors.verticalCenter: parent.verticalCenter
                                text: qsTr("轨道")
                                font.family: theme.fontFamily; font.pointSize: 8.5; font.weight: Font.Medium
                                color: theme.secondaryText
                            }
                            AppLineIcon {
                                visible: !tl.labelsCollapsed
                                width: 9; height: 9; anchors.verticalCenter: parent.verticalCenter
                                kind: trackVisPopup.opened ? "chevronUp" : "chevronDown"
                                color: theme.tertiaryText
                            }
                        }
                        MouseArea {
                            id: trackMgrArea
                            anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                            onClicked: trackVisPopup.opened ? trackVisPopup.close() : trackVisPopup.open()
                        }

                        // Track Visibility Popover (EditorTimelineTrackVisibility.swift).
                        Popup {
                            id: trackVisPopup
                            x: 6; y: -height - 6
                            width: 300
                            padding: 12
                            modal: false; focus: true
                            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                            background: Rectangle { radius: 16; color: theme.base; border.width: 1; border.color: theme.islandOutline }
                            contentItem: Column {
                                width: trackVisPopup.availableWidth
                                spacing: 12
                                Row {
                                    width: parent.width
                                    Column {
                                        width: parent.width - 46; spacing: 2
                                        Text { text: qsTr("轨道显示"); font.family: theme.fontFamily; font.pointSize: 10.5; font.weight: Font.DemiBold; color: theme.primaryText }
                                        Text { text: qsTr("隐藏只收起编辑区，不会停用效果"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.secondaryText }
                                    }
                                    Rectangle {
                                        width: 44; height: 24; radius: 12
                                        anchors.verticalCenter: parent.verticalCenter
                                        color: Qt.alpha(theme.chrome, 0.06)
                                        Text { anchors.centerIn: parent; text: tl.visibleOptionalTrackCount + " / 6"; font.family: "Consolas"; font.pointSize: 8.25; font.weight: Font.DemiBold; color: theme.secondaryText }
                                    }
                                }
                                Rectangle {
                                    width: parent.width
                                    height: visRows.implicitHeight + 12
                                    radius: 16
                                    color: theme.cardFill
                                    Column {
                                        id: visRows
                                        x: 6; y: 6
                                        width: parent.width - 12
                                        spacing: 2
                                        Repeater {
                                            model: [
                                                { key: "zoom", title: "缩放", icon: "search", stroke: theme.trackZoomStroke, soft: theme.trackZoomSoft, count: tl.zoomCount, on: tl.showsZoomTrack, avail: true },
                                                { key: "screenMotion", title: "屏幕 3D", icon: "cube", stroke: theme.trackScreenMotionStroke, soft: theme.trackScreenMotionSoft, count: tl.screenMotionCount, on: tl.showsScreenMotionTrack, avail: true },
                                                { key: "cameraMotion", title: "摄像运动", icon: "camera", stroke: theme.trackCameraMotionStroke, soft: theme.trackCameraMotionSoft, count: tl.cameraMotionCount, on: tl.showsCameraMotionTrack, avail: tl.hasCameraTrack },
                                                { key: "overlays", title: "叠加", icon: "layout", stroke: theme.trackOverlayStroke, soft: theme.trackOverlaySoft, count: tl.overlayCount, on: tl.showsOverlayTrack, avail: true },
                                                { key: "audio", title: "音频", icon: "waveform", stroke: "#10B981", soft: Qt.alpha("#10B981", 0.16), count: tl.audioClipCount, on: tl.showsAudioTrack, avail: true },
                                                { key: "subtitle", title: "字幕", icon: "list", stroke: "#F59E0B", soft: Qt.alpha("#F59E0B", 0.16), count: tl.subtitleCount, on: tl.showsSubtitleTrack, avail: true }
                                            ]
                                            delegate: Item {
                                                id: vRow
                                                required property var modelData
                                                width: visRows.width; height: 46
                                                opacity: modelData.avail ? 1.0 : 0.42
                                                Row {
                                                    anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 8; spacing: 10
                                                    Rectangle {
                                                        width: 30; height: 30; radius: 8; anchors.verticalCenter: parent.verticalCenter
                                                        color: vRow.modelData.soft
                                                        AppLineIcon { anchors.centerIn: parent; width: 15; height: 15; kind: vRow.modelData.icon; color: vRow.modelData.stroke }
                                                    }
                                                    Column {
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        width: parent.width - 90; spacing: 2
                                                        Text { text: qsTr(vRow.modelData.title); font.family: theme.fontFamily; font.pointSize: 9.5; font.weight: Font.Medium; color: theme.primaryText }
                                                        Text { text: vRow.modelData.avail ? (vRow.modelData.count + " " + qsTr("个内容")) : qsTr("无摄像头素材"); font.family: theme.fontFamily; font.pointSize: 8; color: theme.secondaryText }
                                                    }
                                                    // Toggle pill.
                                                    Rectangle {
                                                        width: 36; height: 20; radius: 10; anchors.verticalCenter: parent.verticalCenter
                                                        color: vRow.modelData.on ? theme.platinumAccent : theme.controlWell
                                                        Rectangle {
                                                            width: 16; height: 16; radius: 8; y: 2
                                                            x: vRow.modelData.on ? 18 : 2
                                                            color: vRow.modelData.on ? theme.onAccent : theme.thumb
                                                            Behavior on x { enabled: !theme.reducesMotion; NumberAnimation { duration: 150 } }
                                                        }
                                                    }
                                                }
                                                MouseArea {
                                                    anchors.fill: parent; enabled: vRow.modelData.avail; cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                                    onClicked: tl.toggleTrack(vRow.modelData.key)
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.hairline }
                    }

                    // Primary lane label + fold button.
                    Item {
                        width: parent.width; height: root.primaryH
                        Row {
                            anchors.verticalCenter: parent.verticalCenter
                            x: tl.labelsCollapsed ? 15 : 10
                            spacing: 8
                            Rectangle {
                                width: 22; height: 22; radius: 7; anchors.verticalCenter: parent.verticalCenter
                                color: Qt.alpha(theme.chrome, 0.10)
                                AppLineIcon { anchors.centerIn: parent; width: 12; height: 12; kind: "film"; color: theme.primaryText }
                            }
                            Text {
                                visible: !tl.labelsCollapsed
                                anchors.verticalCenter: parent.verticalCenter
                                text: qsTr("录屏")
                                font.family: theme.fontFamily; font.pointSize: 9; color: theme.secondaryText
                            }
                        }
                        // Collapse/expand column toggle.
                        Item {
                            width: 22; height: 22
                            anchors.right: parent.right; anchors.rightMargin: 4
                            anchors.bottom: parent.bottom; anchors.bottomMargin: 4
                            Rectangle { anchors.fill: parent; radius: 6; color: Qt.alpha(theme.chrome, foldArea.containsMouse ? 0.08 : 0) }
                            AppLineIcon { anchors.centerIn: parent; width: 10; height: 10; kind: tl.labelsCollapsed ? "chevron" : "chevronLeft"; color: theme.tertiaryText }
                            MouseArea { id: foldArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: tl.labelsCollapsed = !tl.labelsCollapsed }
                        }
                        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.hairline }
                    }

                    // Optional effect lane headers.
                    Repeater {
                        model: [
                            { key: "zoom", visible: tl.showsZoomTrack, title: "缩放", icon: "search", tint: theme.trackZoomStroke },
                            { key: "screenMotion", visible: tl.showsScreenMotionTrack, title: "屏幕 3D", icon: "cube", tint: theme.trackScreenMotionStroke },
                            { key: "cameraMotion", visible: tl.showsCameraMotionTrack, title: "摄像运动", icon: "camera", tint: theme.trackCameraMotionStroke },
                            { key: "overlays", visible: tl.showsOverlayTrack, title: "叠加", icon: "layers", tint: theme.trackOverlayStroke },
                            { key: "audio", visible: tl.showsAudioTrack, title: "音频", icon: "waveform", tint: "#10B981" },
                            { key: "subtitle", visible: tl.showsSubtitleTrack, title: "字幕", icon: "list", tint: "#F59E0B" },
                            { key: "cameraSync", visible: tl.showsCameraSyncTrack, title: "摄像同步", icon: "camera", tint: theme.trackCameraSyncStroke }
                        ]
                        delegate: Item {
                            id: lh
                            required property var modelData
                            visible: modelData.visible
                            width: labelCol.width
                            height: modelData.visible ? root.laneH : 0
                            Row {
                                anchors.verticalCenter: parent.verticalCenter
                                x: tl.labelsCollapsed ? 15 : 10
                                spacing: 8
                                Rectangle {
                                    width: 22; height: 22; radius: 7; anchors.verticalCenter: parent.verticalCenter
                                    color: Qt.alpha(lh.modelData.tint, 0.18)
                                    AppLineIcon { anchors.centerIn: parent; width: 12; height: 12; kind: lh.modelData.icon; color: lh.modelData.tint }
                                }
                                Text {
                                    visible: !tl.labelsCollapsed
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: qsTr(lh.modelData.title)
                                    font.family: theme.fontFamily; font.pointSize: 8.75
                                    color: lhHover.hovered ? theme.primaryText : theme.secondaryText
                                }
                            }
                            HoverHandler { id: lhHover }
                            Row {
                                visible: !tl.labelsCollapsed
                                anchors.right: parent.right; anchors.rightMargin: 4
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 2
                                // Quick "+" add clip button at playhead for zoom & motion lanes.
                                Item {
                                    visible: lh.modelData.key === "zoom" || lh.modelData.key === "screenMotion" || lh.modelData.key === "cameraMotion" || lh.modelData.key === "subtitle"
                                    width: 20; height: 20
                                    Rectangle { anchors.fill: parent; radius: 6; color: Qt.alpha(lh.modelData.tint, addLaneMa.containsMouse ? 0.26 : 0.12) }
                                    AppLineIcon { anchors.centerIn: parent; width: 10; height: 10; kind: "plus"; color: lh.modelData.tint }
                                    MouseArea {
                                        id: addLaneMa
                                        anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            const t = editor.outputTime
                                            if (lh.modelData.key === "zoom") tl.createZoomRange(t, t)
                                            else if (lh.modelData.key === "screenMotion") tl.createMotionRange("screen", t, t)
                                            else if (lh.modelData.key === "cameraMotion") tl.createMotionRange("camera", t, t)
                                            else if (lh.modelData.key === "subtitle") tl.addSubtitleAtPlayhead()
                                        }
                                    }
                                }
                                Item {
                                    visible: lhHover.hovered && lh.modelData.key !== "cameraSync"
                                    width: 20; height: 20
                                    Rectangle { anchors.fill: parent; radius: 10; color: theme.base }
                                    AppLineIcon { anchors.centerIn: parent; width: 11; height: 11; kind: "eyeOff"; color: theme.tertiaryText }
                                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: tl.setTrackVisible(lh.modelData.key, false) }
                                }
                            }
                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.hairline }
                        }
                    }
                }
            }

            Rectangle { x: root.labelColWidth; width: 1; height: parent.height; color: theme.hairline }

            // Right synchronized horizontal scrolling track canvas.
            Flickable {
                id: trackScroll
                x: root.labelColWidth + 1
                width: Math.max(parent.width - root.labelColWidth - 1, 100)
                height: parent.height
                readonly property real trailingDropPadding: width > 260 ? Math.min(Math.max(width * 0.16, 120), 200) : 0
                property bool primaryReorderActive: false
                property string primaryReorderId: ""
                property int primaryReorderTargetIndex: -1
                contentWidth: root.docWidth + trailingDropPadding
                contentHeight: Math.max(lanesColumn.implicitHeight, height)
                boundsBehavior: Flickable.StopAtBounds
                interactive: false
                clip: true

                // Wheel zoom (vertical wheel), vertical track scroll (Alt+wheel),
                // & horizontal scroll (horizontal wheel / Shift+wheel).
                WheelHandler {
                    onWheel: event => {
                        if ((event.modifiers & Qt.AltModifier) && event.angleDelta.y !== 0) {
                            const maxY = Math.max(trackScroll.contentHeight - trackScroll.height, 0)
                            trackScroll.contentY = Math.min(Math.max(trackScroll.contentY - event.angleDelta.y * 0.4, 0), maxY)
                        } else if (Math.abs(event.angleDelta.x) > Math.abs(event.angleDelta.y) ||
                                   (event.modifiers & Qt.ShiftModifier)) {
                            const delta = event.angleDelta.x !== 0 ? event.angleDelta.x : event.angleDelta.y
                            const maxX = Math.max(trackScroll.contentWidth - root.viewportW, 0)
                            trackScroll.contentX = Math.min(Math.max(trackScroll.contentX - delta * 0.5, 0), maxX)
                        } else if (event.angleDelta.y !== 0) {
                            const target = tl.wheelZoomTarget(event.angleDelta.y / 120.0)
                            root.applyAnchoredZoom(target, event.x)
                        }
                    }
                }

                Item {
                    id: docCanvas
                    width: root.docWidth + trackScroll.trailingDropPadding
                    height: Math.max(lanesColumn.implicitHeight, trackScroll.height)

                    // Trailing drop space divider & end-drop target cue.
                    Rectangle {
                        visible: trackScroll.trailingDropPadding > 1
                        x: root.docWidth; y: 0; width: 1; height: parent.height
                        color: Qt.alpha(theme.chrome, 0.08)
                        z: 14
                    }
                    Rectangle {
                        visible: trackScroll.trailingDropPadding > 1 && trackScroll.primaryReorderActive
                        x: root.docWidth + 6; y: root.rulerH + 6
                        width: Math.max(trackScroll.trailingDropPadding - 14, 60)
                        height: Math.max(root.primaryH - 12, 24); radius: 8; z: 15
                        readonly property bool isEndTarget: trackScroll.primaryReorderTargetIndex >= tl.primarySegments.length - 1
                        color: isEndTarget ? Qt.alpha(theme.platinumAccent, 0.14) : Qt.alpha(theme.chrome, 0.04)
                        border.width: isEndTarget ? 1.5 : 1
                        border.color: isEndTarget ? theme.platinumAccent : Qt.alpha(theme.chrome, 0.18)
                        Text {
                            anchors.centerIn: parent
                            text: qsTr("移至末尾")
                            font.family: theme.fontFamily; font.pointSize: 8.25; font.weight: Font.Medium
                            color: parent.isEndTarget ? theme.platinumAccent : theme.secondaryText
                        }
                    }

                    Column {
                        id: lanesColumn
                        width: docCanvas.width
                        spacing: 0

                        // 2a. Time Ruler (28 pt) with Phase 13 range markers, Alt-drag creation,
                        // double-click rename and right-click clear-all menu.
                        Item {
                            id: rulerBand
                            width: parent.width
                            height: root.rulerH
                            property bool altCreatingRange: false
                            property real altRangeStartTime: 0
                            property real altRangeCurrentTime: 0
                            property string contextMarkerId: ""
                            property string renameMarkerId: ""
                            property string renameInitialText: ""

                            TimelineRulerItem {
                                x: root.trackPadLeft
                                y: 0
                                width: root.trackSpanW
                                height: parent.height
                                duration: tl.duration
                                visibleStart: Math.max(0, trackScroll.contentX - root.trackPadLeft)
                                visibleEnd: Math.max(0, trackScroll.contentX + trackScroll.width - root.trackPadLeft)
                                tickColor: Qt.alpha(theme.chrome, 0.25)
                                textColor: theme.tertiaryText
                                markers: tl.recordingMarkers
                            }

                            // Live Alt-drag range marker creation preview bar.
                            Rectangle {
                                visible: rulerBand.altCreatingRange
                                x: root.docXForTime(Math.min(rulerBand.altRangeStartTime, rulerBand.altRangeCurrentTime))
                                y: 3
                                width: Math.max(4, Math.abs(root.docXForTime(rulerBand.altRangeCurrentTime) - root.docXForTime(rulerBand.altRangeStartTime)))
                                height: parent.height - 6
                                radius: 4
                                color: Qt.alpha(theme.amberInk, 0.28)
                                border.width: 1
                                border.color: theme.amberInk
                            }

                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                hoverEnabled: true
                                preventStealing: true
                                cursorShape: Qt.PointingHandCursor
                                onPressed: mouse => {
                                    if (mouse.button === Qt.RightButton) {
                                        rulerBand.contextMarkerId = ""
                                        rulerContextMenu.openAt(rulerBand, mouse.x, mouse.y)
                                        return
                                    }
                                    editor.endHoverPreview()
                                    if (mouse.modifiers & Qt.AltModifier) {
                                        rulerBand.altCreatingRange = true
                                        rulerBand.altRangeStartTime = root.timeForDocX(mouse.x)
                                        rulerBand.altRangeCurrentTime = rulerBand.altRangeStartTime
                                        return
                                    }
                                    editor.beginScrubbing()
                                    editor.updateScrubbing(root.timeForDocX(mouse.x))
                                }
                                onPositionChanged: mouse => {
                                    if (rulerBand.altCreatingRange && pressed) {
                                        rulerBand.altRangeCurrentTime = root.timeForDocX(mouse.x)
                                        return
                                    }
                                    if (pressed && (mouse.buttons & Qt.LeftButton))
                                        editor.updateScrubbing(root.timeForDocX(mouse.x))
                                    else if (tl.hoverPreviewEnabled && tl.duration > 0 && !editor.isPlaying)
                                        editor.updateHoverPreview(root.timeForDocX(mouse.x))
                                }
                                onReleased: mouse => {
                                    if (rulerBand.altCreatingRange) {
                                        rulerBand.altCreatingRange = false
                                        var s = Math.min(rulerBand.altRangeStartTime, rulerBand.altRangeCurrentTime)
                                        var e = Math.max(rulerBand.altRangeStartTime, rulerBand.altRangeCurrentTime)
                                        tl.addMarkerAt(s, (e - s) > 0.08 ? (e - s) : 0.0, "")
                                        return
                                    }
                                    if (mouse.button === Qt.LeftButton) {
                                        editor.updateScrubbing(root.timeForDocX(mouse.x))
                                        editor.endScrubbing()
                                    }
                                }
                                onDoubleClicked: mouse => {
                                    if (mouse.button === Qt.LeftButton) {
                                        tl.addMarkerAt(root.timeForDocX(mouse.x), 0.0, "")
                                    }
                                }
                                onExited: if (!pressed) editor.endHoverPreview()
                            }

                            // Interactive marker pills / range bars on ruler.
                            Repeater {
                                model: tl.recordingMarkers
                                delegate: Rectangle {
                                    id: markerPill
                                    required property var modelData
                                    readonly property bool isRangeMarker: !!modelData.isRange
                                    readonly property real startPx: root.docXForTime(modelData.outputTime)
                                    readonly property real spanPx: isRangeMarker
                                        ? Math.max(22, root.docXForTime(modelData.endTime) - startPx)
                                        : Math.max(18, markerLabelText.implicitWidth + 10)
                                    x: isRangeMarker ? startPx : Math.max(0, startPx - 4)
                                    y: 4
                                    width: spanPx
                                    height: rulerBand.height - 8
                                    radius: 4
                                    color: modelData.kind === "done"
                                           ? Qt.alpha(theme.positiveInk, 0.24)
                                           : Qt.alpha(theme.amberInk, isRangeMarker ? 0.26 : 0.18)
                                    border.width: 1
                                    border.color: modelData.kind === "done" ? theme.positiveInk : theme.amberInk

                                    Text {
                                        id: markerLabelText
                                        anchors.verticalCenter: parent.verticalCenter
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.leftMargin: 5
                                        anchors.rightMargin: 5
                                        text: markerPill.modelData.label
                                        elide: Text.ElideRight
                                        font.family: theme.fontFamily
                                        font.pixelSize: 10
                                        font.weight: Font.Medium
                                        color: theme.primaryText
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: mouse => {
                                            if (mouse.button === Qt.RightButton) {
                                                rulerBand.contextMarkerId = markerPill.modelData.id
                                                rulerContextMenu.openAt(markerPill, mouse.x, mouse.y)
                                            } else {
                                                tl.seekRecordingMarker(markerPill.modelData.id)
                                            }
                                        }
                                        onDoubleClicked: mouse => {
                                            if (mouse.button === Qt.LeftButton) {
                                                rulerBand.renameMarkerId = markerPill.modelData.id
                                                rulerBand.renameInitialText = markerPill.modelData.rawLabel || markerPill.modelData.label
                                                markerRenameInput.text = rulerBand.renameInitialText
                                                markerRenamePopup.x = Math.max(4, Math.min(rulerBand.width - markerRenamePopup.width - 4, markerPill.x))
                                                markerRenamePopup.open()
                                                markerRenameInput.forceActiveFocus()
                                                markerRenameInput.selectAll()
                                            }
                                        }
                                    }
                                }
                            }

                            // Selective timeline pre-render cache indicator strip directly under the ruler.
                            Repeater {
                                model: tl.preRenderRanges
                                delegate: Rectangle {
                                    required property var modelData
                                    readonly property real startX: root.timeToX(modelData.startTime)
                                    readonly property real endX: root.timeToX(modelData.endTime)
                                    x: startX
                                    y: rulerBand.height - 3
                                    width: Math.max(4, endX - startX)
                                    height: 3
                                    radius: 1
                                    z: 7
                                    color: modelData.ready ? "#22C55E" : "#F59E0B"
                                    opacity: modelData.ready ? 0.92 : 0.85
                                }
                            }

                            QtObject {
                                id: rulerContextMenu
                                function openAt(anchor, mx, my) {
                                    const hasMarker = rulerBand.contextMarkerId.length > 0
                                    const markerId = rulerBand.contextMarkerId
                                    timelineContextMenu.popupAt(anchor, mx, my, [
                                        { text: qsTr("在此处添加标记"), action: function() { tl.addMarkerAt(editor.outputTime, 0.0, "") } },
                                        { text: qsTr("标记为已完成"), visible: hasMarker, action: function() { tl.setMarkerStatus(markerId, "done") } },
                                        { text: qsTr("预渲染标记范围"), visible: hasMarker, action: function() { tl.preRenderMarkerRange(markerId) } },
                                        { text: qsTr("删除此标记"), visible: hasMarker, danger: true, action: function() { tl.deleteMarker(markerId) } },
                                        { separator: true },
                                        { text: qsTr("预渲染选中范围"), action: function() { tl.preRenderSelectedClips() } },
                                        { text: qsTr("清除预渲染缓存"), visible: tl.preRenderRanges.length > 0, action: function() { tl.clearPreRenderCache() } },
                                        { separator: true, visible: tl.recordingMarkers.length > 0 },
                                        { text: qsTr("清除所有标记"), visible: tl.recordingMarkers.length > 0, danger: true, action: function() { tl.clearAllMarkers() } }
                                    ])
                                }
                            }

                            Popup {
                                id: markerRenamePopup
                                y: rulerBand.height + 2
                                width: 220
                                padding: 8
                                modal: false
                                focus: true
                                closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
                                background: Rectangle {
                                    radius: 8
                                    color: theme.panelRaised
                                    border.width: 1
                                    border.color: theme.controlBorder
                                }
                                Row {
                                    spacing: 6
                                    TextField {
                                        id: markerRenameInput
                                        width: 146
                                        height: 28
                                        placeholderText: qsTr("输入标记名称…")
                                        placeholderTextColor: theme.tertiaryText
                                        color: theme.primaryText
                                        selectionColor: Qt.alpha(theme.platinumAccent, 0.35)
                                        selectedTextColor: theme.primaryText
                                        font.family: theme.fontFamily
                                        font.pixelSize: 11
                                        leftPadding: 8
                                        rightPadding: 8
                                        background: Rectangle {
                                            radius: 6
                                            color: theme.controlWell
                                            border.width: 1
                                            border.color: markerRenameInput.activeFocus ? theme.platinumAccent : theme.controlBorder
                                        }
                                        onAccepted: {
                                            tl.renameMarker(rulerBand.renameMarkerId, text)
                                            markerRenamePopup.close()
                                        }
                                    }
                                    Rectangle {
                                        width: 48; height: 28; radius: 6
                                        color: markerOkMa.containsMouse ? Qt.alpha(theme.platinumAccent, 0.90) : theme.platinumAccent
                                        Text {
                                            anchors.centerIn: parent
                                            text: qsTr("确定")
                                            font.family: theme.fontFamily; font.pixelSize: 11; font.weight: Font.Medium
                                            color: theme.panelRaised
                                        }
                                        MouseArea {
                                            id: markerOkMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                tl.renameMarker(rulerBand.renameMarkerId, markerRenameInput.text)
                                                markerRenamePopup.close()
                                            }
                                        }
                                    }
                                }
                            }

                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.hairline }
                        }

                        // 2b. Primary Video Lane (filmstrip + merged waveform + cut seams).
                        Item {
                            id: primaryLane
                            width: parent.width
                            height: root.primaryH

                            Repeater {
                                model: tl.primarySegments
                                delegate: Item {
                                    id: segItem
                                    required property var modelData
                                    readonly property real segX: root.docXForTime(modelData.outputStart)
                                    readonly property real segW: Math.max(root.docXForTime(modelData.outputEnd) - segX, 8)
                                    x: segX + 1
                                    y: 5
                                    width: Math.max(segW - 2, 6)
                                    height: primaryLane.height - 10
                                    clip: true

                                    Rectangle {
                                        anchors.fill: parent
                                        radius: 8
                                        color: theme.panelRaised
                                        border.width: segItem.modelData.selected ? 2 : (segItem.modelData.multiSelected ? 1.5 : 1)
                                        border.color: segItem.modelData.selected ? theme.platinumAccent
                                                    : segItem.modelData.multiSelected ? Qt.alpha(theme.platinumAccent, 0.7)
                                                    : theme.controlBorder
                                    }

                                    // Filmstrip strip (upper area or full height).
                                    TimelineFilmstripItem {
                                        x: 1; y: 1
                                        width: Math.max(parent.width - 2, 0)
                                        height: tl.usesWaveformClips ? 0 : Math.max(parent.height - (tl.hasAudioWaveforms ? 22 : 2), 0)
                                        visible: !tl.usesWaveformClips
                                        controller: tl
                                        sourceStart: segItem.modelData.sourceStart
                                        sourceDuration: segItem.modelData.sourceDuration
                                        visibleLower: Math.max(trackScroll.contentX - segItem.x, 0)
                                        visibleUpper: Math.min(trackScroll.contentX + trackScroll.width - segItem.x, width)
                                        revision: tl.filmstripRevision
                                    }

                                    // Merged audio waveform strip (viewport-clipped so FBO width stays O(viewport)).
                                    TimelineWaveformItem {
                                        readonly property real fullW: Math.max(parent.width - 2, 0)
                                        readonly property real visL: Math.min(Math.max(trackScroll.contentX - segItem.x - 1, 0), fullW)
                                        readonly property real visU: Math.min(Math.max(trackScroll.contentX + trackScroll.width - segItem.x - 1, visL), fullW)
                                        readonly property real visW: Math.max(visU - visL, 0)
                                        visible: tl.hasAudioWaveforms && visW > 0.5
                                        x: 1 + visL
                                        y: tl.usesWaveformClips ? 2 : parent.height - 21
                                        width: visW
                                        height: tl.usesWaveformClips ? Math.max(parent.height - 4, 0) : 20
                                        controller: tl
                                        outputStart: segItem.modelData.outputStart + (fullW > 0 ? segItem.modelData.outputDuration * (visL / fullW) : 0)
                                        outputDuration: fullW > 0 ? segItem.modelData.outputDuration * (visW / fullW) : 0
                                        expansion: tl.usesWaveformClips ? 1.0 : 0.0
                                        waveColor: theme.waveformInk
                                        revision: tl.waveformRevision
                                    }

                                    // Multi-recording source color accent bar (Batch C).
                                    Rectangle {
                                        visible: (segItem.modelData.colorIndex !== undefined) && segItem.modelData.colorIndex >= 0
                                        anchors.top: parent.top; anchors.left: parent.left; anchors.right: parent.right
                                        anchors.margins: 1
                                        height: 3; radius: 2
                                        color: root.sourceAccentColor(segItem.modelData.colorIndex)
                                    }

                                    // Multi-source title badge & detached audio indicator.
                                    Row {
                                        x: 6; y: 6; spacing: 4
                                        Rectangle {
                                            visible: (segItem.modelData.colorIndex !== undefined) && segItem.modelData.colorIndex >= 0 && segItem.width > 56
                                            height: 18; width: Math.min(srcTitleTxt.implicitWidth + 10, segItem.width - 14); radius: 5
                                            color: Qt.alpha(root.sourceAccentColor(segItem.modelData.colorIndex), 0.85)
                                            clip: true
                                            Text {
                                                id: srcTitleTxt; anchors.centerIn: parent
                                                text: segItem.modelData.sourceTitle || ""
                                                font.family: theme.fontFamily; font.pointSize: 7.5; font.weight: Font.Medium
                                                color: "#FFFFFF"
                                            }
                                        }
                                        Rectangle {
                                            visible: Math.abs(segItem.modelData.playbackRate - 1.0) > 0.01
                                            height: 18; width: rateTxt.implicitWidth + 10; radius: 5
                                            color: Qt.rgba(0, 0, 0, 0.58)
                                            Text {
                                                id: rateTxt; anchors.centerIn: parent
                                                text: Number(segItem.modelData.playbackRate).toFixed(2).replace(/\.?0+$/, "") + "×"
                                                font.family: "Consolas"; font.pointSize: 7.75; font.weight: Font.DemiBold
                                                color: "#FFFFFF"
                                            }
                                        }
                                        Rectangle {
                                            visible: !!segItem.modelData.audioDetached && segItem.width > 64
                                            height: 18; width: detTxt.implicitWidth + 10; radius: 5
                                            color: Qt.rgba(16 / 255, 185 / 255, 129 / 255, 0.82)
                                            Text {
                                                id: detTxt; anchors.centerIn: parent
                                                text: qsTr("音频已分离")
                                                font.family: theme.fontFamily; font.pointSize: 7.25; font.weight: Font.Medium
                                                color: "#FFFFFF"
                                            }
                                        }
                                    }

                                    // Click to select, Alt+Click to split, drag horizontally to reorder using leading/trailing edge.
                                    MouseArea {
                                        anchors.fill: parent
                                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                                        property real pressDocX: 0
                                        property bool draggingReorder: false
                                        onPressed: mouse => {
                                            if (mouse.button === Qt.LeftButton) {
                                                pressDocX = mapToItem(docCanvas, mouse.x, 0).x
                                                draggingReorder = false
                                            }
                                        }
                                        onPositionChanged: mouse => {
                                            if (!(mouse.buttons & Qt.LeftButton) || tl.primarySegments.length <= 1)
                                                return
                                            const curDocX = mapToItem(docCanvas, mouse.x, 0).x
                                            const dx = curDocX - pressDocX
                                            if (!draggingReorder && Math.abs(dx) >= 8) {
                                                draggingReorder = true
                                                trackScroll.primaryReorderActive = true
                                                trackScroll.primaryReorderId = segItem.modelData.id
                                            }
                                            if (draggingReorder) {
                                                const deltaSec = root.timeForDocX(pressDocX + dx) - root.timeForDocX(pressDocX)
                                                trackScroll.primaryReorderTargetIndex =
                                                    tl.previewPrimaryReorderIndex(segItem.modelData.id, deltaSec)
                                            }
                                        }
                                        onReleased: mouse => {
                                            if (draggingReorder) {
                                                const targetIdx = trackScroll.primaryReorderTargetIndex
                                                draggingReorder = false
                                                trackScroll.primaryReorderActive = false
                                                trackScroll.primaryReorderId = ""
                                                trackScroll.primaryReorderTargetIndex = -1
                                                if (targetIdx >= 0)
                                                    tl.reorderPrimarySegment(segItem.modelData.id, targetIdx)
                                            }
                                        }
                                        onCanceled: {
                                            draggingReorder = false
                                            trackScroll.primaryReorderActive = false
                                            trackScroll.primaryReorderId = ""
                                            trackScroll.primaryReorderTargetIndex = -1
                                        }
                                        onClicked: mouse => {
                                            if (draggingReorder) return
                                            if (mouse.button === Qt.RightButton) {
                                                tl.selectPrimarySegment(segItem.modelData.id, false, false)
                                                const sid = segItem.modelData.id
                                                const detached = !!segItem.modelData.audioDetached
                                                timelineContextMenu.popupAt(segItem, mouse.x, mouse.y, [
                                                    { text: qsTr("在播放头处分割"), shortcut: "S", action: function() { tl.splitAtPlayhead() } },
                                                    { text: qsTr("在播放头处定格"), enabled: tl.canFreeze, action: function() { tl.freezePrimarySegmentAtPlayhead(sid) } },
                                                    { text: qsTr("分离音频"), visible: !detached, enabled: tl.hasAudioWaveforms, action: function() { tl.detachAudioFromSegment(sid) } },
                                                    { text: qsTr("重新关联到原视频"), visible: detached, action: function() { tl.reattachAudioForId(sid) } },
                                                    { separator: true },
                                                    { text: "0.5×", action: function() { tl.setPrimarySegmentRate(sid, 0.5) } },
                                                    { text: "1×", action: function() { tl.setPrimarySegmentRate(sid, 1.0) } },
                                                    { text: "1.5×", action: function() { tl.setPrimarySegmentRate(sid, 1.5) } },
                                                    { text: "2×", action: function() { tl.setPrimarySegmentRate(sid, 2.0) } },
                                                    { separator: true },
                                                    { text: qsTr("删除主片段"), danger: true, action: function() { tl.removePrimarySegmentById(sid) } }
                                                ])
                                                return
                                            }
                                            if (mouse.modifiers & Qt.AltModifier) {
                                                const clickTime = root.timeForDocX(segItem.x + mouse.x)
                                                tl.splitPrimaryAt(clickTime)
                                            } else {
                                                tl.selectPrimarySegment(segItem.modelData.id,
                                                                        (mouse.modifiers & Qt.ShiftModifier) !== 0,
                                                                        (mouse.modifiers & Qt.ControlModifier) !== 0)
                                            }
                                        }
                                    }

                                    // Left trim handle.
                                    Rectangle {
                                        visible: segItem.modelData.selected && segItem.width > 24
                                        x: 2; anchors.verticalCenter: parent.verticalCenter
                                        width: 4; height: 22; radius: 2
                                        color: theme.platinumAccent
                                        MouseArea {
                                            anchors.fill: parent; anchors.margins: -4
                                            preventStealing: true
                                            cursorShape: Qt.SizeHorCursor
                                            property real startDocX: 0
                                            onPressed: mouse => { startDocX = mapToItem(docCanvas, mouse.x, 0).x }
                                            onReleased: mouse => {
                                                const endDocX = mapToItem(docCanvas, mouse.x, 0).x
                                                if (Math.abs(endDocX - startDocX) > 3)
                                                    tl.trimPrimaryEdge(segItem.modelData.id, "left", root.timeForDocX(endDocX))
                                            }
                                        }
                                    }

                                    // Right trim handle.
                                    Rectangle {
                                        visible: segItem.modelData.selected && segItem.width > 24
                                        anchors.right: parent.right; anchors.rightMargin: 2
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 4; height: 22; radius: 2
                                        color: theme.platinumAccent
                                        MouseArea {
                                            anchors.fill: parent; anchors.margins: -4
                                            preventStealing: true
                                            cursorShape: Qt.SizeHorCursor
                                            property real startDocX: 0
                                            onPressed: mouse => { startDocX = mapToItem(docCanvas, mouse.x, 0).x }
                                            onReleased: mouse => {
                                                const endDocX = mapToItem(docCanvas, mouse.x, 0).x
                                                if (Math.abs(endDocX - startDocX) > 3)
                                                    tl.trimPrimaryEdge(segItem.modelData.id, "right", root.timeForDocX(endDocX))
                                            }
                                        }
                                    }

                                    // Right trim handle replaced segMenu cleanly.
                                }
                            }

                            // Cut seam merge / restore pill buttons.
                            Repeater {
                                model: tl.cutSeams
                                delegate: Item {
                                    id: seam
                                    required property var modelData
                                    visible: modelData.canMerge || modelData.hasGap
                                    x: root.docXForTime(modelData.outputTime) - 10
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 20; height: 20; z: 5
                                    Rectangle {
                                        anchors.fill: parent; radius: 10
                                        color: theme.base
                                        border.width: 1
                                        border.color: seamArea.containsMouse ? theme.platinumAccent : theme.controlBorder
                                    }
                                    AppLineIcon {
                                        anchors.centerIn: parent; width: 11; height: 11
                                        kind: seam.modelData.canMerge ? "link" : "refresh"
                                        color: theme.primaryText
                                    }
                                    MouseArea {
                                        id: seamArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            if (seam.modelData.canMerge)
                                                tl.mergeAdjacentSegments(seam.modelData.previousId, seam.modelData.nextId)
                                            else if (seam.modelData.hasGap)
                                                tl.restoreCutGap(seam.modelData.previousId, seam.modelData.nextId)
                                        }
                                    }
                                }
                            }

                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.hairline }
                        }

                        // 2c. Zoom Lane (lime green).
                        Item {
                            id: zoomLane
                            visible: tl.showsZoomTrack
                            width: parent.width
                            height: tl.showsZoomTrack ? root.laneH : 0

                            Rectangle {
                                visible: tl.zoomClips.length === 0
                                x: trackScroll.contentX + 20; anchors.verticalCenter: parent.verticalCenter
                                height: 24; width: zHintRow.implicitWidth + 20; radius: 12
                                color: Qt.alpha(theme.chrome, 0.03)
                                border.width: 1; border.color: Qt.alpha(theme.chrome, 0.12)
                                Row {
                                    id: zHintRow; anchors.centerIn: parent; spacing: 6
                                    AppLineIcon { width: 11; height: 11; anchors.verticalCenter: parent.verticalCenter; kind: "plus"; color: theme.tertiaryText }
                                    Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("单击或拖拽添加"); font.family: theme.fontFamily; font.pointSize: 8.25; color: theme.tertiaryText }
                                }
                            }

                            // Draft creation bar.
                            Rectangle {
                                visible: root.createLane === "zoom" && Math.abs(root.createEnd - root.createStart) > 0.01
                                x: root.docXForTime(Math.min(root.createStart, root.createEnd))
                                y: 4; height: parent.height - 8; radius: 8
                                width: Math.max(Math.abs(root.docXForTime(root.createEnd) - root.docXForTime(root.createStart)), 6)
                                color: theme.trackZoomSoft
                                border.width: 1; border.color: theme.trackZoomStroke
                            }

                            // Visual-only clips (interaction handled by persistent zoomLaneMa so Repeater rebuilds never cancel drags).
                            Repeater {
                                model: tl.zoomClips
                                delegate: Item {
                                    id: zClip
                                    required property var modelData
                                    x: root.docXForTime(modelData.startTime)
                                    y: 4
                                    width: Math.max(root.docXForTime(modelData.endTime) - x, 14)
                                    height: zoomLane.height - 8
                                    z: modelData.selected ? 3 : 1

                                    Rectangle {
                                        anchors.fill: parent; radius: 8
                                        color: theme.trackZoomSoft
                                        border.width: (zClip.modelData.selected || zClip.modelData.multiSelected) ? 1.5 : 1
                                        border.color: zClip.modelData.selected ? theme.trackZoomStroke
                                                    : zClip.modelData.multiSelected ? theme.platinumAccent
                                                    : Qt.alpha(theme.trackZoomStroke, 0.45)
                                    }

                                    Text {
                                        anchors.centerIn: parent
                                        visible: parent.width > 36
                                        text: parent.width > 86 ? (qsTr("缩放") + " " + zClip.modelData.scaleLabel + " · " + qsTr(zClip.modelData.originLabel)) : zClip.modelData.scaleLabel
                                        font.family: theme.fontFamily; font.pointSize: 8.25; font.weight: Font.Medium
                                        color: theme.trackZoomSoftInk
                                        elide: Text.ElideRight
                                    }

                                    Rectangle {
                                        visible: zClip.modelData.selected || (zoomLaneMa.hoverId === zClip.modelData.id && zClip.width >= 22)
                                        x: 2; anchors.verticalCenter: parent.verticalCenter
                                        width: 3; height: 14; radius: 1.5; color: theme.trackZoomStroke
                                    }
                                    Rectangle {
                                        visible: zClip.modelData.selected || (zoomLaneMa.hoverId === zClip.modelData.id && zClip.width >= 22)
                                        anchors.right: parent.right; anchors.rightMargin: 2; anchors.verticalCenter: parent.verticalCenter
                                        width: 3; height: 14; radius: 1.5; color: theme.trackZoomStroke
                                    }
                                }
                            }

                            // Persistent lane-level MouseArea: handles click/drag create, clip select, move, and edge resize without ever losing grab.
                            MouseArea {
                                id: zoomLaneMa
                                anchors.fill: parent
                                z: 10
                                hoverEnabled: true
                                preventStealing: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                property string activeMode: ""   // "create" | "move" | "leading" | "trailing"
                                property string activeId: ""
                                property real startDocX: 0
                                property bool dragStarted: false
                                property string hoverId: ""
                                property string hoverMode: ""
                                property string menuClipId: ""
                                property real menuClickTime: 0
                                cursorShape: {
                                    const m = pressed ? activeMode : hoverMode
                                    if (m === "leading" || m === "trailing") return Qt.SizeHorCursor
                                    if (m === "move") return pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                    return Qt.PointingHandCursor
                                }
                                onPressed: mouse => {
                                    const hit = root.hitTestClip(tl.zoomClips, mouse.x)
                                    if (mouse.button === Qt.RightButton) {
                                        menuClickTime = root.timeForDocX(mouse.x)
                                        if (hit) {
                                            menuClipId = hit.clip.id
                                            tl.selectZoom(hit.clip.id)
                                        } else {
                                            menuClipId = ""
                                        }
                                        timelineContextMenu.popupAt(zoomLaneMa, mouse.x, mouse.y, [
                                            { text: qsTr("在此处添加缩放动画"), visible: zoomLaneMa.menuClipId === "", action: function() { tl.createZoomRange(zoomLaneMa.menuClickTime, zoomLaneMa.menuClickTime) } },
                                            { text: qsTr("复制片段"), visible: zoomLaneMa.menuClipId !== "", shortcut: "Ctrl+C", action: function() { tl.copySelectedClip() } },
                                            { text: qsTr("粘贴片段"), enabled: tl.hasCopiedClip, shortcut: "Ctrl+V", action: function() { tl.pasteClipAtPlayhead() } },
                                            { text: qsTr("粘贴属性"), visible: zoomLaneMa.menuClipId !== "", enabled: tl.canPasteAttributes, action: function() { tl.pasteAttributesToSelection() } },
                                            { separator: true, visible: zoomLaneMa.menuClipId !== "" },
                                            { text: qsTr("删除缩放动画"), visible: zoomLaneMa.menuClipId !== "", danger: true, action: function() { tl.removeZoomById(zoomLaneMa.menuClipId) } }
                                        ])
                                        return
                                    }
                                    startDocX = mouse.x
                                    dragStarted = false
                                    if (hit) {
                                        activeId = hit.clip.id
                                        activeMode = hit.mode
                                        if (hit.mode === "leading" || hit.mode === "trailing") {
                                            dragStarted = true
                                            tl.beginZoomDrag(activeId, activeMode)
                                        }
                                    } else {
                                        activeId = ""
                                        activeMode = "create"
                                        root.createLane = "zoom"
                                        root.createStart = root.timeForDocX(mouse.x)
                                        root.createEnd = root.createStart
                                    }
                                }
                                onPositionChanged: mouse => {
                                    if (!pressed) {
                                        const hit = root.hitTestClip(tl.zoomClips, mouse.x)
                                        hoverId = hit ? hit.clip.id : ""
                                        hoverMode = hit ? hit.mode : ""
                                        return
                                    }
                                    if (activeMode === "create" && root.createLane === "zoom") {
                                        root.createEnd = root.timeForDocX(mouse.x)
                                        return
                                    }
                                    if (activeMode === "move" || activeMode === "leading" || activeMode === "trailing") {
                                        if (!dragStarted && Math.abs(mouse.x - startDocX) >= 3) {
                                            dragStarted = true
                                            tl.beginZoomDrag(activeId, activeMode)
                                        }
                                        if (dragStarted) {
                                            const dt = ((mouse.x - startDocX) / Math.max(root.docWidth, 1)) * tl.duration
                                            tl.updateZoomDrag(dt, root.docWidth, (mouse.modifiers & Qt.ShiftModifier) !== 0)
                                        }
                                    }
                                }
                                onReleased: mouse => {
                                    if (activeMode === "create") {
                                        const moved = Math.abs(mouse.x - startDocX)
                                        const s = root.createStart
                                        const e = moved >= 4 ? root.createEnd : s
                                        root.createLane = ""
                                        tl.createZoomRange(s, e)
                                    } else if (activeMode === "move" || activeMode === "leading" || activeMode === "trailing") {
                                        if (dragStarted) tl.endZoomDrag(true)
                                        else if (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier))
                                            tl.toggleClipMultiSelection("zoom", activeId)
                                        else tl.selectZoom(activeId)
                                    }
                                    activeMode = ""; activeId = ""; dragStarted = false
                                }
                                onCanceled: {
                                    if (activeMode === "create") root.createLane = ""
                                    else if (dragStarted) tl.endZoomDrag(false)
                                    activeMode = ""; activeId = ""; dragStarted = false
                                }
                                onExited: if (!pressed) { hoverId = ""; hoverMode = "" }
                            }

                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.hairline }
                        }

                        // 2d. Screen 3D Motion Lane (amber).
                        Item {
                            id: screenMotionLane
                            visible: tl.showsScreenMotionTrack
                            width: parent.width
                            height: tl.showsScreenMotionTrack ? root.laneH : 0

                            Rectangle {
                                visible: root.createLane === "screen" && Math.abs(root.createEnd - root.createStart) > 0.01
                                x: root.docXForTime(Math.min(root.createStart, root.createEnd))
                                y: 4; height: parent.height - 8; radius: 8
                                width: Math.max(Math.abs(root.docXForTime(root.createEnd) - root.docXForTime(root.createStart)), 6)
                                color: theme.trackScreenMotionSoft
                                border.width: 1; border.color: theme.trackScreenMotionStroke
                            }

                            Repeater {
                                model: tl.screenMotionClips
                                delegate: Item {
                                    id: smClip
                                    required property var modelData
                                    x: root.docXForTime(modelData.startTime); y: 4
                                    width: Math.max(root.docXForTime(modelData.endTime) - x, 14)
                                    height: screenMotionLane.height - 8
                                    z: modelData.selected ? 3 : 1
                                    Rectangle {
                                        anchors.fill: parent; radius: 8
                                        color: theme.trackScreenMotionSoft
                                        border.width: (smClip.modelData.selected || smClip.modelData.multiSelected) ? 1.5 : 1
                                        border.color: smClip.modelData.selected ? theme.trackScreenMotionStroke
                                                    : smClip.modelData.multiSelected ? theme.platinumAccent
                                                    : Qt.alpha(theme.trackScreenMotionStroke, 0.45)
                                    }
                                    Text {
                                        anchors.centerIn: parent; visible: parent.width > 42
                                        text: qsTr(smClip.modelData.label)
                                        font.family: theme.fontFamily; font.pointSize: 8.25; font.weight: Font.Medium
                                        color: theme.trackScreenMotionSoftInk
                                    }
                                    Rectangle {
                                        visible: smClip.modelData.selected || (smLaneMa.hoverId === smClip.modelData.id && smClip.width >= 22)
                                        x: 2; anchors.verticalCenter: parent.verticalCenter
                                        width: 3; height: 14; radius: 1.5; color: theme.trackScreenMotionStroke
                                    }
                                    Rectangle {
                                        visible: smClip.modelData.selected || (smLaneMa.hoverId === smClip.modelData.id && smClip.width >= 22)
                                        anchors.right: parent.right; anchors.rightMargin: 2; anchors.verticalCenter: parent.verticalCenter
                                        width: 3; height: 14; radius: 1.5; color: theme.trackScreenMotionStroke
                                    }
                                }
                            }

                            MouseArea {
                                id: smLaneMa
                                anchors.fill: parent
                                z: 10
                                hoverEnabled: true
                                preventStealing: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                property string activeMode: ""
                                property string activeId: ""
                                property real startDocX: 0
                                property bool dragStarted: false
                                property string hoverId: ""
                                property string hoverMode: ""
                                property string menuClipId: ""
                                property real menuClickTime: 0
                                cursorShape: {
                                    const m = pressed ? activeMode : hoverMode
                                    if (m === "leading" || m === "trailing") return Qt.SizeHorCursor
                                    if (m === "move") return pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                    return Qt.PointingHandCursor
                                }
                                onPressed: mouse => {
                                    const hit = root.hitTestClip(tl.screenMotionClips, mouse.x)
                                    if (mouse.button === Qt.RightButton) {
                                        menuClickTime = root.timeForDocX(mouse.x)
                                        if (hit) { menuClipId = hit.clip.id; tl.selectScreenMotion(hit.clip.id) }
                                        else menuClipId = ""
                                        timelineContextMenu.popupAt(smLaneMa, mouse.x, mouse.y, [
                                            { text: qsTr("在此处添加屏幕 3D"), visible: smLaneMa.menuClipId === "", action: function() { tl.createMotionRange("screen", smLaneMa.menuClickTime, smLaneMa.menuClickTime) } },
                                            { text: qsTr("复制片段"), visible: smLaneMa.menuClipId !== "", shortcut: "Ctrl+C", action: function() { tl.copySelectedClip() } },
                                            { text: qsTr("粘贴片段"), enabled: tl.hasCopiedClip, shortcut: "Ctrl+V", action: function() { tl.pasteClipAtPlayhead() } },
                                            { text: qsTr("粘贴属性"), visible: smLaneMa.menuClipId !== "", enabled: tl.canPasteAttributes, action: function() { tl.pasteAttributesToSelection() } },
                                            { separator: true, visible: smLaneMa.menuClipId !== "" },
                                            { text: qsTr("删除屏幕 3D"), visible: smLaneMa.menuClipId !== "", danger: true, action: function() { tl.removeMotionById("screen", smLaneMa.menuClipId) } }
                                        ])
                                        return
                                    }
                                    startDocX = mouse.x; dragStarted = false
                                    if (hit) {
                                        activeId = hit.clip.id; activeMode = hit.mode
                                        if (hit.mode === "leading" || hit.mode === "trailing") {
                                            dragStarted = true; tl.beginMotionDrag("screen", activeId, activeMode)
                                        }
                                    } else {
                                        activeId = ""; activeMode = "create"
                                        root.createLane = "screen"; root.createStart = root.timeForDocX(mouse.x); root.createEnd = root.createStart
                                    }
                                }
                                onPositionChanged: mouse => {
                                    if (!pressed) {
                                        const hit = root.hitTestClip(tl.screenMotionClips, mouse.x)
                                        hoverId = hit ? hit.clip.id : ""; hoverMode = hit ? hit.mode : ""; return
                                    }
                                    if (activeMode === "create" && root.createLane === "screen") { root.createEnd = root.timeForDocX(mouse.x); return }
                                    if (activeMode === "move" || activeMode === "leading" || activeMode === "trailing") {
                                        if (!dragStarted && Math.abs(mouse.x - startDocX) >= 3) { dragStarted = true; tl.beginMotionDrag("screen", activeId, activeMode) }
                                        if (dragStarted) tl.updateMotionDrag(((mouse.x - startDocX) / Math.max(root.docWidth, 1)) * tl.duration, root.docWidth, (mouse.modifiers & Qt.ShiftModifier) !== 0)
                                    }
                                }
                                onReleased: mouse => {
                                    if (activeMode === "create") {
                                        const s = root.createStart; const e = Math.abs(mouse.x - startDocX) >= 4 ? root.createEnd : s
                                        root.createLane = ""; tl.createMotionRange("screen", s, e)
                                    } else if (activeMode === "move" || activeMode === "leading" || activeMode === "trailing") {
                                        if (dragStarted) tl.endMotionDrag(true)
                                        else if (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier))
                                            tl.toggleClipMultiSelection("screenMotion", activeId)
                                        else tl.selectScreenMotion(activeId)
                                    }
                                    activeMode = ""; activeId = ""; dragStarted = false
                                }
                                onCanceled: {
                                    if (activeMode === "create") root.createLane = ""
                                    else if (dragStarted) tl.endMotionDrag(false)
                                    activeMode = ""; activeId = ""; dragStarted = false
                                }
                                onExited: if (!pressed) { hoverId = ""; hoverMode = "" }
                            }

                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.hairline }
                        }

                        // 2e. Camera Motion Lane (coral).
                        Item {
                            id: camMotionLane
                            visible: tl.showsCameraMotionTrack
                            width: parent.width
                            height: tl.showsCameraMotionTrack ? root.laneH : 0

                            Rectangle {
                                visible: root.createLane === "camera" && Math.abs(root.createEnd - root.createStart) > 0.01
                                x: root.docXForTime(Math.min(root.createStart, root.createEnd))
                                y: 4; height: parent.height - 8; radius: 8
                                width: Math.max(Math.abs(root.docXForTime(root.createEnd) - root.docXForTime(root.createStart)), 6)
                                color: theme.trackCameraMotionSoft
                                border.width: 1; border.color: theme.trackCameraMotionStroke
                            }

                            Repeater {
                                model: tl.cameraMotionClips
                                delegate: Item {
                                    id: cmClip
                                    required property var modelData
                                    x: root.docXForTime(modelData.startTime); y: 4
                                    width: Math.max(root.docXForTime(modelData.endTime) - x, 14)
                                    height: camMotionLane.height - 8
                                    z: modelData.selected ? 3 : 1
                                    Rectangle {
                                        anchors.fill: parent; radius: 8
                                        color: theme.trackCameraMotionSoft
                                        border.width: (cmClip.modelData.selected || cmClip.modelData.multiSelected) ? 1.5 : 1
                                        border.color: cmClip.modelData.selected ? theme.trackCameraMotionStroke
                                                    : cmClip.modelData.multiSelected ? theme.platinumAccent
                                                    : Qt.alpha(theme.trackCameraMotionStroke, 0.45)
                                    }
                                    Text {
                                        anchors.centerIn: parent; visible: parent.width > 42
                                        text: qsTr(cmClip.modelData.label)
                                        font.family: theme.fontFamily; font.pointSize: 8.25; font.weight: Font.Medium
                                        color: theme.trackCameraMotionSoftInk
                                    }
                                    Rectangle {
                                        visible: cmClip.modelData.selected || (cmLaneMa.hoverId === cmClip.modelData.id && cmClip.width >= 22)
                                        x: 2; anchors.verticalCenter: parent.verticalCenter
                                        width: 3; height: 14; radius: 1.5; color: theme.trackCameraMotionStroke
                                    }
                                    Rectangle {
                                        visible: cmClip.modelData.selected || (cmLaneMa.hoverId === cmClip.modelData.id && cmClip.width >= 22)
                                        anchors.right: parent.right; anchors.rightMargin: 2; anchors.verticalCenter: parent.verticalCenter
                                        width: 3; height: 14; radius: 1.5; color: theme.trackCameraMotionStroke
                                    }
                                }
                            }

                            MouseArea {
                                id: cmLaneMa
                                anchors.fill: parent
                                z: 10
                                hoverEnabled: true
                                preventStealing: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                property string activeMode: ""
                                property string activeId: ""
                                property real startDocX: 0
                                property bool dragStarted: false
                                property string hoverId: ""
                                property string hoverMode: ""
                                property string menuClipId: ""
                                property real menuClickTime: 0
                                cursorShape: {
                                    const m = pressed ? activeMode : hoverMode
                                    if (m === "leading" || m === "trailing") return Qt.SizeHorCursor
                                    if (m === "move") return pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                    return Qt.PointingHandCursor
                                }
                                onPressed: mouse => {
                                    const hit = root.hitTestClip(tl.cameraMotionClips, mouse.x)
                                    if (mouse.button === Qt.RightButton) {
                                        menuClickTime = root.timeForDocX(mouse.x)
                                        if (hit) { menuClipId = hit.clip.id; tl.selectCameraMotion(hit.clip.id) }
                                        else menuClipId = ""
                                        timelineContextMenu.popupAt(cmLaneMa, mouse.x, mouse.y, [
                                            { text: qsTr("在此处添加摄像运动"), visible: cmLaneMa.menuClipId === "", action: function() { tl.createMotionRange("camera", cmLaneMa.menuClickTime, cmLaneMa.menuClickTime) } },
                                            { text: qsTr("复制片段"), visible: cmLaneMa.menuClipId !== "", shortcut: "Ctrl+C", action: function() { tl.copySelectedClip() } },
                                            { text: qsTr("粘贴片段"), enabled: tl.hasCopiedClip, shortcut: "Ctrl+V", action: function() { tl.pasteClipAtPlayhead() } },
                                            { text: qsTr("粘贴属性"), visible: cmLaneMa.menuClipId !== "", enabled: tl.canPasteAttributes, action: function() { tl.pasteAttributesToSelection() } },
                                            { separator: true, visible: cmLaneMa.menuClipId !== "" },
                                            { text: qsTr("删除摄像运动"), visible: cmLaneMa.menuClipId !== "", danger: true, action: function() { tl.removeMotionById("camera", cmLaneMa.menuClipId) } }
                                        ])
                                        return
                                    }
                                    startDocX = mouse.x; dragStarted = false
                                    if (hit) {
                                        activeId = hit.clip.id; activeMode = hit.mode
                                        if (hit.mode === "leading" || hit.mode === "trailing") {
                                            dragStarted = true; tl.beginMotionDrag("camera", activeId, activeMode)
                                        }
                                    } else {
                                        activeId = ""; activeMode = "create"
                                        root.createLane = "camera"; root.createStart = root.timeForDocX(mouse.x); root.createEnd = root.createStart
                                    }
                                }
                                onPositionChanged: mouse => {
                                    if (!pressed) {
                                        const hit = root.hitTestClip(tl.cameraMotionClips, mouse.x)
                                        hoverId = hit ? hit.clip.id : ""; hoverMode = hit ? hit.mode : ""; return
                                    }
                                    if (activeMode === "create" && root.createLane === "camera") { root.createEnd = root.timeForDocX(mouse.x); return }
                                    if (activeMode === "move" || activeMode === "leading" || activeMode === "trailing") {
                                        if (!dragStarted && Math.abs(mouse.x - startDocX) >= 3) { dragStarted = true; tl.beginMotionDrag("camera", activeId, activeMode) }
                                        if (dragStarted) tl.updateMotionDrag(((mouse.x - startDocX) / Math.max(root.docWidth, 1)) * tl.duration, root.docWidth, (mouse.modifiers & Qt.ShiftModifier) !== 0)
                                    }
                                }
                                onReleased: mouse => {
                                    if (activeMode === "create") {
                                        const s = root.createStart; const e = Math.abs(mouse.x - startDocX) >= 4 ? root.createEnd : s
                                        root.createLane = ""; tl.createMotionRange("camera", s, e)
                                    } else if (activeMode === "move" || activeMode === "leading" || activeMode === "trailing") {
                                        if (dragStarted) tl.endMotionDrag(true)
                                        else if (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier))
                                            tl.toggleClipMultiSelection("cameraMotion", activeId)
                                        else tl.selectCameraMotion(activeId)
                                    }
                                    activeMode = ""; activeId = ""; dragStarted = false
                                }
                                onCanceled: {
                                    if (activeMode === "create") root.createLane = ""
                                    else if (dragStarted) tl.endMotionDrag(false)
                                    activeMode = ""; activeId = ""; dragStarted = false
                                }
                                onExited: if (!pressed) { hoverId = ""; hoverMode = "" }
                            }

                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.hairline }
                        }

                        // 2f. Overlay Lane (teal: mosaics + stickers).
                        Item {
                            id: overlayLane
                            visible: tl.showsOverlayTrack
                            width: parent.width
                            height: tl.showsOverlayTrack ? root.laneH : 0

                            Repeater {
                                model: tl.overlayClips
                                delegate: Item {
                                    id: ovClip
                                    required property var modelData
                                    x: root.docXForTime(modelData.startTime); y: 4
                                    width: Math.max(root.docXForTime(modelData.endTime) - x, 14)
                                    height: overlayLane.height - 8
                                    z: modelData.selected ? 3 : 1
                                    Rectangle {
                                        anchors.fill: parent; radius: 8
                                        opacity: ovClip.modelData.kind === "keyboardHint" && ovClip.modelData.hidden ? 0.45 : 1.0
                                        color: ovClip.modelData.kind === "video" ? Qt.alpha("#8B5CF6", 0.22)
                                             : ovClip.modelData.kind === "animation" ? Qt.alpha("#38BDF8", 0.22)
                                             : ovClip.modelData.kind === "screenEffect" ? Qt.alpha("#F59E0B", 0.22)
                                             : ovClip.modelData.kind === "keyboardHint" ? Qt.alpha("#6366F1", 0.24)
                                             : theme.trackOverlaySoft
                                        border.width: (ovClip.modelData.selected || ovClip.modelData.multiSelected) ? 1.5 : 1
                                        border.color: ovClip.modelData.selected ? theme.trackOverlayStroke
                                                    : ovClip.modelData.multiSelected ? theme.platinumAccent
                                                    : (ovClip.modelData.kind === "video" ? Qt.alpha("#8B5CF6", 0.65)
                                                     : ovClip.modelData.kind === "animation" ? Qt.alpha("#38BDF8", 0.72)
                                                     : ovClip.modelData.kind === "screenEffect" ? Qt.alpha("#F59E0B", 0.72)
                                                     : ovClip.modelData.kind === "keyboardHint" ? Qt.alpha("#6366F1", 0.75)
                                                     : Qt.alpha(theme.trackOverlayStroke, 0.45))
                                    }
                                    Text {
                                        anchors.centerIn: parent; visible: parent.width > 34
                                        text: qsTr(ovClip.modelData.label)
                                        font.family: theme.fontFamily; font.pointSize: 8.25; font.weight: Font.Medium
                                        color: theme.trackOverlaySoftInk
                                    }
                                    Rectangle {
                                        visible: ovClip.modelData.selected || (ovLaneMa.hoverId === ovClip.modelData.id && ovClip.width >= 22)
                                        x: 2; anchors.verticalCenter: parent.verticalCenter
                                        width: 3; height: 14; radius: 1.5; color: theme.trackOverlayStroke
                                    }
                                    Rectangle {
                                        visible: ovClip.modelData.selected || (ovLaneMa.hoverId === ovClip.modelData.id && ovClip.width >= 22)
                                        anchors.right: parent.right; anchors.rightMargin: 2; anchors.verticalCenter: parent.verticalCenter
                                        width: 3; height: 14; radius: 1.5; color: theme.trackOverlayStroke
                                    }
                                }
                            }

                            MouseArea {
                                id: ovLaneMa
                                anchors.fill: parent
                                z: 10
                                hoverEnabled: true
                                preventStealing: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                property string activeMode: ""
                                property string activeId: ""
                                property string activeKind: ""
                                property real startDocX: 0
                                property bool dragStarted: false
                                property string hoverId: ""
                                property string hoverMode: ""
                                property string menuClipId: ""
                                property string menuClipKind: ""
                                property bool menuAboveCamera: true
                                property bool menuKbHidden: false
                                property bool menuKbMuted: false
                                cursorShape: {
                                    const m = pressed ? activeMode : hoverMode
                                    if (m === "leading" || m === "trailing") return Qt.SizeHorCursor
                                    if (m === "move") return pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                    return Qt.ArrowCursor
                                }
                                onPressed: mouse => {
                                    const hit = root.hitTestClip(tl.overlayClips, mouse.x)
                                    if (mouse.button === Qt.RightButton) {
                                        if (hit) {
                                            menuClipId = hit.clip.id; menuClipKind = hit.clip.kind
                                            menuAboveCamera = hit.clip.aboveCamera !== false
                                            menuKbHidden = !!hit.clip.hidden
                                            menuKbMuted = !!hit.clip.muted
                                            if (hit.clip.kind !== "keyboardHint")
                                                tl.selectOverlay(hit.clip.kind, hit.clip.id)
                                        } else {
                                            menuClipId = ""; menuClipKind = ""
                                        }
                                        timelineContextMenu.popupAt(ovLaneMa, mouse.x, mouse.y, [
                                            { text: qsTr("在播放头添加画面特效选区"), visible: ovLaneMa.menuClipId === "", action: function() { tl.addScreenEffectClipAtPlayhead() } },
                                            { text: qsTr("复制片段"), visible: ovLaneMa.menuClipId !== "" && ovLaneMa.menuClipKind !== "screenEffect" && ovLaneMa.menuClipKind !== "keyboardHint", shortcut: "Ctrl+C", action: function() { tl.copySelectedClip() } },
                                            { text: qsTr("粘贴片段"), enabled: tl.hasCopiedClip, shortcut: "Ctrl+V", action: function() { tl.pasteClipAtPlayhead() } },
                                            { text: qsTr("粘贴属性"), visible: ovLaneMa.menuClipId !== "" && ovLaneMa.menuClipKind !== "screenEffect" && ovLaneMa.menuClipKind !== "keyboardHint", enabled: tl.canPasteAttributes, action: function() { tl.pasteAttributesToSelection() } },
                                            { text: ovLaneMa.menuKbHidden ? qsTr("显示键盘提示") : qsTr("隐藏键盘提示"), visible: ovLaneMa.menuClipKind === "keyboardHint", action: function() { tl.toggleKeyboardHintHidden(ovLaneMa.menuClipId) } },
                                            { text: ovLaneMa.menuKbMuted ? qsTr("恢复打字音效") : qsTr("静音打字音效"), visible: ovLaneMa.menuClipKind === "keyboardHint", action: function() { tl.toggleKeyboardHintMuted(ovLaneMa.menuClipId) } },
                                            { text: qsTr("在播放头处定格"), visible: ovLaneMa.menuClipKind === "video", action: function() { tl.freezeVideoOverlayAtPlayhead(ovLaneMa.menuClipId) } },
                                            { separator: true, visible: ovLaneMa.menuClipKind === "sticker" || ovLaneMa.menuClipKind === "video" || ovLaneMa.menuClipKind === "animation" },
                                            { text: ovLaneMa.menuAboveCamera ? qsTr("置于摄像头下方") : qsTr("置于摄像头上方"), visible: ovLaneMa.menuClipKind === "sticker" || ovLaneMa.menuClipKind === "video" || ovLaneMa.menuClipKind === "animation", action: function() { tl.setOverlayAboveCamera(ovLaneMa.menuClipKind, ovLaneMa.menuClipId, !ovLaneMa.menuAboveCamera) } },
                                            { separator: true, visible: ovLaneMa.menuClipId !== "" },
                                            { text: ovLaneMa.menuClipKind === "screenEffect" ? qsTr("删除画面特效选区") : ovLaneMa.menuClipKind === "keyboardHint" ? qsTr("删除键盘提示") : qsTr("删除叠加内容"), visible: ovLaneMa.menuClipId !== "", danger: true, action: function() { if (ovLaneMa.menuClipKind === "keyboardHint") tl.deleteKeyboardHint(ovLaneMa.menuClipId); else tl.removeOverlayById(ovLaneMa.menuClipKind, ovLaneMa.menuClipId) } }
                                        ])
                                        return
                                    }
                                    startDocX = mouse.x; dragStarted = false
                                    if (hit && hit.clip.kind !== "keyboardHint") {
                                        activeId = hit.clip.id; activeKind = hit.clip.kind; activeMode = hit.mode
                                        if (hit.mode === "leading" || hit.mode === "trailing") {
                                            dragStarted = true; tl.beginOverlayDrag(activeKind, activeId, activeMode)
                                        }
                                    } else if (hit && hit.clip.kind === "keyboardHint") {
                                        activeId = ""; activeKind = ""; activeMode = ""
                                    } else {
                                        activeId = ""; activeKind = ""; activeMode = "marquee"
                                        const pt = mapToItem(docCanvas, mouse.x, mouse.y)
                                        root.beginMarquee(pt.x, pt.y, (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0)
                                    }
                                }
                                onPositionChanged: mouse => {
                                    if (!pressed) {
                                        const hit = root.hitTestClip(tl.overlayClips, mouse.x)
                                        hoverId = hit ? hit.clip.id : ""; hoverMode = hit ? hit.mode : ""; return
                                    }
                                    if (activeMode === "marquee") {
                                        const pt = mapToItem(docCanvas, mouse.x, mouse.y)
                                        root.updateMarquee(pt.x, pt.y)
                                        return
                                    }
                                    if (activeMode === "move" || activeMode === "leading" || activeMode === "trailing") {
                                        if (!dragStarted && Math.abs(mouse.x - startDocX) >= 3) { dragStarted = true; tl.beginOverlayDrag(activeKind, activeId, activeMode) }
                                        if (dragStarted) tl.updateOverlayDrag(((mouse.x - startDocX) / Math.max(root.docWidth, 1)) * tl.duration, root.docWidth, (mouse.modifiers & Qt.ShiftModifier) !== 0)
                                    }
                                }
                                onReleased: mouse => {
                                    if (activeMode === "marquee") {
                                        if (Math.hypot(root.marqueeCurrX - root.marqueeStartX, root.marqueeCurrY - root.marqueeStartY) > 4)
                                            root.endMarquee()
                                        else {
                                            root.marqueeActive = false
                                            if (!(mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)))
                                                tl.clearSelection()
                                        }
                                    } else if (activeMode === "move" || activeMode === "leading" || activeMode === "trailing") {
                                        if (dragStarted) tl.endOverlayDrag(true)
                                        else if (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier))
                                            tl.toggleClipMultiSelection(activeKind, activeId)
                                        else tl.selectOverlay(activeKind, activeId)
                                    }
                                    activeMode = ""; activeId = ""; activeKind = ""; dragStarted = false
                                }
                                onCanceled: {
                                    if (activeMode === "marquee") root.marqueeActive = false
                                    if (dragStarted) tl.endOverlayDrag(false)
                                    activeMode = ""; activeId = ""; activeKind = ""; dragStarted = false
                                }
                                onExited: if (!pressed) { hoverId = ""; hoverMode = "" }
                            }

                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.hairline }
                        }

                        // 2f-bis. Independent Audio Track Lane (Detached Audio & Imported Audio Clips — Batch B).
                        Item {
                            id: audioLane
                            objectName: "editor.timeline.audio"
                            visible: tl.showsAudioTrack
                            width: parent.width
                            height: tl.showsAudioTrack ? root.laneH : 0

                            Repeater {
                                model: tl.audioClips
                                delegate: Item {
                                    id: audClip
                                    required property var modelData
                                    x: root.docXForTime(modelData.startTime); y: 4
                                    width: Math.max(root.docXForTime(modelData.endTime) - x, 14)
                                    height: audioLane.height - 8
                                    z: modelData.selected ? 3 : 1
                                    opacity: modelData.isMuted ? 0.45 : 1.0
                                    Rectangle {
                                        anchors.fill: parent; radius: 8
                                        color: Qt.alpha("#10B981", audClip.modelData.selected ? 0.28 : 0.16)
                                        border.width: (audClip.modelData.selected || audClip.modelData.multiSelected) ? 1.5 : 1
                                        border.color: audClip.modelData.selected ? "#10B981"
                                                    : audClip.modelData.multiSelected ? theme.platinumAccent
                                                    : Qt.alpha("#10B981", 0.52)
                                    }
                                    Row {
                                        anchors.centerIn: parent; spacing: 4
                                        visible: parent.width > 32
                                        AppLineIcon {
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: 11; height: 11
                                            kind: audClip.modelData.isMuted ? "speakerOff" : (audClip.modelData.isDetached ? "link" : "waveform")
                                            color: "#10B981"
                                        }
                                        Text {
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: audClip.modelData.label + (Math.abs((audClip.modelData.volume !== undefined ? audClip.modelData.volume : 1) - 1) > 0.02 ? (" · " + Math.round(audClip.modelData.volume * 100) + "%") : "")
                                            font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.Medium
                                            color: theme.primaryText
                                            elide: Text.ElideRight
                                        }
                                    }
                                    Rectangle {
                                        visible: audClip.modelData.selected || (audioLaneMa.hoverId === audClip.modelData.id && audClip.width >= 22)
                                        x: 2; anchors.verticalCenter: parent.verticalCenter
                                        width: 3; height: 14; radius: 1.5; color: "#10B981"
                                    }
                                    Rectangle {
                                        visible: audClip.modelData.selected || (audioLaneMa.hoverId === audClip.modelData.id && audClip.width >= 22)
                                        anchors.right: parent.right; anchors.rightMargin: 2; anchors.verticalCenter: parent.verticalCenter
                                        width: 3; height: 14; radius: 1.5; color: "#10B981"
                                    }
                                }
                            }

                            // Live voiceover recording bar with real-time RMS peaks.
                            Rectangle {
                                visible: tl.voiceoverRecording
                                x: root.docXForTime(tl.voiceoverStartTime)
                                y: 4
                                width: Math.max(root.docXForTime(tl.voiceoverStartTime + Math.max(tl.voiceoverDuration, 0.15)) - x, 28)
                                height: audioLane.height - 8
                                radius: 8
                                z: 5
                                color: Qt.alpha("#EF4444", 0.24)
                                border.width: 1.5; border.color: "#EF4444"
                                clip: true
                                Row {
                                    anchors.fill: parent; anchors.margins: 4; spacing: 2
                                    Repeater {
                                        model: tl.voiceoverLivePeaks || []
                                        delegate: Rectangle {
                                            required property var modelData
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: 2
                                            height: Math.max(Math.round((audioLane.height - 16) * Number(modelData)), 3)
                                            radius: 1
                                            color: "#FCA5A5"
                                        }
                                    }
                                }
                            }

                            MouseArea {
                                id: audioLaneMa
                                anchors.fill: parent
                                z: 10
                                hoverEnabled: true
                                preventStealing: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                property string activeMode: ""
                                property string activeId: ""
                                property real startDocX: 0
                                property bool dragStarted: false
                                property string hoverId: ""
                                property string hoverMode: ""
                                property string menuClipId: ""
                                property bool menuIsDetached: false
                                property bool menuIsMuted: false
                                cursorShape: {
                                    const m = pressed ? activeMode : hoverMode
                                    if (m === "leading" || m === "trailing") return Qt.SizeHorCursor
                                    if (m === "move") return pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                    return Qt.ArrowCursor
                                }
                                onPressed: mouse => {
                                    const hit = root.hitTestClip(tl.audioClips, mouse.x)
                                    if (mouse.button === Qt.RightButton) {
                                        if (hit) {
                                            menuClipId = hit.clip.id
                                            menuIsDetached = !!hit.clip.isDetached
                                            menuIsMuted = !!hit.clip.isMuted
                                            tl.selectAudioClip(hit.clip.id)
                                            timelineContextMenu.popupAt(audioLaneMa, mouse.x, mouse.y, [
                                                { text: qsTr("重新关联到原视频"), visible: audioLaneMa.menuIsDetached, action: function() { tl.reattachAudioForId(audioLaneMa.menuClipId) } },
                                                { text: audioLaneMa.menuIsMuted ? qsTr("取消静音") : qsTr("静音"), action: function() { tl.setAudioClipMuted(audioLaneMa.menuClipId, !audioLaneMa.menuIsMuted) } },
                                                { separator: true },
                                                { text: qsTr("删除音频片段"), danger: true, action: function() { tl.removeAudioClipById(audioLaneMa.menuClipId) } }
                                            ])
                                        }
                                        return
                                    }
                                    startDocX = mouse.x; dragStarted = false
                                    if (hit) {
                                        activeId = hit.clip.id; activeMode = hit.mode
                                        if (hit.mode === "leading" || hit.mode === "trailing") {
                                            dragStarted = true; tl.beginAudioClipDrag(activeId, activeMode)
                                        }
                                    } else {
                                        activeId = ""; activeMode = "marquee"
                                        const pt = mapToItem(docCanvas, mouse.x, mouse.y)
                                        root.beginMarquee(pt.x, pt.y, (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0)
                                    }
                                }
                                onPositionChanged: mouse => {
                                    if (!pressed) {
                                        const hit = root.hitTestClip(tl.audioClips, mouse.x)
                                        hoverId = hit ? hit.clip.id : ""; hoverMode = hit ? hit.mode : ""; return
                                    }
                                    if (activeMode === "marquee") {
                                        const pt = mapToItem(docCanvas, mouse.x, mouse.y)
                                        root.updateMarquee(pt.x, pt.y)
                                        return
                                    }
                                    if (activeMode === "move" || activeMode === "leading" || activeMode === "trailing") {
                                        if (!dragStarted && Math.abs(mouse.x - startDocX) >= 3) { dragStarted = true; tl.beginAudioClipDrag(activeId, activeMode) }
                                        if (dragStarted) tl.updateAudioClipDrag(((mouse.x - startDocX) / Math.max(root.docWidth, 1)) * tl.duration, root.docWidth, (mouse.modifiers & Qt.ShiftModifier) !== 0)
                                    }
                                }
                                onReleased: mouse => {
                                    if (activeMode === "marquee") {
                                        if (Math.hypot(root.marqueeCurrX - root.marqueeStartX, root.marqueeCurrY - root.marqueeStartY) > 4)
                                            root.endMarquee()
                                        else {
                                            root.marqueeActive = false
                                            if (!(mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)))
                                                tl.clearSelection()
                                        }
                                    } else if (activeMode === "move" || activeMode === "leading" || activeMode === "trailing") {
                                        if (dragStarted) tl.endAudioClipDrag(true)
                                        else if (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier))
                                            tl.toggleClipMultiSelection("audio", activeId)
                                        else tl.selectAudioClip(activeId)
                                    }
                                    activeMode = ""; activeId = ""; dragStarted = false
                                }
                                onCanceled: {
                                    if (activeMode === "marquee") root.marqueeActive = false
                                    if (dragStarted) tl.endAudioClipDrag(false)
                                    activeMode = ""; activeId = ""; dragStarted = false
                                }
                                onExited: if (!pressed) { hoverId = ""; hoverMode = "" }
                            }

                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.hairline }
                        }

                        // 2f2. Subtitle Lane (SRT & Burn-in Cues).
                        Item {
                            id: subtitleLane
                            objectName: "editor.timeline.subtitles"
                            visible: tl.showsSubtitleTrack
                            width: parent.width
                            height: tl.showsSubtitleTrack ? root.laneH : 0

                            Repeater {
                                model: tl.subtitleClips
                                delegate: Item {
                                    id: subClip
                                    required property var modelData
                                    readonly property real x0: root.docXForTime(modelData.startTime)
                                    x: x0
                                    y: 4
                                    width: Math.max(root.docXForTime(modelData.endTime) - x0, 14)
                                    height: root.laneH - 8
                                    visible: (x0 + width >= trackScroll.contentX - 160) && (x0 <= trackScroll.contentX + trackScroll.width + 160)
                                    z: modelData.selected ? 5 : 2

                                    Rectangle {
                                        anchors.fill: parent; radius: 6
                                        color: subClip.modelData.selected ? Qt.alpha("#F59E0B", 0.34)
                                             : subClip.modelData.multiSelected ? Qt.alpha("#F59E0B", 0.24)
                                             : Qt.alpha("#F59E0B", 0.16)
                                        border.width: (subClip.modelData.selected || subClip.modelData.multiSelected) ? 1.5 : 1
                                        border.color: (subClip.modelData.selected || subClip.modelData.multiSelected) ? "#F59E0B" : Qt.alpha("#F59E0B", 0.65)
                                    }
                                    Row {
                                        anchors.verticalCenter: parent.verticalCenter
                                        anchors.left: parent.left; anchors.leftMargin: 7
                                        anchors.right: parent.right; anchors.rightMargin: 7
                                        spacing: 4
                                        visible: subClip.width >= 24
                                        AppLineIcon {
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: 11; height: 11
                                            kind: "list"; color: "#F59E0B"
                                        }
                                        Text {
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: Math.max(parent.width - 15, 0)
                                            text: subClip.modelData.label
                                            font.family: theme.fontFamily; font.pointSize: 8; font.weight: Font.Medium
                                            color: theme.primaryText
                                            elide: Text.ElideRight
                                        }
                                    }
                                    Rectangle {
                                        visible: subClip.modelData.selected || (subtitleLaneMa.hoverId === subClip.modelData.id && subClip.width >= 22)
                                        x: 2; anchors.verticalCenter: parent.verticalCenter
                                        width: 3; height: 14; radius: 1.5; color: "#F59E0B"
                                    }
                                    Rectangle {
                                        visible: subClip.modelData.selected || (subtitleLaneMa.hoverId === subClip.modelData.id && subClip.width >= 22)
                                        anchors.right: parent.right; anchors.rightMargin: 2; anchors.verticalCenter: parent.verticalCenter
                                        width: 3; height: 14; radius: 1.5; color: "#F59E0B"
                                    }
                                }
                            }

                            MouseArea {
                                id: subtitleLaneMa
                                anchors.fill: parent
                                z: 10
                                hoverEnabled: true
                                preventStealing: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                property string activeMode: ""
                                property string activeId: ""
                                property real startDocX: 0
                                property bool dragStarted: false
                                property string hoverId: ""
                                property string hoverMode: ""
                                property string menuClipId: ""
                                cursorShape: {
                                    const m = pressed ? activeMode : hoverMode
                                    if (m === "leading" || m === "trailing") return Qt.SizeHorCursor
                                    if (m === "move") return pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                    return Qt.ArrowCursor
                                }
                                onPressed: mouse => {
                                    const hit = root.hitTestClip(tl.subtitleClips, mouse.x)
                                    if (mouse.button === Qt.RightButton) {
                                        menuClipId = hit ? hit.clip.id : ""
                                        if (hit) tl.selectSubtitle(hit.clip.id)
                                        timelineContextMenu.popupAt(subtitleLaneMa, mouse.x, mouse.y, [
                                            { text: qsTr("在播放头处添加字幕"), action: function() { tl.addSubtitleAtPlayhead() } },
                                            { text: qsTr("导入 SRT 字幕…"), action: function() { srtImportDialog.open() } },
                                            { text: qsTr("导出 SRT 字幕…"), visible: tl.subtitleCount > 0, action: function() { srtExportDialog.open() } },
                                            { separator: true, visible: subtitleLaneMa.menuClipId !== "" },
                                            { text: qsTr("删除字幕"), visible: subtitleLaneMa.menuClipId !== "", danger: true, action: function() { tl.removeSubtitleById(subtitleLaneMa.menuClipId) } }
                                        ])
                                        return
                                    }
                                    startDocX = mouse.x; dragStarted = false
                                    if (hit) {
                                        activeId = hit.clip.id; activeMode = hit.mode
                                        if (hit.mode === "leading" || hit.mode === "trailing") {
                                            dragStarted = true; tl.beginSubtitleDrag(activeId, activeMode)
                                        }
                                    } else {
                                        activeId = ""; activeMode = "marquee"
                                        const pt = mapToItem(docCanvas, mouse.x, mouse.y)
                                        root.beginMarquee(pt.x, pt.y, (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0)
                                    }
                                }
                                onPositionChanged: mouse => {
                                    if (!pressed) {
                                        const hit = root.hitTestClip(tl.subtitleClips, mouse.x)
                                        hoverId = hit ? hit.clip.id : ""; hoverMode = hit ? hit.mode : ""; return
                                    }
                                    if (activeMode === "marquee") {
                                        const pt = mapToItem(docCanvas, mouse.x, mouse.y)
                                        root.updateMarquee(pt.x, pt.y)
                                        return
                                    }
                                    if (activeMode === "move" || activeMode === "leading" || activeMode === "trailing") {
                                        if (!dragStarted && Math.abs(mouse.x - startDocX) >= 3) { dragStarted = true; tl.beginSubtitleDrag(activeId, activeMode) }
                                        if (dragStarted) tl.updateSubtitleDrag(((mouse.x - startDocX) / Math.max(root.docWidth, 1)) * tl.duration, root.docWidth, (mouse.modifiers & Qt.ShiftModifier) !== 0)
                                    }
                                }
                                onReleased: mouse => {
                                    if (activeMode === "marquee") {
                                        if (Math.hypot(root.marqueeCurrX - root.marqueeStartX, root.marqueeCurrY - root.marqueeStartY) > 4)
                                            root.endMarquee()
                                        else {
                                            root.marqueeActive = false
                                            if (!(mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)))
                                                tl.clearSelection()
                                        }
                                    } else if (activeMode === "move" || activeMode === "leading" || activeMode === "trailing") {
                                        if (dragStarted) tl.endSubtitleDrag(true)
                                        else if (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier))
                                            tl.toggleClipMultiSelection("subtitle", activeId)
                                        else tl.selectSubtitle(activeId)
                                    }
                                    activeMode = ""; activeId = ""; dragStarted = false
                                }
                                onCanceled: {
                                    if (activeMode === "marquee") root.marqueeActive = false
                                    if (dragStarted) tl.endSubtitleDrag(false)
                                    activeMode = ""; activeId = ""; dragStarted = false
                                }
                                onDoubleClicked: mouse => {
                                    const hit = root.hitTestClip(tl.subtitleClips, mouse.x)
                                    if (!hit) {
                                        editor.seekTo(root.timeForDocX(mouse.x))
                                        tl.addSubtitleAtPlayhead()
                                    }
                                }
                                onExited: if (!pressed) { hoverId = ""; hoverMode = "" }
                            }

                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.hairline }
                        }

                        // 2g. Camera Sync Anchor Lane (EditorTimelineCameraSync.swift).
                        Item {
                            id: cameraSyncLane
                            objectName: "editor.timeline.camera-sync"
                            visible: tl.showsCameraSyncTrack
                            width: parent.width
                            height: tl.showsCameraSyncTrack ? root.laneH : 0

                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width; height: 1
                                color: Qt.alpha(theme.trackCameraSyncStroke, 0.28)
                            }

                            Canvas {
                                id: syncCurveCanvas
                                anchors.fill: parent
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.clearRect(0, 0, width, height)
                                    const list = tl.cameraSyncAnchors || []
                                    if (list.length === 0) return
                                    const cy = height * 0.5
                                    const amp = Math.max(height * 0.36, 8)
                                    ctx.beginPath()
                                    for (let i = 0; i < list.length; ++i) {
                                        const px = root.docXForTime(list[i].outputTime)
                                        const py = cy - list[i].normalizedY * amp
                                        if (i === 0) ctx.moveTo(px, py)
                                        else ctx.lineTo(px, py)
                                    }
                                    ctx.strokeStyle = theme.trackCameraSyncStroke
                                    ctx.lineWidth = 1.5
                                    ctx.stroke()
                                }
                                Connections {
                                    target: tl
                                    function onTimelineChanged() { syncCurveCanvas.requestPaint() }
                                }
                            }

                            Repeater {
                                model: tl.cameraSyncAnchors
                                delegate: Item {
                                    id: syncPin
                                    required property var modelData
                                    readonly property real amp: Math.max(cameraSyncLane.height * 0.36, 8)
                                    x: root.docXForTime(modelData.outputTime) - 6
                                    y: cameraSyncLane.height * 0.5 - modelData.normalizedY * amp - 6
                                    width: 12; height: 12
                                    z: modelData.selected ? 5 : 2

                                    Rectangle {
                                        anchors.fill: parent; radius: 6
                                        color: syncPin.modelData.selected ? theme.trackCameraSyncFill : theme.trackCameraSyncSoft
                                        border.width: 1.5
                                        border.color: theme.trackCameraSyncStroke
                                    }

                                    Rectangle {
                                        visible: syncPin.modelData.selected || syncLaneMa.hoverId === syncPin.modelData.id
                                        x: 14; anchors.verticalCenter: parent.verticalCenter
                                        height: 18; width: pinLbl.implicitWidth + 10; radius: 5
                                        color: theme.panelSurface
                                        border.width: 1; border.color: theme.hairline
                                        Text {
                                            id: pinLbl; anchors.centerIn: parent
                                            text: syncPin.modelData.label
                                            font.family: "Consolas"; font.pointSize: 7.5
                                            color: theme.primaryText
                                        }
                                    }
                                }
                            }

                            MouseArea {
                                id: syncLaneMa
                                anchors.fill: parent
                                z: 10
                                hoverEnabled: true
                                preventStealing: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                property string activeId: ""
                                property real startY: 0
                                property bool dragStarted: false
                                property string hoverId: ""
                                property string menuAnchorId: ""
                                cursorShape: pressed && activeId !== "" ? Qt.SizeVerCursor : hoverId !== "" ? Qt.PointingHandCursor : Qt.ArrowCursor
                                onPressed: mouse => {
                                    const hit = root.hitTestSyncAnchor(tl.cameraSyncAnchors, mouse.x)
                                    if (mouse.button === Qt.RightButton) {
                                        if (hit) {
                                            menuAnchorId = hit.id
                                            tl.selectCameraSyncAnchor(hit.id)
                                            timelineContextMenu.popupAt(syncLaneMa, mouse.x, mouse.y, [
                                                { text: qsTr("删除摄像头同步点"), danger: true, action: function() { tl.removeCameraSyncAnchor(syncLaneMa.menuAnchorId) } }
                                            ])
                                        }
                                        return
                                    }
                                    startY = mouse.y; dragStarted = false
                                    activeId = hit ? hit.id : ""
                                }
                                onPositionChanged: mouse => {
                                    if (!pressed) {
                                        const hit = root.hitTestSyncAnchor(tl.cameraSyncAnchors, mouse.x)
                                        hoverId = hit ? hit.id : ""; return
                                    }
                                    if (activeId !== "") {
                                        if (!dragStarted && Math.abs(mouse.y - startY) >= 2) {
                                            dragStarted = true; tl.beginCameraSyncAnchorDrag(activeId)
                                        }
                                        if (dragStarted) {
                                            const amp = Math.max(cameraSyncLane.height * 0.36, 8)
                                            tl.updateCameraSyncAnchorDrag(mouse.y - startY, amp)
                                        }
                                    }
                                }
                                onReleased: {
                                    if (activeId !== "") {
                                        if (dragStarted) tl.endCameraSyncAnchorDrag(true)
                                        else tl.selectCameraSyncAnchor(activeId)
                                    }
                                    activeId = ""; dragStarted = false
                                }
                                onCanceled: {
                                    if (dragStarted) tl.endCameraSyncAnchorDrag(false)
                                    activeId = ""; dragStarted = false
                                }
                                onDoubleClicked: mouse => tl.addCameraSyncAnchorAtTime(root.timeForDocX(mouse.x), 0.0)
                                onExited: if (!pressed) hoverId = ""
                            }

                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.hairline }
                        }
                    }

                    // Passive hover guide & floating timecode pill (EditorTimelineHoverGuide.swift).
                    HoverHandler {
                        id: timelineHover
                        enabled: tl.hoverPreviewEnabled && tl.duration > 0 && !editor.isPlaying
                        onPointChanged: {
                            if (hovered && !editor.isPlaying) {
                                root.hoverDocX = Math.min(Math.max(point.position.x, 0), root.docWidth)
                                editor.updateHoverPreview(root.timeForDocX(root.hoverDocX))
                            }
                        }
                        onHoveredChanged: {
                            if (!hovered) {
                                root.hoverDocX = -1
                                editor.endHoverPreview()
                            }
                        }
                    }

                    Item {
                        id: hoverGuideLayer
                        objectName: "editor.timeline.hover-guide"
                        visible: tl.hoverPreviewEnabled && !editor.isPlaying && root.hoverDocX >= 0 && tl.duration > 0
                        anchors.fill: parent
                        z: 35

                        Canvas {
                            x: Math.round(root.hoverDocX) - 0.5
                            y: 0; width: 2; height: docCanvas.height
                            onPaint: {
                                const ctx = getContext("2d")
                                ctx.clearRect(0, 0, width, height)
                                ctx.strokeStyle = Qt.alpha(theme.chrome, 0.34)
                                ctx.lineWidth = 1
                                ctx.setLineDash([3, 4])
                                ctx.beginPath()
                                ctx.moveTo(0.5, 0)
                                ctx.lineTo(0.5, height)
                                ctx.stroke()
                            }
                            Connections {
                                target: root
                                function onHoverDocXChanged() { hoverGuideLayer.children[0].requestPaint() }
                            }
                        }

                        Rectangle {
                            width: 62; height: 18; radius: 9
                            y: 5
                            x: {
                                const minX = Math.max(trackScroll.contentX, 0) + 3
                                const maxX = Math.max(Math.min(trackScroll.contentX + root.viewportW, root.docWidth) - 65, minX)
                                return Math.min(Math.max(Math.round(root.hoverDocX) - 31, minX), maxX)
                            }
                            color: theme.panelRaised
                            border.width: 1
                            border.color: Qt.alpha(theme.chrome, 0.18)
                            Text {
                                anchors.centerIn: parent
                                text: root.formatHoverTime(root.timeForDocX(Math.max(root.hoverDocX, 0)))
                                font.family: "Consolas"
                                font.pointSize: 7.75
                                font.weight: Font.Medium
                                color: theme.primaryText
                            }
                        }
                    }

                    // Background marquee selection area (empty space below lanes — Batch B).
                    MouseArea {
                        id: bgMarqueeMa
                        x: 0; y: lanesColumn.implicitHeight
                        width: docCanvas.width
                        height: Math.max(docCanvas.height - lanesColumn.implicitHeight, 0)
                        z: 2
                        preventStealing: true
                        onPressed: mouse => {
                            const pt = mapToItem(docCanvas, mouse.x, mouse.y)
                            root.beginMarquee(pt.x, pt.y, (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0)
                        }
                        onPositionChanged: mouse => {
                            if (!pressed) return
                            const pt = mapToItem(docCanvas, mouse.x, mouse.y)
                            root.updateMarquee(pt.x, pt.y)
                        }
                        onReleased: mouse => {
                            if (Math.hypot(root.marqueeCurrX - root.marqueeStartX, root.marqueeCurrY - root.marqueeStartY) > 4)
                                root.endMarquee()
                            else {
                                root.marqueeActive = false
                                if (!(mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)))
                                    tl.clearSelection()
                            }
                        }
                        onCanceled: root.marqueeActive = false
                    }

                    // Rubber-band marquee overlay rectangle.
                    Rectangle {
                        id: marqueeBox
                        visible: root.marqueeActive && (Math.abs(root.marqueeCurrX - root.marqueeStartX) > 2 || Math.abs(root.marqueeCurrY - root.marqueeStartY) > 2)
                        x: Math.min(root.marqueeStartX, root.marqueeCurrX)
                        y: Math.min(root.marqueeStartY, root.marqueeCurrY)
                        width: Math.max(Math.abs(root.marqueeCurrX - root.marqueeStartX), 1)
                        height: Math.max(Math.abs(root.marqueeCurrY - root.marqueeStartY), 1)
                        radius: 6
                        z: 45
                        color: Qt.alpha(theme.platinumAccent, 0.12)
                        border.width: 1
                        border.color: Qt.alpha(theme.platinumAccent, 0.72)
                    }

                    // Magnetic snap vertical guide.
                    Rectangle {
                        visible: tl.snapGuideTime >= 0
                        x: root.docXForTime(tl.snapGuideTime) - 0.5
                        y: 0; width: 1; height: docCanvas.height; z: 40
                        color: Qt.alpha(theme.platinumAccent, 0.8)
                    }

                    // Blue AI ink range overlays & vertical AI inspection pointer.
                    Repeater {
                        model: tl.agentTimelineActive ? tl.agentInkRanges : []
                        delegate: Rectangle {
                            required property var modelData
                            readonly property real startX: root.docXForTime(modelData.startTime || 0)
                            readonly property real endX: root.docXForTime(modelData.endTime || 0)
                            x: Math.round(Math.min(startX, endX))
                            y: 26
                            width: Math.max(4, Math.round(Math.abs(endX - startX)))
                            height: Math.max(0, docCanvas.height - 26)
                            radius: 4
                            z: 42
                            color: modelData.kind === "cut"
                                   ? Qt.rgba(0.93, 0.27, 0.27, 0.16)
                                   : Qt.rgba(0.23, 0.51, 0.96, 0.16)
                            border.width: 1
                            border.color: modelData.kind === "cut"
                                          ? Qt.rgba(0.93, 0.27, 0.27, 0.55)
                                          : Qt.rgba(0.23, 0.51, 0.96, 0.62)
                        }
                    }

                    Item {
                        visible: tl.agentTimelineActive && tl.agentInspectionTime >= 0 && tl.duration > 0
                        x: Math.round(root.docXForTime(tl.agentInspectionTime))
                        y: 0; width: 1; height: docCanvas.height; z: 46
                        Rectangle { x: -1; y: 0; width: 2; height: parent.height; color: "#3B82F6" }
                        Rectangle {
                            x: -5; y: 2
                            width: 10; height: 10; radius: 5
                            color: "#3B82F6"
                            border.width: 1; border.color: theme.base
                        }
                        Rectangle {
                            visible: tl.agentActivityLabel.length > 0
                            x: 8; y: 2
                            height: 18
                            width: Math.min(200, aiPtrLabel.implicitWidth + 12)
                            radius: 9
                            color: "#2563EB"
                            Text {
                                id: aiPtrLabel
                                anchors.centerIn: parent
                                width: parent.width - 10
                                text: tl.agentActivityLabel
                                font.family: theme.fontFamily
                                font.pixelSize: 10
                                font.weight: Font.Medium
                                color: "#FFFFFF"
                                elide: Text.ElideRight
                                horizontalAlignment: Text.AlignHCenter
                            }
                        }
                    }

                    // Vertical red Playhead spanning all lanes + top capsule grip.
                    Item {
                        visible: tl.duration > 0
                        x: Math.round(root.docXForTime(editor.outputTime))
                        y: 0; width: 1; height: docCanvas.height; z: 50
                        Rectangle { x: -1.75; y: 0; width: 3.5; height: parent.height; color: Qt.alpha(theme.base, 0.6) }
                        Rectangle { x: -0.75; y: 0; width: 1.5; height: parent.height; color: theme.playhead }
                        Rectangle { x: -5.5; y: 4; width: 11; height: 17; radius: 5.5; color: theme.playhead; border.width: 1.5; border.color: theme.base }
                    }
                }
            }
        }
    }
}
