#pragma once

#include "Dynamics.h"
#include "Modulation.h"
#include "Reverb.h"
#include "Convolver.h"
#include "EffectPresets.h"
#include "GraphicEq.h"
#include "Multiband.h"
#include "ParametricEq.h"
#include "DynamicEq.h"
#include "Exciter.h"
#include "Maximizer.h"
#include "TransientShaper.h"

/** Torqwave's own effects, offered beside scanned plug-ins. They live in a plug-in format of
    their own ("Torqwave"), so racks, track chains, sessions and offline renders create,
    save and restore them by their PluginDescription exactly as they do VST3 and Audio Units. They
    need no scan: their descriptions are added to the plug-in list directly. */
namespace BuiltInEffects
{
    constexpr const char* formatName = "Torqwave";
    constexpr const char* parametricEqId = "torqwave:parametric-eq";
    constexpr const char* compressorId = "torqwave:compressor";
    constexpr const char* limiterId = "torqwave:limiter";
    constexpr const char* chorusId = "torqwave:chorus";
    constexpr const char* flangerId = "torqwave:flanger";
    constexpr const char* phaserId = "torqwave:phaser";
    constexpr const char* reverbId = "torqwave:reverb";
    constexpr const char* convolutionId = "torqwave:convolution-reverb";
    constexpr const char* graphicEq10Id = "torqwave:graphic-eq-10";
    constexpr const char* graphicEq31Id = "torqwave:graphic-eq-31";
    constexpr const char* multibandId = "torqwave:multiband-compressor";
    constexpr const char* deEsserId = "torqwave:de-esser";
    constexpr const char* dynamicEqId = "torqwave:dynamic-eq";
    constexpr const char* multibandWidthId = "torqwave:multiband-width";
    constexpr const char* exciterId = "torqwave:exciter";
    constexpr const char* maximizerId = "torqwave:maximizer";
    constexpr const char* transientShaperId = "torqwave:transient-shaper";
    constexpr const char* basicSynthId = "torqwave:basic-synth";
    constexpr const char* basicDrumsId = "torqwave:basic-drums";

    /** The format to add to the app's AudioPluginFormatManager. */
    std::unique_ptr<torq::AudioPluginFormat> createFormat();

    /** Every built-in effect's description. */
    torq::Array<torq::PluginDescription> getDescriptions();

    /** Puts every built-in effect into the list (again, if it was already there). */
    void addTo (torq::KnownPluginList&);

    /** Sets a float parameter to `plain` exactly when some normalised value gives it, else as near
        as one does (a skewed range can't give every float). */
    void setExactly (torq::AudioParameterFloat&, float plain);

    /** What every built-in effect shares: its description, mono or stereo in and out alike (an
        instrument has no input, and takes MIDI), one program, hosted parameters (so automation and
        sessions find each by its ID), and a saved state of each parameter's plain value (Hz, dB,
        ms, a choice's index, on or off) that restores every value exactly. */
    class BuiltInEffect : public torq::AudioPluginInstance
    {
    public:
        void fillInPluginDescription (torq::PluginDescription& d) const override   { d = description; }
        const torq::String getName() const override                  { return description.name; }
        void releaseResources() override                              {}
        bool isBusesLayoutSupported (const BusesLayout&) const override;
        double getTailLengthSeconds() const override                  { return 0.0; }
        bool acceptsMidi() const override                             { return instrument; }
        bool producesMidi() const override                            { return false; }
        torq::AudioProcessorEditor* createEditor() override;
        bool hasEditor() const override                               { return true; }
        int getNumPrograms() override                                 { return 1; }
        int getCurrentProgram() override                              { return 0; }
        void setCurrentProgram (int) override                         {}
        const torq::String getProgramName (int) override              { return {}; }
        void changeProgramName (int, const torq::String&) override    {}
        void getStateInformation (torq::MemoryBlock&) override;
        void setStateInformation (const void*, int) override;

        /** True on a thread that is inside a built-in effect's setStateInformation: the values it
            is given then are a saved state coming back, not somebody changing it. */
        static bool isRestoringState() noexcept;

        /** Says that what the effect keeps besides its parameters was changed by hand (a sample
            loaded, say), so whoever hosts it knows its state needs saving. Message thread; says
            nothing while a state is being restored. */
        void stateEdited();

        /** Its parameters as a preset: each one's plain value (a choice's index, 1 or 0 for on or
            off) under its ID; the presets' key is the effect's identifier. */
        EffectPresets::Values getPresetValues() const;
        torq::String getPresetKey() const                             { return description.fileOrIdentifier; }

        /** Sets the parameters a preset names (as host changes, each as near as it holds the
            value); ones it doesn't name, and names that aren't parameters, are left alone. */
        virtual void setPresetValues (const EffectPresets::Values&);

        /** The groups its automation menus put its parameters in, in menu order, and a parameter's group
            (by ID): none for an effect whose parameters are few enough to list as they are. */
        virtual torq::StringArray parameterGroups() const                        { return {}; }
        virtual torq::String parameterGroupOf (const torq::String& /*parameterId*/) const   { return {}; }

        /** Most channels processLinked takes. */
        static constexpr int mostLinkedChannels = 8;

        /** Processes every channel of the audio in place as one, where the effect can link them
            (its gain from the loudest of them all, the same gain on each): a 5.1 track's six. False,
            with nothing done, where it can't. Same thread as processBlock. */
        virtual bool processLinked (torq::AudioBuffer<float>&)        { return false; }

        /** Whether its main input and output can be up to mostLinkedChannels wide (as many
            channels, discrete), processBlock then linking them as processLinked does: how the
            effects rack plays a 5.1 master's or file's channels through it together. */
        virtual bool linksChannels() const                            { return false; }

    protected:
        /** With sidechain, a second input bus (off until the host turns it on) for a key. An
            instrument has an output alone, and takes MIDI. */
        BuiltInEffect (const torq::PluginDescription&, const torq::String& stateTag, bool sidechain = false, bool instrument = false);

        /** What an effect keeps besides its parameters, written into and read back from its state. */
        virtual void addToState (torq::XmlElement&) const          {}
        virtual void readFromState (const torq::XmlElement&)       {}

        torq::AudioParameterFloat* addFloat (const torq::String& id, const torq::String& name, torq::NormalisableRange<float>,
                                             float start, const torq::String& label = {});
        torq::AudioParameterChoice* addChoice (const torq::String& id, const torq::String& name, const torq::StringArray&, int start);
        torq::AudioParameterBool* addBool (const torq::String& id, const torq::String& name, bool start);

    private:
        torq::PluginDescription description;
        torq::String tag;
        bool instrument = false;

        static BusesProperties busesFor (bool sidechain, bool instrument);

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BuiltInEffect)
    };

    /** The parametric EQ, live: five bands as Effects > Parametric EQ has them, each on, type,
        channel, frequency, gain and Q an automatable parameter, run block by block with the
        Equalizer stages. A band switched off, flat (a bell or shelf at 0 dB) or at or past Nyquist at the
        current rate passes the audio unchanged and starts afresh when it comes back. Played over
        a whole file from its start, it gives exactly the samples Equalizer::apply gives for the
        same bands. No latency. With Linear Phase on, the bands run through Equalizer::LinearPhase
        instead (the samples Equalizer::applyLinearPhase gives, its latency reported); a band moved
        while playing remakes the impulse on the spot, in the audio's time. Mono or stereo, the same on every channel. */
    class ParametricEqProcessor final : public BuiltInEffect
    {
    public:
        static constexpr int numBands = 5;

        ParametricEqProcessor();

        /** The bands as they are set, in order, switched on or not. */
        std::array<std::pair<bool, Equalizer::Band>, numBands> getBands() const;

        /** The bands that change anything at this rate, in order. */
        std::vector<Equalizer::Band> getActiveBands (double sampleRate) const;

        /** Sets band index's on switch and band (the gain is ignored for passes), as host changes. */
        void setBand (int index, bool on, const Equalizer::Band&);

        torq::AudioParameterBool& onParameter (int index) const      { return *bandParameters[(size_t) index].on; }
        torq::AudioParameterChoice& typeParameter (int index) const  { return *bandParameters[(size_t) index].type; }
        torq::AudioParameterChoice& channelParameter (int index) const { return *bandParameters[(size_t) index].channel; }
        torq::AudioParameterBool& linearPhaseParameter() const       { return *linearPhase; }
        torq::AudioParameterFloat& frequencyParameter (int index) const { return *bandParameters[(size_t) index].frequency; }
        torq::AudioParameterFloat& gainParameter (int index) const   { return *bandParameters[(size_t) index].gain; }
        torq::AudioParameterFloat& qParameter (int index) const      { return *bandParameters[(size_t) index].q; }

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;
        torq::AudioProcessorEditor* createEditor() override;

        /** Copies the most recent post-EQ output frames for the live spectrum display; returns the sample rate. */
        double copyRecentOutput (torq::AudioBuffer<float>& dest) const;

    private:
        struct BandParameters
        {
            torq::AudioParameterBool* on = nullptr;
            torq::AudioParameterChoice* type = nullptr;
            torq::AudioParameterChoice* channel = nullptr;
            torq::AudioParameterFloat* frequency = nullptr;
            torq::AudioParameterFloat* gain = nullptr;
            torq::AudioParameterFloat* q = nullptr;
        };

        Equalizer::Band bandFromParameters (int index) const;

        std::array<BandParameters, numBands> bandParameters;
        torq::AudioParameterBool* linearPhase = nullptr;
        double rate = 48000.0;
        int channelsRunning = 0;

        // Linear phase: the engine, the bands it was made for, and whether it is running (its latency
        // reported; 0 otherwise).
        Equalizer::LinearPhase linear;
        std::vector<Equalizer::Band> linearSetFor;
        bool linearRunning = false;

        // Each band's stage and the band it was last set for (nothing when the band was passing the
        // audio through), so it is reset only when a band comes back.
        std::array<Equalizer::Stage, numBands> stages;
        std::array<std::optional<Equalizer::Band>, numBands> stagesSetFor;
        Analysis::OutputTap outputTap;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ParametricEqProcessor)
    };

    /** The Parametric EQ panel's bands as a preset, under the live EQ's parameter IDs (band1On,
        band1Type, band1Channel, band1Frequency, band1Gain, band1Q, ..., linearPhase), so the window
        and the live EQ share them. */
    EffectPresets::Values eqPresetValues (const ParametricEq::Settings&, bool linearPhase = false);

    /** The bands a preset sets, over `start` (bands or values it doesn't name stay as they are). */
    ParametricEq::Settings eqSettingsFrom (const EffectPresets::Values&, ParametricEq::Settings start);

    /** Whether a preset asks for linear phase; `start` when it doesn't say. */
    bool eqLinearPhaseFrom (const EffectPresets::Values&, bool start);

    /** The live EQ's window: the Parametric EQ panel, its bands and curve, on the processor's
        parameters. Moving a control sets the parameters as a gesture, so a track's automation
        writing records it; changes from elsewhere (automation, a restored state) show within a
        tenth of a second. */
    class ParametricEqEditor final : public torq::AudioProcessorEditor,
                                     private torq::Timer
    {
    public:
        explicit ParametricEqEditor (ParametricEqProcessor&);
        ~ParametricEqEditor() override;

        ParametricEq& getPanel() noexcept                             { return *panel; }

        /** Shows the processor's bands now, as the timer does. */
        void refresh();

        void resized() override;

    private:
        void timerCallback() override                                 { refresh(); }
        void panelChanged();

        ParametricEqProcessor& eq;
        std::unique_ptr<ParametricEq> panel;
        EffectPresets::Bar presets;
        ParametricEq::Settings shown;
        bool shownLinear = false;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ParametricEqEditor)
    };

    /** The compressor, live: Effects > Compressor's settings as parameters, over the same ranges, run a frame at a time
        with Dynamics::CompressorCore, so played over a whole file from its start it gives exactly
        the samples Dynamics::compress gives. A change of settings carries the gain on. No latency.
        With Sidechain on, the level comes from its sidechain input (a key track on a session
        track, silence elsewhere) in place of its own input. */
    class CompressorProcessor final : public BuiltInEffect
    {
    public:
        CompressorProcessor();

        /** The settings as the parameters hold them. */
        Dynamics::Compressor getSettings() const;

        /** Sets every parameter (as host changes) to the settings, as near as each holds them. */
        void setSettings (const Dynamics::Compressor&);

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override                                         { core.reset(); }
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

        /** Linked, from the loudest of all the channels; not with Sidechain on (every pair then
            hears the same key, so they move together anyway). */
        bool processLinked (torq::AudioBuffer<float>&) override;
        bool linksChannels() const override                           { return true; }

        torq::AudioParameterFloat* threshold = nullptr;
        torq::AudioParameterFloat* ratio = nullptr;
        torq::AudioParameterFloat* knee = nullptr;
        torq::AudioParameterFloat* attack = nullptr;
        torq::AudioParameterFloat* release = nullptr;
        torq::AudioParameterFloat* makeup = nullptr;
        torq::AudioParameterBool* sidechain = nullptr;   // the level from the sidechain input, not its own

    private:
        Dynamics::CompressorCore core;
        Dynamics::Compressor applied;
        double rate = 48000.0;

        void refreshSettings();
        void compress (torq::AudioBuffer<float>&, int channels, int firstKey, int keyChannels);

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CompressorProcessor)
    };

    /** The limiter, live: gain before it, a ceiling and a release as parameters (over Effects >
        Limiter's ranges), and a look-ahead set when it is made (5 ms in a rack or on a track), which
        it reports as its latency (the host lines everything else up with it). It
        runs a frame at a time with Dynamics::LimiterCore on sample peaks, so its output, a
        look-ahead late, is exactly what Dynamics::limit gives for the same settings. No sample
        comes out above the ceiling. */
    class LimiterProcessor final : public BuiltInEffect
    {
    public:
        /** A look-ahead from 0.1 to 50 ms. */
        explicit LimiterProcessor (double lookaheadMs = 5.0);

        /** The settings as the parameters hold them (sample peaks, its look-ahead). */
        Dynamics::Limiter getSettings() const;

        /** Sets the gain, ceiling and release (as host changes); the look-ahead and true peaks are ignored. */
        void setSettings (const Dynamics::Limiter&);

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

        /** Linked, from the peak of all the channels, so none goes above the ceiling. */
        bool processLinked (torq::AudioBuffer<float>&) override;
        bool linksChannels() const override                           { return true; }

        torq::AudioParameterFloat* gain = nullptr;
        torq::AudioParameterFloat* ceiling = nullptr;
        torq::AudioParameterFloat* release = nullptr;

    private:
        Dynamics::LimiterCore core;
        double lookaheadMs;
        double rate = 48000.0;
        torq::AudioBuffer<float> delay;   // the last look-ahead's frames, a ring
        int delayPosition = 0;

        void limit (torq::AudioBuffer<float>&, int channels);

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LimiterProcessor)
    };

    /** Chorus or flanger, live: Effects > Chorus's or Flanger's settings as parameters over the
        same ranges, run with Modulation::DelayCore, so played over a whole file from its start it
        gives exactly the samples Modulation::sweptDelay gives. No latency. */
    class SweptDelayProcessor final : public BuiltInEffect
    {
    public:
        enum class Kind { chorus, flanger };
        explicit SweptDelayProcessor (Kind);

        Modulation::Delay getSettings() const;
        void setSettings (const Modulation::Delay&);

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override                                         { core.reset(); }
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

        torq::AudioParameterFloat* rate = nullptr;
        torq::AudioParameterFloat* delay = nullptr;
        torq::AudioParameterFloat* depth = nullptr;
        torq::AudioParameterFloat* feedback = nullptr;
        torq::AudioParameterFloat* mix = nullptr;
        torq::AudioParameterFloat* spread = nullptr;

    private:
        Modulation::DelayCore core;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SweptDelayProcessor)
    };

    /** The phaser, live, with Modulation::PhaserCore: exactly Modulation::phaser's samples. No latency. */
    class PhaserProcessor final : public BuiltInEffect
    {
    public:
        PhaserProcessor();

        Modulation::Phaser getSettings() const;
        void setSettings (const Modulation::Phaser&);

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override                                         { core.reset(); }
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

        torq::AudioParameterFloat* rate = nullptr;
        torq::AudioParameterFloat* low = nullptr;
        torq::AudioParameterFloat* high = nullptr;
        torq::AudioParameterChoice* stages = nullptr;   // 2, 4, ... 12
        torq::AudioParameterFloat* feedback = nullptr;
        torq::AudioParameterFloat* mix = nullptr;
        torq::AudioParameterFloat* spread = nullptr;

    private:
        Modulation::PhaserCore core;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PhaserProcessor)
    };

    /** The reverb, live: Effects > Reverb's settings as parameters over the same ranges, run with
        RoomReverb::Core, so over a whole file from its start it gives exactly the samples
        RoomReverb::apply gives. No latency; its tail is the pre-delay plus the decay. */
    class ReverbProcessor final : public BuiltInEffect
    {
    public:
        ReverbProcessor();

        RoomReverb::Settings getSettings() const;
        void setSettings (const RoomReverb::Settings&);

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override                                         { core.reset(); }
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;
        double getTailLengthSeconds() const override                  { return RoomReverb::tailSeconds (getSettings()); }

        torq::AudioParameterFloat* preDelay = nullptr;
        torq::AudioParameterFloat* decay = nullptr;
        torq::AudioParameterFloat* size = nullptr;
        torq::AudioParameterFloat* damping = nullptr;
        torq::AudioParameterFloat* width = nullptr;
        torq::AudioParameterFloat* mix = nullptr;

    private:
        RoomReverb::Core core;
        RoomReverb::Settings applied;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReverbProcessor)
    };

    /** The convolution reverb, live: an impulse response (kept in its state, samples and all, so a
        session doesn't need the file) and the mix as a parameter, run with Convolver::Core, so its
        output, Convolver::blockSize frames late (reported as latency), is exactly what
        Convolver::apply gives. With no impulse it passes the sound through, as late. */
    class ConvolutionProcessor final : public BuiltInEffect
    {
    public:
        ConvolutionProcessor();
        ~ConvolutionProcessor() override;

        /** A usable impulse (Convolver::problemWith empty); on the message thread. */
        void setImpulse (Convolver::Impulse);
        const Convolver::Impulse& getImpulse() const noexcept         { return impulse; }

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;
        double getTailLengthSeconds() const override;
        torq::AudioProcessorEditor* createEditor() override;

        torq::AudioParameterFloat* mix = nullptr;

    private:
        void addToState (torq::XmlElement&) const override;
        void readFromState (const torq::XmlElement&) override;
        void rebuild();

        Convolver::Impulse impulse;
        double rate = 48000.0;
        torq::SpinLock coreLock;
        std::unique_ptr<Convolver::Core> core;   // swapped under the lock
        bool coreHasImpulse = false;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ConvolutionProcessor)
    };

    /** The convolution reverb's window: its presets (the mix), the impulse's name, a button to load
        another from an audio file, and the mix. */
    class ConvolutionEditor final : public torq::AudioProcessorEditor
    {
    public:
        explicit ConvolutionEditor (ConvolutionProcessor&);
        ~ConvolutionEditor() override;

        void resized() override;
        void paint (torq::Graphics&) override;

    private:
        void chooseImpulse();
        void showImpulse();

        ConvolutionProcessor& convolution;
        EffectPresets::Bar presets;
        torq::Label impulseName;
        torq::TextButton load { "Load Impulse..." };
        torq::Slider mix { torq::Slider::LinearHorizontal, torq::Slider::TextBoxRight };
        torq::Label mixLabel { {}, "Mix" };
        std::unique_ptr<torq::SliderParameterAttachment> mixAttachment;
        std::unique_ptr<torq::FileChooser> chooser;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ConvolutionEditor)
    };

    /** The graphic EQ, live, with 10 or 31 bands: each band's gain a parameter (band1 ... bandN, in
        dB), run block by block with the Equalizer filters as the parametric EQ is. A band at 0 dB or
        at or past half the rate passes the sound unchanged and starts afresh when it comes back.
        Over a whole file from its start, exactly GraphicEq::apply's samples. No latency. */
    class GraphicEqProcessor final : public BuiltInEffect
    {
    public:
        explicit GraphicEqProcessor (int numBands);

        int getNumBands() const noexcept                              { return (int) gains.size(); }
        std::vector<double> getGains() const;
        void setGains (const std::vector<double>&);

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;
        torq::AudioProcessorEditor* createEditor() override;

        std::vector<torq::AudioParameterFloat*> gains;

    private:
        double rate = 48000.0;
        std::vector<std::vector<Equalizer::Filter>> filters;   // a band's, one a channel
        std::vector<std::optional<double>> filtersSetFor;      // the gain they were set for

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GraphicEqProcessor)
    };

    /** The live graphic EQ's window: its presets and a slider a band. */
    class GraphicEqEditor final : public torq::AudioProcessorEditor,
                                  private torq::Timer
    {
    public:
        explicit GraphicEqEditor (GraphicEqProcessor&);
        ~GraphicEqEditor() override;

        GraphicEq::Panel& getPanel() noexcept                         { return panel; }
        void refresh();

        void paint (torq::Graphics&) override;
        void resized() override;

    private:
        void timerCallback() override                                 { refresh(); }
        void panelChanged();

        GraphicEqProcessor& eq;
        EffectPresets::Bar presets;
        GraphicEq::Panel panel;
        std::vector<double> shown;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GraphicEqEditor)
    };

    /** The multiband compressor, live: the crossovers, each band's threshold, ratio, attack, release
        and makeup, and the output as parameters (over Effects > Multiband Compressor's ranges; each
        band's knee is 6 dB). Crossovers set closer than an octave, or past what the rate allows, are
        moved apart as the offline effect would refuse them. It runs a frame at a time with
        Multiband::CompressorCore, so over a whole file from its start it gives Multiband::compress's
        samples. No latency in minimum phase; the split's in linear phase, which it reports. */
    class MultibandProcessor final : public BuiltInEffect
    {
    public:
        MultibandProcessor();

        /** The settings as played: the parameters' with the crossovers moved apart if need be. */
        Multiband::Compressor getSettings() const;

        /** The settings exactly as the parameters hold them. */
        Multiband::Compressor getParameterSettings() const;
        void setSettings (const Multiband::Compressor&);

        /** The parameters, and settings as their values, in one order: the crossovers, the output, then
            each band's threshold, ratio, attack, release and makeup; the values end with the
            linear-phase switch (1 or 0), which is not among the sliders. */
        std::vector<torq::AudioParameterFloat*> parameterOrder() const;
        static std::vector<float> valuesOf (const Multiband::Compressor&);
        torq::AudioParameterBool& linearPhaseParameter() noexcept       { return *linearPhase; }

        /** Each band's reduction at the end of the last block, safe to read from the window. */
        std::array<double, 3> getReductionDb() const noexcept;

        torq::AudioProcessorEditor* createEditor() override;

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

        static const std::array<const char*, 3> bandNames;   // "low", "mid", "high", the parameter IDs' prefixes

    private:
        torq::AudioParameterFloat* lowCrossover = nullptr;
        torq::AudioParameterFloat* highCrossover = nullptr;
        torq::AudioParameterFloat* output = nullptr;
        torq::AudioParameterBool* linearPhase = nullptr;
        struct BandParameters { torq::AudioParameterFloat *threshold, *ratio, *attack, *release, *makeup; };
        std::array<BandParameters, 3> bands {};

        Multiband::CompressorCore core;
        std::array<std::atomic<double>, 3> reductionDb {};   // the core's after the last block, for the window
        std::vector<float> applied;   // the parameters' values the core was last set from
        double rate = 48000.0;
        int channelsPrepared = 0;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MultibandProcessor)
    };

    /** The live multiband compressor's window: its presets and the panel, each band's gain reduction
        shown under its name as it plays. */
    class MultibandEditor final : public torq::AudioProcessorEditor,
                                  private torq::Timer
    {
    public:
        explicit MultibandEditor (MultibandProcessor&);
        ~MultibandEditor() override;

        Multiband::Panel& getPanel() noexcept                         { return panel; }
        void refresh();

        void paint (torq::Graphics&) override;
        void resized() override;

    private:
        void timerCallback() override                                 { refresh(); }
        void panelChanged();

        MultibandProcessor& effect;
        EffectPresets::Bar presets;
        Multiband::Panel panel;
        std::vector<float> shown;        // the parameters' values the panel was last set from
        std::vector<float> panelValues;  // the panel's own values then (its sliders snap, the parameters round)

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MultibandEditor)
    };

    /** The de-esser, live: frequency, threshold, reduction and what to turn down as parameters (over
        Effects > De-esser's ranges), and Listen, which puts out only what it takes away. It runs a frame at a time with Multiband::DeEsserCore, so over a
        whole file from its start it gives Multiband::deEss's samples. No latency. */
    class DeEsserProcessor final : public BuiltInEffect
    {
    public:
        DeEsserProcessor();

        Multiband::DeEsser getSettings() const;
        void setSettings (const Multiband::DeEsser&);

        double getReductionDb() const noexcept                        { return reductionDb.load(); }

        /** The plain window, with the reduction shown under the parameters as it plays. */
        torq::AudioProcessorEditor* createEditor() override;

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

    private:
        std::atomic<double> reductionDb { 0.0 };   // the core's at the end of the last block, for the window
        torq::AudioParameterFloat* frequency = nullptr;
        torq::AudioParameterFloat* threshold = nullptr;
        torq::AudioParameterFloat* reduction = nullptr;
        torq::AudioParameterChoice* mode = nullptr;
        torq::AudioParameterBool* linearPhase = nullptr;

    public:
        torq::AudioParameterBool* listen = nullptr;

    private:
        Multiband::DeEsserCore core;
        Multiband::DeEsser applied;
        double rate = 48000.0;
        int channelsPrepared = 0;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeEsserProcessor)
    };

    /** The multiband stereo width, live: the crossovers and each band's width as parameters (over
        Effects > Multiband Stereo Width's ranges); crossovers set closer than an octave, or past
        what the rate allows, are moved apart as the offline effect would refuse them. It runs a
        frame at a time with Multiband::WidthCore, so over a whole file from its start it gives
        Multiband::widen's samples. No latency in minimum phase; the split's in linear phase, which it reports. */
    class MultibandWidthProcessor final : public BuiltInEffect
    {
    public:
        MultibandWidthProcessor();

        /** The settings as played: the parameters' with the crossovers moved apart if need be. */
        Multiband::Width getSettings() const;
        Multiband::Width getParameterSettings() const;
        void setSettings (const Multiband::Width&);

        torq::AudioProcessorEditor* createEditor() override;
        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

    private:
        torq::AudioParameterFloat *lowCrossover = nullptr, *highCrossover = nullptr;
        std::array<torq::AudioParameterFloat*, 3> widths {};
        torq::AudioParameterBool* linearPhase = nullptr;
        Multiband::WidthCore core;
        std::array<float, 6> applied {};
        double rate = 48000.0;
        int channelsPrepared = 0;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MultibandWidthProcessor)
    };

    /** The exciter, live: the crossovers, each band's drive, curve and mix, and the output as
        parameters (over Effects > Exciter's ranges); crossovers set too close or too high are moved
        apart as the offline effect would refuse them. It runs a frame at a time with Exciter::Core,
        so over a whole file from its start it gives Exciter::apply's samples, late by the core's
        latency, which it reports. */
    class ExciterProcessor final : public BuiltInEffect
    {
    public:
        ExciterProcessor();

        Exciter::Settings getSettings() const;            // as played: the crossovers moved apart if need be
        Exciter::Settings getParameterSettings() const;
        void setSettings (const Exciter::Settings&);

        torq::AudioProcessorEditor* createEditor() override;
        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

    private:
        torq::AudioParameterFloat *lowCrossover = nullptr, *highCrossover = nullptr, *output = nullptr;
        torq::AudioParameterBool* linearPhase = nullptr;
        struct BandParameters { torq::AudioParameterFloat *drive, *mix; torq::AudioParameterChoice* curve; };
        std::array<BandParameters, 3> bands {};
        std::vector<float> valuesOfParameters() const;

        Exciter::Core core;
        std::vector<float> applied;
        double rate = 48000.0;
        int channelsPrepared = 0;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ExciterProcessor)
    };

    /** The maximizer, live: gain, ceiling, character and transient emphasis as parameters (over
        Effects > Maximizer's ranges). It runs a frame at a time with Maximizer::Core, so over a
        whole file from its start it gives Maximizer::apply's samples, late by the core's latency,
        which it reports (and reports again when the character changes it). */
    class MaximizerProcessor final : public BuiltInEffect
    {
    public:
        MaximizerProcessor();

        Maximizer::Settings getSettings() const;
        void setSettings (const Maximizer::Settings&);

        double getReductionDb() const noexcept                        { return reductionDb.load(); }

        torq::AudioProcessorEditor* createEditor() override;
        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

    private:
        torq::AudioParameterFloat *gain = nullptr, *ceiling = nullptr, *emphasis = nullptr;
        torq::AudioParameterChoice* character = nullptr;
        Maximizer::Core core;
        Maximizer::Settings applied;
        std::atomic<double> reductionDb { 0.0 };
        double rate = 48000.0;
        int channelsPrepared = 0;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MaximizerProcessor)
    };

    /** The transient shaper, live: the crossovers, each band's attack and sustain, and the output as
        parameters (over Effects > Transient Shaper's ranges); crossovers set too close or too high
        are moved apart as the offline effect would refuse them. It runs a frame at a time with
        TransientShaper::Core, so over a whole file from its start it gives TransientShaper::apply's
        samples. No latency in minimum phase; the split's in linear phase, which it reports. */
    class TransientShaperProcessor final : public BuiltInEffect
    {
    public:
        TransientShaperProcessor();

        TransientShaper::Settings getSettings() const;            // as played
        TransientShaper::Settings getParameterSettings() const;
        void setSettings (const TransientShaper::Settings&);

        torq::AudioProcessorEditor* createEditor() override;
        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

    private:
        std::vector<float> valuesOfParameters() const;

        torq::AudioParameterFloat *lowCrossover = nullptr, *highCrossover = nullptr, *output = nullptr;
        torq::AudioParameterBool* linearPhase = nullptr;
        std::array<std::pair<torq::AudioParameterFloat*, torq::AudioParameterFloat*>, 3> bands {};   // attack, sustain
        TransientShaper::Core core;
        std::vector<float> applied;
        double rate = 48000.0;
        int channelsPrepared = 0;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TransientShaperProcessor)
    };

    /** The dynamic EQ, live: each band's on, shape, mode, frequency, Q, gain, threshold, ratio, attack
        and release, and the output, as parameters (over Effects > Dynamic EQ's ranges). A frequency past
        what the rate allows is brought under it. It runs a frame at a time with DynamicEq::Core, so
        over a whole file from its start it gives DynamicEq::apply's samples. No latency. */
    class DynamicEqProcessor final : public BuiltInEffect
    {
    public:
        DynamicEqProcessor();

        /** The settings as played: the parameters' with each frequency brought under the rate. */
        DynamicEq::Settings getSettings() const;

        /** The settings exactly as the parameters hold them. */
        DynamicEq::Settings getParameterSettings() const;
        void setSettings (const DynamicEq::Settings&);

        /** Each band's gain and its part's level at the end of the last block, for the window. */
        DynamicEq::Panel::Readings getReadings() const noexcept;

        torq::AudioProcessorEditor* createEditor() override;

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void reset() override;
        void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

        /** The parameters' values in one order, to tell a change. */
        std::vector<float> parameterValues() const;

    private:
        struct BandParameters
        {
            torq::AudioParameterBool* on;
            torq::AudioParameterChoice *shape, *mode, *channel;
            torq::AudioParameterFloat *frequency, *q, *gain, *threshold, *ratio, *attack, *release;
        };

        std::array<BandParameters, DynamicEq::numBands> bands {};
        torq::AudioParameterFloat* output = nullptr;

        DynamicEq::Core core;
        std::array<std::atomic<double>, DynamicEq::numBands> gainDb {}, levelDb {};
        std::vector<float> applied;
        double rate = 48000.0;
        int channelsPrepared = 0;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DynamicEqProcessor)
    };

    /** The live dynamic EQ's window: its presets and the panel, with the bands' gains and levels as
        they play. */
    class DynamicEqEditor final : public torq::AudioProcessorEditor,
                                  private torq::Timer
    {
    public:
        explicit DynamicEqEditor (DynamicEqProcessor&);
        ~DynamicEqEditor() override;

        DynamicEq::Panel& getPanel() noexcept                         { return panel; }
        void refresh();

        void paint (torq::Graphics&) override;
        void resized() override;

    private:
        void timerCallback() override                                 { refresh(); }
        void panelChanged();

        DynamicEqProcessor& effect;
        EffectPresets::Bar presets;
        DynamicEq::Panel panel;
        std::vector<float> shown;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DynamicEqEditor)
    };

    /** Torqwave Synth's description. The synth itself, BasicSynthProcessor, is in WaveSynth.h. */
    torq::PluginDescription basicSynthDescription();
    class BasicSynthProcessor;

    // Basic Drums, BasicDrumsProcessor, is in DrumMachine.h.
}
