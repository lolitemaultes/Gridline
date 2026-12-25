// Gridline - K-476 M6: keyed modulation links (ModLink::id) and collaboration.
//   - ids: a project saved before links had ids gets the same ids on every computer that opens it (from nextId, in
//     list order); they are unique, saved, and kept on reload; a link made by an edit gets one, kept by undo / redo;
//   - two collaborators editing the links at the same moment merge by link, field by field, not by list position:
//     one removes a link while another edits a later one; both edit different links; one removes a source while
//     another edits its link (the link goes with the source);
//   - undo stays local: undoing your link never removes a collaborator's link on the same knob.
#include <cstdio>
#include <fstream>
#include <functional>
#include <set>
#include <string>
#include "Check.h"
#include "collab/CollabSim.h"
#include "core/Document.h"
#include "core/Lfo.h"
#include "core/Project.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;

namespace {

bool songFromJsonText(const std::string& text, Song& out, std::string* err) {
  Json j;
  return jsonParse(text, j) && songFromJson(j, out, err);
}

struct Pair {
  Clock clock;
  Net net;
  Peer a, b;
  Pair(uint32_t seed, const std::string& name, const Song* start = nullptr) : net(seed) {
    a.label = "Alex";
    b.label = "Sam";
    for (Peer* p : {&a, &b}) p->id = crypto::Identity::generate();
    if (start) {
      a.doc.reset(*start);
    } else {
      a.doc.reset(makeEmptySong());
      a.doc.addChannel("Kick", "gl.kick");
      a.doc.addChannel("Lead", "gl.synth");
    }
    a.folder = tmpDir(name + "_a");
    b.folder = tmpDir(name + "_b");
    std::string err;
    a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
    if (!a.s) std::printf("create failed: %s\n", err.c_str());
    net.add(&a);
    b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
    a.s->admitMember(memberOf(b));
    net.add(&b);
    net.connect(&a, &b);
  }
  std::vector<Peer*> all() { return {&a, &b}; }
  void sync() { settle(net, all(), clock); }
  bool same() {
    const std::string x = songText(a), y = songText(b);
    if (x != y) {
      std::ofstream("collab_test_tmp/k476_a.json") << x;
      std::ofstream("collab_test_tmp/k476_b.json") << y;
    }
    return x == y;
  }
};

const ModLink* lfoLink(const Song& s, ObjectId lfo, ParamId t) { return findLfoLink(s, lfo, t.owner, t.index); }

// A project as saved before links had ids: two LFOs, three links, no "id" on them.
std::string oldProject() {
  Document d(makeEmptySong());
  const ObjectId kick = d.addChannel("Kick", "gl.kick");
  const ObjectId lead = d.addChannel("Lead", "gl.synth");
  const ObjectId l1 = lfo::newForKnob(d, channelParam(lead, ChannelParam::Volume));
  lfo::link(d, l1, channelParam(kick, ChannelParam::Pan));
  lfo::newForKnob(d, channelParam(lead, ChannelParam::Pan));
  Json j = songToJson(d.song());
  if (auto it = j.object.find("modLinks"); it != j.object.end())
    for (Json& l : it->second.array) l.object.erase("id");
  return jsonStringify(j, 0);
}

// A link edit that keys an unkeyed list takes ids from the song's next id: undo gives back the song exactly, the next
// id too (b16 merge: j73 and clip_sources compare the whole song after undo), and redo / undo again do the same.
void undoExact() {
  Song s;
  std::string err;
  if (!songFromJsonText(oldProject(), s, &err)) {
    expect(false, "the old project loads");
    return;
  }
  const ObjectId kick = s.channels[0].id, lead = s.channels[1].id, l1 = s.lfos[0].id;
  ModLink ctl;  // a controller link, saved without an id
  ctl.sourceOwner = kick;
  ctl.sourceSlot = 0;
  ctl.owner = lead;
  ctl.index = channelParam(lead, ChannelParam::Pan).index;
  s.modLinks.push_back(ctl);
  struct Op {
    const char* name;
    std::function<void(Document&)> run;
  };
  const Op ops[] = {
      {"removeModLink (setModLinks)", [&](Document& d) { d.removeModLink(channelParam(lead, ChannelParam::Pan)); }},
      {"editModLink", [&](Document& d) { d.editModLink(channelParam(lead, ChannelParam::Pan), "edit", [](ModLink& m) { m.max = 0.5f; }); }},
      {"editLfoLink", [&](Document& d) { d.editLfoLink(l1, channelParam(lead, ChannelParam::Volume), "depth", [](ModLink& m) { m.amount = 0.5f; }); }},
      {"removeLfoLink (setModLinks)", [&](Document& d) { d.removeLfoLink(l1, channelParam(lead, ChannelParam::Volume)); }},
      {"editLfo (setLfoBoard)", [&](Document& d) { d.editLfo(l1, "rate", [](SongLfo& x) { x.unipolar = !x.unipolar; }); }},
      {"a drag in one step (editLfoLink, merged)",
       [&](Document& d) {
         for (float v : {0.3f, 0.4f, 0.5f})
           d.editLfoLink(l1, channelParam(lead, ChannelParam::Volume), "depth", [v](ModLink& m) { m.amount = v; }, 0x476);
       }},
  };
  for (const Op& op : ops) {
    Document d(s);
    const Song before = d.song();
    const size_t steps0 = d.history().size();
    op.run(d);
    expect(d.history().size() == steps0 + 1, (std::string(op.name) + ": one undo step").c_str());
    const Song after = d.song();
    bool keyed = !after.modLinks.empty() && after.nextId > before.nextId;
    for (const ModLink& x : after.modLinks) keyed = keyed && x.id != kNoId;
    expect(keyed, (std::string(op.name) + ": the edit keys the list (from the next id)").c_str());
    d.undo();
    expect(d.song() == before, (std::string(op.name) + ": undo gives back the song exactly, its next id too").c_str());
    d.redo();
    expect(d.song() == after, (std::string(op.name) + ": redo gives the keyed song back").c_str());
    d.undo();
    expect(d.song() == before, (std::string(op.name) + ": undo after redo, the same").c_str());
  }
}

void ids() {
  const std::string text = oldProject();
  Json file;
  jsonParse(text, file);
  Song s1, s2;
  std::string err;
  const bool ok1 = songFromJsonText(text, s1, &err), ok2 = songFromJsonText(text, s2, &err);
  expect(ok1 && ok2 && s1.modLinks.size() == 3, "the old project loads (three links)");
  bool none = true;
  for (const ModLink& l : s1.modLinks) none = none && l.id == kNoId;
  expect(none && static_cast<double>(s1.nextId) == file.num("nextId", 0), "opened, an old project's links stay as saved (no ids, nextId unchanged)");
  expect(jsonStringify(songToJson(s1), 0) == jsonStringify(songToJson(s2), 0), "two computers opening it have the same song");
  // the first link edit keys every link of the list
  Document d(s1);
  const ObjectId lead = d.song().channels[1].id;
  const ObjectId l = d.song().lfos[0].id;
  d.editLfoLink(l, channelParam(lead, ChannelParam::Volume), "depth", [](ModLink& m) { m.amount = 0.5f; });
  std::set<ObjectId> seen;
  bool unique = d.song().modLinks.size() == 3;
  for (const ModLink& x : d.song().modLinks) unique = unique && x.id >= kFirstObjectId && x.id < d.song().nextId && seen.insert(x.id).second;
  for (const Channel& c : d.song().channels) unique = unique && !seen.count(c.id);
  for (const SongLfo& x : d.song().lfos) unique = unique && !seen.count(x.id);
  expect(unique, "the first link edit gives every link an id: unique across the project, below nextId");
  d.undo();
  bool back = true;
  for (const ModLink& x : d.song().modLinks) back = back && x.id == kNoId;
  expect(back, "undoing it gives the links back as they were (no ids)");
  expect(d.song() == s1, "undoing it gives the whole song back, its next id too (coordinator b16)");
  d.redo();
  bool same = d.song().modLinks.size() == 3;
  for (size_t i = 0; same && i < 3; ++i) same = d.song().modLinks[i].id != kNoId;
  expect(same, "redo gives them their ids again");
  // saved and kept
  const Song keyed = d.song();
  const std::string saved = jsonStringify(songToJson(keyed), 0);
  Song s3;
  songFromJsonText(saved, s3, &err);
  bool kept = s3.modLinks.size() == keyed.modLinks.size();
  for (size_t i = 0; kept && i < s3.modLinks.size(); ++i) kept = s3.modLinks[i].id == keyed.modLinks[i].id;
  expect(kept, "ids are saved and kept on reload");
  // a duplicate id in a file: that link has none until the next link edit, which gives it a new one
  Json j;
  jsonParse(saved, j);
  if (auto it = j.object.find("modLinks"); it != j.object.end() && it->second.array.size() >= 2)
    it->second.array[1].object["id"] = it->second.array[0].object["id"];
  Song s4;
  songFromJsonText(jsonStringify(j, 0), s4, &err);
  const bool dupLoaded = s4.modLinks.size() == 3 && s4.modLinks[0].id != kNoId && s4.modLinks[1].id == kNoId;
  Document d4(s4);
  d4.editLfoLink(l, channelParam(lead, ChannelParam::Volume), "depth", [](ModLink& m) { m.amount = 0.25f; });
  const auto& m4 = d4.song().modLinks;
  expect(dupLoaded && m4.size() == 3 && m4[1].id != kNoId && m4[1].id != m4[0].id && m4[1].id != m4[2].id, "a duplicate id is replaced");
  // a link made by an edit gets an id; undo / redo keep it
  lfo::link(d, l, channelParam(lead, ChannelParam::Pitch));
  const ModLink* nl = lfoLink(d.song(), l, channelParam(lead, ChannelParam::Pitch));
  const ObjectId nid = nl ? nl->id : kNoId;
  bool fresh = nid != kNoId;
  for (const ModLink& x : keyed.modLinks) fresh = fresh && x.id != nid;
  expect(fresh, "a new link gets a fresh id");
  d.undo();
  d.redo();
  nl = lfoLink(d.song(), l, channelParam(lead, ChannelParam::Pitch));
  expect(nl && nl->id == nid, "undo / redo keep the link's id");
  // through editSong (a whole-song edit: the layer rack, menu commands, imports)
  d.editSong("add link", [&](Song& s) {
    ModLink m;
    m.sourceOwner = l, m.sourceSlot = kSongLfoSlot, m.owner = lead, m.index = static_cast<uint32_t>(ChannelParam::Mute);
    s.modLinks.push_back(m);
  });
  const ModLink* el = lfoLink(d.song(), l, channelParam(lead, ChannelParam::Mute));
  expect(el && el->id != kNoId && el->id != nid, "a link added by a whole-song edit gets an id");
  // a whole-song edit that leaves the links alone adds no ids (an old list stays as loaded)
  Document d5(s1);
  d5.editSong("rename", [](Song& s) { s.info.title = "Renamed"; });
  bool untouched = d5.song().nextId == s1.nextId;
  for (const ModLink& x : d5.song().modLinks) untouched = untouched && x.id == kNoId;
  expect(untouched, "an edit that leaves the links alone adds no ids");
  // (coordinator b16) the list-replacing path (delete a channel, remove a link) keys too; its undo gives back nextId
  Document d6(s1);
  d6.removeLfoLink(l, channelParam(lead, ChannelParam::Volume));  // (replaces the whole list)
  bool keyed6 = d6.song().modLinks.size() == 2;
  for (const ModLink& x : d6.song().modLinks) keyed6 = keyed6 && x.id != kNoId;
  expect(keyed6 && d6.song().nextId > s1.nextId, "replacing the list keys the links that stay");
  d6.undo();
  expect(d6.song() == s1, "undoing a list replacement gives the whole song back, its next id too");
  d6.redo();
  expect(d6.song().modLinks.size() == 2 && d6.song().nextId > s1.nextId, "redo keys them again");
}

// (coordinator 12-18) A session shared from a project saved before link ids: the links are keyed when it is shared (the
// replica merges by link from its first op); then the two collaborators edit different links at once, and a whole-list
// edit runs against an edit of the link it removes.
void sharedOld() {
  Song old;
  std::string err;
  songFromJsonText(oldProject(), old, &err);
  Pair t(4761, "k476old", &old);
  t.sync();
  std::set<ObjectId> ids;
  bool keyed = t.b.doc.song().modLinks.size() == 3;
  for (const ModLink& m : t.b.doc.song().modLinks) keyed = keyed && m.id != kNoId && ids.insert(m.id).second;
  expect(keyed && t.same(), "shared from an old project: both have the links, keyed, the same");
  const Song& s = t.a.doc.song();
  const ObjectId kick = s.channels[0].id, lead = s.channels[1].id;
  const ObjectId l1 = s.lfos[0].id, l2 = s.lfos[1].id;
  const ParamId lv = channelParam(lead, ChannelParam::Volume), kp = channelParam(kick, ChannelParam::Pan), lp = channelParam(lead, ChannelParam::Pan);
  t.a.doc.editLfoLink(l1, lv, "depth", [](ModLink& m) { m.amount = 0.6f; });
  t.b.doc.editLfoLink(l2, lp, "depth", [](ModLink& m) { m.amount = 0.2f; });
  t.sync();
  for (Peer* p : t.all()) {
    const ModLink* a1 = lfoLink(p->doc.song(), l1, lv);
    const ModLink* b2 = lfoLink(p->doc.song(), l2, lp);
    expect(a1 && a1->amount == 0.6f && b2 && b2->amount == 0.2f, (p->label + ": two links edited at once: each edit on its own link").c_str());
  }
  expect(t.same(), "the peers converge (old project, two edits)");
  // the list is L1 lead vol, L1 kick pan, L2 lead pan: Alex removes the first and changes the second in one edit while
  // Sam edits the first
  std::vector<ModLink> list;
  for (ModLink m : t.a.doc.song().modLinks) {
    if (m.sourceOwner == l1 && m.owner == lv.owner && m.index == lv.index) continue;
    if (m.sourceOwner == l1 && m.owner == kp.owner && m.index == kp.index) m.amount = 0.33f;
    list.push_back(m);
  }
  t.a.doc.editSong("patch links", [&](Song& x) { x.modLinks = list; });
  t.b.doc.editLfoLink(l1, lv, "depth", [](ModLink& m) { m.amount = 0.9f, m.invert = true; });
  t.sync();
  for (Peer* p : t.all()) {
    const ModLink* k = lfoLink(p->doc.song(), l1, kp);
    expect(!lfoLink(p->doc.song(), l1, lv) && k && k->amount == 0.33f && !k->invert,
           (p->label + ": old project, a whole-list edit and an edit of the link it removed: nothing lands on a neighbour").c_str());
  }
  expect(t.same(), "the peers converge (old project, whole-list edit)");
}

// Three links on Sam's side, shared; then concurrent edits on both sides.
void merges() {
  Pair t(476, "k476ids");
  t.sync();
  const ObjectId kick = t.b.doc.song().channels[0].id, lead = t.b.doc.song().channels[1].id;
  const ParamId kv = channelParam(kick, ChannelParam::Volume), lv = channelParam(lead, ChannelParam::Volume), lp = channelParam(lead, ChannelParam::Pan);
  const ObjectId l1 = lfo::newForKnob(t.b.doc, kv);
  const ObjectId l2 = lfo::newForKnob(t.b.doc, lv);
  const ObjectId l3 = lfo::newForKnob(t.b.doc, lp);
  t.sync();
  expect(t.a.doc.song().modLinks.size() == 3 && t.same(), "three links reach Alex");

  // Alex removes the first link while Sam edits the last one
  t.a.doc.removeLfoLink(l1, kv);
  t.b.doc.editLfoLink(l3, lp, "depth", [](ModLink& m) { m.amount = 0.7f; });
  t.sync();
  const ModLink* a3 = lfoLink(t.a.doc.song(), l3, lp);
  const ModLink* a2 = lfoLink(t.a.doc.song(), l2, lv);
  expect(!lfoLink(t.a.doc.song(), l1, kv) && a3 && a3->amount == 0.7f && a2 && a2->amount != 0.7f && t.a.doc.song().modLinks.size() == 2,
         "a removed link and an edit of another link at the same moment: both land, on the right links");
  expect(t.same(), "the peers converge (remove + edit)");

  // One edit removes a link and changes the next one (a patch or batch sets the whole list: the list is L2, L3, L1
  // now) while the other side edits the removed link: by position the removed link's edit lands on its neighbour.
  {
    lfo::link(t.b.doc, l1, kv);
    t.sync();
    std::vector<ModLink> list;
    for (ModLink m : t.a.doc.song().modLinks) {
      if (m.isLfo() && m.sourceOwner == l2) continue;
      if (m.isLfo() && m.sourceOwner == l3) m.amount = 0.33f;
      list.push_back(m);
    }
    t.a.doc.editSong("patch links", [&](Song& x) { x.modLinks = list; });
    t.b.doc.editLfoLink(l2, lv, "depth", [](ModLink& m) { m.amount = 0.9f, m.invert = true; });
    t.sync();
    for (Peer* p : t.all()) {
      const ModLink* m3 = lfoLink(p->doc.song(), l3, lp);
      const ModLink* m1 = lfoLink(p->doc.song(), l1, kv);
      expect(!lfoLink(p->doc.song(), l2, lv) && m3 && m3->amount == 0.33f && !m3->invert && m1 && m1->amount != 0.9f,
             (p->label + ": a whole-list edit and an edit of the link it removed: nothing lands on a neighbour").c_str());
    }
    expect(t.same(), "the peers converge (whole-list edit)");
    // put LFO 2's link back for the steps below
    lfo::link(t.b.doc, l2, lv);
    t.b.doc.editLfoLink(l3, lp, "depth", [](ModLink& m) { m.amount = 0.7f; });
    t.sync();
  }

  // both edit different links at the same moment, different fields
  t.a.doc.editLfoLink(l2, lv, "depth", [](ModLink& m) { m.amount = 0.4f; });
  t.b.doc.editLfoLink(l3, lp, "invert", [](ModLink& m) { m.invert = true; });
  t.sync();
  const ModLink* b2 = lfoLink(t.b.doc.song(), l2, lv);
  const ModLink* b3 = lfoLink(t.b.doc.song(), l3, lp);
  expect(b2 && b2->amount == 0.4f && !b2->invert && b3 && b3->invert && b3->amount == 0.7f, "two links edited at once: each keeps its own edit");
  expect(t.same(), "the peers converge (two edits)");

  // Alex removes LFO 2 while Sam edits its link: the link goes with the source
  t.a.doc.removeLfo(l2);
  t.b.doc.editLfoLink(l2, lv, "depth", [](ModLink& m) { m.amount = -0.5f; });
  t.sync();
  bool orphan = false;
  for (Peer* p : t.all())
    for (const ModLink& m : p->doc.song().modLinks)
      if (m.isLfo() && !p->doc.song().lfo(m.sourceOwner)) orphan = true;
  expect(!t.a.doc.song().lfo(l2) && !lfoLink(t.b.doc.song(), l2, lv) && !orphan, "a source removed while its link is edited: the link goes with it");
  expect(t.same(), "the peers converge (source removed)");

  // undo stays local: both link the Lead's pitch, Alex undoes: Sam's link stays everywhere
  const ParamId pitch = channelParam(lead, ChannelParam::Pitch);
  lfo::link(t.a.doc, l1, pitch);
  t.sync();
  lfo::link(t.b.doc, l3, pitch);
  t.sync();
  t.a.doc.undo();
  t.sync();
  expect(!lfoLink(t.b.doc.song(), l1, pitch) && lfoLink(t.a.doc.song(), l3, pitch) && lfoLink(t.b.doc.song(), l3, pitch),
         "undoing your link leaves a collaborator's link on the same knob");
  expect(t.same(), "the peers converge (undo)");
}

}  // namespace

int main() {
  ids();
  undoExact();
  sharedOld();
  merges();
  return finish();
}
