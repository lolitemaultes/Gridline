// Gridline — K-358 R2: record groups (mixops::setGroupArm / armTracks / groupArmState).
//  1. "Arm together" on a group sets every member alike, one undo step; groupArmed reads it;
//  2. arm_together: arming one member arms every member, one undo step; undo disarms them all; disarming one
//     disarms all; without "Arm together" only the track itself;
//  3. arm_skips_safe: a record-safe member is not armed (listed as skipped), the others are; a record-safe track
//     armed by itself changes nothing and is listed;
//  4. folded_state: none / some / all members armed;
//  5. a member armed without an input gets the first one (a pair when stereo), as arming one track does;
//  6. round_trip: saved only with a group name and only when on; old files load it off; a track joining the
//     group takes it; a track state file keeps the current track's setting;
//  7. collaboration: "Arm together" reaches the other person; arming stays each person's own.
#include <string>
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/MixerOps.h"
#include "core/Project.h"

using namespace gl;
namespace mo = gl::mixops;

namespace {

struct Fix {
  Document d;
  ObjectId a = kNoId, b = kNoId, c = kNoId, other = kNoId;
  Fix() {
    d.reset(makeEmptySong());
    const Song& s = d.song();
    a = s.mixer[1].id, b = s.mixer[2].id, c = s.mixer[3].id, other = s.mixer[4].id;
    mo::createGroup(d, {a, b, c}, "Vox", false);
  }
  const MixerTrack& t(ObjectId id) const { return *d.song().mixerTrack(id); }
};

void testFlag() {
  Fix f;
  const size_t h = f.d.history().position();
  expect(!mo::groupArmed(f.d.song(), "Vox"), "1: off at first");
  expect(mo::setGroupArm(f.d, "Vox", true) && f.t(f.a).groupArm && f.t(f.b).groupArm && f.t(f.c).groupArm && !f.t(f.other).groupArm,
         "1: Arm together sets every member, nothing else");
  expect(f.d.history().position() == h + 1 && mo::groupArmed(f.d.song(), "Vox"), "1: one undo step; groupArmed");
  f.d.undo();
  expect(!f.t(f.a).groupArm && !f.t(f.c).groupArm, "1: undo clears it on every member");
}

void testArm() {
  Fix f;
  mo::setGroupArm(f.d, "Vox", true);
  const size_t h = f.d.history().position();
  const mo::ArmResult r = mo::armTracks(f.d, f.b, true, true);
  expect(r.changed && r.skipped.empty() && f.t(f.a).armed && f.t(f.b).armed && f.t(f.c).armed && !f.t(f.other).armed,
         "2: arm_together: arming one member arms the group, nothing else");
  expect(f.d.history().position() == h + 1, "2: one undo step");
  expect(mo::groupArmState(f.d.song(), "Vox") == mo::ArmState::All, "4: folded_state all");
  f.d.undo();
  expect(!f.t(f.a).armed && !f.t(f.b).armed && !f.t(f.c).armed, "2: one undo disarms them all");
  mo::armTracks(f.d, f.a, true, true);
  mo::armTracks(f.d, f.c, false, true);
  expect(!f.t(f.a).armed && !f.t(f.b).armed && !f.t(f.c).armed, "2: disarming one disarms the group");
  mo::setGroupArm(f.d, "Vox", false);
  mo::armTracks(f.d, f.a, true, true);
  expect(f.t(f.a).armed && !f.t(f.b).armed && !f.t(f.c).armed, "2: without Arm together only the track");
  expect(mo::groupArmState(f.d.song(), "Vox") == mo::ArmState::Some, "4: folded_state some");
  mo::armTracks(f.d, f.a, false, true);
  expect(mo::groupArmState(f.d.song(), "Vox") == mo::ArmState::None, "4: folded_state none");
}

void testSafeAndInputs() {
  Fix f;
  mo::setGroupArm(f.d, "Vox", true);
  f.d.editMixerTrack(f.b, "record safe", [](MixerTrack& m) { m.recordSafe = true; });
  const mo::ArmResult r = mo::armTracks(f.d, f.a, true, false);
  expect(f.t(f.a).armed && !f.t(f.b).armed && f.t(f.c).armed && r.skipped.size() == 1 && r.skipped[0] == f.b,
         "3: arm_skips_safe: the safe member stays off and is listed");
  expect(f.t(f.a).input == 0 && !f.t(f.a).inputStereo && f.t(f.c).input == 0, "5: members without an input get the first one (mono asked)");
  mo::armTracks(f.d, f.a, false, false);
  const mo::ArmResult s = mo::armTracks(f.d, f.b, true, true);
  expect(!f.t(f.b).armed && s.skipped.size() == 1 && s.skipped[0] == f.b && f.t(f.a).armed && f.t(f.c).armed,
         "3: arming from the safe member arms the others, it stays off and is listed");
  // Review (12-21): the group's one arm button counts the members that can arm, and turns them off again
  expect(mo::groupArmState(f.d.song(), "Vox") == mo::ArmState::All, "4: every member that can arm is armed: All (the safe one does not count)");
  mo::toggleGroupArm(f.d, "Vox", true);
  expect(!f.t(f.a).armed && !f.t(f.c).armed, "4: the group's button disarms them");
  f.d.editMixerTrack(f.b, "record safe", [](MixerTrack& m) { m.recordSafe = false; });
  f.d.editMixerTrack(f.a, "record safe", [](MixerTrack& m) { m.recordSafe = true; });  // now the first member is the safe one
  mo::toggleGroupArm(f.d, "Vox", true);
  expect(!f.t(f.a).armed && f.t(f.b).armed && f.t(f.c).armed, "4: with the first member record safe the button arms the others");
  mo::toggleGroupArm(f.d, "Vox", true);
  expect(!f.t(f.b).armed && !f.t(f.c).armed, "4: and disarms them again");
  Fix g;
  g.d.editMixerTrack(g.a, "record safe", [](MixerTrack& m) { m.recordSafe = true; });
  const mo::ArmResult u = mo::armTracks(g.d, g.a, true, true);
  expect(!u.changed && !g.t(g.a).armed && u.skipped.size() == 1, "3: a safe track by itself: nothing changes, it is listed");
}

void testFile() {
  Fix f;
  mo::setGroupArm(f.d, "Vox", true);
  const std::string text = jsonCompact(songToJson(f.d.song(), false));
  expect(text.find("\"groupArm\"") != std::string::npos, "6: saved when on");
  Song back;
  std::string err;
  expect(songFromJson(songToJson(f.d.song(), false), back, &err) && back.mixerTrack(f.b)->groupArm && !back.mixerTrack(f.other)->groupArm,
         "6: round_trip");
  Json j = songToJson(f.d.song(), false);
  for (Json& m : j.object["mixer"].array)
    if (m.find("groupArm")) m.object.erase("group");  // a hand-edited file: the setting without a group
  Song nogroup;
  expect(songFromJson(j, nogroup, &err) && !nogroup.mixerTrack(f.b)->groupArm, "6: without a group name it loads off");
  Fix old;
  const std::string oldText = jsonCompact(songToJson(old.d.song(), false));
  expect(oldText.find("\"groupArm\"") == std::string::npos, "6: off: not written (old projects save as before)");
  mo::setGroup(f.d, {f.other}, "Vox");
  expect(f.t(f.other).groupArm, "6: a track joining the group takes Arm together");
  const std::string state = mo::trackStateText(f.t(f.a));
  Fix g;  // its group has Arm together off: loading the state keeps that
  expect(mo::applyTrackState(g.d, g.a, state, &err) && !g.t(g.a).groupArm, "6: a track state file keeps the current track's setting");
}

void testCollab() {
  sim::Clock clock;
  sim::Net net(3582);
  sim::Peer pa, pb;
  pa.label = "Alex";
  pb.label = "Sam";
  pa.id = collab::crypto::Identity::generate();
  pb.id = collab::crypto::Identity::generate();
  pa.doc.reset(makeEmptySong());
  pa.folder = sim::tmpDir("k358_groups_a");
  pb.folder = sim::tmpDir("k358_groups_b");
  std::string err;
  pa.s = collab::Session::create(pa.doc, sim::config(pa.folder, pa.id, pa.label, &clock), &err);
  net.add(&pa);
  pb.s = collab::Session::join(pb.doc, sim::config(pb.folder, pb.id, pb.label, &clock), sim::ticketOf(*pa.s), &err);
  pa.s->admitMember(sim::memberOf(pb));
  net.add(&pb);
  net.connect(&pa, &pb);
  sim::settle(net, {&pa, &pb}, clock);
  const ObjectId x = pa.doc.song().mixer[1].id, y = pa.doc.song().mixer[2].id;
  mo::createGroup(pa.doc, {x, y}, "Drums", false);
  mo::setGroupArm(pa.doc, "Drums", true);
  sim::settle(net, {&pa, &pb}, clock);
  expect(pb.doc.song().mixerTrack(x) && pb.doc.song().mixerTrack(x)->groupArm && pb.doc.song().mixerTrack(y)->groupArm,
         "7: Arm together reaches the collaborator");
  mo::armTracks(pa.doc, x, true, true);
  sim::settle(net, {&pa, &pb}, clock);
  expect(pa.doc.song().mixerTrack(y)->armed && !pb.doc.song().mixerTrack(x)->armed && !pb.doc.song().mixerTrack(y)->armed,
         "7: arming stays each person's own");
}

}  // namespace

int main() {
  testFlag();
  testArm();
  testSafeAndInputs();
  testFile();
  testCollab();
  return finish();
}
