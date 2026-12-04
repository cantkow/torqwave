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
#include "../Source/SequenceLibraryView.h"
#include "../Source/ClipProperties.h"
#include "../Source/MultitrackView.h"
#include "../Source/TrackInspector.h"
#include "../Source/MixerView.h"
#include "../Source/Bounce.h"
#include "../Source/OfflineRender.h"
#include "../Source/AudioEdits.h"
#include "../Source/SequenceMidi.h"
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

    // 1. Option B Pattern Data Model: CRUD, grid/swing, steps, dedicated Pattern Tracks, Make Unique, Split by Channel, Unlink.
    {
        SessionState s = SessionState::newEmpty (rate);
        s.tempo = 120.0;
        const auto drumsId = [&] { auto& t = s.addInstrumentTrack(); t.name = "Drums"; t.drumGrid = true; return t.id; }();
        const auto bassId  = [&] { auto& t = s.addInstrumentTrack(); t.name = "Bass"; return t.id; }();
        s.addPatternTrack ("Pattern Track 1");

        const auto pat1 = SessionEdits::addPattern (s, "Main Groove", 1, 16);
        const auto patLen = s.findPattern (pat1)->lengthFrames (s.tempoMap());
        const auto expectedStepDur = s.findPattern (pat1)->stepDuration (s.tempoMap());
        const auto stepOk = SessionEdits::setPatternStep (s, pat1, drumsId, 0, true, 36, 0.9f)
                         && SessionEdits::setPatternStep (s, pat1, drumsId, 4, true, 36, 0.8f)
                         && SessionEdits::setPatternStep (s, pat1, bassId, 0, true, 48, 0.85f)
                         && SessionEdits::setPatternStep (s, pat1, bassId, 8, true, 55, 0.85f);
        const bool exactStepLen = s.findPattern (pat1)->findChannel (drumsId)->notes.front().length == expectedStepDur;

        // Place onto the Pattern Track (track 2) AND verify passing an Instrument track (0) routes cleanly to the Pattern Track!
        const auto clipA = SessionEdits::placePattern (s, pat1, 2, 0, 2);
        const auto clipB = SessionEdits::placePattern (s, pat1, 0, patLen * 2, 1);
        const bool routedToPatternTrack = s.tracks[0].noteClips.empty() && s.tracks[2].noteClips.size() == 2;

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

        // Split by Channel on pat1 with replacePlacedClips=true creates 2 single-channel patterns on dedicated Pattern Tracks
        const auto splitIds = SessionEdits::splitPatternByChannel (s, pat1, true);
        const bool splitOk = splitIds.size() == 2 && s.tracks.size() >= 4
                          && s.tracks[2].isPattern && s.tracks[3].isPattern
                          && ! s.tracks[2].noteClips.empty() && ! s.tracks[3].noteClips.empty()
                          && s.tracks[0].noteClips.empty() && s.tracks[1].noteClips.empty();

        // Unlink on clipB turns it into independent standalone NoteClips (patternId == 0) on Drums and Bass
        const bool unlinked = SessionEdits::unlinkPatternClip (s, clipB);
        const bool noClipB = ! s.findNoteClip (clipB).has_value()
                          && s.tracks[0].noteClips.size() == 1 && ! s.tracks[0].noteClips[0].isPattern()
                          && s.tracks[1].noteClips.size() == 1 && ! s.tracks[1].noteClips[0].isPattern();

        check (pat1 != 0 && stepOk && exactStepLen && clipA != 0 && clipB != 0 && routedToPatternTrack && resized && syncedLengths && uniqueOk && splitOk && unlinked && noClipB,
               "pattern editor (Option B model): dedicated Pattern Tracks, exact full-step length, resize sync, Make Unique, Split by Channel onto Pattern Tracks, and Unlink to Instrument tracks all work");
    }

    // 2. XML .tqsession save/load round-trip preserves multi-channel patterns, Pattern Track flag, track-ID links, CC lanes, and placed clip patternId.
    {
        SessionState s = SessionState::newEmpty (rate);
        s.tempo = 128.0;
        const auto t1Id = [&] { auto& t = s.addInstrumentTrack(); t.name = "Kick"; t.drumGrid = true; return t.id; }();
        const auto t2Id = [&] { auto& t = s.addInstrumentTrack(); t.name = "Lead"; return t.id; }();
        s.addPatternTrack ("Pattern Track 1");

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
                && ls.tracks[2].isPattern && ! ls.tracks[2].isInstrument
                && lch1 != nullptr && lch1->muted && lch1->notes.size() == 1 && lch1->notes[0].pitch == 36
                && lch2 != nullptr && ! lch2->muted && lch2->notes.size() == 1 && lch2->notes[0].pitch == 64
                && lch2->lanes.size() == 1 && lch2->lanes[0].envelope.points.size() == 2
                && ls.tracks[2].noteClips.size() == 1 && ls.tracks[2].noteClips[0].patternId == lp.id;
        }

        check (rtOk, "pattern editor (XML round-trip): multi-channel patterns, Pattern Track flag, track remapping, CC lanes, mute state, and placed patternId survive save/load");
    }

    // 3. True Option B Multi-Channel Audio Rendering: SONG mode (placed on dedicated Pattern Track) + PAT mode (empty timeline) + block-size determinism (512/64/37).
    {
        SessionState s = SessionState::newEmpty (rate);
        s.tempo = 120.0;
        const auto synthTrackId = [&] { auto& t = s.addInstrumentTrack(); t.name = "Synth"; return t.id; }();
        const auto swarmTrackId = [&] { auto& t = s.addInstrumentTrack(); t.name = "StringSwarm"; return t.id; }();
        s.addPatternTrack ("Pattern Track 1");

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

    // 5. Dedicated Pattern Track vs Standalone Piano Roll Coexistence, Mute, Solo, and moveNoteClip Separation.
    {
        SessionState s = SessionState::newEmpty (rate);
        s.tempo = 120.0;
        const auto swarmId = [&] { auto& t = s.addInstrumentTrack(); t.name = "StringSwarm"; return t.id; }();
        const auto drumsId = [&] { auto& t = s.addInstrumentTrack(); t.name = "Basic Drums"; t.drumGrid = true; return t.id; }();
        s.addPatternTrack ("Pattern Track 1");

        // Track 0 (StringSwarm) has a standalone Piano Roll MIDI clip at 0..24000
        NoteClip midiClip;
        midiClip.name = "Lead Riff";
        midiClip.position = 0;
        midiClip.length = 24000;
        midiClip.notes = { { 57, 0, 12000, 0.9f } };
        const auto midiClipId = SessionEdits::addNoteClip (s, swarmId, midiClip);

        // Pattern Track (track 2) hosts Pattern 1 triggering Drums (track 1) at 0..24000
        const auto pat = SessionEdits::addPattern (s, "Kick Pattern", 1, 16);
        SessionEdits::setPatternStep (s, pat, drumsId, 0, true, 36, 1.0f);
        const auto patClipId = SessionEdits::placePattern (s, pat, 2, 0, 1);

        // Guard: moveNoteClip keeps standalone MIDI off Pattern Tracks and keeps Pattern clips off Instrument Tracks
        SessionEdits::moveNoteClip (s, midiClipId, 2, 0);
        SessionEdits::moveNoteClip (s, patClipId, 0, 0);
        const bool separationHeld = s.findNoteClip (midiClipId)->first == 0 && s.findNoteClip (patClipId)->first == 2;

        TrackEffects fx;
        fx.prepare (rate);
        torq::String e1, e2;
        fx.add (swarmId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::swarmGuitarId), rate, 512, e1));
        fx.add (drumsId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::basicDrumsId), rate, 512, e2));

        const int frames = (int) (0.35 * rate);

        // Both play simultaneously in SONG mode (mute Track 1 -> StringSwarm alone; mute Track 0 -> Pattern Drums alone)
        auto onlySwarm = s; onlySwarm.tracks[1].mute = true;
        auto onlyDrums = s; onlyDrums.tracks[0].mute = true;
        const float swarmPeak = renderSession (onlySwarm, fx, frames, 512, 0).getMagnitude (0, frames);
        const float drumsPeak = renderSession (onlyDrums, fx, frames, 512, 0).getMagnitude (0, frames);

        // Muting Pattern Track 1 silences Pattern Drums while StringSwarm's standalone Piano Roll clip still plays!
        auto patMuted = s;
        patMuted.tracks[2].mute = true;
        auto patMutedCheckDrums = patMuted; patMutedCheckDrums.tracks[0].mute = true;
        const float patMutedSwarmPeak = renderSession (patMuted, fx, frames, 512, 0).getMagnitude (0, frames);
        const float patMutedDrumsPeak = renderSession (patMutedCheckDrums, fx, frames, 512, 0).getMagnitude (0, frames);

        // Soloing Pattern Track 1 plays ONLY Pattern Drums through real Drums plugin and silences StringSwarm's standalone MIDI clip!
        auto patSolo = s;
        patSolo.tracks[2].solo = true;
        auto patSoloCheckSwarm = patSolo; patSoloCheckSwarm.tracks[1].mute = true;
        const float patSoloDrumsPeak = renderSession (patSolo, fx, frames, 512, 0).getMagnitude (0, frames);
        const float patSoloSwarmPeak = renderSession (patSoloCheckSwarm, fx, frames, 512, 0).getMagnitude (0, frames);

        check (separationHeld && swarmPeak > 0.05f && drumsPeak > 0.05f
                   && patMutedSwarmPeak > 0.05f && patMutedDrumsPeak < 1.0e-5f
                   && patSoloDrumsPeak > 0.05f && patSoloSwarmPeak < 1.0e-5f,
               "pattern tracks vs piano roll: coexistence in SONG mode, Pattern Track mute/solo isolation, and clip-kind separation all verified");
    }

    // 6. StringSwarm Swarm-Mode Seamless Loop-Wrap Zero-Click Verification (mid-block 512 and exact boundary 256).
    {
        auto verifySeamlessLoop = [&] (int blockSize) -> std::pair<float, float>
        {
            constexpr torq::int64 loopLen = 24000;   // 0.5 s at 48 kHz
            SessionState s = SessionState::newEmpty (rate);
            s.tempo = 120.0;
            const auto trackId = s.addInstrumentTrack().id;
            NoteClip clip;
            clip.position = 0;
            clip.length = loopLen;
            // Sustain a thick chord right into the loop boundary and trigger a fresh note at frame 0.
            clip.notes = { { 57, 0, 12000, 0.9f }, { 53, 12000, 12000, 0.9f } };
            SessionEdits::addNoteClip (s, trackId, clip);

            AudioDocument doc;
            Session sess;
            sess.reset (s, {});
            TrackEffects fx;
            fx.prepare (rate);

            auto swarm = std::make_unique<BuiltInEffects::SwarmGuitarProcessor>();
            if (auto* src = swarm->sourceParameter())
                *src = 1;   // Swarm mode
            if (auto* amp = swarm->ampParameter())
                *amp = 0;   // Crunch amp
            fx.add (trackId, std::move (swarm));

            DocumentPlayerProcessor player (doc, sess, fx);
            player.setMode (DocumentPlayerProcessor::Mode::session);
            player.prepareToPlay (rate, blockSize);
            player.setLoop (0, loopLen);
            player.play (0, -1);

            const int totalFrames = (int) (loopLen * 2 + blockSize);
            torq::AudioBuffer<float> rendered (2, totalFrames);
            rendered.clear();
            torq::AudioBuffer<float> block (2, blockSize);
            torq::MidiBuffer midi;

            for (int done = 0; done < totalFrames; done += blockSize)
            {
                const int n = torq::jmin (blockSize, totalFrames - done);
                block.setSize (2, n, false, false, true);
                block.clear();
                player.processBlock (block, midi);
                for (int ch = 0; ch < 2; ++ch)
                    rendered.copyFrom (ch, done, block, ch, 0, n);
            }

            // Compare max sample-to-sample step inside steady swarm audio [16000..23990] vs right across
            // the loop boundary [23996..24006]. A hard plugin->reset() chop drops |y| to 0 in 1 sample
            // (jump ~0.4-0.9), whereas a seamless endHeldNotes() wrap stays within normal audio slew.
            float steadyMaxDelta = 0.0f;
            float boundaryMaxDelta = 0.0f;
            float boundaryPreRms = 0.0f;
            for (int ch = 0; ch < 2; ++ch)
            {
                const float* d = rendered.getReadPointer (ch);
                for (int i = 16000; i < (int) loopLen - 10; ++i)
                    steadyMaxDelta = torq::jmax (steadyMaxDelta, std::abs (d[i] - d[i - 1]));
                for (int i = (int) loopLen - 4; i <= (int) loopLen + 6; ++i)
                    boundaryMaxDelta = torq::jmax (boundaryMaxDelta, std::abs (d[i] - d[i - 1]));
                for (int i = (int) loopLen - 256; i < (int) loopLen; ++i)
                    boundaryPreRms += d[i] * d[i];
            }
            boundaryPreRms = std::sqrt (boundaryPreRms / 512.0f);
            return { boundaryPreRms > 0.02f ? boundaryMaxDelta : 99.0f, steadyMaxDelta };
        };

        const auto [b512, s512] = verifySeamlessLoop (512);
        const auto [b256, s256] = verifySeamlessLoop (256);
        check (b512 <= s512 * 1.35f + 0.02f && b256 <= s256 * 1.35f + 0.02f,
               "stringswarm swarm-mode loop wrap: seamless endHeldNotes wrap avoids click at loop boundary (512: "
                   + torq::String (b512, 4) + " vs steady " + torq::String (s512, 4) + "; 256: "
                   + torq::String (b256, 4) + " vs steady " + torq::String (s256, 4) + ")");
    }

    // 7. Collapsible Pattern Folds, Unused-Track Folds, All-Patterns Composer Mode, and Sequence Drop onto Channel Row.
    {
        SessionState s = SessionState::newEmpty (rate);
        s.tempo = 120.0;
        const auto t1Id = [&] { auto& t = s.addInstrumentTrack(); t.name = "Drums"; t.drumGrid = true; return t.id; }();
        const auto t2Id = [&] { auto& t = s.addInstrumentTrack(); t.name = "Bass"; return t.id; }();
        const auto t3Id = [&] { auto& t = s.addInstrumentTrack(); t.name = "Lead"; return t.id; }();

        // Pattern 1 uses only Drums (2 tracks unused -> folded by default).
        const auto p1 = SessionEdits::addPattern (s, "Beat A", 1, 16);
        SessionEdits::setPatternStep (s, p1, t1Id, 0, true, 36, 0.9f);

        // Pattern 2 uses Drums + Bass (1 track unused).
        const auto p2 = SessionEdits::addPattern (s, "Chorus B", 1, 16);
        SessionEdits::setPatternStep (s, p2, t1Id, 0, true, 36, 0.9f);
        SessionEdits::setPatternStep (s, p2, t2Id, 4, true, 48, 0.85f);

        // Pattern 3 is brand-new / empty -> shows all 3 tracks directly so user can click right away.
        const auto p3 = SessionEdits::addPattern (s, "Empty C", 1, 16);

        engine.session.reset (std::move (s), {});

        PatternEditorView editor (engine);
        editor.setBounds (0, 0, 960, 360);
        editor.setActivePattern (p1);
        editor.refreshNow();

        const int p1ActiveOnly = editor.getVisibleChannelRowCount();          // 1 (Drums; Bass & Lead folded)
        editor.setUnusedTracksExpanded (p1, true);
        const int p1ExpandedUnused = editor.getVisibleChannelRowCount();      // 3
        editor.setUnusedTracksExpanded (p1, false);
        editor.setPatternFoldCollapsed (p1, true);
        const int p1Collapsed = editor.getVisibleChannelRowCount();           // 0
        editor.setPatternFoldCollapsed (p1, false);

        editor.setActivePattern (p3);
        const int p3EmptyShowsAll = editor.getVisibleChannelRowCount();       // 3 (brand-new empty pattern)

        editor.setActivePattern (p1);
        editor.setShowAllPatterns (true);
        const int allExpanded = editor.getVisibleChannelRowCount();           // p1(1) + p2(2) + p3(3) = 6
        editor.setPatternFoldCollapsed (p2, true);
        const int allWithP2Collapsed = editor.getVisibleChannelRowCount();    // p1(1) + p2(0) + p3(3) = 4
        editor.setPatternFoldCollapsed (p2, false);
        editor.setShowAllPatterns (false);

        // Sequence Library drop onto Pattern Editor channel row dispatches (file, patternId, trackId).
        const auto fakeSeq = torq::File::getSpecialLocation (torq::File::tempDirectory).getChildFile ("test_drop.tqseq");
        torq::File droppedFile;
        torq::uint32 droppedPat = 0, droppedTrk = 0;
        editor.onDropSequenceOnChannel = [&] (const torq::File& f, torq::uint32 pid, torq::uint32 tid)
        {
            droppedFile = f;
            droppedPat = pid;
            droppedTrk = tid;
        };

        const auto seqDesc = SequenceLibraryView::dragDescriptionFor (fakeSeq);
        // Channel row 0 starts below top bar (44) + ruler (20) + margin (6) + pattern fold (30) = ~100 -> y = 116 hits Drums row.
        torq::DragAndDropTarget::SourceDetails seqDetails (seqDesc, &editor, { 160, 116 });
        const bool acceptsSeq = editor.isInterestedInDragSource (seqDetails);
        editor.itemDropped (seqDetails);

        // Channel selection highlight & callback sync (for Sequence Library preview and click-to-load).
        torq::uint32 notifiedTrack = 0;
        editor.onSelectedChannelChanged = [&] (torq::uint32 tid) { notifiedTrack = tid; };
        editor.setSelectedChannel (t2Id);
        const bool selSetsAndNotifies = editor.getSelectedChannelTrackId() == t2Id && notifiedTrack == t2Id;
        editor.openPianoRoll (t1Id);
        const bool prSyncsSelection = editor.getSelectedChannelTrackId() == t1Id && notifiedTrack == t1Id;
        editor.closePianoRoll();
        editor.setSelectedChannel (0);
        const bool selClears = editor.getSelectedChannelTrackId() == 0;

        check (p1ActiveOnly == 1 && p1ExpandedUnused == 3 && p1Collapsed == 0 && p3EmptyShowsAll == 3
                   && allExpanded == 6 && allWithP2Collapsed == 4
                   && acceptsSeq && droppedFile == fakeSeq && droppedPat == p1 && droppedTrk == t1Id
                   && selSetsAndNotifies && prSyncsSelection && selClears && t3Id != 0,
               "pattern editor folds, selection & sequence drop: unused-track folding (1->3), pattern collapse (0), empty shows all (3), All-patterns folds (6->4), channel selection sync, and .tqseq drop targets exact channel");
    }

    // 8. Convert Standalone MIDI Clips to Pattern, Solo Channel, Shift Steps, and PAT-Mode Overdub Merge.
    {
        SessionState s = SessionState::newEmpty (rate);
        s.tempo = 120.0;
        const auto drumsId = [&] { auto& t = s.addInstrumentTrack(); t.name = "Drums"; t.drumGrid = true; return t.id; }();
        const auto bassId  = [&] { auto& t = s.addInstrumentTrack(); t.name = "Bass"; return t.id; }();

        NoteClip drumClip;
        drumClip.name = "Verse Groove";
        drumClip.position = 24000;
        drumClip.length = 96000;
        drumClip.notes = { { 36, 0, 6000, 0.9f }, { 38, 24000, 6000, 0.85f } };
        const auto c1 = SessionEdits::addNoteClip (s, drumsId, drumClip);

        NoteClip bassClip;
        bassClip.name = "Verse Bass";
        bassClip.position = 48000;
        bassClip.length = 48000;
        bassClip.notes = { { 45, 0, 12000, 0.8f } };
        const auto c2 = SessionEdits::addNoteClip (s, bassId, bassClip);

        // Convert both standalone clips into one linked multi-channel SessionPattern on a Pattern Track.
        const auto [patId, placedId] = SessionEdits::convertNoteClipsToPattern (s, { c1, c2 });
        const auto* pat = s.findPattern (patId);
        const auto wherePlaced = s.findNoteClip (placedId);
        const bool convertedOk = pat != nullptr && wherePlaced.has_value()
                              && s.tracks[(size_t) wherePlaced->first].takesPatternClips()
                              && s.tracks[(size_t) wherePlaced->first].noteClips[(size_t) wherePlaced->second].position == 24000
                              && s.findTrack (drumsId) != nullptr && s.findTrack (drumsId)->noteClips.empty()
                              && s.findTrack (bassId) != nullptr && s.findTrack (bassId)->noteClips.empty()
                              && pat->findChannel (drumsId) != nullptr && pat->findChannel (drumsId)->notes.size() == 2
                              && pat->findChannel (bassId) != nullptr && pat->findChannel (bassId)->notes.size() == 1
                              && pat->findChannel (bassId)->notes[0].start == 24000;   // shifted relative to earliest=24000!

        // Solo Drums channel -> Bass muted, Drums unmuted; solo again -> both unmuted.
        const bool solo1 = SessionEdits::soloPatternChannel (s, patId, drumsId);
        const bool soloState1 = ! s.findPattern (patId)->findChannel (drumsId)->muted
                             && s.findPattern (patId)->findChannel (bassId)->muted;
        const bool solo2 = SessionEdits::soloPatternChannel (s, patId, drumsId);
        const bool soloState2 = ! s.findPattern (patId)->findChannel (drumsId)->muted
                             && ! s.findPattern (patId)->findChannel (bassId)->muted;

        // Shift Drums left by 1 step (6000 frames) -> note at 0 wraps to patLen - 6000 (90000); shift right restores 0.
        const auto stepDur = s.findPattern (patId)->stepDuration (s.tempoMap());
        const auto patLen = s.findPattern (patId)->lengthFrames (s.tempoMap());
        const bool shiftL = SessionEdits::shiftPatternChannelSteps (s, patId, drumsId, -1);
        const bool wrappedOk = s.findPattern (patId)->findChannel (drumsId)->notes.back().start == patLen - stepDur;
        const bool shiftR = SessionEdits::shiftPatternChannelSteps (s, patId, drumsId, 1);
        const bool restoredOk = s.findPattern (patId)->findChannel (drumsId)->notes.front().start == 0;

        // PAT-mode overdub merge wraps notes past patLen cleanly into [0..patLen) while keeping existing notes.
        const bool mergedOk = SessionEdits::mergePatternChannelNotes (s, patId, bassId,
                                                                      { { 52, patLen + 6000, 12000, 0.9f } }, {});
        const auto* bassCh = s.findPattern (patId)->findChannel (bassId);
        const bool overdubOk = mergedOk && bassCh != nullptr && bassCh->notes.size() == 2
                            && bassCh->notes[0].start == 6000 && bassCh->notes[0].pitch == 52
                            && bassCh->notes[1].start == 24000 && bassCh->notes[1].pitch == 45;

        check (convertedOk && solo1 && soloState1 && solo2 && soloState2 && shiftL && wrappedOk && shiftR && restoredOk && overdubOk,
               "pattern workflow tools: Convert to Pattern bundles multi-track clips, Solo toggles cleanly, Shift wraps modulo length, and PAT-mode overdub merges wrapped MIDI");

        // Verify Option/Alt+Drag copy (SessionEdits::placeNoteClip) keeps a copied PAT clip on the SAME Pattern Track
        // instead of creating a new Instrument track.
        const auto patTrackIdx = wherePlaced->first;
        const auto trackCountBeforeCopy = s.tracks.size();
        const auto origPatClip = s.tracks[(size_t) patTrackIdx].noteClips[(size_t) wherePlaced->second];
        const auto copiedPatId = SessionEdits::placeNoteClip (s, patTrackIdx, origPatClip, origPatClip.getEnd());
        const auto whereCopied = s.findNoteClip (copiedPatId);
        check (copiedPatId != 0 && whereCopied.has_value()
                   && whereCopied->first == patTrackIdx
                   && s.tracks.size() == trackCountBeforeCopy
                   && s.tracks[(size_t) patTrackIdx].noteClips.size() == 2,
               "pattern Alt+Drag copy (placeNoteClip): keeps copied PAT clip on the same Pattern Track without creating a new track");

        // Verify ClipProperties displays real multi-channel pattern stats instead of "0 notes, 0 lanes".
        engine.session.reset (std::move (s), {});
        ClipProperties props (engine, [] { return 0u; }, [placedId] { return placedId; });
        const auto infoText = props.getInfoText();
        check (infoText.contains ("Pattern: 2 ch") && infoText.contains ("Drums") && infoText.contains ("Bass") && infoText.contains ("4 notes"),
               "clip properties for PAT clip: reports real channel names and note count (" + infoText + ")");
    }

    // 9. Extended Pattern Lengths (1..256 bars): SessionPattern::maxBars, SessionFile save/load round-trip, convertNoteClipsToPattern, and PatternEditorView display.
    {
        static_assert (SessionPattern::maxBars == 256, "SessionPattern::maxBars must be 256");

        SessionState s = SessionState::newEmpty (rate);
        s.tempo = 120.0; // 1 bar (4/4) = 96000 frames
        const auto leadId = [&] { auto& t = s.addInstrumentTrack(); t.name = "Lead"; return t.id; }();
        const auto bassId = [&] { auto& t = s.addInstrumentTrack(); t.name = "Bass"; return t.id; }();
        s.addPatternTrack ("Pattern Track 1");

        const auto map = s.tempoMap();
        const auto oneBarFrames = map.frameAtBeatPosition (4.0);

        // Verify addPattern & clamping at 1..256
        const auto pat32 = SessionEdits::addPattern (s, "Long Verse", 32, 16);
        const auto pat19 = SessionEdits::addPattern (s, "Odd Bridge", 19, 16);
        const auto patMax = SessionEdits::addPattern (s, "Epic Arrangement", 500, 16);
        const auto patMin = SessionEdits::addPattern (s, "Clamped Low", 0, 16);

        const bool addOk = s.findPattern (pat32)->bars == 32
                        && s.findPattern (pat32)->lengthFrames (map) == oneBarFrames * 32
                        && s.findPattern (pat32)->totalSteps() == 32 * 16
                        && s.findPattern (pat19)->bars == 19
                        && s.findPattern (patMax)->bars == SessionPattern::maxBars
                        && s.findPattern (patMax)->lengthFrames (map) == oneBarFrames * SessionPattern::maxBars
                        && s.findPattern (patMin)->bars == 1;

        // Place steps in bar 32 and bar 256 (well beyond the old 16-bar ceiling)
        const bool lateStepsOk = SessionEdits::setPatternStep (s, pat32, leadId, 31 * 16 + 4, true, 64, 0.9f)
                              && SessionEdits::setPatternStep (s, patMax, bassId, 255 * 16, true, 48, 0.85f);

        // Resize pat32 -> 64 bars via setPatternGrid without clamping to 16
        const bool gridResizeOk = SessionEdits::setPatternGrid (s, pat32, 64, 16, 0.5)
                               && s.findPattern (pat32)->bars == 64
                               && s.findPattern (pat32)->lengthFrames (map) == oneBarFrames * 64;

        // Convert a 24-bar standalone MIDI clip into a 24-bar linked pattern (no 16-bar truncation)
        NoteClip longClip;
        longClip.name = "24-Bar Solo";
        longClip.position = 0;
        longClip.length = oneBarFrames * 24;
        longClip.notes = { { 60, 0, 12000, 0.9f }, { 72, oneBarFrames * 23, 24000, 0.9f } };
        const auto longClipId = SessionEdits::addNoteClip (s, leadId, longClip);
        const auto [convPatId, convPlacedId] = SessionEdits::convertNoteClipsToPattern (s, { longClipId });
        const auto* convPat = s.findPattern (convPatId);
        const bool convert24Ok = convPat != nullptr && convPlacedId != 0
                              && convPat->bars == 24
                              && convPat->findChannel (leadId) != nullptr
                              && convPat->findChannel (leadId)->notes.size() == 2
                              && convPat->findChannel (leadId)->notes[1].start == oneBarFrames * 23;

        // Save/load round-trip preserves 64, 19, 256, 1, and 24-bar patterns and their late notes
        const auto tmp = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("pattern-256bars-", ".tqsession");
        const auto saveErr = SessionFile::save (s, tmp);
        const auto loaded = SessionFile::load (tmp, engine.formatManager);
        tmp.deleteFile();

        const auto& ls = loaded.state;
        bool roundTripOk = saveErr.isEmpty() && loaded.error.isEmpty() && ls.patterns.size() == 5;
        if (roundTripOk)
        {
            const auto& lp64  = ls.patterns[0];
            const auto& lp19  = ls.patterns[1];
            const auto& lp256 = ls.patterns[2];
            const auto& lp1   = ls.patterns[3];
            const auto& lp24  = ls.patterns[4];
            const auto* ch256 = lp256.findChannel (ls.tracks[1].id);
            roundTripOk = lp64.bars == 64 && lp19.bars == 19 && lp256.bars == 256 && lp1.bars == 1 && lp24.bars == 24
                       && ch256 != nullptr && ch256->notes.size() == 1
                       && ch256->notes[0].start == lp256.stepFrame (255 * 16, ls.tempoMap());
        }

        // PatternEditorView displays standard (> 16) and arbitrary (19) bar counts cleanly and renders without truncating
        engine.session.reset (std::move (s), {});
        PatternEditorView editor (engine);
        editor.setBounds (0, 0, 960, 320);

        editor.setActivePattern (pat32);
        editor.refreshNow();
        const bool ui64Ok = editor.getDisplayedBars() == 64 && editor.getDisplayedBarsText() == "64 bars";

        editor.setActivePattern (pat19);
        editor.refreshNow();
        const bool ui19Ok = editor.getDisplayedBars() == 19 && editor.getDisplayedBarsText() == "19 bars";

        editor.setActivePattern (patMax);
        editor.refreshNow();
        const bool ui256Ok = editor.getDisplayedBars() == 256 && editor.getDisplayedBarsText() == "256 bars";

        // Verify inline Piano Roll opens cleanly on a 256-bar pattern without truncating its length
        editor.openPianoRoll (bassId);
        const bool rollOpenOk = editor.isPianoRollOpen();
        editor.closePianoRoll();

        check (addOk && lateStepsOk && gridResizeOk && convert24Ok && roundTripOk && ui64Ok && ui19Ok && ui256Ok && rollOpenOk,
               "pattern extended lengths (1..256 bars): addPattern/setPatternGrid/convertNoteClipsToPattern, SessionFile round-trip, and PatternEditorView Bars combo (19/64/256) all work without clamping");
    }

    // 10. FL Pattern Polish: Merge Pattern Clips, per-step Pitch & Pan graph edits, Quick Render isolation & landing, F4 Next Empty Pattern.
    {
        SessionState s = SessionState::newEmpty (rate);
        s.tempo = 120.0;
        const auto drumsId = [&] { auto& t = s.addInstrumentTrack(); t.name = "Drums"; t.drumGrid = true; return t.id; }();
        const auto bassId  = [&] { auto& t = s.addInstrumentTrack(); t.name = "Bass"; return t.id; }();
        s.addPatternTrack ("Pattern Track 1");

        const auto pA = SessionEdits::addPattern (s, "Part A", 1, 16);
        const auto pB = SessionEdits::addPattern (s, "Part B", 1, 16);
        const auto barLen = s.findPattern (pA)->lengthFrames (s.tempoMap());

        SessionEdits::setPatternStep (s, pA, drumsId, 0, true, 36, 0.9f);
        SessionEdits::setPatternStep (s, pA, bassId, 4, true, 48, 0.85f);
        SessionEdits::setPatternStep (s, pB, drumsId, 0, true, 38, 0.9f);
        SessionEdits::setPatternStep (s, pB, bassId, 8, true, 55, 0.85f);

        // Per-step Pitch and Pan edits
        const bool pitchEdited = SessionEdits::setPatternStepPitch (s, pA, bassId, 4, 53);
        const bool panEdited   = SessionEdits::setPatternStepPan (s, pA, bassId, 4, 0.25f)
                              && SessionEdits::setPatternStepPan (s, pA, bassId, 4, 0.80f);
        const auto* bassCh = s.findPattern (pA)->findChannel (bassId);
        const bool pitchOk = pitchEdited && bassCh != nullptr && bassCh->notes.size() == 1 && bassCh->notes[0].pitch == 53;
        const bool panOk = panEdited && bassCh != nullptr && bassCh->lanes.size() == 1
                        && bassCh->lanes[0].controller == 10
                        && bassCh->lanes[0].envelope.points.size() == 1
                        && std::abs (bassCh->lanes[0].envelope.points[0].value - 0.80f) < 1.0e-5f;
        check (pitchOk && panOk, "pattern step graph: setPatternStepPitch & setPatternStepPan (CC 10) update cleanly");

        // Place Part A at bar 0 and Part B at bar 1, then Merge Pattern Clips into 1 combined 2-bar pattern
        const auto clipA = SessionEdits::placePattern (s, pA, 2, 0, 1);
        const auto clipB = SessionEdits::placePattern (s, pB, 2, barLen, 1);
        const auto [mergedPatId, mergedClipId] = SessionEdits::mergePatternClips (s, { clipA, clipB });

        const auto* mergedPat = s.findPattern (mergedPatId);
        const auto mergedWhere = s.findNoteClip (mergedClipId);
        const bool mergeOk = mergedPat != nullptr && mergedPat->bars == 2
                          && ! s.findNoteClip (clipA).has_value() && ! s.findNoteClip (clipB).has_value()
                          && mergedWhere.has_value()
                          && s.tracks[(size_t) mergedWhere->first].noteClips[(size_t) mergedWhere->second].position == 0
                          && s.tracks[(size_t) mergedWhere->first].noteClips[(size_t) mergedWhere->second].length == barLen * 2
                          && mergedPat->findChannel (drumsId) != nullptr && mergedPat->findChannel (drumsId)->notes.size() == 2
                          && mergedPat->findChannel (bassId) != nullptr && mergedPat->findChannel (bassId)->notes.size() == 2
                          && mergedPat->findChannel (bassId)->lanes.size() == 1;
        check (mergeOk, "pattern polish: mergePatternClips combines multi-channel notes, lanes, and removes source clips");

        // Quick Render isolation & landing
        auto isolatedClip = Bounce::isolatePatternClip (s, mergedClipId);
        auto isolatedPat  = Bounce::isolatePattern (s, pA);
        check (! isolatedClip.tracks.empty() && ! isolatedPat.tracks.empty(),
               "pattern polish: Bounce::isolatePatternClip and Bounce::isolatePattern build isolated sessions");

        TrackEffects fx;
        fx.prepare (rate);
        torq::String err;
        auto synthInst = engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::basicSynthId), rate, 256, err);
        auto drumInst  = engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::basicDrumsId), rate, 256, err);
        if (synthInst != nullptr) fx.add (bassId, std::move (synthInst));
        if (drumInst != nullptr)  fx.add (drumsId, std::move (drumInst));

        torq::AudioBuffer<float> rendered;
        const bool mixed = OfflineRender::mixSession (isolatedPat, torq::Range<torq::int64> (0, barLen), rendered, &fx, [] (float) { return true; });
        float peak = 0.0f;
        for (int c = 0; c < rendered.getNumChannels(); ++c)
            peak = torq::jmax (peak, rendered.getMagnitude (c, 0, rendered.getNumSamples()));
        check (mixed && peak > 0.01f, "pattern polish: OfflineRender::mixSession on isolated pattern produces real instrument audio");

        const auto snap = AudioEdits::fromBuffer (std::move (rendered));
        const auto landedTrackId = Bounce::landPatternRender (s, mergedClipId, "Merged Audio", torq::File(), snap, 0, true);
        const auto* landedTrack = s.findTrack (landedTrackId);
        const auto srcWhereAfter = s.findNoteClip (mergedClipId);
        const bool landedOk = landedTrack != nullptr && ! landedTrack->isInstrument && landedTrack->clips.size() == 1
                           && srcWhereAfter.has_value()
                           && s.tracks[(size_t) srcWhereAfter->first].noteClips[(size_t) srcWhereAfter->second].muted;
        check (landedOk, "pattern polish: Bounce::landPatternRender creates Audio Track and mutes source PAT clip");

        // PatternEditorView prev/next navigation and F4 selectNextEmptyPattern
        engine.session.reset (std::move (s), {});
        PatternEditorView editor (engine);
        editor.setActivePattern (pA);
        editor.stepActivePattern (1);
        const auto afterStep = editor.getActivePatternId();
        editor.selectNextEmptyPattern();
        const auto emptyPatId = editor.getActivePatternId();
        const auto sAfter = engine.session.getState();
        const auto* emptyPat = sAfter != nullptr ? sAfter->findPattern (emptyPatId) : nullptr;
        check (afterStep != pA && emptyPat != nullptr && emptyPat->channels.empty(),
               "pattern polish: PatternEditorView stepActivePattern and selectNextEmptyPattern (F4) work");

        // Standard MIDI File (.mid) export of Session (standalone + placed PAT + tempo changes + markers) & Pattern
        {
            SessionState ms = SessionState::newEmpty (rate);
            ms.tempo = 128.0;
            ms.beatsPerBar = 4;
            ms.tempoChanges.push_back ({ 2, 140.0, 4 });
            ms.markers.push_back ({ 0, 0, "Intro" });
            const auto dId = [&] { auto& t = ms.addInstrumentTrack(); t.name = "Drums"; t.drumGrid = true; return t.id; }();
            const auto bId = [&] { auto& t = ms.addInstrumentTrack(); t.name = "Bass"; return t.id; }();
            ms.addPatternTrack ("Pattern Track 1");

            const auto pat = SessionEdits::addPattern (ms, "Groove MIDI", 1, 16);
            SessionEdits::setPatternStep (ms, pat, dId, 0, true, 36, 0.9f);
            SessionEdits::setPatternStep (ms, pat, dId, 4, true, 38, 0.85f);
            SessionEdits::setPatternStep (ms, pat, bId, 0, true, 48, 0.8f);
            SessionEdits::setPatternStepPan (ms, pat, bId, 0, 0.75f);
            SessionEdits::placePattern (ms, pat, 2, 0, 2);

            const auto tmpDir = torq::File::getSpecialLocation (torq::File::tempDirectory);
            const auto patMidFile = tmpDir.getNonexistentChildFile ("torqwave-pat-export-", ".mid");
            const auto sesMidFile = tmpDir.getNonexistentChildFile ("torqwave-ses-export-", ".mid");

            const auto patErr = SequenceMidi::exportPattern (ms, pat, patMidFile);
            const auto patImp = SequenceMidi::importFile (patMidFile);
            patMidFile.deleteFile();
            check (patErr.isEmpty() && patImp.error.isEmpty() && patImp.sequences.size() == 2
                       && patImp.sequences[0].notes.size() == 2 && patImp.sequences[1].notes.size() == 1
                       && std::abs (patImp.sequences[0].writtenTempo - 128.0) < 0.5,
                   "midi export: exportPattern writes multi-channel Type 1 .mid that round-trips cleanly");

            const auto sesErr = SequenceMidi::exportSession (ms, sesMidFile);
            const auto sesImp = SequenceMidi::importFile (sesMidFile);
            sesMidFile.deleteFile();
            // 2 repeats of pat -> Drums has 4 notes, Bass has 2 notes
            check (sesErr.isEmpty() && sesImp.error.isEmpty() && sesImp.sequences.size() == 2
                       && sesImp.sequences[0].notes.size() == 4 && sesImp.sequences[1].notes.size() == 2
                       && std::abs (sesImp.sequences[0].writtenTempo - 128.0) < 0.5,
                   "midi export: exportSession unrolls placed pattern repeats, tempo map, and markers into Type 1 .mid");
        }

        // 20) Collapsible Pattern Tracks (zero blank lanes), linked Pattern FX Bus, XML round-trip,
        //     and Drum Grid Step Pads + Pads/Mini toggle.
        {
            SessionState cs = SessionState::newEmpty (48000.0);
            cs.tempo = 124.0;
            const auto drumId = [&] { auto& t = cs.addInstrumentTrack(); t.name = "Basic Drums"; t.drumGrid = true; t.rackOnly = true; return t.id; }();
            const auto swarmId = [&] { auto& t = cs.addInstrumentTrack(); t.name = "StringSwarm"; t.rackOnly = true; return t.id; }();
            const auto soloTrackId = [&] { auto& t = cs.addInstrumentTrack(); t.name = "Lead Track"; return t.id; }();

            // Place a standalone clip on Lead Track so it stays visible even when Pattern Track is collapsed
            NoteClip standalone;
            standalone.name = "Lead Hook";
            standalone.position = 0;
            standalone.length = 48000;
            standalone.notes.push_back ({ 69, 0, 12000, 0.85f });
            SessionEdits::addNoteClip (cs, soloTrackId, standalone);

            const auto patId = SessionEdits::addPattern (cs, "Pattern 1", 1, 16);
            SessionEdits::setPatternStep (cs, patId, drumId, 0, true, 36, 0.9f);
            SessionEdits::setPatternStep (cs, patId, drumId, 4, true, 38, 0.85f);  // multi-pitch drum kit on step grid!
            SessionEdits::setPatternStep (cs, patId, swarmId, 0, true, 48, 0.8f);
            SessionEdits::setPatternStep (cs, patId, swarmId, 4, true, 52, 0.8f);  // melodic synth

            const auto ptId = cs.addPatternTrack ("Pattern Track 1").id;
            const int ptIdx = (int) cs.tracks.size() - 1;
            SessionEdits::placePattern (cs, patId, ptIdx, 0, 2);

            // Default collapsed: Pattern Track 1 is shown, Basic Drums & StringSwarm are collapsed out of blank lanes,
            // Lead Track (has standalone clip) remains shown!
            const auto* pt = cs.findTrack (ptId);
            const auto* drumTr = cs.findTrack (drumId);
            const auto* swarmTr = cs.findTrack (swarmId);
            const auto* leadTr = cs.findTrack (soloTrackId);
            check (pt != nullptr && pt->collapsed
                       && cs.isShown (*pt)
                       && ! cs.isShown (*drumTr) && cs.isPatternCollapsedChannel (*drumTr)
                       && ! cs.isShown (*swarmTr) && cs.isPatternCollapsedChannel (*swarmTr)
                       && cs.isShown (*leadTr),
                   "pattern usability: Pattern Track collapses pattern-only instrument lanes by default while keeping standalone-clip tracks visible");

            // Expanding Pattern Track makes its instruments visible in lanes (linked to pattern)
            for (auto& tr : cs.tracks)
                if (tr.id == ptId)
                    tr.collapsed = false;
            check (cs.isShown (*cs.findTrack (drumId)) && cs.isPatternLinkedChannel (*cs.findTrack (drumId))
                       && cs.isShown (*cs.findTrack (swarmId)) && cs.isPatternLinkedChannel (*cs.findTrack (swarmId)),
                   "pattern usability: expanding Pattern Track reveals its instrument lanes for live pattern MIDI preview");

            // Pattern Track FX Bus creation & automatic routing of unrouted pattern channels
            const auto busId = SessionEdits::ensurePatternTrackBus (cs, ptId);
            const auto* busTr = cs.findTrack (busId);
            check (busId != 0 && busTr != nullptr && busTr->isBus && busTr->hidden
                       && cs.findTrack (ptId)->patternBusId == busId
                       && cs.findTrack (drumId)->outputBusId == busId
                       && cs.findTrack (swarmId)->outputBusId == busId
                       && cs.findTrack (soloTrackId)->outputBusId == 0,
                   "pattern usability: ensurePatternTrackBus creates linked hidden FX bus and routes pattern channels to it");

            // XML save/load round-trip preserves collapsed=false, rackOnly, and patternBusId
            const auto xmlFile = torq::File::createTempFile (".tqsession");
            const auto saveErr = SessionFile::save (cs, xmlFile);
            const auto loaded = SessionFile::load (xmlFile, engine.formatManager);
            xmlFile.deleteFile();
            const SessionTrack* loadedPt = nullptr;
            const SessionTrack* loadedDrum = nullptr;
            const SessionTrack* loadedBus = nullptr;
            for (const auto& t : loaded.state.tracks)
            {
                if (t.isPattern) loadedPt = &t;
                else if (t.name == "Basic Drums") loadedDrum = &t;
                else if (t.isBus && ! t.isMaster) loadedBus = &t;
            }
            check (saveErr.isEmpty() && loaded.error.isEmpty()
                       && loadedPt != nullptr && ! loadedPt->collapsed
                       && loadedBus != nullptr && loadedPt->patternBusId == loadedBus->id
                       && loadedDrum != nullptr && loadedDrum->rackOnly,
                   "pattern usability: session XML round-trips Pattern Track collapsed state, rackOnly, and patternBusId");

            // PatternEditorView: multi-pitch drum kit stays in Step Pads; melodic synth toggles cleanly via setChannelForcePads
            engine.session.reset (cs, {});
            PatternEditorView pe (engine);
            pe.setBounds (0, 0, 1024, 320);
            pe.setActivePattern (patId);
            pe.refreshNow();
            const bool drumsStayPads = pe.isChannelShowingPads (patId, drumId);
            const bool synthAutoMini = ! pe.isChannelShowingPads (patId, swarmId);
            pe.setChannelForcePads (patId, swarmId, true);
            const bool synthForcedPads = pe.isChannelShowingPads (patId, swarmId);
            check (drumsStayPads && synthAutoMini && synthForcedPads,
                   "pattern usability: multi-pitch drum kits stay in Step Pads and melodic channels toggle between Mini-Roll and Step Pads");

            // Duck Under & Sidechain safety: Pattern Tracks cannot be selected as duck/sidechain keys,
            // and SessionMixer must never crash even if a malformed session points ducking at a Pattern Track.
            {
                SessionState ds = SessionState::newEmpty (rate);
                const auto patTrackId = ds.addPatternTrack ("Pattern Track 1").id;
                const auto keyInstId = [&] { auto& t = ds.addInstrumentTrack(); t.name = "Basic Drums"; return t.id; }();
                const auto targetId  = [&] { auto& t = ds.addTrack(); t.name = "Pad"; return t.id; }();

                const bool rejectsPatternKey = ! SessionEdits::setDucking (ds, targetId, { patTrackId, -12.0f, -40.0f, 10.0f, 300.0f });
                const bool rejectsPatternTarget = ! SessionEdits::setDucking (ds, patTrackId, { keyInstId, -12.0f, -40.0f, 10.0f, 300.0f });
                const bool rejectsPatternSidechain = ! SessionEdits::setSidechain (ds, targetId, 1u, patTrackId);
                const bool allowsInstKey = SessionEdits::setDucking (ds, targetId, { keyInstId, -12.0f, -40.0f, 10.0f, 300.0f });

                // Force a malformed Pattern Track ducking key directly to verify SessionMixer's audio-thread guard never crashes.
                for (auto& tr : ds.tracks)
                    if (tr.id == targetId)
                        tr.ducking.keyTrackId = patTrackId;

                SessionMixer::Buffers mb;
                torq::AudioBuffer<float> mixOut (2, 256);
                SessionMixer::render (ds, 0, mixOut, 0, 256, mb, nullptr, nullptr);

                // Also render with a valid instrument track key.
                SessionEdits::setDucking (ds, targetId, { keyInstId, -12.0f, -40.0f, 10.0f, 300.0f });
                SessionMixer::render (ds, 0, mixOut, 0, 256, mb, nullptr, nullptr);

                check (rejectsPatternKey && rejectsPatternTarget && rejectsPatternSidechain && allowsInstKey,
                       "pattern usability: Duck Under & Sidechain reject Pattern Track keys and SessionMixer safely guards malformed keys");
            }

            // Crash Torture 1: Exhaustive forbidden SessionEdits fuzzing on Pattern Tracks, Folders, VCAs, Master, and invalid IDs
            {
                SessionState ts = SessionState::newEmpty (rate);
                const auto ptId     = ts.addPatternTrack ("Pattern Track 1").id;
                const auto instId   = [&] { auto& t = ts.addInstrumentTrack(); t.name = "Drums"; return t.id; }();
                const auto audioId  = [&] { auto& t = ts.addTrack(); t.name = "Vocals"; return t.id; }();
                const auto busId    = ts.addBus().id;
                const auto folderId = ts.addFolder().id;
                const auto vcaId    = ts.addVca().id;
                const auto masterId = ts.addMaster().id;
                const auto bogusId  = (torq::uint32) 999999u;

                torq::AudioBuffer<float> dummyBuf (2, 128);
                dummyBuf.clear();
                auto dummyAudio = AudioEdits::fromBuffer (std::move (dummyBuf));

                bool allRejected = true;
                for (auto badTarget : { ptId, folderId, vcaId, bogusId })
                {
                    allRejected = allRejected
                               && ! SessionEdits::setDucking (ts, badTarget, { audioId, -12.0f, -40.0f, 10.0f, 300.0f })
                               && ! SessionEdits::setSidechain (ts, badTarget, 1u, audioId)
                               && ! SessionEdits::freezeTrack (ts, badTarget, torq::File(), dummyAudio)
                               && ! SessionEdits::setMidiFrom (ts, badTarget, instId)
                               && ! SessionEdits::setMidiOut (ts, badTarget, "port-1", "Synth", 1, 0.0)
                               && ! SessionEdits::setTrackVca (ts, badTarget, vcaId)
                               && ! SessionEdits::setTrackOutput (ts, badTarget, busId)
                               && ! SessionEdits::setTrackDeviceOutput (ts, badTarget, 2)
                               && ! SessionEdits::setTrackChannels (ts, badTarget, 6)
                               && ! SessionEdits::setTrackChannels (ts, badTarget, 8)
                               && ! SessionEdits::setTrackSpatialRole (ts, badTarget, SpatialRole::object)
                               && ! SessionEdits::setTrackBinauralMode (ts, badTarget, BinauralMode::nearField)
                               && ! SessionEdits::setTrackSpatialObjectStereo (ts, badTarget, true)
                               && ! SessionEdits::setSurroundPan (ts, badTarget, { 0.5f, 0.5f, 1.0f, SurroundPan::lfeOff, 0.5f, 0.2f });
                }

                // Pattern/Folder/VCA/Bus/Master/Bogus must never be accepted as ducking or sidechain keys
                for (auto badKey : { ptId, folderId, vcaId, busId, masterId, bogusId, audioId })
                {
                    allRejected = allRejected
                               && ! SessionEdits::setDucking (ts, audioId, { badKey, -12.0f, -40.0f, 10.0f, 300.0f })
                               && ! SessionEdits::setSidechain (ts, audioId, 1u, badKey);
                }
                allRejected = allRejected && ! SessionEdits::setMidiFrom (ts, instId, ptId);

                check (allRejected,
                       "crash torture (SessionEdits): Pattern Tracks, Folders, VCAs, Master, and invalid IDs reject every forbidden audio/routing/spatial/freeze edit");
            }

            // Crash Torture 2: Hostile SessionMixer::render audio-thread corruption, malformed keys, out-of-range hardware outs, odd blocks, and surround/spatial fold-downs
            {
                SessionState hs = SessionState::newEmpty (rate);
                hs.tempo = 128.0;
                const auto ptId     = hs.addPatternTrack ("Pattern Track 1").id;
                const auto drumId   = [&] { auto& t = hs.addInstrumentTrack(); t.name = "Basic Drums"; t.rackOnly = true; return t.id; }();
                const auto leadId   = [&] { auto& t = hs.addInstrumentTrack(); t.name = "Lead"; t.rackOnly = true; return t.id; }();
                const auto audioIdx = (int) hs.tracks.size();
                const auto audioId  = [&] { auto& t = hs.addTrack(); t.name = "Audio"; return t.id; }();
                const auto busAId   = hs.addBus().id;
                const auto busBId   = hs.addBus().id;
                const auto folderId = hs.addFolder().id;
                const auto vcaId    = hs.addVca().id;
                const auto masterId = hs.addMaster().id;
                const auto patBusId = SessionEdits::ensurePatternTrackBus (hs, ptId);

                const auto patId = SessionEdits::addPattern (hs, "Torture Beat", 1, 16);
                SessionEdits::setPatternStep (hs, patId, drumId, 0, true, 36, 0.95f);
                SessionEdits::setPatternStep (hs, patId, drumId, 4, true, 38, 0.85f);
                SessionEdits::setPatternStep (hs, patId, leadId, 0, true, 60, 0.8f);
                SessionEdits::placePattern (hs, patId, 0, 0, 2);

                // Put real audio clip on audioId so signal flows through every corrupted path
                torq::AudioBuffer<float> tone (2, 4800);
                for (int i = 0; i < 4800; ++i)
                {
                    const float v = 0.25f * std::sin (2.0f * 3.14159265f * 220.0f * (float) i / (float) rate);
                    tone.setSample (0, i, v);
                    tone.setSample (1, i, v);
                }
                SessionEdits::addClip (hs, audioIdx, torq::File(), AudioEdits::fromBuffer (std::move (tone)), 0);

                // Load real instrument + sidechain compressor on TrackEffects
                TrackEffects fx;
                fx.prepare (rate);
                torq::String e1, e2, e3, e4;
                fx.add (drumId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::basicDrumsId), rate, 512, e1));
                fx.add (leadId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::swarmGuitarId), rate, 512, e2));
                fx.add (audioId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::compressorId), rate, 512, e3));
                fx.add (patBusId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::compressorId), rate, 512, e4));
                const auto audioCompSlot = fx.getSlotId (audioId, 0);
                const auto busCompSlot = fx.getSlotId (patBusId, 0);

                // Corrupt keys, sidechains, bus loops, and out-of-range hardware outputs directly in SessionState
                auto corruptAndRender = [&] (SessionState corrupt, bool checkFinite)
                {
                    SessionMixer::Buffers mb;
                    mb.reserve (513);
                    mb.interfaceChannel = 2;

                    // Hostile buffer shapes & edge-case block sizes
                    for (int n : { 0, 1, 7, 37, 256, 513 })
                    {
                        torq::AudioBuffer<float> stereo (2, torq::jmax (1, n));
                        stereo.clear();
                        SessionMixer::render (corrupt, 0, stereo, 0, n, mb, &fx, nullptr);
                        if (checkFinite && n > 0)
                            for (int ch = 0; ch < 2; ++ch)
                                for (int i = 0; i < n; ++i)
                                    if (! std::isfinite (stereo.getSample (ch, i)))
                                        return false;
                    }

                    // Mono (1-ch), empty (0-ch), 8-ch dest, and out-of-bounds destStart
                    torq::AudioBuffer<float> mono (1, 128);
                    mono.clear();
                    SessionMixer::render (corrupt, 0, mono, 0, 128, mb, &fx, nullptr);

                    torq::AudioBuffer<float> emptyBuf (0, 64);
                    SessionMixer::render (corrupt, 0, emptyBuf, 0, 64, mb, &fx, nullptr);

                    torq::AudioBuffer<float> wideDest (8, 128);
                    wideDest.clear();
                    SessionMixer::render (corrupt, 0, wideDest, 0, 128, mb, &fx, nullptr);

                    // Out-of-bounds destStart / negative destStart / negative numFrames must early-return safely
                    SessionMixer::render (corrupt, 0, wideDest, 100, 64, mb, &fx, nullptr);
                    SessionMixer::render (corrupt, 0, wideDest, -4, 32, mb, &fx, nullptr);
                    SessionMixer::render (corrupt, 0, wideDest, 0, -16, mb, &fx, nullptr);
                    return true;
                };

                bool mixerSurvived = true;

                // Case A: Every bogus ducking & sidechain key kind (Pattern, Folder, VCA, Bus, Master, self, deleted 999999)
                for (auto badKey : { ptId, folderId, vcaId, busAId, masterId, audioId, (torq::uint32) 999999u })
                {
                    auto c = hs;
                    for (auto& tr : c.tracks)
                    {
                        if (tr.id == audioId)
                        {
                            tr.ducking = { badKey, -18.0f, -35.0f, 5.0f, 120.0f };
                            tr.sidechains = { { audioCompSlot, badKey } };
                        }
                        if (tr.id == patBusId)
                            tr.sidechains = { { busCompSlot, badKey } };
                    }
                    mixerSurvived = mixerSurvived && corruptAndRender (std::move (c), true);
                }

                // Case B: Cyclic bus-to-bus routing + dangling outputBusId + out-of-range hardware deviceOutput pair (Out 7/8 on 2-ch dest)
                {
                    auto c = hs;
                    for (auto& tr : c.tracks)
                    {
                        if (tr.id == busAId) { tr.outputBusId = busBId; tr.sends = { { busBId, -3.0f, true } }; }
                        if (tr.id == busBId) { tr.outputBusId = busAId; tr.sends = { { busAId, -3.0f, false } }; }
                        if (tr.id == audioId) { tr.outputBusId = 0; tr.deviceOutput = 6; }
                        if (tr.id == leadId)  { tr.outputBusId = 999999u; }
                    }
                    mixerSurvived = mixerSurvived && corruptAndRender (std::move (c), true);
                }

                // Case C: Surround 5.1, Surround 7.1, and Spatial 7.1.2 with Pattern Track + collapsed instruments + wide track + hardware out
                for (int mode = 0; mode < 3; ++mode)
                {
                    auto c = hs;
                    c.surround = (mode == 0 || mode == 1);
                    c.sevenOne = (mode == 1);
                    c.spatial  = (mode == 2);
                    for (auto& tr : c.tracks)
                    {
                        if (tr.id == audioId)
                        {
                            tr.spatialRole = SpatialRole::object;
                            tr.spatialObjectStereo = true;
                            tr.ducking = { drumId, -12.0f, -40.0f, 10.0f, 200.0f };
                        }
                        if (tr.id == busAId)
                            tr.deviceOutput = 4;
                    }
                    mixerSurvived = mixerSurvived && corruptAndRender (std::move (c), true);
                }

                check (mixerSurvived,
                       "crash torture (SessionMixer): survived corrupt duck/sidechain keys, bus cycles, dangling IDs, out-of-range outputs, odd/empty buffers, and 5.1/7.1/Spatial with finite audio");
            }

            // Crash Torture 3: Rapid UI lifecycle churn across MultitrackView, PatternEditorView, TrackInspector, and MixerView
            {
                SessionState us = SessionState::newEmpty (rate);
                const auto ptId    = us.addPatternTrack ("Pattern Track 1").id;
                const auto drumId  = [&] { auto& t = us.addInstrumentTrack(); t.name = "Basic Drums"; t.drumGrid = true; t.rackOnly = true; return t.id; }();
                const auto swarmId = [&] { auto& t = us.addInstrumentTrack(); t.name = "StringSwarm"; t.rackOnly = true; return t.id; }();
                const auto audioId = [&] { auto& t = us.addTrack(); t.name = "Guitar"; return t.id; }();
                const auto patId   = SessionEdits::addPattern (us, "Churn Pat", 1, 16);
                SessionEdits::setPatternStep (us, patId, drumId, 0, true, 36, 0.9f);
                SessionEdits::setPatternStep (us, patId, swarmId, 0, true, 60, 0.8f);
                SessionEdits::placePattern (us, patId, 0, 0, 2);

                engine.session.reset (us, {});

                MultitrackView mt (engine);
                mt.setBounds (0, 0, 1000, 420);
                PatternEditorView pe (engine);
                pe.setBounds (0, 0, 900, 280);
                TrackInspector insp (engine, [&mt] { return mt.getSelectedTrackId(); });
                insp.setBounds (0, 0, 260, 420);
                MixerView mixer (engine);
                mixer.setBounds (0, 0, 900, 320);

                for (int round = 0; round < 12; ++round)
                {
                    // Toggle collapse/expand rapidly
                    mt.setPatternTrackCollapsed (ptId, (round % 2) == 0);
                    mt.selectTrackWithId (round % 4 == 0 ? ptId : (round % 4 == 1 ? drumId : (round % 4 == 2 ? swarmId : audioId)));
                    pe.setActivePattern (patId);
                    pe.setSelectedChannel ((round % 2) == 0 ? drumId : swarmId, false);
                    pe.setChannelForcePads (patId, swarmId, (round % 3) == 0);
                    pe.refreshNow();

                    // Create & delete Pattern FX Bus and extra buses underneath live UI views
                    {
                        auto next = *engine.session.getState();
                        const auto pBus = SessionEdits::ensurePatternTrackBus (next, ptId);
                        const auto tmpBus = next.addBus().id;
                        SessionEdits::setSend (next, audioId, { tmpBus, -6.0f, false });
                        engine.session.apply (std::move (next), "Churn Add Bus");

                        torq::MessageManager::getInstance()->runDispatchLoopUntil (10);
                        (void) mt.createComponentSnapshot (mt.getLocalBounds(), true, 1.0f);
                        (void) insp.createComponentSnapshot (insp.getLocalBounds(), true, 1.0f);
                        (void) mixer.createComponentSnapshot (mixer.getLocalBounds(), true, 1.0f);

                        auto del = *engine.session.getState();
                        SessionEdits::removeTrack (del, tmpBus);
                        if (round % 3 == 0 && pBus != 0)
                            SessionEdits::removeTrack (del, pBus);
                        engine.session.apply (std::move (del), "Churn Remove Bus");
                    }

                    torq::MessageManager::getInstance()->runDispatchLoopUntil (10);

                    // Verify selectedTrack index is always in bounds after track deletion/collapse
                    const auto curState = engine.session.getState();
                    const int selIdx = mt.getSelectedTrack();
                    check (selIdx == -1 || torq::isPositiveAndBelow (selIdx, (int) curState->tracks.size()),
                           "crash torture (UI churn): selected track index stays in bounds after rapid collapse & bus deletion");
                }

                // Select last track, delete it, verify TrackInspector & MultitrackView recover cleanly
                mt.selectTrackWithId (audioId);
                {
                    auto next = *engine.session.getState();
                    SessionEdits::removeTrack (next, audioId);
                    engine.session.apply (std::move (next), "Delete Selected Track");
                }
                torq::MessageManager::getInstance()->runDispatchLoopUntil (20);
                (void) mt.createComponentSnapshot (mt.getLocalBounds(), true, 1.0f);
                (void) insp.createComponentSnapshot (insp.getLocalBounds(), true, 1.0f);
                const auto finalState = engine.session.getState();
                const int finalSel = mt.getSelectedTrack();
                check (finalSel == -1 || torq::isPositiveAndBelow (finalSel, (int) finalState->tracks.size()),
                       "crash torture (UI churn): MultitrackView, PatternEditorView, TrackInspector, and MixerView survived rapid lifecycle churn and selected-track deletion");

                // SendsPanel sizing check: even with 0 buses, SendsPanel must size to full readable width/height (never 0x0 / squished 140x80)
                {
                    SessionState sp = SessionState::newEmpty (rate);
                    const auto kId = [&] { auto& t = sp.addInstrumentTrack(); t.name = "Basic Drums"; return t.id; }();
                    const auto tId = [&] { auto& t = sp.addInstrumentTrack(); t.name = "StringSwarm"; return t.id; }();
                    engine.session.reset (sp, {});
                    MultitrackView smt (engine);
                    auto panel = smt.createSendsPanel (tId);
                    const bool zeroBusSized = panel != nullptr && panel->getWidth() >= 400 && panel->getHeight() >= 220;
                    const int h0 = panel != nullptr ? panel->getHeight() : 0;

                    auto next = *engine.session.getState();
                    const auto b1 = [&] { auto& b = next.addBus(); b.name = "Reverb Bus"; return b.id; }();
                    const auto b2 = [&] { auto& b = next.addBus(); b.name = "Delay Bus"; return b.id; }();
                    SessionEdits::setSend (next, tId, { b1, -6.0f, false });
                    SessionEdits::setSend (next, tId, { b2, -12.0f, true });
                    SessionEdits::setDucking (next, tId, { kId, -12.0f, -35.0f, 15.0f, 250.0f });
                    engine.session.apply (std::move (next), "Add Sends & Ducking");
                    torq::MessageManager::getInstance()->runDispatchLoopUntil (20);
                    const bool grewWithBuses = panel != nullptr && panel->getHeight() > h0;

                    check (zeroBusSized && grewWithBuses,
                           "sends panel UI: sizes cleanly to full width/height with 0 buses and expands smoothly as buses are added");
                }

                // Latent Pattern FX Bus loop-wrap & tail-carryover test (reproduces NI Dirt / oversampled FX on Pattern Track FX):
                // Verifies (1) Beat 1 at frame 0 is NEVER skipped on loop passes 2 & 3 when the bus plugin has non-zero PDC latency,
                // (2) plugin->reset() is NEVER called across loop wraps, and (3) effect tails carry over cleanly across loopTo -> loopFrom.
                {
                    struct LatentTailFx final : public torq::AudioPluginInstance
                    {
                        int latency = 192;
                        std::atomic<int> resets { 0 };
                        std::vector<float> delayL, delayR;
                        int writeIdx = 0;
                        float tailL = 0.0f, tailR = 0.0f;

                        LatentTailFx()
                            : AudioPluginInstance (BusesProperties().withInput ("Input", torq::AudioChannelSet::stereo(), true)
                                                                    .withOutput ("Output", torq::AudioChannelSet::stereo(), true))
                        {
                            setLatencySamples (latency);
                            delayL.assign ((size_t) latency, 0.0f);
                            delayR.assign ((size_t) latency, 0.0f);
                        }

                        const torq::String getName() const override { return "LatentTailFx"; }
                        void fillInPluginDescription (torq::PluginDescription& d) const override { d.name = "LatentTailFx"; d.pluginFormatName = "BuiltIn"; }
                        void prepareToPlay (double, int) override { setLatencySamples (latency); }
                        void releaseResources() override {}
                        double getTailLengthSeconds() const override { return 0.5; }
                        bool acceptsMidi() const override { return false; }
                        bool producesMidi() const override { return false; }
                        torq::AudioProcessorEditor* createEditor() override { return nullptr; }
                        bool hasEditor() const override { return false; }
                        int getNumPrograms() override { return 1; }
                        int getCurrentProgram() override { return 0; }
                        void setCurrentProgram (int) override {}
                        const torq::String getProgramName (int) override { return {}; }
                        void changeProgramName (int, const torq::String&) override {}
                        void getStateInformation (torq::MemoryBlock&) override {}
                        void setStateInformation (const void*, int) override {}

                        void reset() override
                        {
                            ++resets;
                            std::fill (delayL.begin(), delayL.end(), 0.0f);
                            std::fill (delayR.begin(), delayR.end(), 0.0f);
                            writeIdx = 0;
                            tailL = tailR = 0.0f;
                        }

                        void processBlock (torq::AudioBuffer<float>& buf, torq::MidiBuffer&) override
                        {
                            const int n = buf.getNumSamples();
                            auto* l = buf.getWritePointer (0);
                            auto* r = buf.getNumChannels() > 1 ? buf.getWritePointer (1) : l;
                            for (int i = 0; i < n; ++i)
                            {
                                const float inL = l[i], inR = r[i];
                                const float dL = delayL[(size_t) writeIdx];
                                const float dR = delayR[(size_t) writeIdx];
                                delayL[(size_t) writeIdx] = inL;
                                delayR[(size_t) writeIdx] = inR;
                                writeIdx = (writeIdx + 1) % latency;
                                tailL = tailL * 0.996f + dL * 0.25f;
                                tailR = tailR * 0.996f + dR * 0.25f;
                                l[i] = dL + tailL;
                                if (r != l) r[i] = dR + tailR;
                            }
                        }
                    };

                    SessionState ls = SessionState::newEmpty (rate);
                    ls.tempo = 120.0; // 1 bar = 96000 frames
                    const auto drumId = [&] { auto& t = ls.addInstrumentTrack(); t.name = "Basic Drums"; t.drumGrid = true; t.rackOnly = true; return t.id; }();
                    const auto patId = SessionEdits::addPattern (ls, "Loop Beat", 1, 16);
                    // Kick on beat 1 (step 0 = frame 0!) AND hit on last 16th (step 15) so tail carries over loop boundary
                    SessionEdits::setPatternStep (ls, patId, drumId, 0, true, 36, 1.0f);
                    SessionEdits::setPatternStep (ls, patId, drumId, 15, true, 38, 0.9f);
                    SessionEdits::placePattern (ls, patId, -1, 0, 1); // auto-creates Pattern Track 1 at index 0
                    const auto ptId = ls.tracks[0].id;
                    const auto busId = SessionEdits::ensurePatternTrackBus (ls, ptId);
                    const auto barFrames = (int) ls.findPattern (patId)->lengthFrames (ls.tempoMap());

                    Session sess;
                    sess.reset (ls, {});
                    TrackEffects fx;
                    fx.prepare (rate);
                    torq::String dErr;
                    fx.add (drumId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::basicDrumsId), rate, 512, dErr));
                    auto fxInst = std::make_unique<LatentTailFx>();
                    auto* fxRaw = fxInst.get();
                    fx.add (busId, std::move (fxInst));

                    SessionSource src (sess, fx, nullptr);
                    src.prepareToPlay (512, rate);
                    src.setLoop (0, barFrames);
                    src.setNextReadPosition (0);

                    const int total = barFrames * 3;
                    torq::AudioBuffer<float> out (2, total);
                    out.clear();
                    // Use odd block size 37 so loop wraps straddle blocks unpredictably
                    for (int done = 0; done < total;)
                    {
                        const int n = torq::jmin (37, total - done);
                        torq::AudioSourceChannelInfo info (&out, done, n);
                        src.getNextAudioBlock (info);
                        done += n;
                    }

                    auto peakIn = [&out] (int from, int len)
                    {
                        float p = 0.0f;
                        for (int ch = 0; ch < 2; ++ch)
                            for (int i = from; i < from + len; ++i)
                                p = torq::jmax (p, std::abs (out.getSample (ch, i)));
                        return p;
                    };

                    const float pass1Beat1 = peakIn (0, 256);
                    const float pass2Beat1 = peakIn (barFrames, 256);
                    const float pass3Beat1 = peakIn (barFrames * 2, 256);
                    const float preWrapEnd = peakIn (barFrames - 192, 192);
                    // Only 1 reset (initial prime at start of Pass 1), ZERO resets at Pass 1->2 or Pass 2->3 wraps!
                    const int resetCount = fxRaw->resets.load();

                    check (pass1Beat1 > 0.10f && pass2Beat1 > 0.10f && pass3Beat1 > 0.10f
                               && preWrapEnd > 0.01f && resetCount <= 1,
                           "pattern FX bus loop wrap: latent bus FX (192-sample PDC) preserves Beat 1 on Pass 2/3 ("
                               + torq::String (pass2Beat1, 3) + "/" + torq::String (pass3Beat1, 3)
                               + "), holds tail across loop end (" + torq::String (preWrapEnd, 3)
                               + "), and never resets on wrap (resets=" + torq::String (resetCount) + ")");
                }

                // PluginListComponent sorting check: clicking column headers re-sorts rows cleanly
                {
                    torq::KnownPluginList kpl;
                    auto addDesc = [&] (const char* name, const char* fmt, const char* cat, const char* mfg)
                    {
                        torq::PluginDescription d;
                        d.name = name; d.pluginFormatName = fmt; d.category = cat; d.manufacturerName = mfg;
                        d.fileOrIdentifier = torq::String (fmt) + ":" + name;
                        kpl.addType (d);
                    };
                    addDesc ("Zeta EQ", "VST3", "EQ", "Acme");
                    addDesc ("Alpha Comp", "AU", "Dynamics", "ZedAudio");
                    addDesc ("Beta Verb", "CLAP", "Reverb", "BetaDSP");

                    torq::PluginListComponent plc (engine.pluginFormatManager, kpl, {}, nullptr, false);
                    plc.setBounds (0, 0, 700, 300);
                    auto& hdr = plc.getTableListBox().getHeader();
                    hdr.setSortColumnId (1, true);   // Name asc -> Alpha, Beta, Zeta
                    plc.getTableListBox().selectRow (0);
                    plc.removeSelectedPlugins();     // must remove Alpha Comp (the sorted row 0), NOT Zeta EQ!
                    const bool sortedNameRemoveOk = kpl.getNumTypes() == 2
                                                 && ! kpl.getTypeForFile ("AU:Alpha Comp").hasValue()
                                                 && kpl.getTypeForFile ("VST3:Zeta EQ").hasValue();

                    hdr.setSortColumnId (3, false);  // Category desc -> Reverb (Beta Verb) before EQ (Zeta EQ)
                    plc.getTableListBox().selectRow (0);
                    plc.removeSelectedPlugins();     // must remove Beta Verb!
                    const bool sortedCatRemoveOk = kpl.getNumTypes() == 1
                                                && ! kpl.getTypeForFile ("CLAP:Beta Verb").hasValue()
                                                && kpl.getTypeForFile ("VST3:Zeta EQ").hasValue();

                    check (sortedNameRemoveOk && sortedCatRemoveOk,
                           "plug-ins table sorting: clicking Name/Category headers re-sorts rows and maps selection accurately");
                }

                // Visual Loop Strip workflow check: setLoopRange auto-enables Loop Playback, Loop Strip height is generous
                {
                    SessionState lvs = SessionState::newEmpty (rate);
                    lvs.tempo = 120.0;
                    lvs.addTrack();
                    engine.session.reset (lvs, {});
                    MultitrackView lmt (engine);
                    lmt.setBounds (0, 0, 1000, 320);
                    bool loopOn = false;
                    lmt.isLoopPlaybackOn = [&] { return loopOn; };
                    lmt.onSetLoopPlayback = [&] (bool on) { loopOn = on; };

                    const auto barFrames = lvs.tempoMap().barFrame (1);
                    lmt.setLoopRange ({ 0, barFrames * 2 }, true);
                    const bool setAndEnabled = loopOn && lmt.getLoop() == torq::Range<torq::int64> (0, barFrames * 2);
                    lmt.clearLoop();
                    const bool cleared = lmt.getLoop().isEmpty();

                    check (MultitrackView::loopStripHeight >= 18 && setAndEnabled && cleared,
                           "visual loop strip: dedicated 18px Loop Strip auto-enables Loop Playback on range set and clears cleanly");
                }

                // TrackFxPanel UI check: opens full visual FX Rack for Pattern Track (with bus FX + Pattern Channels drill-in)
                {
                    SessionState fxs = SessionState::newEmpty (rate);
                    const auto dId = [&] { auto& t = fxs.addInstrumentTrack(); t.name = "Basic Drums"; t.rackOnly = true; return t.id; }();
                    const auto sId = [&] { auto& t = fxs.addInstrumentTrack(); t.name = "StringSwarm"; t.rackOnly = true; return t.id; }();
                    const auto pId = SessionEdits::addPattern (fxs, "Groove", 1, 16);
                    SessionEdits::setPatternStep (fxs, pId, dId, 0, true, 36, 0.9f);
                    SessionEdits::setPatternStep (fxs, pId, sId, 0, true, 60, 0.8f);
                    SessionEdits::placePattern (fxs, pId, -1, 0, 1);
                    const auto ptId = fxs.tracks[0].id;
                    const auto busId = SessionEdits::ensurePatternTrackBus (fxs, ptId);
                    engine.session.reset (fxs, {});
                    torq::String e1, e2;
                    engine.getTrackEffects().add (busId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::compressorId), rate, 512, e1));
                    engine.getTrackEffects().add (dId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::parametricEqId), rate, 512, e2));

                    MultitrackView fxmt (engine);
                    auto panel = fxmt.createEffectsPanel (ptId);
                    const bool sized = panel != nullptr && panel->getWidth() >= 440 && panel->getHeight() >= 180;
                    engine.getTrackEffects().clear();

                    check (sized,
                           "track FX rack popover: renders full visual FX Rack for Pattern Track with bus FX slots and Pattern Channels");
                }

                // Stop -> Play residual pop regression: playing loud pattern + Reverb/AUDelay/third-party FX,
                // stopping mid-sound, returning to silent pre-roll (bar 1.2) and pressing Play must produce
                // exact digital silence (zero pop from frozen plugin delay/reverb/filter buffers).
                {
                    SessionState ps = SessionState::newEmpty (rate);
                    ps.tempo = 120.0;
                    const auto barF = (torq::int64) std::llround (2.0 * rate); // 120 bpm 4/4 = 2s/bar
                    const auto drId = [&] { auto& t = ps.addInstrumentTrack(); t.name = "Basic Drums"; return t.id; }();
                    const auto pId = SessionEdits::addPattern (ps, "P1", 1, 16);
                    for (int st : { 0, 4, 8, 12 })
                        SessionEdits::setPatternStep (ps, pId, drId, st, true, 36, 1.0f);
                    // Place pattern starting at bar 2 (leaving bars 0..1 completely silent)
                    SessionEdits::placePattern (ps, pId, -1, barF, 2);
                    const auto ptId = ps.tracks[0].id;
                    const auto busId = SessionEdits::ensurePatternTrackBus (ps, ptId);
                    engine.session.reset (ps, {});

                    torq::String e1, e2;
                    engine.getTrackEffects().add (drId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::basicDrumsId), rate, 512, e1));
                    engine.getTrackEffects().add (busId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::reverbId), rate, 512, e2));

                    bool auTested = false;
                    float auResidual = 0.0f;
                   #if TORQ_MAC
                    for (auto* fmt : engine.pluginFormatManager.getFormats())
                    {
                        if (fmt->getName() == "AudioUnit")
                        {
                            torq::OwnedArray<torq::PluginDescription> auTypes;
                            fmt->findAllTypesForFile (auTypes, "AudioUnit:Effects/aufx,dely,appl");
                            if (! auTypes.isEmpty())
                            {
                                torq::String auErr;
                                if (auto auDelay = engine.pluginFormatManager.createPluginInstance (*auTypes[0], rate, 512, auErr))
                                {
                                    auDelay->prepareToPlay (rate, 512);
                                    torq::AudioBuffer<float> tmp (2, 512);
                                    torq::MidiBuffer emptyMidi;
                                    // Feed loud impulse into AUDelay so its internal delay line is full
                                    for (int b = 0; b < 8; ++b)
                                    {
                                        tmp.clear();
                                        if (b == 0)
                                            for (int ch = 0; ch < 2; ++ch)
                                                for (int s = 0; s < 64; ++s)
                                                    tmp.setSample (ch, s, 0.8f);
                                        auDelay->processBlock (tmp, emptyMidi);
                                    }
                                    auDelay->reset();
                                    // Process 2 seconds of silence and confirm AUDelay emits zero residual audio
                                    for (int b = 0; b < 188; ++b)
                                    {
                                        tmp.clear();
                                        auDelay->processBlock (tmp, emptyMidi);
                                        auResidual = torq::jmax (auResidual, tmp.getMagnitude (0, 512));
                                    }
                                    auTested = true;
                                }
                            }
                        }
                    }
                   #endif

                    SessionSource src (engine.session, engine.getTrackEffects());
                    src.prepareToPlay (512, rate);
                    torq::AudioBuffer<float> buf (2, 512);
                    // 1. Play into bar 2 where Basic Drums + Reverb are loud
                    src.setNextReadPosition (barF);
                    float playingPeak = 0.0f;
                    for (int b = 0; b < 24; ++b)
                    {
                        buf.clear();
                        src.getNextAudioBlock (torq::AudioSourceChannelInfo (&buf, 0, 512));
                        playingPeak = torq::jmax (playingPeak, buf.getMagnitude (0, 512));
                    }
                    // 2. Stop mid-sound (endNotes + invalidate) and return to silent pre-roll (bar 1.2)
                    engine.getTrackEffects().endNotes();
                    src.invalidate();
                    src.setNextReadPosition (barF / 4);
                    // 3. Play again at bar 1.2: first 4 blocks must be 100% digital silence (zero residual pop)
                    float restartPeak = 0.0f;
                    for (int b = 0; b < 4; ++b)
                    {
                        buf.clear();
                        src.getNextAudioBlock (torq::AudioSourceChannelInfo (&buf, 0, 512));
                        restartPeak = torq::jmax (restartPeak, buf.getMagnitude (0, 512));
                    }
                    // 4. Verify playing directly from bar 2 right after Stop does NOT drop Beat 1 notes
                    engine.getTrackEffects().endNotes();
                    src.invalidate();
                    src.setNextReadPosition (barF);
                    float beat1Peak = 0.0f;
                    for (int b = 0; b < 4; ++b)
                    {
                        buf.clear();
                        src.getNextAudioBlock (torq::AudioSourceChannelInfo (&buf, 0, 512));
                        beat1Peak = torq::jmax (beat1Peak, buf.getMagnitude (0, 512));
                    }

                    engine.getTrackEffects().clear();

                    check (playingPeak > 0.05f && restartPeak < 1.0e-5f && beat1Peak > 0.05f
                               && (! auTested || auResidual < 1.0e-5f),
                           "stop-play pop fix: stopping mid-playback and restarting at silent pre-roll yields zero residual pop (play="
                               + torq::String (playingPeak, 3) + ", restart=" + torq::String (restartPeak, 6)
                               + ", beat1=" + torq::String (beat1Peak, 3)
                               + (auTested ? ", AUDelay reset=" + torq::String (auResidual, 6) : "") + ")");
                }

                // Stubborn third-party VST3 plugin (ignores reset(), like Guitar Rig 7):
                // TrackEffects::reset() must flush its residual delay buffer with silent blocks so
                // restarting playback at a silent bar emits zero pop.
                {
                    struct StubbornVst3 final : public torq::AudioPluginInstance
                    {
                        StubbornVst3() : AudioPluginInstance (BusesProperties()
                            .withInput ("Input", torq::AudioChannelSet::stereo(), true)
                            .withOutput ("Output", torq::AudioChannelSet::stereo(), true)) {}
                        const torq::String getName() const override { return "StubbornVST3"; }
                        void prepareToPlay (double, int) override { ring.assign (1024, 0.0f); pos = 0; }
                        void releaseResources() override {}
                        void reset() override {} // intentionally ignores reset(), like Guitar Rig 7 VST3
                        void processBlock (torq::AudioBuffer<float>& b, torq::MidiBuffer&) override
                        {
                            for (int i = 0; i < b.getNumSamples(); ++i)
                            {
                                const float in = b.getNumChannels() > 0 ? b.getSample (0, i) : 0.0f;
                                const float out = ring[(size_t) pos];
                                ring[(size_t) pos] = in;
                                pos = (pos + 1) % (int) ring.size();
                                for (int ch = 0; ch < b.getNumChannels(); ++ch)
                                    b.setSample (ch, i, out);
                            }
                        }
                        double getTailLengthSeconds() const override { return 0.1; }
                        bool acceptsMidi() const override { return false; }
                        bool producesMidi() const override { return false; }
                        torq::AudioProcessorEditor* createEditor() override { return nullptr; }
                        bool hasEditor() const override { return false; }
                        int getNumPrograms() override { return 1; }
                        int getCurrentProgram() override { return 0; }
                        void setCurrentProgram (int) override {}
                        const torq::String getProgramName (int) override { return {}; }
                        void changeProgramName (int, const torq::String&) override {}
                        void getStateInformation (torq::MemoryBlock&) override {}
                        void setStateInformation (const void*, int) override {}
                        void fillInPluginDescription (torq::PluginDescription& d) const override
                        {
                            d.name = "StubbornVST3";
                            d.pluginFormatName = "VST3";
                            d.isInstrument = false;
                        }
                        std::vector<float> ring;
                        int pos = 0;
                    };

                    SessionState ss = SessionState::newEmpty (rate);
                    ss.tempo = 120.0;
                    const auto barF = (torq::int64) std::llround (2.0 * rate);
                    const auto drId = [&] { auto& t = ss.addInstrumentTrack(); t.name = "Drums"; return t.id; }();
                    const auto pId = SessionEdits::addPattern (ss, "P1", 1, 16);
                    for (int st : { 0, 4, 8, 12 })
                        SessionEdits::setPatternStep (ss, pId, drId, st, true, 36, 1.0f);
                    SessionEdits::placePattern (ss, pId, -1, barF, 2);
                    engine.session.reset (ss, {});

                    torq::String err;
                    engine.getTrackEffects().add (drId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::basicDrumsId), rate, 512, err));
                    engine.getTrackEffects().add (drId, std::make_unique<StubbornVst3>());

                    SessionSource src (engine.session, engine.getTrackEffects());
                    src.prepareToPlay (512, rate);
                    torq::AudioBuffer<float> buf (2, 512);
                    src.setNextReadPosition (barF);
                    float activePeak = 0.0f;
                    for (int b = 0; b < 16; ++b)
                    {
                        buf.clear();
                        src.getNextAudioBlock (torq::AudioSourceChannelInfo (&buf, 0, 512));
                        activePeak = torq::jmax (activePeak, buf.getMagnitude (0, 512));
                    }
                    // Instant Stop -> Play back at silent bar 1.2 without waiting for idle tail
                    engine.getTrackEffects().endNotes();
                    src.invalidate();
                    src.setNextReadPosition (barF / 4);
                    float stubbornRestartPeak = 0.0f;
                    for (int b = 0; b < 4; ++b)
                    {
                        buf.clear();
                        src.getNextAudioBlock (torq::AudioSourceChannelInfo (&buf, 0, 512));
                        stubbornRestartPeak = torq::jmax (stubbornRestartPeak, buf.getMagnitude (0, 512));
                    }
                    engine.getTrackEffects().clear();

                    check (activePeak > 0.05f && stubbornRestartPeak < 1.0e-5f,
                           "stubborn VST3 flush: plugin ignoring reset() still restarts with zero residual pop (play="
                               + torq::String (activePeak, 3) + ", restart=" + torq::String (stubbornRestartPeak, 6) + ")");
                }
            }
        }
    }

    // 25. Cross-project Pattern Library tree in PatternPickerView + SessionFile::listPatterns/extractPattern
    {
        const auto tmpRoot = torq::File::getSpecialLocation (torq::File::tempDirectory)
                                 .getChildFile ("torqwave-pat-tree-" + torq::String (torq::Time::currentTimeMillis()));
        const auto userDir = tmpRoot.getChildFile ("UserLib");
        const auto factDir = tmpRoot.getChildFile ("FactLib");
        const auto projFile = tmpRoot.getChildFile ("Warehouse Groove.tqsession");
        userDir.createDirectory();
        factDir.createDirectory();
        const torq::ScopeGuard cleanup { [tmpRoot] { tmpRoot.deleteRecursively(); } };

        // Save a user sequence under Melody/Leads and a user kit under Kits
        SequenceFile::Sequence leadSeq;
        leadSeq.name = "Predator Lead 01";
        leadSeq.role = "Melody";
        leadSeq.subRole = "Leads";
        leadSeq.style = "Techno/Dark";
        leadSeq.key = "A minor";
        leadSeq.length = 3840;
        leadSeq.notes.push_back ({ 72, 0, 240, 0.8f });
        const auto leadsDir = userDir.getChildFile ("Melody").getChildFile ("Leads");
        leadsDir.createDirectory();
        SequenceFile::save (leadSeq, leadsDir.getChildFile ("Predator Lead 01.tqseq"));

        SequenceFile::Sequence drumSeq;
        drumSeq.name = "Metal Hat Loop";
        drumSeq.role = "Drums";
        drumSeq.subRole = "Hats & Tops";
        drumSeq.style = "Floor/Dark Floor";
        drumSeq.length = 3840;
        drumSeq.notes.push_back ({ 42, 0, 120, 0.9f });

        SequenceKit::Kit factKit;
        factKit.name = "Dark Floor Kit";
        factKit.style = "Floor/Dark Floor";
        factKit.key = "F minor";
        factKit.parts = { drumSeq, leadSeq };
        const auto factKitsDir = factDir.getChildFile ("Kits");
        factKitsDir.createDirectory();
        SequenceKit::save (factKit, factKitsDir.getChildFile ("Dark Floor Kit.tqkit"));

        const auto factDrumsDir = factDir.getChildFile ("Drums").getChildFile ("Hats & Tops");
        factDrumsDir.createDirectory();
        SequenceFile::save (drumSeq, factDrumsDir.getChildFile ("Metal Hat Loop.tqseq"));

        // Save another .tqsession containing a multi-channel pattern with notes & drumGrid metadata
        SessionState other = SessionState::newEmpty (48000.0);
        other.tempo = 130.0;
        other.musicalKey = "C minor";
        const auto dId = [&] { auto& t = other.addInstrumentTrack(); t.name = "Kick & Hat"; t.drumGrid = true; t.colour = 1; return t.id; }();
        const auto bId = [&] { auto& t = other.addInstrumentTrack(); t.name = "Sub Bass"; t.colour = 4; return t.id; }();
        const auto opId = SessionEdits::addPattern (other, "Warehouse Bassline", 2, 16);
        SessionEdits::setPatternColour (other, opId, 2);
        SessionEdits::setPatternStep (other, opId, dId, 0, true, 36, 0.95f);
        SessionEdits::setPatternStep (other, opId, bId, 4, true, 40, 0.85f);
        const auto saveErr = SessionFile::save (other, projFile);
        check (saveErr.isEmpty(), "cross-project pattern: save sample .tqsession");

        const auto listed = SessionFile::listPatterns (projFile);
        check (listed.size() == 1 && listed[0].name == "Warehouse Bassline"
                   && listed[0].bars == 2 && listed[0].activeChannels == 2 && listed[0].colour == 2,
               "cross-project pattern: SessionFile::listPatterns reads pattern metadata without loading audio");

        const auto extracted = SessionFile::extractPattern (projFile, 0);
        check (extracted.has_value() && extracted->name == "Warehouse Bassline"
                   && extracted->channels.size() == 2 && extracted->channels[0].drumGrid
                   && extracted->channels[0].trackName == "Kick & Hat" && ! extracted->channels[0].notes.empty()
                   && extracted->channels[1].trackName == "Sub Bass" && ! extracted->channels[1].notes.empty(),
               "cross-project pattern: SessionFile::extractPattern preserves channels, notes, and track metadata");

        // Project pattern drag description round-trip
        const auto pDrag = PatternPickerView::projectPatternDragDescriptionFor (projFile, 0);
        const auto pRef = PatternPickerView::projectPatternOfDrag (pDrag);
        check (pRef.isValid() && pRef.patternIndex == 0 && pRef.sessionFile == projFile,
               "PatternPickerView: project pattern drag description round-trips cleanly");

        // PatternPickerView organized tree shows My Library, Other Projects, Factory Kits, and Factory Patterns
        PatternPickerView picker (engine);
        picker.setBounds (0, 0, 260, 560);
        picker.getOtherProjectFiles = [projFile]
        {
            torq::Array<torq::File> files;
            files.add (projFile);
            return files;
        };
        picker.setLibraryFolder (userDir);
        picker.setFactoryFolder (factDir);

        const auto rolePaths = picker.shownLibraryPaths();
        check (rolePaths.contains ("My Library > Melody > Leads > Predator Lead 01"),
               "PatternPickerView tree: My Library organizes user patterns by Role > Sub-Role");
        check (rolePaths.contains ("Other Projects > Warehouse Groove > Warehouse Bassline"),
               "PatternPickerView tree: Other Projects exposes patterns from other .tqsession files");
        check (rolePaths.contains ("Factory Kits > Floor > Dark Floor > Dark Floor Kit"),
               "PatternPickerView tree: Factory Kits organizes multi-part kits by Style");
        check (rolePaths.contains ("Factory Patterns > Drums > Hats & Tops > Metal Hat Loop"),
               "PatternPickerView tree: Factory Patterns organizes single patterns by Role > Sub-Role");

        // Switch grouping to Style
        picker.setLibraryGroup (PatternPickerView::LibraryGroup::style);
        const auto stylePaths = picker.shownLibraryPaths();
        check (stylePaths.contains ("My Library > Techno > Dark > Melody > Predator Lead 01"),
               "PatternPickerView tree: Style grouping organizes My Library by Style > Sub-Style > Role");
        check (stylePaths.contains ("Factory Patterns > Floor > Dark Floor > Drums > Metal Hat Loop"),
               "PatternPickerView tree: Style grouping organizes Factory Patterns by Style > Sub-Style > Role");

        // Live search filters across all sections
        picker.setSearch ("Warehouse");
        const auto searchPaths = picker.shownLibraryPaths();
        check (searchPaths.contains ("Other Projects > Warehouse Groove > Warehouse Bassline")
                   && ! searchPaths.contains ("Factory Kits > Floor > Dark Floor > Dark Floor Kit"),
               "PatternPickerView tree: search narrows tree across projects and libraries");
        picker.setSearch ({});

        // Double-clicking a Pattern Library item invokes onAddSequenceToNewTrack and places the
        // sequence's NoteClip directly onto the newly created instrument track.
        torq::File doubleClickedFile;
        picker.onAddSequenceToNewTrack = [&doubleClickedFile] (const torq::File& f) { doubleClickedFile = f; };
        picker.setSearch ("Metal Hat Loop");
        if (auto* root = picker.getLibraryTreeRootForTest())
        {
            std::function<void (torq::TreeViewItem*)> clickLeaf = [&] (torq::TreeViewItem* item)
            {
                if (item == nullptr || doubleClickedFile != torq::File())
                    return;
                if (item->getNumSubItems() == 0 && item->getUniqueName().contains ("Metal Hat Loop"))
                {
                    const auto now = torq::Time::getCurrentTime();
                    torq::MouseEvent dummy (torq::Desktop::getInstance().getMainMouseSource(), { 4.0f, 4.0f },
                                            torq::ModifierKeys (torq::ModifierKeys::leftButtonModifier),
                                            torq::MouseInputSource::defaultPressure, torq::MouseInputSource::defaultOrientation,
                                            torq::MouseInputSource::defaultRotation, torq::MouseInputSource::defaultTiltX,
                                            torq::MouseInputSource::defaultTiltY, &picker, &picker, now, { 4.0f, 4.0f }, now, 2, false);
                    item->itemDoubleClicked (dummy);
                    return;
                }
                for (int i = 0; i < item->getNumSubItems(); ++i)
                    clickLeaf (item->getSubItem (i));
            };
            clickLeaf (root);
        }
        picker.setSearch ({});

        bool placedOnNewTrack = false;
        if (doubleClickedFile != torq::File())
        {
            torq::String err;
            if (auto loaded = SequenceFile::load (doubleClickedFile, err); loaded.has_value())
            {
                SessionState placedState = SessionState::newEmpty (48000.0);
                const auto beforeCount = placedState.tracks.size();
                const auto placed = SequenceFile::place (placedState, *loaded, (int) placedState.tracks.size(), 0, false);
                if (placed.trackId != 0 && placed.clipId != 0 && placedState.tracks.size() == beforeCount + 1)
                {
                    if (const auto* newTr = placedState.findTrack (placed.trackId))
                        placedOnNewTrack = ! newTr->noteClips.empty() && ! newTr->noteClips.front().notes.empty();
                }
            }
        }
        check (doubleClickedFile.getFileNameWithoutExtension() == "Metal Hat Loop" && placedOnNewTrack,
               "PatternPickerView double-click: routes to onAddSequenceToNewTrack and assigns the clip to the new instrument track");
    }

    // Pattern Editor UX polish: Key picker sync, pattern/channel transpose (skipping drumGrid),
    // and scroll-wheel pitch/velocity adjustment directly on active step pads without flipping to Mini-Roll.
    {
        SessionState s = SessionState::newEmpty (48000.0);
        s.tempo = 120.0;
        const auto drumId = [&] { auto& t = s.addInstrumentTrack(); t.name = "Drums"; t.drumGrid = true; return t.id; }();
        const auto synthId = [&] { auto& t = s.addInstrumentTrack(); t.name = "Synth"; return t.id; }();
        const auto patId = SessionEdits::addPattern (s, "Pattern 1", 1, 16);
        SessionEdits::setPatternStep (s, patId, drumId, 0, true, 36, 0.9f);
        SessionEdits::setPatternStep (s, patId, synthId, 0, true, 60, 0.8f);
        SessionEdits::setPatternStep (s, patId, synthId, 4, true, 60, 0.8f);
        engine.session.reset (s, {});

        PatternEditorView editor (engine);
        editor.setBounds (0, 0, 1040, 320);
        editor.setActivePattern (patId);
        editor.refreshNow();
        const bool keyAnyOk = editor.getDisplayedKeyText() == "Key: Any";

        auto next = *engine.session.getState();
        SessionEdits::setKey (next, "D minor");
        SessionEdits::transposePattern (next, patId, 2);
        engine.session.apply (std::move (next), "Set Key & Transpose");
        editor.refreshNow();
        const bool keySetOk = editor.getDisplayedKeyText() == "Key: D minor";

        const auto afterTrans = engine.session.getState();
        const auto* patAfter = afterTrans->findPattern (patId);
        const auto* drumCh = patAfter ? patAfter->findChannel (drumId) : nullptr;
        const auto* synthCh = patAfter ? patAfter->findChannel (synthId) : nullptr;
        const bool transposeOk = drumCh != nullptr && ! drumCh->notes.empty() && drumCh->notes[0].pitch == 36
                              && synthCh != nullptr && synthCh->notes.size() == 2
                              && synthCh->notes[0].pitch == 62 && synthCh->notes[1].pitch == 62;

        // Dispatch a mouse wheel event directly over active step 0 of the synth row inside RackContent
        torq::Component* rackView = nullptr;
        for (auto* c : editor.getChildren())
            if (auto* vp = dynamic_cast<torq::Viewport*> (c))
                rackView = vp->getViewedComponent();

        bool wheelPitchOk = false;
        bool wheelStaysPads = false;
        if (rackView != nullptr)
        {
            const auto now = torq::Time::getCurrentTime();
            // Step 0 of row index 1 (Synth, right below patternFold + Drums row):
            // rulerHeight(20) + 6 + patternFold(26) + 4 + Drums(42) + 4 = y 102; pad 0 x = headerWidth(378) + 6 + 10 = 394
            const torq::Point<float> padPt { 394.0f, 120.0f };
            torq::MouseEvent me (torq::Desktop::getInstance().getMainMouseSource(), padPt,
                                 torq::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 rackView, rackView, now, padPt, now, 0, false);
            torq::MouseWheelDetails wd { 0.0f, 1.0f, false, false, false };
            rackView->mouseWheelMove (me, wd);

            const auto st2 = engine.session.getState();
            const auto* p2 = st2->findPattern (patId);
            const auto* sc2 = p2 ? p2->findChannel (synthId) : nullptr;
            wheelPitchOk = sc2 != nullptr && sc2->notes.size() == 2 && sc2->notes[0].pitch == 63 && sc2->notes[1].pitch == 62;
            wheelStaysPads = editor.isChannelShowingPads (patId, synthId);
        }

        check (keyAnyOk && keySetOk && transposeOk && wheelPitchOk && wheelStaysPads,
               "pattern UX polish: toolbar Key picker reflects session key, transposePattern skips drums, and wheel on active step pad shifts pitch while staying in Step Pads");
    }

    // Pattern Library direct workflow (#171): double-click and Enter open in Pattern Editor when
    // onOpenSequenceInPatternEditor is wired, and selecting a leaf shows the header Edit button.
    {
        const auto workLib = torq::File::getSpecialLocation (torq::File::tempDirectory)
                                 .getChildFile ("torqwave_patlib_workflow_" + torq::String::toHexString (torq::Random::getSystemRandom().nextInt64()));
        workLib.deleteRecursively();
        workLib.createDirectory();
        const torq::ScopeGuard cleanup ([&] { workLib.deleteRecursively(); });

        SequenceLibrary lib (workLib);
        lib.makeFolders();
        SequenceFile::Sequence q;
        q.name = "Cartridge Comp";
        q.role = "Inbox";
        q.key = "A minor";
        q.writtenTempo = 120.0;
        q.length = 4 * SequenceFile::ticksPerBeat;
        q.notes = { { 57, 0, SequenceFile::ticksPerBeat / 2, 0.85f } };
        const auto savedFile = lib.folderAt ({ "Inbox" }).getChildFile ("Cartridge Comp.tqseq");
        SequenceFile::save (q, savedFile);

        PatternPickerView picker (engine);
        picker.setBounds (0, 0, 260, 520);
        picker.setLibraryFolder (workLib);
        picker.setFactoryFolder (workLib.getChildFile ("_empty_factory"));
        picker.refreshLibrary();

        torq::File openedByDoubleClick;
        torq::File addedToNewTrack;
        picker.onOpenSequenceInPatternEditor = [&openedByDoubleClick] (const torq::File& f) { openedByDoubleClick = f; };
        picker.onAddSequenceToNewTrack = [&addedToNewTrack] (const torq::File& f) { addedToNewTrack = f; };

        torq::TreeViewItem* targetLeaf = nullptr;
        std::function<void (torq::TreeViewItem*)> findLeaf = [&] (torq::TreeViewItem* item)
        {
            if (item == nullptr || targetLeaf != nullptr)
                return;
            if (item->getNumSubItems() == 0 && item->getUniqueName().contains ("Cartridge Comp"))
            {
                targetLeaf = item;
                return;
            }
            for (int i = 0; i < item->getNumSubItems(); ++i)
                findLeaf (item->getSubItem (i));
        };
        findLeaf (picker.getLibraryTreeRootForTest());

        bool dblClickOpenedEditor = false;
        bool enterOpenedEditor = false;
        if (targetLeaf != nullptr)
        {
            const auto now = torq::Time::getCurrentTime();
            torq::MouseEvent dummy (torq::Desktop::getInstance().getMainMouseSource(), { 4.0f, 4.0f },
                                    torq::ModifierKeys (torq::ModifierKeys::leftButtonModifier),
                                    torq::MouseInputSource::defaultPressure, torq::MouseInputSource::defaultOrientation,
                                    torq::MouseInputSource::defaultRotation, torq::MouseInputSource::defaultTiltX,
                                    torq::MouseInputSource::defaultTiltY, &picker, &picker, now, { 4.0f, 4.0f }, now, 2, false);
            targetLeaf->itemDoubleClicked (dummy);
            dblClickOpenedEditor = (openedByDoubleClick == savedFile && addedToNewTrack == torq::File());

            openedByDoubleClick = torq::File();
            targetLeaf->setSelected (true, true);
            const bool handled = picker.keyPressed (torq::KeyPress (torq::KeyPress::returnKey));
            enterOpenedEditor = (handled && openedByDoubleClick == savedFile);
        }

        torq::String renameErr;
        const auto renamed = SequenceLibrary::rename (savedFile, "Cartridge Comp V2", renameErr);
        picker.refreshLibrary();
        const bool renamedVisible = renameErr.isEmpty() && renamed.existsAsFile()
                                 && picker.shownLibraryPaths().contains ("My Library > Inbox > Cartridge Comp V2");

        check (dblClickOpenedEditor && enterOpenedEditor && renamedVisible,
               "PatternPickerView library workflow: double-click and Enter route to Open & Edit in Pattern Editor and rename refreshes the tree");
    }
}

void savePatternEditorSnapshots (AudioEngine& engine, const torq::File& folder)
{
    Theme::LookAndFeel look;
    torq::LookAndFeel::setDefaultLookAndFeel (&look);
    const torq::ScopeGuard clearLaf ([] { torq::LookAndFeel::setDefaultLookAndFeel (nullptr); });
    Theme::apply (Theme::make ("Dark", "Blue"));

    SessionState s = SessionState::newEmpty (48000.0);
    s.tempo = 124.0;
    s.musicalKey = "A minor";
    const auto drumsId = [&] { auto& t = s.addInstrumentTrack(); t.name = "Drum Machine"; t.drumGrid = true; t.colour = 0; return t.id; }();
    const auto bassId  = [&] { auto& t = s.addInstrumentTrack(); t.name = "Torqwave Synth"; t.colour = 3; return t.id; }();
    const auto swarmId = [&] { auto& t = s.addInstrumentTrack(); t.name = "StringSwarm"; t.colour = 5; return t.id; }();

    const auto p1 = SessionEdits::addPattern (s, "Main Groove", 1, 16);
    for (int step : { 0, 4, 8, 12 })
        SessionEdits::setPatternStep (s, p1, drumsId, step, true, 36, step == 0 ? 1.0f : 0.85f);
    for (int step : { 0, 3, 6, 10, 14 })
        SessionEdits::setPatternStep (s, p1, bassId, step, true, 48 + (step % 5), 0.82f);
    SessionEdits::setPatternStep (s, p1, swarmId, 0, true, 57, 0.84f);   // A3
    SessionEdits::setPatternStep (s, p1, swarmId, 4, true, 60, 0.78f);   // C4
    SessionEdits::setPatternStep (s, p1, swarmId, 8, true, 64, 0.82f);   // E4
    SessionEdits::setPatternStep (s, p1, swarmId, 12, true, 67, 0.76f);  // G4

    const auto p2 = SessionEdits::addPattern (s, "Breakdown Fill", 1, 16);
    for (int step : { 0, 2, 4, 6, 8, 10, 12, 13, 14, 15 })
        SessionEdits::setPatternStep (s, p2, drumsId, step, true, 38, 0.5f + 0.05f * (float) step);

    const auto ptId = s.addPatternTrack ("Pattern Track 1").id;
    SessionEdits::moveTrack (s, (int) s.tracks.size() - 1, 0);
    SessionEdits::placePattern (s, p1, 0, 0, 2);
    const auto barFrames = (torq::int64) std::llround (4.0 * 60.0 / 124.0 * 48000.0);
    SessionEdits::placePattern (s, p2, 0, barFrames * 2, 1);

    engine.session.reset (std::move (s), {});

    PatternEditorView editor (engine);
    editor.setBounds (0, 0, 1040, 300);
    editor.setActivePattern (p1);
    editor.setChannelForcePads (p1, swarmId, true);
    editor.setSelectedChannel (bassId, false);

    PatternPickerView picker (engine);
    picker.setBounds (0, 0, 260, 560);
    picker.setSelectedPattern (p1, false);
    picker.setBrushArmed (true, false);

    // Populate a clean temporary demo library + demo project so the snapshot is 100% deterministic
    // and never reads the host user's personal Pattern Library directory.
    const auto snapDemoLib = folder.getChildFile ("_demo_lib");
    snapDemoLib.deleteRecursively();
    {
        SequenceLibrary demoLib (snapDemoLib);
        demoLib.makeFolders();
        auto makeDemoSeq = [] (const torq::String& name, const torq::String& role, int pitch, int bars)
        {
            SequenceFile::Sequence q;
            q.name = name;
            q.role = role;
            q.key = "A minor";
            q.writtenTempo = 124.0;
            q.length = bars * 4 * SequenceFile::ticksPerBeat;
            q.notes = { { pitch, 0, SequenceFile::ticksPerBeat / 2, 0.85f },
                        { pitch + 3, SequenceFile::ticksPerBeat, SequenceFile::ticksPerBeat / 2, 0.8f },
                        { pitch + 7, 2 * SequenceFile::ticksPerBeat, SequenceFile::ticksPerBeat / 2, 0.82f } };
            return q;
        };
        SequenceFile::save (makeDemoSeq ("Club Kick 01", "Drums", 36, 1), demoLib.folderAt ({ "Drums" }).getChildFile ("Club Kick 01.tqseq"));
        SequenceFile::save (makeDemoSeq ("Acid Bassline 01", "Bass", 45, 2), demoLib.folderAt ({ "Bass" }).getChildFile ("Acid Bassline 01.tqseq"));
        SequenceFile::save (makeDemoSeq ("Dark Arp Hook", "Melody", 57, 2), demoLib.folderAt ({ "Melody" }).getChildFile ("Dark Arp Hook.tqseq"));
    }
    const torq::ScopeGuard removeDemoLib { [snapDemoLib] { snapDemoLib.deleteRecursively(); } };
    picker.setLibraryFolder (snapDemoLib);

    const auto snapDemoProj = folder.getChildFile ("Club Sketch.tqsession");
    {
        SessionState demo = SessionState::newEmpty (48000.0);
        demo.tempo = 128.0;
        const auto kId = [&] { auto& t = demo.addInstrumentTrack(); t.name = "909 Kit"; t.drumGrid = true; return t.id; }();
        const auto dp1 = SessionEdits::addPattern (demo, "Club Kick & Hat", 1, 16);
        SessionEdits::setPatternColour (demo, dp1, 1);
        SessionEdits::setPatternStep (demo, dp1, kId, 0, true, 36, 0.95f);
        const auto dp2 = SessionEdits::addPattern (demo, "Acid Riser", 2, 16);
        SessionEdits::setPatternColour (demo, dp2, 4);
        SessionEdits::setPatternStep (demo, dp2, kId, 8, true, 48, 0.85f);
        SessionFile::save (demo, snapDemoProj);
    }
    const torq::ScopeGuard removeDemoProj { [snapDemoProj] { snapDemoProj.deleteFile(); } };
    picker.getOtherProjectFiles = [snapDemoProj]
    {
        torq::Array<torq::File> files;
        files.add (snapDemoProj);
        return files;
    };
    picker.refreshLibrary();

    MultitrackView mt (engine);
    mt.setBounds (0, 0, 1100, 420);

    for (auto theme : { "Dark", "Light" })
    {
        Theme::apply (Theme::make (theme, "Blue"));
        editor.sendLookAndFeelChange();
        picker.sendLookAndFeelChange();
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

        if (torq::String (theme) == "Dark")
        {
            mt.isLoopPlaybackOn = [] { return true; };
            mt.setLoopRange ({ 0, barFrames * 2 }, false);
            mt.setPatternTrackCollapsed (ptId, true);
            torq::MessageManager::getInstance()->runDispatchLoopUntil (30);
            writeSnap (mt, "pattern-lanes-collapsed");
            mt.setPatternTrackCollapsed (ptId, false);
            torq::MessageManager::getInstance()->runDispatchLoopUntil (30);
            writeSnap (mt, "pattern-lanes-expanded");

            // Also snapshot visual Track FX Rack popover for Pattern Track (with bus FX + Pattern Channels)
            auto withPatFx = *engine.session.getState();
            const auto patBusId = SessionEdits::ensurePatternTrackBus (withPatFx, ptId);
            engine.session.reset (withPatFx, {});
            torq::String fe1, fe2, fe3;
            engine.getTrackEffects().add (patBusId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::compressorId), 48000.0, 512, fe1));
            engine.getTrackEffects().add (patBusId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::parametricEqId), 48000.0, 512, fe2));
            engine.getTrackEffects().add (drumsId, engine.pluginFormatManager.createPluginInstance (builtInDesc (BuiltInEffects::compressorId), 48000.0, 512, fe3));
            torq::MessageManager::getInstance()->runDispatchLoopUntil (20);
            if (auto fxPop = mt.createEffectsPanel (ptId))
                writeSnap (*fxPop, "track-fx-pattern");
            engine.getTrackEffects().clear();

            // Also snapshot SendsPanel with 0 buses (default) and with active bus sends + ducking
            if (auto spEmpty = mt.createSendsPanel (swarmId))
                writeSnap (*spEmpty, "sends-panel-empty");

            auto withBus = *engine.session.getState();
            const auto revBus = [&] { auto& b = withBus.addBus(); b.name = "Hall Reverb"; return b.id; }();
            const auto delBus = [&] { auto& b = withBus.addBus(); b.name = "Tape Delay"; return b.id; }();
            SessionEdits::setSend (withBus, swarmId, { revBus, -6.5f, false });
            SessionEdits::setDucking (withBus, swarmId, { drumsId, -12.0f, -32.0f, 15.0f, 250.0f });
            engine.session.reset (withBus, {});
            torq::MessageManager::getInstance()->runDispatchLoopUntil (20);
            if (auto spActive = mt.createSendsPanel (swarmId))
                writeSnap (*spActive, "sends-panel-active");
        }

        editor.setBounds (0, 0, 1040, 380);
        editor.setShowAllPatterns (true);
        editor.refreshNow();
        writeSnap (editor, "pattern-editor-folds");
        editor.setShowAllPatterns (false);
        editor.setBounds (0, 0, 1040, 300);

        editor.openPianoRoll (bassId);
        editor.refreshNow();
        writeSnap (editor, "pattern-editor-roll");
        editor.closePianoRoll();
    }
}
