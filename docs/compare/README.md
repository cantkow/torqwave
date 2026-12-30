# Torqwave against the alternatives

A running comparison of Torqwave with the editors and DAWs that are real alternatives for what it does, kept so that each release shows where Torqwave stands: where it is behind as well as where it leads.

- **[Torqwave vs. Audacity](../vs-audacity/):** focused side-by-side comparison against Audacity 4.0.2 (everyday editing, spectral repair, batch processing, multitrack, shortcuts, and where Audacity still leads), built from the same first-party-cited snapshot.
- **[MATRIX.md](MATRIX.md):** the matrix, the coverage counts, where Torqwave is behind and ahead, prices and maturity facts, and every cell's note and source. Generated.
- **[graphics/](graphics/):** seven graphics at 1600 × 900 (plus full-height matrix), as SVG and PNG. Generated.
  0. `0-release-hero`: release overview hero graphic with feature highlights.
  1. `1-release-by-the-numbers`: what the release adds over the one before.
  2. `2-against-the-editors`: the feature matrix against the audio editors.
  3. `3-against-the-daws-1` and 4. `4-against-the-daws-2`: the feature matrix against the DAWs, five to a graphic so the columns stay legible at X's size.
  5. `5-where-torqwave-stands`: rows covered in each area by each product, and a panel: Torqwave's rows that are partial or no, or its trend by release when the releases shown count differently.
  6. `6-the-whole-matrix`: the complete 15-product feature matrix in one image.
- **[data/comparison.json](data/comparison.json):** the rows and their definitions, the products and why each is here, and the method.
- **[data/snapshots/](data/snapshots/):** one file per Torqwave release with every cell: its value, a note, the page it was read on, a short quotation or what was checked, the version assessed and the date looked up. The files together are the history the trend is drawn from.
- **[generate.py](generate.py):** makes MATRIX.md and the graphics from the data. Python's standard library only.

The announcement and social graphics for each release live in `docs/releases/<version>/`, for example [releases/0.27.3/ANNOUNCEMENT.md](../releases/0.27.3/ANNOUNCEMENT.md).

## Regenerating

```bash
python3 docs/compare/generate.py
```

It writes `MATRIX.md` and the five SVGs. The PNGs are written too when `rsvg-convert` is on the `PATH` (librsvg); without it, convert the SVGs with any tool you have. Nothing is installed by the script.

```bash
python3 docs/compare/generate.py --posts docs/announcements/ANNOUNCEMENT-0.20.0.md
```

counts each post in an announcement as X counts it (a link is 23 characters) and fails if one is over 280, or an alt text over 1,000.

## Rules the data keeps

- A competitor's cell comes from that product's own documentation, manual, feature or pricing page, read on the date in the snapshot, with the page's address beside it. Nothing from memory.
- A cell nobody could settle from a first-party page says `not confirmed`. It is never a guess, and it counts as neither yes nor no.
- Only what ships in the product counts. Third-party plug-ins do not.
- Torqwave's cells come from this repository's README, guide, roadmap and changelog, and say what Torqwave lacks as plainly as what it has. A release that is not out yet is described as about to be released.
- Prices carry their currency and the date looked up, and are list prices, with a sale price named as one.
- No single score or rank. Coverage is a count of rows by area; the method in `data/comparison.json` says why.
- No logos or trade dress of other products in the graphics: names as text only.

## Updating at the next release

1. **Copy the newest snapshot** to `data/snapshots/<new version>.json`. Set `release`, `previous`, `status` and `as_of`.
2. **Torqwave's columns.** The old `torqwave` cells become `torqwave_prev` (with its version and release date). Go through every row for the new `torqwave` column against the README, the guide and the changelog's entries for the release: a row changes only when the documentation says so. Rewrite `release_numbers` and `release_firsts` for the release, each number counted from the files or quoted from the release notes. When a release follows another within days and is the one being announced (0.20.1 after 0.20.0), the comparison column may stay on the older release: set `previous` to it, leave `torqwave_prev` as it is, and say why in `previous_note`, which MATRIX.md prints.
3. **Recheck the competitors.** For each product, open its release notes or what's-new page first and update `version`, `version_date` and `looked_up`. Then recheck, at least:
   - every cell that says `not confirmed`;
   - every cell the new release notes touch;
   - `price`, `licence` and `current_version`, every time;
   - the rows where Torqwave changed in this release, since those are the ones the graphics will be read for;
   - any "no" that rests on a table of contents alone (its `evidence` says what was checked), when the product had a major version since.
   A product with no new version and no price change keeps its cells and gets the new `looked_up` date only for the cells actually reread.
4. **Rows and products.** Add a row to `data/comparison.json` when a release gives Torqwave something the rows don't capture, or when a competitor's strength is missing from them; a new row needs a cell for every product in the newest snapshot (older snapshots are left as they were, so the trend's total can change: say so in the release's notes). To show a row in the editors' graphic or the DAWs' graphics, add `editors` or `daws` to its `graphics` list, and keep each graphic near twenty rows. To add or drop a product, change `products` and say why in `why` or `left_out`; a product's `matrix` names the matrix graphic it is drawn in (`matrices` lists them, with their titles and file names), and a matrix graphic holds five products beside Torqwave's two columns. More than five means another entry in `matrices`; the last graphic's number follows by itself.
5. **Run the script,** then look at each PNG: no text overlapping, nothing cut off, the date and the release's status right.
6. **Read "Where Torqwave is behind"** in MATRIX.md before writing anything about the release. The announcement must not claim more than the data shows, and must not name another product as worse.
7. **Check nothing private went in** (names, addresses of machines, home folder paths), then commit the data, MATRIX.md and the graphics together.

## What the first snapshot could not settle

The cells marked `not confirmed` are listed in MATRIX.md under "Cells not confirmed". Some "no" cells rest on a product's manual contents and feature list having no mention, not on a page that says the feature is absent; each such cell's evidence says so. Those are the first to recheck.

## 0.20.1

- 0.20.1 adds Continue where you left off, a start that reopens every file and the session. No row was added for it: a row needs a cell for each of the fifteen other products read from its own documentation, and reopening the last project at start is too common and too differently done to make a row that tells products apart. Torqwave's counts are the same as 0.20.0's.
- Its graphics set it against 0.19.2, since 0.20.1 is the release being announced and 0.20.0 came out just before it with the Mac disk image alone. 0.20.0 keeps its own snapshot and its bar in the trend.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.21.0

- 0.21.0 was to be the first announced release since 0.19.2, so its graphics set it against 0.19.2; in the end it was not announced (see 0.21.1). 0.20.0 and 0.20.1 keep their snapshots, marked `"announced": false`: the graphic's panel and MATRIX.md's table of Torqwave by release show announced releases only.
- It adds a Modern type for 21 of Basic Drums' sounds, five kits and fourteen sequence presets, and corrects the Maximizer, Click and Pop Repair and Repair Clipping. No row changed its value: the rows already said yes for built-in drums, factory patterns, a limiter and click repair, so Torqwave's counts are the same as 0.20.1's (45 of 53). The notes of the drums, factory patterns and presets rows carry the new numbers.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.21.1

- 0.21.1 is set against 0.20.0, the release before the three that followed it within two days: the Torqwave columns, the release graphic, the panel and the table of Torqwave by release show 0.20.0 and 0.21.1, and 0.19.2 is in none of them. 0.20.1's and 0.21.0's snapshots are marked `"announced": false`, which keeps them out of the panel and the table; what they added is counted in the release graphic as new since 0.20.0. A release before the newest snapshot's `previous` is left out of the panel and the table too.
- It makes Basic Drums a drum sampler as well as a drum synth: a Sample type on every pad with up to 16 velocity layers and round robin, 64 pads, five more effects on each pad, 54 synthesized sources, fifteen kits, eight choke groups of the user's own, and imports of a folder of sounds or a Battery 4 kit file. No row changed its value, so the counts are 0.21.0's (45 of 53):
  - **Built-in drum instrument** was yes already, since the row asks for a drum machine or a drum sampler. Its note now says what the instrument is, and that the changelog calls the sample pads, the pad effects, the new sources and the imports first working versions not yet tried by hand.
  - **Built-in sampler** stays yes on Torqwave Sampler alone: the row is about samples across the keys, which drum pads are not.
  - **Factory instrument sounds** and **Step or drum grid** stay yes; their notes carry the fifteen kits and the user pads' rows.
  - **A typed request becomes edits** stays partial: Ask Torq is still experimental, off to begin with, and ships no model. The follow-ups being measured with a real model is in its note.
  - Nothing else in the release touches a row: keeping an unsaved session at Continue where you left off and the Panic command have no row.
- No row was added for a drum sampler's depth (velocity layers, round robin, importing another product's kits): each would need a cell for the fifteen other products read from their own documentation, and this release's turn-round did not allow that reading. It is the first row to consider next time.
- 0.20.0 and 0.21.1 are alike in every row, and both count 45 of 53: nothing since 0.20.0 changed a row's value. So the tables (graphics 2, 3, 4 and 6, and MATRIX.md's) show one Torqwave column, 0.21.1; the generator adds the earlier release's column only when a row's value differs. Graphic 5's panel, which would show two equal bars, lists the rows where 0.21.1 is partial or no; it draws the bars again when the releases shown count differently. 0.20.0 stays in the release graphic and in MATRIX.md's table of Torqwave by release.
- The release graphic's tiles count Basic Drums against 0.20.0's (pads 64 from 30, sources 54 from 30, kits 15 from 7, layers a pad 16 from 0, choke groups of the user's own 8 from 0) and the sequence presets (1,032 from 1,018). Its list has eight lines and is set a little smaller to fit.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.23.0

- 0.23.0 is set against 0.22.0, the last snapshot before 0.22.1 (which added 58 nine-oscillator Complex patches and reworked the website demos) and 0.23.0.
- Two matrix rows flip from **no** to **yes**, lifting Torqwave from **45 of 53** to **47 of 53**:
  - **Audio to MIDI** (`no` → `yes`): right-click any audio clip in a session for Convert to MIDI (Melody) via YIN pitch tracking or Convert to MIDI (Drums) via 3-band transient classification (Kick, Snare, Closed/Open Hat + groove offsets).
  - **CLAP plug-ins** (`no` → `yes`): native CLAP 1.2.2 hosting across macOS, Windows and Linux, scanned out of process alongside VST3, Audio Units and LV2.
- Because two rows differ from 0.22.0, the matrix graphics (2, 3, 4 and 6) and `MATRIX.md` show both **Torqwave 0.23.0** and **Torqwave 0.22.0**, and graphic 5's panel draws the release trend (45 → 47 of 53).
- Updated notes across existing rows carry the rest of 0.22.1 and 0.23.0: six new Live Creative FX and four Live MIDI FX (32 built-in plug-ins total), Torqwave Synth's 4 LFOs / 24 mod slots / Slot Depth / MSEG Curve / built-in Arpeggiator / 4-scene Evolve morphing and 116 Complex patches, Piano Roll ratchets / micro-timing / groove templates / ghost notes, Torqwave Sampler SFZ import / round-robin groups / Warp, Basic Drums 8-bus multi-out, Track-Level Modulators, and headless CI test runs on Windows and Linux.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.24.0

- 0.24.0 is set against 0.23.0.
- One matrix row flips from **no** to **yes**, lifting Torqwave from **47 of 53** to **48 of 53**:
  - **Notation editor** (`no` → `yes`): dedicated **Score / Notation** window (`Window > Score / Notation`, `Option-S`, plus **Score** toggle in Piano Roll) displaying treble + bass grand staves with clefs, key signatures, time signatures, barlines, ledger lines, note durations, direct note editing, and standard **MusicXML 3.1** export.
- Updated notes across existing rows capture the rest of 0.24.0: **Zero Telemetry & Zero Tracking** (verified offline-first invariant), clean-room **NI Maschine 2/3 (`.mxgrp`/`.mxsnd`)** kit & MIDI pattern import (with Drum Synth & per-pad FX translation and one-click track drop), **Akai MPC (`.xpm`)** Drum & Keygroup import, **SoundFont 2 (`.sf2`)** multi-preset bank import in Torqwave Sampler, and four new Live Creative FX (**Frequency Shifter**, **Shimmer Delay**, **24-band Vocoder**, and **Spectral Freeze**  -  36 built-in plug-ins total).
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.24.1

- 0.24.1 is set against 0.24.0 (matrix coverage stays at **48 of 53** rows; updated Torqwave Synth and honesty notes reflect 0.24.1).
- Expands Torqwave Synth's DSP engine from 456 to **478 parameters** (100% sample-for-sample bit-identical on all 3,627 existing patches via `--synth-identity`): phase-preserving 128-frame Sampled wavetables, built-in 3-band EQ, 3-band Multiband OTT, 8th-order Hilbert SSB Frequency Shifter, audio-rate Filter 1 FM & post-filter feedback loop, pitch-tracked sample Noise Player, secondary Warp 2, and Unison Chord mode.
- Adds one-click **`Import All Massive X Patches...`** → **`Massive X Imported`** browser group (`Bank → Category → A-Z pages`, `<2 ms` on-demand `.nksf` loading) and major translation upgrades verified on 3,121/3,121 local files  -  explicitly framed as an experimental proof-of-concept novelty for licensed Native Instruments Massive X owners (Massive X is the superior, dedicated synthesizer; Torqwave bundles zero NI assets).
- Maintains the **Zero Telemetry & Zero Tracking** guarantee (100% offline-first, no account, no subscription).
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.24.2

- 0.24.2 is set against 0.24.1 (matrix coverage stays at **48 of 53** rows; updated Basic Drums kit browser notes reflect 0.24.2).
- Adds one-click **`Import All Maschine Kits...`** (`.mxgrp`) and **`Import All Battery 4 Kits...`** (`.nbkt`) into dedicated **`Maschine Imported`** and **`Battery 4 Imported`** categories inside Basic Drums' Kit selector (Expansion / Bank → Subfolder → A-Z pages, `<`/`>` arrow stepping, instant on-demand loading with samples staying in place, plus one-click **Drop Current Kit Pattern on Track** for loaded Maschine kits)  -  clean-room convenience browsers for licensed Native Instruments users with zero NI assets bundled.
- Maintains the **Zero Telemetry & Zero Tracking** guarantee (100% offline-first, no account, no subscription).
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.24.3

- 0.24.3 is set against 0.24.2 (matrix coverage stays at **48 of 53** rows; updated CLAP plug-in hosting notes reflect embedded custom UIs).
- Adds native **CLAP 1.2 custom plug-in UI hosting** (contributed by Cesare Ferrari / `@cesaref` in PR #96, with follow-up hardening): embedded `NSView` (macOS), `HWND` (Windows), and X11 `XEmbed` (Linux) windows, per-instance `HostBridge` extensions (`clap.gui`, `clap.params`, `clap.timer-support`, `on_main_thread`, Linux `clap.posix-fd-support` with `poll()`), bidirectional resize, GUI parameter gesture forwarding, non-resizable `request_resize` guard, macOS Mach-O module lifetime caching, and native-titlebar window framing fixes.
- Maintains the **Zero Telemetry & Zero Tracking** guarantee (100% offline-first, no account, no subscription).
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.25.0

- 0.25.0 is set against 0.24.3 (matrix coverage stays at **48 of 53** rows; highlights the major clean-room **TorqCore** zero-JUCE C++20 core engine rewrite across 47,723 LOC, 100% WaveSynth bit-identity, 1,050-plug-in library audit with 954 working and 0 VST3/CLAP crashes, 83-plug-in flagship native Cocoa GUI sweep, 29-check multi-codec video pipeline audit, Design G1 Retina graphics + Unicode symbol fallback, live selected-track Sequence Library auditioning with automatic preset fallback, and Zero Telemetry & Zero Tracking).
- **Honesty / rawness caveat (historical for 0.25.0):** Because 0.25.0 removed JUCE completely and moved the entire application onto TorqCore, the initial 0.25.x docs and graphics warned users to expect early rough edges while TorqCore settled in.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.26.0

- 0.26.0 is set against 0.25.4 (following the 0.25.1-0.25.4 TorqCore hardening, 3D spatial / ADM BWF compliance, and 13.79B+ fuzzing series) and marks **Feature Lock toward 1.0.0**.
- One matrix row flips from **no** to **yes**, lifting Torqwave from **48 of 53** to **49 of 53** scored rows (only ARA 2 remains `no`, plus 3 `partial`):
  - **VST2 plug-ins** (`no` -> `yes`): 100% clean-room AGPL-3.0 64-bit VST 2.4 host (`Vst2Abi.h` / `Vst2Host.cpp`, zero Steinberg SDK headers) across macOS (`.vst`/`.dylib`), Windows (`.dll`), and Linux (`.so`), supporting single and shell plug-ins, stereo sidechain, sample-accurate MIDI, playhead sync, `.fxp`/`.fxb`/raw chunk state, and native Cocoa/Win32/X11 UIs (32-bit plug-ins remain out of scope).
- Updated notes across existing rows capture the rest of 0.26.0: FL-style multi-channel Pattern Editor (Channel Rack), Pattern Picker & dedicated Pattern Tracks up to 256 bars, clean-room FL Studio `.flp`/`.zip` project import (Ogg-in-WAV, multi-arrangement picker, relinker, bus-to-bus parallel sends with PDC, Automation Clips, Fruity Wrapper VST3/CLAP/AU/VST2 matching, FL stock FX, 3xOsc/FPC/Slicex/Layer translators, 8th fuzzer `fuzz_flp_import`), Standard MIDI File (`.mid`) session & pattern export, thermal heatmap + frosted FFT histogram Parametric EQ, StringSwarm portamento, and Zero Telemetry & Zero Tracking.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.26.1

- 0.26.1 is set against 0.26.0 (matrix coverage stays at **49 of 53** scored rows; only ARA 2 remains `no`, plus 3 `partial`) and ships the first studio dogfooding and polish pass under Feature Lock toward 1.0.0.
- Captures the visual Track FX Rack popover on every track (with `PATTERN CHANNELS` drill-in), full 3-row mix parity and Track Inspector sync on Pattern Tracks, the dedicated 18px visual Loop Strip, Plug-ins table header sorting, PDC-compensated loop wrapping and tail carryover on Pattern FX Buses, real `reset()` across AU/VST3/VST2/LV2 hosts + natural Stop tail ring-out + stubborn VST3 flush (Guitar Rig 7), Sends popover & macOS borderless `CallOutBox` fixes, audio-thread crash hardening with 3 new crash torture suites (`3,256+` checks), the upgraded offline Ask Torq planner (PR #105), and Zero Telemetry & Zero Tracking.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.27.0

- 0.27.0 is set against 0.26.1 (matrix coverage stays at **49 of 53** scored rows; only ARA 2 remains `no`, plus 3 `partial`) and adds clean-room **DAWproject (`.dawproject` v1.0)** open-standard session import and export (PR #106), a **Hardware Console UI** overhaul across all 10 themes with live DSP preview curves, the organized **Cross-Project Pattern Library** tree with double-click voice preservation, smart drum/song-playing audition fallback, and Spacebar stop-audition (PR #107), third-party VST3 legacy `VC2!` state decoding and main-thread instantiation/teardown safety, styled `Ask Torq` transcripts (PR #108), flattened built-in plug-in menus, `fuzz_session_patterns` + `fuzz_dawproject` (10 ASan+UBSan fuzzers, `14.33B+` cumulative runs, `11/11` remediated including `FUZZ-009` through `FUZZ-011`, `163/163` artifacts replayed cleanly, `0` open crashes), and Zero Telemetry & Zero Tracking.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.27.1

- 0.27.1 is set against 0.27.0 (matrix coverage stays at **49 of 53** scored rows; only ARA 2 remains `no`, plus 3 `partial`) and ships the plug-in FX slot usability overhaul across every effects interface (atomic in-place plug-in slot swapping via `▼` dropdowns on every slot, mouse drag-to-reorder with `⋮⋮` grips and live orange drop indicators, a full `Effects (FX)` section inside Track Inspector with `+ Add`, bypass, swap, drag-reorder, and remove, and `FX` popover buttons on every Mixer channel strip), keeping Zero Telemetry & Zero Tracking and 0 open ASan+UBSan fuzz crashes.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.27.2

- 0.27.2 is set against 0.27.1 (matrix coverage stays at **49 of 53** scored rows; only ARA 2 remains `no`, plus 3 `partial`) as we continue daily studio dogfooding toward a **1.0.0** release: exclusive track/folder/group solo (`Shift`/`Cmd`-click for multi-solo) with collapsed-folder solo indicators, child unsolo, and muted-by-solo visual dimming; Pattern Library double-click clip assignment directly onto the newly created instrument track; and auto-clearing meter clip lights on track mix edits, live FX edits, and playback start plus immediate live `Limiter` lookahead clamping, keeping Zero Telemetry & Zero Tracking and 0 open ASan+UBSan fuzz crashes.

## 0.27.3

- 0.27.3 is set against 0.27.2 (matrix coverage stays at **49 of 53** scored rows; only ARA 2 remains `no`, plus 3 `partial`) as we continue daily studio dogfooding toward a **1.0.0** release: additive multi-solo by default (`Alt+Click` exclusive) with folder/VCA solo cascade, individual child unsolo override, and strict Mute/Solo mutual exclusivity; mouse scroll-wheel adjustment on every slider with exact `0.1 dB` / `1%` `Shift + Scroll` fine precision; repo-wide stuck cursor fix across all 12 dynamic-cursor views and macOS/Windows/Linux peers; Pattern Library top-of-menu Save with Save-as-New / Overwrite synced naming; and 64-byte-aligned macOS vDSP FFT determinism, keeping Zero Telemetry & Zero Tracking and 0 open ASan+UBSan fuzz crashes.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.27.4

- 0.27.4 is set against 0.27.3 (matrix coverage stays at **49 of 53** scored rows; only ARA 2 remains `no`, plus 3 `partial`) as we continue daily studio dogfooding toward a **1.0.0** release: full 4-tier Hardware Console UI beautification across all 10 themes (machined beveled controls, grouped transport trays with recessed OLED clock, beveled dock tabs, gradient clips, fused Mixer switch banks, LED-segmented meters, full-bleed branded Home screen, and card-grouped Settings); default-on 60 Hz frame-accurate video sync (macOS `AVPlayer` host-clock anchoring to `0.0 ms` drift, Windows/Linux `FramePlayer` external-clock pacing, and `-250..+250 ms` display sync offset in `Settings > Playback`); Pattern Library direct editing (`Edit` button, double-click/`Enter` -> `Open & Edit in Pattern Editor`, `Load into`, `Rename`, `Move to Trash`); Pattern Editor UX polish (`Key:` toolbar picker, pitch-labeled step pads, scroll-wheel pitch/octave/velocity, `Mini`/`Steps`, `Transpose`); and the `FUZZ-012` TrueType compound-glyph fan-out DoS fix alongside `32.87B+` ASan+UBSan fuzz runs (`12/12` fixed, `169/169` replayed cleanly, `0` open), keeping Zero Telemetry & Zero Tracking.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.28.0

- 0.28.0 is set against 0.27.4 (matrix coverage stays at **49 of 53** scored desktop rows; only ARA 2 remains `no`, plus 3 `partial`) and ships the native **iPadOS 17+ port** (iPad-only, built from source via `Scripts/build-ios.sh` and unsigned by default, running on Metal/UIKit, `AVAudioSession` + `RemoteIO`, AUv3 plug-in hosting, and AVFoundation video/codecs, with two-finger pan + simultaneous pinch-to-zoom, 450 ms long-press right-click with haptics, 34 pt touch menu rows, native 1.0x floating window reflow, and `Save a Copy with Audio...` Share / AirDrop export); the **Direction A: Console Precision** visual redesign unifying the DAW shell with `Torqwave Synth` (deep machined anodized Dark palette, `#ff5c1f` Hot Orange default accent for new installs, quiet ghost utilities, recessed Dock tab rails, unified OLED transport deck, single-row 28 px bottom footer rail, auto-hidden empty selection/Editor bars, rotary pan dials, Mixer printed dB graticules with peak-hold caps and tinted scribble wells, and full-bleed Home Launch Hub with 4 `QUICK START` tiles); **iPadOS sleep/wake audio recovery** (`#174`, serialized lifecycle observers, `RemoteIO` recreation, transient wake retry, and 320 ms `renderCount` watchdog); and Windows/Linux CI test stabilization. Clean-room zero-JUCE TorqCore grows from 51,388 to 57,474 LOC while keeping 32.87B+ ASan+UBSan fuzz runs (`12/12` fixed, `0` open), 100% WaveSynth bit-identity, and Zero Telemetry & Zero Tracking.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.28.1

- 0.28.1 is set against 0.28.0 (matrix coverage stays at **49 of 53** scored desktop rows; only ARA 2 remains `no`, plus 3 `partial`) and ships `#175`: OS-reported output latency in `AudioEngine::deviceOutputDelay()` across macOS, iPadOS, and Windows (keeping Linux ALSA/PipeWire correction), a persisted `-500..+500 ms` **Output latency offset** slider in **Settings > Audio** (also synced to `getRoundTripLatency()`, `midiOutDelay`, and the footer latency readout), live iPadOS route-change refresh via `tq::AudioCallback::audioRouteChanged()` without rebuilding the audio graph when only latency changes, and latency-compensated live MIDI recording and retrospective `Capture MIDI` (with beat-1 clamping and song/pattern loop wrapping). Clean-room zero-JUCE TorqCore is now 57,545 LOC (`+71`) while keeping 32.87B+ ASan+UBSan fuzz runs (`12/12` fixed, `0` open), 100% WaveSynth bit-identity, and Zero Telemetry & Zero Tracking.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.28.2

- 0.28.2 is set against 0.28.1 (matrix coverage stays at **49 of 53** scored desktop rows; only ARA 2 remains `no`, plus 3 `partial`) and ships `#176` (dedicated `36 px` `Torqwave Synth` **USER PRESETS** and **AUDITION** utility row, `designHeight` `808 -> 852`, grouped `EffectPresets::Bar` controls with tooltips, and refreshed `docs/screenshots/guide-synth.png`) and `#177` (`tq::MidiMessageCollector` high-uptime timestamp anchoring and gap re-anchoring in double precision, immediate `showEditor()` / `PluginEditorWindow` routing and focus, `MidiIn::Live` independent `noteQuietFrames` and track-`0` release, and amber mute/solo/no-device warnings on `InstrumentKeys::Strip`), plus `cantkow/torqwave` authorship/copyright cleanup (including About Torqwave and `Info-iOS.plist.in`) and automated `torqwave.c21r.com` Cloudflare Workers mirror deployment via GitHub Actions. Clean-room zero-JUCE TorqCore is now 57,588 LOC (`+43`) while keeping 32.87B+ ASan+UBSan fuzz runs (`12/12` fixed, `0` open), 100% WaveSynth bit-identity, and Zero Telemetry & Zero Tracking.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.28.3

- 0.28.3 is set against 0.28.2 (matrix coverage stays at **49 of 53** scored desktop rows; only ARA 2 remains `no`, plus 3 `partial`) and ships `#178` (Verification-by-Design security gate and importer hardening): fixes the `uint64_t` subtraction underflow bypassing the 2 GiB ZIP bomb cap in `DawProjectImport` and `FlpImport`, enforces relative plus canonical symlink containment (`resolveContainedChild()`) on non-external `.dawproject` states/audio and `.sfz` sample opcodes, gates absolute host disk reads in `FlpImport::SampleResolver` on `allowHostFlScan` and contains FL macro lookups, and adds `Scripts/variant_hunt.py` (`0` findings across 546 C/C++ files), `Fuzz/SecurityInvariantTests.cpp` (`6/6` ASan+UBSan contracts), `Scripts/verify_security.sh`, SHA-pinned `.github/workflows/security-gate.yml`, and cross-platform `TorqwaveTests` regressions. Clean-room zero-JUCE TorqCore stays 57,588 LOC (`3,392+` checks, `32.87B+` fuzz runs, `12/12` fixed, `0` open), 100% WaveSynth bit-identity, and Zero Telemetry & Zero Tracking.
- The other products' cells were not read again for it: they are as read on 2026-11-23.

## 0.29.0

- 0.29.0 is set against 0.28.3 (matrix coverage stays at **49 of 53** scored desktop rows; only ARA 2 remains `no`, plus 3 `partial`) and ships built-in **Audacity-Style Keys** (`Window > Keyboard Shortcuts... > Key Sets...`, 21 verified Audacity bindings audited by `Scripts/check_commands.py` alongside `Audition-Style Keys`), the dedicated first-party-cited **[Torqwave vs. Audacity](../vs-audacity/)** comparison page, an interactive **Color Palette Configurator** (`PaletteEditor` in `Settings > Look` with 12 WCAG-verified studio palettes, 28 editable tokens, HSV/hex picker, WCAG audit + Auto-Fix Contrast, offline `.tqtheme` save/import/export, and per-workspace palette persistence), native **iPhone Duo dual-screen mode** support alongside iPadOS 17+ (scene-bound iOS 27 `CADisplayLink`, live fold/unfold geometry and safe-area reflow, and dual-screen adaptive dock splits), and `#179` (6 CWE-190 32-bit wraparound and OOM parser fixes across `PluginImportHelper`, `TorqCore/Midi`, `FlacCodec`, `WireFormat`, and `Vst2Host`, expanding `Fuzz/SecurityInvariantTests.cpp` to `10/10` ASan+UBSan contracts and `Scripts/variant_hunt.py` to `548` C/C++ files with `0` findings). Clean-room zero-JUCE TorqCore reaches 57,736 LOC (`3,400+` checks, `32.87B+` fuzz runs, `12/12` fixed, `0` open), 100% WaveSynth bit-identity, and Zero Telemetry & Zero Tracking.
- The other products' cells were not read again for it: they are as read on 2026-11-23.
