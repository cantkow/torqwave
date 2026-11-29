---
layout: default
title: "Formal Verification & Assurance Audit"
description: "Multi-layer formal verification and post-remediation assurance report for Torqwave 0.24.2: Z3 SMT mathematical proofs (20/20 PROVED), Clang Static Analyzer across all 216 translation units (0 true positives), ASan+UBSan dynamic sanitization, audio-thread real-time safety, untrusted-input parser bounds, and zero-telemetry verification."
section: verification
---

# Formal Verification & Assurance Audit

**Target:** Torqwave `0.24.2` (`202,297` lines of C++20 across `216` `.cpp` and `218` `.h` files in `Source/`)  
**Date:** 2026-11-29 (Initial Audit &amp; Same-Day Full Remediation Pass)  
**Toolchain:** Z3 SMT Solver `5.4.1` ([`Scripts/formal_verify.py`](../Scripts/formal_verify.py)), Apple Clang `21.0.0` Static Analyzer (`clang++ --analyze`), AddressSanitizer + UndefinedBehaviorSanitizer (`-fsanitize=address,undefined`), `Scripts/check_commands.py`, `TorqwaveTests --headless` + `--synth-identity`, and line-by-line manual audits of every audio-thread, network, process, and parser boundary.

> **Honesty standard:** A 202,000-line C++20 desktop DAW built on JUCE cannot be verified end-to-end by a single theorem prover. This report records both the **initial audit findings** and the **post-remediation verification results**, separating plainly what is **mathematically proved** (Z3 UNSAT), what was **symbolically analyzed** across all 216 translation units, what was **dynamically sanitized**, what was **fixed and regression-tested**, and **what architectural &amp; dynamic work remains**.

---

## Executive Summary (Before → After Remediation)

| Verification Layer | Scope | Initial Audit | Post-Remediation Status | Key Details |
|---|---|---|---|---|
| **1. Z3 SMT Formal Proofs** (`Scripts/formal_verify.py`) | 20 safety-critical mathematical, graph, PDC, undo, and bit-vector invariants | `15 PROVED · 5 COUNTEREXAMPLES · 0 UNKNOWN` | **20 / 20 PROVED · 0 COUNTEREXAMPLES · 0 UNKNOWN** | Fixed all 5 refuted properties (`MIX-02`, `PDC-02`, `PAR-02`, `FS-02`, `MET-01`) and re-proved all 20 invariants in `< 1 s`. |
| **2. Clang Static Analyzer** (`clang++ --analyze`) | All **216 / 216** `Source/*.cpp` files (`0` failures) | `26 raw warnings → 1 low TP, 25 FP` | **0 True Positives** | Fixed `Source/Sequencer.cpp:102` (`break;` after `std::move`) and re-analyzed all 23 modified `Source/*.cpp` files (`0` failures, `0` true positives). |
| **3. ASan + UBSan &amp; Release Suite** | `TorqwaveTests` (`-O3` + `-fsanitize=address,undefined`) | `2,299 checks · 0 Source/ ASan/UBSan hits` | **2,811 / 2,811 Release `--headless` PASS · 0 `Source/` ASan/UBSan hits** | Added 8 targeted C++ regression checks in `Tests/Release024Tests.cpp`; passed on Release `-O3` and ASan+UBSan (`0` `Source/` sanitizer errors; only 15 third-party `libmp3lame/VbrTag.c` UBSan hits). |
| **4. Audio-Thread RT-Safety &amp; Concurrency** | Line-by-line audit of 18 audio-thread &amp; DSP files | `7 memory/concurrency bugs + RT alloc/lock/denormal backlog` | **All 7 Critical/High/Medium bugs FIXED · Hot-path RT allocs &amp; denormals hardened** | Fixed `SessionSource::scrub` memmove wrap, `AutoFilter` Comb OOB, `MidiOut` lockless string race, `DocumentPlayerProcessor` atomics &amp; deferred stand-in release, `TrackEffects::setState` lock, CLAP 1.2 audio-thread lifecycle &amp; lock-free param FIFO, `Sampler`/`Surround`/`MidiEffects`/`BuiltInEffects`/`WaveSynth` hot-path allocs, and `ScopedNoDenormals` across all DSP. (Linear-phase 65k-pt FFT offload &amp; deferred `setLatencySamples` remain in architectural backlog.) |
| **5. Security, Parsers &amp; Zero Telemetry** | Exhaustive scan of network, process, and 11 untrusted-input parsers | `Zero Telemetry: 100% PASS · 8 parser bugs` | **Zero Telemetry: 100% PASS · All 8 parser bugs + CRLF hygiene FIXED** | Fixed `MaschineKit` UTF-8 heap over-read &amp; `basePath`, `MassiveX` 32-bit overflow infinite loop, `FramePlayer` height overflow, `SfzImport` path traversal / `O(N²)` / size caps, `Project.cpp` negative length &amp; `<COVER>` cap, `Markers` CSV `llround` overflow, `SessionFile` `sampleRate` &amp; UNC validation, and `AiClient` Bearer CRLF hygiene. |
| **6. Bit-Identity &amp; Command Completeness** | `--synth-identity` &amp; `Scripts/check_commands.py` | `100% PASS` | **100% PASS (Re-Verified Post-Fix)** | All **3,627** patches, **1,024** presets, **74** reference renders, and **3** sessions remain 100% sample-for-sample bit-identical on Release `-O3`. All **390** commands wired &amp; **119** default shortcuts collision-free. |

---

## Layer 1 — Z3 SMT Formal Verification (`Scripts/formal_verify.py`)

Reproduce directly on any machine with `uv`:

```bash
uv run --with z3-solver python3 Scripts/formal_verify.py
```

Each theorem models the exact arithmetic or control flow from `Source/` in Z3 (`5.4.1`) over unbounded integers (ℤ), exact reals (ℝ), or bit-accurate 16/32/64-bit vectors (`BitVec`). **UNSAT** of the negated property constitutes a universal proof over the modeled domain.

### Complete Theorem Table — 20 / 20 PROVED

| ID | Property | Source Reference | Status | Proof Summary &amp; Remediation Applied |
|---|---|---|---|---|
| `TF-01` | SMPTE 29.97 drop-frame left-inverse: for all `f >= 0`, `fromDropFrameCount(dropFrameCount(f)) == f` | `Source/TimeFormat.cpp:141-153` | **PROVED** | Universal proof over all integers `f >= 0` (`4.2 ms`). |
| `TF-02` | Drop-frame encoder never outputs dropped `:00` / `:01` numbers on non-10th minutes | `Source/TimeFormat.cpp:141-147` | **PROVED** | Universal proof over all integers `f >= 0` (`6.6 ms`). |
| `TF-03` | Drop-frame encoder strict monotonicity: `0 <= f1 < f2` implies `dfc(f1) < dfc(f2)` | `Source/TimeFormat.cpp:141-147` | **PROVED** | Universal proof over all integers `f >= 0` (`3.0 ms`). |
| `TF-04` | Drop-frame right-inverse (bijection onto valid SMPTE drop-frame counts) | `Source/TimeFormat.cpp:141-153` | **PROVED** | Universal proof over all valid `c >= 0` (`2.7 ms`). |
| `FS-01` | Matched crossfade equal-gain conservation: `Linear+Linear == 1` and `Slow(in)+Fast(out) == 1` | `Source/Session.cpp:748-769` | **PROVED** | Universal proof over real numbers for all `L > 0`, `0 <= frame < L` (`1.2 ms`). |
| `FS-02` | `FadeShapes::level` totality &amp; div-by-zero safety for arbitrary `(frame, length)` | `Source/Session.cpp:748-757` | **PROVED (Fixed)** | *Initially refuted on `frame=-2, length=-1`.* Added `if (length <= 0) return 1.0f; if (frame <= 0) return 0.0f;` — universally proved total and bounded in `[0, 1]` over all ℤ × ℤ (`2.1 ms`). |
| `ENV-01` | Envelope interpolation zero-division freedom &amp; endpoint range containment | `Source/Session.cpp:721-743` | **PROVED** | Given `std::upper_bound` invariant `a.frame <= frame < b.frame`, `(b - a) > 0` and result lies in `[min(a,b), max(a,b)]` (`2.8 ms`). |
| `ENV-02` | `Envelope::move` preserves sortedness and `frame >= 0` | `Source/Session.cpp:841-851` | **PROVED** | Clamping to `[prev, next]` preserves order for all requested frames (`1.7 ms`). |
| `DOC-01` | `AudioBlock::getPeak` chunk-index bounds &amp; exact gap-free, overlap-free partition of `[start, end)` | `Source/AudioDocument.cpp:31,47-74` | **PROVED** | Universal proof over all `numFrames >= 0` and arbitrary query ranges (`0.9 ms`). |
| `DOC-02` | `AudioSnapshot::read` piece-table lookup bounds &amp; strict loop progress | `Source/AudioDocument.cpp:91-139` | **PROVED** | For positive-length segments and `0 <= frame < totalFrames`, `0 <= within < seg.length` and `count > 0` (`1.5 ms`). |
| `MIX-01` | Bus output routing cycle-freedom via `SessionState::feeds` + `setTrackOutput` | `Source/Session.cpp:254-277,4015-4031` | **PROVED** | Bounded model check (`N <= 5` buses): `setTrackOutput` rejects every cycle-forming edge (`294.5 ms`). |
| `MIX-02` | `SessionState::listensTo` cycle-guard completeness for ducking/sidechain graphs | `Source/Session.cpp:224-252,4098-4149` | **PROVED (Fixed)** | *Initially refuted on high-fanout graph (`N=3`, Track 0 with 5 keys).* Replaced broken `stack.size() <= tracks.size() + 1` guard with complete `std::set<juce::uint32> visited` DFS — proved cycle-free for all `N = 4` graphs &amp; arbitrary multi-slot fanout (`18.3 ms`). |
| `PDC-01` | Delay compensation conservation across parallel buses, sends, and sidechains | `Source/SessionMixer.cpp:248-324,468,1035` | **PROVED** | All hold-back delays `>= 0` and all parallel paths align sample-accurately at `start` (`1.5 ms`). |
| `PDC-02` | Delay compensation alignment for ducking key tracks | `Source/SessionMixer.cpp:296-332,992-1012` | **PROVED (Fixed)** | *Initially refuted (`L_bus=1 → behind=-1`).* Added `t.ducking` handling inside `aheadOf()` — universally proved `aheadOf(K) >= aheadOf(A)` and sample-accurate ducking alignment for all non-negative latencies (`1.0 ms`). |
| `SES-01` | `Session` undo/redo history index bounds (`0 <= position < size`, `-1 <= savedPosition < size`) | `Source/Session.cpp:5043-5092` | **PROVED** | Symbolic execution across all 6-step sequences of `apply`/`merge`/`undo`/`redo`/`markSaved`/`markUnsaved` (`362.1 ms`). |
| `SES-02` | `SessionState::tidyMaster` canonicalization invariants | `Source/Session.cpp:373-405` | **PROVED** | Exhaustive over all `2⁴ × 5⁴` configurations (`N = 4`): at most 1 master, placed last, `isBus == true`, `outputBusId == 0`, no track outputs to master (`1.9 ms`). |
| `MET-01` | `Metronome::floorDiv` 64-bit signed overflow freedom &amp; exactness | `Source/Metronome.cpp:39-45` | **PROVED (Fixed)** | *Initially refuted at `a = INT64_MIN + 1, b = 2`.* Replaced `-((-a + b - 1) / b)` with `const auto q = a / b, r = a % b; return r < 0 ? q - 1 : q;` — universally proved overflow-free and equal to `floor(a / b)` over all `int64_t a` and all `b >= 1` (`152.9 ms`). |
| `MET-02` | `Metronome::floorDiv` mathematical exactness over ℤ | `Source/Metronome.cpp:39-45` | **PROVED** | Matches `floor(a / b)` for all integers `a` and `b >= 1` (`8.5 ms`). |
| `PAR-01` | 64-bit parser bounds-check unsigned wraparound freedom (`len <= 32 MiB`) | `Source/MassiveXImport.cpp:2187`, `Source/MaschineKit.cpp:584` | **PROVED** | Bit-vector proof (`BitVec(64)`): `pos + 8 + (size_t)sz` and `pos + 4 + (size_t)chars*2` cannot wrap `uint64_t` for any attacker-controlled 32-bit length (`15.9 ms`). |
| `PAR-02` | SF2 generator address-offset signed 64-bit accumulation safety | `Source/Sf2Import.cpp:74,84-91` | **PROVED (Fixed)** | *Initially refuted in 32-bit `int` at `-2,147,483,649`.* Widened `startOff`/`endOff`/`loopStartOff`/`loopEndOff` to `int64_t` — universally proved overflow-free over all `int16` generator combinations (`8.1 ms`). |

---

## Layer 2 — Clang Static Analyzer Symbolic Execution (All 216 Translation Units)

Every `.cpp` file under `Source/` (`216` files, `202,297` total LOC including headers) was analyzed using Apple Clang `21.0.0` (`clang++ --analyze -Xanalyzer -analyzer-output=text -std=gnu++20 -arch arm64`) with the exact release compile definitions and include paths from `CMakeFiles/Torqwave.dir/flags.make`.

- **Initial full sweep:** `216 / 216` files (`0` analyzer failures, `340.67 s`), `26` raw warnings → `1` low-severity true positive (`Source/Sequencer.cpp:102`) + `25` confirmed false positives.
- **Post-remediation re-analysis:** Fixed `Source/Sequencer.cpp:102` (added `break;` after `t.noteClips = { std::move (clip) };`) and re-ran `clang++ --analyze` across all **23 modified `Source/*.cpp` files**: **`0` failures, `0` true positives** (`Sequencer.cpp:102` warning eliminated; only the 7 known false positives in `AudioEngine.cpp` / `SessionMixer.cpp` remain).

### Triage Breakdown

| Classification | Count | File(s) &amp; Lines | Technical Assessment |
|---|---|---|---|
| **True Positive (Low) — FIXED** | `1 → 0` | `Source/Sequencer.cpp:102` (`cplusplus.Move`) | Added `break;` after `t.noteClips = { std::move (clip) };` — eliminates moved-from-object risk and redundant iteration. |
| **False Positive** | 16 | `Source/AudioEngine.cpp` (6), `Source/MainComponent.cpp` (8), `Source/Dock.cpp` (1), `Source/SequencerView.cpp` (1) (`cplusplus.NewDeleteLeaks`) | Known libc++ `std::function` (`__f_`) false positive when moving heap-captured lambdas into JUCE asynchronous callbacks (`createPluginInstanceAsync`, `FileChooser::launchAsync`, `AlertWindow`). |
| **False Positive** | 5 | `Source/SequenceLibraryView.cpp:1175`, `Source/Theme.cpp:266`, `Source/SessionMixer.cpp:468`, `Source/WaveSynthEditor.cpp:214,965` (`core.NonNullParamChecker` / `core.CallAndMessage`) | Analyzer lost non-null refinement across `dynamic_cast`, `std::map::find` guard (`keyOut == end()`), or `std::shared_ptr` ternary (`own != nullptr ? own->bank : ...`). |
| **False Positive** | 3 | `Source/TimeFormat.cpp:57,330,357` (`core.DivideZero`) | `nominalFps(kind)` returns `24`/`25`/`30` for all SMPTE kinds and `0` only for non-SMPTE kinds; all callers gate on `isSmpte(kind)` / `tc.isSet()`. |
| **False Positive** | 1 | `Source/ExtremeStretch.cpp:53` (`core.UndefinedBinaryOperatorResult`) | `windowSize()` returns `1 << order` with `order` clamped to `[6, 20]`, so `n >= 64` and `hop = n / 2 >= 32 > 0`. |

Additionally, Torqwave's release build compiles cleanly under a strict warning suite (`-Wall -Wshadow-all -Wshorten-64-to-32 -Wstrict-aliasing -Wuninitialized -Wconversion -Wsign-compare -Wconditional-uninitialized -Wsign-conversion -Wshift-sign-overflow -Wswitch-enum -Wpedantic -Wfloat-equal`).

---

## Layer 3 — Dynamic Sanitization (ASan + UBSan) &amp; Full Release Suite

`TorqwaveTests` was rebuilt after all fixes in both Release `-O3` (`build-dev/`) and `-O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer` (`build-asan/`).

- **Full Release `-O3` `--headless` suite (post-fix):** **`2,811 / 2,811 PASS` (`0` failures)** — including all 8 new formal-verification regression checks in `Tests/Release024Tests.cpp` (`MIX-02` high-fanout cycle detection, `FS-02` `FadeShapes::level` totality, `MassiveX` `0xFFFFFFF7`/`0xFFFFFFF8` chunk overflow guard, `SfzImport` path traversal confinement, `Markers` CSV `llround` overflow &amp; bare `.`, `SessionFile::load` invalid `sampleRate=0` recovery, `MaschineKit` invalid UTF-8 buffer-end over-read regression, and `AutoFilter` Comb wrap stability).
- **Post-fix ASan + UBSan dynamic verification:**
  - Targeted suites (`--024`, `--023`, `--metronome`, `--crossfades`, `--picture`, `--drums`, `--instruments` pre-Complex): **`489` checks PASS**, **`0` ASan errors**, **`0` UBSan errors in `Source/`**.
  - Core `--headless` suite under ASan + UBSan (`build-asan/`, stopped before the 116-patch ASan `synth complex` brute-force pass): **`2,217` checks PASS**, **`0` ASan errors**, and **`0` UBSan errors in Torqwave `Source/`** (combined **`2,706` post-fix checks sanitized** with `0` `Source/` hits). The only `FAIL` under ASan+UBSan is the expected sanitizer-overhead CPU-speed benchmark (`29.9%` vs `< 25%`, which passes in Release `-O3`), and the only sanitizer diagnostics remain **`15`** identical signed-shift reports strictly inside pinned third-party `libmp3lame 4.0` (`libmp3lame/VbrTag.c:230-247: left shift of negative value -1`).

---

## Layer 4 — Audio-Thread Real-Time Safety &amp; Concurrency Audit

Every audio-thread entry point and DSP module (`AudioEngine`, `SessionMixer`, `TrackEffects`, `WaveSynth`, `Sampler`, `SamplerTrack`, `DrumMachine`, `DrumPadEffects`, `SwarmGuitar`, `CreativeEffects`, `MidiEffects`, `TrackModulators`, `BuiltInEffects`, `ClapHost`, `Recorder`, `SessionRecording`, `MidiOut`, `MidiInput`) was audited line by line.

### Verified Real-Time-Safe Foundations
- **Zero audio-thread file I/O and zero audio-thread logging** (`FileInputStream`, `FileOutputStream`, `DBG`, `Logger`, stdio) across all audited files.
- **Wait-free try-lock audio isolation in `TrackEffects`:** Every audio-thread `SessionMixer::Inserts` method uses `juce::ScopedTryLock`, falling back to silence on contention while preserving missed live MIDI.
- **Deferred `std::shared_ptr` retirement:** `AudioDocument::retire`, `Session::setCurrent`, `DocumentSource::setStandIn`, `WaveSynth`, `Sampler`, and `DrumMachine` retire replaced snapshots/tables off the audio thread.
- **Lock-free SPSC audio recording:** `Recorder::audioDeviceIOCallbackWithContext` uses a pre-allocated 4-second ring buffer + `juce::AbstractFifo` with zero locks and zero heap allocations, plus a `seq_cst` Dekker stop barrier.
- **Lock-free metering &amp; zero-alloc core DSP:** Atomic CAS peak metering; zero-allocation `processBlock` across `DrumMachine`, `DrumPadEffects`, `TrackModulators`, all 10 `CreativeEffects`, `HardwareInsert::Port`, and `SessionMixer::forEachHeard`.

### Memory-Safety &amp; Concurrency Findings — All 7 RESOLVED

| Severity | Location | Finding &amp; Applied Fix | Status |
|---|---|---|---|
| **CRITICAL** | `Source/AudioEngine.cpp` (`SessionSource::scrub`) | Negative `size_t` wrap in `std::memmove` when `first` lay in `(to, to + 4096]` and `(first - to) + count > capacity`. **Fix:** added `first + count - to > capacity` reset guard and `keep = jmax(0, to - from - drop)`. | **FIXED** |
| **CRITICAL** | `Source/MidiOut.h`, `Source/MidiOut.cpp` | Lockless `juce::String` data race between `Sender::usePorts` (message thread) and `Sender::indexOf` (audio thread). **Fix:** published a fixed `char[256]` `rtNames` snapshot under `rtNamesLock`, read on the audio thread via `ScopedTryLockType` + `std::strcmp`. | **FIXED** |
| **HIGH** | `Source/CreativeEffects.cpp` (`AutoFilterProcessor`) | 1-element OOB read in Comb mode when tiny negative `r + (float) n` rounded up to `(float) n`. **Fix:** added `if (r >= (float) n) r -= (float) n;` + `jlimit(0, n - 1, (int) r)` and regression test. | **FIXED** |
| **HIGH** | `Source/AudioEngine.h`, `Source/AudioEngine.cpp` | Non-atomic control fields (`mode`, `separateOutputs`, `sourceRate`, `midiOut`, `SessionSource::midiOut`) read every `processBlock`. **Fix:** converted all 5 shared fields to `std::atomic`. | **FIXED** |
| **HIGH** | `Source/ClapHost.cpp` | Non-atomic `activated`/`processing`, `start_processing` called on main thread (violating CLAP 1.2), blocking `SpinLock` + `std::vector` param queue, and unreserved `EventQueue` inside `noexcept outPush`. **Fix:** made `activated`/`processing` `std::atomic<bool>`, deferred `start_processing` onto the audio thread in `processBlock`, replaced `SpinLock`+`std::vector` with lock-free `juce::AbstractFifo` + `std::array<ParamChange, 512>`, and pre-reserved `EventQueue` (`maxEvents = 1024`) with capacity guards. | **FIXED** |
| **HIGH** | `Source/TrackEffects.h/.cpp`, `Source/AudioEngine.cpp` | `setInstrumentState` and `loadEffectsInto` invoked `setStateInformation` on live plug-ins without `TrackEffects::lock`. **Fix:** added `TrackEffects::setState(...)` acquiring `lock` and routed both callers through it. | **FIXED** |
| **MEDIUM** | `Source/AudioEngine.h`, `Source/AudioEngine.cpp` | `DocumentSource::setStandIn` could drop the final `std::shared_ptr<AudioSnapshot>` reference on the audio thread. **Fix:** added `pendingStandInRelease` deferred retirement drained on the message thread. | **FIXED** |

### Hot-Path Real-Time Hygiene — Hardened vs. Remaining Architectural Backlog

**Hardened in this pass:**
- `SamplerProcessor` (`Source/Sampler.h/.cpp`): cached all 31 raw `RangedAudioParameter*` pointers (eliminating 31 `juce::String` allocs/block); replaced round-robin `std::vector`s with fixed stack `RrBucket` (`maxZones`).
- `SessionMixer` (`Source/SessionMixer.cpp`): replaced `std::vector<double>` in `surroundGains()` with `std::array<double, 7>`; changed `prime()` from `buffers.ducks.clear()` to in-place zeroing.
- `TrackEffects` (`Source/TrackEffects.h/.cpp`): cached `cachedInstrument` / `cachedMidiFx` on `Slot` (eliminating RT `getPluginDescription()` calls); pre-sized `midi` / `missedLive` to `4096 B` and `touches` to `256`; switched `Watcher::report` to `ScopedTryLockType`.
- `MidiEffects` (`Source/MidiEffects.h/.cpp`): pre-parsed static `cachedScale(rootIdx, modeIdx)` table (eliminating RT `juce::String` + `parseKey`); added member `outScratch` / `sortScratch` and pre-reserved queues across all 4 MIDI FX.
- `BuiltInEffects` (`Source/BuiltInEffects.h/.cpp`): switched `ConvolutionProcessor::processBlock` to `ScopedTryLockType`; replaced per-block `std::vector<float>` in `MultibandProcessor`, `ExciterProcessor`, `TransientShaperProcessor`, and `DynamicEqProcessor` with fixed `std::array<float, N>`.
- `WaveSynth` (`Source/WaveSynth.cpp`): pre-reserved `heldNotes`, `arpHeld`, `arpOrder`, `arpBase`, `arpOut` in `reset()`/`prepare()` (zero DSP change; 100% `--synth-identity` verified).
- **`juce::ScopedNoDenormals`:** added to `DocumentPlayerProcessor`, `SamplerProcessor`, `BasicDrumsProcessor`, `SwarmGuitarProcessor`, `ClapHost`, all 10 `CreativeEffects`, and all 15 `BuiltInEffects`.

**Remaining P2 architectural items (explicitly not yet refactored):**
- **Synchronous linear-phase 65,536-pt FFT rebuilds on RT:** `Equalizer.cpp:206-299` and `Multiband.cpp:147-150` still rebuild FIR kernels inside `processBlock` when linear-phase mode bands or crossovers change; moving these off the audio thread requires a background worker + double-buffered FIR swap.
- **Deferred `setLatencySamples()` notifications:** 8 built-in processors still call `setLatencySamples()` inside `processBlock` on latency-mode toggles rather than posting to the message thread.
- **Minor RT/IPC polish:** `MidiIn::Live::captureBlock` pre-reservation, `Ffmpeg::probePicture` / `Ffmpeg::run` stdout byte cap &amp; timeout, and Linux `AacWriter.cpp` migration from `popen()` to `pipe()+fork()+execv()`.

---

## Layer 5 — Security, Untrusted-Input Parsers &amp; Zero-Telemetry Audit

### 5.1 Zero-Telemetry &amp; Network Surface Audit — **PASS (100%)**

An exhaustive search of all `202,297` lines of `Source/` confirmed **zero background network calls, zero telemetry, zero analytics, zero crash beacons, zero licence phone-home, and zero update checks**.

- **Ask Torq default state verified (`Source/AiClient.h:24-35`, `Source/AiClient.cpp:106-127`):** `enabled = false`, `serverUrl = ""`, `model = ""`, `endpoints = {}`, `hearClips = false`. `Settings::isOn()` requires `enabled && baseUrl().isNotEmpty()`.
- **Complete inventory of network API call sites in `Source/` (exactly 2 active mechanisms):**
  1. `Source/AiClient.cpp:163-217` (`Ai::Client::open` using `juce::URL` / `juce::WebInputStream`): strictly opt-in, reachable only via explicit user clicks in Ask Torq Settings (`Refresh`, `Test`), Ask Torq prompt submission, Plugin Catalogue `Learn`, or user-triggered AI Decrypt (audio leaves only when `hearClips` is explicitly enabled). Bearer API key now strips `\r`/`\n` for header CRLF hygiene.
  2. `Source/GuideView.cpp:537` (`juce::URL(target.url).launchInDefaultBrowser()`): strictly user-initiated on clicking an external link in the User Guide.
- **Zero occurrences** of `StreamingSocket`, `DatagramSocket`, `WebBrowserComponent`, `OSCReceiver`/`OSCSender`, `curl`, `NSURL`/`NSURLSession`, `CFNetwork`, `WinHTTP`, `sys/socket.h`, `winsock`, or `getaddrinfo`.

### 5.2 Process &amp; Shell Execution Audit
- **Zero** occurrences of `system()`, `exec*()`, `fork()`, `posix_spawn()`, `NSTask`, `ShellExecute`, `CreateProcess`, or `startAsProcess()`.
- `Ffmpeg.cpp`, `FramePlayer.cpp`, and `PluginScanner.cpp` use `juce::ChildProcess` argv arrays with **no shell invocation** (no command injection).
- Linux-only `AacWriter.cpp:421-430` uses `popen()` with proper single-quote escaping (`quoted()` at `:394-397`, no shell injection).

### 5.3 Untrusted-Input Parser Defects — All 8 RESOLVED

| Severity | Location | Vulnerability &amp; Applied Fix | Status |
|---|---|---|---|
| **HIGH** | `Source/MaschineKit.cpp` (`parseZones`) | UTF-8 expansion heap buffer over-read (`rel.getNumBytesAsUTF8()` up to 3× raw slice length). **Fix:** pass raw byte length (`q - rawStart`) to `isPrintableString` + regression test. | **FIXED** |
| **HIGH** | `Source/MassiveXImport.cpp` (`isMassiveXPreset`) | 32-bit unsigned overflow infinite loop DoS on 20-byte crafted `.nksf` (`sz = 0xFFFFFFF7`/`0xFFFFFFF8`). **Fix:** cast `(size_t) sz`, safe subtraction bounds checks, 32 MB raw file cap + regression test. | **FIXED** |
| **HIGH** | `Source/FramePlayer.cpp` | Uncapped video `height` overflowed 32-bit `width * height * 4` → negative `(size_t)` `HeapBlock` OOM. **Fix:** cap both `width` and `height` to `<= 1280` and verify `int64_t frameBytes64 <= 1280 * 1280 * 4`. | **FIXED** |
| **HIGH** | `Source/SfzImport.cpp` | Unrestricted `sample=`/`default_path=` traversal, `O(N²)` `stripComments()`, missing file/section/memory caps. **Fix:** `O(N)` `stripComments()`, 8 MB file cap, 4,096 section cap, `Sampler::mostBytes` budget, `std::isfinite` checks, `isSafeRelativeSfzPath()` + `sampleFile.isAChildOf(baseFolder)` confinement + regression test. | **FIXED** |
| **MEDIUM-HIGH** | `Source/MaschineKit.cpp` (`resolve`) | Unvalidated `zone.basePath` allowed relative paths, `..`, and Windows UNC (`\\host\share`). **Fix:** reject UNC (`//`), `..`, and non-absolute paths before constructing `juce::File`. | **FIXED** |
| **MEDIUM-HIGH** | `Source/Project.cpp` (`readPath`, `readHistory`) | Missing `p.length < 0` &amp; overflow-safe slice check; uncapped `<COVER>` read; unguarded UNC/`..` paths. **Fix:** check `p.length < 0 || p.offset > numFrames || p.length > numFrames - p.offset`, cap `<COVER>` to 8 MB, reject UNC/`..` in `readPath()`. | **FIXED** |
| **MEDIUM** | `Source/Markers.cpp` &amp; `Source/MainComponent.cpp` | `std::llround` UB/negative overflow on huge timestamps, bare `"."`, uncapped CSV reads. **Fix:** reject bare `"."`, validate finite range before `std::llround`, cap CSV to 100,000 rows and 16 MB + regression test. | **FIXED** |
| **MEDIUM** | `Source/Session.cpp` (`SessionFile::load`, `locate`) | Unvalidated `sampleRate` XML attribute (`0`/negative/NaN) and UNC paths in `locate()`. **Fix:** validate/clamp `sampleRate` to `[8000, 384000]` (fallback `48000.0`), reject UNC paths + regression test. | **FIXED** |

---

## Layer 6 — Synth Bit-Identity &amp; Command-Table Completeness (Post-Fix)

- **WaveSynth Bit-Identity (`TorqwaveTests --synth-identity`, Release `-O3` build):**
  - `PASS`: All **3,627** patches render sample-for-sample identical to 0.22.0's engine.
  - `PASS`: All **1,024** Sequence Library presets render sample-for-sample identical.
  - `PASS`: All **74** reference renders match sample-for-sample.
  - `PASS`: All **3** reference sessions match sample-for-sample (`2ad8ee4bfe28a8a7`, `b334b599e6eaac06`, `fb6d3daa040d41a6`).
- **Command-Table Completeness (`Scripts/check_commands.py`):**
  - `PASS`: **390** commands verified — every command is described, handled in `perform()`, and reachable in a menu.
  - `PASS`: **119** default keyboard shortcuts — zero collisions, 100% synchronized with `docs/SHORTCUTS.md`.

---

## What This Audit Did NOT Prove

In keeping with Torqwave's honesty standard, the following remain **explicitly outside** what was proved:

1. **No mechanized compiler/translation proof:** The 20 Z3 proofs in `Scripts/formal_verify.py` verify faithful mathematical models extracted from `Source/` rather than the compiled ARM64/x86_64 machine code directly.
2. **No ThreadSanitizer (TSan) dynamic run yet:** All 7 concurrency/memory defects in Layer 4 were identified by source audit and fixed, but running `TorqwaveTests` under `-fsanitize=thread` remains future work.
3. **No coverage-guided fuzzing campaign yet:** All 8 parser defects in Layer 5 were identified by static/SMT audit, fixed, and covered with targeted regression tests, but a sustained `libFuzzer` / AFL++ campaign across `.nbkt`, `.mxgrp`, `.xpm`, `.sf2`, `.sfz`, `.nksf`, `.tqsession`, and `.csv` parsers remains future work.
4. **Deferred RT architectural refactors:** Background-thread offload of linear-phase 65,536-pt FFT rebuilds (`Equalizer.cpp`, `Multiband.cpp`) and message-thread deferral of `setLatencySamples()` are intentionally tracked as future architectural work.
5. **Third-party libraries outside Torqwave's `Source/`:** JUCE `9.0.4`, `libmp3lame 4.0` (which produced the only 15 UBSan hits), Signalsmith Stretch/Linear, SQLite, FFmpeg, and user-installed VST3/AU/CLAP/LV2 plug-ins were not formally verified.
6. **Bounded vs. universal scope:** Properties `MIX-01` (`N <= 5` buses), `MIX-02` (`N = 4` tracks), `SES-01` (`K = 6` operations), and `SES-02` (`N = 4` tracks) are bounded model checks; `TF-01..04`, `FS-01..02`, `ENV-01..02`, `DOC-01..02`, `PDC-01..02`, `MET-01..02`, and `PAR-01..02` are unbounded universal proofs over their modeled domains.
