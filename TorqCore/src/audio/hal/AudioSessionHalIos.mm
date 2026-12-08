#include "tq/AudioDevices.h"
#include "tq/Math.h"

#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <Foundation/Foundation.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

namespace tq
{
namespace
{
    constexpr int kMaxIosBlockFrames = 4096;

    std::string nsToStd (NSString* s)
    {
        return s ? std::string ([s UTF8String]) : std::string();
    }
}

struct AudioDevice::Impl
{
    AudioUnit remoteIo = nullptr;
    AudioCallback* callback = nullptr;

    std::atomic<bool> openFlag { false };
    std::atomic<bool> runningFlag { false };
    double sampleRate = 48000.0;
    int bufferSize = 256;
    int inChannels = 0;
    int outChannels = 2;
    int inLatencySamples = 0;
    int outLatencySamples = 0;

    // Pre-allocated audio-thread buffers (zero RT allocations inside render callback).
    std::vector<std::vector<float>> inputBuffers;
    std::vector<std::vector<float>> outputBuffers;
    std::vector<const float*> inputPtrs;
    std::vector<float*> outputPtrs;
    std::vector<uint8_t> inputAblMem;

    id interruptionObserver = nil;
    id routeChangeObserver = nil;

    static OSStatus renderProc (void* inRefCon,
                                AudioUnitRenderActionFlags* ioActionFlags,
                                const AudioTimeStamp* inTimeStamp,
                                UInt32 /*inBusNumber*/,
                                UInt32 inNumberFrames,
                                AudioBufferList* ioData)
    {
        auto* self = static_cast<Impl*> (inRefCon);
        if (! self || ! ioData)
            return noErr;

        const int frames = static_cast<int> (inNumberFrames);
        if (frames <= 0 || ! self->runningFlag.load (std::memory_order_acquire) || ! self->callback)
        {
            for (UInt32 b = 0; b < ioData->mNumberBuffers; ++b)
                if (ioData->mBuffers[b].mData)
                    std::memset (ioData->mBuffers[b].mData, 0, ioData->mBuffers[b].mDataByteSize);
            return noErr;
        }

        const int safeFrames = min (frames, kMaxIosBlockFrames);
        const int nIn = self->inChannels;
        const int nOut = self->outChannels;

        // Pull live audio input from RemoteIO bus 1 when input is active.
        if (nIn > 0 && self->remoteIo != nullptr && ! self->inputAblMem.empty())
        {
            auto* inAbl = reinterpret_cast<AudioBufferList*> (self->inputAblMem.data());
            inAbl->mNumberBuffers = static_cast<UInt32> (nIn);
            for (int c = 0; c < nIn; ++c)
            {
                inAbl->mBuffers[c].mNumberChannels = 1;
                inAbl->mBuffers[c].mDataByteSize   = static_cast<UInt32> (safeFrames) * sizeof (float);
                inAbl->mBuffers[c].mData           = self->inputBuffers[static_cast<size_t> (c)].data();
            }

            const OSStatus pullErr = AudioUnitRender (self->remoteIo, ioActionFlags, inTimeStamp,
                                                      1, static_cast<UInt32> (safeFrames), inAbl);
            if (pullErr != noErr)
            {
                for (int c = 0; c < nIn; ++c)
                    std::memset (self->inputBuffers[static_cast<size_t> (c)].data(), 0,
                                 static_cast<size_t> (safeFrames) * sizeof (float));
            }
        }

        for (int c = 0; c < nOut; ++c)
            std::memset (self->outputBuffers[static_cast<size_t> (c)].data(), 0,
                         static_cast<size_t> (safeFrames) * sizeof (float));

        self->callback->audioProcess (nIn > 0 ? self->inputPtrs.data() : nullptr, nIn,
                                      nOut > 0 ? self->outputPtrs.data() : nullptr, nOut,
                                      safeFrames);

        // Copy non-interleaved output into RemoteIO's AudioBufferList (non-interleaved or interleaved fallback).
        if (ioData->mNumberBuffers == static_cast<UInt32> (nOut))
        {
            for (int c = 0; c < nOut; ++c)
            {
                auto* dst = static_cast<float*> (ioData->mBuffers[c].mData);
                if (! dst) continue;
                std::memcpy (dst, self->outputBuffers[static_cast<size_t> (c)].data(),
                             static_cast<size_t> (safeFrames) * sizeof (float));
                if (frames > safeFrames)
                    std::memset (dst + safeFrames, 0, static_cast<size_t> (frames - safeFrames) * sizeof (float));
            }
        }
        else if (ioData->mNumberBuffers == 1 && ioData->mBuffers[0].mData != nullptr)
        {
            auto* dst = static_cast<float*> (ioData->mBuffers[0].mData);
            const int dstCh = static_cast<int> (ioData->mBuffers[0].mNumberChannels);
            for (int i = 0; i < safeFrames; ++i)
                for (int c = 0; c < dstCh; ++c)
                    dst[i * dstCh + c] = (c < nOut) ? self->outputBuffers[static_cast<size_t> (c)][static_cast<size_t> (i)] : 0.0f;
            if (frames > safeFrames)
                std::memset (dst + safeFrames * dstCh, 0, static_cast<size_t> ((frames - safeFrames) * dstCh) * sizeof (float));
        }

        return noErr;
    }

    void teardown()
    {
        runningFlag.store (false, std::memory_order_release);

        @autoreleasepool
        {
            NSNotificationCenter* nc = [NSNotificationCenter defaultCenter];
            if (interruptionObserver) { [nc removeObserver:interruptionObserver]; interruptionObserver = nil; }
            if (routeChangeObserver)  { [nc removeObserver:routeChangeObserver];  routeChangeObserver = nil; }
        }

        if (remoteIo != nullptr)
        {
            AudioOutputUnitStop (remoteIo);
            AudioUnitUninitialize (remoteIo);
            AudioComponentInstanceDispose (remoteIo);
            remoteIo = nullptr;
        }

        if (openFlag.exchange (false) && callback != nullptr)
            callback->audioStopped();

        callback = nullptr;
    }
};

AudioDevice::AudioDevice() : impl (std::make_unique<Impl>()) {}
AudioDevice::~AudioDevice() { close(); }

std::vector<AudioDeviceInfo> AudioDevice::enumerateDevices()
{
    std::vector<AudioDeviceInfo> result;
    @autoreleasepool
    {
        AVAudioSession* session = [AVAudioSession sharedInstance];
        AVAudioSessionRouteDescription* route = session.currentRoute;

        NSString* outName = @"iPad Audio";
        NSString* outUid = @"ios-default-audio";
        if (route.outputs.count > 0)
        {
            outName = route.outputs[0].portName ?: outName;
            outUid = route.outputs[0].UID ?: outUid;
        }

        const int maxOut = max (2, static_cast<int> (session.maximumOutputNumberOfChannels));
        const int maxIn  = max (0, static_cast<int> (session.maximumInputNumberOfChannels));

        AudioDeviceInfo primary;
        primary.id = nsToStd (outUid);
        primary.name = nsToStd (outName);
        primary.outputChannels = maxOut;
        primary.inputChannels = maxIn;
        primary.sampleRates = { 44100.0, 48000.0, 88200.0, 96000.0 };
        primary.bufferSizes = { 64, 128, 256, 512, 1024 };
        primary.isDefaultOutput = true;
        primary.isDefaultInput = (maxIn > 0);
        result.push_back (primary);

        // Also surface any additional external USB-C / Bluetooth input ports reported by AVAudioSession.
        for (AVAudioSessionPortDescription* port in session.availableInputs)
        {
            const std::string pid = nsToStd (port.UID);
            if (pid.empty() || pid == primary.id) continue;
            AudioDeviceInfo info;
            info.id = pid;
            info.name = nsToStd (port.portName);
            info.inputChannels = max (1, static_cast<int> (port.channels.count > 0 ? port.channels.count : 2));
            info.outputChannels = 0;
            info.sampleRates = { 44100.0, 48000.0, 96000.0 };
            info.bufferSizes = { 64, 128, 256, 512, 1024 };
            result.push_back (std::move (info));
        }
    }
    return result;
}

std::string AudioDevice::open (std::string_view /*outputDeviceId*/,
                               std::string_view inputDeviceId,
                               double sampleRate,
                               int bufferSize,
                               AudioCallback* callback)
{
    close();

    @autoreleasepool
    {
        AVAudioSession* session = [AVAudioSession sharedInstance];
        NSError* nsErr = nil;

        const bool wantInput = true;
        AVAudioSessionCategoryOptions opts = AVAudioSessionCategoryOptionDefaultToSpeaker
                                           | AVAudioSessionCategoryOptionAllowBluetoothA2DP
                                           | AVAudioSessionCategoryOptionAllowAirPlay;
        BOOL catOk = [session setCategory:AVAudioSessionCategoryPlayAndRecord
                                     mode:AVAudioSessionModeMeasurement
                                  options:opts
                                    error:&nsErr];
        bool hasInput = catOk && session.isInputAvailable;
        if (! catOk)
        {
            nsErr = nil;
            hasInput = false;
            catOk = [session setCategory:AVAudioSessionCategoryPlayback
                                    mode:AVAudioSessionModeDefault
                                 options:0
                                   error:&nsErr];
            if (! catOk)
                return "AVAudioSession setCategory failed: " + nsToStd (nsErr.localizedDescription);
        }

        const double reqRate = sampleRate > 8000.0 ? sampleRate : 48000.0;
        const int reqBuf = clamp (32, 2048, bufferSize > 0 ? bufferSize : 256);

        (void) [session setPreferredSampleRate:reqRate error:nil];
        (void) [session setPreferredIOBufferDuration:(static_cast<double> (reqBuf) / reqRate) error:nil];

        if (! inputDeviceId.empty() && hasInput)
        {
            NSString* wantUid = [NSString stringWithUTF8String:std::string (inputDeviceId).c_str()];
            for (AVAudioSessionPortDescription* port in session.availableInputs)
            {
                if ([port.UID isEqualToString:wantUid])
                {
                    (void) [session setPreferredInput:port error:nil];
                    break;
                }
            }
        }

        if (session.maximumOutputNumberOfChannels > 2)
            (void) [session setPreferredOutputNumberOfChannels:min<NSInteger> (16, session.maximumOutputNumberOfChannels) error:nil];
        if (hasInput && session.maximumInputNumberOfChannels > 2)
            (void) [session setPreferredInputNumberOfChannels:min<NSInteger> (16, session.maximumInputNumberOfChannels) error:nil];

        nsErr = nil;
        if (! [session setActive:YES error:&nsErr])
            return "AVAudioSession setActive failed: " + nsToStd (nsErr.localizedDescription);

        const double actualRate = session.sampleRate > 8000.0 ? session.sampleRate : reqRate;
        const int actualBuf = clamp (32, kMaxIosBlockFrames,
                                     static_cast<int> (std::lround (session.IOBufferDuration * actualRate)));
        const int outCh = clamp (2, 16, static_cast<int> (max<NSInteger> (2, session.outputNumberOfChannels)));
        const int inCh  = (wantInput && hasInput)
                              ? clamp (0, 16, static_cast<int> (session.inputNumberOfChannels))
                              : 0;

        AudioComponentDescription desc {};
        desc.componentType         = kAudioUnitType_Output;
        desc.componentSubType      = kAudioUnitSubType_RemoteIO;
        desc.componentManufacturer = kAudioUnitManufacturer_Apple;

        AudioComponent comp = AudioComponentFindNext (nullptr, &desc);
        if (! comp)
            return "RemoteIO AudioComponent not found";

        AudioUnit unit = nullptr;
        if (AudioComponentInstanceNew (comp, &unit) != noErr || ! unit)
            return "AudioComponentInstanceNew(RemoteIO) failed";

        UInt32 one = 1;
        AudioUnitSetProperty (unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, &one, sizeof (one));
        if (inCh > 0)
            AudioUnitSetProperty (unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, &one, sizeof (one));

        auto makeStreamFormat = [actualRate] (int channels)
        {
            AudioStreamBasicDescription asbd {};
            asbd.mSampleRate       = actualRate;
            asbd.mFormatID         = kAudioFormatLinearPCM;
            asbd.mFormatFlags      = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked | kAudioFormatFlagIsNonInterleaved;
            asbd.mBytesPerPacket   = sizeof (float);
            asbd.mFramesPerPacket  = 1;
            asbd.mBytesPerFrame    = sizeof (float);
            asbd.mChannelsPerFrame = static_cast<UInt32> (channels);
            asbd.mBitsPerChannel   = 32;
            return asbd;
        };

        AudioStreamBasicDescription outFmt = makeStreamFormat (outCh);
        OSStatus err = AudioUnitSetProperty (unit, kAudioUnitProperty_StreamFormat,
                                             kAudioUnitScope_Input, 0, &outFmt, sizeof (outFmt));
        if (err != noErr)
        {
            AudioComponentInstanceDispose (unit);
            return "RemoteIO output StreamFormat failed (" + std::to_string (static_cast<int> (err)) + ")";
        }

        int finalInCh = inCh;
        if (finalInCh > 0)
        {
            AudioStreamBasicDescription inFmt = makeStreamFormat (finalInCh);
            if (AudioUnitSetProperty (unit, kAudioUnitProperty_StreamFormat,
                                      kAudioUnitScope_Output, 1, &inFmt, sizeof (inFmt)) != noErr)
            {
                UInt32 zero = 0;
                AudioUnitSetProperty (unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, &zero, sizeof (zero));
                finalInCh = 0;
            }
        }

        UInt32 maxFrames = static_cast<UInt32> (kMaxIosBlockFrames);
        AudioUnitSetProperty (unit, kAudioUnitProperty_MaximumFramesPerSlice,
                              kAudioUnitScope_Global, 0, &maxFrames, sizeof (maxFrames));

        impl->remoteIo = unit;
        impl->callback = callback;
        impl->sampleRate = actualRate;
        impl->bufferSize = actualBuf > 0 ? actualBuf : reqBuf;
        impl->outChannels = outCh;
        impl->inChannels = finalInCh;
        impl->outLatencySamples = static_cast<int> (std::lround ((session.outputLatency + session.IOBufferDuration) * actualRate));
        impl->inLatencySamples  = static_cast<int> (std::lround ((session.inputLatency + session.IOBufferDuration) * actualRate));

        impl->inputBuffers.assign (static_cast<size_t> (finalInCh), std::vector<float> (static_cast<size_t> (kMaxIosBlockFrames), 0.0f));
        impl->outputBuffers.assign (static_cast<size_t> (outCh), std::vector<float> (static_cast<size_t> (kMaxIosBlockFrames), 0.0f));
        impl->inputPtrs.resize (static_cast<size_t> (finalInCh));
        for (int c = 0; c < finalInCh; ++c)
            impl->inputPtrs[static_cast<size_t> (c)] = impl->inputBuffers[static_cast<size_t> (c)].data();
        impl->outputPtrs.resize (static_cast<size_t> (outCh));
        for (int c = 0; c < outCh; ++c)
            impl->outputPtrs[static_cast<size_t> (c)] = impl->outputBuffers[static_cast<size_t> (c)].data();

        if (finalInCh > 0)
            impl->inputAblMem.resize (offsetof (AudioBufferList, mBuffers) + sizeof (::AudioBuffer) * static_cast<size_t> (finalInCh));
        else
            impl->inputAblMem.clear();

        AURenderCallbackStruct cbStruct {};
        cbStruct.inputProc = &Impl::renderProc;
        cbStruct.inputProcRefCon = impl.get();
        err = AudioUnitSetProperty (unit, kAudioUnitProperty_SetRenderCallback,
                                    kAudioUnitScope_Input, 0, &cbStruct, sizeof (cbStruct));
        if (err != noErr)
        {
            impl->remoteIo = nullptr;
            AudioComponentInstanceDispose (unit);
            return "RemoteIO SetRenderCallback failed";
        }

        err = AudioUnitInitialize (unit);
        if (err != noErr)
        {
            impl->remoteIo = nullptr;
            AudioComponentInstanceDispose (unit);
            return "RemoteIO AudioUnitInitialize failed (" + std::to_string (static_cast<int> (err)) + ")";
        }

        if (callback != nullptr)
            callback->audioAboutToStart (impl->sampleRate, impl->bufferSize, impl->inChannels, impl->outChannels);

        impl->openFlag.store (true, std::memory_order_release);
        impl->runningFlag.store (true, std::memory_order_release);

        err = AudioOutputUnitStart (unit);
        if (err != noErr)
        {
            impl->teardown();
            return "RemoteIO AudioOutputUnitStart failed (" + std::to_string (static_cast<int> (err)) + ")";
        }

        // Handle phone calls / Siri interruptions cleanly so playback resumes on return.
        Impl* rawImpl = impl.get();
        NSNotificationCenter* nc = [NSNotificationCenter defaultCenter];
        impl->interruptionObserver = [nc addObserverForName:AVAudioSessionInterruptionNotification
                                                     object:session
                                                      queue:[NSOperationQueue mainQueue]
                                                 usingBlock:^(NSNotification* note) {
            NSNumber* typeNum = note.userInfo[AVAudioSessionInterruptionTypeKey];
            if (! typeNum || ! rawImpl->remoteIo) return;
            const auto type = static_cast<AVAudioSessionInterruptionType> (typeNum.unsignedIntegerValue);
            if (type == AVAudioSessionInterruptionTypeBegan)
            {
                rawImpl->runningFlag.store (false, std::memory_order_release);
                AudioOutputUnitStop (rawImpl->remoteIo);
            }
            else if (type == AVAudioSessionInterruptionTypeEnded)
            {
                (void) [[AVAudioSession sharedInstance] setActive:YES error:nil];
                rawImpl->runningFlag.store (true, std::memory_order_release);
                AudioOutputUnitStart (rawImpl->remoteIo);
            }
        }];

        impl->routeChangeObserver = [nc addObserverForName:AVAudioSessionRouteChangeNotification
                                                    object:session
                                                     queue:[NSOperationQueue mainQueue]
                                                usingBlock:^(NSNotification* /*note*/) {
            AVAudioSession* s = [AVAudioSession sharedInstance];
            rawImpl->outLatencySamples = static_cast<int> (std::lround ((s.outputLatency + s.IOBufferDuration) * rawImpl->sampleRate));
            rawImpl->inLatencySamples  = static_cast<int> (std::lround ((s.inputLatency + s.IOBufferDuration) * rawImpl->sampleRate));
        }];
    }

    return {};
}

void AudioDevice::close()                   { impl->teardown(); }
bool AudioDevice::isOpen() const noexcept   { return impl->openFlag.load (std::memory_order_acquire); }
double AudioDevice::currentSampleRate() const noexcept { return impl->sampleRate; }
int AudioDevice::currentBufferSize() const noexcept    { return impl->bufferSize; }
int AudioDevice::activeInputChannels() const noexcept  { return impl->inChannels; }
int AudioDevice::activeOutputChannels() const noexcept { return impl->outChannels; }
int AudioDevice::inputLatencySamples() const noexcept  { return impl->inLatencySamples; }
int AudioDevice::outputLatencySamples() const noexcept { return impl->outLatencySamples; }
}
