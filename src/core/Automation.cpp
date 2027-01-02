#include "Automation.h"

#include "I18n.h"
#include <set>
#include "ClipLoop.h"
#include <functional>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include "AutomationEdit.h"
#include "FlCurves.h"
#include "Params.h"

namespace gl {

namespace {
constexpr double kPi = 3.14159265358979323846;

// Single-curve families. All map [0,1] → [0,1]; positive tension = slow start
// (the segment eases in), negative = fast start; t and −t are mirror images
// (1 − f(−t, 1 − x) = f(t, x)), so a bend reads the same rising or falling.
//
// Power family: the exponent 2^(3.3|t|) makes |t| = 0.25 trace a quarter sine
// within ±0.016 — FL's own sine-shape automation presets are built from
// single-curve segments at tension ±0.25, so imported shapes stay round.
double powCurve(double t, double x) {
  double e = std::pow(2.0, 3.3 * std::fabs(t));
  return t >= 0 ? std::pow(x, e) : 1.0 - std::pow(1.0 - x, e);
}
// Exponential family: (e^(kx) − 1) / (e^k − 1).
double expCurve(double t, double x) {
  double k = 9.0 * t;
  if (std::fabs(k) < 1e-6) return x;
  return std::expm1(k * x) / std::expm1(k);
}
// Rational family (sharper knee): x / (x + c(1 − x)).
double ratCurve(double t, double x) {
  double c = std::pow(2.0, 7.0 * t);
  double d = x + c * (1.0 - x);
  return d <= 0 ? x : x / d;
}
// Two mirrored halves of a single curve (S shape for positive tension).
template <typename F>
double twoHalves(F f, double t, double x) {
  return x < 0.5 ? 0.5 * f(t, 2.0 * x) : 1.0 - 0.5 * f(t, 2.0 * (1.0 - x));
}
int stairCount(double t) { return 2 + static_cast<int>(std::lround((t + 1.0) * 7.0)); }  // 2 … 16
}  // namespace

double autoShape(AutoShape shape, double tension, double x) {
  x = std::clamp(x, 0.0, 1.0);
  const double t = std::clamp(tension, -1.0, 1.0);
  switch (shape) {
    case AutoShape::Curve: return powCurve(t, x);
    case AutoShape::Curve2: return expCurve(t, x);
    case AutoShape::Curve3: return ratCurve(t, x);
    case AutoShape::SCurve: return twoHalves(powCurve, t, x);
    case AutoShape::SCurve2: return twoHalves(expCurve, t, x);
    case AutoShape::SCurve3: return twoHalves(ratCurve, t, x);
    case AutoShape::Hold: return x >= 1.0 ? 1.0 : 0.0;
    case AutoShape::Stairs: {
      double n = stairCount(t);
      return std::min(1.0, std::floor(x * n) / (n - 1.0));
    }
    case AutoShape::SmoothStairs: {  // n steps; each riser eases over the last 35 % of its step
      double n = stairCount(t);
      double k = x * n, i = std::floor(k), r = std::clamp((k - i - 0.65) / 0.35, 0.0, 1.0);
      return std::min(1.0, (i + r * r * (3.0 - 2.0 * r)) / n);
    }
    case AutoShape::Smooth: return 0.5 - 0.5 * std::cos(kPi * powCurve(t, x));
    case AutoShape::HalfSine: {
      double base = 0.5 - 0.5 * std::cos(kPi * x);
      double side = t >= 0 ? 1.0 - std::cos(0.5 * kPi * x) : std::sin(0.5 * kPi * x);
      return base + (side - base) * std::fabs(t);
    }
    case AutoShape::Pulse: {
      double rate = 1.0 + std::round((t + 1.0) * 7.5);
      return std::fmod(x * rate, 1.0) < 0.5 ? 0.0 : 1.0;
    }
    case AutoShape::Wave: {
      double rate = 1.0 + std::round((t + 1.0) * 7.5);
      return 0.5 - 0.5 * std::cos(2.0 * kPi * x * rate);
    }
    default: return x;
  }
}

double flAutoShape(const std::vector<AutoPoint>& p, size_t k, double x) {
  const AutoPoint& b = p[k];
  const int mode = autoedit::flModeOf(b.shape);
  const double t = -static_cast<double>(b.tension);  // FL's tension sign
  if (mode != flcurve::kSmooth || k == 0) return flcurve::shape(mode, t, x);
  // Smooth: tangents from neighbouring smooth segments (FlCurves.h).
  const double T = static_cast<double>(p[k].pos - p[k - 1].pos), d = static_cast<double>(p[k].value) - p[k - 1].value;
  double ps = 0, pe = 0;
  if (T > 0 && std::fabs(d) >= 1.0 / 16777216.0) {
    const double slope = d / T;
    if (k >= 2 && p[k - 1].shape == AutoShape::Smooth && p[k - 1].pos > p[k - 2].pos) {
      const double Tp = static_cast<double>(p[k - 1].pos - p[k - 2].pos);
      ps = flcurve::smoothTangent((static_cast<double>(p[k - 1].value) - p[k - 2].value) / Tp / slope, Tp / T);
    }
    if (k + 1 < p.size() && p[k + 1].shape == AutoShape::Smooth && p[k + 1].pos > p[k].pos) {
      const double Tn = static_cast<double>(p[k + 1].pos - p[k].pos);
      pe = flcurve::smoothTangent((static_cast<double>(p[k + 1].value) - p[k].value) / Tn / slope, Tn / T);
    }
  }
  return flcurve::smooth(t, std::clamp(x, 0.0, 1.0), ps, pe);
}

double pointsValue(const std::vector<AutoPoint>& p, double t, bool fl) {
  if (p.empty()) return 0.0;
  if (t <= p.front().at()) return p.front().exact();
  if (t >= p.back().at()) return p.back().exact();
  auto it = std::upper_bound(p.begin(), p.end(), t, [](double v, const AutoPoint& q) { return v < q.at(); });
  const AutoPoint& b = *it;
  const AutoPoint& a0 = *(it - 1);
  double span = b.at() - a0.at();  // (J-159: points may sit between ticks)
  if (span <= 0) return b.exact();
  double x = (t - a0.at()) / span;
  const double y = fl ? flAutoShape(p, static_cast<size_t>(it - p.begin()), x) : autoShape(b.shape, b.tension, x);
  const double va = a0.exact(), vb = b.exact();  // (J-163: exact values where a point has them)
  return va + (vb - va) * y;
}

double automationValue(const AutomationClip& a, double t) {
  if (a.points.empty()) return 0.0;
  if (a.loop > 0 && t >= static_cast<double>(a.loop)) t = std::fmod(t, static_cast<double>(a.loop));
  return pointsValue(a.points, t, a.flCurves);
}

int insertAutoPoint(AutomationClip& a, const AutoPoint& p) {
  auto it = std::upper_bound(a.points.begin(), a.points.end(), p.pos, [](Tick v, const AutoPoint& q) { return v < q.pos; });
  it = a.points.insert(it, p);
  return static_cast<int>(it - a.points.begin());
}

const char* autoShapeName(AutoShape s) {
  switch (s) {
    case AutoShape::Curve: return i18n::N_("Curve");
    case AutoShape::SCurve: return i18n::N_("S-curve");
    case AutoShape::Hold: return i18n::N_("Hold");
    case AutoShape::Stairs: return i18n::N_("Stairs");
    case AutoShape::Smooth: return C_("curve shape", "Smooth");
    case AutoShape::Pulse: return i18n::N_("Pulse");
    case AutoShape::Wave: return i18n::N_("Wave");
    case AutoShape::Curve2: return i18n::N_("Curve 2");
    case AutoShape::Curve3: return i18n::N_("Curve 3");
    case AutoShape::SCurve2: return i18n::N_("S-curve 2");
    case AutoShape::SCurve3: return i18n::N_("S-curve 3");
    case AutoShape::HalfSine: return i18n::N_("Half sine");
    case AutoShape::SmoothStairs: return i18n::N_("Smooth stairs");
    default: return "?";
  }
}

double AutomationLane::valueAt(double tick) const {
  if (inst.empty()) return 0.0;
  auto it = std::upper_bound(inst.begin(), inst.end(), tick, [](double v, const Instance& q) { return v < static_cast<double>(q.start); });
  const Instance& in = it == inst.begin() ? inst.front() : *(it - 1);
  double rel = it == inst.begin() ? 0.0 : std::min(tick, static_cast<double>(in.end)) - static_cast<double>(in.start);
  const AutomationClip& c = *in.clip;
  double v = automationValue(c, static_cast<double>(in.offset) + rel);
  if (circular) {  // K-480: unwrapped points: back onto the circle (1.0 and 0.0 are the same place)
    const double n = c.min + v * (c.max - c.min);
    return std::isfinite(n) ? n - std::floor(n) : 0.0;
  }
  return std::clamp(c.min + v * (c.max - c.min), 0.0, 1.0);
}

// True when the curve holds one value from a to b (valueAt's rules: up to the first point its own value counts,
// from a jump's tick on the last point there).
static bool flatBetween(const std::vector<AutoPoint>& pts, double a, double b) {
  if (b <= pts.front().at()) return true;
  auto next = a <= pts.front().at() ? pts.begin() : std::upper_bound(pts.begin(), pts.end(), a, [](double v, const AutoPoint& q) { return v < q.at(); });
  const double v = next == pts.begin() ? next->exact() : (next - 1)->exact();
  double reached = next == pts.begin() ? -std::numeric_limits<double>::infinity() : (next - 1)->at();
  for (; next != pts.end(); ++next) {
    if (next->at() > b) return reached >= b || next->exact() == v || next->shape == AutoShape::Hold;
    if (next->exact() != v) return false;
    reached = next->at();
  }
  return true;
}

// K-480: a parameter whose range is a full circle (its ends are the same place).
static bool circularParam(const Song& song, ObjectId owner, uint32_t index) {
  return index == static_cast<uint32_t>(MixerParam::Azimuth) && song.mixerTrack(owner) != nullptr;
}

// K-480: shifts each point by whole turns so that it lies within half a turn of the one before: the
// curve between two points then takes the shorter way round (170 -> -170 degrees moves 20 degrees).
static void unwrapTurns(AutomationClip& k) {
  const double r = static_cast<double>(k.max) - static_cast<double>(k.min);
  if (!(std::fabs(r) > 1e-9)) return;
  const double turn = 1.0 / std::fabs(r);  // one full circle in clip values
  for (size_t i = 1; i < k.points.size(); ++i) {
    const double prev = k.points[i - 1].exact(), cur = k.points[i].exact();
    const double shift = -turn * std::round((cur - prev) / turn);
    if (shift == 0.0) continue;
    const double e = cur + shift;
    k.points[i].value = static_cast<float>(e);
    k.points[i].fine = e - static_cast<double>(k.points[i].value);
  }
}

void takeShortArcs(const Song& song, AutomationLane& lane) {
  if (lane.circular || !circularParam(song, lane.owner, lane.index)) return;
  lane.circular = true;
  std::map<const AutomationClip*, std::shared_ptr<const AutomationClip>> arcs;  // one copy per curve
  for (auto& in : lane.inst) {
    auto& arc = arcs[in.clip.get()];
    if (!arc) {
      AutomationClip k = *in.clip;
      unwrapTurns(k);
      arc = std::make_shared<const AutomationClip>(std::move(k));
    }
    in.clip = arc;
  }
}

bool AutomationLane::constantBetween(double a, double b) const {
  if (inst.empty()) return true;  // valueAt is 0 everywhere
  if (b < a) std::swap(a, b);
  auto find = [this](double t) {
    return std::upper_bound(inst.begin(), inst.end(), t, [](double v, const Instance& q) { return v < static_cast<double>(q.start); });
  };
  const auto ia = find(a), ib = find(b);
  if (ia != ib) return false;  // an instance starts inside the range
  if (ia == inst.begin()) return true;  // before the first instance: its start value throughout
  const Instance& in = *(ia - 1);
  const AutomationClip& c = *in.clip;
  if (c.points.empty()) return true;
  const double s = static_cast<double>(in.start), e = static_cast<double>(in.end);
  if (a >= e) return true;  // past the clip's end: its end value
  if (c.loop > 0) return false;
  const double off = static_cast<double>(in.offset);
  const double xa = off + (a - s), xb = off + (std::min(b, e) - s);  // content positions, worked out as valueAt does (it clamps at the end)
  return flatBetween(c.points, xa, xb);
}

bool AutomationLane::sendsAt(double tick) const {
  if (inst.empty()) return false;
  auto it = std::upper_bound(inst.begin(), inst.end(), tick, [](double v, const Instance& q) { return v < static_cast<double>(q.start); });
  if (it == inst.begin()) return !inst.front().clip->events;  // before the first instance
  const Instance& in = *(it - 1);
  const AutomationClip& c = *in.clip;
  if (!c.events) return true;
  if (tick >= static_cast<double>(in.end) || c.points.empty()) return false;
  double t = static_cast<double>(in.offset) + tick - static_cast<double>(in.start);
  if (c.loop > 0 && t >= static_cast<double>(c.loop)) t = std::fmod(t, static_cast<double>(c.loop));
  return t >= c.points.front().at();
}

bool AutomationLane::hasEvents() const {
  for (const Instance& in : inst)
    if (in.clip && in.clip->events) return true;
  return false;
}

double AutomationLane::nextEventStep(double tick) const {
  double best = std::numeric_limits<double>::infinity();
  for (const Instance& in : inst) {
    const double s = static_cast<double>(in.start), e = static_cast<double>(in.end);
    if (s >= best) break;  // sorted by start
    if (!in.clip || !in.clip->events || e <= tick || in.clip->points.empty()) continue;
    const std::vector<AutoPoint>& pts = in.clip->points;
    const bool strict = s <= tick;  // a point exactly at `tick` is not after it
    const double from = std::max(tick, s), off = static_cast<double>(in.offset);
    double cf = off + from - s;  // content position
    // First point at (or after, when strict) content position x within [0, lim).
    // R07-06: a binary search (points are sorted): the linear scan ran once per control block over
    // every point, so a long recorded take (thousands of points) slowed playback and bounces many times.
    auto first = [&](double x, double lim) -> double {
      const auto it = strict ? std::upper_bound(pts.begin(), pts.end(), x, [](double v, const AutoPoint& q) { return v < q.at(); })
                             : std::lower_bound(pts.begin(), pts.end(), x, [](const AutoPoint& q, double v) { return q.at() < v; });
      if (it == pts.end() || it->at() >= lim) return -1.0;
      return it->at();
    };
    double q = -1.0;
    const Tick L = in.clip->loop;
    if (L > 0) {
      const double len = static_cast<double>(L);
      const double base = std::floor(cf / len) * len;
      q = first(cf - base, len);
      if (q >= 0) q += base;
      else if (pts.front().at() < len) q = base + len + pts.front().at();
    } else {
      q = first(cf, std::numeric_limits<double>::infinity());
    }
    if (q < 0) continue;
    const double at = s + (q - off);
    if (at < e && at > tick) best = std::min(best, at);
  }
  return best;
}

std::vector<AutomationLane> automationLanes(const Song& song) {
  std::map<std::pair<ObjectId, bool>, std::shared_ptr<const AutomationClip>> copies;  // (curve, the placement loops)
  std::map<std::pair<ObjectId, uint32_t>, AutomationLane> lanes;
  // K-112B: a track whose automation mode is Off: its own automation clips and the parameter its
  // lane shows play no automation.
  std::set<std::pair<ObjectId, uint32_t>> offParams;
  for (const auto& t : song.tracks)
    if (t.autoMode == 0 && t.laneSet) offParams.insert({t.laneOwner, t.laneIndex});
  for (const auto& c : song.playlist) {
    if (c.kind != ClipKind::Automation || c.muted || c.start < song.live.areaEnd) continue;  // live area: launched by hand
    if (c.track >= 0 && static_cast<size_t>(c.track) < song.tracks.size() && song.tracks[static_cast<size_t>(c.track)].muted) continue;
    if (c.track >= 0 && static_cast<size_t>(c.track) < song.tracks.size() && song.tracks[static_cast<size_t>(c.track)].autoMode == 0) continue;
    const AutomationClip* a = song.automation(c.source);
    if (!a || a->points.empty() || a->owner == kNoId) continue;
    if (!offParams.empty() && offParams.count({a->owner, a->index})) continue;
    // K-114: only a placement that loops repeats the curve (Clip::loop); the others hold its last value.
    // K-140: a cut clip that loops repeats its own part of the curve: one instance per pass.
    const bool own = c.loop && c.loopLength > 0;
    const bool loops = c.loop && a->loop > 0 && !own;
    auto& cp = copies[{a->id, loops}];
    if (!cp) {
      AutomationClip k = *a;
      if (!loops) k.loop = 0;
      cp = std::make_shared<const AutomationClip>(std::move(k));
    }
    AutomationLane& l = lanes[{a->owner, a->index}];
    l.owner = a->owner;
    l.index = a->index;
    if (own)
      for (const ClipPass& ps : clipPasses(song, c)) l.inst.push_back({c.start + ps.at, c.start + ps.at + ps.len, ps.content, cp});
    else
      l.inst.push_back({c.start, c.start + song.clipLength(c), c.offset, cp});
  }
  std::vector<AutomationLane> out;
  for (auto& [k, l] : lanes) {
    std::stable_sort(l.inst.begin(), l.inst.end(), [](const auto& x, const auto& y) { return x.start < y.start; });
    for (size_t i = 0; i + 1 < l.inst.size(); ++i) l.inst[i].end = std::min(l.inst[i].end, l.inst[i + 1].start);
    // Instances cut to nothing by a clip starting at the same tick go away.
    std::vector<AutomationLane::Instance> keep;
    for (size_t i = 0; i < l.inst.size(); ++i)
      if (l.inst[i].end > l.inst[i].start || i + 1 == l.inst.size()) keep.push_back(l.inst[i]);
    l.inst = std::move(keep);
    takeShortArcs(song, l);  // K-480
    out.push_back(std::move(l));
  }
  return out;
}

// ---------------------------------------------------------------------------
// Tempo map

void TempoMap::setConstant(double bpm, int ppq) {
  ppq_ = std::max(1, ppq);
  const double clamped = std::isfinite(bpm) ? std::clamp(bpm, 1.0, 1000.0) : 120.0;
  if (segs_.size() == 1) {
    segs_[0] = Seg{0.0, clamped, 0.0};
  } else {
    segs_.assign(1, Seg{0.0, clamped, 0.0});
  }
  finish();
}

void TempoMap::setSegments(const std::vector<std::pair<double, double>>& tickBpm, int ppq) {
  ppq_ = std::max(1, ppq);
  segs_.clear();
  for (const auto& [t, b] : tickBpm) {
    double bpm = std::clamp(b, 1.0, 1000.0);
    if (segs_.empty()) {
      segs_.push_back({0.0, bpm, 0.0});
    } else if (t > segs_.back().tick && bpm != segs_.back().bpm) {
      segs_.push_back({t, bpm, 0.0});
    }
  }
  if (segs_.empty()) segs_.push_back({0.0, 120.0, 0.0});
  finish();
}

void TempoMap::build(const Song& song) {
  const AutomationLane* lane = nullptr;
  auto lanes = automationLanes(song);
  for (const auto& l : lanes)
    if (l.targets(kSongId, static_cast<uint32_t>(SongParam::Tempo))) lane = &l;
  if (!lane) {
    setConstant(song.tempo, song.ppq);
    return;
  }
  auto desc = describeParam(song, songParam(SongParam::Tempo));
  Tick end = std::max(song.lengthTicks(), lane->inst.back().end) + song.ppq;
  Tick step = std::max<Tick>(1, song.ppq / 32);
  if (end / step > 200000) step = end / 200000 + 1;
  std::vector<std::pair<double, double>> pts;
  for (Tick t = 0; t < end; t += step) {
    double n = lane->valueAt(static_cast<double>(t) + static_cast<double>(step) * 0.5);
    pts.push_back({static_cast<double>(t), desc->clamp(desc->fromNormalized(n))});
  }
  setSegments(pts, song.ppq);
}

void TempoMap::finish() {
  uint64_t h = 1469598103934665603ull ^ static_cast<uint64_t>(ppq_);
  auto mix = [&](double v) {
    uint64_t b;
    static_assert(sizeof b == sizeof v, "double size");
    std::memcpy(&b, &v, sizeof b);
    h = (h ^ b) * 1099511628211ull;
  };
  double sec = 0;
  for (size_t i = 0; i < segs_.size(); ++i) {
    if (i > 0) sec += (segs_[i].tick - segs_[i - 1].tick) * 60.0 / (segs_[i - 1].bpm * ppq_);
    segs_[i].sec = sec;
    mix(segs_[i].tick);
    mix(segs_[i].bpm);
  }
  sig_ = h;
}

size_t TempoMap::segAt(double tick) const {
  auto it = std::upper_bound(segs_.begin(), segs_.end(), tick, [](double v, const Seg& s) { return v < s.tick; });
  return it == segs_.begin() ? 0 : static_cast<size_t>(it - segs_.begin()) - 1;
}

size_t TempoMap::segAtSec(double sec) const {
  auto it = std::upper_bound(segs_.begin(), segs_.end(), sec, [](double v, const Seg& s) { return v < s.sec; });
  return it == segs_.begin() ? 0 : static_cast<size_t>(it - segs_.begin()) - 1;
}

double TempoMap::secondsAt(double tick) const {
  const Seg& s = segs_[segAt(tick)];
  return s.sec + (tick - s.tick) * 60.0 / (s.bpm * ppq_);
}

double TempoMap::tickAtSeconds(double sec) const {
  const Seg& s = segs_[segAtSec(sec)];
  return s.tick + (sec - s.sec) * s.bpm * ppq_ / 60.0;
}

double TempoMap::samplesBetween(double t0, double t1, double sampleRate) const {
  size_t i = segAt(t0);
  if (segAt(t1) == i) return (t1 - t0) * (sampleRate * 60.0 / (segs_[i].bpm * ppq_));
  return (secondsAt(t1) - secondsAt(t0)) * sampleRate;
}

double TempoMap::tickAfterSamples(double t0, double samples, double sampleRate) const {
  size_t i = segAt(t0);
  double cand = t0 + samples / (sampleRate * 60.0 / (segs_[i].bpm * ppq_));
  if (segAt(cand) == i) return cand;
  return tickAtSeconds(secondsAt(t0) + samples / sampleRate);
}

// K-62: FL moves the control along the clip's curve and the plugin applies its own law to where the
// control is; points converted one by one would glide in the law's scale instead. A segment that
// strays from FL's values (over 0.1 dB, floor -80 dB) becomes straight pieces that follow them.
void followFlKnobLaw(const std::vector<AutoPoint>& fl, std::vector<AutoPoint>& out, const std::function<double(double)>& law) {
  if (fl.size() < 2 || fl.size() != out.size()) return;
  const auto close = [](double a, double b) {
    const double e = std::fabs(a - b);
    return e <= 1e-4 || e <= 0.0116 * std::max(std::fabs(a), std::fabs(b));
  };
  const auto trueAt = [&](size_t k, double u) {
    return law(static_cast<double>(fl[k - 1].value) + (static_cast<double>(fl[k].value) - fl[k - 1].value) * flAutoShape(fl, k, u));
  };
  std::vector<AutoPoint> res;
  res.push_back(out.front());
  for (size_t k = 1; k < fl.size(); ++k) {
    const double va = out[k - 1].value, vb = out[k].value;
    bool fits = true;
    for (int i = 1; i < 16 && fits; ++i) {
      const double u = i / 16.0;
      fits = close(trueAt(k, u), va + (vb - va) * flAutoShape(out, k, u));
    }
    if (fits || fl[k].pos <= fl[k - 1].pos) {
      res.push_back(out[k]);
      continue;
    }
    // Straight pieces, each halved until its middle is close.
    std::function<void(double, double, double, double, int)> split = [&](double u0, double y0, double u1, double y1, int depth) {
      const double um = 0.5 * (u0 + u1), ym = trueAt(k, um);
      if (depth < 9 && (depth < 1 || !close(ym, 0.5 * (y0 + y1)))) {
        split(u0, y0, um, ym, depth + 1);
        split(um, ym, u1, y1, depth + 1);
        return;
      }
      AutoPoint p;
      const double at = static_cast<double>(fl[k - 1].pos) + static_cast<double>(fl[k].pos - fl[k - 1].pos) * u1;
      p.pos = static_cast<Tick>(std::floor(at));
      p.frac = static_cast<float>(at - std::floor(at));
      p.value = static_cast<float>(y1);
      p.tension = 0.f;
      p.shape = AutoShape::Curve;
      res.push_back(p);
    };
    split(0.0, va, 1.0, trueAt(k, 1.0), 0);
  }
  out = std::move(res);
}

}  // namespace gl
