#include "tq/AudioDevices.h"
#include "tq/Math.h"

#if defined(__linux__)
#include <alsa/asoundlib.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace tq
{
struct AudioDevice::Impl
{
    snd_pcm_t* playback = nullptr;
    snd_pcm_t* capture = nullptr;
    AudioCallback* callback = nullptr;
    double sampleRate = 48000.0;
    int bufferSize = 512;
    int inChannels = 0;
    int outChannels = 0;
    std::atomic<bool> open { false };
    std::atomic<bool> running { false };
    std::thread audioThread;

    void threadLoop()
    {
        std::vector<float> outInterleaved (static_cast<size_t> (bufferSize * max (1, outChannels)), 0.0f);
        std::vector<float> inInterleaved (static_cast<size_t> (bufferSize * max (1, inChannels)), 0.0f);
        std::vector<std::vector<float>> outBufs (static_cast<size_t> (max (1, outChannels)), std::vector<float> (static_cast<size_t> (bufferSize), 0.0f));
        std::vector<std::vector<float>> inBufs (static_cast<size_t> (max (1, inChannels)), std::vector<float> (static_cast<size_t> (bufferSize), 0.0f));
        std::vector<float*> outPtrs (static_cast<size_t> (outChannels));
        std::vector<const float*> inPtrs (static_cast<size_t> (inChannels));
        for (int c = 0; c < outChannels; ++c) outPtrs[static_cast<size_t> (c)] = outBufs[static_cast<size_t> (c)].data();
        for (int c = 0; c < inChannels; ++c)  inPtrs[static_cast<size_t> (c)]  = inBufs[static_cast<size_t> (c)].data();

        while (running.load (std::memory_order_acquire))
        {
            if (capture && inChannels > 0)
            {
                snd_pcm_sframes_t got = snd_pcm_readi (capture, inInterleaved.data(), static_cast<snd_pcm_uframes_t> (bufferSize));
                if (got < 0) { snd_pcm_recover (capture, static_cast<int> (got), 1); got = 0; }
                for (int c = 0; c < inChannels; ++c)
                    for (int i = 0; i < bufferSize; ++i)
                        inBufs[static_cast<size_t> (c)][static_cast<size_t> (i)] = (i < got) ? inInterleaved[static_cast<size_t> (i * inChannels + c)] : 0.0f;
            }

            for (int c = 0; c < outChannels; ++c)
                std::memset (outBufs[static_cast<size_t> (c)].data(), 0, static_cast<size_t> (bufferSize) * sizeof (float));

            if (callback)
                callback->audioProcess (inChannels > 0 ? inPtrs.data() : nullptr, inChannels,
                                        outChannels > 0 ? outPtrs.data() : nullptr, outChannels, bufferSize);

            if (playback && outChannels > 0)
            {
                for (int i = 0; i < bufferSize; ++i)
                    for (int c = 0; c < outChannels; ++c)
                        outInterleaved[static_cast<size_t> (i * outChannels + c)] = outBufs[static_cast<size_t> (c)][static_cast<size_t> (i)];

                snd_pcm_sframes_t written = snd_pcm_writei (playback, outInterleaved.data(), static_cast<snd_pcm_uframes_t> (bufferSize));
                if (written < 0)
                    snd_pcm_recover (playback, static_cast<int> (written), 1);
            }
        }
    }
};

AudioDevice::AudioDevice() : impl (std::make_unique<Impl>()) {}
AudioDevice::~AudioDevice() { close(); }

std::vector<AudioDeviceInfo> AudioDevice::enumerateDevices()
{
    std::vector<AudioDeviceInfo> out;
    AudioDeviceInfo def;
    def.id = "default";
    def.name = "Default ALSA Device";
    def.inputChannels = 2;
    def.outputChannels = 2;
    def.sampleRates = { 44100.0, 48000.0, 96000.0 };
    def.bufferSizes = { 128, 256, 512, 1024 };
    def.isDefaultInput = true;
    def.isDefaultOutput = true;
    out.push_back (def);

    void** hints = nullptr;
    if (snd_device_name_hint (-1, "pcm", &hints) == 0 && hints)
    {
        for (void** p = hints; *p != nullptr; ++p)
        {
            char* name = snd_device_name_get_hint (*p, "NAME");
            char* desc = snd_device_name_get_hint (*p, "DESC");
            char* ioid = snd_device_name_get_hint (*p, "IOID");
            if (name && std::strcmp (name, "null") != 0 && std::strcmp (name, "default") != 0)
            {
                AudioDeviceInfo info;
                info.id = name;
                info.name = desc ? desc : name;
                info.inputChannels  = (! ioid || std::strcmp (ioid, "Input") == 0) ? 2 : 0;
                info.outputChannels = (! ioid || std::strcmp (ioid, "Output") == 0) ? 2 : 0;
                info.sampleRates = { 44100.0, 48000.0, 96000.0 };
                info.bufferSizes = { 128, 256, 512, 1024 };
                out.push_back (std::move (info));
            }
            free (name);
            free (desc);
            free (ioid);
        }
        snd_device_name_free_hint (hints);
    }
    return out;
}

static bool configureAlsaPcm (snd_pcm_t* pcm, unsigned int& rate, int channels, snd_pcm_uframes_t& period)
{
    snd_pcm_hw_params_t* hw = nullptr;
    snd_pcm_hw_params_alloca (&hw);
    if (snd_pcm_hw_params_any (pcm, hw) < 0) return false;
    if (snd_pcm_hw_params_set_access (pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED) < 0) return false;
    if (snd_pcm_hw_params_set_format (pcm, hw, SND_PCM_FORMAT_FLOAT_LE) < 0) return false;
    if (snd_pcm_hw_params_set_channels (pcm, hw, static_cast<unsigned int> (channels)) < 0) return false;
    if (snd_pcm_hw_params_set_rate_near (pcm, hw, &rate, nullptr) < 0) return false;
    if (snd_pcm_hw_params_set_period_size_near (pcm, hw, &period, nullptr) < 0) return false;
    return snd_pcm_hw_params (pcm, hw) >= 0 && snd_pcm_prepare (pcm) >= 0;
}

std::string AudioDevice::open (std::string_view outputDeviceId, std::string_view inputDeviceId,
                               double sampleRate, int bufferSize, AudioCallback* callback)
{
    close();
    const std::string outName = outputDeviceId.empty() ? "default" : std::string (outputDeviceId);
    if (snd_pcm_open (&impl->playback, outName.c_str(), SND_PCM_STREAM_PLAYBACK, 0) < 0)
        return "ALSA: failed to open playback device " + outName;

    unsigned int rate = static_cast<unsigned int> (sampleRate > 0.0 ? sampleRate : 48000.0);
    snd_pcm_uframes_t period = static_cast<snd_pcm_uframes_t> (max (64, bufferSize));
    int outCh = 2;
    if (! configureAlsaPcm (impl->playback, rate, outCh, period))
    {
        outCh = 1;
        if (! configureAlsaPcm (impl->playback, rate, outCh, period))
        {
            close();
            return "ALSA: failed to configure playback parameters";
        }
    }
    impl->sampleRate = static_cast<double> (rate);
    impl->bufferSize = static_cast<int> (period);
    impl->outChannels = outCh;

    if (! inputDeviceId.empty())
    {
        const std::string inName (inputDeviceId);
        if (snd_pcm_open (&impl->capture, inName.c_str(), SND_PCM_STREAM_CAPTURE, 0) == 0)
        {
            unsigned int inRate = rate;
            snd_pcm_uframes_t inPeriod = period;
            if (configureAlsaPcm (impl->capture, inRate, 2, inPeriod))
                impl->inChannels = 2;
            else if (configureAlsaPcm (impl->capture, inRate, 1, inPeriod))
                impl->inChannels = 1;
            else
                { snd_pcm_close (impl->capture); impl->capture = nullptr; }
        }
    }

    impl->callback = callback;
    if (callback)
        callback->audioAboutToStart (impl->sampleRate, impl->bufferSize, impl->inChannels, impl->outChannels);

    impl->open.store (true, std::memory_order_release);
    impl->running.store (true, std::memory_order_release);
    impl->audioThread = std::thread ([this] { impl->threadLoop(); });
    return {};
}

void AudioDevice::close()
{
    impl->running.store (false, std::memory_order_release);
    if (impl->audioThread.joinable()) impl->audioThread.join();
    if (impl->playback) { snd_pcm_drop (impl->playback); snd_pcm_close (impl->playback); impl->playback = nullptr; }
    if (impl->capture)  { snd_pcm_drop (impl->capture);  snd_pcm_close (impl->capture);  impl->capture = nullptr; }
    if (impl->open.exchange (false, std::memory_order_acq_rel) && impl->callback)
        impl->callback->audioStopped();
    impl->callback = nullptr;
    impl->inChannels = 0;
    impl->outChannels = 0;
}

bool AudioDevice::isOpen() const noexcept              { return impl->open.load (std::memory_order_acquire); }
double AudioDevice::currentSampleRate() const noexcept { return impl->sampleRate; }
int AudioDevice::currentBufferSize() const noexcept    { return impl->bufferSize; }
int AudioDevice::activeInputChannels() const noexcept  { return impl->inChannels; }
int AudioDevice::activeOutputChannels() const noexcept { return impl->outChannels; }
int AudioDevice::inputLatencySamples() const noexcept  { return impl->inChannels > 0 ? impl->bufferSize : 0; }
int AudioDevice::outputLatencySamples() const noexcept { return impl->outChannels > 0 ? impl->bufferSize : 0; }

//==============================================================================
// Clean-room ALSA Sequencer MIDI Input & Output (with in-process virtual loopback
// fallback when /dev/snd/seq is unavailable on headless Linux environments)
namespace
{
    struct LoopbackBus
    {
        struct VPort
        {
            std::string id;
            std::string name;
            bool isOutput = false; // virtual output acts as readable source for MidiInput::openDevice
            MidiInputPort::Callback inputCb;
            std::atomic<bool>* inputRunning = nullptr;
            std::string targetId;
        };

        std::mutex mu;
        std::vector<VPort*> ports;
        std::atomic<int> nextId { 1 };

        static LoopbackBus& get()
        {
            static LoopbackBus bus;
            return bus;
        }

        void add (VPort* p)
        {
            std::lock_guard<std::mutex> lk (mu);
            ports.push_back (p);
        }

        void remove (VPort* p)
        {
            std::lock_guard<std::mutex> lk (mu);
            ports.erase (std::remove (ports.begin(), ports.end(), p), ports.end());
        }

        void appendSources (std::vector<MidiPortInfo>& out)
        {
            std::lock_guard<std::mutex> lk (mu);
            for (const auto* p : ports)
                if (p->isOutput && p->targetId.empty())
                    out.push_back ({ p->id, p->name });
        }

        void appendDestinations (std::vector<MidiPortInfo>& out)
        {
            std::lock_guard<std::mutex> lk (mu);
            for (const auto* p : ports)
                if (! p->isOutput && p->targetId.empty())
                    out.push_back ({ p->id, p->name });
        }

        void deliverFromSource (const std::string& sourceId, const MidiMessage& msg)
        {
            std::vector<MidiInputPort::Callback> cbs;
            {
                std::lock_guard<std::mutex> lk (mu);
                for (const auto* p : ports)
                    if (! p->isOutput && p->targetId == sourceId && p->inputCb
                        && (! p->inputRunning || p->inputRunning->load (std::memory_order_acquire)))
                        cbs.push_back (p->inputCb);
            }
            for (auto& cb : cbs)
                cb (msg);
        }

        void deliverToDestination (const std::string& destId, const MidiMessage& msg)
        {
            std::vector<MidiInputPort::Callback> cbs;
            {
                std::lock_guard<std::mutex> lk (mu);
                for (const auto* p : ports)
                    if (! p->isOutput && p->id == destId && p->inputCb
                        && (! p->inputRunning || p->inputRunning->load (std::memory_order_acquire)))
                        cbs.push_back (p->inputCb);
            }
            for (auto& cb : cbs)
                cb (msg);
        }
    };
}

struct MidiInputPort::Impl
{
    snd_seq_t* seq = nullptr;
    int portId = -1;
    MidiInputPort::Callback callback;
    std::atomic<bool> running { false };
    std::thread readerThread;
    std::unique_ptr<LoopbackBus::VPort> vport;
};

MidiInputPort::MidiInputPort() : impl (std::make_unique<Impl>()) {}
MidiInputPort::~MidiInputPort()
{
    stop();
    if (impl->vport) { LoopbackBus::get().remove (impl->vport.get()); impl->vport.reset(); }
    if (impl->seq) { snd_seq_close (impl->seq); impl->seq = nullptr; }
}

std::vector<MidiPortInfo> MidiInputPort::enumerateInputs()
{
    std::vector<MidiPortInfo> out;
    LoopbackBus::get().appendSources (out);
    snd_seq_t* seq = nullptr;
    if (snd_seq_open (&seq, "default", SND_SEQ_OPEN_DUPLEX, 0) < 0 || ! seq)
        return out;
    snd_seq_client_info_t* cinfo = nullptr;
    snd_seq_port_info_t* pinfo = nullptr;
    snd_seq_client_info_alloca (&cinfo);
    snd_seq_port_info_alloca (&pinfo);
    snd_seq_client_info_set_client (cinfo, -1);
    while (snd_seq_query_next_client (seq, cinfo) >= 0)
    {
        const int client = snd_seq_client_info_get_client (cinfo);
        snd_seq_port_info_set_client (pinfo, client);
        snd_seq_port_info_set_port (pinfo, -1);
        while (snd_seq_query_next_port (seq, pinfo) >= 0)
        {
            const unsigned int caps = snd_seq_port_info_get_capability (pinfo);
            if ((caps & (SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ)) == (SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ))
            {
                const int port = snd_seq_port_info_get_port (pinfo);
                out.push_back ({ std::to_string (client) + ":" + std::to_string (port), snd_seq_port_info_get_name (pinfo) });
            }
        }
    }
    snd_seq_close (seq);
    return out;
}

std::unique_ptr<MidiInputPort> MidiInputPort::openDevice (std::string_view id, Callback cb)
{
    if (id.starts_with ("vloop:"))
    {
        auto port = std::make_unique<MidiInputPort>();
        port->impl->callback = std::move (cb);
        auto vp = std::make_unique<LoopbackBus::VPort>();
        vp->id = "vloop_sub:" + std::to_string (LoopbackBus::get().nextId.fetch_add (1));
        vp->name = "Torqwave In";
        vp->isOutput = false;
        vp->inputCb = port->impl->callback;
        vp->inputRunning = &port->impl->running;
        vp->targetId = std::string (id);
        LoopbackBus::get().add (vp.get());
        port->impl->vport = std::move (vp);
        return port;
    }
    auto port = createVirtual ("Torqwave In", std::move (cb));
    if (! port) return nullptr;
    const auto colon = id.find (':');
    if (port->impl->seq && colon != std::string_view::npos)
    {
        const int client = std::stoi (std::string (id.substr (0, colon)));
        const int pnum   = std::stoi (std::string (id.substr (colon + 1)));
        snd_seq_connect_from (port->impl->seq, port->impl->portId, client, pnum);
    }
    return port;
}

std::unique_ptr<MidiInputPort> MidiInputPort::createVirtual (std::string_view name, Callback cb)
{
    auto port = std::make_unique<MidiInputPort>();
    if (snd_seq_open (&port->impl->seq, "default", SND_SEQ_OPEN_INPUT, SND_SEQ_NONBLOCK) < 0)
    {
        port->impl->seq = nullptr;
        port->impl->callback = std::move (cb);
        auto vp = std::make_unique<LoopbackBus::VPort>();
        vp->id = "vloop:" + std::to_string (LoopbackBus::get().nextId.fetch_add (1));
        vp->name = std::string (name);
        vp->isOutput = false;
        vp->inputCb = port->impl->callback;
        vp->inputRunning = &port->impl->running;
        LoopbackBus::get().add (vp.get());
        port->impl->vport = std::move (vp);
        return port;
    }
    snd_seq_set_client_name (port->impl->seq, "Torqwave");
    port->impl->portId = snd_seq_create_simple_port (port->impl->seq, std::string (name).c_str(),
        SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE, SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    if (port->impl->portId < 0) return nullptr;
    port->impl->callback = std::move (cb);
    return port;
}

void MidiInputPort::start()
{
    if (impl->running.exchange (true)) return;
    if (! impl->seq) return;
    impl->readerThread = std::thread ([this] {
        snd_midi_event_t* parser = nullptr;
        snd_midi_event_new (256, &parser);
        uint8_t buf[256];
        while (impl->running.load (std::memory_order_acquire))
        {
            snd_seq_event_t* ev = nullptr;
            while (snd_seq_event_input (impl->seq, &ev) > 0 && ev)
            {
                const long n = snd_midi_event_decode (parser, buf, sizeof (buf), ev);
                if (n > 0 && impl->callback)
                    impl->callback (MidiMessage (buf, static_cast<int> (n)));
                snd_seq_free_event (ev);
            }
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        }
        if (parser) snd_midi_event_free (parser);
    });
}

void MidiInputPort::stop()
{
    impl->running.store (false, std::memory_order_release);
    if (impl->readerThread.joinable()) impl->readerThread.join();
}

struct MidiOutputPort::Impl
{
    snd_seq_t* seq = nullptr;
    int portId = -1;
    snd_midi_event_t* encoder = nullptr;
    std::unique_ptr<LoopbackBus::VPort> vport;
};

MidiOutputPort::MidiOutputPort() : impl (std::make_unique<Impl>()) {}
MidiOutputPort::~MidiOutputPort()
{
    if (impl->vport) { LoopbackBus::get().remove (impl->vport.get()); impl->vport.reset(); }
    if (impl->encoder) snd_midi_event_free (impl->encoder);
    if (impl->seq)     snd_seq_close (impl->seq);
}

std::vector<MidiPortInfo> MidiOutputPort::enumerateOutputs()
{
    std::vector<MidiPortInfo> out;
    LoopbackBus::get().appendDestinations (out);
    snd_seq_t* seq = nullptr;
    if (snd_seq_open (&seq, "default", SND_SEQ_OPEN_DUPLEX, 0) < 0 || ! seq)
        return out;
    snd_seq_client_info_t* cinfo = nullptr;
    snd_seq_port_info_t* pinfo = nullptr;
    snd_seq_client_info_alloca (&cinfo);
    snd_seq_port_info_alloca (&pinfo);
    snd_seq_client_info_set_client (cinfo, -1);
    while (snd_seq_query_next_client (seq, cinfo) >= 0)
    {
        const int client = snd_seq_client_info_get_client (cinfo);
        snd_seq_port_info_set_client (pinfo, client);
        snd_seq_port_info_set_port (pinfo, -1);
        while (snd_seq_query_next_port (seq, pinfo) >= 0)
        {
            const unsigned int caps = snd_seq_port_info_get_capability (pinfo);
            if ((caps & (SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE)) == (SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE))
            {
                const int port = snd_seq_port_info_get_port (pinfo);
                out.push_back ({ std::to_string (client) + ":" + std::to_string (port), snd_seq_port_info_get_name (pinfo) });
            }
        }
    }
    snd_seq_close (seq);
    return out;
}

std::unique_ptr<MidiOutputPort> MidiOutputPort::openDevice (std::string_view id)
{
    if (id.starts_with ("vloop:"))
    {
        auto port = std::make_unique<MidiOutputPort>();
        auto vp = std::make_unique<LoopbackBus::VPort>();
        vp->id = "vloop_out:" + std::to_string (LoopbackBus::get().nextId.fetch_add (1));
        vp->name = "Torqwave Out";
        vp->isOutput = true;
        vp->targetId = std::string (id);
        LoopbackBus::get().add (vp.get());
        port->impl->vport = std::move (vp);
        return port;
    }
    auto port = createVirtual ("Torqwave Out");
    if (! port) return nullptr;
    const auto colon = id.find (':');
    if (port->impl->seq && colon != std::string_view::npos)
    {
        const int client = std::stoi (std::string (id.substr (0, colon)));
        const int pnum   = std::stoi (std::string (id.substr (colon + 1)));
        snd_seq_connect_to (port->impl->seq, port->impl->portId, client, pnum);
    }
    return port;
}

std::unique_ptr<MidiOutputPort> MidiOutputPort::createVirtual (std::string_view name)
{
    auto port = std::make_unique<MidiOutputPort>();
    if (snd_seq_open (&port->impl->seq, "default", SND_SEQ_OPEN_OUTPUT, 0) < 0)
    {
        port->impl->seq = nullptr;
        auto vp = std::make_unique<LoopbackBus::VPort>();
        vp->id = "vloop:" + std::to_string (LoopbackBus::get().nextId.fetch_add (1));
        vp->name = std::string (name);
        vp->isOutput = true;
        LoopbackBus::get().add (vp.get());
        port->impl->vport = std::move (vp);
        return port;
    }
    snd_seq_set_client_name (port->impl->seq, "Torqwave");
    port->impl->portId = snd_seq_create_simple_port (port->impl->seq, std::string (name).c_str(),
        SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ, SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    if (port->impl->portId < 0) return nullptr;
    snd_midi_event_new (256, &port->impl->encoder);
    return port;
}

void MidiOutputPort::sendMessageNow (const MidiMessage& msg)
{
    if (msg.getRawDataSize() <= 0) return;
    if (impl->vport)
    {
        if (! impl->vport->targetId.empty())
            LoopbackBus::get().deliverToDestination (impl->vport->targetId, msg);
        else
            LoopbackBus::get().deliverFromSource (impl->vport->id, msg);
        return;
    }
    if (! impl->seq || ! impl->encoder) return;
    snd_seq_event_t ev;
    snd_seq_ev_clear (&ev);
    snd_seq_ev_set_source (&ev, static_cast<unsigned char> (impl->portId));
    snd_seq_ev_set_subs (&ev);
    snd_seq_ev_set_direct (&ev);
    if (snd_midi_event_encode (impl->encoder, msg.getRawData(), static_cast<long> (msg.getRawDataSize()), &ev) > 0)
    {
        snd_seq_event_output_direct (impl->seq, &ev);
        snd_seq_drain_output (impl->seq);
    }
}
}
#endif
