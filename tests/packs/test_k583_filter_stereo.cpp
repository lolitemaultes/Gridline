// Gridline - K-583: Plasma's per-filter Stereo (stored 0..1 as before, shown as -100 % .. +100 %):
//   - the names: "Filter N Stereo" and "Filter N Balance"; every Plasma name is still its own;
//   - shown and typed in signed percent, and back to the same stored value (type-in box, automation, host list);
//   - the sound of a stored value: each side's cutoff sits where filterStereoSemis() (the hint's numbers) says, in
//     Leveled, in Boost and with a .vital patch's own filter;
//   - a preset, a project and a .vital import keep the stored value.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/ParamText.h"
#include "core/PluginInfo.h"
#include "core/Presets.h"
#include "core/Project.h"
#include "engine/Generators.h"
#include "../fixtures/TestSong.h"
#include "packs/Packs.h"
#include "packs/plasma/plasma.h"
#include "packs/plasma/plasma_dsp.h"
#include "packs/plasma/plasma_vital.h"

using namespace gl;
namespace pl = gl::packs::plasma;

namespace {
constexpr double kSr = 48000.0;

struct Out {
  std::vector<float> l, r;
};

Out render(const PluginState& st) {
  auto gen = packs::createGenerator(pl::kType);
  pl::setSleepAllowed(gen.get(), false);
  ChannelAux aux;
  packs::prepareAux(st, aux);
  gen->prepareHost(st, kSr);
  ProcessContext ctx;
  ctx.sampleRate = kSr, ctx.tempo = 120.0, ctx.ppq = 96.0, ctx.playing = true, ctx.offline = true;
  Out o;
  constexpr int kN = 12800;
  o.l.assign(kN, 0.f), o.r.assign(kN, 0.f);
  gen->noteOn(1u, 48.0, 0.9f, 0);
  for (int at = 0; at < kN; at += 128) {
    ctx.tick = at / kSr * 2.0 * ctx.ppq;
    gen->process(st, aux, ctx, o.l.data() + at, o.r.data() + at, 128);
  }
  return o;
}

double power(const std::vector<float>& x) {
  double e = 0;
  for (size_t i = 2400; i < x.size(); ++i) e += static_cast<double>(x[i]) * x[i];
  return e;
}
double apartDb(const std::vector<float>& a, const std::vector<float>& b) {  // the difference against the signal
  double d = 0;
  for (size_t i = 2400; i < a.size(); ++i) d += std::pow(static_cast<double>(a[i]) - b[i], 2);
  return 10.0 * std::log10((d + 1e-20) / (power(a) + 1e-20));
}

// The left and right side at `stereo` against a centred filter moved by what the hint says.
void sides(const char* what, const PluginState& base, bool boost, bool vital) {
  const auto at = [&](double freq, double stereo) {
    PluginState st = base;
    st.params[static_cast<size_t>(pl::filtP(0, pl::F_Freq))] = static_cast<float>(freq);
    st.params[static_cast<size_t>(pl::filtP(0, pl::F_Stereo))] = static_cast<float>(stereo);
    return render(st);
  };
  for (double stereo : {0.0, 0.25, 0.5, 0.75, 1.0}) {
    const double st = pl::filterStereoSemis(stereo, boost, vital);
    const Out o = at(0.5, stereo);
    const Out lower = at(0.5 - st / 136.9282, 0.5), upper = at(0.5 + st / 136.9282, 0.5);
    const double l = apartDb(o.l, lower.l), r = apartDb(o.r, upper.r);
    std::printf("%s, stored %.2f: %+.1f st a side, left %.0f dB, right %.0f dB from the moved filter\n", what, stereo, st, l, r);
    expect(power(o.l) > 1e-3 && power(o.r) > 1e-3, (std::string(what) + ": both sides sound").c_str());
    expect(l < -50.0 && r < -50.0, (std::string(what) + ": each side's cutoff is where the hint says").c_str());
  }
}

Json num(double v) { return Json::makeNumber(v); }

Json vitalPreset(double spread) {
  Json s = Json::makeObject();
  for (const auto& [k, v] : std::vector<std::pair<const char*, double>>{
           {"volume", 5473}, {"polyphony", 8}, {"osc_1_on", 0}, {"osc_2_on", 0}, {"osc_3_on", 0}, {"filter_1_on", 1}, {"filter_1_cutoff", 68},
           {"filter_1_resonance", 0.2}, {"filter_1_mix", 1}, {"filter_1_formant_spread", spread}, {"env_1_sustain", 1}, {"env_1_decay", 1}})
    s.object[k] = num(v);
  Json root = Json::makeObject();
  root.object["synth_version"] = Json::makeString("1.5.5");
  root.object["settings"] = std::move(s);
  return root;
}
}  // namespace

int main() {
  const PluginInfo* info = findPlugin(pl::kType);
  expect(info != nullptr, "Plasma is there");
  if (!info) return finish();
  // ---- names
  std::set<std::string> names;
  size_t shown = 0;
  for (const ParamDesc& d : info->params)
    if (d.name.rfind("Filter ", 0) == 0) names.insert(d.name), ++shown;
  expect(names.size() == shown, "every filter parameter has a name of its own");
  for (int f = 0; f < 2; ++f) {
    const std::string n = "Filter " + std::to_string(f + 1);
    expect(info->params[static_cast<size_t>(pl::filtP(f, pl::F_Stereo))].name == n + " Stereo", (n + " Stereo").c_str());
    expect(info->params[static_cast<size_t>(pl::routeP(pl::RtF1 + f, pl::R_Balance))].name == n + " Balance", (n + " Balance").c_str());
    // ---- shown and typed
    const ParamDesc& d = info->params[static_cast<size_t>(pl::filtP(f, pl::F_Stereo))];
    expect(d.min == 0.0 && d.max == 1.0 && d.def == 0.5, (n + ": stored 0..1, centred at 0.5").c_str());
    const std::pair<double, const char*> want[] = {{0.0, "-100%"}, {0.25, "-50%"}, {0.5, "0%"}, {0.75, "50%"}, {1.0, "100%"}};
    for (const auto& [v, text] : want) {
      expect(d.format(v) == text, (n + ": " + std::to_string(v) + " shows " + text + " (got " + d.format(v) + ")").c_str());
      double back = -9;
      expect(paramtext::parse(d, text, back) && std::fabs(back - v) < 1e-9, (n + ": \"" + text + "\" typed gives the same value").c_str());
      expect(std::fabs(d.fromNormalized(d.toNormalized(v)) - v) < 1e-9 && std::fabs(d.toNormalized(v) - v) < 1e-9, (n + ": automation's 0..1 is the stored value").c_str());
    }
    for (int i = 0; i <= 200; ++i) {  // every whole percent there is
      const double v = i / 200.0;
      double back = -9;
      if (!paramtext::parse(d, d.format(v), back) || std::fabs(back - v) > 1e-9) {
        expect(false, (n + ": round trip at " + d.format(v)).c_str());
        break;
      }
    }
    const std::pair<const char*, double> typed[] = {{"50", 0.75}, {"-50 %", 0.25}, {"0", 0.5}, {"+100 %", 1.0}, {"-100", 0.0}, {"250 %", 1.0}};
    for (const auto& [text, v] : typed) {
      double got = -9;
      expect(paramtext::parse(d, text, got) && std::fabs(got - v) < 1e-9, (n + ": typed \"" + text + "\" (got " + std::to_string(got) + ")").c_str());
    }
  }
  // ---- the hint's law at the ends
  expect(pl::filterStereoSemis(1.0, false, false) == 24.0 && pl::filterStereoSemis(0.0, false, false) == -24.0, "Leveled: 24 semitones a side");
  expect(pl::filterStereoSemis(1.0, true, false) == 32.0 && std::fabs(pl::filterStereoSemis(0.75, true, false) - 4.0) < 1e-9, "Boost: 32 at the end, 4 halfway");
  expect(pl::filterStereoSemis(1.0, true, true) == 24.0 && pl::filterStereoSemis(0.75, true, true) == 12.0, "a .vital patch's filter: straight, 24 at the end");

  // ---- the sound
  PluginState st = defaultPluginState(pl::kType);
  const auto set = [&](int k, double v) { st.params[static_cast<size_t>(k)] = static_cast<float>(v); };
  set(pl::filtP(0, pl::F_Enable), 1), set(pl::filtP(0, pl::F_Type), 1), set(pl::filtP(0, pl::F_Res), 0.2), set(pl::filtP(0, pl::F_Wet), 1);
  set(pl::routeP(pl::RtA, pl::R_Dest), pl::RouteFilter), set(pl::routeP(pl::RtA, pl::R_Balance), -1);
  set(pl::oscP(0, pl::O_RandPhase), 0);
  sides("Leveled", st, false, false);
  set(pl::tailP(pl::T_DriveMode), 1);
  sides("Boost", st, true, false);

  // ---- a .vital import: its spread is the stored value, and its own filter follows the straight law
  for (double spread : {-1.0, -0.5, 0.0, 0.5, 1.0}) {
    PluginState v = defaultPluginState(pl::kType);
    pl::ImportReport rep;
    expect(pl::vital::importVitalJson(vitalPreset(spread), "K-583", v, rep), "the .vital preset imports");
    const float got = v.params[static_cast<size_t>(pl::filtP(0, pl::F_Stereo))];
    expect(std::fabs(got - (0.5 + 0.5 * spread)) < 1e-6, "its spread becomes the stored value");
    v.params[static_cast<size_t>(pl::oscP(0, pl::O_Enable))] = 1.f, v.params[static_cast<size_t>(pl::routeP(pl::RtA, pl::R_Dest))] = 0.f;
    v.params[static_cast<size_t>(pl::routeP(pl::RtA, pl::R_Balance))] = -1.f;
    if (spread == 0.0) sides("Imported .vital", v, true, true);
  }

  // ---- files keep the stored value
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / "gridline-k583";
  std::filesystem::create_directories(dir);
  set(pl::filtP(0, pl::F_Stereo), 0.8125), set(pl::filtP(1, pl::F_Stereo), 0.1875);
  const std::string preset = (dir / "p.glpreset").string();
  PluginState back;
  expect(savePresetFile(preset, st) && loadPreset(preset, pl::kType, back) && back.params == st.params, "a preset reads back the same values");
  Song song = makeTestSong(), again;
  song.channels[0].plugin = st;
  expect(loadProjectText(projectToText(song), "", again) && again.channels[0].plugin.params == st.params, "a project reads back the same values");
  std::filesystem::remove_all(dir);
  return finish();
}
