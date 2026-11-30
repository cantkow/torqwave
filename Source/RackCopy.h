#pragma once

#include <torq/TorqHeader.h>

/** Another instance of an effects-rack plug-in, for two more of the master's channels (a 5.1
    master's or file's C and LFE, or Ls and Rs, played to their own outputs): it plays as the rack
    slot does, with the slot's parameters (set to the same values before each block), bypassed when
    the slot is, and with the copy's latency (the graph lines the outputs up). It is given the
    slot's whole state when it is made. A mono input gets the average of the two sides, and a mono
    output plays on both. */
class RackCopy final : public torq::AudioProcessor
{
public:
    RackCopy (torq::AudioProcessorGraph::Node::Ptr slot, std::unique_ptr<torq::AudioPluginInstance> copy);

    /** The rack slot this copies. */
    torq::AudioProcessor* getOriginal() const noexcept   { return slot->getProcessor(); }

    const torq::String getName() const override           { return copy->getName() + " (copy)"; }
    void prepareToPlay (double sampleRate, int maximumBlockSize) override;
    void releaseResources() override                      { copy->releaseResources(); }
    void reset() override                                 { copy->reset(); }
    void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

    double getTailLengthSeconds() const override          { return copy->getTailLengthSeconds(); }
    bool acceptsMidi() const override                     { return false; }
    bool producesMidi() const override                    { return false; }
    torq::AudioProcessorEditor* createEditor() override   { return nullptr; }
    bool hasEditor() const override                       { return false; }
    int getNumPrograms() override                         { return 1; }
    int getCurrentProgram() override                      { return 0; }
    void setCurrentProgram (int) override                 {}
    const torq::String getProgramName (int) override      { return {}; }
    void changeProgramName (int, const torq::String&) override {}
    void getStateInformation (torq::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override   {}

private:
    torq::AudioProcessorGraph::Node::Ptr slot;   // kept alive while the copy plays
    std::unique_ptr<torq::AudioPluginInstance> copy;
    torq::AudioBuffer<float> work;
    torq::MidiBuffer midi;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RackCopy)
};
