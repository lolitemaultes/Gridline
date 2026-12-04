// Gridline - the round 22 note processor editors (Arpeggiator, Chord Generator, Note Sequencer, Key Remap,
// Key Zones, Velocity Scale, Colour Router) without a window:
//   * state compatibility: an old or short saved state is filled with today's defaults, every factory preset
//     keeps its values in range, and the routing data the editors write (makeNoteFxData) reads back;
//   * collaboration (tests/collab/CollabSim.h, two in-process collaborators): the edits the editors make
//     (a drag: merged steps then the gesture's end; a click; a whole-state edit such as a preset, a reset
//     or a routing pick; the two ends of a range bar in one gesture) reach the other person, and each undo
//     takes the edit back on both.
#include <cmath>
#include <string>
#include <vector>
#include "../Check.h"
#include "../collab/CollabSim.h"
#include "core/Params.h"
#include "core/PluginInfo.h"
#include "engine/NoteFx.h"
#include "../../src/collab/LocalState.h"
#include "../../src/packs/modulation/modulation.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;
namespace mod = gl::packs::modulation;

namespace {

const char* const kTypes[7] = {"gl.arp", "gl.chord", "gl.notesq", "gl.keymap", "gl.split", "gl.velscale", "gl.colormap"};

struct Pair {
  Clock clock;
  Net net{9522};
  Peer a, b;
  ObjectId ch = 0, other = 0;
  Pair() {
    a.label = "Alex", b.label = "Sam";
    a.id = crypto::Identity::generate();
    b.id = crypto::Identity::generate();
    a.doc.reset(makeEmptySong());
    ch = a.doc.addChannel("Keys", "gl.sampler");
    other = a.doc.addChannel("Strings", "gl.sampler");
    a.folder = tmpDir("notefx_r22_a");
    b.folder = tmpDir("notefx_r22_b");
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

const PluginState* fxOf(const Peer& p, ObjectId ch, int i) {
  const Channel* c = p.doc.song().channel(ch);
  return c && static_cast<size_t>(i) < c->noteFx.size() ? &c->noteFx[static_cast<size_t>(i)] : nullptr;
}
float param(const Peer& p, ObjectId ch, int i, int k) {
  const PluginState* s = fxOf(p, ch, i);
  return s && static_cast<size_t>(k) < s->params.size() ? s->params[static_cast<size_t>(k)] : -999.f;
}
bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }
void expect(bool ok, const std::string& name) { ::expect(ok, name.c_str()); }

// The parameter each editor's main drag moves, a value inside its range and different from the default.
struct Probe {
  int param;
  float value;
};
Probe probeOf(const std::string& type) {
  if (type == "gl.arp") return {mod::ArGate, 0.3f};
  if (type == "gl.chord") return {mod::ChStrum, 0.05f};
  if (type == "gl.notesq") return {mod::seqParam(5, mod::SqVelocity), 0.25f};
  if (type == "gl.keymap") return {mod::KmMap + 6, 1.0f};
  if (type == "gl.split") return {mod::splitParam(0, mod::SpHigh), 64.0f};
  if (type == "gl.velscale") return {mod::VsTension, 0.4f};
  return {mod::CmMap + 4, 1.0f};
}

}  // namespace

int main() {
  // ---- state compatibility
  for (const char* ty : kTypes) {
    const PluginInfo* info = findPlugin(ty);
    expect(info != nullptr, std::string(ty) + " is registered");
    if (!info) continue;
    const PluginState def = defaultPluginState(ty);
    expect(def.params.size() == info->params.size(), std::string(ty) + ": the default state has every parameter");
    for (size_t cut : {size_t{0}, size_t{1}, info->params.size() / 2}) {  // an older, shorter save
      PluginState old = def;
      old.params.resize(cut);
      normalizePluginState(old);
      // filled with the defaults, or with the old default a parameter added later keeps for old saves
      bool same = old.params.size() == def.params.size();
      for (size_t k = cut; same && k < def.params.size(); ++k) {
        const auto& d = info->params[k];
        same = near(old.params[k], def.params[k]) || (old.params[k] >= d.min - 1e-6 && old.params[k] <= d.max + 1e-6);
      }
      expect(same, std::string(ty) + ": a save with " + std::to_string(cut) + " values is filled with in-range defaults");
    }
    for (const auto& pr : info->presets) {
      bool inRange = true;
      for (const auto& [k, v] : pr.values) {
        const auto& d = info->params[static_cast<size_t>(k)];
        inRange = inRange && v >= d.min - 1e-6 && v <= d.max + 1e-6;
      }
      expect(inRange, std::string(ty) + ": preset \"" + pr.name + "\" keeps its values in range");
    }
  }
  {
    const std::vector<ObjectId> tg = {7, 9, 0, 12};
    const std::string data = makeNoteFxData(tg, "body text");
    expect(noteFxTargets(data) == tg && noteFxBody(data) == "body text", "the routing data the editors write reads back");
    expect(noteFxTargets("").empty() && noteFxBody("").empty(), "a processor without data has no targets");
  }

  // ---- collaboration
  for (const char* ty : kTypes) {
    Pair t;
    const std::string name(ty);
    t.a.doc.addNoteFx(t.ch, ty);
    t.sync();
    const PluginState* sb = fxOf(t.b, t.ch, 0);
    expect(sb && sb->type == name, name + ": added by one person, reaches the other");
    const Probe pr = probeOf(name);
    const float before = param(t.a, t.ch, 0, pr.param);
    // a drag: merged steps, then the gesture ends
    t.a.doc.setParam(noteFxParam(t.ch, 0, pr.param), (before + pr.value) * 0.5, true);
    t.a.doc.setParam(noteFxParam(t.ch, 0, pr.param), pr.value, true);
    t.a.doc.endGesture();
    t.sync();
    expect(near(param(t.b, t.ch, 0, pr.param), pr.value), name + ": a drag reaches the collaborator");
    t.a.doc.undo();
    t.sync();
    expect(near(param(t.a, t.ch, 0, pr.param), before) && near(param(t.b, t.ch, 0, pr.param), before), name + ": one undo takes the whole drag back on both");
    // a click from the other side
    t.b.doc.setParam(noteFxParam(t.ch, 0, pr.param), pr.value, false);
    t.b.doc.endGesture();
    t.sync();
    expect(near(param(t.a, t.ch, 0, pr.param), pr.value), name + ": a click by the collaborator reaches the first person");
    // a whole-state edit (a preset, a reset, a routing pick): the last preset, routed to the other channel
    const PluginInfo* info = findPlugin(ty);
    PluginState st = *fxOf(t.a, t.ch, 0);
    if (info && !info->presets.empty())
      for (const auto& [k, v] : info->presets.back().values) st.params[static_cast<size_t>(k)] = v;
    st.data = makeNoteFxData({t.other}, noteFxBody(st.data));
    t.a.doc.setNoteFxState(t.ch, 0, st, "preset");
    t.sync();
    const PluginState* sb2 = fxOf(t.b, t.ch, 0);
    bool same = sb2 && sb2->params.size() == st.params.size() && noteFxTargets(sb2->data) == std::vector<ObjectId>{t.other};
    // (a parameter that stays on each computer, such as the Arpeggiator's Latch, is not shared)
    for (size_t k = 0; same && k < st.params.size(); ++k) same = collab::isSessionParam(ty, k) || near(sb2->params[k], st.params[k]);
    if (!same && sb2)
      for (size_t k = 0; k < st.params.size() && k < sb2->params.size(); ++k)
        if (!collab::isSessionParam(ty, k) && !near(sb2->params[k], st.params[k])) std::printf("# %s: param %zu is %g, expected %g\n", ty, k, double(sb2->params[k]), double(st.params[k]));
    expect(same, name + ": a whole-state edit (preset, reset, routing) reaches the collaborator");
    t.a.doc.undo();
    t.sync();
    expect(near(param(t.b, t.ch, 0, pr.param), pr.value) && noteFxTargets(fxOf(t.b, t.ch, 0)->data).empty(), name + ": its undo takes it back on both");
  }
  {  // Key Zones: the velocity range bar's two ends in one gesture (the double-click reset)
    Pair t;
    t.a.doc.addNoteFx(t.ch, "gl.split");
    t.sync();
    t.a.doc.setParam(noteFxParam(t.ch, 0, mod::splitParam(1, mod::SpVelLow)), 0.2, false);
    t.a.doc.setParam(noteFxParam(t.ch, 0, mod::splitParam(1, mod::SpVelHigh)), 0.7, false);
    t.a.doc.endGesture();
    t.a.doc.endGesture();
    t.a.doc.beginGroup("reset range");  // as the range bar does it
    t.a.doc.setParam(noteFxParam(t.ch, 0, mod::splitParam(1, mod::SpVelLow)), 0.0, false);
    t.a.doc.setParam(noteFxParam(t.ch, 0, mod::splitParam(1, mod::SpVelHigh)), 1.0, false);
    t.a.doc.endGroup();
    t.sync();
    expect(near(param(t.b, t.ch, 0, mod::splitParam(1, mod::SpVelLow)), 0.0f) && near(param(t.b, t.ch, 0, mod::splitParam(1, mod::SpVelHigh)), 1.0f),
           "Key Zones: a range reset reaches the collaborator");
    t.a.doc.undo();
    t.sync();
    expect(near(param(t.b, t.ch, 0, mod::splitParam(1, mod::SpVelLow)), 0.2f) && near(param(t.b, t.ch, 0, mod::splitParam(1, mod::SpVelHigh)), 0.7f),
           "Key Zones: one undo takes both ends of the range back");
  }
  return finish();
}
