// Gridline - 0.8.0: a song made in 0.7.9 keeps the sound of plugins whose sound 0.8.0 set anew (user rule: an old song
//   is never changed without asking). Each has one last, hidden parameter: off is today's sound; a state saved
//   before it existed gets it on (PluginInfo::legacyDefaults).
//   - Twin String: the waveguide engine's low cut stops at half the note (K-481). It took a rumble out of plucks that
//     had also pressed their audible part down, so they came out up to 9 dB louder in the middle.
//   - Preset Stand-in: the delay's Mod and Tone and the reverb's Mod and Rate play (K-535); 0.7.9 stored them unused.
//   kOld079: the measures (c080_old_sound.h) of the same states rendered by the real 0.7.9 (8e5db92b8).
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <string>
#include <vector>
#include "../Check.h"
#include "../../src/core/Document.h"
#include "../../src/core/LayerRack.h"
#include "../../src/core/Params.h"
#include "../../src/core/Presets.h"
#include "../../src/core/Project.h"
#include "../../src/packs/modulation/junction.h"
#include "c080_old_sound.h"

using namespace gl;
namespace md = gl::packs::modulation;
namespace os = oldsound;

namespace {

const std::vector<std::vector<double>> kOld079 = {
    // Twin String, waveguide, defaults
    {-35.410, -57.825, -35.729, -58.179, -40.624, -62.793, -29.759, -51.302, -32.568, -51.272,
     -35.082, -53.629, -27.304, -53.389, -32.629, -58.986, -46.745, -73.414, -80.696, -103.608},
    // Twin String, waveguide, a pluck
    {-36.153, -59.971, -41.330, -64.998, -48.454, -72.786, -26.677, -50.377, -32.208, -55.704,
     -39.600, -62.222, -22.200, -51.790, -28.784, -54.210, -43.545, -68.858, -76.818, -96.599},
    // Twin String, reference engine
    {-16.986, -40.301, -16.977, -40.250, -21.385, -44.458, -18.763, -39.996, -16.946, -38.094,
     -18.543, -39.752, -22.173, -43.837, -17.386, -38.764, -17.376, -38.843, -32.007, -53.427},
    // Preset Stand-in, keys
    {-17.127, -39.255, -17.958, -40.377, -20.623, -43.494, -18.675, -37.440, -17.695, -36.748,
     -20.874, -38.928, -19.530, -36.385, -15.698, -33.020, -17.946, -35.384, -24.247, -41.463},
    // Preset Stand-in, an electric piano
    {-16.778, -41.892, -16.410, -41.513, -19.388, -42.809, -19.272, -39.971, -19.995, -41.938,
     -20.642, -43.679, -19.270, -39.397, -14.813, -34.963, -15.198, -36.768, -18.328, -38.748},
    // Preset Stand-in, keys without effects
    {-18.407, -40.913, -19.967, -42.060, -22.923, -45.846, -20.107, -38.718, -20.254, -38.979,
     -22.388, -41.419, -22.402, -38.323, -19.938, -35.814, -22.105, -38.865, -27.963, -45.615},
};

constexpr double kSame = 0.02;     // dB: the same sound (another compiler's rounding)
constexpr double kDifferent = 1.0;  // dB: a sound set anew

int hiddenLast(const PluginInfo& p) { return p.params.back().hidden ? static_cast<int>(p.params.size()) - 1 : -1; }

Song songWith(const PluginState& st) {
  Song s = makeEmptySong();
  Channel c;
  c.id = s.allocateId(), c.name = "Old", c.plugin = st, c.mixerTrack = s.masterId();
  s.channels.push_back(c);
  return s;
}

void checkCase(const os::Case& c, const std::vector<double>& want) {
  const std::string n = std::string(c.name) + ": ";
  const PluginInfo* info = findPlugin(c.type);
  if (!info) return expect(false, (n + "exists").c_str());
  const int k = hiddenLast(*info);
  expect(k == static_cast<int>(c.params079), (n + "one hidden parameter after the ones 0.7.9 saved").c_str());
  const PluginState raw = os::saved079(c);
  const PluginState fresh = os::fresh(c);
  const std::vector<double> now = os::print(fresh);
  std::printf("# %s: today's sound is up to %.2f dB from 0.7.9's\n", c.name, os::apart(now, want));

  // A 0.7.9 state, as each way in reads it.
  PluginState old = raw;
  normalizePluginState(old);
  const double d = os::apart(os::print(old), want);
  std::printf("#   a 0.7.9 state: %.3f dB from 0.7.9\n", d);
  expect(d < kSame, (n + "a state saved by 0.7.9 sounds as in 0.7.9").c_str());
  expect(old.params.size() == info->params.size() && old.params.back() == 1.f && fresh.params.back() == 0.f, (n + "old states have the parameter on, new ones off").c_str());

  // Through a song: loaded, edited, undone, saved, loaded again, the channel cloned.
  Song s;
  expect(songFromJson(songToJson(songWith(raw)), s) && s.channels[0].plugin.params == old.params, (n + "a 0.7.9 song loads with its old sound").c_str());
  Document doc;
  doc.replaceSong(s);
  const ObjectId id = doc.song().channels[0].id;
  doc.editChannel(id, "level", [](Channel& ch) { ch.plugin.params[0] = 0.25f; });
  expect(doc.song().channel(id)->plugin.params.back() == 1.f, (n + "an edit keeps the old sound").c_str());
  doc.undo();
  Song again;
  expect(songFromJson(songToJson(doc.song()), again) && again.channels[0].plugin.params == old.params, (n + "undone, saved and loaded again it is the same").c_str());
  Song newer;
  expect(songFromJson(songToJson(songWith(fresh)), newer) && newer.channels[0].plugin.params == fresh.params, (n + "a new song stays on today's sound").c_str());

  // As the user's own preset: made by 0.7.9, and saved from an old song by 0.8.0.
  const std::string dir = (std::filesystem::temp_directory_path() / "gl_c080_old_sound").string();
  std::filesystem::create_directories(dir);
  for (const PluginState& st : {raw, old}) {
    const std::string f = dir + "/p.glpreset";
    PluginState back;
    expect(savePresetFile(f, st) && loadPreset(f, c.type, back) && back.params == old.params, (n + (st.params.size() == raw.params.size() ? "a preset saved by 0.7.9" : "a preset saved from an old song") + " keeps the old sound").c_str());
  }
  std::filesystem::remove_all(dir);

  // As an instrument inside Junction.
  auto junction = [&](const PluginState& inner) {
    md::JGraph g;
    const uint32_t a = md::jAddNode(g, inner, 10, 20);
    md::JLink in, out;
    in.kind = md::JKind::Notes, in.src = md::kJInputs, in.dst = a;
    out.kind = md::JKind::Audio, out.src = a, out.dst = md::kJOutputs;
    md::jConnect(g, in, false), md::jConnect(g, out, false);
    PluginState host = defaultPluginState("gl.patcher");
    host.data = md::serializeJunction(g);
    return os::print(host);
  };
  const double j = os::apart(junction(raw), want), jn = os::apart(junction(fresh), now);
  std::printf("#   inside Junction: old %.3f dB from 0.7.9, new %.3f dB from today's\n", j, jn);
  expect(j < kSame, (n + "inside a 0.7.9 Junction it sounds as in 0.7.9").c_str());
  expect(jn < kSame, (n + "inside a new Junction it has today's sound").c_str());

  // Factory presets are today's.
  bool today = true;
  for (size_t i = 0; i < info->presets.size(); ++i) today = today && presetState(*info, i).params.back() == 0.f;
  expect(today, (n + "every factory preset has today's sound").c_str());

  // No list shows it.
  Song shown = songWith(old);
  const ObjectId ch = shown.channels[0].id;
  Channel top;
  top.id = shown.allocateId(), top.name = "Layer", top.plugin = defaultPluginState("gl.synth"), top.layer = {ch};
  shown.channels.push_back(top);
  const ParamId pid = channelPluginParam(ch, k);
  auto has = [](const std::vector<ParamId>& v, ParamId p) { return std::find(v.begin(), v.end(), p) != v.end(); };
  expect(has(listParams(shown), channelPluginParam(ch, 0)) && !has(listParams(shown), pid), (n + "the automation and link targets leave it out").c_str());
  expect(has(gl::layer::macroTargets(shown, top.id), channelPluginParam(ch, 0)) && !has(gl::layer::macroTargets(shown, top.id), pid), (n + "a layer's macro targets leave it out").c_str());
  expect(hostedParamCount(*info) == c.params079, (n + "as a plugin of its own it shows a host 0.7.9's parameters").c_str());
}

}  // namespace

int main() {
  const auto cs = os::cases();
  expect(cs.size() == kOld079.size(), "a measure for every case");
  int anew = 0;
  for (size_t i = 0; i < cs.size() && i < kOld079.size(); ++i) {
    checkCase(cs[i], kOld079[i]);
    anew += os::apart(os::print(os::fresh(cs[i])), kOld079[i]) > kDifferent;
  }
  expect(anew == 4, "the cases whose sound was set anew really differ today");
  {  // The Preset Stand-in's other ways in: a new import, and a project from before it was a plugin of its own.
    float controls[flex::kControls];
    std::fill(std::begin(controls), std::end(controls), 0.5f);
    expect(flex::makeState("Pack", "Preset", controls).params[flex::PPlainFx] == 0.f, "a new import has today's effects");
    PluginState before = defaultPluginState("gl.analog");
    before.data = "flex 1\npack\npreset\nv 0.5 0.5";
    normalizePluginState(before);
    expect(before.type == flex::kType && before.params[flex::PPlainFx] == 1.f, "a project from before the stand-in was a plugin keeps the old effects");
  }
  {  // When the parameter changes the stand-in's sound (ProjectNeeds asks): every mix of the settings that decide it.
    int wrong = 0, heard = 0, all = 0;
    for (int m = 0; m < 128; ++m) {
      PluginState st = defaultPluginState(flex::kType);
      st.data = flex::makeData("Test pack", "Test preset");
      auto on = [&](int bit, float yes, float no) { return (m >> bit) & 1 ? yes : no; };
      st.params[flex::PTemplate] = static_cast<float>(flex::Keys);
      st.params[flex::DlyOn] = on(0, 1.f, 0.f), st.params[flex::DlyMix] = on(1, 0.8f, 0.f);
      st.params[flex::DlyMod] = on(2, 0.8f, 0.f), st.params[flex::DlyColor] = on(3, 0.2f, 0.5f);
      st.params[flex::RevOn] = on(4, 1.f, 0.f), st.params[flex::RevMix] = 0.8f;
      st.params[flex::RevMod] = on(5, 0.8f, 0.f), st.params[flex::Macro8] = on(6, 0.8f, 0.f);
      PluginState plain = st;
      plain.params[flex::PPlainFx] = 1.f;
      const bool differs = os::render(st) != os::render(plain);
      ++all, heard += differs, wrong += differs != flex::plainFxMatters(st) || differs != flex::plainFxMatters(plain);
    }
    std::printf("# Preset Stand-in: the parameter is heard in %d of %d settings, %d told wrongly\n", heard, all, wrong);
    expect(wrong == 0 && heard > 0 && heard < all, "plainFxMatters tells exactly when the old effects sound different");
  }
  return finish();
}
