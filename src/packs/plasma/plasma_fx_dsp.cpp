// Gridline — "plasma" pack: the effect modules (Plasma's own designs):
// distortion, flanger, phaser, chorus, delay, compressor (single / multiband
// with upward compression), reverb (plate / hall / vintage / abyss / space),
// two-band EQ, filter, hyper / dimension, frequency shifter, convolution,
// utility and the band splitters' crossovers. Memory is allocated on the UI
// thread (makeFxBank); processing never allocates.
#include <algorithm>
#include <cmath>
#include <cstring>
#include "plasma_dsp.h"
#include "../../core/ClampSafe.h"
#include "../../engine/LoopHold.h"

namespace gl::packs::plasma {

// ------------------------------------------------------------------ LR4 crossover
void Lr4::set(double sr, double f) {
  const double w = std::tan(3.14159265358979 * gl::clampSafe(f, 10.0, sr * 0.45) / sr);
  const double w2 = w * w, r = std::sqrt(2.0) * w, d = 1 + r + w2;
  b0 = w2 / d, b1 = 2 * w2 / d, b2 = w2 / d;
  hb0 = 1 / d, hb1 = -2 / d, hb2 = 1 / d;
  a1 = 2 * (w2 - 1) / d, a2 = (1 - r + w2) / d;
}
void Lr4::split(int c, double x, double& lo, double& hi) {
  auto bq = [&](double v, double (&z)[2], double c0, double c1, double c2) {
    const double y = c0 * v + z[0];
    z[0] = c1 * v - a1 * y + z[1];
    z[1] = c2 * v - a2 * y;
    return y;
  };
  lo = bq(bq(x, lz[0][c], b0, b1, b2), lz[1][c], b0, b1, b2);
  hi = bq(bq(x, hz[0][c], hb0, hb1, hb2), hz[1][c], hb0, hb1, hb2);
}

float fxDistTable(int mode, float drive, float x);  // plasma_fxdist_dsp.cpp

namespace {
double dbToGainF(double db) { return std::pow(10.0, db / 20.0); }
// the imported convolution's level: the impulse peak-normalised to this
constexpr double kIrLevel = 0.125;
// compressor laws (J-203c, measured): threshold offset against the peak (dB), attack time scale
constexpr double kCompThrOfs = 8.4, kCompAtkScale = 0.33;
// multiband detector (J-203d): running-mean time constant (ms) and its reading offset (dB)
constexpr double kMbRmsMs = 3.0, kMbOfsDb = 9.5;
// hyper (J-203h, measured on the reference with deterministic white noise, impulse responses per 21 ms window):
// voices per side for UNISON 0..7, the voice gain, the wet path's 2-pole low cut, the LFO rate law
constexpr int kHyperSide[8] = {0, 0, 1, 2, 3, 5, 5, 7};
constexpr float kHyperVoice = 0.97f;
constexpr double kHyperHpHz = 253.0, kHyperHpQ = 0.75;
// J-203k, measured per voice on the source (detune 10 %, voice delays tracked by cross-correlation every
// 40 ms, unison 2 .. 7): every voice starts at a fixed sweep phase and runs at its own rate multiple,
// different on the left and the right (that is where the width at small detune comes from); voices are
// added in this order as UNISON rises. Phase 0 is the longest delay.
constexpr double kHyperPh0[2][7] = {{0.051, 0.697, 0.114, 0.356, 0.063, 0.531, 0.199},
                                    {0.293, 0.528, 0.235, 0.494, 0.580, 0.315, 0.189}};
constexpr double kHyperRate[2][7] = {{0.94, 1.006, 0.862, 0.695, 1.24, 1.47, 0.58},
                                     {0.976, 0.874, 1.066, 0.737, 1.40, 1.59, 0.61}};
// K-398: imported Hyper rate multiples measured across Unison 2..7 on white noise (voice gain keeps J-203h's 0.97).
constexpr double kHyperRateImp[2][7] = {{0.980, 1.080, 0.877, 1.290, 0.722, 1.470, 0.570},
                                        {1.030, 0.928, 1.080, 0.773, 1.440, 0.619, 1.700}};

struct Line {  // fractional delay line inside the unit's pool
  float* b = nullptr;
  int n = 1, w = 0;
  void bind(float*& pool, int len) {
    b = pool;
    n = std::max(4, len);
    pool += n;
    w = 0;
  }
  void clear() {
    if (b) std::fill(b, b + n, 0.f);
    w = 0;
  }
  void push(float x) {
    w = w + 1 >= n ? 0 : w + 1;
    b[w] = x;
  }
  float tap(float d) const {  // linear
    d = gl::clampSafe(d, 1.f, static_cast<float>(n - 3));
    int i = static_cast<int>(d);
    const float fr = d - static_cast<float>(i);
    int a = w - i;
    if (a < 0) a += n;
    int c = a - 1;
    if (c < 0) c += n;
    return b[a] + (b[c] - b[a]) * fr;
  }
  float tapCubic(float d) const {
    d = gl::clampSafe(d, 2.f, static_cast<float>(n - 4));
    const int i = static_cast<int>(d);
    const float t = d - static_cast<float>(i);
    auto at = [&](int k) {
      int j = w - k;
      while (j < 0) j += n;
      return b[j];
    };
    const float y0 = at(i - 1), y1 = at(i), y2 = at(i + 1), y3 = at(i + 2);
    const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + y1;
  }
  // first-order allpass (Thiran) interpolation: flat magnitude, so a recirculating line loses no highs
  float tapAp(float d, float& y1) const {
    d = gl::clampSafe(d, 2.f, static_cast<float>(n - 4));
    const int i = static_cast<int>(d - 0.5f);
    const float D = d - static_cast<float>(i), a = (1.f - D) / (1.f + D);
    int j0 = w - i;
    if (j0 < 0) j0 += n;
    const int j1 = j0 > 0 ? j0 - 1 : n - 1;
    const float y = a * b[j0] + b[j1] - a * y1;
    y1 = y;
    return y;
  }
  float tapInt(int d) const {
    d = gl::clampSafe(d, 1, n - 1);
    int a = w - d;
    if (a < 0) a += n;
    return b[a];
  }
};
struct Op1 {
  float z = 0, a = 0;
  void lp(double sr, double hz) { a = static_cast<float>(std::exp(-kPi2 * gl::clampSafe(hz, 1.0, sr * 0.49) / sr)); }
  float run(float x) { return z = x + (z - x) * a; }
};
struct Bq2 {
  double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1[2]{}, z2[2]{};
  void set(int kind, double sr, double hz, double q, double db) {  // 0 LS, 1 peak, 2 HS, 3 HP, 4 LP, 5 BP
    const double A = std::pow(10.0, db / 40.0), w = kPi2 * gl::clampSafe(hz, 10.0, sr * 0.49) / sr;
    const double cw = std::cos(w), sw = std::sin(w), al = sw / (2 * std::max(0.05, q)), sq = 2 * std::sqrt(A) * al;
    double B0, B1, B2, A0, A1, A2;
    switch (kind) {
      case 0: B0 = A * ((A + 1) - (A - 1) * cw + sq), B1 = 2 * A * ((A - 1) - (A + 1) * cw), B2 = A * ((A + 1) - (A - 1) * cw - sq);
        A0 = (A + 1) + (A - 1) * cw + sq, A1 = -2 * ((A - 1) + (A + 1) * cw), A2 = (A + 1) + (A - 1) * cw - sq; break;
      case 2: B0 = A * ((A + 1) + (A - 1) * cw + sq), B1 = -2 * A * ((A - 1) + (A + 1) * cw), B2 = A * ((A + 1) + (A - 1) * cw - sq);
        A0 = (A + 1) - (A - 1) * cw + sq, A1 = 2 * ((A - 1) - (A + 1) * cw), A2 = (A + 1) - (A - 1) * cw - sq; break;
      case 3: B0 = (1 + cw) / 2, B1 = -(1 + cw), B2 = (1 + cw) / 2, A0 = 1 + al, A1 = -2 * cw, A2 = 1 - al; break;
      case 4: B0 = (1 - cw) / 2, B1 = 1 - cw, B2 = (1 - cw) / 2, A0 = 1 + al, A1 = -2 * cw, A2 = 1 - al; break;
      case 5: B0 = al, B1 = 0, B2 = -al, A0 = 1 + al, A1 = -2 * cw, A2 = 1 - al; break;
      default: B0 = 1 + al * A, B1 = -2 * cw, B2 = 1 - al * A, A0 = 1 + al / A, A1 = -2 * cw, A2 = 1 - al / A; break;
    }
    b0 = B0 / A0, b1 = B1 / A0, b2 = B2 / A0, a1 = A1 / A0, a2 = A2 / A0;
  }
  // A 2-pole Butterworth-style high-pass (as kind 3) without set()'s 10 Hz floor, for sub-audio corners.
  void setHpLow(double sr, double hz, double q) {
    const double w = kPi2 * gl::clampSafe(hz, 0.1, sr * 0.49) / sr, cw = std::cos(w), al = std::sin(w) / (2 * std::max(0.05, q)), A0 = 1 + al;
    b0 = (1 + cw) / 2 / A0, b1 = -(1 + cw) / A0, b2 = (1 + cw) / 2 / A0, a1 = -2 * cw / A0, a2 = (1 - al) / A0;
  }
  float run(int c, float x) {
    const double y = b0 * x + z1[c];
    z1[c] = b1 * x - a1 * y + z2[c];
    z2[c] = b2 * x - a2 * y;
    return static_cast<float>(y);
  }
  void clear() { z1[0] = z1[1] = z2[0] = z2[1] = 0; }
};
struct Ap1 {  // first-order allpass
  float z = 0;
  float run(float x, float a) {
    const float y = a * x + z;
    z = x - a * y;
    return y;
  }
};
struct ApD {  // delay allpass (Schroeder)
  Line l;
  float run(float x, float g, float d) {
    const float v = l.tap(d);
    const float in = x + g * v;
    l.push(in);
    return v - g * in;
  }
};
// first-order high shelf: gain 1 at DC, G at high frequencies, centred on K = tan(pi fc / sr)
struct Shelf1 {
  float b0 = 1, b1 = 0, a1 = 0, z = 0;
  void set(double K, double G) {
    const double sg = std::sqrt(std::max(1e-6, G)), a0 = 1 / sg + K;
    b0 = static_cast<float>((sg + K) / a0), b1 = static_cast<float>((K - sg) / a0), a1 = static_cast<float>((K - 1 / sg) / a0);
  }
  float run(float x) {
    const float y = b0 * x + z;
    z = b1 * x - a1 * y;
    return y;
  }
};
// gain plus nine first-order high shelves an octave apart (63 Hz .. 16 kHz): a smooth measured tone
// curve (J-203f). db[0] is the gain below the first corner, db[k] the step at corner k.
struct ShelfEq {
  static constexpr int kN = 9;
  double g = 1, b0[kN]{}, b1[kN]{}, a1[kN]{}, z[kN][2]{};
  float last[kN + 1]{};
  bool valid = false;
  void set(double sr, const float* db) {
    if (valid && std::equal(db, db + kN + 1, last)) return;
    std::copy(db, db + kN + 1, last);
    valid = true;
    g = std::pow(10.0, db[0] / 20.0);
    for (int k = 0; k < kN; ++k) {
      const double fc = std::min(62.99 * std::exp2(k), sr * 0.45), K = std::tan(3.14159265358979 * fc / sr);
      const double sg = std::pow(10.0, db[k + 1] / 40.0), a0 = 1 / sg + K;
      b0[k] = (sg + K) / a0, b1[k] = (K - sg) / a0, a1[k] = (K - 1 / sg) / a0;
    }
  }
  float run(int c, float x) {
    double y = x * g;
    for (int k = 0; k < kN; ++k) {
      const double o = b0[k] * y + z[k][c];
      z[k][c] = b1[k] * y - a1[k] * o;
      y = o;
    }
    return static_cast<float>(y);
  }
  void clear() {
    for (auto& v : z) v[0] = v[1] = 0;
  }
};
#include "plasma_fx_reverb_tone.inc"
#include "plasma_fx_reverb_law.inc"
double lfoBeats(double norm) { return lfoRateDivisionBeats(static_cast<int>(std::lround(std::clamp(norm, 0.0, 1.0) * (lfoRateDivisionCount() - 1)))); }
float triLfo(double ph) {
  ph -= std::floor(ph);
  return static_cast<float>(ph < 0.5 ? ph * 4 - 1 : 3 - ph * 4);
}
// Hilbert pair (two allpass chains, 90 degrees apart over the audio band)
struct Hilbert {  // two chains of allpasses in z^-2 whose outputs stay 90 degrees apart (about 20 Hz .. 20 kHz)
  struct Ap2 {
    float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    float run(float x, float c) {  // y = c (x + y[n-2]) - x[n-2]
      const float y = c * (x + y2) - x2;
      x2 = x1, x1 = x, y2 = y1, y1 = y;
      return y;
    }
  };
  Ap2 a[4], b[4];
  float prevB = 0;
  void run(float x, float& i, float& q) {
    static const float ca[4] = {0.6923878f, 0.9360654f, 0.9882295f, 0.9987488f};
    static const float cb[4] = {0.4021921f, 0.8561711f, 0.9722910f, 0.9952885f};
    float u = x, v = x;
    for (int k = 0; k < 4; ++k) {
      u = a[k].run(u, ca[k] * ca[k]);
      v = b[k].run(v, cb[k] * cb[k]);
    }
    i = u;
    q = prevB;
    prevB = v;
  }
  // the same pair with the one-sample delay on the first chain: 90 degrees at every frequency (the imported
  // frequency shifter and Plasma's own since K-611; run() keeps the shifters saved before as they always sounded)
  void runQuad(float x, float& i, float& q) {
    static const float ca[4] = {0.6923878f, 0.9360654f, 0.9882295f, 0.9987488f};
    static const float cb[4] = {0.4021921f, 0.8561711f, 0.9722910f, 0.9952885f};
    float u = x, v = x;
    for (int k = 0; k < 4; ++k) {
      u = a[k].run(u, ca[k] * ca[k]);
      v = b[k].run(v, cb[k] * cb[k]);
    }
    i = prevB;
    prevB = u;
    q = v;
  }
};
}  // namespace

// ------------------------------------------------------------------ the unit
class FxUnit {
 public:
  double sr = 48000;
  // imported reverb / delay mode 2: samples of silence in and out so far; asleep after 32 ms of it
  int quietRun = 0;
  bool quietAsleep = false, quietPass = false;
  // imported distortion output / compressor dry share: two-stage fade-in from the first input (r21)
  bool fadePass = false, fadeWait = true;
  double fade1 = 0, fade2 = 0;
  int fadeLeft = -1;  // K-485 round 2: samples still silent after the unit's first input (-1: no input yet)
  int quietPre = 0;       // the reverb's pre-delay in samples (sound in it keeps the unit awake)
  float quietTap[256]{};  // |mode-2 L tap| per sample of the chunk being checked (it counts as sound too)
  std::vector<float> pool;
  int type = -1;
  float meter = 0;
  // generic modulation phase
  double lfoPh = 0;
  // distortion
  Filter* filt = nullptr;
  std::unique_ptr<Filter> filterMem;
  float shState[2]{}, dsHold[2]{};
  double dsPh = 0, dsv[2][2]{};
  Bq2 dfl;
  // modulation effects
  Line ml[4];
  Ap1 ph[2][32];
  float phFb[2]{};
  Op1 lpw[2], hpw[2];
  // delay
  Line dl[2];
  Bq2 dbp;
  Op1 dhp[2];  // the echo filter's low cut (one pole)
  float dfb[2]{};
  // delay, imported law: band-pass state per line, gliding read times (HQ)
  double dsv1[2]{}, dsv2[2]{}, dTime[2]{-1, -1};
  // reverb (imported law): its lines and state
  Line rx[32];
  RvState rvs;
  // chorus (imported law): per-line delay smoothers, wet filter states
  double chS1[4]{-1, -1, -1, -1}, chS2[4]{}, chLp[2]{}, chBp[2]{};
  // compressor
  Lr4 xo1, xo2;
  float env[3][2]{}, gr[3]{}, mbEnv[3][3]{};
  Line look[2];
  // distortion, imported law: half-band oversampler states (per channel: up 2x, up 4x, down 4x, down 2x; two
  // allpass branches of two sections each), dry delay ring, smoothed drive, filter states, overdrive stages
  struct Aps {
    double x1 = 0, y1 = 0;
    double run(double x, double c) {
      const double y = c * x + x1 - c * y1;
      x1 = x, y1 = y;
      return y;
    }
  };
  Aps dHb[2][4][2][2];  // [ch][stage][branch][section]
  double hbPrev[2][2]{};  // the decimators' delayed odd sample
  float dRing[2][8]{}, wRing[2][8]{};
  int dRingW = 0;
  double dDrv = -1, dHold[2]{}, dsvLp[2]{}, dsvBp[2]{}, dsvHp[2]{}, odEnv[16]{};
  int dHoldN = 0;
  Bq2 odHp[16][2];
  // compressor, imported law: over-threshold envelope (dB), makeup glide, output DC blocker, limiter peak hold;
  // the makeup waits (cWait) until cDel samples after the first input, then glides in from 0 (r21)
  double cOver = 0, cMk = -1, cDc[2]{}, cHold = 0, cV = 0;
  bool cWait = false;
  int cDel = -1;
  int cHoldN = 0, cLimMode = -1;
  // reverb
  Line rv[8], pre[2];
  ApD dif[4][2];
  Shelf1 rvLs[8], rvHs[8];
  float rvAp[8]{}, rvG[8]{};
  ShelfEq rvEq;
  double rvMod = 0;
  float rvSh[2]{};
  // eq / utility
  Bq2 eq1, eqMid, eq2, uhp, uhp2, ulp;
  Lr4 ulf;
  // K-427: Vital FX state (multi-voice chorus lines, 3-band OTT RMS/env, bitcrush/downsample, chorus wet filter)
  Line chLines[16];
  Bq2 vChBp[2];
  double vCompEnv[3]{}, vCompP[3]{};
  double vDistHold[2]{}, vDistPh = 0;
  // hyper / dimension
  double hyPh[16]{};
  Bq2 hyHp;
  bool hyInit = false, hyActive = false;
  Bq2 rvBw[4];  // vintage reverb: the wet band ends at 16 kHz
  // bode
  Hilbert hb[2];
  double bodePh = 0;
  Line bd[2];
  ApD blur[2][2];
  // imported laws (plasma_fx_mod_law.inc)
  Ap1 phI[2][36];
  double flTri[2]{-1, -1}, flD[2]{-1, -1}, flLp[2]{}, flBp[2]{};
  Line bl[2][8];
  float blY[2][8]{};
  double blLen = -1, blC = 0;
  float bDry[2][32]{};
  int bDryW = 0;
  double dimD[4]{-1, -1, -1, -1}, dimPh = 0;
  Lr4 xo3;
  double mbP[3]{}, mbE[3]{};
  // convolution (uniform partitions of kPart)
  static constexpr int kPart = 256, kFftN = 512;
  Fft cfft;
  int parts = 0;
  std::vector<cpx> irSpec[2];   // parts * (kFftN/2 + 1)
  std::vector<cpx> fdl[2];      // parts * (kFftN/2 + 1)
  std::vector<cpx> work;
  std::vector<float> inBuf[2], ovl[2], outBuf[2];
  std::vector<float> irHead[2], hist[2];  // first partition, run directly so the wet path has no latency
  int hpos = 0;
  int cpos = 0, fdlPos = 0;
  Line cpre[2];
  Op1 cdamp[2];
  Bq2 ctone;
  bool convReady = false, convUnit = false;

  void clear() {
    std::fill(pool.begin(), pool.end(), 0.f);
    for (auto& l : ml) l.w = 0;
    for (auto& c : ph)
      for (auto& a : c) a.z = 0;
    phFb[0] = phFb[1] = 0;
    for (auto& l : dl) l.w = 0;
    dfb[0] = dfb[1] = 0;
    dsv1[0] = dsv1[1] = dsv2[0] = dsv2[1] = 0;
    dTime[0] = dTime[1] = -1;
    for (int k = 0; k < 4; ++k) chS1[k] = -1, chS2[k] = 0;
    for (auto& l : rx) l.w = 0;
    rvs = RvState{};
    chLp[0] = chLp[1] = chBp[0] = chBp[1] = 0;
    dbp.clear(), dfl.clear(), eq1.clear(), eqMid.clear(), eq2.clear(), uhp.clear(), uhp2.clear(), ulp.clear(), hyHp.clear();
    for (auto& l : chLines) l.w = 0;
    vChBp[0].clear(), vChBp[1].clear();
    for (int b = 0; b < 3; ++b) vCompEnv[b] = vCompP[b] = 0;
    vDistHold[0] = vDistHold[1] = 0;
    vDistPh = 0;
    for (auto& b : rvBw) b.clear();
    hyInit = false, hyActive = false;
    for (auto& e : env) e[0] = e[1] = 0;
    for (auto& c : dHb)
      for (auto& st : c)
        for (auto& b : st)
          for (auto& a : b) a = Aps{};
    hbPrev[0][0] = hbPrev[0][1] = hbPrev[1][0] = hbPrev[1][1] = 0;
    for (auto& r : dRing) std::fill(r, r + 8, 0.f);
    for (auto& r : wRing) std::fill(r, r + 8, 0.f);
    dRingW = 0, dDrv = -1, dHoldN = 0;
    for (int c = 0; c < 2; ++c) dHold[c] = dsvLp[c] = dsvBp[c] = dsvHp[c] = 0;
    for (auto& e : odEnv) e = 0;
    for (auto& st : odHp) st[0].clear(), st[1].clear();
    fadeWait = true, fade1 = fade2 = 0, fadeLeft = -1, cDel = -1, cOver = 0, cMk = -1, cDc[0] = cDc[1] = 0, cHold = 0, cV = 0, cHoldN = 0, cLimMode = -1;
    for (auto& e : mbEnv) e[0] = e[1] = e[2] = 0;
    xo1 = Lr4{}, xo2 = Lr4{}, ulf = Lr4{};
    for (auto& f : rvLs) f.z = 0;
    for (auto& f : rvHs) f.z = 0;
    for (auto& v : rvAp) v = 0;
    rvEq.clear();
    lpw[0].z = lpw[1].z = hpw[0].z = hpw[1].z = 0;
    dhp[0].z = dhp[1].z = 0;
    shState[0] = shState[1] = dsHold[0] = dsHold[1] = 0;
    dsv[0][0] = dsv[0][1] = dsv[1][0] = dsv[1][1] = 0;
    hb[0] = Hilbert{}, hb[1] = Hilbert{};
    for (auto& c : phI)
      for (auto& a : c) a.z = 0;
    for (int c = 0; c < 2; ++c) flTri[c] = flD[c] = -1, flLp[c] = flBp[c] = 0;
    for (auto& c : blY) std::fill(c, c + 8, 0.f);
    blLen = -1, blC = 0;
    for (auto& c : bDry) std::fill(c, c + 32, 0.f);
    bDryW = 0;
    for (auto& d : dimD) d = -1;
    dimPh = 0;
    xo3 = Lr4{};
    for (int b = 0; b < 3; ++b) mbP[b] = mbE[b] = 0;
    if (filterMem) filterMem->reset();
    for (int c = 0; c < 2; ++c) {
      if (!fdl[c].empty()) std::fill(fdl[c].begin(), fdl[c].end(), cpx(0, 0));
      if (!inBuf[c].empty()) std::fill(inBuf[c].begin(), inBuf[c].end(), 0.f);
      if (!hist[c].empty()) std::fill(hist[c].begin(), hist[c].end(), 0.f);
      if (!ovl[c].empty()) std::fill(ovl[c].begin(), ovl[c].end(), 0.f);
      if (!outBuf[c].empty()) std::fill(outBuf[c].begin(), outBuf[c].end(), 0.f);
    }
    cpos = fdlPos = 0;
  }
  // the delay module keeps 32 s per channel (16 beats at 45 BPM with the x1.5 offset); other modules 2 s
  static int delaySecs(int t) { return t == FxDelay ? 32 : 2; }
  // the reverb's pre-delay: up to 2.5 s free or 6 beats synced (3 s at 120 BPM): 8 s; 0.6 s elsewhere
  static int preTenths(int t) { return t == FxReverb ? 80 : 6; }
  // the imported chorus reaches 20.1 ms + 62.5 ms
  static int modMs(int t) { return t == FxChorus ? 90 : 60; }
  void bindLines(int t) {
    float* p = pool.data();
    const int s = static_cast<int>(sr);
    // modulation lines (chorus / flanger / hyper / dimension): 60 ms each, 90 ms for the chorus
    for (auto& l : ml) l.bind(p, s * modMs(t) / 1000 + 8);
    for (auto& l : dl) l.bind(p, s * delaySecs(t) + 8);
    // compressor lookahead 6 ms
    for (auto& l : look) l.bind(p, s / 100 + 8);
    // reverb: 8 lines of up to 0.35 s (size up to 2x shrinks to fit), predelay 0.6 s
    for (auto& l : rv) l.bind(p, s * 35 / 100 + 8);
    for (auto& l : pre) l.bind(p, s * preTenths(t) / 10 + 8);
    for (auto& d : dif)
      for (auto& c : d) c.l.bind(p, s / 40 + 8);
    // bode feedback delay 2 s, blur allpasses 30 ms
    for (auto& l : bd) l.bind(p, s * 2 + 8);
    for (auto& c : blur)
      for (auto& a : c) a.l.bind(p, s * 3 / 100 + 8);
    for (auto& c : bl)
      for (auto& l : c) l.bind(p, s / 50 + 8);
    for (auto& l : cpre) l.bind(p, s + 8);
    // the imported reverb's models (reverb slots only): 8 lines of 1.05 s or more, 24 of 32768 samples
    if (t == FxReverb)
      for (int k = 0; k < 32; ++k) rx[k].bind(p, rxLen(sr, k));
    if (t == FxChorus)
      for (int k = 0; k < 16; ++k) chLines[k].bind(p, s * 60 / 1000 + 8);
  }
  static int rxLen(double sr, int k) { return k < 8 ? std::max(32776, static_cast<int>(sr * 1.05) + 64) : 32776; }
  static size_t poolSize(double sr, int t) {
    const size_t s = static_cast<size_t>(sr);
    return 4 * (s * static_cast<size_t>(modMs(t)) / 1000 + 8) + 2 * (s * static_cast<size_t>(delaySecs(t)) + 8) + 2 * (s / 100 + 8) + 8 * (s * 35 / 100 + 8) + 2 * (s * static_cast<size_t>(preTenths(t)) / 10 + 8) +
           8 * (s / 40 + 8) + 2 * (s * 2 + 8) + 4 * (s * 3 / 100 + 8) + 16 * (s / 50 + 8) + 2 * (s + 8) + 64 + (t == FxReverb ? rxPool(sr) : 0) +
           (t == FxChorus ? 16 * (s * 60 / 1000 + 8) : 0);
  }
  static size_t rxPool(double sr) {
    size_t z = 0;
    for (int k = 0; k < 32; ++k) z += static_cast<size_t>(std::max(4, rxLen(sr, k)));
    return z;
  }
};

FxBank::~FxBank() = default;

namespace {
void buildConv(FxUnit& u, const Aux* aux, int slot, const PluginState& s) {
  // Impulse: file (aux) or a generated one, resampled to the engine rate, shaped by size.
  const int k = fxP(slot, X_P0 + fxParamIndex(FxConvolve, "kParamIr"));
  const int irChoice = k < static_cast<int>(s.params.size()) ? static_cast<int>(std::lround(fxPlain(FxConvolve, fxParamIndex(FxConvolve, "kParamIr"), s.params[static_cast<size_t>(k)]))) : 0;
  std::vector<float> L, R;
  double rate = 48000;
  if (irChoice == 0 && aux && aux->irFile[static_cast<size_t>(slot)]) {
    const Sample& smp = *aux->irFile[static_cast<size_t>(slot)];
    L = smp.left;
    R = smp.mono() ? smp.left : smp.right.vec();
    rate = smp.sampleRate;
  } else {
    const Impulse& ir = factoryImpulse(std::max(0, irChoice - 1));
    L = ir.L;
    R = ir.R.empty() ? ir.L : ir.R;
    rate = ir.rate;
  }
  const int ksz = fxParamIndex(FxConvolve, "kParamSize");
  const double size = ksz >= 0 && fxP(slot, X_P0 + ksz) < static_cast<int>(s.params.size())
                          ? fxPlain(FxConvolve, ksz, s.params[static_cast<size_t>(fxP(slot, X_P0 + ksz))]) / 100.0 : 1.0;
  auto norm = [&](const char* key) {
    const int q = fxParamIndex(FxConvolve, key);
    return q >= 0 && fxP(slot, X_P0 + q) < static_cast<int>(s.params.size()) ? std::clamp(static_cast<double>(s.params[static_cast<size_t>(fxP(slot, X_P0 + q))]), 0.0, 1.0) : 0.0;
  };
  // imported law: SIZE stretches the impulse by 5^(2 n - 1) (x0.2 .. x5, a tape-speed change); the knob
  // positions of ATTACK, DECAY and DAMP shape the impulse here, which is then peak-normalised
  const bool law = norm("glLaw") >= 0.5;
  const double stretch = law ? std::pow(5.0, 2.0 * norm("kParamSize") - 1.0) : std::clamp(size, 0.1, 10.0);
  const double ratio = rate / u.sr / stretch;
  const size_t maxLen = static_cast<size_t>(u.sr * 6);
  // K-398 probe matrix: never shrink an impulse below one sample (a one-sample slot at SIZE 10 fell to
  // zero samples and muted the slot; the reference passes the input untouched)
  const size_t n = std::max<size_t>(1, std::min(maxLen, static_cast<size_t>(static_cast<double>(L.size()) / ratio)));
  std::vector<float> rl(n), rr(n);
  for (size_t i = 0; i < n; ++i) {
    const double x = static_cast<double>(i) * ratio;
    const size_t a = std::min(L.size() - 1, static_cast<size_t>(x)), b = std::min(L.size() - 1, a + 1);
    const double f = x - std::floor(x);
    rl[i] = static_cast<float>(L[a] + (L[b] - L[a]) * f);
    rr[i] = static_cast<float>(R[std::min(a, R.size() - 1)] + (R[std::min(b, R.size() - 1)] - R[std::min(a, R.size() - 1)]) * f);
  }
  // minimum phase (cepstral folding) when asked
  const int kmp = fxParamIndex(FxConvolve, "kParamMinPhase");
  if (kmp >= 0 && fxP(slot, X_P0 + kmp) < static_cast<int>(s.params.size()) && s.params[static_cast<size_t>(fxP(slot, X_P0 + kmp))] >= 0.5f && n > 16) {
    int N = 1;
    while (N < static_cast<int>(n) * 2) N <<= 1;
    Fft f;
    f.init(N);
    for (auto* v : {&rl, &rr}) {
      std::vector<cpx> X(static_cast<size_t>(N), cpx(0, 0));
      for (size_t i = 0; i < n; ++i) X[i] = cpx((*v)[i], 0);
      f.forward(X.data());
      for (auto& c : X) c = cpx(std::log(std::max(1e-9f, std::abs(c))), 0);
      f.inverse(X.data());
      for (int i = 1; i < N / 2; ++i) X[static_cast<size_t>(i)] *= 2.f;
      for (int i = N / 2 + 1; i < N; ++i) X[static_cast<size_t>(i)] = 0;
      f.forward(X.data());
      for (auto& c : X) c = std::exp(c);
      f.inverse(X.data());
      for (size_t i = 0; i < n; ++i) (*v)[i] = X[i].real();
    }
  }
  u.convUnit = law && n <= 1;  // an empty slot (a one-sample impulse) passes the input untouched
  if (law && n > 1) {
    // damping: a 2-pole low-pass along the impulse whose cutoff falls from Nyquist to (1 - 0.99 d) of it
    const double dmp = norm("kParamDamping");
    if (dmp > 0)
      for (auto* v : {&rl, &rr}) {
        double s1 = 0, s2 = 0;
        const double k = std::sqrt(2.0);
        for (size_t i = 0; i < n; ++i) {
          const double fr = std::pow(1.0 - 0.99 * dmp, static_cast<double>(i) / static_cast<double>(n));
          const double g = std::tan(1.5707963267948966 * std::min(0.999, fr)), h = 1.0 / (1.0 + g * (g + k));
          const double x = (*v)[i], v1 = (s1 + g * (x - s2)) * h, v2 = s2 + g * v1;
          s1 = 2 * v1 - s1, s2 = 2 * v2 - s2;
          (*v)[i] = static_cast<float>(v2);
        }
      }
    const double atk = norm("kParamAttack"), atkS = std::min(static_cast<double>(n), 3.0 * std::pow(atk, 5.0) * u.sr);
    const double dc = norm("kParamDecay"), decS = 40.0 * std::pow(dc, 5.0);
    const double q = dc < 1.0 && decS > 0 ? std::exp(-6.0 / (decS * u.sr)) : 1.0;
    float peak = 0.001f;
    for (auto* v : {&rl, &rr}) {
      double gq = 1;
      for (size_t i = 0; i < n; ++i) {
        double y = (*v)[i];
        if (static_cast<double>(i) < atkS) y *= static_cast<double>(i) / atkS;
        if (i >= 1) gq *= q, y *= gq;
        (*v)[i] = static_cast<float>(y);
        peak = std::max(peak, std::fabs((*v)[i]));
      }
    }
    const float lv = static_cast<float>(kIrLevel) / peak;
    for (auto* v : {&rl, &rr})
      for (auto& x : *v) x *= lv;
  }
  u.cfft.init(FxUnit::kFftN);
  u.parts = std::max(1, static_cast<int>((n + FxUnit::kPart - 1) / FxUnit::kPart));
  const size_t bins = FxUnit::kFftN / 2 + 1;
  u.work.assign(FxUnit::kFftN, cpx(0, 0));
  for (int c = 0; c < 2; ++c) {
    const auto& src = c == 0 ? rl : rr;
    u.irSpec[c].assign(static_cast<size_t>(u.parts) * bins, cpx(0, 0));
    for (int p = 0; p < u.parts; ++p) {
      std::fill(u.work.begin(), u.work.end(), cpx(0, 0));
      for (int i = 0; i < FxUnit::kPart; ++i) {
        const size_t j = static_cast<size_t>(p * FxUnit::kPart + i);
        if (j < n) u.work[static_cast<size_t>(i)] = cpx(src[j], 0);
      }
      u.cfft.forward(u.work.data());
      std::copy(u.work.begin(), u.work.begin() + static_cast<std::ptrdiff_t>(bins), u.irSpec[c].begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(p) * bins));
    }
    u.fdl[c].assign(static_cast<size_t>(u.parts) * bins, cpx(0, 0));
    u.inBuf[c].assign(FxUnit::kPart, 0.f);
    u.ovl[c].assign(FxUnit::kPart, 0.f);
    u.outBuf[c].assign(FxUnit::kPart, 0.f);
    u.irHead[c].assign(src.begin(), src.begin() + static_cast<std::ptrdiff_t>(std::min(n, static_cast<size_t>(FxUnit::kPart))));
    u.hist[c].assign(FxUnit::kPart, 0.f);
  }
  u.hpos = 0;
  u.convReady = true;
}
}  // namespace

std::unique_ptr<FxBank> makeFxBank(const PluginState& s, const Aux* aux, double sr) {
  auto bank = std::make_unique<FxBank>();
  bank->sr = sr;
  for (int slot = 0; slot < kFxSlots; ++slot) {
    const int k = fxP(slot, X_Type);
    const int type = k < static_cast<int>(s.params.size()) ? std::clamp(static_cast<int>(std::lround(s.params[static_cast<size_t>(k)])), 0, FxTypeCount - 1) : 0;
    if (type == FxNone) continue;
    auto u = std::make_unique<FxUnit>();
    u->sr = sr;
    u->pool.assign(FxUnit::poolSize(sr, type), 0.f);
    u->bindLines(type);
    u->filterMem = std::make_unique<Filter>();
    u->filt = u->filterMem.get();
    if (type == FxConvolve) buildConv(*u, aux, slot, s);
    u->type = type;
    bank->unit[static_cast<size_t>(slot)] = std::move(u);
  }
  return bank;
}

// J-203c: the values Serum 2 uses for module parameters a preset does not store, measured on the
// reference (a module with the parameter unset renders sample-identical to the module with this value).
bool fxSerumDefault(int type, int p, double& plain) {
  struct Def {
    int type;
    const char* key;
    double v;
  };
  static const Def kDefs[] = {
      {FxReverb, "kParamWet", 20},        {FxReverb, "kParamSize", 35},          {FxReverb, "kParamFeedback", 25},
      {FxReverb, "kParamFreq", 0},        {FxReverb, "kParamFreqB", 35},         {FxReverb, "kParamWidth", 20},
      {FxReverb, "kParamVintageScale", 70}, {FxReverb, "kParamType", 0},       {FxReverb, "kParamDelay", 31.25},
      {FxReverb, "kParamMode", 72},
      {FxDelay, "kParamWet", 30},         {FxDelay, "kParamFreq", 848.528},      {FxDelay, "kParamBW", 6.75},
      {FxDelay, "kParamFeedback", 40},    {FxDelay, "kParamMode", 0},            {FxDelay, "kParamOffsetL", 1},
      {FxDelay, "kParamOffsetR", 1},      {FxDelay, "kParamBeatSync", 1},
      {FxDistortion, "kParamWet", 100},   {FxDistortion, "kParamDrive", 25},     {FxDistortion, "kParamMode", 0},
      {FxDistortion, "kParamPrePost", 0}, {FxDistortion, "kParamFreq", 0.5},     {FxDistortion, "kParamLPHP", 0},     {FxDistortion, "kParamBW", 1.95}, {FxDistortion, "kParamNumStages", 1},
      {FxComp, "kParamWet", 100},         {FxComp, "kParamThresh", 0.5},         {FxComp, "kParamRatio", 4},
      {FxComp, "kParamAttack", 90.091},   {FxComp, "kParamRelease", 90.091},     {FxComp, "kParamMakeup", 1},
      {FxComp, "kParamMultiband", 0},     {FxComp, "kParamRatio0", 1},           {FxComp, "kParamRatio1", 1},
      {FxComp, "kParamRatio2", 1},        {FxComp, "kParamRatioBelow0", 1},      {FxComp, "kParamRatioBelow1", 1},
      {FxComp, "kParamRatioBelow2", 1},   {FxComp, "kParamRatioBelow", 0},       {FxComp, "kParamXoverLow", 133.75},
      {FxComp, "kParamXoverHi", 2480.8},
      {FxFilter, "kParamWet", 100},       {FxFilter, "kParamFreq", 0.5},         {FxFilter, "kParamReso", 0},
      {FxFilter, "kParamDrive", 0},       {FxFilter, "kParamStereo", 50},        {FxFilter, "kParamVar", 0},
      {FxChorus, "kParamWet", 50},        {FxChorus, "kParamDelay", 5},          {FxChorus, "kParamDelay2", 0},
      {FxChorus, "kParamDepth", 26.25},   {FxChorus, "kParamFeedback", 9.5},     {FxChorus, "kParamFilt", 1000},
      {FxPhaser, "kParamWet", 100},       {FxPhaser, "kParamDepth", 50},         {FxPhaser, "kParamFreq", 600},
      {FxPhaser, "kParamWidth", 180},     {FxPhaser, "kParamNumPoles", 4},       {FxPhaser, "kParamDepth2", 0.5},
      {FxFlanger, "kParamWet", 100},      {FxFlanger, "kParamDepth", 100},       {FxFlanger, "kParamFeedback", 50},
      {FxFlanger, "kParamWidth", 180},
      {FxBode, "kParamWet", 100},         {FxBode, "kParamShift", 0},            {FxBode, "kParamRange", 22.3607},
      {FxBode, "kParamDelayTime", 0},     {FxBode, "kParamFeedback", 0},         {FxBode, "kParamOutputWidth", 100},
      {FxBode, "kParamOutputMix", 0},     {FxPhaser, "kParamFeedback", 80},      {FxConvolve, "kParamWet", 20},      {FxConvolve, "kParamDecay", 40},
      {FxChorus, "kParamRate", 0.078125}, {FxPhaser, "kParamRate", 0.078125},    {FxFlanger, "kParamRate", 0.078125},
      {FxUtility, "kParamHPF", 1},        {FxUtility, "kParamLPF", 20000},
  };
  const auto& d = fxParams(type);
  if (p < 0 || p >= static_cast<int>(d.size())) return false;
  for (const Def& e : kDefs)
    if (e.type == type && std::strcmp(e.key, d[static_cast<size_t>(p)].key) == 0) {
      plain = e.v;
      return true;
    }
  return false;
}

namespace {
// The delay on the imported law (fitted and verified against the reference's output):
// - free time 0.5 t^4 s (t = the TIME knob), synced 2^round(11 t) / 128 beats (1/128 beat .. 16 beats),
//   either one times the MULT knob (x0.5 .. x1.5); LINK copies the left time to the right
// - feedback equalised to the same decay per second on both sides (the longer side gets fb^(tR / tL))
// - the echo filter is one state-variable band-pass, unity at FREQ, BW octaves wide (1.3 .. 14.3), in the loop
// - Ping-Pong: mono in, left line (filtered) into the right line (unfiltered) back into the left;
//   Tap>Delay: the summed input runs through the left line into the filtered right loop, mono out
// - HQ: the read time glides (22.7 ms time constant), cubic read; otherwise linear and jumps
// - mix: m' = 0.5 - 0.5 cos(pi mix), wet m', dry 1 - m'^2
// The chorus on the imported law (fitted and verified against the reference's output). The knobs are stored
// as their positions n:
// - one triangle LFO (0 .. 0.5) read at four phases, 90 degrees apart: left pair 1, right pair 1, left pair 2,
//   right pair 2; free at 20 n^4 Hz, synced locked to the song position (128 beats .. 1/8 beat per cycle)
// - DELAY / DELAY 2: 0.1 + 20 n^2 ms (heard 1.7 samples later); DEPTH: 125 n^2 ms times the triangle
// - each of the four lines feeds back only into itself (0.95 x FEEDBACK), its input softly limited
// - the two lines of a side are summed and run through a resonant state-variable filter (low- or high-pass,
//   50 Hz .. 15 kHz); mix: m' = 0.5 - 0.5 cos(pi mix), wet m', dry 1 - m'^2
void chorusImported(FxUnit& u, const float* p, float* L, float* R, int n, const FxContext& c, float out) {
  const int type = FxChorus;
  const double sr = u.sr;
  auto P = [&](const char* key) {
    const int i = fxParamIndex(type, key);
    return i < 0 ? 0.0 : fxPlain(type, i, p[i]);
  };
  auto N = [&](const char* key) {
    const int i = fxParamIndex(type, key);
    return i < 0 ? 0.0 : std::clamp(static_cast<double>(p[i]), 0.0, 1.0);
  };
  const bool sync = N("kParamBeatSync") >= 0.5;
  const double rn = N("kParamRate"), inc = 20.0 * rn * rn * rn * rn / sr;
  double cpb = 0;
  if (sync) {
    const int i = static_cast<int>(30.0 * rn + 0.5);
    static const double kStep[3] = {1.0, 4.0 / 3.0, 0.75};
    cpb = std::exp2(std::round(i / 3.0)) / 128.0 * kStep[i % 3];
  }
  const double d1n = N("kParamDelay"), d2n = N("kParamDelay2"), dpn = N("kParamDepth");
  const double D1 = (0.0001 + 0.02 * d1n * d1n) * sr, D2 = (0.0001 + 0.02 * d2n * d2n) * sr, dep = 0.125 * dpn * dpn * sr;
  const double fb = 0.95 * std::clamp(P("kParamFeedback") / 100.0, 0.0, 1.0);
  // the filter cutoff, fitted on the low-pass and high-pass slopes at 150 Hz, 1 kHz and 4 kHz: 50 * 230^n
  const double fhz = std::clamp(50.0 * std::pow(230.0, N("kParamFilt")), 20.0, 17154.0);
  const double fs = std::sin(3.14159265358979 * std::min(0.25, fhz / (2 * sr))), fg = 2 * fs;
  const double damp = std::min({1.0 / fs - fs, 2.0, 0.70643});
  const bool hp = N("kParamFiltMode") >= 0.5;
  const double m = std::clamp(P("kParamWet") / 100.0, 0.0, 1.0), mw = 0.5 - 0.5 * std::cos(3.14159265358979 * m);
  const double gWet = mw * 32.0 * kSrcUnit, gDry = 1 - mw * mw;
  const double k1 = 44100.0 / (30.0 * sr + 44100.0), k2 = 50.0 / sr;
  const double maxD = static_cast<double>(u.ml[0].n - 6);
  auto tri = [](double x) {
    x -= std::floor(x);
    return x <= 0.5 ? x : 1.0 - x;
  };
  const double bps = std::max(20.0, c.tempo) / 60.0 / sr;
  for (int i = 0; i < n; ++i) {
    double ph;
    if (sync) {
      ph = std::fabs(c.beat + i * bps) * cpb;
      ph -= std::floor(ph);
    } else {
      u.lfoPh += inc;
      u.lfoPh -= std::floor(u.lfoPh);
      ph = u.lfoPh;
    }
    const double tgt[4] = {D1 + dep * tri(ph), D1 + dep * tri(ph + 0.25), D2 + dep * tri(ph + 0.5), D2 + dep * tri(ph + 0.75)};
    double rd[4];
    for (int k = 0; k < 4; ++k) {
      if (u.chS1[k] < 0) u.chS1[k] = u.chS2[k] = tgt[k];
      u.chS1[k] += (tgt[k] - u.chS1[k]) * k1;
      u.chS2[k] += (u.chS1[k] - u.chS2[k]) * k2;
      rd[k] = u.ml[k].tapCubic(static_cast<float>(gl::clampSafe(u.chS2[k] + 0.7, 2.0, maxD)));
    }
    const float io[2] = {L[i], R[i]};
    for (int ch = 0; ch < 2; ++ch) {
      // the lines carry the input / 64 of the source's full scale, softly limited
      const double a64 = io[ch] / kSrcUnit / 64.0, v = std::fabs(a64 + 1.5) - std::fabs(a64 - 1.5);
      const double x = 0.5 * v - v * v * v / 54.0;
      for (int k = ch; k < 4; k += 2) u.ml[k].push(static_cast<float>(std::clamp(x + fb * rd[k], -1.0, 1.0)));
      double w = rd[ch] + rd[ch + 2];
      double& lp = u.chLp[ch];
      double& bp = u.chBp[ch];
      double hpo = 0;
      for (int h = 0; h < 2; ++h) {
        lp += fg * bp;
        hpo = w - damp * bp - lp;
        bp = bp - 0.15 * bp * bp * bp + fg * hpo;
      }
      w = hp ? hpo : lp;
      (ch ? R : L)[i] = static_cast<float>((io[ch] * gDry + w * gWet) * out);
    }
  }
}

#include "plasma_fx_reverb_law_run.inc"
inline double compStart(FxUnit& u, float l, float r);
#include "plasma_fx_mod_law.inc"

void delayImported(FxUnit& u, const float* p, float* L, float* R, int n, const FxContext& c, bool sync, bool link, int mode, float out) {
  const int type = FxDelay;
  const double sr = u.sr;
  auto P = [&](const char* key) {
    const int i = fxParamIndex(type, key);
    return i < 0 ? 0.0 : fxPlain(type, i, p[i]);
  };
  auto N = [&](const char* key) {
    const int i = fxParamIndex(type, key);
    return i < 0 ? 0.0 : std::clamp(static_cast<double>(p[i]), 0.0, 1.0);
  };
  const double maxS = static_cast<double>(u.dl[0].n - 8);
  auto samples = [&](double t, double mult) {
    double sec;
    if (sync) sec = std::exp2(std::round(11.0 * t)) / 128.0 * 60.0 / std::max(20.0, c.tempo);
    else sec = 0.5 * t * t * t * t;
    return gl::clampSafe(sec * mult * sr - 3.0, 1.0, maxS);  // the source's echo comes 2 samples early
  };
  const double tgtL = samples(N("kParamTimeL"), P("kParamOffsetL"));
  const double tgtR = link ? tgtL : samples(N("kParamTimeR"), P("kParamOffsetR"));
  const bool hq = N("kParamHQ") >= 0.5;
  if (u.dTime[0] < 0 || !hq) u.dTime[0] = tgtL, u.dTime[1] = tgtR;
  const double fb = N("kParamFeedback");
  double fbL = fb, fbR = fb;
  if (mode != 2) {
    const double r = tgtR / std::max(1.0, tgtL);
    if (r >= 1) fbR = std::pow(fb, r);
    else fbL = std::pow(fb, 1.0 / r);
  }
  // band-pass (TPT state-variable), centre gain 1
  // the source designs this filter for a 44.1 kHz rate whatever the running rate (its centre moves up with
  // the rate: 1 kHz plays at 1.09 kHz at 48 kHz); measured, the skirts fit to 0.2 dB this way
  const double f0 = std::clamp(40.0 * std::pow(450.0, N("kParamFreq")), 10.0, 44100.0 * 0.49);
  const double bwN = std::clamp((P("kParamBW") - 0.75) / 7.5, 0.0, 1.0);
  const double g = std::tan(3.14159265358979 * f0 / 44100.0), k = 2.0 * std::sinh(0.5 * std::log(2.0) * (1.3 + 13.0 * bwN));
  const double h = 1.0 / (1.0 + g * (g + k));
  auto bp = [&](int ch, double x) {
    const double v1 = (u.dsv1[ch] + g * (x - u.dsv2[ch])) * h;
    const double v2 = u.dsv2[ch] + g * v1;
    u.dsv1[ch] = 2 * v1 - u.dsv1[ch], u.dsv2[ch] = 2 * v2 - u.dsv2[ch];
    return k * v1;
  };
  const double m = N("kParamWet"), mw = 0.5 - 0.5 * std::cos(3.14159265358979 * m);
  const float gWet = static_cast<float>(mw), gDry = static_cast<float>(1.0 - mw * mw);
  const double kg = 1.0 - std::exp2(-0.0014434 * 44100.0 / sr);
  for (int i = 0; i < n; ++i) {
    if (hq) u.dTime[0] += (tgtL - u.dTime[0]) * kg, u.dTime[1] += (tgtR - u.dTime[1]) * kg;
    const float dL = static_cast<float>(u.dTime[0]), dR = static_cast<float>(u.dTime[1]);
    const float a = hq ? u.dl[0].tapCubic(dL) : u.dl[0].tap(dL);
    const float b = hq ? u.dl[1].tapCubic(dR) : u.dl[1].tap(dR);
    float wl, wr;
    // the feedback takes the previous sample's echo (one sample more around the loop than the first echo)
    if (mode == 1) {  // ping-pong
      const float eL = static_cast<float>(bp(0, a));
      u.dl[0].push(0.5f * (L[i] + R[i]) + static_cast<float>(fbL) * u.dfb[1]);
      u.dl[1].push(eL);
      u.dfb[1] = b;
      wl = eL, wr = b;
    } else if (mode == 2) {  // tap > delay
      const float eR = static_cast<float>(bp(1, b));
      u.dl[0].push(L[i] + R[i]);
      u.dl[1].push(a + static_cast<float>(fb) * u.dfb[1]);
      if (i < 256) u.quietTap[i] = std::fabs(a);
      u.dfb[1] = eR;
      wl = wr = eR;
    } else {
      const float eL = static_cast<float>(bp(0, a)), eR = static_cast<float>(bp(1, b));
      u.dl[0].push(L[i] + static_cast<float>(fbL) * u.dfb[0]);
      u.dl[1].push(R[i] + static_cast<float>(fbR) * u.dfb[1]);
      u.dfb[0] = eL, u.dfb[1] = eR;
      wl = eL, wr = eR;
    }
    L[i] = (L[i] * gDry + wl * gWet) * out;
    R[i] = (R[i] * gDry + wr * gWet) * out;
  }
}
}  // namespace

namespace {
// The single-band compressor on the imported law (fitted and verified against the reference's output):
// - peak detector max(|L|, |R|) in dB, threshold 20 log10((1 - t)^3) (t = THRESH)
// - the level over the threshold is smoothed in dB: attack time constant half the ATTACK time, release the
//   RELEASE time; the gain falls by (1 - 1 / ratio) dB per dB
// - from 53:1 up a look-ahead limiter: ceiling at the threshold, hold and rise over 0.99 + ATTACK / 200 ms
// - makeup glides to its target 1 + 31 M^2 (limiter 1 + 63 M^2; the stored makeup is 1 + 30 M^2); the compressed signal clips at 0 dBFS,
//   then the linear MIX, a 12 Hz DC blocker and LEVEL
// K-398 r21: the imported compressor's start (single and multiband). Returns this sample's dry-share gain: from the
// unit's first input it waits 5 samples, then the makeup glides in; the dry share follows two 6-sample one-pole stages.
inline double compStart(FxUnit& u, float l, float r) {
  if (u.cWait && u.cDel < 0 && (l != 0.f || r != 0.f)) u.cDel = 5;
  if (u.cWait && u.cDel >= 0 && u.cDel-- == 0) u.cWait = false;
  if (!u.cWait && u.fade2 >= 1.0) return 1.0;
  const double tgt = u.cWait ? 0.0 : 1.0;
  u.fade1 += (tgt - u.fade1) / 6.0, u.fade2 += (u.fade1 - u.fade2) / 6.0;
  if (u.fade2 > 1.0 - 1e-9) u.fade1 = u.fade2 = 1.0;
  return u.fade2;
}

void compImported(FxUnit& u, const float* p, float* L, float* R, int n) {
  const int type = FxComp;
  const double sr = u.sr;
  auto P = [&](const char* key) {
    const int i = fxParamIndex(type, key);
    return i < 0 ? 0.0 : fxPlain(type, i, p[i]);
  };
  auto N = [&](const char* key) {
    const int i = fxParamIndex(type, key);
    return i < 0 ? 0.0 : std::clamp(static_cast<double>(p[i]), 0.0, 1.0);
  };
  const double t = N("kParamThresh");
  const double tc = (1 - t) * (1 - t) * (1 - t) + 1e-6, thrDb = 20.0 * std::log10(tc * kSrcUnit);
  const double ratio = std::max(1.0, P("kParamRatio"));
  const double rn = std::min(1.0 - 1e-5, 1.0 - 1.0 / ratio);
  const bool lim = rn >= 0.981176;
  const double atkMs = std::max(0.0, P("kParamAttack")), relMs = std::max(0.1, P("kParamRelease"));
  const double mk2 = std::max(0.0, P("kParamMakeup") - 1.0) / 30.0;  // M^2 of the makeup knob (stored 1 + 30 M^2)
  const double mkT = lim ? 1.0 + 63.0 * mk2 : 1.0 + 31.0 * mk2;
  // K-398 r21 (measured): the makeup starts at 0 and glides in (0.01 per sample) from 5 samples after the unit's first
  // input; until then the unit is silent, and its dry share comes in through two 6-sample one-pole stages (compStart)
  if (u.cMk < 0) u.cMk = 0.0, u.cWait = true;
  const int limMode = lim ? 1 : 0;
  if (limMode != u.cLimMode) u.cHold = 0, u.cV = 0, u.cHoldN = 0, u.cLimMode = limMode;
  const float w = static_cast<float>(N("kParamWet"));
  const float out = static_cast<float>(busGain(N("kParamLevelOut")));
  const double dcC = 1.0 - std::exp(-75.398 / sr);
  // look-ahead (limiter) and the fixed 6 ms latency when LATENCY COMP is on
  const int nLook = lim ? static_cast<int>((0.99 + 0.5 * atkMs * 0.01) * sr / 1000.0) : 0;
  const bool comp = N("kParamLimiterLatencyComp") >= 0.5;
  const int dTot = comp ? std::max(nLook, static_cast<int>(std::floor(0.00599 * sr))) : nLook;
  const int dDet = dTot - nLook;
  auto tap = [&](int ch, int d) { return d <= 0 ? u.look[ch].tapInt(0) : u.look[ch].tapInt(d); };
  const double a = 1.0 - std::exp(-1.0 / std::max(1e-9, 0.5 * atkMs * sr / 1000.0));
  const double r = 1.0 - std::exp(-1.0 / (relMs * sr / 1000.0));
  const double ceil = tc * kSrcUnit;
  const double kUp = nLook > 0 ? 1.0 - std::pow(0.01, 1.0 / nLook) : 1.0;
  const double kDn = 1.0 - std::pow(0.01, 1.0 / (relMs * sr / 1000.0));
  for (int i = 0; i < n; ++i) {
    u.look[0].push(L[i]), u.look[1].push(R[i]);
    const float xl = dDet > 0 ? tap(0, dDet) : L[i], xr = dDet > 0 ? tap(1, dDet) : R[i];
    const float sl = dTot > 0 ? tap(0, dTot) : L[i], sr2 = dTot > 0 ? tap(1, dTot) : R[i];
    double g;
    if (!lim) {
      const double pk = std::max(std::fabs(xl), std::fabs(xr));
      const double over = pk > 0 ? std::max(0.0, 20.0 * std::log10(pk) - thrDb) : 0.0;
      u.cOver += (over - u.cOver) * (over > u.cOver ? a : r);
      g = std::pow(10.0, -(rn - 1e-6) * u.cOver / 20.0);
    } else {
      const double pk = std::max({static_cast<double>(std::fabs(xl)), static_cast<double>(std::fabs(xr)), ceil});
      if (pk >= u.cHold || u.cHoldN <= 0) u.cHold = pk, u.cHoldN = std::max(1, nLook);
      --u.cHoldN;
      if (u.cV <= 0) u.cV = ceil;
      u.cV += (u.cHold - u.cV) * (u.cHold > u.cV ? kUp : kDn);
      g = std::min(1.0, ceil / std::max(1e-12, u.cV));
    }
    const double dg = compStart(u, L[i], R[i]);
    if (!u.cWait) u.cMk = std::fabs(mkT - u.cMk) < 1e-5 ? mkT : u.cMk + (mkT - u.cMk) * 0.01;
    const float gm = static_cast<float>(g * u.cMk);
    constexpr float kClip = static_cast<float>(kSrcUnit);  // the source's 0 dBFS
    const float yl = std::clamp(sl * gm, -kClip, kClip), yr = std::clamp(sr2 * gm, -kClip, kClip);
    double ol = yl * w + sl * (1 - w) * dg, orr = yr * w + sr2 * (1 - w) * dg;
    ol -= u.cDc[0], u.cDc[0] += ol * dcC;
    orr -= u.cDc[1], u.cDc[1] += orr * dcC;
    L[i] = static_cast<float>(ol) * out, R[i] = static_cast<float>(orr) * out;
    u.gr[0] = static_cast<float>(g);
  }
}
}  // namespace

namespace {
// The distortion on the imported law (fitted and verified against the reference's output). Levels are in
// the source's units (Plasma's divided by kSrcUnit). Every mode but Overdrive and Downsample doubles its input
// and shapes it four times oversampled (two half-band stages up and down); the dry is 7 samples late to match.
// Mix: wet 0.25 m', dry 1 - m'^2 (m' = 0.5 - 0.5 cos(pi mix)), then LEVEL. The filter (pre or post) is a
// Chamberlin state-variable filter run twice per sample with a soft input and a saturating band state, its
// TYPE fading low-pass -> band-pass -> high-pass.
float distShape(int mode, double d, double x) {
  const double a = std::fabs(x), sg = x < 0 ? -1.0 : 1.0;
  switch (mode) {
    case 0: return static_cast<float>(std::clamp(x / (1 + 0.989 * d * (a - 1)), -1.0, 1.0));
    case 1: {
      const double v = (1 + 2.94912 * d * d * d) * x, av = std::fabs(v);
      return static_cast<float>(av > 0.5 ? sg * (0.5 + (av - 0.5) / (av + 0.5)) : v);
    }
    case 2: return static_cast<float>(std::clamp((1 + 4 * d * d * d) * x, -1.0, 1.0));
    case 3: {
      if (d > 0.125) {
        const double e = (8 * d - 1) / 7, k = a + 21 + 100 * e * e * e;
        return static_cast<float>(x * k / ((k + 1.4) * a + 1));
      }
      return static_cast<float>(x * (1 + 8 * d * ((a + 21) / ((a + 22.4) * a + 1) - 1)));
    }
    case 4: {
      const double v = 21.7088 * d * x;
      if (v > 2.5) return 0.57f;
      if (v < -2.5) return -0.68f;
      return static_cast<float>(std::sin(v + 0.0797065) - 0.0796221);
    }
    case 5:
    case 6: {
      double v = (1 + 2129.92 * d * d * d) * x;
      const double k0 = mode == 5 ? 1.925 : 1.8, k1 = mode == 5 ? 0.925 : 0.8;
      bool folded = false;
      for (int it = 0; it < 64 && std::fabs(v) > 1; ++it) v = v > 1 ? k0 - k1 * v : -k0 - k1 * v, folded = true;
      v = std::clamp(v, -1.0, 1.0);
      return static_cast<float>(mode == 6 && folded ? std::sin(1.5707963267948966 * v) : v);
    }
    case 7: {
      const double v = x + (a > 0.0001 ? sg : 0.0) * d;
      const double y = 0.9 * std::pow(std::atan(std::pow(1.1 * std::fabs(v), 5.0)), 0.2);
      return static_cast<float>(v < 0 ? -y : v > 0 ? y : 0.0);
    }
    case 9: {
      const double v = (1 + 20 * d * d) * x, w = (0.0515 * v + 1.03899) * v;
      return static_cast<float>(std::clamp(v / std::sqrt(w * w + 0.6211), -1.0, 1.0));
    }
    case 10: return static_cast<float>(std::clamp(-(1 + 20 * d * d) * a, -1.0, 1.0));
    case 13: {
      const double g = d * d + 0.05, y0 = -0.9671 * g * std::sin((0.5 + 14.45 * g) * x);
      const double y1 = y0 * (2 * std::fabs(y0) - 4), y2 = y1 * (2 * std::fabs(y1) - 4);
      return static_cast<float>(0.5 * y2 * (2 * std::fabs(y2) - 4));
    }
    case 14: {
      const double g = 1 + 7 * d, v = g * x;
      return static_cast<float>(std::fabs(v) > 0.8 ? sg + 0.2 * g * (x - sg) / (7 * d + 0.2) : v);
    }
    case 15: {
      const double g = 1 + 3 * d;
      if (g <= 1.0001) return static_cast<float>(x);
      const double v = g * x;
      return static_cast<float>(std::fabs(v) > 2.0 / 3.0 ? sg * std::cos(0.837758 * g * (x - sg) / (3 * d + 1.0 / 3.0)) : v);
    }
    case 17: {
      const double v = std::clamp((1 + 16 * d * d) * x, -1.5, 1.5), av = std::fabs(v);
      return static_cast<float>(av > 0.5 ? (v < 0 ? -1 : 1) * (1 - 0.5 * (1.5 - av) * (1.5 - av)) : v);
    }
    default: return static_cast<float>(x);
  }
}

void distImported(FxUnit& u, const float* p, float* L, float* R, int n, const Aux* aux, int slot, float out) {
  const int type = FxDistortion;
  const double sr = u.sr;
  auto P = [&](const char* key) {
    const int i = fxParamIndex(type, key);
    return i < 0 ? 0.0 : fxPlain(type, i, p[i]);
  };
  const int mode = std::clamp(static_cast<int>(std::lround(P("kParamMode"))), 0, 17);
  const double dTgt = std::clamp(P("kParamDrive") / 100.0, 0.0, 1.0);
  if (u.dDrv < 0) u.dDrv = dTgt;
  const int pp = static_cast<int>(std::lround(P("kParamPrePost")));
  // filter
  const double fu = std::clamp(1.06875 * std::clamp(P("kParamFreq"), 0.0, 1.0), 0.0, 1.06875);
  const double fhz = 440.0 * std::exp2(10.6667 * fu - 5.75);
  const double g = 2.0 * std::sin(1.5707963267948966 * std::min(1.0, fhz / sr));
  // the stored Q is 0.075 + 7.5 q^2 of the knob position q
  const double bw = std::sqrt(std::clamp((P("kParamBW") - 0.075) / 7.5, 0.0, 1.0)), rr = std::min(0.99, bw * bw + 0.01);
  const double damp = std::min(2.0 - 2.0 * std::pow(rr, 0.25), std::clamp(2.0 / g - g / 2.0, 0.0, 2.0));
  const double bl = 2.0 * std::clamp(P("kParamLPHP") / 100.0, 0.0, 1.0);
  const double wLp = std::max(0.0, 1 - bl), wBp = bl <= 1 ? bl : 2 - bl, wHp = std::max(0.0, bl - 1);
  auto filt = [&](int ch, double x) {
    x = std::clamp(x, -1.5, 1.5);
    x -= (4.0 / 27.0) * x * x * x;
    double& lp = u.dsvLp[ch];
    double& bp = u.dsvBp[ch];
    double& hp = u.dsvHp[ch];
    double y = 0.25 * (wLp * lp + wBp * bp + wHp * hp);
    for (int h = 0; h < 2; ++h) {
      lp += g * bp;
      hp = x - damp * bp - lp;
      bp += std::clamp(g * hp, -0.8333, 0.8333);
      bp -= 0.5 * g * bp * bp * bp;
      y += (h == 0 ? 0.5 : 0.25) * (wLp * lp + wBp * bp + wHp * hp);
    }
    return y;
  };
  // X-Shaper curves
  const float* ca = aux ? aux->shapeA[static_cast<size_t>(slot)].data() : nullptr;
  const float* cb = aux ? aux->shapeB[static_cast<size_t>(slot)].data() : nullptr;
  auto look = [](const float* c, double pos) {
    const double sp = std::clamp(pos, 0.0, 1.0) * 256.0;
    const int j = std::min(255, static_cast<int>(sp));
    return c[j] + (c[j + 1] - c[j]) * (sp - j);
  };
  auto shape = [&](double x, double d) -> double {
    if (mode == 11 || mode == 12) {
      if (!ca) return std::clamp(x, -1.0, 1.0);
      const float* b = cb ? cb : ca;
      if (mode == 12) {
        const double pos = (std::clamp(x, -1.0, 1.0) + 1.0) * 0.5, A = look(ca, pos);
        return 2.0 * (A + (look(b, pos) - A) * d) - 1.0;
      }
      const double q = std::sqrt(std::min(1.0, std::fabs(x))), A = look(ca, q), Bv = look(b, q);
      const double y = A * A + (Bv * Bv - A * A) * d;
      return x > 0.0001 ? y : x < -0.0001 ? -y : 0.0;
    }
    return distShape(mode, d, x);
  };
  // half-band branches: {0.0388, 0.3747} direct, {0.1585, 0.7333} one sample late
  static const double kA[2] = {0.0388, 0.3747}, kB[2] = {0.1585, 0.7333};
  auto branch = [&](int ch, int st, int b, double x) {
    const double* c = b ? kB : kA;
    return u.dHb[ch][st][b][1].run(u.dHb[ch][st][b][0].run(x, c[0]), c[1]);
  };
  const double m = std::clamp(P("kParamWet") / 100.0, 0.0, 1.0), mw = 0.5 - 0.5 * std::cos(3.14159265358979 * m);
  const float gWet = static_cast<float>(0.25 * mw * kSrcUnit), gDry = static_cast<float>(1 - mw * mw);
  const double inv = 1.0 / kSrcUnit;
  const int holdN = static_cast<int>(std::round(0.002 * sr) * dTgt * dTgt + 0.5);
  const int stages = std::clamp(static_cast<int>(std::lround(P("kParamNumStages"))), 1, 16);
  if (mode == 16)
    for (int k = 0; k < stages; ++k) u.odHp[k][0].set(3, sr, 10, 0.70710678, 0), u.odHp[k][1].set(3, sr, 15, 0.70710678, 0);
  const double odUp = 1 - std::exp(-100.0 / sr), odDn = 1 - std::exp(-3.333 / sr);
  // X-Shaper / Sine Shaper: a 12 Hz DC blocker on the wet
  const bool dc = mode == 11 || mode == 12 || mode == 13;
  const double dcC = 1.0 - std::exp(-75.398 / sr);
  for (int i = 0; i < n; ++i) {
    double w[2] = {L[i] * inv, R[i] * inv};
    // dry, 7 samples late
    float dry[2];
    for (int ch = 0; ch < 2; ++ch) {
      dry[ch] = u.dRing[ch][(u.dRingW + 1) & 7];
      u.dRing[ch][u.dRingW] = ch ? R[i] : L[i];
    }
    u.dRingW = (u.dRingW + 1) & 7;
    if (pp == 1) w[0] = filt(0, w[0]), w[1] = filt(1, w[1]);
    if (mode == 16) {
      u.dDrv += (dTgt - u.dDrv) * (1.0 / 91.0);
      const double d = u.dDrv, thr = std::pow(10.0, -1.7 * d - 0.05), G = std::pow(10.0, 1.95 * d + 0.05);
      for (int k = 0; k < stages; ++k) {
        double h[2];
        for (int ch = 0; ch < 2; ++ch) h[ch] = u.odHp[k][1].run(ch, u.odHp[k][0].run(ch, static_cast<float>(w[ch])));
        // the linked detector reads the pair's magnitude (fitted and verified against the reference's output,
        // held saw at mix 100, one stage: drive 40 / 50 / 60 / 75 % now within 0.3 / 0.5 / 0.4 / 0.4 dB, was
        // 0.7 / 1.3 / 1.1 / 0.8 dB with the larger channel alone)
        const double pk = std::sqrt(h[0] * h[0] + h[1] * h[1]);
        u.odEnv[k] += (pk - u.odEnv[k]) * (pk > u.odEnv[k] ? odUp : odDn);
        // K-398: 5:1 per-stage overdrive leveling slope (-0.8) preserves multi-stage saturation progression across stages 1..8.
        const double c = u.odEnv[k] < thr ? 1.0 : std::pow(u.odEnv[k] / thr, -0.8);
        for (int ch = 0; ch < 2; ++ch) {
          double y = c * G * h[ch];
          if (std::fabs(y) >= 0.9) y = (y < 0 ? -1 : 1) * (0.9 + 0.1 * std::tanh(10 * std::fabs(y) - 9));
          w[ch] = y * 0.9886;
        }
      }
      w[0] *= 1.33325, w[1] *= 1.33325;
    } else if (mode == 8) {
      u.dDrv = dTgt;
      // the wet is 7 samples late like the dry (read from the dry ring unless the filter comes first)
      const double s0 = pp == 1 ? w[0] : dry[0] * inv, s1 = pp == 1 ? w[1] : dry[1] * inv;
      if (++u.dHoldN > holdN) u.dHoldN = 0, u.dHold[0] = std::clamp(s0, -64.0, 64.0), u.dHold[1] = std::clamp(s1, -64.0, 64.0);
      w[0] = 4 * u.dHold[0], w[1] = 4 * u.dHold[1];
    } else {
      for (int ch = 0; ch < 2; ++ch) {
        const double x = 2 * w[ch];
        const double a1 = branch(ch, 0, 0, x), b1 = branch(ch, 0, 1, x);  // 2x
        double y4[4];
        const double up[2] = {a1, b1};
        for (int k = 0; k < 2; ++k) y4[2 * k] = branch(ch, 1, 0, up[k]), y4[2 * k + 1] = branch(ch, 1, 1, up[k]);  // 4x
        for (double& v : y4) {
          if (ch == 0) u.dDrv += (dTgt - u.dDrv) * (1.0 / 91.0);
          v = shape(v, u.dDrv);
        }
        double h[2];
        for (int k = 0; k < 2; ++k) {
          h[k] = 0.5 * (branch(ch, 2, 0, y4[2 * k]) + branch(ch, 2, 1, u.hbPrev[ch][0]));
          u.hbPrev[ch][0] = y4[2 * k + 1];
        }
        const double y = 0.5 * (branch(ch, 3, 0, h[0]) + branch(ch, 3, 1, u.hbPrev[ch][1]));
        u.hbPrev[ch][1] = h[1];
        // the source's oversampled wet is 7 samples late, as its dry: this chain is 4.1 late, 3 more here
        w[ch] = u.wRing[ch][(u.dRingW + 4) & 7];
        u.wRing[ch][(u.dRingW + 7) & 7] = static_cast<float>(y);
      }
    }
    if (dc)
      for (int ch = 0; ch < 2; ++ch) {
        w[ch] -= u.dHold[ch];
        u.dHold[ch] += w[ch] * dcC;
      }
    if (pp == 2) w[0] = filt(0, w[0]), w[1] = filt(1, w[1]);
    L[i] = (dry[0] * gDry + static_cast<float>(w[0]) * gWet) * out;
    R[i] = (dry[1] * gDry + static_cast<float>(w[1]) * gWet) * out;
  }
}
}  // namespace

void fxReset(FxUnit& u) { u.clear(); }
float fxMeter(const FxUnit& u) { return u.meter; }

double fxHoldSeconds(const FxUnit* u, int type, const float* p, double tempo) {
  auto N = [&](const char* key) {
    const int i = fxParamIndex(type, key);
    return i < 0 ? 0.0 : std::clamp(static_cast<double>(p[i]), 0.0, 1.0);
  };
  auto P = [&](const char* key) {
    const int i = fxParamIndex(type, key);
    return i < 0 ? 0.0 : fxPlain(type, i, p[i]);
  };
  const double beat = 60.0 / std::max(20.0, tempo);
  switch (type) {
    case FxDelay: {
      // the longest of the classic and imported time laws (free or synced), at the larger multiplier
      auto secs = [&](double v) {
        const double classicFree = 0.001 + 1.999 * v * v, importedFree = 0.5 * v * v * v * v;
        const double importedSync = std::exp2(std::round(11.0 * v)) / 128.0 * beat, classicSync = 4.0 * beat;
        return N("kParamBeatSync") >= 0.5 ? std::max(importedSync, classicSync) : std::max(classicFree, importedFree);
      };
      const double t = std::max(secs(N("kParamTimeL")), secs(N("kParamTimeR"))) * std::max({1.0, P("kParamOffsetL"), P("kParamOffsetR")});
      return std::min(32.0, t) + 0.1;
    }
    case FxReverb: {
      // the pre-delay (either law), then the tank's longest lines (1.05 s)
      const double pd = N("kParamPreDelay");
      double pre = std::max(2.5 * std::pow(pd, 5.0), 0.12);
      if (N("kParamPreDelayBeatSync") >= 0.5) pre = std::max({pre, 6.0 * beat, P("kParamPreDelay") * beat});
      return std::min(8.0, pre) + 1.2;
    }
    case FxConvolve: {
      const double ir = u && u->sr > 0 ? static_cast<double>(u->parts) * FxUnit::kPart / u->sr : 2.0;
      return 1.0 + ir + 0.1;  // pre-delay line (1 s) + the impulse
    }
    case FxBode:
      return std::min(2.0, std::max(0.0, P("kParamDelayTime"))) + 0.1;
    case FxChorus:
    case FxFlanger:
    case FxHyper:
      return 0.1;
    default:
      return 0.05;
  }
}

// ------------------------------------------------------------------ processing
void fxProcess(FxUnit& u, int type, const float* p, float* L, float* R, int n, const FxContext& c, const Aux* aux, int slot) {
  if (type != u.type) {
    u.clear();
    u.type = type;
    u.quietRun = 0, u.quietAsleep = false;
  }
  // K-398 r19 (measured on the reference): an imported Plate reverb, and an imported delay in mode 2, stop once their
  // input, output and (mode 2) L tap have all been silent for 32 ms (1536 samples at 48 kHz) plus the reverb's
  // pre-delay, and stay silent until the input sounds again, starting over empty. So a click that ends more than 32 ms
  // before the Plate's first output (40 ms after its pre-delay), or a note that ends more than 32 ms before the mode-2
  // L tap, leaves no tail at all. The other reverb types answer within a millisecond on the reference (they never go
  // quiet before their tail); delay modes 0 and 1 keep going.
  if (!u.quietPass) {
    const int modeI = fxParamIndex(type, "kParamMode"), lawI = fxParamIndex(type, "glLaw");
    const bool law = lawI >= 0 && p[lawI] >= 0.5f;
    const int typeI = fxParamIndex(type, "kParamType");
    const bool plate = type == FxReverb && typeI >= 0 && std::lround(fxPlain(type, typeI, p[typeI])) == 0;
    const bool sleepy = law && ((plate && u.rx[0].b) ||
                                (type == FxDelay && modeI >= 0 && std::lround(fxPlain(type, modeI, p[modeI])) == 2));
    if (sleepy) {
      // silence: the input (and the mode-2 tap, which replays it) under -120 dBFS, where a voice's tail ends on the
      // reference (its click tails stop there; ours ring on below it through the decimator); the effect's own output
      // under -200 dBFS (the reference's mode-2 echoes ring on below -150 dBFS)
      constexpr float kQ = 1e-6f, kQOut = 1e-10f;
      const int hold = std::max(1, static_cast<int>(std::lround(0.032 * u.sr))) + (type == FxReverb ? u.quietPre : 0);
      u.quietPass = true;
      float inL[256], inR[256];
      int i0 = 0;
      while (i0 < n) {
        if (u.quietAsleep) {
          int j = i0;
          while (j < n && std::fabs(L[j]) <= kQ && std::fabs(R[j]) <= kQ) L[j] = R[j] = 0.f, ++j;
          if (j == n) break;
          u.clear();  // wakes empty
          u.quietAsleep = false, u.quietRun = 0;
          i0 = j;
        }
        const int m = std::min(256, n - i0);
        std::copy(L + i0, L + i0 + m, inL);
        std::copy(R + i0, R + i0 + m, inR);
        std::fill(u.quietTap, u.quietTap + m, 0.f);
        fxProcess(u, type, p, L + i0, R + i0, m, c, aux, slot);
        int k = 0;
        for (; k < m; ++k) {
          const bool q = std::fabs(inL[k]) <= kQ && std::fabs(inR[k]) <= kQ && std::fabs(L[i0 + k]) <= kQOut && std::fabs(R[i0 + k]) <= kQOut &&
                         u.quietTap[k] <= kQ;
          u.quietRun = q ? u.quietRun + 1 : 0;
          if (u.quietRun >= hold) break;
        }
        if (k < m) {  // asleep from sample k on: the rest of the chunk goes back to its input (silent until it sounds)
          u.quietAsleep = true;
          L[i0 + k] = R[i0 + k] = 0.f;
          std::copy(inL + k + 1, inL + m, L + i0 + k + 1);
          std::copy(inR + k + 1, inR + m, R + i0 + k + 1);
          i0 += k + 1;
        } else {
          i0 += m;
        }
      }
      u.quietPass = false;
      return;
    }
  }
  // K-485 round 2 (measured on the reference's click and sine probes, every unit alone, in chains and at part wet): an
  // imported unit's whole output (wet and dry) is silent for 9 samples from its first input, then comes in as
  // 1 - 0.8 e^(-m / 2.5) - 0.2 e^(-m / 20) (m samples later); two units in a row fade twice. The distortion, compressor
  // and delay keep their own measured starts; the Bode shifter rings differently on the source and the chorus shows no
  // measurable start, so both stay as they were.
  if (!u.fadePass && c.imported && u.fade2 < 1.0 &&
      (type == FxEq || type == FxUtility || type == FxConvolve || type == FxFilter || type == FxHyper || type == FxReverb ||
       type == FxPhaser || type == FxFlanger)) {
    float inL[512], inR[512];
    int i0 = 0;
    u.fadePass = true;
    while (i0 < n) {
      const int m = std::min(512, n - i0);
      std::copy(L + i0, L + i0 + m, inL);
      std::copy(R + i0, R + i0 + m, inR);
      fxProcess(u, type, p, L + i0, R + i0, m, c, aux, slot);
      const double kf = 1.0 - std::exp(-1.0 / 2.5), ks = 1.0 - std::exp(-1.0 / 20.0);
      for (int j = 0; j < m; ++j) {
        if (u.fadeLeft < 0 && (inL[j] != 0.f || inR[j] != 0.f)) u.fadeLeft = 9;
        if (u.fadeLeft > 0) --u.fadeLeft;
        else if (u.fadeLeft == 0) u.fade1 += (1.0 - u.fade1) * kf, u.fade2 += (1.0 - u.fade2) * ks;
        double g = 0.8 * u.fade1 + 0.2 * u.fade2;
        if (u.fade2 > 1.0 - 1e-7) u.fade1 = u.fade2 = g = 1.0;
        L[i0 + j] = static_cast<float>(L[i0 + j] * g), R[i0 + j] = static_cast<float>(R[i0 + j] * g);
      }
      i0 += m;
    }
    u.fadePass = false;
    return;
  }
  // K-398 r21 (measured): an imported distortion's output comes in from its first input through two 12-sample one-pole
  // stages (the reference's answer to a click starts ~12 samples late and rises smoothly)
  if (!u.fadePass && type == FxDistortion && (u.fadeWait || u.fade2 < 1.0)) {
    const int lawI = fxParamIndex(type, "glLaw");
    if (lawI >= 0 && p[lawI] >= 0.5f) {
      float inL[512], inR[512];
      int i0 = 0;
      u.fadePass = true;
      while (i0 < n) {
        const int m = std::min(512, n - i0);
        std::copy(L + i0, L + i0 + m, inL);
        std::copy(R + i0, R + i0 + m, inR);
        fxProcess(u, type, p, L + i0, R + i0, m, c, aux, slot);
        constexpr double k = 1.0 / 12.0;
        for (int j = 0; j < m; ++j) {
          if (u.fadeWait && (inL[j] != 0.f || inR[j] != 0.f)) u.fadeWait = false;
          const double tgt = u.fadeWait ? 0.0 : 1.0;
          u.fade1 += (tgt - u.fade1) * k, u.fade2 += (u.fade1 - u.fade2) * k;
          if (u.fade2 > 1.0 - 1e-7) u.fade1 = u.fade2 = 1.0;
          L[i0 + j] = static_cast<float>(L[i0 + j] * u.fade2), R[i0 + j] = static_cast<float>(R[i0 + j] * u.fade2);
        }
        i0 += m;
      }
      u.fadePass = false;
      return;
    }
  }
  const double sr = u.sr;
  auto P = [&](const char* key) {
    const int i = fxParamIndex(type, key);
    return i < 0 ? 0.0 : fxPlain(type, i, p[i]);
  };
  auto N = [&](const char* key) {
    const int i = fxParamIndex(type, key);
    return i < 0 ? 0.0 : static_cast<double>(p[i]);
  };
  const float wet = static_cast<float>(std::clamp(P("kParamWet") / 100.0, 0.0, 1.0));
  const float out = static_cast<float>(busGain(N("kParamLevelOut")));
  auto rateHz = [&](double norm, bool sync) {
    if (sync) return c.tempo / 60.0 / lfoBeats(norm);
    const int i = fxParamIndex(type, "kParamRate");
    return i < 0 ? 1.0 : fxPlain(type, i, norm);
  };
  float peak = 0;
  const VitalState* vs = (aux && aux->model.vital.active) ? &aux->model.vital : nullptr;
  switch (type) {
    case FxDistortion: {
      if (vs && vs->dist.active) {
        // K-427: Vital 6-mode distortion (-30..+30 dB drive, Soft/Hard/LinFold/SinFold/BitCrush/DownSample + pre/post SVF)
        const auto& vd = vs->dist;
        const double driveDb = std::clamp(P("kParamDrive") * 0.6 - 30.0, -30.0, 30.0);
        const double gain = std::pow(10.0, driveDb / 20.0);
        const double fhz = gl::clampSafe(cutoffHz(N("kParamFreq")), 10.0, sr * 0.46);
        const double q = 0.707 + 8.0 * std::clamp(static_cast<double>(vd.filtReso), 0.0, 1.0);
        const double b = std::clamp(static_cast<double>(vd.filtBlend), 0.0, 2.0);
        const double wl = b <= 1.0 ? 1.0 - b : 0.0;
        const double wb = b <= 1.0 ? b : 2.0 - b;
        const double wh = b <= 1.0 ? 0.0 : b - 1.0;
        const double g = std::tan(3.14159265358979 * fhz / sr), k = 1.0 / q;
        const double a1 = 1.0 / (1.0 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        auto svf = [&](int ch, double x) {
          double& s1 = u.dsv[ch][0];
          double& s2 = u.dsv[ch][1];
          const double v3 = x - s2, v1 = a1 * s1 + a2 * v3, v2 = s2 + a2 * s1 + a3 * v3;
          s1 = 2 * v1 - s1, s2 = 2 * v2 - s2;
          return wl * v2 + wb * v1 + wh * (x - k * v1 - v2);
        };
        const double driveNorm = std::clamp((driveDb + 30.0) / 60.0, 0.0, 1.0);
        const double bits = std::clamp(16.0 - driveNorm * 14.5, 1.5, 16.0);
        const double levels = std::exp2(bits - 1.0);
        const double dsStep = 1.0 / std::max(1.0, (1.0 + 72.0 * driveNorm * driveNorm) * sr / 48000.0);
        for (int i = 0; i < n; ++i) {
          double io[2] = {L[i], R[i]}, x[2] = {L[i], R[i]};
          if (vd.filtOrder == 1) x[0] = svf(0, x[0]), x[1] = svf(1, x[1]);
          if (vd.type == 5) {  // Down Sample
            u.vDistPh += dsStep;
            if (u.vDistPh >= 1.0 || dsStep >= 1.0) {
              u.vDistPh -= std::floor(u.vDistPh);
              u.vDistHold[0] = x[0];
              u.vDistHold[1] = x[1];
            }
            x[0] = u.vDistHold[0], x[1] = u.vDistHold[1];
          } else {
            for (int ch = 0; ch < 2; ++ch) {
              const double v = x[ch] * gain;
              switch (vd.type) {
                case 0: x[ch] = std::tanh(v); break;
                case 1: x[ch] = std::clamp(v, -1.0, 1.0); break;
                case 2: {  // Linear Fold
                  double t = std::fmod(v + 1.0, 4.0);
                  if (t < 0.0) t += 4.0;
                  x[ch] = std::fabs(t - 2.0) - 1.0;
                  break;
                }
                case 3: x[ch] = std::sin(v * 1.5707963267948966); break;
                case 4: {  // Bit Crush
                  const double vc = std::clamp(x[ch], -1.0, 1.0);
                  x[ch] = std::round(vc * levels) / levels;
                  break;
                }
                default: x[ch] = std::tanh(v); break;
              }
            }
          }
          if (vd.filtOrder == 2) x[0] = svf(0, x[0]), x[1] = svf(1, x[1]);
          L[i] = static_cast<float>(io[0] * (1.0 - wet) + x[0] * wet) * out;
          R[i] = static_cast<float>(io[1] * (1.0 - wet) + x[1] * wet) * out;
        }
        break;
      }
      if (N("glLaw") >= 0.5) {
        distImported(u, p, L, R, n, aux, slot, out);
        break;
      }
      // J-203d, measured on the reference with held sines and saws (see plasma_fxdist_dsp.cpp for the
      // shapers): the module halves its output; the filter is a state-variable filter whose TYPE
      // knob fades low-pass -> band-pass (at 50 %, peak gain = Q) -> high-pass, cutoff on the voice
      // filter's law, Q = 0.71 e^(0.46 BW) (BW 0.075 / 1.95 / 7.5: Q 0.73 / 1.71 / 23); downsample
      // holds 1 + 96 d^2 samples at 48 kHz (d = drive 0..1; rates 9.6k / 1.92k / 495 Hz at 20 / 50 /
      // 100 %) and keeps the level; MIX m: wet sin^2(pi m / 2), dry 1 - wet^2 (dry -0.19 / -2.5 /
      // -11.3 dB at 25 / 50 / 75 %); the level knob acts after the mix.
      const int mode = std::clamp(static_cast<int>(std::lround(P("kParamMode"))), 0, 17);
      const float drive = static_cast<float>(std::clamp(P("kParamDrive") / 100.0, 0.0, 1.0));
      const int pp = static_cast<int>(std::lround(P("kParamPrePost")));
      const double fhz = gl::clampSafe(cutoffHz(N("kParamFreq")), 5.0, sr * 0.45);
      const double q = 0.71 * std::exp(0.46 * std::clamp(P("kParamBW"), 0.0, 10.0));
      const double t = std::clamp(P("kParamLPHP") / 100.0, 0.0, 1.0);
      const float wl = static_cast<float>(t <= 0.5 ? 1 - 2 * t : 0), wb = static_cast<float>(t <= 0.5 ? 2 * t : 2 - 2 * t),
                  wh = static_cast<float>(t <= 0.5 ? 0 : 2 * t - 1);
      const double g = std::tan(3.14159265358979 * fhz / sr), k = 1.0 / q;
      const double a1 = 1 / (1 + g * (g + k)), a2 = g * a1, a3 = g * a2;
      auto svf = [&](int ch, float x) {  // TPT state-variable filter (Zavalishin / Simper form)
        double& s1 = u.dsv[ch][0];
        double& s2 = u.dsv[ch][1];
        const double v3 = x - s2, v1 = a1 * s1 + a2 * v3, v2 = s2 + a2 * s1 + a3 * v3;
        s1 = 2 * v1 - s1, s2 = 2 * v2 - s2;
        return static_cast<float>(wl * v2 + wb * v1 + wh * (x - k * v1 - v2));
      };
      const float* ca = aux ? aux->shapeA[static_cast<size_t>(slot)].data() : nullptr;
      const float* cb = aux ? aux->shapeB[static_cast<size_t>(slot)].data() : nullptr;
      const double hold = (1.0 + 96.0 * static_cast<double>(drive) * drive) * sr / 48000.0;
      const double dsStep = 1.0 / std::max(1.0, hold);
      const float wetG = static_cast<float>(std::pow(std::sin(1.5707963267948966 * wet), 2.0)), dryG = 1.f - wetG * wetG;
      const float odGain = static_cast<float>(0.68 * std::pow(74.0, static_cast<double>(drive)));
      constexpr float kFull = 1.657f;  // the source's full scale in Plasma's units (where its clippers sit)
      // X-Shaper (J-203k, fitted and verified against the reference's output with drawn straight and bent
      // curves at drive 0 / 50 / 100 %): the drive crossfades from the first curve (drive 0) to the second
      // (drive 100), it is not a gain. The symmetric mode reads the curve over the input's magnitude (0..1 of
      // full scale) and keeps the sign: the curve C is read at the square root of the magnitude and squared,
      // y = C(sqrt|x|)^2 (a straight rising line is the identity, a falling one stays quiet near the top); the
      // asymmetric mode reads it over -1..1.
      auto look = [](const float* c, float pos) {
        const float s = std::clamp(pos, 0.f, 1.f) * 256.f;
        const int j = std::min(255, static_cast<int>(s));
        return c[j] + (c[j + 1] - c[j]) * (s - static_cast<float>(j));
      };
      auto xcurve = [&](float v, bool asym) {
        if (!ca) return v;
        const float* b = cb ? cb : ca;
        if (asym) {
          const float pos = (v + 1.f) * 0.5f;
          return (look(ca, pos) + (look(b, pos) - look(ca, pos)) * drive) * 2.f - 1.f;
        }
        const float a = std::sqrt(std::fabs(v)), ya = look(ca, a) * look(ca, a), y = ya + (look(b, a) * look(b, a) - ya) * drive;
        return v < 0 ? -y : y;
      };
      for (int i = 0; i < n; ++i) {
        float io[2] = {L[i], R[i]}, x[2] = {L[i], R[i]};
        if (pp == 1) x[0] = svf(0, x[0]), x[1] = svf(1, x[1]);
        if (mode == 8) {  // downsample: sample and hold, level kept
          u.dsPh += dsStep;
          if (u.dsPh >= 1 || dsStep >= 1) u.dsPh -= std::floor(u.dsPh), u.dsHold[0] = x[0], u.dsHold[1] = x[1];
          x[0] = u.dsHold[0], x[1] = u.dsHold[1];
        } else {
          for (int ch = 0; ch < 2; ++ch) {
            if (mode == 11 || mode == 12) {  // X-Shaper
              const float v = std::clamp(x[ch] / kFull, -1.f, 1.f);
              x[ch] = 0.48f * kFull * xcurve(v, mode == 12);
            } else if (mode == 16) {  // overdrive: gain 0.68 * 74^d (-3.4 .. +34 dB), then a hard knee at 2.18
              const float v = x[ch] * odGain, a = std::fabs(v);
              constexpr float kTop = 2.18f, kKnee = 0.3f;
              const float y = a < kTop - kKnee ? a : a > kTop + kKnee ? kTop : a - (a - kTop + kKnee) * (a - kTop + kKnee) / (4 * kKnee);
              x[ch] = 0.5f * (v < 0 ? -y : y);
            } else {
              x[ch] = fxDistTable(mode, drive, x[ch]);
            }
          }
        }
        if (pp == 2) x[0] = svf(0, x[0]), x[1] = svf(1, x[1]);
        L[i] = (io[0] * dryG + x[0] * wetG) * out;
        R[i] = (io[1] * dryG + x[1] * wetG) * out;
      }
      break;
    }
    case FxFlanger:
    case FxPhaser:
    case FxChorus: {
      if (N("glLaw") >= 0.5) {
        if (type == FxChorus) chorusImported(u, p, L, R, n, c, out);
        else if (type == FxPhaser) phaserImported(u, p, L, R, n, c, out);
        else flangerImported(u, p, L, R, n, c, out);
        break;
      }
      const bool sync = N("kParamBeatSync") >= 0.5;
      const double hz = rateHz(N("kParamRate"), sync);
      const double inc = hz / sr;
      const float depth = static_cast<float>(type == FxChorus ? P("kParamDepth") : P("kParamDepth") / 100.0);
      const float fb = static_cast<float>(P("kParamFeedback") / 100.0);
      const double phOff = (type == FxChorus ? 90.0 : P("kParamWidth")) / 360.0;
      // J-203d, measured on the reference with a held saw and the modulation stopped (depth 0): all three share one
      // mix law. With v = the mix (chorus) or half the mix (flanger, phaser) and x = 3v^2 - 2v^3, the output is
      // (1 - x^2) * dry + x * wet: chorus mix 25 / 50 / 75 / 100 gives dry 0.98 / 0.75 / 0.27 / 0 and wet
      // 0.15 / 0.5 / 0.85 / 1; flanger and phaser at mix 100 give dry 0.75 and wet 0.5, at 50 dry 0.98, wet 0.15
      const double mv = type == FxChorus ? wet : wet * 0.5, mx = mv * mv * (3 - 2 * mv);
      const float gDry = static_cast<float>(1 - mx * mx), gWet = static_cast<float>(mx);
      if (type == FxChorus) {
        if (vs && vs->chorus.active && u.chLines[0].b) {
          // K-427: Vital multi-voice Chorus (4/8/12/16 voices, bipolar feedback, wet bandpass)
          const auto& vc = vs->chorus;
          const int voices = std::clamp(vc.voices, 4, 16);
          const float vfb = std::clamp(vc.feedback, -0.95f, 0.95f);
          const double d1 = std::max(0.5, P("kParamDelay")) * sr / 1000.0;
          const double d2 = std::max(0.5, P("kParamDelay2")) * sr / 1000.0;
          const double dep = std::max(0.0, static_cast<double>(depth)) * sr / 1000.0;
          const double q = 0.5 + 1.5 / std::max(0.15, static_cast<double>(vc.spread));
          u.vChBp[0].set(5, sr, gl::clampSafe(static_cast<double>(vc.cutoffHz), 40.0, sr * 0.45), q, 0.0);
          u.vChBp[1].set(5, sr, gl::clampSafe(static_cast<double>(vc.cutoffHz), 40.0, sr * 0.45), q, 0.0);
          const float vNorm = 1.0f / std::sqrt(std::max(1.0f, static_cast<float>(voices) * 0.5f));
          const float vWetG = std::sin(1.57079633f * std::clamp(wet, 0.f, 1.f)), vDryG = std::cos(1.57079633f * std::clamp(wet, 0.f, 1.f));
          const float maxD = static_cast<float>(u.chLines[0].n - 5);
          for (int i = 0; i < n; ++i) {
            u.lfoPh += inc;
            if (u.lfoPh >= 1.0) u.lfoPh -= 1.0;
            const float inL = L[i], inR = R[i];
            float wL = 0.f, wR = 0.f;
            for (int v = 0; v < voices; ++v) {
              const double ph = u.lfoPh + static_cast<double>(v) / static_cast<double>(voices);
              const double m = 0.5 + 0.5 * std::sin(kPi2 * ph);
              const double baseD = (v & 2) ? d2 : d1;
              const float tap = u.chLines[v].tapCubic(gl::clampSafe(static_cast<float>(baseD + m * dep), 2.f, maxD));
              const float src = (v & 1) ? inR : inL;
              u.chLines[v].push(std::clamp(src + tap * vfb, -4.f, 4.f));
              if (v & 1) wR += tap;
              else wL += tap;
            }
            wL *= vNorm;
            wR *= vNorm;
            if (vc.spread < 1.95f) {
              wL = u.vChBp[0].run(0, wL) * 1.4f;
              wR = u.vChBp[1].run(1, wR) * 1.4f;
            }
            // Vital mixes its time effects equal-power: dry cos, wet sin of (pi / 2) x mix
            L[i] = (inL * vDryG + wL * vWetG) * out;
            R[i] = (inR * vDryG + wR * vWetG) * out;
          }
          break;
        }
        // taps sit 0.122 ms past their delay settings (5.122 ms and 0.122 ms at the unset 5 and 0)
        const double d1 = (P("kParamDelay") + 0.122) * sr / 1000.0, d2 = (P("kParamDelay2") + 0.122) * sr / 1000.0, dep = depth * sr / 1000.0;
        const double fc = P("kParamFilt");
        const bool hp = P("kParamFiltMode") >= 0.5;
        u.lpw[0].lp(sr, fc), u.lpw[1].lp(sr, fc);
        for (int i = 0; i < n; ++i) {
          u.lfoPh += inc;
          if (u.lfoPh >= 1) u.lfoPh -= 1;
          float io[2] = {L[i], R[i]};
          for (int ch = 0; ch < 2; ++ch) {
            const double m1 = 0.5 + 0.5 * triLfo(u.lfoPh + ch * 0.25), m2 = 0.5 + 0.5 * triLfo(u.lfoPh + 0.5 + ch * 0.25);
            const float a = u.ml[ch].tap(static_cast<float>(d1 + m1 * dep));
            const float b = u.ml[ch].tap(static_cast<float>(d2 + m2 * dep));
            float w = (a + b) * 0.5f;
            const float f = u.lpw[ch].run(w);
            w = hp ? w - f : f;
            u.ml[ch].push(io[ch] + w * fb * 0.9f);
            io[ch] = io[ch] * gDry + w * gWet;
          }
          L[i] = io[0] * out, R[i] = io[1] * out;
        }
      } else if (type == FxFlanger) {
        if (vs && vs->flanger.active) {
          // K-427: Vital Flanger (pitched centerHz delay + bipolar feedback -1..+1)
          const double ctrD = gl::clampSafe(sr / gl::clampSafe(static_cast<double>(vs->flanger.centerHz), 20.0, sr * 0.25), 2.0, static_cast<double>(u.ml[0].n - 8));
          const double dep = ctrD * 0.48 * std::clamp(static_cast<double>(depth), 0.0, 1.0);
          const float vfb = std::clamp(vs->flanger.feedback, -0.98f, 0.98f);
          // equal-power mix (Vital's flanger mix runs 0..0.5)
          const float fWetG = std::sin(1.57079633f * std::clamp(wet, 0.f, 1.f)), fDryG = std::cos(1.57079633f * std::clamp(wet, 0.f, 1.f));
          for (int i = 0; i < n; ++i) {
            u.lfoPh += inc;
            if (u.lfoPh >= 1.0) u.lfoPh -= 1.0;
            float io[2] = {L[i], R[i]};
            for (int ch = 0; ch < 2; ++ch) {
              const double m = std::sin(kPi2 * (u.lfoPh + ch * phOff));
              const float d = u.ml[ch].tapCubic(static_cast<float>(gl::clampSafe(ctrD + m * dep, 2.0, static_cast<double>(u.ml[ch].n - 5))));
              u.ml[ch].push(std::clamp(io[ch] + d * vfb, -4.f, 4.f));
              io[ch] = io[ch] * fDryG + d * fWetG;
            }
            L[i] = io[0] * out, R[i] = io[1] * out;
          }
          break;
        }
        // shortest delay 0.136 ms (first notch 3.7 kHz at depth 0); feedback is positive, 0.98 * the setting
        // (feedback 50: +4.8 dB at the comb peaks' low end, -8 dB notches). J-203k, delay tracked over a held note
        // (feedback 0): the sweep spans 3.5 ms at full depth, left and right in opposite phase
        const double base = 0.000136 * sr, dep = 0.0035 * sr * depth;
        for (int i = 0; i < n; ++i) {
          u.lfoPh += inc;
          if (u.lfoPh >= 1) u.lfoPh -= 1;
          float io[2] = {L[i], R[i]};
          for (int ch = 0; ch < 2; ++ch) {
            const double m = 0.5 + 0.5 * triLfo(u.lfoPh + ch * phOff);
            const float d = u.ml[ch].tap(static_cast<float>(base + m * dep));
            u.ml[ch].push(std::clamp(io[ch] + d * fb * 0.98f, -4.f, 4.f));
            io[ch] = io[ch] * gDry + d * gWet;
          }
          L[i] = io[0] * out, R[i] = io[1] * out;
        }
      } else {  // phaser
        const double fc = P("kParamFreq");
        const int stages = std::clamp(static_cast<int>(P("kParamNumPoles")) * 2, 2, 32);
        // J-203d, measured with the sweep stopped: 2 * poles first-order allpasses (one notch per pole). With spread
        // (DEPTH 2) 0 they all sit at 1.882 * FREQ; spread 0.5 lays them out about geometrically, around a centre
        // and step that depend on the pole count (fits: 2 poles 3.62 * FREQ, 1.253 apart; 4 poles 2.15, 1.278,
        // FREQ 300 / 600 / 1200 giving 656 / 1292 / 2521 Hz; 6 poles 2.26, 1.140). Feedback is positive, 0.97 * it.
        const double dep2 = std::clamp(P("kParamDepth2"), 0.0, 1.0) * 2.0;
        const double np = std::clamp(stages * 0.5, 2.0, 6.0), t4 = np <= 4 ? (np - 2) / 2 : (np - 4) / 2;
        const double cN = np <= 4 ? 3.62 + (2.153 - 3.62) * t4 : 2.153 + (2.257 - 2.153) * t4;
        const double sN = np <= 4 ? 1.2526 + (1.278 - 1.2526) * t4 : 1.278 + (1.14 - 1.278) * t4;
        const double spr = 1.0 + (sN - 1.0) * dep2, ctr = 1.882 * std::pow(cN / 1.882, dep2);
        for (int i = 0; i < n; ++i) {
          u.lfoPh += inc;
          if (u.lfoPh >= 1) u.lfoPh -= 1;
          float io[2] = {L[i], R[i]};
          for (int ch = 0; ch < 2; ++ch) {
            const double m = triLfo(u.lfoPh + ch * phOff);
            // J-203h, measured (lowest notch tracked over time, feedback 0, FREQ 600): the sweep is linear in Hz and
            // only upward from the resting notches, by 15.2 x depth (depth 100: 0.87 -> 14 kHz, 50: -> 7.5 kHz)
            const double f = fc * ctr * (1.0 + 15.2 * depth * (0.5 + 0.5 * m));
            float x = io[ch] + u.phFb[ch] * fb * 0.97f;
            double fs = f * std::pow(spr, -0.5 * (stages - 1));
            for (int s = 0; s < stages; ++s, fs *= spr) {
              const double w = std::tan(3.14159265358979 * gl::clampSafe(fs, 10.0, sr * 0.45) / sr);
              x = u.ph[ch][s].run(x, static_cast<float>((w - 1) / (w + 1)));
            }
            u.phFb[ch] = std::clamp(x, -4.f, 4.f);
            io[ch] = io[ch] * gDry + x * gWet;
          }
          L[i] = io[0] * out, R[i] = io[1] * out;
        }
      }
      break;
    }
    case FxDelay: {
      const bool sync = N("kParamBeatSync") >= 0.5;
      const bool link = N("kParamLink") >= 0.5;
      const int mode = static_cast<int>(P("kParamMode"));
      if (N("glLaw") >= 0.5) {
        delayImported(u, p, L, R, n, c, sync, link, mode, out);
        break;
      }
      auto secs = [&](double v) {
        if (sync) {
          static const double beats[] = {0.0625, 0.125, 1.0 / 6, 0.1875, 0.25, 1.0 / 3, 0.375, 0.5, 2.0 / 3, 0.75, 1.0, 4.0 / 3, 1.5, 2.0, 3.0, 4.0};
          const int i = std::clamp(static_cast<int>(std::lround(v * 15)), 0, 15);
          return beats[i] * 60.0 / std::max(20.0, c.tempo);
        }
        return 0.001 + 1.999 * v * v;
      };
      const double tl = secs(N("kParamTimeL")) * P("kParamOffsetL");
      const double tr = (link ? secs(N("kParamTimeL")) : secs(N("kParamTimeR"))) * P("kParamOffsetR");
      const float fb = static_cast<float>(std::clamp(P("kParamFeedback") / 100.0, 0.0, 1.0));
      const bool hq = N("kParamHQ") >= 0.5;
      // J-201: the echo filter is a band around FREQ whose width follows Q (octaves): a one-pole
      // low cut and a two-pole high cut, unity in the band, so feedback below 100 % always decays
      // (it peaked at +5 dB before and could run away). Measured on the source with sines
      // around a 1 kHz centre at widths 1, 3 and 5.
      const double f0 = P("kParamFreq"), bw = std::max(0.0, P("kParamBW"));
      u.dbp.set(4, sr, f0 * std::exp2(0.69 + 0.5 * bw), 0.7071, 0);
      for (auto& h : u.dhp) h.lp(sr, f0 * std::exp2(-(0.69 + 0.75 * bw)));
      // dry / echo balance of the mix knob (measured: 25 % keeps the full dry signal, 50 % is
      // -3 dB dry / -6 dB echo, 75 % -12 dB / -2 dB, 100 % echo only)
      static const float kDry[5] = {1.f, 1.f, 0.707f, 0.25f, 0.f}, kWet[5] = {0.f, 0.141f, 0.5f, 0.79f, 1.f};
      const float wq = wet * 4.f;
      const int wi = std::min(3, static_cast<int>(wq));
      const float wf = wq - static_cast<float>(wi);
      const float gDry = kDry[wi] + (kDry[wi + 1] - kDry[wi]) * wf, gWet = kWet[wi] + (kWet[wi + 1] - kWet[wi]) * wf;
      const float dL = static_cast<float>(std::min(tl * sr, static_cast<double>(u.dl[0].n - 8)));
      const float dR = static_cast<float>(std::min(tr * sr, static_cast<double>(u.dl[1].n - 8)));
      if (vs && vs->delay.active) {
        // K-427: Vital Delay (Mono / Stereo / Ping-Pong / Mid Ping-Pong, bipolar feedback -1..+1, bandpass filter)
        const auto& vd = vs->delay;
        const float vfb = std::clamp(vd.feedback, -0.98f, 0.98f);
        const double fc = gl::clampSafe(static_cast<double>(vd.cutoffHz), 20.0, sr * 0.45);
        const double bwV = std::max(0.25, static_cast<double>(vd.spread) * 3.0);
        u.dbp.set(4, sr, std::min(sr * 0.48, fc * std::exp2(0.5 * bwV)), 0.7071, 0);
        for (auto& h : u.dhp) h.lp(sr, std::max(10.0, fc * std::exp2(-0.5 * bwV)));
        for (int i = 0; i < n; ++i) {
          const float a = u.dl[0].tapCubic(dL);
          const float b = u.dl[1].tapCubic(dR);
          const float fa = u.dbp.run(0, a - u.dhp[0].run(a));
          const float fbv = u.dbp.run(1, b - u.dhp[1].run(b));
          float wL = fa, wR = fbv;
          if (vd.style == 0) {  // Mono
            const float monoIn = (L[i] + R[i]) * 0.5f;
            u.dl[0].push(std::clamp(monoIn + fa * vfb, -8.f, 8.f));
            u.dl[1].push(0.f);
            wL = wR = fa;
          } else if (vd.style == 2) {  // Ping-Pong
            u.dl[0].push(std::clamp((L[i] + R[i]) * 0.5f + fbv * vfb, -8.f, 8.f));
            u.dl[1].push(fa);
          } else if (vd.style == 3) {  // Mid Ping-Pong: center first tap at half-delay, then L/R ping-pong
            const float midTap = u.dl[0].tapCubic(std::max(2.f, dL * 0.5f));
            u.dl[0].push(std::clamp((L[i] + R[i]) * 0.5f + fbv * vfb, -8.f, 8.f));
            u.dl[1].push(fa);
            wL = 0.5f * midTap + 0.75f * fa;
            wR = 0.5f * midTap + 0.75f * fbv;
          } else {  // Stereo
            u.dl[0].push(std::clamp(L[i] + fa * vfb, -8.f, 8.f));
            u.dl[1].push(std::clamp(R[i] + fbv * vfb, -8.f, 8.f));
          }
          L[i] = (L[i] * std::cos(1.57079633f * std::clamp(wet, 0.f, 1.f)) + wL * std::sin(1.57079633f * std::clamp(wet, 0.f, 1.f))) * out;  // equal-power (Vital)
          R[i] = (R[i] * std::cos(1.57079633f * std::clamp(wet, 0.f, 1.f)) + wR * std::sin(1.57079633f * std::clamp(wet, 0.f, 1.f))) * out;
        }
        break;
      }
      for (int i = 0; i < n; ++i) {
        const float a = hq ? u.dl[0].tapCubic(dL) : u.dl[0].tap(dL);
        const float b = hq ? u.dl[1].tapCubic(dR) : u.dl[1].tap(dR);
        const float fa = u.dbp.run(0, a - u.dhp[0].run(a)), fbv = u.dbp.run(1, b - u.dhp[1].run(b));
        if (mode == 1) {  // ping-pong: mono input into L, L's echo into R, R's echo back into L
          u.dl[0].push((L[i] + R[i]) * 0.5f + fbv * fb);
          u.dl[1].push(fa);
        } else if (mode == 2) {  // tap -> delay: L tap feeds the R delay line
          u.dl[0].push(L[i] + fa * fb * 0.5f);
          u.dl[1].push(R[i] * 0.5f + fa + fbv * fb);
        } else {
          u.dl[0].push(L[i] + fa * fb);
          u.dl[1].push(R[i] + fbv * fb);
        }
        L[i] = (L[i] * gDry + fa * gWet) * out;
        R[i] = (R[i] * gDry + fbv * gWet) * out;
      }
      break;
    }
    case FxComp: {
      if (vs && vs->comp.active) {
        // K-427: Vital 3-Band OTT Multiband Compressor (independent upper/lower thresholds & ratios per band)
        const auto& vc = vs->comp;
        const double atkS = 0.0005 * std::exp2(8.0 * std::clamp(static_cast<double>(vc.attack), 0.0, 1.0));
        const double relS = 0.005 * std::exp2(8.0 * std::clamp(static_cast<double>(vc.release), 0.0, 1.0));
        const double aAtk = 1.0 - std::exp(-1.0 / std::max(1.0, atkS * sr));
        const double aRel = 1.0 - std::exp(-1.0 / std::max(1.0, relS * sr));
        const double aRms = 1.0 - std::exp(-1.0 / std::max(1.0, 0.005 * sr));
        const float bg[3] = {
            static_cast<float>(dbToGainF(P("kParamGain0"))),
            static_cast<float>(dbToGainF(P("kParamGain1"))),
            static_cast<float>(dbToGainF(P("kParamGain2"))),
        };
        auto evalBand = [&](int b, double pwr) -> float {
          u.vCompP[b] += (pwr - u.vCompP[b]) * aRms;
          const double db = 10.0 * std::log10(std::max(1e-12, u.vCompP[b]));
          double grDb = 0.0;
          const double uThr = static_cast<double>(vc.upperThresh[b]);
          const double lThr = static_cast<double>(vc.lowerThresh[b]);
          const double uRat = std::clamp(static_cast<double>(vc.upperRatio[b]), 0.0, 1.0);
          const double lRat = std::clamp(static_cast<double>(vc.lowerRatio[b]), -1.0, 1.0);  // below 0 expands
          if (db > uThr && uRat > 0.0) grDb = (uThr - db) * uRat;
          else if (db < lThr && db > -90.0 && lRat != 0.0) grDb = (lThr - db) * lRat;
          grDb = std::clamp(grDb, -48.0, 36.0);
          const double coeff = grDb < u.vCompEnv[b] ? aAtk : aRel;
          u.vCompEnv[b] += (grDb - u.vCompEnv[b]) * coeff;
          return static_cast<float>(std::pow(10.0, u.vCompEnv[b] / 20.0));
        };
        if (vc.enabledBands == 3) {  // Single-band mode
          for (int i = 0; i < n; ++i) {
            const double pwr = 0.5 * (static_cast<double>(L[i]) * L[i] + static_cast<double>(R[i]) * R[i]);
            const float g = evalBand(1, pwr) * bg[1];
            u.gr[0] = g;
            const float yl = std::clamp(L[i] * g, -4.f, 4.f);
            const float yr = std::clamp(R[i] * g, -4.f, 4.f);
            L[i] = (L[i] + (yl - L[i]) * wet) * out;
            R[i] = (R[i] + (yr - R[i]) * wet) * out;
          }
        } else {
          u.xo1.set(sr, 120.0);
          u.xo2.set(sr, 2500.0);
          const bool en[3] = {vc.enabledBands == 0 || vc.enabledBands == 1, vc.enabledBands == 0, vc.enabledBands == 0 || vc.enabledBands == 2};
          for (int i = 0; i < n; ++i) {
            float band[3][2];
            for (int ch = 0; ch < 2; ++ch) {
              double lo, rest, mid, hi;
              u.xo1.split(ch, ch ? R[i] : L[i], lo, rest);
              u.xo2.split(ch, rest, mid, hi);
              band[0][ch] = static_cast<float>(lo);
              band[1][ch] = static_cast<float>(mid);
              band[2][ch] = static_cast<float>(hi);
            }
            float yl = 0.f, yr = 0.f, dl = 0.f, dr = 0.f;
            for (int b = 0; b < 3; ++b) {
              const double pwr = 0.5 * (static_cast<double>(band[b][0]) * band[b][0] + static_cast<double>(band[b][1]) * band[b][1]);
              const float g = en[b] ? (evalBand(b, pwr) * bg[b]) : 1.f;
              u.gr[b] = g;
              yl += band[b][0] * g;
              yr += band[b][1] * g;
              dl += band[b][0];
              dr += band[b][1];
            }
            L[i] = (dl + (std::clamp(yl, -4.f, 4.f) - dl) * wet) * out;
            R[i] = (dr + (std::clamp(yr, -4.f, 4.f) - dr) * wet) * out;
          }
        }
        break;
      }
      const bool multi = N("kParamMultiband") >= 0.5;
      if (N("glLaw") >= 0.5) {
        if (multi) mbImported(u, p, L, R, n, compLawFlags(N("glLaw")));
        else compImported(u, p, L, R, n);
        break;
      }
      // J-203c, measured on the reference with a saw at -18.8 dB RMS: the limited level is 60 log10(1 - t)
      // - 2.1 dB RMS (-26.1 / -38.1 / -62.0 at t = 0.6 / 0.75 / 0.9) and bottoms out near -122 at t = 1.
      // Against this detector (peak, gain smoothed in dB) that is a threshold of 60 log10(1 - t) + 8.4.
      // Release time constant = release / 4. Ratios from 100 up act as a limiter that catches at once.
      // Makeup below 1 does nothing; in limiter mode it adds 5.8 (1 - m^-1.6) dB on top (makeup 1.5 / 2
      // / 3 / 4 lift the limited level by 6.2 / 9.8 / 14.3 / 17.2 dB). Latency compensation: 6 ms.
      const double thrDb = 60.0 * std::log10(std::max(0.01, 1.0 - P("kParamThresh"))) + kCompThrOfs;
      const double ratio = P("kParamRatio");
      const bool limiter = ratio >= 100;
      const double atk = P("kParamAttack") / 1000.0, rel = P("kParamRelease") / 1000.0;
      const double mk = std::max(1.0, P("kParamMakeup"));
      const float makeup = static_cast<float>(limiter && !multi ? mk * dbToGainF(5.8 * (1.0 - std::pow(mk, -1.6))) : mk);
      const float aA = limiter ? 0.f : static_cast<float>(std::exp(-1.0 / std::max(1.0, atk * kCompAtkScale * sr))),
                  aR = static_cast<float>(std::exp(-1.0 / std::max(1.0, rel * 0.25 * sr)));
      const bool look = N("kParamLimiterLatencyComp") >= 0.5;
      const int lookN = static_cast<int>(std::lround(sr * 0.00598));
      // e holds the smoothed gain change in dB (<= 0 for reduction, > 0 for upward gain)
      auto gain = [&](float& e, float x, double tdb, double rAbove, double rBelow, double dead) {
        const double db = 20.0 * std::log10(std::max(1e-6f, x));
        double g = 0;
        if (db > tdb) g = (tdb - db) * (1.0 - 1.0 / std::max(1.0, rAbove));
        else if (db < tdb - dead && db > -80) g = (tdb - dead - db) * (1.0 - 1.0 / std::max(1.0, rBelow)) * 0.5;  // upward
        g = std::clamp(g, -150.0, 24.0);
        const float tg = static_cast<float>(g);
        e = tg < e ? tg + (e - tg) * aA : tg + (e - tg) * aR;
        return static_cast<float>(std::pow(10.0, static_cast<double>(e) / 20.0));
      };
      if (!multi) {
        for (int i = 0; i < n; ++i) {
          const float det = std::max(std::fabs(L[i]), std::fabs(R[i]));
          const float g = gain(u.env[0][0], det, thrDb, limiter ? 1e9 : ratio, 1, 999);
          float l = L[i], r = R[i];
          if (look) {
            u.look[0].push(l), u.look[1].push(r);
            l = u.look[0].tapInt(lookN), r = u.look[1].tapInt(lookN);
          }
          float yl = l * g * makeup, yr = r * g * makeup;
          L[i] = (l + (yl - l) * wet) * out;
          R[i] = (r + (yr - r) * wet) * out;
          u.gr[0] = g;
        }
      } else {
        // J-203d, measured on the reference with a held 32.7 Hz sine (deep in the low band; levels are sine RMS
        // in dB of the source's output, Plasma's units read 9.04 dB higher). Downward threshold T vs t:
        // -11.8 / -24.9 / -37.2 / -51.7 / -79.4 / -111.5 at 0.25 / 0.4 / 0.5 / 0.6 / 0.75 / 0.9, piecewise
        // linear in log10(1 - t). Above T the gain falls by r (1 - 1/G) dB per dB (G = global ratio: 1.5 /
        // 4 / 10 measured as 1.5 / 3.7 / 7.5; r = the band's ratio knob, unset 1, 0.5 halves it, 0 = off),
        // and the total change saturates near 40 dB (x / (1 + (x/40)^8)^(1/8): t 0.75 / 0.9 at full scale
        // -39.5 / -40.0). Upward, only when the global BELOW b is above 0: below Tu the gain rises by
        // b f(rb) dB per dB (b 0.25 / 0.5 / 0.75 / 1: 0.25 / 0.5 / 0.73 / 0.99), f = 2 rb - 1
        // of the band's BELOW knob rb (unset 1; 0.5 = flat, 0 = expands);
        // Tu = T - 2.1 - 0.357 D - 0.0306 D^2 (D = deadband: -39.3 / -43.3 / -50.3 at 0 / 7 / 14 with
        // T -37.2). A band's THRESH u scales both by (2 - u)^0.63 (u 0.5 / 1.5: -48.8 / -24.8). Band gains and
        // makeup are plain gains; the module has a one-pole low cut near 11 Hz (-0.5 dB at 32.7 Hz) and
        // its band sum is otherwise flat.
        u.xo1.set(sr, P("kParamXoverLow"));
        u.xo2.set(sr, std::max(P("kParamXoverLow") * 1.5, P("kParamXoverHi")));
        u.dhp[0].lp(sr, 11.4), u.dhp[1].lp(sr, 11.4);
        const double tk = std::clamp(P("kParamThresh"), 0.0, 1.0);
        double tRms;
        {
          static const double lx[] = {0, -0.1249, -0.2218, -0.3010, -0.3979, -0.6021, -1.0}, ty[] = {5.1, -11.8, -24.9, -37.2, -51.7, -79.4, -111.5};
          const double lt = std::log10(std::max(1e-4, 1.0 - tk));
          if (lt <= lx[6]) {
            tRms = ty[6] + 80.6 * (lt - lx[6]);
          } else {
            int j = 1;
            while (j < 6 && lt < lx[j]) ++j;
            tRms = ty[j - 1] + (ty[j] - ty[j - 1]) * (lt - lx[j - 1]) / (lx[j] - lx[j - 1]);
          }
        }
        const double slopeG = 1.0 - 1.0 / std::max(1.0, ratio);
        const double upB = std::clamp(P("kParamRatioBelow"), 0.0, 1.0);
        static const char* const kUd[3] = {"kParamThreshUD0", "kParamThreshUD1", "kParamThreshUD2"};
        static const char* const kDz[3] = {"kParamDeadband0", "kParamDeadband1", "kParamDeadband2"};
        static const char* const kRa[3] = {"kParamRatio0", "kParamRatio1", "kParamRatio2"};
        static const char* const kRb[3] = {"kParamRatioBelow0", "kParamRatioBelow1", "kParamRatioBelow2"};
        static const char* const kBg[3] = {"kParamGain0", "kParamGain1", "kParamGain2"};
        const float aAm = static_cast<float>(std::exp(-1.0 / (0.0005 * sr)));
        const float aRms = static_cast<float>(std::exp(-1.0 / (kMbRmsMs * 0.001 * sr)));
        const double kMbOfs = kMbOfsDb;  // source sine RMS dB -> this detector's reading in Plasma's units
        double mT[3], mTu[3], mS[3], mU[3];
        float bg[3];
        for (int b = 0; b < 3; ++b) {
          const double tb = tRms * std::pow(std::max(0.0, 2.0 - P(kUd[b]) / 100.0), 0.63);
          const double dz = std::max(0.0, P(kDz[b]));
          const double r = std::clamp(P(kRa[b]), 0.0, 1.0), rb = std::clamp(P(kRb[b]), 0.0, 1.0);
          mT[b] = tb + kMbOfs;
          mTu[b] = tb - 2.1 - 0.357 * dz - 0.0306 * dz * dz + kMbOfs;
          mS[b] = r * slopeG;
          mU[b] = upB * (2.0 * rb - 1.0);
          bg[b] = static_cast<float>(dbToGainF(P(kBg[b])));
        }
        // the band level is a short running mean of the power (two one-pole stages, so a held tone reads
        // its RMS and a note onset is caught within about 10 ms) that falls with the RELEASE time; the
        // source ignores ATTACK in this mode (10 / 100 / 1000 ms render alike). The gain is lightly smoothed.
        auto mgain = [&](float* e, float& gs, float pw, int b) {
          e[0] = pw + (e[0] - pw) * aRms;
          e[1] = e[0] + (e[1] - e[0]) * aRms;
          e[2] = e[1] > e[2] ? e[1] : e[1] + (e[2] - e[1]) * aR;
          const double db = 10.0 * std::log10(std::max(1e-12f, e[2]));
          double g = 0;
          if (db > mT[b]) g = (mT[b] - db) * mS[b];
          if (mU[b] != 0 && db > -110) {  // upward (or expanding), soft knee 6 dB wide around its threshold
            constexpr double kW = 6;
            const double over = mTu[b] - db;
            const double up = over >= kW / 2 ? over : over > -kW / 2 ? (over + kW / 2) * (over + kW / 2) / (2 * kW) : 0;
            g += up * mU[b];
          }
          const double q = g / 40.0, q2 = q * q;
          g /= std::pow(1.0 + q2 * q2 * q2 * q2, 1.0 / 8.0);  // saturates near +-40 dB
          const float tg = static_cast<float>(g);
          gs = tg + (gs - tg) * aAm;
          return static_cast<float>(std::pow(10.0, static_cast<double>(gs) / 20.0));
        };
        for (int i = 0; i < n; ++i) {
          float band[3][2];
          for (int ch = 0; ch < 2; ++ch) {
            double lo, rest, mid, hi;
            const float xin = ch ? R[i] : L[i];
            u.xo1.split(ch, xin - u.dhp[ch].run(xin), lo, rest);
            u.xo2.split(ch, rest, mid, hi);
            band[0][ch] = static_cast<float>(lo), band[1][ch] = static_cast<float>(mid), band[2][ch] = static_cast<float>(hi);
          }
          float yl = 0, yr = 0, dl = 0, dr = 0;
          for (int b = 0; b < 3; ++b) {
            const float det = std::max(band[b][0] * band[b][0], band[b][1] * band[b][1]);
            const float g = mgain(u.mbEnv[b], u.env[b][0], det, b) * bg[b];
            yl += band[b][0] * g, yr += band[b][1] * g;
            dl += band[b][0], dr += band[b][1];
            u.gr[b] = g;
          }
          yl *= makeup, yr *= makeup;
          // J-203f, measured (ratio 1, MIX 50 %): the source stays flat, so the dry part is the bands'
          // plain sum (the crossovers' phase), not the input, which would cancel around the crossovers
          L[i] = (dl + (yl - dl) * wet) * out;
          R[i] = (dr + (yr - dr) * wet) * out;
        }
      }
      break;
    }
    case FxReverb: {
      if (N("glLaw") >= 0.5 && !u.rx[0].b) break;  // no model lines (a bank made for another type)
      if (N("glLaw") >= 0.5) {
        reverbImported(u, p, L, R, n, c, out);
        break;
      }
      // J-203c: the decay of each type follows tables measured on the reference (Schroeder RT60 in the
      // 125 Hz / 1 kHz / 8 kHz octaves of a held note's tail; wet 100, other values at their defaults).
      // Which knobs set the decay depends on the type: Plate = size (feedback darkens the tail), Hall =
      // size and the delay knob, Vintage = size, the A diffusion and the delay knob, Abyss = size and
      // shape, Space = size and the delay knob. Plate keeps the width knob; Hall, Vintage and Abyss are
      // wide whatever its value; Space is mono. Only the Plate waits before its tail (32 .. 128 ms with
      // size). Mix: dry 1 - m^2, wet m (wet 20 / 50: dry -0.2 / -2.6 dB on the source).
      const int rtype = std::clamp(static_cast<int>(P("kParamType")), 0, 4);
      const double sz = P("kParamSize"), dk = P("kParamDelay"), fbk = P("kParamFeedback");
      auto tab = [](const double* xs, const double* ys, int n, double x) {
        if (x <= xs[0]) return ys[0];
        for (int i = 1; i < n; ++i)
          if (x <= xs[i]) return ys[i - 1] * std::pow(ys[i] / ys[i - 1], (x - xs[i - 1]) / (xs[i] - xs[i - 1]));
        return ys[n - 1];
      };
      auto gLin = [](const double* xs, const double* ys, int n, double x) {  // linear in dB
        if (x <= xs[0]) return ys[0];
        for (int i = 1; i < n; ++i)
          if (x <= xs[i]) return ys[i - 1] + (ys[i] - ys[i - 1]) * (x - xs[i - 1]) / (xs[i] - xs[i - 1]);
        return ys[n - 1];
      };
      // wet level: the source keeps a hall's wet energy nearly level as it grows; fitted per type (dB)
      double rtM = 1, rtLo = 1, rtHi = 1, preS = 0, wetG = 1, width = 1;
      switch (rtype) {
        case 0: {  // plate
          static const double xs[] = {0, 15, 35, 50, 60, 100}, ys[] = {0.43, 0.77, 2.77, 6.96, 10.2, 10.5};
          static const double fx[] = {0, 25, 40, 50, 60, 75, 90, 100}, fm[] = {1.0, 1.0, 0.97, 0.95, 0.92, 0.77, 0.42, 0.18},
                              fh[] = {1.06, 0.9, 0.66, 0.54, 0.38, 0.28, 0.22, 0.21};
          const double t = tab(xs, ys, 6, sz);
          // J-203f: low / high octave decay against the mid one per size (noise bursts, Schroeder RT60)
          static const double rx[] = {0, 35, 70, 100}, rl[] = {1.04, 1.12, 0.98, 1.0}, rh[] = {1.27, 0.77, 0.55, 0.57};
          rtM = t * tab(fx, fm, 8, fbk), rtHi = t * tab(rx, rh, 4, sz) * tab(fx, fh, 8, fbk) / 0.9, rtLo = t * tab(rx, rl, 4, sz);
          static const double ox[] = {0, 35, 50, 60, 70}, oy[] = {0.0, 0.0, 0.02, 0.045, 0.06};
          preS = gLin(ox, oy, 5, sz);
          static const double gx[] = {0, 35, 70, 100}, gy[] = {-5.8, -5.6, -5.3, -4.7};
          width = P("kParamWidth") / 100.0, wetG = dbToGainF(gLin(gx, gy, 4, sz));
          break;
        }
        case 1: {  // hall: bilinear over size x delay knob (log RT)
          static const double sx[] = {0, 35, 70, 100}, dx[] = {0, 31.25, 100, 250};
          // J-203f: each octave (125 Hz, 1 kHz, 8 kHz) has its own size x delay table, measured with noise bursts:
          // the delay knob lengthens the lows far more than the highs on small halls
          static const double tl[4][4] = {{0.35, 2.30, 13.84, 9.20}, {1.12, 3.71, 15.10, 8.34}, {4.0, 4.27, 15.26, 8.22}, {11.25, 11.26, 13.54, 7.70}};
          static const double tm[4][4] = {{0.51, 1.74, 3.92, 4.88}, {1.25, 2.51, 8.50, 14.16}, {3.94, 4.22, 12.90, 12.13}, {11.01, 11.04, 13.70, 8.99}};
          static const double th[4][4] = {{0.50, 0.86, 1.15, 1.23}, {1.22, 1.92, 3.47, 4.16}, {4.0, 4.19, 8.58, 12.77}, {11.10, 11.12, 13.30, 12.27}};
          auto idx = [](const double* xs, double x, int& i, double& f) {
            i = 0;
            while (i < 2 && x > xs[i + 1]) ++i;
            f = std::clamp((x - xs[i]) / (xs[i + 1] - xs[i]), 0.0, 1.0);
          };
          int i, j;
          double fi, fj;
          idx(sx, sz, i, fi), idx(dx, dk, j, fj);
          auto bil = [&](const double (&t)[4][4]) {
            const double l00 = std::log(t[i][j]), l01 = std::log(t[i][j + 1]), l10 = std::log(t[i + 1][j]), l11 = std::log(t[i + 1][j + 1]);
            return std::exp((l00 * (1 - fj) + l01 * fj) * (1 - fi) + (l10 * (1 - fj) + l11 * fj) * fi);
          };
          rtM = bil(tm), rtLo = bil(tl), rtHi = bil(th);
          // wet energy of a noise burst against the dry one, per size x delay (dB, J-203f)
          static const double tg[4][4] = {{5.8, 4.4, 4.1, 5.2}, {2.0, 0.1, -1.4, -0.5}, {-3.9, -4.0, -6.1, -5.2}, {-8.5, -8.5, -8.7, -6.1}};
          const double gdb = (tg[i][j] * (1 - fj) + tg[i][j + 1] * fj) * (1 - fi) + (tg[i + 1][j] * (1 - fj) + tg[i + 1][j + 1] * fj) * fi;
          width = 0.85, wetG = dbToGainF(gdb);
          break;
        }
        case 2: {  // vintage
          static const double xs[] = {0, 15, 35, 50, 70, 85, 100}, ys[] = {0.69, 0.9, 1.41, 2.0, 3.66, 7.15, 11.0};
          static const double vx[] = {0, 25, 50, 70, 85, 100}, vy[] = {0.47, 0.46, 1.1, 1.0, 1.36, 2.14};
          rtM = tab(xs, ys, 7, sz) * tab(vx, vy, 6, P("kParamVintageScale")) * (dk < 15 ? 0.5 + dk / 30.0 : 1.0);
          static const double rx[] = {0, 35, 70, 100}, rl[] = {0.97, 1.01, 1.13, 0.6}, rh[] = {0.97, 0.59, 0.41, 0.23};
          rtHi = rtM * tab(rx, rh, 4, sz), rtLo = rtM * tab(rx, rl, 4, sz);
          static const double gx[] = {0, 35, 70, 100}, gy[] = {3.3, 1.4, -1.2, 2.0};
          width = 1.3, wetG = dbToGainF(gLin(gx, gy, 4, sz)), preS = 0.12;
          break;
        }
        case 3: {  // abyss
          static const double xs[] = {0, 15, 35, 50, 70, 85, 100}, ys[] = {5.06, 7.0, 10.6, 12.5, 15.3, 14.5, 13.6};
          static const double mx[] = {0, 10, 25, 35, 50, 72, 100}, my[] = {1.4, 1.65, 0.78, 0.78, 0.4, 1.0, 0.07};
          static const double dx[] = {0, 31.25, 60, 150, 250}, dy[] = {1.0, 1.0, 1.17, 2.3, 2.9};
          rtM = tab(xs, ys, 7, sz) * tab(mx, my, 7, P("kParamMode")) * tab(dx, dy, 5, dk);
          static const double rx[] = {0, 35, 70, 100}, rl[] = {0.75, 1.02, 0.85, 0.54}, rh[] = {0.61, 0.69, 0.72, 0.86};
          rtHi = rtM * tab(rx, rh, 4, sz), rtLo = rtM * tab(rx, rl, 4, sz);
          static const double gx[] = {0, 35, 70, 100}, gy[] = {-5.7, -8.25, -8.8, -7.9};
          width = 0.7, wetG = dbToGainF(gLin(gx, gy, 4, sz));
          break;
        }
        default: {  // space
          static const double xs[] = {0, 35, 50, 70, 85, 100}, ys[] = {0.61, 0.88, 1.12, 1.54, 1.9, 2.29};
          static const double dx[] = {0, 15, 31.25, 60, 150, 250}, dy[] = {0.65, 0.85, 1.0, 1.45, 3.3, 12.0};
          rtM = tab(xs, ys, 6, sz) * tab(dx, dy, 6, dk);
          static const double rx[] = {0, 35, 70, 100}, rl[] = {1.02, 1.03, 1.18, 1.0}, rh[] = {0.84, 0.73, 0.75, 0.67};
          rtHi = rtM * tab(rx, rh, 4, sz), rtLo = rtM * tab(rx, rl, 4, sz);
          static const double gx[] = {0, 35, 70, 100}, gy[] = {8.4, 7.3, 4.9, 3.8};
          width = 0, wetG = dbToGainF(gLin(gx, gy, 4, sz) - 0.04 * (dk - 31.25));
          break;
        }
      }
      if (N("glLaw") >= 0.5) {
        // imported law (verified against the reference's output): every type has the pre-delay, free
        // 2.5 p^5 s, synced 1/96 .. 6 beats in steps x1, x4/3, x3/2, x2 per octave (p = the PRE-DLY knob)
        const double pd = std::clamp(N("kParamPreDelay"), 0.0, 1.0);
        if (N("kParamPreDelayBeatSync") >= 0.5) {
          const int i = static_cast<int>(std::lround(28.0 * pd)) + 13;
          static const double kStep[3] = {1.0, 4.0 / 3.0, 0.75};
          const double beats = std::exp2(std::round(i / 3.0) - 11.0) * kStep[i % 3];
          preS += beats * 60.0 / std::max(20.0, c.tempo);
        } else {
          preS += 2.5 * pd * pd * pd * pd * pd;
        }
      } else if (rtype == 0 && N("kParamPreDelayBeatSync") >= 0.5) {
        preS += P("kParamPreDelay") * 60.0 / std::max(20.0, c.tempo);
      }
      const double size = rtype == 0 ? 0.6 + 0.8 * std::clamp(sz / 100.0, 0.0, 1.0) : 0.5;
      // J-203f: the wet tone (white noise through the source, 1/3-octave transfer of a held note at mix 100) as
      // a shelf curve per type: the curve at the unset cuts plus the LOW CUT and HIGH CUT changes, each
      // measured along its own knob (plasma_fx_reverb_tone.inc)
      {
        float db[ShelfEq::kN + 1];
        reverbTone(rtype, P("kParamFreq"), P("kParamFreqB"), db);
        u.rvEq.set(sr, db);
      }
      if (rtype == 2) {
        // J-203h, measured (1/3-octave transfer, mix 100): the vintage wet ends at 16 kHz like a reduced-rate
        // design, -14.4 dB in the 16 kHz band and -43 dB at 20 kHz (the hall: -2.1 / -2.5 dB): an 8-pole
        // Butterworth low-pass at 16 kHz
        static const double kBwQ[4] = {0.5098, 0.6013, 0.9000, 2.5629};
        for (int k = 0; k < 4; ++k) u.rvBw[k].set(4, sr, std::min(16000.0, sr * 0.45), kBwQ[k], 0);
      }
      const double diffA = 0.7, diffB = 0.7;
      const double spinR = 0.05 + 3.0 * P("kParamSpinRate") / 100.0, spinD = P("kParamSpinDepth") / 100.0 * (rtype == 4 ? 2.5 : 1.0);
      static const double base[5][8] = {
          {0.0297, 0.0371, 0.0411, 0.0437, 0.0533, 0.0617, 0.0713, 0.0797},  // plate: dense, short
          {0.0503, 0.0617, 0.0731, 0.0853, 0.0967, 0.1093, 0.1201, 0.1327},  // hall
          {0.0411, 0.0529, 0.0613, 0.0703, 0.0811, 0.0919, 0.1013, 0.1129},  // vintage
          {0.0897, 0.1013, 0.1201, 0.1327, 0.1499, 0.1621, 0.1777, 0.1913},  // abyss
          {0.0731, 0.0853, 0.0997, 0.1129, 0.1277, 0.1409, 0.1553, 0.1697},  // space
      };
      const double kRvKLo = std::tan(3.14159265358979 * 300.0 / sr), kRvKHi = std::tan(3.14159265358979 * std::min(3500.0, sr * 0.4) / sr);
      double len[8], g[8], gL[8], gH[8];
      for (int k = 0; k < 8; ++k) {
        len[k] = std::min(base[rtype][k] * size * sr, static_cast<double>(u.rv[k].n - 16));
        const double ts = len[k] / sr;
        g[k] = std::pow(10.0, -3.0 * ts / std::max(0.05, rtM));
        gL[k] = std::pow(10.0, -3.0 * ts / std::max(0.05, rtLo));
        gH[k] = std::pow(10.0, -3.0 * ts / std::max(0.05, rtHi));
        // J-203f: the loop gain per band as a product of shelves (lows below ~300 Hz at gL, highs above ~3.5 kHz
        // at gH): each band then decays at its own time, which the summed one-poles before could not hold
        u.rvG[k] = static_cast<float>(gL[k]);
        u.rvLs[k].set(kRvKLo, g[k] / gL[k]);
        u.rvHs[k].set(kRvKHi, gH[k] / g[k]);
      }
      const float wetF = static_cast<float>(wet * wetG), dryF = 1.f - wet * wet;
      const float preD = static_cast<float>(gl::clampSafe(preS * sr, 1.0, static_cast<double>(u.pre[0].n - 8)));
      // early sound: the source's hall speaks at once when small and builds slowly when large; the
      // vintage builds over its first 100 ms or so; the abyss starts loud
      const float early = static_cast<float>(rtype == 1 ? 0.3 * (1 - sz / 100) * (1 - sz / 100) : rtype == 3 ? 1.0 : rtype == 4 ? 0.35 : 0.0);
      const double modInc = spinR / sr;
      for (int i = 0; i < n; ++i) {
        u.pre[0].push(L[i]), u.pre[1].push(R[i]);
        float in[2] = {u.pre[0].tap(preD), u.pre[1].tap(preD)};
        if (rtype == 2) {  // vintage: a touch of grit
          in[0] = std::round(in[0] * 2048.f) / 2048.f, in[1] = std::round(in[1] * 2048.f) / 2048.f;
        }
        // input diffusion
        for (int d = 0; d < 4; ++d)
          for (int ch = 0; ch < 2; ++ch) {
            const double dl = (0.0047 + 0.0031 * d + ch * 0.0007) * sr * (d < 2 ? 1.0 : 1.3);
            in[ch] = u.dif[d][ch].run(in[ch], static_cast<float>((d < 2 ? diffA : diffB) * 0.75), static_cast<float>(dl));
          }
        u.rvMod += modInc;
        if (u.rvMod >= 1) u.rvMod -= 1;
        float tap[8];
        for (int k = 0; k < 8; ++k) {
          const double m = spinD * 0.0008 * sr * std::sin(kPi2 * (u.rvMod + k * 0.125));
          const float x = u.rv[k].tapAp(static_cast<float>(len[k] + m), u.rvAp[k]);
          // three-band decay: highs at gH, mids at g, lows at gL
          tap[k] = u.rvHs[k].run(u.rvLs[k].run(x * u.rvG[k]));
        }
        // 8x8 Hadamard-style mix
        float h[8];
        for (int k = 0; k < 8; ++k) h[k] = tap[k];
        for (int s = 1; s < 8; s <<= 1)
          for (int k = 0; k < 8; k += s * 2)
            for (int j = k; j < k + s; ++j) {
              const float a = h[j], b = h[j + s];
              h[j] = a + b, h[j + s] = a - b;
            }
        for (int k = 0; k < 8; ++k) u.rv[k].push(std::clamp(h[k] * 0.35355339f + in[k & 1], -8.f, 8.f));
        float wl = (tap[0] + tap[2] + tap[4] + tap[6]) * 0.35f + in[0] * early, wr = (tap[1] + tap[3] + tap[5] + tap[7]) * 0.35f + in[1] * early;
        wl = u.rvEq.run(0, wl), wr = u.rvEq.run(1, wr);
        if (rtype == 2)
          for (auto& b : u.rvBw) wl = b.run(0, wl), wr = b.run(1, wr);
        const float mid = (wl + wr) * 0.5f, side = (wl - wr) * 0.5f * static_cast<float>(width);
        wl = mid + side, wr = mid - side;
        L[i] = (L[i] * dryF + wl * wetF) * out;
        R[i] = (R[i] * dryF + wr * wetF) * out;
      }
      break;
    }
    case FxEq: {
      if (vs && vs->eq.active) {
        // K-427: Vital 3-Band EQ (Low Shelf/HP + Band Bell/Notch + High Shelf/LP)
        const auto& ve = vs->eq;
        auto vq = [](double r) { return 0.35 + 8.0 * std::clamp(r, 0.0, 1.0) * std::clamp(r, 0.0, 1.0); };
        const int kLow = ve.lowMode == 1 ? 3 : 0;
        const int kHigh = ve.highMode == 1 ? 4 : 2;
        u.eq1.set(kLow, sr, P("kParamFreq1"), vq(ve.lowReso), P("kParamGain1"));
        u.eqMid.set(1, sr, gl::clampSafe(static_cast<double>(ve.bandHz), 16.0, sr * 0.45), vq(ve.bandReso),
                    ve.bandMode == 1 ? -24.0 : static_cast<double>(ve.bandGainDb));
        u.eq2.set(kHigh, sr, P("kParamFreq2"), vq(ve.highReso), P("kParamGain2"));
        for (int i = 0; i < n; ++i) {
          L[i] = u.eq2.run(0, u.eqMid.run(0, u.eq1.run(0, L[i]))) * out;
          R[i] = u.eq2.run(1, u.eqMid.run(1, u.eq1.run(1, R[i]))) * out;
        }
        break;
      }
      static const int k1[3] = {0, 1, 3}, k2[3] = {2, 1, 4};
      const int t1 = std::clamp(static_cast<int>(P("kParamType1")), 0, 2), t2 = std::clamp(static_cast<int>(P("kParamType2")), 0, 2);
      // J-203c: Q = 0.1 + 18.9 * (reso / 100)^4 (measured on the reference: the low-pass gain at the
      // cutoff is -20.0 / -17.7 / -4.7 / 8.1 / 17.9 / 25.6 dB at reso 0 / 20 / 40 / 60 / 80 / 100)
      // The shelves: Q = 0.4 + 1.73 * (reso / 100)^3 (shelf shapes matched at reso 0 / 25 / 50 / 75 / 90 / 100).
      auto eqQ = [](double reso, bool shelf) {
        const double r = std::clamp(reso / 100.0, 0.0, 1.0);
        return shelf ? 0.4 + 1.73 * r * r * r : 0.1 + 18.9 * r * r * r * r;
      };
      u.eq1.set(k1[t1], sr, P("kParamFreq1"), eqQ(P("kParamReso1"), t1 == 0), P("kParamGain1"));
      u.eq2.set(k2[t2], sr, P("kParamFreq2"), eqQ(P("kParamReso2"), t2 == 0), P("kParamGain2"));
      for (int i = 0; i < n; ++i) {
        L[i] = u.eq2.run(0, u.eq1.run(0, L[i])) * out;
        R[i] = u.eq2.run(1, u.eq1.run(1, R[i])) * out;
      }
      break;
    }
    case FxFilter: {
      if (vs && vs->filtFx.active) {
        const auto& vf = vs->filtFx;
        const double hz = gl::clampSafe(cutoffHz(std::clamp(N("kParamFreq"), 0.0, 1.0)), 8.0, sr * 0.48);
        const double res = std::clamp(P("kParamReso") / 100.0, 0.0, 1.0);
        const double drvDb = std::clamp(P("kParamDrive") * 0.2, 0.0, 20.0);
        const double blend = std::clamp(P("kParamVar") / 50.0, 0.0, 2.0);
        const double spread = (P("kParamStereo") / 100.0 - 0.5) * 48.0;
        const int sub = 32;
        for (int i0 = 0; i0 < n; i0 += sub) {
          const int m = std::min(sub, n - i0);
          u.filt->setVital(vf.model, vf.style, sr, hz, res, drvDb, blend, vf.blendTranspose,
                           vf.formantX, vf.formantY, vf.formantTranspose, vf.formantRes, vf.formantSpread, spread);
          for (int i = i0; i < i0 + m; ++i) {
            float l = L[i], r = R[i];
            u.filt->process(l, r);
            L[i] = (L[i] * (1.f - wet) + l * wet) * out;
            R[i] = (R[i] * (1.f - wet) + r * wet) * out;
          }
        }
        break;
      }
      const int ft = static_cast<int>(P("kParamType"));
      double hz = cutoffHz(std::clamp(N("kParamFreq") + (c.driveBoost ? 0.0 : N("kParamX") * 0.25), 0.0, 1.0));
      const double res = std::clamp(P("kParamReso") / 100.0 + (c.driveBoost ? 0.0 : N("kParamY") * 0.25), 0.0, 1.0);
      const bool clean = N("kParamPad") >= 0.5;
      const double spread = (P("kParamStereo") / 100.0 - 0.5) * 48.0;
      // J-203f, measured (low-pass at 88 Hz, noise in): MIX follows the distortion's law, dry 1 - wet^2 with
      // wet sin^2(pi m / 2) (the dry part reads -0.2 / -2.5 / -11.3 dB at 25 / 50 / 75 %)
      const float fWet = static_cast<float>(std::pow(std::sin(1.5707963267948966 * wet), 2.0)), fDry = 1.f - fWet * fWet;
      const int sub = 32;
      for (int i0 = 0; i0 < n; i0 += sub) {
        const int m = std::min(sub, n - i0);
        // imports (boost): PAD keeps the drive's gain and lifts its clip; Plasma's own CLEAN drops the drive
        const PzBank* pz = aux ? &aux->model.fxExtra[static_cast<size_t>(slot)].pz : nullptr;
        u.filt->set(ft, sr, hz, res, clean && !c.driveBoost ? 0.0 : P("kParamDrive") / 100.0, P("kParamVar") / 100.0, spread,
                    c.driveBoost, clean, pz, N("kParamX"), N("kParamY"));
        for (int i = i0; i < i0 + m; ++i) {
          float l = L[i], r = R[i];
          u.filt->process(l, r);
          L[i] = (L[i] * fDry + l * fWet) * out;
          R[i] = (R[i] * fDry + r * fWet) * out;
        }
      }
      break;
    }
    case FxHyper: {
      // J-203h, measured on the reference (deterministic white noise in, impulse responses per 21 ms window):
      // - each side carries its own voices (UNISON 1..7: 0 / 1 / 2 / 3 / 5 / 5 / 7 per side), each a plain
      //   delay read with a linear tap at gain 0.97; the voices' sum passes a 2-pole low cut (253 Hz, Q 0.75:
      //   the negative tail after every tap) and is not normalised (unison 4, detune 0: +10 dB near 500 Hz)
      // - every voice's delay runs a triangle between 1 sample and 1 + 0.5 * (0.0004 + 0.0004 * DETUNE (%)) * sr
      //   (J-203k: 10.6 samples at 48 kHz for detune 0, 20 ms at 100 %), at 1e-4 * RATE^2 Hz (rate 10: 100 s
      //   per cycle, 40: 6.3 s, 100: 1.0 s; rate 0 holds the delays), so the voices hold small constant pitch
      //   offsets that reverse at the ends; each voice has its own fixed start phase and rate multiple per
      //   side (kHyperPh0 / kHyperRate), so the sides differ even at detune 0
      // - MIX m: wet x = 3m^2 - 2m^3 (the chorus law), dry 1 - 5/9 x (0.444 at 100 %); unison 1 passes the
      //   input untouched at any mix
      const bool law = N("glLaw") >= 0.5;
      // K-398: read unrounded normalized kParamUnison when glLaw is active so encoded 4.5 (4 voices/side) isn't rounded by fxPlain.
      const double up = law ? N("kParamUnison") * 7.0 : P("kParamUnison");
      const int nSide = (law && std::fabs(up - 4.5) < 0.25) ? 4
                        : (law && std::lround(up) == 6)     ? 6
                                                            : kHyperSide[std::clamp(static_cast<int>(std::lround(up)), 0, 7)];
      const double det = std::clamp(P("kParamDetune"), 0.0, 100.0), rt = std::clamp(P("kParamRate"), 0.0, 100.0);
      const double dLo = 1.0, dHi = 1.0 + 0.5 * (0.0004 + 0.0004 * det) * sr;
      const double fHz = 1e-4 * rt * rt;
      const double mv = std::clamp(static_cast<double>(wet), 0.0, 1.0), mx = mv * mv * (3 - 2 * mv);
      const float gW = nSide > 0 ? static_cast<float>(mx) * kHyperVoice : 0.f, gD = nSide > 0 ? static_cast<float>(1 - mx * 5.0 / 9.0) : 1.f;
      const bool retrig = N("kParamRetrig") >= 0.5;
      const bool hasSavedPh = law && aux && slot >= 0 && slot < kFxSlots && aux->model.fxExtra[static_cast<size_t>(slot)].hasHyperPh;
      if (!u.hyInit || (retrig && c.noteRetrig)) {
        for (int ch = 0; ch < 2; ++ch)
          for (int v = 0; v < 7; ++v)
            u.hyPh[ch * 8 + v] = retrig ? 0.0
                                        : (hasSavedPh ? static_cast<double>(aux->model.fxExtra[static_cast<size_t>(slot)].hyperPh[static_cast<size_t>(ch)][static_cast<size_t>(v)])
                                                      : kHyperPh0[ch][v]);
        u.hyInit = true;
      }
      u.hyHp.set(3, sr, kHyperHpHz, kHyperHpQ, 0);
      const float dimWet = static_cast<float>(P("kParamDimEWet") / 100.0);
      const double dimSize = P("kParamDimESize") / 100.0;
      const float dimOut = static_cast<float>(busGain(N("kParamDimELevelOut")));
      for (int i = 0; i < n; ++i) {
        if (!u.hyActive && (std::fabs(L[i]) > 1e-12f || std::fabs(R[i]) > 1e-12f)) u.hyActive = true;
        u.ml[0].push(L[i]), u.ml[1].push(R[i]);
        float l = L[i], r = R[i];
        if (nSide > 0 && (!law || u.hyActive)) {
          float hs[2] = {0, 0};
          for (int ch = 0; ch < 2; ++ch)
            for (int v = 0; v < nSide; ++v) {
              double& ph = u.hyPh[ch * 8 + v];
              ph += fHz * (law ? kHyperRateImp[ch][v] : kHyperRate[ch][v]) / sr;
              if (ph >= 1) ph -= 1;
              const double tri = 2 * std::fabs(ph - 0.5);  // 1 at phase 0: the longest delay
              hs[ch] += u.ml[ch].tap(static_cast<float>(dLo + (dHi - dLo) * tri));
            }
          l = L[i] * gD + u.hyHp.run(0, hs[0]) * gW;
          r = R[i] * gD + u.hyHp.run(1, hs[1]) * gW;
        }
        // dimension, measured on the reference (held saw, impulse response from the harmonic transfer): the mid
        // passes untouched and a side is added, 0.465 * mix * (x(t - A) - x(t - B)) on the left and its
        // negative on the right, with A = 15.0 + 100 * size and B = 20.9 + 16.9 * size ms (size 0 / 50 / 100:
        // A 15.0 / 65.0 / 115.0, B 20.9 / 29.4 / 37.8 ms). Sine at key 60, size 50: left +4.5, right -4.6 dB.
        if (law) {
          L[i] = l * out, R[i] = r * out;
          continue;
        }
        u.dl[0].push((l + r) * 0.5f);
        if (dimWet > 0) {
          const float a = u.dl[0].tap(static_cast<float>((0.015025 + 0.1 * dimSize) * sr));
          const float b = u.dl[0].tap(static_cast<float>((0.020907 + 0.01692 * dimSize) * sr));
          const float sd = 0.465f * dimWet * dimOut * (a - b);
          l += sd, r -= sd;
        }
        L[i] = l * out, R[i] = r * out;
      }
      if (law) dimensionRun(u, L, R, n, dimSize, dimWet, dimOut);
      break;
    }
    case FxBode: {
      if (N("glLaw") >= 0.5) {
        bodeImported(u, p, L, R, n, c, out);
        break;
      }
      const bool sync = N("kParamBeatSync") >= 0.5;
      double shiftHz = P("kParamShift") / 100.0 * P("kParamRange");
      if (sync) shiftHz = (P("kParamShift") / 100.0) * c.tempo / 60.0 * 4.0;
      const float fb = static_cast<float>(P("kParamFeedback") / 100.0);
      const float dt = static_cast<float>(gl::clampSafe(P("kParamDelayTime") * sr, 1.0, static_cast<double>(u.bd[0].n - 8)));
      const float bal = static_cast<float>(P("kParamDelayBalance") / 100.0);
      const bool swap = N("kParamSwapAB") >= 0.5, mono = N("kParamMonoInput") >= 0.5;
      const float mixUD = static_cast<float>(P("kParamOutputMix") / 100.0);  // -1 down .. 1 up
      const float width = static_cast<float>(P("kParamOutputWidth") / 100.0);
      const float blurAmt = static_cast<float>(P("kParamBlur") / 100.0);
      const double inc = shiftHz / sr;
      const bool clean = aux && slot >= 0 && slot < kFxSlots && aux->model.fxExtra[static_cast<size_t>(slot)].v >= 2;  // K-611
      for (int i = 0; i < n; ++i) {
        u.bodePh += inc;
        u.bodePh -= std::floor(u.bodePh);
        const float cs = static_cast<float>(std::cos(kPi2 * u.bodePh)), sn = static_cast<float>(std::sin(kPi2 * u.bodePh));
        float in[2] = {L[i], R[i]};
        if (mono) in[0] = in[1] = (L[i] + R[i]) * 0.5f;
        float y[2];
        for (int ch = 0; ch < 2; ++ch) {
          float x = in[ch] + u.bd[ch].tap(dt) * fb * (ch ? (1 + bal) : (1 - bal)) * 0.5f;
          if (blurAmt > 0) x = x * (1 - blurAmt) + u.blur[ch][1].run(u.blur[ch][0].run(x, 0.6f, 0.011f * static_cast<float>(sr)), 0.6f, 0.017f * static_cast<float>(sr)) * blurAmt;
          float I, Q;
          if (clean) u.hb[ch].runQuad(x, I, Q);
          else u.hb[ch].run(x, I, Q);
          float up = I * cs + Q * sn, down = I * cs - Q * sn;
          if (swap) std::swap(up, down);
          // J-203d, measured on the reference with a held sine: the left side carries the down shift and
          // the right the up shift; DIR m moves the left towards up (m > 0) or the right towards down
          // (m < 0), so m = 0.5 gives left = half down + half up, right = up
          const float o = ch == 0 ? (mixUD >= 0 ? down * (1 - mixUD) + up * mixUD : down) : (mixUD >= 0 ? up : up * (1 + mixUD) - down * mixUD);
          // K-694: the pair from before adds up to more than the input at some shifts, so its loop is held at a level
          u.bd[ch].push(clean ? o : static_cast<float>(gl::dsp::holdFeedback(o)));
          y[ch] = o;
        }
        // WIDTH w: mid + w side (w 0: both sides carry half of each shift; 0.5: 0.75 / 0.25)
        const float mid = (y[0] + y[1]) * 0.5f, side = (y[0] - y[1]) * 0.5f * width;
        const float yl = mid + side, yr = mid - side;
        // MIX m crossfades: dry min(1, 2 (1 - m)), wet min(1, 2 m) (source: at 25 % the dry stays at
        // unity with the shift 6 dB down; at 50 % both at unity)
        const float wG = std::min(1.f, 2.f * wet), dG = std::min(1.f, 2.f * (1.f - wet));
        L[i] = (L[i] * dG + yl * wG) * out;
        R[i] = (R[i] * dG + yr * wG) * out;
      }
      break;
    }
    case FxConvolve: {
      if (!u.convReady) break;
      const bool claw = N("glLaw") >= 0.5;
      // imported law: IR GAIN is 18 dB hotter (the source's -18 dB, its unset value, is Plasma's 0 dB)
      const float trim = static_cast<float>(dbToGainF(P("kParamIpTrim") + (claw ? 18.0 : 0.0)));
      const double attack = P("kParamAttack"), dec = P("kParamDecay");
      const bool psync = N("kParamPredelayBeatSync") >= 0.5;
      double pre = psync ? P("kParamPredelay") * 4.0 * 60.0 / std::max(20.0, c.tempo) : P("kParamPredelay");
      if (claw && u.convUnit) {
        pre = 0;
      } else if (claw) {  // the reverb's pre-delay law: free 2.5 n^5 s, synced 1/96 .. 6 beats
        const double pd = std::clamp(N("kParamPredelay"), 0.0, 1.0);
        if (psync) {
          const int i = static_cast<int>(std::lround(28.0 * pd)) + 13;
          static const double kStep[3] = {1.0, 4.0 / 3.0, 0.75};
          pre = std::exp2(std::round(i / 3.0) - 11.0) * kStep[i % 3] * 60.0 / std::max(20.0, c.tempo);
        } else {
          pre = 2.5 * std::pow(pd, 5.0);
        }
      }
      const float preD = static_cast<float>(gl::clampSafe(pre * sr, 1.0, static_cast<double>(u.cpre[0].n - 8)));
      const double damp = P("kParamDamping") / 100.0;
      u.cdamp[0].lp(sr, 20000.0 * std::pow(0.05, damp)), u.cdamp[1].lp(sr, 20000.0 * std::pow(0.05, damp));
      const double tone = P("kParamTone") / 100.0;
      u.ctone.set(tone < 0 ? 2 : 0, sr, tone < 0 ? 3000 : 300, 0.7, -std::fabs(tone) * 12.0);
      const size_t bins = FxUnit::kFftN / 2 + 1;
      // J-203d, measured with the identity impulse and a held sine: mix 25 / 50 / 75 gives +1.0 / +1.9 / +1.0 dB,
      // the chorus law: x = 3w^2 - 2w^3, (1 - x^2) * dry + x * wet
      const double cx = claw ? 0.5 - 0.5 * std::cos(3.14159265358979 * static_cast<double>(wet)) : static_cast<double>(wet) * wet * (3 - 2 * static_cast<double>(wet));
      const float cDry = static_cast<float>(1 - cx * cx), cWet = static_cast<float>(cx);
      // imported law: TONE is a band-pass (centre 40 * 450^n Hz, 13.65 octaves wide at the middle down to 1.3 at
      // the ends) faded in within 2.6 % of the middle; the impulse already carries attack, decay and damping
      const double tn = std::clamp(N("kParamTone"), 0.0, 1.0), ts = 0.95 - 1.9 * std::fabs(tn - 0.5);
      const double tf = gl::clampSafe(40.0 * std::pow(450.0, tn), 10.0, sr * 0.49), tg = std::tan(3.14159265358979 * tf / sr);
      const double tk = 2.0 * std::sinh(0.5 * std::log(2.0) * (13.0 * ts + 1.3)), th = 1.0 / (1.0 + tg * (tg + tk));
      const double tm = std::clamp(19.0 - 20.0 * ts, 0.0, 1.0);
      auto toneBp = [&](int ch, double x) {
        const double v1 = (u.dsv1[ch] + tg * (x - u.dsv2[ch])) * th, v2 = u.dsv2[ch] + tg * v1;
        u.dsv1[ch] = 2 * v1 - u.dsv1[ch], u.dsv2[ch] = 2 * v2 - u.dsv2[ch];
        return (1 - tm) * x + tm * tk * v1;
      };
      // the source's wet path has no latency (identity impulse: in phase with the input), so the first partition
      // runs directly and the FFT partitions 1.. use the blocks already complete
      const bool noPre = pre * sr < 1.0;
      const float headG = attack > 0 && !claw ? 0.f : 1.f;
      const int hn = static_cast<int>(u.irHead[0].size());
      for (int i = 0; i < n; ++i) {
        u.cpre[0].push(L[i]), u.cpre[1].push(R[i]);
        const float in0 = noPre ? L[i] : u.cpre[0].tap(preD), in1 = noPre ? R[i] : u.cpre[1].tap(preD);
        u.inBuf[0][static_cast<size_t>(u.cpos)] = in0;
        u.inBuf[1][static_cast<size_t>(u.cpos)] = in1;
        u.hpos = u.hpos + 1 >= FxUnit::kPart ? 0 : u.hpos + 1;
        u.hist[0][static_cast<size_t>(u.hpos)] = in0, u.hist[1][static_cast<size_t>(u.hpos)] = in1;
        float h0 = 0, h1 = 0;
        if (headG > 0)
          for (int k = 0, j = u.hpos; k < hn; ++k, j = j > 0 ? j - 1 : FxUnit::kPart - 1)
            h0 += u.irHead[0][static_cast<size_t>(k)] * u.hist[0][static_cast<size_t>(j)], h1 += u.irHead[1][static_cast<size_t>(k)] * u.hist[1][static_cast<size_t>(j)];
        float yl = u.outBuf[0][static_cast<size_t>(u.cpos)] + h0, yr = u.outBuf[1][static_cast<size_t>(u.cpos)] + h1;
        if (++u.cpos >= FxUnit::kPart) {
          u.cpos = 0;
          u.fdlPos = (u.fdlPos + u.parts - 1) % u.parts;
          for (int ch = 0; ch < 2; ++ch) {
            std::fill(u.work.begin(), u.work.end(), cpx(0, 0));
            for (int k = 0; k < FxUnit::kPart; ++k) u.work[static_cast<size_t>(k)] = cpx(u.inBuf[ch][static_cast<size_t>(k)], 0);
            u.cfft.forward(u.work.data());
            std::copy(u.work.begin(), u.work.begin() + static_cast<std::ptrdiff_t>(bins), u.fdl[ch].begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(u.fdlPos) * bins));
            std::fill(u.work.begin(), u.work.end(), cpx(0, 0));
            for (int p2 = 1; p2 < u.parts; ++p2) {
              const double t = static_cast<double>(p2 * FxUnit::kPart) / sr;  // partition time
              float pg = 1;
              if (claw) {
                // shaped in the impulse
              } else if (attack > 0) pg *= static_cast<float>(std::min(1.0, t / std::max(1e-3, attack * 2.0)));
              if (dec < 40) pg *= static_cast<float>(std::exp(-t * 6.9 / std::max(0.05, dec)));
              if (pg < 1e-5f) continue;
              const cpx* X = u.fdl[ch].data() + static_cast<size_t>((u.fdlPos + p2 - 1) % u.parts) * bins;
              const cpx* H = u.irSpec[ch].data() + static_cast<size_t>(p2) * bins;
              for (size_t b = 0; b < bins; ++b) u.work[b] += X[b] * H[b] * pg;
            }
            for (size_t b = 1; b + 1 < bins; ++b) u.work[FxUnit::kFftN - b] = std::conj(u.work[b]);
            u.cfft.inverse(u.work.data());
            for (int k = 0; k < FxUnit::kPart; ++k) {
              u.outBuf[ch][static_cast<size_t>(k)] = u.work[static_cast<size_t>(k)].real() + u.ovl[ch][static_cast<size_t>(k)];
              u.ovl[ch][static_cast<size_t>(k)] = u.work[static_cast<size_t>(k + FxUnit::kPart)].real();
            }
          }
        }
        if (claw && u.convUnit) {
          // passes through
        } else if (claw) {
          yl = static_cast<float>(toneBp(0, yl * trim));
          yr = static_cast<float>(toneBp(1, yr * trim));
        } else {
          yl = u.ctone.run(0, u.cdamp[0].run(yl * trim));
          yr = u.ctone.run(1, u.cdamp[1].run(yr * trim));
        }
        L[i] = (L[i] * cDry + yl * cWet) * out;
        R[i] = (R[i] * cDry + yr * cWet) * out;
      }
      break;
    }
    case FxUtility: {
      const float width = static_cast<float>(P("kParamWidth") / 100.0);
      const float bal = static_cast<float>(P("kParamBalance") / 100.0);
      const bool mono = N("kParamLFMono") >= 0.5;
      u.ulf.set(sr, P("kParamLFXover"));
      const double hpf = P("kParamHPF"), lpf = P("kParamLPF");
      // J-203f, measured with stereo saws: the low cut is two 2-pole Butterworth sections in a row
      // (-6 dB at the knob, 24 dB/oct); the high cut stays 2nd order; MIX follows the distortion's
      // law (wet sin^2(pi m / 2), dry 1 - wet^2: +0.3 dB and -4.7 dB width at 50 % with width 0).
      // K-485 round 3 (measured): on an import the knob's lowest setting (1 Hz) still cuts: a click through a default
      // Utility leaves the source's slow 1 Hz tail (-84 / -96 / -90 dB over 0.1-0.5 s). set() floors corners at 10 Hz,
      // so that cut has its own unfloored sections. Plasma's own patches keep the knob's lowest setting as no cut.
      const bool lowestCut = c.imported && hpf <= 1.5;
      if (lowestCut) {
        u.uhp.setHpLow(sr, 1.0, 0.707);
        u.uhp2.setHpLow(sr, 1.0, 0.707);
      } else {
        u.uhp.set(3, sr, std::max(1.0, hpf), 0.707, 0);
        u.uhp2.set(3, sr, std::max(1.0, hpf), 0.707, 0);
      }
      const float uWet = static_cast<float>(std::pow(std::sin(1.5707963267948966 * wet), 2.0)), uDry = 1.f - uWet * uWet;
      u.ulp.set(4, sr, lpf, 0.707, 0);
      const float pl = N("kParamPolarityL") >= 0.5 ? -1.f : 1.f, pr = N("kParamPolarityR") >= 0.5 ? -1.f : 1.f;
      const float gl = bal > 0 ? 1 - bal : 1, gr = bal < 0 ? 1 + bal : 1;
      for (int i = 0; i < n; ++i) {
        // K-398: Balance runs ahead of Width so Width = 0 % produces a true mono sum regardless of Balance.
        float l = L[i] * pl * gl, r = R[i] * pr * gr;
        const float m = (l + r) * 0.5f, s = (l - r) * 0.5f * width;
        l = m + s, r = m - s;
        if (mono) {
          if (c.driveBoost) {
            // K-398: high-pass only the Side channel so Mid keeps zero phase shift under partial wet/dry Mix.
            double loS, hiS;
            const float um = (l + r) * 0.5f, us = (l - r) * 0.5f;
            u.ulf.split(0, us, loS, hiS);
            const float hs = static_cast<float>(hiS);
            l = um + hs, r = um - hs;
          } else {
            double lo0, hi0, lo1, hi1;
            u.ulf.split(0, l, lo0, hi0);
            u.ulf.split(1, r, lo1, hi1);
            const float lm = static_cast<float>((lo0 + lo1) * 0.5);
            l = lm + static_cast<float>(hi0), r = lm + static_cast<float>(hi1);
          }
        }
        if (hpf > 1.5 || lowestCut) l = u.uhp2.run(0, u.uhp.run(0, l)), r = u.uhp2.run(1, u.uhp.run(1, r));
        if (lpf < 19900) l = u.ulp.run(0, l), r = u.ulp.run(1, r);
        L[i] = (L[i] * uDry + l * uWet) * out;
        R[i] = (R[i] * uDry + r * uWet) * out;
      }
      break;
    }
    default: {  // splitters: the generator splits; here only the level
      for (int i = 0; i < n; ++i) L[i] *= out, R[i] *= out;
      break;
    }
  }
  for (int i = 0; i < n; ++i) {
    if (!std::isfinite(L[i]) || !std::isfinite(R[i])) {
      u.clear();
      std::fill(L, L + n, 0.f);
      std::fill(R, R + n, 0.f);
      peak = 0;
      break;
    }
    peak = std::max(peak, std::max(std::fabs(L[i]), std::fabs(R[i])));
  }
  u.meter = std::max(peak, u.meter * 0.9f);
}

}  // namespace gl::packs::plasma
