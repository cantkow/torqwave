#include "tq/Http.h"

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <dlfcn.h>
#include <mutex>
#include <thread>

namespace tq
{
namespace
{
    // Minimal C ABI definitions for system libcurl.so.4 loaded lazily via dlopen
    struct CurlSlist;
    using CurlEasy = void;

    constexpr int kCurlOptUrl             = 10002;
    constexpr int kCurlOptHttpHeader      = 10023;
    constexpr int kCurlOptWriteFunction   = 20011;
    constexpr int kCurlOptWriteData       = 10001;
    constexpr int kCurlOptHeaderFunction  = 20079;
    constexpr int kCurlOptHeaderData      = 10029;
    constexpr int kCurlOptPostFields      = 10015;
    constexpr int kCurlOptPostFieldSize   = 60;
    constexpr int kCurlOptConnectTimeoutMs = 156;
    constexpr int kCurlOptNoSignal        = 99;
    constexpr int kCurlOptFollowLocation  = 52;
    constexpr int kCurlOptCustomRequest   = 10036;
    constexpr int kCurlOptNoProgress      = 43;
    constexpr int kCurlOptXferInfoFn      = 20219;
    constexpr int kCurlOptXferInfoData    = 10057;
    constexpr int kCurlInfoResponseCode   = 0x200002;

    struct CurlApi
    {
        void* handle = nullptr;
        CurlEasy* (*easyInit)() = nullptr;
        void (*easyCleanup) (CurlEasy*) = nullptr;
        int (*easySetopt) (CurlEasy*, int, ...) = nullptr;
        int (*easyPerform) (CurlEasy*) = nullptr;
        int (*easyGetinfo) (CurlEasy*, int, ...) = nullptr;
        CurlSlist* (*slistAppend) (CurlSlist*, const char*) = nullptr;
        void (*slistFreeAll) (CurlSlist*) = nullptr;

        bool load()
        {
            if (easyInit != nullptr)
                return true;

            for (const char* name : { "libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so" })
            {
                handle = dlopen (name, RTLD_LAZY);
                if (handle != nullptr)
                    break;
            }
            if (! handle)
                return false;

            auto sym = [this] (auto& fn, const char* s) {
                fn = reinterpret_cast<std::decay_t<decltype(fn)>> (dlsym (handle, s));
                return fn != nullptr;
            };

            return sym (easyInit, "curl_easy_init")
                && sym (easyCleanup, "curl_easy_cleanup")
                && sym (easySetopt, "curl_easy_setopt")
                && sym (easyPerform, "curl_easy_perform")
                && sym (easyGetinfo, "curl_easy_getinfo")
                && sym (slistAppend, "curl_slist_append")
                && sym (slistFreeAll, "curl_slist_free_all");
        }
    };

    CurlApi& curlApi()
    {
        static CurlApi api;
        return api;
    }
}

struct HttpStream::Impl
{
    Request req;
    std::mutex mu;
    std::condition_variable cv;
    std::deque<uint8_t> queue;
    std::thread worker;
    int statusCode = 0;
    bool headersReady = false;
    bool finished = false;
    std::atomic<bool> cancelled { false };

    static int onProgress (void* userdata, int64_t, int64_t, int64_t, int64_t)
    {
        auto* self = static_cast<Impl*> (userdata);
        return (self && self->cancelled.load()) ? 1 : 0;
    }

    static size_t onHeader (char* ptr, size_t size, size_t nmemb, void* userdata)
    {
        auto* self = static_cast<Impl*> (userdata);
        if (self->cancelled.load())
            return 0;

        const size_t total = size * nmemb;
        std::string_view line (ptr, total);
        if (line.starts_with ("HTTP/"))
        {
            const size_t sp = line.find (' ');
            if (sp != std::string_view::npos && sp + 4 <= line.size())
            {
                std::lock_guard<std::mutex> lock (self->mu);
                self->statusCode = std::atoi (std::string (line.substr (sp + 1, 3)).c_str());
            }
        }
        else if (line == "\r\n" || line == "\n")
        {
            std::lock_guard<std::mutex> lock (self->mu);
            if (self->statusCode > 0 && self->statusCode != 100)
            {
                self->headersReady = true;
                self->cv.notify_all();
            }
        }
        return total;
    }

    static size_t onWrite (char* ptr, size_t size, size_t nmemb, void* userdata)
    {
        auto* self = static_cast<Impl*> (userdata);
        if (self->cancelled.load())
            return 0;

        const size_t total = size * nmemb;
        const auto* bytes = reinterpret_cast<const uint8_t*> (ptr);
        std::lock_guard<std::mutex> lock (self->mu);
        self->headersReady = true;
        self->queue.insert (self->queue.end(), bytes, bytes + total);
        self->cv.notify_all();
        return total;
    }
};

HttpStream::HttpStream (Request request)
    : impl (std::make_unique<Impl>())
{
    impl->req = std::move (request);
}

HttpStream::~HttpStream()
{
    cancel();
    if (impl->worker.joinable())
        impl->worker.join();
}

bool HttpStream::connect()
{
    if (impl->cancelled.load())
        return false;

    auto& api = curlApi();
    if (! api.load())
        return false;

    impl->worker = std::thread ([this, &api] {
        CurlEasy* curl = api.easyInit();
        CurlSlist* slist = nullptr;
        if (curl != nullptr)
        {
            api.easySetopt (curl, kCurlOptUrl, impl->req.url.c_str());
            api.easySetopt (curl, kCurlOptNoSignal, 1L);
            api.easySetopt (curl, kCurlOptFollowLocation, 1L);
            api.easySetopt (curl, kCurlOptConnectTimeoutMs, static_cast<long> (impl->req.timeoutMs));
            api.easySetopt (curl, kCurlOptHeaderFunction, &Impl::onHeader);
            api.easySetopt (curl, kCurlOptHeaderData, impl.get());
            api.easySetopt (curl, kCurlOptWriteFunction, &Impl::onWrite);
            api.easySetopt (curl, kCurlOptWriteData, impl.get());
            api.easySetopt (curl, kCurlOptNoProgress, 0L);
            api.easySetopt (curl, kCurlOptXferInfoFn, &Impl::onProgress);
            api.easySetopt (curl, kCurlOptXferInfoData, impl.get());

            if (impl->req.method != "GET")
                api.easySetopt (curl, kCurlOptCustomRequest, impl->req.method.c_str());

            if (! impl->req.body.empty())
            {
                api.easySetopt (curl, kCurlOptPostFields, impl->req.body.data());
                api.easySetopt (curl, kCurlOptPostFieldSize, static_cast<long> (impl->req.body.size()));
            }

            for (const auto& [k, v] : impl->req.headers)
            {
                const std::string line = k + ": " + v;
                slist = api.slistAppend (slist, line.c_str());
            }
            if (slist != nullptr)
                api.easySetopt (curl, kCurlOptHttpHeader, slist);

            api.easyPerform (curl);

            long code = 0;
            api.easyGetinfo (curl, kCurlInfoResponseCode, &code);
            {
                std::lock_guard<std::mutex> lock (impl->mu);
                if (code > 0)
                    impl->statusCode = static_cast<int> (code);
            }

            if (slist != nullptr)
                api.slistFreeAll (slist);
            api.easyCleanup (curl);
        }

        std::lock_guard<std::mutex> lock (impl->mu);
        impl->headersReady = true;
        impl->finished = true;
        impl->cv.notify_all();
    });

    std::unique_lock<std::mutex> lock (impl->mu);
    impl->cv.wait (lock, [this] {
        return impl->headersReady || impl->finished || impl->cancelled.load();
    });

    return ! impl->cancelled.load() && impl->statusCode > 0;
}

int HttpStream::getStatusCode() const noexcept
{
    std::lock_guard<std::mutex> lock (impl->mu);
    return impl->statusCode;
}

int HttpStream::read (void* dest, size_t maxBytes)
{
    if (maxBytes == 0 || dest == nullptr)
        return 0;

    std::unique_lock<std::mutex> lock (impl->mu);
    impl->cv.wait (lock, [this] {
        return ! impl->queue.empty() || impl->finished || impl->cancelled.load();
    });

    if (impl->cancelled.load() || impl->queue.empty())
    {
        eof = true;
        return 0;
    }

    const size_t n = std::min (maxBytes, impl->queue.size());
    auto* out = static_cast<uint8_t*> (dest);
    for (size_t i = 0; i < n; ++i)
    {
        out[i] = impl->queue.front();
        impl->queue.pop_front();
    }
    return static_cast<int> (n);
}

std::string HttpStream::readNextLine()
{
    while (true)
    {
        const size_t nl = lineBuffer.find ('\n');
        if (nl != std::string::npos)
        {
            std::string line = lineBuffer.substr (0, nl);
            lineBuffer.erase (0, nl + 1);
            if (! line.empty() && line.back() == '\r')
                line.pop_back();
            return line;
        }
        char chunk[4096];
        const int got = read (chunk, sizeof (chunk));
        if (got <= 0)
        {
            std::string rem = std::move (lineBuffer);
            lineBuffer.clear();
            if (! rem.empty() && rem.back() == '\r')
                rem.pop_back();
            return rem;
        }
        lineBuffer.append (chunk, static_cast<size_t> (got));
    }
}

std::string HttpStream::readEntireStreamAsString()
{
    std::string out = std::move (lineBuffer);
    lineBuffer.clear();
    char chunk[8192];
    while (true)
    {
        const int got = read (chunk, sizeof (chunk));
        if (got <= 0) break;
        out.append (chunk, static_cast<size_t> (got));
    }
    return out;
}

bool HttpStream::isExhausted() const noexcept
{
    if (! lineBuffer.empty())
        return false;
    if (eof || impl->cancelled.load())
        return true;
    std::lock_guard<std::mutex> lock (impl->mu);
    return impl->finished && impl->queue.empty();
}

void HttpStream::cancel() noexcept
{
    impl->cancelled.store (true);
    std::lock_guard<std::mutex> lock (impl->mu);
    impl->finished = true;
    impl->cv.notify_all();
}

bool HttpStream::isCancelled() const noexcept { return impl->cancelled.load(); }
}
