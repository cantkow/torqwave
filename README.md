# Torqwave

[![Latest release](https://img.shields.io/github/v/release/BobClawblaw/torqwave?label=release)](https://github.com/BobClawblaw/torqwave/releases/latest)
[![Licence: AGPL-3.0](https://img.shields.io/github/license/BobClawblaw/torqwave?label=licence)](LICENSE)
![Zero telemetry](https://img.shields.io/badge/telemetry-zero%20tracking-ff5c1f)
![Platforms](https://img.shields.io/badge/macOS%20%7C%20Windows%20%7C%20Linux-native%20C%2B%2B20-555)

**An audio editor and a multitrack DAW in one free, offline native app.**

Torqwave combines waveform/spectral editing, repair, and mastering with a full multitrack DAW, four built-in instruments, a UCS Sound Library, video-to-picture tools, and VST3 / Audio Unit / CLAP 1.2 / LV2 hosting. It runs 100% offline with **zero telemetry, zero tracking, no account, and no subscription**.

**[Download Latest Release](https://github.com/BobClawblaw/torqwave/releases/latest)** · **[Website & Audio Demos](https://bobclawblaw.github.io/torqwave/)** · **[User Guide](docs/guide/README.md)** · **[Compare vs 15 Editors/DAWs](docs/compare/README.md)**

> **Heads up: expect Torqwave 0.25.x to be VERY, VERY RAW.**
> Release **0.25.2** builds on **TorqCore**, our clean-room, zero-JUCE C++20 runtime (all 13 JUCE modules removed), adding **100% clean-room 3D spatial mixing (7.1.2 bed + up to 118 dynamic objects)** and **pro ADM BWF (`ITU-R BS.2076` / `BS.2088`) export & import** alongside **10.05B+ cumulative ASan+UBSan parser fuzzing executions** (`0` open crashes). Even with 3,145+ automated tests, 100% WaveSynth bit-identity, and a 1,050-plug-in audit, expect rough edges and bugs in daily use. **We will fix issues in TorqCore as we come across them.** Please [open an issue](https://github.com/BobClawblaw/torqwave/issues) whenever you hit something broken (`v0.24.3` remains on Releases if you want the last JUCE-based build while 0.25.x settles in).

![Torqwave 0.25.2 Editor: waveform over spectrogram, loaded Effects Rack, and live meters](docs/screenshots/editor.png)

---

## What's new in 0.25.2

- **Clean-room 3D object-based spatial mixing (7.1.2 bed + up to 118 dynamic objects):** Added **7.1.2** (10 ch), **7.1.4** (12 ch), and **9.1.6** (16 ch) layouts, real-time 3D Delaunay VBAP + analytical clean-room binaural headphone renderer (Woodworth ITD, Brown-Duda head shadowing, Blauert elevation cues, `Off/Near/Mid/Far` rooms), ITU-R BS.1770-4 multichannel loudness weighting, and the dockable interactive **Spatial Monitor** (`Window > Spatial Monitor`) with draggable 3D room wireframe, elevated `SurroundPad`, and synced Track/Mixer pan controls.
- **Pro streaming ADM BWF (`ITU-R BS.2076` / `BS.2088`) export & import:** `File > Export ADM BWF (.wav)...` streams constant-RAM 24-bit `RIFF` / `RF64` / `BW64` masters (auto-promoting via `ds64` past 4 GiB) with canonical 16-byte `fmt `, 602-byte `bext`, strict `axml` (`Dolby Atmos Master ADM Profile` + `loudnessMetadata`), and exact 40-byte-record `chna` chunks so pro studios can open and build directly on Torqwave exports in Dolby Atmos Renderer, Pro Tools, Logic Pro, Nuendo, or DaVinci Resolve (`File > Import ADM BWF (.wav)...` imports both Cartesian and Polar masters). *Honesty note: Torqwave uses a clean-room analytical binaural monitor with zero Dolby SDKs and does not encode proprietary AC-4/E-AC-3 JOC; third-party DAW import has not yet been hand-tested.*
- **10.05B+ ASan+UBSan parser fuzzing executions & 7th target (`fuzz_adm_bwf`):** Continuous coverage-guided fuzzing passed **10.05B+ cumulative executions** with **0 open crashes** (8/8 prior bugs `FUZZ-001`..`FUZZ-008` fixed), now extended with `fuzz_adm_bwf` covering the new ADM BWF validator, `chna` parser, and timecode parser.
- **Zero-JUCE TorqCore foundation (0.25.x) & Zero Telemetry:** 51,454 LOC of clean-room C++20 replacing all 13 JUCE modules (`0` JUCE includes or symbols), **100% WaveSynth bit-identity** across the 3,627 fixture patches, **1,050-plug-in audit** (954 working, 0 VST3/CLAP crashes in the library sweep), looping MIDI & VST3/AU playhead sync fixes (`0.25.1`), and **Zero Telemetry & Zero Tracking** (100% offline-first, AGPL-3.0, no account, no subscription).

See [CHANGELOG.md](CHANGELOG.md) for the full history, [docs/TORQCORE_VERIFICATION.md](docs/TORQCORE_VERIFICATION.md) for the complete verification report and searchable plug-in audit, [docs/DOGFOODING.md](docs/DOGFOODING.md) for the studio fix log, and [docs/FUZZING.md](docs/FUZZING.md) for the live parser fuzzing ledger.

---

## What's inside

| Area | Highlights | Guide |
|---|---|---|
| **Audio Editor & Spectral Repair** | Waveform + spectrogram views; box, lasso, and brush spectral selection; Heal, Noise Reduction, Adaptive NR, Dialogue Isolation, Click/Hum/De-clip/De-reverb, Spectral Recovery, Rebalance, Batch Process. | [Editing](docs/guide/02-editing-audio.md) · [Repair](docs/guide/03-spectral-editing-and-repair.md) |
| **Mastering & Loudness** | EBU R128 loudness & true-peak metering, Match Loudness, one-step Meet Delivery Spec (R128 / ATSC A/85 / custom), linear-phase & M/S EQ, multiband dynamics, Maximizer, dither, Tonal Balance. | [Mastering](docs/guide/05-loudness-and-mastering.md) |
| **Multitrack DAW & MIDI** | Audio & instrument tracks, buses, sends, VCA faders, folders, sidechain, full PDC, take comping, tempo-following audio, Piano Roll (ratchets, grooves, ghost notes), Grand-Staff Score + MusicXML 3.1, Audio-to-MIDI. | [Sessions](docs/guide/06-multitrack-sessions.md) · [Recording](docs/guide/08-recording.md) |
| **4 Built-in Instruments** | **Torqwave Synth** (9 wavetable oscs, 478 params, 3,685 patches, Decrypt audio-to-patch, experimental Massive X `.nksf` import), **Basic Drums** (64 pads, 8-bus out, Maschine/Battery 4/MPC import), **Torqwave Sampler** (SFZ/SF2/MPC, Signalsmith Warp), **StringSwarm** (296 presets). | [Instruments](docs/guide/07-instruments-and-midi.md) |
| **36 Built-in FX + Plug-ins** | Live Creative FX (Hilbert Frequency Shifter, Shimmer Delay, 24-band Vocoder, STFT Spectral Freeze, Tape Delay, 4x Distortion, Volume Shaper, Auto-Filter) + 4 Live MIDI FX + out-of-process **VST3, AU, CLAP 1.2, and LV2** hosting. | [Effects & Rack](docs/guide/04-effects-and-the-rack.md) |
| **Sound Library, Video & 3D Spatial** | Fast background-indexed **UCS Sound Library**, docked Video panel with cut detection & audio replacement, **5.1 / 7.1 / 7.1.2 / 7.1.4 / 9.1.6** surround & clean-room **3D object mixing (128 ADM ch)** with pro **ADM BWF** export/import, and optional offline **Ask Torq** (off by default, bring your own local LLM). | [Video & Spatial](docs/guide/09-video-and-surround.md) · [Library](docs/guide/10-sound-library.md) · [Ask Torq](docs/guide/13-ask-torq.md) |

---

## Screenshots

| Multitrack & Sequence Library | Score / Notation (`Option-S`) |
|---|---|
| ![Multitrack session with Sequence Library, Track Inspector, and Mixer](docs/screenshots/multitrack.png) | ![Grand-staff Score and Notation window with MusicXML export](docs/screenshots/guide-score.png) |
| **Torqwave Synth (9 Oscillators)** | **Light Theme (10 Themes Included)** |
| ![Torqwave Synth window](docs/screenshots/guide-synth.png) | ![Light theme editor view](docs/screenshots/theme-light.png) |

---

## Quick start

1. **Download** the package for your OS from [GitHub Releases](https://github.com/BobClawblaw/torqwave/releases/latest):
   - **macOS 13+ (Universal Apple Silicon & Intel):** Open `Torqwave-<version>.dmg` and drag to `Applications`. Because the app is signed ad hoc (not notarized yet), open it once and click **Open Anyway** in *System Settings > Privacy & Security*.
   - **Windows 10+ (64-bit):** Run `Torqwave-<version>-windows-x64-setup.exe` or unzip the portable `.zip`. If SmartScreen warns, choose *More info > Run anyway*.
   - **Linux (x86_64):** Unpack `Torqwave-<version>-linux-x86_64.tar.gz` and run `./install.sh` (installs to `~/.local`, or `sudo ./install.sh --system`).
2. **Open or drop audio** onto the window to edit, or click **Multitrack** (`Cmd-4` / `Ctrl-4`) to start a session.
3. **Scan your plug-ins** via *Window > Plug-ins... > Scan for Plug-ins* (runs safely out of process in the background).
4. **Open the built-in User Guide** any time with `F1` (*Help > User Guide*), or browse [docs/guide/](docs/guide/README.md) and [docs/SHORTCUTS.md](docs/SHORTCUTS.md).

<details>
<summary><strong>Supported file formats &amp; optional ffmpeg notes</strong></summary>

| Format | Open | Write |
|---|---|---|
| WAV / RF64 / BWF | Yes (markers & regions) | 8/16/24-bit (dithered) or 32-bit float |
| AIFF / FLAC | Yes (markers & tags) | 8/16/24-bit AIFF; 16/24-bit FLAC |
| MP3 | Yes (gapless) | CBR 96-320 kbps or V0/V2/V4 (LAME) |
| AAC / M4A | Yes | 96-320 kbps (system encoder or ffmpeg) |
| Ogg Vorbis / Opus | Yes | Opus via ffmpeg |
| ALAC, WavPack, AC-3, WMA, DTS, Video audio | Via ffmpeg | Selected formats via ffmpeg |

Video playback (MKV/WebM previews, Linux video, and saving mixes back into video) and extended audio codecs use [ffmpeg](https://ffmpeg.org) if installed (`brew install ffmpeg`, `winget install Gyan.FFmpeg`, or `sudo apt install ffmpeg`). Torqwave does not bundle ffmpeg.

</details>

<details>
<summary><strong>Platform notes (Windows, Linux, plug-in paths &amp; SpectraBlade migration)</strong></summary>

- **Plug-in paths:**
  - **AU (macOS):** `/Library/Audio/Plug-Ins/Components`, `~/Library/Audio/Plug-Ins/Components`, AUv3 extensions.
  - **VST3:** Standard system/user VST3 folders on macOS, Windows (`Program Files\Common Files\VST3`), and Linux (`~/.vst3`, `/usr/lib/vst3`, `/usr/local/lib/vst3`).
  - **CLAP 1.2:** Standard system/user CLAP folders on all three platforms.
  - **LV2 (macOS & Linux):** Standard LV2 folders + `LV2_PATH`.
  - **VST2:** Deliberately unsupported (Steinberg discontinued the VST2 SDK and its licence is incompatible with AGPL-3.0).
- **Windows:** Audio via WASAPI, DirectSound, and ASIO. Settings live in `%APPDATA%\Torqwave`. Note: Windows and Linux builds are verified automatically via headless CI, though the 0.25.x Win32/X11 desktop GUIs have not been hand-tested on physical hardware yet.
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
- **Run tests directly:** `./build/TorqwaveTests_artefacts/Release/TorqwaveTests` (see [docs/TESTING.md](docs/TESTING.md) for `--headless`, `--synth-identity`, `--gui-interaction`, `--video`, and `--plugin-sweep`).

</details>

---

## How Torqwave is made

Torqwave is **AI-generated code directed by the hands of a retired 20-year video game sound designer**. Two decades of game audio shape the workflows (UCS Sound Library, spectral repair, broadcast loudness, 5.1/7.1 surround, video-to-picture, and deep synthesis), while automated test suites, formal verification, and real-world plug-in audits keep claims grounded in measurements.

- **Historical LLM record:** **Claude Opus** and **Fable** started the project and built the early foundation; **Google Antigravity (Gemini)** took over engineering through the synthesis, FX, notation, clean-room importers, and the zero-JUCE **TorqCore** rewrite. Local **Qwen3.8-27B** was used only on local hardware to evaluate optional Ask Torq (never bundled).
- **Clean-room rules:** Written strictly from public documentation and functional specs. Never decompile, disassemble, or copy another product's code, assets, presets, or UI.

## Reporting bugs

Because 0.25.x is our first zero-JUCE TorqCore series, bug reports are especially helpful right now. Please [open an issue](https://github.com/BobClawblaw/torqwave/issues) with your version (*Torqwave > About Torqwave*), what you did, and your log file (`~/Library/Logs/Torqwave/Torqwave.log` on macOS).

## Contributors

Community contributions are always welcome. Thank you to everyone who has helped build Torqwave:

- **Cesare Ferrari ([@cesaref](https://github.com/cesaref))** - CLAP custom UI hosting, per-instance host extensions (`clap.gui`, `clap.params`, `clap.timer-support`, `clap.posix-fd-support`), and plug-in UI parameter gesture forwarding ([#96](https://github.com/BobClawblaw/torqwave/pull/96)).

## Licence & support

Torqwave (including **TorqCore**) is free software under the **GNU Affero General Public License v3.0** ([LICENSE](LICENSE)). Third-party bundled components: LAME 4.0 (LGPL-2+), Signalsmith Stretch/Linear (MIT), CLAP 1.2 headers (MIT), UCS v8.2.1 category list (public domain), and SQLite on Windows (public domain).

If Torqwave is useful in your work, a Bitcoin donation helps keep it going: `bc1qtxtm7jquj97c9lcsvcm47kfcfszya47f6vueu5`
