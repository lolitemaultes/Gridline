// Gridline - K-538: Pocket FX's slot "post gain" (40 x v - 20 dB in pocket_dsp.cpp) and "wet balance" (a pan of the
// wet signal) read "50%" in the editor's bars, hints and automation. With ParamDesc's display mapping they read
// "+0.0 dB" and "Centred"; the stored values (0..1) are unchanged. The slot's On toggle has no unit.
#include <cmath>
#include <cstdio>
#include <string>
#include "../Check.h"
#include "core/ParamText.h"
#include "core/PluginInfo.h"
#include "packs/dynamics/dynamics.h"

using namespace gl;
namespace dyn = gl::packs::dynamics;

int main() {
  const PluginInfo* p = findPlugin("gl.pocketrack");
  expect(p != nullptr, "pocket fx: registered");
  if (!p) return finish();
  auto row = [&](int f, double v, const char* text) {
    for (int s = 0; s < dyn::kPkSlots; ++s) {
      const ParamDesc& d = p->params[static_cast<size_t>(dyn::pkParam(s, f))];
      const std::string got = d.format(v);
      char name[200];
      std::snprintf(name, sizeof name, "%s: %.3f reads \"%s\" (got \"%s\")", d.name.c_str(), v, text, got.c_str());
      expect(got == text, name);
      double back = -1;
      const bool ok = paramtext::parse(d, got, back);
      std::snprintf(name, sizeof name, "%s: \"%s\" types back as %.3f (got %.4f)", d.name.c_str(), got.c_str(), v, back);
      expect(ok && std::fabs(back - v) < 1e-9, name);
      expect(d.min == 0.0 && d.max == 1.0, (d.name + ": stored 0..1 (unchanged)").c_str());
    }
  };
  row(dyn::PkPost, 0.5, "+0.0 dB");
  row(dyn::PkPost, 0.0, "-20.0 dB");
  row(dyn::PkPost, 1.0, "+20.0 dB");
  row(dyn::PkPost, 0.35, "-6.0 dB");
  row(dyn::PkPan, 0.5, "Centred");
  row(dyn::PkPan, 0.0, "100% left");
  row(dyn::PkPan, 0.75, "50% right");
  const ParamDesc& post = p->params[static_cast<size_t>(dyn::pkParam(0, dyn::PkPost))];
  double v = -1;
  expect(paramtext::parse(post, "-6", v) && std::fabs(v - 0.35) < 1e-9, "post gain: a bare -6 is -6 dB");
  const ParamDesc& on = p->params[static_cast<size_t>(dyn::pkParam(0, dyn::PkP0))];
  expect(on.kind == ParamKind::Toggle && on.unit.empty(), "slot on: a toggle with no unit");
  expect(on.format(1) == "On", "slot on: reads On");
  return finish();
}
