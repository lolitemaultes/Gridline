#include "SharedVideo.h"

namespace gl::web
{
bool SharedVideoBuffer::create()
{
    if (! memory_.create ("V", sizeof (SharedVideo)))
        return false;

    video_ = static_cast<SharedVideo*> (memory_.data());
    atomicStoreRelaxed (video_->header.latest, kNoVideoBuffer);
    atomicStoreRelaxed (video_->header.reading, kNoVideoBuffer);
    return true;
}

bool SharedVideoBuffer::attach (const std::string& name)
{
    if (! memory_.attach (name, sizeof (SharedVideo)))
        return false;

    video_ = static_cast<SharedVideo*> (memory_.data());
    return true;
}

std::uint8_t* VideoFrameWriter::beginFrame() noexcept
{
    auto& header = video_.header;
    const std::uint32_t reading = atomicLoadAcquire (header.reading);
    const std::uint32_t latest = atomicLoadAcquire (header.latest);

    for (std::uint32_t i = 0; i < kVideoBufferCount; ++i)
    {
        if (i != reading && i != latest)
        {
            index_ = i;
            return video_.buffers[i];
        }
    }

    index_ = kNoVideoBuffer;
    return nullptr; // reader is busy with both buffers; drop this frame
}

void VideoFrameWriter::publish (int width, int height) noexcept
{
    if (index_ == kNoVideoBuffer)
        return;
    if (width <= 0 || height <= 0
        || (std::uint32_t) width > kMaxVideoWidth
        || (std::uint32_t) height > kMaxVideoHeight)
    {
        index_ = kNoVideoBuffer;
        return;
    }

    auto& header = video_.header;
    atomicStoreRelaxed (header.width, (std::uint32_t) width);
    atomicStoreRelaxed (header.height, (std::uint32_t) height);
    atomicAddRelaxed (header.sequence, 1u);
    atomicStoreRelease (header.latest, index_);
    index_ = kNoVideoBuffer;
}

void VideoFrameWriter::cancelFrame() noexcept
{
    index_ = kNoVideoBuffer;
}

const std::uint8_t* VideoFrameReader::beginFrame (int& width, int& height, std::uint32_t& sequence) noexcept
{
    auto& header = video_.header;
    const std::uint32_t index = atomicLoadAcquire (header.latest);
    if (index == kNoVideoBuffer || index >= kVideoBufferCount)
        return nullptr;

    atomicStoreRelease (header.reading, index);

    width = (int) atomicLoadRelaxed (header.width);
    height = (int) atomicLoadRelaxed (header.height);
    sequence = atomicLoadRelaxed (header.sequence);

    if (width <= 0 || height <= 0
        || (std::uint32_t) width > kMaxVideoWidth
        || (std::uint32_t) height > kMaxVideoHeight)
    {
        atomicStoreRelease (header.reading, kNoVideoBuffer);
        return nullptr;
    }

    reading_ = true;
    return video_.buffers[index];
}

void VideoFrameReader::endFrame() noexcept
{
    if (reading_)
    {
        atomicStoreRelease (video_.header.reading, kNoVideoBuffer);
        reading_ = false;
    }
}

} // namespace gl::web
