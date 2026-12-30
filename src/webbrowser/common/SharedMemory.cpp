#include "SharedMemory.h"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <random>
#include <utility>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace gl::web
{
namespace
{
    constexpr std::size_t kMacShmNameLimit = 30; // macOS PSHMNAMLEN is 31 including terminator

    std::uint32_t randomToken()
    {
        static const std::uint32_t token = []
        {
            std::random_device rd;
            return (std::uint32_t) (rd() & 0xffffu);
        }();
        return token;
    }

    std::string makeName (const char* tag)
    {
        static std::atomic<int> counter { 0 };
        char buffer[64];
        std::snprintf (buffer, sizeof (buffer), "/glwb%s%d_%d_%x",
                       tag, (int) getpid(), counter.fetch_add (1), randomToken());
        buffer[kMacShmNameLimit] = '\0';
        return buffer;
    }
} // namespace

SharedMemoryRegion::~SharedMemoryRegion()
{
    // The creator unlinks; an attached helper just unmaps.
    if (ownsName_)
        unlink();
    close();
}

SharedMemoryRegion::SharedMemoryRegion (SharedMemoryRegion&& other) noexcept
    : name_ (std::move (other.name_)),
      address_ (other.address_),
      size_ (other.size_),
      ownsName_ (other.ownsName_)
{
    other.name_.clear();
    other.address_ = nullptr;
    other.size_ = 0;
    other.ownsName_ = false;
}

SharedMemoryRegion& SharedMemoryRegion::operator= (SharedMemoryRegion&& other) noexcept
{
    if (this != &other)
    {
        if (ownsName_)
            unlink();
        close();
        name_ = std::move (other.name_);
        address_ = other.address_;
        size_ = other.size_;
        ownsName_ = other.ownsName_;
        other.name_.clear();
        other.address_ = nullptr;
        other.size_ = 0;
        other.ownsName_ = false;
    }
    return *this;
}

bool SharedMemoryRegion::create (const char* tag, std::size_t bytes)
{
    close();
    if (bytes == 0)
        return false;

    for (int attempt = 0; attempt < 8; ++attempt)
    {
        auto candidate = makeName (tag);
        const int fd = ::shm_open (candidate.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);

        if (fd < 0)
        {
            if (errno == EEXIST)
                continue;
            return false;
        }

        if (::ftruncate (fd, (off_t) bytes) != 0)
        {
            ::close (fd);
            ::shm_unlink (candidate.c_str());
            return false;
        }

        void* mapped = ::mmap (nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        ::close (fd);

        if (mapped == MAP_FAILED)
        {
            ::shm_unlink (candidate.c_str());
            return false;
        }

        name_ = std::move (candidate);
        address_ = mapped;
        size_ = bytes;
        ownsName_ = true;
        return true;
    }

    return false;
}

bool SharedMemoryRegion::attach (const std::string& name, std::size_t bytes)
{
    close();
    if (name.empty() || bytes == 0)
        return false;

    const int fd = ::shm_open (name.c_str(), O_RDWR, 0);
    if (fd < 0)
        return false;

    struct stat st {};
    if (::fstat (fd, &st) != 0 || (std::size_t) st.st_size < bytes)
    {
        ::close (fd);
        return false;
    }

    void* mapped = ::mmap (nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close (fd);

    if (mapped == MAP_FAILED)
        return false;

    name_ = name;
    address_ = mapped;
    size_ = bytes;
    ownsName_ = false;
    return true;
}

void SharedMemoryRegion::close()
{
    if (address_ != nullptr)
    {
        ::munmap (address_, size_);
        address_ = nullptr;
    }
    size_ = 0;
}

void SharedMemoryRegion::unlink()
{
    if (! name_.empty())
    {
        ::shm_unlink (name_.c_str());
        name_.clear();
    }
    ownsName_ = false;
}

} // namespace gl::web
