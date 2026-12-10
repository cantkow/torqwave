#include "SpatialRenderComplianceTests.h"
#include "TestPlugins.h"
#include "TestUtils.h"
#include "../Source/AudioEdits.h"
#include "../Source/AudioEngine.h"
#include "../Source/BuiltInEffects.h"
#include "../Source/Loudness.h"
#include "../Source/MixerView.h"
#include "../Source/Session.h"
#include "../Source/SessionMixer.h"
#include "../Source/SpatialMonitorView.h"
#include "../Source/SpatialRenderer.h"
#include "../Source/Surround.h"
#include "../Source/SurroundPad.h"
#include "../Source/TrackEffects.h"
#include <cmath>
#include <cstring>

namespace
{
    using TestUtils::check;

    torq::AudioBuffer<float> makeSine (int channels, int frames, double freq, double sr, float amp = 0.25f, double phase = 0.0)
    {
        torq::AudioBuffer<float> b (channels, frames);
        for (int i = 0; i < frames; ++i)
        {
            const float s = amp * (float) std::sin (torq::MathConstants<double>::twoPi * freq * (double) i / sr + phase);
            for (int ch = 0; ch < channels; ++ch)
                b.setSample (ch, i, s);
        }
        return b;
    }

    AudioDocument::Snapshot makeNoiseSnap (int channels, int length, uint64_t seed, float amp = 0.20f)
    {
        torq::Random r (seed);
        torq::AudioBuffer<float> b (channels, length);
        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < length; ++i)
                b.setSample (ch, i, (r.nextFloat() * 2.0f - 1.0f) * amp);

        std::vector<AudioSnapshot::Segment> segs { { std::make_shared<const AudioBlock> (std::move (b)), 0, length } };
        return std::make_shared<const AudioSnapshot> (channels, std::move (segs));
    }

    float rmsOf (const float* p, int n) noexcept
    {
        double s = 0.0;
        for (int i = 0; i < n; ++i)
            s += (double) p[i] * (double) p[i];
        return n > 0 ? (float) std::sqrt (s / (double) n) : 0.0f;
    }

    torq::AudioBuffer<float> renderAtBlockSize (const SessionState& s, int numFrames, int blockSize, SessionMixer::Inserts* inserts = nullptr)
    {
        const int ch = s.masterChannels();
        torq::AudioBuffer<float> out (ch, numFrames);
        out.clear();

        SessionMixer::Buffers buffers;
        buffers.reserve (torq::jmax (64, blockSize));
        buffers.surroundChannel = (ch > 2) ? 2 : -1;
        buffers.interfaceChannel = -1;

        if (inserts != nullptr)
            SessionMixer::prime (s, 0, buffers, *inserts);

        for (int p = 0; p < numFrames; p += blockSize)
            SessionMixer::render (s, p, out, p, torq::jmin (blockSize, numFrames - p), buffers, inserts);

        return out;
    }

    bool buffersBitIdentical (const torq::AudioBuffer<float>& a, const torq::AudioBuffer<float>& b) noexcept
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;
        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            if (std::memcmp (a.getReadPointer (ch), b.getReadPointer (ch), sizeof (float) * (size_t) a.getNumSamples()) != 0)
                return false;
        return true;
    }

    // =========================================================================
    // 1. Layouts (LAY-001, LAY-004, LAY-005, LAY-006)
    // =========================================================================
    void testLayouts()
    {
        using L = Surround::Layout;
        const bool umbOk = Surround::layoutBs2051Name (L::stereo) == "0+2+0"
                        && Surround::layoutBs2051Name (L::fiveOne) == "0+5+0"
                        && Surround::layoutBs2051Name (L::fiveOneFour) == "4+5+0"
                        && Surround::layoutBs2051Name (L::sevenOne) == "0+7+0"
                        && Surround::layoutBs2051Name (L::sevenOneTwo) == "2+7+0"
                        && Surround::layoutBs2051Name (L::sevenOneFour) == "4+7+0"
                        && Surround::layoutBs2051Name (L::nineOneSix) == "6+9+0"
                        && Surround::layoutBs2051Name (L::headphones) == "System Z";

        const bool labelsOk = Surround::ituSpeakerLabel (L::sevenOneFour, 0) == "M+030"
                           && Surround::ituSpeakerLabel (L::sevenOneFour, 3) == "LFE1"
                           && Surround::ituSpeakerLabel (L::sevenOneFour, 8) == "U+045"
                           && Surround::ituSpeakerLabel (L::sevenOneFour, 11) == "U-135"
                           && Surround::ituSpeakerLabel (L::nineOneSix, 8) == "M+060"
                           && Surround::ituSpeakerLabel (L::nineOneSix, 9) == "M-060"
                           && Surround::ituSpeakerLabel (L::headphones, 0) == "HP_L"
                           && Surround::ituSpeakerLabel (L::headphones, 1) == "HP_R";

        // 10-ch 5.1.4 (System D) vs 10-ch 7.1.2 (BS.2094-2) disambiguated cleanly by Layout enum
        const bool disambigOk = Surround::layoutChannels (L::fiveOneFour) == 10
                             && Surround::layoutChannels (L::sevenOneTwo) == 10
                             && Surround::channelName (L::fiveOneFour, 4) == "Ls"
                             && Surround::channelName (L::fiveOneFour, 6) == "Ltf"
                             && Surround::ituSpeakerLabel (L::fiveOneFour, 6) == "U+030"
                             && Surround::ituSpeakerLabel (L::fiveOneFour, 8) == "U+110"
                             && Surround::channelName (L::sevenOneTwo, 4) == "Lss"
                             && Surround::channelName (L::sevenOneTwo, 8) == "Ltm"
                             && Surround::ituSpeakerLabel (L::sevenOneTwo, 8) == "U+090"
                             && spatialMonitorLayout (SpatialMonitorMode::spatial514) == L::fiveOneFour
                             && spatialMonitorLayout (SpatialMonitorMode::spatial712) == L::sevenOneTwo;

        // Upper layer nominal elevations are +30 deg per BS.2051-3 Table 1 / System D / System J
        bool elevOk = true;
        for (auto l : { L::fiveOneFour, L::sevenOneTwo, L::sevenOneFour, L::nineOneSix })
        {
            for (const auto& sp : Surround::layoutSpeakers (l))
            {
                if (sp.cartZ > 0.5f && std::abs (sp.elDeg - 30.0f) > 1.0e-4f)
                    elevOk = false;
            }
        }

        check (umbOk && labelsOk && disambigOk && elevOk,
               "LAY-001/004/005/006: BS.2051-3 U+M+B names, speaker labels, System Z HP_L/HP_R, 5.1.4 vs 7.1.2 disambiguation, and +30 deg nominal heights");
    }

    // =========================================================================
    // 2. BS.2127-1 Section 7.3.10 Cartesian Point-Source Panner (REN-001/002/006)
    // =========================================================================
    void testCartesianPointSource()
    {
        using L = Surround::Layout;
        bool isolationOk = true;
        bool cornerOk = true;
        bool earNoHeightLeak = true;
        bool sweepOk = true;

        // Every non-LFE speaker of 5.1.4, 7.1.2, 7.1.4, 9.1.6 isolates to 1.0 +/- 1e-6 at its own Cartesian coords
        for (auto layout : { L::fiveOne, L::fiveOneFour, L::sevenOne, L::sevenOneTwo, L::sevenOneFour, L::nineOneSix })
        {
            const int nCh = Surround::layoutChannels (layout);
            for (const auto& sp : Surround::layoutSpeakers (layout))
            {
                if (sp.isLfe)
                    continue;

                const auto g = SpatialRenderer::objectGains ({ sp.cartX, sp.cartY, sp.cartZ, true }, 0.0f, 0.0f, 0.0f, layout);
                double sumSq = 0.0;
                for (int c = 0; c < nCh; ++c)
                {
                    const float v = g[(size_t) c];
                    sumSq += (double) v * (double) v;
                    if (c == sp.channel)
                    {
                        if (std::abs (v - 1.0f) > 1.0e-6f)
                            isolationOk = false;
                    }
                    else
                    {
                        if (std::abs (v) > 1.0e-6f)
                            isolationOk = false;
                    }
                }
                if (std::abs (sumSq - 1.0) > 1.0e-6)
                    isolationOk = false;
            }
        }

        // Front-Left corner (-1, 1, 0) isolates strictly to L (ch 0) in every layout
        for (auto layout : { L::stereo, L::fiveOne, L::fiveOneFour, L::sevenOne, L::sevenOneTwo, L::sevenOneFour, L::nineOneSix })
        {
            const auto g = SpatialRenderer::objectGains ({ -1.0f, 1.0f, 0.0f, true }, 0.0f, 0.0f, 0.0f, layout);
            if (std::abs (g[0] - 1.0f) > 1.0e-6f)
                cornerOk = false;
            for (int c = 1; c < Surround::layoutChannels (layout); ++c)
                if (std::abs (g[(size_t) c]) > 1.0e-6f)
                    cornerOk = false;
        }

        // Ear-level interior (z = 0, including exact center (0, 0, 0)) NEVER leaks into height speakers
        for (auto layout : { L::fiveOneFour, L::sevenOneTwo, L::sevenOneFour, L::nineOneSix })
        {
            const auto& specs = Surround::layoutSpeakers (layout);
            for (float x : { -0.8f, -0.3f, 0.0f, 0.3f, 0.8f })
            {
                for (float y : { -0.8f, -0.2f, 0.0f, 0.5f, 0.8f })
                {
                    const auto g = SpatialRenderer::objectGains ({ x, y, 0.0f, true }, 0.0f, 0.0f, 0.0f, layout);
                    for (const auto& sp : specs)
                        if (sp.cartZ > 0.5f && std::abs (g[(size_t) sp.channel]) > 1.0e-6f)
                            earNoHeightLeak = false;
                }
            }
        }

        // Full 3D sweep including negative Z in [-1, 1] (REN-002): <= 8 active speakers, exact unit power, zero LFE
        for (auto layout : { L::fiveOneFour, L::sevenOneTwo, L::sevenOneFour, L::nineOneSix })
        {
            const int nCh = Surround::layoutChannels (layout);
            for (float z : { -1.0f, -0.5f, 0.0f, 0.25f, 0.5f, 1.0f })
            {
                for (float y : { -1.0f, -0.35f, 0.0f, 0.45f, 1.0f })
                {
                    for (float x : { -1.0f, -0.4f, 0.0f, 0.4f, 1.0f })
                    {
                        const auto g = SpatialRenderer::objectGains ({ x, y, z, true }, 0.0f, 0.0f, 0.0f, layout);
                        int active = 0;
                        double sumSq = 0.0;
                        for (int c = 0; c < nCh; ++c)
                        {
                            const float v = g[(size_t) c];
                            if (! std::isfinite (v) || v < -1.0e-6f)
                                sweepOk = false;
                            if (v > 1.0e-6f)
                                ++active;
                            sumSq += (double) v * (double) v;
                        }
                        if (active == 0 || active > 8 || g[3] != 0.0f || std::abs (sumSq - 1.0) > 1.0e-5)
                            sweepOk = false;
                    }
                }
            }
        }

        check (isolationOk && cornerOk && earNoHeightLeak && sweepOk,
               "REN-001/002/006: BS.2127-1 7.3.10 Cartesian point-source isolates every speaker, zero ear-level height leakage, <= 8 active speakers, exact unit power across Z in [-1, 1]");
    }

    // =========================================================================
    // 3. BS.2127-1 Section 7.3.11 Cartesian Extent Panner + Errata (REN-007)
    // =========================================================================
    void testCartesianExtent()
    {
        using L = Surround::Layout;
        bool unitPowerOk = true;
        bool continuityOk = true;
        bool symmetryOk = true;

        const float sizes[] = { 0.0f, 0.05f, 0.10f, 0.1333f, 0.20f, 0.35f, 0.50f, 0.75f, 1.0f };
        for (auto layout : { L::stereo, L::fiveOne, L::fiveOneFour, L::sevenOne, L::sevenOneTwo, L::sevenOneFour, L::nineOneSix })
        {
            const int nCh = Surround::layoutChannels (layout);
            for (float sz : sizes)
            {
                for (float z : { -1.0f, 0.0f, 0.5f, 1.0f })
                {
                    for (float y : { -1.0f, 0.0f, 1.0f })
                    {
                        for (float x : { -1.0f, 0.0f, 1.0f })
                        {
                            const auto g = SpatialRenderer::objectGains ({ x, y, z, true }, sz, sz, sz, layout);
                            double sumSq = 0.0;
                            for (int c = 0; c < nCh; ++c)
                            {
                                const float v = g[(size_t) c];
                                if (! std::isfinite (v) || v < -1.0e-6f)
                                    unitPowerOk = false;
                                sumSq += (double) v * (double) v;
                            }
                            if (nCh >= 6 && g[3] != 0.0f)
                                unitPowerOk = false;
                            if (std::abs (sumSq - 1.0) > 1.0e-5)
                                unitPowerOk = false;
                        }
                    }
                }
            }
        }

        // Continuity across s_eff = 0.2 (u ~= 0.1333) and s_eff = 0.5 (u ~= 0.2857) and up to s_eff = 2.8 (u = 1.0)
        auto prev = SpatialRenderer::objectGains ({ 0.2f, 0.3f, 0.25f, true }, 0.0f, 0.0f, 0.0f, L::sevenOneFour);
        for (int step = 1; step <= 100; ++step)
        {
            const float u = (float) step / 100.0f;
            const auto cur = SpatialRenderer::objectGains ({ 0.2f, 0.3f, 0.25f, true }, u, u, u, L::sevenOneFour);
            float maxDelta = 0.0f;
            for (int c = 0; c < 12; ++c)
                maxDelta = torq::jmax (maxDelta, std::abs (cur[(size_t) c] - prev[(size_t) c]));
            if (maxDelta > 0.15f)
                continuityOk = false;
            prev = cur;
        }

        // Left-right mirror symmetry on 7.1.4 with extent (errata E1/E2/E3 sanity)
        const auto gL = SpatialRenderer::objectGains ({ -0.6f, 0.4f, 0.5f, true }, 0.4f, 0.7f, 0.9f, L::sevenOneFour);
        const auto gR = SpatialRenderer::objectGains ({  0.6f, 0.4f, 0.5f, true }, 0.4f, 0.7f, 0.9f, L::sevenOneFour);
        const int pairs[5][2] = { { 0, 1 }, { 4, 5 }, { 6, 7 }, { 8, 9 }, { 10, 11 } };
        for (auto& pr : pairs)
            if (std::abs (gL[(size_t) pr[0]] - gR[(size_t) pr[1]]) > 1.0e-5f
                || std::abs (gL[(size_t) pr[1]] - gR[(size_t) pr[0]]) > 1.0e-5f)
                symmetryOk = false;
        if (std::abs (gL[2] - gR[2]) > 1.0e-5f)
            symmetryOk = false;

        check (unitPowerOk && continuityOk && symmetryOk,
               "REN-007: BS.2127-1 7.3.11 Cartesian extent panner preserves exact unit power, zero NaN/negative across s_eff=0..2.8 (Errata E1/E2/E3), continuity, and L/R symmetry");
    }

    // =========================================================================
    // 4. Polar VBAP Path & Symmetric Rear Quad (REN-001, REN-009)
    // =========================================================================
    void testPolarVbap()
    {
        using L = Surround::Layout;
        // Polar vs Cartesian distinction: at (-1, 1, 0) (azimuth +45 deg), polar VBAP splits between L (+30) and Lss (+90),
        // while Cartesian isolates strictly to L (ch 0).
        const auto gCart  = SpatialRenderer::objectGains ({ -1.0f, 1.0f, 0.0f, true  }, 0.0f, 0.0f, 0.0f, L::sevenOneFour);
        const auto gPolar = SpatialRenderer::objectGains ({ -1.0f, 1.0f, 0.0f, false }, 0.0f, 0.0f, 0.0f, L::sevenOneFour);
        const bool dispatchOk = std::abs (gCart[0] - 1.0f) < 1.0e-6f && gCart[4] < 1.0e-6f
                             && gPolar[0] > 0.5f && gPolar[4] > 0.2f;

        // Symmetric rear quad on 5.1.4, 7.1.4, and 9.1.6 (no asymmetric Rrs-Ltr diagonal!)
        const auto pRear = SpatialRenderer::SpatialPos::fromPolar (180.0f, 15.0f, 1.0f);
        const auto g714Rear = SpatialRenderer::objectGains (pRear, 0.0f, 0.0f, 0.0f, L::sevenOneFour);
        const auto g916Rear = SpatialRenderer::objectGains (pRear, 0.0f, 0.0f, 0.0f, L::nineOneSix);
        const auto g514Rear = SpatialRenderer::objectGains (pRear, 0.0f, 0.0f, 0.0f, L::fiveOneFour);

        const bool symOk = std::abs (g714Rear[6] - g714Rear[7]) < 1.0e-5f
                        && std::abs (g714Rear[10] - g714Rear[11]) < 1.0e-5f
                        && g714Rear[6] > 0.4f && g714Rear[10] > 0.4f
                        && std::abs (g916Rear[6] - g916Rear[7]) < 1.0e-5f
                        && std::abs (g916Rear[14] - g916Rear[15]) < 1.0e-5f
                        && std::abs (g514Rear[4] - g514Rear[5]) < 1.0e-5f
                        && std::abs (g514Rear[8] - g514Rear[9]) < 1.0e-5f;

        // Negative elevation (lower hemisphere / nadir) resolves cleanly with unit power
        const auto pNadir = SpatialRenderer::SpatialPos::fromPolar (0.0f, -60.0f, 1.0f);
        const auto gNadir = SpatialRenderer::objectGains (pNadir, 0.0f, 0.0f, 0.0f, L::sevenOneFour);
        double nadirEnergy = 0.0;
        for (int c = 0; c < 12; ++c)
            nadirEnergy += (double) gNadir[(size_t) c] * (double) gNadir[(size_t) c];

        check (dispatchOk && symOk && std::abs (nadirEnergy - 1.0) < 1.0e-5 && gNadir[3] == 0.0f,
               "REN-001/009: Polar VBAP dispatches separately from Cartesian, fixes asymmetric rear-face quad split in 5.1.4/7.1.4/9.1.6, and resolves negative-Z nadir with unit power");
    }

    // =========================================================================
    // 5. Block-Size Invariance & ADM Block Timing (REN-010, BASE-002)
    // =========================================================================
    void testBlockSizeInvarianceAndTiming()
    {
        // ADM block timing state machine Cases A/B/C/D
        SpatialRenderer::BlockTiming caseA { 1.0, 2.0, false, false, 0.0, true };
        SpatialRenderer::BlockTiming caseB { 1.0, 2.0, true,  true,  0.005208, false };
        SpatialRenderer::BlockTiming caseC { 1.0, 2.0, true,  false, 0.0, false };
        SpatialRenderer::BlockTiming caseD { 1.0, 2.0, false, false, 0.0, false };

        const bool timingOk = std::abs (SpatialRenderer::blockTargetTime (caseA) - 1.0) < 1.0e-9
                           && std::abs (SpatialRenderer::blockTargetTime (caseB) - 1.005208) < 1.0e-9
                           && std::abs (SpatialRenderer::blockTargetTime (caseC) - 1.0) < 1.0e-9
                           && std::abs (SpatialRenderer::blockTargetTime (caseD) - 3.0) < 1.0e-9
                           && std::abs (SpatialRenderer::interpolateBlockGain (1.0, caseA, 0.0f, 1.0f) - 1.0f) < 1.0e-6f
                           && std::abs (SpatialRenderer::interpolateBlockGain (1.002604, caseB, 0.0f, 1.0f) - 0.5f) < 1.0e-4f
                           && std::abs (SpatialRenderer::interpolateBlockGain (1.01, caseB, 0.0f, 1.0f) - 1.0f) < 1.0e-6f
                           && std::abs (SpatialRenderer::interpolateBlockGain (2.0, caseD, 0.0f, 1.0f) - 0.5f) < 1.0e-6f;

        // Automated spatial sessions MUST be bit-identical at block sizes 97 and 512 across ALL monitor modes
        const SpatialMonitorMode modes[] = {
            SpatialMonitorMode::stereo, SpatialMonitorMode::binaural, SpatialMonitorMode::surround51,
            SpatialMonitorMode::spatial514, SpatialMonitorMode::surround71, SpatialMonitorMode::spatial712,
            SpatialMonitorMode::spatial714, SpatialMonitorMode::spatial916
        };

        bool invariantOk = true;
        for (auto mode : modes)
        {
            SessionState s;
            s.sampleRate = 48000.0;
            SessionEdits::setSpatial (s, true);
            SessionEdits::setSpatialMonitor (s, mode);

            auto& bed = s.addTrack();
            bed.spatialRole = SpatialRole::bed;
            bed.binauralMode = BinauralMode::nearField;
            SessionEdits::addClip (s, 0, {}, makeNoiseSnap (2, 3200, 4101), 0);
            SessionEdits::setEnvelope (s, bed.id, AutomationParameter::surroundX, { { { 0, -0.8f }, { 3000, 0.8f } } });
            SessionEdits::setEnvelope (s, bed.id, AutomationParameter::surroundWidth, { { { 0, 1.0f }, { 3000, 0.0f } } });

            auto& obj = s.addTrack();
            obj.spatialRole = SpatialRole::object;
            obj.spatialObjectStereo = false;
            obj.binauralMode = BinauralMode::mid;
            SessionEdits::addClip (s, 1, {}, makeNoiseSnap (1, 3200, 4102), 50);
            SessionEdits::setEnvelope (s, obj.id, AutomationParameter::surroundX, { { { 0, -1.0f }, { 3000, 1.0f } } });
            SessionEdits::setEnvelope (s, obj.id, AutomationParameter::surroundY, { { { 0, 1.0f }, { 3000, -1.0f } } });
            SessionEdits::setEnvelope (s, obj.id, AutomationParameter::surroundZ, { { { 0, -0.5f }, { 3000, 1.0f } } });
            SessionEdits::setEnvelope (s, obj.id, AutomationParameter::surroundSize, { { { 0, 0.0f }, { 3000, 0.8f } } });

            auto& stObj = s.addTrack();
            stObj.spatialRole = SpatialRole::object;
            stObj.spatialObjectStereo = true;
            stObj.binauralMode = BinauralMode::off;
            SessionEdits::addClip (s, 2, {}, makeNoiseSnap (2, 3200, 4103), 100);
            SessionEdits::setEnvelope (s, stObj.id, AutomationParameter::surroundX, { { { 0, 0.6f }, { 3000, -0.6f } } });

            s.addMaster();

            const auto b512 = renderAtBlockSize (s, 3000, 512);
            const auto b97  = renderAtBlockSize (s, 3000, 97);
            if (! buffersBitIdentical (b512, b97))
                invariantOk = false;
        }

        check (timingOk && invariantOk,
               "REN-010/BASE-002: ADM block timing Cases A/B/C/D and 100% bit-identical automated spatial renders at block sizes 97 and 512 across all 8 monitor modes");
    }

    // =========================================================================
    // 6. Audio Bugs: BASE-003 (BinauralMode::off), REN-011 (wideHeld aliasing, mono bus R, bed width)
    // =========================================================================
    void testAudioBugFixes()
    {
        // A. BASE-003 / REN-001: BinauralMode::off object must NOT be overwritten by bed fold-down
        {
            SpatialRenderer::Engine eng;
            eng.prepare (48000.0, 1024);
            eng.beginBlock (1024);

            // Add silent/quiet BinauralMode::off bed AND loud BinauralMode::off object panned right
            torq::AudioBuffer<float> bed10 (10, 1024);
            bed10.clear();
            eng.addBed712 (bed10.getArrayOfReadPointers(), 1024, BinauralMode::off);

            auto objSig = makeSine (1, 1024, 880.0, 48000.0, 0.5f);
            SurroundPan rightPan { 1.0f, 1.0f, 0.0f, SurroundPan::lfeOff, 0.0f, 0.0f };
            eng.addObject (objSig.getReadPointer (0), nullptr, false, rightPan, rightPan,
                           SpatialMonitorMode::binaural, BinauralMode::off, 1024, 42);

            torq::AudioBuffer<float> out (2, 1024);
            out.clear();
            eng.finishBlock (out, SpatialMonitorMode::binaural, 1024, nullptr);

            const float outL = rmsOf (out.getReadPointer (0), 1024);
            const float outR = rmsOf (out.getReadPointer (1), 1024);
            check (outR > 0.30f && outL < 1.0e-5f,
                   "BASE-003/REN-001: BinauralMode::off dynamic object survives bed fold-down into dryBypassStereo (R rms "
                   + torq::String (outR, 3) + ", L rms " + torq::String (outL, 5) + ")");
        }

        // B. REN-011: Latency-compensated 5.1 & 7.1 wide tracks into spatial bed must NOT alias buffers.wideHeld
        {
            SessionState s;
            s.sampleRate = 48000.0;
            SessionEdits::setSpatial (s, true);
            SessionEdits::setSpatialMonitor (s, SpatialMonitorMode::spatial712);

            // Track 0: 7.1 wide track with unique DC/constant value per WAV channel:
            // WAV 7.1 order: 0=L(0.1), 1=R(0.2), 2=C(0.3), 3=LFE(0.4), 4=Lrs(0.5), 5=Rrs(0.6), 6=Lss(0.7), 7=Rss(0.8)
            auto& wideTr = s.addTrack();
            const auto wideTrId = wideTr.id;
            wideTr.sevenOne = true;
            wideTr.gainDb = -6.0206f; // ~0.5 linear gain
            torq::AudioBuffer<float> w71 (8, 2048);
            for (int ch = 0; ch < 8; ++ch)
                for (int i = 0; i < 2048; ++i)
                    w71.setSample (ch, i, 0.1f * (float) (ch + 1));
            SessionEdits::addClip (s, 0, {}, AudioEdits::fromBuffer (std::move (w71)), 0);

            // Track 1: dummy stereo track feeding a bus with 64-sample latency so wideTr gets held > 0!
            auto& bus = s.addBus();
            const auto busId = bus.id;
            auto& dummy = s.addTrack();
            SessionEdits::setSend (s, wideTrId, { busId, -60.0f, false }); // makes wideTr aheadOf >= 64 -> held == 64!
            torq::ignoreUnused (dummy);
            s.addMaster();

            TrackEffects inserts;
            inserts.prepare (48000.0);
            inserts.add (busId, std::make_unique<TestPlugins::DelayPlugin> (64, 1.0f));

            const auto out = renderAtBlockSize (s, 1024, 256, &inserts);
            // After latency settles (frame 512), 7.1.2 order is:
            // 0=L(0.05), 1=R(0.10), 2=C(0.15), 3=LFE(0.20), 4=Lss(0.35), 5=Rss(0.40), 6=Lrs(0.25), 7=Rrs(0.30), 8=Ltm(0), 9=Rtm(0)
            const float expected[10] = { 0.05f, 0.10f, 0.15f, 0.20f, 0.35f, 0.40f, 0.25f, 0.30f, 0.0f, 0.0f };
            bool routingOk = true;
            for (int ch = 0; ch < 10; ++ch)
                if (std::abs (out.getSample (ch, 512) - expected[ch]) > 1.0e-3f)
                    routingOk = false;

            check (routingOk,
                   "REN-011: Latency-compensated 7.1 wide track into 7.1.2 spatial bed uses non-aliasing buffer with exact channel mapping and fader gain");
        }

        // C. Mono-object bus sums (L+R)*0.5 instead of dropping R, and bed track width=0 avoids +6 dB boost
        {
            SessionState s;
            s.sampleRate = 48000.0;
            SessionEdits::setSpatial (s, true);
            SessionEdits::setSpatialMonitor (s, SpatialMonitorMode::spatial712);

            s.addTrack();
            const auto busId = s.addBus().id;
            s.tracks[0].outputBusId = busId;
            auto& bus = s.tracks[1];
            bus.spatialRole = SpatialRole::object;
            bus.spatialObjectStereo = false;
            bus.surroundPan = { 0.0f, 1.0f, 0.0f, SurroundPan::lfeOff, 0.0f, 0.0f }; // Center

            torq::AudioBuffer<float> rightOnly (2, 1024);
            rightOnly.clear();
            for (int i = 0; i < 1024; ++i)
                rightOnly.setSample (1, i, 0.5f);
            SessionEdits::addClip (s, 0, {}, AudioEdits::fromBuffer (std::move (rightOnly)), 0);
            s.addMaster();

            const auto out = renderAtBlockSize (s, 512, 256);
            const bool busMonoOk = std::abs (out.getSample (2, 256) - 0.25f) < 1.0e-4f; // Center = 0.5 * (0 + 0.5)

            // Bed width=0 on correlated mono signal in stereo: scale = cos(pi/4) = 0.7071 so L+R sum to 1.4142*x
            // (exact 2*rms^2 = 0.00 dB power relative to two discrete full-scale channels, NOT +3/+6 dB jump).
            SpatialRenderer::Engine eng;
            eng.prepare (48000.0, 512);
            auto tone = makeSine (2, 512, 440.0, 48000.0, 0.5f);

            torq::AudioBuffer<float> bedW0 (10, 512);
            bedW0.clear();
            SurroundPan pW0 { 0.0f, 1.0f, 0.0f, SurroundPan::lfeOff, 0.0f, 0.0f };

            eng.beginBlock (512);
            eng.addTrackToBed (tone.getReadPointer (0), tone.getReadPointer (1), true, pW0, pW0, 512);
            eng.finishBlock (bedW0, SpatialMonitorMode::spatial712, 512);

            const float inRms = rmsOf (tone.getReadPointer (0), 512);
            const float cRms  = rmsOf (bedW0.getReadPointer (2), 512);
            const double expectedCRms = (double) inRms * std::sqrt (2.0); // 0.7071*(inL + inR) = sqrt(2)*in
            const double diffDb = 20.0 * std::log10 (((double) cRms + 1.0e-12) / (expectedCRms + 1.0e-12));
            check (busMonoOk && std::abs (diffDb) < 0.05,
                   "SessionMixer routing: mono-object bus sums (L+R)*0.5 without dropping R, and bed track width=0 applies cos((1-w)*pi/4) power scaling (diff "
                   + torq::String (diffDb, 3) + " dB)");
        }
    }

    // =========================================================================
    // 7. BS.1770-5 Loudness & Live 5.1 Spatial Telemetry (LOUD-001..006, SESS-006)
    // =========================================================================
    void testLoudnessAndTelemetry()
    {
        // LOUD-001: Multi-rate K-weighting accuracy (997 Hz 0 dBFS mono/single-ch sine == -3.01 LKFS at 44.1/48/96 kHz)
        bool multiRateOk = true;
        for (double sr : { 44100.0, 48000.0, 96000.0 })
        {
            auto b = makeSine (2, (int) (sr * 2.0), 997.0, sr, 1.0f);
            b.clear (1, 0, b.getNumSamples());
            const auto r = Loudness::measure (b, sr);
            if (std::abs (r.integrated - (-3.01)) > 0.02)
                multiRateOk = false;
        }

        // LOUD-002: Relative gate clamped at -70.0 LKFS (BS.1770-5 Eq. 7)
        {
            // 2 s at -62 dBFS (-65.01 LKFS) + 4 s at -71 dBFS (-74.01 LKFS, below -70 absolute gate).
            // With BS.1770-5 Eq. 7 floor jmax(-70.0, absolute - 10.0), the 37 blocks at -74.01 LKFS
            // stay excluded (result ~-65.30 LKFS including 2 transition-straddling blocks); without
            // the -70.0 floor they would be re-admitted and pull integrated down to ~-69.5 LKFS.
            const double sr = 48000.0;
            torq::AudioBuffer<float> b (2, (int) (6.0 * sr));
            b.clear();
            const float gHigh = (float) std::pow (10.0, -62.0 / 20.0);
            const float gLow  = (float) std::pow (10.0, -71.0 / 20.0);
            for (int i = 0; i < (int) (2.0 * sr); ++i)
                b.setSample (0, i, gHigh * (float) std::sin (torq::MathConstants<double>::twoPi * 997.0 * i / sr));
            for (int i = (int) (2.0 * sr); i < (int) (6.0 * sr); ++i)
                b.setSample (0, i, gLow * (float) std::sin (torq::MathConstants<double>::twoPi * 997.0 * i / sr));

            const auto r = Loudness::measure (b, sr);
            check (r.integrated > -65.6 && r.integrated < -64.9,
                   "LOUD-002: BS.1770-5 Eq. 7 relative gate floor at -70.0 LKFS prevents re-admitting sub-absolute-gate blocks (got "
                   + torq::String (r.integrated, 2) + " LKFS, expected ~-65.30 vs ~-69.5 if buggy)");
        }

        // LOUD-003: BS.1770-5 Annex 3 weights for 9.1.6 (Lw/Rw = 1.41, Lss/Rss = 1.41, rears & heights = 1.00, LFE = 0.0) and 5.1.4
        {
            const bool weightsOk = Loudness::channelWeight (Surround::Layout::nineOneSix, 0) == 1.0
                                && Loudness::channelWeight (Surround::Layout::nineOneSix, 3) == 0.0
                                && Loudness::channelWeight (Surround::Layout::nineOneSix, 4) == 1.41
                                && Loudness::channelWeight (Surround::Layout::nineOneSix, 5) == 1.41
                                && Loudness::channelWeight (Surround::Layout::nineOneSix, 6) == 1.0
                                && Loudness::channelWeight (Surround::Layout::nineOneSix, 7) == 1.0
                                && Loudness::channelWeight (Surround::Layout::nineOneSix, 8) == 1.41   // Lw (M+060)
                                && Loudness::channelWeight (Surround::Layout::nineOneSix, 9) == 1.41   // Rw (M-060)
                                && Loudness::channelWeight (Surround::Layout::nineOneSix, 10) == 1.0   // Ltf
                                && Loudness::channelWeight (Surround::Layout::nineOneSix, 12) == 1.0   // Ltm
                                && Loudness::channelWeight (Surround::Layout::nineOneSix, 15) == 1.0   // Rtr
                                && Loudness::channelWeight (Surround::Layout::fiveOneFour, 3) == 0.0
                                && Loudness::channelWeight (Surround::Layout::fiveOneFour, 4) == 1.41  // Ls
                                && Loudness::channelWeight (Surround::Layout::fiveOneFour, 6) == 1.0   // Ltf
                                && Loudness::channelWeight (Surround::Layout::fiveOneFour, 8) == 1.0;  // Ltr

            // Measure Lw-only 16-ch buffer: must read +1.49 dB (10*log10(1.41)) above L-only!
            auto bL = makeSine (16, 48000, 997.0, 48000.0, 0.1f);
            auto bLw = makeSine (16, 48000, 997.0, 48000.0, 0.1f);
            for (int c = 0; c < 16; ++c)
            {
                if (c != 0) bL.clear (c, 0, 48000);
                if (c != 8) bLw.clear (c, 0, 48000);
            }
            const auto rL  = Loudness::measure (bL, 48000.0);
            const auto rLw = Loudness::measure (bLw, 48000.0);
            const double diff = rLw.integrated - rL.integrated;
            check (weightsOk && std::abs (diff - 10.0 * std::log10 (1.41)) < 0.05,
                   "LOUD-003: BS.1770-5 9.1.6 Lw/Rw weighted 1.41 (+1.49 dB, measured " + torq::String (diff, 2) + " dB), heights & rears 1.00, LFE 0.0");
        }

        // LOUD-004: True peak oversampling >= 192 kHz at 44.1 / 48 / 96 kHz
        {
            const bool factorOk = Loudness::truePeakOversampleFactor (44100.0) * 44100.0 >= 192000.0
                               && Loudness::truePeakOversampleFactor (48000.0) * 48000.0 >= 192000.0
                               && Loudness::truePeakOversampleFactor (96000.0) * 96000.0 >= 192000.0;
            // Quarter-rate 45-deg shifted sine at 44.1 kHz peaks 3 dB above sample peak
            auto b44 = makeSine (2, 44100, 11025.0, 44100.0, 0.5f, torq::MathConstants<double>::pi * 0.25);
            const auto r44 = Loudness::measure (b44, 44100.0);
            check (multiRateOk && factorOk && r44.truePeak > r44.samplePeak + 2.5,
                   "LOUD-001/004: Multi-rate K-weighting (44.1/48/96 kHz == -3.01 LKFS) and >= 192 kHz oversampled true peak (44.1k delta +"
                   + torq::String (r44.truePeak - r44.samplePeak, 2) + " dB)");
        }

        // LOUD-005/006 + SESS-006: Live 5.1 BS.1770-5 spatial telemetry (K-weighted, 400 ms, LFE excluded, dBTP, post-master-fader/mute)
        {
            SessionState s;
            s.sampleRate = 48000.0;
            SessionEdits::setSpatial (s, true);
            SessionEdits::setSpatialMonitor (s, SpatialMonitorMode::binaural); // Even in Binaural mode, meters 5.1 BS.1770-5 re-render!

            auto& obj = s.addTrack();
            obj.spatialRole = SpatialRole::object;
            obj.spatialObjectStereo = false;
            obj.surroundPan = { -1.0f, 1.0f, 0.0f, SurroundPan::lfeOff, 0.0f, 0.0f }; // Isolates to L in 5.1 re-render
            const int totalFrames = 24000; // 500 ms (> 400 ms BS.1770 window)
            // 2-ch stereo clip at 0 dBFS avoids legacy mono-track -3 dB pan law, feeding 0 dBFS 997 Hz into L of 5.1 re-render
            SessionEdits::addClip (s, 0, {}, AudioEdits::fromBuffer (makeSine (2, totalFrames, 997.0, 48000.0, 1.0f)), 0);
            auto& master = s.addMaster();
            master.gainDb = 0.0f;

            SpatialRenderer::Telemetry tel;
            SessionMixer::Buffers buffers;
            buffers.reserve (512);
            buffers.spatialTelemetry = &tel;
            torq::AudioBuffer<float> out (2, totalFrames);
            for (int p = 0; p < totalFrames; p += 512)
                SessionMixer::render (s, p, out, p, torq::jmin (512, totalFrames - p), buffers);
            const auto snap0 = tel.read();

            // Pull master fader down by -6 dB: telemetry must follow post-fader!
            master.gainDb = -6.0f;
            buffers.spatialEngine.reset();
            for (int p = 0; p < totalFrames; p += 512)
                SessionMixer::render (s, p, out, p, torq::jmin (512, totalFrames - p), buffers);
            const auto snapMinus6 = tel.read();

            // Mute master: telemetry must drop to silence!
            master.mute = true;
            buffers.spatialEngine.reset();
            for (int p = 0; p < totalFrames; p += 512)
                SessionMixer::render (s, p, out, p, torq::jmin (512, totalFrames - p), buffers);
            const auto snapMuted = tel.read();

            check (std::abs (snap0.momentaryLufs - (-3.01f)) < 0.2f
                   && std::abs ((snap0.momentaryLufs - snapMinus6.momentaryLufs) - 6.0f) < 0.15f
                   && snapMuted.momentaryLufs <= -99.0f && snapMuted.truePeakDb <= -99.0f,
                   "LOUD-005/006/SESS-006: Live spatial telemetry measures 5.1 BS.1770-5 K-weighted 400 ms loudness ("
                   + torq::String (snap0.momentaryLufs, 2) + " LKFS), tracks post-fader -6 dB ("
                   + torq::String (snapMinus6.momentaryLufs, 2) + " LKFS), and silences on master mute");
        }
    }

    // =========================================================================
    // 8. Session Schema, UI Ranges, 16-ch Meter & 16-ch Engine/TrackEffects (SESS-002..007)
    // =========================================================================
    void testSessionUiAnd16Ch (AudioEngine& engine)
    {
        // SESS-002: MixScene save/load preserves surroundZ (including negative Z) and surroundSize
        {
            SessionState s = SessionState::newEmpty (48000.0);
            SessionEdits::setSpatial (s, true);
            auto& tr = s.addTrack();
            tr.surroundPan = { -0.4f, 0.3f, 0.8f, SurroundPan::lfeOff, -0.75f, 0.42f };
            SessionEdits::storeScene (s, "Sub-Ear Scene");

            const auto tmp = torq::File::getSpecialLocation (torq::File::tempDirectory).getNonexistentChildFile ("scene_z_", ".tqsession");
            const auto saveErr = SessionFile::save (s, tmp);
            const auto loaded = SessionFile::load (tmp, engine.formatManager);
            tmp.deleteFile();

            const bool sceneOk = saveErr.isEmpty() && loaded.error.isEmpty()
                              && loaded.state.scenes.size() == 1
                              && loaded.state.scenes[0].strips.size() == 1
                              && std::abs (loaded.state.scenes[0].strips[0].surroundPan.z - (-0.75f)) < 1.0e-4f
                              && std::abs (loaded.state.scenes[0].strips[0].surroundPan.size - 0.42f) < 1.0e-4f;
            check (sceneOk, "SESS-002: MixScene XML save/load round-trip preserves negative surroundZ (-0.75) and surroundSize (0.42)");
        }

        // SESS-003: SurroundPad wheel allows negative Z in [-1, 1]
        {
            SurroundPad pad;
            pad.setSpatialMode (true);
            pad.setPan ({ 0.0f, 1.0f, 1.0f, SurroundPan::lfeOff, 0.0f, 0.0f });
            torq::MouseWheelDetails wheel {};
            wheel.deltaY = -2.0f;
            pad.mouseWheelMove (torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), {}, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &pad, &pad, {}, {}, {}, 0, false), wheel);
            check (pad.getPan().z < -0.4f && pad.getPan().z >= -1.0f,
                   "SESS-003: SurroundPad mouse wheel supports negative Z in [-1.0, 1.0] (got Z = " + torq::String (pad.getPan().z, 2) + ")");
        }

        // SESS-006: Levels + MixerView support 16-ch master meters (9.1.6)
        {
            SessionState s = SessionState::newEmpty (48000.0);
            SessionEdits::setSpatial (s, true);
            SessionEdits::setSpatialMonitor (s, SpatialMonitorMode::spatial916);
            s.addTrack();
            s.addMaster();
            engine.session.reset (s, {});

            MixerView view (engine);
            view.setSize (1000, 400);
            // Wait for the async Session change notification to rebuild the 16-ch master meter before raising levels.
            TestUtils::runUntil ([&] { return view.getMasterMeterChannels() == 16; }, 2000);
            engine.getPlayer().getLevels().raiseMaster (15, 0.75f);
            TestUtils::runUntil ([&] { return view.getShownLevel (0, 15) > 0.5f; }, 2000);
            const bool meter16Ok = view.getMasterMeterChannels() == 16 && view.getShownLevel (0, 15) > 0.5f;
            engine.session.reset ({}, {});
            check (meter16Ok, "SESS-006: SessionMixer::Levels and MixerView master meter display all 16 channels of 9.1.6");
        }

        // SESS-007: File-mode 16-ch fold-down + 16-ch TrackEffects on master track
        {
            // DocumentSource folds down 16-ch (9.1.6) file including height channel 14 (Ltr) -> Left at -3 dB
            torq::AudioBuffer<float> b16 (16, 256);
            b16.clear();
            for (int i = 0; i < 256; ++i)
                b16.setSample (14, i, 1.0f);
            AudioDocument doc;
            doc.reset (AudioEdits::fromBuffer (std::move (b16)), 48000.0, {}, 32);
            DocumentSource src (doc);
            src.prepareToPlay (256, 48000.0);
            torq::AudioBuffer<float> out (2, 256);
            out.clear();
            src.setNextReadPosition (0);
            src.getNextAudioBlock ({ &out, 0, 256 });
            const bool fold16Ok = std::abs (out.getSample (0, 10) - Surround::foldGain) < 1.0e-5f
                               && std::abs (out.getSample (1, 10)) < 1.0e-6f;

            // TrackEffects processes ALL 16 channels of a 9.1.6 master track (7 copies + 1 primary = 8 stereo pairs)
            SessionState s = SessionState::newEmpty (48000.0);
            SessionEdits::setSpatial (s, true);
            SessionEdits::setSpatialMonitor (s, SpatialMonitorMode::spatial916);
            auto& master = s.addMaster();

            TrackEffects fx;
            fx.prepare (48000.0);
            fx.makeCopy = [] (const torq::PluginDescription&) -> std::unique_ptr<torq::AudioPluginInstance>
            {
                return std::make_unique<TestPlugins::DelayPlugin> (0, 0.5f);
            };
            fx.setWideChannels (SessionMixer::wideChannels (s));
            fx.add (master.id, std::make_unique<TestPlugins::DelayPlugin> (0, 0.5f));

            torq::AudioBuffer<float> buf16 (16, 128);
            for (int c = 0; c < 16; ++c)
                for (int i = 0; i < 128; ++i)
                    buf16.setSample (c, i, 1.0f);

            fx.process (master, 0, buf16, 128, {});
            bool masterFxOk = fx.getNumCopies (master.id, 0) == 7;
            for (int c = 0; c < 16; ++c)
                if (std::abs (buf16.getSample (c, 64) - 0.5f) > 1.0e-5f)
                    masterFxOk = false;

            check (fold16Ok && masterFxOk,
                   "SESS-007: DocumentSource folds down 16-ch files and TrackEffects processes all 16 channels (8 stereo pairs) on multichannel masters");
        }
    }
}

void runSpatialRenderComplianceTests (AudioEngine& engine)
{
    std::cout << "Spatial Renderer & Loudness Compliance:" << std::endl;
    testLayouts();
    testCartesianPointSource();
    testCartesianExtent();
    testPolarVbap();
    testBlockSizeInvarianceAndTiming();
    testAudioBugFixes();
    testLoudnessAndTelemetry();
    testSessionUiAnd16Ch (engine);
}
