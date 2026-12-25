// Gridline - K-535 triage item 2 (Halftone, handoff/help/K535_ISSUES_TRIAGE.md): strum. Notes that start together
// (a chord) start one after another, spread over Strum time (0..1 = 0..0.5 s from the first note to the last).
// Strum mode orders them: Up (lowest first), Down (highest first), Alternate (up, then down for the next chord),
// Random. Strum tension bends the spacing: positive bunches the later notes up, negative the early ones. A note
// released before its turn still sounds briefly. At Strum time 0 (the default) every note starts at once, as before.
#include <cmath>
#include <cstdio>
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
constexpr int kBlock = 240;
std::vector<float> render(const PluginState& s, int chords = 1, int blocks = 200) {
  auto g = packs::createGenerator(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  std::vector<float> out, L(kBlock), R(kBlock);
  for (int b = 0; b < blocks; ++b) {
    for (int c = 0; c < chords; ++c)
      if (b == c * 100) {
        const uint32_t base = static_cast<uint32_t>(c * 10);
        g->noteOn(base + 1, 60, 0.9f, 0), g->noteOn(base + 2, 64, 0.9f, 0), g->noteOn(base + 3, 67, 0.9f, 0);
      }
    std::fill(L.begin(), L.end(), 0.f), std::fill(R.begin(), R.end(), 0.f);
    g->process(s, aux, ctx, L.data(), R.data(), kBlock);
    out.insert(out.end(), L.begin(), L.end());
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
// the first sample index where the level passes a threshold
size_t onset(const std::vector<float>& v, size_t from, float thr = 1e-3f) {
  for (size_t i = from; i < v.size(); ++i)
    if (std::fabs(v[i]) > thr) return i;
  return v.size();
}
PluginState with(float mode, float time, float tension) {
  PluginState s = defaultPluginState("gl.harmor");
  s.params[hm::GmStrumMode] = mode, s.params[hm::GmStrumTime] = time, s.params[hm::GmStrumTension] = tension;
  return s;
}
void changes(const std::string& n, const PluginState& a, const PluginState& b, int chords = 1) {
  const double d = diff(render(a, chords), render(b, chords));
  std::printf("%-34s relative change %.4f\n", n.c_str(), d);
  expect(d > 0.005, (n + " changes the output").c_str());
}
}  // namespace

int main() {
  const std::vector<float> none = render(with(0, 0, 0)), up = render(with(0, 0.5f, 0));
  expect(finite(up), "a strummed chord is finite");
  changes("Strum time", with(0, 0, 0), with(0, 0.5f, 0));
  changes("Strum mode Down (against Up)", with(0, 0.5f, 0), with(1, 0.5f, 0));
  changes("Strum mode Alternate (2 chords, against Up)", with(0, 0.5f, 0), with(2, 0.5f, 0), 2);
  changes("Strum mode Random (against Up)", with(0, 0.5f, 0), with(3, 0.5f, 0));
  changes("Strum tension", with(0, 0.5f, 0), with(0, 0.5f, 0.9f));
  // the strum spreads the start: the chord's full level arrives about 0.25 s later
  auto levelAt = [](const std::vector<float>& v, double sec) {
    const size_t a = static_cast<size_t>(sec * kSr), b = a + 960;
    double e = 0;
    for (size_t i = a; i < b && i < v.size(); ++i) e += static_cast<double>(v[i]) * v[i];
    return e;
  };
  std::printf("level at 50 ms: no strum %.4g, strum %.4g\n", levelAt(none, 0.05), levelAt(up, 0.05));
  expect(onset(up, 0) <= onset(none, 0) + 480, "the first note of a strum starts with the chord");
  expect(levelAt(up, 0.05) < 0.7 * levelAt(none, 0.05), "50 ms in, a strummed chord has not all its notes yet");
  return finish();
}
