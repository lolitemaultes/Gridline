// Gridline - the shared pitch core (src/engine/pitch/Yin.h, Psola.h; K-84 phase 0).
//
// Autox's YIN detector and streaming PSOLA moved into shared engine headers so Scribe can use them.
// This test pins Autox's output: it runs the Autox processor (both engines, several voices and
// settings) and the bare detector over a synthetic voice and prints a 64-bit hash of every output
// sample. The hash was taken on the code before the move and after it; the two must match bit for
// bit on the same build (the printed values are compared by hand or by the bench, not asserted
// here, because float results differ across compilers and CPUs). The asserted checks are that the
// shared classes and Autox's names are the same types and that the output is finite and sounding.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <type_traits>
#include <vector>
#include "../../src/engine/pitch/Psola.h"
#include "../../src/engine/pitch/Yin.h"
#include "../../src/packs/autox/autox_core.h"
#include "../Check.h"

namespace core = gl::packs::autox::core;

namespace {

constexpr double kSr = 48000;
constexpr double kPi = 3.14159265358979323846;

struct Fnv {
  uint64_t h = 1469598103934665603ull;
  void add(const void* p, size_t n) {
    const auto* b = static_cast<const unsigned char*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  }
  void f(float v) { add(&v, sizeof v); }
  void d(double v) { add(&v, sizeof v); }
};

// A harmonic voice: a gliding, vibrating pitch line through a few notes, an open-vowel envelope,
// some breath noise and a short unvoiced gap.
std::vector<float> voice(double seconds, double baseMidi) {
  const int n = static_cast<int>(seconds * kSr);
  std::vector<float> y(static_cast<size_t>(n));
  double ph = 0;
  uint32_t rng = 12345;
  const double notes[5] = {0, 2, 4, 7, 5};
  for (int i = 0; i < n; ++i) {
    const double t = i / kSr;
    const int k = std::min(4, static_cast<int>(t / (seconds / 5)));
    const double m = baseMidi + notes[k] + 0.3 * std::sin(2 * kPi * 5.5 * t);
    const double f0 = 440.0 * std::exp2((m - 69.0) / 12.0);
    ph += 2 * kPi * f0 / kSr;
    double s = 0;
    for (int h = 1; h <= 24; ++h) {
      const double fh = f0 * h;
      if (fh > 0.45 * kSr) break;
      const double e = 0.05 + std::exp(-std::pow((fh - 700) / 250, 2)) + 0.5 * std::exp(-std::pow((fh - 1100) / 300, 2)) +
                       0.3 * std::exp(-std::pow((fh - 2500) / 400, 2));
      s += e * std::sin(h * ph) / h;
    }
    rng = rng * 1664525u + 1013904223u;
    const double noise = (static_cast<double>(rng >> 8) / 16777216.0 - 0.5) * 0.02;
    const bool gap = std::fmod(t, seconds / 5) < 0.04;
    y[static_cast<size_t>(i)] = static_cast<float>((gap ? 0.0 : 0.3 * s) + noise);
  }
  return y;
}

uint64_t processorHash(int engine, double fmin, double fmax, double speed, double throat, bool keep, double shift, double& rms) {
  core::Processor p;
  p.configure(kSr, fmin, fmax, engine);
  core::Settings s;
  s.speedMs = speed;
  s.shiftSemis = shift;
  s.tunePcs = 0xAB5;  // C major
  s.natVib = -0.5;
  s.vibDepthSemis = 0.2;
  core::Frame f;
  f.throatSemis = throat;
  f.keepFormants = keep;
  std::vector<float> x = voice(2.0, fmin > 150 ? 64 : 50);
  std::vector<float> L = x, R = x;
  for (size_t i = 0; i < R.size(); ++i) R[i] *= 0.7f;
  Fnv h;
  double e = 0;
  const int B = 256;
  for (size_t at = 0; at < L.size(); at += B) {
    const int n = static_cast<int>(std::min<size_t>(B, L.size() - at));
    p.process(s, f, L.data() + at, R.data() + at, n);
    for (int i = 0; i < n; ++i) {
      h.f(L[at + static_cast<size_t>(i)]), h.f(R[at + static_cast<size_t>(i)]);
      e += static_cast<double>(L[at + static_cast<size_t>(i)]) * L[at + static_cast<size_t>(i)];
    }
  }
  rms = std::sqrt(e / static_cast<double>(L.size()));
  return h.h;
}

uint64_t detectorHash(double fmin, double fmax, double tracking, int& estimates) {
  gl::pitch::YinDetector d;
  d.configure(kSr, fmin, fmax);
  d.setTracking(tracking);
  std::vector<float> x = voice(2.0, fmin > 150 ? 64 : 50);
  Fnv h;
  estimates = 0;
  for (float v : x)
    if (d.push(v)) {
      ++estimates;
      h.d(d.hz()), h.d(d.confidence()), h.d(d.period());
    }
  return h.h;
}

}  // namespace

int main() {
  expect((std::is_same_v<core::Detector, gl::pitch::YinDetector>), "Autox's detector is the shared YinDetector");
  expect((std::is_same_v<core::Studio, gl::pitch::PsolaShifter>), "Autox's Studio engine is the shared PsolaShifter");
  expect((std::is_same_v<core::Fft, gl::pitch::Fft>), "Autox's FFT is the shared Fft");
  expect((std::is_same_v<core::Ring, gl::pitch::Ring>), "Autox's ring is the shared Ring");

  struct Case {
    const char* name;
    int engine;
    double fmin, fmax, speed, throat;
    bool keep;
    double shift;
  };
  const Case cases[] = {
      {"live_alto_hard", 0, 130, 700, 1, 0, true, 0},       {"live_bass_soft", 0, 60, 330, 40, 0, true, 3},
      {"studio_alto_hard", 1, 130, 700, 1, 0, true, 0},     {"studio_bass_throat", 1, 60, 330, 10, 3, true, -5},
      {"studio_alto_noformant", 1, 130, 700, 5, 0, false, 7}, {"studio_sop_up", 1, 200, 1100, 1, -2, true, 12},
  };
  Fnv all;
  for (const Case& c : cases) {
    double rms = 0;
    const uint64_t h = processorHash(c.engine, c.fmin, c.fmax, c.speed, c.throat, c.keep, c.shift, rms);
    std::printf("hash %-24s %016llx rms=%.6f\n", c.name, static_cast<unsigned long long>(h), rms);
    all.add(&h, sizeof h);
    expect(std::isfinite(rms) && rms > 0.01, "sounding finite output");
  }
  for (double tr : {0.0, 0.5, 1.0}) {
    int est = 0;
    const uint64_t h = detectorHash(80, 900, tr, est);
    std::printf("hash detector_tracking_%.1f    %016llx estimates=%d\n", tr, static_cast<unsigned long long>(h), est);
    all.add(&h, sizeof h);
    expect(est > 500, "the detector makes estimates");
  }
  std::printf("hash ALL %016llx\n", static_cast<unsigned long long>(all.h));
  return finish();
}
