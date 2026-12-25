// Gridline — "synths" pack: Hybrid Synth editor (gl.gms), 1060 × 674 design.
//
//   title band, then the two pages (Synth; Effects + EQ) with the effect quick rail at the right of the
//   page tabs (the ten slots' on switches, lit when on, in chain order);
//   Synth: the three oscillators (wave, one cycle of it, pitch, mix; osc 2 into osc 1 modulation, osc 2
//     phase, noise), unison (the voices' detune and pan as the engine spreads them), master and voice
//     (with the output scope); the ladder filter (its response at the cutoff, resonance and type, from the
//     engine's own four stages and feedback), the amp envelope (the engine's exponential stages, level
//     squared); the two modulation envelopes, the two LFOs and velocity routing;
//   Effects + EQ: the ten effect slots in chain order (switch, X, Y, the X control's tempo LFO with its
//     path drawn) and the five-band master EQ with its response.
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include "../../engine/Dsp.h"
#include "gms.h"
#include "synths_dusk_ui.h"
#include "hdr_parts.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::synths {

using i18n::tr;

namespace {

using namespace gms;

constexpr float kW = 1060.0f, kH = 674.0f;
constexpr const char* kType = "gl.gms";

int& pageOf(const PluginTarget& t) {
  static std::map<uint64_t, int> m;
  auto it = m.find(t.key());
  if (it != m.end()) return it->second;
  int p = 0;
  if (const char* e = std::getenv("GL_GMS_TAB")) p = std::clamp(std::atoi(e), 0, 1);  // dev: screenshots
  return m[t.key()] = p;
}

float pv(const PluginState& st, int k, float def = 0.0f) {
  audit::stateRead(k);
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? st.params[static_cast<size_t>(k)] : def;
}
int pint(const PluginState& st, int k, int def, int n) { return gl::clampSafe(static_cast<int>(std::lround(pv(st, k, static_cast<float>(def)))), 0, n - 1); }
bool on(const PluginState& st, int k) { return pv(st, k) >= 0.5f; }

struct Cols {
  ImU32 osc, flt, env, lfo, vel, fx;
};
Cols cols(const dusk::Canvas& cv) {
  return {cv.c.hot, theme::litRole(theme::role::kGraph), cv.c.led, theme::litRole(theme::role::kMute), theme::litRole(theme::role::kPaint),
          theme::litRole(theme::role::kStamp)};
}

// A built-in single cycle as the engine builds it (before its band-limiting), x in 0..1.
double cycleAt(int w, double x) {
  const double s = std::sin(dsp::kTwoPi * x);
  switch (w) {
    case WvSine: return s;
    case WvTriangle: return x < 0.25 ? 4 * x : x < 0.75 ? 2 - 4 * x : 4 * x - 4;
    case WvSaw: return 1 - 2 * x;
    case WvSquare: return x < 0.5 ? 1 : -1;
    case WvPulse25: return x < 0.25 ? 1 : -0.33;
    case WvPulse10: return x < 0.1 ? 1 : -0.11;
    case WvSoftSaw: return std::tanh(2.5 * (1 - 2 * x)) / std::tanh(2.5);
    case WvHollow: return 0.6 * (x < 0.5 ? 1 : -1) + 0.4 * std::sin(3 * dsp::kTwoPi * x);
    case WvOrgan: return s + 0.55 * std::sin(2 * dsp::kTwoPi * x) + 0.35 * std::sin(4 * dsp::kTwoPi * x) + 0.2 * std::sin(8 * dsp::kTwoPi * x);
    case WvBell: return s + 0.6 * std::sin(5 * dsp::kTwoPi * x) + 0.35 * std::sin(9 * dsp::kTwoPi * x) + 0.2 * std::sin(13 * dsp::kTwoPi * x);
    case WvSubSaw: return 0.45 * (1 - 2 * x) + 0.8 * s;
    case WvFormant: return std::sin(6 * dsp::kTwoPi * x) * (0.5 - 0.5 * std::cos(dsp::kTwoPi * x)) + 0.3 * s;
    case WvSpike: {
      const double d = (x - 0.5) / 0.035;
      return std::exp(-d * d) * 2 - 0.12;
    }
    default: return s;
  }
}

void cycleDisplay(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, int wave, bool invert, ImU32 col, const std::string& file) {
  const float cy = (p0.y + p1.y) * 0.5f, x0 = p0.x + cv.d(6.0f), x1 = p1.x - cv.d(6.0f);
  dusk::dashedLine(cv.dl, ImVec2(x0, cy), ImVec2(x1, cy), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  if (wave == WvFile) {
    duskx::tag(cv, (x0 - cv.o.x) / cv.s, (p0.y - cv.o.y) / cv.s + 4.0f, file.empty() ? tr("no file loaded") : file.c_str(), cv.c.textDim);
    return;
  }
  constexpr int N = 140;
  double v[N], peak = 1e-9;
  for (int i = 0; i < N; ++i) {
    v[i] = cycleAt(wave, i / static_cast<double>(N - 1)) * (invert ? -1.0 : 1.0);
    peak = std::max(peak, std::fabs(v[i]));
  }
  ImVec2 pts[N];
  for (int i = 0; i < N; ++i)
    pts[i] = ImVec2(x0 + (x1 - x0) * i / static_cast<float>(N - 1), cy - static_cast<float>(v[i] / peak) * (p1.y - p0.y) * 0.38f);
  dusk::fillUnder(cv.dl, pts, N, cy, col, 0.18f, 0.0f, p0.y);
  dusk::glowPoly(cv.dl, pts, N, col, cv.d(1.5f), cv.c.dark);
}

// Unison: each voice's detune (up) and pan (across) as the engine spreads them.
void unisonDisplay(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const int n = std::clamp(static_cast<int>(std::lround(pv(st, GUniVoices, 1))), 1, 16);
  const double det = 0.4 * std::clamp(static_cast<double>(pv(st, GUniDetune, 0.25f)), 0.0, 1.0);
  const double stereo = std::clamp(static_cast<double>(pv(st, GUniStereo, 0.5f)), 0.0, 1.0);
  const float cx = (p0.x + p1.x) * 0.5f, cy = (p0.y + p1.y) * 0.5f + cv.d(6.0f);
  const float hx = (p1.x - p0.x) * 0.5f - cv.d(10.0f), hy = (p1.y - p0.y) * 0.5f - cv.d(12.0f);
  dusk::dashedLine(cv.dl, ImVec2(p0.x + cv.d(6.0f), cy), ImVec2(p1.x - cv.d(6.0f), cy), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  dusk::dashedLine(cv.dl, ImVec2(cx, p0.y + cv.d(16.0f)), ImVec2(cx, p1.y - cv.d(4.0f)), cv.c.gridSub, cv.d(2.0f), cv.d(3.0f));
  for (int u = 0; u < n; ++u) {
    const double cents = n > 1 ? 1200.0 * (u / static_cast<double>(n - 1) - 0.5) * det * det : 0.0;
    double pan = 0;
    if (n > 1 && !(n % 2 == 1 && u == 0)) pan = (u % 2 ? -1.0 : 1.0) * stereo;
    const ImVec2 q(cx + static_cast<float>(pan) * hx, cy - static_cast<float>(cents / 100.0) * hy);
    cv.dl->AddLine(ImVec2(cx, cy), q, theme::withAlpha(col, 0.35f), 1.0f);
    dusk::glowDot(cv.dl, q, cv.d(3.0f), col, cv.c.dark);
  }
  char b[24];
  std::snprintf(b, sizeof b, n == 1 ? "1 voice" : "%d voices", n);
  duskx::tag(cv, (p0.x - cv.o.x) / cv.s + 6.0f, (p0.y - cv.o.y) / cv.s + 3.0f, b, cv.c.text, false, true);
  duskx::tag(cv, (p1.x - cv.o.x) / cv.s - 6.0f, (p0.y - cv.o.y) / cv.s + 3.0f, tr("L  pan  R, up: +100 ct"), cv.c.textDim, true);
}

// The ladder at the set cutoff (key at A3), resonance and type, evaluated on the unit circle at the
// engine's 2× rate: four one-pole stages G, feedback k·z⁻¹·G⁴ around them, the type's taps, the output gain.
void filterDisplay(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, double sr, ImU32 col) {
  const float padX = cv.d(6.0f), padT = cv.d(8.0f), padB = cv.d(15.0f);
  const float plotW = p1.x - p0.x - padX * 2.0f, top = p0.y + padT, bot = p1.y - padB;
  const float y0 = top + (bot - top) * 0.3f;
  auto dbY = [&](double db) { return gl::clampSafe(y0 - static_cast<float>(db) * ((bot - top) * 0.7f / 48.0f), top, bot); };
  auto fx = [&](double hz) { return p0.x + padX + static_cast<float>(std::log(hz / 20.0) / std::log(1000.0)) * plotW; };
  static const double kHz[3] = {100.0, 1000.0, 10000.0};
  static const char* kLbl[3] = {"100", "1k", "10k"};
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (int i = 0; i < 3; ++i) {
    const float gx = fx(kHz[i]);
    dusk::dashedLine(cv.dl, ImVec2(gx, top), ImVec2(gx, bot), cv.c.gridSub, cv.d(2.0f), cv.d(3.5f));
    const ImVec2 ts = ui::TextSizeExact(kLbl[i]);
    cv.dl->AddText(ImVec2(gx - ts.x * 0.5f, bot + cv.d(2.0f)), cv.c.textDim, kLbl[i]);
  }
  ImGui::PopFont();
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, y0), ImVec2(p1.x - padX, y0), cv.c.gridLine, cv.d(2.5f), cv.d(3.5f));
  const double fc = std::clamp(static_cast<double>(pv(st, GCutoff, 9000)), 14.0, 20000.0);
  const double reso = std::clamp(static_cast<double>(pv(st, GReso, 0.1f)), 0.0, 1.0);
  const int type = pint(st, GFltType, 0, 3);
  const double g = 1.0 - std::exp(-dsp::kTwoPi * std::min(fc, sr * 0.9) / (2.0 * sr)), k = reso * 3.9;
  constexpr int N = 140;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double u = static_cast<double>(i) / N, hz = 20.0 * std::pow(1000.0, u);
    const std::complex<double> zi = std::polar(1.0, -dsp::kTwoPi * std::min(hz, sr * 0.49) / (2.0 * sr));
    const std::complex<double> G = g / (1.0 - (1.0 - g) * zi), G2 = G * G, G4 = G2 * G2, H = 1.0 - G;
    const std::complex<double> U = 1.0 / (1.0 + k * zi * G4);
    std::complex<double> y = type == GfHighPass ? H * H * H * H * U : type == GfBandPass ? 4.0 * G2 * H * H * U : G4 * U;
    y *= 1.0 + k * 0.25;
    pts[i] = ImVec2(p0.x + padX + static_cast<float>(u) * plotW, dbY(20.0 * std::log10(std::max(std::abs(y), 1e-6))));
  }
  dusk::fillUnder(cv.dl, pts, N + 1, bot, col, 0.22f, 0.0f, top);
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.7f), cv.c.dark);
  dusk::glowDot(cv.dl, ImVec2(fx(fc), dbY(0)), cv.d(3.2f), col, cv.c.dark);
}

// The engine's envelope step: an exponential approach with time constant T / 8.82.
constexpr double kEgK = 8.82;
// Amp envelope (level squared, as the voice applies it): the attack approaches 5 and stops at 1; decay to
// the sustain, release to zero.
void ampDisplay(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const double A = pv(st, GAmpA, 0.002f), D = pv(st, GAmpD, 1.5f), S = std::clamp(static_cast<double>(pv(st, GAmpS, 0.8f)), 0.0, 1.0),
               R = pv(st, GAmpR, 0.4f);
  const double tA = -std::log(0.8) * A / kEgK, dTail = 5.0 * D / kEgK, rTail = 5.0 * R / kEgK;
  const double hold = std::max(0.05, (tA + dTail + rTail) * 0.25), span = tA + dTail + hold + rTail;
  const float padX = cv.d(6.0f), x0 = p0.x + padX, x1 = p1.x - padX, top = p0.y + cv.d(20.0f), bot = p1.y - cv.d(6.0f);
  dusk::dashedLine(cv.dl, ImVec2(x0, bot), ImVec2(x1, bot), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  constexpr int N = 200;
  ImVec2 pts[N + 1];
  const double relAt = tA + dTail + hold;
  const double atRel = S + (1.0 - S) * std::exp(-(relAt - tA) * kEgK / std::max(1e-4, D));
  for (int i = 0; i <= N; ++i) {
    const double tt = span * i / N;
    double v;
    if (tt < tA) v = 5.0 * (1.0 - std::exp(-tt * kEgK / std::max(1e-4, A)));
    else if (tt < relAt) v = S + (1.0 - S) * std::exp(-(tt - tA) * kEgK / std::max(1e-4, D));
    else v = atRel * std::exp(-(tt - relAt) * kEgK / std::max(1e-4, R));
    v = std::clamp(v, 0.0, 1.0);
    pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / N, bot - static_cast<float>(v * v) * (bot - top));
  }
  dusk::fillUnder(cv.dl, pts, N + 1, bot, col, 0.24f, 0.0f, top);
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.6f), cv.c.dark);
  char b[32];
  std::snprintf(b, sizeof b, "%.2f s shown", span);
  duskx::tag(cv, (p1.x - cv.o.x) / cv.s - 7.0f, (p0.y - cv.o.y) / cv.s + 4.0f, b, cv.c.textDim, true);
  duskx::tag(cv, (p0.x - cv.o.x) / cv.s + 7.0f, (p0.y - cv.o.y) / cv.s + 4.0f, tr("level, note held then released"), cv.c.textDim);
}

// A modulation envelope (attack to 1, then decay to 0) times its amount, about the centre line.
void modEnvDisplay(const dusk::Canvas& cv, const PluginState& st, int k, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const double A = pv(st, eg(k, EgAtt), 0.001f), D = pv(st, eg(k, EgDec), 0.6f), amt = pv(st, eg(k, EgAmt));
  const double tA = -std::log(0.8) * A / kEgK, span = std::max(0.02, tA + 4.0 * D / kEgK);
  const float x0 = p0.x + cv.d(5.0f), x1 = p1.x - cv.d(5.0f), cy = (p0.y + p1.y) * 0.5f, hy = (p1.y - p0.y) * 0.5f - cv.d(4.0f);
  dusk::dashedLine(cv.dl, ImVec2(x0, cy), ImVec2(x1, cy), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  constexpr int N = 100;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double tt = span * i / N;
    const double e = tt < tA ? std::min(1.0, 5.0 * (1.0 - std::exp(-tt * kEgK / std::max(1e-4, A)))) : std::exp(-(tt - tA) * kEgK / std::max(1e-4, D));
    pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / N, cy - static_cast<float>(e * amt) * hy);
  }
  dusk::fillUnder(cv.dl, pts, N + 1, cy, col, 0.20f, 0.0f, p0.y);
  dusk::glowPoly(cv.dl, pts, N + 1, std::fabs(amt) < 1e-6 ? cv.c.textDim : col, cv.d(1.5f), cv.c.dark);
}

// An LFO over two cycles, times its amount (sine bipolar; triangle, saw and square 0..1 as the engine
// makes them).
void lfoDisplay(const dusk::Canvas& cv, const PluginState& st, int k, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const int shape = pint(st, lfo(k, LfShape), 0, 4);
  const double amt = pv(st, lfo(k, LfAmt));
  const float x0 = p0.x + cv.d(5.0f), x1 = p1.x - cv.d(5.0f), cy = (p0.y + p1.y) * 0.5f, hy = (p1.y - p0.y) * 0.5f - cv.d(4.0f);
  dusk::dashedLine(cv.dl, ImVec2(x0, cy), ImVec2(x1, cy), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  constexpr int N = 120;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double u = 2.0 * i / N, p = u - std::floor(u);
    double v;
    switch (shape) {
      case LsTriangle: v = p < 0.5 ? 2 * p : 2 - 2 * p; break;
      case LsSaw: v = 1 - p; break;
      case LsSquare: v = p < 0.5 ? 1 : 0; break;
      default: v = std::sin(dsp::kTwoPi * p); break;
    }
    pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / N, cy - static_cast<float>(v * amt) * hy);
  }
  dusk::glowPoly(cv.dl, pts, N + 1, std::fabs(amt) < 1e-6 ? cv.c.textDim : col, cv.d(1.5f), cv.c.dark);
}

std::string fmtSec(double v) { return duskx::fmtCompactSec(v); }
std::string fmtPct(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
  return b;
}
std::string fmtSPct(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%+d%%", static_cast<int>(std::lround(v * 100.0)));
  return b;
}
std::string fmtDb(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%+.1f dB", v);
  return b;
}
std::string fmtSemi(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%+d st", static_cast<int>(std::lround(v)));
  return b;
}
std::string fmtInt(double v) { return std::to_string(static_cast<int>(std::lround(v))); }

// ------------------------------------------------------------ Synth page
void synthPage(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, const Cols& K, double sr) {
  const WaveFiles wf = parseWaveFiles(st.data);
  // ---- oscillators
  dusk::card(cv, 12, 78, 520, 236);
  dusk::cardStripe(cv, 12, 78, 520, K.osc);
  dusk::cardTitle(cv, 22, 87, tr("Oscillators"), true, false);
  dusk::caption(cv, 140, 89, 382, "", tr("one cycle of each wave"));
  for (int k = 0; k < kOscs; ++k) {
    ImGui::PushID(300 + k);
    const float x = 22 + 170.0f * static_cast<float>(k), y = 108;
    dusk::subCard(cv, x, y, 160, 198, K.osc);
    char nm[12];
    std::snprintf(nm, sizeof nm, "Osc %d", k + 1);
    duskx::tag(cv, x + 8, y + 10, nm, K.osc, false, true);
    duskx::comboFieldCompact(a, t, cv, osc(k, OsWave), x + 54, y + 6, 100, 22, nullptr, K.osc);
    const int wave = pint(st, osc(k, OsWave), WvSaw, WvCount);
    {
      auto [w0, w1] = dusk::well(cv, x + 6, y + 34, 148, 40);
      const std::string file = wave == WvFile && !wf.path[k].empty() ? std::filesystem::path(wf.path[k]).stem().string() : std::string();
      cycleDisplay(cv, w0, w1, wave, k == 1 && on(st, GOsc2Invert), K.osc, file);
    }
    const float ky = y + 80;
    duskx::knobCompact(a, t, cv, osc(k, OsSemi), x + 28, ky, 24, tr("Semi"), 48, K.osc, false, false, fmtSemi);
    duskx::knobCompact(a, t, cv, osc(k, OsCents), x + 80, ky, 24, tr("Cents"), 48, K.osc, false, false, duskx::fmtCt);
    if (k > 0) duskx::knobCompact(a, t, cv, k == 1 ? GOsc2Mix : GOsc3Mix, x + 132, ky, 24, tr("Mix"), 48, K.osc, true, false, fmtPct);
    const float ry = y + 140;
    if (k == 0) {
      duskx::tag(cv, x + 8, ry + 2, tr("Osc 2 into 1"), cv.c.textDim);
      static const char* kinds[3] = {"Sync", "FM", "AM"};
      duskx::segSwitchTone(a, t, cv, GModKind, x + 8, ry + 20, 96, 22, kinds, 3, K.lfo, 9.4f);
      duskx::knobCompact(a, t, cv, GModAmt, x + 132, ry + 2, 24, tr("Amount"), 48, K.lfo, false, false, fmtPct);
    } else if (k == 1) {
      duskx::knobCompact(a, t, cv, GOsc2Phase, x + 28, ry + 2, 24, tr("Phase"), 48, K.osc, false, false, [](double v) {
        char b[16];
        std::snprintf(b, sizeof b, "%.2f", v);
        return std::string(b);
      });
      // K-542: worded switch faces (Phase reset was cut beside its pair)
      duskx::toggleTone(a, t, cv, GOsc2Retrig, x + 60, ry + 2, 92, 22, tr("Phase reset"), false, K.osc, 9.4f);
      duskx::toggleTone(a, t, cv, GOsc2Invert, x + 60, ry + 28, 92, 22, tr(C_("flip", "Invert")), false, K.osc, 9.4f);
    } else {
      duskx::knobCompact(a, t, cv, GNoise, x + 28, ry + 2, 24, tr("Noise"), 48, K.osc, false, false, fmtPct);
      // The engine's mix: osc 1 x (1 - mix 2)(1 - mix 3)(1 - noise), osc 2 x mix 2 (1 - mix 3)(1 - noise), ...
      const double m2 = pv(st, GOsc2Mix), m3 = pv(st, GOsc3Mix), nz = pv(st, GNoise);
      const double g[4] = {(1 - m2) * (1 - m3) * (1 - nz), m2 * (1 - m3) * (1 - nz), m3 * (1 - nz), nz};
      static const char* gl4[4] = {"1", "2", "3", "N"};
      for (int i = 0; i < 4; ++i) {
        const float bx = x + 64 + 22.0f * static_cast<float>(i), b0y = ry + 4, b1y = ry + 38;
        cv.dl->AddRectFilled(cv.p(bx, b0y), cv.p(bx + 14, b1y), cv.c.wellBg, cv.d(2.0f));
        cv.dl->AddRectFilled(cv.p(bx, b1y - 34.0f * static_cast<float>(g[i])), cv.p(bx + 14, b1y), K.osc, cv.d(2.0f));
        duskx::tag(cv, bx + 3, b1y + 2, gl4[i], cv.c.textDim);
      }
    }
    ImGui::PopID();
  }
  // ---- unison
  dusk::card(cv, 540, 78, 196, 236);
  dusk::cardStripe(cv, 540, 78, 196, K.env);
  dusk::cardTitle(cv, 550, 87, tr("Unison"), true, false);
  {
    auto [u0, u1] = dusk::well(cv, 550, 108, 176, 84);
    unisonDisplay(cv, st, u0, u1, K.env);
  }
  static const int up[4] = {GUniVoices, GUniDetune, GUniStereo, GUniPhase};
  static const char* un[4] = {"Voices", "Detune", "Stereo", "Phase"};
  const auto uc = dusk::cellsByName(cv, un, 550.0f, 44.0f, nullptr, 9.4f, 0.0f);
  for (int i = 0; i < 4; ++i)
    duskx::knobCompact(a, t, cv, up[i], uc[static_cast<size_t>(i)].cx(), 200, 22, tr(un[i]), uc[static_cast<size_t>(i)].w, K.env, false, false,
                       i == 0 ? std::function<std::string(double)>(fmtInt) : std::function<std::string(double)>(fmtPct), 9.4f, 9.0f);
  duskx::toggleTone(a, t, cv, GUniRetrig, 550, 280, 176, 24, tr("Unison phase reset"), true, K.env, 9.4f);
  // ---- master and voice
  dusk::card(cv, 744, 78, 304, 236);
  dusk::cardStripe(cv, 744, 78, 304, K.osc);
  dusk::cardTitle(cv, 754, 87, tr("Master and voice"), true, false);
  static const int mp[6] = {GVolume, GLevel, GPan, GPitch, GOctave, GBend};
  static const char* mn[6] = {"Volume", "Level", "Pan", "Pitch", "Octave", "Bend"};
  for (int i = 0; i < 6; ++i)
    duskx::knobCompact(a, t, cv, mp[i], 772 + 48.0f * static_cast<float>(i), 108, 26, tr(mn[i]), 47, K.osc, i == 0, false,
                       i <= 1 ? std::function<std::string(double)>(fmtDb)
                              : i == 2 ? std::function<std::string(double)>(duskx::fmtPanShort)
                              : i == 3 || i == 5 ? std::function<std::string(double)>(fmtSemi)
                                                 : std::function<std::string(double)>([](double v) {
                                                     char b[16];
                                                     std::snprintf(b, sizeof b, "%+d", static_cast<int>(std::lround(v)));
                                                     return std::string(b);
                                                   }),
                       9.4f, 9.0f);
  dusk::voiceModeBar(a, t, cv, GMono, -1, 754, 172, 84, 22, K.osc, 9.4f);  // K-544 (user 12-18): Poly | Mono, one joined bar
  duskx::toggleTone(a, t, cv, GSlide, 754, 200, 84, 22, tr("Slide"), true, K.osc, 9.4f);
  duskx::knobCompact(a, t, cv, GSlideTime, 876, 170, 24, tr("Slide time"), 64, K.osc, false, !on(st, GSlide), fmtSec, 9.4f, 9.0f);
  duskx::toggleTone(a, t, cv, GVelVol, 918, 172, 120, 22, tr("Velocity to level"), false, K.osc, 9.4f);  // K-542: a worded face (cut beside its pair)
  {
    auto [s0, s1] = dusk::well(cv, 754, 236, 284, 70);
    duskx::outputScope(a, t, cv, s0, s1, K.osc, true);
  }

  // ---- ladder filter
  dusk::card(cv, 12, 322, 520, 168);
  dusk::cardStripe(cv, 12, 322, 520, K.flt);
  dusk::cardTitle(cv, 22, 331, tr("Ladder filter"), true, false);
  dusk::caption(cv, 180, 333, 342, "", tr("four poles, twice oversampled; drawn at A3"));
  static const char* types[3] = {"Low pass", "Band pass", "High pass"};
  {
    auto [f0, f1] = dusk::well(cv, 22, 384, 300, 98);
    filterDisplay(cv, st, f0, f1, sr, K.flt);
    dusk::graphDrag(a, t, "##ladder", f0, f1, GCutoff, GReso, "Filter: drag sideways for cutoff, up or down for resonance");
  }
  duskx::segSwitchTone(a, t, cv, GFltType, 22, 354, 300, 24, types, 3, K.flt, 9.6f);
  duskx::knobCompact(a, t, cv, GCutoff, 382, 360, 44, tr("Cutoff"), 80, K.flt, true, false,
                     [](double v) { return duskx::fmtHzCompact(v); });
  duskx::knobCompact(a, t, cv, GReso, 474, 367, 30, tr("Resonance"), 76, K.flt, false, false, fmtPct, 9.4f, 9.0f);
  duskx::knobCompact(a, t, cv, GKey, 474, 424, 24, tr("Key track"), 76, K.flt, false, false, fmtPct, 9.4f, 9.0f);
  // ---- amp envelope
  dusk::card(cv, 540, 322, 508, 168);
  dusk::cardStripe(cv, 540, 322, 508, K.osc);
  dusk::cardTitle(cv, 550, 331, tr("Amp envelope"), true, false);
  {
    auto [e0, e1] = dusk::well(cv, 550, 354, 258, 128);
    ampDisplay(cv, st, e0, e1, K.osc);
  }
  static const int ap[4] = {GAmpA, GAmpD, GAmpS, GAmpR};
  static const char* an[4] = {"Attack", "Decay", "Sustain", "Release"};
  for (int i = 0; i < 4; ++i)
    duskx::knobCompact(a, t, cv, ap[i], 846 + 58.0f * static_cast<float>(i), 384, 34, tr(an[i]), 56, K.osc, false, false,
                       i == 2 ? std::function<std::string(double)>(fmtPct) : std::function<std::string(double)>(fmtSec));

  // ---- modulation envelopes, LFOs, velocity
  for (int k = 0; k < 2; ++k) {
    ImGui::PushID(400 + k);
    const float x = 12 + 204.0f * static_cast<float>(k), y = 498;
    dusk::card(cv, x, y, 196, 168);
    dusk::cardStripe(cv, x, y, 196, K.env);
    char nm[16];
    std::snprintf(nm, sizeof nm, "Mod env %d", k + 1);
    dusk::cardTitle(cv, x + 10, y + 9, nm, true, false);
    {
      auto [m0, m1] = dusk::well(cv, x + 10, y + 32, 176, 42);
      modEnvDisplay(cv, st, k, m0, m1, K.env);
    }
    duskx::knobCompact(a, t, cv, eg(k, EgAmt), x + 40, y + 80, 24, tr("Amount"), 58, K.env, true, false, fmtSPct, 9.4f, 9.0f);
    duskx::knobCompact(a, t, cv, eg(k, EgAtt), x + 98, y + 80, 24, tr("Attack"), 58, K.env, false, false, fmtSec, 9.4f, 9.0f);
    duskx::knobCompact(a, t, cv, eg(k, EgDec), x + 156, y + 80, 24, tr("Decay"), 58, K.env, false, false, fmtSec, 9.4f, 9.0f);
    duskx::tag(cv, x + 10, y + 142, tr("To"), cv.c.textDim);
    duskx::comboFieldCompact(a, t, cv, eg(k, EgDest), x + 34, y + 136, 152, 22, nullptr, K.env);
    ImGui::PopID();
  }
  for (int k = 0; k < 2; ++k) {
    ImGui::PushID(500 + k);
    const float x = 420 + 244.0f * static_cast<float>(k), y = 498;
    dusk::card(cv, x, y, 236, 168);
    dusk::cardStripe(cv, x, y, 236, K.lfo);
    char nm[16];
    std::snprintf(nm, sizeof nm, "LFO %d", k + 1);
    dusk::cardTitle(cv, x + 10, y + 9, nm, true, false);
    // K-545: the right column is as wide as the switch's name and its [Off | On] pair need in the interface language
    // (ja: "Retrigger" was cut beside the wider pair), at least 96; the wave and the two dials give up that much
    const float more = gl::clampSafe(dusk::onOffNeedW(cv, "Retrigger", 9.4f) - 96.0f, 0.0f, 24.0f);
    const float cx = x + 130 - more, cw = 96 + more;
    {
      auto [l0, l1] = dusk::well(cv, x + 10, y + 32, 112 - more, 42);
      lfoDisplay(cv, st, k, l0, l1, K.lfo);
    }
    static const int lg[4] = {0, 1, 6, 3};  // sine, triangle, saw down, square
    duskx::glyphSwitch(a, t, cv, lfo(k, LfShape), cx, y + 32, cw, 20, lg, 4, K.lfo);
    duskx::comboFieldCompact(a, t, cv, lfo(k, LfSync), cx, y + 56, cw, 20, nullptr, K.lfo, 9.4f);
    const int sync = pint(st, lfo(k, LfSync), 0, 3);
    duskx::knobCompact(a, t, cv, lfo(k, LfAmt), x + 38 - more * 0.25f, y + 80, 24, tr("Amount"), 56 - more * 0.5f, K.lfo, true, false, fmtSPct, 9.4f, 9.0f);
    duskx::knobCompact(a, t, cv, lfo(k, LfRate), x + 96 - more * 0.75f, y + 80, 24, tr("Rate"), 56 - more * 0.5f, K.lfo, false, sync != LyFree,
                       [](double v) { return duskx::fmtRateHz(v); }, 9.4f, 9.0f);
    duskx::comboFieldCompact(a, t, cv, lfo(k, LfDiv), cx, y + 82, cw, 20, nullptr, K.lfo, 9.4f);
    duskx::toggleTone(a, t, cv, lfo(k, LfRetrig), cx, y + 108, cw, 22, tr("Retrigger"), true, K.lfo, 9.4f);
    duskx::tag(cv, x + 10, y + 142, tr("To"), cv.c.textDim);
    duskx::comboFieldCompact(a, t, cv, lfo(k, LfDest), x + 34, y + 136, 192, 22, nullptr, K.lfo);
    ImGui::PopID();
  }
  {
    const float x = 908, y = 498;
    dusk::card(cv, x, y, 140, 168);
    dusk::cardStripe(cv, x, y, 140, K.vel);
    dusk::cardTitle(cv, x + 10, y + 9, tr("Velocity"), true, false);
    auto [v0, v1] = dusk::well(cv, x + 10, y + 32, 120, 42);
    const double amt = pv(st, GVelAmt);
    const float cy = (v0.y + v1.y) * 0.5f, hy = (v1.y - v0.y) * 0.5f - cv.d(4.0f);
    dusk::dashedLine(cv.dl, ImVec2(v0.x + cv.d(5.0f), cy), ImVec2(v1.x - cv.d(5.0f), cy), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
    const bool none = pint(st, GVelDest, 0, VdCount) == VdNone;
    const ImVec2 la(v0.x + cv.d(5.0f), cy), lb(v1.x - cv.d(5.0f), cy - static_cast<float>(amt) * hy);
    cv.dl->AddLine(la, lb, none || std::fabs(amt) < 1e-6 ? cv.c.textDim : K.vel, cv.d(1.6f));
    duskx::knobCompact(a, t, cv, GVelAmt, x + 70, y + 80, 24, tr("Amount"), 80, K.vel, true, none, fmtSPct, 9.4f, 9.0f);
    duskx::comboFieldCompact(a, t, cv, GVelDest, x + 10, y + 136, 120, 22, nullptr, K.vel, 9.4f);
  }
}

// ------------------------------------------------------------ Effects + EQ page
void effectsPage(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, const Cols& K, double sr) {
  static const char* names[kFxSlots] = {"Distortion", "Bit crush", "Flanger", "Phaser", "Low pass", "High pass", "Delay", "Reverb", "Panner", "Gate"};
  static const char* yNames[kFxSlots] = {"Tone", "Tone", "Feedback", "Feedback", "Q", "Q", "Tone", "Damping", "Spread", "Floor"};
  for (int k = 0; k < kFxSlots; ++k) {
    ImGui::PushID(600 + k);
    const float x = 12 + 208.0f * static_cast<float>(k % 5), y = 78 + 228.0f * static_cast<float>(k / 5);
    const bool fOn = on(st, fx(k, FfOn));
    dusk::card(cv, x, y, 200, 220, fOn);
    dusk::cardStripe(cv, x, y, 200, fOn ? K.fx : cv.c.textFaint);
    duskx::powerTitleToggle(a, t, cv, fx(k, FfOn), x + 10, y + 8, 150, 22, names[k], K.fx);
    char idx[8];
    std::snprintf(idx, sizeof idx, "%d", k + 1);
    duskx::tag(cv, x + 190, y + 14, idx, cv.c.textDim, true);
    duskx::knobCompact(a, t, cv, fx(k, FfX), x + 40, y + 40, 32, tr(kFxX[k]), 64, K.fx, true, !fOn, fmtPct);
    duskx::knobCompact(a, t, cv, fx(k, FfY), x + 100, y + 40, 32, tr(yNames[k]), 64, K.fx, false, !fOn, fmtPct);
    duskx::knobCompact(a, t, cv, fx(k, FfLfo), x + 160, y + 40, 32, tr("LFO on X"), 64, K.lfo, false, !fOn, fmtSPct);
    // (K-535: on the Delay the division is the echo time as well)
    duskx::tag(cv, x + 10, y + 108, k == FxDelay ? tr("Echo time (also the X LFO)") : tr("X control's tempo LFO"), cv.c.textDim);
    static const int fg[4] = {0, 1, 5, 3};  // sine, triangle, saw up, square
    duskx::glyphSwitch(a, t, cv, fx(k, FfShape), x + 10, y + 126, 88, 22, fg, 4, K.lfo);
    duskx::comboFieldCompact(a, t, cv, fx(k, FfDiv), x + 106, y + 126, 84, 22, nullptr, K.lfo, 9.4f);  // K-544: 8 px from the shape row
    duskx::toggleTone(a, t, cv, fx(k, FfX4), x + 10, y + 154, 88, 22, tr("Times 4"), true, K.lfo, 9.4f);
    {
      // The X control over two LFO cycles: clamp(X + amount x LFO x 0.5, 0, 1), the engine's own law.
      auto [w0, w1] = dusk::well(cv, x + 104, y + 154, 86, 56);
      const double xv = pv(st, fx(k, FfX), 0.5f), amt = pv(st, fx(k, FfLfo));
      const int shape = pint(st, fx(k, FfShape), 0, 4);
      const float x0 = w0.x + cv.d(4.0f), x1 = w1.x - cv.d(4.0f), y0 = w1.y - cv.d(4.0f), y1 = w0.y + cv.d(4.0f);
      constexpr int N = 80;
      ImVec2 pts[N + 1];
      for (int i = 0; i <= N; ++i) {
        const double u = 2.0 * i / N, p = u - std::floor(u);
        double lv;
        switch (shape) {
          case 1: lv = p < 0.5 ? 4 * p - 1 : 3 - 4 * p; break;
          case 2: lv = 2 * p - 1; break;
          case 3: lv = p < 0.5 ? 1 : -1; break;
          default: lv = std::sin(dsp::kTwoPi * p); break;
        }
        const double v = std::clamp(xv + amt * lv * 0.5, 0.0, 1.0);
        pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / N, y0 + (y1 - y0) * static_cast<float>(v));
      }
      dusk::glowPoly(cv.dl, pts, N + 1, fOn ? K.lfo : cv.c.textDim, cv.d(1.3f), cv.c.dark && fOn);
    }
    duskx::tag(cv, x + 10, y + 186, tr("X over two cycles"), cv.c.textDim);
    ImGui::PopID();
  }
  // ---- master EQ
  const float y = 534;
  const bool eqOn = on(st, GEqOn);
  dusk::card(cv, 12, y, 1036, 132);
  dusk::cardStripe(cv, 12, y, 1036, K.flt);
  duskx::powerTitleToggle(a, t, cv, GEqOn, 22, y + 8, 140, 22, tr("Master EQ"), K.flt);
  dusk::caption(cv, 180, y + 11, 450, "", tr("after the effects: low shelf, three peaks, high shelf"));
  {
    const auto eqWell = dusk::well(cv, 22, y + 34, 600, 90);
    const ImVec2 e0 = eqWell.first, e1 = eqWell.second;
    static const double bw[kEqBands] = {1, 2.5, 2.8, 2.5, 2};
    dsp::Biquad bq[kEqBands];
    for (int b = 0; b < kEqBands; ++b) {
      const double q = 1.0 / (2.0 * std::sinh(std::log(2.0) / 2.0 * bw[b]));
      const dsp::Biquad::Type ty = b == 0 ? dsp::Biquad::LowShelf : b == kEqBands - 1 ? dsp::Biquad::HighShelf : dsp::Biquad::Peak;
      bq[b].set(ty, sr, kEqHz[b], q, pv(st, GEq1 + b));
    }
    const float padX = cv.d(6.0f), plotW = e1.x - e0.x - padX * 2.0f, cy = (e0.y + e1.y) * 0.5f - cv.d(4.0f), hy = (e1.y - e0.y) * 0.5f - cv.d(10.0f);
    auto fx2 = [&](double hz) { return e0.x + padX + static_cast<float>(std::log(hz / 20.0) / std::log(1000.0)) * plotW; };
    static const double kHz[3] = {100.0, 1000.0, 10000.0};
    static const char* kLbl[3] = {"100", "1k", "10k"};
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int i = 0; i < 3; ++i) {
      const float gx = fx2(kHz[i]);
      dusk::dashedLine(cv.dl, ImVec2(gx, e0.y + cv.d(4.0f)), ImVec2(gx, e1.y - cv.d(14.0f)), cv.c.gridSub, cv.d(2.0f), cv.d(3.5f));
      const ImVec2 ts = ui::TextSizeExact(kLbl[i]);
      cv.dl->AddText(ImVec2(gx - ts.x * 0.5f, e1.y - cv.d(13.0f)), cv.c.textDim, kLbl[i]);
    }
    ImGui::PopFont();
    dusk::dashedLine(cv.dl, ImVec2(e0.x + padX, cy), ImVec2(e1.x - padX, cy), cv.c.gridLine, cv.d(2.5f), cv.d(3.5f));
    constexpr int N = 160;
    ImVec2 pts[N + 1];
    for (int i = 0; i <= N; ++i) {
      const double u = static_cast<double>(i) / N, hz = 20.0 * std::pow(1000.0, u);
      double mag = 1.0;
      for (const auto& b : bq) mag *= b.magnitude(std::min(hz, sr * 0.49), sr);
      const double db = 20.0 * std::log10(std::max(mag, 1e-6));
      pts[i] = ImVec2(e0.x + padX + static_cast<float>(u) * plotW, cy - static_cast<float>(std::clamp(db, -15.0, 15.0) / 15.0) * hy);
    }
    dusk::fillUnder(cv.dl, pts, N + 1, cy, K.flt, eqOn ? 0.22f : 0.08f, 0.0f, e0.y);
    dusk::glowPoly(cv.dl, pts, N + 1, eqOn ? K.flt : cv.c.textDim, cv.d(1.6f), cv.c.dark && eqOn);
    for (int b = 0; b < kEqBands; ++b) {
      const double db = std::clamp(static_cast<double>(pv(st, GEq1 + b)), -15.0, 15.0);
      dusk::glowDot(cv.dl, ImVec2(fx2(kEqHz[b]), cy - static_cast<float>(db / 15.0) * hy), cv.d(3.0f), eqOn ? K.flt : cv.c.textDim, cv.c.dark);
    }
    duskx::tag(cv, 616, y + 38, "+-15 dB", cv.c.textDim, true);
  }
  static const char* bands[kEqBands] = {"80 Hz", "220 Hz", "1.2 kHz", "6 kHz", "12 kHz"};
  for (int b = 0; b < kEqBands; ++b)
    duskx::knobCompact(a, t, cv, GEq1 + b, 674 + 80.0f * static_cast<float>(b), y + 44, 32, bands[b], 76, K.flt, false, !eqOn, fmtDb);
}

// B2: the two pages in the plugin header's strip (the page shown is per person, pui::editorPage).
const char* const kPages[2] = {"Synth", "Effects + EQ"};
pui::HeaderParts gmsHeader(App&, const PluginTarget& t) {
  pui::HeaderParts p;
  p.pages.assign(kPages, kPages + 2);
  static std::map<uint64_t, bool> synced;
  if (!synced[t.key()]) pui::editorPage(t) = pageOf(t), synced[t.key()] = true;  // the page it opens on
  p.pageDot = [](App& a2, const PluginTarget& t2, int k) {
    const PluginState* sp = t2.state(a2.doc.song());
    if (!sp || k != 1) return false;
    bool d = on(*sp, GEqOn);
    for (int j = 0; j < kFxSlots; ++j) d = d || on(*sp, fx(j, FfOn));
    return d;
  };
  return p;
}
const pui::HeaderPartsReg kGmsHeader(kType, gmsHeader);

}  // namespace

void drawGmsEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID(kType);
  // B2: under the plugin header the title band is left out and the pages are in the header's strip; the
  // effect rail keeps its row, from the left. Drawn alone (a device chain card) it keeps its band and tabs.
  const bool hdr = pui::headerDrawn(t);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  const Cols K = cols(cv);
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;
  int& page = pageOf(t);
  if (hdr) {
    page = std::clamp(pui::editorPage(t), 0, 1);
  } else {
    hdr::noteOwnBand(kType);
    duskx::titleBand(a, cv, kType, 0, 0, kW);
    bool dots[2] = {false, on(st, GEqOn)};
    for (int k = 0; k < kFxSlots; ++k) dots[1] = dots[1] || on(st, fx(k, FfOn));
    duskx::pageTabs(a, cv, "##pages", kPages, 2, page, 12, 44, 300, duskx::familyColour(kType), false, dots);
    pui::editorPage(t) = page;
  }
  // Effect quick rail: the ten slots' switches in chain order.
  {
    ImGui::PushID("rail");
    static const char* rail[kFxSlots] = {"Dist", "Crush", "Flange", "Phase", "LP", "HP", "Delay", "Verb", "Pan", "Gate"};
    const float rx = hdr ? 80.0f : 420.0f;
    duskx::tag(cv, rx - 8, 52, tr("Effects"), cv.c.textDim, true);
    for (int k = 0; k < kFxSlots; ++k)
      duskx::toggleTone(a, t, cv, fx(k, FfOn), rx + 63.0f * static_cast<float>(k), 46, 55, 22, rail[k], false, K.fx, 9.4f);  // K-544: 8 px apart
    ImGui::PopID();
  }
  if (page == 0) synthPage(a, t, cv, st, K, sr);
  else effectsPage(a, t, cv, st, K, sr);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::synths
