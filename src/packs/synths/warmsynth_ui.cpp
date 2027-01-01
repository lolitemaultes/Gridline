// Gridline — "synths" pack: Warm Trio editor (gl.warmsynth), 940 × 730 design.
//   title band (wordmark; Ring 1x2 and Chorus, the two global switches, at its right);
//   the output cycle of the three oscillators together (their real cycles, octave layers, warm layer,
//     ring and levels) and the two-stage state-variable filter's response (the engine's own stages at
//     the cutoff, emphasis and output blend; dashed: the envelope's peak);
//   three oscillator rows (on, shape, +1 / +2 octave layers, warm, width, coarse, fine, level, LFO and
//     envelope pitch depth), the filter, both envelopes drawn with the engine's laws, the LFO, and the
//     audition keyboard.
// The knobs read out in the engine's units (milliseconds, semitones, cents, hertz) from the laws in
// warmsynth_dsp.cpp; the parameters keep their stored 0..1 values.
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <string>
#include "dco.h"
#include "synths_common.h"
#include "synths_dusk_ui.h"
#include "hdr_parts.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::synths {

using i18n::tr;

using namespace dco;

namespace {

constexpr float kW = 940.0f, kH = 730.0f;
constexpr const char* kType = "gl.warmsynth";

float pv(const PluginState& st, int k, float def = 0.0f) {
  audit::stateRead(k);
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? std::clamp(st.params[static_cast<size_t>(k)], -1000.0f, 1000.0f) : def;
}
double p01(const PluginState& st, int k, float def) { return std::clamp(static_cast<double>(pv(st, k, def)), 0.0, 1.0); }
bool bv(const PluginState& st, int k) { return pv(st, k) >= 0.5f; }

// One oscillator's cycle as the engine builds it (warmsynth_dsp.cpp Cycle::build), `n` points.
void buildCycle(int shape, double knob, bool o1, bool o2, std::vector<float>& t) {
  constexpr int N = 4096;
  std::vector<float> base(N);
  if (shape == WsPulse) {
    const int duty = static_cast<int>((std::floor(knob * 96.0) + 2.0) * 40.96);
    double f = 0;
    for (int i = 0; i < N; ++i) {
      if (i < duty) f = f * 0.65 + 0.2275;
      else if (i < N - 8) f = f * 0.65 - 0.2275;
      else f *= 0.65;
      base[static_cast<size_t>(i)] = static_cast<float>(f);
    }
  } else {
    for (int i = 0; i < N; ++i) {
      const double x = static_cast<double>(i) / N;
      double v = 0;
      if (shape == WsSaw) v = std::sin((1.0 - 2.0 * x) * dsp::kPi * 0.5);
      else if (shape == WsTriangle) v = x < 0.25 ? 4.0 * x : x < 0.75 ? 2.0 - 4.0 * x : 4.0 * x - 4.0;
      else if (shape == WsSine) {
        const double m = std::clamp((std::floor(knob * 96.0) + 4.0) / 96.0, 0.0, 1.0);
        const double s = std::sin(dsp::kTwoPi * x);
        v = s + (s * s * s * s - s) * m;
      }
      base[static_cast<size_t>(i)] = static_cast<float>(v);
    }
  }
  t.assign(N, 0.f);
  for (int i = 0; i < N; ++i) {
    double v = base[static_cast<size_t>(i)];
    if (o1) v += base[static_cast<size_t>((2 * i) & (N - 1))];
    if (o2) v += base[static_cast<size_t>((4 * i) & (N - 1))];
    t[static_cast<size_t>(i)] = static_cast<float>(v);
  }
}

// The oscillators summed as the engine sums them (level law (int(level*100)/100)^2, ring 1x2, warm layer
// 20 cents up), over two cycles of oscillator 1's pitch; the voice's envelopes and LFO at rest.
void compositeDisplay(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, const ImU32 cols[3]) {
  const auto& C = cv.c;
  const float padX = cv.d(6.0f), padT = cv.d(20.0f), padB = cv.d(6.0f);
  const float cy = (p0.y + padT + p1.y - padB) * 0.5f, amp = (p1.y - padB - p0.y - padT) * 0.5f;
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, cy), ImVec2(p1.x - padX, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
  static std::vector<float> cyc[3];
  bool on[3];
  double lvl[3], ratio[3];
  int shape[3];
  bool warm[3];
  for (int k = 0; k < 3; ++k) {
    on[k] = bv(st, WmOsc1On + k);
    const double lv = static_cast<double>(static_cast<int>(p01(st, WmOsc1Level + 3 * k, 0.5f) * 100.0)) / 100.0;
    lvl[k] = lv * lv;
    shape[k] = std::clamp(static_cast<int>(std::lround(pv(st, WmOsc1Shape + k, 1))), 0, WsCount - 1);
    warm[k] = bv(st, WmOsc1Warm + 3 * k);
    const double tune = std::clamp(static_cast<double>(pv(st, WmOsc1Coarse + 3 * k)), -24.0, 24.0) + (p01(st, WmOsc1Fine + 3 * k, 0.5f) * 2.0 - 1.0) +
                        (k == 1 ? -0.04 : k == 2 ? 0.04 : 0.0);
    ratio[k] = std::pow(2.0, tune / 12.0);
    buildCycle(shape[k], p01(st, WmOsc1Pw + 3 * k, 0.5f), bv(st, WmOsc1Oct1 + 3 * k), bv(st, WmOsc1Oct2 + 3 * k), cyc[k]);
  }
  const double base0 = ratio[0];
  const bool ring = bv(st, WmRing) && on[0] && on[1];
  constexpr int N = 360;
  ImVec2 sum[N + 1], part[3][N + 1];
  double peak = 0.05;
  double vals[N + 1], pvals[3][N + 1];
  for (int i = 0; i <= N; ++i) {
    const double u = 2.0 * i / N;  // two cycles of oscillator 1's pitch (of C at the oscillator's tuning)
    double o[3] = {0, 0, 0};
    for (int k = 0; k < 3; ++k) {
      if (!on[k]) continue;
      double s;
      if (shape[k] == WsNoise) s = hashUnit(static_cast<uint32_t>(i * 7919 + k * 131)) * 0.6;
      else {
        auto at = [&](double ph) {
          const double p = (ph - std::floor(ph)) * 4096.0;
          const int i0 = static_cast<int>(p) & 4095;
          const double f = p - std::floor(p);
          return cyc[k][static_cast<size_t>(i0)] + (cyc[k][static_cast<size_t>((i0 + 1) & 4095)] - cyc[k][static_cast<size_t>(i0)]) * f;
        };
        const double ph = u * ratio[k] / base0;
        s = at(ph);
        if (warm[k]) s += at(ph * 1.0116194);
      }
      o[k] = s * lvl[k];
    }
    double v = ring ? o[0] * 2.0 * o[1] : o[0] + o[1];
    v += o[2];
    vals[i] = v * 0.7;
    for (int k = 0; k < 3; ++k) pvals[k][i] = o[k] * 0.7;
    peak = std::max(peak, std::fabs(vals[i]));
  }
  const float g = amp * 0.9f / static_cast<float>(peak);
  for (int i = 0; i <= N; ++i) {
    const float x = p0.x + padX + (p1.x - p0.x - padX * 2.0f) * static_cast<float>(i) / N;
    sum[i] = ImVec2(x, cy - static_cast<float>(vals[i]) * g);
    for (int k = 0; k < 3; ++k) part[k][i] = ImVec2(x, cy - static_cast<float>(pvals[k][i]) * g);
  }
  for (int k = 0; k < 3; ++k)
    if (on[k] && !(ring && k < 2)) cv.dl->AddPolyline(part[k], N + 1, theme::withAlpha(cols[k], 0.45f), 0, cv.d(1.0f));
  dusk::fillUnder(cv.dl, sum, N + 1, cy, C.hot, 0.16f, 0.0f, p0.y + padT);
  dusk::glowPoly(cv.dl, sum, N + 1, C.hot, cv.d(1.7f), C.dark);
}

// The two cascaded state-variable stages (Chamberlin form, as warmsynth_dsp.cpp runs them) evaluated on
// the unit circle: low, band and high taken from each stage and blended by the High / Band laws.
std::complex<double> svfStage(double F, double q, double w, double mixL, double mixB, double mixH) {
  const std::complex<double> u = std::polar(1.0, -w), d = 1.0 - u;
  const std::complex<double> B = 1.0 / (d / F + F * u / d + q * u);
  const std::complex<double> L = F * u * B / d, H = B * d / F;
  return mixL * L + mixB * B + mixH * H;
}

void svfDisplay(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, double sr, ImU32 col, ImU32 envCol) {
  const auto& C = cv.c;
  const bool on = bv(st, WmSvfOn);
  const float padX = cv.d(6.0f), padT = cv.d(20.0f), padB = cv.d(15.0f);
  const float plotW = p1.x - p0.x - padX * 2.0f, plotBot = p1.y - padB, plotTop = p0.y + padT;
  const float y0 = plotTop + (plotBot - plotTop) * 0.35f;
  auto dbY = [&](double db) { return gl::clampSafe(y0 - static_cast<float>(std::clamp(db, -48.0, 24.0)) * ((plotBot - plotTop) * 0.65f / 48.0f), plotTop, plotBot); };
  static const double kHz[3] = {100.0, 1000.0, 10000.0};
  static const char* kLbl[3] = {"100", "1k", "10k"};
  auto fx = [&](double hz) { return p0.x + padX + static_cast<float>(std::log(hz / 20.0) / std::log(1000.0)) * plotW; };
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (int i = 0; i < 3; ++i) {
    const float gx = fx(kHz[i]);
    dusk::dashedLine(cv.dl, ImVec2(gx, plotTop), ImVec2(gx, plotBot), C.gridSub, cv.d(2.0f), cv.d(3.5f));
    const ImVec2 ts = ui::TextSizeExact(kLbl[i]);
    cv.dl->AddText(ImVec2(gx - ts.x * 0.5f, plotBot + cv.d(2.0f)), C.textDim, kLbl[i]);
  }
  ImGui::PopFont();
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, y0), ImVec2(p1.x - padX, y0), C.gridLine, cv.d(2.5f), cv.d(3.5f));
  if (!on) {
    duskx::tag(cv, (p0.x - cv.o.x) / cv.s + (p1.x - p0.x) / cv.s * 0.5f - 30.0f, (y0 - cv.o.y) / cv.s - 14.0f, "filter off", C.textDim);
    return;
  }
  const double cut = std::floor(p01(st, WmCut, 0.5f) * 255.0) / 255.0;
  const double e = std::floor(p01(st, WmEmph, 0) * 255.0) / 255.0;
  const double damp = (1.0 - e) * (1.0 - e) + 0.1;
  const double fEnv = std::floor(p01(st, WmSvfEnv, 0.5f) * 255.0 - 127.5) / 128.0;
  const double kb = p01(st, WmSvfKb, 0);
  const double th = std::floor(p01(st, WmSvfHigh, 0) * 255.0) * dsp::kPi / 510.0, tb = std::floor(p01(st, WmSvfBand, 0) * 255.0) * dsp::kPi / 510.0;
  const double mixH = std::sin(th), mixL = std::cos(th) * std::cos(tb), mixB = std::cos(th) * std::sin(tb);
  const double rateDiv = 44100.0 / sr;
  auto curve = [&](double c, ImVec2* pts, int n) {
    c = std::clamp(c, 0.0001, 1.0);
    const double F1 = std::min(1.0, rateDiv * c * c), F2 = std::min(1.0, rateDiv * c);
    for (int i = 0; i <= n; ++i) {
      const double u = static_cast<double>(i) / n, hz = 20.0 * std::pow(1000.0, u);
      const double w = dsp::kTwoPi * std::min(hz, sr * 0.49) / sr;
      const double mag = std::abs(svfStage(F1, damp, w, mixL, mixB, mixH) * svfStage(F2, damp, w, mixL, mixB, mixH));
      pts[i] = ImVec2(p0.x + padX + static_cast<float>(u) * plotW, dbY(20.0 * std::log10(std::max(mag, 1e-6))));
    }
  };
  constexpr int N = 120;
  ImVec2 pts[N + 1];
  const double keyC = kb * (60.0 + 24.0) / 127.0;  // the key tracking at middle C
  if (std::fabs(fEnv) > 0.01) {
    curve(cut + fEnv + keyC, pts, N);
    for (int i = 0; i < N; i += 2) cv.dl->AddLine(pts[i], pts[i + 1], theme::withAlpha(envCol, 0.7f), cv.d(1.2f));
  }
  curve(cut + keyC, pts, N);
  dusk::fillUnder(cv.dl, pts, N + 1, plotBot, col, 0.22f, 0.0f, plotTop);
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.7f), C.dark);
}

// Amp level and filter envelope against time, by the engine's laws: linear segments (attack 8 s·a³,
// decay 8 s·d², release 8 s·r²); the amp's level is the envelope squared during the attack, to the
// fourth power after it.
void envDisplay(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, ImU32 ampCol, ImU32 fltCol) {
  const auto& C = cv.c;
  auto times = [&](int a0, double& A, double& D, double& S, double& R) {
    const double a = p01(st, a0, 0), d = p01(st, a0 + 1, 0.5f), r = p01(st, a0 + 3, 0.15f);
    A = 8.0 * a * a * a, D = 8.0 * d * d, S = std::floor(p01(st, a0 + 2, 0.5f) * 255.0) / 255.0, R = 8.0 * r * r;
  };
  double A[2], D[2], S[2], R[2];
  times(WmAmpA, A[0], D[0], S[0], R[0]);
  times(WmSvfA, A[1], D[1], S[1], R[1]);
  const double longest = std::max(A[0] + D[0] + R[0], A[1] + D[1] + R[1]);
  const double hold = std::max(0.08, longest * 0.25), span = std::max(0.05, longest + hold);
  const float padX = cv.d(6.0f), padT = cv.d(18.0f), padB = cv.d(5.0f);
  const float x0 = p0.x + padX, x1 = p1.x - padX, top = p0.y + padT, bot = p1.y - padB;
  dusk::dashedLine(cv.dl, ImVec2(x0, bot), ImVec2(x1, bot), C.gridLine, cv.d(2.0f), cv.d(3.0f));
  for (int e = 1; e >= 0; --e) {
    constexpr int N = 140;
    ImVec2 pts[N + 1];
    const double relAt = A[e] + D[e] + hold;
    for (int i = 0; i <= N; ++i) {
      const double t = span * i / N;
      double v;
      if (t < A[e]) v = A[e] > 0 ? t / A[e] : 1.0;
      else if (t < A[e] + D[e]) v = 1.0 - (1.0 - S[e]) * (t - A[e]) / std::max(1e-9, D[e]);
      else if (t < relAt) v = S[e];
      else v = std::max(0.0, S[e] - (t - relAt) / std::max(1e-9, R[e]));
      if (e == 0) v = t < A[e] ? v * v : v * v * v * v;
      pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / N, bot - static_cast<float>(v) * (bot - top));
    }
    if (e == 0) dusk::fillUnder(cv.dl, pts, N + 1, bot, ampCol, 0.20f, 0.0f, top);
    dusk::glowPoly(cv.dl, pts, N + 1, e == 0 ? ampCol : fltCol, cv.d(1.6f), C.dark);
  }
  char b[32];
  std::snprintf(b, sizeof b, "%.2f s shown", span);
  duskx::tag(cv, (p1.x - cv.o.x) / cv.s - 7.0f, (p0.y - cv.o.y) / cv.s + 4.0f, b, C.textDim, true);
  const float lx = (p0.x - cv.o.x) / cv.s + 7.0f, ly = (p0.y - cv.o.y) / cv.s + 3.0f;
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  float nx = dusk::legendItem(cv, cv.p(lx, ly), ampCol, false, "amp level", C.textDim);
  dusk::legendItem(cv, ImVec2(nx, cv.p(lx, ly).y), fltCol, false, "filter env", C.textDim);
  ImGui::PopFont();
}

// The LFO over two cycles (the engine's shapes: bipolar as the pitch hears it).
void lfoDisplay(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const auto& C = cv.c;
  const bool on = bv(st, WmLfoOn);
  const int shape = std::clamp(static_cast<int>(std::lround(pv(st, WmLfoShape, 2))), 0, WlCount - 1);
  const float padX = cv.d(6.0f), cy = (p0.y + p1.y) * 0.5f, amp = (p1.y - p0.y) * 0.36f;
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, cy), ImVec2(p1.x - padX, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
  constexpr int N = 160;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double u = 2.0 * i / N, ph = u - std::floor(u);
    const bool second = ph >= 0.5;
    const double f = second ? (ph - 0.5) * 2.0 : ph * 2.0;
    double bi;
    switch (shape) {
      case WlSquare: bi = second ? 1.0 : 0.0; break;
      case WlRamp: bi = 1.0 - f; break;
      case WlTriangle: {
        const double fold = std::min(f, 1.0 - f) * 2.0;
        bi = second ? fold : -fold;
        break;
      }
      default: bi = hashUnit(static_cast<uint32_t>(std::floor(u * 2.0)) * 2654435761u) * 0.5 + 0.5; break;
    }
    pts[i] = ImVec2(p0.x + padX + (p1.x - p0.x - padX * 2.0f) * static_cast<float>(i) / N, cy - static_cast<float>(bi) * amp);
  }
  dusk::glowPoly(cv.dl, pts, N + 1, on ? col : C.textDim, cv.d(1.5f), C.dark && on);
}

// Read-outs in the engine's units.
double lfoHz(double r01, double sr) {
  const double r = std::floor(r01 * 999.0) / 999.0;
  return 1.0 / (2.0 * std::max(64.0 / sr, (1.0 - r) * (1.0 - r) * (1.0 - r) * 4.0));
}
std::string fmtMs(double sec) {
  char b[24];
  if (sec < 1.0) std::snprintf(b, sizeof b, "%d ms", static_cast<int>(std::lround(sec * 1000.0)));
  else std::snprintf(b, sizeof b, "%.2f s", sec);
  return b;
}
std::string fmtCube8(double v) { return fmtMs(8.0 * v * v * v); }
std::string fmtSq8(double v) { return fmtMs(8.0 * v * v); }
std::string fmtFineCt(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%+d ct", static_cast<int>(std::lround((v * 2.0 - 1.0) * 100.0)));
  return b;
}
std::string fmtPitchDepth(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%+.1f st", (v * 2.0 - 1.0) * 12.0);
  return b;
}
std::string fmtBip255(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%+d%%", static_cast<int>(std::lround(std::floor(v * 255.0 - 127.5) / 128.0 * 100.0)));
  return b;
}
std::string fmtSemis(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%+d st", static_cast<int>(std::lround(v)));
  return b;
}

// B2: the two global switches on the plugin header row (drawn alone, a device chain card keeps them in its
// title band).
pui::HeaderParts warmHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  p.switchesW = hdr::width(hdr::toggleW("Ring 1x2") + hdr::kGap + hdr::toggleW("Chorus"));
  p.switches = [](App& a2, const PluginTarget& t2) {
    hdr::toggle(a2, t2, WmRing, "Ring 1x2", "Ring modulation: oscillator 1 times oscillator 2");
    hdr::toggle(a2, t2, WmChorus, "Chorus");
    hdr::end();
  };
  return p;
}
const pui::HeaderPartsReg kWarmHeader(kType, warmHeader);

}  // namespace

void drawWarmSynthEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID(kType);
  // B2: under the plugin header the title band is left out (its switches are on the header row).
  const bool hdr = pui::headerDrawn(t);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  const auto& C = cv.c;
  const ImU32 cols[3] = {C.hot, theme::litRole(theme::role::kGraph), C.led};
  const ImU32 colFlt = cols[1], colRing = theme::litRole(theme::role::kMute), colLfo = theme::litRole(theme::role::kStamp);
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;

  // Title band; the two global switches in its right slot.
  if (!hdr) {
    hdr::noteOwnBand(kType);
    duskx::titleBand(a, cv, kType, 0, 0, kW, 208);  // K-544: room for "Ring 1x2" whole beside its pair
    duskx::toggleTone(a, t, cv, WmRing, kW - 8 - 208, 8, 112, 24, "Ring 1x2", true, colRing, 10.0f);
    duskx::toggleTone(a, t, cv, WmChorus, kW - 8 - 88, 8, 88, 24, "Chorus", true, cols[1], 10.0f);
  }

  // ---- output cycle and filter response (y 44..180)
  dusk::card(cv, 12, 44, 548, 136);
  dusk::caption(cv, 22, 51, 528, "OSCILLATORS TOGETHER", bv(st, WmRing) ? "osc 1 x osc 2 (ring) + osc 3" : "osc 1 + osc 2 + osc 3");
  {
    auto [w0, w1] = dusk::well(cv, 22, 68, 528, 104);
    compositeDisplay(cv, st, w0, w1, cols);
    duskx::tag(cv, 30, 72, "two cycles of osc 1, envelopes and LFO at rest", C.textDim);
  }
  dusk::card(cv, 568, 44, 360, 136);
  dusk::caption(cv, 578, 51, 340, "FILTER RESPONSE", "dashed: envelope peak");
  {
    auto [w0, w1] = dusk::well(cv, 578, 68, 340, 104);
    svfDisplay(cv, st, w0, w1, sr, colFlt, cols[0]);
    dusk::graphDrag(a, t, "##svfgraph", w0, w1, WmCut, WmEmph, "Filter: drag sideways for cutoff, up or down for emphasis");
  }

  // ---- oscillators (y 188..558)
  static const int kShapeGlyphs[5] = {3, 2, 1, 4, 0};  // pulse, saw, triangle, noise, sine
  for (int k = 0; k < 3; ++k) {
    ImGui::PushID(100 + k);
    const float y = 188.0f + 126.0f * static_cast<float>(k);
    const bool on = bv(st, WmOsc1On + k);
    const int shape = std::clamp(static_cast<int>(std::lround(pv(st, WmOsc1Shape + k, 1))), 0, WsCount - 1);
    const int b = 3 * k;
    char name[8];
    std::snprintf(name, sizeof name, "Osc %d", k + 1);
    dusk::card(cv, 12, y, 548, 118);
    dusk::cardStripe(cv, 12, y, 548, cols[k]);
    duskx::powerTitleToggle(a, t, cv, WmOsc1On + k, 22, y + 9, 72, 22, name, cols[k]);
    duskx::glyphSwitch(a, t, cv, WmOsc1Shape + k, 102, y + 9, 198, 22, kShapeGlyphs, 5, cols[k]);  // K-544: 8 px from the title switch
    // K-542/544: worded switch faces (the octave names were cut beside pairs), a group gap apart
    duskx::toggleTone(a, t, cv, WmOsc1Oct1 + b, 308, y + 9, 70, 22, "+1 oct", false, cols[k], 9.6f);
    duskx::toggleTone(a, t, cv, WmOsc1Oct2 + b, 386, y + 9, 70, 22, "+2 oct", false, cols[k], 9.6f);
    duskx::toggleTone(a, t, cv, WmOsc1Warm + b, 464, y + 9, 86, 22, "Warm", false, cols[k], 9.6f);
    const bool widthUsed = shape == WsPulse || shape == WsSine;
    const auto fmtWidth = [shape](double v) {
      char s[24];
      if (shape == WsPulse) std::snprintf(s, sizeof s, "%d%%", static_cast<int>(std::floor(v * 96.0) + 2.0));
      else std::snprintf(s, sizeof s, "%d%%", static_cast<int>(std::lround(v * 100.0)));
      return std::string(s);
    };
    const float ky = y + 40.0f;
    duskx::knobCompact(a, t, cv, WmOsc1Pw + b, 66, ky, 28, shape == WsSine ? "Shape" : "Width", 80, cols[k], false, !on || !widthUsed, fmtWidth);
    duskx::knobCompact(a, t, cv, WmOsc1Coarse + b, 154, ky, 28, "Coarse", 80, cols[k], false, !on, fmtSemis);
    duskx::knobCompact(a, t, cv, WmOsc1Fine + b, 242, ky, 28, "Fine", 80, cols[k], false, !on, fmtFineCt);
    duskx::knobCompact(a, t, cv, WmOsc1Level + b, 330, ky, 28, "Level", 80, cols[k], true, !on, duskx::fmtPct01);
    duskx::knobCompact(a, t, cv, WmOsc1Lfo + b, 418, ky, 28, "LFO pitch", 80, colLfo, false, !on, fmtPitchDepth);
    duskx::knobCompact(a, t, cv, WmOsc1Env + b, 506, ky, 28, "Env pitch", 80, cols[0], false, !on, fmtPitchDepth);
    ImGui::PopID();
  }

  // ---- filter (x 568..928, y 188..338)
  {
    const float x = 568, y = 188;
    const bool on = bv(st, WmSvfOn);
    dusk::card(cv, x, y, 360, 150);
    dusk::cardStripe(cv, x, y, 360, colFlt);
    duskx::powerTitleToggle(a, t, cv, WmSvfOn, x + 10, y + 9, 140, 22, "Filter", colFlt);
    duskx::toggleTone(a, t, cv, WmTrackAmp, x + 230, y + 9, 120, 22, "Track amp", true, colFlt, 9.6f);
    duskx::knobCompact(a, t, cv, WmCut, x + 52, y + 38, 26, "Cutoff", 80, colFlt, true, !on, duskx::fmtPct01);
    duskx::knobCompact(a, t, cv, WmEmph, x + 138, y + 38, 26, "Emphasis", 80, colFlt, false, !on, duskx::fmtPct01);
    duskx::knobCompact(a, t, cv, WmSvfHigh, x + 224, y + 38, 26, "High", 80, colFlt, false, !on, duskx::fmtPct01);
    duskx::knobCompact(a, t, cv, WmSvfBand, x + 310, y + 38, 26, "Band", 80, colFlt, false, !on, duskx::fmtPct01);
    duskx::knobCompact(a, t, cv, WmSvfEnv, x + 52, y + 94, 26, "Env amount", 80, cols[0], false, !on, fmtBip255);
    duskx::knobCompact(a, t, cv, WmSvfLfo, x + 138, y + 94, 26, "LFO amount", 80, colLfo, false, !on, fmtBip255);
    duskx::knobCompact(a, t, cv, WmSvfKb, x + 224, y + 94, 26, "Key track", 80, colFlt, false, !on, duskx::fmtPct01);
  }

  // ---- envelopes (x 568..928, y 346..558)
  {
    const float x = 568, y = 346;
    dusk::card(cv, x, y, 360, 212);
    dusk::cardStripe(cv, x, y, 360, cols[0]);
    dusk::cardTitle(cv, x + 10, y + 10, "Envelopes", true, false);
    {
      auto [e0, e1] = dusk::well(cv, x + 10, y + 32, 340, 62);
      envDisplay(cv, st, e0, e1, cols[0], colFlt);
    }
    duskx::knobCompact(a, t, cv, WmAmpA, x + 42, y + 100, 24, "Attack", 64, cols[0], false, false, fmtCube8);
    duskx::knobCompact(a, t, cv, WmAmpD, x + 110, y + 100, 24, "Decay", 64, cols[0], false, false, fmtSq8);
    duskx::knobCompact(a, t, cv, WmAmpS, x + 178, y + 100, 24, "Sustain", 64, cols[0], false, false, duskx::fmtPct01);
    duskx::knobCompact(a, t, cv, WmAmpR, x + 246, y + 100, 24, "Release", 64, cols[0], false, false, fmtSq8);
    duskx::knobCompact(a, t, cv, WmVcaVel, x + 314, y + 100, 24, "Velocity", 64, cols[0], false, false, duskx::fmtPct01);
    duskx::knobCompact(a, t, cv, WmSvfA, x + 42, y + 154, 24, "F attack", 64, colFlt, false, false, fmtCube8);
    duskx::knobCompact(a, t, cv, WmSvfD, x + 110, y + 154, 24, "F decay", 64, colFlt, false, false, fmtSq8);
    duskx::knobCompact(a, t, cv, WmSvfS, x + 178, y + 154, 24, "F sustain", 64, colFlt, false, false, duskx::fmtPct01);
    duskx::knobCompact(a, t, cv, WmSvfR, x + 246, y + 154, 24, "F release", 64, colFlt, false, false, fmtSq8);
  }

  // ---- LFO (y 566..640)
  {
    const float x = 12, y = 566;
    const bool on = bv(st, WmLfoOn);
    dusk::card(cv, x, y, 916, 74);
    dusk::cardStripe(cv, x, y, 916, colLfo);
    duskx::powerTitleToggle(a, t, cv, WmLfoOn, x + 10, y + 12, 62, 22, "LFO", colLfo);
    static const int kLfoGlyphs[4] = {3, 6, 1, 7};  // square, ramp, triangle, random
    duskx::glyphSwitch(a, t, cv, WmLfoShape, x + 80, y + 12, 170, 24, kLfoGlyphs, 4, colLfo);
    {
      auto [l0, l1] = dusk::well(cv, x + 260, y + 10, 300, 54);
      lfoDisplay(cv, st, l0, l1, colLfo);
    }
    const auto fmtRate = [sr](double v) {
      char b[24];
      std::snprintf(b, sizeof b, "%.2f Hz", lfoHz(v, sr));
      return std::string(b);
    };
    duskx::knobCompact(a, t, cv, WmLfoRate, x + 610, y + 9, 24, "Rate", 80, colLfo, true, !on, fmtRate);
    duskx::knobCompact(a, t, cv, WmLfoDelay, x + 696, y + 9, 24, "Fade in", 80, colLfo, false, !on, [](double v) { return fmtMs(8.0 * v); });
    duskx::toggleTone(a, t, cv, WmRetrig, x + 760, y + 12, 146, 24, "Retrigger per note", true, colLfo, 9.6f);
  }

  // ---- audition keyboard (y 648..718)
  dusk::card(cv, 12, 648, 916, 72);
  duskx::auditionKeys(a, t, cv, 20, 654, 900, 60, 36, 29);

  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::synths
