// Gridline - Suite Mini editors (the Strip layout): an edit in any of the 35 editors and its undo reach a
// collaborator. The editors change a parameter the way a knob, a segment, a switch, a step or a pad drag does
// (setParam, merged while dragging, endGesture on release); for every Mini plugin this checks a knob, each
// option (choice or switch), and the controls inside the displays (Vowel's pad, Weave's cells, Pulse's
// steps): the other person sees the new value, then the old one again after one undo. Two peers wired
// together in memory (tests/collab/CollabSim.h), fixed seed.
#include <cmath>
#include <optional>
#include <string>
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "collab/LocalState.h"
#include "core/PluginInfo.h"
#include "core/PluginParams.h"
#include "core/Params.h"
#include "core/Project.h"
#include "packs/mini/mini.h"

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
    a.folder = tmpDir("k401_mini_collab_a");
    b.folder = tmpDir("k401_mini_collab_b");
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

double paramOf(const Peer& p, ParamId pid) {
  const std::optional<double> v = getParam(p.doc.song(), pid);
  return v ? *v : std::nan("");
}

double otherValue(const ParamDesc& d, double cur) {
  const double span = d.max - d.min;
  double v = cur + span * 0.25;
  if (v > d.max) v = cur - span * 0.25;
  if (d.kind == ParamKind::Choice || d.kind == ParamKind::Toggle) v = std::round(v);
  if (v == cur) v = (cur == d.max) ? d.min : d.max;
  return v;
}

}  // namespace

int main() {
  using namespace packs::mini;
  Pair t(4011);
  std::vector<std::string> types;
  for (const Entry& e : kEntries) types.push_back(e.type);
  expect(types.size() == 35, "35 Mini plugins");
  expect(t.a.doc.song().mixer.size() > 1 + (types.size() - 1) / 8, "insert tracks to hold the effects");
  auto trackOf = [&](size_t i) { return t.a.doc.song().mixer[1 + i / 8].id; };
  auto slotOf = [](size_t i) { return static_cast<int>(i % 8); };
  for (size_t i = 0; i < types.size(); ++i) {
    expect(t.a.doc.setSlotPlugin(trackOf(i), slotOf(i), types[i]), (types[i] + ": placed in a slot").c_str());
    t.sync();
  }

  int checked = 0;
  auto check = [&](const std::string& type, ParamId pid, const ParamDesc& d, bool drag) {
    const double before = paramOf(t.a, pid);
    const double target = otherValue(d, before);
    if (drag) {
      for (int s = 1; s <= 4; ++s) t.a.doc.setParam(pid, before + (target - before) * s / 4.0, true);
      t.a.doc.endGesture();
    } else {
      t.a.doc.setParam(pid, target, false);  // a click: a segment, a switch, a step
    }
    t.sync();
    const double seen = paramOf(t.b, pid);
    expect(std::abs(seen - paramOf(t.a, pid)) < 1e-6 && std::abs(seen - before) > 1e-9, (type + " " + d.name + ": the edit reaches the collaborator").c_str());
    t.a.doc.undo();
    t.sync();
    expect(std::abs(paramOf(t.b, pid) - before) < 1e-6 && std::abs(paramOf(t.a, pid) - before) < 1e-6,
           (type + " " + d.name + ": one undo takes it back for the collaborator too").c_str());
    ++checked;
  };

  for (size_t i = 0; i < types.size(); ++i) {
    const std::string& type = types[i];
    const PluginInfo* info = findPlugin(type);
    if (!info) continue;
    const ObjectId track = trackOf(i);
    const int slot = slotOf(i);
    auto pid = [&](int k) { return slotParam(track, slot, k); };
    bool knob = false;
    for (size_t k = 0; k < info->params.size(); ++k) {
      const ParamDesc& d = info->params[k];
      const bool option = d.kind == ParamKind::Choice || d.kind == ParamKind::Toggle;
      if (type == "gl.minipulse" && k < 16 && k != 0 && k != 5) continue;  // two of the 16 steps
      if (!option && knob) continue;
      check(type, pid(static_cast<int>(k)), d, !option);
      if (!option) knob = true;
    }
    // The controls inside the displays: Vowel's pad moves Open and Front in one gesture; Weave's cells.
    if (type == "gl.minivowel") {
      const double x0 = paramOf(t.a, pid(vowel::X)), y0 = paramOf(t.a, pid(vowel::Y));
      t.a.doc.beginPointerGesture();  // the app wraps every press .. release this way
      for (int s = 1; s <= 4; ++s) {
        t.a.doc.setParam(pid(vowel::X), x0 + 0.08 * s, true);
        t.a.doc.setParam(pid(vowel::Y), y0 - 0.06 * s, true);
      }
      t.a.doc.endGesture();
      t.a.doc.endPointerGesture();
      t.sync();
      expect(std::abs(paramOf(t.b, pid(vowel::X)) - (x0 + 0.32)) < 1e-6 && std::abs(paramOf(t.b, pid(vowel::Y)) - (y0 - 0.24)) < 1e-6,
             "Vowel pad: a drag reaches the collaborator (open and front)");
      t.a.doc.undo();
      t.sync();
      expect(std::abs(paramOf(t.b, pid(vowel::X)) - x0) < 1e-6 && std::abs(paramOf(t.b, pid(vowel::Y)) - y0) < 1e-6,
             "Vowel pad: one undo takes the whole drag back for the collaborator");
    }
    if (type == "gl.miniweave")
      for (int k : {weave::RL, weave::RR}) check(type, pid(k), info->params[static_cast<size_t>(k)], true);
  }
  expect(checked >= 35 * 2, "every Mini plugin: a knob and its options checked");
  std::printf("# %d controls checked\n", checked);
  return finish();
}
