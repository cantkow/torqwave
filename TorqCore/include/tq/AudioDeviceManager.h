#pragma once

#include "tq/AudioBuffer.h"
#include "tq/AudioDevices.h"
#include "tq/Events.h"
#include "tq/Xml.h"

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace tq
{
    struct AudioDeviceSetup
    {
        std::string outputDeviceName;
        std::string inputDeviceName;
        double sampleRate = 48000.0;
        int bufferSize = 512;
        uint64_t inputChannelMask = 0x3ull;
        uint64_t outputChannelMask = 0x3ull;
        bool useDefaultInputChannels = true;
        bool useDefaultOutputChannels = true;
    };

    /** Clean-room multi-callback audio & MIDI device manager with XML setup persistence and CPU load metering. */
    class AudioDeviceManager : public ChangeBroadcaster, private AudioCallback
    {
    public:
        AudioDeviceManager();
        ~AudioDeviceManager() override;

        AudioDeviceManager (const AudioDeviceManager&) = delete;
        AudioDeviceManager& operator= (const AudioDeviceManager&) = delete;

        /** Opens the default (or saved XML) audio device with requested input/output channel counts. */
        std::string initialise (int numInputChannelsNeeded,
                                int numOutputChannelsNeeded,
                                const XmlElement* savedState = nullptr,
                                bool selectDefaultDeviceOnFailure = true);

        std::string setAudioDeviceSetup (const AudioDeviceSetup& newSetup, bool treatAsChosenDevice = true);
        [[nodiscard]] AudioDeviceSetup getAudioDeviceSetup() const;

        void closeAudioDevice();
        void restartLastAudioDevice();

        [[nodiscard]] AudioDevice* getCurrentAudioDevice() noexcept { return device.isOpen() ? &device : nullptr; }
        [[nodiscard]] const AudioDevice* getCurrentAudioDevice() const noexcept { return device.isOpen() ? &device : nullptr; }

        void addAudioCallback (AudioCallback* cb);
        void removeAudioCallback (AudioCallback* cb);

        void setMidiInputDeviceEnabled (std::string_view deviceId, bool enabled);
        [[nodiscard]] bool isMidiInputDeviceEnabled (std::string_view deviceId) const;
        void addMidiInputDeviceCallback (std::string_view deviceId, MidiInputPort::Callback cb);
        void removeMidiInputDeviceCallback (std::string_view deviceId);

        void playTestSound();
        [[nodiscard]] double getCpuUsage() const noexcept { return cpuUsage.load (std::memory_order_relaxed); }

        [[nodiscard]] std::unique_ptr<XmlElement> createStateXml() const;

    private:
        void audioAboutToStart (double sampleRate, int bufferSize, int numInputChannels, int numOutputChannels) override;
        void audioProcess (const float* const* inputChannels, int numInputChannels,
                           float* const* outputChannels, int numOutputChannels,
                           int numSamples) override;
        void audioStopped() override;
        void audioRouteChanged() override;

        AudioDevice device;
        AudioDeviceSetup setup;
        mutable std::mutex mu;
        std::vector<AudioCallback*> callbacks;
        std::map<std::string, std::unique_ptr<MidiInputPort>> midiInputs;
        std::map<std::string, MidiInputPort::Callback> midiCallbacks;

        std::atomic<double> cpuUsage { 0.0 };
        std::atomic<int> testToneSamplesLeft { 0 };
        double testTonePhase = 0.0;
        double currentRate = 48000.0;
        AudioBuffer<float> mixScratch;
    };
}
