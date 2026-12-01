#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tq
{
    /** Clean-room child process launcher (POSIX fork/exec + pipes; Win32 CreateProcess). */
    class ChildProcess
    {
    public:
        ChildProcess();
        ~ChildProcess();

        ChildProcess (const ChildProcess&) = delete;
        ChildProcess& operator= (const ChildProcess&) = delete;

        bool start (const std::vector<std::string>& args);
        [[nodiscard]] bool isRunning() const noexcept;
        bool waitForFinish (int timeoutMs) noexcept;
        void kill() noexcept;
        [[nodiscard]] int exitCode() const noexcept;
        std::string readAllOutput();

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };

    /** Clean-room framed binary IPC channel over Unix domain sockets (macOS/Linux) or named pipes (Windows)
        for crash-safe out-of-process plugin scanning. */
    class IpcChannel
    {
    public:
        IpcChannel();
        ~IpcChannel();

        IpcChannel (const IpcChannel&) = delete;
        IpcChannel& operator= (const IpcChannel&) = delete;

        /** Server side: creates listening endpoint and returns its unique socket/pipe name. */
        bool listen (std::string& endpointOut);

        /** Server side: waits up to timeoutMs for worker to connect. */
        bool accept (int timeoutMs);

        /** Client (worker) side: connects to server endpoint. */
        bool connect (std::string_view endpoint);

        /** Sends a length-prefixed binary frame (4-byte LE size + payload). */
        bool sendMessage (std::span<const uint8_t> payload);

        /** Receives next framed binary message with timeoutMs (-1 = block). Returns false on EOF/timeout/error. */
        bool receiveMessage (std::vector<uint8_t>& outPayload, int timeoutMs = -1);

        void close() noexcept;
        [[nodiscard]] bool isConnected() const noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };
}
