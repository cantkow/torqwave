#pragma once

#include "tq/Midi.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace tq
{
    /** Clean-room audio hardware device descriptor. */
    struct AudioDeviceInfo
    {
        std::string id;
        std::string name;
        int inputChannels = 0;
        int outputChannels = 0;
        std::vector<double> sampleRates;
        std::vector<int> bufferSizes;
        bool isDefaultInput = false;
        bool isDefaultOutput = false;
    };

    /** Clean-room real-time audio callback interface. */
    class AudioCallback
    {
    public:
        virtual ~AudioCallback() = default;
        virtual void audioAboutToStart (double sampleRate, int bufferSize, int numInputChannels, int numOutputChannels) = 0;
        virtual void audioProcess (const float* const* inputChannels, int numInputChannels,
                                   float* const* outputChannels, int numOutputChannels,
                                   int numSamples) = 0;
        virtual void audioStopped() = 0;
        /** Optional notification when the OS audio route, active port name, or reported latency changes. */
        virtual void audioRouteChanged() {}
    };

    /** Clean-room OS-native audio device driver (CoreAudio on macOS, WASAPI/ASIO on Windows, ALSA/JACK on Linux). */
    class AudioDevice
    {
    public:
        AudioDevice();
        ~AudioDevice();

        AudioDevice (const AudioDevice&) = delete;
        AudioDevice& operator= (const AudioDevice&) = delete;

        /** Enumerates available hardware audio interfaces on this OS. */
        [[nodiscard]] static std::vector<AudioDeviceInfo> enumerateDevices();

        /** Opens an audio stream on the named output/input device IDs (empty = system default). */
        std::string open (std::string_view outputDeviceId,
                          std::string_view inputDeviceId,
                          double sampleRate,
                          int bufferSize,
                          AudioCallback* callback);
        void close();

        [[nodiscard]] bool isOpen() const noexcept;
        [[nodiscard]] double currentSampleRate() const noexcept;
        [[nodiscard]] int currentBufferSize() const noexcept;
        [[nodiscard]] int activeInputChannels() const noexcept;
        [[nodiscard]] int activeOutputChannels() const noexcept;
        [[nodiscard]] int inputLatencySamples() const noexcept;
        [[nodiscard]] int outputLatencySamples() const noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };

    //==========================================================================
    /** Clean-room OS-native MIDI device enumeration, input, output, and virtual ports (CoreMIDI / WinMM / ALSA Seq). */
    struct MidiPortInfo
    {
        std::string id;
        std::string name;
    };

    class MidiInputPort
    {
    public:
        using Callback = std::function<void (const MidiMessage&)>;

        MidiInputPort();
        ~MidiInputPort();
        MidiInputPort (const MidiInputPort&) = delete;
        MidiInputPort& operator= (const MidiInputPort&) = delete;

        [[nodiscard]] static std::vector<MidiPortInfo> enumerateInputs();
        [[nodiscard]] static std::unique_ptr<MidiInputPort> openDevice (std::string_view id, Callback cb);
        [[nodiscard]] static std::unique_ptr<MidiInputPort> createVirtual (std::string_view name, Callback cb);

        void start();
        void stop();

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };

    class MidiOutputPort
    {
    public:
        MidiOutputPort();
        ~MidiOutputPort();
        MidiOutputPort (const MidiOutputPort&) = delete;
        MidiOutputPort& operator= (const MidiOutputPort&) = delete;

        [[nodiscard]] static std::vector<MidiPortInfo> enumerateOutputs();
        [[nodiscard]] static std::unique_ptr<MidiOutputPort> openDevice (std::string_view id);
        [[nodiscard]] static std::unique_ptr<MidiOutputPort> createVirtual (std::string_view name);

        void sendMessageNow (const MidiMessage& msg);

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };
}
