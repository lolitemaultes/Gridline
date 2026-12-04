// Gridline - Scribe melodic analysis (K-84 phase 1): pitch track, voicing, notes, vibrato, pitch
// marks, consonants, key, the .glpitch file, the worker with its caches, extremes and speed, all
// on synthetic sung melodies with exact truth (tests/packs/scribe_synth.h). Silent: nothing plays.
// The accuracy table is printed; the asserted bounds are the plan's targets (PLAN.md 3.9).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <limits>
#include <string>
#include <thread>
#include <vector>
#include "../../src/engine/pitch/AnalysisFile.h"
#include "../../src/engine/pitch/AnalysisWorker.h"
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../Check.h"
#include "scribe_synth.h"

namespace gp = gl::pitch;
namespace ss = scribe_synth;

namespace {

double pct(std::vector<double> v, double q) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[std::min(v.size() - 1, static_cast<size_t>(q * static_cast<double>(v.size() - 1) + 0.5))];
}

struct Score {
  std::vector<double> centsErr;  // voiced frames (both)
  long gross = 0, octave = 0, both = 0;
  long tp = 0, fp = 0, fn = 0;     // voicing, frames away from edges
  long notesTruth = 0, notesFound = 0, notesMatched = 0;
  std::vector<double> onsetErr, offsetErr, notePitchErr;
  void frames(const ss::Voice& v, const gp::MelodicAnalysis& a) {
    const double sr = v.sr;
    const int64_t edge = static_cast<int64_t>(0.012 * sr);
    for (size_t i = 0; i < a.f0.size(); ++i) {
      const int64_t s = static_cast<int64_t>(i) * a.hop;
      if (s >= static_cast<int64_t>(v.midi.size())) break;
      const double tm = v.midi[static_cast<size_t>(s)];
      const bool tv = tm > 0;
      bool nearEdge = false;
      for (int64_t k : {s - edge, s + edge})
        if (k < 0 || k >= static_cast<int64_t>(v.midi.size()) || (v.midi[static_cast<size_t>(k)] > 0) != tv) nearEdge = true;
      if (nearEdge) continue;
      const bool dv = a.f0[i] > 0;
      if (tv && dv) ++tp;
      else if (dv) ++fp;
      else if (tv) ++fn;
      if (tv && dv) {
        const double e = (a.f0[i] - tm) * 100.0;
        ++both;
        if (std::fabs(e) > 50) ++gross;
        const double oct = std::fabs(e) / 1200.0;
        if (std::fabs(e) > 600 && std::fabs(oct - std::round(oct)) < 0.1) ++octave;
        centsErr.push_back(std::fabs(e));
      }
    }
  }
  void notes(const ss::Voice& v, const gp::MelodicAnalysis& a) {
    notesTruth += static_cast<long>(v.notes.size());
    notesFound += static_cast<long>(a.notes.size());
    std::vector<bool> used(a.notes.size(), false);
    for (const ss::TNote& t : v.notes) {
      int best = -1;
      double bd = 1e9;
      for (size_t k = 0; k < a.notes.size(); ++k) {
        if (used[k]) continue;
        const double on = a.notes[k].start / v.sr;
        const double d = std::fabs(on - t.t0);
        if (d <= 0.05 && std::fabs(a.notes[k].pitch - t.midi) < 0.5 && d < bd) bd = d, best = static_cast<int>(k);
      }
      if (best < 0) continue;
      used[static_cast<size_t>(best)] = true;
      ++notesMatched;
      onsetErr.push_back(bd * 1000);
      offsetErr.push_back(std::fabs(a.notes[static_cast<size_t>(best)].end / v.sr - t.t1) * 1000);
      // The note's true centre: the median of the sung line over its middle (drift moves it off
      // the written note by a few cents).
      std::vector<double> line;
      const double d = t.t1 - t.t0;
      for (double u = t.t0 + 0.2 * d; u < t.t1 - 0.2 * d; u += 0.001) line.push_back(v.midiAt(u));
      std::sort(line.begin(), line.end());
      const double centre = line.empty() ? t.midi : line[line.size() / 2];
      notePitchErr.push_back(std::fabs(a.notes[static_cast<size_t>(best)].pitch - centre) * 100);
    }
  }
  double f1() const { return tp ? 2.0 * tp / (2.0 * tp + fp + fn) : 0.0; }
  double noteF() const {
    const double p = notesFound ? static_cast<double>(notesMatched) / notesFound : 0, r = notesTruth ? static_cast<double>(notesMatched) / notesTruth : 0;
    return p + r > 0 ? 2 * p * r / (p + r) : 0.0;
  }
  void print(const char* name) const {
    std::printf("| %-22s | %5.2f | %5.2f | %5.2f | %5.2f | %5.3f | %5.3f | %3ld/%3ld/%3ld | %5.1f / %5.1f | %5.1f | %5.1f |\n", name, pct(centsErr, 0.5), pct(centsErr, 0.95),
                both ? 100.0 * gross / both : 0.0, both ? 100.0 * octave / both : 0.0, f1(), noteF(), notesMatched, notesTruth, notesFound, pct(onsetErr, 0.5),
                pct(onsetErr, 0.95), pct(offsetErr, 0.5), pct(notePitchErr, 0.5));
  }
  void add(const Score& o) {
    centsErr.insert(centsErr.end(), o.centsErr.begin(), o.centsErr.end());
    gross += o.gross, octave += o.octave, both += o.both, tp += o.tp, fp += o.fp, fn += o.fn;
    notesTruth += o.notesTruth, notesFound += o.notesFound, notesMatched += o.notesMatched;
    onsetErr.insert(onsetErr.end(), o.onsetErr.begin(), o.onsetErr.end());
    offsetErr.insert(offsetErr.end(), o.offsetErr.begin(), o.offsetErr.end());
    notePitchErr.insert(notePitchErr.end(), o.notePitchErr.begin(), o.notePitchErr.end());
  }
};

gp::MelodicSettings rangeFor(double lo, double hi) {
  gp::MelodicSettings s;
  s.fminHz = 440.0 * std::exp2((lo - 3 - 69.0) / 12.0);
  s.fmaxHz = 440.0 * std::exp2((hi + 4 - 69.0) / 12.0);
  return s;
}

// Analyser version 2 groups the quick steps of a fast run into one note at the default sensitivity
// (a sung run is one gesture to edit); the per-step accuracy of the fast set is measured at 0.8, where
// every step is still its own note. The grouping itself is checked on its own below.
Score run(const ss::Opts& o, gp::MelodicAnalysis* keep = nullptr) {
  const ss::Voice v = ss::sing(o);
  gp::MelodicAnalysis a;
  gp::MelodicSettings st = rangeFor(o.lo, o.hi);
  if (o.fast) st.sensitivity = 0.8;
  const bool ok = gp::analyseMelodic(v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, st, a);
  Score sc;
  if (!ok) return sc;
  sc.frames(v, a);
  sc.notes(v, a);
  if (keep) *keep = std::move(a);
  return sc;
}

bool sameAnalysis(const gp::MelodicAnalysis& a, const gp::MelodicAnalysis& b) {
  if (a.f0 != b.f0 || a.centre != b.centre || a.voicing != b.voicing || a.levelDb != b.levelDb || a.marks != b.marks || a.onsets != b.onsets) return false;
  if (a.notes.size() != b.notes.size() || a.consonants.size() != b.consonants.size()) return false;
  for (size_t i = 0; i < a.notes.size(); ++i) {
    const gp::Note &p = a.notes[i], &q = b.notes[i];
    if (p.start != q.start || p.end != q.end || p.pitch != q.pitch || p.levelDb != q.levelDb || p.drift != q.drift || p.vibRate != q.vibRate ||
        p.vibDepth != q.vibDepth || p.vibStart != q.vibStart || p.vibEnd != q.vibEnd || p.vibOnset != q.vibOnset || p.confidence != q.confidence)
      return false;
  }
  for (size_t i = 0; i < a.consonants.size(); ++i)
    if (a.consonants[i].start != b.consonants[i].start || a.consonants[i].end != b.consonants[i].end || a.consonants[i].kind != b.consonants[i].kind) return false;
  return a.tuning == b.tuning && a.key.root == b.key.root && a.key.minor == b.key.minor && a.hop == b.hop && a.frames == b.frames && a.sampleRate == b.sampleRate;
}

}  // namespace

int main() {
  // ---------------------------------------------------------------- accuracy on synthetic melodies
  std::printf("| set                    | med ct | p95 ct | gross%% | oct%% | voice F1 | note F | match/truth/found | onset med/p95 ms | offset med ms | note pitch med ct |\n");
  struct Set {
    const char* name;
    double lo, hi;
    bool fast;
    double breath;
    double sr;
  };
  const Set sets[] = {
      {"bass E2-C4", 40, 60, false, 0.004, 48000},   {"tenor C3-G4", 48, 67, false, 0.004, 48000},
      {"alto G3-D5", 55, 74, false, 0.004, 44100},   {"soprano C4-A#5", 60, 82, false, 0.004, 48000},
      {"breathy alto", 55, 74, false, 0.02, 48000},  {"fast run tenor", 48, 67, true, 0.004, 48000},
  };
  Score total, totalNormal;
  for (const Set& st : sets) {
    Score sc;
    for (uint64_t seed = 1; seed <= 3; ++seed) {
      ss::Opts o;
      o.seed = seed * 101 + static_cast<uint64_t>(st.lo);
      o.lo = st.lo, o.hi = st.hi, o.fast = st.fast, o.breath = st.breath, o.sr = st.sr;
      o.root = static_cast<int>(seed * 5 % 12);
      o.minor = seed == 2;
      o.seconds = 16;
      sc.add(run(o));
    }
    sc.print(st.name);
    total.add(sc);
    if (!st.fast && st.breath < 0.01) totalNormal.add(sc);
  }
  total.print("ALL");
  // Plan targets (synthetic, exact truth): median < 2 ct, p95 < 8 ct, gross < 0.5 %, octave 0 %,
  // voicing F1 > 0.97, note F > 0.95.
  expect(pct(total.centsErr, 0.5) < 2.0, "frame pitch: median error under 2 cents");
  expect(pct(total.centsErr, 0.95) < 8.0, "frame pitch: p95 error under 8 cents");
  expect(total.both && 100.0 * total.gross / total.both < 0.5, "frame pitch: gross errors (over 50 ct) under 0.5 %");
  expect(total.octave == 0, "frame pitch: no octave errors");
  expect(total.f1() > 0.97, "voicing F1 over 0.97");
  expect(total.noteF() > 0.95, "note F-measure (onset within 50 ms, pitch within 50 ct) over 0.95");
  expect(pct(total.onsetErr, 0.5) < 15, "note onsets: median error under 15 ms");
  expect(pct(total.notePitchErr, 0.5) < 5, "note centre pitch: median error under 5 cents");

  // ---------------------------------------------------------------- key detection, 24 keys
  {
    int exact = 0, relative = 0, fifth = 0, total24 = 0;
    for (int minor = 0; minor < 2; ++minor)
      for (int root = 0; root < 12; ++root)
        for (uint64_t seed = 1; seed <= 2; ++seed) {
          ss::Opts o;
          o.seed = seed * 7919 + static_cast<uint64_t>(root * 13 + minor);
          o.root = root, o.minor = minor == 1;
          o.lo = 52, o.hi = 72, o.seconds = 30;
          const ss::Voice v = ss::sing(o);
          gp::MelodicAnalysis a;
          gp::analyseMelodic(v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, rangeFor(o.lo, o.hi), a);
          ++total24;
          if (a.key.root == root && a.key.minor == o.minor) ++exact;
          else if (a.key.minor != o.minor && a.key.root == (o.minor ? (root + 3) % 12 : (root + 9) % 12)) ++relative;
          else if (a.key.minor == o.minor && (a.key.root == (root + 7) % 12 || a.key.root == (root + 5) % 12)) ++fifth;
        }
    std::printf("key: %d/%d exact (%.1f %%), relative %d, fifth %d, other %d\n", exact, total24, 100.0 * exact / total24, relative, fifth,
                total24 - exact - relative - fifth);
    expect(exact >= total24 * 85 / 100, "key: at least 85 % exact over 24 keys");
    expect(exact + relative >= total24 * 95 / 100, "key: at least 95 % right or the relative key");
  }

  // ---------------------------------------------------------------- a singer tuned 38 ct sharp
  {
    int right = 0;
    double worst = 0;
    for (uint64_t seed = 1; seed <= 6; ++seed) {
      ss::Opts o;
      o.seed = seed * 17, o.root = static_cast<int>(seed * 7 % 12), o.minor = seed % 2 == 0, o.seconds = 30, o.detune = 0.38;
      const ss::Voice v = ss::sing(o);
      gp::MelodicAnalysis a;
      gp::analyseMelodic(v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, rangeFor(o.lo, o.hi), a);
      worst = std::max(worst, std::fabs(a.tuning - 0.38));
      if (a.key.root == o.root && a.key.minor == o.minor) ++right;
    }
    std::printf("detuned +38 ct: tuning error at most %.1f ct, key %d/6\n", worst * 100, right);
    expect(worst < 0.03, "a singer's own tuning is found within 3 ct");
    expect(right >= 5, "the key is still found with the singer 38 ct sharp");
  }

  // ---------------------------------------------------------------- fast runs are one gesture
  {
    // A legato major scale up and down an octave with a light vibrato: quick (150 ms a step) and slow
    // (450 ms a step), 25 ms glides, then the same quick run sung with a new attack on every step.
    auto scale = [](double stepSec, bool attacks) {
      const double sr = 48000;
      const int steps[] = {0, 2, 4, 5, 7, 9, 11, 12, 11, 9, 7, 5, 4, 2, 0};
      const int nSteps = 15;
      const double lead = 0.2, total = lead + nSteps * stepSec + 0.2;
      std::vector<float> x(static_cast<size_t>(total * sr), 0.f);
      double ph = 0;
      for (size_t i = 0; i < x.size(); ++i) {
        const double t = static_cast<double>(i) / sr - lead;
        if (t < 0 || t >= nSteps * stepSec) continue;
        const int k = std::min(nSteps - 1, static_cast<int>(t / stepSec));
        const double u = t - k * stepSec;
        double m = 55 + steps[k];
        if (k > 0 && u < 0.025) m = 55 + steps[k - 1] + (steps[k] - steps[k - 1]) * (u / 0.025);
        m += 0.08 * std::sin(2 * M_PI * 5.5 * t);
        const double f = 440.0 * std::exp2((m - 69) / 12);
        ph += 2 * M_PI * f / sr;
        double env = std::min(1.0, t / 0.03) * std::min(1.0, (nSteps * stepSec - t) / 0.03);
        if (attacks) env *= std::min(1.0, 0.1 + u / 0.03) * std::min(1.0, 0.1 + (stepSec - u) / 0.02);
        double y = 0;
        for (int h = 1; h <= 8; ++h) y += std::sin(h * ph) / h;
        x[i] = static_cast<float>(0.25 * env * y);
      }
      return x;
    };
    auto count = [&](const std::vector<float>& x, double sens) {
      gp::MelodicAnalysis a;
      gp::MelodicSettings st = rangeFor(50, 72);
      st.sensitivity = sens;
      gp::analyseMelodic(x.data(), static_cast<int64_t>(x.size()), 48000, st, a);
      return a.notes.size();
    };
    const std::vector<float> quick = scale(0.15, false), slow = scale(0.45, false), tongued = scale(0.15, true);
    const size_t nq = count(quick, 0.5), nqs = count(quick, 0.8), ns = count(slow, 0.5), nt = count(tongued, 0.5);
    std::printf("fast run: quick legato %zu notes (sensitivity 0.8: %zu), slow legato %zu, quick with attacks %zu (15 steps)\n", nq, nqs, ns, nt);
    expect(nq >= 2 && nq <= 5, "a quick legato run reads as a few notes (up, turn, down), not one per step");
    expect(nqs >= 14, "at sensitivity 0.8 every step of a quick run is its own note");
    expect(ns >= 14 && ns <= 16, "a slow legato scale keeps one note per step (each step holds)");
    expect(nt >= 14, "a quick run with a new attack on each step keeps one note per step");
  }

  // ---------------------------------------------------------------- one long note: vibrato fit, marks
  {
    ss::Opts o;
    o.seed = 3, o.lo = 57, o.hi = 57, o.seconds = 2.4, o.single = true;
    const ss::Voice v = ss::sing(o);
    gp::MelodicAnalysis a;
    gp::analyseMelodic(v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, rangeFor(50, 64), a);
    expect(a.notes.size() == 1, "a single sung note with vibrato reads as one note");
    // The truth vibrato: re-derive the generator's rate and depth from the truth pitch line.
    if (!a.notes.empty()) {
      const gp::Note& n = a.notes[0];
      const double rate = 5.6, peak = 0.45;  // the generator's single note
      std::printf("vibrato: found rate %.2f Hz depth %.3f st (start %.3f end %.3f onset %.2f s); truth %.2f Hz %.3f st\n", n.vibRate, n.vibDepth,
                  n.vibStart, n.vibEnd, n.vibOnset, rate, peak);
      expect(std::fabs(n.vibRate - rate) < 0.25, "vibrato rate within 0.25 Hz");
      expect(std::fabs(n.vibEnd - peak) < 0.1 * peak, "vibrato depth (full, over the last third) within 10 %");
      expect(n.vibStart < n.vibEnd, "vibrato depth grows over the note (delayed onset)");
      expect(n.vibOnset > 0.25 && n.vibOnset < 0.55, "vibrato onset found where it starts (0.3 s delay, 0.2 s fade)");
      std::vector<double> line;
      for (double u = 0.24; u < 2.16; u += 0.001) line.push_back(v.midiAt(u));  // the span the note's centre is taken over
      std::sort(line.begin(), line.end());
      expect(std::fabs(n.pitch - line[line.size() / 2]) < 0.05, "centre pitch within 5 ct of the sung line's centre, with vibrato");
    }
    // Marks: one per period, phase-locked to the glottal epochs.
    std::vector<double> rel;
    long bad = 0;
    for (size_t i = 1; i < a.marks.size(); ++i) {
      const double m = static_cast<double>(a.marks[i]);
      const double T = v.sr / (440.0 * std::exp2((v.midiAt(m / v.sr) - 69.0) / 12.0));
      const double sp = static_cast<double>(a.marks[i] - a.marks[i - 1]);
      if (std::fabs(sp - T) > 0.05 * T) ++bad;
      auto it = std::lower_bound(v.epochs.begin(), v.epochs.end(), m);
      if (it != v.epochs.end()) {
        double ph = (*it - m) / T;
        rel.push_back(ph - std::floor(ph));
      }
    }
    double cs = 0, sn = 0;
    for (double p : rel) cs += std::cos(2 * ss::kPi * p), sn += std::sin(2 * ss::kPi * p);
    const double lock = rel.empty() ? 0 : std::hypot(cs, sn) / static_cast<double>(rel.size());
    const double expectMarks = 2.0 * 220.0;  // 2 s of A3
    std::printf("marks: %zu (about %.0f expected), spacing off by >5 %%: %ld, phase lock %.3f\n", a.marks.size(), expectMarks, bad, lock);
    expect(a.marks.size() > 380 && a.marks.size() < 500, "one pitch mark per period");
    expect(bad <= 2, "mark spacing follows the period");
    expect(lock > 0.95, "marks keep the same phase of the waveform (locked to the glottal epochs)");
  }

  // ---------------------------------------------------------------- consonants
  {
    int found[3] = {}, truth[3] = {}, right[3] = {};
    for (uint64_t seed = 1; seed <= 6; ++seed) {
      ss::Opts o;
      o.seed = seed * 31, o.lo = 52, o.hi = 70, o.seconds = 16;
      const ss::Voice v = ss::sing(o);
      gp::MelodicAnalysis a;
      gp::analyseMelodic(v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, rangeFor(o.lo, o.hi), a);
      for (const ss::TSpan& t : v.spans) {
        ++truth[t.kind];
        for (const gp::ConsonantSpan& c : a.consonants) {
          const double c0 = c.start / v.sr, c1 = c.end / v.sr;
          if (c1 > t.t0 && c0 < t.t1) {
            ++found[t.kind];
            if (static_cast<int>(c.kind) == t.kind) ++right[t.kind];
            break;
          }
        }
      }
    }
    std::printf("consonants: sibilant %d/%d found, %d right; plosive %d/%d, %d right; breath %d/%d, %d right\n", found[0], truth[0], right[0], found[1], truth[1],
                right[1], found[2], truth[2], right[2]);
    expect(found[0] >= truth[0] * 95 / 100 && right[0] >= truth[0] * 9 / 10, "sibilants found and classed");
    expect(found[1] >= truth[1] * 9 / 10 && right[1] >= truth[1] * 8 / 10, "plosive bursts found and classed");
    expect(found[2] >= truth[2] * 9 / 10 && right[2] >= truth[2] * 8 / 10, "breaths found and classed");
  }

  // ---------------------------------------------------------------- determinism, file round trip
  ss::Opts base;
  base.seed = 77, base.seconds = 8;
  const ss::Voice bv = ss::sing(base);
  gp::MelodicAnalysis a1, a2;
  gp::analyseMelodic(bv.x.data(), static_cast<int64_t>(bv.x.size()), bv.sr, gp::MelodicSettings{}, a1);
  gp::analyseMelodic(bv.x.data(), static_cast<int64_t>(bv.x.size()), bv.sr, gp::MelodicSettings{}, a2);
  expect(sameAnalysis(a1, a2), "the same input analyses to the same result");
  {
    const std::vector<uint8_t> b = gp::encodeAnalysis(a1, "sha-test");
    gp::MelodicAnalysis r;
    gp::AnalysisFileInfo info;
    std::string err;
    expect(gp::decodeAnalysis(b.data(), b.size(), r, &info, &err) && sameAnalysis(a1, r), "analysis file round trip is exact");
    expect(info.sourceId == "sha-test" && info.analyserVersion == gp::kMelodicAnalyserVersion && info.formatVersion == gp::kAnalysisFormatVersion,
           "analysis file keeps source id and versions");
    std::vector<uint8_t> bad = b;
    bad[bad.size() / 2] ^= 0x40;
    expect(!gp::decodeAnalysis(bad.data(), bad.size(), r, nullptr, &err), "a damaged analysis file is refused (hash)");
    expect(!gp::decodeAnalysis(b.data(), b.size() - 5, r), "a truncated analysis file is refused");
    std::vector<uint8_t> newer = b;
    newer[8] = static_cast<uint8_t>(gp::kAnalysisFormatVersion + 1);
    expect(!gp::decodeAnalysis(newer.data(), newer.size(), r, nullptr, &err), "an analysis file from a newer format is refused");
    expect(!gp::decodeAnalysis(nullptr, 0, r) && !gp::decodeAnalysis(b.data(), 7, r), "empty and tiny input refused");
    // Fuzz: random single-byte damage never crashes and is never accepted.
    uint64_t z = 9;
    int accepted = 0;
    for (int k = 0; k < 300; ++k) {
      std::vector<uint8_t> f = b;
      z = z * 6364136223846793005ull + 1;
      f[static_cast<size_t>((z >> 33) % f.size())] ^= static_cast<uint8_t>(1 + ((z >> 20) & 0x7f));
      if (gp::decodeAnalysis(f.data(), f.size(), r)) ++accepted;
    }
    expect(accepted == 0, "damaged analysis files are never accepted");
    const std::string k1 = gp::analysisKey("a", gp::MelodicSettings{}), k2 = gp::analysisKey("b", gp::MelodicSettings{});
    gp::MelodicSettings s2;
    s2.sensitivity = 0.7;
    expect(k1 != k2 && k1 != gp::analysisKey("a", s2) && k1 != gp::analysisKey("a", gp::MelodicSettings{}, gp::kMelodicAnalyserVersion + 1) && k1.size() == 16,
           "cache key follows source, settings and analyser version");
  }

  // ---------------------------------------------------------------- worker, caches, progress, cancel
  {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("gl_scribe_cache_" + std::to_string(static_cast<long long>(std::chrono::steady_clock::now().time_since_epoch().count())));
    fs::create_directories(dir);
    auto mono = std::make_shared<const std::vector<float>>(bv.x);
    {
      gp::AnalysisWorker w(dir.string());
      auto j = w.request("src1", mono, bv.sr, gp::MelodicSettings{});
      auto j2 = w.request("src1", mono, bv.sr, gp::MelodicSettings{});
      expect(j == j2, "asking twice for a queued analysis gives the same job");
      float last = 0;
      bool monotonic = true;
      for (int k = 0; k < 4000 && !j->finished(); ++k) {
        const float p = j->progress();
        if (p + 1e-6f < last) monotonic = false;
        last = p;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
      w.waitIdle(20000);
      expect(j->state() == gp::AnalysisJob::Done && j->result() && sameAnalysis(*j->result(), a1), "the worker's result equals a direct analysis");
      expect(monotonic && j->progress() == 1.f, "progress only grows and ends at 1");
      expect(w.cached("src1", gp::MelodicSettings{}) != nullptr, "the finished analysis is in the memory cache");
      auto j3 = w.request("src1", mono, bv.sr, gp::MelodicSettings{});
      expect(j3->state() == gp::AnalysisJob::Done && w.computed() == 1, "a cached analysis is not computed again");
      expect(fs::exists(w.cachePath(j->key())), "the analysis file is written to the cache folder");
    }
    {
      gp::AnalysisWorker w(dir.string());
      auto j = w.request("src1", mono, bv.sr, gp::MelodicSettings{});
      w.waitIdle(20000);
      expect(j->state() == gp::AnalysisJob::Done && j->fromDisk() && w.computed() == 0 && sameAnalysis(*j->result(), a1),
             "a new worker reads the analysis file back instead of analysing");
      // Cancel a long job promptly.
      ss::Opts lo;
      lo.seed = 5, lo.seconds = 120;
      auto big = std::make_shared<const std::vector<float>>(ss::sing(lo).x);
      auto jb = w.request("big", big, 48000, gp::MelodicSettings{});
      for (int k = 0; k < 2000 && jb->state() == gp::AnalysisJob::Queued; ++k) std::this_thread::sleep_for(std::chrono::milliseconds(1));
      const auto t0 = std::chrono::steady_clock::now();
      jb->cancel();
      w.waitIdle(10000);
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      std::printf("cancel took %.0f ms\n", ms);
      expect(jb->state() == gp::AnalysisJob::Cancelled && !jb->result() && ms < 1500, "a running analysis stops soon after cancel");
      expect(!fs::exists(w.cachePath(jb->key())), "a cancelled analysis writes no file");
    }
    // A corrupt cache file is ignored and recomputed.
    {
      gp::AnalysisWorker w(dir.string());
      const std::string p = w.cachePath(gp::analysisKey("src1", gp::MelodicSettings{}));
      { FILE* f = std::fopen(p.c_str(), "r+b"); if (f) { std::fseek(f, 40, SEEK_SET); std::fputc(0x55, f); std::fclose(f); } }
      auto j = w.request("src1", mono, bv.sr, gp::MelodicSettings{});
      w.waitIdle(20000);
      expect(j->state() == gp::AnalysisJob::Done && !j->fromDisk() && w.computed() == 1, "a damaged cache file is recomputed");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
  }

  // ---------------------------------------------------------------- extremes
  {
    gp::MelodicAnalysis a;
    std::vector<float> z(48000, 0.f);
    expect(gp::analyseMelodic(z.data(), 48000, 48000, {}, a) && a.notes.empty() && a.consonants.empty(), "silence: no notes, no consonants");
    uint64_t q = 1;
    std::vector<float> wn(96000);
    for (float& v : wn) q = q * 6364136223846793005ull + 1, v = static_cast<float>((static_cast<double>(q >> 11) / 9007199254740992.0 - 0.5) * 0.5);
    gp::analyseMelodic(wn.data(), 96000, 48000, {}, a);
    long voiced = 0;
    for (float f : a.f0) voiced += f > 0;
    expect(a.notes.size() <= 1 && voiced < static_cast<long>(a.f0.size()) / 20, "white noise: no notes");
    std::vector<float> nanv = bv.x;
    for (size_t i = 0; i < nanv.size(); i += 997) nanv[i] = std::numeric_limits<float>::quiet_NaN();
    nanv[5] = std::numeric_limits<float>::infinity();
    expect(gp::analyseMelodic(nanv.data(), static_cast<int64_t>(nanv.size()), bv.sr, {}, a) && !a.notes.empty(), "NaN and Inf samples read as silence");
    bool finite = true;
    for (float f : a.f0) finite = finite && std::isfinite(f);
    for (const gp::Note& n : a.notes) finite = finite && std::isfinite(n.pitch) && std::isfinite(n.vibDepth) && std::isfinite(n.levelDb);
    expect(finite, "results are finite");
    std::vector<float> dc(48000, 0.5f);
    expect(gp::analyseMelodic(dc.data(), 48000, 48000, {}, a) && a.notes.empty(), "DC: no notes");
    expect(!gp::analyseMelodic(bv.x.data(), 10, 48000, {}, a) && !gp::analyseMelodic(nullptr, 1000, 48000, {}, a) &&
               !gp::analyseMelodic(bv.x.data(), 1000, 0, {}, a),
           "unusable input refused");
    gp::MelodicSettings wild;
    wild.fminHz = -5, wild.fmaxHz = 1e9, wild.sensitivity = 7, wild.hopSeconds = 0, wild.a4 = std::nan("");
    expect(gp::analyseMelodic(bv.x.data(), static_cast<int64_t>(bv.x.size()), bv.sr, wild, a), "wild settings are clamped");
    // 96 kHz and a clipped (square-ish) voice.
    ss::Opts o96;
    o96.seed = 8, o96.sr = 96000, o96.seconds = 6;
    const ss::Voice v96 = ss::sing(o96);
    std::vector<float> clip = v96.x;
    for (float& v : clip) v = std::clamp(v * 6.f, -0.5f, 0.5f);  // about 12 dB into hard clipping
    gp::analyseMelodic(clip.data(), static_cast<int64_t>(clip.size()), 96000, rangeFor(o96.lo, o96.hi), a);
    Score sc;
    sc.frames(v96, a);
    sc.notes(v96, a);
    std::printf("96 kHz clipped (x6): median %.2f ct, gross %.2f %%, octave %.2f %%, voicing F1 %.3f, note F %.3f\n", pct(sc.centsErr, 0.5), sc.both ? 100.0 * sc.gross / sc.both : 0,
                sc.both ? 100.0 * sc.octave / sc.both : 0, sc.f1(), sc.noteF());
    expect(sc.both > 0 && 100.0 * sc.gross / sc.both < 3 && sc.noteF() > 0.85, "96 kHz, hard-clipped voice still tracks");
    {  // Reported only (not asserted): 48 / 96 kHz, clean and driven 26 dB into hard clipping.
      for (int variant = 0; variant < 4; ++variant) {
        ss::Opts ov;
        ov.seed = 8, ov.sr = variant & 1 ? 96000 : 48000, ov.seconds = 6;
        const ss::Voice vv = ss::sing(ov);
        std::vector<float> xx = vv.x;
        if (variant & 2)
          for (float& q2 : xx) q2 = std::clamp(q2 * 20.f, -0.5f, 0.5f);
        gp::analyseMelodic(xx.data(), static_cast<int64_t>(xx.size()), vv.sr, rangeFor(ov.lo, ov.hi), a);
        Score s2;
        s2.frames(vv, a);
        std::vector<double> e = s2.centsErr;
        std::sort(e.begin(), e.end());
        std::printf("report sr=%.0f clipped-x20=%d: gross %.2f %%, octave %.2f %%, p90 %.1f ct\n", vv.sr, variant >> 1, 100.0 * s2.gross / std::max(1L, s2.both),
                    100.0 * s2.octave / std::max(1L, s2.both), pct(e, 0.9));
      }
    }
    // Cancel flag already set: returns false at once.
    std::atomic<bool> c{true};
    expect(!gp::analyseMelodic(bv.x.data(), static_cast<int64_t>(bv.x.size()), bv.sr, {}, a, {}, &c) && a.notes.empty(), "a set cancel flag stops the analysis");
  }

  // ---------------------------------------------------------------- speed
  {
    ss::Opts o;
    o.seed = 11, o.seconds = 60;
    const ss::Voice v = ss::sing(o);
    gp::MelodicAnalysis a;
    const auto t0 = std::chrono::steady_clock::now();
    gp::analyseMelodic(v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, gp::MelodicSettings{}, a);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("speed: 60 s of 48 kHz mono analysed in %.2f s (%zu notes)\n", s, a.notes.size());
    expect(s < 12.0, "a minute of audio analyses in well under 12 s (target 4 s on an idle Mac)");
  }
  return finish();
}
