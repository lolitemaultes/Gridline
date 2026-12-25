// Gridline - K-481: the preset check's measures (engine/PresetCheck.h) against reference signals.
//   1. Integrated loudness (ITU-R BS.1770): a 997 Hz sine at -20 dBFS peak on both channels reads -20 LUFS
//      (+/- 0.2); 10 dB quieter reads 10 LU lower; silence reads nothing (-300).
//   2. True peak: a sine at a quarter of the sample rate sampled 45 degrees off its peaks has sample peaks at
//      -3 dB but a true peak at 0 dBTP, which the check must see (+/- 0.3: the reference starts and stops on a
//      hard edge, whose real reconstruction overshoots by about 0.1 dB). Faded in and out, sines at 1/4 and 3/8
//      of the sample rate whose peaks fall on the 4x grid read 0 dBTP within +/- 0.02 dB, so a preset that truly
//      peaks just under 0 dBTP does not fail on the meter's own error (the first 16-tap Hann read +0.014 and
//      +0.055 dB).
//   3. A plugin's presets come back one result each with its name, and a preset of a plugin that needs content
//      the check cannot give is reported as skipped, not failed.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/PresetCheck.h"

using namespace gl;

int main() {
  const double fs = 48000, pi = 3.141592653589793;
  {
    std::vector<float> l(static_cast<size_t>(fs * 3)), r;
    for (size_t i = 0; i < l.size(); ++i) l[i] = static_cast<float>(0.1 * std::sin(2 * pi * 997 * static_cast<double>(i) / fs));
    r = l;
    const double lu = presetcheck::integratedLufs(l, r, fs);
    std::printf("997 Hz at -20 dBFS: %.2f LUFS\n", lu);
    expect(std::fabs(lu + 20.0) < 0.2, "loudness: a 997 Hz sine at -20 dBFS on both channels reads -20 LUFS");
    for (float& x : l) x *= static_cast<float>(std::pow(10.0, -0.5));
    for (float& x : r) x *= static_cast<float>(std::pow(10.0, -0.5));
    const double lu2 = presetcheck::integratedLufs(l, r, fs);
    expect(std::fabs((lu - lu2) - 10.0) < 0.05, "loudness: 10 dB quieter reads 10 LU lower");
    std::vector<float> z(static_cast<size_t>(fs), 0.f);
    expect(presetcheck::integratedLufs(z, z, fs) < -299, "loudness: silence reads nothing");
  }
  {
    std::vector<float> x(4800);
    for (size_t i = 0; i < x.size(); ++i) x[i] = static_cast<float>(std::sin(2 * pi * 0.25 * static_cast<double>(i) + pi / 4));
    double sp = 0;
    for (float v : x) sp = std::max(sp, static_cast<double>(std::fabs(v)));
    const double tp = presetcheck::truePeakDb(x);
    std::printf("quarter-rate sine: sample peak %.2f dB, true peak %.2f dBTP\n", 20 * std::log10(sp), tp);
    expect(20 * std::log10(sp) < -2.9 && std::fabs(tp) < 0.3, "true peak: the peaks between samples are seen (0 dBTP, samples at -3 dB)");
  }
  for (double f : {0.25, 0.375}) {  // faded references whose true peaks land on the 4x grid
    const int n = 4800;
    std::vector<float> x(static_cast<size_t>(n));
    const double ph = f == 0.25 ? pi / 4 : pi / 2 - 2 * pi * f * 0.25;
    for (int i = 0; i < n; ++i) {
      const double e = std::min(1.0, std::min(i, n - 1 - i) / 480.0);
      x[static_cast<size_t>(i)] = static_cast<float>(std::sin(2 * pi * f * i + ph) * (0.5 - 0.5 * std::cos(pi * e)));
    }
    const double tp = presetcheck::truePeakDb(x);
    std::printf("faded sine at %.3f fs: true peak %+.4f dBTP\n", f, tp);
    expect(std::fabs(tp) <= 0.02, ("true peak: a faded sine at " + std::to_string(f) + " fs reads 0 dBTP within +/- 0.02 dB").c_str());
  }
  {
    const PluginInfo* mute = findPlugin("gl.mute");
    expect(mute && !mute->presets.empty(), "Mute has factory presets");
    if (mute) {
      const auto rs = presetcheck::checkPlugin(*mute);
      bool names = rs.size() == mute->presets.size();
      for (size_t i = 0; names && i < rs.size(); ++i) names = rs[i].preset == mute->presets[i].name;
      expect(names, "one result per preset, in order, with its name");
      bool mutedOk = false;
      for (const auto& r : rs)
        if (r.preset == "Muted") mutedOk = r.fails.empty();
      expect(mutedOk, "Mute's 'Muted' preset is silent on purpose: it passes");
    }
    const PluginInfo* pp = findPlugin("gl.patchplayer");
    if (pp) {
      const auto rs = presetcheck::checkPlugin(*pp);
      bool skipped = !rs.empty();
      for (const auto& r : rs) skipped = skipped && !r.skipped.empty() && r.fails.empty();
      expect(skipped, "Patch Player's presets (no SoundFont here) are reported as skipped, not failed");
    }
  }
  {  // K-481: Init presets get the level rule like every other category (no exemption)
    const PluginInfo* syn = findPlugin("gl.synth");
    expect(syn && !syn->presets.empty(), "Tercet has factory presets");
    if (syn) {
      PluginInfo quiet = *syn;
      quiet.presets.resize(1);
      quiet.presets[0].category = "Init";
      int vol = -1;
      for (size_t k = 0; k < quiet.params.size(); ++k)
        if (quiet.params[k].name.find("Volume") != std::string::npos) vol = static_cast<int>(k);
      expect(vol >= 0, "Tercet has a volume parameter");
      if (vol >= 0) {
        const ParamDesc& d = quiet.params[static_cast<size_t>(vol)];
        quiet.presets[0].values.push_back({vol, static_cast<float>(d.min + 0.05 * (d.max - d.min))});  // ~26 dB down, not silent
        const auto rs = presetcheck::checkPlugin(quiet);
        bool levelFail = false;
        for (const auto& r : rs)
          for (const auto& f : r.fails) levelFail = levelFail || f.rfind("level", 0) == 0;
        expect(levelFail, "an Init preset 26 dB down fails the level rule");
      }
    }
  }
  {  // K-481 drums (user rule (a), 2026-12-12): peak-levelled on a two-bar eighth-note pattern, loudness not ruled
    const PluginInfo* kick = findPlugin("gl.kick");
    expect(kick && !kick->presets.empty(), "Kick has factory presets");
    if (kick) {
      PluginInfo soft = *kick;
      soft.presets.resize(1);
      int vol = -1;
      for (size_t k = 0; k < soft.params.size(); ++k)
        if (soft.params[k].name.find("Volume") != std::string::npos || soft.params[k].name.find("Level") != std::string::npos) vol = static_cast<int>(k);
      expect(vol >= 0, "Kick has a level parameter");
      if (vol >= 0) {
        const ParamDesc& d = soft.params[static_cast<size_t>(vol)];
        soft.presets[0].values.push_back({vol, static_cast<float>(d.min + 0.1 * (d.max - d.min))});
        size_t len = 0;
        const auto rs = presetcheck::checkPlugin(soft, [&](const presetcheck::Result&, const std::vector<float>& L, const std::vector<float>&) { len = L.size(); });
        bool drumFail = false;
        for (const auto& r : rs)
          for (const auto& f : r.fails) drumFail = drumFail || f.find("(drums: -3..-0.5)") != std::string::npos;
        expect(drumFail, "a drum preset peaking under -3 dBTP fails the drum peak rule");
        expect(len == static_cast<size_t>(5 * 48000), "a drum preset is rendered for the 4 s pattern and a 1 s tail");
      }
    }
    // Every drum instrument's presets pass on the pattern, and at least one quiet-sounding one (a hat or a shaker,
    // under -16 LUFS) passes too: the drums' loudness is reported, not ruled.
    int drums = 0, passed = 0, quietPassed = 0;
    for (const PluginInfo& info : pluginCatalog()) {
      if (info.kind != PluginKind::Generator || info.category != "Drums") continue;
      for (const auto& r : presetcheck::checkPlugin(info)) {
        ++drums;
        if (r.fails.empty()) ++passed, quietPassed += r.lufs < -16.0 ? 1 : 0;
        else std::printf("# %s / %s: %s\n", r.plugin.c_str(), r.preset.c_str(), r.fails[0].c_str());
      }
    }
    std::printf("# drums: %d presets, %d pass, %d of them under -16 LUFS\n", drums, passed, quietPassed);
    expect(drums >= 40 && passed == drums, "every drum instrument's preset passes the drum rule");
    expect(quietPassed > 0, "a drum preset under -16 LUFS passes: loudness is not ruled for drums");
  }
  {  // K-481 sample-shaping presets (coordinator/user, 2026-12-12): gain against the reference sample, not a level window
    const PluginInfo* smp = findPlugin("gl.sampler");
    expect(smp && !smp->presets.empty(), "Sampler has factory presets");
    if (smp) {
      PluginInfo one = *smp;
      one.presets.resize(1);
      one.presets[0].values.clear();
      one.presets[0].category = "Keys";
      int vol = -1;
      for (size_t k = 0; k < one.params.size(); ++k)
        if (one.params[k].name == "Volume") vol = static_cast<int>(k);
      expect(vol >= 0, "Sampler has a volume parameter");
      auto has = [](const presetcheck::Result& r, const char* what) {
        for (const auto& f : r.fails)
          if (f.find(what) != std::string::npos) return true;
        return false;
      };
      const auto unity = presetcheck::checkPlugin(one);
      expect(unity.size() == 1 && unity[0].inLufs > -60 && unity[0].inLufs < -5,
             "a sample-shaping preset is measured against the reference sample's own loudness");
      if (unity.size() == 1) {
        const auto& r = unity[0];
        std::printf("# Sampler defaults: %.2f LUFS, the sample %.2f LUFS, gain %+.2f dB\n", r.lufs, r.inLufs, r.deltaLu);
        expect(std::fabs(r.deltaLu - (r.lufs - r.inLufs)) < 1e-9 && r.deltaLu > -6 && r.deltaLu < 3,
               "Sampler at its defaults plays the sample within -6..+3 dB of its own level");
        expect(!has(r, "(-16..-10)") && r.fails.empty(), "a sample-shaping preset is not held to the instrument level window");
      }
      if (vol >= 0) {
        one.presets[0].values.push_back({vol, 0.05f});
        const auto quiet = presetcheck::checkPlugin(one);
        expect(quiet.size() == 1 && has(quiet[0], "vs the sample (-6..+3)"), "a sample-shaping preset 24 dB down fails the gain rule");
      }
    }
  }
  {  // K-481 batch 4 (coordinator, 2026-12-12): the rule extends to the other instruments that shape the user's own audio
    for (const char* type : {"gl.scratch", "gl.slicer", "gl.turntable", "gl.grainscan", "gl.granular", "gl.scribe", "gl.splinescratch"}) {
      const PluginInfo* info = findPlugin(type);
      expect(info && !info->presets.empty(), (std::string(type) + ": registered with factory presets").c_str());
      if (!info || info->presets.empty()) continue;
      PluginInfo one = *info;
      one.presets.resize(1);
      one.presets[0].category = "Init";
      const auto r = presetcheck::checkPlugin(one);
      expect(r.size() == 1 && r[0].inLufs > -60 && r[0].inLufs < -5,
             (std::string(type) + ": a categorised preset is measured against the reference sample").c_str());
      if (r.size() == 1)
        for (const auto& f : r[0].fails)
          expect(f.find("(-16..-10)") == std::string::npos, (std::string(type) + ": not held to the instrument level window").c_str());
    }
  }
  {  // K-481 Bus & Master (user decision, 2026-12-13): up to +4 LU over the input, like Creative; other categories +2
    const PluginInfo* trim = findPlugin("gl.minitrim");
    expect(trim && !trim->presets.empty(), "Mini Trim has factory presets");
    if (trim) {
      auto levelFail = [&](const char* category, float gainDb) {
        PluginInfo t = *trim;
        t.presets.resize(1);
        t.presets[0].name = "probe";
        t.presets[0].category = category;
        t.presets[0].values = {{0, gainDb}};  // Gain (dB)
        const auto rs = presetcheck::checkPlugin(t);
        bool fail = rs.size() != 1;
        for (const auto& r : rs)
          for (const auto& f : r.fails) fail = fail || f.rfind("level", 0) == 0;
        return fail;
      };
      expect(!levelFail("Bus & Master", 2.8f), "a Bus & Master preset 2.8 LU over the input passes the level rule");
      expect(levelFail("Subtle", 2.8f), "a Subtle preset 2.8 LU over the input fails the level rule");
      expect(levelFail("Bus & Master", 5.f), "a Bus & Master preset 5 LU over the input fails the level rule");
      expect(levelFail("Bus & Master", -3.f), "a Bus & Master preset 3 LU under the input fails the level rule");
    }
  }
  return finish();
}
