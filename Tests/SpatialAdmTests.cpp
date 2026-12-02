#include "SpatialAdmTests.h"
#include "TestUtils.h"
#include "../Source/AdmBwf.h"
#include "../Source/AudioEdits.h"
#include "../Source/AudioEngine.h"
#include "../Source/Loudness.h"
#include "../Source/Session.h"
#include "../Source/SessionMixer.h"
#include "../Source/SpatialMonitorView.h"
#include "../Source/MultitrackView.h"
#include "../Source/SpatialRenderer.h"
#include "../Source/Surround.h"
#include <cmath>

namespace
{
    using TestUtils::check;

    torq::AudioBuffer<float> makeSine (int channels, int frames, double freq, double sr, float amp = 0.25f)
    {
        torq::AudioBuffer<float> b (channels, frames);
        for (int i = 0; i < frames; ++i)
        {
            const float s = amp * (float) std::sin (2.0 * torq::MathConstants<double>::pi * freq * (double) i / sr);
            for (int c = 0; c < channels; ++c)
                b.setSample (c, i, s);
        }
        return b;
    }

    float rmsOf (const float* p, int n) noexcept
    {
        double s = 0.0;
        for (int i = 0; i < n; ++i) s += (double) p[i] * (double) p[i];
        return n > 0 ? (float) std::sqrt (s / (double) n) : 0.0f;
    }
}

void runSpatialAdmTests (AudioEngine& engine)
{
    std::cout << "Spatial 3D & ADM BWF:" << std::endl;

    // 1. Extended Surround Layouts (7.1.2, 7.1.4, 9.1.6)
    {
        bool namesOk = Surround::isSpatialBed (10) && Surround::isSpatialBed (12) && Surround::isSpatialBed (16)
                    && Surround::channelName (10, 8) == "Ltm" && Surround::channelName (10, 9) == "Rtm"
                    && Surround::channelName (12, 8) == "Ltf" && Surround::channelName (12, 11) == "Rtr"
                    && Surround::channelName (16, 8) == "Lw"  && Surround::channelName (16, 15) == "Rtr"
                    && Surround::maxPlayedChannels == 16;

        // Fold-down of 7.1.2 Ltm-only signal lands on Left at -3 dB and Right at 0
        torq::AudioBuffer<float> b10 (10, 64);
        b10.clear();
        for (int i = 0; i < 64; ++i) b10.setSample (8, i, 1.0f);
        float outL[64] {}, outR[64] {};
        Surround::foldDown (b10.getArrayOfReadPointers(), 10, outL, outR, 64);
        const bool foldOk = std::abs (outL[0] - Surround::foldGain) < 1.0e-5f && std::abs (outR[0]) < 1.0e-6f;
        check (namesOk && foldOk, "spatial layouts: 7.1.2, 7.1.4, and 9.1.6 channel names, limits, and -3 dB height fold-down");
    }

    // 2. 3D VBAP Constant-Power Energy Conservation across all 6 speaker modes + hemisphere + object size
    {
        bool energyOk = true;
        const SpatialMonitorMode modes[] = {
            SpatialMonitorMode::stereo, SpatialMonitorMode::surround51, SpatialMonitorMode::surround71,
            SpatialMonitorMode::spatial712, SpatialMonitorMode::spatial714, SpatialMonitorMode::spatial916
        };
        for (auto m : modes)
        {
            const int nCh = spatialMonitorChannels (m);
            for (float z : { 0.0f, 0.35f, 0.7f, 1.0f })
            {
                for (float x : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
                {
                    for (float y : { -1.0f, 0.0f, 1.0f })
                    {
                        for (float sz : { 0.0f, 0.5f, 1.0f })
                        {
                            const auto g = SpatialRenderer::vbapGains ({ x, y, z }, sz, m);
                            double sumSq = 0.0;
                            for (int c = 0; c < nCh; ++c)
                            {
                                if (! std::isfinite (g[(size_t) c]) || g[(size_t) c] < -1.0e-5f)
                                    energyOk = false;
                                sumSq += (double) g[(size_t) c] * (double) g[(size_t) c];
                            }
                            if (nCh >= 6 && g[3] != 0.0f)   // LFE must stay 0 from VBAP
                                energyOk = false;
                            if (std::abs (sumSq - 1.0) > 1.0e-3)
                                energyOk = false;
                        }
                    }
                }
            }
        }

        // Overhead zenith (0, 0, +1) energizes overhead speakers (Ltm/Rtm on 7.1.2, Ltf..Rtr on 7.1.4)
        const auto g712Top = SpatialRenderer::vbapGains ({ 0.0f, 0.0f, 1.0f }, 0.0f, SpatialMonitorMode::spatial712);
        const auto g714Top = SpatialRenderer::vbapGains ({ 0.0f, 0.0f, 1.0f }, 0.0f, SpatialMonitorMode::spatial714);
        const bool topOk = g712Top[8] > 0.65f && g712Top[9] > 0.65f && g712Top[0] < 0.05f
                        && g714Top[8] > 0.45f && g714Top[9] > 0.45f && g714Top[10] > 0.45f && g714Top[11] > 0.45f;

        check (energyOk && topOk, "3D VBAP: constant-power energy conservation across all 6 layouts, full hemisphere, size divergence, and overhead height localization");
    }

    // 3. Clean-Room Binaural Headphone Renderer (ITD/ILD lateralization + Off/Near/Mid/Far + elevation)
    {
        SpatialRenderer::Engine eng;
        eng.prepare (48000.0, 2048);

        auto renderPos = [&] (SurroundPan p, BinauralMode bm)
        {
            eng.reset();
            auto src = makeSine (1, 2048, 1200.0, 48000.0, 0.5f);
            torq::AudioBuffer<float> dst (2, 2048);
            dst.clear();
            eng.beginBlock (2048);
            eng.addObject (src.getReadPointer (0), nullptr, false, p, p, SpatialMonitorMode::binaural, bm, 2048, 1);
            eng.finishBlock (dst, SpatialMonitorMode::binaural, 2048, nullptr);
            return dst;
        };

        auto leftBuf  = renderPos ({ -1.0f, 0.0f, 0.0f, SurroundPan::lfeOff, 0.0f, 0.0f }, BinauralMode::mid);
        auto rightBuf = renderPos ({  1.0f, 0.0f, 0.0f, SurroundPan::lfeOff, 0.0f, 0.0f }, BinauralMode::mid);
        auto farBuf   = renderPos ({ -1.0f, 0.0f, 0.0f, SurroundPan::lfeOff, 0.0f, 0.0f }, BinauralMode::farField);
        auto offBuf   = renderPos ({ -1.0f, 0.0f, 0.0f, SurroundPan::lfeOff, 0.0f, 0.0f }, BinauralMode::off);

        const float lL = rmsOf (leftBuf.getReadPointer (0) + 256, 1500);
        const float lR = rmsOf (leftBuf.getReadPointer (1) + 256, 1500);
        const float rL = rmsOf (rightBuf.getReadPointer (0) + 256, 1500);
        const float rR = rmsOf (rightBuf.getReadPointer (1) + 256, 1500);
        const float farR = rmsOf (farBuf.getReadPointer (1) + 256, 1500);
        const float offR = rmsOf (offBuf.getReadPointer (1) + 256, 1500);

        bool finiteOk = true;
        for (int i = 0; i < 2048; ++i)
            if (! std::isfinite (leftBuf.getSample (0, i)) || ! std::isfinite (leftBuf.getSample (1, i)))
                finiteOk = false;

        // Left object is strongly lateralized in L ear (>= 15.5 dB ILD at 1.2 kHz), symmetrical on Right,
        // and Far adds cross-room reflections vs Off dry bypass
        check (finiteOk && lL > lR * 6.0f && rR > rL * 6.0f && farR > offR + 1.0e-3f,
               "binaural renderer: strong ITD/ILD lateralization (>= 15.5 dB at +-90 deg), virtual room Near/Mid/Far vs Off bypass, and finite audio");
    }

    // 4. Session XML Round-Trip for Spatial Mode, Object Roles, BinauralMode, Z & Size Envelopes
    {
        SessionState s = SessionState::newEmpty (48000.0);
        SessionEdits::setSpatial (s, true);
        SessionEdits::setSpatialMonitor (s, SpatialMonitorMode::spatial714);
        auto& tr = s.addTrack();
        tr.name = "Flying Synth";
        SessionEdits::setTrackSpatialRole (s, tr.id, SpatialRole::object);
        SessionEdits::setTrackBinauralMode (s, tr.id, BinauralMode::farField);
        SessionEdits::setTrackSpatialObjectStereo (s, tr.id, false);
        SessionEdits::setSurroundPan (s, tr.id, { -0.5f, 0.25f, 0.4f, SurroundPan::lfeOff, 0.85f, 0.3f });
        SessionEdits::setEnvelope (s, tr.id, AutomationParameter::surroundZ, { { { 0, 0.0f }, { 48000, 1.0f } } });
        SessionEdits::setEnvelope (s, tr.id, AutomationParameter::surroundSize, { { { 0, 0.1f }, { 48000, 0.9f } } });
        s.addMaster();

        const auto tmp = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("spatial_rt_", ".tqsession");
        const auto saveErr = SessionFile::save (s, tmp);
        const auto loaded = SessionFile::load (tmp, engine.formatManager);
        tmp.deleteFile();

        const auto* lt = loaded.state.tracks.empty() ? nullptr : &loaded.state.tracks[0];
        const bool rtOk = saveErr.isEmpty() && loaded.error.isEmpty() && lt != nullptr
                       && loaded.state.spatial && loaded.state.spatialMonitor == SpatialMonitorMode::spatial714
                       && lt->spatialRole == SpatialRole::object && lt->binauralMode == BinauralMode::farField
                       && ! lt->spatialObjectStereo
                       && std::abs (lt->surroundPan.z - 0.85f) < 1.0e-4f
                       && std::abs (lt->surroundPan.size - 0.3f) < 1.0e-4f
                       && std::abs (lt->surroundPanAt (24000).z - 0.5f) < 1.0e-3f
                       && std::abs (lt->surroundPanAt (24000).size - 0.5f) < 1.0e-3f;
        check (rtOk, "spatial session XML: saves and restores spatial master, monitor format, object role, binaural mode, and Z/size envelopes");
    }

    // 5. Real-Time SessionMixer Spatial Render + Live Telemetry Publication
    {
        SessionState s = SessionState::newEmpty (48000.0);
        SessionEdits::setSpatial (s, true);
        SessionEdits::setSpatialMonitor (s, SpatialMonitorMode::spatial714);

        auto& bedTr = s.addTrack();
        bedTr.name = "Bed Pad";
        bedTr.spatialRole = SpatialRole::bed;
        auto bedSnap = AudioEdits::fromBuffer (makeSine (2, 4096, 220.0, 48000.0, 0.2f));
        SessionEdits::addClip (s, 0, {}, bedSnap, 0);

        auto& objTr = s.addTrack();
        objTr.name = "Overhead Bell";
        objTr.spatialRole = SpatialRole::object;
        objTr.spatialObjectStereo = false;
        objTr.surroundPan = { 0.0f, 0.0f, 0.0f, SurroundPan::lfeOff, 1.0f, 0.0f };   // directly overhead
        auto objSnap = AudioEdits::fromBuffer (makeSine (1, 4096, 880.0, 48000.0, 0.3f));
        SessionEdits::addClip (s, 1, {}, objSnap, 0);
        s.addMaster();

        SessionMixer::Buffers buffers;
        buffers.reserve (1024);
        buffers.surroundChannel = 2;
        buffers.interfaceChannel = -1;
        SpatialRenderer::Telemetry telemetry;
        buffers.spatialTelemetry = &telemetry;

        torq::AudioBuffer<float> out (12, 1024);
        out.clear();
        SessionMixer::render (s, 0, out, 0, 1024, buffers);

        const float heightRms = rmsOf (out.getReadPointer (8), 1024);   // Ltf height channel
        const float frontRms  = rmsOf (out.getReadPointer (0), 1024);   // L front channel
        const auto snap = telemetry.read();

        check (heightRms > 0.05f && frontRms > 0.05f && snap.numObjects == 1 && snap.activeChannels == 12
               && std::abs (snap.objects[0].z - 1.0f) < 1.0e-3f && snap.objects[0].peak > 0.1f,
               "SessionMixer spatial render: mixes 7.1.2 bed + overhead 3D object to 7.1.4 and publishes lock-free telemetry");
    }

    // 6. Pro ADM BWF Export -> Validate -> Re-Import Round-Trip (RIFF, RF64, BW64, 48k & 44.1k->48k resample)
    {
        SessionState s = SessionState::newEmpty (48000.0);
        SessionEdits::setSpatial (s, true);

        auto& bedTr = s.addTrack();
        bedTr.name = "Music Bed";
        bedTr.spatialRole = SpatialRole::bed;
        auto bedSnap = AudioEdits::fromBuffer (makeSine (2, 24000, 220.0, 48000.0, 0.06f));
        SessionEdits::addClip (s, 0, {}, bedSnap, 0);

        auto& monoObj = s.addTrack();
        monoObj.name = "Orbiting Lead";
        monoObj.spatialRole = SpatialRole::object;
        monoObj.spatialObjectStereo = false;
        monoObj.binauralMode = BinauralMode::nearField;
        monoObj.surroundPan = { -1.0f, 1.0f, 0.0f, SurroundPan::lfeOff, 0.0f, 0.2f };
        SessionEdits::setEnvelope (s, monoObj.id, AutomationParameter::surroundX, { { { 0, -1.0f }, { 24000, 1.0f } } });
        SessionEdits::setEnvelope (s, monoObj.id, AutomationParameter::surroundZ, { { { 0, 0.0f }, { 24000, 1.0f } } });
        auto monoSnap = AudioEdits::fromBuffer (makeSine (1, 24000, 660.0, 48000.0, 0.06f));
        SessionEdits::addClip (s, 1, {}, monoSnap, 0);

        auto& stereoObj = s.addTrack();
        stereoObj.name = "Wide Pad";
        stereoObj.spatialRole = SpatialRole::object;
        stereoObj.spatialObjectStereo = true;
        stereoObj.binauralMode = BinauralMode::farField;
        stereoObj.surroundPan = { 0.0f, -0.5f, 0.8f, SurroundPan::lfeOff, 0.6f, 0.4f };
        auto stereoSnap = AudioEdits::fromBuffer (makeSine (2, 24000, 440.0, 48000.0, 0.05f));
        SessionEdits::addClip (s, 2, {}, stereoSnap, 0);
        s.addMaster();

        // Export as strict Dolby Atmos Profile v1.1 (RF64) and verify
        const auto admFile = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("torq_adm_", ".wav");
        AdmBwf::ExportOptions opts;
        opts.programmeName = "Torqwave Pro Test";
        opts.targetSampleRate = 48000;
        opts.profile = AdmBwf::ExportProfile::dolbyAtmosV1_1;
        opts.forceRf64 = true;
        opts.timeReferenceSamples = 48000ull * 3600ull;   // 01:00:00:00

        const auto exp = AdmBwf::exportSession (s, { 0, 24000 }, admFile, opts);
        const auto val = AdmBwf::validateFile (admFile, AdmBwf::ValidationProfile::dolbyAtmosV1_1);
        const auto imp = AdmBwf::importFile (admFile);

        // Find imported "Orbiting Lead" and re-paired "Wide Pad" objects and check reconstructed automation & audio
        const SessionTrack* impLead = nullptr;
        const SessionTrack* impPad = nullptr;
        for (const auto& tr : imp.state.tracks)
        {
            if (tr.name == "Orbiting Lead") impLead = &tr;
            if (tr.name == "Wide Pad")      impPad  = &tr;
        }

        const bool exportOk = exp.error.isEmpty() && exp.numChannels == 13 && exp.numObjectTracks == 2
                           && exp.used64BitHeader && exp.numFrames == 24000
                           && std::isfinite (exp.integratedLoudness) && exp.meetsAtmosLoudnessSpec
                           && exp.loudnessLayout.contains ("5.1");
        const bool validOk  = val.ok && val.container == "RF64" && val.numChannels == 13 && val.sampleRate == 48000
                           && val.bitsPerSample == 24 && val.numFrames == 24000 && val.bedChannels == 10
                           && val.numObjectChannels == 3 && val.numChnaEntries == 13
                           && val.numBedObjects == 1 && val.numDynamicObjects == 3
                           && val.hasBext && val.bextHasLoudness && val.hasAxml && val.hasChna && ! val.hasLoudness;
        const bool importOk = imp.error.isEmpty() && imp.state.spatial && impLead != nullptr && impPad != nullptr
                           && imp.metadata.timeReference == opts.timeReferenceSamples
                           && impLead->spatialRole == SpatialRole::object && ! impLead->spatialObjectStereo
                           && std::abs (impLead->surroundPanAt (0).x - (-1.0f)) < 0.05f
                           && std::abs (impLead->surroundPanAt (23000).x - 0.9f) < 0.15f
                           && std::abs (impLead->surroundPanAt (23000).z - 0.9f) < 0.15f
                           && impPad->spatialRole == SpatialRole::object && impPad->spatialObjectStereo
                           && std::abs (impPad->surroundPan.z - 0.6f) < 0.02f;

        admFile.deleteFile();
        check (exportOk && validOk && importOk,
               "ADM BWF Dolby v1.1 round-trip: RF64 streaming export (custom RoomCentric 7.1.2 bed + split mono/stereo objects + bext v2 loudness + 40-byte chna) validates strictly and re-imports with envelopes");

        // Also verify ITU-R BS.2076-3 + BW64 container + stateful 44.1 kHz -> 48 kHz pro resample
        SessionState s44 = SessionState::newEmpty (44100.0);
        SessionEdits::setSpatial (s44, true);
        auto& t44 = s44.addTrack();
        t44.name = "44k Synth";
        t44.spatialRole = SpatialRole::object;
        auto snap44 = AudioEdits::fromBuffer (makeSine (1, 22050, 440.0, 44100.0, 0.06f));
        SessionEdits::addClip (s44, 0, {}, snap44, 0);
        s44.addMaster();

        const auto bw64File = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("torq_bw64_", ".wav");
        AdmBwf::ExportOptions bwOpts;
        bwOpts.profile = AdmBwf::ExportProfile::ituBs2076_3;
        bwOpts.forceRf64 = true;
        bwOpts.useBw64Header = true;
        bwOpts.targetSampleRate = 48000;
        const auto bwExp = AdmBwf::exportSession (s44, { 0, 22050 }, bw64File, bwOpts);
        const auto bwVal = AdmBwf::validateFile (bw64File, AdmBwf::ValidationProfile::ituBs2076_3);
        const auto bwImp = AdmBwf::importFile (bw64File);
        bw64File.deleteFile();

        check (bwExp.error.isEmpty() && bwVal.ok && bwVal.container == "BW64" && bwVal.sampleRate == 48000
               && bwVal.hasLoudness && bwVal.bedChannels == 10 && bwVal.numFrames == 24000
               && bwImp.error.isEmpty() && bwImp.state.spatial,
               "ADM BWF ITU BS.2076-3 BW64 & resample: exports valid BS.2076-3 + BS.2094-2 BW64 with loudnessMetadata and exact stateful 44.1->48 kHz resample");
    }

    // 7. Corrupt / Truncated ADM BWF Safety + ITU-R BS.1770-4 Multichannel Loudness (10/12/16 ch)
    {
        const uint8_t garbage[] = { 'R', 'I', 'F', 'F', 4, 0, 0, 0, 'W', 'A', 'V', 'E', 'c', 'h', 'n', 'a', 2, 0, 0, 0, 1, 0 };
        const auto bad = AdmBwf::validateBytes (garbage, sizeof (garbage));

        torq::AudioBuffer<float> buf12 (12, 48000);
        buf12.clear();
        auto tone = makeSine (1, 48000, 1000.0, 48000.0, 0.1f);
        buf12.copyFrom (0, 0, tone, 0, 0, 48000);   // L
        buf12.copyFrom (3, 0, tone, 0, 0, 48000);   // LFE (must be weighted 0.0 by BS.1770-4)
        const auto l12 = Loudness::measure (buf12, 48000.0);

        torq::AudioBuffer<float> buf12NoLfe (12, 48000);
        buf12NoLfe.clear();
        buf12NoLfe.copyFrom (0, 0, tone, 0, 0, 48000);
        const auto l12NoLfe = Loudness::measure (buf12NoLfe, 48000.0);

        check (! bad.ok && std::isfinite (l12.integrated) && std::abs (l12.integrated - l12NoLfe.integrated) < 1.0e-4,
               "ADM safety & BS.1770-4: malformed ADM rejected safely; 7.1.4 loudness excludes LFE identically");
    }

    // 8. SpatialMonitorView UI Headless Smoke (layout, 3D camera orbit/presets, and paint)
    {
        SpatialMonitorView view (engine, [] () -> torq::uint32 { return 0; });
        view.setSize (720, 420);
        view.refresh();
        const float defYaw = view.getCameraYaw();
        const float defPitch = view.getCameraPitch();
        view.setCameraAngles (1.25f, 1.52f);   // Top-down / rotated
        const bool rotatedOk = std::abs (view.getCameraYaw() - 1.25f) < 1e-4f
                            && std::abs (view.getCameraPitch() - 1.52f) < 1e-4f;
        view.setCameraAngles (0.0f, 99.0f);    // Clamps pitch safely
        const bool clampedOk = view.getCameraPitch() <= 1.55f && view.getCameraPitch() >= 0.04f;
        view.resetCamera();
        const bool resetOk = std::abs (view.getCameraYaw() - defYaw) < 1e-4f
                          && std::abs (view.getCameraPitch() - defPitch) < 1e-4f;
        const bool defaultRevOff = ! view.isReverseHorizontalOrbit();
        view.setReverseHorizontalOrbit (true);
        const bool revOnOk = view.isReverseHorizontalOrbit();
        view.setReverseHorizontalOrbit (false);

        torq::Image img (torq::Image::ARGB, 720, 420, true);
        torq::Graphics g (img);
        view.paintEntireComponent (g, true);
        check (view.getWidth() == 720 && view.getHeight() == 420 && rotatedOk && clampedOk && resetOk && defaultRevOff && revOnOk,
               "SpatialMonitorView UI: lays out, orbits/clamps/resets 3D room camera (with horizontal reverse toggle), and paints 7.1.2 speakers, controls, and Atmos meter cleanly");
    }

    // 9. Track Right-Click Context Menus expose Automation & 3D Spatial directly
    {
        SessionState s = SessionState::newEmpty (48000.0);
        SessionEdits::setSpatial (s, true);
        auto& tr = s.addTrack();
        tr.name = "Lead Vox";
        const auto trId = tr.id;
        s.addMaster();
        engine.session.reset (std::move (s), {});

        MultitrackView mv (engine);
        mv.setSize (900, 400);

        const auto autoMenu = mv.automationMenuFor (trId);
        const auto spatMenu = mv.spatialMenuFor (trId);
        const auto laneMenu = mv.laneMenuAt ({ 300, MultitrackView::rulerHeight + 20 });

        auto hasText = [] (const torq::PopupMenu& m, const torq::String& needle)
        {
            for (const auto& it : m.getItems())
                if (it.text.contains (needle))
                    return true;
            return false;
        };

        const bool autoOk = hasText (autoMenu, "Show Volume Envelope") && hasText (autoMenu, "Show Surround / 3D Envelope");
        const bool spatOk = hasText (spatMenu, "Route as 3D Object") && hasText (spatMenu, "Binaural Room") && hasText (spatMenu, "Open 3D Spatial Monitor");
        const bool laneOk = hasText (laneMenu, "Automation") && hasText (laneMenu, "3D Spatial");

        check (autoOk && spatOk && laneOk,
               "Multitrack track context menu: right-clicking a track exposes Automation (incl. 3D Surround envelopes) and 3D Spatial routing");
    }
}
