// Gridline - K-611: Plasma's frequency shifter. One added to an effect slot now shifts cleanly (the slot's saved mark);
// every slot saved before has no mark and keeps its sound to the bit, as does a whole song saved before the change.
#include "../../src/core/Document.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Project.h"
#include "../../src/core/Song.h"
#include "../../src/engine/Render.h"
#include "../../src/packs/mini/mini.h"
#include "../../src/packs/plasma/plasma.h"
#include "../../src/packs/plasma/plasma_dsp.h"
#include "../Check.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <string>
#include <vector>

using namespace gl;
using namespace gl::packs::plasma;

namespace {
constexpr double kPi = 3.14159265358979323846;

// The pair every version up to b17 plays, written out once more so that a change of the plugin shows.
struct Before {
  float a[4][4] = {}, b[4][4] = {}, late = 0;
  static float pass(float c, float x, float (&s)[4]) {
    const float y = c * (x + s[3]) - s[1];
    s[1] = s[0], s[0] = x, s[3] = s[2], s[2] = y;
    return y;
  }
  void run(float x, float& i, float& q) {
    static const float ca[4] = {0.6923878f, 0.9360654f, 0.9882295f, 0.9987488f}, cb[4] = {0.4021921f, 0.8561711f, 0.9722910f, 0.9952885f};
    float u = x, v = x;
    for (int k = 0; k < 4; ++k) u = pass(ca[k] * ca[k], u, a[k]), v = pass(cb[k] * cb[k], v, b[k]);
    i = u, q = late, late = v;
  }
};

PluginState patch(int mark, double hz) {
  PluginState st = defaultPluginState("gl.plasma");
  auto set = [&](int p, double v) { st.params[static_cast<size_t>(fxP(0, p))] = static_cast<float>(v); };
  set(X_Type, FxBode), set(X_On, 1);
  const auto& defs = fxParams(FxBode);
  for (size_t i = 0; i < defs.size(); ++i) set(X_P0 + static_cast<int>(i), fxDefaultNorm(FxBode, static_cast<int>(i)));
  auto plain = [&](const char* key, double v) { const int i = fxParamIndex(FxBode, key); set(X_P0 + i, fxNorm(FxBode, i, v)); };
  plain("kParamWet", 100), plain("kParamShift", hz), plain("kParamRange", 100);
  Model m = defaultModel();
  m.fxExtra[0].v = mark;
  st.data = modelToData(m);
  return st;
}
int markOf(const PluginState& st) {
  Model m = defaultModel();
  modelFromData(st.data, m);
  return m.fxExtra[0].v;
}
std::vector<float> tone(double f, double sr) {
  std::vector<float> x;
  for (int i = 0; i < static_cast<int>(sr); ++i) x.push_back(static_cast<float>(0.25 * std::sin(2 * kPi * f * i / sr)));
  return x;
}
std::vector<float> play(const PluginState& st, std::vector<float> l, double sr) {
  Aux aux;
  aux.model = defaultModel();
  modelFromData(st.data, aux.model);
  auto bank = makeFxBank(st, &aux, sr);
  std::vector<float> r = l;
  FxContext c;
  c.sr = sr;
  for (size_t i = 0; i + 32 <= l.size(); i += 32) fxProcess(*bank->unit[0], FxBode, &st.params[static_cast<size_t>(fxP(0, X_P0))], &l[i], &r[i], 32, c, &aux, 0);
  return l;
}
double level(const std::vector<float>& x, double f, double sr) {  // dB of 0.25, second half
  std::complex<double> z(0, 0);
  const int n = static_cast<int>(x.size() / 2);
  for (int i = 0; i < n; ++i) z += static_cast<double>(x[static_cast<size_t>(n + i)]) * std::polar(1.0, -2 * kPi * f * i / sr) * (1 - std::cos(2 * kPi * i / n));
  return 20 * std::log10(std::abs(z) / n / 0.125 + 1e-9);
}
std::vector<float> render(const Song& s) {
  RenderOptions o;
  o.patternMode = true, o.pattern = s.patterns.back().id;
  return renderSong(s, o).data;
}
}  // namespace

int main(int argc, char** argv) {
  const double sr = 48000;
  {
    const std::vector<float> in = tone(3000, sr), out = play(patch(0, 20), in, sr);
    Before b;
    double ph = 0, worst = 0;
    const double inc = fxPlain(FxBode, fxParamIndex(FxBode, "kParamShift"), patch(0, 20).params[static_cast<size_t>(fxP(0, X_P0 + fxParamIndex(FxBode, "kParamShift")))]) / 100.0 *
                       fxPlain(FxBode, fxParamIndex(FxBode, "kParamRange"), patch(0, 20).params[static_cast<size_t>(fxP(0, X_P0 + fxParamIndex(FxBode, "kParamRange")))]) / sr;
    for (size_t i = 0; i < in.size(); ++i) {
      ph += inc, ph -= std::floor(ph);
      float x, q;
      b.run(in[i], x, q);
      worst = std::max(worst, static_cast<double>(std::fabs(out[i] - (x * static_cast<float>(std::cos(2 * kPi * ph)) + q * static_cast<float>(std::sin(2 * kPi * ph))))));
    }
    std::printf("# a slot without the mark: %.1e from the pair of before\n", worst);
    expect(worst < 1e-6, "a shifter saved before plays the pair of before");
  }
  for (double rate : {44100.0, 48000.0, 96000.0})
    for (double f : {100.0, 1000.0, 3000.0, 6000.0, 10000.0}) {
      const std::vector<float> out = play(patch(2, 20), tone(f, rate), rate);
      expect(level(out, f + 20, rate) > -0.5 && level(out, f - 20, rate) < -40, "a new shifter is clean at every frequency and rate");
    }
  {
    const std::string none = patch(0, 20).data, plain = modelToData(defaultModel());
    expect(none == plain, "a slot without the mark is saved as before");
    expect(markOf(patch(2, 20)) == 2 && markOf(patch(0, 20)) == 0, "the mark is saved and read");
    Json j = pluginStateToJson(patch(2, 20));
    expect(markOf(pluginStateFromJson(j)) == 2, "and goes with the plugin in a project, a preset file, a copy");
    const PluginInfo& in = *findPlugin("gl.plasma");
    for (size_t i = 0; i < in.presets.size(); ++i)
      if (in.presets[i].name == "Frequency Shift FX") expect(markOf(presetState(in, i)) == 2, "the factory preset plays the clean pair");
  }
  {  // copies of a channel and undo carry what each one is
    Document d(makeEmptySong());
    const ObjectId a = d.addChannel("New", "gl.plasma"), b = d.addChannel("Old", "gl.plasma");
    d.editChannel(a, "x", [](Channel& c) { c.plugin = patch(2, 20); });
    d.editChannel(b, "x", [](Channel& c) { c.plugin = patch(0, 20); });
    const ObjectId a2 = d.cloneChannel(a), b2 = d.cloneChannel(b);
    expect(markOf(d.song().channel(a2)->plugin) == 2 && markOf(d.song().channel(b2)->plugin) == 0, "a duplicated channel keeps its kind of shifter");
    d.editChannel(a, "x", [](Channel& c) { c.plugin = patch(0, 20); });
    d.undo();
    const bool undone = markOf(d.song().channel(a)->plugin) == 2;
    d.redo();
    expect(undone && markOf(d.song().channel(a)->plugin) == 0, "undo and redo bring the right one back");
    // A preset without data of its own keeps the tables it finds, but not the marks: it was made with the pair of before.
    const PluginInfo& in = *findPlugin("gl.plasma");
    Model m = defaultModel();
    m.fxExtra[0].v = 2, m.osc[0].table = "own.wav";
    const std::string now = modelToData(m);
    auto kept = [&](const std::string& data, int mark) {
      Model k = defaultModel();
      return modelFromData(data, k) && k.osc[0].table == "own.wav" && k.fxExtra[0].v == mark;
    };
    size_t factory = 0;
    while (in.presets[factory].name != "Frequency Shift FX") ++factory;
    expect(kept(loadedPresetData(in, "", now), 0), "a preset file from before loaded over a new shifter plays as before and keeps the tables");
    size_t plain = 0;
    while (!in.presets[plain].data.empty()) ++plain;
    expect(kept(presetStateKeepingData(in, plain, now).data, 0), "another factory preset leaves no mark behind");
    m.fxExtra[0].v = 0;
    const std::string old = modelToData(m);
    expect(kept(presetStateKeepingData(in, factory, old).data, 2), "the factory preset loaded over a sound from before is clean and keeps the tables");
    expect(markOf(presetStateKeepingData(in, factory, "")) == 2, "and in an untouched Plasma");
    expect(loadedPresetData(in, "", old) == old && loadedPresetData(in, "", "").empty(), "without a mark nothing is touched");
    m.osc[0].table = "other.wav";
    expect(loadedPresetData(in, modelToData(m), old) == modelToData(m), "a preset with tables of its own brings them");
  }
  const char* before = argc > 1 ? argv[1] : "tests/fixtures/k611_b16_song.gridline.json";
  {  // a song saved with 0.8.0 b16: Plasma's factory preset with a shifter, through a Slide
    Song s, again;
    std::string err;
    expect(loadProject(before, s, &err), "the song saved with b16 opens");
    const std::vector<float> first = render(s);
    float peak = 0;
    for (float x : first) peak = std::max(peak, std::fabs(x));
    expect(peak > 0.1f, "and sounds");
    expect(loadProjectText(projectToText(s), before, again, &err) && render(again) == first, "opened, saved and opened again: the same to the bit");
    PluginState* slide = nullptr;
    for (auto& t : again.mixer)
      for (auto& sl : t.slots)
        if (sl.plugin.type == "gl.minislide") slide = &sl.plugin;
    PluginState& plasma = again.channels.front().plugin;
    expect(slide && slide->data.empty() && markOf(plasma) == 0, "neither gets a mark on the way, though the factory preset of that name is clean now");
    if (slide) {  // (the comparison above would notice: each one marked sounds different)
      slide->data = packs::mini::slide::kNew;
      expect(render(again) != first, "with a new Slide in it the song sounds different");
      slide->data.clear();
      Model m = defaultModel();
      modelFromData(plasma.data, m);
      m.fxExtra[0].v = 2;
      plasma.data = modelToData(m);
      expect(render(again) != first, "and with a new shifter in Plasma too");
    }
  }
  return finish();
}
