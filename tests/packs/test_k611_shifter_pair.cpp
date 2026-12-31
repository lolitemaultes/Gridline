// Gridline - K-611: Slide's two filter pairs. A new Slide shifts cleanly; every state saved before keeps its sound to
// the bit (its data has no mark), whichever way it travels.
#include "../../src/core/Document.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/PluginStandIn.h"
#include "../../src/core/Presets.h"
#include "../../src/core/Project.h"
#include "../../src/engine/Effects.h"
#include "../../src/packs/mini/mini.h"
#include "../Check.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <filesystem>
#include <vector>

using namespace gl;
namespace sl = gl::packs::mini::slide;

namespace {
const std::string kType = "gl.minislide";
constexpr double kPi = 3.14159265358979323846;

// What every version up to b17 plays for a Slide: written out here once more, so that a change of the plugin shows.
struct Before {
  double xa[4][2] = {}, ya[4][2] = {}, xb[4][2] = {}, yb[4][2] = {}, late = 0, phase = 0;
  static double pass(double a, double x, double (&xs)[2], double (&ys)[2]) {
    const double y = a * a * (x + ys[1]) - xs[1];
    xs[1] = xs[0], xs[0] = x, ys[1] = ys[0], ys[0] = y;
    return y;
  }
  float run(float in, double f, double sr) {
    static const double kA[4] = {0.6923878, 0.9360654322959, 0.9882295226860, 0.9987488452737};
    static const double kB[4] = {0.4021921162426, 0.8561710882420, 0.9722909545651, 0.9952884791278};
    double a = in, b = in;
    for (int k = 0; k < 4; ++k) a = pass(kA[k], a, xa[k], ya[k]), b = pass(kB[k], b, xb[k], yb[k]);
    const double im = late;
    late = b;
    const double y = a * std::cos(2 * kPi * phase) + im * std::sin(2 * kPi * phase);
    phase += f / sr;
    phase -= std::floor(phase);
    return static_cast<float>(y);
  }
};

std::vector<float> play(const PluginState& st, const std::vector<float>& in, double sr) {
  std::vector<float> l = in, r = in;
  auto fx = createEffect(st.type);
  ProcessContext c;
  c.sampleRate = sr;
  ChannelAux aux;
  for (size_t i = 0; i < l.size(); i += 256) fx->processAux(st, aux, c, &l[i], &r[i], static_cast<int>(std::min<size_t>(256, l.size() - i)));
  return l;
}
std::vector<float> tone(double f, double sr) {
  std::vector<float> x;
  for (int i = 0; i < static_cast<int>(sr); ++i) x.push_back(static_cast<float>(0.25 * std::sin(2 * kPi * f * i / sr)));
  return x;
}
double level(const std::vector<float>& x, double f, double sr) {  // dB of 0.25, second half
  std::complex<double> z(0, 0);
  const int n = static_cast<int>(x.size() / 2);
  for (int i = 0; i < n; ++i) z += static_cast<double>(x[static_cast<size_t>(n + i)]) * std::polar(1.0, -2 * kPi * f * i / sr) * (1 - std::cos(2 * kPi * i / n));
  return 20 * std::log10(std::abs(z) / n / 0.125 + 1e-9);
}
PluginState shifted(PluginState st, float hz = 20) {
  st.params[sl::Shift] = hz, st.params[sl::Stereo] = 0, st.params[sl::Feedback] = 0, st.params[sl::Mix] = 1;
  return st;
}
PluginState saved(const char* text) {  // as a project file or a clipboard holds it
  Json j;
  jsonParse(text, j);
  return pluginStateFromJson(j);
}
bool old(const PluginState& st) {  // it plays as before
  const std::vector<float> in = tone(3000, 48000), out = play(shifted(st), in, 48000);
  Before b;
  bool same = true;
  for (size_t i = 0; i < in.size(); ++i) same = same && out[i] == b.run(in[i], 20, 48000);
  return same;
}
bool clean(const PluginState& st) {
  const std::vector<float> out = play(shifted(st), tone(3000, 48000), 48000);
  return level(out, 3020, 48000) > -0.5 && level(out, 2980, 48000) < -40;
}
}  // namespace

int main() {
  const char* kSaved = R"({"type":"gl.minislide","params":[20,0,0,1]})";
  expect(old(saved(kSaved)), "a Slide saved before plays as before, to the bit");
  expect(clean(defaultPluginState(kType)), "a new Slide shifts a 3 kHz tone cleanly");
  for (double sr : {44100.0, 48000.0, 96000.0})
    for (double f : {100.0, 1000.0, 3000.0, 6000.0, 10000.0}) {
      const std::vector<float> out = play(shifted(defaultPluginState(kType)), tone(f, sr), sr);
      expect(level(out, f + 20, sr) > -0.5 && level(out, f - 20, sr) < -40, "clean at every frequency and rate");
    }
  {
    const std::vector<float> out = play(shifted(defaultPluginState(kType), -20), tone(3000, 48000), 48000);
    expect(level(out, 2980, 48000) > -0.5 && level(out, 3020, 48000) < -40, "a new Slide shifts down for a negative shift");
  }
  // K-693: with much feedback neither kind grows without end, and at ordinary levels the guard changes nothing
  // (twice the input is exactly twice the output).
  {
    auto fed = [](PluginState st, float hz, float stereo, float fb, double gain, int seconds) {
      st.params[sl::Shift] = hz, st.params[sl::Stereo] = stereo, st.params[sl::Feedback] = fb, st.params[sl::Mix] = 1;
      std::vector<float> in;
      unsigned z = 1;
      for (int i = 0; i < seconds * 48000; ++i) z = z * 1664525u + 1013904223u, in.push_back(static_cast<float>(gain * (static_cast<double>(z >> 8) / 8388608.0 - 1)));
      return play(st, in, 48000);
    };
    double worst = 0;
    for (const PluginState& st : {defaultPluginState(kType), saved(kSaved)})
      for (float hz : {0.0f, 20.0f, 300.0f, -300.0f, 2000.0f})
        for (float stereo : {0.0f, 100.0f})
          for (float fb : {0.7f, 0.86f, 0.9f})
            for (float x : fed(st, hz, stereo, fb, 1, 8)) worst = std::isfinite(x) ? std::max(worst, std::fabs(static_cast<double>(x))) : 1e99;
    std::printf("Slide, loudest of 60 settings with much feedback: %.3g\n", worst);
    expect(worst < 32, "much feedback stays below +30 dB");
    for (const PluginState& st : {defaultPluginState(kType), saved(kSaved)}) {
      const std::vector<float> one = fed(st, 40, 0, 0.6f, 0.125, 2), two = fed(st, 40, 0, 0.6f, 0.25, 2);
      bool same = true;
      for (size_t i = 0; i < one.size(); ++i) same = same && two[i] == 2 * one[i];
      expect(same, "ordinary feedback passes the guard untouched");
    }
  }
  // A song, saved and opened: both kinds stay what they are, and an old song saves as it did.
  Document d(makeEmptySong());
  const ObjectId mix = d.song().mixer.front().id;
  auto put = [&](int k, const PluginState& st) { d.editMixerTrack(mix, "paste", [&](MixerTrack& t) { t.slots[static_cast<size_t>(k)].plugin = st; }); };
  auto slot = [&](int k) -> const PluginState& { return d.song().mixerTrack(mix)->slots[static_cast<size_t>(k)].plugin; };
  d.setSlotPlugin(mix, 0, kType);
  put(1, saved(kSaved));
  expect(clean(slot(0)) && old(slot(1)), "an effect added to a song is new, one pasted from an old song is old");
  {
    const std::string text = projectToText(d.song());
    Song again;
    std::string err;
    expect(loadProjectText(text, "song.gridline.json", again, &err), "the song opens again");
    const auto& s = again.mixer.front().slots;
    expect(clean(s[0].plugin) && old(s[1].plugin), "saved and opened again: the new one new, the old one old");
    expect(jsonStringify(pluginStateToJson(s[1].plugin), 0) == jsonStringify(pluginStateToJson(saved(kSaved)), 0) && projectToText(again) == text,
           "an old Slide is saved as before, without a mark");
  }
  // Undo and redo
  put(0, saved(kSaved));
  expect(old(slot(0)), "an old state loaded over a new Slide plays as before");
  d.undo();
  expect(clean(slot(0)), "undo: the new one again");
  d.redo();
  expect(old(slot(0)), "redo: the old one");
  // Presets
  const PluginInfo& info = *findPlugin(kType);
  for (size_t i = 0; i < info.presets.size(); ++i) {
    expect(clean(presetState(info, i)), "a factory preset plays the clean pair");
    expect(clean(presetStateKeepingData(info, i, "")), "also loaded into a Slide from before");
    // The same preset in a song saved before the change: its settings, no mark. The song does not look the preset up.
    PluginState st = presetState(info, i);
    st.data.clear();
    Document song(makeEmptySong());
    const ObjectId t = song.song().mixer.front().id;
    song.editMixerTrack(t, "x", [&](MixerTrack& m) { m.slots[0].plugin = st; });
    Song back;
    std::string err;
    const std::vector<float> in = tone(3000, 48000);
    expect(loadProjectText(projectToText(song.song()), "s.gridline.json", back, &err) && old(back.mixer.front().slots[0].plugin) &&
               play(back.mixer.front().slots[0].plugin, in, 48000) == play(st, in, 48000),
           "in a song saved before it keeps its sound");
  }
  {
    const std::string dir = (std::filesystem::temp_directory_path() / "gridline_test_k611").string();
    std::filesystem::create_directories(dir);
    PluginState back;
    expect(savePresetFile(dir + "/new.glpreset", defaultPluginState(kType)) && loadPreset(dir + "/new.glpreset", kType, back) && clean(back), "a preset file of a new Slide: new");
    expect(savePresetFile(dir + "/old.glpreset", saved(kSaved)) && loadPreset(dir + "/old.glpreset", kType, back) && old(back), "a preset file from before: old");
    back.data = loadedPresetData(info, back.data, defaultPluginState(kType).data);
    expect(old(back), "a preset file from before loaded into a new Slide: old");
  }
  {  // The stand-in for a missing plugin: made now it is a new Slide; one a song already holds stays as it is
    PluginState orig, st;
    orig.type = "vst3:09244B3800AB483100F0E31600C1CE74";
    orig.params = {0.55f, 1.f};
    expect(standin::makeStandIn(orig, "kHs Frequency Shifter", "Kilohearts", st) && st.type == kType && clean(st), "a stand-in made now is a new Slide");
    PluginState held = saved(kSaved);
    held.original = st.original;
    Json j = pluginStateToJson(held);
    expect(old(pluginStateFromJson(j)), "a stand-in a song already holds keeps its sound");
  }
  return finish();
}
