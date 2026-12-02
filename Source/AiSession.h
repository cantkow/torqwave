#pragma once

#include <torq/TorqHeader.h>
#include "Session.h"
#include "AiLibrary.h"

namespace SignalConsole { struct Patch; }
namespace WaveTables { struct Sampled; }

/** Experimental: the tools a language model works a multitrack session with, on a working copy
    of its state. Look tools read the copy; change tools edit it through SessionEdits, as the
    multitrack view's own commands do, and add a step to the plan. Nothing reaches the session
    until the plan is applied (by the caller, as one undo step: Session::apply).

    This first set covers the session's layout and mix: tracks, buses and folders, their volume,
    pan, mute, solo, outputs and sends; clips' places, trims, splits, gains, fades and own effects; markers
    and regions; the tempo; note clips with their notes; a track's volume and pan automation;
    and an instrument track's instrument.
    An instrument lives outside the state (in the track's chain, TrackEffects), so choosing one
    is planned as a load for the caller to make once the plan is applied (getInstrumentLoads).
    A track's chain of effects is planned the same way: added, removed, reordered, switched off
    and set (getChainChanges), for the caller to make once the plan is applied, outside its undo
    step. The chain the plan starts from is given as it stands (Chains), with each plug-in's
    parameters read beforehand, as the tools run away from the message thread. Automation of an
    effect's or instrument's parameters is in the state, so in the undo step. Bouncing and
    freezing render through the plug-ins, so they too are planned (getRenders), each its own
    undo step after the plan's; unfreezing is a change to the state.

    Since 0.20.0 the tools also reach what ships with Torqwave and what the user saved (Library):
    the built-in instruments' factory sounds, by name, category and a search word; the factory
    sequences and kits, found by their facets and put into the copy by the code a drop from the
    Sequence Library runs (SequenceFile::place, SequenceKit::place), the voices they bring being
    loaded by the caller once the plan is applied (getVoiceLoads), outside its undo step; and
    the saved drum maps, a track's map and a clip's notes moved to it or back, all in the state. */
namespace Ai
{
    class SessionTools
    {
    public:
        /** Provisional slot IDs assigned to effects newly added within a plan, so
            list_effect_parameters, set_track_effect, set_automation, and set_sidechain
            can target them in the same turn and applyChainChange can remap them to live
            TrackEffects slot IDs once loaded. */
        static constexpr torq::uint32 provisionalSlotBase = 0x80000000u;

        static bool isProvisionalSlot (torq::uint32 slotId) noexcept { return slotId >= provisionalSlotBase; }

        /** An instrument plug-in by its id or name, or nothing with the reason in error. */
        using FindInstrument = std::function<std::optional<torq::PluginDescription> (const torq::String&, torq::String& error)>;

        /** The presets saved for an instrument (InstrumentPresets). */
        using PresetsOf = std::function<torq::StringArray (const torq::PluginDescription&)>;

        /** A plug-in's parameter as the plan starts: its ID (TrackEffects::parametersById), its
            name, its value (0 to 1) and how that reads, how its lowest and highest values read,
            and for one with few steps what each step reads (in order, from 0 to 1). */
        struct Parameter
        {
            torq::String id, name, text, lowest, highest;
            float value = 0.0f;
            torq::StringArray choices;
        };

        /** A plug-in in a track's chain as the plan starts, by its slot's id (TrackEffects). */
        struct Effect
        {
            torq::uint32 slotId = 0;
            torq::PluginDescription plugin;
            bool instrument = false, bypassed = false;
            std::vector<Parameter> parameters;

            // For Torqwave Sampler: what it holds, in a line (its zones or slices and their files),
            // and how many zones that is.
            torq::String about;
            int zones = 0;
        };

        /** Each track's chain in order, its instrument first, by track id. */
        using Chains = std::map<torq::uint32, std::vector<Effect>>;

        /** steps: the plan, which change tools add their lines to. instruments: the instrument on
            each instrument track that has one, by track id. */
        SessionTools (SessionState, torq::String sessionName, torq::StringArray& steps,
                      std::map<torq::uint32, torq::PluginDescription> instruments = {}, FindInstrument findInstrument = nullptr,
                      PresetsOf presetsOf = nullptr, Chains chains = {}, FindInstrument findEffect = nullptr);

        /** The factory sounds, sequences and kits and the drum maps the tools can reach; without
            one they know of none. */
        void setLibrary (Library l)                         { library = std::move (l); }

        /** The tools, as entries for the Chat Completions "tools" array. */
        static torq::Array<torq::var> toolDefinitions();

        /** What the model is told about sessions, added to the system message. */
        static torq::String instructions();

        /** Runs the tool when it is one of these and returns its result; nothing when it isn't.
            A bad call comes back as {"ok": false, "error": ...} for the model to correct. */
        std::optional<torq::var> run (const torq::String& tool, const torq::var& args);

        const SessionState& getState() const noexcept     { return state; }
        bool changed() const noexcept                       { return edited; }

        /** An instrument to load onto a track once the plan is applied, with a saved preset or
            none; or, with onlyPreset, a preset for the instrument the track already plays. */
        struct InstrumentLoad
        {
            torq::uint32 trackId = 0;
            torq::PluginDescription plugin;
            torq::String preset;
            bool factory = false;       // the preset is one of the instrument's factory sounds (FactorySounds::stateOf), not one saved
            bool onlyPreset = false;
            torq::String step;          // its line in the plan, taken out again if a later call replaces it
            bool replace = false;       // true when replacing an existing instrument on the track
        };

        /** The loads the plan makes, for tracks still in it (a track added and then removed in
            the same plan loads nothing). */
        std::vector<InstrumentLoad> getInstrumentLoads() const;

        /** The voice a factory sequence or a kit's part brought for the new track it made: the
            chain to load onto it (a track's EFFECTS, as SequenceFile::place gives it) once the
            plan is applied, as a drop loads it. */
        struct VoiceLoad
        {
            torq::uint32 trackId = 0;
            std::shared_ptr<torq::XmlElement> effects;
            torq::String instrument;    // the instrument's name, or empty when the chain has none
        };

        /** The voices the plan loads, for tracks still in it. */
        std::vector<VoiceLoad> getVoiceLoads() const;

        /** A parameter to set: to a value from 0 to 1, or else to the text given, as the plug-in reads it. */
        struct Setting
        {
            torq::String parameterId;
            std::optional<float> value;
            torq::String text;
        };

        /** A plug-in in a chain as the plan leaves it: one there now by its slot's id, or
            (slotId == 0 or >= provisionalSlotBase) one to add. */
        struct Slot
        {
            torq::uint32 slotId = 0;
            torq::PluginDescription plugin;
            bool instrument = false, bypassed = false;
            std::vector<Setting> settings;
        };

        /** A track's whole chain as the plan leaves it, in order: slots there now and left out go,
            new ones are added, and all are put in this order (the instrument stays first), then
            switched on or off and set. */
        struct ChainChange
        {
            torq::uint32 trackId = 0;
            std::vector<Slot> chain;
        };

        /** The chains the plan changes, for tracks still in it. */
        std::vector<ChainChange> getChainChanges() const;

        /** A track to freeze, or to bounce over a range (the whole track, from 0 to its last
            clip's end, when it is empty), once the plan is applied, in the plan's order. */
        struct Render
        {
            torq::uint32 trackId = 0;
            bool freeze = false;
            torq::Range<torq::int64> range;
        };

        std::vector<Render> getRenders() const;

        /** A change to the Torqwave Synth an instrument track already plays, made once the plan is
            applied (not part of its undo step), as a preset is loaded: the patch Decrypt found
            for a clip (patch), or one oscillator given a Sampled table made from a clip
            (oscillator, from 0, and table). */
        struct SynthChange
        {
            torq::uint32 trackId = 0;
            std::shared_ptr<const SignalConsole::Patch> patch;
            int oscillator = -1;
            std::shared_ptr<const WaveTables::Sampled> table;
            torq::String step;

            // Any other change to the track's instrument (set_sampler's, to a Torqwave Sampler): given
            // the instrument, false when it can't be made. With one, patch and table are not used.
            std::function<bool (torq::AudioPluginInstance&)> apply;
        };

        /** The synth changes the plan makes, in order, for tracks still in it. */
        std::vector<SynthChange> getSynthChanges() const;

        /** Asked during a long search (Decrypt); true stops it. */
        std::function<bool()> shouldStop;

    private:
        torq::var getSession();
        torq::var listClips (const torq::var&);

        torq::var addTrack (const torq::var&);
        torq::var setTrack (const torq::var&);
        torq::var removeTrack (const torq::var&);
        torq::var moveTrack (const torq::var&);
        torq::var setFolder (const torq::var&);
        torq::var setOutput (const torq::var&);
        torq::var setSend (const torq::var&);
        torq::var moveClip (const torq::var&);
        torq::var trimClip (const torq::var&);
        torq::var splitClip (const torq::var&);
        torq::var compTakes (const torq::var&);
        torq::var setClipEffects (const torq::var&);
        torq::var addSection (const torq::var&);
        torq::var moveSection (const torq::var&);
        torq::var deleteSection (const torq::var&);
        torq::var changeSectionBars (const torq::var&);
        torq::var setArrangement (const torq::var&);
        std::optional<torq::uint32> sectionOf (const torq::var& which, torq::String& error) const;
        torq::var setClip (const torq::var&);
        torq::var removeClip (const torq::var&);
        torq::var addMarker (const torq::var&);
        torq::var setTempo (const torq::var&);
        torq::var fitTempoToHits (const torq::var&);
        torq::var setAutomation (const torq::var&);
        torq::var addNoteClip (const torq::var&);
        torq::var setInstrument (const torq::var&);
        torq::var listInstrumentPresets (const torq::var&);
        torq::var findSequencePresets (const torq::var&);
        torq::var addSequencePreset (const torq::var&);
        torq::var addKit (const torq::var&);
        torq::var listDrumMaps (const torq::var&);
        torq::var setDrumMap (const torq::var&);
        torq::var remapClipNotes (const torq::var&);
        torq::var addTrackEffect (const torq::var&);
        torq::var removeTrackEffect (const torq::var&);
        torq::var moveTrackEffect (const torq::var&);
        torq::var setTrackEffect (const torq::var&);
        torq::var listEffectParameters (const torq::var&);
        torq::var freezeTrack (const torq::var&);
        torq::var decryptClip (const torq::var&);
        torq::var tableFromClip (const torq::var&);
        torq::var samplerFromClip (const torq::var&);
        torq::var setSampler (const torq::var&);

        // Multi-channel Pattern tools
        torq::var listPatterns (const torq::var&);
        torq::var createPattern (const torq::var&);
        torq::var setPatternGrid (const torq::var&);
        torq::var setPatternSteps (const torq::var&);
        torq::var setPatternNotes (const torq::var&);
        torq::var placePattern (const torq::var&);
        torq::var clonePattern (const torq::var&);
        torq::var splitPatternByChannel (const torq::var&);
        std::optional<torq::uint32> patternOf (const torq::var& which, torq::String& error) const;

        // 3D Spatial & ADM BWF tools
        torq::var setSpatialMode (const torq::var&);
        torq::var setTrackSpatial (const torq::var&);

        // Dynamics routing tools
        torq::var setDucking (const torq::var&);
        torq::var setSidechain (const torq::var&);

        // Offline mix measurement & spectral masking comparison
        torq::var measureSessionRange (const torq::var&);

        /** The instrument track a call names, when it plays Torqwave Sampler already (not one the
            plan loads); sets error otherwise. zones gets how many zones it has (0 when unknown). */
        const SessionTrack* samplerTrackOf (const torq::var& which, torq::String& error, int& zones) const;

        /** The audio clip a call names, its track, and its sound (up to `seconds` from its start, its
            channels at the session's rate); sets error when there is none. */
        const SessionClip* audioClipOf (const torq::var& which, torq::AudioBuffer<float>& audio, double seconds, torq::String& error) const;

        /** The instrument track a call names, when it plays Torqwave Synth already (not one the
            plan loads); sets error otherwise. */
        const SessionTrack* synthTrackOf (const torq::var& which, torq::String& error) const;
        torq::var bounceTrack (const torq::var&);

        /** A track's chain as planned so far: the start's, or the plan's once it has changed it. */
        struct PlannedSlot : Slot
        {
            const Effect* was = nullptr;              // the plug-in as the plan started; null for one added
            std::optional<Effect> provisionalEffect;  // parameter metadata populated when a built-in effect is added
            torq::String name() const                 { return plugin.name; }
            const Effect* effectInfo() const noexcept { return was != nullptr ? was : (provisionalEffect ? &*provisionalEffect : nullptr); }
        };

        std::vector<PlannedSlot>& chainOf (torq::uint32 trackId);     // to change it
        std::vector<PlannedSlot> viewOf (torq::uint32 trackId) const; // to look at it

        /** The plug-in a call names in a track's chain: "instrument", its number among the
            effects (from 1, as get_session lists them) or its name; sets error when there is none. */
        std::optional<size_t> effectOf (torq::uint32 trackId, const torq::var& which, torq::String& error) const;

        /** A parameter of a plug-in there when the plan started, by its name or ID. */
        static const Parameter* parameterOf (const Effect&, const torq::String& which, torq::String& error);

        /** Refuses a chain change on a folder, VCA or frozen track: the reason, or empty. */
        torq::String chainRefusal (const SessionTrack&) const;
        torq::var storeScene (const torq::var&);
        torq::var recallScene (const torq::var&);
        std::optional<torq::uint32> sceneNamed (const torq::String&) const;

        /** The instrument a track plays, or will once the plan is applied; nothing for none. */
        std::optional<torq::PluginDescription> instrumentOf (torq::uint32 trackId) const;
        torq::StringArray presetsFor (const torq::PluginDescription&) const;
        std::vector<FactorySound> factorySoundsOf (const torq::PluginDescription&) const;

        /** The factory sequences and kits, read once. */
        const std::vector<SequenceLibrary::Entry>& sequencePresets();

        /** The factory sequence (or with kit, the kit) a call names by its name or its path from
            find_sequence_presets; sets error, with the nearest names, when there is none or
            several share the name. */
        const SequenceLibrary::Entry* presetOf (const torq::String& which, bool kit, torq::String& error);

        /** A bar's frame from a call's "bar" (from 1; bar 1 when left out), or nothing with the error. */
        std::optional<torq::int64> barFrameOf (const torq::var& bar, torq::String& error) const;

        /** The voice the plan brings for a track, or null. */
        const VoiceLoad* voiceOf (torq::uint32 trackId) const;

        /** The track a call names by its number (from 1, in get_session's order) or its name;
            sets error when there is none. */
        std::optional<int> trackOf (const torq::var& which, torq::String& error) const;
        std::optional<torq::int64> frameOf (const torq::var& seconds) const;
        torq::String seconds (torq::int64 frame) const;
        torq::String kindOf (const SessionTrack&) const;
        torq::String nameOf (torq::uint32 trackId) const;
        torq::var done (const torq::String& step);

        SessionState state;
        torq::String sessionName;
        torq::StringArray& steps;
        std::map<torq::uint32, torq::PluginDescription> instruments;
        FindInstrument findInstrument;
        PresetsOf presetsOf;
        std::vector<InstrumentLoad> loads;
        Library library;
        std::optional<std::vector<SequenceLibrary::Entry>> factoryPresets;   // the factory sequences and kits, once read
        std::vector<VoiceLoad> voices;
        Chains chains;
        FindInstrument findEffect;
        std::map<torq::uint32, std::vector<PlannedSlot>> planned;   // the chains the plan changes
        torq::uint32 nextProvisionalSlotId = provisionalSlotBase;
        std::vector<Render> renders;
        std::vector<SynthChange> synthChanges;
        bool edited = false;
    };
}
