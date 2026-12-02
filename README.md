# Torqwave

[![Latest release](https://img.shields.io/github/v/release/BobClawblaw/torqwave?label=release)](https://github.com/BobClawblaw/torqwave/releases/latest)
[![Licence: AGPL-3.0](https://img.shields.io/github/license/BobClawblaw/torqwave?label=licence)](LICENSE)
![Zero telemetry](https://img.shields.io/badge/telemetry-zero%20tracking-ff5c1f)
![Platforms](https://img.shields.io/badge/macOS%20%7C%20Windows%20%7C%20Linux-native%20C%2B%2B20-555)

**An audio editor and a multitrack DAW in one free, offline native app.**

Torqwave combines waveform and spectral editing, audio repair, and mastering with a full multitrack DAW, an FL-style Pattern Editor, four built-in instruments, a UCS Sound Library, video-to-picture tools, 3D spatial mixing, and native **64-bit VST2 / VST3 / Audio Unit / CLAP 1.2 / LV2** plug-in hosting. It runs 100% offline with **zero telemetry, zero tracking, no account, and no subscription**.

**[Download Latest Release](https://github.com/BobClawblaw/torqwave/releases/latest)** · **[Website & Audio Demos](https://bobclawblaw.github.io/torqwave/)** · **[User Guide](docs/guide/README.md)** · **[Compare vs 15 Editors/DAWs](docs/compare/README.md)**

> **Torqwave 0.26.0 enters Feature Lock on the road to 1.0.0.**
> Our clean-room, zero-JUCE **TorqCore** C++20 engine has now survived **13.79B+ ASan+UBSan parser fuzz runs** (`0` open crashes), **3,200+ automated cross-platform checks**, 100% WaveSynth bit-identity verification, and real-world plug-in audits. With FL-style multi-channel patterns, clean-room FL Studio `.flp`/`.zip` project import, 64-bit VST2 hosting, and Standard MIDI File export now landed, **new feature work is locked** so we can focus entirely on dogfooding, polish, and bug fixes toward **1.0.0**. Please [open an issue](https://github.com/BobClawblaw/torqwave/issues) whenever you hit a snag.

![Torqwave 0.26.0 Editor: waveform over spectrogram, loaded Effects Rack, and live meters](docs/screenshots/editor.png)

---

## What's new in 0.26.0

- **FL-Style Multi-Channel Pattern Editor, Pattern Picker & Pattern Tracks:**
  - Build multi-channel patterns up to **256 bars** directly inside `.tqsession` files with beat-grouped 8/12/16/32 step pads, swing, inline Channel Rack **Pan (`P`)** and **Volume (`V`)** rotary mini-knobs, per-step **Velocity / Pitch / Pan** Graph drawer, inline Piano Roll with sibling-channel ghost notes, `<`/`>` pattern stepping, and `F4` Next Empty Pattern.
  - Switch the main transport between **PAT** and **SONG** with click-free loop wraps, record directly into patterns, drag patterns onto dedicated **Pattern Tracks** with a live grid-snapped drop preview, paint clips with **Pattern Brush**, **Merge Pattern Clips**, **Quick Render Pattern as Audio Clip**, or **Make Unique / Split by Channel / Unlink** any linked PAT clip.
  - Bridges two-way with the **Sequence Library** and **Idea Board**.
- **Clean-Room FL Studio `.flp` & `.zip` Project Import:**
  - Open or drag-and-drop FL Studio `.flp` projects and `.zip` loop packages directly into Torqwave, with clean-room **Ogg-in-WAV** decoding, multi-arrangement selection, automatic sample resolution, and an interactive **Missing-Sample Relinker**.
  - Translates patterns, Playlist placements, Automation Clips, Pattern Edit Events, monophonic slide pitch-bends, **acyclic bus-to-bus parallel sends** with full latency compensation, **Fruity Wrapper** third-party plug-ins (matching installed **VST3, CLAP, AU, and 64-bit VST2** plug-ins with raw chunk state transfer), FL stock FX (EQ 2, Reeverb 2, Delay 3, Limiter, Compressor, Chorus, Flanger, Phaser, Distortion, Filter, Stereo tools), and FL generators (`3xOsc`, `FPC`, `Slicex`, `Layer`). Hardened by our 8th coverage-guided ASan+UBSan fuzzer (`fuzz_flp_import`). *Honesty note: proprietary FL native synths (Sytrus, Harmor, FLEX, Patcher, etc.) cannot be reproduced natively and are clearly listed in the import report.*
- **Clean-Room 64-Bit VST2 Hosting (macOS, Windows, Linux):**
  - 100% clean-room AGPL-3.0 64-bit VST 2.4 host (`Vst2Abi.h` / `Vst2Host.cpp`, zero Steinberg SDK headers) supporting `.vst`/`.dylib` (macOS), `.dll` (Windows), and `.so` (Linux), single and shell plug-ins, stereo sidechain bus, sample-accurate MIDI in/out, playhead sync, `.fxp`/`.fxb`/raw chunk state persistence, and native Cocoa/Win32/X11 embedded UIs. Lifts Torqwave to **49 of 53 rows** in our 15-product comparison matrix. *(32-bit plug-ins remain out of scope.)*
- **Standard MIDI File (`.mid`) Export:**
  - Export complete multitrack sessions (**Multitrack > Render and Export > Export MIDI File...**, preserving tempo map, markers, note clips, and placed PAT clips) or individual multi-channel patterns from the Pattern Editor and Pattern Picker.
- **Thermal Heatmap + Frosted Histogram EQ & StringSwarm Portamento:**
  - Upgraded **Parametric EQ** and **Frequency Analysis** with a dual-layer thermal heatmap + frosted FFT histogram and musical `C1-C9` octave / `SUB-PRESENCE` mix-band header.
  - Added **Poly / Legato / Mono** portamento across both Strings and Swarm modes in **StringSwarm**, with MIDI CC 5 (Portamento Time) and CC 65 (Portamento On/Off).
- **Feature Lock Toward 1.0.0 & Zero Telemetry:**
  - Feature set locked for dogfooding and stabilization toward `1.0.0`. Remains 100% offline-first, free, open source (AGPL-3.0), with zero telemetry, zero tracking, no account, and no subscription.

See [CHANGELOG.md](CHANGELOG.md) for the complete history, [docs/TORQCORE_VERIFICATION.md](docs/TORQCORE_VERIFICATION.md) for the TorqCore verification report and plug-in audit, [docs/verification/ADM-COMPLIANCE.md](docs/verification/ADM-COMPLIANCE.md) for the 83-requirement ADM spatial compliance matrix, [docs/DOGFOODING.md](docs/DOGFOODING.md) for the studio fix log, and [docs/FUZZING.md](docs/FUZZING.md) for the parser fuzzing ledger.

---

## What's inside

| Area | Highlights | Guide |
|---|---|---|
| **Audio Editor & Spectral Repair** | Waveform + spectrogram views; box, lasso, and brush spectral selection; Heal, Noise Reduction, Adaptive NR, Dialogue Isolation, Click/Hum/De-clip/De-reverb, Spectral Recovery, Rebalance, Batch Process. | [Editing](docs/guide/02-editing-audio.md) · [Repair](docs/guide/03-spectral-editing-and-repair.md) |
| **Mastering & Loudness** | EBU R128 loudness & true-peak metering, Match Loudness, one-step Meet Delivery Spec (R128 / ATSC A/85 / custom), linear-phase & M/S Parametric EQ (thermal heatmap + histogram), multiband dynamics, Maximizer, dither, Tonal Balance. | [Mastering](docs/guide/05-loudness-and-mastering.md) |
| **Multitrack DAW, Patterns & MIDI** | Audio, instrument, and Pattern Tracks; FL-style Channel Rack & Pattern Picker; FL Studio `.flp`/`.zip` import; `.mid` export; acyclic bus-to-bus sends, VCAs, folders, sidechain, full PDC, take comping, Piano Roll (ratchets, grooves, ghost notes), Grand-Staff Score + MusicXML 3.1, Audio-to-MIDI. | [Sessions](docs/guide/06-multitrack-sessions.md) · [Recording](docs/guide/08-recording.md) |
| **4 Built-in Instruments** | **Torqwave Synth** (9 wavetable oscs, 478 params, 3,685 patches, Decrypt audio-to-patch, experimental Massive X `.nksf` import), **Basic Drums** (64 pads, 8-bus out, Maschine/Battery 4/MPC import), **Torqwave Sampler** (SFZ/SF2/MPC, Signalsmith Warp), **StringSwarm** (296 presets, Poly/Legato/Mono portamento). | [Instruments](docs/guide/07-instruments-and-midi.md) |
| **36 Built-in FX + 5 Plug-in Formats** | Live Creative FX (Hilbert Frequency Shifter, Shimmer Delay, 24-band Vocoder, STFT Spectral Freeze, Tape Delay, 4x Distortion, Volume Shaper, Auto-Filter) + 4 Live MIDI FX + out-of-process **64-bit VST2, VST3, AU, CLAP 1.2, and LV2** hosting. | [Effects & Rack](docs/guide/04-effects-and-the-rack.md) |
| **Sound Library, Video & 3D Spatial** | Fast background-indexed **UCS Sound Library**, docked Video panel with cut detection & audio replacement, **5.1 / 7.1 / 7.1.2 / 7.1.4 / 9.1.6** surround & clean-room **3D object mixing (128 ADM ch)** with dual-profile **ADM BWF** export/import, and optional offline **Ask Torq** (off by default, bring your own local LLM). | [Video & Spatial](docs/guide/09-video-and-surround.md) · [Library](docs/guide/10-sound-library.md) · [Ask Torq](docs/guide/13-ask-torq.md) |

---

## Screenshots

| Multitrack & Sequence Library | FL-Style Pattern Editor (Channel Rack) |
|---|---|
| ![Multitrack session with Sequence Library, Track Inspector, and Mixer](docs/screenshots/multitrack.png) | ![Multi-channel Pattern Editor with step pads, inline Pan/Volume knobs, and melodic preview](docs/screenshots/guide-pattern-editor.png) |
| **Parametric EQ (Thermal Heatmap + Histogram)** | **Score / Notation (`Option-S`)** |
| ![Parametric EQ with dual-layer thermal heatmap, frosted FFT histogram, and octave mix-band header](docs/screenshots/guide-eq-dialog.png) | ![Grand-staff Score and Notation window with MusicXML export](docs/screenshots/guide-score.png) |
| **Torqwave Synth (9 Oscillators)** | **Light Theme (10 Themes Included)** |
| ![Torqwave Synth window](docs/screenshots/guide-synth.png) | ![Light theme editor view](docs/screenshots/theme-light.png) |

---

## Quick start

1. **Download** the package for your OS from [GitHub Releases](https://github.com/BobClawblaw/torqwave/releases/latest):
   - **macOS 13+ (Universal Apple Silicon & Intel):** Open `Torqwave-<version>.dmg` and drag to `Applications`. Because the app is signed ad hoc (not notarized yet), open it once and click **Open Anyway** in *System Settings > Privacy & Security*.
   - **Windows 10+ (64-bit):** Run `Torqwave-<version>-windows-x64-setup.exe` or unzip the portable `.zip`. If SmartScreen warns, choose *More info > Run anyway*.
   - **Linux (x86_64):** Unpack `Torqwave-<version>-linux-x86_64.tar.gz` and run `./install.sh` (installs to `~/.local`, or `sudo ./install.sh --system`).
2. **Open or drop audio (or an FL Studio `.flp`/`.zip`)** onto the window to edit, or click **Multitrack** (`Cmd-4` / `Ctrl-4`) to start a session.
3. **Scan your plug-ins** via *Window > Plug-ins... > Scan for Plug-ins* (runs safely out of process in the background).
4. **Open the built-in User Guide** any time with `F1` (*Help > User Guide*), or browse [docs/guide/](docs/guide/README.md) and [docs/SHORTCUTS.md](docs/SHORTCUTS.md).

<details>
<summary><strong>Supported file formats &amp; optional ffmpeg notes</strong></summary>

| Format | Open / Import | Write / Export |
|---|---|---|
| WAV / RF64 / BW64 / ADM BWF | Yes (markers, regions, Ogg-in-WAV, ADM) | 8/16/24-bit (dithered), 32-bit float, 24-bit ADM BWF |
| AIFF / FLAC | Yes (markers & tags) | 8/16/24-bit AIFF; 16/24-bit FLAC |
| MP3 | Yes (gapless) | CBR 96-320 kbps or V0/V2/V4 (LAME) |
| AAC / M4A | Yes | 96-320 kbps (system encoder or ffmpeg) |
| Ogg Vorbis / Opus | Yes | Opus via ffmpeg |
| Standard MIDI (`.mid`) | Yes (tracks & Sequence Library) | Type 1 `.mid` (full session or pattern) |
| FL Studio (`.flp` / `.zip`) | Yes (clean-room import) | No |
| ALAC, WavPack, AC-3, WMA, DTS, Video audio | Via ffmpeg | Selected formats via ffmpeg |

Video playback (MKV/WebM previews, Linux video, and saving mixes back into video) and extended audio codecs use [ffmpeg](https://ffmpeg.org) if installed (`brew install ffmpeg`, `winget install Gyan.FFmpeg`, or `sudo apt install ffmpeg`). Torqwave does not bundle ffmpeg.

</details>

<details>
<summary><strong>Platform notes (Windows, Linux, plug-in paths &amp; SpectraBlade migration)</strong></summary>

- **Plug-in paths (all 64-bit; 32-bit plug-ins are out of scope):**
  - **AU (macOS):** `/Library/Audio/Plug-Ins/Components`, `~/Library/Audio/Plug-Ins/Components`, AUv3 extensions.
  - **VST3:** Standard system/user VST3 folders on macOS, Windows (`Program Files\Common Files\VST3`), and Linux (`~/.vst3`, `/usr/lib/vst3`, `/usr/local/lib/vst3`).
  - **VST2 (clean-room 64-bit):** `/Library/Audio/Plug-Ins/VST` & `~/Library/Audio/Plug-Ins/VST` (macOS); `Program Files\VstPlugins`, `Program Files\Steinberg\VstPlugins`, `Program Files\Common Files\VST2` (Windows); `~/.vst`, `/usr/lib/vst`, `/usr/local/lib/vst`, `VST_PATH` (Linux).
  - **CLAP 1.2:** Standard system/user CLAP folders on all three platforms.
  - **LV2 (macOS & Linux):** Standard LV2 folders + `LV2_PATH`.
- **Windows:** Audio via WASAPI, DirectSound, and ASIO. Settings live in `%APPDATA%\Torqwave`. Note: Windows and Linux builds are verified automatically via headless test suites across every release, though the Win32/X11 desktop GUIs have not been extensively hand-tested on physical hardware yet.
- **Linux:** Audio via ALSA; PipeWire and PulseAudio are reached through their ALSA plug-ins. There is no native JACK backend yet (the "JACK" device type lists the same ALSA devices). Settings live in `~/.config/Torqwave`.
- **Coming from SpectraBlade (pre-0.16.0):** Torqwave automatically opens `.sbsession`, `.sbproject`, and `.sbrack` files and migrates old settings on first launch.

</details>

---

## Building from source

No JUCE download is needed: **TorqCore** lives directly in `TorqCore/`. CMake fetches only LAME 4.0 and Signalsmith Stretch/Linear (verified by SHA-256).

**macOS** (Xcode command-line tools + CMake 3.22+):
```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 12
open build/Torqwave_artefacts/Release/Torqwave.app
```

**Windows** (Visual Studio 2022+ / Build Tools x64 Native Tools Command Prompt):
```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
build\Torqwave_artefacts\Release\Torqwave.exe
```

**Linux** (GCC 13+ or Clang 16+, CMake 3.22+):
```bash
sudo apt install build-essential cmake ninja-build pkg-config libasound2-dev \
    libx11-dev libxext-dev libxrender-dev libxrandr-dev libxcursor-dev libsqlite3-dev
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
build/Torqwave_artefacts/Release/Torqwave
```

<details>
<summary><strong>Packaging &amp; running the test suite</strong></summary>

- **macOS universal `.dmg` + tests:** `Scripts/package.sh` (builds `arm64` + `x86_64`, signs ad hoc, tests both halves under Rosetta, writes `dist/Torqwave-<version>.dmg`).
- **Windows installer + zip:** `Scripts/package-windows.ps1` (requires Inno Setup 6 for the `.exe` installer; pass `-NoInstaller` for the zip alone).
- **Linux tarball:** `Scripts/package-linux.sh`.
- **Run tests directly:** `./build/TorqwaveTests_artefacts/Release/TorqwaveTests` (see [docs/TESTING.md](docs/TESTING.md) for `--headless`, `--synth-identity`, `--gui-interaction`, `--patterns`, `--vst2`, `--flp`, `--video`, and `--plugin-sweep`).

</details>

---

## How Torqwave is made

Torqwave is **AI-generated code directed by the hands of a retired 20-year video game sound designer**. Two decades of game audio shape the workflows (UCS Sound Library, spectral repair, broadcast loudness, 5.1/7.1/3D spatial mixing, video-to-picture, and deep synthesis), while automated test suites, formal verification, parser fuzzing, and real-world plug-in audits keep claims grounded in measurements.

- **Historical LLM record:** **Claude Opus** and **Fable** started the project and built the early foundation; **Google Antigravity (Gemini)** took over engineering through the synthesis, FX, notation, clean-room importers, FL-style patterns, 64-bit VST2 hosting, and the zero-JUCE **TorqCore** rewrite. Local **Qwen3.8-27B** was used only on local hardware to evaluate optional Ask Torq (never bundled).
- **Clean-room rules:** Written strictly from public documentation and functional specs. Never decompile, disassemble, or copy another product's code, assets, presets, or UI.

## Reporting bugs

Torqwave **0.26.x** is in **Feature Lock** as we dogfood and stabilize toward **1.0.0**, so real-world bug reports and workflow notes are the top priority. Please [open an issue](https://github.com/BobClawblaw/torqwave/issues) with your version (*Torqwave > About Torqwave*), what you did, and your log file (`~/Library/Logs/Torqwave/Torqwave.log` on macOS).

## Contributors

Community contributions are always welcome. Thank you to everyone who has helped build Torqwave:

- **Cesare Ferrari ([@cesaref](https://github.com/cesaref))** - CLAP custom UI hosting, per-instance host extensions (`clap.gui`, `clap.params`, `clap.timer-support`, `clap.posix-fd-support`), and plug-in UI parameter gesture forwarding ([#96](https://github.com/BobClawblaw/torqwave/pull/96)).

## Licence & support

Torqwave (including **TorqCore**) is free software under the **GNU Affero General Public License v3.0** ([LICENSE](LICENSE)). Third-party bundled components: LAME 4.0 (LGPL-2+), Signalsmith Stretch/Linear (MIT), CLAP 1.2 headers (MIT), UCS v8.2.1 category list (public domain), and SQLite on Windows (public domain).

If Torqwave is useful in your work, a Bitcoin donation helps keep it going: `bc1qtxtm7jquj97c9lcsvcm47kfcfszya47f6vueu5`
