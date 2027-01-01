// Gridline — "synths" pack, J-33 group "pocket": Pocket Synth editor (gl.pocketsynth), 1080 × 348 design.
//   title band;
//   row 1 (one height, switches on two shared rows, knobs on one shared baseline): voice (mode, wheel
//     target, transpose, slide, wheel amount), oscillator (kind, osc mod, noise), filter (cutoff, peak,
//     key tracking, velocity, envelope amount over its attack, decay, sustain, release), LFO (shape,
//     target, rate, amount);
//   row 2: amp (its envelope drawn by the engine's one-pole law, attack, decay, sustain, release) and the
//     four effects in their order in the engine (drive, delay, chorus, phaser), each with its switch.
// The parameters are the reference's 0..1 positions; the switches read them as the engine does
// (int(n x) for the selectors, "not zero" for the effect switches) and the read-outs use the laws in
// pocket_dsp.cpp.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include "b16_ui.h"
#include "pocket.h"

namespace gl::packs::synths {

using namespace pocket;

namespace {

constexpr float kW = 1080.0f, kH = 348.0f;
constexpr const char* kType = "gl.pocketsynth";

double pv(const PluginState& st, int k) {
  audit::stateRead(k);
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? std::clamp(static_cast<double>(st.params[static_cast<size_t>(k)]), 0.0, 1.0) : 0.0;
}

double f4(double v) {
  const double f = 0.95 * v + 0.05;
  return f * f * f * f;
}
// Per-sample one-pole coefficient (at the reference's 44.1 kHz) to its time constant in seconds.
double tauOf(double c) { return 1.0 / std::max(1e-12, c) / 44100.0; }
double attackTau(double x) { return x < 0.001 ? 0.0 : tauOf(4e-7 / f4(x)); }
double decayTau(double x) { return x < 0.001 ? 0.0 : tauOf(4e-6 / f4(x)); }
double releaseTau(double x) {
  const double f = 0.95 * x + 0.05, f2 = 0.95 * f + 0.05;
  return tauOf(4e-5 / (f2 * f2 * f2 * f2));
}

std::string readout(int p, double x) {
  char b[48];
  static const char* rates[12] = {"1/4", "3/8", "1/2", "3/4", "1 beat", "2 beats", "1 bar", "2 bars", "4 bars", "16 bars", "32 bars", "64 bars"};
  switch (p) {
    case PkTranspose: std::snprintf(b, sizeof b, "%+d st", static_cast<int>(24 * x - 12)); return b;
    case PkLfoRate:
    case PkPhaserRate: return rates[std::min(11, static_cast<int>(11 * x))];
    case PkDelayTime: return std::array<const char*, 4>{"1/4", "2/4", "3/4", "4/4"}[static_cast<size_t>(std::min(3, static_cast<int>(3 * x)))];
    case PkFltAmount:
    case PkLfoAmount: std::snprintf(b, sizeof b, "%+.0f%%", 200 * x - 100); return b;
    case PkCutoff: {
      const double hz = std::exp2(4 + 10.3 * x);
      if (hz < 1000) std::snprintf(b, sizeof b, "%.0f Hz", hz);
      else std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
      return b;
    }
    case PkAmpA:
    case PkFltA: return b16::secs(attackTau(x));
    case PkAmpD:
    case PkFltD:
    case PkFltR: return b16::secs(decayTau(x));
    case PkAmpR: return b16::secs(releaseTau(x));
    default: std::snprintf(b, sizeof b, "%.0f%%", 100 * x); return b;
  }
}

// The envelope as the engine runs it: one-poles chasing 4 (attack), the sustain (decay) and 0 (release),
// clipped at 1; the key let go at 60 % of the span.
void envStrip(const dusk::Canvas& cv, const PluginState& st, int a0, ImVec2 p0, ImVec2 p1, ImU32 col, bool ampRelease) {
  const auto& C = cv.c;
  const double ta = attackTau(pv(st, a0)), td = decayTau(pv(st, a0 + 1)), s = pv(st, a0 + 2);
  const double tr = ampRelease ? releaseTau(pv(st, a0 + 3)) : decayTau(pv(st, a0 + 3));
  // Attack to the top: 4 (1 - e^(-t / ta)) = 1 at t = ta ln(4/3).
  const double tTop = ta * std::log(4.0 / 3.0);
  const double held = std::max(tTop + 3.0 * td, 0.05), span = std::max(0.08, held + 3.0 * tr) * 1.0;
  const float padX = cv.d(5.0f), padY = cv.d(4.0f);
  const float x0 = p0.x + padX, x1 = p1.x - padX, y0 = p0.y + padY, y1 = p1.y - padY;
  constexpr int N = 120;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double t = span * i / N;
    double v;
    if (t < tTop) v = ta > 0 ? 4.0 * (1.0 - std::exp(-t / ta)) : 1.0;
    else if (t < held) v = s + (1.0 - s) * (td > 0 ? std::exp(-(t - tTop) / td) : 0.0);
    else {
      const double vh = s + (1.0 - s) * (td > 0 ? std::exp(-(held - tTop) / td) : 0.0);
      v = vh * (tr > 0 ? std::exp(-(t - held) / tr) : 0.0);
    }
    v = std::clamp(v, 0.0, 1.0);
    pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / N, y1 - static_cast<float>(v) * (y1 - y0));
  }
  const float kx = x0 + (x1 - x0) * static_cast<float>(held / span);
  dusk::dashedLine(cv.dl, ImVec2(kx, y0), ImVec2(kx, y1), C.gridSub, cv.d(2.0f), cv.d(3.0f));
  dusk::fillUnder(cv.dl, pts, N + 1, y1, col, 0.20f, 0.0f, y0);
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.5f), C.dark);
}

// cleanup-079: two cycles of the oscillator kind's wave, the engine's own reader stack (pocket::oscStack: each
// reader a saw at its frequency ratio, level and phase offset) summed and scaled to the well.
void oscPicture(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const int kind = std::min(9, static_cast<int>(9 * pv(st, PkOscKind)));
  double fr[8], off[8];
  float lv[8];
  const int n = pocket::oscStack(kind, pv(st, PkOscMod), 1.0, fr, lv, off);
  constexpr int N = 97;
  double y[N], peak = 1e-9;
  for (int i = 0; i < N; ++i) {
    const double ph = 2.0 * i / (N - 1);  // two cycles of reader 0
    double s = 0;
    for (int k = 0; k < n; ++k) {
      double q = ph * fr[k] + (off[k] >= 0 ? off[k] : 0.13 * k);  // free readers drawn at a fixed spread
      q -= std::floor(q);
      s += lv[k] * (2.0 * q - 1.0);
    }
    y[i] = s, peak = std::max(peak, std::fabs(s));
  }
  const float x0 = p0.x + cv.d(4), x1 = p1.x - cv.d(4), ym = (p0.y + p1.y) * 0.5f, ha = (p1.y - p0.y) * 0.5f - cv.d(3);
  ImVec2 pts[N];
  for (int i = 0; i < N; ++i) pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / (N - 1), ym - static_cast<float>(y[i] / peak) * ha);
  cv.dl->PushClipRect(p0, p1, true);
  dusk::glowPoly(cv.dl, pts, N, col, cv.d(1.3f), cv.c.dark);
  cv.dl->PopClipRect();
}

}  // namespace

void drawPocketSynthEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID(kType);
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  const auto& C = cv.c;
  const ImU32 colVoice = theme::litRole(theme::role::kGraph), colOsc = C.hot, colFlt = theme::litRole(theme::role::kStamp),
              colLfo = theme::litRole(theme::role::kLfo[1]), colAmp = theme::litRole(theme::role::kPlay),
              colFx = theme::litRole(theme::role::kDelete);
  duskx::titleBand(a, cv, kType, 0, 0, kW);
  const auto fmt = [](int p) { return [p](double v) { return readout(p, v); }; };
  // Knob cells: n evenly spread over a card's inner width.
  auto knobs = [&](float x, float w, float y, const int* ps, const char* const* ls, int n, ImU32 col) {
    const float cell = (w - 20.0f) / static_cast<float>(n);
    for (int i = 0; i < n; ++i)
      duskx::knobCompact(a, t, cv, ps[i], x + 10.0f + cell * (static_cast<float>(i) + 0.5f), y, 30, ls[i], std::min(cell - 4.0f, 90.0f), col, false,
                         false, fmt(ps[i]));
  };

  // ---- row 1 (y 44..204): switch rows at 70 and 102, knobs at 136 (the filter's first knob row at 70)
  constexpr float r1 = 44, r1h = 160, s1 = 70, s2 = 102, k1 = 136;
  {  // voice
    const float x = 12, w = 220;
    b16::block(cv, x, r1, w, r1h, colVoice, "VOICE");
    static const char* modes[3] = {"Poly", "Mono", "Lead"};
    b16::posSeg(a, t, cv, PkVoiceMode, x + 10, s1, w - 20, 24, modes, 3, colVoice);
    static const char* wheel[2] = {"Wheel > cutoff", "Wheel > LFO"};
    b16::posSeg(a, t, cv, PkWheelDest, x + 10, s2, w - 20, 24, wheel, 2, colVoice);
    static const int ps[3] = {PkTranspose, PkSlide, PkWheelAmount};
    static const char* ls[3] = {"Transpose", "Slide", "Wheel amt"};
    knobs(x, w, k1, ps, ls, 3, colVoice);
  }
  {  // oscillator
    const float x = 240, w = 180;
    b16::block(cv, x, r1, w, r1h, colOsc, "OSCILLATOR");
    static const char* kinds[10] = {"Saw", "Saw + saw", "Pulse", "Saw + square", "Square + square", "Supersaw", "Bell",
                                    "Hollow saw", "Spread octave", "Spread fifth"};
    // cleanup-079: the kind on the first switch line and its readers' wave on the second (the lines of the voice
    // and LFO cards beside it), where a caption and an empty band stood
    b16::posCombo(a, t, cv, PkOscKind, x + 10, s1, w - 20, 24, kinds, 10, 10.0f);
    {
      auto [w0, w1] = dusk::well(cv, x + 10, s2, w - 20, 24);
      oscPicture(cv, st, w0, w1, colOsc);
    }
    static const int ps[2] = {PkOscMod, PkNoise};
    static const char* ls[2] = {"Osc mod", "Noise"};
    knobs(x, w, k1, ps, ls, 2, colOsc);
  }
  {  // filter
    const float x = 428, w = 392;
    char hz[24];
    std::snprintf(hz, sizeof hz, "%s, 24 dB", readout(PkCutoff, pv(st, PkCutoff)).c_str());
    b16::block(cv, x, r1, w, r1h, colFlt, "FILTER", hz, colFlt);
    static const int pa[5] = {PkCutoff, PkPeak, PkKeyTrack, PkVelTrack, PkFltAmount};
    static const char* la[5] = {"Cutoff", "Peak", "Key track", "Velocity", "Env amt"};
    knobs(x, w, s1, pa, la, 5, colFlt);
    static const int pb[4] = {PkFltA, PkFltD, PkFltS, PkFltR};
    static const char* lb[4] = {"Attack", "Decay", "Sustain", "Release"};
    // The envelope knobs on the first four cells of the same five-cell grid; the fifth draws the envelope.
    const float cell = (w - 20.0f) / 5.0f;
    for (int i = 0; i < 4; ++i)
      duskx::knobCompact(a, t, cv, pb[i], x + 10.0f + cell * (static_cast<float>(i) + 0.5f), k1, 30, lb[i], cell - 4.0f, colFlt, false, false, fmt(pb[i]));
    auto [e0, e1] = dusk::well(cv, x + 10.0f + cell * 4.0f + 4.0f, k1, cell - 8.0f, 54);
    envStrip(cv, st, PkFltA, e0, e1, colFlt, false);
  }
  {  // LFO
    const float x = 828, w = 240;
    b16::block(cv, x, r1, w, r1h, colLfo, "LFO", "tempo locked");
    static const char* shapes[3] = {"Sine", "Saw", "Square"};
    b16::posSeg(a, t, cv, PkLfoShape, x + 10, s1, w - 20, 24, shapes, 3, colLfo);
    static const char* dests[3] = {"Cutoff", "Pitch", "Osc mod"};
    b16::posSeg(a, t, cv, PkLfoDest, x + 10, s2, w - 20, 24, dests, 3, colLfo);
    static const int ps[2] = {PkLfoRate, PkLfoAmount};
    static const char* ls[2] = {"Rate", "Amount"};
    knobs(x, w, k1, ps, ls, 2, colLfo);
  }

  // ---- row 2 (y 212..336): a switch (or the envelope) at 238, knobs at 272
  constexpr float r2 = 212, r2h = 124, s3 = 238, k2 = 272;
  {  // amp
    const float x = 12, w = 220;
    b16::block(cv, x, r2, w, r2h, colAmp, "AMP");
    auto [e0, e1] = dusk::well(cv, x + 10, s3, w - 20, 24);
    envStrip(cv, st, PkAmpA, e0, e1, colAmp, true);
    static const int ps[5] = {PkAmpA, PkAmpD, PkAmpS, PkAmpR, PkLevel};  // K-481: Level, the output level
    static const char* ls[5] = {"Attack", "Decay", "Sustain", "Release", "Level"};
    knobs(x, w, k2, ps, ls, 5, colAmp);
  }
  struct Fx {
    const char* title;
    int on;
    float x, w;
    int n;
    int ps[5];
    const char* ls[5];
  };
  static const Fx fx[4] = {
      {"DRIVE", PkDist, 240, 120, 2, {PkDrive, PkDecimate}, {"Drive", "Crush"}},
      {"DELAY", PkDelay, 368, 220, 4, {PkDelayTime, PkDelayFeedback, PkDelayFilter, PkDelayMix}, {"Time", "Feedback", "Tone", "Mix"}},
      {"CHORUS", PkChorus, 596, 170, 3, {PkChorusRate, PkChorusDepth, PkChorusMix}, {"Rate", "Depth", "Mix"}},
      {"PHASER", PkPhaser, 774, 294, 5, {PkPhaserRate, PkPhaserWidth, PkPhaserFeedback, PkPhaserFreq, PkPhaserMix},
       {"Rate", "Width", "Feedback", "Centre", "Mix"}},
  };
  for (const Fx& f : fx) {
    const bool on = pv(st, f.on) != 0.0;
    b16::block(cv, f.x, r2, f.w, r2h, on ? colFx : 0, f.title, on ? "on" : "off", on ? colFx : C.textDim);
    b16::posToggle(a, t, cv, f.on, f.x + 10, s3, f.w - 20, 24, "On", colFx, b16::On::NonZero);
    const float cell = (f.w - 20.0f) / static_cast<float>(f.n);
    for (int i = 0; i < f.n; ++i)
      duskx::knobCompact(a, t, cv, f.ps[i], f.x + 10.0f + cell * (static_cast<float>(i) + 0.5f), k2, 30, f.ls[i], cell - 4.0f, colFx, false, !on,
                         fmt(f.ps[i]));
  }

  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::synths
