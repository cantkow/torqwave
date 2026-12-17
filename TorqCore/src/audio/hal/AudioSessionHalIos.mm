#include "tq/AudioDevices.h"
#include "tq/Math.h"

#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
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

    bool queryUnitRunning (AudioUnit unit) noexcept
    {
        if (! unit)
            return false;
        UInt32 isRunning = 0;
        UInt32 propSize = sizeof (isRunning);
        const OSStatus err = AudioUnitGetProperty (unit,
                                                   kAudioOutputUnitProperty_IsRunning,
                                                   kAudioUnitScope_Global,
                                                   0,
                                                   &isRunning,
                                                   &propSize);
        return err == noErr && isRunning != 0;
    }
}

struct AudioDevice::Impl
{
    std::recursive_mutex lifecycleMutex;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);

    AudioUnit remoteIo = nullptr;
    AudioCallback* callback = nullptr;

    std::atomic<bool> openFlag { false };
    std::atomic<bool> runningFlag { false };
    std::atomic<bool> interruptedFlag { false };
    std::atomic<bool> mediaResetFlag { false };
    std::atomic<uint64_t> renderCount { 0 };
    std::atomic<uint64_t> recoveryEpoch { 0 };

    std::string requestedInputId;
    double requestedSampleRate = 48000.0;
    int requestedBufferSize = 256;

    double sampleRate = 48000.0;
    int bufferSize = 256;
    int inChannels = 0;
    int outChannels = 2;
    std::atomic<int> inLatencySamples { 0 };
    std::atomic<int> outLatencySamples { 0 };
    std::string lastOutputPortName;

    // Pre-allocated audio-thread buffers (zero RT allocations inside render callback).
    std::vector<std::vector<float>> inputBuffers;
    std::vector<std::vector<float>> outputBuffers;
    std::vector<const float*> inputPtrs;
    std::vector<float*> outputPtrs;
    std::vector<uint8_t> inputAblMem;

    NSMutableArray<id>* observers = nil;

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

        self->renderCount.fetch_add (1, std::memory_order_relaxed);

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

    void disposeRemoteIoLocked()
    {
        runningFlag.store (false, std::memory_order_release);
        if (remoteIo != nullptr)
        {
            AudioOutputUnitStop (remoteIo);
            AudioUnitUninitialize (remoteIo);
            AudioComponentInstanceDispose (remoteIo);
            remoteIo = nullptr;
        }
    }

    void removeObserversLocked()
    {
        @autoreleasepool
        {
            if (observers != nil)
            {
                NSNotificationCenter* nc = [NSNotificationCenter defaultCenter];
                for (id obs in observers)
                    [nc removeObserver:obs];
                [observers removeAllObjects];
                observers = nil;
            }
        }
    }

    std::string configureSessionLocked (bool forceCategory, bool& hasInputOut)
    {
        AVAudioSession* session = [AVAudioSession sharedInstance];
        NSError* nsErr = nil;

        AVAudioSessionCategoryOptions opts = AVAudioSessionCategoryOptionDefaultToSpeaker
                                           | AVAudioSessionCategoryOptionAllowBluetoothA2DP
                                           | AVAudioSessionCategoryOptionAllowAirPlay;
        const bool alreadyConfigured = ! forceCategory
                                       && [session.category isEqualToString:AVAudioSessionCategoryPlayAndRecord]
                                       && [session.mode isEqualToString:AVAudioSessionModeMeasurement]
                                       && ((session.categoryOptions & opts) == opts);
        BOOL catOk = alreadyConfigured;
        if (! alreadyConfigured)
        {
            catOk = [session setCategory:AVAudioSessionCategoryPlayAndRecord
                                    mode:AVAudioSessionModeMeasurement
                                 options:opts
                                   error:&nsErr];
        }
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

        const double reqRate = requestedSampleRate > 8000.0 ? requestedSampleRate : 48000.0;
        const int reqBuf = clamp (32, 2048, requestedBufferSize > 0 ? requestedBufferSize : 256);

        (void) [session setPreferredSampleRate:reqRate error:nil];
        (void) [session setPreferredIOBufferDuration:(static_cast<double> (reqBuf) / reqRate) error:nil];

        if (! requestedInputId.empty() && hasInput)
        {
            NSString* wantUid = [NSString stringWithUTF8String:requestedInputId.c_str()];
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

        hasInputOut = hasInput;
        return {};
    }

    std::string buildAndStartRemoteIoLocked (bool hasInput, bool notifyAboutToStart)
    {
        disposeRemoteIoLocked();

        AVAudioSession* session = [AVAudioSession sharedInstance];
        const double reqRate = requestedSampleRate > 8000.0 ? requestedSampleRate : 48000.0;
        const int reqBuf = clamp (32, 2048, requestedBufferSize > 0 ? requestedBufferSize : 256);
        const double actualRate = session.sampleRate > 8000.0 ? session.sampleRate : reqRate;
        const int actualBuf = clamp (32, kMaxIosBlockFrames,
                                     static_cast<int> (std::lround (session.IOBufferDuration * actualRate)));
        const int outCh = clamp (2, 16, static_cast<int> (max<NSInteger> (2, session.outputNumberOfChannels)));
        const int inCh  = hasInput ? clamp (0, 16, static_cast<int> (session.inputNumberOfChannels)) : 0;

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

        const bool formatChanged = std::abs (actualRate - sampleRate) > 1.0
                                   || (actualBuf > 0 ? actualBuf : reqBuf) != bufferSize
                                   || outCh != outChannels
                                   || finalInCh != inChannels;

        remoteIo = unit;
        sampleRate = actualRate;
        bufferSize = actualBuf > 0 ? actualBuf : reqBuf;
        outChannels = outCh;
        inChannels = finalInCh;
        outLatencySamples.store (static_cast<int> (std::lround ((session.outputLatency + session.IOBufferDuration) * actualRate)),
                                 std::memory_order_release);
        inLatencySamples.store (static_cast<int> (std::lround ((session.inputLatency + session.IOBufferDuration) * actualRate)),
                                std::memory_order_release);
        if (session.currentRoute.outputs.count > 0 && session.currentRoute.outputs[0].portName != nil)
            lastOutputPortName = nsToStd (session.currentRoute.outputs[0].portName);

        inputBuffers.assign (static_cast<size_t> (finalInCh), std::vector<float> (static_cast<size_t> (kMaxIosBlockFrames), 0.0f));
        outputBuffers.assign (static_cast<size_t> (outCh), std::vector<float> (static_cast<size_t> (kMaxIosBlockFrames), 0.0f));
        inputPtrs.resize (static_cast<size_t> (finalInCh));
        for (int c = 0; c < finalInCh; ++c)
            inputPtrs[static_cast<size_t> (c)] = inputBuffers[static_cast<size_t> (c)].data();
        outputPtrs.resize (static_cast<size_t> (outCh));
        for (int c = 0; c < outCh; ++c)
            outputPtrs[static_cast<size_t> (c)] = outputBuffers[static_cast<size_t> (c)].data();

        if (finalInCh > 0)
            inputAblMem.resize (offsetof (AudioBufferList, mBuffers) + sizeof (::AudioBuffer) * static_cast<size_t> (finalInCh));
        else
            inputAblMem.clear();

        AURenderCallbackStruct cbStruct {};
        cbStruct.inputProc = &Impl::renderProc;
        cbStruct.inputProcRefCon = this;
        err = AudioUnitSetProperty (unit, kAudioUnitProperty_SetRenderCallback,
                                    kAudioUnitScope_Input, 0, &cbStruct, sizeof (cbStruct));
        if (err != noErr)
        {
            remoteIo = nullptr;
            AudioComponentInstanceDispose (unit);
            return "RemoteIO SetRenderCallback failed";
        }

        err = AudioUnitInitialize (unit);
        if (err != noErr)
        {
            remoteIo = nullptr;
            AudioComponentInstanceDispose (unit);
            return "RemoteIO AudioUnitInitialize failed (" + std::to_string (static_cast<int> (err)) + ")";
        }

        if (callback != nullptr && (notifyAboutToStart || formatChanged))
            callback->audioAboutToStart (sampleRate, bufferSize, inChannels, outChannels);

        interruptedFlag.store (false, std::memory_order_release);
        mediaResetFlag.store (false, std::memory_order_release);
        runningFlag.store (true, std::memory_order_release);

        err = AudioOutputUnitStart (unit);
        if (err != noErr)
        {
            disposeRemoteIoLocked();
            return "RemoteIO AudioOutputUnitStart failed (" + std::to_string (static_cast<int> (err)) + ")";
        }

        return {};
    }

    void scheduleRetry (bool forceRecreate, int retriesLeft, int delayMs)
    {
        if (retriesLeft <= 0)
            return;
        auto aliveFlag = alive;
        const uint64_t epoch = recoveryEpoch.load (std::memory_order_relaxed);
        Impl* raw = this;
        dispatch_after (dispatch_time (DISPATCH_TIME_NOW, static_cast<int64_t> (delayMs) * NSEC_PER_MSEC),
                        dispatch_get_main_queue(), ^{
            if (! aliveFlag || ! aliveFlag->load (std::memory_order_acquire))
                return;
            if (raw->recoveryEpoch.load (std::memory_order_relaxed) != epoch)
                return;
            raw->ensureAudioRunning (forceRecreate, retriesLeft - 1, false);
        });
    }

    void scheduleRenderWatchdog()
    {
        // On some iPadOS wakes from deep sleep, kAudioOutputUnitProperty_IsRunning can still report 1
        // even after mediaserverd orphaned the RemoteIO unit. Verify renderProc actually advances;
        // if stalled, dispose and recreate RemoteIO once.
        auto aliveFlag = alive;
        const uint64_t before = renderCount.load (std::memory_order_relaxed);
        const uint64_t epoch = recoveryEpoch.load (std::memory_order_relaxed);
        Impl* raw = this;
        dispatch_after (dispatch_time (DISPATCH_TIME_NOW, 320 * NSEC_PER_MSEC),
                        dispatch_get_main_queue(), ^{
            if (! aliveFlag || ! aliveFlag->load (std::memory_order_acquire))
                return;
            if (raw->recoveryEpoch.load (std::memory_order_relaxed) != epoch)
                return;
            if (! raw->openFlag.load (std::memory_order_acquire)
                || raw->interruptedFlag.load (std::memory_order_acquire))
                return;
            if (raw->renderCount.load (std::memory_order_relaxed) == before)
                raw->ensureAudioRunning (true, 2, false);
        });
    }

    void ensureAudioRunning (bool forceRecreate, int retriesLeft, bool armWatchdog, bool fromRouteChange = false)
    {
        AudioCallback* routeNotifyCb = nullptr;
        @autoreleasepool
        {
            std::lock_guard<std::recursive_mutex> lock (lifecycleMutex);
            if (! openFlag.load (std::memory_order_acquire) || ! callback)
                return;

            const bool needReset = forceRecreate || mediaResetFlag.load (std::memory_order_acquire);
            bool hasInput = false;
            const std::string sessErr = configureSessionLocked (needReset, hasInput);
            if (! sessErr.empty())
            {
                // Transient failure right at wake/lock-screen transition: retry shortly.
                scheduleRetry (true, retriesLeft, 280);
                return;
            }

            AVAudioSession* session = [AVAudioSession sharedInstance];
            const double curRate = session.sampleRate > 8000.0 ? session.sampleRate : sampleRate;
            const int curInBuf = static_cast<int> (std::lround (session.IOBufferDuration * curRate));
            const int prevOutLat = outLatencySamples.load (std::memory_order_relaxed);
            const int prevInLat  = inLatencySamples.load (std::memory_order_relaxed);
            const int newOutLat  = static_cast<int> (std::lround ((session.outputLatency + session.IOBufferDuration) * curRate));
            const int newInLat   = static_cast<int> (std::lround ((session.inputLatency + session.IOBufferDuration) * curRate));
            const int curOutCh = clamp (2, 16, static_cast<int> (max<NSInteger> (2, session.outputNumberOfChannels)));
            const int curInCh = hasInput ? clamp (0, 16, static_cast<int> (session.inputNumberOfChannels)) : 0;
            outLatencySamples.store (newOutLat, std::memory_order_release);
            inLatencySamples.store (newInLat, std::memory_order_release);

            std::string curPortName;
            if (session.currentRoute.outputs.count > 0 && session.currentRoute.outputs[0].portName != nil)
                curPortName = nsToStd (session.currentRoute.outputs[0].portName);
            const bool portChanged = ! curPortName.empty() && curPortName != lastOutputPortName;
            if (! curPortName.empty())
                lastOutputPortName = curPortName;

            const bool formatChanged = std::abs (curRate - sampleRate) > 1.0
                                       || (curInBuf > 0 && std::abs (curInBuf - bufferSize) > 2)
                                       || curOutCh != outChannels
                                       || curInCh != inChannels;
            const bool routeOrLatencyChanged = fromRouteChange || formatChanged || portChanged
                                               || newOutLat != prevOutLat || newInLat != prevInLat;

            bool startedOrRunning = false;
            if (! needReset && ! formatChanged && remoteIo != nullptr)
            {
                if (! queryUnitRunning (remoteIo) || interruptedFlag.load (std::memory_order_acquire) || ! runningFlag.load (std::memory_order_acquire))
                {
                    interruptedFlag.store (false, std::memory_order_release);
                    runningFlag.store (true, std::memory_order_release);
                    const OSStatus err = AudioOutputUnitStart (remoteIo);
                    if (err == noErr && queryUnitRunning (remoteIo))
                    {
                        if (armWatchdog)
                            scheduleRenderWatchdog();
                        startedOrRunning = true;
                    }
                    // Existing RemoteIO refused to restart: fall through and recreate it cleanly.
                }
                else
                {
                    if (armWatchdog)
                        scheduleRenderWatchdog();
                    startedOrRunning = true;
                }
            }

            if (! startedOrRunning)
            {
                const std::string unitErr = buildAndStartRemoteIoLocked (hasInput, false);
                if (! unitErr.empty())
                {
                    scheduleRetry (true, retriesLeft, 300);
                    return;
                }

                if (armWatchdog)
                    scheduleRenderWatchdog();
            }

            if (routeOrLatencyChanged || needReset)
                routeNotifyCb = callback;
        }

        if (routeNotifyCb != nullptr)
            routeNotifyCb->audioRouteChanged();
    }

    void teardown()
    {
        if (alive)
            alive->store (false, std::memory_order_release);
        recoveryEpoch.fetch_add (1, std::memory_order_relaxed);

        AudioCallback* oldCallback = nullptr;
        bool wasOpen = false;
        {
            std::lock_guard<std::recursive_mutex> lock (lifecycleMutex);
            removeObserversLocked();
            disposeRemoteIoLocked();
            wasOpen = openFlag.exchange (false, std::memory_order_acq_rel);
            interruptedFlag.store (false, std::memory_order_release);
            mediaResetFlag.store (false, std::memory_order_release);
            oldCallback = callback;
            callback = nullptr;
            alive = std::make_shared<std::atomic<bool>> (true);
        }

        if (wasOpen && oldCallback != nullptr)
            oldCallback->audioStopped();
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
        std::lock_guard<std::recursive_mutex> lock (impl->lifecycleMutex);
        impl->requestedInputId = std::string (inputDeviceId);
        impl->requestedSampleRate = sampleRate > 8000.0 ? sampleRate : 48000.0;
        impl->requestedBufferSize = clamp (32, 2048, bufferSize > 0 ? bufferSize : 256);
        impl->callback = callback;
        impl->alive = std::make_shared<std::atomic<bool>> (true);
        impl->renderCount.store (0, std::memory_order_relaxed);
        impl->recoveryEpoch.fetch_add (1, std::memory_order_relaxed);

        bool hasInput = false;
        const std::string sessErr = impl->configureSessionLocked (true, hasInput);
        if (! sessErr.empty())
        {
            impl->callback = nullptr;
            return sessErr;
        }

        const std::string unitErr = impl->buildAndStartRemoteIoLocked (hasInput, true);
        if (! unitErr.empty())
        {
            impl->callback = nullptr;
            return unitErr;
        }

        impl->openFlag.store (true, std::memory_order_release);

        // Observe interruptions, mediaserverd resets, route changes, and iPadOS foreground/wake events
        // so audio (including live synths like WaveSynth) recovers reliably after sleep or app switch.
        Impl* rawImpl = impl.get();
        auto aliveFlag = impl->alive;
        AVAudioSession* session = [AVAudioSession sharedInstance];
        NSNotificationCenter* nc = [NSNotificationCenter defaultCenter];
        impl->observers = [NSMutableArray arrayWithCapacity:7];

        auto addObs = [&] (NSNotificationName name, id obj, void (^handler)(NSNotification*)) {
            id obs = [nc addObserverForName:name object:obj queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification* note) {
                if (! aliveFlag || ! aliveFlag->load (std::memory_order_acquire))
                    return;
                handler (note);
            }];
            if (obs) [impl->observers addObject:obs];
        };

        addObs (AVAudioSessionInterruptionNotification, session, ^(NSNotification* note) {
            NSNumber* typeNum = note.userInfo[AVAudioSessionInterruptionTypeKey];
            if (! typeNum) return;
            const auto type = static_cast<AVAudioSessionInterruptionType> (typeNum.unsignedIntegerValue);
            if (type == AVAudioSessionInterruptionTypeBegan)
            {
                std::lock_guard<std::recursive_mutex> g (rawImpl->lifecycleMutex);
                rawImpl->interruptedFlag.store (true, std::memory_order_release);
                rawImpl->runningFlag.store (false, std::memory_order_release);
                if (rawImpl->remoteIo != nullptr)
                    AudioOutputUnitStop (rawImpl->remoteIo);
            }
            else if (type == AVAudioSessionInterruptionTypeEnded)
            {
                rawImpl->recoveryEpoch.fetch_add (1, std::memory_order_relaxed);
                rawImpl->ensureAudioRunning (false, 4, true);
            }
        });

        addObs (AVAudioSessionMediaServicesWereLostNotification, session, ^(NSNotification*) {
            std::lock_guard<std::recursive_mutex> g (rawImpl->lifecycleMutex);
            rawImpl->mediaResetFlag.store (true, std::memory_order_release);
            rawImpl->runningFlag.store (false, std::memory_order_release);
        });

        addObs (AVAudioSessionMediaServicesWereResetNotification, session, ^(NSNotification*) {
            rawImpl->mediaResetFlag.store (true, std::memory_order_release);
            rawImpl->recoveryEpoch.fetch_add (1, std::memory_order_relaxed);
            rawImpl->ensureAudioRunning (true, 4, true);
        });

        addObs (AVAudioSessionRouteChangeNotification, session, ^(NSNotification* note) {
            NSNumber* reasonNum = note.userInfo[AVAudioSessionRouteChangeReasonKey];
            if (reasonNum != nil)
            {
                const auto reason = static_cast<AVAudioSessionRouteChangeReason> (reasonNum.unsignedIntegerValue);
                if (reason == AVAudioSessionRouteChangeReasonCategoryChange
                    || reason == AVAudioSessionRouteChangeReasonRouteConfigurationChange)
                    return;
            }
            rawImpl->recoveryEpoch.fetch_add (1, std::memory_order_relaxed);
            rawImpl->ensureAudioRunning (false, 3, true, true);
        });

        auto onWake = ^(NSNotification*) {
            rawImpl->recoveryEpoch.fetch_add (1, std::memory_order_relaxed);
            rawImpl->ensureAudioRunning (false, 4, true);
        };
        addObs (UISceneDidActivateNotification, nil, onWake);
        addObs (UISceneWillEnterForegroundNotification, nil, onWake);
        addObs (UIApplicationDidBecomeActiveNotification, nil, onWake);
    }

    return {};
}

void AudioDevice::close()                   { impl->teardown(); }
bool AudioDevice::isOpen() const noexcept   { return impl->openFlag.load (std::memory_order_acquire); }
double AudioDevice::currentSampleRate() const noexcept { return impl->sampleRate; }
int AudioDevice::currentBufferSize() const noexcept    { return impl->bufferSize; }
int AudioDevice::activeInputChannels() const noexcept  { return impl->inChannels; }
int AudioDevice::activeOutputChannels() const noexcept { return impl->outChannels; }
int AudioDevice::inputLatencySamples() const noexcept  { return impl->inLatencySamples.load (std::memory_order_acquire); }
int AudioDevice::outputLatencySamples() const noexcept { return impl->outLatencySamples.load (std::memory_order_acquire); }
}
