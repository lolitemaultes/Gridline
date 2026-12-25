// Gridline - K-538: Finger Bass's tone knobs are stored 0..1 (flat at 0.5) and act as (v - 0.5) x 24 dB, as the
// editor's knobs read, but hints, automation and the type-in box said "50%". A display mapping on ParamDesc
// shows them in dB; the stored value, range, default and normalisation stay as they were (saved projects,
// presets and the FL import are untouched), and other parameters read as before.
#include <cmath>
#include <cstdio>
#include <string>
#include "../Check.h"
#include "core/ParamText.h"
#include "core/PluginInfo.h"
#include "core/PluginParams.h"
#include "packs/synths/va.h"

using namespace gl;
namespace va = gl::packs::synths::va;

int main() {
  const PluginInfo* p = findPlugin("gl.fingerbass");
  expect(p != nullptr, "finger bass: registered");
  if (!p) return finish();
  const int ks[3] = {va::BbBass, va::BbMid, va::BbTreble};
  for (int k : ks) {
    const ParamDesc& d = p->params[static_cast<size_t>(k)];
    const std::string nm = d.name;
    expect(d.min == 0.0 && d.max == 1.0 && d.def == 0.5, (nm + ": stored range 0..1, flat at 0.5 (unchanged)").c_str());
    expect(std::fabs(d.toNormalized(0.75) - 0.75) < 1e-12, (nm + ": normalisation unchanged").c_str());
    const struct {
      double v;
      const char* text;
    } rows[] = {{0.5, "+0.0 dB"}, {1.0, "+12.0 dB"}, {0.0, "-12.0 dB"}, {0.25, "-6.0 dB"}, {0.625, "+3.0 dB"}};
    for (const auto& r : rows) {
      const std::string f = d.format(r.v);
      char name[160];
      std::snprintf(name, sizeof name, "%s: %.3f reads \"%s\" (got \"%s\")", nm.c_str(), r.v, r.text, f.c_str());
      expect(f == r.text, name);
      double back = -1;
      const bool ok = paramtext::parse(d, r.text, back);
      std::snprintf(name, sizeof name, "%s: \"%s\" types back as %.3f (got %.4f)", nm.c_str(), r.text, r.v, back);
      expect(ok && std::fabs(back - r.v) < 1e-9, name);
    }
    double v = -1;
    expect(paramtext::parse(d, "6", v) && std::fabs(v - 0.75) < 1e-9, (nm + ": a bare 6 is +6 dB").c_str());
    expect(paramtext::parse(d, "+40 dB", v) && v == 1.0, (nm + ": past the range clamps to the top").c_str());
  }
  // Other parameters read as before.
  const PluginInfo* tw = findPlugin("gl.twinva");
  if (tw) {
    for (const ParamDesc& d : tw->params)
      if (d.unit == "%" && d.min == 0.0 && d.max == 1.0) {
        expect(d.format(0.5) == "50%", (d.name + ": a percent parameter still reads 50%").c_str());
        break;
      }
  }
  return finish();
}
