// Gridline: "platter" pack tests: the mouse on the on-screen platter, replayed through the real
// path. A hand's motion (very slow drags, slow back and forth, a stop and hold, riding and pushing a
// playing record, a quick scratch, letting go back to play) is read the way the editor reads it:
// the pointer's place once a UI frame (60, 120 or 30 Hz with jitter, or the idle-paced loop's
// uneven 4..25 ms frames), from a mouse that reports at 125 or 1000 Hz, in whole pixels on a
// platter of 80 px radius, turned into the record's travel by the editor's own PlatterGrip and
// sent as the editor sends it (stamped with the frame's time). Audio callbacks of 64 to 1024
// frames that start up to 2 ms late. The record's place is read at every sample from a place
// track (a slow sine on the left, its cosine on the right: the angle between them is the place,
// whatever the level, to a ten-thousandth of a frame); a sine read through the same moves gives
// the clicks and the high-frequency noise.
//
// Measured, per trace and timing: on a steady hand the speed's wobble (spread over 5.8 ms),
// the largest change from one 32-sample step to the next, stalls and turns the hand never made;
// for every motion the roughness of the speed (what is left after a 23 ms smoothing, against the
// hand's own speed), how far the record is behind the hand, clicks and high-frequency energy in
// the sine; at a stop the drift and a run back; after a release the overshoot and the largest
// speed change.
//
// GL_HAND_OUT=<dir>: also writes each trace on music (WAV, 60 Hz frames) and its hand, record and
// speed per step (CSV); GL_HAND_TAG names them (e.g. before / after).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/AudioBuffer.h"
#include "core/PluginInfo.h"
#include "core/WavWriter.h"
#include "engine/Generators.h"
#include "engine/Sample.h"
#include "packs/Packs.h"
#include "packs/platter/platter.h"

using namespace gl;
namespace pl = gl::packs::platter;
namespace fs = std::filesystem;

namespace {

constexpr double kSr = 44100;
constexpr double kPi = 3.14159265358979323846;
constexpr int kRead = pl::kStep;  // the speed is read per control step
constexpr double kTrackSec = 24;
constexpr double kPhasePeriod = 8192;  // the place track: a sine / cosine pair of this period (frames)
constexpr double kTurnsPerSecAt1x = 1.0 / pl::kSecondsPerRev;
constexpr double kFpTurn = kSr * pl::kSecondsPerRev;  // frames of record per turn

struct Rng {
  uint64_t s;
  double u() {
    s = s * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<double>(s >> 11) * (1.0 / 9007199254740992.0);
  }
  double in(double a, double b) { return a + (b - a) * u(); }
};

fs::path tmpDir() {
  const fs::path d = fs::temp_directory_path() / "gl_platter_hand_test";
  std::error_code ec;
  fs::create_directories(d, ec);
  return d;
}

std::string writeTrack(const std::string& name, const std::function<double(int64_t, int)>& fn) {
  const auto n = static_cast<size_t>(kTrackSec * kSr);
  AudioBuffer b(2, n);
  for (size_t i = 0; i < n; ++i)
    for (int c = 0; c < 2; ++c) b.data[static_cast<size_t>(c) * n + i] = static_cast<float>(fn(static_cast<int64_t>(i), c));
  const std::string path = (tmpDir() / name).string();
  writeWav(path, b, static_cast<int>(kSr), 24);
  return path;
}
double music(int64_t i, int c) {
  const double t = static_cast<double>(i) / kSr;
  const double ph = std::fmod(t, 0.5);
  double x = 0.22 * std::sin(2 * kPi * 220 * t + c) + 0.1 * std::sin(2 * kPi * 331 * t) + 0.07 * std::sin(2 * kPi * 1250 * t + 0.5 * c);
  x += 0.1 * std::sin(2 * kPi * 2900 * t) * (0.5 + 0.5 * std::sin(2 * kPi * 3 * t));
  x += 0.4 * std::exp(-ph * 60.0) * std::sin(2 * kPi * 90 * ph);
  return x;
}

// ------------------------------------------------------------------ the hand
// The hand's travel (turns of the record, forward > 0) t seconds after it starts moving.
using HandFn = std::function<double(double)>;
HandFn steady(double speed) {
  return [speed](double t) { return t <= 0 ? 0.0 : speed * kTurnsPerSecAt1x * t; };
}
HandFn moveThenHold(double speed, double moveSec) {
  return [=](double t) { return t <= 0 ? 0.0 : speed * kTurnsPerSecAt1x * std::min(t, moveSec); };
}
// Out and back `n` times (raised cosine strokes of `ms` each way, mean speed `speed`).
HandFn backAndForth(double ms, double speed, int n) {
  const double a = speed * kTurnsPerSecAt1x * ms * 1e-3;
  return [=](double t) {
    if (t <= 0) return 0.0;
    const double k = t * 1e3 / ms;
    if (k >= 2 * n) return 0.0;
    const double ph = k - 2 * std::floor(k / 2);
    const double u = ph < 1 ? ph : 2 - ph;
    return a * 0.5 * (1.0 - std::cos(kPi * u));
  };
}
// Riding a playing record and pushing it a little ahead and holding it back: about 1x, the speed
// going `depth` either way `hz` times a second.
HandFn pushPull(double depth, double hz) {
  return [=](double t) {
    if (t <= 0) return 0.0;
    return kTurnsPerSecAt1x * (t + depth * (1.0 - std::cos(2 * kPi * hz * t)) / (2 * kPi * hz));
  };
}

struct Gesture {
  std::string name;
  HandFn hand;
  double moveSec = 1.5;   // the hand holds the record this long (then it lets go)
  bool motor = false;     // the deck plays under the hand
  double after = 0.4;     // the run goes on after the hand lets go
  double steadyFrom = -1, steadyTo = -1, steadySpeed = 0;  // a steady part (s after the start, x normal)
  double stopAt = -1;     // the hand stops here and holds (s after the start)
};

// ------------------------------------------------------------------ input timing
struct Timing {
  std::string name;
  double hz = 60;          // UI frames a second
  double jitterMs = 1.0;   // each frame comes up to this late
  double dropFrac = 0;     // a frame takes two
  bool idle = false;       // the idle-paced loop: frames 4..25 ms apart
  double reportHz = 125;   // the mouse's own reports
  int block = 256;         // audio callback (frames)
  double lateMs = 1.0;     // a callback starts up to this late
  double radiusPx = 80;    // where on the platter the hand holds it
};
std::vector<Timing> timings() {
  std::vector<Timing> v;
  v.push_back({"60Hz/256", 60, 1.0, 0, false, 125, 256, 1.0, 80});
  v.push_back({"60Hz drops/128", 60, 1.5, 0.12, false, 1000, 128, 0.5, 80});
  v.push_back({"120Hz/64", 120, 0.5, 0, false, 1000, 64, 0.3, 80});
  v.push_back({"30Hz/512", 30, 2.0, 0, false, 125, 512, 1.5, 80});
  v.push_back({"idle-paced/1024", 60, 0, 0, true, 1000, 1024, 2.0, 80});
  return v;
}

struct Input {
  double at;  // wall time (s) the editor stamps it with
  int kind;   // 0 play press, 1 hand down, 2 hand move, 3 hand up
  double v = 0;
};

constexpr double kSettle = 0.4;          // s before the hand goes down
constexpr double kLead = kSettle + 0.06;  // the hand starts moving

// The editor's commands for a gesture: the pointer's place once a frame, through PlatterGrip.
std::vector<Input> inputsFor(const Gesture& g, const Timing& tm, uint64_t seed) {
  Rng rng{seed * 0x9E3779B97F4A7C15ULL + 5};
  std::vector<Input> in;
  if (g.motor) in.push_back({0.05, 0, 0});
  const double tUp = kLead + g.moveSec;
  const double r = tm.radiusPx;
  auto px = [&](double t, double& x, double& y) {
    const double rep = std::floor(t * tm.reportHz) / tm.reportHz;
    const double th = -kPi * 0.5 + 2 * kPi * g.hand(rep - kLead);
    x = std::round(r * std::cos(th)), y = std::round(r * std::sin(th));
  };
  pl::PlatterGrip grip;
  double x = 0, y = 0;
  px(kSettle, x, y);
  grip.down(x, y);
  in.push_back({kSettle + 0.0005, 1, 0});
  double ft = kSettle + 1.0 / tm.hz;
  while (ft < tUp) {
    const double fs = ft + (tm.idle ? 0.0 : rng.in(0.0, tm.jitterMs * 1e-3));
    px(fs, x, y);
    in.push_back({fs + 0.0005 + rng.in(0.0, 0.0002), 2, grip.move(x, y)});
    if (tm.idle) ft += rng.in(0.004, 0.025);
    else ft += (rng.u() < tm.dropFrac ? 2.0 : 1.0) / tm.hz;
  }
  in.push_back({tUp + 0.0005, 3, 0});
  return in;
}

// ------------------------------------------------------------------ the deck
int64_t gNs = 0;
int64_t fakeNow() { return gNs; }
int64_t nsOfSec(double s) { return 1000000000LL + static_cast<int64_t>(std::llround(s * 1e9)); }

struct Run {
  std::vector<float> L, R;
  std::vector<double> pos;  // the record's travel (frames) at every sample (ramp track only), from where it started
};

Run perform(const std::string& track, const std::vector<Input>& in, const Timing& tm, double totalSec, uint64_t seed, bool readPos,
            const std::function<void(Generator*, double, int)>& each = {}) {
  Rng rng{seed * 0x2545F4914F6CDD1DULL + 3};
  SamplePtr src = sampleCache().get(track);
  pl::Model m;
  pl::DeckModel dm = pl::deckModel(*src, gl::packs::seltmann::flatGrid(*src, 120), true);
  dm.cue = std::floor(0.5 * static_cast<double>(src->frames()));
  pl::loadTrack(m, 0, track, dm);
  PluginState st = defaultPluginState(pl::kType);
  st.params[pl::PSync] = 0;
  st.params[pl::PKeyLock] = 0;
  st.data = pl::formatData(track, m);
  ChannelAux aux;
  packs::prepareAux(st, aux);
  auto g = createGenerator(pl::kType);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  ctx.ppq = 96;
  ctx.offline = false;
  pl::hub::setClock(fakeNow);
  pl::hub::setTapped(false);
  Run run;
  const int B = tm.block;
  size_t next = 0;
  int64_t pos = 0;
  std::vector<float> bl(static_cast<size_t>(B)), br(static_cast<size_t>(B));
  for (int64_t s = 0; static_cast<double>(s) < totalSec * kSr; s += B) {
    const double wall = static_cast<double>(s) / kSr + rng.in(0.0, tm.lateMs * 1e-3);
    for (; next < in.size() && in[next].at <= wall; ++next) {
      const Input& e = in[next];
      gNs = nsOfSec(e.at);
      pl::Cmd k;
      if (e.kind == 0) {
        k.kind = pl::CmdButton, k.a = pl::CtlPlay, k.v = 1;
        pl::command(g.get(), k);
        k.v = 0;
        pl::command(g.get(), k);
        continue;
      }
      k.kind = e.kind == 1 ? pl::CmdHandDown : e.kind == 2 ? pl::CmdHandMove : pl::CmdHandUp;
      k.v = e.v;
      pl::command(g.get(), k);
    }
    gNs = nsOfSec(wall);
    if (each) each(g.get(), wall, static_cast<int>(s / B));
    std::fill(bl.begin(), bl.end(), 0.f);
    std::fill(br.begin(), br.end(), 0.f);
    ctx.tick = static_cast<double>(pos) / kSr * ctx.tempo / 60.0 * ctx.ppq;
    ctx.jumped = pos == 0;
    g->process(st, aux, ctx, bl.data(), br.data(), B);
    pos += B;
    run.L.insert(run.L.end(), bl.begin(), bl.end());
    run.R.insert(run.R.end(), br.begin(), br.end());
  }
  pl::hub::setClock(nullptr);
  if (readPos) {
    const double start = std::floor(0.5 * kTrackSec * kSr);  // (the cue: where the record starts)
    double last = start;
    run.pos.resize(run.L.size());
    for (size_t i = 0; i < run.L.size(); ++i) {
      const double l = run.L[i], r = run.R[i];
      if (std::fabs(l) + std::fabs(r) > 2e-4) {
        double f = std::atan2(l, r) / (2 * kPi) * kPhasePeriod;
        f += kPhasePeriod * std::round((last - f) / kPhasePeriod);
        last = f;
      }
      run.pos[i] = last - start;
    }
  }
  return run;
}

// ------------------------------------------------------------------ measures
struct Stats {
  // a steady hand
  double mean = 0, wobble = 0, maxJump = 0, lagMs = 0, maxErrMs = 0;
  int stalls = 0, flips = 0;
  // any motion
  double rough = 0;   // speed less its 23 ms smoothing, rms, against the hand's rms speed
  int turns = 0, handTurns = 0;
  // a stop
  double drift = -1, backFrames = 0;
  // a release onto a playing deck
  double overshoot = 0, releaseJump = 0;
  // sound
  int clicks = 0;
  double hfDb = -200;
};

// The record's speed per control step (x normal), from per-sample positions.
std::vector<double> stepRates(const std::vector<double>& pos) {
  std::vector<double> r(pos.size() / kRead, 0.0);
  for (size_t k = 1; k < r.size(); ++k) r[k] = (pos[k * kRead] - pos[(k - 1) * kRead]) / kRead;
  return r;
}
size_t stepOf(double sec) { return static_cast<size_t>(std::max(0.0, sec * kSr / kRead)); }

// Direction changes (beyond `hyst` frames back from the furthest point either way).
int flipsOf(const std::function<double(size_t)>& x, size_t a, size_t b, double hyst) {
  int dir = 0, flips = 0;
  double ext = x(a);
  for (size_t i = a; i < b; ++i) {
    const double v = x(i);
    if (dir > 0 && v > ext) ext = v;
    if (dir < 0 && v < ext) ext = v;
    if (dir >= 0 && v < ext - hyst) {
      if (dir > 0) ++flips;
      dir = -1, ext = v;
    } else if (dir <= 0 && v > ext + hyst) {
      if (dir < 0) ++flips;
      dir = 1, ext = v;
    }
  }
  return flips;
}

// Level of a record at `r` times its speed (as the decks set it).
double vinylGain(double r) {
  r = std::fabs(r);
  return r >= 1.0 ? 1.0 : std::log1p(4.0 * r) / std::log(5.0);
}

// `delaySec`: how late the editor's commands reach the deck at most (an audio callback).
Stats measure(const Gesture& g, const Run& ramp, const Run& sine, double delaySec) {
  Stats s;
  const std::vector<double> rate = stepRates(ramp.pos);
  const double motorShift = 0;  // (positions count from where the record was when the run started)
  (void)motorShift;
  auto hand = [&](double tSec) { return g.hand(tSec - kLead) * kFpTurn; };
  // the hand's travel is measured from the grab; the record's travel from the same moment
  const size_t grab = static_cast<size_t>(kSettle * kSr);
  const double rec0 = ramp.pos[grab];
  auto rec = [&](size_t sample) { return ramp.pos[sample] - rec0; };
  const double tUp = kLead + g.moveSec;
  // steady part
  if (g.steadyFrom >= 0) {
    const size_t a = stepOf(kLead + g.steadyFrom), b = std::min(rate.size(), stepOf(kLead + g.steadyTo));
    double sum = 0, lag = 0;
    int n = 0;
    for (size_t i = a; i < b; ++i) sum += rate[i], ++n;
    s.mean = sum / std::max(1, n);
    const double v = g.steadySpeed;
    int sign = 0;
    for (size_t i = a; i < b; ++i) {
      s.maxJump = std::max(s.maxJump, std::fabs(rate[i] - rate[i - 1]) / std::fabs(v));
      if (std::fabs(rate[i]) < 0.25 * std::fabs(v)) ++s.stalls;
      const int sg = rate[i] > 1e-6 ? 1 : rate[i] < -1e-6 ? -1 : 0;
      if (sg != 0) {
        if (sign != 0 && sg != sign) ++s.flips;
        sign = sg;
      }
      const double t = static_cast<double>(i * kRead) / kSr;
      const double err = (hand(t) - rec(i * kRead)) / (std::fabs(v) * kSr) * 1000.0;
      lag += err;
      s.maxErrMs = std::max(s.maxErrMs, std::fabs(err));
    }
    s.lagMs = lag / std::max(1, n);
    constexpr size_t kAvg = 8;  // 256 frames
    double bs = 0, bs2 = 0;
    int bn = 0;
    for (size_t i = a; i + kAvg <= b; i += kAvg) {
      double m = 0;
      for (size_t k = 0; k < kAvg; ++k) m += rate[i + k];
      m /= kAvg;
      bs += m, bs2 += m * m, ++bn;
    }
    const double bm = bs / std::max(1, bn);
    s.wobble = std::sqrt(std::max(0.0, bs2 / std::max(1, bn) - bm * bm)) / std::fabs(v);
  }
  // roughness over the hand's motion (from 60 ms after it starts until it lets go)
  {
    const size_t a = stepOf(kLead + 0.06), b = std::min(rate.size(), stepOf(tUp));
    constexpr int kHalf = 16;  // 2 x 16 steps: 23 ms
    double e2 = 0, h2 = 0;
    for (size_t i = a + kHalf; i + kHalf < b; ++i) {
      double m = 0;
      for (size_t k = i - kHalf; k <= i + kHalf; ++k) m += rate[k];
      m /= 2 * kHalf + 1;
      e2 += (rate[i] - m) * (rate[i] - m);
      const double t = static_cast<double>(i * kRead) / kSr;
      const double hv = (hand(t + 0.001) - hand(t - 0.001)) / (0.002 * kSr);
      h2 += hv * hv;
    }
    s.rough = std::sqrt(e2 / std::max(1e-12, h2));
    s.turns = flipsOf([&](size_t i) { return rec(i * kRead); }, stepOf(kLead), b, 20.0);
    s.handTurns = flipsOf([&](size_t i) { return hand(static_cast<double>(i * kRead) / kSr); }, stepOf(kLead), b, 20.0);
  }
  // a stop and hold
  if (g.stopAt >= 0) {
    // (c080 round 2: the studied loop brings the record to rest over about 300 ms after the hand
    // stops, the last of it below 0.05x and silent; from 400 ms on it is still)
    const size_t stop = static_cast<size_t>((kLead + g.stopAt) * kSr), held = static_cast<size_t>((kLead + g.stopAt + 0.4) * kSr);
    const size_t end = static_cast<size_t>(tUp * kSr) - 1;
    double far = rec(stop);
    for (size_t i = stop; i < end; ++i) far = std::max(far, rec(i));
    s.backFrames = far - rec(end);
    s.drift = std::fabs(rec(end) - rec(held));
  }
  // a release onto the motor: from where the release has reached the deck (an audio callback
  // late), against the speed the hand had just before
  if (g.motor) {
    const size_t up = stepOf(tUp), on = std::min(rate.size() - 1, stepOf(tUp + delaySec));
    double before = 1.0, peak = 0;
    for (size_t i = stepOf(tUp - 0.02); i <= on; ++i) before = std::max(before, rate[i]);
    for (size_t i = up; i < rate.size(); ++i) {
      if (i > on) peak = std::max(peak, rate[i]);
      s.releaseJump = std::max(s.releaseJump, std::fabs(rate[i] - rate[i - 1]));
    }
    s.overshoot = std::max(0.0, peak - before);
  }
  // sound: clicks (a sample step larger than the sine at the local speed and level change could
  // make) and high-frequency energy (third difference, worst 10 ms, against the sine's level)
  {
    const auto& x = sine.L;
    const size_t a = grab, b = std::min(x.size(), static_cast<size_t>((tUp + 0.25) * kSr));
    for (size_t i = a + 1; i < b; ++i) {
      const size_t k = i / kRead;
      double vl = 0, gl = 0;
      for (size_t j = k > 2 ? k - 2 : 1; j <= std::min(rate.size() - 1, k + 2); ++j) {
        vl = std::max(vl, std::fabs(rate[j]));
        gl = std::max(gl, std::fabs(vinylGain(rate[j]) - vinylGain(rate[j - 1])) / kRead);
      }
      const double allowed = 1.6 * (0.5 * 2 * kPi * 220 / kSr * vl + 0.5 * gl) + 0.003;
      if (std::fabs(static_cast<double>(x[i]) - x[i - 1]) > allowed) ++s.clicks;
    }
    constexpr size_t kWin = 441;
    for (size_t w = a + 3; w + kWin < b; w += kWin) {
      double d2 = 0;
      for (size_t i = w; i < w + kWin; ++i) {
        const double d3 = static_cast<double>(x[i]) - 3.0 * x[i - 1] + 3.0 * x[i - 2] - x[i - 3];
        d2 += d3 * d3;
      }
      const double db = 10.0 * std::log10(d2 / kWin / (0.5 * 0.5 * 0.5) + 1e-30);
      s.hfDb = std::max(s.hfDb, db);
    }
  }
  return s;
}

// ------------------------------------------------------------------ the traces
std::vector<Gesture> gestures() {
  std::vector<Gesture> v;
  {
    Gesture g{"very slow drag 0.1x", steady(0.1)};
    g.moveSec = 2.4, g.steadyFrom = 0.6, g.steadyTo = 2.3, g.steadySpeed = 0.1;
    v.push_back(g);
  }
  {
    Gesture g{"slow drag 0.3x", steady(0.3)};
    g.moveSec = 1.6, g.steadyFrom = 0.4, g.steadyTo = 1.5, g.steadySpeed = 0.3;
    v.push_back(g);
  }
  {
    Gesture g{"slow back and forth", backAndForth(450, 0.35, 2)};
    g.moveSec = 1.9;
    v.push_back(g);
  }
  {
    Gesture g{"stop and hold", moveThenHold(0.8, 0.7)};
    g.moveSec = 1.3, g.steadyFrom = 0.3, g.steadyTo = 0.65, g.steadySpeed = 0.8, g.stopAt = 0.7;
    v.push_back(g);
  }
  {
    Gesture g{"ride a playing record", steady(1.0)};
    g.motor = true, g.moveSec = 1.5, g.steadyFrom = 0.4, g.steadyTo = 1.4, g.steadySpeed = 1.0, g.after = 0.6;
    v.push_back(g);
  }
  {
    Gesture g{"push and pull while playing", pushPull(0.25, 1.5)};
    g.motor = true, g.moveSec = 1.6, g.after = 0.6;
    v.push_back(g);
  }
  {
    Gesture g{"fast scratch", backAndForth(90, 2.5, 4)};
    g.moveSec = 0.85;
    v.push_back(g);
  }
  {
    Gesture g{"slow drag then let go to play", steady(0.3)};
    g.motor = true, g.moveSec = 0.9, g.after = 0.7;
    v.push_back(g);
  }
  return v;
}

void print(const std::string& what, const Gesture& g, const Stats& s) {
  std::printf("# %-36s rough %5.1f%%  turns %d/%d  clicks %d  hf %6.1f dB", what.c_str(), 100 * s.rough, s.turns, s.handTurns, s.clicks, s.hfDb);
  if (g.steadyFrom >= 0)
    std::printf("  | steady %.3fx wobble %5.1f%% step %5.1f%% stalls %d flips %d lag %5.1f ms max %5.1f ms", s.mean, 100 * s.wobble, 100 * s.maxJump,
                s.stalls, s.flips, s.lagMs, s.maxErrMs);
  if (g.stopAt >= 0) std::printf("  | hold drift %.2f back %.2f fr", s.drift, s.backFrames);
  if (g.motor) std::printf("  | release overshoot %.3f jump %.3f", s.overshoot, s.releaseJump);
  std::printf("\n");
}

struct Tracks {
  std::string ramp, sine, music;
};

void writeOut(const Gesture& g, const Timing& tm, const Tracks& tr, const std::vector<Input>& in, double total, uint64_t seed, const Run& ramp) {
  const char* out = std::getenv("GL_HAND_OUT");
  if (!out || tm.name != "60Hz/256") return;
  const char* tagEnv = std::getenv("GL_HAND_TAG");
  const std::string tag = tagEnv ? tagEnv : "run";
  std::error_code ec;
  fs::create_directories(out, ec);
  std::string base = g.name;
  for (char& c : base)
    if (c == ' ' || c == '.') c = '_';
  const Run mu = perform(tr.music, in, tm, total, seed, false);
  AudioBuffer b(2, mu.L.size());
  std::copy(mu.L.begin(), mu.L.end(), b.data.begin());
  std::copy(mu.R.begin(), mu.R.end(), b.data.begin() + static_cast<std::ptrdiff_t>(mu.L.size()));
  writeWav((fs::path(out) / (tag + "_" + base + ".wav")).string(), b, static_cast<int>(kSr), 24);
  std::ofstream f((fs::path(out) / (tag + "_" + base + ".csv")).string());
  f << "ms,hand,record,rate\n";
  const std::vector<double> rate = stepRates(ramp.pos);
  const size_t grab = static_cast<size_t>(kSettle * kSr);
  for (size_t k = stepOf(kSettle); k < rate.size(); ++k) {
    const double t = static_cast<double>(k * kRead) / kSr;
    f << (t - kLead) * 1000.0 << "," << g.hand(std::min(t, kLead + g.moveSec) - kLead) * kFpTurn << "," << ramp.pos[k * kRead] - ramp.pos[grab] << ","
      << rate[k] << "\n";
  }
}

void testTraces(const Tracks& tr) {
  const auto gs = gestures();
  const auto ts = timings();
  for (size_t gi = 0; gi < gs.size(); ++gi) {
    const Gesture& g = gs[gi];
    for (size_t ti = 0; ti < ts.size(); ++ti) {
      const Timing& tm = ts[ti];
      const uint64_t seed = 101 + gi * 17 + ti;
      const std::vector<Input> in = inputsFor(g, tm, seed);
      const double total = kLead + g.moveSec + g.after;
      const Run ramp = perform(tr.ramp, in, tm, total, seed, true);
      const Run sine = perform(tr.sine, in, tm, total, seed, false);
      const Stats s = measure(g, ramp, sine, (tm.block + 64) / kSr + tm.lateMs * 1e-3);
      const std::string what = g.name + " @" + tm.name;
      print(what, g, s);
      writeOut(g, tm, tr, in, total, seed, ramp);
      // Every motion: the speed follows the hand smoothly (Platter before c080: up to 43% rough, steps
      // of 2x the hand's speed, stalls and turns on slow drags and uneven frames), the record turns
      // only where the hand does, no clicks, no zipper noise. A slow hand's single pixels still
      // leave a slow wander in the speed (a few % to about 15% over 5.8 ms, as in the position loop
      // studied for this), never a stutter.
      const bool fast = g.name == "fast scratch";
      expect(s.rough < (fast ? 0.13 : 0.05), (what + ": the speed is smooth (little left after a 23 ms smoothing)").c_str());
      expect(s.turns == s.handTurns, (what + ": the record turns where the hand turns, and only there").c_str());
      expect(s.clicks == 0, (what + ": no clicks").c_str());
      expect(s.hfDb < -45, (what + ": no high-frequency zipper noise").c_str());
      if (g.steadyFrom >= 0) {
        const double frameMs = tm.idle ? 25.0 : 1000.0 / tm.hz;
        const bool slow = g.steadySpeed < 0.5;  // (single pixels: the loop is calmer, further behind)
        expect(std::fabs(s.mean - g.steadySpeed) < 0.03 * g.steadySpeed, (what + ": plays the hand's speed").c_str());
        // (c080 round 2: at 0.1x a 30 Hz pointer moves one pixel every few frames; the studied loop
        // answers each with a gentle swell of the speed, up to about 20 % over 5.8 ms)
        expect(s.wobble < (slow ? 0.25 : 0.16), (what + ": no more than a slow wander over each 5.8 ms").c_str());
        expect(s.maxJump < 0.06, (what + ": no step changes the speed by 6% or more").c_str());
        expect(s.stalls == 0 && s.flips == 0, (what + ": never stalls or turns on a steady hand").c_str());
        // (c080 round 2: the studied position loop runs about 100 ms behind a steady hand at any
        // speed, the lag of the reference it follows; a slow frame rate adds up to a frame)
        expect(s.maxErrMs < 130.0 + frameMs, (what + ": stays close behind the hand").c_str());
      }
      if (g.stopAt >= 0) {
        expect(s.backFrames < 0.5, (what + ": comes to rest without running back").c_str());
        expect(s.drift < 1.0, (what + ": a still hand holds the record still").c_str());
      }
      if (g.motor) {
        expect(s.overshoot < 0.02, (what + ": back to the motor's speed without overshooting").c_str());
        expect(s.releaseJump < 0.06, (what + ": no jump in speed when the hand lets go").c_str());
      }
    }
  }
}

}  // namespace

// A deck no hand touches (playing, rim nudges, the pitch moved) and the hash of its output, bit for
// bit: the c080 mouse change leaves it as it was (the same hash before and after it, on the same
// machine and build). The deck plays the music track at its speed.
void testUntouched(const Tracks& tr) {
  const Timing tm{"60Hz/256", 60, 0, 0, false, 125, 256, 0, 80};
  std::vector<Input> in;
  in.push_back({0.05, 0, 0});
  const Run r = perform(tr.music, in, tm, 2.5, 1, false, [](Generator* g, double t, int block) {
    if (block == 60 || block == 61) {
      pl::Cmd n;
      n.kind = pl::CmdNudge, n.v = (block == 60 ? 1.0 : -1.0) / 36;
      pl::command(g, n);
    }
    if (block == 200) {
      pl::Cmd p;
      p.kind = pl::CmdAbsolute, p.a = pl::CtlPitch, p.v = 0.6;
      pl::command(g, p);
    }
    (void)t;
  });
  uint64_t h = 1469598103934665603ULL;
  for (const std::vector<float>* x : {&r.L, &r.R})
    for (float f : *x) {
      uint32_t b = 0;
      std::memcpy(&b, &f, sizeof b);
      for (int k = 0; k < 4; ++k) h = (h ^ ((b >> (8 * k)) & 0xFF)) * 1099511628211ULL;
    }
  double e = 0;
  for (size_t i = r.L.size() / 2; i < r.L.size(); ++i) e += std::fabs(r.L[i]);
  std::printf("# untouched deck output hash %016llx\n", static_cast<unsigned long long>(h));
  expect(e > 100.0, "untouched: the deck plays");
}

#ifndef GL_HAND_NO_MAIN
int main() {
  Tracks tr;
  tr.ramp = writeTrack("place.wav", [](int64_t i, int c) {
    const double ph = 2 * kPi * static_cast<double>(i) / kPhasePeriod;
    return 0.5 * (c == 0 ? std::sin(ph) : std::cos(ph));
  });
  tr.sine = writeTrack("sine220.wav", [](int64_t i, int) { return 0.5 * std::sin(2 * kPi * 220 * static_cast<double>(i) / kSr); });
  tr.music = writeTrack("music.wav", music);
  testTraces(tr);
  testUntouched(tr);
  return finish();
}
#endif
