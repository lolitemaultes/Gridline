// Gridline - K-534: core/TrackModel (moved out of app/LogicPlugins.cpp unchanged): a playlist track's
// sound, its channel strip and its automation lane, on the test song and small songs built here.
#include "Check.h"
#include "core/Document.h"
#include "core/TrackModel.h"
#include "fixtures/TestSong.h"

using namespace gl;

int main() {
  const Song s = makeTestSong();
  // The demo song's tracks: each pattern region's first channel with notes or steps is the track's sound,
  // and that channel's mixer track its strip (never the master).
  int checked = 0;
  for (int t = 0; t < static_cast<int>(s.tracks.size()); ++t) {
    const Clip* first = nullptr;
    for (const Clip& k : s.playlist)
      if (k.track == t && k.kind == ClipKind::Pattern && (!first || k.start < first->start)) first = &k;
    if (!first) continue;
    const Channel* c = trackmodel::trackSound(s, t, nullptr);
    expect(c != nullptr, ("track " + std::to_string(t) + " plays a sound").c_str());
    if (!c) continue;
    const Pattern* p = s.pattern(first->pattern);
    expect(p && (p->notes.count(c->id) || p->steps.count(c->id)), "the sound is one the track's first region plays");
    const MixerTrack* m = trackmodel::trackStrip(s, t);
    expect(m == nullptr || m->id != s.mixer[0].id, "a strip is never the master");
    ++checked;
  }
  expect(checked > 0, "the demo song has tracks with regions");
  expect(trackmodel::trackSound(s, -1, nullptr) == nullptr && trackmodel::trackSound(s, 9999, nullptr) == nullptr, "out of range: no sound");
  expect(trackmodel::trackStrip(s, -1) == nullptr && trackmodel::trackStrip(s, 9999) == nullptr, "out of range: no strip");

  // A track whose one pattern plays the Kick: its strip is the Kick's mixer track.
  {
    Song x = makeTestSong();
    const ObjectId kick = x.channels[0].id;
    Clip c;
    c.id = 900001;
    c.kind = ClipKind::Pattern;
    c.track = static_cast<int>(x.tracks.size()) - 1;
    c.start = 0, c.length = 96;
    for (const Pattern& p : x.patterns)
      if (p.notes.count(kick) || p.steps.count(kick)) {
        bool onlyKick = true;
        for (const Channel& ch : x.channels)
          if (ch.id != kick && (p.notes.count(ch.id) || p.steps.count(ch.id))) onlyKick = false;
        if (onlyKick) c.pattern = p.id;
      }
    if (c.pattern != kNoId) {
      x.playlist.push_back(c);
      expect(trackmodel::trackSound(x, c.track, nullptr) == x.channel(kick), "a Kick-only region: the Kick");
      expect(trackmodel::trackStrip(x, c.track) == x.mixerTrack(x.channel(kick)->mixerTrack), "its strip: the Kick's mixer track");
      expect(trackmodel::trackSound(x, c.track, &x.playlist.back()) == x.channel(kick), "the given region first");
    }
    // An empty track keeps the sound it kept, else nothing.
    const int empty = c.track - 1;
    bool none = true;
    for (const Clip& k : x.playlist) none = none && k.track != empty;
    if (none && empty >= 0) {
      expect(trackmodel::trackSound(x, empty, nullptr) == nullptr || trackmodel::trackSound(x, empty, nullptr) == x.channel(x.tracks[static_cast<size_t>(empty)].sound),
             "an empty track: the sound it kept, or none");
      x.tracks[static_cast<size_t>(empty)].sound = kick;
      expect(trackmodel::trackSound(x, empty, nullptr) == x.channel(kick), "an empty track keeps its sound (R08-07)");
    }
  }
  // The automation lane: an automation clip on a track with a lane is the lane's; others are not.
  {
    Song x = makeTestSong();
    Clip a;
    a.kind = ClipKind::Automation;
    a.track = 0;
    x.tracks[0].laneSet = true;
    expect(trackmodel::laneSetClip(x, a), "an automation clip on a lane track is the lane's");
    x.tracks[0].laneSet = false;
    expect(!trackmodel::laneSetClip(x, a), "no lane: a region");
    a.kind = ClipKind::Pattern;
    x.tracks[0].laneSet = true;
    expect(!trackmodel::laneSetClip(x, a), "a pattern clip is never the lane's");
    a.kind = ClipKind::Automation;
    a.track = -1;
    expect(!trackmodel::laneSetClip(x, a), "no track: no lane");
  }
  return finish();
}
