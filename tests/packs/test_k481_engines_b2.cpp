// Gridline - K-481 engine items (2026-12-12, waiting on the user's answer; fail-first until then).
//   1. A "Level" parameter, last, default 100 %, for Sweep Kick and Pocket Synth (neither has an output level):
//      at 50 % the output is exactly half (-6.02 dB) of the output at 100 %.
//   2. Kick Sculptor and Sweep Kick: no DC on the drum pattern (each hit's start phase left 0.5-0.9 % DC).
//   3. Twin String (waveguide engine): its pluck presets keep under 10 % of their energy below 30 Hz. The string
//      loop's damping low pass passes 0 Hz at the loop gain set for the note, so the exciter's sub-audio noise
//      (its low cut goes down to f0 / 64) rang on as a thump: 75-88 % of the energy at 10-30 Hz.
//   4. Snare: Body harmonics above 0 add no DC (the rectified body was compensated by 0.6 x its envelope; a
//      rectified sine averages 1.27 x).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "core/flp/FlpEncode.h"
#include "engine/PresetCheck.h"

using namespace gl;

namespace {

int paramIndex(const PluginInfo& info, const std::string& name) {
  for (size_t k = 0; k < info.params.size(); ++k)
    if (info.params[k].name == name) return static_cast<int>(k);
  return -1;
}

// The preset (by name) rendered by preset-check with extra values on top; its result and left channel.
presetcheck::Result renderWith(const PluginInfo& base, const std::string& preset, const std::vector<std::pair<int, float>>& extra,
                               std::vector<float>* left = nullptr) {
  PluginInfo info = base;
  for (const auto& pr : base.presets)
    if (pr.name == preset) {
      info.presets = {pr};
      for (const auto& kv : extra) info.presets[0].values.push_back(kv);
    }
  if (info.presets.size() != 1) return {};
  const auto rs = presetcheck::checkPlugin(info, [&](const presetcheck::Result&, const std::vector<float>& L, const std::vector<float>&) {
    if (left) *left = L;
  });
  return rs.empty() ? presetcheck::Result{} : rs[0];
}

// Share of the energy below `hz` (a plain DFT over a decimated copy: the band of interest is far below 1 kHz).
double lowShare(const std::vector<float>& x, double hz) {
  const int dec = 24, n = static_cast<int>(x.size()) / dec;  // 2 kHz
  std::vector<double> y(static_cast<size_t>(n), 0.0);
  for (int i = 0; i < n; ++i) {
    double s = 0;
    for (int k = 0; k < dec; ++k) s += x[static_cast<size_t>(i * dec + k)];
    y[static_cast<size_t>(i)] = s / dec * (0.5 - 0.5 * std::cos(6.283185307179586 * (i + 0.5) / n));
  }
  double low = 0, all = 0;
  const double sr = 48000.0 / dec;
  for (int b = 1; b < n / 2; ++b) {
    double re = 0, im = 0;
    const double w = 6.283185307179586 * b / n;
    for (int i = 0; i < n; ++i) re += y[static_cast<size_t>(i)] * std::cos(w * i), im -= y[static_cast<size_t>(i)] * std::sin(w * i);
    const double p = re * re + im * im, f = b * sr / n;
    all += p;
    if (f < hz) low += p;
  }
  return all > 0 ? low / all : 0.0;
}

}  // namespace

int main() {
  // 1. Level parameters.
  // K-481 batch 3 adds FM Duo and Pluck Model.
  for (const char* type : {"gl.sweepkick", "gl.pocketsynth", "gl.fmduo", "gl.plucker"}) {
    const PluginInfo* info = findPlugin(type);
    expect(info != nullptr, (std::string(type) + ": registered").c_str());
    if (!info) continue;
    const int lv = paramIndex(*info, "Level");
    expect(lv == static_cast<int>(info->params.size()) - 1 && lv >= 0 && info->params[static_cast<size_t>(lv)].def == 1.0,
           (std::string(type) + ": a Level parameter, last, default 100 %").c_str());
    if (lv < 0 || info->presets.empty()) continue;
    std::vector<float> full, half;
    renderWith(*info, info->presets[0].name, {{lv, 1.f}}, &full);
    renderWith(*info, info->presets[0].name, {{lv, 0.5f}}, &half);
    double worst = full.empty() ? 1.0 : 0.0, peak = 0;
    for (size_t i = 0; i < full.size() && i < half.size(); ++i)
      worst = std::max(worst, std::fabs(half[i] - 0.5 * full[i])), peak = std::max(peak, std::fabs(static_cast<double>(full[i])));
    expect(peak > 1e-3 && worst < 1e-5 * peak, (std::string(type) + ": Level 50 % is exactly half the output").c_str());
  }
  // 2. Kick Sculptor / Sweep Kick: no DC on the drum pattern.
  for (const char* type : {"gl.kicksculpt", "gl.sweepkick"}) {
    const PluginInfo* info = findPlugin(type);
    if (!info) continue;
    for (const auto& r : presetcheck::checkPlugin(*info)) {
      char what[160];
      std::snprintf(what, sizeof what, "%s / %s: DC %.2f %% on the drum pattern is under 0.5 %%", type, r.preset.c_str(), r.dcPct);
      expect(r.dcPct < 0.5, what);
    }
  }
  // 3. Twin String: no infrasonic thump.
  if (const PluginInfo* ts = findPlugin("gl.twinstring")) {
    for (const char* preset : {"Init", "Nylon pluck", "Hammered steel", "Muted bass"}) {
      std::vector<float> L;
      renderWith(*ts, preset, {}, &L);
      const double share = L.empty() ? 1.0 : lowShare(L, 30.0);
      char what[160];
      std::snprintf(what, sizeof what, "Twin String / %s: %.0f %% of its energy below 30 Hz (under 10 %%)", preset, 100.0 * share);
      std::printf("%s\n", what);
      expect(share < 0.10, what);
    }
  }
  // 4. Snare: positive body harmonics add no DC.
  if (const PluginInfo* sn = findPlugin("gl.snare")) {
    const int harm = paramIndex(*sn, "Body harmonics"), body = paramIndex(*sn, "Body decay");
    for (float h : {0.4f, 1.0f}) {
      const auto r = renderWith(*sn, "Default", {{harm, h}, {body, 0.25f}});
      char what[160];
      std::snprintf(what, sizeof what, "Snare: Body harmonics %.1f leaves DC %.2f %% (under 0.5 %%)", h, r.dcPct);
      expect(harm >= 0 && r.dcPct < 0.5, what);
    }
  }
  // 5. Pocket Synth FL export: FL's MiniSynth state is 43 values with no output level, so Level can't be
  //    carried. At 100 % the export is exact; at any other value it is reported as not carried (the
  //    export notes list it) instead of being dropped silently.
  if (const PluginInfo* pk = findPlugin("gl.pocketsynth")) {
    const int lv = paramIndex(*pk, "Level");
    flp::enc::EncodeContext ec;
    PluginState s = defaultPluginState("gl.pocketsynth");
    const flp::enc::Result at100 = flp::enc::encode(s, "", nullptr, ec);
    expect(at100.flName == "MiniSynth" && at100.hasState && at100.quality == flp::enc::Result::Exact && at100.mismatched.empty(),
           "Pocket Synth export: Level 100 % writes MiniSynth exactly");
    if (lv >= 0) s.params[static_cast<size_t>(lv)] = 0.5f;
    const flp::enc::Result at50 = flp::enc::encode(s, "", nullptr, ec);
    const bool listed = std::find(at50.mismatched.begin(), at50.mismatched.end(), lv) != at50.mismatched.end();
    expect(lv >= 0 && at50.flName == "MiniSynth" && at50.quality == flp::enc::Result::Approx && listed && at50.mismatched.size() == 1,
           "Pocket Synth export: Level 50 % is reported as the one setting not carried");
    std::printf("Pocket export at Level 50 %%: %s, %zu mismatched, note '%s'\n", flp::enc::qualityName(at50.quality), at50.mismatched.size(), at50.note.c_str());
  }
  // 6. FM Duo / Pluck Model FL export (K-481 batch 3): their FL states have no output level either.
  for (const auto& [type, fl] : {std::pair<const char*, const char*>{"gl.fmduo", "Fruity DX10"}, {"gl.plucker", "Plucked!"}}) {
    const PluginInfo* info = findPlugin(type);
    if (!info) continue;
    const int lv = paramIndex(*info, "Level");
    flp::enc::EncodeContext ec;
    PluginState s = defaultPluginState(type);
    const flp::enc::Result at100 = flp::enc::encode(s, "", nullptr, ec);
    expect(at100.flName == fl && at100.hasState && at100.quality == flp::enc::Result::Exact && at100.mismatched.empty(),
           (std::string(type) + " export: Level 100 % writes " + fl + " exactly").c_str());
    if (lv >= 0) s.params[static_cast<size_t>(lv)] = 0.5f;
    const flp::enc::Result at50 = flp::enc::encode(s, "", nullptr, ec);
    const bool listed = std::find(at50.mismatched.begin(), at50.mismatched.end(), lv) != at50.mismatched.end();
    expect(lv >= 0 && at50.quality == flp::enc::Result::Approx && listed && at50.mismatched.size() == 1,
           (std::string(type) + " export: Level 50 % is reported as the one setting not carried").c_str());
  }
  // 7. A state saved before Level (one parameter short) loads at Level 100 % (normalizePluginState).
  for (const char* type : {"gl.sweepkick", "gl.pocketsynth", "gl.fmduo", "gl.plucker"}) {
    const PluginInfo* info = findPlugin(type);
    if (!info) continue;
    PluginState old = defaultPluginState(type);
    old.params.pop_back();
    normalizePluginState(old);
    expect(old.params.size() == info->params.size() && old.params.back() == 1.0f,
           (std::string(type) + ": a state saved before Level loads at Level 100 %").c_str());
  }
  return finish();
}
