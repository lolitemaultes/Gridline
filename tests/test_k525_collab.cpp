// Gridline: K-525, more than 10 effect slots on a mixer track in a collaboration session (two replicas in
// memory): Ann fills 14 slots of a track and Ben gets all 14 (and plays slot 14); her move of slot 14 to
// slot 2 and her undo reach him too. The protocol version says a peer understands such tracks (5), so a
// peer of an older version, which would open only 10, is refused at the handshake.
#include <string>
#include "Check.h"
#include "Hermetic.h"
#include "collab/CollabSim.h"
#include "collab/Log.h"
#include "core/PluginInfo.h"
#include "engine/Program.h"

using namespace gl;

namespace {

const char* const kFx[] = {"gl.eq",     "gl.comp",   "gl.dist",      "gl.chorus",  "gl.delay",   "gl.reverb",  "gl.phaser",
                           "gl.filter", "gl.stereo", "gl.limiter", "gl.transient", "gl.flanger", "gl.autopan", "gl.bitcrush"};

int filled(const MixerTrack& m) {
  int n = 0;
  for (const auto& s : m.slots) n += s.plugin.empty() ? 0 : 1;
  return n;
}

void collaboration() {
  using namespace gl::collab;
  using namespace sim;
  expect(kProtocolVersion >= 5, "the protocol version marks tracks with more than 10 slots (5)");
  Clock clock;
  Net net(525);
  Peer a, b;
  a.label = "Ann", b.label = "Ben";
  for (Peer* p : {&a, &b}) p->id = crypto::Identity::generate();
  a.doc.reset(makeEmptySong());
  a.folder = tmpDir("k525_a");
  b.folder = tmpDir("k525_b");
  std::string err;
  a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
  expect(a.s != nullptr, "a session");
  if (!a.s) return;
  net.add(&a);
  b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
  a.s->admitMember(memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  settle(net, {&a, &b}, clock);
  const ObjectId mt = a.doc.song().mixer[1].id;
  for (int k = 0; k < 14; ++k) a.doc.setSlotPlugin(mt, k, kFx[k]);
  settle(net, {&a, &b}, clock);
  const MixerTrack* tb = b.doc.song().mixerTrack(mt);
  expect(tb && filled(*tb) == 14, "Ben gets all 14 effects");
  expect(tb && tb->slots.size() >= 14 && tb->slots[13].plugin.type == "gl.bitcrush", "slot 14 holds Ann's effect on Ben's computer");
  {
    ProgramBuilder pb;
    pb.setSampleRate(48000.0);
    const auto prog = pb.build(b.doc.song());
    const int mi = b.doc.song().mixerIndex(mt);
    expect(prog && mi >= 0 && prog->mixer[static_cast<size_t>(mi)].slots.size() >= 14 && prog->mixer[static_cast<size_t>(mi)].slots[13].rt != nullptr,
           "Ben's engine runs slot 14");
  }
  a.doc.moveSlot(mt, 13, 1);
  settle(net, {&a, &b}, clock);
  tb = b.doc.song().mixerTrack(mt);
  expect(tb && tb->slots[1].plugin.type == "gl.bitcrush" && tb->slots[13].plugin.type == "gl.autopan", "Ann's move of slot 14 to slot 2 reaches Ben");
  a.doc.undo();
  settle(net, {&a, &b}, clock);
  tb = b.doc.song().mixerTrack(mt);
  expect(tb && tb->slots.size() >= 14 && tb->slots[13].plugin.type == "gl.bitcrush", "her undo puts it back on Ben's computer");
  a.doc.setSlotPlugin(mt, 13, "");
  settle(net, {&a, &b}, clock);
  tb = b.doc.song().mixerTrack(mt);
  expect(tb && filled(*tb) == 13, "removing slot 14 reaches Ben");
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k525collab");
  collaboration();
  return finish();
}
