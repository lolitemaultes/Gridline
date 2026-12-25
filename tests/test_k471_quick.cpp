// Gridline - K-471 P2/P3 (0.8.0): structural checks of the quick wins (counts, never times).
//   i18n    : a translated text looked up again makes no heap allocation (first look-up by the caller's
//             pointer), and a reused buffer with other text still gets its own translation.
//   plugins : the collaboration panel's installed-plugin list read from the song equals the list read
//             from its whole text (which it no longer makes).
//   serials : songToJson on the thread marked as the interface thread is counted; on another thread not.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <thread>
#include "Check.h"
#include "collab/Session.h"
#include "core/I18n.h"
#include "core/Project.h"
#include "core/Song.h"

namespace {
std::atomic<uint64_t> gAllocs{0};
}  // namespace

void* operator new(std::size_t n) {
  gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;

namespace {

void testI18n() {
  std::string err;
  expect(i18n::setLanguage("pseudo", "", &err), "i18n: the layout-test language is set");
  const char* kLong = "A text longer than fifteen bytes for the look-up";
  const char* first = i18n::tr(kLong);
  expect(first && std::strcmp(first, kLong) != 0, "i18n: the text is translated (pseudo)");
  const uint64_t a0 = gAllocs.load();
  const char* again = nullptr;
  for (int i = 0; i < 1000; ++i) again = i18n::tr(kLong);
  const uint64_t used = gAllocs.load() - a0;
  std::printf("# 1000 look-ups of a known text: %llu heap allocations\n", static_cast<unsigned long long>(used));
  expect(used == 0, "i18n: looking up a known text again allocates nothing");
  expect(again == first, "i18n: the same text gives the same stable pointer");

  // A buffer reused for other text: never the old translation.
  char buf[96];
  std::snprintf(buf, sizeof buf, "%s", "Buffer text number one, also long enough");
  const std::string one = i18n::tr(buf);
  std::snprintf(buf, sizeof buf, "%s", "Buffer text number two, quite different");
  const std::string two = i18n::tr(buf);
  expect(one != two, "i18n: a reused buffer with other text gets its own translation");
  expect(two == i18n::tr("Buffer text number two, quite different"), "i18n: and it equals that text's translation from a literal");
  expect(std::string(i18n::tr("Buffer text number one, also long enough")) == one, "i18n: the first text still translates as before");

  // A language switch forgets the pointers (the old texts stay valid).
  const std::string before = first;
  expect(i18n::setLanguage("en", "", &err), "i18n: back to English");
  expect(i18n::tr(kLong) == kLong, "i18n: English returns the text itself");
  expect(before == first, "i18n: the earlier language's text is still valid after the switch");
  expect(i18n::setLanguage("pseudo", "", &err) && std::string(i18n::tr(kLong)) == before, "i18n: switched again, the same translation");
  i18n::setLanguage("en", "", &err);
}

void testForeignPlugins() {
  Song s = makeEmptySong();
  Channel a;
  a.id = s.nextId++;
  a.name = "Lead";
  a.plugin.type = "vst3:AAAA0000";
  PluginState nf;
  nf.type = "clap:com.example.arp";
  a.noteFx.push_back(nf);
  nf.type = "gl.arp";
  a.noteFx.push_back(nf);
  s.channels.push_back(a);
  Channel b;
  b.id = s.nextId++;
  b.name = "Drums";
  b.plugin.type = "gl.sampler";
  s.channels.push_back(b);
  for (size_t m = 0; m < s.mixer.size() && m < 3; ++m) {
    if (m == 2) s.mixer[m].name.clear();
    if (s.mixer[m].slots.size() > 2) {
      s.mixer[m].slots[0].plugin.type = "gl.reverb";
      s.mixer[m].slots[2].plugin.type = m == 0 ? "vst2:12345" : "au:aufx:dely:appl";
    }
  }
  const auto fromSong = collab::foreignPlugins(s);
  const auto fromText = collab::foreignPlugins(songToJson(s, false));
  std::printf("# installed plugins listed: %zu\n", fromSong.size());
  expect(fromSong.size() >= 4, "plugins: the channel, its note processor and the mixer slots are listed");
  expect(fromSong == fromText, "plugins: read from the song equals read from its text");
}

void testSerials() {
  const Song s = makeEmptySong();
  markInterfaceThread();
  const uint64_t s0 = interfaceThreadSerializations();
  (void)songToJson(s);
  (void)projectToText(s);
  expect(interfaceThreadSerializations() - s0 == 2, "serials: two serializations on the interface thread are counted");
  std::thread t([&s] {
    (void)projectToText(s);
    (void)songToJson(s, false);
  });
  t.join();
  expect(interfaceThreadSerializations() - s0 == 2, "serials: a worker's serializations are not");
}

}  // namespace

int main() {
  testI18n();
  testForeignPlugins();
  testSerials();
  return finish();
}
