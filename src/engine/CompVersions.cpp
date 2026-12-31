// Gridline - K-358 R4: comp versions of a take group. See CompVersions.h.
#include "CompVersions.h"
#include "../core/Meter.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include "../core/Automation.h"
#include "AudioRecord.h"
#include "ClipOps.h"
#include "TakeLanes.h"

namespace gl::comps {

namespace {

TakeComps* entry(Song& song, ObjectId group) {
  for (TakeComps& t : song.takeComps)
    if (t.group == group) return &t;
  return nullptr;
}

// Where each take's recording starts: its earliest clip by source position, back by what was cut off its front.
std::map<int, Tick> origins(const Song& song, ObjectId group) {
  std::map<int, std::pair<double, const Clip*>> first;  // take -> (content before the clip's start, the clip)
  if (group == kNoId) return {};
  for (const Clip& c : song.playlist) {
    if (c.takeGroup != group) continue;
    const bool line = c.kind != ClipKind::Audio || (!c.loop && c.warp.empty() && !c.reverse);  // else its place says it all
    const double before = !line ? 0.0 : c.kind == ClipKind::Audio ? clipSourceStart(song, c) : static_cast<double>(c.offset);
    auto [it, fresh] = first.emplace(c.take, std::make_pair(before, &c));
    if (!fresh && (before < it->second.first - 1e-9 || (before <= it->second.first + 1e-9 && c.start < it->second.second->start))) it->second = {before, &c};
  }
  std::map<int, Tick> out;
  TempoMap map;
  bool built = false;
  for (const auto& [take, f] : first) {
    const Clip& c = *f.second;
    Tick at = c.start;
    if (f.first > 1e-9 && c.kind != ClipKind::Audio) {
      at -= c.offset;
    } else if (f.first > 1e-9) {
      if (!built) map.build(song), built = true;
      const double s0 = map.secondsAt(static_cast<double>(c.start)), end = static_cast<double>(c.start + song.clipLength(c));
      const double secs = map.secondsAt(end) - s0, played = clipSourceAt(song, c, map, end) - f.first;
      const double speed = secs > 0 && played > 0 ? played / secs : 1.0;
      at = static_cast<Tick>(std::llround(map.tickAtSeconds(std::max(0.0, s0 - f.first / speed))));
    }
    out[take] = std::max<Tick>(0, at);
  }
  return out;
}

Tick startOf(const TakeComps& t, int take) {
  for (const auto& [k, at] : t.starts)
    if (k == take) return at;
  return 0;
}

// Notes where the takes the group has now start (those already gone keep what was noted).
void noteStarts(const Song& song, TakeComps& t, Tick at) {
  for (const auto& [take, o] : origins(song, t.group)) {
    const int k = take;
    t.starts.erase(std::remove_if(t.starts.begin(), t.starts.end(), [k](const auto& x) { return x.first == k; }), t.starts.end());
    if (o != at) t.starts.emplace_back(take, o - at);
  }
  std::sort(t.starts.begin(), t.starts.end());
}

// The group has clips in the arrangement on screen or in another one.
bool anywhere(const Song& song, ObjectId group) {
  auto in = [group](const std::vector<Clip>& v) { return std::any_of(v.begin(), v.end(), [group](const Clip& c) { return c.takeGroup == group; }); };
  if (in(song.playlist)) return true;
  for (size_t i = 0; i < song.arrangements.size(); ++i)
    if (static_cast<int>(i) != song.currentArrangement && in(song.arrangements[i].playlist)) return true;
  return false;
}

// The ranges where `take` of the group has clips.
Tick covered(const Song& song, ObjectId group, int take, Tick a, Tick b) {
  std::vector<std::pair<Tick, Tick>> v;
  for (const Clip& c : song.playlist)
    if (c.takeGroup == group && c.take == take) v.emplace_back(std::max(a, c.start), std::min(b, c.start + song.clipLength(c)));
  std::sort(v.begin(), v.end());
  Tick sum = 0, at = a;
  for (const auto& [x0, x1] : v) {
    const Tick s0 = std::max(x0, at);
    if (x1 > s0) sum += x1 - s0, at = x1;
  }
  return sum;
}

// Makes `pieces` play: every clip of the group muted, then each piece comped in. Returns the pieces with
// part or all of their audio gone.
int apply(Song& song, ObjectId group, const std::vector<CompPiece>& pieces, Tick at) {
  for (Clip& c : song.playlist)
    if (c.takeGroup == group) c.muted = true;
  takes::joinPieces(song, group);
  int missing = 0;
  for (const CompPiece& p : pieces) {
    const Tick a = at + p.a, b = at + p.b;
    if (b <= a) continue;
    if (covered(song, group, p.take, a, b) < b - a) ++missing;
    compTakes(song, group, a, b, p.take);
  }
  takes::joinPieces(song, group);
  return missing;
}

}  // namespace

Tick anchor(const Song& song, ObjectId group) {
  const std::map<int, Tick> origin = origins(song, group);
  if (origin.empty()) return -1;
  const TakeComps* t = find(song, group);
  if (!t) {
    Tick a = origin.begin()->second;
    for (const auto& [take, at] : origin) a = std::min(a, at);
    return a;
  }
  // Every take left says where the anchor is; most agree (a take moved by itself does not move it).
  std::map<Tick, int> votes;
  for (const auto& [take, at] : origin) ++votes[std::max<Tick>(0, at - startOf(*t, take))];
  Tick best = votes.begin()->first;
  for (const auto& [at, n] : votes)
    if (n > votes[best]) best = at;
  return best;
}

std::vector<CompPiece> snapshot(const Song& song, ObjectId group) {
  std::vector<CompPiece> v;
  const Tick at = anchor(song, group);
  if (at < 0) return v;
  for (const Clip& c : song.playlist)
    if (c.takeGroup == group && !c.muted) v.push_back({c.take, c.start - at, c.start + song.clipLength(c) - at});
  std::sort(v.begin(), v.end(), [](const CompPiece& x, const CompPiece& y) { return x.a != y.a ? x.a < y.a : x.take < y.take; });
  return v;
}

const TakeComps* find(const Song& song, ObjectId group) {
  for (const TakeComps& t : song.takeComps)
    if (t.group == group) return &t;
  return nullptr;
}

std::vector<std::string> names(const Song& song, ObjectId group) {
  std::vector<std::string> v;
  if (const TakeComps* t = find(song, group))
    for (const CompVersion& c : t->versions) v.push_back(c.name);
  else
    v.push_back("Comp 1");  // a name (song data, shared): not translated, as record setups' "Setup N"
  return v;
}

int active(const Song& song, ObjectId group) {
  const TakeComps* t = find(song, group);
  return t ? t->active : 0;
}

std::string newName(const Song& song, ObjectId group) {
  const std::vector<std::string> used = names(song, group);
  for (int n = 1;; ++n) {
    std::string s = "Comp " + std::to_string(n);
    if (std::find(used.begin(), used.end(), s) == used.end()) return s;
  }
}

int addVersion(Song& song, ObjectId group) {
  const Tick at = anchor(song, group);
  if (at < 0) return -1;
  prune(song);
  const std::vector<CompPiece> now = snapshot(song, group);
  TakeComps* t = entry(song, group);
  if (!t) {
    song.takeComps.push_back(TakeComps{group, 0, {CompVersion{names(song, group)[0], now}}, {}});
    t = &song.takeComps.back();
  }
  noteStarts(song, *t, at);
  t->versions[static_cast<size_t>(t->active)].pieces = now;
  const std::string name = newName(song, group);
  t = entry(song, group);
  t->versions.push_back(CompVersion{name, now});
  t->active = static_cast<int>(t->versions.size()) - 1;
  return t->active;
}

SwitchResult switchTo(Song& song, ObjectId group, int index) {
  SwitchResult r;
  TakeComps* t = entry(song, group);
  const Tick at = anchor(song, group);
  if (!t || at < 0 || index < 0 || index >= static_cast<int>(t->versions.size()) || index == t->active) return r;
  noteStarts(song, *t, at);
  t->versions[static_cast<size_t>(t->active)].pieces = snapshot(song, group);
  const std::vector<CompPiece> next = t->versions[static_cast<size_t>(index)].pieces;
  t->active = index;
  r.missing = apply(song, group, next, at);
  r.changed = true;
  return r;
}

bool rename(Song& song, ObjectId group, int index, const std::string& name) {
  TakeComps* t = entry(song, group);
  if (!t || index < 0 || index >= static_cast<int>(t->versions.size()) || name.empty() || name.size() > 200) return false;
  for (size_t i = 0; i < t->versions.size(); ++i)
    if (t->versions[i].name == name) return false;  // also: the same name again
  t->versions[static_cast<size_t>(index)].name = name;
  return true;
}

bool remove(Song& song, ObjectId group, int index) {
  TakeComps* t = entry(song, group);
  if (!t || index < 0 || index >= static_cast<int>(t->versions.size()) || t->versions.size() < 2) return false;
  if (index == t->active) switchTo(song, group, index > 0 ? index - 1 : 1);
  t = entry(song, group);
  t->versions.erase(t->versions.begin() + index);
  if (t->active > index) --t->active;
  if (t->versions.size() < 2) drop(song, group);  // one version: the clips are its comp
  return true;
}

bool step(Song& song, ObjectId group, int dir) {
  const TakeComps* t = find(song, group);
  if (!t || t->versions.size() < 2 || dir == 0) return false;
  const int n = static_cast<int>(t->versions.size());
  return switchTo(song, group, ((t->active + (dir > 0 ? 1 : -1)) % n + n) % n).changed;
}

bool drop(Song& song, ObjectId group) {
  const size_t n = song.takeComps.size();
  song.takeComps.erase(std::remove_if(song.takeComps.begin(), song.takeComps.end(), [&](const TakeComps& t) { return t.group == group; }),
                       song.takeComps.end());
  return song.takeComps.size() != n;
}

bool usedByAVersion(const Song& song, ObjectId group, int take, Tick start, Tick end) {
  const TakeComps* t = find(song, group);
  const Tick at = anchor(song, group);
  if (!t || at < 0) return false;
  for (size_t i = 0; i < t->versions.size(); ++i) {
    if (static_cast<int>(i) == t->active) continue;  // the active version is the clips themselves
    for (const CompPiece& p : t->versions[i].pieces)
      if (p.take == take && at + p.a < end && at + p.b > start) return true;
  }
  return false;
}

void copyGroups(Song& song, std::vector<Clip>& copies) {
  std::map<ObjectId, int> count;
  std::map<ObjectId, std::set<int>> takesOf;
  for (const Clip& c : copies)
    if (c.takeGroup != kNoId) ++count[c.takeGroup], takesOf[c.takeGroup].insert(c.take);
  std::map<ObjectId, ObjectId> fresh;
  for (const auto& [g, n] : count) {
    int have = 0;
    for (const Clip& c : song.playlist) have += c.takeGroup == g ? 1 : 0;
    const bool whole = n >= have;  // the whole group (or one cut away)
    if (!whole && takesOf[g].size() < 2) {  // parts of one take: plain clips
      fresh[g] = kNoId;
      continue;
    }
    const ObjectId ng = song.allocateId();
    fresh[g] = ng;
    if (const TakeComps* t = find(song, g); t && whole) {  // its versions too
      TakeComps k = *t;
      k.group = ng;
      song.takeComps.push_back(std::move(k));
    }
  }
  for (Clip& c : copies)
    if (c.takeGroup != kNoId) {
      c.takeGroup = fresh[c.takeGroup];
      if (c.takeGroup == kNoId) c.take = 0;
    }
}

int firstBar(const Song& song, ObjectId group) {
  Tick at = -1;
  for (const Clip& c : song.playlist)
    if (c.takeGroup == group && (at < 0 || c.start < at)) at = c.start;
  return at < 0 ? 0 : static_cast<int>(MeterMap(song).barIndex(at)) + 1;
}

bool locked(const Song& song, ObjectId group) {
  for (const Clip& c : song.playlist)
    if (c.takeGroup == group && group != kNoId && c.track >= 0 && static_cast<size_t>(c.track) < song.tracks.size() &&
        song.tracks[static_cast<size_t>(c.track)].locked)
      return true;
  return false;
}

ObjectId stepGroup(const Song& song, const std::vector<ObjectId>& selectedClips) {
  for (ObjectId id : selectedClips)
    if (const Clip* c = song.clip(id); c && c->takeGroup != kNoId && find(song, c->takeGroup)) return c->takeGroup;
  for (const TakeComps& t : song.takeComps)
    if (firstBar(song, t.group) > 0 && !locked(song, t.group)) return t.group;
  return kNoId;
}

int prune(Song& song) {
  const size_t n = song.takeComps.size();
  song.takeComps.erase(std::remove_if(song.takeComps.begin(), song.takeComps.end(), [&](const TakeComps& t) { return !anywhere(song, t.group); }),
                       song.takeComps.end());
  return static_cast<int>(n - song.takeComps.size());
}

}  // namespace gl::comps
