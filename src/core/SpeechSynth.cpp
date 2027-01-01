// Gridline - K-487 phase 3: see SpeechSynth.h.
#include "SpeechSynth.h"
#include "SpeechSynthInside.h"

namespace gl::speech::synth {

namespace {

using namespace inside;

// The pitch's own line: from the front end's melody.
void melody(const std::vector<Segment>& seg, const Voice& v, Track& t) {
  const bool flat = v.style == Style::Sing || v.robot >= 0.5f;
  const double depth = flat ? 0 : static_cast<double>(v.intonation) / 0.6;
  for (const Segment& s : seg)
    if (s.p) {
      const double glide = std::min(0.012, (s.t1 - s.t0) / 3);
      t.put(s.t0 + glide, s.from * depth + s.semis), t.put(s.t1 - glide, s.to * depth + s.semis);
    }
}

std::vector<double> raw(const Lines& from, const Voice& v, double sr, size_t count, const Character& c = {}) {
  Lines l = from;
  std::vector<double> out(count, 0.0);
  const double age = v.age;
  // (the voice's settings, moved by the lines over time; an old voice lets breath through and is a little hoarse)
  const auto sizeAt = [&](double t) { return gl::clampSafe(v.formant * c.size.at(t, 1), 0.5, 2.0); };
  const auto breathAt = [&](double t) { return std::clamp(v.breath + c.breath.at(t, 0) + 0.14 * age * (1 - v.breath), 0.0, 1.0); };
  const auto roughAt = [&](double t) { return std::clamp(v.rough + c.rough.at(t, 0) + 0.2 * age * (1 - v.rough), 0.0, 1.0); };
  const size_t block = std::max<size_t>(1, static_cast<size_t>(sr / 1000));
  Throat throat(v, sr, breathAt(0));
  for (size_t i = 0; i < count; i += block) {
    const double t = static_cast<double>(i) / sr;
    Frame f = frameAt(l, t);
    f.semis = l.pitch.read(t), f.size = sizeAt(t), f.rough = roughAt(t), f.breathy = breathAt(t);
    throat.run(f, out.data() + i, std::min(block, count - i));
  }
  return out;
}

// The level a listener hears: what is below 100 Hz counts little, what is above 1.5 kHz a bit more; silence does not count.
double loudness(const std::vector<double>& x, double sr) {
  double hp = 0, lp = 0;
  const double kh = 1 - std::exp(-2 * kPi * 90 / sr), kl = 1 - std::exp(-2 * kPi * 1500 / sr);
  const size_t win = static_cast<size_t>(sr * 0.05);
  std::vector<double> e;
  double sum = 0;
  size_t n = 0;
  for (double s : x) {
    hp += (s - hp) * kh;
    const double y = s - hp;
    lp += (y - lp) * kl;
    const double z = y + 0.55 * (y - lp);
    sum += z * z;
    if (++n == win) e.push_back(sum / static_cast<double>(n)), sum = 0, n = 0;
  }
  double top = 0, all = 0;
  for (double a : e) top = std::max(top, a);
  size_t m = 0;
  for (double a : e)
    if (a > top * 0.03) all += a, ++m;
  return m ? std::sqrt(all / static_cast<double>(m)) : 0;
}

// What this voice has to be multiplied by: the same few vowels, always, brought to one level.
double voiceGain(const Voice& v, double sr) {
  std::vector<Segment> s;
  double t = 0.03;
  for (const char* n : {"AA", "IY", "EH", "UW", "AH", "ER", "OW", "AE"}) {
    Segment x;
    x.p = &phones().at(n), x.t0 = t, x.t1 = t + 0.1, x.stress = 1;
    s.push_back(x);
    t += 0.1;
  }
  Voice plain = v;
  plain.speed = 1, plain.style = Style::Sing;
  Lines l = lines(s, plain);
  melody(s, plain, l.pitch);
  const double got = loudness(raw(l, plain, sr, static_cast<size_t>((t + 0.02) * sr)), sr);
  return got > 1e-9 ? 0.23 / got : 0;
}

uint32_t hashText(const front::Utterance& u) {
  uint32_t h = 2166136261u;
  for (const auto& w : u.words)
    for (char c : w.text) h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
  return h;
}

// Down to the asked rate, without what would fold back.
std::vector<float> down(const std::vector<double>& x, size_t k, size_t count) {
  std::vector<float> out(count, 0.0f);
  if (k == 1) {
    for (size_t i = 0; i < count && i < x.size(); ++i) out[i] = static_cast<float>(x[i]);
    return out;
  }
  const int half = static_cast<int>(24 * k);
  std::vector<double> h(static_cast<size_t>(2 * half + 1));
  double sum = 0;
  for (int i = -half; i <= half; ++i) {
    const double c = 0.92 / static_cast<double>(k), w = 0.42 + 0.5 * std::cos(kPi * i / half) + 0.08 * std::cos(2 * kPi * i / half);
    h[static_cast<size_t>(i + half)] = (i ? std::sin(kPi * c * i) / (kPi * i) : c) * w;
    sum += h[static_cast<size_t>(i + half)];
  }
  for (double& a : h) a /= sum;
  const std::ptrdiff_t size = static_cast<std::ptrdiff_t>(x.size());
  for (size_t i = 0; i < count; ++i) {
    const std::ptrdiff_t mid = static_cast<std::ptrdiff_t>(i * k);
    double y = 0;
    for (std::ptrdiff_t j = std::max<std::ptrdiff_t>(0, mid - half); j < std::min(size, mid + half + 1); ++j) y += x[static_cast<size_t>(j)] * h[static_cast<size_t>(j - mid + half)];
    out[i] = static_cast<float>(y);
  }
  return out;
}

// No sample above the peak: where one would be, the level bows before it and comes back after it, without a corner.
void limit(std::vector<float>& x, double sr) {
  const size_t w = std::max<size_t>(1, static_cast<size_t>(sr * 0.004)), n = x.size();
  std::vector<double> need(n, 1.0);
  bool any = false;
  for (size_t i = 0; i < n; ++i)
    if (const double a = std::fabs(static_cast<double>(x[i])); a > kPeak) any = true, need[i] = kPeak / a;
  if (!any) return;
  std::vector<double> low(n, 1.0);
  for (size_t i = 0; i < n; ++i)
    if (need[i] < 1)
      for (size_t j = i > w ? i - w : 0; j < std::min(n, i + w + 1); ++j) low[j] = std::min(low[j], need[i]);
  std::vector<double> sum(n + 1, 0.0);
  for (size_t i = 0; i < n; ++i) sum[i + 1] = sum[i] + low[i];
  for (size_t i = 0; i < n; ++i) {
    const size_t a = i > w ? i - w : 0, b = std::min(n, i + w + 1);
    x[i] = static_cast<float>(static_cast<double>(x[i]) * std::min(need[i], (sum[b] - sum[a]) / static_cast<double>(b - a)));
  }
}

}  // namespace

double Curve::at(double t, double empty) const {
  if (points.empty()) return empty;
  if (!(t > points.front().t)) return points.front().v;
  const auto b = std::upper_bound(points.begin(), points.end(), t, [](double x, const Point& p) { return x < p.t; });
  if (b == points.end()) return points.back().v;
  const Point& a = *(b - 1);
  const double span = b->t - a.t;
  return span > 0 ? a.v + (static_cast<double>(b->v) - a.v) * (t - a.t) / span : b->v;
}

Rendered render(const front::Utterance& u, const Voice& voiceIn, int sampleRate, double maxSeconds, const Character& c) {
  Rendered res;
  res.wordStarts.assign(u.words.size(), 0);
  if (sampleRate < kMinRate || sampleRate > kMaxRate || !(maxSeconds > 0) || u.words.empty()) return res;
  maxSeconds = std::min(maxSeconds, kMaxSeconds);
  const Voice v = sanitized(voiceIn);
  std::mt19937 rng(hashText(u));
  // The sounds in time.
  std::vector<Segment> seg;
  std::vector<double> starts;
  const double speed = v.speed;
  double t = 0.012;
  for (size_t k = 0; k < u.words.size() && t < maxSeconds; ++k) {
    const front::Said& w = u.words[k];
    double semis = w.semis;
    if (v.style == Style::Random) semis += static_cast<double>(rng() % 13) * 0.5 - 3.0;
    starts.push_back(t);
    for (size_t i = 0; i < w.sounds.size(); ++i) {
      const front::Sound& s = w.sounds[i];
      const auto it = phones().find(s.name == "AH" && s.stress == 0 ? "ax" : s.name);
      if (it == phones().end()) continue;
      Segment x;
      x.p = &it->second, x.stress = s.stress, x.first = s.syllable, x.light = w.weak, x.semis = semis, x.from = s.from, x.to = s.to;
      const Segment* before = seg.empty() ? nullptr : &seg.back();
      double len = s.seconds;
      // "water": between vowels, before a light one, T and D are one tap
      const bool tap = (s.name == "T" || s.name == "D") && i > 0 && i + 1 < w.sounds.size() && front::isVowel(w.sounds[i - 1].name) && front::isVowel(w.sounds[i + 1].name) && w.sounds[i + 1].stress == 0;
      if (tap) x.flap = true, len = std::min(len, 0.032);
      x.afterS = i > 0 && w.sounds[i - 1].name == "S" && before && before->p;
      x.t0 = t, x.t1 = t += len / speed;
      seg.push_back(x);
    }
    if (w.pause > 0 && k + 1 < u.words.size()) {
      Segment x;
      x.t0 = t, x.t1 = t += w.pause / speed;
      seg.push_back(x);
    }
  }
  const double sr = sampleRate;
  const double seconds = std::min(maxSeconds, t + 0.03);
  const size_t count = static_cast<size_t>(seconds * sr);
  Segment tail;
  tail.t0 = t, tail.t1 = t + 0.03;
  seg.push_back(tail);
  Lines l = lines(seg, v);
  melody(seg, v, l.pitch);
  // Inside, at 88.2 kHz or more: what the pulse and the robot's ring make above hearing does not fold back.
  const size_t k = std::max<size_t>(1, static_cast<size_t>(std::ceil(88200.0 / sr)));
  const double inner = sr * static_cast<double>(k);
  std::vector<double> x = raw(l, v, inner, count * k, c);
  const double gain = voiceGain(v, inner);
  for (double& s : x) s *= gain;
  res.samples = down(x, k, count);
  // The first and last moments fade, also where the length ran out.
  const size_t fade = std::min(count / 2, static_cast<size_t>(sr * 0.008));
  for (size_t i = 0; i < fade; ++i) {
    const float g = static_cast<float>(0.5 - 0.5 * std::cos(kPi * static_cast<double>(i) / static_cast<double>(fade)));
    res.samples[i] *= g, res.samples[count - 1 - i] *= g;
  }
  limit(res.samples, sr);
  for (size_t i = 0; i < res.wordStarts.size(); ++i)
    res.wordStarts[i] = i == 0 ? 0 : i < starts.size() ? std::min<int64_t>(static_cast<int64_t>(starts[i] * sr), static_cast<int64_t>(count)) : static_cast<int64_t>(count);
  return res;
}

}  // namespace gl::speech::synth
