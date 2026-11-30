#include "tq/Socket.h"
#include "tq/Math.h"

#include <cstring>

#if defined(_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #define WIN32_LEAN_AND_MEAN
 #include <winsock2.h>
 #include <ws2tcpip.h>
 using NativeSocket = SOCKET;
 constexpr NativeSocket kInvalidSocket = INVALID_SOCKET;
#else
 #include <arpa/inet.h>
 #include <netdb.h>
 #include <netinet/in.h>
 #include <poll.h>
 #include <sys/socket.h>
 #include <unistd.h>
 using NativeSocket = int;
 constexpr NativeSocket kInvalidSocket = -1;
#endif

namespace tq
{
namespace
{
    void ensureSocketsInit()
    {
       #if defined(_WIN32)
        static bool init = [] {
            WSADATA wsa {};
            WSAStartup (MAKEWORD (2, 2), &wsa);
            return true;
        }();
        (void) init;
       #endif
    }

    void closeNative (NativeSocket s)
    {
        if (s == kInvalidSocket) return;
       #if defined(_WIN32)
        closesocket (s);
       #else
        ::close (s);
       #endif
    }
}

struct StreamingSocket::Impl
{
    NativeSocket sock = kInvalidSocket;
    int boundPort = -1;
    bool connected = false;
};

StreamingSocket::StreamingSocket() : impl (std::make_unique<Impl>()) { ensureSocketsInit(); }
StreamingSocket::StreamingSocket (std::unique_ptr<Impl> existing) : impl (std::move (existing)) {}
StreamingSocket::~StreamingSocket() { close(); }

bool StreamingSocket::createListener (int portNumber, const std::string& localHostName)
{
    close();
    impl->sock = ::socket (AF_INET, SOCK_STREAM, 0);
    if (impl->sock == kInvalidSocket) return false;

    int reuse = 1;
    setsockopt (impl->sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*> (&reuse), sizeof (reuse));

    sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons (static_cast<uint16_t> (max (0, portNumber)));
    if (localHostName.empty() || localHostName == "0.0.0.0")
        addr.sin_addr.s_addr = htonl (INADDR_ANY);
    else
        inet_pton (AF_INET, localHostName.c_str(), &addr.sin_addr);

    if (::bind (impl->sock, reinterpret_cast<sockaddr*> (&addr), sizeof (addr)) != 0
        || ::listen (impl->sock, 16) != 0)
    {
        close();
        return false;
    }

    sockaddr_in actual {};
    socklen_t len = sizeof (actual);
    if (::getsockname (impl->sock, reinterpret_cast<sockaddr*> (&actual), &len) == 0)
        impl->boundPort = static_cast<int> (ntohs (actual.sin_port));

    impl->connected = true;
    return true;
}

std::unique_ptr<StreamingSocket> StreamingSocket::waitForNextConnection() const
{
    if (impl->sock == kInvalidSocket) return nullptr;
    sockaddr_in peer {};
    socklen_t len = sizeof (peer);
    const NativeSocket client = ::accept (impl->sock, reinterpret_cast<sockaddr*> (&peer), &len);
    if (client == kInvalidSocket) return nullptr;

    auto ci = std::make_unique<Impl>();
    ci->sock = client;
    ci->connected = true;
    return std::unique_ptr<StreamingSocket> (new StreamingSocket (std::move (ci)));
}

bool StreamingSocket::connect (const std::string& remoteHostname, int remotePortNumber, int)
{
    close();
    addrinfo hints {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    const std::string portStr = std::to_string (remotePortNumber);
    if (getaddrinfo (remoteHostname.c_str(), portStr.c_str(), &hints, &res) != 0 || ! res)
        return false;

    impl->sock = ::socket (res->ai_family, res->ai_socktype, res->ai_protocol);
    bool ok = false;
    if (impl->sock != kInvalidSocket)
        ok = (::connect (impl->sock, res->ai_addr, static_cast<int> (res->ai_addrlen)) == 0);
    freeaddrinfo (res);

    if (! ok)
    {
        close();
        return false;
    }
    impl->connected = true;
    return true;
}

void StreamingSocket::close()
{
    if (impl->sock != kInvalidSocket)
    {
        closeNative (impl->sock);
        impl->sock = kInvalidSocket;
    }
    impl->connected = false;
    impl->boundPort = -1;
}

int StreamingSocket::read (void* destBuffer, int maxBytesToRead, bool blockUntilAll)
{
    if (impl->sock == kInvalidSocket || ! destBuffer || maxBytesToRead <= 0) return -1;
    auto* p = static_cast<uint8_t*> (destBuffer);
    int total = 0;
    while (total < maxBytesToRead)
    {
        const int n = static_cast<int> (::recv (impl->sock, reinterpret_cast<char*> (p + total),
                                                static_cast<size_t> (maxBytesToRead - total), 0));
        if (n < 0) return total > 0 ? total : -1;
        if (n == 0) { impl->connected = false; break; }
        total += n;
        if (! blockUntilAll) break;
    }
    return total;
}

int StreamingSocket::write (const void* sourceBuffer, int numBytesToWrite)
{
    if (impl->sock == kInvalidSocket || ! sourceBuffer || numBytesToWrite <= 0) return -1;
    const auto* p = static_cast<const uint8_t*> (sourceBuffer);
    int total = 0;
    while (total < numBytesToWrite)
    {
        const int n = static_cast<int> (::send (impl->sock, reinterpret_cast<const char*> (p + total),
                                                static_cast<size_t> (numBytesToWrite - total), 0));
        if (n <= 0) return total > 0 ? total : -1;
        total += n;
    }
    return total;
}

int StreamingSocket::waitUntilReady (bool readyForReading, int timeoutMs) const
{
    if (impl->sock == kInvalidSocket) return -1;
   #if defined(_WIN32)
    fd_set fds;
    FD_ZERO (&fds);
    FD_SET (impl->sock, &fds);
    timeval tv {};
    tv.tv_sec = max (0, timeoutMs) / 1000;
    tv.tv_usec = (max (0, timeoutMs) % 1000) * 1000;
    const int r = ::select (0, readyForReading ? &fds : nullptr, readyForReading ? nullptr : &fds, nullptr, &tv);
    return r > 0 ? 1 : (r == 0 ? 0 : -1);
   #else
    pollfd pfd {};
    pfd.fd = impl->sock;
    pfd.events = readyForReading ? POLLIN : POLLOUT;
    const int r = ::poll (&pfd, 1, timeoutMs);
    return r > 0 ? 1 : (r == 0 ? 0 : -1);
   #endif
}

bool StreamingSocket::isConnected() const noexcept { return impl->connected; }
int StreamingSocket::getBoundPort() const noexcept { return impl->boundPort; }
}
