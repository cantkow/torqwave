#include "SamplerTrack.h"
#include "AiSession.h"
#include "Analysis.h"
#include "BuiltInEffects.h"
#include "ClipEffects.h"
#include "Loudness.h"
#include "Picture.h"
#include "Decrypt.h"
#include "SessionMixer.h"
#include "TrackEffects.h"
#include <tq/Fft.h>

namespace
{
    torq::var object (std::initializer_list<std::pair<const char*, torq::var>> properties)
    {
        auto* o = new torq::DynamicObject();

        for (auto& [name, value] : properties)
            o->setProperty (name, value);

        return torq::var (o);
    }

    torq::var refused (const torq::String& error)    { return object ({ { "ok", false }, { "error", error } }); }

    double round3 (double v)                          { return std::round (v * 1000.0) / 1000.0; }
    double round2 (double v)                          { return std::round (v * 100.0) / 100.0; }
    double round1 (double v)                          { return std::round (v * 10.0) / 10.0; }
    torq::var decibelsVar (double v)                  { return std::isfinite (v) ? torq::var (round2 (v)) : torq::var ("-inf"); }

    /** Briefly instantiates a Torqwave built-in effect to read its full parameter metadata for
        single-turn add + configure + automate planning. Returns nullopt for external plug-ins. */
    std::optional<Ai::SessionTools::Effect> inspectBuiltInEffect (const torq::PluginDescription& plugin,
                                                                  torq::uint32 slotId, double sampleRate)
    {
        if (plugin.pluginFormatName != BuiltInEffects::formatName)
            return std::nullopt;

        auto format = BuiltInEffects::createFormat();

        if (format == nullptr)
            return std::nullopt;

        torq::String createError;
        auto instance = format->createInstanceFromDescription (plugin, sampleRate > 0.0 ? sampleRate : 48000.0, 512, createError);

        if (instance == nullptr)
            return std::nullopt;

        Ai::SessionTools::Effect effect;
        effect.slotId = slotId;
        effect.plugin = plugin;
        effect.instrument = plugin.isInstrument;
        effect.bypassed = false;

        std::map<const torq::AudioProcessorParameter*, torq::String> ids;

        for (auto& [id, parameter] : TrackEffects::parametersById (*instance))
            ids[parameter] = id;

        for (auto* parameter : instance->getParameters())
        {
            const auto id = ids.find (parameter);

            if (id == ids.end())
                continue;

            Ai::SessionTools::Parameter about;
            about.id = id->second;
            about.name = parameter->getName (64);
            about.value = parameter->getValue();
            const auto label = parameter->getLabel().trim();
            const auto reads = [&] (float v)
            {
                const auto text = parameter->getText (v, 64).trim();
                return label.isEmpty() || text.endsWith (label) ? text : text + " " + label;
            };

            about.text = reads (about.value);
            about.lowest = reads (0.0f);
            about.highest = reads (1.0f);

            if (const auto numSteps = parameter->getNumSteps(); parameter->isDiscrete() && numSteps > 1 && numSteps <= 32)
                for (int step = 0; step < numSteps; ++step)
                    about.choices.add (reads ((float) step / (float) (numSteps - 1)));

            effect.parameters.push_back (std::move (about));
        }

        return effect;
    }

    /** A factory sequence's or kit's path as the tools name it: its folders and file from the presets' folder, "Drums/Kick/Thump.tqseq". */
    torq::String pathOf (const SequenceLibrary::Entry& e)
    {
        return e.path.joinIntoString ("/") + (e.path.isEmpty() ? "" : "/") + e.file.getFileName();
    }

    /** The instrument a chain to load starts with (a track's EFFECTS), named as SequenceFile::instrumentOf names a voice's; empty with none. */
    torq::String instrumentIn (const std::shared_ptr<torq::XmlElement>& effects)
    {
        if (effects == nullptr)
            return {};

        SequenceFile::Sequence q;
        auto voice = std::make_shared<torq::XmlElement> ("TRACKTEMPLATE");
        voice->addChildElement (new torq::XmlElement (*effects));
        q.voice = voice;
        return SequenceFile::instrumentOf (q);
    }

    torq::String barsText (double bars)
    {
        const auto whole = torq::approximatelyEqual (bars, std::round (bars));
        return (whole ? torq::String ((int) std::round (bars)) : torq::String (bars, 2)) + (torq::approximatelyEqual (bars, 1.0) ? " bar" : " bars");
    }

    // Shared pieces of the tools' parameter schemas.
    const char* trackParam = R"("track": { "description": "The track, bus or folder: its number from get_session, or its name." })";
    const char* clipParam = R"("clip": { "type": "integer", "description": "The clip's id from list_clips." })";
    const char* sectionParam = R"("section": { "description": "The section's name from get_session." })";
    const char* effectParam = R"("effect": { "description": "The plug-in in the track's chain: its number among the effects from get_session (from 1), its slot_id, its name, or \"instrument\" for an instrument track's instrument." })";
    const char* patternParam = R"("pattern": { "description": "The pattern's id, number (from 1) or name from list_patterns or get_session." })";

    // Split into three literals to stay well below MSVC's 16,380-byte string literal limit (C2026).
    const char* toolsJsonPart1 = R"JSON([
  { "name": "get_session", "description": "The session: its length, tempo, markers and regions, patterns, 3D spatial state (when enabled), and every track, bus, folder and pattern track in order with its number, kind, folder, volume, pan, mute, solo, output, sends, ducking, sidechains, effects and how many clips it holds and over what time. Call this first.",
    "parameters": { "type": "object", "properties": {} } },
  { "name": "list_clips", "description": "A track's clips: each one's id, name, start and end in seconds, gain, fades and whether it is muted.",
    "parameters": { "type": "object", "properties": { TRACK }, "required": ["track"] } },
  { "name": "add_track", "description": "Add an audio track, an instrument track, a bus, a folder or a pattern track at the end of the list (or after a track). An instrument track starts with no instrument.",
    "parameters": { "type": "object", "properties": { "kind": { "type": "string", "enum": ["audio", "instrument", "bus", "folder", "pattern"] }, "name": { "type": "string" },
                    "after": { "description": "Put it after this track: its number or name. Leave out for the end." } }, "required": ["kind"] } },
  { "name": "set_track", "description": "Change a track's, bus's or folder's name, volume (dB, -60 to +12), pan (-1 left to +1 right), mute or solo. Give only what changes.",
    "parameters": { "type": "object", "properties": { TRACK, "name": { "type": "string" }, "volume": { "type": "number" }, "pan": { "type": "number" },
                    "mute": { "type": "boolean" }, "solo": { "type": "boolean" } }, "required": ["track"] } },
  { "name": "remove_track", "description": "Remove a track, bus or folder with its clips. Removing a bus removes the sends to it; removing a folder leaves its tracks, out of it.",
    "parameters": { "type": "object", "properties": { TRACK }, "required": ["track"] } },
  { "name": "move_track", "description": "Move a track, bus or folder to another place in the list.",
    "parameters": { "type": "object", "properties": { TRACK, "to": { "type": "integer", "description": "Its new number, from 1." } }, "required": ["track", "to"] } },
  { "name": "set_folder", "description": "Put a track or bus in a folder, or take it out with folder \"none\". Folders don't go in folders.",
    "parameters": { "type": "object", "properties": { TRACK, "folder": { "description": "The folder's number or name, or \"none\"." } }, "required": ["track", "folder"] } },
  { "name": "set_output", "description": "Send a track's or bus's output into a bus in place of the mix, or back to the mix with bus \"mix\".",
    "parameters": { "type": "object", "properties": { TRACK, "bus": { "description": "The bus's number or name, or \"mix\"." } }, "required": ["track", "bus"] } },
  { "name": "set_send", "description": "Add or change a send from a track or bus to a bus, at a level in dB (-60 to +12), after the track's volume unless pre_fader. remove: true takes the send away.",
    "parameters": { "type": "object", "properties": { TRACK, "bus": { "description": "The bus's number or name." }, "level": { "type": "number" },
                    "pre_fader": { "type": "boolean" }, "remove": { "type": "boolean" } }, "required": ["track", "bus"] } },
  { "name": "move_clip", "description": "Move a clip to a new start time, and to another track if one is given.",
    "parameters": { "type": "object", "properties": { CLIP, "start": { "type": "number", "description": "Seconds." }, TRACK }, "required": ["clip"] } },
  { "name": "trim_clip", "description": "Set where a clip starts and ends in the session, in seconds, showing more or less of its audio, which stays where it is in time.",
    "parameters": { "type": "object", "properties": { CLIP, "start": { "type": "number" }, "end": { "type": "number" } }, "required": ["clip"] } },
  { "name": "split_clip", "description": "Split a clip in two at a time inside it, in seconds. The first part keeps the clip's id.",
    "parameters": { "type": "object", "properties": { CLIP, "at": { "type": "number" } }, "required": ["clip", "at"] } },
  { "name": "comp_takes", "description": "Build a comp from a clip's takes (its loop-recording passes, counted in list_clips): play take 'take' from start to end, in seconds, the rest as it was; joins are crossfaded. Without start and end, the take plays throughout and the comp ends.",
    "parameters": { "type": "object", "properties": { CLIP, "take": { "type": "integer", "description": "From 1." }, "start": { "type": "number" }, "end": { "type": "number" } },
                    "required": ["clip", "take"] } },
  { "name": "set_clip_effects", "description": "Change a clip's own effects, which change only that clip and none of its files: its pitch in semitones (-12 to +12, keeping its length; 0 for none), an effect plug-in to add at the end of its chain by its id or name from list_plugins (with the plug-in's default settings), or clear: true to take every effect off it. Give only what changes. The clip is rendered with them in the background.",
    "parameters": { "type": "object", "properties": { CLIP, "pitch": { "type": "number" }, "add": { "type": "string" }, "clear": { "type": "boolean" } }, "required": ["clip"] } },
  { "name": "set_clip", "description": "Change a clip's gain (dB, -60 to +24), fade in and fade out (seconds), or mute it. Give only what changes.",
    "parameters": { "type": "object", "properties": { CLIP, "gain": { "type": "number" }, "fade_in": { "type": "number" }, "fade_out": { "type": "number" },
                    "mute": { "type": "boolean" } }, "required": ["clip"] } },
  { "name": "remove_clip", "description": "Remove a clip. The clips after it stay where they are.",
    "parameters": { "type": "object", "properties": { CLIP }, "required": ["clip"] } },
  { "name": "add_marker", "description": "Add a marker at a time, or a region from start to end, in seconds on the session's time.",
    "parameters": { "type": "object", "properties": { "start": { "type": "number" }, "end": { "type": "number" }, "name": { "type": "string" } }, "required": ["start"] } },
  { "name": "add_note_clip", "description": "Add a note clip to an instrument track, with its notes. Note times are seconds from the clip's start. With loop_length the notes repeat every that many seconds to the clip's end, so a one-bar pattern can fill many bars; notes must then start inside the first loop.",
    "parameters": { "type": "object", "properties": { TRACK, "start": { "type": "number", "description": "Seconds, where the clip starts in the session." },
                    "length": { "type": "number", "description": "Seconds the clip lasts." }, "loop_length": { "type": "number", "description": "Seconds; leave out to play the notes once." },
                    "name": { "type": "string" },
                    "notes": { "type": "array", "items": { "type": "object", "properties": { "pitch": { "type": "integer", "description": "MIDI note, 0 to 127: 60 is middle C, C4 (so C2 is 36)" },
                               "start": { "type": "number" }, "length": { "type": "number" }, "velocity": { "type": "integer", "description": "1 to 127; 100 when left out" } },
                               "required": ["pitch", "start", "length"] } } },
                    "required": ["track", "start", "length", "notes"] } },
  { "name": "set_instrument", "description": "Choose or replace an instrument track's instrument: an instrument plug-in by its id or name from list_plugins with instruments: true, and optionally one of its sounds from list_instrument_presets: a preset the user saved or a factory sound of one of Torqwave's own instruments (Torqwave Synth, Basic Drums, StringSwarm). It is loaded when the plan is applied. On a track that already plays that same instrument, give the preset alone to change to it; give a different plugin to replace the instrument.",
    "parameters": { "type": "object", "properties": { TRACK, "plugin": { "type": "string" }, "preset": { "type": "string", "description": "A saved preset's or a factory sound's name; leave out for the instrument's own start" } }, "required": ["track"] } },
  { "name": "list_instrument_presets", "description": "The sounds an instrument can be given (the plug-in by id or name, or the instrument a track plays): the presets the user has saved for it, and for Torqwave's own instruments their factory sounds (Torqwave Synth's patches, Basic Drums' kits, StringSwarm's presets). Torqwave Synth has over a thousand patches: narrow them with category (the result names the categories) and search (words in the name); at most 60 come back, with how many more there are. Other instruments, drum samplers above all, keep their kits and sounds in their own browsers: those can be chosen here only once the user has saved them with Save Instrument Preset.",
    "parameters": { "type": "object", "properties": { "plugin": { "type": "string" }, TRACK,
                    "category": { "type": "string", "description": "One of the factory sounds' categories, as the result names them." },
                    "search": { "type": "string", "description": "Words that must all be in a factory sound's name, category or description." } } } },
  { "name": "find_sequence_presets", "description": "Find factory sequences and kits (the Sequence Library's Presets) by role, style, energy, character and search words. At most 40 come back, with how many more match; each has its name, path, role, bars, the tempo it was written at, key, style, energy, character, whether it brings an instrument, and what it does. With nothing to narrow by, the result also names the roles and styles there are.",
    "parameters": { "type": "object", "properties": {
                    "role": { "type": "string", "description": "Drums, Bass, Harmony, Pads, Arps, Melody, SFX, or Kits for whole kits." },
                    "style": { "type": "string", "description": "A genre (\"Floor\") or a genre and style (\"Floor/Dark Floor\"), as the result names them." },
                    "energy": { "type": "integer", "description": "1 (an intro tool) to 5 (peak)." },
                    "character": { "type": "array", "items": { "type": "string" }, "description": "Any of Dark, Bright, Sparse, Dense, Straight, Swung, Clean, Distorted; a preset must have every one given." },
                    "search": { "type": "string", "description": "Words that must all be in its name, key, tags, folders, style or description." } } } },
  { "name": "add_sequence_preset", "description": "Put a factory sequence into the session at a bar, as dropping it from the Sequence Library does. Without a track it goes on a new instrument track named for it, with the instrument and effects it brings (loaded when the plan is applied, not part of its undo step). With a track it goes on that instrument track: its notes only, played by the track's instrument, a drum part on the keys of the track's drum map. It plays on the same beats at the session's tempo.",
    "parameters": { "type": "object", "properties": { "preset": { "type": "string", "description": "Its name or path from find_sequence_presets." }, TRACK,
                    "bar": { "type": "integer", "description": "The bar it starts on, from 1; bar 1 when left out." } }, "required": ["preset"] } },
  { "name": "add_kit", "description": "Put a factory kit (sequences made to play together: a groove's kick, snare and hats, or a bass with its chords) into the session at a bar, as dropping it does: a folder track named for it and a new track in it for each part, each with the instrument it brings (loaded when the plan is applied, not part of its undo step).",
    "parameters": { "type": "object", "properties": { "kit": { "type": "string", "description": "Its name or path from find_sequence_presets with role Kits." },
                    "bar": { "type": "integer", "description": "The bar it starts on, from 1; bar 1 when left out." } }, "required": ["kit"] } },
  { "name": "decrypt_clip", "description": "Decrypt: find a Torqwave Synth patch that plays like a recording of one note in an audio clip, for an instrument track that plays Torqwave Synth already. The clip's first note (held or plucked; up to 4 s of it are matched) has its pitch found; a search renders thousands of patches at that note and keeps the nearest by their spectra over time and their loudness. It takes a few seconds and returns the lock: how near the patch sounds, 0 to 100 % (100 the same spectrum and loudness, 0 far apart). The effects are off while matching, and one note or one held chord is matched (no riffs): a chord of three or more notes is found and every candidate is played as that chord. A sound the synth made is found again closely (a lock of 85 % or more); anything else gives a patch in its spirit: close for synth sounds, loose for voices, real drums and samples. The patch is put on the synth once the plan is applied.",
    "parameters": { "type": "object", "properties": { CLIP, TRACK,
                    "words": { "type": "string", "description": "What the user said the sound is (\"a reese\", \"match the body, not the click\"), when they said it." },
                    "tables_only": { "type": "boolean", "description": "true: only the synth's own waves (never a table sampled from the clip). Leave out for either." } }, "required": ["clip", "track"] } },
  { "name": "table_from_clip", "description": "Give one oscillator of the Torqwave Synth an instrument track plays a Sampled wavetable made from an audio clip (up to 30 s of it): the clip's tone at steps through it, so the oscillator's Position plays through the sound from start to end. The rest of the patch stays as it is. Made once the plan is applied.",
    "parameters": { "type": "object", "properties": { CLIP, TRACK, "oscillator": { "type": "integer", "description": "1 to 9." } }, "required": ["clip", "track", "oscillator"] } },
)JSON";
    const char* toolsJsonPart2 = R"JSON(
  { "name": "sampler_from_clip", "description": "Make an audio clip the sound of a new instrument track playing Torqwave Sampler, the sampler built in. Across the keys (the default): the clip's part of its file plays at every key, its pitch found so the key it was recorded at plays it as it is. With slices: the clip is cut at its hits (or at the markers its file has there), each slice goes on its own key from C2 (36) up, a note clip that plays the slices as the sound was is put where the audio clip is, and the audio clip is muted, so the session sounds the same and every hit is a note to move with the note tools. It samples the file as recorded, without the clip's gain, fades or effects. The sampler is loaded once the plan is applied.",
    "parameters": { "type": "object", "properties": { CLIP, "slices": { "type": "boolean", "description": "true: cut it into slices on keys, with the notes that play them. Leave out to play it across the keys." } }, "required": ["clip"] } },
  { "name": "set_sampler", "description": "Change the Torqwave Sampler an instrument track already plays: a zone's keys, root, part, loop and switches, or how it plays (zones across the keys, or slices). Give only what should change. Times are seconds from the start of the sample. Made once the plan is applied, outside its undo step. get_session says what a sampler holds.",
    "parameters": { "type": "object", "properties": { TRACK,
                    "zone": { "type": "integer", "description": "Which zone (or slice), from 1; 1 when left out." },
                    "root": { "type": "string", "description": "The key that plays the sample at its own pitch, as a note name (A2) or number." },
                    "tune": { "type": "number", "description": "Cents, -100 to 100." },
                    "low_key": { "type": "string" }, "high_key": { "type": "string" },
                    "low_velocity": { "type": "integer", "description": "1 to 127." }, "high_velocity": { "type": "integer" },
                    "start": { "type": "number", "description": "Where the part played starts." }, "end": { "type": "number" },
                    "loop": { "type": "string", "enum": ["off", "forward", "back_and_forth"] },
                    "loop_start": { "type": "number" }, "loop_end": { "type": "number" },
                    "crossfade_ms": { "type": "number", "description": "For a forward loop: how much of its end fades into what comes before its start, 0 to 500." },
                    "one_shot": { "type": "boolean", "description": "true: plays to its end whatever the note's length, and doesn't loop." },
                    "reverse": { "type": "boolean" },
                    "find_pitch": { "type": "boolean", "description": "true: measure the sample's pitch and set root and tune from it." },
                    "find_loop": { "type": "boolean", "description": "true: look for a loop in the held part of the sound and set it, with a crossfade." },
                    "mode": { "type": "string", "enum": ["keys", "slices"], "description": "slices: cut the first zone's sample into slices on keys. keys: the sample whole again, one zone over every key." },
                    "slice_at": { "type": "string", "enum": ["hits", "markers", "regions", "equal_parts"], "description": "Where slices are cut; cuts again." },
                    "parts": { "type": "integer", "description": "For equal_parts: 2 to 64." },
                    "sensitivity": { "type": "number", "description": "For hits: 0 to 100; 100 cuts at every attack found, lower only at the louder ones." } }, "required": ["track"] } },
  { "name": "list_drum_maps", "description": "The drum maps the user has saved, by name: each is a kit's sounds, the key each is on and the General MIDI drum it stands for. With a track, also the map that track has now.",
    "parameters": { "type": "object", "properties": { TRACK } } },
  { "name": "set_drum_map", "description": "Give an instrument track a saved drum map by its name from list_drum_maps, or \"General MIDI\" for the standard layout. The map names the drum grid's rows and says which key of the kit each General MIDI drum is on. Notes already on the track stay where they are until remap_clip_notes moves them.",
    "parameters": { "type": "object", "properties": { TRACK, "map": { "type": "string" } }, "required": ["track", "map"] } },
  { "name": "remap_clip_notes", "description": "Move a note clip's notes between General MIDI's keys and the keys of its track's drum map: to \"map\" puts a General MIDI pattern on the kit's keys, to \"general_midi\" brings it back. Each note moves once, from where it was.",
    "parameters": { "type": "object", "properties": { CLIP, "to": { "type": "string", "enum": ["map", "general_midi"] } }, "required": ["clip", "to"] } },
  { "name": "set_automation", "description": "Draw automation of a track's or bus's volume, pan, 3D/surround pan (surround_x, surround_y, surround_z, surround_width, surround_size, lfe), or a parameter of one of its effects or its instrument (give effect, and the parameter's name or id from list_effect_parameters): points joined by straight lines, held before the first and after the last. Volume points are dB (-60 to +12), pan/surround_x/surround_y/surround_z are -1 to +1, surround_width/surround_size are 0 to 1, lfe is -60 to +10 dB, and an effect's parameter is 0 to 1. The points replace the parameter's automation; no points remove it. Works on both existing effects and effects newly added in this plan.",
    "parameters": { "type": "object", "properties": { TRACK, "parameter": { "type": "string", "description": "volume, pan, surround_x, surround_y, surround_z, surround_width, surround_size, lfe, or with effect the effect's parameter" }, FXREF,
      "points": { "type": "array", "items": { "type": "object", "properties": { "time": { "type": "number", "description": "seconds" }, "value": { "type": "number" } }, "required": ["time", "value"] } } },
      "required": ["track", "parameter", "points"] } },
  { "name": "add_track_effect", "description": "Add an effect plug-in, by its id or name from list_plugins, to a track's or bus's effects: at the end, or at a place among them (from 1). Returns a provisional slot_id so list_effect_parameters (for built-in effects), set_track_effect, set_automation, and set_sidechain can configure it immediately in the same plan.",
    "parameters": { "type": "object", "properties": { "plugin": { "type": "string" }, TRACK, "position": { "type": "integer", "description": "Its place among the effects, from 1; leave out for the end." } }, "required": ["plugin", "track"] } },
  { "name": "remove_track_effect", "description": "Take an effect off a track's or bus's chain, with any automation and sidechain of its parameters. An instrument track's instrument stays.",
    "parameters": { "type": "object", "properties": { TRACK, FXREF }, "required": ["track", "effect"] } },
  { "name": "move_track_effect", "description": "Move an effect to another place in a track's or bus's chain (from 1, among the effects; the instrument stays first). The sound goes through the effects in order.",
    "parameters": { "type": "object", "properties": { TRACK, FXREF, "to": { "type": "integer" } }, "required": ["track", "effect", "to"] } },
  { "name": "list_effect_parameters", "description": "The parameters of an effect on a track (existing or newly added Torqwave built-in effect), or of its instrument: each one's id, name, value (0 to 1) and how it reads, how its lowest and highest values read, and for a parameter of a few steps what each reads. find narrows the list to names containing it.",
    "parameters": { "type": "object", "properties": { TRACK, FXREF, "find": { "type": "string" } }, "required": ["track", "effect"] } },
  { "name": "set_track_effect", "description": "Change an effect's or an instrument's settings (works on both existing effects and effects newly added in this plan): switch an effect off (bypass true) or on, and set parameters, each by its name or id from list_effect_parameters, to a value from 0 to 1 or to text as the plug-in reads it (\"-6 dB\", \"Hall\", one of a stepped parameter's choices). Made when the plan is applied, not part of its undo step. A parameter with automation follows its automation instead.",
    "parameters": { "type": "object", "properties": { TRACK, FXREF, "bypass": { "type": "boolean" },
      "parameters": { "type": "array", "items": { "type": "object", "properties": { "parameter": { "type": "string" }, "value": { "type": "number" }, "text": { "type": "string" } }, "required": ["parameter"] } } },
      "required": ["track", "effect"] } },
  { "name": "freeze_track", "description": "Freeze a track (freeze true, the default): its clips are rendered through its effects and instrument, from the session's start to its last clip's end and a 5 s tail, and it plays that render instead, sparing the computer; its clips and effects can't change until it is unfrozen. Or unfreeze it (freeze false). Freezing renders once the plan is applied, with the rest of the plan in place, as its own undo step.",
    "parameters": { "type": "object", "properties": { TRACK, "freeze": { "type": "boolean" } }, "required": ["track"] } },
  { "name": "bounce_track", "description": "Bounce a track: render it as it goes to the mix, through its effects, volume, pan and automation, onto a new track right after it (with its sends, output and folder) and mute it. Over start to end in seconds, or the whole track when left out. It renders once the plan is applied, with the rest of the plan in place, as its own undo step; the new track isn't in this plan.",
    "parameters": { "type": "object", "properties": { TRACK, "start": { "type": "number" }, "end": { "type": "number" } }, "required": ["track"] } },
 { "name": "add_section", "description": "Add a section (Intro, Verse, Chorus...) to the arranger over a span of the session, in seconds; best on bar lines. Sections may not overlap.",
    "parameters": { "type": "object", "properties": { "name": { "type": "string" }, "start": { "type": "number" }, "end": { "type": "number" } }, "required": ["name", "start", "end"] } },
  { "name": "move_section", "description": "Move a section, with everything on every track in it (clips, notes, automation, markers, and its tempo when it is whole bars), so it starts at a time in seconds in the session as it will be: the gap it leaves closes, and room opens where it goes. With copy, a copy goes there and the section stays (\"double the chorus\": copy it to its own end).",
    "parameters": { "type": "object", "properties": { SECTION, "to": { "type": "number" }, "copy": { "type": "boolean" } }, "required": ["section", "to"] } },
  { "name": "delete_section", "description": "Delete a section and everything in its time; what comes after moves back to close the gap.",
    "parameters": { "type": "object", "properties": { SECTION }, "required": ["section"] } },
  { "name": "change_section_bars", "description": "Make a section longer or shorter by whole bars, at its start or its end: more bars put empty bars in (at the tempo there) and the rest of the session moves later; fewer take those bars and what is in them out, and the rest moves back.",
    "parameters": { "type": "object", "properties": { SECTION, "bars": { "type": "integer", "description": "Bars to add (positive) or take away (negative)." },
                    "at": { "type": "string", "enum": ["start", "end"] } }, "required": ["section", "bars"] } },
  { "name": "set_arrangement", "description": "Set the arrangement chain: the sections in the order to play them (a section may come more than once), and whether playback follows it. An empty list clears it.",
    "parameters": { "type": "object", "properties": { "sections": { "type": "array", "items": { "type": "string" }, "description": "Section names, in order." },
                    "play": { "type": "boolean" } }, "required": ["sections"] } },
  { "name": "set_tempo", "description": "Set the session's tempo (20 to 400 beats a minute) and beats in a bar (1 to 16) from the start.",
    "parameters": { "type": "object", "properties": { "bpm": { "type": "number" }, "beats_per_bar": { "type": "integer" } }, "required": ["bpm"] } },
  { "name": "fit_tempo_to_hits", "description": "Working to picture: find the tempo that puts hit markers (cuts and hits in the picture) on the beat, and set it. land_on: beats or bars give one tempo from the session's start, in place of any tempo changes; bar_lines gives a tempo map with each hit on the first beat of a bar, its tempo kept near the best fit. Looks between min_bpm and max_bpm (80 % to 125 % of the tempo now when left out). Returns the tempo and how far each hit lands from its beat or bar, in ms.",
    "parameters": { "type": "object", "properties": { "markers": { "type": "array", "items": { "type": "string" }, "description": "The point markers' names from get_session; leave out for every point marker." },
                    "land_on": { "type": "string", "enum": ["beats", "bars", "bar_lines"] }, "min_bpm": { "type": "number" }, "max_bpm": { "type": "number" } } } },
  { "name": "store_scene", "description": "Keep the mix as it is now (every track's and bus's volume, pan, mute, solo, polarity and sends) as a mixer scene, by a name. A scene of that name is replaced by the mix now. get_session lists the scenes.",
    "parameters": { "type": "object", "properties": { "name": { "type": "string" } }, "required": ["name"] } },
  { "name": "recall_scene", "description": "Set the mix back to a mixer scene's (by its name from get_session): the volume, pan, mute, solo, polarity and sends of every track it holds. Tracks added since keep theirs.",
    "parameters": { "type": "object", "properties": { "name": { "type": "string" } }, "required": ["name"] } },
)JSON";
    const char* toolsJsonPart3 = R"JSON(
  { "name": "list_patterns", "description": "List all multi-channel SessionPatterns: each pattern's id, number, name, bars, steps_per_bar, swing, active channels, and placed clip count.",
    "parameters": { "type": "object", "properties": {} } },
  { "name": "create_pattern", "description": "Create a new multi-channel SessionPattern (1 to 256 bars, 8/12/16/24/32 steps per bar, swing 0.5 to 0.75).",
    "parameters": { "type": "object", "properties": { "name": { "type": "string" }, "bars": { "type": "integer", "description": "1 to 256; default 1." },
                    "steps_per_bar": { "type": "integer", "enum": [8, 12, 16, 24, 32], "description": "Default 16." },
                    "swing": { "type": "number", "description": "0.5 (straight) to 0.75; default 0.5." } } } },
  { "name": "set_pattern_grid", "description": "Update bars (1 to 256), steps_per_bar (8/12/16/24/32), and/or swing (0.5 to 0.75) on an existing pattern.",
    "parameters": { "type": "object", "properties": { PATTERN, "bars": { "type": "integer" }, "steps_per_bar": { "type": "integer", "enum": [8, 12, 16, 24, 32] },
                    "swing": { "type": "number" } }, "required": ["pattern"] } },
  { "name": "set_pattern_steps", "description": "Program Channel Rack steps for an instrument track inside a pattern using either a 0-based steps list (e.g. [0, 4, 8, 12]) or a grid string (e.g. \"x...x...x...x...\" where X is accented 0.95, x is 0.80, and . / - / _ / space is off).",
    "parameters": { "type": "object", "properties": { PATTERN, TRACK,
                    "steps": { "type": "array", "items": { "type": "integer" }, "description": "0-based step indices to activate." },
                    "grid": { "type": "string", "description": "Step pattern string: X accented, x normal, ./-/_/space off (| ignored as bar divider)." },
                    "pitch": { "description": "MIDI pitch 0-127 or note name (C4, C2); defaults to 36 for drum tracks, 60 otherwise." },
                    "velocity": { "type": "number", "description": "Velocity (0.05 to 1.0 or 1 to 127); default 0.80." },
                    "clear": { "type": "boolean", "description": "Clear unlisted steps in the channel (default true for steps array)." } },
                    "required": ["pattern", "track"] } },
  { "name": "set_pattern_notes", "description": "Write Piano Roll notes into an instrument track's channel inside a pattern. Note times are seconds from the pattern's start.",
    "parameters": { "type": "object", "properties": { PATTERN, TRACK,
                    "notes": { "type": "array", "items": { "type": "object", "properties": {
                      "pitch": { "description": "MIDI note 0 to 127 or note name (C4)." },
                      "start": { "type": "number", "description": "Seconds from pattern start." },
                      "length": { "type": "number", "description": "Seconds." },
                      "velocity": { "type": "number", "description": "1 to 127 (or 0.05 to 1.0); default 100." } },
                      "required": ["pitch", "start", "length"] } },
                    "clear": { "type": "boolean", "description": "true (default) replaces channel notes; false merges with existing notes." } },
                    "required": ["pattern", "track", "notes"] } },
  { "name": "place_pattern", "description": "Place a linked multi-channel pattern clip onto a Pattern Track (auto-selecting or creating one when track is omitted) at a bar (from 1) or position (seconds), with optional repeats.",
    "parameters": { "type": "object", "properties": { PATTERN, TRACK,
                    "bar": { "type": "integer", "description": "Bar to place at, from 1 (default 1)." },
                    "position": { "type": "number", "description": "Position in seconds (overrides bar if given)." },
                    "repeats": { "type": "integer", "description": "How many pattern lengths to span, 1 to 256 (default 1)." } },
                    "required": ["pattern"] } },
  { "name": "clone_pattern", "description": "Clone an existing multi-channel pattern into a new independent pattern.",
    "parameters": { "type": "object", "properties": { PATTERN, "name": { "type": "string" } }, "required": ["pattern"] } },
  { "name": "split_pattern_by_channel", "description": "Split a multi-channel pattern into one single-channel pattern per active instrument channel. With replace_placed: true, replaces placed instances on the timeline with stacked single-channel clips.",
    "parameters": { "type": "object", "properties": { PATTERN, "replace_placed": { "type": "boolean" } }, "required": ["pattern"] } },
  { "name": "set_spatial_mode", "description": "Enable or disable 3D Spatial / ADM BWF mixing mode (7.1.2 bed + objects) and optionally choose the real-time monitoring format.",
    "parameters": { "type": "object", "properties": { "enabled": { "type": "boolean" },
                    "monitor": { "type": "string", "enum": ["stereo", "binaural", "5.1", "5.1.4", "7.1", "7.1.2", "7.1.4", "9.1.6"] } },
                    "required": ["enabled"] } },
  { "name": "set_track_spatial", "description": "Configure a track's or bus's 3D Spatial / surround properties: role (bed or object; buses stay bed), coordinates x/y/z (-1 to +1), width and size (0 to 1), lfe_db (-60 to +10, or \"off\"), binaural distance (off, near, mid, far), stereo_object, and cartesian mode. Give only what changes.",
    "parameters": { "type": "object", "properties": { TRACK,
                    "role": { "type": "string", "enum": ["bed", "object"] },
                    "x": { "type": "number" }, "y": { "type": "number" }, "z": { "type": "number" },
                    "width": { "type": "number" }, "size": { "type": "number" },
                    "lfe_db": { "description": "LFE send in dB (-60 to +10), or \"off\"." },
                    "binaural": { "type": "string", "enum": ["off", "near", "mid", "far"] },
                    "stereo_object": { "type": "boolean" }, "cartesian": { "type": "boolean" } },
                    "required": ["track"] } },
  { "name": "set_ducking", "description": "Configure or disable automatic track ducking under a key track (e.g. duck Bass under Kick or Music under Voice). Pass off: true to disable ducking.",
    "parameters": { "type": "object", "properties": { TRACK, "off": { "type": "boolean" },
                    "key_track": { "description": "Key track number or name that triggers ducking." },
                    "amount_db": { "type": "number", "description": "Ducking depth in dB (-60 to -1, default -12)." },
                    "threshold_db": { "type": "number", "description": "Key threshold in dBFS (-80 to 0, default -40)." },
                    "attack_ms": { "type": "number", "description": "Attack time in ms (1 to 500, default 10)." },
                    "release_ms": { "type": "number", "description": "Release time in ms (10 to 5000, default 300)." } },
                    "required": ["track"] } },
  { "name": "set_sidechain", "description": "Connect or disconnect a key track into the sidechain input of an effect on a track or bus (works on both existing effects and newly added effects in this plan). Pass off: true to disconnect.",
    "parameters": { "type": "object", "properties": { TRACK, FXREF, "off": { "type": "boolean" },
                    "key_track": { "description": "Key track number or name feeding the effect's sidechain input." } },
                    "required": ["track", "effect"] } },
  { "name": "measure_session_range", "description": "Render a bounded range of the working-copy session offline (up to 30 seconds) and measure master integrated LUFS, true peak (dBTP), sample peak (dBFS), RMS (dBFS), crest factor (dB), stereo correlation, per-track peak/RMS levels, and optional 5-band spectral masking overlap between two tracks (compare_tracks).",
    "parameters": { "type": "object", "properties": {
                    "start": { "type": "number", "description": "Start time in seconds (default 0)." },
                    "end": { "type": "number", "description": "End time in seconds (default min(session length, start + 15), capped at 30 s span)." },
                    "compare_tracks": { "type": "array", "items": {}, "description": "Optional pair of 2 track numbers or names [trackA, trackB] for 5-band spectral masking comparison." } } } }
])JSON";
}

namespace Ai
{
    SessionTools::SessionTools (SessionState s, torq::String name, torq::StringArray& planSteps,
                                std::map<torq::uint32, torq::PluginDescription> trackInstruments, FindInstrument find, PresetsOf presets,
                                Chains trackChains, FindInstrument findEffectPlugin)
        : state (std::move (s)), sessionName (std::move (name)), steps (planSteps),
          instruments (std::move (trackInstruments)), findInstrument (std::move (find)), presetsOf (std::move (presets)),
          chains (std::move (trackChains)), findEffect (std::move (findEffectPlugin))
    {
    }

    std::vector<SessionTools::InstrumentLoad> SessionTools::getInstrumentLoads() const
    {
        std::vector<InstrumentLoad> kept;

        for (auto& l : loads)
            if (const auto* t = state.findTrack (l.trackId); t != nullptr && t->takesNoteClips())
                kept.push_back (l);

        return kept;
    }

    std::vector<SessionTools::SynthChange> SessionTools::getSynthChanges() const
    {
        std::vector<SynthChange> kept;

        for (auto& c : synthChanges)
            if (const auto* t = state.findTrack (c.trackId); t != nullptr && t->takesNoteClips())
                kept.push_back (c);

        return kept;
    }

    std::vector<SessionTools::VoiceLoad> SessionTools::getVoiceLoads() const
    {
        std::vector<VoiceLoad> kept;

        for (auto& v : voices)
            if (state.findTrack (v.trackId) != nullptr)
                kept.push_back (v);

        return kept;
    }

    const SessionTools::VoiceLoad* SessionTools::voiceOf (torq::uint32 trackId) const
    {
        for (auto& v : voices)
            if (v.trackId == trackId)
                return &v;

        return nullptr;
    }

    std::vector<SessionTools::ChainChange> SessionTools::getChainChanges() const
    {
        std::vector<ChainChange> kept;

        for (auto& t : state.tracks)
        {
            if (const auto p = planned.find (t.id); p != planned.end())
            {
                ChainChange change { t.id, {} };

                for (auto& slot : p->second)
                    change.chain.push_back (slot);

                kept.push_back (std::move (change));
            }
        }

        return kept;
    }

    std::vector<SessionTools::Render> SessionTools::getRenders() const
    {
        std::vector<Render> kept;

        for (auto& r : renders)
            if (state.findTrack (r.trackId) != nullptr)
                kept.push_back (r);

        return kept;
    }

    std::vector<SessionTools::PlannedSlot>& SessionTools::chainOf (torq::uint32 trackId)
    {
        if (const auto p = planned.find (trackId); p != planned.end())
            return p->second;

        return planned[trackId] = viewOf (trackId);
    }

    std::vector<SessionTools::PlannedSlot> SessionTools::viewOf (torq::uint32 trackId) const
    {
        if (const auto p = planned.find (trackId); p != planned.end())
            return p->second;

        std::vector<PlannedSlot> chain;

        if (const auto c = chains.find (trackId); c != chains.end())
        {
            for (auto& e : c->second)
            {
                PlannedSlot slot;
                slot.slotId = e.slotId;
                slot.plugin = e.plugin;
                slot.instrument = e.instrument;
                slot.bypassed = e.bypassed;
                slot.was = &e;
                chain.push_back (std::move (slot));
            }
        }

        return chain;
    }

    std::optional<size_t> SessionTools::effectOf (torq::uint32 trackId, const torq::var& which, torq::String& error) const
    {
        const auto chain = viewOf (trackId);
        const auto text = which.toString().trim();
        const auto& t = *state.findTrack (trackId);
        std::vector<size_t> effects;

        for (size_t i = 0; i < chain.size(); ++i)
            if (! chain[i].instrument)
                effects.push_back (i);

        if (text.isEmpty())
        {
            error = "say which effect: its number from get_session, its name, or \"instrument\"";
            return std::nullopt;
        }

        if (text.equalsIgnoreCase ("instrument"))
        {
            if (! chain.empty() && chain.front().instrument)
                return (size_t) 0;

            error = t.name.quoted() + " has no instrument loaded" + (t.isInstrument ? torq::String (" yet: one chosen in this plan is set once it is there") : torq::String());
            return std::nullopt;
        }

        if (which.isInt() || which.isInt64() || which.isDouble() || text.containsOnly ("0123456789"))
        {
            const auto raw = text.getLargeIntValue();

            if (text.isNotEmpty() && raw >= 1 && raw <= (torq::int64) effects.size())
                return effects[(size_t) raw - 1];

            if (raw > 0)
                for (size_t i = 0; i < chain.size(); ++i)
                    if ((torq::int64) chain[i].slotId == raw)
                        return i;

            error = t.name.quoted() + " has " + (effects.empty() ? torq::String ("no effects") : torq::String ((int) effects.size()) + " effect" + (effects.size() == 1 ? "" : "s"))
                    + ": there is no effect " + text;
            return std::nullopt;
        }

        std::vector<size_t> named;

        for (size_t i = 0; i < chain.size(); ++i)
            if (chain[i].plugin.name.equalsIgnoreCase (text))
                named.push_back (i);

        if (named.size() == 1)
            return named.front();

        error = named.empty() ? t.name.quoted() + " has no effect called " + text.quoted()
                              : t.name.quoted() + " has " + torq::String ((int) named.size()) + " called " + text.quoted() + ": say which by its number";
        return std::nullopt;
    }

    const SessionTools::Parameter* SessionTools::parameterOf (const Effect& e, const torq::String& which, torq::String& error)
    {
        const auto wanted = which.trim();

        for (auto& p : e.parameters)
            if (p.id == wanted)
                return &p;

        const Parameter* found = nullptr;
        int count = 0;

        for (auto& p : e.parameters)
            if (p.name.trim().equalsIgnoreCase (wanted))
                found = &p, ++count;

        if (count == 1)
            return found;

        error = count > 1 ? e.plugin.name + " has " + torq::String (count) + " parameters called " + wanted.quoted() + ": give its id from list_effect_parameters"
                          : e.plugin.name + " has no parameter called " + wanted.quoted() + " (list_effect_parameters lists them)";
        return nullptr;
    }

    torq::String SessionTools::chainRefusal (const SessionTrack& t) const
    {
        if (t.isControl())
            return torq::String (t.isFolder ? "a folder" : "a VCA fader") + " has no effects: they go on its tracks or a bus";

        if (t.isPattern)
            return t.name.quoted() + " is a pattern track and has no effects: effects go on the instrument tracks its patterns play";

        if (t.isFrozen())
            return t.name.quoted() + " is frozen: its effects can't change until it is unfrozen (freeze_track with freeze false)";

        if (voiceOf (t.id) != nullptr)
            return t.name.quoted() + "'s instrument and effects arrive with its sequence when the plan is applied: they can be changed in a later request";

        return {};
    }

    torq::Array<torq::var> SessionTools::toolDefinitions()
    {
        const auto text = (torq::String (toolsJsonPart1) + toolsJsonPart2 + toolsJsonPart3)
                              .replace ("TRACK", trackParam)
                              .replace ("CLIP", clipParam)
                              .replace ("SECTION", sectionParam)
                              .replace ("FXREF", effectParam)
                              .replace ("PATTERN", patternParam);
        torq::Array<torq::var> tools;

        const auto parsed = torq::JSON::parse (text);

        if (auto* list = parsed.getArray())
            for (auto& t : *list)
                tools.add (object ({ { "type", "function" }, { "function", t } }));

        jassert (tools.size() == 60);
        return tools;
    }

    torq::String SessionTools::instructions()
    {
        return "You are working on a multitrack session: tracks of audio clips, instrument tracks of note clips, buses that tracks send to "
               "or play into (including acyclic bus-to-bus sends), folders that gather tracks, and pattern tracks that hold linked multi-channel patterns. "
               "Times are seconds from the session's start. Tracks are named by their number in get_session's list or by their name; numbers change when "
               "tracks are added, moved or removed, so call get_session again after that. Clips are named by their id from list_clips. Each change adds a "
               "step to the plan; nothing reaches the session until the user applies it. "
               "Notes go in note clips on instrument tracks (add_note_clip) or in multi-channel SessionPatterns (create_pattern, set_pattern_grid, "
               "set_pattern_steps, set_pattern_notes, place_pattern, clone_pattern, split_pattern_by_channel, list_patterns); a beat lasts 60 / tempo seconds. "
               "Drum instruments mostly follow General MIDI: kick 36, snare 38, clap 39, closed hi-hat 42, open hi-hat 46, crash 49, ride 51. "
               "An instrument's sounds are the presets the user saved for it and, for Torqwave's own instruments (Torqwave Synth, Basic Drums, StringSwarm), "
               "their factory sounds: look them up with list_instrument_presets (with category and search for Torqwave Synth's many patches) and give "
               "set_instrument a name from the list. set_instrument can load an instrument onto an empty track, switch presets on the current instrument, "
               "or replace an existing instrument with a different plug-in. When a request names a sound that isn't there, choose among the nearest names "
               "or say which there are rather than guessing. "
               "Factory sequences and kits: find_sequence_presets finds them by role, style, energy and character; add_sequence_preset and add_kit put one "
               "at a bar, on the session's beats at its tempo (set_tempo first when the request names a tempo). The instruments they bring are loaded once "
               "the plan is applied, aren't undone with it, and can be changed only in a later request. Drum maps (a kit whose drums are not on General "
               "MIDI's keys): list_drum_maps, set_drum_map, and remap_clip_notes to move a clip's notes to the map's keys or back. "
               "A track's effects: get_session lists them in order; add_track_effect, remove_track_effect and move_track_effect change the chain; "
               "list_effect_parameters reads an effect's or instrument's parameters and set_track_effect sets them or switches an effect off. "
               "add_track_effect assigns a provisional slot_id so you can add, inspect (for Torqwave built-in effects), configure, automate (set_automation), "
               "and sidechain (set_sidechain) a new effect in the same turn. Chain changes and settings are made once the plan is applied and aren't undone "
               "with it. Automation (set_automation) of volume, pan, 3D/surround pan (surround_x, surround_y, surround_z, surround_width, surround_size, lfe), "
               "or an effect's parameter takes over from the setting while it has points. "
               "Routing & dynamics: set_output routes into a bus, set_send creates track-to-bus or acyclic bus-to-bus sends, set_ducking ducks a track under "
               "a key track, and set_sidechain feeds a key track into an effect's sidechain input. "
               "3D Spatial / ADM BWF mixing: set_spatial_mode toggles 3D Spatial mode and sets the monitoring format (stereo, binaural, 5.1, 5.1.4, 7.1, "
               "7.1.2, 7.1.4, 9.1.6); set_track_spatial sets a track's role (bed/object), coordinates (x, y, z), width, size, lfe_db, binaural distance "
               "(off/near/mid/far), stereo_object, and cartesian mode. "
               "Mix inspection: measure_session_range renders up to 30 s offline to report master integrated LUFS, true peak (dBTP), sample peak, RMS, "
               "crest factor, stereo correlation, per-track peak/RMS levels, and optional 5-band spectral masking overlap between two tracks (compare_tracks). "
               "freeze_track and bounce_track render once the plan is applied, after everything else in it. "
               "Torqwave Synth can also be made to sound like a recording: decrypt_clip finds a patch for one note in an audio clip and says how close it "
               "came as a lock figure; it matches one dry note or one held chord (effects off, no riffs), and a lock on a recording of something that is "
               "not a synth is loose, so say so rather than promising a copy. table_from_clip makes an oscillator's wavetable from a clip. Both change the "
               "synth once the plan is applied, outside its undo step, and need the track to play Torqwave Synth already. Torqwave Sampler plays recordings: "
               "sampler_from_clip makes a clip a sampler on a new track, across the keys or cut into slices with the notes that play them; set_sampler "
               "changes a zone or how a sampler is sliced; get_session says what each sampler holds. What these tools can't do: recording, and changing the "
               "audio inside a clip directly (set_clip_effects puts a pitch shift and effects on a clip without changing its audio). Say so when a request "
               "needs them, rather than doing something else.";
    }

    std::optional<torq::var> SessionTools::run (const torq::String& tool, const torq::var& args)
    {
        torq::var result;

        if      (tool == "get_session")    result = getSession();
        else if (tool == "list_clips")     result = listClips (args);
        else if (tool == "add_track")      result = addTrack (args);
        else if (tool == "set_track")      result = setTrack (args);
        else if (tool == "remove_track")   result = removeTrack (args);
        else if (tool == "move_track")     result = moveTrack (args);
        else if (tool == "set_folder")     result = setFolder (args);
        else if (tool == "set_output")     result = setOutput (args);
        else if (tool == "set_send")       result = setSend (args);
        else if (tool == "move_clip")      result = moveClip (args);
        else if (tool == "trim_clip")      result = trimClip (args);
        else if (tool == "split_clip")     result = splitClip (args);
        else if (tool == "set_clip")       result = setClip (args);
        else if (tool == "comp_takes")     result = compTakes (args);
        else if (tool == "set_clip_effects") result = setClipEffects (args);
        else if (tool == "add_section")    result = addSection (args);
        else if (tool == "move_section")   result = moveSection (args);
        else if (tool == "delete_section") result = deleteSection (args);
        else if (tool == "change_section_bars") result = changeSectionBars (args);
        else if (tool == "set_arrangement") result = setArrangement (args);
        else if (tool == "remove_clip")    result = removeClip (args);
        else if (tool == "add_marker")     result = addMarker (args);
        else if (tool == "set_tempo")      result = setTempo (args);
        else if (tool == "fit_tempo_to_hits") result = fitTempoToHits (args);
        else if (tool == "set_automation") result = setAutomation (args);
        else if (tool == "add_track_effect") result = addTrackEffect (args);
        else if (tool == "remove_track_effect") result = removeTrackEffect (args);
        else if (tool == "move_track_effect") result = moveTrackEffect (args);
        else if (tool == "set_track_effect") result = setTrackEffect (args);
        else if (tool == "list_effect_parameters") result = listEffectParameters (args);
        else if (tool == "freeze_track")   result = freezeTrack (args);
        else if (tool == "decrypt_clip")   result = decryptClip (args);
        else if (tool == "table_from_clip") result = tableFromClip (args);
        else if (tool == "sampler_from_clip") result = samplerFromClip (args);
        else if (tool == "set_sampler") result = setSampler (args);
        else if (tool == "bounce_track")   result = bounceTrack (args);
        else if (tool == "add_note_clip")  result = addNoteClip (args);
        else if (tool == "set_instrument") result = setInstrument (args);
        else if (tool == "list_instrument_presets") result = listInstrumentPresets (args);
        else if (tool == "find_sequence_presets") result = findSequencePresets (args);
        else if (tool == "add_sequence_preset") result = addSequencePreset (args);
        else if (tool == "add_kit")        result = addKit (args);
        else if (tool == "list_drum_maps") result = listDrumMaps (args);
        else if (tool == "set_drum_map")   result = setDrumMap (args);
        else if (tool == "remap_clip_notes") result = remapClipNotes (args);
        else if (tool == "store_scene")    result = storeScene (args);
        else if (tool == "recall_scene")   result = recallScene (args);
        else if (tool == "list_patterns")  result = listPatterns (args);
        else if (tool == "create_pattern") result = createPattern (args);
        else if (tool == "set_pattern_grid") result = setPatternGrid (args);
        else if (tool == "set_pattern_steps") result = setPatternSteps (args);
        else if (tool == "set_pattern_notes") result = setPatternNotes (args);
        else if (tool == "place_pattern")  result = placePattern (args);
        else if (tool == "clone_pattern")  result = clonePattern (args);
        else if (tool == "split_pattern_by_channel") result = splitPatternByChannel (args);
        else if (tool == "set_spatial_mode") result = setSpatialMode (args);
        else if (tool == "set_track_spatial") result = setTrackSpatial (args);
        else if (tool == "set_ducking")    result = setDucking (args);
        else if (tool == "set_sidechain")  result = setSidechain (args);
        else if (tool == "measure_session_range") result = measureSessionRange (args);
        else return std::nullopt;

        return result;
    }

    //==============================================================================
    torq::String SessionTools::seconds (torq::int64 frame) const
    {
        return torq::String ((double) frame / state.sampleRate, 3);
    }

    std::optional<torq::int64> SessionTools::frameOf (const torq::var& v) const
    {
        if (! (v.isDouble() || v.isInt() || v.isInt64()))
            return std::nullopt;

        const auto s = (double) v;

        if (! std::isfinite (s) || s < 0.0 || s > 24.0 * 3600.0)
            return std::nullopt;

        return (torq::int64) std::llround (s * state.sampleRate);
    }

    torq::String SessionTools::kindOf (const SessionTrack& t) const
    {
        return t.isFolder ? "folder" : t.isVca ? "vca" : t.isMaster ? "master" : t.isBus ? "bus" : t.isPattern ? "pattern" : t.isInstrument ? "instrument" : "audio";
    }

    torq::String SessionTools::nameOf (torq::uint32 trackId) const
    {
        const auto* t = state.findTrack (trackId);
        return t != nullptr ? t->name : torq::String();
    }

    std::optional<int> SessionTools::trackOf (const torq::var& which, torq::String& error) const
    {
        const auto count = (int) state.tracks.size();

        if (which.isInt() || which.isInt64() || which.isDouble())
        {
            const auto n = (int) which;

            if (n >= 1 && n <= count && torq::exactlyEqual ((double) n, (double) which))
                return n - 1;

            error = "no track number " + which.toString() + "; get_session lists " + torq::String (count);
            return std::nullopt;
        }

        const auto name = which.toString().trim();

        if (name.containsOnly ("0123456789") && name.isNotEmpty())
            return trackOf (name.getIntValue(), error);

        for (int i = 0; i < count; ++i)
            if (state.tracks[(size_t) i].name.trim().equalsIgnoreCase (name))
                return i;

        error = name.isEmpty() ? torq::String ("no track given") : "no track named " + name.quoted() + "; get_session lists them";
        return std::nullopt;
    }

    torq::var SessionTools::done (const torq::String& step)
    {
        steps.add (step);
        edited = true;
        return object ({ { "ok", true }, { "step", step } });
    }

    //==============================================================================
    torq::var SessionTools::getSession()
    {
        torq::Array<torq::var> tracks;

        for (size_t i = 0; i < state.tracks.size(); ++i)
        {
            const auto& t = state.tracks[i];
            auto entry = object ({ { "number", (int) i + 1 }, { "name", t.name }, { "kind", kindOf (t) } });
            auto* o = entry.getDynamicObject();

            if (t.folderId != 0)
                o->setProperty ("folder", nameOf (t.folderId));

            if (t.vcaId != 0)
                o->setProperty ("vca", nameOf (t.vcaId));

            o->setProperty ("volume", round1 (t.gainDb));

            if (! t.isControl() && ! t.isPattern)
                o->setProperty ("pan", round3 (t.pan));

            o->setProperty ("mute", t.mute);
            o->setProperty ("solo", t.solo);

            if (! t.isControl() && ! t.isPattern)
                o->setProperty ("output", t.outputBusId != 0 ? nameOf (t.outputBusId) : torq::String ("mix"));

            if (t.automationMode != AutomationMode::read)
                o->setProperty ("automation_mode", automationModeName (t.automationMode).toLowerCase());

            if (! t.sends.empty())
            {
                torq::Array<torq::var> sends;

                for (auto& s : t.sends)
                    sends.add (object ({ { "bus", nameOf (s.busId) }, { "level", round1 (s.gainDb) }, { "pre_fader", s.preFader } }));

                o->setProperty ("sends", sends);
            }

            const auto clipCount = (int) (t.clips.size() + t.noteClips.size());

            if (t.takesClips() || clipCount > 0)
            {
                o->setProperty ("clips", clipCount);

                if (clipCount > 0)
                {
                    auto first = std::numeric_limits<torq::int64>::max(), last = (torq::int64) 0;

                    for (auto& c : t.clips)     { first = torq::jmin (first, c.position); last = torq::jmax (last, c.getEnd()); }
                    for (auto& c : t.noteClips) { first = torq::jmin (first, c.position); last = torq::jmax (last, c.getEnd()); }

                    o->setProperty ("from", seconds (first).getDoubleValue());
                    o->setProperty ("to", seconds (last).getDoubleValue());
                }
            }

            if (t.isInstrument)
            {
                const auto pending = std::find_if (loads.rbegin(), loads.rend(), [&t] (const InstrumentLoad& l) { return l.trackId == t.id; });
                const auto current = instruments.find (t.id);
                const auto* voice = voiceOf (t.id);
                o->setProperty ("instrument", voice != nullptr ? torq::var ((voice->instrument.isNotEmpty() ? voice->instrument : torq::String ("its sequence's effects")) + " (when the plan is applied)")
                                              : pending != loads.rend() ? torq::var (pending->plugin.name + (pending->preset.isNotEmpty() ? ", preset " + pending->preset.quoted() : torq::String())
                                                                                  + " (when the plan is applied)")
                                              : current != instruments.end() ? torq::var (current->second.name) : torq::var ("none"));
            }

            // What a Torqwave Sampler on the track holds, as the session started.
            if (t.isInstrument)
                if (const auto c = chains.find (t.id); c != chains.end())
                    for (auto& effect : c->second)
                        if (effect.instrument && effect.about.isNotEmpty())
                            o->setProperty ("sampler", effect.about);

            if (t.isFrozen())
                o->setProperty ("frozen", true);

            if (t.ducking.isOn())
                o->setProperty ("ducking", object ({ { "key", nameOf (t.ducking.keyTrackId) },
                                                     { "amount_db", round1 (t.ducking.amountDb) },
                                                     { "threshold_db", round1 (t.ducking.thresholdDb) },
                                                     { "attack_ms", round1 (t.ducking.attackMs) },
                                                     { "release_ms", round1 (t.ducking.releaseMs) } }));

            const auto slotView = viewOf (t.id);

            if (! t.sidechains.empty())
            {
                torq::Array<torq::var> sidechains;

                for (auto& sc : t.sidechains)
                {
                    torq::String fxName = "slot " + torq::String (sc.slotId);

                    for (auto& slot : slotView)
                        if (slot.slotId == sc.slotId)
                            fxName = slot.plugin.name;

                    sidechains.add (object ({ { "effect", fxName }, { "slot_id", (torq::int64) sc.slotId }, { "key", nameOf (sc.keyTrackId) } }));
                }

                o->setProperty ("sidechains", sidechains);
            }

            if (state.spatial && ! t.isControl() && ! t.isMaster && ! t.isPattern)
            {
                const auto& sp = t.surroundPan;
                o->setProperty ("spatial", object ({ { "role", spatialRoleName (t.spatialRole).toLowerCase() },
                                                     { "x", round3 (sp.x) }, { "y", round3 (sp.y) }, { "z", round3 (sp.z) },
                                                     { "width", round3 (sp.width) }, { "size", round3 (sp.size) },
                                                     { "lfe_db", sp.lfeDb <= -60.0f ? torq::var ("off") : torq::var (round1 (sp.lfeDb)) },
                                                     { "binaural", binauralModeName (t.binauralMode).toLowerCase() },
                                                     { "stereo_object", t.spatialObjectStereo },
                                                     { "cartesian", sp.cartesian } }));
            }

            {
                // As the plan leaves it: numbered from 1, as the effect tools name them.
                torq::StringArray chain;

                for (auto& slot : slotView)
                    if (! slot.instrument)
                    {
                        const auto isPlannedNew = slot.slotId == 0 || isProvisionalSlot (slot.slotId);
                        torq::String desc = torq::String (chain.size() + 1) + ". " + slot.plugin.name + (slot.bypassed ? " (off)" : "");

                        if (isPlannedNew)
                        {
                            torq::StringArray plannedBits;

                            if (! slot.settings.empty())
                            {
                                const auto* info = slot.effectInfo();

                                for (auto& setting : slot.settings)
                                {
                                    torq::String pName = setting.parameterId;

                                    if (info != nullptr)
                                        for (auto& p : info->parameters)
                                            if (p.id == setting.parameterId)
                                                pName = p.name;

                                    plannedBits.add (pName + "=" + (setting.value ? torq::String (round3 (*setting.value)) : setting.text.quoted()));
                                }
                            }

                            if (! plannedBits.isEmpty())
                                desc << " [" << plannedBits.joinIntoString (", ") << "]";

                            desc << " (when the plan is applied)";
                        }

                        chain.add (desc);
                    }

                if (! chain.isEmpty())
                    o->setProperty ("effects", chain.joinIntoString (", "));
            }

            torq::StringArray automated;

            for (const auto& [name, e] : { std::pair<const char*, const Envelope*> { "volume", &t.volumeEnvelope }, { "pan", &t.panEnvelope } })
                if (! e->isEmpty())
                    automated.add (torq::String (name) + " (" + torq::String ((int) e->points.size()) + " points, "
                                   + seconds (e->points.front().frame) + " to " + seconds (e->points.back().frame) + " s)");

            for (auto& e : t.effectEnvelopes)
            {
                torq::String what = "a parameter of a plug-in no longer on the track";

                for (auto& slot : slotView)
                    if (slot.slotId == e.slotId)
                    {
                        what = slot.plugin.name + "'s " + e.parameterId.quoted();

                        if (const auto* info = slot.effectInfo())
                            for (auto& p : info->parameters)
                                if (p.id == e.parameterId)
                                    what = slot.plugin.name + "'s " + p.name.quoted();
                    }

                automated.add (what + " (" + torq::String ((int) e.envelope.points.size()) + " points)");
            }

            if (t.hasSurroundAutomation())
            {
                static constexpr std::array<const char*, 6> surroundNames { "surround_x", "surround_y", "surround_width", "lfe", "surround_z", "surround_size" };

                for (size_t si = 0; si < surroundNames.size(); ++si)
                    if (! t.surroundEnvelopes[si].isEmpty())
                        automated.add (torq::String (surroundNames[si]) + " (" + torq::String ((int) t.surroundEnvelopes[si].points.size()) + " points)");
            }

            if (! automated.isEmpty())
                o->setProperty ("automation", automated.joinIntoString ("; "));

            tracks.add (entry);
        }

        torq::Array<torq::var> markers;

        for (auto& m : state.markers)
        {
            auto entry = object ({ { "name", m.name }, { "start", seconds (m.start).getDoubleValue() } });

            if (m.isRegion())
                entry.getDynamicObject()->setProperty ("end", seconds (m.getEnd()).getDoubleValue());

            markers.add (entry);
        }

        torq::Array<torq::var> sections, changes;
        const auto map = state.tempoMap();

        for (auto& sec : state.sections)
            sections.add (object ({ { "name", sec.name }, { "start", seconds (sec.start).getDoubleValue() }, { "end", seconds (sec.getEnd()).getDoubleValue() },
                                    { "bars", Metronome::lengthText (map, sec.start, sec.length) } }));

        for (auto& c : state.tempoChanges)
            changes.add (object ({ { "bar", (int) c.bar + 1 }, { "time", seconds (map.barFrame (c.bar)).getDoubleValue() }, { "tempo", c.tempo },
                                   { "beats_per_bar", c.beatsPerBar } }));

        torq::StringArray chain;

        for (auto id : state.arrangement)
            if (const auto* sec = state.findSection (id))
                chain.add (sec->name);

        auto result = object ({ { "name", sessionName }, { "sample_rate", state.sampleRate }, { "length", seconds (state.getLength()).getDoubleValue() },
                                { "tempo", state.tempo }, { "beats_per_bar", state.beatsPerBar }, { "tracks", tracks }, { "markers", markers } });

        if (! changes.isEmpty())
            result.getDynamicObject()->setProperty ("tempo_changes", changes);

        if (state.timecode.isSet())
            result.getDynamicObject()->setProperty ("timecode", TimeFormat::names()[(int) state.timecode.rate].fromFirstOccurrenceOf ("SMPTE ", false, false)
                                                                    + " from " + TimeFormat::countedText (state.timecode.start, state.timecode.rate));

        if (! sections.isEmpty())
            result.getDynamicObject()->setProperty ("sections", sections);

        if (! chain.isEmpty())
            result.getDynamicObject()->setProperty ("arrangement", chain.joinIntoString (", ") + (state.playArrangement ? " (playback follows it)" : ""));

        torq::StringArray scenes;

        for (auto& scene : state.scenes)
            scenes.add (scene.name);

        if (! scenes.isEmpty())
            result.getDynamicObject()->setProperty ("mixer_scenes", scenes.joinIntoString (", "));

        if (state.spatial)
        {
            result.getDynamicObject()->setProperty ("spatial", true);
            result.getDynamicObject()->setProperty ("spatial_monitor", spatialMonitorModeName (state.spatialMonitor));
        }

        if (! state.patterns.empty())
        {
            torq::Array<torq::var> patterns;

            for (size_t pi = 0; pi < state.patterns.size(); ++pi)
            {
                const auto& p = state.patterns[pi];
                int placedClips = 0;

                for (auto& track : state.tracks)
                    for (auto& c : track.noteClips)
                        if (c.patternId == p.id)
                            ++placedClips;

                patterns.add (object ({ { "id", (int) p.id }, { "number", (int) pi + 1 }, { "name", p.name },
                                        { "bars", p.bars }, { "steps_per_bar", p.stepsPerBar }, { "swing", round3 (p.swing) },
                                        { "active_channels", p.activeChannelCount() }, { "placed_clips", placedClips } }));
            }

            result.getDynamicObject()->setProperty ("patterns", patterns);
        }

        return result;
    }

    torq::var SessionTools::listClips (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];
        torq::Array<torq::var> clips;

        for (auto& c : t.clips)
            clips.add (object ({ { "id", (int) c.id }, { "name", c.name }, { "start", seconds (c.position).getDoubleValue() },
                                 { "end", seconds (c.getEnd()).getDoubleValue() }, { "gain", round1 (c.gainDb) },
                                 { "fade_in", seconds (c.fadeIn).getDoubleValue() }, { "fade_out", seconds (c.fadeOut).getDoubleValue() },
                                 { "muted", c.muted }, { "locked", c.locked }, { "takes", (int) c.takes.size() },
                                 { "effects", c.effects.isOn() ? torq::var (ClipEffects::describe (c.effects)) : torq::var() },
                                 { "playing", c.takes.size() < 2 ? torq::var() : c.comp.empty() ? torq::var ("take " + torq::String (c.activeTake + 1)) : torq::var ("a comp") } }));

        for (auto& c : t.noteClips)
            clips.add (object ({ { "id", (int) c.id }, { "name", c.name }, { "notes", (int) c.notes.size() },
                                 { "start", seconds (c.position).getDoubleValue() }, { "end", seconds (c.getEnd()).getDoubleValue() },
                                 { "loop_length", c.loopLength > 0 ? torq::var (seconds (c.loopLength).getDoubleValue()) : torq::var() },
                                 { "muted", c.muted } }));

        return object ({ { "track", t.name }, { "clips", clips } });
    }

    //==============================================================================
    torq::var SessionTools::addTrack (const torq::var& a)
    {
        const auto kind = a["kind"].toString();
        int after = (int) state.tracks.size() - 1;

        if (! a["after"].isVoid() && a["after"].toString().isNotEmpty())
        {
            torq::String error;
            const auto index = trackOf (a["after"], error);

            if (! index)
                return refused (error);

            after = *index;
        }

        SessionTrack* added = nullptr;

        if      (kind == "audio")       added = &state.addTrack();
        else if (kind == "instrument")  added = &state.addInstrumentTrack();
        else if (kind == "bus")         added = &state.addBus();
        else if (kind == "folder")      added = &state.addFolder();
        else if (kind == "pattern")     added = &state.addPatternTrack();
        else return refused ("kind must be audio, instrument, bus, folder or pattern");

        if (const auto name = a["name"].toString().trim(); name.isNotEmpty())
            added->name = name;

        const auto name = added->name;
        const auto at = after + 1;

        if (at < (int) state.tracks.size() - 1)
            SessionEdits::moveTrack (state, (int) state.tracks.size() - 1, at);

        auto result = done ("Add " + (kind == "audio" ? torq::String ("track") : kind == "instrument" ? torq::String ("instrument track")
                                      : kind == "pattern" ? torq::String ("pattern track") : kind) + " " + name.quoted()
                            + (at < (int) state.tracks.size() - 1 ? " after " + state.tracks[(size_t) after].name.quoted() : torq::String()));
        result.getDynamicObject()->setProperty ("number", at + 1);
        return result;
    }

    torq::var SessionTools::setTrack (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        auto& t = state.tracks[(size_t) *index];
        const auto before = t;
        torq::StringArray what;

        if (const auto name = a["name"].toString().trim(); a.hasProperty ("name") && name.isNotEmpty() && name != t.name)
        {
            what.add ("name " + name.quoted());
            t.name = name;
        }

        if (a.hasProperty ("volume"))
        {
            const auto v = (double) a["volume"];

            if (! std::isfinite (v) || v < -60.0 || v > 12.0)
                return refused ("volume must be -60 to +12 dB");

            t.gainDb = (float) v;
            what.add ("volume " + torq::String (v, 1) + " dB");
        }

        if (a.hasProperty ("pan"))
        {
            const auto p = (double) a["pan"];

            if (t.isControl() || t.isPattern)
                return refused (t.isFolder ? "a folder has no pan" : t.isPattern ? "a pattern track has no pan" : "a VCA fader has no pan");

            if (! std::isfinite (p) || p < -1.0 || p > 1.0)
                return refused ("pan must be -1 (left) to +1 (right)");

            t.pan = (float) p;
            what.add ("pan " + torq::String (p, 2));
        }

        if (a.hasProperty ("mute"))
        {
            t.mute = (bool) a["mute"];
            what.add (t.mute ? "muted" : "not muted");
        }

        if (a.hasProperty ("solo"))
        {
            t.solo = (bool) a["solo"];
            what.add (t.solo ? "soloed" : "not soloed");
        }

        if (what.isEmpty())
            return refused ("nothing to change: give name, volume, pan, mute or solo");

        SessionEdits::followGroup (state, before);
        return done ("Set " + before.name.quoted() + ": " + what.joinIntoString (", "));
    }

    torq::var SessionTools::removeTrack (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto name = state.tracks[(size_t) *index].name;
        const auto kind = kindOf (state.tracks[(size_t) *index]);

        if (! SessionEdits::removeTrack (state, *index))
            return refused ("it couldn't be removed");

        return done ("Remove " + (kind == "audio" || kind == "instrument" ? torq::String ("track") : kind) + " " + name.quoted());
    }

    torq::var SessionTools::moveTrack (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto to = (int) a["to"];

        if (to < 1 || to > (int) state.tracks.size())
            return refused ("to must be 1 to " + torq::String ((int) state.tracks.size()));

        const auto name = state.tracks[(size_t) *index].name;

        if (to - 1 == *index || ! SessionEdits::moveTrack (state, *index, to - 1))
            return refused ("it is there already, or can't go there");

        return done ("Move " + name.quoted() + " to number " + torq::String (to));
    }

    torq::var SessionTools::setFolder (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];
        const auto name = t.name;
        const auto trackId = t.id;
        torq::uint32 folderId = 0;
        torq::String folderName;

        if (! a["folder"].toString().trim().equalsIgnoreCase ("none"))
        {
            const auto folder = trackOf (a["folder"], error);

            if (! folder)
                return refused (error);

            if (! state.tracks[(size_t) *folder].isFolder)
                return refused (state.tracks[(size_t) *folder].name.quoted() + " isn't a folder");

            folderId = state.tracks[(size_t) *folder].id;
            folderName = state.tracks[(size_t) *folder].name;
        }

        if (! SessionEdits::setTrackFolder (state, trackId, folderId))
            return refused (t.isFolder ? "folders don't go in folders" : "it is so already");

        return done (folderId != 0 ? "Put " + name.quoted() + " in folder " + folderName.quoted() : "Take " + name.quoted() + " out of its folder");
    }

    torq::var SessionTools::setOutput (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto name = state.tracks[(size_t) *index].name;
        const auto trackId = state.tracks[(size_t) *index].id;
        torq::uint32 busId = 0;
        torq::String busName ("the mix");

        if (! a["bus"].toString().trim().equalsIgnoreCase ("mix"))
        {
            const auto bus = trackOf (a["bus"], error);

            if (! bus)
                return refused (error);

            if (! state.tracks[(size_t) *bus].takesBusInput())
                return refused (state.tracks[(size_t) *bus].name.quoted() + " isn't a bus (the master takes the mix: use \"mix\")");

            busId = state.tracks[(size_t) *bus].id;
            busName = state.tracks[(size_t) *bus].name.quoted();
        }

        if (! SessionEdits::setTrackOutput (state, trackId, busId))
            return refused ("refused: a folder has no output, a bus can't play into itself or into a bus that plays into it, or it is so already");

        return done ("Play " + name.quoted() + " into " + busName);
    }

    torq::var SessionTools::setSend (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto bus = trackOf (a["bus"], error);

        if (! bus)
            return refused (error);

        if (! state.tracks[(size_t) *bus].takesBusInput())
            return refused (state.tracks[(size_t) *bus].name.quoted() + " isn't a bus (the master takes no sends)");

        const auto name = state.tracks[(size_t) *index].name, busName = state.tracks[(size_t) *bus].name;
        const auto trackId = state.tracks[(size_t) *index].id, busId = state.tracks[(size_t) *bus].id;

        if ((bool) a["remove"])
        {
            if (! SessionEdits::removeSend (state, trackId, busId))
                return refused ("there is no such send");

            return done ("Remove the send from " + name.quoted() + " to " + busName.quoted());
        }

        SessionSend send;
        send.busId = busId;
        send.gainDb = a.hasProperty ("level") ? (float) (double) a["level"] : 0.0f;
        send.preFader = (bool) a["pre_fader"];

        if (! std::isfinite (send.gainDb) || send.gainDb < -60.0f || send.gainDb > 12.0f)
            return refused ("level must be -60 to +12 dB");

        if (! SessionEdits::setSend (state, trackId, send))
            return refused ("refused: a folder has no sends, a bus can't send into itself or into a bus that feeds it, or it is so already");

        return done ("Send " + name.quoted() + " to " + busName.quoted() + " at " + torq::String (send.gainDb, 1) + " dB" + (send.preFader ? ", before its volume" : ""));
    }

    //==============================================================================
    torq::var SessionTools::moveClip (const torq::var& a)
    {
        const auto clipId = (torq::uint32) (int) a["clip"];
        const auto where = state.findClip (clipId);

        if (! where)
            return refused ("no audio clip with id " + a["clip"].toString() + "; list_clips gives them");

        const auto& clip = state.tracks[(size_t) where->first].clips[(size_t) where->second];
        const auto name = clip.name;
        auto position = clip.position;
        auto track = where->first;

        if (a.hasProperty ("start"))
        {
            const auto f = frameOf (a["start"]);

            if (! f)
                return refused ("start must be a time in seconds, 0 or later");

            position = *f;
        }

        if (a.hasProperty ("track"))
        {
            torq::String error;
            const auto t = trackOf (a["track"], error);

            if (! t)
                return refused (error);

            if (! state.tracks[(size_t) *t].takesAudioClips())
                return refused (state.tracks[(size_t) *t].name.quoted() + " doesn't take audio clips");

            track = *t;
        }

        const auto trackName = state.tracks[(size_t) track].name;

        if (! SessionEdits::moveClip (state, clipId, track, position))
            return refused ("the clip couldn't move there (it may be locked, or there already)");

        return done ("Move clip " + name.quoted() + " to " + seconds (position) + " s on " + trackName.quoted());
    }

    torq::var SessionTools::trimClip (const torq::var& a)
    {
        const auto clipId = (torq::uint32) (int) a["clip"];
        const auto where = state.findClip (clipId);

        if (! where)
            return refused ("no audio clip with id " + a["clip"].toString());

        const auto& clip = state.tracks[(size_t) where->first].clips[(size_t) where->second];
        const auto name = clip.name;
        auto start = clip.position, end = clip.getEnd();

        if (a.hasProperty ("start"))
        {
            const auto f = frameOf (a["start"]);
            if (! f) return refused ("start must be a time in seconds");
            start = *f;
        }

        if (a.hasProperty ("end"))
        {
            const auto f = frameOf (a["end"]);
            if (! f) return refused ("end must be a time in seconds");
            end = *f;
        }

        if (end <= start)
            return refused ("end must be after start");

        if (! SessionEdits::trimClip (state, clipId, start, end))
            return refused ("the clip couldn't be trimmed so (it may be locked, or so already)");

        const auto& now = state.tracks[(size_t) where->first].clips[(size_t) where->second];
        return done ("Trim clip " + name.quoted() + " to " + seconds (now.position) + " s to " + seconds (now.getEnd()) + " s");
    }

    torq::var SessionTools::splitClip (const torq::var& a)
    {
        const auto clipId = (torq::uint32) (int) a["clip"];
        const auto where = state.findClip (clipId);
        const auto at = frameOf (a["at"]);

        if (! where)
            return refused ("no audio clip with id " + a["clip"].toString());

        if (! at)
            return refused ("at must be a time in seconds");

        const auto name = state.tracks[(size_t) where->first].clips[(size_t) where->second].name;

        if (! SessionEdits::splitClip (state, clipId, *at))
            return refused ("the time must be inside the clip, and the clip not locked");

        return done ("Split clip " + name.quoted() + " at " + seconds (*at) + " s");
    }

    torq::var SessionTools::setClipEffects (const torq::var& a)
    {
        const auto clipId = (torq::uint32) (int) a["clip"];
        const auto where = state.findClip (clipId);

        if (! where)
            return refused ("no audio clip with id " + a["clip"].toString());

        const auto& clip = state.tracks[(size_t) where->first].clips[(size_t) where->second];
        const auto name = clip.name;
        auto semitones = clip.effects.semitones;
        auto chain = clip.effects.chain;
        torq::StringArray what;

        if (a.hasProperty ("pitch"))
        {
            const auto& v = a["pitch"];
            semitones = v.isDouble() || v.isInt() || v.isInt64() ? (double) v : std::numeric_limits<double>::quiet_NaN();

            if (! std::isfinite (semitones) || std::abs (semitones) > SessionClip::Effects::maxSemitones)
                return refused ("pitch must be from -12 to +12 semitones");

            what.add (torq::exactlyEqual (semitones, 0.0) ? torq::String ("no pitch shift")
                                                          : "pitch " + torq::String (semitones > 0.0 ? "+" : "") + torq::String (round3 (semitones)) + " semitones");
        }

        if ((bool) a["clear"])
        {
            chain = {};
            what.add ("no effects");
        }

        if (a.hasProperty ("add"))
        {
            if (findEffect == nullptr)
                return refused ("no plug-ins are known here");

            torq::String error;
            const auto plugin = findEffect (a["add"].toString().trim(), error);

            if (! plugin)
                return refused (error);

            if (plugin->isInstrument)
                return refused (plugin->name + " is an instrument, not an effect");

            chain = ClipEffects::withSlot (chain, *plugin);
            what.add ("add " + plugin->name);
        }

        if (what.isEmpty())
            return refused ("give pitch, add or clear");

        if (! SessionEdits::setClipEffects (state, clipId, semitones, chain))
            return refused ("the clip is locked or on a frozen track, or already has those effects");

        return done ("Clip effects on " + name.quoted() + ": " + what.joinIntoString (", "));
    }

    torq::var SessionTools::compTakes (const torq::var& a)
    {
        const auto clipId = (torq::uint32) (int) a["clip"];
        const auto where = state.findClip (clipId);

        if (! where)
            return refused ("no audio clip with id " + a["clip"].toString());

        const auto& clip = state.tracks[(size_t) where->first].clips[(size_t) where->second];
        const auto name = clip.name;
        const auto take = (int) a["take"] - 1;

        if (! torq::isPositiveAndBelow (take, (int) clip.takes.size()))
            return refused (clip.takes.size() < 2 ? "the clip has no takes" : "take must be from 1 to " + torq::String ((int) clip.takes.size()));

        if (! a.hasProperty ("start") && ! a.hasProperty ("end"))
        {
            if (! SessionEdits::playTakeThroughout (state, clipId, take))
                return refused ("the clip is locked, or plays that take throughout already");

            return done ("Play take " + torq::String (take + 1) + " throughout clip " + name.quoted());
        }

        auto start = clip.position, end = clip.getEnd();

        if (a.hasProperty ("start"))
        {
            const auto f = frameOf (a["start"]);
            if (! f) return refused ("start must be a time in seconds");
            start = *f;
        }

        if (a.hasProperty ("end"))
        {
            const auto f = frameOf (a["end"]);
            if (! f) return refused ("end must be a time in seconds");
            end = *f;
        }

        if (end <= start)
            return refused ("end must be after start");

        if (! SessionEdits::compTake (state, clipId, take, start, end))
            return refused ("the range must be inside the clip, and the clip not locked or playing that take there already");

        return done ("Comp take " + torq::String (take + 1) + " of clip " + name.quoted() + " from " + seconds (torq::jmax (start, clip.position))
                     + " s to " + seconds (torq::jmin (end, clip.getEnd())) + " s");
    }

    std::optional<torq::uint32> SessionTools::sectionOf (const torq::var& which, torq::String& error) const
    {
        const auto name = which.toString().trim();

        for (auto& sec : state.sections)
            if (sec.name.equalsIgnoreCase (name))
                return sec.id;

        torq::StringArray names;

        for (auto& sec : state.sections)
            names.add (sec.name);

        error = "no section named " + name.quoted() + (names.isEmpty() ? torq::String (" (there are none)") : " (there are " + names.joinIntoString (", ") + ")");
        return std::nullopt;
    }

    torq::var SessionTools::addSection (const torq::var& a)
    {
        const auto start = frameOf (a["start"]), end = frameOf (a["end"]);

        if (! start || ! end || *end <= *start)
            return refused ("start and end must be times in seconds, end after start");

        const auto name = a["name"].toString().trim();

        if (SessionEdits::addSection (state, *start, *end, name) == 0)
            return refused ("it would overlap another section");

        return done ("Add section " + name.quoted() + " from " + seconds (*start) + " s to " + seconds (*end) + " s");
    }

    torq::var SessionTools::moveSection (const torq::var& a)
    {
        torq::String error;
        const auto id = sectionOf (a["section"], error);
        const auto to = frameOf (a["to"]);

        if (! id)
            return refused (error);

        if (! to)
            return refused ("to must be a time in seconds");

        const auto name = state.findSection (*id)->name;
        const auto copy = (bool) a["copy"];

        if (! SessionEdits::moveSection (state, *id, *to, copy))
            return refused ("it can't go inside itself, or where it already is");

        return done ((copy ? "Copy section " : "Move section ") + name.quoted() + " to " + seconds (*to) + " s");
    }

    torq::var SessionTools::deleteSection (const torq::var& a)
    {
        torq::String error;
        const auto id = sectionOf (a["section"], error);

        if (! id)
            return refused (error);

        const auto name = state.findSection (*id)->name;
        SessionEdits::deleteSection (state, *id);
        return done ("Delete section " + name.quoted() + " and its time");
    }

    torq::var SessionTools::changeSectionBars (const torq::var& a)
    {
        torq::String error;
        const auto id = sectionOf (a["section"], error);
        const auto bars = (int) a["bars"];
        const auto atStart = a["at"].toString() == "start";

        if (! id)
            return refused (error);

        if (bars == 0 || std::abs (bars) > 999)
            return refused ("bars must be a number of bars to add or take away, not 0");

        const auto sec = *state.findSection (*id);
        const auto map = state.tempoMap();

        if (bars > 0)
        {
            // Inserted at its start the section moves later, at its end it stays: either way it then
            // spans its old start to its old end plus the new bars.
            const auto added = SessionEdits::insertBars (state, atStart ? sec.start : sec.getEnd(), bars);

            if (added == 0)
                return refused ("no bars could go in there");

            SessionEdits::resizeSection (state, *id, sec.start, sec.getEnd() + added);
            return done ("Add " + torq::String (bars) + " bars at the " + (atStart ? "start" : "end") + " of section " + sec.name.quoted());
        }

        // Fewer: whole bars from the start or back from the end, inside the section.
        const auto firstBar = map.barAt (sec.start), endBar = map.barAt (sec.getEnd() - 1) + 1;
        const auto from = atStart ? sec.start : map.barFrame (endBar + bars);
        const auto to = atStart ? map.barFrame (firstBar - bars) : sec.getEnd();

        if (from < sec.start || to > sec.getEnd() || to - from >= sec.length)
            return refused ("the section has fewer bars than that");

        SessionEdits::deleteTime (state, from, to);
        return done ("Take " + torq::String (-bars) + " bars from the " + (atStart ? "start" : "end") + " of section " + sec.name.quoted());
    }

    torq::var SessionTools::setArrangement (const torq::var& a)
    {
        std::vector<torq::uint32> chain;

        if (const auto* names = a["sections"].getArray())
        {
            for (auto& name : *names)
            {
                torq::String error;
                const auto id = sectionOf (name, error);

                if (! id)
                    return refused (error);

                chain.push_back (*id);
            }
        }

        const auto chainChanged = SessionEdits::setArrangement (state, chain);
        const auto playChanged = SessionEdits::setPlayArrangement (state, (bool) a["play"] && ! chain.empty());

        if (! chainChanged && ! playChanged)
            return refused ("the arrangement is so already");

        torq::StringArray names;

        for (auto id : chain)
            names.add (state.findSection (id)->name);

        return done (chain.empty() ? torq::String ("Clear the arrangement chain")
                                   : "Set the arrangement chain to " + names.joinIntoString (", ") + ((bool) a["play"] ? ", and play it" : ""));
    }

    std::optional<torq::uint32> SessionTools::sceneNamed (const torq::String& name) const
    {
        for (auto& scene : state.scenes)
            if (scene.name.trim().equalsIgnoreCase (name.trim()))
                return scene.id;

        return std::nullopt;
    }

    torq::var SessionTools::storeScene (const torq::var& a)
    {
        const auto name = a["name"].toString().trim();

        if (name.isEmpty())
            return refused ("the scene needs a name");

        if (const auto id = sceneNamed (name))
        {
            if (! SessionEdits::updateScene (state, *id))
                return refused ("the scene " + name.quoted() + " holds this mix already");

            return done ("Store the mix into the scene " + name.quoted());
        }

        SessionEdits::storeScene (state, name);
        return done ("Store the mix as the scene " + name.quoted());
    }

    torq::var SessionTools::recallScene (const torq::var& a)
    {
        const auto name = a["name"].toString().trim();
        const auto id = sceneNamed (name);

        if (! id)
        {
            torq::StringArray names;

            for (auto& scene : state.scenes)
                names.add (scene.name);

            return refused ("no mixer scene named " + name.quoted() + (names.isEmpty() ? torq::String ("; the session has none")
                                                                                        : "; there are " + names.joinIntoString (", ")));
        }

        if (! SessionEdits::recallScene (state, *id))
            return refused ("the mix is the scene " + name.quoted() + "'s already");

        return done ("Recall the mixer scene " + name.quoted());
    }

    torq::var SessionTools::setClip (const torq::var& a)
    {
        const auto clipId = (torq::uint32) (int) a["clip"];
        const auto where = state.findClip (clipId);

        if (! where)
            return refused ("no audio clip with id " + a["clip"].toString());

        const auto clip = state.tracks[(size_t) where->first].clips[(size_t) where->second];
        torq::StringArray what;

        if (a.hasProperty ("gain"))
        {
            const auto g = (double) a["gain"];

            if (! std::isfinite (g) || g < SessionClip::minGainDb || g > SessionClip::maxGainDb)
                return refused ("gain must be -60 to +24 dB");

            if (! SessionEdits::setClipGain (state, clipId, (float) g) && ! torq::exactlyEqual ((float) g, clip.gainDb))
                return refused ("the gain couldn't be set (the clip may be locked)");

            what.add ("gain " + torq::String (g, 1) + " dB");
        }

        if (a.hasProperty ("fade_in") || a.hasProperty ("fade_out"))
        {
            auto in = clip.fadeIn, out = clip.fadeOut;

            if (a.hasProperty ("fade_in"))
            {
                const auto f = frameOf (a["fade_in"]);
                if (! f) return refused ("fade_in must be seconds, 0 or more");
                in = *f;
            }

            if (a.hasProperty ("fade_out"))
            {
                const auto f = frameOf (a["fade_out"]);
                if (! f) return refused ("fade_out must be seconds, 0 or more");
                out = *f;
            }

            if (in + out > clip.length)
                return refused ("the fades together are longer than the clip (" + seconds (clip.length) + " s)");

            if (! SessionEdits::setClipFades (state, clipId, in, out) && (in != clip.fadeIn || out != clip.fadeOut))
                return refused ("the fades couldn't be set (the clip may be locked)");

            what.add ("fades " + seconds (in) + " s in, " + seconds (out) + " s out");
        }

        if (a.hasProperty ("mute"))
        {
            const auto mute = (bool) a["mute"];

            if (mute != clip.muted && ! SessionEdits::setClipMuted (state, clipId, mute))
                return refused ("the clip couldn't be muted (it may be locked)");

            what.add (mute ? "muted" : "not muted");
        }

        if (what.isEmpty())
            return refused ("nothing to change: give gain, fade_in, fade_out or mute");

        return done ("Set clip " + clip.name.quoted() + ": " + what.joinIntoString (", "));
    }

    torq::var SessionTools::removeClip (const torq::var& a)
    {
        const auto clipId = (torq::uint32) (int) a["clip"];
        const auto where = state.findClip (clipId);

        if (! where)
            return refused ("no audio clip with id " + a["clip"].toString());

        const auto name = state.tracks[(size_t) where->first].clips[(size_t) where->second].name;

        if (! SessionEdits::removeClip (state, clipId))
            return refused ("the clip couldn't be removed (it may be locked)");

        return done ("Remove clip " + name.quoted());
    }

    //==============================================================================
    torq::var SessionTools::addMarker (const torq::var& a)
    {
        const auto start = frameOf (a["start"]);

        if (! start)
            return refused ("start must be a time in seconds, 0 or later");

        Marker m;
        m.start = *start;
        m.name = a["name"].toString().trim();

        if (a.hasProperty ("end"))
        {
            const auto end = frameOf (a["end"]);

            if (! end || *end <= *start)
                return refused ("end must be a time after start");

            m.length = *end - *start;
        }

        if (m.name.isEmpty())
            m.name = m.isRegion() ? "Region " + torq::String ((int) state.markers.size() + 1) : "Marker " + torq::String ((int) state.markers.size() + 1);

        state.markers.push_back (m);
        MarkerEdits::sort (state.markers);
        return done ("Add " + torq::String (m.isRegion() ? "region " : "marker ") + m.name.quoted() + " at " + seconds (m.start) + " s"
                     + (m.isRegion() ? " to " + seconds (m.getEnd()) + " s" : torq::String()));
    }

    torq::var SessionTools::setTempo (const torq::var& a)
    {
        const auto bpm = (double) a["bpm"];
        const auto beats = a.hasProperty ("beats_per_bar") ? (int) a["beats_per_bar"] : state.beatsPerBar;

        if (! std::isfinite (bpm) || bpm < 20.0 || bpm > 400.0 || beats < 1 || beats > 16)
            return refused ("bpm must be 20 to 400 and beats_per_bar 1 to 16");

        if (! SessionEdits::setTempo (state, bpm, beats))
            return refused ("the tempo is so already");

        return done ("Set the tempo to " + torq::String (bpm, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " bpm, "
                     + torq::String (beats) + " beats a bar");
    }

    torq::var SessionTools::fitTempoToHits (const torq::var& a)
    {
        std::vector<torq::int64> hits;
        torq::StringArray names;

        if (const auto* wanted = a["markers"].getArray())
        {
            for (auto& name : *wanted)
            {
                const auto m = std::find_if (state.markers.begin(), state.markers.end(),
                                             [n = name.toString().trim()] (const Marker& x) { return ! x.isRegion() && x.name.trim().equalsIgnoreCase (n); });

                if (m == state.markers.end())
                    return refused ("no point marker named " + name.toString().quoted() + "; get_session lists the markers");

                hits.push_back (m->start);
                names.add (m->name);
            }
        }
        else
        {
            for (auto& m : state.markers)
                if (! m.isRegion())
                {
                    hits.push_back (m.start);
                    names.add (m.name);
                }
        }

        if (hits.empty())
            return refused ("the session has no point markers to fit the tempo to");

        std::vector<size_t> order (hits.size());
        std::iota (order.begin(), order.end(), (size_t) 0);
        std::sort (order.begin(), order.end(), [&hits] (size_t x, size_t y) { return hits[x] < hits[y]; });
        std::vector<torq::int64> sorted;

        for (auto i : order)
            sorted.push_back (hits[i]);

        const auto landOnText = a["land_on"].toString();
        const auto landOn = landOnText == "bars" ? Picture::LandOn::bars : landOnText == "bar_lines" ? Picture::LandOn::barLines : Picture::LandOn::beats;
        const auto low = a.hasProperty ("min_bpm") ? (double) a["min_bpm"] : torq::jmax (20.0, std::floor (state.tempo * 0.8));
        const auto high = a.hasProperty ("max_bpm") ? (double) a["max_bpm"] : torq::jmin (400.0, std::ceil (state.tempo * 1.25));
        const auto frame = (torq::int64) std::llround (state.sampleRate / (state.timecode.isSet() ? TimeFormat::framesPerSecond (state.timecode.rate) : 25.0));
        const auto fit = Picture::fitTempo (sorted, state.sampleRate, state.beatsPerBar, landOn, low, high, frame);

        if (! std::isfinite (low) || ! std::isfinite (high) || ! fit.isValid())
            return refused ("min_bpm and max_bpm must be 20 to 400, the lower first");

        if (! SessionEdits::applyTempoFit (state, fit))
            return refused ("the tempo is so already");

        torq::Array<torq::var> landed;

        for (size_t i = 0; i < order.size(); ++i)
            landed.add (object ({ { "marker", names[(int) order[i]] }, { "off_ms", round1 (1000.0 * (double) fit.misses[i] / state.sampleRate) } }));

        auto result = done ("Fit the tempo to " + torq::String ((int) hits.size()) + (hits.size() == 1 ? " hit" : " hits") + ": "
                            + torq::String (fit.tempo, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " bpm"
                            + (fit.changes.empty() ? torq::String() : " from the start, with " + torq::String ((int) fit.changes.size()) + " tempo changes"));
        result.getDynamicObject()->setProperty ("tempo", round3 (fit.tempo));
        result.getDynamicObject()->setProperty ("within_a_frame", fit.within);
        result.getDynamicObject()->setProperty ("hits", landed);
        return result;
    }

    torq::var SessionTools::setAutomation (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];
        const auto which = a["parameter"].toString().trim();
        const auto onEffect = ! a["effect"].isVoid() && a["effect"].toString().isNotEmpty();
        AutomationTarget target;
        torq::String what;

        if (onEffect)
        {
            if (const auto refusal = chainRefusal (t); refusal.isNotEmpty())
                return refused (refusal);

            const auto slot = effectOf (t.id, a["effect"], error);

            if (! slot)
                return refused (error);

            const auto s = viewOf (t.id)[*slot];

            if (const auto* info = s.effectInfo())
            {
                const auto* parameter = parameterOf (*info, which, error);

                if (parameter == nullptr)
                    return refused (error);

                target = AutomationTarget::effect (s.slotId, parameter->id);
                what = s.plugin.name + "'s " + parameter->name.quoted();
            }
            else
            {
                if (which.isEmpty())
                    return refused ("give the effect parameter's name or id");

                target = AutomationTarget::effect (s.slotId, which);
                what = s.plugin.name + "'s " + which.quoted();
            }
        }
        else
        {
            const auto key = which.toLowerCase();

            if (key == "volume")
            {
                if (t.isFolder || t.isPattern)
                    return refused (t.isFolder ? "a folder has no volume envelope to automate" : "a pattern track has no volume to automate");

                target = AutomationParameter::volume;
                what = "volume";
            }
            else if (key == "pan")
            {
                if (t.isControl() || t.isPattern)
                    return refused (t.isFolder ? "a folder has no pan to automate" : t.isPattern ? "a pattern track has no pan to automate" : "a VCA fader has no pan to automate");

                target = AutomationParameter::pan;
                what = "pan";
            }
            else if (key == "surround_x" || key == "surround_y" || key == "surround_z"
                     || key == "surround_width" || key == "surround_size" || key == "lfe")
            {
                if (t.isControl() || t.isPattern)
                    return refused ("a folder, VCA fader or pattern track has no " + key + " to automate");

                if      (key == "surround_x")     target = AutomationParameter::surroundX;
                else if (key == "surround_y")     target = AutomationParameter::surroundY;
                else if (key == "surround_z")     target = AutomationParameter::surroundZ;
                else if (key == "surround_width") target = AutomationParameter::surroundWidth;
                else if (key == "surround_size")  target = AutomationParameter::surroundSize;
                else                              target = AutomationParameter::lfe;

                what = key;
            }
            else
            {
                return refused ("parameter must be volume, pan, surround_x, surround_y, surround_z, surround_width, surround_size, lfe, or give effect with one of its parameters");
            }
        }

        const auto range = automationRange (target.parameter);
        const auto* points = a["points"].getArray();

        if (points == nullptr)
            return refused ("points must be a list of {time, value}");

        Envelope e;

        for (auto& point : *points)
        {
            const auto frame = frameOf (point["time"]);
            const auto& value = point["value"];

            if (! frame || ! (value.isDouble() || value.isInt() || value.isInt64()))
                return refused ("each point needs a time (seconds) and a value");

            const auto v = (double) value;

            if (! std::isfinite (v) || v < range.getStart() || v > range.getEnd())
                return refused (what + " points must be from " + torq::String (range.getStart(), 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".")
                                + " to " + torq::String (range.getEnd(), 2).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."));

            e.points.push_back ({ *frame, (float) v });
        }

        std::stable_sort (e.points.begin(), e.points.end(), [] (auto& x, auto& y) { return x.frame < y.frame; });

        if (t.envelope (target) == e)
            return refused ("the " + what + " automation is so already");

        if (! SessionEdits::setEnvelope (state, t.id, target, std::move (e)))
            return refused ("the " + what + " automation couldn't be set");

        const auto count = (int) points->size();
        return done (count == 0 ? "Remove the " + what + " automation on " + t.name.quoted()
                                : "Automate the " + what + " on " + t.name.quoted() + " with " + torq::String (count) + " point" + (count == 1 ? "" : "s"));
    }

    torq::var SessionTools::addTrackEffect (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];

        if (const auto refusal = chainRefusal (t); refusal.isNotEmpty())
            return refused (refusal);

        if (findEffect == nullptr)
            return refused ("no plug-ins are known here");

        const auto plugin = findEffect (a["plugin"].toString().trim(), error);

        if (! plugin)
            return refused (error);

        if (plugin->isInstrument)
            return refused (plugin->name + " is an instrument: an instrument track's instrument is chosen with set_instrument");

        auto& chain = chainOf (t.id);
        const auto first = (int) (! chain.empty() && chain.front().instrument);
        const auto count = (int) chain.size() - first;
        auto at = (int) chain.size();

        if (! a["position"].isVoid())
        {
            const auto position = (int) a["position"];

            if (! torq::isPositiveAndNotGreaterThan (position, count + 1))
                return refused ("position must be 1 to " + torq::String (count + 1));

            at = first + position - 1;
        }

        PlannedSlot slot;
        slot.slotId = nextProvisionalSlotId++;
        slot.plugin = *plugin;
        slot.provisionalEffect = inspectBuiltInEffect (*plugin, slot.slotId, state.sampleRate);
        const auto slotId = slot.slotId;
        const auto hasParams = slot.provisionalEffect.has_value();
        chain.insert (chain.begin() + at, std::move (slot));
        auto result = done ("Add " + plugin->name + " to the effects on " + t.name.quoted()
                            + (at == (int) chain.size() - 1 ? torq::String() : ", as effect " + torq::String (at - first + 1)) + " (when the plan is applied)");
        result.getDynamicObject()->setProperty ("slot_id", (torq::int64) slotId);
        result.getDynamicObject()->setProperty ("effect", at - first + 1);
        result.getDynamicObject()->setProperty ("parameters_known", hasParams);
        return result;
    }

    torq::var SessionTools::removeTrackEffect (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];

        if (const auto refusal = chainRefusal (t); refusal.isNotEmpty())
            return refused (refusal);

        const auto slot = effectOf (t.id, a["effect"], error);

        if (! slot)
            return refused (error);

        auto& chain = chainOf (t.id);

        if (chain[*slot].instrument)
            return refused ("an instrument track's instrument stays; only its effects can be taken off");

        const auto removed = chain[*slot];
        chain.erase (chain.begin() + (std::ptrdiff_t) *slot);

        // Its automation and sidechain go with it, rather than staying behind unused.
        if (removed.slotId != 0)
        {
            std::vector<torq::String> automated;

            for (auto& e : t.effectEnvelopes)
                if (e.slotId == removed.slotId)
                    automated.push_back (e.parameterId);

            for (auto& id : automated)
                SessionEdits::setEnvelope (state, t.id, AutomationTarget::effect (removed.slotId, id), {});

            SessionEdits::setSidechain (state, t.id, removed.slotId, 0);
        }

        const auto wasAddedInPlan = removed.slotId == 0 || isProvisionalSlot (removed.slotId);
        return done ("Take " + removed.plugin.name + " off " + t.name.quoted() + (wasAddedInPlan ? torq::String() : " (when the plan is applied)"));
    }

    torq::var SessionTools::moveTrackEffect (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];

        if (const auto refusal = chainRefusal (t); refusal.isNotEmpty())
            return refused (refusal);

        const auto slot = effectOf (t.id, a["effect"], error);

        if (! slot)
            return refused (error);

        auto& chain = chainOf (t.id);

        if (chain[*slot].instrument)
            return refused ("an instrument track's instrument stays first in its chain");

        const auto first = (int) chain.front().instrument;
        const auto count = (int) chain.size() - first;
        const auto to = a["to"].isVoid() ? 0 : (int) a["to"];

        if (! torq::isPositiveAndNotGreaterThan (to, count))
            return refused ("to must be 1 to " + torq::String (count));

        const auto at = (size_t) (first + to - 1);

        if (at == *slot)
            return refused (chain[*slot].plugin.name + " is effect " + torq::String (to) + " already");

        auto moving = chain[*slot];
        chain.erase (chain.begin() + (std::ptrdiff_t) *slot);
        chain.insert (chain.begin() + (std::ptrdiff_t) at, moving);
        return done ("Move " + moving.plugin.name + " to effect " + torq::String (to) + " on " + t.name.quoted() + " (when the plan is applied)");
    }

    torq::var SessionTools::listEffectParameters (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];

        if (t.isControl())
            return refused (chainRefusal (t));

        const auto slot = effectOf (t.id, a["effect"], error);

        if (! slot)
            return refused (error);

        const auto s = viewOf (t.id)[*slot];
        const auto* info = s.effectInfo();

        if (info == nullptr)
            return refused (s.plugin.name + " is an external plug-in added in this plan: its parameters can be listed once it is loaded, or set directly by parameter id/name with set_track_effect");

        const auto find = a["find"].toString().trim();
        constexpr int most = 150;
        torq::Array<torq::var> list;
        int matching = 0;

        for (auto& p : info->parameters)
        {
            if (find.isNotEmpty() && ! p.name.containsIgnoreCase (find) && ! p.id.containsIgnoreCase (find))
                continue;

            if (++matching > most)
                continue;

            auto* o = new torq::DynamicObject();
            o->setProperty ("id", p.id);
            o->setProperty ("name", p.name);
            o->setProperty ("value", round3 (p.value));
            o->setProperty ("reads", p.text);
            o->setProperty ("range", p.lowest + " to " + p.highest);

            if (! p.choices.isEmpty())
                o->setProperty ("choices", p.choices.joinIntoString (" | "));

            // What the plan sets it to, if anything.
            for (auto& setting : s.settings)
                if (setting.parameterId == p.id)
                    o->setProperty ("planned", setting.value ? torq::var (round3 (*setting.value)) : torq::var (setting.text));

            list.add (torq::var (o));
        }

        auto result = object ({ { "plugin", s.plugin.name }, { "slot_id", (torq::int64) s.slotId }, { "bypassed", s.bypassed }, { "parameters", list } });

        if (matching > most)
            result.getDynamicObject()->setProperty ("note", "the first " + torq::String (most) + " of " + torq::String (matching) + "; narrow with find");

        return result;
    }

    torq::var SessionTools::setTrackEffect (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];

        if (const auto refusal = chainRefusal (t); refusal.isNotEmpty())
            return refused (refusal);

        const auto slot = effectOf (t.id, a["effect"], error);

        if (! slot)
            return refused (error);

        // Checked whole before anything changes, so a refused call leaves the plan as it was.
        auto changed = viewOf (t.id)[*slot];
        torq::StringArray what;

        if (! a["bypass"].isVoid())
        {
            if (changed.instrument)
                return refused ("an instrument can't be switched off; mute the track instead");

            const auto bypass = (bool) a["bypass"];

            if (bypass != changed.bypassed)
                what.add (bypass ? "off" : "on");

            changed.bypassed = bypass;
        }

        if (const auto* list = a["parameters"].getArray(); list != nullptr && ! list->isEmpty())
        {
            const auto* info = changed.effectInfo();

            for (auto& item : *list)
            {
                const auto paramQuery = item["parameter"].toString().trim();
                const Parameter* p = nullptr;
                Setting setting;
                torq::String displayName;

                if (info != nullptr)
                {
                    p = parameterOf (*info, paramQuery, error);

                    if (p == nullptr)
                        return refused (error);

                    setting.parameterId = p->id;
                    displayName = p->name;
                }
                else
                {
                    if (paramQuery.isEmpty())
                        return refused ("give each parameter's id or name");

                    setting.parameterId = paramQuery;
                    displayName = paramQuery;
                }

                const auto& value = item["value"];
                const auto text = item["text"].toString().trim();

                if (value.isDouble() || value.isInt() || value.isInt64())
                {
                    const auto v = (double) value;

                    if (! std::isfinite (v) || v < 0.0 || v > 1.0)
                        return refused (displayName.quoted() + ": a value is 0 to 1 (or give text, as it reads)");

                    setting.value = (float) v;
                    what.add (displayName.quoted() + " to " + torq::String (round3 (v)));
                }
                else if (text.isNotEmpty())
                {
                    // A stepped parameter's choice is its value; other text the plug-in reads when it is set.
                    if (p != nullptr && ! p->choices.isEmpty())
                    {
                        const auto choice = p->choices.indexOf (text, true);

                        if (choice < 0)
                            return refused (p->name.quoted() + " is one of " + p->choices.joinIntoString (", "));

                        setting.value = p->choices.size() > 1 ? (float) choice / (float) (p->choices.size() - 1) : 0.0f;
                    }
                    else
                    {
                        setting.text = text;
                    }

                    what.add (displayName.quoted() + " to " + text.quoted());
                }
                else
                {
                    return refused (displayName.quoted() + " needs a value (0 to 1) or text");
                }

                auto& settings = changed.settings;
                settings.erase (std::remove_if (settings.begin(), settings.end(), [&setting] (const Setting& x) { return x.parameterId == setting.parameterId; }),
                                settings.end());
                settings.push_back (setting);
            }
        }

        if (what.isEmpty())
            return refused ("give bypass or parameters to change");

        chainOf (t.id)[*slot] = changed;
        return done ("Set " + changed.plugin.name + " on " + t.name.quoted() + ": " + what.joinIntoString (", ") + " (when the plan is applied)");
    }

    torq::var SessionTools::freezeTrack (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];

        if (t.isBus || t.isControl())
            return refused ("only a track can be frozen, not a bus, folder or VCA fader");

        const auto queued = std::find_if (renders.begin(), renders.end(), [&t] (const Render& r) { return r.trackId == t.id && r.freeze; });

        if (! a["freeze"].isVoid() && ! (bool) a["freeze"])
        {
            if (queued != renders.end())
            {
                renders.erase (queued);
                steps.removeString ("Freeze " + t.name.quoted() + " (rendered once the plan is applied)");
                return object ({ { "ok", true }, { "note", "the freeze planned for " + t.name.quoted() + " is taken out of the plan" } });
            }

            if (! t.isFrozen())
                return refused (t.name.quoted() + " isn't frozen");

            if (! SessionEdits::unfreezeTrack (state, t.id))
                return refused (t.name.quoted() + " couldn't be unfrozen");

            return done ("Unfreeze " + t.name.quoted());
        }

        if (t.isFrozen() || queued != renders.end())
            return refused (t.name.quoted() + " is frozen already" + torq::String (queued != renders.end() ? " in this plan" : ""));

        if (t.clipsEnd() == 0)
            return refused (t.name.quoted() + " has no clips to freeze");

        renders.push_back ({ t.id, true, {} });
        return done ("Freeze " + t.name.quoted() + " (rendered once the plan is applied)");
    }

    torq::var SessionTools::bounceTrack (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];

        if (t.isBus || t.isControl())
            return refused ("only a track can be bounced, not a bus, folder or VCA fader");

        torq::Range<torq::int64> range;

        if (! a["start"].isVoid() || ! a["end"].isVoid())
        {
            const auto start = a["start"].isVoid() ? std::optional<torq::int64> (0) : frameOf (a["start"]);
            const auto end = a["end"].isVoid() ? std::optional<torq::int64> (t.clipsEnd()) : frameOf (a["end"]);

            if (! start || ! end || *end <= *start)
                return refused ("start and end are seconds, start before end");

            range = { *start, *end };
        }
        else if (t.clipsEnd() == 0)
        {
            return refused (t.name.quoted() + " has no clips to bounce");
        }

        renders.push_back ({ t.id, false, range });
        return done ("Bounce " + t.name.quoted() + (range.isEmpty() ? torq::String() : " from " + seconds (range.getStart()) + " to " + seconds (range.getEnd()) + " s")
                     + " onto a new track (rendered once the plan is applied)");
    }

    //==============================================================================
    torq::var SessionTools::addNoteClip (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];

        if (! t.takesNoteClips())
            return refused (t.name.quoted() + " is not an instrument track: notes go on one (add_track with kind \"instrument\")");

        const auto start = frameOf (a["start"]), length = frameOf (a["length"]);

        if (! start || ! length || *length <= 0)
            return refused ("start and length are seconds, the length more than 0");

        NoteClip clip;
        clip.name = a["name"].toString().trim();
        clip.position = *start;
        clip.length = *length;

        if (! a["loop_length"].isVoid())
        {
            const auto loop = frameOf (a["loop_length"]);

            if (! loop || *loop <= 0 || *loop > *length)
                return refused ("loop_length is seconds, more than 0 and no longer than the clip");

            clip.loopLength = *loop;
        }

        const auto* notes = a["notes"].getArray();

        if (notes == nullptr || notes->isEmpty() || notes->size() > 4096)
            return refused ("notes is a list of 1 to 4096 notes, each with pitch, start and length");

        const auto room = clip.loopLength > 0 ? clip.loopLength : clip.length;

        for (int i = 0; i < notes->size(); ++i)
        {
            const auto& n = (*notes)[i];
            const auto& pitch = n["pitch"];
            const auto noteStart = frameOf (n["start"]), noteLength = frameOf (n["length"]);
            const auto velocity = n["velocity"].isVoid() ? 100.0 : (double) n["velocity"];
            const auto which = "note " + torq::String (i + 1) + ": ";

            if (! (pitch.isInt() || pitch.isInt64() || pitch.isDouble()) || (int) pitch < 0 || (int) pitch > 127
                || ! torq::exactlyEqual ((double) (int) pitch, (double) pitch))
                return refused (which + "pitch is a whole number from 0 to 127");

            if (! noteStart || ! noteLength || *noteLength <= 0)
                return refused (which + "start and length are seconds from the clip's start, the length more than 0");

            if (*noteStart >= room)
                return refused (which + "starts at " + seconds (*noteStart) + " s, past the " + (clip.loopLength > 0 ? "loop's" : "clip's")
                                + " length of " + seconds (room) + " s, so it would never play");

            if (! std::isfinite (velocity) || velocity < 1.0 || velocity > 127.0)
                return refused (which + "velocity is 1 to 127");

            clip.notes.push_back ({ (int) pitch, *noteStart, *noteLength, (float) (velocity / 127.0) });
        }

        const auto count = (int) clip.notes.size();
        const auto id = SessionEdits::addNoteClip (state, t.id, std::move (clip));

        if (id == 0)
            return refused ("the clip couldn't be added to " + t.name.quoted());

        auto result = done ("Add a note clip to " + t.name.quoted() + ", " + seconds (*start) + " s to " + seconds (*start + *length) + " s, "
                            + torq::String (count) + (count == 1 ? " note" : " notes")
                            + (! a["loop_length"].isVoid() ? ", repeating every " + seconds (frameOf (a["loop_length"]).value_or (0)) + " s" : torq::String()));
        result.getDynamicObject()->setProperty ("clip", (int) id);
        return result;
    }

    std::optional<torq::PluginDescription> SessionTools::instrumentOf (torq::uint32 trackId) const
    {
        for (auto l = loads.rbegin(); l != loads.rend(); ++l)
            if (l->trackId == trackId)
                return l->plugin;

        if (const auto current = instruments.find (trackId); current != instruments.end())
            return current->second;

        return std::nullopt;
    }

    torq::StringArray SessionTools::presetsFor (const torq::PluginDescription& d) const
    {
        return presetsOf != nullptr ? presetsOf (d) : torq::StringArray();
    }

    torq::var SessionTools::setInstrument (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];

        if (! t.takesNoteClips())
            return refused (t.name.quoted() + " is not an instrument track (add_track with kind \"instrument\" makes one)");

        if (voiceOf (t.id) != nullptr)
            return refused (chainRefusal (t));

        const auto wanted = a["plugin"].toString().trim();
        const auto preset = a["preset"].toString().trim();
        const auto playing = instrumentOf (t.id);
        const auto current = instruments.find (t.id);
        const auto alreadyLoaded = current != instruments.end();
        std::optional<torq::PluginDescription> plugin;

        if (wanted.isEmpty())
        {
            if (! playing)
                return refused (t.name.quoted() + " has no instrument yet: name the plug-in");

            plugin = playing;
        }
        else
        {
            if (findInstrument == nullptr)
                return refused ("no plug-ins are known here");

            plugin = findInstrument (wanted, error);

            if (! plugin)
                return refused (error);

            if (! plugin->isInstrument)
                return refused (plugin->name + " is an effect, not an instrument; list_plugins with instruments: true lists those");
        }

        const auto sameInstrument = alreadyLoaded && current->second.createIdentifierString() == plugin->createIdentifierString();
        const auto replacing = alreadyLoaded && ! sameInstrument;

        if (sameInstrument && preset.isEmpty())
            return refused (t.name.quoted() + " already plays " + plugin->name + "; give a preset to change its sound, or name a different instrument to replace it");

        torq::String presetName;
        auto factory = false;

        if (preset.isNotEmpty())
        {
            // One the user saved comes before a factory sound of the same name.
            const auto saved = presetsFor (*plugin);
            const auto sounds = factorySoundsOf (*plugin);

            for (auto& n : saved)
                if (n.equalsIgnoreCase (preset))
                    presetName = n;

            if (presetName.isEmpty())
                for (auto& sound : sounds)
                    if (presetName.isEmpty() && sound.name.equalsIgnoreCase (preset))
                    {
                        presetName = sound.name;
                        factory = true;
                    }

            if (presetName.isEmpty() && ! sounds.empty())
            {
                auto names = saved;

                for (auto& sound : sounds)
                    names.add (sound.name);

                return refused (plugin->name + " has no sound called " + preset.quoted() + "; the nearest are "
                                + nearestNames (names, preset).joinIntoString (", ") + " (list_instrument_presets with search finds others)");
            }

            if (presetName.isEmpty())
                return refused (plugin->name + " has no saved preset called " + preset.quoted() + "; "
                                + (saved.isEmpty() ? torq::String ("none are saved for it (the user saves them with Save Instrument Preset)")
                                                   : "its presets are " + saved.joinIntoString (", ")));
        }

        // A later choice for the same track replaces the earlier one, in the plan too.
        for (auto& l : loads)
            if (l.trackId == t.id)
                steps.removeString (l.step);

        loads.erase (std::remove_if (loads.begin(), loads.end(), [&t] (const InstrumentLoad& l) { return l.trackId == t.id; }), loads.end());

        const auto kind = factory ? torq::String ("factory sound ") : torq::String ("preset ");
        const auto step = sameInstrument ? "Load the " + kind + presetName.quoted() + " in " + plugin->name + " on " + t.name.quoted()
                        : replacing ? "Replace " + current->second.name + " with " + plugin->name
                                          + (presetName.isNotEmpty() ? " (" + kind + presetName.quoted() + ")" : torq::String()) + " on " + t.name.quoted()
                                    : "Load " + plugin->name + (presetName.isNotEmpty() ? " with the " + kind + presetName.quoted() : torq::String())
                                          + " on " + t.name.quoted();
        loads.push_back ({ t.id, *plugin, presetName, factory, sameInstrument, step, replacing });
        steps.add (step);
        return object ({ { "ok", true }, { "step", step }, { "replaced", replacing } });
    }

    //==============================================================================
    const SessionClip* SessionTools::audioClipOf (const torq::var& which, torq::AudioBuffer<float>& audio, double seconds, torq::String& error) const
    {
        const auto where = state.findClip ((torq::uint32) (int) which);

        if (! where)
        {
            error = "no audio clip with id " + which.toString() + "; list_clips gives the ids";
            return nullptr;
        }

        const auto& clip = state.tracks[(size_t) where->first].clips[(size_t) where->second];

        if (clip.audio == nullptr || clip.audio->getNumFrames() == 0 || clip.length <= 0)
        {
            error = "clip " + which.toString() + " has no audio";
            return nullptr;
        }

        const auto frames = (int) torq::jmin (clip.length, (torq::int64) (seconds * state.sampleRate));
        audio.setSize (torq::jmax (1, clip.audio->getNumChannels()), frames);
        clip.audio->read (audio, 0, clip.offset, frames);
        audio.applyGain (torq::Decibels::decibelsToGain (clip.gainDb));
        return &clip;
    }

    const SessionTrack* SessionTools::synthTrackOf (const torq::var& which, torq::String& error) const
    {
        const auto index = trackOf (which, error);

        if (! index)
            return nullptr;

        const auto& t = state.tracks[(size_t) *index];
        const auto playing = instruments.find (t.id);
        const auto isSynth = [] (const torq::PluginDescription& d) { return d.fileOrIdentifier == BuiltInEffects::basicSynthId && d.pluginFormatName == BuiltInEffects::formatName; };

        for (auto& l : loads)
            if (l.trackId == t.id && ! l.onlyPreset)
            {
                error = t.name.quoted() + "'s instrument is loaded by this plan; Decrypt and tables from clips work on it in a later request";
                return nullptr;
            }

        if (! t.takesNoteClips() || playing == instruments.end() || ! isSynth (playing->second))
        {
            error = t.name.quoted() + " doesn't play Torqwave Synth" + (playing != instruments.end() ? " (it plays " + playing->second.name + ")" : torq::String())
                    + "; set_instrument with Torqwave Synth gives a track one, in a request of its own";
            return nullptr;
        }

        return &t;
    }

    torq::var SessionTools::decryptClip (const torq::var& a)
    {
        torq::String error;
        const auto* t = synthTrackOf (a["track"], error);

        if (t == nullptr)
            return refused (error);

        torq::AudioBuffer<float> audio;
        const auto* clip = audioClipOf (a["clip"], audio, 10.0, error);

        if (clip == nullptr)
            return refused (error);

        auto target = Decrypt::prepare (audio, state.sampleRate);

        if (target.problem.isNotEmpty())
            return refused ("clip " + clip->name.quoted() + " can't be decrypted: " + target.problem);

        const auto note = ! target.chord.empty() ? "a chord, " + Decrypt::chordName (target) + " (matched played as that chord: play it the same way)"
                         : target.pitchHz > 0.0 ? Decrypt::noteName (target.note) : torq::String ("no clear pitch (matched at C4)");
        Decrypt::Options options;
        options.factoryTablesOnly = (bool) a["tables_only"];
        options.words = a["words"].toString().trim();
        options.advisor = Decrypt::makeAdvisor();
        Decrypt::Search search (std::move (target), options);
        const auto progress = search.runNow (shouldStop);

        if (progress.stopped || progress.best.empty())
            return refused (progress.stopped ? "the search was stopped before it ended: nothing is planned, and the synth keeps its patch"
                                             : "nothing the synth plays came near clip " + clip->name.quoted());

        const auto& best = progress.best.front();
        const auto levelled = Decrypt::levelForKeys (best.patch, search.getTarget());   // as loud on the keys as the clip is played
        auto patch = std::make_shared<SignalConsole::Patch> (levelled.patch);
        patch->name = "Node " + SignalConsole::addressText (best.address);
        const auto from = best.from.startsWith ("model: ") ? best.from.fromFirstOccurrenceOf ("model: ", false, false) + " (proposed by the model)" : best.from;

        // A later decrypt for the same track replaces the earlier one, in the plan too.
        for (auto& c : synthChanges)
            if (c.trackId == t->id && c.patch != nullptr)
                steps.removeString (c.step);

        synthChanges.erase (std::remove_if (synthChanges.begin(), synthChanges.end(), [t] (const SynthChange& c) { return c.trackId == t->id; }), synthChanges.end());

        const auto lock = torq::String (best.lock, 0);
        const auto step = "Give " + t->name.quoted() + "'s Torqwave Synth the patch Decrypt found for clip " + clip->name.quoted() + ": " + patch->name
                          + ", lock " + lock + " %, grown from " + from
                          + (levelled.ranOut ? " (" + torq::String (std::abs (levelled.afterDb - Decrypt::auditionDb), 1) + " dB "
                                                   + (levelled.afterDb < Decrypt::auditionDb ? "quieter" : "louder") + " than the clip: Amp Level at its end)"
                                             : torq::String());
        synthChanges.push_back ({ t->id, patch, -1, nullptr, step, {} });
        steps.add (step);
        auto result = object ({ { "ok", true }, { "step", step }, { "lock", (int) std::lround (best.lock) }, { "patch", patch->name }, { "grown_from", from },
                                { "pitch", note }, { "seconds", round1 (progress.seconds) }, { "rendered", progress.rendered } });

        if (! progress.model.isEmpty())
            result.getDynamicObject()->setProperty ("model", progress.model.joinIntoString ("; "));

        return result;
    }

    torq::var SessionTools::tableFromClip (const torq::var& a)
    {
        torq::String error;
        const auto* t = synthTrackOf (a["track"], error);

        if (t == nullptr)
            return refused (error);

        const auto oscillator = (int) a["oscillator"];

        if (oscillator < 1 || oscillator > WaveSynth::numOscillators)
            return refused ("oscillator must be 1 to 9");

        torq::AudioBuffer<float> audio;
        const auto* clip = audioClipOf (a["clip"], audio, 30.0, error);

        if (clip == nullptr)
            return refused (error);

        for (int ch = 1; ch < audio.getNumChannels(); ++ch)
            audio.addFrom (0, 0, audio, ch, 0, audio.getNumSamples());

        audio.applyGain (0, 0, audio.getNumSamples(), 1.0f / (float) audio.getNumChannels());
        auto table = WaveTables::sampledFromAudio (audio.getReadPointer (0), audio.getNumSamples(), state.sampleRate, 0.0, clip->name);

        if (table == nullptr)
            return refused ("clip " + clip->name.quoted() + " is too short or silent to make a table from (a tenth of a second at least)");

        // A later table for the same oscillator replaces the earlier one.
        for (auto& c : synthChanges)
            if (c.trackId == t->id && c.oscillator == oscillator - 1)
                steps.removeString (c.step);

        synthChanges.erase (std::remove_if (synthChanges.begin(), synthChanges.end(), [t, oscillator] (const SynthChange& c) { return c.trackId == t->id && c.oscillator == oscillator - 1; }),
                            synthChanges.end());

        const auto step = "Give oscillator " + torq::String (oscillator) + " of " + t->name.quoted() + "'s Torqwave Synth a Sampled table made from clip "
                          + clip->name.quoted() + " (" + torq::String (table->frames) + " frames)";
        synthChanges.push_back ({ t->id, nullptr, oscillator - 1, std::move (table), step, {} });
        steps.add (step);
        return object ({ { "ok", true }, { "step", step } });
    }

    const SessionTrack* SessionTools::samplerTrackOf (const torq::var& which, torq::String& error, int& zones) const
    {
        const auto index = trackOf (which, error);

        if (! index)
            return nullptr;

        const auto& t = state.tracks[(size_t) *index];
        const auto playing = instruments.find (t.id);
        zones = 0;

        for (auto& l : loads)
            if (l.trackId == t.id && ! l.onlyPreset)
            {
                error = t.name.quoted() + "'s instrument is loaded by this plan; set_sampler works on it in a later request";
                return nullptr;
            }

        if (voiceOf (t.id) != nullptr)
        {
            error = t.name.quoted() + "'s sampler is loaded when this plan is applied; set_sampler works on it in a later request";
            return nullptr;
        }

        if (! t.takesNoteClips() || playing == instruments.end() || playing->second.fileOrIdentifier != BuiltInEffects::samplerId || playing->second.pluginFormatName != BuiltInEffects::formatName)
        {
            error = t.name.quoted() + " doesn't play Torqwave Sampler" + (playing != instruments.end() ? " (it plays " + playing->second.name + ")" : torq::String())
                    + "; sampler_from_clip makes a sampler track from a clip";
            return nullptr;
        }

        if (const auto c = chains.find (t.id); c != chains.end())
            for (auto& effect : c->second)
                if (effect.instrument)
                    zones = effect.zones;

        return &t;
    }

    torq::var SessionTools::samplerFromClip (const torq::var& a)
    {
        const auto id = (torq::uint32) (int) a["clip"];
        const auto where = state.findClip (id);

        if (! where)
            return refused ("no audio clip with id " + a["clip"].toString() + "; list_clips gives the ids");

        const auto& clip = state.tracks[(size_t) where->first].clips[(size_t) where->second];
        const auto slices = (bool) a["slices"];
        torq::String error;
        const auto sound = SamplerTrack::soundOf (state, id, error);

        if (! sound)
            return refused (error);

        const auto made = SamplerTrack::make (*sound, slices);

        if (made.error.isNotEmpty() || made.effects == nullptr)
            return refused (made.error.isNotEmpty() ? made.error : sound->name.quoted() + " could not be sampled");

        const auto position = clip.position;
        auto next = state;
        const auto placed = SamplerTrack::place (next, made, position, slices ? id : 0);

        if (placed.trackId == 0)
            return refused (sound->name.quoted() + " could not be put on a track");

        state = std::move (next);
        voices.push_back ({ placed.trackId, made.effects, "Torqwave Sampler" });
        const auto step = slices ? "Slice clip " + sound->name.quoted() + " onto a new Torqwave Sampler track: " + torq::String (made.notes.size()) + " slices on keys from C2, the notes that play them where the clip is, and the clip muted"
                                 : "Make clip " + sound->name.quoted() + " the sound of a new Torqwave Sampler track, across the keys";
        auto result = done (step);
        auto* o = result.getDynamicObject();

        for (size_t i = 0; i < state.tracks.size(); ++i)
            if (state.tracks[i].id == placed.trackId)
                o->setProperty ("track", (int) i + 1);

        if (slices)
        {
            o->setProperty ("slices", (int) made.notes.size());
            o->setProperty ("note_clip", (int) placed.clipId);
        }

        o->setProperty ("note", "the sampler is loaded when the plan is applied; set_sampler can change it in a later request");
        return result;
    }

    torq::var SessionTools::setSampler (const torq::var& a)
    {
        torq::String error;
        int zones = 0;
        const auto* t = samplerTrackOf (a["track"], error, zones);

        if (t == nullptr)
            return refused (error);

        const auto zone = a["zone"].isVoid() ? 1 : (int) a["zone"];
        const auto mode = a["mode"].toString().trim().toLowerCase(), sliceAt = a["slice_at"].toString().trim().toLowerCase(), loop = a["loop"].toString().trim().toLowerCase();
        const auto cutsAgain = mode.isNotEmpty() || sliceAt.isNotEmpty() || ! a["parts"].isVoid() || ! a["sensitivity"].isVoid();

        if (zone < 1 || (zones > 0 && ! cutsAgain && zone > zones))
            return refused (t->name.quoted() + "'s sampler has " + torq::String (zones) + (zones == 1 ? " zone" : " zones") + ": zone must be from 1 to " + torq::String (torq::jmax (1, zones)));

        if (zones == 0 && chains.find (t->id) != chains.end())
            return refused (t->name.quoted() + "'s sampler has no sample yet: sampler_from_clip makes a sampler from a clip");

        if (mode.isNotEmpty() && mode != "keys" && mode != "slices")
            return refused ("mode is keys or slices");

        static const torq::StringArray sources { "markers", "regions", "hits", "equal_parts" }, loops { "off", "forward", "back_and_forth" };

        if (sliceAt.isNotEmpty() && ! sources.contains (sliceAt))
            return refused ("slice_at is hits, markers, regions or equal_parts");

        if (loop.isNotEmpty() && ! loops.contains (loop))
            return refused ("loop is off, forward or back_and_forth");

        // Keys by name or number.
        std::optional<int> root, lowKey, highKey;

        for (auto [name, into] : { std::pair { "root", &root }, std::pair { "low_key", &lowKey }, std::pair { "high_key", &highKey } })
            if (! a[name].isVoid())
            {
                *into = Instrument::parsePitch (a[name].toString());

                if (! into->has_value())
                    return refused (torq::String (name) + " must be a note name (C3, F#2) or a number from 0 to 127");
            }

        const auto number = [&a] (const char* name) -> std::optional<double>
        {
            return a[name].isVoid() ? std::nullopt : std::optional<double> ((double) a[name]);
        };

        const auto flag = [&a] (const char* name) -> std::optional<bool>
        {
            return a[name].isVoid() ? std::nullopt : std::optional<bool> ((bool) a[name]);
        };

        const auto tune = number ("tune"), start = number ("start"), end = number ("end"), loopStart = number ("loop_start"), loopEnd = number ("loop_end"),
                   crossfade = number ("crossfade_ms"), sensitivity = number ("sensitivity"), lowVelocity = number ("low_velocity"), highVelocity = number ("high_velocity"),
                   parts = number ("parts");
        const auto oneShot = flag ("one_shot"), reverse = flag ("reverse");
        const auto findPitch = (bool) a["find_pitch"], findLoop = (bool) a["find_loop"];

        torq::StringArray what;

        if (mode == "slices" || (mode.isEmpty() && cutsAgain))  what.add ("cut into slices" + (sliceAt.isNotEmpty() ? " at " + sliceAt.replace ("_", " ") : torq::String()));
        if (mode == "keys")                                     what.add ("one zone across the keys again");
        if (root)                                               what.add ("root " + Instrument::pitchName (*root));
        if (tune)                                               what.add ("tuned " + torq::String (*tune, 1) + " cents");
        if (lowKey || highKey)                                  what.add ("keys " + (lowKey ? Instrument::pitchName (*lowKey) : torq::String ("as they are")) + " to " + (highKey ? Instrument::pitchName (*highKey) : torq::String ("as they are")));
        if (lowVelocity || highVelocity)                        what.add ("its velocities");
        if (start || end)                                       what.add ("the part played");
        if (findPitch)                                          what.add ("its pitch found");
        if (findLoop)                                           what.add ("a loop found");
        if (loop.isNotEmpty())                                  what.add (loop == "off" ? "no loop" : loop == "forward" ? "looped" : "looped back and forth");
        if (loopStart || loopEnd)                               what.add ("the loop's ends");
        if (crossfade)                                          what.add ("a " + torq::String (*crossfade, 0) + " ms crossfade");
        if (oneShot)                                            what.add (*oneShot ? "one-shot" : "held");
        if (reverse)                                            what.add (*reverse ? "reversed" : "forwards");

        if (what.isEmpty())
            return refused ("nothing to change: give at least one setting");

        const auto step = "Set " + t->name.quoted() + "'s Torqwave Sampler" + (cutsAgain ? torq::String() : ", zone " + torq::String (zone)) + ": " + what.joinIntoString (", ");

        SynthChange change;
        change.trackId = t->id;
        change.step = step;
        change.apply = [=] (torq::AudioPluginInstance& plugin)
        {
            auto* sampler = dynamic_cast<BuiltInEffects::SamplerProcessor*> (&plugin);

            if (sampler == nullptr)
                return false;

            auto all = sampler->getZones();

            if (all.empty() || all[0].sample == nullptr)
                return false;

            if (cutsAgain)
            {
                const auto sample = all[0].sample;
                const auto file = all[0].file;
                auto how = sampler->getSlicing();

                if (mode == "keys")
                {
                    how.on = false;
                    sampler->setSlicing (how);
                    sampler->setZones ({});

                    if (sampler->addSample (sample, file).isNotEmpty())
                        return false;
                }
                else
                {
                    if (sliceAt.isNotEmpty())
                        how.source = (Sampler::SliceSource) sources.indexOf (sliceAt);

                    if (parts)
                        how.parts = torq::jlimit (2, Sampler::maxSlices, (int) *parts);

                    if (sensitivity)
                        how.sensitivity = (float) torq::jlimit (0.0, 100.0, *sensitivity);

                    if (! sampler->slice (sample, file, {}, how))
                        return false;
                }

                all = sampler->getZones();
            }

            if (zone > (int) all.size())
                return false;

            auto& z = all[(size_t) (zone - 1)];
            const auto rate = z.sample != nullptr ? z.sample->rate : 48000.0;
            const auto frames = [rate] (double seconds)      { return (torq::int64) std::llround (seconds * rate); };

            if (root)           z.root = *root;
            if (tune)           z.tune = (float) torq::jlimit (-100.0, 100.0, *tune);
            if (lowKey)         z.lowKey = *lowKey;
            if (highKey)        z.highKey = *highKey;
            if (lowVelocity)    z.lowVelocity = torq::jlimit (1, 127, (int) *lowVelocity);
            if (highVelocity)   z.highVelocity = torq::jlimit (1, 127, (int) *highVelocity);
            if (start)          z.start = torq::jmax ((torq::int64) 0, frames (*start));
            if (end)            z.end = frames (*end);
            if (oneShot)        z.oneShot = *oneShot;
            if (reverse)        z.reverse = *reverse;

            if (z.highKey < z.lowKey)
                std::swap (z.lowKey, z.highKey);

            if (z.highVelocity < z.lowVelocity)
                std::swap (z.lowVelocity, z.highVelocity);

            if (findPitch && z.sample != nullptr)
            {
                const auto pitch = Sampler::findPitch (*z.sample, z.span());
                z.root = pitch.root;
                z.tune = pitch.tune;
            }

            if (findLoop && z.sample != nullptr)
                if (const auto found = Sampler::findLoop (*z.sample, z.span(), Sampler::findPitch (*z.sample, z.span()).hz); found.found)
                {
                    z.loop = 1;
                    z.oneShot = false;
                    z.loopStart = found.start;
                    z.loopEnd = found.end;
                    z.crossfade = found.crossfade;
                }

            if (loop.isNotEmpty())
            {
                // A loop switched on with no ends given takes the second half of the part.
                if (z.loop == 0 && loop != "off" && z.loopStart == 0 && z.loopEnd < 0 && ! loopStart && ! loopEnd)
                    z.loopStart = z.span().getStart() + z.span().getLength() / 2;

                z.loop = loops.indexOf (loop);

                if (z.loop != 0)
                    z.oneShot = false;
            }

            if (loopStart)      z.loopStart = torq::jmax ((torq::int64) 0, frames (*loopStart));
            if (loopEnd)        z.loopEnd = frames (*loopEnd);
            if (crossfade)      z.crossfade = (float) torq::jlimit (0.0, 500.0, *crossfade);

            sampler->setZones (std::move (all));
            return true;
        };

        synthChanges.push_back (std::move (change));
        steps.add (step);
        return object ({ { "ok", true }, { "step", step } });
    }

    torq::var SessionTools::listInstrumentPresets (const torq::var& a)
    {
        torq::String error;
        std::optional<torq::PluginDescription> plugin;

        if (a["plugin"].toString().trim().isNotEmpty())
        {
            if (findInstrument == nullptr)
                return refused ("no plug-ins are known here");

            plugin = findInstrument (a["plugin"].toString().trim(), error);
        }
        else if (const auto index = trackOf (a["track"], error))
        {
            plugin = instrumentOf (state.tracks[(size_t) *index].id);

            if (! plugin)
                error = voiceOf (state.tracks[(size_t) *index].id) != nullptr
                            ? state.tracks[(size_t) *index].name.quoted() + "'s instrument arrives with its sequence when the plan is applied: name the plugin instead"
                            : state.tracks[(size_t) *index].name.quoted() + " has no instrument";
        }

        if (! plugin)
            return refused (error.isNotEmpty() ? error : torq::String ("give a plugin or a track"));

        torq::Array<torq::var> names;

        for (auto& n : presetsFor (*plugin))
            names.add (n);

        const auto sounds = factorySoundsOf (*plugin);

        if (sounds.empty())
            return object ({ { "ok", true }, { "plugin", plugin->name }, { "presets", names },
                             { "note", names.isEmpty() ? torq::var ("None are saved for it. The user can load a sound in the instrument and save it with Save Instrument Preset.")
                                                       : torq::var() } });

        // The factory sounds: their categories with how many each holds, and those the call narrows to.
        torq::StringArray categories;
        std::vector<int> counts;

        for (auto& sound : sounds)
            if (sound.category.isNotEmpty())
            {
                auto at = categories.indexOf (sound.category);

                if (at < 0)
                {
                    at = categories.size();
                    categories.add (sound.category);
                    counts.push_back (0);
                }

                ++counts[(size_t) at];
            }

        auto category = a["category"].toString().trim();
        const auto search = a["search"].toString().trim();

        if (category.isNotEmpty())
        {
            const auto at = categories.indexOf (category, true);

            if (at < 0)
                return refused (plugin->name + (categories.isEmpty() ? torq::String ("'s factory sounds have no categories; leave category out")
                                                                       : " has no category " + category.quoted() + "; its categories are " + categories.joinIntoString (", ")));

            category = categories[at];
        }

        constexpr int most = 60;
        torq::Array<torq::var> factory;
        int matching = 0;

        for (auto& sound : sounds)
        {
            if ((category.isNotEmpty() && sound.category != category) || ! hasWords (sound.name + " " + sound.category + " " + sound.about, search))
                continue;

            if (++matching > most)
                continue;

            auto* o = new torq::DynamicObject();
            o->setProperty ("name", sound.name);

            if (sound.category.isNotEmpty())
                o->setProperty ("category", sound.category);

            if (sound.about.isNotEmpty())
                o->setProperty ("about", sound.about);

            factory.add (torq::var (o));
        }

        auto result = object ({ { "ok", true }, { "plugin", plugin->name }, { "presets", names }, { "factory", factory },
                                { "factory_matching", matching }, { "factory_total", (int) sounds.size() } });
        auto* o = result.getDynamicObject();

        if (! categories.isEmpty())
        {
            torq::Array<torq::var> listed;

            for (int i = 0; i < categories.size(); ++i)
                listed.add (categories[i] + " (" + torq::String (counts[(size_t) i]) + ")");

            o->setProperty ("categories", listed);
        }

        if (matching > most)
        {
            o->setProperty ("more", matching - most);
            o->setProperty ("note", "the first " + torq::String (most) + " of " + torq::String (matching) + "; narrow with category or search");
        }
        else if (matching == 0)
        {
            o->setProperty ("note", "no factory sound matches; try fewer words or another category");
        }

        return result;
    }

    std::vector<FactorySound> SessionTools::factorySoundsOf (const torq::PluginDescription& d) const
    {
        return library.factorySounds != nullptr ? library.factorySounds (d) : std::vector<FactorySound>();
    }

    //==============================================================================
    const std::vector<SequenceLibrary::Entry>& SessionTools::sequencePresets()
    {
        if (! factoryPresets)
            factoryPresets = library.sequencePresets != nullptr ? library.sequencePresets() : std::vector<SequenceLibrary::Entry>();

        return *factoryPresets;
    }

    const SequenceLibrary::Entry* SessionTools::presetOf (const torq::String& which, bool kit, torq::String& error)
    {
        const auto& all = sequencePresets();
        const auto kindName = kit ? "kit" : "sequence";

        if (which.isEmpty())
        {
            error = torq::String ("give the ") + kindName + "'s name or path from find_sequence_presets";
            return nullptr;
        }

        std::vector<const SequenceLibrary::Entry*> found;

        for (auto& e : all)
            if (const auto path = pathOf (e); path.equalsIgnoreCase (which) || path.upToLastOccurrenceOf (".", false, false).equalsIgnoreCase (which))
                found.push_back (&e);

        if (found.empty())
            for (auto& e : all)
                if (e.name.equalsIgnoreCase (which))
                    found.push_back (&e);

        // Of the kind asked for, when both a sequence and a kit have the name.
        if (std::any_of (found.begin(), found.end(), [kit] (auto* e) { return e->isKit == kit; }))
            found.erase (std::remove_if (found.begin(), found.end(), [kit] (auto* e) { return e->isKit != kit; }), found.end());

        if (found.size() == 1 && found[0]->isKit == kit)
            return found[0];

        if (found.size() == 1)
        {
            error = found[0]->name.quoted() + (kit ? " is one sequence, not a kit: add_sequence_preset puts it in" : " is a kit: add_kit puts it in");
            return nullptr;
        }

        if (found.size() > 1)
        {
            torq::StringArray paths;

            for (auto* e : found)
                if (paths.size() < 8)
                    paths.add (pathOf (*e));

            error = torq::String ((int) found.size()) + " factory " + kindName + "s are called " + which.quoted() + ": give one's path (" + paths.joinIntoString (", ") + ")";
            return nullptr;
        }

        torq::StringArray names;

        for (auto& e : all)
            if (e.isKit == kit)
                names.add (e.name);

        error = names.isEmpty() ? torq::String ("no factory ") + kindName + "s are known here"
                                : torq::String ("no factory ") + kindName + " is called " + which.quoted() + "; the nearest are "
                                      + nearestNames (names, which).joinIntoString (", ") + " (find_sequence_presets finds others)";
        return nullptr;
    }

    std::optional<torq::int64> SessionTools::barFrameOf (const torq::var& bar, torq::String& error) const
    {
        if (bar.isVoid())
            return state.tempoMap().barFrame (0);

        if (! (bar.isInt() || bar.isInt64() || bar.isDouble()) || ! torq::exactlyEqual ((double) (int) bar, (double) bar) || (int) bar < 1 || (int) bar > 10000)
        {
            error = "bar is a whole number from 1 (the session's first bar) to 10000";
            return std::nullopt;
        }

        return state.tempoMap().barFrame ((int) bar - 1);
    }

    torq::var SessionTools::findSequencePresets (const torq::var& a)
    {
        const auto& all = sequencePresets();

        if (all.empty())
            return refused ("no factory sequences are known here");

        const auto styles = SequenceLibrary::stylesIn (all);
        torq::StringArray roles, genres;

        for (auto& e : all)
            if (! e.path.isEmpty())
                roles.addIfNotAlreadyThere (e.path[0]);

        for (auto& style : styles)
            if (const auto genre = SequenceFile::splitStyle (style).first; genre.isNotEmpty())
                genres.addIfNotAlreadyThere (genre);

        SequenceLibrary::Filters f;
        f.search = a["search"].toString().trim();

        if (const auto role = a["role"].toString().trim(); role.isNotEmpty())
        {
            const auto at = roles.indexOf (role, true);

            if (at < 0)
                return refused ("no role " + role.quoted() + "; the roles are " + roles.joinIntoString (", "));

            f.role = roles[at];
        }

        if (const auto style = a["style"].toString().trim().replace (torq::String::fromUTF8 (" \xe2\x80\xba "), "/"); style.isNotEmpty())
        {
            if (const auto at = styles.indexOf (style, true); at >= 0)
                f.style = styles[at];
            else if (const auto genre = genres.indexOf (style, true); genre >= 0)
                f.style = genres[genre];
            else
                return refused ("no style " + style.quoted() + "; the styles are " + styles.joinIntoString (", "));
        }

        if (! a["energy"].isVoid())
        {
            const auto& energy = a["energy"];

            if (! (energy.isInt() || energy.isInt64() || energy.isDouble()) || (int) energy < 1 || (int) energy > 5 || ! torq::exactlyEqual ((double) (int) energy, (double) energy))
                return refused ("energy is a whole number from 1 (an intro tool) to 5 (peak)");

            f.energy = (int) energy;
        }

        if (! a["character"].isVoid())
        {
            torq::StringArray poles, wanted;

            for (auto& pair : SequenceFile::characterPairs())
            {
                poles.add (pair.first);
                poles.add (pair.second);
            }

            if (const auto* list = a["character"].getArray())
                for (auto& c : *list)
                    wanted.add (c.toString().trim());
            else
                wanted.addTokens (a["character"].toString(), ",", {});

            wanted.trim();
            wanted.removeEmptyStrings();

            for (auto& c : wanted)
            {
                const auto at = poles.indexOf (c, true);

                if (at < 0)
                    return refused ("no character " + c.quoted() + "; they are " + poles.joinIntoString (", "));

                f.character.addIfNotAlreadyThere (poles[at]);
            }
        }

        constexpr int most = 40;
        torq::Array<torq::var> list;
        int matching = 0;

        for (auto& e : all)
        {
            if (! SequenceLibrary::passes (e, f, {}))
                continue;

            if (++matching > most)
                continue;

            auto* o = new torq::DynamicObject();
            o->setProperty ("name", e.name);
            o->setProperty ("path", pathOf (e));
            o->setProperty ("kind", e.isKit ? "kit" : "sequence");
            o->setProperty ("role", e.path[0]);

            if (e.path.size() > 1)
                o->setProperty ("sub_role", e.path[1]);

            if (e.isKit)
                o->setProperty ("parts", e.parts);

            o->setProperty ("bars", round3 (e.bars));

            if (e.tempo > 0.0)
                o->setProperty ("tempo", round1 (e.tempo));

            if (e.key.isNotEmpty())
                o->setProperty ("key", e.key);

            if (e.style.isNotEmpty())
                o->setProperty ("style", e.style);

            if (e.energy > 0)
                o->setProperty ("energy", e.energy);

            if (! e.character.isEmpty())
                o->setProperty ("character", e.character.joinIntoString (", "));

            o->setProperty ("brings_instrument", e.hasInstrument);

            if (e.description.isNotEmpty())
                o->setProperty ("about", e.description);

            list.add (torq::var (o));
        }

        auto result = object ({ { "ok", true }, { "presets", list }, { "matching", matching }, { "total", (int) all.size() } });
        auto* o = result.getDynamicObject();

        if (f.isEmpty() || matching == 0)
        {
            o->setProperty ("roles", roles.joinIntoString (", "));
            o->setProperty ("styles", styles.joinIntoString (", "));
        }

        if (matching > most)
        {
            o->setProperty ("more", matching - most);
            o->setProperty ("note", "the first " + torq::String (most) + " of " + torq::String (matching) + "; narrow with role, style, energy, character or search");
        }
        else if (matching == 0)
        {
            o->setProperty ("note", "nothing matches; try fewer words or leave one of the others out");
        }

        return result;
    }

    torq::var SessionTools::addSequencePreset (const torq::var& a)
    {
        torq::String error;
        const auto* entry = presetOf (a["preset"].toString().trim(), false, error);

        if (entry == nullptr)
            return refused (error);

        auto q = SequenceFile::load (entry->file, error);

        if (! q)
            return refused (entry->name.quoted() + " couldn't be read: " + error);

        // As a drop: in the session's key, when the setting asks for it (drums stay as they are).
        if (library.transposeDrops)
            q = SequenceFile::transposedTo (*q, state.musicalKey);

        const auto position = barFrameOf (a["bar"], error);

        if (! position)
            return refused (error);

        auto trackIndex = -1;
        auto remapped = false;

        if (! a["track"].isVoid() && a["track"].toString().trim().isNotEmpty())
        {
            const auto index = trackOf (a["track"], error);

            if (! index)
                return refused (error);

            const auto& t = state.tracks[(size_t) *index];

            if (! t.takesNoteClips())
                return refused (t.name.quoted() + " is not an instrument track that takes clips: leave track out to put " + q->name.quoted() + " on a new one");

            trackIndex = *index;
            remapped = (q->role == "Drums" || q->channel == 10) && DrumSound::remaps (t.drumMap);
        }

        auto next = state;
        const auto placed = SequenceFile::place (next, *q, trackIndex, *position, trackIndex >= 0);

        if (placed.clipId == 0)
            return refused (q->name.quoted() + " couldn't be put there");

        state = std::move (next);
        const auto bar = a["bar"].isVoid() ? 1 : (int) a["bar"];
        const auto where = state.findNoteClip (placed.clipId);
        const auto notes = where ? (int) state.tracks[(size_t) where->first].noteClips[(size_t) where->second].notes.size() : 0;
        const auto size = " (" + barsText (q->bars()) + ", " + torq::String (notes) + (notes == 1 ? " note)" : " notes)");
        const auto instrument = instrumentIn (placed.effects);
        torq::String step;

        if (trackIndex >= 0)
        {
            step = "Add the sequence " + q->name.quoted() + " to " + nameOf (placed.trackId).quoted() + " at bar " + torq::String (bar) + size
                 + (remapped ? ", its drums on the keys of the track's drum map" : "");
        }
        else
        {
            step = "Add the sequence " + q->name.quoted() + " at bar " + torq::String (bar) + " on a new track" + size
                 + (placed.effects != nullptr ? ", playing " + (instrument.isNotEmpty() ? instrument : torq::String ("through its effects")) : torq::String (", with no instrument yet"));

            if (placed.effects != nullptr)
                voices.push_back ({ placed.trackId, placed.effects, instrument });
        }

        auto result = done (step);
        auto* o = result.getDynamicObject();
        o->setProperty ("clip", (int) placed.clipId);
        o->setProperty ("track", where ? where->first + 1 : 0);

        if (trackIndex < 0 && placed.effects == nullptr)
            o->setProperty ("note", "it brings no instrument: choose one for the new track with set_instrument");

        return result;
    }

    torq::var SessionTools::addKit (const torq::var& a)
    {
        torq::String error;
        const auto* entry = presetOf (a["kit"].toString().trim(), true, error);

        if (entry == nullptr)
            return refused (error);

        auto kit = SequenceKit::load (entry->file, error);

        if (! kit)
            return refused (entry->name.quoted() + " couldn't be read: " + error);

        if (library.transposeDrops)
            for (auto& part : kit->parts)
                part = SequenceFile::transposedTo (part, state.musicalKey);

        const auto position = barFrameOf (a["bar"], error);

        if (! position)
            return refused (error);

        auto next = state;
        const auto placed = SequenceKit::place (next, *kit, *position);

        if (placed.parts.empty())
            return refused (kit->name.quoted() + " has no parts to add");

        state = std::move (next);
        torq::Array<torq::var> tracks;
        torq::StringArray names;

        for (auto& part : placed.parts)
        {
            const auto where = state.findNoteClip (part.clipId);
            const auto instrument = instrumentIn (part.effects);

            if (part.effects != nullptr)
                voices.push_back ({ part.trackId, part.effects, instrument });

            names.add (nameOf (part.trackId));
            tracks.add (object ({ { "track", where ? where->first + 1 : 0 }, { "name", nameOf (part.trackId) }, { "clip", (int) part.clipId },
                                  { "instrument", instrument.isNotEmpty() ? torq::var (instrument) : torq::var() } }));
        }

        const auto count = (int) placed.parts.size();
        auto result = done ("Add the kit " + kit->name.quoted() + " at bar " + torq::String (a["bar"].isVoid() ? 1 : (int) a["bar"]) + ": a folder with "
                            + torq::String (count) + (count == 1 ? " track (" : " tracks (") + names.joinIntoString (", ") + "), " + barsText (kit->bars()));
        result.getDynamicObject()->setProperty ("tracks", tracks);
        return result;
    }

    //==============================================================================
    torq::var SessionTools::listDrumMaps (const torq::var& a)
    {
        const auto names = library.drumMapNames != nullptr ? library.drumMapNames() : torq::StringArray();
        torq::Array<torq::var> maps;
        std::vector<std::vector<DrumSound>> loaded;

        for (auto& name : names)
        {
            loaded.push_back (library.drumMap != nullptr ? library.drumMap (name) : std::vector<DrumSound>());
            const auto& map = loaded.back();
            const auto moved = (int) std::count_if (map.begin(), map.end(), [] (const DrumSound& d) { return d.standsFor >= 0 && d.standsFor != d.pitch; });
            maps.add (object ({ { "name", name }, { "sounds", (int) map.size() }, { "off_general_midi_keys", moved } }));
        }

        auto result = object ({ { "ok", true }, { "maps", maps } });
        auto* o = result.getDynamicObject();

        if (names.isEmpty())
            o->setProperty ("note", "None are saved. The user saves a kit's map from the piano roll's drum grid (Save Map As).");

        if (! a["track"].isVoid() && a["track"].toString().trim().isNotEmpty())
        {
            torq::String error;
            const auto index = trackOf (a["track"], error);

            if (! index)
                return refused (error);

            const auto& t = state.tracks[(size_t) *index];
            o->setProperty ("track", t.name);

            if (t.drumMap.empty())
            {
                o->setProperty ("track_map", "General MIDI");
            }
            else
            {
                for (size_t i = 0; i < loaded.size(); ++i)
                    if (loaded[i] == t.drumMap)
                        o->setProperty ("track_map", names[(int) i]);

                torq::Array<torq::var> sounds;

                for (auto& d : t.drumMap)
                    if (sounds.size() < 128)
                        sounds.add (torq::String (d.pitch) + " " + d.name + (d.standsFor >= 0 && d.standsFor != d.pitch ? " (stands for " + torq::String (d.standsFor) + ")" : torq::String()));

                o->setProperty ("track_sounds", sounds);
            }
        }

        return result;
    }

    torq::var SessionTools::setDrumMap (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        auto& t = state.tracks[(size_t) *index];

        if (! t.isInstrument || t.isControl())
            return refused (t.name.quoted() + " is not an instrument track: a drum map goes on one");

        const auto wanted = a["map"].toString().trim();
        const auto names = library.drumMapNames != nullptr ? library.drumMapNames() : torq::StringArray();
        const auto at = names.indexOf (wanted, true);

        if (at < 0 && wanted.equalsIgnoreCase ("General MIDI"))
        {
            if (t.drumMap.empty())
                return refused (t.name.quoted() + " already has General MIDI's layout");

            t.drumMap.clear();
            return done ("Give " + t.name.quoted() + " General MIDI's drum map");
        }

        if (at < 0)
            return refused (wanted.isEmpty() ? torq::String ("give the map's name from list_drum_maps")
                                : names.isEmpty() ? "no drum map is called " + wanted.quoted() + ": none are saved (the user saves a kit's map from the piano roll's drum grid, Save Map As)"
                                                  : "no drum map is called " + wanted.quoted() + "; the nearest are " + nearestNames (names, wanted).joinIntoString (", "));

        const auto map = library.drumMap != nullptr ? library.drumMap (names[at]) : std::vector<DrumSound>();

        if (map.empty())
            return refused ("the drum map " + names[at].quoted() + " couldn't be read");

        if (t.drumMap == map)
            return refused (t.name.quoted() + " already has the drum map " + names[at].quoted());

        t.drumMap = map;
        int toMove = 0;

        for (auto& clip : t.noteClips)
            toMove += (int) std::count_if (clip.notes.begin(), clip.notes.end(), [&map] (const ClipNote& n) { return DrumSound::toKit (map, n.pitch) != n.pitch; });

        auto result = done ("Give " + t.name.quoted() + " the drum map " + names[at].quoted() + " (" + torq::String ((int) map.size()) + (map.size() == 1 ? " sound)" : " sounds)"));
        auto* o = result.getDynamicObject();
        o->setProperty ("remaps", DrumSound::remaps (map));

        if (toMove > 0)
            o->setProperty ("note", torq::String (toMove) + (toMove == 1 ? " note" : " notes") + " on the track " + (toMove == 1 ? "is" : "are")
                                        + " on General MIDI keys the map moves: remap_clip_notes with to \"map\" moves a clip's notes to the kit's keys");

        return result;
    }

    torq::var SessionTools::remapClipNotes (const torq::var& a)
    {
        const auto& id = a["clip"];

        if (! (id.isInt() || id.isInt64() || id.isDouble()) || (double) id < 1.0)
            return refused ("clip is a note clip's id from list_clips");

        const auto where = state.findNoteClip ((torq::uint32) (torq::int64) id);

        if (! where)
            return refused (state.findClip ((torq::uint32) (torq::int64) id).has_value() ? torq::String ("that is an audio clip: only a note clip's notes can be remapped")
                                                                                          : "no clip has the id " + id.toString() + "; list_clips gives them");

        const auto to = a["to"].toString().trim();

        if (to != "map" && to != "general_midi")
            return refused ("to is \"map\" (onto the keys of the track's drum map) or \"general_midi\" (back)");

        auto& t = state.tracks[(size_t) where->first];
        auto& clip = t.noteClips[(size_t) where->second];
        const auto toKit = to == "map";

        if (! DrumSound::remaps (t.drumMap))
            return refused (t.name.quoted() + "'s drum map has every drum on its General MIDI key, so there is nothing to move (set_drum_map gives it a kit's map)");

        // As the piano roll's Remap Notes: every note from where it was, so two sounds that trade keys each move once.
        const auto target = [&] (int pitch) { return toKit ? DrumSound::toKit (t.drumMap, pitch) : DrumSound::toGeneralMidi (t.drumMap, pitch); };
        const auto moving = (int) std::count_if (clip.notes.begin(), clip.notes.end(), [&] (const ClipNote& n) { return target (n.pitch) != n.pitch; });

        if (moving == 0)
            return refused (torq::String ("none of the clip's notes would move: they are ") + (toKit ? "not on General MIDI keys the map moves" : "not on keys of the map that stand for other General MIDI notes"));

        for (auto& n : clip.notes)
            n.pitch = target (n.pitch);

        const auto merged = clip.mergeDuplicateNotes();
        auto result = done ("Remap " + torq::String (moving) + (moving == 1 ? " note" : " notes") + " of the clip " + clip.name.quoted() + " on " + t.name.quoted()
                            + (toKit ? " to the keys of its drum map" : " to General MIDI's keys"));
        auto* o = result.getDynamicObject();
        o->setProperty ("moved", moving);

        if (merged > 0)
            o->setProperty ("merged", merged);

        return result;
    }

    //==============================================================================
    // Multi-channel Pattern tools
    std::optional<torq::uint32> SessionTools::patternOf (const torq::var& which, torq::String& error) const
    {
        if (state.patterns.empty())
        {
            error = "the session has no patterns yet (create_pattern makes one)";
            return std::nullopt;
        }

        const auto text = which.toString().trim();

        if (which.isInt() || which.isInt64() || which.isDouble() || (text.isNotEmpty() && text.containsOnly ("0123456789")))
        {
            const auto n = text.getLargeIntValue();

            for (auto& p : state.patterns)
                if ((torq::int64) p.id == n)
                    return p.id;

            if (n >= 1 && n <= (torq::int64) state.patterns.size())
                return state.patterns[(size_t) (n - 1)].id;

            error = "no pattern with id or number " + text + " (list_patterns lists them)";
            return std::nullopt;
        }

        if (text.isEmpty())
        {
            error = "give the pattern's id, number or name from list_patterns";
            return std::nullopt;
        }

        for (auto& p : state.patterns)
            if (p.name.trim().equalsIgnoreCase (text))
                return p.id;

        torq::StringArray names;

        for (auto& p : state.patterns)
            names.add (p.name);

        error = "no pattern named " + text.quoted() + " (patterns: " + names.joinIntoString (", ") + ")";
        return std::nullopt;
    }

    torq::var SessionTools::listPatterns (const torq::var&)
    {
        torq::Array<torq::var> list;

        for (size_t i = 0; i < state.patterns.size(); ++i)
        {
            const auto& p = state.patterns[i];
            int placedClips = 0;

            for (auto& t : state.tracks)
                for (auto& c : t.noteClips)
                    if (c.patternId == p.id)
                        ++placedClips;

            torq::Array<torq::var> channels;

            for (auto& ch : p.channels)
            {
                if (state.findTrack (ch.trackId) == nullptr)
                    continue;

                if (ch.notes.empty() && ch.lanes.empty())
                    continue;

                channels.add (object ({ { "track", nameOf (ch.trackId) }, { "notes", (int) ch.notes.size() }, { "muted", ch.muted } }));
            }

            list.add (object ({ { "id", (int) p.id }, { "number", (int) i + 1 }, { "name", p.name },
                                { "bars", p.bars }, { "steps_per_bar", p.stepsPerBar }, { "total_steps", p.totalSteps() },
                                { "swing", round3 (p.swing) }, { "active_channels", p.activeChannelCount() },
                                { "channels", channels }, { "placed_clips", placedClips } }));
        }

        return object ({ { "ok", true }, { "patterns", list }, { "count", list.size() } });
    }

    torq::var SessionTools::createPattern (const torq::var& a)
    {
        const auto name = a["name"].toString().trim();
        int bars = 1;
        int stepsPerBar = 16;
        double swing = 0.5;

        if (! a["bars"].isVoid())
        {
            const auto& v = a["bars"];

            if (! (v.isInt() || v.isInt64() || v.isDouble()) || ! torq::exactlyEqual ((double) (int) v, (double) v)
                || (int) v < 1 || (int) v > SessionPattern::maxBars)
                return refused ("bars must be a whole number from 1 to " + torq::String (SessionPattern::maxBars));

            bars = (int) v;
        }

        if (! a["steps_per_bar"].isVoid())
        {
            const auto spb = (int) a["steps_per_bar"];

            if (spb != 8 && spb != 12 && spb != 16 && spb != 24 && spb != 32)
                return refused ("steps_per_bar must be 8, 12, 16, 24, or 32");

            stepsPerBar = spb;
        }

        if (! a["swing"].isVoid())
        {
            const auto s = (double) a["swing"];

            if (! std::isfinite (s) || s < 0.5 || s > NoteQuantize::maxSwing)
                return refused ("swing must be from 0.5 (straight) to 0.75");

            swing = s;
        }

        const auto id = SessionEdits::addPattern (state, name, bars, stepsPerBar);

        if (id == 0)
            return refused ("pattern could not be created");

        if (! torq::exactlyEqual (swing, 0.5))
            SessionEdits::setPatternGrid (state, id, bars, stepsPerBar, swing);

        const auto* pat = state.findPattern (id);
        auto result = done ("Create pattern " + pat->name.quoted() + " (" + barsText (pat->bars) + ", " + torq::String (pat->stepsPerBar)
                            + " steps/bar" + (pat->swing > 0.5 ? ", swing " + torq::String (round3 (pat->swing)) : torq::String()) + ")");
        auto* o = result.getDynamicObject();
        o->setProperty ("id", (int) pat->id);
        o->setProperty ("name", pat->name);
        o->setProperty ("bars", pat->bars);
        o->setProperty ("steps_per_bar", pat->stepsPerBar);
        o->setProperty ("swing", round3 (pat->swing));
        o->setProperty ("total_steps", pat->totalSteps());
        return result;
    }

    torq::var SessionTools::setPatternGrid (const torq::var& a)
    {
        torq::String error;
        const auto patId = patternOf (a["pattern"], error);

        if (! patId)
            return refused (error);

        const auto* pat = state.findPattern (*patId);
        int bars = pat->bars;
        int stepsPerBar = pat->stepsPerBar;
        double swing = pat->swing;
        bool anyGiven = false;

        if (! a["bars"].isVoid())
        {
            const auto& v = a["bars"];

            if (! (v.isInt() || v.isInt64() || v.isDouble()) || ! torq::exactlyEqual ((double) (int) v, (double) v)
                || (int) v < 1 || (int) v > SessionPattern::maxBars)
                return refused ("bars must be a whole number from 1 to " + torq::String (SessionPattern::maxBars));

            bars = (int) v;
            anyGiven = true;
        }

        if (! a["steps_per_bar"].isVoid())
        {
            const auto spb = (int) a["steps_per_bar"];

            if (spb != 8 && spb != 12 && spb != 16 && spb != 24 && spb != 32)
                return refused ("steps_per_bar must be 8, 12, 16, 24, or 32");

            stepsPerBar = spb;
            anyGiven = true;
        }

        if (! a["swing"].isVoid())
        {
            const auto s = (double) a["swing"];

            if (! std::isfinite (s) || s < 0.5 || s > NoteQuantize::maxSwing)
                return refused ("swing must be from 0.5 (straight) to 0.75");

            swing = s;
            anyGiven = true;
        }

        if (! anyGiven)
            return refused ("give bars, steps_per_bar, or swing to change");

        const auto patName = pat->name;

        if (! SessionEdits::setPatternGrid (state, *patId, bars, stepsPerBar, swing))
            return refused ("pattern " + patName.quoted() + " already has that grid");

        const auto* updated = state.findPattern (*patId);
        auto result = done ("Set pattern " + patName.quoted() + " grid to " + barsText (updated->bars) + ", "
                            + torq::String (updated->stepsPerBar) + " steps/bar, swing " + torq::String (round3 (updated->swing)));
        auto* o = result.getDynamicObject();
        o->setProperty ("id", (int) updated->id);
        o->setProperty ("bars", updated->bars);
        o->setProperty ("steps_per_bar", updated->stepsPerBar);
        o->setProperty ("swing", round3 (updated->swing));
        o->setProperty ("total_steps", updated->totalSteps());
        return result;
    }

    torq::var SessionTools::setPatternSteps (const torq::var& a)
    {
        torq::String error;
        const auto patId = patternOf (a["pattern"], error);

        if (! patId)
            return refused (error);

        const auto trackIndex = trackOf (a["track"], error);

        if (! trackIndex)
            return refused (error);

        const auto& t = state.tracks[(size_t) *trackIndex];

        if (! t.isInstrument || t.isControl() || t.isPattern)
            return refused (t.name.quoted() + " is not an instrument track: pattern steps target instrument tracks");

        const auto* pat = state.findPattern (*patId);
        const auto totalSteps = pat->totalSteps();
        const auto patName = pat->name;
        const auto trackId = t.id;
        const auto trackName = t.name;

        // Default pitch: 36 (kick / C2) for drum tracks, 60 (middle C / C4) otherwise.
        const auto isDrumTrack = [&] ()
        {
            if (t.drumGrid || ! t.drumMap.empty())
                return true;

            if (const auto inst = instrumentOf (t.id); inst && inst->fileOrIdentifier == BuiltInEffects::basicDrumsId)
                return true;

            return t.name.containsIgnoreCase ("drum") || t.name.containsIgnoreCase ("kick") || t.name.containsIgnoreCase ("snare")
                || t.name.containsIgnoreCase ("hat") || t.name.containsIgnoreCase ("perc") || t.name.containsIgnoreCase ("clap");
        }();

        int pitch = isDrumTrack ? 36 : 60;

        if (! a["pitch"].isVoid())
        {
            const auto& pv = a["pitch"];

            if (pv.isInt() || pv.isInt64() || pv.isDouble())
            {
                const auto p = (int) pv;

                if (! torq::exactlyEqual ((double) p, (double) pv) || p < 0 || p > 127)
                    return refused ("pitch must be a whole number from 0 to 127 (or a note name like C4)");

                pitch = p;
            }
            else if (const auto parsed = Instrument::parsePitch (pv.toString()))
            {
                pitch = *parsed;
            }
            else
            {
                return refused ("pitch must be 0 to 127 or a note name like C4");
            }
        }

        float baseVelocity = 0.80f;

        if (! a["velocity"].isVoid())
        {
            const auto& vv = a["velocity"];

            if (! (vv.isDouble() || vv.isInt() || vv.isInt64()))
                return refused ("velocity must be a number (0.05 to 1.0 or 1 to 127)");

            const auto v = (double) vv;

            if (! std::isfinite (v) || v <= 0.0 || v > 127.0)
                return refused ("velocity must be 0.05 to 1.0 (normalized) or 1 to 127 (MIDI)");

            baseVelocity = (float) torq::jlimit (0.05, 1.0, v > 1.0 ? v / 127.0 : v);
        }

        const auto hasGrid = ! a["grid"].isVoid() && a["grid"].isString();
        const auto* stepsArr = a["steps"].getArray();

        if (! hasGrid && stepsArr == nullptr)
            return refused ("give either grid (e.g. \"x...x...x...x...\") or steps (0-based step indices)");

        int activeCount = 0;
        bool anyChanged = false;

        if (hasGrid)
        {
            const auto gridText = a["grid"].toString();
            struct Cell { bool active = false; float velocity = 0.80f; };
            std::vector<Cell> cells;

            for (int i = 0; i < gridText.length(); ++i)
            {
                const auto ch = gridText[i];

                if (ch == '|')
                    continue;

                if (ch == 'X')
                    cells.push_back ({ true, torq::jlimit (0.05f, 1.0f, torq::jmax (baseVelocity, 0.95f)) });
                else if (ch == 'x' || ch == 'o' || ch == 'O' || ch == '1')
                    cells.push_back ({ true, baseVelocity });
                else if (ch == '.' || ch == '-' || ch == '_' || ch == ' ' || ch == '0')
                    cells.push_back ({ false, baseVelocity });
                else
                    return refused ("invalid grid character " + torq::String::charToString (ch).quoted() + ": use X (accent), x (hit), or . - _ space (off)");
            }

            if (cells.empty())
                return refused ("grid must contain at least one step");

            if ((int) cells.size() > totalSteps)
                return refused ("grid has " + torq::String ((int) cells.size()) + " steps, but pattern " + patName.quoted()
                                + " has " + torq::String (totalSteps) + " steps");

            for (int s = 0; s < (int) cells.size(); ++s)
            {
                if (cells[(size_t) s].active)
                    ++activeCount;

                if (SessionEdits::setPatternStep (state, *patId, trackId, s, cells[(size_t) s].active, pitch, cells[(size_t) s].velocity))
                    anyChanged = true;
            }

            if (! a["clear"].isVoid() && (bool) a["clear"])
                for (int s = (int) cells.size(); s < totalSteps; ++s)
                    if (SessionEdits::setPatternStep (state, *patId, trackId, s, false, pitch, baseVelocity))
                        anyChanged = true;
        }
        else
        {
            std::set<int> wanted;

            for (auto& item : *stepsArr)
            {
                if (! (item.isInt() || item.isInt64() || item.isDouble()) || ! torq::exactlyEqual ((double) (int) item, (double) item))
                    return refused ("each step must be a whole number from 0 to " + torq::String (totalSteps - 1));

                const auto s = (int) item;

                if (s < 0 || s >= totalSteps)
                    return refused ("step " + torq::String (s) + " is out of range (0 to " + torq::String (totalSteps - 1) + ")");

                wanted.insert (s);
            }

            const auto clearOthers = a["clear"].isVoid() ? true : (bool) a["clear"];

            if (clearOthers)
            {
                for (int s = 0; s < totalSteps; ++s)
                    if (wanted.count (s) == 0)
                        if (SessionEdits::setPatternStep (state, *patId, trackId, s, false, pitch, baseVelocity))
                            anyChanged = true;
            }

            for (int s : wanted)
            {
                ++activeCount;

                if (SessionEdits::setPatternStep (state, *patId, trackId, s, true, pitch, baseVelocity))
                    anyChanged = true;
            }
        }

        if (! anyChanged)
            return refused ("those steps on " + trackName.quoted() + " in pattern " + patName.quoted() + " are already set that way");

        auto result = done ("Set " + torq::String (activeCount) + (activeCount == 1 ? " step" : " steps") + " for " + trackName.quoted()
                            + " in pattern " + patName.quoted() + " (pitch " + torq::String (pitch) + ")");
        auto* o = result.getDynamicObject();
        o->setProperty ("pattern", patName);
        o->setProperty ("track", trackName);
        o->setProperty ("active_steps", activeCount);
        o->setProperty ("pitch", pitch);
        return result;
    }

    torq::var SessionTools::setPatternNotes (const torq::var& a)
    {
        torq::String error;
        const auto patId = patternOf (a["pattern"], error);

        if (! patId)
            return refused (error);

        const auto trackIndex = trackOf (a["track"], error);

        if (! trackIndex)
            return refused (error);

        const auto& t = state.tracks[(size_t) *trackIndex];

        if (! t.isInstrument || t.isControl() || t.isPattern)
            return refused (t.name.quoted() + " is not an instrument track: pattern notes target instrument tracks");

        const auto* notesArr = a["notes"].getArray();

        if (notesArr == nullptr || notesArr->size() > 4096)
            return refused ("notes must be an array of up to 4096 note objects ({pitch, start, length, velocity})");

        const auto* pat = state.findPattern (*patId);
        const auto patName = pat->name;
        const auto patLen = pat->lengthFrames (state.tempoMap());
        const auto trackId = t.id;
        const auto trackName = t.name;
        const auto clear = a["clear"].isVoid() ? true : (bool) a["clear"];

        std::vector<ClipNote> built;
        built.reserve ((size_t) notesArr->size());

        for (int i = 0; i < notesArr->size(); ++i)
        {
            const auto& n = (*notesArr)[i];
            const auto which = "note " + torq::String (i + 1) + ": ";
            int pitch = -1;

            if (n["pitch"].isInt() || n["pitch"].isInt64() || n["pitch"].isDouble())
            {
                const auto p = (int) n["pitch"];

                if (torq::exactlyEqual ((double) p, (double) n["pitch"]) && p >= 0 && p <= 127)
                    pitch = p;
            }
            else if (const auto parsed = Instrument::parsePitch (n["pitch"].toString()))
            {
                pitch = *parsed;
            }

            if (pitch < 0)
                return refused (which + "pitch must be 0 to 127 or a note name like C4");

            const auto noteStart = frameOf (n["start"]);
            const auto noteLength = frameOf (n["length"]);

            if (! noteStart || ! noteLength || *noteLength <= 0)
                return refused (which + "start and length must be seconds, length > 0");

            if (*noteStart >= patLen)
                return refused (which + "starts at " + seconds (*noteStart) + " s, past pattern length " + seconds (patLen) + " s");

            float vel = 100.0f / 127.0f;

            if (! n["velocity"].isVoid())
            {
                const auto v = (double) n["velocity"];

                if (! std::isfinite (v) || v <= 0.0 || v > 127.0)
                    return refused (which + "velocity must be 1 to 127 (or 0.05 to 1.0)");

                vel = (float) torq::jlimit (0.05, 1.0, v > 1.0 ? v / 127.0 : v);
            }

            ClipNote cn;
            cn.pitch = pitch;
            cn.start = *noteStart;
            cn.length = *noteLength;
            cn.velocity = vel;
            built.push_back (cn);
        }

        bool ok = false;

        if (clear)
        {
            std::vector<ControllerLane> lanes;

            if (const auto* existing = pat->findChannel (trackId))
                lanes = existing->lanes;

            ok = SessionEdits::setPatternChannelNotes (state, *patId, trackId, std::move (built), std::move (lanes));
        }
        else
        {
            ok = SessionEdits::mergePatternChannelNotes (state, *patId, trackId, built, {});
        }

        if (! ok)
            return refused ("pattern " + patName.quoted() + " channel " + trackName.quoted() + " already has those notes");

        const auto count = notesArr->size();
        auto result = done ((clear ? torq::String ("Set ") : torq::String ("Add ")) + torq::String (count)
                            + (count == 1 ? " note" : " notes") + " for " + trackName.quoted() + " in pattern " + patName.quoted());
        auto* o = result.getDynamicObject();
        o->setProperty ("pattern", patName);
        o->setProperty ("track", trackName);
        o->setProperty ("notes", count);
        return result;
    }

    torq::var SessionTools::placePattern (const torq::var& a)
    {
        torq::String error;
        const auto patId = patternOf (a["pattern"], error);

        if (! patId)
            return refused (error);

        int trackIndex = -1;

        if (! a["track"].isVoid() && a["track"].toString().trim().isNotEmpty())
        {
            const auto idx = trackOf (a["track"], error);

            if (! idx)
                return refused (error);

            if (! state.tracks[(size_t) *idx].takesPatternClips())
                return refused (state.tracks[(size_t) *idx].name.quoted() + " is not a pattern track: leave track out to use or create a pattern track automatically");

            trackIndex = *idx;
        }

        std::optional<torq::int64> position;

        if (! a["position"].isVoid())
        {
            position = frameOf (a["position"]);

            if (! position)
                return refused ("position must be a time in seconds, 0 or later");
        }
        else
        {
            position = barFrameOf (a["bar"], error);

            if (! position)
                return refused (error);
        }

        int repeats = 1;

        if (! a["repeats"].isVoid())
        {
            const auto& rv = a["repeats"];

            if (! (rv.isInt() || rv.isInt64() || rv.isDouble()) || ! torq::exactlyEqual ((double) (int) rv, (double) rv)
                || (int) rv < 1 || (int) rv > 256)
                return refused ("repeats must be a whole number from 1 to 256");

            repeats = (int) rv;
        }

        const auto patName = state.findPattern (*patId)->name;
        const auto clipId = SessionEdits::placePattern (state, *patId, trackIndex, *position, repeats);

        if (clipId == 0)
            return refused ("pattern " + patName.quoted() + " could not be placed");

        const auto where = state.findNoteClip (clipId);
        const auto placedTrackIdx = where ? where->first : -1;
        const auto placedTrackName = placedTrackIdx >= 0 ? state.tracks[(size_t) placedTrackIdx].name : torq::String ("Pattern Track");

        auto result = done ("Place pattern " + patName.quoted() + " on " + placedTrackName.quoted() + " at " + seconds (*position) + " s"
                            + (repeats > 1 ? " (" + torq::String (repeats) + " repeats)" : torq::String()));
        auto* o = result.getDynamicObject();
        o->setProperty ("clip", (int) clipId);
        o->setProperty ("pattern", patName);
        o->setProperty ("track", placedTrackIdx + 1);
        o->setProperty ("track_name", placedTrackName);
        o->setProperty ("repeats", repeats);
        return result;
    }

    torq::var SessionTools::clonePattern (const torq::var& a)
    {
        torq::String error;
        const auto patId = patternOf (a["pattern"], error);

        if (! patId)
            return refused (error);

        const auto srcName = state.findPattern (*patId)->name;
        const auto newName = a["name"].toString().trim();
        const auto newId = SessionEdits::clonePattern (state, *patId, newName);

        if (newId == 0)
            return refused ("pattern " + srcName.quoted() + " could not be cloned");

        const auto* cloned = state.findPattern (newId);
        auto result = done ("Clone pattern " + srcName.quoted() + " as " + cloned->name.quoted());
        auto* o = result.getDynamicObject();
        o->setProperty ("id", (int) cloned->id);
        o->setProperty ("name", cloned->name);
        return result;
    }

    torq::var SessionTools::splitPatternByChannel (const torq::var& a)
    {
        torq::String error;
        const auto patId = patternOf (a["pattern"], error);

        if (! patId)
            return refused (error);

        const auto srcName = state.findPattern (*patId)->name;
        const auto replacePlaced = (bool) a["replace_placed"];
        const auto ids = SessionEdits::splitPatternByChannel (state, *patId, replacePlaced);

        if (ids.empty())
            return refused ("pattern " + srcName.quoted() + " has no active channels to split");

        torq::Array<torq::var> created;

        for (auto id : ids)
            if (const auto* p = state.findPattern (id))
                created.add (object ({ { "id", (int) p->id }, { "name", p->name } }));

        auto result = done ("Split pattern " + srcName.quoted() + " into " + torq::String ((int) ids.size())
                            + (ids.size() == 1 ? " single-channel pattern" : " single-channel patterns")
                            + (replacePlaced ? " (replacing placed clips)" : ""));
        result.getDynamicObject()->setProperty ("patterns", created);
        return result;
    }

    //==============================================================================
    // 3D Spatial & ADM BWF tools
    torq::var SessionTools::setSpatialMode (const torq::var& a)
    {
        if (a["enabled"].isVoid())
            return refused ("give enabled (true or false)");

        const auto enabled = (bool) a["enabled"];
        std::optional<SpatialMonitorMode> monitor;

        if (! a["monitor"].isVoid() && a["monitor"].toString().trim().isNotEmpty())
        {
            monitor = spatialMonitorModeNamed (a["monitor"].toString());

            if (! monitor)
                return refused ("monitor must be stereo, binaural, 5.1, 5.1.4, 7.1, 7.1.2, 7.1.4, or 9.1.6");
        }

        bool changedAny = false;

        if (SessionEdits::setSpatial (state, enabled))
            changedAny = true;

        if (monitor && SessionEdits::setSpatialMonitor (state, *monitor))
            changedAny = true;

        if (! changedAny)
            return refused ("3D spatial mode is already set that way");

        const auto monName = spatialMonitorModeName (state.spatialMonitor);
        auto result = done (torq::String (enabled ? "Enable" : "Disable") + " 3D Spatial mode"
                            + (monitor || enabled ? " (monitor: " + monName + ")" : torq::String()));
        auto* o = result.getDynamicObject();
        o->setProperty ("spatial", state.spatial);
        o->setProperty ("monitor", monName);
        return result;
    }

    torq::var SessionTools::setTrackSpatial (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];

        if (t.isMaster || t.isControl() || t.isPattern)
            return refused (t.name.quoted() + " has no 3D spatial position (master, folder, VCA and pattern tracks do not pan in 3D)");

        const auto trackId = t.id;
        const auto trackName = t.name;

        std::optional<SpatialRole> role;
        std::optional<BinauralMode> binaural;
        std::optional<bool> stereoObject;
        auto pan = t.surroundPan;
        bool panTouched = false;
        torq::StringArray what;

        if (! a["role"].isVoid() && a["role"].toString().trim().isNotEmpty())
        {
            role = spatialRoleNamed (a["role"].toString());

            if (! role)
                return refused ("role must be \"bed\" or \"object\"");

            if (t.isBus && *role == SpatialRole::object)
                return refused ("a bus routes into the 7.1.2 spatial bed and cannot be an object");

            what.add ("role " + spatialRoleName (*role).toLowerCase());
        }

        if (! a["binaural"].isVoid() && a["binaural"].toString().trim().isNotEmpty())
        {
            binaural = binauralModeNamed (a["binaural"].toString());

            if (! binaural)
                return refused ("binaural must be off, near, mid, or far");

            what.add ("binaural " + binauralModeName (*binaural).toLowerCase());
        }

        if (! a["stereo_object"].isVoid())
        {
            stereoObject = (bool) a["stereo_object"];
            what.add (*stereoObject ? "stereo object" : "mono object");
        }

        const auto readFinite = [&] (const char* key, double lo, double hi, float& dest, const char* label) -> torq::String
        {
            if (a[key].isVoid())
                return {};

            const auto& v = a[key];

            if (! (v.isDouble() || v.isInt() || v.isInt64()))
                return torq::String (key) + " must be a number from " + torq::String (lo, 1) + " to " + torq::String (hi, 1);

            const auto num = (double) v;

            if (! std::isfinite (num) || num < lo || num > hi)
                return torq::String (key) + " must be from " + torq::String (lo, 1) + " to " + torq::String (hi, 1);

            dest = (float) num;
            panTouched = true;
            what.add (torq::String (label) + " " + torq::String (round2 (num)));
            return {};
        };

        if (const auto err = readFinite ("x", -1.0, 1.0, pan.x, "x"); err.isNotEmpty()) return refused (err);
        if (const auto err = readFinite ("y", -1.0, 1.0, pan.y, "y"); err.isNotEmpty()) return refused (err);
        if (const auto err = readFinite ("z", -1.0, 1.0, pan.z, "z"); err.isNotEmpty()) return refused (err);
        if (const auto err = readFinite ("width", 0.0, 1.0, pan.width, "width"); err.isNotEmpty()) return refused (err);
        if (const auto err = readFinite ("size", 0.0, 1.0, pan.size, "size"); err.isNotEmpty()) return refused (err);

        if (! a["lfe_db"].isVoid())
        {
            const auto& lv = a["lfe_db"];

            if (lv.isString() && lv.toString().trim().equalsIgnoreCase ("off"))
            {
                pan.lfeDb = SurroundPan::lfeOff;
                panTouched = true;
                what.add ("LFE off");
            }
            else if (lv.isDouble() || lv.isInt() || lv.isInt64())
            {
                const auto num = (double) lv;

                if (! std::isfinite (num) || num > SurroundPan::maxLfeDb)
                    return refused ("lfe_db must be -60 to +10 dB (or \"off\")");

                pan.lfeDb = num < -60.0 ? SurroundPan::lfeOff : (float) num;
                panTouched = true;
                what.add (pan.lfeDb <= -60.0f ? torq::String ("LFE off") : "LFE " + torq::String (round1 (num)) + " dB");
            }
            else
            {
                return refused ("lfe_db must be a number (-60 to +10) or \"off\"");
            }
        }

        if (! a["cartesian"].isVoid())
        {
            pan.cartesian = (bool) a["cartesian"];
            panTouched = true;
            what.add (pan.cartesian ? "cartesian" : "polar");
        }

        if (what.isEmpty())
            return refused ("give at least one spatial setting (role, x, y, z, width, size, lfe_db, binaural, stereo_object, or cartesian)");

        bool changedAny = false;

        if (role && SessionEdits::setTrackSpatialRole (state, trackId, *role))
            changedAny = true;

        if (binaural && SessionEdits::setTrackBinauralMode (state, trackId, *binaural))
            changedAny = true;

        if (stereoObject && SessionEdits::setTrackSpatialObjectStereo (state, trackId, *stereoObject))
            changedAny = true;

        if (panTouched && SessionEdits::setSurroundPan (state, trackId, pan))
            changedAny = true;

        if (! changedAny)
            return refused (trackName.quoted() + " already has those spatial settings");

        return done ("Set 3D spatial on " + trackName.quoted() + ": " + what.joinIntoString (", "));
    }

    //==============================================================================
    // Ducking & Sidechain routing tools
    torq::var SessionTools::setDucking (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];

        if (t.isBus || t.isControl() || t.isPattern)
            return refused ("ducking applies to audio or instrument tracks (not buses, folders, VCAs or pattern tracks)");

        const auto trackId = t.id;
        const auto trackName = t.name;
        const auto keyText = a["key_track"].toString().trim();
        const auto turnOff = (bool) a["off"] || keyText.equalsIgnoreCase ("none") || keyText.equalsIgnoreCase ("off");

        if (turnOff)
        {
            auto d = t.ducking;
            d.keyTrackId = 0;

            if (! SessionEdits::setDucking (state, trackId, d))
                return refused (trackName.quoted() + " has no ducking enabled");

            return done ("Turn off ducking on " + trackName.quoted());
        }

        auto d = t.ducking;

        if (! a["key_track"].isVoid() && keyText.isNotEmpty())
        {
            const auto keyIdx = trackOf (a["key_track"], error);

            if (! keyIdx)
                return refused (error);

            const auto& kt = state.tracks[(size_t) *keyIdx];

            if (kt.isBus || kt.isControl() || kt.isPattern)
                return refused ("ducking key_track must be an audio or instrument track, not " + kt.name.quoted());

            if (kt.id == trackId)
                return refused (trackName.quoted() + " cannot duck under itself");

            d.keyTrackId = kt.id;
        }
        else if (! d.isOn())
        {
            return refused ("give key_track (the track that triggers ducking), or off: true to disable ducking");
        }

        const auto setParam = [&] (const char* name, float lo, float hi, float& target) -> torq::String
        {
            if (a[name].isVoid())
                return {};

            const auto& v = a[name];

            if (! (v.isDouble() || v.isInt() || v.isInt64()))
                return torq::String (name) + " must be a number";

            const auto num = (double) v;

            if (! std::isfinite (num) || num < lo || num > hi)
                return torq::String (name) + " must be from " + torq::String (lo, 1) + " to " + torq::String (hi, 1);

            target = (float) num;
            return {};
        };

        if (const auto err = setParam ("amount_db", -60.0f, -1.0f, d.amountDb); err.isNotEmpty()) return refused (err);
        if (const auto err = setParam ("threshold_db", -80.0f, 0.0f, d.thresholdDb); err.isNotEmpty()) return refused (err);
        if (const auto err = setParam ("attack_ms", 1.0f, 500.0f, d.attackMs); err.isNotEmpty()) return refused (err);
        if (const auto err = setParam ("release_ms", 10.0f, 5000.0f, d.releaseMs); err.isNotEmpty()) return refused (err);

        if (! SessionEdits::setDucking (state, trackId, d))
            return refused ("ducking could not be set (it may create a feedback loop between keys, or is already set that way)");

        return done ("Duck " + trackName.quoted() + " under " + nameOf (d.keyTrackId).quoted() + " by " + torq::String (d.amountDb, 1)
                     + " dB (threshold " + torq::String (d.thresholdDb, 1) + " dB, attack " + torq::String (d.attackMs, 0)
                     + " ms, release " + torq::String (d.releaseMs, 0) + " ms)");
    }

    torq::var SessionTools::setSidechain (const torq::var& a)
    {
        torq::String error;
        const auto index = trackOf (a["track"], error);

        if (! index)
            return refused (error);

        const auto& t = state.tracks[(size_t) *index];

        if (const auto refusal = chainRefusal (t); refusal.isNotEmpty())
            return refused (refusal);

        const auto slot = effectOf (t.id, a["effect"], error);

        if (! slot)
            return refused (error);

        const auto s = viewOf (t.id)[*slot];

        if (s.instrument)
            return refused ("an instrument slot does not take an effect sidechain");

        const auto trackId = t.id;
        const auto trackName = t.name;
        const auto keyText = a["key_track"].toString().trim();
        const auto turnOff = (bool) a["off"] || keyText.equalsIgnoreCase ("none") || keyText.equalsIgnoreCase ("off");

        if (turnOff)
        {
            if (! SessionEdits::setSidechain (state, trackId, s.slotId, 0))
                return refused (s.plugin.name + " on " + trackName.quoted() + " has no sidechain connected");

            auto result = done ("Disconnect sidechain from " + s.plugin.name + " on " + trackName.quoted());
            result.getDynamicObject()->setProperty ("slot_id", (torq::int64) s.slotId);
            return result;
        }

        if (a["key_track"].isVoid() || keyText.isEmpty())
            return refused ("give key_track (the track feeding the sidechain), or off: true to disconnect");

        const auto keyIdx = trackOf (a["key_track"], error);

        if (! keyIdx)
            return refused (error);

        const auto& kt = state.tracks[(size_t) *keyIdx];

        if (kt.isBus || kt.isControl() || kt.isPattern)
            return refused ("sidechain key_track must be an audio or instrument track, not " + kt.name.quoted());

        if (kt.id == trackId)
            return refused (trackName.quoted() + " cannot sidechain from itself");

        const auto keyName = kt.name;

        if (! SessionEdits::setSidechain (state, trackId, s.slotId, kt.id))
            return refused ("sidechain could not be set (it may create a feedback loop between keys, or is already connected to " + keyName.quoted() + ")");

        auto result = done ("Feed " + keyName.quoted() + " into sidechain of " + s.plugin.name + " on " + trackName.quoted());
        result.getDynamicObject()->setProperty ("slot_id", (torq::int64) s.slotId);
        return result;
    }

    //==============================================================================
    // Offline session mix measurement & two-track spectral masking clash report
    torq::var SessionTools::measureSessionRange (const torq::var& a)
    {
        const auto sessionLen = state.getLength();

        if (sessionLen <= 0)
            return refused ("the session has no clips to measure");

        const auto sr = state.sampleRate > 0.0 ? state.sampleRate : 48000.0;
        const auto maxSpanFrames = (torq::int64) std::llround (30.0 * sr);
        const auto defaultSpanFrames = (torq::int64) std::llround (15.0 * sr);

        torq::int64 startFrame = 0;

        if (! a["start"].isVoid())
        {
            const auto f = frameOf (a["start"]);

            if (! f)
                return refused ("start must be a time in seconds, 0 or later");

            startFrame = *f;
        }

        if (startFrame >= sessionLen)
            return refused ("start (" + seconds (startFrame) + " s) is at or past the end of the session (" + seconds (sessionLen) + " s)");

        torq::int64 endFrame = torq::jmin (sessionLen, startFrame + defaultSpanFrames);
        bool capped = false;

        if (! a["end"].isVoid())
        {
            const auto f = frameOf (a["end"]);

            if (! f)
                return refused ("end must be a time in seconds");

            endFrame = *f;

            if (endFrame <= startFrame)
                return refused ("end must be after start");

            if (endFrame - startFrame > maxSpanFrames)
            {
                endFrame = startFrame + maxSpanFrames;
                capped = true;
            }
        }
        else if (endFrame - startFrame > maxSpanFrames)
        {
            endFrame = startFrame + maxSpanFrames;
            capped = true;
        }

        // Validate optional compare_tracks before rendering.
        std::optional<std::pair<int, int>> comparePair;

        if (! a["compare_tracks"].isVoid())
        {
            const auto* pairArr = a["compare_tracks"].getArray();

            if (pairArr == nullptr || pairArr->size() != 2)
                return refused ("compare_tracks must be a 2-element array of track numbers or names");

            torq::String error;
            const auto idxA = trackOf ((*pairArr)[0], error);

            if (! idxA)
                return refused (error);

            const auto idxB = trackOf ((*pairArr)[1], error);

            if (! idxB)
                return refused (error);

            for (int ti : { *idxA, *idxB })
            {
                const auto& tr = state.tracks[(size_t) ti];

                if (tr.isControl() || tr.isMaster || tr.isPattern)
                    return refused (tr.name.quoted() + " cannot be compared spectrally (choose audio tracks, instrument tracks or buses)");
            }

            comparePair = { *idxA, *idxB };
        }

        const auto totalFrames = (int) (endFrame - startFrame);
        constexpr int blockSize = 1024;

        // 1. Render master mix offline.
        const auto masterCh = torq::jmax (2, state.masterChannels());
        torq::AudioBuffer<float> masterBuf (masterCh, totalFrames);
        masterBuf.clear();

        {
            SessionMixer::Buffers buffers;
            buffers.reserve (blockSize);
            buffers.surroundChannel = 2;
            buffers.interfaceChannel = -1;

            for (int doneFrames = 0; doneFrames < totalFrames; doneFrames += blockSize)
            {
                const auto count = torq::jmin (blockSize, totalFrames - doneFrames);
                SessionMixer::render (state, startFrame + doneFrames, masterBuf, doneFrames, count, buffers, nullptr);
            }
        }

        const auto loud = Loudness::measure (masterBuf, sr, state.masterLayout());

        auto computePeakAndRms = [] (const torq::AudioBuffer<float>& buf) -> std::pair<double, double>
        {
            double peak = 0.0;
            double sumSq = 0.0;
            const int chs = buf.getNumChannels();
            const int n = buf.getNumSamples();

            for (int c = 0; c < chs; ++c)
            {
                const auto* p = buf.getReadPointer (c);

                for (int i = 0; i < n; ++i)
                {
                    const auto v = (double) p[i];
                    peak = torq::jmax (peak, std::abs (v));
                    sumSq += v * v;
                }
            }

            const auto rms = (chs > 0 && n > 0) ? std::sqrt (sumSq / (double) (chs * n)) : 0.0;
            const auto peakDb = peak > 1.0e-15 ? 20.0 * std::log10 (peak) : -HUGE_VAL;
            const auto rmsDb = rms > 1.0e-15 ? 20.0 * std::log10 (rms) : -HUGE_VAL;
            return { peakDb, rmsDb };
        };

        const auto [masterPeakDb, masterRmsDb] = computePeakAndRms (masterBuf);
        const auto crestDb = (std::isfinite (masterPeakDb) && std::isfinite (masterRmsDb)) ? (masterPeakDb - masterRmsDb) : 0.0;
        const auto correlation = masterBuf.getNumChannels() >= 2
                                     ? (double) Analysis::correlation (masterBuf.getReadPointer (0), masterBuf.getReadPointer (1), totalFrames)
                                     : 1.0;

        // Helper: render one track or bus isolated to stereo over [startFrame, endFrame).
        auto renderTrackStereo = [&] (int trackIndex, torq::AudioBuffer<float>& outBuf)
        {
            outBuf.setSize (2, totalFrames, false, false, true);
            outBuf.clear();
            const auto& src = state.tracks[(size_t) trackIndex];

            SessionState soloState;
            soloState.sampleRate = sr;
            soloState.tempo = state.tempo;
            soloState.beatsPerBar = state.beatsPerBar;
            soloState.tempoChanges = state.tempoChanges;
            soloState.layerClips = state.layerClips;
            soloState.spatial = false;
            soloState.surround = false;
            soloState.sevenOne = false;

            if (src.isBus)
            {
                soloState = state;
                soloState.spatial = false;
                soloState.surround = false;
                soloState.sevenOne = false;

                for (auto& tr : soloState.tracks)
                {
                    tr.solo = (tr.id == src.id);
                    if (tr.id == src.id)
                        tr.mute = false;
                }
            }
            else
            {
                auto copy = src;
                const auto fGain = state.folderGain (src);
                const auto* vca = state.vcaOf (src);
                const auto extraDb = (fGain > 1.0e-6f ? torq::Decibels::gainToDecibels (fGain) : -60.0f)
                                     + (vca != nullptr ? vca->gainDb : 0.0f);
                copy.gainDb = torq::jlimit (-60.0f, 24.0f, copy.gainDb + extraDb);
                copy.folderId = 0;
                copy.vcaId = 0;
                copy.outputBusId = 0;
                copy.deviceOutput = -1;
                copy.sends.clear();
                copy.ducking.keyTrackId = 0;
                copy.mute = false;
                copy.solo = false;
                copy.fiveOne = false;
                copy.sevenOne = false;
                soloState.tracks.push_back (std::move (copy));
            }

            SessionMixer::Buffers tBufs;
            tBufs.reserve (blockSize);
            tBufs.surroundChannel = -1;
            tBufs.interfaceChannel = -1;

            for (int doneFrames = 0; doneFrames < totalFrames; doneFrames += blockSize)
            {
                const auto count = torq::jmin (blockSize, totalFrames - doneFrames);
                SessionMixer::render (soloState, startFrame + doneFrames, outBuf, doneFrames, count, tBufs, nullptr);
            }
        };

        // 2. Per-track peak & RMS (bounded to first 32 active non-muted audio/frozen tracks).
        const auto anySoloActive = state.anySolo();
        torq::Array<torq::var> trackLevels;
        torq::AudioBuffer<float> trackBuf;
        int measuredTracks = 0;
        constexpr int maxMeasuredTracks = 32;

        for (size_t i = 0; i < state.tracks.size() && measuredTracks < maxMeasuredTracks; ++i)
        {
            const auto& t = state.tracks[i];

            if (t.isControl() || t.isMaster || t.isPattern || t.isBus)
                continue;

            if (state.isMuted (t) || (anySoloActive && ! state.isSoloed (t) && ! state.isSoloSafe (t)))
                continue;

            const auto hasAudioOverlap = t.isFrozen() || std::any_of (t.clips.begin(), t.clips.end(), [&] (const SessionClip& c)
            {
                return ! c.muted && c.position < endFrame && c.getEnd() > startFrame;
            });

            if (! hasAudioOverlap)
                continue;

            renderTrackStereo ((int) i, trackBuf);
            const auto [tPeakDb, tRmsDb] = computePeakAndRms (trackBuf);
            trackLevels.add (object ({ { "number", (int) i + 1 }, { "name", t.name },
                                       { "peak_dbfs", decibelsVar (tPeakDb) },
                                       { "rms_dbfs", decibelsVar (tRmsDb) } }));
            ++measuredTracks;
        }

        auto result = object ({
            { "ok", true },
            { "start", round3 ((double) startFrame / sr) },
            { "end", round3 ((double) endFrame / sr) },
            { "duration_s", round3 ((double) totalFrames / sr) },
            { "channels", masterCh },
            { "integrated_lufs", decibelsVar (loud.integrated) },
            { "loudness_range_lu", round2 (loud.range) },
            { "true_peak_dbtp", decibelsVar (loud.truePeak) },
            { "sample_peak_dbfs", decibelsVar (std::isfinite (loud.samplePeak) ? loud.samplePeak : masterPeakDb) },
            { "rms_dbfs", decibelsVar (masterRmsDb) },
            { "crest_factor_db", round2 (crestDb) },
            { "stereo_correlation", round3 (correlation) },
            { "tracks", trackLevels }
        });

        auto* outObj = result.getDynamicObject();

        if (capped)
            outObj->setProperty ("capped", true);

        // 3. Optional two-track 5-band spectral masking comparison using tq::Fft.
        if (comparePair)
        {
            torq::AudioBuffer<float> bufA, bufB;
            renderTrackStereo (comparePair->first, bufA);
            renderTrackStereo (comparePair->second, bufB);

            constexpr int fftOrder = 12;
            constexpr int fftSize = 1 << fftOrder;   // 4096
            constexpr int hopSize = fftSize / 2;     // 2048
            constexpr int numBins = fftSize / 2 + 1;
            constexpr int numBands = 5;

            struct BandDef { const char* name; const char* range; double loHz; double hiHz; };
            static constexpr std::array<BandDef, numBands> bandDefs {{
                { "sub",     "20-80",      20.0,    80.0 },
                { "low",     "80-250",     80.0,   250.0 },
                { "low_mid", "250-800",   250.0,   800.0 },
                { "mid",     "800-3000",  800.0,  3000.0 },
                { "high",    "3000-16000", 3000.0, 16000.0 }
            }};

            tq::Fft fft (fftOrder);
            tq::Window window ((size_t) fftSize, tq::WindowMethod::hann, false);

            // Compute window sum-of-squares for Parseval-consistent RMS band power.
            std::vector<float> winProbe ((size_t) fftSize, 1.0f);
            window.multiplyWithWindowingTable (winProbe.data(), (size_t) fftSize);
            double winSumSq = 0.0;

            for (float w : winProbe)
                winSumSq += (double) w * (double) w;

            const double binPowerScale = 2.0 / torq::jmax (1.0, (double) fftSize * winSumSq);

            std::array<double, numBands> totalPowA {}, totalPowB {}, sumMinPow {};
            std::vector<float> workA ((size_t) fftSize * 2, 0.0f);
            std::vector<float> workB ((size_t) fftSize * 2, 0.0f);

            const auto* aL = bufA.getReadPointer (0);
            const auto* aR = bufA.getNumChannels() > 1 ? bufA.getReadPointer (1) : aL;
            const auto* bL = bufB.getReadPointer (0);
            const auto* bR = bufB.getNumChannels() > 1 ? bufB.getReadPointer (1) : bL;

            const int numFramesFft = torq::jmax (1, (totalFrames - fftSize) / hopSize + 1);

            for (int f = 0; f < numFramesFft; ++f)
            {
                const int offset = f * hopSize;
                std::fill (workA.begin(), workA.end(), 0.0f);
                std::fill (workB.begin(), workB.end(), 0.0f);

                const int copyN = torq::jmin (fftSize, totalFrames - offset);

                for (int i = 0; i < copyN; ++i)
                {
                    workA[(size_t) i] = 0.5f * (aL[offset + i] + aR[offset + i]);
                    workB[(size_t) i] = 0.5f * (bL[offset + i] + bR[offset + i]);
                }

                window.multiplyWithWindowingTable (workA.data(), (size_t) fftSize);
                window.multiplyWithWindowingTable (workB.data(), (size_t) fftSize);
                fft.performFrequencyOnlyForwardTransform (workA.data(), true);
                fft.performFrequencyOnlyForwardTransform (workB.data(), true);

                std::array<double, numBands> framePowA {}, framePowB {};

                for (int bin = 1; bin < numBins; ++bin)
                {
                    const double hz = (double) bin * sr / (double) fftSize;

                    for (int b = 0; b < numBands; ++b)
                    {
                        if (hz >= bandDefs[(size_t) b].loHz && hz < bandDefs[(size_t) b].hiHz)
                        {
                            const double mA = (double) workA[(size_t) bin];
                            const double mB = (double) workB[(size_t) bin];
                            framePowA[(size_t) b] += mA * mA * binPowerScale;
                            framePowB[(size_t) b] += mB * mB * binPowerScale;
                            break;
                        }
                    }
                }

                for (int b = 0; b < numBands; ++b)
                {
                    totalPowA[(size_t) b] += framePowA[(size_t) b];
                    totalPowB[(size_t) b] += framePowB[(size_t) b];
                    sumMinPow[(size_t) b] += torq::jmin (framePowA[(size_t) b], framePowB[(size_t) b]);
                }
            }

            torq::Array<torq::var> bandsOut;
            double weightedOverlapSum = 0.0;
            double weightSum = 0.0;
            double worstScore = -1.0;
            torq::String worstBand;

            for (int b = 0; b < numBands; ++b)
            {
                const double meanA = totalPowA[(size_t) b] / (double) numFramesFft;
                const double meanB = totalPowB[(size_t) b] / (double) numFramesFft;
                const double dbA = meanA > 1.0e-15 ? 10.0 * std::log10 (meanA) : -HUGE_VAL;
                const double dbB = meanB > 1.0e-15 ? 10.0 * std::log10 (meanB) : -HUGE_VAL;

                double overlap = 0.0;

                if (meanA > 1.0e-15 && meanB > 1.0e-15)
                {
                    const double balance = 2.0 * std::sqrt (meanA * meanB) / (meanA + meanB);
                    const double minDb = torq::jmin (dbA, dbB);
                    const double audibility = torq::jlimit (0.0, 1.0, (minDb - (-60.0)) / 30.0);
                    const double minTotal = torq::jmin (totalPowA[(size_t) b], totalPowB[(size_t) b]);
                    const double coincidence = minTotal > 1.0e-15 ? torq::jlimit (0.0, 1.0, sumMinPow[(size_t) b] / minTotal) : 0.0;
                    overlap = torq::jlimit (0.0, 1.0, balance * audibility * coincidence);
                }

                const double bandEnergy = meanA + meanB;
                weightedOverlapSum += overlap * bandEnergy;
                weightSum += bandEnergy;

                if (overlap > worstScore)
                {
                    worstScore = overlap;
                    worstBand = bandDefs[(size_t) b].name;
                }

                bandsOut.add (object ({ { "band", bandDefs[(size_t) b].name },
                                        { "range_hz", bandDefs[(size_t) b].range },
                                        { "track_a_dbfs", decibelsVar (dbA) },
                                        { "track_b_dbfs", decibelsVar (dbB) },
                                        { "overlap", round3 (overlap) } }));
            }

            const double overallOverlap = weightSum > 1.0e-15 ? (weightedOverlapSum / weightSum) : 0.0;
            torq::Array<torq::var> pairNames;
            pairNames.add (state.tracks[(size_t) comparePair->first].name);
            pairNames.add (state.tracks[(size_t) comparePair->second].name);

            outObj->setProperty ("masking", object ({
                { "tracks", pairNames },
                { "overall_overlap", round3 (overallOverlap) },
                { "worst_band", worstScore > 0.0 ? torq::var (worstBand) : torq::var ("none") },
                { "bands", bandsOut }
            }));
        }

        outObj->setProperty ("note", "Offline render reflects clips, gains, fades, pans, envelopes, buses, and ducking; live track plug-in chains are not instantiated during measurement.");
        return result;
    }
}
