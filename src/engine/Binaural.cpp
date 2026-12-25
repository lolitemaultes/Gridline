#include "Binaural.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace gl::spatial {

namespace {
constexpr double kPi = 3.141592653589793;
constexpr double kStep = 360.0 / kRing;
constexpr double kSound = 343.0;           // m/s
constexpr float kLfeGain = 0.31622777f;    // -10 dB
double wrap360(double a) {
  a = std::fmod(a, 360.0);
  return a < 0 ? a + 360.0 : a;
}
double wrap180(double a) {
  a = wrap360(a + 180.0) - 180.0;
  return a;
}
double dirAz(int d) { return wrap180(kStep * d); }
}  // namespace

void ringGains(double az, float out[kRing]) {
  for (int i = 0; i < kRing; ++i) out[i] = 0;
  const double a = wrap360(az);
  int i = static_cast<int>(std::floor(a / kStep));
  double t = (a - kStep * i) / kStep;  // 0..1 from direction i to i + 1
  if (i >= kRing) i = 0, t = 0;
  // Two-speaker VBAP in closed form, normalised to unit amplitude: two ring directions 22.5 degrees apart
  // reach an ear nearly in phase, so their sum keeps the level (power normalisation would add up to 3 dB).
  const double phi = kStep * kPi / 180.0;
  double g1 = std::sin(phi * (1.0 - t)) / std::sin(phi), g2 = std::sin(phi * t) / std::sin(phi);
  const double norm = g1 + g2;
  g1 /= norm, g2 /= norm;
  out[i] = static_cast<float>(g1);
  out[(i + 1) % kRing] += static_cast<float>(g2);
}

double earAngle(double az, bool right) { return std::fabs(wrap180(right ? az - 90.0 : az + 90.0)); }

double earDelay(double radius, double thetaDeg) {
  const double th = thetaDeg * kPi / 180.0, ac = radius / kSound;
  // Brown & Duda's arrival time from the head's centre (-a/c cos th facing the ear, a/c (th - pi/2) past
  // the side), plus a/c so the facing ear is at 0: the two ears differ by Woodworth's delay.
  return ac + (th < kPi / 2 ? -ac * std::cos(th) : ac * (th - kPi / 2));
}

double shadowAlpha(double thetaDeg) {
  constexpr double aMin = 0.1, thMin = 150.0;
  return (1.0 + aMin / 2.0) + (1.0 - aMin / 2.0) * std::cos(thetaDeg / thMin * kPi);
}

void HeadShadow::set(double sampleRate, double radius, double thetaDeg) {
  const double a = shadowAlpha(thetaDeg);
  const double T = radius / (2.0 * kSound);  // 1 / (2 w0)
  const double K = 2.0 * sampleRate;
  const double d = 1.0 + T * K;
  b0 = static_cast<float>((1.0 + a * T * K) / d);
  b1 = static_cast<float>((1.0 - a * T * K) / d);
  a1 = static_cast<float>((1.0 - T * K) / d);
}

namespace {
// The head shadow's power gain at `hz` (a magnitude response of the one-pole/one-zero filter).
double shadowPower(const HeadShadow& h, double hz, double rate) {
  const double w = 2.0 * kPi * hz / rate;
  const double nr = h.b0 + h.b1 * std::cos(w), ni = -h.b1 * std::sin(w);
  const double dr = 1.0 + h.a1 * std::cos(w), di = -h.a1 * std::sin(w);
  return (nr * nr + ni * ni) / (dr * dr + di * di);
}
}  // namespace

const char* listenOnName(ListenOn m) {
  switch (m) {
    case ListenOn::Headphones: return "headphones";
    case ListenOn::StereoFold: return "fold";
    default: return "speakers";
  }
}

ListenOn listenOnFromName(const std::string& name) {
  if (name == "headphones") return ListenOn::Headphones;
  if (name == "fold") return ListenOn::StereoFold;
  return ListenOn::Speakers;
}

bool BinauralRenderer::configure(Layout l, double sampleRate, const Listener& who, double lfeHz, const MeasuredHead* head) {
  if (head && head->rate != sampleRate) head = nullptr;
  const double radius = who.radius();
  if (ready_ && l == layout_ && sampleRate == rate_ && radius == radius_ && lfeHz == lfeHz_ && head == head_) return false;
  layout_ = l, rate_ = sampleRate, radius_ = radius, lfeHz_ = lfeHz, head_ = head;
  for (auto& row : toRing_)
    for (float& g : row) g = 0;
  const int nc = channels(l);
  for (int c = 0; c < kMaxBed; ++c) {
    double a = 0;
    dir_[c] = c < nc && c != kLfe && speakerAngle(l, c, a) ? MeasuredHead::nearest(a) : -1;
  }
  for (int c = 0; c < nc; ++c) {
    double a = 0;
    if (c == kLfe || !speakerAngle(l, c, a)) continue;
    ringGains(a, toRing_[c]);
  }
  for (int d = 0; d < kRing; ++d) {
    const double az = dirAz(d);
    shadowL_[d].set(sampleRate, radius, earAngle(az, false));
    shadowR_[d].set(sampleRate, radius, earAngle(az, true));
    delayL_[d] = static_cast<float>(earDelay(radius, earAngle(az, false)) * sampleRate);
    delayR_[d] = static_cast<float>(earDelay(radius, earAngle(az, true)) * sampleRate);
    // Pink weighting: equal weight per octave, 20 Hz to 20 kHz (or near Nyquist).
    const double top = std::min(20000.0, 0.45 * sampleRate);
    constexpr int kPoints = 64;
    double sum = 0;
    for (int k = 0; k < kPoints; ++k) {
      const double hz = 20.0 * std::pow(top / 20.0, (k + 0.5) / kPoints);
      sum += shadowPower(shadowL_[d], hz, sampleRate) + shadowPower(shadowR_[d], hz, sampleRate);
    }
    trim_[d] = static_cast<float>(1.0 / std::sqrt(sum / kPoints));
  }
  lfe_.set(sampleRate, lfeHz);
  ready_ = true;
  reset();
  return true;
}

void BinauralRenderer::reset() {
  for (int d = 0; d < kRing; ++d) {
    shadowL_[d].clear();
    shadowR_[d].clear();
    line_[d].clear();
  }
  for (auto& row : past_) std::fill(std::begin(row), std::end(row), 0.0f);
  lfe_.clear();
}

void BinauralRenderer::process(const float* const* bed, float* L, float* R, int n) {
  if (!ready_) {
    for (int i = 0; i < n; ++i) L[i] = R[i] = 0;
    return;
  }
  if (head_) return processMeasured(bed, L, R, n);
  const int nc = channels(layout_);
  for (int i = 0; i < n; ++i) {
    float ring[kRing] = {};
    for (int c = 0; c < nc; ++c) {
      if (c == kLfe) continue;
      const float x = bed[c][i];
      if (x == 0.0f) continue;
      for (int d = 0; d < kRing; ++d)
        if (toRing_[c][d] != 0.0f) ring[d] += toRing_[c][d] * x;
    }
    float el[kRing], er[kRing];
    for (int d = 0; d < kRing; ++d) {
      line_[d].write(ring[d]);
      el[d] = shadowL_[d].process(line_[d].read(delayL_[d])) * trim_[d];
      er[d] = shadowR_[d].process(line_[d].read(delayR_[d])) * trim_[d];
    }
    // Mirror pairs summed together (d and 16 - d), so a source and its mirror image give each other's ears
    // bit for bit: a centred source is the same in both.
    float l = el[0] + el[kRing / 2], r = er[0] + er[kRing / 2];
    for (int d = 1; d < kRing / 2; ++d) {
      l += el[d] + el[kRing - d];
      r += er[kRing - d] + er[d];
    }
    if (nc > kLfe) {
      const float lf = kLfeGain * lfe_.process(bed[kLfe][i]);
      l += lf, r += lf;
    }
    L[i] = l, R[i] = r;
  }
}

namespace {
// The products of `taps` (a multiple of 8) coefficients and samples, eight sums side by side (the compiler makes them one
// vector), added in one fixed order: the same bits for any block size.
float dot(const float* a, const float* b, int taps) {
  float s[8] = {};
  for (int i = 0; i < taps; i += 8)
    for (int k = 0; k < 8; ++k) s[k] += a[i + k] * b[i + k];
  return ((s[0] + s[4]) + (s[1] + s[5])) + ((s[2] + s[6]) + (s[3] + s[7]));
}
}  // namespace

void BinauralRenderer::processMeasured(const float* const* bed, float* L, float* R, int n) {
  // The speakers left and right of the middle are summed as a pair first, so a sound and its mirror image give each other's
  // ears bit for bit.
  static constexpr int kPairs[][2] = {{kC, -1}, {kL, kR}, {4, 5}, {6, 7}};
  const int nc = channels(layout_), taps = head_->taps;
  for (int done = 0; done < n;) {
    const int run = std::min(kRun, n - done);
    for (int c = 0; c < nc; ++c)
      if (dir_[c] >= 0) std::memcpy(past_[c] + taps, bed[c] + done, static_cast<size_t>(run) * sizeof(float));
    for (int i = 0; i < run; ++i) {
      float l = 0, r = 0;
      for (const auto& pair : kPairs) {
        float pl[2] = {}, pr[2] = {};
        for (int k = 0; k < 2; ++k) {
          const int c = pair[k];
          if (c < 0 || c >= nc || dir_[c] < 0) continue;
          const float* x = past_[c] + i + 1;
          pl[k] = dot(head_->ear(dir_[c], false), x, taps), pr[k] = dot(head_->ear(dir_[c], true), x, taps);
        }
        l += pl[0] + pl[1], r += pr[0] + pr[1];
      }
      L[done + i] = l, R[done + i] = r;
    }
    if (nc > kLfe)
      for (int i = 0; i < run; ++i) {
        const float lf = kLfeGain * lfe_.process(bed[kLfe][done + i]);
        L[done + i] += lf, R[done + i] += lf;
      }
    for (int c = 0; c < nc; ++c)
      if (dir_[c] >= 0) std::memmove(past_[c], past_[c] + run, static_cast<size_t>(taps) * sizeof(float));
    done += run;
  }
}

}  // namespace gl::spatial
