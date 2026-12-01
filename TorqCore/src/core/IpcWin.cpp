#include "tq/Ipc.h"
#include "tq/Math.h"

#if defined(_WIN32)
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <atomic>
#include <cstring>
#include <vector>

namespace tq
{
namespace
{
    std::string quoteWinArg (std::string_view arg)
    {
        if (! arg.empty() && arg.find_first_of (" \t\n\v\"") == std::string_view::npos)
            return std::string (arg);

        std::string out = "\"";
        for (size_t i = 0; i < arg.size(); ++i)
        {
            size_t bs = 0;
            while (i < arg.size() && arg[i] == '\\') { ++bs; ++i; }
            if (i == arg.size())
            {
                out.append (bs * 2, '\\');
                break;
            }
            if (arg[i] == '"')
            {
                out.append (bs * 2 + 1, '\\');
                out.push_back ('"');
            }
            else
            {
                out.append (bs, '\\');
                out.push_back (arg[i]);
            }
        }
        out.push_back ('"');
        return out;
    }

    bool writeAllOverlapped (HANDLE h, const void* data, size_t len)
    {
        const auto* p = static_cast<const uint8_t*> (data);
        size_t done = 0;
        while (done < len)
        {
            OVERLAPPED ov {};
            ov.hEvent = CreateEventA (nullptr, TRUE, FALSE, nullptr);
            if (! ov.hEvent) return false;
            const DWORD chunk = static_cast<DWORD> (min (len - done, static_cast<size_t> (0x40000000u)));
            DWORD written = 0;
            BOOL ok = WriteFile (h, p + done, chunk, &written, &ov);
            if (! ok)
            {
                if (GetLastError() != ERROR_IO_PENDING)
                {
                    CloseHandle (ov.hEvent);
                    return false;
                }
                if (WaitForSingleObject (ov.hEvent, 15000) != WAIT_OBJECT_0
                    || ! GetOverlappedResult (h, &ov, &written, FALSE))
                {
                    CancelIo (h);
                    CloseHandle (ov.hEvent);
                    return false;
                }
            }
            CloseHandle (ov.hEvent);
            if (written == 0) return false;
            done += written;
        }
        return true;
    }

    bool readAllOverlapped (HANDLE h, void* data, size_t len, int timeoutMs)
    {
        auto* p = static_cast<uint8_t*> (data);
        size_t done = 0;
        const ULONGLONG deadline = timeoutMs >= 0 ? (GetTickCount64() + static_cast<ULONGLONG> (timeoutMs)) : 0;
        while (done < len)
        {
            DWORD waitMs = INFINITE;
            if (timeoutMs >= 0)
            {
                const ULONGLONG now = GetTickCount64();
                if (now >= deadline) return false;
                waitMs = static_cast<DWORD> (deadline - now);
            }
            OVERLAPPED ov {};
            ov.hEvent = CreateEventA (nullptr, TRUE, FALSE, nullptr);
            if (! ov.hEvent) return false;
            const DWORD chunk = static_cast<DWORD> (min (len - done, static_cast<size_t> (0x40000000u)));
            DWORD got = 0;
            BOOL ok = ReadFile (h, p + done, chunk, &got, &ov);
            if (! ok)
            {
                if (GetLastError() != ERROR_IO_PENDING)
                {
                    CloseHandle (ov.hEvent);
                    return false;
                }
                const DWORD wr = WaitForSingleObject (ov.hEvent, waitMs);
                if (wr != WAIT_OBJECT_0 || ! GetOverlappedResult (h, &ov, &got, FALSE))
                {
                    CancelIo (h);
                    CloseHandle (ov.hEvent);
                    return false;
                }
            }
            CloseHandle (ov.hEvent);
            if (got == 0) return false;
            done += got;
        }
        return true;
    }
}

struct ChildProcess::Impl
{
    HANDLE hProc = nullptr;
    HANDLE hReadPipe = nullptr;
    int statusCode = -1;
    bool exited = false;

    void closePipe() noexcept
    {
        if (hReadPipe) { CloseHandle (hReadPipe); hReadPipe = nullptr; }
    }

    void closeProc() noexcept
    {
        if (hProc) { CloseHandle (hProc); hProc = nullptr; }
    }
};

ChildProcess::ChildProcess() : impl (std::make_unique<Impl>()) {}

ChildProcess::~ChildProcess()
{
    impl->closePipe();
    if (impl->hProc)
    {
        if (isRunning())
        {
            TerminateProcess (impl->hProc, 1);
            WaitForSingleObject (impl->hProc, 2000);
        }
        impl->closeProc();
    }
}

bool ChildProcess::start (const std::vector<std::string>& args)
{
    if (args.empty()) return false;

    impl->closePipe();
    impl->closeProc();
    impl->statusCode = -1;
    impl->exited = false;

    SECURITY_ATTRIBUTES sa {};
    sa.nLength = sizeof (sa);
    sa.bInheritHandle = TRUE;

    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (! CreatePipe (&readPipe, &writePipe, &sa, 0))
        return false;
    SetHandleInformation (readPipe, HANDLE_FLAG_INHERIT, 0);

    std::string cmd;
    for (size_t i = 0; i < args.size(); ++i)
    {
        if (i > 0) cmd.push_back (' ');
        cmd += quoteWinArg (args[i]);
    }
    const int wideLen = MultiByteToWideChar (CP_UTF8, 0, cmd.data(), static_cast<int> (cmd.size()), nullptr, 0);
    if (wideLen <= 0)
    {
        CloseHandle (readPipe);
        CloseHandle (writePipe);
        return false;
    }
    std::vector<wchar_t> wideCmd (static_cast<size_t> (wideLen) + 1, L'\0');
    MultiByteToWideChar (CP_UTF8, 0, cmd.data(), static_cast<int> (cmd.size()), wideCmd.data(), wideLen);

    STARTUPINFOW si {};
    si.cb = sizeof (si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    si.hStdInput = GetStdHandle (STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi {};
    const BOOL ok = CreateProcessW (nullptr, wideCmd.data(), nullptr, nullptr, TRUE,
                                    CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle (writePipe);

    if (! ok)
    {
        CloseHandle (readPipe);
        return false;
    }

    CloseHandle (pi.hThread);
    impl->hProc = pi.hProcess;
    impl->hReadPipe = readPipe;
    return true;
}

bool ChildProcess::isRunning() const noexcept
{
    if (! impl->hProc || impl->exited) return false;
    DWORD code = 0;
    if (! GetExitCodeProcess (impl->hProc, &code))
        return false;
    if (code == STILL_ACTIVE)
        return true;
    impl->exited = true;
    impl->statusCode = static_cast<int> (code);
    return false;
}

bool ChildProcess::waitForFinish (int timeoutMs) noexcept
{
    if (! impl->hProc || impl->exited) return true;
    const DWORD waitMs = timeoutMs < 0 ? INFINITE : static_cast<DWORD> (timeoutMs);
    if (WaitForSingleObject (impl->hProc, waitMs) == WAIT_OBJECT_0)
    {
        DWORD code = 0;
        if (GetExitCodeProcess (impl->hProc, &code))
            impl->statusCode = static_cast<int> (code);
        impl->exited = true;
        return true;
    }
    return ! isRunning();
}

void ChildProcess::kill() noexcept
{
    if (! impl->hProc) return;
    TerminateProcess (impl->hProc, 1);
    WaitForSingleObject (impl->hProc, 2000);
    impl->exited = true;
    impl->statusCode = 1;
    impl->closePipe();
}

int ChildProcess::exitCode() const noexcept
{
    isRunning();
    return impl->statusCode;
}

std::string ChildProcess::readAllOutput()
{
    std::string out;
    if (impl->hReadPipe)
    {
        char buf[4096];
        DWORD got = 0;
        while (ReadFile (impl->hReadPipe, buf, sizeof (buf), &got, nullptr) && got > 0)
            out.append (buf, got);
        impl->closePipe();
    }
    waitForFinish (5000);
    return out;
}

struct IpcChannel::Impl
{
    HANDLE pipe = INVALID_HANDLE_VALUE;
    bool isServer = false;
    bool connected = false;
};

IpcChannel::IpcChannel() : impl (std::make_unique<Impl>()) {}
IpcChannel::~IpcChannel() { close(); }

bool IpcChannel::listen (std::string& endpointOut)
{
    close();
    static std::atomic<uint64_t> seq { 0 };
    endpointOut = "\\\\.\\pipe\\torqcore_ipc_" + std::to_string (GetCurrentProcessId()) + "_" + std::to_string (++seq);
    impl->pipe = CreateNamedPipeA (endpointOut.c_str(),
                                   PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                                   PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                                   1, 65536, 65536, 5000, nullptr);
    if (impl->pipe == INVALID_HANDLE_VALUE)
        return false;
    impl->isServer = true;
    impl->connected = false;
    return true;
}

bool IpcChannel::accept (int timeoutMs)
{
    if (! impl->isServer || impl->pipe == INVALID_HANDLE_VALUE)
        return false;
    OVERLAPPED ov {};
    ov.hEvent = CreateEventA (nullptr, TRUE, FALSE, nullptr);
    if (! ov.hEvent) return false;
    BOOL ok = ConnectNamedPipe (impl->pipe, &ov);
    if (! ok)
    {
        const DWORD err = GetLastError();
        if (err == ERROR_PIPE_CONNECTED)
        {
            ok = TRUE;
        }
        else if (err == ERROR_IO_PENDING)
        {
            const DWORD waitMs = timeoutMs < 0 ? INFINITE : static_cast<DWORD> (timeoutMs);
            DWORD dummy = 0;
            if (WaitForSingleObject (ov.hEvent, waitMs) == WAIT_OBJECT_0
                && GetOverlappedResult (impl->pipe, &ov, &dummy, FALSE))
                ok = TRUE;
            else
                CancelIo (impl->pipe);
        }
    }
    CloseHandle (ov.hEvent);
    impl->connected = (ok != FALSE);
    return impl->connected;
}

bool IpcChannel::connect (std::string_view endpoint)
{
    close();
    const std::string ep (endpoint);
    for (int attempt = 0; attempt < 20; ++attempt)
    {
        impl->pipe = CreateFileA (ep.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                  OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (impl->pipe != INVALID_HANDLE_VALUE)
        {
            impl->isServer = false;
            impl->connected = true;
            return true;
        }
        if (GetLastError() == ERROR_PIPE_BUSY)
            WaitNamedPipeA (ep.c_str(), 200);
        else
            Sleep (20);
    }
    return false;
}

bool IpcChannel::sendMessage (std::span<const uint8_t> payload)
{
    if (! impl->connected || impl->pipe == INVALID_HANDLE_VALUE)
        return false;
    uint8_t hdr[4] {};
    ByteOrder::writeLE32 (hdr, static_cast<uint32_t> (payload.size()));
    if (! writeAllOverlapped (impl->pipe, hdr, 4))
    {
        impl->connected = false;
        return false;
    }
    if (! payload.empty() && ! writeAllOverlapped (impl->pipe, payload.data(), payload.size()))
    {
        impl->connected = false;
        return false;
    }
    return true;
}

bool IpcChannel::receiveMessage (std::vector<uint8_t>& outPayload, int timeoutMs)
{
    if (! impl->connected || impl->pipe == INVALID_HANDLE_VALUE)
        return false;
    uint8_t hdr[4] {};
    if (! readAllOverlapped (impl->pipe, hdr, 4, timeoutMs))
        return false;
    const uint32_t len = ByteOrder::readLE32 (hdr);
    if (len > 64u * 1024u * 1024u)
    {
        impl->connected = false;
        return false;
    }
    outPayload.resize (len);
    return len == 0 || readAllOverlapped (impl->pipe, outPayload.data(), len, timeoutMs);
}

void IpcChannel::close() noexcept
{
    impl->connected = false;
    if (impl->pipe != INVALID_HANDLE_VALUE)
    {
        if (impl->isServer)
            DisconnectNamedPipe (impl->pipe);
        CloseHandle (impl->pipe);
        impl->pipe = INVALID_HANDLE_VALUE;
    }
    impl->isServer = false;
}

bool IpcChannel::isConnected() const noexcept
{
    return impl->connected && impl->pipe != INVALID_HANDLE_VALUE;
}
}
#endif
