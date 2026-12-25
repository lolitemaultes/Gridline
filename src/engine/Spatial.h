// Gridline — engine/Spatial.h: the shared spatial module (K-480 owns it; K-207's Natural Stage and
// headphones mode build on it, plan k207 3.8). Everything here is plain maths and fixed-size DSP state:
// tables and gains are prepared on the UI thread (ProgramBuilder), the audio thread only runs
// process / read / next on state it was given. No allocation anywhere in this file.
//
// The Classic path. A project that does not use surround (Song::surround off) and a Stage room in
// today's sound (K-207's Classic) never reach this module: the engine keeps its stereo strip exactly
// as it was, bit for bit (tests/packs/test_k480_harness.cpp holds the goldens). Spatial code runs
// only for strips a surround layout places (K-480) or, later, for rooms switched to Natural and the
// headphones switch (K-207).
//
// Methods (clean room, from published descriptions only):
//  - 2-D vector base amplitude panning: V. Pulkki, "Virtual sound source positioning using vector base
//    amplitude panning", J. Audio Eng. Soc. 45(6), 1997 (pairwise, constant power);
//  - speaker angles and the stereo fold-down: ITU-R BS.775 (5.1) and the common 7.1 arrangement
//    (sides at 90, rears at 150 degrees); channel order as WAVE_FORMAT_EXTENSIBLE / SMPTE:
//    L R C LFE, then the rear (5.1: surrounds) pair, then the side pair;
//  - loudness weights: ITU-R BS.1770 (surround channels +1.5 dB, LFE left out);
//  - the far-ear delay: Woodworth's spherical-head formula; the head shadow as a first-order shelf
//    (Brown & Duda 1998), tuned by K-207 S6.
#pragma once
#include <cstdint>
#include "Dsp.h"

namespace gl::spatial {

inline constexpr int kMaxBed = 8;  // channels of the widest layout (7.1)

// The speaker layouts of a surround bed. Stereo is the plain two-channel pair (no bed).
enum class Layout : uint8_t { Stereo = 0, S51 = 1, S71 = 2 };

// Bed channel indices (WAVE_FORMAT_EXTENSIBLE order). 5.1: L R C LFE Ls Rs. 7.1: L R C LFE Lb Rb Ls Rs
// (Lb/Rb the rear pair at +-150, Ls/Rs the side pair at +-90).
enum Channel : int { kL = 0, kR = 1, kC = 2, kLfe = 3, kBackL = 4, kBackR = 5, kSideL = 6, kSideR = 7 };

int channels(Layout l);  // 2, 6, 8
// A speaker's direction in degrees (0 front, + right); false for the LFE and for channels the layout
// does not have. 5.1's surrounds (channels 4 and 5) sit at +-110.
bool speakerAngle(Layout l, int channel, double& deg);
// Short channel names ("L", "R", "C", "LFE", "Ls", "Rs", "Lb", "Rb") for meters and maps.
const char* channelName(Layout l, int channel);

// Which tracks the centre speaker plays: All, or Voice (only sources within 10 degrees of the front;
// between 5 and 10 degrees the centre fades out, so a moving source never jumps).
enum class Centre : uint8_t { All = 0, Voice = 1 };

// One point source at `az` degrees: per-channel gains (out[0..kMaxBed), the LFE and missing channels 0),
// constant power (sum of squares 1). The two speakers either side of the source share it (VBAP).
void pointGains(Layout l, double az, Centre centre, float out[kMaxBed]);

// A track's gains: its left and right inputs (a mono track feeds both alike). `spread` 0..1: a mono
// source is spread over up to five points within +-spread x 90 degrees; a stereo source is two
// points at az -+ spread x 45 degrees, each its input. Every input keeps constant power.
void sourceGains(Layout l, double az, double spread, bool stereo, Centre centre, float left[kMaxBed], float right[kMaxBed]);

// The stereo fold-down of a bed (ITU-R BS.775): L/R as they are, the centre and every surround
// channel at -3 dB into its side, the LFE left out. Gains of channel `ch` into the left / right.
void foldGains(Layout l, int channel, float& toLeft, float& toRight);
// Folds `n` frames of planes in[0..channels(l)) to L and R (overwrites).
void foldDown(Layout l, const float* const* in, float* L, float* R, int n);
// The layout a file with `channels` channels is taken to be (6: 5.1, 8: 7.1, else Stereo = no fold).
Layout layoutOfFileChannels(int channels);

// ITU-R BS.1770 channel weight for loudness (1.0 front, 1.41 surround, 0 LFE).
double loudnessWeight(Layout l, int channel);

// The Sub channel's 4th-order Butterworth low-pass (two biquads), for Sub sends and bass management.
struct Lowpass4 {
  dsp::Biquad a, b;
  void set(double sampleRate, double hz);
  void clear() { a.clear(), b.clear(); }
  float process(float x) { return static_cast<float>(b.process(a.process(x))); }
};

// A one-pole parameter smoother (about 20 ms): next() moves a step toward the target per sample.
struct Smoother {
  float value = 0, target = 0, coef = 0;
  void setTime(double sampleRate, double seconds);
  void reset(float v) { value = target = v; }
  float next() { return value += coef * (target - value); }
  bool settled() const { return value == target; }
};

// A strip's panner into a bed: gains for its left and right inputs, ramped toward their targets with
// a one-pole per gain (no zipper), plus the Sub send (mono sum through the low-pass into the LFE).
// Prepared on the UI thread (configure), run on the audio thread (process): accumulates into `bed`.
struct Panner {
  Layout layout = Layout::S51;
  float gl[kMaxBed] = {}, gr[kMaxBed] = {};  // current gains
  float tl[kMaxBed] = {}, tr[kMaxBed] = {};  // targets
  float sub = 0, subTarget = 0;
  float coef = 1;  // ramp per sample (1: jump)
  Lowpass4 lfe;
  void configure(Layout l, double sampleRate, double lfeHz, double rampSeconds = 0.02);
  // New targets; `jump`: take them at once (the first block, a program swap).
  void setTargets(const float left[kMaxBed], const float right[kMaxBed], float subLevel, bool jump);
  void process(const float* L, const float* R, int n, float* const* bed);
};

// ---- the listener (K-207 headphones mode; K-480 binaural builds on it) ----
enum class HeadSize : uint8_t { Small = 0, Medium = 1, Large = 2 };
struct Listener {
  HeadSize head = HeadSize::Medium;
  bool headphones = false;
  double radius() const;  // m: 0.0972 / 0.1056 / 0.1140
};
// A source's place relative to the listener: azimuth (0 front, + right, -180..180), distance in metres,
// elevation (0: ear height; reserved, K-480 0.8.0 uses 0).
struct SourcePos {
  double az = 0;
  double distance = 1.5;
  double el = 0;
};
// What one ear gets of one source: a gain, a delay in samples and a high shelf (dB above ~3 kHz).
struct EarPath {
  float gain = 1;
  float delay = 0;
  float shadowDb = 0;
};
struct EarCues {
  EarPath left, right;
};
// Spherical-head cues for headphones: the near ear unchanged (no delay, no shadow, so a centred source
// is bit-identical with headphones on or off), the far ear delayed by Woodworth's path difference and
// shadowed (0 dB at the centre, -6 dB at the side). Behind the listener the delay mirrors the front.
EarCues earCues(const Listener& who, const SourcePos& p, double sampleRate);
// The far-ear delay alone, in seconds (0 at 0 and 180 degrees, (a/c)(pi/2 + 1) at 90).
double woodworthDelay(double radius, double azDeg);

// A fractional delay line of N samples (a power of two), read with cubic Lagrange interpolation at
// delays of 1 sample or more and linearly below that. Fixed size: never allocates.
template <int N>
struct FracDelay {
  static_assert((N & (N - 1)) == 0 && N >= 8, "N: a power of two");
  float buf[N] = {};
  int w = 0;
  void clear() {
    for (float& v : buf) v = 0;
    w = 0;
  }
  void write(float x) {
    w = (w + 1) & (N - 1);
    buf[w] = x;
  }
  float at(int back) const { return buf[(w - back) & (N - 1)]; }
  // The sample written `d` samples ago (0: the last written), 0 <= d <= N - 3.
  float read(float d) const {
    if (!(d > 0)) return at(0);
    if (d > static_cast<float>(N - 3)) d = static_cast<float>(N - 3);
    const int i = static_cast<int>(d);
    const float f = d - static_cast<float>(i);
    if (i == 0) return at(0) + f * (at(1) - at(0));
    // Lagrange through x[-1], x[0], x[1], x[2] at offsets i-1 .. i+2, evaluated at f.
    const float xm1 = at(i - 1), x0 = at(i), x1 = at(i + 1), x2 = at(i + 2);
    const float c0 = -f * (f - 1) * (f - 2) / 6.0f, c1 = (f + 1) * (f - 1) * (f - 2) / 2.0f;
    const float c2 = -(f + 1) * f * (f - 2) / 2.0f, c3 = (f + 1) * f * (f - 1) / 6.0f;
    return c0 * xm1 + c1 * x0 + c2 * x1 + c3 * x2;
  }
};

}  // namespace gl::spatial
