// Gridline - Scribe renderer and document model (K-84 phases 3 and 5): null render, pitch accuracy of
// edited notes, formant keep and shift, consonant pass-through, timing, splice clicks, incremental
// render against a full one, preview, the spectral fallback, extremes, the model's JSON and limits,
// and cost. Synthetic sung melodies with exact truth (scribe_synth.h); real vocals too when
// SCRIBE_VOCALS names a folder of .wav files (scratch only, never in the repo). SCRIBE_LONG=1 runs
// the 5-minute cost measurement (60 s otherwise). Silent: nothing plays.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#ifndef _WIN32
#include <sys/resource.h>
#endif
#include <vector>
#include "../../src/engine/pitch/CurveRender.h"
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../../src/engine/pitch/ScribeModel.h"
#include "../../src/engine/pitch/ScribeOps.h"
#include "../Check.h"
#include "scribe_synth.h"

namespace gp = gl::pitch;
namespace sc = gl::pitch::scribe;
namespace ss = scribe_synth;
namespace ed = gl::pitch::scribe::edit;

namespace {

using Clock = std::chrono::steady_clock;
double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

double pct(std::vector<double> v, double q) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[std::min(v.size() - 1, static_cast<size_t>(q * static_cast<double>(v.size() - 1) + 0.5))];
}
double midiHz(double m) { return 440.0 * std::exp2((m - 69.0) / 12.0); }

gp::MelodicSettings rangeFor(double lo, double hi) {
  gp::MelodicSettings s;
  s.fminHz = midiHz(lo - 3);
  s.fmaxHz = midiHz(hi + 4);
  return s;
}

struct Take {
  double sr = 48000;
  std::shared_ptr<std::vector<std::vector<float>>> audio;
  std::shared_ptr<gp::MelodicAnalysis> an;
  gp::MelodicSettings set;
  sc::Model seed;
  const std::vector<float>& x() const { return (*audio)[0]; }
};

Take makeTake(std::vector<float> x, double sr, const gp::MelodicSettings& s) {
  Take t;
  t.sr = sr;
  t.set = s;
  t.audio = std::make_shared<std::vector<std::vector<float>>>();
  t.audio->push_back(std::move(x));
  t.an = std::make_shared<gp::MelodicAnalysis>();
  gp::analyseMelodic(t.x().data(), static_cast<int64_t>(t.x().size()), sr, s, *t.an);
  sc::SourceRef src{"test", sr, static_cast<int64_t>(t.x().size()), 1};
  t.seed = sc::seedFromAnalysis(*t.an, src, sc::AnalysisRef{});
  return t;
}

std::vector<float> renderFull(const Take& t, const sc::Model& m, const gp::RenderOptions& o = {}, gp::CurveRenderer* keep = nullptr) {
  gp::CurveRenderer r;
  r.prepare(t.audio, t.sr, t.an, o);
  r.setModel(m);
  r.render();
  std::vector<float> y = r.take()[0];
  if (keep) {
    keep->prepare(t.audio, t.sr, t.an, o);
    keep->setModel(m);
    keep->render();
  }
  return y;
}

double nullDb(const std::vector<float>& a, const std::vector<float>& b) {
  double e = 0, s = 0;
  for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
    const double d = static_cast<double>(a[i]) - b[i];
    e += d * d, s += static_cast<double>(b[i]) * b[i];
  }
  return 10.0 * std::log10(e / std::max(1e-30, s) + 1e-30);
}
bool finite(const std::vector<float>& y, float lim = 8.f) {
  for (float v : y)
    if (!std::isfinite(v) || std::fabs(v) > lim) return false;
  return true;
}

// Frames of the output's pitch against a target, inside the notes' stable parts (edges trimmed).
struct PitchErr {
  std::vector<double> ct;
};
PitchErr measurePitch(const std::vector<float>& y, double sr, const gp::MelodicSettings& s, const sc::Model& m,
                      const std::function<double(const sc::NoteEdit&, int64_t)>& target, double trimSec = 0.05) {
  gp::MelodicAnalysis a;
  gp::analyseMelodic(y.data(), static_cast<int64_t>(y.size()), sr, s, a);
  PitchErr e;
  const int64_t trim = static_cast<int64_t>(trimSec * sr);
  for (const sc::NoteEdit& n : m.notes) {
    if (!n.on || n.t1 - n.t0 < 3 * trim) continue;
    for (int64_t q = n.t0 + n.o0 + trim; q < n.t1 + n.o1 - trim; q += a.hop) {
      const double f = a.pitchAt(q);
      if (f <= 0) continue;
      const double tg = target(n, q);
      if (tg <= 0) continue;
      e.ct.push_back(std::fabs(f - tg) * 100.0);
      if (std::getenv("SCRIBE_DEBUG") && std::fabs(f - tg) > 0.5)
        std::printf("  dbg: note %s at +%.0f ms of %.0f: %.1f ct\n", n.id.c_str(), (q - n.t0 - n.o0) / sr * 1000, (n.t1 - n.t0) / sr * 1000, (f - tg) * 100);
    }
  }
  return e;
}

// Harmonic amplitudes (dB) of y around sample c for fundamental f.
std::vector<double> harmonics(const std::vector<float>& y, double sr, int64_t c, double f, int K) {
  const int half = static_cast<int>(2.0 * sr / f);
  std::vector<double> out;
  for (int h = 1; h <= K; ++h) {
    double re = 0, im = 0, ws = 0;
    for (int k = -half; k <= half; ++k) {
      const int64_t i = c + k;
      if (i < 0 || i >= static_cast<int64_t>(y.size())) continue;
      const double w = 0.5 + 0.5 * std::cos(ss::kPi * k / half);
      const double ph = 2 * ss::kPi * h * f * k / sr;
      re += w * y[static_cast<size_t>(i)] * std::cos(ph), im += w * y[static_cast<size_t>(i)] * std::sin(ph);
      ws += w;
    }
    out.push_back(20 * std::log10(2 * std::sqrt(re * re + im * im) / ws + 1e-9));
  }
  return out;
}

// Clicks: isolated second-difference spikes in y (over 3x the largest nearby, and over 4x what the
// source has around the mapped position).
int clicks(const std::vector<float>& y, const std::vector<float>& x, const gp::CurveRenderer* r, double sr) {
  const int64_t n = static_cast<int64_t>(y.size());
  std::vector<float> dy(y.size(), 0.f), dx(x.size(), 0.f);
  for (int64_t k = 2; k < n; ++k) dy[static_cast<size_t>(k)] = std::fabs(y[static_cast<size_t>(k)] - 2 * y[static_cast<size_t>(k - 1)] + y[static_cast<size_t>(k - 2)]);
  for (size_t k = 2; k < x.size(); ++k) dx[k] = std::fabs(x[k] - 2 * x[k - 1] + x[k - 2]);
  const int64_t W = static_cast<int64_t>(0.001 * sr), XW = static_cast<int64_t>(0.003 * sr);
  int c = 0;
  for (int64_t k = W + 2; k + W < n; ++k) {
    const float v = dy[static_cast<size_t>(k)];
    if (v < 1e-4f) continue;
    float near = 0;
    for (int64_t j = k - W; j <= k + W; ++j)
      if (std::llabs(j - k) > 2) near = std::max(near, dy[static_cast<size_t>(j)]);
    if (v <= 3 * near) continue;
    const int64_t s = r ? static_cast<int64_t>(r->srcAt(static_cast<double>(k))) : k;
    float src = 0;
    for (int64_t j = std::max<int64_t>(2, s - XW); j <= std::min<int64_t>(static_cast<int64_t>(x.size()) - 1, s + XW); ++j) src = std::max(src, dx[static_cast<size_t>(j)]);
    if (v > 4 * src) ++c;
  }
  return c;
}

// Hard correction: every note to its nearest semitone, flat (drift 0, vibrato 0).
sc::Model hardTune(const sc::Model& seed) {
  sc::Model m = seed;
  for (sc::NoteEdit& n : m.notes) {
    n.pitch = static_cast<float>(std::round(n.orig));
    n.drift = 0, n.vib = 0;
  }
  return m;
}
// Every note moved by a pseudo-random 1..4 st up or down, flat.
sc::Model moved(const sc::Model& seed, uint64_t s) {
  sc::Model m = seed;
  ss::Rng r(s);
  for (sc::NoteEdit& n : m.notes) {
    const double st = (1 + std::floor(r.uni() * 4)) * (r.uni() < 0.5 ? -1 : 1);
    n.pitch = static_cast<float>(std::round(n.orig) + st);
    n.drift = 0, n.vib = 0;
  }
  return m;
}

long rssBytes() {
#ifdef _WIN32
  return 0;  // peak memory is measured on macOS and Linux only
#else
  rusage u{};
  getrusage(RUSAGE_SELF, &u);
#ifdef __APPLE__
  return u.ru_maxrss;
#else
  return u.ru_maxrss * 1024L;
#endif
#endif
}

bool readWav(const std::string& p, std::vector<float>& x, double& sr) {
  FILE* f = std::fopen(p.c_str(), "rb");
  if (!f) return false;
  std::vector<unsigned char> d;
  unsigned char buf[65536];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) d.insert(d.end(), buf, buf + n);
  std::fclose(f);
  if (d.size() < 44 || std::memcmp(d.data(), "RIFF", 4) || std::memcmp(d.data() + 8, "WAVE", 4)) return false;
  size_t pos = 12;
  int ch = 1, bits = 16;
  while (pos + 8 <= d.size()) {
    const uint32_t sz = d[pos + 4] | d[pos + 5] << 8 | d[pos + 6] << 16 | static_cast<uint32_t>(d[pos + 7]) << 24;
    if (!std::memcmp(d.data() + pos, "fmt ", 4)) {
      ch = d[pos + 10] | d[pos + 11] << 8;
      sr = d[pos + 12] | d[pos + 13] << 8 | d[pos + 14] << 16 | d[pos + 15] << 24;
      bits = d[pos + 22] | d[pos + 23] << 8;
    } else if (!std::memcmp(d.data() + pos, "data", 4)) {
      if (bits != 16 || ch < 1) return false;
      const size_t frames = std::min<size_t>(sz, d.size() - pos - 8) / (2 * static_cast<size_t>(ch));
      x.resize(frames);
      for (size_t i = 0; i < frames; ++i) {
        double s = 0;
        for (int c = 0; c < ch; ++c) {
          const unsigned char* q = d.data() + pos + 8 + (i * static_cast<size_t>(ch) + static_cast<size_t>(c)) * 2;
          s += static_cast<int16_t>(q[0] | q[1] << 8) / 32768.0;
        }
        x[i] = static_cast<float>(s / ch);
      }
      return true;
    }
    pos += 8 + sz + (sz & 1);
  }
  return false;
}

}  // namespace

int main() {
  // ================================================================ model
  {
    ss::Opts o;
    o.seed = 11;
    o.seconds = 8;
    const ss::Voice v = ss::sing(o);
    Take t = makeTake(v.x, v.sr, rangeFor(o.lo, o.hi));
    sc::Model m = t.seed;
    expect(!m.notes.empty() && m.notes[0].id == "a.0", "seeding gives every analysis note an id a.<n>");
    const std::string js0 = gl::jsonCompact(sc::toJson(m));
    expect(js0.find("\"p\"") == std::string::npos && js0.find("\"dr\"") == std::string::npos, "defaults are left out of the JSON");
    m.notes[1].pitch += 2;
    m.notes[1].curve = {{100, 0.5f}, {900, -0.25f}};
    m.notes[2].on = false;
    m.notes[3].o0 = 480, m.notes[3].o1 = 960;
    gl::Json j = sc::toJson(m);
    j.object["future"] = gl::Json::makeString("kept");
    j.object["notes"].object[m.notes[0].id].object["zz"] = gl::Json::makeNumber(7);
    sc::Model back;
    expect(sc::fromJson(j, back), "model JSON reads back");
    const gl::Json j2 = sc::toJson(back);
    expect(gl::jsonCompact(j2) == gl::jsonCompact(j), "model JSON round trip is exact, unknown keys kept");
    expect(back.notes[1].curve.size() == 2 && back.notes[2].on == false && back.notes[3].o1 == 960, "edits survive the round trip");
    gl::Json nv = j;
    nv.object["v"] = gl::Json::makeNumber(sc::kModelVersion + 1);
    expect(!sc::fromJson(nv, back), "a model from a newer version is refused");
    // old / short states: a note with only its span and pitch, globals missing
    gl::Json shortJ;
    gl::jsonParse(R"({"v":1,"notes":{"x.1":{"t0":100,"t1":5000,"orig":61.5}}})", shortJ);
    sc::Model sm;
    expect(sc::fromJson(shortJ, sm) && sm.notes.size() == 1 && sm.notes[0].neutral() && sm.g.neutral(), "a short state loads with every default");
    // normalize: overlaps and out-of-range values
    sc::Model bad = t.seed;
    bad.notes[1].t0 = bad.notes[0].t0 + 10;
    bad.notes[2].gainDb = 99, bad.notes[2].formant = -40, bad.notes[2].drift = std::nanf("");
    sc::normalize(bad);
    bool ordered = true;
    for (size_t i = 1; i < bad.notes.size(); ++i) ordered = ordered && bad.notes[i].t0 >= bad.notes[i - 1].t1;
    expect(ordered, "normalize removes overlaps and keeps notes in order");
    bool clamped = true;
    for (const auto& n : bad.notes) clamped = clamped && n.gainDb <= 12 && n.formant >= -12 && std::isfinite(n.drift);
    expect(clamped, "normalize clamps out-of-range and non-finite fields");
    // take key: changes with the model and the rate, not with re-serialising
    sc::Model rt;
    sc::fromJson(sc::toJson(m), rt);
    expect(gp::takeKey(m, 48000) == gp::takeKey(rt, 48000), "take key is stable across a JSON round trip");
    sc::Model m2 = m;
    m2.notes[1].pitch += 0.01f;
    expect(gp::takeKey(m, 48000) != gp::takeKey(m2, 48000) && gp::takeKey(m, 48000) != gp::takeKey(m, 44100), "take key follows the model and the output rate");
    // size at 1,000 notes
    sc::Model big;
    big.src = {"big", 48000, 48000LL * 600, 1};
    for (int i = 0; i < 1000; ++i) {
      sc::NoteEdit n;
      n.id = "a." + sc::idBase36(static_cast<uint64_t>(i));
      n.t0 = static_cast<int64_t>(i) * 24000, n.t1 = n.t0 + 20000;
      n.orig = n.pitch = 60.37f + static_cast<float>(i % 12);
      big.notes.push_back(n);
    }
    const size_t plain = gl::jsonCompact(sc::toJson(big)).size();
    for (auto& n : big.notes) {
      n.pitch += 1.23f, n.drift = 0.3f, n.vib = 1.4f, n.vibStart = 0.8f, n.vibEnd = 1.2f, n.vibRate = 5.5f, n.vibDepth = 0.4f, n.vibOnset = 0.2f;
      n.trem = 0.1f, n.formant = 1.5f, n.gainDb = -3.2f, n.fadeIn = 0.02f, n.fadeOut = 0.05f, n.glideIn = 0.04f, n.glideOut = 0.03f;
      n.consDb = -2, n.breathDb = -6, n.o0 = 480, n.o1 = 960;
      for (int k = 0; k < 8; ++k) n.curve.push_back({k * 2000, 0.1f * k});
    }
    const std::string full = gl::jsonCompact(sc::toJson(big));
    const auto t0 = Clock::now();
    gl::Json pj;
    gl::jsonParse(full, pj);
    sc::Model pm;
    sc::fromJson(pj, pm);
    const double ms = since(t0) * 1000;
    std::printf("model size, 1,000 notes: untouched %.1f KB, every field set + 8-point curves %.1f KB; parse + normalize %.2f ms\n", plain / 1024.0,
                full.size() / 1024.0, ms);
    expect(plain < 100 * 1024 && full.size() < 512 * 1024, "1,000-note model: under 100 KB untouched, under 512 KB with every field set");
    expect(ms < 50, "1,000-note model parses and normalizes quickly");
    expect(pm.notes.size() == 1000, "1,000 notes kept");
  }

  // ================================================================ synthetic renders
  ss::Opts o;
  o.seed = 5;
  o.seconds = 20;
  o.lo = 55, o.hi = 74;
  const ss::Voice v = ss::sing(o);
  Take t = makeTake(v.x, v.sr, rangeFor(o.lo, o.hi));
  std::printf("synthetic take: %.0f s, %zu notes, %zu marks\n", o.seconds, t.seed.notes.size(), t.an->marks.size());

  // ---- null
  {
    gp::CurveRenderer r;
    r.prepare(t.audio, t.sr, t.an);
    r.setModel(t.seed);
    expect(r.dirtyCount() == 0, "a seeded model with no edits leaves nothing to render");
    r.render();
    expect(r.take()[0] == t.x(), "no edits: the take is the source, bit for bit");
    gp::RenderOptions nc;
    nc.neverCopy = true;
    const std::vector<float> y = renderFull(t, t.seed, nc);
    const double nd = nullDb(y, t.x());
    std::printf("no edits through the grain path (no copying): null %.1f dB\n", nd);
    if (std::getenv("SCRIBE_DEBUG")) {
      int shown = 0;
      for (size_t k = 0; k < y.size() && shown < 12; ++k)
        if (std::fabs(y[k] - t.x()[k]) > 1e-4f) {
          std::printf("  dbg null: k %zu (%.4f s) y %.5f x %.5f\n", k, k / t.sr, y[k], t.x()[k]);
          ++shown;
          k += 2000;
        }
    }
    expect(nd < -90, "no edits through the grain path: null under -90 dB");
  }

  // ---- pitch accuracy of edited notes
  {
    const sc::Model m = moved(t.seed, 3);
    gp::CurveRenderer r;
    const std::vector<float> y = renderFull(t, m, {}, &r);
    expect(finite(y), "moved notes: output finite");
    int fbN = 0;
    for (size_t i = 0; i < m.notes.size(); ++i) fbN += r.usesFallback(i);
    const PitchErr e = measurePitch(y, t.sr, t.set, m, [](const sc::NoteEdit& n, int64_t) { return static_cast<double>(n.pitch); });
    std::printf("moved notes (+-1..4 st, flat): %zu frames, median %.2f ct, p95 %.2f ct; %d of %zu notes on the fallback; clicks %d\n", e.ct.size(),
                pct(e.ct, 0.5), pct(e.ct, 0.95), fbN, m.notes.size(), clicks(y, t.x(), &r, t.sr));
    expect(e.ct.size() > 1000 && pct(e.ct, 0.5) < 2.0, "edited notes: median pitch within 2 ct of the target");
    expect(pct(e.ct, 0.95) < 10.0, "edited notes: p95 within 10 ct");
    expect(clicks(y, t.x(), &r, t.sr) == 0, "edited notes: no splice clicks");
    // hard correction, drift and vibrato flattened, the notes kept in place
    const sc::Model h = hardTune(t.seed);
    const std::vector<float> yh = renderFull(t, h);
    const PitchErr eh = measurePitch(yh, t.sr, t.set, h, [](const sc::NoteEdit& n, int64_t) { return static_cast<double>(n.pitch); });
    std::printf("hard correction: median %.2f ct, p95 %.2f ct\n", pct(eh.ct, 0.5), pct(eh.ct, 0.95));
    expect(pct(eh.ct, 0.5) < 2.0 && pct(eh.ct, 0.95) < 10.0, "hard correction to the scale: median < 2 ct, p95 < 10 ct");
    // drift and vibrato kept (shift only): the output follows the sung line moved by the shift
    sc::Model k = t.seed;
    for (auto& n : k.notes) n.pitch = n.orig + 2.0f;
    const std::vector<float> yk = renderFull(t, k);
    const gp::MelodicAnalysis& A = *t.an;
    const PitchErr ek = measurePitch(yk, t.sr, t.set, k, [&](const sc::NoteEdit&, int64_t q) {
      const double f = A.pitchAt(q);
      return f > 0 ? f + 2.0 : 0.0;
    });
    std::printf("+2 st keeping drift and vibrato: median %.2f ct, p95 %.2f ct from the sung line + 2 st\n", pct(ek.ct, 0.5), pct(ek.ct, 0.95));
    expect(pct(ek.ct, 0.5) < 3.0, "+2 st with vibrato kept: the sung line follows within 3 ct (median)");
  }

  // ---- formant keep (+3 st against a voice sung 3 st higher with the same vowels)
  {
    sc::Model m = t.seed;
    for (auto& n : m.notes) n.pitch = n.orig + 3.0f;
    const std::vector<float> y = renderFull(t, m);
    ss::Opts o3 = o;
    o3.detune = 3;
    const ss::Voice v3 = ss::sing(o3);
    std::vector<double> err;
    for (const ss::TNote& n : v.notes) {
      if (n.t1 - n.t0 < 0.3) continue;
      for (double tt = n.t0 + 0.08; tt < n.t1 - 0.08; tt += 0.05) {
        const int64_t c = static_cast<int64_t>(tt * v.sr);
        const double f = midiHz(v3.midi[static_cast<size_t>(c)]);
        const int K = std::min(20, static_cast<int>(4000 / f));
        const auto ho = harmonics(v3.x, v.sr, c, f, K), hy = harmonics(y, v.sr, c, f, K);
        const double top = *std::max_element(ho.begin(), ho.end());
        for (int h = 0; h < K; ++h)
          if (ho[static_cast<size_t>(h)] > top - 30) err.push_back(std::fabs(ho[static_cast<size_t>(h)] - hy[static_cast<size_t>(h)]));
      }
    }
    std::printf("formant keep at +3 st: harmonic level error vs the voice sung there, median %.2f dB, mean %.2f dB (%zu harmonics)\n", pct(err, 0.5),
                [&] { double s = 0; for (double e : err) s += e; return err.empty() ? 0.0 : s / err.size(); }(), err.size());
    expect(!err.empty() && pct(err, 0.5) < 3.0, "formants kept at +3 st: harmonic envelope within 3 dB (median)");
  }

  // ---- formant shift alone (+3 st, pitch fixed)
  {
    sc::Model m = t.seed;
    for (auto& n : m.notes) n.formant = 3;
    const std::vector<float> y = renderFull(t, m);
    const PitchErr e = measurePitch(y, t.sr, t.set, m, [&](const sc::NoteEdit&, int64_t q) { return t.an->pitchAt(q); });
    // envelope shift: harmonic levels on a log-frequency grid, best match of the output's against the source's
    std::vector<double> shifts;
    for (const ss::TNote& n : v.notes) {
      if (n.t1 - n.t0 < 0.3) continue;
      const int64_t c = static_cast<int64_t>((0.5 * (n.t0 + n.t1)) * v.sr);
      const double f = midiHz(v.midi[static_cast<size_t>(c)]);
      const int K = std::min(40, static_cast<int>(5000 / f));
      const auto hx = harmonics(t.x(), v.sr, c, f, K), hy = harmonics(y, v.sr, c, f, K);
      auto env = [&](const std::vector<double>& hh, double fq) {  // linear in log-frequency between harmonics
        const double hp = fq / f;
        const int i = static_cast<int>(std::floor(hp));
        if (i < 1 || i >= K) return -200.0;
        return hh[static_cast<size_t>(i - 1)] + (hh[static_cast<size_t>(i)] - hh[static_cast<size_t>(i - 1)]) * (hp - i);
      };
      double best = 0, bv = -1e30;
      for (double st = 0; st <= 6.0; st += 0.05) {
        double sc_ = 0;
        int cnt = 0;
        for (double lf = std::log2(400); lf < std::log2(3500); lf += 0.02) {
          const double fq = std::exp2(lf);
          const double a = env(hx, fq / std::exp2(st / 12)), b = env(hy, fq);
          if (a < -150 || b < -150) continue;
          sc_ -= (a - b) * (a - b), ++cnt;
        }
        if (cnt > 20 && sc_ / cnt > bv) bv = sc_ / cnt, best = st;
      }
      shifts.push_back(best);
    }
    std::printf("formant shift +3 st alone: pitch median %.2f ct off the sung line; envelope moved median %.2f st (p10 %.2f, p90 %.2f)\n", pct(e.ct, 0.5),
                pct(shifts, 0.5), pct(shifts, 0.1), pct(shifts, 0.9));
    expect(pct(e.ct, 0.5) < 2.0, "formant shift alone: pitch unchanged within 2 ct");
    expect(std::fabs(pct(shifts, 0.5) - 3.0) < 0.5, "formant shift alone: envelope moved 3 st within 0.5 st");
  }

  // ---- consonants pass through around pitch edits
  {
    sc::Model m = t.seed;
    for (auto& n : m.notes) n.pitch = n.orig + 2.5f, n.formant = 1.0f;
    const std::vector<float> y = renderFull(t, m);
    double worst = -200;
    int spans = 0;
    for (const gp::ConsonantSpan& cs : t.an->consonants) {
      if (cs.kind == gp::SpanKind::Plosive) continue;
      const int64_t a = cs.start + static_cast<int64_t>(0.012 * t.sr), b = cs.end - static_cast<int64_t>(0.012 * t.sr);
      if (b - a < static_cast<int64_t>(0.01 * t.sr)) continue;
      double e = 0, s = 0;
      for (int64_t k = a; k < b; ++k) {
        const double d = y[static_cast<size_t>(k)] - t.x()[static_cast<size_t>(k)];
        e += d * d, s += static_cast<double>(t.x()[static_cast<size_t>(k)]) * t.x()[static_cast<size_t>(k)];
      }
      worst = std::max(worst, 10 * std::log10(e / std::max(1e-20, s) + 1e-30));
      ++spans;
    }
    std::printf("consonants and breaths inside pitch edits: %d spans, worst difference from the source %.1f dB\n", spans, worst);
    expect(spans > 3 && worst < -40, "consonants and breaths pass through pitch edits unchanged (difference under -40 dB)");
  }

  // ---- timing: move one note later, stretch another
  {
    sc::Model m = t.seed;
    size_t mv = 0, st = 0;
    for (size_t i = 2; i + 2 < m.notes.size(); ++i)
      if (m.notes[i].t1 - m.notes[i].t0 > 0.35 * t.sr && m.notes[i].t0 - m.notes[i - 1].t1 > 0.06 * t.sr && !mv) mv = i;
    for (size_t i = mv + 3; i + 2 < m.notes.size(); ++i)
      if (m.notes[i].t1 - m.notes[i].t0 > 0.3 * t.sr && !st) st = i;
    const int64_t d = static_cast<int64_t>(0.04 * t.sr);
    m.notes[mv].o0 = m.notes[mv].o1 = d;
    const int64_t L = m.notes[st].t1 - m.notes[st].t0;
    m.notes[st].o1 = L / 2;  // x1.5
    gp::CurveRenderer r;
    const std::vector<float> y = renderFull(t, m, {}, &r);
    gp::MelodicAnalysis a;
    gp::analyseMelodic(y.data(), static_cast<int64_t>(y.size()), t.sr, t.set, a);
    auto findNote = [&](double at, double pitch) {
      double best = 1e9;
      for (const gp::Note& n : a.notes)
        if (std::fabs(n.pitch - pitch) < 0.5) best = std::min(best, std::fabs(static_cast<double>(n.start) - at));
      return best / t.sr * 1000.0;
    };
    const double eMove = findNote(static_cast<double>(m.notes[mv].t0 + d), m.notes[mv].orig);
    const double eOrig = findNote(static_cast<double>(m.notes[mv].t0), m.notes[mv].orig);
    // the stretched note's length and pitch
    double len = 0, pErr = 1e9;
    for (const gp::Note& n : a.notes)
      if (std::fabs(static_cast<double>(n.start - m.notes[st].t0)) < 0.05 * t.sr && std::fabs(n.pitch - m.notes[st].orig) < 0.5)
        len = static_cast<double>(n.end - n.start), pErr = std::fabs(n.pitch - m.notes[st].orig) * 100;
    std::printf("timing: moved note found %.1f ms from its new start (%.1f ms from the old one); stretched x1.5 note %.0f ms long (want %.0f), centre %.2f ct off; clicks %d\n",
                eMove, eOrig, len / t.sr * 1000, 1.5 * L / t.sr * 1000, pErr, clicks(y, t.x(), &r, t.sr));
    expect(eMove < 10.0, "a moved note starts where it was moved (within 10 ms)");
    expect(std::fabs(len - 1.5 * static_cast<double>(L)) < 0.05 * t.sr, "a note stretched x1.5 is 1.5 times as long (within 50 ms)");
    expect(pErr < 3.0, "a stretched note keeps its pitch within 3 ct");
    expect(clicks(y, t.x(), &r, t.sr) == 0, "timing edits: no clicks");
    expect(std::fabs(r.outAt(static_cast<double>(m.notes[mv].t0)) - static_cast<double>(m.notes[mv].t0 + d)) < 1 && r.length() == static_cast<int64_t>(t.x().size()),
           "time map puts the note where asked and keeps the take's length");
  }

  // ---- incremental equals full
  {
    gp::CurveRenderer r;
    r.prepare(t.audio, t.sr, t.an);
    sc::Model m = moved(t.seed, 9);
    r.setModel(m);
    r.render();
    const size_t segs = r.segmentCount();
    m.notes[m.notes.size() / 2].pitch += 1.0f;
    m.notes[m.notes.size() / 2].formant = -2.0f;
    r.setModel(m);
    const size_t dirty = r.dirtyCount();
    const auto t0 = Clock::now();
    r.render(m.notes[m.notes.size() / 2].t0);
    const double incMs = since(t0) * 1000;
    const std::vector<float> full = renderFull(t, m);
    std::printf("incremental: %zu segments, one note edited -> %zu re-rendered in %.1f ms\n", segs, dirty, incMs);
    expect(segs > 5 && dirty >= 1 && dirty <= 2, "one note edited re-renders one or two segments");
    expect(r.take()[0] == full, "incremental render equals a full render, bit for bit");
    // undo back to the earlier model, and a timing edit
    m.notes[3].o0 = m.notes[3].o1 = static_cast<int64_t>(0.03 * t.sr);
    r.setModel(m);
    r.render();
    expect(r.take()[0] == renderFull(t, m), "incremental equals full after a timing edit");
    r.setModel(t.seed);
    r.render();
    expect(r.take()[0] == t.x(), "back to no edits: the take is the source again");
  }

  // ---- preview
  {
    sc::Model m = moved(t.seed, 4);
    gp::CurveRenderer r;
    r.prepare(t.audio, t.sr, t.an);
    r.setModel(m);
    r.render();
    double worst = 0, worstAbs = 0, corrMin = 1;
    for (size_t i = 0; i < m.notes.size(); ++i) {
      gp::Preview p;
      const auto t0 = Clock::now();
      r.renderPreview(i, p);
      const double ms = since(t0) * 1000;
      worstAbs = std::max(worstAbs, ms);
      worst = std::max(worst, ms / std::max(0.25, static_cast<double>(m.notes[i].t1 - m.notes[i].t0) / t.sr));
      double xy = 0, xx = 0, yy = 0;
      for (int64_t k = m.notes[i].t0 + p.fade; k < m.notes[i].t1 - p.fade; ++k) {
        const double a = p.data[0][static_cast<size_t>(k - p.start)], b = r.take()[0][static_cast<size_t>(k)];
        xy += a * b, xx += a * a, yy += b * b;
      }
      if (xx > 1e-6) corrMin = std::min(corrMin, xy / std::sqrt(xx * yy + 1e-30));
    }
    std::printf("preview: worst %.2f ms for one note, %.2f ms per second of note; lowest correlation with the full render %.4f\n", worstAbs, worst, corrMin);
    expect(worstAbs < 30, "preview of a dragged note: under 30 ms of work");
    expect(corrMin > 0.97, "preview sounds like the full render (correlation > 0.97)");
  }

  // ---- spectral fallback
  {
    sc::Model m = t.seed;
    for (auto& n : m.notes) n.pitch = std::round(n.orig) + 2.0f, n.drift = 0, n.vib = 0;
    gp::RenderOptions fo;
    fo.forceFallback = true;
    gp::CurveRenderer r;
    const std::vector<float> y = renderFull(t, m, fo, &r);
    int used = 0;
    for (size_t i = 0; i < m.notes.size(); ++i) used += r.usesFallback(i);
    const PitchErr e = measurePitch(y, t.sr, t.set, m, [](const sc::NoteEdit& n, int64_t) { return static_cast<double>(n.pitch); });
    std::printf("fallback (every note, +2 st flat): %d notes, median %.2f ct, p95 %.2f ct; clicks %d\n", used, pct(e.ct, 0.5), pct(e.ct, 0.95),
                clicks(y, t.x(), &r, t.sr));
    expect(used == static_cast<int>(m.notes.size()) && finite(y), "fallback renders every note, finite");
    expect(pct(e.ct, 0.5) < 5.0 && pct(e.ct, 0.95) < 15.0, "fallback: median within 5 ct of the target, p95 within 15 ct");
    float cmin = 1, cmax = 0;
    for (size_t i = 0; i < m.notes.size(); ++i) cmin = std::min(cmin, r.noteConfidence(i)), cmax = std::max(cmax, r.noteConfidence(i));
    std::printf("note confidence on the synthetic voice: %.2f .. %.2f\n", cmin, cmax);
  }

  // ---- level, deleted notes, extremes
  {
    sc::Model m = t.seed;
    m.notes[1].on = false;
    m.notes[2].gainDb = -12;
    gp::CurveRenderer r;
    const std::vector<float> y = renderFull(t, m, {}, &r);
    auto rms = [&](const std::vector<float>& s, int64_t a, int64_t b) {
      double e = 0;
      for (int64_t k = a; k < b; ++k) e += static_cast<double>(s[static_cast<size_t>(k)]) * s[static_cast<size_t>(k)];
      return std::sqrt(e / std::max<int64_t>(1, b - a));
    };
    const int64_t pad = static_cast<int64_t>(0.02 * t.sr);
    const double del = rms(y, m.notes[1].t0 + pad, m.notes[1].t1 - pad);
    const double g12 = 20 * std::log10(rms(y, m.notes[2].t0 + pad, m.notes[2].t1 - pad) / rms(t.x(), m.notes[2].t0 + pad, m.notes[2].t1 - pad));
    expect(del < 1e-6, "a deleted note is silent");
    expect(std::fabs(g12 + 12) < 0.3, "note gain -12 dB is -12 dB");
    sc::Model ex = t.seed;
    for (size_t i = 0; i < ex.notes.size(); ++i) {
      auto& n = ex.notes[i];
      n.pitch = n.orig + (i % 2 ? 24.f : -24.f);
      n.formant = i % 3 ? 12.f : -12.f;
      n.gainDb = 12, n.vib = 2, n.drift = 2, n.trem = 1, n.vibRate = 12, n.vibDepth = 3;
      n.o0 = static_cast<int64_t>((i % 2 ? 1 : -1) * 3 * t.sr), n.o1 = -n.o0;
      n.curve = {{0, 24.f}, {1000, -24.f}};
    }
    ex.g.pull = 1, ex.g.steady = 2, ex.g.formant = 12;
    const std::vector<float> ye = renderFull(t, ex);
    expect(finite(ye, 64.f), "every field at its extreme: output finite");
    gp::RenderOptions fo;
    fo.forceFallback = true;
    expect(finite(renderFull(t, ex, fo), 64.f), "extremes through the fallback: finite");
  }

  // ---- the touch-up tools, by ear (renders measured)
  {
    auto rmsDb = [](const std::vector<float>& s, int64_t a, int64_t b) {
      double e = 0;
      a = std::max<int64_t>(0, a), b = std::min<int64_t>(static_cast<int64_t>(s.size()), b);
      for (int64_t k = a; k < b; ++k) e += static_cast<double>(s[static_cast<size_t>(k)]) * s[static_cast<size_t>(k)];
      return 10 * std::log10(e / std::max<int64_t>(1, b - a) + 1e-20);
    };
    // Correct with drift: the slow wander around each centre falls, the vibrato stays.
    {
      sc::Model m = t.seed;
      ed::CorrectOpts o;
      o.centre = 1, o.drift = 1, o.snap = ed::Snap::Semitone;
      ed::correct(m, {}, o);
      const std::vector<float> y = renderFull(t, m);
      gp::MelodicAnalysis ay;
      gp::analyseMelodic(y.data(), static_cast<int64_t>(y.size()), t.sr, t.set, ay);
      double wanderSrc = 0, wanderOut = 0, vibSrc = 0, vibOut = 0;
      int nw = 0, nv = 0;
      for (const sc::NoteEdit& n : m.notes) {
        const int64_t a = (n.t0 + static_cast<int64_t>(0.08 * t.sr)) / ay.hop, b = (n.t1 - static_cast<int64_t>(0.08 * t.sr)) / ay.hop;
        if (b - a < 20) continue;
        double ws = 0, wo = 0, vs = 0, vo = 0;
        int c = 0;
        for (int64_t f = a; f < b; ++f) {
          const size_t i = static_cast<size_t>(f);
          if (i >= ay.centre.size() || i >= t.an->centre.size() || ay.centre[i] <= 0 || t.an->centre[i] <= 0 || ay.f0[i] <= 0 || t.an->f0[i] <= 0) continue;
          ws += std::pow(t.an->centre[i] - n.orig, 2), wo += std::pow(ay.centre[i] - n.pitch, 2);
          vs += std::pow(t.an->f0[i] - t.an->centre[i], 2), vo += std::pow(ay.f0[i] - ay.centre[i], 2);
          ++c;
        }
        if (c < 20) continue;
        wanderSrc += std::sqrt(ws / c), wanderOut += std::sqrt(wo / c), ++nw;
        if (std::sqrt(vs / c) > 0.1) vibSrc += std::sqrt(vs / c), vibOut += std::sqrt(vo / c), ++nv;
      }
      std::printf("correct with drift 100 %%: wander %.1f -> %.1f ct (%d notes), vibrato %.1f -> %.1f ct (%d notes)\n", 100 * wanderSrc / std::max(1, nw),
                  100 * wanderOut / std::max(1, nw), nw, 100 * vibSrc / std::max(1, nv), 100 * vibOut / std::max(1, nv), nv);
      expect(nw > 5 && wanderOut < 0.6 * wanderSrc, "correct with drift: the slow wander falls by more than 40 %");
      expect(nv > 0 && std::fabs(vibOut / vibSrc - 1) < 0.15, "correct with drift: the vibrato depth stays within 15 %");
    }
    // Relative semitone drag: the note's own cents are kept.
    {
      sc::Model m = t.seed;
      const size_t k = 2;
      const float before = m.notes[k].pitch;
      ed::dragPitch(m, {m.notes[k].id}, {before}, 1.4, ed::Snap::Semitone, {}, true);
      const std::vector<float> y = renderFull(t, m);
      sc::Model one;
      one.notes = {m.notes[k]};
      const PitchErr e = measurePitch(y, t.sr, t.set, one, [&](const sc::NoteEdit&, int64_t q) { return t.an->pitchAt(q) > 0 ? t.an->pitchAt(q) + 1.0 : 0.0; });
      expect(std::fabs(m.notes[k].pitch - (before + 1.0f)) < 1e-4f && !e.ct.empty() && pct(e.ct, 0.5) < 3.0, "relative drag: one semitone up, the sung line kept within 3 ct");
    }
    // Consonants and breath at -12 dB: those spans fall 12 dB, the notes stay.
    {
      sc::Model m = t.seed;
      for (auto& n : m.notes) n.consDb = -12, n.breathDb = -12;
      const std::vector<float> y = renderFull(t, m);
      std::vector<double> spanD, noteD;
      for (const gp::ConsonantSpan& cs : t.an->consonants) {
        const int64_t a = cs.start + static_cast<int64_t>(0.008 * t.sr), b = cs.end - static_cast<int64_t>(0.008 * t.sr);
        if (b - a < static_cast<int64_t>(0.01 * t.sr) || ed::spanOwner(m, cs).empty()) continue;
        spanD.push_back(rmsDb(y, a, b) - rmsDb(t.x(), a, b));
      }
      for (const sc::NoteEdit& n : m.notes) {
        const int64_t a = n.t0 + static_cast<int64_t>(0.03 * t.sr), b = n.t1 - static_cast<int64_t>(0.03 * t.sr);
        if (b - a > static_cast<int64_t>(0.05 * t.sr)) noteD.push_back(std::fabs(rmsDb(y, a, b) - rmsDb(t.x(), a, b)));
      }
      std::printf("consonants -12 dB: %zu spans, median change %.2f dB; notes changed by %.2f dB at most\n", spanD.size(), pct(spanD, 0.5), pct(noteD, 1.0));
      expect(spanD.size() > 3 && std::fabs(pct(spanD, 0.5) + 12) < 1.5, "consonants and breath at -12 dB: the spans fall 12 dB (within 1.5 dB)");
      expect(!noteD.empty() && pct(noteD, 1.0) < 0.5, "consonants and breath at -12 dB: the notes stay within 0.5 dB");
    }
    // Fades: a 100 ms fade in is quiet at its start and full after it.
    {
      sc::Model m = t.seed;
      sc::NoteEdit& n = m.notes[3];
      n.fadeIn = 0.1f;
      const std::vector<float> y = renderFull(t, m);
      const int64_t s0 = n.t0, w = static_cast<int64_t>(0.015 * t.sr);
      const double head = rmsDb(y, s0, s0 + w) - rmsDb(t.x(), s0, s0 + w);
      const double after = rmsDb(y, s0 + static_cast<int64_t>(0.12 * t.sr), s0 + static_cast<int64_t>(0.12 * t.sr) + w) -
                           rmsDb(t.x(), s0 + static_cast<int64_t>(0.12 * t.sr), s0 + static_cast<int64_t>(0.12 * t.sr) + w);
      expect(head < -12 && std::fabs(after) < 0.5, "fade in: quiet at the note's start, full after the fade");
    }
    // Even levels: the notes' loudness spread falls.
    {
      sc::Model m = t.seed;
      auto spread = [&](const std::vector<float>& y) {
        std::vector<double> l;
        for (const sc::NoteEdit& n : m.notes)
          if (n.t1 - n.t0 > static_cast<int64_t>(0.15 * t.sr)) l.push_back(rmsDb(y, n.t0 + static_cast<int64_t>(0.03 * t.sr), n.t1 - static_cast<int64_t>(0.03 * t.sr)));
        double mu = 0, v = 0;
        for (double x : l) mu += x;
        mu /= std::max<size_t>(1, l.size());
        for (double x : l) v += (x - mu) * (x - mu);
        return std::sqrt(v / std::max<size_t>(1, l.size()));
      };
      const double before = spread(t.x());
      ed::evenLevels(m, {}, 1.0, [&](const sc::NoteEdit& n) { return ed::noteLevelDb(*t.an, n); });
      const double after = spread(renderFull(t, m));
      std::printf("even levels 100 %%: note level spread %.2f -> %.2f dB\n", before, after);
      expect(before > 1.0 && after < 0.5 * before, "even levels: the spread of the notes' loudness halves or better");
    }
    // Quantize: each moved note's output start lands on the grid (the renderer's time map).
    {
      sc::Model m = t.seed;
      const double step = 0.25 * t.sr;
      ed::quantize(m, {}, [&](double s) { return std::round(s / step) * step; }, 1.0, true);
      gp::CurveRenderer r;
      renderFull(t, m, {}, &r);
      int on = 0, all = 0;
      for (const sc::NoteEdit& n : m.notes) {
        if (!n.on || n.noise) continue;
        ++all;
        const double o = r.outAt(static_cast<double>(n.t0));
        if (std::fabs(o - std::round(o / step) * step) < 2) ++on;
      }
      std::printf("quantize to 250 ms: %d of %d notes start on the grid\n", on, all);
      expect(all > 5 && on >= all * 8 / 10, "quantize: at least 80 % of the notes start on the grid in the take");
    }
    // Border: moving the border between two touching notes moves where the pitch changes.
    {
      sc::Model m = t.seed;
      size_t k = 0;
      while (k + 1 < m.notes.size() && !(m.notes[k].t1 == m.notes[k + 1].t0 && m.notes[k].t1 - m.notes[k].t0 > static_cast<int64_t>(0.3 * t.sr) &&
                                         m.notes[k + 1].t1 - m.notes[k + 1].t0 > static_cast<int64_t>(0.3 * t.sr)))
        ++k;
      if (k + 1 < m.notes.size()) {
        const int64_t old = m.notes[k].t1, d = static_cast<int64_t>(0.08 * t.sr);
        m.notes[k].pitch = m.notes[k].orig + 3;
        m.notes[k + 1].pitch = m.notes[k + 1].orig - 3;
        ed::moveBorder(m, m.notes[k].id, m.notes[k + 1].id, old + d);
        const std::vector<float> y = renderFull(t, m);
        gp::MelodicAnalysis ay;
        gp::analyseMelodic(y.data(), static_cast<int64_t>(y.size()), t.sr, t.set, ay);
        const int64_t q = old + static_cast<int64_t>(0.03 * t.sr);
        const double at = ay.pitchAt(q), wantA = t.an->pitchAt(q) + 3;
        std::printf("border moved 80 ms: 30 ms past the old border the pitch is %.2f, the first note's target %.2f\n", at, wantA);
        expect(at > 0 && std::fabs(at - wantA) < 0.3, "border: past the old border the first note's edit still sounds");
      } else {
        expect(false, "border: the synthetic voice has two long touching notes");
      }
    }
  }

  // ---- block-size and stereo: two channels render the same grains
  {
    auto st = std::make_shared<std::vector<std::vector<float>>>(2, t.x());
    for (float& s : (*st)[1]) s *= 0.5f;
    gp::CurveRenderer r;
    r.prepare(st, t.sr, t.an);
    r.setModel(moved(t.seed, 2));
    r.render();
    bool same = true;
    for (size_t k = 0; k < t.x().size(); ++k) same = same && std::fabs(r.take()[1][k] - 0.5f * r.take()[0][k]) <= 1e-6f * (1 + std::fabs(r.take()[0][k]));
    expect(same, "stereo: both channels get the same grains");
  }

  // ================================================================ cost (60 s; 5 minutes with SCRIBE_LONG=1)
  {
    const bool lng = std::getenv("SCRIBE_LONG") != nullptr;
    const double secs = lng ? 300 : 60;
    std::vector<float> x;
    for (uint64_t s = 1; static_cast<double>(x.size()) < secs * 48000; ++s) {
      ss::Opts oo = o;
      oo.seed = 100 + s;
      const ss::Voice vv = ss::sing(oo);
      x.insert(x.end(), vv.x.begin(), vv.x.end());
    }
    x.resize(static_cast<size_t>(secs * 48000));
    const long rss0 = rssBytes();
    auto t0 = Clock::now();
    Take big = makeTake(std::move(x), 48000, rangeFor(o.lo, o.hi));
    const double ana = since(t0);
    gp::CurveRenderer r;
    r.prepare(big.audio, big.sr, big.an);
    const sc::Model m = hardTune(big.seed);
    t0 = Clock::now();
    r.setModel(m);
    const double ctlMs = since(t0) * 1000;
    t0 = Clock::now();
    r.render();
    const double ren = since(t0);
    const long rss1 = rssBytes();
    sc::Model m2 = m;
    m2.notes[m2.notes.size() / 2].pitch += 1;
    t0 = Clock::now();
    r.setModel(m2);
    r.render(m2.notes[m2.notes.size() / 2].t0);
    const double one = since(t0) * 1000;
    std::printf("cost, %.0f s mono 48 kHz vocal, %zu notes, %zu segments: analysis %.2f s, controls %.1f ms, full render %.2f s (%.1f x real time), "
                "one-note edit %.1f ms; renderer memory %.1f MB (take %.1f MB), peak RSS growth %.1f MB\n",
                secs, m.notes.size(), r.segmentCount(), ana, ctlMs, ren, secs / ren, one, r.memoryBytes() / 1048576.0, secs * 48000 * 4 / 1048576.0,
                (rss1 - rss0) / 1048576.0);
    expect(ren < secs / 30.0, "full render at least 30x faster than real time (3-minute vocal under 6 s)");
    expect(one < 200, "re-render after a one-note edit under 200 ms");
    expect(r.memoryBytes() - static_cast<size_t>(secs * 48000 * 4) < 10u << 20, "renderer state beside the take under 10 MB");
  }

  // ================================================================ real vocals (SCRIBE_VOCALS=<folder>)
  if (const char* dir = std::getenv("SCRIBE_VOCALS")) {
    std::vector<std::string> names;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
      const std::string n = e.path().filename().string();
      if (n.size() > 4 && n.substr(n.size() - 4) == ".wav") names.push_back(n);
    }
    std::sort(names.begin(), names.end());
    std::printf("| clip | notes | fallback | null (copy) | null grain path dB | incr == full | hard tune med/p95 ct | +3 st med ct | clicks | render x RT |\n");
    bool allNull = true, allInc = true;
    std::vector<double> allHard;
    int allClicks = 0;
    for (const std::string& n : names) {
      std::vector<float> x;
      double sr = 44100;
      if (!readWav(std::string(dir) + "/" + n, x, sr)) continue;
      const bool female = n[0] == 'f';
      gp::MelodicSettings s;
      s.fminHz = female ? 130 : 65;
      s.fmaxHz = female ? 1300 : 800;
      Take vt = makeTake(std::move(x), sr, s);
      gp::CurveRenderer r;
      r.prepare(vt.audio, vt.sr, vt.an);
      r.setModel(vt.seed);
      r.render();
      const bool nullOk = r.take()[0] == vt.x();
      gp::RenderOptions nc;
      nc.neverCopy = true;
      const double nd = nullDb(renderFull(vt, vt.seed, nc), vt.x());
      const sc::Model h = hardTune(vt.seed);
      const auto t0 = Clock::now();
      r.setModel(h);
      r.render();
      const double rt = (static_cast<double>(vt.x().size()) / sr) / since(t0);
      int fbN = 0;
      for (size_t i = 0; i < h.notes.size(); ++i) fbN += r.usesFallback(i);
      const std::vector<float> yh = r.take()[0];
      const PitchErr eh = measurePitch(yh, sr, s, h, [](const sc::NoteEdit& q, int64_t) { return static_cast<double>(q.pitch); }, 0.06);
      const int ck = clicks(yh, vt.x(), &r, sr);
      // incremental: edit one note, compare with a fresh full render
      sc::Model h2 = h;
      if (!h2.notes.empty()) h2.notes[h2.notes.size() / 2].pitch += 2, h2.notes[h2.notes.size() / 3].formant = 2;
      r.setModel(h2);
      r.render();
      const bool inc = r.take()[0] == renderFull(vt, h2);
      sc::Model up = vt.seed;
      for (auto& q : up.notes) q.pitch = q.orig + 3;
      const std::vector<float> yu = renderFull(vt, up);
      const gp::MelodicAnalysis& A = *vt.an;
      const PitchErr eu = measurePitch(yu, sr, s, up, [&](const sc::NoteEdit&, int64_t q) {
        const double f = A.pitchAt(q);
        return f > 0 ? f + 3.0 : 0.0;
      }, 0.06);
      std::printf("| %s | %zu | %d | %s | %.1f | %s | %.2f / %.2f | %.2f | %d | %.0f |\n", n.c_str(), h.notes.size(), fbN, nullOk ? "exact" : "DIFF", nd,
                  inc ? "exact" : "DIFF", pct(eh.ct, 0.5), pct(eh.ct, 0.95), pct(eu.ct, 0.5), ck, rt);
      allNull = allNull && nullOk && nd < -90;
      allInc = allInc && inc;
      allHard.insert(allHard.end(), eh.ct.begin(), eh.ct.end());
      allClicks += ck;
    }
    if (!names.empty()) {
      std::printf("real vocals, hard correction over all clips: median %.2f ct, p95 %.2f ct; clicks %d\n", pct(allHard, 0.5), pct(allHard, 0.95), allClicks);
      expect(allNull, "real vocals: no edits gives the source bit for bit, grain path under -90 dB");
      expect(allInc, "real vocals: incremental render equals a full render, bit for bit");
      expect(pct(allHard, 0.95) < 15.0, "real vocals: hard correction p95 under 15 ct");
    }
  }
  return finish();
}
