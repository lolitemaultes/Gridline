// Gridline - patterns dropped on the playlist: the tracks several land on, and the pattern's name on the
// playlist track and the mixer track.
#include "Check.h"
#include "core/Arrangements.h"
#include "core/Document.h"
#include "core/Project.h"
#include "core/TrackModes.h"
#include "engine/PlaylistTools.h"

using namespace gl;

namespace {

struct Fixture {
  Document d{makeEmptySong()};
  ObjectId bass = kNoId, lead = kNoId, pad = kNoId;
  ObjectId pBass = kNoId, pBoth = kNoId, pPad = kNoId, pEmpty = kNoId;
  Fixture() {
    bass = d.addChannel("Bass synth", "gl.synth");
    lead = d.addChannel("Lead synth", "gl.synth");
    pad = d.addChannel("Pad synth", "gl.synth");
    d.editSong("route", [&](Song& s) {
      s.channel(bass)->mixerTrack = s.mixer[1].id;
      s.channel(lead)->mixerTrack = s.mixer[2].id;
      s.tracks.resize(12);
    });
    pBass = d.addPattern("Verse bass");
    pBoth = d.addPattern("Hook");
    pPad = d.addPattern("Wash");
    pEmpty = d.addPattern("Sketch");
    const std::vector<uint8_t> hit(16, 100);
    d.setSteps(pBass, bass, hit);
    d.setSteps(pBoth, bass, hit);
    d.setSteps(pBoth, lead, hit);
    d.setSteps(pPad, pad, hit);
  }
  void drop(int track, ObjectId pattern) {
    d.editSong("add clip", [&](Song& s) { pltools::dropSources(s, {{ClipKind::Pattern, pattern}}, {track}, 0); });
  }
  const std::string& track(int i) const { return d.song().tracks[static_cast<size_t>(i)].name; }
  const std::string& insert(int i) const { return d.song().mixer[static_cast<size_t>(i)].name; }
};

void names() {
  Fixture f;
  const std::string master = f.insert(0);
  f.drop(0, f.pBass);
  expect(f.track(0) == "Verse bass", "a track with no name takes the pattern's");
  expect(f.insert(1) == "Verse bass", "so does the mixer track the pattern plays into");
  f.drop(0, f.pPad);
  expect(f.track(0) == "Verse bass", "a second pattern on the track leaves the name");
  expect(f.insert(0) == master && f.d.song().channel(f.pad)->mixerTrack == f.d.song().masterId(), "a pattern on the master names and routes nothing");
  f.drop(1, f.pBoth);
  expect(f.track(1) == "Hook" && f.insert(2).empty(), "a pattern on two mixer tracks names the playlist track only");
  f.drop(2, f.pEmpty);
  expect(f.track(2) == "Sketch", "an empty pattern names the track");

  Fixture g;
  g.d.editSong("names", [](Song& s) { s.tracks[0].name = "My track", s.tracks[1].name = "Track 2", s.tracks[2].name = "Track 9", s.mixer[1].name = "My insert"; });
  g.drop(0, g.pBass);
  expect(g.track(0) == "My track" && g.insert(1) == "My insert", "names of one's own stay");
  g.drop(1, g.pBass);
  expect(g.track(1) == "Verse bass", "\"Track 2\" on the second track counts as no name");
  g.drop(2, g.pBass);
  expect(g.track(2) == "Track 9", "\"Track 9\" on the third track is a name");
}

void rename() {
  Fixture f;
  f.drop(0, f.pBass);
  f.drop(1, f.pBoth);
  const size_t before = f.d.history().position();
  f.d.renamePattern(f.pBass, "Chorus bass");
  expect(f.track(0) == "Chorus bass" && f.insert(1) == "Chorus bass", "a renamed pattern takes its track and mixer track along");
  expect(f.track(1) == "Hook", "other tracks keep their names");
  expect(f.d.history().position() == before + 1, "in one undo step");
  f.d.undo();
  expect(f.track(0) == "Verse bass" && f.insert(1) == "Verse bass" && f.d.song().pattern(f.pBass)->name == "Verse bass", "undo brings all three back");

  f.d.editSong("own name", [](Song& s) { s.tracks[0].name = "Low end"; });
  f.d.renamePattern(f.pBass, "Outro bass");
  expect(f.track(0) == "Low end" && f.insert(1) == "Outro bass", "a track renamed since keeps its name");

  Fixture g;
  g.d.renamePattern(g.pBass, "Bass synth");
  g.d.editSong("insert", [](Song& s) { s.mixer[1].name = "Bass synth"; });
  g.d.renamePattern(g.pBass, "Riff");
  expect(g.insert(1) == "Bass synth", "a mixer track named after its channel stays");

  Fixture h;
  expect(trackmodes::makeInstrumentTrack(h.d, 0, h.bass), "an instrument track");
  const std::string was = h.track(0);
  h.d.renamePattern(h.pBass, was);
  h.drop(0, h.pBass);
  h.d.renamePattern(h.pBass, "Riff");
  expect(!was.empty() && h.track(0) == was && h.d.song().channel(h.bass)->name == "Bass synth", "an instrument track keeps its instrument's name");

  Fixture k;
  k.drop(0, k.pBass);
  k.d.editSong("arrangement", [](Song& s) { selectArrangement(s, addArrangement(s, "B", false)); });
  k.d.renamePattern(k.pBass, "Riff");
  k.d.editSong("back", [](Song& s) { selectArrangement(s, 0); });
  expect(k.track(0) == "Riff", "a track of another arrangement follows too");

  Fixture m;
  m.drop(0, m.pBass);
  m.d.setSteps(m.pBass, m.lead, std::vector<uint8_t>(16, 100));
  m.d.renamePattern(m.pBass, "Riff");
  expect(m.insert(1) == "Riff" && m.insert(2).empty(), "a mixer track it named follows when the pattern plays into another one too");

  Fixture r;
  r.d.editSong("typed", [](Song& s) { s.tracks[0].name = "Bass", s.mixer[1].name = "Bass"; });
  r.d.renamePattern(r.pBass, "Bass");
  r.drop(0, r.pBass);
  r.d.renamePattern(r.pBass, "Bass fill");
  expect(r.track(0) == "Bass" && r.insert(1) == "Bass", "typed names that equal the pattern's stay (a clip recorded on the track takes its name)");

  Fixture v;
  v.drop(0, v.pBass);
  Song loaded;
  std::string err;
  expect(songFromJson(songToJson(v.d.song()), loaded, &err), "saved and loaded");
  expect(loaded == v.d.song(), "... the same song");
  Document again{loaded};
  again.renamePattern(v.pBass, "Riff");
  expect(again.song().tracks[0].name == "Riff" && again.song().mixer[1].name == "Riff", "... whose names still follow the pattern");
}

void tracks() {
  Song s = makeEmptySong();
  s.tracks.assign(8, PlaylistTrack{});
  using V = std::vector<int>;
  const auto P = ClipKind::Pattern;
  expect(pltools::dropTracks(s, P, 3, 2) == V({2, 3, 4}), "three go on three tracks in a row");
  s.tracks[3].locked = true;
  expect(pltools::dropTracks(s, P, 3, 2) == V({2, 4, 5}), "a locked track is passed over");
  std::vector<char> hidden(8, 0);
  hidden[4] = 1;
  expect(pltools::dropTracks(s, P, 3, 2, hidden) == V({2, 5, 6}), "so is one folded into its group");
  expect(pltools::dropTracks(s, P, 3, 7) == V({7, 8, 9}), "past the last track new ones are used");
  expect(pltools::dropTracks(s, P, 2, kMaxPlaylistTracks - 1).empty(), "too many for the playlist: none");
  Fixture f;
  trackmodes::makeInstrumentTrack(f.d, 3, f.bass);
  expect(pltools::dropTracks(f.d.song(), ClipKind::Automation, 2, 2) == V({2, 4}), "automation passes over an instrument track");
  expect(pltools::dropTracks(f.d.song(), P, 2, 2) == V({2, 3}), "patterns do not");

  Fixture g;
  g.d.editSong("group", [](Song& x) { x.tracks[0].name = "a", x.tracks[1].name = "b", x.tracks[2].name = "c"; });
  const int group = trackmodes::groupTracks(g.d, {1, 2});
  expect(group == 1 && trackmodes::isGroupTrack(g.d.song(), 1), "a group track under the first track");
  expect(pltools::dropTracks(g.d.song(), P, 2, 0) == V({0, 2}), "a group's title is passed over");
  expect(pltools::dropTracks(g.d.song(), P, 1, 1) == V({1}), "unless the drop is on it");
  trackmodes::makeAudioTrack(g.d, 6);
  const ObjectId vol = trackmodes::makeInstrumentTrack(g.d, 5, g.pad) ? g.pad : kNoId;
  g.d.editSong("lane", [&](Song& x) {
    AutomationClip ac;
    ac.id = x.allocateId();
    x.automations.push_back(ac);
    Clip c = pltools::makeClip(x, {ClipKind::Automation, ac.id}, 8, 0);
    c.id = x.allocateId();
    x.playlist.push_back(c);
  });
  expect(vol != kNoId && pltools::dropTracks(g.d.song(), P, 3, 5) == V({5, 7, 9}), "patterns pass over audio tracks and automation lanes");
}

void clips() {
  Fixture f;
  std::vector<ObjectId> ids;
  const size_t before = f.d.history().position();
  f.d.editSong("add clips", [&](Song& s) {
    const std::vector<pltools::Source> src = {{ClipKind::Pattern, f.pBass}, {ClipKind::Pattern, f.pPad}, {ClipKind::Pattern, f.pBoth}};
    ids = pltools::dropSources(s, src, {10, 11, 12}, 768);
  });
  const Song& s = f.d.song();
  expect(ids.size() == 3 && s.playlist.size() == 3 && s.tracks.size() == 13, "three clips, and the track list grown");
  bool at = true;
  for (size_t i = 0; i < ids.size(); ++i) at = at && s.clip(ids[i]) && s.clip(ids[i])->start == 768 && s.clip(ids[i])->track == 10 + static_cast<int>(i);
  expect(at, "each on its track at the same time");
  expect(f.track(10) == "Verse bass" && f.track(11) == "Wash" && f.track(12) == "Hook", "each track named after its pattern");
  std::vector<ObjectId> refused = {1};
  f.d.editSong("lock", [](Song& x) { x.tracks[4].locked = true; });
  f.d.editSong("add clip", [&](Song& x) { refused = pltools::dropSources(x, {{ClipKind::Pattern, f.pBoth}}, {4}, 0); });
  expect(refused.empty() && f.d.song().playlist.size() == 3 && f.track(4).empty(), "a locked track takes neither clip nor name");
  f.d.undo();
  f.d.undo();
  expect(f.d.history().position() == before && f.d.song().playlist.empty() && f.track(10).empty() && f.insert(1).empty(), "one undo takes clips and names away");
}

}  // namespace

int main() {
  names();
  rename();
  tracks();
  clips();
  return finish();
}
