#pragma once

#include "BuiltInEffects.h"
#include "NoteTools.h"

namespace BuiltInEffects
{
    constexpr const char* midiArpId   = "torqwave:midi-arp";
    constexpr const char* midiChordId = "torqwave:midi-chord";
    constexpr const char* midiScaleId = "torqwave:midi-scale";
    constexpr const char* midiEchoId  = "torqwave:midi-echo";

    torq::PluginDescription midiArpDescription();
    torq::PluginDescription midiChordDescription();
    torq::PluginDescription midiScaleDescription();
    torq::PluginDescription midiEchoDescription();

    /** True for built-in or third-party MIDI effects that transform MIDI before an instrument. */
    inline bool isMidiEffectPlugin (const torq::AudioPluginInstance& p)
    {
        return ! p.getPluginDescription().isInstrument && p.acceptsMidi() && p.producesMidi();
    }

    /** Real-time tempo-synced MIDI arpeggiator (Up, Down, Up-Down, Down-Up, As Played, Random). */
    class MidiArpProcessor final : public BuiltInEffect
    {
    public:
        MidiArpProcessor();

        bool acceptsMidi() const override  { return true; }
        bool producesMidi() const override { return true; }
        bool isMidiEffect() const override { return true; }

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

    private:
        struct HeldNote { int pitch = 60; float velocity = 0.8f; int channel = 1; };

        void buildOrder();

        torq::AudioParameterChoice *mode = nullptr, *division = nullptr, *velocityMode = nullptr;
        torq::AudioParameterFloat *octaves = nullptr, *gate = nullptr, *swing = nullptr;
        torq::AudioParameterBool* latch = nullptr;

        double rate = 48000.0;
        std::vector<HeldNote> held;
        std::vector<HeldNote> latched;
        std::vector<HeldNote> sequence;
        int stepIndex = 0;
        double samplesUntilStep = 0.0;
        int activePitch = -1, activeChannel = 1;
        int samplesUntilOff = 0;
        torq::uint32 rng = 0x71c3a509u;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiArpProcessor)
    };

    /** Real-time MIDI chord trigger (triads, 7ths, 9ths, sus, diatonic scale chords, inversions, strum). */
    class MidiChordProcessor final : public BuiltInEffect
    {
    public:
        MidiChordProcessor();

        bool acceptsMidi() const override  { return true; }
        bool producesMidi() const override { return true; }
        bool isMidiEffect() const override { return true; }

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

    private:
        struct PendingNote { int delaySamples = 0; torq::MidiMessage message; };
        std::vector<int> chordPitchesFor (int rootPitch) const;

        torq::AudioParameterChoice *chordType = nullptr, *scaleRoot = nullptr, *scaleMode = nullptr;
        torq::AudioParameterFloat *inversion = nullptr, *strumMs = nullptr;
        torq::AudioParameterFloat *custom1 = nullptr, *custom2 = nullptr, *custom3 = nullptr;

        double rate = 48000.0;
        std::array<std::vector<int>, 128> soundingForKey;
        std::vector<PendingNote> pending;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiChordProcessor)
    };

    /** Real-time MIDI scale quantizer / filter with transpose and stuck-note-safe note-off tracking. */
    class MidiScaleProcessor final : public BuiltInEffect
    {
    public:
        MidiScaleProcessor();

        bool acceptsMidi() const override  { return true; }
        bool producesMidi() const override { return true; }
        bool isMidiEffect() const override { return true; }

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

    private:
        int mapPitch (int pitch) const noexcept;

        torq::AudioParameterChoice *root = nullptr, *mode = nullptr, *action = nullptr;
        torq::AudioParameterFloat* transpose = nullptr;

        std::array<int, 128> activeMapping {}; // -1: not held / filtered

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiScaleProcessor)
    };

    /** Real-time tempo-synced MIDI note echo with repeat count, velocity decay, and pitch shift per echo. */
    class MidiEchoProcessor final : public BuiltInEffect
    {
    public:
        MidiEchoProcessor();

        bool acceptsMidi() const override  { return true; }
        bool producesMidi() const override { return true; }
        bool isMidiEffect() const override { return true; }

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

    private:
        struct Scheduled { torq::int64 sampleTime = 0; torq::MidiMessage message; };

        torq::AudioParameterBool* sync = nullptr;
        torq::AudioParameterChoice* division = nullptr;
        torq::AudioParameterFloat *timeMs = nullptr, *repeats = nullptr, *decay = nullptr, *pitchShift = nullptr, *gate = nullptr;

        double rate = 48000.0;
        torq::int64 sampleClock = 0;
        std::vector<Scheduled> queue;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiEchoProcessor)
    };
}
