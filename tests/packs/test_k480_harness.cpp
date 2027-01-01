// K-480 S0: the measurement harness and its guards, before any surround engine work.
//  - the parametric head (tests/k480/HeadModel.h) measured by tests/k480/SpatialMeasure.h: ITD, ILD,
//    symmetry, the cone of confusion;
//  - the fake 8-channel device (tests/k480/FakeDevice.h): channels 1-2 are today's stereo mix bit for
//    bit, the others silent;
//  - golden render digests of every built-in song and project fixture with surround off, taken with
//    the code before K-480 (b5fdaa2): S2 must not change one bit of them.
// Silent: no audio device; renders stay in memory.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include "../Check.h"
#include "../k480/FakeDevice.h"
#include "../k480/HeadModel.h"
#include "../k480/RenderDigest.h"
#include "../k480/SpatialMeasure.h"
#include "core/Demo.h"
#include "core/Project.h"
#include "core/TrackerDemo.h"

using namespace gl;
using namespace gl::k480test;

namespace {

bool near(double a, double b, double eps) { return std::fabs(a - b) <= eps; }

void testHeadModel() {
  HeadModel h;
  const double fs = h.sampleRate;
  auto ears = [&](double az, std::vector<double>& l, std::vector<double>& r) {
    l = h.impulse(az, false);
    r = h.impulse(az, true);
  };
  std::vector<double> l, r;
  ears(90, l, r);
  const double itd90 = itdSeconds(l, r, fs);
  expect(itd90 > 0.0006 && itd90 < 0.00075, "head: ITD at 90 degrees is 0.6-0.75 ms (measured)");
  expect(h.itd(90) > 0.0006 && h.itd(90) < 0.00075, "head: ITD at 90 degrees is 0.6-0.75 ms (model)");
  ears(0, l, r);
  expect(near(itdSeconds(l, r, fs), 0, 1e-6) && near(ildDb(l, r, fs, 200, 16000), 0, 1e-9), "head: straight ahead, no difference");
  double prev = -1;
  bool rising = true, tracks = true, mirror = true;
  for (int az = 0; az <= 180; az += 15) {
    std::vector<double> l1, r1, l2, r2;
    ears(az, l1, r1);
    ears(-az, l2, r2);
    const double t = itdSeconds(l1, r1, fs);
    if (az <= 90) rising = rising && t >= prev - 1e-6, prev = t;
    tracks = tracks && near(t, h.itd(az), 25e-6);
    mirror = mirror && near(t, -itdSeconds(l2, r2, fs), 1e-7) && near(ildDb(l1, r1, fs, 2000, 8000), -ildDb(l2, r2, fs, 2000, 8000), 1e-6);
  }
  expect(rising, "head: ITD grows from the front to the side");
  expect(tracks, "head: the harness measures the model's ITD within 25 us at every angle");
  expect(mirror, "head: left and right are mirror images");
  ears(90, l, r);
  const double hi = ildDb(l, r, fs, 4000, 12000), lo = ildDb(l, r, fs, 50, 300);
  expect(hi > 6 && hi < 30, "head: at the side the far ear is shadowed in the highs (> 6 dB)");
  expect(lo >= 0 && lo < 1.5, "head: and hardly in the lows (< 1.5 dB)");
  // The cone of confusion: a sphere cannot tell 30 degrees from 150 (same ITD, same spectra). The
  // harness must see that, so a model that does tell them apart can be measured against it.
  std::vector<double> lf, rf, lb, rb;
  ears(30, lf, rf);
  ears(150, lb, rb);
  expect(near(itdSeconds(lf, rf, fs), itdSeconds(lb, rb, fs), 1e-7) && spectralDifferenceDb(rf, rb, fs) < 0.01,
         "head: a plain sphere hears 30 and 150 degrees alike (the cone of confusion)");
  // The measure itself: a pure delay of 10 samples reads 10 samples; a gain reads as its dB.
  std::vector<double> a(128, 0.0), b(128, 0.0);
  a[30] = 1, b[20] = 0.5;
  expect(near(itdSeconds(a, b, fs), 10.0 / fs, 1e-9) && near(ildDb(a, b, fs, 100, 10000), 20 * std::log10(0.5), 1e-6),
         "measure: a known delay and gain");
  const double ldFront = loudnessDb(lf, rf), ldSide = loudnessDb(l, r);
  expect(std::isfinite(ldFront) && std::isfinite(ldSide) && std::fabs(ldFront - ldSide) < 6, "measure: loudness per angle");
}

struct Golden {
  const char* name;
  uint64_t digest;
};
// Taken with b5fdaa2's engine (tests/k480/RenderDigest.h: 4 s, 44.1 kHz, one thread).
const Golden kRender[] = {
    {"<empty>", 0xf3cb773e5c2fc383ull},
    {"<demo>", 0xa2a879b5bd549aeeull},
    {"<tracker demo>", 0x1f4f0e3711e383d3ull},
    {"assets/templates/Basics/Beat starter.gridline", 0xd3707fe60647ff07ull},
    {"assets/templates/Basics/Empty with mixer tracks.gridline", 0xf3cb773e5c2fc383ull},
    {"assets/templates/Mixing/Mixing desk.gridline", 0x01a50658f2ec4b2bull},
    {"tests/fixtures/k538_v7_store/v/20261211T144000Z-000001-4890.gridline", 0xf3cb773e5c2fc383ull},
    {"tests/fixtures/k538_v7_store/v/20261211T145000Z-000002-4890.gridline", 0xf3cb773e5c2fc383ull},
    {"tests/fixtures/k538_v7_store/v/20261211T150000Z-000003-4890.gridline", 0xf3cb773e5c2fc383ull},
};

// The demo render of that digest again, as four sums (checked wherever the digest fits). NetBSD's C library rounds the last
// digit of cos, exp and pow differently: a last digit changed in any one of them changes the demo's digest and no other,
// by 1e-7 at most and about -170 dB in all. There the sums must fit within -140 dB; every other song, and the
// demo on every other system, stays bit for bit.
const Sketch kDemoSums = {-89.937158576695595, -50.990042692592425, 61.657826777297942, 45.783536026373554};
#if defined(__NetBSD__) || defined(GRIDLINE_TEST_OTHER_MATHS)
constexpr bool kOtherMaths = true;
#else
constexpr bool kOtherMaths = false;
#endif

bool songFor(const std::string& n, Song& s) {
  if (n == "<empty>") return s = makeEmptySong(), true;
  if (n == "<demo>") return s = makeDemoTrack(), true;
  if (n == "<tracker demo>") return s = makeTrackerDemo(), true;
  return loadProject(n, s);  // (the working directory is the source tree)
}

void testRenderGoldens() {
  for (const Golden& g : kRender) {
    Song s;
    if (!songFor(g.name, s)) {
      expect(false, (std::string("render golden: loads ") + g.name).c_str());
      continue;
    }
    Sketch k{};
    const uint64_t d = renderDigest(s, 4.0, 44100, &k);
    if (d != g.digest) std::printf("# %s renders as 0x%016llx, sums %.17g %.17g %.17g %.17g\n", g.name, static_cast<unsigned long long>(d), k[0], k[1], k[2], k[3]);
    if (std::string(g.name) == "<demo>") {
      const double apart = apartDb(k, kDemoSums, 4.0 * 44100 * 2);
      if (d == g.digest) expect(apart < -300, "surround off: the demo's sums belong to the render its digest stands for");
      if (d != g.digest && kOtherMaths) {
        std::printf("# <demo> differs from the recorded render by %.0f dB\n", apart);
        expect(apart < -140, "surround off: the demo as before, but for the last digit of this system's cos, exp and pow");
        continue;
      }
    }
    expect(d == g.digest, (std::string("surround off: renders bit for bit as before: ") + g.name).c_str());
  }
  Song demo = makeDemoTrack();
  expect(renderDigest(demo) != kRender[0].digest, "render golden: the demo is not silence");
}

void testFakeDevice() {
  const Song s = makeDemoTrack();
  auto engine = [&](AudioEngine& e, ProgramBuilder& b) {
    b.setSampleRate(44100);
    e.setThreads(1);
    e.setProgram(b.build(s));
    e.setMode(PlayMode::Song);
    e.play();
  };
  ProgramBuilder b2, b8;
  AudioEngine e2(44100), e8(44100);
  engine(e2, b2);
  engine(e8, b8);
  FakeDevice stereo(2, 256), dev(8, 256);
  const int frames = 44100 * 2;
  stereo.pull(e2, frames);
  dev.pull(e8, frames);
  expect(dev.planes[0].size() == static_cast<size_t>(frames) && dev.finite(), "fake device: 8 planes, finite");
  expect(dev.planes[0] == stereo.planes[0] && dev.planes[1] == stereo.planes[1], "fake device: channels 1-2 are the stereo mix bit for bit");
  expect(dev.peak(0) > 1e-3, "fake device: the demo plays");
  bool silent = true;
  for (int c = 2; c < 8; ++c) silent = silent && dev.peak(c) == 0.0;
  expect(silent, "fake device: channels 3-8 silent with surround off");
}

}  // namespace

int main() {
  testHeadModel();
  testRenderGoldens();
  testFakeDevice();
  return finish();
}
