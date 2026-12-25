// Gridline - K-481 batch 23 (2026-12-16): Pocket FX (gl.pocketrack) holds exactly its target of 32 factory presets, no
//   two share a name, and every preset loads a real module into each slot it sets (no out-of-range module type).
//   A bank that grows or shrinks changes this pin with it.
#include <cmath>
#include <set>
#include <string>
#include "../../src/core/PluginInfo.h"
#include "../../src/packs/dynamics/dynamics.h"
#include "../Check.h"

using namespace gl;
using namespace gl::packs::dynamics;

int main() {
  const PluginInfo* p = findPlugin("gl.pocketrack");
  expect(p != nullptr, "gl.pocketrack registered");
  if (!p) return finish();
  expect(p->presets.size() == 32, "gl.pocketrack has exactly 32 factory presets");
  std::set<std::string> names;
  bool typesOk = true;
  for (const auto& pr : p->presets) {
    names.insert(pr.name);
    for (const auto& kv : pr.values)
      for (int s = 0; s < kPkSlots; ++s)
        if (kv.first == pkParam(s, PkType)) {
          const int ty = static_cast<int>(std::lround(kv.second));
          if (ty < 0 || ty >= kPkTypes || *pocketModuleName(ty) == '\0') typesOk = false;
        }
  }
  expect(names.size() == p->presets.size(), "gl.pocketrack: preset names are unique");
  expect(typesOk, "gl.pocketrack: every preset slot names a known module");
  return finish();
}
