#include "Song.h"
#include "SongLookup.h"
#include "NoteBend.h"
#include "PluginParams.h"
#include "ClampSafe.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <set>

namespace gl {

namespace {
thread_local SongLookupStats tLookups;

template <typename V>
int indexOf(const V& v, ObjectId id) {
  ++tLookups.lookups;
  for (size_t i = 0; i < v.size(); ++i)
    if (v[i].id == id) {
      tLookups.visits += i + 1;
      return static_cast<int>(i);
    }
  tLookups.visits += v.size();
  ++tLookups.misses;
  if (id == kNoId) ++tLookups.noIdMisses;
  return -1;
}

// K-471 P4: the table of `v` (see IdIndex).
template <typename V>
void buildIndex(IdIndex& x, const V& v) {
  size_t cap = 16;
  while (cap < v.size() * 2) cap <<= 1;
  x.keys.assign(cap, 0);
  x.vals.assign(cap, -1);
  const size_t mask = cap - 1;
  for (size_t i = 0; i < v.size(); ++i) {
    size_t h = (static_cast<size_t>(v[i].id) * 2654435761u) & mask;
    while (x.vals[h] >= 0 && x.keys[h] != v[i].id) h = (h + 1) & mask;
    if (x.vals[h] < 0) {  // the first entry of an id keeps it (as a list search finds it)
      x.keys[h] = v[i].id;
      x.vals[h] = static_cast<int32_t>(i);
    }
  }
  x.data = v.data();
  x.size = v.size();
  ++tLookups.rebuilds;
  tLookups.visits += v.size();
}

int findInIndex(const IdIndex& x, ObjectId id) {
  if (x.vals.empty()) return -1;
  const size_t mask = x.vals.size() - 1;
  for (size_t h = (static_cast<size_t>(id) * 2654435761u) & mask;; h = (h + 1) & mask) {
    if (x.vals[h] < 0) return -1;
    if (x.keys[h] == id) return x.vals[h];
  }
}

// The interface thread's look-up: the index, checked against the list; anything else as before.
template <typename V>
int indexOf(const V& v, ObjectId id, IdIndex& x) {
  if (!onInterfaceThread()) return indexOf(v, id);
  if (x.data != static_cast<const void*>(v.data()) || x.size != v.size()) buildIndex(x, v);
  ++tLookups.lookups;
  ++tLookups.visits;
  const int i = findInIndex(x, id);
  if (i >= 0 && static_cast<size_t>(i) < v.size() && v[static_cast<size_t>(i)].id == id) return i;
  --tLookups.lookups;  // counted again by the list search
  const int j = indexOf(v, id);
  if (j >= 0) buildIndex(x, v);  // the list changed under the index: rebuild it
  return j;
}

// Visits every tick value of the song (positions and lengths).
template <typename S, typename F>
void forEachTick(S& song, F&& fn) {
  for (auto& p : song.patterns)
    for (auto& [ch, ns] : p.notes)
      for (auto& n : ns) {
        fn(n.start);
        fn(n.length);
      }
  for (auto& c : song.playlist) {
    fn(c.start);
    fn(c.length);
    fn(c.offset);  // arrangement: content offset
  }
  // arrangement: automation points and markers
  for (auto& a : song.automations) {
    for (auto& pt : a.points) fn(pt.pos);
    fn(a.loop);
  }
  for (auto& m : song.markers) fn(m.pos);
  // pattern automation, parked arrangements, live area
  for (auto& p : song.patterns)
    for (auto& lane : p.automation) {
      for (auto& pt : lane.points) fn(pt.pos);
      fn(lane.loop);  // J-173: pattern automation clips loop too
    }
  for (size_t i = 0; i < song.arrangements.size(); ++i) {
    if (static_cast<int>(i) == song.currentArrangement) continue;
    auto& a = song.arrangements[i];
    for (auto& c : a.playlist) {
      fn(c.start);
      fn(c.length);
      fn(c.offset);
    }
    for (auto& m : a.markers) fn(m.pos);
    fn(a.live.areaEnd);
  }
  fn(song.live.areaEnd);
}
}  // namespace

Tick Song::patternContentLength(const Pattern& p) const {
  Tick len = patternLength(p);
  Tick bar = patternBarTicks(p);
  Tick end = 0;
  for (const auto& [ch, ns] : p.notes)
    for (const auto& n : ns) end = std::max(end, n.start + n.length);
  if (end > len && bar > 0) len = (end + bar - 1) / bar * bar;  // round up to whole bars
  return len;
}

Tick Song::clipLength(const Clip& c) const {
  if (c.length > 0) return c.length;
  if (c.kind == ClipKind::Automation) {  // arrangement: up to the last point (at least one beat)
    const AutomationClip* a = automation(c.source);
    Tick end = a && !a->points.empty() ? a->points.back().pos - c.offset : 0;
    return std::max<Tick>(end, beatTicks());
  }
  if (c.kind == ClipKind::Audio) return barTicks();  // audio clips always store their length
  const Pattern* p = pattern(c.pattern);
  return p ? patternContentLength(*p) : 0;
}

Tick Song::lengthTicks() const {
  Tick end = 0;
  for (const auto& c : playlist) end = std::max(end, c.start + clipLength(c));
  return end;
}

SongLfo* Song::lfo(ObjectId id) {
  if (id == kNoId) return nullptr;
  for (auto& l : lfos)
    if (l.id == id) return &l;
  return nullptr;
}
const SongLfo* Song::lfo(ObjectId id) const { return const_cast<Song*>(this)->lfo(id); }
int Song::lfoIndex(ObjectId id) const {
  for (size_t i = 0; i < lfos.size(); ++i)
    if (lfos[i].id == id) return static_cast<int>(i);
  return -1;
}

Channel* Song::channel(ObjectId id) {
  int i = indexOf(channels, id, idIndex_[0]);
  return i < 0 ? nullptr : &channels[static_cast<size_t>(i)];
}
const Channel* Song::channel(ObjectId id) const {
  int i = indexOf(channels, id, idIndex_[0]);
  return i < 0 ? nullptr : &channels[static_cast<size_t>(i)];
}
Pattern* Song::pattern(ObjectId id) {
  int i = indexOf(patterns, id, idIndex_[1]);
  return i < 0 ? nullptr : &patterns[static_cast<size_t>(i)];
}
const Pattern* Song::pattern(ObjectId id) const {
  int i = indexOf(patterns, id, idIndex_[1]);
  return i < 0 ? nullptr : &patterns[static_cast<size_t>(i)];
}
Clip* Song::clip(ObjectId id) {
  int i = indexOf(playlist, id, idIndex_[2]);
  return i < 0 ? nullptr : &playlist[static_cast<size_t>(i)];
}
const Clip* Song::clip(ObjectId id) const {
  int i = indexOf(playlist, id, idIndex_[2]);
  return i < 0 ? nullptr : &playlist[static_cast<size_t>(i)];
}
MixerTrack* Song::mixerTrack(ObjectId id) {
  int i = indexOf(mixer, id, idIndex_[3]);
  return i < 0 ? nullptr : &mixer[static_cast<size_t>(i)];
}
const MixerTrack* Song::mixerTrack(ObjectId id) const {
  int i = indexOf(mixer, id, idIndex_[3]);
  return i < 0 ? nullptr : &mixer[static_cast<size_t>(i)];
}
AutomationClip* Song::automation(ObjectId id) {
  int i = indexOf(automations, id, idIndex_[4]);
  return i < 0 ? nullptr : &automations[static_cast<size_t>(i)];
}
const AutomationClip* Song::automation(ObjectId id) const {
  int i = indexOf(automations, id, idIndex_[4]);
  return i < 0 ? nullptr : &automations[static_cast<size_t>(i)];
}
SongLookupStats songLookupStats() { return tLookups; }
void resetSongLookupStats() { tLookups = SongLookupStats{}; }

int Song::channelIndex(ObjectId id) const { return indexOf(channels, id, idIndex_[0]); }
int Song::patternIndex(ObjectId id) const { return indexOf(patterns, id, idIndex_[1]); }
int Song::clipIndex(ObjectId id) const { return indexOf(playlist, id, idIndex_[2]); }
int Song::mixerIndex(ObjectId id) const { return indexOf(mixer, id, idIndex_[3]); }

std::vector<int> flRouteOutputs(const Song& song, int mixerIndex) {
  std::vector<int> r;
  if (mixerIndex < 0 || static_cast<size_t>(mixerIndex) >= song.mixer.size()) return r;
  for (const Send& s : song.mixer[static_cast<size_t>(mixerIndex)].sends) {
    const int to = song.mixerIndex(s.to);
    if (to >= 0 && to != mixerIndex) r.push_back(to);
  }
  std::sort(r.begin(), r.end());
  r.erase(std::unique(r.begin(), r.end()), r.end());
  r.insert(r.begin(), mixerIndex);
  return r;
}

std::vector<int> flRouteInputs(const Song& song, int mixerIndex) {
  std::vector<int> r;
  if (mixerIndex < 0 || static_cast<size_t>(mixerIndex) >= song.mixer.size()) return r;
  const ObjectId id = song.mixer[static_cast<size_t>(mixerIndex)].id;
  r.push_back(mixerIndex);
  for (size_t i = 0; i < song.mixer.size(); ++i) {
    if (static_cast<int>(i) == mixerIndex) continue;
    for (const Send& s : song.mixer[i].sends)
      if (s.to == id) {
        r.push_back(static_cast<int>(i));
        break;
      }
  }
  return r;
}

int flRouteOutput(const Song& song, int mixerIndex, int n) {
  if (n <= 0) return -1;
  const std::vector<int> r = flRouteOutputs(song, mixerIndex);
  if (r.empty()) return -1;
  const int to = r[std::min(static_cast<size_t>(n), r.size() - 1)];
  return to == mixerIndex ? -1 : to;
}

int flRouteInput(const Song& song, int mixerIndex, int n) {
  if (n <= 0) return -1;
  const std::vector<int> r = flRouteInputs(song, mixerIndex);
  return static_cast<size_t>(n) < r.size() ? r[static_cast<size_t>(n)] : -1;
}

void ensureMixer(Song& song, int inserts) {
  if (!song.mixer.empty()) return;
  MixerTrack master;
  master.id = song.allocateId();
  master.name = "Master";
  song.mixer.push_back(master);
  for (int i = 0; i < inserts; ++i) {
    MixerTrack t;
    t.id = song.allocateId();
    t.sends.push_back({master.id, 1.0f, false});
    song.mixer.push_back(t);
  }
}

Song makeEmptySong() {
  Song s;
  ensureMixer(s);
  Pattern p;
  p.id = s.allocateId();
  p.name = "Pattern 1";
  s.patterns.push_back(p);
  return s;
}

bool canRoute(const Song& song, ObjectId from, ObjectId to) {
  if (from == to || !song.mixerTrack(from) || !song.mixerTrack(to)) return false;
  if (to != song.masterId() && from == song.masterId()) return false;  // master feeds the output only
  // Cycle if `from` is reachable from `to`.
  std::set<ObjectId> seen;
  std::function<bool(ObjectId)> reaches = [&](ObjectId x) {
    if (x == from) return true;
    if (!seen.insert(x).second) return false;
    const MixerTrack* t = song.mixerTrack(x);
    if (!t) return false;
    for (const auto& s : t->sends)
      if (reaches(s.to)) return true;
    return false;
  };
  return !reaches(to);
}

std::vector<ObjectId> mixerOrder(const Song& song) {
  // Depth-first post-order over the "sends to" graph from every track,
  // reversed, gives sources before destinations.
  std::vector<ObjectId> out;
  std::set<ObjectId> done, active;
  std::function<void(ObjectId)> visit = [&](ObjectId id) {
    if (done.count(id) || active.count(id)) return;  // `active` guards against bad (cyclic) data
    active.insert(id);
    if (const MixerTrack* t = song.mixerTrack(id))
      for (const auto& s : t->sends) visit(s.to);
    active.erase(id);
    done.insert(id);
    out.push_back(id);
  };
  // Started from the tracks in id order, not mixer order: the order (and so the engine's summing
  // order) does not change when tracks are moved in the mixer, so a reordered mixer renders bit for
  // bit the same (GitHub #46). Tracks made in order have rising ids: the same order as before.
  std::vector<ObjectId> roots;
  for (const auto& t : song.mixer) roots.push_back(t.id);
  std::sort(roots.begin(), roots.end());
  for (ObjectId id : roots) visit(id);
  std::reverse(out.begin(), out.end());
  // Keep the master last even if nothing routes to it.
  ObjectId m = song.masterId();
  auto it = std::find(out.begin(), out.end(), m);
  if (it != out.end()) {
    out.erase(it);
    out.push_back(m);
  }
  return out;
}

int countPpqRoundings(const Song& song, int newPpq) {
  int n = 0;
  forEachTick(song, [&](Tick t) {
    if ((static_cast<long double>(t) * newPpq / song.ppq) != rescaleTick(t, song.ppq, newPpq)) ++n;
  });
  return n;
}

int changePpq(Song& song, int newPpq) {
  int n = countPpqRoundings(song, newPpq);
  int old = song.ppq;
  std::vector<bool> explicitLen;
  for (const auto& c : song.playlist) explicitLen.push_back(c.length > 0);
  forEachTick(song, [&](Tick& t) { t = rescaleTick(t, old, newPpq); });
  // Notes and explicit clip lengths must stay at least one tick long
  // (a clip length of 0 means "pattern length").
  for (auto& p : song.patterns)
    for (auto& [ch, ns] : p.notes)
      for (auto& note : ns) {
        note.length = std::max<Tick>(note.length, 1);
        bend::rescale(note.bend, old, newPpq);  // K-25: bend points count ticks from the note start
        bend::rescale(note.pressure, old, newPpq);  // K-144: so do the expression lanes
        bend::rescale(note.timbre, old, newPpq);
      }
  for (size_t i = 0; i < song.playlist.size(); ++i)
    if (explicitLen[i]) song.playlist[i].length = std::max<Tick>(song.playlist[i].length, 1);
  song.ppq = newPpq;
  return n;
}

const ModLink* findModLink(const Song& song, ObjectId owner, uint32_t index) {
  for (const auto& l : song.modLinks)
    if (l.owner == owner && l.index == index && !l.isLfo()) return &l;
  return nullptr;
}

std::vector<const ModLink*> lfoLinksOn(const Song& song, ObjectId owner, uint32_t index) {
  std::vector<const ModLink*> out;
  for (const auto& l : song.modLinks)
    if (l.owner == owner && l.index == index && l.isLfo()) out.push_back(&l);
  return out;
}

bool keyModLinks(std::vector<ModLink>& links, Song& song) {
  bool changed = false;
  for (size_t i = 0; i < links.size(); ++i) {
    bool dup = links[i].id == kNoId;
    for (size_t k = 0; k < i && !dup; ++k) dup = links[k].id == links[i].id;
    if (!dup) continue;
    links[i].id = song.allocateId();
    changed = true;
  }
  return changed;
}

bool keyModLinks(Song& song) { return keyModLinks(song.modLinks, song); }

const ModLink* findLfoLink(const Song& song, ObjectId lfo, ObjectId owner, uint32_t index) {
  for (const auto& l : song.modLinks)
    if (l.owner == owner && l.index == index && l.isLfo() && l.sourceOwner == lfo) return &l;
  return nullptr;
}

bool isControllerSource(const Song& song, ObjectId owner, int slot) {
  if (slot == kSongLfoSlot) return song.lfo(owner) != nullptr;  // K-247: a board LFO
  if (slot == kLayerMacroSlot)  // K-169: a layer's macros; K-245: every channel's and mixer track's; K-100: the song's performance macros
    return owner == kSongId || song.channel(owner) != nullptr || song.mixerTrack(owner) != nullptr;
  const PluginState* ps = nullptr;
  if (slot < 0) {
    if (const Channel* c = song.channel(owner)) ps = &c->plugin;
  } else if (const MixerTrack* m = song.mixerTrack(owner)) {
    if (static_cast<size_t>(slot) < m->slots.size()) ps = &m->slots[static_cast<size_t>(slot)].plugin;
  }
  if (!ps || ps->empty()) return false;
  const PluginInfo* info = findPlugin(ps->type);
  return info && !info->outputs.empty();
}

int pruneModLinks(Song& song) {
  size_t before = song.modLinks.size();
  auto targetOk = [&](const ModLink& l) {
    if (l.owner == kSongId) return true;
    return song.channel(l.owner) != nullptr || song.mixerTrack(l.owner) != nullptr || song.lfo(l.owner) != nullptr;
  };
  song.modLinks.erase(std::remove_if(song.modLinks.begin(), song.modLinks.end(),
                                     [&](const ModLink& l) {
                                       return !isControllerSource(song, l.sourceOwner, l.sourceSlot) || !targetOk(l);
                                     }),
                      song.modLinks.end());
  return static_cast<int>(before - song.modLinks.size());
}

double applyModCurve(ModCurve c, double x) {
  x = x < 0 ? 0 : (x > 1 ? 1 : x);
  switch (c) {
    case ModCurve::Linear: return x;
    case ModCurve::Inverted: return 1.0 - x;
    case ModCurve::Log: return std::log1p(x * 99.0) / std::log(100.0);           // fast rise
    case ModCurve::InvLog: return (std::pow(100.0, x) - 1.0) / 99.0;             // slow rise
    case ModCurve::Switch: return x >= 0.5 ? 1.0 : 0.0;
    case ModCurve::Steps: return std::min(1.0, std::floor(x * 8.0) / 7.0);
    case ModCurve::FirstHalf: return std::min(1.0, x * 2.0);
    case ModCurve::LastHalf: return std::max(0.0, x * 2.0 - 1.0);
    case ModCurve::DeadZone: {
      constexpr double z = 0.1;  // centre dead zone
      if (std::fabs(x - 0.5) < z * 0.5) return 0.5;
      return x < 0.5 ? x / (1.0 - z) : 0.5 + (x - 0.5 - z * 0.5) / (1.0 - z);
    }
    case ModCurve::Exp:
    case ModCurve::SCurve:
    case ModCurve::Drawn: return applyModCurve(c, x, kCurveDefaultSteps, kCurveDefaultBend, nullptr, 0, nullptr);
    default: return x;
  }
}

namespace {
// (e^(k x) - 1) / (e^k - 1): k > 0 rises late, k < 0 early, k near 0 a straight line. Exactly 0 at 0
// and 1 at 1.
double expBend(double x, double k) {
  if (std::fabs(k) < 1e-6) return x;
  return std::expm1(k * x) / std::expm1(k);
}
constexpr double kBendRange = 8.0;  // a bend of 1: e^8, a strong curve that still moves at its slow end
double clampUnit(double x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }
}  // namespace

double drawnCurveAt(const LfoPoint* pts, int n, double x) {
  x = clampUnit(x);
  if (!pts || n <= 0) return x;
  if (x <= pts[0].x) return pts[0].y;
  if (x >= pts[n - 1].x) return pts[n - 1].y;
  int k = 0;  // the last point at or before x
  while (k + 2 < n && pts[k + 1].x <= x) ++k;
  const LfoPoint& a = pts[k];
  const LfoPoint& b = pts[k + 1];
  const double span = static_cast<double>(b.x) - a.x;
  double t = span > 1e-9 ? (x - a.x) / span : 0.0;
  t = t < 0 ? 0 : (t > 1 ? 1 : t);
  if (a.kind == kLfoPointStep) return a.y;
  if (a.kind == kLfoPointSmooth) {
    t = 0.5 - 0.5 * std::cos(t * 3.141592653589793);  // flat at both points, as on the LFO board
  } else {
    const double c = a.curve;  // the LFO board's bend of a line
    if (c > 0) t = std::pow(t, 1.0 + c * 4.0);
    else if (c < 0) t = 1.0 - std::pow(1.0 - t, 1.0 - c * 4.0);
  }
  return a.y + (static_cast<double>(b.y) - a.y) * t;
}

void normalizeCurveShape(CurveShape& s) {
  s.steps = std::clamp(s.steps, kCurveMinSteps, kCurveMaxSteps);
  s.bend = s.bend == s.bend ? std::clamp(s.bend, -1.0f, 1.0f) : kCurveDefaultBend;
  if (s.points.empty()) return;
  for (auto& p : s.points) {
    auto fix = [](float v, float lo, float hi, float def) { return v == v ? gl::clampSafe(v, lo, hi) : def; };
    p.x = fix(p.x, 0.0f, 1.0f, 0.0f);
    p.y = fix(p.y, 0.0f, 1.0f, 0.0f);
    p.curve = fix(p.curve, -1.0f, 1.0f, 0.0f);
    if (p.kind > kLfoPointStep) p.kind = kLfoPointCurve;
  }
  std::stable_sort(s.points.begin(), s.points.end(), [](const LfoPoint& a, const LfoPoint& b) { return a.x < b.x; });
  std::vector<LfoPoint> out;  // one point per place (the later one wins)
  out.reserve(s.points.size());
  for (const auto& p : s.points) {
    if (!out.empty() && std::fabs(out.back().x - p.x) < 1e-5f) out.back() = p;
    else out.push_back(p);
  }
  if (out.size() > static_cast<size_t>(kCurveMaxPoints)) {  // evenly thinned, the first and last kept
    std::vector<LfoPoint> thin;
    const size_t n = out.size();
    for (int i = 0; i < kCurveMaxPoints; ++i)
      thin.push_back(out[static_cast<size_t>(std::lround(static_cast<double>(i) * static_cast<double>(n - 1) / (kCurveMaxPoints - 1)))]);
    out = std::move(thin);
  }
  s.points = std::move(out);
}

void buildCurveTable(const std::vector<LfoPoint>& points, CurveTable& out) {
  CurveShape s;
  s.points = points;
  normalizeCurveShape(s);
  const LfoPoint* p = s.points.empty() ? nullptr : s.points.data();
  const int n = static_cast<int>(s.points.size());
  for (int i = 0; i <= kCurveTableSize; ++i)
    out[static_cast<size_t>(i)] = static_cast<float>(drawnCurveAt(p, n, static_cast<double>(i) / kCurveTableSize));
}

double curveTableAt(const CurveTable& t, double x) {
  const double pos = clampUnit(x) * kCurveTableSize;
  const int i = static_cast<int>(pos);
  if (i >= kCurveTableSize) return t[static_cast<size_t>(kCurveTableSize)];
  const double f = pos - i;
  return t[static_cast<size_t>(i)] + (static_cast<double>(t[static_cast<size_t>(i) + 1]) - t[static_cast<size_t>(i)]) * f;
}

double applyModCurve(ModCurve c, double x, int steps, float bend, const LfoPoint* points, int pointCount, const CurveTable* table) {
  switch (c) {
    case ModCurve::Steps: {
      // N even values: floor(x * N) / (N - 1) (N = 8 is the curve from before, to the bit).
      x = clampUnit(x);
      const int n = std::clamp(steps, kCurveMinSteps, kCurveMaxSteps);
      return std::min(1.0, std::floor(x * static_cast<double>(n)) / static_cast<double>(n - 1));
    }
    case ModCurve::Exp: {
      x = clampUnit(x);
      const double b = bend == bend ? std::clamp(static_cast<double>(bend), -1.0, 1.0) : 0.0;
      return clampUnit(expBend(x, b * kBendRange));
    }
    case ModCurve::SCurve: {
      // Two halves of the exponential, mirrored about the middle: a positive bend is flat at the ends
      // and steep in the middle, a negative one the other way round.
      x = clampUnit(x);
      const double k = (bend == bend ? std::clamp(static_cast<double>(bend), -1.0, 1.0) : 0.0) * kBendRange;
      return clampUnit(x < 0.5 ? 0.5 * expBend(2.0 * x, k) : 1.0 - 0.5 * expBend(2.0 * (1.0 - x), k));
    }
    case ModCurve::Drawn:
      if (table) return clampUnit(curveTableAt(*table, x));
      return clampUnit(drawnCurveAt(points, pointCount, x));
    default: return applyModCurve(c, x);
  }
}

double applyModCurve(ModCurve c, double x, const CurveShape& s, const CurveTable* table) {
  return applyModCurve(c, x, s.steps, s.bend, s.points.empty() ? nullptr : s.points.data(), static_cast<int>(s.points.size()), table);
}

std::vector<LfoPoint> curvePointsFrom(ModCurve c, const CurveShape& shape) {
  auto line = [](std::initializer_list<std::pair<float, float>> v, uint8_t kind = kLfoPointCurve) {
    std::vector<LfoPoint> out;
    for (const auto& p : v) out.push_back({p.first, p.second, 0.0f, kind});
    return out;
  };
  switch (c) {
    case ModCurve::Linear:
    case ModCurve::Formula: return line({{0.0f, 0.0f}, {1.0f, 1.0f}});
    case ModCurve::Inverted: return line({{0.0f, 1.0f}, {1.0f, 0.0f}});
    case ModCurve::Switch: return line({{0.0f, 0.0f}, {0.5f, 1.0f}}, kLfoPointStep);
    case ModCurve::FirstHalf: return line({{0.0f, 0.0f}, {0.5f, 1.0f}});
    case ModCurve::LastHalf: return line({{0.0f, 0.0f}, {0.5f, 0.0f}, {1.0f, 1.0f}});
    case ModCurve::DeadZone: return line({{0.0f, 0.0f}, {0.45f, 0.5f}, {0.55f, 0.5f}, {1.0f, 1.0f}});
    case ModCurve::Steps: {
      const int n = std::clamp(shape.steps, kCurveMinSteps, kCurveMaxSteps);
      std::vector<LfoPoint> out;
      for (int k = 0; k < n; ++k)
        out.push_back({static_cast<float>(k) / static_cast<float>(n), static_cast<float>(k) / static_cast<float>(n - 1), 0.0f, kLfoPointStep});
      return out;
    }
    case ModCurve::Drawn: {
      if (!shape.points.empty()) return shape.points;
      return line({{0.0f, 0.0f}, {1.0f, 1.0f}});
    }
    default: {  // Fast and slow rise, Exponential, S curve: 13 points along it, joined by lines
      std::vector<LfoPoint> out;
      for (int i = 0; i <= 12; ++i) {
        const float x = static_cast<float>(i) / 12.0f;
        out.push_back({x, static_cast<float>(applyModCurve(c, x, shape)), 0.0f, kLfoPointCurve});
      }
      return out;
    }
  }
}

std::string modCurveLabel(ModCurve c, const CurveShape& shape) {
  if (c == ModCurve::Steps) return "Steps (" + std::to_string(std::clamp(shape.steps, kCurveMinSteps, kCurveMaxSteps)) + ")";
  return modCurveName(c);
}

const char* modCurveName(ModCurve c) {
  static const char* names[] = {"Linear", "Inverted", "Fast rise", "Slow rise", "Switch", "Steps", "First half", "Second half",
                                "Centre dead zone", "Formula", "Exponential", "S curve", "Drawn"};
  static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(ModCurve::Count), "a name for every curve");
  int i = static_cast<int>(c);
  return i >= 0 && i < static_cast<int>(ModCurve::Count) ? names[i] : "?";
}

std::string mixerTrackName(const Song& song, size_t index) {
  if (index < song.mixer.size() && !song.mixer[index].name.empty()) return song.mixer[index].name;
  return index == 0 ? "Master" : "Insert " + std::to_string(index);
}

std::string busName(const Song& song, size_t index) {
  const std::string n = mixerTrackName(song, index);
  if (index > 0 && n.size() > 4 && n.compare(0, 4, "Aux ") == 0 && std::atoi(n.c_str() + 4) > 0) return "Bus " + n.substr(4);
  return n;
}

std::string playlistTrackName(const Song& song, size_t index) {
  if (index < song.tracks.size() && !song.tracks[index].name.empty()) return song.tracks[index].name;
  return "Track " + std::to_string(index + 1);
}

int channelMidiOutPort(const Channel& c) {
  if (c.plugin.type != "gl.midiout") return c.midiOutPort;
  const size_t k = static_cast<size_t>(pp::MoPort);
  return std::clamp(static_cast<int>(std::lround(k < c.plugin.params.size() ? c.plugin.params[k] : 0.0f)), 0, 255);
}

std::vector<std::vector<int>> midiPortListeners(const Song& s, std::vector<std::pair<ObjectId, ObjectId>>* loops) {
  const size_t n = s.channels.size();
  std::vector<std::vector<int>> out(n);
  std::vector<int> seen(n, 0), stack;
  int mark = 0;
  auto reaches = [&](int from, int to) {  // a path from -> to over the links kept so far
    ++mark;
    stack.assign(1, from);
    seen[static_cast<size_t>(from)] = mark;
    while (!stack.empty()) {
      const int c = stack.back();
      stack.pop_back();
      if (c == to) return true;
      for (int t : out[static_cast<size_t>(c)])
        if (seen[static_cast<size_t>(t)] != mark) seen[static_cast<size_t>(t)] = mark, stack.push_back(t);
    }
    return false;
  };
  for (size_t i = 0; i < n; ++i) {
    const int port = channelMidiOutPort(s.channels[i]);
    if (port < 0) continue;
    for (size_t j = 0; j < n; ++j) {
      if (j == i || s.channels[j].midiInPort != port) continue;
      if (reaches(static_cast<int>(j), static_cast<int>(i))) {
        if (loops) loops->emplace_back(s.channels[i].id, s.channels[j].id);
        continue;
      }
      out[i].push_back(static_cast<int>(j));
    }
  }
  return out;
}

}  // namespace gl
