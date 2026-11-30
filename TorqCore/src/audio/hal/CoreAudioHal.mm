#include "tq/AudioDevices.h"
#include "tq/Math.h"

#import <CoreAudio/CoreAudio.h>
#import <CoreFoundation/CoreFoundation.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <vector>

namespace tq
{
namespace
{
    std::string cfStringToUtf8 (CFStringRef ref)
    {
        if (! ref) return {};
        const CFIndex len = CFStringGetLength (ref);
        const CFIndex maxBytes = CFStringGetMaximumSizeForEncoding (len, kCFStringEncodingUTF8) + 1;
        std::string out (static_cast<size_t> (maxBytes), '\0');
        if (CFStringGetCString (ref, out.data(), maxBytes, kCFStringEncodingUTF8))
        {
            out.resize (std::strlen (out.c_str()));
            return out;
        }
        return {};
    }

    int countDeviceChannels (AudioDeviceID devId, AudioObjectPropertyScope scope)
    {
        AudioObjectPropertyAddress addr { kAudioDevicePropertyStreamConfiguration, scope, kAudioObjectPropertyElementMain };
        UInt32 size = 0;
        if (AudioObjectGetPropertyDataSize (devId, &addr, 0, nullptr, &size) != noErr || size == 0)
            return 0;

        std::vector<uint8_t> buf (size);
        auto* list = reinterpret_cast<AudioBufferList*> (buf.data());
        if (AudioObjectGetPropertyData (devId, &addr, 0, nullptr, &size, list) != noErr)
            return 0;

        int total = 0;
        for (UInt32 i = 0; i < list->mNumberBuffers; ++i)
            total += static_cast<int> (list->mBuffers[i].mNumberChannels);
        return total;
    }

    AudioDeviceID defaultDevice (AudioObjectPropertySelector sel)
    {
        AudioObjectPropertyAddress addr { sel, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        AudioDeviceID id = kAudioObjectUnknown;
        UInt32 sz = sizeof (id);
        AudioObjectGetPropertyData (kAudioObjectSystemObject, &addr, 0, nullptr, &sz, &id);
        return id;
    }

    std::string deviceUid (AudioDeviceID devId)
    {
        AudioObjectPropertyAddress addr { kAudioDevicePropertyDeviceUID, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        CFStringRef uid = nullptr;
        UInt32 sz = sizeof (uid);
        if (AudioObjectGetPropertyData (devId, &addr, 0, nullptr, &sz, &uid) == noErr && uid)
        {
            std::string s = cfStringToUtf8 (uid);
            CFRelease (uid);
            return s;
        }
        return std::to_string (devId);
    }

    std::string deviceName (AudioDeviceID devId)
    {
        AudioObjectPropertyAddress addr { kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        CFStringRef name = nullptr;
        UInt32 sz = sizeof (name);
        if (AudioObjectGetPropertyData (devId, &addr, 0, nullptr, &sz, &name) == noErr && name)
        {
            std::string s = cfStringToUtf8 (name);
            CFRelease (name);
            return s;
        }
        return {};
    }

    int queryDeviceLatency (AudioDeviceID devId, AudioObjectPropertyScope scope, int bufferSize)
    {
        if (devId == kAudioObjectUnknown) return 0;
        UInt32 devLat = 0, safety = 0, streamLat = 0;
        UInt32 sz = sizeof (UInt32);
        AudioObjectPropertyAddress latAddr { kAudioDevicePropertyLatency, scope, kAudioObjectPropertyElementMain };
        AudioObjectGetPropertyData (devId, &latAddr, 0, nullptr, &sz, &devLat);
        sz = sizeof (UInt32);
        AudioObjectPropertyAddress safAddr { kAudioDevicePropertySafetyOffset, scope, kAudioObjectPropertyElementMain };
        AudioObjectGetPropertyData (devId, &safAddr, 0, nullptr, &sz, &safety);

        AudioObjectPropertyAddress streamsAddr { kAudioDevicePropertyStreams, scope, kAudioObjectPropertyElementMain };
        UInt32 streamsSz = 0;
        if (AudioObjectGetPropertyDataSize (devId, &streamsAddr, 0, nullptr, &streamsSz) == noErr && streamsSz >= sizeof (AudioStreamID))
        {
            std::vector<AudioStreamID> streams (streamsSz / sizeof (AudioStreamID));
            if (AudioObjectGetPropertyData (devId, &streamsAddr, 0, nullptr, &streamsSz, streams.data()) == noErr && ! streams.empty())
            {
                AudioObjectPropertyAddress sLatAddr { kAudioStreamPropertyLatency, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
                sz = sizeof (UInt32);
                AudioObjectGetPropertyData (streams[0], &sLatAddr, 0, nullptr, &sz, &streamLat);
            }
        }
        return static_cast<int> (devLat + safety + streamLat) + max (0, bufferSize);
    }
}

std::vector<AudioDeviceInfo> AudioDevice::enumerateDevices()
{
    std::vector<AudioDeviceInfo> result;
    AudioObjectPropertyAddress addr { kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize (kAudioObjectSystemObject, &addr, 0, nullptr, &size) != noErr || size == 0)
        return result;

    const size_t count = size / sizeof (AudioDeviceID);
    std::vector<AudioDeviceID> ids (count);
    if (AudioObjectGetPropertyData (kAudioObjectSystemObject, &addr, 0, nullptr, &size, ids.data()) != noErr)
        return result;

    const AudioDeviceID defIn  = defaultDevice (kAudioHardwarePropertyDefaultInputDevice);
    const AudioDeviceID defOut = defaultDevice (kAudioHardwarePropertyDefaultOutputDevice);

    for (AudioDeviceID id : ids)
    {
        AudioDeviceInfo info;
        info.id = deviceUid (id);
        info.name = deviceName (id);
        info.inputChannels  = countDeviceChannels (id, kAudioObjectPropertyScopeInput);
        info.outputChannels = countDeviceChannels (id, kAudioObjectPropertyScopeOutput);
        info.isDefaultInput  = (id == defIn);
        info.isDefaultOutput = (id == defOut);

        if (info.inputChannels == 0 && info.outputChannels == 0)
            continue;

        AudioObjectPropertyAddress rateAddr { kAudioDevicePropertyAvailableNominalSampleRates, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        UInt32 rateSz = 0;
        if (AudioObjectGetPropertyDataSize (id, &rateAddr, 0, nullptr, &rateSz) == noErr && rateSz > 0)
        {
            std::vector<AudioValueRange> ranges (rateSz / sizeof (AudioValueRange));
            if (AudioObjectGetPropertyData (id, &rateAddr, 0, nullptr, &rateSz, ranges.data()) == noErr)
            {
                for (double cand : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
                {
                    for (const auto& r : ranges)
                        if (cand >= r.mMinimum - 0.5 && cand <= r.mMaximum + 0.5)
                        {
                            info.sampleRates.push_back (cand);
                            break;
                        }
                }
            }
        }
        info.bufferSizes = { 64, 128, 256, 512, 1024, 2048 };
        result.push_back (std::move (info));
    }
    return result;
}

struct AudioDevice::Impl
{
    AudioDeviceID devId = kAudioObjectUnknown;
    AudioDeviceIOProcID ioProcId = nullptr;
    AudioCallback* callback = nullptr;
    double sampleRate = 48000.0;
    int bufferSize = 512;
    int inCh = 0;
    int outCh = 0;
    int inLatency = 0;
    int outLatency = 0;
    std::atomic<bool> running { false };

    std::vector<std::vector<float>> inScratch, outScratch;
    std::vector<const float*> inPtrs;
    std::vector<float*> outPtrs;

    static OSStatus ioProc (AudioObjectID, const AudioTimeStamp*,
                            const AudioBufferList* inData, const AudioTimeStamp*,
                            AudioBufferList* outData, const AudioTimeStamp*,
                            void* clientData)
    {
        auto* self = static_cast<Impl*> (clientData);
        if (! self || ! self->running.load() || ! self->callback)
            return noErr;

        int numFrames = self->bufferSize;
        if (outData && outData->mNumberBuffers > 0 && outData->mBuffers[0].mNumberChannels > 0)
            numFrames = static_cast<int> (outData->mBuffers[0].mDataByteSize / (sizeof (float) * outData->mBuffers[0].mNumberChannels));
        else if (inData && inData->mNumberBuffers > 0 && inData->mBuffers[0].mNumberChannels > 0)
            numFrames = static_cast<int> (inData->mBuffers[0].mDataByteSize / (sizeof (float) * inData->mBuffers[0].mNumberChannels));

        numFrames = min (numFrames, static_cast<int> (self->outScratch.empty() ? self->bufferSize : self->outScratch[0].size()));

        // Deinterleave inputs
        int chIdx = 0;
        if (inData)
        {
            for (UInt32 b = 0; b < inData->mNumberBuffers && chIdx < self->inCh; ++b)
            {
                const auto& buf = inData->mBuffers[b];
                const auto* src = static_cast<const float*> (buf.mData);
                const int bCh = static_cast<int> (buf.mNumberChannels);
                if (! src) continue;
                for (int c = 0; c < bCh && chIdx < self->inCh; ++c, ++chIdx)
                {
                    float* dst = self->inScratch[static_cast<size_t> (chIdx)].data();
                    for (int i = 0; i < numFrames; ++i)
                        dst[i] = src[i * bCh + c];
                }
            }
        }
        for (; chIdx < self->inCh; ++chIdx)
            std::memset (self->inScratch[static_cast<size_t> (chIdx)].data(), 0, static_cast<size_t> (numFrames) * sizeof (float));

        for (int c = 0; c < self->outCh; ++c)
            std::memset (self->outScratch[static_cast<size_t> (c)].data(), 0, static_cast<size_t> (numFrames) * sizeof (float));

        self->callback->audioProcess (self->inPtrs.data(), self->inCh, self->outPtrs.data(), self->outCh, numFrames);

        // Interleave outputs
        int outIdx = 0;
        if (outData)
        {
            for (UInt32 b = 0; b < outData->mNumberBuffers && outIdx < self->outCh; ++b)
            {
                auto& buf = outData->mBuffers[b];
                auto* dst = static_cast<float*> (buf.mData);
                const int bCh = static_cast<int> (buf.mNumberChannels);
                if (! dst) continue;
                for (int c = 0; c < bCh && outIdx < self->outCh; ++c, ++outIdx)
                {
                    const float* src = self->outScratch[static_cast<size_t> (outIdx)].data();
                    for (int i = 0; i < numFrames; ++i)
                        dst[i * bCh + c] = src[i];
                }
            }
        }
        return noErr;
    }
};

AudioDevice::AudioDevice() : impl (std::make_unique<Impl>()) {}
AudioDevice::~AudioDevice() { close(); }

std::string AudioDevice::open (std::string_view outputDeviceId, std::string_view,
                               double sampleRate, int bufferSize, AudioCallback* callback)
{
    close();

    AudioDeviceID target = defaultDevice (kAudioHardwarePropertyDefaultOutputDevice);
    if (! outputDeviceId.empty())
    {
        AudioObjectPropertyAddress addr { kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        UInt32 size = 0;
        if (AudioObjectGetPropertyDataSize (kAudioObjectSystemObject, &addr, 0, nullptr, &size) == noErr && size > 0)
        {
            std::vector<AudioDeviceID> ids (size / sizeof (AudioDeviceID));
            if (AudioObjectGetPropertyData (kAudioObjectSystemObject, &addr, 0, nullptr, &size, ids.data()) == noErr)
            {
                for (AudioDeviceID id : ids)
                    if (deviceUid (id) == outputDeviceId || deviceName (id) == outputDeviceId)
                    {
                        target = id;
                        break;
                    }
            }
        }
    }

    if (target == kAudioObjectUnknown)
        return "No CoreAudio output device available.";

    if (sampleRate > 0.0)
    {
        AudioObjectPropertyAddress srAddr { kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        Float64 sr = sampleRate;
        AudioObjectSetPropertyData (target, &srAddr, 0, nullptr, sizeof (sr), &sr);
    }

    if (bufferSize > 0)
    {
        AudioObjectPropertyAddress bsAddr { kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        UInt32 bs = static_cast<UInt32> (bufferSize);
        AudioObjectSetPropertyData (target, &bsAddr, 0, nullptr, sizeof (bs), &bs);
    }

    Float64 actualSr = 48000.0;
    UInt32 sz = sizeof (actualSr);
    AudioObjectPropertyAddress srAddr { kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    AudioObjectGetPropertyData (target, &srAddr, 0, nullptr, &sz, &actualSr);

    UInt32 actualBs = 512;
    sz = sizeof (actualBs);
    AudioObjectPropertyAddress bsAddr { kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    AudioObjectGetPropertyData (target, &bsAddr, 0, nullptr, &sz, &actualBs);

    impl->devId = target;
    impl->sampleRate = actualSr;
    impl->bufferSize = static_cast<int> (actualBs);
    impl->inCh  = countDeviceChannels (target, kAudioObjectPropertyScopeInput);
    impl->outCh = countDeviceChannels (target, kAudioObjectPropertyScopeOutput);
    impl->inLatency  = impl->inCh  > 0 ? queryDeviceLatency (target, kAudioObjectPropertyScopeInput, impl->bufferSize) : 0;
    impl->outLatency = impl->outCh > 0 ? queryDeviceLatency (target, kAudioObjectPropertyScopeOutput, impl->bufferSize) : 0;
    impl->callback = callback;

    const size_t maxFrames = static_cast<size_t> (max (4096, impl->bufferSize * 4));
    impl->inScratch.assign (static_cast<size_t> (impl->inCh), std::vector<float> (maxFrames, 0.0f));
    impl->outScratch.assign (static_cast<size_t> (impl->outCh), std::vector<float> (maxFrames, 0.0f));
    impl->inPtrs.resize (static_cast<size_t> (impl->inCh));
    impl->outPtrs.resize (static_cast<size_t> (impl->outCh));
    for (int i = 0; i < impl->inCh; ++i)  impl->inPtrs[static_cast<size_t> (i)]  = impl->inScratch[static_cast<size_t> (i)].data();
    for (int i = 0; i < impl->outCh; ++i) impl->outPtrs[static_cast<size_t> (i)] = impl->outScratch[static_cast<size_t> (i)].data();

    if (AudioDeviceCreateIOProcID (target, &Impl::ioProc, impl.get(), &impl->ioProcId) != noErr)
    {
        impl->devId = kAudioObjectUnknown;
        return "Failed to register CoreAudio IOProc.";
    }

    if (callback)
        callback->audioAboutToStart (impl->sampleRate, impl->bufferSize, impl->inCh, impl->outCh);

    impl->running.store (true);
    if (AudioDeviceStart (target, impl->ioProcId) != noErr)
    {
        impl->running.store (false);
        AudioDeviceDestroyIOProcID (target, impl->ioProcId);
        impl->ioProcId = nullptr;
        impl->devId = kAudioObjectUnknown;
        return "Failed to start CoreAudio device.";
    }

    return {};
}

void AudioDevice::close()
{
    if (impl->devId != kAudioObjectUnknown && impl->ioProcId != nullptr)
    {
        impl->running.store (false);
        AudioDeviceStop (impl->devId, impl->ioProcId);
        AudioDeviceDestroyIOProcID (impl->devId, impl->ioProcId);
        impl->ioProcId = nullptr;
        impl->devId = kAudioObjectUnknown;
        if (impl->callback)
            impl->callback->audioStopped();
    }
    impl->callback = nullptr;
}

bool AudioDevice::isOpen() const noexcept              { return impl->running.load(); }
double AudioDevice::currentSampleRate() const noexcept { return impl->sampleRate; }
int AudioDevice::currentBufferSize() const noexcept    { return impl->bufferSize; }
int AudioDevice::activeInputChannels() const noexcept  { return impl->inCh; }
int AudioDevice::activeOutputChannels() const noexcept { return impl->outCh; }
int AudioDevice::inputLatencySamples() const noexcept  { return impl->inLatency; }
int AudioDevice::outputLatencySamples() const noexcept { return impl->outLatency; }
}
