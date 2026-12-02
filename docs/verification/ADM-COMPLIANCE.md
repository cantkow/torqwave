# Clean-Room ADM BWF & 3D Spatial Compliance Report

This report tracks Torqwave's independent, clean-room implementation of open international immersive audio standards and the published Dolby Atmos Master ADM Profile v1.1.

## Clean-Room & Honesty Statement

- **100% Clean-Room Implementation:** Every container parser/writer (`TorqCore/src/audio/codecs/WavCodec.cpp`, `Source/AdmBwf.{h,cpp}`), layout table (`Source/Surround.{h,cpp}`), BS.2127-1 Cartesian/allocentric renderer (`Source/SpatialRenderer.{h,cpp}`), and BS.1770-5 loudness meter (`Source/Loudness.{h,cpp}`) was specified and implemented strictly from published standards documents with zero third-party ADM/BW64/EAR libraries and zero proprietary SDKs.
- **Not Certified by or Affiliated with Dolby:** Torqwave does **not** bundle any Dolby Laboratories SDK, proprietary Dolby binaural renderer, or DD+ JOC / AC-4 / TrueHD encoder, and makes **no** claim of Dolby certification. Exported files have **not yet been validated by hand in Dolby Atmos Renderer**.
- **Binaural Render Mode (`Off`/`Near`/`Mid`/`Far`):** Dolby stores Atmos binaural render modes inside an undocumented proprietary `<dbmd>` extension segment beyond EBU Tech 3285 Supplement 6. Writing it inside `<axml>` violates the Dolby profile whitelist. Torqwave therefore keeps Binaural Distance session-local for its own clean-room headphone monitor and omits `<dbmd>` on export.
- **Zero Telemetry & Zero Tracking:** 100% offline-first AGPL-3.0, zero phone-home or background network activity.

## Normative Standards Referenced

| Standard / Specification | Edition / Version | Scope in Torqwave |
|---|---|---|
| ITU-R BS.2076-3 (and BS.2076-0) | Edition 3 (02/2025) & Edition 0 (06/2015) | ADM XML structure, dual export (`BS.2076-0` for Dolby v1.1, `BS.2076-3` for ITU mode) |
| ITU-R BS.2088-2 | Edition 2 (11/2025) | BW64 file format, `<ds64>`, `<chna>`, `<axml>` |
| EBU Tech 3285 v2 & Suppl. 6 | v2.0 (05/2011) & Suppl. 6 (10/2009) | `<bext>` v2 header + loudness fields; `<dbmd>` container framing & checksum validation |
| EBU Tech 3306 | v1.1 (07/2009) | `RF64` extended 64-bit WAV container (`>= 4 GiB`) |
| ITU-R BS.2094-2 | Edition 2 (02/2025) | ADM Common Definitions (2.0, 5.1, 7.1, 7.1.2, 5.1.4, 7.1.4, 9.1.6; Polar & Cartesian) |
| ITU-R BS.2051-3 | Edition 3 (05/2022) | Loudspeaker layouts (`U+M+B`, speaker labels, `+30 deg` upper elevations, System Z) |
| ITU-R BS.2127-1 | Edition 1 (11/2023) | Cartesian/allocentric dual-balance point-source (§7.3.10) & extent (§7.3.11) renderer |
| ITU-R BS.1770-5 | Edition 5 (11/2023) | Multichannel K-weighting, 400 ms / 75% gating, Annex 3 channel weights, `>= 192 kHz` true peak |
| Dolby Atmos Master ADM Profile | Version 1.1 (05 Jan 2022) | Strict BS.2076-0 whitelist, `RoomCentric*` beds, `AO_100b` reservation, `jumpPosition`, `RF64` |

## Compliance Summary (83 Normative Requirements + 9 Session/UI + 3 Baseline)

- **PASS / FIXED:** 84 (all 21 container, ADM XML, Dolby profile, loudness, and live-audio Blocker findings resolved and covered by automated tests; existing stereo, 5.1, 7.1, and standard 7.1 WAV renders locked bit-identical on arm64 via `SpatialBaselineTests`)
- **N/A:** 1 (`ADM-018`: Serial ADM streaming scope)
- **DEFERRED (explicitly scoped out of this PR):** 10
  - `BW64-011`: `<bxml>` / `<sxml>` body decoding (detection and `<axml>`+`<bxml>` mutual exclusion enforced)
  - `ADM-013` / `REN-002` (screen portion): `<screenRef>` / `screenEdgeLock` scaling (`<audioProgrammeReferenceScreen>` parsed; full `Z in [-1, 1]` clipping fixed)
  - `REN-003`: Cartesian `zoneExclusion` rendering (XML validation implemented for Dolby Table 2-16/2-17)
  - `REN-004`: `channelLock` rendering (XML validation implemented)
  - `REN-005`: `objectDivergence` rendering
  - `REN-008` (decorrelator portion): 512-tap MT19937 diffuse decorrelators (object LFE `0.0` isolation enforced)
  - `REN-009` (polar extras): BS.2127-1 `QuadRegion` bilinear solver, `StereoPanDownmix`, and 1652-point spherical `SpreadingPanner` (polar dispatch, `+30 deg` heights, symmetric rear quad fan, and nadir fixed)
  - `REN-011` (arbitrary non-7.1.2 dynamic `DirectSpeakers`): 6-step dynamic `DirectSpeakers` routing (wide-track `buffers.wideHeld` aliasing Blocker, 5.1.4 mapping, and 0 dB LFE fixed)
  - `DOLBY-018` (proprietary write): proprietary Atmos `<dbmd>` extension payload write (forbidden `<audioObjectLabel>` removed; EBU Tech 3285 Suppl. 6 `<dbmd>` checksum validator implemented)
  - `SESS-009`: Touch/Latch/Write automation capture directly from `SpatialMonitorView` drag (`MixerView` `SurroundPad` already records `surroundZ`)

## Requirement Traceability Table (83 Normative IDs)

| Req ID | Status | Verification / Notes |
|---|---|---|
| `BW64-001` | FIXED | `AdmComplianceTests` #4, #6: `RIFF` `< 4 GiB`, `RF64` (Dolby) / `BW64` (ITU) `>= 4 GiB`, reader accepts all three |
| `BW64-002` | FIXED | `AdmComplianceTests` #6, #11: `<ds64>` enforced at offset 12 for `RF64`/`BW64` |
| `BW64-003` | FIXED | `AdmComplianceTests` #6: `0xFFFFFFFF` sentinel, `ds64.table[]`, streaming `> 4 GiB` `WavFileReader`, overflow guard |
| `BW64-004` | FIXED | `AdmComplianceTests` #2, #6: 36-byte `<JUNK>` (28-byte payload) promoted in place |
| `BW64-005` | PASS | Even chunk alignment and zero pad byte excluded from `ckSize` |
| `BW64-006` | FIXED | `AdmComplianceTests` #6, #11: `<fmt >` before `<data>`, `(bps+7)/8`, `uint32_t` `blockAlign` overflow guard |
| `BW64-007` | FIXED | `AdmComplianceTests` #2, #6: 16-byte `0x0001` PCM on write; full 16-byte `0xFFFE` GUID validation on read |
| `BW64-008` | FIXED | `AdmComplianceTests` #11: 40-byte `<chna>` records, zeroed unused slots, `<chna>` required with ADM XML |
| `BW64-009` | FIXED | `AdmComplianceTests` #5, #11: `ATU_`/`AT_`/`AC_..._00`/`AP_` validation, `pad == 0`, PCM shortcut resolution |
| `BW64-010` | FIXED | `AdmComplianceTests` #6: single `<axml>` enforced; duplicate `<axml>` and `<axml>`+`<bxml>` rejected |
| `BW64-011` | DEFERRED | `<axml>` UTF-8 XML 1.0 supported; `<bxml>`/`<sxml>` body decoding deferred |
| `BW64-012` | FIXED | `AdmComplianceTests` #2, #6: `<bext>` `>= 602 B`, v2 loudness half-away rounding, `0x7FFF` sentinel, 180 zero reserved bytes |
| `BW64-013` | FIXED | `AdmComplianceTests` #6: `.wav` written; `.wav` and `.bw64` accepted in `WavCodec`, `AudioFileIO`, and Import dialog |
| `BW64-014` | PASS | Unknown chunks skipped safely on read |
| `BW64-015` | FIXED | `AdmComplianceTests` #4: `BW64` `<ds64>` zeroes `dummyLow`/`dummyHigh` on write and ignores on read |
| `ADM-001` | FIXED | `AdmComplianceTests` #2, #4: dual `BS.2076-0` (bare) and `BS.2076-3` (`version` attr) |
| `ADM-002` | FIXED | `AdmComplianceTests` #2, #4, #5: strict hex ID formats and parent prefix checks |
| `ADM-003` | FIXED | `AdmComplianceTests` #2, #4: `0001..0FFF` common vs `1000..FFFF` custom, zero IDs rejected |
| `ADM-004` | FIXED | `AdmComplianceTests` #5: case-insensitive hex ID comparison across all lookup maps |
| `ADM-005` | FIXED | `AdmComplianceTests` #1: `hh:mm:ss.zzzzz`, long/short `S`-fractional, and plain decimal seconds |
| `ADM-006` | FIXED | `AdmComplianceTests` #2: quantized zero-overlap/zero-gap blocks, multi-block timing validation |
| `ADM-007` | FIXED | `AdmComplianceTests` #4, #5: supports both BS.2076-2/3 PCM shortcut and full `AT`/`AS` chains |
| `ADM-008` | FIXED | `AdmComplianceTests` #5: ignores `<position bound="min|max">`; defaults omitted Cartesian `Y` to `0.0` |
| `ADM-009` | FIXED | `AdmComplianceTests` #5, #11: `gain@gainUnit="dB"`, `g_object * g_block`, unclamped write gain `> 1.0` |
| `ADM-010` | FIXED | `AdmComplianceTests` #2, #11: `importance` `[0..10]` parsed and validated |
| `ADM-011` | FIXED | `AdmComplianceTests` #10: `<jumpPosition>` / `interpolationLength` write, validation, and envelope reconstruction |
| `ADM-012` | FIXED | `AdmComplianceTests` #5, #11: polar width/height deg `/ 360.0`, `diffuse`, `channelLock`, `zoneExclusion` XML |
| `ADM-013` | DEFERRED | `<audioProgrammeReferenceScreen>` parsed; `<screenRef>` deferred |
| `ADM-014` | FIXED | `AdmComplianceTests` #2: parses `headLocked`/`headphoneVirtualise`; removes non-standard `<audioObjectLabel>` |
| `ADM-015` | FIXED | `AdmComplianceTests` #2, #4: `<loudnessMetadata>` + `<renderer>` emitted in ITU mode only |
| `ADM-016` | FIXED | `AdmComplianceTests` #5: selects lowest lowercase `audioProgrammeID` |
| `ADM-017` | FIXED | `AdmComplianceTests` #2: recognizes `<frequency typeDefinition="lowPass">` for LFE; omitted in Dolby mode |
| `ADM-018` | N/A | S-ADM (BS.2125-1) streaming format out of scope for static ADM BWF mastering |
| `CD-001`..`CD-008` | FIXED | `AdmComplianceTests` #4, #5: embedded BS.2094-2 Tables 1A/1B/2A/2B, Polar/Cartesian IDs, LFE, URN stripping; deprecated IDs excluded (`CD-004` PASS) |
| `LAY-001`..`LAY-006` | FIXED | `SpatialRenderComplianceTests` #1: `U+M+B` names, ITU speaker labels, `+30 deg` upper heights, 5.1.4 vs 7.1.2 disambiguation, System Z `HP_L`/`HP_R` (`LAY-003` PASS) |
| `REN-001` | FIXED | `SpatialRenderComplianceTests` #2, #4, #6: per-block Cartesian/Polar dispatch; `BinauralMode::off` accumulate fix |
| `REN-002` | DEFERRED | Full `[-1, 1]` Z clipping fixed (`SpatialRenderComplianceTests` #2); `screenRef`/`screenEdgeLock` deferred |
| `REN-003`..`REN-005` | DEFERRED | Rendering of `zoneExclusion`, `channelLock`, and `objectDivergence` deferred |
| `REN-006` | FIXED | `SpatialRenderComplianceTests` #2: BS.2127-1 §7.3.10 separable 3D dual-balance panner (`<= 8` speakers, unit power, exact speaker isolation) |
| `REN-007` | FIXED | `SpatialRenderComplianceTests` #3: BS.2127-1 §7.3.11 Cartesian extent panner with Errata E1/E2/E3 safeguards |
| `REN-008` | DEFERRED | Object LFE `0.0` enforced; 512-tap MT19937 diffuse decorrelators deferred |
| `REN-009` | DEFERRED | Polar dispatch, `+30 deg` heights, symmetric rear quad split, and nadir fixed (`SpatialRenderComplianceTests` #4); `QuadRegion` bilinear & 1652-pt `SpreadingPanner` deferred |
| `REN-010` | FIXED | `SpatialRenderComplianceTests` #5 & `SpatialBaselineTests`: Cases A/B/C/D timing + 32-frame stepped automation bit-identical at block sizes 97 and 512 |
| `REN-011` | DEFERRED | Wide-track `buffers.wideHeld` aliasing Blocker, 5.1.4 bed mapping, and 0 dB LFE fixed (`SpatialRenderComplianceTests` #7); arbitrary dynamic `DirectSpeakers` 6-step routing deferred |
| `DOLBY-001`..`DOLBY-017` | FIXED | `AdmComplianceTests` #2, #3, #5, #6, #10, #11 & `SpatialAdmTests` #6: strict BS.2076-0 whitelist, custom `RoomCentric*` bed, `AO_100b` reservation, split stereo objects, `mixedContentKind="0"`, mandatory `jumpPosition`, `RF64` `>= 4 GiB`, `<= 64 B` `<JUNK>`/`<ds64>`, 64 B UTF-8 names, `ebuCore_2014` read tolerance (`DOLBY-009` PASS) |
| `DOLBY-018` | DEFERRED | Forbidden `<audioObjectLabel>` removed and EBU Tech 3285 Suppl. 6 `<dbmd>` validator added (`AdmComplianceTests` #6); proprietary Atmos `<dbmd>` extension write deferred |
| `DOLBY-019` | FIXED | `AdmComplianceTests` #7, #8, #9: stateful 44.1-to-48 kHz resampler, 5.1 BS.1770-5 + 4x dBTP QC, `state->timecode` `TimeReference`, 96 kHz Music warning |
| `LOUD-001`..`LOUD-006` | FIXED | `SpatialRenderComplianceTests` #9-#12 & `AdmComplianceTests` #7, #8: exact BS.1770-5 multi-rate K-weighting, `-70.0 LKFS` relative-gate floor, 9.1.6 `Lw`/`Rw` = `1.41` & heights/rears = `1.00`, `>= 192 kHz` true peak, live + export 5.1 re-render QC reporting layout & renderer |

## Outside Black-Box Validation & Test Matrix

- **Automated Suites (macOS Universal `arm64` + Rosetta `x86_64`, Linux `x86_64`, Windows `x64`):**
  - `TorqCoreTests`: 100% pass across all platforms.
  - `TorqwaveTests --adm-compliance` (11 checks), `--render-compliance` (16 checks), `--spatial-adm` (10 checks), `--spatial-baseline` (23 checks), and `--synth-identity` (3,627 patches, 1,024 presets, 74 reference renders, 3 sessions): 100% pass.
  - Full `TorqwaveTests --headless` suite: verified across macOS `arm64`, macOS `x86_64` (Rosetta), Linux `x86_64`, and Windows `x64`.
- **ASan + UBSan Sanitizer & Fuzzing:**
  - `--adm-compliance`, `--render-compliance`, `--spatial-adm`, `--spatial-baseline` verified clean under AddressSanitizer + UndefinedBehaviorSanitizer.
  - `fuzz_adm_bwf` (`141,568+` execs, 0 crashes) and `fuzz_audio_codecs` (`3,164,160+` execs, 0 crashes) under ASan + UBSan with updated Dolby v1.1, ITU BS.2076-3, and `.bw64` corpora.
- **Black-Box External Inspection:**
  - `ffprobe` + independent Python RIFF/RF64/BW64 chunk & XML 1.0 whitelist verifier passed 4/4 reference exports (`dolby_v1_1_bed_only.wav`, `dolby_v1_1_bed_4obj_rf64.wav`, `dolby_v1_1_bed_118obj_riff.wav`, `itu_bs2076_3_bw64.wav`).
  - **Not yet tested by hand:** Dolby Atmos Renderer / Dolby Atmos Conversion Tool, MediaConch ADM policy checker, EBU `ear-render`, and physical 7.1.4 / 9.1.6 loudspeaker room listening.
