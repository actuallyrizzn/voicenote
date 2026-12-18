import QtQuick
import QtMultimedia

// Isolated in a separate file loaded lazily by Main.qml so Qt Multimedia's
// FFmpeg backend does not probe GPU hardware decoders on app startup.
Item {
    id: engine

    property url source
    property real playbackRate: 1.0
    property alias position: player.position
    property alias duration: player.duration
    readonly property bool playing: player.playbackState === MediaPlayer.PlayingState
    readonly property bool paused: player.playbackState === MediaPlayer.PausedState
    readonly property bool seekable: player.seekable

    signal finished()
    signal errorOccurred(string message)

    function play() { player.play() }
    function pause() { player.pause() }
    function stop() { player.stop() }
    function seek(ms) { player.setPosition(Math.max(0, ms)) }

    AudioOutput {
        id: output
        volume: 1.0
    }

    MediaPlayer {
        id: player
        source: engine.source
        audioOutput: output
        playbackRate: engine.playbackRate

        onMediaStatusChanged: {
            if (mediaStatus === MediaPlayer.EndOfMedia)
                engine.finished()
        }
        onErrorOccurred: function(error, errorString) {
            if (error !== MediaPlayer.NoError)
                engine.errorOccurred(errorString)
        }
    }
}
