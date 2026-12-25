// 0.8.0: what Plasma's editor shows before the engine's first block (the dots of the LFOs and envelopes) starts at 0,
// whatever stood in the instrument's memory before. Every block the test asks for is filled with a byte first.
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>

#include "../Check.h"
#include "engine/Generators.h"
#include "packs/plasma/plasma.h"

namespace {
int gFill = -1;
void* take(size_t n) {
  void* p = std::malloc(n ? n : 1);
  if (!p) throw std::bad_alloc();
  if (gFill >= 0) std::memset(p, gFill, n);
  return p;
}
}  // namespace
void* operator new(size_t n) { return take(n); }
void* operator new[](size_t n) { return take(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }
void operator delete[](void* p, size_t) noexcept { std::free(p); }

int main() {
  using namespace gl;
  for (const int fill : {0x00, 0x3F, 0xFF}) {
    gFill = fill;
    auto g = createGenerator("gl.plasma");
    gFill = -1;
    packs::plasma::LiveView v;
    const std::string with = " (memory filled with " + std::to_string(fill) + ")";
    expect(packs::plasma::liveView(g.get(), v), ("Plasma has live values" + with).c_str());
    const auto zero = [](const auto& a) {
      for (const float x : a)
        if (!(x == 0)) return false;
      return true;
    };
    expect(zero(v.lfoRead), ("the LFOs' dots start at the shape's beginning" + with).c_str());
    expect(zero(v.envProgress), ("the envelopes' dots start at the stage's beginning" + with).c_str());
    expect(zero(v.oscPos) && zero(v.env) && zero(v.envTime) && zero(v.lfo) && zero(v.lfoPhase) && zero(v.fxMeter) && zero(v.mod) && zero(v.filterCut) && zero(v.source),
           ("the other live values start at 0" + with).c_str());
  }
  return finish();
}
