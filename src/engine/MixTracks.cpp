// Gridline — Mix check's track measurement. See MixTracks.h.
#include "MixTracks.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include "MixCheck.h"
#include "pitch/Yin.h"

namespace gl::mixcheck {

namespace {

constexpr int kWindow = 4096, kHop = kWindow / 2, kHopsPerStep = 2;
constexpr float kFloor = 1e-7f;  // (-140 dB: a step with less in every sample is silence)

// BS.1770's two filters as one gain per frequency (power).
double kWeight(double hz, double sr) {
  const double pi = 3.14159265358979323846, w = 2 * pi * std::min(hz, sr * 0.49) / sr;
  const auto power = [&](double b0, double b1, double b2, double a1, double a2) {
    const auto mag = [&](double x0, double x1, double x2) {
      const double re = x0 + x1 * std::cos(w) + x2 * std::cos(2 * w), im = x1 * std::sin(w) + x2 * std::sin(2 * w);
      return re * re + im * im;
    };
    return mag(b0, b1, b2) / mag(1, a1, a2);
  };
  const double K = std::tan(pi * 1681.974450955533 / sr), Q = 0.7071752369554196, V = std::pow(10.0, 3.999843853973347 / 20), Vb = std::pow(V, 0.4996667741545416);
  const double a0 = 1 + K / Q + K * K;
  const double shelf = power((V + Vb * K / Q + K * K) / a0, 2 * (K * K - V) / a0, (V - Vb * K / Q + K * K) / a0, 2 * (K * K - 1) / a0, (1 - K / Q + K * K) / a0);
  const double H = std::tan(pi * 38.13547087602444 / sr), Qh = 0.5003270373238773, h0 = 1 + H / Qh + H * H;
  return shelf * power(1, -2, 1, 2 * (H * H - 1) / h0, (1 - H / Qh + H * H) / h0);
}

}  // namespace

int bandOf(double hz) {
  int b = 0;
  while (b + 1 < kBands && hz >= kBandFrom[static_cast<size_t>(b) + 1]) ++b;
  return b;
}

int TrackLevels::steps() const {
  size_t n = 0;
  for (const auto& t : tracks) n = std::max(n, t.size());
  return static_cast<int>(n);
}

struct TrackMeter::State {
  struct Track {
    ObjectId id = kNoId;
    int what = 0;      // 0 its output, 1 what entered it, 2 its sound before the fader
    int64_t skip = 0;  // frames of its latency still to leave out
    bool started = false;
    std::vector<float> L, R;  // the last window; `fill` frames of it are in
    int fill = kHop;
    int quiet = kWindow;      // silent frames in a row at its end
    int hops = 0;
    std::vector<Step> steps;
  };
  int rate;
  std::vector<Track> tracks;
  std::map<std::pair<ObjectId, int>, size_t> index;
  pitch::FftF fft;
  std::vector<float> window, re, im, weight;
  std::vector<int> band;

  explicit State(int sr) : rate(sr), window(kWindow), re(kWindow), im(kWindow), weight(kWindow / 2 + 1), band(kWindow / 2 + 1) {
    fft.setSize(kWindow);
    // Hann, scaled so that a bin's |X|^2 adds up to the mean square of the hop.
    double sum = 0;
    for (int i = 0; i < kWindow; ++i) {
      window[static_cast<size_t>(i)] = static_cast<float>(0.5 - 0.5 * std::cos(2 * 3.14159265358979323846 * i / kWindow));
      sum += static_cast<double>(window[static_cast<size_t>(i)]) * window[static_cast<size_t>(i)];
    }
    const float scale = static_cast<float>(1.0 / std::sqrt(sum * kWindow));
    for (float& w : window) w *= scale;
    for (int k = 0; k <= kWindow / 2; ++k) {
      const double hz = static_cast<double>(k) * sr / kWindow;
      band[static_cast<size_t>(k)] = bandOf(hz);
      weight[static_cast<size_t>(k)] = static_cast<float>(kWeight(hz, sr));
    }
  }

  void hop(Track& t) {
    if (t.hops % kHopsPerStep == 0) t.steps.emplace_back();
    ++t.hops;
    if (t.quiet < kWindow) {
      for (size_t i = 0; i < kWindow; ++i) re[i] = t.L[i] * window[i], im[i] = t.R[i] * window[i];
      fft.run(re.data(), im.data(), kWindow, false);
      Step& s = t.steps.back();
      constexpr float part = 1.0f / kHopsPerStep;
      for (int k = 0; k <= kWindow / 2; ++k) {
        // Left was the real part and right the imaginary one: the two spectra come apart by symmetry.
        const size_t i = static_cast<size_t>(k), j = static_cast<size_t>((kWindow - k) & (kWindow - 1));
        const float lr = 0.5f * (re[i] + re[j]), li = 0.5f * (im[i] - im[j]), rr = 0.5f * (im[i] + im[j]), ri = 0.5f * (re[j] - re[i]);
        const float both = (k == 0 || k == kWindow / 2 ? 1.0f : 2.0f) * part;
        const float l = both * (lr * lr + li * li), r = both * (rr * rr + ri * ri), m = l + r + 2 * both * (lr * rr + li * ri);
        s.bands[static_cast<size_t>(band[i])] += l + r;
        s.left += weight[i] * l, s.right += weight[i] * r, s.mono += weight[i] * 0.5f * m;
        if (band[i] < kLowBands) s.lowMono += 0.5f * m;
      }
    }
    std::copy(t.L.begin() + kHop, t.L.end(), t.L.begin());
    std::copy(t.R.begin() + kHop, t.R.end(), t.R.begin());
    t.fill = kHop;
  }

  void hear(ObjectId track, int what, const float* fromL, const float* fromR, int frames, int latency) {
    const auto [at, fresh] = index.emplace(std::make_pair(track, what), tracks.size());
    if (fresh) {
      Track t;
      t.id = track, t.what = what;
      t.skip = latency;
      t.L.assign(kWindow, 0.0f), t.R.assign(kWindow, 0.0f);
      tracks.push_back(std::move(t));
    }
    Track& t = tracks[at->second];
    int i = static_cast<int>(std::min<int64_t>(t.skip, frames));
    t.skip -= i;
    while (i < frames) {
      const int n = std::min(frames - i, kWindow - t.fill);
      float* L = t.L.data() + t.fill;
      float* R = t.R.data() + t.fill;
      if (fromL) {
        for (int k = 0; k < n; ++k) {
          const float l = fromL[i + k], r = fromR[i + k];
          const bool sound = std::isfinite(l) && std::isfinite(r) && (std::fabs(l) > kFloor || std::fabs(r) > kFloor);
          L[k] = sound ? l : 0.0f, R[k] = sound ? r : 0.0f;
          t.quiet = sound ? 0 : std::min(kWindow, t.quiet + 1);
        }
      } else {
        std::fill(L, L + n, 0.0f), std::fill(R, R + n, 0.0f);
        t.quiet = std::min(kWindow, t.quiet + n);
      }
      t.fill += n, i += n;
      if (t.fill == kWindow) hop(t);
    }
  }
};

TrackMeter::TrackMeter(int sampleRate) : s_(std::make_unique<State>(sampleRate)) {}
TrackMeter::~TrackMeter() = default;

void TrackMeter::hear(const TrackOut& out) {
  s_->hear(out.track, 0, out.L, out.R, out.frames, out.latency);
  if (out.inL) s_->hear(out.track, 1, out.inL, out.inR, out.frames, out.inLatency);
  if (out.preL) s_->hear(out.track, 2, out.preL, out.preR, out.frames, out.latency);
}

TrackLevels TrackMeter::take() {
  TrackLevels r;
  r.seconds = static_cast<double>(kHop * kHopsPerStep) / s_->rate;
  std::map<ObjectId, size_t> at;
  for (const State::Track& t : s_->tracks)
    if (t.what == 0) at.emplace(t.id, r.ids.size()), r.ids.push_back(t.id);
  r.tracks.resize(r.ids.size()), r.in.resize(r.ids.size()), r.pre.resize(r.ids.size());
  for (State::Track& t : s_->tracks) (t.what == 0 ? r.tracks : t.what == 1 ? r.in : r.pre)[at[t.id]] = std::move(t.steps);
  s_->tracks.clear(), s_->index.clear();
  return r;
}

std::vector<Share> shares(const Song& song, const TrackLevels& levels, const Song* original) {
  std::vector<Share> out;
  const size_t n = song.mixer.size();
  if (n == 0) return out;
  const size_t steps = static_cast<size_t>(levels.steps());
  using Steps = std::vector<Step>;
  static const Steps none;
  std::vector<const Steps*> level(n, &none), entered(n, &none), before(n, &none);
  for (size_t i = 0; i < n; ++i)
    for (size_t k = 0; k < levels.ids.size(); ++k)
      if (levels.ids[k] == song.mixer[i].id) {
        level[i] = &levels.tracks[k];
        if (k < levels.in.size()) entered[i] = &levels.in[k];
        if (k < levels.pre.size()) before[i] = &levels.pre[k];
      }
  const auto stepOf = [](const Steps* v, size_t s) -> const Step& {
    static const Step silent;
    return s < v->size() ? (*v)[s] : silent;
  };
  struct Way {
    size_t to;
    float gain;  // of the energy
    bool pre;    // taken before the fader
  };
  std::vector<std::vector<Way>> to(n);
  std::vector<uint8_t> own(n, 0), back(n, 0);
  const auto plays = [&](ObjectId id) {
    if (const int m = song.mixerIndex(id); m >= 0) own[static_cast<size_t>(m)] = 1;
  };
  for (const Channel& c : song.channels) {
    plays(c.mixerTrack);
    for (ObjectId a : c.auxOuts) plays(a);
  }
  for (size_t i = 0; i < n; ++i)
    if (song.mixer[i].hasInput() || levels.frozen.count(song.mixer[i].id)) own[i] = 1;
  for (size_t i = 1; i < n; ++i) {
    const int was = original ? original->mixerIndex(song.mixer[i].id) : -1;
    back[i] = isReverbReturn(was >= 0 ? original->mixer[static_cast<size_t>(was)] : song.mixer[i]);
    for (const Send& s : song.mixer[i].sends)
      if (const int d = song.mixerIndex(s.to); !s.sidechain && s.level > 0 && d >= 0 && static_cast<size_t>(d) != i)
        to[i].push_back({static_cast<size_t>(d), s.level * s.level, s.preFader && !before[i]->empty()});
  }
  const std::set<ObjectId> elsewhere = effectSends(song);
  constexpr float kLeast = 1e-14f, kRest = 0.1f;  // (less than kRest of what enters is only how sounds add up)
  // What a group does to each band: its output against everything that entered it, and how much of that was its own.
  struct Does {
    Spectrum post{}, pre{}, own{};
  };
  std::vector<std::vector<Does>> does(n);
  for (size_t g = 1; g < n; ++g) {
    std::vector<size_t> from;
    for (size_t i = 1; i < n; ++i)
      if (std::any_of(to[i].begin(), to[i].end(), [&](const Way& w) { return w.to == g; })) from.push_back(i);
    if (from.empty() || back[g]) continue;
    does[g].resize(steps);
    const bool measured = !entered[g]->empty(), more = own[g] || !elsewhere.empty();
    for (size_t s = 0; s < steps; ++s) {
      Spectrum in{};
      for (size_t i : from)
        for (const Way& w : to[i])
          if (w.to == g)
            for (size_t b = 0; b < kBands; ++b) in[b] += w.gain * stepOf(w.pre ? before[i] : level[i], s).bands[b];
      Does& d = does[g][s];
      for (size_t b = 0; b < kBands; ++b) {
        const float all = stepOf(entered[g], s).bands[b], rest = more && measured && all - in[b] > kRest * all ? all - in[b] : 0.0f, sum = in[b] + rest;
        if (sum > kLeast) {
          d.post[b] = std::min(16.0f, stepOf(level[g], s).bands[b] / sum);
          d.pre[b] = std::min(16.0f, stepOf(before[g], s).bands[b] / sum);
          d.own[b] = rest / sum;
        }
        if (!measured && own[g]) d.own[b] = 1.0f;
      }
    }
  }
  // From a track's output (and its sound before the fader) to the Master's input, for one step (never through a
  // reverb: its return is a share).
  std::vector<uint8_t> on(n, 0);
  const std::function<void(size_t, size_t, const Spectrum&, const Spectrum&, Spectrum&)> follow = [&](size_t i, size_t s, const Spectrum& post, const Spectrum& pre, Spectrum& sum) {
    if (on[i]) return;
    on[i] = 1;
    for (const Way& w : to[i]) {
      const Spectrum& gain = w.pre ? pre : post;
      if (w.to == 0) {
        for (size_t b = 0; b < kBands; ++b) sum[b] += gain[b] * w.gain;
      } else if (!back[w.to] && !does[w.to].empty()) {
        const Does& d = does[w.to][s];
        Spectrum nextPost, nextPre;
        for (size_t b = 0; b < kBands; ++b) nextPost[b] = gain[b] * w.gain * d.post[b], nextPre[b] = gain[b] * w.gain * d.pre[b];
        follow(w.to, s, nextPost, nextPre, sum);
      }
    }
    on[i] = 0;
  };
  Spectrum one;
  one.fill(1.0f);
  for (size_t i = 1; i < n; ++i) {
    const bool mixed = !own[i] && !back[i];
    if ((mixed && (elsewhere.empty() || does[i].empty())) || (level[i]->empty() && before[i]->empty())) continue;
    Share sh;
    sh.track = song.mixer[i].id;
    sh.reverb = back[i] != 0;
    sh.partly = mixed || elsewhere.count(sh.track) > 0;
    sh.steps.resize(steps);
    bool any = false;
    for (size_t s = 0; s < steps; ++s)
      for (const bool pre : {false, true}) {
        const Step& x = stepOf(pre ? before[i] : level[i], s);
        if (std::all_of(x.bands.begin(), x.bands.end(), [](float e) { return e <= 0; })) continue;
        Spectrum sum{};
        follow(i, s, pre ? Spectrum{} : one, pre ? one : Spectrum{}, sum);
        Step& y = sh.steps[s];
        float all = 0, kept = 0, low = 0, lowKept = 0;
        for (size_t b = 0; b < kBands; ++b) {
          const float e = x.bands[b] * sum[b] * (does[i].empty() ? 1.0f : does[i][s].own[b]);
          y.bands[b] += e, all += x.bands[b], kept += e;
          if (b < kLowBands) low += x.bands[b], lowKept += e;
        }
        const float k = all > 0 ? kept / all : 0;
        y.left += x.left * k, y.right += x.right * k, y.mono += x.mono * k;
        y.lowMono += low > 0 ? x.lowMono * lowKept / low : 0;
        any = any || kept > 0;
      }
    if (any || !mixed) out.push_back(std::move(sh));
  }
  if (!entered[0]->empty() && (own[0] || !elsewhere.empty())) {
    Share sh;
    sh.track = own[0] ? song.mixer[0].id : kNoId;
    sh.partly = true;
    sh.steps.resize(steps);
    bool any = false;
    for (size_t s = 0; s < steps; ++s) {
      const Step& x = stepOf(entered[0], s);
      Step known;
      for (const Share& a : out) {
        const Step& y = a.steps[s];
        for (size_t b = 0; b < kBands; ++b) known.bands[b] += y.bands[b];
        known.left += y.left, known.right += y.right, known.mono += y.mono, known.lowMono += y.lowMono;
      }
      const auto rest = [&](float all, float part) { return all - part > kRest * all ? all - part : 0.0f; };
      Step& y = sh.steps[s];
      float low = 0;
      for (size_t b = 0; b < kBands; ++b) {
        y.bands[b] = rest(x.bands[b], known.bands[b]), any = any || y.bands[b] > 0;
        if (b < kLowBands) low += y.bands[b];
      }
      y.left = rest(x.left, known.left), y.right = rest(x.right, known.right);
      y.mono = std::min(y.left + y.right, rest(x.mono, known.mono));
      y.lowMono = std::min(low, rest(x.lowMono, known.lowMono));
    }
    if (any) out.push_back(std::move(sh));
  }
  return out;
}

namespace {

double toDb(double e) { return 10 * std::log10(std::max(1e-16, e)); }

// About how well the ear hears each band at a normal level (dB).
const std::array<double, kBands>& earDb() {
  static const std::array<double, kBands> ear = [] {
    constexpr double hz[] = {10, 20, 40, 80, 160, 400, 1000, 2500, 4000, 8000, 12000, 18000}, dbs[] = {-60, -45, -28, -16, -8, -2, 0, 3, 3, -2, -6, -20};
    std::array<double, kBands> e{};
    for (size_t b = 0; b < kBands; ++b) {
      const double c = std::max(10.0, (kBandFrom[b] + (b + 1 < kBands ? kBandFrom[b + 1] : 20000)) / 2);
      size_t k = 1;
      while (k + 1 < std::size(hz) && hz[k] < c) ++k;
      e[b] = dbs[k - 1] + (dbs[k] - dbs[k - 1]) * std::clamp(std::log(c / hz[k - 1]) / std::log(hz[k] / hz[k - 1]), 0.0, 1.0);
    }
    return e;
  }();
  return ear;
}

// What sound in band `from` puts into band `to` for the ear: less with every band, quickly downwards.
float spill(size_t from, size_t to) {
  static const auto table = [] {
    std::array<std::array<float, kBands>, kBands> t{};
    for (size_t f = 0; f < kBands; ++f)
      for (size_t b = 0; b < kBands; ++b) t[f][b] = static_cast<float>(std::pow(10.0, -(b >= f ? 10.0 * static_cast<double>(b - f) : 25.0 * static_cast<double>(f - b)) / 10));
    return t;
  }();
  return table[from][to];
}

}  // namespace

std::vector<Spectrum> together(const std::vector<Share>& all) {
  std::vector<Spectrum> sum;
  for (const Share& a : all) {
    if (sum.size() < a.steps.size()) sum.resize(a.steps.size(), Spectrum{});
    for (size_t s = 0; s < a.steps.size(); ++s)
      for (size_t b = 0; b < kBands; ++b) sum[s][b] += a.steps[s].bands[b];
  }
  return sum;
}

std::vector<ObjectId> leading(const std::vector<Share>& all, const std::function<double(const Share&)>& of) {
  std::vector<std::pair<double, ObjectId>> parts;
  double sum = 0;
  for (const Share& a : all)
    if (const double v = of(a); v > 0) {
      sum += v;
      if (!a.reverb && a.track != kNoId) parts.push_back({v, a.track});
    }
  std::stable_sort(parts.begin(), parts.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  std::vector<ObjectId> out;
  for (const auto& [v, id] : parts)
    if (out.size() < 3 && v >= 0.2 * sum) out.push_back(id);
  return out;
}

Heard heard(const std::vector<Share>& all, const std::vector<Spectrum>& sum, size_t which, double seconds, double coverDb) {
  Heard h;
  const std::vector<Step>& own = all[which].steps;
  const auto& ear = earDb();
  std::vector<double> level(own.size(), -200.0), sounding;
  for (size_t s = 0; s < own.size(); ++s) {
    double e = 0;
    for (size_t b = 0; b < kBands; ++b) e += own[s].bands[b] * std::pow(10.0, ear[b] / 10);
    if (e > 1e-10) level[s] = toDb(e), sounding.push_back(level[s]);
  }
  if (sounding.empty()) return h;
  const size_t top = sounding.size() * 95 / 100;
  std::nth_element(sounding.begin(), sounding.begin() + static_cast<std::ptrdiff_t>(top), sounding.end());
  const double least = std::max(-90.0, sounding[top] - kPlaysDb);
  size_t plays = 0, covered = 0;
  std::vector<double> cover(all.size(), 0.0);
  for (size_t s = 0; s < own.size(); ++s) {
    if (level[s] <= least) continue;
    ++plays;
    Spectrum rest{};
    for (size_t b = 0; b < kBands; ++b) rest[b] = std::max(0.0f, sum[s][b] - own[s].bands[b]);
    double strongest = -200, best = -200;
    for (size_t b = 0; b < kBands; ++b) strongest = std::max(strongest, toDb(own[s].bands[b]) + ear[b]);
    size_t clearest = 0;
    for (size_t b = 0; b < kBands; ++b) {
      if (toDb(own[s].bands[b]) + ear[b] <= strongest - 15) continue;
      double over = 0;
      for (size_t f = 0; f < kBands; ++f) over += rest[f] * spill(f, b);
      if (const double d = toDb(own[s].bands[b]) - toDb(over); d > best) best = d, clearest = b;
    }
    if (best >= coverDb) continue;
    ++covered;
    double parts = 0;
    std::vector<double> part(all.size(), 0.0);
    for (size_t i = 0; i < all.size(); ++i)
      if (i != which && s < all[i].steps.size())
        for (size_t f = 0; f < kBands; ++f) part[i] += all[i].steps[s].bands[f] * spill(f, clearest);
    for (double p : part) parts += p;
    if (parts > 0)
      for (size_t i = 0; i < all.size(); ++i) cover[i] += part[i] / parts;
  }
  h.plays = static_cast<double>(plays) * seconds;
  h.covered = plays ? static_cast<double>(covered) / static_cast<double>(plays) : 0;
  std::vector<size_t> order;
  for (size_t i = 0; i < all.size(); ++i)
    if (!all[i].reverb && all[i].track != kNoId && cover[i] > 0.15 * static_cast<double>(covered)) order.push_back(i);
  std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return cover[a] > cover[b]; });
  for (size_t i = 0; i < order.size() && i < 3; ++i) h.by.push_back(all[order[i]].track);
  return h;
}

}  // namespace gl::mixcheck
