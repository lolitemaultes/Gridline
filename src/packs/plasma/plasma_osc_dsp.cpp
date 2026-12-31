// Gridline — "plasma" pack: the oscillators of one note: wavetable (two warp
// slots: phase warps, filters, shapers, FM / PD / AM / RM from the other
// sources), sample, multisample, granular and spectral (STFT resynthesis with
// spectral warps), plus the sub and noise oscillators.
#include <algorithm>
#include <cmath>
#include <cstring>
#include "../../engine/pitch/Kernel.h"
#include "plasma_dsp.h"
#include "../../engine/SampleTap.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::plasma {

float fxDistTable(int mode, float drive, float x);  // plasma_fxdist_dsp.cpp
float fxDistFold(int mode, float drive, float x);   // the same, the folds unstepped

namespace {
// Imported law for the waveshaper warps (19..32): the distortion module's shaper with the warp
// amount as its drive, on the oscillator's full scale and without the module's output halving.
// The shaper runs at every amount, 0 included (fitted and verified against the reference's
// output on the saw at key 48: Sine Shaper at 0 lifts H1 by 1.7 dB, Tube at 100 % gives H1 +5.8,
// H3 -4.1, H5 -8.9 dB re. the clean H1).
constexpr float kWarpFull = 1.657f;
inline float warpShapeLaw(int m, float a, float x) {
  if (m == 29) {
    // Sine Shaper: a sine of the driven input, folded three times by y (2 |y| - 4) (the last fold
    // halved); g = a^2 + 0.05 (H5 of the saw within 0.2 dB at 100 %, the S-curve within 0.2 dB at 0)
    const float g = a * a + 0.05f;
    float y = -0.9671f * g * std::sin(x * (0.5f + 14.45f * g));
    y *= 2.f * std::fabs(y) - 4.f;
    y *= 2.f * std::fabs(y) - 4.f;
    return y * (std::fabs(y) - 2.f);
  }
  if (m == 23 && a < 0.1f)  // Diode 2 below 10 %: the 10 % curve, 3.9 dB down at 0 (H1..H5 within 0.5 dB at 0)
    return (0.638f + 3.62f * a) * 2.f * fxDistTable(warpDistMode(m), 0.1f, x * kWarpFull) / kWarpFull;
  return 2.f * fxDistFold(warpDistMode(m), std::clamp(a, 0.f, 1.f), x * kWarpFull) / kWarpFull;
}
inline double frac(double x) { return x - std::floor(x); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float remapAt(const std::array<float, 257>& c, double x) {
  const double u = std::clamp(x, 0.0, 1.0) * 256.0;
  const int i = std::min(255, static_cast<int>(u));
  const float f = static_cast<float>(u - i);
  return c[static_cast<size_t>(i)] + (c[static_cast<size_t>(i + 1)] - c[static_cast<size_t>(i)]) * f;
}
// FM deviation of the "Imported" wavetable law at amount 1 (Hz, any pitch; J-203g, measured).
constexpr double kFmDevHz = 88200.0;
// K-398: the imported spectral oscillator fades in over its first ~50 ms the way a long, steep
// resynthesis frame (90 ms, Gaussian-shaped, 1/8 hop) builds up from silence. Fitted to the
// reference's onset at two keys (rms error 4 dB over 2..50 ms, the level noise of 1 ms windows).
// Keep Transients on skips it (those presets keep a sharp attack in the reference).
// Amplitude gain sampled every 1 ms from 0 to 110 ms; built once at load time.
struct SpecOnset {
  static constexpr int kPts = 111;
  float g[kPts];
  SpecOnset() {
    constexpr double n = 0.090, h = n / 8, sg = 0.12;
    auto e = [&](double t) {
      double s = 0;
      for (double k0 = 0; k0 <= t; k0 += h) {
        const double x = (t - k0) / n;
        if (x < 1) s += std::exp(-std::pow((x - 0.5) / sg, 2));
      }
      return s;
    };
    const double es = e(3 * n);
    for (int i = 0; i < kPts; ++i) g[i] = static_cast<float>(std::sqrt(e(i * 0.001) / es));
    g[kPts - 1] = 1.f;
  }
};
const SpecOnset kSpecOnset;
inline double bendPow(double p, double a) { return std::pow(std::clamp(p, 0.0, 1.0), 1.0 - 0.85 * a); }
inline int fmSourceOf(int m) {  // 33..69: index of the modulation source (0..5)
  if (m >= 33 && m <= 56) return (m - 33) % 6;
  if (m >= 58 && m <= 69) return (m - 58) % 6;
  return 0;
}
inline int harmLevel(double h) {  // mip level that keeps at most h harmonics
  if (h >= 1024) return 0;
  if (h < 1) return MipTable::kLevels - 1;
  const int l = static_cast<int>(std::ceil(std::log2(1024.0 / h)));
  return std::clamp(l, 0, MipTable::kLevels - 1);
}
// J-140: band-limited sample read (was Catmull-Rom: aliasing when pitched up),
// the compact shared kernel (unison voices); rate in frames per output frame.
inline float sampleAt(const float* d, int64_t n, double pos, double rate) {
  if (n <= 0) return 0;
  return pitch::read(d, n, pos, std::fabs(rate), pitch::table(pitch::Quality::Compact));
}
float window(int shape, double t, float skew, float param, bool granLaw = false) {  // t 0..1 over the grain
  if (skew != 0) {  // skew moves the peak
    const double k = std::pow(2.0, -skew * 2.0);
    t = std::pow(std::clamp(t, 0.0, 1.0), k);
  }
  t = std::clamp(t, 0.0, 1.0);
  switch (shape) {
    case 1: return static_cast<float>(1 - (2 * t - 1) * (2 * t - 1));                                  // welch
    case 2: { const double s = 0.15 + 0.35 * param, x = (t - 0.5) / s; return static_cast<float>(std::exp(-0.5 * x * x)); }
    case 3: return static_cast<float>(0.35875 - 0.48829 * std::cos(kPi2 * t) + 0.14128 * std::cos(2 * kPi2 * t) - 0.01168 * std::cos(3 * kPi2 * t));
    case 4: { const double x = (t - 0.5) * (4 + 8 * param); return static_cast<float>(std::fabs(x) < 1e-6 ? 1.0 : std::sin(3.14159265 * x) / (3.14159265 * x) * (0.5 - 0.5 * std::cos(kPi2 * t))); }
    case 5: {  // tukey
      const double a = 0.1 + 0.8 * param;
      if (t < a / 2) return static_cast<float>(0.5 - 0.5 * std::cos(kPi2 * t / a));
      if (t > 1 - a / 2) return static_cast<float>(0.5 - 0.5 * std::cos(kPi2 * (1 - t) / a));
      return 1.f;
    }
    case 6: return static_cast<float>(1 - std::fabs(2 * t - 1));
    case 7: { const double e = 0.05 + 0.4 * param; return static_cast<float>(std::min({1.0, t / e, (1 - t) / e})); }
    case 8: return static_cast<float>(std::exp(-t * (2 + 10 * param)) * std::min(1.0, t * 200) * std::min(1.0, (1.0 - t) * 40));
    case 9: return static_cast<float>(std::exp(-(1 - t) * (2 + 10 * param)) * std::min(1.0, (1 - t) * 200) * std::min(1.0, t * 40));
    default: {  // hann (K-398: imported WindowParam shapes taper from rectangular at 0 to full Hann at 1)
      const double h = 0.5 - 0.5 * std::cos(kPi2 * t);
      if (granLaw && param < 0.999f)
        return param <= 1e-4f ? 1.f : static_cast<float>(std::pow(std::max(0.0, h), static_cast<double>(param) * param));
      return static_cast<float>(h);
    }
  }
}
}  // namespace

OscVoice::OscVoice()
    : ola_(new float[2 * 2048]()), sphase_(new float[8 * 1024]()), prevMag_(new float[1024]()), work_(new cpx[2 * 2048]),
      fmRing_(new float[2048]()), smag_(new float[1024]()), sfrq_(new float[1024]()), stmp_(new float[1024]()),
      sgl_(new float[1024]()), sgr_(new float[1024]()), sdp_(new float[1024]()), sy_(new cpx[2048]),
      vitalFrame_(new float[kFrameSize + 1]()), vitalSpec_(new cpx[kFrameSize]) {}

void OscVoice::start(const OscSet& s, float phase, float randPhase, float randStart, int phaseMode, const double* memory, uint32_t seed,
                     int key, float vel) {
  rng_ = seed ? seed : 1;
  released_ = finished_ = false;
  key_ = key;
  vel_ = vel;
  lastMono_ = 0;
  vitalSpecType_ = -1;
  vitalMip_ = nullptr;
  const bool firstKAll = (phaseMode == -2);
  const double rp2 = static_cast<double>(randPhase) * static_cast<double>(randPhase);
  const double rBase = (!firstKAll && s.type == OscWavetable && s.law && !memory && randPhase > 0.f)
                           ? static_cast<double>(rngUni(rng_)) * rp2
                           : 0.0;
  for (int u = 0; u < kMaxUnison; ++u) {
    // imported law (K-398): kAll (2) decorrelates unison voices per note proportional to RandPhase
    // (when RandPhase=0 all unison voices stay phase-locked & mono; first note u==0 starts at InitialPhase
    // per J-203i/J-203m while subsequent/chord notes receive rBase and unison u>0 spreads by RandPhase);
    // kPerVoice (0) shares one phase across unison; kContiguous (1) continues saved phases from memory.
    const float rDraw = rngUni(rng_);
    if (s.law) {
      if (memory) {
        phase_[u] = memory[u];
      } else if (phaseMode == 2 || firstKAll) {
        const double spread =
            u == 0 ? 0.0 : (frac(static_cast<double>(u) * 0.6180339887498949) - 0.5) * static_cast<double>(randPhase);
        phase_[u] = frac(static_cast<double>(phase) + rBase + spread);
      } else {
        phase_[u] = frac(static_cast<double>(phase) + rBase);
      }
    } else {
      // Vital law: uniform spread +-0.5 * randPhase around the start phase
      const float rp = s.vitalRandPhase ? randPhase * (rDraw - 0.5f) : randPhase * rDraw;
      phase_[u] = (phaseMode > 0 && memory) ? memory[u] : frac(static_cast<double>(phase) + rp);
    }
    selfFb_[u] = 0;
    dirU_[u] = 1;
    // granular unison: when each stream starts its first grain (together, evenly spread, exponential, random)
    const int U = std::clamp(s.unison, 1, kMaxUnison);
    switch (s.grTrig) {
      case 0: spawnAcc_[u] = 1.0; break;
      case 1: spawnAcc_[u] = 1.0 - static_cast<double>(u) / U; break;
      case 2: spawnAcc_[u] = 1.0 - (std::exp2(static_cast<double>(u)) - 1.0) / (std::exp2(static_cast<double>(U)) - 1.0); break;
      default: spawnAcc_[u] = u == 0 ? 1.0 : rngUni(rng_); break;
    }
  }
  postZ_[0][0] = postZ_[0][1] = postZ_[1][0] = postZ_[1][1] = 0;
  for (auto& z : warpZ_) std::fill(std::begin(z), std::end(z), 0.f);
  // sample playheads
  const Sample* smp = s.src ? s.src->sample.get() : nullptr;
  zone_ = -1;
  extraZones_ = 0;
  if (s.type == OscMultisample && s.src) {
    const int v = std::clamp(static_cast<int>(vel * 127), 0, 127);
    const float rrDraw = rngUni(rng_);
    const uint32_t rrCur = rrStep_++;
    auto eligible = [&](const Zone& zn) {
      if (zn.releaseTrig) return false;
      if (zn.seqLen > 1 && static_cast<int>(rrCur % static_cast<uint32_t>(zn.seqLen)) + 1 != zn.seqPos) return false;
      if ((zn.loRand > 0.f || zn.hiRand < 1.f) && (rrDraw < zn.loRand || rrDraw >= zn.hiRand)) return false;
      return true;
    };
    auto pickZone = [&](int kk, int& bestD) {
      int best = -1;
      bestD = 1 << 30;
      for (size_t z = 0; z < s.src->zones.size(); ++z) {
        const Zone& zn = s.src->zones[z];
        if (!eligible(zn)) continue;
        const int d = (kk < zn.loKey ? zn.loKey - kk : kk > zn.hiKey ? kk - zn.hiKey : 0) * 4 +
                      (v < zn.loVel ? zn.loVel - v : v > zn.hiVel ? v - zn.hiVel : 0);
        if (d < bestD) bestD = d, best = static_cast<int>(z);
      }
      return best;
    };
    if (s.msLaw) {
      // Imported law (J-203i / K-398): zone coverage follows key + Octave*12 + Semi (excluding CoarsePit),
      // leaving unmapped drum-kit keys silent. TimbreShift (-64..+64 st) then selects a higher (negative shift
      // = darker) or lower (positive shift = brighter) zone clamped to the map's key span.
      // Simultaneous SFZ layers sharing exact (key, vel) coverage all sound together (up to 4 layers).
      const int baseK = std::clamp(s.zoneKey, 0, 127);
      int baseD = 1 << 30;
      int best = pickZone(baseK, baseD);
      int lookupK = baseK;
      if (baseD > 0) {
        best = -1;
      } else {
        const int shift = static_cast<int>(std::lround(s.timbre * 64.0));
        if (shift != 0) {
          lookupK = std::clamp(baseK - shift, 0, 127);
          int shiftedD = 0;
          best = pickZone(lookupK, shiftedD);
        }
      }
      zone_ = best;
      if (zone_ >= 0) {
        for (size_t z = static_cast<size_t>(zone_) + 1; z < s.src->zones.size() && extraZones_ < kMaxExtraZones; ++z) {
          const Zone& zn = s.src->zones[z];
          if (!eligible(zn)) continue;
          if (lookupK >= zn.loKey && lookupK <= zn.hiKey && v >= zn.loVel && v <= zn.hiVel)
            extraZone_[extraZones_++] = static_cast<int>(z);
        }
      }
    } else {
      const int k = std::clamp(key + static_cast<int>(std::lround(s.timbre * 12)), 0, 127);
      int bestD = 0;
      zone_ = pickZone(k, bestD);
    }
    if (zone_ >= 0) smp = s.src->zones[static_cast<size_t>(zone_)].s.get();
  }
  for (int ez = 0; ez < extraZones_; ++ez) {
    const Zone& zn = s.src->zones[static_cast<size_t>(extraZone_[ez])];
    const double elen = zn.s ? static_cast<double>(zn.s->frames()) : 0.0;
    for (int u = 0; u < kMaxUnison; ++u) {
      extraDir_[ez][u] = 1;
      extraPlay_[ez][u] = static_cast<double>(zn.start) + randStart * rngUni(rng_) * elen * 0.1 * (u > 0 ? 1 : 0);
    }
  }
  const double len = smp ? static_cast<double>(smp->frames()) : 0.0;
  if (tap::active() && smp && (s.type == OscSample || s.type == OscMultisample || s.type == OscGranular)) {  // J-219
    cover_.flush(coverSmp_);
    coverSmp_ = smp;
    tap::play(smp);
  }
  for (int u = 0; u < kMaxUnison; ++u) {
    double st = std::clamp(static_cast<double>(s.start), 0.0, 1.0) * len;
    if (s.type == OscSample && s.src && !s.src->slices.empty()) {
      if (s.sliceKey) {
        const int si = key_ - s.sliceRootKey;
        if (si < 0 || si >= static_cast<int>(s.src->slices.size())) {
          dirU_[u] = 0;
          finished_ = true;
        } else {
          st = s.src->slices[static_cast<size_t>(si)];
        }
      } else {
        const int si = gl::clampSafe(s.slice - 1, 0, static_cast<int>(s.src->slices.size()) - 1);
        st = s.src->slices[static_cast<size_t>(si)];
      }
    }
    if (zone_ >= 0) st = static_cast<double>(s.src->zones[static_cast<size_t>(zone_)].start);
    st += randStart * rngUni(rng_) * len * 0.1 * (u > 0 ? 1 : 0);
    // K-398: MultiSample oscillators do not use Sample/Spectral reverse or scan rate.
    const bool rev = (s.type != OscMultisample) && s.reverse;
    play_[u] = rev ? std::max(0.0, std::clamp(static_cast<double>(s.end), 0.0, 1.0) * len - 1) : st;
  }
  zeStage_ = 0, zeT_ = 0, zeLev_ = 0, zeMul_ = 1;
  for (auto& g : grains_) g.active = false;
  granDir_ = 1;
  granDone_ = false;
  granPrevPos_ = static_cast<double>(s.position);
  {
    const double lo = std::clamp(static_cast<double>(s.start), 0.0, 1.0);
    // (not std::clamp: with Start at 1 its bounds cross; this gives what it gave in release builds,
    // the end at least a hair after the start, and is defined)
    const double hi = std::max(lo + 1e-3, std::min(static_cast<double>(s.end), 1.0));
    // K-398 probe matrix: an imported scanning granular oscillator starts from START whatever its stored
    // position (the reference renders bit-identical at positions 3 / 37 / 51 / 72); the position only
    // places the head in manual position mode
    const double gpos = s.granLaw && !s.manualPos ? 0.0 : static_cast<double>(s.position);
    if (s.manualPos) {
      granPos_ = gl::clampSafe(lo + gpos * (hi - lo), lo, hi);
    } else if ((s.reverse || s.scan < 0.f) && gpos <= 1e-6) {
      granPos_ = hi;
    } else {
      granPos_ = gl::clampSafe(lo + gpos * (hi - lo), lo, hi);
    }
    // K-398: imported stationary-position Free / Grains granular clouds (manualPos) pre-seed overlapping grains
    // evenly across the grain window at note-on so steady-state cloud level begins immediately rather than fading in
    // over half a grain length (scanning clouds and BPM density mode preserve natural attack from sample start).
    if (s.type == OscGranular && s.granLaw && s.manualPos && s.densMode != 1 && smp && smp->frames() > 16) {
      const double ov = static_cast<double>(s.density) * static_cast<double>(s.lengthMs) * 0.001;
      const int streams = std::clamp(s.unison, 1, kMaxUnison);
      const int preN = std::min({static_cast<int>(std::floor(ov)), std::min(64, s.maxGrains), 32});
      if (ov >= 1.5 && preN >= 2) {
        const double srcRate = smp->sampleRate;
        const int64_t nF = static_cast<int64_t>(smp->frames());
        const float ro = s.rnd[0], rd = s.rnd[1], rpi = s.rnd[2], rl = s.rnd[3], rp = s.rnd[4], rg = s.rnd[5], rw = s.rnd[6], rs = s.rnd[7];
        int slot = 0;
        for (int k = 1; k < preN && slot < 64; ++k) {
          const int u = k % streams;
          Grain& g = grains_[static_cast<size_t>(slot++)];
          const double rawPos = granPos_ + rngBi(rng_) * ro * 0.5;
          double normPos = std::clamp(rawPos, 0.0, 1.0);
          if (hi > lo + 1e-6 && (rawPos < lo || rawPos > hi)) {
            const double span = hi - lo, p2 = 2.0 * span;
            double tt = std::fmod(std::fmod(rawPos - lo, p2) + p2, p2);
            if (tt > span) tt = p2 - tt;
            normPos = lo + tt;
          }
          const double lenMs = s.lengthMs * (1.0 + rngBi(rng_) * rl * 0.9);
          g.len = std::max(16, static_cast<int>(lenMs * 0.001 * s.srv));
          const double fracT = static_cast<double>(k) / static_cast<double>(preN);
          const int doneSmp = gl::clampSafe(static_cast<int>(std::lround(g.len * fracT)), 1, g.len - 1);
          g.left = g.len - doneSmp;
          const double semis = s.pitch - 60.0 + s.det[u] + rngBi(rng_) * rpi * 12.0;
          double inc = std::exp2(semis / 12.0) * srcRate / s.srv;
          if (rngUni(rng_) < std::max(s.grReverse, rd * 0.5f)) inc = -inc;
          g.inc = inc;
          g.pos = normPos * static_cast<double>(nF - 1) + inc * static_cast<double>(doneSmp);
          const float pan = std::clamp(rngBi(rng_) * rp, -1.f, 1.f);
          const float ang = (pan * 0.5f + 0.5f) * 1.5707963f;
          g.pl = s.pl[u] * std::cos(ang) * 1.41421356f;
          g.pr = s.pr[u] * std::sin(ang) * 1.41421356f;
          g.gain = 1.f - rngUni(rng_) * rg;
          g.win = s.winShape;
          g.param = std::clamp(s.winParam + rngBi(rng_) * rw, 0.f, 1.f);
          g.skew = std::clamp(s.winSkew + rngBi(rng_) * rs, -1.f, 1.f);
          g.warp[0] = rngBi(rng_) * s.rnd[8];
          g.warp[1] = rngBi(rng_) * s.rnd[9];
          g.active = true;
        }
      }
    }
  }
  // spectral
  olaPos_ = 512;
  specDir_ = 1;
  specDone_ = false;
  {
    const double lo = std::clamp(static_cast<double>(s.start), 0.0, 1.0);
    // (not std::clamp: with Start at 1 its bounds cross; this gives what it gave in release builds,
    // the end at least a hair after the start, and is defined)
    const double hi = std::max(lo + 1e-3, std::min(static_cast<double>(s.end), 1.0));
    // K-398 probe matrix: likewise an imported scanning spectral oscillator starts from START
    const double spos = s.law && !s.manualPos ? 0.0 : static_cast<double>(s.position);
    if (s.manualPos) {
      specPos_ = std::clamp(spos, 0.0, 1.0);
    } else if ((s.reverse || s.scan < 0.f) && spos <= lo + 1e-6) {
      specPos_ = hi;
    } else {
      specPos_ = gl::clampSafe(std::max(lo, spos), lo, hi);
    }
  }
  specStarted_ = false;
  specOnT_ = 0;
  std::fill(ola_.get(), ola_.get() + 4096, 0.f);
  std::fill(prevMag_.get(), prevMag_.get() + 1024, 0.f);
  for (int i = 0; i < 8 * 1024; ++i) sphase_[static_cast<size_t>(i)] = static_cast<float>(rngUni(rng_) * kPi2) * randPhase;
  dispPos_ = s.wtPos;
}

void OscVoice::savePhases(double* out) const {
  for (int u = 0; u < kMaxUnison; ++u) out[u] = phase_[u];
}

// ------------------------------------------------------------------ Vital spectral morph (zero audio-thread alloc)
void OscVoice::updateVitalSpecFrame(const OscSet& s) {
  if (!s.mip || s.vitalSpecType <= 0) return;
  const float wt = std::clamp(s.wtPos, 0.f, 1.f);
  const float amt = std::clamp(s.vitalSpecAmt, 0.f, 1.f);
  if (vitalMip_ == s.mip && vitalSpecType_ == s.vitalSpecType && std::fabs(vitalSpecAmt_ - amt) < 1e-3f && std::fabs(vitalSpecWt_ - wt) < 1e-3f)
    return;
  vitalMip_ = s.mip;
  vitalSpecType_ = s.vitalSpecType;
  vitalSpecAmt_ = amt;
  vitalSpecWt_ = wt;

  const MipTable& t = *s.mip;
  cpx* spec = vitalSpec_.get();
  const double fpos = wt * std::max(0, t.frames - 1);
  const int f0 = gl::clampSafe(static_cast<int>(fpos), 0, t.frames - 1);
  const int f1 = std::min(t.frames - 1, f0 + 1);
  const float fr = static_cast<float>(fpos - f0);
  // Build source harmonic spectrum directly from MipTable's pre-analyzed mag/phs (avoids an extra forward FFT!)
  constexpr int H = MipTable::kHarm;
  std::fill(spec, spec + kFrameSize, cpx(0, 0));
  float* mag = smag_.get();
  float* phs = stmp_.get();
  float* outMag = sfrq_.get();
  const int maxH = std::min(H - 1, std::max(1, static_cast<int>(0.48 / std::max(1e-6, std::fabs(s.inc[0])))));
  for (int h = 1; h <= maxH; ++h) {
    const size_t q0 = static_cast<size_t>(f0) * H + static_cast<size_t>(h - 1);
    const size_t q1 = static_cast<size_t>(f1) * H + static_cast<size_t>(h - 1);
    mag[h] = t.mag[q0] + (t.mag[q1] - t.mag[q0]) * fr;
    phs[h] = t.phs[fr < 0.5f ? q0 : q1];
    outMag[h] = mag[h];
  }
  const double bi = 2.0 * static_cast<double>(amt) - 1.0;  // -1..+1 centered at 0.5
  switch (s.vitalSpecType) {
    case 1:  // Vocode / Formant Scale
    case 2: {
      const double scale = std::exp2(bi * 3.0);
      for (int h = 1; h <= maxH; ++h) {
        const double src = static_cast<double>(h) / scale;
        const int i0 = static_cast<int>(src);
        const float ff = static_cast<float>(src - i0);
        const float m0 = (i0 >= 1 && i0 <= maxH) ? mag[i0] : 0.f;
        const float m1 = (i0 + 1 >= 1 && i0 + 1 <= maxH) ? mag[i0 + 1] : 0.f;
        outMag[h] = m0 + (m1 - m0) * ff;
      }
      break;
    }
    case 3: {  // Harmonic Stretch
      const double scale = std::exp2(bi * 2.0);
      for (int h = 1; h <= maxH; ++h) outMag[h] = 0.f;
      for (int h = 1; h <= maxH; ++h) {
        const int dst = static_cast<int>(std::lround(1.0 + (h - 1) * scale));
        if (dst >= 1 && dst <= maxH) outMag[dst] += mag[h];
      }
      break;
    }
    case 4: {  // Inharmonic Stretch
      const double p = std::exp2(bi * 0.6);
      for (int h = 1; h <= maxH; ++h) outMag[h] = 0.f;
      for (int h = 1; h <= maxH; ++h) {
        const int dst = static_cast<int>(std::lround(std::pow(static_cast<double>(h), p)));
        if (dst >= 1 && dst <= maxH) outMag[dst] += mag[h];
      }
      break;
    }
    case 5: {  // Smear
      const int w = 1 + static_cast<int>(amt * 16.f);
      for (int h = 1; h <= maxH; ++h) {
        float acc = 0.f;
        int cnt = 0;
        for (int j = std::max(1, h - w); j <= std::min(maxH, h + w); ++j) acc += mag[j], ++cnt;
        outMag[h] = mag[h] + (acc / static_cast<float>(cnt) - mag[h]) * amt;
      }
      break;
    }
    case 6: {  // Random Amplitudes (deterministic per harmonic)
      for (int h = 1; h <= maxH; ++h) {
        uint32_t seed = static_cast<uint32_t>(h * 2654435761u) ^ 0x517cc1b7u;
        const float r = rngUni(seed);
        const float g = 1.f - amt + amt * (0.5f + 0.5f * std::sin(static_cast<float>(kPi2) * (r + amt * 4.f)));
        outMag[h] = mag[h] * g;
      }
      break;
    }
    case 7: {  // Low Pass
      const double cut = std::exp2(amt * 10.0);
      for (int h = 1; h <= maxH; ++h) outMag[h] = mag[h] * static_cast<float>(1.0 / (1.0 + std::pow(h / cut, 6.0)));
      break;
    }
    case 8: {  // High Pass
      const double cut = std::exp2(amt * 10.0);
      for (int h = 1; h <= maxH; ++h) outMag[h] = mag[h] * static_cast<float>(1.0 / (1.0 + std::pow(cut / h, 6.0)));
      break;
    }
    case 9: {  // Phase Disperse
      for (int h = 1; h <= maxH; ++h) phs[h] += static_cast<float>(bi * 0.08 * h * h);
      break;
    }
    case 10: {  // Shepard Tone
      for (int h = 1; h <= maxH; ++h) {
        const double w = 0.5 - 0.5 * std::cos(kPi2 * std::fmod(std::log2(static_cast<double>(h)) / 6.0 + amt, 1.0));
        outMag[h] = mag[h] * static_cast<float>(w);
      }
      break;
    }
    case 11: {  // Spectral Time Skew
      for (int h = 1; h <= maxH; ++h) phs[h] += static_cast<float>(bi * 0.5 * std::log2(static_cast<double>(h)) * kPi2);
      break;
    }
    default: break;
  }
  const float scale = static_cast<float>(kFrameSize) * 0.5f;
  for (int h = 1; h <= maxH && h < kFrameSize / 2; ++h) {
    const cpx v = std::polar(outMag[h] * scale, phs[h]);
    spec[h] = v;
    spec[kFrameSize - h] = std::conj(v);
  }
  fft2048().inverse(spec);
  float* out = vitalFrame_.get();
  for (int i = 0; i < kFrameSize; ++i) out[i] = spec[i].real();
  out[kFrameSize] = out[0];
}

// ------------------------------------------------------------------ wavetable
float OscVoice::wavetableSample(const OscSet& s, int u, double& ph, double inc, const float* fmIn) {
  const MipTable& t = *s.mip;
  // Imported law (J-203g, measured with a sine carrier at key 60): the sub modulates FM / PD 3.5 dB
  // less deeply than another oscillator does (first sidebands at FM 0.2 / PD 0.3)
  float fmv[6];
  for (int i = 0; i < 6; ++i) fmv[i] = fmIn[i];
  if (s.law) fmv[3] *= 0.668f;
  const float* fm = fmv;
  double p = ph;
  double mul = 1, incMul = 1, incAdd = 0;
  bool forwardOnly = false;  // imported FMP: the phase never steps backwards
  float gain = 1;
  bool flip = false;
  // K-427: Vital phase / frequency distortion warps
  if (s.vitalDistType > 0) {
    const double da = std::clamp(static_cast<double>(s.vitalDistAmt + s.vitalDistSpread * s.uw[u]), 0.0, 1.0);
    const double dph = std::clamp(static_cast<double>(s.vitalDistPhase), 0.0, 1.0);
    double pq = frac(p + dph - 0.5);
    switch (s.vitalDistType) {
      case 1: {  // Vital Sync (1x .. 16x)
        const double M = 1.0 + da * da * 15.0;
        p = frac(pq * M);
        mul *= M;
        break;
      }
      case 2: {  // Vital Formant (windowed hard-sync formant pitch shift)
        const double M = std::exp2(da * 4.0);  // 1x .. 16x
        gain *= static_cast<float>(0.5 - 0.5 * std::cos(kPi2 * pq));
        p = frac(pq * M);
        mul *= M;
        break;
      }
      case 3: {  // Vital Quantize
        const double steps = 2.0 + std::pow(1.0 - da, 3.0) * 126.0;
        p = std::floor(pq * steps) / steps;
        break;
      }
      case 4: {  // Vital Bend (bipolar around 0.5)
        const double b = (da - 0.5) * 2.0;
        p = vitalPowerScale(pq, b * 6.0);
        mul *= 1.0 + std::fabs(b) * 3.0;
        break;
      }
      case 5: {  // Vital Squeeze (symmetric center phase pinch/expand around 0.5)
        const double b = (da - 0.5) * 2.0;
        p = pq < 0.5 ? 0.5 * vitalPowerScale(pq * 2.0, b * 6.0) : 0.5 + 0.5 * (1.0 - vitalPowerScale((1.0 - pq) * 2.0, b * 6.0));
        mul *= 1.0 + std::fabs(b) * 3.0;
        break;
      }
      case 6: {  // Vital Pulse Width
        const double w = std::clamp(1.0 - da * 0.96, 0.04, 1.0);
        if (pq >= w) gain = 0.f, p = 0.0;
        else p = pq / w;
        mul *= 1.0 / w;
        break;
      }
      case 7: case 8: case 9: case 10: {  // Vital FM from Osc 1/2/3/Sample
        const int src = s.vitalDistType == 10 ? 2 : (s.vitalDistType - 7) % 2;  // fm[0..1] = other oscs, fm[2] = noise/sample
        const double k = da * da * 2.0;
        p = frac(p + k * fm[src]);
        mul *= 1.0 + kPi2 * k;
        break;
      }
      default: break;
    }
  }
  const int modes[2] = {s.vitalDistType > 0 ? 0 : s.w1, s.vitalSpecType > 0 ? 0 : s.w2};
  float amt[2] = {s.a1 + s.uniW1 * s.uw[u] * 0.5f, s.a2 + s.uniW2 * s.uw[u] * 0.5f};
  const float var[2] = {s.v1, s.v2};
  for (int k = 0; k < 2; ++k) {
    amt[k] = std::clamp(amt[k], 0.f, 1.f);
    const int m = modes[k];
    const float a = amt[k];
    // Imported law: the bipolar warps (bend +/-, asym +/-, even/odd) are neutral at 0.5, not at 0
    const bool bip = s.law && (m == 4 || m == 8 || m == 16);
    if (m <= 0 || (a <= 1e-6f && !bip)) continue;
    if (s.law && m >= 2 && m <= 8 && m != 5) {
      // J-203g, read from single cycles of the source's saw at key 24 (phase recovered from the ramp)
      // and checked on harmonic levels: bend maps u = 2p - 1 to u (1 - x) / ((1 + x) - 2 x |u|) and asym
      // moves the half-cycle point to (1 + x) / 2, x = 0.8 b; b = -a (+), a (-), 2a - 1 (+/-)
      const bool bend = m <= 4;
      const int dir = bend ? m - 2 : m - 6;  // 0 +, 1 -, 2 +/-
      const double b = dir == 0 ? -a : dir == 1 ? a : 2.0 * a - 1.0, x = 0.8 * b;
      if (bend) {
        const double uu = 2.0 * p - 1.0, au = std::fabs(uu);
        const double w = au * (1.0 - x) / std::max(1e-9, (1.0 + x) - 2.0 * x * au);
        p = 0.5 + 0.5 * (uu < 0 ? -w : w);
      } else {
        const double bp = 0.5 * (1.0 + x);
        p = p < bp ? 0.5 * p / bp : 0.5 + 0.5 * (p - bp) / std::max(1e-9, 1.0 - bp);
      }
      // the source keeps the upper harmonics of steep bends (measured to H12 at a = 1): band-limit
      // for at most twice the rate
      mul *= std::min(2.0, (1.0 + std::fabs(x)) / (1.0 - std::fabs(x)));
      continue;
    }
    switch (m) {
      case 1: {  // sync (Imported law, J-203g: ratio 1 + 15 a^3, fitted on saw harmonics at a = 0.3 .. 0.95)
        const double M = 1.0 + (s.law ? static_cast<double>(a) * a * a : static_cast<double>(a) * a) * 15.0;
        if (var[k] > 0) gain *= static_cast<float>(1.0 - var[k] * std::pow(p, 3.0));
        p = frac(p * M);
        mul *= M;
        break;
      }
      case 2: p = bendPow(p, a); mul *= 1 + a * 3; break;
      case 3: p = 1.0 - bendPow(1.0 - p, a); mul *= 1 + a * 3; break;
      case 4: p = p < 0.5 ? 0.5 * bendPow(p * 2, a) : 1.0 - 0.5 * bendPow(2 - p * 2, a); mul *= 1 + a * 3; break;
      case 5: {  // PWM: the cycle squeezes into a shorter part, the rest is held at zero
        const double w = 1.0 - a * 0.98, off = var[k] * (1 - w);
        const double q = p - off;
        if (q < 0 || q >= w) {
          gain = 0;
          p = 0;
        } else {
          p = q / w;
        }
        mul *= 1.0 / w;
        break;
      }
      case 6: if (p < 0.5) p = 0.5 * bendPow(p * 2, a); mul *= 1 + a * 2; break;
      case 7: if (p >= 0.5) p = 0.5 + 0.5 * (1.0 - bendPow(2 - p * 2, a)); mul *= 1 + a * 2; break;
      case 8: p = p < 0.5 ? 0.5 * bendPow(p * 2, a) : 0.5 + 0.5 * (1.0 - bendPow(2 - p * 2, a)); mul *= 1 + a * 2; break;
      case 9: {
        // Imported law (J-203g / K-398, measured on the saw at 0.1 .. 0.9): the flipped span opens from the cycle's
        // start over the first half of the knob ([0, 2a)), then its start runs to the end over the second ([2a - 1, 1))
        if (s.law) flip = a <= 0.5f ? p < 2.0 * a : p >= 2.0 * a - 1.0;
        else flip = p >= 1.0 - a;
        break;
      }
      case 10:
        if (s.law) {
          // Imported law (J-203i, read from single cycles of the source's saw at key 24 and fitted on
          // H1..H8 within 0.3 dB at 0.25 / 0.5 / 1.0): the cycle reads the whole table backward, then
          // forward again; the half-cycle around the table's middle takes a share s = 0.05 + 0.9 a of
          // the time (0.5: a plain palindrome, 0: mostly the first half of the table, mirrored)
          const double sh = 0.05 + 0.9 * static_cast<double>(a), lo = 1.0 - sh;
          double t = frac(p + 0.5);
          if (t >= 0.5) t = 1.0 - t;
          const double q = t < lo * 0.5 ? 0.5 - t / lo : 1.0 - (t - lo * 0.5) / sh;
          p = frac(q + 0.5);
          mul *= std::min(8.0, 1.0 / std::min(sh, lo));
          break;
        }
        p = p + ((p < 0.5 ? p * 2 : 2 - p * 2) - p) * a;
        mul *= 1 + a;
        break;
      case 11: if (s.src) p = frac(p + (remapAt(s.src->remap[0], p) - p) * a); mul *= 1 + a * 2; break;
      case 12:
        if (s.src) {
          const double q = p < 0.5 ? 0.5 * remapAt(s.src->remap[1], p * 2) : 1.0 - 0.5 * remapAt(s.src->remap[1], 2 - p * 2);
          p = frac(p + (q - p) * a);
        }
        mul *= 1 + a * 2;
        break;
      case 14:
        if (s.src) p = frac(p + (frac(remapAt(s.src->remap[3], p) * (1.0 + a * 7.0)) - p) * std::min(1.f, a * 8.f));
        mul *= 1 + a * 7;
        break;
      case 15: {
        if (s.law) {
          // Imported law (J-203i, read from single cycles of the source's saw at key 24 (plateau lengths and levels at
          // 0.5 .. 0.8): N = 2 + 1219 (1 - a)^5.16 steps, not whole (36 at 0.5, 12 at 0.6, 4.5 at 0.7,
          // 2.3 at 0.8), rounded from the table start, so the last step of the cycle is a partial one
          const double steps = 2.0 + 1219.0 * std::pow(1.0 - static_cast<double>(a), 5.16);
          p = frac(std::round(p * steps) / steps);
          break;
        }
        const double steps = 2.0 + std::pow(1.0 - a, 3.0) * 1000.0;
        p = std::floor(p * steps) / steps;
        break;
      }
      default:
        if (s.law && m >= 33 && m <= 50) {
          // J-203g / K-398: FM adds a deviation of 88.2 kHz * a^4 times the modulator's output.
          // Bypass when the modulator source is disabled. The carrier's mip level follows the deviation
          // but drops at most two octaves: an uncapped drop muted harmonic-rich tables under deep FM,
          // no drop at all aliased (measured 8-13 dB more off-harmonic energy at keys 96-108).
          const int fms = fmSourceOf(m);
          if (s.fmActive & (1u << fms)) {
            const double a2 = static_cast<double>(a) * a, dev = kFmDevHz * a2 * a2 / s.srv;
            // K-398 r22 (measured): FMX (modes 39..44) is exponential: the carrier moves by 88.2 kHz (e^(a^4 m) - 1) for a
            // modulator output m. Its sidebands match linear FM's, but the asymmetric swing leaves a mean frequency offset
            // that grows as a^8 (0.34 Hz at a = 0.25; nulls against the source at 0.2 / 0.25 / 0.3: -20 / -4 / -0.1 dB ->
            // -48 / -36 / -29 dB). FM (33..38), FMP (45..50) and FMX from the noise stay linear (exponential noise FMX lost
            // 0.6-1.0 on the noise-FMX presets p441 / p459 / p467).
            incAdd += m <= 44 && m >= 39 && fms != 2 ? kFmDevHz / s.srv * std::expm1(a2 * a2 * fm[fms]) : dev * fm[fms];
            // K-398 r15: FMP from an oscillator or the sub never runs the carrier backwards; where FM would take its
            // frequency below 0 the phase stands still (stft error against the source: from an oscillator at 0.3 / 0.6
            // 2.0 / 10.4 -> 0.6 / 3.3 dB, from the sub 11-22 -> 5-10 dB at 0.3-0.9). Noise and the filters keep plain FM
            // (the noise renders fit neither law throughout: better above 0.5, worse at 0.3)
            if (m >= 45 && (fms == 0 || fms == 1 || fms == 3)) forwardOnly = true;
            mul *= std::min(4.0, 1.0 + dev / std::max(1e-9, std::fabs(inc)));
          }
        } else if (s.law && m >= 51 && m <= 56) {
          // PD: phase modulation of 8 a^4 cycles (bypassed when modulator source is disabled; mip drop capped as for FM).
          const int fms = fmSourceOf(m);
          if (s.fmActive & (1u << fms)) {
            // K-398 r14: a wavetable oscillator moves the phase by 8 a^4 (1 + its output) cycles at every amount, so the
            // carrier also advances by 8 a^4 (with both oscillators in phase, nulls against the source at PD 0.3 / 0.4 / 0.5
            // went -5.9 / -2.8 / -10.6 -> -17.5 / -16.6 / -14.0 dB). Other oscillator types keep r8's 8 a^4 (2 a)^1.4 below
            // half, times their output (the 1 + output form lost 2.7 / 2.8 on presets PD'd by a multisample / spectral
            // oscillator); noise, sub and filters keep 8 a^4 times their output (1 + output put them 1-10 dB further off)
            const double a2 = static_cast<double>(a) * a;
            const bool table = fms < 2 && (s.fmTable & (1u << fms));
            const double k = 8.0 * a2 * a2 * (!table && fms < 2 && a < 0.5f ? std::pow(2.0 * a, 1.4) : 1.0);
            p = frac(p + k * (table ? 1.0 + fm[fms] : fm[fms]));
            mul *= std::min(4.0, 1.0 + kPi2 * k);
          }
        } else if (m >= 33 && m <= 38) {
          incMul *= 1.0 + a * a * 16.0 * fm[fmSourceOf(m)];
          mul *= 1 + a * a * 8;
        } else if (m >= 39 && m <= 44) {
          incMul *= std::exp2(a * 4.0 * fm[fmSourceOf(m)]);
          mul *= std::exp2(a * 2.0);
        } else if (m >= 45 && m <= 50) {
          p = frac(p + a * a * 2.0 * fm[fmSourceOf(m)]);
          mul *= 1 + a * a * 8;
        } else if (m >= 51 && m <= 56) {
          p = frac(p + a * fm[fmSourceOf(m)] * 0.5 * (0.5 - 0.5 * std::cos(kPi2 * p)));
          mul *= 1 + a * 3;
        } else if (m == 57 && s.law) {
          // Imported law (J-203i, measured on the saw at key 24: the ramp steepens by 1 / (1 - 2 k) and
          // chatters over 2 k around its jump): the phase moves by k = 0.604 a^2 times the last output
          p = frac(p + 0.604 * static_cast<double>(a) * a * selfFb_[u]);
          mul *= 1 + a * 3;
        } else if (m == 57) {
          p = frac(p + a * selfFb_[u] * 0.5);
          mul *= 1 + a * 3;
        }
        break;
    }
  }
  const int level = mipLevel(inc * mul);
  const double wt = std::clamp(static_cast<double>(s.wtPos + s.uniWt * s.uw[u] * 0.5f), 0.0, 1.0);
  double fpos = wt * (t.frames - 1);
  // imported law: a table whose file asks for blending blends its frames (see loadTableFile)
  const bool smooth = s.smooth || (s.law && t.raw && t.raw->morph);
  float dc = 0;
  if (s.law) {
    // J-203g, measured: the position (1..256) spreads the frames evenly, frame = (pos - 1) * frames / 256
    // (each frame owns an equal share of the knob, the last one holds); without frame blending the
    // frame under the position plays (no rounding to the nearer one). The frames keep their DC.
    fpos = std::min(static_cast<double>(t.frames - 1), wt * (255.0 / 256.0) * t.frames);
    if (!smooth) fpos = std::floor(fpos);
    if (!t.dc.empty()) {
      const int f0 = static_cast<int>(fpos), f1 = std::min(t.frames - 1, f0 + 1);
      dc = t.dc[static_cast<size_t>(f0)] + (t.dc[static_cast<size_t>(f1)] - t.dc[static_cast<size_t>(f0)]) * static_cast<float>(fpos - f0);
    }
  }
  float x;
  if (s.vitalSpecType > 0) {
    const float* vf = vitalFrame_.get();
    const double idx = p * kFrameSize;
    const int i0 = static_cast<int>(idx) & (kFrameSize - 1);
    const float fr = static_cast<float>(idx - std::floor(idx));
    x = vf[i0] + (vf[i0 + 1] - vf[i0]) * fr + dc;
  } else {
    x = mipRead(t, level, fpos, smooth, p, s.law) + dc;
  }
  if (s.vitalDistType >= 11 && s.vitalDistType <= 14) {  // Vital RM from Osc 1/2/3/Sample
    const float da = std::clamp(s.vitalDistAmt + s.vitalDistSpread * s.uw[u], 0.f, 1.f);
    const int src = s.vitalDistType == 14 ? 2 : (s.vitalDistType - 11) % 2;
    x *= 1.f - da + da * fm[src];
  }
  for (int k = 0; k < 2; ++k) {
    const int m = modes[k];
    const float a = amt[k];
    if (m <= 0 || (a <= 1e-6f && !(s.law && (m == 16 || (m >= 19 && m <= 32))))) continue;
    if (m >= 19 && m <= 32 && s.law) {
      x = warpShapeLaw(m, a, x);
    } else if (m == 13 && s.src) {
      x = lerpf(x, remapAt(s.src->remap[2], (x + 1) * 0.5) * 2.f - 1.f, a);
    } else if (m == 16 && s.law) {
      // Imported law (J-203g, measured on the saw): a bipolar balance around 0.5; odd harmonics
      // scale by 1 - b and even ones by 1 + b, b = 2 a - 1 (1.0: even only, 0: odd only)
      const float x2 = mipRead(t, level, fpos, smooth, frac(p + 0.5), true) + dc;
      const float even = (x + x2) * 0.5f, odd = (x - x2) * 0.5f, b = 2.f * a - 1.f;
      x = odd * (1.f - b) + even * (1.f + b);
    } else if (m == 16) {
      const float x2 = mipRead(t, level, fpos, smooth, frac(p + 0.5));
      const float even = (x + x2) * 0.5f, odd = (x - x2) * 0.5f;
      x = var[k] >= 0.5f ? x - a * odd : x - a * even;
    } else if ((m == 17 || m == 18) && s.law) {
      // Imported law (J-203g, measured on the saw at keys 48 / 60): a one-pole low / high pass at a
      // fixed frequency, 47.3 Hz * 2^(9.75 a) (92 Hz at 0.1, 256 Hz at 0.25, 1.39 kHz at 0.5, 7.5 kHz at 0.75)
      // K-398: the high pass runs on its own law, 56.9 Hz * 2^(9.15 a) (fitted on the saw's flat level at 0.5 / 0.75 / 0.9)
      const double fc = std::min(m == 17 ? 47.3 * std::exp2(9.75 * a) : 56.9 * std::exp2(9.15 * a), 0.45 * s.srv);
      const float c = static_cast<float>(1.0 - std::exp(-kPi2 * fc / s.srv));
      float& z = warpZ_[k][u];
      z += (x - z) * c;
      x = m == 17 ? z : x - z;
    } else if (m == 17) {
      const int l2 = std::max(level, harmLevel(std::pow(1024.0, 1.0 - a)));
      if (l2 != level) x = mipRead(t, l2, fpos, smooth, p);
    } else if (m == 18) {
      const double h = std::pow(1024.0, a) * 0.5;
      if (h >= 1) x -= mipRead(t, std::max(level, harmLevel(h)), fpos, smooth, p);
    } else if (m >= 19 && m <= 32) {
      float st = 0;
      const float ad = a;
      x = lerpf(x, shapeSample(warpDistMode(m), x, ad, (var[k] - 0.5f) * 2.f, nullptr, nullptr, st), std::min(1.f, ad * 4.f));
    } else if (m >= 58 && m <= 63 && s.law) {
      // Imported law (J-203g / K-398): AM keeps the carrier and adds 2*a*mod (1*a*mod for filter sources in post-level units); bypassed when off.
      const int fms = fmSourceOf(m);
      if (s.fmActive & (1u << fms)) x *= 1.f + (fms >= 4 ? 1.f : 2.f) * a * fm[fms];
    } else if (m >= 64 && m <= 69 && s.law) {
      // K-398: RM bypasses disabled oscillator modulators (fms < 2) but keeps (1 - a) dry attenuation for disabled Noise/Sub/Filter sources;
      // filter sources (fms >= 4) scale at half gain to match Serum 2's filter-RM modulator level.
      const int fms = fmSourceOf(m);
      if (fms >= 2 || (s.fmActive & (1u << fms))) x *= 1.f - a + (fms >= 4 ? 1.f : 2.f) * a * fm[fms];
    } else if (m >= 58 && m <= 63) {
      x *= 1.f - a + a * (fm[fmSourceOf(m)] * 0.5f + 0.5f);
    } else if (m >= 64 && m <= 69) {
      x *= 1.f - a + a * fm[fmSourceOf(m)];
    }
  }
  if (flip) x = -x;
  selfFb_[u] = x;
  const double step = inc * incMul + incAdd;
  ph = frac(ph + (forwardOnly && step < 0 ? 0.0 : step));
  return x * gain;
}

// ------------------------------------------------------------------ sample / multisample
// J-203a, measured on the reference's multisample oscillator (single-region maps, key 60):
// - it plays 9.07 dB above its sample oscillator with the same file (two files, 9.06 / 9.1 dB);
// - velocity: gain dB = amp_veltrack * 40 log10(velocity) (vel 0.5: -11.9 dB at 100 %, -6.0 at 50 %,
//   -4.2 at 35 %, 0 at 0 %); amp_velcurve_N points are not used;
// - the map's ampeg_* envelope multiplies the voice envelope; the release falls about 80-85 dB over
//   its time, linear in dB, then cuts (0.5 s and 1 s measured); without ampeg_release it is 0.5 s.
//   The attack rises linearly in amplitude.
constexpr float kMsGain = 2.836f;  // +9.06 dB
constexpr double kEgFloorDb = 80.0;
float OscVoice::zoneEnv(const OscSet& s, const Zone& z) {
  const double dt = 1.0 / s.srv;
  const double tD = s.msOv ? s.ovDelay : z.egDelay, tA = s.msOv ? s.ovAttack : z.egAttack, tH = s.msOv ? s.ovHold : z.egHold;
  const double tDe = s.msOv ? s.ovDecay : z.egDecay, sus = s.msOv ? s.ovSustain : z.egSustain, tR = s.msOv ? s.ovRelease : z.egRelease;
  if (released_ && zeStage_ < 5) {
    zeStage_ = 5, zeT_ = 0;
    zeMul_ = tR > 1e-4 ? std::pow(10.0, -kEgFloorDb / 20.0 * dt / tR) : 0.0;
  }
  switch (zeStage_) {
    case 0:
      zeLev_ = 0;
      if ((zeT_ += dt) >= tD) zeStage_ = 1, zeT_ = 0;
      if (zeStage_ != 1) break;
      [[fallthrough]];
    case 1:
      zeT_ += dt;
      zeLev_ = tA > 1e-5 ? std::min(1.0, zeT_ / tA) : 1.0;
      if (zeT_ >= tA) zeStage_ = 2, zeT_ = 0;
      break;
    case 2:
      zeLev_ = 1;
      if ((zeT_ += dt) >= tH) {
        zeStage_ = 3, zeT_ = 0;
        zeMul_ = tDe > 1e-4 ? std::pow(10.0, -kEgFloorDb / 20.0 * dt / tDe) : 0.0;
      }
      break;
    case 3:
      zeLev_ *= zeMul_;
      if (zeLev_ <= sus) zeLev_ = sus, zeStage_ = 4;
      break;
    case 4: zeLev_ = sus; break;
    case 5:
      zeLev_ *= zeMul_;
      if ((zeT_ += dt) >= tR) zeLev_ = 0, zeStage_ = 6;
      break;
    default: zeLev_ = 0; break;
  }
  return static_cast<float>(zeLev_);
}

void OscVoice::samplePlay(const OscSet& s, const float* fm, float& l, float& r, float& monoOut) {
  monoOut = 0.f;
  const Sample* smp = s.src ? s.src->sample.get() : nullptr;
  const Zone* zn = nullptr;
  if (s.type == OscMultisample) {
    if (!s.src || zone_ < 0 || zone_ >= static_cast<int>(s.src->zones.size())) return;
    zn = &s.src->zones[static_cast<size_t>(zone_)];
    smp = zn->s.get();
  }
  if (!smp || smp->frames() < 4) {
    finished_ = true;
    return;
  }
  const int64_t n = static_cast<int64_t>(smp->frames());
  const float* dl = smp->left.data();
  const float* dr = smp->mono() ? dl : smp->right.vec().data();
  double a = std::clamp(static_cast<double>(s.start), 0.0, 1.0) * n, b = std::clamp(static_cast<double>(s.end), 0.0, 1.0) * n;
  if (s.type == OscSample && s.src && !s.src->slices.empty()) {
    int si = 0;
    if (s.sliceKey) {
      si = key_ - s.sliceRootKey;
      if (si < 0 || si >= static_cast<int>(s.src->slices.size())) {
        finished_ = true;
        return;
      }
    } else {
      si = gl::clampSafe(s.slice - 1, 0, static_cast<int>(s.src->slices.size()) - 1);
    }
    a = s.src->slices[static_cast<size_t>(si)];
    if (s.sliceMode == 0 && si + 1 < static_cast<int>(s.src->slices.size())) b = s.src->slices[static_cast<size_t>(si + 1)];
    else b = static_cast<double>(n);
  }
  int loopMode = s.loopMode;
  double ls, le;
  if (zn) {
    a = static_cast<double>(zn->start);
    b = zn->end > 0 ? static_cast<double>(std::min<int64_t>(zn->end, n)) : static_cast<double>(n);
    loopMode = zn->loopMode == 0 ? 0 : 1;
    if (zn->loopMode == 2 && released_) loopMode = 0;
    ls = static_cast<double>(zn->loopStart), le = static_cast<double>(std::min<int64_t>(zn->loopEnd, n - 1));
  } else if (s.relLoop) {
    ls = a + (b - a) * s.loopStart, le = a + (b - a) * s.loopEnd;
  } else {
    ls = s.loopStart * n, le = s.loopEnd * n;
  }
  if (b <= a + 2) b = a + 2;
  ls = gl::clampSafe(ls, a, b - 1), le = gl::clampSafe(le, ls + 1, b);
  if (loopMode == 4 && released_) loopMode = 0;  // tailed: play out after the release
  const double rootRate = smp->sampleRate / s.srv;
  const double center = zn ? zn->center - zn->tune / 100.0 : 60.0;
  float zg = zn ? static_cast<float>(std::pow(10.0, zn->gainDb / 20.0)) : 1.f;
  if (zn && s.msLaw) {
    const double v = std::clamp(static_cast<double>(vel_), 1e-4, 1.0);
    const double vt = s.msVelOv ? static_cast<double>(s.velTrack) : zn->velTrack;
    zg *= kMsGain * static_cast<float>(std::pow(v, 2.0 * vt)) * zoneEnv(s, *zn);
    if (zeStage_ == 6) {
      finished_ = true;
      return;
    }
  }
  bool any = false;
  // K-398: only cancel MIDI key transposition on sliced samples when pitch tracking is enabled.
  const double effPitch = (s.type == OscSample && s.sliceKey && s.pitchTrack) ? (s.pitch - static_cast<double>(key_) + 60.0) : s.pitch;
  const double preLo = s.law ? a : 0.0;
  const bool isMs = (zn != nullptr) || (s.type == OscMultisample);
  const double scanEff = isMs ? 1.0 : static_cast<double>(s.scan);
  const bool revEff = !isMs && s.reverse;
  // K-398: imported linear through-zero rate FM for Sample oscillators (kFM_* warp modes 33..50).
  // Filter FM sources (fms >= 4) are normalized from Plasma's filter scale (kSrcUnit = 3.315) and
  // scaled by the sample's pitch rate so low-pitched self-FM loops do not run away at Warp = 1.0.
  double fmStepAdd = 0.0;
  if (s.law && !isMs && fm) {
    const double fmRate = std::exp2((effPitch - center) / 12.0) * rootRate;
    const int wModes[2] = {s.w1, s.w2};
    const float wAmt[2] = {s.a1, s.a2};
    for (int k = 0; k < 2; ++k) {
      const int m = wModes[k];
      const float a = std::clamp(wAmt[k], 0.f, 1.f);
      if (m >= 33 && m <= 50 && a > 1e-6f) {
        const int fms = fmSourceOf(m);
        if (s.fmActive & (1u << fms)) {
          const double a2 = static_cast<double>(a) * a;
          const float modVal = fms == 3 ? fm[fms] * 0.668f
                                        : (fms >= 4 ? std::clamp(fm[fms] / 3.315f, -1.f, 1.f) : fm[fms]);
          fmStepAdd += 44.0 * a2 * a2 * (fms >= 4 ? fmRate : rootRate) * static_cast<double>(modVal);
        }
      }
    }
  }
  for (int u = 0; u < s.unison; ++u) {
    if (dirU_[u] == 0) continue;
    double& pos = play_[u];
    const double rate = std::exp2((effPitch + s.det[u] - center) / 12.0) * rootRate * scanEff;
    const double baseStep = (revEff ? -rate : rate) * dirU_[u];
    const double step = std::clamp(baseStep + fmStepAdd, -128.0, 128.0);
    if (tap::active()) {  // J-219: Track Receipt coverage (the first unison voice)
      if (coverSmp_ != smp) cover_.flush(coverSmp_), coverSmp_ = smp;
      if (u == 0 || !any) cover_.at(smp, pos);
    }
    float xl = 0.f, xr = 0.f;
    // K-398: in imported Forward/Tailed loop mode, Reverse=1 holds at loopStart while negative ScanRate
    // wraps backward through [loopStart, loopEnd]; before loopStart, silence if temporarily swung < preLo by FM.
    const bool preZeroHold =
        (loopMode == 1 || loopMode == 4)
            ? ((s.law && pos < preLo) ||
               (step < 0.0 && (s.law ? ((revEff && pos <= ls + 1e-9 && pos >= ls - 1e-9) || (baseStep <= 0.0 && pos < preLo)) : pos <= preLo)))
            : (s.law && fmStepAdd != 0.0 && pos < a);
    if (!preZeroHold) {
      xl = sampleAt(dl, n, pos, step);
      xr = dr == dl ? xl : sampleAt(dr, n, pos, step);
    }
    // loop crossfade: near the loop end, blend towards the loop start
    if (loopMode == 1 && s.loopXfade > 0 && !revEff) {
      const double xf = (le - ls) * s.loopXfade * 0.5;
      if (pos > le - xf && xf > 1) {
        const double w = (pos - (le - xf)) / xf;
        const double p2 = ls - (le - pos);
        xl = lerpf(xl, sampleAt(dl, n, p2, step), static_cast<float>(w));
        xr = lerpf(xr, dr == dl ? sampleAt(dl, n, p2, step) : sampleAt(dr, n, p2, step), static_cast<float>(w));
      }
    }
    const double prevPos = pos;
    pos += step;
    if (loopMode == 0) {
      if (pos >= b || pos < a) {
        if (s.law && fmStepAdd != 0.0 && baseStep >= 0.0 && pos < a && pos > a - 4096.0) {
          // Let audio-rate FM swing below start without rectifying playhead forward
        } else {
          dirU_[u] = 0;
        }
      }
    } else if (loopMode == 1 || loopMode == 4) {
      const double lspan = std::max(1.0, le - ls);
      if (step > 0 && pos >= le) pos = ls + std::fmod(pos - ls, lspan);
      if (step < 0 && pos < ls) {
        if (s.law) {
          if (prevPos >= ls - 1e-9) {
            if (revEff) pos = ls;
            else if (fmStepAdd != 0.0 || baseStep < 0.0) pos = le - std::fmod(ls - pos, lspan);
            else pos = ls;
          } else if (pos < preLo) {
            if (fmStepAdd != 0.0 && baseStep >= 0.0 && pos > preLo - 4096.0) {
              // Avoid diode-clamping FM back to preLo (prevents runaway forward drift)
            } else {
              dirU_[u] = 0;
            }
          }
        } else {
          if (prevPos >= ls) pos = le - std::fmod(ls - pos, lspan);
          else if (pos < preLo) pos = preLo;
        }
      }
    } else if (loopMode == 2) {  // reverse loop
      if (step > 0 && pos >= le) { pos = le; dirU_[u] = -1; }
      else if (step < 0 && pos < ls) {
        if (prevPos >= ls) pos = le - (ls - pos);
        else if (pos < preLo) pos = preLo;
      }
    } else if (loopMode == 3) {  // ping-pong
      if (step > 0 && pos >= le) { pos = le - (pos - le); dirU_[u] = -dirU_[u]; }
      else if (step < 0 && pos < ls) {
        if (prevPos >= ls) { pos = ls + (ls - pos); dirU_[u] = -dirU_[u]; }
        else if (pos < preLo) { pos = preLo; }
      }
    }
    l += xl * s.pl[u] * zg;
    r += xr * s.pr[u] * zg;
    if (u == 0) monoOut += 0.5f * (xl + xr) * zg;
    any = true;
  }
  // K-398: render additional simultaneous SFZ layers sharing the triggered (key, vel) coverage.
  if (s.type == OscMultisample && s.src && extraZones_ > 0) {
    const double v = std::clamp(static_cast<double>(vel_), 1e-4, 1.0);
    for (int ez = 0; ez < extraZones_; ++ez) {
      const int zi = extraZone_[ez];
      if (zi < 0 || zi >= static_cast<int>(s.src->zones.size())) continue;
      const Zone& ezZn = s.src->zones[static_cast<size_t>(zi)];
      const Sample* esmp = ezZn.s.get();
      if (!esmp || esmp->frames() < 4) continue;
      const int64_t en = static_cast<int64_t>(esmp->frames());
      const float* edl = esmp->left.data();
      const float* edr = esmp->mono() ? edl : esmp->right.vec().data();
      const double ea = static_cast<double>(ezZn.start);
      const double eb = std::max(ea + 2.0, ezZn.end > 0 ? static_cast<double>(std::min<int64_t>(ezZn.end, en)) : static_cast<double>(en));
      int elm = ezZn.loopMode == 0 ? 0 : 1;
      if (ezZn.loopMode == 2 && released_) elm = 0;
      const double els = gl::clampSafe(static_cast<double>(ezZn.loopStart), ea, eb - 1.0);
      const double ele = gl::clampSafe(static_cast<double>(std::min<int64_t>(ezZn.loopEnd, en - 1)), els + 1.0, eb);
      const double eroot = esmp->sampleRate / s.srv;
      const double ecenter = ezZn.center - ezZn.tune / 100.0;
      float ezg = static_cast<float>(std::pow(10.0, ezZn.gainDb / 20.0));
      if (s.msLaw) {
        const double evt = s.msVelOv ? static_cast<double>(s.velTrack) : ezZn.velTrack;
        ezg *= kMsGain * static_cast<float>(std::pow(v, 2.0 * evt)) * static_cast<float>(zeLev_);
      }
      for (int u = 0; u < s.unison; ++u) {
        if (extraDir_[ez][u] == 0) continue;
        double& pos = extraPlay_[ez][u];
        const double step = std::exp2((effPitch + s.det[u] - ecenter) / 12.0) * eroot * extraDir_[ez][u];
        const float xl = sampleAt(edl, en, pos, step);
        const float xr = edr == edl ? xl : sampleAt(edr, en, pos, step);
        pos += step;
        if (elm == 0) {
          if (pos >= eb || pos < ea) extraDir_[ez][u] = 0;
        } else if (pos >= ele) {
          pos = els + (pos - ele);
        }
        l += xl * s.pl[u] * ezg;
        r += xr * s.pr[u] * ezg;
        if (u == 0) monoOut += 0.5f * (xl + xr) * ezg;
        any = true;
      }
    }
  }
  if (!any) finished_ = true;
  dispPos_ = n > 0 ? play_[0] / static_cast<double>(n) : 0;
}

// ------------------------------------------------------------------ granular
void OscVoice::granular(const OscSet& s, const float* /*fm*/, float& l, float& r) {
  // source: the sample, else the wavetable's raw frames as one long cycle sequence
  const Sample* smp = s.src ? s.src->sample.get() : nullptr;
  const float* dl = nullptr;
  const float* dr = nullptr;
  int64_t n = 0;
  double srcRate = 44100, rootHz = 261.6256;
  if (smp && smp->frames() > 16) {
    dl = smp->left.data();
    dr = smp->mono() ? dl : smp->right.vec().data();
    n = static_cast<int64_t>(smp->frames());
    srcRate = smp->sampleRate;
  } else if (s.mip && s.mip->raw && !s.granLaw) {
    dl = dr = s.mip->raw->data.data();
    n = static_cast<int64_t>(s.mip->raw->data.size());
    srcRate = rootHz * kFrameSize;  // one cycle per frame at middle C
  }
  if (!dl || n < 16) return;
  const double loPos = std::clamp(static_cast<double>(s.start), 0.0, 1.0);
  const double hiPos = gl::clampSafe(static_cast<double>(s.end), loPos + 1e-4, 1.0);
  double base = std::clamp(static_cast<double>(s.position), 0.0, 1.0);
  if (s.granLaw) {
    // Imported granular law (K-398): scan head advances at real sample duration (s.scan / dur) with
    // loopMode (kNone stops spawning grains past end; kForward/kReverse/kPingPong wrap [loopStart, loopEnd]).
    if (s.manualPos) {
      granPos_ = gl::clampSafe(loPos + static_cast<double>(s.position) * (hiPos - loPos), loPos, hiPos);
      granDone_ = false;
    } else {
      const double dp = static_cast<double>(s.position) - granPrevPos_;
      if (dp != 0.0) granPos_ = gl::clampSafe(granPos_ + dp * (hiPos - loPos), loPos, hiPos);
      if (!granDone_) {
        const double dur = static_cast<double>(n) / std::max(1.0, srcRate);
        const double baseRate = s.reverse ? -static_cast<double>(s.scan) : static_cast<double>(s.scan);
        const double step = baseRate * granDir_ / (s.srv * std::max(1e-3, dur));
        const double prevPos = granPos_;
        granPos_ += step;
        double ls = s.relLoop ? loPos + (hiPos - loPos) * s.loopStart : static_cast<double>(s.loopStart);
        double le = s.relLoop ? loPos + (hiPos - loPos) * s.loopEnd : static_cast<double>(s.loopEnd);
        ls = gl::clampSafe(ls, loPos, hiPos - 1e-4);
        le = gl::clampSafe(le, ls + 1e-4, hiPos);
        const int lm = (s.loopMode == 4 && released_) ? 0 : s.loopMode;
        if (lm == 0) {
          if ((step > 0 && granPos_ > hiPos) || (step < 0 && granPos_ < loPos)) {
            granPos_ = gl::clampSafe(granPos_, loPos, hiPos);
            granDone_ = true;
          }
        } else if (lm == 1 || lm == 4) {
          const double span = std::max(1e-4, le - ls);
          if (step > 0 && granPos_ > le) granPos_ = ls + std::fmod(granPos_ - ls, span);
          if (step < 0 && granPos_ < ls && prevPos >= ls) granPos_ = le - std::fmod(le - granPos_, span);
        } else if (lm == 2) {
          const double span = std::max(1e-4, le - ls);
          if (granPos_ >= le) {
            granPos_ = le;
            granDir_ = baseRate >= 0 ? -1 : 1;
          }
          if (granPos_ < ls && prevPos >= ls) granPos_ = le - std::fmod(ls - granPos_, span);
        } else if (lm == 3) {
          if (granPos_ > le) {
            granPos_ = std::max(ls, le - (granPos_ - le));
            granDir_ = -granDir_;
          } else if (granPos_ < ls && prevPos >= ls) {
            granPos_ = std::min(le, ls + (ls - granPos_));
            granDir_ = -granDir_;
          }
        }
      }
    }
    granPrevPos_ = static_cast<double>(s.position);
    base = gl::clampSafe(granPos_, loPos, hiPos);
  }
  const int streams = std::clamp(s.unison, 1, kMaxUnison);
  if (!s.granLaw || !granDone_) {
    for (int u = 0; u < streams; ++u) {
      spawnAcc_[u] += s.density / s.srv;
      if (spawnAcc_[u] < 1) continue;
      spawnAcc_[u] -= std::floor(spawnAcc_[u]);
      int active = 0;
      for (const auto& g : grains_) active += g.active ? 1 : 0;
      const int gCap = s.granLaw && streams > 1 ? std::min(64, s.maxGrains * std::min(4, streams)) : std::min(64, s.maxGrains);
      if (active >= gCap) continue;
      for (auto& g : grains_) {
        if (g.active) continue;
        const float ro = s.rnd[0], rd = s.rnd[1], rpi = s.rnd[2], rl = s.rnd[3], rp = s.rnd[4], rg = s.rnd[5], rw = s.rnd[6], rs = s.rnd[7];
        const double rawPos = base + rngBi(rng_) * ro * 0.5;
        double normPos = std::clamp(rawPos, 0.0, 1.0);
        if (s.granLaw && hiPos > loPos + 1e-6 && (rawPos < loPos || rawPos > hiPos)) {
          // K-398: reflect out-of-range RandomOffset grains inside [loPos, hiPos] so grains never pile up on silent frame 0.
          const double span = hiPos - loPos, p2 = 2.0 * span;
          double t = std::fmod(std::fmod(rawPos - loPos, p2) + p2, p2);
          if (t > span) t = p2 - t;
          normPos = loPos + t;
        }
        const double pos = normPos * static_cast<double>(n - 1);
        const double lenMs = s.lengthMs * (1.0 + rngBi(rng_) * rl * 0.9);
        g.len = std::max(16, static_cast<int>(lenMs * 0.001 * s.srv));
        g.left = g.len;
        const double semis = s.pitch - 60.0 + s.det[u] + rngBi(rng_) * rpi * 12.0;
        double inc = std::exp2(semis / 12.0) * srcRate / s.srv;
        const bool rev = rngUni(rng_) < std::max(s.grReverse, rd * 0.5f);
        if (rev) inc = -inc;
        g.pos = pos;
        g.inc = inc;
        if (smp && dl == smp->left.data() && tap::active()) {  // J-219: the frames this grain reads
          const double nn = static_cast<double>(n), span = std::fabs(inc) * g.len;
          const double a0 = std::max(0.0, inc < 0 ? pos - span : pos), a1 = std::min(nn - 1, a0 + span);
          if (a1 >= a0) tap::markFrames(smp, a0, a1);
        }
        const float pan = std::clamp(rngBi(rng_) * rp, -1.f, 1.f);
        if (s.granLaw) {
          // Equal-power random grain pan preserves cloud loudness at RandomPan=100%.
          const float ang = (pan * 0.5f + 0.5f) * 1.5707963f;
          g.pl = s.pl[u] * std::cos(ang) * 1.41421356f;
          g.pr = s.pr[u] * std::sin(ang) * 1.41421356f;
        } else {
          g.pl = s.pl[u] * (pan > 0 ? 1 - pan : 1);
          g.pr = s.pr[u] * (pan < 0 ? 1 + pan : 1);
        }
        g.gain = 1.f - rngUni(rng_) * rg;
        if (s.granLaw) {
          // Imported law (K-398): kParamRandomWindowAmount randomizes window parameter, not window shape.
          g.win = s.winShape;
          g.param = std::clamp(s.winParam + rngBi(rng_) * rw, 0.f, 1.f);
        } else {
          g.win = rw > 0 && rngUni(rng_) < rw ? static_cast<int>(rngNext(rng_) % 10) : s.winShape;
          g.param = s.winParam;
        }
        g.skew = std::clamp(s.winSkew + rngBi(rng_) * rs, -1.f, 1.f);
        g.warp[0] = rngBi(rng_) * s.rnd[8];
        g.warp[1] = rngBi(rng_) * s.rnd[9];
        g.active = true;
        break;
      }
    }
  }
  float sl = 0, sr = 0, wsum = 0, ws[2] = {0, 0};
  for (auto& g : grains_) {
    if (!g.active) continue;
    const double t = 1.0 - static_cast<double>(g.left) / g.len;
    const float w = window(g.win, t, g.skew, g.param, s.granLaw) * g.gain;
    wsum += std::fabs(w), ws[0] += std::fabs(w) * g.warp[0], ws[1] += std::fabs(w) * g.warp[1];
    double p = g.pos;
    float xl = 0.f, xr = 0.f;
    // Imported granular law (K-398): in one-shot kNone mode, forward grains stop cleanly past
    // sample end instead of wrapping back to frame 0 and re-triggering the attack transient.
    const bool oneShotEnd = s.granLaw && s.loopMode == 0 && g.inc > 0.0 && p >= static_cast<double>(n);
    if (!oneShotEnd) {
      if (p < 0.0 || p >= static_cast<double>(n))
        p = std::fmod(std::fmod(p, static_cast<double>(n)) + static_cast<double>(n), static_cast<double>(n));
      xl = sampleAt(dl, n, p, g.inc);
      xr = dr == dl ? xl : sampleAt(dr, n, p, g.inc);
    }
    sl += xl * w * g.pl;
    sr += xr * w * g.pr;
    g.pos += g.inc;
    if (--g.left <= 0) g.active = false;
  }
  // Imported granular law (K-398): smooth floor overlap normalization matches sparse and dense clouds
  // across both kDensityFree and kDensityGrains without artificially boosting sparse single-grain clouds.
  const float ov = static_cast<float>(s.density * s.lengthMs * 0.001);
  const float norm = s.granLaw ? 1.52f / std::sqrt(ov + 4.5f) : 1.f / std::sqrt(std::max(1.f, ov));
  l += sl * norm;
  r += sr * norm;
  grainWarp_[0] = wsum > 1e-6f ? ws[0] / wsum : 0.f;
  grainWarp_[1] = wsum > 1e-6f ? ws[1] / wsum : 0.f;
  dispPos_ = base;
}

// ------------------------------------------------------------------ spectral
void OscVoice::spectralHop(const OscSet& s) {
  constexpr int N = 2048, H = 512, B = 1024;
  cpx* XL = work_.get();
  cpx* XR = work_.get() + N;
  std::fill(XL, XL + N, cpx(0, 0));
  std::fill(XR, XR + N, cpx(0, 0));
  // source partials: magnitude per partial index and its frequency (Hz at this note)
  float* mag = smag_.get();
  float* frq = sfrq_.get();
  float* tmp = stmp_.get();
  int count = 0;
  const SpecSrc* sp = s.src ? s.src->spec.get() : nullptr;
  // imported law: a stereo sample resynthesises each channel from its own magnitudes, the right
  // channel keeping its phase lead over the left (fitted and verified against the reference's
  // output: a stereo piano sample plays 2..14 dB of side signal where the mono sum played none)
  const bool stereo = s.law && sp && !sp->magL.empty();
  if (sp && sp->frames > 0 && !specDone_) {
    if (s.manualPos) specPos_ = std::clamp(static_cast<double>(s.position), 0.0, 1.0);
    const double fpos = std::clamp(specPos_, 0.0, 1.0) * (sp->frames - 1);
    const int f0 = static_cast<int>(fpos);
    const int f1 = std::min(sp->frames - 1, f0 + 1);
    const float t = static_cast<float>(fpos - f0);
    const double ratio = std::exp2((s.pitch - 60.0) / 12.0);
    for (int k = 1; k < B; ++k) {
      const float a = sp->mag[static_cast<size_t>(f0) * B + k], b = sp->mag[static_cast<size_t>(f1) * B + k];
      if (stereo) {
        const size_t q0 = static_cast<size_t>(f0) * B + k, q1 = static_cast<size_t>(f1) * B + k;
        const float m = std::max(1e-9f, a + (b - a) * t);
        sgl_[count] = (sp->magL[q0] + (sp->magL[q1] - sp->magL[q0]) * t) / m;
        sgr_[count] = (sp->magR[q0] + (sp->magR[q1] - sp->magR[q0]) * t) / m;
        sdp_[count] = sp->dph[t < 0.5f ? q0 : q1];
      }
      mag[count] = a + (b - a) * t;
      frq[count] = static_cast<float>(k * sp->rate / SpecSrc::kN * ratio);
      ++count;
    }
    // advance the scan (unless manual position mode is active)
    if (!s.manualPos) {
      const double dur = static_cast<double>(sp->frames) * SpecSrc::kHop / sp->rate;  // seconds
      // K-398: imported free spectral scan rate follows sqrt(|scan|) across 15%..200% (verified to 0.04..0.15 dB).
      const double rawScan = static_cast<double>(s.scan);
      const double scanMag = (s.law && !s.scanSync) ? std::sqrt(std::fabs(rawScan)) : std::fabs(rawScan);
      const double scanVal = rawScan < 0.0 ? -scanMag : scanMag;
      const double baseRate = s.reverse ? -scanVal : scanVal;
      const double step = baseRate * specDir_ * (H / s.srv) / std::max(1e-3, dur);
      const double prevPos = specPos_;
      specPos_ += step;
      const double lo = std::clamp(static_cast<double>(s.start), 0.0, 1.0);
      // (not std::clamp: with Start at 1 its bounds cross; this gives what it gave in release builds,
    // the end at least a hair after the start, and is defined)
    const double hi = std::max(lo + 1e-3, std::min(static_cast<double>(s.end), 1.0));
      double ls = s.relLoop ? lo + (hi - lo) * s.loopStart : static_cast<double>(s.loopStart);
      double le = s.relLoop ? lo + (hi - lo) * s.loopEnd : static_cast<double>(s.loopEnd);
      ls = gl::clampSafe(ls, lo, hi - 1e-4);
      le = gl::clampSafe(le, ls + 1e-4, hi);
      const int lm = (s.loopMode == 4 && released_) ? 0 : s.loopMode;
      if (lm == 0) {
        // K-398: one-shot spectral scan stops cleanly past its boundary instead of droning the last frame forever.
        if ((step > 0 && specPos_ > hi) || (step < 0 && specPos_ < lo)) {
          specPos_ = gl::clampSafe(specPos_, lo, hi);
          specDone_ = true;
        }
      } else if (lm == 1 || lm == 4) {
        const double span = std::max(1e-4, le - ls);
        if (step > 0 && specPos_ > le && prevPos <= le) specPos_ = ls + std::fmod(specPos_ - ls, span);
        if (step < 0 && specPos_ < ls && prevPos >= ls) specPos_ = le - std::fmod(le - specPos_, span);
      } else if (lm == 2) {  // reverse loop
        const double span = std::max(1e-4, le - ls);
        if (specPos_ >= le && prevPos <= le && step > 0) {
          specPos_ = le;
          specDir_ = baseRate >= 0 ? -1 : 1;
        }
        if (specPos_ < ls && prevPos >= ls && step < 0) specPos_ = le - std::fmod(ls - specPos_, span);
      } else if (lm == 3) {  // ping-pong
        if (specPos_ > le && prevPos <= le) {
          specPos_ = std::max(ls, le - (specPos_ - le));
          specDir_ = -specDir_;
        } else if (specPos_ < ls && prevPos >= ls) {
          specPos_ = std::min(le, ls + (ls - specPos_));
          specDir_ = -specDir_;
        }
      }
    }
  } else if (s.mip && !s.law) {  // imported: a spectral oscillator without a sample stays silent
    const MipTable& t = *s.mip;
    const double fp = std::clamp(static_cast<double>(s.wtPos), 0.0, 1.0) * (t.frames - 1);
    const int f0 = static_cast<int>(fp);
    const int f1 = std::min(t.frames - 1, f0 + 1);
    const float w = static_cast<float>(fp - f0);
    for (int h = 1; h <= MipTable::kHarm; ++h) {
      const double hz = s.hz * h;
      if (hz >= s.srv * 0.5) break;
      const float a = t.mag[static_cast<size_t>(f0) * MipTable::kHarm + static_cast<size_t>(h - 1)];
      const float b = t.mag[static_cast<size_t>(f1) * MipTable::kHarm + static_cast<size_t>(h - 1)];
      mag[count] = a + (b - a) * w;
      frq[count] = static_cast<float>(hz);
      ++count;
    }
  }
  // spectral warps on the partials
  float peak = 0;
  for (int i = 0; i < count; ++i) peak = std::max(peak, mag[i]);
  const int modes[2] = {s.w1, s.w2};
  const float amt[2] = {s.a1, s.a2}, var[2] = {s.v1, s.v2};
  for (int k = 0; k < 2; ++k) {
    const int m = modes[k];
    const float a = std::clamp(amt[k], 0.f, 1.f);
    if (m < 70 || (a <= 1e-6f && !(s.law && (m == 70 || m == 85 || m == 86 || m == 88 || m == 89)))) continue;
    switch (m) {
      case 70:  // detune / stretch
        if (s.law) {
          // K-398 r16: imported Detune scales every partial above 0.8 of the note by 2^(4 (a - 0.5)), so it is bipolar
          // around 0.5 (neutral) and works at 0 too: two octaves down at 0, two up at 1 (fitted on the source's renders
          // of a spectral pad at key 60: stft error at 0 / 0.25 / 0.5 / 1 went 9.5 / 6.4 / 3.5 / 10.0 -> 1.0 / 1.6 / 2.3 /
          // 7.3 dB; a stored warp 2 Detune without an amount, as the source saves it at 0, 13.4 -> 1.4 dB)
          const float ks = std::exp2(4.f * (a - 0.5f)), thr = 0.8f * static_cast<float>(s.hz);
          for (int i = 0; i < count; ++i)
            if (frq[i] > thr) frq[i] *= ks;
          break;
        }
        for (int i = 0; i < count; ++i) frq[i] *= std::pow(static_cast<float>(i + 1), a * 0.06f);
        break;
      case 71: for (int i = 0; i < count && i < B; ++i) mag[i] = lerpf(mag[i], prevMag_[i], a * 0.97f); break;          // smear
      case 72: {  // spread (blur across neighbours)
        const int w = 1 + static_cast<int>(a * 12);
        for (int i = 0; i < count; ++i) tmp[i] = mag[i];
        for (int i = 0; i < count; ++i) {
          float acc = 0;
          int c2 = 0;
          for (int j = std::max(0, i - w); j <= std::min(count - 1, i + w); ++j) acc += tmp[j], ++c2;
          mag[i] = lerpf(tmp[i], acc / static_cast<float>(c2), a);
        }
        break;
      }
      case 73:  // add harmonics: every partial gains an octave above
        for (int i = count - 1; i >= 0; --i) {
          const int j = (i + 1) * 2 - 1;
          if (j < count) mag[j] += mag[i] * a * 0.7f;
        }
        break;
      case 74:  // add subharmonics
        for (int i = 0; i < count; ++i) {
          const int j = (i + 1) / 2 - 1;
          if (j >= 0) mag[j] += mag[i] * a * 0.5f;
        }
        break;
      case 75: for (int i = 0; i < count; ++i) if (mag[i] < peak * a * a) mag[i] = 0; break;  // gate
      case 76: if (rngUni(rng_) < a) for (int i = 0; i < 8 * B; ++i) sphase_[static_cast<size_t>(i)] = 0; break;  // robotize
      case 77: {  // linear shift; imported law (K-398 probe matrix): 22.08 kHz a^4 (peak of a 131 Hz source at
                  // 0.1 / 0.25 / 0.5 moves by ~0 / 85 / 1380 Hz in the reference; at 1 everything leaves the band)
        const float sh = s.law ? 22080.f * a * a * a * a : a * 2000.f;
        for (int i = 0; i < count; ++i) frq[i] += (var[k] >= 0.5f ? -1.f : 1.f) * sh;
        break;
      }
      case 78: {  // mirror around a centre frequency
        if (s.law && count > 1) {
          // K-398 r17: imported Mirror folds the spectrum into a repeating band: below P = note * 2^(3.37 - 9.2 (a - 0.5))
          // partials stay, above it every bin takes the level found at P - (f mod P), mirrored copies of the band below P
          // (fitted on the source's renders of a spectral pad at keys 48 / 60 / 72: stft error at 0.3 / 0.5 / 0.8 went
          // 16.9 / 20.8 / 27.9 -> 9.6 / 8.2 / 8.5 dB; the old single reflection about 200 Hz + 8 kHz a matched nowhere)
          const float P = static_cast<float>(s.hz) * std::exp2(3.37f - 9.2f * (a - 0.5f));
          const float f0 = frq[0], df = std::max(1e-6f, frq[1] - frq[0]);
          for (int i = 0; i < count; ++i) tmp[i] = mag[i];
          for (int i = 0; i < count; ++i) {
            if (frq[i] < P) continue;
            const float x = (P - std::fmod(frq[i], P) - f0) / df;
            const int j = static_cast<int>(std::floor(x));
            const float fr = x - static_cast<float>(j);
            const float m0 = j >= 0 && j < count ? tmp[j] : 0.f, m1 = j + 1 >= 0 && j + 1 < count ? tmp[j + 1] : 0.f;
            mag[i] = (m0 + (m1 - m0) * fr);
          }
          break;
        }
        const float c = 200.f + a * 8000.f;
        for (int i = 0; i < count; ++i) frq[i] = std::fabs(2 * c - frq[i]);
        break;
      }
      case 79:
      case 80:
      case 81:
      case 82:
      case 83:
      case 84: {  // peak follow / octave / harmonic variants
        if (s.law && count > 0) {
          // Imported law (K-398, measured across a=0.25..1.0): track the dominant spectral peak
          // and filter/shift relative to it without boosting broadband gain.
          int pIdx = 0;
          for (int i = 1; i < count; ++i)
            if (mag[i] > mag[pIdx]) pIdx = i;
          const float fPeak = std::max(20.f, frq[pIdx]);
          for (int i = 0; i < count; ++i) tmp[i] = mag[i];
          if (m == 79) {  // Peak Follow: narrow bandpass tracking dominant peak
            const float sigma = 0.06f + (1.f - a) * 0.45f;
            for (int i = 0; i < count; ++i) {
              if (a >= 0.99f) {
                mag[i] = (i == pIdx) ? tmp[i] : 0.f;
              } else {
                const float d = std::log2(std::max(1.f, frq[i]) / fPeak) / sigma;
                mag[i] = tmp[i] * std::exp(-0.5f * d * d);
              }
            }
          } else if (m == 80) {  // Peak Octave Up
            for (int i = 0; i < count; ++i) {
              const float shifted = (i / 2 < count) ? tmp[i / 2] * 0.65f : 0.f;
              const float att = frq[i] < 1.4f * fPeak ? (1.f - 0.85f * a) : 1.f;
              mag[i] = lerpf(tmp[i], shifted, a) * att;
            }
          } else if (m == 81) {  // Peak Octave Down
            for (int i = 0; i < count; ++i) {
              const float shifted = (i * 2 < count) ? tmp[i * 2] * 0.42f : 0.f;
              mag[i] = lerpf(tmp[i] * (1.f - 0.55f * a), shifted, a);
            }
          } else if (m == 82) {  // Peak Harm Up: attenuate below 2*fPeak, emphasize upper harmonics
            for (int i = 0; i < count; ++i) {
              const float ratio = frq[i] / fPeak;
              float w = 0.f;
              if (ratio >= 1.5f) {
                const float nr = std::round(ratio);
                const float d = (ratio - nr) / std::max(0.15f, 0.35f * nr);
                w = 0.72f * std::exp(-0.5f * d * d);
              }
              mag[i] = lerpf(tmp[i], tmp[i] * w, a);
            }
          } else if (m == 83) {  // Peak Harm Down: filter to peak + subharmonics (measured -7..-14 dB)
            for (int i = 0; i < count; ++i) {
              const float fi = std::max(1.f, frq[i]);
              float w = 0.f;
              for (int k2 = 1; k2 <= 4; ++k2) {
                const float d = std::log2(fi / (fPeak / static_cast<float>(k2))) / 0.18f;
                w = std::max(w, std::exp(-0.5f * d * d));
              }
              mag[i] = lerpf(tmp[i] * (1.f - 0.72f * a), tmp[i] * w * 0.28f, a);
            }
          } else {  // Peak Harm Sweep (84): swept harmonic resonance at steady gain
            const float target = fPeak * (1.f + 6.f * a);
            for (int i = 0; i < count; ++i) {
              const float d = std::log2(std::max(1.f, frq[i]) / target) / 0.8f;
              const float w = 0.45f + 0.85f * std::exp(-0.5f * d * d);
              mag[i] = lerpf(tmp[i], tmp[i] * w, 0.7f);
            }
          }
          break;
        }
        for (int i = 0; i < count; ++i) tmp[i] = (i > 0 && i + 1 < count && mag[i] >= mag[i - 1] && mag[i] >= mag[i + 1]) ? mag[i] : 0.f;
        for (int i = 0; i < count; ++i) {
          float v = tmp[i];
          if (m == 80 && i / 2 > 0) v += tmp[i / 2];
          if (m == 81 && i * 2 + 1 < count) v += tmp[i * 2 + 1];
          if (m == 82 && i > 2) v += tmp[i - 2] * 0.5f;
          if (m == 83 && i + 2 < count) v += tmp[i + 2] * 0.5f;
          if (m == 84) v += tmp[static_cast<size_t>(gl::clampSafe(static_cast<int>(i * (1 + var[k])), 0, count - 1))] * 0.5f;
          mag[i] = lerpf(mag[i], v * 1.5f, a);
        }
        break;
      }
      case 85:
      case 86: {  // shepard: periodic 1-octave comb (imported law) or moving log-frequency window
        if (s.law) {
          // K-398 r20 (measured on the reference, keys 48 / 60 / 72): both work on a fixed octave grid, whatever the
          // note. Narrow passes 1/12 octave around 1378.125 Hz (44.1 kHz / 32) * 2^(a + k) and takes everything else
          // away (-10 / -23 / -55 dB at 1/24, 1/12, 1/8 octave: (0.5 + 0.5 cos)^40). Filter cuts a one-octave sawtooth
          // notch: -30 dB at 1 kHz * 2^(a - 0.25 + k), back to 0 dB half an octave up as -30 (1 - 2d)^2 dB.
          for (int i = 0; i < count; ++i) {
            const float ph = std::log2(std::max(1.f, frq[i]) * 0.001f) - (a - 0.5f);
            if (m == 85) {
              const float pn = std::log2(std::max(1.f, frq[i]) / 1378.125f) - a;
              const float d = pn - std::round(pn);
              const float c = 0.5f + 0.5f * std::cos(static_cast<float>(kPi2) * d);
              const float c2 = c * c, c4 = c2 * c2, c8 = c4 * c4, c16 = c8 * c8, c32 = c16 * c16;
              mag[i] *= c32 * c8;
            } else {
              const float d = ph - 0.25f - std::floor(ph - 0.25f);
              if (d < 0.5f) {
                const float u = 1.f - 2.f * d;
                mag[i] *= std::pow(10.f, -1.5f * u * u);
              }
            }
          }
          break;
        }
        const float c = std::log2(50.f) + a * 8.f, w = m == 85 ? 0.6f : 1.5f;
        for (int i = 0; i < count; ++i) {
          const float d = (std::log2(std::max(1.f, frq[i])) - c) / w;
          mag[i] *= std::exp(-d * d);
        }
        break;
      }
      case 87: for (int i = 0; i < count; ++i) mag[i] *= 0.5f + 0.5f * std::cos(frq[i] * 0.001f * (1 + a * 20.f)); break;  // comb
      case 88:
      case 89: {  // pitch shift (Imported law K-398: bipolar centered at a = 0.5)
        if (s.law) {
          if (m == 89) {
            const float oct = std::clamp(16.f * (a - 0.5f), -5.f, 5.f);
            const float r = std::exp2(oct);
            for (int i = 0; i < count; ++i) frq[i] *= r;
          } else {
            const float oct = a < 0.5f ? 7.f * (a - 0.5f) : 1.5f * (a - 0.5f);
            const float r = std::exp2(oct);
            const float gain = a < 0.5f ? lerpf(1.f, 0.25f, std::min(1.f, (0.5f - a) * 4.f)) : 1.f;
            for (int i = 0; i < count; ++i) frq[i] *= r, mag[i] *= gain;
          }
          break;
        }
        const float r = std::exp2((var[k] >= 0.5f ? -1.f : 1.f) * a * 12.f / 12.f);
        for (int i = 0; i < count; ++i) frq[i] *= r;
        if (m == 89) {
          for (int i = 0; i < count; ++i) tmp[i] = mag[i];
          for (int i = 0; i < count; ++i) mag[i] = tmp[gl::clampSafe(static_cast<int>(i / r), 0, count - 1)];
        }
        break;
      }
      case 90: for (int i = 0; i < 8 * B; ++i) sphase_[static_cast<size_t>(i)] += a * static_cast<float>(i % B) * 0.01f; break;
      case 91: {  // formant shift
        for (int i = 0; i < count; ++i) tmp[i] = mag[i];
        const float r = std::exp2((a * 2.f - 1.f) * 1.f);
        for (int i = 0; i < count; ++i) mag[i] = tmp[gl::clampSafe(static_cast<int>(i / r), 0, count - 1)];
        break;
      }
      default: break;  // mask / vocode handled on the output bins
    }
  }
  // KEEP TRANSIENTS: a sharp rise of the source spectrum (an onset) restarts the partial phases,
  // so attacks stay crisp instead of smearing over the hop
  bool onset = false;
  if (s.transients && sp && specStarted_) {
    double rise = 0, total = 0;
    for (int i = 0; i < count && i < B; ++i) {
      const double d = static_cast<double>(mag[i]) - prevMag_[i];
      if (d > 0) rise += d;
      total += mag[i];
    }
    onset = total > 1e-6 && rise > 0.3 * total;
  }
  for (int i = 0; i < count && i < B; ++i) prevMag_[i] = mag[i];
  specStarted_ = true;
  // place partials into the output bins (L / R), one phase accumulator per unison voice and partial
  const int U = std::clamp(s.unison, 1, 8);
  // J-201: a sample resynthesised here plays 12.5 dB above the same sample in Sample mode, as the
  // source format's spectral oscillator does (measured on three library samples: +12.2..+12.6 dB);
  // it was 13.5 dB below it.
  // J-203t: with the centre-referenced bins below (imported law) partials between bins no longer
  // cancel; the level comes down 5.4 dB to match (measured on four library samples at five keys,
  // Plasma was 4.9..5.6 dB above the original once the cancellation was gone)
  const float norm = 0.5f * N * 0.5f * (sp ? 0.6f * 18.8f * (s.law ? 0.537f : 1.f) : 1.f) / std::sqrt(static_cast<float>(U));
  // J-201: the band limits use the filter cutoff scale (0 = 8 Hz .. 1 = 22 kHz, as the import writes
  // them); a linear fraction of the oversampled Nyquist silenced imported spectral oscillators.
  const float lo = s.sLo <= 0.f ? 0.f : static_cast<float>(cutoffHz(s.sLo));
  const float hi = s.sHi >= 1.f ? static_cast<float>(s.srv) : std::max(lo + 1.f, static_cast<float>(cutoffHz(s.sHi)));
  const float cut = s.sCut;
  // imported: the band limits apply to the sample's own frequencies, so they follow the key (measured
  // against the reference: a 387 Hz low limit leaves a piano sample untouched at its base note and
  // three octaves below, a 2 kHz limit takes the same 41 dB off at both)
  const float bandScale = sp && s.law ? static_cast<float>(std::exp2((60.0 - s.pitch) / 12.0)) : 1.f;
  const float shiftMul = s.law ? std::exp2(cut * -(100.f / 12.f)) : std::exp2(cut * -4.f);
  const bool useFlex = s.law && s.src && s.src->hasSpecFlex;
  for (int u = 0; u < U; ++u) {
    const float r = std::exp2(s.det[u] / 12.f);
    float* ph = sphase_.get() + static_cast<size_t>(u) * B;
    // K-398: advance the phase-lock reference partial even when FreqLo mutes bin 1,
    // otherwise ph[0] freezes at 0 and silences/destroys all higher locked partials.
    if (s.phaseLock && count > 0 && frq[0] > 0) {
      if (onset) ph[0] = 0;
      ph[0] += static_cast<float>(kPi2 * frq[0] * r * H / s.srv);
      if (ph[0] > 1e4f) ph[0] = std::fmod(ph[0], static_cast<float>(kPi2));
    }
    for (int i = 0; i < count; ++i) {
      const float f = frq[i] * r;
      if (f <= 0 || f >= s.srv * 0.49) continue;
      float a = mag[i] * norm;
      // spectral filter: band limits FreqLo..FreqHi hard-gate partials independent of SpecFltShift (CUT);
      // CUT shifts only the drawable flex response, mixed by MIX.
      const float fs = frq[i] * bandScale * (sp && s.law ? 1.f : r) * (s.law ? 1.f : shiftMul);
      if (s.law && (fs < lo || fs > hi)) continue;
      float flt = (fs >= lo && fs <= hi) ? 1.f : 0.f;
      if (useFlex && flt > 0.f) {
        // Imported law (K-398): drawable spectral filter on the cutoffNorm(8 Hz..22 kHz) axis, shifted by
        // +-65% of the axis via SpecFltShift (cut in -1..1), gain = (2*v)^3.
        const float xf = std::clamp(static_cast<float>(cutoffNorm(std::max(8.0, static_cast<double>(f)))) - 0.65f * cut, 0.f, 1.f);
        const float vf = remapAt(s.src->remap[0], xf);
        flt *= 8.f * vf * vf * vf;
      }
      a *= lerpf(1.f, flt, s.sMix);
      if (a < 1e-7f) continue;
      if (!(s.phaseLock && i == 0)) {
        if (onset) ph[i] = 0;
        ph[i] += static_cast<float>(kPi2 * f * H / s.srv);
        // PHASE LOCK: partials keep their phase relation to the lowest one (holds the waveform shape)
        if (s.phaseLock && i > 0 && frq[0] > 0) ph[i] = std::fmod(ph[0] * frq[i] / frq[0], static_cast<float>(kPi2));
        if (ph[i] > 1e4f) ph[i] = std::fmod(ph[i], static_cast<float>(kPi2));
      }
      const float bin = f * N / static_cast<float>(s.srv);
      const int b0 = static_cast<int>(bin);
      if (b0 < 1 || b0 + 1 >= N / 2) continue;
      if (s.law && f > 20000.f) continue;  // K-398 probe matrix: partials shifted past 20 kHz leave the reference
      const float fr = bin - static_cast<float>(b0);
      // imported law: the frame is referenced to its centre, so neighbouring bins alternate in sign;
      // a partial between two bins then keeps its level instead of cancelling under the window
      // (fitted and verified against the reference's output: the level stays within 3 dB from
      // three octaves below to two above the sample's own pitch, where same-sign bins moved it 9 dB)
      const float sg0 = s.law && (b0 & 1) ? -1.f : 1.f, sg1 = s.law ? -sg0 : sg0;
      const cpx c = std::polar(a, ph[i]) * sg0;
      if (stereo && i < B) {
        // the gains stay within 4x the mid magnitude (a channel with the mid near zero)
        const cpx cr = std::polar(a * std::min(4.f, sgr_[i]), ph[i] + sdp_[i]) * sg0;
        const cpx cl = c * std::min(4.f, sgl_[i]);
        XL[b0] += cl * (1 - fr) * s.pl[u];
        XL[b0 + 1] += cl * (fr * sg1 * sg0) * s.pl[u];
        XR[b0] += cr * (1 - fr) * s.pr[u];
        XR[b0 + 1] += cr * (fr * sg1 * sg0) * s.pr[u];
        continue;
      }
      XL[b0] += c * (1 - fr) * s.pl[u];
      XL[b0 + 1] += c * (fr * sg1 * sg0) * s.pl[u];
      XR[b0] += c * (1 - fr) * s.pr[u];
      XR[b0 + 1] += c * (fr * sg1 * sg0) * s.pr[u];
    }
  }
  // mask / vocode from another source (its recent output)
  for (int k = 0; k < 2; ++k) {
    const int m = modes[k];
    // K-398 probe matrix: an imported vocoder whose modulator is switched off plays nothing (at any amount)
    if (s.law && m >= 98 && m <= 103 && !(s.fmActive & (1u << ((m - 92) % 6)))) {
      std::fill(XL, XL + N, cpx(0, 0));
      std::fill(XR, XR + N, cpx(0, 0));
      continue;
    }
    if (m < 92 || m > 103 || amt[k] <= 1e-6f) continue;
    cpx* Y = sy_.get();
    for (int i = 0; i < N; ++i) {
      const float w = 0.5f - 0.5f * std::cos(static_cast<float>(kPi2) * i / N);
      Y[i] = cpx(fmRing_[static_cast<size_t>((fmPos_ + i) & (N - 1))] * w, 0);
    }
    fft2048().forward(Y);
    float ymax = 1e-9f;
    for (int b = 1; b < N / 2; ++b) ymax = std::max(ymax, std::abs(Y[b]));
    for (int b = 1; b < N / 2; ++b) {
      const float g = std::abs(Y[b]) / ymax;
      // K-398: vocode passes the carrier at unity under the modulator's strongest bin (was 4x: imported vocoded
      // patches came out 9-11 dB loud against the reference)
      const float mm = m <= 97 ? lerpf(1.f, g, amt[k]) : lerpf(1.f, g * (s.law ? 1.f : 4.f), amt[k]);
      XL[b] *= mm, XR[b] *= mm;
    }
  }
  for (int b = 1; b < N / 2; ++b) {
    XL[N - b] = std::conj(XL[b]);
    XR[N - b] = std::conj(XR[b]);
  }
  XL[0] = XR[0] = XL[N / 2] = XR[N / 2] = cpx(0, 0);
  fft2048().inverse(XL);
  fft2048().inverse(XR);
  // shift the overlap buffer by one hop, add the new windowed frame
  float* oL = ola_.get();
  float* oR = ola_.get() + N;
  std::memmove(oL, oL + H, sizeof(float) * (N - H));
  std::memmove(oR, oR + H, sizeof(float) * (N - H));
  std::fill(oL + N - H, oL + N, 0.f);
  std::fill(oR + N - H, oR + N, 0.f);
  for (int i = 0; i < N; ++i) {
    const float w = 0.5f - 0.5f * std::cos(static_cast<float>(kPi2) * i / N);
    oL[i] += XL[i].real() * w * 0.5f;
    oR[i] += XR[i].real() * w * 0.5f;
  }
  olaPos_ = 0;
}

void OscVoice::spectral(const OscSet& s, const float* fm, float& l, float& r) {
  // keep the mask / vocode source (first FM-style source of the warp slots)
  int src = 0;
  for (int m : {s.w1, s.w2})
    if (m >= 92 && m <= 103) src = (m - 92) % 6;
  fmRing_[static_cast<size_t>(fmPos_)] = fm[src];
  fmPos_ = (fmPos_ + 1) & 2047;
  if (olaPos_ >= 512) spectralHop(s);
  float xl = ola_[static_cast<size_t>(olaPos_)], xr = ola_[static_cast<size_t>(2048 + olaPos_)];
  ++olaPos_;
  if (s.law && !s.transients && specOnT_ < 0.11) {
    const double u = specOnT_ * 1000.0;
    const int i = static_cast<int>(u);
    const float f = static_cast<float>(u - i);
    const float g = kSpecOnset.g[i] + (kSpecOnset.g[std::min(i + 1, SpecOnset::kPts - 1)] - kSpecOnset.g[i]) * f;
    xl *= g, xr *= g;
    specOnT_ += 1.0 / s.srv;
  }
  // time-domain warps that also apply to spectral oscillators
  const int modes[2] = {s.w1, s.w2};
  const float amt[2] = {s.a1, s.a2};
  for (int k = 0; k < 2; ++k) {
    const int m = modes[k];
    const float a = std::clamp(amt[k], 0.f, 1.f);
    if (m >= 19 && m <= 32 && s.law) {
      xl = warpShapeLaw(m, a, xl), xr = warpShapeLaw(m, a, xr);
      continue;
    }
    if (m == 17 && s.law && a <= 1e-6f) {  // K-398 probe matrix: the reference's spectral low pass at 0 is closed
      xl = xr = 0;
      continue;
    }
    if (m == 17 || m == 18) {
      // K-398: apply one-pole LPF / HPF warp on spectral oscillator output (previously skipped).
      const double fc = s.law ? std::min(m == 17 ? 47.3 * std::exp2(9.75 * a) : 56.9 * std::exp2(9.15 * a), 0.45 * s.srv)
                              : std::min(20000.0 * std::pow(0.001, m == 17 ? a : 1.0 - a), 0.45 * s.srv);
      const float c = static_cast<float>(1.0 - std::exp(-kPi2 * fc / s.srv));
      postZ_[k][0] += (xl - postZ_[k][0]) * c;
      postZ_[k][1] += (xr - postZ_[k][1]) * c;
      if (m == 17) xl = postZ_[k][0], xr = postZ_[k][1];
      else xl -= postZ_[k][0], xr -= postZ_[k][1];
      continue;
    }
    if (a <= 1e-6f) continue;
    if (m >= 19 && m <= 32) {
      float st = 0;
      xl = lerpf(xl, shapeSample(warpDistMode(m), xl, a, 0, nullptr, nullptr, st), std::min(1.f, a * 4));
      xr = lerpf(xr, shapeSample(warpDistMode(m), xr, a, 0, nullptr, nullptr, st), std::min(1.f, a * 4));
    } else if (m >= 58 && m <= 63) {
      const int fms = fmSourceOf(m);
      if (s.law && !(s.fmActive & (1u << fms))) continue;
      const float g = s.law ? (1.f + 2.f * a * fm[fms]) : (1.f - a + a * (fm[fms] * 0.5f + 0.5f));
      xl *= g, xr *= g;
    } else if ((m >= 64 && m <= 69) || (m >= 33 && m <= 57)) {  // RM; FM / PD approximated as ring modulation
      const int fms = fmSourceOf(m);
      const bool rmNonOsc = m >= 64 && m <= 69 && fms >= 2;
      if (s.law && m != 57 && !rmNonOsc && !(s.fmActive & (1u << fms))) continue;
      const float g = s.law ? (1.f - a + 2.f * a * fm[fms]) : (1.f - a + a * fm[fms]);
      xl *= g, xr *= g;
    }
  }
  l += xl;
  r += xr;
  dispPos_ = specPos_;
}

// ------------------------------------------------------------------ per sample
void OscVoice::tick(const OscSet& s, const float* fm, float& l, float& r, float& mono,
                    const float* fmUniA, int fmUniAC, const float* fmUniB, int fmUniBC) {
  l = r = mono = 0;
  if (!s.on || finished_) return;
  float monoWt = 0, monoSmp = 0;
  switch (s.type) {
    case OscSample:
    case OscMultisample: {
      samplePlay(s, fm, l, r, monoSmp);
      break;
    }
    case OscGranular: granular(s, fm, l, r); break;
    case OscSpectral: spectral(s, fm, l, r); break;
    default: {
      if (!s.mip) return;
      if (s.vitalSpecType > 0) updateVitalSpecFrame(s);
      const int fmU = (s.unison & 1) ? (s.unison / 2) : 0;
      const bool perVoiceFm = s.law && ((fmUniA && fmUniAC > 1) || (fmUniB && fmUniBC > 1));
      for (int u = 0; u < s.unison; ++u) {
        float fmV[6];
        const float* fmUse = fm;
        if (perVoiceFm) {
          for (int k = 0; k < 6; ++k) fmV[k] = fm[k];
          if (fmUniA && fmUniAC > 1) fmV[0] = fmUniA[u % fmUniAC];
          if (fmUniB && fmUniBC > 1) fmV[1] = fmUniB[u % fmUniBC];
          fmUse = fmV;
        }
        if (s.phaseRamp != 0) phase_[u] = frac(phase_[u] + s.phaseRamp);  // K-485: a modulated initial phase, live
        const float x = wavetableSample(s, u, phase_[u], s.inc[u], fmUse);
        if (u == fmU) monoWt = x;
        l += x * s.pl[u];
        r += x * s.pr[u];
      }
      dispPos_ = s.wtPos;
      break;
    }
  }
  if (s.type != OscWavetable) {  // filter / shaper / AM / RM warps for the sample-based types
    const int modes[2] = {s.w1, s.w2};
    const float amt[2] = {s.a1, s.a2};
    for (int k = 0; k < 2 && s.type != OscSpectral; ++k) {
      const int m = modes[k];
      const float a = std::clamp(amt[k] + (s.type == OscGranular ? grainWarp_[k] : 0.f), 0.f, 1.f);  // + the grains' random warp
      if (m >= 19 && m <= 32 && s.law) {
        // a mapped multisample meets the shaper before its fixed zone gain
        const float g = s.type == OscMultisample && s.msLaw ? kMsGain : 1.f;
        l = warpShapeLaw(m, a, l / g) * g, r = warpShapeLaw(m, a, r / g) * g;
        continue;
      }
      if (m <= 0 || a <= 1e-6f) continue;
      if (m == 17 || m == 18) {
        const double fc = s.law ? std::min(m == 17 ? 47.3 * std::exp2(9.75 * a) : 56.9 * std::exp2(9.15 * a), 0.45 * s.srv)
                                : std::min(20000.0 * std::pow(0.001, m == 17 ? a : 1.0 - a), 0.45 * s.srv);
        const float c = static_cast<float>(1.0 - std::exp(-kPi2 * fc / s.srv));
        postZ_[k][0] += (l - postZ_[k][0]) * c;
        postZ_[k][1] += (r - postZ_[k][1]) * c;
        if (m == 17) l = postZ_[k][0], r = postZ_[k][1];
        else l -= postZ_[k][0], r -= postZ_[k][1];
      } else if (m >= 19 && m <= 32) {
        float st = 0;
        l = lerpf(l, shapeSample(warpDistMode(m), l, a, 0, nullptr, nullptr, st), std::min(1.f, a * 4));
        r = lerpf(r, shapeSample(warpDistMode(m), r, a, 0, nullptr, nullptr, st), std::min(1.f, a * 4));
      } else if (m >= 58 && m <= 63) {
        const int fms = fmSourceOf(m);
        if (s.law && !(s.fmActive & (1u << fms))) continue;
        const float g = s.law ? (1.f + 2.f * a * fm[fms]) : (1.f - a + a * (fm[fms] * 0.5f + 0.5f));
        l *= g, r *= g;
      } else if (m >= 64 && m <= 69) {
        const int fms = fmSourceOf(m);
        if (s.law && fms < 2 && !(s.fmActive & (1u << fms))) continue;
        const float g = s.law ? (1.f - a + 2.f * a * fm[fms]) : (1.f - a + a * fm[fms]);
        l *= g, r *= g;
      }
    }
  }
  // K-398: imported unison wavetable and multisample modulators feed a single primary voice (without pan or
  // unison stack boost) into the FM/RM/PD bus so carrier modulation depth stays independent of unison count.
  mono = (s.law && s.type == OscWavetable && s.unison > 1)   ? monoWt
         : (s.law && s.type == OscMultisample && s.msLaw && s.unison > 1) ? monoSmp
                                                             : (l + r) * 0.5f;
  lastMono_ = mono;
}

// ------------------------------------------------------------------ sub / noise
float SubVoice::tick(int shape, double inc, bool law) {
  const double p = ph;
  ph += inc;
  if (ph >= 1) ph -= std::floor(ph);
  const double dt = std::min(0.5, std::fabs(inc));
  auto blep = [&](double t) {
    if (t < dt) {
      t /= dt;
      return t + t - t * t - 1.0;
    }
    if (t > 1.0 - dt) {
      t = (t - 1.0) / dt;
      return t * t + t + t + 1.0;
    }
    return 0.0;
  };
  if (law) {
    // Imported shapes (fitted and verified against the reference's output, per harmonic):
    // the sine and round rect start downward (the round rect plays as a sine), the triangle starts
    // at zero going down at the sine's loudness, the saw is 1.14x with a -0.105 offset, the square
    // is 0.68x starting low, the pulse is 0.743x, low for the first 27.2 % of the cycle.
    switch (shape) {
      case SubTriangle: {
        const double q = frac(p + 0.75);
        return static_cast<float>(1.22 * (q < 0.5 ? q * 4 - 1 : 3 - q * 4));
      }
      case SubSaw: return static_cast<float>(1.1436 * (2 * p - 1 - blep(p)) - 0.105);
      case SubSquare: {
        double v = p < 0.5 ? -1.0 : 1.0;
        v -= blep(p);
        v += blep(frac(p + 0.5));
        return static_cast<float>(v * 0.6802);
      }
      case SubPulse: {
        constexpr double w = 0.272;
        double v = p < w ? -1.0 : 1.0;
        v -= blep(p);
        v += blep(frac(p + 1.0 - w));
        return static_cast<float>(v * 0.743);
      }
      default: return static_cast<float>(-std::sin(kPi2 * p));
    }
  }
  switch (shape) {
    case SubRoundRect: return static_cast<float>(std::tanh(std::sin(kPi2 * p) * 3.0) / std::tanh(3.0));
    case SubTriangle: return static_cast<float>(p < 0.5 ? p * 4 - 1 : 3 - p * 4);
    case SubSaw: return static_cast<float>(2 * p - 1 - blep(p));
    case SubSquare: {
      double v = p < 0.5 ? 1.0 : -1.0;
      v += blep(p);
      v -= blep(frac(p + 0.5));
      return static_cast<float>(v);
    }
    case SubPulse: {
      double v = p < 0.25 ? 1.0 : -1.0;
      v += blep(p);
      v -= blep(frac(p + 0.75));
      return static_cast<float>(v * 0.8);
    }
    default: return static_cast<float>(std::sin(kPi2 * p));
  }
}

void NoiseVoice::start(const NoiseSrc* n, const Sample* file, float phase, float rnd, uint32_t seed) {
  const double len = file ? static_cast<double>(file->frames()) : n ? static_cast<double>(n->L.size()) : 0.0;
  uint32_t s = seed ? seed : 7;
  rng = s ^ 0x9e3779b9u;
  if (!rng) rng = 0x51ed27u;
  pos = std::clamp(static_cast<double>(phase) + rnd * rngUni(s), 0.0, 1.0) * len;
  if (pos >= len) pos = 0;
  dir = 1;
  if (file && tap::active()) cover.flush(file), tap::play(file);  // J-219
  lp = 0;
  tz[0][0] = tz[0][1] = tz[1][0] = tz[1][1] = 0;
  done = false;
}

void NoiseVoice::tick(const NoiseSrc* n, const Sample* file, double rate, bool oneShot, float color, float& l, float& r,
                      bool geiger, float geigerColor, double srv, bool whiteLaw, bool linear, bool bounce) {
  l = r = 0;
  if (whiteLaw) {
    // Imported White noise law (K-398): flat-spectrum real-time white noise across 0..Nyquist (avoiding the
    // 44.1 kHz compact-sinc high-frequency rolloff above 16 kHz); scaled for sample-rate invariant audio-band PSD.
    const float amp = static_cast<float>(0.815 * std::sqrt(std::max(8000.0, srv) / 48000.0));
    l = r = rngBi(rng) * amp;
    return;
  }
  if (geiger) {
    // Imported Geiger noise law (K-398): real-time Poisson impulse train with white-spectrum clicks
    // (~12 kHz centroid at 48 kHz) whose density scales with Color (0..1); sample-rate invariant energy.
    const double x = std::clamp(static_cast<double>(geigerColor), 0.0, 1.0);
    const double srScale = std::max(8000.0, srv) / 48000.0;
    const double p = 0.041 * (0.0011 + 0.9989 * std::pow(x, 2.25)) / srScale;
    if (static_cast<double>(rngUni(rng)) < p) {
      const float amp = static_cast<float>(0.94 * srScale);
      l = r = (rngNext(rng) & 1u) ? amp : -amp;
    }
    return;
  }
  if (done) return;
  const float* dl;
  const float* dr;
  int64_t len;
  if (file && file->frames() > 0) {
    dl = file->left.data();
    dr = file->mono() ? dl : file->right.vec().data();
    len = static_cast<int64_t>(file->frames());
  } else if (n && !n->L.empty()) {
    dl = n->L.data();
    dr = n->R.empty() ? dl : n->R.data();
    len = static_cast<int64_t>(n->L.size());
  } else {
    return;
  }
  // J-140: band-limited read (was linear), wrapping like the position does.
  const pitch::SincTable& tab = pitch::table(pitch::Quality::Compact);
  auto wrapRead = [&](const float* d) {
    float o;
    pitch::readWith<1>(
        [d, len](int64_t k, int) {
          k %= len;
          return d[k < 0 ? k + len : k];
        },
        pos, std::fabs(rate), tab, &o);
    return o;
  };
  if (file && dl == file->left.data()) cover.at(file, pos);  // J-219
  // K-398: the imported law reads the noise file slower than real time by 4-point Hermite interpolation (measured on the default
  // noise, keys 36 / 48 / 60: the reference keeps the images above the band, nulls -5.6 -> -13.8 dB; a band-limited read loses them)
  auto linRead = [&](const float* d) {
    const double fl = std::floor(pos);
    int64_t k = static_cast<int64_t>(fl) % len;
    if (k < 0) k += len;
    const float f = static_cast<float>(pos - fl);
    const float xm = d[(k + len - 1) % len], x0 = d[k], x1 = d[(k + 1) % len], x2 = d[(k + 2) % len];
    const float c1 = 0.5f * (x1 - xm), c2 = xm - 2.5f * x0 + 2.f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;  // 4-point Hermite
  };
  const bool herm = linear && std::fabs(rate) <= 1.0;  // (faster reads keep the band-limited read: nzk72 / nzk84)
  float xl = herm ? linRead(dl) : wrapRead(dl);
  float xr = dr == dl ? xl : (herm ? linRead(dr) : wrapRead(dr));
  const double dlen = static_cast<double>(len);
  if (bounce && !oneShot && len > 1) {
    pos += rate * dir;
    if (pos >= dlen - 1.0) {
      pos = std::max(0.0, (dlen - 1.0) - (pos - (dlen - 1.0)));
      dir = -1;
    } else if (pos < 0.0) {
      pos = std::min(dlen - 1.0, -pos);
      dir = 1;
    }
  } else {
    pos += rate;
    if (pos >= dlen) {
      if (oneShot || (n && !n->loop && !file)) done = true;
      pos = std::fmod(pos, dlen);
    }
  }
  // colour: tilt (dark < 0 < bright)
  if (color != 0) {
    const float c = 0.15f;
    lp += ((xl + xr) * 0.5f - lp) * c;
    if (color < 0) {
      xl = lerpf(xl, lp, -color), xr = lerpf(xr, lp, -color);
    } else {
      xl = xl + (xl - lp) * color, xr = xr + (xr - lp) * color;
    }
  }
  l = xl;
  r = xr;
}

}  // namespace gl::packs::plasma
