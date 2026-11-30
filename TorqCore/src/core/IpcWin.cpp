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
    bool writeAll (HANDLE h, const void* data, size_t len)
    {
        const auto* p = static_cast<const uint8_t*> (data);
        size_t done = 0;
        while (done < len)
        {
            DWORD written = 0;
            if (! WriteFile (h, p + done, static_cast<DWORD> (min (len - done, static_cast<size_t> (0x40000000u))), &written, nullptr) || written == 0)
                return false;
            done += written;
        }
        return true;
    }

    bool readAll (HANDLE h, void* data, size_t len)
    {
        auto* p = static_cast<uint8_t*> (data);
        size_t done = 0;
        while (done < len)
        {
            DWORD got = 0;
            if (! ReadFile (h, p + done, static_cast<DWORD> (min (len - done, static_cast<size_t> (0x40000000u))), &got, nullptr) || got == 0)
                return false;
            done += got;
        }
        return true;
    }
}

struct IpcCoordinator::Impl
{
    HANDLE childProc = nullptr;
    HANDLE pipe = INVALID_HANDLE_VALUE;
    std::atomic<bool> alive { false };
};

IpcCoordinator::IpcCoordinator() : impl (std::make_unique<Impl>()) {}
IpcCoordinator::~IpcCoordinator() { killWorker(); }

bool IpcCoordinator::launchWorker (const std::string& executablePath,
                                   const std::string& commandLineUid,
                                   const std::vector<std::string>& extraArgs)
{
    killWorker();

    static std::atomic<uint64_t> seq { 0 };
    const std::string pipeName = "\\\\.\\pipe\\torqcore_ipc_" + std::to_string (GetCurrentProcessId()) + "_" + std::to_string (++seq);
    impl->pipe = CreateNamedPipeA (pipeName.c_str(), PIPE_ACCESS_DUPLEX,
                                   PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                                   1, 65536, 65536, 5000, nullptr);
    if (impl->pipe == INVALID_HANDLE_VALUE)
        return false;

    std::string cmd = "\"" + executablePath + "\" " + commandLineUid + "=" + pipeName;
    for (const auto& a : extraArgs)
        cmd += " \"" + a + "\"";

    STARTUPINFOA si {};
    si.cb = sizeof (si);
    PROCESS_INFORMATION pi {};
    std::vector<char> mutableCmd (cmd.begin(), cmd.end());
    mutableCmd.push_back ('\0');

    if (! CreateProcessA (nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
    {
        CloseHandle (impl->pipe);
        impl->pipe = INVALID_HANDLE_VALUE;
        return false;
    }
    CloseHandle (pi.hThread);
    impl->childProc = pi.hProcess;

    if (! ConnectNamedPipe (impl->pipe, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED)
    {
        killWorker();
        return false;
    }

    impl->alive.store (true, std::memory_order_release);
    return true;
}

bool IpcCoordinator::sendMessage (std::span<const uint8_t> payload)
{
    if (! impl->alive.load (std::memory_order_acquire) || impl->pipe == INVALID_HANDLE_VALUE)
        return false;
    uint8_t hdr[4] {};
    ByteOrder::writeLE32 (hdr, static_cast<uint32_t> (payload.size()));
    return writeAll (impl->pipe, hdr, 4) && (payload.empty() || writeAll (impl->pipe, payload.data(), payload.size()));
}

bool IpcCoordinator::receiveMessage (std::vector<uint8_t>& outPayload, int timeoutMs)
{
    (void) timeoutMs;
    if (! impl->alive.load (std::memory_order_acquire) || impl->pipe == INVALID_HANDLE_VALUE)
        return false;
    uint8_t hdr[4] {};
    if (! readAll (impl->pipe, hdr, 4))
        return false;
    const uint32_t len = ByteOrder::readLE32 (hdr);
    if (len > 64u * 1024u * 1024u)
        return false;
    outPayload.resize (len);
    return len == 0 || readAll (impl->pipe, outPayload.data(), len);
}

void IpcCoordinator::killWorker()
{
    impl->alive.store (false, std::memory_order_release);
    if (impl->pipe != INVALID_HANDLE_VALUE) { CloseHandle (impl->pipe); impl->pipe = INVALID_HANDLE_VALUE; }
    if (impl->childProc)
    {
        TerminateProcess (impl->childProc, 1);
        WaitForSingleObject (impl->childProc, 2000);
        CloseHandle (impl->childProc);
        impl->childProc = nullptr;
    }
}

bool IpcCoordinator::isWorkerAlive() const noexcept
{
    if (! impl->childProc) return false;
    DWORD code = 0;
    return GetExitCodeProcess (impl->childProc, &code) && code == STILL_ACTIVE;
}

struct IpcWorker::Impl
{
    HANDLE pipe = INVALID_HANDLE_VALUE;
};

IpcWorker::IpcWorker() : impl (std::make_unique<Impl>()) {}
IpcWorker::~IpcWorker()
{
    if (impl->pipe != INVALID_HANDLE_VALUE) CloseHandle (impl->pipe);
}

bool IpcWorker::connectFromCommandLine (const std::string& commandLineArg, const std::string& commandLineUid)
{
    const std::string prefix = commandLineUid + "=";
    const auto pos = commandLineArg.find (prefix);
    if (pos == std::string::npos) return false;
    const std::string pipeName = commandLineArg.substr (pos + prefix.size());
    impl->pipe = CreateFileA (pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    return impl->pipe != INVALID_HANDLE_VALUE;
}

bool IpcWorker::sendMessage (std::span<const uint8_t> payload)
{
    if (impl->pipe == INVALID_HANDLE_VALUE) return false;
    uint8_t hdr[4] {};
    ByteOrder::writeLE32 (hdr, static_cast<uint32_t> (payload.size()));
    return writeAll (impl->pipe, hdr, 4) && (payload.empty() || writeAll (impl->pipe, payload.data(), payload.size()));
}

bool IpcWorker::receiveMessage (std::vector<uint8_t>& outPayload, int timeoutMs)
{
    (void) timeoutMs;
    if (impl->pipe == INVALID_HANDLE_VALUE) return false;
    uint8_t hdr[4] {};
    if (! readAll (impl->pipe, hdr, 4)) return false;
    const uint32_t len = ByteOrder::readLE32 (hdr);
    if (len > 64u * 1024u * 1024u) return false;
    outPayload.resize (len);
    return len == 0 || readAll (impl->pipe, outPayload.data(), len);
}
}
#endif
