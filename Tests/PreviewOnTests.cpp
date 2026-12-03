#include <torq/TorqHeader.h>
#include "../Source/SequencePreview.h"
#include "../Source/AudioEngine.h"
#include "../Source/BuiltInEffects.h"
#include "../Source/WaveSynth.h"
#include "TestUtils.h"
#include "PreviewOnTests.h"

namespace
{
    using TestUtils::check;
    using PlayOn = SequencePreview::PlayOn;

    torq::PluginDescription builtIn (const torq::String& id)
    {
        for (auto& d : BuiltInEffects::getDescriptions())
            if (d.fileOrIdentifier == id)
                return d;

        return {};
    }

    SequenceFile::Sequence bassLine (const torq::PluginDescription& voice)
    {
        SequenceFile::Sequence q;
        q.name = "Low";
        q.role = "Bass";
        q.key = "A minor";
        q.length = 4 * 960;
        q.notes = { { 36, 0, 480, 0.9f }, { 38, 960, 480, 0.9f }, { 42, 1920, 480, 0.9f }, { 36, 2880, 480, 0.9f } };
        q.voice = std::shared_ptr<const torq::XmlElement> (SequenceFile::voiceFor (voice));
        return q;
    }

    bool same (const torq::AudioBuffer<float>& a, const torq::AudioBuffer<float>& b)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples() || a.getNumSamples() == 0)
            return false;

        for (int c = 0; c < a.getNumChannels(); ++c)
            if (std::memcmp (a.getReadPointer (c), b.getReadPointer (c), sizeof (float) * (size_t) a.getNumSamples()) != 0)
                return false;

        return true;
    }
}

void runPreviewOnTests (AudioEngine& engine)
{
    const auto synth = builtIn (BuiltInEffects::basicSynthId);
    const auto drums = builtIn (BuiltInEffects::basicDrumsId);
    const auto rate = 48000.0;
    const auto q = bassLine (synth);
    auto pad = q;
    pad.role = "Pads";

    // A plug-in chosen for a role: that role's previews render through it, others on their own voices.
    {
        PlayOn on;
        on.kind = PlayOn::Kind::perRole;
        on.forRole["Bass"] = drums;
        torq::String playsOn, padPlaysOn, ownPlaysOn;
        const auto voiced = SequencePreview::voiced ({ q }, false, on, nullptr, playsOn);
        const auto padVoiced = SequencePreview::voiced ({ pad }, false, on, nullptr, padPlaysOn);
        auto off = on;
        off.kind = PlayOn::Kind::own;
        const auto own = SequencePreview::voiced ({ q }, false, off, nullptr, ownPlaysOn);

        auto onDrums = q;
        onDrums.voice = std::shared_ptr<const torq::XmlElement> (SequenceFile::voiceFor (drums));
        torq::AudioBuffer<float> through, expected, ownAudio;
        const auto e1 = SequencePreview::render (voiced.front(), 120.0, 4, rate, engine.pluginFormatManager, through);
        const auto e2 = SequencePreview::render (onDrums, 120.0, 4, rate, engine.pluginFormatManager, expected);
        const auto e3 = SequencePreview::render (q, 120.0, 4, rate, engine.pluginFormatManager, ownAudio);

        check (SequenceFile::instrumentOf (voiced.front()) == drums.name && playsOn == drums.name && SequenceFile::instrumentOf (padVoiced.front()) == synth.name
                   && padPlaysOn.isEmpty() && SequenceFile::instrumentOf (own.front()) == synth.name && ownPlaysOn.isEmpty()
                   && e1.isEmpty() && e2.isEmpty() && e3.isEmpty() && same (through, expected) && ! same (through, ownAudio)
                   && through.getRMSLevel (0, 0, 4800) > 0.001f,
               "Preview On: with Basic Drums chosen for Bass, a bass sequence renders through it exactly as on that voice, unlike on its own; a pad and the Own Voice choice keep their own");
    }

    // The player: says what it plays on, and plays again on a new choice.
    {
        const auto folder = torq::File::createTempFile ("previewon");
        const auto file = folder.getChildFile (torq::String ("Low") + SequenceFile::extension);
        SequenceFile::save (q, file);

        SequencePreview preview (engine);
        PlayOn on;
        on.kind = PlayOn::Kind::perRole;
        on.forRole["Bass"] = drums;
        preview.setPlayOn (on);
        preview.play (file);
        TestUtils::runUntil ([&] { return preview.getState() == SequencePreview::State::playing; }, 20000);
        const auto onDrums = preview.describe();

        PlayOn ownChoice;
        ownChoice.kind = PlayOn::Kind::own;
        preview.setPlayOn (ownChoice);
        const auto again = preview.getState() == SequencePreview::State::rendering;
        TestUtils::runUntil ([&] { return preview.getState() == SequencePreview::State::playing; }, 20000);
        const auto onOwn = preview.describe();
        preview.stop();
        folder.deleteRecursively();

        check (onDrums == "Low at 120 BPM on " + drums.name && again && onOwn == "Low at 120 BPM",
               "Preview On: the preview says what it plays on, and a new choice while it plays renders it again on that: " + onDrums + " / " + onOwn);
    }

    // The selected track's instrument: followed as the selection changes; a kit keeps its own voices; no instrument track, its own.
    {
        PlayOn on;
        on.kind = PlayOn::Kind::selectedTrack;
        torq::String first, second, none, kitSays;
        const auto onFirst = SequencePreview::voiced ({ pad }, false, on, SequenceFile::voiceFor (drums), first);
        const auto onSecond = SequencePreview::voiced ({ pad }, false, on, SequenceFile::voiceFor (synth), second);
        auto drumPad = pad;
        drumPad.voice = std::shared_ptr<const torq::XmlElement> (SequenceFile::voiceFor (drums));
        const auto onNone = SequencePreview::voiced ({ drumPad }, false, on, nullptr, none);
        const auto kit = SequencePreview::voiced ({ q, drumPad }, true, on, SequenceFile::voiceFor (synth), kitSays);

        check (SequenceFile::instrumentOf (onFirst.front()) == drums.name && first.contains (drums.name) && SequenceFile::instrumentOf (onSecond.front()) == synth.name
                   && second.contains (synth.name) && SequenceFile::instrumentOf (onNone.front()) == drums.name && none.isEmpty()
                   && SequenceFile::instrumentOf (kit[0]) == synth.name && SequenceFile::instrumentOf (kit[1]) == drums.name && kitSays.isEmpty(),
               "Preview On: on the selected track's instrument a sequence plays on whichever track is selected now; with none selected, and for a kit, on its own voices");
    }

    // The choice comes back from the settings; the default is the selected track's instrument (with preset fallback).
    {
        PlayOn on;
        on.kind = PlayOn::Kind::perRole;
        on.forRole["Drums"] = drums;
        on.forRole["Bass"] = synth;
        torq::PropertySet settings;
        const auto empty = PlayOn::load (settings);
        on.save (settings);
        const auto back = PlayOn::load (settings);
        PlayOn own;
        own.kind = PlayOn::Kind::own;
        own.save (settings);
        const auto ownBack = PlayOn::load (settings);

        check (empty == PlayOn {} && empty.kind == PlayOn::Kind::selectedTrack
                   && back == on && back.forRole.at ("Drums").fileOrIdentifier == BuiltInEffects::basicDrumsId
                   && ownBack == own && ownBack.kind == PlayOn::Kind::own && ! (ownBack == on),
               "Preview On: default is selected track's instrument (with preset fallback), and saved per-role / own-voice choices restore cleanly");
    }

    // Live selected-track audition: plays the sequence MIDI straight through the selected track's
    // live instrument and current patch, reacts live to patch edits and track changes without
    // leaking into live MIDI capture, and falls back to the sequence's preset when no instrument
    // track is selected.
    {
        const auto savedSession = *engine.session.getState();
        engine.clearTrackEffects();

        SessionState s;
        s.sampleRate = rate;
        s.tempo = 120.0;
        s.beatsPerBar = 4;
        auto& synthTrack = s.addInstrumentTrack();
        synthTrack.name = "Lead Synth";
        const auto synthTrackId = synthTrack.id;
        auto& drumTrack = s.addInstrumentTrack();
        drumTrack.name = "Drum Kit";
        const auto drumTrackId = drumTrack.id;
        auto& audioTrack = s.addTrack();
        audioTrack.name = "Vocal Audio";
        const auto audioTrackId = audioTrack.id;
        engine.session.reset (s, {});

        int loaded = 0;
        engine.addTrackPlugin (synthTrackId, synth, [&] (const torq::String&) { ++loaded; });
        engine.addTrackPlugin (drumTrackId, drums, [&] (const torq::String&) { ++loaded; });
        TestUtils::runUntil ([&] { return loaded == 2; }, 10000);

        // Put a distinct WaveSynth patch on the selected synth track (patch 1 vs patch 2).
        auto* synthPlugin = dynamic_cast<BuiltInEffects::BasicSynthProcessor*> (engine.getTrackEffects().getInstrument (synthTrackId));
        if (synthPlugin != nullptr)
            synthPlugin->loadPatch (1);

        // Save a sequence whose OWN preset voice is BasicDrums, so playing through Lead Synth's
        // live WaveSynth is audibly and measurably different from its own preset voice.
        auto seq = bassLine (drums);
        const auto folder = torq::File::createTempFile ("previewlive");
        const auto file = folder.getChildFile (torq::String ("LeadLine") + SequenceFile::extension);
        SequenceFile::save (seq, file);

        torq::uint32 selectedTrack = synthTrackId;
        SequencePreview preview (engine);
        preview.getSelectedTrackId = [&] { return selectedTrack; };

        DocumentPlayerProcessor player (engine.document, engine.session, engine.getTrackEffects(), &engine.getLiveMidi(), &engine.getPreviewMidi());
        player.setMode (DocumentPlayerProcessor::Mode::session);
        player.prepareToPlay (rate, 512);

        const auto renderBlocks = [&] (int numBlocks)
        {
            torq::AudioBuffer<float> captured (2, numBlocks * 512);
            torq::AudioBuffer<float> block (DocumentPlayerProcessor::clickChannel + 2, 512);
            torq::MidiBuffer midi;

            for (int b = 0; b < numBlocks; ++b)
            {
                block.clear();
                player.processBlock (block, midi);

                for (int ch = 0; ch < 2; ++ch)
                    captured.copyFrom (ch, b * 512, block, ch, 0, 512);
            }

            return captured;
        };

        // 1. Default mode is selectedTrack -> starts immediately (no offline rendering wait) on Lead Synth.
        preview.play (file);
        const auto startedImmediately = preview.getState() == SequencePreview::State::playing && engine.getPreviewMidi().isActive()
                                        && engine.getPreviewMidi().getTrack() == synthTrackId;
        const auto labelOnSynth = preview.describe();
        const auto patchOneAudio = renderBlocks (12);
        const auto patchOneRms = patchOneAudio.getRMSLevel (0, 0, patchOneAudio.getNumSamples());

        // Must never pollute live MIDI capture / retrospective record.
        const auto capturedLive = engine.getLiveMidi().takeRecent();
        const auto noLiveLeak = capturedLive.capture.notes.empty();

        // 2. Changing the patch on the selected track is heard immediately without restarting preview.
        if (synthPlugin != nullptr)
            synthPlugin->loadPatch (2);

        preview.refreshTarget();
        const auto stayedLiveOnSynth = preview.getState() == SequencePreview::State::playing && engine.getPreviewMidi().getTrack() == synthTrackId;
        // Re-trigger from the top on the new patch to compare audio cleanly against patch 1.
        preview.play (file);
        const auto patchTwoAudio = renderBlocks (12);
        const auto patchTwoRms = patchTwoAudio.getRMSLevel (0, 0, patchTwoAudio.getNumSamples());
        const auto patchChangedAudio = patchTwoRms > 0.001f && ! same (patchOneAudio, patchTwoAudio);

        // 3. Switching selection to another instrument track moves live playback cleanly to that track.
        selectedTrack = drumTrackId;
        preview.refreshTarget();
        const auto movedToDrums = preview.getState() == SequencePreview::State::playing && engine.getPreviewMidi().getTrack() == drumTrackId;
        const auto labelOnDrums = preview.describe();
        const auto drumBlocks = renderBlocks (12);
        const auto drumsSounded = drumBlocks.getRMSLevel (0, 0, drumBlocks.getNumSamples()) > 0.001f;

        // 4. Selecting an audio track with no instrument stops live MIDI and falls back to the sequence's own preset voice.
        selectedTrack = audioTrackId;
        preview.refreshTarget();
        const auto liveStoppedForAudioTrack = ! engine.getPreviewMidi().isActive();
        TestUtils::runUntil ([&] { return preview.getState() == SequencePreview::State::playing; }, 20000);
        const auto labelOnAudioFallback = preview.describe();

        // 5. Selecting no track (0) also falls back cleanly to the preset voice.
        selectedTrack = 0;
        preview.play (file);
        const auto liveStoppedForNoTrack = ! engine.getPreviewMidi().isActive();
        TestUtils::runUntil ([&] { return preview.getState() == SequencePreview::State::playing; }, 20000);
        const auto labelOnNoTrackFallback = preview.describe();

        // 6. Explicitly choosing Own Voice uses the preset voice even when an instrument track is selected.
        selectedTrack = synthTrackId;
        PlayOn ownOnly;
        ownOnly.kind = PlayOn::Kind::own;
        preview.setPlayOn (ownOnly);
        const auto liveStoppedForOwnMode = ! engine.getPreviewMidi().isActive();
        TestUtils::runUntil ([&] { return preview.getState() == SequencePreview::State::playing; }, 20000);

        // 7. Stopping live preview sends clean note-offs and decays back to silence.
        preview.setPlayOn ({});   // back to default selectedTrack
        preview.play (file);
        (void) renderBlocks (6);
        preview.stop();
        // Flush the note-off block and enough tail blocks for the synth envelope to finish.
        (void) renderBlocks (2);
        const auto afterStop = renderBlocks (80);
        const auto silentTail = afterStop.getRMSLevel (0, afterStop.getNumSamples() - 512, 512) < 0.01f;

        // 8. A Drums sequence must NOT route GM drum MIDI into a non-drum Synth track: it falls
        //    back to its own Basic Drums preset voice instead.
        auto drumSeq = bassLine (drums);
        drumSeq.name = "Club Beat";
        drumSeq.role = "Drums";
        drumSeq.channel = 10;
        const auto drumFile = folder.getChildFile (torq::String ("ClubBeat") + SequenceFile::extension);
        SequenceFile::save (drumSeq, drumFile);

        selectedTrack = synthTrackId;
        preview.play (drumFile);
        const auto drumSkippedSynthLive = ! engine.getPreviewMidi().isActive();
        TestUtils::runUntil ([&] { return preview.getState() == SequencePreview::State::playing; }, 20000);
        const auto drumFallbackLabel = preview.describe();
        int mismatchRefreshChanges = 0;
        preview.onChange = [&] { ++mismatchRefreshChanges; };
        preview.refreshTarget();
        preview.refreshTarget();
        preview.onChange = nullptr;
        const auto mismatchRefreshStable = mismatchRefreshChanges == 0 && preview.getState() == SequencePreview::State::playing;
        preview.stop();

        // 9. When a Drums track IS selected (and not busy in a playing song), a Drums sequence
        //    still auditions live through that drum track.
        selectedTrack = drumTrackId;
        preview.play (drumFile);
        const auto drumPlayedOnDrumTrack = preview.getState() == SequencePreview::State::playing
                                        && engine.getPreviewMidi().isActive()
                                        && engine.getPreviewMidi().getTrack() == drumTrackId;
        preview.stop();

        // 10. While a song is already playing and the selected drum track has active song notes,
        //     auditioning a drum pattern falls back to its own preset voice instead of colliding
        //     into the busy track, and refreshTarget() stays stable without re-triggering.
        {
            auto playingState = *engine.session.getState();
            NoteClip songDrumClip;
            songDrumClip.position = 0;
            songDrumClip.length = (torq::int64) (rate * 2.0);
            songDrumClip.notes = { { 36, 0, 2400, 0.9f } };
            SessionEdits::addNoteClip (playingState, drumTrackId, std::move (songDrumClip));
            engine.session.reset (playingState, {});
        }
        engine.getPlayer().setMode (DocumentPlayerProcessor::Mode::session);
        engine.getPlayer().play (0, -1);
        selectedTrack = drumTrackId;
        preview.play (drumFile);
        const auto busySongSkippedLive = engine.getPlayer().isPlaying() && ! engine.getPreviewMidi().isActive();
        TestUtils::runUntil ([&] { return preview.getState() == SequencePreview::State::playing; }, 20000);
        const auto busySongFallbackLabel = preview.describe();
        int busyRefreshChanges = 0;
        preview.onChange = [&] { ++busyRefreshChanges; };
        preview.refreshTarget();
        preview.refreshTarget();
        preview.onChange = nullptr;
        const auto busyRefreshStable = busyRefreshChanges == 0 && preview.getState() == SequencePreview::State::playing;
        preview.stop();

        // 11. While a song is playing and the selected drum track is muted (e.g. muted to audition
        //     replacement drum beats), auditioning falls back to the pattern's own preset voice.
        {
            auto mutedState = *engine.session.getState();
            for (auto& tr : mutedState.tracks)
                if (tr.id == drumTrackId)
                    tr.mute = true;
            engine.session.reset (mutedState, {});
        }
        preview.play (drumFile);
        const auto mutedSongSkippedLive = ! engine.getPreviewMidi().isActive();
        TestUtils::runUntil ([&] { return preview.getState() == SequencePreview::State::playing; }, 20000);
        const auto mutedSongFallbackLabel = preview.describe();
        preview.stop();
        engine.getPlayer().pause();

        folder.deleteRecursively();
        engine.clearTrackEffects();
        engine.session.reset (savedSession, {});

        check (startedImmediately && labelOnSynth.contains ("Lead Synth") && patchOneRms > 0.001f && noLiveLeak
                   && stayedLiveOnSynth && patchChangedAudio
                   && movedToDrums && labelOnDrums.contains ("Drum Kit") && drumsSounded
                   && liveStoppedForAudioTrack && labelOnAudioFallback == "LeadLine at 120 BPM"
                   && liveStoppedForNoTrack && labelOnNoTrackFallback == "LeadLine at 120 BPM"
                   && liveStoppedForOwnMode && silentTail
                   && drumSkippedSynthLive && drumFallbackLabel == "ClubBeat at 120 BPM" && mismatchRefreshStable
                   && drumPlayedOnDrumTrack
                   && busySongSkippedLive && busySongFallbackLabel == "ClubBeat at 120 BPM" && busyRefreshStable
                   && mutedSongSkippedLive && mutedSongFallbackLabel == "ClubBeat at 120 BPM",
               "Preview On (live selected track): plays immediately through selected track's live instrument and current patch, "
               "reflects live patch changes and track switches without leaking into live MIDI capture, falls back to presets when "
               "an audio track, no track, non-drum track (for Drums sequences), or busy/muted track in a playing song is selected, "
               "stays stable across refreshTarget(), and releases cleanly on stop");
    }
}
