#pragma once

#include "SharedMemory.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace gl::web
{
// ---------------------------------------------------------------------------
// Shared-memory audio transport
//
// The helper process is the single producer (CEF audio callback), the widget
// audio callback is the single consumer. All state lives in shared memory as
// plain integers accessed atomically, so the objects are valid across
// processes and the mapping needs no construction.
//
// Gridline builds as C++17. GCC and Clang use their __atomic builtins in
// every standard (the same code in C++17 and C++20 TUs, so the helper built
// with CEF's C++20 flags and the app built as C++17 agree); MSVC uses
// std::atomic_ref when it has it (C++20) and intrinsics otherwise.

inline constexpr std::uint32_t kAudioChannels = 2;
inline constexpr std::uint32_t kAudioRingFrames = 1u << 16; // 65536 frames (~1.4 s @ 48 kHz)
inline constexpr std::uint32_t kAudioRingMask = kAudioRingFrames - 1;

#if defined(_MSC_VER) && defined(__cpp_lib_atomic_ref) && __cpp_lib_atomic_ref >= 201806L

template <typename T>
inline T atomicLoadAcquire (const T& value) noexcept
{
    return std::atomic_ref<T> (const_cast<T&> (value)).load (std::memory_order_acquire);
}

template <typename T>
inline T atomicLoadRelaxed (const T& value) noexcept
{
    return std::atomic_ref<T> (const_cast<T&> (value)).load (std::memory_order_relaxed);
}

template <typename T>
inline void atomicStoreRelease (T& value, T newValue) noexcept
{
    std::atomic_ref<T> (value).store (newValue, std::memory_order_release);
}

template <typename T>
inline void atomicStoreRelaxed (T& value, T newValue) noexcept
{
    std::atomic_ref<T> (value).store (newValue, std::memory_order_relaxed);
}

template <typename T>
inline void atomicAddRelaxed (T& value, T amount) noexcept
{
    std::atomic_ref<T> (value).fetch_add (amount, std::memory_order_relaxed);
}

#elif defined(_MSC_VER)

// MSVC without C++20 <atomic>: volatile accesses plus intrinsics. The fields
// are naturally aligned words in shared memory, as atomic_ref needs them.
template <typename T>
inline T atomicLoadAcquire (const T& value) noexcept
{
    const T result = *static_cast<const volatile T*> (&value);
    _ReadWriteBarrier();
    return result;
}

template <typename T>
inline T atomicLoadRelaxed (const T& value) noexcept
{
    return *static_cast<const volatile T*> (&value);
}

template <typename T>
inline void atomicStoreRelease (T& value, T newValue) noexcept
{
    _ReadWriteBarrier();
    *static_cast<volatile T*> (&value) = newValue;
}

template <typename T>
inline void atomicStoreRelaxed (T& value, T newValue) noexcept
{
    *static_cast<volatile T*> (&value) = newValue;
}

inline void atomicAddRelaxed (std::uint32_t& value, std::uint32_t amount) noexcept
{
    _InterlockedExchangeAdd (reinterpret_cast<volatile long*> (&value), (long) amount);
}

inline void atomicAddRelaxed (std::uint64_t& value, std::uint64_t amount) noexcept
{
    _InterlockedExchangeAdd64 (reinterpret_cast<volatile __int64*> (&value), (__int64) amount);
}

#else

// GCC and Clang, in every standard.
template <typename T>
inline T atomicLoadAcquire (const T& value) noexcept
{
    return __atomic_load_n (const_cast<T*> (&value), __ATOMIC_ACQUIRE);
}

template <typename T>
inline T atomicLoadRelaxed (const T& value) noexcept
{
    return __atomic_load_n (const_cast<T*> (&value), __ATOMIC_RELAXED);
}

template <typename T>
inline void atomicStoreRelease (T& value, T newValue) noexcept
{
    __atomic_store_n (&value, newValue, __ATOMIC_RELEASE);
}

template <typename T>
inline void atomicStoreRelaxed (T& value, T newValue) noexcept
{
    __atomic_store_n (&value, newValue, __ATOMIC_RELAXED);
}

template <typename T>
inline void atomicAddRelaxed (T& value, T amount) noexcept
{
    __atomic_fetch_add (&value, amount, __ATOMIC_RELAXED);
}

#endif

struct SharedAudioHeader
{
    // Producer-owned cache line.
    alignas (128) std::uint64_t writeIndex;
    std::uint64_t framesWritten;

    // Consumer-owned cache line.
    alignas (128) std::uint64_t readIndex;
    std::uint64_t underrunFrames;

    // Control / diagnostics.
    alignas (128) std::uint32_t targetSampleRate; // written by plugin
    std::uint32_t generation;                     // bumped when CEF stream restarts
    std::uint32_t sourceSampleRate;
    std::uint32_t sourceChannels;
    std::uint32_t producerAlive;
    std::uint32_t streamActive;

    alignas (128) std::uint64_t droppedFrames;
};

struct SharedAudio
{
    SharedAudioHeader header;
    alignas (128) float samples[kAudioRingFrames * kAudioChannels];
};

static_assert (offsetof (SharedAudio, samples) % 128 == 0);
#if defined(__cpp_lib_atomic_ref) && __cpp_lib_atomic_ref >= 201806L
static_assert (std::atomic_ref<std::uint64_t>::is_always_lock_free);
#endif

/** Owns the mapping of the audio ring. Created once by the plugin and kept
    alive for the whole plugin lifetime, so the audio thread never sees the
    mapping change.
*/
class SharedAudioBuffer
{
public:
    SharedAudioBuffer() = default;

    bool create();
    bool attach (const std::string& name);

    SharedAudio* get() const noexcept { return ring_; }
    const std::string& name() const noexcept { return memory_.name(); }

    void setTargetSampleRate (double sampleRate) noexcept;
    double getTargetSampleRate() const noexcept;

private:
    SharedMemoryRegion memory_;
    SharedAudio* ring_ = nullptr;
};

/** Helper-process side. Not safe for multiple producers. */
class AudioRingProducer
{
public:
    explicit AudioRingProducer (SharedAudio& ring) : ring_ (ring) {}

    void pushInterleaved (const float* stereo, int frames) noexcept;
    void pushPlanar (const float* left, const float* right, int frames) noexcept;
    void streamStarted (double sourceRate, int channels) noexcept;
    void streamStopped() noexcept;
    void setAlive (bool alive) noexcept;

    std::uint64_t getDroppedFrames() const noexcept
    {
        return atomicLoadRelaxed (ring_.header.droppedFrames);
    }

private:
    SharedAudio& ring_;
};

/** Plugin audio-thread side. Not safe for multiple consumers. */
class AudioRingConsumer
{
public:
    explicit AudioRingConsumer (SharedAudio& ring) : ring_ (ring) {}

    /** Reads up to \p frames frames, applying short fades on underrun/resume. */
    void pull (float* left, float* right, int frames) noexcept;

    /** Reads only frames that are actually available (no silence padding).
        Returns the number of frames read. Used by the analysis tap. */
    int pullAvailable (float* left, float* right, int maxFrames) noexcept;

    /** Throws away up to \p frames frames (used when bypassed). */
    void discard (int frames) noexcept;

    /** Flushes the ring. Call only while the audio callback is not running. */
    void reset() noexcept;

    std::uint64_t getUnderrunFrames() const noexcept;
    std::uint64_t getDroppedFrames() const noexcept;

private:
    SharedAudio& ring_;
    int fadeInRemaining_ = 0;
    std::uint32_t lastGeneration_ = 0;
    bool generationInitialised_ = false;
};

} // namespace gl::web
