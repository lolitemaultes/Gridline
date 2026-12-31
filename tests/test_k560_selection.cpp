// Gridline — K-560 S0: one rule for the places a piano roll selection holds (core/StepNotes.h): the piano roll's list,
// notes and channel rack steps together. A channel with both, so a place in Pattern::notes would be another note.
//  1. places: found by value, duplicates once each;  2. a chat reference to selected notes;
//  3. selected notes rendered: those notes, and only they are replaced or muted, the steps left play on as they did;
//  4. what tells the app that the list changed from elsewhere, so the selection must follow its notes.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "Check.h"
#include "core/CollabChat.h"
#include "core/Document.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/StepNotes.h"
#include "engine/SourceRender.h"

using namespace gl;
namespace sr = gl::srcrender;

namespace {
struct Fixture {
  Song s = makeEmptySong();
  ObjectId pat = kNoId, ch = kNoId;
};
// Steps at 0, 4 and 8 (key 60) and notes in between: the list is step, note 72, step, note 76, step.
Fixture fixture() {
  Fixture f;
  Channel c;
  c.id = f.ch = f.s.allocateId();
  c.name = "Keys";
  c.plugin = defaultPluginState("gl.synth");
  f.s.channels.push_back(c);
  Pattern q;
  q.id = f.pat = f.s.allocateId();
  q.name = "Part";
  f.s.patterns.assign(1, q);
  Pattern& p = f.s.patterns[0];
  const Tick st = f.s.ticksPerStep(p);
  std::vector<uint8_t> row(static_cast<size_t>(p.stepsPerBar), 0);
  row[0] = row[4] = row[8] = 90;
  p.steps[f.ch] = row;
  p.notes[f.ch] = {Note(2 * st, st, 72, 100), Note(6 * st, st, 76, 101)};
  return f;
}
}  // namespace

int main() {
  const Fixture f = fixture();
  const Tick st = f.s.ticksPerStep(f.s.patterns[0]);
  const std::vector<Note> list = stepnotes::view(f.s, f.pat, f.ch);
  expect(list.size() == 5 && list[1].pitch == 72 && list[3].pitch == 76 && list[2].step, "1: the list: step, note, step, note, step");
  expect(stepnotes::place(list, list[3]) == 3 && stepnotes::place(list, Note(1, 1, 1, 1)) == stepnotes::npos, "1: a note's place; none for a stranger");
  {
    std::vector<Note> twice = {Note(0, 24, 60, 90), Note(0, 24, 60, 100), Note(0, 24, 60, 90)};
    expect(stepnotes::places(twice, {twice[1]}) == std::set<size_t>{1}, "1: of notes alike in place, the very same one");
    expect(stepnotes::places(twice, {twice[0], twice[2]}) == (std::set<size_t>{0, 2}), "1: twins are found once each");
    Note louder = twice[1];
    louder.velocity = 20;
    expect(stepnotes::places(twice, {louder}).size() == 1, "1: a note whose velocity changed is still found");
    expect(stepnotes::places(twice, {Note(24, 24, 60, 90)}).empty(), "1: one that is gone is not");
  }
  {
    const ChatAttachment one = makeNotesAttachment(f.s, f.pat, f.ch, {3});
    expect(one.count == 1 && one.tick0 == 6 * st && one.pitchLo == 76 && one.pitchHi == 76, "2: a chat reference to the selected note is that note");
    const ChatAttachment step = makeNotesAttachment(f.s, f.pat, f.ch, {2});
    expect(step.count == 1 && step.tick0 == 4 * st && step.pitchLo == 60, "2: and to a selected rack step, that step");
    expect(resolveChatAttachment(f.s, step).exists, "2: which is found again");
    const ChatAttachment all = makeNotesAttachment(f.s, f.pat, f.ch, {});
    expect(all.count == 5, "2: nothing selected: all five");
  }
  {
    const sr::Source src = sr::notesSource(f.pat, f.ch, {3});
    sr::Options o = sr::defaultOptions(src);
    o.sampleRate = 48000;
    const sr::Output out = sr::render(f.s, src, o);
    expect(out.error.empty() && out.rootNote == 76, "3: rendering the selected note renders it");
    const sr::Source stepSrc = sr::notesSource(f.pat, f.ch, {2});
    const sr::Output so = sr::render(f.s, stepSrc, o);
    expect(so.error.empty() && so.rootNote == 60 && so.start == 4 * st, "3: and a selected rack step, that step");

    Document doc(f.s);
    sr::PlaceOptions po;
    po.dest = sr::Dest::Replace;
    sr::Placed r;
    doc.editSong("render", [&](Song& x) { r = sr::place(x, src, out, "k560.wav", po); });
    const std::vector<Note> left = stepnotes::view(doc.song(), f.pat, f.ch);
    std::vector<Note> want = list;
    want.erase(want.begin() + 3);
    expect(r.error.empty() && left == want, "3: replaced in place: only that note leaves, the steps and the other note stay");
    bool stillSteps = true;
    for (const Note& n : left)
      if (n.pitch == 60) stillSteps = stillSteps && stepnotes::playsAsStep(doc.song(), *doc.song().pattern(f.pat), n);
    expect(stillSteps, "3: the steps still play as steps");
    doc.undo();
    expect(doc.song() == f.s, "3: one undo gives the steps and notes back");

    // A rack step among the selected notes: rendered with them, and it leaves the row with them.
    const sr::Source both = sr::notesSource(f.pat, f.ch, {2, 3});
    const sr::Output bo = sr::render(f.s, both, o);
    expect(bo.error.empty() && bo.start == 4 * st && bo.rootNote == 60, "3: a step and a note selected: both render, from the step on");
    doc.editSong("render", [&](Song& x) { r = sr::place(x, both, bo, "k560.wav", po); });
    want = {list[0], list[1], list[4]};
    expect(r.error.empty() && stepnotes::view(doc.song(), f.pat, f.ch) == want, "3: replaced in place: the step and the note leave, the rest stays");
    doc.undo();
    expect(doc.song() == f.s, "3: one undo gives them back, the step as a rack step");

    po.dest = sr::Dest::OneShot;
    po.muteSource = true;
    doc.editSong("render", [&](Song& x) { r = sr::place(x, src, out, "k560.wav", po); });
    int muted = 0;
    bool right = false;
    for (const Note& n : stepnotes::view(doc.song(), f.pat, f.ch))
      if (n.muted) ++muted, right = n.pitch == 76;
    expect(r.error.empty() && muted == 1 && right, "3: muting the source mutes that note only");
  }
  {
    Document doc(f.s);
    const uint64_t was = stepnotes::edits();
    doc.editPattern(f.pat, "rack", [&](Pattern& p) { p.steps[f.ch][0] = 0; });
    expect(stepnotes::edits() == was, "4: a change from elsewhere is not the piano roll's");
    expect(stepnotes::places(stepnotes::view(doc.song(), f.pat, f.ch), {list[3]}) == std::set<size_t>{2}, "4: the selected note is found at its new place");
    stepnotes::write(doc, f.pat, f.ch, {list[1]}, "edit");
    expect(stepnotes::edits() == was + 1, "4: the piano roll's own edit is counted");
  }
  return finish();
}
