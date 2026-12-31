// Gridline - K-471 S1b (0.8.0): an FL import's origin data (Song::flOrigin, often megabytes) is shared
// by every copy of the song until one copy changes it. Counts, never times:
//   copy   copying project L with a 16 MB origin blob allocates less than 1 MB more than copying it
//          without (the blob is shared, not copied);
//   edit   a whole-song edit (Document::editSong copies the song, runs the edit, compares) likewise;
//   cow    a copy that changes its origin data leaves the other copy's alone; equal songs compare equal,
//          changed ones not.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include "Check.h"
#include "core/Document.h"
#include "core/Song.h"
#include "engine/BenchSongs.h"

namespace {
std::atomic<uint64_t> gBytes{0};
}  // namespace

void* operator new(std::size_t n) {
  gBytes.fetch_add(n, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  gBytes.fetch_add(n, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
  gBytes.fetch_add(n, std::memory_order_relaxed);
  return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept {
  gBytes.fetch_add(n, std::memory_order_relaxed);
  return std::malloc(n ? n : 1);
}
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace gl;

namespace {

constexpr size_t kBlob = size_t{16} << 20;

double mb(uint64_t b) { return static_cast<double>(b) / (1024.0 * 1024.0); }

uint64_t copyBytes(const Song& s) {
  const uint64_t b0 = gBytes.load();
  Song c = s;
  const uint64_t b1 = gBytes.load();
  if (c.ppq != s.ppq) std::abort();  // (keeps the copy)
  return b1 - b0;
}

uint64_t editBytes(const Song& s) {
  Document d(s);
  const uint64_t b0 = gBytes.load();
  d.editSong("Tempo", [](Song& x) { x.tempo += 1.0; });
  return gBytes.load() - b0;
}

}  // namespace

int main() {
  Song plain;
  std::string err;
  expect(benchsongs::make("L", plain, &err), ("project L made " + err).c_str());
  Song fl = plain;
  fl.flOrigin.blobs["bench"] = std::string(kBlob, 'x');
  fl.flOrigin.blobs["slot"] = "12/3";

  const uint64_t cPlain = copyBytes(plain), cFl = copyBytes(fl);
  char name[200];
  std::snprintf(name, sizeof name, "copy: L with a 16 MB origin blob allocates %.2f MB more than without (< 1 MB)", mb(cFl - cPlain));
  expect(cFl < cPlain + (uint64_t{1} << 20), name);

  const uint64_t ePlain = editBytes(plain), eFl = editBytes(fl);
  std::snprintf(name, sizeof name, "edit: a whole-song edit with the blob allocates %.2f MB more than without (< 1 MB)", mb(eFl - ePlain));
  expect(eFl < ePlain + (uint64_t{1} << 20), name);

  // Copy on write.
  Song a = fl;
  Song b = a;
  expect(a == b, "cow: a copy equals its original");
  b.flOrigin.blobs["new"] = "y";
  expect(a.flOrigin.blobs.count("new") == 0 && b.flOrigin.blobs.count("new") == 1, "cow: a change to one copy's origin data leaves the other's alone");
  expect(b.flOrigin.blobs.count("bench") == 1 && b.flOrigin.blobs.find("bench")->second.size() == kBlob &&
             a.flOrigin.blobs.find("slot")->second == "12/3",
         "cow: both keep everything they had");
  expect(!(a == b), "cow: they no longer compare equal");
  Song c2 = a;
  c2.flOrigin.blobs["slot"] = "12/3";  // the same value written: still equal
  expect(a == c2, "cow: writing the same value keeps them equal");
  Song empty;
  Song e2 = empty;
  expect(empty.flOrigin.empty() && e2 == empty, "cow: songs without origin data compare equal");
  return finish();
}
