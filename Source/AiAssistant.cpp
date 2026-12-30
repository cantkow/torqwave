#include "AiAssistant.h"
#include "AiDirectPlanner.h"
#include "AiKeychain.h"
#include "Theme.h"

namespace Ai
{
namespace
{
    torq::var message (const torq::String& role, const torq::String& content)
    {
        auto m = std::make_unique<torq::DynamicObject>();
        m->setProperty ("role", role);
        m->setProperty ("content", content);
        return torq::var (m.release());
    }

    torq::String savedKey (const Settings& s)
    {
        const auto key = AiKeychain::load (s.keyAccount().toStdString());
        return key ? torq::String::fromUTF8 (key->c_str(), (int) key->size()) : torq::String();
    }

    /** A tool call as a line for the log: its name and its arguments, compactly. */
    torq::String callText (const torq::String& tool, const torq::String& arguments)
    {
        torq::var args;
        torq::JSON::parse (arguments, args);
        const auto compact = args.isObject() && args.getDynamicObject()->getProperties().isEmpty() ? torq::String()
                                                                                                    : " " + torq::JSON::toString (args, true);
        return tool + compact.substring (0, 300);
    }

    /** Whether Apply makes the whole plan as one undo step: rack changes, instrument loads, track effects and renders
        are made after it, outside that step. */
    bool allInOneStep (const Workspace& w)
    {
        return ! w.rackChanged() && w.getInstrumentLoads().empty() && w.getVoiceLoads().empty() && w.getChainChanges().empty() && w.getRenders().empty()
               && w.getSynthChanges().empty();
    }
}

//==============================================================================
namespace
{
    /** The requests made in any Ask Torq window while the program runs, oldest first. */
    torq::StringArray& asked()
    {
        static torq::StringArray requests;
        return requests;
    }

    torq::String thousands (int n)
    {
        auto digits = torq::String (n);

        for (int i = digits.length() - 3; i > 0; i -= 3)
            digits = digits.substring (0, i) + "," + digits.substring (i);

        return digits;
    }
}

torq::String Usage::text() const
{
    torq::String t;
    t << "Context: " << (estimated ? "about " : "") << thousands (contextTokens);

    if (window > 0)
        t << " of " << thousands (window) << " tokens (" << torq::roundToInt (100.0 * share()) << " %)";
    else
        t << " tokens (the server doesn't say the model's limit)";

    if (estimated)
        t << ", estimated: the server sent no count";

    t << ". Answers: " << thousands (answerTokens) << " tokens in " << rounds << (rounds == 1 ? " round" : " rounds")
      << ". Sent with a request: the last " << maxTurnsSent << " before it, " << maxAnswerSent << " characters of each answer.";
    return t;
}

torq::String Turn::said() const
{
    return answer.substring (0, maxAnswerSent).trim();
}

torq::String Turn::after() const
{
    torq::String text;

    if (! plan.isEmpty())
    {
        text << "The plan shown for the request before this: ";

        for (int i = 0; i < torq::jmin (plan.size(), maxPlanStepsSent); ++i)
            text << (i + 1) << ". " << plan[i] << (i + 1 < plan.size() ? "; " : "");

        if (plan.size() > maxPlanStepsSent)
            text << " and " << (plan.size() - maxPlanStepsSent) << " more";

        text << ". ";
    }

    switch (outcome)
    {
        case Outcome::applied:    text << "The user applied it: those changes are made."; break;
        case Outcome::discarded:  text << "The user discarded it: nothing was changed."; break;
        case Outcome::pending:    text << "The user did not apply it: nothing was changed."; break;
        case Outcome::none:       break;
    }

    return text.isEmpty() ? text : "[" + text.trim() + "]";
}

torq::String releaseNotesFor()
{
    return "0.29.0";
}

bool asksAboutRelease (const torq::String& request)
{
    const auto r = request.toLowerCase();

    for (auto* words : { "what's new", "whats new", "what is new", "new in ", "new feature", "version", "release", "changelog", "change log", "what changed" })
        if (r.contains (words))
            return true;

    return false;
}

torq::String aboutThisRelease (bool withNotes)
{
    const torq::String line ("This is Torqwave " TORQ_APPLICATION_VERSION_STRING ", a free, open-source audio editor and DAW.");

    if (! withNotes)
        return line;

    return line + " The user may be asking about the program, not for a change: then answer from these notes in a few lines, make no changes, and "
           "say the full list is the changelog at https://github.com/cantkow/torqwave/blob/main/CHANGELOG.md. "
           "New in 0.29.0: Audacity-Style Keys, Interactive Color Palette Configurator, iPhone Duo dual-screen support, Audacity-alternative positioning, and 6 CWE-190 security hardening fixes (#179). "
           "Added a built-in Audacity-Style Keys preset under Window > Keyboard Shortcuts... > Key Sets... (21 Audacity manual bindings including R Record, L/Shift-L/Option-Shift-L Loop, Cmd-1/Cmd-3/Cmd-F/Cmd-E Zoom, Cmd-L Silence, Z Zero Crossings, Cmd-R Repeat Last Effect, Cmd-B Add Marker/Region, Cmd-I Split Clip, Shift-Cmd-I Import Audio, and Shift-Cmd-U Unmute All, audited by Scripts/check_commands.py alongside Audition-Style Keys); "
           "added an interactive Color Palette Configurator in Settings > Look (PaletteEditor: 12 curated WCAG-verified studio palettes, offline .tqtheme JSON save/import/export with path-traversal and symlink guards, 10 base themes, 9 WCAG-verified accent pills, 7 waveform modes including Match Accent, Simple 5-role customizer with automatic luminance ramp derivation, collapsible Advanced 28-token drawer, embedded HSV + hex picker for desktop and iPadOS/iOS touch, live mini console preview, Theme::audit() WCAG contrast check, Auto-Fix Contrast, and per-workspace palette persistence); "
           "added native iPhone Duo dual-screen mode support alongside iPadOS 17+ (universal UIDeviceFamily 1,2 source build via Scripts/build-ios.sh, scene-bound iOS 27 CADisplayLink, live fold/unfold geometry and safe-area reflow, dynamic Retina scale sync, and dual-screen adaptive dock splits for folded, unfolded portrait, and unfolded landscape layouts); "
           "fixed 6 CWE-190 32-bit wraparound and OOM variants caught by the fuzz gate (#179: PluginImportHelper tq2c u32 wrap, TorqCore Midi u32 header/skip wrap, FlacCodec, WireFormat legacy Base64 OOM prefix, and Vst2Host, expanding Fuzz/SecurityInvariantTests to 10/10 ASan+UBSan contracts and Scripts/variant_hunt.py to 548 C/C++ files with 0 findings); "
           "reframed the README and website around Torqwave's original goal as a modern, offline, open-source alternative to Audacity that grows into a full DAW, with a dedicated first-party-cited Torqwave vs. Audacity page at torqwave.c21r.com/vs-audacity/. "
           "0.28.3: Verification-by-Design security gate and importer hardening (#178). "
           "Fixed a uint64_t unsigned subtraction underflow in DawProjectImport::parseArchiveBuffer (and its streaming sibling in FlpImport) that bypassed the 2 GiB ZIP bomb cap on 3 GiB uint32_t entries, "
           "enforced fail-closed relative plus canonical symlink containment (resolveContainedChild) on non-external DAWproject plugin states and audio clips, gated absolute host path reads in FlpImport::SampleResolver on allowHostFlScan and contained FL macro lookups, and contained SFZ sample= paths inside baseFolder; "
           "added Scripts/variant_hunt.py (546 C/C++ files, 0 findings), Fuzz/SecurityInvariantTests.cpp, Scripts/verify_security.sh, and .github/workflows/security-gate.yml. "
           "0.28.2: Torqwave Synth utility row, live MIDI routing and timestamp fixes, and ownership/mirror updates (#176, #177). "
           "WaveSynthEditor now splits User Presets (left) and Audition controls (right) into a dedicated 36 px second utility row (designHeight 808 -> 852) so the user-presets dropdown is wide and clearly labeled instead of crushed to 10 px, while EffectPresets::Bar groups preset controls and audition controls cleanly with tooltips (#176); "
           "tq::MidiMessageCollector now anchors high uptime timestamps and re-anchors across idle gaps or clock drift in double precision so brief mouse clicks inside one 512-sample block do not collapse to a zero-length note at sample 511, MainComponent::showEditor() and PluginEditorWindow route and focus instrument windows immediately (clearing stale auditionTrack on strip clicks and routing directly to the clicked window), MidiIn::Live tracks noteQuietFrames separately from keepSounding() and releases track-0 latches immediately, and InstrumentKeys::Strip shows an amber warning when a track is muted, silenced by another track's solo, or has no open audio output device (#177); "
           "repository URLs, copyright notices (macOS, Windows, iPadOS, and About Torqwave, plus removing the stale JUCE reference from About Torqwave), and canonical torqwave.c21r.com site endpoints are updated for cantkow/torqwave, with automated Cloudflare Workers mirror deployment on push and release (.github/workflows/cloudflare-mirror.yml). "
           "0.28.1: Output latency compensation, live iPadOS route-change refresh, and latency-compensated MIDI capture (#175). "
           "AudioEngine::deviceOutputDelay() now honors OS-reported output latency on macOS, iPadOS, and Windows (keeping the Linux ALSA/PipeWire correction) instead of returning 0, plus a persisted -500..+500 ms manual Output latency offset slider in Settings > Audio (applied to playhead, video sync, MIDI out, MIDI capture, round-trip recording alignment, and the footer latency readout, floored at 0); "
           "AudioSessionHalIos now notifies AudioEngine via audioRouteChanged() whenever the iPadOS route, port name, format, or reported latency changes (atomic latency fields, > 2-sample buffer rounding tolerance, emitted outside lifecycleMutex, and updating latency without rebuilding the audio graph when only latency changed); "
           "and live MIDI recording and retrospective Capture MIDI now stamp notes against the heard frame (with beat-1 clamping and song/pattern loop wrapping, and finishRecordingNotes() closing held notes at getHeardFrame()), with regression tests in PlayheadTests. "
           "0.28.0: Native iPadOS 17+ port, Direction A Console Precision UI redesign, and iPadOS sleep/wake audio recovery (#174), continuing studio dogfooding toward 1.0.0. "
           "Native iPadOS 17+ app (iPad-only, built from source via Scripts/build-ios.sh, unsigned by default, plus native Metal/UIKit rendering, AVAudioSession + RemoteIO audio, AUv3 plug-in hosting, and AVFoundation video/codec support); "
           "native iPadOS multi-touch gestures (two-finger pan with simultaneous pinch-to-zoom, 450 ms long-press right-click with haptic feedback, 34 pt touch menu rows, 36x30 close buttons, and native 1.0x floating window reflow across orientation changes, Split View, and Stage Manager) plus Save a Copy with Audio via the native iPadOS Share / AirDrop sheet (UIActivityViewController); "
           "Direction A: Console Precision visual redesign pass across the entire DAW shell unifying it with Torqwave Synth (deep machined anodized Dark palette, #ff5c1f Hot Orange default accent for new installs, quiet ghost utilities, recessed Dock tab rails with vertical hot-orange active indicators, unified OLED transport deck with green play and red record LEDs, single-row 28 px bottom footer rail at >= 900 px, auto-hidden empty No clip selected bar and Home EditorBar, rotary pan dials with live readouts and clean 0.0 dB gain bars, Mixer printed dB graticules +6/0/-12/-36 with peak-hold caps, tinted scribble wells, and hot-orange Master stripe, and full-bleed Home Launch Hub with 4 QUICK START tiles); "
           "iPadOS sleep/wake audio recovery (#174) serializing AVAudioSession and RemoteIO lifecycle recovery across foreground/wake, interruption, route-change (with CategoryChange loop guard), and mediaserverd reset notifications, with automatic RemoteIO recreation, transient wake retry, a 320 ms renderCount watchdog, and CADisplayLink resume on scene activation; "
           "and Windows/Linux CI test stabilization while growing clean-room zero-JUCE TorqCore to 57,474 LOC and keeping 32.87B+ ASan+UBSan fuzz runs (12/12 fixed, 0 open crashes), 100% WaveSynth bit-identity, and Zero Telemetry & Zero Tracking. "
           "0.27.4: Continuing daily studio dogfooding toward a 1.0.0 release. "
           "Full 4-tier Hardware Console UI beautification pass across all 10 themes (machined beveled buttons with connected-edge pills, beveled ComboBoxes, elevated rounded popup menus and tooltips, grouped transport button trays with LED glows, recessed OLED clock readout, ambient track-stripe washes, gradient clips, fused Mixer M/Phase/S banks, Master bay Hot Orange framing, dB-ticked LED-segmented meters, full-bleed TORQ WAVE Home screen, and card-grouped Settings with active orange sidebar indicator); "
           "default-on 60 Hz Frame-Accurate Video Sync with sub-block seqlock audio clock interpolation, macOS AVPlayer host-clock anchoring (0.0 ms drift) and muted-audio track suppression, Windows/Linux FramePlayer external audio-clock pacing with smooth inter-frame clock interpolation, and a -250..+250 ms Video sync offset slider in Settings > Playback; "
           "Pattern Library direct editing inside the Patterns panel (double-click, Enter, or header Edit button opens and edits directly in Pattern Editor in PAT mode, plus Load into Pattern:Channel, Edit in Sequencer, Rename, and Move to Trash); "
           "Pattern Editor UX polish (toolbar Key picker with Major/Minor/Modes/Custom Key and one-click Transpose Pattern/Channel, pitch-labeled step pads with hover/tooltips, direct scroll-wheel pitch/octave/velocity editing without flipping out of Step Pads, Mini/Steps toggle, and click-to-add steps in Graph Vel/Pitch); "
           "and FUZZ-012 TrueType compound-glyph fan-out DoS fix (componentBudget=128, pointBudget=16384; 20,485 ms -> 1 ms) alongside 32.87B+ cumulative ASan+UBSan fuzz runs across 10 targets (12/12 fixed, 169/169 artifacts replayed, 0 open crashes) while keeping Zero Telemetry & Zero Tracking. "
           "0.27.3: Additive multi-solo by default (Alt-click for optional exclusive solo) that leaves non-soloed M buttons and clips untinted, cascades S onto all tracks inside a soloed folder/VCA (allowing individual children to be unsoloed immediately while siblings keep playing), and enforces strict Mute/Solo mutual exclusivity on the same track; "
           "mouse scroll-wheel adjustment on every slider across Track Headers, Mixer, Sends, Track Inspector, Settings, and plug-in UIs with exact 0.1 dB / 1% Shift+Scroll fine precision and macOS Natural Scrolling support; "
           "repo-wide stuck mouse cursor fix across all 12 dynamic-cursor views and macOS/Windows/Linux platform peers (mouseExit cursor resets and leaf control cursor isolation); "
           "Pattern Library save workflow overhaul moving Save to Pattern Library near the top of right-click menus, syncing XML display names with auto-numbered filenames (no duplicate Pattern 1 - Cartridge Comp entries), and adding a Save-as-New / Overwrite Existing dialog with folder selection; "
           "and 64-byte-aligned macOS vDSP FFT scratch buffers for 100% bit-identical spectral processing. "
           "0.27.2: Exclusive track/folder/group solo groundwork, Pattern Library double-click clip assignment onto newly created tracks, auto-clearing meter clip indicators across Track Headers/Mixer/transport output meter, and immediate live Limiter ceiling clamping. "
           "0.27.1: Plug-in FX Slot Usability Overhaul across every effects surface (Track FX popover, Track Inspector, Master Bus Effects, File Effects Rack, and Mixer channel strips): "
           "atomic in-place plug-in slot swapping via an attached dropdown menu on every slot (keeping exact chain order without deleting and re-arranging), "
           "mouse drag-and-drop reordering with a tactile drag grip and live Torqwave Hot Orange insertion bar, "
           "full Effects (FX) section inside Track Inspector (+ Add, bypass, click-to-open, swap/sidechain/reorder dropdown, drag-to-reorder, and one-click remove), "
           "and an FX rack popover button on every Mixer channel strip showing active effect count, while keeping Zero Telemetry & Zero Tracking. "
           "0.27.0: Clean-room DAWproject (.dawproject v1.0) open-standard project import and export (File > Import DAWproject... / Multitrack > Render and Export > Export DAWproject..., compatible with Cubase 14/15, Cubasis, Bitwig Studio, and Studio One, transferring tracks, folders, buses, sends, VCAs, embedded audio, AudioWarp markers, clip gain, MIDI/pattern clips, CC/pitch-bend, tempo/time-signature maps, markers, automation, built-in EQ/dynamics, third-party VST3/CLAP/AU/VST2 preset states, interactive missing-audio relinking, and 10th ASan+UBSan fuzzer fuzz_dawproject); "
           "Hardware Console UI overhaul across all 10 themes (tactile console sliders, rotary dials, LED pill toggles, recessed checkboxes, redesigned EffectDialog with top preset toolbar and PARAMETERS card, and live DSP preview curves in Noise Reduction, Compressor, Limiter, and EQ Band dialogs); "
           "organized cross-project Pattern Library tree inside Pattern Picker (This Project split above searchable My Library, Other Projects via fast XML scan, Factory Kits by style, and Factory Patterns by Role or Style, with double-click instrument/FX/drum-map import, smart drum/song-playing audition fallback, and Spacebar/Escape stopping audition from anywhere); "
           "third-party VST3 compatibility and main-thread safety fixes (legacy VST3 VC2! container state decoding for Predator3 and Lush2, main-thread third-party instantiation/teardown fixing SequencePreview beachballs, and OS pthread_main_np message-thread checks); "
           "studio dogfooding polish (fixing TransportBar SONG button 30 Hz flicker, styled italic Thinking vs high-contrast Torq transcript in Ask Torq, and flattened single-maker Torqwave effect menus); "
           "and 9th fuzzer fuzz_session_patterns plus Campaign #5 hardening (14.33B+ cumulative ASan+UBSan fuzz runs, 11/11 findings remediated including FUZZ-009/010/011, 163/163 crash artifacts replayed cleanly, 0 open crashes) while keeping Zero Telemetry & Zero Tracking. "
           "0.26.1: Dogfooding & Studio Polish Pass under Feature Lock toward 1.0.0; "
           "Visual Track FX Rack popover on every track (matching Master Bus Effects with one-click bypass, Edit, reorder, sidechain key picker, remove, and + Add Effect) plus a PATTERN CHANNELS drill-in section on Pattern Tracks; "
           "full 3-row mix parity on Pattern Tracks (Volume, Pan, Sends, Automation, live metering, bus-to-bus sends, and Track Inspector sync backed by an auto-linked Pattern FX Bus) alongside collapsible pattern instrument lanes with live mirrored MIDI clips; "
           "dedicated 18px visual Loop Strip along the top of the timeline (click Loop ON/OFF, drag to draw loop brackets and auto-enable Loop Playback, double-click to clear, plus Loop This Clip / Loop This Pattern menu items); "
           "PDC-compensated loop wrapping and seamless effect tail carryover on Pattern FX Buses with latent third-party plug-ins; "
           "Stop-Play residual pop fix (real AudioUnitReset, VST3 setProcessing, VST2 kEffMainsChanged, and LV2 reset across TorqCore plug-in hosts, natural 4s tail ring-out on Stop, silent flush on reset for stubborn third-party VST3 amp sims/multi-FX like Guitar Rig 7, and 64-sample stop de-click); "
           "Sends popover overhaul (fixes zero-bus collapse, labels default/active outputs clearly, enables bus-to-bus sends, and fixes macOS borderless CallOutBox dismissal) plus working Plug-ins table column-header sorting; "
           "Ask Torq upgrade (PR #105: zero-LLM offline DirectPlanner, 64 session tools covering Patterns, 3D Spatial, single-turn FX, and mix analysis, per-step selective apply and audition, small-model argument coercion, and user-initiated Detect Local); "
           "and audio-thread crash hardening (fixing Duck Under Pattern Track and SessionMixer mono/zero-channel segfaults, backed by 3 new harsh crash torture suites and 3,256+ automated checks) while keeping Zero Telemetry & Zero Tracking. "
           "0.26.0: Feature Lock toward 1.0.0; FL-Studio-style multi-channel Pattern Editor (Channel Rack), Pattern Picker, and dedicated Pattern Tracks (multi-channel SessionPatterns up to 256 bars saved inside .tqsession, beat-grouped 8/12/16/32 step pads with swing, inline Channel Rack Pan/Volume mini-knobs, per-step Velocity/Pitch/Pan Graph drawer, < and > pattern stepping, F4 Next Empty Pattern, Merge Pattern Clips, Quick Render Pattern as Audio Clip, inline Piano Roll with sibling-channel ghost notes, PAT/SONG transport audition mode with click-free loop wraps, Pattern Brush painting, live drop ghost preview, linked PAT clips with Make Unique / Split by Channel / Unlink, PAT recording, Idea Board & two-way Sequence Library bridge); "
           "clean-room FL Studio .flp and .zip project import (Phases 1-3: binary parser, Ogg-in-WAV codec, sample resolver and interactive missing-sample relinker, multi-arrangement picker, acyclic bus-to-bus parallel sends with full latency compensation, Automation Clips and Pattern Edit Events, monophonic slide pitch-bend synthesis, Fruity Wrapper third-party VST3/CLAP/AU/VST2 plugin matching with raw chunk state transfer, FL stock FX translation, 3xOsc/FPC/Slicex/Layer generator translators, plus 8th coverage-guided ASan+UBSan fuzzer fuzz_flp_import); "
           "clean-room 64-bit VST2 hosting on macOS (.vst/.dylib), Windows (.dll), and Linux (.so) with single and shell plug-ins, sidechain bus, sample-accurate MIDI, playhead sync, .fxp/.fxb/raw chunk state persistence, and native Cocoa/Win32/X11 embedded UIs (lifting the 15-product comparison matrix to 49 of 53 rows); "
           "Standard MIDI File (.mid) export for full multitrack sessions (Multitrack > Render and Export > Export MIDI File..., including tempo map, markers, note clips, and placed PAT clips) and individual multi-channel patterns; "
           "dual-layer thermal heatmap + frosted FFT histogram spectrum visualizer with C1-C9 octave and SUB/BASS/LOW MID/MID/HIGH MID/HIGH/PRESENCE mix-band header in Parametric EQ and Frequency Analysis; "
           "StringSwarm Poly/Legato/Mono portamento across Strings and Swarm modes plus MIDI CC 5 and CC 65; "
           "and Feature Lock on the zero-JUCE TorqCore C++20 engine as we dogfood and stabilize toward 1.0.0, keeping Zero Telemetry & Zero Tracking. "
           "0.25.4: Clean-room ADM BWF and 3D spatial standards compliance pass audited against 83 normative requirements across ITU-R BS.2076-0/3, BS.2088-2, BS.2094-2, BS.2051-3, BS.2127-1, BS.1770-5, EBU Tech 3285/3306, and Dolby Atmos Master ADM Profile v1.1 (PR #100); "
           "dual ADM export profiles (strict Dolby Atmos Master ADM Profile v1.1 with BS.2076-0 whitelist, custom RoomCentric 7.1.2 bed, AO_100b reservation, split stereo objects, mandatory jumpPosition, and RF64 >= 4 GiB; plus ITU-R BS.2076-3 / BW64 mode with BS.2094-2 Common Definitions and loudnessMetadata); "
           "BS.2127-1 Cartesian/allocentric 3D dual-balance point-source and extent panner, BS.2051-3 5.1.4 and +30 deg heights, block-size-invariant spatial automation, BinauralMode::off overwrite fix, wide-track delay aliasing fix, full Z in [-1, 1], 16-channel master metering and effects, BS.1770-5 9.1.6 weighting and >= 192 kHz true peak with 5.1 live and export Atmos QC, "
           "flipped default 3D room horizontal orbit with Reverse Left/Right 3D Room Rotation toggle (Multitrack > Surround and File > Settings > Multitrack), "
           "11.47B+ cumulative ASan+UBSan parser fuzzing executions (0 open crashes), and zero telemetry (independent clean-room writer, not Dolby-certified, no proprietary <dbmd> chunk). "
           "0.25.3: Track right-click context menus in Multitrack view (both track headers and track lanes) now expose Automation (Mode: Off/Read/Touch/Latch/Write, Show Volume/Pan/3D Surround/Instrument & FX parameter envelopes, Hide, Clear) and 3D Spatial (toggle 3D Spatial Master, one-click Route as 3D Object or 7.1.2 Bed, Stereo Object Pair, Binaural Room Off/Near/Mid/Far, Open Spatial Monitor) directly in context; "
           "rotatable 3D Spatial Room camera in Spatial Monitor (Right-drag, Option/Alt-drag, or Middle-drag to orbit 360 degrees in yaw and pitch, Alt+scroll orbit, 3D/Top/Front/Side camera presets, double-click reset, depth-sorted spheres, and camera-aware left-drag XY panning); "
           "full live menu, keyboard shortcut, settings, and context-menu lookup pass for Ask Torq (new search_ui tool walking all 9 top-level menus, every section/option of File > Settings..., and right-click/panel controls, plus expanded open_panel support for Spatial Renderer, Control Surface, Audio Settings, Plug-ins, Shortcuts, Settings, and User Guide); "
           "and 10.56B+ cumulative ASan+UBSan parser fuzzing executions with 0 open crashes (zero JUCE, zero telemetry). "
           "0.25.2: Clean-room 3D object-based spatial mixing (7.1.2 bed + up to 118 dynamic mono/stereo 3D objects = 128 ADM channels) and pro ITU-R BS.2076 / BS.2088 ADM BWF (.wav) export, validation, and import for studio handoff to Dolby Atmos Renderer, Pro Tools, Logic Pro, Nuendo, or DaVinci Resolve; "
           "extended surround layouts (7.1.2, 7.1.4, 9.1.6 up to 16 outputs), ITU-R BS.1770-4 multichannel loudness weighting, real-time 3D Delaunay VBAP + analytical clean-room binaural headphone renderer (Woodworth ITD, Brown-Duda head shadowing, Blauert pinna elevation cues, Off/Near/Mid/Far rooms), dockable interactive 3D Spatial Monitor (Window > Spatial Monitor), synced track/mixer/pad 3D panning, 7th coverage-guided ASan+UBSan fuzzer (fuzz_adm_bwf), and 10B+ cumulative parser fuzzing executions with 0 open crashes (zero proprietary SDKs, zero JUCE, zero telemetry). "
           "0.25.1: Fixed block-boundary looping MIDI stuck notes on instrument tracks (such as Lush 2, FM8, and StringSwarm) by preserving nextFrame across loop and arrangement wraps in SessionSource, eliminated stepped MIDI timing jitter under active automation/modulation in TrackEffects, and forwarded barPositionMusic, continousTimeSamples, cycle points, and per-event sample-offset PPQ in the clean-room VST3 and AU hosts (with regression tests in InstrumentTrackTests::testLoopEndsHeldNotes); "
           "added a 6-target coverage-guided ASan+UBSan parser fuzzing suite (5.1B+ executions) and fixed 8 real memory-safety, UB, and DoS bugs across WAV, FLAC, JPEG, PNG, XML, TrueType, and Marker parsers (FUZZ-001 through FUZZ-008); "
           "overhauled README and GitHub Pages for readability, published the live Fuzzing report, and added per-page social share cards across the site while keeping Zero Telemetry & Zero Tracking. "
           "0.25.0: Major Core Engine Rewrite (TorqCore): 100% clean-room, zero-JUCE, zero-third-party C++20 runtime replacing all JUCE modules across Core, IO, Threads, Events, IPC, Audio Codecs (WAV/BWF/RF64, AIFF, FLAC, Ogg/Vorbis, gapless MP3, ExtAudioFile), CoreAudio/CoreMIDI/WASAPI/WinMM/ALSA HALs with real hardware latency, clean-room VST3 (IMessage, IAttributeList, IPlugFrame, IMidiMapping, multi-bus & sidechain), async AudioUnit v2/v3 (with native multi-channel fallback), LV2 + Turtle parser, CLAP 1.2, Design G1 Retina 2D graphics with TrueType symbol fallback, offscreen transparency layers, multi-run TextLayout, Component transforms/alpha, native Cocoa/Win32/X11 desktop peers, and full drag-and-drop; "
           "live selected-track Sequence Library auditioning (defaults to playing MIDI sequences live through the currently selected instrument track and active patch with automatic preset fallback when no instrument track is selected); "
           "verified 100% sample-for-sample bit-identical across the 3,627 WaveSynth patches in the identity fixture (every patch through 0.22.0; the 58 Complex patches added in 0.22.1 are not yet covered), 1,024 presets, 74 renders and 3 sessions, with Zero Telemetry & Zero Tracking (100% offline-first, AGPL-3.0, no account, no subscription). "
           "0.24.1: Torqwave Synth DSP expansion (478 parameters, 100% sample-for-sample bit-identical on all existing patches, presets and sessions) adding phase-preserving 128-frame Sampled wavetables, a built-in 3-band EQ, 3-band Multiband OTT compressor, 8th-order Hilbert SSB Frequency Shifter, audio-rate Filter 1 FM, post-filter feedback loop, pitch-tracked sample Noise Player, secondary oscillator Warp 2, and Unison Chord mode; "
           "one-click Import All Massive X Patches into a new Massive X Imported browser group (Bank -> Category -> A-Z pages, fast header-only scan, <2 ms on-demand .nksf loading) plus major Massive X translation upgrades verified across 3,121/3,121 local presets: explicitly documented as an experimental proof-of-concept novelty for licensed Massive X users (Massive X is the superior, dedicated synthesizer; Torqwave bundles zero NI assets and reads user-owned local wavetables/noisetables in place); "
           "and continued Zero Telemetry & Zero Tracking guarantee (100% offline-first, no account, no subscription). "
           "0.24.0: Zero Telemetry & Zero Tracking commitment (100% offline-first, zero background network calls, verified by source and unit checks); "
           "clean-room NI Maschine 2/3 (.mxgrp/.mxsnd) kit import into Basic Drums with automatic sample resolution, Drum Synth and per-pad FX translation, 960 PPQN MIDI pattern export, and one-click pattern drop onto the track (verified on 13,090/13,090 local files alongside 5,214/5,214 Battery 4 kits); "
           "experimental clean-room NI Massive X (.nksf) proof-of-concept patch import into Torqwave Synth for licensed owners; "
           "Akai MPC (.xpm) Drum and Keygroup kit import into Basic Drums and Torqwave Sampler; "
           "SoundFont 2 (.sf2) RIFF bank import with multi-preset browser in Torqwave Sampler; "
           "four new Live Creative FX bringing the built-in suite to 36 plug-ins: Hilbert SSB Frequency Shifter, granular Shimmer Delay, 24-band Vocoder (internal chord or sidechain carrier), and live STFT Spectral Freeze; "
           "a dedicated Grand-Staff Score / Notation window (Window > Score / Notation, Option-S) with direct note editing and MusicXML 3.1 export, a redesigned one-click Instrument Track layout across the Multitrack header, Track Inspector, and Mixer strips (Option-I), a reorganized Window menu, and an Ask Torq open_panel tool for opening Window panels from chat. "
           "0.23.0: six Live Creative FX (Delay, 4x-oversampled Distortion & Bitcrusher, Auto-Filter, Volume Shaper / Sidechain Pump, Noise Gate, Tremolo & Auto-Pan); "
           "Torqwave Synth expanded with LFOs 3–4, 24 mod slots, Slot Depth modulation, 16-node MSEG Curve LFOs, built-in Arpeggiator, 4-scene Evolve morphing and Complex matching in Decrypt; "
           "four Live MIDI FX (MIDI Arpeggiator, Chord Trigger, Scale Lock, Note Echo); Piano Roll ratchets, micro-timing, groove templates and ghost notes; "
           "Audio to MIDI (melody and drums with groove extraction); Torqwave Sampler SFZ import, round-robin groups and Signalsmith Warp; "
           "Basic Drums 8-bus multi-out pad routing; Track-level LFO and envelope follower modulators; CLAP 1.2 plug-in hosting; and headless CI tests on Windows and Linux. "
           "0.22.1: 58 more nine-oscillator musical club patches in Torqwave Synth's Complex folder (two new per category, "
           "116 Complex patches in all, three nine-oscillator patches in every category), calibrated around -17 LUFS with parallel "
           "mono low end and stereo air; reworked website demos showcasing the Complex patches and Sequence Library patterns. "
           "0.22.0: Torqwave Synth has nine oscillators, each with FM From to choose which oscillator drives it, and a "
           "Complex folder of 58 patches that use four to nine of them and move as they are held; re-striking a held note, sweeping "
           "the cutoff and legato slides no longer click; 174 near-copies are taken out of the factory patches, 3,569 left; the "
           "Sequence Library is rewritten so no two presets play the same notes (1,024 sequences, 116 kits), its drones and pads "
           "are levelled, and its styles, kits and audition patterns are named for what they play. "
           "0.21.1: Basic Drums is a drum synth and sampler in one: any pad can play your own samples in up to 16 velocity layers "
           "with round robin, there are 64 pads (34 user pads), every pad has its own envelope, transient shaper, saturator, EQ and "
           "compressor, 24 more synthesized sources make 54, three more kits make fifteen, pads take choke groups of your own, and Files > "
           "Import Battery Kit and Import Folder of Sounds bring kits in; Continue where you left off keeps a session never saved; "
           "Transport > Silence All Instruments is a panic. "
           "0.21.0: Basic Drums has a second type, Modern, for 21 of its 30 sounds, and five kits made of them; the Maximizer holds its "
           "true-peak ceiling as the loudness meter reads it; Click and Pop Repair finds flat-topped clicks and leaves drum hits alone; Repair "
           "Clipping rebuilds from the sound round the clip; Ask Torq remembers the conversation. "
           "0.20.1: Continue where you left off, a start that reopens the files and session that were open. "
           "0.20.0: Torqwave Synth (wavetable, 3,569 patches), Decrypt (a synth patch from a recording), Torqwave Sampler, StringSwarm, Basic "
           "Drums, instruments played from the computer's keys, and over a thousand factory sequence presets.";
}

Agent::Agent (Settings s, torq::String key, Workspace::Start start, torq::String r, std::vector<Turn> before)
    : torq::Thread ("Ask Torq"),
      useDirectOnly (! (s.isOn() && s.model.isNotEmpty())),
      client (std::move (s), std::move (key)),
      workspace (std::move (start)),
      request (std::move (r)),
      earlier (std::move (before))
{
    workspace.shouldStop = [this] { return threadShouldExit(); };
}

Agent::~Agent()
{
    cancel();
    stopThread (10000);
    cancelPendingUpdate();
}

void Agent::start()
{
    working = true;
    startThread();
}

void Agent::cancel()
{
    signalThreadShouldExit();
    client.cancel();
}

void Agent::post (Event e)
{
    {
        const torq::ScopedLock sl (lock);
        events.push_back (std::move (e));
    }

    triggerAsyncUpdate();
}

bool Agent::askServerForWindow = true;

void Agent::count (const Reply& reply)
{
    // The server's count where it sent one; otherwise four characters to a token, of what was sent
    // and of what came back.
    const auto answerChars = reply.content.length() + reply.reasoning.length();
    const auto counted = reply.promptTokens >= 0;
    const auto answered = reply.completionTokens >= 0 ? reply.completionTokens : (answerChars + 3) / 4;
    usage.estimated = ! counted;
    usage.contextTokens = (counted ? reply.promptTokens : (reply.requestChars + 3) / 4) + answered;
    usage.answerTokens += answered;
    ++usage.rounds;
    Event e { Event::Kind::usage, {}, {}, {} };
    e.usage = usage;
    post (std::move (e));
}

void Agent::run()
{
    if (useDirectOnly)
    {
        const auto res = Ai::DirectPlanner::run (workspace, request);

        if (threadShouldExit())
        {
            post ({ Event::Kind::done, {}, "Cancelled.", {} });
            return;
        }

        for (const auto& step : workspace.getPlanSteps())
        {
            auto* obj = new torq::DynamicObject();
            obj->setProperty ("ok", true);
            obj->setProperty ("step", step.description);
            if (step.diff.isNotEmpty())
                obj->setProperty ("diff", step.diff);
            post ({ Event::Kind::tool, step.tool, step.argsJson, torq::JSON::toString (torq::var (obj), true) });
        }

        torq::String answer = res.answer;

        if (! res.unmatched.isEmpty() && workspace.getPlanSteps().empty())
        {
            torq::String hint ("Built-in offline command mode could not match: " + res.unmatched.joinIntoString ("; ").quoted() + ".\n"
                               "Direct offline commands handle edits like normalize, gain, fade, trim silence, hum/noise/clip repair, tempo, track mute/solo/gain/pan/routing/ducking, adding FX, creating patterns, 3D spatial, mixer scenes, and opening panels.\n"
                               "For open-ended or creative requests, configure a local LLM in Settings > AI.");
            answer = answer.isNotEmpty() ? (answer + "\n\n" + hint) : hint;
        }
        else if (res.partial && ! res.unmatched.isEmpty())
        {
            if (answer.isNotEmpty())
                answer << "\n";
            answer << "Unmatched in offline mode: " << res.unmatched.joinIntoString ("; ")
                   << ". Configure a local LLM in Settings > AI for open-ended requests.";
        }

        if (answer.isNotEmpty())
            post ({ Event::Kind::text, answer, {}, {} });

        post ({ Event::Kind::done, answer, {}, {} });
        return;
    }

    usage.window = askServerForWindow ? client.contextWindow() : 0;

    if (threadShouldExit())
    {
        post ({ Event::Kind::done, {}, "Cancelled.", {} });
        return;
    }

    // The conversation: what the program and the open file are, the turns before (the last few,
    // cut short: the model's context is small), and the request. Each request works on a fresh
    // copy of the file as it is now, so the turns say whether their plans were applied.
    torq::Array<torq::var> messages { message ("system", workspace.systemMessage() + "\n\n" + aboutThisRelease (asksAboutRelease (request))
                                                             + (earlier.empty() ? "" : "\n\nThis conversation has earlier requests. Each request starts "
                                                                                       "from the file as it is now: an earlier plan is in it only if the "
                                                                                       "user applied it.")) };

    // What became of each plan goes in with the request after it, as the program's note in
    // brackets, not in the model's own words: given as its words, a real model took to ending its
    // answers with a plan and a line saying the user had applied it.
    torq::String note;

    for (auto i = earlier.size() > (size_t) maxTurnsSent ? earlier.size() - (size_t) maxTurnsSent : (size_t) 0; i < earlier.size(); ++i)
    {
        messages.add (message ("user", note.isEmpty() ? earlier[i].request : note + "\n\n" + earlier[i].request));
        messages.add (message ("assistant", earlier[i].said()));
        note = earlier[i].after();
    }

    messages.add (message ("user", note.isEmpty() ? request : note + "\n\n" + request));
    const auto tools = workspace.tools();
    std::map<torq::String, int> callsMade;   // each tool and its arguments, how often called

    for (int round = 0; round < maxRounds; ++round)
    {
        const auto reply = client.chat (messages, tools, [this] (const torq::String& text, bool reasoning)
        {
            post ({ reasoning ? Event::Kind::reasoning : Event::Kind::text, text, {}, {} });
        });

        if (reply.error.isNotEmpty() || threadShouldExit())
        {
            post ({ Event::Kind::done, reply.content, threadShouldExit() ? torq::String ("Cancelled.") : reply.error, {} });
            return;
        }

        count (reply);

        // The answer goes back into the conversation as it came, tool calls and all.
        auto said = std::make_unique<torq::DynamicObject>();
        said->setProperty ("role", "assistant");
        said->setProperty ("content", reply.content);

        if (! reply.toolCalls.empty())
        {
            torq::Array<torq::var> calls;

            for (auto& c : reply.toolCalls)
            {
                auto function = std::make_unique<torq::DynamicObject>();
                function->setProperty ("name", c.name);
                function->setProperty ("arguments", c.arguments.isEmpty() ? torq::String ("{}") : c.arguments);
                auto call = std::make_unique<torq::DynamicObject>();
                call->setProperty ("id", c.id);
                call->setProperty ("type", "function");
                call->setProperty ("function", torq::var (function.release()));
                calls.add (torq::var (call.release()));
            }

            said->setProperty ("tool_calls", calls);
        }

        messages.add (torq::var (said.release()));

        if (reply.toolCalls.empty())
        {
            post ({ Event::Kind::done, reply.content, {}, {} });
            return;
        }

        for (auto& c : reply.toolCalls)
        {
            if (threadShouldExit())
            {
                post ({ Event::Kind::done, {}, "Cancelled.", {} });
                return;
            }

            // A model in a loop asks the same thing again and again. Counted with the plan's length,
            // so a call after a change is a new one: the third time with nothing changed in between,
            // it is told so instead.
            const auto times = ++callsMade[torq::String (workspace.getSteps().size()) + " " + c.name + " " + c.arguments.trim()];
            const auto result = times > 2
                                    ? torq::String ("{\"ok\": false, \"error\": \"This exact call was already made twice and its result has not changed. Use what it returned, try something else, or finish.\"}")
                                    : workspace.run (c.name, c.arguments);
            post ({ Event::Kind::tool, c.name, c.arguments, result });

            auto answer = std::make_unique<torq::DynamicObject>();
            answer->setProperty ("role", "tool");
            answer->setProperty ("tool_call_id", c.id);
            answer->setProperty ("content", result);
            messages.add (torq::var (answer.release()));
        }
    }

    // Out of rounds: the model gets one last turn, without tools, to say what it planned, and
    // the plan so far is offered as it stands rather than thrown away.
    post ({ Event::Kind::text, "\n\n[It used all " + torq::String (maxRounds) + " rounds of tool calls, so it was asked to finish. The plan may be incomplete.]\n", {}, {} });
    messages.add (message ("user", "You have used every round of tool calls; no more can be made. Say in a few sentences what the plan "
                                   "you made does, and what of the request it leaves undone."));

    const auto reply = client.chat (messages, torq::var (torq::Array<torq::var>()), [this] (const torq::String& text, bool reasoning)
    {
        post ({ reasoning ? Event::Kind::reasoning : Event::Kind::text, text, {}, {} });
    });

    if (reply.error.isEmpty())
        count (reply);

    post ({ Event::Kind::done, reply.content, threadShouldExit() ? torq::String ("Cancelled.") : torq::String(), {} });
}

void Agent::handleAsyncUpdate()
{
    std::vector<Event> taken;

    {
        const torq::ScopedLock sl (lock);
        taken.swap (events);
    }

    for (auto& e : taken)
    {
        if (e.kind == Event::Kind::text || e.kind == Event::Kind::reasoning)
        {
            if (onText != nullptr)
                onText (e.a, e.kind == Event::Kind::reasoning);
        }
        else if (e.kind == Event::Kind::tool)
        {
            if (onTool != nullptr)
                onTool (e.a, e.b, e.c);
        }
        else if (e.kind == Event::Kind::usage)
        {
            if (onUsage != nullptr)
                onUsage (e.usage);
        }
        else
        {
            working = false;

            if (onDone != nullptr)
                onDone (e.a, e.b);
        }
    }
}

//==============================================================================
AskPanel::AskPanel (Settings s, std::function<std::optional<Workspace::Start>()> start,
                    std::function<torq::String (Workspace&, const torq::String&)> apply)
    : settings (std::move (s)), makeStart (std::move (start)), applyPlan (std::move (apply))
{
    updateBanner();
    banner.setJustificationType (torq::Justification::topLeft);
    addAndMakeVisible (banner);

    prompt.setText ("What should change?", torq::dontSendNotification);
    addAndMakeVisible (prompt);

    requestBox.setMultiLine (true, true);
    requestBox.setReturnKeyStartsNewLine (false);
    requestBox.setTextToShowWhenEmpty ("e.g. trim the silence at both ends, bring it to -16 LUFS and fade out the last second", Theme::faintText);
    requestBox.onReturnKey = [this] { ask(); };
    requestBox.addKeyListener (this);   // up and down: the requests made before
    addAndMakeVisible (requestBox);

    stats.setColour (torq::Label::textColourId, Theme::dimText);
    stats.setFont (torq::FontOptions (12.0f));
    stats.setJustificationType (torq::Justification::topLeft);
    stats.setMinimumHorizontalScale (1.0f);
    addAndMakeVisible (stats);
    showStats (nullptr);

    log.setMultiLine (true, true);
    log.setReadOnly (true);
    log.setCaretVisible (false);
    log.setScrollbarsShown (true);
    addAndMakeVisible (log);

    askButton.onClick = [this] { ask(); };
    stopButton.onClick = [this] { if (agent != nullptr) agent->cancel(); };
    applyButton.onClick = [this] { applyCurrentPlan(); };
    auditionButton.onClick = [this]
    {
        if (agent == nullptr || ! planReady || onAudition == nullptr)
            return;

        auditioning = onAudition (agent->getWorkspace(), ! auditioning);
        updateButtons();
    };
    auditionButton.setTooltip ("Audition the proposed plan before clicking Apply");
    settingsButton.onClick = [this]
    {
        if (onOpenSettings != nullptr)
            onOpenSettings();
    };
    settingsButton.setTooltip ("Configure a local OpenAI-compatible LLM server in Settings > AI");
    discardButton.onClick = [this] { discard(); };
    newChatButton.onClick = [this] { newChat(); };
    newChatButton.setTooltip ("Forgets this conversation and starts another. Until then, each request is sent with the ones before it");
    applyAllButton.onClick = [this] { applyAllSuggestions(); };
    applyAllButton.setTooltip ("Applies every suggestion not yet applied, together as one undo step");

    for (auto* b : { &askButton, &stopButton, &newChatButton, &auditionButton, &applyButton, &discardButton })
        addAndMakeVisible (b);

    addChildComponent (settingsButton);
    addChildComponent (applyAllButton);
    suggestionView.setViewedComponent (&suggestionRows, false);
    suggestionView.setScrollBarsShown (true, false);
    addChildComponent (suggestionView);
    planView.setViewedComponent (&planRows, false);
    planView.setScrollBarsShown (true, false);
    addChildComponent (planView);

    updateButtons();
    setSize (620, 560);
}

AskPanel::~AskPanel()
{
    stopAudition();
    agent.reset();
}

void AskPanel::updateBanner()
{
    const bool llmReady = settings.isOn() && settings.model.isNotEmpty();

    if (llmReady)
    {
        banner.setText ("Experimental. Describe an edit to the open file, to the session in the multitrack view, or (from the Sequencer's Ask Torq button) to "
                        "the sequence in the Sequencer. The model on your server (" + settings.model + ") "
                        "works on a copy: nothing changes until you read its plan and press Apply, and Apply is one undo step.",
                        torq::dontSendNotification);
        banner.setColour (torq::Label::textColourId, Theme::warn);
    }
    else
    {
        banner.setText ("Built-in offline command mode (zero network calls). Type direct edits for the open file or session (normalize, gain, fade, trim silence, "
                        "repair hum/noise/clips, tempo, track mix/routing/ducking, FX, patterns, 3D spatial, panels). Nothing changes until you press Apply. "
                        "Configure a local LLM in AI Settings for open-ended requests.",
                        torq::dontSendNotification);
        banner.setColour (torq::Label::textColourId, Theme::accentLight);
    }
}

void AskPanel::setSettings (Settings s)
{
    settings = std::move (s);
    updateBanner();
    showStats (lastUsage.rounds > 0 ? &lastUsage : nullptr);
    updateButtons();
    resized();
}

void AskPanel::stopAudition()
{
    if (! auditioning)
        return;

    auditioning = false;

    if (onAudition != nullptr && agent != nullptr)
        onAudition (agent->getWorkspace(), false);

    auditionButton.setButtonText ("Audition");
}

void AskPanel::paint (torq::Graphics& g)
{
    g.fillAll (Theme::base);
}

void AskPanel::resized()
{
    auto r = getLocalBounds().reduced (12);
    banner.setBounds (r.removeFromTop (52));
    prompt.setBounds (r.removeFromTop (22));
    requestBox.setBounds (r.removeFromTop (64));
    r.removeFromTop (8);

    auto top = r.removeFromTop (28);
    askButton.setBounds (top.removeFromLeft (90));
    top.removeFromLeft (8);
    stopButton.setBounds (top.removeFromLeft (90));
    newChatButton.setBounds (top.removeFromRight (100));

    if (settingsButton.isVisible())
    {
        top.removeFromRight (8);
        settingsButton.setBounds (top.removeFromRight (110));
    }

    auto bottom = r.removeFromBottom (28);
    discardButton.setBounds (bottom.removeFromRight (100));
    bottom.removeFromRight (8);
    applyButton.setBounds (bottom.removeFromRight (100));
    bottom.removeFromRight (8);
    auditionButton.setBounds (bottom.removeFromRight (110));
    applyAllButton.setBounds (bottom.removeFromLeft (100));
    r.removeFromBottom (6);
    stats.setBounds (r.removeFromBottom (32));
    r.removeFromBottom (4);
    r.removeFromTop (8);

    // The suggestions, under the log: a row each, up to about half the room.
    constexpr int rowHeight = 44;

    if (! suggestionButtons.isEmpty())
    {
        suggestionView.setBounds (r.removeFromBottom (torq::jmin (suggestionButtons.size() * rowHeight, r.getHeight() / 2)));
        r.removeFromBottom (8);
        const auto width = suggestionView.getMaximumVisibleWidth();
        suggestionRows.setSize (width, suggestionButtons.size() * rowHeight);

        for (int i = 0; i < suggestionButtons.size(); ++i)
        {
            auto row = torq::Rectangle<int> (0, i * rowHeight, width, rowHeight).reduced (0, 2);
            suggestionButtons[i]->setBounds (row.removeFromRight (90).withSizeKeepingCentre (90, 26));
            suggestionLabels[i]->setBounds (row.withTrimmedRight (8));
        }
    }
    else if (! planChecks.isEmpty())
    {
        int totalHeight = 0;

        for (int i = 0; i < planChecks.size(); ++i)
            totalHeight += planDiffLabels[i]->getText().isNotEmpty() ? 40 : 24;

        const auto viewH = torq::jmin (totalHeight + 4, torq::jmax (64, r.getHeight() / 2));
        planView.setBounds (r.removeFromBottom (viewH));
        r.removeFromBottom (8);
        const auto width = torq::jmax (100, planView.getMaximumVisibleWidth());
        int y = 0;

        for (int i = 0; i < planChecks.size(); ++i)
        {
            const bool hasDiff = planDiffLabels[i]->getText().isNotEmpty();
            planChecks[i]->setBounds (0, y, width, 22);

            if (hasDiff)
                planDiffLabels[i]->setBounds (24, y + 21, torq::jmax (40, width - 24), 17);

            y += hasDiff ? 40 : 24;
        }

        planRows.setSize (width, y);
    }

    log.setBounds (r);
}

void AskPanel::setSubject (const torq::String& text, const torq::String& example)
{
    prompt.setText (text, torq::dontSendNotification);
    requestBox.setTextToShowWhenEmpty (example, Theme::faintText);
    updateButtons();
    resized();
}

void AskPanel::setPlanStepChecked (int index, bool checked)
{
    if (index >= 0 && index < planChecks.size())
    {
        planChecks[index]->setToggleState (checked, torq::dontSendNotification);
        updateButtons();
    }
}

void AskPanel::showPlanSteps()
{
    planChecks.clear();
    planDiffLabels.clear();

    if (agent != nullptr && planReady && suggestionButtons.isEmpty())
    {
        const auto& steps = agent->getWorkspace().getPlanSteps();

        for (size_t i = 0; i < steps.size(); ++i)
        {
            const auto& step = steps[i];
            auto* check = planChecks.add (new torq::ToggleButton (torq::String ((int) i + 1) + ". " + step.description));
            check->setToggleState (true, torq::dontSendNotification);
            check->setTooltip (step.diff.isNotEmpty() ? step.description + " (" + step.diff + ")" : step.description);
            check->onClick = [this] { updateButtons(); };
            planRows.addAndMakeVisible (check);

            auto* diffLabel = planDiffLabels.add (new torq::Label ({}, step.diff));
            diffLabel->setColour (torq::Label::textColourId, Theme::dimText);
            diffLabel->setFont (torq::FontOptions (11.5f));
            diffLabel->setJustificationType (torq::Justification::centredLeft);
            diffLabel->setMinimumHorizontalScale (1.0f);

            if (step.diff.isNotEmpty())
                planRows.addAndMakeVisible (diffLabel);
        }
    }

    planView.setVisible (! planChecks.isEmpty());
    resized();
}

void AskPanel::applyCurrentPlan()
{
    if (agent == nullptr || ! planReady)
        return;

    stopAudition();

    const auto& steps = agent->getWorkspace().getPlanSteps();
    int checkedCount = 0;

    for (int i = 0; i < planChecks.size(); ++i)
        if (planChecks[i]->getToggleState())
            ++checkedCount;

    if (! planChecks.isEmpty() && checkedCount == 0)
        return;

    const bool allChecked = planChecks.isEmpty() || checkedCount == planChecks.size() || (int) steps.size() != planChecks.size();

    if (allChecked)
    {
        const auto oneStep = allInOneStep (agent->getWorkspace());

        if (const auto error = applyPlan (agent->getWorkspace(), lastRequest); error.isNotEmpty())
        {
            addLog ("\n" + error + "\n", Theme::danger);
            return;
        }

        addLog (oneStep ? "\nApplied, as one undo step.\n" : "\nApplied; the notes above say what isn't in its undo step.\n", Theme::good);
    }
    else
    {
        auto freshStart = makeStart();

        if (! freshStart)
        {
            addLog ("\nCouldn't rebuild the plan for the selected steps.\n", Theme::danger);
            return;
        }

        Workspace replayed (std::move (*freshStart));
        torq::StringArray failedSteps;

        for (int i = 0; i < planChecks.size() && i < (int) steps.size(); ++i)
        {
            if (! planChecks[i]->getToggleState())
                continue;

            const auto& step = steps[(size_t) i];

            if (step.tool.isEmpty())
                continue;

            const auto resJson = replayed.run (step.tool, step.argsJson);
            torq::var res;
            torq::JSON::parse (resJson, res);

            if (! (bool) res["ok"])
                failedSteps.add (torq::String (i + 1) + ". " + step.description + " (" + res["error"].toString() + ")");
        }

        if (! failedSteps.isEmpty())
            addLog ("\nSome checked steps could not be replayed: " + failedSteps.joinIntoString ("; ") + "\n", Theme::warn);

        const auto oneStep = allInOneStep (replayed);

        if (const auto error = applyPlan (replayed, lastRequest); error.isNotEmpty())
        {
            addLog ("\n" + error + "\n", Theme::danger);
            return;
        }

        addLog ("\nApplied " + torq::String (checkedCount) + " of " + torq::String (planChecks.size()) + " selected steps"
                    + (oneStep ? ", as one undo step.\n" : "; the notes above say what isn't in its undo step.\n"),
                Theme::good);
    }

    planReady = false;
    settle (Turn::Outcome::applied);

    if (suggestionButtons.isEmpty())   // suggestions stay to apply
        agent.reset();

    showPlanSteps();
    updateButtons();
}

void AskPanel::showSuggestions()
{
    suggestionLabels.clear();
    suggestionButtons.clear();
    applied.clear();

    const auto* tools = agent != nullptr ? agent->getWorkspace().getSequenceTools() : nullptr;

    if (tools != nullptr)
    {
        const auto beatsPerBar = tools->getSequence().beatsPerBar;

        for (auto& suggestion : tools->getSuggestions())
        {
            const auto index = suggestionButtons.size();
            auto* label = suggestionLabels.add (new torq::Label ({}, torq::String (index + 1) + ". " + suggestion.describe (beatsPerBar)));
            label->setJustificationType (torq::Justification::centredLeft);
            label->setFont (torq::FontOptions (13.0f));
            label->setMinimumHorizontalScale (1.0f);
            label->setTooltip (suggestion.describe (beatsPerBar));

            auto* button = suggestionButtons.add (new torq::TextButton (suggestion.canApply() ? "Apply" : "Advice"));
            button->setTooltip (suggestion.canApply() ? "Applies this suggestion by itself, as one undo step in the Sequencer"
                                                      : "A sequence can't keep instrument automation: draw it on the track once the sequence is in a session");
            button->onClick = [this, index] { applySuggestion (index); };
            applied.push_back (false);

            suggestionRows.addAndMakeVisible (label);
            suggestionRows.addAndMakeVisible (button);
        }
    }

    suggestionView.setVisible (! suggestionButtons.isEmpty());
    applyAllButton.setVisible (! suggestionButtons.isEmpty());
    resized();
}

void AskPanel::applySuggestion (int index)
{
    applyChosen ({ index });
}

void AskPanel::applyAllSuggestions()
{
    std::vector<int> left;

    for (int i = 0; i < (int) applied.size(); ++i)
        if (! applied[(size_t) i])
            left.push_back (i);

    applyChosen (left);
}

void AskPanel::applyChosen (const std::vector<int>& which)
{
    const auto* tools = agent != nullptr ? agent->getWorkspace().getSequenceTools() : nullptr;

    if (tools == nullptr || applySuggestions == nullptr || agent->isWorking())
        return;

    std::vector<int> chosen;

    for (auto i : which)
        if (i >= 0 && i < (int) applied.size() && ! applied[(size_t) i] && tools->getSuggestions()[(size_t) i].canApply())
            chosen.push_back (i);

    if (chosen.empty())
        return;

    if (const auto error = applySuggestions (agent->getWorkspace(), chosen); error.isNotEmpty())
    {
        addLog ("\n" + error + "\n", Theme::danger);
        return;
    }

    torq::StringArray numbers;

    for (auto i : chosen)
    {
        applied[(size_t) i] = true;
        numbers.add (torq::String (i + 1));
    }

    addLog ("\nApplied " + (chosen.size() == 1 ? "suggestion " : torq::String ("suggestions ")) + numbers.joinIntoString (", ")
                + " as one undo step: the Sequencer's Undo takes it back.\n", Theme::good);
    updateButtons();
}

void AskPanel::updateButtons()
{
    const auto working = agent != nullptr && agent->isWorking();
    const bool llmReady = settings.isOn() && settings.model.isNotEmpty();

    bool anyPlanChecked = planChecks.isEmpty();

    for (int i = 0; i < planChecks.size(); ++i)
        if (planChecks[i]->getToggleState())
            anyPlanChecked = true;

    askButton.setEnabled (! working);
    stopButton.setEnabled (working);
    newChatButton.setEnabled (! working && (! turns.empty() || ! log.isEmpty()));
    settingsButton.setVisible (! llmReady && onOpenSettings != nullptr);
    settingsButton.setEnabled (! working);
    auditionButton.setEnabled (! working && planReady && onAudition != nullptr);
    auditionButton.setButtonText (auditioning ? "Stop Audition" : "Audition");
    applyButton.setEnabled (! working && planReady && anyPlanChecked);
    discardButton.setEnabled (! working && (planReady || ! suggestionButtons.isEmpty()));
    requestBox.setReadOnly (working);

    auto anyLeft = false;

    for (int i = 0; i < suggestionButtons.size(); ++i)
    {
        const auto* tools = agent != nullptr ? agent->getWorkspace().getSequenceTools() : nullptr;
        const auto applies = tools != nullptr && applySuggestions != nullptr && tools->getSuggestions()[(size_t) i].canApply();
        suggestionButtons[i]->setEnabled (! working && applies && ! applied[(size_t) i]);

        if (applies && applied[(size_t) i])
            suggestionButtons[i]->setButtonText ("Applied");

        anyLeft = anyLeft || (applies && ! applied[(size_t) i]);
    }

    applyAllButton.setEnabled (! working && anyLeft);
}

void AskPanel::addLog (const torq::String& text, torq::Colour colour, int fontStyle, float fontHeight)
{
    log.moveCaretToEnd();
    log.insertStyledText (text, colour, torq::Font (torq::FontOptions (fontHeight, fontStyle)));
}

void AskPanel::discard()
{
    stopAudition();

    if (agent != nullptr && planReady)
    {
        addLog ("\nDiscarded. Nothing was changed.\n", Theme::dimText);
        settle (Turn::Outcome::discarded);
    }

    agent.reset();
    planReady = false;
    showSuggestions();
    showPlanSteps();
    updateButtons();
}

void AskPanel::ask()
{
    if (agent != nullptr && agent->isWorking())
        return;

    const auto text = requestBox.getText().trim();

    if (text.isEmpty())
        return;

    auto start = makeStart();

    if (! start)
    {
        addLog ("Open an audio file, a session in the multitrack view, or a sequence in the Sequencer, first.\n", Theme::danger);
        return;
    }

    stopAudition();
    agent.reset();
    planReady = false;
    showSuggestions();
    showPlanSteps();
    reasoningShown = false;
    answerShown = false;
    lastRequest = text;

    // The log is the conversation: a request follows the ones before it, and the box is ready for the next.
    if (! log.isEmpty())
        addLog ("\n\n", Theme::text);

    addLog ("You: ", Theme::accentLight, torq::Font::bold, 13.5f);
    addLog (text + "\n\n", Theme::textStrong, torq::Font::bold, 13.5f);
    requestBox.setText ({}, false);   // not clear(): that leaves the box's value behind, which can put the text back

    // Kept for the arrows (the newest last, each once), up to fifty.
    asked().removeString (text);
    asked().add (text);

    while (asked().size() > 50)
        asked().remove (0);

    recalled = -1;
    draft.clear();

    // With the context nearly full, the earlier turns are left out, so the request still fits.
    auto earlier = turns;

    if (lastUsage.share() > fullEnoughToForget && ! earlier.empty())
    {
        earlier.clear();
        addLog ("The model's context is " + torq::String (torq::roundToInt (100.0 * lastUsage.share()))
                    + " % full, so this request goes without the earlier ones.\n\n", Theme::warn);
    }

    agent = std::make_unique<Agent> (settings, savedKey (settings), std::move (*start), text, std::move (earlier));
    agent->onText = [this] (const torq::String& t, bool reasoning)
    {
        if (reasoning)
        {
            if (! reasoningShown)
            {
                if (answerShown)
                {
                    addLog ("\n\n", Theme::dimText, torq::Font::plain, 12.5f);
                    answerShown = false;
                }

                addLog ("Thinking: ", Theme::faintText, torq::Font::italic, 12.5f);
                reasoningShown = true;
            }

            addLog (t, Theme::faintText, torq::Font::italic, 12.5f);
            return;
        }

        if (reasoningShown)
        {
            addLog ("\n\n", Theme::faintText, torq::Font::italic, 12.5f);
            reasoningShown = false;
        }

        auto piece = t;

        if (! answerShown)
        {
            piece = piece.trimStart();

            if (piece.isEmpty())
                return;

            if (! log.isEmpty() && ! log.getText().endsWith ("\n\n"))
                addLog (log.getText().endsWith ("\n") ? "\n" : "\n\n", Theme::dimText, torq::Font::plain, 12.5f);

            addLog ("Torq: ", Theme::wordmarkColour(), torq::Font::bold, 13.5f);
            answerShown = true;
        }

        addLog (piece, Theme::textStrong, torq::Font::plain, 13.5f);
    };
    agent->onTool = [this] (const torq::String& tool, const torq::String& arguments, const torq::String& result)
    {
        if (reasoningShown)
        {
            addLog ("\n", Theme::faintText, torq::Font::italic, 12.5f);
            reasoningShown = false;
        }

        answerShown = false;
        torq::var r;
        torq::JSON::parse (result, r);
        addLog ("\n> " + callText (tool, arguments) + "\n", Theme::dimText, torq::Font::plain, 12.5f);

        if (! (bool) r["ok"])
            addLog ("  refused: " + r["error"].toString() + "\n", Theme::warn, torq::Font::plain, 12.5f);
        else if (const auto step = r["step"].toString(); step.isNotEmpty())
            addLog ("  plan: " + step + "\n", Theme::accentLight, torq::Font::plain, 12.5f);
    };
    agent->onDone = [this] (const torq::String& answer, const torq::String& error) { finish (answer, error); };
    agent->onUsage = [this] (const Usage& u) { showStats (&u); };
    agent->start();
    updateButtons();
}

void AskPanel::showStats (const Usage* u)
{
    lastUsage = u != nullptr ? *u : Usage();
    const bool llmReady = settings.isOn() && settings.model.isNotEmpty();

    if (u != nullptr)
        stats.setText (u->text(), torq::dontSendNotification);
    else if (! llmReady)
        stats.setText ("Offline direct command mode: 100% local, zero network calls. Configure a local LLM in Settings > AI for open-ended requests.",
                       torq::dontSendNotification);
    else
        stats.setText ("Context: nothing sent yet. Sent with a request: the last " + torq::String (maxTurnsSent) + " before it, "
                           + torq::String (maxAnswerSent) + " characters of each answer.",
                       torq::dontSendNotification);

    stats.setColour (torq::Label::textColourId, lastUsage.share() > fullEnoughToForget ? Theme::warn : Theme::dimText);
}

void AskPanel::recall (int direction)
{
    const auto& requests = asked();

    if (requests.isEmpty() || (agent != nullptr && agent->isWorking()))
        return;

    if (recalled < 0)
    {
        if (direction > 0)
            return;

        draft = requestBox.getText();
        recalled = requests.size();
    }

    recalled = torq::jmax (0, recalled + direction);

    if (recalled >= requests.size())
    {
        recalled = -1;
        requestBox.setText (draft, false);
    }
    else
    {
        requestBox.setText (requests[recalled], false);
    }

    requestBox.moveCaretToEnd();
}

bool AskPanel::keyPressed (const torq::KeyPress& key, torq::Component*)
{
    // Up on the box's first line and down on its last walk the earlier requests; elsewhere in a
    // request of several lines they move the caret, as they do in any text.
    const auto text = requestBox.getText();
    const auto caret = requestBox.getCaretPosition();

    if (key == torq::KeyPress::upKey && ! text.substring (0, caret).containsChar ('\n'))
    {
        recall (-1);
        return true;
    }

    if (key == torq::KeyPress::downKey && recalled >= 0 && ! text.substring (caret).containsChar ('\n'))
    {
        recall (1);
        return true;
    }

    return false;
}

void AskPanel::settle (Turn::Outcome outcome)
{
    if (! turns.empty() && turns.back().outcome == Turn::Outcome::pending)
        turns.back().outcome = outcome;
}

void AskPanel::newChat()
{
    if (agent != nullptr && agent->isWorking())
        return;

    stopAudition();
    agent.reset();
    planReady = false;
    turns.clear();
    log.clear();
    showStats (nullptr);
    showSuggestions();
    showPlanSteps();
    updateButtons();
}

void AskPanel::finish (const torq::String& answer, const torq::String& error)
{
    if (error.isNotEmpty())
    {
        // The agent is kept until the next request: this runs inside its own callback.
        addLog ("\n\n" + error + " Nothing was changed.\n", Theme::danger);
        planReady = false;
        showPlanSteps();
        updateButtons();
        return;
    }

    auto& w = agent->getWorkspace();
    const auto& steps = w.getSteps();
    const auto& planSteps = w.getPlanSteps();
    planReady = ! steps.isEmpty();
    turns.push_back ({ lastRequest, answer, steps, planReady ? Turn::Outcome::pending : Turn::Outcome::none });

    // A review of a sequence: what it says, the notes outside the key, and its suggestions.
    if (const auto* tools = w.getSequenceTools(); tools != nullptr && tools->getReview().isNotEmpty())
    {
        addLog ("\n\nReview: ", Theme::textStrong);
        addLog (tools->getReview() + "\n", Theme::text);

        if (const auto outside = tools->getOutsideKey(); ! outside.isEmpty())
            addLog ("Outside " + tools->getSequence().key + ": " + outside.joinIntoString ("; ") + ".\n", Theme::warn);

        if (tools->getSuggestions().empty())
            addLog ("No suggestions.\n", Theme::dimText);
        else
            addLog (applySuggestions != nullptr ? "Apply a suggestion below by itself, or Apply All for every one as one undo step. The Sequencer's Undo takes each back.\n"
                                                : "The suggestions are below.\n",
                    Theme::dimText);
    }

    showSuggestions();
    showPlanSteps();

    if (! planReady)
    {
        if (suggestionButtons.isEmpty())
            addLog ("\n\nNo changes were planned.\n", Theme::dimText, torq::Font::italic, 12.5f);
    }
    else
    {
        addLog (allInOneStep (w) ? "\n\nThe plan, applied as one undo step:\n" : "\n\nThe plan:\n", Theme::accentLight, torq::Font::bold, 13.5f);

        for (int i = 0; i < steps.size(); ++i)
        {
            addLog (torq::String (i + 1) + ". " + steps[i] + "\n", Theme::textStrong, torq::Font::plain, 13.0f);

            if ((size_t) i < planSteps.size() && planSteps[(size_t) i].diff.isNotEmpty())
                addLog ("   " + planSteps[(size_t) i].diff + "\n", Theme::dimText, torq::Font::plain, 12.5f);
        }

        if (w.rackChanged())
            addLog ("The effects rack is changed too; that isn't part of the undo step.\n", Theme::warn);

        if (! w.getInstrumentLoads().empty() || ! w.getVoiceLoads().empty())
            addLog ("Instruments are loaded once the plan is applied; that isn't part of the undo step.\n", Theme::warn);

        if (! w.getChainChanges().empty())
            addLog ("Track effects are changed once the plan is applied; that isn't part of the undo step.\n", Theme::warn);

        if (! w.getSynthChanges().empty())
            addLog ("Torqwave Synth's patch and tables are changed once the plan is applied; that isn't part of the undo step.\n", Theme::warn);

        if (! w.getRenders().empty())
            addLog ("Freezes and bounces render once the plan is applied, each as its own undo step.\n", Theme::warn);

        addLog ("Apply to make these changes, or Discard.\n", Theme::dimText);
    }

    updateButtons();
}

//==============================================================================
SettingsView::SettingsView (std::function<Settings()> get, std::function<void (const Settings&)> set)
    : torq::Thread ("AI settings"), getSettings (std::move (get)), setSettings (std::move (set))
{
    endpointLabel.setText ("Endpoint", torq::dontSendNotification);
    nameLabel.setText ("Name", torq::dontSendNotification);
    urlLabel.setText ("Server", torq::dontSendNotification);
    keyLabel.setText ("Key", torq::dontSendNotification);
    modelLabel.setText ("Model", torq::dontSendNotification);

    for (auto* l : { &endpointLabel, &nameLabel, &urlLabel, &keyLabel, &modelLabel, &keyNote, &status })
        addAndMakeVisible (l);

    // The list of servers: choose one to use, add one, delete the one shown.
    endpointBox.setTextWhenNothingSelected ("Add a server");
    endpointBox.setTextWhenNoChoicesAvailable ("Add a server");
    endpointBox.onChange = [this]
    {
        if (const auto index = endpointBox.getSelectedItemIndex(); index >= 0)
        {
            saveFromFields();
            auto s = getSettings();
            s.choose (index);
            setSettings (s);
            showEndpoint();
            noteSaved ("Ask Torq uses " + endpointBox.getText());
        }
    };
    addButton.onClick = [this] { addEndpoint(); };
    deleteButton.onClick = [this] { deleteEndpoint(); };
    nameBox.setTextToShowWhenEmpty ("a name for this server", Theme::faintText);
    nameBox.onTextChange = [this] { saveFromFields(); };   // kept as it is typed

    for (auto* c : std::initializer_list<torq::Component*> { &endpointBox, &addButton, &deleteButton, &nameBox })
        addAndMakeVisible (c);

    keyNote.setColour (torq::Label::textColourId, Theme::dimText);
    status.setColour (torq::Label::textColourId, Theme::dimText);
    status.setJustificationType (torq::Justification::topLeft);

    urlBox.setTextToShowWhenEmpty ("http://localhost:11434/v1", Theme::faintText);
    urlBox.onTextChange = [this] { saveFromFields(); };    // kept as it is typed
    addAndMakeVisible (urlBox);

    keyBox.setPasswordCharacter ((torq::torq_wchar) 0x2022);
    keyBox.setTextToShowWhenEmpty ("only if the server asks for one", Theme::faintText);
    keyBox.setEnabled (AiKeychain::canStore());
    addAndMakeVisible (keyBox);

    saveKeyButton.onClick = [this]
    {
        saveFromFields();
        const auto account = getSettings().keyAccount();

        if (account.isEmpty() || keyBox.getText().isEmpty())
            return;

        const auto ok = AiKeychain::store (account.toStdString(), keyBox.getText().toStdString());
        keyBox.clear();
        status.setText (ok ? "The key is saved in " + torq::String (AiKeychain::whereKept()) + "." : "The key couldn't be saved.",
                        torq::dontSendNotification);
        resized();
    };
    forgetKeyButton.onClick = [this]
    {
        if (const auto account = getSettings().keyAccount(); account.isNotEmpty())
            AiKeychain::erase (account.toStdString());

        status.setText ("No key is kept for this server.", torq::dontSendNotification);
        resized();
    };
    saveKeyButton.setEnabled (AiKeychain::canStore());
    forgetKeyButton.setEnabled (AiKeychain::canStore());

    modelBox.setTextWhenNothingSelected ("List the server's models");
    modelBox.setEditableText (true);

    modelBox.onChange = [this]
    {
        auto changed = getSettings();
        const auto model = modelBox.getText().trim();

        if (model == changed.model)
            return;

        changed.model = model;
        setSettings (changed);
        noteSaved ("the model " + model);
    };

    refreshButton.onClick = [this] { startJob (JobKind::listModels); };
    testButton.onClick = [this] { startJob (JobKind::test); };
    detectButton.onClick = [this] { startJob (JobKind::detectLocal); };
    detectButton.setTooltip ("Check localhost for a running Ollama, LM Studio, or llama.cpp server (only runs when clicked)");

    for (auto* c : std::initializer_list<torq::Component*> { &modelBox, &saveKeyButton, &forgetKeyButton, &refreshButton, &testButton, &detectButton })
        addAndMakeVisible (c);

    keyNote.setText (AiKeychain::canStore() ? "Kept in " + torq::String (AiKeychain::whereKept()) + ", never in Torqwave's settings."
                                            : "Read from " + torq::String (AiKeychain::whereKept()) + ".",
                     torq::dontSendNotification);
    status.setText ("Any server that speaks the OpenAI-compatible API: Ollama, LM Studio, llama.cpp, vLLM and the like.", torq::dontSendNotification);
    savedNote.setColour (torq::Label::textColourId, Theme::dimText);
    savedNote.setText ("Changes here are saved as you make them.", torq::dontSendNotification);
    addAndMakeVisible (savedNote);
    showEndpoint();
}

void SettingsView::showEndpoint()
{
    const auto s = getSettings();
    const auto list = s.listed();
    endpointBox.clear (torq::dontSendNotification);

    for (size_t i = 0; i < list.size(); ++i)
        endpointBox.addItem (list[i].name.isNotEmpty() ? list[i].name : "Server " + torq::String ((int) i + 1), (int) i + 1);

    if (torq::isPositiveAndBelow (s.current, (int) list.size()))
        endpointBox.setSelectedItemIndex (s.current, torq::dontSendNotification);

    const auto any = ! list.empty();
    const auto* shown = any && torq::isPositiveAndBelow (s.current, (int) list.size()) ? &list[(size_t) s.current] : nullptr;
    nameBox.setText (shown != nullptr ? shown->name : torq::String(), false);
    urlBox.setText (s.serverUrl, false);
    modelBox.clear (torq::dontSendNotification);

    if (s.model.isNotEmpty())
    {
        modelBox.addItem (s.model, 1);
        modelBox.setSelectedId (1, torq::dontSendNotification);
    }

    deleteButton.setEnabled (any);
    nameBox.setEnabled (any);
}

void SettingsView::addEndpoint()
{
    saveFromFields();
    auto s = getSettings();
    s.addEndpoint();
    setSettings (s);
    showEndpoint();
    noteSaved ("a new endpoint");
    status.setText ("Give the new server's address, then list its models.", torq::dontSendNotification);
    urlBox.grabKeyboardFocus();
}

void SettingsView::deleteEndpoint()
{
    auto s = getSettings();
    const auto list = s.listed();

    if (! torq::isPositiveAndBelow (s.current, (int) list.size()))
        return;

    // Its key goes too, unless another server in the list has the same address.
    const auto account = s.keyAccount();
    const auto name = list[(size_t) s.current].name;
    s.removeEndpoint (s.current);
    const auto shared = std::any_of (s.endpoints.begin(), s.endpoints.end(), [&] (auto& e)
    {
        Settings other;
        other.serverUrl = e.serverUrl;
        return other.keyAccount() == account;
    });

    if (account.isNotEmpty() && ! shared && AiKeychain::canStore())
        AiKeychain::erase (account.toStdString());

    setSettings (s);
    showEndpoint();
    noteSaved (name.quoted() + " deleted");
    status.setText (name.quoted() + " is deleted" + (account.isNotEmpty() && ! shared && AiKeychain::canStore() ? ", with its key." : "."),
                    torq::dontSendNotification);
}

SettingsView::~SettingsView()
{
    {
        const torq::ScopedLock sl (lock);

        if (jobClient != nullptr)
            jobClient->cancel();
    }

    stopThread (10000);
}

void SettingsView::resized()
{
    auto r = getLocalBounds();
    const auto row = [&r]
    {
        auto line = r.removeFromTop (26);
        r.removeFromTop (6);
        return line;
    };

    auto endpoint = row();
    endpointLabel.setBounds (endpoint.removeFromLeft (70));
    deleteButton.setBounds (endpoint.removeFromRight (70));
    endpoint.removeFromRight (6);
    addButton.setBounds (endpoint.removeFromRight (60));
    endpoint.removeFromRight (6);
    endpointBox.setBounds (endpoint);

    auto name = row();
    nameLabel.setBounds (name.removeFromLeft (70));
    nameBox.setBounds (name);

    auto url = row();
    urlLabel.setBounds (url.removeFromLeft (70));
    detectButton.setBounds (url.removeFromRight (100));
    url.removeFromRight (6);
    urlBox.setBounds (url);

    auto key = row();
    keyLabel.setBounds (key.removeFromLeft (70));
    forgetKeyButton.setBounds (key.removeFromRight (100));
    key.removeFromRight (6);
    saveKeyButton.setBounds (key.removeFromRight (90));
    key.removeFromRight (6);
    keyBox.setBounds (key);

    auto note = r.removeFromTop (20);
    note.removeFromLeft (70);
    keyNote.setBounds (note);
    r.removeFromTop (6);

    auto model = row();
    modelLabel.setBounds (model.removeFromLeft (70));
    testButton.setBounds (model.removeFromRight (70));
    model.removeFromRight (6);
    refreshButton.setBounds (model.removeFromRight (110));
    model.removeFromRight (6);
    modelBox.setBounds (model);

    r.removeFromTop (4);
    savedNote.setBounds (r.removeFromBottom (20).withTrimmedLeft (70));
    status.setBounds (r.withTrimmedLeft (70));
}

void SettingsView::noteSaved (const torq::String& what)
{
    savedNote.setText ("Saved at " + torq::Time::getCurrentTime().toString (false, true, true, true) + ": " + what + ".", torq::dontSendNotification);
}

void SettingsView::saveFromFields()
{
    auto s = getSettings();
    const auto oldUrl = s.serverUrl;
    s.serverUrl = urlBox.getText().trim();

    // The fields edit the endpoint in use; with none yet, typing an address makes the first.
    s.endpoints = s.listed();
    auto renamed = false;

    if (torq::isPositiveAndBelow (s.current, (int) s.endpoints.size()))
    {
        const auto name = nameBox.getText().trim();
        auto& e = s.endpoints[(size_t) s.current];

        renamed = name.isNotEmpty() && name != e.name;

        if (renamed)
            e.name = name;
    }

    const auto first = endpointBox.getNumItems() == 0 && ! s.endpoints.empty();
    setSettings (s);
    const auto shownName = torq::isPositiveAndBelow (s.current, (int) s.endpoints.size()) && s.endpoints[(size_t) s.current].name.isNotEmpty()
                               ? s.endpoints[(size_t) s.current].name : torq::String ("the server");

    if (renamed)
        noteSaved ("the name " + shownName);
    else if (s.serverUrl != oldUrl || first)
        noteSaved (shownName + "'s address");

    // Only the list changes with a new name, so the fields being typed in are left alone.
    if (first)
        showEndpoint();
    else if (renamed)
    {
        endpointBox.changeItemText (s.current + 1, s.endpoints[(size_t) s.current].name);
        endpointBox.setSelectedId (s.current + 1, torq::dontSendNotification);   // shows the new text
    }
}

torq::String SettingsView::keyFor (const Settings& s) const
{
    return savedKey (s);
}

void SettingsView::startJob (JobKind kind)
{
    if (isThreadRunning())
        return;

    if (kind == JobKind::detectLocal)
    {
        jobKind = kind;
        status.setText ("Checking localhost for Ollama (:11434), LM Studio (:1234), and llama.cpp (:8080)...", torq::dontSendNotification);
        startThread();
        return;
    }

    saveFromFields();
    jobSettings = getSettings();

    if (jobSettings.baseUrl().isEmpty())
    {
        status.setText ("Give the server's address first.", torq::dontSendNotification);
        return;
    }

    if (kind == JobKind::test && jobSettings.model.isEmpty())
    {
        status.setText ("Choose a model first: List Models asks the server for them.", torq::dontSendNotification);
        return;
    }

    jobKind = kind;
    jobKey = keyFor (jobSettings);
    status.setText (kind == JobKind::test ? "Asking " + jobSettings.model + "..." : "Asking " + jobSettings.baseUrl() + " for its models...",
                    torq::dontSendNotification);
    startThread();
}

void SettingsView::run()
{
    if (jobKind == JobKind::detectLocal)
    {
        const auto found = Ai::detectLocalServers ([this] { return threadShouldExit(); }, 1500);

        torq::MessageManager::callAsync ([safe = self, found]
        {
            if (safe == nullptr)
                return;

            if (found.empty())
            {
                safe->status.setText ("No local server found on localhost (checked Ollama :11434, LM Studio :1234, llama.cpp :8080).",
                                      torq::dontSendNotification);
                return;
            }

            const auto& best = found[0];
            auto s = safe->getSettings();
            const auto list = s.listed();
            int existing = -1;

            for (size_t i = 0; i < list.size(); ++i)
            {
                Settings tmp;
                tmp.serverUrl = list[i].serverUrl;
                if (tmp.baseUrl() == best.url || list[i].serverUrl == best.url)
                {
                    existing = (int) i;
                    break;
                }
            }

            if (existing >= 0)
                s.choose (existing);
            else
                s.addEndpoint (best.name, best.url);

            s.enabled = true;

            if (! best.models.isEmpty() && (s.model.isEmpty() || ! best.models.contains (s.model)))
                s.model = best.models[0];

            s.endpoints = s.listed();
            safe->setSettings (s);
            safe->showEndpoint();

            if (! best.models.isEmpty())
            {
                safe->modelBox.clear (torq::dontSendNotification);
                safe->modelBox.addItemList (best.models, 1);
                const auto index = best.models.indexOf (s.model);
                safe->modelBox.setSelectedItemIndex (index >= 0 ? index : 0, torq::dontSendNotification);
            }

            safe->noteSaved (best.name + " at " + best.url);
            safe->status.setText ("Found " + best.name + " at " + best.url + " (" + torq::String (best.models.size()) + " models).",
                                  torq::dontSendNotification);
        });
        return;
    }

    {
        const torq::ScopedLock sl (lock);
        jobClient = std::make_unique<Client> (jobSettings, jobKey);
    }

    torq::String text, error;
    torq::StringArray models;
    const auto started = torq::Time::getMillisecondCounterHiRes();

    if (jobKind == JobKind::test)
    {
        const auto r = jobClient->chat (torq::Array<torq::var> { message ("user", "Reply with exactly these words: Torqwave is connected.") }, {});
        const auto seconds = (torq::Time::getMillisecondCounterHiRes() - started) / 1000.0;
        error = r.error;
        text = "It answered in " + torq::String (seconds, 1) + " s: " + r.content.trim().substring (0, 200).quoted();
    }
    else
    {
        models = jobClient->listModels (error);
        text = torq::String (models.size()) + (models.size() == 1 ? " model." : " models.");
    }

    {
        const torq::ScopedLock sl (lock);
        jobClient.reset();
    }

    torq::MessageManager::callAsync ([safe = self, text, error, models]
    {
        if (safe == nullptr)
            return;

        safe->status.setText (error.isNotEmpty() ? error : text, torq::dontSendNotification);

        if (! models.isEmpty())
        {
            const auto current = safe->getSettings().model;
            safe->modelBox.clear (torq::dontSendNotification);
            safe->modelBox.addItemList (models, 1);
            const auto index = models.indexOf (current);

            if (index >= 0)
                safe->modelBox.setSelectedItemIndex (index, torq::dontSendNotification);
            else
                safe->modelBox.setSelectedItemIndex (0, torq::sendNotification);
        }
    });
}
}
