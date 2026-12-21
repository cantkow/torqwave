#include "DawProjectTests.h"

#include "TestUtils.h"
#include "../Source/AudioEngine.h"
#include "../Source/AudioFileIO.h"
#include "../Source/BuiltInEffects.h"
#include "../Source/CreativeEffects.h"
#include "../Source/DawProjectExport.h"
#include "../Source/DawProjectImport.h"
#include "../Source/PluginImportHelper.h"

#include <tq/Deflate.h>
#include <tq/WireFormat.h>

#include <cmath>
#include <cstring>
#include <filesystem>

namespace
{
    using TestUtils::check;

    torq::File writeTestWav (torq::AudioFormatManager& formats,
                             const torq::File& dir,
                             const torq::String& name,
                             double sampleRate,
                             int numFrames,
                             float freqHz = 440.0f)
    {
        torq::AudioBuffer<float> buf (2, numFrames);
        for (int i = 0; i < numFrames; ++i)
        {
            const float v = 0.5f * std::sin (2.0f * 3.14159265f * freqHz * static_cast<float> (i) / static_cast<float> (sampleRate));
            buf.setSample (0, i, v);
            buf.setSample (1, i, -v);
        }
        auto block = std::make_shared<AudioBlock> (std::move (buf));
        AudioSnapshot snap (2, { { block, 0, numFrames } });
        const auto file = dir.getChildFile (name);
        const auto err = AudioFileIO::save (snap, sampleRate, file, 24, formats);
        check (err.isEmpty() && file.existsAsFile(), "dawproject: wrote test wav " + name);
        return file;
    }

    //==========================================================================
    // Test 1: Spec-conformant import (Cubase / Bitwig / Studio One XML idioms)
    void testSpecConformantImport (AudioEngine& engine, const torq::File& tmpDir)
    {
        const auto wavFile = writeTestWav (engine.formatManager, tmpDir, "drums.wav", 48000.0, 48000 * 2, 220.0f);
        torq::MemoryBlock wavBytes;
        check (wavFile.loadFileAsData (wavBytes), "dawproject: read test wav bytes");

        // Build a synthetic .vstpreset for a mock VST3 synth
        const torq::String synthFuid = "11223344556677889900AABBCCDDEEFF";
        const std::vector<uint8_t> compPayload { 'C', 'O', 'M', 'P', 1, 2, 3, 4 };
        const std::vector<uint8_t> ctrlPayload { 'C', 'T', 'R', 'L', 5, 6 };
        const std::string vst3Xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<VST3PluginState><IComponent>"
            + tq::WireFormat::encodeBase64 (compPayload)
            + "</IComponent><IEditController>"
            + tq::WireFormat::encodeBase64 (ctrlPayload)
            + "</IEditController></VST3PluginState>";
        const auto vstPreset = PluginImportHelper::packVst3Preset (
            synthFuid, std::span<const uint8_t> (reinterpret_cast<const uint8_t*> (vst3Xml.data()), vst3Xml.size()));

        const std::string metaXml = R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<MetaData>
  <Title>Cubase Session One</Title>
  <Artist>Studio User</Artist>
  <Comment>Exported from Cubase 14</Comment>
</MetaData>)";

        const std::string projXml = R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<Project version="1.0">
  <Application name="Cubase" version="14.0.20"/>
  <Transport>
    <Tempo id="t_bpm" unit="bpm" value="120.0"/>
    <TimeSignature id="t_sig" numerator="4" denominator="4"/>
  </Transport>
  <Structure>
    <Track id="tr_folder" name="Rhythm Section" contentType="tracks" color="#58a6ff">
      <Channel id="ch_folder" role="regular">
        <Mute value="false"/>
        <Volume unit="linear" value="1.0"/>
      </Channel>
      <Track id="tr_audio" name="Drums" contentType="audio" color="#ffa657">
        <Channel id="ch_audio" audioChannels="2" destination="ch_submix" role="regular" solo="false">
          <Devices>
            <Equalizer id="eq_1" name="Channel EQ" deviceName="Channel EQ" deviceRole="audioFX" loaded="true">
              <Enabled value="true"/>
              <Band type="highPass"><Freq unit="hertz" value="80"/><Gain unit="decibel" value="0"/><Q unit="linear" value="0.707"/><Enabled value="true"/></Band>
              <Band type="lowShelf"><Freq unit="hertz" value="120"/><Gain unit="decibel" value="2.5"/><Q unit="linear" value="0.8"/><Enabled value="true"/></Band>
              <Band type="bell"><Freq unit="hertz" value="500"/><Gain unit="decibel" value="-3.0"/><Q unit="linear" value="2.0"/><Enabled value="true"/></Band>
              <Band type="bell"><Freq unit="hertz" value="2500"/><Gain unit="decibel" value="4.0"/><Q unit="linear" value="1.5"/><Enabled value="true"/></Band>
              <Band type="highShelf"><Freq unit="hertz" value="10000"/><Gain unit="decibel" value="1.5"/><Q unit="linear" value="0.7"/><Enabled value="true"/></Band>
              <Band type="lowPass"><Freq unit="hertz" value="16000"/><Gain unit="decibel" value="0"/><Q unit="linear" value="0.707"/><Enabled value="true"/></Band>
            </Equalizer>
            <Compressor id="comp_1" name="Comp" deviceName="Compressor" deviceRole="audioFX" loaded="true">
              <Enabled value="true"/>
              <Attack unit="seconds" value="0.01"/>
              <OutputGain unit="decibel" value="3.0"/>
              <Ratio unit="linear" value="4.0"/>
              <Release unit="seconds" value="0.12"/>
              <Threshold unit="decibel" value="-18.0"/>
            </Compressor>
            <NoiseGate id="gate_1" name="Gate" deviceName="NoiseGate" deviceRole="audioFX" loaded="true">
              <Enabled value="false"/>
              <Attack unit="seconds" value="0.005"/>
              <Range unit="decibel" value="-50.0"/>
              <Release unit="seconds" value="0.2"/>
              <Threshold unit="decibel" value="-40.0"/>
            </NoiseGate>
          </Devices>
          <Mute value="false"/>
          <Pan id="pan_audio" unit="normalized" min="0.0" max="1.0" value="0.25"/>
          <Sends>
            <Send id="snd_1" destination="ch_fx" type="pre">
              <Enable value="true"/>
              <Volume unit="decibel" value="-6.0"/>
            </Send>
          </Sends>
          <Volume id="vol_audio" unit="decibel" value="-3.0"/>
        </Channel>
      </Track>
    </Track>
    <Track id="tr_inst" name="Lead Synth" contentType="notes" color="#d98cff">
      <Channel id="ch_inst" audioChannels="2" destination="ch_master" role="regular" solo="true">
        <Devices>
          <Vst3Plugin id="vst3_1" name="MockSynth" deviceID="11223344556677889900AABBCCDDEEFF" deviceName="MockSynth" deviceRole="instrument" deviceVendor="Acme" loaded="true">
            <Enabled value="true"/>
            <State path="plugins/synth.vstpreset" external="false"/>
          </Vst3Plugin>
          <BuiltinDevice id="unmapped_1" name="HALion Sonic" deviceName="HALion Sonic" deviceRole="instrument" deviceVendor="Steinberg"/>
        </Devices>
        <Mute value="false"/>
        <Pan unit="normalized" value="0.75"/>
        <Volume unit="linear" value="0.5"/>
      </Channel>
    </Track>
    <Track id="tr_submix" name="Drum Bus" contentType="audio">
      <Channel id="ch_submix" audioChannels="2" destination="ch_master" role="submix">
        <Mute value="false"/>
        <Pan unit="normalized" value="0.5"/>
        <Volume unit="linear" value="1.0"/>
      </Channel>
    </Track>
    <Track id="tr_fx" name="Reverb FX" contentType="audio">
      <Channel id="ch_fx" audioChannels="2" destination="ch_master" role="effect">
        <Mute value="false"/>
        <Pan unit="normalized" value="0.5"/>
        <Volume unit="decibel" value="-2.0"/>
      </Channel>
    </Track>
    <Track id="tr_vca" name="Master VCA">
      <Channel id="ch_vca" role="vca">
        <Mute value="false"/>
        <Volume unit="decibel" value="-1.5"/>
      </Channel>
    </Track>
    <Track id="tr_master" name="Master" contentType="audio">
      <Channel id="ch_master" audioChannels="2" role="master">
        <Devices>
          <Limiter id="lim_1" name="Brickwall" deviceName="Limiter" deviceRole="audioFX" loaded="true">
            <Enabled value="true"/>
            <InputGain unit="decibel" value="2.0"/>
            <Release unit="seconds" value="0.08"/>
            <Threshold unit="decibel" value="-1.0"/>
          </Limiter>
        </Devices>
        <Mute value="false"/>
        <Pan unit="normalized" value="0.5"/>
        <Volume unit="linear" value="1.0"/>
      </Channel>
    </Track>
  </Structure>
  <Arrangement id="arr_1">
    <Lanes timeUnit="beats">
      <Lanes track="tr_audio" timeUnit="beats">
        <Clips>
          <Clip name="Drum Loop" time="4.0" duration="4.0" contentTimeUnit="seconds" playStart="0.25" fadeTimeUnit="seconds" fadeInTime="0.05" fadeOutTime="0.1" enable="true">
            <Warps timeUnit="beats" contentTimeUnit="seconds">
              <Audio channels="2" duration="2.0" sampleRate="48000">
                <File path="audio/drums.wav" external="false"/>
              </Audio>
              <Warp time="0.0" contentTime="0.0"/>
              <Warp time="4.0" contentTime="2.0"/>
            </Warps>
          </Clip>
        </Clips>
        <Points timeUnit="beats" unit="decibel">
          <Target parameter="vol_audio"/>
          <RealPoint time="0.0" value="-6.0" interpolation="hold"/>
          <RealPoint time="4.0" value="0.0" interpolation="linear"/>
        </Points>
        <Points timeUnit="beats" unit="normalized">
          <Target parameter="pan_audio"/>
          <RealPoint time="0.0" value="0.0" interpolation="linear"/>
          <RealPoint time="4.0" value="1.0" interpolation="linear"/>
        </Points>
      </Lanes>
      <Lanes track="tr_inst" timeUnit="beats">
        <Clips>
          <Clip name="Melody" time="0.0" duration="4.0" contentTimeUnit="beats" loopStart="0.0" loopEnd="2.0" enable="true">
            <Lanes timeUnit="beats">
              <Notes timeUnit="beats">
                <Note time="0.0" duration="1.0" channel="2" key="60" vel="0.8"/>
                <Note time="1.0" duration="0.5" channel="2" key="64" vel="0.9"/>
              </Notes>
              <Points timeUnit="beats" unit="normalized">
                <Target expression="channelController" channel="2" controller="1"/>
                <RealPoint time="0.0" value="0.2"/>
                <RealPoint time="2.0" value="0.9"/>
              </Points>
              <Points timeUnit="beats" unit="normalized">
                <Target expression="pitchBend" channel="2"/>
                <RealPoint time="0.0" value="0.0"/>
                <RealPoint time="1.0" value="1.0"/>
              </Points>
            </Lanes>
          </Clip>
        </Clips>
      </Lanes>
    </Lanes>
    <Markers timeUnit="beats">
      <Marker time="0.0" name="Intro" color="#4fc3a1"/>
      <Marker time="8.0" name="Chorus" color="#ff7b72"/>
    </Markers>
    <TempoAutomation timeUnit="beats" unit="bpm">
      <Target parameter="t_bpm"/>
      <RealPoint time="0.0" value="120.0" interpolation="hold"/>
      <RealPoint time="8.0" value="132.0" interpolation="hold"/>
    </TempoAutomation>
  </Arrangement>
</Project>)";

        tq::ZipArchive::Builder zip;
        zip.addEntry ("metadata.xml", std::span<const uint8_t> (reinterpret_cast<const uint8_t*> (metaXml.data()), metaXml.size()), true);
        zip.addEntry ("project.xml", std::span<const uint8_t> (reinterpret_cast<const uint8_t*> (projXml.data()), projXml.size()), true);
        zip.addEntry ("audio/drums.wav", std::span<const uint8_t> (static_cast<const uint8_t*> (wavBytes.getData()), wavBytes.getSize()), false);
        zip.addEntry ("plugins/synth.vstpreset", vstPreset, true);

        const auto archiveBytes = zip.build();
        const auto dawFile = tmpDir.getChildFile ("cubase_test.dawproject");
        check (dawFile.replaceWithData (archiveBytes.data(), archiveBytes.size()), "dawproject: wrote test .dawproject");
        check (DawProjectImport::isDawProjectFile (dawFile), "dawproject: isDawProjectFile detects valid archive");

        // Mock KnownPluginList with our VST3 synth
        torq::KnownPluginList known;
        torq::PluginDescription mockDesc;
        mockDesc.name = "MockSynth";
        mockDesc.manufacturerName = "Acme";
        mockDesc.pluginFormatName = "VST3";
        mockDesc.fileOrIdentifier = "/Library/Audio/Plug-Ins/VST3/MockSynth.vst3|" + synthFuid;
        std::array<uint8_t, 16> fuidBytes {};
        check (PluginImportHelper::parseHexFuid16 (synthFuid, fuidBytes), "dawproject: parseHexFuid16 valid");
        mockDesc.uniqueId = PluginImportHelper::fnv1a32 (fuidBytes.data(), fuidBytes.size());
        mockDesc.isInstrument = true;
        known.addType (mockDesc);

        DawProjectImport::Options opts;
        opts.sampleRate = 48000.0;
        opts.extractFolder = tmpDir.getChildFile ("extracted_spec");
        opts.knownPlugins = &known;

        const auto res = DawProjectImport::importFile (dawFile, engine.formatManager, opts);
        check (res.ok(), "dawproject: spec-conformant import succeeded (" + res.loaded.error + ")");
        check (res.report.projectTitle == "Cubase Session One", "dawproject: metadata title");
        check (res.report.sourceApp == "Cubase 14.0.20", "dawproject: source application");
        check (std::abs (res.loaded.state.tempo - 120.0) < 0.01, "dawproject: start tempo 120");
        check (res.loaded.state.tempoChanges.size() == 1u && res.loaded.state.tempoChanges[0].bar == 2
               && std::abs (res.loaded.state.tempoChanges[0].tempo - 132.0) < 0.01, "dawproject: tempo change at bar 2 -> 132 BPM");
        check (res.report.audioTracks == 1 && res.report.instrumentTracks == 1, "dawproject: 1 audio + 1 instrument track");
        check (res.report.foldersCreated == 1 && res.report.busesCreated == 2 && res.report.vcasCreated == 1,
               "dawproject: 1 folder, 2 buses, 1 VCA");
        check (res.report.audioClipsPlaced == 1 && res.report.warpedClips == 1, "dawproject: 1 warped audio clip");
        check (res.report.noteClipsPlaced == 1, "dawproject: 1 MIDI note clip");
        check (res.report.markersImported == 2 && res.loaded.state.markers.size() == 2u, "dawproject: 2 markers");
        check (res.report.builtInDevicesMapped == 4, "dawproject: 4 built-in devices mapped (EQ, Comp, Gate, Limiter)");
        check (res.report.pluginsMapped == 1, "dawproject: 1 VST3 plug-in matched");
        check (res.report.unmappedPlugins.size() == 1, "dawproject: 1 unmapped DAW native device reported");
        check (res.report.automationLanesImported == 2, "dawproject: 2 track automation lanes imported");

        // Verify audio track details
        const SessionTrack* drums = nullptr;
        const SessionTrack* synth = nullptr;
        const SessionTrack* drumBus = nullptr;
        const SessionTrack* fxBus = nullptr;
        for (const auto& tr : res.loaded.state.tracks)
        {
            if (tr.name == "Drums") drums = &tr;
            if (tr.name == "Lead Synth") synth = &tr;
            if (tr.name == "Drum Bus") drumBus = &tr;
            if (tr.name == "Reverb FX") fxBus = &tr;
        }
        check (drums != nullptr && synth != nullptr && drumBus != nullptr && fxBus != nullptr, "dawproject: found expected tracks");
        if (drums != nullptr && drumBus != nullptr && fxBus != nullptr)
        {
            check (drums->folderId != 0, "dawproject: Drums nested in Rhythm Section folder");
            check (drums->outputBusId == drumBus->id, "dawproject: Drums routed to Drum Bus");
            check (std::abs (drums->gainDb - (-3.0f)) < 0.05f, "dawproject: Drums volume -3 dB");
            check (std::abs (drums->pan - (-0.5f)) < 0.02f, "dawproject: Drums pan -0.5");
            check (drums->sends.size() == 1u && drums->sends[0].busId == fxBus->id
                   && drums->sends[0].preFader && std::abs (drums->sends[0].gainDb - (-6.0f)) < 0.05f,
                   "dawproject: Drums pre-fader send to Reverb FX at -6 dB");
            check (drums->clips.size() == 1u && drums->clips[0].position == 48000 * 2
                   && drums->clips[0].offset == 12000 && drums->clips[0].fadeIn == 2400 && drums->clips[0].fadeOut == 4800,
                   "dawproject: Drum Loop clip position/offset/fades");
            check (drums->clips[0].tempoFollow.warps.size() == 2u
                   && std::abs (drums->clips[0].tempoFollow.bpm - 120.0) < 0.5,
                   "dawproject: Drum Loop warp markers imported");
            check (drums->volumeEnvelope.points.size() == 3u, "dawproject: volume automation hold step + linear point");
            check (drums->panEnvelope.points.size() == 2u
                   && std::abs (drums->panEnvelope.points[0].value - (-1.0f)) < 0.02f
                   && std::abs (drums->panEnvelope.points[1].value - 1.0f) < 0.02f,
                   "dawproject: pan automation -1 -> +1");

            // 6-band EQ split into 2 ParametricEq slots + Comp + Gate = 4 slots on Drums
            const auto fxIt = res.loaded.effects.find (drums->id);
            check (fxIt != res.loaded.effects.end() && fxIt->second != nullptr
                   && fxIt->second->getNumChildElements() == 4,
                   "dawproject: 6-band EQ split into 2 Torqwave EQ slots + Compressor + Gate");
        }
        if (synth != nullptr)
        {
            check (synth->isInstrument && synth->solo, "dawproject: Lead Synth is instrument + solo");
            check (std::abs (synth->pan - 0.5f) < 0.02f, "dawproject: Lead Synth pan +0.5");
            check (synth->noteClips.size() == 1u, "dawproject: Lead Synth has 1 NoteClip");
            if (! synth->noteClips.empty())
            {
                const auto& nc = synth->noteClips[0];
                check (nc.notes.size() == 2u && nc.channel == 3, "dawproject: 2 notes on MIDI channel 3 (0-based 2)");
                check (nc.loopLength == 48000, "dawproject: loopLength = 2 beats = 48000 frames");
                check (nc.lanes.size() == 2u, "dawproject: CC1 + PitchBend lanes imported");
            }
            const auto fxIt = res.loaded.effects.find (synth->id);
            check (fxIt != res.loaded.effects.end() && fxIt->second != nullptr && fxIt->second->getNumChildElements() == 1,
                   "dawproject: matched VST3 synth slot attached");
            if (fxIt != res.loaded.effects.end() && fxIt->second != nullptr)
            {
                auto* slot = fxIt->second->getFirstChildElement();
                auto* stateEl = slot != nullptr ? slot->getChildByName ("STATE") : nullptr;
                check (stateEl != nullptr && stateEl->getAllSubText().isNotEmpty(),
                       "dawproject: matched VST3 synth transferred .vstpreset state");
            }
        }
    }

    //==========================================================================
    // Test 2: Torqwave Export -> Re-Import full round-trip
    void testExportAndRoundTrip (AudioEngine& engine, const torq::File& tmpDir)
    {
        const auto wavFile = writeTestWav (engine.formatManager, tmpDir, "guitar.wav", 48000.0, 48000 * 3, 330.0f);
        auto loadedWav = AudioFileIO::load (wavFile, engine.formatManager);
        check (loadedWav.snapshot != nullptr, "dawproject rt: loaded source wav");

        SessionState src = SessionState::newEmpty (48000.0);
        src.tempo = 128.0;
        src.beatsPerBar = 4;
        src.notes = "Round-trip session note";
        src.tempoChanges.push_back ({ 4, 140.0, 3 });

        SessionTrack master;
        master.id = src.nextId++;
        master.name = "Master";
        master.isBus = true;
        master.isMaster = true;
        master.gainDb = -0.5f;

        SessionTrack folder;
        folder.id = src.nextId++;
        folder.name = "Guitars";
        folder.isFolder = true;

        SessionTrack bus;
        bus.id = src.nextId++;
        bus.name = "FX Return";
        bus.isBus = true;
        bus.gainDb = -4.0f;

        SessionTrack audioTr;
        audioTr.id = src.nextId++;
        audioTr.name = "Lead Guitar";
        audioTr.folderId = folder.id;
        audioTr.gainDb = -2.5f;
        audioTr.pan = -0.35f;
        audioTr.sends.push_back ({ bus.id, -8.0f, true });
        audioTr.volumeEnvelope.add (0, -6.0f);
        audioTr.volumeEnvelope.add (48000, 0.0f);
        audioTr.panEnvelope.add (0, -0.8f);
        audioTr.panEnvelope.add (48000, 0.8f);

        SessionClip clip;
        clip.id = src.nextId++;
        clip.name = "Gtr Take 1";
        clip.source = wavFile;
        clip.audio = loadedWav.snapshot;
        clip.position = 22500; // 1 beat at 128 BPM
        clip.offset = 4800;
        clip.length = 48000;
        clip.fadeIn = 1200;
        clip.fadeOut = 2400;
        clip.gainEnvelope.add (0, -3.0f);
        clip.gainEnvelope.add (24000, 2.0f);
        audioTr.clips.push_back (clip);

        SessionTrack instTr;
        instTr.id = src.nextId++;
        instTr.name = "Keys";
        instTr.isInstrument = true;
        instTr.musical = true;
        instTr.gainDb = -1.0f;
        instTr.pan = 0.25f;

        NoteClip nc;
        nc.id = src.nextId++;
        nc.name = "Chord Prog";
        nc.position = 0;
        nc.length = 90000;
        nc.channel = 2;
        nc.notes.push_back ({ 60, 0, 22500, 0.75f });
        nc.notes.push_back ({ 67, 22500, 22500, 0.85f });
        ControllerLane modLane;
        modLane.controller = 1;
        modLane.envelope.add (0, 0.25f);
        modLane.envelope.add (45000, 0.75f);
        nc.lanes.push_back (modLane);
        instTr.noteClips.push_back (nc);

        SessionTrack vca;
        vca.id = src.nextId++;
        vca.name = "All VCA";
        vca.isVca = true;
        vca.gainDb = -1.0f;

        src.tracks = { folder, audioTr, instTr, bus, vca, master };
        src.markers.push_back ({ 0, 0, "Start", 0 });
        src.markers.push_back ({ 90000, 0, "Verse", 1 });

        // Build TrackEffects XML for audioTr (Parametric EQ + Compressor) and master (Limiter)
        auto makeEffectsProvider = [&] (torq::uint32 tid) -> std::unique_ptr<torq::XmlElement>
        {
            if (tid == audioTr.id)
            {
                auto fx = std::make_unique<torq::XmlElement> ("EFFECTS");
                if (auto eqDesc = PluginImportHelper::findBuiltInDescription (BuiltInEffects::parametricEqId))
                {
                    BuiltInEffects::ParametricEqProcessor eq;
                    eq.setBand (0, true, { Equalizer::BandType::peak, 800.0, 4.5, 1.8 });
                    torq::MemoryBlock st;
                    eq.getStateInformation (st);
                    fx->addChildElement (PluginImportHelper::buildSlotXmlWithRawState (
                        *eqDesc, false, 1u, std::span<const uint8_t> (static_cast<const uint8_t*> (st.getData()), st.getSize())).release());
                }
                if (auto cDesc = PluginImportHelper::findBuiltInDescription (BuiltInEffects::compressorId))
                {
                    BuiltInEffects::CompressorProcessor comp;
                    auto s = comp.getSettings();
                    s.thresholdDb = -20.0;
                    s.ratio = 5.0;
                    s.attackMs = 15.0;
                    s.releaseMs = 180.0;
                    s.makeupDb = 2.5;
                    comp.setSettings (s);
                    torq::MemoryBlock st;
                    comp.getStateInformation (st);
                    fx->addChildElement (PluginImportHelper::buildSlotXmlWithRawState (
                        *cDesc, false, 2u, std::span<const uint8_t> (static_cast<const uint8_t*> (st.getData()), st.getSize())).release());
                }
                return fx;
            }
            if (tid == master.id)
            {
                auto fx = std::make_unique<torq::XmlElement> ("EFFECTS");
                if (auto lDesc = PluginImportHelper::findBuiltInDescription (BuiltInEffects::limiterId))
                {
                    BuiltInEffects::LimiterProcessor lim;
                    auto s = lim.getSettings();
                    s.ceilingDb = -1.2;
                    s.inputGainDb = 1.5;
                    s.releaseMs = 90.0;
                    lim.setSettings (s);
                    torq::MemoryBlock st;
                    lim.getStateInformation (st);
                    fx->addChildElement (PluginImportHelper::buildSlotXmlWithRawState (
                        *lDesc, false, 3u, std::span<const uint8_t> (static_cast<const uint8_t*> (st.getData()), st.getSize())).release());
                }
                return fx;
            }
            return {};
        };

        const auto exportedFile = tmpDir.getChildFile ("roundtrip.dawproject");
        DawProjectExport::Options expOpts;
        expOpts.embedAudio = true;
        expOpts.title = "Roundtrip Song";
        expOpts.appVersion = "0.26.1";

        const auto expRes = DawProjectExport::exportFile (src, makeEffectsProvider, engine.formatManager, exportedFile, expOpts);
        check (expRes.ok() && exportedFile.existsAsFile(), "dawproject rt: export succeeded (" + expRes.error + ")");
        check (expRes.report.audioFilesEmbedded == 1, "dawproject rt: embedded 1 audio file");
        check (expRes.report.builtInDevicesExported == 3, "dawproject rt: exported 3 built-in devices");
        check (DawProjectImport::isDawProjectFile (exportedFile), "dawproject rt: exported file passes detection");

        // Re-import into a clean session
        DawProjectImport::Options impOpts;
        impOpts.sampleRate = 48000.0;
        impOpts.extractFolder = tmpDir.getChildFile ("extracted_rt");
        const auto impRes = DawProjectImport::importFile (exportedFile, engine.formatManager, impOpts);
        check (impRes.ok(), "dawproject rt: re-import succeeded (" + impRes.loaded.error + ")");
        check (impRes.report.projectTitle == "Roundtrip Song", "dawproject rt: title preserved");
        check (std::abs (impRes.loaded.state.tempo - 128.0) < 0.01, "dawproject rt: tempo 128 preserved");
        check (impRes.loaded.state.tempoChanges.size() == 1u && impRes.loaded.state.tempoChanges[0].bar == 4
               && std::abs (impRes.loaded.state.tempoChanges[0].tempo - 140.0) < 0.01
               && impRes.loaded.state.tempoChanges[0].beatsPerBar == 3,
               "dawproject rt: tempo & time-sig change at bar 4 preserved");
        check (impRes.report.audioTracks == 1 && impRes.report.instrumentTracks == 1
               && impRes.report.busesCreated == 1 && impRes.report.foldersCreated == 1 && impRes.report.vcasCreated == 1,
               "dawproject rt: track hierarchy counts preserved");
        check (impRes.report.audioClipsPlaced == 1 && impRes.report.noteClipsPlaced == 1,
               "dawproject rt: clip counts preserved");
        check (impRes.report.markersImported == 2, "dawproject rt: 2 markers preserved");
        check (impRes.report.builtInDevicesMapped == 3, "dawproject rt: 3 built-in devices round-tripped");

        const SessionTrack* rtGtr = nullptr;
        const SessionTrack* rtKeys = nullptr;
        for (const auto& t : impRes.loaded.state.tracks)
        {
            if (t.name == "Lead Guitar") rtGtr = &t;
            if (t.name == "Keys") rtKeys = &t;
        }
        check (rtGtr != nullptr && rtKeys != nullptr, "dawproject rt: found re-imported tracks");
        if (rtGtr != nullptr)
        {
            check (rtGtr->folderId != 0, "dawproject rt: Lead Guitar stayed inside Guitars folder");
            check (std::abs (rtGtr->gainDb - (-2.5f)) < 0.05f, "dawproject rt: gainDb preserved");
            check (std::abs (rtGtr->pan - (-0.35f)) < 0.02f, "dawproject rt: pan preserved");
            check (rtGtr->sends.size() == 1u && rtGtr->sends[0].preFader
                   && std::abs (rtGtr->sends[0].gainDb - (-8.0f)) < 0.05f, "dawproject rt: pre-fader send preserved");
            check (rtGtr->clips.size() == 1u && std::abs (rtGtr->clips[0].position - 22500) <= 2
                   && std::abs (rtGtr->clips[0].offset - 4800) <= 2
                   && std::abs (rtGtr->clips[0].length - 48000) <= 2
                   && rtGtr->clips[0].gainEnvelope.points.size() == 2u,
                   "dawproject rt: audio clip timing + gain envelope preserved");
            check (rtGtr->volumeEnvelope.points.size() == 2u && rtGtr->panEnvelope.points.size() == 2u,
                   "dawproject rt: volume & pan envelopes preserved");
        }
        if (rtKeys != nullptr)
        {
            check (rtKeys->noteClips.size() == 1u && rtKeys->noteClips[0].notes.size() == 2u
                   && rtKeys->noteClips[0].channel == 2 && rtKeys->noteClips[0].lanes.size() == 1u,
                   "dawproject rt: MIDI notes, channel, and CC1 lane preserved");
        }
    }

    //==========================================================================
    // Test 3: Missing external audio relinker
    void testMissingSampleRelinker (AudioEngine& engine, const torq::File& tmpDir)
    {
        const auto relinkDir = tmpDir.getChildFile ("relink_samples");
        relinkDir.createDirectory();
        writeTestWav (engine.formatManager, relinkDir, "vocal_stem.wav", 48000.0, 48000, 520.0f);

        const std::string projXml = R"(<?xml version="1.0" encoding="UTF-8"?>
<Project version="1.0">
  <Application name="Studio One" version="7.0"/>
  <Transport><Tempo unit="bpm" value="120"/></Transport>
  <Structure>
    <Track id="t1" name="Vocals" contentType="audio">
      <Channel id="c1" role="regular"><Volume unit="linear" value="1.0"/></Channel>
    </Track>
  </Structure>
  <Arrangement>
    <Lanes timeUnit="beats">
      <Lanes track="t1" timeUnit="beats">
        <Clips>
          <Clip name="Vocal Hook" time="2.0" duration="2.0" contentTimeUnit="seconds">
            <Audio channels="2" duration="1.0" sampleRate="48000">
              <File path="/nonexistent/studio/folder/vocal_stem.wav" external="true"/>
            </Audio>
          </Clip>
        </Clips>
      </Lanes>
    </Lanes>
  </Arrangement>
</Project>)";

        auto parsed = DawProjectImport::parseXmlBuffer (
            std::span<const uint8_t> (reinterpret_cast<const uint8_t*> (projXml.data()), projXml.size()));
        check (parsed.ok(), "dawproject relink: XML parsed");

        auto built = DawProjectImport::buildSession (parsed.project, {}, torq::File(), tmpDir, engine.formatManager, { 48000.0 });
        check (built.ok(), "dawproject relink: session built");
        check (built.report.missingSamples.size() == 1 && built.report.missingAudioClips.size() == 1u,
               "dawproject relink: missing external sample recorded");

        const auto relinked = DawProjectImport::relinkMissingSamples (built.loaded.state, engine.formatManager, relinkDir, built.report);
        check (relinked.clipsRelinked == 1 && relinked.stillMissing.isEmpty(),
               "dawproject relink: relinked missing audio clip cleanly");
        check (! built.loaded.state.tracks.empty() && built.loaded.state.tracks[0].clips.size() == 1u,
               "dawproject relink: restored clip attached to track");
    }

    //==========================================================================
    // Test 4: PluginImportHelper .vstpreset & .fxb/.fxp round-trip
    void testPluginStatePacking()
    {
        // VST3 pack -> unpack
        const std::vector<uint8_t> comp { 10, 20, 30, 40, 50 };
        const std::vector<uint8_t> ctrl { 99, 88, 77 };
        const std::string xml = "<VST3PluginState><IComponent>" + tq::WireFormat::encodeBase64 (comp)
                              + "</IComponent><IEditController>" + tq::WireFormat::encodeBase64 (ctrl)
                              + "</IEditController></VST3PluginState>";
        const auto preset = PluginImportHelper::packVst3Preset (
            "AABBCCDDEEFF00112233445566778899",
            std::span<const uint8_t> (reinterpret_cast<const uint8_t*> (xml.data()), xml.size()));
        check (preset.size() > 48 && std::memcmp (preset.data(), "VST3", 4) == 0, "plugin helper: packed .vstpreset header");
        const auto unpacked = tq::WireFormat::unpackVst3State (preset);
        check (unpacked.component == comp && unpacked.hasController && unpacked.controller == ctrl,
               "plugin helper: .vstpreset round-trip matches IComponent + IEditController");

        // VST2 TQ2C -> CcnK FBCh
        torq::PluginDescription vst2Desc;
        vst2Desc.pluginFormatName = "VST2";
        vst2Desc.uniqueId = 0x54515632;
        std::vector<uint8_t> tq2c { 'T', 'Q', '2', 'C', 1, 0, 0, 0, 0x32, 0x56, 0x51, 0x54, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0xDE, 0xAD, 0xBE, 0xEF };
        const auto fxb = PluginImportHelper::packVst2FxbOrFxp (vst2Desc, tq2c);
        check (fxb.size() == 164u && std::memcmp (fxb.data(), "CcnK", 4) == 0 && std::memcmp (fxb.data() + 8, "FBCh", 4) == 0,
               "plugin helper: TQ2C packed to standard CcnK FBCh");
    }

    //==========================================================================
    // Test 5: Malformed, Zip-Slip, and extreme boundary safety
    void testMalformedAndSecurity (AudioEngine& engine)
    {
        check (! DawProjectImport::parseArchiveBuffer ({}).ok(), "dawproject sec: empty archive rejected");

        const std::vector<uint8_t> garbage { 1, 2, 3, 4, 5, 6, 7, 8 };
        check (! DawProjectImport::parseArchiveBuffer (garbage).ok(), "dawproject sec: non-ZIP rejected");

        // Zip-Slip path traversal inside archive
        {
            tq::ZipArchive::Builder evil;
            const std::string p = "<Project version=\"1.0\"><Application name=\"X\" version=\"1\"/></Project>";
            evil.addEntry ("project.xml", std::span<const uint8_t> (reinterpret_cast<const uint8_t*> (p.data()), p.size()), true);
            evil.addEntry ("../escape.wav", garbage, false);
            const auto bytes = evil.build();
            const auto res = DawProjectImport::parseArchiveBuffer (bytes);
            check (! res.ok(), "dawproject sec: zip-slip path traversal rejected");
        }

        // Missing project.xml
        {
            tq::ZipArchive::Builder noProj;
            noProj.addEntry ("readme.txt", garbage, true);
            check (! DawProjectImport::parseArchiveBuffer (noProj.build()).ok(), "dawproject sec: missing project.xml rejected");
        }

        // Extreme / NaN / -inf / deeply nested XML safety
        {
            const std::string weird = R"(<?xml version="1.0"?>
<Project version="1.0">
  <Application name="Fuzz" version="0"/>
  <Transport>
    <Tempo unit="bpm" value="NaN"/>
    <TimeSignature numerator="-99" denominator="0"/>
  </Transport>
  <Structure>
    <Track id="t1" name="Weird" contentType="audio">
      <Channel id="c1" role="regular" destination="c1">
        <Volume unit="decibel" value="-inf"/>
        <Pan unit="normalized" value="inf"/>
      </Channel>
    </Track>
  </Structure>
</Project>)";
            auto p = DawProjectImport::parseXmlBuffer (std::span<const uint8_t> (reinterpret_cast<const uint8_t*> (weird.data()), weird.size()));
            check (p.ok(), "dawproject sec: extreme values parsed without UB");
            DawProjectImport::Options opts;
            opts.allowExternalDiskPaths = false;
            auto b = DawProjectImport::buildSession (p.project, {}, torq::File(), torq::File(), engine.formatManager, opts);
            check (b.ok() && std::isfinite (b.loaded.state.tempo) && b.loaded.state.tracks.size() == 1u
                   && b.loaded.state.tracks[0].outputBusId == 0,
                   "dawproject sec: self-cycle blocked and NaN/inf sanitized");
        }

        // 5) 3 GiB uint32_t ZIP uncompressedSize must not underflow (maxZipTotalBytes - sz)
        {
            const std::string xml = "<?xml version=\"1.0\"?><Project version=\"1.0\"><Structure/><Arrangement/></Project>";
            tq::ZipArchive::Builder zb;
            zb.addEntry ("project.xml",
                         std::span<const uint8_t> (reinterpret_cast<const uint8_t*> (xml.data()), xml.size()), false);
            const std::string dummy = "audio";
            zb.addEntry ("audio/kick.wav",
                         std::span<const uint8_t> (reinterpret_cast<const uint8_t*> (dummy.data()), dummy.size()), false);
            auto zip = zb.build();
            for (size_t i = 0; i + 46 < zip.size(); ++i)
            {
                if (zip[i] == 0x50 && zip[i + 1] == 0x4b && zip[i + 2] == 0x01 && zip[i + 3] == 0x02)
                {
                    const uint16_t nameLen = static_cast<uint16_t> (zip[i + 28]) | (static_cast<uint16_t> (zip[i + 29]) << 8);
                    if (i + 46 + nameLen <= zip.size()
                        && std::string (reinterpret_cast<const char*> (zip.data() + i + 46), nameLen) == "audio/kick.wav")
                    {
                        const uint32_t threeGiB = 0xC0000000u;
                        std::memcpy (zip.data() + i + 24, &threeGiB, 4);
                    }
                }
            }
            const auto parsed = DawProjectImport::parseArchiveBuffer (zip);
            check (! parsed.ok() && parsed.error.containsIgnoreCase ("uncompressed size"),
                   "dawproject sec: 3 GiB uint32 ZIP entry rejected without uint64 underflow");
        }

        // 6) Non-external audio paths must stay strictly inside extractedDir (no .., absolute, or symlink escape)
        {
            const auto root = torq::File::getSpecialLocation (torq::File::tempDirectory)
                                  .getChildFile ("Torqwave_DawSec_" + torq::String::toHexString (torq::Random::getSystemRandom().nextInt()));
            const auto extractDir = root.getChildFile ("extract");
            extractDir.createDirectory();
            const auto outsideWav = writeTestWav (engine.formatManager, root, "outside.wav", 48000.0, 256);
            writeTestWav (engine.formatManager, extractDir, "legit.wav", 48000.0, 256);
            std::error_code ec;
            std::filesystem::create_symlink (outsideWav.rawFile().nativePath(),
                                             extractDir.getChildFile ("escape_link.wav").rawFile().nativePath(), ec);

            DawProjectImport::DawProjectData proj;
            proj.tempo = 120.0;
            DawProjectImport::DawTrack tr;
            tr.id = "t1";
            tr.name = "Audio";
            tr.hasAudioContent = true;
            tr.hasChannel = true;
            tr.channel.id = "c1";
            tr.channel.role = DawProjectImport::MixerRole::regular;
            proj.tracks.push_back (tr);

            auto addClip = [&] (const torq::String& name, const torq::String& p)
            {
                DawProjectImport::DawClip c;
                c.trackId = "t1";
                c.name = name;
                c.isAudio = true;
                c.audioPath = p;
                c.audioExternal = false;
                c.duration = 1.0;
                c.hasDuration = true;
                proj.clips.push_back (c);
            };
            addClip ("trav", "../outside.wav");
            addClip ("abs", outsideWav.getFullPathName());
            addClip ("legit", "legit.wav");
            const bool symlinkCreated = ! ec;
            if (symlinkCreated)
                addClip ("sym", "escape_link.wav");

            DawProjectImport::Options opts;
            opts.sampleRate = 48000.0;
            opts.allowExternalDiskPaths = false;
            const auto built = DawProjectImport::buildSession (proj, {}, extractDir, torq::File(), engine.formatManager, opts);
            const int expectedMissing = symlinkCreated ? 3 : 2;
            check (built.report.audioClipsPlaced == 1 && built.report.missingSamples.size() == expectedMissing,
                   "dawproject sec: non-external traversal, absolute path, and symlink blocked");
            root.deleteRecursively();
        }
    }
} // namespace

void runDawProjectTests (AudioEngine& engine)
{
    const auto tmpDir = torq::File::getSpecialLocation (torq::File::tempDirectory)
                          .getChildFile ("Torqwave_DawProjectTests_" + torq::String::toHexString (torq::Random::getSystemRandom().nextInt()));
    tmpDir.createDirectory();

    testSpecConformantImport (engine, tmpDir);
    testExportAndRoundTrip (engine, tmpDir);
    testMissingSampleRelinker (engine, tmpDir);
    testPluginStatePacking();
    testMalformedAndSecurity (engine);

    tmpDir.deleteRecursively();
}
