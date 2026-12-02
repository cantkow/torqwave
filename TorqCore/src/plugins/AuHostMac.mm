#include "tq/AudioGraph.h"
#include "tq/Events.h"

#import <AppKit/AppKit.h>
#import <AudioToolbox/AudioToolbox.h>
#import <AudioUnit/AUCocoaUIView.h>
#import <CoreFoundation/CoreFoundation.h>

#include <cstring>
#include <vector>

namespace tq
{
namespace
{
    std::string cfToUtf8 (CFStringRef ref)
    {
        if (! ref) return {};
        const CFIndex len = CFStringGetLength (ref);
        const CFIndex maxBytes = CFStringGetMaximumSizeForEncoding (len, kCFStringEncodingUTF8) + 1;
        std::string out (static_cast<size_t> (maxBytes), '\0');
        if (CFStringGetCString (ref, out.data(), maxBytes, kCFStringEncodingUTF8))
            out.resize (std::strlen (out.c_str()));
        else
            out.clear();
        return out;
    }

    class AuParameter final : public AudioParameter
    {
    public:
        AuParameter (AudioUnit auRef, AudioUnitParameterID pid, std::string idStr,
                     std::string label, float minV, float maxV, float defV)
            : AudioParameter (std::move (idStr), std::move (label), minV, maxV, defV),
              unit (auRef), paramId (pid) {}

        [[nodiscard]] float getNormalized() const noexcept override
        {
            if (unit != nullptr)
            {
                AudioUnitParameterValue val = 0.0f;
                if (AudioUnitGetParameter (unit, paramId, kAudioUnitScope_Global, 0, &val) == noErr)
                    return range.convertTo0to1 (val);
            }
            return AudioParameter::getNormalized();
        }

        void syncFromUnit() noexcept
        {
            if (unit != nullptr)
            {
                AudioUnitParameterValue val = 0.0f;
                if (AudioUnitGetParameter (unit, paramId, kAudioUnitScope_Global, 0, &val) == noErr)
                    AudioParameter::setNormalized (range.convertTo0to1 (val));
            }
        }

        void setNormalized (float norm) noexcept override
        {
            const float clamped = clamp (0.0f, 1.0f, norm);
            AudioParameter::setNormalized (clamped);
            if (unit != nullptr)
            {
                const AudioUnitParameterValue plain = range.convertFrom0to1 (clamped);
                AudioUnitSetParameter (unit, paramId, kAudioUnitScope_Global, 0, plain, 0);
                AudioUnitParameter auParam { unit, paramId, kAudioUnitScope_Global, 0 };
                AUParameterListenerNotify (nullptr, nullptr, &auParam);
            }
        }

        [[nodiscard]] AudioUnitParameterID auParamId() const noexcept { return paramId; }

    private:
        AudioUnit unit = nullptr;
        AudioUnitParameterID paramId = 0;
    };

    class AuPluginProcessor final : public AudioProcessor
    {
    public:
        AuPluginInfo info;
        AudioComponentInstance unit = nullptr;
        AUEventListenerRef eventListener = nullptr;
        bool initialized = false;
        double currentRate = 48000.0;
        int currentMaxBlock = 512;
        int inChannels = 2;
        int outChannels = 2;
        int sidechainChannels = 0;
        int64_t sampleTime = 0;

        const AudioBuffer<float>* renderInput = nullptr;
        MidiBuffer* renderMidiOut = nullptr;
        AudioBuffer<float> outputScratch;
        std::vector<uint8_t> ablMem;
        std::function<void (int, int)> resizeCallback;
        id frameObserver = nil;
        void* activeCocoaView = nullptr;

        ~AuPluginProcessor() override
        {
            destroyNativeEditorView (activeCocoaView);
            if (eventListener != nullptr)
            {
                AUListenerDispose (eventListener);
                eventListener = nullptr;
            }
            if (unit != nullptr)
            {
                if (initialized)
                    AudioUnitUninitialize (unit);
                AudioComponentInstanceDispose (unit);
                unit = nullptr;
            }
        }

        std::string getName() const override { return info.name; }
        int getNumInputChannels() const noexcept override  { return inChannels; }
        int getNumOutputChannels() const noexcept override { return outChannels; }
        int getSidechainInputChannels() const noexcept override { return sidechainChannels; }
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

        static OSStatus midiOutputCallback (void* userData, const AudioTimeStamp*, UInt32, const MIDIPacketList* pktList)
        {
            auto* self = static_cast<AuPluginProcessor*> (userData);
            if (! self || ! self->renderMidiOut || ! pktList) return noErr;
            const MIDIPacket* pkt = &pktList->packet[0];
            for (UInt32 i = 0; i < pktList->numPackets; ++i)
            {
                if (pkt->length > 0 && pkt->length <= 3)
                    self->renderMidiOut->addEvent (MidiMessage (pkt->data, static_cast<int> (pkt->length)), 0);
                pkt = MIDIPacketNext (pkt);
            }
            return noErr;
        }

        static void auEventProc (void* userData, void*, const AudioUnitEvent* event, UInt64, AudioUnitParameterValue value)
        {
            auto* self = static_cast<AuPluginProcessor*> (userData);
            if (! self || ! event) return;
            if (event->mEventType == kAudioUnitEvent_PropertyChange)
            {
                if (event->mArgument.mProperty.mPropertyID == kAudioUnitProperty_Latency && self->unit)
                {
                    Float64 latSec = 0.0;
                    UInt32 latSz = sizeof (latSec);
                    if (AudioUnitGetProperty (self->unit, kAudioUnitProperty_Latency, kAudioUnitScope_Global, 0, &latSec, &latSz) == noErr)
                    {
                        const int newLat = roundToInt (latSec * self->currentRate);
                        self->setLatencySamples (newLat);
                        if (self->onLatencyChanged) self->onLatencyChanged (newLat);
                    }
                }
                return;
            }
            const AudioUnitParameterID pid = event->mArgument.mParameter.mParameterID;
            for (size_t i = 0; i < self->params.size(); ++i)
            {
                if (auto* ap = dynamic_cast<AuParameter*> (self->params[i].get()); ap && ap->auParamId() == pid)
                {
                    if (event->mEventType == kAudioUnitEvent_ParameterValueChange)
                    {
                        ap->syncFromUnit();
                        const float norm = ap->getNormalized();
                        (void) value;
                        if (self->onParameterValueChanged)
                            self->onParameterValueChanged (static_cast<int> (i), norm);
                    }
                    else if (event->mEventType == kAudioUnitEvent_BeginParameterChangeGesture)
                    {
                        if (self->onParameterGestureChanged)
                            self->onParameterGestureChanged (static_cast<int> (i), true);
                    }
                    else if (event->mEventType == kAudioUnitEvent_EndParameterChangeGesture)
                    {
                        if (self->onParameterGestureChanged)
                            self->onParameterGestureChanged (static_cast<int> (i), false);
                    }
                    break;
                }
            }
        }

        void installEventListener()
        {
            if (! unit || eventListener != nullptr) return;
            if (AUEventListenerCreate (&AuPluginProcessor::auEventProc, this,
                                       CFRunLoopGetMain(), kCFRunLoopCommonModes, 0.03f, 0.03f, &eventListener) != noErr)
                return;
            AudioUnitEvent latEv {};
            latEv.mEventType = kAudioUnitEvent_PropertyChange;
            latEv.mArgument.mProperty = { unit, kAudioUnitProperty_Latency, kAudioUnitScope_Global, 0 };
            AUEventListenerAddEventType (eventListener, this, &latEv);

            for (const auto& p : params)
            {
                if (auto* ap = dynamic_cast<AuParameter*> (p.get()))
                {
                    AudioUnitEvent ev {};
                    ev.mArgument.mParameter = { unit, ap->auParamId(), kAudioUnitScope_Global, 0 };
                    ev.mEventType = kAudioUnitEvent_ParameterValueChange;
                    AUEventListenerAddEventType (eventListener, this, &ev);
                    ev.mEventType = kAudioUnitEvent_BeginParameterChangeGesture;
                    AUEventListenerAddEventType (eventListener, this, &ev);
                    ev.mEventType = kAudioUnitEvent_EndParameterChangeGesture;
                    AUEventListenerAddEventType (eventListener, this, &ev);
                }
            }
        }

        static OSStatus hostGetBeatAndTempo (void* inHostUserData, Float64* outCurrentBeat, Float64* outCurrentTempo)
        {
            auto* self = static_cast<AuPluginProcessor*> (inHostUserData);
            if (! self) return noErr;
            if (outCurrentBeat)  *outCurrentBeat  = self->playHead.ppqPosition;
            if (outCurrentTempo) *outCurrentTempo = self->playHead.bpm > 0.0 ? self->playHead.bpm : 120.0;
            return noErr;
        }

        static OSStatus hostGetMusicalTimeLocation (void* inHostUserData, UInt32* outDeltaSampleOffsetToNextBeat,
                                                    Float32* outTimeSigNumerator, UInt32* outTimeSigDenominator,
                                                    Float64* outCurrentMeasureDownBeat)
        {
            auto* self = static_cast<AuPluginProcessor*> (inHostUserData);
            if (! self) return noErr;
            if (outDeltaSampleOffsetToNextBeat) *outDeltaSampleOffsetToNextBeat = 0;
            if (outTimeSigNumerator)   *outTimeSigNumerator   = static_cast<Float32> (max (1, self->playHead.timeSigNumerator));
            if (outTimeSigDenominator) *outTimeSigDenominator = static_cast<UInt32> (max (1, self->playHead.timeSigDenominator));
            if (outCurrentMeasureDownBeat) *outCurrentMeasureDownBeat = self->playHead.hasBarPosition ? self->playHead.barPositionMusic : 0.0;
            return noErr;
        }

        static OSStatus hostGetTransportState (void* inHostUserData, Boolean* outIsPlaying, Boolean* outTransportStateChanged,
                                               Float64* outCurrentSampleInTimeLine, Boolean* outIsCycling,
                                               Float64* outCycleStartBeat, Float64* outCycleEndBeat)
        {
            auto* self = static_cast<AuPluginProcessor*> (inHostUserData);
            if (! self) return noErr;
            if (outIsPlaying) *outIsPlaying = self->playHead.isPlaying;
            if (outTransportStateChanged) *outTransportStateChanged = false;
            if (outCurrentSampleInTimeLine) *outCurrentSampleInTimeLine = static_cast<Float64> (self->playHead.samplePosition);
            if (outIsCycling) *outIsCycling = self->playHead.isLooping;
            if (outCycleStartBeat) *outCycleStartBeat = self->playHead.hasCyclePoints ? self->playHead.cycleStartMusic : 0.0;
            if (outCycleEndBeat) *outCycleEndBeat = self->playHead.hasCyclePoints ? self->playHead.cycleEndMusic : 0.0;
            return noErr;
        }

        bool hasNativeEditor() const noexcept override
        {
            if (! unit) return false;
            UInt32 dataSize = 0;
            Boolean writable = false;
            if (AudioUnitGetPropertyInfo (unit, kAudioUnitProperty_CocoaUI, kAudioUnitScope_Global, 0, &dataSize, &writable) == noErr
                && dataSize >= sizeof (AudioUnitCocoaViewInfo))
                return true;
            if (AudioUnitGetPropertyInfo (unit, kAudioUnitProperty_RequestViewController, kAudioUnitScope_Global, 0, &dataSize, &writable) == noErr)
                return true;
            return false;
        }

        void setNativeEditorResizeCallback (std::function<void (int, int)> cb) override
        {
            resizeCallback = std::move (cb);
        }

        void* createNativeEditorView (void* parentNativeView, int& widthOut, int& heightOut) override
        {
            if (! unit) return nullptr;
            NSView* auView = nil;
            UInt32 dataSize = 0;
            Boolean writable = false;
            if (AudioUnitGetPropertyInfo (unit, kAudioUnitProperty_CocoaUI, kAudioUnitScope_Global, 0, &dataSize, &writable) == noErr
                && dataSize >= sizeof (AudioUnitCocoaViewInfo))
            {
                std::vector<uint8_t> raw (dataSize);
                auto* viewInfo = reinterpret_cast<AudioUnitCocoaViewInfo*> (raw.data());
                if (AudioUnitGetProperty (unit, kAudioUnitProperty_CocoaUI, kAudioUnitScope_Global, 0, viewInfo, &dataSize) == noErr)
                {
                    @autoreleasepool
                    {
                        NSURL* bundleUrl = (__bridge NSURL*) viewInfo->mCocoaAUViewBundleLocation;
                        NSString* factoryClassName = (__bridge NSString*) viewInfo->mCocoaAUViewClass[0];
                        if (bundleUrl && factoryClassName)
                        {
                            NSBundle* viewBundle = [NSBundle bundleWithURL:bundleUrl];
                            if (viewBundle)
                            {
                                Class factoryClass = [viewBundle classNamed:factoryClassName];
                                const bool supportsCocoaUi = factoryClass != Nil
                                    && ([factoryClass conformsToProtocol:@protocol(AUCocoaUIBase)]
                                        || [factoryClass instancesRespondToSelector:@selector(uiViewForAudioUnit:withSize:)]);
                                if (supportsCocoaUi)
                                {
                                    id<AUCocoaUIBase> factory = [[factoryClass alloc] init];
                                    auView = [factory uiViewForAudioUnit:unit withSize:NSMakeSize (600, 400)];
                                }
                            }
                        }
                    }

                    if (viewInfo->mCocoaAUViewBundleLocation)
                        CFRelease (viewInfo->mCocoaAUViewBundleLocation);
                    const size_t numClasses = (dataSize - sizeof (CFURLRef)) / sizeof (CFStringRef);
                    for (size_t i = 0; i < numClasses; ++i)
                        if (viewInfo->mCocoaAUViewClass[i])
                            CFRelease (viewInfo->mCocoaAUViewClass[i]);
                }
            }

            if (! auView)
            {
                // AUv3 view controller request fallback
                typedef void (^ReqVcBlock)(NSViewController*);
                ReqVcBlock blk = ^(NSViewController* vc) {
                    if (! vc || ! vc.view || ! parentNativeView) return;
                    NSView* v = vc.view;
                    NSView* parent = (__bridge NSView*) parentNativeView;
                    NSRect f = v.frame;
                    const int w = max (200, static_cast<int> (f.size.width > 10 ? f.size.width : 640));
                    const int h = max (160, static_cast<int> (f.size.height > 10 ? f.size.height : 420));
                    v.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
                    [v setFrame:NSMakeRect (0, 0, w, h)];
                    [parent addSubview:v];
                    if (resizeCallback) resizeCallback (w, h);
                };
                if (AudioUnitSetProperty (unit, kAudioUnitProperty_RequestViewController, kAudioUnitScope_Global, 0, &blk, sizeof (blk)) == noErr)
                {
                    widthOut = 640;
                    heightOut = 420;
                    return parentNativeView;
                }
                return nullptr;
            }

            @autoreleasepool
            {
                NSRect frame = [auView frame];
                if (frame.size.width < 10.0 || frame.size.height < 10.0)
                {
                    const NSSize fit = [auView fittingSize];
                    if (fit.width >= 10.0 && fit.height >= 10.0)
                        frame.size = fit;
                    else
                        frame.size = NSMakeSize (600, 400);
                }
                widthOut  = max (100, static_cast<int> (frame.size.width));
                heightOut = max (100, static_cast<int> (frame.size.height));
                auView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
                auView.postsFrameChangedNotifications = YES;
                if (frameObserver)
                {
                    [[NSNotificationCenter defaultCenter] removeObserver:frameObserver];
                    frameObserver = nil;
                }
                frameObserver = [[NSNotificationCenter defaultCenter]
                    addObserverForName:NSViewFrameDidChangeNotification
                                object:auView
                                 queue:[NSOperationQueue mainQueue]
                            usingBlock:^(NSNotification* note) {
                                NSView* v = note.object;
                                if (! v || ! resizeCallback) return;
                                const int nw = max (100, static_cast<int> (std::lround (v.frame.size.width)));
                                const int nh = max (80, static_cast<int> (std::lround (v.frame.size.height)));
                                resizeCallback (nw, nh);
                            }];
                if (parentNativeView)
                {
                    NSView* parent = (__bridge NSView*) parentNativeView;
                    [parent setFrameSize:NSMakeSize (widthOut, heightOut)];
                    [auView setFrame:NSMakeRect (0, 0, widthOut, heightOut)];
                    [parent addSubview:auView];
                }
            }

            activeCocoaView = auView ? (__bridge_retained void*) auView : nullptr;
            return activeCocoaView;
        }

        void resizeNativeEditorView (int width, int height) override
        {
            if (! activeCocoaView || width <= 0 || height <= 0) return;
            @autoreleasepool
            {
                NSView* auView = (__bridge NSView*) activeCocoaView;
                [auView setFrameSize:NSMakeSize (width, height)];
            }
        }

        void destroyNativeEditorView (void* view) override
        {
            if (frameObserver)
            {
                [[NSNotificationCenter defaultCenter] removeObserver:frameObserver];
                frameObserver = nil;
            }
            if (! view) return;
            if (view == activeCocoaView) activeCocoaView = nullptr;
            @autoreleasepool
            {
                NSView* auView = (__bridge_transfer NSView*) view;
                [auView removeFromSuperview];
            }
        }

        static OSStatus inputRenderCallback (void* inRefCon,
                                             AudioUnitRenderActionFlags*,
                                             const AudioTimeStamp*,
                                             UInt32 inBusNumber,
                                             UInt32 inNumberFrames,
                                             AudioBufferList* ioData)
        {
            auto* self = static_cast<AuPluginProcessor*> (inRefCon);
            if (! self || ! ioData) return noErr;

            const int chOffset = (inBusNumber == 0) ? 0 : self->inChannels;
            for (UInt32 b = 0; b < ioData->mNumberBuffers; ++b)
            {
                auto* dst = static_cast<float*> (ioData->mBuffers[b].mData);
                if (! dst) continue;
                const int srcCh = chOffset + static_cast<int> (b);
                if (self->renderInput && srcCh < self->renderInput->getNumChannels())
                {
                    const int copyN = min (static_cast<int> (inNumberFrames), self->renderInput->getNumSamples());
                    std::memcpy (dst, self->renderInput->getReadPointer (srcCh),
                                 static_cast<size_t> (copyN) * sizeof (float));
                    if (copyN < static_cast<int> (inNumberFrames))
                        std::memset (dst + copyN, 0, static_cast<size_t> (static_cast<int> (inNumberFrames) - copyN) * sizeof (float));
                }
                else
                {
                    std::memset (dst, 0, static_cast<size_t> (inNumberFrames) * sizeof (float));
                }
            }
            return noErr;
        }

        void prepareToPlay (double sampleRate, int maxBlockSize) override
        {
            currentRate = sampleRate > 0.0 ? sampleRate : 48000.0;
            currentMaxBlock = max (64, maxBlockSize);
            if (! unit) return;

            if (initialized)
            {
                AudioUnitUninitialize (unit);
                initialized = false;
            }

            HostCallbackInfo hostCb {};
            hostCb.hostUserData = this;
            hostCb.beatAndTempoProc = &AuPluginProcessor::hostGetBeatAndTempo;
            hostCb.musicalTimeLocationProc = &AuPluginProcessor::hostGetMusicalTimeLocation;
            hostCb.transportStateProc = &AuPluginProcessor::hostGetTransportState;
            AudioUnitSetProperty (unit, kAudioUnitProperty_HostCallbacks, kAudioUnitScope_Global, 0, &hostCb, sizeof (hostCb));

            UInt32 inBusCount = 0, outBusCount = 0, cntSz = sizeof (UInt32);
            AudioUnitGetProperty (unit, kAudioUnitProperty_ElementCount, kAudioUnitScope_Input, 0, &inBusCount, &cntSz);
            cntSz = sizeof (UInt32);
            AudioUnitGetProperty (unit, kAudioUnitProperty_ElementCount, kAudioUnitScope_Output, 0, &outBusCount, &cntSz);

            AudioStreamBasicDescription defIn {}, defOut {};
            UInt32 fmtSz = sizeof (defIn);
            const bool hasDefIn = (inBusCount > 0)
                && (AudioUnitGetProperty (unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &defIn, &fmtSz) == noErr);
            fmtSz = sizeof (defOut);
            const bool hasDefOut = (outBusCount > 0)
                && (AudioUnitGetProperty (unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0, &defOut, &fmtSz) == noErr);

            const int nativeIn  = (inBusCount > 0 && info.componentType != kAudioUnitType_MusicDevice)
                                    ? (hasDefIn && defIn.mChannelsPerFrame > 0 ? static_cast<int> (defIn.mChannelsPerFrame) : 2)
                                    : 0;
            const int nativeOut = hasDefOut && defOut.mChannelsPerFrame > 0 ? static_cast<int> (defOut.mChannelsPerFrame) : 2;

            auto tryConfigureAndInit = [&] (int tryIn, int tryOut) -> bool
            {
                AudioStreamBasicDescription asbd {};
                asbd.mSampleRate       = currentRate;
                asbd.mFormatID         = kAudioFormatLinearPCM;
                asbd.mFormatFlags      = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked | kAudioFormatFlagIsNonInterleaved;
                asbd.mBitsPerChannel   = 32;
                asbd.mFramesPerPacket  = 1;
                asbd.mBytesPerFrame    = 4;
                asbd.mBytesPerPacket   = 4;

                if (tryIn > 0 && inBusCount > 0)
                {
                    asbd.mChannelsPerFrame = static_cast<UInt32> (tryIn);
                    AudioUnitSetProperty (unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &asbd, sizeof (asbd));
                }
                if (tryOut > 0 && outBusCount > 0)
                {
                    asbd.mChannelsPerFrame = static_cast<UInt32> (tryOut);
                    AudioUnitSetProperty (unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0, &asbd, sizeof (asbd));
                }

                UInt32 maxFrames = static_cast<UInt32> (currentMaxBlock);
                AudioUnitSetProperty (unit, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &maxFrames, sizeof (maxFrames));

                if (tryIn > 0 && inBusCount > 0)
                {
                    AURenderCallbackStruct cb { &AuPluginProcessor::inputRenderCallback, this };
                    AudioUnitSetProperty (unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof (cb));
                    if (inBusCount > 1)
                        AudioUnitSetProperty (unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 1, &cb, sizeof (cb));
                }

                if (AudioUnitInitialize (unit) == noErr)
                {
                    AudioStreamBasicDescription actualIn {}, actualOut {};
                    UInt32 sz = sizeof (actualIn);
                    if (tryIn > 0 && inBusCount > 0
                        && AudioUnitGetProperty (unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &actualIn, &sz) == noErr
                        && actualIn.mChannelsPerFrame > 0)
                        inChannels = static_cast<int> (actualIn.mChannelsPerFrame);
                    else
                        inChannels = tryIn;
                    sz = sizeof (actualOut);
                    if (outBusCount > 0
                        && AudioUnitGetProperty (unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0, &actualOut, &sz) == noErr
                        && actualOut.mChannelsPerFrame > 0)
                        outChannels = static_cast<int> (actualOut.mChannelsPerFrame);
                    else
                        outChannels = max (1, tryOut);
                    return true;
                }
                return false;
            };

            const int prefIn  = (inBusCount > 0 && info.componentType != kAudioUnitType_MusicDevice) ? 2 : 0;
            const int prefOut = 2;
            initialized = tryConfigureAndInit (prefIn, prefOut);
            if (! initialized && (nativeIn != prefIn || nativeOut != prefOut))
                initialized = tryConfigureAndInit (nativeIn, nativeOut);
            if (! initialized && prefIn > 0)
                initialized = tryConfigureAndInit (1, 1);

            // Final fallback: query kAudioUnitProperty_SupportedNumChannels for exotic spatial/ambisonic
            // or asymmetric channel layouts (e.g. 1-in/4-out or 2-in/4-out Ambisonic panners).
            if (! initialized)
            {
                UInt32 supSz = 0;
                if (AudioUnitGetPropertyInfo (unit, kAudioUnitProperty_SupportedNumChannels, kAudioUnitScope_Global, 0, &supSz, nullptr) == noErr
                    && supSz >= sizeof (AUChannelInfo))
                {
                    std::vector<AUChannelInfo> supported (supSz / sizeof (AUChannelInfo));
                    if (AudioUnitGetProperty (unit, kAudioUnitProperty_SupportedNumChannels, kAudioUnitScope_Global, 0, supported.data(), &supSz) == noErr)
                    {
                        for (const auto& ci : supported)
                        {
                            const int ciIn  = (inBusCount == 0 || info.componentType == kAudioUnitType_MusicDevice)
                                                  ? 0
                                                  : (ci.inChannels > 0 ? static_cast<int> (ci.inChannels) : 2);
                            const int ciOut = ci.outChannels > 0 ? static_cast<int> (ci.outChannels) : 2;
                            if (tryConfigureAndInit (ciIn, ciOut))
                            {
                                initialized = true;
                                break;
                            }
                        }
                    }
                }
            }

            sidechainChannels = 0;
            if (inBusCount > 1)
            {
                AudioStreamBasicDescription scFmt {};
                UInt32 scSz = sizeof (scFmt);
                if (AudioUnitGetProperty (unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 1, &scFmt, &scSz) == noErr
                    && scFmt.mChannelsPerFrame > 0)
                    sidechainChannels = static_cast<int> (scFmt.mChannelsPerFrame);
                else
                    sidechainChannels = 2;
            }

            if (producesMidi())
            {
                AUMIDIOutputCallbackStruct midiOutCb { &AuPluginProcessor::midiOutputCallback, this };
                AudioUnitSetProperty (unit, kAudioUnitProperty_MIDIOutputCallback, kAudioUnitScope_Global, 0, &midiOutCb, sizeof (midiOutCb));
            }

            outputScratch.setSize (max (1, outChannels), max (4096, currentMaxBlock));
            ablMem.resize (offsetof (AudioBufferList, mBuffers) + sizeof (::AudioBuffer) * static_cast<size_t> (max (1, outChannels)));
            sampleTime = 0;

            Float64 latSec = 0.0;
            UInt32 latSz = sizeof (latSec);
            if (AudioUnitGetProperty (unit, kAudioUnitProperty_Latency, kAudioUnitScope_Global, 0, &latSec, &latSz) == noErr)
                setLatencySamples (roundToInt (latSec * currentRate));

            installEventListener();
        }

        void releaseResources() override
        {
            if (unit && initialized)
            {
                AudioUnitUninitialize (unit);
                initialized = false;
            }
        }

        void reset() override
        {
            if (unit && initialized)
            {
                AudioUnitReset (unit, kAudioUnitScope_Global, 0);
                sampleTime = 0;
                outputScratch.clear();
            }
        }

        void processBlock (AudioBuffer<float>& audio, MidiBuffer& midi) override
        {
            if (! unit || ! initialized || audio.getNumSamples() <= 0)
                return;

            const int numFrames = audio.getNumSamples();
            if (outputScratch.getNumSamples() < numFrames)
                outputScratch.setSize (max (1, outChannels), numFrames);

            for (const auto& ev : midi)
            {
                const uint8_t* raw = ev.message.getRawData();
                const int sz = ev.message.getRawDataSize();
                if (sz >= 2)
                {
                    const uint32_t d1 = raw[1];
                    const uint32_t d2 = sz >= 3 ? raw[2] : 0;
                    MusicDeviceMIDIEvent (unit, raw[0], d1, d2, static_cast<UInt32> (max (0, ev.samplePosition)));
                }
            }

            renderInput = &audio;
            MidiBuffer midiOutLocal;
            renderMidiOut = producesMidi() ? &midiOutLocal : nullptr;

            const int chCount = max (1, outChannels);
            const size_t needBytes = offsetof (AudioBufferList, mBuffers) + sizeof (::AudioBuffer) * static_cast<size_t> (chCount);
            if (ablMem.size() < needBytes) ablMem.resize (needBytes);
            auto* abl = reinterpret_cast<AudioBufferList*> (ablMem.data());
            abl->mNumberBuffers = static_cast<UInt32> (chCount);
            for (int c = 0; c < chCount; ++c)
            {
                abl->mBuffers[c].mNumberChannels = 1;
                abl->mBuffers[c].mDataByteSize   = static_cast<UInt32> (numFrames) * sizeof (float);
                abl->mBuffers[c].mData           = outputScratch.getWritePointer (c);
            }

            AudioTimeStamp ts {};
            ts.mFlags = kAudioTimeStampSampleTimeValid;
            ts.mSampleTime = static_cast<Float64> (sampleTime);
            sampleTime += numFrames;
            playHead.samplePosition += numFrames;

            AudioUnitRenderActionFlags flags = 0;
            if (AudioUnitRender (unit, &flags, &ts, 0, static_cast<UInt32> (numFrames), abl) == noErr)
            {
                const int copyCh = min (audio.getNumChannels(), chCount);
                for (int c = 0; c < copyCh; ++c)
                    audio.copyFrom (c, 0, outputScratch.getReadPointer (c), numFrames);
            }

            renderInput = nullptr;
            renderMidiOut = nullptr;
            if (producesMidi() && ! midiOutLocal.isEmpty())
            {
                midi.clear();
                midi.addEvents (midiOutLocal, 0, numFrames, 0);
            }
        }

        std::vector<uint8_t> getState() const override
        {
            if (! unit) return {};
            CFPropertyListRef plist = nullptr;
            UInt32 sz = sizeof (plist);
            OSStatus err = AudioUnitGetProperty (unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &plist, &sz);
            if (err != noErr || ! plist)
                return {};
            CFDataRef xmlData = CFPropertyListCreateData (kCFAllocatorDefault, plist, kCFPropertyListXMLFormat_v1_0, 0, nullptr);
            CFRelease (plist);
            if (! xmlData)
                return {};
            const UInt8* ptr = CFDataGetBytePtr (xmlData);
            const CFIndex len = CFDataGetLength (xmlData);
            std::vector<uint8_t> out (ptr, ptr + len);
            CFRelease (xmlData);
            return out;
        }

        bool setState (std::span<const uint8_t> blob) override
        {
            if (! unit || blob.empty()) return false;
            CFDataRef data = CFDataCreate (kCFAllocatorDefault, blob.data(), static_cast<CFIndex> (blob.size()));
            if (! data) return false;
            CFPropertyListRef plist = CFPropertyListCreateWithData (kCFAllocatorDefault, data, kCFPropertyListImmutable, nullptr, nullptr);
            CFRelease (data);
            if (! plist) return false;
            OSStatus err = AudioUnitSetProperty (unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &plist, sizeof (plist));
            if (err != noErr)
                err = AudioUnitSetProperty (unit, kAudioUnitProperty_ClassInfoFromDocument, kAudioUnitScope_Global, 0, &plist, sizeof (plist));
            CFRelease (plist);
            if (err == noErr)
            {
                for (const auto& p : parameters())
                    if (auto* ap = dynamic_cast<AuParameter*> (p.get()))
                        ap->syncFromUnit();
            }
            return err == noErr;
        }

        void loadParameters()
        {
            if (! unit) return;
            UInt32 listSize = 0;
            if (AudioUnitGetPropertyInfo (unit, kAudioUnitProperty_ParameterList, kAudioUnitScope_Global, 0, &listSize, nullptr) != noErr || listSize == 0)
                return;

            std::vector<AudioUnitParameterID> ids (listSize / sizeof (AudioUnitParameterID));
            if (AudioUnitGetProperty (unit, kAudioUnitProperty_ParameterList, kAudioUnitScope_Global, 0, ids.data(), &listSize) != noErr)
                return;

            for (AudioUnitParameterID pid : ids)
            {
                AudioUnitParameterInfo pinfo {};
                UInt32 psize = sizeof (pinfo);
                if (AudioUnitGetProperty (unit, kAudioUnitProperty_ParameterInfo, kAudioUnitScope_Global, pid, &pinfo, &psize) != noErr)
                    continue;

                std::string label;
                if ((pinfo.flags & kAudioUnitParameterFlag_HasCFNameString) != 0 && pinfo.cfNameString != nullptr)
                {
                    label = cfToUtf8 (pinfo.cfNameString);
                    if ((pinfo.flags & kAudioUnitParameterFlag_CFNameRelease) != 0)
                        CFRelease (pinfo.cfNameString);
                }
                else
                {
                    label = pinfo.name;
                }

                addParameter (std::make_unique<AuParameter> (
                    unit, pid, std::to_string (pid), label.empty() ? std::to_string (pid) : label,
                    pinfo.minValue, pinfo.maxValue, pinfo.defaultValue));
            }
        }
    };
}

std::vector<AuPluginInfo> enumerateAudioUnits()
{
    std::vector<AuPluginInfo> result;
    const uint32_t types[] = { kAudioUnitType_Effect, kAudioUnitType_MusicEffect, kAudioUnitType_MusicDevice, kAudioUnitType_MIDIProcessor };

    for (uint32_t t : types)
    {
        AudioComponentDescription desc {};
        desc.componentType = t;
        AudioComponent comp = nullptr;

        while ((comp = AudioComponentFindNext (comp, &desc)) != nullptr)
        {
            AudioComponentDescription actual {};
            if (AudioComponentGetDescription (comp, &actual) != noErr)
                continue;

            CFStringRef cfName = nullptr;
            std::string fullName;
            if (AudioComponentCopyName (comp, &cfName) == noErr && cfName)
            {
                fullName = cfToUtf8 (cfName);
                CFRelease (cfName);
            }

            AuPluginInfo info;
            info.componentType         = actual.componentType;
            info.componentSubType      = actual.componentSubType;
            info.componentManufacturer = actual.componentManufacturer;

            const size_t colon = fullName.find (": ");
            if (colon != std::string::npos)
            {
                info.manufacturer = fullName.substr (0, colon);
                info.name         = fullName.substr (colon + 2);
            }
            else
            {
                info.name = fullName;
            }
            result.push_back (std::move (info));
        }
    }
    return result;
}

std::unique_ptr<AudioProcessor> instantiateAudioUnit (const AuPluginInfo& info,
                                                      double sampleRate,
                                                      int maxBlockSize,
                                                      std::string* errorOut)
{
    AudioComponentDescription desc {};
    desc.componentType         = info.componentType;
    desc.componentSubType      = info.componentSubType;
    desc.componentManufacturer = info.componentManufacturer;

    AudioComponent comp = AudioComponentFindNext (nullptr, &desc);
    if (! comp)
    {
        if (errorOut) *errorOut = "Audio Unit component not found";
        return nullptr;
    }

    AudioComponentInstance inst = nullptr;
    if (AudioComponentInstanceNew (comp, &inst) != noErr || ! inst)
    {
        // Fall back to AudioComponentInstantiate so out-of-process AUv3 and bridged Rosetta AUs instantiate cleanly.
        dispatch_semaphore_t sem = dispatch_semaphore_create (0);
        __block AudioComponentInstance asyncInst = nullptr;
        AudioComponentInstantiate (comp, 0, ^(AudioComponentInstance created, OSStatus err)
        {
            if (err == noErr && created)
                asyncInst = created;
            dispatch_semaphore_signal (sem);
        });
        dispatch_semaphore_wait (sem, dispatch_time (DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
        inst = asyncInst;
        if (! inst)
        {
            if (errorOut) *errorOut = "AudioComponentInstanceNew failed";
            return nullptr;
        }
    }

    auto proc = std::make_unique<AuPluginProcessor>();
    proc->info = info;
    proc->unit = inst;
    proc->inChannels = (info.componentType == kAudioUnitType_MusicDevice) ? 0 : 2;
    proc->outChannels = 2;
    proc->prepareToPlay (sampleRate, maxBlockSize);
    if (! proc->initialized)
    {
        if (errorOut) *errorOut = "AudioUnitInitialize failed";
        return nullptr;
    }
    proc->loadParameters();
    return proc;
}

void instantiateAudioUnitAsync (const AuPluginInfo& info,
                                double sampleRate,
                                int maxBlockSize,
                                std::function<void (std::unique_ptr<AudioProcessor>, std::string)> callback)
{
    if (! callback) return;
    AudioComponentDescription desc {};
    desc.componentType         = info.componentType;
    desc.componentSubType      = info.componentSubType;
    desc.componentManufacturer = info.componentManufacturer;

    AudioComponent comp = AudioComponentFindNext (nullptr, &desc);
    if (! comp)
    {
        MessageLoop::instance().callAsync ([cb = std::move (callback)] () mutable {
            cb (nullptr, "Audio Unit component not found");
        });
        return;
    }

    auto sharedCb = std::make_shared<std::function<void (std::unique_ptr<AudioProcessor>, std::string)>> (std::move (callback));
    AudioComponentInstantiate (comp, 0, ^(AudioComponentInstance inst, OSStatus err)
    {
        MessageLoop::instance().callAsync ([info, sampleRate, maxBlockSize, inst, err, sharedCb] () mutable
        {
            if (err != noErr || ! inst)
            {
                (*sharedCb) (nullptr, "AudioComponentInstantiate failed (" + std::to_string (static_cast<int> (err)) + ")");
                return;
            }
            auto proc = std::make_unique<AuPluginProcessor>();
            proc->info = info;
            proc->unit = inst;
            proc->inChannels = (info.componentType == kAudioUnitType_MusicDevice) ? 0 : 2;
            proc->outChannels = 2;
            proc->prepareToPlay (sampleRate, maxBlockSize);
            if (! proc->initialized)
            {
                (*sharedCb) (nullptr, "AudioUnitInitialize failed");
                return;
            }
            proc->loadParameters();
            (*sharedCb) (std::move (proc), {});
        });
    });
}
}
