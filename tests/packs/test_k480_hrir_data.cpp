// K-480 S3: the bundled HRIR set (assets/hrir/sadie2_ku100_h0_48k.bin: SADIE II, AudioLab,
// University of York, Apache-2.0; packed by tools/hrir_pack.py). A missing file
// fails. Checks: the exact file (sha256), its shape, and that it behaves like a head:
//  - every direction carries sound; left and right mirror each other (within 3 dB per direction);
//  - 90 degrees right: the right ear louder (> 6 dB) and earlier, the left ear late by 0.55-0.8 ms,
//    within 0.1 ms of the Light mode's (Woodworth) delay;
//  - front and behind differ in the 4-10 kHz band (> 3 dB in at least one ear).
// And a damaged copy is as good as none: cut short, of another size, another set, a single wrong bit.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include "../Check.h"
#include "core/Sha256.h"
#include "engine/HrirSet.h"
#include "engine/MeasuredHead.h"
#include "engine/Spatial.h"

using namespace gl;
using namespace gl::spatial;

namespace {

const char* const kPath = "assets/hrir/sadie2_ku100_h0_48k.bin";
// tools/hrir_pack.py on the verified SADIE II D1.zip (version 2-2), run by the coordinator 12-18.
const char* const kSha = "1ce07af8cc7c5fb4e12b9c7b11d748a1cd504b84c6ea412b3f828bf35a34de8b";
constexpr double kPi = 3.14159265358979323846;

double energy(const float* x, int n) {
  double e = 0;
  for (int i = 0; i < n; ++i) e += static_cast<double>(x[i]) * x[i];
  return e;
}
double db(double p) { return 10.0 * std::log10(std::max(p, 1e-30)); }

// The energy of x in [f0, f1] Hz (a direct DFT on 64 bins).
double band(const float* x, int n, double rate, double f0, double f1) {
  double e = 0;
  for (int k = 0; k < 64; ++k) {
    const double f = f0 + (f1 - f0) * (k + 0.5) / 64.0, w = 2.0 * kPi * f / rate;
    double re = 0, im = 0;
    for (int i = 0; i < n; ++i) re += x[i] * std::cos(w * i), im -= x[i] * std::sin(w * i);
    e += re * re + im * im;
  }
  return e;
}

// How many samples the left ear lags the right (cross-correlation peak, +-60 samples).
int lag(const float* l, const float* r, int n) {
  int best = 0;
  double bestC = -1e30;
  for (int k = -60; k <= 60; ++k) {
    double c = 0;
    for (int i = 0; i < n; ++i)
      if (i + k >= 0 && i + k < n) c += static_cast<double>(r[i]) * l[i + k];
    if (c > bestC) bestC = c, best = k;
  }
  return best;
}

// The app's view of a file with these bytes: true when the measured head is offered or made from it.
bool offered(const std::string& bytes, const char* name) {
  const std::string at = (std::filesystem::temp_directory_path() / ("gridline-k480-" + std::string(name) + ".bin")).string();
  std::ofstream(at, std::ios::binary) << bytes;
  setMeasuredHeadFile(at);
  const bool there = measuredHeadThere(), made = measuredHeadFor(44100) != nullptr || measuredHeadFor(48000) != nullptr;
  std::filesystem::remove(at);
  return there || made;
}

void testDamaged() {
  std::ifstream f(kPath, std::ios::binary);
  const std::string good((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  std::string b = good;
  b.resize(b.size() / 2);
  expect(!offered(b, "short"), "cut short: not offered");
  expect(!offered(good.substr(0, 20), "head"), "cut inside its header: not offered");
  expect(!offered("", "empty"), "empty: not offered");
  expect(!offered(good + std::string(4, '\0'), "long"), "four bytes too long: not offered");
  // Well formed, but 8 directions of 45 degrees: the head needs 72.
  b = good.substr(0, 32 + 8 * 2 * 256 * 4);
  const float step = 45;
  b[20] = 8, std::memcpy(&b[24], &step, sizeof step);
  HrirSet s;
  expect(parseHrirSet(reinterpret_cast<const uint8_t*>(b.data()), b.size(), s), "(a set of 8 directions is well formed)");
  expect(!offered(b, "eight"), "another set, well formed: not offered");
  b = good;
  b[90000] = static_cast<char>(b[90000] ^ 0x40);
  expect(!offered(b, "bit"), "one wrong bit in the measurements: not offered");
  expect(offered(good, "good"), "an undamaged copy: offered");
}

}  // namespace

int main() {
  // The file, and its licence and notice beside it: every package takes assets/ as a whole.
  for (const char* f : {"assets/hrir/sadie2_ku100_h0_48k.bin", "assets/hrir/LICENSE", "assets/hrir/NOTICE"}) expect(std::ifstream(f).good(), (std::string(f) + " is there").c_str());
  if (!std::ifstream(kPath)) return finish();
  expect(*kSha && sha256File(kPath) == kSha, ("the bundled set is the pinned file (" + sha256File(kPath) + ")").c_str());
  HrirSet s;
  std::string err;
  const bool ok = loadHrirSet(kPath, s, &err);
  expect(ok, ("it loads (" + err + ")").c_str());
  if (!ok) return finish();
  expect(s.rate == 48000 && s.taps == 256 && s.count == 72 && s.step == 5.0f, "48 kHz, 256 taps, 72 directions 5 degrees apart");
  bool sounding = true, mirror = true;
  double worstMirror = 0;
  for (int d = 0; d < s.count; ++d) {
    const int m = (s.count - d) % s.count;
    sounding = sounding && energy(s.ear(d, 0), s.taps) > 1e-6 && energy(s.ear(d, 1), s.taps) > 1e-6;
    const double diff = std::fabs(db(energy(s.ear(d, 0), s.taps)) - db(energy(s.ear(m, 1), s.taps)));
    worstMirror = std::max(worstMirror, diff);
    mirror = mirror && diff <= 3.0;
  }
  expect(sounding, "every direction carries sound in both ears");
  expect(mirror, ("left and right mirror each other within 3 dB (worst " + std::to_string(worstMirror) + " dB)").c_str());
  const int right = static_cast<int>(std::lround(90.0 / s.step));
  const double ild = db(energy(s.ear(right, 1), s.taps)) - db(energy(s.ear(right, 0), s.taps));
  expect(ild > 6.0, ("90 right: the right ear louder by more than 6 dB (" + std::to_string(ild) + " dB)").c_str());
  const double itd = lag(s.ear(right, 0), s.ear(right, 1), s.taps) * 1000.0 / s.rate;
  const double light = woodworthDelay(Listener{}.radius(), 90.0) * 1000.0;
  expect(itd >= 0.55 && itd <= 0.8, ("90 right: the left ear late by 0.55-0.8 ms (" + std::to_string(itd) + " ms)").c_str());
  expect(std::fabs(itd - light) <= 0.1, ("within 0.1 ms of the Light mode's delay (" + std::to_string(light) + " ms)").c_str());
  const int back = static_cast<int>(std::lround(180.0 / s.step));
  double fb = 0;
  for (int e = 0; e < 2; ++e)
    fb = std::max(fb, std::fabs(db(band(s.ear(0, e), s.taps, s.rate, 4000, 10000)) - db(band(s.ear(back, e), s.taps, s.rate, 4000, 10000))));
  expect(fb > 3.0, ("front and behind differ in the 4-10 kHz band (" + std::to_string(fb) + " dB)").c_str());
  testDamaged();
  return finish();
}
