#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace gl::web
{
/** A small framed message channel over a Unix domain socket.

    One thread may call receive() while any thread may call send(); send is
    internally serialised. shutdown() may be called from another thread to
    unblock a reader.
*/
class IpcChannel
{
public:
    IpcChannel() = default;
    ~IpcChannel();

    IpcChannel (const IpcChannel&) = delete;
    IpcChannel& operator= (const IpcChannel&) = delete;

    /** Plugin side: create the listening socket. */
    bool listen (const std::string& path);

    /** Plugin side: wait for the helper to connect. */
    bool accept (int timeoutMs);

    /** Helper side: connect to an existing listener. */
    bool connect (const std::string& path, int timeoutMs);

    bool send (std::uint16_t type, const void* payload, std::uint32_t size);

    /** Blocks until a message arrives, or returns false when the peer closed
        the connection or shutdown() was called. */
    bool receive (std::uint16_t& type, std::vector<std::uint8_t>& payload);

    void shutdown();
    void close();

    bool isOpen() const noexcept { return open_.load (std::memory_order_acquire); }

private:
    int fd_ = -1;
    int listenFd_ = -1;
    std::string listenerPath_;
    std::atomic<bool> open_ { false };
    std::mutex sendMutex_;
};

} // namespace gl::web
