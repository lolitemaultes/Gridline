// Gridline — "plasma" pack: where the editor's moving dots sit on the graphs they ride (K-538),
// kept free of ImGui so tests check that a dot is on its line.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include "plasma.h"  // envTime, parameter indices

namespace gl::packs::plasma::graph {

// The Synth page's envelope tile: a picture of the shape, not to time scale (picture units for the
// attack, decay and release, a fixed hold for the sustain, the sustain level 0..1).
struct MiniEnv {
  float a = 0, d = 0, hold = 0, r = 0, s = 0;
};
// The tile's decay and release bow.
inline float miniEnvBow(float u) { return (1.f - std::exp(-u * 4.f)) / (1.f - std::exp(-4.f)); }
// The level the tile draws (0 floor .. 1 top) at picture time t.
inline float miniEnvLevel(const MiniEnv& m, float t) {
  if (t <= m.a) return m.a > 0 ? std::clamp(t / m.a, 0.f, 1.f) : 1.f;
  t -= m.a;
  if (t <= m.d) return 1.f - (1.f - m.s) * miniEnvBow(m.d > 0 ? t / m.d : 1.f);
  t -= m.d;
  if (t <= m.hold) return m.s;
  t -= m.hold;
  return m.s * (1.f - miniEnvBow(m.r > 0 ? std::clamp(t / m.r, 0.f, 1.f) : 1.f));
}
struct Dot {
  float t = 0, level = 0;  // picture time, drawn level
};
// The dot for the engine's stage (1 attack, 2 hold, 3 decay, 4 sustain, 5 release, 6 delay), the
// seconds spent in it, the envelope's level, and the stage lengths in seconds.
inline Dot miniEnvDot(const MiniEnv& m, int stage, double secs, float level, double A, double H, double D, double R) {
  (void)level, (void)H;  // the dot follows the picture, not the engine's level (the picture's bows are its own)
  auto progress = [&](double len) { return len > 1e-6 ? static_cast<float>(std::clamp(secs / len, 0.0, 1.0)) : 1.f; };
  Dot d;
  switch (stage) {
    case 6: d.t = 0; break;                                                         // delay: at the start
    case 1: d.t = m.a * progress(A); break;                                         // attack
    case 2: d.t = m.a; break;                                                       // hold: at the top
    case 3: d.t = m.a + m.d * progress(D); break;                                   // decay
    case 5: d.t = m.a + m.d + m.hold + m.r * progress(R); break;                    // release
    default: d.t = m.a + m.d + m.hold * 0.5f; break;                                // sustain
  }
  d.level = miniEnvLevel(m, d.t);
  return d;
}

// An envelope stage's length in seconds from its knob v (0..1), as the engine plays it: Sync to tempo
// reads the knob's seconds as beats, or (imported law) one of 49 beat divisions; `beat` is one beat in
// seconds, `scale` the envelope time scale.
inline constexpr double kSyncBeats[49] = {
    1.0 / 512.0, 1.0 / 384.0, 3.0 / 1024.0, 1.0 / 256.0, 1.0 / 192.0, 3.0 / 512.0, 1.0 / 128.0, 1.0 / 96.0,  3.0 / 256.0,
    1.0 / 64.0,  1.0 / 48.0,  3.0 / 128.0,  1.0 / 32.0,  1.0 / 24.0,  3.0 / 64.0,  1.0 / 16.0,  1.0 / 12.0,  3.0 / 32.0,
    1.0 / 8.0,   1.0 / 6.0,   3.0 / 16.0,   1.0 / 4.0,   1.0 / 3.0,   3.0 / 8.0,   1.0 / 2.0,   2.0 / 3.0,   3.0 / 4.0,
    1.0,         4.0 / 3.0,   1.5,          2.0,         8.0 / 3.0,   3.0,         4.0,         16.0 / 3.0,  6.0,
    8.0,         32.0 / 3.0,  12.0,         16.0,        64.0 / 3.0,  24.0,        32.0,        128.0 / 3.0, 48.0,
    64.0,        256.0 / 3.0, 96.0,         128.0};  // imported beat-sync law: straight, triplet and dotted divisions
inline double envStageSeconds(double v, bool bpm, bool law, double beat, double scale) {
  double s = envTime(v);
  if (bpm) {
    if (law) {
      if (v <= 1e-4) {
        s = 0.0;
      } else {
        // K-398: the 49-step grid spans indices 2..48 over v in (0, 1] (verified v=0.45..0.99)
        const int idx = std::clamp(static_cast<int>(std::lround(2.0 + 46.0 * v)), 0, 48);
        s = kSyncBeats[idx] * beat;
      }
    } else {
      s = s * 2.0 * beat;  // knob seconds read as beats
    }
  }
  return std::max(0.0, s * scale);
}

// The knob value (0..1) for a stage `sec` seconds long: the inverse of envStageSeconds (the graph's handle
// drags). The imported sync law has steps: the nearest division.
inline double envStageKnob(double sec, bool bpm, bool law, double beat, double scale) {
  double s = std::max(0.0, sec) / std::max(1e-9, scale);
  if (!bpm) return envTimeInv(s);
  beat = std::max(1e-9, beat);
  if (!law) return envTimeInv(s / (2.0 * beat));
  const double b = s / beat;
  if (b < kSyncBeats[2] * 0.5) return 0.0;
  int best = 2;
  for (int i = 3; i < 49; ++i)
    if (std::fabs(std::log(b / kSyncBeats[i])) < std::fabs(std::log(b / kSyncBeats[best]))) best = i;
  return best == 2 ? 0.25 / 46.0 : (best - 2) / 46.0;  // the first division sits just above the knob's zero
}

// ---- the Envelopes page's graph (seconds across) ----
// Stage curve constant from a curve knob (0..100, 50 = straight); `steep`: the imported law (tail T_EnvLaw).
// Plasma's own law is k = 8 c (c = -1..1); the imported one (J-203m): q = curve / 100,
// s = 4 q^3 (q <= 0.5) or 1 - 4 (1 - q)^3, k = 2 ln(s / (1 - s)). Shared by the engine and the graph.
inline double stageK(double curve, bool steep) {
  const double c = (curve - 50) / 50.0;
  if (!steep) return c * 8.0;
  const double q = std::clamp(curve / 100.0, 0.0, 1.0);
  if (std::fabs(q - 0.5) < 2e-6) return 0;
  const double s = std::clamp(q <= 0.5 ? 4.0 * q * q * q : 1.0 - 4.0 * (1.0 - q) * (1.0 - q) * (1.0 - q), 1e-12, 1.0 - 2e-12);
  return 2.0 * std::log(s / (1.0 - s));
}
// A stage's shape at progress f (0..1) for curve constant k (the engine's exponential stage).
inline double stageShape(double f, double k) {
  f = std::clamp(f, 0.0, 1.0);
  if (std::fabs(k) < 1e-4) return f;
  return (1.0 - std::exp(-k * f)) / (1.0 - std::exp(-k));
}
// The drawn envelope: stage lengths (s), sustain, start and end levels, the three curve knobs and the law.
struct EnvLine {
  double A = 0, H = 0, D = 0, R = 0, S = 1, L0 = 0, L1 = 0, cA = 50, cD = 50, cR = 50;
  bool steep = false;
  bool bpm = false;              // times in beats (E_Bpm); `steep` also picks the imported sync grid
  double beat = 0.5, scale = 1;  // one beat in seconds, the envelope time scale (for the handles: envStageKnob)
};
// The curve constant the engine uses for a curve knob under the line's law.
inline double envK(const EnvLine& e, double curve) { return stageK(curve, e.steep); }
// The level drawn at t seconds.
inline double envLineLevel(const EnvLine& e, double t) {
  if (t <= e.A) return e.L0 + (1 - e.L0) * stageShape(e.A > 0 ? t / e.A : 1, envK(e, e.cA));
  t -= e.A;
  if (t <= e.H) return 1;
  t -= e.H;
  if (t <= e.D) return 1 + (e.S - 1) * stageShape(e.D > 0 ? t / e.D : 1, envK(e, e.cD));
  t -= e.D;
  return e.S + (e.L1 - e.S) * stageShape(e.R > 0 ? std::min(1.0, t / e.R) : 1, envK(e, e.cR));
}
struct EnvDot {
  double t = 0, level = 0;  // seconds across the graph, drawn level
};
// The dot for the engine's stage (1 attack, 2 hold, 3 decay, 4 sustain, 5 release), its seconds in the
// stage, its progress through it (0..1) and its level. The dot goes where the line is at the engine's
// progress through the stage (the stage's own length on the line, whatever the seconds: a stage the
// modulation retimes), on the line: an early release falls from wherever the note was, the line from the sustain.
inline EnvDot envLineDot(const EnvLine& e, int stage, double secs, double progress, double level) {
  (void)secs, (void)level;
  const double p = std::clamp(progress, 0.0, 1.0);
  EnvDot d;
  switch (stage) {
    case 1: d.t = e.A * p; break;
    case 2: d.t = e.A + e.H * p; break;
    case 3: d.t = e.A + e.H + e.D * p; break;
    case 4: d.t = e.A + e.H + e.D; break;
    default: d.t = e.A + e.H + e.D + e.R * p; break;
  }
  d.level = envLineLevel(e, d.t);
  return d;
}

// The Envelopes page's line for envelope `e` from the plugin's parameters (and the song tempo).
inline EnvLine envLineFor(const std::vector<float>& params, int e, double tempo) {
  auto v = [&](int k) { return k >= 0 && static_cast<size_t>(k) < params.size() ? static_cast<double>(params[static_cast<size_t>(k)]) : 0.0; };
  EnvLine l;
  l.steep = v(tailP(T_EnvLaw)) >= 0.5;
  l.bpm = v(envP(e, E_Bpm)) >= 0.5;
  l.beat = 60.0 / (tempo > 1 ? tempo : 120.0);  // as the engine reads the song tempo
  l.scale = v(G_EnvScale);
  auto sec = [&](int k) { return envStageSeconds(v(envP(e, k)), l.bpm, l.steep, l.beat, l.scale); };
  l.A = sec(E_Attack), l.H = sec(E_Hold), l.D = sec(E_Decay), l.R = sec(E_Release);
  l.S = levelGain(v(envP(e, E_Sustain))), l.L0 = v(envP(e, E_Start)), l.L1 = v(envP(e, E_End));
  l.cA = v(envP(e, E_CurveA)), l.cD = v(envP(e, E_CurveD)), l.cR = v(envP(e, E_CurveR));
  return l;
}

}  // namespace gl::packs::plasma::graph
