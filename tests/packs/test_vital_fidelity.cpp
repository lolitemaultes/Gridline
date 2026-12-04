// Vital -> Plasma mapping laws (c080 Vital fidelity): each stored Vital value lands on the Plasma
// setting that sounds the same. Values follow Vital's documented parameter scales (behaviour only).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include "../Check.h"
#include "../../src/core/Json.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/plasma/plasma.h"
#include "../../src/packs/plasma/plasma_dsp.h"
#include "../../src/packs/plasma/plasma_vital.h"

namespace pl = gl::packs::plasma;
namespace fs = std::filesystem;

namespace {

gl::Json base() {
  gl::Json root = gl::Json::makeObject();
  root.object["preset_name"] = gl::Json::makeString("Map test");
  root.object["synth_version"] = gl::Json::makeString("1.6.4");
  gl::Json s = gl::Json::makeObject();
  s.object["osc_1_on"] = gl::Json::makeNumber(1.0);
  root.object["settings"] = std::move(s);
  return root;
}

void set(gl::Json& j, const std::string& k, double v) { j.object["settings"].object[k] = gl::Json::makeNumber(v); }

bool imp(const gl::Json& j, gl::PluginState& st, pl::Model* m = nullptr) {
  pl::ImportReport rep;
  if (!pl::vital::importVitalJson(j, "t", st, rep)) return false;
  if (m) {
    *m = pl::defaultModel();
    return pl::modelFromData(st.data, *m);
  }
  return true;
}

float P(const gl::PluginState& st, int k) { return st.params[static_cast<size_t>(k)]; }
bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

void addMod(gl::Json& j, const std::string& src, const std::string& dst) {
  auto& o = j.object["settings"].object;  // Vital keeps the connection list in the settings
  if (!o.count("modulations")) o["modulations"] = gl::Json::makeArray();
  gl::Json md = gl::Json::makeObject();
  md.object["source"] = gl::Json::makeString(src);
  md.object["destination"] = gl::Json::makeString(dst);
  o["modulations"].array.push_back(std::move(md));
}

// renders one held note (48 kHz) and returns the RMS of both channels after the attack, or -1 if
// the output is not finite
double renderRms(const gl::Json& j, int key = 60, int frames = 24000) {
  gl::PluginState st;
  if (!imp(j, st)) return -1;
  auto gen = gl::packs::createGenerator(pl::kType);
  if (!gen) return -1;
  pl::setSleepAllowed(gen.get(), false);
  gl::ChannelAux caux;
  gl::packs::prepareAux(st, caux);
  gen->prepareHost(st, 48000.0);
  gl::ProcessContext ctx;
  ctx.sampleRate = 48000.0;
  ctx.tempo = 120.0;
  ctx.ppq = 96.0;
  ctx.playing = true;
  ctx.offline = true;
  std::vector<float> L(static_cast<size_t>(frames)), R(static_cast<size_t>(frames));
  gen->noteOn(1u, static_cast<double>(key), 1.f, 0);
  for (int pos = 0; pos < frames; pos += 128) {
    const int n = std::min(128, frames - pos);
    gen->process(st, caux, ctx, L.data() + pos, R.data() + pos, n);
  }
  double e = 0;
  for (int i = frames / 2; i < frames; ++i) {
    if (!std::isfinite(L[static_cast<size_t>(i)]) || !std::isfinite(R[static_cast<size_t>(i)])) return -1;
    e += 0.5 * (L[static_cast<size_t>(i)] * L[static_cast<size_t>(i)] + R[static_cast<size_t>(i)] * R[static_cast<size_t>(i)]);
  }
  return std::sqrt(e / (frames / 2));
}

double db(double a, double b) { return 20.0 * std::log10(std::max(1e-12, a) / std::max(1e-12, b)); }

}  // namespace

int main() {
  // oscillator level: both square the stored level
  {
    gl::Json j = base();
    set(j, "osc_1_level", 0.4);
    gl::PluginState st;
    expect(imp(j, st), "imports");
    expect(near(P(st, pl::oscP(0, pl::O_Level)), 0.4, 1e-4), "osc level carries over unchanged (gain = level^2 in both)");
  }
  // envelope times: seconds = stored^4; Vital defaults when missing
  {
    gl::Json j = base();
    set(j, "env_1_attack", std::pow(0.25, 0.25));
    set(j, "env_1_release", std::pow(2.0, 0.25));
    set(j, "env_1_attack_power", 3.0);
    gl::PluginState st;
    pl::Model m;
    expect(imp(j, st, &m), "imports env");
    expect(near(pl::envTime(P(st, pl::envP(0, pl::E_Attack))), 0.25, 0.01), "attack stored^4 = 0.25 s");
    expect(near(pl::envTime(P(st, pl::envP(0, pl::E_Release))), 2.0, 0.05), "release stored^4 = 2 s");
    expect(near(pl::envTime(P(st, pl::envP(0, pl::E_Decay))), 1.0, 0.03), "missing decay = Vital default 1 s");
    expect(near(m.vital.env[0].atkPower, -3.0, 1e-4), "attack power is negated (Vital bends the attack by -power)");
  }
  // LFO tempo index: 0 freeze, 1 = 32/1 ... 8 = 1/4: Plasma division = index - 1
  {
    gl::Json j = base();
    set(j, "lfo_1_sync", 1.0);
    set(j, "lfo_1_tempo", 8.0);
    gl::PluginState st;
    expect(imp(j, st), "imports lfo");
    const int n = pl::lfoRateDivisionCount();
    const int div = static_cast<int>(std::lround(P(st, pl::lfoP(0, pl::L_Rate)) * (n - 1)));
    expect(div == 7, "Vital tempo 8 (1/4) lands on Plasma division 7");
  }
  // LFO smoothing: smooth_time is log2 seconds; off when smooth_mode is 0
  {
    gl::Json j = base();
    set(j, "lfo_1_smooth_mode", 0.0);
    set(j, "lfo_1_smooth_time", 2.0);
    gl::PluginState st;
    expect(imp(j, st), "imports smooth");
    expect(P(st, pl::lfoP(0, pl::L_Smooth)) == 0.f, "smooth_mode 0 imports no smoothing");
    gl::Json k = base();
    set(k, "lfo_1_smooth_time", -1.0);
    gl::PluginState st2;
    expect(imp(k, st2) && P(st2, pl::lfoP(0, pl::L_Smooth)) > 0.3f, "smooth_time -1 (0.5 s) imports audible smoothing");
  }
  // chorus voices count groups of four; distortion types renumbered
  {
    gl::Json j = base();
    set(j, "chorus_on", 1.0);
    set(j, "chorus_voices", 2.0);
    set(j, "osc_1_distortion_type", 9.0);   // FM from the sample
    set(j, "osc_1_distortion_type", 12.0);  // RM from the sample
    gl::PluginState st;
    pl::Model m;
    expect(imp(j, st, &m), "imports fx");
    expect(m.vital.chorus.voices == 8, "chorus_voices 2 = 8 delay lines");
    expect(m.vital.osc[0].distType == 14, "Vital RM-from-sample (12) is the engine's 14");
    gl::Json k = base();
    set(k, "osc_1_distortion_type", 9.0);
    pl::Model m2;
    gl::PluginState st2;
    expect(imp(k, st2, &m2) && m2.vital.osc[0].distType == 10, "Vital FM-from-sample (9) is the engine's 10");
  }
  // volume: dB = sqrt(stored) - 80; the default (-6 dB) and the top (+6 dB) differ by 12 dB
  {
    gl::Json a = base(), b = base();
    set(b, "volume", 7399.4404);
    gl::PluginState sa, sb;
    expect(imp(a, sa) && imp(b, sb), "imports volume");
    auto gainOf = [](const gl::PluginState& s) {
      return pl::masterGain(P(s, pl::G_MasterVol)) * (P(s, pl::G_Amp) / 0.5f) * (P(s, pl::G_Amp) / 0.5f);
    };
    const double db = 20.0 * std::log10(gainOf(sb) / gainOf(sa));
    expect(near(db, 12.04, 0.3), "volume default -> max is +12 dB");
  }
  // modulation amounts: a linear destination gets amount x range / knob range; bipolar halves the swing
  {
    gl::Json j = base();
    addMod(j, "lfo_1", "osc_1_transpose");
    set(j, "modulation_1_amount", 0.25);  // 0.25 x 96 st = 24 st
    addMod(j, "lfo_1", "filter_1_cutoff");
    set(j, "modulation_2_amount", 0.5);
    set(j, "modulation_2_bipolar", 1.0);
    set(j, "filter_1_on", 1.0);
    gl::PluginState st;
    expect(imp(j, st), "imports matrix");
    const gl::PluginInfo* in = gl::findPlugin(pl::kType);
    const auto& d = in->params[static_cast<size_t>(pl::oscP(0, pl::O_Coarse))];
    expect(near(P(st, pl::modP(0, pl::M_Amount)) * (d.max - d.min), 24.0, 0.2), "transpose amount = 24 semitones");
    // cutoff: Vital range 8..136 (128 st); bipolar 0.5 = +-32 st; Plasma cutoff knob spans 136.93 st
    expect(near(P(st, pl::modP(1, pl::M_Amount)), 64.0 / 136.9282, 0.01), "bipolar cutoff amount = 64 st of swing");
  }
  // a connection into another connection's amount follows the slot it lands on
  {
    gl::Json j = base();
    addMod(j, "bogus_source", "osc_1_level");  // skipped
    addMod(j, "lfo_1", "osc_1_pan");
    addMod(j, "lfo_2", "modulation_2_amount");
    set(j, "modulation_2_amount", 0.5);
    set(j, "modulation_3_amount", 0.5);
    gl::PluginState st;
    expect(imp(j, st), "imports amount route");
    expect(static_cast<int>(std::lround(P(st, pl::modP(1, pl::M_Dest)))) == pl::modP(0, pl::M_Amount) + 1,
           "modulation_2_amount routes to the compacted Plasma slot 0");
  }
  // a .vital file in the user preset folder is listed
  {
    const fs::path dir = fs::temp_directory_path() / "gl_vfid_userpresets";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    { std::ofstream f(dir / "Lead.vital"); f << "{}"; }
    { std::ofstream f(dir / "notes.txt"); f << "x"; }
    const auto list = pl::scanUserPresets(dir.u8string());
    expect(list.size() == 1 && list[0].ext == ".vital" && !list[0].native, ".vital in the user folder is listed as an import");
    fs::remove_all(dir, ec);
  }
  // DSP laws on Vital patches (levels measured against the installed Vital, see the fidelity report)
  {
    gl::Json dry = base();
    set(dry, "osc_1_random_phase", 0.0);
    const double r0 = renderRms(dry);
    expect(r0 > 0.01, "Vital init saw renders");
    // Analog low-pass 12 dB at res 0.5: Vital halves the input (1 + 2 res) and the output stays at 1 / sqrt(drive)
    gl::Json an = dry;
    set(an, "filter_1_on", 1.0);
    set(an, "filter_1_cutoff", 64.0);
    set(an, "filter_1_resonance", 0.5);
    const double ra = renderRms(an);
    gl::Json di = an;
    set(di, "filter_1_model", 4.0);
    const double rd = renderRms(di);
    std::printf("[vfid] analog %.2f dB, diode %.2f dB re dry\n", db(ra, r0), db(rd, r0));
    expect(ra > 0 && db(ra, r0) < -3.0 && db(ra, r0) > -20.0, "Analog filter level follows Vital's input scaling");
    expect(rd > 0 && db(rd, ra) < -8.0 && db(rd, ra) > -30.0, "Diode filter sits well below the analog one, as in Vital (was +47 dB)");
    for (int model : {0, 1, 2, 3, 4, 6, 7}) {
      for (int style : {0, 1, 2, 3, 4}) {
        gl::Json ex = dry;
        set(ex, "filter_1_on", 1.0);
        set(ex, "filter_1_model", model);
        set(ex, "filter_1_style", style);
        set(ex, "filter_1_cutoff", 130.0);
        set(ex, "filter_1_resonance", 1.0);
        set(ex, "filter_1_drive", 20.0);
        set(ex, "filter_1_blend", 2.0);
        const double r = renderRms(ex, 84, 6000);
        if (!(r >= 0 && r < 8.0)) std::printf("[vfid] model %d style %d rms %.3f\n", model, style, r);
        expect(r >= 0 && r < 8.0, "Vital filter at extreme settings stays finite and bounded");
      }
    }
    // unison: Vital power-normalises per pair, so 7 voices stay near a single voice's level
    gl::Json un = dry;
    set(un, "osc_1_unison_voices", 7.0);
    const double ru = renderRms(un);
    std::printf("[vfid] unison 7 %.2f dB re 1 voice\n", db(ru, r0));
    expect(ru > 0 && std::fabs(db(ru, r0)) < 3.0, "Vital unison level stays within 3 dB of one voice");
  }
  return finish();
}
