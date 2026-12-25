// Gridline - Scribe polyphonic renderer. See PolyRender.h.
#include "PolyRender.h"
#include <signalsmith-stretch/signalsmith-stretch.h>
#include <algorithm>
#include <cmath>
#include "ScribePool.h"
#include "Yin.h"
#include "../../core/ClampSafe.h"

namespace gl::pitch {

namespace {

constexpr long kSeed = 0x706f6c79;
constexpr double kWidth = 0.5;  // a partial's mask width, bins (measured: wider leaves more of a moved note behind)
using Spectral = signalsmith::stretch::SignalsmithStretch<float>;

double midiHz(double m, double a4) { return a4 * std::exp2((m - 69.0) / 12.0); }

bool edited(const scribe::NoteEdit& n) {
  return std::fabs(n.pitch - n.orig) > 1e-4f || n.gainDb != 0 || !n.on || n.formant != 0 || n.o0 != 0 || n.o1 != 0;
}

// One note's work: where its original lies in the take and where its edited sound goes, the masked original and the
// edited sound (per channel).
struct NoteOut {
  int64_t at = 0, editAt = 0;
  std::vector<std::vector<float>> stem, edit;
};

// A channel list offset by `at` samples, for the stretch's process() (it reads buffers as [channel][sample]).
struct Offset {
  std::vector<std::vector<float>>* v;
  int64_t at;
  float* operator[](size_t c) const { return (*v)[c].data() + at; }
};

}  // namespace

struct PolyRenderer::Impl {
  std::shared_ptr<const std::vector<std::vector<float>>> audio;
  std::shared_ptr<const MelodicAnalysis> an;
  double sr = 48000, a4 = 440;
  int nch = 0, W = 4096, hop = 1024;
  int64_t N = 0;
  scribe::Model model;
  std::vector<std::vector<float>> take;
  std::vector<float> win;
  int lastR = 0;

  // ---------------------------------------------------------------- masks
  struct Tone {
    double f0 = 0, amp = 1, B = 0;
    int64_t t0 = 0, t1 = 0;
  };
  // A tone's weight added onto bins (its partials as narrow Gaussians, plain or stretched like a piano string,
  // falling with the partial number; the larger of the two layouts on each bin).
  static void addTone(const Tone& t, double scale, double binHz, int bins, std::vector<float>& acc, std::vector<float>& tmp) {
    std::fill(tmp.begin(), tmp.begin() + bins, 0.f);
    for (int h = 1; h <= 60; ++h) {
      const double base = h * t.f0;
      if (base > 0.48 * binHz * 2 * (bins - 1)) break;
      for (int lay = 0; lay < 2; ++lay) {
        const double fh = base * (lay ? std::sqrt(1 + t.B * h * h) : 1.0), sg = std::max(kWidth * binHz, 0.004 * fh);
        const int b0 = std::max(0, static_cast<int>((fh - 4 * sg) / binHz)), b1 = std::min(bins - 1, static_cast<int>((fh + 4 * sg) / binHz) + 1);
        const double a = t.amp * scale / std::pow(h, 0.8);
        for (int b = b0; b <= b1; ++b) {
          const double d = (b * binHz - fh) / sg;
          const double v = a * std::exp(-0.5 * d * d);
          tmp[static_cast<size_t>(b)] = std::max(tmp[static_cast<size_t>(b)], static_cast<float>(v * v));  // power
        }
      }
    }
    for (int b = 0; b < bins; ++b) acc[static_cast<size_t>(b)] += tmp[static_cast<size_t>(b)];
  }
  // Share of a frame centred at c that lies in the tone's span.
  double activity(const Tone& t, double c) const {
    const double a = c - W / 2.0, b = c + W / 2.0;
    const double ov = std::min(b, static_cast<double>(t.t1)) - std::max(a, static_cast<double>(t.t0));
    return std::clamp(ov / (W / 2.0), 0.0, 1.0);
  }

  // The masked original of model note k (every channel) over [lo, hi), and the other tones sounding there.
  void stemOf(size_t k, int64_t lo, int64_t hi, std::vector<std::vector<float>>& out) const {
    const scribe::NoteEdit& n = model.notes[k];
    const double binHz = sr / W;
    Tone me;
    me.f0 = midiHz(n.orig, a4), me.t0 = n.t0, me.t1 = n.t1;
    me.B = std::clamp(4e-4 * std::exp2(-(n.orig - 36) / 24.0), 5e-5, 4e-4);
    std::vector<Tone> others;
    double ampMax = 0;
    me.amp = 0;
    for (const Note& a : an->notes) {
      if (a.end < lo || a.start > hi) continue;
      Tone t;
      t.f0 = midiHz(a.pitch, a4), t.t0 = a.start, t.t1 = a.end;
      t.amp = std::pow(10.0, std::clamp(static_cast<double>(a.levelDb), -100.0, 40.0) / 20.0);
      t.B = std::clamp(4e-4 * std::exp2(-(a.pitch - 36) / 24.0), 5e-5, 4e-4);
      ampMax = std::max(ampMax, t.amp);
      // the model note's own analysis note (same span, same pitch) gives its level, and is not counted twice
      if (std::llabs(a.start - n.t0) < hop && std::llabs(a.end - n.t1) < hop && std::fabs(a.pitch - n.orig) < 0.05) {
        me.amp = std::max(me.amp, t.amp);
        continue;
      }
      others.push_back(t);
    }
    if (me.amp <= 0) me.amp = ampMax > 0 ? ampMax : 1.0;
    const double floor = std::pow(0.02 * std::max(ampMax, me.amp), 2.0);  // (power)
    const int64_t len = hi - lo;
    out.assign(static_cast<size_t>(nch), std::vector<float>(static_cast<size_t>(len), 0.f));
    FftF fft;
    fft.setSize(W);
    std::vector<float> re(static_cast<size_t>(W)), im(static_cast<size_t>(W)), mask(static_cast<size_t>(W / 2 + 1));
    std::vector<float> mine(static_cast<size_t>(W / 2 + 1)), sum(static_cast<size_t>(W / 2 + 1)), tmp(static_cast<size_t>(W / 2 + 1));
    // frames so that every sample of [lo, hi) has its full overlap
    for (int64_t c = lo - W / 2; c < hi + W / 2; c += hop) {
      const double am = activity(me, static_cast<double>(c));
      if (am <= 0) continue;
      const int bins = W / 2 + 1;
      std::fill(mine.begin(), mine.end(), 0.f);
      addTone(me, am, binHz, bins, mine, tmp);
      std::fill(sum.begin(), sum.end(), static_cast<float>(floor));
      for (int b = 0; b < bins; ++b) sum[static_cast<size_t>(b)] += mine[static_cast<size_t>(b)];
      for (const Tone& t : others) {
        const double ao = activity(t, static_cast<double>(c));
        if (ao > 0) addTone(t, ao, binHz, bins, sum, tmp);
      }
      for (int b = 0; b < bins; ++b) mask[static_cast<size_t>(b)] = mine[static_cast<size_t>(b)] / sum[static_cast<size_t>(b)];
      const int64_t st = c - W / 2;
      for (int ch = 0; ch < nch; ++ch) {
        const float* x = (*audio)[static_cast<size_t>(ch)].data();
        for (int j = 0; j < W; ++j) {
          const int64_t q = st + j;
          re[static_cast<size_t>(j)] = q >= 0 && q < N ? x[q] * win[static_cast<size_t>(j)] : 0.f;
          im[static_cast<size_t>(j)] = 0.f;
        }
        fft.run(re.data(), im.data(), W, false);
        for (int b = 0; b < W; ++b) {
          const float m = mask[static_cast<size_t>(b <= W / 2 ? b : W - b)];
          re[static_cast<size_t>(b)] *= m, im[static_cast<size_t>(b)] *= m;
        }
        fft.run(re.data(), im.data(), W, true);
        // inverse unscaled: 1 / W; the windows' overlap (sin^2 at a quarter hop) sums to 2
        const float sc = 1.0f / (static_cast<float>(W) * 2.0f);
        for (int j = 0; j < W; ++j) {
          const int64_t q = st + j;
          if (q < lo || q >= hi) continue;
          out[static_cast<size_t>(ch)][static_cast<size_t>(q - lo)] += re[static_cast<size_t>(j)] * win[static_cast<size_t>(j)] * sc;
        }
      }
    }
  }

  // The note's span in the edit: its length once moved in time (K-470 K6; never under 10 ms).
  int64_t newLength(const scribe::NoteEdit& n) const {
    return std::max<int64_t>(static_cast<int64_t>(0.01 * sr), (n.t1 + n.o1) - (n.t0 + n.o0));
  }
  // The masked original (it starts at `lo`) transposed, its formants kept, at the note's level (silence for a deleted
  // note). K-470 K6, time moves: the stretch before the note keeps its length, the note itself takes its new length,
  // the tail after it keeps its length, all through one stretch (so the joins are continuous); the edit then starts
  // o0 samples away from `lo`.
  void editOf(size_t k, int64_t lo, const std::vector<std::vector<float>>& stem, std::vector<std::vector<float>>& out) const {
    const scribe::NoteEdit& n = model.notes[k];
    const int64_t len = stem.empty() ? 0 : static_cast<int64_t>(stem[0].size());
    const int64_t pre = gl::clampSafe<int64_t>(n.t0 - lo, 0, len), core = gl::clampSafe<int64_t>(n.t1 - n.t0, 0, len - pre), post = len - pre - core;
    const int64_t core2 = n.o0 == n.o1 ? core : newLength(n);
    const int64_t olen = pre + core2 + post;
    out.assign(static_cast<size_t>(nch), std::vector<float>(static_cast<size_t>(olen), 0.f));
    if (!n.on || len <= 0) return;
    const float g = std::pow(10.f, std::clamp(n.gainDb, -60.f, 12.f) / 20.f);
    const double ratio = std::clamp(std::exp2((n.pitch - n.orig) / 12.0), 0.25, 4.0);
    if (std::fabs(ratio - 1.0) < 1e-6 && n.formant == 0 && core2 == core) {  // level or a move without a stretch
      for (int ch = 0; ch < nch; ++ch)
        for (int64_t i = 0; i < len; ++i) out[static_cast<size_t>(ch)][static_cast<size_t>(i)] = stem[static_cast<size_t>(ch)][static_cast<size_t>(i)] * g;
      return;
    }
    Spectral e(kSeed);
    e.presetDefault(nch, static_cast<float>(sr));
    e.setTransposeFactor(static_cast<float>(ratio));
    e.setFormantFactor(static_cast<float>(std::clamp(std::exp2(n.formant / 12.0), 0.5, 2.0)), true);
    e.setFormantBase(static_cast<float>(midiHz(n.orig, a4)));
    const int lat = e.inputLatency() + e.outputLatency();
    std::vector<std::vector<float>> in(static_cast<size_t>(nch), std::vector<float>(static_cast<size_t>(len + lat), 0.f));
    std::vector<std::vector<float>> o(static_cast<size_t>(nch), std::vector<float>(static_cast<size_t>(olen + lat), 0.f));
    for (int ch = 0; ch < nch; ++ch) std::copy(stem[static_cast<size_t>(ch)].begin(), stem[static_cast<size_t>(ch)].end(), in[static_cast<size_t>(ch)].begin());
    // (in, out) lengths per piece: before the note, the note, after it, and the stretch's latency flushed
    const int64_t pieces[4][2] = {{pre, pre}, {core, core2}, {post, post}, {lat, lat}};
    int64_t ip = 0, op = 0;
    for (const auto& pc : pieces) {
      if (pc[0] <= 0 && pc[1] <= 0) continue;
      e.process(Offset{&in, ip}, static_cast<int>(pc[0]), Offset{&o, op}, static_cast<int>(pc[1]));
      ip += pc[0], op += pc[1];
    }
    for (int ch = 0; ch < nch; ++ch)
      for (int64_t i = 0; i < olen; ++i) out[static_cast<size_t>(ch)][static_cast<size_t>(i)] = o[static_cast<size_t>(ch)][static_cast<size_t>(i + lat)] * g;
  }
  void region(size_t k, int64_t& lo, int64_t& hi) const {
    const scribe::NoteEdit& n = model.notes[k];
    lo = std::max<int64_t>(0, n.t0 - W);
    hi = std::min<int64_t>(N, n.t1 + W);
  }
};

PolyRenderer::PolyRenderer() : d_(std::make_unique<Impl>()) {}
PolyRenderer::~PolyRenderer() = default;

bool PolyRenderer::prepare(std::shared_ptr<const std::vector<std::vector<float>>> audio, double sampleRate, std::shared_ptr<const MelodicAnalysis> analysis) {
  Impl& d = *d_;
  if (!audio || audio->empty() || !analysis || !(sampleRate > 0)) return false;
  const size_t n = (*audio)[0].size();
  for (const auto& c : *audio)
    if (c.size() != n) return false;
  d.audio = std::move(audio);
  d.an = std::move(analysis);
  d.sr = sampleRate;
  d.a4 = d.an->settings.a4 > 0 ? d.an->settings.a4 : 440.0;
  d.nch = static_cast<int>(d.audio->size());
  d.N = static_cast<int64_t>(n);
  d.W = 1 << std::clamp(static_cast<int>(std::lround(std::log2(4096.0 * sampleRate / 48000.0))), 10, 13);
  d.hop = d.W / 4;
  d.win.resize(static_cast<size_t>(d.W));
  for (int j = 0; j < d.W; ++j) d.win[static_cast<size_t>(j)] = static_cast<float>(std::sin(kPi * (j + 0.5) / d.W));
  d.take = *d.audio;
  d.model = scribe::Model{};
  d.lastR = 0;
  return true;
}

void PolyRenderer::setModel(const scribe::Model& m) {
  d_->model = m;
  d_->model.src.frames = d_->N;
}

bool PolyRenderer::render(const std::function<void(float)>& progress, const std::atomic<bool>* cancel) {
  Impl& d = *d_;
  d.lastR = 0;
  if (!d.audio) return false;
  d.take = *d.audio;
  std::vector<size_t> todo;
  for (size_t i = 0; i < d.model.notes.size(); ++i)
    if (edited(d.model.notes[i]) && d.model.notes[i].t1 > d.model.notes[i].t0) todo.push_back(i);
  // in batches, so a long take with many edits never holds every note's buffers at once
  constexpr size_t kBatch = 16;
  std::atomic<int> done{0};
  for (size_t b0 = 0; b0 < todo.size(); b0 += kBatch) {
    const size_t b1 = std::min(todo.size(), b0 + kBatch);
    std::vector<NoteOut> outs(b1 - b0);
    const std::function<void(int, int)> one = [&](int t, int slot) {
      const size_t k = todo[b0 + static_cast<size_t>(t)];
      int64_t lo, hi;
      d.region(k, lo, hi);
      NoteOut& o = outs[static_cast<size_t>(t)];
      o.at = lo;
      o.editAt = lo + d.model.notes[k].o0;
      d.stemOf(k, lo, hi, o.stem);
      d.editOf(k, lo, o.stem, o.edit);
      const int c = done.fetch_add(1, std::memory_order_relaxed) + 1;
      if (progress && slot == 0) progress(static_cast<float>(c) / static_cast<float>(todo.size()));
    };
    if (!ScribePool::get().run(static_cast<int>(b1 - b0), one, cancel)) {
      d.take = *d.audio;
      return false;
    }
    for (const NoteOut& o : outs)
      for (int ch = 0; ch < d.nch; ++ch) {
        auto& t = d.take[static_cast<size_t>(ch)];
        const auto& s = o.stem[static_cast<size_t>(ch)];
        const auto& e = o.edit[static_cast<size_t>(ch)];
        for (size_t i = 0; i < s.size(); ++i) t[static_cast<size_t>(o.at) + i] -= s[i];
        for (size_t i = 0; i < e.size(); ++i) {  // (a note moved past either end of the take is cut there)
          const int64_t q = o.editAt + static_cast<int64_t>(i);
          if (q >= 0 && q < d.N) t[static_cast<size_t>(q)] += e[i];
        }
      }
    d.lastR += static_cast<int>(b1 - b0);
  }
  if (progress) progress(1.f);
  return true;
}

const std::vector<std::vector<float>>& PolyRenderer::take() const { return d_->take; }
int64_t PolyRenderer::length() const { return d_->N; }
int PolyRenderer::channels() const { return d_->nch; }
int PolyRenderer::lastRendered() const { return d_->lastR; }
size_t PolyRenderer::memoryBytes() const {
  size_t b = d_->win.capacity() * sizeof(float);
  for (const auto& c : d_->take) b += c.capacity() * sizeof(float);
  return b;
}
std::vector<float> PolyRenderer::noteStem(size_t note, int ch) const {
  const Impl& d = *d_;
  if (!d.audio || note >= d.model.notes.size() || ch < 0 || ch >= d.nch) return {};
  int64_t lo, hi;
  d.region(note, lo, hi);
  std::vector<std::vector<float>> s;
  d.stemOf(note, lo, hi, s);
  std::vector<float> full(static_cast<size_t>(d.N), 0.f);
  std::copy(s[static_cast<size_t>(ch)].begin(), s[static_cast<size_t>(ch)].end(), full.begin() + lo);
  return full;
}

}  // namespace gl::pitch
