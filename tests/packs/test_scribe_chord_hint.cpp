// Gridline - Scribe "Analyse as": the chords hint, the mode switch and the voices of overlapping notes (K-470 K6,
// k470-scribe-engine/PLAN.md 3.3), on generated material with seeds other than the bench's and the ones the rule
// was measured on:
//   1. the hint's rule (PolyAnalysis.h chordShare): two-voice material and chords trigger it, a solo voice does not
//      (low, high, fast, breathy, vibrato; a melody doubled in unison)
//   2. voiceOf: seeded notes carry their analysis note's voice, a note made by an edit the voice it overlaps most,
//      a melodic analysis none
//   3. setAnalyseMode: a model op that only changes something when the mode changes
//   4. through the Scribe link: a melodic Scribe of chords shows the hint, of a solo voice does not; switching to
//      chords and parts seeds it with the polyphonic analysis (overlapping notes, its own analyser version, a shared
//      file); back to melody gives the melody again
// `--bench-hint` runs part 1 with the measure the bench had before (frames whose second strongest pitch is within
// 60 % of the first): low and breathy solo voices read as chords there, which is why the rule is what it is.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>
#include "../../src/core/Platform.h"
#include "../../src/engine/Sample.h"
#include "../../src/engine/Export.h"
#include "../../src/engine/Render.h"
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../../src/engine/pitch/PolyAnalysis.h"
#include "../../src/engine/pitch/ScribeEngine.h"
#include "../../src/engine/pitch/ScribeLink.h"
#include "../Check.h"
#include "scribe_bench.h"
#include "scribe_poly_synth.h"
#include "scribe_synth.h"

namespace fs = std::filesystem;
namespace gp = gl::pitch;
namespace lk = gl::pitch::link;
namespace sc = gl::pitch::scribe;
namespace sp = scribe_poly;
namespace ss = scribe_synth;
namespace sb = scribe_bench;
using namespace gl;

namespace {

bool gBench = false;

double share(const std::vector<float>& x, double sr) {
  if (gBench) return sb::polyHint(x.data(), static_cast<int64_t>(x.size()), sr);
  gp::MelodicAnalysis a;
  gp::analysePolyphonic(x.data(), static_cast<int64_t>(x.size()), sr, gp::PolySettings{}, a);
  return gp::chordShare(a);
}

std::string writeWav(const std::string& path, const std::vector<float>& x, double sr) {
  AudioBuffer b(1, x.size());
  for (size_t i = 0; i < x.size(); ++i) b.data[i] = x[i];
  fs::create_directories(fs::path(path).parent_path());
  writeWavFile(path, b, static_cast<int>(sr), 32);
  return path;
}

template <class F>
bool pump(const std::string& owner, const SamplePtr& src, sc::Model& m, F done, int ms = 120000) {
  lk::Service& svc = lk::Service::get();
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (std::chrono::steady_clock::now() < end) {
    sc::Model wb;
    if (svc.update(owner, src, m, &wb)) m = wb;
    if (done(m)) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
  }
  return false;
}

lk::Service::ChordHint waitHint(const std::string& owner, const SamplePtr& src, sc::Model& m) {
  lk::Service::ChordHint h;
  pump(owner, src, m, [&](const sc::Model& mm) {
    h = lk::Service::get().chordHint(owner, src, mm);
    return !h.applies || h.ready;
  });
  return h;
}

bool overlapping(const sc::Model& m) {
  for (size_t i = 0; i < m.notes.size(); ++i)
    for (size_t j = i + 1; j < m.notes.size(); ++j)
      if (m.notes[i].t0 < m.notes[j].t1 && m.notes[j].t0 < m.notes[i].t1) return true;
  return false;
}

}  // namespace

int main(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) gBench = gBench || std::strcmp(argv[i], "--bench-hint") == 0;
  std::printf("%s\n", gBench ? "the bench's measure" : "chordShare");

  // ---- 1. the rule
  {
    struct M {
      const char* name;
      double lo, hi;
      bool fast;
      double vib, breath;
    };
    const M solos[] = {{"normal", 55, 74, false, 0.6, 0.004}, {"fast", 55, 74, true, 0.2, 0.004}, {"vibrato", 55, 72, false, 1.0, 0.004},
                       {"breathy", 55, 72, false, 0.6, 0.03}, {"low", 40, 45, false, 0.6, 0.004}, {"low fast", 40, 52, true, 0.2, 0.006},
                       {"high", 72, 86, false, 0.6, 0.004}};
    double worstSolo = 0;
    for (const M& m : solos) {
      for (int s = 0; s < 2; ++s) {
        ss::Opts o;
        o.seed = 9300 + static_cast<uint64_t>(s) * 17 + static_cast<uint64_t>(m.lo);
        o.lo = m.lo, o.hi = m.hi, o.fast = m.fast, o.vibProb = m.vib, o.breath = m.breath, o.seconds = 8;
        const ss::Voice v = ss::sing(o);
        const double h = share(v.x, v.sr);
        std::printf("solo %-9s %.3f\n", m.name, h);
        worstSolo = std::max(worstSolo, h);
        expect(h <= gp::kChordHintShare, (std::string("a solo voice (") + m.name + ") does not trigger the hint").c_str());
      }
    }
    double leastChords = 1;
    for (sp::Kind k : {sp::Kind::Keys, sp::Kind::Pluck, sp::Kind::Pad, sp::Kind::Choir}) {
      sp::Opts o;
      o.seed = 9400 + static_cast<uint64_t>(k), o.kind = k, o.seconds = 8;
      const sp::Piece p = sp::make(o);
      const double h = share(p.x, p.sr);
      std::printf("chords %-7s %.3f\n", sp::kindName(k), h);
      leastChords = std::min(leastChords, h);
      expect(h > gp::kChordHintShare, (std::string("chords (") + sp::kindName(k) + ") trigger the hint").c_str());
    }
    {  // two sung parts (the choir generator with two voices)
      sp::Opts o;
      o.seed = 9450, o.kind = sp::Kind::Choir, o.maxVoices = 2, o.seconds = 8;
      const sp::Piece p = sp::make(o);
      const double h = share(p.x, p.sr);
      std::printf("two parts      %.3f\n", h);
      expect(h > gp::kChordHintShare, "two-voice material triggers the hint");
    }
    {  // a melody doubled in unison is still one line
      sp::Opts o;
      o.seed = 9460, o.kind = sp::Kind::Double, o.seconds = 8;
      const sp::Piece p = sp::make(o);
      const double h = share(p.x, p.sr);
      std::printf("unison double  %.3f\n", h);
      expect(h <= gp::kChordHintShare, "a melody doubled in unison does not trigger the hint");
    }
    std::printf("hint: solo voices at most %.3f, chords at least %.3f (rule: above %.2f)\n", worstSolo, leastChords, gp::kChordHintShare);
    if (gBench) return finish();
  }

  // ---- 2. voices
  sp::Opts co;
  co.seed = 9500, co.kind = sp::Kind::Keys, co.seconds = 5;
  const sp::Piece chords = sp::make(co);
  {
    gp::MelodicAnalysis a;
    gp::analysePolyphonic(chords.x.data(), static_cast<int64_t>(chords.x.size()), chords.sr, gp::PolySettings{}, a);
    const sc::Model m = sc::seedFromAnalysis(a, {"src", chords.sr, static_cast<int64_t>(chords.x.size()), 1}, {});
    bool same = !m.notes.empty();
    for (size_t i = 0; i < m.notes.size(); ++i) same = same && sc::voiceOf(a, m.notes[i]) == a.notes[i].voice;
    expect(same, "seeded notes carry their analysis note's voice");
    int top = 0;
    for (const gp::Note& n : a.notes) top = std::max(top, static_cast<int>(n.voice));
    expect(top >= 2, "a chord of keys has three voices or more");
    sc::NoteEdit drawn = m.notes.back();  // a note an edit made: a new id over the top note's time and pitch
    drawn.id = "k.7";
    drawn.t0 += 10, drawn.t1 -= 10;
    expect(sc::voiceOf(a, drawn) == a.notes.back().voice, "a note made by an edit takes the voice of the note it overlaps");
    drawn.id = "a.zzzzzzzzzzzzzz";
    expect(sc::voiceOf(a, drawn) == a.notes.back().voice, "a damaged id is matched by time too");
    gp::MelodicAnalysis mel;
    gp::MelodicSettings st;
    gp::analyseMelodic(chords.x.data(), static_cast<int64_t>(chords.x.size()), chords.sr, st, mel);
    expect(mel.notes.empty() || sc::voiceOf(mel, m.notes[0]) == -1, "a melodic analysis has no voices");
  }

  // ---- 3. the model op
  {
    sc::Model m;
    m.ana.mode = "melodic", m.ana.file = "Audio/x.glpitch", m.ana.key = "k", m.ana.hash = "h", m.ana.version = 3;
    m.notes.push_back({});
    expect(!lk::ops::setAnalyseMode(m, false) && m.notes.size() == 1 && m.ana.file == "Audio/x.glpitch", "melody on a melodic Scribe changes nothing");
    expect(lk::ops::setAnalyseMode(m, true) && m.ana.mode == "polyphonic" && m.notes.empty() && m.ana.file.empty() && m.ana.version == 0,
           "chords and parts: the mode set, the notes and the analysis file gone (seeded again)");
    expect(!lk::ops::setAnalyseMode(m, true), "chords on a polyphonic Scribe changes nothing");
  }

  // ---- 4. through the link
  const std::string dir = (fs::temp_directory_path() / "gl_scribe_chord_hint").string();
  fs::remove_all(dir);
  lk::Service& svc = lk::Service::get();
  svc.setFolders(dir + "/proj", dir + "/cache");
  const SamplePtr chordWav = sampleCache().get(writeWav(dir + "/src/chords.wav", chords.x, chords.sr));
  ss::Opts vo;
  vo.seed = 9510, vo.seconds = 5;
  const ss::Voice voice = ss::sing(vo);
  const SamplePtr soloWav = sampleCache().get(writeWav(dir + "/src/solo.wav", voice.x, voice.sr));
  expect(chordWav && soloWav, "the sounds load");
  if (!chordWav || !soloWav) return finish();
  {
    sc::Model solo;
    expect(pump("plugin:solo", soloWav, solo, [](const sc::Model& m) { return !m.notes.empty(); }), "a melodic Scribe of a solo voice is seeded");
    const lk::Service::ChordHint h = waitHint("plugin:solo", soloWav, solo);
    std::printf("link: solo hint applies %d ready %d share %.3f\n", int(h.applies), int(h.ready), h.share);
    expect(h.applies && h.ready && !h.show, "a solo voice: no hint");
  }
  sc::Model m;
  expect(pump("plugin:chords", chordWav, m, [](const sc::Model& mm) { return !mm.notes.empty(); }), "a melodic Scribe of chords is seeded");
  expect(m.ana.mode == "melodic" && !overlapping(m), "it reads melodically (no overlapping notes)");
  const sc::Model melodic = m;
  const int before = svc.analysesDone();
  const lk::Service::ChordHint h = waitHint("plugin:chords", chordWav, m);
  std::printf("link: chords hint applies %d ready %d share %.3f\n", int(h.applies), int(h.ready), h.share);
  expect(h.applies && h.ready && h.show, "chords: the hint shows");
  expect(lk::ops::setAnalyseMode(m, true), "switched to chords and parts");
  expect(!svc.chordHint("plugin:chords", chordWav, m).applies, "a polyphonic Scribe has no hint");
  expect(pump("plugin:chords", chordWav, m, [](const sc::Model& mm) { return !mm.notes.empty(); }), "it is seeded again");
  std::printf("link: chords and parts: %zu notes, version %u, file %s, analyses %d -> %d\n", m.notes.size(), m.ana.version, m.ana.file.c_str(), before,
              svc.analysesDone());
  expect(m.ana.mode == "polyphonic" && overlapping(m), "with the polyphonic analysis (overlapping notes)");
  expect(m.ana.version == gp::kPolyAnalyserVersion && !m.ana.file.empty() && m.ana.file != melodic.ana.file,
         "its own analyser version and its own shared file");
  {
    const auto a = svc.analysis("plugin:chords");
    expect(a && a->mode == 1 && sc::voiceOf(*a, m.notes.front()) >= 0, "the link hands the polyphonic analysis to the editor, with voices");
  }
  expect(lk::ops::setAnalyseMode(m, false), "back to melody");
  expect(pump("plugin:chords", chordWav, m, [](const sc::Model& mm) { return !mm.notes.empty(); }), "seeded again");
  expect(m.ana.mode == "melodic" && m.ana.file == melodic.ana.file && m.notes.size() == melodic.notes.size(), "the melody comes back as it was");
  svc.reset();
  fs::remove_all(dir);
  return finish();
}
