#include "tq/AudioGraph.h"
#include "tq/Events.h"

#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <CoreAudioKit/CoreAudioKit.h>
#import <CoreFoundation/CoreFoundation.h>
#import <UIKit/UIKit.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace tq
{
namespace
{
    std::string nsToStd (NSString* s)
    {
        return s ? std::string ([s UTF8String]) : std::string();
    }

    class AuV3Parameter final : public AudioParameter
    {
    public:
        AuV3Parameter (AUParameter* p)
            : AudioParameter (std::to_string (p.address),
                              nsToStd (p.displayName.length > 0 ? p.displayName : p.identifier),
                              p.minValue,
                              p.maxValue > p.minValue ? p.maxValue : p.minValue + 1.0f,
                              p.value),
              auParam (p)
        {
            AudioParameter::setNormalized (range.convertTo0to1 (p.value));
        }

        [[nodiscard]] float getNormalized() const noexcept override
        {
            if (auParam != nil)
                return range.convertTo0to1 (auParam.value);
            return AudioParameter::getNormalized();
        }

        void setNormalized (float norm) noexcept override
        {
            const float clamped = clamp (0.0f, 1.0f, norm);
            AudioParameter::setNormalized (clamped);
            if (auParam != nil)
                auParam.value = range.convertFrom0to1 (clamped);
        }

        void syncFromParam() noexcept
        {
            if (auParam != nil)
                AudioParameter::setNormalized (range.convertTo0to1 (auParam.value));
        }

        [[nodiscard]] AUParameterAddress address() const noexcept
        {
            return auParam != nil ? auParam.address : 0;
        }

    private:
        AUParameter* auParam = nil;
    };

    struct AuV3EditorHandle
    {
        UIViewController* pluginVC = nil;
        UIView* container = nil;
    };

    class AuV3PluginProcessor final : public AudioProcessor
    {
    public:
        AuPluginInfo info;
        AUAudioUnit* au = nil;
        AURenderBlock renderBlock = nil;
        AUScheduleMIDIEventBlock midiBlock = nil;
        AUParameterObserverToken observerToken = nullptr;
        bool initialized = false;
        double currentRate = 48000.0;
        int currentMaxBlock = 512;
        int inChannels = 2;
        int outChannels = 2;

        // Pre-allocated RT render buffers (zero allocations in processBlock).
        AudioBuffer<float> inputScratch;
        AudioBuffer<float> outputScratch;
        std::vector<uint8_t> outAblMem;
        int64_t sampleTime = 0;

        std::function<void (int, int)> resizeCallback;
        AuV3EditorHandle* activeEditor = nullptr;

        ~AuV3PluginProcessor() override
        {
            destroyNativeEditorView (activeEditor);
            @autoreleasepool
            {
                if (au != nil)
                {
                    if (observerToken != nullptr && au.parameterTree != nil)
                        [au.parameterTree removeParameterObserver:observerToken];
                    observerToken = nullptr;
                    au.musicalContextBlock = nil;
                    au.transportStateBlock = nil;
                    if (initialized)
                        [au deallocateRenderResources];
                    au = nil;
                }
            }
        }

        std::string getName() const override               { return info.name; }
        int getNumInputChannels() const noexcept override  { return inChannels; }
        int getNumOutputChannels() const noexcept override { return outChannels; }
        bool acceptsMidi() const noexcept override
        {
            return info.componentType == kAudioUnitType_MusicDevice
                || info.componentType == kAudioUnitType_MusicEffect
                || info.componentType == kAudioUnitType_MIDIProcessor;
        }
        bool producesMidi() const noexcept override
        {
            return info.componentType == kAudioUnitType_MIDIProcessor;
        }
        bool isMidiEffect() const noexcept override
        {
            return info.componentType == kAudioUnitType_MIDIProcessor;
        }

        void prepareToPlay (double sampleRate, int maxBlockSize) override
        {
            currentRate = sampleRate > 8000.0 ? sampleRate : 48000.0;
            currentMaxBlock = clamp (64, 4096, maxBlockSize > 0 ? maxBlockSize : 512);

            @autoreleasepool
            {
                if (au == nil) return;
                if (initialized)
                {
                    [au deallocateRenderResources];
                    initialized = false;
                }

                au.maximumFramesToRender = static_cast<AUAudioFrameCount> (currentMaxBlock);

                AVAudioFormat* outFmt = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:currentRate
                                                                                       channels:static_cast<AVAudioChannelCount> (max (1, outChannels))];
                if (au.outputBusses.count > 0 && outFmt != nil)
                    (void) [au.outputBusses[0] setFormat:outFmt error:nil];

                if (inChannels > 0 && au.inputBusses.count > 0)
                {
                    AVAudioFormat* inFmt = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:currentRate
                                                                                          channels:static_cast<AVAudioChannelCount> (inChannels)];
                    if (inFmt != nil)
                        (void) [au.inputBusses[0] setFormat:inFmt error:nil];
                }

                // Wire musical context & transport blocks so tempo-synced AUv3s lock to Torqwave's session.
                AuV3PluginProcessor* rawSelf = this;
                au.musicalContextBlock = ^BOOL (double* currentTempo,
                                                double* timeSignatureNumerator,
                                                NSInteger* timeSignatureDenominator,
                                                double* currentBeatPosition,
                                                NSInteger* sampleOffsetToNextBeat,
                                                double* currentMeasureDownbeatPosition)
                {
                    const auto& ph = rawSelf->playHead;
                    if (currentTempo) *currentTempo = ph.bpm > 0.0 ? ph.bpm : 120.0;
                    if (timeSignatureNumerator) *timeSignatureNumerator = static_cast<double> (ph.timeSigNumerator > 0 ? ph.timeSigNumerator : 4);
                    if (timeSignatureDenominator) *timeSignatureDenominator = ph.timeSigDenominator > 0 ? ph.timeSigDenominator : 4;
                    if (currentBeatPosition) *currentBeatPosition = ph.ppqPosition;
                    if (sampleOffsetToNextBeat) *sampleOffsetToNextBeat = 0;
                    if (currentMeasureDownbeatPosition)
                        *currentMeasureDownbeatPosition = ph.hasBarPosition ? ph.barPositionMusic : 0.0;
                    return YES;
                };

                au.transportStateBlock = ^BOOL (AUHostTransportStateFlags* transportStateFlags,
                                                double* currentSamplePosition,
                                                double* cycleStartBeatPosition,
                                                double* cycleEndBeatPosition)
                {
                    const auto& ph = rawSelf->playHead;
                    if (transportStateFlags)
                    {
                        AUHostTransportStateFlags flags = 0;
                        if (ph.isPlaying) flags |= AUHostTransportStateMoving;
                        if (ph.isLooping) flags |= AUHostTransportStateCycling;
                        *transportStateFlags = flags;
                    }
                    if (currentSamplePosition) *currentSamplePosition = static_cast<double> (ph.samplePosition);
                    if (cycleStartBeatPosition) *cycleStartBeatPosition = ph.hasCyclePoints ? ph.cycleStartMusic : 0.0;
                    if (cycleEndBeatPosition)   *cycleEndBeatPosition   = ph.hasCyclePoints ? ph.cycleEndMusic : 0.0;
                    return YES;
                };

                NSError* err = nil;
                if (! [au allocateRenderResourcesAndReturnError:&err])
                    return;

                renderBlock = au.renderBlock;
                midiBlock = au.scheduleMIDIEventBlock;
                initialized = (renderBlock != nil);

                inputScratch.setSize (max (1, inChannels), currentMaxBlock);
                outputScratch.setSize (max (1, outChannels), currentMaxBlock);
                outAblMem.resize (offsetof (AudioBufferList, mBuffers) + sizeof (::AudioBuffer) * static_cast<size_t> (max (1, outChannels)));

                setLatencySamples (static_cast<int> (std::llround (au.latency * currentRate)));
            }
        }

        void releaseResources() override
        {
            @autoreleasepool
            {
                if (au != nil && initialized)
                    [au deallocateRenderResources];
                initialized = false;
                renderBlock = nil;
                midiBlock = nil;
            }
        }

        void reset() override
        {
            @autoreleasepool
            {
                if (au != nil)
                    [au reset];
            }
            sampleTime = 0;
            outputScratch.clear();
        }

        void processBlock (AudioBuffer<float>& audio, MidiBuffer& midi) override
        {
            if (! initialized || renderBlock == nil || audio.getNumSamples() <= 0)
                return;

            const int numFrames = min (audio.getNumSamples(), currentMaxBlock);
            if (midiBlock != nil)
            {
                for (const auto& ev : midi)
                {
                    const uint8_t* raw = ev.message.getRawData();
                    const int sz = ev.message.getRawDataSize();
                    if (raw != nullptr && sz > 0)
                        midiBlock (sampleTime + max (0, ev.samplePosition), 0, sz, raw);
                }
            }

            if (inChannels > 0)
            {
                const int copyIn = min (inChannels, audio.getNumChannels());
                for (int c = 0; c < copyIn; ++c)
                    inputScratch.copyFrom (c, 0, audio.getReadPointer (c), numFrames);
                for (int c = copyIn; c < inChannels; ++c)
                    std::memset (inputScratch.getWritePointer (c), 0, static_cast<size_t> (numFrames) * sizeof (float));
            }

            const int chOut = max (1, outChannels);
            auto* outAbl = reinterpret_cast<AudioBufferList*> (outAblMem.data());
            outAbl->mNumberBuffers = static_cast<UInt32> (chOut);
            for (int c = 0; c < chOut; ++c)
            {
                outAbl->mBuffers[c].mNumberChannels = 1;
                outAbl->mBuffers[c].mDataByteSize   = static_cast<UInt32> (numFrames) * sizeof (float);
                outAbl->mBuffers[c].mData           = outputScratch.getWritePointer (c);
                std::memset (outputScratch.getWritePointer (c), 0, static_cast<size_t> (numFrames) * sizeof (float));
            }

            AudioTimeStamp ts {};
            ts.mFlags = kAudioTimeStampSampleTimeValid;
            ts.mSampleTime = static_cast<Float64> (sampleTime);
            sampleTime += numFrames;
            playHead.samplePosition += numFrames;

            AudioBuffer<float>* inBufPtr = &inputScratch;
            const int inCh = inChannels;
            AURenderPullInputBlock pullBlock = nil;
            if (inCh > 0)
            {
                pullBlock = ^AUAudioUnitStatus (
                    AudioUnitRenderActionFlags* /*flags*/,
                    const AudioTimeStamp* /*timestamp*/,
                    AUAudioFrameCount frameCount,
                    NSInteger /*inputBusNumber*/,
                    AudioBufferList* inputData)
                {
                    if (! inputData) return noErr;
                    const int n = min (static_cast<int> (frameCount), inBufPtr->getNumSamples());
                    for (UInt32 b = 0; b < inputData->mNumberBuffers; ++b)
                    {
                        if (inputData->mBuffers[b].mData == nullptr) continue;
                        if (static_cast<int> (b) < inCh)
                            std::memcpy (inputData->mBuffers[b].mData, inBufPtr->getReadPointer (static_cast<int> (b)),
                                         static_cast<size_t> (n) * sizeof (float));
                        else
                            std::memset (inputData->mBuffers[b].mData, 0, inputData->mBuffers[b].mDataByteSize);
                    }
                    return noErr;
                };
            }

            AudioUnitRenderActionFlags flags = 0;
            if (renderBlock (&flags, &ts, static_cast<AUAudioFrameCount> (numFrames), 0, outAbl, pullBlock) == noErr)
            {
                const int copyOut = min (audio.getNumChannels(), chOut);
                for (int c = 0; c < copyOut; ++c)
                    audio.copyFrom (c, 0, outputScratch.getReadPointer (c), numFrames);
            }
        }

        std::vector<uint8_t> getState() const override
        {
            @autoreleasepool
            {
                if (au == nil) return {};
                NSDictionary<NSString*, id>* state = au.fullStateForDocument != nil ? au.fullStateForDocument : au.fullState;
                if (state == nil) return {};
                NSError* err = nil;
                NSData* data = [NSPropertyListSerialization dataWithPropertyList:state
                                                                          format:NSPropertyListXMLFormat_v1_0
                                                                         options:0
                                                                           error:&err];
                if (data == nil || data.length == 0) return {};
                const auto* bytes = static_cast<const uint8_t*> (data.bytes);
                return std::vector<uint8_t> (bytes, bytes + data.length);
            }
        }

        bool setState (std::span<const uint8_t> blob) override
        {
            if (blob.empty()) return false;
            @autoreleasepool
            {
                if (au == nil) return false;
                NSData* data = [NSData dataWithBytes:blob.data() length:blob.size()];
                NSError* err = nil;
                id plist = [NSPropertyListSerialization propertyListWithData:data
                                                                     options:NSPropertyListImmutable
                                                                      format:nullptr
                                                                       error:&err];
                if (! [plist isKindOfClass:[NSDictionary class]])
                    return false;
                au.fullState = static_cast<NSDictionary<NSString*, id>*> (plist);
                for (const auto& p : parameters())
                    if (auto* ap = dynamic_cast<AuV3Parameter*> (p.get()))
                        ap->syncFromParam();
                return true;
            }
        }

        bool hasNativeEditor() const noexcept override
        {
            return au != nil;
        }

        void* createNativeEditorView (void* parentNativeView, int& widthOut, int& heightOut) override
        {
            if (au == nil || parentNativeView == nullptr)
                return nullptr;

            @autoreleasepool
            {
                UIView* parent = (__bridge UIView*) parentNativeView;
                auto* handle = new AuV3EditorHandle();
                handle->container = parent;
                activeEditor = handle;

                widthOut = 640;
                heightOut = 420;

                // Request the AUv3's UIViewController asynchronously and mount it into the container UIView.
                AuV3PluginProcessor* rawSelf = this;
                [au requestViewControllerWithCompletionHandler:^(UIViewController* vc) {
                    dispatch_async (dispatch_get_main_queue(), ^{
                        if (rawSelf->activeEditor != handle || vc == nil || handle->container == nil)
                            return;

                        handle->pluginVC = vc;
                        UIView* v = vc.view;
                        if (v != nil)
                        {
                            const CGSize pref = vc.preferredContentSize;
                            const int w = pref.width >= 160.0 ? static_cast<int> (std::lround (pref.width)) : 640;
                            const int h = pref.height >= 120.0 ? static_cast<int> (std::lround (pref.height)) : 420;
                            v.frame = handle->container.bounds;
                            v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
                            [handle->container addSubview:v];
                            if (rawSelf->resizeCallback)
                                rawSelf->resizeCallback (w, h);
                        }
                    });
                }];
                return handle;
            }
        }

        void resizeNativeEditorView (int width, int height) override
        {
            @autoreleasepool
            {
                if (activeEditor && activeEditor->pluginVC && activeEditor->pluginVC.view)
                    activeEditor->pluginVC.view.frame = CGRectMake (0, 0, max (1, width), max (1, height));
            }
        }

        void setNativeEditorResizeCallback (std::function<void (int, int)> cb) override
        {
            resizeCallback = std::move (cb);
        }

        void destroyNativeEditorView (void* view) override
        {
            auto* handle = static_cast<AuV3EditorHandle*> (view);
            if (! handle) return;
            if (activeEditor == handle) activeEditor = nullptr;
            @autoreleasepool
            {
                if (handle->pluginVC != nil)
                {
                    if (handle->pluginVC.view.superview != nil)
                        [handle->pluginVC.view removeFromSuperview];
                    handle->pluginVC = nil;
                }
                handle->container = nil;
            }
            delete handle;
        }

        void loadParameters()
        {
            @autoreleasepool
            {
                if (au == nil || au.parameterTree == nil) return;
                NSArray<AUParameter*>* all = au.parameterTree.allParameters;
                for (AUParameter* p in all)
                    addParameter (std::make_unique<AuV3Parameter> (p));

                AuV3PluginProcessor* rawSelf = this;
                observerToken = [au.parameterTree tokenByAddingParameterObserver:^(AUParameterAddress address, AUValue value) {
                    for (size_t i = 0; i < rawSelf->params.size(); ++i)
                    {
                        if (auto* ap = dynamic_cast<AuV3Parameter*> (rawSelf->params[i].get()); ap && ap->address() == address)
                        {
                            ap->syncFromParam();
                            if (rawSelf->onParameterValueChanged)
                                rawSelf->onParameterValueChanged (static_cast<int> (i), ap->getNormalized());
                            (void) value;
                            break;
                        }
                    }
                }];
            }
        }
    };
}

std::vector<AuPluginInfo> enumerateAudioUnits()
{
    std::vector<AuPluginInfo> result;
    @autoreleasepool
    {
        AVAudioUnitComponentManager* mgr = [AVAudioUnitComponentManager sharedAudioUnitComponentManager];
        const uint32_t types[] = { kAudioUnitType_Effect, kAudioUnitType_MusicEffect,
                                   kAudioUnitType_MusicDevice, kAudioUnitType_MIDIProcessor };

        for (uint32_t t : types)
        {
            AudioComponentDescription desc {};
            desc.componentType = t;
            NSArray<AVAudioUnitComponent*>* comps = [mgr componentsMatchingDescription:desc];
            for (AVAudioUnitComponent* c in comps)
            {
                const AudioComponentDescription actual = c.audioComponentDescription;
                AuPluginInfo info;
                info.componentType         = actual.componentType;
                info.componentSubType      = actual.componentSubType;
                info.componentManufacturer = actual.componentManufacturer;
                info.name                  = nsToStd (c.name);
                info.manufacturer          = nsToStd (c.manufacturerName);
                result.push_back (std::move (info));
            }
        }
    }
    return result;
}

std::unique_ptr<AudioProcessor> instantiateAudioUnit (const AuPluginInfo& info,
                                                      double sampleRate,
                                                      int maxBlockSize,
                                                      std::string* errorOut)
{
    std::unique_ptr<AudioProcessor> result;
    std::string errMsg;
    dispatch_semaphore_t sem = dispatch_semaphore_create (0);

    @autoreleasepool
    {
        AudioComponentDescription desc {};
        desc.componentType         = info.componentType;
        desc.componentSubType      = info.componentSubType;
        desc.componentManufacturer = info.componentManufacturer;

        __block AUAudioUnit* createdAu = nil;
        __block NSError* createdErr = nil;

        [AUAudioUnit instantiateWithComponentDescription:desc
                                                 options:kAudioComponentInstantiation_LoadOutOfProcess
                                       completionHandler:^(AUAudioUnit* audioUnit, NSError* error) {
            createdAu = audioUnit;
            createdErr = error;
            dispatch_semaphore_signal (sem);
        }];

        const long waitRes = dispatch_semaphore_wait (sem, dispatch_time (DISPATCH_TIME_NOW, 8 * NSEC_PER_SEC));
        if (waitRes != 0 || createdAu == nil)
        {
            errMsg = createdErr ? nsToStd (createdErr.localizedDescription) : "AUv3 instantiation timed out";
            if (errorOut) *errorOut = errMsg;
            return nullptr;
        }

        auto proc = std::make_unique<AuV3PluginProcessor>();
        proc->info = info;
        proc->au = createdAu;
        proc->inChannels = (info.componentType == kAudioUnitType_MusicDevice) ? 0 : 2;
        proc->outChannels = 2;
        proc->prepareToPlay (sampleRate, maxBlockSize);
        if (! proc->initialized)
        {
            if (errorOut) *errorOut = "AUv3 allocateRenderResources failed";
            return nullptr;
        }
        proc->loadParameters();
        result = std::move (proc);
    }
    return result;
}

void instantiateAudioUnitAsync (const AuPluginInfo& info,
                                double sampleRate,
                                int maxBlockSize,
                                std::function<void (std::unique_ptr<AudioProcessor>, std::string)> callback)
{
    if (! callback) return;
    @autoreleasepool
    {
        AudioComponentDescription desc {};
        desc.componentType         = info.componentType;
        desc.componentSubType      = info.componentSubType;
        desc.componentManufacturer = info.componentManufacturer;

        auto sharedCb = std::make_shared<std::function<void (std::unique_ptr<AudioProcessor>, std::string)>> (std::move (callback));
        [AUAudioUnit instantiateWithComponentDescription:desc
                                                 options:kAudioComponentInstantiation_LoadOutOfProcess
                                       completionHandler:^(AUAudioUnit* audioUnit, NSError* error) {
            std::string errStr = error ? nsToStd (error.localizedDescription) : std::string();
            MessageLoop::instance().callAsync ([info, sampleRate, maxBlockSize, audioUnit, errStr, sharedCb] () mutable {
                if (audioUnit == nil)
                {
                    (*sharedCb) (nullptr, errStr.empty() ? "AUv3 instantiate failed" : errStr);
                    return;
                }
                auto proc = std::make_unique<AuV3PluginProcessor>();
                proc->info = info;
                proc->au = audioUnit;
                proc->inChannels = (info.componentType == kAudioUnitType_MusicDevice) ? 0 : 2;
                proc->outChannels = 2;
                proc->prepareToPlay (sampleRate, maxBlockSize);
                if (! proc->initialized)
                {
                    (*sharedCb) (nullptr, "AUv3 allocateRenderResources failed");
                    return;
                }
                proc->loadParameters();
                (*sharedCb) (std::move (proc), {});
            });
        }];
    }
}
}
