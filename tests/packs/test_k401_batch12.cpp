// Gridline - the redrawn space and spectral effect editors (Convolver gl.convolver, Cloister gl.hall,
// Cipher gl.vocoder, Plumb gl.pitcher): the editors change the drawing only. This checks that the
// plugins keep every parameter (count, ids, names, ranges, defaults), that the editors take the plugin
// header's title band (the window header leaves the name out), and that the default state and every
// factory preset turn silence into silence and a test signal into finite, audible, block-size
// independent audio.
//
// Dev modes (not run by ctest), used to prove that the sound did not change:
//   gridline_test_k401_batch12 --hashes          prints one line per type and preset: a hash of the
//                                                rendered samples (run with the build before and after
//                                                the editor change and compare the two outputs)
//   gridline_test_k401_batch12 --states <file>   writes one fixture line per type (a state with every
//                                                parameter away from its default, and the parameter
//                                                table) in the format of tests/fixtures/k401_main_states.json
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include "../../src/core/Json.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Project.h"
#include "../../src/engine/Effects.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/spacefx/spacefx.h"
#include "../../src/packs/spectral/spectral.h"
#include "../Check.h"

using namespace gl;

namespace {

const char* const kTypes[4] = {"gl.convolver", "gl.hall", "gl.vocoder", "gl.pitcher"};
const size_t kCounts[4] = {27, 63, 70, 61};
constexpr double kSr = 48000.0;
constexpr double kPi = 3.14159265358979323846;

struct Out {
  std::vector<float> L, R;
  bool finite = true;
  float peak = 0;
};

// The test signal: a sung-like tone (220 Hz with harmonics, gated in quarter-second bursts) on the left,
// the same tone plus a little noise on the right (the vocoder's input pair).
void signal(std::vector<float>& L, std::vector<float>& R) {
  uint32_t seed = 12345u;
  for (size_t i = 0; i < L.size(); ++i) {
    const double t = static_cast<double>(i) / kSr;
    const bool on = (i / static_cast<size_t>(kSr / 4)) % 2 == 0;
    const double v = 0.3 * std::sin(2 * kPi * 220.0 * t) + 0.12 * std::sin(2 * kPi * 440.0 * t) + 0.06 * std::sin(2 * kPi * 660.0 * t);
    seed = seed * 1664525u + 1013904223u;
    const double nz = (static_cast<double>(seed >> 8) / 16777216.0 - 0.5) * 0.1;
    L[i] = on ? static_cast<float>(v) : 0.f;
    R[i] = on ? static_cast<float>(v + nz) : 0.f;
  }
}

// The effect over `total` frames of the test signal (or silence), in blocks of `block` frames at 48 kHz, 120 BPM.
Out render(const PluginState& st, int total, int block, bool silent = false) {
  Out o;
  o.L.assign(static_cast<size_t>(total), 0.f);
  o.R.assign(static_cast<size_t>(total), 0.f);
  if (!silent) signal(o.L, o.R);
  auto fx = packs::createEffect(st.type);
  if (!fx) {
    o.finite = false;
    return o;
  }
  ChannelAux aux;
  packs::prepareAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120.0;
  for (int pos = 0; pos < total; pos += block) {
    const int n = std::min(block, total - pos);
    fx->processAux(st, aux, ctx, o.L.data() + pos, o.R.data() + pos, n);
  }
  for (size_t i = 0; i < o.L.size(); ++i) {
    if (!std::isfinite(o.L[i]) || !std::isfinite(o.R[i])) o.finite = false;
    o.peak = std::max({o.peak, std::fabs(o.L[i]), std::fabs(o.R[i])});
  }
  return o;
}

uint64_t hashOf(const Out& o) {
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < o.L.size(); ++i)
    for (float v : {o.L[i], o.R[i]}) {
      uint32_t b;
      std::memcpy(&b, &v, 4);
      h = (h ^ b) * 1099511628211ull;
    }
  return h;
}

// A value of parameter d away from its default (deterministic): the next choice, the other toggle state,
// or a point of the range picked by `salt`.
float awayFrom(const ParamDesc& d, uint32_t salt) {
  if (d.kind == ParamKind::Choice) {
    const int n = static_cast<int>(d.choices.size());
    return n > 1 ? static_cast<float>((static_cast<int>(std::lround(d.def)) + 1 + static_cast<int>(salt % static_cast<uint32_t>(n - 1))) % n)
                 : static_cast<float>(d.def);
  }
  if (d.kind == ParamKind::Toggle) return d.def >= 0.5 ? 0.0f : 1.0f;
  const double f = 0.05 + 0.9 * static_cast<double>((salt * 2654435761u) >> 8 & 0xFFFF) / 65535.0;
  double v = d.min + (d.max - d.min) * f;
  if (std::fabs(v - d.def) < (d.max - d.min) * 0.02) v = d.min + (d.max - d.min) * (f < 0.5 ? f + 0.3 : f - 0.3);
  v = std::round(v * 1000.0) / 1000.0;
  return static_cast<float>(d.clamp(v));
}

Json tableOf(const PluginInfo& info) {
  Json t = Json::makeArray();
  for (const ParamDesc& d : info.params) {
    Json row = Json::makeArray();
    row.array.push_back(Json::makeString(d.name));
    row.array.push_back(Json::makeNumber(d.min));
    row.array.push_back(Json::makeNumber(d.max));
    row.array.push_back(Json::makeNumber(d.def));
    row.array.push_back(Json::makeNumber(static_cast<double>(static_cast<int>(d.kind))));
    row.array.push_back(Json::makeNumber(static_cast<double>(static_cast<int>(d.scale))));
    row.array.push_back(Json::makeNumber(static_cast<double>(d.choices.size())));
    t.array.push_back(row);
  }
  return t;
}

// The state of a factory preset or the default, also in the other engine model (the editors draw both).
std::vector<std::pair<std::string, PluginState>> statesOf(const PluginInfo& info) {
  std::vector<std::pair<std::string, PluginState>> v;
  for (size_t pi = 0; pi <= info.presets.size(); ++pi)
    v.emplace_back(pi == 0 ? "(default)" : info.presets[pi - 1].name, pi == 0 ? defaultPluginState(info.type) : presetState(info, pi - 1));
  if (info.legacyModelParam >= 0) {
    PluginState st = defaultPluginState(info.type);
    const size_t k = static_cast<size_t>(info.legacyModelParam);
    st.params[k] = st.params[k] >= 0.5f ? 0.0f : 1.0f;
    v.emplace_back("(default, other model)", st);
  }
  return v;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 1 && std::strcmp(argv[1], "--hashes") == 0) {
    for (const char* type : kTypes) {
      const PluginInfo* info = findPlugin(type);
      if (!info) continue;
      for (const auto& [name, st] : statesOf(*info)) {
        const Out o = render(st, 48000, 256);
        std::printf("%s | %s | %016llx | peak %.6f\n", type, name.c_str(), static_cast<unsigned long long>(hashOf(o)), static_cast<double>(o.peak));
      }
    }
    return 0;
  }
  if (argc > 2 && std::strcmp(argv[1], "--states") == 0) {
    std::ofstream out(argv[2]);
    for (const char* type : kTypes) {
      const PluginInfo* info = findPlugin(type);
      if (!info) continue;
      // A state that carries drawn data where the plugin has any (the last factory preset's), then every
      // parameter moved away from its default.
      PluginState st = info->presets.empty() ? defaultPluginState(type) : presetState(*info, info->presets.size() - 1);
      for (size_t k = 0; k < info->params.size(); ++k) st.params[k] = awayFrom(info->params[k], static_cast<uint32_t>(k * 7919u + 13u));
      Json e = Json::makeObject();
      e.object["state"] = pluginStateToJson(st);
      e.object["table"] = tableOf(*info);
      out << jsonCompact(e) << ",\n";
    }
    return 0;
  }

  // tests/k401_batch12_app.cmake drives these parameters by number (a switch and a knob per editor).
  {
    namespace sx = packs::spacefx;
    namespace sp = packs::spectral;
    expect(sx::CvNormalize == 16 && sx::CvWet == 21, "app test: Convolver normalize / wet are 16 / 21");
    expect(sx::HvLimiter == 38 && sx::HvDecay == 8, "app test: Cloister limiter / decay are 38 / 8");
    expect(sp::VxDenoise == 56 && sp::VcFormant == 4, "app test: Cipher denoise / formant are 56 / 4");
    expect(sp::PcPreserve == 7 && sp::PcFormant == 6, "app test: Plumb keep formants / gender are 7 / 6");
  }
  for (int i = 0; i < 4; ++i) {
    const std::string type = kTypes[i];
    const PluginInfo* info = findPlugin(type);
    expect(info != nullptr, (type + ": registered").c_str());
    if (!info) continue;
    expect(info->params.size() == kCounts[i], (type + ": keeps all " + std::to_string(kCounts[i]) + " parameters").c_str());
    expect(info->kind == PluginKind::Effect, (type + ": an effect").c_str());
    expect(info->ownTitleBand, (type + ": the editor draws the title band, so the window header leaves out the name").c_str());
    expect(info->editorWidth >= 880 && info->editorWidth <= 1000, (type + ": editor width fits a 1280 px screen").c_str());
    expect(info->presets.size() >= 2, (type + ": factory presets").c_str());
    bool rangesOk = true;
    for (const ParamDesc& d : info->params)
      if (d.name.empty() || d.clamp(d.def) != d.def) rangesOk = false;
    expect(rangesOk, (type + ": every parameter named, every default inside its range").c_str());

    // Old and short states normalise to the full table.
    PluginState shortSt;
    shortSt.type = type;
    shortSt.params = {0.5f, 0.25f};
    normalizePluginState(shortSt);
    expect(shortSt.params.size() == info->params.size(), (type + ": a short state normalises to the full table").c_str());

    for (const auto& [name, st] : statesOf(*info)) {
      const Out quiet = render(st, 24000, 256, true);
      expect(quiet.finite && quiet.peak < 1e-5f, (type + " " + name + ": silence in, silence out").c_str());
      const Out o = render(st, 48000, 256);
      expect(o.finite && o.peak > 1e-3f && o.peak < 8.0f, (type + " " + name + ": renders finite, audible audio").c_str());
    }
    {
      const PluginState st = defaultPluginState(type);
      const Out a = render(st, 24000, 64), b = render(st, 24000, 997);
      float diff = 0;
      for (size_t k = 0; k < a.L.size(); ++k) diff = std::max({diff, std::fabs(a.L[k] - b.L[k]), std::fabs(a.R[k] - b.R[k])});
      expect(a.finite && b.finite && diff < 1e-4f, (type + ": the same sound in blocks of 64 and 997 frames").c_str());
    }
  }
  return finish();
}
