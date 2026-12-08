#include "tq/Ipc.h"
#include "tq/Math.h"

#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
 #include <TargetConditionals.h>
#endif

namespace tq
{
struct ChildProcess::Impl
{
    pid_t pid = -1;
    int readFd = -1;
    int statusCode = -1;
    bool exited = false;

    void closeFd() noexcept
    {
        if (readFd >= 0) { ::close (readFd); readFd = -1; }
    }
};

ChildProcess::ChildProcess() : impl (std::make_unique<Impl>()) {}

ChildProcess::~ChildProcess()
{
    impl->closeFd();
    if (impl->pid > 0 && ! impl->exited)
    {
        int st = 0;
        if (::waitpid (impl->pid, &st, WNOHANG) == 0)
        {
            ::kill (impl->pid, SIGKILL);
            ::waitpid (impl->pid, &st, 0);
        }
    }
}

bool ChildProcess::start (const std::vector<std::string>& args)
{
   #if defined(__APPLE__) && TARGET_OS_IPHONE
    (void) args;
    return false;
   #else
    if (args.empty())
        return false;

    impl->closeFd();
    impl->pid = -1;
    impl->statusCode = -1;
    impl->exited = false;

    int pipeFds[2] = { -1, -1 };
    if (::pipe (pipeFds) != 0)
        return false;

    const pid_t child = ::fork();
    if (child < 0)
    {
        ::close (pipeFds[0]);
        ::close (pipeFds[1]);
        return false;
    }

    if (child == 0)
    {
        ::close (pipeFds[0]);
        ::dup2 (pipeFds[1], STDOUT_FILENO);
        ::dup2 (pipeFds[1], STDERR_FILENO);
        ::close (pipeFds[1]);

        std::vector<char*> argv;
        argv.reserve (args.size() + 1);
        for (const auto& a : args)
            argv.push_back (const_cast<char*> (a.c_str()));
        argv.push_back (nullptr);

        ::execvp (argv[0], argv.data());
        ::_exit (127);
    }

    ::close (pipeFds[1]);
    impl->pid = child;
    impl->readFd = pipeFds[0];
    return true;
   #endif
}

bool ChildProcess::isRunning() const noexcept
{
    if (impl->pid <= 0 || impl->exited)
        return false;
    int st = 0;
    const pid_t r = ::waitpid (impl->pid, &st, WNOHANG);
    if (r == impl->pid)
    {
        impl->exited = true;
        impl->statusCode = WIFEXITED (st) ? WEXITSTATUS (st) : -1;
        return false;
    }
    return r == 0;
}

bool ChildProcess::waitForFinish (int timeoutMs) noexcept
{
    if (impl->pid <= 0) return true;
    if (impl->exited) return true;

    int waited = 0;
    while (timeoutMs < 0 || waited < timeoutMs)
    {
        if (! isRunning())
            return true;
        ::usleep (5000);
        waited += 5;
    }
    return ! isRunning();
}

void ChildProcess::kill() noexcept
{
    if (impl->pid > 0 && ! impl->exited)
    {
        ::kill (impl->pid, SIGKILL);
        int st = 0;
        ::waitpid (impl->pid, &st, 0);
        impl->exited = true;
        impl->statusCode = -1;
    }
    impl->closeFd();
}

int ChildProcess::exitCode() const noexcept
{
    (void) isRunning();
    return impl->statusCode;
}

std::string ChildProcess::readAllOutput()
{
    std::string out;
    if (impl->readFd < 0)
        return out;

    char buf[4096];
    while (true)
    {
        const ssize_t n = ::read (impl->readFd, buf, sizeof (buf));
        if (n > 0)
            out.append (buf, static_cast<size_t> (n));
        else if (n < 0 && errno == EINTR)
            continue;
        else
            break;
    }
    impl->closeFd();
    waitForFinish (5000);
    return out;
}

//==============================================================================
// Unix domain socket framed binary IPC
struct IpcChannel::Impl
{
    int listenFd = -1;
    int connFd = -1;
    std::string socketPath;
    bool ownsPath = false;

    static bool writeAll (int fd, const uint8_t* ptr, size_t n) noexcept
    {
        size_t sent = 0;
        while (sent < n)
        {
            const ssize_t r = ::send (fd, ptr + sent, n - sent, 0);
            if (r > 0) sent += static_cast<size_t> (r);
            else if (r < 0 && errno == EINTR) continue;
            else return false;
        }
        return true;
    }

    static bool readAll (int fd, uint8_t* ptr, size_t n, int timeoutMs) noexcept
    {
        size_t got = 0;
        while (got < n)
        {
            if (timeoutMs >= 0)
            {
                struct pollfd pfd { fd, POLLIN, 0 };
                const int pr = ::poll (&pfd, 1, timeoutMs);
                if (pr <= 0)
                    return false;
            }
            const ssize_t r = ::recv (fd, ptr + got, n - got, 0);
            if (r > 0) got += static_cast<size_t> (r);
            else if (r < 0 && errno == EINTR) continue;
            else return false;
        }
        return true;
    }
};

IpcChannel::IpcChannel() : impl (std::make_unique<Impl>()) {}
IpcChannel::~IpcChannel() { close(); }

bool IpcChannel::listen (std::string& endpointOut)
{
    close();
    static std::atomic<uint64_t> counter { 0 };
    const std::string path = "/tmp/tq_ipc_" + std::to_string (::getpid()) + "_" + std::to_string (++counter) + ".sock";

    const int fd = ::socket (AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return false;

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    if (path.size() >= sizeof (addr.sun_path))
    {
        ::close (fd);
        return false;
    }
    std::strncpy (addr.sun_path, path.c_str(), sizeof (addr.sun_path) - 1);
    ::unlink (path.c_str());

    if (::bind (fd, reinterpret_cast<struct sockaddr*> (&addr), sizeof (addr)) != 0
        || ::listen (fd, 1) != 0)
    {
        ::close (fd);
        ::unlink (path.c_str());
        return false;
    }

    impl->listenFd = fd;
    impl->socketPath = path;
    impl->ownsPath = true;
    endpointOut = path;
    return true;
}

bool IpcChannel::accept (int timeoutMs)
{
    if (impl->listenFd < 0) return false;
    if (timeoutMs >= 0)
    {
        struct pollfd pfd { impl->listenFd, POLLIN, 0 };
        if (::poll (&pfd, 1, timeoutMs) <= 0)
            return false;
    }
    const int cfd = ::accept (impl->listenFd, nullptr, nullptr);
    if (cfd < 0) return false;
    impl->connFd = cfd;
    return true;
}

bool IpcChannel::connect (std::string_view endpoint)
{
    close();
    const int fd = ::socket (AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return false;

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    if (endpoint.size() >= sizeof (addr.sun_path))
    {
        ::close (fd);
        return false;
    }
    std::memcpy (addr.sun_path, endpoint.data(), endpoint.size());
    addr.sun_path[endpoint.size()] = '\0';

    if (::connect (fd, reinterpret_cast<struct sockaddr*> (&addr), sizeof (addr)) != 0)
    {
        ::close (fd);
        return false;
    }

    impl->connFd = fd;
    return true;
}

bool IpcChannel::sendMessage (std::span<const uint8_t> payload)
{
    if (impl->connFd < 0) return false;
    uint8_t hdr[4] {};
    ByteOrder::writeLE32 (hdr, static_cast<uint32_t> (payload.size()));
    return Impl::writeAll (impl->connFd, hdr, 4)
        && (payload.empty() || Impl::writeAll (impl->connFd, payload.data(), payload.size()));
}

bool IpcChannel::receiveMessage (std::vector<uint8_t>& outPayload, int timeoutMs)
{
    outPayload.clear();
    if (impl->connFd < 0) return false;

    uint8_t hdr[4] {};
    if (! Impl::readAll (impl->connFd, hdr, 4, timeoutMs))
        return false;

    const uint32_t len = ByteOrder::readLE32 (hdr);
    if (len > 64u * 1024u * 1024u)
        return false;

    outPayload.resize (len);
    return len == 0 || Impl::readAll (impl->connFd, outPayload.data(), len, timeoutMs);
}

void IpcChannel::close() noexcept
{
    if (impl->connFd >= 0)   { ::close (impl->connFd); impl->connFd = -1; }
    if (impl->listenFd >= 0) { ::close (impl->listenFd); impl->listenFd = -1; }
    if (impl->ownsPath && ! impl->socketPath.empty())
    {
        ::unlink (impl->socketPath.c_str());
        impl->ownsPath = false;
        impl->socketPath.clear();
    }
}

bool IpcChannel::isConnected() const noexcept
{
    return impl->connFd >= 0;
}
}
