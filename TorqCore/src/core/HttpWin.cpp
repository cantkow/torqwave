#include "tq/Http.h"

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")

#include <mutex>

namespace tq
{
namespace
{
    std::wstring toWide (std::string_view utf8)
    {
        if (utf8.empty()) return {};
        const int n = MultiByteToWideChar (CP_UTF8, 0, utf8.data(), static_cast<int> (utf8.size()), nullptr, 0);
        if (n <= 0) return {};
        std::wstring out (static_cast<size_t> (n), L'\0');
        MultiByteToWideChar (CP_UTF8, 0, utf8.data(), static_cast<int> (utf8.size()), out.data(), n);
        return out;
    }
}

struct HttpStream::Impl
{
    Request req;
    std::mutex mu;
    HINTERNET hSession = nullptr;
    HINTERNET hConnect = nullptr;
    HINTERNET hRequest = nullptr;
    int statusCode = 0;
    std::atomic<bool> cancelled { false };
    bool finished = false;

    void closeHandles() noexcept
    {
        std::lock_guard<std::mutex> lock (mu);
        if (hRequest) { WinHttpCloseHandle (hRequest); hRequest = nullptr; }
        if (hConnect) { WinHttpCloseHandle (hConnect); hConnect = nullptr; }
        if (hSession) { WinHttpCloseHandle (hSession); hSession = nullptr; }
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
}

bool HttpStream::connect()
{
    if (impl->cancelled.load())
        return false;

    const std::wstring wUrl = toWide (impl->req.url);
    URL_COMPONENTS comps {};
    comps.dwStructSize = sizeof (comps);
    wchar_t hostBuf[256] {};
    wchar_t pathBuf[2048] {};
    comps.lpszHostName     = hostBuf;
    comps.dwHostNameLength = 256;
    comps.lpszUrlPath      = pathBuf;
    comps.dwUrlPathLength  = 2048;

    if (! WinHttpCrackUrl (wUrl.c_str(), static_cast<DWORD> (wUrl.size()), 0, &comps))
        return false;

    HINTERNET hSess = WinHttpOpen (L"Torqwave/TorqCore", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                   WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (! hSess)
        return false;

    WinHttpSetTimeouts (hSess, impl->req.timeoutMs, impl->req.timeoutMs, impl->req.timeoutMs, impl->req.timeoutMs);

    HINTERNET hConn = WinHttpConnect (hSess, comps.lpszHostName, comps.nPort, 0);
    if (! hConn)
    {
        WinHttpCloseHandle (hSess);
        return false;
    }

    const std::wstring wMethod = toWide (impl->req.method);
    const DWORD flags = (comps.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest (hConn, wMethod.c_str(), comps.lpszUrlPath,
                                         nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (! hReq)
    {
        WinHttpCloseHandle (hConn);
        WinHttpCloseHandle (hSess);
        return false;
    }

    {
        std::lock_guard<std::mutex> lock (impl->mu);
        if (impl->cancelled.load())
        {
            WinHttpCloseHandle (hReq);
            WinHttpCloseHandle (hConn);
            WinHttpCloseHandle (hSess);
            return false;
        }
        impl->hSession = hSess;
        impl->hConnect = hConn;
        impl->hRequest = hReq;
    }

    std::wstring hdrs;
    for (const auto& [k, v] : impl->req.headers)
        hdrs += toWide (k) + L": " + toWide (v) + L"\r\n";

    const LPVOID bodyPtr = impl->req.body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*> (impl->req.body.data());
    const DWORD bodyLen  = static_cast<DWORD> (impl->req.body.size());

    if (! WinHttpSendRequest (hReq, hdrs.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdrs.c_str(),
                              hdrs.empty() ? 0 : static_cast<DWORD> (hdrs.size()),
                              bodyPtr, bodyLen, bodyLen, 0))
        return false;

    if (! WinHttpReceiveResponse (hReq, nullptr))
        return false;

    DWORD status = 0;
    DWORD statusSize = sizeof (status);
    if (WinHttpQueryHeaders (hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX))
        impl->statusCode = static_cast<int> (status);

    return impl->statusCode > 0 && ! impl->cancelled.load();
}

int HttpStream::getStatusCode() const noexcept { return impl->statusCode; }

int HttpStream::read (void* dest, size_t maxBytes)
{
    if (impl->cancelled.load() || impl->finished || ! impl->hRequest || maxBytes == 0)
    {
        eof = true;
        return 0;
    }

    DWORD bytesRead = 0;
    if (! WinHttpReadData (impl->hRequest, dest, static_cast<DWORD> (maxBytes), &bytesRead) || bytesRead == 0)
    {
        impl->finished = true;
        eof = true;
        return 0;
    }
    return static_cast<int> (bytesRead);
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
    return lineBuffer.empty() && (eof || impl->finished || impl->cancelled.load());
}

void HttpStream::cancel() noexcept
{
    impl->cancelled.store (true);
    impl->finished = true;
    impl->closeHandles();
}

bool HttpStream::isCancelled() const noexcept { return impl->cancelled.load(); }
}
