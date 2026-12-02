# Announcing Torqwave 0.26.1

Marketing kit for **Torqwave 0.26.1** (`v0.26.1`, Studio Dogfooding & Polish Pass under Feature Lock toward 1.0.0), generated with `Scripts/release_kit.py`.

- **X.com graphics (`x/`):** drag `01`-`04` into the main post (up to 4 images per post) and `05`-`08` into an optional reply.
- **Instagram carousel (`instagram/`):** drag `slide-1.png` through `slide-7.png` (1080x1350) in order.

## X.com Long Post (paste straight into X)

```long
Torqwave 0.26.1 is out: our first studio dogfooding and polish pass under Feature Lock toward 1.0.0.

Torqwave is a free, open-source (AGPL-3.0) audio editor and multitrack DAW in one native C++20 app for macOS, Windows, and Linux. Zero JUCE, zero telemetry, zero tracking, no account, and no subscription (100% offline-first).

Real studio sessions on 0.26.0 turned up nine high-impact routing, looping, UI, and third-party plug-in rough edges. 0.26.1 fixes every one of them and adds three harsh crash torture suites (3,256+ automated checks across 127 suites).

HERE IS EVERYTHING NEW IN 0.26.1

VISUAL TRACK FX RACK & FULL 3-ROW PATTERN TRACK PARITY
• Clicking FX on any track now opens a Master-style visual rack popover (one-click bypass, Edit, reorder up/down, SC sidechain key picker, remove, + Add Effect) instead of nested popup menus.
• Pattern Tracks add a PATTERN CHANNELS drill-in section inside the FX rack plus full 3-row Volume / Pan / Sends / Automation parity, live meters, bus-to-bus sends, Track Inspector sync, and collapsible mirrored MIDI lanes.

DEDICATED VISUAL LOOP STRIP & PLUG-INS TABLE SORTING
• New 18px visual Loop Strip along the top of the timeline with a clickable Loop ON/OFF toggle, hover bar highlight, draggable orange LOOP bracket caps, auto-enabling Loop Playback on draw, and Loop This Clip / Loop This Pattern menu actions.
• Fixed Plug-ins manager table header sorting after scanning.

PDC LOOP TAIL CARRYOVER & ZERO-POP STOP-PLAY
• Added per-track PDC-compensated loop folding on Pattern FX Buses so latent plug-ins hold reverb, delay, and distortion tails seamlessly across the loop wrap without dropping Beat 1.
• Implemented real reset() across all four TorqCore plug-in hosts (AU AudioUnitReset, VST3 setProcessing, VST2 kEffMainsChanged, LV2 deactivate/activate), added natural 4s Stop tail ring-out, silent block flushing for stubborn VST3 amp sims (such as Guitar Rig 7), and a 64-sample mid-waveform Stop de-click ramp.

SENDS UI, MACOS POPOVERS, CRASH HARDENING & OFFLINE ASK TORQ
• Fixed the 0-bus Sends popover collapse, clearly labeled active/default outputs, and fixed macOS borderless CallOutBox popovers getting stuck on top of plug-in windows.
• Fixed Duck Under Pattern Track and SessionMixer mono/0-channel buffer segfaults, backed by 3 new crash torture suites.
• Integrated the upgraded Ask Torq (PR #105): zero-LLM offline DirectPlanner, 64 session tools (Patterns, 3D Spatial, single-turn FX, LUFS/masking analysis), per-step selective apply + audition, and user-initiated Detect Local.

HONEST LIMITATIONS
Installers remain ad-hoc signed / unsigned (not notarized yet); Windows and Linux desktop GUIs are verified via headless test suites rather than extended hardware sessions; exported ADM BWF files have not been hand-tested in Dolby Atmos Renderer; and 32-bit plug-ins remain out of scope.

GET TORQWAVE 0.26.1 (FREE, AGPL-3.0, ZERO TELEMETRY)
Site & 1,243 built-in audio clips: https://bobclawblaw.github.io/torqwave/
15-product matrix: https://github.com/BobClawblaw/torqwave/blob/main/docs/compare/MATRIX.md
Download: https://github.com/BobClawblaw/torqwave/releases/tag/v0.26.1
```

## X.com Short Thread (verified <= 280 chars per post)

**Post 1 - attach `x/01-release-hero.png` & `x/02-release-by-the-numbers.png`:**

```text
Torqwave 0.26.1 is out: first studio dogfooding and polish pass under Feature Lock toward 1.0.0.

New: visual Track FX Rack on every track, Pattern Track mix parity, 18px visual Loop Strip & zero-pop Stop/Loop audio.

https://github.com/BobClawblaw/torqwave/releases/tag/v0.26.1
```

**Post 2 - attach `x/03-where-torqwave-stands.png` & `x/07-pattern-editor.png`:**

```text
Clicking FX on any track now opens a Master-style visual rack (bypass, Edit, reorder, sidechain, remove, + Add Effect) with PATTERN CHANNELS drill-in on Pattern Tracks. Pattern Tracks also get 3-row Volume/Pan/Sends/A + Track Inspector sync.
```

**Post 3 - attach `x/04-against-the-daws-1.png` & `x/05-against-the-daws-2.png`:**

```text
Two major audio fixes from real sessions: PDC-compensated Pattern FX Bus loop wrapping holds latent FX tails cleanly across loops, and real AU/VST3/VST2/LV2 reset() + natural Stop tail drain + stubborn VST3 flush (Guitar Rig 7) kills Stop-Play pops.
```

**Post 4 - attach `x/06-against-the-editors.png` & `x/08-eq-heatmap.png`:**

```text
Also in 0.26.1: 18px visual Loop Strip with orange brackets, Plug-ins table sorting, Sends UI + macOS popover fixes, 3 harsh crash torture suites (3,256+ checks), and Ask Torq offline zero-LLM DirectPlanner (64 tools).

Site: https://bobclawblaw.github.io/torqwave/
```

**Post 5:**

```text
Still free, AGPL-3.0, zero JUCE, and zero telemetry (no account, no phone-home). Honest limits: installers are unsigned, Win/Linux GUIs are verified headless, and 32-bit plug-ins stay out of scope.
```

## Instagram Caption (`instagram/slide-1.png` to `slide-7.png`)

```instagram
Torqwave 0.26.1 is out: our first studio dogfooding and polish pass under Feature Lock toward 1.0.0.

What is new in 0.26.1:
• Visual Track FX Rack popover on every track + PATTERN CHANNELS drill-in
• Full 3-row Volume / Pan / Sends / A + Track Inspector parity on Pattern Tracks
• Dedicated 18px visual Loop Strip + working Plug-ins table header sorting
• PDC-compensated Pattern FX Bus loop wrapping with seamless tail carryover
• Zero-pop Stop-Play: real AU / VST3 / VST2 / LV2 reset(), natural 4s Stop tail ring-out, and silent flush for stubborn VST3 amp sims (Guitar Rig 7)
• Sends UI overhaul, macOS popover fix, and 3 harsh crash torture suites (3,256+ checks)
• Ask Torq offline zero-LLM DirectPlanner (64 session tools, PR #105)

Free, open-source (AGPL-3.0), zero JUCE, and 100% offline with zero telemetry, zero tracking, no account, and no subscription. Available for macOS Universal, Windows x64, and Linux x86_64.

Link in bio -> bobclawblaw.github.io/torqwave

#torqwave #daw #audioeditor #musicproduction #opensource #audioproduction #sounddesign #vst3 #vst2 #clap #zerotelemetry
```

## Image Alt Texts (verified <= 1,000 chars each)

**`x/01-release-hero.png`:**

```alt
Torqwave 0.26.1 release overview card: Track FX Rack and Pattern Track mix parity, dedicated 18px visual Loop Strip and PDC loop tails, zero-pop Stop-Play with real AU/VST3/VST2/LV2 reset and Guitar Rig 7 flush, Sends UI and macOS popover fixes, crash torture hardening, offline Ask Torq upgrade, Feature Lock honest status, and zero telemetry under AGPL-3.0.
```

**`x/02-release-by-the-numbers.png`:**

```alt
Torqwave 0.26.1 by the numbers: 3,256 automated checks (+56 with 3 crash torture suites), 64 Ask Torq tools (+22 with offline DirectPlanner), 4 plug-in host formats wired for real reset(), 49 of 53 matrix rows covered, 13.79B+ ASan+UBSan fuzz runs with 0 crashes, and 0 telemetry calls.
```

**`x/03-where-torqwave-stands.png`:**

```alt
Comparison chart of Torqwave 0.26.1 against 15 audio editors and DAWs showing 49 of 53 scored rows covered across waveform and spectral editing, mastering, multitrack, patterns, instruments, 5 plug-in formats, video, and 3D spatial mixing, with only ARA 2 marked No.
```

**`x/04-against-the-daws-1.png`:**

```alt
Feature matrix comparing Torqwave 0.26.1 against five major DAWs with each cell sourced from official product documentation and Torqwave's honest limitations clearly noted.
```
