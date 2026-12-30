#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace gl::web
{
/** A POSIX shared-memory mapping.

    The region is created by the plugin process and attached by the helper
    process. Names are short (macOS limits them to 31 characters) and are
    unlinked by the creating process when the mapping is destroyed.
*/
class SharedMemoryRegion
{
public:
    SharedMemoryRegion() = default;
    ~SharedMemoryRegion();

    SharedMemoryRegion (const SharedMemoryRegion&) = delete;
    SharedMemoryRegion& operator= (const SharedMemoryRegion&) = delete;

    SharedMemoryRegion (SharedMemoryRegion&& other) noexcept;
    SharedMemoryRegion& operator= (SharedMemoryRegion&& other) noexcept;

    /** Creates a fresh region. The name is generated from \p tag. */
    bool create (const char* tag, std::size_t bytes);

    /** Attaches to an existing region. */
    bool attach (const std::string& name, std::size_t bytes);

    void close();
    void unlink();

    bool isValid() const noexcept { return address_ != nullptr; }
    void* data() const noexcept { return address_; }
    std::size_t size() const noexcept { return size_; }
    const std::string& name() const noexcept { return name_; }

private:
    std::string name_;
    void* address_ = nullptr;
    std::size_t size_ = 0;
    bool ownsName_ = false;
};

} // namespace gl::web
