// Gridline - K-472 V5 (plan issue 3): versions in a shared project, two peers wired together in memory
// (tests/collab/CollabSim.h, fixed seed):
//   - each computer keeps versions in its own store (nothing of one reaches the other);
//   - the admin's restore of a version is one shared step: both songs match (sharedSongDigest), Alex's history holds
//     one "Restore version of" step, and its undo brings the shared song back for both;
//   - a version holds this computer's song with its local fields (a solo here), so opening it apart gets back what
//     that person had.
#include <filesystem>
#include <string>
#include "Check.h"
#include "collab/CollabSim.h"
#include "collab/LocalState.h"
#include "core/Project.h"
#include "core/Versions.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;
namespace fs = std::filesystem;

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
    a.folder = tmpDir("k538_collab_versions_a");
    b.folder = tmpDir("k538_collab_versions_b");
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

versions::Limits limits() {
  versions::Limits l;
  l.freeFloorBytes = 0;
  return l;
}

// A version of this peer's song in its own store (as VersionsUi::post writes it).
std::string keep(const Peer& p, const versions::Store& st, int64_t now) {
  versions::WriteRequest r;
  r.text = projectToText(p.doc.song());
  r.reason = versions::kManual;
  r.label = "kept by hand";
  r.revision = p.doc.revision();
  const versions::WriteResult w = st.write(r, now, limits());
  return w.ok ? w.id : std::string();
}

}  // namespace

int main() {
  Pair t(538);
  expect(t.a.s->isAdmin() && !t.b.s->isAdmin(), "Alex is the admin, Sam is not");
  const std::string root = tmpDir("k538_collab_versions_stores");
  const versions::Store storeA((fs::u8path(root) / "alex").u8string()), storeB((fs::u8path(root) / "sam").u8string());

  // Sam solos the first mixer track here (a listening aid: local), then each keeps a version.
  const ObjectId soloTrack = t.b.doc.song().mixer.size() > 1 ? t.b.doc.song().mixer[1].id : 0;
  t.b.doc.editSong("solo", [soloTrack](Song& s) {
    for (MixerTrack& m : s.mixer)
      if (m.id == soloTrack) m.solo = true;
  });
  t.sync();
  const int64_t now = 1'800'000'000;
  const std::string va = keep(t.a, storeA, now), vb = keep(t.b, storeB, now + 1);
  expect(!va.empty() && !vb.empty(), "each computer keeps a version in its own store");
  expect(storeA.list().size() == 1 && storeB.list().size() == 1, "nothing of one computer's versions reaches the other's store");

  // Sam's version holds his solo (his song with its local fields); Alex never had it.
  {
    std::string text;
    Song s;
    expect(storeB.read(vb, text) && loadProjectText(text, "sam.gridline", s), "Sam's version reads back");
    bool solo = false;
    for (const MixerTrack& m : s.mixer) solo = solo || (m.id == soloTrack && m.solo);
    expect(solo, "Sam's version holds what Sam had (his solo, a local field)");
    bool soloA = false;
    for (const MixerTrack& m : t.a.doc.song().mixer) soloA = soloA || (m.id == soloTrack && m.solo);
    expect(!soloA, "the solo stayed on Sam's computer");
  }

  // Alex changes the tempo; both have it.
  const std::string kept = sharedSongDigest(t.a.doc.song());
  t.a.doc.editSong("set tempo", [](Song& s) { s.tempo = 151.0; });
  t.sync();
  expect(sharedSongDigest(t.b.doc.song()) == sharedSongDigest(t.a.doc.song()) && t.b.doc.song().tempo == 151.0, "the change reached Sam");

  // The admin restores his version for everyone: one shared step (as VersionsUi::restore makes it).
  const size_t stepsA = t.a.doc.history().size();
  {
    std::string text;
    Song s;
    expect(storeA.read(va, text) && loadProjectText(text, "alex.gridline", s), "Alex's version reads back");
    const Song& cur = t.a.doc.song();
    s.info.uid = cur.info.uid;
    s.historyCheckpoints = cur.historyCheckpoints;
    t.a.doc.editSong("Restore version of 14:32", [&s](Song& x) { x = s; });
  }
  t.sync();
  expect(sharedSongDigest(t.a.doc.song()) == kept, "the restore brought back the kept version on Alex's computer");
  expect(sharedSongDigest(t.b.doc.song()) == sharedSongDigest(t.a.doc.song()), "Sam has the same shared song (matching digests)");
  expect(t.a.doc.history().size() == stepsA + 1 && t.a.doc.history().undoLabel() == "Restore version of 14:32", "the restore is one step in Alex's history");
  bool soloAfter = false;
  for (const MixerTrack& m : t.b.doc.song().mixer) soloAfter = soloAfter || (m.id == soloTrack && m.solo);
  expect(soloAfter, "Sam's own solo stays through Alex's restore (local fields are his)");

  // Undo takes it back for both.
  t.a.doc.undo();
  t.sync();
  expect(t.a.doc.song().tempo == 151.0 && t.b.doc.song().tempo == 151.0, "undoing the restore brings the change back for both");
  expect(sharedSongDigest(t.b.doc.song()) == sharedSongDigest(t.a.doc.song()), "both match again after the undo");
  return finish();
}
