// Gridline - K-581: a locked playlist track in a collaboration (tests/collab/CollabSim.h, fixed seeds).
// The lock is song data, so it holds for everyone. An edit someone made before the lock reached them is applied
// (everyone keeps the same song); one made after it is refused in their own Gridline, and nothing is sent.
#include <string>
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "core/Project.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;

namespace {

struct Pair {
  Clock clock;
  Net net;
  Peer a, b;
  std::vector<std::string> told;  // B's notices of a locked track
  explicit Pair(uint32_t seed) : net(seed) {
    a.label = "Alex";
    b.label = "Sam";
    for (Peer* p : {&a, &b}) p->id = crypto::Identity::generate();
    a.doc.reset(makeEmptySong());
    a.folder = tmpDir("k581_collab_a");
    b.folder = tmpDir("k581_collab_b");
    std::string err;
    a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
    net.add(&a);
    b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
    a.s->admitMember(memberOf(b));
    net.add(&b);
    net.connect(&a, &b);
    b.doc.onLocked = [this](const std::string& track, const std::string&) { told.push_back(track); };
    sync();
  }
  void sync() { settle(net, {&a, &b}, clock); }
  bool same() const { return songText(a) == songText(b); }
};

Tick startOf(const Peer& p, ObjectId id) {
  const Clip* c = p.doc.song().clip(id);
  return c ? c->start : -1;
}
bool isLocked(const Peer& p) { return p.doc.song().tracks[0].locked; }

void run(uint32_t seed) {
  Pair t(seed);
  const std::string n = " (seed " + std::to_string(seed) + ")";
  const ObjectId clip = t.a.doc.addClip(t.a.doc.song().patterns[0].id, 0, 0, 384);
  t.sync();
  expect(startOf(t.b, clip) == 0 && t.same(), ("both have the clip" + n).c_str());

  // Alex locks the track; Sam moves the clip before the lock has arrived.
  t.a.doc.editPlaylistTrack(0, "lock track", [](PlaylistTrack& x) { x.locked = true; });
  expect(!isLocked(t.b), ("the lock has not arrived yet" + n).c_str());
  const bool moved = t.b.doc.editClip(clip, "move clip", [](Clip& c) { c.start = 384; });
  expect(moved && t.told.empty(), ("before: the edit is made" + n).c_str());
  t.sync();
  expect(isLocked(t.a) && isLocked(t.b), ("before: the track is locked for both" + n).c_str());
  expect(startOf(t.a, clip) == 384 && startOf(t.b, clip) == 384 && t.same(), ("before: the edit is applied for both" + n).c_str());

  // After it: refused where it is made.
  const EditResult r = t.b.doc.editSong("move clip", [&](Song& x) { x.clip(clip)->start = 768; });
  expect(!r && !r.reason.empty() && t.told.size() == 1, ("after: the edit is refused, with its reason" + n).c_str());
  t.sync();
  expect(startOf(t.a, clip) == 384 && startOf(t.b, clip) == 384 && t.same(), ("after: the clip stays for both" + n).c_str());

  // Unlocked by the other person: free again.
  t.b.doc.editPlaylistTrack(0, "unlock track", [](PlaylistTrack& x) { x.locked = false; });
  t.sync();
  expect(!isLocked(t.a) && t.a.doc.editClip(clip, "move clip", [](Clip& c) { c.start = 768; }), ("unlocked by one, free for the other" + n).c_str());
  t.sync();
  expect(startOf(t.b, clip) == 768 && t.same(), ("and that edit arrives" + n).c_str());
}

}  // namespace

int main() {
  for (uint32_t seed : {581u, 582u, 583u}) run(seed);
  return finish();
}
