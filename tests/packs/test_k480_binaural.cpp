// K-480 S3: headphones 3D, the Light and the measured head (engine/Binaural.h). A source placed in a surround bed reaches
// the two ears as a spherical head hears it: the near ear louder above 2 kHz and earlier by Woodworth's
// delay, nothing between the ears for a centred source, the same loudness as the speakers, finite at every
// rate, the same output for any block size, no allocation. Silent; no audio device.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <vector>
#include "../Check.h"
#include "engine/Binaural.h"
#include "engine/Spatial.h"

namespace {
std::atomic<bool> gCount{false};
std::atomic<long> gAllocs{0};
}  // namespace
void* operator new(std::size_t n) {
  if (gCount.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (gCount.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"  // the replaced operator new is malloc
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace gl;
using namespace gl::spatial;

namespace {

constexpr double kPi = 3.141592653589793;

// The head the checks below run with: none (Light), or the measured one.
HrirSet gSet;
std::vector<std::shared_ptr<const MeasuredHead>> gHeads;  // (kept: a renderer may still hold one)
bool gMeasured = false;
const MeasuredHead* head(double rate) {
  if (!gMeasured) return nullptr;
  for (const auto& h : gHeads)
    if (h->rate == rate) return h.get();
  gHeads.push_back(prepareMeasuredHead(gSet, rate));
  return gHeads.back().get();
}
void check(bool ok, const std::string& what) { expect(ok, ((gMeasured ? "measured: " : "Light: ") + what).c_str()); }

// White noise (fixed seed) and pink noise (Paul Kellet's economy filter on it).
std::vector<float> noise(size_t n, bool pink, uint32_t seed = 12345) {
  std::vector<float> x(n);
  double b0 = 0, b1 = 0, b2 = 0;
  for (size_t i = 0; i < n; ++i) {
    seed = seed * 1664525u + 1013904223u;
    const double w = (static_cast<double>(seed >> 8) / 16777216.0) * 2.0 - 1.0;
    if (!pink) {
      x[i] = static_cast<float>(0.3 * w);
      continue;
    }
    b0 = 0.99765 * b0 + w * 0.0990460;
    b1 = 0.96300 * b1 + w * 0.2965164;
    b2 = 0.57000 * b2 + w * 1.0526913;
    x[i] = static_cast<float>(0.1 * (b0 + b1 + b2 + w * 0.1848));
  }
  return x;
}
std::vector<float> sine(size_t n, double hz, double rate) {
  std::vector<float> x(n);
  for (size_t i = 0; i < n; ++i) x[i] = static_cast<float>(0.3 * std::sin(2 * kPi * hz * static_cast<double>(i) / rate));
  return x;
}

struct Ears {
  std::vector<float> L, R;
  std::vector<std::vector<float>> bed;
};
// `x` placed at `az` in `layout`'s bed (constant-power speaker gains), then rendered to the ears.
Ears render(const std::vector<float>& x, double az, Layout layout = Layout::S71, double rate = 48000, int block = 256) {
  float g[kMaxBed];
  pointGains(layout, az, Centre::All, g);
  const int nc = channels(layout);
  Ears e;
  e.bed.assign(static_cast<size_t>(nc), std::vector<float>(x.size()));
  for (int c = 0; c < nc; ++c)
    for (size_t i = 0; i < x.size(); ++i) e.bed[static_cast<size_t>(c)][i] = g[c] * x[i];
  BinauralRenderer r;
  r.configure(layout, rate, Listener{}, 120.0, head(rate));
  e.L.assign(x.size(), 0.0f), e.R.assign(x.size(), 0.0f);
  const float* planes[kMaxBed] = {};
  for (size_t at = 0; at < x.size(); at += static_cast<size_t>(block)) {
    const int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(block), x.size() - at));
    for (int c = 0; c < nc; ++c) planes[c] = e.bed[static_cast<size_t>(c)].data() + at;
    r.process(planes, e.L.data() + at, e.R.data() + at, n);
  }
  return e;
}

double power(const std::vector<float>& x, size_t from = 4800) {
  double s = 0;
  size_t n = 0;
  for (size_t i = from; i < x.size(); ++i) s += static_cast<double>(x[i]) * x[i], ++n;
  return n ? s / static_cast<double>(n) : 0.0;
}
double db(double p) { return 10 * std::log10(std::max(p, 1e-30)); }

void testRing() {
  float g[kRing];
  ringGains(22.5 * 3, g);
  bool one = std::fabs(g[3] - 1.0f) < 1e-6f;
  for (int i = 0; i < kRing; ++i) one = one && (i == 3 || std::fabs(g[i]) < 1e-6f);
  expect(one, "ring: a direction on the ring feeds it alone");
  ringGains(-11.25, g);  // between 0 and -22.5 (direction 15)
  expect(std::fabs(g[0] - g[15]) < 1e-5f && std::fabs(g[0] + g[15] - 1.0f) < 1e-5f, "ring: between two, unit amplitude (they reach an ear in phase)");
  expect(std::fabs(earAngle(90, true)) < 1e-9 && std::fabs(earAngle(90, false) - 180) < 1e-9 && std::fabs(earAngle(0, true) - 90) < 1e-9,
         "ear angle: 0 facing the ear, 180 opposite");
  expect(std::fabs(shadowAlpha(0) - 2.0) < 1e-9 && std::fabs(shadowAlpha(150) - 0.1) < 1e-9, "head shadow: +6 dB facing the ear, -20 dB at 150");
}

void testRight() {
  const double rate = 48000;
  for (double hz : {4000.0, 8000.0}) {
    const Ears e = render(sine(48000, hz, rate), 90);
    const double ild = db(power(e.R)) - db(power(e.L));
    check(ild > 6.0, ("90 right: the right ear louder at " + std::to_string(static_cast<int>(hz)) + " Hz (ILD " +
                       std::to_string(ild) + " dB > 6)"));
  }
  const Ears e = render(noise(48000, false), 90);
  int best = 0;
  double bestC = -1e30;
  for (int lag = -80; lag <= 80; ++lag) {  // L lags R by `lag` samples
    double c = 0;
    for (size_t i = 200; i + 200 < e.L.size(); ++i) c += static_cast<double>(e.R[i]) * e.L[static_cast<size_t>(static_cast<long>(i) + lag)];
    if (c > bestC) bestC = c, best = lag;
  }
  const double itdMs = best / rate * 1000.0;
  check(itdMs >= 0.70 && itdMs <= 0.85, ("90 right: the left ear later by 0.70-0.85 ms, as at the measured head (" + std::to_string(itdMs) + " ms)"));
}

void testCentre() {
  const Ears e = render(noise(24000, false), 0);
  check(e.L == e.R && power(e.L) > 1e-4, "front centre: both ears the same");
  const Ears b = render(noise(24000, false), 180);
  check(b.L == b.R && power(b.L) > 1e-4, "behind: both ears the same");
}

// How loud a source is from every angle. Two speakers playing the same signal reach an ear partly in phase,
// so a real listener hears a phantom source between their power sum and their amplitude sum; the headphone
// image must land in that band, within 1 dB. A source on one speaker has the two equal: within 1 dB of it.
void testLevel() {
  const std::vector<float> x = noise(96000, true);
  bool ok = true, speakersOk = true;
  double worst = 0;
  for (Layout lay : {Layout::S51, Layout::S71})
    for (int k = 0; k < 24; ++k) {
      const double az = -180.0 + 15.0 * k;
      const Ears e = render(x, az, lay);
      double powerSum = 0;
      std::vector<float> mono(e.L.size(), 0.0f);
      int lit = 0;
      for (int c = 0; c < channels(lay); ++c) {
        if (c == kLfe) continue;
        const std::vector<float>& ch = e.bed[static_cast<size_t>(c)];
        powerSum += power(ch);
        lit += power(ch) > 1e-9;
        for (size_t i = 0; i < mono.size(); ++i) mono[i] += ch[i];
      }
      const double ears = db(power(e.L) + power(e.R)), lo = db(powerSum) - 1.0, hi = db(power(mono)) + 1.0;
      const double miss = std::max(0.0, std::max(lo - ears, ears - hi));
      worst = std::max(worst, miss);
      ok = ok && miss == 0.0;
      if (lit == 1) speakersOk = speakersOk && std::fabs(ears - db(powerSum)) <= 1.0;
    }
  check(speakersOk, "pink noise on each speaker: as loud on headphones within 1 dB");
  check(ok, ("pink noise from every angle: between the speakers' power and amplitude sums, within 1 dB (worst miss " +
              std::to_string(worst) + " dB)"));
}

void testRatesAndBlocks() {
  bool finite = true;
  for (double rate : {44100.0, 48000.0, 96000.0, 384000.0})
    for (int k = 0; k < 16; ++k) {
      const Ears e = render(noise(8192, false), -180.0 + 22.5 * k + 7, Layout::S71, rate);
      for (size_t i = 0; i < e.L.size(); ++i) finite = finite && std::isfinite(e.L[i]) && std::isfinite(e.R[i]);
      finite = finite && power(e.L, 0) + power(e.R, 0) > 1e-5;
    }
  check(finite, "finite and sounding at every angle, 44.1 / 48 / 96 / 384 kHz");
  const std::vector<float> x = noise(20000, false);
  const Ears a = render(x, 50, Layout::S71, 48000, 32), b = render(x, 50, Layout::S71, 48000, 2048);
  check(a.L == b.L && a.R == b.R, "blocks of 32 and 2048: the same output");
  BinauralRenderer r;
  r.configure(Layout::S51, 48000, Listener{}, 120, head(48000));
  check(r.latency() == 0, "no latency");
}

void testLfe() {
  const double rate = 48000;
  const std::vector<float> x = sine(48000, 50, rate);
  std::vector<std::vector<float>> bed(6, std::vector<float>(x.size(), 0.0f));
  bed[kLfe] = x;
  BinauralRenderer r;
  r.configure(Layout::S51, rate, Listener{}, 120, head(rate));
  std::vector<float> L(x.size()), R(x.size());
  const float* planes[kMaxBed] = {};
  for (int c = 0; c < 6; ++c) planes[c] = bed[static_cast<size_t>(c)].data();
  r.process(planes, L.data(), R.data(), static_cast<int>(x.size()));
  const double d = db(power(L)) - db(power(x));
  check(L == R && d > -11 && d < -9, ("LFE: both ears at -10 dB (" + std::to_string(d) + " dB)"));
}

void testNoAlloc() {
  BinauralRenderer r;
  std::vector<float> x = noise(4096, false), L(4096), R(4096);
  const float* planes[kMaxBed] = {x.data(), x.data(), x.data(), x.data(), x.data(), x.data(), x.data(), x.data()};
  const MeasuredHead *h48 = head(48000), *h44 = head(44100);  // (made ready before: on the UI thread in the app)
  gAllocs = 0;
  gCount = true;
  r.configure(Layout::S71, 48000, Listener{}, 120, h48);
  r.process(planes, L.data(), R.data(), 4096);
  r.configure(Layout::S51, 44100, Listener{}, 80, h44);
  r.process(planes, L.data(), R.data(), 4096);
  gCount = false;
  check(gAllocs.load() == 0, "configure and process: no allocation");
}

// What only the measured head has: front and behind sound different, and both heads place a sound alike in time.
void testMeasured() {
  const MeasuredHead* h = head(48000);
  if (!h) return;
  auto band = [&](int d, double lo, double hi) {
    double p = 0;
    for (int k = 0; k < 64; ++k) {
      const double w = 2 * kPi * (lo + (hi - lo) * (k + 0.5) / 64) / h->rate;
      double re = 0, im = 0;
      for (int i = 0; i < h->taps; ++i) re += static_cast<double>(h->ear(d, true)[i]) * std::cos(w * i), im += static_cast<double>(h->ear(d, true)[i]) * std::sin(w * i);
      p += re * re + im * im;
    }
    return db(p);
  };
  double most = 0;
  for (double lo = 4000; lo < 10000; lo += 1500) most = std::max(most, std::fabs(band(0, lo, lo + 1500) - band(36, lo, lo + 1500)));
  expect(most > 3, ("front and behind differ between 4 and 10 kHz (" + std::to_string(most) + " dB > 3)").c_str());
  // In time, from every speaker of 5.1 and 7.1: how much later the far ear hears noise, against the Light head's delay.
  double worst = 0;
  for (const double az : {30.0, 90.0, 110.0, 150.0}) {
    const Layout lay = az == 110.0 ? Layout::S51 : Layout::S71;
    double ms[2];
    for (int k = 0; k < 2; ++k) {
      gMeasured = k == 1;
      const Ears e = render(noise(48000, false), az, lay);
      int best = 0;
      double most2 = -1e30;
      for (int lag = 0; lag <= 80; ++lag) {
        double c = 0;
        for (size_t i = 200; i + 200 < e.L.size(); ++i) c += static_cast<double>(e.R[i]) * static_cast<double>(e.L[i + static_cast<size_t>(lag)]);
        if (c > most2) most2 = c, best = lag;
      }
      ms[k] = best / 48.0;
    }
    std::printf("# %.0f degrees: Light %.3f ms, measured %.3f ms\n", az, ms[0], ms[1]);
    worst = std::max(worst, std::fabs(ms[0] - ms[1]));
  }
  expect(worst <= 0.1, ("both heads place every speaker alike in time, within 0.1 ms (worst " + std::to_string(worst) + " ms)").c_str());
  BinauralRenderer r;
  r.configure(Layout::S71, 44100, Listener{}, 120, h);
  expect(!r.head(), "a head made for another rate is not used");
  expect(!prepareMeasuredHead(HrirSet{}, 48000) && !prepareMeasuredHead(gSet, 1000), "no head from an empty set or an impossible rate");
}

}  // namespace

int main() {
  testRing();
  std::string err;
  expect(loadHrirSet("assets/hrir/sadie2_ku100_h0_48k.bin", gSet, &err), ("the measured set loads (" + err + ")").c_str());
  for (const bool measured : {false, true}) {
    gMeasured = measured;
    if (measured && !head(48000)) {
      expect(false, "the measured head is made ready");
      break;
    }
    testRight();
    testCentre();
    testLevel();
    testRatesAndBlocks();
    testLfe();
    testNoAlloc();
  }
  testMeasured();
  return finish();
}
