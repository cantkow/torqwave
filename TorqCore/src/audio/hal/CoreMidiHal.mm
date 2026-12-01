#include "tq/AudioDevices.h"

#import <CoreFoundation/CoreFoundation.h>
#import <CoreMIDI/CoreMIDI.h>
#include <mach/mach_time.h>

#include <atomic>
#include <cstring>

namespace tq
{
namespace
{
    double hostTimeToSeconds (MIDITimeStamp ts) noexcept
    {
        if (ts == 0) return 0.0;
        static mach_timebase_info_data_t tb = [] {
            mach_timebase_info_data_t info { 1, 1 };
            mach_timebase_info (&info);
            return info;
        }();
        const double ns = static_cast<double> (ts) * static_cast<double> (tb.numer) / static_cast<double> (tb.denom);
        return ns * 1.0e-9;
    }

    void midiNotifyProc (const MIDINotification* msg, void*)
    {
        if (msg && msg->messageID == kMIDIMsgSetupChanged)
        {
            // CoreMIDI hotplug notification acknowledged; subsequent enumerateInputs/Outputs see updated graph.
        }
    }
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
            MIDIClientCreate (CFSTR ("TorqCoreMIDI"), &midiNotifyProc, nullptr, &client);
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

    std::vector<uint8_t> sysexBuf;
    bool inSysEx = false;
    uint8_t runningStatus = 0;

    static int channelMsgLen (uint8_t status) noexcept
    {
        switch (status & 0xf0u)
        {
            case 0x80u: case 0x90u: case 0xa0u: case 0xb0u: case 0xe0u: return 3;
            case 0xc0u: case 0xd0u: return 2;
            default: return 0;
        }
    }

    static int systemMsgLen (uint8_t status) noexcept
    {
        switch (status)
        {
            case 0xf1u: case 0xf3u: return 2;
            case 0xf2u: return 3;
            case 0xf6u: case 0xf8u: case 0xfau: case 0xfbu: case 0xfcu: case 0xfeu: case 0xffu: return 1;
            default: return 1;
        }
    }

    void parseBytes (const uint8_t* data, size_t len, double timestampSec)
    {
        size_t i = 0;
        while (i < len)
        {
            const uint8_t b = data[i];

            // Real-time messages (0xF8..0xFF) are always 1 byte and may interleave anywhere
            if (b >= 0xf8u)
            {
                MidiMessage msg (&b, 1, timestampSec);
                callback (msg);
                ++i;
                continue;
            }

            if (inSysEx)
            {
                if (b == 0xf7u)
                {
                    sysexBuf.push_back (b);
                    MidiMessage msg (sysexBuf.data(), static_cast<int> (sysexBuf.size()), timestampSec);
                    sysexBuf.clear();
                    inSysEx = false;
                    callback (msg);
                    ++i;
                }
                else if (b >= 0x80u)
                {
                    // Aborted SysEx before 0xF7; re-process this status byte
                    sysexBuf.clear();
                    inSysEx = false;
                }
                else
                {
                    sysexBuf.push_back (b);
                    ++i;
                }
                continue;
            }

            if (b == 0xf0u)
            {
                runningStatus = 0;
                sysexBuf.clear();
                sysexBuf.push_back (b);
                inSysEx = true;
                ++i;
                continue;
            }

            if (b >= 0x80u && b < 0xf0u)
            {
                runningStatus = b;
                const int mlen = channelMsgLen (b);
                if (mlen > 0 && i + static_cast<size_t> (mlen) <= len)
                {
                    MidiMessage msg (data + i, mlen, timestampSec);
                    callback (msg);
                    i += static_cast<size_t> (mlen);
                }
                else
                {
                    break;
                }
                continue;
            }

            if (b >= 0xf1u && b <= 0xf7u)
            {
                runningStatus = 0;
                const int mlen = systemMsgLen (b);
                if (i + static_cast<size_t> (mlen) <= len)
                {
                    if (b != 0xf7u)
                    {
                        MidiMessage msg (data + i, mlen, timestampSec);
                        callback (msg);
                    }
                    i += static_cast<size_t> (mlen);
                }
                else
                {
                    break;
                }
                continue;
            }

            // Data byte using running status
            if (runningStatus >= 0x80u && runningStatus < 0xf0u)
            {
                const int mlen = channelMsgLen (runningStatus);
                if (mlen >= 2 && i + static_cast<size_t> (mlen - 1) <= len)
                {
                    uint8_t tmp[3] { runningStatus, data[i], mlen == 3 ? data[i + 1] : uint8_t (0) };
                    MidiMessage msg (tmp, mlen, timestampSec);
                    callback (msg);
                    i += static_cast<size_t> (mlen - 1);
                    continue;
                }
            }
            ++i;
        }
    }

    static void readProc (const MIDIPacketList* pktList, void* readProcRefCon, void*)
    {
        auto* self = static_cast<Impl*> (readProcRefCon);
        if (! self || ! self->active.load() || ! self->callback || ! pktList)
            return;

        const MIDIPacket* pkt = &pktList->packet[0];
        for (UInt32 i = 0; i < pktList->numPackets; ++i)
        {
            if (pkt->length > 0)
                self->parseBytes (pkt->data, static_cast<size_t> (pkt->length), hostTimeToSeconds (pkt->timeStamp));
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

    const size_t rawSize = static_cast<size_t> (msg.getRawDataSize());
    std::vector<Byte> buf (rawSize + 64u, 0);
    auto* pktList = reinterpret_cast<MIDIPacketList*> (buf.data());
    MIDIPacket* pkt = MIDIPacketListInit (pktList);
    pkt = MIDIPacketListAdd (pktList, buf.size(), pkt, 0,
                             static_cast<ByteCount> (rawSize),
                             msg.getRawData());
    if (! pkt)
        return;

    if (impl->isVirtual)
        MIDIReceived (impl->endpoint, pktList);
    else if (impl->port != 0)
        MIDISend (impl->port, impl->endpoint, pktList);
}
}
