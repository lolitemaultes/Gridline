// Gridline: the new Kerf editor (stage, region card, page tabs) changes the drawing only. Old
// projects load and play as before:
//  * the parameter list is the same length (SlCount) and the editor's preferred width is 820;
//  * a state saved before the later parameters (cut short at the layer B block, and at Keep pitch)
//    fills in the defaults (and Keep pitch's old default: off), and keeps every value it carried;
//  * such a short state renders sample for sample as the same state written out in full;
//  * a state with edited sound, region and envelope settings renders the same twice in a row,
//    finite and audible; every factory preset renders finite.
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>
#include "Check.h"
#include "core/PluginInfo.h"
#include "core/PluginParams.h"
#include "engine/Dsp.h"
#include "engine/Generators.h"

using namespace gl;
using namespace gl::pp;

namespace {

constexpr double kSr = 44100.0;

SamplePtr hits(size_t frames) {  // four decaying tone bursts (a beat each)
  auto s = std::make_shared<Sample>();
  s->sampleRate = kSr;
  s->left.resize(frames), s->right.resize(frames);
  const size_t beat = frames / 4;
  for (size_t i = 0; i < frames; ++i) {
    const double tb = static_cast<double>(i % beat) / kSr;
    const double hz = 220.0 * static_cast<double>(1 + i / beat);
    const float v = static_cast<float>(0.6 * std::exp(-tb * 9.0) * std::sin(2 * dsp::kPi * hz * static_cast<double>(i) / kSr));
    s->left[i] = v, s->right[i] = 0.8f * v;
  }
  return s;
}

std::vector<float> render(const PluginState& s, const ChannelAux& aux, size_t n, double pitch) {
  auto g = createGenerator(s.type);
  g->prepareHost(s, kSr);
  ProcessContext c;
  c.sampleRate = kSr;
  c.tempo = 120;
  std::vector<float> l(n, 0.f), r(n, 0.f);
  g->noteOn(1, pitch, 0.9f, 0, NoteProps{});
  bool released = false;
  for (size_t pos = 0; pos < n; pos += 128) {
    const int k = static_cast<int>(std::min<size_t>(128, n - pos));
    if (!released && pos >= n / 2) g->noteOff(1, 0), released = true;
    g->process(s, aux, c, l.data() + pos, r.data() + pos, k);
  }
  l.insert(l.end(), r.begin(), r.end());
  return l;
}

bool finite(const std::vector<float>& v) {
  for (float x : v)
    if (!std::isfinite(x)) return false;
  return true;
}

double peak(const std::vector<float>& v) {
  double p = 0;
  for (float x : v) p = std::max(p, static_cast<double>(std::fabs(x)));
  return p;
}

// A state as an older project saved it: hand-set markers and edited settings.
PluginState edited() {
  PluginState s = defaultPluginState("gl.slicer");
  auto set = [&](int p, float v) { s.params[static_cast<size_t>(p)] = v; };
  set(SlMode, static_cast<float>(SlModeManual));
  set(slMarker(0), 0.f), set(slMarker(1), 0.25f), set(slMarker(2), 0.5f), set(slMarker(3), 0.75f);
  set(SlPitch, -3.f), set(SlFilterType, 1.f), set(SlCutoff, 2500.f), set(SlReso, 0.4f), set(SlPan, -0.3f);
  set(SlAttack, 0.01f), set(SlRelease, 0.2f), set(SlFadeOut, 0.1f);
  set(slParam(1, SliceGain), 0.6f), set(slParam(1, SlicePitch), 5.f), set(slParam(2, SliceReverse), 1.f);
  return s;
}

}  // namespace

int main() {
  const PluginInfo* info = findPlugin("gl.slicer");
  expect(info != nullptr, "Kerf is registered");
  if (!info) return finish();
  expect(info->params.size() == static_cast<size_t>(SlCount), "the parameter list keeps its length");
  expect(std::fabs(info->editorWidth - 820.0f) < 0.5f, "the editor's preferred width is 820");

  ChannelAux aux;
  aux.samples = {hits(88200)};
  const size_t n = 88200;

  // Saved before the layer B parameters (and everything after them).
  for (int cut : {Slice3Base, SlFitKeepPitch}) {
    PluginState full = edited();
    PluginState old = full;
    old.params.resize(static_cast<size_t>(cut));
    normalizePluginState(old);
    expect(old.params.size() == full.params.size(), "a short state is filled to the full length");
    bool kept = true;
    for (int p = 0; p < cut; ++p) kept = kept && old.params[static_cast<size_t>(p)] == full.params[static_cast<size_t>(p)];
    expect(kept, "a short state keeps every value it carried");
    expect(old.params[static_cast<size_t>(SlFitKeepPitch)] == 0.f, "Keep pitch loads off in a state saved before it");
    PluginState written = full;  // the same values written out in full (the missing ones at their defaults)
    for (size_t p = static_cast<size_t>(cut); p < written.params.size(); ++p) written.params[p] = old.params[p];
    const std::vector<float> a = render(old, aux, n, 60), b = render(written, aux, n, 60);
    expect(a == b, "a short state plays sample for sample as the same state in full");
    expect(finite(a) && peak(a) > 1e-3, "a short state plays");
  }

  // Edited settings: the same twice, audible on the slices' keys.
  for (int key = 60; key <= 63; ++key) {
    const PluginState s = edited();
    const std::vector<float> a = render(s, aux, n, key), b = render(s, aux, n, key);
    char nm[64];
    std::snprintf(nm, sizeof nm, "region on key %d: plays, and the same twice", key);
    expect(a == b && finite(a) && peak(a) > 1e-3, nm);
  }

  // Factory presets (with the loop).
  for (const auto& pr : info->presets) {
    PluginState s = defaultPluginState("gl.slicer");
    for (auto [p, v] : pr.values) s.params[static_cast<size_t>(p)] = v;
    const std::vector<float> a = render(s, aux, n / 2, 60);
    expect(finite(a), ("preset renders finite: " + pr.name).c_str());
  }
  return finish();
}
