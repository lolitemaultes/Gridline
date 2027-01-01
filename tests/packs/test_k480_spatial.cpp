// K-480 S2a: engine/Spatial.h on its own: speaker layouts and channel order, VBAP point gains, spread
// and stereo sources, the centre rule, the ITU fold-down, BS.1770 weights, the Sub low-pass, the
// smoother, the strip panner, the spherical-head cues (K-207's hooks) and the fractional delay.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../Check.h"
#include "engine/Spatial.h"

using namespace gl;
using namespace gl::spatial;

namespace {

bool near(double a, double b, double eps) { return std::fabs(a - b) <= eps; }
double power(const float g[kMaxBed]) {
  double s = 0;
  for (int c = 0; c < kMaxBed; ++c) s += static_cast<double>(g[c]) * g[c];
  return s;
}

void testLayouts() {
  expect(channels(Layout::Stereo) == 2 && channels(Layout::S51) == 6 && channels(Layout::S71) == 8, "layouts: channel counts");
  double a = 0;
  expect(speakerAngle(Layout::S51, kL, a) && a == -30 && speakerAngle(Layout::S51, kR, a) && a == 30 && speakerAngle(Layout::S51, kC, a) && a == 0,
         "5.1: L R C at -30 30 0");
  expect(speakerAngle(Layout::S51, kBackL, a) && a == -110 && speakerAngle(Layout::S51, kBackR, a) && a == 110, "5.1: surrounds at +-110");
  expect(!speakerAngle(Layout::S51, kLfe, a) && !speakerAngle(Layout::S51, kSideL, a), "5.1: no direction for the LFE, no sides");
  expect(speakerAngle(Layout::S71, kSideL, a) && a == -90 && speakerAngle(Layout::S71, kSideR, a) && a == 90 && speakerAngle(Layout::S71, kBackL, a) &&
             a == -150 && speakerAngle(Layout::S71, kBackR, a) && a == 150,
         "7.1: sides at +-90, rears at +-150");
  expect(std::string(channelName(Layout::S51, kLfe)) == "LFE" && std::string(channelName(Layout::S51, kBackL)) == "Ls" &&
             std::string(channelName(Layout::S71, kBackL)) == "Lb" && std::string(channelName(Layout::S71, kSideR)) == "Rs",
         "channel names");
}

void testPointGains() {
  for (Layout l : {Layout::S51, Layout::S71}) {
    const std::string ln = l == Layout::S51 ? "5.1" : "7.1";
    for (int ch = 0; ch < channels(l); ++ch) {
      double a = 0;
      if (!speakerAngle(l, ch, a)) continue;
      float g[kMaxBed];
      pointGains(l, a, Centre::All, g);
      bool only = near(g[ch], 1, 1e-6);
      for (int c = 0; c < kMaxBed; ++c)
        if (c != ch) only = only && near(g[c], 0, 1e-6);
      expect(only, (ln + ": a source at " + channelName(l, ch) + "'s angle plays on it alone").c_str());
    }
    bool constant = true, lfeSilent = true, twoAtMost = true;
    for (double az = -180; az <= 180; az += 2.5) {
      float g[kMaxBed];
      pointGains(l, az, Centre::All, g);
      constant = constant && near(power(g), 1, 0.01);
      lfeSilent = lfeSilent && g[kLfe] == 0;
      int nz = 0;
      for (int c = 0; c < kMaxBed; ++c) nz += g[c] > 1e-6f;
      twoAtMost = twoAtMost && nz <= 2;
    }
    expect(constant, (ln + ": constant power all round (sum of squares 1 +- 0.01)").c_str());
    expect(lfeSilent, (ln + ": no point source reaches the LFE").c_str());
    expect(twoAtMost, (ln + ": at most the two speakers either side").c_str());
    float g1[kMaxBed], g2[kMaxBed];
    pointGains(l, 15, Centre::All, g1);
    pointGains(l, -15, Centre::All, g2);
    expect(near(g1[kC], g2[kC], 1e-6) && near(g1[kR], g2[kL], 1e-6) && g1[kR] > 0 && g1[kL] == 0, (ln + ": left and right mirror").c_str());
    pointGains(l, 180, Centre::All, g1);
    pointGains(l, -180, Centre::All, g2);
    bool same = true;
    for (int c = 0; c < kMaxBed; ++c) same = same && near(g1[c], g2[c], 1e-6);
    expect(same && near(g1[kBackL], g1[kBackR], 1e-6), (ln + ": straight behind is between the rear pair, from either side").c_str());
  }
}

void testCentreRule() {
  float g[kMaxBed];
  pointGains(Layout::S51, 0, Centre::Voice, g);
  expect(near(g[kC], 1, 1e-6), "voice centre: a source in front uses the centre");
  pointGains(Layout::S51, 12, Centre::Voice, g);
  expect(g[kC] == 0 && near(power(g), 1, 0.01) && g[kL] > 0 && g[kR] > g[kL], "voice centre: beyond 10 degrees the L/R pair carries it");
  double prevC = 1;
  bool falls = true, constant = true;
  for (double az = 0; az <= 12; az += 0.25) {
    pointGains(Layout::S51, az, Centre::Voice, g);
    falls = falls && g[kC] <= prevC + 1e-6;
    constant = constant && near(power(g), 1, 0.01);
    prevC = g[kC];
  }
  expect(falls && constant, "voice centre: fades out between 5 and 10 degrees at constant power");
  pointGains(Layout::S51, 12, Centre::All, g);
  expect(g[kC] > 0, "all centre: 12 degrees still uses the centre");
}

void testSources() {
  float l[kMaxBed], r[kMaxBed];
  sourceGains(Layout::S71, 40, 0.0, false, Centre::All, l, r);
  float p[kMaxBed];
  pointGains(Layout::S71, 40, Centre::All, p);
  bool same = true;
  for (int c = 0; c < kMaxBed; ++c) same = same && near(l[c], p[c], 1e-6) && near(r[c], p[c], 1e-6);
  expect(same, "source: a mono track with no spread is one point");
  bool keeps = true;
  for (double s : {0.0, 0.25, 0.5, 1.0})
    for (double az : {0.0, 45.0, 100.0, 180.0, -135.0}) {
      sourceGains(Layout::S51, az, s, false, Centre::All, l, r);
      keeps = keeps && near(power(l), 1, 0.01) && near(power(r), 1, 0.01);
    }
  expect(keeps, "source: spread keeps the level");
  sourceGains(Layout::S51, 0, 1.0, false, Centre::All, l, r);
  int nz = 0;
  for (int c = 0; c < kMaxBed; ++c) nz += l[c] > 1e-3f;
  expect(nz >= 4, "source: a full spread reaches round the listener");
  sourceGains(Layout::S51, 0, 0.35, true, Centre::All, l, r);
  expect(l[kL] > r[kL] && r[kR] > l[kR] && near(power(l), 1, 0.01) && near(power(r), 1, 0.01), "source: a stereo track keeps both channels apart");
  sourceGains(Layout::S51, 0, 0.0, true, Centre::All, l, r);
  same = true;
  for (int c = 0; c < kMaxBed; ++c) same = same && near(l[c], r[c], 1e-6);
  expect(same, "source: a stereo track with no spread is one point");
}

void testFold() {
  float a = 0, b = 0;
  foldGains(Layout::S51, kL, a, b);
  expect(a == 1 && b == 0, "fold: L stays left");
  foldGains(Layout::S51, kC, a, b);
  expect(near(a, std::sqrt(0.5), 1e-6) && near(b, std::sqrt(0.5), 1e-6), "fold: the centre at -3 dB into both");
  foldGains(Layout::S51, kBackL, a, b);
  expect(near(a, std::sqrt(0.5), 1e-6) && b == 0, "fold: Ls at -3 dB into the left");
  foldGains(Layout::S71, kSideR, a, b);
  expect(a == 0 && near(b, std::sqrt(0.5), 1e-6), "fold: 7.1 side right into the right");
  foldGains(Layout::S71, kLfe, a, b);
  expect(a == 0 && b == 0, "fold: the LFE is left out");
  std::vector<float> ch[6];
  const float* in[6];
  for (int c = 0; c < 6; ++c) ch[c].assign(4, static_cast<float>(c + 1)), in[c] = ch[c].data();
  float L[4], R[4];
  foldDown(Layout::S51, in, L, R, 4);
  const float s = static_cast<float>(std::sqrt(0.5));
  expect(near(L[3], 1 + s * 3 + s * 5, 1e-5) && near(R[0], 2 + s * 3 + s * 6, 1e-5), "fold: planes to L/R");
  expect(layoutOfFileChannels(6) == Layout::S51 && layoutOfFileChannels(8) == Layout::S71 && layoutOfFileChannels(2) == Layout::Stereo &&
             layoutOfFileChannels(4) == Layout::Stereo,
         "fold: 6 and 8 channel files are 5.1 and 7.1");
}

void testLoudnessWeights() {
  expect(loudnessWeight(Layout::S51, kL) == 1.0 && loudnessWeight(Layout::S51, kC) == 1.0 && loudnessWeight(Layout::S51, kLfe) == 0.0 &&
             near(loudnessWeight(Layout::S51, kBackL), 1.41, 1e-9) && near(loudnessWeight(Layout::S71, kSideR), 1.41, 1e-9),
         "BS.1770 weights");
  expect(loudnessWeight(Layout::S71, kBackL) == 1.0 && loudnessWeight(Layout::S71, kBackR) == 1.0,
         "BS.1770 weights: 7.1's rear pair (150 degrees round) weighs 1.0, as engine/Loudness measures it");
}

void testDsp() {
  const double sr = 48000;
  Lowpass4 lp;
  lp.set(sr, 120);
  auto gainAt = [&](double hz) {
    lp.clear();
    double peak = 0;
    for (int i = 0; i < 48000; ++i) {
      const float y = lp.process(static_cast<float>(std::sin(2 * M_PI * hz * i / sr)));
      if (i > 24000) peak = std::max(peak, static_cast<double>(std::fabs(y)));
    }
    return 20 * std::log10(peak);
  };
  expect(near(gainAt(30), 0, 0.3) && near(gainAt(120), -3.01, 0.3) && gainAt(480) < -45, "Sub low-pass: flat, -3 dB at the crossover, 24 dB/oct");
  Smoother sm;
  sm.setTime(sr, 0.02);
  sm.reset(0);
  sm.target = 1;
  for (int i = 0; i < static_cast<int>(0.02 * sr); ++i) sm.next();
  expect(sm.value > 0.6 && sm.value < 0.7, "smoother: 63% after its time constant");
  for (int i = 0; i < 48000; ++i) sm.next();
  expect(near(sm.value, 1, 1e-4), "smoother: settles");
}

void testPanner() {
  const double sr = 48000;
  Panner p;
  p.configure(Layout::S51, sr, 120);
  float l[kMaxBed], r[kMaxBed];
  sourceGains(Layout::S51, 110, 0, false, Centre::All, l, r);
  p.setTargets(l, r, 0, true);
  std::vector<float> in(256, 0.5f), bedv[kMaxBed];
  float* bed[kMaxBed];
  for (int c = 0; c < kMaxBed; ++c) bedv[c].assign(256, 0.0f), bed[c] = bedv[c].data();
  p.process(in.data(), in.data(), 256, bed);
  bool only = near(bedv[kBackR][100], 1.0, 1e-5);  // both inputs at 0.5 into Rs
  for (int c = 0; c < 6; ++c)
    if (c != kBackR) only = only && bedv[c][100] == 0;
  expect(only, "panner: a track at 110 degrees lands on Rs alone");
  p.process(in.data(), in.data(), 256, bed);
  expect(near(bedv[kBackR][100], 2.0, 1e-5), "panner: accumulates into the bed");
  // Moving: the gains glide (no jump), and arrive.
  sourceGains(Layout::S51, -110, 0, false, Centre::All, l, r);
  p.setTargets(l, r, 0, false);
  for (auto& v : bedv) std::fill(v.begin(), v.end(), 0.0f);
  p.process(in.data(), in.data(), 256, bed);
  float step = 0;
  for (int i = 1; i < 256; ++i) step = std::max(step, std::fabs(bedv[kBackR][i] - bedv[kBackR][i - 1]));
  expect(step < 0.01f && bedv[kBackR][255] > 0.5f, "panner: a move glides, no step");
  for (int k = 0; k < 40; ++k) {
    for (auto& v : bedv) std::fill(v.begin(), v.end(), 0.0f);
    p.process(in.data(), in.data(), 256, bed);
  }
  expect(near(bedv[kBackL][255], 1.0, 1e-3) && bedv[kBackR][255] < 1e-3f, "panner: and arrives");
  // The Sub send: the mono sum through the low-pass into the LFE.
  Panner q;
  q.configure(Layout::S71, sr, 120);
  sourceGains(Layout::S71, 0, 0, false, Centre::All, l, r);
  q.setTargets(l, r, 1.0f, true);
  std::vector<float> dc(4096, 1.0f), lfe(4096, 0.0f), other[kMaxBed];
  float* b2[kMaxBed];
  for (int c = 0; c < kMaxBed; ++c) other[c].assign(4096, 0.0f), b2[c] = c == kLfe ? lfe.data() : other[c].data();
  q.process(dc.data(), dc.data(), 4096, b2);
  expect(near(lfe[4095], 1.0, 0.02) && near(other[kC][100], 2.0, 1e-5), "panner: the Sub send passes the lows into the LFE");
}

void testHead() {
  Listener who;
  expect(near(who.radius(), 0.1056, 1e-9), "listener: a medium head, as large as the measured one (user decision 12-22)");
  Listener small, large;
  small.head = HeadSize::Small, large.head = HeadSize::Large;
  expect(small.radius() < who.radius() && who.radius() < large.radius(), "listener: a small head is smaller than a medium one, a large head larger");
  expect(near(small.radius() / who.radius(), 0.92, 1e-3) && near(large.radius() / who.radius(), 1.08, 1e-3), "listener: small and large stand to medium as they always did");
  const double r = who.radius(), ac = r / 343.0;
  expect(near(woodworthDelay(r, 0), 0, 1e-12) && near(woodworthDelay(r, 90), ac * (M_PI / 2 + 1), 1e-9) && near(woodworthDelay(r, 180), 0, 1e-9) &&
             near(woodworthDelay(r, 150), woodworthDelay(r, 30), 1e-12),
         "Woodworth: 0 in front and behind, (a/c)(pi/2 + 1) at the side, front and back mirror");
  const double sr = 48000;
  EarCues c = earCues(who, SourcePos{0, 1.5, 0}, sr);
  expect(c.left.delay == 0 && c.right.delay == 0 && c.left.shadowDb == 0 && c.right.shadowDb == 0 && c.left.gain == 1 && c.right.gain == 1,
         "head: a centred source is untouched on both ears");
  c = earCues(who, SourcePos{90, 1.5, 0}, sr);
  expect(c.right.delay == 0 && c.right.shadowDb == 0 && near(c.left.delay, woodworthDelay(r, 90) * sr, 1e-3) && near(c.left.shadowDb, -6, 1e-6),
         "head: at 90 degrees right the left ear is late and shadowed");
  EarCues m = earCues(who, SourcePos{-90, 1.5, 0}, sr);
  expect(m.right.delay == c.left.delay && m.left.delay == 0 && m.right.shadowDb == c.left.shadowDb, "head: mirror image on the left");
  Listener big;
  big.head = HeadSize::Large;
  expect(earCues(big, SourcePos{90, 1.5, 0}, sr).left.delay > c.left.delay, "head: a larger head, a longer delay");
}

void testFracDelay() {
  FracDelay<256> d;
  for (int i = 0; i < 200; ++i) d.write(static_cast<float>(i));
  expect(d.read(0) == 199 && d.read(5) == 194 && near(d.read(5.5f), 193.5, 1e-4) && near(d.read(0.25f), 198.75, 1e-4), "frac delay: a ramp reads exactly");
  // A sine delayed by a fraction: Lagrange keeps it within a small error at a low frequency.
  FracDelay<256> s;
  const double sr = 48000, hz = 1000;
  double err = 0;
  for (int i = 0; i < 1000; ++i) {
    s.write(static_cast<float>(std::sin(2 * M_PI * hz * i / sr)));
    if (i > 50) err = std::max(err, std::fabs(s.read(10.3f) - std::sin(2 * M_PI * hz * (i - 10.3) / sr)));
  }
  expect(err < 1e-3, "frac delay: a fractional delay of a 1 kHz sine is accurate");
  expect(std::isfinite(s.read(1e9f)) && std::isfinite(s.read(-3.0f)), "frac delay: out-of-range delays are clamped");
}

}  // namespace

int main() {
  testLayouts();
  testPointGains();
  testCentreRule();
  testSources();
  testFold();
  testLoudnessWeights();
  testDsp();
  testPanner();
  testHead();
  testFracDelay();
  return finish();
}
