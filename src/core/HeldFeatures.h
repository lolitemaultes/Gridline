// Gridline - features whose code is in the tree but that are held back from the release being cut.
// A held feature is offered nowhere a user can reach (plugin lists, menus, guide, MCP, scripting);
// projects that already use it keep its saved state untouched, so the release that offers it opens
// them again as they were.
#pragma once
#include <atomic>
#include <cstdlib>
#include <cstring>

namespace gl::held {

// Scribe (gl.scribe, packs/scribe and the audio clips' note edits): held for 0.8.0.
// Set to true to offer it again.
inline constexpr bool kScribeReleased = false;

namespace detail {
inline std::atomic<int>& scribeDev() {
  static std::atomic<int> v{-1};  // -1: not read yet; 0 / 1
  return v;
}
}  // namespace detail

// True when Scribe is offered: released, or a developer run with GRIDLINE_DEV_SCRIBE=1 in the
// environment (read at the first call), or a test that called offerScribeForDevelopment().
inline bool scribe() {
  if (kScribeReleased) return true;
  std::atomic<int>& d = detail::scribeDev();
  int v = d.load(std::memory_order_relaxed);
  if (v < 0) {
    const char* e = std::getenv("GRIDLINE_DEV_SCRIBE");
    v = e && *e && std::strcmp(e, "0") != 0 ? 1 : 0;
    int expected = -1;
    if (!d.compare_exchange_strong(expected, v, std::memory_order_relaxed)) v = expected;
  }
  return v == 1;
}

// Tests of Scribe's own engine and editor: offer it in this process. Call first thing in main,
// before anything reads the plugin catalogue (which is built once).
inline void offerScribeForDevelopment() { detail::scribeDev().store(1, std::memory_order_relaxed); }

}  // namespace gl::held
