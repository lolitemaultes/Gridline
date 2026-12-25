// Gridline - Scribe analyser 3 (melodic): what it reads better than analyser 2, on generated singing with exact
// truth (seeds other than the bench's own):
//   1. fast passages: a note per step (note F), the low voice too
//   2. breathy voice: no octave slips, no extra notes where the voicing drops for a moment
//   3. vibrato and scoops stay one note; quick scale runs stay one gesture (as with analyser 2)
//   4. confidence: the chance a note is right (low on chords read as a melody, with a reason; high on clear singing;
//      notes under one half are wrong at least as often as right); the reason survives the analysis file
//   5. versions: a new analysis is made by analyser 3; analyser 2 is still the frozen one
// `--analyser 2` runs the same quality checks on analyser 2 (they fail there: the evidence for this slice).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "../../src/engine/pitch/AnalysisFile.h"
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../../src/engine/pitch/ScribeEngine.h"
#include "../Check.h"
#include "scribe_bench.h"
#include "scribe_poly_synth.h"
#include "scribe_synth.h"

namespace gp = gl::pitch;
namespace sb = scribe_bench;
namespace ss = scribe_synth;
namespace sp = scribe_poly;

namespace {

uint32_t gVersion = gp::kMelodicAnalyserVersion;
std::vector<std::pair<float, bool>> gAll;  // every note read: confidence, right

gp::MelodicSettings rangeFor(double lo, double hi) {
  gp::MelodicSettings s;
  s.fminHz = std::min(65.0, 440.0 * std::exp2((lo - 69 - 3) / 12.0));
  s.fmaxHz = std::max(1100.0, 440.0 * std::exp2((hi - 69 + 3) / 12.0));
  return s;
}

struct Res {
  sb::FrameScore fr;
  sb::NoteScore nt;
  std::vector<std::pair<float, bool>> conf;  // per found note: confidence, right
};

Res runSet(double lo, double hi, bool fast, double vib, double breath, int seeds, uint64_t base) {
  Res r;
  for (int s = 1; s <= seeds; ++s) {
    ss::Opts o;
    o.seed = base + static_cast<uint64_t>(s) * 7919;
    o.lo = lo, o.hi = hi, o.fast = fast, o.vibProb = vib, o.breath = breath, o.seconds = 20, o.root = static_cast<int>(o.seed % 12);
    const ss::Voice v = ss::sing(o);
    gp::MelodicAnalysis a;
    gp::analyseMelodicVersion(gVersion, v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, rangeFor(lo, hi), a);
    r.fr.add(sb::scoreTrack(a, [&](double t) { return v.midiAt(t); }));
    std::vector<sb::TruthNote> tr;
    for (const auto& n : v.notes) tr.push_back({n.t0, n.t1, n.midi, 0});
    r.nt.add(sb::scoreNotes(a.notes, a.sampleRate, tr));
    for (const gp::Note& n : a.notes) {
      bool right = false;
      for (const auto& t : tr) right = right || (std::fabs(n.start / a.sampleRate - t.t0) <= 0.05 && std::fabs(n.pitch - t.midi) < 0.5);
      r.conf.push_back({n.confidence, right});
      gAll.push_back({n.confidence, right});
    }
  }
  return r;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 3 && std::strcmp(argv[1], "--analyser") == 0) gVersion = static_cast<uint32_t>(std::atoi(argv[2]));
  std::printf("analyser %u\n", gVersion);

  // ---- 1. fast passages
  {
    const Res f = runSet(55, 74, true, 0.2, 0.004, 3, 4703);
    const Res lf = runSet(40, 52, true, 0.2, 0.006, 3, 4707);
    std::printf("fast: note F %.3f (%ld of %ld), low fast: note F %.3f\n", f.nt.f(), f.nt.matched, f.nt.truth, lf.nt.f());
    expect(f.nt.f() > 0.95, "fast passages: a note per step (note F over 0.95)");
    expect(lf.nt.f() > 0.95, "low fast passages: a note per step (note F over 0.95)");
  }
  // ---- 2. breathy voice
  {
    const Res b = runSet(55, 72, false, 0.6, 0.03, 3, 4711);
    std::printf("breathy: RPA %.2f %%, octave %.2f %%, note F %.3f, found/true %.2f\n", b.fr.pct(b.fr.rpa), b.fr.pct(b.fr.octave), b.nt.f(), b.nt.ratio());
    expect(b.fr.pct(b.fr.octave) < 0.4, "breathy voice: octave slips under 0.4 % of frames");
    expect(b.fr.pct(b.fr.rpa) > 99.3, "breathy voice: over 99.3 % of frames within a quarter tone");
    expect(b.nt.f() > 0.85, "breathy voice: note F over 0.85 (a voicing drop does not split a note)");
  }
  // ---- 3. vibrato, scoops, the rest stays as good
  {
    const Res v = runSet(55, 72, false, 1.0, 0.004, 3, 4713);
    const Res n = runSet(55, 74, false, 0.6, 0.004, 3, 4717);
    const Res h = runSet(72, 86, false, 0.6, 0.004, 2, 4719);
    const Res l = runSet(40, 45, false, 0.6, 0.004, 2, 4723);
    std::printf("vibrato F %.3f, normal F %.3f, high F %.3f, low F %.3f\n", v.nt.f(), n.nt.f(), h.nt.f(), l.nt.f());
    expect(v.nt.f() > 0.98 && n.nt.f() > 0.98 && h.nt.f() > 0.98 && l.nt.f() > 0.98, "vibrato, normal, high and low voices: note F over 0.98");
  }
  // ---- 4. confidence
  {
    // chords read as a melody: many notes are wrong, and the confidence says so (with "two pitches")
    long low = 0, lowTwo = 0, total = 0;
    for (int s = 1; s <= 3; ++s)
      for (sp::Kind k : {sp::Kind::Keys, sp::Kind::Pad, sp::Kind::Choir}) {
        sp::Opts o;
        o.seed = 4729 + static_cast<uint64_t>(s), o.kind = k, o.root = s * 5 % 12, o.maxVoices = 4;
        const sp::Piece p = sp::make(o);
        gp::MelodicAnalysis a;
        gp::analyseMelodicVersion(gVersion, p.x.data(), static_cast<int64_t>(p.x.size()), p.sr, rangeFor(36, 84), a);
        for (const gp::Note& n : a.notes) {
          bool right = false;  // on a sounding chord note, at its pitch, for at least half of its length
          for (const sp::PNote& t : p.notes) {
            const double s0 = n.start / a.sampleRate, s1 = n.end / a.sampleRate, ov = std::min(s1, t.t1) - std::max(s0, t.t0);
            right = right || (ov >= 0.5 * (s1 - s0) && std::fabs(n.pitch - t.midi) < 0.5);
          }
          gAll.push_back({n.confidence, right});
          ++total;
          if (n.confidence < 0.5) ++low, lowTwo += n.doubt == static_cast<uint8_t>(gp::NoteDoubt::TwoPitches) ? 1 : 0;
        }
      }
    std::printf("chords read as a melody: %ld of %ld notes under 0.5 (%ld 'two pitches')\n", low, total, lowTwo);
    expect(total > 0 && low * 4 >= total, "chords read as a melody: at least a quarter of the notes have a confidence under 0.5");
    expect(low > 0 && lowTwo * 2 >= low, "chords read as a melody: most uncertain notes give 'two pitches' as the reason");
    // clear singing: confident
    const Res n = runSet(55, 74, false, 0.6, 0.004, 3, 4733);
    long sure = 0;
    for (const auto& [c, ok] : n.conf) sure += c >= 0.9 ? 1 : 0;
    std::printf("clear singing: %ld of %zu notes at 0.9 or more\n", sure, n.conf.size());
    expect(!n.conf.empty() && sure * 100 >= static_cast<long>(n.conf.size()) * 95, "clear singing: 95 % of notes at a confidence of 0.9 or more");
    // calibration over every note read in this test (solo voices of every kind and chords read as a melody): notes
    // under 0.5 are right at most 60 % of the time, notes at 0.9 or more at least 90 %
    long lo = 0, loOk = 0, hi = 0, hiOk = 0;
    for (const auto& [c, ok] : gAll) {
      if (c < 0.5) ++lo, loOk += ok ? 1 : 0;
      if (c >= 0.9) ++hi, hiOk += ok ? 1 : 0;
    }
    std::printf("calibration (%zu notes): under 0.5: %ld notes, %ld right; 0.9 and up: %ld notes, %ld right\n", gAll.size(), lo, loOk, hi, hiOk);
    expect(lo >= 10 && loOk * 10 <= lo * 6, "calibration: notes under 0.5 are right at most 60 % of the time");
    expect(hi > 0 && hiOk * 10 >= hi * 9, "calibration: notes at 0.9 or more are right at least 90 % of the time");
  }
  if (gVersion != gp::kMelodicAnalyserVersion) return finish();

  // ---- 4b. the reason is kept in the analysis file; a version 2 file has none
  {
    ss::Opts o;
    o.seed = 4751, o.breath = 0.02, o.seconds = 8;
    const ss::Voice v = ss::sing(o);
    gp::MelodicAnalysis a, b;
    gp::analyseMelodic(v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, gp::MelodicSettings{}, a);
    for (size_t i = 0; i < a.notes.size() && i < 3; ++i) a.notes[i].doubt = static_cast<uint8_t>(1 + i);  // (every kind)
    const std::vector<uint8_t> bytes = gp::encodeAnalysis(a, "src");
    gp::AnalysisFileInfo info;
    bool same = a.notes.size() >= 3 && gp::decodeAnalysis(bytes.data(), bytes.size(), b, &info) && b.notes.size() == a.notes.size() && info.analyserVersion == 3;
    for (size_t i = 0; same && i < a.notes.size(); ++i) same = b.notes[i].doubt == a.notes[i].doubt && b.notes[i].confidence == a.notes[i].confidence;
    expect(same, "the confidence and its reason survive the analysis file");
    gp::MelodicAnalysis c;
    gp::analyseMelodicVersion(2, v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, gp::MelodicSettings{}, c);
    bool none = c.analyserVersion == 2 && !c.notes.empty();
    for (const gp::Note& n : c.notes) none = none && n.doubt == 0;
    std::printf("analyser 2 on breathy voice: version %u, %zu notes\n", c.analyserVersion, c.notes.size());
    expect(none, "analyser 2 gives no reasons (its files keep their bytes)");
  }
  // ---- 5. versions
  expect(gp::kMelodicAnalyserVersion == 3 && gp::analyserToRun(0) == 3 && gp::analyserToRun(3) == 3 && gp::analyserToRun(2) == 2,
         "new analyses are made by analyser 3; analyser 2 stays available");
  return finish();
}
