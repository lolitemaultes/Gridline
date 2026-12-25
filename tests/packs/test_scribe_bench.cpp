// Gridline - the Scribe engine bench (K-470 K0 + K-486 T0): the numbers every Scribe 1.1 slice is judged by.
//
// Runs silent and offline (nothing plays). Without arguments (ctest, CI):
//   1. melodic generated sets (tests/packs/scribe_synth.h, exact truth): normal, fast runs, vibrato, breathy, low
//      voice (82-110 Hz), low fast arpeggio, high voice: frame scores (RPA, RCA, octave, gross, cents), note F,
//      note-count ratio;
//   2. polyphonic generated sets (tests/packs/scribe_poly_synth.h: keys, pluck, pad, three-part choir, unison and
//      octave doubles) read by today's melodic analysis: what it makes of chords (found notes on a sounding note,
//      ghosts, octave-off notes, top and bass part recall) and the polyphony hint on chords against solo voices;
//   3. speed: analysis of a minute, a full render, a one-note edit, a preview, against the CI bounds;
//   4. guards: every number stays within reach of the K0 baseline (analysis/reports/k470-scribe-engine/BASELINE.md),
//      so a later slice cannot quietly make the melodic reading worse.
//   5. real material (local only, never in CI and never in git): with SCRIBE_BENCH_MANIFEST=<material.tsv> (the
//      K-486 material picker's manifest: path, bucket, ...) or SCRIBE_BENCH_CLIPS=<folder of .wav>, every clip is
//      analysed and rendered and scored against labels made without Scribe (tests/packs/scribe_labels.h); with
//      SCRIBE_BENCH_REFS=<tsv: clip stem, reference note count> the note counts are compared too; rows go to
//      SCRIBE_BENCH_OUT=<tsv> when set. Without them the part says it was skipped.
// Tools (run by hand or by the sweep and campaign scripts; never by ctest):
//   --write <dir>                    the generated material as 16-bit WAVs with truth (.notes.tsv)
//   --probe <file>...                one line per file for the material picker: length, rate, channels, voiced
//                                    share, pitch stability, polyphony hint, notes, analysis time
//   --compare <a.wav> <b.wav> [notes.tsv] [out.tsv]
//                                    the comparison suite (K-486 2.3) of two renders of one take: alignment,
//                                    null depth, clicks, and per note (t0 t1 [target MIDI] per line) level, pitch
//                                    error and wobble, spectral-envelope distance
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "../../src/engine/Sample.h"
#include "../../src/engine/pitch/CurveRender.h"
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../../src/engine/pitch/PolyAnalysis.h"
#include "../../src/engine/pitch/ScribeModel.h"
#include "../../src/engine/pitch/ScribePool.h"
#include "../Check.h"
#include "scribe_bench.h"
#include "scribe_labels.h"
#include "scribe_poly_synth.h"
#include "scribe_synth.h"

namespace gp = gl::pitch;
namespace sc = gl::pitch::scribe;
namespace sb = scribe_bench;
namespace ss = scribe_synth;
namespace sp = scribe_poly;
namespace fs = std::filesystem;

namespace {

using Clock = std::chrono::steady_clock;
double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

gp::MelodicSettings rangeFor(double lo, double hi) {
  gp::MelodicSettings s;
  s.fminHz = std::min(65.0, 440.0 * std::exp2((lo - 69 - 3) / 12.0));
  s.fmaxHz = std::max(1100.0, 440.0 * std::exp2((hi - 69 + 3) / 12.0));
  return s;
}

std::vector<sb::TruthNote> truthOf(const ss::Voice& v) {
  std::vector<sb::TruthNote> t;
  for (const ss::TNote& n : v.notes) t.push_back({n.t0, n.t1, n.midi, 0});
  return t;
}
std::vector<sb::TruthNote> truthOf(const sp::Piece& p) {
  std::vector<sb::TruthNote> t;
  for (const sp::PNote& n : p.notes) t.push_back({n.t0, n.t1, n.midi, n.voice});
  return t;
}

// ---------------------------------------------------------------- melodic sets ----
struct MelSet {
  const char* name;
  double lo, hi;
  bool fast;
  double vibProb, breath;
  int seeds;
  double seconds;
};
const MelSet kMelSets[] = {
    {"normal", 55, 74, false, 0.6, 0.004, 4, 20},  {"fast", 55, 74, true, 0.2, 0.004, 3, 15},
    {"vibrato", 55, 72, false, 1.0, 0.004, 3, 20}, {"breathy", 55, 72, false, 0.6, 0.03, 3, 20},
    {"low", 40, 45, false, 0.6, 0.004, 3, 20},     {"low_fast", 40, 52, true, 0.2, 0.006, 3, 15},
    {"high", 72, 86, false, 0.6, 0.004, 3, 20},
};

struct MelResult {
  sb::FrameScore fr;
  sb::NoteScore nt;
  double seconds = 0, analyse = 0;
};

MelResult runMelSet(const MelSet& m) {
  MelResult r;
  for (int s = 1; s <= m.seeds; ++s) {
    ss::Opts o;
    o.seed = static_cast<uint64_t>(s) * 977 + static_cast<uint64_t>(m.lo);
    o.lo = m.lo, o.hi = m.hi, o.fast = m.fast, o.vibProb = m.vibProb, o.breath = m.breath, o.seconds = m.seconds;
    o.root = static_cast<int>(s * 5 % 12);
    const ss::Voice v = ss::sing(o);
    gp::MelodicAnalysis a;
    const auto t0 = Clock::now();
    gp::analyseMelodic(v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, rangeFor(m.lo, m.hi), a);
    r.analyse += since(t0);
    r.seconds += m.seconds;
    r.fr.add(sb::scoreTrack(a, [&](double t) { return v.midiAt(t); }));
    r.nt.add(sb::scoreNotes(a.notes, a.sampleRate, truthOf(v)));
  }
  return r;
}

// ---------------------------------------------------------------- polyphonic sets ----
struct PolyResult {
  sb::PolyScore ps;
  long truthNotes = 0;
  double hint = 0, analyse = 0, seconds = 0;
  int pieces = 0;
};

PolyResult runPoly(sp::Kind k, int seeds, bool octaveDouble = false, bool polyMode = false) {
  PolyResult r;
  for (int s = 1; s <= seeds; ++s) {
    sp::Opts o;
    o.seed = static_cast<uint64_t>(s);
    o.kind = k;
    o.root = s * 3 % 12;
    o.maxVoices = 3 + s % 3;
    o.octaveDouble = octaveDouble;
    const sp::Piece p = sp::make(o);
    gp::MelodicAnalysis a;
    const auto t0 = Clock::now();
    if (polyMode) gp::analysePolyphonic(p.x.data(), static_cast<int64_t>(p.x.size()), p.sr, gp::PolySettings{}, a);
    else gp::analyseMelodic(p.x.data(), static_cast<int64_t>(p.x.size()), p.sr, rangeFor(36, 84), a);
    r.analyse += since(t0);
    r.seconds += o.seconds;
    int top = 0;
    for (const sp::PNote& n : p.notes) top = std::max(top, n.voice);
    r.ps.add(sb::scorePoly(a.notes, a.sampleRate, truthOf(p), top));
    r.truthNotes += static_cast<long>(p.notes.size());
    r.hint += sb::polyHint(p.x.data(), static_cast<int64_t>(p.x.size()), p.sr);
    ++r.pieces;
  }
  r.hint /= std::max(1, r.pieces);
  return r;
}

// ---------------------------------------------------------------- render timing ----
struct RenderTimes {
  double full = 0, edit = 0, preview = 0, seconds = 0;
  size_t segments = 0, memory = 0;
  bool ok = false;
};

RenderTimes timeRender(const std::vector<float>& mono, double sr, const std::shared_ptr<const gp::MelodicAnalysis>& an) {
  RenderTimes t;
  auto audio = std::make_shared<std::vector<std::vector<float>>>(1, mono);
  sc::SourceRef src{"bench", sr, static_cast<int64_t>(mono.size()), 1};
  sc::Model m = sc::seedFromAnalysis(*an, src, sc::AnalysisRef{});
  if (m.notes.empty()) return t;
  gp::CurveRenderer r;
  if (!r.prepare(audio, sr, an)) return t;
  for (sc::NoteEdit& n : m.notes) n.pitch = n.orig + 1;  // every note moved: every segment renders
  auto t0 = Clock::now();
  r.setModel(m);
  if (!r.render()) return t;
  t.full = since(t0);
  const size_t k = m.notes.size() / 2;
  m.notes[k].pitch += 2;
  t0 = Clock::now();
  r.setModel(m);
  r.render(r.outAt(static_cast<double>(m.notes[k].t0)));
  t.edit = since(t0);
  gp::Preview pv;
  t0 = Clock::now();
  r.renderPreview(k, pv);
  t.preview = since(t0);
  t.seconds = static_cast<double>(mono.size()) / sr;
  t.segments = r.segmentCount();
  t.memory = r.memoryBytes();
  t.ok = true;
  return t;
}

// ---------------------------------------------------------------- audio files ----
bool readMono(const std::string& path, std::vector<float>& x, double& sr, int* channels = nullptr) {
  std::string err;
  gl::SamplePtr s = gl::loadSample(path, &err);
  if (!s || s->frames() == 0) return false;
  sr = s->sampleRate;
  x.resize(s->frames());
  const bool mono = s->mono();
  for (size_t i = 0; i < x.size(); ++i) x[i] = mono ? s->left[i] : 0.5f * (s->left[i] + s->right[i]);
  if (channels) *channels = mono ? 1 : 2;
  return true;
}

// ---------------------------------------------------------------- real material ----
struct Clip {
  std::string path, bucket;
};

std::vector<Clip> realClips() {
  std::vector<Clip> out;
  if (const char* m = std::getenv("SCRIBE_BENCH_MANIFEST")) {
    std::ifstream in(m);
    std::string line;
    while (std::getline(in, line)) {
      if (line.empty() || line[0] == '#' || line.rfind("path\t", 0) == 0) continue;
      std::stringstream ls(line);
      Clip c;
      std::getline(ls, c.path, '\t');
      std::getline(ls, c.bucket, '\t');
      if (!c.path.empty()) out.push_back(c);
    }
  } else if (const char* d = std::getenv("SCRIBE_BENCH_CLIPS")) {
    std::error_code ec;
    for (const auto& e : fs::recursive_directory_iterator(d, ec))
      if (e.is_regular_file() && e.path().extension() == ".wav") out.push_back({e.path().string(), "clips"});
    std::sort(out.begin(), out.end(), [](const Clip& a, const Clip& b) { return a.path < b.path; });
  }
  return out;
}

std::map<std::string, int> refCounts() {
  std::map<std::string, int> m;
  if (const char* p = std::getenv("SCRIBE_BENCH_REFS")) {
    std::ifstream in(p);
    std::string name;
    int n;
    while (in >> name >> n) m[name] = n;
  }
  return m;
}

void runReal() {
  const std::vector<Clip> clips = realClips();
  if (clips.empty()) {
    std::printf("# real material: skipped (local only: set SCRIBE_BENCH_MANIFEST or SCRIBE_BENCH_CLIPS)\n");
    return;
  }
  const std::map<std::string, int> refs = refCounts();
  std::ofstream out;
  if (const char* o = std::getenv("SCRIBE_BENCH_OUT")) {
    out.open(o);
    out << "clip\tbucket\tseconds\tsr\tanalyse_s\ts_per_min\tnotes\tref_notes\tvoiced_pct\tlabelled\tambiguous\tdisagree\tcover_pct\toctave_pct\tgross_pct\trpa_pct\t"
           "median_ct\tpoly_hint\trender_x\tedit_ms\tpreview_ms\n";
  }
  std::printf("# real material: %zu clips\n", clips.size());
  std::map<std::string, sb::FrameScore> perBucket;
  for (const Clip& c : clips) {
    scribe_labels::Audio a;
    if (!readMono(c.path, a.x, a.sr)) {
      std::printf("#   unreadable: %s\n", fs::path(c.path).filename().string().c_str());
      continue;
    }
    const double secs = static_cast<double>(a.x.size()) / a.sr;
    auto an = std::make_shared<gp::MelodicAnalysis>();
    const auto t0 = Clock::now();
    gp::MelodicSettings st;
    st.fminHz = 55;
    gp::analyseMelodic(a.x.data(), static_cast<int64_t>(a.x.size()), a.sr, st, *an);
    const double at = since(t0);
    long voiced = 0;
    for (float f : an->f0) voiced += f > 0;
    // labels (frames where both reference views agree) against Scribe's track
    const scribe_labels::Labels L = scribe_labels::label(a);
    sb::FrameScore fr;
    for (size_t i = 0; i < L.t.size(); ++i)
      if (L.status[i] == 1) sb::scoreFrame(fr, an->pitchAt(static_cast<int64_t>(L.t[i] * a.sr)), L.midi[i]);
    perBucket[c.bucket].add(fr);
    const int voicedRef = L.count(1) + L.count(2) + L.count(3);
    const double hint = sb::polyHint(a.x.data(), static_cast<int64_t>(a.x.size()), a.sr);
    RenderTimes rt;
    if (secs < 600) rt = timeRender(a.x, a.sr, an);
    const std::string stem = fs::path(c.path).stem().string();
    const auto rf = refs.find(stem);
    const int ref = rf == refs.end() ? -1 : rf->second;
    char row[1024];
    std::snprintf(row, sizeof row, "%s\t%s\t%.2f\t%.0f\t%.3f\t%.2f\t%zu\t%d\t%.1f\t%d\t%d\t%d\t%.1f\t%.2f\t%.2f\t%.2f\t%.1f\t%.3f\t%.1f\t%.1f\t%.2f\n", stem.c_str(),
                  c.bucket.c_str(), secs, a.sr, at, at / secs * 60, an->notes.size(), ref, an->f0.empty() ? 0.0 : 100.0 * voiced / static_cast<double>(an->f0.size()),
                  L.count(1), L.count(2), L.count(3), voicedRef ? 100.0 * L.count(1) / voicedRef : 0.0, fr.pct(fr.octave), fr.pct(fr.gross), fr.pct(fr.rpa),
                  sb::pctile(fr.cents, 0.5), hint, rt.ok && rt.full > 0 ? rt.seconds / rt.full : 0.0, rt.edit * 1000, rt.preview * 1000);
    std::printf("real %s", row);
    if (out) out << row;
  }
  for (const auto& [b, fr] : perBucket)
    std::printf("real bucket %s: labelled %ld, octave %.2f %%, gross %.2f %%, RPA %.2f %%, median %.1f ct\n", b.c_str(), fr.both + fr.fn, fr.pct(fr.octave), fr.pct(fr.gross),
                fr.pct(fr.rpa), sb::pctile(fr.cents, 0.5));
}

// ---------------------------------------------------------------- tools ----
int writeMaterial(const std::string& dir) {
  std::error_code ec;
  fs::create_directories(dir, ec);
  auto notesFile = [&](const std::string& p, const std::vector<sb::TruthNote>& t) {
    std::ofstream f(p);
    f << "t0\tt1\tmidi\tvoice\n";
    for (const auto& n : t) f << n.t0 << "\t" << n.t1 << "\t" << n.midi << "\t" << n.voice << "\n";
  };
  for (const MelSet& m : kMelSets) {
    ss::Opts o;
    o.seed = 977 + static_cast<uint64_t>(m.lo);
    o.lo = m.lo, o.hi = m.hi, o.fast = m.fast, o.vibProb = m.vibProb, o.breath = m.breath, o.seconds = m.seconds;
    const ss::Voice v = ss::sing(o);
    const std::string base = dir + "/mel_" + m.name;
    scribe_labels::writeWav16(base + ".wav", v.x, static_cast<int>(v.sr));
    notesFile(base + ".notes.tsv", truthOf(v));
  }
  for (int k = 0; k < static_cast<int>(sp::Kind::Count); ++k) {
    sp::Opts o;
    o.kind = static_cast<sp::Kind>(k);
    const sp::Piece p = sp::make(o);
    const std::string base = dir + "/poly_" + sp::kindName(o.kind);
    scribe_labels::writeWav16(base + ".wav", p.x, static_cast<int>(p.sr));
    notesFile(base + ".notes.tsv", truthOf(p));
  }
  std::printf("written to %s\n", dir.c_str());
  return 0;
}

int probe(int argc, char** argv) {
  for (int i = 2; i < argc; ++i) {
    std::vector<float> x;
    double sr = 0;
    int ch = 0;
    if (!readMono(argv[i], x, sr, &ch)) {
      std::printf("probe\t%s\tunreadable\n", argv[i]);
      continue;
    }
    gp::MelodicAnalysis a;
    gp::MelodicSettings st;
    st.fminHz = 55;
    const auto t0 = Clock::now();
    const double secs = static_cast<double>(x.size()) / sr;
    // (long files: the first two minutes are enough to classify)
    const int64_t n = std::min<int64_t>(static_cast<int64_t>(x.size()), static_cast<int64_t>(120 * sr));
    gp::analyseMelodic(x.data(), n, sr, st, a);
    const double at = since(t0);
    long voiced = 0;
    double stab = 0;
    long sn = 0;
    for (size_t k = 0; k < a.f0.size(); ++k) {
      voiced += a.f0[k] > 0;
      if (k && a.f0[k] > 0 && a.f0[k - 1] > 0) stab += std::fabs(a.f0[k] - a.f0[k - 1]), ++sn;
    }
    const double hint = sb::polyHint(x.data(), n, sr);
    std::printf("probe\t%s\t%.2f\t%.0f\t%d\t%.1f\t%.3f\t%.3f\t%zu\t%.2f\n", argv[i], secs, sr, ch, a.f0.empty() ? 0.0 : 100.0 * voiced / static_cast<double>(a.f0.size()),
                sn ? stab / sn : 0.0, hint, a.notes.size(), at);
  }
  return 0;
}

int compare(int argc, char** argv) {
  if (argc < 4) {
    std::fprintf(stderr, "--compare <a.wav> <b.wav> [notes.tsv] [out.tsv]\n");
    return 2;
  }
  std::vector<float> a, b;
  double sra = 0, srb = 0;
  if (!readMono(argv[2], a, sra) || !readMono(argv[3], b, srb) || sra != srb) {
    std::fprintf(stderr, "unreadable inputs or different rates\n");
    return 2;
  }
  const double sr = sra;
  const long lag = sb::alignLag(a, b, static_cast<long>(0.2 * sr));
  const double nul = sb::nullDb(a, b, lag);
  const std::vector<double> ca = sb::clicks(a, sr), cb = sb::clicks(b, sr);
  std::printf("compare align_ms %.2f null_db %.1f clicks_a %zu clicks_b %zu\n", 1000.0 * lag / sr, nul, ca.size(), cb.size());
  for (double t : ca) std::printf("compare click_a %.4f\n", t);
  std::ofstream out;
  if (argc >= 6) {
    out.open(argv[5]);
    out << "t0\tt1\ttarget\tlevel_a\tlevel_b\tpitch_a\tpitch_b\terr_a_ct\terr_b_ct\twobble_a_ct\twobble_b_ct\tenvelope_db\n";
  }
  if (argc >= 5) {
    gp::MelodicAnalysis pa, pb;
    gp::analyseMelodic(a.data(), static_cast<int64_t>(a.size()), sr, gp::MelodicSettings{}, pa);
    gp::analyseMelodic(b.data(), static_cast<int64_t>(b.size()), sr, gp::MelodicSettings{}, pb);
    auto mid = [&](const gp::MelodicAnalysis& an, double t0, double t1, double& med, double& sd) {
      std::vector<double> v;
      for (size_t i = 0; i < an.f0.size(); ++i) {
        const double t = an.frameSeconds(static_cast<int64_t>(i));
        if (t >= t0 + 0.2 * (t1 - t0) && t <= t0 + 0.8 * (t1 - t0) && an.f0[i] > 0) v.push_back(an.f0[i]);
      }
      if (v.size() < 5) return false;
      med = sb::pctile(v, 0.5);
      double m = 0, e = 0;
      for (double x : v) m += x;
      m /= static_cast<double>(v.size());
      for (double x : v) e += (x - m) * (x - m);
      sd = std::sqrt(e / static_cast<double>(v.size())) * 100;
      return true;
    };
    std::ifstream in(argv[4]);
    std::string line;
    while (std::getline(in, line)) {
      std::stringstream ls(line);
      double t0, t1, target = -1;
      if (!(ls >> t0 >> t1)) continue;
      ls >> target;
      double ma = 0, sa = 0, mb = 0, sbv = 0;
      const bool oa = mid(pa, t0, t1, ma, sa), ob = mid(pb, t0 + lag / sr, t1 + lag / sr, mb, sbv);
      const double la = sb::levelDb(a, sr, t0, t1), lb = sb::levelDb(b, sr, t0 + lag / sr, t1 + lag / sr);
      const double env = sb::envelopeDistance(a, b, sr, t0, t1);
      const double ref = target > 0 ? target : (ob ? std::round(mb) : 0);
      char row[512];
      std::snprintf(row, sizeof row, "%.3f\t%.3f\t%.2f\t%.2f\t%.2f\t%.3f\t%.3f\t%.1f\t%.1f\t%.1f\t%.1f\t%.2f\n", t0, t1, target, la, lb, oa ? ma : 0.0, ob ? mb : 0.0,
                    oa && ref > 0 ? (ma - ref) * 100 : 0.0, ob && ref > 0 ? (mb - ref) * 100 : 0.0, sa, sbv, env);
      std::printf("compare note %s", row);
      if (out) out << row;
    }
  }
  return 0;
}

// A contact sheet of binary PPM pictures (P6): `cols` tiles per row, each scaled to `tileW` pixels wide (nearest).
int sheet(int argc, char** argv) {
  if (argc < 6) return 2;
  const std::string outPath = argv[2];
  const int cols = std::max(1, std::atoi(argv[3])), tileW = std::max(16, std::atoi(argv[4]));
  struct Pic {
    int w = 0, h = 0;
    std::vector<uint8_t> px;
  };
  std::vector<Pic> pics;
  for (int i = 5; i < argc; ++i) {
    std::ifstream f(argv[i], std::ios::binary);
    std::string magic;
    int w = 0, h = 0, mx = 0;
    if (!(f >> magic >> w >> h >> mx) || magic != "P6" || w <= 0 || h <= 0 || mx != 255) continue;
    f.get();
    Pic p;
    p.w = w, p.h = h;
    p.px.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
    f.read(reinterpret_cast<char*>(p.px.data()), static_cast<std::streamsize>(p.px.size()));
    pics.push_back(std::move(p));
  }
  if (pics.empty()) return 1;
  int tileH = 0;
  for (const Pic& p : pics) tileH = std::max(tileH, p.h * tileW / p.w);
  const int rows = (static_cast<int>(pics.size()) + cols - 1) / cols, gap = 6;
  const int W = cols * tileW + (cols + 1) * gap, H = rows * tileH + (rows + 1) * gap;
  std::vector<uint8_t> out(static_cast<size_t>(W) * static_cast<size_t>(H) * 3, 40);
  for (size_t k = 0; k < pics.size(); ++k) {
    const Pic& p = pics[k];
    const int ox = gap + static_cast<int>(k % static_cast<size_t>(cols)) * (tileW + gap), oy = gap + static_cast<int>(k / static_cast<size_t>(cols)) * (tileH + gap);
    const int th = p.h * tileW / p.w;
    for (int y = 0; y < th; ++y)
      for (int x = 0; x < tileW; ++x) {
        const size_t s = (static_cast<size_t>(y * p.h / th) * static_cast<size_t>(p.w) + static_cast<size_t>(x * p.w / tileW)) * 3;
        const size_t d = (static_cast<size_t>(oy + y) * static_cast<size_t>(W) + static_cast<size_t>(ox + x)) * 3;
        std::copy(p.px.begin() + static_cast<long>(s), p.px.begin() + static_cast<long>(s + 3), out.begin() + static_cast<long>(d));
      }
  }
  std::ofstream o(outPath, std::ios::binary);
  o << "P6\n" << W << " " << H << "\n255\n";
  o.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
  return o ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 3 && std::string(argv[1]) == "--sheet") return sheet(argc, argv);
  if (argc >= 3 && std::string(argv[1]) == "--write") return writeMaterial(argv[2]);
  if (argc >= 3 && std::string(argv[1]) == "--probe") return probe(argc, argv);
  if (argc >= 2 && std::string(argv[1]) == "--compare") return compare(argc, argv);

  // ---------------------------------------------------------------- 1. melodic
  std::printf("# melodic generated sets (exact truth)\n");
  std::printf("# set        sec   RPA%%   RCA%%  oct%%  gross%%  med_ct  p95_ct  voiceF  noteF  ratio  onset_ms  s/min\n");
  std::map<std::string, MelResult> mel;
  for (const MelSet& m : kMelSets) {
    const MelResult r = runMelSet(m);
    mel[m.name] = r;
    std::printf("mel %-9s %5.0f %6.2f %6.2f %5.2f %6.2f %7.2f %7.2f %7.3f %6.3f %6.2f %8.1f %6.2f\n", m.name, r.seconds, r.fr.pct(r.fr.rpa), r.fr.pct(r.fr.rca),
                r.fr.pct(r.fr.octave), r.fr.pct(r.fr.gross), sb::pctile(r.fr.cents, 0.5), sb::pctile(r.fr.cents, 0.95), r.fr.voicingF(), r.nt.f(), r.nt.ratio(),
                sb::pctile(r.nt.onsetMs, 0.5), r.analyse / r.seconds * 60);
  }
  // Guards (K0 baseline, BASELINE.md; margins leave room for other CPUs and maths libraries): a later slice may
  // only make these better.
  {
    // measured 2026-12-07 on mac-x64 (analyser 2): normal 99.98 % / F 1.000, fast F 0.800, vibrato 99.95 % / F 1.000,
    // breathy 98.74 % (octave 0.73 %), low 100 %, low_fast F 0.711, high 99.96 %
    const MelResult& n = mel["normal"];
    expect(n.fr.pct(n.fr.octave) < 0.3 && n.fr.pct(n.fr.rpa) > 99.5, "melodic normal: RPA over 99.5 %, octave errors under 0.3 %");
    expect(n.nt.f() > 0.97, "melodic normal: note F over 0.97");
    const MelResult& f = mel["fast"];
    expect(f.fr.pct(f.fr.rpa) > 99.0 && f.nt.f() > 0.95, "melodic fast: RPA over 99 %, note F over 0.95 (analyser 3; 0.75 before)");
    const MelResult& v = mel["vibrato"];
    expect(v.fr.pct(v.fr.rpa) > 99.0 && v.nt.f() > 0.95, "melodic vibrato: RPA over 99 %, note F over 0.95");
    const MelResult& b = mel["breathy"];
    expect(b.fr.pct(b.fr.rpa) > 99.0 && b.fr.pct(b.fr.octave) < 0.5 && b.nt.f() > 0.88, "melodic breathy: RPA over 99 %, octave errors under 0.5 %, note F over 0.88 (analyser 3; 97.5, 1.5, 0.82 before)");
    const MelResult& lo = mel["low"];
    expect(lo.fr.pct(lo.fr.rpa) > 99.0 && lo.nt.f() > 0.95, "melodic low voice: RPA over 99 %, note F over 0.95");
    const MelResult& lf = mel["low_fast"];
    expect(lf.fr.pct(lf.fr.rpa) > 99.0 && lf.nt.f() > 0.95, "melodic low and fast: RPA over 99 %, note F over 0.95 (analyser 3; 0.65 before)");
    const MelResult& hi = mel["high"];
    expect(hi.fr.pct(hi.fr.rpa) > 99.0 && hi.nt.f() > 0.95, "melodic high voice: RPA over 99 %, note F over 0.95");
    for (const auto& [name, r] : mel) expect(r.fr.both > 1000 && std::isfinite(sb::pctile(r.fr.cents, 0.5)), ("melodic " + name + ": frames scored").c_str());
  }

  // ---------------------------------------------------------------- 2. polyphonic
  std::printf("# polyphonic generated sets, read by the melodic analysis of today\n");
  std::printf("# kind       truth found  onAny%%  ghost%%  octOff%%  top_rec%%  bass_rec%%  hint   s/min\n");
  std::map<std::string, PolyResult> poly;
  for (int k = 0; k < static_cast<int>(sp::Kind::Count); ++k) {
    const sp::Kind kind = static_cast<sp::Kind>(k);
    poly[sp::kindName(kind)] = runPoly(kind, 2);
  }
  poly["double8va"] = runPoly(sp::Kind::Double, 2, true);
  for (const auto& [name, r] : poly)
    std::printf("poly %-9s %5ld %5ld %7.1f %7.1f %8.1f %9.1f %9.1f %6.3f %6.2f\n", name.c_str(), r.truthNotes, r.ps.found, sb::PolyScore::pct(r.ps.onAny, r.ps.found),
                sb::PolyScore::pct(r.ps.ghosts, r.ps.found), sb::PolyScore::pct(r.ps.octaveOff, r.ps.found), sb::PolyScore::pct(r.ps.topHit, r.ps.top),
                sb::PolyScore::pct(r.ps.bassHit, r.ps.bass), r.hint, r.analyse / r.seconds * 60);
  // K-470 K4: the same pieces read by the polyphonic analysis (Chords and parts)
  std::map<std::string, PolyResult> polyA;
  for (int k = 0; k < static_cast<int>(sp::Kind::Count); ++k) {
    const sp::Kind kind = static_cast<sp::Kind>(k);
    polyA[sp::kindName(kind)] = runPoly(kind, 2, false, true);
  }
  polyA["double8va"] = runPoly(sp::Kind::Double, 2, true, true);
  std::printf("# the same, read by the polyphonic analysis\n");
  for (const auto& [name, r] : polyA)
    std::printf("polyA %-8s %5ld %5ld %7.1f %7.1f %8.1f %9.1f %9.1f %6s %6.2f\n", name.c_str(), r.truthNotes, r.ps.found, sb::PolyScore::pct(r.ps.onAny, r.ps.found),
                sb::PolyScore::pct(r.ps.ghosts, r.ps.found), sb::PolyScore::pct(r.ps.octaveOff, r.ps.found), sb::PolyScore::pct(r.ps.topHit, r.ps.top),
                sb::PolyScore::pct(r.ps.bassHit, r.ps.bass), "-", r.analyse / r.seconds * 60);
  {
    auto on = [&](const char* k) { return sb::PolyScore::pct(polyA[k].ps.onAny, polyA[k].ps.found); };
    expect(on("keys") > 90 && sb::PolyScore::pct(polyA["keys"].ps.ghosts, polyA["keys"].ps.found) < 5, "polyphonic keys: over 90 % of the notes on a sounding note, under 5 % ghosts");
    expect(on("pluck") > 80 && on("pad") > 65 && on("choir") > 60, "polyphonic pluck, pad, choir: over 80, 65, 60 % of the notes on a sounding note");
    for (const auto& [name, r] : polyA) expect(r.analyse / r.seconds * 60 < 15, ("polyphonic " + name + ": a minute analyses in under 15 s").c_str());
  }
  {
    // Solo voices for the hint's other side.
    double solo = 0;
    int n = 0;
    for (const MelSet& m : kMelSets) {
      ss::Opts o;
      o.seed = 31 + static_cast<uint64_t>(n);
      o.lo = m.lo, o.hi = m.hi, o.fast = m.fast, o.seconds = 8;
      const ss::Voice v = ss::sing(o);
      solo += sb::polyHint(v.x.data(), static_cast<int64_t>(v.x.size()), v.sr);
      ++n;
    }
    solo /= n;
    double chords = (poly["keys"].hint + poly["pad"].hint + poly["choir"].hint) / 3;
    std::printf("poly hint: solo voices %.3f, chords (keys, pad, choir) %.3f\n", solo, chords);
    expect(std::isfinite(solo) && std::isfinite(chords), "the polyphony hint is measured");
    for (const auto& [name, r] : poly) expect(r.ps.found >= 0 && r.analyse / r.seconds * 60 < 30, ("polyphonic " + name + ": the melodic analysis finishes in bounds").c_str());
  }

  // ---------------------------------------------------------------- 3. speed
  {
    ss::Opts o;
    o.seed = 11, o.seconds = 60;
    const ss::Voice v = ss::sing(o);
    auto an = std::make_shared<gp::MelodicAnalysis>();
    const auto t0 = Clock::now();
    gp::analyseMelodic(v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, gp::MelodicSettings{}, *an);
    const double at = since(t0);
    const RenderTimes rt = timeRender(v.x, v.sr, an);
    std::printf("speed: analysis %.2f s per minute (target 4 s), full render %.1fx real time (%zu segments), one-note edit %.1f ms, preview %.2f ms, renderer memory %.1f MB\n",
                at, rt.ok ? rt.seconds / rt.full : 0.0, rt.segments, rt.edit * 1000, rt.preview * 1000, static_cast<double>(rt.memory) / 1048576.0);
    // K-470 K2: the Scribe pool (analysis frames and render segments on several threads), 1 thread against 4
    {
      gp::ScribePool& pool = gp::ScribePool::get();
      double a1 = 0, a4 = 0, r1 = 0, r4 = 0;
      for (int th : {1, 4}) {
        pool.setThreads(th);
        gp::MelodicAnalysis tmp;
        const auto t1 = Clock::now();
        gp::analyseMelodic(v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, gp::MelodicSettings{}, tmp);
        (th == 1 ? a1 : a4) = since(t1);
        const RenderTimes rr = timeRender(v.x, v.sr, an);
        (th == 1 ? r1 : r4) = rr.ok ? rr.full : 0.0;
      }
      pool.setThreads(0);
      std::printf("threads: analysis %.2f s per minute on 1 thread, %.2f s on 4 (%.2fx); full render %.0fx / %.0fx real time (%u cores)\n", a1, a4,
                  a4 > 0 ? a1 / a4 : 0.0, r1 > 0 ? 60.0 / r1 : 0.0, r4 > 0 ? 60.0 / r4 : 0.0, std::thread::hardware_concurrency());
    }
    expect(at < 6.0, "speed: a minute analyses in under 6 s (CI bound; 12 s before the Scribe pool)");
    expect(rt.ok && rt.seconds / rt.full > 10.0, "speed: a full render runs over 10x real time (CI bound)");
    expect(rt.ok && rt.edit < 1.0, "speed: a one-note edit renders in under a second (CI bound)");
  }

  // ---------------------------------------------------------------- 4. determinism of the bench itself
  {
    const MelResult a = runMelSet(kMelSets[1]), b = runMelSet(kMelSets[1]);
    expect(a.fr.rpa == b.fr.rpa && a.fr.octave == b.fr.octave && a.nt.matched == b.nt.matched, "the bench gives the same numbers twice");
  }

  // ---------------------------------------------------------------- 5. real material (local only)
  runReal();
  return finish();
}
