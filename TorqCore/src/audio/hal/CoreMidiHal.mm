#include "tq/AudioDevices.h"

#import <CoreFoundation/CoreFoundation.h>
#import <CoreMIDI/CoreMIDI.h>

#include <atomic>
#include <cstring>

namespace tq
{
namespace
{
    std::string midiStringProp (MIDIObjectRef obj, CFStringRef prop)
    {
        CFStringRef ref = nullptr;
        if (MIDIObjectGetStringProperty (obj, prop, &ref) != noErr || ! ref)
            return {};
        const CFIndex len = CFStringGetLength (ref);
        const CFIndex maxBytes = CFStringGetMaximumSizeForEncoding (len, kCFStringEncodingUTF8) + 1;
        std::string out (static_cast<size_t> (maxBytes), '\0');
        if (CFStringGetCString (ref, out.data(), maxBytes, kCFStringEncodingUTF8))
            out.resize (std::strlen (out.c_str()));
        else
            out.clear();
        CFRelease (ref);
        return out;
    }

    std::string midiEndpointId (MIDIEndpointRef ep)
    {
        SInt32 uid = 0;
        if (MIDIObjectGetIntegerProperty (ep, kMIDIPropertyUniqueID, &uid) == noErr)
            return std::to_string (uid);
        return midiStringProp (ep, kMIDIPropertyDisplayName);
    }

    MIDIClientRef sharedMidiClient()
    {
        static MIDIClientRef client = 0;
        if (client == 0)
            MIDIClientCreate (CFSTR ("TorqCoreMIDI"), nullptr, nullptr, &client);
        return client;
    }
}

//==============================================================================
struct MidiInputPort::Impl
{
    MIDIPortRef port = 0;
    MIDIEndpointRef endpoint = 0;
    bool isVirtual = false;
    std::atomic<bool> active { false };
    Callback callback;

    static void readProc (const MIDIPacketList* pktList, void* readProcRefCon, void*)
    {
        auto* self = static_cast<Impl*> (readProcRefCon);
        if (! self || ! self->active.load() || ! self->callback || ! pktList)
            return;

        const MIDIPacket* pkt = &pktList->packet[0];
        for (UInt32 i = 0; i < pktList->numPackets; ++i)
        {
            if (pkt->length > 0)
            {
                MidiMessage msg (pkt->data, static_cast<int> (pkt->length), 0.0);
                self->callback (msg);
            }
            pkt = MIDIPacketNext (pkt);
        }
    }
};

MidiInputPort::MidiInputPort() : impl (std::make_unique<Impl>()) {}

MidiInputPort::~MidiInputPort()
{
    stop();
    if (impl->isVirtual && impl->endpoint != 0)
        MIDIEndpointDispose (impl->endpoint);
    if (impl->port != 0)
        MIDIPortDispose (impl->port);
}

std::vector<MidiPortInfo> MidiInputPort::enumerateInputs()
{
    std::vector<MidiPortInfo> out;
    const ItemCount count = MIDIGetNumberOfSources();
    for (ItemCount i = 0; i < count; ++i)
    {
        const MIDIEndpointRef ep = MIDIGetSource (i);
        if (ep == 0) continue;
        std::string name = midiStringProp (ep, kMIDIPropertyDisplayName);
        if (name.empty()) name = midiStringProp (ep, kMIDIPropertyName);
        out.push_back ({ midiEndpointId (ep), std::move (name) });
    }
    return out;
}

std::unique_ptr<MidiInputPort> MidiInputPort::openDevice (std::string_view id, Callback cb)
{
    const ItemCount count = MIDIGetNumberOfSources();
    for (ItemCount i = 0; i < count; ++i)
    {
        const MIDIEndpointRef ep = MIDIGetSource (i);
        if (ep == 0) continue;
        if (midiEndpointId (ep) == id || midiStringProp (ep, kMIDIPropertyDisplayName) == id)
        {
            auto p = std::unique_ptr<MidiInputPort> (new MidiInputPort());
            p->impl->callback = std::move (cb);
            p->impl->endpoint = ep;
            if (MIDIInputPortCreate (sharedMidiClient(), CFSTR ("TorqCoreIn"), &Impl::readProc, p->impl.get(), &p->impl->port) != noErr)
                return nullptr;
            if (MIDIPortConnectSource (p->impl->port, ep, nullptr) != noErr)
                return nullptr;
            return p;
        }
    }
    return nullptr;
}

std::unique_ptr<MidiInputPort> MidiInputPort::createVirtual (std::string_view name, Callback cb)
{
    auto p = std::unique_ptr<MidiInputPort> (new MidiInputPort());
    p->impl->callback = std::move (cb);
    p->impl->isVirtual = true;
    CFStringRef cfName = CFStringCreateWithBytes (kCFAllocatorDefault,
                                                  reinterpret_cast<const UInt8*> (name.data()),
                                                  static_cast<CFIndex> (name.size()),
                                                  kCFStringEncodingUTF8, false);
    const OSStatus err = MIDIDestinationCreate (sharedMidiClient(), cfName, &Impl::readProc, p->impl.get(), &p->impl->endpoint);
    if (cfName) CFRelease (cfName);
    if (err != noErr)
        return nullptr;
    return p;
}

void MidiInputPort::start() { impl->active.store (true); }
void MidiInputPort::stop()  { impl->active.store (false); }

//==============================================================================
struct MidiOutputPort::Impl
{
    MIDIPortRef port = 0;
    MIDIEndpointRef endpoint = 0;
    bool isVirtual = false;
};

MidiOutputPort::MidiOutputPort() : impl (std::make_unique<Impl>()) {}

MidiOutputPort::~MidiOutputPort()
{
    if (impl->isVirtual && impl->endpoint != 0)
        MIDIEndpointDispose (impl->endpoint);
    if (impl->port != 0)
        MIDIPortDispose (impl->port);
}

std::vector<MidiPortInfo> MidiOutputPort::enumerateOutputs()
{
    std::vector<MidiPortInfo> out;
    const ItemCount count = MIDIGetNumberOfDestinations();
    for (ItemCount i = 0; i < count; ++i)
    {
        const MIDIEndpointRef ep = MIDIGetDestination (i);
        if (ep == 0) continue;
        std::string name = midiStringProp (ep, kMIDIPropertyDisplayName);
        if (name.empty()) name = midiStringProp (ep, kMIDIPropertyName);
        out.push_back ({ midiEndpointId (ep), std::move (name) });
    }
    return out;
}

std::unique_ptr<MidiOutputPort> MidiOutputPort::openDevice (std::string_view id)
{
    const ItemCount count = MIDIGetNumberOfDestinations();
    for (ItemCount i = 0; i < count; ++i)
    {
        const MIDIEndpointRef ep = MIDIGetDestination (i);
        if (ep == 0) continue;
        if (midiEndpointId (ep) == id || midiStringProp (ep, kMIDIPropertyDisplayName) == id)
        {
            auto p = std::unique_ptr<MidiOutputPort> (new MidiOutputPort());
            p->impl->endpoint = ep;
            if (MIDIOutputPortCreate (sharedMidiClient(), CFSTR ("TorqCoreOut"), &p->impl->port) != noErr)
                return nullptr;
            return p;
        }
    }
    return nullptr;
}

std::unique_ptr<MidiOutputPort> MidiOutputPort::createVirtual (std::string_view name)
{
    auto p = std::unique_ptr<MidiOutputPort> (new MidiOutputPort());
    p->impl->isVirtual = true;
    CFStringRef cfName = CFStringCreateWithBytes (kCFAllocatorDefault,
                                                  reinterpret_cast<const UInt8*> (name.data()),
                                                  static_cast<CFIndex> (name.size()),
                                                  kCFStringEncodingUTF8, false);
    const OSStatus err = MIDISourceCreate (sharedMidiClient(), cfName, &p->impl->endpoint);
    if (cfName) CFRelease (cfName);
    if (err != noErr)
        return nullptr;
    return p;
}

void MidiOutputPort::sendMessageNow (const MidiMessage& msg)
{
    if (msg.isEmpty() || impl->endpoint == 0)
        return;

    Byte buf[512] {};
    auto* pktList = reinterpret_cast<MIDIPacketList*> (buf);
    MIDIPacket* pkt = MIDIPacketListInit (pktList);
    pkt = MIDIPacketListAdd (pktList, sizeof (buf), pkt, 0,
                             static_cast<ByteCount> (msg.getRawDataSize()),
                             msg.getRawData());
    if (! pkt)
        return;

    if (impl->isVirtual)
        MIDIReceived (impl->endpoint, pktList);
    else if (impl->port != 0)
        MIDISend (impl->port, impl->endpoint, pktList);
}
}
