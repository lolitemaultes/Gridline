// K-538: the Tuner editor's lowest pitch must not rise with the sample rate.
// Before: the detector read the newest 8192 (bass) / 4096 samples of the tap, so at 192 kHz bass mode
// stopped at ~47 Hz and the normal mode at ~94 Hz. TunerFeed keeps a decimated history instead.
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "app/TunerDetect.h"

using namespace gl;

namespace {

// Plays `seconds` of a sine into a tap in display-frame sized blocks, pulling the feed once per frame,
// then runs the detector the way the editor does. Returns the detected frequency (0 = none).
double detectSine(double sr, double hz, bool bass, double seconds = 0.6, int skipFrames = 0) {
  ScopeTap tap;
  tuner::TunerFeed feed;
  const int frame = static_cast<int>(sr / 60.0);
  std::vector<float> L(static_cast<size_t>(frame));
  double ph = 0.0;
  const int frames = static_cast<int>(seconds * 60.0);
  for (int f = 0; f < frames; ++f) {
    for (int i = 0; i < frame; ++i) {
      L[static_cast<size_t>(i)] = static_cast<float>(0.5 * std::sin(ph));
      ph += 2.0 * M_PI * hz / sr;
    }
    tap.write(L.data(), L.data(), frame);
    if (f < frames - 1 - skipFrames || f == frames - 1) feed.pull(tap, sr);
  }
  const size_t win = bass ? 8192 : 4096;
  std::vector<float> buf(8192);
  std::vector<double> acWork(4096);
  float curve[64] = {};
  const size_t got = feed.window(buf.data(), win);
  return tuner::detect(buf.data(), got, feed.rate(), bass, acWork, curve, 64).hz;
}

bool near(double got, double want, double cents = 5.0) {
  return got > 0.0 && std::fabs(1200.0 * std::log2(got / want)) < cents;
}

}  // namespace

int main() {
  const double rates[] = {44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0};
  for (double sr : rates) {
    char name[160];
    // Bass mode reaches down to ~25 Hz at every rate (the low B of a 5-string bass is 30.9 Hz).
    for (double hz : {25.0, 30.87, 41.2}) {
      const double got = detectSine(sr, hz, true);
      std::snprintf(name, sizeof name, "bass mode finds %.2f Hz at %.0f Hz (got %.3f)", hz, sr, got);
      expect(near(got, hz), name);
    }
    // Normal mode reaches 55 Hz (A1) at every rate.
    {
      const double got = detectSine(sr, 55.0, false);
      std::snprintf(name, sizeof name, "normal mode finds 55 Hz at %.0f Hz (got %.3f)", sr, got);
      expect(near(got, 55.0), name);
    }
    // The top of the range still works after decimation.
    for (double hz : {440.0, 1500.0}) {
      const double got = detectSine(sr, hz, false);
      std::snprintf(name, sizeof name, "normal mode finds %.0f Hz at %.0f Hz (got %.3f)", hz, sr, got);
      expect(near(got, hz), name);
    }
    // Skipped display frames (a gap longer than the tap) restart the history cleanly.
    {
      const double got = detectSine(sr, 82.41, true, 0.8, 10);
      std::snprintf(name, sizeof name, "82.41 Hz after skipped frames at %.0f Hz (got %.3f)", sr, got);
      expect(near(got, 82.41), name);
    }
  }
  // At 44.1/48 kHz the feed is the tap itself: same samples the editor read before.
  {
    ScopeTap tap;
    tuner::TunerFeed feed;
    std::vector<float> x(1000);
    for (int f = 0; f < 20; ++f) {
      for (size_t i = 0; i < x.size(); ++i) x[i] = static_cast<float>(std::sin(0.01 * static_cast<double>(f * 1000 + static_cast<int>(i))));
      tap.write(x.data(), x.data(), static_cast<int>(x.size()));
      feed.pull(tap, 48000.0);
    }
    std::vector<float> a(8192), b(8192);
    tap.read(a.data(), 8192);
    expect(feed.window(b.data(), 8192) == 8192, "48 kHz: a full window after 20000 samples");
    expect(a == b, "48 kHz: the feed window equals the tap's newest samples");
    expect(feed.decimation() == 1 && tuner::decimationFor(44100.0) == 1, "no decimation at 44.1/48 kHz");
    expect(tuner::decimationFor(96000.0) == 2 && tuner::decimationFor(192000.0) == 4, "decimation 2 at 96 kHz, 4 at 192 kHz");
  }
  // Silence stays silent (no pitch).
  {
    ScopeTap tap;
    tuner::TunerFeed feed;
    std::vector<float> z(3200, 0.f);
    for (int f = 0; f < 30; ++f) {
      tap.write(z.data(), z.data(), 3200);
      feed.pull(tap, 192000.0);
    }
    std::vector<float> buf(8192);
    std::vector<double> acWork(4096);
    float curve[64] = {};
    const size_t got = feed.window(buf.data(), 8192);
    expect(tuner::detect(buf.data(), got, feed.rate(), true, acWork, curve, 64).hz == 0.0, "silence: no pitch at 192 kHz");
  }
  return finish();
}
