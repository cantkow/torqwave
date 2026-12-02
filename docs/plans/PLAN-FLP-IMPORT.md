# Plan: Clean-Room FL Studio Project Import (`.flp` and `.zip`)

A formal multi-phase implementation plan for importing FL Studio projects (`.flp`) and Zipped Loop Packages (`.zip`) directly into Torqwave multitrack sessions (`.tqsession`), building on Torqwave's multi-channel `SessionPattern` and Pattern Track architecture.

Status: **Proposed (not yet started).** Target branch(es): phased implementation PRs following review of this plan.

---

## 1. Goal & Clean-Room Guarantee

Allow users migrating from or collaborating with FL Studio to open `.flp` projects and `.zip` loop packages directly in Torqwave with intact multi-channel patterns, playlist arrangements, audio clips, sampler channels, mixer routing, automation, third-party VST3/CLAP/AU plug-ins, and best-effort stock FX translation.

### Legal, Clean-Room & Zero-Telemetry Standard
- **100% clean-room C++20 implementation under AGPL-3.0:** No Image-Line SDKs, no reverse-engineered proprietary DSP binaries, and no GPL-incompatible third-party libraries. The binary parser is written from scratch on top of TorqCore (`torq::ZipFile`, `torq::OggVorbisAudioFormat`, `torq::MemoryBlock`, `torq::XmlElement`).
- **Zero bundled assets:** Torqwave never bundles, copies into the repository, or redistributes Image-Line factory samples, presets, or `.flp` files. Local FL Studio sample libraries on a licensed user's machine are read in place (matching the model established by `Source/MassiveXImport.h` and `Source/DrumKitImport.h`). All automated tests build synthetic `.flp` and `.zip` fixtures in memory.
- **Zero telemetry and zero background network calls:** Parsing, sample resolution, and plug-in matching run 100% locally and offline.
- **Honesty standard:** Unsupported or approximated items (VST2 plug-ins, proprietary FL native synths such as Sytrus/Harmor/FLEX/Patcher, FL-native slide notes, bus-to-bus parallel sends before Phase 2, encrypted/corrupt files, missing samples) are surfaced plainly in an Import Report dialog rather than silently dropped.

---

## 2. Current Codebase Baseline & Structural Mapping

Torqwave's pattern architecture in `Source/Session.h` and `Source/TrackEffects.cpp` already matches FL Studio's core mental model:

| FL Studio Concept | Torqwave Target | Current Codebase Support |
| :--- | :--- | :--- |
| Project metadata (tempo, time signature, markers, title/notes) | `SessionState::tempo`, `beatsPerBar`, `tempoChanges`, `markers`, `notes` | Ready (`Source/Session.h`, `Source/Metronome.h`) |
| Channel Rack Sampler / Generator | Instrument `SessionTrack` (`isInstrument = true`) + `Torqwave Sampler` (`torqwave:sampler`) or instrument plug-in | Ready (`Source/Sampler.h`, `Source/TrackEffects.h`) |
| Channel Rack Audio Clip | Audio `SessionTrack` + `SessionClip` (with `TempoFollow` and `Effects::semitones`) | Ready (`Source/Session.h`) |
| Pattern (Channel Rack + Piano Roll) | `SessionPattern` + `PatternChannel` (per instrument `trackId`) | Ready, except `bars` is clamped to `1..16` (`Source/Session.cpp`) |
| Playlist Pattern Clip placement | Linked `NoteClip` (`patternId > 0`, `position`, `offset`, `length`, `loopLength`) on Pattern Track (`isPattern = true`) | Ready (`Source/TrackEffects.cpp`) |
| Playlist Audio Clip placement | `SessionClip` on Audio Track (`position`, `offset`, `length`, `gainDb`, `muted`) | Ready (`Source/Session.h`) |
| Playlist Track (mixed clip types) | Split into typed sibling tracks (Pattern Track + Audio Track(s)), optionally grouped in `SessionTrack::isFolder` | Ready via `addFolder()` + `setTrackFolder()` |
| Mixer Insert (0 = Master, 1..125) | Collapsed onto source Track (1:1) or `SessionTrack` Bus (`isBus = true`), Master -> `isMaster = true` | Partial: `SessionEdits::setSend` currently forbids bus-to-bus sends (`Source/Session.cpp`) |
| Mixer Sidechain (0% send route) | `SessionTrack::sidechains` / `Ducking` | Ready (`Source/Session.h`, `Source/SessionMixer.h`) |
| Playlist Automation Clip | Baked `Envelope` points on target track's `volumeEnvelope`, `panEnvelope`, or `effectEnvelopes` | Ready for linear points; FL tension curves require dense sampling |
| Pattern Edit Events (CC / Pitch) | `PatternChannel::lanes` (`ControllerLane`) | Ready (`Source/Session.h`) |
| Stock FL Effects | Built-in effects (`BuiltInEffects` + `CreativeEffects`, 36 plug-ins) | Ready; needs parameter translation tables |
| 3rd-Party Plug-ins (Fruity Wrapper) | `KnownPluginList` match + `TrackEffects` XML (VST3, CLAP, AU) | Ready for VST3/CLAP/AU; VST2 is intentionally out of scope (`ROADMAP.md`) |
| Stock FL `.wav` samples (Ogg-in-WAV) | `AudioFileIO` / `TorqCore` codecs | Gap: `WavCodec.cpp` currently rejects `fmt` tags `0x6770`/`0x6771`/`0x674f`-`0x6751` |
| Zipped Loop Package (`.zip`) | `torq::ZipFile` (`TorqCore/include/torq/TorqIo.h`) | Ready (needs safe extraction with zip-slip/zip-bomb guards) |
| Track / Pattern / Clip colours (BGR) | Nearest `TrackColours::palette` index (`Source/TrackColours.h`) | Ready (8-colour palette RGB Euclidean match) |

### Key Codebase Gaps Identified
1. **Ogg-encoded WAV files (`TorqCore/src/audio/codecs/WavCodec.cpp`):** FL Studio's stock packs ship many `.wav` files whose `data` chunk contains an Ogg Vorbis stream (`OggS`) with non-PCM `fmt` format tags (`0x6770`, `0x6771`, `0x674f`, `0x6750`, `0x6751`). `WavCodec::parseFmtChunk` currently rejects all tags other than `0x0001`, `0x0003`, and `0xFFFE`.
2. **16-bar pattern ceiling (`Source/Session.cpp`, `Source/PatternEditorView.cpp`):** `SessionPattern::bars` is clamped to `1..16` in `lengthFrames`, `addPattern`, `setPatternGrid`, and `SessionFile::load`. Real FL Studio patterns frequently run 32, 64, or more bars.
3. **Bus-to-bus parallel sends (`Source/Session.cpp`, `Source/SessionMixer.cpp`):** `SessionEdits::setSend` rejects `track->isBus`. Buses can route their primary `outputBusId` to another bus, but cannot send in parallel to a reverb/delay return bus.
4. **Bar-aligned tempo map (`Source/Metronome.h`):** `SessionState::tempoChanges` supports one tempo/time-signature change per whole bar. Smooth mid-bar FL tempo automation clips must either be quantized to per-bar steps or backed by a future beat-level tempo ramp extension.

---

## 3. Binary Format & Container Design (`Source/FlpImport.h/.cpp`)

The importer is structured as a strict two-stage pipeline so parsing is completely decoupled from Torqwave session mutation and easy to unit-test and fuzz:

```
  .flp / .zip file
        |
        v
  [Stage 1: FlpParser]  --->  FlpProject (plain C++ intermediate model)
        |                     - header (format, ppq, version string, isUtf16)
        |                     - project metadata (tempo, timeSig, title, comments)
        |                     - channels[] (type, name, samplePath, root, tune, trim, reverse, loop, cut/cutBy, mixerInsert, pluginState)
        |                     - patterns[] (id, name, color, stepNotes[], pianoRollNotes[], editEvents[])
        |                     - arrangements[] -> tracks[], playlistItems[] (pattern/audio/automation placements)
        |                     - mixerInserts[] (name, color, volume, pan, mute, solo, polarity, routes[], fxSlots[])
        |                     - automationClips[] (points[], tension[], minVal, maxVal, targetLinks[])
        |                     - timeMarkers[] (posTicks, name, type)
        v
  [Stage 2: FlpToSession] ---> SessionFile::Loaded + FlpImport::Report
                               - SessionState (tracks, buses, folders, patterns, clips, envelopes, markers)
                               - effects map (trackId -> <EFFECTS> XmlElement)
                               - FlpImport::Report (counts, resolved/missing samples, mapped/skipped plug-ins, warnings)
```

### Stage 1: Binary Parser Requirements (`FlpParser`)
- **Header (`FLhd`):** Verify 4-byte magic `"FLhd"`, chunk length `6`, 2-byte format (`0` = project, `16` = score/preset), 2-byte channel count, and 2-byte `ppq` (must be positive, clamped/validated against overflow; reject SMPTE negative timebases cleanly with an error).
- **Data chunk (`FLdt`):** Verify `"FLdt"` magic and declared byte length clamped to remaining file size.
- **Event stream framing:**
  - Event ID `0..63`: read 1 byte (`uint8_t`).
  - Event ID `64..127`: read 2 bytes little-endian (`uint16_t`).
  - Event ID `128..191`: read 4 bytes little-endian (`uint32_t`).
  - Event ID `192..255`: read 7-bit VLQ length (cap at 5 bytes / remaining buffer size; reject truncated or > 64 MiB single payloads), then slice payload span.
- **String decoding:** Read version event (`199`, always ASCII/UTF-8) to determine `useUtf16 = (major > 11) || (major == 11 && minor >= 5)`. Strip trailing null bytes (`\0` or `\0\0`).
- **Core FLP Event IDs to support:**
  - **Project / Transport:** `17` (time sig numerator / bar length), `18` (steps per beat), `66` (legacy tempo), `156` (fine tempo in milli-BPM, `value / 1000.0`), `194` (title), `195` (comment), `196` (sample path), `199` (FL version), `206` (genre), `207` (author).
  - **Channels:** `64` (new channel), `0` (enabled/mute), `21` (channel type: Sampler=0, TS404=1, Generator=2, Layer=3, AudioClip=4, Automation=5), `22`/`23` (legacy step flags), `97` (target mixer insert), `128` (channel color BGR), `196` (sample filename), `201` (internal plugin DLL name), `203` (display name), `212` (new plugin slot), `213` (plugin state blob / Fruity Wrapper), `215` (channel basic params: pan, vol, pitch, root key, cut/cutBy, reverse, loop), `219` (channel poly/levels/envelope params), `229` (sample trim/time-stretch/pitch params).
  - **Patterns & Notes:** `65` (select current pattern), `150` (pattern color), `193` (pattern name), `224` (Piano Roll note records: tick position, flags, rack channel, tick duration, MIDI key, fine pitch, release, MIDI channel/color, pan, velocity, Mod X, Mod Y), `225` (Pattern Edit Events / init automation).
  - **Playlist & Arrangements:** `233` (modern Playlist items: start tick, pattern/channel index, item length, track index, flags/muted, start offset, end offset, group), `238` (Playlist track info: index, color, icon, enabled/muted, name), `239` (Playlist time markers: position, type/time-sig, name), `241` / `242` (FL 20+ arrangement start / name).
  - **Mixer:** `235` (mixer insert routing bitmask / send matrix), `236` (mixer insert parameters: volume, pan, stereo separation, polarity, mute/solo, send levels), `204` (insert name), `149` (insert color), `212`/`213` (insert FX slots 1..10).
  - **Automation Clips:** `223` (automation clip envelope points: time, value, tension, curve mode, min/max) + `225` / link records binding automation clip channels to mixer/channel/plugin targets.
- **Safety invariants:** Every slice read uses a bounds-checked `ByteReader` (`readU8`, `readU16`, `readU32`, `readF32`, `readF64`, `readSpan`). Hard caps on channel count (2,048), pattern count (4,096), playlist items (100,000), notes per pattern (250,000), and ZIP extracted size (2 GiB total, 10,000 entries, path traversal `..` rejected).

---

## 4. Phased Implementation Plan

### Phase 1: Musical, Pattern & Arrangement MVP

**Goal:** Open real-world `.flp` and `.zip` projects in Torqwave with accurate tempo, time signature, markers, sampler instruments, audio clips, multi-channel linked patterns, playlist placements, and basic mixer routing.

#### 1.1 Codec & Engine Prerequisites
- **Ogg-in-WAV support (`TorqCore/src/audio/codecs/WavCodec.cpp` and/or `Source/AudioFileIO.cpp`):**
  - Detect RIFF `WAVE` files whose `fmt ` tag is `0x674f`, `0x6750`, `0x6751`, `0x6770`, or `0x6771` (or whose `data` chunk starts with `"OggS"`).
  - Wrap the `data` chunk byte slice in a `MemoryInputStream` and decode via `torq::OggVorbisAudioFormat`.
  - Add unit test coverage with a synthetic Ogg-in-WAV container.
- **Raise `SessionPattern::bars` ceiling (`Source/Session.h`, `Source/Session.cpp`, `Source/PatternEditorView.cpp`):**
  - Introduce `static constexpr int maxBars = 256;` on `SessionPattern` (replacing hardcoded `16` clamps in `lengthFrames`, `addPattern`, `setPatternGrid`, `convertNoteClipsToPattern`, and `SessionFile::load`).
  - Keep existing `1..16` bar combo options in `PatternEditorView` and add higher presets (`24`, `32`, `48`, `64`, `128`, `256`) or dynamic bar display so imported long patterns remain editable without clamping or truncating notes.
  - Ensure `SessionFile::save` / `SessionFile::load` round-trips `bars` cleanly with full backward compatibility for existing `.tqsession` files.

#### 1.2 Parser & Sample Resolution (`Source/FlpImport.h/.cpp`)
- Implement `FlpParser::parseBuffer(std::span<const uint8_t>)` and `FlpParser::parseFile(const torq::File&)`.
- Implement `.zip` Zipped Loop Package detection and safe extraction via `torq::ZipFile` into `<zip-stem> Imported Files/` (or a temp/import folder beside the `.zip`, using `Sampler::SavingInto` / relative paths when saved).
- Implement `FlpSampleResolver`:
  - Normalize Windows backslashes (`\`) to host separators.
  - Expand FL path macros (`%FLStudioFactoryData%`, `%FLStudioUserData%`).
  - Search order:
    1. Extracted `.zip` directory (exact relative match, then filename match).
    2. Sibling/relative paths beside the `.flp`.
    3. Exact path on disk (when saved on the same OS).
    4. Auto-detected local FL Studio installation and user data folders (macOS: `/Applications/FL Studio *.app/Contents/Resources/FL/Data/Patches`, `~/Documents/Image-Line/FL Studio/Audio`; Windows: `C:\Program Files\Image-Line\FL Studio *\Data\Patches`, `%USERPROFILE%\Documents\Image-Line\FL Studio\Audio`) plus optional user-provided search folder.
    5. Record unresolved paths in `FlpImport::Report::missingSamples`.

#### 1.3 Session Construction (`FlpToSession`)
- **Timing conversion:** Convert FL ticks to Torqwave session frames via `double beats = (double) ticks / (double) flp.ppq;` -> `tempoMap.frameAtBeatPosition(beats)` so sub-beat timing is exact at any sample rate (default 48 kHz or current session rate).
- **Channel Rack -> Instrument & Audio Tracks:**
  - Each Sampler channel becomes an Instrument Track (`isInstrument = true`, `musical = true`) with a built-in `Torqwave Sampler` (`torqwave:sampler`) `<EFFECTS>` XML containing one `Sampler::Zone` (sample file, `root`, `tune`, `start`/`end`, `reverse`, `loop`, `oneShot`, `choke` from `cut`/`cutBy`, `level`, `pan`).
  - Each non-sampler Generator channel becomes an Instrument Track (name, color, mixer routing preserved; Phase 1 attaches a clean placeholder note in the Import Report and preserves all pattern MIDI).
  - Each Audio Clip channel resolves its audio file (resampled to session rate via `AudioFileIO` cache, loaded once per unique file) and places `SessionClip` instances onto Audio Tracks with `position`, `offset`, `length`, `gainDb`, `muted`, `colour`, and pitch/stretch flags (`SessionClip::Effects::semitones`, `SessionClip::TempoFollow`).
- **Patterns -> `SessionPattern`:**
  - For each non-empty FL Pattern, create a `SessionPattern` with computed `bars` (ceiling of longest note end in bars, at least 1, up to `SessionPattern::maxBars`), `stepsPerBar`, `swing` (mapped from FL global/pattern swing `0..100%` to Torqwave `0.50..0.75`), `name`, and nearest `TrackColours::palette` colour.
  - Convert step-sequencer zero-length notes (`duration == 0`) to 1-step duration (`stepDuration`) and flag the target Sampler zone `oneShot = true`.
  - Populate `PatternChannel` entries per active instrument track (`pitch`, `start`, `length`, `velocity`, `channel` from FL note color `1..16`).
- **Playlist -> Pattern Tracks & Audio Tracks:**
  - Inspect each FL Playlist track; if it holds only pattern clips, create a `SessionTrack` (`isPattern = true`); if only audio clips, create an Audio Track; if mixed, create sibling Pattern Track + Audio Track(s) grouped inside a `SessionTrack` folder (`isFolder = true`) named after the FL Playlist track.
  - Place linked pattern clips (`NoteClip` with `patternId > 0`) preserving FL `position`, `offset` (trimmed clip start), `length` (trimmed/extended clip end), `loopLength` (pattern length when stretched/looped), and `muted`.
- **Basic Mixer Routing:**
  - Apply insert volume (converted from FL mixer gain curve to dB in `[-60, +12]`), pan (`[-1, +1]`), mute, solo, polarity invert, name, and colour.
  - Collapse 1:1 channel-to-insert routes directly onto the channel's Track; create a Torqwave Bus (`addBus()`) for any Mixer Insert receiving multiple channels or acting as a return/submix, wiring `outputBusId` and `SessionSend`s.
  - Apply Insert 0 (Master) gain, mute, and name to Torqwave's Master track.
- **Markers:** Map FL Playlist time markers (`239`) to `SessionState::markers` (and time-signature markers to `SessionState::tempoChanges`).

#### 1.4 UI Entry Points & Import Report (`Source/MainComponent.cpp`)
- Add `File > Import > FL Studio Project (.flp / .zip)...` menu command (`cmdImportFlp`) and accept `.flp` drops onto `MainComponent` / `MultitrackView`.
- Run import asynchronously (or on a progress-reporting worker) and hand the resulting `SessionFile::Loaded` into the existing `openSession` / `engine.loadTrackEffects` flow, marking the session unsaved (`markUnsaved()`) so the user saves cleanly as `.tqsession` without ever modifying the original `.flp`.
- Display a concise **FL Studio Import Report** dialog summarizing:
  - Imported counts: patterns, placed pattern clips, instrument tracks, audio tracks, audio clips, buses, markers.
  - Missing samples list (with path details).
  - Unmapped generators/effects and unsupported features encountered (with clear explanations).

#### 1.5 Phase 1 Tests & Fuzzing
- Add `Tests/FlpImportTests.cpp` (registered in `CMakeLists.txt`, runnable via `TorqwaveTests --flp` and included in `--headless`):
  - Synthetic `.flp` writer helper in test code (no copyrighted assets).
  - Tests for `FLhd`/`FLdt` framing, PPQ 96 and 384, ANSI (FL 11) vs UTF-16LE (FL 20+) strings, milli-BPM tempo, zero-length step sequencer notes + `oneShot`, choke groups, multi-channel patterns > 16 bars, trimmed/offset/looped playlist pattern clips, mixed playlist track splitting, audio clip placements, 1:1 vs shared-bus mixer routing, `.zip` loop package extraction + zip-slip rejection, Ogg-in-WAV decoding, and malformed/truncated inputs.
- Add `Fuzz/FuzzFlpImport.cpp` (wired into `Fuzz/CMakeLists.txt` and `Fuzz/SeedGenerator.cpp`) fuzzing `FlpParser::parseBuffer` and `FlpToSession` under ASan + UBSan.

---

### Phase 2: Automation, Bus-to-Bus Sends, Third-Party Wrappers & Stock FX Translation

**Goal:** Bring over mix automation, complex mixer send routing, installed third-party VST3/CLAP/AU plug-ins with saved state, and translated stock FL effects.

#### 2.1 Acyclic Bus-to-Bus Sends (`Source/Session.h`, `Source/Session.cpp`, `Source/SessionMixer.cpp`)
- Lift the `! track->isBus` restriction in `SessionEdits::setSend` (`Source/Session.cpp`) and add cycle detection using `SessionState::feeds` so a bus cannot send into itself or any upstream bus (preventing feedback loops).
- Update `SessionMixer` topological bus ordering and latency calculation (`Source/SessionMixer.cpp`) to include bus-to-bus `sends` alongside `outputBusId`, keeping block-size-invariant latency compensation and zero audio-thread allocations.
- Update `SessionFile::save` / `SessionFile::load` and `MixScene` to preserve bus sends.
- Add dedicated unit tests in `Tests/` for bus-to-bus send mixing, latency alignment, and cycle rejection.

#### 2.2 Automation Clips & Pattern Edit Events
- **Automation Clip Baking (`event 223` + target links):**
  - Resolve each Automation Clip's target (mixer insert volume/pan, channel volume/pan, tempo, or mapped plug-in parameter).
  - For every Playlist placement of the Automation Clip (respecting clip `position`, `offset`, `length`, and `muted`), map normalized `[0..1]` values through FL's `[min, max]` range and target parameter curve.
  - Resample FL curve modes (Single Curve, Double Curve, Hold, Stairs, Smooth Stairs, Pulse, Wave, Half Sine) with non-zero tension into linear `AutomationPoint` segments (adaptive step density so flat/linear spans stay sparse while steep curves remain smooth within `< 0.5%` error).
  - Merge baked points onto the target track's `volumeEnvelope`, `panEnvelope`, or `effectEnvelopes` (`SessionEdits::setEnvelope`), setting `automationMode = AutomationMode::read`.
  - For Tempo Automation Clips: quantize to bar boundaries into `SessionState::tempoChanges` and note in the Import Report when sub-bar ramps were quantized.
- **Pattern Edit Events (`event 225`):**
  - Translate MIDI CC (0..127) and Pitch Bend events inside patterns into `PatternChannel::lanes` (`ControllerLane`).

#### 2.3 Third-Party Plug-in Matching & State Restoration (Fruity Wrapper `event 213`)
- Parse Fruity Wrapper's binary TLV/chunk payload cleanly to identify:
  - Wrapper format (VST3, CLAP, AU, VST2)
  - Plug-in display name, vendor, binary path/bundle ID, VST3 16-byte FUID / CLAP string ID / AU 4CC triplet
  - Inner raw plug-in state bytes (VST3 `IComponent` / `IEditController` stream, CLAP state blob, AU plist)
- Match against Torqwave's `KnownPluginList` (first by exact format + unique ID, then fallback by normalized plug-in name across installed VST3/CLAP/AU).
- Emit `<PLUGIN>` XML nodes with Base64-encoded state for matched **VST3, CLAP, and AU** plug-ins so `TrackEffects` restores them through the standard `setStateInformation` path.
- For **VST2** plug-ins (deliberately out of scope in `ROADMAP.md`): do not attempt VST2 hosting; optionally report installed VST3/CLAP equivalents by name in the Import Report so the user knows which slots to swap or re-load.
- Sidechain wiring: connect FL mixer 0%-level sidechain routes targeting a track with a sidechain-capable plug-in slot (`TrackEffects::takesSidechain`) to `SessionTrack::sidechains`.

#### 2.4 FL Stock Effect Translation (`Source/FlpEffectMap.cpp`)
Translate the most common FL Studio stock effects onto Torqwave's built-in plug-ins (`Source/BuiltInEffects.h`, `Source/CreativeEffects.h`), preserving slot order and bypass state:

| FL Stock Effect | Torqwave Built-In Target | Mapped Parameters |
| :--- | :--- | :--- |
| Fruity Parametric EQ 2 | `torqwave:parametric-eq` (up to 5 active bands; chain 2 instances if 6-7 active bands) | Band enable, filter type (bell/shelf/HP/LP), frequency, gain dB, Q |
| Fruity Reverb 2 | `torqwave:reverb` | Pre-delay, decay, room size, damping, low/high cut, wet/dry mix |
| Fruity Convolver | `torqwave:convolution-reverb` | Impulse response sample path (if resolved), wet/dry, pre-delay |
| Fruity Delay 2 / Delay 3 | `torqwave:delay` | Tempo sync/time, feedback, stereo/ping-pong mode, filter cutoffs, wet/dry |
| Fruity Compressor / Limiter | `torqwave:compressor` / `torqwave:limiter` | Threshold, ratio, attack, release, knee, makeup gain / ceiling |
| Fruity Multiband Compressor / Maximus | `torqwave:multiband-compressor` | Crossover frequencies, band thresholds/ratios/gains |
| Fruity Chorus / Flanger / Phaser | `torqwave:chorus` / `torqwave:flanger` / `torqwave:phaser` | Rate, depth, feedback, stereo spread, mix |
| Fruity Fast Dist / Blood Overdrive / WaveShaper | `torqwave:distortion` | Drive, tone/filter, mode, output trim, mix |
| Gross Beat (Volume slot) | `torqwave:volume-shaper` | 8-step rhythmic volume curve, tempo division, mix |
| Fruity Balance / Stereo Shaper | Track `gainDb` / `pan` / `invertPolarity` or `torqwave:multiband-width` | Level, pan, phase invert, stereo width |

Unmapped FL stock effects (e.g., Patcher, Vocodex, Effector, ZGameEditor) are skipped cleanly and listed with their mixer insert and slot number in the Import Report.

#### 2.5 Phase 2 Tests & Verification
- Extend `Tests/FlpImportTests.cpp` with synthetic tests for Automation Clip curve baking (linear, hold, curved tension, repeated/trimmed placements), Pattern Edit Events -> `ControllerLane`, bus-to-bus sends + latency + cycle rejection, Fruity Wrapper TLV parsing (VST3/CLAP/AU/VST2 classification and state extraction), and stock FX parameter translation.
- Extend `Fuzz/FuzzFlpImport.cpp` to exercise Fruity Wrapper, Automation Clip, and stock FX decoders under ASan + UBSan.

---

### Phase 3: Multi-Arrangement, Multi-Pad Instruments & Power-User Polish

**Goal:** Handle advanced FL Studio project structures and streamline missing-media recovery.

#### 3.1 FL 20+ Multiple Arrangements (`events 241 / 242`)
- When a `.flp` contains more than one Playlist Arrangement, present a lightweight picker on import letting the user choose:
  - Import a specific Arrangement (defaulting to the active arrangement), or
  - Import all Arrangements sequentially as named `ArrangerSection` blocks (`Source/Session.h`) separated by clean bar boundaries.

#### 3.2 Multi-Zone & Specialized FL Generators
- **FPC -> `Basic Drums` (`torqwave:basic-drums`) or multi-zone `Torqwave Sampler`:** Map FPC pad notes, velocity layers, pad gain/pan, mute/cut groups, and per-pad mixer offset outputs (mapping to `DrumMachine::Settings::outputBus` where multi-out is used).
- **Slicex / Fruity Slicer -> `Torqwave Sampler`:** Map slice regions/markers across consecutive MIDI keys (`lowKey == highKey`, `start`/`end` sample frames, `oneShot`) so sliced breakbeat patterns play immediately.
- **FL Layer Channel:** Either wire child instrument tracks via `SessionTrack::midiFromTrackId` (for single-child / MIDI pass-through) or fan out the Layer channel's pattern notes to each child instrument track inside `SessionPattern`.
- **3xOsc -> `WaveSynth` (`torqwave:basic-synth`):** Map oscillators 1-3 waveform shapes (sine, triangle, square, saw, rounded saw, noise), coarse/fine detune, stereo detune, relative mix levels, and volume/filter envelopes onto `WaveSynth` parameters without modifying `WaveSynth` DSP (verified with `TorqwaveTests --synth-identity`).

#### 3.3 Expressive Note & Sample Relink Polish
- **Monophonic FL Slide Notes -> Pitch Bend (optional toggle):** On channels with non-overlapping notes containing FL slide-note flags, optionally synthesize a `ControllerLane::pitchBend` ramp spanning the slide note's duration (`+/- 12` semitone range) and log the conversion in the Import Report.
- **Interactive Missing-Sample Relinker:** Upgrade the Import Report's missing-sample section with a **"Locate Folder..."** button that scans a user-chosen directory (matching by filename and relative suffix) and hot-reloads resolved clips and `Sampler` zones in place, similar to `SessionCollect` / `Sampler::findFile`.

#### 3.4 Phase 3 Tests
- Add synthetic fixtures in `Tests/FlpImportTests.cpp` for multi-arrangement `.flp` files, FPC pad/layer mapping, Slicex slice-zone mapping, Layer fan-out, `3xOsc` -> `WaveSynth` mapping, and monophonic slide-note -> `ControllerLane::pitchBend` synthesis.
- Run `TorqwaveTests --synth-identity` to confirm 100% sample-for-sample identity on all existing `WaveSynth` patches and presets.

---

## 5. File Inventory (New & Modified)

### New Files
- `Source/FlpImport.h` / `Source/FlpImport.cpp`: Clean-room `.flp`/`.zip` binary parser, sample resolver, `FlpToSession` converter, and Import Report data model.
- `Source/FlpEffectMap.h` / `Source/FlpEffectMap.cpp` (Phase 2): Fruity Wrapper decoder + FL stock FX and `3xOsc` parameter translators.
- `Tests/FlpImportTests.cpp`: Unit & integration tests with in-memory synthetic `.flp`/`.zip` generator.
- `Fuzz/FuzzFlpImport.cpp`: Coverage-guided ASan + UBSan fuzzer for the `.flp`/`.zip` parser and converter.

### Modified Files
- `TorqCore/src/audio/codecs/WavCodec.cpp` (or `Source/AudioFileIO.cpp`): Ogg-in-WAV (`0x6770`/`0x6771`/`0x674f`-`0x6751`) fallback to `OggVorbisAudioFormat`.
- `Source/Session.h` / `Source/Session.cpp`: Raise `SessionPattern::bars` ceiling (`1..256`), and in Phase 2 allow acyclic bus-to-bus `SessionSend`s.
- `Source/SessionMixer.cpp` (Phase 2): Topological ordering and latency compensation for bus-to-bus sends.
- `Source/PatternEditorView.h` / `Source/PatternEditorView.cpp`: Support bar counts > 16 cleanly in the pattern toolbar and grid view.
- `Source/MainComponent.h` / `Source/MainComponent.cpp`: `File > Import > FL Studio Project (.flp / .zip)...` command, `.flp` drag-and-drop, Import Report dialog, and Phase 3 arrangement picker / folder relinker.
- `CMakeLists.txt` and `Fuzz/CMakeLists.txt` / `Fuzz/SeedGenerator.cpp`: Wire new source files, tests, and fuzzer target.
- Documentation updates (when shipping): `docs/guide/`, `docs/TESTING.md`, `CHANGELOG.md`, `README.md`, `Source/AiAssistant.cpp`, and `docs/compare/data/snapshots/<version>.json`.

---

## 6. Explicit Non-Goals & Honest Limitations

- **Encrypted / DRM-protected `.flp` files or encrypted third-party sample packs:** Refused cleanly with an explanatory error; Torqwave will never attempt to bypass DRM or encryption.
- **Legacy VST2 plug-in hosting:** Out of scope per `ROADMAP.md`. VST2 slots in Fruity Wrapper are reported clearly in the Import Report rather than hosted.
- **Bit-identical sound reproduction of proprietary FL synths & complex FX:** Sytrus, Harmor, FLEX, Sakura, Ogun, Morphine, Vocodex, Patcher, and Edison internal DSP cannot be reproduced natively. Their tracks, MIDI patterns, routing, and automation remain intact so the user can assign any built-in or third-party VST3/CLAP/AU instrument.
- **Live Performance Mode & ZGameEditor Visualizer:** Out of scope; ignored with a warning if present.
- **FL-native polyphonic per-note slides / per-note pan / Mod X/Y:** Not part of standard MIDI 1.0 or `ClipNote`; Phase 3 offers optional monophonic slide-to-pitch-bend conversion, and polyphonic per-note expressions are reported honestly.

---

## 7. Verification & Release Checklist (Across All Phases)

1. **Automated headless test suite:** `TorqwaveTests --flp` and full `TorqwaveTests --headless` passing on:
   - macOS `arm64` and `x86_64` (Rosetta) via `Scripts/package.sh`
   - Windows `x64` (`windows-2025` / local build host)
   - Linux `x86_64` (`ubuntu-24.04` under `xvfb-run`)
2. **Fuzzing:** Run `fuzz_flp_import` under ASan + UBSan for >= 100M executions with 0 crashes, 0 leaks, and 0 UB findings.
3. **Synth bit-identity:** Run `TorqwaveTests --synth-identity` on an optimized release build.
4. **Manual real-world verification:** Test against a diverse set of user-owned FL Studio 11, 12, 20, 21, and 24 `.flp` and `.zip` projects (drum-loop step patterns, multi-channel piano roll songs, trimmed/looped playlist clips, Ogg-in-WAV factory drums, audio stems, automation clips, and VST3/CLAP plug-ins), never committing user projects to the repo.

---

## 8. Open Decisions Before Starting Phase 1

1. **Phase-by-phase PRs vs. single mega-PR:** Recommended to ship **Phase 1**, **Phase 2**, and **Phase 3** as three separate, independently testable PRs so each milestone can be fuzzed and verified on macOS, Windows, and Linux cleanly.
2. **Default sample extraction location for `.zip` loop packages:** Extract beside the `.zip` into `<ProjectName> Imported Files/` (recommended, keeps relative paths intact when saving `.tqsession`) vs. extracting into `~/Music/Torqwave/Samples/Imported/<ProjectName>/`.
3. **Placeholder instrument for unmapped FL native synths (Sytrus, Harmor, FLEX):** Leave the Instrument Track empty (MIDI intact, ready for user's synth, recommended) vs. insert a default `Torqwave Synth` init patch so the project plays audio immediately on press of Play.
