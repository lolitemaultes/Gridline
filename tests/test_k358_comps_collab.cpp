// Gridline - K-358 R4: comp versions in a collaboration session (tests/collab/CollabSim.h, fixed seed).
// Comp versions are song data shared like the clips: a new version, a switch and a rename reach the other
// person; two people switching at the same time end on the same clips and the same versions.
#include <string>
#include "Check.h"
#include "collab/CollabSim.h"
#include "core/Project.h"
#include "engine/CompVersions.h"
#include "engine/TakeLanes.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;

namespace {

struct Pair {
  Clock clock;
  Net net;
  Peer a, b;
  explicit Pair(uint32_t seed) : net(seed) {
    a.label = "Alex";
    b.label = "Sam";
    for (Peer* p : {&a, &b}) p->id = crypto::Identity::generate();
    a.doc.reset(makeEmptySong());
    a.folder = tmpDir("k358_comps_collab_a");
    b.folder = tmpDir("k358_comps_collab_b");
    std::string err;
    a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
    net.add(&a);
    b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
    a.s->admitMember(memberOf(b));
    net.add(&b);
    net.connect(&a, &b);
    sync();
  }
  void sync() { settle(net, {&a, &b}, clock); }
};

// Three takes (pattern clips) on track 0 from bar 2, the newest playing (as the dev "rectake make").
ObjectId makeTakes(Document& d) {
  ObjectId g = kNoId;
  d.editSong("make takes", [&](Song& x) {
    if (x.patterns.empty() || x.tracks.empty()) return;
    const Tick bar = x.barTicks();
    g = x.allocateId();
    for (int k = 0; k < 3; ++k) {
      Clip c;
      c.id = x.allocateId();
      c.kind = ClipKind::Pattern;
      c.pattern = x.patterns[0].id;
      c.track = 0;
      c.start = bar;
      c.length = bar;
      c.takeGroup = g;
      c.take = k;
      c.muted = k != 2;
      x.playlist.push_back(c);
    }
    x.tracks[0].takeLanes = true;
  });
  return g;
}

bool sameComps(const Peer& p, const Peer& q) {
  return p.doc.song().takeComps == q.doc.song().takeComps && p.doc.song().playlist == q.doc.song().playlist;
}

}  // namespace

int main() {
  Pair t(358);
  const ObjectId g = makeTakes(t.a.doc);
  expect(g != kNoId, "takes made");
  if (g == kNoId) return finish();
  t.sync();
  const Tick bar = t.a.doc.song().barTicks();

  t.a.doc.editSong("new comp version", [&](Song& x) { comps::addVersion(x, g); });
  t.a.doc.editSong("comp take", [&](Song& x) { takes::compRange(x, 0, 0, bar, 2 * bar); });
  t.sync();
  expect(comps::names(t.b.doc.song(), g) == std::vector<std::string>{"Comp 1", "Comp 2"} && comps::active(t.b.doc.song(), g) == 1,
         "new version: the other person sees Comp 1 and Comp 2, Comp 2 active");
  expect(takes::playingTake(t.b.doc.song(), 0, bar + 10) == 0 && sameComps(t.a, t.b), "new version: and its comp (take 1)");

  t.b.doc.editSong("switch comp version", [&](Song& x) { comps::switchTo(x, g, 0); });
  t.sync();
  expect(comps::active(t.a.doc.song(), g) == 0 && takes::playingTake(t.a.doc.song(), 0, bar + 10) == 2 && sameComps(t.a, t.b),
         "switch: the other person's switch to Comp 1 reaches the first (take 3 plays)");

  // Both at once: one switches, the other renames; then both switch to different versions.
  t.a.doc.editSong("switch comp version", [&](Song& x) { comps::switchTo(x, g, 1); });
  t.b.doc.editSong("rename comp version", [&](Song& x) { comps::rename(x, g, 1, "Verse take"); });
  t.sync();
  expect(sameComps(t.a, t.b), "concurrent_switch_converges: a switch and a rename at once: both end the same");
  t.a.doc.editSong("switch comp version", [&](Song& x) { comps::switchTo(x, g, 0); });
  t.b.doc.editSong("switch comp version", [&](Song& x) { comps::switchTo(x, g, 1); });
  t.sync();
  expect(sameComps(t.a, t.b), "concurrent_switch_converges: two switches at once: both end on the same clips and versions");
  const TakeComps* e = comps::find(t.a.doc.song(), g);
  const int act = comps::active(t.a.doc.song(), g);
  const int playing = takes::playingTake(t.a.doc.song(), 0, bar + 10);
  expect(e && e->versions.size() == 2 && (playing == (act == 0 ? 2 : 0)), "concurrent_switch_converges: the clips that play are the active version's");

  t.a.doc.undo();
  t.sync();
  expect(sameComps(t.a, t.b), "undo: the first person's undo reaches the other too");
  return finish();
}
