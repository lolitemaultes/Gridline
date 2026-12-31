// Gridline - guard bytes round every block of memory of a test: a write past an end is counted when the block is
// freed (gDamaged; tDamaged: by this thread). Replaces operator new and delete, so one file of a program includes it.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>

namespace {
constexpr size_t kGuard = 512;
constexpr unsigned char kFill = 0xA5;
struct Head {
  void* raw;
  size_t size;
};
std::atomic<long> gDamaged{0};
thread_local long tDamaged = 0;  // found by this thread

void* guardedNew(size_t n, size_t align) {
  align = align < 16 ? 16 : align;
  const size_t more = 2 * kGuard + align + sizeof(Head);
  void* raw = n > SIZE_MAX - more ? nullptr : std::malloc(n + more);
  if (!raw) throw std::bad_alloc();
  const uintptr_t at = (reinterpret_cast<uintptr_t>(raw) + sizeof(Head) + kGuard + align - 1) / align * align;
  auto* p = reinterpret_cast<unsigned char*>(at);
  const Head h{raw, n};
  std::memcpy(p - kGuard - sizeof(Head), &h, sizeof h);
  std::memset(p - kGuard, kFill, kGuard);
  std::memset(p + n, kFill, kGuard);
  return p;
}
void* guardedNewOrNull(size_t n, size_t align) noexcept {
  try {
    return guardedNew(n, align);
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}
void guardedDelete(void* v) {
  if (!v) return;
  auto* p = static_cast<unsigned char*>(v);
  Head h;
  std::memcpy(&h, p - kGuard - sizeof(Head), sizeof h);
  bool ok = true;
  for (size_t k = 0; k < kGuard && ok; ++k) ok = p[h.size + k] == kFill && p[k - kGuard] == kFill;
  if (!ok) gDamaged.fetch_add(1), ++tDamaged;
  std::free(h.raw);
}
}  // namespace
void* operator new(size_t n) { return guardedNew(n, 16); }
void* operator new[](size_t n) { return guardedNew(n, 16); }
void* operator new(size_t n, std::align_val_t a) { return guardedNew(n, static_cast<size_t>(a)); }
void* operator new[](size_t n, std::align_val_t a) { return guardedNew(n, static_cast<size_t>(a)); }
void operator delete(void* p) noexcept { guardedDelete(p); }
void operator delete[](void* p) noexcept { guardedDelete(p); }
void operator delete(void* p, size_t) noexcept { guardedDelete(p); }
void operator delete[](void* p, size_t) noexcept { guardedDelete(p); }
void operator delete(void* p, std::align_val_t) noexcept { guardedDelete(p); }
void operator delete[](void* p, std::align_val_t) noexcept { guardedDelete(p); }
void operator delete(void* p, size_t, std::align_val_t) noexcept { guardedDelete(p); }
void operator delete[](void* p, size_t, std::align_val_t) noexcept { guardedDelete(p); }
// The no-throw forms (std::stable_sort asks for its buffer with one): a C++ library may give them memory of its own
// instead of calling the ones above, and the delete above would then look for guards that are not there.
void* operator new(size_t n, const std::nothrow_t&) noexcept { return guardedNewOrNull(n, 16); }
void* operator new[](size_t n, const std::nothrow_t&) noexcept { return guardedNewOrNull(n, 16); }
void* operator new(size_t n, std::align_val_t a, const std::nothrow_t&) noexcept { return guardedNewOrNull(n, static_cast<size_t>(a)); }
void* operator new[](size_t n, std::align_val_t a, const std::nothrow_t&) noexcept { return guardedNewOrNull(n, static_cast<size_t>(a)); }
void operator delete(void* p, const std::nothrow_t&) noexcept { guardedDelete(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { guardedDelete(p); }
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept { guardedDelete(p); }
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept { guardedDelete(p); }
