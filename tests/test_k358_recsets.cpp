// Gridline — K-358 R3: record setups (core/RecordSetups.h).
//  1. save_recall: a saved setup brings back each track's arm, input, mono / stereo, monitoring, record point, trim and
//     polarity; tracks not in it are disarmed; save and recall are one undo step each;
//  2. recall_skips_missing_and_safe: a track that is now record safe stays off and is listed; a deleted track is
//     skipped and counted;
//  3. names: "Setup 1", "Setup 2"; saving under an existing name replaces it; rename and delete, one undo step each;
//  4. round_trip: setups survive save / load; an old file (no key) loads none; a project without setups writes no key;
//  5. local_only: a collaborator never receives this computer's setups (the shared song masks them), and keeps its
//     own when this side edits the song; the shared digest ignores them.
#include <string>
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "collab/LocalState.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/Project.h"
#include "core/RecordSetups.h"

using namespace gl;
namespace rs = gl::recsets;

namespace {

struct Fix {
  Document d;
  ObjectId a = kNoId, b = kNoId, c = kNoId;
  Fix() {
    d.reset(makeEmptySong());
    a = d.song().mixer[1].id, b = d.song().mixer[2].id, c = d.song().mixer[3].id;
    d.editMixerTrack(a, "set", [](MixerTrack& m) { m.armed = true, m.input = 0, m.inputStereo = false, m.monitor = 1, m.inputTrim = 3.5f; });
    d.editMixerTrack(b, "set", [](MixerTrack& m) { m.armed = true, m.input = 2, m.inputStereo = true, m.recPoint = 1, m.inputInvert = true; });
  }
  const MixerTrack& t(ObjectId id) const { return *d.song().mixerTrack(id); }
};

void testSaveRecall() {
  Fix f;
  const size_t h = f.d.history().position();
  const int i = rs::save(f.d, "Verse");
  expect(i == 0 && f.d.song().recordSetups.size() == 1 && f.d.song().recordSetups[0].name == "Verse" && f.d.history().position() == h + 1,
         "1: save: one setup, one undo step");
  expect(!f.d.song().recordSetups.empty() && f.d.song().recordSetups[0].tracks.size() == 2, "1: it holds the two tracks that are armed or have an input");
  // change everything, and arm a third track
  f.d.editMixerTrack(f.a, "x", [](MixerTrack& m) { m.armed = false, m.input = 4, m.inputStereo = true, m.monitor = 2, m.inputTrim = 0; });
  f.d.editMixerTrack(f.b, "x", [](MixerTrack& m) { m.armed = false, m.recPoint = 0, m.inputInvert = false; });
  f.d.editMixerTrack(f.c, "x", [](MixerTrack& m) { m.armed = true, m.input = 1; });
  const Song before = f.d.song();
  const size_t h2 = f.d.history().position();
  const rs::RecallResult r = rs::recall(f.d, 0);
  const MixerTrack &A = f.t(f.a), &B = f.t(f.b), &C = f.t(f.c);
  expect(r.found && r.changed && A.armed && A.input == 0 && !A.inputStereo && A.monitor == 1 && A.inputTrim == 3.5f,
         "1: recall brings back track 1 (arm, mono input 1, monitoring, trim)");
  expect(B.armed && B.input == 2 && B.inputStereo && B.recPoint == 1 && B.inputInvert, "1: and track 2 (stereo input 3-4, record point, polarity)");
  expect(!C.armed, "1: a track not in the setup is disarmed");
  expect(f.d.history().position() == h2 + 1, "1: recall is one undo step");
  f.d.undo();
  expect(f.d.song() == before, "1: undo restores the tracks as they were");
}

void testSkips() {
  Fix f;
  rs::save(f.d, "Take");
  f.d.editMixerTrack(f.a, "x", [](MixerTrack& m) { m.armed = false, m.recordSafe = true; });
  f.d.editMixerTrack(f.b, "x", [](MixerTrack& m) { m.armed = false; });
  f.d.removeMixerTrack(f.b);
  const rs::RecallResult r = rs::recall(f.d, 0);
  expect(r.found && !f.t(f.a).armed && r.skippedSafe.size() == 1 && r.skippedSafe[0] == f.a, "2: a record-safe track stays off and is listed");
  expect(r.missing == 1, "2: a deleted track is skipped and counted");
  expect(!rs::recall(f.d, 5).found, "2: an unknown setup: not found");
}

void testNames() {
  Fix f;
  expect(rs::newName(f.d.song()) == "Setup 1", "3: the first free name is Setup 1");
  rs::save(f.d, rs::newName(f.d.song()));
  expect(rs::newName(f.d.song()) == "Setup 2", "3: then Setup 2");
  f.d.editMixerTrack(f.c, "x", [](MixerTrack& m) { m.armed = true, m.input = 1; });
  const int again = rs::save(f.d, "Setup 1");
  expect(again == 0 && f.d.song().recordSetups.size() == 1 && f.d.song().recordSetups[0].tracks.size() == 3, "3: saving under the same name replaces it");
  const size_t h = f.d.history().position();
  expect(rs::rename(f.d, 0, "Chorus") && f.d.song().recordSetups[0].name == "Chorus" && f.d.history().position() == h + 1, "3: rename, one step");
  expect(rs::remove(f.d, 0) && f.d.song().recordSetups.empty() && f.d.history().position() == h + 2, "3: delete, one step");
  f.d.undo();
  expect(f.d.song().recordSetups.size() == 1, "3: undo brings it back");
  rs::save(f.d, "Verse");
  expect(!rs::rename(f.d, 0, "Verse") && f.d.song().recordSetups[0].name == "Chorus", "3: rename to a name in use is refused (saving under it could not tell them apart)");
}

void testFile() {
  Fix f;
  rs::save(f.d, "Verse");
  Song back;
  std::string err;
  expect(songFromJson(songToJson(f.d.song(), false), back, &err) && back.recordSetups == f.d.song().recordSetups, "4: round_trip");
  Fix g;
  const std::string plain = jsonCompact(songToJson(g.d.song(), false));
  expect(plain.find("recordSetups") == std::string::npos, "4: no setups: no key (old projects save as before)");
  Json j = songToJson(f.d.song(), false);
  j.object.erase("recordSetups");
  Song old;
  expect(songFromJson(j, old, &err) && old.recordSetups.empty(), "4: an old file loads none");
}

void testLocal() {
  Fix f;
  rs::save(f.d, "Mine");
  Json shared = songToJson(f.d.song(), false);
  collab::maskSessionJson(shared);
  expect(!shared.find("recordSetups"), "5: the shared song has no setups");
  Song other = f.d.song();
  other.recordSetups.clear();
  expect(collab::sharedSongDigest(other) == collab::sharedSongDigest(f.d.song()), "5: the shared digest ignores them");

  sim::Clock clock;
  sim::Net net(3583);
  sim::Peer pa, pb;
  pa.label = "Alex";
  pb.label = "Sam";
  pa.id = collab::crypto::Identity::generate();
  pb.id = collab::crypto::Identity::generate();
  pa.doc.reset(makeEmptySong());
  pa.folder = sim::tmpDir("k358_recsets_a");
  pb.folder = sim::tmpDir("k358_recsets_b");
  std::string err;
  pa.s = collab::Session::create(pa.doc, sim::config(pa.folder, pa.id, pa.label, &clock), &err);
  net.add(&pa);
  pb.s = collab::Session::join(pb.doc, sim::config(pb.folder, pb.id, pb.label, &clock), sim::ticketOf(*pa.s), &err);
  pa.s->admitMember(sim::memberOf(pb));
  net.add(&pb);
  net.connect(&pa, &pb);
  sim::settle(net, {&pa, &pb}, clock);
  rs::save(pa.doc, "Alex's");
  rs::save(pb.doc, "Sam's");
  sim::settle(net, {&pa, &pb}, clock);
  pa.doc.editSong("tempo", [](Song& s) { s.tempo = 133; });
  sim::settle(net, {&pa, &pb}, clock);
  expect(pb.doc.song().tempo == 133, "5: (the edit arrives)");
  expect(pa.doc.song().recordSetups.size() == 1 && pa.doc.song().recordSetups[0].name == "Alex's" && pb.doc.song().recordSetups.size() == 1 &&
             pb.doc.song().recordSetups[0].name == "Sam's",
         "5: local_only: each computer keeps its own setups, none arrive from the other");
}

}  // namespace

int main() {
  testSaveRecall();
  testSkips();
  testNames();
  testFile();
  testLocal();
  return finish();
}
