// Gridline - the plugin header (B2) with a collaborator: what one person does on the header (a factory preset
// loaded, the A/B compare switched, copy to the other side) reaches the other, who sees the same plugin state
// (the header and the editor show the state they read from the song every frame), and one undo takes it back for
// both. The header's edits are the same document edits setPluginState makes (a channel's plugin, an effect slot's
// plugin), checked here on an instrument and an effect. Two peers wired together in memory
// (tests/collab/CollabSim.h), fixed seed.
#include <string>
#include "Check.h"
#include "collab/CollabSim.h"
#include "collab/LocalState.h"
#include "core/PluginInfo.h"
#include "core/Project.h"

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
    a.folder = tmpDir("c080_hdr_collab_a");
    b.folder = tmpDir("c080_hdr_collab_b");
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

bool same(const PluginState& p, const PluginState& q) { return p.type == q.type && p.params == q.params && p.data == q.data; }

const PluginState* channelPlugin(const Peer& p, ObjectId id) {
  for (const Channel& c : p.doc.song().channels)
    if (c.id == id) return &c.plugin;
  return nullptr;
}
const PluginState* slotPlugin(const Peer& p, ObjectId track, int slot) {
  for (const MixerTrack& m : p.doc.song().mixer)
    if (m.id == track) return &m.slots[static_cast<size_t>(slot)].plugin;
  return nullptr;
}

}  // namespace

int main() {
  Pair t(80);
  const std::string inst = "gl.synth", fx = "gl.comp";
  t.a.doc.addChannel(inst, inst);
  t.sync();
  ObjectId ch = 0;
  for (const Channel& c : t.a.doc.song().channels)
    if (c.plugin.type == inst) ch = c.id;
  expect(ch != 0, "instrument channel present");
  const ObjectId track = t.a.doc.song().mixer[1].id;
  expect(t.a.doc.setSlotPlugin(track, 0, fx), "effect placed in a slot");
  t.sync();

  // ---- the instrument: a factory preset from the header's preset group ----
  const PluginInfo* ii = findPlugin(inst);
  expect(ii && ii->presets.size() >= 2, "the instrument has factory presets");
  if (!ii || ii->presets.size() < 2) return finish();
  const PluginState before = *channelPlugin(t.a, ch);
  const PluginState preset = presetState(*ii, 1);
  t.a.doc.editChannel(ch, "Load preset " + ii->presets[1].name, [&](Channel& c) { c.plugin = preset; });
  t.sync();
  expect(!same(*channelPlugin(t.a, ch), before), "preset: the instrument's state changed");
  expect(same(*channelPlugin(t.b, ch), *channelPlugin(t.a, ch)), "preset: the collaborator's header shows the loaded preset's state");
  t.a.doc.undo();
  t.sync();
  expect(same(*channelPlugin(t.b, ch), before), "preset: one undo takes it back for the collaborator");

  // ---- the instrument: compare A/B (switching to B puts B's state in, switching back puts A's) ----
  PluginState stateB = before;
  if (!stateB.params.empty()) stateB.params[0] = stateB.params[0] == 0 ? 1 : 0;
  t.a.doc.editChannel(ch, "Compare: B", [&](Channel& c) { c.plugin = stateB; });
  t.sync();
  expect(same(*channelPlugin(t.b, ch), stateB), "compare: switching to B reaches the collaborator");
  t.a.doc.editChannel(ch, "Compare: A", [&](Channel& c) { c.plugin = before; });
  t.sync();
  expect(same(*channelPlugin(t.b, ch), before), "compare: switching back to A reaches the collaborator");

  // ---- the effect: the collaborator loads a preset, the first person sees it (both directions) ----
  const PluginInfo* fi = findPlugin(fx);
  expect(fi && !fi->presets.empty(), "the effect has factory presets");
  if (!fi || fi->presets.empty()) return finish();
  const PluginState fxBefore = *slotPlugin(t.b, track, 0);
  const PluginState fxPreset = presetState(*fi, fi->presets.size() - 1);
  t.b.doc.editMixerTrack(track, "Load preset " + fi->presets.back().name, [&](MixerTrack& m) { m.slots[0].plugin = fxPreset; });
  t.sync();
  expect(same(*slotPlugin(t.a, track, 0), *slotPlugin(t.b, track, 0)), "effect preset: the other header shows the collaborator's preset");
  // copy to the other side, then the other side switched in: the state that was copied
  PluginState copied = *slotPlugin(t.b, track, 0);
  t.b.doc.editMixerTrack(track, "Compare: B", [&](MixerTrack& m) { m.slots[0].plugin = copied; });
  t.sync();
  expect(same(*slotPlugin(t.a, track, 0), copied), "effect compare: the copied side reaches the first person");
  t.b.doc.undo();
  t.b.doc.undo();
  t.sync();
  expect(same(*slotPlugin(t.a, track, 0), fxBefore), "effect: two undos take both edits back for the first person");
  return finish();
}
