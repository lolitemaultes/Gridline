// Gridline - Autox clicks and vocal fry (K-466 round 4).
//
// Sung phrases from a source-filter voice (a glottal pulse train through three formant resonators,
// with consonants, jitter and shimmer, a rough voice, a strong second harmonic, vocal fry below the
// voice range), run through every engine, and two measurements as the vocal bench of rounds 2 and 3
// makes them:
//   soft clicks    2 ms windows where the output's second-difference energy is more than 10 x the
//                  input's at the same time (the latency taken off) and 10 x its own neighbours',
//                  with the output audible (the bench's "clicks" since round 1)
//   strict clicks  the same at 100 x (20 dB) both ways
// and the detector's wrong frames (more than 10.5 semitones from the truth) on notes inside the voice
// range, including fry that dips to its bottom.
//
// AUTOX_BENCH=1 prints the full table (every clip, engine and setting, with tuning accuracy and CPU).
// AUTOX_BENCH_CLIPS=<folder of .wav> adds real recordings to it (soft and strict clicks and CPU per engine,
// no truth there; plus soft_tol12, a diagnostic: the same soft count against the loudest input within
// 12 ms, which leaves out glottal pulses the Live read head carries part of a period late). The clips are
// never part of the repository (VocalSet clips: analysis/autox-vocals, see SOURCES.md there).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Effects.h"
#include "../../src/packs/autox/autox.h"
#include "../../src/packs/autox/autox_core.h"
#include "../Check.h"

using namespace gl;
namespace ax = gl::packs::autox;
namespace core = gl::packs::autox::core;

namespace {

constexpr double kPi = 3.14159265358979323846;
double midiHz(double m) { return 440.0 * std::exp2((m - 69.0) / 12.0); }
double hzMidi(double hz) { return 69.0 + 12.0 * std::log2(hz / 440.0); }

struct Audio {
  double sr = 48000;
  std::vector<float> x;
  std::vector<float> f0;  // the true pitch per sample (Hz), 0 where unvoiced (synthetic clips only)
};

// ------------------------------------------------------------------ the voice
struct Formants {
  double F[3], B[3];
};
const Formants kVa{{730, 1090, 2440}, {90, 110, 160}};
const Formants kVo{{450, 800, 2830}, {70, 80, 120}};
const Formants kVu{{320, 800, 2240}, {60, 80, 120}};
const Formants kVi{{280, 2250, 2900}, {60, 100, 150}};
const Formants kVe{{530, 1840, 2480}, {70, 100, 150}};
const Formants kVm{{250, 1200, 2300}, {80, 300, 300}};  // a nasal (weak upper formants)

// One syllable: optional consonant, then a vowel on a note.
struct Syl {
  char cons;      // 0 none, 'k' 't' 'p' unvoiced stops, 's' sibilant, 'r' tap, 'm' 'n' nasal, 'b' 'd' voiced stop, 'h' breath
  Formants v;
  double midi, len;  // seconds including the consonant
};
struct Singer {
  double jitter = 0.004, shimmer = 0.03, breath = 0.01, alternate = 0;  // alternate: every other period louder (roughness)
  double oq = 0.6;           // open quotient
  double driftCt = 8;        // slow pitch drift (straight tone)
  double vibCt = 0, vibHz = 5.5;
  double scoop = 0.05;       // glide into each note (s)
  double fundDb = 0;         // the fundamental raised / cut (a strong second harmonic when negative)
  uint32_t seed = 1;
};
// Fry: a stretch where the voice drops into widely spaced, irregular pulses (period `fryHz`, jitter, every
// other pulse doubled) and climbs back out.
struct Fry {
  double t0 = -1, t1 = -1, hz = 55, jitter = 0.08;
  double r = 0.35, a2 = 0.5;  // a second, weaker pulse r of the way into each period (double-pulsed fry), a2 its level
  double hzEnd = 0;           // > 0: the fry's rate glides to this by t1
};

double rnd(uint32_t& s) {
  s = s * 1664525u + 1013904223u;
  return static_cast<double>(s >> 8) / 8388608.0 - 1.0;  // -1..1
}

struct Reso {  // two-pole resonator, unit gain at DC
  double a1 = 0, a2 = 0, g = 1, y1 = 0, y2 = 0;
  void set(double f, double bw, double sr) {
    const double r = std::exp(-kPi * bw / sr), c = 2 * r * std::cos(2 * kPi * f / sr);
    a1 = c, a2 = -r * r, g = 1 - c + r * r;
  }
  double run(double x) {
    const double y = g * x + a1 * y1 + a2 * y2;
    y2 = y1, y1 = y;
    return y;
  }
};

Audio sing(const std::vector<Syl>& syl, const Singer& sg, const Fry& fry = {}, double sr = 48000) {
  double total = 0.15;
  for (const Syl& s : syl) total += s.len;
  total += 0.2;
  Audio a;
  a.sr = sr;
  a.x.assign(static_cast<size_t>(total * sr), 0.f);
  a.f0.assign(a.x.size(), 0.f);
  uint32_t rs = sg.seed * 2654435761u + 17u;
  Reso f[3];
  Reso low;  // the fundamental's extra level (a strong second harmonic when cut): a low shelf by a resonator
  double ph = 1.0, periodMul = 1, ampMul = 1, prevFlow = 0, lpN = 0, lpF = 0;
  int cyc = 0;
  bool dbl = false;
  double fryPos = 0, fryT = 1, fryA = 1, fryPrev = 0;
  double driftA = rnd(rs) * 6.28, driftB = rnd(rs) * 6.28;
  for (size_t i = 0; i < a.x.size(); ++i) {
    const double t = static_cast<double>(i) / sr;
    // which syllable
    double ts = 0.15;
    size_t k = 0;
    while (k + 1 < syl.size() && t >= ts + syl[k].len) ts += syl[k].len, ++k;
    const Syl& s = syl[k];
    const double since = t - ts, end = 0.15 + total - 0.35;
    const bool before = t < 0.15, after = t >= end;
    // consonant shape: (voice gain, noise gain, noise colour 0 low .. 1 high)
    double vg = 1, ng = 0, hi = 0.5;
    const double cl = 0.07;  // consonant length
    if (!before && !after && s.cons && since < cl) {
      const double u = since / cl;
      switch (s.cons) {
        case 'k': case 't': case 'p': vg = u < 0.7 ? 0 : (u - 0.7) / 0.3, ng = (u > 0.55 && u < 0.75) ? 0.5 : 0, hi = s.cons == 'p' ? 0.3 : 0.75; break;
        case 's': vg = u < 0.85 ? 0 : (u - 0.85) / 0.15, ng = u < 0.9 ? 0.35 : 0, hi = 1.0; break;
        case 'h': vg = u * u, ng = 0.25 * (1 - u), hi = 0.4; break;
        case 'r': vg = u > 0.3 && u < 0.6 ? 0.25 : 1; break;
        case 'b': case 'd': vg = u < 0.6 ? 0.12 : 1, ng = (u > 0.55 && u < 0.65) ? 0.2 : 0; break;
        case 'm': case 'n': vg = 0.6; break;
        default: break;
      }
    }
    if (before || after) vg = 0;
    // envelope edges of the phrase
    vg *= std::clamp((t - 0.15) / 0.03, 0.0, 1.0) * std::clamp((end - t) / 0.05, 0.0, 1.0);
    // pitch: scoop from the previous note, drift, vibrato
    double m = s.midi;
    if (k > 0 && since < sg.scoop) m = syl[k - 1].midi + (s.midi - syl[k - 1].midi) * (0.5 - 0.5 * std::cos(kPi * since / sg.scoop));
    m += sg.driftCt / 100.0 * (0.6 * std::sin(2 * kPi * 0.7 * t + driftA) + 0.4 * std::sin(2 * kPi * 1.9 * t + driftB));
    m += sg.vibCt / 100.0 * std::sin(2 * kPi * sg.vibHz * t) * std::clamp(since / 0.3, 0.0, 1.0);
    const double hz = midiHz(m), oq = sg.oq, jit = sg.jitter, alt = sg.alternate;
    const bool inFry = t >= fry.t0 && t < fry.t1;
    double fryMix = 0;
    if (inFry) fryMix = std::clamp(std::min(t - fry.t0, fry.t1 - t) / 0.06, 0.0, 1.0);
    // glottal flow (Rosenberg), its derivative excites the tract
    ph += hz * periodMul / sr;
    if (ph >= 1.0) {
      ph -= std::floor(ph);
      ++cyc;
      periodMul = 1.0 + jit * rnd(rs);
      ampMul = 1.0 + sg.shimmer * rnd(rs);
      dbl = !dbl;
    }
    const double tp = 0.6 * oq, tn = 0.4 * oq;
    double flow = 0;
    if (ph < tp) flow = 0.5 * (1 - std::cos(kPi * ph / tp));
    else if (ph < tp + tn) flow = std::cos(0.5 * kPi * (ph - tp) / tn);
    double ex = (flow - prevFlow) * sr / std::max(60.0, hz) * 0.02;
    prevFlow = flow;
    ex *= ampMul * (1.0 + (dbl ? alt : -alt));
    double truth = hz * periodMul;
    // fry: short pulses (a 4 ms open phase) at a low, irregular rate, each period with a weaker second pulse
    if (inFry || fryPos > 0) {
      const double fr = fry.hzEnd > 0 ? fry.hz * std::pow(fry.hzEnd / fry.hz, std::clamp((t - fry.t0) / (fry.t1 - fry.t0), 0.0, 1.0)) : fry.hz;
      if (fryPos <= 0 || fryPos >= fryT) {
        fryPos = 0;
        fryT = sr / fr * (1.0 + fry.jitter * rnd(rs));
        fryA = 1.0 + 0.2 * rnd(rs);
      }
      const double lo = 0.004 * sr;
      auto pulse = [&](double u) {
        u /= lo;
        if (u < 0 || u >= 1) return 0.0;
        return u < 0.6 ? 0.5 * (1 - std::cos(kPi * u / 0.6)) : std::cos(0.5 * kPi * (u - 0.6) / 0.4);
      };
      const double fl = fryA * (pulse(fryPos) + fry.a2 * pulse(fryPos - fry.r * fryT));
      const double exF = (fl - fryPrev) * sr / 150.0 * 0.02 * 1.5;
      fryPrev = fl;
      ex = ex * (1 - fryMix) + exF * fryMix;
      fryPos += 1;
      if (!inFry) fryPos = 0;
      if (fryMix >= 0.95) truth = fr;  // (the rate the pulses keep on average: one period jitters by a semitone or two)
      else if (fryMix > 0.05) truth = 0;  // (the change between the two: not scored)
    }
    a.f0[i] = static_cast<float>(vg > 0.05 ? truth : 0.0);
    // noise: aspiration with the voice, and the consonant's own
    const double n = rnd(rs);
    lpN += (n - lpN) * 0.35;
    lpF += (n - lpF) * (0.05 + 0.9 * hi);
    const double hpF = n - lpF;
    if (i % 32 == 0) {
      const Formants& fv = s.cons == 'm' || s.cons == 'n' ? (since < cl ? kVm : s.v) : s.v;
      for (int q = 0; q < 3; ++q) f[q].set(fv.F[q], fv.B[q], sr);
      low.set(std::max(40.0, hz), std::max(20.0, 0.6 * hz), sr);
    }
    double v = ex * vg + sg.breath * lpN * vg;
    double y = v;
    for (auto& r : f) y = r.run(y);
    // the fundamental's level: add (or take away) a band around it
    const double lf = low.run(y);
    y += (std::pow(10.0, sg.fundDb / 20.0) - 1.0) * lf;
    y += ng * (hi > 0.6 ? hpF : lpF) * 0.5;
    a.x[i] = static_cast<float>(0.25 * y);
  }
  // normalise to a peak of 0.5
  float pk = 1e-9f;
  for (float v : a.x) pk = std::max(pk, std::fabs(v));
  for (float& v : a.x) v *= 0.5f / pk;
  return a;
}

// ------------------------------------------------------------------ measurements
// tolMs > 0 (a diagnostic, not the bench's definition): the input side is the loudest input window within
// tolMs either side, so a glottal pulse the Live head has carried a part of a period later is not counted.
int clickCount(const std::vector<float>& in, const std::vector<float>& out, double sr, int lat, double factor, double tolMs = 0) {
  const int W = static_cast<int>(sr * 0.002);
  std::vector<double> eo, ei;
  for (size_t s = static_cast<size_t>(W + lat + 2); s + static_cast<size_t>(W) < out.size(); s += static_cast<size_t>(W)) {
    double a = 0, b = 0;
    for (int k = 0; k < W; ++k) {
      const size_t i = s + static_cast<size_t>(k);
      const double d2o = out[i] - 2 * out[i - 1] + out[i - 2];
      const size_t j = i - static_cast<size_t>(lat);
      const double d2i = in[j] - 2 * in[j - 1] + in[j - 2];
      a += d2o * d2o, b += d2i * d2i;
    }
    eo.push_back(a / W + 1e-14), ei.push_back(b / W + 1e-14);
  }
  if (tolMs > 0) {
    const int n = static_cast<int>(tolMs / 2.0);
    std::vector<double> m(ei.size(), 0.0);
    for (size_t k = 0; k < ei.size(); ++k)
      for (int q = -n; q <= n; ++q) {
        const long j = static_cast<long>(k) + q;
        if (j >= 0 && j < static_cast<long>(ei.size())) m[k] = std::max(m[k], ei[static_cast<size_t>(j)]);
      }
    ei = m;
  }
  int c = 0;
  for (size_t k = 3; k + 3 < eo.size(); ++k) {
    const double nb = (eo[k - 3] + eo[k - 2] + eo[k + 2] + eo[k + 3]) / 4;
    if (eo[k] > factor * ei[k] && eo[k] > factor * nb && eo[k] > 1e-8) {
      ++c;
      if (std::getenv("AUTOX_BENCH_WHERE") && tolMs <= 0) std::printf("#   click at %.3f s (%.1f dB over the input, %.1f dB over its neighbours, level %.1f dB)\n", static_cast<double>(k * static_cast<size_t>(W) + static_cast<size_t>(W + 2)) / sr, 10 * std::log10(eo[k] / ei[k]), 10 * std::log10(eo[k] / nb), 10 * std::log10(eo[k]));
    }
  }
  return c;
}

// The detector exactly as Autox runs it.
struct DetTrack {
  std::vector<double> t, hz;
};
DetTrack detect(const Audio& a, int voice) {
  static core::Processor p;
  p.configure(a.sr, ax::kVoiceLo[voice], ax::kVoiceHi[voice], ax::EnLive);
  core::Detector d = p.detector();
  d.setTracking(0.5);
  DetTrack r;
  for (size_t i = 0; i < a.x.size(); ++i)
    if (d.push(a.x[i])) {
      r.t.push_back(static_cast<double>(i) / a.sr - (d.window() + (d.voiced() ? d.period() : 0)) * 0.5 / a.sr);
      r.hz.push_back(d.voiced() ? d.hz() : 0.0);
    }
  return r;
}
// Wrong frames: every 5 ms where the truth is voiced, steady (no note change within 15 ms) and inside
// the voice range (down to a semitone under its bottom, up to 1.3 x its top); wrong when the detector
// is voiced and more than 10.5 semitones away.
struct Wrong {
  int frames = 0, voiced = 0, wrong = 0, below = 0, belowWrong = 0;
  double pct() const { return voiced ? 100.0 * wrong / voiced : 0.0; }
};
Wrong wrongFrames(const Audio& a, const DetTrack& d, int voice) {
  Wrong w;
  const double lo = hzMidi(ax::kVoiceLo[voice]) - 1.0, hi = hzMidi(ax::kVoiceHi[voice] * 1.3);
  auto truthAt = [&](double t) {
    const long i = static_cast<long>(t * a.sr);
    if (i < 0 || i >= static_cast<long>(a.f0.size())) return 0.0;
    return static_cast<double>(a.f0[static_cast<size_t>(i)]);
  };
  size_t j = 0;
  for (double t = 0.05; t < static_cast<double>(a.x.size()) / a.sr - 0.05; t += 0.005) {
    const double f = truthAt(t), f0 = truthAt(t - 0.015), f1 = truthAt(t + 0.015);
    if (f <= 0 || f0 <= 0 || f1 <= 0) continue;
    const double m = hzMidi(f);
    if (std::fabs(hzMidi(f0) - hzMidi(f1)) > 1.5) continue;
    while (j + 1 < d.t.size() && d.t[j + 1] <= t) ++j;
    if (d.t.empty() || d.t[j] > t) continue;
    const bool in = m >= lo && m <= hi;
    if (!in) {
      ++w.below;
      if (d.hz[j] > 0 && std::fabs(hzMidi(d.hz[j]) - m) > 10.5 && hzMidi(d.hz[j]) < hi) ++w.belowWrong;  // (counted apart)
      continue;
    }
    ++w.frames;
    if (d.hz[j] <= 0) continue;
    ++w.voiced;
    if (std::fabs(hzMidi(d.hz[j]) - m) > 10.5) {
      ++w.wrong;
      if (std::getenv("AUTOX_BENCH_WHERE")) std::printf("#   wrong frame %.3f s: truth %.2f, detector %.2f\n", t, m, hzMidi(d.hz[j]));
    }
  }
  return w;
}

// Tuning accuracy of the output (hard tune): the share of steady truth frames whose output pitch, read
// by a plain autocorrelation over 30 ms at the truth's period (+-40 ct), sits within 10 ct of a semitone.
double within10(const Audio& in, const std::vector<float>& out, int lat) {
  int n = 0, ok = 0;
  const int W = static_cast<int>(0.03 * in.sr);
  for (double t = 0.2; t < static_cast<double>(in.x.size()) / in.sr - 0.1; t += 0.01) {
    const long i = static_cast<long>(t * in.sr);
    const double f = in.f0[static_cast<size_t>(i)];
    if (f <= 0 || in.f0[static_cast<size_t>(i - W)] <= 0 || in.f0[static_cast<size_t>(i + W)] <= 0) continue;
    const double target = midiHz(std::round(hzMidi(f)));
    const long s0 = i + lat - W / 2;
    if (s0 < 0 || s0 + W + static_cast<long>(in.sr / 40) >= static_cast<long>(out.size())) continue;
    double best = -2, bp = 0;
    for (double ct = -60; ct <= 60; ct += 2) {
      const double p = in.sr / (target * std::exp2(ct / 1200.0));
      const int ip = static_cast<int>(p);
      const double fr = p - ip;
      double s = 0, e1 = 0, e2 = 0;
      for (int q = 0; q < W; ++q) {
        const double x = out[static_cast<size_t>(s0 + q)];
        const double y = out[static_cast<size_t>(s0 + q + ip)] * (1 - fr) + out[static_cast<size_t>(s0 + q + ip + 1)] * fr;
        s += x * y, e1 += x * x, e2 += y * y;
      }
      const double c = s / std::sqrt(e1 * e2 + 1e-20);
      if (c > best) best = c, bp = ct;
    }
    if (best < 0.6) continue;
    ++n;
    if (std::fabs(bp) <= 10) ++ok;
  }
  return n ? 100.0 * ok / n : -1;
}

struct Run {
  std::vector<float> L;
  int latency = 0;
  double cpu = 0;  // % of real time
};
Run runFx(const PluginState& st, const Audio& a, int block = 256) {
  Run r;
  auto fx = createEffect(st.type);
  ProcessContext ctx;
  ctx.sampleRate = a.sr;
  fx->prepareHost(st, a.sr);
  std::vector<float> L = a.x, R = a.x;
  const int n = static_cast<int>(L.size());
  const auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < n; i += block) fx->process(st, ctx, L.data() + i, R.data() + i, std::min(block, n - i));
  const auto t1 = std::chrono::steady_clock::now();
  r.cpu = 100.0 * std::chrono::duration<double>(t1 - t0).count() / (n / a.sr);
  r.latency = fx->latencyFor(st, a.sr);
  r.L = std::move(L);
  return r;
}
PluginState stateOf(std::initializer_list<std::pair<int, double>> v) {
  PluginState s = defaultPluginState(ax::kType);
  for (const auto& [k, x] : v) s.params[static_cast<size_t>(k)] = static_cast<float>(x);
  return s;
}

// ------------------------------------------------------------------ the clips
struct VClip {
  std::string name;
  Audio a;
  int voice;
  bool heldOut;
};
std::vector<Syl> caro(double base, const Formants* vowels, int nv) {
  // a slow Italian-style phrase: consonant, vowel, note (a straight tone, legato)
  const char cons[] = {'k', 'r', 'm', 0, 'b', 'n', 'k', 'r', 'd', 'm', 0, 'l', 'm', 'n'};
  const double steps[] = {0, 2, 3, 2, 0, -2, -3, -2, 0, 3, 5, 3, 2, 0};
  const double lens[] = {0.35, 0.3, 0.45, 0.3, 0.8, 0.3, 0.35, 0.3, 0.45, 0.3, 0.5, 0.3, 0.4, 0.9};
  std::vector<Syl> s;
  for (int k = 0; k < 14; ++k) s.push_back({cons[k] == 'l' ? 'r' : cons[k], vowels[k % nv], base + steps[k], lens[k]});
  return s;
}
std::vector<Syl> scale(double base, const Formants& v, char cons, double len) {
  const double steps[] = {0, 2, 4, 5, 7, 5, 4, 2, 0};
  std::vector<Syl> s;
  for (double st : steps) s.push_back({cons, v, base + st, len});
  return s;
}

// rep > 0: the same clips with other seeds (another take of each), for runs that average over takes.
std::vector<VClip> clips(int rep = 0) {
  std::vector<VClip> c;
  const Formants caroV[] = {kVa, kVo, kVi, kVo, kVe, kVa, kVi, kVo};
  const Formants roundV[] = {kVo, kVu, kVo, kVa};
  // development set
  {
    Singer s;
    s.seed = 1 + 100u * static_cast<uint32_t>(rep);
    c.push_back({"m_caro_straight", sing(caro(50, caroV, 8), s), ax::VcLowMale, false});
  }
  {
    Singer s;
    s.seed = 2 + 100u * static_cast<uint32_t>(rep), s.fundDb = -12, s.jitter = 0.008;
    c.push_back({"m_caro_round_weakfund", sing(caro(48, roundV, 4), s), ax::VcLowMale, false});
  }
  {
    Singer s;
    s.seed = 3 + 100u * static_cast<uint32_t>(rep), s.alternate = 0.12, s.jitter = 0.01, s.shimmer = 0.08;
    c.push_back({"m_caro_rough", sing(caro(47, caroV, 8), s), ax::VcLowMale, false});
  }
  {
    Singer s;
    s.seed = 4 + 100u * static_cast<uint32_t>(rep), s.vibCt = 45;
    c.push_back({"f_caro_vibrato", sing(caro(62, caroV, 8), s), ax::VcAltoTenor, false});
  }
  {
    Singer s;
    s.seed = 5 + 100u * static_cast<uint32_t>(rep);
    Fry fr;
    fr.t0 = 0.4, fr.t1 = 1.4, fr.hz = 58, fr.hzEnd = 74;
    c.push_back({"m_scale_fry_u", sing(scale(45, kVu, 0, 0.45), s, fr), ax::VcLowMale, false});
  }
  {
    Singer s;
    s.seed = 7 + 100u * static_cast<uint32_t>(rep);
    Fry fr;
    fr.t0 = 1.6, fr.t1 = 2.9, fr.hz = 70, fr.hzEnd = 62, fr.jitter = 0.15, fr.r = 0.3, fr.a2 = 0.7;
    c.push_back({"m_scale_fry_a", sing(scale(43, kVa, 0, 0.5), s, fr), ax::VcLowMale, false});
  }
  {
    Singer s;
    s.seed = 8 + 100u * static_cast<uint32_t>(rep);
    Fry fr;
    fr.t0 = 0.3, fr.t1 = 2.6, fr.hz = 57, fr.hzEnd = 68, fr.jitter = 0.1, fr.r = 0.35, fr.a2 = 0.5;
    c.push_back({"m_fry_bottom", sing(scale(40, kVu, 0, 0.35), s, fr), ax::VcLowMale, false});
  }
  {
    Singer s;
    s.seed = 6 + 100u * static_cast<uint32_t>(rep);
    c.push_back({"m_scale_consonants", sing(scale(48, kVa, 't', 0.3), s), ax::VcLowMale, false});
  }
  // held out (other seeds, singers and phrases; never used to choose a setting)
  {
    Singer s;
    s.seed = 11 + 100u * static_cast<uint32_t>(rep), s.jitter = 0.006, s.fundDb = -6;
    c.push_back({"h_m_caro_straight", sing(caro(52, caroV, 8), s), ax::VcLowMale, true});
  }
  {
    Singer s;
    s.seed = 12 + 100u * static_cast<uint32_t>(rep), s.alternate = 0.08, s.oq = 0.45;
    c.push_back({"h_m_scale_rough_o", sing(scale(46, kVo, 'k', 0.35), s), ax::VcLowMale, true});
  }
  {
    Singer s;
    s.seed = 13 + 100u * static_cast<uint32_t>(rep);
    Fry fr;
    fr.t0 = 2.2, fr.t1 = 3.2, fr.hz = 64, fr.hzEnd = 76, fr.jitter = 0.12, fr.r = 0.4, fr.a2 = 0.4;
    c.push_back({"h_m_caro_fry_end", sing(caro(49, roundV, 4), s, fr), ax::VcLowMale, true});
  }
  {
    Singer s;
    s.seed = 14 + 100u * static_cast<uint32_t>(rep), s.vibCt = 30, s.fundDb = 4;
    c.push_back({"h_f_scale_s", sing(scale(64, kVe, 's', 0.32), s), ax::VcAltoTenor, true});
  }
  if (rep > 0)
    for (VClip& v : c) v.name += "~" + std::to_string(rep);
  return c;
}

struct Setting {
  const char* name;
  int engine;
  bool natural;
};
const Setting kSettings[] = {{"live/hard", ax::EnLive, false},   {"live/natural", ax::EnLive, true},       {"studio/hard", ax::EnStudio, false},
                             {"studio/natural", ax::EnStudio, true}, {"livehq/hard", ax::EnLiveHq, false}};

struct Totals {
  int soft = 0, strict = 0;
};


// A small WAV reader (PCM 16/24/32, float 32), channels averaged (real recordings only).
bool readWavMono(const std::string& p, Audio& a) {
  FILE* f = std::fopen(p.c_str(), "rb");
  if (!f) return false;
  std::vector<unsigned char> d;
  unsigned char buf[65536];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) d.insert(d.end(), buf, buf + n);
  std::fclose(f);
  if (d.size() < 44 || std::memcmp(d.data(), "RIFF", 4) || std::memcmp(d.data() + 8, "WAVE", 4)) return false;
  size_t pos = 12;
  int ch = 1, bits = 16, fmt = 1;
  while (pos + 8 <= d.size()) {
    const uint32_t sz = d[pos + 4] | d[pos + 5] << 8 | d[pos + 6] << 16 | static_cast<uint32_t>(d[pos + 7]) << 24;
    if (!std::memcmp(d.data() + pos, "fmt ", 4)) {
      fmt = d[pos + 8] | d[pos + 9] << 8;
      ch = std::max(1, d[pos + 10] | d[pos + 11] << 8);
      a.sr = d[pos + 12] | d[pos + 13] << 8 | d[pos + 14] << 16 | d[pos + 15] << 24;
      bits = d[pos + 22] | d[pos + 23] << 8;
    } else if (!std::memcmp(d.data() + pos, "data", 4)) {
      const size_t bps = static_cast<size_t>(bits / 8), frames = std::min<size_t>(sz, d.size() - pos - 8) / (bps * static_cast<size_t>(ch));
      a.x.resize(frames);
      for (size_t i = 0; i < frames; ++i) {
        double v = 0;
        for (int c = 0; c < ch; ++c) {
          const unsigned char* q = d.data() + pos + 8 + (i * static_cast<size_t>(ch) + static_cast<size_t>(c)) * bps;
          if (bits == 16) v += static_cast<int16_t>(q[0] | q[1] << 8) / 32768.0;
          else if (bits == 24) v += static_cast<int32_t>(static_cast<uint32_t>(q[0]) << 8 | static_cast<uint32_t>(q[1]) << 16 | static_cast<uint32_t>(q[2]) << 24) / 2147483648.0;
          else if (bits == 32 && fmt == 3) {
            float fv;
            std::memcpy(&fv, q, 4);
            v += fv;
          } else if (bits == 32) v += static_cast<int32_t>(q[0] | q[1] << 8 | q[2] << 16 | static_cast<uint32_t>(q[3]) << 24) / 2147483648.0;
        }
        a.x[i] = static_cast<float>(v / ch);
      }
      return true;
    }
    pos += 8 + sz + (sz & 1);
  }
  return false;
}

PluginState settingState(const Setting& s, int voice) {
  return s.natural ? stateOf({{ax::AxSpeed, 40}, {ax::AxHumanize, 0.4}, {ax::AxEngine, s.engine}, {ax::AxVoice, voice}})
                   : stateOf({{ax::AxSpeed, 1}, {ax::AxEngine, s.engine}, {ax::AxVoice, voice}});
}

}  // namespace

int main() {
  const bool bench = std::getenv("AUTOX_BENCH") != nullptr;
  Totals dev[5], held[5];
  Wrong fryDev, fryHeld;
  double wrongAll = 0;
  int wrongN = 0;
  std::vector<VClip> all;
  const int takes = std::getenv("AUTOX_BENCH_TAKES") ? std::max(1, std::atoi(std::getenv("AUTOX_BENCH_TAKES"))) : 1;
  for (int rep = 0; rep < takes; ++rep)
    for (VClip& v : clips(rep)) all.push_back(std::move(v));
  const bool filtered = std::getenv("AUTOX_BENCH_ONLY") || std::getenv("AUTOX_BENCH_SET") || takes > 1;
  int strictNonFry = 0, strictLive = 0, roughHq = 0;
  for (VClip& c : all) {
    if (const char* only = std::getenv("AUTOX_BENCH_ONLY"))
      if (c.name.find(only) == std::string::npos) continue;
    const bool fry = c.name.find("fry") != std::string::npos;
    const DetTrack d = detect(c.a, c.voice);
    const Wrong w = wrongFrames(c.a, d, c.voice);
    if (bench)
      std::printf("%s detector frames=%d voiced=%.1f wrong=%.2f below=%d below_wrong=%d\n", c.name.c_str(), w.frames,
                  w.frames ? 100.0 * w.voiced / w.frames : 0.0, w.pct(), w.below, w.belowWrong);
    if (fry) {
      Wrong& f = c.heldOut ? fryHeld : fryDev;
      f.frames += w.frames, f.voiced += w.voiced, f.wrong += w.wrong;
      // (per clip, not asserted: m_fry_bottom, fry that sinks under the range, reads 4 % wrong; the real
      //  VocalSet fry clips are the measure, see AUTOX_OCTAVE_CLIPS in test_autox_octave)
    }
    wrongAll += w.wrong, wrongN += w.voiced;
    for (int k = 0; k < 5; ++k) {
      const Setting& s = kSettings[k];
      if (const char* only = std::getenv("AUTOX_BENCH_SET"))
        if (std::strcmp(only, s.name) != 0) continue;
      const Run r = runFx(settingState(s, c.voice), c.a);
      const int soft = clickCount(c.a.x, r.L, c.a.sr, r.latency, 10), strict = clickCount(c.a.x, r.L, c.a.sr, r.latency, 100);  // (synthetic: exact)
      Totals& t = c.heldOut ? held[k] : dev[k];
      t.soft += soft, t.strict += strict;
      if (!fry) (s.engine == ax::EnLive ? strictLive : strictNonFry) += strict;
      if (c.name.find("rough") != std::string::npos && s.engine == ax::EnLiveHq) roughHq += soft;
      if (bench)
        std::printf("%s %s soft=%d strict=%d in10=%.1f cpu=%.2f%%\n", c.name.c_str(), s.name, soft, strict, s.natural ? -1.0 : within10(c.a, r.L, r.latency), r.cpu);
    }
  }
  for (int k = 0; k < 5; ++k)
    std::printf("# %-15s soft clicks dev %3d held-out %3d   strict dev %d held-out %d\n", kSettings[k].name, dev[k].soft, held[k].soft, dev[k].strict, held[k].strict);
  std::printf("# fry: wrong frames dev %.2f %% (%d of %d), held-out %.2f %% (%d of %d); all clips %.2f %%\n", fryDev.pct(), fryDev.wrong, fryDev.voiced,
              fryHeld.pct(), fryHeld.wrong, fryHeld.voiced, wrongN ? 100.0 * wrongAll / wrongN : 0.0);
  if (!filtered) {
    expect(fryDev.pct() < 1.0 && fryHeld.pct() < 1.0, "vocal fry: under 1 % wrong frames on the development and held-out clips");
    expect(strictNonFry == 0, "Studio and Live HQ: no strict clicks on sung phrases");
    // Live: one strict click on one phrase (m_caro_round_weakfund, hard tune) that the build before
    // round 4 makes as well; it is held at that and not let grow.
    std::printf("# Live: %d strict clicks on sung phrases\n", strictLive);
    expect(strictLive <= 1, "Live: no more strict clicks on sung phrases than before round 4");
    // Live HQ on a rough voice read at twice its period (two periods per mark) clicked at every period (K-466 round 4).
    std::printf("# rough voices, Live HQ: %d soft clicks\n", roughHq);
    expect(roughHq <= 4, "Live HQ: a rough voice read at twice its period does not click");
  }

  // ---- real recordings (optional): clicks and CPU per engine (no truth there)
  if (const char* dir = std::getenv("AUTOX_BENCH_CLIPS")) {
    std::vector<std::string> names;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
      const std::string n = e.path().filename().string();
      if (n.size() > 4 && n.compare(n.size() - 4, 4, ".wav") == 0) names.push_back(n);
    }
    std::sort(names.begin(), names.end());
    for (const std::string& n : names) {
      Audio a;
      if (!readWavMono(std::string(dir) + "/" + n, a)) continue;
      const int voice = n[0] == 'm' ? ax::VcLowMale : ax::VcAltoTenor;  // (VocalSet names: m male, f female)
      for (const Setting& s : kSettings) {
        if (const char* only = std::getenv("AUTOX_BENCH_SET"))
          if (std::strcmp(only, s.name) != 0) continue;
        const Run r = runFx(settingState(s, voice), a);
        // round 5: on real voices the strict count compares with the loudest input within 4 ms (the singer's own
        // clicks, carried a few ms off by Live's read head, are not Autox's), the soft count within 2 ms (a shifted
        // voice's pulses land up to a period off the input's); soft_raw and strict_raw are the counts of before
        std::printf("clip %s %s soft=%d strict=%d cpu=%.2f%% soft_tol12=%d strict_raw=%d soft_raw=%d\n", n.c_str(), s.name,
                    clickCount(a.x, r.L, a.sr, r.latency, 10, 2), clickCount(a.x, r.L, a.sr, r.latency, 100, 4), r.cpu,
                    clickCount(a.x, r.L, a.sr, r.latency, 10, 12), clickCount(a.x, r.L, a.sr, r.latency, 100), clickCount(a.x, r.L, a.sr, r.latency, 10));
      }
    }
  } else {
    std::printf("# real voices: skipped (set AUTOX_BENCH_CLIPS to a folder of .wav files)\n");
  }
  return finish();
}
