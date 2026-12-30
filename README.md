# Torqwave

[![Latest release](https://img.shields.io/github/v/release/cantkow/torqwave?label=release)](https://github.com/cantkow/torqwave/releases/latest)
[![Licence: AGPL-3.0](https://img.shields.io/github/license/cantkow/torqwave?label=licence)](LICENSE)
![Zero telemetry](https://img.shields.io/badge/telemetry-zero%20tracking-ff5c1f)
![Platforms](https://img.shields.io/badge/macOS%20%7C%20Windows%20%7C%20Linux%20%7C%20iPadOS-native%20C%2B%2B20-555)

**A modern, offline, open-source Adobe Audition replacement, catering to Audacity users too, that grows into a full multitrack DAW.**

Torqwave started as a modern-day, zero-subscription replacement for Adobe Audition (spectral repair, loudness mastering, batch processing, and multitrack-to-picture editing) while catering directly to the free-tools userbase of Audacity, with built-in **Audition-Style Keys** and **Audacity-Style Keys**. Twenty years of game-audio workflows pushed it further into a full multitrack DAW with an FL-style Pattern Editor, four built-in instruments, a UCS Sound Library, video-to-picture tools, 3D spatial mixing, and native **64-bit VST2 / VST3 / Audio Unit / CLAP 1.2 / LV2** plug-in hosting, while keeping the single-file front door fast and uncluttered. It runs 100% offline with **zero telemetry, zero tracking, no companion store, no account, and no subscription**.

**[Download Latest Release](https://github.com/cantkow/torqwave/releases/latest)** · **[Torqwave vs. Audition & Audacity](https://torqwave.c21r.com/vs-audacity/)** · **[Website & Audio Demos](https://torqwave.c21r.com/)** · **[User Guide](docs/guide/README.md)** · **[Compare vs 15 Editors/DAWs](docs/compare/README.md)**

> **Torqwave 0.29.0 (Audacity-Style Keys, Interactive Color Palette Configurator, iPhone Duo Dual-Screen Mode & CWE-190 Security Hardening).**
> Our clean-room, zero-JUCE **TorqCore** C++20 engine (**57,736 LOC**) has survived **32.87B+ ASan+UBSan parser fuzz runs** across 10 targets (`12/12` remediated, `169/169` artifacts replayed cleanly, `0` open crashes), **3,400+ automated cross-platform checks**, automated static variant hunting (`0` findings across 548 C/C++ files, `10/10` ASan+UBSan security invariant contracts), 100% WaveSynth bit-identity verification, and real-world plug-in audits. We continue daily studio dogfooding and polish toward a **1.0.0** release. Please [open an issue](https://github.com/cantkow/torqwave/issues) whenever you hit a snag.

![Torqwave 0.29.0 Editor: waveform over spectrogram, loaded Effects Rack, and live meters](docs/screenshots/editor.png)

---

## What's new in 0.29.0

- **Audacity-Style Keys & 3-Way Comparison (`docs/vs-audacity/`):** Added a built-in **Audacity-Style Keys** shortcut preset under *Window > Keyboard Shortcuts... > Key Sets...* (21 verified bindings from Audacity's manual, audited by `Scripts/check_commands.py` alongside **Audition-Style Keys**), and published a first-party-cited [Torqwave vs. Audition & Audacity](https://torqwave.c21r.com/vs-audacity/) comparison page.
- **Interactive Color Palette Configurator (`Settings > Look`):** Added `PaletteEditor` with 12 curated WCAG-verified studio palettes, offline `.tqtheme` JSON save/import/export (with path-traversal and symlink guards), 10 base themes, 9 WCAG-verified accents, 7 waveform modes (`Match Accent`), Simple 5-role + collapsible Advanced 28-token customization, embedded HSV + hex picker (desktop & iPadOS touch), live mini console preview, `Theme::audit()` WCAG contrast readout, **Auto-Fix Contrast**, and per-workspace palette persistence.
- **iPhone Duo Dual-Screen Mode & Universal Mobile Build (`TorqFrameworkIos.mm`, `MainComponent.cpp`, `Scripts/build-ios.sh`):** Expanded the native iPadOS 17+ source build to support **iPhone Duo** in unfolded dual-screen mode (`UIDeviceFamily = [1, 2]` by default; pass `--ipad-only` for iPad-only), with scene-bound iOS 27 `CADisplayLink`, live fold/unfold geometry, safe-area, and `@2x`/`@3x` scale sync, all-orientation unfolded support, and dual-screen adaptive dock layouts.
- **6 CWE-190 Wraparound & OOM Hardening Fixes (`#179`):** Fixed 32-bit length/offset wraparound and OOM prefix variants across `PluginImportHelper`, `TorqCore/Midi`, `FlacCodec`, `WireFormat`, and `Vst2Host`, expanding `Fuzz/SecurityInvariantTests.cpp` to `10/10` ASan+UBSan contracts and `Scripts/variant_hunt.py` to `548` C/C++ files (`0` findings).
- **Included from 0.28.0-0.28.3:** Verification-by-Design importer containment & ZIP-bomb underflow fixes (`#178`), `Torqwave Synth` **USER PRESETS** & **AUDITION** utility row (`#176`), double-precision live MIDI timestamp anchoring and routing fixes (`#177`), automated `torqwave.c21r.com` Cloudflare mirror sync, cross-platform OS-reported output latency & manual `-500..+500 ms` offset (`#175`), native **iPadOS 17+ port** (iPad-only, build from source via `Scripts/build-ios.sh`, unsigned by default, Metal/UIKit, AUv3 hosting, multi-touch, AirDrop export, sleep/wake recovery `#174`), and **Direction A: Console Precision** UI. Remains 100% offline-first, AGPL-3.0, with **zero telemetry, zero tracking, no account, and no subscription**.

See [CHANGELOG.md](CHANGELOG.md) for the complete history, [docs/TORQCORE_VERIFICATION.md](docs/TORQCORE_VERIFICATION.md) for the TorqCore verification report and plug-in audit, [docs/verification/ADM-COMPLIANCE.md](docs/verification/ADM-COMPLIANCE.md) for the 83-requirement ADM spatial compliance matrix, [docs/DOGFOODING.md](docs/DOGFOODING.md) for the studio fix log, and [docs/FUZZING.md](docs/FUZZING.md) for the parser fuzzing ledger.

---

## What's inside

| Area | Highlights | Guide |
|---|---|---|
| **Audio Editor & Spectral Repair** | Waveform + spectrogram views; box, lasso, and brush spectral selection; Heal, Noise Reduction, Adaptive NR, Dialogue Isolation, Click/Hum/De-clip/De-reverb, Spectral Recovery, Rebalance, Batch Process. | [Editing](docs/guide/02-editing-audio.md) · [Repair](docs/guide/03-spectral-editing-and-repair.md) |
| **Mastering & Loudness** | EBU R128 loudness & true-peak metering, Match Loudness, one-step Meet Delivery Spec (R128 / ATSC A/85 / custom), linear-phase & M/S Parametric EQ (thermal heatmap + histogram), multiband dynamics, Maximizer, dither, Tonal Balance. | [Mastering](docs/guide/05-loudness-and-mastering.md) |
| **Multitrack DAW, Patterns & MIDI** | Audio, instrument, and Pattern Tracks; FL-style Channel Rack & Cross-Project Pattern Library; clean-room **DAWproject v1.0** import/export & FL Studio `.flp`/`.zip` import; `.mid` export; acyclic bus-to-bus sends, VCAs, folders, sidechain, full PDC, take comping, Piano Roll (ratchets, grooves, ghost notes), Grand-Staff Score + MusicXML 3.1, Audio-to-MIDI. | [Sessions](docs/guide/06-multitrack-sessions.md) · [Recording](docs/guide/08-recording.md) |
| **4 Built-in Instruments** | **Torqwave Synth** (9 wavetable oscs, 478 params, 3,685 patches, Decrypt audio-to-patch, experimental Massive X `.nksf` import), **Basic Drums** (64 pads, 8-bus out, Maschine/Battery 4/MPC import), **Torqwave Sampler** (SFZ/SF2/MPC, Signalsmith Warp), **StringSwarm** (296 presets, Poly/Legato/Mono portamento). | [Instruments](docs/guide/07-instruments-and-midi.md) |
| **36 Built-in FX + 5 Plug-in Formats** | Live Creative FX (Hilbert Frequency Shifter, Shimmer Delay, 24-band Vocoder, STFT Spectral Freeze, Tape Delay, 4x Distortion, Volume Shaper, Auto-Filter) + 4 Live MIDI FX + out-of-process **64-bit VST2, VST3, AU, CLAP 1.2, and LV2** hosting. | [Effects & Rack](docs/guide/04-effects-and-the-rack.md) |
| **Sound Library, Video & 3D Spatial** | Fast background-indexed **UCS Sound Library**, docked Video panel with cut detection & audio replacement, **5.1 / 7.1 / 7.1.2 / 7.1.4 / 9.1.6** surround & clean-room **3D object mixing (128 ADM ch)** with dual-profile **ADM BWF** export/import, and optional offline **Ask Torq** (off by default, bring your own local LLM). | [Video & Spatial](docs/guide/09-video-and-surround.md) · [Library](docs/guide/10-sound-library.md) · [Ask Torq](docs/guide/13-ask-torq.md) |

---

## Torqwave vs. Adobe Audition & Audacity (at a glance)

First-party-cited summary from [docs/compare/MATRIX.md](docs/compare/MATRIX.md) (Adobe Audition 27.0 and Audacity 4.0.2 docs audited 2026-11-23). See the full cited breakdown and honest gaps at **[Torqwave vs. Audition & Audacity](https://torqwave.c21r.com/vs-audacity/)**.

| Capability | Torqwave 0.29.0 | Adobe Audition 27.0 | Audacity 4.0.2 |
|---|---|---|---|
| **Price & licence** | Free, AGPL-3.0, 100% offline, zero telemetry | Proprietary subscription (US$22.99/mo Creative Cloud) | Free, GPL v3 (optional MuseHub plug-in store) |
| **Spectrogram selection & Heal** | Box, lasso, brush + built-in spectral Heal | Marquee, lasso, paintbrush + Spot Healing Brush | Rectangular box selection; no spectral heal |
| **Noise, hum, click, declip, dereverb** | All built in + Adaptive NR & Dialogue Isolation | All built in + Essential Sound Dialogue repair | Noise, click, declip, notch; no built-in dereverb |
| **Loudness & delivery check** | EBU R128 / ATSC A/85 + true-peak + pass/fail report | Match Loudness (LUFS + true-peak; report unconfirmed) | LUFS normalize; true-peak limiter & report not listed |
| **Folder batch processing** | Full unattended folder runner + report | Open-files batch save documented | Multi-export in 4.0.1; Macro Manager not yet in 4.0 |
| **Multitrack mixer & routing** | Buses, sends, VCAs, folders, sidechain, PDC, comping | Audio tracks, buses, sends, automation, punch takes | Track sliders/volume envelope; Mixer not yet in 4.0 |
| **Plug-ins (64-bit)** | VST2, VST3, AU/AUv3, CLAP 1.2, LV2 | VST3, AU, legacy VST (no CLAP or LV2) | VST3, AU, LV2, Nyquist (CLAP missing in 4.0) |
| **MIDI, synths & notation** | Piano Roll, Pattern Editor, Score, 4 instruments | None (MIDI control surfaces only) | Note/MIDI tracks not yet in 4.0; generators only |
| **Video sync & sound library** | Synced Video panel, cut detect, local UCS Library | Synced Video panel + Media Encoder / Premiere | Audio import from video only; no library browser |
| **Platforms & shortcut presets** | macOS, Windows, Linux, iPadOS + iPhone Duo (source); **Audition-Style** & **Audacity-Style** key sets | macOS 15+, Windows 11 (x64/ARM64); no Linux | macOS, Windows (x64/ARM64), Linux (x64/ARM64) |
| **Where others still lead** | Pre-1.0, unsigned desktop installers, English-only, no scripting API yet | 20+ yrs mileage, Premiere round-trip, CEP/`.jsx`, 10 UI languages | 25+ yrs mileage, ARM64 desktop builds, Nyquist, multilingual UI |

---

## Screenshots

| Multitrack & Sequence Library | FL-Style Pattern Editor (Channel Rack) |
|---|---|
| ![Multitrack session with Sequence Library, Track Inspector, and Mixer](docs/screenshots/multitrack.png) | ![Multi-channel Pattern Editor with step pads, inline Pan/Volume knobs, and melodic preview](docs/screenshots/guide-pattern-editor.png) |
| **Parametric EQ (Thermal Heatmap + Histogram)** | **Score / Notation (`Option-S`)** |
| ![Parametric EQ with dual-layer thermal heatmap, frosted FFT histogram, and octave mix-band header](docs/screenshots/guide-eq-dialog.png) | ![Grand-staff Score and Notation window with MusicXML export](docs/screenshots/guide-score.png) |
| **Torqwave Synth (9 Oscillators)** | **Light Theme (10 Themes Included)** |
| ![Torqwave Synth window](docs/screenshots/guide-synth.png) | ![Light theme editor view](docs/screenshots/theme-light.png) |
| **Native iPadOS 17+ (Multitrack & Mixer)** | **Native iPadOS 17+ (Home Launch Hub)** |
| <img src="docs/screenshots/ipad-multitrack.png" alt="Torqwave running natively on iPadOS 17+ showing Multitrack, Mixer, and Direction A Console Precision UI" width="380"> | <img src="docs/screenshots/ipad-home.png" alt="Torqwave running natively on iPadOS 17+ showing the full-bleed Home Launch Hub" width="380"> |

---

## Quick start

1. **Download** the package for your OS from [GitHub Releases](https://github.com/cantkow/torqwave/releases/latest):
   - **macOS 13+ (Universal Apple Silicon & Intel):** Open `Torqwave-<version>.dmg` and drag to `Applications`. Because the app is signed ad hoc (not notarized yet), open it once and click **Open Anyway** in *System Settings > Privacy & Security*.
   - **Windows 10+ (64-bit):** Run `Torqwave-<version>-windows-x64-setup.exe` or unzip the portable `.zip`. If SmartScreen warns, choose *More info > Run anyway*.
   - **Linux (x86_64):** Unpack `Torqwave-<version>-linux-x86_64.tar.gz` and run `./install.sh` (installs to `~/.local`, or `sudo ./install.sh --system`).
   - **iPadOS 17+ & iPhone Duo (dual-screen, build from source):** Public releases do not ship a signed `.ipa`. Build with Xcode via `bash Scripts/build-ios.sh --device --team <YOUR_TEAM_ID>` (universal `1,2` by default for iPadOS and iPhone Duo dual-screen, `--ipad-only` for iPad-only, or `--simulator --run-sim` to preview in Simulator; unsigned by default when `--team` is omitted). Supports AUv3 plug-ins, multi-touch pan/pinch-zoom, long-press right-click, live fold/unfold reflow, and Share / AirDrop export.
2. **Open, record, or drop audio** onto the window to edit immediately (or press `Cmd-4` / `Ctrl-4` for a multitrack session, or drop an FL Studio `.flp`/`.zip`). Coming from Audacity or Adobe Audition? Switch in one click under *Window > Keyboard Shortcuts... > Key Sets...* (**Audacity-Style Keys** or **Audition-Style Keys**).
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

**iPadOS 17+** (iPad-only, Xcode on macOS + CMake 3.22+, unsigned by default):
```bash
# Build & launch in the iPad Pro Simulator:
bash Scripts/build-ios.sh --simulator --run-sim

# Build for a physical iPad (omit --team for an unsigned build):
bash Scripts/build-ios.sh --device --team <YOUR_APPLE_TEAM_ID>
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

Torqwave **0.28.x** is in **studio dogfooding and hardening** toward **1.0.0**, so real-world bug reports and workflow notes are the top priority. Please [open an issue](https://github.com/cantkow/torqwave/issues) with your version (*Torqwave > About Torqwave*), what you did, and your log file (`~/Library/Logs/Torqwave/Torqwave.log` on macOS).

## Contributors

Community contributions are always welcome. Thank you to everyone who has helped build Torqwave:

- **Cesare Ferrari ([@cesaref](https://github.com/cesaref))** - CLAP custom UI hosting, per-instance host extensions (`clap.gui`, `clap.params`, `clap.timer-support`, `clap.posix-fd-support`), and plug-in UI parameter gesture forwarding (PR #96, pre-migration).

## Licence & support

Torqwave (including **TorqCore**) is free software under the **GNU Affero General Public License v3.0** ([LICENSE](LICENSE)). Third-party bundled components: LAME 4.0 (LGPL-2+), Signalsmith Stretch/Linear (MIT), CLAP 1.2 headers (MIT), UCS v8.2.1 category list (public domain), and SQLite on Windows (public domain).

If Torqwave is useful in your work, a Bitcoin donation helps keep it going: `bc1qtxtm7jquj97c9lcsvcm47kfcfszya47f6vueu5`
