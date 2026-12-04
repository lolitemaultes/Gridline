// Gridline — K-102: reading chords from notes and audio (see ChordRead.h).
#include "ChordRead.h"
#include <algorithm>
#include <cmath>
#include <string>
#include "Harmony.h"
#include "NoteTools.h"
#include "../engine/pitch/Yin.h"

namespace gl::harmony {

namespace {

// The vocabulary: chord shapes on C (intervals above the root) and a small prior (simpler shapes first).
struct Shape {
  const char* symbol;  // on C, for the spelling
  int iv[6];
  int n;
  double prior;
};
const Shape kShapes[] = {
    {"C", {0, 4, 7}, 3, 0.10},          {"Cm", {0, 3, 7}, 3, 0.10},         {"Cdim", {0, 3, 6}, 3, 0.0},
    {"Caug", {0, 4, 8}, 3, -0.05},      {"Csus2", {0, 2, 7}, 3, -0.06},     {"Csus4", {0, 5, 7}, 3, -0.04},
    {"C7", {0, 4, 7, 10}, 4, 0.0},      {"Cmaj7", {0, 4, 7, 11}, 4, 0.0},   {"Cm7", {0, 3, 7, 10}, 4, 0.0},
    {"Cm7b5", {0, 3, 6, 10}, 4, 0.0},   {"Cdim7", {0, 3, 6, 9}, 4, -0.02},  {"C6", {0, 4, 7, 9}, 4, -0.03},
    {"Cm6", {0, 3, 7, 9}, 4, -0.03},    {"CmMaj7", {0, 3, 7, 11}, 4, -0.05}, {"C7sus4", {0, 5, 7, 10}, 4, -0.04},
    {"Cadd9", {0, 2, 4, 7}, 4, -0.04},  {"C9", {0, 2, 4, 7, 10}, 5, -0.03}, {"Cmaj9", {0, 2, 4, 7, 11}, 5, -0.03},
    {"Cm9", {0, 2, 3, 7, 10}, 5, -0.03}, {"C5", {0, 7}, 2, -0.25},
};
constexpr int kShapeCount = static_cast<int>(sizeof(kShapes) / sizeof(kShapes[0]));

struct Cand {
  double score = -1e9;
  int root = 0, shape = 0, bass = -1;
};

double scoreOf(const std::array<double, 12>& w, int root, const Shape& sh, int bassPc, const ReadOptions& o, int* slash) {
  constexpr double kPresent = 0.18;
  bool in[12] = {};
  double sc = sh.prior;
  for (int k = 0; k < sh.n; ++k) {
    const int pc = (root + sh.iv[k]) % 12;
    in[pc] = true;
    const double v = w[static_cast<size_t>(pc)];
    if (v >= kPresent) sc += 2.0 * v;
    else sc -= (sh.iv[k] == 7 ? 0.8 : 2.0) * (1.0 - v);  // a missing fifth costs less (often left out)
  }
  for (int pc = 0; pc < 12; ++pc)
    if (!in[pc]) sc -= 1.0 * w[static_cast<size_t>(pc)];
  sc -= 0.15 * std::max(0, sh.n - 3);
  *slash = -1;
  if (bassPc >= 0) {
    if (bassPc == root) sc += 1.0;
    else if (in[bassPc]) {
      sc += o.slashBass ? 0.35 : 0.0;
      if (o.slashBass) *slash = bassPc;
    } else {
      sc -= 0.5;
    }
  }
  if (o.keyRoot >= 0) {
    bool diatonic = true;
    for (int k = 0; k < sh.n; ++k) diatonic = diatonic && tools::inScale(root + sh.iv[k], o.keyRoot, o.keyScale);
    if (diatonic) sc += 0.08;
  }
  return sc;
}

ChordSpell spellFor(int root, int shape, int bass, const ReadOptions& o) {
  ChordSpell s;
  parse(kShapes[shape].symbol, s);
  s.root = root;
  s.bass = bass;
  s.flat = o.keyRoot >= 0 ? keyUsesFlats(o.keyRoot, o.keyScale) : (root == 3 || root == 8 || root == 10);  // Eb, Ab, Bb read flat
  return normalized(s);
}

Tick windowOf(const ReadOptions& o) { return o.window > 0 ? o.window : std::max(1, o.ppq); }
Tick minLenOf(const ReadOptions& o) { return o.minLength > 0 ? o.minLength : std::max(1, o.ppq); }

// Window readings in time order -> merged readings. Windows join the segment before them while their
// notes outside the segment's chord stay a small share (a broken chord, a passing note); the segment's
// profile is the sum of its windows' and is read again as a whole, so tones heard one at a time make
// the full chord (an arpeggiated maj7) and a short passing note weighs little.
struct Win {
  Tick start = 0, end = 0;
  bool any = false;
  Profile p{};
  int bass = -1;
};

struct Segment {
  Tick start = 0, end = 0;
  Profile p{};
  std::array<double, 12> bassVote{};
  ChordReading r;
};

int bassOf(const Segment& g) {
  int best = -1;
  double bv = 0;
  for (size_t k = 0; k < 12; ++k)
    if (g.bassVote[k] > bv) bv = g.bassVote[k], best = static_cast<int>(k);
  return best;
}

// The share of a window's weight outside a chord (a bass outside the chord counts half the window).
double outsideShare(const Win& w, const ChordSpell& s) {
  const auto in = pitchClasses(s);
  double tot = 0, out = 0;
  for (size_t k = 0; k < 12; ++k) {
    tot += w.p[k];
    if (!in[k]) out += w.p[k];
  }
  if (w.bass >= 0 && !in[static_cast<size_t>(w.bass)]) out += 0.5 * tot;
  return tot > 0 ? out / tot : 1.0;
}

bool readSegment(Segment& g, const ReadOptions& o, bool guess) {
  std::vector<ChordSpell> alts;
  float score = 0;
  if (!matchProfile(g.p, bassOf(g), o, g.r.spell, &score, &alts)) return false;
  g.r.start = g.start;
  g.r.length = g.end - g.start;
  g.r.score = score;
  g.r.alternatives = alts;
  g.r.guess = guess || score < 0.6f;
  return true;
}

std::vector<ChordReading> merge(const std::vector<Win>& wins, const ReadOptions& o, bool guess) {
  std::vector<ChordReading> out;
  Segment g;
  bool open = false;
  auto flush = [&] {
    if (open && readSegment(g, o, guess)) out.push_back(g.r);
    open = false;
  };
  for (const Win& w : wins) {
    if (!w.any) {
      flush();
      continue;
    }
    // a new bass whose window reads as another chord on its own starts a new chord, even when its
    // tones fit the one before (C after Fmaj7)
    bool newBass = false;
    if (open && w.bass >= 0 && bassOf(g) >= 0 && w.bass != bassOf(g)) {
      ChordSpell alone;
      newBass = matchProfile(w.p, w.bass, o, alone) && format(alone) != format(g.r.spell);
    }
    if (open && g.end == w.start && !newBass && outsideShare(w, g.r.spell) < 0.3) {
      for (size_t k = 0; k < 12; ++k) g.p[k] += w.p[k];
      if (w.bass >= 0) g.bassVote[static_cast<size_t>(w.bass)] += static_cast<double>(w.end - w.start);
      g.end = w.end;
      readSegment(g, o, guess);
      continue;
    }
    flush();
    g = Segment{};
    g.start = w.start;
    g.end = w.end;
    g.p = w.p;
    if (w.bass >= 0) g.bassVote[static_cast<size_t>(w.bass)] += static_cast<double>(w.end - w.start);
    open = readSegment(g, o, guess);
  }
  flush();
  // Short readings join a neighbour (the one before when it touches, else the one after).
  const Tick minLen = minLenOf(o);
  for (size_t i = 0; i < out.size();) {
    if (out[i].length >= minLen || out.size() == 1) {
      ++i;
      continue;
    }
    if (i > 0 && out[i - 1].start + out[i - 1].length == out[i].start) {
      out[i - 1].length += out[i].length;
      out.erase(out.begin() + static_cast<long>(i));
    } else if (i + 1 < out.size() && out[i].start + out[i].length == out[i + 1].start) {
      out[i + 1].length += out[i + 1].start - out[i].start;
      out[i + 1].start = out[i].start;
      out.erase(out.begin() + static_cast<long>(i));
    } else {
      ++i;
    }
  }
  // Equal neighbours after the joins.
  for (size_t i = 1; i < out.size();) {
    if (out[i - 1].start + out[i - 1].length == out[i].start && format(out[i - 1].spell) == format(out[i].spell)) {
      out[i - 1].length += out[i].length;
      out.erase(out.begin() + static_cast<long>(i));
    } else {
      ++i;
    }
  }
  return out;
}

}  // namespace

bool matchProfile(const Profile& p, int bassPc, const ReadOptions& o, ChordSpell& out, float* score, std::vector<ChordSpell>* alts) {
  double mx = 0, upper = 0;  // the loudest pitch class, and the loudest above the bass
  for (size_t i = 0; i < 12; ++i) {
    mx = std::max(mx, p[i]);
    if (static_cast<int>(i) != bassPc) upper = std::max(upper, p[i]);
  }
  if (!(mx > 0)) return false;
  // a held bass note would make the upper tones look faint: they are measured against each other
  const double norm = upper > 0 ? upper : mx;
  std::array<double, 12> w{};
  for (size_t i = 0; i < 12; ++i) w[i] = std::clamp(p[i] / norm, 0.0, 1.0);
  std::vector<Cand> cands;
  cands.reserve(12 * kShapeCount);
  for (int root = 0; root < 12; ++root)
    for (int sh = 0; sh < kShapeCount; ++sh) {
      Cand c;
      c.root = root;
      c.shape = sh;
      c.score = scoreOf(w, root, kShapes[sh], bassPc, o, &c.bass);
      cands.push_back(c);
    }
  std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.score > b.score; });
  out = spellFor(cands[0].root, cands[0].shape, cands[0].bass, o);
  if (score) *score = static_cast<float>(cands[0].score / 4.0);
  if (alts) {
    alts->clear();
    const std::string best = format(out);
    for (size_t i = 1; i < cands.size() && alts->size() < 3; ++i) {
      const ChordSpell s = spellFor(cands[i].root, cands[i].shape, cands[i].bass, o);
      const std::string t = format(s);
      if (t == best) continue;
      bool dup = false;
      for (const ChordSpell& a : *alts) dup = dup || format(a) == t;
      if (!dup) alts->push_back(s);
    }
  }
  return true;
}

std::vector<ChordReading> readNotes(const std::vector<ReadNote>& notes, Tick from, Tick to, const ReadOptions& o) {
  std::vector<Win> wins;
  const Tick W = windowOf(o);
  if (to <= from) return {};
  for (Tick t = from; t < to; t += W) {
    Win w;
    w.start = t;
    w.end = std::min(to, t + W);
    int lowest = 1000;
    for (const ReadNote& n : notes) {
      const Tick a = std::max(w.start, n.start), b = std::min(w.end, n.start + n.length);
      if (b <= a || n.pitch < 0 || n.pitch > 127) continue;
      const double share = static_cast<double>(b - a) / static_cast<double>(w.end - w.start);
      const double vel = std::clamp(n.velocity, 1, 127) / 127.0;
      w.p[static_cast<size_t>(n.pitch % 12)] += share * (0.4 + 0.6 * vel);
      if (share >= 0.25 && n.pitch < lowest) lowest = n.pitch;
      w.any = true;
    }
    if (lowest < 1000) {
      w.bass = lowest % 12;
      w.p[static_cast<size_t>(w.bass)] += 0.25;  // the bass note weighs a little more (it carries the root)
    }
    wins.push_back(w);
  }
  return merge(wins, o, false);
}

Chroma chromaOf(const float* mono, int64_t n, double sampleRate, const std::function<void(float)>& progress) {
  Chroma c;
  c.sampleRate = sampleRate;
  constexpr int N = 8192;
  c.hop = N / 4;
  if (!mono || n <= 0 || sampleRate <= 0) return c;
  pitch::Fft fft;
  fft.setSize(N);
  std::vector<double> win(N), re(N), im(N);
  for (int i = 0; i < N; ++i) win[static_cast<size_t>(i)] = 0.5 - 0.5 * std::cos(2.0 * pitch::kPi * i / (N - 1));
  const int64_t frames = n / c.hop + 1;
  const int kLo = std::max(1, static_cast<int>(std::floor(60.0 * N / sampleRate)));
  const int kHi = std::min(N / 2 - 1, static_cast<int>(std::ceil(2100.0 * N / sampleRate)));
  std::vector<std::vector<float>> mags(static_cast<size_t>(frames));
  // pass 1: spectra and the tuning (magnitude-weighted circular mean of the peaks' offsets from the grid)
  double tc = 0, ts = 0;
  for (int64_t f = 0; f < frames; ++f) {
    const int64_t c0 = f * c.hop - N / 2;
    for (int i = 0; i < N; ++i) {
      const int64_t k = c0 + i;
      re[static_cast<size_t>(i)] = k >= 0 && k < n ? static_cast<double>(mono[k]) * win[static_cast<size_t>(i)] : 0.0;
      im[static_cast<size_t>(i)] = 0.0;
    }
    fft.run(re.data(), im.data(), false);
    std::vector<float>& m = mags[static_cast<size_t>(f)];
    m.assign(static_cast<size_t>(kHi + 2), 0.0f);
    float peak = 0;
    for (int k = kLo; k <= kHi + 1; ++k) {
      m[static_cast<size_t>(k)] = static_cast<float>(std::hypot(re[static_cast<size_t>(k)], im[static_cast<size_t>(k)]));
      peak = std::max(peak, m[static_cast<size_t>(k)]);
    }
    for (int k = kLo + 1; k < kHi; ++k) {
      const float v = m[static_cast<size_t>(k)];
      if (v < 0.2f * peak || v < m[static_cast<size_t>(k - 1)] || v < m[static_cast<size_t>(k + 1)]) continue;
      // parabolic peak position
      const double a = m[static_cast<size_t>(k - 1)], b = v, cc = m[static_cast<size_t>(k + 1)];
      const double den = a - 2 * b + cc;
      const double d = den != 0 ? 0.5 * (a - cc) / den : 0.0;
      const double fr = (k + d) * sampleRate / N;
      const double midi = 69.0 + 12.0 * std::log2(fr / 440.0);
      const double off = midi - std::round(midi);
      tc += b * std::cos(2 * pitch::kPi * off);
      ts += b * std::sin(2 * pitch::kPi * off);
    }
    if (progress && (f & 31) == 0) progress(0.5f * static_cast<float>(f) / static_cast<float>(frames));
  }
  c.tuning = (tc != 0 || ts != 0) ? std::atan2(ts, tc) / (2 * pitch::kPi) : 0.0;
  // pass 2: fold the bins onto pitch classes (a bin counts for the semitone it is nearest to, less
  // the further it sits from the semitone's centre)
  c.frames.assign(static_cast<size_t>(frames), {});
  c.bass.assign(static_cast<size_t>(frames), {});
  for (int64_t f = 0; f < frames; ++f) {
    const std::vector<float>& m = mags[static_cast<size_t>(f)];
    auto& ch = c.frames[static_cast<size_t>(f)];
    auto& bs = c.bass[static_cast<size_t>(f)];
    for (int k = kLo; k <= kHi; ++k) {
      const double fr = k * sampleRate / N;
      const double midi = 69.0 + 12.0 * std::log2(fr / 440.0) - c.tuning;
      const double nearest = std::round(midi);
      const double d = std::fabs(midi - nearest);
      const double g = std::max(0.0, 1.0 - 2.0 * d);
      if (g <= 0) continue;
      const int pc = ((static_cast<int>(nearest) % 12) + 12) % 12;
      const float v = static_cast<float>(m[static_cast<size_t>(k)] * g * g);
      ch[static_cast<size_t>(pc)] += v;
      if (fr < 260.0) bs[static_cast<size_t>(pc)] += v;
    }
    if (progress && (f & 31) == 0) progress(0.5f + 0.5f * static_cast<float>(f) / static_cast<float>(frames));
  }
  return c;
}

std::vector<ChordReading> readChroma(const Chroma& c, const std::function<double(double sample)>& tickOfSample, Tick from, Tick to,
                                     const ReadOptions& o) {
  if (to <= from || c.frames.empty() || !tickOfSample) return {};
  const Tick W = windowOf(o);
  std::vector<Win> wins;
  for (Tick t = from; t < to; t += W) {
    Win w;
    w.start = t;
    w.end = std::min(to, t + W);
    wins.push_back(w);
  }
  std::vector<std::array<double, 12>> bass(wins.size());
  std::vector<int> count(wins.size(), 0);
  for (size_t f = 0; f < c.frames.size(); ++f) {
    const double tk = tickOfSample(static_cast<double>(f) * c.hop);
    if (tk < static_cast<double>(from) || tk >= static_cast<double>(to)) continue;
    const size_t wi = static_cast<size_t>((static_cast<Tick>(tk) - from) / W);
    if (wi >= wins.size()) continue;
    // skip the frames at a window's edges (a chord change smears across them)
    const double into = tk - static_cast<double>(wins[wi].start), span = static_cast<double>(wins[wi].end - wins[wi].start);
    if (span > 0 && (into < 0.08 * span || into > 0.92 * span) && count[wi] > 0) continue;
    for (size_t k = 0; k < 12; ++k) {
      wins[wi].p[k] += c.frames[f][k];
      bass[wi][k] += c.bass[f][k];
    }
    ++count[wi];
  }
  // the loudest window sets the floor below which a window is silence
  double loud = 0;
  for (const Win& w : wins) {
    double sum = 0;
    for (double v : w.p) sum += v;
    loud = std::max(loud, sum);
  }
  for (size_t i = 0; i < wins.size(); ++i) {
    double sum = 0, bsum = 0, bmax = 0;
    int bpc = -1;
    for (size_t k = 0; k < 12; ++k) {
      sum += wins[i].p[k];
      bsum += bass[i][k];
      if (bass[i][k] > bmax) bmax = bass[i][k], bpc = static_cast<int>(k);
    }
    wins[i].any = count[i] > 0 && sum > 0.02 * loud;
    wins[i].bass = bsum > 0 && bmax > 0.35 * bsum ? bpc : -1;
  }
  return merge(wins, o, true);
}

}  // namespace gl::harmony
