// Gridline — K-477 H3: Fit to chords (ops::fitToChords), pitches worked out by hand.
// The song: C | Am | F | G (one bar each, 4/4, 96 ticks a beat), then a bar with no chord; key C major.
// A melody of eight notes (start, pitch):
//   n0   0 D   (on the beat, over C)      n4  432 C   (off the beat, over Am: a chord tone)
//   n1  48 F   (off the beat, over C)     n5  768 E   (on the beat, over F)
//   n2  72 F#  (off the beat, over C)     n6 1536 C#  (on the beat, no chord: the key C major)
//   n3 384 G   (on the beat, over Am)     n7 1152 G9  (pitch 127, on the beat, over G)
//  1. Keep passing notes: on-beat notes to the nearest chord tone (ties down), off-beat non-chord tones to
//     the key (F stays, F# goes to F), the gap to the key; 5 of 8 moved;
//  2. Nearest chord tone: every note to the nearest chord tone; the gap to the key; 6 of 8 moved;
//  3. Follow the chord's root: by the root's step from C (-6..+5): Am -3, F +5, G -5; the gap stays; 4 of 8;
//  4. only the pitch changes (start, length, velocity, every other field kept); 0 and 127 stay in range;
//  5. the selection: only selected notes move and count; an empty selection means all;
//  6. no chord and no key: nothing moves; a placement offset (songAt) reads the song at the clip's place;
//  7. a bass riff written over C follows C -> F (+5) with Follow the chord's root;
//  8. on a document: one undo step "Fit to chords" that undo restores exactly (several channels too);
//     no chords: nothing recorded;
//  9. a pattern at bars 1 and 3 hears different chords (reusedUnderOtherChords); at bars 1 and 5 with the
//     same chords it does not; "Make a copy" fits a copy for the clip's place and one undo removes copy and fit;
// 10. collaboration: a fit on one replica reaches the other.
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "core/Document.h"
#include "core/Harmony.h"
#include "core/SongTools.h"
#include "core/StepNotes.h"

using namespace gl;

namespace {

struct Fx {
  Song song;
  std::vector<HarmonySpan> spans;
  Tick bar = 384;
};

Fx makeSong(bool chords, bool key) {
  Document d(makeEmptySong());
  Fx f;
  f.bar = d.song().barTicks();
  d.editHarmony("chords", [&](Harmony& h, Song& ids) {
    if (chords) harmony::typeChords(h, ids, 0, f.bar, "C Am F G");
    if (key) harmony::setKey(h, ids, 0, 0, 1);
  });
  f.song = d.song();
  f.spans = ops::harmonyTimeline(f.song, 8 * f.bar);
  return f;
}

std::vector<Note> melody() {
  std::vector<Note> v;
  const int starts[] = {0, 48, 72, 384, 432, 768, 1536, 1152};
  const int pitches[] = {62, 65, 66, 67, 72, 64, 61, 127};
  for (int i = 0; i < 8; ++i) {
    Note n(starts[i], 24, pitches[i], 80 + i);
    n.pan = i;
    n.color = i % 3;
    v.push_back(n);
  }
  return v;
}

std::vector<int> pitchesOf(const std::vector<Note>& v) {
  std::vector<int> p;
  for (const Note& n : v) p.push_back(n.pitch);
  return p;
}

bool onlyPitchChanged(const std::vector<Note>& a, const std::vector<Note>& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    Note x = b[i];
    x.pitch = a[i].pitch;
    if (!(x == a[i])) return false;
  }
  return true;
}

void testModes() {
  const Fx f = makeSong(true, true);
  const std::vector<Note> base = melody();
  {
    std::vector<Note> v = base;
    const ops::FitResult r = ops::fitToChords(v, nullptr, f.spans, 0, ops::FitMode::KeepPassing, 96);
    expect((pitchesOf(v) == std::vector<int>{60, 65, 65, 69, 72, 65, 60, 127}), "1: keep passing notes: the expected pitches");
    expect(r.moved == 5 && r.total == 8, "1: keep passing notes: 5 of 8 moved");
    expect(onlyPitchChanged(base, v), "4: keep passing notes: only the pitch changes");
  }
  {
    std::vector<Note> v = base;
    const ops::FitResult r = ops::fitToChords(v, nullptr, f.spans, 0, ops::FitMode::Nearest, 96);
    expect((pitchesOf(v) == std::vector<int>{60, 64, 67, 69, 72, 65, 60, 127}), "2: nearest chord tone: the expected pitches");
    expect(r.moved == 6 && r.total == 8, "2: nearest chord tone: 6 of 8 moved");
    expect(onlyPitchChanged(base, v), "4: nearest chord tone: only the pitch changes");
  }
  {
    std::vector<Note> v = base;
    const ops::FitResult r = ops::fitToChords(v, nullptr, f.spans, 0, ops::FitMode::FollowRoot, 96);
    expect((pitchesOf(v) == std::vector<int>{62, 65, 66, 64, 69, 69, 61, 122}), "3: follow the chord's root: the expected pitches");
    expect(r.moved == 4 && r.total == 8, "3: follow the chord's root: 4 of 8 moved");
    expect(onlyPitchChanged(base, v), "4: follow the chord's root: only the pitch changes");
  }
}

void testEdges() {
  const Fx f = makeSong(true, true);
  std::vector<Note> v = {Note(0, 24, 0, 100), Note(0, 24, 127, 100), Note(0, 24, 1, 100)};
  ops::fitToChords(v, nullptr, f.spans, 0, ops::FitMode::Nearest, 96);
  expect(v[0].pitch == 0 && v[1].pitch == 127 && v[2].pitch == 0, "4: the lowest and highest notes stay in range (C#-1 goes down to C)");
  // (a note over C first: the first chord under the notes is the reference)
  std::vector<Note> hi = {Note(0, 24, 60, 100), Note(1152, 24, 126, 100)};  // F#9 over G
  ops::fitToChords(hi, nullptr, f.spans, 0, ops::FitMode::FollowRoot, 96);
  expect(hi[1].pitch == 121, "4: follow the root moves down from the top (G: -5)");
  std::vector<Note> top = {Note(0, 24, 60, 100), Note(768, 24, 125, 100)};  // F +5 from 125 would pass 127
  ops::fitToChords(top, nullptr, f.spans, 0, ops::FitMode::FollowRoot, 96);
  expect(top[1].pitch == 127, "4: follow the root stays in range at the top");
}

void testSelection() {
  const Fx f = makeSong(true, true);
  std::vector<Note> v = melody();
  std::vector<bool> sel(v.size(), false);
  sel[0] = true;
  sel[1] = true;
  const ops::FitResult r = ops::fitToChords(v, &sel, f.spans, 0, ops::FitMode::Nearest, 96);
  expect(r.total == 2 && r.moved == 2 && v[0].pitch == 60 && v[1].pitch == 64 && v[2].pitch == 66 && v[3].pitch == 67,
         "5: only the selected notes move and count");
  std::vector<Note> w = melody();
  const std::vector<bool> none;
  const ops::FitResult all = ops::fitToChords(w, &none, f.spans, 0, ops::FitMode::Nearest, 96);
  expect(all.total == 8, "5: an empty selection means every note");
}

void testNoHarmonyAndPlacement() {
  const Fx empty = makeSong(false, false);
  std::vector<Note> v = melody();
  const ops::FitResult r = ops::fitToChords(v, nullptr, empty.spans, 0, ops::FitMode::Nearest, 96);
  expect(r.moved == 0 && pitchesOf(v) == pitchesOf(melody()), "6: no chord and no key: nothing moves");
  const Fx chordsOnly = makeSong(true, false);
  std::vector<Note> gap = {Note(1536, 24, 61, 100)};
  ops::fitToChords(gap, nullptr, chordsOnly.spans, 0, ops::FitMode::KeepPassing, 96);
  expect(gap[0].pitch == 61, "6: a note in a gap with no key stays");
  // a pattern placed at bar 3 (F): its note at 0 reads F
  const Fx f = makeSong(true, true);
  std::vector<Note> at = {Note(0, 24, 64, 100)};
  ops::fitToChords(at, nullptr, f.spans, 2 * f.bar, ops::FitMode::Nearest, 96);
  expect(at[0].pitch == 65, "6: a placement at bar 3 reads F there (E goes to F)");
}

void testBassRiff() {
  const Fx f = makeSong(true, true);
  // C2 G2 C3 in bar 1 (over C), copied to bar 3 (over F)
  std::vector<Note> riff = {Note(0, 48, 36, 100), Note(96, 48, 43, 100), Note(192, 48, 48, 100),
                            Note(768, 48, 36, 100), Note(864, 48, 43, 100), Note(960, 48, 48, 100)};
  ops::fitToChords(riff, nullptr, f.spans, 0, ops::FitMode::FollowRoot, 96);
  expect((pitchesOf(riff) == std::vector<int>{36, 43, 48, 41, 48, 53}), "7: the riff over F moves up a fourth (F2 C3 F3)");
}

void testDocument() {
  Document d(makeEmptySong());
  const Tick bar = d.song().barTicks();
  const ObjectId pat = d.song().patterns[0].id;
  const ObjectId a = d.addChannel("a", "gl.synth"), b = d.addChannel("b", "gl.synth");
  d.setNotes(pat, a, {Note(0, 24, 62, 100), Note(96, 24, 66, 100)});
  d.setNotes(pat, b, {Note(0, 24, 61, 100)});
  ops::FitRequest rq;
  rq.pattern = pat;
  const size_t before = d.history().position();
  expect(ops::fitPattern(d, rq, ops::FitMode::Nearest).moved == 0 && d.history().position() == before,
         "8: no chords: nothing moves and nothing is recorded");
  d.editHarmony("chords", [&](Harmony& h, Song& ids) { harmony::typeChords(h, ids, 0, bar, "C"); });
  const Song start = d.song();
  const size_t pos = d.history().position();
  const ops::FitResult r = ops::fitPattern(d, rq, ops::FitMode::Nearest);
  const Pattern* p = d.song().pattern(pat);
  expect(r.moved == 3 && r.total == 3 && p->notes.at(a)[0].pitch == 60 && p->notes.at(a)[1].pitch == 67 && p->notes.at(b)[0].pitch == 60,
         "8: both channels fitted (D->C, F#->G, C#->C)");
  expect(d.history().position() == pos + 1 && d.history().undoLabel() == "Fit to chords", "8: one undo step named Fit to chords");
  d.undo();
  expect(d.song() == start, "8: undo restores the notes exactly");
  // only the selection
  ops::FitRequest one = rq;
  one.channels = {a};
  one.sel[a] = {false, true};
  const ops::FitResult r1 = ops::fitPattern(d, one, ops::FitMode::Nearest);
  p = d.song().pattern(pat);
  expect(r1.total == 1 && p->notes.at(a)[0].pitch == 62 && p->notes.at(a)[1].pitch == 67 && p->notes.at(b)[0].pitch == 61,
         "8: only the selected note of the chosen channel moves");
}

void testReused() {
  Document d(makeEmptySong());
  const Tick bar = d.song().barTicks();
  const ObjectId pat = d.song().patterns[0].id;
  const ObjectId ch = d.addChannel("a", "gl.synth");
  d.setNotes(pat, ch, {Note(0, 24, 64, 100)});
  d.editHarmony("chords", [&](Harmony& h, Song& ids) { harmony::typeChords(h, ids, 0, bar, "C C F F C C"); });
  const ObjectId c1 = d.addClip(pat, 0, 0, bar);
  const ObjectId c5 = d.addClip(pat, 1, 4 * bar, bar);
  expect(!ops::reusedUnderOtherChords(d.song(), pat, c1, -1), "9: bars 1 and 5 hear the same chord (C): no question");
  const ObjectId c3 = d.addClip(pat, 2, 2 * bar, bar);
  Tick other = -1;
  expect(ops::reusedUnderOtherChords(d.song(), pat, c1, -1, &other) && other == 2 * bar, "9: bar 3 hears F: the question names bar 3");
  const Song start = d.song();
  const size_t pos = d.history().position();
  ops::FitRequest rq;
  rq.pattern = pat;
  rq.fromClip = c3;
  rq.makeCopy = true;
  ObjectId copy = kNoId;
  const ops::FitResult r = ops::fitPattern(d, rq, ops::FitMode::Nearest, &copy);
  const Song& s = d.song();
  expect(copy != kNoId && s.clip(c3)->pattern == copy && s.clip(c1)->pattern == pat && s.clip(c5)->pattern == pat,
         "9: Make a copy: the bar-3 clip plays its own copy, the others keep the pattern");
  expect(r.moved == 1 && s.pattern(copy)->notes.at(ch)[0].pitch == 65 && s.pattern(pat)->notes.at(ch)[0].pitch == 64,
         "9: the copy is fitted to F (E->F); the original keeps E");
  expect(d.history().position() == pos + 1, "9: copy and fit are one undo step");
  d.undo();
  expect(d.song() == start, "9: one undo removes the copy and the fit");
}

// 11. (review 12-21) a clip that starts inside its pattern (trimmed at the left): the chords are read where each note
//     plays, and the clip itself is not "another place".
void testTrimmedClip() {
  Document d(makeEmptySong());
  const Tick bar = d.song().barTicks();
  const ObjectId pat = d.song().patterns[0].id;
  const ObjectId ch = d.addChannel("a", "gl.synth");
  d.setNotes(pat, ch, {Note(0, 24, 64, 100), Note(bar, 24, 64, 100)});  // E in the pattern's bar 1 and bar 2
  d.editHarmony("chords", [&](Harmony& h, Song& ids) { harmony::typeChords(h, ids, 0, bar, "C C F C"); });
  const ObjectId c = d.addClip(pat, 0, 2 * bar, bar);
  d.editSong("trim", [&](Song& s) { s.clip(c)->offset = bar; });  // bar 3 (F) plays the pattern's bar 2
  expect(!ops::reusedUnderOtherChords(d.song(), pat, c, -1), "11: one trimmed clip: no question about another place");
  ops::FitRequest rq;
  rq.pattern = pat;
  rq.fromClip = c;
  ops::fitPattern(d, rq, ops::FitMode::Nearest);
  const auto& ns = d.song().pattern(pat)->notes.at(ch);
  expect(ns[1].pitch == 65, "11: the note heard at bar 3 fits F (E -> F)");
  expect(ns[0].pitch == 64, "11: the note before the clip's start reads bar 2 (C: E stays)");
}

// 12. (review 12-21) a channel with rack steps: the piano roll's list holds its steps too, and its selection counts them.
void testRackSteps() {
  Document d(makeEmptySong());
  const Tick bar = d.song().barTicks();
  const ObjectId pat = d.song().patterns[0].id;
  const ObjectId ch = d.addChannel("a", "gl.synth");
  d.setNotes(pat, ch, {Note(48, 24, 66, 100), Note(96, 24, 62, 100)});  // F#, D
  d.setStep(pat, ch, 0, 100);
  d.editHarmony("chords", [&](Harmony& h, Song& ids) { harmony::typeChords(h, ids, 0, bar, "C"); });
  const std::vector<Note> shown = stepnotes::view(d.song(), *d.song().pattern(pat), ch);
  expect(shown.size() == 3 && shown[0].step && shown[1].pitch == 66, "12: the piano roll shows the step, F#, D");
  const Song start = d.song();
  const size_t pos = d.history().position();
  ops::FitRequest rq;
  rq.pattern = pat;
  rq.channels = {ch};
  rq.shownList = true;
  rq.sel[ch] = {false, true, false};  // F#
  const ops::FitResult r = ops::fitPattern(d, rq, ops::FitMode::Nearest);
  const std::vector<Note> after = stepnotes::view(d.song(), *d.song().pattern(pat), ch);
  expect(r.total == 1 && r.moved == 1 && after.size() == 3 && after[1].pitch == 67 && after[2].pitch == 62, "12: the selected F# goes to G; D stays");
  expect(after[0].step && after[0].start == 0 && after[0].pitch == shown[0].pitch, "12: the step still plays");
  expect(d.history().position() == pos + 1, "12: one undo step");
  d.undo();
  expect(d.song() == start, "12: undo restores the notes and the steps");
}

void testCollab() {
  sim::Clock clock;
  sim::Net net(477);
  sim::Peer a, b;
  a.label = "Alex";
  b.label = "Sam";
  a.id = collab::crypto::Identity::generate();
  b.id = collab::crypto::Identity::generate();
  Song start = makeEmptySong();
  a.doc.reset(start);
  a.folder = sim::tmpDir("k477_fit_a");
  b.folder = sim::tmpDir("k477_fit_b");
  std::string err;
  a.s = collab::Session::create(a.doc, sim::config(a.folder, a.id, a.label, &clock), &err);
  net.add(&a);
  b.s = collab::Session::join(b.doc, sim::config(b.folder, b.id, b.label, &clock), sim::ticketOf(*a.s), &err);
  a.s->admitMember(sim::memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  sim::settle(net, {&a, &b}, clock);
  const ObjectId pat = a.doc.song().patterns[0].id;
  const ObjectId ch = a.doc.addChannel("a", "gl.synth");
  a.doc.setNotes(pat, ch, {Note(0, 24, 62, 100)});
  a.doc.editHarmony("chords", [&](Harmony& h, Song& ids) { harmony::typeChords(h, ids, 0, 384, "C"); });
  sim::settle(net, {&a, &b}, clock);
  ops::FitRequest rq;
  rq.pattern = pat;
  ops::fitPattern(a.doc, rq, ops::FitMode::Nearest);
  sim::settle(net, {&a, &b}, clock);
  const Pattern* pb = b.doc.song().pattern(pat);
  expect(pb && pb->notes.count(ch) && pb->notes.at(ch)[0].pitch == 60 && sim::songText(a) == sim::songText(b),
         "10: the fit reaches the collaborator");
}

}  // namespace

int main() {
  testModes();
  testEdges();
  testSelection();
  testNoHarmonyAndPlacement();
  testBassRiff();
  testDocument();
  testReused();
  testTrimmedClip();
  testRackSteps();
  testCollab();
  return finish();
}
