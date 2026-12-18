# VoiceNote

[![Test](https://github.com/actuallyrizzn/voicenote/actions/workflows/test.yml/badge.svg)](https://github.com/actuallyrizzn/voicenote/actions/workflows/test.yml)
[![Code License: AGPL v3](https://img.shields.io/badge/Code-AGPLv3-blue.svg)](LICENSE)
[![Docs License: CC BY-SA 4.0](https://img.shields.io/badge/Docs-CC%20BY--SA%204.0-lightgrey.svg)](LICENSE-DOCS)

A desktop voice recorder for [Omarchy](https://omarchy.org), modeled on Samsung Voice Recorder and built the Omarchy way: one C++17 / Qt Quick window, keyboard-first, instant startup, following your Omarchy theme, Hyprland window rounding, and language live.

![VoiceNote player view](share/screenshot.png)

## Features

- **Standard & Interview recording**: capture mono or stereo audio from PipeWire/PulseAudio, or switch to **Interview** mode and select a second input in Settings (such as a second microphone or a desktop `.monitor` source) to merge both streams into separate top/bottom waveforms.
- **Pause, resume & live bookmarks**: pause and resume mid-recording without losing your take, drop timestamped bookmark flags while recording, and pick a title and category before saving.
- **Interactive waveform playback**: click or drag to scrub, jump between bookmark flags, adjust playback speed (`0.5×`–`2.0×`), toggle **Skip muted** to jump over silent stretches (while preserving brief natural pauses), and loop sections with **A–B repeat**.
- **Non-destructive editing**: open **Edit** mode to drag In/Out handles and either **Keep selection** or **Delete selection**, or run **Reduce noise** (`ffmpeg` high-pass + FFT denoise). Saves a new copy by default; overwriting always asks for confirmation and shifts surviving bookmark timestamps automatically.
- **Local transcription**: transcribe recordings with the local **Superwhisper** CLI (`superwhisper transcribe`), edit the resulting text inline, and copy it to the clipboard.
- **Library organization & 30-day Trash**: search across titles, categories, bookmarks, and transcripts; create, rename, and delete custom categories; sort by date, name, or duration; export a copy to `~/Downloads`; and restore deleted memos within 30 days.
- **Responsive for tiling windows**: on wide windows (`≥ 760px`), the library stays docked in a collapsible left sidebar; on narrow or half-screen Hyprland tiles (`< 760px`), it automatically collapses into an overlay drawer behind `☰` (or `L` / `/`) so the recorder and player controls keep the full width.
- **Instant startup**: `MediaPlayer` and `AudioOutput` are isolated in `AudioEngine.qml` and loaded lazily on first playback, so opening the window never stalls on GPU hardware-decoder probing.
- **Safe, atomic storage**: metadata and settings are written atomically via `QSaveFile` (`setDirectWriteFallback(false)`), and encoding/editing/transcription run asynchronously off the GUI thread with `QEventLoopLocker` so in-flight jobs finish cleanly even if you close the window.
- **Native Omarchy integration**: live-reloads `~/.local/state/omarchy/current/theme/colors.toml` (dark and light themes), Hyprland `decoration:rounding` via the event socket, and `~/.config/omarchy/language` (English and Danish included, plus RTL mirroring).

<details>
<summary>Compact half-screen tile view (645×718)</summary>

![VoiceNote compact recorder view](share/screenshot-compact.png)

</details>

## Installation

### Omarchy / Arch Linux (from source)

1. Install dependencies (most are already installed on Omarchy):

   ```bash
   omarchy-pkg-add base-devel cmake qt6-base qt6-declarative qt6-multimedia qt6-multimedia-ffmpeg qt6-svg qt6-wayland ffmpeg libpulse
   ```

   *(On plain Arch Linux, replace `omarchy-pkg-add` with `sudo pacman -S --needed`.)*

2. Clone, build, and install for your user (adds **VoiceNote** to the app launcher under `Super + Space`):

   ```bash
   git clone https://github.com/actuallyrizzn/voicenote.git
   cd voicenote
   ./bin/build
   cmake --install build --prefix ~/.local
   ```

Make sure `~/.local/bin` is on your `PATH` (Omarchy includes it by default).

### Omarchy package repository

Once accepted into [`omacom/omarchy-pkgs`](https://github.com/omacom/omarchy-pkgs), install with:

```bash
omarchy pkg add voicenote
```

*(If you previously installed to `~/.local`, remove the local copy first so its `.desktop` file does not shadow the system package — see Uninstall below.)*

### Optional: Superwhisper transcription

VoiceNote calls `superwhisper transcribe <file>` when you press `T` or click **Transcribe with Superwhisper**. Install Superwhisper on your machine (and download an offline model if you want fully local transcription) to enable it. If Superwhisper is not installed, all recording, playback, and editing features continue to work normally.

### Uninstall (local install)

```bash
xargs rm < build/install_manifest.txt
```

Your recordings remain untouched under `~/.local/share/voicenote/`.

## Usage

- **Launch from the desktop**: press `Super + Space` and type `VoiceNote`.
- **Import an audio file from the CLI**:

  ```bash
  voicenote /path/to/recording.m4a
  ```

- **Override the data directory** (useful for testing or separate libraries):

  ```bash
  VOICENOTE_DATA_DIR=/path/to/dir voicenote
  ```

- **Where files live**:
  - `~/.local/share/voicenote/recordings/` — saved `.m4a` (AAC 64/128/256 kbps) or `.wav` (lossless PCM) files
  - `~/.local/share/voicenote/trash/` — deleted recordings kept for 30 days before automatic purge
  - `~/.local/share/voicenote/index.json` — titles, categories, waveform peaks, bookmarks, and transcripts
  - `~/.local/share/voicenote/settings.json` — audio quality, stereo, input devices, and continuous playback

- **Interview mode (two sources)**: open Settings (`,`), choose your **Primary input** (e.g. your mic) and **Secondary input** (e.g. a monitor source such as `*.monitor` or a second mic), switch the top toggle to **Interview**, and record. Both tracks are captured separately via `ffmpeg` and rendered as top/bottom waveforms.

## Keyboard shortcuts

All single-key shortcuts are automatically disabled while typing in the search field, transcript editor, or any dialog. Press `?` inside the app to view this overlay at any time.

| Key | Action |
| --- | --- |
| `Space` | Record / Pause / Resume / Play |
| `S` / `Enter` | Stop and save recording |
| `B` | Add bookmark (while recording or playing) |
| `N` | New recording |
| `Left` / `Right` | Seek back or forward 5 seconds |
| `[` / `]` | Decrease or increase playback speed |
| `M` | Toggle skip muted |
| `R` | Set A, set B, or clear A–B repeat |
| `E` | Enter or exit Edit / trim mode |
| `T` | Transcribe with Superwhisper |
| `F2` | Rename selected recording |
| `C` | Change category |
| `Delete` | Move selected recording to trash |
| `P` / `Shift+N` | Previous / next recording |
| `Up` / `Down` | Move selection in the list |
| `L` | Show or hide the list sidebar / drawer |
| `/` / `Ctrl+F` | Open list and focus search |
| `,` / `Ctrl+,` | Open settings |
| `?` | Show or hide shortcuts overlay |
| `Escape` | Close dialog, search, overlay drawer, edit mode, or prompt to discard |
| `Q` / `Ctrl+Q` | Quit (asks before discarding an unsaved recording) |

## Development

### Project layout

```text
CMakeLists.txt               C++17 / Qt 6 build, tests, and install rules
bin/build                    Builds into build/
bin/test                     Builds and runs ctest offscreen
.github/workflows/test.yml   Arch Linux CI workflow
src/main.cpp                 Entry point, CLI import parser, screenshot hook
src/backend.{h,cpp}          State, recording, editing, transcription, atomic persistence
src/theme.{h,cpp}            Live Omarchy palette & Hyprland rounding
src/translator.{h,cpp}       Live Omarchy language catalog loader
src/Main.qml                 Responsive two-pane / overlay-drawer UI & shortcuts
src/WaveformView.qml         Interactive Canvas waveform, ruler, bookmarks, trim handles
src/AudioEngine.qml          Lazily loaded Qt Multimedia player
src/i18n/en.json, da.json    Translation catalogs (CLDR plurals supported)
share/voicenote.desktop      Desktop entry (with Danish translation)
share/voicenote.svg          Application icon
tests/voicenote_tests.cpp    Qt Test suite (backend, i18n, theme, real QML window)
```

### Build, lint, test & preview

```bash
./bin/build
./bin/test -V
/usr/lib/qt6/bin/qmllint --unqualified disable src/*.qml
```

To inspect UI changes offscreen on Omarchy:

```bash
omarchy agent look app --size 960x680 -- ./build/voicenote
omarchy agent look app --size 645x718 --keys "L" -- ./build/voicenote
omarchy agent look app --theme catppuccin-latte --language da -- ./build/voicenote
```

### Adding a translation

Copy `src/i18n/en.json` to `src/i18n/<code>.json`, translate the values (keeping `%1` placeholders and `one`/`other` plural objects intact), register the file in `src/resources.qrc`, and add `Name[<code>]` / `Comment[<code>]` in `share/voicenote.desktop`. Run `./bin/test` — the catalog tests verify every key and placeholder matches `en.json`.

## License

Dual-licensed:

- **Source code** (`src/`, `tests/`, `bin/`, `CMakeLists.txt`, `.github/`): **GNU Affero General Public License v3.0 or later** (`AGPL-3.0-or-later`). See [`LICENSE`](LICENSE).
- **Documentation, prose & media** (`README.md`, screenshots, icon): **Creative Commons Attribution-ShareAlike 4.0 International** (`CC-BY-SA-4.0`). See [`LICENSE-DOCS`](LICENSE-DOCS).
- **Starter template files** from the Omarchy app scaffold (`src/theme.{h,cpp}`, `src/translator.{h,cpp}`, `bin/build`, `bin/test`, and initial `CMakeLists.txt` / workflow): Copyright © David Heinemeier Hansson, under the MIT License. See [`LICENSE-THIRD-PARTY`](LICENSE-THIRD-PARTY).

## Disclaimer

VoiceNote is an independent open-source project inspired by Samsung Voice Recorder. It is not affiliated with, endorsed by, or sponsored by Samsung Electronics.
