import QtQuick

// Renders a Samsung Voice Recorder-style waveform for live capture, playback
// scrubbing, A-B repeat ranges, bookmark flags, and trim/delete handles.
// Timelines stay left-to-right regardless of the application's layout direction.
Item {
    id: root
    LayoutMirroring.enabled: false
    LayoutMirroring.childrenInherit: true

    property var peaks: []
    property var peaksRight: []
    property bool live: false
    property bool recording: false
    property bool dualChannel: false
    property double durationMs: 0
    property double positionMs: 0
    property var bookmarks: []

    property bool repeatActive: false
    property double repeatStartMs: -1
    property double repeatEndMs: -1

    property bool editMode: false
    property bool keepSelection: true
    property double trimStartMs: 0
    property double trimEndMs: 0

    property color accentColor: "#E5484D"
    property color secondaryColor: "#3B82F6"
    property color unplayedColor: "#666666"
    property color recordColor: "#E5484D"
    property color surfaceColor: "transparent"
    property color textColor: "#999999"
    property color playheadColor: "#FFFFFF"
    property int cornerRadius: 8

    signal seekRequested(double ms)
    signal trimChanged(double startMs, double endMs)
    signal bookmarkClicked(double ms)

    readonly property int padX: 16
    readonly property int topBand: 20
    readonly property int bottomBand: 22

    function xToMs(px) {
        if (durationMs <= 0)
            return 0
        var usable = Math.max(1, width - padX * 2)
        var ratio = Math.max(0, Math.min(1, (px - padX) / usable))
        return ratio * durationMs
    }

    function msToX(ms) {
        if (durationMs <= 0)
            return padX
        var usable = Math.max(1, width - padX * 2)
        var ratio = Math.max(0, Math.min(1, ms / durationMs))
        return padX + ratio * usable
    }

    onPeaksChanged: canvas.requestPaint()
    onPeaksRightChanged: canvas.requestPaint()
    onPositionMsChanged: canvas.requestPaint()
    onDurationMsChanged: canvas.requestPaint()
    onLiveChanged: canvas.requestPaint()
    onRecordingChanged: canvas.requestPaint()
    onDualChannelChanged: canvas.requestPaint()
    onBookmarksChanged: canvas.requestPaint()
    onRepeatActiveChanged: canvas.requestPaint()
    onRepeatStartMsChanged: canvas.requestPaint()
    onRepeatEndMsChanged: canvas.requestPaint()
    onEditModeChanged: canvas.requestPaint()
    onKeepSelectionChanged: canvas.requestPaint()
    onTrimStartMsChanged: canvas.requestPaint()
    onTrimEndMsChanged: canvas.requestPaint()
    onAccentColorChanged: canvas.requestPaint()
    onUnplayedColorChanged: canvas.requestPaint()
    onTextColorChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()
    onHeightChanged: canvas.requestPaint()

    Rectangle {
        anchors.fill: parent
        radius: root.cornerRadius
        color: root.surfaceColor
    }

    Canvas {
        id: canvas
        anchors.fill: parent

        onPaint: {
            var ctx = getContext("2d")
            var w = width
            var h = height
            ctx.clearRect(0, 0, w, h)
            if (w <= 0 || h <= 0)
                return

            var usableW = Math.max(1, w - root.padX * 2)
            var waveTop = root.topBand
            var waveBottom = Math.max(waveTop + 20, h - root.bottomBand)
            var waveH = waveBottom - waveTop
            var midY = waveTop + waveH / 2

            // Helper for rounded vertical bars.
            function drawBar(x, y, bw, bh, fill) {
                var r = Math.min(bw / 2, bh / 2)
                ctx.fillStyle = fill
                ctx.beginPath()
                ctx.moveTo(x + r, y)
                ctx.lineTo(x + bw - r, y)
                ctx.quadraticCurveTo(x + bw, y, x + bw, y + r)
                ctx.lineTo(x + bw, y + bh - r)
                ctx.quadraticCurveTo(x + bw, y + bh, x + bw - r, y + bh)
                ctx.lineTo(x + r, y + bh)
                ctx.quadraticCurveTo(x, y + bh, x, y + bh - r)
                ctx.lineTo(x, y + r)
                ctx.quadraticCurveTo(x, y, x + r, y)
                ctx.closePath()
                ctx.fill()
            }

            // Subtle horizontal center baseline.
            ctx.strokeStyle = Qt.rgba(root.unplayedColor.r, root.unplayedColor.g, root.unplayedColor.b, 0.35)
            ctx.lineWidth = 1
            ctx.beginPath()
            ctx.moveTo(root.padX, midY)
            ctx.lineTo(w - root.padX, midY)
            ctx.stroke()

            // A-B repeat shading behind bars.
            if (!root.live && !root.editMode && root.durationMs > 0 && root.repeatStartMs >= 0) {
                var ax = root.msToX(root.repeatStartMs)
                var bx = root.repeatEndMs > root.repeatStartMs ? root.msToX(root.repeatEndMs) : ax
                if (bx > ax) {
                    ctx.fillStyle = Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, 0.14)
                    ctx.fillRect(ax, waveTop, bx - ax, waveH)
                }
                ctx.strokeStyle = root.accentColor
                ctx.lineWidth = 1.5
                ctx.beginPath()
                ctx.moveTo(ax, waveTop)
                ctx.lineTo(ax, waveBottom)
                if (bx > ax) {
                    ctx.moveTo(bx, waveTop)
                    ctx.lineTo(bx, waveBottom)
                }
                ctx.stroke()
            }

            var barStep = 5
            var barW = 2.6
            var dataL = root.peaks || []
            var dataR = root.peaksRight || []

            if (root.live) {
                // Live recording scrolls from right edge (or center playhead).
                var maxBars = Math.floor(usableW / barStep)
                var count = Math.min(dataL.length, maxBars)
                var startIdx = dataL.length - count
                var activeFill = root.recording ? root.recordColor : root.accentColor
                var rightFill = root.secondaryColor

                for (var i = 0; i < count; ++i) {
                    var x = w - root.padX - (count - i) * barStep
                    var vL = Math.max(0.03, Math.min(1.0, Number(dataL[startIdx + i]) || 0))
                    if (root.dualChannel) {
                        var vR = startIdx + i < dataR.length
                                ? Math.max(0.03, Math.min(1.0, Number(dataR[startIdx + i]) || 0))
                                : vL
                        var hTop = Math.max(3, vL * (waveH * 0.44))
                        var hBot = Math.max(3, vR * (waveH * 0.44))
                        drawBar(x, midY - hTop - 1, barW, hTop, activeFill)
                        drawBar(x, midY + 1, barW, hBot, rightFill)
                    } else {
                        var bh = Math.max(3, vL * (waveH * 0.86))
                        drawBar(x, midY - bh / 2, barW, bh, activeFill)
                    }
                }

                // Active capture cursor at right edge.
                var cx = w - root.padX
                ctx.strokeStyle = root.recording ? root.recordColor : Qt.rgba(root.unplayedColor.r, root.unplayedColor.g, root.unplayedColor.b, 0.6)
                ctx.lineWidth = 2
                ctx.beginPath()
                ctx.moveTo(cx, waveTop)
                ctx.lineTo(cx, waveBottom)
                ctx.stroke()
            } else {
                // Playback waveform spanning the full width.
                var slots = Math.max(12, Math.floor(usableW / barStep))
                var progressX = root.msToX(root.positionMs)
                for (var s = 0; s < slots; ++s) {
                    var bx2 = root.padX + s * barStep
                    var ratio = slots > 1 ? s / (slots - 1) : 0
                    var valL = 0.08
                    if (dataL.length > 0) {
                        var idx = Math.min(dataL.length - 1, Math.floor(ratio * dataL.length))
                        valL = Math.max(0.04, Math.min(1.0, Number(dataL[idx]) || 0))
                    } else {
                        // Gentle placeholder curve if peaks haven't been computed yet.
                        valL = 0.08
                    }
                    var played = bx2 <= progressX
                    var fillL = played ? root.accentColor : root.unplayedColor

                    if (root.dualChannel && dataR.length > 0) {
                        var idxR = Math.min(dataR.length - 1, Math.floor(ratio * dataR.length))
                        var valR = Math.max(0.04, Math.min(1.0, Number(dataR[idxR]) || 0))
                        var fillR = played ? root.secondaryColor : root.unplayedColor
                        var ht = Math.max(3, valL * (waveH * 0.44))
                        var hb = Math.max(3, valR * (waveH * 0.44))
                        drawBar(bx2, midY - ht - 1, barW, ht, fillL)
                        drawBar(bx2, midY + 1, barW, hb, fillR)
                    } else {
                        var bh2 = Math.max(3, valL * (waveH * 0.86))
                        drawBar(bx2, midY - bh2 / 2, barW, bh2, fillL)
                    }
                }

                // Edit / trim shading and handles.
                if (root.editMode && root.durationMs > 0) {
                    var sx = root.msToX(root.trimStartMs)
                    var ex = root.msToX(root.trimEndMs)
                    ctx.fillStyle = "rgba(0, 0, 0, 0.36)"
                    if (root.keepSelection) {
                        ctx.fillRect(root.padX, waveTop, Math.max(0, sx - root.padX), waveH)
                        ctx.fillRect(ex, waveTop, Math.max(0, w - root.padX - ex), waveH)
                    } else {
                        ctx.fillStyle = Qt.rgba(root.recordColor.r, root.recordColor.g, root.recordColor.b, 0.28)
                        ctx.fillRect(sx, waveTop, Math.max(0, ex - sx), waveH)
                    }

                    var handleColor = root.keepSelection ? root.accentColor : root.recordColor
                    ctx.strokeStyle = handleColor
                    ctx.lineWidth = 2.5
                    ctx.strokeRect(sx, waveTop, Math.max(2, ex - sx), waveH)

                    // Draggable handle pills.
                    drawBar(sx - 4, midY - 18, 8, 36, handleColor)
                    drawBar(ex - 4, midY - 18, 8, 36, handleColor)
                }

                // Playhead line and top dot.
                if (root.durationMs > 0) {
                    ctx.strokeStyle = root.playheadColor
                    ctx.lineWidth = 2
                    ctx.beginPath()
                    ctx.moveTo(progressX, waveTop - 4)
                    ctx.lineTo(progressX, waveBottom + 2)
                    ctx.stroke()

                    ctx.fillStyle = root.playheadColor
                    ctx.beginPath()
                    ctx.arc(progressX, waveTop - 4, 4, 0, Math.PI * 2)
                    ctx.fill()
                }
            }

            // Bookmark pins along the top edge.
            var bms = root.bookmarks || []
            if (root.durationMs > 0 && bms.length > 0 && !root.live) {
                for (var bi = 0; bi < bms.length; ++bi) {
                    var bMs = Number(bms[bi].timeMs) || 0
                    var px = root.msToX(bMs)
                    ctx.fillStyle = root.recordColor
                    ctx.beginPath()
                    ctx.moveTo(px - 4, 4)
                    ctx.lineTo(px + 4, 4)
                    ctx.lineTo(px + 4, 14)
                    ctx.lineTo(px, 10)
                    ctx.lineTo(px - 4, 14)
                    ctx.closePath()
                    ctx.fill()
                }
            }

            // Bottom subtle timestamp ruler ticks.
            if (!root.live && root.durationMs > 0) {
                ctx.fillStyle = Qt.rgba(root.textColor.r, root.textColor.g, root.textColor.b, 0.65)
                ctx.font = "10px monospace"
                ctx.textAlign = "center"
                var ticks = 5
                for (var ti = 0; ti <= ticks; ++ti) {
                    var tMs = (root.durationMs * ti) / ticks
                    var tx = root.msToX(tMs)
                    var totalS = Math.floor(tMs / 1000)
                    var mm = Math.floor(totalS / 60)
                    var ss = totalS % 60
                    var label = (mm < 10 ? "0" : "") + mm + ":" + (ss < 10 ? "0" : "") + ss
                    if (ti === 0) ctx.textAlign = "left"
                    else if (ti === ticks) ctx.textAlign = "right"
                    else ctx.textAlign = "center"
                    ctx.fillText(label, tx, h - 6)
                }
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        enabled: !root.live && root.durationMs > 0
        preventStealing: true
        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor

        property string dragTarget: ""

        onPressed: function(mouse) {
            // Check bookmark pins first.
            if (mouse.y <= root.topBand && root.bookmarks && root.bookmarks.length > 0) {
                for (var i = 0; i < root.bookmarks.length; ++i) {
                    var bx = root.msToX(Number(root.bookmarks[i].timeMs) || 0)
                    if (Math.abs(mouse.x - bx) <= 8) {
                        dragTarget = "bookmark"
                        root.bookmarkClicked(Number(root.bookmarks[i].timeMs) || 0)
                        return
                    }
                }
            }
            if (root.editMode) {
                var sx = root.msToX(root.trimStartMs)
                var ex = root.msToX(root.trimEndMs)
                if (Math.abs(mouse.x - sx) <= 14) {
                    dragTarget = "start"
                    return
                }
                if (Math.abs(mouse.x - ex) <= 14) {
                    dragTarget = "end"
                    return
                }
            }
            dragTarget = "seek"
            root.seekRequested(root.xToMs(mouse.x))
        }

        onPositionChanged: function(mouse) {
            if (!pressed || dragTarget === "" || dragTarget === "bookmark")
                return
            var ms = root.xToMs(mouse.x)
            if (dragTarget === "start") {
                var clampedS = Math.max(0, Math.min(ms, root.trimEndMs - 250))
                root.trimChanged(clampedS, root.trimEndMs)
            } else if (dragTarget === "end") {
                var clampedE = Math.min(root.durationMs, Math.max(ms, root.trimStartMs + 250))
                root.trimChanged(root.trimStartMs, clampedE)
            } else {
                root.seekRequested(ms)
            }
        }

        onReleased: dragTarget = ""
    }
}
