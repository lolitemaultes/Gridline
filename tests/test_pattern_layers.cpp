// Gridline — Hierarchical Patterns / Nested Pattern Layers tests.
// Covers: independent per-pattern layer mute, global Channel::muted priority,
// custom layer name/colour isolation, automation filtering & non-overlap,
// removePatternLayer preserving channels/instruments, removePattern deleting
// parent + child clips, clonePattern preserving layer metadata, and save/load.
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/PatternAutomation.h"
#include "core/Project.h"
#include "engine/PlaylistTools.h"
#include "engine/Program.h"

namespace fs = std::filesystem;
using namespace gl;

namespace {

int gTests = 0;

void testIndependentLayerMute() {
  Document d(makeEmptySong());
  const ObjectId kick = d.addChannel("Kick", "gl.sampler");
  const ObjectId snare = d.addChannel("Snare", "gl.sampler");
  const ObjectId patA = d.addPattern("Pattern A");
  const ObjectId patB = d.addPattern("Pattern B");

  d.setStep(patA, kick, 0, 100);
  d.setStep(patA, snare, 4, 100);
  d.setStep(patB, kick, 0, 100);

  // Mute Kick only in Pattern A.
  expect(d.setPatternLayerMuted(patA, kick, true), "mute kick in A");
  expect(d.song().pattern(patA)->isLayerMuted(kick), "kick muted in A");
  expect(!d.song().pattern(patA)->isLayerMuted(snare), "snare still unmuted in A");
  expect(!d.song().pattern(patB)->isLayerMuted(kick), "kick still unmuted in B");
  expect(!d.song().channel(kick)->muted, "global channel mute untouched");

  // Compiled events respect per-pattern mute.
  expect(compilePatternChannel(d.song(), *d.song().pattern(patA), kick).empty(), "muted layer emits no notes in A");
  expect(!compilePatternChannel(d.song(), *d.song().pattern(patA), snare).empty(), "unmuted layer emits notes in A");
  expect(!compilePatternChannel(d.song(), *d.song().pattern(patB), kick).empty(), "kick still emits notes in B");

  // Undo/redo restores mute state.
  expect(d.undo(), "undo mute");
  expect(!d.song().pattern(patA)->isLayerMuted(kick), "kick unmuted after undo");
  expect(!compilePatternChannel(d.song(), *d.song().pattern(patA), kick).empty(), "kick emits notes after undo");
  expect(d.redo(), "redo mute");
  expect(d.song().pattern(patA)->isLayerMuted(kick), "kick muted after redo");

  // Global channel mute remains independent and takes priority.
  d.editChannel(kick, "global mute", [](Channel& c) { c.muted = true; });
  expect(d.setPatternLayerMuted(patA, kick, false), "unmute layer A while channel globally muted");
  expect(!d.song().pattern(patA)->isLayerMuted(kick), "layer A is unmuted");
  expect(d.song().channel(kick)->muted, "global channel mute is NOT overridden by layer unmute");
  ++gTests;
}

void testNameAndColorIsolation() {
  Document d(makeEmptySong());
  const ObjectId kick = d.addChannel("Kick", "gl.sampler");
  const Rgb origColor = d.song().channel(kick)->color;
  const ObjectId patA = d.addPattern("Pattern A");
  const ObjectId patB = d.addPattern("Pattern B");

  expect(d.setPatternLayerName(patA, kick, "Punch Kick"), "set custom layer name");
  expect(d.setPatternLayerColor(patA, kick, 0xE05A47, true), "set custom layer colour");

  expect(d.song().pattern(patA)->layerName(kick, "Kick") == "Punch Kick", "A shows custom name");
  expect(d.song().pattern(patA)->layerColor(kick, origColor) == 0xE05A47, "A shows custom colour");
  expect(d.song().pattern(patB)->layerName(kick, "Kick") == "Kick", "B inherits channel name");
  expect(d.song().channel(kick)->name == "Kick", "channel name untouched");
  expect(d.song().channel(kick)->color == origColor, "channel colour untouched");

  // Resetting clears the override map entry cleanly.
  d.setPatternLayerName(patA, kick, "");
  d.setPatternLayerColor(patA, kick, 0, false);
  expect(d.song().pattern(patA)->layerMeta.count(kick) == 0, "default metadata entry pruned");
  ++gTests;
}

void testAutomationFilteringAndNoOverlap() {
  Document d(makeEmptySong());
  const ObjectId kick = d.addChannel("Kick", "gl.sampler");
  const ObjectId bass = d.addChannel("Bass", "gl.sampler");
  const ObjectId pat = d.addPattern("Main");

  d.editPattern(pat, "add autos", [&](Pattern& p) {
    setPatternLane(p, kick, 0, {{0, 0.2f}, {480, 0.8f}});
    setPatternLane(p, bass, 0, {{0, 0.1f}, {480, 0.9f}});
  });

  // Child clip targeting Kick only emits Kick automation.
  d.editSong("add child clip", [&](Song& s) {
    Clip c = pltools::makeClip(s, {ClipKind::Pattern, pat, kick}, 0, 0);
    c.id = s.allocateId();
    s.playlist.push_back(c);
  });
  auto lanes = patternAutomationLanes(d.song());
  expect(lanes.size() == 1 && lanes[0].owner == kick, "child clip emits only its channel automation");

  // Muting the Kick layer silences Kick automation too.
  d.setPatternLayerMuted(pat, kick, true);
  expect(patternAutomationLanes(d.song()).empty(), "muted layer silences automation");
  expect(singlePatternLanes(*d.song().pattern(pat), 480, 0, 0, 0, kick).empty(), "singlePatternLanes respects layer mute");
  d.setPatternLayerMuted(pat, kick, false);

  // Overlapping parent + child clip targeting same parameter never overlap (no double trigger).
  d.editSong("add overlapping parent clip", [&](Song& s) {
    Clip p = pltools::makeClip(s, {ClipKind::Pattern, pat, kNoId}, 1, 240);
    p.id = s.allocateId();
    s.playlist.push_back(p);
  });
  auto overlapLanes = patternAutomationLanes(d.song());
  for (const auto& l : overlapLanes) {
    for (size_t i = 0; i + 1 < l.inst.size(); ++i)
      expect(l.inst[i].end <= l.inst[i + 1].start, "automation instances never overlap");
  }
  ++gTests;
}

void testDeleteSeparationAndUndo() {
  Document d(makeEmptySong());
  const ObjectId kick = d.addChannel("Kick", "gl.sampler");
  const ObjectId snare = d.addChannel("Snare", "gl.sampler");
  const ObjectId pat = d.addPattern("Beat");
  d.setStep(pat, kick, 0, 100);
  d.setStep(pat, snare, 4, 100);
  d.setPatternLayerName(pat, kick, "Main Kick");
  d.editPattern(pat, "add kick auto", [&](Pattern& p) { setPatternLane(p, kick, 0, {{0, 0.5f}}); });
  d.editSong("place clips", [&](Song& s) {
    Clip parent = pltools::makeClip(s, {ClipKind::Pattern, pat, kNoId}, 0, 0);
    parent.id = s.allocateId();
    s.playlist.push_back(parent);
    Clip child = pltools::makeClip(s, {ClipKind::Pattern, pat, kick}, 1, 0);
    child.id = s.allocateId();
    s.playlist.push_back(child);
  });

  // Deleting the Kick layer leaves the Kick channel, Snare layer, and parent clip intact.
  expect(d.removePatternLayer(pat, kick), "removePatternLayer succeeds");
  expect(d.song().channel(kick) != nullptr, "Kick channel preserved after deleting layer");
  expect(d.song().pattern(pat)->steps.count(kick) == 0, "Kick steps removed");
  expect(d.song().pattern(pat)->layerMeta.count(kick) == 0, "Kick layerMeta removed");
  expect(d.song().pattern(pat)->automation.empty(), "Kick automation removed");
  expect(d.song().pattern(pat)->steps.count(snare) == 1, "Snare layer preserved");
  expect(d.song().playlist.size() == 1 && d.song().playlist[0].layerChannel == kNoId, "child clip removed, parent clip kept");

  expect(d.undo(), "undo removePatternLayer");
  expect(d.song().pattern(pat)->steps.count(kick) == 1, "Kick steps restored");
  expect(d.song().pattern(pat)->layerName(kick, "") == "Main Kick", "Kick layerMeta restored");
  expect(d.song().playlist.size() == 2, "child clip restored");

  // Deleting parent pattern deletes parent + child clips, never touches channels.
  expect(d.removePattern(pat), "removePattern succeeds");
  expect(d.song().playlist.empty(), "all clips of deleted pattern removed");
  expect(d.song().channel(kick) != nullptr && d.song().channel(snare) != nullptr, "channels preserved after deleting pattern");
  ++gTests;
}

void testRoundTripPersistenceAndClone() {
  Document d(makeEmptySong());
  const ObjectId kick = d.addChannel("Kick", "gl.sampler");
  const ObjectId pat = d.addPattern("Groove");
  d.setStep(pat, kick, 0, 110);
  d.setPatternLayerName(pat, kick, "Sub Kick");
  d.setPatternLayerColor(pat, kick, 0x3FA38E, true);
  d.setPatternLayerMuted(pat, kick, true);
  d.setPatternExpanded(pat, true);
  d.setPatternShowEmptyLayers(pat, true);
  d.editSong("add child clip", [&](Song& s) {
    Clip c = pltools::makeClip(s, {ClipKind::Pattern, pat, kick}, 0, 480);
    c.id = s.allocateId();
    s.playlist.push_back(c);
  });

  // Clone preserves metadata and flags.
  const ObjectId cloned = d.clonePattern(pat);
  expect(cloned != kNoId, "clonePattern succeeds");
  const Pattern* cp = d.song().pattern(cloned);
  expect(cp->isLayerMuted(kick), "clone preserves muted");
  expect(cp->layerName(kick, "") == "Sub Kick", "clone preserves layer name");
  expect(cp->layerColor(kick, 0) == 0x3FA38E, "clone preserves layer colour");
  expect(cp->expanded && cp->showEmptyLayers, "clone preserves expanded/showEmptyLayers");

  // Save/load JSON round-trip.
  const fs::path tmp = fs::temp_directory_path() / "gl_test_pattern_layers.json";
  std::string err;
  expect(saveProject(tmp.string(), d.song(), &err), "saveProject succeeds");
  Song loaded;
  expect(loadProject(tmp.string(), loaded, &err), "loadProject succeeds");
  fs::remove(tmp);

  const Pattern* lp = loaded.pattern(pat);
  expect(lp != nullptr, "loaded pattern exists");
  expect(lp->isLayerMuted(kick), "loaded preserves layer mute");
  expect(lp->layerName(kick, "") == "Sub Kick", "loaded preserves layer name");
  expect(lp->layerColor(kick, 0) == 0x3FA38E, "loaded preserves layer colour");
  expect(lp->expanded, "loaded preserves expanded");
  expect(lp->showEmptyLayers, "loaded preserves showEmptyLayers");
  expect(loaded.playlist.size() == 1 && loaded.playlist[0].layerChannel == kick, "loaded preserves Clip::layerChannel");

  // Deleting a channel cleans up layerMeta and child clips with undo restore.
  expect(d.removeChannel(kick), "removeChannel succeeds");
  expect(d.song().pattern(pat)->layerMeta.count(kick) == 0, "removeChannel clears layerMeta");
  expect(d.song().playlist.empty(), "removeChannel removes child clips");
  expect(d.undo(), "undo removeChannel");
  expect(d.song().channel(kick) != nullptr, "channel restored");
  expect(d.song().pattern(pat)->isLayerMuted(kick), "layerMeta restored on channel undo");
  expect(d.song().playlist.size() == 1 && d.song().playlist[0].layerChannel == kick, "child clip restored on channel undo");
  ++gTests;
}

}  // namespace

int main() {
  testIndependentLayerMute();
  testNameAndColorIsolation();
  testAutomationFilteringAndNoOverlap();
  testDeleteSeparationAndUndo();
  testRoundTripPersistenceAndClone();
  return finish();
}
