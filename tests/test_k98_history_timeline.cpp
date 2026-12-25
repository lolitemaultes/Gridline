// Gridline — K-98: Project History Timeline & Checkpoints tests.
#include <cstdio>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Document.h"
#include "core/HistoryTimeline.h"
#include "core/Json.h"
#include "core/Project.h"

using namespace gl;
using namespace gl::history;

namespace {

void testEmptyProjectByteIdentity() {
  Song s = makeEmptySong();
  const std::string before = projectToText(s);
  expect(before.find("historyCheckpoints") == std::string::npos,
         "empty-project byte-identity: no historyCheckpoints key written when empty");

  Song loaded;
  std::string err;
  expect(loadProjectText(before, "", loaded, &err), "empty-project byte-identity: loads cleanly");
  expect(loaded.historyCheckpoints.empty(), "empty-project byte-identity: checkpoints remain empty");
  const std::string after = projectToText(loaded);
  expect(before == after, "empty-project byte-identity: round-trip text is byte-identical");
}

void testCheckpointCaptureAndRoundTrip() {
  Document doc(makeEmptySong());
  doc.editSong("set tempo", [](Song& s) { s.tempo = 120.0; });
  const ObjectId ch1 = doc.addChannel("Lead", "gl.synth");
  const ObjectId ch2 = doc.addChannel("Bass", "gl.synth");
  const ObjectId pat = doc.song().patterns[0].id;
  doc.setNotes(pat, ch1, {Note(0, 96, 60, 100), Note(96, 96, 64, 96), Note(192, 96, 67, 105)}, "add lead notes");
  doc.setNotes(pat, ch2, {Note(0, 192, 36, 110)}, "add bass notes");
  doc.addClip(pat, 0, 0, 384);

  expect(saveCheckpoint(doc, "Verse Draft", "2026-11-25T12:00:00Z"), "checkpoint: save succeeds");
  // K-538: the undo step names the checkpoint (the name was read after the checkpoint had been moved away).
  expect(doc.history().undoLabel() == "save checkpoint: Verse Draft", ("checkpoint: the undo step names it (" + doc.history().undoLabel() + ")").c_str());
  expect(doc.song().historyCheckpoints.size() == 1, "checkpoint: stored in Song::historyCheckpoints");
  const HistoryCheckpoint& cp = doc.song().historyCheckpoints[0];
  expect(!cp.id.empty(), "checkpoint: non-empty id");
  expect(cp.name == "Verse Draft", "checkpoint: preserves name");
  expect(cp.timestampIso == "2026-11-25T12:00:00Z", "checkpoint: preserves ISO timestamp");
  expect(cp.channelCount == 2 && cp.patternCount == 1 && cp.clipCount == 1 && cp.noteCount == 4,
         "checkpoint: accurate stats counts");
  expect(!cp.snapshotJson().empty(), "checkpoint: snapshotJson populated");
  expect(cp.snapshotJson().find("historyCheckpoints") == std::string::npos,
         "checkpoint: snapshotJson does not nest checkpoints recursively");

  // Full JSON round-trip with checkpoint present.
  const std::string saved = projectToText(doc.song());
  expect(saved.find("\"historyCheckpoints\"") != std::string::npos, "json round-trip: writes historyCheckpoints");
  Song reloaded;
  std::string err;
  expect(loadProjectText(saved, "", reloaded, &err), "json round-trip: reloads cleanly");
  expect(reloaded == doc.song(), "json round-trip: full song + checkpoints equal");
  expect(reloaded.historyCheckpoints.size() == 1 && reloaded.historyCheckpoints[0] == cp,
         "json round-trip: checkpoint fields identical");
}

void testDiffSummaryAccuracy() {
  Document doc(makeEmptySong());
  doc.editSong("set tempo", [](Song& s) { s.tempo = 120.0; });
  const Song base = doc.song();

  expect(diffSummary(base, base) == "No differences", "diffSummary: identical songs report No differences");

  const ObjectId c1 = doc.addChannel("Lead", "gl.synth");
  const ObjectId c2 = doc.addChannel("Pad", "gl.synth");
  const ObjectId pat = doc.song().patterns[0].id;
  std::vector<Note> notes;
  for (int i = 0; i < 14; ++i) notes.push_back(Note(i * 24, 24, 60 + (i % 12), 100));
  doc.setNotes(pat, c1, notes, "add melody notes");
  doc.editSong("set tempo", [](Song& s) { s.tempo = 128.0; });
  doc.addClip(pat, 0, 0, 384);
  doc.addClip(pat, 1, 384, 384);
  doc.addClip(pat, 2, 768, 384);
  (void)c2;

  const std::string d = diffSummary(base, doc.song());
  std::printf("# diffSummary: %s\n", d.c_str());
  expect(d.find("+2 channels") != std::string::npos, "diffSummary: reports +2 channels");
  expect(d.find("+14 notes") != std::string::npos, "diffSummary: reports +14 notes");
  expect(d.find("tempo 120 -> 128 BPM") != std::string::npos, "diffSummary: reports tempo 120 -> 128 BPM");
  expect(d.find("+3 clips") != std::string::npos, "diffSummary: reports +3 clips");

  // Reverse diff reports negative deltas.
  const std::string rev = diffSummary(doc.song(), base);
  expect(rev.find("-2 channels") != std::string::npos && rev.find("-14 notes") != std::string::npos &&
             rev.find("tempo 128 -> 120 BPM") != std::string::npos && rev.find("-3 clips") != std::string::npos,
         "diffSummary: reverse diff reports negative counts and reversed tempo");
}

void testSingleUndoStepCheckpointRestore() {
  Document doc(makeEmptySong());
  doc.editSong("set tempo", [](Song& s) { s.tempo = 115.0; });
  const ObjectId ch = doc.addChannel("Keys", "gl.synth");
  const ObjectId pat = doc.song().patterns[0].id;
  doc.setNotes(pat, ch, {Note(0, 96, 60, 100), Note(96, 96, 67, 100)}, "add notes");
  saveCheckpoint(doc, "Milestone A", "2026-11-25T13:00:00Z");
  const std::string cpAId = doc.song().historyCheckpoints[0].id;

  // Make further edits + a second checkpoint.
  doc.editSong("set tempo", [](Song& s) { s.tempo = 136.0; });
  doc.addChannel("Drums", "gl.synth");
  doc.addClip(pat, 0, 0, 384);
  saveCheckpoint(doc, "Milestone B", "2026-11-25T13:10:00Z");

  const size_t posBeforeRestore = doc.history().position();
  const Song preRestoreSong = doc.song();
  expect(doc.song().tempo == 136.0 && doc.song().channels.size() == 2 && doc.song().historyCheckpoints.size() == 2,
         "restore prep: current song has 2 channels, 136 BPM, 2 checkpoints");

  // Restore Milestone A.
  std::string err;
  expect(restoreCheckpoint(doc, cpAId, &err), "restore: succeeds");
  expect(doc.history().position() == posBeforeRestore + 1, "restore: recorded as exactly ONE undo step");
  expect(doc.song().tempo == 115.0 && doc.song().channels.size() == 1 && doc.song().playlist.empty(),
         "restore: song content matches Milestone A");
  expect(doc.song().historyCheckpoints.size() == 2, "restore: preserves all saved checkpoints");

  // Single undo returns to exact pre-restore song without losing any history.
  expect(doc.undo(), "restore undo: single undo succeeds");
  expect(doc.history().position() == posBeforeRestore, "restore undo: returns to exact prior history position");
  expect(doc.song() == preRestoreSong, "restore undo: restores exact pre-restore song");

  // Delete checkpoint is also undoable.
  expect(deleteCheckpoint(doc, cpAId), "delete checkpoint: succeeds");
  expect(doc.song().historyCheckpoints.size() == 1, "delete checkpoint: removed");
  expect(doc.undo() && doc.song().historyCheckpoints.size() == 2, "delete checkpoint: undo brings it back");
}

void testSessionJumpAndCategoryTagging() {
  Document doc(makeEmptySong());
  const ObjectId ch = doc.addChannel("Lead", "gl.synth");
  const ObjectId pat = doc.song().patterns[0].id;
  doc.setNotes(pat, ch, {Note(0, 96, 60, 100)}, "add notes");
  doc.addClip(pat, 0, 0, 384);
  if (doc.song().mixer.size() > 1) {
    const ObjectId mx = doc.song().mixer[1].id;
    doc.routeChannel(ch, mx);
    doc.setSlotPlugin(mx, 0, "gl.reverb");
    doc.editMixerTrack(mx, "rename mixer track", [](MixerTrack& m) { m.name = "Lead Bus"; });
  }
  doc.editSong("set tempo", [](Song& s) { s.tempo = 132.0; });
  saveCheckpoint(doc, "Final Mix", "2026-11-25T14:00:00Z");

  // Category tagging checks.
  expect(classifyEditLabel("add notes") == Domain::Notes, "tag: add notes -> Notes");
  expect(classifyEditLabel("edit step velocity") == Domain::Notes, "tag: step velocity -> Notes");
  expect(classifyEditLabel("add clip") == Domain::Clips, "tag: add clip -> Clips");
  expect(classifyEditLabel("move playlist marker") == Domain::Clips, "tag: playlist marker -> Clips");
  expect(classifyEditLabel("rename mixer track") == Domain::Mixer, "tag: mixer track -> Mixer");
  expect(classifyEditLabel("set mixer send") == Domain::Mixer, "tag: mixer send -> Mixer");
  expect(classifyEditLabel("add channel") == Domain::Plugins, "tag: add channel -> Plugins");
  expect(classifyEditLabel("set effect slot") == Domain::Plugins, "tag: effect slot -> Plugins");
  expect(classifyEditLabel("set tempo") == Domain::Project, "tag: set tempo -> Project");
  expect(classifyEditLabel("save checkpoint: v1") == Domain::Checkpoints, "tag: checkpoint -> Checkpoints");

  // Timestamps populated on every live undo entry.
  const UndoStack& h = doc.history();
  expect(h.size() >= 6, "session timeline: has at least 6 undo steps");
  bool allStamped = true;
  for (size_t i = 0; i < h.size(); ++i) {
    if (h.timestampAt(i) <= 0) allStamped = false;
  }
  expect(allStamped, "session timeline: every undo step has a valid timestamp");

  // Filter queries.
  const auto allEntries = buildSessionTimeline(doc, Domain::All);
  const auto cpEntries = buildSessionTimeline(doc, Domain::Checkpoints);
  const auto noteEntries = buildSessionTimeline(doc, Domain::Notes);
  const auto clipEntries = buildSessionTimeline(doc, Domain::Clips);
  const auto mixerEntries = buildSessionTimeline(doc, Domain::Mixer);
  expect(cpEntries.size() == 1 && cpEntries[0].isCheckpoint, "timeline filter: Checkpoints returns only checkpoints");
  expect(!noteEntries.empty() && noteEntries[0].domain == Domain::Notes, "timeline filter: Notes returns note edits");
  expect(!clipEntries.empty() && clipEntries[0].domain == Domain::Clips, "timeline filter: Clips returns clip edits");
  expect(!mixerEntries.empty() && mixerEntries[0].domain == Domain::Mixer, "timeline filter: Mixer returns mixer edits");
  expect(allEntries.size() == h.size() + 2, "timeline filter: All includes checkpoints + start + all steps");

  // Jump-to-index along live undo history.
  const size_t fullPos = h.position();
  doc.jumpTo(2);
  expect(doc.history().position() == 2, "jumpTo(2): cursor moves to index 2");
  expect(doc.song().playlist.empty(), "jumpTo(2): state matches step 2 (before addClip)");
  doc.jumpTo(fullPos);
  expect(doc.history().position() == fullPos, "jumpTo(end): cursor jumps back to latest step");
  expect(doc.song().tempo == 132.0 && doc.song().playlist.size() == 1, "jumpTo(end): latest state restored");
}

// K-566: what an FL Studio import keeps for the exporter is not in a checkpoint: restoring one keeps it (it was dropped).
void testRestoreKeepsImportData() {
  Song s = makeEmptySong();
  s.flOrigin.blobs["proj"] = std::string("an FL project's settings\0\1", 26);
  const FlOrigin origin = s.flOrigin;
  Document doc;
  doc.reset(s);
  saveCheckpoint(doc, "As imported", "2026-12-21T12:00:00Z");
  doc.editSong("set tempo", [](Song& x) { x.tempo = 99.0; });
  std::string err;
  expect(restoreCheckpoint(doc, doc.song().historyCheckpoints.at(0).id, &err) && doc.song().tempo != 99.0, "import data: the checkpoint is restored");
  expect(doc.song().flOrigin == origin, "import data: restoring a checkpoint keeps what the FL Studio import kept");
  expect(doc.undo() && doc.song().tempo == 99.0 && doc.song().flOrigin == origin, "import data: undoing the restore keeps it too");
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k98_history_timeline");
  testEmptyProjectByteIdentity();
  testCheckpointCaptureAndRoundTrip();
  testDiffSummaryAccuracy();
  testSingleUndoStepCheckpointRestore();
  testSessionJumpAndCategoryTagging();
  testRestoreKeepsImportData();
  return finish();
}
