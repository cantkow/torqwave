#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace tq
{
    /** Clean-room cross-platform TCP socket (POSIX BSD sockets / WinSock2). */
    class StreamingSocket
    {
    public:
        StreamingSocket();
        ~StreamingSocket();

        StreamingSocket (const StreamingSocket&) = delete;
        StreamingSocket& operator= (const StreamingSocket&) = delete;

        bool createListener (int portNumber, const std::string& localHostName = "127.0.0.1");
        [[nodiscard]] std::unique_ptr<StreamingSocket> waitForNextConnection() const;
        bool connect (const std::string& remoteHostname, int remotePortNumber, int timeoutMs = 3000);
        void close();

        int read (void* destBuffer, int maxBytesToRead, bool blockUntilSpecifiedAmountHasArrived);
        int write (const void* sourceBuffer, int numBytesToWrite);
        int waitUntilReady (bool readyForReading, int timeoutMs) const;

        [[nodiscard]] bool isConnected() const noexcept;
        [[nodiscard]] int getBoundPort() const noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
        explicit StreamingSocket (std::unique_ptr<Impl> existing);
    };
}
