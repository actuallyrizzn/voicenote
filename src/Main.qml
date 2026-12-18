import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 960
    height: 680
    minimumWidth: 420
    minimumHeight: 460
    visible: true
    title: "VoiceNote"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color sidebarColor: theme.colors.lighter_background
                                          || (theme.light ? Qt.darker(theme.background, 1.04) : Qt.lighter(theme.background, 1.12))
    readonly property color surfaceColor: theme.light ? Qt.rgba(0, 0, 0, 0.04) : Qt.rgba(1, 1, 1, 0.05)
    readonly property color borderColor: theme.colors.selection
                                         || (theme.light ? Qt.rgba(0, 0, 0, 0.12) : Qt.rgba(1, 1, 1, 0.12))
    readonly property color mutedColor: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, theme.light ? 0.62 : 0.68)
    readonly property color recordRed: theme.colors.red || "#E5484D"
    readonly property color interviewBlue: theme.colors.blue || "#3B82F6"
    readonly property int smallRadius: Math.min(4, theme.radius)

    // 0 = Recorder, 1 = Player / Editor.
    readonly property int stageMode: (backend.hasSelection && backend.recorderState === "idle") ? 1 : 0
    readonly property var currentRec: backend.selectedRecording
    readonly property bool isCurrentTrashed: Boolean(currentRec && currentRec.trashed)

    // Playback state (drives WaveformView even before AudioEngine is loaded).
    property bool audioLoaded: false
    property bool pendingPlay: false
    property real playbackRate: 1.0
    property bool skipMuted: false
    property double repeatStartMs: -1
    property double repeatEndMs: -1
    property double displayPositionMs: 0
    property bool editMode: false
    property bool editKeepSelection: true
    property double trimStartMs: 0
    property double trimEndMs: 0
    property int detailTab: 0 // 0 = Bookmarks, 1 = Transcript
    readonly property bool compact: win.width < 760
    readonly property int sidebarWidth: Math.round(Math.max(248, Math.min(288, win.width * 0.27)))
    property bool sidebarVisible: true
    property bool drawerOpen: false
    readonly property bool sidebarShown: win.compact ? win.drawerOpen : win.sidebarVisible
    property string playbackError: ""

    onCompactChanged: if (!compact) drawerOpen = false

    readonly property bool isPlaying: Boolean(audioLoader.item && audioLoader.item["playing"])
    readonly property double currentDurationMs: {
        let item = audioLoader.item
        if (item && item["duration"] > 0)
            return Number(item["duration"])
        return currentRec && currentRec.durationMs ? Number(currentRec.durationMs) : 0
    }

    readonly property var speedSteps: [0.5, 0.75, 1.0, 1.25, 1.5, 2.0]

    readonly property bool typing: saveDialog.opened
                                   || renameDialog.opened
                                   || categoryDialog.opened
                                   || bookmarkDialog.opened
                                   || discardDialog.opened
                                   || overwriteDialog.opened
                                   || emptyTrashDialog.opened
                                   || settingsDialog.opened
                                   || helpPopup.opened
                                   || searchField.activeFocus
                                   || transcriptArea.activeFocus

    function formatDate(iso) {
        var lang = translator.language
        if (!iso || lang === undefined)
            return ""
        var d = new Date(iso)
        if (isNaN(d.getTime()))
            return ""
        return d.toLocaleString(Qt.locale(), Locale.ShortFormat)
    }

    function formatSpeed(rate) {
        var lang = translator.language
        if (lang === undefined)
            return ""
        return Number(rate).toLocaleString(Qt.locale(), 'f', rate % 1 === 0 ? 1 : 2) + "×"
    }

    function busyLabel(kind) {
        if (kind === "saving") return qsTr("Saving recording…")
        if (kind === "editing") return qsTr("Processing audio…")
        if (kind === "transcribing") return qsTr("Transcribing…")
        if (kind === "importing") return qsTr("Importing audio…")
        return qsTr("Working…")
    }

    function categoryLabel(name) {
        if (!name) return ""
        if (name === "Uncategorized") return qsTr("Uncategorized")
        if (name === "Interviews") return qsTr("Interviews")
        return String(name)
    }

    function qualityLabel(q) {
        if (q === "low") return qsTr("Low (64 kbps)")
        if (q === "high") return qsTr("High (256 kbps)")
        if (q === "lossless") return qsTr("Lossless (WAV)")
        return qsTr("Medium (128 kbps)")
    }

    function resetPlaybackControls() {
        if (audioLoader.item)
            audioLoader.item.stop()
        displayPositionMs = 0
        repeatStartMs = -1
        repeatEndMs = -1
        editMode = false
        editKeepSelection = true
        trimStartMs = 0
        trimEndMs = currentRec && currentRec.durationMs ? Number(currentRec.durationMs) : 0
        playbackError = ""
    }

    function ensureAndPlay() {
        if (!backend.hasSelection || isCurrentTrashed)
            return
        playbackError = ""
        if (!audioLoaded) {
            pendingPlay = true
            audioLoaded = true
            return
        }
        if (audioLoader.item) {
            if (audioLoader.item.source !== currentRec.fileUrl)
                audioLoader.item.source = currentRec.fileUrl
            if (displayPositionMs > 0 && Math.abs(audioLoader.item.position - displayPositionMs) > 250)
                audioLoader.item.seek(displayPositionMs)
            audioLoader.item.play()
        }
    }

    function togglePlayPause() {
        if (isPlaying && audioLoader.item)
            audioLoader.item.pause()
        else
            ensureAndPlay()
    }

    function seekTo(ms) {
        var clamped = Math.max(0, Math.min(currentDurationMs, ms))
        displayPositionMs = clamped
        if (audioLoader.item)
            audioLoader.item.seek(clamped)
    }

    function cycleSpeed(delta) {
        var idx = speedSteps.indexOf(playbackRate)
        if (idx < 0)
            idx = 2
        idx = Math.max(0, Math.min(speedSteps.length - 1, idx + delta))
        playbackRate = speedSteps[idx]
    }

    function cycleRepeat() {
        if (currentDurationMs <= 0)
            return
        if (repeatStartMs < 0) {
            repeatStartMs = displayPositionMs
            repeatEndMs = -1
        } else if (repeatEndMs < 0) {
            if (displayPositionMs > repeatStartMs + 200) {
                repeatEndMs = displayPositionMs
                seekTo(repeatStartMs)
            } else {
                repeatStartMs = -1
                repeatEndMs = -1
            }
        } else {
            repeatStartMs = -1
            repeatEndMs = -1
        }
    }

    function enterEditMode() {
        if (!backend.hasSelection || isCurrentTrashed || currentDurationMs < 400)
            return
        if (isPlaying && audioLoader.item)
            audioLoader.item.pause()
        trimStartMs = Math.round(currentDurationMs * 0.1)
        trimEndMs = Math.round(currentDurationMs * 0.9)
        if (trimEndMs - trimStartMs < 250) {
            trimStartMs = 0
            trimEndMs = currentDurationMs
        }
        editKeepSelection = true
        editMode = true
    }

    function applyEdit(overwrite) {
        if (!backend.hasSelection)
            return
        if (editKeepSelection)
            backend.trimRecording(backend.selectedId, Math.round(trimStartMs), Math.round(trimEndMs), overwrite)
        else
            backend.deleteSection(backend.selectedId, Math.round(trimStartMs), Math.round(trimEndMs), overwrite)
        editMode = false
    }

    function openSaveDialog() {
        if (backend.recorderState === "recording")
            backend.pauseRecording()
        saveTitleField.text = backend.suggestedTitle
        var defaultCat = backend.recordingMode === "interview" ? "Interviews" : "Uncategorized"
        var idx = backend.categories.indexOf(defaultCat)
        saveCategoryBox.currentIndex = idx >= 0 ? idx : 0
        saveDialog.open()
    }

    function toggleSidebar() {
        if (win.compact)
            win.drawerOpen = !win.drawerOpen
        else
            win.sidebarVisible = !win.sidebarVisible
    }

    function openSidebar() {
        if (win.compact)
            win.drawerOpen = true
        else
            win.sidebarVisible = true
    }

    function requestNewRecording() {
        if (backend.hasUnsavedRecording)
            return
        if (win.compact)
            win.drawerOpen = false
        if (audioLoader.item && isPlaying)
            audioLoader.item.pause()
        backend.clearSelection()
    }

    function requestQuit() {
        if (backend.hasUnsavedRecording) {
            discardDialog.quitAfter = true
            discardDialog.open()
        } else {
            Qt.quit()
        }
    }

    onClosing: function(close) {
        if (backend.hasUnsavedRecording) {
            close.accepted = false
            discardDialog.quitAfter = true
            discardDialog.open()
        }
    }

    Connections {
        target: backend
        function onSelectedChanged() {
            win.resetPlaybackControls()
            if (backend.hasSelection && win.currentRec && win.currentRec.transcript !== undefined)
                transcriptArea.text = win.currentRec.transcript
        }
        function onEditFinished() {
            win.resetPlaybackControls()
        }
        function onTranscriptionFinished() {
            win.detailTab = 1
        }
    }

    // Lazy loader for Qt Multimedia so startup stays instant.
    Loader {
        id: audioLoader
        active: win.audioLoaded
        source: "qrc:/AudioEngine.qml"
        onLoaded: {
            if (win.currentRec && win.currentRec.fileUrl)
                item.source = win.currentRec.fileUrl
            item.playbackRate = Qt.binding(function() { return win.playbackRate })
            if (win.pendingPlay) {
                win.pendingPlay = false
                if (win.displayPositionMs > 0)
                    item.seek(win.displayPositionMs)
                item.play()
            }
        }
    }

    Connections {
        target: audioLoader.item
        ignoreUnknownSignals: true
        function onPositionChanged() {
            if (!audioLoader.item || !audioLoader.item.playing)
                return
            var pos = audioLoader.item.position
            win.displayPositionMs = pos

            if (win.repeatStartMs >= 0 && win.repeatEndMs > win.repeatStartMs && pos >= win.repeatEndMs) {
                audioLoader.item.seek(win.repeatStartMs)
                win.displayPositionMs = win.repeatStartMs
                return
            }

            if (win.skipMuted && backend.hasSelection) {
                var jump = backend.nextNonSilentPosition(backend.selectedId, pos, 0.04)
                if (jump > pos + 180) {
                    if (jump >= win.currentDurationMs) {
                        audioLoader.item.seek(win.currentDurationMs)
                    } else {
                        audioLoader.item.seek(jump)
                        win.displayPositionMs = jump
                    }
                }
            }
        }
        function onFinished() {
            if (win.repeatStartMs >= 0 && win.repeatEndMs > win.repeatStartMs) {
                audioLoader.item.seek(win.repeatStartMs)
                audioLoader.item.play()
                return
            }
            win.displayPositionMs = 0
            if (backend.playContinuously && backend.recordings.length > 1) {
                backend.selectNextRecording()
                win.ensureAndPlay()
            }
        }
        function onErrorOccurred(message) {
            win.playbackError = message
        }
    }

    // Keyboard shortcuts (window-scoped; single-key shortcuts disabled while typing).
    Shortcut { sequence: "?"; enabled: !searchField.activeFocus && !transcriptArea.activeFocus; onActivated: helpPopup.opened ? helpPopup.close() : helpPopup.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: win.requestQuit() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: win.requestQuit() }
    Shortcut {
        sequence: "Space"
        enabled: !win.typing
        onActivated: {
            if (win.stageMode === 0) {
                if (backend.recorderState === "idle") backend.startRecording()
                else if (backend.recorderState === "recording") backend.pauseRecording()
                else if (backend.recorderState === "paused") backend.resumeRecording()
            } else {
                win.togglePlayPause()
            }
        }
    }
    Shortcut {
        sequence: "S"
        enabled: !win.typing && win.stageMode === 0 && backend.hasUnsavedRecording
        onActivated: win.openSaveDialog()
    }
    Shortcut {
        sequence: "Return"
        enabled: !win.typing && win.stageMode === 0 && backend.hasUnsavedRecording
        onActivated: win.openSaveDialog()
    }
    Shortcut {
        sequence: "B"
        enabled: !win.typing
        onActivated: {
            if (win.stageMode === 0 && backend.hasUnsavedRecording) {
                backend.addDraftBookmark()
            } else if (win.stageMode === 1 && !win.isCurrentTrashed) {
                bookmarkDialog.bookmarkId = ""
                bookmarkDialog.timeMs = Math.round(win.displayPositionMs)
                bookmarkNoteField.text = ""
                bookmarkDialog.open()
            }
        }
    }
    Shortcut { sequence: "N"; enabled: !win.typing; onActivated: win.requestNewRecording() }
    Shortcut { sequence: "L"; enabled: !win.typing; onActivated: win.toggleSidebar() }
    Shortcut { sequence: "/"; enabled: !win.typing; onActivated: { win.openSidebar(); searchField.forceActiveFocus() } }
    Shortcut { sequence: "Ctrl+F"; onActivated: { win.openSidebar(); searchField.forceActiveFocus() } }
    Shortcut { sequence: ","; enabled: !win.typing; onActivated: { backend.refreshAudioSources(); settingsDialog.open() } }
    Shortcut { sequence: "Ctrl+,"; onActivated: { backend.refreshAudioSources(); settingsDialog.open() } }
    Shortcut { sequence: "Left"; enabled: !win.typing && win.stageMode === 1; onActivated: win.seekTo(win.displayPositionMs - 5000) }
    Shortcut { sequence: "Right"; enabled: !win.typing && win.stageMode === 1; onActivated: win.seekTo(win.displayPositionMs + 5000) }
    Shortcut { sequence: "["; enabled: !win.typing && win.stageMode === 1; onActivated: win.cycleSpeed(-1) }
    Shortcut { sequence: "]"; enabled: !win.typing && win.stageMode === 1; onActivated: win.cycleSpeed(1) }
    Shortcut { sequence: "M"; enabled: !win.typing && win.stageMode === 1; onActivated: win.skipMuted = !win.skipMuted }
    Shortcut { sequence: "R"; enabled: !win.typing && win.stageMode === 1; onActivated: win.cycleRepeat() }
    Shortcut { sequence: "E"; enabled: !win.typing && win.stageMode === 1 && !win.isCurrentTrashed; onActivated: win.editMode ? (win.editMode = false) : win.enterEditMode() }
    Shortcut { sequence: "T"; enabled: !win.typing && win.stageMode === 1 && !win.isCurrentTrashed; onActivated: { win.detailTab = 1; backend.transcribeRecording(backend.selectedId) } }
    Shortcut {
        sequence: "F2"
        enabled: !win.typing && win.stageMode === 1 && !win.isCurrentTrashed
        onActivated: { renameField.text = win.currentRec.title || ""; renameDialog.open() }
    }
    Shortcut {
        sequence: "C"
        enabled: !win.typing && win.stageMode === 1 && !win.isCurrentTrashed
        onActivated: categoryDialog.open()
    }
    Shortcut {
        sequence: "Delete"
        enabled: !win.typing && win.stageMode === 1 && !win.isCurrentTrashed
        onActivated: backend.trashRecording(backend.selectedId)
    }
    Shortcut { sequence: "P"; enabled: !win.typing && win.stageMode === 1; onActivated: backend.selectPreviousRecording() }
    Shortcut { sequence: "Shift+N"; enabled: !win.typing && win.stageMode === 1; onActivated: backend.selectNextRecording() }
    Shortcut { sequence: "Up"; enabled: !win.typing && backend.recordings.length > 0; onActivated: backend.selectPreviousRecording() }
    Shortcut { sequence: "Down"; enabled: !win.typing && backend.recordings.length > 0; onActivated: backend.selectNextRecording() }
    Shortcut {
        sequence: "Escape"
        enabled: !saveDialog.opened && !renameDialog.opened && !categoryDialog.opened && !bookmarkDialog.opened
                 && !discardDialog.opened && !overwriteDialog.opened && !emptyTrashDialog.opened && !settingsDialog.opened && !helpPopup.opened
        onActivated: {
            if (searchField.activeFocus) {
                searchField.text = ""
                searchField.focus = false
            } else if (transcriptArea.activeFocus) {
                transcriptArea.focus = false
            } else if (win.compact && win.drawerOpen) {
                win.drawerOpen = false
            } else if (win.editMode) {
                win.editMode = false
            } else if (win.stageMode === 0 && backend.hasUnsavedRecording) {
                discardDialog.quitAfter = false
                discardDialog.open()
            }
        }
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        // Dimmed backdrop behind the overlay sidebar in compact mode.
        Rectangle {
            anchors.fill: parent
            z: 1
            visible: win.compact && win.drawerOpen
            color: Qt.rgba(0, 0, 0, 0.4)
            MouseArea {
                anchors.fill: parent
                onClicked: win.drawerOpen = false
            }
        }

        // Left sidebar: library, search, categories, sort, trash.
        Rectangle {
            id: sidebar
            objectName: "sidebar"
            z: 2
            visible: win.sidebarShown
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: win.compact ? Math.min(296, Math.max(220, Math.round(parent.width * 0.78))) : win.sidebarWidth
            color: win.sidebarColor
            clip: true

            Rectangle {
                visible: win.compact
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                width: 1
                color: win.borderColor
            }

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 10

                    // Sidebar top header.
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 2

                        Label {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: "VoiceNote"
                            font.pixelSize: 18
                            font.bold: true
                            elide: Text.ElideRight
                        }

                        ToolButton {
                            objectName: "newRecordingButton"
                            text: "+"
                            font.pixelSize: 18
                            implicitWidth: 32
                            implicitHeight: 32
                            leftPadding: 0
                            rightPadding: 0
                            enabled: !backend.hasUnsavedRecording
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("New recording (N)")
                            Material.roundedScale: theme.radius
                            focusPolicy: Qt.NoFocus
                            onClicked: win.requestNewRecording()
                        }

                        ToolButton {
                            objectName: "settingsButton"
                            text: "⚙"
                            font.pixelSize: 16
                            implicitWidth: 32
                            implicitHeight: 32
                            leftPadding: 0
                            rightPadding: 0
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Settings (,)")
                            Material.roundedScale: theme.radius
                            focusPolicy: Qt.NoFocus
                            onClicked: {
                                if (win.compact) win.drawerOpen = false
                                backend.refreshAudioSources()
                                settingsDialog.open()
                            }
                        }

                        ToolButton {
                            objectName: "hideSidebarButton"
                            text: win.compact ? "✕" : "‹"
                            font.pixelSize: win.compact ? 14 : 20
                            implicitWidth: 32
                            implicitHeight: 32
                            leftPadding: 0
                            rightPadding: 0
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Hide list (L)")
                            Material.roundedScale: theme.radius
                            focusPolicy: Qt.NoFocus
                            onClicked: win.toggleSidebar()
                        }
                    }

                    // Search box.
                    TextField {
                        id: searchField
                        objectName: "searchField"
                        Layout.fillWidth: true
                        placeholderText: qsTr("Search recordings")
                        text: backend.searchQuery
                        Material.roundedScale: theme.radius
                        onTextChanged: backend.searchQuery = text
                    }

                    // Category filter + sort menu.
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        ComboBox {
                            id: categoryFilter
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Material.roundedScale: theme.radius
                            focusPolicy: Qt.NoFocus
                            model: {
                                var items = [
                                    { key: "__all__", label: qsTr("All (%Ln)", "", backend.activeCount) }
                                ]
                                for (var i = 0; i < backend.categories.length; ++i) {
                                    var c = backend.categories[i]
                                    items.push({ key: c, label: win.categoryLabel(c) })
                                }
                                items.push({ key: "__trash__", label: qsTr("Trash (%Ln)", "", backend.trashCount) })
                                return items
                            }
                            textRole: "label"
                            currentIndex: {
                                if (backend.viewingTrash) return model.length - 1
                                if (backend.activeCategory === "") return 0
                                for (var i = 1; i < model.length - 1; ++i) {
                                    if (model[i].key === backend.activeCategory) return i
                                }
                                return 0
                            }
                            onActivated: function(index) {
                                var item = model[index]
                                if (!item) return
                                if (item.key === "__trash__") {
                                    backend.viewingTrash = true
                                } else if (item.key === "__all__") {
                                    backend.setActiveCategory("")
                                } else {
                                    backend.setActiveCategory(item.key)
                                }
                            }
                        }

                        ToolButton {
                            id: sortButton
                            text: "⇅"
                            font.pixelSize: 15
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Sort")
                            Material.roundedScale: theme.radius
                            focusPolicy: Qt.NoFocus
                            onClicked: sortMenu.open()

                            Menu {
                                id: sortMenu
                                y: sortButton.height
                                Material.roundedScale: theme.radius
                                MenuItem { text: qsTr("Date (newest)"); checkable: true; checked: backend.sortBy === "date_desc"; onTriggered: backend.sortBy = "date_desc" }
                                MenuItem { text: qsTr("Date (oldest)"); checkable: true; checked: backend.sortBy === "date_asc"; onTriggered: backend.sortBy = "date_asc" }
                                MenuItem { text: qsTr("Name (A–Z)"); checkable: true; checked: backend.sortBy === "name_asc"; onTriggered: backend.sortBy = "name_asc" }
                                MenuItem { text: qsTr("Name (Z–A)"); checkable: true; checked: backend.sortBy === "name_desc"; onTriggered: backend.sortBy = "name_desc" }
                                MenuItem { text: qsTr("Duration (longest)"); checkable: true; checked: backend.sortBy === "duration_desc"; onTriggered: backend.sortBy = "duration_desc" }
                                MenuItem { text: qsTr("Duration (shortest)"); checkable: true; checked: backend.sortBy === "duration_asc"; onTriggered: backend.sortBy = "duration_asc" }
                            }
                        }
                    }

                    // Trash action bar.
                    RowLayout {
                        visible: backend.viewingTrash && backend.trashCount > 0
                        Layout.fillWidth: true
                        spacing: 6

                        Button {
                            Layout.fillWidth: true
                            text: qsTr("Restore all")
                            flat: true
                            font.pixelSize: 12
                            Material.roundedScale: theme.radius
                            focusPolicy: Qt.NoFocus
                            onClicked: backend.restoreAllTrash()
                        }
                        Button {
                            Layout.fillWidth: true
                            text: qsTr("Empty trash")
                            flat: true
                            font.pixelSize: 12
                            Material.foreground: win.recordRed
                            Material.roundedScale: theme.radius
                            focusPolicy: Qt.NoFocus
                            onClicked: emptyTrashDialog.open()
                        }
                    }

                    // Recordings list.
                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        ListView {
                            id: recordingList
                            objectName: "recordingList"
                            anchors.fill: parent
                            clip: true
                            spacing: 4
                            model: backend.recordings

                            delegate: Rectangle {
                                required property var modelData
                                readonly property bool selected: modelData.id === backend.selectedId
                                width: ListView.view.width
                                height: 68
                                radius: win.smallRadius
                                color: selected ? win.borderColor : (rowMouse.containsMouse ? win.surfaceColor : "transparent")

                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    anchors.topMargin: 8
                                    anchors.bottomMargin: 8
                                    spacing: 3

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6

                                        Label {
                                            Layout.fillWidth: true
                                            text: modelData.title
                                            font.bold: selected
                                            font.pixelSize: 14
                                            elide: Text.ElideRight
                                        }

                                        Label {
                                            text: backend.formatDuration(modelData.durationMs)
                                            font.pixelSize: 12
                                            font.family: "monospace"
                                            color: win.mutedColor
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6

                                        Label {
                                            Layout.fillWidth: true
                                            text: modelData.trashed
                                                  ? qsTr("%Ln days left", "", modelData.daysUntilPurge)
                                                  : win.formatDate(modelData.createdAt)
                                            font.pixelSize: 11
                                            color: win.mutedColor
                                            elide: Text.ElideRight
                                        }

                                        Label {
                                            visible: modelData.mode === "interview"
                                            text: qsTr("Interview")
                                            font.pixelSize: 10
                                            color: win.interviewBlue
                                        }

                                        Label {
                                            visible: modelData.bookmarkCount > 0
                                            text: "⚑ " + modelData.bookmarkCount
                                            font.pixelSize: 10
                                            color: win.recordRed
                                        }

                                        Label {
                                            visible: modelData.hasTranscript
                                            text: "¶"
                                            font.pixelSize: 11
                                            color: theme.accent
                                        }
                                    }
                                }

                                MouseArea {
                                    id: rowMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    enabled: !backend.hasUnsavedRecording
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        backend.selectRecording(modelData.id)
                                        if (win.compact)
                                            win.drawerOpen = false
                                    }
                                }
                            }
                        }

                        Label {
                            objectName: "emptyListLabel"
                            anchors.centerIn: parent
                            width: parent.width - 24
                            visible: recordingList.count === 0
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            color: win.mutedColor
                            font.pixelSize: 13
                            text: backend.viewingTrash
                                  ? qsTr("Trash is empty.")
                                  : (backend.searchQuery.trim() !== ""
                                     ? qsTr("No matching recordings.")
                                     : qsTr("No recordings yet.\nPress Space to record."))
                        }
                    }

                    // Sidebar footer.
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        Label {
                            Layout.fillWidth: true
                            text: backend.viewingTrash
                                  ? qsTr("Removed after 30 days")
                                  : qsTr("%Ln recordings", "", backend.activeCount)
                            font.pixelSize: 11
                            color: win.mutedColor
                            elide: Text.ElideRight
                        }

                        ToolButton {
                            text: "?"
                            font.bold: true
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Shortcuts (?)")
                            Material.roundedScale: theme.radius
                            focusPolicy: Qt.NoFocus
                            onClicked: helpPopup.open()
                        }
                    }
                }
            }

        RowLayout {
            anchors.fill: parent
            spacing: 0

            Item {
                visible: !win.compact && win.sidebarVisible
                Layout.preferredWidth: win.sidebarWidth
                Layout.minimumWidth: 0
                Layout.fillHeight: true
            }

            // Hairline vertical divider.
            Rectangle {
                visible: !win.compact && win.sidebarVisible
                Layout.preferredWidth: 1
                Layout.fillHeight: true
                color: win.borderColor
            }

            // Right main stage.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.fillHeight: true
                spacing: 0

                // Error banner (only visible when something failed).
                Rectangle {
                    visible: backend.statusError !== "" || win.playbackError !== ""
                    Layout.fillWidth: true
                    Layout.preferredHeight: 40
                    color: Qt.rgba(win.recordRed.r, win.recordRed.g, win.recordRed.b, 0.16)

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 16
                        anchors.rightMargin: 12
                        spacing: 8

                        Label {
                            Layout.fillWidth: true
                            text: backend.statusError !== "" ? backend.statusError : win.playbackError
                            color: win.recordRed
                            font.pixelSize: 12
                            elide: Text.ElideRight
                        }

                        ToolButton {
                            text: "✕"
                            Material.roundedScale: theme.radius
                            focusPolicy: Qt.NoFocus
                            onClicked: { backend.clearError(); win.playbackError = "" }
                        }
                    }
                }

                // Notice banner (e.g. export confirmation).
                Rectangle {
                    visible: backend.statusNotice !== ""
                    Layout.fillWidth: true
                    Layout.preferredHeight: 36
                    color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.14)

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 16
                        anchors.rightMargin: 12
                        spacing: 8

                        Label {
                            Layout.fillWidth: true
                            text: backend.statusNotice
                            font.pixelSize: 12
                            elide: Text.ElideRight
                        }

                        ToolButton {
                            text: "✕"
                            Material.roundedScale: theme.radius
                            focusPolicy: Qt.NoFocus
                            onClicked: backend.clearNotice()
                        }
                    }
                }

                // Busy progress strip.
                Rectangle {
                    visible: backend.busy
                    Layout.fillWidth: true
                    Layout.preferredHeight: 34
                    color: win.surfaceColor

                    RowLayout {
                        anchors.centerIn: parent
                        spacing: 10

                        BusyIndicator {
                            running: backend.busy
                            implicitWidth: 18
                            implicitHeight: 18
                        }

                        Label {
                            text: win.busyLabel(backend.busyKind)
                            font.pixelSize: 12
                            color: win.mutedColor
                        }
                    }
                }

                StackLayout {
                    id: stageStack
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.fillHeight: true
                    clip: true
                    currentIndex: win.stageMode

                    // PAGE 0: Samsung-inspired Recorder view.
                    Item {
                        id: recorderPage
                        objectName: "recorderPage"

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: win.compact ? 16 : 28
                            spacing: win.compact ? 14 : 20

                            // Top bar: sidebar toggle (when hidden) + Standard/Interview mode pill.
                            RowLayout {
                                Layout.fillWidth: true

                                ToolButton {
                                    id: recorderMenuBtn
                                    objectName: "recorderMenuButton"
                                    visible: !win.sidebarShown
                                    text: "☰"
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Show list (L)")
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: win.openSidebar()
                                }

                                Item { Layout.fillWidth: true }

                                // Mode segmented pill (Standard / Interview).
                                Rectangle {
                                    Layout.preferredWidth: modeRow.implicitWidth + 8
                                    Layout.preferredHeight: 40
                                    radius: theme.radius
                                    color: win.surfaceColor
                                    border.color: win.borderColor

                                    RowLayout {
                                        id: modeRow
                                        anchors.centerIn: parent
                                        spacing: 4

                                        Button {
                                            id: standardModeBtn
                                            objectName: "standardModeButton"
                                            text: qsTr("Standard")
                                            flat: backend.recordingMode !== "standard"
                                            highlighted: backend.recordingMode === "standard"
                                            enabled: backend.recorderState === "idle"
                                            implicitHeight: 32
                                            topInset: 0
                                            bottomInset: 0
                                            Material.roundedScale: theme.radius
                                            focusPolicy: Qt.NoFocus
                                            onClicked: backend.recordingMode = "standard"
                                            contentItem: Label {
                                                text: standardModeBtn.text
                                                font.pixelSize: 13
                                                font.bold: standardModeBtn.highlighted
                                                color: standardModeBtn.highlighted ? theme.accentForeground : theme.foreground
                                                horizontalAlignment: Text.AlignHCenter
                                                verticalAlignment: Text.AlignVCenter
                                                leftPadding: 14
                                                rightPadding: 14
                                            }
                                        }

                                        Button {
                                            id: interviewModeBtn
                                            objectName: "interviewModeButton"
                                            text: qsTr("Interview")
                                            flat: backend.recordingMode !== "interview"
                                            highlighted: backend.recordingMode === "interview"
                                            enabled: backend.recorderState === "idle"
                                            implicitHeight: 32
                                            topInset: 0
                                            bottomInset: 0
                                            Material.roundedScale: theme.radius
                                            focusPolicy: Qt.NoFocus
                                            onClicked: backend.recordingMode = "interview"
                                            contentItem: Label {
                                                text: interviewModeBtn.text
                                                font.pixelSize: 13
                                                font.bold: interviewModeBtn.highlighted
                                                color: interviewModeBtn.highlighted ? theme.accentForeground : theme.foreground
                                                horizontalAlignment: Text.AlignHCenter
                                                verticalAlignment: Text.AlignVCenter
                                                leftPadding: 14
                                                rightPadding: 14
                                            }
                                        }
                                    }
                                }

                                Item { Layout.fillWidth: true }

                                Item {
                                    visible: !win.sidebarShown
                                    Layout.preferredWidth: recorderMenuBtn.implicitWidth
                                }
                            }

                            Item { Layout.fillHeight: true; Layout.maximumHeight: 28 }

                            // Status dot + label.
                            RowLayout {
                                Layout.alignment: Qt.AlignHCenter
                                spacing: 8

                                Rectangle {
                                    visible: backend.recorderState !== "idle"
                                    Layout.preferredWidth: 10
                                    Layout.preferredHeight: 10
                                    radius: 5
                                    color: backend.recorderState === "recording" ? win.recordRed : theme.accent
                                }

                                Label {
                                    objectName: "recorderStatusLabel"
                                    text: {
                                        if (backend.recorderState === "recording") return qsTr("Recording")
                                        if (backend.recorderState === "paused") return qsTr("Paused")
                                        if (backend.recorderState === "saving") return qsTr("Saving…")
                                        return backend.recordingMode === "interview"
                                               ? qsTr("Interview mode — dual channel")
                                               : qsTr("Ready to record")
                                    }
                                    font.pixelSize: 13
                                    color: backend.recorderState === "recording" ? win.recordRed : win.mutedColor
                                }
                            }

                            // Large centered live timer.
                            Label {
                                objectName: "recorderTimer"
                                Layout.alignment: Qt.AlignHCenter
                                text: backend.formatDuration(backend.recordingElapsedMs, true)
                                font.pixelSize: 56
                                font.family: "monospace"
                                font.weight: Font.Light
                            }

                            // Live waveform canvas.
                            WaveformView {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 200
                                live: true
                                recording: backend.recorderState === "recording"
                                dualChannel: backend.recordingMode === "interview" || backend.stereo
                                peaks: backend.livePeaks
                                peaksRight: backend.livePeaksRight
                                accentColor: theme.accent
                                secondaryColor: win.interviewBlue
                                recordColor: win.recordRed
                                unplayedColor: win.mutedColor
                                surfaceColor: win.surfaceColor
                                textColor: win.mutedColor
                                cornerRadius: theme.radius
                            }

                            // Draft bookmark indicator.
                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                visible: backend.draftBookmarks.length > 0
                                text: qsTr("%Ln bookmarks added", "", backend.draftBookmarks.length)
                                font.pixelSize: 12
                                color: win.recordRed
                            }

                            Item { Layout.fillHeight: true }

                            // Bottom 3-slot Samsung-style transport bar.
                            RowLayout {
                                Layout.alignment: Qt.AlignHCenter
                                spacing: Math.max(12, Math.min(36, Math.round((recorderPage.width - 310) * 0.25)))

                                // Left slot: Bookmark (recording) / Discard (paused).
                                Button {
                                    id: recLeftBtn
                                    Layout.preferredWidth: win.compact ? 92 : 112
                                    visible: backend.recorderState === "recording" || backend.recorderState === "paused"
                                    text: backend.recorderState === "recording" ? qsTr("Bookmark") : qsTr("Discard")
                                    flat: true
                                    Material.foreground: backend.recorderState === "paused" ? win.recordRed : theme.foreground
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: {
                                        if (backend.recorderState === "recording") {
                                            backend.addDraftBookmark()
                                        } else {
                                            discardDialog.quitAfter = false
                                            discardDialog.open()
                                        }
                                    }
                                }

                                // Center slot: big circular Record / Pause / Resume button.
                                Rectangle {
                                    objectName: "recordButton"
                                    Layout.preferredWidth: 74
                                    Layout.preferredHeight: 74
                                    radius: 37
                                    color: backend.recorderState === "recording" ? "transparent" : win.recordRed
                                    border.width: backend.recorderState === "recording" ? 3 : 0
                                    border.color: win.recordRed

                                    // Inner glyph: white dot when idle/paused, red pause bars when recording.
                                    Rectangle {
                                        visible: backend.recorderState !== "recording"
                                        anchors.centerIn: parent
                                        width: 24
                                        height: 24
                                        radius: 12
                                        color: "#FFFFFF"
                                    }

                                    Row {
                                        visible: backend.recorderState === "recording"
                                        anchors.centerIn: parent
                                        spacing: 6
                                        Rectangle { width: 7; height: 24; radius: 2; color: win.recordRed }
                                        Rectangle { width: 7; height: 24; radius: 2; color: win.recordRed }
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        enabled: backend.recorderState !== "saving"
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            if (backend.recorderState === "idle") backend.startRecording()
                                            else if (backend.recorderState === "recording") backend.pauseRecording()
                                            else if (backend.recorderState === "paused") backend.resumeRecording()
                                        }
                                    }
                                }

                                // Right slot: Stop & Save.
                                Button {
                                    id: recSaveBtn
                                    Layout.preferredWidth: win.compact ? 92 : 112
                                    visible: backend.recorderState === "recording" || backend.recorderState === "paused"
                                    text: qsTr("Save")
                                    highlighted: true
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: win.openSaveDialog()
                                    contentItem: Label {
                                        text: recSaveBtn.text
                                        font: recSaveBtn.font
                                        color: theme.accentForeground
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }
                            }

                            Item { Layout.preferredHeight: 8 }
                        }
                    }

                    // PAGE 1: Player & Editor view.
                    Item {
                        id: playerPage
                        objectName: "playerPage"

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: win.compact ? 14 : 20
                            spacing: 10

                            // Header row: toggle list, title, actions.
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                ToolButton {
                                    objectName: "playerMenuButton"
                                    visible: !win.sidebarShown
                                    text: "☰"
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Show list (L)")
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: win.openSidebar()
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 2

                                    Label {
                                        objectName: "playerTitle"
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        text: win.currentRec && win.currentRec.title ? win.currentRec.title : ""
                                        font.pixelSize: 22
                                        font.bold: true
                                        elide: Text.ElideRight
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        clip: true
                                        spacing: 10

                                        Label {
                                            text: win.currentRec ? win.formatDate(win.currentRec.createdAt) : ""
                                            font.pixelSize: 12
                                            color: win.mutedColor
                                        }
                                        Label {
                                            text: win.currentRec ? backend.formatFileSize(win.currentRec.sizeBytes || 0) : ""
                                            font.pixelSize: 12
                                            color: win.mutedColor
                                        }
                                        Label {
                                            visible: !win.isCurrentTrashed && Boolean(win.currentRec && win.currentRec.category)
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            text: win.currentRec ? win.categoryLabel(win.currentRec.category) : ""
                                            font.pixelSize: 12
                                            color: theme.accent
                                            elide: Text.ElideRight
                                            MouseArea {
                                                anchors.fill: parent
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: categoryDialog.open()
                                            }
                                        }
                                    }
                                }

                                Button {
                                    visible: !win.isCurrentTrashed
                                    text: win.editMode ? qsTr("Done") : qsTr("Edit")
                                    flat: !win.editMode
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: win.editMode ? (win.editMode = false) : win.enterEditMode()
                                }

                                ToolButton {
                                    id: moreBtn
                                    visible: !win.isCurrentTrashed
                                    text: "⋮"
                                    font.pixelSize: 18
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("More options")
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: moreMenu.open()

                                    Menu {
                                        id: moreMenu
                                        y: moreBtn.height
                                        Material.roundedScale: theme.radius
                                        MenuItem {
                                            text: qsTr("Rename (F2)")
                                            onTriggered: { renameField.text = win.currentRec.title || ""; renameDialog.open() }
                                        }
                                        MenuItem {
                                            text: qsTr("Category (C)")
                                            onTriggered: categoryDialog.open()
                                        }
                                        MenuItem {
                                            text: qsTr("Reduce noise")
                                            onTriggered: backend.reduceNoise(backend.selectedId, false)
                                        }
                                        MenuItem {
                                            text: qsTr("Transcribe (T)")
                                            onTriggered: { win.detailTab = 1; backend.transcribeRecording(backend.selectedId) }
                                        }
                                        MenuItem {
                                            text: qsTr("Export copy to Downloads")
                                            onTriggered: backend.exportToDownloads(backend.selectedId)
                                        }
                                        MenuSeparator {}
                                        MenuItem {
                                            text: qsTr("Move to trash")
                                            onTriggered: backend.trashRecording(backend.selectedId)
                                        }
                                    }
                                }

                                // Trash-specific actions when viewing a deleted recording.
                                Button {
                                    visible: win.isCurrentTrashed
                                    text: qsTr("Restore")
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: backend.restoreRecording(backend.selectedId)
                                }
                                Button {
                                    visible: win.isCurrentTrashed
                                    text: qsTr("Delete permanently")
                                    flat: true
                                    Material.foreground: win.recordRed
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: backend.deleteRecordingPermanently(backend.selectedId)
                                }
                            }

                            // Interactive waveform scrubber.
                            WaveformView {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 140
                                live: false
                                dualChannel: Boolean(win.currentRec && (win.currentRec.mode === "interview"
                                             || (win.currentRec.peaksRight && win.currentRec.peaksRight.length > 0)))
                                peaks: win.currentRec && win.currentRec.peaks ? win.currentRec.peaks : []
                                peaksRight: win.currentRec && win.currentRec.peaksRight ? win.currentRec.peaksRight : []
                                durationMs: win.currentDurationMs
                                positionMs: win.displayPositionMs
                                bookmarks: win.currentRec && win.currentRec.bookmarks ? win.currentRec.bookmarks : []
                                repeatActive: win.repeatStartMs >= 0
                                repeatStartMs: win.repeatStartMs
                                repeatEndMs: win.repeatEndMs
                                editMode: win.editMode
                                keepSelection: win.editKeepSelection
                                trimStartMs: win.trimStartMs
                                trimEndMs: win.trimEndMs
                                accentColor: theme.accent
                                secondaryColor: win.interviewBlue
                                recordColor: win.recordRed
                                unplayedColor: win.mutedColor
                                surfaceColor: win.surfaceColor
                                textColor: win.mutedColor
                                playheadColor: theme.foreground
                                cornerRadius: theme.radius
                                onSeekRequested: function(ms) { win.seekTo(ms) }
                                onBookmarkClicked: function(ms) { win.seekTo(ms) }
                                onTrimChanged: function(s, e) { win.trimStartMs = s; win.trimEndMs = e }
                            }

                            // Elapsed / total time row (stays LTR to match the waveform).
                            RowLayout {
                                Layout.fillWidth: true
                                LayoutMirroring.enabled: false
                                LayoutMirroring.childrenInherit: true

                                Label {
                                    text: backend.formatDuration(win.displayPositionMs)
                                    font.family: "monospace"
                                    font.pixelSize: 13
                                }
                                Item { Layout.fillWidth: true }
                                Label {
                                    visible: win.editMode
                                    text: backend.formatDuration(win.trimStartMs) + " – " + backend.formatDuration(win.trimEndMs)
                                    font.family: "monospace"
                                    font.pixelSize: 12
                                    color: theme.accent
                                }
                                Item { visible: win.editMode; Layout.fillWidth: true }
                                Label {
                                    text: backend.formatDuration(win.currentDurationMs)
                                    font.family: "monospace"
                                    font.pixelSize: 13
                                    color: win.mutedColor
                                }
                            }

                            // Inline Edit / Trim toolbar (wraps onto two rows on narrow tiles).
                            Rectangle {
                                visible: win.editMode && !win.isCurrentTrashed
                                Layout.fillWidth: true
                                Layout.preferredHeight: editFlow.implicitHeight + 16
                                radius: theme.radius
                                color: win.surfaceColor
                                border.color: win.borderColor

                                Flow {
                                    id: editFlow
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    spacing: 8

                                    Button {
                                        text: qsTr("Keep selection")
                                        flat: !win.editKeepSelection
                                        Material.roundedScale: theme.radius
                                        focusPolicy: Qt.NoFocus
                                        onClicked: win.editKeepSelection = true
                                    }
                                    Button {
                                        text: qsTr("Delete selection")
                                        flat: win.editKeepSelection
                                        Material.roundedScale: theme.radius
                                        focusPolicy: Qt.NoFocus
                                        onClicked: win.editKeepSelection = false
                                    }
                                    Button {
                                        id: saveCopyBtn
                                        text: qsTr("Save as copy")
                                        highlighted: true
                                        Material.roundedScale: theme.radius
                                        focusPolicy: Qt.NoFocus
                                        onClicked: win.applyEdit(false)
                                        contentItem: Label {
                                            text: saveCopyBtn.text
                                            font: saveCopyBtn.font
                                            color: theme.accentForeground
                                            horizontalAlignment: Text.AlignHCenter
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                    }
                                    Button {
                                        text: qsTr("Overwrite")
                                        flat: true
                                        Material.foreground: win.recordRed
                                        Material.roundedScale: theme.radius
                                        focusPolicy: Qt.NoFocus
                                        onClicked: overwriteDialog.open()
                                    }
                                }
                            }

                            // Samsung-style playback controls strip (Speed, Skip muted, A-B Repeat).
                            RowLayout {
                                visible: !win.isCurrentTrashed && !win.editMode
                                Layout.alignment: Qt.AlignHCenter
                                spacing: win.compact ? 4 : 10

                                Button {
                                    id: speedBtn
                                    text: win.formatSpeed(win.playbackRate)
                                    flat: win.playbackRate === 1.0
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: {
                                        var idx = win.speedSteps.indexOf(win.playbackRate)
                                        win.playbackRate = win.speedSteps[(idx + 1) % win.speedSteps.length]
                                    }
                                }

                                Button {
                                    id: skipMutedBtn
                                    text: qsTr("Skip muted")
                                    flat: !win.skipMuted
                                    highlighted: win.skipMuted
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: win.skipMuted = !win.skipMuted
                                    contentItem: Label {
                                        text: skipMutedBtn.text
                                        font: skipMutedBtn.font
                                        color: skipMutedBtn.highlighted ? theme.accentForeground : theme.foreground
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }

                                Button {
                                    id: repeatBtn
                                    text: win.repeatStartMs < 0
                                          ? qsTr("Repeat A–B")
                                          : (win.repeatEndMs < 0 ? qsTr("Set B") : qsTr("A–B on"))
                                    flat: win.repeatStartMs < 0
                                    highlighted: win.repeatStartMs >= 0
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: win.cycleRepeat()
                                    contentItem: Label {
                                        text: repeatBtn.text
                                        font: repeatBtn.font
                                        color: repeatBtn.highlighted ? theme.accentForeground : theme.foreground
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }
                            }

                            // Transport bar.
                            RowLayout {
                                visible: !win.isCurrentTrashed
                                Layout.alignment: Qt.AlignHCenter
                                spacing: win.compact ? 8 : 20

                                ToolButton {
                                    text: "«"
                                    font.pixelSize: 22
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Previous (P)")
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: backend.selectPreviousRecording()
                                }

                                ToolButton {
                                    text: "−5s"
                                    font.pixelSize: 13
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Back 5 seconds (Left)")
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: win.seekTo(win.displayPositionMs - 5000)
                                }

                                Rectangle {
                                    objectName: "playPauseButton"
                                    Layout.preferredWidth: 56
                                    Layout.preferredHeight: 56
                                    radius: 28
                                    color: theme.accent

                                    Label {
                                        anchors.centerIn: parent
                                        text: win.isPlaying ? "❚❚" : "▶"
                                        font.pixelSize: 18
                                        color: theme.accentForeground
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: win.togglePlayPause()
                                    }
                                }

                                ToolButton {
                                    text: "+5s"
                                    font.pixelSize: 13
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Forward 5 seconds (Right)")
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: win.seekTo(win.displayPositionMs + 5000)
                                }

                                ToolButton {
                                    text: "»"
                                    font.pixelSize: 22
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Next (Shift+N)")
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: backend.selectNextRecording()
                                }
                            }

                            // Lower detail tabs: Bookmarks | Transcript.
                            TabBar {
                                id: detailTabs
                                Layout.fillWidth: true
                                currentIndex: win.detailTab
                                onCurrentIndexChanged: win.detailTab = currentIndex
                                background: Rectangle { color: "transparent" }

                                TabButton {
                                    text: qsTr("Bookmarks (%Ln)", "", win.currentRec && win.currentRec.bookmarkCount ? win.currentRec.bookmarkCount : 0)
                                    focusPolicy: Qt.NoFocus
                                }
                                TabButton {
                                    text: qsTr("Transcript")
                                    focusPolicy: Qt.NoFocus
                                }
                            }

                            StackLayout {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                currentIndex: win.detailTab

                                // Bookmarks tab.
                                Item {
                                    ColumnLayout {
                                        anchors.fill: parent
                                        anchors.topMargin: 8
                                        spacing: 8

                                        RowLayout {
                                            Layout.fillWidth: true
                                            visible: !win.isCurrentTrashed

                                            Item { Layout.fillWidth: true }
                                            Button {
                                                text: qsTr("Add bookmark at %1").arg(backend.formatDuration(win.displayPositionMs))
                                                flat: true
                                                topInset: 0
                                                bottomInset: 0
                                                implicitHeight: 32
                                                Material.roundedScale: theme.radius
                                                focusPolicy: Qt.NoFocus
                                                onClicked: {
                                                    bookmarkDialog.bookmarkId = ""
                                                    bookmarkDialog.timeMs = Math.round(win.displayPositionMs)
                                                    bookmarkNoteField.text = ""
                                                    bookmarkDialog.open()
                                                }
                                            }
                                        }

                                        Item {
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true

                                            ListView {
                                                anchors.fill: parent
                                                clip: true
                                                spacing: 4
                                                model: win.currentRec && win.currentRec.bookmarks ? win.currentRec.bookmarks : []

                                                delegate: Rectangle {
                                                    required property var modelData
                                                    width: ListView.view.width
                                                    height: 44
                                                    radius: win.smallRadius
                                                    color: win.surfaceColor

                                                    RowLayout {
                                                        anchors.fill: parent
                                                        anchors.leftMargin: 12
                                                        anchors.rightMargin: 8
                                                        spacing: 12

                                                        Label {
                                                            text: backend.formatDuration(modelData.timeMs)
                                                            font.family: "monospace"
                                                            font.bold: true
                                                            color: win.recordRed
                                                            MouseArea {
                                                                anchors.fill: parent
                                                                cursorShape: Qt.PointingHandCursor
                                                                onClicked: win.seekTo(modelData.timeMs)
                                                            }
                                                        }

                                                        Label {
                                                            Layout.fillWidth: true
                                                            Layout.minimumWidth: 0
                                                            text: modelData.note && modelData.note !== "" ? modelData.note : qsTr("Bookmark")
                                                            elide: Text.ElideRight
                                                            MouseArea {
                                                                anchors.fill: parent
                                                                cursorShape: Qt.PointingHandCursor
                                                                onClicked: win.seekTo(modelData.timeMs)
                                                            }
                                                        }

                                                        ToolButton {
                                                            visible: !win.isCurrentTrashed
                                                            text: "✎"
                                                            Material.roundedScale: theme.radius
                                                            focusPolicy: Qt.NoFocus
                                                            onClicked: {
                                                                bookmarkDialog.bookmarkId = modelData.id
                                                                bookmarkDialog.timeMs = modelData.timeMs
                                                                bookmarkNoteField.text = modelData.note || ""
                                                                bookmarkDialog.open()
                                                            }
                                                        }

                                                        ToolButton {
                                                            visible: !win.isCurrentTrashed
                                                            text: "✕"
                                                            Material.roundedScale: theme.radius
                                                            focusPolicy: Qt.NoFocus
                                                            onClicked: backend.deleteBookmark(backend.selectedId, modelData.id)
                                                        }
                                                    }
                                                }
                                            }

                                            Label {
                                                anchors.centerIn: parent
                                                visible: !(win.currentRec && win.currentRec.bookmarks && win.currentRec.bookmarks.length > 0)
                                                text: qsTr("No bookmarks yet. Press B to mark a moment.")
                                                color: win.mutedColor
                                                font.pixelSize: 13
                                            }
                                        }
                                    }
                                }

                                // Transcript tab.
                                Item {
                                    ColumnLayout {
                                        anchors.fill: parent
                                        anchors.topMargin: 8
                                        spacing: 8

                                        Flow {
                                            Layout.fillWidth: true
                                            spacing: 8

                                            Button {
                                                id: transcribeBtn
                                                visible: !win.isCurrentTrashed
                                                enabled: !backend.transcribing
                                                text: backend.transcribing ? qsTr("Transcribing…") : qsTr("Transcribe with Superwhisper")
                                                highlighted: !(win.currentRec && win.currentRec.hasTranscript)
                                                Material.roundedScale: theme.radius
                                                focusPolicy: Qt.NoFocus
                                                onClicked: backend.transcribeRecording(backend.selectedId)
                                                contentItem: Label {
                                                    text: transcribeBtn.text
                                                    font: transcribeBtn.font
                                                    color: transcribeBtn.highlighted ? theme.accentForeground : theme.foreground
                                                    horizontalAlignment: Text.AlignHCenter
                                                    verticalAlignment: Text.AlignVCenter
                                                }
                                            }

                                            Button {
                                                visible: transcriptArea.text !== (win.currentRec && win.currentRec.transcript ? win.currentRec.transcript : "")
                                                text: qsTr("Save transcript")
                                                flat: true
                                                Material.roundedScale: theme.radius
                                                focusPolicy: Qt.NoFocus
                                                onClicked: backend.updateTranscript(backend.selectedId, transcriptArea.text)
                                            }

                                            Button {
                                                visible: transcriptArea.text.trim() !== ""
                                                text: qsTr("Copy")
                                                flat: true
                                                Material.roundedScale: theme.radius
                                                focusPolicy: Qt.NoFocus
                                                onClicked: {
                                                    transcriptArea.selectAll()
                                                    transcriptArea.copy()
                                                    transcriptArea.deselect()
                                                }
                                            }
                                        }

                                        ScrollView {
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true
                                            clip: true

                                            TextArea {
                                                id: transcriptArea
                                                wrapMode: TextArea.Wrap
                                                readOnly: win.isCurrentTrashed
                                                placeholderText: qsTr("No transcript yet. Click Transcribe to generate one with Superwhisper.")
                                                text: win.currentRec && win.currentRec.transcript ? win.currentRec.transcript : ""
                                                background: Rectangle {
                                                    color: win.surfaceColor
                                                    radius: win.smallRadius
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

    // Save recording dialog.
    Dialog {
        id: saveDialog
        objectName: "saveDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Save recording")
        Material.roundedScale: theme.radius
        background: Rectangle { color: theme.background; border.color: win.borderColor; radius: theme.radius }
        standardButtons: Dialog.Save | Dialog.Cancel
        onOpened: { saveTitleField.forceActiveFocus(); saveTitleField.selectAll() }
        onAccepted: {
            var cat = backend.categories[saveCategoryBox.currentIndex] || "Uncategorized"
            backend.saveRecording(saveTitleField.text, cat)
        }

        ColumnLayout {
            implicitWidth: 360
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            TextField {
                id: saveTitleField
                Layout.fillWidth: true
                placeholderText: qsTr("Recording title")
                Material.roundedScale: theme.radius
                onAccepted: saveDialog.accept()
            }

            ComboBox {
                id: saveCategoryBox
                Layout.fillWidth: true
                Material.roundedScale: theme.radius
                model: backend.categories.map(function(c) { return win.categoryLabel(c) })
            }
        }
    }

    // Rename recording dialog.
    Dialog {
        id: renameDialog
        objectName: "renameDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Rename recording")
        Material.roundedScale: theme.radius
        background: Rectangle { color: theme.background; border.color: win.borderColor; radius: theme.radius }
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: { renameField.forceActiveFocus(); renameField.selectAll() }
        onAccepted: backend.renameRecording(backend.selectedId, renameField.text)

        TextField {
            id: renameField
            implicitWidth: 340
            placeholderText: qsTr("Title")
            Material.roundedScale: theme.radius
            onAccepted: renameDialog.accept()
        }
    }

    // Category assign / create dialog.
    Dialog {
        id: categoryDialog
        objectName: "categoryDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Category")
        Material.roundedScale: theme.radius
        background: Rectangle { color: theme.background; border.color: win.borderColor; radius: theme.radius }
        standardButtons: Dialog.Close

        ColumnLayout {
            implicitWidth: 340
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: backend.categories
                delegate: RowLayout {
                    required property string modelData
                    Layout.fillWidth: true

                    Button {
                        Layout.fillWidth: true
                        text: win.categoryLabel(modelData)
                        flat: !(win.currentRec && win.currentRec.category === modelData)
                        Material.roundedScale: theme.radius
                        onClicked: {
                            backend.setRecordingCategory(backend.selectedId, modelData)
                            categoryDialog.close()
                        }
                    }

                    ToolButton {
                        visible: modelData !== "Uncategorized" && modelData !== "Interviews"
                        text: "✕"
                        Material.roundedScale: theme.radius
                        onClicked: backend.deleteCategory(modelData)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                TextField {
                    id: newCategoryField
                    Layout.fillWidth: true
                    placeholderText: qsTr("New category")
                    Material.roundedScale: theme.radius
                    onAccepted: {
                        if (backend.addCategory(text)) {
                            backend.setRecordingCategory(backend.selectedId, text.trim())
                            text = ""
                            categoryDialog.close()
                        }
                    }
                }
                Button {
                    text: qsTr("Add")
                    Material.roundedScale: theme.radius
                    onClicked: {
                        if (backend.addCategory(newCategoryField.text)) {
                            backend.setRecordingCategory(backend.selectedId, newCategoryField.text.trim())
                            newCategoryField.text = ""
                            categoryDialog.close()
                        }
                    }
                }
            }
        }
    }

    // Add / edit bookmark note dialog.
    Dialog {
        id: bookmarkDialog
        objectName: "bookmarkDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        property string bookmarkId: ""
        property int timeMs: 0
        title: bookmarkId === "" ? qsTr("Add bookmark") : qsTr("Edit bookmark")
        Material.roundedScale: theme.radius
        background: Rectangle { color: theme.background; border.color: win.borderColor; radius: theme.radius }
        standardButtons: Dialog.Save | Dialog.Cancel
        onOpened: { bookmarkNoteField.forceActiveFocus(); bookmarkNoteField.selectAll() }
        onAccepted: {
            if (bookmarkId === "")
                backend.addBookmark(backend.selectedId, timeMs, bookmarkNoteField.text)
            else
                backend.updateBookmark(backend.selectedId, bookmarkId, bookmarkNoteField.text)
        }

        ColumnLayout {
            implicitWidth: 340
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: backend.formatDuration(bookmarkDialog.timeMs)
                font.family: "monospace"
                color: win.recordRed
            }
            TextField {
                id: bookmarkNoteField
                Layout.fillWidth: true
                placeholderText: qsTr("Note (optional)")
                Material.roundedScale: theme.radius
                onAccepted: bookmarkDialog.accept()
            }
        }
    }

    // Discard unsaved recording confirmation.
    Dialog {
        id: discardDialog
        objectName: "discardDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        property bool quitAfter: false
        title: qsTr("Discard recording?")
        Material.roundedScale: theme.radius
        background: Rectangle { color: theme.background; border.color: win.borderColor; radius: theme.radius }
        standardButtons: Dialog.Discard | Dialog.Cancel
        onDiscarded: {
            backend.cancelRecording()
            if (quitAfter)
                Qt.quit()
        }

        ColumnLayout {
            implicitWidth: 320
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("This recording has not been saved yet.")
            }
        }
    }

    // Overwrite original confirmation.
    Dialog {
        id: overwriteDialog
        objectName: "overwriteDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Overwrite original?")
        Material.roundedScale: theme.radius
        background: Rectangle { color: theme.background; border.color: win.borderColor; radius: theme.radius }
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: win.applyEdit(true)

        ColumnLayout {
            implicitWidth: 320
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("This replaces the original audio file. Use Save as copy to keep both.")
            }
        }
    }

    // Empty trash confirmation.
    Dialog {
        id: emptyTrashDialog
        objectName: "emptyTrashDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Empty trash?")
        Material.roundedScale: theme.radius
        background: Rectangle { color: theme.background; border.color: win.borderColor; radius: theme.radius }
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: backend.emptyTrash()

        ColumnLayout {
            implicitWidth: 320
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("All recordings in the trash will be permanently deleted.")
            }
        }
    }

    // Settings dialog.
    Dialog {
        id: settingsDialog
        objectName: "settingsDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Settings")
        Material.roundedScale: theme.radius
        background: Rectangle { color: theme.background; border.color: win.borderColor; radius: theme.radius }
        standardButtons: Dialog.Close

        ColumnLayout {
            implicitWidth: Math.max(300, Math.min(420, win.width - 72))
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label { text: qsTr("Recording quality"); font.pixelSize: 12; color: win.mutedColor }
            ComboBox {
                Layout.fillWidth: true
                Material.roundedScale: theme.radius
                readonly property var keys: ["low", "medium", "high", "lossless"]
                model: keys.map(function(k) { return win.qualityLabel(k) })
                currentIndex: Math.max(0, keys.indexOf(backend.quality))
                onActivated: function(i) { backend.quality = keys[i] }
            }

            Label { text: qsTr("Microphone"); font.pixelSize: 12; color: win.mutedColor }
            ComboBox {
                Layout.fillWidth: true
                Material.roundedScale: theme.radius
                model: {
                    var list = [{ name: "", label: qsTr("System default") }]
                    for (var i = 0; i < backend.audioSources.length; ++i)
                        list.push(backend.audioSources[i])
                    return list
                }
                textRole: "label"
                currentIndex: {
                    for (var i = 0; i < model.length; ++i) {
                        if (model[i].name === backend.inputDevice) return i
                    }
                    return 0
                }
                onActivated: function(i) { backend.inputDevice = model[i].name }
            }

            Label { text: qsTr("Second input (Interview mode)"); font.pixelSize: 12; color: win.mutedColor }
            ComboBox {
                Layout.fillWidth: true
                Material.roundedScale: theme.radius
                model: {
                    var list = [{ name: "", label: qsTr("None (stereo microphone)") }]
                    for (var i = 0; i < backend.audioSources.length; ++i)
                        list.push(backend.audioSources[i])
                    return list
                }
                textRole: "label"
                currentIndex: {
                    for (var i = 0; i < model.length; ++i) {
                        if (model[i].name === backend.secondaryInputDevice) return i
                    }
                    return 0
                }
                onActivated: function(i) { backend.secondaryInputDevice = model[i].name }
            }

            Switch {
                text: qsTr("Record in stereo")
                checked: backend.stereo
                onToggled: backend.stereo = checked
            }

            Switch {
                text: qsTr("Play continuously")
                checked: backend.playContinuously
                onToggled: backend.playContinuously = checked
            }

            Label {
                Layout.fillWidth: true
                text: qsTr("Folder: %1").arg(backend.storagePath)
                font.pixelSize: 11
                color: win.mutedColor
                elide: Text.ElideMiddle
            }
        }
    }

    // Keyboard shortcuts overlay.
    Popup {
        id: helpPopup
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Keyboard shortcuts")
                font.pixelSize: 16
                font.bold: true
                bottomPadding: 6
            }

            Repeater {
                model: [
                    { keys: "Space", action: qsTr("Record / Pause / Play") },
                    { keys: "S / Enter", action: qsTr("Stop and save recording") },
                    { keys: "B", action: qsTr("Add bookmark") },
                    { keys: "N", action: qsTr("New recording") },
                    { keys: "Left / Right", action: qsTr("Seek back or forward 5 seconds") },
                    { keys: "[ / ]", action: qsTr("Change playback speed") },
                    { keys: "M", action: qsTr("Toggle skip muted") },
                    { keys: "R", action: qsTr("Set or clear A–B repeat") },
                    { keys: "E", action: qsTr("Edit / trim recording") },
                    { keys: "T", action: qsTr("Transcribe with Superwhisper") },
                    { keys: "F2", action: qsTr("Rename recording") },
                    { keys: "C", action: qsTr("Change category") },
                    { keys: "Delete", action: qsTr("Move to trash") },
                    { keys: "L", action: qsTr("Show or hide list") },
                    { keys: "/", action: qsTr("Search recordings") },
                    { keys: ",", action: qsTr("Open settings") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 96
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                        font.pixelSize: 12
                    }
                    Label {
                        text: modelData.action
                        font.pixelSize: 12
                    }
                }
            }
        }
    }
}
