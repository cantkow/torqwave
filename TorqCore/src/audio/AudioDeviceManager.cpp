#include "tq/AudioDeviceManager.h"
#include "tq/AudioBuffer.h"
#include "tq/Math.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace tq
{
AudioDeviceManager::AudioDeviceManager() = default;

AudioDeviceManager::~AudioDeviceManager()
{
    closeAudioDevice();
    std::lock_guard<std::mutex> lock (mu);
    midiInputs.clear();
}

std::string AudioDeviceManager::initialise (int numInputChannelsNeeded,
                                            int numOutputChannelsNeeded,
                                            const XmlElement* savedState,
                                            bool selectDefaultDeviceOnFailure)
{
    AudioDeviceSetup desired;
    desired.inputChannelMask  = numInputChannelsNeeded > 0 ? ((1ull << min (63, numInputChannelsNeeded)) - 1ull) : 0ull;
    desired.outputChannelMask = numOutputChannelsNeeded > 0 ? ((1ull << min (63, numOutputChannelsNeeded)) - 1ull) : 0ull;

    if (savedState && savedState->getTagName() == "DEVICESETUP")
    {
        desired.outputDeviceName = savedState->getStringAttribute ("audioOutputDeviceName");
        desired.inputDeviceName  = savedState->getStringAttribute ("audioInputDeviceName");
        desired.sampleRate       = savedState->getDoubleAttribute ("audioDeviceRate", 48000.0);
        desired.bufferSize       = savedState->getIntAttribute ("audioDeviceBufferSize", 512);
    }

    std::string err = setAudioDeviceSetup (desired, true);
    if (! err.empty() && selectDefaultDeviceOnFailure)
    {
        desired.outputDeviceName.clear();
        desired.inputDeviceName.clear();
        desired.sampleRate = 48000.0;
        desired.bufferSize = 512;
        err = setAudioDeviceSetup (desired, false);
    }
    return err;
}

std::string AudioDeviceManager::setAudioDeviceSetup (const AudioDeviceSetup& newSetup, bool)
{
    closeAudioDevice();

    const auto all = AudioDevice::enumerateDevices();
    std::string outId, inId;
    for (const auto& d : all)
    {
        if (! newSetup.outputDeviceName.empty() && (d.name == newSetup.outputDeviceName || d.id == newSetup.outputDeviceName))
            outId = d.id;
        if (! newSetup.inputDeviceName.empty() && (d.name == newSetup.inputDeviceName || d.id == newSetup.inputDeviceName))
            inId = d.id;
    }

    const std::string err = device.open (outId, inId, newSetup.sampleRate, newSetup.bufferSize, this);
    {
        std::lock_guard<std::mutex> lock (mu);
        setup = newSetup;
        if (err.empty())
        {
            setup.sampleRate = device.currentSampleRate();
            setup.bufferSize = device.currentBufferSize();
            currentRate = setup.sampleRate;
        }
    }
    sendChangeMessage();
    return err;
}

AudioDeviceSetup AudioDeviceManager::getAudioDeviceSetup() const
{
    std::lock_guard<std::mutex> lock (mu);
    return setup;
}

void AudioDeviceManager::closeAudioDevice()
{
    device.close();
}

void AudioDeviceManager::restartLastAudioDevice()
{
    const auto s = getAudioDeviceSetup();
    setAudioDeviceSetup (s, false);
}

void AudioDeviceManager::addAudioCallback (AudioCallback* cb)
{
    if (! cb) return;
    std::lock_guard<std::mutex> lock (mu);
    if (std::find (callbacks.begin(), callbacks.end(), cb) == callbacks.end())
    {
        callbacks.push_back (cb);
        if (device.isOpen())
            cb->audioAboutToStart (device.currentSampleRate(), device.currentBufferSize(),
                                   device.activeInputChannels(), device.activeOutputChannels());
    }
}

void AudioDeviceManager::removeAudioCallback (AudioCallback* cb)
{
    if (! cb) return;
    std::lock_guard<std::mutex> lock (mu);
    const auto it = std::find (callbacks.begin(), callbacks.end(), cb);
    if (it != callbacks.end())
    {
        callbacks.erase (it);
        if (device.isOpen())
            cb->audioStopped();
    }
}

void AudioDeviceManager::setMidiInputDeviceEnabled (std::string_view deviceId, bool enabled)
{
    const std::string id (deviceId);
    std::lock_guard<std::mutex> lock (mu);
    if (! enabled)
    {
        midiInputs.erase (id);
        return;
    }
    if (midiInputs.count (id) > 0)
        return;

    auto port = MidiInputPort::openDevice (id, [this, id] (const MidiMessage& msg) {
        MidiInputPort::Callback cb;
        MidiInputPort::Callback wildcard;
        {
            std::lock_guard<std::mutex> lk (mu);
            if (auto it = midiCallbacks.find (id); it != midiCallbacks.end()) cb = it->second;
            if (auto it = midiCallbacks.find ({}); it != midiCallbacks.end()) wildcard = it->second;
        }
        if (cb) cb (msg);
        if (wildcard) wildcard (msg);
    });
    if (port)
    {
        port->start();
        midiInputs[id] = std::move (port);
    }
}

bool AudioDeviceManager::isMidiInputDeviceEnabled (std::string_view deviceId) const
{
    std::lock_guard<std::mutex> lock (mu);
    return midiInputs.count (std::string (deviceId)) > 0;
}

void AudioDeviceManager::addMidiInputDeviceCallback (std::string_view deviceId, MidiInputPort::Callback cb)
{
    std::lock_guard<std::mutex> lock (mu);
    midiCallbacks[std::string (deviceId)] = std::move (cb);
}

void AudioDeviceManager::removeMidiInputDeviceCallback (std::string_view deviceId)
{
    std::lock_guard<std::mutex> lock (mu);
    midiCallbacks.erase (std::string (deviceId));
}

void AudioDeviceManager::playTestSound()
{
    testTonePhase = 0.0;
    testToneSamplesLeft.store (static_cast<int> (currentRate * 0.6), std::memory_order_release);
}

std::unique_ptr<XmlElement> AudioDeviceManager::createStateXml() const
{
    const auto s = getAudioDeviceSetup();
    auto xml = std::make_unique<XmlElement> ("DEVICESETUP");
    xml->setAttribute ("audioOutputDeviceName", s.outputDeviceName);
    xml->setAttribute ("audioInputDeviceName", s.inputDeviceName);
    xml->setAttribute ("audioDeviceRate", s.sampleRate);
    xml->setAttribute ("audioDeviceBufferSize", s.bufferSize);
    return xml;
}

void AudioDeviceManager::audioAboutToStart (double sampleRate, int bufferSize, int numInputChannels, int numOutputChannels)
{
    currentRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    mixScratch.setSize (max (2, numOutputChannels), max (4096, bufferSize * 4), false, true, false);
    std::lock_guard<std::mutex> lock (mu);
    for (auto* cb : callbacks)
        if (cb) cb->audioAboutToStart (sampleRate, bufferSize, numInputChannels, numOutputChannels);
}

void AudioDeviceManager::audioProcess (const float* const* inputChannels, int numInputChannels,
                                       float* const* outputChannels, int numOutputChannels,
                                       int numSamples)
{
    const auto t0 = std::chrono::steady_clock::now();

    for (int c = 0; c < numOutputChannels; ++c)
        if (outputChannels && outputChannels[c])
            std::memset (outputChannels[c], 0, static_cast<size_t> (numSamples) * sizeof (float));

    AudioCallback* active[16];
    int numActive = 0;
    {
        std::unique_lock<std::mutex> lock (mu, std::try_to_lock);
        if (lock.owns_lock())
        {
            for (auto* cb : callbacks)
                if (cb && numActive < 16) active[numActive++] = cb;
        }
    }

    if (numActive == 1)
    {
        active[0]->audioProcess (inputChannels, numInputChannels, outputChannels, numOutputChannels, numSamples);
    }
    else if (numActive > 1)
    {
        const int mixCh = min (numOutputChannels, mixScratch.getNumChannels());
        const int mixN  = min (numSamples, mixScratch.getNumSamples());
        if (mixCh > 0 && mixN > 0)
        {
            for (int k = 0; k < numActive; ++k)
            {
                mixScratch.clear (0, mixN);
                active[k]->audioProcess (inputChannels, numInputChannels, mixScratch.getArrayOfWritePointers(), mixCh, mixN);
                for (int c = 0; c < mixCh; ++c)
                    if (outputChannels && outputChannels[c])
                        for (int i = 0; i < mixN; ++i)
                            outputChannels[c][i] += mixScratch.getSample (c, i);
            }
        }
    }

    int rem = testToneSamplesLeft.load (std::memory_order_relaxed);
    if (rem > 0 && outputChannels && numOutputChannels > 0)
    {
        const int n = min (rem, numSamples);
        const double inc = twoPi * 440.0 / max (1.0, currentRate);
        for (int i = 0; i < n; ++i)
        {
            const float s = static_cast<float> (0.2 * std::sin (testTonePhase));
            testTonePhase += inc;
            for (int c = 0; c < numOutputChannels; ++c)
                if (outputChannels[c]) outputChannels[c][i] += s;
        }
        testToneSamplesLeft.store (rem - n, std::memory_order_relaxed);
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double elapsedSec = std::chrono::duration<double> (t1 - t0).count();
    const double blockSec = static_cast<double> (max (1, numSamples)) / max (1.0, currentRate);
    const double load = clamp (0.0, 1.0, elapsedSec / blockSec);
    const double prev = cpuUsage.load (std::memory_order_relaxed);
    cpuUsage.store (prev * 0.9 + load * 0.1, std::memory_order_relaxed);
}

void AudioDeviceManager::audioStopped()
{
    std::lock_guard<std::mutex> lock (mu);
    for (auto* cb : callbacks)
        if (cb) cb->audioStopped();
}

void AudioDeviceManager::audioRouteChanged()
{
    std::vector<AudioCallback*> copy;
    {
        std::lock_guard<std::mutex> lock (mu);
        if (device.isOpen())
        {
            setup.sampleRate = device.currentSampleRate();
            setup.bufferSize = device.currentBufferSize();
            currentRate = setup.sampleRate;
        }
        copy = callbacks;
    }
    for (auto* cb : copy)
        if (cb) cb->audioRouteChanged();
    sendChangeMessage();
}
}
