// Gridline - "tracker" pack (K-76): catalogue entry of the Tracker Sampler.
#include "../Packs.h"
#include "tracker.h"

namespace gl::packs::trackerpack {

namespace {

ParamDesc lin(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc tog(const std::string& n, double d) { return ParamDesc{n, "", 0, 1, d, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc ch(const std::string& n, std::vector<std::string> c, double d) {
  const double mx = static_cast<double>(c.size() - 1);
  return ParamDesc{n, "", 0, mx, d, ParamKind::Choice, ParamScale::Linear, std::move(c)};
}

}  // namespace

void appendInfos(std::vector<PluginInfo>& v) {
  PluginInfo p{trk::kInstrumentType, "Tracker Sampler", "Sampler", PluginKind::Generator, {}, true, {}};
  p.params.resize(trk::PCount);
  p.params[trk::PInterp] = ch("Interpolation", {"None", "Linear", "Cubic", "Sinc"}, trk::InterpSinc);
  p.params[trk::PAmiga] = ch("Pitch table", {"Linear", "Periods"}, 0);
  p.params[trk::PRowsPerBeat] = ch("Rows per beat", {"1", "2", "4", "8", "16"}, 2);
  p.params[trk::PTicks] = lin("Ticks per row", "", 1, 31, 6);
  p.params[trk::PLevel] = lin("Level", "%", 0, 2, 1);  // K-538: unit (was empty; the editor reads it in %)
  p.params[trk::PRamp] = tog("Click removal", 1);
  std::vector<std::string> sounds;
  for (int k = 0; k <= kSoundCount; ++k) sounds.push_back(soundName(k));
  // K-129: a new instance is silent until it gets a sample, a built-in sound or a preset. States
  // saved with a sound store it, so they keep it; states saved before the sounds have none.
  p.params[trk::PSound] = ch("Built-in sound", sounds, 0);
  p.legacyDefaults.push_back({trk::PSound, 0.0f});
  auto snd = [](int k) { return std::pair<int, float>{trk::PSound, static_cast<float>(k)}; };
  p.presets = {
      {"Glass Pulse", {snd(1)}},
      {"Velvet Saw", {snd(2)}},
      {"Tine Bell", {snd(3)}},
      {"Rubber Bass", {snd(4), {trk::PLevel, 2.0f}, {trk::PInterp, static_cast<float>(trk::InterpNone)}, {trk::PTicks, 2.0f}}},  // K-481 batch 3: stepped playback (added harmonics), a slower envelope, level 2
      {"Square Pad", {snd(5), {trk::PTicks, 8.0f}}},
      {"Crunchy Pulse", {snd(1), {trk::PInterp, static_cast<float>(trk::InterpNone)}, {trk::PAmiga, 1.0f}}},
      // K-481 batch 10 (2026-12-15).
      {"Stepped Bell", {snd(3), {trk::PInterp, static_cast<float>(trk::InterpNone)}, {trk::PLevel, 1.9f}}},
      {"Slow Velvet", {snd(2), {trk::PTicks, 14.0f}, {trk::PInterp, static_cast<float>(trk::InterpCubic)}, {trk::PLevel, 1.8f}}},
      {"Period Saw", {snd(2), {trk::PAmiga, 1.0f}, {trk::PInterp, static_cast<float>(trk::InterpNone)}, {trk::PLevel, 2.0f}}},
      {"Round Rubber", {snd(4), {trk::PInterp, static_cast<float>(trk::InterpCubic)}, {trk::PTicks, 2.0f}, {trk::PLevel, 2.0f}}},
      // K-481 (2026-12-16): six more (target 16).
      {"Linear Bell", {snd(3), {trk::PInterp, static_cast<float>(trk::InterpLinear)}, {trk::PLevel, 1.9f}}},
      {"Period Bell", {snd(3), {trk::PAmiga, 1.0f}, {trk::PInterp, static_cast<float>(trk::InterpNone)}, {trk::PLevel, 1.9f}}},
      {"Short Pulse", {snd(1), {trk::PTicks, 2.0f}, {trk::PLevel, 1.8f}}},
      {"Slow Square", {snd(5), {trk::PTicks, 16.0f}, {trk::PLevel, 2.0f}}},
      {"Cubic Glass", {snd(1), {trk::PInterp, static_cast<float>(trk::InterpCubic)}, {trk::PLevel, 1.8f}}},
      {"Linear Saw", {snd(2), {trk::PInterp, static_cast<float>(trk::InterpLinear)}, {trk::PLevel, 2.0f}}},
  };
  p.editorWidth = 1220;  // K-467: the entry rail and two pages (the Tracker layout keeps 860)
  p.editorMinWidth = 900;
  // K-481 batch 3 (2026-12-12): each failing preset's level, fitted to -13 LUFS on its category phrase (true
  // peak at most -0.5 dBTP): replaces the preset's own value, or adds one.
  for (const auto& [name, level] : std::initializer_list<std::pair<const char*, float>>{
      {"Glass Pulse", 1.8072f},
    {"Velvet Saw", 1.9651f},
      {"Tine Bell", 1.8545f},
      {"Square Pad", 2.0000f},
      {"Crunchy Pulse", 2.0000f}})
    for (auto& pr : p.presets)
      if (pr.name == name) {
        bool set = false;
        for (auto& kv : pr.values)
          if (kv.first == trk::PLevel) kv.second = level, set = true;
        if (!set) pr.values.push_back({trk::PLevel, level});
      }
  v.push_back(p);
}

}  // namespace gl::packs::trackerpack
