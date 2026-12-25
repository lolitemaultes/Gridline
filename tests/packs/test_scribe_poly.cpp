// Gridline - Scribe polyphonic analysis ("Chords and parts", PolyAnalysis.h) on generated material with exact truth
// (tests/packs/scribe_poly_synth.h; seeds other than the bench's):
//   1. chords: keys and plucked broken chords read note by note (frame F and note F), pads and three sung parts
//      read frame by frame; few notes where nothing sounds
//   2. a solo voice read as parts still gives its melody
//   3. voices: notes sounding together carry distinct voice indexes, lowest first
//   4. the same result on 1, 2 and 4 threads; silence and noise give nothing; a cancel returns nothing
//   5. the analysis file keeps the mode, voices and doubled flags; a melodic file has no polyphonic chunk
//   1b. K-470 K6: sung parts' note F and pads' ghosts (short partials left over are dropped)
//   6. K-470 K6, doubled parts: a melody doubled an octave below reads as the melody marked doubled (most of its
//      notes), chords and a solo voice carry few doubled flags
// `--melodic` runs the chord checks of part 1 on the melodic analysis instead (they fail there: what this mode is for).
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <vector>
#include "../../src/engine/pitch/AnalysisFile.h"
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../../src/engine/pitch/PolyAnalysis.h"
#include "../../src/engine/pitch/ScribePool.h"
#include "../Check.h"
#include "scribe_poly_synth.h"
#include "scribe_synth.h"

namespace gp = gl::pitch;
namespace sp = scribe_poly;
namespace ss = scribe_synth;

namespace {

bool gMelodic = false;

gp::MelodicAnalysis read(const std::vector<float>& x, double sr) {
  gp::MelodicAnalysis a;
  if (gMelodic) {
    gp::MelodicSettings st;
    st.fminHz = 55, st.fmaxHz = 1100;
    gp::analyseMelodic(x.data(), static_cast<int64_t>(x.size()), sr, st, a);
  } else {
    gp::analysePolyphonic(x.data(), static_cast<int64_t>(x.size()), sr, gp::PolySettings{}, a);
  }
  return a;
}

struct Score {
  long fTp = 0, fFp = 0, fFn = 0, truth = 0, found = 0, matched = 0, ghosts = 0;
  double frameF() const {
    const double p = fTp + fFp ? double(fTp) / double(fTp + fFp) : 0, r = fTp + fFn ? double(fTp) / double(fTp + fFn) : 0;
    return p + r > 0 ? 2 * p * r / (p + r) : 0;
  }
  double noteF() const {
    const double p = found ? double(matched) / double(found) : 0, r = truth ? double(matched) / double(truth) : 0;
    return p + r > 0 ? 2 * p * r / (p + r) : 0;
  }
  double ghostPct() const { return found ? 100.0 * double(ghosts) / double(found) : 0; }
};

void score(Score& S, const sp::Piece& p, const gp::MelodicAnalysis& a, double seconds) {
  // frames every 10 ms, away from the truth's note edges: the sounding semitones against the found ones
  for (double t = 0.05; t < seconds - 0.05; t += 0.01) {
    bool edge = false;
    for (const auto& n : p.notes) edge = edge || std::fabs(t - n.t0) < 0.03 || std::fabs(t - n.t1) < 0.03;
    if (edge) continue;
    std::set<int> T, E;
    for (const auto& n : p.notes)
      if (n.t0 <= t && t < n.t1) T.insert(static_cast<int>(std::lround(n.midi)));
    for (const auto& n : a.notes)
      if (n.start / p.sr <= t && t < n.end / p.sr) E.insert(static_cast<int>(std::lround(n.pitch)));
    for (int m : E) (T.count(m) ? S.fTp : S.fFp)++;
    for (int m : T) S.fFn += E.count(m) ? 0 : 1;
  }
  // notes one to one: start within 50 ms, pitch within half a semitone
  std::vector<bool> used(a.notes.size(), false);
  for (const auto& t : p.notes) {
    int best = -1;
    double bd = 1e9;
    for (size_t q = 0; q < a.notes.size(); ++q) {
      if (used[q]) continue;
      const double d = std::fabs(a.notes[q].start / p.sr - t.t0);
      if (d <= 0.05 && std::fabs(a.notes[q].pitch - t.midi) < 0.5 && d < bd) bd = d, best = static_cast<int>(q);
    }
    if (best >= 0) used[static_cast<size_t>(best)] = true, ++S.matched;
  }
  S.truth += static_cast<long>(p.notes.size());
  S.found += static_cast<long>(a.notes.size());
  for (const gp::Note& n : a.notes) {
    const double s0 = n.start / p.sr, s1 = n.end / p.sr;
    bool on = false;
    for (const auto& t : p.notes) on = on || (std::min(s1, t.t1) - std::max(s0, t.t0) > 0.5 * (s1 - s0) && std::fabs(n.pitch - t.midi) < 0.5);
    S.ghosts += on ? 0 : 1;
  }
}

Score runKind(sp::Kind k, int seeds) {
  Score S;
  for (int s = 1; s <= seeds; ++s) {
    sp::Opts o;
    o.seed = 4801 + static_cast<uint64_t>(s), o.kind = k, o.root = s * 5 % 12, o.maxVoices = 3 + s % 3;
    const sp::Piece p = sp::make(o);
    score(S, p, read(p.x, p.sr), o.seconds);
  }
  return S;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 2 && std::strcmp(argv[1], "--melodic") == 0) gMelodic = true;
  std::printf("%s analysis\n", gMelodic ? "melodic" : "polyphonic");

  // ---- 1. chords
  {
    const Score keys = runKind(sp::Kind::Keys, 3), pluck = runKind(sp::Kind::Pluck, 3), pad = runKind(sp::Kind::Pad, 2), choir = runKind(sp::Kind::Choir, 2);
    std::printf("keys: frame F %.3f, note F %.3f, ghosts %.1f %%\n", keys.frameF(), keys.noteF(), keys.ghostPct());
    std::printf("pluck: frame F %.3f, note F %.3f, ghosts %.1f %%\n", pluck.frameF(), pluck.noteF(), pluck.ghostPct());
    std::printf("pad: frame F %.3f, note F %.3f, ghosts %.1f %%\n", pad.frameF(), pad.noteF(), pad.ghostPct());
    std::printf("choir: frame F %.3f, note F %.3f, ghosts %.1f %%\n", choir.frameF(), choir.noteF(), choir.ghostPct());
    expect(keys.frameF() > 0.92 && keys.noteF() > 0.75, "keys: frame F over 0.92, note F over 0.75");
    expect(keys.ghostPct() < 12, "keys: under 12 % of the notes found sound nowhere");
    expect(pluck.frameF() > 0.88 && pluck.noteF() > 0.72, "broken chords: frame F over 0.88, note F over 0.72");
    expect(pad.frameF() > 0.80, "pads: frame F over 0.80");
    expect(choir.frameF() > 0.70, "three sung parts: frame F over 0.70");
    // K-470 K6 (short leftover partials dropped): the wrong notes a person sees. Bounds halfway between the analyser
    // before (choir note F 0.528, pad ghosts 27.6 %) and after (0.561, 19.2 %) on these seeds.
    expect(choir.noteF() > 0.545, "three sung parts: note F over 0.545");
    expect(pad.ghostPct() < 23.5, "pads: under 23.5 % of the notes found sound nowhere");
  }
  if (gMelodic) return finish();

  // ---- 2. a solo voice read as parts
  {
    ss::Opts o;
    o.seed = 4811, o.seconds = 12, o.lo = 55, o.hi = 72;
    const ss::Voice v = ss::sing(o);
    const gp::MelodicAnalysis a = read(v.x, v.sr);
    long hit = 0;
    for (const auto& t : v.notes) {
      bool found = false;
      for (const gp::Note& n : a.notes)
        found = found || (std::min(n.end / v.sr, t.t1) - std::max(n.start / v.sr, t.t0) > 0.5 * (t.t1 - t.t0) && std::fabs(n.pitch - t.midi) < 0.5);
      hit += found ? 1 : 0;
    }
    std::printf("solo voice: %ld of %zu sung notes found\n", hit, v.notes.size());
    expect(!v.notes.empty() && hit * 10 >= static_cast<long>(v.notes.size()) * 9, "a solo voice read as parts: 90 % of its notes found");
  }
  // ---- 3. voices
  {
    sp::Opts o;
    o.seed = 4821, o.kind = sp::Kind::Pad, o.maxVoices = 4;
    const sp::Piece p = sp::make(o);
    const gp::MelodicAnalysis a = read(p.x, p.sr);
    bool ordered = a.mode == 1 && a.notes.size() > 6, overlap = false;
    for (size_t i = 0; i < a.notes.size(); ++i)
      for (size_t j = 0; j < a.notes.size(); ++j) {
        const gp::Note &x = a.notes[i], &y = a.notes[j];
        const int64_t ov = std::min(x.end, y.end) - std::max(x.start, y.start), shorter = std::min(x.end - x.start, y.end - y.start);
        if (i == j || 2 * ov < shorter) continue;
        overlap = true;
        if (y.pitch < x.pitch && y.voice >= x.voice) ordered = false;
      }
    expect(overlap && ordered, "notes sounding together (overlapping by half or more): the lower has the lower voice index");
  }
  // ---- 4. threads, silence, noise, cancel
  {
    sp::Opts o;
    o.seed = 4831, o.kind = sp::Kind::Keys, o.seconds = 6;
    const sp::Piece p = sp::make(o);
    gp::ScribePool& pool = gp::ScribePool::get();
    std::vector<uint8_t> files[3];
    int k = 0;
    for (int th : {1, 2, 4}) {
      pool.setThreads(th);
      files[k++] = gp::encodeAnalysis(read(p.x, p.sr), "poly");
    }
    pool.setThreads(0);
    expect(files[0] == files[1] && files[0] == files[2], "the same analysis on 1, 2 and 4 threads");
    std::vector<float> quiet(48000 * 3, 0.f);
    expect(read(quiet, 48000).notes.empty(), "silence: no notes");
    std::vector<float> noise(48000 * 3);
    ss::Rng r(5);
    for (float& v : noise) v = static_cast<float>(0.2 * r.noise());
    const gp::MelodicAnalysis an = read(noise, 48000);
    std::printf("white noise: %zu notes\n", an.notes.size());
    expect(an.notes.size() <= 3, "white noise: hardly a note");
    std::atomic<bool> stop{true};
    gp::MelodicAnalysis c;
    expect(!gp::analysePolyphonic(p.x.data(), static_cast<int64_t>(p.x.size()), p.sr, {}, c, {}, &stop) && c.notes.empty(), "a cancelled analysis returns nothing");
    // 44.1 kHz works too
    sp::Opts o2 = o;
    o2.sr = 44100;
    const sp::Piece p2 = sp::make(o2);
    Score S;
    score(S, p2, read(p2.x, p2.sr), o2.seconds);
    expect(S.frameF() > 0.85, "keys at 44.1 kHz: frame F over 0.85");
  }
  // ---- 5. the analysis file
  {
    sp::Opts o;
    o.seed = 4841, o.kind = sp::Kind::Keys, o.seconds = 4;
    const sp::Piece p = sp::make(o);
    gp::MelodicAnalysis a = read(p.x, p.sr);
    if (!a.notes.empty()) a.notes[0].doubled = true;
    const std::vector<uint8_t> b = gp::encodeAnalysis(a, "src");
    gp::MelodicAnalysis d;
    gp::AnalysisFileInfo info;
    bool same = gp::decodeAnalysis(b.data(), b.size(), d, &info) && d.mode == 1 && info.analyserVersion == gp::kPolyAnalyserVersion && d.notes.size() == a.notes.size() && !a.notes.empty();
    for (size_t i = 0; same && i < a.notes.size(); ++i) same = d.notes[i].voice == a.notes[i].voice && d.notes[i].doubled == a.notes[i].doubled && d.notes[i].pitch == a.notes[i].pitch;
    expect(same, "the analysis file keeps the polyphonic mode, voices and doubled flags");
    gp::MelodicAnalysis m;
    ss::Opts so;
    so.seconds = 3;
    const ss::Voice v = ss::sing(so);
    gp::analyseMelodic(v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, gp::MelodicSettings{}, m);
    const std::vector<uint8_t> mb = gp::encodeAnalysis(m, "src");
    const char tagPoly[4] = {'P', 'O', 'L', 'Y'};
    expect(m.mode == 0 && std::search(mb.begin(), mb.end(), tagPoly, tagPoly + 4) == mb.end(), "a melodic analysis file has no polyphonic chunk");
  }
  // ---- 6. doubled parts
  {
    int pairs = 0, hit = 0;
    for (int sd = 0; sd < 3; ++sd) {
      sp::Opts o;
      o.seed = 4950 + static_cast<uint64_t>(sd), o.kind = sp::Kind::Double, o.octaveDouble = true, o.seconds = 10;
      const sp::Piece p = sp::make(o);
      const gp::MelodicAnalysis a = read(p.x, p.sr);
      for (const sp::PNote& t : p.notes) {
        if (!t.doubled || t.voice != 1) continue;  // the melody of each pair
        ++pairs;
        for (const gp::Note& n : a.notes)
          if (n.doubled && std::fabs(n.pitch - t.midi) < 0.5 && n.start < t.t1 * p.sr && n.end > t.t0 * p.sr) {
            ++hit;
            break;
          }
      }
    }
    int notes = 0, flagged = 0;
    for (sp::Kind k : {sp::Kind::Keys, sp::Kind::Pluck, sp::Kind::Pad, sp::Kind::Choir}) {
      sp::Opts o;
      o.seed = 4960 + static_cast<uint64_t>(k), o.kind = k, o.seconds = 10;
      const sp::Piece p = sp::make(o);
      for (const gp::Note& n : read(p.x, p.sr).notes) notes += 1, flagged += n.doubled ? 1 : 0;
    }
    {
      ss::Opts o;
      o.seed = 4970, o.seconds = 10;
      const ss::Voice v = ss::sing(o);
      for (const gp::Note& n : read(v.x, v.sr).notes) notes += 1, flagged += n.doubled ? 1 : 0;
    }
    const double recall = pairs ? 100.0 * hit / pairs : 0, falsePct = notes ? 100.0 * flagged / notes : 0;
    std::printf("doubled: %d of %d octave-doubled melody notes marked (%.0f %%); chords and a solo voice %d of %d notes marked (%.1f %%)\n", hit, pairs,
                recall, flagged, notes, falsePct);
    expect(pairs > 20 && recall >= 60, "a melody doubled an octave below: 60 % or more of its notes read as one note marked doubled");
    expect(falsePct < 5, "chords and a solo voice: under 5 % of their notes marked doubled");
  }
  return finish();
}
