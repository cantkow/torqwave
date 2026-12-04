---
layout: default
title: "Parser Fuzzing Process, Live Results & Remediation Log"
description: "Extensive engineering documentation of Torqwave and TorqCore's continuous coverage-guided ASan+UBSan fuzzing harness, campaign telemetry, and detailed root-cause remediations."
section: fuzzing
wide: true
---

# Parser Fuzzing: Process, Results & Remediations

Torqwave **0.25.0** replaced all 13 JUCE framework modules with **TorqCore**, our clean-room C++20 runtime. Because TorqCore implements its own audio codecs, archive/image/font/text parsers, and third-party instrument importers from scratch, every untrusted file a user drops onto Torqwave crosses custom C++ parsing code.

To harden those parsers systematically rather than waiting for user crashes, Torqwave runs a **continuous, coverage-guided AddressSanitizer (ASan) + UndefinedBehaviorSanitizer (UBSan) fuzzing harness** across all binary and text parsers. This page documents our complete fuzzing architecture, the triage and remediation workflow, live campaign telemetry, and an auditable root-cause ledger of every issue discovered and fixed.

<!-- fuzz-kpi:start -->
<div class="numbers">
  <div><b>10</b><span>coverage-guided ASan + UBSan parser fuzz targets</span></div>
  <div><b>32.87B+</b><span>cumulative fuzz executions across Campaigns #1-#5</span></div>
  <div><b>12 / 12</b><span>memory-safety, UB, and DoS bugs remediated (0 open findings)</span></div>
  <div><b>169 / 169</b><span>crash, hang, and slow-unit artifacts replayed cleanly after fixes</span></div>
</div>
<!-- fuzz-kpi:end -->

---

## 1. Why Fuzzing Matters After Removing JUCE

Standard unit tests verify that *valid* files decode accurately and that a handful of hand-written negative cases fail gracefully. They rarely stumble into the subtle arithmetic, bounds, and state-machine corners triggered by corrupted, truncated, or adversarially crafted files:

- A WAV header claiming `blockAlign = 1` on a 16-bit stereo file (causing sample reads to run past the heap allocation).
- A truncated XML opening tag ending in trailing whitespace right at EOF.
- A TrueType glyph whose contour endpoint array (`endPtsOfContours`) is non-monotonic.
- A 98-byte WAV metadata block claiming `NumCuePoints=18000` (triggering cubic-time `O(N^3)` name generation).
- A FLAC Rice residual equal to `0xffffffff` whose zigzag unfold attempts to negate signed `INT32_MIN`.
- A 791-byte JPEG header declaring `32520 x 16392` pixels (allocating 2.13 GB before decoding a single block).

Every single example above was caught automatically by Torqwave's fuzzing suite within minutes to hours of launching it.

---

## 2. Fuzzing Harness Architecture (`Fuzz/`)

The fuzzing suite is strictly opt-in (`-DTORQWAVE_BUILD_FUZZERS=ON`), adding zero runtime overhead or binary size to release builds while instrumenting `TorqCore` and `TorqwaveLib` directly when enabled.

### 2.1 Dual-Engine Design (Linux `libFuzzer` + macOS Native `trace-pc-guard`)

Every fuzz target exports the standard LLVM entry point:

```cpp
extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size);
```

`Fuzz/CMakeLists.txt` and `Scripts/fuzz.sh` automatically choose the best engine for the host compiler:

1. **LLVM `libFuzzer` mode (`-fsanitize=fuzzer,address,undefined`):** Auto-selected on Linux (`clang++`) and on macOS when Homebrew LLVM is installed. Uses LLVM's full in-process coverage-guided engine directly.
2. **macOS Apple Clang coverage-guided standalone mode (`Fuzz/StandaloneFuzzMain.cpp`):** Apple's bundled Xcode Clang omits `libclang_rt.fuzzer_osx.a`, *but* natively supports `-fsanitize-coverage=trace-pc-guard` alongside `-fsanitize=address,undefined`. Our standalone driver implements `__sanitizer_cov_trace_pc_guard_init` and `__sanitizer_cov_trace_pc_guard` directly:
   - **Zero-overhead edge tracking:** Every basic-block edge in `TorqCore`, `TorqwaveLib`, and the fuzz target receives a unique guard ID; when an execution hits an uncovered guard, the guard is atomically cleared and `gRunNewEdges` increments.
   - **Evolutionary persistent corpus:** Whenever a mutated input discovers one or more new basic-block edges, it is added to the live in-memory corpus (capped at 4,096 items per target) and persisted to `build-fuzz/corpus/<target>/cov-<hash>.bin` so later campaigns start from the expanded frontier.
   - **Frontier-biased 11-operator `xoshiro256**` mutator:** Biases 25% of selections toward recently discovered corpus items and applies 1 to 8 chained mutations per iteration: single-bit flips, random byte overwrites, +/-17 arithmetic tweaks, interesting 8/16/32-bit little-endian and big-endian boundary integers (`-1`, `0`, `127`, `255`, `32767`, `65535`, `INT32_MIN`, `INT32_MAX`), slice erasure, random/repeating byte insertion, internal chunk duplication, intra-buffer overwrite, and cross-corpus splicing.
   - **5-second per-input hang watchdog (`SIGALRM`):** Arms `alarm(5)` before each invocation and disarms it immediately on return. Any infinite loop, quadratic/cubic blowup, or giant allocation bomb triggers `SIGALRM`, dumps the exact triggering bytes (`timeout-sig14.bin`), and exits cleanly.
   - **Signal-safe crash preservation:** Registers handlers for `SIGSEGV`, `SIGABRT`, `SIGBUS`, `SIGFPE`, and `SIGALRM` paired with `ASAN_OPTIONS=detect_leaks=0:abort_on_error=1:symbolize=1` and `UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1:abort_on_error=1`, ensuring both ASan and UBSan hits write exact binary reproducers before aborting.

### 2.2 Zero-Fixture Seed Synthesis (`Fuzz/SeedGenerator.cpp`)

Instead of committing opaque binary blobs to Git, `torqwave_fuzz_seeds` synthesizes valid minimal seed files for all 7 targets on demand using TorqCore and Torqwave's own encoders:
- **Audio:** 48 kHz stereo 16-bit sine waves encoded via `createWavCodec()`, `createAiffCodec()`, and `createFlacCodec()`, plus minimal OggS Vorbis framing.
- **Data:** `deflateZlib`, `ZipArchive::Builder`, `encodePng` (8x8 RGBA), `encodeJpeg` (8x8 YCbCr), XML, JSON, LV2 Turtle, and `MidiFile::writeToMemory`.
- **Fonts:** Minimal `sfnt` header plus a system `.ttf` when present on the host.
- **Importers & Markers:** `MaschineKit::write`, minimal RIFF/NIKS header, `BatteryKit::write` + `BatteryKit::pack`, `Sf2Import::writeMinimal`, SFZ text, `MpcKit::writeXml`, `MarkerEdits::toCsv`, cue metadata, and session XML.
- **ADM BWF Spatial:** Minimal 7.1.2 + object ADM BWF files written via `AdmBwf::StreamingWriter` across RIFF, RF64, and BW64 containers and both Dolby Atmos v1.1 and ITU-R BS.2076-3 profiles.

### 2.3 Continuous Parallel Supervisor (`Scripts/fuzz-overnight.sh`)

Long-running campaigns use `Scripts/fuzz-overnight.sh` (supporting `--hours N`, `--minutes N`, or `--forever`) under `caffeinate -i` on macOS:
- Runs all **7 fuzz targets concurrently** (1 dedicated CPU core per target) with independent seeds and shared persistent corpora.
- **Auto-restarts on crash or hang:** If a target trips ASan, UBSan, or the 5-second watchdog, the supervisor preserves the unique binary artifact and full symbolized stack trace log, records the signature, and immediately restarts that worker with a fresh seed (up to 30 hits per target so a single high-frequency bug never exhausts disk space while the other 6 targets keep fuzzing undisturbed).
- **Live Markdown telemetry:** Refreshes `build-fuzz/overnight-latest/SUMMARY.md` every 30 seconds with per-target runs, crashes/hangs, corpus growth, coverage edge counts, and deduplicated sanitizer signatures.

---

## 3. Target Attack-Surface Matrix

| Target | Source | Formats & Subsystems Exercised | Input Cap | Safety Checks Performed |
|---|---|---|---|---|
| `fuzz_audio_codecs` | `Fuzz/FuzzAudioCodecs.cpp` | Clean-room WAV/RF64/BWF, AIFF/AIFC, FLAC, and Ogg Vorbis (`TorqCore/src/audio/codecs/`) | 4 MB | Header parse (`openMemory`), start read (512 frames), mid-file seek read, negative offset (`-16`), and past-EOF read (`length + 16`) |
| `fuzz_data_formats` | `Fuzz/FuzzDataFormats.cpp` | Clean-room RFC 1951/1950 DEFLATE/zlib, PKZIP (`ZipArchive`), PNG, Baseline JPEG, XML 1.0, JSON, LV2 Turtle (`.ttl`), and Standard MIDI Files | 2 MB | Full parse/decode, bounded ZIP entry extraction (up to 4 entries <= 1 MB each), XML/JSON serialize round-trips, MIDI tick-to-second conversion |
| `fuzz_truetype` | `Fuzz/FuzzTrueType.cpp` | Clean-room TrueType `.ttf`/`.ttc` table & glyph parser (`TorqCore/src/graphics/TrueType.cpp`) | 4 MB | Font load, metrics, UTF-8 width measurement, ASCII + Unicode symbol `cmap` lookup, and `appendGlyphOutline` on simple & compound glyphs (`gid 0..15`) |
| `fuzz_ni_importers` | `Fuzz/FuzzNiImporters.cpp` | Clean-room NI Maschine (`.mxgrp`/`.mxsnd`), Massive X (`.nksf` RIFF/NIKS + MessagePack + zlib), Battery 4 (`.nbkt`/`.nbcl`), and FastLZ `unpack` | 2 MB | Full parse from memory, `isSafeRelativePath` traversal checks on every parsed zone, isolated from host sample libraries |
| `fuzz_sampler_importers` | `Fuzz/FuzzSamplerImporters.cpp` | Clean-room SoundFont 2 (`.sf2` RIFF `sfbk`), SFZ (`.sfz`), and Akai MPC (`.xpm` Drum & Keygroup XML) | 2 MB | Full parse into `Sampler::Zone` / `MpcKit::Program` structures with zero disk sample reads |
| `fuzz_markers_csv` | `Fuzz/FuzzMarkersCsv.cpp` | `MarkerEdits::fromCsv` (RFC 4180 CSV), `MarkerEdits::fromMetadata` (WAV cue/ltxt + AIFF MARK), and `torq::parseXML` | 1 MB | Full CSV parse + `toCsv` & `toMetadata` round-trip, arbitrary key/value cue metadata parsing, XML DOM parse + serialize |
| `fuzz_adm_bwf` | `Fuzz/FuzzAdmBwf.cpp` | Clean-room ADM BWF (`Source/AdmBwf.cpp`): RIFF/RF64/BW64, `<ds64>`, `<fmt >`, `<bext>`, `<dbmd>`, `<chna>`, `<axml>`, and ADM timecodes | 512 KB | Full validation across permissive, strict Dolby Atmos v1.1, and ITU-R BS.2076-3 profiles, plus direct `parseChna`, `validateDbmdChunk`, and `parseAdmTime` fuzzing |
| `fuzz_flp_import` | `Fuzz/FuzzFlpImport.cpp` | Clean-room FL Studio `.flp` binary & `.zip` project parser (`Source/FlpParser.cpp`, `Source/FlpImport.cpp`, `Source/FlpEffectMap.cpp`) | 512 KB | Full event-stream parsing, ZIP extraction bounds, Fruity Wrapper chunk decoding, and session conversion without reading host sample paths |
| `fuzz_dawproject` | `Fuzz/FuzzDawProject.cpp` | Clean-room DAWproject v1.0 `.dawproject` ZIP + `project.xml` / `metadata.xml` parser (`Source/DawProjectImport.cpp`) | 512 KB | Full archive extraction bounds, zip-slip protection, XML schema & routing cycle rejection, NaN/inf sanitization, and preset chunk bounds |
| `fuzz_session_patterns` | `Fuzz/FuzzSessionPatterns.cpp` | Standard MIDI Files (`.mid`), `SessionFile::readEnvelopes` XML, `SessionState` / `SessionPattern` / `SessionEdits`, and `SessionMixer::render` | 256 KB | Binary MIDI parsing, arbitrary XML envelope loading, pattern/routing/ducking/spatial mutations, and hostile multi-channel + loop-folded audio renders |

---

## 4. Live Campaign Telemetry & History

<!-- fuzz-live:start -->
*Last synced from live Campaign #5 telemetry: **2026-12-03 19:25** (**RUNNING**, 2 workers on macOS `arm64` + 2 workers on Linux `x86_64` LLVM `libFuzzer`, rotating across all 10 targets including `fuzz_dawproject`).*

### Active Campaign (#5: 10-Target Continuous Dual-Host macOS `arm64` + Linux `x86_64` Soak)

| Target | Status | macOS `arm64` Execs | Linux `x86_64` Execs | Combined Execs | macOS Speed | macOS Corpus | Findings (Open) |
|---|---|---:|---:|---:|---:|---:|---|
| `fuzz_audio_codecs` | **Running** | 1,716,305,664 | 354,633,053 | 2,070,938,717 | 37,814/s | 197 | **0** |
| `fuzz_data_formats` | **Running** | 11,693,149,696 | 707,891,725 | 12,401,041,421 | 246,710/s | 528 | **0** (**FUZZ-010** fixed & verified) |
| `fuzz_truetype` | **Running** | 56,976,128 | 116,444,935 | 173,421,063 | 1,181/s | 57 | **0** (**FUZZ-012** fixed & verified, 6/6 slow-units) |
| `fuzz_ni_importers` | **Running** | 235,408,128 | 357,216,082 | 592,624,210 | 4,481/s | 313 | **0** |
| `fuzz_sampler_importers` | **Running** | 268,923,904 | 30,792,561 | 299,716,465 | 5,852/s | 227 | **0** |
| `fuzz_markers_csv` | **Running** | 2,502,782,976 | 181,006,531 | 2,683,789,507 | 53,583/s | 203 | **0** (**FUZZ-011** fixed & verified) |
| `fuzz_adm_bwf` | **Running** | 55,051,264 | 64,623,463 | 119,674,727 | 1,204/s | 899 | **0** |
| `fuzz_flp_import` | **Running** | 6,369,024 | 10,682,793 | 17,051,817 | 120/s | 861 | **0** (**FUZZ-009** fixed & verified) |
| `fuzz_dawproject` | **Running** | rotating | 87,848+ | 87,848+ | live | seeded | **0** (added to 10-target rotation) |
| `fuzz_session_patterns` | **Running** | 353,423,360 | 365,534,441 | 718,957,801 | 7,184/s | 364 | **0** |

### Completed Campaign Ledger

| Campaign | Date | Platform & Mode | Total Executions | Findings & Outcome |
|---|---|---|---|---|
| **Campaign #5 (Live)** | 2026-12-02 to 2026-12-03 | macOS `arm64` (2 workers, `trace-pc-guard` ASan+UBSan) + Linux `x86_64` (2 workers, LLVM `libFuzzer` ASan+UBSan), all 10 targets rotating | 19.08B+ (19,077,303,576 so far) | 6 of 10 targets at **0** findings (`fuzz_audio_codecs`, `fuzz_ni_importers`, `fuzz_sampler_importers`, `fuzz_adm_bwf`, `fuzz_dawproject`, and `fuzz_session_patterns` at 718.9M+ execs). Surfaced 4 findings (**FUZZ-009** in `fuzz_flp_import`, **FUZZ-010** in `fuzz_data_formats`, **FUZZ-011** in `fuzz_markers_csv`, and **FUZZ-012** exponential compound-glyph DoS in `fuzz_truetype`); all 4 patched, all 104 saved crash/slow-unit artifacts replayed cleanly, and unit regression tests added. |
| **Smoke Run #1** | 2026-12-01 | macOS `arm64`, standalone ASan+UBSan (5s/target) | 3.16M+ (post-fix verification) | Discovered **FUZZ-001**, **FUZZ-002**, **FUZZ-003**, **FUZZ-004** immediately; all 4 patched, replayed cleanly, and passed 3.16M+ post-fix smoke executions with 0 hits. |
| **Overnight Campaign #1** | 2026-12-01 | macOS `arm64`, coverage-guided (`trace-pc-guard`) + ASan+UBSan, 6 parallel workers (109 min checkpoint) | 436.8M+ (`fuzz_truetype` 7.1M, `fuzz_ni_importers` 32.7M, `fuzz_sampler_importers` 42.2M, `fuzz_markers_csv` 354.8M, plus 1.15M post-fix audio/data check) | Zero findings across `fuzz_truetype`, `fuzz_ni_importers`, `fuzz_sampler_importers`, and `fuzz_markers_csv`. Caught **FUZZ-005** (`FlacCodec` UB, 30/30 hits) and **FUZZ-006** (`JpegCodec` 2.13 GB allocation bomb, 30/30 hits), plus proactive **FUZZ-007** (`ImageCodec` PNG pixel cap). All 60 saved artifacts replayed cleanly after fixes. |
| **Continuous Campaign #2** | 2026-12-01 | macOS `arm64`, coverage-guided (`trace-pc-guard`) + ASan+UBSan, 6 parallel workers (45 min) | 772.3M+ (`fuzz_data_formats` 548.5M, `fuzz_markers_csv` 120.3M, `fuzz_audio_codecs` 75.4M, `fuzz_ni_importers` 13.3M, `fuzz_sampler_importers` 12.0M, `fuzz_truetype` 2.8M) | Zero findings across 5 targets (`fuzz_data_formats`, `fuzz_truetype`, `fuzz_ni_importers`, `fuzz_sampler_importers`, `fuzz_markers_csv`). Caught **FUZZ-008** (`FlacCodec` stereo decorrelation signed overflow & shift UB on a 225-byte input after 64.5M audio-codec execs); fixed, replayed cleanly, and passed `TorqCoreTests` (205/205). |
| **Continuous Campaign #3** | 2026-12-01 | macOS `arm64`, coverage-guided (`trace-pc-guard`) + ASan+UBSan, 6 parallel workers (572 min) | 9.44B+ (`fuzz_data_formats` 6.42B, `fuzz_markers_csv` 1.64B, `fuzz_audio_codecs` 1.04B, `fuzz_sampler_importers` 163.4M, `fuzz_ni_importers` 144.9M, `fuzz_truetype` 35.7M) | Stopped cleanly after 9.5+ hours across all 6 patched targets with **0** findings, carrying forward all accumulated corpus seeds. |
| **ADM BWF Soak Campaign #4** | 2026-12-01 | macOS `arm64`, coverage-guided (`trace-pc-guard`) + ASan+UBSan, 7 parallel workers (180 min) | 3.14B+ (3,137,172,224) | Zero findings across all 7 targets, including 11.5M+ executions on the new `fuzz_adm_bwf` ADM BWF validator (5,422 edges, 777 corpus seeds). Total findings: **0**. |

<!-- fuzz-live:end -->

---

## 5. Detailed Remediation Ledger (`FUZZ-001` through `FUZZ-012`)

### Summary Table

| ID | Target | File | Failure Class | Hits | Status |
|---|---|---|---|---:|---|
| **FUZZ-001** | `fuzz_audio_codecs` | `TorqCore/src/audio/codecs/WavCodec.cpp` | ASan Heap-Buffer-Overflow (read) | 1 | **Fixed & Verified** |
| **FUZZ-002** | `fuzz_data_formats` | `TorqCore/src/data/Xml.cpp` | ASan Container-Overflow (1-byte OOB read) | 1 | **Fixed & Verified** |
| **FUZZ-003** | `fuzz_truetype` | `TorqCore/src/graphics/TrueType.cpp` | ASan Heap-Buffer-Overflow (read) | 1 | **Fixed & Verified** |
| **FUZZ-004** | `fuzz_markers_csv` | `Source/Markers.cpp` | Algorithmic Complexity DoS (`O(N^3)` hang) | 1 | **Fixed & Verified** |
| **FUZZ-005** | `fuzz_audio_codecs` | `TorqCore/src/audio/codecs/FlacCodec.cpp` | UBSan Signed `INT32_MIN` Negation & Shift UB | 30 | **Fixed & Verified** |
| **FUZZ-006** | `fuzz_data_formats` | `TorqCore/src/data/JpegCodec.cpp` | 2.13 GB Allocation Bomb (5s timeout) + Shift UB | 30 | **Fixed & Verified** |
| **FUZZ-007** | `fuzz_data_formats` | `TorqCore/src/data/ImageCodec.cpp` | Proactive Allocation Bomb Prevention (PNG) | - | **Fixed & Verified** |
| **FUZZ-008** | `fuzz_audio_codecs` | `TorqCore/src/audio/codecs/FlacCodec.cpp` | UBSan Stereo Decorrelation Signed Overflow & Shift UB | 1 | **Fixed & Verified** |
| **FUZZ-009** | `fuzz_flp_import` | `TorqCore/src/core/CoreTypes.cpp`, `Source/FlpImport.cpp` | Uncaught `std::filesystem::filesystem_error` (`SIGABRT`) + Unbounded System Dir Walk | 1 | **Fixed & Verified** |
| **FUZZ-010** | `fuzz_data_formats` | `TorqCore/src/plugins/TurtleParser.cpp` | ASan Stack-Overflow (Unbounded Recursion) | 49 | **Fixed & Verified** |
| **FUZZ-011** | `fuzz_markers_csv` | `Source/Markers.cpp` | UBSan Signed 64-Bit Overflow on `llround` Saturation | 48 | **Fixed & Verified** |
| **FUZZ-012** | `fuzz_truetype` | `TorqCore/src/graphics/TrueType.cpp` | Algorithmic Complexity DoS (Exponential Compound-Glyph Fan-Out, 20.5 s) | 6 | **Fixed & Verified** |

---

### FUZZ-001: WAV Reader Heap-Buffer-Overflow on Small `blockAlign`
- **Location:** `TorqCore/src/audio/codecs/WavCodec.cpp` (`WavReader::readSamples`)
- **Class:** ASan `heap-buffer-overflow` (`READ of size 1` at 0 bytes past 1,128-byte buffer inside `tq::ByteOrder::readLE16`)
- **Trigger:** A mutated 1,129-byte WAV file declared a `blockAlign` smaller than `numChannels * (bitsPerSample / 8)`.
- **Root Cause:** The frame loop checked `if (frameOff + blockAlign > fileData.size()) break;`, assuming `blockAlign` was always at least `copyCh * bytesPerSample`. On the last frame, reading channel `ch` at `frameOff + ch * bytesPerSample` walked past the end of `fileData`.
- **Remediation:** Guarded `bytesPerSample <= 0 || copyCh <= 0`, computed `minFrameBytes = max(blockAlign, copyCh * bytesPerSample)`, added an overflow-safe division check `frameIndex > (fileData.size() - dataOffset) / blockAlign`, and verified `minFrameBytes <= fileData.size() - frameOff` before reading any channel sample.
- **Verification:** Replayed the saved 1,129-byte artifact cleanly; passed `TorqCoreTests` (205/205) and 8.9M+ subsequent `fuzz_audio_codecs` executions.

### FUZZ-002: XML Parser 1-Byte OOB Read After Trailing Whitespace in Opening Tag
- **Location:** `TorqCore/src/data/Xml.cpp` (`XmlParser::parseElement`)
- **Class:** ASan `container-overflow` (`READ of size 1` past end of `std::string_view`)
- **Trigger:** A 68-byte truncated XML document ending with whitespace inside an opening tag (e.g., `<TAG   ` with no `>`).
- **Root Cause:** Inside `while (pos < src.size())`, the parser called `skipWhitespace()` and then immediately evaluated `if (src[pos] == '>')` without re-checking `pos < src.size()`. When whitespace reached EOF, `src[pos]` read 1 byte past the slice.
- **Remediation:** Added `if (pos >= src.size()) return fail(errorOut, "Unexpected end of XML opening tag");` immediately after `skipWhitespace()`.
- **Verification:** Replayed the saved 68-byte artifact cleanly; passed `TorqCoreTests` (205/205) and 50.4M+ subsequent `fuzz_data_formats` executions.

### FUZZ-003: TrueType Simple Glyph Heap-Buffer-Overflow on Non-Monotonic `endPts`
- **Location:** `TorqCore/src/graphics/TrueType.cpp` (`FontFace::Impl::appendGlyph`)
- **Class:** ASan `heap-buffer-overflow` (`READ of size 1` past 1-byte `flags` vector)
- **Trigger:** A mutated TrueType `glyf` table where `endPtsOfContours` was not monotonic (an earlier contour had `endPts[c] > endPts.back()`).
- **Root Cause:** The parser sized `flags`, `xs`, and `ys` using `numPts = endPts.back() + 1`, assuming the last contour endpoint was always the maximum. When an earlier `endPts[c]` exceeded `endPts.back()`, contour point lookup indexed out of bounds into `flags[k]`.
- **Remediation:** Enforced strict monotonic validation while reading `endPts` (`if (i > 0 && endPts[i] < endPts[i - 1]) return;`) and capped `numPts` to `1..65536`.
- **Verification:** Replayed the saved crashing `.ttf` artifact cleanly; `fuzz_truetype` ran 7.35M+ subsequent executions across Campaigns #1 and #2 with zero findings.

### FUZZ-004: Cubic-Time Hang in WAV Cue Metadata Marker Parsing
- **Location:** `Source/Markers.cpp` (`MarkerEdits::fromMetadata`)
- **Class:** Algorithmic complexity DoS (hang > 90s on a 98-byte input)
- **Trigger:** Forged metadata text setting `NumCuePoints=18000` in a 98-byte payload (`NumCuePoints=18000K\n...`).
- **Root Cause:** `fromMetadata` trusted `NumCuePoints` directly and looped `18,000` times calling `nextName(markers, ...)`, which linearly scanned existing markers to pick unique names (`O(N^3)` string comparisons overall). A malicious WAV `cue ` chunk could freeze file open indefinitely.
- **Remediation:** Clamped `NumCueLabels`, `NumCueRegions`, and `NumCuePoints` to `[0, min(10000, metadata.size())]` since a metadata map cannot hold more valid distinct entries than its own key count.
- **Verification:** Replayed the 98-byte hang artifact instantaneously (< 1 ms); `fuzz_markers_csv` ran 365M+ subsequent executions across Campaigns #1 and #2 with zero hangs or crashes.

### FUZZ-005: FLAC Rice Zigzag `INT32_MIN` Negation UB & `wastedBits` Shift UB
- **Location:** `TorqCore/src/audio/codecs/FlacCodec.cpp` (`decodeResidual` line 285, `decodeSubframe` line 393)
- **Class:** UBSan `runtime error: negation of -2147483648 cannot be represented in type 'int32_t'` + signed left-shift UB
- **Trigger:** 30/30 overnight hits on mutated FLAC frames where folded Rice residual `folded == 0xffffffffu` (`(folded >> 1) + 1u == 0x80000000u`).
- **Root Cause:** Unfolding odd zigzag values via `-static_cast<int32_t>((folded >> 1) + 1u)` overflows signed 32-bit negation at `INT32_MIN`. In the same function, `outSamples[i] <<= wastedBits` shifted signed negative values left without checking `wastedBits < 32`.
- **Remediation:** Replaced the zigzag expression with the exact UB-free two's-complement identity `static_cast<int32_t>((folded & 1u) ? (~(folded >> 1)) : (folded >> 1))`, guarded `if (wastedBits >= 32) return false;`, and shifted via `uint32_t`.
- **Verification:** Replayed all **30/30** saved overnight crash artifacts cleanly; passed `TorqCoreTests` (205/205) and 8.9M+ subsequent `fuzz_audio_codecs` executions with zero UBSan hits.

### FUZZ-006: JPEG 2.13 GB Allocation Bomb & `extendSign` Shift UB
- **Location:** `TorqCore/src/data/JpegCodec.cpp` (`decodeJpeg` lines 552 & 638, `extendSign` line 289)
- **Class:** Memory exhaustion / 5-second timeout DoS (`SIGALRM`, 30/30 overnight hits) + negative left-shift UB
- **Trigger:** Mutated 791-byte JFIF files whose `SOF0` header claimed `width = 32520, height = 16392` (`2,132,271,360` RGBA bytes = 2.13 GB).
- **Root Cause:** `decodeJpeg` permitted up to `32768 x 32768` (4.29 GB) with no total-pixel cap and allocated `out.rgba.assign(w * h * 4, 255)` before verifying that enough entropy-coded scan data existed to encode the declared MCUs. Additionally, `extendSign()` computed `(-1 << bits)` (left-shifting a negative signed integer).
- **Remediation:**
  1. Capped dimensions to `<= 16384` per side and total pixels to `<= 33,554,432` (32 MP = 128 MB RGBA max).
  2. Added an exact entropy bit-budget pre-check before allocating `out.rgba`: every baseline DCT MCU requires at least 1 Huffman DC symbol (`>= 1` bit), so any stream with `totalMcus > scanBytes * 8 + 16` is rejected in microseconds with zero bytes allocated.
  3. Replaced `(-1 << bits)` with `-(1 << bits)` and guarded `bits <= 0 || bits > 15`.
- **Verification:** Replayed all **30/30** saved overnight timeout artifacts instantaneously; passed `TorqCoreTests` (205/205) and 50.4M+ subsequent `fuzz_data_formats` executions at 210k exec/s with zero timeouts.

### FUZZ-007: Proactive PNG Allocation Bomb Cap
- **Location:** `TorqCore/src/data/ImageCodec.cpp` (`decodePng` line 287)
- **Class:** Proactive memory-exhaustion prevention (same vulnerability class as `FUZZ-006`)
- **Root Cause:** `decodePng` checked `w <= 32768 && h <= 32768` without a total-pixel limit, allowing a small `IHDR` chunk to request 4.29 GB of RGBA memory.
- **Remediation:** Added the matching `<= 16384` per-side and `<= 33,554,432` (32 MP) total-pixel check in `IHDR` validation.
- **Verification:** Passed `TorqCoreTests` (205/205) and 548.4M+ `fuzz_data_formats` executions cleanly.

### FUZZ-008: FLAC Stereo Decorrelation Signed 32-Bit Overflow & Negative Left-Shift UB
- **Location:** `TorqCore/src/audio/codecs/FlacCodec.cpp` (`openMemory` stereo decorrelation, lines 870-889)
- **Class:** UBSan `runtime error: signed integer overflow: 1684300900 - -939515776 cannot be represented in type 'int'` + mid-side negative left-shift UB
- **Trigger:** Discovered ~40 minutes (~64.5M execs) into Continuous Campaign #2 on a 225-byte mutated FLAC frame with left-side stereo assignment (`chAssign == 8`) carrying extreme sample values.
- **Root Cause:** Left-side (`chAssign == 8`) computed `subBuf[0][i] - subBuf[1][i]` and right-side (`chAssign == 9`) computed `subBuf[0][i] + subBuf[1][i]` directly in signed 32-bit `int32_t`, overflowing on corrupted residual values. In the adjacent mid-side branch (`chAssign == 10`), `(static_cast<int64_t>(subBuf[0][i]) << 1)` shifted a negative signed integer left.
- **Remediation:** Promoted all left-side and right-side decorrelation arithmetic to 64-bit `int64_t` before narrowing to `int32_t`, and replaced `(static_cast<int64_t>(subBuf[0][idx]) << 1) | (side & 1LL)` with the exact UB-free identity `static_cast<int64_t>(subBuf[0][idx]) * 2LL + (side & 1LL)`.
- **Verification:** Replayed the saved 225-byte crash artifact (`fuzz_audio_codecs-run1-crash-sig6.bin`) cleanly; passed `TorqCoreTests` (205/205) and 133k post-fix smoke executions before launching Continuous Campaign #3.

### FUZZ-009: FLP Import Uncaught `filesystem_error` (`SIGABRT`) & Unbounded System Directory Walk
- **Location:** `TorqCore/src/core/CoreTypes.cpp` (`tq::File::findChildFiles` line 389), `Source/FlpImport.cpp` (`SampleResolver` lines 1516-1535 & 1692-1705)
- **Class:** Uncaught C++ exception (`std::filesystem::filesystem_error`, `SIGABRT`) + host filesystem traversal DoS
- **Trigger:** A 480-byte mutated `.flp` file in Campaign #5 on macOS set `projectDataPath` to a system directory (`/usr`), causing `SampleResolver` to call `root.findChildFiles(..., true, "*")` and hit SIP-protected `/usr/sbin/authserver` with `Permission denied`.
- **Root Cause:** `tq::File::findChildFiles()` used range-for on `std::filesystem::recursive_directory_iterator(path, ec)` without `skip_permission_denied` and called throwing `++it` instead of `it.increment(ec)`. In addition, `FlpImport`'s `SampleResolver` accepted arbitrary system roots for `projectDataPath` and enumerated the entire tree before truncating to 4,096 files.
- **Remediation:** Switched `tq::File::findChildFiles()` to `skip_permission_denied` + non-throwing `it.increment(ec)` across both recursive and non-recursive modes; rejected system root paths in `SampleResolver`, sandboxed `projectDataPath` when `allowHostFlScan` is false, and replaced `root.findChildFiles` in `SampleResolver` with a bounded non-throwing iterator (max 4,096 files, max depth 8).
- **Verification:** Replayed the saved 480-byte crash artifact (`fuzz_flp_import-crash-sig6.bin`) cleanly under ASan + UBSan.

### FUZZ-010: LV2 Turtle Parser Stack Overflow on Deeply Nested Lists / Blank Nodes
- **Location:** `TorqCore/src/plugins/TurtleParser.cpp` (`TurtleParser::parseTerm` lines 250-304)
- **Class:** ASan `stack-overflow` (`DEADLYSIGNAL`)
- **Trigger:** 49 Campaign #5 hits on Linux `libFuzzer` feeding deeply nested RDF collections (`((((...`) or blank-node blocks (`[[[[...`) into `RdfGraph::parseTurtle()`.
- **Root Cause:** `parseTerm()` called itself directly on `(` collections and indirectly via `parsePredicateObjectList()` on `[` blank nodes with no recursion depth limit, exhausting the call stack on malformed `.ttl` inputs.
- **Remediation:** Added a `kMaxDepth = 64` RAII recursion guard on entry to `TurtleParser::parseTerm()`, cleanly failing with `"Maximum Turtle nesting depth exceeded"` when exceeded.
- **Verification:** Replayed all **49/49** Linux crash artifacts cleanly under ASan + UBSan and added nested `()` / `[]` regression tests in `TorqCoreTests`.

### FUZZ-011: Marker CSV Signed 64-Bit Overflow on Extreme Timestamp Values
- **Location:** `Source/Markers.cpp` (`MarkerEdits::fromCsv` lines 417 & 434)
- **Class:** UBSan `runtime error: signed integer overflow: 1 - -9223372036854775808 cannot be represented in type 'long'`
- **Trigger:** 48 Campaign #5 hits on Linux `libFuzzer` with a valid CSV header followed by a huge numeric timestamp string (`999999999999999999999999...`).
- **Root Cause:** `std::llround(t.getDoubleValue() * sampleRate)` overflowed `int64_t` on x86_64 and returned `INT64_MIN` (`-9223372036854775808`). That negative sentinel passed `*start <= numFrames`, and the subsequent `end - *start` overflowed signed 64-bit subtraction.
- **Remediation:** Validated `std::isfinite(sampleRate) && sampleRate > 0.0` and `std::isfinite(frames) && frames >= 0.0 && frames <= INT64_MAX / 2` before `std::llround()`, rejected `*start < 0`, and guarded `end > *start ? end - *start : 0`.
- **Verification:** Replayed all **48/48** Linux crash artifacts cleanly under ASan + UBSan and added overflowing CSV timestamp regression checks in `Tests/MarkerTests.cpp`.

### FUZZ-012: TrueType Compound-Glyph Exponential Expansion DoS
- **Location:** `TorqCore/src/graphics/TrueType.cpp` (`FontFace::Impl::appendGlyph`, `FontFace::appendGlyphOutline`)
- **Class:** Algorithmic complexity DoS (20,485 ms single-input stall on a 64 KB crafted `.ttf`)
- **Trigger:** 6 Campaign #5 `slow-unit` hits on Linux `libFuzzer` with compound glyphs (`numContours = -1`) forming a deep multi-branching DAG across `depth <= 8`.
- **Root Cause:** `appendGlyph()` bounded recursion depth (`depth > 8`) but did not bound total sub-glyph expansions or total emitted outline points across the compound tree, allowing `K^8` recursive expansions from a tiny glyph table.
- **Remediation:** Added a shared `componentBudget = 128` and `pointBudget = 16384` threaded through `appendGlyph()`, stopping compound expansion immediately once either budget is exhausted.
- **Verification:** Replayed all **6/6** Linux `slow-unit` artifacts under ASan + UBSan (dropping the worst 20,485 ms artifact to **1 ms**; all 6 completed in 1-36 ms), and added a synthetic 4x9 compound-glyph fan-out regression test in `TorqCore/tests/TorqCoreTests.cpp` (`217/217` passed, `0 ms`).

---

## 6. Continuous Triage & Publishing Workflow

Whenever ongoing fuzzing turns up a new artifact, we follow a strict, repeatable hardening loop:

1. **Detect & Capture:** `Scripts/fuzz-overnight.sh` automatically saves the crashing/hanging binary (`crashes/<target>-run<N>-*.bin`) and full symbolized ASan/UBSan stack trace (`logs/<target>-run<N>.log`) without stopping the other 6 workers.
2. **Isolate & Deduplicate:** Group hits by sanitizer `SUMMARY:` line and inspect the smallest reproducer.
3. **Patch & Harden:** Fix the root cause cleanly in `TorqCore/` or `Source/`, and audit sibling parsers for the same vulnerability class (e.g., applying `FUZZ-006`'s pixel cap proactively to `ImageCodec.cpp` as `FUZZ-007`).
4. **Verify Against Every Artifact:** Rebuild the fuzz target and replay **100%** of saved crash/hang artifacts under ASan + UBSan, then run `TorqCoreTests` (205/205) and a post-fix smoke fuzz.
5. **Update This Page & Publish:** Run `python3 Scripts/update_fuzz_docs.py` to refresh live telemetry from `build-fuzz/overnight-latest/SUMMARY.md`, append the new `FUZZ-NNN` entry to the ledger above, commit, and push to `main` so GitHub Pages stays current.
6. **Resume Continuous Fuzzing:** Restart all 7 workers with `--forever`, preserving all accumulated coverage corpora so every campaign pushes deeper than the last.

---

## 7. Running Locally & Reproducing Findings

```bash
# Quick check across all 7 targets (20 seconds each; auto-selects libFuzzer or Apple Clang trace-pc-guard)
bash Scripts/fuzz.sh

# Focused soak on specific targets (e.g., 5 minutes each)
bash Scripts/fuzz.sh --time 300 fuzz_audio_codecs fuzz_data_formats fuzz_adm_bwf

# Parallel multi-target overnight or continuous campaign (keeps macOS awake via caffeinate -i)
caffeinate -i bash Scripts/fuzz-overnight.sh --hours 8
caffeinate -i bash Scripts/fuzz-overnight.sh --forever

# Replay any saved crash or hang artifact under ASan + UBSan
bash Scripts/fuzz.sh --repro <target> build-fuzz/overnight-latest/crashes/<artifact-file>

# Sync latest live telemetry from build-fuzz/overnight-latest/SUMMARY.md into docs/FUZZING.md
python3 Scripts/update_fuzz_docs.py
```

*Honesty note: Fuzzing has been executed primarily on macOS Apple Silicon (`arm64`) using Apple Clang `-fsanitize-coverage=trace-pc-guard` + ASan + UBSan; Linux `libFuzzer` runs on the same 7 targets with zero code changes. Fuzzing drastically reduces parser crash and DoS risk, but does not replace real-world studio testing of TorqCore 0.25.x.*
