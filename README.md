# VoiceNote

![VoiceNote](share/screenshot.png)

A desktop voice recorder for [Omarchy](https://omarchy.org), modeled on Samsung Voice Recorder and tailored for Linux: one window, keyboard-first, following your Omarchy theme, window rounding, and language live.

## What it does

- **Standard and Interview recording**: single-channel mono/stereo capture or dual-channel interview mode (merging two PipeWire/PulseAudio inputs, such as your microphone and desktop monitor audio, into separate top/bottom waveforms).
- **Pause, resume, and live bookmarks**: pause and resume mid-recording, drop timestamped bookmarks while speaking, and review the title and category before saving.
- **Interactive waveform playback**: click or drag to scrub, change playback speed (`0.5×` to `2.0×`), toggle **Skip muted** to jump over silent stretches, and set **A–B repeat** loops.
- **Non-destructive editing**: enter Edit mode to drag In/Out handles, keep or delete the selected section, or run **Reduce noise** (`ffmpeg` high-pass + FFT denoise). Saves as a new copy by default, or overwrites after confirmation.
- **Transcription**: transcribe recordings directly through the local **Superwhisper** CLI (`superwhisper transcribe`), edit the text, and copy it.
- **Library organization**: search across titles, categories, bookmarks, and transcripts; filter by custom categories; sort by date, name, or duration; and recover deleted memos from the 30-day Trash.
- **Instant startup**: Qt Multimedia loads lazily on first playback so opening the window never stalls on GPU decoder probing.

## Keyboard shortcuts

| Key | Action |
| --- | --- |
| `Space` | Record / Pause / Resume / Play |
| `S` / `Enter` | Stop and save recording |
| `B` | Add bookmark |
| `N` | New recording |
| `Left` / `Right` | Seek back or forward 5 seconds |
| `[` / `]` | Change playback speed |
| `M` | Toggle skip muted |
| `R` | Set or clear A–B repeat |
| `E` | Edit / trim recording |
| `T` | Transcribe with Superwhisper |
| `F2` | Rename recording |
| `C` | Change category |
| `Delete` | Move to trash |
| `P` / `Shift+N` | Previous / next recording |
| `Up` / `Down` | Move selection in the list |
| `L` | Show or hide the list sidebar |
| `/` / `Ctrl+F` | Search recordings |
| `,` / `Ctrl+,` | Open settings |
| `?` | Show or hide shortcuts |
| `Q` / `Ctrl+Q` | Quit (asks before discarding an unsaved recording) |

## Build and test

```bash
./bin/build
./bin/test
cmake --install build --prefix ~/.local
```

Requires `cmake`, `qt6-base`, `qt6-declarative`, `qt6-multimedia`, `qt6-svg`, `qt6-wayland`, `ffmpeg`, and `libpulse` (`parecord` / `pactl`, provided by PipeWire's PulseAudio layer).

## License

MIT
