// Gridline - Scribe polyphonic renderer (PolyRender.h) on generated chords:
//   1. no edits: the take is the input, sample for sample
//   2. one chord note moved two semitones: under -24 dB of it left at its old pitch, it sounds at the new one, the
//      other notes of the chord keep their level (within 1.5 dB)
//   3. one chord note deleted: its own partials drop by 20 dB or more, the others stay
//   3b. K-470 K6, time moves: a chord note moved later leaves its old place (its own partials drop by 20 dB or more
//      there) and sounds at the new one as it did (its attack within 3 dB); a note made longer keeps its start and
//      sounds past its old end; away from the note the take is the input
//   4. the same take on 1 and 4 threads, and through the Scribe take renderer (CurveRenderer); a cancel leaves the input
//   5. memory: the renderer keeps the take and nothing the size of a spectrum of the whole take
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>
#include "../../src/engine/pitch/CurveRender.h"
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../../src/engine/pitch/PolyAnalysis.h"
#include "../../src/engine/pitch/PolyRender.h"
#include "../../src/engine/pitch/ScribeModel.h"
#include "../../src/engine/pitch/ScribePool.h"
#include "../Check.h"
#include "scribe_poly_synth.h"

namespace gp = gl::pitch;
namespace sc = gl::pitch::scribe;
namespace sp = scribe_poly;

namespace {

double hz(double m) { return 440.0 * std::exp2((m - 69.0) / 12.0); }

// Level (dB) of frequency f in x over [t0, t1) seconds (a Hann-windowed single-bin DFT).
double levelAt(const std::vector<float>& x, double sr, double t0, double t1, double f) {
  const int64_t a = static_cast<int64_t>(t0 * sr), b = std::min<int64_t>(static_cast<int64_t>(x.size()), static_cast<int64_t>(t1 * sr));
  double re = 0, im = 0, wsum = 0;
  for (int64_t i = a; i < b; ++i) {
    const double w = 0.5 - 0.5 * std::cos(2 * M_PI * (i - a + 0.5) / static_cast<double>(b - a));
    const double ph = 2 * M_PI * f * i / sr;
    re += w * x[static_cast<size_t>(i)] * std::cos(ph), im += w * x[static_cast<size_t>(i)] * std::sin(ph);
    wsum += w;
  }
  return 20 * std::log10(std::hypot(re, im) / std::max(1e-9, wsum) + 1e-12);
}

// Partials of `midi` (1..3) that no other note of `others` shares (within 3 %).
std::vector<double> ownPartials(double midi, const std::vector<double>& others) {
  std::vector<double> out;
  for (int h = 1; h <= 3; ++h) {
    const double f = h * hz(midi);
    bool shared = false;
    for (double o : others)
      for (int g = 1; g <= 12; ++g) shared = shared || std::fabs(g * hz(o) - f) < 0.03 * f;
    if (!shared) out.push_back(f);
  }
  return out;
}

}  // namespace

int main() {
  sp::Opts o;
  o.seed = 4901, o.kind = sp::Kind::Keys, o.seconds = 6, o.maxVoices = 3;
  const sp::Piece p = sp::make(o);
  auto audio = std::make_shared<const std::vector<std::vector<float>>>(std::vector<std::vector<float>>{p.x});
  auto an = std::make_shared<gp::MelodicAnalysis>();
  gp::analysePolyphonic(p.x.data(), static_cast<int64_t>(p.x.size()), p.sr, gp::PolySettings{}, *an);
  sc::SourceRef src{"poly", p.sr, static_cast<int64_t>(p.x.size()), 1};
  const sc::Model seeded = sc::seedFromAnalysis(*an, src, sc::AnalysisRef{});
  expect(seeded.notes.size() >= 6 && seeded.ana.mode == "polyphonic", "a model seeded from a polyphonic analysis is polyphonic");
  {
    sc::Model nm = seeded;
    sc::normalize(nm);
    bool overlaps = false;
    for (size_t i = 1; i < nm.notes.size(); ++i) overlaps = overlaps || nm.notes[i].t0 < nm.notes[i - 1].t1;
    expect(overlaps, "its notes keep overlapping once normalized");
  }

  // the chord in the middle: its notes in the model (a note found where the truth has one)
  const double tMid = 2.4;
  std::vector<size_t> chord;
  for (size_t i = 0; i < seeded.notes.size(); ++i) {
    const sc::NoteEdit& n = seeded.notes[i];
    if (n.t0 / p.sr < tMid - 0.3 && n.t1 / p.sr > tMid + 0.4) chord.push_back(i);
  }
  std::printf("chord at %.1f s: %zu notes\n", tMid, chord.size());
  expect(chord.size() >= 3, "the middle chord's notes are found");
  if (chord.size() < 3) return finish();
  std::vector<double> pitches;
  for (size_t i : chord) pitches.push_back(std::round(seeded.notes[i].orig));
  const size_t mv = chord[1];  // the middle note
  const double old = std::round(seeded.notes[mv].orig);
  std::vector<double> rest;
  for (double q : pitches)
    if (q != old) rest.push_back(q);
  const double w0 = tMid - 0.2, w1 = tMid + 0.4;

  gp::PolyRenderer r;
  expect(r.prepare(audio, p.sr, an), "prepare");

  // ---- 1. null
  r.setModel(seeded);
  r.render();
  expect(r.take()[0] == p.x && r.lastRendered() == 0, "no edits: the take is the input, sample for sample");

  // ---- 2. a note moved
  {
    sc::Model m = seeded;
    m.notes[mv].pitch = m.notes[mv].orig + 2;
    r.setModel(m);
    r.render();
    const std::vector<float>& y = r.take()[0];
    const std::vector<double> own = ownPartials(old, rest);
    double worst = -200;
    for (double f : own) worst = std::max(worst, levelAt(y, p.sr, w0, w1, f) - levelAt(p.x, p.sr, w0, w1, f));
    const std::vector<double> ownNew = ownPartials(old + 2, rest);
    double gained = -200;
    for (double f : ownNew) gained = std::max(gained, levelAt(y, p.sr, w0, w1, f) - levelAt(p.x, p.sr, w0, w1, f));
    double kept = 0;
    for (double q : rest)
      for (double f : ownPartials(q, {old, old + 2})) kept = std::max(kept, std::fabs(levelAt(y, p.sr, w0, w1, f) - levelAt(p.x, p.sr, w0, w1, f)));
    std::printf("moved %.0f -> %.0f: left at the old pitch %.1f dB (%zu partials), new pitch +%.1f dB, other notes within %.2f dB\n", old, old + 2, worst,
                own.size(), gained, kept);
    expect(!own.empty() && worst < -24, "a moved note leaves under -24 dB at its old pitch");
    expect(!ownNew.empty() && gained > 12, "a moved note sounds at its new pitch");
    expect(kept < 1.5, "the chord's other notes keep their level (within 1.5 dB)");
    bool same = true;
    for (size_t i = 0; i < y.size() && same; ++i)
      if (i / p.sr < seeded.notes[mv].t0 / p.sr - 0.2 || i / p.sr > seeded.notes[mv].t1 / p.sr + 0.2) same = y[i] == p.x[i];
    expect(same, "away from the moved note the take is the input, sample for sample");
  }
  // ---- 3. a note deleted
  {
    sc::Model m = seeded;
    m.notes[mv].on = false;
    r.setModel(m);
    r.render();
    const std::vector<float>& y = r.take()[0];
    double worst = -200;
    for (double f : ownPartials(old, rest)) worst = std::max(worst, levelAt(y, p.sr, w0, w1, f) - levelAt(p.x, p.sr, w0, w1, f));
    std::printf("deleted: its partials %.1f dB\n", worst);
    expect(worst < -20, "a deleted note's own partials drop by 20 dB or more");
  }
  // ---- 3b. time moves
  {
    const sc::NoteEdit& n0 = seeded.notes[mv];
    // the pitches of the other notes sounding in [a, b) seconds (their partials are not the moved note's own)
    auto othersIn = [&](double a, double b) {
      std::vector<double> o;
      for (size_t i = 0; i < seeded.notes.size(); ++i)
        if (i != mv && seeded.notes[i].t0 / p.sr < b && seeded.notes[i].t1 / p.sr > a) o.push_back(std::round(seeded.notes[i].orig));
      return o;
    };
    const double t0 = n0.t0 / p.sr, t1 = n0.t1 / p.sr, shift = 0.3;
    {
      sc::Model m = seeded;
      m.notes[mv].o0 = m.notes[mv].o1 = static_cast<int64_t>(shift * p.sr);
      r.setModel(m);
      r.render();
      const std::vector<float>& y = r.take()[0];
      // where it was: [t0 + 0.02, t0 + shift - 0.02)
      const double a0 = t0 + 0.02, a1 = t0 + shift - 0.02;
      double left = -200;
      const std::vector<double> ownOld = ownPartials(old, othersIn(a0, a1));
      for (double f : ownOld) left = std::max(left, levelAt(y, p.sr, a0, a1, f) - levelAt(p.x, p.sr, a0, a1, f));
      // where it is now: its attack, as it sounded where it was
      const double b0 = t0 + shift, b1 = t0 + shift + 0.2;
      double off = 0;
      const std::vector<double> ownNew = ownPartials(old, othersIn(b0, b1));
      for (double f : ownNew) off = std::max(off, std::fabs(levelAt(y, p.sr, b0, b1, f) - levelAt(p.x, p.sr, t0, t0 + 0.2, f)));
      std::printf("moved %.2f s later: left at the old time %.1f dB (%zu partials), attack at the new time within %.2f dB (%zu partials)\n", shift, left,
                  ownOld.size(), off, ownNew.size());
      expect(!ownOld.empty() && left < -20, "a note moved in time leaves its old place (20 dB or more)");
      expect(!ownNew.empty() && off < 3, "and sounds at the new one as it did (its attack within 3 dB)");
      bool same = true;
      for (size_t i = 0; i < y.size() && same; ++i)
        if (i / p.sr < t0 - 0.2 || i / p.sr > t1 + shift + 0.2) same = y[i] == p.x[i];
      expect(same, "away from the moved note the take is the input, sample for sample");
    }
    {
      sc::Model m = seeded;
      m.notes[mv].o1 = static_cast<int64_t>(0.5 * p.sr);  // half a second longer
      r.setModel(m);
      r.render();
      const std::vector<float>& y = r.take()[0];
      double start = 0, past = -200;
      for (double f : ownPartials(old, othersIn(t0, t0 + 0.2))) start = std::max(start, std::fabs(levelAt(y, p.sr, t0, t0 + 0.2, f) - levelAt(p.x, p.sr, t0, t0 + 0.2, f)));
      const std::vector<double> ownEnd = ownPartials(old, othersIn(t1 - 0.3, t1 + 0.3));
      for (double f : ownEnd) past = std::max(past, levelAt(y, p.sr, t1 - 0.3, t1 + 0.3, f) - levelAt(p.x, p.sr, t1 - 0.3, t1 + 0.3, f));
      std::printf("made 0.5 s longer: start within %.2f dB, around its old end +%.1f dB (%zu partials)\n", start, past, ownEnd.size());
      expect(start < 3, "a note made longer keeps its start (within 3 dB)");
      expect(!ownEnd.empty() && past > 6, "and sounds past its old end (over 6 dB more there)");
    }
  }
  // ---- 4. threads, cancel
  {
    sc::Model m = seeded;
    for (size_t i = 0; i < m.notes.size(); ++i)
      if (i % 2 == 0) m.notes[i].pitch = m.notes[i].orig + (i % 4 == 0 ? 1.f : -1.f);
    gp::ScribePool& pool = gp::ScribePool::get();
    pool.setThreads(1);
    r.setModel(m);
    r.render();
    const std::vector<float> one = r.take()[0];
    pool.setThreads(4);
    r.render();
    expect(r.take()[0] == one && r.lastRendered() > 2, "the same take on 1 and 4 threads");
    // the take renderer every Scribe uses hands a polyphonic analysis to this renderer
    gp::CurveRenderer cr;
    cr.prepare(audio, p.sr, an);
    cr.setModel(m);
    cr.render();
    expect(cr.take()[0] == one && cr.lastRendered() == r.lastRendered(), "the Scribe take renderer renders a polyphonic analysis the same way");
    std::atomic<bool> stop{true};
    expect(!r.render({}, &stop) && r.take()[0] == p.x, "a cancelled render leaves the input");
    pool.setThreads(0);
  }
  // ---- 5. memory
  {
    const size_t takeBytes = p.x.size() * sizeof(float);
    std::printf("renderer memory %.2f MB (the take %.2f MB)\n", static_cast<double>(r.memoryBytes()) / 1048576.0, static_cast<double>(takeBytes) / 1048576.0);
    expect(r.memoryBytes() < takeBytes + (1u << 20), "the renderer keeps the take and under 1 MB more");
  }
  return finish();
}
