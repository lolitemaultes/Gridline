#include "Ipc.h"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <thread>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace gl::web
{
namespace
{
    constexpr std::uint32_t kMagic = 0x42574C47; // "GLWB" little-endian
    constexpr std::uint16_t kProtocolVersion = 1;
    constexpr std::uint32_t kMaxPayload = 1u << 20;

    struct FrameHeader
    {
        std::uint32_t magic;
        std::uint16_t version;
        std::uint16_t type;
        std::uint32_t size;
        std::uint32_t reserved;
    };

    static_assert (sizeof (FrameHeader) == 16);

    bool writeAll (int fd, const void* data, std::size_t size)
    {
        const auto* bytes = static_cast<const std::uint8_t*> (data);
        std::size_t written = 0;

        while (written < size)
        {
            const ssize_t result = ::send (fd, bytes + written, size - written, 0);
            if (result > 0)
            {
                written += (std::size_t) result;
                continue;
            }
            if (result < 0 && errno == EINTR)
                continue;
            if (result < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            {
                // SO_SNDTIMEO fired: wait for writability and retry instead of killing the channel.
                pollfd pfd {};
                pfd.fd = fd;
                pfd.events = POLLOUT;
                ::poll (&pfd, 1, 250);
                continue;
            }
            return false;
        }
        return true;
    }

    bool readAll (int fd, void* data, std::size_t size)
    {
        auto* bytes = static_cast<std::uint8_t*> (data);
        std::size_t received = 0;

        while (received < size)
        {
            const ssize_t result = ::recv (fd, bytes + received, size - received, 0);
            if (result > 0)
            {
                received += (std::size_t) result;
                continue;
            }
            if (result < 0 && errno == EINTR)
                continue;
            return false;
        }
        return true;
    }

    void configureSocket (int fd)
    {
        const int flags = ::fcntl (fd, F_GETFD, 0);
        if (flags >= 0)
            ::fcntl (fd, F_SETFD, flags | FD_CLOEXEC);

        const int one = 1;
        ::setsockopt (fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof (one));

        // Never let a wedged peer block the caller forever.
        struct timeval timeout {};
        timeout.tv_sec = 0;
        timeout.tv_usec = 250 * 1000;
        ::setsockopt (fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof (timeout));
    }
} // namespace

IpcChannel::~IpcChannel()
{
    close();
}

bool IpcChannel::listen (const std::string& path)
{
    close();

    if (path.size() + 1 > sizeof (sockaddr_un::sun_path))
        return false;

    const int fd = ::socket (AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return false;

    ::unlink (path.c_str());

    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    std::memcpy (address.sun_path, path.c_str(), path.size() + 1);

    if (::bind (fd, reinterpret_cast<sockaddr*> (&address), (socklen_t) sizeof (address)) != 0
        || ::listen (fd, 4) != 0)
    {
        ::close (fd);
        return false;
    }

    ::chmod (path.c_str(), 0600);

    const int flags = ::fcntl (fd, F_GETFD, 0);
    if (flags >= 0)
        ::fcntl (fd, F_SETFD, flags | FD_CLOEXEC);

    listenFd_ = fd;
    listenerPath_ = path;
    return true;
}

bool IpcChannel::accept (int timeoutMs)
{
    if (listenFd_ < 0)
        return false;

    pollfd pfd {};
    pfd.fd = listenFd_;
    pfd.events = POLLIN;

    const int ready = ::poll (&pfd, 1, timeoutMs);
    if (ready <= 0)
        return false;

    const int fd = ::accept (listenFd_, nullptr, nullptr);
    if (fd < 0)
        return false;

    configureSocket (fd);
    fd_ = fd;
    open_.store (true, std::memory_order_release);
    return true;
}

bool IpcChannel::connect (const std::string& path, int timeoutMs)
{
    close();

    if (path.size() + 1 > sizeof (sockaddr_un::sun_path))
        return false;

    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    std::memcpy (address.sun_path, path.c_str(), path.size() + 1);

    const auto deadline = std::chrono::steady_clock::now()
                          + std::chrono::milliseconds (timeoutMs);

    while (std::chrono::steady_clock::now() < deadline)
    {
        const int fd = ::socket (AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0)
            return false;

        if (::connect (fd, reinterpret_cast<sockaddr*> (&address), (socklen_t) sizeof (address)) == 0)
        {
            configureSocket (fd);
            fd_ = fd;
            open_.store (true, std::memory_order_release);
            return true;
        }

        ::close (fd);
        std::this_thread::sleep_for (std::chrono::milliseconds (20));
    }

    return false;
}

bool IpcChannel::send (std::uint16_t type, const void* payload, std::uint32_t size)
{
    if (! open_.load (std::memory_order_acquire) || fd_ < 0 || size > kMaxPayload)
        return false;

    FrameHeader header { kMagic, kProtocolVersion, type, size, 0 };

    std::lock_guard<std::mutex> lock (sendMutex_);

    if (! writeAll (fd_, &header, sizeof (header))
        || (size > 0 && ! writeAll (fd_, payload, size)))
    {
        shutdown();
        return false;
    }
    return true;
}

bool IpcChannel::receive (std::uint16_t& type, std::vector<std::uint8_t>& payload)
{
    if (fd_ < 0)
        return false;

    FrameHeader header {};
    if (! readAll (fd_, &header, sizeof (header)))
        return false;

    if (header.magic != kMagic || header.version != kProtocolVersion || header.size > kMaxPayload)
        return false;

    type = header.type;
    payload.resize (header.size);
    if (header.size > 0 && ! readAll (fd_, payload.data(), header.size))
        return false;

    return true;
}

void IpcChannel::shutdown()
{
    open_.store (false, std::memory_order_release);

    if (fd_ >= 0)
        ::shutdown (fd_, SHUT_RDWR);
    if (listenFd_ >= 0)
        ::shutdown (listenFd_, SHUT_RDWR);
}

void IpcChannel::close()
{
    open_.store (false, std::memory_order_release);

    if (fd_ >= 0)
    {
        ::close (fd_);
        fd_ = -1;
    }
    if (listenFd_ >= 0)
    {
        ::close (listenFd_);
        listenFd_ = -1;
    }
    if (! listenerPath_.empty())
    {
        ::unlink (listenerPath_.c_str());
        listenerPath_.clear();
    }
}

} // namespace gl::web
