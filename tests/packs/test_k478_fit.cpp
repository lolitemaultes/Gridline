// Gridline — K-478 L3: "Fits this song" (core/LibraryFit.h). The relation table against a C major song
// (same key, relative minor, a fifth up and down, −3 st, the tritone, out of key), the score falls as the
// move grows, the key test is K-477's fitsKey for every one of the 4096 note sets, drums and sounds with
// no key pass, chord coverage ranks full > part > none, a loop's tempo is free within ±4 % and at half and
// double time, a key or tempo only heard in the audio scores a little lower, and the song context comes
// from the song's key track, chords and tempo.
#include <cmath>
#include <cstdio>
#include <string>
#include "../Check.h"
#include "core/BrowserIndex.h"
#include "core/Document.h"
#include "core/Harmony.h"
#include "core/HarmonySpan.h"
#include "core/LibraryFit.h"
#include "core/SongTools.h"
#include "core/SoundFacts.h"

using namespace gl;

namespace {

// (major and minor are macros of the BSDs' <sys/types.h>)
uint16_t majorKey(int pc) { return sound::scaleMask(pc, false); }
uint16_t minorKey(int pc) { return sound::scaleMask(pc, true); }
uint16_t notes(std::initializer_list<int> pcs) {
  uint16_t m = 0;
  for (int p : pcs) m = static_cast<uint16_t>(m | (1u << (p % 12)));
  return m;
}
bool near(double a, double b) { return std::fabs(a - b) < 1e-4; }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

fit::Result keyOnly(uint16_t pcMask, uint16_t keyMask = majorKey(0)) {
  fit::SongContext c;
  c.keyMask = keyMask;
  fit::Sound s;
  s.pcMask = pcMask;
  return fit::fit(s, c);
}

}  // namespace

int main() {
  // 1. The relation table, song in C major.
  {
    const fit::Result same = keyOnly(majorKey(0));
    expect(same.inKey && same.transpose == 0 && near(same.score, 1.0), "table: the same key fits as is, score 1");
    expect(same.why == "Fits as is", "table: the same key says \"Fits as is\"");
    const fit::Result rel = keyOnly(minorKey(9));
    expect(rel.inKey && rel.transpose == 0 && near(rel.score, 1.0), "table: the relative minor (A minor) shares the notes: fits as is");
    const fit::Result up5 = keyOnly(majorKey(7));
    expect(up5.inKey && up5.transpose == 5 && near(up5.score, 1.0 - 5 * fit::kPerSemitone), "table: G major (a fifth up) fits after +5 st");
    const fit::Result dn5 = keyOnly(majorKey(5));
    expect(dn5.inKey && dn5.transpose == -5 && near(dn5.score, 1.0 - 5 * fit::kPerSemitone), "table: F major (a fifth down) fits after -5 st");
    const fit::Result triad = keyOnly(notes({7, 11, 2}));
    expect(triad.inKey && triad.transpose == 0 && near(triad.score, 1.0), "table: a G major chord alone fits C major as is");
    const fit::Result m3 = keyOnly(majorKey(3));
    expect(m3.inKey && m3.transpose == -3 && near(m3.score, 1.0 - 3 * fit::kPerSemitone), "table: Eb major fits after -3 st");
    expect(has(m3.why, "Fits after") && has(m3.why, "3 st"), ("table: the -3 st case says so: " + m3.why).c_str());
    const fit::Result tri = keyOnly(majorKey(6));
    expect(tri.inKey && tri.transpose == -6, "table: F# major (a tritone) moves down 6 on the tie");
    const fit::Result all = keyOnly(0x0FFF);
    expect(!all.inKey && all.transpose == 0 && all.score <= fit::kOutOfKey + 1e-6f, "table: all twelve notes fit no key: out of key");
    expect(has(all.why, "Out of key"), "table: out of key says so");
    const fit::Result minorSong = keyOnly(majorKey(0), minorKey(9));
    expect(minorSong.inKey && minorSong.transpose == 0, "table: a C major sound in an A minor song fits as is");
  }

  // 2. The score falls as the move grows (both directions).
  {
    bool down = true, up = true;
    float lastD = 2, lastU = 2;
    for (int k = 0; k <= fit::kMaxTranspose; ++k) {
      const fit::Result d = keyOnly(majorKey((12 - k) % 12));  // needs +k
      const fit::Result u = keyOnly(majorKey(k));              // needs -k
      down = down && d.inKey && d.score < lastD && std::abs(d.transpose) == k;
      up = up && u.inKey && u.score < lastU && std::abs(u.transpose) == k;
      lastD = d.score, lastU = u.score;
    }
    expect(down && up, "monotonic: each semitone of move lowers the score, up and down");
    expect(keyOnly(majorKey(0)).score > keyOnly(majorKey(2)).score && keyOnly(majorKey(2)).score > keyOnly(0x0FFF).score,
           "monotonic: as is > moved > out of key");
  }

  // 3. The key test is fitsKey, for every note set against C major and D harmonic-ish set.
  {
    bool same = true;
    for (uint16_t keyMask : {majorKey(0), minorKey(2), notes({0, 2, 3, 5, 7, 8, 11})}) {
      for (unsigned m = 1; m < 4096; ++m) {
        const fit::Result r = keyOnly(static_cast<uint16_t>(m), keyMask);
        const bool asIs = r.inKey && r.transpose == 0;
        same = same && asIs == fitsKey(keyMask, static_cast<uint16_t>(m));
        int t = 0;
        const bool any = fit::transposeToFit(keyMask, static_cast<uint16_t>(m), t);
        same = same && r.inKey == any && (!any || fitsKey(keyMask, fit::transposeMask(static_cast<uint16_t>(m), t)));
      }
    }
    expect(same, "fitsKey: fits as is exactly when fitsKey says so, and a move fits after it (4096 sets x 3 keys)");
    expect(fit::transposeMask(notes({11}), 1) == notes({0}) && fit::transposeMask(notes({0}), -1) == notes({11}),
           "fitsKey: moving notes wraps around the octave");
  }

  // 4. Drums and sounds with no key pass the key test.
  {
    const fit::Result r = keyOnly(0);
    expect(r.inKey && r.transpose == 0 && near(r.score, 1.0), "drums: no notes pass the key test with score 1");
    browse::FileMeta kick;
    kick.path = "/lib/kick.wav";
    kick.kind = browse::Kind::Audio;
    kick.type = "kick";
    kick.pcMask = notes({1, 6});  // a stray note the chroma heard in the click
    kick.root = 37;
    expect(browse::fitSound(kick).pcMask == 0, "drums: a kick's stray notes are not a key");
    browse::FileMeta tom = kick;
    tom.type = "tom";
    expect(browse::fitSound(tom).pcMask == 0, "drums: a tom has no key either");
    browse::FileMeta bass;
    bass.path = "/lib/bass_C.wav";
    bass.kind = browse::Kind::Audio;
    bass.type = "808";
    bass.root = 36;
    expect(browse::fitSound(bass).pcMask == notes({0}), "drums: an 808 with a root note is pitched (its root)");
    browse::FileMeta old;  // an entry from before K-478: only K-218's key
    old.path = "/lib/pad_Am.wav";
    old.kind = browse::Kind::Audio;
    old.sound = "tonal";
    old.key = 9;
    old.minor = true;
    old.keyHeard = true;
    const fit::Sound os = browse::fitSound(old);
    expect(os.pcMask == minorKey(9) && os.keyHeard, "drums: an old entry's key gives its scale, heard");
  }

  // 5. Tempo: free within ±4 % and at half and double time; costs everything at x0.75 and x4/3.
  {
    double ratio = 0;
    expect(near(fit::tempoCost(120, 120, &ratio), 0) && near(ratio, 1), "tempo: the same tempo is free");
    expect(near(fit::tempoCost(124, 120), 0) && near(fit::tempoCost(116, 120), 0), "tempo: within 4 % is free");
    expect(fit::tempoCost(126, 120) > 0, "tempo: 5 % costs something");
    expect(near(fit::tempoCost(60, 120, &ratio), 0) && near(ratio, 1), "tempo: half time is free (no stretch)");
    expect(near(fit::tempoCost(240, 120, &ratio), 0) && near(ratio, 1), "tempo: double time is free (no stretch)");
    expect(near(fit::tempoCost(90, 120), 1) && near(fit::tempoCost(160, 120), 1), "tempo: x0.75 and x4/3 cost everything");
    bool mono = true;
    float last = -1;
    for (double b = 120; b <= 160; b += 2) {
      const float c = fit::tempoCost(b, 120);
      mono = mono && c >= last && c >= 0 && c <= 1;
      last = c;
    }
    expect(mono, "tempo: the cost rises from 120 to 160 in a 120 song");
    fit::SongContext c;
    c.bpm = 120;
    fit::Sound loop;
    loop.loop = true;
    loop.bpm = 90;
    expect(fit::fit(loop, c).score < fit::kKeep, "tempo: a 90 loop in a 120 song is not kept");
    loop.bpm = 60;
    const fit::Result half = fit::fit(loop, c);
    expect(near(half.score, 1) && near(half.tempoRatio, 1) && has(half.why, "half time"), "tempo: a 60 loop in a 120 song fits (half time)");
    fit::Sound shot;
    shot.bpm = 90;  // a one-shot: its tempo does not count
    expect(near(fit::fit(shot, c).score, 1), "tempo: a one-shot passes the tempo test");
    loop.bpm = 124;
    const fit::Result said = fit::fit(loop, c);
    loop.bpmHeard = true;
    const fit::Result heard = fit::fit(loop, c);
    expect(heard.score < said.score && near(heard.score, said.score * fit::kHeardTempo), "tempo: a tempo only heard scores lower");
    expect(has(said.why, "124 BPM"), ("tempo: the reason names the loop's tempo: " + said.why).c_str());
  }

  // 6. Chord coverage: the chord's notes covered, full > part > none.
  {
    fit::SongContext c;
    c.keyMask = majorKey(0);
    c.chordMask = notes({0, 4, 7});
    fit::Sound s;
    s.pcMask = notes({0, 4, 7});
    const float full = fit::fit(s, c).score;
    s.pcMask = notes({0, 4});
    const float part = fit::fit(s, c).score;
    s.pcMask = notes({2, 5, 9});
    const float none = fit::fit(s, c).score;
    expect(near(full, 1) && part < full && none < part && near(none, 1 - fit::kChordWeight), "chords: full > part > none");
    s.pcMask = majorKey(3);  // moved -3: coverage after the move
    const fit::Result moved = fit::fit(s, c);
    expect(moved.transpose == -3 && near(moved.score, 1 - 3 * fit::kPerSemitone), "chords: coverage counts after the move");
    s.pcMask = 0;
    expect(near(fit::fit(s, c).score, 1), "chords: drums pass the chord test");
  }

  // 7. A key only heard scores lower; no song context: everything fits.
  {
    fit::SongContext c;
    c.keyMask = majorKey(0);
    fit::Sound s;
    s.pcMask = majorKey(3);
    const float said = fit::fit(s, c).score;
    s.keyHeard = true;
    expect(near(fit::fit(s, c).score, said * fit::kHeardKey), "confidence: a key only heard scores lower");
    s.pcMask = 0x0FFF;
    s.loop = true;
    s.bpm = 77;
    const fit::Result r = fit::fit(s, fit::SongContext{});
    expect(near(r.score, 1) && r.inKey, "confidence: no song context, everything fits");
  }

  // 8. The song context: key track, chords, tempo at the playhead.
  {
    Document d(makeEmptySong());
    const Tick bar = d.song().barTicks();
    d.editHarmony("chords", [&](Harmony& h, Song& ids) {
      harmony::typeChords(h, ids, 0, bar, "C Am F G");
      harmony::setKey(h, ids, 0, 0, 1);
      harmony::setKey(h, ids, 2 * bar, 7, 1);
    });
    const Song& s = d.song();
    const fit::SongContext a = fit::contextAt(s, bar / 2);
    expect(a.keyMask == ops::keyMask(0, 1) && a.chordMask == notes({0, 4, 7}) && near(a.bpm, s.tempo),
           "context: bar 1 is C major, a C chord, the song's tempo");
    const fit::SongContext b = fit::contextAt(s, 2 * bar + 1);
    expect(b.keyMask == ops::keyMask(7, 1) && b.chordMask == notes({5, 9, 0}), "context: bar 3 is G major, an F chord");
    Document e(makeEmptySong());
    const fit::SongContext none = fit::contextAt(e.song(), 0);
    expect(none.keyMask == 0 && none.chordMask == 0 && near(none.bpm, e.song().tempo), "context: a song with no harmony gives only its tempo");
  }

  return finish();
}
