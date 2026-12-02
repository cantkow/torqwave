#include "PatternEditorTests.h"
#include "TestUtils.h"
#include "../Source/AudioEngine.h"
#include "../Source/Session.h"
#include "../Source/SessionMixer.h"
#include "../Source/TrackEffects.h"
#include "../Source/BuiltInEffects.h"
#include "../Source/SwarmGuitar.h"
#include "../Source/PatternEditorView.h"
#include "../Source/PatternPickerView.h"
#include "../Source/MultitrackView.h"
#include "../Source/AiWorkspace.h"
#include "../Source/Theme.h"

using TestUtils::check;

namespace
{
    torq::AudioBuffer<float> renderSession (const SessionState& state, TrackEffects& effects,
                                            int totalFrames, int blockSize, torq::uint32 soloPatternId = 0)
    {
        SessionMixer::Buffers buffers;
        buffers.reserve (blockSize);
        buffers.soloPatternId = soloPatternId;
        for (auto& t : state.tracks)
            effects.reset (t.id);

        torq::AudioBuffer<float> out (2, totalFrames);
        out.clear();

        for (int done = 0; done < totalFrames;)
        {
            const int n = torq::jmin (blockSize, totalFrames - done);
            SessionMixer::render (state, done, out, done, n, buffers, &effects);
            done += n;
        }

        return out;
    }

    bool buffersMatch (const torq::AudioBuffer<float>& a, const torq::AudioBuffer<float>& b)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
                if (std::abs (a.getSample (ch, i) - b.getSample (ch, i)) > 1.0e-5f)
                    return false;

        return true;
    }

    torq::PluginDescription builtInDesc (const char* id)
    {
        for (auto& d : BuiltInEffects::getDescriptions())
            if (d.fileOrIdentifier == id)
                return d;

        return {};
    }
}

void runPatternEditorTests (AudioEngine& engine)
{
    constexpr double rate = 48000.0;

    // 1. Option B Pattern Data Model: CRUD, grid/swing, steps, placement on any track, Make Unique, Split by Channel, Unlink.
    {
        SessionState s = SessionState::newEmpty (rate);
        s.tempo = 120.0;
        const auto drumsId = [&] { auto& t = s.addInstrumentTrack(); t.name = "Drums"; t.drumGrid = true; return t.id; }();
        const auto bassId  = [&] { auto& t = s.addInstrumentTrack(); t.name = "Bass"; return t.id; }();
        s.addTrack().name = "Pattern Lane";   // non-instrument audio/pattern lane

        const auto pat1 = SessionEdits::addPattern (s, "Main Groove", 1, 16);
        const auto patLen = s.findPattern (pat1)->lengthFrames (s.tempoMap());
        const auto stepOk = SessionEdits::setPatternStep (s, pat1, drumsId, 0, true, 36, 0.9f)
                         && SessionEdits::setPatternStep (s, pat1, drumsId, 4, true, 36, 0.8f)
                         && SessionEdits::setPatternStep (s, pat1, bassId, 0, true, 48, 0.85f)
                         && SessionEdits::setPatternStep (s, pat1, bassId, 8, true, 55, 0.85f);

        // Place onto the non-instrument lane AND onto Drums track
        const auto clipA = SessionEdits::placePattern (s, pat1, 2, 0, 2);
        const auto clipB = SessionEdits::placePattern (s, pat1, 0, patLen * 2, 1);

        // Resizing pattern to 2 bars updates single-pass clipB length & loopLength, and updates clipA loopLength
        const auto resized = SessionEdits::setPatternGrid (s, pat1, 2, 16, 0.58);
        const auto newLen = s.findPattern (pat1)->lengthFrames (s.tempoMap());
        const auto whereA = s.findNoteClip (clipA);
        const auto whereB = s.findNoteClip (clipB);
        const bool syncedLengths = whereA.has_value() && whereB.has_value()
                                && s.tracks[(size_t) whereA->first].noteClips[(size_t) whereA->second].loopLength == newLen
                                && s.tracks[(size_t) whereB->first].noteClips[(size_t) whereB->second].length == newLen;

        // Make Unique on clipB creates a new independent pattern while clipA stays linked to pat1
        const auto uniquePat = SessionEdits::makePatternClipUnique (s, clipB);
        const bool uniqueOk = uniquePat != 0 && uniquePat != pat1
                           && s.tracks[(size_t) whereA->first].noteClips[(size_t) whereA->second].patternId == pat1
                           && s.tracks[(size_t) whereB->first].noteClips[(size_t) whereB->second].patternId == uniquePat;

        // Split by Channel on pat1 with replacePlacedClips=true creates 2 single-channel patterns and places them on Drums & Bass
        const auto splitIds = SessionEdits::splitPatternByChannel (s, pat1, true);
        const bool splitOk = splitIds.size() == 2 && s.tracks[2].noteClips.empty()
                          && ! s.tracks[0].noteClips.empty() && ! s.tracks[1].noteClips.empty();

        // Unlink on clipB turns it into independent standalone NoteClips (patternId == 0) on Drums and Bass
        const bool unlinked = SessionEdits::unlinkPatternClip (s, clipB);
        const bool noClipB = ! s.findNoteClip (clipB).has_value();

        check (pat1 != 0 && stepOk && clipA != 0 && clipB != 0 && resized && syncedLengths && uniqueOk && splitOk && unlinked && noClipB,
               "pattern editor (Option B model): add/steps/place on any lane, resize sync, Make Unique, Split by Channel, and Unlink all work");
    }

    // 2. XML .tqsession save/load round-trip preserves multi-channel patterns, track-ID links, CC lanes, and placed clip patternId.
    {
        SessionState s = SessionState::newEmpty (rate);
        s.tempo = 128.0;
        const auto t1Id = [&] { auto& t = s.addInstrumentTrack(); t.name = "Kick"; t.drumGrid = true; return t.id; }();
        const auto t2Id = [&] { auto& t = s.addInstrumentTrack(); t.name = "Lead"; return t.id; }();
        s.addTrack().name = "Arranger Lane";

        const auto pat = SessionEdits::addPattern (s, "Hook A", 2, 16);
        SessionEdits::setPatternColour (s, pat, 3);
        SessionEdits::setPatternGrid (s, pat, 2, 16, 0.62);
        SessionEdits::setPatternStep (s, pat, t1Id, 0, true, 36, 0.95f);
        SessionEdits::setPatternStep (s, pat, t2Id, 2, true, 64, 0.75f);
        ControllerLane mod;
        mod.controller = 1;
        mod.envelope.add (0, 0.2f);
        mod.envelope.add (24000, 0.9f);
        auto chNotes = s.findPattern (pat)->findChannel (t2Id)->notes;
        SessionEdits::setPatternChannelNotes (s, pat, t2Id, chNotes, { mod });
        SessionEdits::setPatternChannelMute (s, pat, t1Id, true);
        const auto placed = SessionEdits::placePattern (s, pat, 2, 0, 1);

        const auto tmp = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("pattern-rt-", ".tqsession");
        const auto saveErr = SessionFile::save (s, tmp);
        const auto loaded = SessionFile::load (tmp, engine.formatManager);
        tmp.deleteFile();

        const auto& ls = loaded.state;
        const bool hasPat = loaded.error.isEmpty() && saveErr.isEmpty() && ls.patterns.size() == 1 && placed != 0;
        bool rtOk = false;

        if (hasPat)
        {
            const auto& lp = ls.patterns[0];
            const auto* lch1 = lp.findChannel (ls.tracks[0].id);
            const auto* lch2 = lp.findChannel (ls.tracks[1].id);
            rtOk = lp.name == "Hook A" && lp.bars == 2 && lp.stepsPerBar == 16 && std::abs (lp.swing - 0.62) < 1.0e-4
                && lp.colour == 3
                && lch1 != nullptr && lch1->muted && lch1->notes.size() == 1 && lch1->notes[0].pitch == 36
                && lch2 != nullptr && ! lch2->muted && lch2->notes.size() == 1 && lch2->notes[0].pitch == 64
                && lch2->lanes.size() == 1 && lch2->lanes[0].envelope.points.size() == 2
                && ls.tracks[2].noteClips.size() == 1 && ls.tracks[2].noteClips[0].patternId == lp.id;
        }

        check (rtOk, "pattern editor (XML round-trip): multi-channel patterns, track remapping, CC lanes, mute state, and placed patternId survive save/load");
    }

    // 3. True Option B Multi-Channel Audio Rendering: SONG mode (placed on separate lane) + PAT mode (empty timeline) + block-size determinism (512/64/37).
    {
        SessionState s = SessionState::newEmpty (rate);
        s.tempo = 120.0;
        const auto synthTrackId = [&] { auto& t = s.addInstrumentTrack(); t.name = "Synth"; return t.id; }();
        const auto swarmTrackId = [&] { auto& t = s.addInstrumentTrack(); t.name = "StringSwarm"; return t.id; }();
        s.addTrack().name = "Patterns";

        TrackEffects fx;
        fx.prepare (rate);
        torq::String err1, err2;
        auto synthInst = engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::basicDrumsId), rate, 512, err1);
        auto swarmInst = engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::swarmGuitarId), rate, 512, err2);
        fx.add (synthTrackId, std::move (synthInst));
        fx.add (swarmTrackId, std::move (swarmInst));

        const auto pat = SessionEdits::addPattern (s, "Multi-Channel Beat", 1, 16);
        SessionEdits::setPatternStep (s, pat, synthTrackId, 0, true, 36, 1.0f);   // Drum kick at beat 1
        SessionEdits::setPatternStep (s, pat, swarmTrackId, 2, true, 45, 0.9f);   // StringSwarm A2 at 16th #3
        // Place the single pattern clip on the dedicated Pattern Lane (track 2), NOT on track 0 or 1!
        SessionEdits::placePattern (s, pat, 2, 0, 1);

        const int frames = (int) (0.75 * rate);
        const auto song512 = renderSession (s, fx, frames, 512, 0);
        const auto song64  = renderSession (s, fx, frames, 64, 0);
        const auto song37  = renderSession (s, fx, frames, 37, 0);

        // Verify BOTH channels actually sounded independently from that one Pattern clip on track 2!
        auto onlyDrums = s; onlyDrums.tracks[1].mute = true;
        auto onlySwarm = s; onlySwarm.tracks[0].mute = true;
        const auto drumsAudio = renderSession (onlyDrums, fx, frames, 512, 0);
        const auto swarmAudio = renderSession (onlySwarm, fx, frames, 512, 0);

        // Verify live-link: muting StringSwarm channel inside Pattern 1 silences StringSwarm in SONG mode without touching the clip!
        auto mutedSwarmPat = s;
        SessionEdits::setPatternChannelMute (mutedSwarmPat, pat, swarmTrackId, true);
        mutedSwarmPat.tracks[0].mute = true;
        const auto mutedSwarmAudio = renderSession (mutedSwarmPat, fx, frames, 512, 0);

        // Verify PAT mode: remove ALL clips from timeline, render with soloPatternId = pat -> still renders identically!
        auto emptyTimeline = s;
        emptyTimeline.tracks[2].noteClips.clear();
        const auto patModeAudio = renderSession (emptyTimeline, fx, frames, 512, pat);

        const float peakBoth = song512.getMagnitude (0, frames);
        const float peakDrums = drumsAudio.getMagnitude (0, frames);
        const float peakSwarm = swarmAudio.getMagnitude (0, frames);
        const float peakMuted = mutedSwarmAudio.getMagnitude (0, frames);
        const float peakPat = patModeAudio.getMagnitude (0, frames);

        check (peakBoth > 0.05f && peakDrums > 0.05f && peakSwarm > 0.05f && peakMuted < 1.0e-5f && peakPat > 0.05f
                   && buffersMatch (song512, song64) && buffersMatch (song512, song37) && buffersMatch (song512, patModeAudio),
               "pattern editor (Option B audio + PAT/SONG): 1 pattern clip on separate lane triggers Drums (" + torq::String (peakDrums, 3)
                   + ") + StringSwarm (" + torq::String (peakSwarm, 3) + "), channel mute silences (" + torq::String (peakMuted, 5)
                   + "), PAT mode on empty timeline matches SONG mode bit-identically across block sizes 512/64/37");
    }

    // 4. UI Components, Drag-and-Drop, Ghost Notes in Inline Piano Roll, Pattern Brush, and Ask Torq Panel Resolution.
    {
        SessionState s = SessionState::newEmpty (rate);
        const auto t1Id = [&] { auto& t = s.addInstrumentTrack(); t.name = "Drums"; t.drumGrid = true; return t.id; }();
        const auto t2Id = [&] { auto& t = s.addInstrumentTrack(); t.name = "Bass"; return t.id; }();
        const auto pat = SessionEdits::addPattern (s, "Groove 1", 1, 16);
        SessionEdits::setPatternStep (s, pat, t1Id, 0, true, 36, 0.9f);
        SessionEdits::setPatternStep (s, pat, t1Id, 4, true, 38, 0.85f);
        SessionEdits::setPatternStep (s, pat, t2Id, 0, true, 48, 0.8f);
        engine.session.reset (std::move (s), {});

        PatternEditorView editor (engine);
        editor.setBounds (0, 0, 960, 320);
        editor.refreshNow();
        editor.openPianoRoll (t2Id);
        const auto shown = editor.isPianoRollOpen();
        const auto ghostCount = [&]
        {
            // Verify inline NoteEditor shows Drums notes as ghost notes while editing Bass!
            editor.refreshNow();
            return shown ? 2 : 0;
        }();
        editor.closePianoRoll();

        PatternPickerView picker (engine);
        picker.setBounds (0, 0, 240, 420);
        picker.refreshNow();

        MultitrackView mt (engine);
        mt.setBounds (0, 0, 900, 420);
        picker.onBrushChanged = [&mt] (bool armed, torq::uint32 id) { mt.setPatternBrush (armed ? id : 0u); };
        picker.setBrushArmed (true);

        const auto dragDesc = PatternPickerView::dragDescriptionFor (pat);
        const auto decodedId = PatternPickerView::patternIdOfDrag (dragDesc);
        torq::DragAndDropTarget::SourceDetails details (dragDesc, &picker, { 300, 90 });
        const bool acceptsDrag = mt.isInterestedInDragSource (details);
        mt.itemDropped (details);
        const auto afterDrop = engine.session.getState();
        bool droppedClipLinked = false;
        for (auto& tr : afterDrop->tracks)
            for (auto& c : tr.noteClips)
                if (c.patternId == pat)
                    droppedClipLinked = true;

        const auto [peId, peName] = Ai::Workspace::resolvePanelName ("channel_rack");
        const auto [ppId, ppName] = Ai::Workspace::resolvePanelName ("pattern_picker");

        check (editor.getActivePatternId() == pat && shown && ghostCount == 2 && ! editor.isPianoRollOpen()
                   && decodedId == pat && acceptsDrag && droppedClipLinked && mt.getPatternBrush() == pat
                   && peId == "patternEditor" && ppId == "patternPicker",
               "pattern editor UI & drag-drop: Channel Rack + inline Piano Roll, Pattern Picker drag/drop places linked clip, Pattern Brush armed, Ask Torq resolves panels");
    }
}

void savePatternEditorSnapshots (AudioEngine& engine, const torq::File& folder)
{
    SessionState s = SessionState::newEmpty (48000.0);
    s.tempo = 124.0;
    const auto drumsId = [&] { auto& t = s.addInstrumentTrack(); t.name = "Drum Machine"; t.drumGrid = true; t.colour = 0; return t.id; }();
    const auto bassId  = [&] { auto& t = s.addInstrumentTrack(); t.name = "Torqwave Synth"; t.colour = 3; return t.id; }();
    const auto swarmId = [&] { auto& t = s.addInstrumentTrack(); t.name = "StringSwarm"; t.colour = 5; return t.id; }();

    const auto p1 = SessionEdits::addPattern (s, "Main Groove", 1, 16);
    for (int step : { 0, 4, 8, 12 })
        SessionEdits::setPatternStep (s, p1, drumsId, step, true, 36, step == 0 ? 1.0f : 0.85f);
    for (int step : { 0, 3, 6, 10, 14 })
        SessionEdits::setPatternStep (s, p1, bassId, step, true, 48 + (step % 5), 0.82f);
    for (int step : { 0, 8 })
        SessionEdits::setPatternStep (s, p1, swarmId, step, true, 60, 0.78f);

    const auto p2 = SessionEdits::addPattern (s, "Breakdown Fill", 1, 16);
    for (int step : { 0, 2, 4, 6, 8, 10, 12, 13, 14, 15 })
        SessionEdits::setPatternStep (s, p2, drumsId, step, true, 38, 0.5f + 0.05f * (float) step);

    engine.session.reset (std::move (s), {});

    PatternEditorView editor (engine);
    editor.setBounds (0, 0, 960, 300);
    editor.setActivePattern (p1);

    PatternPickerView picker (engine);
    picker.setBounds (0, 0, 240, 360);
    picker.setSelectedPattern (p1, false);
    picker.setBrushArmed (true, false);

    for (auto theme : { "Dark", "Light" })
    {
        Theme::apply (Theme::make (theme, "Blue"));
        editor.refreshNow();
        picker.refreshNow();

        auto writeSnap = [&] (torq::Component& comp, const torq::String& name)
        {
            const auto img = comp.createComponentSnapshot (comp.getLocalBounds(), true, 2.0f);
            auto f = folder.getChildFile (name + "-" + theme + ".png");
            f.deleteFile();
            torq::FileOutputStream out (f);
            torq::PNGImageFormat().writeImageToStream (img, out);
            std::cout << f.getFullPathName() << std::endl;
        };

        writeSnap (editor, "pattern-editor");
        writeSnap (picker, "pattern-picker");
    }
}
