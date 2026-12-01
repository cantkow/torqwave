#pragma once

#include <torq/TorqHeader.h>

namespace TestPlugins
{
/** Delays its input by a known latency, which it reports, and scales it. */
class DelayPlugin final : public torq::AudioPluginInstance
{
public:
    DelayPlugin (int latencyFrames, float g)
        : AudioPluginInstance (BusesProperties().withInput ("In", torq::AudioChannelSet::stereo(), true)
                                                .withOutput ("Out", torq::AudioChannelSet::stereo(), true)),
          latency (latencyFrames), gain (g)
    {
        setLatencySamples (latency);
    }

    void fillInPluginDescription (torq::PluginDescription& d) const override
    {
        d.name = "Test Delay";
        d.pluginFormatName = "Test";
        d.fileOrIdentifier = "test-delay";
        d.numInputChannels = d.numOutputChannels = 2;
    }

    const torq::String getName() const override  { return "Test Delay"; }

    void prepareToPlay (double, int) override
    {
        line.setSize (2, torq::jmax (1, latency));
        line.clear();
        write = 0;
        ++prepared;
    }

    void releaseResources() override             {}
    void reset() override                        { line.clear(); write = 0; }

    void processBlock (torq::AudioBuffer<float>& b, torq::MidiBuffer&) override
    {
        maxSeen = torq::jmax (maxSeen, b.getNumSamples());

        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto in = b.getSample (ch, i);

                if (latency == 0)
                {
                    b.setSample (ch, i, in * gain);
                    continue;
                }

                b.setSample (ch, i, line.getSample (ch, write) * gain);
                line.setSample (ch, write, in);
            }

            if (latency > 0)
                write = (write + 1) % latency;
        }
    }

    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override            { return false; }
    bool producesMidi() const override           { return false; }
    torq::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override              { return false; }
    int getNumPrograms() override                { return 1; }
    int getCurrentProgram() override             { return 0; }
    void setCurrentProgram (int) override        {}
    const torq::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const torq::String&) override {}

    void getStateInformation (torq::MemoryBlock& m) override { m.append (&gain, sizeof (gain)); }
    void setStateInformation (const void* data, int size) override
    {
        if (size == (int) sizeof (gain))
            std::memcpy (&gain, data, sizeof (gain));
    }

    const int latency;
    float gain;
    int prepared = 0, maxSeen = 0;

private:
    torq::AudioBuffer<float> line;
    int write = 0;
};

/** An instrument: no input, one output channel, and a latency it reports. Each note-on puts one
    full-scale sample out, `latency` frames after the note (as a plug-in with that latency would),
    and every note it is given is kept with the frame it came at. All Notes Off and All Sound Off
    are counted, and drop the clicks still to come. */
class ClickInstrument final : public torq::AudioPluginInstance
{
public:
    explicit ClickInstrument (int latencyFrames)
        : AudioPluginInstance (BusesProperties().withOutput ("Out", torq::AudioChannelSet::mono(), true)),
          latency (latencyFrames)
    {
        setLatencySamples (latency);
    }

    bool isBusesLayoutSupported (const BusesLayout& layout) const override
    {
        return layout.getMainOutputChannelSet() == torq::AudioChannelSet::mono();
    }

    void fillInPluginDescription (torq::PluginDescription& d) const override
    {
        d.name = "Test Click";
        d.pluginFormatName = "Test";
        d.fileOrIdentifier = "test-click";
        d.isInstrument = true;
        d.numInputChannels = 0;
        d.numOutputChannels = 1;
    }

    const torq::String getName() const override  { return "Test Click"; }

    void prepareToPlay (double r, int) override
    {
        preparedRate = r;
        ++prepared;
        frame = 0;
        pending.clear();
    }

    void releaseResources() override             { ++released; }
    void reset() override                        { pending.clear(); }

    void processBlock (torq::AudioBuffer<float>& b, torq::MidiBuffer& midi) override
    {
        b.clear();
        wasNonRealtime = isNonRealtime();

        for (const auto meta : midi)
        {
            const auto m = meta.getMessage();

            if (m.isNoteOn())
            {
                notes.push_back ({ m.getNoteNumber(), frame + meta.samplePosition });
                pending.push_back (meta.samplePosition + latency);
            }
            else if (m.isNoteOff())
            {
                offs.push_back ({ m.getNoteNumber(), frame + meta.samplePosition });
            }
            else if (m.isAllNotesOff() || m.isAllSoundOff())
            {
                ++allOff;
                pending.clear();
            }
        }

        for (auto it = pending.begin(); it != pending.end();)
        {
            if (*it < b.getNumSamples())
            {
                b.setSample (0, *it, 1.0f);
                it = pending.erase (it);
            }
            else
            {
                *it -= b.getNumSamples();
                ++it;
            }
        }

        frame += b.getNumSamples();
    }

    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override            { return true; }
    bool producesMidi() const override           { return false; }
    torq::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override              { return false; }
    int getNumPrograms() override                { return 1; }
    int getCurrentProgram() override             { return 0; }
    void setCurrentProgram (int) override        {}
    const torq::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const torq::String&) override {}
    void getStateInformation (torq::MemoryBlock&) override { if (onSaveState != nullptr) onSaveState(); }
    void setStateInformation (const void*, int) override {}

    std::function<void()> onSaveState;                      // called as its state is saved (a slow save, in a test)
    std::vector<std::pair<int, torq::int64>> notes, offs;   // (pitch, frame) of each note-on and note-off
    int prepared = 0, released = 0;
    int allOff = 0;                                         // All Notes Off or All Sound Off messages (each drops the clicks pending)
    double preparedRate = 0.0;
    bool wasNonRealtime = false;

private:
    const int latency;
    torq::int64 frame = 0;
    std::vector<int> pending;
};

/** A MIDI plug-in, as a chord or arpeggiator plug-in is: silent, it puts out each note it is
    given and one a fifth above it, at the same frame. */
class ChordInstrument final : public torq::AudioPluginInstance
{
public:
    ChordInstrument() : AudioPluginInstance (BusesProperties().withOutput ("Out", torq::AudioChannelSet::stereo(), true)) {}

    void fillInPluginDescription (torq::PluginDescription& d) const override
    {
        d.name = "Test Chord";
        d.pluginFormatName = "Test";
        d.fileOrIdentifier = "test-chord";
        d.isInstrument = true;
        d.numInputChannels = 0;
        d.numOutputChannels = 2;
    }

    const torq::String getName() const override  { return "Test Chord"; }
    void prepareToPlay (double, int) override    {}
    void releaseResources() override             {}

    void processBlock (torq::AudioBuffer<float>& b, torq::MidiBuffer& midi) override
    {
        b.clear();
        torq::MidiBuffer out;

        for (const auto meta : midi)
        {
            const auto m = meta.getMessage();
            out.addEvent (m, meta.samplePosition);

            if (m.isNoteOnOrOff() && m.getNoteNumber() + 7 < 128)
            {
                auto fifth = m;
                fifth.setNoteNumber (m.getNoteNumber() + 7);
                out.addEvent (fifth, meta.samplePosition);
            }
        }

        midi.swapWith (out);
    }

    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override            { return true; }
    bool producesMidi() const override           { return true; }
    torq::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override              { return false; }
    int getNumPrograms() override                { return 1; }
    int getCurrentProgram() override             { return 0; }
    void setCurrentProgram (int) override        {}
    const torq::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const torq::String&) override {}
    void getStateInformation (torq::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}
};

/** Has a sidechain input (stereo, or mono when asked) and adds it to its input, both delayed by
    its latency: out[n] = in[n - latency] + key[n - latency], so a key out of line shows. */
class SidechainPlugin final : public torq::AudioPluginInstance
{
public:
    explicit SidechainPlugin (int latencyFrames, bool monoKey = false)
        : AudioPluginInstance (BusesProperties().withInput ("In", torq::AudioChannelSet::stereo(), true)
                                                .withOutput ("Out", torq::AudioChannelSet::stereo(), true)
                                                .withInput ("Sidechain", monoKey ? torq::AudioChannelSet::mono() : torq::AudioChannelSet::stereo(), true)),
          latency (latencyFrames)
    {
        setLatencySamples (latency);
    }

    bool isBusesLayoutSupported (const BusesLayout& layout) const override
    {
        return layout.getMainInputChannelSet() == torq::AudioChannelSet::stereo() && layout.getMainOutputChannelSet() == torq::AudioChannelSet::stereo();
    }

    void fillInPluginDescription (torq::PluginDescription& d) const override
    {
        d.name = "Test Sidechain";
        d.pluginFormatName = "Test";
        d.fileOrIdentifier = "test-sidechain";
        d.numInputChannels = d.numOutputChannels = 2;
    }

    const torq::String getName() const override  { return "Test Sidechain"; }

    void prepareToPlay (double, int) override
    {
        line.setSize (2, torq::jmax (1, latency));
        line.clear();
        write = 0;
    }

    void releaseResources() override             {}
    void reset() override                        { line.clear(); write = 0; }

    void processBlock (torq::AudioBuffer<float>& b, torq::MidiBuffer&) override
    {
        const auto first = getChannelIndexInProcessBlockBuffer (true, 1, 0);
        const auto keys = getChannelCountOfBus (true, 1);

        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto in = b.getSample (ch, i) + (keys > 0 ? b.getSample (first + torq::jmin (ch, keys - 1), i) : 0.0f);

                if (latency == 0)
                {
                    b.setSample (ch, i, in);
                    continue;
                }

                b.setSample (ch, i, line.getSample (ch, write));
                line.setSample (ch, write, in);
            }

            if (latency > 0)
                write = (write + 1) % latency;
        }
    }

    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override            { return false; }
    bool producesMidi() const override           { return false; }
    torq::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override              { return false; }
    int getNumPrograms() override                { return 1; }
    int getCurrentProgram() override             { return 0; }
    void setCurrentProgram (int) override        {}
    const torq::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const torq::String&) override {}
    void getStateInformation (torq::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

    const int latency;

private:
    torq::AudioBuffer<float> line;
    int write = 0;
};

/** Scales its input by twice its one parameter ("gain", 0 to 1), read at the start of each block. */
class GainPlugin final : public torq::AudioPluginInstance
{
public:
    struct Gain final : public torq::HostedAudioProcessorParameter
    {
        float value = 0.5f;
        float getValue() const override                         { return value; }
        void setValue (float v) override
        {
            value = v;
            ++changes;

            if (echo)   // as some plug-ins do, report every change, the host's own included
                sendValueChangedMessageToListeners (v);
        }

        float getDefaultValue() const override                  { return 0.5f; }
        torq::String getName (int) const override               { return "Gain"; }
        torq::String getLabel() const override                  { return {}; }
        float getValueForText (const torq::String& t) const override { return t.getFloatValue(); }
        torq::String getParameterID() const override            { return "gain"; }
        int changes = 0;
        bool echo = false;
    };

    GainPlugin()
        : AudioPluginInstance (BusesProperties().withInput ("In", torq::AudioChannelSet::stereo(), true)
                                                .withOutput ("Out", torq::AudioChannelSet::stereo(), true))
    {
        auto p = std::make_unique<Gain>();
        gain = p.get();
        addHostedParameter (std::move (p));
    }

    void fillInPluginDescription (torq::PluginDescription& d) const override
    {
        d.name = "Test Gain";
        d.pluginFormatName = "Test";
        d.fileOrIdentifier = "test-gain";
        d.numInputChannels = d.numOutputChannels = 2;
    }

    const torq::String getName() const override  { return "Test Gain"; }
    void prepareToPlay (double, int) override    {}
    void releaseResources() override             {}

    void processBlock (torq::AudioBuffer<float>& b, torq::MidiBuffer&) override
    {
        const auto g = 2.0f * gain->value;

        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                b.setSample (ch, i, b.getSample (ch, i) * g);
    }

    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override            { return false; }
    bool producesMidi() const override           { return false; }
    torq::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override              { return false; }
    int getNumPrograms() override                { return 1; }
    int getCurrentProgram() override             { return 0; }
    void setCurrentProgram (int) override        {}
    const torq::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const torq::String&) override {}
    void getStateInformation (torq::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

    Gain* gain = nullptr;
};
/** A stereo effect that swaps the left and right channels: what a track's pan does after it
    shows whether the pan comes before or after the effects. */
class SwapPlugin final : public torq::AudioPluginInstance
{
public:
    SwapPlugin()
        : AudioPluginInstance (BusesProperties().withInput ("In", torq::AudioChannelSet::stereo(), true)
                                                .withOutput ("Out", torq::AudioChannelSet::stereo(), true))
    {
    }

    void fillInPluginDescription (torq::PluginDescription& d) const override
    {
        d.name = "Test Swap";
        d.pluginFormatName = "Test";
        d.fileOrIdentifier = "test-swap";
        d.numInputChannels = d.numOutputChannels = 2;
    }

    const torq::String getName() const override  { return "Test Swap"; }
    void prepareToPlay (double, int) override    {}
    void releaseResources() override             {}

    void processBlock (torq::AudioBuffer<float>& b, torq::MidiBuffer&) override
    {
        if (b.getNumChannels() < 2)
            return;

        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const auto left = b.getSample (0, i);
            b.setSample (0, i, b.getSample (1, i));
            b.setSample (1, i, left);
        }
    }

    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override            { return false; }
    bool producesMidi() const override           { return false; }
    torq::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override              { return false; }
    int getNumPrograms() override                { return 1; }
    int getCurrentProgram() override             { return 0; }
    void setCurrentProgram (int) override        {}
    const torq::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const torq::String&) override {}
    void getStateInformation (torq::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}
};
}
