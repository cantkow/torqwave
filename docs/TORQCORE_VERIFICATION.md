---
layout: default
title: "TorqCore 0.25.0 Preview: Clean-Room Engine Architecture & Formal Verification"
description: "Forthcoming 0.25.0 preview and formal verification report for TorqCore, Torqwave's 100% clean-room, zero-JUCE, zero-third-party C++20 core engine rewrite."
section: torqcore
wide: true
---

# TorqCore (0.25.0 Preview - Forthcoming Release): Clean-Room Architecture & Formal Verification

> **Preview Status:** Torqwave **0.25.0** is currently in final stabilization and will be released soon. This page previews the upcoming release and documents the verification measurements taken on the `feature/torqcore` build. The latest published download is **v0.24.3** on [GitHub Releases](https://github.com/BobClawblaw/torqwave/releases/latest).

Torqwave **0.25.0** replaces all 13 JUCE framework modules with **TorqCore**, Torqwave's own 100% clean-room, zero-third-party C++20 runtime (~47k LOC across 87 files). Every audio engine path, DSP effect, synthesizer, sampler, sequencer, spectral repair tool, file format reader/writer, plug-in host (VST3, Audio Unit, LV2, CLAP 1.2), and Retina desktop UI now runs directly on TorqCore while preserving **100% sample-for-sample WaveSynth bit-identity**, introducing **live selected-track Sequence Library auditioning**, and keeping **Zero Telemetry & Zero Tracking**.

---

## 1. Zero-JUCE Dependency Audit

Verified automatically by `python3 Scripts/audit_juce_deps.py` across the entire repository:

| Directory | Files | Lines of Code | Files with JUCE `#include` | `juce::` Tokens | Unique JUCE Symbols |
|---|---:|---:|---:|---:|---:|
| `Source/` | 432 | 202,279 | **0** | **0** | **0** |
| `Tests/` | 267 | 79,014 | **0** | **0** | **0** |
| `TorqCore/` | 87 | 47,197 | **0** | **0** | **0** |
| **Total** | **786** | **328,490** | **0** | **0** | **0** |

Command registry integrity verified by `python3 Scripts/check_commands.py`:
- **390** registered application commands, each described, performed, and mapped in menus.
- **119** default keyboard shortcuts with zero conflicts, 100% synced with [docs/SHORTCUTS.md](SHORTCUTS.md).

---

## 2. TorqCore Clean-Room Subsystem Architecture

TorqCore is written from first principles in standard C++20 with OS-native platform adapters and zero third-party libraries inside `TorqCore/`:

| Subsystem | Clean-Room Implementation | Platform Coverage |
|---|---|---|
| **Audio & MIDI HAL** | Real hardware latency reporting, device enumeration, full-duplex audio callbacks, and MIDI I/O | macOS CoreAudio + CoreMIDI; Windows WASAPI + WinMM MIDI; Linux ALSA + ALSA-Seq MIDI |
| **DSP Primitives** | Zero-allocation FFT (`vDSP_fft_zrip` on macOS, radix-2 Cooley-Tukey fallback), biquad filters, resampling, SIMD-friendly buffers | Universal (`arm64`, `x86_64`) |
| **Audio Codecs & Containers** | WAV / RF64 / BWF, AIFF, FLAC, Ogg Vorbis, Opus, MP3, CoreAudio/Media Foundation AAC/M4A, plus clean-room Deflate/Zip, XML, JSON, PNG, and JPEG | macOS, Windows, Linux |
| **Plug-in Hosting (4 Formats)** | **VST3** (COM ABI, `IMessage`, `IAttributeList`, `IPlugInterfaceSupport`, `IPluginFactory3`, `IPlugFrame::resizeView`, `IMidiMapping`, 8-byte aligned `VstEvent`, multi-bus audio + sidechain, process-wide module cache); **Audio Unit** (sync + async `AudioComponentInstantiate`, native multi-channel fallback, sidechain bus 1, native Cocoa/AUv3 view resizing); **LV2** (clean-room Turtle `.ttl` parser + audio/MIDI/state); **CLAP 1.2** (native C ABI) | VST3 & CLAP everywhere; AU on macOS; LV2 on macOS & Linux |
| **Design G1 Retina 2D Graphics** | Analytic anti-aliased path fill & continuous clockwise stroke ribbon, linear/radial gradients, true offscreen premultiplied Porter-Duff `beginTransparencyLayer`, clean-room TrueType `.ttf`/`.ttc` parser with Unicode symbol fallback chain (0 missing glyphs across all 25 UI symbols), line-height-matched typography, horizontal condensation in `drawFittedText`, multi-run word-wrapping `TextLayout`, and `Component::setTransform` / `setAlpha` | Unified software rasterizer presented natively via Cocoa (`CGImage`), Win32 DIB, and X11 `XImage` |
| **Desktop Windowing & Interaction** | Native macOS menu bar & popup menus, native file choosers (with file filter lists on macOS, Windows `OPENFILENAMEW`, and Linux `zenity`), Finder file drag-and-drop, cross-window `ListBox` / `TreeView` drag-and-drop, `TextEditor` undo/redo + Option/Alt word-jump selection, multi-monitor `Displays` centering, `TooltipWindow`, `CallOutBox`, `ThreadWithProgressWindow`, and `NSViewComponent` | Native Cocoa (macOS), Win32 (Windows), X11 (Linux) |
| **IPC & Out-of-Process Scanning** | Named pipes / Unix domain sockets, background plug-in scan worker running silently (`NSApplicationActivationPolicyProhibited` on macOS) so misbehaving third-party bundles cannot crash the DAW | macOS, Windows, Linux |

---

## 3. DSP Bit-Identity Verification (`WaveSynth`)

Run on an optimized universal Release build (`arch -arm64 TorqwaveTests --synth-identity`):

| Verification Target | Result | Precision |
|---|---|---|
| Factory + Complex patches | **3,627 / 3,627 PASSED** | 100% sample-for-sample bit-identical to `0.22.0` JUCE engine |
| Sequence Library presets | **1,024 / 1,024 PASSED** | 100% sample-for-sample bit-identical to `0.22.0` JUCE engine |
| Reference audio renders | **74 / 74 PASSED** | 100% sample-for-sample bit-identical to `0.22.0` JUCE engine |
| Saved multitrack sessions | **3 / 3 PASSED** | 100% sample-for-sample bit-identical to `0.22.0` JUCE engine |

---

## 4. Universal Binary & Zero-Telemetry Audit

Verified on the packaged macOS Universal Release bundle (`Torqwave.app`, version `0.25.0`, size ~99 MB):

- **Architectures (`lipo -archs`):** `x86_64 arm64`
- **Code signature (`codesign --verify --deep --strict`):** Valid ad-hoc universal signature.
- **Dynamic library links (`otool -L` on both `arm64` and `x86_64`):** Exclusively Apple OS system frameworks (`Security`, `Accelerate`, `Foundation`, `AudioToolbox`, `CoreAudio`, `CoreMIDI`, `CoreFoundation`, `AVFoundation`, `CoreMedia`, `QuartzCore`, `Cocoa`, `UniformTypeIdentifiers`, `AppKit`, `CoreGraphics`) and OS system libraries (`libsqlite3`, `libc++`, `libSystem`, `libobjc`). **Zero** JUCE frameworks, **zero** third-party `.dylib` files, **zero** embedded browsers.
- **Zero Telemetry & Zero Tracking audit:** Network APIs exist strictly inside `TorqCore/src/core/HttpMac.mm` (ephemeral `NSURLSession`), `HttpWin.cpp` (`WinHTTP`), and `HttpLinux.cpp` (lazy `dlopen` `libcurl`), invoked exclusively when the user explicitly activates the optional, off-by-default **Ask Torq** feature targeting a user-configured server. Zero analytics, zero crash beacons, zero licence phone-home, and zero background update checks.

---

## 5. Automated Test Suite Results (`arm64` & `x86_64` Rosetta)

| Suite | `arm64` (Apple Silicon) | `x86_64` (Rosetta) | Scope |
|---|---|---|---|
| `TorqCoreTests` | **205 / 205 PASSED** | **205 / 205 PASSED** | Core runtime, IO, XML/JSON, Deflate/Zip, PNG/JPEG, TrueType, codecs, FFT/biquad, IPC, LV2 Turtle, Design G1 graphics |
| `TorqwaveTests --gui-interaction` | **65 / 65 PASSED** | **65 / 65 PASSED** | On-screen keyboard, Piano Roll & Grand-Staff Score, Sound Library, all core widgets, multi-monitor dialogs, live menus, `FilesPanel -> MultitrackView` & cross-window `TreeView` DnD, 25 UI Unicode symbol fallback, `setTransform`/`setAlpha`, offscreen `beginTransparencyLayer` (`single=128, overlap=128`), `TextEditor` undo/redo/word-select, async AU, full-app visual audit (0 missing glyphs, 61/61 continuous curved stroke) |
| `TorqwaveTests --synth-identity` | **ALL PASSED** | N/A (DSP identical) | 3,627 patches, 1,024 presets, 74 renders, 3 sessions sample-for-sample identical |
| `TorqwaveTests --headless` | **2,866 / 2,866 PASSED** | **2,866 / 2,866 PASSED** | Full audio engine, editing, spectral repair, loudness, mastering, multitrack, automation, PDC, instruments, Maschine/MPC/SFZ/SF2/Massive X importers, CLAP/VST3/AU/LV2 hosting, and Ask Torq wiring |

---

## 6. Real-World Third-Party VST3 & AU Plug-in Sweep

Tested directly against 19 commercial third-party VST3 and Audio Unit plug-ins installed on the development Mac (each isolated in its own process: scan/instantiate, `prepareToPlay(48000, 512)`, 16 blocks `processBlock` with stereo audio + MIDI NoteOn/NoteOff/CC 74/PitchBend, finite-sample verification, parameter read/write, `getState`/`setState` round-trip, and clean teardown):

| Format | Plug-in | Type | Params | State | Latency | Output RMS | Status |
|---|---|---|---:|---:|---:|---:|---|
| AU (async) | Apple AUDelay | FX | 4 | 525 B | 0 | 0.1131 | PASS |
| AU | Apple AUMatrixReverb | FX | 17 | 725 B | 0 | 0.1062 | PASS |
| AU | Kilohearts kHs Compressor | FX | 7 | 3,316 B | 0 | 0.1600 | PASS |
| AU | iZotope Ozone 11 | FX | 687 | 15,629 B | 0 | 0.1600 | PASS |
| AU | Plugin Alliance AMEK EQ 200 | FX | 86 | 2,695 B | 32 | 0.0000* | PASS |
| AU | Plugin Alliance Black Box HG-2 | FX | 19 | 967 B | 32 | 0.0000* | PASS |
| AU | Arturia Acid V | INST | 762 | 93,800 B | 48 | 0.0349 | PASS |
| VST3 | iZotope Ozone 11 | FX | 687 | 11,049 B | 0 | 0.1600 | PASS |
| VST3 | iZotope Nectar 4 | FX | 819 | 7,869 B | 47 | 0.1592 | PASS |
| VST3 | iZotope Neutron 4 | FX | 299 | 5,493 B | 0 | 0.1600 | PASS |
| VST3 | iZotope Vinyl | FX | 17 | 594 B | 364 | 0.1641 | PASS |
| VST3 | Plugin Alliance AMEK EQ 200 | FX | 81 | 1,652 B | 32 | 0.0000* | PASS |
| VST3 | Plugin Alliance Black Box HG-2 | FX | 18 | 392 B | 32 | 0.0000* | PASS |
| VST3 | Kilohearts kHs Compressor | FX | 2,087 | 2,092 B | 0 | 0.1600 | PASS |
| VST3 | Kilohearts kHs Delay | FX | 2,090 | 2,093 B | 0 | 0.0800 | PASS |
| VST3 | Spectrasonics Stylus RMX (multi-out) | INST | 3,098 | 39,499 B | 0 | 0.0120 | PASS |
| VST3 | Arturia Acid V | INST | 2,907 | 61,770 B | 48 | **0.0349** | PASS |
| VST3 | Native Instruments Battery 4 (multi-out) | INST | 4,145 | 51,314 B | 0 | 0.0000** | PASS |
| AU (`x86_64`-only) | Nomad Factory Ambi Limiter HD (4ch) | FX | - | - | - | - | `x86_64`-only binary (expected fail in native `arm64`; runs under Rosetta `x86_64`) |

*\*Plugin Alliance demos mute audio when unactivated on the test machine (identical in AU and VST3). \*\*Battery 4 initializes with an empty kit until a kit is loaded. Note that Arturia Acid V VST3 and AU match to four decimal places (`rms=0.0349`).*

---

## 7. Real Parity Bugs Caught & Fixed Before Release

Every bug below was uncovered by our expanded visual, interactive, and third-party plug-in parity audits and locked down with permanent automated regression tests:

1. **VST3 `VstEvent` 8-byte union alignment (64-bit MIDI ABI):** `VstEvent`'s payload union sat at offset 20 instead of offset 24, shifting `NoteOn`/`NoteOff` fields by 4 bytes so 64-bit VST3 synths received zero velocity. Fixed with `alignas(8)` and compile-time `static_assert (offsetof (VstEvent, noteOn) == 24 && sizeof (VstEvent) == 48)`. Also fixed `ProcessContext::Chord` (4 bytes) and `kTimeSigValid` (`1 << 13`).
2. **`strokePath` winding cancellation on curved strokes:** Segment quads in `Rasterizer.cpp` had counter-clockwise winding (`-1`) while round join/cap 8-gons had clockwise winding (`+1`), cancelling to `0` at polyline joints and creating notched/dashed gaps on knob rings, wavetables, filter curves, and guitar strings. Fixed quad winding to `+1` and lowered cap threshold to `0.25f` (verified 61/61 continuous pixels on curved arcs).
3. **TrueType line-height scaling & `drawFittedText` horizontal condensation:** `Graphics::drawText` scaled by `unitsPerEm` instead of `ascent - descent` (rendering text ~16.5% oversized relative to JUCE/CoreText), and `drawFittedText` ignored `minimumHorizontalScale`. Fixed both so tight labels (`DECRYPTED`, `2.00 kHz`, `Tambourine`, Decrypt status strings) fit cleanly without clipping.
4. **Offscreen `beginTransparencyLayer` buffer allocation & premultiplied Porter-Duff compositing:** Aggregate-initializing `tq::ImageBuffer(w, h)` left `rgba` empty; fixed allocation and updated `Canvas::compositeLayer` to exact premultiplied source-over so dimmed controls (`setAlpha`) composite uniformly (`single=128, overlap=128`, zero double-blending).
5. **TrueType Unicode symbol fallback:** Added multi-font fallback (`Apple Symbols`, `SFNS`, `ZapfDingbats` on macOS; `seguisym.ttf` on Windows; `DejaVuSans`/`Symbola` on Linux), resolving all 25 UI symbols (`↻`, `▾`, `▶`, `★`, `⌘`, etc.) with **0 missing glyphs** verified across all painted app editors and workspaces.
6. **iZotope VST3 `IMessage` / module cache & multi-bus scratch buffers:** Implemented clean-room `IMessage`, `IAttributeList`, `IPlugInterfaceSupport`, `IPluginFactory3::setHostContext`, process-wide VST3 module cache, and multi-bus audio scratch allocation, resolving crashes across 70+ iZotope VST3s and multi-out instruments like Stylus RMX.
7. **`FilesPanel` / `TreeView` cross-window drag-and-drop & row close hit-testing:** Fixed `ListBox`, `TableListBox`, `TreeView`, and cross-window `DragAndDropContainer` routing plus row-local hit coordinates.
8. **Light-theme `torq::Label` LookAndFeel text inheritance:** Fixed `Label::paint` falling back to hardcoded light-gray text instead of querying `getLookAndFeel().findColour(Label::textColourId)`, restoring full dark-ink contrast on Effects Rack and panel labels in Light, Paper, and Fog themes.
9. **Live Sequence Library selected-track auditioning (`MidiIn::PreviewLoop`, `SequencePreview`, `TrackEffects`):** Switched Sequence Library preview to default to the selected track's live instrument and active patch (routing MIDI directly through the selected track's live chain with zero render wait, live patch tweaking, clean note-offs on track switch/stop, and zero leakage into live MIDI capture), automatically falling back to each sequence's preset voice when no instrument track is selected.

---

## 8. How Torqwave Is Made (Human Direction & AI History)

Torqwave is **AI-generated code directed by the experienced human hands of a retired 20-year video game sound designer**. Every architectural direction, workflow decision, sound-design ear check, spectral/loudness standard, and hands-on bug hunt comes from two decades of shipping game audio, executed in code with large language models and verified by automated tests and real-world measurements.

As a transparent historical reference of the models used across Torqwave's development:
- **Claude Opus** and **Fable:** initiated the codebase and built the early foundation and initial feature milestones.
- **Google Antigravity (Gemini):** took over engineering and drove the major synthesis, creative FX, MIDI/notation, clean-room sampler/drum/synth importer expansions, the 100% clean-room zero-JUCE **TorqCore** C++20 engine rewrite, and the formal verification & visual/plug-in parity audits.
- **Qwen3.8-27B (local):** used exclusively on the maintainer's own local hardware for **Ask Torq** conversation and library evaluation suites (never bundled with Torqwave).

---

## 9. Honest Limitations & What Has Not Been Tested by Hand

In keeping with Torqwave's honesty standard:
- **macOS Apple Silicon (`arm64`):** Built, signed, formally tested across all automated suites, visually audited across 12 rendered real-app views, and verified against 19 commercial third-party VST3/AU plug-ins.
- **macOS Intel (`x86_64`):** Verified via the full `TorqCoreTests`, `--gui-interaction`, and `--headless` suites under Rosetta 2 on Apple Silicon, not yet run on physical Intel Mac hardware.
- **Windows (`x64`) & Linux (`x86_64`):** Compiled and verified automatically via `TorqwaveTests --headless` on GitHub Actions (`windows-2025` and `ubuntu-24.04` via `xvfb-run`), while the Win32 and X11 desktop GUIs and packaged installers for `0.25.0` have not yet been tested by hand on physical Windows or Linux machines.
