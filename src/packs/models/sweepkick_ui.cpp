// Gridline — "models" pack: Sweep Kick editor (gl.sweepkick), 720 x 332 design.
//   title band (wordmark, tagline; the engine switch First / Reference on the right);
//   the sweep: the selected engine's pitch (log Hz, left axis) and level over time for a C5 note, worked out
//   from the engine's own laws (drums_dsp.cpp SweepKickGen), with a read-out under the pointer;
//   Pitch (max, min, freq decay), Level (amp decay, click) and Drive (distortion) cards on one cell grid;
//   the stored seed parameter has no control: neither engine has a random element, so it never changes the sound.
// Grid: cards 12 px from the edges and 8 px apart; seven equal knob cells across the three cards (K-481: Level).
#include <cmath>
#include "../spacefx/hb2_row.h"
#include "b21_ui.h"
#include "drums.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::models {

void drawSweepKickB21(App& a, const PluginTarget& t, float width);

namespace {

using namespace dr;
using namespace b21;

constexpr float kW = 720.0f, kH = 332.0f;
constexpr const char* kType = "gl.sweepkick";
constexpr double kStepHz = 523.2511306;  // the reference's 0 cents (its step base at any rate)

double raw(const PluginState& st, int k, double d) { return k401fx::pv(st, k, static_cast<float>(d)); }

// The reference engine's per-sample fall factor of a decay knob (at 44.1 kHz), as configure() computes it.
double refFall(double knob, double top, double range) {
  const float inner = 1.0f - static_cast<float>(std::round(knob)) * 0.00390625f;
  const double e = static_cast<double>(static_cast<float>(std::exp(static_cast<double>(inner) * 6.90875477931522) - 1.0)) * range;
  return static_cast<double>(static_cast<float>(top - e));
}
double refSweepK(double fd) { return refFall(fd, 0.9997, 9.700000000000043e-06); }
double refAmpK(double ad) { return refFall(ad, 0.99998, 4.9799999999999845e-06); }
// Seconds for a per-sample factor k (44.1 kHz) to fall by `ratio`.
double fallSeconds(double k, double ratio) { return k < 1.0 && k > 0.0 ? std::log(ratio) / std::log(k) / 44100.0 : 60.0; }

struct Sweep {
  double f0, f1;        // start / end pitch (Hz) of a C5 note
  double span;          // seconds drawn
  bool ref;
  double sweepK, ampK;  // reference
  double tau, dec;      // first
  double pitch(double t) const {
    if (ref) return std::max(f1, f0 * std::pow(sweepK, t * 44100.0));
    return f1 + (f0 - f1) * std::exp(-t / tau);
  }
  double level(double t) const {  // 0..1 of the start level
    if (ref) return std::pow(ampK, t * 44100.0);
    return std::exp(-6.907755 * t / dec);
  }
};

Sweep sweepOf(const PluginState& st) {
  Sweep s{};
  s.ref = raw(st, SkModel, 1) >= 0.5;
  const double mx = std::round(raw(st, SkMaxFreq, 0)), mn = std::round(raw(st, SkMinFreq, -600));
  const double fd = raw(st, SkFreqDecay, 64), ad = raw(st, SkAmpDecay, 128);
  if (s.ref) {
    const double lo = mn - 3600.0;
    const double c0 = gl::clampSafe(mx + 1200.0, lo, 4800.0);  // key 60: the key's half-rate offset is zero
    s.f0 = kStepHz * std::exp2(c0 / 1200.0);
    s.f1 = kStepHz * std::exp2(lo / 1200.0);
    s.sweepK = refSweepK(fd), s.ampK = refAmpK(ad);
    const double tSweep = s.f0 > s.f1 ? fallSeconds(s.sweepK, s.f1 / s.f0) : 0.0;
    s.span = std::max(fallSeconds(s.ampK, 1e-3), tSweep * 1.15);
  } else {
    s.f0 = 130.8128 * std::exp2(mx / 1200.0);
    s.f1 = 130.8128 * std::exp2(mn / 1200.0) * 0.5;
    s.tau = 0.001 * std::exp2(fd / 32.0);
    s.dec = 0.02 * std::exp2(ad / 256.0 * 7.0);
    s.span = std::max(s.dec * 1.2, s.tau * 5.0);
  }
  s.span = niceCeil(std::clamp(s.span, 0.02, 8.0));
  return s;
}

void drawSweep(App& a, const Canvas& cv, const PluginState& st, float x, float y, float w, float h) {
  const auto& C = cv.c;
  const ImU32 pitchCol = theme::litRole(theme::role::kDraw), levelCol = theme::litRole(theme::role::kGraph);
  const Sweep s = sweepOf(st);
  auto [w0, w1] = dusk::well(cv, x, y, w, h);
  const std::string right = hzText(s.f0) + "  \xE2\x86\x92  " + hzText(s.f1);
  k401fx::heading(cv, x + 10, y + 8, w - 20, s.ref ? "SWEEP \xC2\xB7 C5 \xC2\xB7 REFERENCE" : "SWEEP \xC2\xB7 C5 \xC2\xB7 FIRST", right.c_str(), pitchCol);
  const ImVec2 g0(w0.x + cv.d(52.0f), w0.y + cv.d(42.0f)), g1(w1.x - cv.d(12.0f), w1.y - cv.d(22.0f));
  // Pitch axis: log Hz over the sweep's range.
  const double lo = std::max(10.0, std::min(s.f0, s.f1) / 1.3), hi = std::min(22000.0, std::max(s.f0, s.f1) * 1.3);
  auto yHz = [&](double f) {
    const double u = std::log(gl::clampSafe(f, lo, hi) / lo) / std::log(hi / lo);
    return g1.y - static_cast<float>(u) * (g1.y - g0.y);
  };
  hzAxis(cv, g0.x, g1.x, yHz, lo, hi);
  cv.dl->AddLine(ImVec2(g0.x, g1.y), ImVec2(g1.x, g1.y), C.gridLine, 1.0f);
  timeAxis(cv, g0.x, g1.x, g1.y, g0.y, s.span);
  constexpr int kSteps = 360;
  std::vector<ImVec2> lv(kSteps + 1), pv(kSteps + 1);
  for (int i = 0; i <= kSteps; ++i) {
    const double tm = s.span * i / kSteps;
    const float xx = g0.x + (g1.x - g0.x) * static_cast<float>(i) / kSteps;
    lv[static_cast<size_t>(i)] = ImVec2(xx, g1.y - static_cast<float>(std::clamp(s.level(tm), 0.0, 1.0)) * (g1.y - g0.y));
    pv[static_cast<size_t>(i)] = ImVec2(xx, yHz(s.pitch(tm)));
  }
  k401fx::curve(cv, lv, g1.y, levelCol, 1.6f, true);
  dusk::glowPoly(cv.dl, pv.data(), kSteps + 1, pitchCol, cv.d(1.9f), C.dark);
  // Legend (bottom right, inside the plot).
  {
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const float ly = g0.y - cv.d(14.0f);
    const float wl = ui::TextSizeExact("level").x, wp = ui::TextSizeExact("pitch").x;
    float lx = g1.x - cv.d(6.0f) - wl - cv.d(22.0f) - wp - cv.d(32.0f);
    lx = dusk::legendItem(cv, ImVec2(lx, ly), pitchCol, false, "pitch", C.textDim);
    dusk::legendItem(cv, ImVec2(lx + cv.d(6.0f), ly), levelCol, false, "level", C.textDim);
    ImGui::PopFont();
  }
  // Read-out under the pointer.
  ImGui::SetCursorScreenPos(g0);
  ImGui::InvisibleButton("##sweep", ImVec2(std::max(1.0f, g1.x - g0.x), std::max(1.0f, g1.y - g0.y)));
  if (ImGui::IsItemHovered()) {
    const float mx = ImGui::GetIO().MousePos.x;
    const double tm = s.span * std::clamp((mx - g0.x) / std::max(1.0f, g1.x - g0.x), 0.0f, 1.0f);
    const double lvl = s.level(tm);
    cv.dl->AddLine(ImVec2(mx, g0.y), ImVec2(mx, g1.y), theme::withAlpha(C.text, 0.35f), 1.0f);
    dusk::glowDot(cv.dl, ImVec2(mx, yHz(s.pitch(tm))), cv.d(3.0f), pitchCol, C.dark);
    a.setHint(keycaps::fill(s.ref ? i18n::N_("At %s ms: pitch %s, level %s   (a C5 note on the Reference engine)")
                                    : i18n::N_("At %s ms: pitch %s, level %s   (a C5 note on the First engine)"),
                              {fmt("%.0f", tm * 1000.0), hzText(s.pitch(tm)),
                               lvl > 1e-6 ? fmt("%.1f dB", 20.0 * std::log10(lvl)) : std::string(i18n::tr("silent"))}));
  }
}

// B2: the engine on the plugin header row.
pui::HeaderParts sweepKickHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  hb2::Row()
      .values(SkModel, i18n::N_("Engine"), {i18n::N_("First"), i18n::N_("Reference")}, {0.0, 1.0},
              i18n::N_("Engine: first (older projects and the Boom, Snap and Dirty presets) or reference (new instances and imported files)"))
      .into(p);
  return p;
}
const pui::HeaderPartsReg kSweepKickHeader(kType, sweepKickHeader);

}  // namespace

void drawSweepKickB21(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const bool ref = raw(st, SkModel, 1) >= 0.5;
  ImGui::PushID(kType);
  // B2: under the plugin header the engine is on its row (sweepKickHeader) and the band is left out; drawn alone
  // (a device chain card) the editor keeps its band with the switch.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, kType, !hdr);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  lg::traceCanvas(cv);
  const ImU32 pitchCol = theme::litRole(theme::role::kDraw), levelCol = theme::litRole(theme::role::kGraph);
  const ImU32 driveCol = theme::litRole(theme::role::kDelete);

  k401fx::titleBand(a, cv, kType, kW, hdr ? 0 : 220);
  if (!hdr) {
    static const char* kEng[2] = {"First", "Reference"};
    static const char* kEngHint[2] = {"the first sweep engine: older projects and the Boom, Snap and Dirty presets",
                                      "the reference sweep engine: new instances and imported files"};
    engineSwitch(a, t, cv, SkModel, kW - kPad - 220, 7, 220, kEng, kEngHint);
  }

  drawSweep(a, cv, st, kPad, 44, kW - 2 * kPad, 160);

  // ---- the knob cards: seven equal cells over three cards (y 212..324)
  constexpr float cy = 212, ch = 112, pad = 10;
  const float cell = (kW - 2 * kPad - 2 * kGap - 6 * pad) / 7.0f;
  const float xP = kPad, wP = 3 * cell + 2 * pad;
  const float xL = xP + wP + kGap, wL = 3 * cell + 2 * pad;
  const float xD = xL + wL + kGap, wD = cell + 2 * pad;
  const float ky = cy + kCapH + 4;
  card(cv, xP, cy, wP, ch, "PITCH", pitchCol, ref ? "key moves the start at half rate" : "follows the key");
  card(cv, xL, cy, wL, ch, "LEVEL", levelCol);
  card(cv, xD, cy, wD, ch, "DRIVE", driveCol);
  auto cents = [](double v) { return fmt("%+.0f ct", std::round(v)); };
  knob(a, t, cv, SkMaxFreq, xP + pad + cell * 0.5f, ky, "Max", cell, pitchCol, cents,
       ref ? "start pitch in cents (0 = 1046 Hz at C5)" : "start pitch in cents (0 = 131 Hz at C5)");
  knob(a, t, cv, SkMinFreq, xP + pad + cell * 1.5f, ky, "Min", cell, pitchCol, cents,
       ref ? "end pitch in cents (0 = 65 Hz)" : "end pitch in cents (0 = 65 Hz at C5)");
  knob(
      a, t, cv, SkFreqDecay, xP + pad + cell * 2.5f, ky, "Decay", cell, pitchCol,
      [ref](double v) { return secText(ref ? fallSeconds(refSweepK(v), 0.5) : 0.001 * std::exp2(v / 32.0) * std::log(2.0)) ; },
      ref ? "time for the pitch to fall halfway, from the engine's per-sample factor"
          : "time for the pitch to fall halfway to the end pitch");
  knob(
      a, t, cv, SkAmpDecay, xL + pad + cell * 0.5f, ky, "Amp decay", cell, levelCol,
      [ref](double v) { return secText(ref ? fallSeconds(refAmpK(v), 1e-3) : 0.02 * std::exp2(v / 256.0 * 7.0)); },
      "time for the level to fall 60 dB");
  knob(
      a, t, cv, SkClick, xL + pad + cell * 1.5f, ky, "Click", cell, levelCol,
      [ref](double v) { return ref ? fmt("%.0f\xC2\xB0", std::round(v) * 360.0 / 256.0) : pctText(v / 64.0); },
      ref ? "start phase of the sine: a start off zero clicks" : "a square edge on the first 2 ms");
  knob(a, t, cv, SkLevel, xL + pad + cell * 2.5f, ky, "Level", cell, levelCol, [](double v) { return pctText(v); },
       "output level (100 %: as the kick always played)");  // K-481
  knob(
      a, t, cv, SkDist, xD + pad + cell * 0.5f, ky, "Distortion", cell, driveCol, [](double v) { return pctText(std::round(v) / 128.0); },
      ref ? "blend of the shaped copy" : "soft clipping drive");

  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::models
