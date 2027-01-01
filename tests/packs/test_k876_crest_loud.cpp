// K-876: a level past the reach of Crest's gain table (+108 dB inside a band) is held at the table's end. The level became
// a whole number too large for its type, then a negative place in the table, and the program stopped.
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Effects.h"

using namespace gl;

namespace {
const PluginInfo* gIn = nullptr;

void set(PluginState& st, const std::string& name, double v) {
  for (size_t i = 0; i < gIn->params.size(); ++i)
    if (gIn->params[i].name == name) {
      st.params[i] = static_cast<float>(gIn->params[i].clamp(v));
      return;
    }
  expect(false, ("there is a control named " + name).c_str());
}

struct Rig {
  std::unique_ptr<Effect> fx = createEffect("gl.master");
  PluginState st;
  ProcessContext ctx;
  std::vector<float> L = std::vector<float>(256), R = std::vector<float>(256);
  unsigned r = 1;
  bool finite = true;
  double peak = 0;
  Rig(const PluginState& s, double sr) : st(s) {
    ctx.sampleRate = sr;
    fx->prepareHost(st, sr);
  }
  void run(int blocks, float amp) {
    finite = true, peak = 0;
    for (int b = 0; b < blocks; ++b) {
      for (size_t i = 0; i < L.size(); ++i) {
        r = r * 1664525u + 1013904223u;
        L[i] = R[i] = amp * (static_cast<float>(static_cast<int>(r)) / 2147483648.f);
      }
      if (std::isnan(amp) || std::isinf(amp)) std::fill(L.begin(), L.end(), amp), std::fill(R.begin(), R.end(), amp);
      fx->process(st, ctx, L.data(), R.data(), static_cast<int>(L.size()));
      for (const auto* v : {&L, &R})
        for (float x : *v) finite = finite && std::isfinite(x), peak = std::max(peak, std::fabs(static_cast<double>(x)));
    }
  }
};
}  // namespace

int main() {
  gIn = findPlugin("gl.master");
  expect(gIn != nullptr, "Crest is there");
  if (!gIn) return finish();
  const PluginState def = defaultPluginState("gl.master");
  {  // the way it was found: three controls and full-level noise
    PluginState st = def;
    set(st, "High point 1 y", 1), set(st, "High post gain (ref.)", 2000), set(st, "High attack (ref.)", 5312.74);
    Rig g(st, 48000);
    g.run(600, 1.f);
    expect(g.finite && g.peak > 0.01, "an opened High curve at full gain: loud noise plays on");
  }
  static const char* bands[4] = {"Low", "Mid", "High", "Master"};
  for (double sr : {44100.0, 48000.0, 96000.0, 192000.0})
    for (int os : {0, 1, 3}) {
      if (os == 3 && sr > 48000) continue;
      for (int rms = 0; rms < 2; ++rms) {
        bool ok = true, back = true;
        for (const char* b : bands) {
          PluginState st = def;
          set(st, "Oversampling (ref.)", os);
          set(st, std::string(b) + " detector (ref.)", rms);
          set(st, std::string(b) + " pre gain (ref.)", 2000);
          Rig g(st, sr);
          for (float amp : {3e5f, 1e10f, 1e18f}) g.run(24, amp), ok = ok && g.finite;
          // Broken numbers from a plugin before this one: nothing may stop the program.
          for (float amp : {std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) g.run(4, amp);
          g.run(4, 0.5f);
          back = back && g.L.size() == 256;
        }
        const std::string t = std::to_string(static_cast<int>(sr)) + " Hz, oversampling " + std::to_string(1 << os) + "x, " + (rms ? "RMS" : "peak");
        expect(ok, ("each band far past the table: finite, " + t).c_str());
        expect(back, ("infinite and broken input: still running, " + t).c_str());
      }
    }
  return finish();
}
