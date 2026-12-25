// Gridline - K-538: parameter units that read wrong in hints, automation and type-in. Analyzer's Tilt is a
// slope (dB/oct, not dB); Hardware Insert's round trip and offset are whole samples; Spline Scratch's
// attack and release are milliseconds and its volume a percentage; Tracker Sampler's level is a percentage
// (its editor already reads it so). Each reads back as itself in the type-in box.
#include <cstdio>
#include <string>
#include "../Check.h"
#include "core/ParamText.h"
#include "core/PluginInfo.h"
#include "core/PluginParams.h"
#include "core/TrackerData.h"
#include "packs/models/metal.h"

using namespace gl;

namespace {
void check(const std::string& typeS, int k, const char* unit, double v, const char* text) {
  const char* type = typeS.c_str();
  const PluginInfo* p = findPlugin(typeS);
  char name[160];
  std::snprintf(name, sizeof name, "%s #%d: registered", type, k);
  expect(p != nullptr && k < static_cast<int>(p->params.size()), name);
  if (!p || k >= static_cast<int>(p->params.size())) return;
  const ParamDesc& d = p->params[static_cast<size_t>(k)];
  std::snprintf(name, sizeof name, "%s %s: unit \"%s\" (is \"%s\")", type, d.name.c_str(), unit, d.unit.c_str());
  expect(d.unit == unit, name);
  const std::string f = d.format(v);
  std::snprintf(name, sizeof name, "%s %s: %g reads \"%s\" (got \"%s\")", type, d.name.c_str(), v, text, f.c_str());
  expect(f == text, name);
  double back = -1e9;
  std::snprintf(name, sizeof name, "%s %s: \"%s\" types back as %g", type, d.name.c_str(), f.c_str(), v);
  expect(paramtext::parse(d, f, back) && std::abs(back - v) < 1e-6 * (1 + std::abs(v)), name);
}
}  // namespace

int main() {
  check("gl.analyzer", pp::AnzSlope, "dB/oct", 3.0, "3.00 dB/oct");
  check("gl.hwinsert", pp::HwLatency, "smp", 480.0, "480 smp");
  check("gl.hwinsert", pp::HwOffset, "smp", -12.0, "-12 smp");
  check("gl.splinescratch", packs::models::metal::SsAttack, "ms", 25.0, "25.0 ms");
  check("gl.splinescratch", packs::models::metal::SsRelease, "ms", 2500.0, "2500.0 ms");
  check("gl.splinescratch", packs::models::metal::SsVolume, "%", 0.8, "80%");
  check(tracker::kInstrumentType, tracker::PLevel, "%", 1.5, "150%");
  return finish();
}
