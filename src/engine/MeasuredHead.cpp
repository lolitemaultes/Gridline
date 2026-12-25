#include "MeasuredHead.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <filesystem>
#include <mutex>
#include "../core/ClampSafe.h"
#include "../core/Sha256.h"
#include "Fft.h"

namespace gl::spatial {

namespace {
constexpr double kPi = 3.141592653589793;
constexpr int kN = 4096;        // the transform the responses are shaped in
constexpr int kOctave = 24;     // points per octave of the magnitude curves
constexpr double kLow = 20;     // Hz, their first point
constexpr double kFlatTo = 150, kFullFrom = 300;
using Curve = std::vector<double>;  // dB at kLow * 2^(i / kOctave)

double at(const Curve& c, double hz) {
  const double p = gl::clampSafe(std::log2(std::max(hz, kLow) / kLow) * kOctave, 0.0, static_cast<double>(c.size() - 1));
  const auto i = std::min(static_cast<size_t>(p), c.size() - 2);
  return c[i] + (c[i + 1] - c[i]) * (p - static_cast<double>(i));
}

// The power of one response at `hz`.
double powerAt(const float* x, int n, double hz, double rate) {
  const double w = 2 * kPi * hz / rate;
  const std::complex<double> step = std::polar(1.0, -w);
  std::complex<double> s = 0, z = 1;
  for (int i = 0; i < n; ++i) s += z * static_cast<double>(x[i]), z *= step;
  return std::norm(s);
}

// How much later `a` arrives than `b`, in samples: the peak of their correlation below about 6 kHz (above it a peak can sit a
// period off), read between the samples.
double lagOf(const float* a, const float* b, int n, int most, double rate) {
  auto smooth = [&](const float* x) {
    std::vector<double> y(static_cast<size_t>(n));
    const double k = 1 - std::exp(-2 * kPi * 6000 / rate);
    double u = 0, v = 0;
    for (int i = 0; i < n; ++i) u += k * (static_cast<double>(x[i]) - u), v += k * (u - v), y[static_cast<size_t>(i)] = v;
    return y;
  };
  const std::vector<double> far = smooth(a), near = smooth(b);
  std::vector<double> c(static_cast<size_t>(2 * most + 1));
  for (int k = -most; k <= most; ++k)
    for (int i = std::max(0, -k); i < std::min(n, n - k); ++i) c[static_cast<size_t>(k + most)] += far[static_cast<size_t>(i + k)] * near[static_cast<size_t>(i)];
  auto best = std::distance(c.begin(), std::max_element(c.begin(), c.end()));
  best = gl::clampSafe<std::ptrdiff_t>(best, 1, static_cast<std::ptrdiff_t>(c.size()) - 2);
  const double l = c[static_cast<size_t>(best - 1)], m = c[static_cast<size_t>(best)], r = c[static_cast<size_t>(best + 1)], bend = l - 2 * m + r;
  return static_cast<double>(best) - most + (bend < 0 ? std::clamp(0.5 * (l - r) / bend, -0.5, 0.5) : 0.0);
}

// The minimum-phase response with this magnitude, `late` samples later: its first `n` samples (n < kN).
void shape(const Curve& c, double rate, double late, float* out, int n) {
  std::vector<std::complex<float>> x(kN);
  // Real cepstrum of the log magnitude, folded onto the past.
  for (int k = 0; k < kN; ++k) x[static_cast<size_t>(k)] = static_cast<float>(at(c, std::min(k, kN - k) * rate / kN) * std::log(10.0) / 20);
  fft::transform(x);
  for (int k = 0; k < kN; ++k) {
    const float fold = k == 0 || k == kN / 2 ? 1.0f : k < kN / 2 ? 2.0f : 0.0f;
    x[static_cast<size_t>(k)] = x[static_cast<size_t>(k)].real() * fold / static_cast<float>(kN);
  }
  fft::transform(x);
  for (int k = 0; k < kN; ++k) {
    const double w = -2 * kPi * (k <= kN / 2 ? k : k - kN) * late / kN;
    const std::complex<float> v = std::exp(x[static_cast<size_t>(k)]) * std::complex<float>(static_cast<float>(std::cos(w)), static_cast<float>(std::sin(w)));
    x[static_cast<size_t>(k)] = std::conj(k == kN / 2 ? std::complex<float>(v.real(), 0) : v);  // (conjugated: the forward transform goes back)
  }
  fft::transform(x);
  for (int i = 0; i < n; ++i) out[i] = x[static_cast<size_t>(i)].real() / static_cast<float>(kN);
}
}  // namespace

int MeasuredHead::nearest(double azDeg) {
  const auto d = static_cast<int>(std::lround(azDeg / kStepDeg)) % kDirections;
  return d < 0 ? d + kDirections : d;
}

std::shared_ptr<const MeasuredHead> prepareMeasuredHead(const HrirSet& set, double sampleRate) {
  constexpr int kDirs = MeasuredHead::kDirections;
  if (set.empty() || !(sampleRate >= 8000 && sampleRate <= MeasuredHead::kMaxRate) || set.count % kDirs != 0) return nullptr;
  const int every = set.count / kDirs;
  auto head = std::make_shared<MeasuredHead>();
  head->rate = sampleRate;
  const double top = std::min(20000.0, 0.45 * set.rate);

  // The right ear's magnitude from every direction, averaged with the left ear's from the mirrored one.
  const auto points = static_cast<size_t>(std::floor(std::log2(top / kLow) * kOctave)) + 1;
  std::vector<Curve> mag(static_cast<size_t>(kDirs), Curve(points));
  Curve mean(points);
  for (int d = 0; d < kDirs; ++d) {
    const float* a = set.ear(d * every, 1);
    const float* b = set.ear((kDirs - d) % kDirs * every, 0);
    for (size_t i = 0; i < points; ++i) {
      const double hz = kLow * std::exp2(static_cast<double>(i) / kOctave);
      const double p = 0.5 * (powerAt(a, set.taps, hz, set.rate) + powerAt(b, set.taps, hz, set.rate));
      mag[static_cast<size_t>(d)][i] = 10 * std::log10(p + 1e-9);
      mean[i] += p / kDirs;
    }
  }
  // How late each ear hears a direction beyond what its own colour delays it (the head's shadow is itself a small delay): the
  // measured response against its minimum-phase one. Both ears' difference, averaged with the mirrored direction's.
  std::vector<double> late(static_cast<size_t>(kDirs));  // the right ear
  {
    const int most = std::min(set.taps - 2, static_cast<int>(0.004 * set.rate));
    std::vector<float> quick(static_cast<size_t>(set.taps));
    for (int d = 0; d < kDirs; ++d) {
      shape(mag[static_cast<size_t>(d)], set.rate, 0, quick.data(), std::min(set.taps, kN / 2));
      late[static_cast<size_t>(d)] = 0.5 * (lagOf(set.ear(d * every, 1), quick.data(), set.taps, most, set.rate) + lagOf(set.ear((kDirs - d) % kDirs * every, 0), quick.data(), set.taps, most, set.rate));
    }
  }
  for (int d = 0; d < kDirs; ++d) head->delay[d] = (late[static_cast<size_t>(d)] - late[static_cast<size_t>((kDirs - d) % kDirs)]) / set.rate;
  // The colour all directions share, a third of an octave wide, and what is left of each.
  Curve shared(points);
  constexpr int kHalf = kOctave / 6;
  for (size_t i = 0; i < points; ++i) {
    double s = 0;
    int n = 0;
    for (int k = -kHalf; k <= kHalf; ++k)
      if (const long j = static_cast<long>(i) + k; j >= 0 && j < static_cast<long>(points)) s += mean[static_cast<size_t>(j)], ++n;
    shared[i] = 10 * std::log10(s / n + 1e-9);
  }
  for (Curve& c : mag)
    for (size_t i = 0; i < points; ++i) {
      const double hz = kLow * std::exp2(static_cast<double>(i) / kOctave), in = std::clamp(std::log(hz / kFlatTo) / std::log(kFullFrom / kFlatTo), 0.0, 1.0);
      c[i] = std::clamp((c[i] - shared[i]) * in, -40.0, 20.0);
    }

  // Each as a filter: minimum phase, its delay, `taps` long.
  double latest = 0;
  for (const double t : head->delay) latest = std::max(latest, t);
  const int body = static_cast<int>(std::lround(sampleRate * 128 / 48000)), room = static_cast<int>(std::ceil(latest * sampleRate)) + 8;
  head->taps = std::min((body + room + 7) / 8 * 8, MeasuredHead::kMaxTaps);
  const auto taps = static_cast<size_t>(head->taps);
  head->data.assign(static_cast<size_t>(kDirs) * taps, 0.0f);
  std::vector<float> x(taps);
  for (int d = 0; d < kDirs; ++d) {
    const int m = (kDirs - d) % kDirs;
    const Curve &mine = mag[static_cast<size_t>(d)], &other = mag[static_cast<size_t>(m)];
    // Pink noise from here, both ears: equal weight per octave.
    double p = 0;
    for (size_t i = 0; i < points; ++i) p += std::pow(10, mine[i] / 10) + std::pow(10, other[i] / 10);
    const double trim = 1 / std::sqrt(p / static_cast<double>(points));
    // Later by this ear's share of the difference: the nearer ear at once.
    shape(mine, sampleRate, std::max(0.0, head->delay[d]) * sampleRate, x.data(), head->taps);
    float* out = head->data.data() + static_cast<size_t>(d) * taps;
    for (size_t i = 0; i < taps; ++i) {
      const double left = static_cast<double>(taps - i) / 16, fade = left < 1 ? 0.5 - 0.5 * std::cos(kPi * left) : 1.0;  // (the last 16 taps run out)
      out[taps - 1 - i] = static_cast<float>(trim * fade * static_cast<double>(x[i]));
    }
  }
  return head;
}

namespace {
// The file that ships, to the bit (as pinned in test_k480_hrir_data): a damaged or another one is as good as none, never a wrong sound.
constexpr std::uintmax_t kShippedBytes = 147488;
constexpr const char* kShippedSha = "1ce07af8cc7c5fb4e12b9c7b11d748a1cd504b84c6ea412b3f828bf35a34de8b";
bool shippedFile(const std::string& path) {
  std::error_code ec;
  return std::filesystem::file_size(std::filesystem::u8path(path), ec) == kShippedBytes && !ec && sha256File(path) == kShippedSha;
}
struct Shipped {
  std::mutex m;
  std::string path;
  bool read = false;
  HrirSet set;
  std::vector<std::shared_ptr<const MeasuredHead>> made;
  bool there() {  // (m held)
    if (!read) {
      read = true;
      if (path.empty() || !shippedFile(path) || !loadHrirSet(path, set)) set = HrirSet{};
    }
    return !set.empty();
  }
};
Shipped& shipped() {
  static Shipped* s = new Shipped;  // (never freed: an audio thread may outlive static storage)
  return *s;
}
}  // namespace

void setMeasuredHeadFile(const std::string& path) {
  Shipped& s = shipped();
  const std::lock_guard<std::mutex> lock(s.m);
  if (path != s.path) s.path = path, s.read = false;
}

bool measuredHeadThere() {
  Shipped& s = shipped();
  const std::lock_guard<std::mutex> lock(s.m);
  return s.there();
}

const MeasuredHead* measuredHeadFor(double sampleRate) {
  Shipped& s = shipped();
  const std::lock_guard<std::mutex> lock(s.m);
  if (!s.there()) return nullptr;
  for (const auto& h : s.made)
    if (h->rate == sampleRate) return h.get();
  auto h = prepareMeasuredHead(s.set, sampleRate);
  if (!h) return nullptr;
  s.made.push_back(std::move(h));
  return s.made.back().get();
}

int measuredHeadsMade() {
  Shipped& s = shipped();
  const std::lock_guard<std::mutex> lock(s.m);
  return static_cast<int>(s.made.size());
}

}  // namespace gl::spatial
