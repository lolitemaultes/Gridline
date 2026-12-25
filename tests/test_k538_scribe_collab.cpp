// Gridline - K-538 (K-482 row, K-477's known gap): Scribe's key "from the song" with a collaborator. Two peers wired
// together in memory (tests/collab/CollabSim.h), fixed seed, silent:
//  1. Scribe's "from the song" (K-477 H5: its model's fromSong, not a parameter) set on one side, on a Scribe channel
//     and on an audio clip's Scribe link, reaches the other; both replicas hold the same song;
//  2. the song's key set on one side: both sides resolve the same scale for the take (applySongKey over the song's
//     own harmony timeline), so F#4 snaps to F#4 under G major on both;
//  3. the other side changes the song's key: the first side's Scribe follows it (F#4 to F4 or G4 under C major);
//  4. (checked right after 1) undo on the side that set "from the song" takes it back for both; redo brings it back.
#include <cmath>
#include <string>
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "core/Document.h"
#include "core/Harmony.h"
#include "core/HarmonySpan.h"
#include "core/Json.h"
#include "core/SongTools.h"
#include "engine/pitch/ScribeLink.h"
#include "engine/pitch/ScribeModel.h"

using namespace gl;
namespace sc = gl::pitch::scribe;
namespace lk = gl::pitch::link;

namespace {

void expect(bool ok, const std::string& name) { ::expect(ok, name.c_str()); }

bool channelFromSong(const Song& s, ObjectId ch) {
  const Channel* c = s.channel(ch);
  Json j;
  sc::Model m;
  return c && jsonParse(c->plugin.model, j) && sc::fromJson(j, m) && m.g.fromSong;
}

bool clipFromSong(const Song& s, ObjectId clip) {
  for (const Clip& c : s.playlist) {
    sc::Model m;
    if (c.id == clip) return lk::clipModel(c.scribe, m) && m.g.fromSong;
  }
  return false;
}

// The pitch a Scribe channel's model snaps `midi` to at the song's start, its song key resolved from this replica.
double snapped(const Song& s, ObjectId ch, double midi) {
  const Channel* c = s.channel(ch);
  Json j;
  sc::Model m;
  if (!c || !jsonParse(c->plugin.model, j) || !sc::fromJson(j, m)) return -1;
  const std::vector<HarmonySpan> spans = ops::harmonyTimeline(s, 384 * 64);
  sc::applySongKey(m, spans.data(), static_cast<int>(spans.size()), 0);
  return sc::nearestScalePitch(m.g, midi);
}

}  // namespace

int main() {
  sim::Clock clock;
  sim::Net net(5381);
  sim::Peer a, b;
  a.label = "Alex";
  b.label = "Sam";
  a.id = collab::crypto::Identity::generate();
  b.id = collab::crypto::Identity::generate();
  a.doc.reset(makeEmptySong());
  a.folder = sim::tmpDir("k538_scribe_collab_a");
  b.folder = sim::tmpDir("k538_scribe_collab_b");
  std::string err;
  a.s = collab::Session::create(a.doc, sim::config(a.folder, a.id, a.label, &clock), &err);
  net.add(&a);
  b.s = collab::Session::join(b.doc, sim::config(b.folder, b.id, b.label, &clock), sim::ticketOf(*a.s), &err);
  a.s->admitMember(sim::memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  sim::settle(net, {&a, &b}, clock);

  // a Scribe channel on its own key (C major), and a sampler channel with an audio clip linked to Scribe
  const ObjectId ch = a.doc.addChannel("vocal", "gl.scribe");
  const ObjectId smp = a.doc.addChannel("guitar", "gl.sampler");
  sc::Model own;
  own.g.key = 0;
  own.g.mask = 0xAB5;  // C major
  a.doc.editChannel(ch, "scribe model", [&](Channel& c) { c.plugin.model = jsonCompact(sc::toJson(own)); });
  ObjectId clip = 0;
  a.doc.editSong("scribe clip", [&](Song& s) {
    Clip c;
    c.id = s.nextId++;
    c.kind = ClipKind::Audio;
    c.source = smp;
    c.length = 384 * 4;
    c.scribe = lk::clipLinkText(lk::ClipLink{}, own);
    clip = c.id;
    s.playlist.push_back(c);
  });
  sim::settle(net, {&a, &b}, clock);
  expect(b.doc.song().channel(ch) && !channelFromSong(b.doc.song(), ch) && !clipFromSong(b.doc.song(), clip),
         "setup: the Scribe channel and the linked clip reach the collaborator, on their own key");

  // 1. "from the song" set on one side
  sc::Model song = own;
  song.g.fromSong = true;
  a.doc.editChannel(ch, "scribe key from the song", [&](Channel& c) { c.plugin.model = jsonCompact(sc::toJson(song)); });
  a.doc.editSong("scribe clip key from the song", [&](Song& s) {
    for (Clip& c : s.playlist)
      if (c.id == clip) c.scribe = lk::clipLinkText(lk::ClipLink{}, song);
  });
  sim::settle(net, {&a, &b}, clock);
  expect(channelFromSong(b.doc.song(), ch), "1: Scribe's key from the song (a Scribe channel) reaches the collaborator");
  expect(clipFromSong(b.doc.song(), clip), "1: Scribe's key from the song (a clip's Scribe link) reaches the collaborator");
  expect(sim::songText(a) == sim::songText(b), "1: both replicas hold the same song");

  // 4. undo on the side that set it (the clip's edit, then the channel's) takes it back for both; redo, again
  a.doc.undo();
  a.doc.undo();
  sim::settle(net, {&a, &b}, clock);
  expect(!channelFromSong(a.doc.song(), ch) && !channelFromSong(b.doc.song(), ch) && !clipFromSong(b.doc.song(), clip),
         "4: undo takes Scribe's key from the song back for both (its own key again)");
  expect(sim::songText(a) == sim::songText(b), "4: both replicas hold the same song after the undo");
  a.doc.redo();
  a.doc.redo();
  sim::settle(net, {&a, &b}, clock);
  expect(channelFromSong(b.doc.song(), ch) && clipFromSong(b.doc.song(), clip), "4: redo brings it back for both");

  // 2. the song's key (G major) set on one side: the same scale on both
  a.doc.editHarmony("key", [](Harmony& h, Song& ids) { harmony::setKey(h, ids, 0, 7, 1); });
  sim::settle(net, {&a, &b}, clock);
  const double fa = snapped(a.doc.song(), ch, 66.2), fb = snapped(b.doc.song(), ch, 66.2);
  expect(std::fabs(fa - 66) < 1e-9 && std::fabs(fb - 66) < 1e-9,
         "2: under the song's G major both sides keep F#4 (" + std::to_string(fa) + " / " + std::to_string(fb) + ")");

  // 3. the other side changes the song's key (C major): the first side's Scribe follows
  b.doc.editHarmony("key", [](Harmony& h, Song& ids) { harmony::setKey(h, ids, 0, 0, 1); });
  sim::settle(net, {&a, &b}, clock);
  const double ga = snapped(a.doc.song(), ch, 66.2);
  expect(std::fabs(ga - 65) < 1e-9 || std::fabs(ga - 67) < 1e-9,
         "3: the collaborator's C major reaches Scribe: F#4 goes to F4 or G4 (" + std::to_string(ga) + ")");
  expect(sim::songText(a) == sim::songText(b), "3: both replicas hold the same song");

  return finish();
}
