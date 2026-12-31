// Gridline — K-477 H0 (open item A9): the piano roll reads the chords and the key at the placement it
// was opened from. A pattern placed at bar 2 under Am (key A minor) and at bar 10 under F (key F major):
//  1. opened from the second clip, the context is bar 10: its chord tones and its key;
//  2. no clip given: the placement under the playhead, else the earliest placement (as before);
//  3. a clip of another pattern, a deleted clip or a clip outside the arrangement falls back the same way;
//  4. the old one-argument calls are unchanged (earliest placement).
// K-477 H1: the harmony timeline the engine reads:
//  5. spans from chords and keys: overlaps resolved, gaps keep the key, key changes cut a chord, the
//     same chord on both sides of a cut that changes nothing is one span; lookups at every boundary;
//     an empty song gives no spans;
//  6. the VST3 chord field (major, minor, slash, seventh) and fitsKey;
//  7. the program carries the timeline (the engine hands it on in song mode: H4 and H5 test that end to end).
#include <vector>
#include "Check.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"
#include "core/Document.h"
#include "core/ChordTools.h"
#include "core/Harmony.h"
#include "core/ChordSymbol.h"
#include "core/SongTools.h"

using namespace gl;

namespace {

harmony::ChordSpell sp(const char* s) {
  harmony::ChordSpell c;
  harmony::parse(s, c);
  return c;
}

bool hasTone(const Song& s, Tick at, int pc) {
  const HarmonyChord* c = harmony::chordAt(s.harmony, at);
  return c && harmony::pitchClasses(c->spell)[static_cast<size_t>(pc)];
}

void testOpenedFrom() {
  Document d(makeEmptySong());
  const ObjectId pat = d.song().patterns[0].id;
  const Tick bar = d.song().barTicks();
  d.editHarmony("chords", [&](Harmony& h, Song& ids) {
    harmony::placeChord(h, ids, 0, 8 * bar, sp("Am"));
    harmony::placeChord(h, ids, 8 * bar, 8 * bar, sp("F"));
    harmony::setKey(h, ids, 0, 9, 2);       // A Natural minor
    harmony::setKey(h, ids, 8 * bar, 5, 1);  // F major
  });
  const ObjectId first = d.addClip(pat, 0, 1 * bar, 2 * bar);
  const ObjectId second = d.addClip(pat, 1, 9 * bar, 2 * bar);
  const Song& s = d.song();

  // 1. opened from the second clip
  const Tick at = ops::patternSongPosition(s, pat, second, -1);
  expect(at == 9 * bar, "A9: opened from the second placement, the context is that placement");
  expect(hasTone(s, at, 5) && !hasTone(s, at, 4), "A9: F (F A C) there, not Am (A C E)");
  const ops::KeyAt k = ops::patternKey(s, pat, second, -1);
  expect(k.root == 5, "A9: the key at the second placement (F)");
  expect(ops::patternSongPosition(s, pat, first, -1) == 1 * bar, "A9: opened from the first clip, the first placement");

  // 2. no clip: the playhead's placement, else the earliest
  expect(ops::patternSongPosition(s, pat, kNoId, 9 * bar + 5) == 9 * bar, "A9: the placement under the playhead");
  expect(ops::patternSongPosition(s, pat, kNoId, 5 * bar) == 1 * bar, "A9: playhead outside every placement: the earliest");
  expect(ops::patternSongPosition(s, pat, kNoId, -1) == 1 * bar, "A9: no playhead: the earliest");
  expect(ops::patternKey(s, pat, kNoId, 9 * bar).root == 5, "A9: the key under the playhead");

  // 3. clips that do not belong to this pattern fall back
  Document d2(d.song());
  const ObjectId other = d2.song().patterns.size() > 1 ? d2.song().patterns[1].id : kNoId;
  if (other != kNoId) {
    const ObjectId foreign = d2.addClip(other, 2, 20 * bar, bar);
    expect(ops::patternSongPosition(d2.song(), pat, foreign, -1) == 1 * bar, "A9: another pattern's clip is ignored");
  }
  expect(ops::patternSongPosition(s, pat, 987654, -1) == 1 * bar, "A9: an unknown clip id is ignored");

  // 4. the old calls are unchanged
  expect(ops::patternSongPosition(s, pat) == 1 * bar && ops::patternKey(s, pat).root == 9,
         "A9: the one-argument calls still give the earliest placement");
}

void testTimeline() {
  Document d(makeEmptySong());
  const Tick bar = d.song().barTicks();
  expect(ops::harmonyTimeline(d.song(), 8 * bar).empty(), "H1: no chords, no key: no spans");
  d.editHarmony("chords", [&](Harmony& h, Song& ids) {
    harmony::placeChord(h, ids, 0, 4 * bar, sp("C"));
    harmony::placeChord(h, ids, 4 * bar, 2 * bar, sp("Am7"));
    harmony::placeChord(h, ids, 8 * bar, 2 * bar, sp("F/A"));  // a gap from bar 6 to 8
    harmony::setKey(h, ids, 0, 0, 1);       // C major
    harmony::setKey(h, ids, 2 * bar, 0, 1);  // the same key again: changes nothing
    harmony::setKey(h, ids, 5 * bar, 7, 1);  // G major, inside Am7
  });
  const auto t = ops::harmonyTimeline(d.song(), 12 * bar);
  // C [0,4) | Am7 C major [4,5) | Am7 G [5,6) | gap with G [6,8) | F/A G [8,10) | G [10,12)
  expect(t.size() == 6, "H1: six spans (the repeated key makes no cut)");
  if (t.size() == 6) {
    expect(t[0].start == 0 && t[0].end == 4 * bar && t[0].root == 0 && t[0].pcMask == ((1 << 0) | (1 << 4) | (1 << 7)) && t[0].keyRoot == 0,
           "H1: C major chord in C major");
    expect(t[1].start == 4 * bar && t[1].end == 5 * bar && t[1].root == 9 && t[1].keyRoot == 0, "H1: Am7 in C until the key change");
    expect(t[2].start == 5 * bar && t[2].end == 6 * bar && t[2].root == 9 && t[2].keyRoot == 7, "H1: Am7 in G after it");
    expect(t[3].start == 6 * bar && t[3].end == 8 * bar && !t[3].hasChord() && t[3].keyRoot == 7, "H1: the gap keeps the key, no chord");
    expect(t[4].root == 5 && t[4].bass == 9 && (t[4].pcMask & (1 << 9)), "H1: the slash chord's bass");
    expect(t[5].start == 10 * bar && t[5].end == 12 * bar && !t[5].hasChord() && t[5].keyRoot == 7, "H1: the key reaches the end");
    expect(t[0].keyMask == ops::keyMask(0, 1) && ops::keyMask(0, 1) == 0x0AB5, "H1: C major's pitch classes");
  }
  const HarmonySpan* v = t.data();
  const int n = static_cast<int>(t.size());
  bool bounds = harmonySpanAt(v, n, -1) == nullptr && harmonySpanAt(v, n, 12.0 * bar) == nullptr;
  for (int i = 0; i < n; ++i) {
    bounds = bounds && harmonySpanAt(v, n, static_cast<double>(t[static_cast<size_t>(i)].start)) == &t[static_cast<size_t>(i)];
    bounds = bounds && harmonySpanAt(v, n, static_cast<double>(t[static_cast<size_t>(i)].end) - 0.5) == &t[static_cast<size_t>(i)];
  }
  expect(bounds, "H1: lookups at every boundary find the right span");
  const HarmonySpan* nx = harmonyNextChord(v, n, 0);
  expect(nx && nx->root == 9, "H1: the next chord after C is Am7");
  nx = harmonyNextChord(v, n, 4.5 * bar);
  expect(nx && nx->root == 5, "H1: after Am7 (across the key change and the gap) comes F/A");
  // overlaps: the later start wins (resolvedChords)
  Document o(makeEmptySong());
  o.editHarmony("overlap", [&](Harmony& h, Song& ids) {
    HarmonyChord a, b;
    a.id = ids.nextId++, a.start = 0, a.length = 4 * bar, harmony::parse("C", a.spell);
    b.id = ids.nextId++, b.start = 2 * bar, b.length = 4 * bar, harmony::parse("G", b.spell);
    h.chords = {a, b};
  });
  const auto ot = ops::harmonyTimeline(o.song(), 0);
  expect(ot.size() == 2 && ot[0].end == 2 * bar && ot[1].root == 7 && ot[1].end == 6 * bar, "H1: overlapping chords: the later start wins");
}

void testHostChord() {
  auto span = [](const char* sym) {
    HarmonySpan s;
    harmony::ChordSpell c = sp(sym);
    const auto pcs = harmony::pitchClasses(c);
    for (int k = 0; k < 12; ++k)
      if (pcs[static_cast<size_t>(k)]) s.pcMask = static_cast<uint16_t>(s.pcMask | (1u << k));
    s.root = static_cast<int8_t>(c.root);
    s.bass = static_cast<int8_t>(c.bass >= 0 ? c.bass : c.root);
    return s;
  };
  const HarmonySpan none;
  const HarmonySpan c = span("C"), am = span("Am"), fa = span("F/A"), g7 = span("G7");
  const HostChord hc = hostChordOf(&c), ha = hostChordOf(&am), hf = hostChordOf(&fa), hg = hostChordOf(&g7);
  expect(hc.valid && hc.keyNote == 0 && hc.rootNote == 0 && hc.chordMask == 0x0048, "H1: VST3 chord: C major is 0x48");
  expect(ha.valid && ha.keyNote == 9 && ha.rootNote == 9 && ha.chordMask == 0x0044, "H1: VST3 chord: A minor is 0x44");
  expect(hf.valid && hf.keyNote == 5 && hf.rootNote == 9 && hf.chordMask == 0x0048, "H1: VST3 chord: F/A has the bass as its lowest note");
  expect(hg.chordMask == (0x0048 | (1 << 9)), "H1: VST3 chord: G7 adds the minor seventh");
  expect(!hostChordOf(nullptr).valid && !hostChordOf(&none).valid, "H1: no chord, no VST3 chord");
  expect(fitsKey(ops::keyMask(0, 1), c.pcMask) && !fitsKey(ops::keyMask(0, 1), span("E").pcMask) && !fitsKey(0, c.pcMask),
         "H1: fitsKey (C in C major yes, E major no, no key no)");
}

void testProgram() {
  Document d(makeEmptySong());
  const Tick bar = d.song().barTicks();
  ProgramBuilder pb;
  expect(pb.build(d.song())->harmony.empty(), "H1: a song without chords builds a program without harmony");
  d.editHarmony("chords", [&](Harmony& h, Song& ids) { harmony::typeChords(h, ids, 0, bar, "C F G C"); });
  const auto p = pb.build(d.song());
  expect(p->harmony.size() == 4 && p->harmony[1].root == 5, "H1: the program carries the chord lane");
  expect(p->harmony == ops::harmonyTimeline(d.song(), p->songLoopEnd), "H1: the program's spans are the song's timeline");
}

// K-574: a clip that starts a bar into its pattern: the pattern's ticks count from before the clip.
void testTrimmed() {
  Document d(makeEmptySong());
  const Tick bar = d.song().barTicks();
  const ObjectId pat = d.song().patterns[0].id;
  const ObjectId clip = d.addClip(pat, 0, 2 * bar, 2 * bar);
  d.editClip(clip, "trim", [&](Clip& c) { c.offset = bar; });
  expect(ops::patternSongPosition(d.song(), pat, clip, -1) == 2 * bar && ops::patternOrigin(d.song(), pat, clip, -1) == bar,
         "K-574: trimmed by a bar: it plays from bar 3, its own bar 1 would be at bar 2");
  d.editClip(clip, "move", [&](Clip& c) { c.start = 0; });
  expect(ops::patternOrigin(d.song(), pat, clip, -1) == -bar, "K-574: at the song's start: a bar before it");
  chord::ChordProgression p;
  p.chordLength = bar;
  p.chords.resize(3);
  Song s = d.song();
  harmony::placeProgression(s.harmony, s, p, -bar, 0);
  expect(s.harmony.chords.size() == 2 && s.harmony.chords[0].start == 0 && s.harmony.chords[1].start == bar && s.harmony.chords[1].length == bar,
         "K-574: a progression sent to the lane from there: the chords that are heard, in place");
  s.harmony = {};
  harmony::placeProgression(s.harmony, s, p, bar, bar + bar / 2);
  expect(s.harmony.chords.size() == 3 && s.harmony.chords[0].start == bar + bar / 2 && s.harmony.chords[0].length == bar / 2 &&
             s.harmony.chords[1].start == 2 * bar,
         "K-574: one cut in the middle starts where the clip does");
}

}  // namespace

int main() {
  testTrimmed();
  testOpenedFrom();
  testTimeline();
  testHostChord();
  testProgram();
  return finish();
}
