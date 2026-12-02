# Announcing Torqwave 0.26.0

Marketing kit for **Torqwave 0.26.0** (`v0.26.0`, Feature Lock toward 1.0.0), generated with `Scripts/release_kit.py`.

- **X.com graphics (`x/`):** drag `01`-`04` into the main post (up to 4 images per post) and `05`-`08` into an optional reply.
- **Instagram carousel (`instagram/`):** drag `slide-1.png` through `slide-7.png` (1080x1350) in order.

## X.com Long Post (paste straight into X)

```long
Torqwave 0.26.0 is out, and Torqwave is now in Feature Lock on the road to 1.0.0.

Torqwave is a free, open-source (AGPL-3.0) audio editor and multitrack DAW in one native C++20 app for macOS, Windows, and Linux. Zero JUCE, zero telemetry, zero tracking, no account, and no subscription (100% offline-first).

Our clean-room TorqCore engine has now been hammered by 13.79B+ ASan+UBSan parser fuzz runs (0 open crashes), 3,200+ automated cross-platform checks, 100% WaveSynth bit-identity verification, and real-world plug-in audits. With 0.26.0, we are locking the feature set to focus purely on dogfooding, polish, and bug fixes toward 1.0.0.

HERE IS EVERYTHING NEW IN 0.26.0

FL-STYLE PATTERN EDITOR, PICKER & PATTERN TRACKS
• Multi-channel Channel Rack patterns up to 256 bars saved inside .tqsession files, with beat-grouped 8/12/16/32 step pads, swing, inline Pan (P) and Volume (V) rotary mini-knobs, per-step Velocity/Pitch/Pan Graph drawer, inline Piano Roll with sibling-channel ghost notes, < / > pattern stepping, and F4 Next Empty Pattern.
• Dedicated Pattern Tracks, PAT/SONG transport switch with click-free loop wraps, PAT recording, Pattern Brush painting, live drop ghost preview, Merge Pattern Clips, Quick Render Pattern as Audio Clip, and linked PAT clip tools (Make Unique, Split by Channel, Unlink).

CLEAN-ROOM FL STUDIO .FLP & .ZIP PROJECT IMPORT
• Open or drag-and-drop .flp projects and .zip loop packages with clean-room Ogg-in-WAV decoding, multi-arrangement picker, automatic sample resolution, and interactive Missing-Sample Relinker.
• Translates patterns, Playlist placements, Automation Clips, Pattern Edit Events, monophonic slide pitch-bends, acyclic bus-to-bus parallel sends with full PDC, Fruity Wrapper third-party plug-ins (matching installed 64-bit VST2, VST3, CLAP, and AU with raw chunk state), FL stock FX, and 3xOsc / FPC / Slicex / Layer generators. Hardened by our 8th ASan+UBSan fuzzer (fuzz_flp_import).

CLEAN-ROOM 64-BIT VST2 HOSTING (LIFTS MATRIX TO 49 / 53)
• 100% clean-room AGPL-3.0 64-bit VST 2.4 host (zero Steinberg SDK headers) across macOS (.vst/.dylib), Windows (.dll), and Linux (.so): single & shell plug-ins, stereo sidechain bus, sample-accurate MIDI, playhead sync, .fxp/.fxb/raw chunk state, and native Cocoa/Win32/X11 UIs.
• Lifts Torqwave from 48 to 49 of 53 documented rows against 15 editors and DAWs (only ARA 2 remains unmarked).

STANDARD MIDI FILE (.MID) EXPORT, THERMAL EQ & SWARM PORTAMENTO
• Export full multitrack sessions (tempo map, markers, note clips, and placed PAT clips) or individual multi-channel patterns as Type 1 .mid files.
• Upgraded Parametric EQ & Frequency Analysis with a dual-layer thermal heatmap + frosted FFT histogram and C1-C9 / SUB-PRESENCE mix-band header.
• Added Poly / Legato / Mono portamento (plus MIDI CC 5 & CC 65) to StringSwarm.

HONEST LIMITATIONS
Installers remain ad-hoc signed / unsigned (not notarized yet); Windows and Linux desktop GUIs are verified via headless test suites rather than extended hardware sessions; exported ADM BWF files have not been hand-tested in Dolby Atmos Renderer; 32-bit plug-ins remain out of scope; and proprietary FL native synths (Sytrus, Harmor, FLEX, Patcher) are not reproduced natively.

GET TORQWAVE 0.26.0 (FREE, AGPL-3.0, ZERO TELEMETRY)
Site & 1,243 built-in audio clips: https://bobclawblaw.github.io/torqwave/
15-product matrix: https://github.com/BobClawblaw/torqwave/blob/main/docs/compare/MATRIX.md
Download: https://github.com/BobClawblaw/torqwave/releases/tag/v0.26.0
```

## X.com Short Thread (verified <= 280 chars per post)

**Post 1 - attach `x/01-release-hero.png` & `x/02-release-by-the-numbers.png`:**

```text
Torqwave 0.26.0 is out, entering Feature Lock toward 1.0.0.

New: FL-style Pattern Editor & Picker, clean-room FL Studio .flp/.zip import, clean-room 64-bit VST2 hosting, .mid export, thermal heatmap EQ & StringSwarm glide.

https://github.com/BobClawblaw/torqwave/releases/tag/v0.26.0
```

**Post 2 - attach `x/03-where-torqwave-stands.png` & `x/07-pattern-editor.png`:**

```text
Clean-room 64-bit VST2 hosting (macOS, Windows, Linux, zero Steinberg SDK headers) lifts Torqwave from 48 to 49 of 53 rows in our 15-product feature comparison. Only ARA 2 remains unmarked.

Matrix: https://github.com/BobClawblaw/torqwave/blob/main/docs/compare/MATRIX.md
```

**Post 3 - attach `x/04-against-the-daws-1.png` & `x/05-against-the-daws-2.png`:**

```text
Open FL Studio .flp and .zip projects directly: Ogg-in-WAV decoding, missing-sample relinker, bus-to-bus parallel sends with PDC, Automation Clips, Fruity Wrapper (VST2/VST3/CLAP/AU + raw chunk state), FL stock FX & 3xOsc/FPC/Slicex.
```

**Post 4 - attach `x/06-against-the-editors.png` & `x/08-eq-heatmap.png`:**

```text
Also in 0.26.0: Type 1 .mid export for full sessions and patterns, dual-layer thermal heatmap + frosted FFT histogram in Parametric EQ, StringSwarm Poly/Legato/Mono portamento, and 13.79B+ ASan+UBSan fuzz runs (0 crashes).

Site: https://bobclawblaw.github.io/torqwave/
```

**Post 5:**

```text
Honest limits: installers are not notarized/signed yet, Win/Linux GUIs need more hand testing, 32-bit plug-ins and proprietary FL native synths stay out of scope.

Zero telemetry, zero tracking, no account, AGPL-3.0. Dogfooding toward 1.0.0 starts now.
```

## Instagram Caption (`instagram/slide-1.png` to `slide-7.png`)

```instagram
Torqwave 0.26.0 is out, and Torqwave is now in Feature Lock on the road to 1.0.0.

A free, open-source (AGPL-3.0) audio editor and multitrack DAW in one native app for macOS, Windows, and Linux.

New in 0.26.0:
• FL-style multi-channel Pattern Editor (Channel Rack), Pattern Picker & dedicated Pattern Tracks (up to 256 bars, inline Pan/Vol knobs, Vel/Pitch/Pan Graph drawer, Pattern Brush, Merge Clips, Quick Render to audio)
• Clean-room FL Studio .flp & .zip project import (Ogg-in-WAV, relinker, bus-to-bus parallel sends with PDC, Automation Clips, Fruity Wrapper VST2/VST3/CLAP/AU matching, FL stock FX, 3xOsc/FPC/Slicex/Layer)
• Clean-room 64-bit VST2 hosting across macOS, Windows & Linux (49 of 53 matrix rows)
• Type 1 Standard MIDI File (.mid) export for full sessions and patterns
• Dual-layer thermal heatmap + frosted FFT histogram Parametric EQ
• StringSwarm Poly / Legato / Mono portamento (CC 5 / CC 65)

Zero JUCE. Zero telemetry. Zero tracking. No account. No subscription. Hear 1,243 built-in clips at bobclawblaw.github.io/torqwave (link in bio).

#torqwave #daw #audioeditor #musicproduction #flstudio #vst2 #sounddesign #synth #opensource #zerotelemetry #privacy #beatmaking #electronicmusic #producer
```

## Alt Text (verified <= 1,000 chars each)

For `x/01-release-hero.png`:

```alt
Flagship dark studio release graphic for Torqwave 0.26.0 featuring a glowing Torqwave orange waveform backdrop, four summary pills (49/53 Matrix Rows +VST2, FL Patterns + .flp/.zip Import, Feature Lock Toward 1.0.0, Zero Telemetry AGPL-3.0), and six feature cards covering FL-Style Pattern Editor and Picker, Clean-Room FL Studio Import, Clean-Room 64-Bit VST2 Hosting, Thermal EQ and Swarm Portamento, 13.79B+ Fuzz Runs and Zero Telemetry, and Feature Lock Toward 1.0.0.
```

For `x/02-release-by-the-numbers.png`:

```alt
Dark studio chart titled "Torqwave 0.26.0: what it adds over 0.25.4". Six metric cards: 49 matrix rows of 53 (+1 for clean-room 64-bit VST2), 5 hosted plug-in formats (+1), 256 max pattern bars, 8 ASan+UBSan fuzz targets (including fuzz_flp_import), 0 JUCE modules, and 0 telemetry calls, alongside a highlights list covering every major 0.26.0 addition.
```

For `x/03-where-torqwave-stands.png`:

```alt
Dark comparison chart titled "Where Torqwave stands, area by area" comparing Torqwave 0.26.0 and 0.25.4 against five audio editors and ten DAWs across 11 feature areas, with a release trend bar chart showing Torqwave rising from 48 to 49 of 53 rows.
```

For `x/04-against-the-daws-1.png` and `x/05-against-the-daws-2.png`:

```alt
Two dark feature matrices comparing Torqwave 0.26.0 and 0.25.4 against ten DAWs (FL Studio, Ableton Live, Bitwig Studio, Reason, REAPER; Logic Pro, Cubase, Pro Tools, Fender Studio Pro, Ardour). Clean-room 64-bit VST2 shows a highlighted new checkmark for Torqwave 0.26.0, while ARA 2 remains unmarked.
```
