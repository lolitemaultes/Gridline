// Gridline — K-581: what a locked playlist track protects (see ClipLock.h).
#include "ClipLock.h"
#include <algorithm>
#include <unordered_map>
#include "Arrangements.h"
#include "Document.h"

namespace gl::cliplock {

bool locked(const Song& s, int track) {
  return track >= 0 && static_cast<size_t>(track) < s.tracks.size() && s.tracks[static_cast<size_t>(track)].locked;
}

bool locked(const Song& s, const Clip& c) { return locked(s, c.track); }

bool locked(const Song& s, ObjectId clip) {
  const Clip* c = s.clip(clip);
  return c && locked(s, *c);
}

int track(const Song& s, const std::set<ObjectId>& clips) {
  int first = -1;
  for (ObjectId id : clips)
    if (const Clip* c = s.clip(id); c && locked(s, *c) && (first < 0 || c->track < first)) first = c->track;
  return first;
}

std::set<ObjectId> free(const Song& s, const std::set<ObjectId>& clips) {
  std::set<ObjectId> out;
  for (ObjectId id : clips)
    if (!locked(s, id)) out.insert(id);
  return out;
}

bool pick(Document& d, std::set<ObjectId>& clips) {
  const int t = track(d.song(), clips);
  if (t < 0) return true;
  clips = free(d.song(), clips);
  if (!clips.empty()) return true;
  d.refuseLocked(t);
  return false;
}

bool pick(Document& d, ObjectId clip) {
  std::set<ObjectId> one{clip};
  return pick(d, one);
}

bool changes(const Clip& before, const Clip& after) {
  Clip x = after;
  x.name = before.name;
  x.takeRating = before.takeRating;
  return !(x == before);
}

int touched(const Song& before, const Song& after) {
  bool any = false;
  for (const PlaylistTrack& t : before.tracks) any = any || t.locked;
  if (!any) return -1;
  // Another arrangement is shown now: its clips are other clips.
  if (before.currentArrangement != after.currentArrangement || before.arrangements.size() != after.arrangements.size()) return -1;
  const bool sameTracks = before.tracks == after.tracks;
  const bool fewer = after.tracks.size() < before.tracks.size();
  std::unordered_map<ObjectId, const Clip*> now;
  now.reserve(after.playlist.size());
  for (const Clip& c : after.playlist) now.emplace(c.id, &c);
  std::vector<int> to(before.tracks.size(), -1);  // where each locked track stands now
  for (const Clip& c : before.playlist) {
    if (!locked(before, c)) continue;
    const auto it = now.find(c.id);
    if (it == now.end()) {
      if (fewer) continue;  // its track was deleted
      return c.track;
    }
    const Clip& n = *it->second;
    int& t = to[static_cast<size_t>(c.track)];
    if (t < 0) t = n.track;
    Clip x = n;
    x.track = c.track;
    if (n.track == c.track && !locked(after, n)) continue;  // the same edit unlocked the track
    if (n.track != t || (sameTracks && n.track != c.track) || !locked(after, n) || changes(c, x)) return c.track;
  }
  if (sameTracks) {  // a clip that was not on a locked track is on one now
    std::set<ObjectId> had;
    for (const Clip& c : before.playlist)
      if (locked(before, c)) had.insert(c.id);
    for (const Clip& c : after.playlist)
      if (locked(after, c) && !had.count(c.id)) return c.track;
  }
  return -1;
}

namespace {
bool lockedIn(const std::vector<PlaylistTrack>& tracks, const Clip& c) {
  return c.track >= 0 && static_cast<size_t>(c.track) < tracks.size() && tracks[static_cast<size_t>(c.track)].locked;
}
bool anyLocked(const std::vector<PlaylistTrack>& tracks) {
  return std::any_of(tracks.begin(), tracks.end(), [](const PlaylistTrack& t) { return t.locked; });
}
}  // namespace

Held touchedParked(const Song& before, const Song& after) {
  // Another one shown, one added or deleted: whole arrangements, not their clips.
  if (before.currentArrangement != after.currentArrangement || before.arrangements.size() != after.arrangements.size()) return {};
  std::unordered_map<ObjectId, std::pair<const Clip*, bool>> now;  // by id, as the arrangements may be in another order
  for (size_t i = 0; i < before.arrangements.size(); ++i) {
    const Arrangement& a = before.arrangements[i];
    if (static_cast<int>(i) == before.currentArrangement || !anyLocked(a.tracks) || a.playlist == after.arrangements[i].playlist) continue;
    if (now.empty())
      for (size_t k = 0; k < after.arrangements.size(); ++k)
        if (static_cast<int>(k) != after.currentArrangement)
          for (const Clip& c : after.arrangements[k].playlist) now[c.id] = {&c, lockedIn(after.arrangements[k].tracks, c)};
    for (const Clip& c : a.playlist) {
      if (!lockedIn(a.tracks, c)) continue;
      const auto it = now.find(c.id);
      if (it == now.end() || (it->second.second && changes(c, *it->second.first))) return {c.track, static_cast<int>(i)};
    }
  }
  return {};
}

Held holder(const Song& s, ClipKind kind, ObjectId source) {
  auto of = [&](const Clip& c) { return c.kind == kind && (kind == ClipKind::Pattern ? c.pattern : c.source) == source; };
  for (const Clip& c : s.playlist)
    if (of(c) && locked(s, c)) return {c.track, -1};
  for (size_t i = 0; i < s.arrangements.size(); ++i)
    if (static_cast<int>(i) != s.currentArrangement)
      for (const Clip& c : s.arrangements[i].playlist)
        if (of(c) && lockedIn(s.arrangements[i].tracks, c)) return {c.track, static_cast<int>(i)};
  return {};
}

std::string trackText(const Song& s, const Held& h) {
  if (!h) return {};
  if (h.arrangement < 0) return playlistTrackName(s, static_cast<size_t>(h.track));
  const auto& tracks = s.arrangements[static_cast<size_t>(h.arrangement)].tracks;
  const size_t t = static_cast<size_t>(h.track);
  return (t < tracks.size() && !tracks[t].name.empty() ? tracks[t].name : "Track " + std::to_string(t + 1)) + " (" + arrangementName(s, h.arrangement) + ")";
}

int freeTrack(const Song& s, int after, Tick a, Tick b, const std::vector<Span>& taken, ObjectId except) {
  std::set<int> busy;
  for (const Clip& c : s.playlist)
    if (c.id != except && c.start < b && c.start + s.clipLength(c) > a) busy.insert(c.track);
  for (const Span& t : taken)
    if (t.start < b && t.end > a) busy.insert(t.track);
  for (int t = std::max(-1, after) + 1; t < kMaxPlaylistTracks; ++t) {
    const bool plain = t >= static_cast<int>(s.tracks.size()) || s.tracks[static_cast<size_t>(t)].mode == TrackMode::Unassigned;
    if (plain && !locked(s, t) && !busy.count(t)) return t;
  }
  return -1;
}

}  // namespace gl::cliplock
