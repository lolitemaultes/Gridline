// Gridline - K-472 V3 (plan issue 3): a shared project needs no plain recovery copy after a crash: its op log holds
// every flushed edit, and reopening the session replays it. Two sessions on MemLink; Alex's process "crashes" (its
// session is dropped without closing: no destructor, nothing written at the end), then Alex reopens the project
// from its folder: every edit is there, it converges with Sam's again, and nothing of Sam's goes missing.
#include <memory>
#include <string>
#include "../Check.h"
#include "../collab/CollabSim.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;

int main() {
  Clock clock;
  Net net(538);
  Peer a, b;
  a.label = "Alex", b.label = "Sam";
  a.id = crypto::Identity::generate(), b.id = crypto::Identity::generate();
  a.doc.reset(makeEmptySong());
  const ObjectId lead = a.doc.addChannel("Lead", "gl.synth");
  a.folder = tmpDir("k538_collab_crash_a");
  b.folder = tmpDir("k538_collab_crash_b");
  std::string err;
  a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
  expect(a.s != nullptr, "Alex shares the project");
  if (!a.s) return finish();
  net.add(&a);
  b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
  a.s->admitMember(memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  settle(net, {&a, &b}, clock);
  // Edits on both sides, each one flushed as it is made (as the app's frame does).
  a.doc.renameChannel(lead, "Lead before the crash");
  a.s->flushLocal();
  const ObjectId bass = b.doc.addChannel("Bass", "gl.synth");
  b.s->flushLocal();
  settle(net, {&a, &b}, clock);
  a.doc.addChannel("Pad", "gl.synth");
  a.s->flushLocal();
  settle(net, {&a, &b}, clock);
  const std::string before = songText(a);
  expect(before == songText(b), "both see the same project before the crash");

  // The crash: Alex's session goes without closing (a process that died: nothing runs at its end).
  net.disconnect(&a, &b);
  Session* lost = a.s.release();
  (void)lost;  // (leaked on purpose: a crashed process never ran the destructor)

  // The next start: Alex reopens the shared project from its folder.
  Peer a2;
  a2.label = "Alex", a2.id = a.id, a2.folder = a.folder;
  a2.s = Session::open(a2.doc, config(a2.folder, a2.id, a2.label, &clock), &err);
  expect(a2.s != nullptr, "the shared project reopens after the crash");
  if (!a2.s) return finish();
  const Channel* l = a2.doc.song().channel(lead);
  expect(l && l->name == "Lead before the crash", "Alex's own edit is there (replayed from the op log)");
  expect(a2.doc.song().channel(bass) != nullptr, "Sam's edit is there");
  bool pad = false;
  for (const Channel& c : a2.doc.song().channels) pad = pad || c.name == "Pad";
  expect(pad, "Alex's last flushed edit is there");
  expect(songText(a2) == before, "nothing lost: the reopened project is the one before the crash");
  net.add(&a2);
  net.connect(&a2, &b);
  settle(net, {&a2, &b}, clock);
  b.doc.renameChannel(bass, "Bass after");
  b.s->flushLocal();
  settle(net, {&a2, &b}, clock);
  expect(songText(a2) == songText(b), "and it converges with Sam's again");
  a2.s.reset();
  b.s.reset();
  return finish();
}
