// Gridline: time stretching and pitch shifting (J-87, J-153, J-157). See
// TimeStretch.h. The spectral engines are Signalsmith Stretch (MIT) and
// Rubber Band Library R3 (GPL-2.0-or-later); the streaming around them, the
// resampler, the clip renderer and the realtime voice are Gridline's own.
#include "../core/Platform.h"
#include "../core/ThreadJoin.h"
#include "../core/ThreadName.h"
#include "TimeStretch.h"
#include "../core/ClampSafe.h"
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <limits>
#include <list>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <rubberband/RubberBandStretcher.h>
#include <atomic>
// K-64: spectralStepsRun() counts the engine's work, not its time.
namespace gl::stretch { static std::atomic<int64_t> gSpectralSteps{0}; }
#define SIGNALSMITH_STRETCH_PROFILE_PROCESS_STEP(step, steps) gl::stretch::gSpectralSteps.fetch_add(1, std::memory_order_relaxed)
#include <signalsmith-stretch/signalsmith-stretch.h>
#include "../core/Automation.h"
#include "LowTonal.h"

namespace gl::stretch {

namespace {
using Spectral = signalsmith::stretch::SignalsmithStretch<float>;
constexpr long kSeed = 0x6c696e65;  // fixed: renders are reproducible

// ------------------------------------------------------------- configuration

// One block length and one hop at every sample rate (the same time
// resolution at 44.1, 48 and 96 kHz), offline and realtime alike. K-61: the
// engine runs on the source's frames, so these seconds are seconds of the
// source's rate, whatever the output's: sized at a 44.1 kHz output, a 96 kHz
// source got a 96 ms block and a 14 ms hop, which left the notes of a bass
// 20 dB of noise between their partials. The hop
// must stay at 30 ms or more: with 20 or 25 ms hops the partials of a low
// note drift by 2 to 4 Hz near unity speed (measured at any block length).
// The 210 ms block (seven blocks overlapping) keeps stretches up to x4 free
// of hop-rate ripple and leaves the least noise between partials; the guard
// below removes the pre-echo a long block would leave ahead of hits.
constexpr double kBlockSec = 0.21;
constexpr double kIntervalSec = 0.03;
// Live effects (the Pitch Shifter): Signalsmith's default, 120 ms / 30 ms,
// for about half the latency.
constexpr double kLiveBlockSec = 0.12;
constexpr double kLiveIntervalSec = 0.03;

// K-431: finite / range guards for all stretch entry points (offline & realtime).
inline double finiteOr(double v, double fallback) { return std::isfinite(v) ? v : fallback; }
inline double clampFinite(double v, double lo, double hi, double fallback) {
  return gl::clampSafe(std::isfinite(v) ? v : fallback, lo, hi);
}
inline double safeSampleRate(double sr) { return clampFinite(sr, 8000.0, 384000.0, 44100.0); }
inline constexpr int64_t kMaxRenderClipFrames = int64_t{64} * 1024 * 1024;  // ~24 min stereo @ 44.1 kHz (~512 MiB)
inline constexpr int64_t kMaxMidFrames = int64_t{128} * 1024 * 1024;        // guard pitch-resample intermediate buffer
inline constexpr int64_t kMaxStreamGive = 1 << 20;                          // guard int cast & Signalsmith process()

void configure(Spectral& e, int nch, double sr, bool live = false, bool spread = false) {
  nch = std::max(1, nch);
  sr = safeSampleRate(sr);
  const int block = std::max(256, static_cast<int>(std::lround((live ? kLiveBlockSec : kBlockSec) * sr)));
  const int interval = std::max(32, static_cast<int>(std::lround((live ? kLiveIntervalSec : kIntervalSec) * sr)));
  e.configure(nch, block, interval, spread);
  // Time only: the pitch is applied by resampling the engine's output.
  e.setTransposeFactor(1.0f);
  e.setFormantFactor(1.0f, false);
}

// ------------------------------------------------------------- envelope guard

// A spectral stretch spreads each hit over its block, so part of a drum hit
// sounds ahead of it, in the quiet before the hit (pre-echo). The guard keeps
// the stretch's output under twice (+6 dB) the source's level at the same
// moment (RMS over the last 25 ms, a period of a low bass, on both sides; the
// source looks 1 ms ahead). A steady sound is never touched (the stretch
// keeps its level within a few dB), and what sounds before a hit where the
// source was quiet is brought down to the source's level. The gain only cuts
// and moves smoothly (1 ms), on every stretch alike: no onsets, no switching.
// It runs on the engine's output (at the source's pitch, before resampling).
class Guard {
 public:
  static constexpr int kSub = 32;  // frames per energy sum
  // sr: the rate of the frames it runs on (the source's). outRate: the output's.
  void prepare(double sr, double outRate) {
    sr = safeSampleRate(sr);
    outRate = safeSampleRate(outRate);
    w_ = std::max(1, static_cast<int>(std::lround(0.025 * sr / kSub)));
    window_ = w_ * kSub;
    lead_ = 0.001 * outRate;
    coef_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.001 * sr)));
    ring_.assign(static_cast<size_t>(w_), 0.0);
    reset();
  }
  void reset() {
    std::fill(ring_.begin(), ring_.end(), 0.0);
    head_ = 0, n_ = 0;
    cur_ = 0, ringSum_ = 0, src_ = 0;
    gain_ = 1;
  }
  int window() const { return window_; }  // source frames the source level covers
  // Frames the source level looks ahead (1 ms of the output: the engine's
  // output runs `midPerOut` frames per output frame before the resampler).
  double lead(double midPerOut) const { return lead_ * finiteOr(midPerOut, 1.0); }
  // Applies the guard to frames [0, m) of y. srcLevel(i): the source's mean
  // square over the `window()` frames up to the source position of frame
  // i + lead().
  template <class SrcLevel>
  void apply(float* const* y, int nch, int m, SrcLevel&& srcLevel) {
    if (nch <= 0 || m <= 0 || w_ <= 0 || ring_.empty()) return;
    const double inv = 1.0 / nch;
    for (int i = 0; i < m; ++i) {
      if (n_ == 0) {
        const double s = srcLevel(i + kSub / 2);
        src_ = std::isfinite(s) && s >= 0.0 ? s : 0.0;
      }
      double e = 0;
      for (int c = 0; c < nch; ++c) {
        const float sv = std::isfinite(y[c][i]) ? y[c][i] : 0.0f;
        y[c][i] = sv;
        e += static_cast<double>(sv) * sv;
      }
      cur_ += e * inv;
      ++n_;
      const double er = (ringSum_ + cur_) / (window_ + n_);  // the output's mean square, last 25 ms
      const double rawTarget = er > 1e-12 ? std::min(1.0, 2.0 * std::sqrt(src_ / er)) : 1.0;
      const float target = static_cast<float>(std::isfinite(rawTarget) ? std::clamp(rawTarget, 0.0, 1.0) : 1.0);
      gain_ = std::clamp(gain_ + (target - gain_) * coef_, 0.0f, 1.0f);
      if (gain_ < 0.99999f)
        for (int c = 0; c < nch; ++c) {
          const float v = y[c][i] * gain_;
          y[c][i] = std::fabs(v) < 1e-20f ? 0.0f : v;  // (no subnormals)
        }
      if (n_ == kSub) {
        ring_[static_cast<size_t>(head_)] = cur_;
        head_ = (head_ + 1) % w_;
        ringSum_ = 0;
        for (double r : ring_) ringSum_ += r;
        cur_ = 0, n_ = 0;
      }
    }
  }

 private:
  std::vector<double> ring_;  // energy of the last w_ full sub-blocks of output
  int w_ = 1, window_ = kSub, head_ = 0, n_ = 0;
  double lead_ = 0, cur_ = 0, ringSum_ = 0, src_ = 0;
  float gain_ = 1, coef_ = 1;
};

// Energy of a whole source, kSub frames each (offline renders).
struct SourceLevel {
  std::vector<double> e;
  SourceLevel(const float* const* in, int nch, int64_t n) : e(static_cast<size_t>(std::max<int64_t>(0, n) / Guard::kSub + 1), 0.0) {
    if (!in || nch <= 0 || n <= 0) return;
    for (int c = 0; c < nch; ++c) {
      if (!in[c]) continue;
      for (int64_t i = 0; i < n; ++i) {
        const float sv = std::isfinite(in[c][i]) ? in[c][i] : 0.0f;
        e[static_cast<size_t>(i / Guard::kSub)] += static_cast<double>(sv) * sv / nch;
      }
    }
  }
  // Mean square over input frames [a, b] (silence outside the source).
  double over(double a, double b) const {
    if (!std::isfinite(a) || !std::isfinite(b) || e.empty()) return 0.0;
    const auto n = static_cast<int64_t>(e.size());
    const int64_t fa = static_cast<int64_t>(std::floor(std::clamp(a, -1e12, 1e12)));
    const int64_t fb = static_cast<int64_t>(std::floor(std::clamp(b, -1e12, 1e12)));
    const int64_t k0 = fa / Guard::kSub, k1 = fb / Guard::kSub;
    if (k1 < k0) return 0.0;
    double v = 0;
    for (int64_t k = std::max<int64_t>(0, k0); k <= std::min(k1, n - 1); ++k) v += e[static_cast<size_t>(k)];
    return v / (static_cast<double>(k1 - k0 + 1) * Guard::kSub);
  }
};

// Input view with zero padding outside [0, n) (silence before the start and
// past the end of the sound: past the end it flushes the engine's tail).
struct PaddedIn {
  const float* const* x;
  int64_t n, offset;
  struct Ch {
    const float* p;
    int64_t n, offset;
    float operator[](int i) const {
      const int64_t k = offset + i;
      return k >= 0 && k < n ? p[k] : 0.0f;
    }
  };
  Ch operator[](int c) const { return Ch{x[c], n, offset}; }
};
struct OutView {
  float* const* y;
  int64_t offset;
  struct Ch {
    float* p;
    float& operator[](int i) const { return p[i]; }
  };
  Ch operator[](int c) const { return Ch{y[c] + offset}; }
};

// Progress of an offline render: every output frame below `done` is final.
using Progress = std::function<void(int64_t done)>;
// Time map of a render: the input position (frames) heard at a frame.
using Map = std::function<double(int64_t)>;

// ------------------------------------------------------------- the stream

// 0.7.8: the stream as a runner that can stop between its blocks (MappedStream): run() makes the
// next block, so frames [0, done) are final as they come; stream() runs it to the end.
struct StreamRun {
  StreamRun(const float* const* in_, int nch_, int64_t n_, float* const* out_, int64_t len_, double sr, double outRate, Map x_,
            double midPerOut_ = 1.0)
      : in(in_), nch(nch_), n(n_), out(out_), len(len_), x(std::move(x_)), midPerOut(finiteOr(midPerOut_, 1.0)), e(kSeed), level(in_, nch_, n_) {
    if (len <= 0 || nch <= 0 || n <= 0 || !in || !out || !x) {
      len = 0;
      return;
    }
    sr = safeSampleRate(sr);
    outRate = safeSampleRate(outRate);
    configure(e, nch, sr);
    inLat = e.inputLatency(), outLat = e.outputLatency();
    guard.prepare(sr, outRate);
    blk = std::max<int64_t>(16, static_cast<int64_t>(0.01 * sr));
    x0 = evalX(0);
    r0 = std::clamp((evalX(blk) - x0) / static_cast<double>(blk), 1e-4, 64.0);  // input frames per frame at the start
    // Pre-roll: frames before 0 on the map's start rate, over the input that
    // exists before x(0).
    const double lead = std::min(std::max(0.0, x0), static_cast<double>(e.blockSamples() + e.intervalSamples()));
    const auto pre = std::min<int64_t>(static_cast<int64_t>(std::floor(lead / r0)), 4 * static_cast<int64_t>(e.blockSamples()));
    q = -pre;
    const auto base = static_cast<int64_t>(std::floor(xq(q)));
    // Start-up input: to where the map is one output latency in (the engine
    // infers its starting rate from it), plus the input latency.
    const int64_t seekRaw = static_cast<int64_t>(std::llround(xq(q + outLat) + inLat)) - base;
    const int seekLength = static_cast<int>(gl::clampSafe<int64_t>(seekRaw, inLat, kMaxStreamGive));
    e.outputSeek(PaddedIn{in, n, base}, seekLength);
    fed = base + seekLength;  // input frames given to the engine so far
    scratch.assign(static_cast<size_t>(nch), std::vector<float>(static_cast<size_t>(blk), 0.0f));
    sp.resize(static_cast<size_t>(nch));
    for (int c = 0; c < nch; ++c) sp[static_cast<size_t>(c)] = scratch[static_cast<size_t>(c)].data();
    at.resize(static_cast<size_t>(nch));
  }
  double evalX(int64_t k) const { return clampFinite(x(k), -1e12, 1e12, 0.0); }
  double xq(int64_t k) const { return k < 0 ? std::clamp(x0 + static_cast<double>(k) * r0, -1e12, 1e12) : evalX(k); }
  bool finished() const { return len <= 0 || q >= len; }
  int64_t done() const { return std::max<int64_t>(0, std::min(q, len)); }
  // The engine emits frame q + m + outLat's analysis once it has been fed up
  // to that frame's input position plus its input latency: feeding from the
  // map at that future frame keeps every frame where the map puts it (also
  // under tempo changes).
  void run() {
    if (finished()) return;
    // Pre-roll blocks end at 0, so no block straddles it.
    const int64_t m = q < 0 ? std::min(blk, -q) : std::min(blk, len - q);
    const auto want = static_cast<int64_t>(std::llround(xq(q + m + outLat) + inLat));
    const int64_t give = std::clamp<int64_t>(want - fed, 0, kMaxStreamGive);
    float* const* dst = sp.data();
    if (q < 0) {
      e.process(PaddedIn{in, n, fed}, static_cast<int>(give), OutView{sp.data(), 0}, static_cast<int>(m));
    } else {
      e.process(PaddedIn{in, n, fed}, static_cast<int>(give), OutView{out, q}, static_cast<int>(m));
      for (int c = 0; c < nch; ++c) at[static_cast<size_t>(c)] = out[c] + q;
      dst = at.data();
    }
    const double lead = guard.lead(midPerOut);
    const int64_t q1 = q;
    guard.apply(dst, nch, static_cast<int>(m), [&](int i) {
      const double p = xq(q1 + i + static_cast<int64_t>(std::lround(lead)));
      return level.over(p - guard.window(), p);
    });
    fed = std::max(fed + give, want);
    q += m;
  }

  const float* const* in;
  int nch;
  int64_t n;
  float* const* out;
  int64_t len;
  Map x;
  double midPerOut;
  Spectral e;
  Guard guard;
  const SourceLevel level;
  int inLat = 0, outLat = 0;
  int64_t blk = 16;
  double x0 = 0, r0 = 1;
  int64_t q = 0, fed = 0;
  std::vector<std::vector<float>> scratch;
  std::vector<float*> sp, at;
};

// Renders frames [0, len) of one continuous stretch whose frame q plays
// input position x(q) (non-decreasing; x(0) may lie inside the input).
// The engine starts before frame 0 on the input that leads into x(0) (up to
// one block and hop of it, silence before the input's start), so frame 0 is
// already settled, and it is fed at its real latency all the way: frame q
// is centred on x(q). Past the input's end it reads silence (its tail).
// `out` must hold len frames; progress reports finished frames. sr: the
// rate of the input's frames; outRate: the rate after the pitch resampler.
void stream(const float* const* in, int nch, int64_t n, float* const* out, int64_t len, double sr, double outRate, const Map& x,
            const Progress* pr, double midPerOut = 1.0) {
  if (len <= 0) return;
  StreamRun s(in, nch, n, out, len, sr, outRate, x, midPerOut);
  while (!s.finished()) {
    s.run();
    if (s.q > 0 && pr && *pr) (*pr)(s.q);
  }
}

// Stretch with pitch: the engine renders an intermediate signal on a time
// line `pitch` times as long (its frame q plays at output time q / pitch),
// which band-limited resampling brings back to the output length, raising
// the pitch by `pitch`. `srcAt` maps output frames to input positions. sr:
// the input's rate; outRate: the output's (`pitch` carries their ratio).
// K-61: tonal: a low monophonic sound being slowed down (LowTonal.h) runs on
// that stretch instead of the spectral one; the pitch step is the same.
void stretchPitched(const float* const* in, int nch, int64_t n, float* const* out, int64_t outLen, double sr, double outRate, double pitch,
                    const Map& srcAt, const Progress* pr, bool tonal = false) {
  if (outLen <= 0 || nch <= 0 || n <= 0) return;
  sr = safeSampleRate(sr);
  outRate = safeSampleRate(outRate);
  pitch = clampFinite(pitch, 1.0 / 16.0, 16.0, 1.0);
  if (std::fabs(pitch - 1.0) < 1e-12) {
    if (tonal)
      lowTonalStream(in, nch, n, out, outLen, sr, srcAt, pr);
    else
      stream(in, nch, n, out, outLen, sr, outRate, srcAt, pr);
    return;
  }
  const SincTable& t = sincTable(Quality::Offline);
  const int hw = pitch::reach(pitch, t) + 1;
  const double midEst = std::ceil(static_cast<double>(outLen) * pitch) + static_cast<double>(hw) + 2.0;
  if (!std::isfinite(midEst) || midEst <= 0 || midEst > static_cast<double>(kMaxMidFrames)) {
    throw std::bad_alloc();
  }
  const auto midLen = static_cast<int64_t>(midEst);
  std::vector<std::vector<float>> mid(static_cast<size_t>(nch), std::vector<float>(static_cast<size_t>(midLen), 0.0f));
  std::vector<float*> mp(static_cast<size_t>(nch));
  for (int c = 0; c < nch; ++c) mp[static_cast<size_t>(c)] = mid[static_cast<size_t>(c)].data();
  // Intermediate frame q plays at output time q / pitch.
  const Map midAt = [&](int64_t q) {
    const double tq = static_cast<double>(q) / pitch;
    const auto j = static_cast<int64_t>(std::floor(tq));
    const double a = srcAt(j);
    return a + (tq - static_cast<double>(j)) * (srcAt(j + 1) - a);
  };
  // The resampler follows the engine as it goes: output frame j reads
  // intermediate frames up to j · pitch + hw.
  int64_t done = 0;
  auto resampleTo = [&](int64_t upTo) {
    upTo = gl::clampSafe<int64_t>(upTo, done, outLen);
    for (int64_t j = done; j < upTo; ++j) {
      const double p = static_cast<double>(j) * pitch;
      if (nch == 2)
        readSinc2(mp[0], mp[1], midLen, p, pitch, t, out[0][j], out[1][j]);
      else
        for (int c = 0; c < nch; ++c) out[c][j] = readSinc(mp[static_cast<size_t>(c)], midLen, p, pitch, t);
    }
    if (upTo > done && pr && *pr) (*pr)(upTo);
    done = std::max(done, upTo);
  };
  const Progress midProgress = [&](int64_t midDone) {
    if (midDone >= midLen) return;  // the end: below
    resampleTo(static_cast<int64_t>(std::floor((static_cast<double>(midDone) - hw) / pitch)));
  };
  if (tonal)
    lowTonalStream(in, nch, n, mp.data(), midLen, sr, midAt, pr ? &midProgress : nullptr);
  else
    stream(in, nch, n, mp.data(), midLen, sr, outRate, midAt, pr ? &midProgress : nullptr, pitch);
  resampleTo(outLen);
}

// ------------------------------------------------------------- Rubber Band (J-157)

using RubberBand::RubberBandStretcher;

// Rubber Band reports to cerr unless it has a logger: nothing is reported
// (its warnings concern extreme ratios, which Gridline clamps; no I/O on the
// audio thread).
struct QuietLog final : RubberBandStretcher::Logger {
  void log(const char*) override {}
  void log(const char*, double) override {}
  void log(const char*, double, double) override {}
};
std::shared_ptr<RubberBandStretcher::Logger> quietLog() {
  static const auto l = std::make_shared<QuietLog>();
  return l;
}
// The R3 ("finer") engine with its standard window and the other options the
// rubberband command line uses with -3 (channels apart, formants shifted).
constexpr RubberBandStretcher::Options kRbOffline = RubberBandStretcher::OptionProcessOffline | RubberBandStretcher::OptionEngineFiner;
// Realtime voices bend their pitch: the high-consistency pitch method keeps a
// bend through 1:1 free of the click the engine's switch of method there makes.
constexpr RubberBandStretcher::Options kRbRealtime =
    RubberBandStretcher::OptionProcessRealTime | RubberBandStretcher::OptionEngineFiner | RubberBandStretcher::OptionPitchHighConsistency;
// Input around an offline render: up to this much before its start (the
// engine starts on the audio that leads in) and after its end (the last
// frames are not the engine's flush).
constexpr double kRbContextSec = 0.25;
constexpr double kRbMinRate = 1.0 / 32.0;  // input frames per output frame (x32 slower at most)
std::atomic<int64_t> gRbFed{0};            // J-170: rubberBandFramesFed()

// Renders frames [0, len) whose frame q plays input position x(q) (as
// stream()), at frequency ratio `pitch`, with Rubber Band's offline engine.
// A constant rate is one time ratio; any other map becomes a key frame map
// (one key frame per 50 ms of output) that the engine follows. Output frame 0
// is input position x(0): the engine starts `pre` frames earlier on the input
// that leads in, and those frames are dropped. Frames it does not reach stay
// as they are (the callers clear `out`). sr: the input's rate (its windows
// are seconds of the input).
void rubberStream(const float* const* in, int nch, int64_t n, float* const* out, int64_t len, double sr, double pitch, const Map& x,
                  const Progress* pr) {
  if (len <= 0 || nch <= 0 || n <= 0 || !in || !out || !x) return;
  sr = safeSampleRate(sr);
  pitch = clampFinite(pitch, 1.0 / 16.0, 16.0, 1.0);
  auto evalX = [&](int64_t q) { return clampFinite(x(q), -1e12, 1e12, 0.0); };
  const int64_t blk = std::min<int64_t>(len, std::max<int64_t>(16, static_cast<int64_t>(0.01 * sr)));
  const double x0 = evalX(0), xe = std::max(x0, evalX(len));
  const double r0 = std::clamp((evalX(blk) - x0) / static_cast<double>(blk), kRbMinRate, 32.0);
  const double re = std::clamp((xe - evalX(len - blk)) / static_cast<double>(blk), kRbMinRate, 32.0);
  // One rate? (A clip at a fixed speed; a tempo-mapped clip is not.)
  bool affine = true;
  for (int k = 1; k < 16 && affine; ++k) {
    const int64_t q = len * k / 16;
    affine = std::fabs(evalX(q) - (x0 + (xe - x0) * static_cast<double>(q) / static_cast<double>(len))) < 0.25;
  }
  const double ctx = kRbContextSec * sr;
  const auto base = static_cast<int64_t>(std::floor(x0 - std::min(std::max(0.0, x0), ctx)));  // first input frame fed
  const int64_t maxInLen = std::max<int64_t>(n, len) * 32 + static_cast<int64_t>(2.0 * ctx) + 65536;
  const int64_t rawEnd = static_cast<int64_t>(std::ceil(xe + ctx));
  const int64_t inEnd = std::min<int64_t>(rawEnd, base + maxInLen);
  const int64_t inLen = std::max<int64_t>(1, inEnd - base);
  const auto pre = std::max<int64_t>(0, static_cast<int64_t>(std::llround((x0 - static_cast<double>(base)) / r0)));  // engine frames before frame 0
  // The whole input at one ratio (affine), or the key frames: x(q) - base
  // plays at engine frame pre + q; the context after the end at its rate.
  const double rate = (xe - x0) / static_cast<double>(len);
  const double total = static_cast<double>(pre + len) + std::max(0.0, static_cast<double>(inEnd) - xe) / re;
  const double ratio = clampFinite(affine ? 1.0 / std::max(kRbMinRate, rate) : total / static_cast<double>(inLen), 1.0 / 32.0, 32.0, 1.0);
  RubberBandStretcher rb(static_cast<size_t>(std::lround(sr)), static_cast<size_t>(nch), quietLog(), kRbOffline, ratio, pitch);
  if (!affine) {
    std::map<size_t, size_t> keys;
    // (Much denser key frames, a few ms apart, make the engine drift.)
    const auto step = std::max<int64_t>(64, static_cast<int64_t>(0.05 * sr));
    int64_t lastIn = 0, lastOut = 0;
    for (int64_t q = 0;; q = std::min(len, q + step)) {
      const int64_t i = static_cast<int64_t>(std::llround(evalX(q))) - base, o = pre + q;
      if (i > lastIn && o > lastOut) keys[static_cast<size_t>(i)] = static_cast<size_t>(o), lastIn = i, lastOut = o;
      if (q >= len) break;
    }
    if (!keys.empty()) rb.setKeyFrameMap(keys);
  }
  constexpr int kChunk = 4096;
  rb.setMaxProcessSize(kChunk);
  std::vector<std::vector<float>> buf(static_cast<size_t>(nch), std::vector<float>(kChunk, 0.0f)), got = buf;
  std::vector<float*> bp(static_cast<size_t>(nch)), gp(static_cast<size_t>(nch));
  for (int c = 0; c < nch; ++c) bp[static_cast<size_t>(c)] = buf[static_cast<size_t>(c)].data(), gp[static_cast<size_t>(c)] = got[static_cast<size_t>(c)].data();
  // Input frames [base + at, + m) into buf (silence outside the input).
  auto fill = [&](int64_t at, int m) {
    for (int c = 0; c < nch; ++c)
      for (int i = 0; i < m; ++i) {
        const int64_t k = base + at + i;
        const float sv = k >= 0 && k < n ? in[c][k] : 0.0f;
        buf[static_cast<size_t>(c)][static_cast<size_t>(i)] = std::isfinite(sv) ? sv : 0.0f;
      }
  };
  // The offline engine studies the whole input before it renders it.
  for (int64_t at = 0; at < inLen; at += kChunk) {
    const int m = static_cast<int>(std::min<int64_t>(kChunk, inLen - at));
    fill(at, m);
    rb.study(bp.data(), static_cast<size_t>(m), at + m >= inLen);
  }
  int64_t made = 0;  // engine frames retrieved (engine frame pre is output frame 0)
  const int64_t want = pre + len;
  auto drain = [&] {
    int av = 0;
    while (made < want && (av = static_cast<int>(rb.available())) > 0) {
      const auto k = static_cast<int64_t>(rb.retrieve(gp.data(), static_cast<size_t>(std::min(av, kChunk))));
      if (k <= 0) break;
      const int64_t a = std::max(made, pre), b = std::min(made + k, want);
      for (int c = 0; c < nch; ++c)
        for (int64_t j = a; j < b; ++j) {
          const int64_t oi = j - pre;
          if (oi >= 0 && oi < len) out[c][oi] = got[static_cast<size_t>(c)][static_cast<size_t>(j - made)];
        }
      made += k;
      if (b > a && pr && *pr) (*pr)(b - pre);
    }
  };
  // The engine moves its rate toward the key frames once per process call:
  // a key frame map needs short calls (256 frames or less) to be followed
  // closely; 4096-frame calls trailed it by up to 90 ms.
  const int64_t feed = affine ? kChunk : 256;
  for (int64_t at = 0; at < inLen && made < want; at += feed) {
    const int m = static_cast<int>(std::min<int64_t>(feed, inLen - at));
    fill(at, m);
    rb.process(bp.data(), static_cast<size_t>(m), at + m >= inLen);
    drain();
  }
}

// Resample mode: read at the mapped positions, the cutoff following the local rate.
void resampleMapped(const float* const* in, int nch, int64_t n, float* const* out, int64_t outLen, const Map& srcAt) {
  if (!in || !out || nch <= 0 || n <= 0 || outLen <= 0 || !srcAt) return;
  const SincTable& t = sincTable(Quality::Offline);
  for (int64_t j = 0; j < outLen; ++j) {
    const double p = finiteOr(srcAt(j), -1.0);
    const double p1 = finiteOr(srcAt(j + 1), p);
    const double r = std::max(1e-6, p1 - p);
    if (nch == 2)
      readSinc2(in[0], in[1], n, p, r, t, out[0][j], out[1][j]);
    else
      for (int c = 0; c < nch; ++c) out[c][j] = readSinc(in[c], n, p, r, t);
  }
}

}  // namespace

// ------------------------------------------------------------- modes

const char* modeName(Mode m) { return m == Mode::Resample ? "Resample" : m == Mode::RubberBand ? "Rubber Band" : "Stretch"; }

const char* modeHint(Mode m) {
  switch (m) {
    case Mode::Resample: return "Resample: pitch and speed change together, like a turntable";
    case Mode::RubberBand: return "Rubber Band R3: sharper drums and transients, more CPU";
    default: return "Stretch: Gridline's engine, smooth on sustained sounds";
  }
}

Mode modeOf(double v) {
  if (!std::isfinite(v)) return Mode::Resample;
  const long i = std::lround(std::clamp(v, -1.0, 1e6));
  if (i <= 0) return Mode::Resample;
  return i < static_cast<long>(Mode::Count) ? static_cast<Mode>(i) : kStretch;
}

Mode modeFromFl(int code) {
  switch (code) {
    case 0: return Mode::Resample;
    case 2:   // e3 mono
    case 8:   // e2 mono
      return Mode::Mono;
    case 9:   // e2 speech
      return Mode::Voice;
    case 3:   // slice stretch
    case 4:   // slice map
      return Mode::Beats;
    case 7:   // e2 transient
      return Mode::Transient;
    case -2:  // stretch pro
      return Mode::Formant;
    default:  // -1 stretch, 1 e3 generic, 5 auto, 6 e2 generic, unknown
      return Mode::Auto;
  }
}

int flCodeOf(Mode m) {
  switch (m) {
    case Mode::Resample: return 0;
    case Mode::Mono: return 2;       // e3 mono
    case Mode::Transient: return 7;  // e2 transient
    case Mode::Formant: return -2;   // stretch pro
    case Mode::Voice: return 9;      // e2 speech
    case Mode::Beats: return 3;      // slice stretch
    default: return -1;              // stretch (also Rubber Band, which FL does not have)
  }
}

// ------------------------------------------------------------- onsets

std::vector<int64_t> detectOnsets(const float* x, int64_t n, double sr, double sensitivity) {
  std::vector<int64_t> res;
  if (!x || n < 64 || !std::isfinite(sr) || sr <= 0) return res;
  sr = safeSampleRate(sr);
  sensitivity = clampFinite(sensitivity, 0.0, 1.0, 0.5);
  // 1 ms RMS envelope; an onset is a jump of the short-term level over the
  // level just before it (percussive attacks), confirmed by a high-frequency
  // energy rise (so slow swells and vibrato do not count).
  const auto w = std::max<int64_t>(1, static_cast<int64_t>(0.001 * sr));
  const int64_t m = n / w;
  std::vector<double> env(static_cast<size_t>(m)), hf(static_cast<size_t>(m));
  double prev = 0;
  for (int64_t k = 0; k < m; ++k) {
    double e = 0, h = 0;
    for (int64_t i = k * w; i < (k + 1) * w; ++i) {
      const double v = x[i];
      e += v * v;
      const double d = v - prev;
      h += d * d;
      prev = v;
    }
    env[static_cast<size_t>(k)] = std::sqrt(e / static_cast<double>(w));
    hf[static_cast<size_t>(k)] = std::sqrt(h / static_cast<double>(w));
  }
  // Thresholds: sensitivity 0 … 1 → level jump 18 … 6 dB within 5 ms.
  sensitivity = std::clamp(sensitivity, 0.0, 1.0);
  const double jump = std::pow(10.0, (18.0 - 12.0 * sensitivity) / 20.0);
  double peak = 0;
  for (double v : env) peak = std::max(peak, v);
  const double floor = peak * std::pow(10.0, -45.0 / 20.0) + 1e-9;
  int64_t last = -1000000;
  for (int64_t k = 26; k + 6 < m; ++k) {
    // Level before: the mean over the 10 ms ending 1 ms before; after: the max over the next 5 ms.
    double before = 0, hfBefore = 0;
    for (int64_t j = k - 11; j < k - 1; ++j) before += env[static_cast<size_t>(j)], hfBefore += hf[static_cast<size_t>(j)];
    before /= 10, hfBefore /= 10;
    double after = 0, hfAfter = 0;
    for (int64_t j = k; j < k + 5; ++j) after = std::max(after, env[static_cast<size_t>(j)]), hfAfter = std::max(hfAfter, hf[static_cast<size_t>(j)]);
    if (after < floor || after < jump * (before + 1e-9) || hfAfter < jump * 0.7 * (hfBefore + 1e-9)) continue;
    // J-140: the attack must also rise clearly above the loudest moment of the
    // 25 ms before (longer than one period down to 40 Hz): every pulse of a
    // low, buzzy tone (bass, voice, pulse waves) jumped over the mean level
    // and was taken for a new hit, chopping sustained notes into 30 ms pieces.
    double peakBefore = 0;
    for (int64_t j = k - 26; j < k - 1; ++j) peakBefore = std::max(peakBefore, env[static_cast<size_t>(j)]);
    if (after < std::sqrt(jump) * peakBefore) continue;
    if (k - last < 30) continue;  // 30 ms apart at least
    // Attack start: the first sample of block k−1 … k+4 whose level passes
    // 10 % of the post-onset level (1 ms early, so nothing is cut).
    int64_t at = k * w;
    const double thr = before + 0.1 * (after - before);
    for (int64_t i = (k - 1) * w; i < (k + 5) * w && i < n; ++i)
      if (std::fabs(x[i]) > thr) {
        at = i;
        break;
      }
    at = std::max<int64_t>(0, at - w);
    res.push_back(at);
    last = k;
    k += 5;
  }
  return res;
}

// ------------------------------------------------------------- offline API

void process(const float* const* in, int nch, int64_t n, float* const* out, int64_t outLen, double sr, const Settings& s) {
  if (!out || outLen <= 0 || nch <= 0) return;
  for (int c = 0; c < nch; ++c)
    if (!out[c]) return;
  for (int c = 0; c < nch; ++c) std::fill(out[c], out[c] + outLen, 0.0f);
  if (!in || n <= 0) return;
  for (int c = 0; c < nch; ++c)
    if (!in[c]) return;
  sr = safeSampleRate(sr);
  const double rate = static_cast<double>(n) / static_cast<double>(outLen);
  if (s.mode == Mode::Resample) {
    if (nch == 2)
      pitch::resample2(in[0], in[1], n, 0.0, rate, out[0], out[1], outLen, Quality::Offline);
    else
      for (int c = 0; c < nch; ++c) resample(in[c], n, 0.0, rate, out[c], outLen);
    return;
  }
  const double p = clampFinite(s.pitch, 1.0 / 16.0, 16.0, 1.0);
  if (outLen == n && std::fabs(p - 1.0) < 1e-9) {
    for (int c = 0; c < nch; ++c) std::copy(in[c], in[c] + n, out[c]);
    return;
  }
  const Map at = [rate](int64_t j) { return static_cast<double>(j) * rate; };
  if (s.mode == Mode::RubberBand)
    rubberStream(in, nch, n, out, outLen, sr, p, at, nullptr);
  else
    stretchPitched(in, nch, n, out, outLen, sr, sr, p, at, nullptr);
}

void processMapped(const float* const* in, int nch, int64_t n, float* const* out, int64_t outLen, double sr, const Settings& s,
                   const std::function<double(int64_t)>& srcAt) {
  if (!out || outLen <= 0 || nch <= 0) return;
  for (int c = 0; c < nch; ++c)
    if (!out[c]) return;
  for (int c = 0; c < nch; ++c) std::fill(out[c], out[c] + outLen, 0.0f);
  if (!in || n <= 0 || !srcAt) return;
  for (int c = 0; c < nch; ++c)
    if (!in[c]) return;
  sr = safeSampleRate(sr);
  if (s.mode == Mode::Resample) {
    resampleMapped(in, nch, n, out, outLen, srcAt);
    return;
  }
  const double p = clampFinite(s.pitch, 1.0 / 16.0, 16.0, 1.0);
  if (s.mode == Mode::RubberBand)
    rubberStream(in, nch, n, out, outLen, sr, p, srcAt, nullptr);
  else
    stretchPitched(in, nch, n, out, outLen, sr, sr, p, srcAt, nullptr);
}

// ------------------------------------------------------------- pieces (0.7.8)

struct MappedStream::Impl {
  std::vector<const float*> in;
  std::vector<float*> out;
  std::unique_ptr<StreamRun> run;
};

MappedStream::MappedStream(const float* const* in, int nch, int64_t n, float* const* out, int64_t outLen, double sr,
                           std::function<double(int64_t)> srcAt)
    : impl_(std::make_unique<Impl>()), len_(std::max<int64_t>(0, outLen)) {
  if (!out || len_ <= 0 || nch <= 0) return;
  for (int c = 0; c < nch; ++c)
    if (!out[c]) return;
  impl_->out.assign(out, out + nch);
  for (int c = 0; c < nch; ++c) std::fill(out[c], out[c] + len_, 0.0f);
  if (!in || n <= 0 || !srcAt) return;  // (silence, as processMapped)
  for (int c = 0; c < nch; ++c)
    if (!in[c]) return;
  impl_->in.assign(in, in + nch);
  sr = safeSampleRate(sr);
  impl_->run = std::make_unique<StreamRun>(impl_->in.data(), nch, n, impl_->out.data(), len_, sr, sr, std::move(srcAt));
}

MappedStream::~MappedStream() = default;

void MappedStream::renderTo(int64_t frames) {
  StreamRun* r = impl_->run.get();
  if (!r) return;
  frames = std::min(frames, len_);
  while (!r->finished() && r->done() < frames) r->run();
  if (r->finished()) impl_->run.reset();  // (the engine's memory goes as soon as it is done)
}

int64_t MappedStream::done() const { return impl_->run ? impl_->run->done() : len_; }

// ------------------------------------------------------------- rendered clips

namespace {

struct Job {
  std::weak_ptr<RenderedClip> clip;
  ClipRequest req;
  TempoMap map;  // own copy (the request's pointer is not kept)
  bool hasMap = false;
};

void renderInto(RenderedClip& rc, const ClipRequest& r) {
  if (!r.sample || r.sample->frames() < 2 || r.frames <= 0) return;
  if (!std::isfinite(r.rate) || r.rate <= 0) return;
  const Sample& s = *r.sample;
  if (!std::isfinite(s.sampleRate) || s.sampleRate <= 0) return;
  const double sr = safeSampleRate(s.sampleRate);
  const double outRate = safeSampleRate(r.rate);
  const double srcStart = finiteOr(r.srcStart, 0.0);
  const double srcEnd = finiteOr(r.srcEnd, 0.0);
  const double speed = clampFinite(r.speed, 1e-4, 64.0, 1.0);
  const double pitch = clampFinite(r.pitch, 1.0 / 16.0, 16.0, 1.0);
  const double secPerTick = finiteOr(r.secPerTick, 0.0);
  const double startTick = finiteOr(r.startTick, 0.0);
  const double startSec = finiteOr(r.startSec, 0.0);
  const double warpBase = finiteOr(r.warpBase, 0.0);
  const auto total = static_cast<int64_t>(s.frames());
  // Source window in frames; reversed clips read the reversed sample.
  const auto a1 = gl::clampSafe<int64_t>(static_cast<int64_t>(std::floor(srcStart * sr)), 0, total);
  const auto b1 = gl::clampSafe<int64_t>(static_cast<int64_t>(std::ceil(srcEnd * sr)), a1, total);
  // rc.L / rc.R are sized (and silent) already: the audio thread may read
  // them up to rc.readyFrames while this runs.
  if (b1 - a1 <= 1 || rc.frames() <= 0) return;
  // Context on both sides of the window (up to 0.25 s of the audio before
  // the clip's start and after its end): the stream starts on the audio that
  // leads into the clip and does not run out of input at its end.
  const auto ctx = static_cast<int64_t>(0.25 * sr);
  const int64_t a = std::max<int64_t>(0, a1 - ctx), b = std::min(total, b1 + ctx);
  const int64_t n = b - a;
  if (n <= 1) return;
  // Clip seconds are measured on the unreversed sample: playback time u reads
  // source second srcStart + u·speed; reversed, frame f maps to last − f.
  std::vector<float> L(static_cast<size_t>(n)), R(static_cast<size_t>(n));
  for (int64_t i = 0; i < n; ++i) {
    const int64_t k = r.reverse ? (total - 1 - (a + i)) : a + i;
    const auto kk = static_cast<size_t>(gl::clampSafe<int64_t>(k, 0, total - 1));
    L[static_cast<size_t>(i)] = s.left[kk];
    R[static_cast<size_t>(i)] = s.right[kk];
  }
  const float* in[2] = {L.data(), R.data()};
  const int nch = s.mono() ? 1 : 2;
  const double toSrc = sr / outRate;  // source frames per output frame at speed 1
  // Output frame j plays frame srcAt(j) of the window.
  std::function<double(int64_t)> srcAt;
  const double offset = srcStart * sr - static_cast<double>(a);
  if (!r.warp.empty()) {  // K-85: through the warp markers
    const std::vector<WarpPoint> wp = r.warp;
    const double base = warpBase, fa = static_cast<double>(a);
    const TempoMap* map = r.map && secPerTick > 0 ? r.map : nullptr;
    const double st = startSec, t0 = startTick, spt = secPerTick, rate = outRate, step = speed / outRate;
    srcAt = [=](int64_t j) {
      const double p = map ? (map->tickAtSeconds(st + static_cast<double>(j) / rate) - t0) * spt : static_cast<double>(j) * step;
      return warpSourceAt(wp, base + p) * sr - fa;
    };
  } else if (r.map && secPerTick > 0) {
    const TempoMap* map = r.map;
    const double st = startSec, t0 = startTick, spt = secPerTick, rate = outRate;
    srcAt = [=](int64_t j) {
      const double tick = map->tickAtSeconds(st + static_cast<double>(j) / rate);
      return offset + (tick - t0) * spt * sr;
    };
  } else {
    const double step = speed * toSrc;
    srcAt = [=](int64_t j) { return offset + static_cast<double>(j) * step; };
  }
  // Frames that hold the clip's audio: up to where the map leaves the window.
  // A clip cut inside its audio stops there (the clip's edge declicks it); a
  // clip that runs to the sound's end lets the engine's tail ring out.
  const int64_t capFrames = std::min(r.frames, rc.frames());
  const double endPos = static_cast<double>(b1 - a);
  int64_t played = capFrames;
  {
    int64_t lo = 0, hi = capFrames;
    while (lo < hi) {
      const int64_t mid = lo + (hi - lo) / 2;
      const double pos = srcAt(mid);
      if (!std::isfinite(pos) || pos >= endPos) hi = mid;
      else lo = mid + 1;
    }
    played = lo;
  }
  const int64_t len = std::min(capFrames, b1 < total ? played : capFrames);
  if (len <= 0) return;
  // The source plays at the output rate inside the stretch: a source at
  // another rate is transposed back to its own pitch.
  const double p = r.mode == Mode::Resample ? 1.0 : clampFinite(pitch * toSrc, 1.0 / 16.0, 16.0, 1.0);
  float* out[2] = {rc.L.data(), rc.R.data()};
  // Written in place; the finished part is published (readyFrames) so
  // playback uses it while the rest renders.
  int64_t published = 0;
  const Progress pr = [&](int64_t done) {
    const int64_t upTo = gl::clampSafe<int64_t>(done, 0, len);
    if (upTo <= published) return;
    if (nch == 1) std::copy(out[0] + published, out[0] + upTo, rc.R.begin() + published);
    published = upTo;
    rc.readyFrames.store(published, std::memory_order_release);
  };
  if (r.mode == Mode::Resample) {
    resampleMapped(in, nch, n, out, len, srcAt);
    pr(len);
  } else if (r.mode == Mode::RubberBand) {
    rubberStream(in, nch, n, out, len, sr, p, srcAt, &pr);
    pr(len);
  } else {
    // K-61: the input (the clip's window with its context) decides, at this clip's rate.
    const double perEngine = (finiteOr(srcAt(len), 0.0) - finiteOr(srcAt(0), 0.0)) / static_cast<double>(len) / p;
    const bool tonal = std::isfinite(perEngine) && lowTonalInRange(perEngine) && lowTonal(in, nch, n, sr);
    stretchPitched(in, nch, n, out, len, sr, outRate, p, srcAt, &pr, tonal);
    pr(len);
  }
  // K-431: pr(len) already copied mono frames [0, len) to rc.R before publishing
  // readyFrames, and [len, rc.frames()) is already zeroed; avoid writing rc.R
  // again concurrently with the audio thread.
}

std::string keyOf(const ClipRequest& r) {
  char buf[512];
  std::snprintf(buf, sizeof buf, "%p|%zu|%.9f|%.9f|%d|%d|%.12f|%.3f|%lld|%.12f|%.12f|%.6f|%.6f|", static_cast<const void*>(r.sample.get()),
                r.sample ? r.sample->frames() : 0, r.srcStart, r.srcEnd, r.reverse ? 1 : 0,
                r.mode == Mode::Resample ? 0 : r.mode == Mode::RubberBand ? 2 : 1, r.pitch, r.rate,
                static_cast<long long>(r.frames), r.speed, r.secPerTick, r.startTick, r.startSec);
  std::string key = std::string(buf) + (r.sample ? r.sample->path : std::string()) + "|" + (r.map && r.secPerTick > 0 ? r.mapKey : std::string());
  if (!r.warp.empty()) {  // K-85
    char w[64];
    std::snprintf(w, sizeof w, "|warp%.12f", r.warpBase);
    key += w;
    for (const WarpPoint& p : r.warp) {
      std::snprintf(w, sizeof w, ";%.12g,%.12g", p.w, p.s);
      key += w;
    }
  }
  return key;
}

class Renderer {
 public:
  ~Renderer() { shutdown(); }

  // J-103: queued renders are dropped and the worker joined (the clip it is rendering
  // finishes); later requests render on the calling thread. Idempotent.
  void shutdown() {
    std::vector<std::thread> ts;
    {
      std::lock_guard<std::mutex> lk(mu_);
      quit_ = true;
      pending_ -= static_cast<int>(queue_.size());
      queue_.clear();
      ts = std::move(threads_);
      threads_.clear();
    }
    work_.notify_all();
    idle_.notify_all();
    for (std::thread& t : ts) gl::threads::safeJoin(t);
  }

  RenderedClipPtr get(const ClipRequest& r, bool async) {
    if (r.frames <= 0 || r.frames > kMaxRenderClipFrames || !std::isfinite(r.rate) || r.rate <= 0) return nullptr;
    const std::string key = keyOf(r);
    std::unique_lock<std::mutex> lk(mu_);
    if (auto it = cache_.find(key); it != cache_.end())
      if (auto p = it->second.lock()) {
        if (!p->failed.load(std::memory_order_acquire)) {
          touch(key, p);
          return p;
        }
        cache_.erase(it);
      }
    auto rc = std::make_shared<RenderedClip>();
    rc->source = r.sample;
    try {
      rc->L.assign(static_cast<size_t>(r.frames), 0.0f);  // sized before anyone can read it
      rc->R.assign(rc->L.size(), 0.0f);
    } catch (const std::bad_alloc&) {
      return nullptr;
    }
    cache_[key] = rc;
    if (!async || quit_) {
      lk.unlock();
      try {
        renderInto(*rc, r);
      } catch (const std::exception&) {
        rc->failed.store(true, std::memory_order_release);
      } catch (...) {
        rc->failed.store(true, std::memory_order_release);
      }
      rc->readyFrames.store(rc->failed.load(std::memory_order_acquire) ? 0 : rc->frames(), std::memory_order_release);
      rc->ready.store(true, std::memory_order_release);
      lk.lock();
      if (!rc->failed.load(std::memory_order_acquire)) touch(key, rc);
      return rc;
    }
    Job j;
    j.clip = rc;
    j.req = r;
    if (r.map) {
      j.map = *r.map;
      j.hasMap = true;
    }
    j.req.map = nullptr;
    queue_.push_back(std::move(j));
    ++pending_;
    // K-64: a project's renders used to wait for one another on one thread (minutes on a large
    // project, all that time on realtime stretch voices): a few workers, below normal priority.
    if (threads_.size() < workerLimit() && threads_.size() < queue_.size() + static_cast<size_t>(busy_))
      threads_.emplace_back([this] { gl::threads::setName("gl-stretch");
        platform::lowerThisThreadPriority();
        loop();
      });
    lk.unlock();
    work_.notify_one();
    // Keep it alive while queued: the clip holds it; the job only a weak ref.
    lk.lock();
    touch(key, rc);
    return rc;
  }

  RenderedClipPtr find(const ClipRequest& r) {
    const std::string key = keyOf(r);
    std::lock_guard<std::mutex> lk(mu_);
    if (auto it = cache_.find(key); it != cache_.end())
      if (auto p = it->second.lock()) {
        touch(key, p);
        return p;
      }
    return nullptr;
  }

  void setFocus(double tick) { focus_.store(tick, std::memory_order_relaxed); }

  void wait() {
    std::unique_lock<std::mutex> lk(mu_);
    idle_.wait(lk, [this] { return pending_ == 0; });
  }

  void trim() {
    std::lock_guard<std::mutex> lk(mu_);
    recent_.clear();
    recentAt_.clear();
    recentBytes_ = 0;
    for (auto it = cache_.begin(); it != cache_.end();) it = it->second.expired() ? cache_.erase(it) : std::next(it);
  }

  size_t bytes() {
    std::lock_guard<std::mutex> lk(mu_);
    size_t s = 0;
    for (auto& [k, w] : cache_)
      if (auto p = w.lock()) s += (p->L.capacity() + p->R.capacity()) * sizeof(float);
    return s;
  }

 private:
  // Recently used renders stay in memory (up to kKeepBytes) so undo / redo and
  // toggling a setting back are instant.
  static constexpr size_t kKeepBytes = size_t{512} << 20;
  void touch(const std::string& key, const std::shared_ptr<RenderedClip>& p) {
    // K-64: by key, not a walk through the list: a build touches every clip's render.
    if (auto it = recentAt_.find(key); it != recentAt_.end()) {
      recentBytes_ -= sizeOf(*it->second->second);
      recent_.erase(it->second);
      recentAt_.erase(it);
    }
    recent_.emplace_front(key, p);
    recentAt_[key] = recent_.begin();
    recentBytes_ += sizeOf(*p);
    while (recentBytes_ > kKeepBytes && recent_.size() > 1) {
      recentBytes_ -= sizeOf(*recent_.back().second);
      recentAt_.erase(recent_.back().first);
      recent_.pop_back();
    }
  }
  static size_t sizeOf(const RenderedClip& c) {
    // Size of the finished render (queued ones count with their final size later).
    return (c.L.size() + c.R.size()) * sizeof(float) + 64;
  }
  void loop() {
    std::unique_lock<std::mutex> lk(mu_);
    for (;;) {
      work_.wait(lk, [this] { return quit_ || !queue_.empty(); });
      if (quit_) return;
      gl::threads::woke();  // K-142: CPU report
      // K-64: the nearest ahead of the song position first, then the rest in the order they came.
      const double focus = focus_.load(std::memory_order_relaxed);
      auto best = queue_.begin();
      double bestAt = 1e300;
      for (auto it = queue_.begin(); it != queue_.end(); ++it) {
        const double ahead = it->req.atTick - focus;
        const double at = ahead >= 0 ? ahead : 1e200;
        if (at < bestAt) bestAt = at, best = it;
      }
      Job j = std::move(*best);
      queue_.erase(best);
      std::shared_ptr<RenderedClip> rc = j.clip.lock();
      if (rc && !rc->ready.load(std::memory_order_acquire)) {
        ++busy_;
        lk.unlock();
        if (j.hasMap) j.req.map = &j.map;
        try {  // this thread must survive a clip too big for memory
          renderInto(*rc, j.req);
        } catch (const std::exception&) {
          rc->failed.store(true, std::memory_order_release);
        } catch (...) {
          rc->failed.store(true, std::memory_order_release);
        }
        rc->readyFrames.store(rc->failed.load(std::memory_order_acquire) ? 0 : rc->frames(), std::memory_order_release);
        rc->ready.store(true, std::memory_order_release);
        rc.reset();  // the clip (or the cache) owns it; never freed here while locked
        lk.lock();
        --busy_;
      }
      if (--pending_ == 0) idle_.notify_all();
    }
  }
  std::mutex mu_;
  std::condition_variable work_, idle_;
  std::deque<Job> queue_;
  int pending_ = 0;
  bool quit_ = false;
  int busy_ = 0;  // workers rendering now
  std::vector<std::thread> threads_;
  std::atomic<double> focus_{0};
  static size_t workerLimit() {
    return static_cast<size_t>(std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 4, 1, 4));
  }
  std::map<std::string, std::weak_ptr<RenderedClip>> cache_;
  std::list<std::pair<std::string, std::shared_ptr<RenderedClip>>> recent_;
  std::unordered_map<std::string, std::list<std::pair<std::string, std::shared_ptr<RenderedClip>>>::iterator> recentAt_;
  size_t recentBytes_ = 0;
};

Renderer& renderer() {
  static Renderer r;
  return r;
}

}  // namespace

RenderedClipPtr renderClip(const ClipRequest& r, bool async) {
  if (!r.sample || r.sample->frames() < 2 || !std::isfinite(r.sample->sampleRate) || r.sample->sampleRate <= 0 ||
      r.frames <= 0 || r.frames > kMaxRenderClipFrames || !std::isfinite(r.rate) || r.rate <= 0)
    return nullptr;
  sincTable(Quality::Offline);  // built here, not on the worker's first job under a lock
  return renderer().get(r, async);
}

RenderedClipPtr findRenderedClip(const ClipRequest& r) {
  if (!r.sample || r.sample->frames() < 2 || !std::isfinite(r.sample->sampleRate) || r.sample->sampleRate <= 0 ||
      r.frames <= 0 || r.frames > kMaxRenderClipFrames || !std::isfinite(r.rate) || r.rate <= 0)
    return nullptr;
  return renderer().find(r);
}

void waitForPendingRenders() { renderer().wait(); }
void setRenderFocus(double tick) { renderer().setFocus(tick); }
void shutdownClipRenderer() { renderer().shutdown(); }
void trimClipCache() { renderer().trim(); }
size_t clipCacheBytes() { return renderer().bytes(); }

// ------------------------------------------------------------- realtime voice

// A voice's big buffers: sized for the top of its range (speed 8, pitch 8: over a megabyte per
// channel) and reached only as far as the rate being played. K-45: a project has one voice per clip
// that may need one, thousands of them, most never playing: pages nothing reached take no memory.
class VoiceBuffer {
 public:
  VoiceBuffer() = default;
  VoiceBuffer(const VoiceBuffer&) = delete;
  VoiceBuffer& operator=(const VoiceBuffer&) = delete;
  ~VoiceBuffer() { release(); }
  void allocate(size_t frames) {  // (zeroed; UI thread)
    release();
    frames = std::max<size_t>(1, frames);
    p_ = static_cast<float*>(platform::zeroedPages(frames * sizeof(float)));
    if (!p_) throw std::bad_alloc();
    n_ = frames;
  }
  void release() {
    platform::releasePages(p_, n_ * sizeof(float));
    p_ = nullptr;
    n_ = 0;
  }
  float* data() { return p_; }
  const float* data() const { return p_; }
  float* begin() { return p_; }
  float& operator[](size_t i) { return p_[i]; }

 private:
  float* p_ = nullptr;
  size_t n_ = 0;
};

struct Voice::Impl {
  Spectral engine{kSeed};
  Guard guard;
  int channels = 2;
  double sampleRate = 44100;
  double maxPitch = 8, minPitch = 0.125, maxSpeed = 8;
  // Engine output (before the pitch resampler): frames [0, filled) of mid,
  // read at fractional position `pos`. Compacted as it is consumed.
  VoiceBuffer mid[2];
  int64_t filled = 0;
  double pos = 0;
  double inAcc = 0;          // fractional input frames owed to the engine
  VoiceBuffer in[2];         // reader scratch
  int inCap = 0, midCap = 0;
  // Pitch glide: two one-pole stages on the log pitch, per output frame, so
  // a pitch change (automation, a new block's value) never steps.
  static constexpr double kGlideSec = 0.006;  // time constant per stage
  double glideCoef = 1;
  double glide[2] = {0, 0};
  bool glideSet = false;
  static constexpr int kChunk = 256;  // engine output frames per process call (the stream never depends on the caller's blocks)
  // Source energy for the guard: one sum per Guard::kSub input frames read
  // since start(), the last srcCap of them kept; mid frame `filled` plays
  // input position midSrc (frame 0 plays the first input frame read).
  std::vector<double> srcE;
  int64_t srcCap = 1, inRead = 0;
  double srcCur = 0;
  double midSrc = 0;
  double midPerOut = 1;  // the pitch being played (engine frames per output frame)
  // J-157: Rubber Band's realtime engine (Engine::RubberBand). It is fed one
  // chunk of input (kChunk output frames' worth) whenever its output runs
  // dry, so the chunks it sees never depend on the callers' blocks; its start
  // delay is dropped. The pitch glides per chunk (its resampler smooths the
  // steps).
  Engine kind = Engine::Stretch;
  std::unique_ptr<RubberBandStretcher> rb;
  int rbPad = 0;              // the engine's preferred start pad at pitch 1 (input frames)
  int64_t rbSkip = 0;         // engine output frames still to drop
  double rbRatio = 0, rbPitch = 0;
  std::vector<float> rbDump[2];
  static constexpr int kRbDump = 1024;
  // J-170: pre-roll frames start() has not fed yet (startLater), the frames
  // fed since the stream began, and what its start-up needs in all (estimate).
  int rbPreLeft = 0;
  int64_t rbFed = 0, rbNeed = 0;
  // K-64: the Stretch engine's pre-roll still to run (startLater): the mid frames up to `pos`.
  bool stPre = false;
  double stPerMid = 1;
  bool spread = false;  // K-64: prepare(..., spread)

  void rbSet(double speed, double pitch) {
    if (!rb) return;
    speed = clampFinite(speed, 0.0, maxSpeed, 1.0);
    pitch = clampFinite(pitch, minPitch, maxPitch, 1.0);
    const double ratio = 1.0 / std::max(kRbMinRate, speed);
    if (ratio != rbRatio) rb->setTimeRatio(ratio), rbRatio = ratio;
    if (pitch != rbPitch) rb->setPitchScale(pitch), rbPitch = pitch;
  }
  // Gives the engine k input frames from the reader (none: silence), k <= inCap.
  void rbFeed(Reader rd, void* ctx, int k) {
    if (!rb || k <= 0 || inCap <= 0) return;
    k = std::min(k, inCap);
    float* d[2] = {in[0].data(), in[1].data()};
    if (rd) {
      rd(ctx, d, k);
    } else {
      std::fill(in[0].begin(), in[0].begin() + k, 0.0f);
      std::fill(in[1].begin(), in[1].begin() + k, 0.0f);
    }
    const float* ip[2] = {in[0].data(), in[1].data()};
    rb->process(ip, static_cast<size_t>(k), false);
    rbFed += k;
    if (rd) gRbFed.fetch_add(k, std::memory_order_relaxed);  // (sound only: not the silent start pads)
  }
  // J-170: feeds the pre-roll start() would have fed (chunk by chunk, the
  // same chunks), about `budget` frames of it; returns the budget left.
  int rbPre(Reader rd, void* ctx, int budget) {
    if (!rb || inCap <= 0) return budget;
    while (rbPreLeft > 0 && budget > 0) {
      const int k = std::min(rbPreLeft, inCap);
      rbFeed(rd, ctx, k);
      rbDrop();
      rbPreLeft -= k;
      budget -= k;
    }
    return budget;
  }
  bool rbReady() const { return rb && rbPreLeft == 0 && rbSkip == 0 && rb->available() > 0; }
  // One step of the dry loop of rbRender(): the next chunk of input, at the gliding pitch.
  int rbStep(Reader rd, void* ctx, double speed, double target) {
    rbSet(speed, glideBy(target, kChunk));
    inAcc += std::max(kRbMinRate, speed) * kChunk;
    const int k = gl::clampSafe(static_cast<int>(std::floor(inAcc)), 0, inCap);
    inAcc -= k;
    rbFeed(rd, ctx, k);
    return k;
  }
  // Drops what the engine has of the frames still to skip.
  void rbDrop() {
    if (!rb) return;
    while (rbSkip > 0) {
      const int av = static_cast<int>(rb->available());
      if (av <= 0) return;
      float* o[2] = {rbDump[0].data(), rbDump[1].data()};
      const auto k = static_cast<int64_t>(rb->retrieve(o, static_cast<size_t>(std::min<int64_t>({av, rbSkip, kRbDump}))));
      if (k <= 0) return;
      rbSkip -= k;
    }
  }
  // One glide step of `frames` output frames towards `target` (log pitch).
  double glideBy(double target, int frames) {
    const double a = 1.0 - std::pow(1.0 - glideCoef, frames);
    glide[0] += (target - glide[0]) * a, glide[1] += (glide[0] - glide[1]) * a;
    if (std::fabs(glide[0] - target) < 1e-9 && std::fabs(glide[1] - target) < 1e-9) glide[0] = glide[1] = target;
    return std::exp(glide[1]);
  }
  void rbRender(float* const* out, int n, double speed, double pitch, Reader rd, void* ctx) {
    if (!rb || !out || !out[0] || (channels == 2 && !out[1]) || n <= 0) return;
    rbPre(rd, ctx, std::numeric_limits<int>::max());  // J-170: what startLater() left of the pre-roll
    const double target = std::log(pitch);
    if (!glideSet) glide[0] = glide[1] = target, glideSet = true;
    rbSet(speed, rbPitch > 0 ? rbPitch : pitch);
    int done = 0;
    int drySteps = 0;
    constexpr int kMaxDrySteps = 512;
    while (done < n) {
      rbDrop();
      const int av = rbSkip > 0 ? 0 : static_cast<int>(rb->available());
      if (av < 0) break;
      if (av > 0) {
        float* o[2] = {out[0] + done, channels == 2 ? out[1] + done : nullptr};
        const auto k = static_cast<int>(rb->retrieve(o, static_cast<size_t>(std::min(av, n - done))));
        if (k <= 0) break;
        done += k;
        drySteps = 0;
        continue;
      }
      if (++drySteps > kMaxDrySteps) break;
      rbStep(rd, ctx, speed, target);  // dry: the next chunk of input
    }
    for (int c = 0; c < channels; ++c) std::fill(out[c] + done, out[c] + n, 0.0f);  // (never: the engine always delivers)
  }

  void pull(Reader rd, void* ctx, int frames) {
    if (frames <= 0 || inCap <= 0) return;
    frames = std::min(frames, inCap);
    float* d[2] = {in[0].data(), in[1].data()};
    if (rd) {
      rd(ctx, d, frames);
    } else {
      std::fill(in[0].begin(), in[0].begin() + frames, 0.0f);
      std::fill(in[1].begin(), in[1].begin() + frames, 0.0f);
    }
    for (int i = 0; i < frames; ++i) {
      srcCur += 0.5 * (static_cast<double>(in[0][i]) * in[0][i] + static_cast<double>(in[1][i]) * in[1][i]);
      if (++inRead % Guard::kSub == 0) {
        srcE[static_cast<size_t>((inRead / Guard::kSub - 1) % srcCap)] = srcCur;
        srcCur = 0;
      }
    }
  }
  // Source mean square over input frames [a, b] (what is still kept of it;
  // silence before the stream's start).
  double srcOver(double a, double b) const {
    if (!std::isfinite(a) || !std::isfinite(b) || b < a) return 0.0;
    const int64_t done = inRead / Guard::kSub;  // full sums stored
    const int64_t k0 = static_cast<int64_t>(std::floor(a)) / Guard::kSub, k1 = static_cast<int64_t>(std::floor(b)) / Guard::kSub;
    const int64_t span = k1 - k0 + 1;
    if (span <= 0) return 0.0;
    double v = k1 >= done ? srcCur : 0.0;
    for (int64_t k = std::max<int64_t>({0, done - srcCap, k0}); k <= std::min(k1, done - 1); ++k) v += srcE[static_cast<size_t>(k % srcCap)];
    return v / (static_cast<double>(span) * Guard::kSub);
  }
  // Makes mid hold at least `need` frames.
  void produce(int64_t need, double perMid, Reader rd, void* ctx) {
    perMid = std::max(0.0, finiteOr(perMid, 1.0));
    while (filled < need) {
      if (filled + kChunk > midCap) break;
      inAcc += perMid * kChunk;
      int k = static_cast<int>(std::floor(inAcc));
      k = gl::clampSafe(k, 0, inCap);
      inAcc -= k;
      pull(rd, ctx, k);
      const float* ip[2] = {in[0].data(), in[1].data()};
      float* op[2] = {mid[0].data() + filled, mid[1].data() + filled};
      engine.process(ip, k, op, kChunk);
      const double s0 = midSrc, r = static_cast<double>(k) / kChunk, lead = guard.lead(midPerOut);
      guard.apply(op, channels, kChunk, [&](int i) {
        const double p = s0 + (i + lead) * r;
        return srcOver(p - guard.window(), p);
      });
      midSrc += k;
      filled += kChunk;
    }
  }
  // K-64: runs the pre-roll start() would run, chunk by chunk (the same chunks), about `budget`
  // input frames of it; true once it is done.
  bool stRun(Reader rd, void* ctx, int64_t budget) {
    if (!stPre) return true;
    const int hw = pitch::maxReach(maxPitch, sincTable(Quality::Realtime)) + 4;
    while (filled < static_cast<int64_t>(std::floor(pos)) + 1) {
      if (budget <= 0) return false;
      if (filled + kChunk > midCap) compact(hw, true);
      if (filled + kChunk > midCap) break;
      const int64_t was = inRead;
      const int64_t prevFilled = filled;
      produce(filled + 1, stPerMid, rd, ctx);
      if (filled == prevFilled) break;
      compact(hw, true);
      budget -= std::max<int64_t>(1, inRead - was);
    }
    stPre = false;
    return true;
  }
  // Drops the mid frames the reader has passed (`force`: now, else once a quarter of mid is free).
  void compact(int hw, bool force = false) {
    const auto drop = std::min(filled, static_cast<int64_t>(std::floor(pos)) - hw - 2);  // (pre-roll: pos may run past filled)
    if (drop <= 0 || (!force && drop < midCap / 4)) return;
    for (int c = 0; c < channels; ++c)
      std::copy(mid[c].begin() + static_cast<std::ptrdiff_t>(drop), mid[c].begin() + static_cast<std::ptrdiff_t>(filled), mid[c].begin());
    filled -= drop;
    pos -= static_cast<double>(drop);
  }
};

int64_t rubberBandFramesFed() { return gRbFed.load(std::memory_order_relaxed); }
int64_t spectralStepsRun() { return gSpectralSteps.load(std::memory_order_relaxed); }

Voice::Voice() : impl_(std::make_unique<Impl>()) {}
Voice::~Voice() = default;

Engine Voice::engine() const { return impl_->kind; }

void Voice::prepare(int channels, double sampleRate, double maxPitch, double maxSpeed, bool live, Engine engine, double minPitch, double sourceRate, bool spread) {
  Impl& m = *impl_;
  sampleRate = safeSampleRate(sampleRate);
  const double srcRate = (std::isfinite(sourceRate) && sourceRate > 0) ? safeSampleRate(sourceRate) : sampleRate;  // the rate of the frames the engine runs on
  m.channels = std::clamp(channels, 1, 2);
  m.sampleRate = sampleRate;
  m.glideCoef = 1.0 - std::exp(-1.0 / (Impl::kGlideSec * sampleRate));
  m.maxPitch = clampFinite(maxPitch, 1.0, 16.0, 8.0);
  m.minPitch = (std::isfinite(minPitch) && minPitch > 0 && engine != Engine::RubberBand) ? gl::clampSafe(minPitch, 1.0 / 16.0, m.maxPitch) : 1.0 / m.maxPitch;
  m.maxSpeed = clampFinite(maxSpeed, 1.0, 16.0, 8.0);
  m.kind = engine;
  if (engine == Engine::RubberBand) {
    // J-157: the engine and every buffer it fills are made here; the largest
    // chunk it is given bounds its own buffers (setMaxProcessSize).
    m.rb = std::make_unique<RubberBandStretcher>(static_cast<size_t>(std::lround(srcRate)), static_cast<size_t>(m.channels), quietLog(),
                                                 kRbRealtime, 1.0, 1.0);
    m.rbPad = static_cast<int>(m.rb->getPreferredStartPad());
    const int wantIn = std::max(1024, static_cast<int>(std::ceil(m.maxSpeed * Impl::kChunk)) + 16);
    const int rbLimit = static_cast<int>(std::min<size_t>(m.rb->getProcessSizeLimit(), 65536));
    m.inCap = rbLimit > 0 ? gl::clampSafe(wantIn, 256, rbLimit) : std::min(wantIn, 65536);
    m.rb->setMaxProcessSize(static_cast<size_t>(m.inCap));
    for (int c = 0; c < 2; ++c) {
      m.in[c].allocate(static_cast<size_t>(m.inCap));
      m.rbDump[c].assign(Impl::kRbDump, 0.0f);
      m.mid[c].release();
    }
    // Its resampler sizes its buffers for each new pitch ratio the first time
    // it meets it: the pitches a voice is likely to play are met here.
    m.rbRatio = m.rbPitch = 0;
    m.rbSet(1.0, 1.0);
    m.rbFeed(nullptr, nullptr, m.inCap);
    for (double p : {1.0 / m.maxPitch, m.maxPitch, 0.5, 2.0, 1.0 / 1.5, 1.5, std::pow(2.0, -1.0 / 12), std::pow(2.0, 1.0 / 12), 1.0}) {
      m.rbSet(1.0, p);
      for (int i = 0; i < 4; ++i) m.rbFeed(nullptr, nullptr, m.inCap), m.rbSkip = int64_t{1} << 40, m.rbDrop();
    }
    m.rbSkip = 0;
    prepared_ = true;
    reset();
    return;
  }
  m.rb.reset();
  configure(m.engine, m.channels, srcRate, live, spread);
  m.spread = spread;
  m.guard.prepare(srcRate, sampleRate);
  const SincTable& t = sincTable(Quality::Realtime);
  // mid: render steps at the top pitch, the resampler's reach, slack for compaction.
  const int hw = pitch::maxReach(m.maxPitch, t) + 4;
  m.midCap = 8 * (Impl::kChunk + hw) + static_cast<int>(2048 * m.maxPitch);
  // in: the engine's start-up input, or one chunk at the top input rate.
  const double perMid = std::clamp(m.maxSpeed / m.minPitch, 1e-3, 256.0);  // speed / pitch at the lowest pitch
  const int maxIn = static_cast<int>(kMaxStreamGive);
  const int seekLen = gl::clampSafe(m.engine.outputSeekLength(static_cast<float>(perMid)), 0, maxIn);
  const int chunkLen = gl::clampSafe(static_cast<int>(std::ceil(perMid * Impl::kChunk)), 0, maxIn);
  m.inCap = gl::clampSafe(std::max(seekLen, chunkLen) + 16, 256, maxIn);
  for (int c = 0; c < 2; ++c) {
    m.mid[c].allocate(static_cast<size_t>(m.midCap));
    m.in[c].allocate(static_cast<size_t>(m.inCap));
  }
  // The guard reads the source up to the engine's whole lead (start-up input
  // plus a chunk) and one window behind the frame being played.
  m.srcCap = std::max<int64_t>(4, (m.inCap + m.guard.window() + static_cast<int64_t>(std::ceil(perMid * (Impl::kChunk + m.guard.lead(m.maxPitch))))) / Guard::kSub + 4);
  m.srcE.assign(static_cast<size_t>(m.srcCap), 0.0);
  prepared_ = true;
  reset();
}

void Voice::reset() {
  if (!prepared_) return;
  Impl& m = *impl_;
  if (m.rb) {
    m.rb->reset();
    m.rbSkip = 0;
    m.rbPreLeft = 0;
    m.rbFed = m.rbNeed = 0;
    m.inAcc = 0;
    m.glideSet = false;
    return;
  }
  m.engine.reset();
  m.guard.reset();
  m.stPre = false;
  m.inRead = 0, m.srcCur = 0, m.midSrc = 0;
  m.filled = 0;
  m.pos = 0;
  m.inAcc = 0;
  m.glideSet = false;
}

int Voice::lookahead(double speed, double pitch) const {
  if (!prepared_) return 0;
  speed = clampFinite(speed, 0.0, impl_->maxSpeed, 1.0);
  pitch = clampFinite(pitch, impl_->minPitch, impl_->maxPitch, 1.0);
  if (impl_->rb) {  // its pad, its latency and one chunk
    const double s = std::max(kRbMinRate, speed);
    return static_cast<int>(std::ceil(impl_->rbPad * std::max(1.0, pitch) + (impl_->rbPad + Impl::kChunk) * s)) + 2;
  }
  pitch = std::max(1e-3, pitch);
  const double perMid = speed / pitch;
  const SincTable& t = sincTable(Quality::Realtime);
  const double hw = pitch::reach(pitch, t);
  return static_cast<int>(std::ceil(impl_->engine.outputSeekLength(static_cast<float>(perMid)) + (hw + Impl::kChunk) * perMid)) + 2;
}

int Voice::prerollFor(double speed) const {
  if (!prepared_) return 0;
  const Impl& m = *impl_;
  speed = clampFinite(speed, 0.0, m.maxSpeed, 1.0);
  if (m.rb) return 2 * m.rbPad;  // its window's lead-in (resampled ahead of it at up to an octave up)
  return static_cast<int>(std::ceil(speed * (m.engine.blockSamples() + m.engine.intervalSamples())));
}

void Voice::start(Reader rd, void* ctx, double speed, double pitch, int preroll) {
  if (!prepared_) return;
  startLater(rd, ctx, speed, pitch, preroll);
  if (impl_->rb) impl_->rbPre(rd, ctx, std::numeric_limits<int>::max());
  else impl_->stRun(rd, ctx, std::numeric_limits<int64_t>::max());
}

bool Voice::prime(Reader rd, void* ctx, double speed, double pitch, int budget) {
  if (!prepared_) return true;
  Impl& m = *impl_;
  if (!m.rb) return m.stRun(rd, ctx, std::max(1, budget));
  pitch = clampFinite(pitch, m.minPitch, m.maxPitch, 1.0);
  speed = clampFinite(speed, 0.0, m.maxSpeed, 1.0);
  // The pre-roll, then the steps rbRender() takes before its first frame
  // (the same decisions in the same order, without taking the output).
  budget = m.rbPre(rd, ctx, std::max(1, budget));
  if (m.rbPreLeft > 0) return false;
  const double target = std::log(pitch);
  if (!m.glideSet) m.glide[0] = m.glide[1] = target, m.glideSet = true;
  m.rbSet(speed, m.rbPitch > 0 ? m.rbPitch : pitch);
  for (;;) {
    m.rbDrop();
    if (m.rbReady()) return true;
    if (budget <= 0) return false;
    budget -= std::max(1, m.rbStep(rd, ctx, speed, target));
  }
}

int Voice::primeLeft(double speed) const {
  if (!prepared_) return 0;
  const Impl& m = *impl_;
  if (!m.rb) {
    if (!m.stPre) return 0;
    const double frames = (std::floor(m.pos) + 1.0 - static_cast<double>(m.filled)) * m.stPerMid;
    return static_cast<int>(std::clamp(std::ceil(finiteOr(frames, 0.0)), 1.0, 1e9));
  }
  if (m.rbReady()) return 0;
  const double s = std::max(kRbMinRate, clampFinite(speed, 0.0, m.maxSpeed, 1.0));
  const int64_t need = m.rbNeed + static_cast<int64_t>(std::ceil(s * Impl::kChunk));
  return static_cast<int>(gl::clampSafe<int64_t>(need - m.rbFed, 1, int64_t{1} << 30));
}

int64_t Voice::fedFrames() const { return impl_->rb ? impl_->rbFed : impl_->inRead; }

void Voice::startLater(Reader rd, void* ctx, double speed, double pitch, int preroll) {
  if (!prepared_) return;
  Impl& m = *impl_;
  reset();
  pitch = clampFinite(pitch, m.minPitch, m.maxPitch, 1.0);
  speed = clampFinite(speed, 0.0, m.maxSpeed, 1.0);
  if (m.rb) {
    // The engine wants `pad` input frames ahead of the start point and puts
    // the start point `delay` output frames in. The pre-roll is that lead-in
    // (silence where the reader has less); a longer pre-roll moves the start
    // point later by its extra frames at this speed. J-170: the pre-roll is
    // fed by start(), prime() or the first render().
    m.glide[0] = m.glide[1] = std::log(pitch);
    m.glideSet = true;
    m.rbSet(speed, pitch);
    const int pad = static_cast<int>(m.rb->getPreferredStartPad());
    preroll = std::max(0, preroll);
    // K-431: compute rbSkip before feeding the pad and drain as we feed so
    // Rubber Band's internal outbuf never grows/reallocates on the audio thread.
    m.rbSkip = static_cast<int64_t>(m.rb->getStartDelay()) +
               std::llround(static_cast<double>(std::max(0, preroll - pad)) / std::max(kRbMinRate, speed));
    for (int z = std::max(0, pad - preroll); z > 0; z -= m.inCap) {
      m.rbFeed(nullptr, nullptr, std::min(z, m.inCap));
      m.rbDrop();
    }
    m.rbPreLeft = preroll;
    // Its first frame comes once the engine holds two pads (its window) and
    // has made the frames to skip.
    m.rbNeed = 2 * static_cast<int64_t>(pad) + static_cast<int64_t>(std::ceil(static_cast<double>(m.rbSkip) * std::max(kRbMinRate, speed)));
    return;
  }
  m.glide[0] = m.glide[1] = std::log(pitch);
  m.glideSet = true;
  m.midPerOut = pitch;
  const double perMid = speed / pitch;  // input frames per mid frame
  const float* ip[2] = {m.in[0].data(), m.in[1].data()};
  if (m.spread) {
    // K-64: no engine step in this call. The engine starts where its seek would start, and the frames that seek makes
    // and throws away (its output latency, at this speed) are made and passed over like the pre-roll.
    const int lat = gl::clampSafe(m.engine.inputLatency(), 0, m.inCap);
    m.pull(rd, ctx, lat);
    m.engine.reset();
    m.engine.seek(ip, lat, static_cast<float>(std::max(1e-3, perMid)));
    const int extra = m.engine.outputLatency();
    m.midSrc = -perMid * extra;
    const double preMid = preroll > 0 && perMid > 1e-6 ? std::min(static_cast<double>(preroll) / perMid, 262144.0) : 0.0;
    m.pos = extra + preMid;
    m.stPerMid = perMid;
    m.stPre = true;
    return;
  }
  const int seek = gl::clampSafe(m.engine.outputSeekLength(static_cast<float>(std::max(1e-3, perMid))), 0, m.inCap);
  m.pull(rd, ctx, seek);
  m.engine.outputSeek(ip, seek);
  // The stream starts `preroll` input frames before the start point: the
  // mid frames those make are rendered and passed over, chunk by chunk
  // (K-64: by start(), prime() or the first render()).
  if (preroll > 0 && perMid > 1e-6) {
    m.pos = std::min(static_cast<double>(preroll) / perMid, 262144.0);
    m.stPerMid = perMid;
    m.stPre = true;
  }
}

void Voice::render(float* const* out, int n, double speed, double pitch, Reader rd, void* ctx) {
  if (!prepared_ || !out || !out[0] || (impl_->channels == 2 && !out[1]) || n <= 0) return;
  Impl& m = *impl_;
  pitch = clampFinite(pitch, m.minPitch, m.maxPitch, 1.0);
  speed = clampFinite(speed, 0.0, m.maxSpeed, 1.0);
  if (m.rb) {
    m.rbRender(out, n, speed, pitch, rd, ctx);
    return;
  }
  m.stRun(rd, ctx, std::numeric_limits<int64_t>::max());  // K-64: what startLater() left of the pre-roll
  const SincTable& t = sincTable(Quality::Realtime);
  const double target = std::log(pitch);
  if (!m.glideSet) m.glide[0] = m.glide[1] = target, m.glideSet = true;
  // Gliding until both stages are within 1e-9 of the target (then exact).
  const bool glides = std::fabs(m.glide[0] - target) > 1e-9 || std::fabs(m.glide[1] - target) > 1e-9;
  if (!glides) m.glide[0] = m.glide[1] = target;
  const double pMax = std::exp(std::max({m.glide[0], m.glide[1], target}));
  const int hw = pitch::reach(pMax, t);
  const double a = m.glideCoef;
  // The engine's input rate follows the requested pitch (not the glide's
  // state at this call), so where a block is split cannot change it.
  const double perMid = speed / pitch;
  m.midPerOut = pitch;
  int done = 0;
  while (done < n) {
    // Output frames per step, bounded so mid never overflows.
    const int room = static_cast<int>((m.midCap / 2 - hw - Impl::kChunk) / pMax);
    const int step = std::min(n - done, std::max(1, room));
    // Mid frames this step reads (the positions advance by the pitch of each frame).
    auto endFor = [&]() {
      double end = m.pos;
      if (glides) {
        double g0 = m.glide[0], g1 = m.glide[1];
        for (int j = 0; j + 1 < step; ++j) g0 += (target - g0) * a, g1 += (g0 - g1) * a, end += std::exp(g1);
      } else {
        end += pitch * (step - 1);
      }
      return end;
    };
    int64_t need = static_cast<int64_t>(std::ceil(endFor())) + hw + 1;
    if (need + Impl::kChunk > m.midCap) {
      m.compact(hw, true);
      need = static_cast<int64_t>(std::ceil(endFor())) + hw + 1;
    }
    m.produce(need, perMid, rd, ctx);
    double p = m.pos;
    for (int j = 0; j < step; ++j) {
      double pj = pitch;
      if (glides) {
        m.glide[0] += (target - m.glide[0]) * a, m.glide[1] += (m.glide[0] - m.glide[1]) * a;
        pj = std::exp(m.glide[1]);
      }
      if (m.channels == 2) {
        readSinc2(m.mid[0].data(), m.mid[1].data(), m.filled, p, pj, t, out[0][done + j], out[1][done + j]);
      } else {
        out[0][done + j] = readSinc(m.mid[0].data(), m.filled, p, pj, t);
      }
      p += pj;
    }
    m.pos = p;
    m.compact(hw);
    done += step;
  }
}

}  // namespace gl::stretch
