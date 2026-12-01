# Plan: Clean-Room 3D Object-Based Spatial Mixing & Pro ADM BWF (ITU-R BS.2076)

## 1. Goal & Clean-Room Guarantee

Add native 3D object-based spatial mixing (7.1.2 Bed + up to 118 dynamic mono/paired 3D audio objects) and pro-interoperable **ADM BWF** (`ITU-R BS.2076` + `ITU-R BS.2088` `RF64`/`BW64`) export and import to Torqwave, built 100% clean-room under AGPL-3.0 with zero proprietary SDKs, zero third-party binary IR packs, and zero telemetry.

### Legal & Naming Standard
- Torqwave does **not** bundle any Dolby Laboratories SDK, proprietary Dolby binaural renderer, or DD+ JOC / AC-4 / TrueHD encoder, and does **not** claim Dolby certification.
- Instead, Torqwave implements the open international standards **ITU-R BS.2076 (ADM)**, **ITU-R BS.2088 (BW64 / RF64 `chna` + `axml`)**, **ITU-R BS.2094 (Common Definitions)**, **ITU-R BS.1770-4 (Multichannel Loudness)**, and **3D VBAP / physically modeled binaural monitoring**.
- Exported **48 kHz / 24-bit ADM BWF `.wav`** masters follow the industry-standard 7.1.2 Bed + Object Cartesian profile so pros can open, continue mixing, or run final delivery QC directly in Pro Tools, Logic Pro, Nuendo, DaVinci Resolve, REAPER, Dolby Atmos Renderer, or Apple Music delivery pipelines.

## 2. Architecture

### Phase 1: Extended Surround Layouts & Spatial Session Schema
- `Source/Surround.h/.cpp`:
  - Add 10-channel **7.1.2** (`L R C LFE Lss Rss Lrs Rrs Ltm Rtm`), 12-channel **7.1.4** (`L R C LFE Lss Rss Lrs Rrs Ltf Rtf Ltr Rtr`), and 16-channel **9.1.6** (`L R C LFE Lss Rss Lrs Rrs Lw Rw Ltf Rtf Ltm Rtm Ltr Rtr`).
  - Raise `Surround::maxPlayedChannels` from `8` to `16` (fitting inside `SessionTrack::maxDeviceOutputs = 32`).
  - Extend `Surround::foldDown` to handle 10/12/16-channel layouts cleanly.
- `Source/Session.h/.cpp`:
  - Extend `SurroundPan` with `z` (`-1.0` to `+1.0`, default `0.0` ear level) and `size` (`0.0` point to `1.0` diffuse, default `0.0`).
  - Add `SpatialRole { bed, object }`, `BinauralMode { off, near, mid, far }`, and `SpatialMonitorMode { stereo, binaural, surround51, surround71, spatial712, spatial714, spatial916 }`.
  - Add `SessionState::spatial` and `SessionState::spatialMonitor`, plus `AutomationParameter::surroundZ` and `AutomationParameter::surroundSize` (`std::array<Envelope, 6>`), preserving 100% XML backward compatibility with existing sessions.
- `Source/Loudness.cpp`:
  - Support ITU-R BS.1770-4 channel weighting on 10-ch (7.1.2), 12-ch (7.1.4), and 16-ch (9.1.6) buffers, and add an Atmos Music target reference (`-18.0 LUFS` integrated, `-1.0 dBTP` true peak).

### Phase 2: Real-Time 3D VBAP & Clean-Room Binaural Renderer (`Source/SpatialRenderer.h/.cpp`)
- **3D VBAP:** Precomputed analytical 3D speaker-triplet triangulation matrices for 7.1.2, 7.1.4, and 9.1.6 (plus 2D ring for 5.1/7.1 and stereo fallback), with constant-power normalization (`sum(g^2) == 1`) and smooth object-size divergence blending.
- **O(1) Clean-Room Binaural Headphone Monitoring:** Renders the 7.1.2 bed + all active objects onto a 12-channel virtual 7.1.4 rig, then applies physically modeled Woodworth spherical-head ITD, Brown-Duda spherical head-shadowing ILD filters, pinna elevation spectral cues (for overhead height localization), and optional short virtual-room early reflections (`Off / Near / Mid / Far`).
- **RT Safety:** Preallocated working buffers, zero audio-thread heap allocations, 32-sample smooth gain ramping, and lock-free atomic telemetry snapshots for live 3D UI visualization.

### Phase 3: Streaming Pro ADM BWF Exporter, Validator & Importer (`Source/AdmBwf.h/.cpp`)
- **Streaming 64-bit `RIFF` / `RF64` Writer:** Streams 24-bit interleaved PCM (up to 128 channels at 48 kHz or 96 kHz, with optional automatic high-quality resample from 44.1 kHz to 48 kHz) block-by-block to disk with constant memory usage, automatically upgrading the reserved 36-byte `JUNK` chunk into a valid `RF64` `ds64` header whenever file size exceeds 4 GiB.
- **Canonical Pro Chunk Order:** `JUNK`/`ds64`, 16-byte `fmt ` (`WAVE_FORMAT_PCM`), 602-byte `bext` (EBU Tech 3285 v1), `data`, `axml` (ITU-R BS.2076-2 XML with `profileList`, `audioProgramme`, `loudnessMetadata`, `audioContent`, `audioObject`, `audioPackFormat`, `audioChannelFormat`, time-varying Cartesian `audioBlockFormat` keyframes with thinning, `audioStreamFormat`, `audioTrackFormat`, `audioTrackUID`), and `chna` (exact ITU-R BS.2088 4-byte header + 40-byte `AudioID` records).
- **Validator & Importer:** Full structural/referential validator (`AdmBwf::validateFile`) and session importer (`AdmBwf::importFile`) supporting RIFF, RF64, and BW64 files with both Cartesian and Polar object trajectories.

### Phase 4: 3D Spatial Panner UI, Monitor Window & Verification
- Upgrade `SurroundPad` with elevation `Z` visual halo and height drag bar in Spatial mode.
- Add Spatial Monitor window (`Source/SpatialMonitorView.h/.cpp`) showing live 3D room wireframe with moving objects, monitoring format selector, `-18 LKFS` / `-1 dBTP` compliance meters, and one-click ADM BWF export/import.
- Wire Track Inspector controls and MainComponent menu commands.
- Add comprehensive unit tests (`Tests/SpatialAdmTests.cpp`) and a 7th ASan+UBSan fuzzer (`Fuzz/FuzzAdmBwf.cpp`).
