// Gridline - K-141: undo and redo in a collaborative project. Each person has their own
// history: Ctrl+Z takes back one of your own steps per press, newest first, and only what is
// still yours (a collaborator's later edit stays and you are told); redo puts back what you
// undid. Two and three peers wired together in memory (tests/collab/CollabSim.h), random
// delays, reordering and partitions with fixed seeds.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "collab/LocalState.h"
#include "core/Mcp.h"
#include "core/Project.h"
#include "core/ProjectScript.h"
#include "packs/modulation/junction.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;

namespace {

struct Trio {
  Clock clock;
  Net net;
  Peer a, b, c;
  std::vector<std::string> notices;  // what A was told
  explicit Trio(uint32_t seed, const std::string& name, bool three = false) : net(seed) {
    a.label = "Alex";
    b.label = "Sam";
    c.label = "Kim";
    for (Peer* p : {&a, &b, &c}) p->id = crypto::Identity::generate();
    a.doc.reset(makeEmptySong());
    a.doc.addChannel("Kick", "gl.kick");
    a.doc.addChannel("Lead", "gl.synth");
    a.folder = tmpDir("k141_" + name + "_a");
    b.folder = tmpDir("k141_" + name + "_b");
    c.folder = tmpDir("k141_" + name + "_c");
    std::string err;
    a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
    a.s->onNotice = [this](const std::string& t, bool) { notices.push_back(t); };
    net.add(&a);
    join(b);
    if (three) join(c);
    sync();
  }
  void join(Peer& p) {
    std::string err;
    p.s = Session::join(p.doc, config(p.folder, p.id, p.label, &clock), ticketOf(*a.s), &err);
    a.s->admitMember(memberOf(p));
    net.add(&p);
    net.connect(&a, &p);
    if (&p == &c) net.connect(&b, &c);
  }
  std::vector<Peer*> all() { return c.s ? std::vector<Peer*>{&a, &b, &c} : std::vector<Peer*>{&a, &b}; }
  void sync() { settle(net, all(), clock); }
  ObjectId lead() const { return a.doc.song().channels[1].id; }
  ObjectId kick() const { return a.doc.song().channels[0].id; }
  std::string lastNotice() const { return notices.empty() ? std::string() : notices.back(); }
};

bool same(const Peer& x, const Peer& y) { return songText(x) == songText(y); }
bool near(double a, double b) { return std::abs(a - b) < 1e-5; }
double vol(const Peer& p, ObjectId ch) {
  const Channel* c = p.doc.song().channel(ch);
  return c ? c->gain : -1;
}
double pan(const Peer& p, ObjectId ch) {
  const Channel* c = p.doc.song().channel(ch);
  return c ? c->pan : -9;
}
const Clip* clipOf(const Peer& p, ObjectId id) { return p.doc.song().clip(id); }
bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
void setVol(Peer& p, ObjectId ch, double v) { p.doc.setParam(channelParam(ch, ChannelParam::Volume), v, false); }
void setPan(Peer& p, ObjectId ch, double v) { p.doc.setParam(channelParam(ch, ChannelParam::Pan), v, false); }

// C1: the same knob changed several times by one person: every press walks one step.
void testSameRegisterChain() {
  Trio t(101, "chain");
  const ObjectId L = t.lead();
  const double v0 = vol(t.a, L);
  for (double v : {0.1, 0.2, 0.3}) {
    setVol(t.a, L, v);
    t.sync();
  }
  std::vector<double> seen;
  for (int i = 0; i < 3; ++i) {
    t.a.doc.undo();
    t.sync();
    seen.push_back(vol(t.b, L));
  }
  for (int i = 0; i < 3; ++i) {
    t.a.doc.redo();
    t.sync();
    seen.push_back(vol(t.b, L));
  }
  expect(near(seen[0], 0.2) && near(seen[1], 0.1) && near(seen[2], v0) && near(seen[3], 0.1) && near(seen[4], 0.2) && near(seen[5], 0.3),
         "undo and redo walk the same knob one press at a time, for everyone");
  expect(t.notices.empty(), "nothing to tell when every step undoes and redoes whole");
}

// C1 for a clip's placement, an object's presence and a list order.
void testOtherRegisterChains() {
  {
    Trio t(102, "clipchain");
    const ObjectId pat = t.a.doc.song().patterns[0].id;
    const ObjectId cl = t.a.doc.addClip(pat, 0, 0);
    t.sync();
    t.a.doc.moveClip(cl, 1, 96 * 4);
    t.sync();
    t.a.doc.moveClip(cl, 2, 96 * 8);
    t.sync();
    t.a.doc.undo();
    t.a.doc.undo();
    t.sync();
    const Clip* c = clipOf(t.b, cl);
    expect(c && c->track == 0 && c->start == 0 && same(t.a, t.b), "a clip moved twice, two undos: back where it was");
  }
  {
    Trio t(103, "createdelete");
    const ObjectId pat = t.a.doc.song().patterns[0].id;
    const ObjectId cl = t.a.doc.addClip(pat, 0, 0);
    t.sync();
    t.a.doc.removeClip(cl);
    t.sync();
    t.a.doc.undo();
    t.sync();
    const bool back = clipOf(t.b, cl) != nullptr;
    t.a.doc.undo();
    t.sync();
    const bool gone = !clipOf(t.b, cl);
    t.a.doc.redo();
    t.sync();
    expect(back && gone && clipOf(t.b, cl), "add then delete a clip: undo brings it back, undo again removes it, redo adds it");
  }
  {
    Trio t(119, "order");
    t.a.doc.addChannel("Third", "gl.hat");
    t.sync();
    auto order = [](const Peer& p) {
      std::string s;
      for (const auto& c : p.doc.song().channels) s += c.name + ",";
      return s;
    };
    const std::string o0 = order(t.a);
    const ObjectId k = t.kick();
    t.a.doc.moveChannel(k, 2);
    t.sync();
    t.a.doc.moveChannel(k, 1);
    t.sync();
    t.a.doc.undo();
    t.a.doc.undo();
    t.sync();
    expect(order(t.b) == o0 && same(t.a, t.b), "a channel moved twice in the rack, two undos: back in place");
  }
  {
    Trio t(121, "jump");
    const ObjectId L = t.lead(), K = t.kick();
    setVol(t.a, L, 0.1);
    t.sync();
    setVol(t.b, K, 0.6);
    t.sync();
    setVol(t.a, L, 0.2);
    setPan(t.a, L, 0.2);
    t.sync();
    t.a.doc.jumpTo(0);
    t.sync();
    expect(near(vol(t.b, L), 0.78) && near(pan(t.b, L), 0) && near(vol(t.b, K), 0.6), "jumping to the start of your history undoes only yours");
    t.a.doc.jumpTo(3);
    t.sync();
    expect(near(vol(t.b, L), 0.2) && near(pan(t.b, L), 0.2) && near(vol(t.b, K), 0.6), "jumping back to the end redoes only yours");
  }
}

// Edits of two people interleaved on different things.
void testInterleaved() {
  Trio t(104, "interleave");
  const ObjectId L = t.lead(), K = t.kick();
  const double l0 = vol(t.a, L), k0 = vol(t.a, K);
  setVol(t.a, L, 0.3);
  t.sync();
  setVol(t.b, K, 0.4);
  t.sync();
  setPan(t.a, L, 0.5);
  t.sync();
  setPan(t.b, K, -0.5);
  t.sync();
  t.a.doc.undo();
  t.sync();
  expect(near(pan(t.a, L), 0) && near(pan(t.a, K), -0.5), "your undo takes back your latest edit; the collaborator's later one stays");
  t.b.doc.undo();
  t.sync();
  expect(near(pan(t.b, K), 0) && near(vol(t.b, L), 0.3), "their undo takes back their latest edit only");
  t.a.doc.undo();
  t.b.doc.undo();
  t.sync();
  expect(near(vol(t.a, L), l0) && near(vol(t.a, K), k0) && same(t.a, t.b), "both undo again: everything back to the start");
  t.a.doc.redo();
  t.sync();
  expect(near(vol(t.b, L), 0.3) && near(vol(t.b, K), k0), "your redo puts back only your edit");
  t.b.doc.redo();
  t.b.doc.redo();
  t.a.doc.redo();
  t.sync();
  expect(near(vol(t.a, L), 0.3) && near(vol(t.a, K), 0.4) && near(pan(t.a, L), 0.5) && near(pan(t.a, K), -0.5) && same(t.a, t.b),
         "all redos: every edit back");
}

// D2 / D6: a collaborator's later edit of the same thing stays, for undo and for redo, with a message.
void testTheirsStays() {
  {
    Trio t(105, "redoafter");
    const ObjectId L = t.lead();
    setVol(t.a, L, 0.2);
    t.sync();
    t.a.doc.undo();
    t.sync();
    setVol(t.b, L, 0.6);
    t.sync();
    expect(t.a.doc.history().canRedo(), "a collaborator's edit keeps your redo");
    t.a.doc.redo();
    t.sync();
    expect(near(vol(t.a, L), 0.6) && near(vol(t.b, L), 0.6), "redo never clobbers a newer edit by someone else");
    expect(has(t.lastNotice(), "Nothing left to redo") && has(t.lastNotice(), "Sam"), "and says who changed it");
  }
  {
    Trio t(115, "nothingleft");
    const ObjectId L = t.lead();
    t.a.doc.renameChannel(L, "Mine");
    t.sync();
    setVol(t.a, L, 0.2);
    t.sync();
    setVol(t.b, L, 0.9);
    t.sync();
    const bool ok = t.a.doc.undo();
    t.sync();
    expect(ok && near(vol(t.a, L), 0.9) && t.a.doc.song().channel(L)->name == "Mine", "D5: the press uses your overwritten step and changes nothing");
    expect(has(t.lastNotice(), "Nothing left to undo") && has(t.lastNotice(), "Sam"), "D5: you are told who changed it after you");
    const auto* st = dynamic_cast<const CollabStep*>(t.a.doc.stepNote(1, NoteSlot::Collab));
    expect(st && st->state == CollabStep::State::NothingUndone, "the history panel shows the step as overwritten");
    t.a.doc.undo();
    t.sync();
    expect(t.b.doc.song().channel(L)->name == "Lead", "the next press takes back your step before it");
  }
  {
    Trio t(120, "partial");
    const ObjectId L = t.lead();
    t.a.doc.beginGroup("two knobs");
    setVol(t.a, L, 0.2);
    setPan(t.a, L, 0.4);
    t.a.doc.endGroup();
    t.sync();
    setPan(t.b, L, -0.7);
    t.sync();
    t.a.doc.undo();
    t.sync();
    expect(near(vol(t.b, L), 0.78) && near(pan(t.b, L), -0.7), "a partly overwritten step undoes the rest and keeps the collaborator's part");
    expect(has(t.lastNotice(), "except what Sam changed"), "and says so");
  }
  {
    Trio t(130, "putback");
    const ObjectId L = t.lead();
    setVol(t.a, L, 0.2);
    t.sync();
    setVol(t.b, L, 0.6);
    t.sync();
    t.b.doc.undo();  // Sam takes his edit back: the knob is as Alex left it again
    t.sync();
    t.a.doc.undo();
    t.sync();
    expect(near(vol(t.b, L), 0.78), "a collaborator who undid their change leaves your step undoable");
  }
  {
    Trio t(131, "notputback");
    const ObjectId L = t.lead();
    setVol(t.a, L, 0.2);
    t.sync();
    setVol(t.a, L, 0.5);
    t.sync();
    setVol(t.b, L, 0.2);  // Sam sets a value that happens to equal Alex's older one
    t.sync();
    t.a.doc.undo();
    t.a.doc.undo();
    t.sync();
    expect(near(vol(t.b, L), 0.2), "a collaborator's later value stays even when it equals one of yours");
  }
}

// D3: undo of something you created that a collaborator has since used: kept, with a message.
void testCreatedThenUsed() {
  {
    Trio t(106, "clipused");
    const ObjectId pat = t.a.doc.song().patterns[0].id;
    const ObjectId cl = t.a.doc.addClip(pat, 0, 0);
    t.sync();
    t.b.doc.moveClip(cl, 3, 96 * 16);
    t.sync();
    t.a.doc.undo();
    t.sync();
    const Clip* c = clipOf(t.b, cl);
    expect(c && c->track == 3 && clipOf(t.a, cl), "undo of a clip a collaborator has since moved keeps it");
    expect(has(t.lastNotice(), "Kept") && has(t.lastNotice(), "Sam"), "and says why");
  }
  {
    Trio t(117, "chanused");
    const ObjectId pat = t.a.doc.song().patterns[0].id;
    const ObjectId ch = t.a.doc.addChannel("New", "gl.synth");
    t.sync();
    t.b.doc.addNote(pat, ch, Note(0, 96, 60, 100));
    t.sync();
    t.a.doc.undo();
    t.sync();
    const Pattern* p = t.b.doc.song().pattern(pat);
    expect(t.b.doc.song().channel(ch) && p && p->notes.count(ch) && !p->notes.at(ch).empty(),
           "undo of a channel a collaborator has since written notes for keeps it and their notes");
    expect(has(t.lastNotice(), "channel New"), "the message names what was kept");
  }
  {
    Trio t(132, "patused");
    const ObjectId pat = t.a.doc.addPattern("Mine");
    t.sync();
    const ObjectId cl = t.b.doc.addClip(pat, 1, 0);
    t.sync();
    t.a.doc.undo();
    t.sync();
    expect(t.b.doc.song().pattern(pat) && clipOf(t.b, cl), "undo of a pattern a collaborator has since placed keeps it and their clip");
  }
  {
    Trio t(133, "unused");
    const ObjectId pat = t.a.doc.song().patterns[0].id;
    const ObjectId cl = t.a.doc.addClip(pat, 0, 0);
    t.sync();
    t.b.doc.moveClip(cl, 3, 96 * 16);
    t.sync();
    t.b.doc.undo();  // Sam puts it back where it was
    t.sync();
    t.a.doc.undo();
    t.sync();
    expect(!clipOf(t.b, cl), "an object a collaborator touched and put back is yours to remove");
  }
  {
    Trio t(112, "notes");
    const ObjectId L = t.lead();
    const ObjectId pat = t.a.doc.song().patterns[0].id;
    t.a.doc.addNote(pat, L, Note(0, 96, 60, 100));
    t.sync();
    t.b.doc.addNote(pat, L, Note(96, 96, 62, 100));
    t.sync();
    t.a.doc.addNote(pat, L, Note(192, 96, 64, 100));
    t.sync();
    t.a.doc.undo();
    t.a.doc.undo();
    t.sync();
    const Pattern* p = t.b.doc.song().pattern(pat);
    const auto it = p->notes.find(L);
    expect(it != p->notes.end() && it->second.size() == 1 && it->second[0].pitch == 62 && same(t.a, t.b),
           "your two undos remove your two notes and keep the collaborator's note between them");
    t.a.doc.redo();
    t.a.doc.redo();
    t.sync();
    const Pattern* q = t.b.doc.song().pattern(pat);
    expect(q->notes.count(L) && q->notes.at(L).size() == 3 && same(t.a, t.b), "two redos bring your notes back next to theirs");
  }
}

// D3 for deletes, and D4: a clip's placement is undone whole or not at all.
void testDeletesAndPlacement() {
  {
    Trio t(107, "deleteedit");
    const ObjectId L = t.lead();
    t.net.disconnect(&t.a, &t.b);
    t.a.doc.removeChannel(L);
    run(t.net, t.all(), t.clock, 0.5);
    t.b.doc.renameChannel(L, "Sam's lead");
    run(t.net, t.all(), t.clock, 1.0);
    t.net.connect(&t.a, &t.b);
    t.sync();
    t.a.doc.undo();
    t.sync();
    const Channel* c = t.b.doc.song().channel(L);
    expect(c && c->name == "Sam's lead" && same(t.a, t.b), "undo of a delete brings it back with the collaborator's rename made meanwhile");
  }
  {
    Trio t(134, "deleteddelete");
    const ObjectId pat = t.a.doc.song().patterns[0].id;
    const ObjectId cl = t.a.doc.addClip(pat, 0, 0);
    t.sync();
    t.a.doc.removeClip(cl);
    t.sync();
    t.a.doc.undo();  // back
    t.sync();
    t.b.doc.removeClip(cl);  // Sam deletes it again
    t.sync();
    t.a.doc.redo();  // redo of Alex's delete: already gone
    t.a.doc.undo();  // undo of Alex's delete: Sam's delete stays
    t.sync();
    expect(!clipOf(t.b, cl) && same(t.a, t.b), "undo of your delete leaves an object a collaborator deleted since");
  }
  {
    Trio t(135, "placement");
    const ObjectId pat = t.a.doc.song().patterns[0].id;
    const ObjectId cl = t.a.doc.addClip(pat, 0, 0);
    t.sync();
    t.a.doc.moveClip(cl, 2, 96 * 4);  // track and start
    t.sync();
    t.b.doc.moveClip(cl, 2, 96 * 6);  // Sam slides it along the same track
    t.sync();
    t.a.doc.undo();
    t.sync();
    const Clip* c = clipOf(t.b, cl);
    expect(c && c->track == 2 && c->start == 96 * 6, "D4: a clip never lands half moved (the whole placement stays as Sam left it)");
  }
}

// C2: an edit that merges is closed by a collaborator's edit of the same thing.
void testMergeAcrossPeer() {
  Trio t(108, "merge");
  const ObjectId L = t.lead();
  t.a.doc.setParam(channelParam(L, ChannelParam::Volume), 0.2, true);
  t.sync();
  setVol(t.b, L, 0.9);
  t.sync();
  t.a.doc.setParam(channelParam(L, ChannelParam::Volume), 0.3, true);  // no gesture end in between
  t.sync();
  t.a.doc.undo();
  t.sync();
  expect(near(vol(t.b, L), 0.9), "your later edit is a step of its own when a collaborator edited in between");
  t.a.doc.undo();
  t.sync();
  expect(near(vol(t.b, L), 0.9), "and your first edit stays overwritten by theirs");
}

// Gestures and drags.
void testGestures() {
  {
    Trio t(113, "gesture");
    const ObjectId L = t.lead(), K = t.kick();
    t.a.doc.beginPointerGesture();
    t.a.s->setGesture(true);
    for (int i = 1; i <= 10; ++i) {
      t.a.doc.setParam(channelParam(L, ChannelParam::Volume), 0.3 + i * 0.01, true);
      t.a.doc.setParam(channelParam(L, ChannelParam::Pan), i * 0.05, true);
      run(t.net, t.all(), t.clock, 0.016);
    }
    t.a.doc.endPointerGesture();
    t.a.s->setGesture(false);
    t.sync();
    setVol(t.b, K, 0.33);
    t.sync();
    t.a.doc.undo();
    t.sync();
    expect(near(vol(t.b, L), 0.78) && near(pan(t.b, L), 0) && near(vol(t.b, K), 0.33), "one gesture, one undo; the collaborator's later edit stays");
    expect(!t.a.doc.history().canUndo(), "the gesture was a single step (and the history started when sharing did)");
  }
  {
    Trio t(109, "peerdrag");
    const ObjectId L = t.lead();
    setVol(t.a, L, 0.2);
    t.sync();
    for (int i = 1; i <= 30; ++i) {
      t.b.s->setGesture(true);
      t.b.doc.setParam(channelParam(L, ChannelParam::Volume), 0.3 + i * 0.01, true);
      if (i == 10) t.a.doc.undo();
      run(t.net, t.all(), t.clock, 0.016);
    }
    t.b.doc.endGesture();
    t.b.s->setGesture(false);
    t.sync();
    expect(near(vol(t.a, L), 0.6) && near(vol(t.b, L), 0.6), "a collaborator's drag wins over an undo made during it");
  }
  {
    Trio t(116, "sameframe");
    const ObjectId L = t.lead();
    setVol(t.a, L, 0.2);
    t.a.doc.renameChannel(L, "X");
    setPan(t.a, L, 0.3);
    t.a.doc.undo();
    t.a.doc.undo();
    t.sync();
    const Channel* c = t.b.doc.song().channel(L);
    expect(c && near(c->gain, 0.2) && c->name == "Lead" && near(c->pan, 0) && same(t.a, t.b), "edits and undos within one frame");
  }
}

// Three peers: A first, then the others; and everyone in reverse order of the edits.
void testThreePeers() {
  auto rounds = [](Trio& t) {
    const ObjectId L = t.lead(), K = t.kick();
    std::vector<Peer*> order;
    for (int round = 0; round < 3; ++round) {
      setVol(t.a, L, 0.1 + round * 0.1);
      t.sync();
      order.push_back(&t.a);
      setPan(t.b, L, -0.1 - round * 0.1);
      t.sync();
      order.push_back(&t.b);
      t.c.doc.renameChannel(L, "C" + std::to_string(round));
      t.sync();
      order.push_back(&t.c);
      setVol(t.a, K, 0.2 + round * 0.1);
      t.sync();
      order.push_back(&t.a);
      setVol(t.b, K, 0.25 + round * 0.1);
      t.sync();
      order.push_back(&t.b);
    }
    return order;
  };
  {
    Trio t(110, "three", true);
    const ObjectId L = t.lead(), K = t.kick();
    rounds(t);
    for (int i = 0; i < 6; ++i) t.a.doc.undo();
    t.sync();
    expect(near(vol(t.a, L), 0.78) && near(vol(t.a, K), 0.45), "three peers: Alex undoes all of his: his Lead volume is back, Sam's Kick volume stays");
    for (int i = 0; i < 6; ++i) t.b.doc.undo();
    for (int i = 0; i < 3; ++i) t.c.doc.undo();
    t.sync();
    const Channel* c = t.a.doc.song().channel(L);
    expect(c && near(c->pan, 0) && c->name == "Lead" && same(t.a, t.b) && same(t.a, t.c), "then Sam and Kim undo all of theirs: pan and name back");
  }
  {
    Trio t(140, "reverse", true);
    const std::string start = songText(t.a);
    const auto order = rounds(t);
    const std::string end = songText(t.a);
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
      (*it)->doc.undo();
      t.sync();
    }
    expect(songText(t.a) == start && same(t.a, t.b) && same(t.a, t.c), "everyone undoing in reverse order of the edits gives back the start");
    for (Peer* p : order) {
      p->doc.redo();
      t.sync();
    }
    expect(songText(t.a) == end && same(t.a, t.c), "and redoing in order gives back the end");
  }
}

// Offline edits and reconnecting.
void testReconnect() {
  Trio t(111, "reconnect");
  const ObjectId L = t.lead();
  setVol(t.a, L, 0.2);
  t.sync();
  t.net.disconnect(&t.a, &t.b);
  setPan(t.a, L, 0.4);
  run(t.net, t.all(), t.clock, 1.0);
  setPan(t.b, L, -0.4);  // later: wins the merge
  run(t.net, t.all(), t.clock, 1.0);
  t.net.connect(&t.a, &t.b);
  t.sync();
  t.a.doc.undo();  // the offline pan lost the merge: nothing of it to take back
  t.sync();
  expect(near(pan(t.a, L), -0.4) && near(vol(t.a, L), 0.2), "undo of an offline edit that lost the merge changes nothing else");
  t.a.doc.undo();
  t.sync();
  expect(near(vol(t.b, L), 0.78) && same(t.a, t.b), "the next undo takes back the edit made before going offline");
}

// Redo kept and cleared.
void testRedoList() {
  Trio t(114, "redolist");
  const ObjectId L = t.lead(), K = t.kick();
  setVol(t.a, L, 0.2);
  t.sync();
  t.a.doc.undo();
  t.sync();
  t.b.doc.setParam(channelParam(K, ChannelParam::Volume), 0.5, false);
  t.b.doc.undo();
  t.b.doc.redo();
  t.sync();
  expect(t.a.doc.history().canRedo(), "a collaborator's edits, undos and redos keep your redo");
  t.a.doc.redo();
  t.sync();
  expect(near(vol(t.b, L), 0.2), "the redo still applies");
  t.a.doc.undo();
  setPan(t.a, K, 0.5);
  t.sync();
  expect(!t.a.doc.history().canRedo(), "your own new edit clears your redo");
}

// C5: settings that stay on this computer (solo, arm ...) undo in a collaborative project.
void testLocalOnly() {
  Trio t(122, "local");
  const ObjectId mx = t.a.doc.song().mixer[1].id;
  t.a.doc.editMixerTrack(mx, "solo", [](MixerTrack& m) { m.solo = true; });
  t.sync();
  t.a.doc.undo();
  t.sync();
  expect(!t.a.doc.song().mixerTrack(mx)->solo, "undo of a solo works in a collaborative project");
  t.a.doc.redo();
  t.sync();
  expect(t.a.doc.song().mixerTrack(mx)->solo && !t.b.doc.song().mixerTrack(mx)->solo, "redo solos again, on this computer only");
  t.a.doc.editMixerTrack(mx, "solo and volume", [](MixerTrack& m) {
    m.solo = false;
    m.armed = true;
    m.volume = 0.3f;
  });
  t.sync();
  t.a.doc.undo();
  t.sync();
  const MixerTrack* m = t.a.doc.song().mixerTrack(mx);
  expect(m->solo && !m->armed && near(m->volume, 0.8) && near(t.b.doc.song().mixerTrack(mx)->volume, 0.8),
         "a step with a shared and a local part undoes both");
  const ObjectId pat = t.a.doc.song().patterns[0].id;
  const ObjectId cl = t.a.doc.addClip(pat, 0, 0);
  t.sync();
  t.a.doc.editClip(cl, "launch", [](Clip& c) { c.launched = true; });
  t.a.doc.editPlaylistTrack(0, "fold", [](PlaylistTrack& tr) { tr.folded = true; });
  t.sync();
  t.a.doc.undo();
  t.a.doc.undo();
  t.sync();
  expect(!clipOf(t.a, cl)->launched && !t.a.doc.song().tracks[0].folded, "a clip's launch and a track's fold undo too");
}

// A step's own command is never run on the merged song: the objects it names may be gone. (A
// step that also changed this computer's settings once replayed its command on a copy of the
// song; a clip a collaborator had removed since crashed the undo.)
void testLocalOnRemovedObject() {
  Trio t(124, "localgone");
  const ObjectId pat = t.a.doc.song().patterns[0].id;
  const ObjectId mx = t.a.doc.song().mixer[1].id;
  const ObjectId cl = t.a.doc.addClip(pat, 0, 0);
  const ObjectId cl2 = t.a.doc.addClip(pat, 1, 0);
  t.sync();
  // one step: the clip launched (stays here) and moved (shared)
  t.a.doc.editClip(cl, "launch and move", [](Clip& c) {
    c.launched = true;
    c.start = 384;
  });
  t.sync();
  t.b.doc.removeClip(cl);
  t.sync();
  t.a.doc.undo();
  t.sync();
  expect(!clipOf(t.a, cl) && !clipOf(t.b, cl) && t.a.doc.song().playlist.size() == t.b.doc.song().playlist.size(),
         "undo of a step with a local part on a clip a collaborator removed does nothing to it (and does not crash)");
  t.a.doc.redo();
  t.sync();
  expect(!clipOf(t.a, cl) && clipOf(t.a, cl2), "its redo leaves the removed clip removed");
  // a collaborator's new channel is not a change of this computer's settings: the next step of
  // yours has no local part, and its undo touches only what it did
  t.b.doc.addChannel("New", "gl.kick");
  t.sync();
  t.a.doc.moveClip(cl2, 2, 96);
  t.sync();
  {
    const size_t pos = t.a.doc.history().position();
    const auto* st = pos ? dynamic_cast<const CollabStep*>(t.a.doc.stepNote(pos - 1, NoteSlot::Collab)) : nullptr;
    expect(st && st->local.empty(), "objects a collaborator adds do not count as your settings changing");
  }
  t.b.doc.removeClip(cl2);
  t.sync();
  t.a.doc.undo();
  t.sync();
  expect(!clipOf(t.a, cl2) && sharedSongDigest(t.a.doc.song()) == sharedSongDigest(t.b.doc.song()), "undo of a move of a clip removed since keeps the projects equal");
  // a delete of yours, undone, then deleted again by a collaborator: the redo finds nothing to
  // remove (the old replay ran the step's own "delete clip" on a song without the clip; a
  // collaborator's channel arriving just before marked the step as having a local part)
  {
    const ObjectId cl3 = t.a.doc.addClip(pat, 3, 0);
    t.sync();
    t.b.doc.addChannel("Another", "gl.kick");
    t.sync();
    t.a.doc.removeClip(cl3);
    t.sync();
    t.a.doc.undo();
    t.sync();
    const bool back = clipOf(t.a, cl3) && clipOf(t.b, cl3);
    t.b.doc.removeClip(cl3);
    t.sync();
    t.a.doc.redo();
    t.sync();
    expect(back && !clipOf(t.a, cl3) && sharedSongDigest(t.a.doc.song()) == sharedSongDigest(t.b.doc.song()),
           "redo of your delete after a collaborator deleted it again is safe and stays converged");
    // and the same for a channel and a pattern
    const ObjectId ch = t.a.doc.addChannel("Gone", "gl.hat");
    const ObjectId pt = t.a.doc.addPattern("Gone");
    t.sync();
    t.b.doc.addChannel("Third", "gl.kick");
    t.sync();
    t.a.doc.removeChannel(ch);
    t.a.doc.removePattern(pt);
    t.sync();
    t.a.doc.undo();
    t.a.doc.undo();
    t.sync();
    const bool both = t.b.doc.song().channel(ch) && t.b.doc.song().pattern(pt);
    t.b.doc.removeChannel(ch);
    t.b.doc.removePattern(pt);
    t.sync();
    t.a.doc.redo();
    t.a.doc.redo();
    t.sync();
    expect(both && !t.a.doc.song().channel(ch) && !t.a.doc.song().pattern(pt) &&
               sharedSongDigest(t.a.doc.song()) == sharedSongDigest(t.b.doc.song()),
           "redo of deleting a channel and a pattern a collaborator deleted again is safe");
  }
  // and a step that only changes this computer's settings still undoes and redoes here
  t.a.doc.editMixerTrack(mx, "solo", [](MixerTrack& m) { m.solo = true; });
  t.sync();
  t.a.doc.undo();
  t.a.doc.redo();
  t.sync();
  expect(t.a.doc.song().mixerTrack(mx)->solo && !t.b.doc.song().mixerTrack(mx)->solo, "solo still undoes and redoes here only");
}

// The fuzz that found it: random edits, removals and undos by three people, many seeds. Every
// undo and redo must be safe whatever the others removed in between.
void testUndoFuzz() {
  const char* env = std::getenv("GRIDLINE_UNDO_FUZZ_SEEDS");
  const int seeds = env ? std::max(1, std::atoi(env)) : 6;
  bool ok = true;
  for (int sd = 0; sd < seeds && ok; ++sd) {
    Trio t(static_cast<uint32_t>(900 + sd), "undofuzz");
    std::mt19937 r(static_cast<uint32_t>(sd * 31 + 5));
    Peer* ps[2] = {&t.a, &t.b};
    for (int step = 0; step < 300; ++step) {
      Peer& p = *ps[r() % 2];
      Document& d = p.doc;
      const Song& s = d.song();
      const ObjectId clip = s.playlist.empty() ? kNoId : s.playlist[r() % s.playlist.size()].id;
      const ObjectId mx = s.mixer.size() > 1 ? s.mixer[1 + r() % (s.mixer.size() - 1)].id : kNoId;
      const ObjectId pat = s.patterns.empty() ? kNoId : s.patterns[0].id;
      switch (r() % 10) {
        case 0: if (pat) d.addClip(pat, static_cast<int>(r() % 4), static_cast<Tick>(r() % 16) * 96); break;
        case 1: if (clip) d.editClip(clip, "launch", [&r](Clip& c) { c.launched = !c.launched; c.start = static_cast<Tick>(r() % 16) * 96; }); break;
        case 2: if (clip) d.removeClip(clip); break;
        case 3: if (mx) d.editMixerTrack(mx, "solo", [&r](MixerTrack& m) { m.solo = !m.solo; m.volume = (r() % 100) / 100.0f; }); break;
        case 4: if (clip) d.moveClip(clip, static_cast<int>(r() % 4), static_cast<Tick>(r() % 16) * 96); break;
        case 5: d.addChannel("C", "gl.kick"); break;
        case 6: case 7: d.undo(); break;
        case 8: d.redo(); break;
        case 9: d.editPlaylistTrack(static_cast<int>(r() % 3), "fold", [](PlaylistTrack& tr) { tr.folded = !tr.folded; }); break;
      }
      if (r() % 3 == 0) t.sync();
    }
    t.sync();
    ok = sharedSongDigest(t.a.doc.song()) == sharedSongDigest(t.b.doc.song());  // solo, launch, fold stay per computer
  }
  expect(ok, "random edits, removals, local settings, undos and redos of two people stay safe and converge");
}

// C6, C7, C8: the records last as long as the steps; the history starts when sharing does.
void testLimits() {
  {
    Trio t(123, "levels");
    t.a.doc.setMaxUndoLevels(400);
    const ObjectId L = t.lead();
    for (int i = 0; i < 300; ++i) {
      setPan(t.a, L, (i % 2 ? 0.1 : -0.1) * (1 + i % 5));
      t.a.doc.renameChannel(L, "N" + std::to_string(i));
      if (i % 25 == 0) t.sync();
    }
    t.sync();
    for (int i = 0; i < 600; ++i) t.a.doc.undo();
    t.sync();
    expect(t.b.doc.song().channel(L)->name == "N99" && t.a.doc.history().position() == 0, "with 400 levels, all 400 kept steps undo");
  }
  {
    Trio t(124, "cap");
    t.a.doc.setMaxUndoLevels(400);
    const ObjectId L = t.lead();
    const ObjectId pat = t.a.doc.song().patterns[0].id;
    t.a.doc.addNote(pat, L, Note(0, 12, 30, 100));
    t.sync();
    for (int i = 1; i <= 300; ++i) {
      t.a.doc.addNote(pat, L, Note(i * 24, 12, 40 + i % 40, 100));
      if (i % 20 == 0) t.sync();
    }
    t.sync();
    for (int i = 0; i < 300; ++i) t.a.doc.undo();
    t.sync();
    const Pattern* p = t.b.doc.song().pattern(pat);
    expect(p->notes.count(L) && p->notes.at(L).size() == 1, "300 note adds above the old 256 record cap all undo");
  }
  {
    Trio t(125, "share");
    expect(!t.a.doc.history().canUndo() && t.a.doc.history().size() == 0, "D8: the history starts fresh when a project is shared");
    expect(!t.b.doc.history().canUndo(), "and a joiner's history starts when the project arrives");
  }
  {
    // a joiner who edits before the project arrived: those edits never reached anyone
    Trio t(126, "early");
    Peer& c = t.c;
    c.label = "Kim";
    std::string err;
    c.s = Session::join(c.doc, config(c.folder, c.id, c.label, &t.clock), ticketOf(*t.a.s), &err);
    c.doc.addChannel("Too early", "gl.kick");
    t.a.s->admitMember(memberOf(c));
    t.net.add(&c);
    t.net.connect(&t.a, &c);
    t.sync();
    expect(c.s->ready() && !c.doc.history().canUndo() && same(t.a, c), "C8: a joiner's edits from before the project arrived are not in their history");
  }
}

// D5b: skipping steps with nothing left, when turned on.
void testSkipSetting() {
  Trio t(127, "skip");
  const ObjectId L = t.lead();
  t.a.s->setSkipEmptyUndo(true);
  t.a.doc.renameChannel(L, "Mine");
  t.sync();
  setVol(t.a, L, 0.2);
  t.sync();
  setVol(t.b, L, 0.9);
  t.sync();
  t.a.doc.undo();
  t.sync();
  expect(t.b.doc.song().channel(L)->name == "Lead" && near(vol(t.b, L), 0.9), "with skipping on, one press goes on to your step that still changes something");
  expect(has(t.lastNotice(), "Skipped 1"), "and says what it skipped");
}

// D9: your own history survives closing and reopening a collaborative project.
void testPersistence() {
  Trio t(128, "persist");
  const ObjectId L = t.lead();
  setVol(t.a, L, 0.2);
  t.sync();
  t.a.doc.renameChannel(L, "Before close");
  t.sync();
  t.a.doc.undo();  // one step in the redo list
  t.sync();
  const std::string folder = t.a.folder;
  t.net.disconnect(&t.a, &t.b);
  t.a.s.reset();
  Peer a2;
  a2.label = "Alex";
  a2.id = t.a.id;
  a2.folder = folder;
  std::string err;
  a2.s = Session::open(a2.doc, config(folder, a2.id, "Alex", &t.clock), &err);
  t.a.s.reset();
  expect(a2.s && a2.doc.history().size() == 2 && a2.doc.history().position() == 1 && a2.doc.history().canRedo(),
         "D9: the history (and the redo list) come back after reopening");
  if (!a2.s) return;
  t.net.add(&a2);
  t.net.connect(&a2, &t.b);
  settle(t.net, {&a2, &t.b}, t.clock);
  a2.doc.redo();
  settle(t.net, {&a2, &t.b}, t.clock);
  expect(t.b.doc.song().channel(L)->name == "Before close", "redo after reopening reaches the collaborator");
  a2.doc.undo();
  a2.doc.undo();
  settle(t.net, {&a2, &t.b}, t.clock);
  expect(t.b.doc.song().channel(L)->name == "Lead" && near(vol(t.b, L), 0.78) && songText(a2) == songText(t.b), "and so do two undos");
  a2.s.reset();
}

// C8: steps made while previewing a side of a conflict are not kept.
void testPreviewEdits() {
  Trio t(129, "preview");
  const ObjectId L = t.lead();
  t.net.disconnect(&t.a, &t.b);
  t.a.doc.renameChannel(L, "Lead by Alex");
  run(t.net, t.all(), t.clock, 0.05);
  t.clock.ms += 60000;
  t.b.doc.renameChannel(L, "Lead by Sam");
  run(t.net, t.all(), t.clock, 0.2);
  t.net.connect(&t.a, &t.b);
  t.sync();
  const ConflictObject* chan = nullptr;
  for (const ConflictObject* c : t.a.s->conflicts().open()) chan = c;
  if (!chan) {
    expect(false, "the offline renames make a conflict to preview");
    return;
  }
  const size_t before = t.a.doc.history().size();
  t.a.s->preview(chan->object, t.a.s->site());
  t.a.doc.renameChannel(t.kick(), "Edited on the preview");
  t.a.s->endPreview();
  t.sync();
  expect(t.a.doc.history().size() == before && t.b.doc.song().channels[0].name != "Edited on the preview",
         "an edit made on a preview is not kept in the history");
  expect(!t.a.doc.undo() || t.a.doc.history().size() <= before, "undo after the preview works on your real steps");
}

// Q-19 (seed 216): Sam sets a channel's steps, Alex clears them (the row goes), Sam sets them again (a new row);
// undoing in reverse order (Sam, Alex, Sam) gives back the start: Alex's undo brings back the row Alex cleared, not
// Sam's later one, and Sam's first undo then takes it away whole (no empty row left).
void testUndoRowMadeAgain() {
  Trio t(216, "rowagain", true);
  const ObjectId pat = t.a.doc.song().patterns[0].id, L = t.lead();
  const std::string start = songText(t.a);
  auto row = [&](Peer& p) {
    const Pattern* q = p.doc.song().pattern(pat);
    std::string r = "-";
    if (q && q->steps.count(L)) {
      r.clear();
      for (uint8_t v : q->steps.at(L)) r += v ? "x" : ".";
    }
    return r;
  };
  t.b.doc.setStep(pat, L, 2, 100);
  t.sync();
  const std::string sams = row(t.a);
  t.a.doc.setStep(pat, L, 2, 0);  // the row is all zero: it goes
  t.sync();
  t.b.doc.setStep(pat, L, 0, 100);  // a new row
  t.sync();
  expect(row(t.a) != "-" && row(t.a) != sams, "the row made again differs from the one cleared");
  t.b.doc.undo();
  t.sync();
  expect(row(t.a) == "-" && row(t.c) == "-", "Sam's undo takes the new row away");
  t.a.doc.undo();
  t.sync();
  expect(row(t.a) == sams && row(t.b) == sams && row(t.c) == sams, ("Alex's undo brings back the row Alex cleared (" + row(t.a) + " / " + row(t.b) + " / " + row(t.c) + ")").c_str());
  t.b.doc.undo();
  t.sync();
  expect(songText(t.a) == start && songText(t.b) == start && songText(t.c) == start, ("undo in reverse order gives back the start (" + row(t.a) + ")").c_str());
}

// Random edits by three peers, then everyone undoes in reverse order: always the start again.
void testRandomReverse(uint32_t seed) {
  Trio t(seed, "random" + std::to_string(seed), true);
  std::mt19937 r(seed);
  const std::string start = songText(t.a);
  const ObjectId pat = t.a.doc.song().patterns[0].id;
  std::vector<Peer*> order;
  std::vector<ObjectId> clips;
  for (int i = 0; i < 40; ++i) {
    Peer* p = t.all()[r() % 3];
    const ObjectId ch = p->doc.song().channels[r() % p->doc.song().channels.size()].id;
    const uint64_t before = p->doc.pushCount();
    switch (r() % 7) {
      case 0: setVol(*p, ch, (r() % 100) / 100.0); break;
      case 1: setPan(*p, ch, (static_cast<int>(r() % 200) - 100) / 100.0); break;
      case 2: p->doc.renameChannel(ch, "N" + std::to_string(r() % 50)); break;
      case 3: p->doc.addNote(pat, ch, Note(static_cast<Tick>(r() % 16) * 24, 24, 48 + static_cast<int>(r() % 24), 100)); break;
      case 4: clips.push_back(p->doc.addClip(pat, static_cast<int>(r() % 4), static_cast<Tick>(r() % 16) * 96)); break;
      case 5:
        if (!clips.empty()) p->doc.moveClip(clips[r() % clips.size()], static_cast<int>(r() % 4), static_cast<Tick>(r() % 16) * 96);
        break;
      case 6: p->doc.setStep(pat, ch, static_cast<int>(r() % 16), r() % 2 ? 100 : 0); break;
    }
    if (p->doc.pushCount() != before) order.push_back(p);
    t.sync();
  }
  const std::string end = songText(t.a);
  for (auto it = order.rbegin(); it != order.rend(); ++it) {
    (*it)->doc.undo();
    t.sync();
  }
  char name[160];
  std::snprintf(name, sizeof name, "random edits by 3 peers (seed %u, %zu steps): undo in reverse order gives back the start", seed, order.size());
  expect(songText(t.a) == start && same(t.a, t.b) && same(t.a, t.c), name);
  const size_t told = t.notices.size();
  for (Peer* p : order) {
    p->doc.redo();
    t.sync();
  }
  std::snprintf(name, sizeof name, "random edits by 3 peers (seed %u): redo in order gives back the end", seed);
  const std::string now = songText(t.a);
  expect(now == end && same(t.a, t.b) && same(t.a, t.c), name);
  if (now != end) {  // where it differs, for the log
    size_t i = 0;
    while (i < now.size() && i < end.size() && now[i] == end[i]) ++i;
    const size_t from = i > 160 ? i - 160 : 0;
    std::printf("    # expected ...%s\n    # got      ...%s\n", end.substr(from, 320).c_str(), now.substr(from, 320).c_str());
    for (size_t k = told; k < t.notices.size(); ++k) std::printf("    # told: %s\n", t.notices[k].c_str());
  }
}

// Random edits, undos and redos with concurrency and partitions: every peer converges, and an
// undo never takes back a value someone else wrote after it.
void testRandomMixed(uint32_t seed) {
  Trio t(seed, "mixed" + std::to_string(seed), true);
  t.net.dupChance = 0.05;
  std::mt19937 r(seed);
  const ObjectId L = t.lead(), K = t.kick();
  bool neverClobbered = true;
  std::map<SiteId, std::set<std::string>> wrote;  // field=value each peer has written
  auto fieldPath = [](ObjectId c, const char* f) { return Path{"song", "channels", "#" + std::to_string(c), f}; };
  for (int i = 0; i < 200; ++i) {
    Peer* p = t.all()[r() % 3];
    const ObjectId ch = r() % 2 ? L : K;
    const char* edited = nullptr;
    switch (r() % 6) {
      case 0: setVol(*p, ch, (r() % 100) / 100.0), edited = "gain"; break;
      case 1: setPan(*p, ch, (static_cast<int>(r() % 200) - 100) / 100.0), edited = "pan"; break;
      case 2: p->doc.renameChannel(ch, "N" + std::to_string(r() % 50)), edited = "name"; break;
      case 3:
      case 4: {
        // a settled undo only changes values whose newest writer is the person undoing
        t.sync();
        struct Field {
          Path path;
          SiteId writer;
          std::string value;
        };
        std::vector<Field> fields;
        for (ObjectId c : {L, K})
          for (const char* f : {"gain", "pan", "name"}) {
            Path path = {"song", "channels", "#" + std::to_string(c), f};
            const Node* n = p->s->replica().find(path);
            fields.push_back({path, n ? n->valS.site : 0, jsonCompact(p->s->replica().materialize(path))});
          }
        p->doc.undo();
        t.sync();
        for (const auto& f : fields)
          if (jsonCompact(p->s->replica().materialize(f.path)) != f.value && f.writer != p->s->site() &&
              !wrote[p->s->site()].count(joinPath(f.path) + "=" + f.value)) {  // (theirs, unless they put yours back)
            std::printf("    # seed %u step %d: %s undid %s=%s written by someone else\n", seed, i, p->label.c_str(), f.path[3].c_str(),
                        f.value.c_str());
            neverClobbered = false;
          }
        break;
      }
      case 5: p->doc.redo(); break;
    }
    if (edited) {
      p->s->flushLocal();
      const Path fp = fieldPath(ch, edited);
      wrote[p->s->site()].insert(joinPath(fp) + "=" + jsonCompact(p->s->replica().materialize(fp)));
    }
    run(t.net, t.all(), t.clock, (r() % 10) * 0.005);
    if (r() % 40 == 0) {
      Peer* x = t.all()[r() % 3];
      Peer* y = t.all()[r() % 3];
      if (x != y) {
        if (t.net.linked(x->s->site(), y->s->site())) t.net.disconnect(x, y);
        else t.net.connect(x, y);
      }
    }
  }
  t.net.connect(&t.a, &t.b);
  t.net.connect(&t.a, &t.c);
  t.net.connect(&t.b, &t.c);
  t.sync();
  char name[160];
  std::snprintf(name, sizeof name, "200 random edits, undos and redos by 3 peers with partitions converge (seed %u)", seed);
  expect(same(t.a, t.b) && same(t.a, t.c) && neverClobbered, name);
}

// c080-clips-rdel: a right-drag delete sweep is one undo group held open over several frames; the
// session sends each delete as it happens (a flush while the group is open), and the step the
// group makes at the end still takes every one of them back, for everyone.
void testOpenGroupAcrossFlushes() {
  Trio t(111, "opengroup");
  const ObjectId pat = t.a.doc.song().patterns[0].id;
  const ObjectId c1 = t.a.doc.addClip(pat, 0, 0), c2 = t.a.doc.addClip(pat, 1, 0), c3 = t.a.doc.addClip(pat, 2, 0);
  t.sync();
  const size_t pos0 = t.a.doc.history().position();
  t.a.doc.beginGroup("delete clips");
  t.a.doc.removeClip(c1);
  t.sync();  // the first delete reaches Sam while the group is open
  const bool sentEarly = !clipOf(t.b, c1) && clipOf(t.b, c2);
  t.a.doc.removeClip(c2);
  t.sync();
  t.a.doc.endGroup();
  t.sync();
  expect(sentEarly, "open group: a delete reaches the collaborator before the group ends");
  expect(!clipOf(t.b, c1) && !clipOf(t.b, c2) && clipOf(t.b, c3) && t.a.doc.history().position() == pos0 + 1,
         "open group: both deletes reached Sam, one step in Alex's history");
  t.a.doc.undo();
  t.sync();
  expect(clipOf(t.a, c1) && clipOf(t.a, c2) && clipOf(t.b, c1) && clipOf(t.b, c2) && same(t.a, t.b),
         "open group: one undo brings back every clip the group deleted, for everyone");
  t.a.doc.redo();
  t.sync();
  expect(!clipOf(t.b, c1) && !clipOf(t.b, c2) && clipOf(t.b, c3) && same(t.a, t.b), "open group: redo deletes them again");
  // A group that ends empty files nothing on a later step.
  t.a.doc.beginGroup("nothing");
  t.a.doc.endGroup();
  setVol(t.a, t.lead(), 0.25);
  t.sync();
  t.a.doc.undo();
  t.sync();
  expect(!clipOf(t.b, c1) && !clipOf(t.b, c2) && same(t.a, t.b), "open group: a later step's undo leaves the swept clips deleted");
}

// K-688: a Junction is one value in the shared project. Undo and redo of what one person did in it take back that
// alone, and leave what the other did elsewhere in the same Junction.
namespace pm = packs::modulation;

pm::JGraph graphOf(const Peer& p, ObjectId ch) { return pm::junctionOf(p.doc.song().channel(ch)->plugin); }
void editGraph(Peer& p, ObjectId ch, const char* label, uint64_t mergeKey, const std::function<void(pm::JGraph&)>& fn) {
  PluginState st = p.doc.song().channel(ch)->plugin;
  pm::JGraph g = pm::junctionOf(st);
  fn(g);
  st.data = pm::serializeJunction(g);
  p.doc.editChannel(ch, label, [&](Channel& c) { c.plugin = st; }, mergeKey);
}
pm::JNode moduleOf(uint32_t id, const char* type, float v, const std::string& data = {}) {
  pm::JNode n;
  n.id = id;
  n.plugin.type = type;
  n.plugin.params = {v, 0.25f, 0.75f};
  n.plugin.data = data;
  n.x = static_cast<float>(id) * 10;
  return n;
}
pm::JLink cableOf(uint32_t src, uint32_t dst) {
  pm::JLink l;
  l.src = src;
  l.dst = dst;
  return l;
}

struct Rack : Trio {  // both have a Junction with an installed plugin (16) and a built-in effect (17)
  ObjectId ch = kNoId;
  size_t steps = 0;
  Rack(uint32_t seed, const std::string& name) : Trio(seed, name) {
    ch = lead();
    a.doc.editChannel(ch, "junction", [&](Channel& c) {
      c.plugin = PluginState{};
      c.plugin.type = "gl.patcher";
      pm::JGraph g;
      g.nodes = {moduleOf(16, "clap:k688.test", 0.5f, "clap1:old"), moduleOf(17, "gl.filter", 0.5f)};
      g.links = {cableOf(16, 17), cableOf(17, pm::kJOutputs)};
      g.next = 18;
      c.plugin.data = pm::serializeJunction(g);
    });
    sync();
    steps = a.doc.history().position();
    notices.clear();
  }
  void set(Peer& p, uint32_t node, size_t k, float v, uint64_t mergeKey = 0) {
    editGraph(p, ch, "plugin parameters", mergeKey, [&](pm::JGraph& g) { g.node(node)->plugin.params[k] = v; });
  }
  void state(Peer& p, const char* data) {
    editGraph(p, ch, "plugin state", 0, [&](pm::JGraph& g) { g.node(16)->plugin.data = data; });
  }
  void undo(Peer& p) { p.doc.undo(), sync(); }
  void redo(Peer& p) { p.doc.redo(), sync(); }
  bool is(uint32_t node, size_t k, double v) const {
    for (const Peer* p : {&a, &b}) {
      const pm::JGraph g = graphOf(*p, ch);
      if (!g.node(node) || !near(g.node(node)->plugin.params[k], v)) return false;
    }
    return true;
  }
  bool stateIs(const char* d) const { return graphOf(a, ch).node(16)->plugin.data == d && graphOf(b, ch).node(16)->plugin.data == d; }
};

void testJunctionUndo() {
  {
    Rack t(401, "jstate");
    t.set(t.a, 16, 0, 1.0f);
    t.sync();
    t.state(t.b, "clap1:new");  // Sam has the plugin's window open: that computer reads the state that followed
    t.sync();
    t.undo(t.a);
    expect(t.is(16, 0, 0.5), "a value turned in an installed plugin in a Junction is undone for both, whoever read the plugin's state since");
    expect(t.stateIs("clap1:new"), "the state read since stays");
    expect(t.notices.empty(), "nothing to tell: the whole step was undone");
    t.redo(t.a);
    expect(t.is(16, 0, 1.0) && t.stateIs("clap1:new"), "redo brings the value back for both");
    t.undo(t.a);
    expect(t.is(16, 0, 0.5) && same(t.a, t.b), "and undo takes it back again; both have the same project");
  }
  {
    Rack t(402, "jother");
    t.set(t.a, 16, 0, 1.0f);
    t.sync();
    t.set(t.b, 17, 1, 0.9f);
    t.set(t.b, 16, 2, 0.1f);
    editGraph(t.b, t.ch, "move", 0, [](pm::JGraph& g) { g.node(16)->x = 333; });
    t.sync();
    t.undo(t.a);
    expect(t.is(16, 0, 0.5), "undo works after the other person changed something else in the same Junction");
    expect(t.is(17, 1, 0.9) && t.is(16, 2, 0.1) && near(graphOf(t.a, t.ch).node(16)->x, 333), "and their changes survive it");
    t.redo(t.a);
    expect(t.is(16, 0, 1.0) && t.is(17, 1, 0.9) && t.is(16, 2, 0.1), "and the redo");
    t.undo(t.b), t.undo(t.b), t.undo(t.b);
    expect(t.is(16, 0, 1.0) && t.is(17, 1, 0.25) && t.is(16, 2, 0.75), "the other person undoes their own changes, not yours");
    expect(t.notices.empty() && same(t.a, t.b), "nothing to tell, and both have the same project");
  }
  {
    Rack t(403, "jsame");
    t.set(t.a, 16, 0, 1.0f);
    t.sync();
    t.set(t.b, 16, 0, 0.8f);
    t.sync();
    t.undo(t.a);
    expect(t.is(16, 0, 0.8), "a later change of the same value stays theirs");
    expect(has(t.lastNotice(), "Sam"), "and you are told who changed it");
  }
  {
    Rack t(404, "jpartly");
    editGraph(t.a, t.ch, "two values", 0, [](pm::JGraph& g) { g.node(16)->plugin.params[0] = 1, g.node(17)->plugin.params[0] = 1; });
    t.sync();
    t.set(t.b, 17, 0, 0.8f);
    t.sync();
    t.undo(t.a);
    expect(t.is(16, 0, 0.5) && t.is(17, 0, 0.8), "a step with two values: yours goes back, the one they changed since stays");
    expect(has(t.lastNotice(), "except") && has(t.lastNotice(), "Sam"), "and you are told");
  }
  {  // one long gesture, the other computer writing in between
    Rack t(405, "jlong");
    for (float v : {0.6f, 0.7f, 0.8f}) {
      t.set(t.a, 16, 0, v, 77);
      t.sync();
      t.state(t.b, ("clap1:" + std::to_string(v)).c_str());
      t.set(t.b, 17, 1, v);
      t.sync();
    }
    expect(t.a.doc.history().position() == t.steps + 1, "a gesture stays one step while the other works elsewhere in the Junction");
    t.undo(t.a);
    expect(t.is(16, 0, 0.5) && t.is(17, 1, 0.8), "its undo goes back to where the gesture began, their value stays");
  }
  {  // modules and cables
    Rack t(406, "jmodule");
    const auto add = [&](Peer& p) {
      editGraph(p, t.ch, "add module", 0, [](pm::JGraph& g) {
        g.nodes.push_back(moduleOf(18, "gl.delay", 0.3f));
        g.links = {cableOf(16, 17), cableOf(17, 18), cableOf(18, pm::kJOutputs)};
        g.next = 19;
      });
      t.sync();
    };
    add(t.a);
    t.set(t.b, 17, 0, 0.9f);
    t.sync();
    t.undo(t.a);
    const pm::JGraph g = graphOf(t.b, t.ch);
    expect(!g.node(18) && g.links == std::vector<pm::JLink>{cableOf(16, 17), cableOf(17, pm::kJOutputs)} && t.is(17, 0, 0.9),
           "undo of an added module takes it and its cables away, puts the old cable back and keeps their value");
    t.redo(t.a);
    expect(t.is(18, 0, 0.3) && graphOf(t.b, t.ch).links.size() == 3 && t.is(17, 0, 0.9), "redo brings module and cables back");
    t.set(t.b, 18, 0, 0.6f);
    t.sync();
    t.undo(t.a);
    expect(t.is(18, 0, 0.6), "a module they have changed since stays");
    expect(has(t.lastNotice(), "Sam") && same(t.a, t.b), "and you are told; both have the same project");
  }
  {  // the same plugin outside a Junction: its values and its state are values of their own there
    Trio t(408, "joutside");
    const ObjectId ch = t.lead();
    t.a.doc.editChannel(ch, "plugin", [&](Channel& c) { c.plugin = moduleOf(16, "clap:k688.test", 0.5f, "clap1:old").plugin; });
    t.sync();
    const auto is = [&](float v, const char* d) {
      for (const Peer* p : {&t.a, &t.b})
        if (const PluginState& s = p->doc.song().channel(ch)->plugin; !near(s.params[0], v) || s.data != d) return false;
      return true;
    };
    t.a.doc.editChannel(ch, "plugin parameters", [](Channel& c) { c.plugin.params[0] = 1.0f; });
    t.sync();
    t.b.doc.editChannel(ch, "plugin state", [](Channel& c) { c.plugin.data = "clap1:new", c.plugin.params[1] = 0.9f; });
    t.sync();
    t.a.doc.undo(), t.sync();
    const bool undone = is(0.5f, "clap1:new");
    t.a.doc.redo(), t.sync();
    expect(undone && is(1.0f, "clap1:new") && near(t.a.doc.song().channel(ch)->plugin.params[1], 0.9), "outside a Junction undo and redo of a plugin's value work as they did");
  }
  {  // the Junction is gone
    Rack t(407, "jgone");
    t.set(t.a, 16, 0, 1.0f);
    t.sync();
    t.b.doc.setChannelPlugin(t.ch, "gl.sampler");
    t.sync();
    t.undo(t.a);
    expect(t.a.doc.song().channel(t.ch)->plugin.type == "gl.sampler" && same(t.a, t.b), "undo in a Junction the other replaced leaves the new instrument");
  }
}

// Random graphs: a change made in the state it started from gives its result, and strict changes that met nothing
// of someone else's can be taken back to exactly what was there.
void testJunctionCarryFuzz() {
  std::mt19937 rng(688);
  const auto r = [&](int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
  const auto change = [&](pm::JGraph g) {
    for (int k = 1 + r(3); k > 0; --k) {
      const int what = r(7);
      if (what == 0 || g.nodes.empty()) {
        g.nodes.insert(g.nodes.begin() + r(static_cast<int>(g.nodes.size()) + 1), moduleOf(g.next, r(2) ? "gl.delay" : "clap:x", 0.1f * static_cast<float>(r(10))));
        ++g.next;
        continue;
      }
      pm::JNode& n = g.nodes[static_cast<size_t>(r(static_cast<int>(g.nodes.size())))];
      if (what <= 2) n.plugin.params[static_cast<size_t>(r(3))] = 0.1f * static_cast<float>(r(10));
      else if (what == 3) n.plugin.data = "s" + std::to_string(r(5));
      else if (what == 4) n.y = static_cast<float>(r(300));
      else if (what == 5) {
        const pm::JLink l = cableOf(n.id, r(2) ? pm::kJOutputs : g.nodes[static_cast<size_t>(r(static_cast<int>(g.nodes.size())))].id);
        auto it = std::find(g.links.begin(), g.links.end(), l);
        if (it == g.links.end()) g.links.push_back(l);
        else g.links.erase(it);
      } else {
        const uint32_t id = n.id;
        g.links.erase(std::remove_if(g.links.begin(), g.links.end(), [&](const pm::JLink& l) { return l.src == id || l.dst == id; }), g.links.end());
        g.nodes.erase(g.nodes.begin() + (&n - g.nodes.data()));
      }
    }
    return g;
  };
  int same = 0, alone = 0;  // several changes made at once in a later state, as one after the other
  for (int i = 0; i < 4000; ++i) {
    pm::JGraph a;
    for (int k = 0; k < 4; ++k) a = change(a);
    std::string one = pm::serializeJunction(change(a)), all = one;
    std::vector<pm::JChange> list(3);
    std::vector<const pm::JChange*> at;
    bool ok = true;
    pm::JGraph from = a;
    for (pm::JChange& c : list) {
      pm::JGraph to = change(from);
      if (r(2)) {  // (values and states of the modules alone, as a plugin's read-back)
        to = from;
        for (pm::JNode& n : to.nodes)
          if (r(3) == 0) n.plugin.data = "s" + std::to_string(r(5)), n.plugin.params[0] = 0.1f * static_cast<float>(r(10));
      }
      const std::string A = pm::serializeJunction(from), B = pm::serializeJunction(to);
      ok = ok && pm::junctionChange(A, B, c);
      alone += c.from.nodes.size() < from.nodes.size();
      at.push_back(&c);
      pm::JCarry n;
      ok = ok && pm::junctionCarry(A, B, one, true, one, n);
      if (r(3)) from = to;
    }
    same += ok && pm::junctionCarryAll(at, all) && all == one;
  }
  expect(same == 4000 && alone > 1000, "changes read once and made together give what they give one by one");
  int whole = 0, back = 0, bad = 0;
  constexpr int kRuns = 4000;
  for (int i = 0; i < kRuns; ++i) {
    pm::JGraph a;
    for (int k = 0; k < 3; ++k) a = change(a);
    const pm::JGraph b = change(a), c = change(b);
    const std::string A = pm::serializeJunction(a), B = pm::serializeJunction(b), C = pm::serializeJunction(c);
    std::string x, y;
    pm::JCarry n;
    whole += pm::junctionCarry(A, B, A, true, x, n) && x == B && n.left == 0;
    if (!pm::junctionCarry(B, A, C, true, x, n)) ++bad;
    pm::JGraph g;
    if (!pm::parseJunction(x, g) || pm::serializeJunction(g) != x || g.next < c.next) ++bad;  // valid, no cable to a module that is gone
    back += pm::junctionCarry(x, C, x, true, y, n) && y == C && n.left == 0;  // redo gives back what the undo took
  }
  expect(whole == kRuns && back == kRuns, "a change made in the state it started from gives exactly its result");
  expect(bad == 0, "every result is a valid graph");
}

// Two people in one Junction, each on modules of their own, in any order, undo and redo included: each one's part is
// at every moment as if they had worked alone.
void testJunctionTogether() {
  int bad = 0;
  std::string where;
  for (uint32_t seed = 410; seed < 420; ++seed) {
    Rack t(seed, "jtogether" + std::to_string(seed));
    std::mt19937 rng(seed);
    struct Own {
      Peer* p;
      uint32_t node;                        // the module they turn
      std::vector<std::vector<float>> at;   // its values, and an extra module's (or none), after each of their steps
      size_t pos = 0;
      uint32_t extra = 0;
    } own[2] = {{&t.a, 16, {{0.5f, -1}}}, {&t.b, 17, {{0.5f, -1}}}};
    for (int i = 0; i < 40; ++i) {
      Own& o = own[rng() % 2];
      const unsigned what = rng() % 10;
      if (what < 3 && o.pos > 0) {
        t.undo(*o.p);
        --o.pos;
      } else if (what < 5 && o.pos + 1 < o.at.size()) {
        t.redo(*o.p);
        ++o.pos;
      } else {
        std::vector<float> now = o.at[o.pos];
        const float v = static_cast<float>(rng() % 1000) / 1000.0f;
        if (what == 9) {
          const uint32_t id = 40 + o.node;
          now[1] = now[1] < 0 ? v : -1;
          editGraph(*o.p, t.ch, "module", 0, [&](pm::JGraph& g) {
            if (now[1] >= 0) {
              g.nodes.push_back(moduleOf(id, "gl.delay", v));
              g.links.push_back(cableOf(o.node, id));
              g.next = std::max(g.next, id + 1);
              return;
            }
            g.links.erase(std::remove(g.links.begin(), g.links.end(), cableOf(o.node, id)), g.links.end());
            g.nodes.erase(g.nodes.begin() + (g.node(id) - g.nodes.data()));
          });
        } else {
          now[0] = v;
          t.set(*o.p, o.node, 0, v);
        }
        t.sync();
        o.at.resize(o.pos + 1);
        o.at.push_back(now);
        ++o.pos;
      }
      for (const Own& w : own)
        for (const Peer* p : {&t.a, &t.b}) {
          const pm::JGraph g = graphOf(*p, t.ch);
          const pm::JNode* x = g.node(40 + w.node);
          const std::vector<float>& want = w.at[w.pos];
          const bool cable = std::find(g.links.begin(), g.links.end(), cableOf(w.node, 40 + w.node)) != g.links.end();
          if (near(g.node(w.node)->plugin.params[0], want[0]) && (x != nullptr) == (want[1] >= 0) && cable == (x != nullptr) &&
              (!x || near(x->plugin.params[0], want[1])))
            continue;
          if (!bad++) where = " (seed " + std::to_string(seed) + ", step " + std::to_string(i) + ")";
        }
    }
    if (!same(t.a, t.b)) ++bad;
  }
  expect(bad == 0, ("two people in one Junction, each on their own modules: each one's undo and redo work as if alone" + where).c_str());
}

// What they removed or put back themselves is not brought back by a redo; also after closing and opening the project.
void testJunctionRedoKeepsTheirs() {
  Rack t(421, "jredo");
  t.set(t.a, 16, 0, 1.0f);
  t.sync();
  t.set(t.b, 16, 0, 0.5f);
  t.sync();
  t.undo(t.a), t.redo(t.a);
  expect(t.is(16, 0, 0.5), "a value they set back themselves stays through undo and redo");
  editGraph(t.a, t.ch, "two values", 0, [](pm::JGraph& g) { g.node(16)->plugin.params[1] = 1, g.node(17)->plugin.params[1] = 1; });
  t.sync();
  t.set(t.b, 17, 1, 0.25f);
  t.sync();
  t.undo(t.a);
  expect(t.is(16, 1, 0.25) && t.is(17, 1, 0.25), "undo takes back what is left of the step");
  t.redo(t.a);
  expect(t.is(16, 1, 1) && t.is(17, 1, 0.25), "and redo gives back that alone");
  t.undo(t.a);
  t.a.s.reset();
  std::string err;
  Peer again;
  again.s = Session::open(again.doc, config(t.a.folder, t.a.id, t.a.label, &t.clock), &err);
  expect(again.s != nullptr, "the project opens again");
  if (!again.s) return;
  again.doc.redo();
  const pm::JGraph g = graphOf(again, t.ch);
  expect(near(g.node(16)->plugin.params[1], 1) && near(g.node(17)->plugin.params[1], 0.25), "the same after closing the project and opening it again");
}

// The other person took away what the step was about: nothing comes back in half, and the project still loads.
bool wholeAndLoads(Rack& t) {
  if (!same(t.a, t.b)) return false;
  for (const Peer* p : {&t.a, &t.b}) {
    const PluginState& st = p->doc.song().channel(t.ch)->plugin;
    if (st.type == "gl.patcher" && pm::serializeJunction(pm::junctionOf(st)) != st.data) return false;  // (reading drops a cable without its module)
    const std::string file = p->folder + "/check.gridline.json";
    Song back;
    if (!saveProject(file, p->doc.song()) || !loadProject(file, back) || !back.channel(t.ch) || !(back.channel(t.ch)->plugin == st)) return false;
  }
  return true;
}

void testJunctionTakenAway() {
  const auto remove = [](pm::JGraph& g, uint32_t id) {
    g.links.erase(std::remove_if(g.links.begin(), g.links.end(), [&](const pm::JLink& l) { return l.src == id || l.dst == id; }), g.links.end());
    g.nodes.erase(g.nodes.begin() + (g.node(id) - g.nodes.data()));
  };
  {
    Rack t(431, "jgonemodule");
    t.set(t.a, 17, 0, 1.0f);
    t.sync();
    editGraph(t.b, t.ch, "delete module", 0, [&](pm::JGraph& g) { remove(g, 17); });
    t.sync();
    const std::string left = t.a.doc.song().channel(t.ch)->plugin.data;
    t.undo(t.a);
    expect(t.a.doc.song().channel(t.ch)->plugin.data == left && wholeAndLoads(t), "undo of a value in a module they removed changes nothing");
    expect(has(t.lastNotice(), "Nothing left to undo") && has(t.lastNotice(), "Sam"), "and you are told");
    t.redo(t.a);
    expect(t.a.doc.song().channel(t.ch)->plugin.data == left && wholeAndLoads(t), "nor does the redo");
    t.undo(t.b);
    expect(t.is(17, 0, 1.0) && graphOf(t.a, t.ch).links.size() == 2 && wholeAndLoads(t), "their own undo brings the module back with your value and its cables");
  }
  {
    Rack t(432, "jgonecable");
    const auto gain = [&](Peer& p, float v) {
      editGraph(p, t.ch, "cable level", 0, [&](pm::JGraph& g) { std::find_if(g.links.begin(), g.links.end(), [](const pm::JLink& l) { return l.src == 16; })->gain = v; });
      t.sync();
    };
    gain(t.a, 0.25f);
    editGraph(t.b, t.ch, "delete cable", 0, [](pm::JGraph& g) { g.links.erase(g.links.begin()); });
    t.sync();
    t.undo(t.a);
    expect(graphOf(t.b, t.ch).links == std::vector<pm::JLink>{cableOf(17, pm::kJOutputs)} && wholeAndLoads(t), "undo of a cable's level they removed does not bring the cable back");
    expect(has(t.lastNotice(), "Sam"), "and you are told");
    t.redo(t.a);
    expect(graphOf(t.b, t.ch).links.size() == 1 && wholeAndLoads(t), "nor does the redo");
  }
  {  // you removed one module, they the one at the other end of its cable
    Rack t(433, "jgoneend");
    editGraph(t.a, t.ch, "delete module", 0, [&](pm::JGraph& g) { remove(g, 16); });
    t.sync();
    editGraph(t.b, t.ch, "delete module", 0, [&](pm::JGraph& g) { remove(g, 17); });
    t.sync();
    t.undo(t.a);
    const pm::JGraph g = graphOf(t.b, t.ch);
    expect(g.nodes.size() == 1 && g.node(16) && g.links.empty() && wholeAndLoads(t), "a module comes back without the cable to one they removed");
    expect(has(t.lastNotice(), "except") && has(t.lastNotice(), "Sam"), "and you are told");
    t.redo(t.a);
    expect(graphOf(t.b, t.ch).nodes.empty() && wholeAndLoads(t), "and redo takes it away again");
  }
  {  // the module your step added
    Rack t(434, "jgoneadded");
    editGraph(t.a, t.ch, "add module", 0, [](pm::JGraph& g) {
      g.nodes.push_back(moduleOf(18, "gl.delay", 0.3f));
      g.links = {cableOf(16, 17), cableOf(17, 18), cableOf(18, pm::kJOutputs)};
      g.next = 19;
    });
    t.sync();
    editGraph(t.b, t.ch, "delete module", 0, [&](pm::JGraph& g) { remove(g, 18); });
    t.sync();
    t.undo(t.a);
    expect(!graphOf(t.b, t.ch).node(18) && graphOf(t.b, t.ch).links.size() == 2 && wholeAndLoads(t), "undo of adding a module they removed since puts the old cable back");
    t.redo(t.a);
    expect(!graphOf(t.b, t.ch).node(18) && wholeAndLoads(t), "and redo does not bring their removed module back");
  }
}

// An assistant's edit or a script in the middle of a gesture in the Junction, on either computer.
bool assistant(Peer& p, const std::string& args) {
  script::SimpleProjectHost host{p.doc};
  mcp::Environment env{p.doc, host};
  mcp::Session m{env};
  m.handle(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"t","version":"1"}}})");
  m.handle(R"({"jsonrpc":"2.0","method":"notifications/initialized"})");
  const std::string r = m.handle(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"edit_channel","arguments":)" + args + "}}");
  const bool ok = has(r, "\"isError\":false");
  if (!ok) std::printf("# %s\n", r.c_str());
  return ok;
}
bool script(Peer& p, const std::string& code) {
  script::SimpleProjectHost host{p.doc};
  script::Vm vm;
  script::openProjectApi(vm, host);
  const script::ProjectRunResult r = script::runProject(vm, host, code, "test", "script: test");
  if (!r.ok) std::printf("# %s\n", r.error.c_str());
  return r.ok && r.changed;
}

void testJunctionMidStep() {
  for (const bool byScript : {false, true}) {
    const std::string who = byScript ? "a script" : "an assistant's edit";
    const auto volume = [&](Peer& p) { return byScript ? script(p, "project.channels.setVolume(2, 0.3)") : assistant(p, R"({"channel":2,"volume":0.3})"); };
    const auto replace = [&](Peer& p) { return byScript ? script(p, "project.channels.setPlugin(2, 'gl.sampler')") : assistant(p, R"({"channel":2,"plugin":"gl.sampler"})"); };
    {
      Rack t(byScript ? 441 : 442, "jmidown");
      const double v0 = vol(t.a, t.ch);
      t.set(t.a, 16, 0, 0.6f, 77);
      const bool done = volume(t.a);
      t.sync();
      const double v1 = vol(t.b, t.ch);
      t.set(t.a, 16, 0, 0.8f, 77);
      t.sync();
      t.undo(t.a);
      const bool first = t.is(16, 0, 0.6) && near(vol(t.b, t.ch), v1);
      t.undo(t.a);
      const bool second = t.is(16, 0, 0.6) && near(vol(t.b, t.ch), v0);
      t.undo(t.a);
      expect(done && !near(v0, v1) && first && second && t.is(16, 0, 0.5) && wholeAndLoads(t), (who + " of yours in the middle of your gesture: three steps, each undone whole").c_str());
      t.redo(t.a), t.redo(t.a), t.redo(t.a);
      expect(t.is(16, 0, 0.8) && near(vol(t.b, t.ch), v1) && wholeAndLoads(t), "and redone");
    }
    {
      Rack t(byScript ? 443 : 444, "jmidtheirs");
      t.set(t.a, 16, 0, 0.6f, 77);
      t.sync();
      const bool done = volume(t.b);
      t.sync();
      const double v1 = vol(t.a, t.ch);
      t.set(t.a, 16, 0, 0.8f, 77);
      t.sync();
      t.undo(t.a);
      expect(done && t.a.doc.history().position() == t.steps && t.is(16, 0, 0.5) && near(vol(t.a, t.ch), v1) && wholeAndLoads(t),
             (who + " of theirs in the middle of your gesture: one step, its undo leaves their change").c_str());
    }
    {
      Rack t(byScript ? 445 : 446, "jmidgone");
      t.set(t.a, 16, 0, 0.6f, 77);
      t.sync();
      const bool done = replace(t.b);
      t.sync();
      t.undo(t.a);
      const PluginState& now = t.a.doc.song().channel(t.ch)->plugin;
      expect(done && now.type == "gl.sampler" && now.data.empty() && wholeAndLoads(t), (who + " of theirs replaces the Junction in the middle of your gesture: your undo leaves the new instrument whole").c_str());
      t.redo(t.a);
      expect(t.b.doc.song().channel(t.ch)->plugin.type == "gl.sampler" && t.b.doc.song().channel(t.ch)->plugin.data.empty() && wholeAndLoads(t), "and so does your redo");
      t.undo(t.b);
      expect(t.is(16, 0, 0.6) && graphOf(t.a, t.ch).links.size() == 2 && wholeAndLoads(t), "their undo brings the Junction back as it was");
    }
  }
}

// After an undo or redo the computer it was made on reads an installed plugin's state and writes it into the project
// without a step of its own (HostedUi takeOver): the steps go on as if it had always been so.
void testStateFollows() {
  const auto follow = [](Rack& t, uint32_t node, const char* data) {
    t.a.doc.patchSong([&](Song& s) {
      PluginState st;
      const pm::JGraph g = graphOf(t.a, t.ch);
      if (const pm::JNode* n = g.node(node)) st = n->plugin, st.data = data;
      pm::junctionSetNodeState(s.channel(t.ch)->plugin, node, st);
    });
    t.sync();
  };
  const auto there = [](Rack& t, uint32_t id) { return (graphOf(t.a, t.ch).node(id) ? 1 : 0) + (graphOf(t.b, t.ch).node(id) ? 1 : 0); };
  const auto addTo = [](Rack& t, uint32_t id) {
    editGraph(t.a, t.ch, "add module", 0, [&](pm::JGraph& g) {
      g.nodes.push_back(moduleOf(id, "clap:k688.test", 0.5f));
      g.links.push_back(cableOf(id, pm::kJOutputs));
      g.next = id + 1;
    });
    t.sync();
  };
  {  // a state that comes from the other computer: the plugin there takes the song's values, none are read back as its own
    Rack t(450, "jstatearrives");
    addTo(t, 18);
    (void)takeRemotePluginData("clap1:fromalex");
    follow(t, 18, "clap1:fromalex");
    expect(takeRemotePluginData("clap1:fromalex"), "a state that arrives for a plugin in a Junction is known as the other computer's");
  }
  {  // the work of one write does not grow with the history, and a step it reached late has it all the same
    uint64_t parses[2] = {};
    bool ok = true;
    for (const int steps : {10, 90}) {
      Rack t(static_cast<uint32_t>(steps) + 480, "jfollowlong" + std::to_string(steps));
      addTo(t, 18);
      for (int i = 0; i < steps; ++i) t.set(t.a, 16, 1, 0.005f * static_cast<float>(i)), t.sync();
      t.undo(t.a);
      t.a.doc.patchSong([&](Song& s) {
        PluginState st = graphOf(t.a, t.ch).node(18)->plugin;
        st.data = "clap1:late";
        pm::junctionSetNodeState(s.channel(t.ch)->plugin, 18, st);
      });
      const uint64_t before = pm::junctionParses();
      t.a.s->frame(t.net.now);  // Alex's computer alone: it writes the state
      parses[steps > 10] = pm::junctionParses() - before;
      t.sync();
      for (int i = 0; i < steps; ++i) t.undo(t.a);
      ok = ok && there(t, 18) == 0 && t.notices.empty();
      t.redo(t.a);
      ok = ok && there(t, 18) == 2 && graphOf(t.b, t.ch).node(18)->plugin.data == "clap1:late" && same(t.a, t.b);
    }
    expect(parses[0] == parses[1] && parses[0] < 8, ("a state read after an undo costs the same with 10 and with 90 steps in the Junction (" + std::to_string(parses[0]) + " and " + std::to_string(parses[1]) + " reads)").c_str());
    expect(ok, "and the undo of the oldest of them has it, and so does the redo");
  }
  // Closed, or gone without being closed, with such writes noted: opened again from the folder.
  const auto historyOf = [](const std::string& folder) {
    for (const auto& e : std::filesystem::recursive_directory_iterator(folder))
      if (e.path().filename().string().rfind("history-", 0) == 0) return e.path().string();
    return std::string();
  };
  const auto opens = [&](Rack& t, const std::string& folder, bool followed) {
    std::string err;
    Peer again;
    again.s = Session::open(again.doc, config(folder, t.a.id, t.a.label, &t.clock), &err);
    if (!again.s || again.doc.history().size() != t.steps + 2 || again.doc.history().position() != t.steps + 1) return false;
    again.doc.undo();
    if (!followed) return graphOf(again, t.ch).node(18) != nullptr;
    if (graphOf(again, t.ch).node(18)) return false;
    again.doc.redo();
    const pm::JGraph g = graphOf(again, t.ch);
    return g.node(18) && g.node(18)->plugin.data == "clap1:two";
  };
  enum class Way { Closed, Full, Gone, Older, Bad };
  for (const Way way : {Way::Closed, Way::Full, Way::Gone, Way::Older, Way::Bad}) {
    const size_t room = std::exchange(Session::followMaxBytes, way == Way::Full ? size_t{0} : Session::followMaxBytes);
    Rack t(440 + static_cast<uint32_t>(way), "jfollowopen" + std::to_string(static_cast<int>(way)));
    addTo(t, 18);
    t.set(t.a, 16, 1, 0.9f), t.sync();
    t.undo(t.a);
    follow(t, 18, "clap1:one");
    follow(t, 18, "clap1:two");
    Session::followMaxBytes = room;
    if (way == Way::Gone) {  // saved (as every few seconds), then the computer went down
      t.a.s->saveNow();
      const std::string copy = t.a.folder + "_gone";
      std::filesystem::remove_all(copy);
      std::filesystem::copy(t.a.folder, copy, std::filesystem::copy_options::recursive);
      expect(opens(t, copy, true), "and when Gridline went down after saving instead of closing");
      continue;
    }
    t.a.s.reset();
    if (way == Way::Closed) expect(opens(t, t.a.folder, true), "a state read after an undo is followed also after closing the project and opening it again");
    if (way == Way::Full) expect(opens(t, t.a.folder, true), "the same when there is no room to keep such writes");
    if (way == Way::Closed || way == Way::Full) continue;
    const std::string file = historyOf(t.a.folder);
    std::string text;
    Json h;
    bool ok = collab::readFileText(file, text) && jsonParse(text, h) && h.find("follows") && h.object["follows"].array.size() == 2;
    const auto with = [&](const std::function<void(Json&)>& change) {
      Json x = h;
      change(x);
      const std::string folder = t.a.folder + "_x";
      std::filesystem::remove_all(folder);
      std::filesystem::copy(t.a.folder, folder, std::filesystem::copy_options::recursive);
      std::ofstream(historyOf(folder), std::ios::binary) << jsonStringify(x, 0);
      return opens(t, folder, false);
    };
    if (way == Way::Older) {  // (0.7.9 and the first 0.8.0 builds: no such field; they leave it out when they save)
      ok = ok && with([](Json& x) {
        x.object.erase("follows");
        for (Json& s : x.object["steps"].array) s.object.erase("fol");
      });
      expect(ok, "a history saved by an older version opens as it was");
      continue;
    }
    const auto note = [](Json& x, size_t i) -> Json& { return x.object["follows"].array[i]; };
    int bad = 0;
    for (const std::function<void(Json&)>& change : std::vector<std::function<void(Json&)>>{
             [&](Json& x) { x.object["follows"] = Json::makeString("?"); },
             [&](Json& x) { note(x, 1) = Json::makeNumber(3); },
             [&](Json& x) { note(x, 1).object.erase("t"); },
             [&](Json& x) { note(x, 1).object.erase("f"); },
             [&](Json& x) { note(x, 1).object["t"] = Json::makeNumber(1); },
             [&](Json& x) { note(x, 1).object["k"] = Json::makeString(""); },
             [&](Json& x) { note(x, 1).object["s"] = Json::makeNumber(1e300); },
             [&](Json& x) { note(x, 0).object["f"] = Json::makeNumber(1), note(x, 0).object["t"] = Json::makeNumber(2); },
             [&](Json& x) { note(x, 1).object["s"] = Json::makeNumber(-4); },
             [&](Json& x) { std::swap(note(x, 0).object["s"], note(x, 1).object["s"]); },
             [&](Json& x) {
               for (Json& s : x.object["steps"].array) s.object["fol"] = Json::makeNumber(1e300);
               x.object["follows"] = Json::makeArray();
             }})
      bad += with(change) ? 0 : 1;
    Session::followMaxBytes = 16;  // (larger than this computer keeps)
    bad += with([](Json&) {}) ? 0 : 1;
    Session::followMaxBytes = room;
    expect(ok && bad == 0, ("a damaged or oversized note in the history is left out, the project and its steps open (" + std::to_string(bad) + " did not)").c_str());
  }
  {  // steps that are gone, and those that come after
    Rack t(446, "jfollowgone");
    addTo(t, 18);
    t.set(t.a, 16, 1, 0.9f), t.sync();
    t.undo(t.a);
    follow(t, 18, "clap1:one");
    follow(t, 18, "clap1:two");
    const size_t noted = t.a.s->followsHeld();
    t.set(t.a, 16, 2, 0.6f), t.sync();  // a new edit: the redo part is thrown away
    t.a.s->saveNow();
    const size_t stay = t.a.s->followsHeld();
    editGraph(t.a, t.ch, "delete module", 0, [](pm::JGraph& g) {
      g.links.erase(std::remove_if(g.links.begin(), g.links.end(), [](const pm::JLink& l) { return l.src == 18 || l.dst == 18; }), g.links.end());
      g.nodes.erase(std::find_if(g.nodes.begin(), g.nodes.end(), [](const pm::JNode& n) { return n.id == 18; }));
    });
    t.sync();
    t.undo(t.a);
    bool ok = there(t, 18) == 2 && graphOf(t.b, t.ch).node(18)->plugin.data == "clap1:two";
    t.undo(t.a), t.undo(t.a);
    ok = ok && there(t, 18) == 0 && t.notices.empty();
    t.redo(t.a);
    ok = ok && there(t, 18) == 2 && graphOf(t.b, t.ch).node(18)->plugin.data == "clap1:two" && same(t.a, t.b);
    expect(ok, "a new edit after the undo, and the plugin deleted: undo and redo bring the newest state");
    t.a.doc.clearHistory();
    t.set(t.a, 16, 2, 0.7f), t.sync();
    t.a.s->saveNow();
    expect(noted == 2 && stay == 2 && t.a.s->followsHeld() == 0, "nothing is kept for steps that are gone");
    follow(t, 18, "clap1:three");
    t.a.doc.editChannel(t.kick(), "other", [](Channel& c) { c.plugin = moduleOf(1, "clap:k688.test", 0.5f, "clap1:k").plugin; });
    t.sync();
    t.a.doc.clearHistory();
    t.set(t.a, 16, 2, 0.8f), t.sync();
    t.a.doc.patchSong([&](Song& s) { s.channel(t.kick())->plugin.data = "clap1:k2"; });
    t.sync();
    expect(t.a.s->followsHeld() == 0, "nor for a plugin that no step has changed");
  }
  {  // the connection is lost meanwhile, and the Junction copied
    Rack t(447, "jfollowoffline");
    addTo(t, 18);
    t.net.disconnect(&t.a, &t.b);
    t.undo(t.a), t.redo(t.a);
    follow(t, 18, "clap1:one");
    const PluginState copied = t.a.doc.song().channel(t.ch)->plugin;
    t.a.doc.editChannel(t.kick(), "paste", [&](Channel& c) { c.plugin = copied; });
    t.sync();
    t.set(t.b, 17, 1, 0.33f), t.sync();
    t.net.connect(&t.a, &t.b);
    t.sync();
    const auto copyHas = [&] { return graphOf(t.b, t.kick()).node(18) && graphOf(t.b, t.kick()).node(18)->plugin.data == "clap1:one"; };
    bool ok = there(t, 18) == 2 && copyHas();
    t.undo(t.a);
    ok = ok && there(t, 18) == 2 && t.b.doc.song().channel(t.kick())->plugin.type == "gl.kick";
    t.redo(t.a);
    ok = ok && copyHas();
    t.undo(t.a), t.undo(t.a);
    expect(ok && same(t.a, t.b), "the connection lost in between and a copy of the Junction: the copy has the state, the undo is right for both");
  }
  for (const bool busy : {false, true}) {  // (busy: the other person turns a value of the other plugin in between)
    Rack t(busy ? 452 : 451, busy ? "jfollowbusy" : "jfollow");
    const auto theirs = [&](float v) {
      if (busy) t.set(t.b, 16, 1, v), t.sync();
    };
    for (const uint32_t id : {18u, 19u}) {
      addTo(t, id);
      theirs(0.1f * static_cast<float>(id - 17));
    }
    bool ok = there(t, 18) == 2 && there(t, 19) == 2;
    for (int round = 0; round < 3; ++round) {
      const std::string read = "clap1:read" + std::to_string(round);
      t.undo(t.a);
      theirs(0.3f + 0.1f * static_cast<float>(round));
      ok = ok && there(t, 19) == 0 && there(t, 18) == 2;
      follow(t, 18, (read + "u").c_str());
      t.undo(t.a);
      ok = ok && there(t, 19) == 0 && there(t, 18) == 0;
      t.redo(t.a);
      follow(t, 18, (read + "r").c_str());
      ok = ok && there(t, 18) == 2 && there(t, 19) == 0;
      t.redo(t.a);
      follow(t, 19, read.c_str());
      ok = ok && there(t, 18) == 2 && there(t, 19) == 2;
    }
    expect(ok && t.notices.empty() && wholeAndLoads(t),
           busy ? "and also while the other person turns a value in the same Junction" : "installed plugins added to a Junction: undo and redo take them away and bring them back each time, whatever state is read after it");
    t.state(t.b, "clap1:theirs");
    editGraph(t.b, t.ch, "plugin parameters", 0, [](pm::JGraph& g) { g.node(19)->plugin.params[0] = 0.9f; });
    t.sync();
    t.undo(t.a);
    expect(there(t, 19) == 2 && has(t.lastNotice(), "Sam"), "a plugin the other person did change stays, and you are told");
  }
  // What the other person changed in the module stays theirs, whether the state is read before or after it.
  struct Theirs {
    const char* what;
    void (*change)(pm::JNode&);
  };
  const Theirs changes[] = {{"a value", [](pm::JNode& n) { n.plugin.params[1] = 0.6f; }},
                            {"its state", [](pm::JNode& n) { n.plugin.data = "clap1:theirs"; }},
                            {"its bypass", [](pm::JNode& n) { n.mode = pm::JMode::Bypass; }},
                            {"its name", [](pm::JNode& n) { n.name = "Lead"; }}};
  uint32_t seed = 460;
  for (const Theirs& c : changes)
    for (const bool readAfter : {false, true}) {
      Rack t(seed++, "jfollowtheirs");
      addTo(t, 18);
      t.undo(t.a), t.redo(t.a);
      if (!readAfter) follow(t, 18, "clap1:read");
      editGraph(t.b, t.ch, "theirs", 0, [&](pm::JGraph& g) { c.change(*g.node(18)); });
      t.sync();
      if (readAfter) follow(t, 18, "clap1:read");
      const pm::JNode before = *graphOf(t.a, t.ch).node(18);
      t.undo(t.a);
      const pm::JGraph ga = graphOf(t.a, t.ch), gb = graphOf(t.b, t.ch);
      expect(ga.node(18) && gb.node(18) && *ga.node(18) == before && *gb.node(18) == before && has(t.lastNotice(), "Sam") && wholeAndLoads(t),
             (std::string("a plugin you added in which the other person changed ") + c.what + " stays, as it is" + (readAfter ? ", also when its state is read here after that" : "")).c_str());
    }
  {  // removed and replaced instead of added
    Rack t(480, "jfollowremove");
    editGraph(t.a, t.ch, "remove module", 0, [](pm::JGraph& g) { pm::jRemoveNode(g, 16); });
    t.sync();
    bool ok = there(t, 16) == 0;
    for (int round = 0; round < 3; ++round) {
      t.undo(t.a);
      follow(t, 16, ("clap1:back" + std::to_string(round)).c_str());
      ok = ok && there(t, 16) == 2 && t.is(16, 0, 0.5) && t.is(16, 1, 0.25) && graphOf(t.a, t.ch).links.size() == 2;
      t.redo(t.a);
      ok = ok && there(t, 16) == 0;
    }
    expect(ok && t.notices.empty() && wholeAndLoads(t), "an installed plugin taken out of a Junction: undo and redo, several times");
  }
  {
    Rack t(481, "jfollowreplace");
    editGraph(t.a, t.ch, "replace", 0, [](pm::JGraph& g) { g.node(16)->plugin = moduleOf(16, "clap:k688.other", 0.7f).plugin; });
    t.sync(), t.notices.clear();
    const auto type = [&](const char* want, double v) {
      const pm::JGraph ga = graphOf(t.a, t.ch), gb = graphOf(t.b, t.ch);
      return ga.node(16)->plugin.type == want && gb.node(16)->plugin.type == want && t.is(16, 0, v);
    };
    bool ok = type("clap:k688.other", 0.7);
    for (int round = 0; round < 3; ++round) {
      const std::string n = std::to_string(round);
      follow(t, 16, ("clap1:new" + n).c_str());
      t.undo(t.a);
      follow(t, 16, ("clap1:old" + n).c_str());
      ok = ok && type("clap:k688.test", 0.5);
      t.redo(t.a);
      ok = ok && type("clap:k688.other", 0.7);
    }
    expect(ok && t.notices.empty() && wholeAndLoads(t), "an installed plugin replaced in a Junction: undo and redo, several times");
  }
  {  // the write itself: no step, redo stays, the saved song stays saved
    Rack t(482, "jfollowquiet");
    addTo(t, 18);
    addTo(t, 19);
    t.undo(t.a), t.undo(t.a), t.redo(t.a);
    t.a.doc.markSaved();
    const size_t at = t.a.doc.history().position(), all = t.a.doc.history().size();
    follow(t, 18, "clap1:read");
    expect(t.a.doc.history().position() == at && t.a.doc.history().size() == all && t.a.doc.history().canRedo() && !t.a.doc.modified(),
           "a state read after a redo adds no step, keeps the redo and leaves the saved song saved");
    const pm::JNode* first = nullptr;
    const pm::JGraph g = graphOf(t.b, t.ch);
    first = g.node(18);
    expect(first && first->plugin.data == "clap1:read" && near(first->plugin.params[0], 0.5) && near(first->plugin.params[2], 0.75), "and it reaches the other person, with the module's settings");
  }
  // an installed plugin outside a Junction: a channel's instrument, a mixer slot
  for (const bool mixer : {false, true}) {
    Rack t(mixer ? 484 : 483, mixer ? "jfollowslot" : "jfollowplain");
    const ObjectId track = t.a.doc.song().mixer.back().id;
    const auto plug = [&](Song& s) -> PluginState& { return mixer ? s.mixerTrack(track)->slots[0].plugin : s.channel(t.ch)->plugin; };
    const auto edit = [&](const char* label, const std::function<void(PluginState&)>& fn) {
      if (mixer) t.a.doc.editMixerTrack(track, label, [&](MixerTrack& m) {
        if (m.slots.empty()) m.slots.emplace_back();
        fn(m.slots[0].plugin);
      });
      else t.a.doc.editChannel(t.ch, label, [&](Channel& c) { fn(c.plugin); });
      t.sync();
    };
    const auto read = [&](const std::string& data) { t.a.doc.patchSong([&](Song& s) { plug(s).data = data; }), t.sync(); };
    const auto is = [&](const char* type, double v, const std::string& data) {
      for (Peer* p : {&t.a, &t.b}) {
        Song s = p->doc.song();
        const PluginState& x = plug(s);
        if (x.type != type || !near(x.params[0], v) || x.data != data) return false;
      }
      return true;
    };
    edit("first", [](PluginState& p) { p = moduleOf(16, "clap:k688.test", 0.5f, "clap1:one").plugin; });
    edit("turned", [](PluginState& p) { p.params[0] = 0.9f, p.data = "clap1:two"; });
    edit("replaced", [](PluginState& p) { p = moduleOf(16, "clap:k688.other", 0.7f, "clap1:x").plugin; });
    t.notices.clear();  // (that they are not installed here)
    bool ok = true;
    std::string one = "clap1:one", two = "clap1:two", x = "clap1:x";
    for (int round = 0; round < 3; ++round) {
      const std::string n = std::to_string(round);
      t.undo(t.a);
      ok = ok && is("clap:k688.test", 0.9, two);
      read(two = "clap1:two" + n);
      t.undo(t.a);
      ok = ok && is("clap:k688.test", 0.5, one);
      read(one = "clap1:one" + n);
      t.redo(t.a);
      ok = ok && is("clap:k688.test", 0.9, two);
      t.redo(t.a);
      ok = ok && is("clap:k688.other", 0.7, x);
      read(x = "clap1:x" + n);
    }
    expect(ok && same(t.a, t.b), mixer ? "an installed effect in a mixer slot, turned and replaced: undo and redo bring its state too, several times"
                                       : "an installed plugin that is the channel's instrument, turned and replaced: undo and redo bring its state too, several times");
  }
}

}  // namespace

int main() {
  testSameRegisterChain();
  testOtherRegisterChains();
  testInterleaved();
  testTheirsStays();
  testCreatedThenUsed();
  testDeletesAndPlacement();
  testMergeAcrossPeer();
  testGestures();
  testThreePeers();
  testReconnect();
  testRedoList();
  testLocalOnly();
  testLocalOnRemovedObject();
  testJunctionCarryFuzz();
  testJunctionUndo();
  testJunctionTogether();
  testJunctionRedoKeepsTheirs();
  testJunctionTakenAway();
  testJunctionMidStep();
  testStateFollows();
  testUndoFuzz();
  testLimits();
  testSkipSetting();
  testPersistence();
  testPreviewEdits();
  testOpenGroupAcrossFlushes();
  for (uint32_t seed : {201u, 202u, 203u, 204u, 205u, 216u}) testRandomReverse(seed);  // 216: Q-19
  testUndoRowMadeAgain();
  // GRIDLINE_UNDO_REVERSE_SEEDS=n: n more seeds of the reverse-order undo (long runs)
  if (const char* more = std::getenv("GRIDLINE_UNDO_REVERSE_SEEDS"))
    for (uint32_t k = 1; k <= static_cast<uint32_t>(std::max(0, std::atoi(more))); ++k) if (206u + k != 216u) testRandomReverse(206u + k);
  for (uint32_t seed : {301u, 302u, 303u}) testRandomMixed(seed);
  return finish();
}
