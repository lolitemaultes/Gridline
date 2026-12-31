// Gridline — engine/Spatial.cpp (see Spatial.h for the methods and their sources).
#include "Spatial.h"
#include <algorithm>
#include <cmath>

namespace gl::spatial {

namespace {

constexpr double kSqrtHalf = 0.70710678118654752440;
constexpr double kSoundSpeed = 343.0;  // m/s at 20 C

struct Spk {
  double deg;
  int ch;
};
// The speakers of a layout in ascending angle (the LFE is not a direction).
constexpr Spk k51[] = {{-110, kBackL}, {-30, kL}, {0, kC}, {30, kR}, {110, kBackR}};
constexpr Spk k71[] = {{-150, kBackL}, {-90, kSideL}, {-30, kL}, {0, kC}, {30, kR}, {90, kSideR}, {150, kBackR}};

double wrap180(double a) {
  if (!std::isfinite(a)) return 0.0;
  double r = std::fmod(a + 180.0, 360.0);
  if (r < 0) r += 360.0;
  return r - 180.0;
}
double wrap360(double a) {
  double r = std::fmod(a, 360.0);
  return r < 0 ? r + 360.0 : r;
}

// Pairwise 2-D VBAP over a ring of speakers (ascending angles; `skipCentre` leaves C out).
void vbap(const Spk* ring, int n, bool skipCentre, double az, float out[kMaxBed]) {
  for (int c = 0; c < kMaxBed; ++c) out[c] = 0.0f;
  Spk r[8];
  int m = 0;
  for (int i = 0; i < n; ++i)
    if (!(skipCentre && ring[i].ch == kC)) r[m++] = ring[i];
  az = wrap180(az);
  for (int i = 0; i < m; ++i) {
    const Spk a = r[i], b = r[(i + 1) % m];
    const double span = wrap360(b.deg - a.deg), off = wrap360(az - a.deg);
    if (off > span) continue;
    if (off == 0.0) {  // on a speaker
      out[a.ch] = 1.0f;
      return;
    }
    if (off == span) {
      out[b.ch] = 1.0f;
      return;
    }
    const double ar = a.deg * dsp::kPi / 180.0, br = b.deg * dsp::kPi / 180.0, pr = az * dsp::kPi / 180.0;
    const double l1x = std::sin(ar), l1y = std::cos(ar), l2x = std::sin(br), l2y = std::cos(br);
    const double px = std::sin(pr), py = std::cos(pr), det = l1x * l2y - l1y * l2x;
    double g1 = (px * l2y - py * l2x) / det, g2 = (l1x * py - l1y * px) / det;
    g1 = std::max(0.0, g1), g2 = std::max(0.0, g2);
    const double norm = std::sqrt(g1 * g1 + g2 * g2);
    if (norm > 0) g1 /= norm, g2 /= norm;
    out[a.ch] = static_cast<float>(g1);
    out[b.ch] = static_cast<float>(g2);
    return;
  }
}

}  // namespace

int channels(Layout l) { return l == Layout::S71 ? 8 : l == Layout::S51 ? 6 : 2; }

bool speakerAngle(Layout l, int ch, double& deg) {
  if (l == Layout::Stereo) {
    if (ch == kL || ch == kR) return deg = ch == kL ? -30.0 : 30.0, true;
    return false;
  }
  const Spk* ring = l == Layout::S51 ? k51 : k71;
  const int n = l == Layout::S51 ? 5 : 7;
  for (int i = 0; i < n; ++i)
    if (ring[i].ch == ch) return deg = ring[i].deg, true;
  return false;
}

const char* channelName(Layout l, int ch) {
  static const char* const n51[] = {"L", "R", "C", "LFE", "Ls", "Rs"};
  static const char* const n71[] = {"L", "R", "C", "LFE", "Lb", "Rb", "Ls", "Rs"};
  if (ch < 0 || ch >= channels(l)) return "";
  return l == Layout::S71 ? n71[ch] : n51[ch];
}

void pointGains(Layout l, double az, Centre centre, float out[kMaxBed]) {
  if (l == Layout::Stereo) {  // the front pair alone (not used for surround; complete for callers)
    static constexpr Spk st[] = {{-30, kL}, {30, kR}};
    vbap(st, 2, false, std::clamp(wrap180(az), -30.0, 30.0), out);
    return;
  }
  const Spk* ring = l == Layout::S51 ? k51 : k71;
  const int n = l == Layout::S51 ? 5 : 7;
  const double a = std::fabs(wrap180(az));
  if (centre == Centre::All || a <= 5.0) {
    vbap(ring, n, false, az, out);
    return;
  }
  if (a >= 10.0) {
    vbap(ring, n, true, az, out);
    return;
  }
  // Voice: between 5 and 10 degrees the centre fades out (power blend, constant power).
  float withC[kMaxBed], noC[kMaxBed];
  vbap(ring, n, false, az, withC);
  vbap(ring, n, true, az, noC);
  const double w = (10.0 - a) / 5.0;
  for (int c = 0; c < kMaxBed; ++c)
    out[c] = static_cast<float>(std::sqrt(w * withC[c] * withC[c] + (1.0 - w) * noC[c] * noC[c]));
}

void sourceGains(Layout l, double az, double spread, bool stereo, Centre centre, float left[kMaxBed], float right[kMaxBed]) {
  const double s = std::isfinite(spread) ? std::clamp(spread, 0.0, 1.0) : 0.0;
  if (stereo) {
    pointGains(l, az - s * 45.0, centre, left);
    pointGains(l, az + s * 45.0, centre, right);
    return;
  }
  if (s <= 0.0) {
    pointGains(l, az, centre, left);
    for (int c = 0; c < kMaxBed; ++c) right[c] = left[c];
    return;
  }
  double acc[kMaxBed] = {};
  for (int k = -2; k <= 2; ++k) {
    float g[kMaxBed];
    pointGains(l, az + k * s * 45.0, centre, g);
    for (int c = 0; c < kMaxBed; ++c) acc[c] += static_cast<double>(g[c]) * g[c];
  }
  for (int c = 0; c < kMaxBed; ++c) left[c] = right[c] = static_cast<float>(std::sqrt(acc[c] / 5.0));
}

void foldGains(Layout l, int ch, float& toLeft, float& toRight) {
  toLeft = toRight = 0.0f;
  if (ch < 0 || ch >= channels(l)) return;
  const float s = static_cast<float>(kSqrtHalf);
  switch (ch) {
    case kL: toLeft = 1.0f; break;
    case kR: toRight = 1.0f; break;
    case kC: toLeft = toRight = s; break;
    case kLfe: break;
    case kBackL: case kSideL: toLeft = s; break;
    case kBackR: case kSideR: toRight = s; break;
    default: break;
  }
}

void foldDown(Layout l, const float* const* in, float* L, float* R, int n) {
  const int nc = channels(l);
  for (int i = 0; i < n; ++i) L[i] = R[i] = 0.0f;
  for (int c = 0; c < nc; ++c) {
    float gl = 0, gr = 0;
    foldGains(l, c, gl, gr);
    if (gl == 0 && gr == 0) continue;
    const float* x = in[c];
    for (int i = 0; i < n; ++i) L[i] += gl * x[i], R[i] += gr * x[i];
  }
}

Layout layoutOfFileChannels(int ch) { return ch == 6 ? Layout::S51 : ch == 8 ? Layout::S71 : Layout::Stereo; }

// ITU-R BS.1770's weighting by position: a loudspeaker between 60 and 120 degrees to either side,
// below 30 degrees of elevation, weighs 1.41 (+1.5 dB); everywhere else 1.0. 5.1's surrounds stand at 110 degrees.
double loudnessWeight(Layout l, int ch) {
  if (ch < 0 || ch >= channels(l) || ch == kLfe) return 0.0;
  if (l == Layout::S71) return ch >= kSideL ? 1.41 : 1.0;  // (7.1: the sides at 90 degrees; the rear pair at 150 weighs 1.0)
  return ch >= kBackL ? 1.41 : 1.0;
}

void Lowpass4::set(double sampleRate, double hz) {
  a.set(dsp::Biquad::LowPass, sampleRate, hz, 0.54119610014619698, 0.0);  // Butterworth, 4th order
  b.set(dsp::Biquad::LowPass, sampleRate, hz, 1.3065629648763766, 0.0);
}

void Smoother::setTime(double sampleRate, double seconds) {
  coef = seconds > 0 && sampleRate > 0 ? static_cast<float>(1.0 - std::exp(-1.0 / (seconds * sampleRate))) : 1.0f;
}

void Panner::configure(Layout l, double sampleRate, double lfeHz, double rampSeconds) {
  layout = l;
  lfe.set(sampleRate, lfeHz);
  lfe.clear();
  coef = rampSeconds > 0 && sampleRate > 0 ? static_cast<float>(1.0 - std::exp(-1.0 / (rampSeconds * sampleRate))) : 1.0f;
}

void Panner::setTargets(const float left[kMaxBed], const float right[kMaxBed], float subLevel, bool jump) {
  for (int c = 0; c < kMaxBed; ++c) {
    tl[c] = left[c], tr[c] = right[c];
    if (jump) gl[c] = tl[c], gr[c] = tr[c];
  }
  subTarget = subLevel;
  if (jump) sub = subLevel;
}

void Panner::process(const float* L, const float* R, int n, float* const* bed) {
  const int nc = channels(layout);
  bool moving = sub != subTarget;
  for (int c = 0; c < nc && !moving; ++c) moving = gl[c] != tl[c] || gr[c] != tr[c];
  const bool subOn = sub != 0.0f || subTarget != 0.0f;
  for (int i = 0; i < n; ++i) {
    if (moving) {
      for (int c = 0; c < nc; ++c) gl[c] += coef * (tl[c] - gl[c]), gr[c] += coef * (tr[c] - gr[c]);
      sub += coef * (subTarget - sub);
    }
    const float l = L[i], r = R[i];
    for (int c = 0; c < nc; ++c)
      if (c != kLfe) bed[c][i] += gl[c] * l + gr[c] * r;
    if (subOn) bed[kLfe][i] += lfe.process(0.5f * (l + r) * sub);
  }
  if (moving) {  // arrive exactly once close (the ramp then costs nothing)
    bool done = std::fabs(sub - subTarget) < 1e-7f;
    for (int c = 0; c < nc && done; ++c) done = std::fabs(gl[c] - tl[c]) < 1e-7f && std::fabs(gr[c] - tr[c]) < 1e-7f;
    if (done) {
      for (int c = 0; c < nc; ++c) gl[c] = tl[c], gr[c] = tr[c];
      sub = subTarget;
    }
  }
}

// Medium is the size whose delay at 90 degrees is the measured head's (assets/hrir: 0.7917 ms, so
// 0.7917 ms * 343 m/s / (pi/2 + 1) = 0.1056 m; user decision 12-22), so both ways of listening place a sound alike.
// Small and Large stand to it as a small and a large head to an average one (0.92, 1.08).
double Listener::radius() const { return head == HeadSize::Small ? 0.0972 : head == HeadSize::Large ? 0.1140 : 0.1056; }

// The source's angle off the median plane, folded so that front and back mirror (0..90 degrees).
static double lateral(double azDeg) {
  double a = std::fabs(wrap180(azDeg));
  if (a > 90.0) a = 180.0 - a;
  return a;
}

double woodworthDelay(double radius, double azDeg) {
  const double t = lateral(azDeg) * dsp::kPi / 180.0;
  return radius / kSoundSpeed * (t + std::sin(t));
}

EarCues earCues(const Listener& who, const SourcePos& p, double sampleRate) {
  EarCues e;
  const double az = wrap180(p.az);
  if (az == 0.0 || std::fabs(az) == 180.0) return e;
  EarPath& far = az > 0 ? e.left : e.right;
  far.delay = static_cast<float>(woodworthDelay(who.radius(), az) * sampleRate);
  far.shadowDb = static_cast<float>(-6.0 * std::sin(lateral(az) * dsp::kPi / 180.0));
  return e;
}

}  // namespace gl::spatial
