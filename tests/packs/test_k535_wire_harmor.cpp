// Gridline - K-535 triage item 2c (handoff/help/K535_ISSUES_TRIAGE.md): Halftone controls that were read and then
// dropped, or never read, now change the sound. Each at its default leaves the output exactly as before.
//   vel > attack / attack scale / release: velocity scales a part's envelope attack, decay and release times (a
//     hard note: shorter attack and decay, longer release; a soft one the other way).
//   unison phase: the unison copies start spread around the cycle (0.5 = all at the part's phase, as before).
//   predelay: the part starts that many seconds after the note.
//   glide variable: the glide time grows with the interval (an octave = the set time, at least a quarter of it).
//   legato limit: intervals wider than it start a new note instead of gliding (0 = no limit).
//   LFO amount: scales every LFO's depth (1 = as drawn).
//   EQ curve mix: how much of the drawn global EQ applies (1 = all of it).
//   blur low / blur high: the weight of the lower / upper neighbours in the harmonic blur (0.5 = equal, as before).
//   sub mode: Below puts the three sub partials at 1/2, 1/3 and 1/4 of the fundamental (Around: 0.5, 1.5, 2.5).
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include "../Check.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/models/harmor.h"

using namespace gl;
namespace hm = gl::packs::models::hm;

namespace {
constexpr double kSr = 48000;
constexpr int kBlock = 480;
// notes: (block, pitch, velocity, on) events
struct Ev {
  int block;
  double pitch;
  float vel;
  bool on;
};
std::vector<float> render(const PluginState& s, const std::vector<Ev>& evs, int blocks = 150) {
  auto g = packs::createGenerator(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  std::vector<float> out, L(kBlock), R(kBlock);
  for (int b = 0; b < blocks; ++b) {
    for (const Ev& e : evs)
      if (e.block == b) {
        const uint32_t id = static_cast<uint32_t>(e.pitch);
        if (e.on) g->noteOn(id, e.pitch, e.vel, 0);
        else g->noteOff(id, 0);
      }
    std::fill(L.begin(), L.end(), 0.f), std::fill(R.begin(), R.end(), 0.f);
    g->process(s, aux, ctx, L.data(), R.data(), kBlock);
    out.insert(out.end(), L.begin(), L.end()), out.insert(out.end(), R.begin(), R.end());
  }
  return out;
}
double diff(const std::vector<float>& a, const std::vector<float>& b) {
  double d = 0, e = 0;
  for (size_t i = 0; i < a.size(); ++i) d += std::pow(a[i] - b[i], 2), e += std::pow(a[i], 2);
  return e > 0 ? std::sqrt(d / e) : (d > 0 ? 1 : 0);
}
bool finite(const std::vector<float>& v) {
  for (float x : v)
    if (!std::isfinite(x)) return false;
  return true;
}
const std::vector<Ev> kOne = {{0, 60, 0.95f, true}, {60, 60, 0, false}};
void changes(const char* name, const std::function<void(PluginState&)>& base, const std::function<void(PluginState&)>& set,
             const std::vector<Ev>& evs = kOne) {
  PluginState a = defaultPluginState("gl.harmor");
  base(a);
  PluginState b = a;
  set(b);
  const auto ra = render(a, evs), rb = render(b, evs);
  const double d = diff(ra, rb);
  std::printf("%-30s relative change %.4f\n", name, d);
  expect(finite(rb) && d > 0.005, (std::string(name) + " changes the output").c_str());
}
void P(PluginState& s, int i, float v) { s.params[static_cast<size_t>(i)] = v; }
hm::Curve curve(std::vector<hm::Pt> pts, int sustain = -1) {
  hm::Curve c;
  c.pts = std::move(pts), c.sustain = sustain, c.enabled = true;
  return c;
}
// Patch data for part A: a volume envelope with a real decay (to a 0.3 sustain over 0.3 s), a volume LFO, a dark
// global EQ.
std::string fixture(bool decayEnv, bool volLfo, bool eq) {
  hm::PatchData d;
  hm::ArtData& vol = d.part[0].arts[hm::ArVol];
  if (decayEnv) vol.env = curve({{0, 0, 0, 0}, {0.01f, 1, 0, 0}, {0.3f, 0.3f, 0, 0}, {0.25f, 0, 0, 0}}, 2);
  if (volLfo) vol.lfo.enabled = true, vol.lfoSpeed = 4;
  if (eq) d.part[0].shapes[hm::ShGlobalEq] = curve({{0, 0.1f, 0, 0}, {1, 0.4f, 0, 0}});
  return hm::serializePatch(d);
}
}  // namespace

int main() {
  auto none = [](PluginState&) {};
  // envelopes and velocity: a drawn volume envelope comes with the default patch's part A
  changes("A vel > attack", none, [](PluginState& s) { P(s, hm::pf(0, hm::PfVelAttTime), 1); });
  changes("A vel > attack scale", [](PluginState& s) { s.data = fixture(true, false, false); },
          [](PluginState& s) { P(s, hm::pf(0, hm::PfVelAttLen), 1); });
  changes("A vel > release", none, [](PluginState& s) { P(s, hm::pf(0, hm::PfVelRelLen), 1); });
  auto bOn = [](PluginState& s) { P(s, hm::pf(1, hm::PfEnabled), 1); };
  changes("B vel > attack", bOn, [](PluginState& s) { P(s, hm::pf(1, hm::PfVelAttTime), 1); });
  changes("B vel > attack scale", [](PluginState& s) {
    P(s, hm::pf(1, hm::PfEnabled), 1), P(s, hm::pf(0, hm::PfEnabled), 0);
    hm::PatchData d;
    d.part[1].arts[hm::ArVol].env = curve({{0, 0, 0, 0}, {0.01f, 1, 0, 0}, {0.3f, 0.3f, 0, 0}, {0.25f, 0, 0, 0}}, 2);
    s.data = hm::serializePatch(d);
  }, [](PluginState& s) { P(s, hm::pf(1, hm::PfVelAttLen), 1); });
  changes("B vel > release", bOn, [](PluginState& s) { P(s, hm::pf(1, hm::PfVelRelLen), 1); });
  for (int p = 0; p < 2; ++p) {
    const std::string n = p == 0 ? "A " : "B ";
    auto on = [p](PluginState& s) {
      if (p == 1) P(s, hm::pf(1, hm::PfEnabled), 1), P(s, hm::pf(0, hm::PfEnabled), 0);
    };
    changes((n + "unison phase").c_str(), [&](PluginState& s) { on(s), P(s, hm::pf(p, hm::PfUniOrder), 4); },
            [p](PluginState& s) { P(s, hm::pf(p, hm::PfUniPhase), 1); });
    changes((n + "predelay").c_str(), on, [p](PluginState& s) { P(s, hm::pf(p, hm::PfPredelay), 0.2f); });
    changes((n + "blur low").c_str(), [&](PluginState& s) { on(s), P(s, hm::pf(p, hm::PfHBlur), 8); },
            [p](PluginState& s) { P(s, hm::pf(p, hm::PfHBlurLo), 0); });
    changes((n + "blur high").c_str(), [&](PluginState& s) { on(s), P(s, hm::pf(p, hm::PfHBlur), 8); },
            [p](PluginState& s) { P(s, hm::pf(p, hm::PfHBlurHi), 0); });
    changes((n + "sub mode").c_str(), [&](PluginState& s) { on(s), P(s, hm::pf(p, hm::PfSub3), 1), P(s, hm::pf(p, hm::PfSub4), 1); },
            [p](PluginState& s) { P(s, hm::pf(p, hm::PfSubMode), 1); });
  }
  // glides: two notes a fifth and then two octaves apart, glide on
  const std::vector<Ev> slide = {{0, 60, 0.9f, true}, {30, 67, 0.9f, true}, {31, 60, 0, false}, {70, 91, 0.9f, true}, {71, 67, 0, false}};
  auto glide = [](PluginState& s) { P(s, hm::GmPorta, 1), P(s, hm::GmMono, 1), P(s, hm::pf(0, hm::PfPortaTime), 0.3f); };
  changes("A glide variable", glide, [](PluginState& s) { P(s, hm::pf(0, hm::PfPortaVar), 1); }, slide);
  auto legato = [](PluginState& s) { P(s, hm::GmLegato, 1), P(s, hm::pf(0, hm::PfPortaTime), 0.3f); };
  changes("legato limit", legato, [](PluginState& s) { P(s, hm::GmLegatoLimit, 800); }, slide);
  changes("LFO amount", [](PluginState& s) { s.data = fixture(false, true, false); }, [](PluginState& s) { P(s, hm::GmLfoAmt, 0); });
  changes("EQ curve mix", [](PluginState& s) { s.data = fixture(false, false, true); }, [](PluginState& s) { P(s, hm::FxEqMix, 0); });
  return finish();
}
