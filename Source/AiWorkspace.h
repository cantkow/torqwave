#pragma once

#include <torq/TorqHeader.h>
#include "AudioDocument.h"
#include "Markers.h"
#include "PluginCatalogue.h"
#include "AiSession.h"
#include "AiSequence.h"

class AudioEngine;
class TrackEffects;

/** Experimental: the tools a language model works Torqwave with, run on a working copy.

    The working copy starts as the file (its audio, markers and selection) and the effects rack.
    Look tools read it; change tools edit it and add a step to the plan. Nothing reaches the file
    or the rack until the plan is applied (by the caller, as one undo step), so a plan can be read
    first and thrown away. Each edit goes through the same code as its menu command: Sequences
    for the effects, AudioEdits for the rest, the rack's own render for plug-ins.

    Plug-ins are driven through their parameters and saved state, which every AU, VST3 and LV2
    plug-in exposes, so the built-in effects and third-party plug-ins are worked the same way.
    They are created on the thread that calls run(): call it from a background thread. */
namespace Ai
{
    class Workspace
    {
    public:
        struct UiEntry
        {
            torq::String kind;          // "menu", "context_menu", "panel", "settings"
            torq::String path;          // e.g. "Multitrack > Automation > Write Automation"
            torq::String shortcut;      // e.g. "W" or "Cmd+Shift+S"
            torq::String description;   // command description, option help, or UI guidance
            torq::String panelId;       // optional open_panel id when openable via open_panel
            bool enabled = true;
            bool ticked = false;
        };

        struct Start
        {
            AudioDocument::Snapshot audio;
            double sampleRate = 48000.0;
            torq::Range<torq::int64> selection;
            Markers markers;
            torq::String fileName;
            torq::Array<torq::PluginDescription> plugins;      // the plug-ins Torqwave knows
            std::unique_ptr<torq::XmlElement> rack;           // AudioEngine::createRackXml(); none: empty
            torq::AudioPluginFormatManager* formats = nullptr; // none: no plug-in tools
            PluginCatalogue* catalogue = nullptr;              // what is known of the plug-ins; none: nothing

            /** Live snapshot of Torqwave's menus, settings, panels, and shortcuts for Ask Torq's
                search_ui tool (merged with default context-menu and panel guidance). */
            std::vector<UiEntry> uiCatalog;

            /** A multitrack session to work on in place of a file: the session tools (AiSession)
                and the plug-in look tools, with no audio. */
            std::optional<SessionState> session;
            torq::String sessionName;
            std::map<torq::uint32, torq::PluginDescription> instruments;   // the instrument each instrument track plays, by track id
            SessionTools::PresetsOf instrumentPresets;                       // the presets saved for an instrument; none: no presets
            SessionTools::Chains effects;                                   // each track's chain in order, its instrument first, by track id
            Library library;                                                // the factory sounds, sequences and kits and the drum maps the tools reach; empty: none

            /** The Sequencer's sequence to write or review in place of a file or session: the
                sequence tools (AiSequence) and the plug-in look tools, with no audio. */
            std::optional<SequenceTools::Context> sequence;
        };

        explicit Workspace (Start);
        ~Workspace();

        /** The tools for a file, as the Chat Completions "tools" array. */
        static torq::var toolDefinitions();

        /** What the model is told about Torqwave and a file (the system message). */
        static torq::String instructions();

        /** This workspace's tools and system message: the file's, or the session's. */
        torq::var tools() const;
        torq::String systemMessage() const;

        /** Working on a session rather than a file; its working copy, and whether it changed. */
        bool isSession() const noexcept                             { return sessionTools != nullptr; }
        const SessionState* getSession() const noexcept             { return sessionTools != nullptr ? &sessionTools->getState() : nullptr; }
        bool sessionChanged() const noexcept                        { return sessionTools != nullptr && sessionTools->changed(); }

        /** Working on the Sequencer's sequence; its tools (the written copy, the review and its suggestions). */
        bool isSequence() const noexcept                            { return sequenceTools != nullptr; }
        const SequenceTools* getSequenceTools() const noexcept      { return sequenceTools.get(); }

        /** The instruments the plan loads onto tracks once it is applied (not part of its undo step). */
        std::vector<SessionTools::InstrumentLoad> getInstrumentLoads() const
        {
            return sessionTools != nullptr ? sessionTools->getInstrumentLoads() : std::vector<SessionTools::InstrumentLoad>();
        }

        /** The voices that factory sequences and kits bring for the tracks they made, loaded once
            the plan is applied (not part of its undo step). */
        std::vector<SessionTools::VoiceLoad> getVoiceLoads() const
        {
            return sessionTools != nullptr ? sessionTools->getVoiceLoads() : std::vector<SessionTools::VoiceLoad>();
        }

        /** The track chains the plan changes, once it is applied (not part of its undo step). */
        std::vector<SessionTools::ChainChange> getChainChanges() const
        {
            return sessionTools != nullptr ? sessionTools->getChainChanges() : std::vector<SessionTools::ChainChange>();
        }

        /** The tracks the plan freezes or bounces once it is applied, each its own undo step. */
        std::vector<SessionTools::Render> getRenders() const
        {
            return sessionTools != nullptr ? sessionTools->getRenders() : std::vector<SessionTools::Render>();
        }

        /** The changes the plan makes to Torqwave Synths on tracks once it is applied (not part of its undo step). */
        std::vector<SessionTools::SynthChange> getSynthChanges() const
        {
            return sessionTools != nullptr ? sessionTools->getSynthChanges() : std::vector<SessionTools::SynthChange>();
        }

        /** Runs one tool call and returns its result for the model, as JSON text. Never throws:
            a bad call comes back as {"ok": false, "error": ...} for the model to correct. */
        torq::String run (const torq::String& tool, const torq::String& argumentsJson);

        /** Asked during long renders; true stops them. */
        std::function<bool()> shouldStop;

        //==============================================================================
        /** A UI panel / window action requested by Ask Torq (e.g. open Score / Notation, Mixer, Piano Roll). */
        struct PanelAction
        {
            torq::String panel;   // canonical panel ID ("score", "pianoRoll", "mixer", "soundLibrary", "trackInstrument", ...)
            bool show = true;
        };

        /** Panel/window actions to execute when the plan is applied (not part of the audio undo step). */
        const std::vector<PanelAction>& getPanelActions() const noexcept  { return panelActions; }

        /** Resolves a friendly panel name ("score", "notation", "piano roll", "mixer", "spatial", etc.) to a canonical
            panel key + human title; returns empty strings if unknown. */
        static std::pair<torq::String, torq::String> resolvePanelName (const torq::String& name);

        /** Built-in context-menu, panel, and options reference merged into search_ui results. */
        static std::vector<UiEntry> defaultUiCatalog();

        /** The plan so far: one line for each change, in order. */
        const torq::StringArray& getSteps() const noexcept          { return steps; }

        /** Structured plan step with optional before -> after diff and replay metadata. */
        struct PlanStep
        {
            torq::String description;   // human step text (matches steps[i])
            torq::String diff;          // concise before -> after delta when available
            torq::String tool;          // tool name executed
            torq::String argsJson;      // normalized JSON arguments for selective replay
            bool replayable = true;
        };

        const std::vector<PlanStep>& getPlanSteps() const noexcept  { return planSteps; }

        /** Concise before -> after summary of file audio metrics (peak, loudness, length, channels). */
        static torq::String fileDeltaSummary (const AudioDocument::Snapshot& before,
                                              const AudioDocument::Snapshot& after,
                                              double sampleRate);

        /** Parses and coerces JSON tool arguments against a tool's JSON schema (strips accidental
            markdown code fences, coerces boolean strings, extracts numbers from unit-suffixed
            strings, and parses JSON-encoded array strings). Sets error on invalid JSON. */
        static torq::var coerceToolArguments (const torq::String& tool,
                                              const torq::String& argumentsJson,
                                              const torq::var& toolDefs,
                                              torq::String& error);

        AudioDocument::Snapshot getAudio() const                    { return audio; }
        const Markers& getMarkers() const noexcept                  { return markers; }
        torq::Range<torq::int64> getSelection() const noexcept      { return selection; }
        bool audioChanged() const noexcept                          { return audio != original; }
        bool markersChanged() const noexcept                        { return markersEdited; }

        /** The chain changed: the rack should become createRackXml(). */
        bool rackChanged() const noexcept                           { return chainEdited; }
        std::unique_ptr<torq::XmlElement> createRackXml() const;

        /** The last chain rendered into the audio, for the undo step (AudioDocument::setRackApplied). */
        std::shared_ptr<const torq::XmlElement> getRackRendered() const   { return rendered; }

        /** A time in seconds, as the model reads it ("1.250"). */
        torq::String secondsText (torq::int64 frame) const;

    private:
        struct Slot
        {
            std::unique_ptr<torq::AudioPluginInstance> plugin;
            bool bypassed = false;
        };

        torq::var dispatch (const torq::String& tool, const torq::var& args);

        // Look
        torq::var getState();
        torq::var measure (const torq::var&);
        torq::var spectrum (const torq::var&);
        torq::var find (const torq::var&);
        torq::var listMarkers();
        torq::var listPlugins (const torq::var&);
        torq::var describePlugin (const torq::var&);
        torq::var listChain();
        torq::var getParameters (const torq::var&);

        // Change
        torq::var select (const torq::var&);
        torq::var edit (const torq::var&);
        torq::var fade (const torq::var&);
        torq::var trimSilence (const torq::var&);
        torq::var cutOrCrop (const torq::var&, bool crop);
        torq::var silence (const torq::var&);
        torq::var insertSilence (const torq::var&);
        torq::var addMarker (const torq::var&);
        torq::var renameMarker (const torq::var&);
        torq::var deleteMarker (const torq::var&);
        torq::var addPlugin (const torq::var&);
        torq::var setParameters (const torq::var&);
        torq::var bypassPlugin (const torq::var&);
        torq::var movePlugin (const torq::var&);
        torq::var removePlugin (const torq::var&);
        torq::var applyChain (const torq::var&);
        torq::var openPanel (const torq::var&);
        torq::var searchUi (const torq::var&) const;

        /** [start, end) from the call's "start" and "end" in seconds, or the selection, or the whole
            file. Sets error for times outside the file or backwards. */
        torq::Range<torq::int64> rangeOf (const torq::var& args, torq::String& error) const;
        std::optional<torq::int64> frameOf (const torq::var& seconds) const;
        torq::String rangeText (torq::Range<torq::int64>) const;
        void change (AudioDocument::Snapshot next, const torq::String& step);

        torq::String loadChain();
        Slot* slotOf (const torq::var& args, torq::String& error);
        std::optional<torq::PluginDescription> findPlugin (const torq::String& nameOrId, torq::String& error, bool instrumentsToo = false) const;

        AudioDocument::Snapshot original, audio;
        double sampleRate;
        torq::Range<torq::int64> selection;
        Markers markers;
        torq::String fileName;
        torq::Array<torq::PluginDescription> plugins;
        std::unique_ptr<torq::XmlElement> rackXml;
        torq::AudioPluginFormatManager* formats;
        PluginCatalogue* catalogue;

        std::vector<Slot> chain;
        bool chainLoaded = false, chainEdited = false, markersEdited = false;
        std::shared_ptr<const torq::XmlElement> rendered;
        torq::StringArray steps;
        std::vector<PlanStep> planSteps;
        std::vector<PanelAction> panelActions;
        std::vector<UiEntry> uiCatalog;
        std::unique_ptr<SessionTools> sessionTools;
        std::unique_ptr<SequenceTools> sequenceTools;
    };

    /** Plug-in parameters set from text, as a model writes them. Public for the tests. */
    namespace Parameters
    {
        /** The number in a value's text ("-6.0 dB" -6, "1.2 kHz" 1200, "4:1" 4), or nothing. */
        std::optional<double> numberIn (const torq::String&);

        /** Sets the parameter to the value written as the plug-in writes it, or a choice's name,
            or a number in its units. Tries the plug-in's own reading of the text, then, for a
            number it read wrongly, searches the range for it. Returns what the plug-in shows
            afterwards; error when the value couldn't be reached. */
        torq::String set (torq::AudioProcessorParameter&, const torq::String& value, torq::String& error);
    }

    /** A track's chain as it stands, for SessionTools: each plug-in by its slot, with its
        parameters read (on the message thread, as plug-ins expect). */
    std::vector<SessionTools::Effect> readChain (const TrackEffects&, torq::uint32 trackId);

    /** Convenience wrapper forwarding to Workspace::coerceToolArguments. */
    inline torq::var coerceToolArguments (const torq::String& tool,
                                          const torq::String& argumentsJson,
                                          const torq::var& toolDefs,
                                          torq::String& error)
    {
        return Workspace::coerceToolArguments (tool, argumentsJson, toolDefs, error);
    }

    /** Makes a plan's chain change on the engine's live chain (message thread): the effects it
        leaves out are taken off, the new ones loaded, then all are put in its order (an
        instrument stays first), switched on or off and set. done gets the loads' errors once
        it is all made, perhaps before this returns. */
    void applyChainChange (AudioEngine&, const SessionTools::ChainChange&, std::function<void (const torq::String& errors)> done);

    /** Same as above, also returning a map from provisional planned slot IDs (>= 0x80000000) to
        the live TrackEffects slot IDs assigned when newly added plug-ins load. */
    void applyChainChange (AudioEngine&, const SessionTools::ChainChange&,
                           std::function<void (const torq::String& errors, const std::map<torq::uint32, torq::uint32>& slotIdMap)> done);

    /** The state a planned instrument load sets: its saved preset's (from the user's instrument
        presets), or its factory sound's; nothing with no preset. error says when one was named
        and couldn't be read. Message thread. */
    std::optional<torq::MemoryBlock> stateFor (const SessionTools::InstrumentLoad&, torq::String& error);

    /** Loads the voices a plan's factory sequences and kits bring onto their tracks, as a drop
        from the Sequence Library does (message thread, after the plan is applied). done gets the
        loads' errors, at once when there is nothing to load. */
    void loadVoices (AudioEngine&, const std::vector<SessionTools::VoiceLoad>&, std::function<void (const torq::String& errors)> done);

    /** Makes a planned change to the Torqwave Synth a track plays (Decrypt's patch, or a table from
        a clip), on the message thread; false when the track no longer plays it. */
    bool applySynthChange (AudioEngine&, const SessionTools::SynthChange&);
}
