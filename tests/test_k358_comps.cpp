// Gridline - K-358 R4: comp versions of a take group (engine/CompVersions.h).
// Takes are made as in test_k123_takes (three loop passes of one bar, one constant level per pass), then kept
// as named comps, switched, undone, saved, cleaned up (removeUnused) and flattened.
#include <algorithm>
#include <cmath>
#include <string>
#include <tuple>
#include <vector>
#include "../src/core/Arrangements.h"
#include "../src/core/Document.h"
#include "../src/core/Project.h"
#include "../src/core/Song.h"
#include "../src/engine/AudioRecord.h"
#include "../src/engine/ClipOps.h"
#include "../src/engine/CompVersions.h"
#include "../src/engine/PlaylistTools.h"
#include "../src/engine/TakeLanes.h"
#include "Check.h"
#include "Hermetic.h"

using namespace gl;

namespace {

std::string gDir;
constexpr double kSr = 48000;

Song recordedSong(TakeCommitResult* out = nullptr, int earlyBars = 0) {  // earlyBars: pass 1 starts that much before the loop
  Song s = makeEmptySong();
  s.tempo = 120;
  s.mixer[1].input = 0;
  s.mixer[1].inputStereo = true;
  const Tick bar = s.barTicks();
  const double secPerTick = 60.0 / (s.tempo * s.ppq);
  std::vector<RecordedTake> takes;
  for (int p = 0; p < 3; ++p) {
    RecordedTake t;
    t.mixer = s.mixer[1].id;
    t.pass = p;
    t.startTick = static_cast<double>(p == 0 ? bar - earlyBars * bar : bar);
    const auto n = static_cast<size_t>(std::llround(static_cast<double>(bar) * secPerTick * kSr * (p == 2 ? 0.75 : p == 0 ? 1.0 + earlyBars : 1.0)));
    t.L.assign(n, 0.1f * static_cast<float>(p + 1));
    t.R.assign(n, 0.1f * static_cast<float>(p + 1));
    takes.push_back(std::move(t));
  }
  TakeCommitOptions o;
  o.dir = gDir + "/Recorded";
  o.sampleRate = kSr;
  o.lanes = true;
  TakeCommitResult r = commitTakes(s, takes, o);
  if (out) *out = r;
  return s;
}

struct Rec {
  ObjectId group = kNoId;
  int track = 0;
  Tick bar = 0, beat = 0;
};
Rec info(const Song& s, const TakeCommitResult& r) {
  Rec x;
  if (r.clips.empty()) return x;
  x.group = s.clip(r.clips[0])->takeGroup;
  x.track = s.clip(r.clips[0])->track;
  x.bar = s.barTicks();
  x.beat = s.beatTicks();
  return x;
}

// The group's clips without their ids: (track, take, start, length, muted, source position), sorted.
using Row = std::tuple<int, int, Tick, Tick, bool, long long>;
std::vector<Row> rows(const Song& s, ObjectId group) {
  std::vector<Row> v;
  for (const Clip& c : s.playlist)
    if (c.takeGroup == group)
      v.emplace_back(c.track, c.take, c.start, s.clipLength(c), c.muted, std::llround(clipSourceStart(s, c) * 1000.0));
  std::sort(v.begin(), v.end());
  return v;
}

void testNewVersionDuplicates() {
  TakeCommitResult r;
  Song s = recordedSong(&r);
  const Rec x = info(s, r);
  expect(comps::names(s, x.group) == std::vector<std::string>{"Comp 1"} && comps::active(s, x.group) == 0 && !comps::find(s, x.group),
         "new_version_duplicates: a group without versions has one, Comp 1");
  const auto before = rows(s, x.group);
  const auto snap = comps::snapshot(s, x.group);
  expect(!snap.empty() && comps::anchor(s, x.group) == x.bar, "new_version_duplicates: the comp's pieces, from the anchor (bar 2)");
  const int i = comps::addVersion(s, x.group);
  expect(i == 1 && comps::names(s, x.group) == std::vector<std::string>{"Comp 1", "Comp 2"} && comps::active(s, x.group) == 1,
         "new_version_duplicates: New comp version adds Comp 2 and makes it active");
  const TakeComps* e = comps::find(s, x.group);
  expect(e && e->versions.size() == 2 && e->versions[0].pieces == snap && e->versions[1].pieces == snap,
         "new_version_duplicates: both versions hold the comp as it played");
  expect(rows(s, x.group) == before, "new_version_duplicates: the clips do not change");
  comps::addVersion(s, x.group);
  expect(comps::newName(s, x.group) == "Comp 4" && comps::names(s, x.group).size() == 3, "new_version_duplicates: the next name is the lowest free");
}

void testSwitchRoundTrip() {
  TakeCommitResult r;
  Song s = recordedSong(&r);
  const Rec x = info(s, r);
  const auto original = rows(s, x.group);
  comps::addVersion(s, x.group);
  takes::compRange(s, x.track, 0, x.bar + x.beat, x.bar + 2 * x.beat);  // Comp 2: take 1 (index 0) over beat 2
  const auto comp2 = rows(s, x.group);
  expect(takes::playingTake(s, x.track, x.bar + x.beat + 10) == 0, "switch_round_trip: Comp 2 plays take 1 over beat 2");
  const comps::SwitchResult a = comps::switchTo(s, x.group, 0);
  expect(a.changed && a.missing == 0 && comps::active(s, x.group) == 0, "switch_round_trip: switching to Comp 1 changes the clips");
  expect(rows(s, x.group) == original, "switch_round_trip: Comp 1 gives the original clips exactly");
  comps::switchTo(s, x.group, 1);
  expect(rows(s, x.group) == comp2, "switch_round_trip: and back to Comp 2 its clips exactly");
  expect(comps::step(s, x.group, +1) && comps::active(s, x.group) == 0 && rows(s, x.group) == original, "switch_round_trip: next wraps to Comp 1");
  expect(comps::step(s, x.group, -1) && comps::active(s, x.group) == 1 && rows(s, x.group) == comp2, "switch_round_trip: previous wraps to Comp 2");
  expect(!comps::switchTo(s, x.group, 1).changed, "switch_round_trip: the active version again: no change");
  expect(!comps::switchTo(s, x.group, 7).changed && !comps::switchTo(s, x.group, -1).changed, "switch_round_trip: no such version: no change");
}

void testOneUndoStep() {
  TakeCommitResult r;
  Document doc;
  doc.reset(recordedSong(&r));
  const Rec x = info(doc.song(), r);
  doc.editSong("new comp version", [&](Song& s) { comps::addVersion(s, x.group); });
  doc.editSong("comp takes", [&](Song& s) { takes::compRange(s, x.track, 0, x.bar + x.beat, x.bar + 2 * x.beat); });
  const Song before = doc.song();
  doc.editSong("switch comp version", [&](Song& s) { comps::switchTo(s, x.group, 0); });
  expect(!(doc.song() == before), "one_undo_step: the switch changed the song");
  doc.undo();
  expect(doc.song().playlist == before.playlist && doc.song().takeComps == before.takeComps, "one_undo_step: one undo puts clips and versions back");
}

void testRemoveUnusedKeepsVersions() {
  TakeCommitResult r;
  Song s = recordedSong(&r);
  const Rec x = info(s, r);
  const int newest = takes::playingTake(s, x.track, x.bar + x.beat + 10);
  comps::addVersion(s, x.group);
  takes::compRange(s, x.track, 0, x.bar + x.beat, x.bar + 2 * x.beat);
  const int removed = takes::removeUnused(s, x.group);
  expect(removed > 0, "remove_unused_keeps_versions: takes no version uses are removed");
  comps::switchTo(s, x.group, 0);
  expect(takes::playingTake(s, x.track, x.bar + x.beat + 10) == newest, "remove_unused_keeps_versions: Comp 1's take over beat 2 still has its audio");
  comps::switchTo(s, x.group, 1);
  expect(takes::playingTake(s, x.track, x.bar + x.beat + 10) == 0, "remove_unused_keeps_versions: and Comp 2's");
  // Without versions the rule is unchanged: every muted clip goes.
  Song plain = recordedSong(&r);
  takes::removeUnused(plain, x.group);
  bool anyMuted = false;
  for (const Clip& c : plain.playlist) anyMuted = anyMuted || (c.takeGroup == x.group && c.muted);
  expect(!anyMuted, "remove_unused_keeps_versions: one version: every muted clip is removed, as before");
}

void testFlattenDropsVersionsUndo() {
  TakeCommitResult r;
  Document doc;
  doc.reset(recordedSong(&r));
  const Rec x = info(doc.song(), r);
  doc.editSong("new comp version", [&](Song& s) { comps::addVersion(s, x.group); });
  const Song before = doc.song();
  std::string err;
  doc.editSong("flatten comp", [&](Song& s) { takes::flatten(s, x.group, gDir + "/Recorded", &err); });
  expect(err.empty() && doc.song().takeComps.empty(), ("flatten_drops_versions_undo: flatten removes the group's versions in the same step " + err).c_str());
  doc.undo();
  expect(doc.song().takeComps == before.takeComps && doc.song().playlist == before.playlist, "flatten_drops_versions_undo: one undo brings them back");
}

void testMoveGroupThenSwitch() {
  TakeCommitResult r;
  Song s = recordedSong(&r);
  const Rec x = info(s, r);
  comps::addVersion(s, x.group);
  takes::compRange(s, x.track, 0, x.bar + x.beat, x.bar + 2 * x.beat);
  comps::switchTo(s, x.group, 0);
  for (Clip& c : s.playlist)
    if (c.takeGroup == x.group) c.start += x.bar;  // the whole group a bar later
  comps::switchTo(s, x.group, 1);
  expect(takes::playingTake(s, x.track, 2 * x.bar + x.beat + 10) == 0 && takes::playingTake(s, x.track, x.bar + x.beat + 10) == -1,
         "move_group_then_switch: Comp 2's piece moved with the group");
}

void testMissingAudioPartial() {
  TakeCommitResult r;
  Song s = recordedSong(&r);
  const Rec x = info(s, r);
  comps::addVersion(s, x.group);
  takes::compRange(s, x.track, 0, x.bar + x.beat, x.bar + 2 * x.beat);
  comps::switchTo(s, x.group, 0);
  s.playlist.erase(std::remove_if(s.playlist.begin(), s.playlist.end(), [&](const Clip& c) { return c.takeGroup == x.group && c.take == 0; }),
                   s.playlist.end());  // take 1 deleted
  const comps::SwitchResult sw = comps::switchTo(s, x.group, 1);
  expect(sw.changed && sw.missing == 1, "missing_audio_partial: the switch reports Comp 2's piece without audio");
  expect(takes::playingTake(s, x.track, x.bar + x.beat + 10) == -1, "missing_audio_partial: that section stays silent");
  expect(takes::playingTake(s, x.track, x.bar + 2 * x.beat + 10) >= 0, "missing_audio_partial: the rest of Comp 2 plays");
}

void testNamesRenameRemove() {
  TakeCommitResult r;
  Song s = recordedSong(&r);
  const Rec x = info(s, r);
  comps::addVersion(s, x.group);
  comps::addVersion(s, x.group);  // Comp 1, Comp 2, Comp 3 (active)
  expect(comps::rename(s, x.group, 1, "Verse take"), "rename: a version gets another name");
  expect(!comps::rename(s, x.group, 0, "Verse take") && !comps::rename(s, x.group, 0, "") && !comps::rename(s, x.group, 9, "X"),
         "rename: a used or empty name, or no such version, is refused");
  expect(comps::remove(s, x.group, 2) && comps::names(s, x.group) == std::vector<std::string>{"Comp 1", "Verse take"} && comps::active(s, x.group) == 1,
         "remove: deleting the active last version switches to the one before it");
  expect(comps::remove(s, x.group, 0) && !comps::find(s, x.group) && comps::names(s, x.group) == std::vector<std::string>{"Comp 1"},
         "remove: one version left: the entry goes (the group has one comp again)");
  expect(!comps::remove(s, x.group, 0), "remove: never the last one");
  comps::addVersion(s, x.group);
  expect(comps::drop(s, x.group) && s.takeComps.empty(), "drop: the group's versions go");
  comps::addVersion(s, x.group);
  s.playlist.erase(std::remove_if(s.playlist.begin(), s.playlist.end(), [&](const Clip& c) { return c.takeGroup == x.group; }), s.playlist.end());
  expect(comps::prune(s) == 1 && s.takeComps.empty(), "prune: a deleted group's versions go");
}

void testSaveLoadRoundTrip() {
  TakeCommitResult r;
  Song s = recordedSong(&r);
  const Rec x = info(s, r);
  const Json plain = songToJson(s, false);
  expect(!plain.find("takeComps"), "save_load_round_trip: no versions: no takeComps key (older files save the same)");
  comps::addVersion(s, x.group);
  takes::compRange(s, x.track, 0, x.bar + x.beat, x.bar + 2 * x.beat);
  comps::rename(s, x.group, 1, "Comp \"B\"");
  Song back;
  std::string err;
  expect(songFromJson(songToJson(s), back, &err), ("save_load_round_trip: loads " + err).c_str());
  expect(back.takeComps == s.takeComps && back.takeComps.size() == 1, "save_load_round_trip: the versions come back");
  Song old;
  expect(songFromJson(plain, old, &err) && old.takeComps.empty(), "save_load_round_trip: an older file loads without versions");
  // Bad entries are dropped, never trusted.
  Json j = songToJson(s);
  Json bad = Json::makeObject();
  bad.object["group"] = Json::makeNumber(0);
  j.object["takeComps"].array.push_back(bad);
  Song b2;
  expect(songFromJson(j, b2, &err) && b2.takeComps.size() == 1, "save_load_round_trip: an entry without a group or versions is dropped");
}

// Review (12-21): the anchor a version is kept against does not move when the take it came from goes or the tempo changes.
void testFirstPassStartsEarlier() {
  // Recording started a bar before the loop: pass 1 begins at bar 1, passes 2 and 3 at the loop start (bar 2).
  TakeCommitResult r;
  Song s = recordedSong(&r, 1);
  const Rec x = info(s, r);
  comps::addVersion(s, x.group);
  takes::compRange(s, x.track, 1, x.bar + x.beat, x.bar + 2 * x.beat);  // Comp 2: take 2 over beat 2
  comps::switchTo(s, x.group, 0);
  s.playlist.erase(std::remove_if(s.playlist.begin(), s.playlist.end(), [&](const Clip& c) { return c.takeGroup == x.group && c.take == 0; }),
                   s.playlist.end());  // take 1, the one that began first, deleted
  const Json j = songToJson(s);
  Song back;
  std::string err;
  expect(songFromJson(j, back, &err) && back.takeComps == s.takeComps, "first_pass_earlier: the takes' starts are saved");
  comps::switchTo(back, x.group, 1);
  expect(takes::playingTake(back, x.track, x.bar + x.beat + 10) == 1 && takes::playingTake(back, x.track, x.bar + 10) == 2,
         "first_pass_earlier: with take 1 deleted, Comp 2 still plays take 2 over beat 2 (not a bar later)");
}

void testTempoChangeKeepsVersions() {
  TakeCommitResult r;
  Song s = recordedSong(&r);
  const Rec x = info(s, r);
  comps::addVersion(s, x.group);
  takes::compRange(s, x.track, 0, x.bar + x.beat, x.bar + 2 * x.beat);
  const Tick at = comps::anchor(s, x.group);
  s.tempo = 150;  // while the takes are cut into pieces
  expect(comps::anchor(s, x.group) == at, "tempo_change: the anchor stays where the recording starts");
  comps::switchTo(s, x.group, 0);
  comps::switchTo(s, x.group, 1);
  expect(takes::playingTake(s, x.track, x.bar + x.beat + 10) == 0 && takes::playingTake(s, x.track, x.bar + 10) == 2,
         "tempo_change: Comp 2's piece is still over beat 2");
}

void testArrangementCopyHasItsOwnVersions() {
  TakeCommitResult r;
  Song s = recordedSong(&r);
  const Rec x = info(s, r);
  comps::addVersion(s, x.group);
  takes::compRange(s, x.track, 0, x.bar + x.beat, x.bar + 2 * x.beat);  // Comp 2 plays, in both arrangements
  const int b = addArrangement(s, "B", true);
  comps::switchTo(s, x.group, 0);  // arrangement A back to Comp 1
  selectArrangement(s, b);
  const std::vector<ObjectId> g = takes::groupsOn(s, x.track);
  expect(g.size() == 1 && g[0] != x.group, "arrangement_copy: the copied takes are a group of their own");
  expect(!g.empty() && comps::names(s, g[0]).size() == 2 && comps::active(s, g[0]) == 1 && takes::playingTake(s, x.track, x.bar + x.beat + 10) == 0,
         "arrangement_copy: B still plays its Comp 2, and says so");
  comps::prune(s);
  selectArrangement(s, 0);
  expect(comps::names(s, x.group).size() == 2 && comps::active(s, x.group) == 0, "arrangement_copy: prune keeps the versions of the arrangement not on screen");
}

void testCopiedClipsHaveTheirOwnVersions() {
  TakeCommitResult r;
  Song s = recordedSong(&r);
  const Rec x = info(s, r);
  comps::addVersion(s, x.group);
  takes::compRange(s, x.track, 0, x.bar + x.beat, x.bar + 2 * x.beat);
  std::vector<Clip> copies;
  for (const Clip& c : s.playlist)
    if (c.takeGroup == x.group) copies.push_back(c);
  pltools::regroupCopies(s, copies);  // what Paste, Duplicate and a copy drag do
  ObjectId g = kNoId;
  for (Clip& c : copies) c.id = s.allocateId(), c.start += 4 * x.bar, g = c.takeGroup, s.playlist.push_back(c);
  comps::switchTo(s, x.group, 0);
  expect(takes::playingTake(s, x.track, 5 * x.bar + x.beat + 10) == 0, "copied_clips: switching the original leaves the copy playing its comp");
  expect(g != x.group && comps::names(s, g).size() == 2 && comps::active(s, g) == 1, "copied_clips: the copy has the versions too");
  comps::switchTo(s, g, 0);
  expect(takes::playingTake(s, x.track, 5 * x.bar + x.beat + 10) == 2, "copied_clips: and switches by itself");
}

void testCommandsAndLabels() {
  TakeCommitResult r;
  Song s = recordedSong(&r);
  const Rec x = info(s, r);
  comps::addVersion(s, x.group);
  s.takeComps.insert(s.takeComps.begin(), TakeComps{x.group + 100000, 0, {CompVersion{"Comp 1", {}}, CompVersion{"Comp 2", {}}}, {}});
  expect(comps::stepGroup(s, {}) == x.group, "commands: Next comp version skips a group with no clips here");
  expect(comps::stepGroup(s, {r.clips[0]}) == x.group, "commands: a selected take's group");
  comps::addVersion(s, x.group);
  expect(s.takeComps.size() == 1, "commands: a new version drops the entries of deleted groups");
  expect(!comps::locked(s, x.group), "locked: an open track");
  s.tracks[static_cast<size_t>(x.track)].locked = true;
  expect(comps::locked(s, x.group) && comps::stepGroup(s, {}) == kNoId, "locked: a locked track's versions stay as they are");
  // the label's bar with a meter change: 3/4 from the start, the takes at bar 2 of 4/4 = tick 384 = bar 2 and a beat
  Marker m;
  m.pos = 0;
  m.timeSigNum = 3, m.timeSigDen = 4;
  expect(comps::firstBar(s, x.group) == 2, "label: bar 2");
  s.markers.push_back(m);
  for (Clip& c : s.playlist) c.start += 2 * x.bar;  // tick 1152 = bar 5 in 3/4 (bar 4 in 4/4)
  expect(comps::firstBar(s, x.group) == 5, "label: the bar with the song's meter change");
}

void testCopyOneTake() {
  TakeCommitResult r;
  Song s = recordedSong(&r);
  std::vector<Clip> one = {*s.clip(r.clips[2])};
  comps::copyGroups(s, one);
  expect(one[0].takeGroup == kNoId, "copied_clips: one take alone is a plain clip");
}

}  // namespace

int main() {
  gDir = gl::test::hermeticTestEnv("k358_comps");
  testNewVersionDuplicates();
  testSwitchRoundTrip();
  testOneUndoStep();
  testRemoveUnusedKeepsVersions();
  testFlattenDropsVersionsUndo();
  testMoveGroupThenSwitch();
  testMissingAudioPartial();
  testNamesRenameRemove();
  testSaveLoadRoundTrip();
  testFirstPassStartsEarlier();
  testTempoChangeKeepsVersions();
  testArrangementCopyHasItsOwnVersions();
  testCopiedClipsHaveTheirOwnVersions();
  testCommandsAndLabels();
  testCopyOneTake();
  return finish();
}
