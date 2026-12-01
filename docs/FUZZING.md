---
layout: default
title: "Parser Fuzzing & Hardening Log"
description: "Continuous coverage-guided ASan+UBSan fuzzing harness, target map, and tracked findings/fixes for Torqwave and TorqCore."
section: verification
wide: true
---

# Parser Fuzzing & Hardening Log

Torqwave and **TorqCore** include an opt-in, coverage-guided **AddressSanitizer (ASan) + UndefinedBehaviorSanitizer (UBSan)** fuzzing suite covering every untrusted binary and text parser in the codebase.

This document tracks the harness architecture, how to run short checks or continuous campaigns, and every bug or DoS vector uncovered and fixed through fuzzing.

---

## 1. Fuzz Targets (`Fuzz/`)

All 6 targets export the standard `LLVMFuzzerTestOneInput(const uint8_t*, size_t)` interface and run on generated minimal valid seeds (`Fuzz/SeedGenerator.cpp`) stored untracked inside `build-fuzz/corpus/`.

| Target | Source | Scope Covered |
|---|---|---|
| `fuzz_audio_codecs` | `Fuzz/FuzzAudioCodecs.cpp` | TorqCore clean-room WAV/RF64/BWF, AIFF/AIFC, FLAC, and Ogg Vorbis decoders (header parsing, mid-file seeks, negative offsets, past-EOF reads) |
| `fuzz_data_formats` | `Fuzz/FuzzDataFormats.cpp` | TorqCore clean-room DEFLATE/zlib, PKZIP (`ZipArchive`), PNG, Baseline JPEG, XML 1.0, JSON, LV2 Turtle (`.ttl`), and Standard MIDI File parsers |
| `fuzz_truetype` | `Fuzz/FuzzTrueType.cpp` | TorqCore clean-room `.ttf` / `.ttc` font table parser, glyph metrics, UTF-8 width measurement, and simple/compound glyph outline extraction |
| `fuzz_ni_importers` | `Fuzz/FuzzNiImporters.cpp` | Clean-room Native Instruments Maschine (`.mxgrp`/`.mxsnd`), Massive X (`.nksf` RIFF/NIKS + MessagePack + zlib), and Battery 4 (`.nbkt`/`.nbcl` + FastLZ `unpack`) |
| `fuzz_sampler_importers` | `Fuzz/FuzzSamplerImporters.cpp` | Clean-room SoundFont 2 (`.sf2` RIFF `sfbk`), SFZ (`.sfz`), and Akai MPC (`.xpm`) Drum & Keygroup importers |
| `fuzz_markers_csv` | `Fuzz/FuzzMarkersCsv.cpp` | `MarkerEdits::fromCsv` (RFC 4180 CSV), `MarkerEdits::fromMetadata` (WAV cue/ltxt + AIFF MARK), and `torq::parseXML` |

### Dual Engine Architecture
- **Linux / Homebrew LLVM (`libfuzzer`):** Automatically links `-fsanitize=fuzzer,address,undefined` when `clang++` ships `libclang_rt.fuzzer`.
- **macOS Apple Xcode Clang (`standalone`):** Automatically builds `Fuzz/StandaloneFuzzMain.cpp` with `-fsanitize=address,undefined` and native Apple Clang `-fsanitize-coverage=trace-pc-guard`. Every input that triggers a new basic-block edge grows and persists the on-disk corpus, and a 5-second per-input `SIGALRM` watchdog catches hangs and allocation bombs automatically.

---

## 2. Running the Suite

```bash
# Quick check across all 6 targets (20 seconds each)
bash Scripts/fuzz.sh

# Focused soak on specific targets (e.g., 5 minutes each)
bash Scripts/fuzz.sh --time 300 fuzz_audio_codecs fuzz_data_formats fuzz_truetype

# Parallel multi-target overnight or continuous campaign (stays awake on macOS via caffeinate -i)
caffeinate -i bash Scripts/fuzz-overnight.sh --hours 8
caffeinate -i bash Scripts/fuzz-overnight.sh --forever

# Replay any saved crash or hang artifact under ASan + UBSan
bash Scripts/fuzz.sh --repro <target> build-fuzz/overnight-latest/crashes/<artifact-file>
```

Live campaign summaries are written every 30 seconds to `build-fuzz/overnight-latest/SUMMARY.md` (untracked).

---

## 3. Issue & Fix Tracker

Every finding below was discovered directly by the fuzzing harness (or fixed proactively alongside a fuzz finding) and verified by replaying all saved crash/hang artifacts under ASan + UBSan.

| ID | Date | Target | Location | Class | Root Cause & Fix | Status |
|---|---|---|---|---|---|---|
| **FUZZ-001** | 2026-12-01 | `fuzz_audio_codecs` | `TorqCore/src/audio/codecs/WavCodec.cpp` | ASan Heap-Buffer-Overflow | Malformed WAV header with `blockAlign < copyCh * bytesPerSample` passed `frameOff + blockAlign <= fileData.size()`, causing `readLE16` to read past the end of `fileData`. Fixed by computing `minFrameBytes = max(blockAlign, copyCh * bytesPerSample)` with overflow-safe frame-index bounds checks. | **Fixed & Verified** |
| **FUZZ-002** | 2026-12-01 | `fuzz_data_formats` | `TorqCore/src/data/Xml.cpp` | ASan Container-Overflow (OOB Read) | `XmlParser::parseElement` called `skipWhitespace()` inside the attribute loop and immediately dereferenced `src[pos]` without checking `pos < src.size()` on truncated tags ending in whitespace. Added explicit EOF guard after `skipWhitespace()`. | **Fixed & Verified** |
| **FUZZ-003** | 2026-12-01 | `fuzz_truetype` | `TorqCore/src/graphics/TrueType.cpp` | ASan Heap-Buffer-Overflow | Malformed `glyf` simple glyph with non-monotonic `endPts` allowed an earlier contour endpoint to exceed `endPts.back() + 1`, indexing past `flags`/`xs`/`ys`. Added strict non-decreasing `endPts` validation and a `65,536`-point cap. | **Fixed & Verified** |
| **FUZZ-004** | 2026-12-01 | `fuzz_markers_csv` | `Source/Markers.cpp` | Algorithmic Complexity DoS (Hang) | Forged WAV cue metadata (e.g. `NumCuePoints=18000` in a 98-byte payload) drove `MarkerEdits::fromMetadata` into `O(N^3)` `nextName()` loops. Clamped `NumCueLabels`, `NumCueRegions`, and `NumCuePoints` to `[0, min(10000, metadata.size())]`. | **Fixed & Verified** |
| **FUZZ-005** | 2026-12-01 | `fuzz_audio_codecs` | `TorqCore/src/audio/codecs/FlacCodec.cpp` | UBSan Signed Integer Overflow + Shift UB | Rice zigzag decoding negated `static_cast<int32_t>((folded >> 1) + 1u)` when `folded == 0xffffffffu` (`INT32_MIN`), triggering signed negation UB (30/30 overnight hits); `outSamples[i] <<= wastedBits` also risked signed left-shift UB. Replaced zigzag unfold with UB-free `static_cast<int32_t>((folded & 1u) ? ~(folded >> 1) : (folded >> 1))` and guarded `wastedBits < 32` using unsigned shift. | **Fixed & Verified (30/30 artifacts)** |
| **FUZZ-006** | 2026-12-01 | `fuzz_data_formats` | `TorqCore/src/data/JpegCodec.cpp` | Allocation Bomb (2.13 GB Hang) + Shift UB | A 791-byte mutated JPEG header (`SOF0: 32520x16392`) allocated and filled 2.13 GB of RGBA memory before decoding a single MCU (30/30 5-second timeout hits); `extendSign()` also used `(-1 << bits)`. Capped dimensions to `<= 16384` per side and `<= 33,554,432` total pixels (32 MP), added an MCU bit-budget check (`totalMcus <= scanBytes * 8 + 16`) before allocating `out.rgba`, and replaced `(-1 << bits)` with `-(1 << bits)`. | **Fixed & Verified (30/30 artifacts)** |
| **FUZZ-007** | 2026-12-01 | `fuzz_data_formats` (proactive) | `TorqCore/src/data/ImageCodec.cpp` | Allocation Bomb Prevention | `decodePng` allowed `32768x32768` (4.29 GB) with no total-pixel cap. Added the matching `<= 16384` per-side and `<= 33,554,432` total-pixel cap in `IHDR` validation. | **Fixed & Verified** |

---

## 4. Campaign Log

| Campaign | Date | Platform & Engine | Duration / Executions | Findings |
|---|---|---|---|---|
| **Smoke Run #1** | 2026-12-01 | macOS `arm64`, standalone ASan+UBSan | 5s/target initial run | Caught **FUZZ-001**, **FUZZ-002**, **FUZZ-003**, **FUZZ-004** (all fixed; follow-up smoke run hit 3.16M+ execs cleanly) |
| **Overnight Campaign #1** | 2026-12-01 | macOS `arm64`, coverage-guided (`trace-pc-guard`) + ASan+UBSan, 6 parallel workers | 109 min checkpoint: **436.8M+ execs** (`fuzz_truetype` 7.1M / 718 edges, `fuzz_ni_importers` 32.7M / 2,863 edges, `fuzz_sampler_importers` 42.2M / 3,580 edges, `fuzz_markers_csv` 354.8M / 2,649 edges; 0 findings on all 4) | Caught **FUZZ-005** (`FlacCodec` UB, 30 hits) and **FUZZ-006** (`JpegCodec` 2.13 GB allocation bomb, 30 hits) + proactive **FUZZ-007** (`ImageCodec`). All 60 saved artifacts replayed cleanly after fixes; post-fix smoke checks ran 1.15M+ execs cleanly (`fuzz_audio_codecs` 170k, `fuzz_data_formats` 987k). |
| **Continuous Campaign #2** | 2026-12-01 | macOS `arm64`, coverage-guided (`trace-pc-guard`) + ASan+UBSan, 6 parallel workers (`--forever`) | Running continuously until stopped, reusing all accumulated corpora | Active |
