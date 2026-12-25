// Gridline: K-641, everything in a song that names an effect by its slot goes with the effect: pattern
// automation, the rack's lanes, automation clips, MIDI links, modulation links (as target and as source), Smart Controls,
// Front panel knobs and cards placed by hand in Braid. Two tracks hold effects of the same kinds, each
// effect has one reference of every sort, and each way of moving must leave every reference on its own
// effect: the one moved and the ones that make room for it. Undo is exact, and a shared session agrees. An
// effect that is removed takes its Front panel knobs along.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "collab/CollabSim.h"
#include "core/Document.h"
#include "core/MixerOps.h"
#include "core/Params.h"
#include "core/Project.h"
#include "packs/modulation/braid.h"

using namespace gl;

namespace {

namespace br = gl::braid;
using Place = std::pair<ObjectId, int>;  // track, slot

struct Rig {
  Document d;
  ObjectId ch = kNoId, a = kNoId, b = kNoId;
};
const std::vector<const char*> kA = {"gl.comp", "gl.eq", "gl.eq", "gl.peakctl", "gl.reverb"};
const std::vector<const char*> kB = {"gl.eq", "gl.comp", "gl.peakctl"};
constexpr int kEffects = 8;  // 1..5 on track a, 6..8 on track b; an effect's mix is its number / 10

float mixOf(int e) { return static_cast<float>(e) / 10.0f; }

void fill(Rig& r) {
  Document& d = r.d;
  d.reset(makeEmptySong());
  r.ch = d.addChannel("Keys", "gl.synth");
  r.a = d.addMixerTrack(), r.b = d.addMixerTrack();
  d.routeChannel(r.ch, r.a);
  d.addPattern("Second", 1, 16);
  std::map<int, Place> at;
  int e = 0;
  for (size_t k = 0; k < kA.size(); ++k) d.setSlotPlugin(r.a, static_cast<int>(k), kA[k]), at[++e] = {r.a, static_cast<int>(k)};
  for (size_t k = 0; k < kB.size(); ++k) d.setSlotPlugin(r.b, static_cast<int>(k), kB[k]), at[++e] = {r.b, static_cast<int>(k)};
  d.editSong("references", [&](Song& s) {
    for (const auto& [n, p] : at) {
      s.mixerTrack(p.first)->slots[static_cast<size_t>(p.second)].mix = mixOf(n);
      const uint32_t index = slotParam(p.first, p.second, 1).index;
      const std::string name = std::to_string(n);
      AutomationClip clip;
      clip.id = s.allocateId(), clip.name = name, clip.owner = p.first, clip.index = index;
      clip.points = {{0, 0.25f}, {96, 0.75f}};
      s.automations.push_back(clip);
      for (Pattern& pat : s.patterns)
        for (const uint32_t x : {index, slotMixParam(p.first, p.second).index}) {
          PatternAutomation l;
          l.name = name, l.owner = p.first, l.index = x;
          l.points = {{0, 0.25f}, {96, 0.75f}};
          pat.automation.push_back(l);
        }
      ControllerLink midi;
      midi.cc = n, midi.owner = p.first, midi.index = index;
      s.links.push_back(midi);
      ModLink mod;  // from a performance macro of the song to the effect
      mod.sourceOwner = kSongId, mod.sourceSlot = kLayerMacroSlot, mod.sourceOutput = n % 8, mod.owner = p.first, mod.index = index, mod.max = mixOf(n);
      s.modLinks.push_back(mod);
      SmartControlMap smart;
      smart.strip = p.first, smart.pos = n, smart.owner = p.first, smart.index = index;
      s.smooth.controls.push_back(smart);
      s.rackAutoLanes.push_back(SongAutoLane{p.first, index, name, 0x7A8696});
    }
    for (const int n : {4, 8}) {  // from the two controllers to the channel
      ModLink mod;
      mod.sourceOwner = at[n].first, mod.sourceSlot = at[n].second, mod.owner = r.ch, mod.index = n == 4 ? channelParam(r.ch, ChannelParam::Volume).index : channelParam(r.ch, ChannelParam::Pan).index, mod.max = mixOf(n);
      s.modLinks.push_back(mod);
    }
    PatternAutomation fader;  // the track's own fader: no effect's, it stays on its track
    s.rackAutoLanes.push_back(SongAutoLane{r.a, mixerParam(r.a, MixerParam::Volume).index, "fader", 0x7A8696});
    fader.name = "fader", fader.owner = r.a, fader.index = mixerParam(r.a, MixerParam::Volume).index, fader.points = {{0, 0.5f}};
    s.patterns[0].automation.push_back(fader);
  });
  for (const auto& [n, p] : at) {
    const std::string key = "s" + std::to_string(p.second);
    br::addFrontKnob(d, br::derive(d.song(), r.ch, p.first), key, 1, std::to_string(n));
    br::placeCard(d, br::derive(d.song(), r.ch, p.first), key, 20 + n, n);
  }
  br::storeSnapshot(d, r.ch, r.a, "Look");
  br::storeSnapshot(d, r.ch, r.b, "Look");
}

// Where effect n is now; a copy just made at `copied` does not count.
Place where(const Song& s, const Rig& r, int n, Place copied) {
  for (const ObjectId t : {r.a, r.b}) {
    const MixerTrack* m = s.mixerTrack(t);
    for (size_t k = 0; k < m->slots.size(); ++k)
      if (!m->slots[k].plugin.empty() && std::fabs(m->slots[k].mix - mixOf(n)) < 1e-4f && copied != Place{t, static_cast<int>(k)}) return {t, static_cast<int>(k)};
  }
  return {kNoId, -1};
}
int slotIn(uint32_t index) { return index >= kSlotBase ? static_cast<int>((index - kSlotBase) / kSlotStride) : -1; }

// The sorts of reference that are not on their own effect ("" = all right). `moved`: the effect that went to
// another track: its Smart Control goes (K-112D) and its card stands in the row again.
std::string wrong(const Song& s, const Rig& r, int moved = 0, Place copied = {kNoId, -1}) {
  std::string bad;
  const auto check = [&](const char* sort, bool ok) {
    if (!ok && bad.find(sort) == std::string::npos) bad += std::string(bad.empty() ? "" : ", ") + sort;
  };
  size_t lanes = 0;
  for (int n = 1; n <= kEffects; ++n) {
    const Place p = where(s, r, n, copied);
    const std::string name = std::to_string(n);
    const auto on = [&](ObjectId owner, uint32_t index) { return Place{owner, slotIn(index)} == p; };
    int clips = 0, midi = 0, mod = 0, smart = 0;
    for (const AutomationClip& c : s.automations)
      if (c.name == name) ++clips, check("automation clip", on(c.owner, c.index));
    for (const Pattern& pat : s.patterns) {
      int here = 0;
      for (const PatternAutomation& l : pat.automation)
        if (l.name == name) ++here, check("pattern automation", on(l.owner, l.index));
      check("pattern automation", here == 2);
    }
    for (const ControllerLink& l : s.links)
      if (l.cc == n) ++midi, check("MIDI link", on(l.owner, l.index));
    for (const ModLink& l : s.modLinks)
      if (std::fabs(l.max - mixOf(n)) < 1e-4f) {
        if (l.owner == r.ch) check("modulation source", Place{l.sourceOwner, l.sourceSlot} == p);
        else check("modulation link", on(l.owner, l.index));
        ++mod;
      }
    for (const SmartControlMap& c : s.smooth.controls)
      if (c.pos == n) ++smart, check("Smart Control", on(c.owner, c.index));
    check("automation clip", clips == 1), check("MIDI link", midi == 1), check("Smart Control", smart == (n == moved ? 0 : 1));
    check("modulation link", mod == (n == 4 || n == 8 ? 2 : 1));
    int rack = 0;
    for (const SongAutoLane& l : s.rackAutoLanes)
      if (l.name == name) ++rack, check("rack lane", on(l.owner, l.index));
    check("rack lane", rack == 1);
    int knobs = 0, cards = 0;
    for (const ObjectId t : {r.a, r.b}) {
      for (const br::ShownKnob& k : br::frontKnobs(s, kNoId, t))
        if (k.name == name) ++knobs, check("Front panel knob", on(k.pid.owner, k.pid.index));
      const br::Board b = br::derive(s, r.ch, t);
      for (const br::Dev& dev : b.devs)
        if (dev.placed && dev.row == n) ++cards, check("card place", Place{t, dev.slot} == p && dev.col == 20 + n);
    }
    check("Front panel knob", knobs == 1), check("card place", cards == (n == moved ? 0 : 1));
  }
  for (const Pattern& pat : s.patterns) {
    std::map<std::pair<ObjectId, uint32_t>, int> seen;
    for (const PatternAutomation& l : pat.automation) {
      check("one lane per target", ++seen[{l.owner, l.index}] == 1);
      if (l.name == "fader") check("fader lane", l.owner == r.a && l.index == mixerParam(r.a, MixerParam::Volume).index), ++lanes;
    }
  }
  check("fader lane", lanes == 1);
  std::map<std::pair<ObjectId, uint32_t>, int> rackSeen;
  for (const SongAutoLane& l : s.rackAutoLanes) {
    check("one rack lane per target", ++rackSeen[{l.owner, l.index}] == 1);
    if (l.name == "fader") check("fader's rack lane", l.owner == r.a && slotIn(l.index) < 0);
  }
  for (const ObjectId t : {r.a, r.b}) {  // a snapshot has one value per knob
    const br::Record rec = br::trackRecord(s, t);
    for (const br::Snapshot& sn : rec.snaps) check("snapshot values", sn.values.size() == rec.front.size());
  }
  return bad;
}

void way(const std::string& name, int moved, const std::function<bool(Rig&)>& edit, const std::function<Place(const Rig&)>& copied = {}, size_t steps = 1) {
  Rig r;
  fill(r);
  const std::string before = projectToText(r.d.song());
  const size_t p = r.d.history().position();
  const bool ok = edit(r);
  const Place c = copied ? copied(r) : Place{kNoId, -1};
  std::string bad = wrong(r.d.song(), r, moved, c);
  expect(ok && bad.empty(), (name + ": every reference stays with its effect" + (bad.empty() ? "" : " (wrong: " + bad + ")")).c_str());
  expect(r.d.history().position() == p + steps, (name + ": undo steps").c_str());
  const std::string after = projectToText(r.d.song());
  for (size_t k = 0; k < steps; ++k) r.d.undo();
  expect(projectToText(r.d.song()) == before, (name + ": undo is exact").c_str());
  for (size_t k = 0; k < steps; ++k) r.d.redo();
  expect(projectToText(r.d.song()) == after, (name + ": redo is exact").c_str());
}

void ways() {
  using mixops::moveSlotTo;
  {
    Rig r;
    fill(r);
    const std::string bad = wrong(r.d.song(), r);
    expect(bad.empty(), ("start: every reference is on its effect " + bad).c_str());
  }
  way("up and down its track", 0, [](Rig& r) { return r.d.moveSlot(r.a, 1, 3); });
  way("swap on its track", 0, [](Rig& r) { return r.d.moveSlot(r.a, 2, 1); });
  way("to a taken slot of track b", 2, [](Rig& r) { return moveSlotTo(r.d, r.a, 1, r.b, 0); });
  way("to a free slot of track b", 3, [](Rig& r) { return moveSlotTo(r.d, r.a, 2, r.b, 6); });
  way("back from track b, above the others", 6, [](Rig& r) { return moveSlotTo(r.d, r.b, 0, r.a, 0); });
  way("a controller to track b", 4, [](Rig& r) { return moveSlotTo(r.d, r.a, 3, r.b, 1); });
  way("copy above the others", 0, [](Rig& r) { return moveSlotTo(r.d, r.b, 0, r.a, 1, true); }, [](const Rig& r) { return Place{r.a, 1}; });
  way("copy the other way", 0, [](Rig& r) { return moveSlotTo(r.d, r.a, 1, r.b, 0, true); }, [](const Rig& r) { return Place{r.b, 0}; });
  way("copy to a free slot of its track", 0, [](Rig& r) { return moveSlotTo(r.d, r.a, 1, r.a, 7, true); }, [](const Rig& r) { return Place{r.a, 7}; });
  {  // two effects change places between the tracks
    Rig r;
    fill(r);
    const std::string before = projectToText(r.d.song());
    expect(moveSlotTo(r.d, r.a, 1, r.b, 0) && moveSlotTo(r.d, r.b, 1, r.a, 1), "swap between tracks: both go");
    // (both lost their Smart Control and the place of their card: checked one by one above)
    const std::string bad = wrong(r.d.song(), r, 2);
    expect(bad == "Smart Control, card place", ("swap between tracks: the rest stays with its effect (" + bad + ")").c_str());
    r.d.undo(), r.d.undo();
    expect(projectToText(r.d.song()) == before, "swap between tracks: undo is exact");
  }
  {  // a lane left behind by a removed effect does not end up beside the lane of the one that comes in
    Rig r;
    fill(r);
    r.d.setSlotPlugin(r.b, 0, "");
    expect(moveSlotTo(r.d, r.a, 1, r.b, 0), "left-over lane: the effect goes to the free slot");
    for (const Pattern& pat : r.d.song().patterns) {
      std::vector<std::string> names;
      for (const PatternAutomation& l : pat.automation)
        if (l.owner == r.b && l.index == slotParam(r.b, 0, 1).index) names.push_back(l.name);
      expect(names == std::vector<std::string>{"2"}, "left-over lane: only the moved effect's own lane drives it");
    }
    std::vector<std::string> rack;
    for (const SongAutoLane& l : r.d.song().rackAutoLanes)
      if (l.owner == r.b && l.index == slotParam(r.b, 0, 1).index) rack.push_back(l.name);
    expect(rack == std::vector<std::string>{"2"}, "left-over lane: the same in the rack's list of lanes");
  }
  {  // a copy starts without automation, links and knobs of its own
    Rig r;
    fill(r);
    moveSlotTo(r.d, r.a, 1, r.b, 6, true);
    const Song& s = r.d.song();
    const auto on = [&](ObjectId owner, uint32_t index) { return owner == r.b && slotIn(index) == 6; };
    bool none = true;
    for (const auto& c : s.automations) none = none && !on(c.owner, c.index);
    for (const auto& pat : s.patterns)
      for (const auto& l : pat.automation) none = none && !on(l.owner, l.index);
    for (const auto& l : s.links) none = none && !on(l.owner, l.index);
    for (const auto& l : s.modLinks) none = none && !on(l.owner, l.index);
    for (const auto& l : s.rackAutoLanes) none = none && !on(l.owner, l.index);
    for (const auto& k : br::frontKnobs(s, kNoId, r.b)) none = none && !on(k.pid.owner, k.pid.index);
    expect(none, "copy: it gets no automation, link or knob; the original keeps its own");
  }
}

// The Front panel knobs of a track by name, those that turn another effect than their own marked "!".
std::string knobsOf(const Song& s, const Rig& r, ObjectId t) {
  std::string out;
  for (const br::ShownKnob& k : br::frontKnobs(s, kNoId, t))
    out += k.name + (Place{k.pid.owner, slotIn(k.pid.index)} == where(s, r, std::atoi(k.name.c_str()), {kNoId, -1}) ? "" : "!") + " ";
  return out;
}
// An effect that goes, or gives way to another kind, takes its Front panel knob and its card's place with it:
// the knob does not go over to another effect of the same kind. Automation and MIDI links stay (K-491 asks).
void removing() {
  const auto gone = [](const std::string& name, const std::string& left, const std::function<bool(Rig&)>& edit) {
    Rig r;
    fill(r);
    const std::string before = projectToText(r.d.song());
    const size_t p = r.d.history().position();
    const auto clips = r.d.song().automations;
    const auto patterns = r.d.song().patterns;
    const auto links = r.d.song().links;
    expect(edit(r), (name + ": done").c_str());
    const Song& s = r.d.song();
    const std::string knobs = knobsOf(s, r, r.a);
    expect(knobs == left, (name + ": the knobs left are \"" + knobs + "\", as \"" + left + "\"").c_str());
    const br::Record rec = br::trackRecord(s, r.a);
    expect(rec.pos.size() == rec.front.size(), (name + ": the places of the cards left are those of the effects left").c_str());
    bool values = true;
    for (const br::Snapshot& sn : rec.snaps) values = values && sn.values.size() == rec.front.size();
    expect(values, (name + ": a snapshot has one value per knob").c_str());
    expect(s.automations == clips && s.patterns == patterns && s.links == links, (name + ": automation and MIDI links stay").c_str());
    expect(r.d.history().position() == p + 1, (name + ": one undo step").c_str());
    r.d.undo();
    expect(projectToText(r.d.song()) == before, (name + ": undo is exact").c_str());
  };
  gone("remove", "1 3 4 5 ", [](Rig& r) { return r.d.setSlotPlugin(r.a, 1, ""); });
  gone("another kind in its place", "1 3 4 5 ", [](Rig& r) { return r.d.setSlotPlugin(r.a, 1, "gl.delay"); });
  gone("clear all", "", [](Rig& r) {
    return mixops::replaceChain(r.d, r.a, "clear effects", [](MixerTrack& t) { t.slots.assign(kDefaultEffectSlots, EffectSlot{}); });
  });
  gone("a chain with an EQ elsewhere", "1 ", [](Rig& r) {
    return mixops::replaceChain(r.d, r.a, "load effect chain", [](MixerTrack& t) {
      const EffectSlot comp = t.slots[0], eq = t.slots[1];
      t.slots.assign(kDefaultEffectSlots, EffectSlot{});
      t.slots[0] = comp, t.slots[3] = eq;
    });
  });
  Rig r;
  fill(r);
  expect(r.d.setSlotPlugin(r.a, 1, "gl.eq") && br::frontKnobs(r.d.song(), kNoId, r.a).size() == 5, "a fresh one of the same kind keeps the knob");
}

// A song saved by an older Gridline after such a move opens as it was saved: nothing is put right on its own.
void oldSongs() {
  Rig r;
  fill(r);
  r.d.editMixerTrack(r.a, "as 0.7.9 left it", [](MixerTrack& t) { std::swap(t.slots[1], t.slots[4]); });
  const std::string text = projectToText(r.d.song());
  Song s;
  std::string err;
  expect(loadProjectText(text, "", s, &err) && projectToText(s) == text, "an old song opens and saves unchanged");
}

void session() {
  using namespace gl::collab;
  using namespace sim;
  Clock clock;
  Net net(641);
  Peer ann, ben;
  ann.label = "Ann", ben.label = "Ben";
  for (Peer* p : {&ann, &ben}) p->id = crypto::Identity::generate();
  Rig r;
  fill(r);
  ann.doc.reset(r.d.song());
  ann.folder = tmpDir("k641_a");
  ben.folder = tmpDir("k641_b");
  std::string err;
  ann.s = Session::create(ann.doc, config(ann.folder, ann.id, ann.label, &clock), &err);
  expect(ann.s != nullptr, "session: started");
  if (!ann.s) return;
  net.add(&ann);
  ben.s = Session::join(ben.doc, config(ben.folder, ben.id, ben.label, &clock), ticketOf(*ann.s), &err);
  ann.s->admitMember(memberOf(ben));
  net.add(&ben);
  net.connect(&ann, &ben);
  settle(net, {&ann, &ben}, clock);
  const auto both = [&](const std::string& name, int moved) {
    settle(net, {&ann, &ben}, clock);
    const Song &x = ann.doc.song(), &y = ben.doc.song();
    const std::string p = wrong(x, r, moved), q = wrong(y, r, moved);
    expect(p.empty() && q.empty(), ("session, " + name + ": right for both (Ann: " + p + "; Ben: " + q + ")").c_str());
    expect(x.mixer == y.mixer && x.patterns == y.patterns && x.links == y.links && x.modLinks == y.modLinks && x.automations == y.automations &&
               x.rackAutoLanes == y.rackAutoLanes,
           ("session, " + name + ": both songs are the same").c_str());
  };
  both("start", 0);
  expect(mixops::moveSlotTo(ann.doc, r.a, 1, r.b, 0), "session: Ann moves an effect to track b");
  both("Ann's move", 2);
  ann.doc.undo();
  both("Ann's undo", 0);
  expect(mixops::moveSlotTo(ben.doc, r.b, 0, r.a, 0), "session: Ben moves one to track a");
  both("Ben's move", 6);
  ben.doc.undo();
  both("Ben's undo", 0);
  mixops::moveSlotTo(ann.doc, r.a, 1, r.b, 0);
  ben.doc.editMixerTrack(r.b, "fader", [](MixerTrack& t) { t.volume = 0.5f; });
  both("Ann's move while Ben turns a fader", 2);
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k641slotrefs");
  ways();
  removing();
  oldSongs();
  session();
  return finish();
}
