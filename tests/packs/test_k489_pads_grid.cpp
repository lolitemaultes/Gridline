// Gridline - K-489: "Make a clip grid from this song" (Pads, every layout) keeps the grid apart from the
// song's arrangement. The grid's clips live in the clip grid's storage before the arrangement (the live
// area); the grid made this way is a grid only (LiveSettings::gridOnly): no layout's Playlist shows it,
// and the arrangement, measured from its start, is exactly what it was: its clips, markers, loop range,
// Project End, chord lane and key changes. One undo step takes it all back, redo makes it again, a save
// and reload keep it (old projects load without the flag, a song with no grid saves as before), and
// "Remove the clip grid" deletes the grid's clips and gives the arrangement its place back, one undo step,
// also on a song a 0.7.9 grid moved. A MIDI export of the song starts at the arrangement's start.
#include <string>
#include <vector>
#include "../Check.h"
#include "core/Arrangements.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/MenuParity.h"
#include "core/MidiFile.h"
#include "core/Perform.h"
#include "core/Project.h"
#include "core/TrackModes.h"

using namespace gl;

namespace {

// A song with a real arrangement: two tracks, three patterns, a marker, a loop range, Project End,
// a key and a chord, as a song is before a grid is made from it.
Song songWithArrangement() {
  Document d{makeEmptySong()};
  const ObjectId a = d.addChannel("Keys", "gl.kick"), b = d.addChannel("Bass", "gl.kick");
  Song s = d.song();
  const Tick bar = s.barTicks();
  auto pattern = [&](const char* name, ObjectId ch, int pitch) {
    Pattern p;
    p.id = s.allocateId();
    p.name = name;
    p.bars = 1;
    p.notes[ch].push_back(Note{0, s.ppq, pitch, 100});
    s.patterns.push_back(p);
    return p.id;
  };
  const ObjectId p1 = pattern("Verse", a, 60), p2 = pattern("Chorus", a, 64), p3 = pattern("Bass", b, 36);
  auto clip = [&](ObjectId pat, int track, Tick start) {
    Clip c;
    c.id = s.allocateId();
    c.pattern = pat;
    c.track = track;
    c.start = start;
    s.playlist.push_back(c);
  };
  for (int i = 0; i < 8; ++i) clip(i % 4 == 3 ? p2 : p1, 0, bar * i);
  for (int i = 2; i < 8; ++i) clip(p3, 1, bar * i);
  Marker m;
  m.pos = bar * 2;
  m.name = "Drop";
  s.markers.push_back(m);
  s.cycleStart = bar * 2, s.cycleEnd = bar * 4, s.cycleOn = true;
  s.projectEnd = bar * 8;
  HarmonyKey k;
  k.id = s.allocateId();
  k.pos = 0, k.root = 9, k.scale = 2;
  s.harmony.keys.push_back(k);
  HarmonyChord ch;
  ch.id = s.allocateId();
  ch.start = bar * 2, ch.length = bar;
  s.harmony.chords.push_back(ch);
  return s;
}

const Clip* findClip(const Song& s, ObjectId id) { return s.clip(id); }

// The arrangement measured from its start (the live area's end): every clip, marker, the loop range,
// Project End and the chord lane where they were in `before` (whose arrangement starts at 0).
bool sameArrangement(const Song& before, const Song& after, std::string* why) {
  const Tick o = after.live.areaEnd;
  for (const Clip& c : before.playlist) {
    const Clip* x = findClip(after, c.id);
    if (!x || x->start - o != c.start || x->track != c.track || x->pattern != c.pattern) return *why = "clip " + std::to_string(c.id), false;
  }
  for (const Clip& c : after.playlist)
    if (!findClip(before, c.id) && c.start >= o) return *why = "a new clip in the arrangement", false;
  if (after.markers.size() != before.markers.size()) return *why = "markers", false;
  for (size_t i = 0; i < before.markers.size(); ++i)
    if (after.markers[i].pos - o != before.markers[i].pos) return *why = "marker " + std::to_string(i), false;
  if (after.cycleStart - o != before.cycleStart || after.cycleEnd - o != before.cycleEnd) return *why = "the loop range", false;
  if (after.projectEnd - o != before.projectEnd) return *why = "Project End", false;
  if (after.harmony.keys.size() != before.harmony.keys.size() || after.harmony.chords.size() != before.harmony.chords.size())
    return *why = "chord lane", false;
  for (size_t i = 0; i < before.harmony.keys.size(); ++i)
    if (after.harmony.keys[i].pos - o != before.harmony.keys[i].pos) return *why = "key change", false;
  for (size_t i = 0; i < before.harmony.chords.size(); ++i)
    if (after.harmony.chords[i].start - o != before.harmony.chords[i].start) return *why = "chord", false;
  return true;
}

int gridClips(const Song& s) {
  int n = 0;
  for (const Clip& c : s.playlist) n += c.start < s.live.areaEnd ? 1 : 0;
  return n;
}

bool sameExceptIds(Song a, const Song& b) {
  a.nextId = b.nextId;
  return a == b;
}

}  // namespace

int main() {
  // ---- 1. Make a clip grid: the grid apart, the arrangement as it was (from its start) ----
  const Song orig = songWithArrangement();
  Document d{orig};
  const size_t h0 = d.history().position();
  const int scenes = perform::makeClipGrid(d);
  const Song made = d.song();
  expect(scenes == 2 && made.live.areaEnd == 2 * trackmodes::sceneTicksOf(made), "the grid has a scene per distinct clip of the busiest track");
  expect(gridClips(made) == 3, "each track's distinct clips are copied into the grid, one to a slot");
  std::string why;
  expect(sameArrangement(orig, made, &why), ("the arrangement, from its start, is exactly what it was (" + why + ")").c_str());
  expect(made.live.gridOnly, "the grid made from the song is a grid only (no Playlist shows it)");
  expect(d.history().position() == h0 + 1, "one undo step");

  // ---- 2. Undo and redo ----
  d.undo();
  expect(d.song() == orig, "one undo gives the song back exactly as it was");
  d.redo();
  expect(d.song() == made, "redo makes the same grid again");

  // ---- 3. Save and reload ----
  {
    Song back;
    std::string err;
    const bool ok = songFromJson(songToJson(made), back, &err);
    expect(ok && back.live.areaEnd == made.live.areaEnd && back.live.gridOnly && back.playlist == made.playlist,
           "a save and reload keep the grid, apart (gridOnly)");
    expect(jsonCompact(songToJson(orig)).find("gridOnly") == std::string::npos, "a song with no grid saves as before");
    Json old = songToJson(made);
    old.object["live"].object.erase("gridOnly");
    Song legacy;
    expect(songFromJson(old, legacy, &err) && legacy.live.areaEnd == made.live.areaEnd && !legacy.live.gridOnly,
           "a project saved before K-489 loads with its live area as it was (not a grid only)");
    // A parked arrangement keeps its own flag.
    Song two = made;
    addArrangement(two, "Second", false);
    Song back2;
    expect(songFromJson(songToJson(two), back2, &err) && back2.arrangements.size() == 2 &&
               back2.arrangements[static_cast<size_t>(two.currentArrangement == 0 ? 0 : 1)].live == two.arrangements[static_cast<size_t>(two.currentArrangement == 0 ? 0 : 1)].live,
           "arrangements round-trip");
    Song parked = two;
    selectArrangement(parked, parked.currentArrangement == 0 ? 1 : 0);
    Song back3;
    expect(songFromJson(songToJson(parked), back3, &err), "a song with the grid's arrangement parked loads");
    selectArrangement(back3, 0);
    selectArrangement(parked, 0);
    expect(back3.live.gridOnly == parked.live.gridOnly && back3.live.areaEnd == parked.live.areaEnd, "a parked arrangement keeps its grid apart");
  }

  // ---- 4. Remove the clip grid: the song as it was, one undo step ----
  {
    Document r{made};
    const size_t r0 = r.history().position();
    expect(perform::removeClipGrid(r), "Remove the clip grid");
    expect(r.history().position() == r0 + 1, "Remove the clip grid is one undo step");
    expect(sameExceptIds(r.song(), orig), "removed, the song is exactly as it was before the grid was made");
    r.undo();
    expect(r.song() == made, "its undo brings the grid back");
    Document none{orig};
    expect(!perform::removeClipGrid(none) && none.history().position() == 0, "no grid: Remove changes nothing");
  }

  // ---- 5. A song a 0.7.9 grid moved (no flag; the loop range, Project End and chords left behind) ----
  {
    Song damaged = orig;
    const Tick area = made.live.areaEnd;
    for (Clip& c : damaged.playlist) c.start += area;
    for (Marker& m : damaged.markers) m.pos += area;
    for (const Clip& c : made.playlist)
      if (c.start < area) damaged.playlist.push_back(c);
    damaged.nextId = made.nextId;
    damaged.live.areaEnd = area;
    Document r{damaged};
    expect(!r.song().live.gridOnly && perform::removeClipGrid(r), "Remove the clip grid on a song a 0.7.9 grid moved");
    expect(sameExceptIds(r.song(), orig), "it gives that song back exactly as it was before the grid");
  }

  // ---- 6. An empty song: four empty scenes, a grid only; undo ----
  {
    Document e{makeEmptySong()};
    const Song e0 = e.song();
    expect(perform::makeClipGrid(e) == 4 && e.song().live.gridOnly, "an empty song gets an empty grid of four scenes, a grid only");
    e.undo();
    expect(e.song() == e0, "and its undo removes it");
  }

  // ---- 7. Clips: a clip dropped into an empty grid makes a grid only; Studio's live area stays one ----
  {
    Document c{orig};
    ops::extendLiveArea(c, trackmodes::sceneTicksOf(orig));
    expect(c.song().live.gridOnly && sameArrangement(orig, c.song(), &why), "a first grid row (Clips) is a grid only, the arrangement as it was");
    Document f{orig};
    expect(ops::prepareLiveArea(f) > 0 && !f.song().live.gridOnly, "Prepare the live area (Studio) stays the playlist's own live area");
    ops::extendLiveArea(f, f.song().live.areaEnd + trackmodes::sceneTicksOf(orig));
    expect(!f.song().live.gridOnly, "growing an existing live area keeps what it is");
  }

  // ---- 8. Scenes added and deleted keep the chord lane with the arrangement ----
  {
    Document s{made};
    s.editSong("insert scene", [&](Song& x) { trackmodes::insertScene(x, 1, trackmodes::sceneTicksOf(x)); });
    expect(sameArrangement(orig, s.song(), &why), ("a scene inserted keeps the arrangement as it was (" + why + ")").c_str());
    s.editSong("delete scene", [&](Song& x) { trackmodes::deleteScene(x, 0, trackmodes::sceneTicksOf(x)); });
    expect(sameArrangement(orig, s.song(), &why), ("a scene deleted keeps the arrangement as it was (" + why + ")").c_str());
  }

  // ---- 9. A MIDI export of the song starts at the arrangement's start, as before the grid ----
  expect(encodeMidi(songToMidi(made)) == encodeMidi(songToMidi(orig)), "the song's MIDI export is the same before and after the grid");

  return finish();
}
