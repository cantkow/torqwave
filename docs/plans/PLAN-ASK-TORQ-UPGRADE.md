# Plan: Ask Torq Upgrade ("A typed request becomes edits")

A formal implementation plan to upgrade Torqwave's Ask Torq assistant from experimental single-server beta to a fast, inspectable, offline-capable command and AI planning suite across Files, Multitrack Sessions, Patterns, and 3D Spatial mixing.

Status: **Implementing on branch `feature/ask-torq-upgrade`.**

---

## 1. Goal & Principles

- **Works out of the box with zero LLM setup:** Direct, unambiguous typed commands execute locally through a deterministic C++ command planner with zero external server required, while open-ended creative or multi-step reasoning routes to the user's configured OpenAI-compatible local server.
- **Zero telemetry and zero background network calls:** No analytics, no bundled model weights, and zero automatic network probing. Local server detection runs only when the user explicitly clicks **Detect Local** in `Settings > AI`.
- **Single-turn planning with granular control:** Users can add, parameterize, and automate track effects in one plan, audition proposed plans (A/B), inspect exact before/after diffs, and check or uncheck individual plan steps before clicking **Apply**.
- **Full coverage of 0.23.0-0.26.0 DAW features:** Patterns (Channel Rack + Pattern Tracks up to 256 bars), 3D Spatial / ADM BWF, acyclic bus-to-bus sends, ducking, sidechains, instrument replacement, and offline mix measurement.

---

## 2. Architecture & Five Implementation Pillars

### Pillar 1: Session Tool Expansion (`Source/AiSession.h`, `Source/AiSession.cpp`, `Source/AiWorkspace.cpp`)
1. **Single-turn Add + Configure + Automate FX Chains:**
   - Assign deterministic negative/provisional planned slot IDs (or tracked `tempSlotId` handles `>= 0x80000000u`) when `add_track_effect` adds a plug-in in the plan.
   - Populate parameter metadata immediately for Torqwave built-in plug-ins (and catalogue-known plug-ins when available) on the planned `Slot`, allowing `list_effect_parameters`, `set_track_effect`, and `set_automation` to target the newly added effect in the same turn.
   - Update `Ai::applyChainChange` to return a `std::map<torq::uint32, torq::uint32>` mapping provisional slot IDs to live `TrackEffects` slot IDs, and remap any `EffectEnvelope::slotId` and `Sidechain::slotId` in the applied `SessionState` automatically.
2. **Multi-Channel Pattern Tools:**
   - `list_patterns`: returns all `SessionPattern`s (id, name, bars, stepsPerBar, swing, active channels, placed clip count).
   - `create_pattern`: creates a `SessionPattern` (name, bars 1..256, stepsPerBar 8/12/16/24/32, swing 0.5..0.75).
   - `set_pattern_grid`: updates bars, stepsPerBar, and swing on an existing pattern.
   - `set_pattern_steps`: sets Channel Rack steps for a `(pattern, track)` using either a step index list (`[0, 4, 8, 12]`) or a concise grid string (`"x...x...x...x..."`, uppercase `X` accented velocity, `x` normal, `.`/`-` off) with optional pitch and velocity.
   - `set_pattern_notes`: writes full Piano Roll notes into a `(pattern, track)` channel.
   - `place_pattern`: places a linked pattern clip (`SessionEdits::placePattern`) on a named/new Pattern Track at a bar or time with optional repeats.
   - `clone_pattern` and `split_pattern_by_channel`: invokes `SessionEdits::clonePattern` and `SessionEdits::splitPatternByChannel`.
3. **3D Spatial & ADM BWF Tools:**
   - `set_spatial_mode`: toggles `SessionState::spatial` and sets `SpatialMonitorMode` (`stereo`, `binaural`, `5.1`, `5.1.4`, `7.1`, `7.1.2`, `7.1.4`, `9.1.6`).
   - `set_track_spatial`: configures `SpatialRole` (`bed`/`object`), `SurroundPan` (`x`, `y`, `z`, `width`, `size`, `lfe_db`, `cartesian`), `BinauralMode` (`off`/`near`/`mid`/`far`), and `spatialObjectStereo`.
   - Extend `set_automation` targets to include `surround_x`, `surround_y`, `surround_z`, `surround_width`, `surround_size`, and `lfe`.
4. **Routing, Ducking, Sidechain & Instrument Replacement:**
   - `set_ducking`: configures or disables `SessionTrack::ducking` (key track, amount dB, threshold dB, attack ms, release ms).
   - `set_sidechain`: connects or removes `SessionTrack::sidechains` (target track, effect slot/name, key track).
   - `set_send`: supports acyclic bus-to-bus sends via `SessionEdits::setSend`.
   - `set_instrument`: supports replacing an existing instrument on a track (in addition to loading on an empty instrument track or switching presets).

### Pillar 2: Zero-LLM Built-In Offline Command Planner (`Source/AiDirectPlanner.h`, `Source/AiDirectPlanner.cpp`)
- Clean-room deterministic parser executing through `Ai::Workspace::run(...)` (same validation, undo, diffing, and safety as LLM plans).
- Supports compound multi-step sentences separated by `and`, `then`, `;`, or `,` across:
  - **File mode:** normalize peak (dB) or loudness (LUFS), adjust gain (+/- dB), fade in/out (s or ms), trim silence, remove 50/60 Hz hum, denoise/adaptive noise reduction, repair clipping, click/mouth de-click, reverse, silence/mute range, crop, add marker/region, and open any panel.
  - **Session mode:** set tempo (BPM) and time signature (`N/4`), add audio/instrument/bus/folder/pattern track, mute/unmute/solo/unsolo track, set or nudge track gain (dB), pan track (left/right/center/%), route track output to bus, send track/bus to bus (dB), duck track under key track, add built-in FX to track, create N-bar pattern (including quick rhythmic presets like 4-on-the-floor), enable 3D spatial / monitor mode, set track spatial role / height Z / binaural distance, store/recall mixer scene, and open any panel.
- When no LLM is configured in `Settings > AI`, Ask Torq opens directly in built-in offline command mode and runs matched commands immediately (explaining clearly if an open-ended creative request needs a local LLM in `Settings > AI`).

### Pillar 3: Session Mix Measurement & Plan A/B Audition (`Source/AiSession.cpp`, `Source/AiAssistant.h/.cpp`, `Source/MainComponent.cpp`)
- **`measure_session_range` (Session Look/Try tool):** Renders a bounded range (up to 30 seconds) of the working-copy `SessionState` offline via `SessionMixer` and reports:
  - Master integrated LUFS (`Loudness`), true peak (dBTP), peak dBFS, RMS dBFS, crest factor, and stereo correlation.
  - Per-track peak/RMS/LUFS contributions.
  - Optional two-track **spectral masking clash report** (`compare_tracks: [trackA, trackB]`) measuring band energy and overlap across Sub (20-80 Hz), Low (80-250 Hz), Low-Mid (250-800 Hz), Mid (800-3k Hz), and High (3k-16k Hz).
- **Plan Audition (`Audition` / `Stop` in `AskPanel`):** Allows auditioning a proposed file plan (and toggling Original vs. Planned audio) before clicking **Apply**.

### Pillar 4: Granular Plan Checkboxes, Diffs & Small-Model Coercion (`Source/AiWorkspace.h/.cpp`, `Source/AiAssistant.h/.cpp`)
- **Structured `PlanStep` tracking:** Each mutating tool call records `{ description, diff, tool, argsJson, enabled }`.
- **Per-step checkboxes in `AskPanel`:** Users can uncheck individual steps in a proposed plan before clicking **Apply**. When a subset of steps is checked, `AskPanel` replays only the checked tool calls onto a fresh `Workspace::Start` copy and applies the resulting state cleanly as one undo step.
- **Tool-call argument coercion (`Ai::coerceToolArguments`):** Strips accidental markdown code fences, coerces boolean strings (`"true"`/`"false"`), and extracts numeric values from unit-suffixed strings (`"-6 dB"`, `"128 BPM"`, `"50%"`, `"1.2 kHz"`) when a tool expects a number, improving reliability for smaller 7B-14B local models.

### Pillar 5: User-Initiated "Detect Local" Server Discovery & Expanded Tests (`Source/AiAssistant.cpp`, `Source/AiClient.h/.cpp`, `Tests/AiTests.cpp`, `docs/AI.md`)
- **`Detect Local` button in `Ai::SettingsView` (`Settings > AI`):** Probes `http://localhost:11434/v1` (Ollama), `http://localhost:1234/v1` (LM Studio), and `http://localhost:8080/v1` (llama.cpp) with a short connect timeout **strictly on button click** (zero automatic/background network calls), selecting the first live server and populating its models list.
- **Headless Test Suite (`Tests/AiTests.cpp`):** Adds deterministic offline unit tests covering all 5 pillars (zero network dependency, passing on macOS, Linux, and Windows).

---

## 3. File Inventory

### New Files
- `docs/plans/PLAN-ASK-TORQ-UPGRADE.md`
- `Source/AiDirectPlanner.h` / `Source/AiDirectPlanner.cpp`

### Modified Files
- `CMakeLists.txt` (add `Source/AiDirectPlanner.cpp`)
- `Source/AiSession.h` / `Source/AiSession.cpp` (single-turn FX slot handles, Pattern tools, 3D Spatial tools, Ducking/Sidechain, instrument replace, `measure_session_range`)
- `Source/AiWorkspace.h` / `Source/AiWorkspace.cpp` (structured `PlanStep` with diffs & replay, argument coercion, `applyChainChange` provisional slot remapping)
- `Source/AiClient.h` / `Source/AiClient.cpp` (short-timeout `probeLocalServer` helper used strictly by user-initiated Detect Local)
- `Source/AiAssistant.h` / `Source/AiAssistant.cpp` (offline DirectPlanner mode in `Agent`/`AskPanel`, per-step checkboxes + selective replay, Audition toggle, `Detect Local` button in `SettingsView`)
- `Source/MainComponent.cpp` (allow Ask Torq to open without LLM in offline command mode, wire Audition callback, remap provisional slot IDs after `applyChainChange`)
- `Tests/AiTests.cpp` (comprehensive unit tests for all 5 pillars)
- `docs/AI.md` (document new tools, offline direct command mode, selective apply, and Detect Local)
