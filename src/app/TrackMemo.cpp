// Gridline - the track model's answers for the open song, memoised (TrackMemo.h).
#include "TrackMemo.h"
#include <vector>
#include "../core/TrackModel.h"
#include "App.h"

namespace gl::trackmemo {

namespace {
struct Memo {
  const Song* song = nullptr;
  uint64_t rev = ~0ull;
  std::vector<const Channel*> sound;
  std::vector<const MixerTrack*> strip;
  std::vector<char> soundDone, stripDone;
};
Memo& memo(const App& a) {
  static Memo m;
  const Song& s = a.doc.song();
  const uint64_t rev = a.doc.shapeRevision();  // K-471 P2: kept across a knob drag
  if (m.song != &s || m.rev != rev || m.sound.size() != s.tracks.size()) {
    m.song = &s, m.rev = rev;
    m.sound.assign(s.tracks.size(), nullptr), m.strip.assign(s.tracks.size(), nullptr);
    m.soundDone.assign(s.tracks.size(), 0), m.stripDone.assign(s.tracks.size(), 0);
  }
  return m;
}
}  // namespace

const Channel* sound(const App& a, int track) {
  Memo& m = memo(a);
  if (track < 0 || track >= static_cast<int>(m.sound.size())) return nullptr;
  const size_t t = static_cast<size_t>(track);
  if (!m.soundDone[t]) m.sound[t] = trackmodel::trackSound(a.doc.song(), track, nullptr), m.soundDone[t] = 1;
  return m.sound[t];
}

const MixerTrack* strip(const App& a, int track) {
  Memo& m = memo(a);
  if (track < 0 || track >= static_cast<int>(m.strip.size())) return nullptr;
  const size_t t = static_cast<size_t>(track);
  if (!m.stripDone[t]) m.strip[t] = trackmodel::trackStrip(a.doc.song(), track), m.stripDone[t] = 1;
  return m.strip[t];
}

int focusTrack(const App& a) {
  const Song& s = a.doc.song();
  for (const Clip& c : s.playlist)
    if (a.playlist.selected.count(c.id)) return c.track;
  if (!a.playlist.trackSel.empty()) return *a.playlist.trackSel.begin();
  const int n = static_cast<int>(s.tracks.size());
  if (a.selChannel != kNoId)
    for (int t = 0; t < n; ++t)
      if (const Channel* c = sound(a, t); c && c->id == a.selChannel) return t;
  return n > 0 ? 0 : -1;
}

}  // namespace gl::trackmemo
