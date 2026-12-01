#include "tq/AudioDevices.h"
#include "tq/Math.h"

#if defined(_WIN32)
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmsystem.h>

#include <atomic>
#include <cstring>
#include <thread>
#include <vector>

namespace tq
{
namespace
{
    std::string wideToUtf8 (const wchar_t* ws)
    {
        if (! ws || ! ws[0]) return {};
        const int len = WideCharToMultiByte (CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
        if (len <= 1) return {};
        std::string out (static_cast<size_t> (len - 1), '\0');
        WideCharToMultiByte (CP_UTF8, 0, ws, -1, out.data(), len, nullptr, nullptr);
        return out;
    }

    std::wstring utf8ToWide (std::string_view s)
    {
        if (s.empty()) return {};
        const int len = MultiByteToWideChar (CP_UTF8, 0, s.data(), static_cast<int> (s.size()), nullptr, 0);
        if (len <= 0) return {};
        std::wstring out (static_cast<size_t> (len), L'\0');
        MultiByteToWideChar (CP_UTF8, 0, s.data(), static_cast<int> (s.size()), out.data(), len);
        return out;
    }

    struct ScopedComInit
    {
        HRESULT hr = E_FAIL;
        ScopedComInit() { hr = CoInitializeEx (nullptr, COINIT_MULTITHREADED); }
        ~ScopedComInit() { if (SUCCEEDED (hr)) CoUninitialize(); }
    };

    std::string deviceFriendlyName (IMMDevice* dev)
    {
        IPropertyStore* props = nullptr;
        if (FAILED (dev->OpenPropertyStore (STGM_READ, &props)) || ! props)
            return {};
        PROPVARIANT varName;
        PropVariantInit (&varName);
        std::string result;
        if (SUCCEEDED (props->GetValue (PKEY_Device_FriendlyName, &varName)) && varName.vt == VT_LPWSTR)
            result = wideToUtf8 (varName.pwszVal);
        PropVariantClear (&varName);
        props->Release();
        return result;
    }
}

struct AudioDevice::Impl
{
    IMMDevice* renderDev = nullptr;
    IAudioClient* renderClient = nullptr;
    IAudioRenderClient* renderSvc = nullptr;
    HANDLE renderEvent = nullptr;

    IMMDevice* captureDev = nullptr;
    IAudioClient* captureClient = nullptr;
    IAudioCaptureClient* captureSvc = nullptr;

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
        ScopedComInit com;
        SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);

        std::vector<std::vector<float>> outBufs (static_cast<size_t> (max (1, outChannels)),
                                                 std::vector<float> (static_cast<size_t> (bufferSize), 0.0f));
        std::vector<std::vector<float>> inBufs (static_cast<size_t> (max (1, inChannels)),
                                                std::vector<float> (static_cast<size_t> (bufferSize), 0.0f));
        std::vector<float*> outPtrs (static_cast<size_t> (outChannels));
        std::vector<const float*> inPtrs (static_cast<size_t> (inChannels));
        for (int c = 0; c < outChannels; ++c) outPtrs[static_cast<size_t> (c)] = outBufs[static_cast<size_t> (c)].data();
        for (int c = 0; c < inChannels; ++c)  inPtrs[static_cast<size_t> (c)]  = inBufs[static_cast<size_t> (c)].data();

        while (running.load (std::memory_order_acquire))
        {
            if (WaitForSingleObject (renderEvent, 100) != WAIT_OBJECT_0)
                continue;
            if (! running.load (std::memory_order_acquire))
                break;

            UINT32 padding = 0;
            if (FAILED (renderClient->GetCurrentPadding (&padding)))
                break;
            const int avail = max (0, bufferSize - static_cast<int> (padding));
            if (avail <= 0)
                continue;

            for (int c = 0; c < inChannels; ++c)
                std::memset (inBufs[static_cast<size_t> (c)].data(), 0, static_cast<size_t> (avail) * sizeof (float));

            if (captureSvc && inChannels > 0)
            {
                UINT32 pktFrames = 0;
                int captured = 0;
                while (captured < avail && SUCCEEDED (captureSvc->GetNextPacketSize (&pktFrames)) && pktFrames > 0)
                {
                    BYTE* data = nullptr;
                    UINT32 numFrames = 0;
                    DWORD flags = 0;
                    if (FAILED (captureSvc->GetBuffer (&data, &numFrames, &flags, nullptr, nullptr)))
                        break;
                    const int take = min (static_cast<int> (numFrames), avail - captured);
                    if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) == 0 && data)
                    {
                        const auto* f = reinterpret_cast<const float*> (data);
                        for (int i = 0; i < take; ++i)
                            for (int c = 0; c < inChannels; ++c)
                                inBufs[static_cast<size_t> (c)][static_cast<size_t> (captured + i)] = f[i * inChannels + c];
                    }
                    captureSvc->ReleaseBuffer (numFrames);
                    captured += take;
                }
            }

            for (int c = 0; c < outChannels; ++c)
                std::memset (outBufs[static_cast<size_t> (c)].data(), 0, static_cast<size_t> (avail) * sizeof (float));

            if (callback)
                callback->audioProcess (inChannels > 0 ? inPtrs.data() : nullptr, inChannels,
                                        outChannels > 0 ? outPtrs.data() : nullptr, outChannels, avail);

            BYTE* renderData = nullptr;
            if (SUCCEEDED (renderSvc->GetBuffer (static_cast<UINT32> (avail), &renderData)) && renderData)
            {
                auto* dst = reinterpret_cast<float*> (renderData);
                for (int i = 0; i < avail; ++i)
                    for (int c = 0; c < outChannels; ++c)
                        dst[i * outChannels + c] = outBufs[static_cast<size_t> (c)][static_cast<size_t> (i)];
                renderSvc->ReleaseBuffer (static_cast<UINT32> (avail), 0);
            }
        }
    }
};

AudioDevice::AudioDevice() : impl (std::make_unique<Impl>()) {}
AudioDevice::~AudioDevice() { close(); }

std::vector<AudioDeviceInfo> AudioDevice::enumerateDevices()
{
    std::vector<AudioDeviceInfo> result;
    ScopedComInit com;
    IMMDeviceEnumerator* enumerator = nullptr;
    if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof (IMMDeviceEnumerator), reinterpret_cast<void**> (&enumerator))) || ! enumerator)
        return result;

    auto collect = [&] (EDataFlow flow) {
        std::string defId;
        IMMDevice* defDev = nullptr;
        if (SUCCEEDED (enumerator->GetDefaultAudioEndpoint (flow, eConsole, &defDev)) && defDev)
        {
            LPWSTR wid = nullptr;
            if (SUCCEEDED (defDev->GetId (&wid)) && wid) { defId = wideToUtf8 (wid); CoTaskMemFree (wid); }
            defDev->Release();
        }

        IMMDeviceCollection* col = nullptr;
        if (FAILED (enumerator->EnumAudioEndpoints (flow, DEVICE_STATE_ACTIVE, &col)) || ! col)
            return;
        UINT count = 0;
        col->GetCount (&count);
        for (UINT i = 0; i < count; ++i)
        {
            IMMDevice* dev = nullptr;
            if (FAILED (col->Item (i, &dev)) || ! dev) continue;
            LPWSTR wid = nullptr;
            std::string id;
            if (SUCCEEDED (dev->GetId (&wid)) && wid) { id = wideToUtf8 (wid); CoTaskMemFree (wid); }
            AudioDeviceInfo info;
            info.id = id;
            info.name = deviceFriendlyName (dev);
            info.isDefaultOutput = (flow == eRender && id == defId);
            info.isDefaultInput  = (flow == eCapture && id == defId);
            info.sampleRates = { 44100.0, 48000.0, 88200.0, 96000.0 };
            info.bufferSizes = { 128, 256, 512, 1024 };

            IAudioClient* ac = nullptr;
            if (SUCCEEDED (dev->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**> (&ac))) && ac)
            {
                WAVEFORMATEX* mix = nullptr;
                if (SUCCEEDED (ac->GetMixFormat (&mix)) && mix)
                {
                    if (flow == eRender)  info.outputChannels = mix->nChannels;
                    if (flow == eCapture) info.inputChannels  = mix->nChannels;
                    info.sampleRates = { static_cast<double> (mix->nSamplesPerSec) };
                    CoTaskMemFree (mix);
                }
                ac->Release();
            }
            dev->Release();
            result.push_back (std::move (info));
        }
        col->Release();
    };

    collect (eRender);
    collect (eCapture);
    enumerator->Release();
    return result;
}

std::string AudioDevice::open (std::string_view outputDeviceId, std::string_view inputDeviceId,
                               double sampleRate, int bufferSize, AudioCallback* callback)
{
    close();
    ScopedComInit com;
    IMMDeviceEnumerator* enumerator = nullptr;
    if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof (IMMDeviceEnumerator), reinterpret_cast<void**> (&enumerator))) || ! enumerator)
        return "WASAPI: failed to create MMDeviceEnumerator";

    HRESULT hr = E_FAIL;
    if (! outputDeviceId.empty())
    {
        const auto wid = utf8ToWide (outputDeviceId);
        hr = enumerator->GetDevice (wid.c_str(), &impl->renderDev);
    }
    else
    {
        hr = enumerator->GetDefaultAudioEndpoint (eRender, eConsole, &impl->renderDev);
    }
    if (FAILED (hr) || ! impl->renderDev)
    {
        enumerator->Release();
        return "WASAPI: output device not found";
    }

    if (FAILED (impl->renderDev->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr,
                                           reinterpret_cast<void**> (&impl->renderClient))))
    {
        enumerator->Release();
        close();
        return "WASAPI: activate render IAudioClient failed";
    }

    WAVEFORMATEX* mixFmt = nullptr;
    if (FAILED (impl->renderClient->GetMixFormat (&mixFmt)) || ! mixFmt)
    {
        enumerator->Release();
        close();
        return "WASAPI: GetMixFormat failed";
    }

    const REFERENCE_TIME hnsDur = static_cast<REFERENCE_TIME> (
        (static_cast<double> (max (128, bufferSize)) / static_cast<double> (mixFmt->nSamplesPerSec)) * 10000000.0);
    hr = impl->renderClient->Initialize (AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                         hnsDur, 0, mixFmt, nullptr);
    impl->sampleRate = static_cast<double> (mixFmt->nSamplesPerSec);
    impl->outChannels = mixFmt->nChannels;
    CoTaskMemFree (mixFmt);
    (void) sampleRate;

    if (FAILED (hr))
    {
        enumerator->Release();
        close();
        return "WASAPI: render Initialize failed";
    }

    UINT32 actualFrames = 0;
    impl->renderClient->GetBufferSize (&actualFrames);
    impl->bufferSize = static_cast<int> (max (64u, actualFrames));
    impl->renderEvent = CreateEventW (nullptr, FALSE, FALSE, nullptr);
    impl->renderClient->SetEventHandle (impl->renderEvent);
    impl->renderClient->GetService (__uuidof (IAudioRenderClient), reinterpret_cast<void**> (&impl->renderSvc));

    // Optional capture device (also falls back to default capture when empty)
    if (! inputDeviceId.empty())
    {
        const auto wid = utf8ToWide (inputDeviceId);
        if (FAILED (enumerator->GetDevice (wid.c_str(), &impl->captureDev)) || ! impl->captureDev)
        {
            // Also allow matching by friendly device name
            IMMDeviceCollection* col = nullptr;
            if (SUCCEEDED (enumerator->EnumAudioEndpoints (eCapture, DEVICE_STATE_ACTIVE, &col)) && col)
            {
                UINT count = 0;
                col->GetCount (&count);
                for (UINT i = 0; i < count && ! impl->captureDev; ++i)
                {
                    IMMDevice* d = nullptr;
                    if (SUCCEEDED (col->Item (i, &d)) && d)
                    {
                        if (deviceFriendlyName (d) == inputDeviceId)
                            impl->captureDev = d;
                        else
                            d->Release();
                    }
                }
                col->Release();
            }
        }
    }
    if (impl->captureDev)
    {
        if (SUCCEEDED (impl->captureDev->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr,
                                                   reinterpret_cast<void**> (&impl->captureClient))) && impl->captureClient)
        {
            WAVEFORMATEX* capFmt = nullptr;
            if (SUCCEEDED (impl->captureClient->GetMixFormat (&capFmt)) && capFmt)
            {
                if (SUCCEEDED (impl->captureClient->Initialize (AUDCLNT_SHAREMODE_SHARED, 0, hnsDur, 0, capFmt, nullptr)))
                {
                    impl->inChannels = capFmt->nChannels;
                    impl->captureClient->GetService (__uuidof (IAudioCaptureClient), reinterpret_cast<void**> (&impl->captureSvc));
                    impl->captureClient->Start();
                }
                CoTaskMemFree (capFmt);
            }
        }
    }
    enumerator->Release();

    impl->callback = callback;
    if (callback)
        callback->audioAboutToStart (impl->sampleRate, impl->bufferSize, impl->inChannels, impl->outChannels);

    impl->open.store (true, std::memory_order_release);
    impl->running.store (true, std::memory_order_release);
    impl->renderClient->Start();
    impl->audioThread = std::thread ([this] { impl->threadLoop(); });
    return {};
}

void AudioDevice::close()
{
    impl->running.store (false, std::memory_order_release);
    if (impl->renderEvent) SetEvent (impl->renderEvent);
    if (impl->audioThread.joinable()) impl->audioThread.join();

    if (impl->renderClient) { impl->renderClient->Stop(); impl->renderClient->Release(); impl->renderClient = nullptr; }
    if (impl->renderSvc)    { impl->renderSvc->Release(); impl->renderSvc = nullptr; }
    if (impl->renderDev)    { impl->renderDev->Release(); impl->renderDev = nullptr; }
    if (impl->renderEvent)  { CloseHandle (impl->renderEvent); impl->renderEvent = nullptr; }

    if (impl->captureClient) { impl->captureClient->Stop(); impl->captureClient->Release(); impl->captureClient = nullptr; }
    if (impl->captureSvc)    { impl->captureSvc->Release(); impl->captureSvc = nullptr; }
    if (impl->captureDev)    { impl->captureDev->Release(); impl->captureDev = nullptr; }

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
// Clean-room WinMM MIDI Input & Output
struct MidiInputPort::Impl
{
    HMIDIIN handle = nullptr;
    MidiInputPort::Callback callback;
    bool started = false;

    static void CALLBACK midiInProc (HMIDIIN, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2)
    {
        auto* self = reinterpret_cast<Impl*> (inst);
        if (! self || ! self->callback) return;
        if (msg == MIM_DATA)
        {
            const uint8_t b[3] = {
                static_cast<uint8_t> (p1 & 0xff),
                static_cast<uint8_t> ((p1 >> 8) & 0xff),
                static_cast<uint8_t> ((p1 >> 16) & 0xff)
            };
            const int len = MidiMessage::getMessageLengthFromFirstByte (b[0]);
            if (len > 0)
            {
                MidiMessage m (b, len);
                m.setTimeStamp (static_cast<double> (p2) * 0.001);
                self->callback (m);
            }
        }
    }
};

MidiInputPort::MidiInputPort() : impl (std::make_unique<Impl>()) {}
MidiInputPort::~MidiInputPort()
{
    stop();
    if (impl->handle) { midiInClose (impl->handle); impl->handle = nullptr; }
}

std::vector<MidiPortInfo> MidiInputPort::enumerateInputs()
{
    std::vector<MidiPortInfo> out;
    const UINT n = midiInGetNumDevs();
    for (UINT i = 0; i < n; ++i)
    {
        MIDIINCAPSW caps {};
        if (midiInGetDevCapsW (i, &caps, sizeof (caps)) == MMSYSERR_NOERROR)
            out.push_back ({ "winmm-in-" + std::to_string (i), wideToUtf8 (caps.szPname) });
    }
    return out;
}

std::unique_ptr<MidiInputPort> MidiInputPort::openDevice (std::string_view id, Callback cb)
{
    const auto all = enumerateInputs();
    for (UINT i = 0; i < all.size(); ++i)
    {
        if (all[i].id == id || all[i].name == id)
        {
            auto port = std::make_unique<MidiInputPort>();
            port->impl->callback = std::move (cb);
            if (midiInOpen (&port->impl->handle, i, reinterpret_cast<DWORD_PTR> (&Impl::midiInProc),
                            reinterpret_cast<DWORD_PTR> (port->impl.get()), CALLBACK_FUNCTION) == MMSYSERR_NOERROR)
                return port;
        }
    }
    return nullptr;
}

std::unique_ptr<MidiInputPort> MidiInputPort::createVirtual (std::string_view, Callback) { return nullptr; }
void MidiInputPort::start() { if (impl->handle && ! impl->started) { midiInStart (impl->handle); impl->started = true; } }
void MidiInputPort::stop()  { if (impl->handle && impl->started)   { midiInStop (impl->handle); impl->started = false; } }

struct MidiOutputPort::Impl
{
    HMIDIOUT handle = nullptr;
};

MidiOutputPort::MidiOutputPort() : impl (std::make_unique<Impl>()) {}
MidiOutputPort::~MidiOutputPort()
{
    if (impl->handle) { midiOutClose (impl->handle); impl->handle = nullptr; }
}

std::vector<MidiPortInfo> MidiOutputPort::enumerateOutputs()
{
    std::vector<MidiPortInfo> out;
    const UINT n = midiOutGetNumDevs();
    for (UINT i = 0; i < n; ++i)
    {
        MIDIOUTCAPSW caps {};
        if (midiOutGetDevCapsW (i, &caps, sizeof (caps)) == MMSYSERR_NOERROR)
            out.push_back ({ "winmm-out-" + std::to_string (i), wideToUtf8 (caps.szPname) });
    }
    return out;
}

std::unique_ptr<MidiOutputPort> MidiOutputPort::openDevice (std::string_view id)
{
    const auto all = enumerateOutputs();
    for (UINT i = 0; i < all.size(); ++i)
    {
        if (all[i].id == id || all[i].name == id)
        {
            auto port = std::make_unique<MidiOutputPort>();
            if (midiOutOpen (&port->impl->handle, i, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR)
                return port;
        }
    }
    return nullptr;
}

std::unique_ptr<MidiOutputPort> MidiOutputPort::createVirtual (std::string_view) { return nullptr; }

void MidiOutputPort::sendMessageNow (const MidiMessage& msg)
{
    const int n = msg.getRawDataSize();
    const uint8_t* raw = msg.getRawData();
    if (! impl->handle || n <= 0 || ! raw) return;
    if (n <= 3)
    {
        DWORD packed = raw[0];
        if (n > 1) packed |= (static_cast<DWORD> (raw[1]) << 8);
        if (n > 2) packed |= (static_cast<DWORD> (raw[2]) << 16);
        midiOutShortMsg (impl->handle, packed);
    }
    else
    {
        MIDIHDR hdr {};
        hdr.lpData = reinterpret_cast<LPSTR> (const_cast<uint8_t*> (raw));
        hdr.dwBufferLength = static_cast<DWORD> (n);
        midiOutPrepareHeader (impl->handle, &hdr, sizeof (hdr));
        midiOutLongMsg (impl->handle, &hdr, sizeof (hdr));
        midiOutUnprepareHeader (impl->handle, &hdr, sizeof (hdr));
    }
}
}
#endif
