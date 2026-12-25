// Gridline — K-480 S3: headphones 3D. A surround bed rendered to two ears.
//
// Method (published sources only; Gridline's own code):
//  - The bed is re-panned (pairwise VBAP, Pulkki 1997) onto a fixed ring of 16 virtual directions every
//    22.5 degrees at ear height, so side and rear images are sharper than the 5 or 7 bed speakers give and
//    the cost does not grow with the track count.
//  - Each direction reaches each ear through a head model. "Light" is the spherical head of Brown & Duda
//    (IEEE TSAP 6(5), 1998): a one-pole/one-zero head-shadow filter per ear whose high-frequency gain
//    follows the angle from that ear, and each ear's arrival time (B&D; the ears differ by Woodworth's
//    delay). No look-ahead: no latency.
//  - "Measured" (MeasuredHead.h) needs no ring: each bed speaker stands on a measured direction and has one filter per ear.
//  - The LFE goes to both ears at -10 dB through the bed's low-pass.
//  - Each direction's ear pair is trimmed so that pink noise from it is as loud (power) as from the bed's
//    speakers.
// Prepared and run on the audio thread: fixed size, nothing allocates, configure only computes.
#pragma once
#include <string>
#include "MeasuredHead.h"
#include "Spatial.h"

namespace gl::spatial {

inline constexpr int kRing = 16;  // virtual directions, every 22.5 degrees from the front

// Pairwise constant-power gains of a point at `az` on the ring (two neighbours at most).
void ringGains(double az, float out[kRing]);

// Brown & Duda's head shadow for one ear: H(s) = (1 + a s / 2w0) / (1 + s / 2w0), w0 = c / radius, with
// a = 1.05 + 0.95 cos(theta / 150 deg * 180 deg) for the angle theta between the source and the ear
// (2 facing it, 0.1 at 150 degrees). Bilinear transform. DC gain 1.
struct HeadShadow {
  float b0 = 1, b1 = 0, a1 = 0;
  float x1 = 0, y1 = 0;
  void set(double sampleRate, double radius, double thetaDeg);
  void clear() { x1 = y1 = 0; }
  float process(float x) {
    const float y = b0 * x + b1 * x1 - a1 * y1;
    x1 = x, y1 = y;
    return y;
  }
};
// The angle (0..180) between a source at azimuth `az` and the ear on side `right`.
double earAngle(double az, bool right);
// When a source `thetaDeg` from an ear reaches it (seconds, 0 facing it): Brown & Duda's per-ear time, so a
// source's two ears differ by Woodworth's delay and directions reach one ear at their own times.
double earDelay(double radius, double thetaDeg);
// The head shadow's high-frequency gain for an ear at `thetaDeg` from the source (2 .. 0.1).
double shadowAlpha(double thetaDeg);

// What the listener hears the surround bed on (audio.listenOn; AudioEngine::setListenOn). Speakers:
// the bed to a device with its channels, else the fold-down. Headphones: the Light binaural renderer
// on the first pair. StereoFold: the fold-down on the first pair, on any device.
enum class ListenOn : int { Speakers = 0, Headphones = 1, StereoFold = 2 };
// The setting's words ("speakers", "headphones", "fold"); anything else is Speakers.
const char* listenOnName(ListenOn m);
ListenOn listenOnFromName(const std::string& name);

class BinauralRenderer {
 public:
  // Takes the layout, rate and listener; recomputes only when one changed. Returns true when it did.
  // `head`: the measured head, for this sample rate and kept alive by the caller; null (or another rate): Light.
  bool configure(Layout l, double sampleRate, const Listener& who, double lfeHz, const MeasuredHead* head = nullptr);
  void reset();
  // Two ears from the bed (channels(layout) planes); writes L and R (does not add).
  void process(const float* const* bed, float* L, float* R, int n);
  int latency() const { return 0; }  // none in either: minimum phase, the nearer ear at once
  const MeasuredHead* head() const { return head_; }  // null: Light
  // Test hooks: a direction's trim and the bed-to-ring matrix.
  float trim(int dir) const { return trim_[dir]; }

 private:
  Layout layout_ = Layout::Stereo;
  double rate_ = 0, radius_ = 0, lfeHz_ = 0;
  bool ready_ = false;
  float toRing_[kMaxBed][kRing] = {};  // bed channel -> ring gains
  HeadShadow shadowL_[kRing], shadowR_[kRing];
  float delayL_[kRing] = {}, delayR_[kRing] = {};  // each ear's arrival time (samples)
  float trim_[kRing] = {};
  FracDelay<256> line_[kRing];  // each direction's signal (both ears read it)
  Lowpass4 lfe_;
  void processMeasured(const float* const* bed, float* L, float* R, int n);
  static constexpr int kRun = 256;  // frames filtered at a time
  const MeasuredHead* head_ = nullptr;
  int dir_[kMaxBed] = {};                                // bed channel -> its measured direction (-1: none)
  float past_[kMaxBed][MeasuredHead::kMaxTaps + kRun] = {};  // each channel's last taps, then the run
};

}  // namespace gl::spatial
