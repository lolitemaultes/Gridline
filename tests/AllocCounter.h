// Gridline - tests: the nothrow forms of operator new / delete for a test that replaces the plain ones to count
// allocations (j109-style counters). Include it once, in that test's .cpp, after its own replacements.
//
// The standard library also allocates through the nothrow forms (std::stable_sort / std::stable_partition take
// their temporary buffer with nothrow new and give it back through the plain delete). A test that replaced only the
// plain forms with malloc / free then freed the runtime's new with free: ASan's alloc-dealloc-mismatch. These forward
// to the test's own plain operator new / delete, so the pairs always match and the nothrow allocations are counted
// exactly as the test counts the others. (One header for every such test, so they cannot drift.)
#pragma once
#include <cstddef>
#include <new>

void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
  try {
    return ::operator new(n);
  } catch (...) {
    return nullptr;
  }
}
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept {
  try {
    return ::operator new[](n);
  } catch (...) {
    return nullptr;
  }
}
void operator delete(void* p, const std::nothrow_t&) noexcept { ::operator delete(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { ::operator delete[](p); }
