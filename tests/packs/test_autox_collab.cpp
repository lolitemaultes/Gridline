// Gridline - Autox (gl.autox) in a collaboration session (tests/collab/CollabSim.h: two in-process
// collaborators, messages delayed and reordered in memory): Autox added to a mixer slot reaches the
// other person; a knob edit (as the editor's knobs and sliders make it), a note-state click and a
// whole-state edit (a factory preset, as the editor loads it) reach them both ways, and each undo
// takes the edit back on both. No window is opened.
#include <cmath>
#include <string>
#include "../Check.h"
#include "../collab/CollabSim.h"
#include "core/Params.h"
#include "core/PluginInfo.h"
#include "../../src/packs/autox/autox.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;
namespace ax = gl::packs::autox;

namespace {

struct Pair {
  Clock clock;
  Net net{9411};
  Peer a, b;
  ObjectId ins = 0;
  Pair() {
    a.label = "Alex", b.label = "Sam";
    a.id = crypto::Identity::generate();
    b.id = crypto::Identity::generate();
    a.doc.reset(makeEmptySong());
    a.doc.addChannel("Vocal", "gl.sampler");
    a.folder = tmpDir("autox_collab_a");
    b.folder = tmpDir("autox_collab_b");
    std::string err;
    a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
    net.add(&a);
    b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
    a.s->admitMember(memberOf(b));
    net.add(&b);
    net.connect(&a, &b);
    sync();
    ins = a.doc.song().mixer[1].id;
  }
  std::vector<Peer*> all() { return {&a, &b}; }
  void sync() { settle(net, all(), clock); }
};

const PluginState* slotOf(const Peer& p, ObjectId ins) {
  const MixerTrack* m = p.doc.song().mixerTrack(ins);
  return m && !m->slots.empty() ? &m->slots[0].plugin : nullptr;
}
float param(const Peer& p, ObjectId ins, int k) {
  const PluginState* s = slotOf(p, ins);
  return s && static_cast<size_t>(k) < s->params.size() ? s->params[static_cast<size_t>(k)] : -999.f;
}

}  // namespace

int main() {
  Pair t;
  t.a.doc.setSlotPlugin(t.ins, 0, ax::kType);
  t.sync();
  const PluginState* sb = slotOf(t.b, t.ins);
  expect(sb && sb->type == ax::kType && sb->params.size() == static_cast<size_t>(ax::AxCount), "Autox added by one person reaches the other");

  // A turns Retune speed (a knob drag: merged steps, then the gesture ends)
  t.a.doc.setParam(slotParam(t.ins, 0, ax::AxSpeed), 60.0, true);
  t.a.doc.setParam(slotParam(t.ins, 0, ax::AxSpeed), 80.0, true);
  t.a.doc.endGesture();
  t.sync();
  expect(std::fabs(param(t.b, t.ins, ax::AxSpeed) - 80.f) < 1e-4f, "a knob edit reaches the collaborator");
  t.a.doc.undo();
  t.sync();
  expect(std::fabs(param(t.a, t.ins, ax::AxSpeed) - 25.f) < 1e-4f && std::fabs(param(t.b, t.ins, ax::AxSpeed) - 25.f) < 1e-4f,
         "its undo takes it back on both");

  // B clicks a key of the note keyboard (A: pass through) and switches the engine
  t.b.doc.setParam(slotParam(t.ins, 0, ax::AxNote0 + 9), ax::NsPass, false);
  t.b.doc.endGesture();
  t.b.doc.setParam(slotParam(t.ins, 0, ax::AxEngine), ax::EnStudio, false);
  t.b.doc.endGesture();
  t.sync();
  expect(param(t.a, t.ins, ax::AxNote0 + 9) == ax::NsPass && param(t.a, t.ins, ax::AxEngine) == ax::EnStudio,
         "the other person's note state and engine come back");
  t.b.doc.undo();
  t.sync();
  expect(param(t.a, t.ins, ax::AxEngine) == ax::EnLive && param(t.a, t.ins, ax::AxNote0 + 9) == ax::NsPass,
         "undo takes back only that person's last step, on both");

  // A loads a factory preset (the whole state in one edit, as the editor's preset menu does)
  const PluginInfo* info = findPlugin(ax::kType);
  if (info) {
    PluginState ps = presetState(*info, 1);  // Hard step (retune 1 ms)
    t.a.doc.editMixerTrack(t.ins, "Load preset", [&](MixerTrack& m) { m.slots[0].plugin = ps; });
    t.sync();
    expect(std::fabs(param(t.b, t.ins, ax::AxSpeed) - 1.f) < 1e-4f, "a preset load reaches the collaborator");
    t.a.doc.undo();
    t.sync();
    expect(std::fabs(param(t.b, t.ins, ax::AxSpeed) - 25.f) < 1e-4f && param(t.b, t.ins, ax::AxNote0 + 9) == ax::NsPass,
           "and its undo restores the earlier state there");
  }
  expect(songText(t.a) == songText(t.b), "both hold the same project");
  return finish();
}
