// Gridline - the JSON reader (core/Json.h) and lists or objects inside each other. It followed them without a limit: a text of some
// 40,000 brackets (40 KB) used up the stack and ended Gridline. Songs, settings and what other people send in a shared song are read by
// it. 512 levels are read, one more is refused like any other text that is no JSON; a song has about 7.
#include <cstdio>
#include <string>
#include <thread>
#include "../src/core/Json.h"
#include "Check.h"

using namespace gl;

namespace {
std::string lists(size_t n) { return std::string(n, '[') + "1" + std::string(n, ']'); }
std::string objects(size_t n) {
  std::string s;
  for (size_t i = 0; i < n; ++i) s += "{\"a\":";
  return s + "1" + std::string(n, '}');
}
std::string mixed(size_t n) {
  std::string s, end;
  for (size_t i = 0; i < n; ++i) s += i % 2 ? "{\"a\":" : "[", end += i % 2 ? '}' : ']';
  return s + "1" + std::string(end.rbegin(), end.rend());
}
bool reads(const std::string& text) {
  Json j;
  size_t at = 0;
  const bool ok = jsonParse(text, j, &at);
  return ok || at > text.size();  // (refused: with a place inside the text)
}
}  // namespace

int main() {
  const std::pair<const char*, std::string (*)(size_t)> kinds[] = {{"lists", lists}, {"objects", objects}, {"both in turn", mixed}};
  for (const auto& [name, make] : kinds) {
    char what[160];
    std::snprintf(what, sizeof what, "%s: 512 inside each other are read, 513 are refused", name);
    expect(reads(make(512)) && !reads(make(513)), what);
    Json back;
    std::snprintf(what, sizeof what, "%s: what was read at the limit is written again as it was", name);
    expect(jsonParse(make(512), back) && jsonCompact(back) == make(512), what);
    std::snprintf(what, sizeof what, "%s: 40,000 and a million, closed or cut off, are refused; Gridline goes on", name);
    bool none = true;
    for (const size_t n : {size_t{40000}, size_t{1000000}}) {
      const std::string text = make(n);
      none = none && !reads(text) && !reads(text.substr(0, text.size() / 2)) && !reads("{\"tracks\":[1,2],\"x\":" + text + "}");
    }
    expect(none, what);
  }
  // The limit is about depth, not about how many there are.
  std::string wide = "[";
  for (int i = 0; i < 100000; ++i) wide += "[1],{\"a\":[]},";
  expect(reads(wide + "0]"), "200,000 lists and objects beside each other are read");
  bool ok = false;
  std::thread([&] { ok = reads(objects(512)) && !reads(objects(1000000)); }).join();  // (a thread of its own has a smaller stack on some systems)
  expect(ok, "the same on a thread");
  return finish();
}
