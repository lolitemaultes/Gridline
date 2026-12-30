#pragma once

#include "SharedAudio.h"
#include "SharedMemory.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace gl::web
{
// ---------------------------------------------------------------------------
// Shared-memory video frame transport (CEF OSR BGRA frames)
// ---------------------------------------------------------------------------

inline constexpr std::uint32_t kMaxVideoWidth = 2560;  // physical pixels
inline constexpr std::uint32_t kMaxVideoHeight = 1600; // physical pixels
inline constexpr std::uint32_t kVideoBufferCount = 2;
inline constexpr std::uint32_t kNoVideoBuffer = 0xffffffffu;
inline constexpr std::size_t kMaxVideoBytes =
    (std::size_t) kMaxVideoWidth * (std::size_t) kMaxVideoHeight * 4u;

struct SharedVideoHeader
{
    // Published by the producer, read by the consumer.
    alignas (128) std::uint32_t latest; // buffer index or kNoVideoBuffer
    std::uint32_t width;                // physical pixels
    std::uint32_t height;
    std::uint32_t sequence;

    // Owned by the consumer while it copies a frame.
    alignas (128) std::uint32_t reading; // buffer index or kNoVideoBuffer
    std::uint32_t reserved;
};

struct SharedVideo
{
    SharedVideoHeader header;
    alignas (128) std::uint8_t buffers[kVideoBufferCount][kMaxVideoBytes];
};

/** Helper-side producer. Only one thread may write at a time (CEF paints on a
    single thread). */
class VideoFrameWriter
{
public:
    explicit VideoFrameWriter (SharedVideo& video) : video_ (video) {}

    /** Returns the buffer to fill, or nullptr if the reader occupies both. */
    std::uint8_t* beginFrame() noexcept;
    void publish (int width, int height) noexcept;
    void cancelFrame() noexcept;

private:
    SharedVideo& video_;
    std::uint32_t index_ = kNoVideoBuffer;
};

/** Plugin-side reader, used on the message thread. */
class VideoFrameReader
{
public:
    explicit VideoFrameReader (SharedVideo& video) : video_ (video) {}

    /** Locks the newest buffer for reading. Must be paired with endFrame(). */
    const std::uint8_t* beginFrame (int& width, int& height, std::uint32_t& sequence) noexcept;
    void endFrame() noexcept;

private:
    SharedVideo& video_;
    bool reading_ = false;
};

class SharedVideoBuffer
{
public:
    bool create();
    bool attach (const std::string& name);

    SharedVideo* get() const noexcept { return video_; }
    const std::string& name() const noexcept { return memory_.name(); }

private:
    SharedMemoryRegion memory_;
    SharedVideo* video_ = nullptr;
};

} // namespace gl::web
