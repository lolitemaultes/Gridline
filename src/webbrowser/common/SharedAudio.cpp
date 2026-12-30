#include "SharedAudio.h"

namespace gl::web
{
namespace
{
    constexpr int kFadeOutFrames = 128;
    constexpr int kFadeInFrames = 256;

    SharedAudioHeader& headerOf (SharedAudio& ring) { return ring.header; }
} // namespace

bool SharedAudioBuffer::create()
{
    if (! memory_.create ("A", sizeof (SharedAudio)))
        return false;

    ring_ = static_cast<SharedAudio*> (memory_.data());
    atomicStoreRelaxed (headerOf (*ring_).targetSampleRate, (std::uint32_t) 48000);
    return true;
}

bool SharedAudioBuffer::attach (const std::string& name)
{
    if (! memory_.attach (name, sizeof (SharedAudio)))
        return false;

    ring_ = static_cast<SharedAudio*> (memory_.data());
    return true;
}

void SharedAudioBuffer::setTargetSampleRate (double sampleRate) noexcept
{
    if (ring_ != nullptr && sampleRate > 0.0)
        atomicStoreRelease (headerOf (*ring_).targetSampleRate, (std::uint32_t) (sampleRate + 0.5));
}

double SharedAudioBuffer::getTargetSampleRate() const noexcept
{
    if (ring_ == nullptr)
        return 0.0;
    return (double) atomicLoadAcquire (headerOf (*ring_).targetSampleRate);
}

// ---------------------------------------------------------------------------
// Producer
// ---------------------------------------------------------------------------

void AudioRingProducer::pushInterleaved (const float* stereo, int frames) noexcept
{
    if (stereo == nullptr || frames <= 0)
        return;

    auto& header = ring_.header;
    const std::uint64_t write = atomicLoadRelaxed (header.writeIndex);
    const std::uint64_t read = atomicLoadAcquire (header.readIndex);

    std::uint64_t used = write - read;
    if (used > kAudioRingFrames) // consumer reset; previous data is stale
        used = kAudioRingFrames;

    const std::uint64_t freeFrames = kAudioRingFrames - used;
    const int toWrite = (int) std::min<std::uint64_t> ((std::uint64_t) frames, freeFrames);

    float* dest = ring_.samples;
    std::uint32_t offset = (std::uint32_t) (write & kAudioRingMask);

    for (int i = 0; i < toWrite; ++i)
    {
        dest[offset * kAudioChannels] = stereo[i * 2];
        dest[offset * kAudioChannels + 1] = stereo[i * 2 + 1];
        offset = (offset + 1) & kAudioRingMask;
    }

    atomicStoreRelease (header.writeIndex, write + (std::uint64_t) toWrite);
    atomicAddRelaxed (header.framesWritten, (std::uint64_t) toWrite);

    if (toWrite < frames)
        atomicAddRelaxed (header.droppedFrames, (std::uint64_t) (frames - toWrite));
}

void AudioRingProducer::pushPlanar (const float* left, const float* right, int frames) noexcept
{
    if (left == nullptr || right == nullptr || frames <= 0)
        return;

    auto& header = ring_.header;
    const std::uint64_t write = atomicLoadRelaxed (header.writeIndex);
    const std::uint64_t read = atomicLoadAcquire (header.readIndex);

    std::uint64_t used = write - read;
    if (used > kAudioRingFrames)
        used = kAudioRingFrames;

    const std::uint64_t freeFrames = kAudioRingFrames - used;
    const int toWrite = (int) std::min<std::uint64_t> ((std::uint64_t) frames, freeFrames);

    float* dest = ring_.samples;
    std::uint32_t offset = (std::uint32_t) (write & kAudioRingMask);

    for (int i = 0; i < toWrite; ++i)
    {
        dest[offset * kAudioChannels] = left[i];
        dest[offset * kAudioChannels + 1] = right[i];
        offset = (offset + 1) & kAudioRingMask;
    }

    atomicStoreRelease (header.writeIndex, write + (std::uint64_t) toWrite);
    atomicAddRelaxed (header.framesWritten, (std::uint64_t) toWrite);

    if (toWrite < frames)
        atomicAddRelaxed (header.droppedFrames, (std::uint64_t) (frames - toWrite));
}

void AudioRingProducer::streamStarted (double sourceRate, int channels) noexcept
{
    auto& header = ring_.header;
    atomicStoreRelaxed (header.sourceSampleRate, (std::uint32_t) (sourceRate + 0.5));
    atomicStoreRelaxed (header.sourceChannels, (std::uint32_t) channels);
    atomicStoreRelease (header.streamActive, 1u);
    atomicAddRelaxed (header.generation, 1u);
}

void AudioRingProducer::streamStopped() noexcept
{
    atomicStoreRelease (ring_.header.streamActive, 0u);
}

void AudioRingProducer::setAlive (bool alive) noexcept
{
    atomicStoreRelease (ring_.header.producerAlive, alive ? 1u : 0u);
}

// ---------------------------------------------------------------------------
// Consumer
// ---------------------------------------------------------------------------

void AudioRingConsumer::pull (float* left, float* right, int frames) noexcept
{
    if (left == nullptr || right == nullptr || frames <= 0)
        return;

    auto& header = ring_.header;

    const std::uint32_t generation = atomicLoadAcquire (header.generation);
    if (! generationInitialised_)
    {
        generationInitialised_ = true;
        lastGeneration_ = generation;
    }
    else if (generation != lastGeneration_)
    {
        // A new CEF audio stream started: drop leftovers from the old one.
        lastGeneration_ = generation;
        const std::uint64_t write = atomicLoadAcquire (header.writeIndex);
        atomicStoreRelease (header.readIndex, write);
        fadeInRemaining_ = 0;
    }

    const std::uint64_t read = atomicLoadRelaxed (header.readIndex);
    const std::uint64_t write = atomicLoadAcquire (header.writeIndex);

    std::uint64_t available = write - read;
    if (available > kAudioRingFrames)
        available = kAudioRingFrames;

    const int count = (int) std::min<std::uint64_t> (available, (std::uint64_t) frames);

    std::uint32_t offset = (std::uint32_t) (read & kAudioRingMask);
    const float* source = ring_.samples;

    for (int i = 0; i < count; ++i)
    {
        left[i] = source[offset * kAudioChannels];
        right[i] = source[offset * kAudioChannels + 1];
        offset = (offset + 1) & kAudioRingMask;
    }

    if (count < frames)
    {
        // Underrun: fade the tail we did get, then silence.
        const int fade = std::min (count, kFadeOutFrames);
        for (int i = 0; i < fade; ++i)
        {
            const float gain = (float) (fade - i - 1) / (float) fade;
            left[count - fade + i] *= gain;
            right[count - fade + i] *= gain;
        }

        std::fill (left + count, left + frames, 0.0f);
        std::fill (right + count, right + frames, 0.0f);

        fadeInRemaining_ = kFadeInFrames;
        atomicAddRelaxed (header.underrunFrames, (std::uint64_t) (frames - count));
    }
    else if (fadeInRemaining_ > 0)
    {
        const int fade = std::min (frames, fadeInRemaining_);
        for (int i = 0; i < fade; ++i)
        {
            const int done = kFadeInFrames - fadeInRemaining_ + i + 1;
            const float gain = std::min (1.0f, (float) done / (float) kFadeInFrames);
            left[i] *= gain;
            right[i] *= gain;
        }
        fadeInRemaining_ -= fade;
    }

    atomicStoreRelease (header.readIndex, read + (std::uint64_t) count);
}

int AudioRingConsumer::pullAvailable (float* left, float* right, int maxFrames) noexcept
{
    if (left == nullptr || right == nullptr || maxFrames <= 0)
        return 0;

    auto& header = ring_.header;
    const std::uint64_t read = atomicLoadRelaxed (header.readIndex);
    const std::uint64_t write = atomicLoadAcquire (header.writeIndex);

    std::uint64_t available = write - read;
    if (available > kAudioRingFrames)
        available = kAudioRingFrames;

    const int count = (int) std::min<std::uint64_t> (available, (std::uint64_t) maxFrames);
    if (count == 0)
        return 0;

    std::uint32_t offset = (std::uint32_t) (read & kAudioRingMask);
    const float* source = ring_.samples;

    for (int i = 0; i < count; ++i)
    {
        left[i] = source[offset * kAudioChannels];
        right[i] = source[offset * kAudioChannels + 1];
        offset = (offset + 1) & kAudioRingMask;
    }

    atomicStoreRelease (header.readIndex, read + (std::uint64_t) count);
    return count;
}

void AudioRingConsumer::discard (int frames) noexcept
{
    if (frames <= 0)
        return;

    auto& header = ring_.header;
    const std::uint64_t read = atomicLoadRelaxed (header.readIndex);
    const std::uint64_t write = atomicLoadAcquire (header.writeIndex);
    const std::uint64_t available = std::min<std::uint64_t> (write - read, kAudioRingFrames);
    const std::uint64_t skip = std::min<std::uint64_t> (available, (std::uint64_t) frames);

    atomicStoreRelease (header.readIndex, read + skip);
    fadeInRemaining_ = 0;
}

void AudioRingConsumer::reset() noexcept
{
    auto& header = ring_.header;
    const std::uint64_t write = atomicLoadAcquire (header.writeIndex);
    atomicStoreRelease (header.readIndex, write);
    fadeInRemaining_ = 0;
    generationInitialised_ = false;
}

std::uint64_t AudioRingConsumer::getUnderrunFrames() const noexcept
{
    return atomicLoadRelaxed (ring_.header.underrunFrames);
}

std::uint64_t AudioRingConsumer::getDroppedFrames() const noexcept
{
    return atomicLoadRelaxed (ring_.header.droppedFrames);
}

} // namespace gl::web
