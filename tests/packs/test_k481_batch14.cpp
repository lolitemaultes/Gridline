// K-481 batch 14: the dynamics banks (Clipper, Compressor, Gate, Limiter, Maximizer,
// Multiband, Transient) hold exactly 16 factory presets each. A count changes only with its bank batch.
#include <string>
#include "../Check.h"
#include "../../src/core/PluginInfo.h"

using namespace gl;

int main() {
  for (const char* ty : {"gl.clipper", "gl.comp", "gl.gate", "gl.limiter", "gl.maximizer", "gl.multiband", "gl.transient"}) {
    const PluginInfo* info = findPlugin(ty);
    expect(info != nullptr, (std::string("catalogue has ") + ty).c_str());
    if (!info) continue;
    expect(info->presets.size() == 16, (std::string(ty) + " has 16 presets (K-481 batch 14)").c_str());
  }
  return finish();
}
