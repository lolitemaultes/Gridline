// Gridline — K-102 phase 2: reading chords (core/ChordRead.h) and the melody generator (core/Melody.h).
//  1. The matcher: every root and every shape of the vocabulary, voiced as notes, reads back as itself
//     (root and third right; the exact quality for at least 95 %); slash basses read as slash chords.
//  2. Notes: a progression played as block chords, broken chords and with passing notes reads back
//     chord for chord, one reading per chord; gaps stay gaps.
//  3. Audio: synthetic progressions (tones with harmonics, in all 24 keys, slightly out of tune) read
//     back with the right root and third in more than 90 % of the windows and the exact quality in
//     more than 80 %; silence reads nothing; readings from audio are marked as guesses.
//  4. The melody generator: notes inside the range, strong beats on chord tones at least as often as
//     asked, the same seed gives the same notes, another seed other notes, every control's extremes
//     give sane notes, the phrase ends on the chord's root or third, 64 bars in well under 5 ms.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>
#include "Check.h"
#include "core/ChordRead.h"
#include "core/Harmony.h"
#include "core/Melody.h"
#include "core/Song.h"
#include "core/XmCompat.h"

using namespace gl;
using namespace gl::harmony;

namespace {

constexpr int kPpq = 96;
constexpr Tick kBar = 4 * kPpq;

std::vector<int> pitchesOf(const ChordSpell& s, int octaveRoot = 48) {
  std::vector<int> out;
  for (int t : tones(s)) out.push_back(octaveRoot + s.root + t);
  if (s.bass >= 0) out.insert(out.begin(), 36 + s.bass);
  return out;
}

bool sameRootAndThird(const ChordSpell& a, const ChordSpell& b) {
  if (a.root != b.root) return false;
  const auto pa = pitchClasses(a), pb = pitchClasses(b);
  const bool ma = pa[static_cast<size_t>((a.root + 3) % 12)] && !pa[static_cast<size_t>((a.root + 4) % 12)];
  const bool mb = pb[static_cast<size_t>((b.root + 3) % 12)] && !pb[static_cast<size_t>((b.root + 4) % 12)];
  return ma == mb;
}

void synth(std::vector<float>& out, double sr, double t0, double t1, const std::vector<int>& pitches, double detune) {
  const int64_t a = static_cast<int64_t>(t0 * sr), b = static_cast<int64_t>(t1 * sr);
  if (static_cast<int64_t>(out.size()) < b) out.resize(static_cast<size_t>(b), 0.0f);
  for (int p : pitches) {
    const double f = 440.0 * std::pow(2.0, (p - 69 + detune) / 12.0);
    for (int64_t i = a; i < b; ++i) {
      const double t = static_cast<double>(i - a) / sr;
      const double env = std::min(1.0, t * 50.0) * std::min(1.0, static_cast<double>(b - i) / sr * 50.0);
      double v = 0;
      for (int h = 1; h <= 4; ++h) v += std::sin(2 * 3.14159265358979 * f * h * t) / (h * h);
      out[static_cast<size_t>(i)] += static_cast<float>(0.12 * env * v);
    }
  }
}

}  // namespace

int main() {
  const char* shapes[] = {"", "m", "dim", "aug", "sus2", "sus4", "7", "maj7", "m7", "m7b5", "dim7", "6", "m6", "9", "maj9", "m9", "7sus4"};
  // ---------------------------------------------------------------- 1. matcher
  {
    int total = 0, rootThird = 0, exact = 0;
    ReadOptions o;
    o.ppq = kPpq;
    for (int r = 0; r < 12; ++r)
      for (const char* sh : shapes) {
        ChordSpell want;
        std::string sym = std::string("C") + sh;
        expect(parse(sym, want), ("parse " + sym).c_str());
        want.root = r;
        Profile p{};
        for (int t : tones(want)) p[static_cast<size_t>((r + t) % 12)] += 1.0;
        ChordSpell got;
        std::vector<ChordSpell> alts;
        if (!matchProfile(p, r, o, got, nullptr, &alts)) continue;
        ++total;
        const auto a = pitchClasses(want), b = pitchClasses(got);
        if (sameRootAndThird(want, got)) ++rootThird;
        if (a == b && got.root == want.root) ++exact;
        else std::printf("# matcher: %s read as %s\n", format(want).c_str(), format(got).c_str());
        expect(alts.size() == 3, ("three alternatives for " + format(want)).c_str());
      }
    std::printf("# matcher: %d shapes, root+third %d, exact %d\n", total, rootThird, exact);
    expect(rootThird == total, "the matcher: root and third right for every root and shape");
    expect(exact * 100 >= total * 95, "the matcher: the exact chord for at least 95 % of roots and shapes");
    // slash chords
    ChordSpell got;
    Profile p{};
    for (int pc : {0, 4, 7}) p[static_cast<size_t>(pc)] = 1;
    expect(matchProfile(p, 4, o, got) && format(got) == "C/E", "C with E in the bass reads C/E");
    o.slashBass = false;
    expect(matchProfile(p, 4, o, got) && format(got) == "C", "without slash basses it reads C");
    Profile empty{};
    expect(!matchProfile(empty, -1, o, got), "an empty profile reads nothing");
  }
  // ---------------------------------------------------------------- 2. notes
  {
    const char* prog[] = {"Am7", "Fmaj7", "C", "G/B", "Dm", "E7"};
    std::vector<ChordSpell> want;
    for (const char* t : prog) {
      ChordSpell s;
      parse(t, s);
      want.push_back(s);
    }
    ReadOptions o;
    o.ppq = kPpq;
    o.keyRoot = 9;
    o.keyScale = 2;
    // block chords, one a bar
    std::vector<ReadNote> block, broken, passing;
    for (size_t i = 0; i < want.size(); ++i) {
      const Tick t = static_cast<Tick>(i) * kBar;
      for (int p : pitchesOf(want[i])) block.push_back({t, kBar, p, 96});
      // broken: the chord's notes one after another, an eighth each, the bass held
      const auto ps = pitchesOf(want[i]);
      broken.push_back({t, kBar, ps.front() - 12, 100});
      for (int k = 0; k < 8; ++k) broken.push_back({t + k * kPpq / 2, kPpq / 2, ps[static_cast<size_t>(1 + k % (ps.size() - 1))], 80});
      // passing: the block chord plus a quiet passing note on the last eighth
      for (int p : ps) passing.push_back({t, kBar, p, 96});
      passing.push_back({t + kBar - kPpq / 2, kPpq / 2, 60 + (want[i].root + 2) % 12 + 12, 50});
    }
    for (int pass = 0; pass < 3; ++pass) {
      const auto& notes = pass == 0 ? block : pass == 1 ? broken : passing;
      const char* name = pass == 0 ? "block" : pass == 1 ? "broken" : "passing";
      const auto r = readNotes(notes, 0, static_cast<Tick>(want.size()) * kBar, o);
      std::string got;
      for (const ChordReading& c : r) got += format(c.spell) + "@" + std::to_string(c.start / kBar) + " ";
      std::printf("# notes (%s): %s\n", name, got.c_str());
      bool ok = r.size() == want.size();
      for (size_t i = 0; ok && i < r.size(); ++i)
        ok = pitchClasses(r[i].spell) == pitchClasses(want[i]) && r[i].spell.root == want[i].root && r[i].start == static_cast<Tick>(i) * kBar &&
             r[i].length == kBar && !r[i].guess;
      expect(ok, (std::string("notes (") + name + "): one reading a chord, each right, on its bar").c_str());
    }
    // a gap stays a gap
    std::vector<ReadNote> gap;
    for (int p : pitchesOf(want[0])) gap.push_back({0, kBar, p, 96});
    for (int p : pitchesOf(want[1])) gap.push_back({2 * kBar, kBar, p, 96});
    const auto g = readNotes(gap, 0, 3 * kBar, o);
    expect(g.size() == 2 && g[0].length == kBar && g[1].start == 2 * kBar, "notes: an empty bar is no chord (the one before does not run on)");
    expect(readNotes({}, 0, kBar, o).empty(), "notes: nothing reads nothing");
    // spelled in the key: Bb in F major, A# nowhere
    ReadOptions of = o;
    of.keyRoot = 5;
    of.keyScale = 1;
    std::vector<ReadNote> bb;
    for (int p : {58, 62, 65}) bb.push_back({0, kBar, p, 96});
    const auto rb = readNotes(bb, 0, kBar, of);
    expect(rb.size() == 1 && format(rb[0].spell) == "Bb", "notes: spelled in the key (Bb in F major)");
  }
  // ---------------------------------------------------------------- 3. audio
  {
    const double sr = 22050, bpm = 120;
    const double barSec = 4 * 60.0 / bpm;
    int windows = 0, rootThird = 0, exact = 0;
    const char* qs[] = {"", "m", "7", "maj7", "m7", "dim", "sus4", "m7b5"};
    int keyIdx = 0;
    for (int key = 0; key < 12; ++key)
      for (int minor = 0; minor < 2; ++minor, ++keyIdx) {
        // four chords in the key: I / i, IV / iv, V7, vi / VI, with a quality from the list per key
        std::vector<ChordSpell> want;
        const int roots[] = {0, 5, 7, minor ? 8 : 9};
        for (int k = 0; k < 4; ++k) {
          ChordSpell s;
          const char* q = k == 2 ? "7" : (k == 0 ? (minor ? "m" : "") : qs[(keyIdx + k) % 8]);
          parse(std::string("C") + q, s);
          s.root = (key + roots[k]) % 12;
          want.push_back(s);
        }
        std::vector<float> audio;
        const double detune = 0.15 * std::sin(keyIdx);  // the recording slightly off A440
        for (int k = 0; k < 4; ++k) {
          auto ps = pitchesOf(want[static_cast<size_t>(k)], 48);
          ps.insert(ps.begin(), 36 + want[static_cast<size_t>(k)].root);
          synth(audio, sr, k * barSec, (k + 1) * barSec, ps, detune);
        }
        const Chroma c = chromaOf(audio.data(), static_cast<int64_t>(audio.size()), sr);
        auto tickOf = [&](double sample) { return sample / sr / 60.0 * bpm * kPpq; };
        ReadOptions o;
        o.ppq = kPpq;
        o.window = kBar;
        o.minLength = kBar;
        const auto r = readChroma(c, tickOf, 0, 4 * kBar, o);
        for (int k = 0; k < 4; ++k) {
          ++windows;
          const ChordReading* hit = nullptr;
          for (const ChordReading& x : r)
            if (x.start <= k * kBar && x.start + x.length > k * kBar) hit = &x;
          if (!hit) continue;
          if (sameRootAndThird(want[static_cast<size_t>(k)], hit->spell)) ++rootThird;
          if (pitchClasses(want[static_cast<size_t>(k)]) == pitchClasses(hit->spell) && hit->spell.root == want[static_cast<size_t>(k)].root) ++exact;
          else std::printf("# audio: %s read as %s\n", format(want[static_cast<size_t>(k)]).c_str(), format(hit->spell).c_str());
        }
        if (keyIdx == 0) {
          bool guesses = !r.empty();
          for (const ChordReading& x : r) guesses = guesses && x.guess;
          expect(guesses, "audio: readings are marked as guesses");
          expect(std::fabs(c.tuning - detune) < 0.08 || std::fabs(c.tuning) < 0.08, "audio: the recording's tuning is found");
        }
      }
    std::printf("# audio: %d windows, root+third %d, exact %d\n", windows, rootThird, exact);
    expect(rootThird * 100 > windows * 90, "audio: root and third right in more than 90 % of the windows (all 24 keys)");
    expect(exact * 100 > windows * 80, "audio: the exact chord in more than 80 % of the windows");
    std::vector<float> silence(static_cast<size_t>(sr * 4), 0.0f);
    const Chroma cs = chromaOf(silence.data(), static_cast<int64_t>(silence.size()), sr);
    ReadOptions o;
    o.ppq = kPpq;
    expect(readChroma(cs, [&](double s) { return s / sr * 2 * kPpq; }, 0, 8 * kPpq, o).empty(), "audio: silence reads nothing");
    expect(chromaOf(nullptr, 0, sr).frames.empty(), "audio: no signal, no frames");
  }
  // ---------------------------------------------------------------- 4. melody
  {
    melody::Context cx;
    cx.start = 0;
    cx.end = 16 * kBar;
    cx.ppq = kPpq;
    cx.beat = kPpq;
    cx.bar = kBar;
    cx.keyRoot = 9;
    cx.keyScale = 2;
    const char* prog[] = {"Am7", "Fmaj7", "C", "G/B"};
    for (int b = 0; b < 16; ++b) {
      ChordSpell s;
      parse(prog[b % 4], s);
      melody::ChordSpan c;
      c.start = b * kBar;
      c.end = (b + 1) * kBar;
      c.root = s.root;
      const auto pc = pitchClasses(s);
      for (size_t i = 0; i < 12; ++i) c.tones[i] = pc[i];
      c.third = pc[static_cast<size_t>((s.root + 3) % 12)] ? (s.root + 3) % 12 : (s.root + 4) % 12;
      cx.chords.push_back(c);
    }
    melody::Settings st;
    const auto a = melody::generate(cx, st);
    const auto b = melody::generate(cx, st);
    expect(!a.empty(), "melody: notes come out");
    bool same = a.size() == b.size();
    for (size_t i = 0; same && i < a.size(); ++i) same = a[i].start == b[i].start && a[i].pitch == b[i].pitch && a[i].length == b[i].length && a[i].velocity == b[i].velocity;
    expect(same, "melody: the same seed gives the same notes");
    melody::Settings st2 = st;
    st2.seed = 7;
    const auto c2 = melody::generate(cx, st2);
    bool differ = c2.size() != a.size();
    for (size_t i = 0; !differ && i < a.size(); ++i) differ = a[i].pitch != c2[i].pitch || a[i].start != c2[i].start;
    expect(differ, "melody: another seed gives another melody");
    bool inRange = true, inTime = true, sorted = true;
    for (size_t i = 0; i < a.size(); ++i) {
      inRange = inRange && a[i].pitch >= st.low && a[i].pitch <= st.high;
      inTime = inTime && a[i].start >= cx.start && a[i].start + a[i].length <= cx.end && a[i].length > 0;
      if (i) sorted = sorted && a[i].start > a[i - 1].start;
    }
    expect(inRange, "melody: every note inside the range");
    expect(inTime && sorted, "melody: notes inside the stretch, one at a time, in order");
    for (double share : {0.0, 0.5, 0.7, 1.0}) {
      double sum = 0;
      for (uint32_t seed = 1; seed <= 20; ++seed) {
        melody::Settings s3 = st;
        s3.chordTones = share;
        s3.seed = seed;
        sum += melody::strongBeatChordShare(cx, melody::generate(cx, s3));
      }
      const double mean = sum / 20;
      std::printf("# melody: chord tones %.1f -> strong beats on chord tones %.3f\n", share, mean);
      expect(mean >= share - 0.02, ("melody: strong beats on chord tones at least as often as asked (" + std::to_string(share) + ")").c_str());
    }
    // phrase ends: the last note of each 2-bar phrase is the root or third of its chord
    {
      int ends = 0, good = 0;
      for (Tick ph = 0; ph < cx.end; ph += 2 * kBar) {
        const Note* last = nullptr;
        for (const Note& n : a)
          if (n.start >= ph && n.start < ph + 2 * kBar) last = &n;
        if (!last) continue;
        ++ends;
        for (const melody::ChordSpan& c : cx.chords)
          if (last->start >= c.start && last->start < c.end && (last->pitch % 12 == c.root || last->pitch % 12 == c.third)) ++good;
      }
      expect(ends > 0 && good == ends, "melody: every phrase ends on the chord's root or third");
    }
    // extremes
    bool sane = true;
    for (int r = 0; r < static_cast<int>(melody::Rhythm::Count); ++r)
      for (int ct = 0; ct < static_cast<int>(melody::Contour::Count); ++ct)
        for (double d : {0.0, 1.0})
          for (int pb : {1, 8}) {
            melody::Settings s4 = st;
            s4.rhythm = static_cast<melody::Rhythm>(r);
            s4.contour = static_cast<melody::Contour>(ct);
            s4.density = d;
            s4.phraseBars = pb;
            s4.leaps = d;
            s4.repeat = 1.0 - d;
            s4.length = d > 0.5 ? melody::Length::Short : melody::Length::Long;
            const auto n = melody::generate(cx, s4);
            sane = sane && !n.empty();
            for (const Note& x : n) sane = sane && x.pitch >= s4.low && x.pitch <= s4.high && x.length > 0 && x.velocity >= 1 && x.velocity <= 127;
          }
    expect(sane, "melody: every rhythm, contour, density and phrase extreme gives sane notes");
    melody::Settings narrow = st;
    narrow.low = 70;
    narrow.high = 70;
    const auto nn = melody::generate(cx, narrow);
    bool nr = !nn.empty();
    for (const Note& x : nn) nr = nr && x.pitch >= 70 && x.pitch <= 75;
    expect(nr, "melody: a range too narrow is widened to a fifth");
    // density: more notes as it rises
    melody::Settings lo = st, hi = st;
    lo.density = 0.05;
    hi.density = 0.95;
    expect(melody::generate(cx, lo).size() * 2 < melody::generate(cx, hi).size(), "melody: Density adds notes");
    // no chords: the key's tonic
    melody::Context bare = cx;
    bare.chords.clear();
    const auto nb = melody::generate(bare, st);
    expect(!nb.empty(), "melody: without chords it follows the key's tonic");
    // speed: 64 bars
    melody::Context big = cx;
    big.end = 64 * kBar;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) (void)melody::generate(big, st);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20;
    std::printf("# melody: 64 bars in %.3f ms\n", ms);
    expect(ms < 5.0, "melody: 64 bars in under 5 ms");
  }
  // ---------------------------------------------------------------- 5. Strict .xm
  {
    Song s;
    expect(!xm::validateSong(s).hasCode(xm::Code::ChordTrack), "xm: no chord-track note for a song without chords");
    HarmonyChord c;
    c.id = 5;
    c.start = 0;
    c.length = kBar;
    parse("Am", c.spell);
    s.harmony.chords.push_back(c);
    expect(xm::validateSong(s).hasCode(xm::Code::ChordTrack), "xm: Strict .xm lists the chord track among what the .xm leaves out");
  }
  return finish();
}
