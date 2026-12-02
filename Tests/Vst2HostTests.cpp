#include "Vst2HostTests.h"
#include "TestUtils.h"
#include "../Source/AudioEngine.h"
#include "../TorqCore/include/tq/AudioGraph.h"
#include "../TorqCore/src/plugins/Vst2Abi.h"

#include <cmath>
#include <cstring>
#include <filesystem>

using TestUtils::check;

namespace
{
    using namespace tq::vst2abi;

    torq::File testVst2BundleFile()
    {
        const torq::File dir (TORQWAVE_TEST_BUNDLES);
       #if TORQ_MAC
        return dir.getChildFile ("TorqwaveTestVst2Gain.vst");
       #elif TORQ_WINDOWS
        return dir.getChildFile ("TorqwaveTestVst2Gain.dll");
       #else
        return dir.getChildFile ("TorqwaveTestVst2Gain.so");
       #endif
    }

    // In-process mock VST2 plugin that exercises plugin-initiated automate/gesture/latency callbacks + shell IDs
    struct MockPluginState
    {
        Effect fx {};
        HostCallback host = nullptr;
        int32_t shellId = 0;
        float param0 = 0.25f;
    };

    void mockSetParam (Effect* fx, int32_t idx, float v)
    {
        auto* s = static_cast<MockPluginState*> (fx->object);
        if (s != nullptr && idx == 0)
            s->param0 = v;
    }

    float mockGetParam (Effect* fx, int32_t idx)
    {
        auto* s = static_cast<MockPluginState*> (fx->object);
        return (s != nullptr && idx == 0) ? s->param0 : 0.0f;
    }

    void mockProcess (Effect* fx, float** in, float** out, int32_t n)
    {
        auto* s = static_cast<MockPluginState*> (fx->object);
        if (s == nullptr) return;

        // Exercise host gesture + automate + latency change notification on first block
        if (s->host != nullptr && s->param0 > 0.7f)
        {
            s->host (fx, kHostBeginEdit, 0, 0, nullptr, 0.0f);
            s->host (fx, kHostAutomate, 0, 0, nullptr, 0.42f);
            s->host (fx, kHostEndEdit, 0, 0, nullptr, 0.0f);
            fx->initialDelay = 128;
            s->host (fx, kHostIOChanged, 0, 0, nullptr, 0.0f);
            s->param0 = 0.42f;
        }

        for (int c = 0; c < 2; ++c)
            for (int32_t i = 0; i < n; ++i)
                out[c][i] = (in != nullptr && in[c] != nullptr ? in[c][i] : 0.0f) * s->param0;
    }

    IntPtr mockDispatcher (Effect* fx, int32_t op, int32_t idx, IntPtr val, void* ptr, float)
    {
        auto* s = static_cast<MockPluginState*> (fx->object);
        if (s == nullptr) return 0;
        switch (op)
        {
            case kEffClose: delete s; return 0;
            case kEffGetEffectName:
                if (ptr != nullptr)
                    std::strncpy (static_cast<char*> (ptr), s->shellId == 0x53483032 ? "Mock Shell B" : "Mock Shell A", 63);
                return 1;
            case kEffGetParamName:
                if (ptr != nullptr && idx == 0) std::strncpy (static_cast<char*> (ptr), "Level", 31);
                return 1;
            default:
                (void) val;
                return 0;
        }
    }

    Effect* mockVst2Entry (HostCallback cb)
    {
        auto* s = new MockPluginState();
        s->host = cb;
        s->shellId = cb != nullptr ? static_cast<int32_t> (cb (nullptr, kHostCurrentId, 0, 0, nullptr, 0.0f)) : 0;
        s->fx.magic = kEffectMagic;
        s->fx.dispatcher = &mockDispatcher;
        s->fx.setParameter = &mockSetParam;
        s->fx.getParameter = &mockGetParam;
        s->fx.processReplacing = &mockProcess;
        s->fx.numParams = 1;
        s->fx.numInputs = 4; // 2 main + 2 sidechain
        s->fx.numOutputs = 2;
        s->fx.flags = kFlagCanReplacing;
        s->fx.initialDelay = 32;
        s->fx.object = s;
        s->fx.uniqueID = s->shellId != 0 ? s->shellId : 0x4D4F434B;
        return &s->fx;
    }

    struct StubPlayHead final : public torq::AudioPlayHead
    {
        PositionInfo info;
        torq::Optional<PositionInfo> getPosition() const override { return info; }
    };
}

void runVst2HostTests (AudioEngine& engine)
{
    // 1. Format registration in AudioPluginFormatManager
    {
        bool foundVst2 = false;
        for (int i = 0; i < engine.pluginFormatManager.getNumFormats(); ++i)
            if (engine.pluginFormatManager.getFormat (i)->getName() == "VST2")
                foundVst2 = true;

        check (foundVst2, "vst2 host: VST2 format registered in AudioPluginFormatManager");
    }

    // 2. Dynamic scan + instantiate + audio + MIDI in/out + playhead + latency + chunk/.fxp state round-trip
    {
        const auto bundle = testVst2BundleFile();
        check (bundle.exists(), "vst2 host: compiled TorqwaveTestVst2Gain fixture exists at " + bundle.getFullPathName());

        if (bundle.exists())
        {
            std::string err;
            const auto scanned = tq::scanVst2Plugin (bundle.nativePath(), &err);
            check (scanned.size() == 1
                   && scanned[0].name == "Torqwave Test VST2 Gain"
                   && scanned[0].vendor == "Torqwave Test Suite"
                   && scanned[0].numInputs == 2 && scanned[0].numOutputs == 2
                   && scanned[0].numParams == 2 && scanned[0].usesChunks && scanned[0].hasEditor,
                   "vst2 host: scanVst2Plugin reads metadata, IO, params, chunk & editor flags");

            // Find through torq::AudioPluginFormatManager
            torq::AudioPluginFormat* vst2Fmt = nullptr;
            for (int i = 0; i < engine.pluginFormatManager.getNumFormats(); ++i)
                if (engine.pluginFormatManager.getFormat (i)->getName() == "VST2")
                    vst2Fmt = engine.pluginFormatManager.getFormat (i);

            torq::OwnedArray<torq::PluginDescription> descs;
            if (vst2Fmt != nullptr)
                vst2Fmt->findAllTypesForFile (descs, bundle.getFullPathName());

            check (descs.size() == 1 && descs[0]->pluginFormatName == "VST2",
                   "vst2 host: Vst2PluginFormat::findAllTypesForFile discovers test plugin");

            if (descs.size() == 1)
            {
                torq::String createErr;
                auto inst = engine.pluginFormatManager.createPluginInstance (*descs[0], 48000.0, 256, createErr);
                check (inst != nullptr && createErr.isEmpty(),
                       "vst2 host: createPluginInstance creates HostedTqPluginInstance (" + createErr + ")");

                if (inst != nullptr)
                {
                    inst->prepareToPlay (48000.0, 256);
                    check (inst->getLatencySamples() == 64, "vst2 host: reports initialDelay latency (64 samples)");
                    check (inst->acceptsMidi() && inst->producesMidi(), "vst2 host: detects MIDI input and output capabilities");
                    check (inst->getParameters().size() == 2, "vst2 host: exposes 2 parameters");

                    // Set Gain = 0.25, Mix = 1.0 -> effective gain = 0.25
                    inst->getParameters()[0]->setValue (0.25f);
                    inst->getParameters()[1]->setValue (1.0f);

                    StubPlayHead ph;
                    ph.info.setBpm (132.0);
                    ph.info.setPpqPosition (8.5);
                    ph.info.setPpqPositionOfLastBarStart (8.0);
                    ph.info.setIsPlaying (true);
                    ph.info.setIsLooping (true);
                    ph.info.setLoopPoints (torq::AudioPlayHead::LoopPoints { 4.0, 12.0 });
                    ph.info.setTimeSignature (torq::AudioPlayHead::TimeSignature { 4, 4 });
                    ph.info.setTimeInSamples (96000);
                    inst->setPlayHead (&ph);

                    torq::AudioBuffer<float> audio (2, 256);
                    for (int c = 0; c < 2; ++c)
                        for (int i = 0; i < 256; ++i)
                            audio.setSample (c, i, 0.8f);

                    torq::MidiBuffer midi;
                    midi.addEvent (torq::MidiMessage::noteOn (1, 60, (torq::uint8) 100), 17);

                    inst->processBlock (audio, midi);

                    const bool gainExact = std::abs (audio.getSample (0, 10) - 0.2f) < 1.0e-5f
                                        && std::abs (audio.getSample (1, 10) - 0.2f) < 1.0e-5f;
                    check (gainExact, "vst2 host: processReplacing applies Gain parameter cleanly");

                    // Verify MIDI round-trip (note 60 -> echoed as note 72 at sample offset 17)
                    bool midiEchoed = false;
                    for (const auto meta : midi)
                    {
                        const auto m = meta.getMessage();
                        if (m.isNoteOn() && m.getNoteNumber() == 72 && meta.samplePosition == 17)
                            midiEchoed = true;
                    }
                    check (midiEchoed, "vst2 host: sample-accurate MIDI in -> audioMasterProcessEvents MIDI out round-trip");

                    // Verify chunk state save & restore + playhead observation inside chunk
                    torq::MemoryBlock saved;
                    inst->getStateInformation (saved);
                    check (saved.getSize() >= 24 + 32, "vst2 host: getStateInformation returns TQ2C chunk envelope");

                    // Inspect tempo & ppq recorded inside the plugin's chunk payload (offset 24 + 12)
                    double obsTempo = 0.0, obsPpq = 0.0;
                    int32_t obsPlay = 0;
                    if (saved.getSize() >= 24 + 32)
                    {
                        const auto* raw = static_cast<const uint8_t*> (saved.getData()) + 24;
                        std::memcpy (&obsTempo, raw + 12, 8);
                        std::memcpy (&obsPpq, raw + 20, 8);
                        std::memcpy (&obsPlay, raw + 28, 4);
                    }
                    check (std::abs (obsTempo - 132.0) < 1.0e-4 && std::abs (obsPpq - 8.5) < 1.0e-4 && obsPlay == 1,
                           "vst2 host: audioMasterGetTime delivers BPM, PPQ, and playing state");

                    // Mutate Gain to 0.9, then restore saved state -> Gain returns to 0.25
                    inst->getParameters()[0]->setValue (0.9f);
                    inst->setStateInformation (saved.getData(), (int) saved.getSize());
                    check (std::abs (inst->getParameters()[0]->getValue() - 0.25f) < 1.0e-5f,
                           "vst2 host: setStateInformation restores TQ2C chunk state");

                    // Raw chunk restore (Fruity Wrapper compatibility): pass raw 32-byte TV2G payload with gain = 0.65
                    uint8_t rawChunk[32] {};
                    std::memcpy (rawChunk, "TV2G", 4);
                    const float newG = 0.65f, newM = 1.0f;
                    std::memcpy (rawChunk + 4, &newG, 4);
                    std::memcpy (rawChunk + 8, &newM, 4);
                    inst->setStateInformation (rawChunk, 32);
                    check (std::abs (inst->getParameters()[0]->getValue() - 0.65f) < 1.0e-5f,
                           "vst2 host: setStateInformation accepts raw VST2 chunk bytes directly");

                    // Standard .fxp ('CcnK' / 'FPCh') preset chunk restore with gain = 0.35
                    std::vector<uint8_t> fxp (60 + 32, 0);
                    std::memcpy (fxp.data() + 0, "CcnK", 4);
                    std::memcpy (fxp.data() + 8, "FPCh", 4);
                    fxp[59] = 32; // big-endian chunk size = 32
                    const float fxpG = 0.35f;
                    std::memcpy (fxp.data() + 60, "TV2G", 4);
                    std::memcpy (fxp.data() + 64, &fxpG, 4);
                    std::memcpy (fxp.data() + 68, &newM, 4);
                    inst->setStateInformation (fxp.data(), (int) fxp.size());
                    check (std::abs (inst->getParameters()[0]->getValue() - 0.35f) < 1.0e-5f,
                           "vst2 host: setStateInformation parses standard .fxp FPCh chunks");
                }
            }
        }
    }

    // 3. In-process mock VST2: shell plugin ID, 4-in sidechain bus exposure, automate/gesture/latency callbacks, TQ2P param state
    {
        std::string err;
        auto proc = tq::instantiateVst2FromEntry (reinterpret_cast<void*> (&mockVst2Entry), 0x53483032, 48000.0, 128, &err);
        check (proc != nullptr && proc->getName() == "Mock Shell B",
               "vst2 host: shell plugin receives audioMasterCurrentId during creation");
        if (proc != nullptr)
        {
            check (proc->getNumInputChannels() == 2 && proc->getSidechainInputChannels() == 2 && proc->getNumOutputChannels() == 2,
                   "vst2 host: exposes 4-in/2-out VST2 as stereo main + stereo sidechain bus");

            bool sawBegin = false, sawEnd = false, sawAuto = false, sawLat = false;
            float autoVal = 0.0f;
            int newLat = 0;
            proc->onParameterGestureChanged = [&] (int idx, bool starting)
            {
                if (idx == 0 && starting) sawBegin = true;
                if (idx == 0 && ! starting) sawEnd = true;
            };
            proc->onParameterValueChanged = [&] (int idx, float v)
            {
                if (idx == 0) { sawAuto = true; autoVal = v; }
            };
            proc->onLatencyChanged = [&] (int l) { sawLat = true; newLat = l; };

            // Trigger plugin-initiated automate + gesture + latency change inside processBlock
            proc->parameters()[0]->setNormalized (0.85f);
            tq::AudioBuffer<float> buf (2, 128);
            buf.clear();
            tq::MidiBuffer mb;
            proc->processBlock (buf, mb);

            check (sawBegin && sawEnd && sawAuto && std::abs (autoVal - 0.42f) < 1.0e-5f && sawLat && newLat == 128 && proc->getLatencySamples() == 128,
                   "vst2 host: forwards audioMasterAutomate, Begin/EndEdit gestures, and audioMasterIOChanged latency");

            // TQ2P parameter state round-trip
            const auto st = proc->getState();
            proc->parameters()[0]->setNormalized (0.1f);
            const bool restored = proc->setState (st);
            check (restored && std::abs (proc->parameters()[0]->getNormalized() - 0.42f) < 1.0e-5f,
                   "vst2 host: TQ2P parameter-array state save and restore round-trips");
        }
    }
}
