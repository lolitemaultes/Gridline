// Gridline - K-489: "Make a clip grid from this song" in a collaboration session (tests/collab/CollabSim.h: two
// in-process collaborators, messages delayed and reordered in memory) on a song with a real arrangement: the grid
// one person makes reaches the other kept apart (gridOnly, the arrangement measured from its start unchanged), the
// maker's undo takes it back for both, redo brings it again, the other person's "Remove the clip grid" gives both
// the song as it was, and "Show it in the playlist" (Studio) reaches the other. No window is opened.
#include <string>
#include "../Check.h"
#include "../collab/CollabSim.h"
#include "core/Perform.h"
#include "core/TrackModes.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;

namespace {

struct Pair {
  Clock clock;
  Net net{9531};
  Peer a, b;
  Pair() {
    a.label = "Alex", b.label = "Sam";
    a.id = crypto::Identity::generate();
    b.id = crypto::Identity::generate();
    a.doc.reset(makeEmptySong());
    const ObjectId ch = a.doc.addChannel("Keys", "gl.kick");
    const ObjectId pat = a.doc.song().patterns.front().id;
    a.doc.addNote(pat, ch, Note{0, 48, 60, 100});
    a.doc.editSong("song", [&](Song& s) {
      const Tick bar = s.barTicks();
      for (int i = 0; i < 6; ++i) {
        Clip c;
        c.id = s.allocateId();
        c.pattern = pat;
        c.track = i % 2;
        c.start = bar * i;
        s.playlist.push_back(c);
      }
      Marker m;
      m.pos = bar * 2;
      m.name = "B";
      s.markers.push_back(m);
      s.cycleStart = bar, s.cycleEnd = bar * 3;
    });
    a.folder = tmpDir("k489_collab_a");
    b.folder = tmpDir("k489_collab_b");
    std::string err;
    a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
    net.add(&a);
    b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
    a.s->admitMember(memberOf(b));
    net.add(&b);
    net.connect(&a, &b);
    sync();
  }
  std::vector<Peer*> all() { return {&a, &b}; }
  void sync() { settle(net, all(), clock); }
};

// The arrangement of `s` from its start equals `before`'s (which has no grid).
bool sameSong(const Song& before, const Song& s) {
  const Tick o = s.live.areaEnd;
  for (const Clip& c : before.playlist) {
    const Clip* x = s.clip(c.id);
    if (!x || x->start - o != c.start || x->track != c.track) return false;
  }
  for (const Clip& c : s.playlist)
    if (c.start >= o && !before.clip(c.id)) return false;
  return s.markers.size() == before.markers.size() && s.markers[0].pos - o == before.markers[0].pos && s.cycleStart - o == before.cycleStart &&
         s.cycleEnd - o == before.cycleEnd;
}

bool sameExceptIds(Song a, const Song& b) {
  a.nextId = b.nextId;
  return a == b;
}

}  // namespace

int main() {
  Pair t;
  const Song orig = t.a.doc.song();
  expect(t.b.doc.song() == orig, "both start with the same song");

  expect(perform::makeClipGrid(t.a.doc) >= 1, "Alex makes a clip grid from the song");
  t.sync();
  const Song& sb = t.b.doc.song();
  expect(sb.live.areaEnd > 0 && sb.live.gridOnly, "Sam gets the grid, kept apart (a grid only)");
  expect(sameSong(orig, sb), "Sam's song, from its start, is exactly what it was");
  expect(t.a.doc.song() == t.b.doc.song(), "both songs are the same");

  t.a.doc.undo();
  t.sync();
  // (the id allocator is not song content: in a session each person takes ids from a block of their own)
  expect(sameExceptIds(t.a.doc.song(), orig) && sameExceptIds(t.b.doc.song(), orig), "Alex's undo gives both the song back exactly");
  t.a.doc.redo();
  t.sync();
  expect(t.b.doc.song().live.gridOnly && sameSong(orig, t.b.doc.song()), "redo brings the grid back for Sam, apart");

  t.b.doc.editSong("show the live area", [](Song& x) { x.live.gridOnly = false; });
  t.sync();
  expect(!t.a.doc.song().live.gridOnly, "Show it in the playlist reaches the other person");
  t.b.doc.undo();
  t.sync();
  expect(t.a.doc.song().live.gridOnly, "and its undo");

  expect(perform::removeClipGrid(t.b.doc), "Sam removes the clip grid");
  t.sync();
  expect(sameExceptIds(t.a.doc.song(), orig) && sameExceptIds(t.b.doc.song(), orig), "both have the song exactly as before the grid");
  t.b.doc.undo();
  t.sync();
  expect(t.a.doc.song().live.areaEnd > 0 && sameSong(orig, t.a.doc.song()), "Sam's undo brings the grid back for Alex");
  expect(t.a.doc.song() == t.b.doc.song(), "both songs are the same at the end");
  return finish();
}
