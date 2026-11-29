# TorqCore Architecture & Clean-Room Specification

`TorqCore` (`namespace tq`) is Torqwave's 100% from-scratch, zero-third-party C++20 runtime designed to replace JUCE across macOS (universal `arm64`/`x86_64`), Windows (`x64`), and Linux (`x64`).

## Hard Engineering Rules

1. **Zero Third-Party Libraries**: `TorqCore` links **only** against the C++20 standard library, OS system frameworks/APIs (Cocoa/CoreAudio/CoreMIDI/AudioToolbox/AVFoundation/ExtAudioFile/NSURLSession; Win32/Direct2D/WASAPI/WinMM/MediaFoundation/WinHTTP; POSIX/X11/ALSA), and pure C/COM binary plugin ABI struct definitions (VST3, LV2, CLAP, optional Windows ASIO).
2. **Zero JUCE Coupling**: Nothing under `TorqCore/` may `#include` any JUCE header or link any JUCE target. `TorqCoreTests` must build and pass completely standalone without JUCE.
3. **Clean-Room Provenance**: Implement strictly from public standards (RFCs 1950/1951/1952/8259/9639, ISO 11172-3, ISO 15948, ITU-T T.81, W3C XML 1.0 & Turtle, Xiph Vorbis I, MIDI 1.0/SMF), OS SDK documentation, and Torqwave's observable file/test contracts. Never inspect or copy JUCE source code.
4. **Zero Telemetry**: Network primitives (`tq_http`) are strictly synchronous/cancellable and triggered only by explicit user action (optional Ask Torq). Zero background sockets or beacons.
5. **WaveSynth Bit-Identity**: Every math/DSP primitive introduced to replace JUCE in `WaveSynth` must pass `TorqwaveTests --synth-identity` with 100% sample-for-sample identity.
6. **Backward Wire-Format Compatibility**: Existing `.tqsession`, `.tqproject`, `.tqseq`, `.tqkit`, and factory presets must round-trip losslessly (including legacy `<len>.<6-bit>` Base64 and `0x21324356` binary-XML state blobs).

## Locked Design Decisions

- **2D Graphics & Typography (Design G1)**: Single unified clean-room NEON/SSE2/AVX2 analytic-AA 2D scanline rasterizer + TrueType/OpenType glyph parser & atlas cache, blitting dirty-rect BGRA framebuffers to `CALayer`/`CAMetalLayer` (macOS), `DIBSection` (Windows), `XShmPutImage` (Linux), and in-memory buffers for headless tests.
- **Opus Decode**: Handled via OS codecs (`ExtAudioFile` / `MediaFoundation`) and Torqwave's existing `Ffmpeg` fallback; `TorqCore` implements WAV/BWF/RF64, AIFF/AIFC, FLAC (R/W), gapless MP3 (R), and Ogg/Vorbis (R) from scratch.

## Module Dependency DAG & Rollout Phases

| Phase | Modules | JUCE Modules Retired |
| :--- | :--- | :--- |
| **Phase 0** | `TorqCore/` scaffold, `tq::Math`, `tq::WireFormat`, `tq::Xml`, `tq::Json`, `tq::Deflate`/`tq::Zip`, `tq::Fft`/`tq::Window`/`tq::Biquad`, `torqcore_add_binary_data()`, `Scripts/audit_juce_deps.py` | Baseline locked & tracked |
| **Phase 1** | `tq_core` (`String`, `File`, `Streams`, `Thread`, `EventLoop`, OS HTTP), `tq_data` (PNG, Baseline JPEG), `tq_video` (`AVPlayerLayer` + `FramePlayer`) | `juce_dsp`, `juce_video`, `NEEDS_CURL`, `juce_add_binary_data` |
| **Phase 2** | `tq_audio_formats` (WAV/BWF/AIFF, FLAC R/W, gapless MP3 R, Ogg/Vorbis R, `ExtAudioFile`, `MediaFoundation`) | `juce_audio_formats` |
| **Phase 3** | `tq_audio_devices` (CoreAudio/CoreMIDI, WASAPI/ASIO/WinMM, ALSA/ALSA-Seq/JACK) | `juce_audio_devices` |
| **Phase 4** | `tq_audio_graph` + `tq_plugins` (VST3, AUv2/v3, LV2 + Turtle parser, CLAP native GUI, IPC `ScannerWorker`) | `juce_audio_processors` |
| **Phase 5** | `tq_window` + `tq_graphics` (Design G1) + `tq_gui` (`Component`, 17 widgets, 3 audio widgets, `Theme`) | `juce_graphics`, `juce_gui_*`, `juce_audio_utils`, `juce_events`, `juce_core` (100% JUCE-free) |
