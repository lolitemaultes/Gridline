// Gridline — K-478: the library's facts about a sound. See SoundFacts.h.
#include "SoundFacts.h"
#include <algorithm>
#include <cmath>
#include <numeric>
#include "../engine/Loudness.h"
#include "../engine/pitch/Yin.h"
#include "ClampSafe.h"

namespace gl::sound {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kMaxSeconds = 30.0;  // like K-218: the first 30 s say enough

// ---- thresholds of the type rules (tuned on tests/packs/k478_corpus.h; see the test for accuracy)
constexpr double kPitchedSalience = 0.6;   // NSDF clarity above which a sound counts as pitched
constexpr double kLeadSalience = 0.8;      // a melodic loop this clear is one voice (a lead)
constexpr double kPadAttackMs = 80;        // slower attacks than this, held: a pad
constexpr double kPercussiveAttackMs = 15; // drums start faster than this
constexpr double kKickMaxDecay = 0.45;     // s to -20 dB: longer low hits are 808s
constexpr double k808MinDecay = 0.55;
constexpr double kLowHz = 90;              // below: kick / 808 / bass territory
constexpr double kHighHz = 330;            // above: perc / tonal
constexpr double kTomDrop = 1.08;          // a tom's pitch falls at least this much from its strike
constexpr double kRiserOctaves = 1.2;      // a riser's brightness climbs at least this far
constexpr int kClapBursts = 3;             // a clap is several bursts in its first 60 ms
constexpr double kChromaLoHz = 100;        // below, a 2048-point frame cannot tell neighbouring notes apart
constexpr double kToneLoHz = 30, kToneHiHz = 12000;  // the brightness scale's ends (a kick's centroid .. a hat's)
constexpr double kBassMaxHz = 180;         // pitched sounds below this, not bright: bass
constexpr double kPitchClassShare = 0.45;  // a pitch class counts when it has this share of the strongest's weight
constexpr double kTopThreeShare = 0.2;     // the three strongest count down to this share
constexpr double kVoiceWobbleCents = 12;   // a voice's pitch moves this much between frames (vibrato)
constexpr double k808MaxAttackMs = 40;     // low, pitched, decaying and this quick to start: a kick or an 808
constexpr double kDrumFlatness = 0.03;     // loops: noise this flat over 100 Hz..10 kHz ...
constexpr double kDrumTopShare = 0.003;    // ... and this much energy above 6.5 kHz: cymbals and hats
constexpr double kShortMaxSeconds = 0.2;   // a sound K-218 leaves unnamed and shorter than this ...
constexpr float kShortMinPeakDb = -60;     // ... and louder than this gets a kind from its brightness ...
constexpr float kShortConf = 0.4f;         // ... this unsure (a kind word in its name wins)

double median(std::vector<double> v) {
  if (v.empty()) return 0;
  const size_t m = v.size() / 2;
  std::nth_element(v.begin(), v.begin() + static_cast<long>(m), v.end());
  return v[m];
}

// Averages blocks of samples down to about `target` Hz.
std::vector<float> reduceTo(const std::vector<float>& in, double rate, double target, double& outRate) {
  const int f = std::max(1, static_cast<int>(std::lround(rate / target)));
  outRate = rate / f;
  const size_t n = in.size() / static_cast<size_t>(f);
  std::vector<float> out(n);
  for (size_t i = 0; i < n; ++i) {
    float s = 0;
    for (int k = 0; k < f; ++k) s += in[i * static_cast<size_t>(f) + static_cast<size_t>(k)];
    out[i] = s / static_cast<float>(f);
  }
  return out;
}

// Amplitude envelope: RMS of `win` samples every `hop`.
std::vector<double> envelope(const std::vector<float>& x, size_t hop, size_t win) {
  std::vector<double> e;
  if (hop == 0 || win == 0) return e;
  for (size_t p = 0; p + win <= x.size(); p += hop) {
    double s = 0;
    for (size_t i = p; i < p + win; ++i) s += static_cast<double>(x[i]) * x[i];
    e.push_back(std::sqrt(s / static_cast<double>(win)));
  }
  return e;
}

struct PitchFrame {
  double t = 0, f0 = 0, clarity = 0;
};

// McLeod & Wyvill's normalised square difference function (NSDF), by FFT autocorrelation, on frames of
// `x` (rate `r`): pitch and clarity per frame, for the loud frames between a and b (samples).
std::vector<PitchFrame> pitchTrack(const std::vector<float>& x, double r, size_t a, size_t b, size_t maxFrames, double fmin, double fmax) {
  std::vector<PitchFrame> out;
  constexpr int W = 1024, N = 2048;
  const size_t tauMax = std::min<size_t>(W - 64, static_cast<size_t>(r / fmin));
  const size_t tauMin = std::max<size_t>(2, static_cast<size_t>(r / fmax));
  b = std::min(b, x.size());
  if (b < a + W) return out;
  const size_t span = b - a - W;
  const size_t hop = std::max<size_t>(256, span / std::max<size_t>(1, maxFrames));
  static thread_local pitch::FftF fft;
  fft.setSize(N);
  std::vector<float> re(N), im(N);
  std::vector<double> nsdf(tauMax + 2), cum(W + 1);
  double loudest = 0;
  for (size_t p = a; p + W <= b; p += hop) {
    double s = 0;
    for (size_t i = p; i < p + W; ++i) s += static_cast<double>(x[i]) * x[i];
    loudest = std::max(loudest, s);
  }
  if (loudest <= 1e-12) return out;
  for (size_t p = a; p + W <= b; p += hop) {
    double s = 0;
    for (size_t i = p; i < p + W; ++i) s += static_cast<double>(x[i]) * x[i];
    if (s < 0.05 * loudest) continue;
    std::fill(re.begin(), re.end(), 0.0f);
    std::fill(im.begin(), im.end(), 0.0f);
    for (int i = 0; i < W; ++i) re[static_cast<size_t>(i)] = x[p + static_cast<size_t>(i)];
    fft.run(re.data(), im.data(), N, false);
    for (int k = 0; k < N; ++k) {
      re[static_cast<size_t>(k)] = re[static_cast<size_t>(k)] * re[static_cast<size_t>(k)] + im[static_cast<size_t>(k)] * im[static_cast<size_t>(k)];
      im[static_cast<size_t>(k)] = 0;
    }
    fft.run(re.data(), im.data(), N, true);  // autocorrelation (unscaled)
    cum[0] = 0;
    for (int i = 0; i < W; ++i) cum[static_cast<size_t>(i) + 1] = cum[static_cast<size_t>(i)] + static_cast<double>(x[p + static_cast<size_t>(i)]) * x[p + static_cast<size_t>(i)];
    const double r0 = re[0];
    for (size_t tau = 0; tau <= tauMax + 1; ++tau) {
      // m(tau) = sum of x_j^2 + x_{j+tau}^2 over the overlap
      const double m = (cum[W - tau] - cum[0]) + (cum[W] - cum[tau]);
      const double rt = static_cast<double>(re[tau]) / (r0 > 0 ? r0 : 1) * cum[W];  // rescaled to sample units
      nsdf[tau] = m > 1e-12 ? 2.0 * rt / m : 0.0;
    }
    // Key maxima: the highest point between each positive-going and the next negative-going zero crossing.
    size_t t = 1;
    while (t <= tauMax && nsdf[t] > 0) ++t;  // past the first lobe
    double highest = 0;
    std::vector<std::pair<size_t, double>> keys;
    while (t <= tauMax) {
      while (t <= tauMax && nsdf[t] <= 0) ++t;
      size_t best = 0;
      double bv = 0;
      while (t <= tauMax && nsdf[t] > 0) {
        if (nsdf[t] > bv) bv = nsdf[t], best = t;
        ++t;
      }
      if (best >= tauMin) {
        keys.push_back({best, bv});
        highest = std::max(highest, bv);
      }
    }
    PitchFrame pf;
    pf.t = static_cast<double>(p) / r;
    for (const auto& [tau, v] : keys)
      if (v >= 0.9 * highest) {
        const double y0 = nsdf[tau - 1], y1 = nsdf[tau], y2 = nsdf[tau + 1];
        const double den = y0 - 2 * y1 + y2;
        const double off = std::fabs(den) > 1e-12 ? std::clamp(0.5 * (y0 - y2) / den, -0.5, 0.5) : 0.0;
        pf.f0 = r / (static_cast<double>(tau) + off);
        pf.clarity = std::clamp(v, 0.0, 1.0);
        break;
      }
    out.push_back(pf);
  }
  return out;
}

// Spectral picture of the loud part of a sound.
struct Spectrum {
  double centroidHz = 0, spreadOct = 0, flatness = 0, lowShare = 0;
  double voices = 0;  // median count of strong pitch classes per frame: about 1 for one voice, 3 for a chord
  std::array<double, 13> bands{};  // energy share per band
  std::array<double, 12> chroma{};
  std::vector<std::pair<double, double>> logCentroid;  // (seconds, log2 Hz) per loud frame
};
// 13 band centres, about two-thirds of an octave apart from 50 Hz to 13 kHz.
constexpr std::array<double, 13> kBandCentres = {50, 80, 125, 200, 315, 500, 800, 1250, 2000, 3150, 5000, 8000, 13000};
const std::array<double, 13> kLogCentres = [] {
  std::array<double, 13> l{};
  for (size_t i = 0; i < l.size(); ++i) l[i] = std::log2(kBandCentres[i]);
  return l;
}();

Spectrum spectrumOf(const std::vector<float>& x, double rate, size_t n) {
  Spectrum s;
  constexpr int N = 2048;
  n = std::min(n, x.size());
  if (n < static_cast<size_t>(N)) return s;
  static thread_local pitch::FftF fft;
  fft.setSize(N);
  std::vector<float> re(N), im(N), hann(N);
  for (int i = 0; i < N; ++i) hann[static_cast<size_t>(i)] = static_cast<float>(0.5 - 0.5 * std::cos(2 * kPi * i / (N - 1)));
  const size_t hop = std::max<size_t>(N / 2, (n - N) / 256 + 1);
  // First pass: frame energies, to keep the loud frames only.
  std::vector<double> fe;
  for (size_t p = 0; p + N <= n; p += hop) {
    double e = 0;
    for (size_t i = p; i < p + N; ++i) e += static_cast<double>(x[i]) * x[i];
    fe.push_back(e);
  }
  const double emax = fe.empty() ? 0 : *std::max_element(fe.begin(), fe.end());
  if (emax <= 1e-12) return s;
  const double binHz = rate / N;
  double wsum = 0, cAcc = 0, spAcc = 0, flAcc = 0, lowAcc = 0, total = 0;
  std::vector<double> P(N / 2), voiceCounts;
  std::vector<std::pair<double, double>> peaks;  // (Hz, amplitude) of one frame
  size_t fi = 0;
  for (size_t p = 0; p + N <= n; p += hop, ++fi) {
    if (fe[fi] < 1e-3 * emax) continue;
    for (int i = 0; i < N; ++i) re[static_cast<size_t>(i)] = x[p + static_cast<size_t>(i)] * hann[static_cast<size_t>(i)], im[static_cast<size_t>(i)] = 0;
    fft.run(re.data(), im.data(), N, false);
    double sumP = 0, sumFP = 0;
    for (int k = 1; k < N / 2; ++k) {
      const double pk = static_cast<double>(re[static_cast<size_t>(k)]) * re[static_cast<size_t>(k)] + static_cast<double>(im[static_cast<size_t>(k)]) * im[static_cast<size_t>(k)];
      P[static_cast<size_t>(k)] = pk;
      sumP += pk;
      sumFP += pk * k * binHz;
    }
    if (sumP <= 0) continue;
    const double c = sumFP / sumP;
    double sp = 0, logSum = 0, linSum = 0;
    int flatBins = 0;
    for (int k = 1; k < N / 2; ++k) {
      const double f = k * binHz, pk = P[static_cast<size_t>(k)];
      sp += pk * std::pow(std::log2(f / c), 2);
      if (f >= 100 && f <= 10000) logSum += std::log(pk + 1e-20), linSum += pk, ++flatBins;
      if (f < 120) lowAcc += pk;
      // Triangular bands: a bin's energy is shared between the two nearest band centres (in octaves),
      // so a partial gliding across a band edge moves smoothly from one band to the next.
      if (f >= kBandCentres.front() && f <= kBandCentres.back()) {
        const double lf = std::log2(f);
        size_t b = 0;
        while (b + 2 < kBandCentres.size() && lf >= kLogCentres[b + 1]) ++b;
        const double frac = std::clamp((lf - kLogCentres[b]) / (kLogCentres[b + 1] - kLogCentres[b]), 0.0, 1.0);
        s.bands[b] += pk * (1 - frac);
        s.bands[b + 1] += pk * frac;
      } else {
        s.bands[f < kBandCentres.front() ? 0 : s.bands.size() - 1] += pk;
      }
    }
    // Chroma from the spectral peaks (interpolated), so a peak's skirt does not leak into the
    // neighbouring pitch classes.
    double pmax = 0;
    std::array<double, 12> frameChroma{};
    for (int k = 1; k < N / 2; ++k) pmax = std::max(pmax, P[static_cast<size_t>(k)]);
    peaks.clear();
    for (int k = 2; k + 1 < N / 2; ++k) {
      const double y0 = P[static_cast<size_t>(k - 1)], y1 = P[static_cast<size_t>(k)], y2 = P[static_cast<size_t>(k + 1)];
      if (!(y1 > y0 && y1 >= y2) || y1 < 1e-4 * pmax) continue;
      const double a = std::log(y0 + 1e-30), b = std::log(y1 + 1e-30), c2 = std::log(y2 + 1e-30);
      const double den = a - 2 * b + c2;
      const double off = std::fabs(den) > 1e-12 ? std::clamp(0.5 * (a - c2) / den, -0.5, 0.5) : 0.0;
      peaks.push_back({(k + off) * binHz, std::sqrt(y1)});
    }
    for (const auto& [f, amp] : peaks) {
      if (f < kChromaLoHz || f > 4200) continue;
      const double midi = 69 + 12 * std::log2(f / 440.0);
      const int pc = ((static_cast<int>(std::lround(midi)) % 12) + 12) % 12;
      s.chroma[static_cast<size_t>(pc)] += amp;
      frameChroma[static_cast<size_t>(pc)] += amp;
    }
    {
      const double fm = *std::max_element(frameChroma.begin(), frameChroma.end());
      int strong = 0;
      for (double v : frameChroma) strong += fm > 0 && v >= 0.5 * fm;
      voiceCounts.push_back(strong);
    }
    total += sumP;
    const double w = fe[fi];
    wsum += w;
    cAcc += w * std::log2(c);
    spAcc += w * std::sqrt(sp / sumP);
    if (flatBins > 0 && linSum > 0) flAcc += w * std::exp(logSum / flatBins) / (linSum / flatBins);
    s.logCentroid.push_back({static_cast<double>(p + N / 2) / rate, std::log2(c)});
  }
  if (wsum <= 0 || total <= 0) return s;
  s.centroidHz = std::exp2(cAcc / wsum);
  s.spreadOct = spAcc / wsum;
  s.flatness = flAcc / wsum;
  s.lowShare = lowAcc / total;
  s.voices = median(voiceCounts);
  for (double& b : s.bands) b /= total;
  return s;
}

// Onsets (energy rises of 6 dB or more within 12 dB of the loudest, 80 ms apart) on a 10 ms envelope.
int onsetCount(const std::vector<double>& env10) {
  if (env10.size() < 3) return 0;
  const double mx = *std::max_element(env10.begin(), env10.end());
  if (mx <= 0) return 0;
  int c = 0;
  long last = -1000;
  for (size_t k = 1; k + 1 < env10.size(); ++k) {
    const double rise = 20 * std::log10((env10[k] + 1e-9) / (env10[k - 1] + 1e-9));
    if (rise >= 3.0 && env10[k + 1] >= 0.25 * mx && static_cast<long>(k) - last >= 8) ++c, last = static_cast<long>(k);
  }
  return c;
}

// Bursts in the first 60 ms after the start (1 ms envelope): peaks separated by dips of 4 dB or more.
int burstsAtStart(const std::vector<double>& env1, size_t start) {
  if (start >= env1.size()) return 0;
  const size_t end = std::min(env1.size(), start + 60);
  double mx = 0;
  for (size_t k = start; k < end; ++k) mx = std::max(mx, env1[k]);
  if (mx <= 0) return 0;
  int bursts = 0;
  double dip = 0, peak = 0;
  bool rising = true;
  for (size_t k = start; k < end; ++k) {
    const double v = env1[k];
    if (rising) {
      if (v > peak) peak = v;
      else if (v < 0.63 * peak && peak >= 0.3 * mx) {
        ++bursts;
        rising = false;
        dip = v;
      }
    } else {
      dip = std::min(dip, v);
      if (v > dip / 0.63 && v >= 0.3 * mx) rising = true, peak = v;
    }
  }
  if (rising && peak >= 0.3 * mx) ++bursts;
  return bursts;
}

double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }
int8_t q8(double v01to11) { return static_cast<int8_t>(std::lround(std::clamp(v01to11, -1.0, 1.0) * 127.0)); }
double lin(double v, double lo, double hi) { return 2.0 * (clampSafe(v, lo, hi) - lo) / (hi - lo) - 1.0; }

}  // namespace

const char* shotName(Shot s) {
  switch (s) {
    case Shot::OneShot: return "oneshot";
    case Shot::Loop: return "loop";
    case Shot::Long: return "long";
    case Shot::Unknown: break;
  }
  return "";
}

bool shotFromName(const std::string& s, Shot& out) {
  if (s == "oneshot" || s == "one-shot" || s == "one" || s == "shot") return out = Shot::OneShot, true;
  if (s == "loop" || s == "loops") return out = Shot::Loop, true;
  if (s == "long") return out = Shot::Long, true;
  return false;
}

const std::vector<std::string>& knownKinds() {
  static const auto& k = *new std::vector<std::string>{"kick", "808", "snare", "clap", "hat", "cymbal", "tom", "perc", "bass",
                                                        "pad",  "lead", "tonal", "vocal", "drums", "riser", "fx"};
  return k;
}

float toneOf(double hz) {
  if (hz <= 0) return -1;
  return static_cast<float>(clamp01(std::log(hz / kToneLoHz) / std::log(kToneHiHz / kToneLoHz)));
}

int midiOf(double hz) { return hz > 0 ? static_cast<int>(std::lround(69 + 12 * std::log2(hz / 440.0))) : -1; }

const std::array<float, kLikeDims>& likeWeights(bool percussive) {
  // Dimensions: 0-12 bands, 13 centroid, 14 spread, 15 flatness, 16 attack, 17 decay, 18 onset density,
  // 19 low share, 20 width, 21 salience, 22 length, 23 loudness. Each weight is divided by 127² once, so a
  // distance is a plain weighted sum of squared int8 differences. Loudness counts little: a quieter copy
  // is the same sound.
  auto scaled = [](std::array<float, kLikeDims> w) {
    for (float& x : w) x /= 127.0f * 127.0f;
    return w;
  };
  // (A drum's pitch clarity is a weak, unsteady measure: it counts little for them.)
  static const std::array<float, kLikeDims> perc = scaled({1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1.2f, 0.8f, 1, 1.5f, 1.5f, 1, 1, 0.3f, 0.03f, 1, 0.1f});
  static const std::array<float, kLikeDims> tonal =
      scaled({0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 1.5f, 1.2f, 1, 1, 1, 1, 0.8f, 0.3f, 1.5f, 1, 0.1f});
  return percussive ? perc : tonal;
}

uint16_t scaleMask(int pc, bool minor) {
  static const int maj[7] = {0, 2, 4, 5, 7, 9, 11}, mnr[7] = {0, 2, 3, 5, 7, 8, 10};
  uint16_t m = 0;
  for (int i = 0; i < 7; ++i) m = static_cast<uint16_t>(m | (1u << (((pc + (minor ? mnr[i] : maj[i])) % 12 + 12) % 12)));
  return m;
}

double likeDistance(const LikeVector& a, const LikeVector& b, bool percussive) {
  // Dimensions: 0-12 bands, 13 centroid, 14 spread, 15 flatness, 16 attack, 17 decay, 18 onset density,
  // 19 low share, 20 width, 21 salience, 22 length, 23 loudness.
  return std::sqrt(likeDistanceSq(a, b, likeWeights(percussive)));
}

Facts describe(const FactsInput& in) {
  Facts f;
  if (!in.left || in.frames == 0 || in.rate <= 0) return f;
  const double rate = in.rate;
  const float* R = in.right ? in.right : in.left;
  const size_t n = in.frames;
  const double seconds = static_cast<double>(n) / rate;
  const size_t region = std::min(n, static_cast<size_t>(kMaxSeconds * rate));
  std::vector<float> mono(region);
  double side = 0, mid = 0;
  for (size_t i = 0; i < region; ++i) {
    const double l = in.left[i], r = R[i];
    mono[i] = static_cast<float>(0.5 * (l + r));
    mid += (l + r) * (l + r), side += (l - r) * (l - r);
  }
  f.width = static_cast<float>(mid + side > 0 ? side / (mid + side) : 0.0);

  // Loudness and peak (the whole file).
  {
    AudioBuffer buf(in.right && in.right != in.left ? 2 : 1, n);
    std::copy(in.left, in.left + n, buf.plane(0));
    if (buf.channels == 2) std::copy(in.right, in.right + n, buf.plane(1));
    f.peakDb = static_cast<float>(samplePeakDb(buf));
    f.lufs = static_cast<float>(seconds >= 3.0 ? integratedLoudness(buf, static_cast<int>(rate)) : maxMomentaryLoudness(buf, static_cast<int>(rate)));
  }
  if (f.peakDb <= -100) return f;  // silence: nothing more to know

  // Envelopes: 1 ms (attack, bursts) and 10 ms (onsets, decay, the overall shape).
  const size_t ms = std::max<size_t>(1, static_cast<size_t>(rate / 1000));
  const std::vector<double> env1 = envelope(mono, ms, 2 * ms);
  const std::vector<double> env10 = envelope(mono, 10 * ms, 20 * ms);
  // The level: the 1 ms envelope held over the last 25 ms, so a low note's cycles (down to 20 Hz) do
  // not read as a decay; it still rises as fast as the sound does.
  std::vector<double> lvl(env1.size());
  for (size_t k = 0; k < env1.size(); ++k) {
    double m = 0;
    for (size_t j = k >= 24 ? k - 24 : 0; j <= k; ++j) m = std::max(m, env1[j]);
    lvl[k] = m;
  }
  if (lvl.empty()) {  // shorter than 2 ms: too short to say more than K-218 did, and that unsure
    f.kind = in.k218.kind;
    f.kindConf = f.kind.empty() ? 0.0f : 0.3f;
    f.shot = Shot::OneShot;
    return f;
  }
  size_t start = 0, pk = 0;
  double emax = 0;
  for (size_t k = 0; k < lvl.size(); ++k) emax = std::max(emax, lvl[k]);
  while (start < lvl.size() && lvl[start] < 0.05 * emax) ++start;
  // The first peak: the first point near the loudest after the start (a held tone has no single peak).
  // The first peak: once past 30 % of the loudest, the first point the next 50 ms rise no more than 10 %
  // above (a slow swell's end is then found the same way every time; a chord's beating is not a rise).
  pk = start;
  while (pk + 1 < lvl.size() && lvl[pk] < 0.3 * emax) ++pk;
  for (; pk + 1 < lvl.size(); ++pk) {
    double ahead = 0;
    for (size_t j = pk + 1; j < std::min(lvl.size(), pk + 51); ++j) ahead = std::max(ahead, lvl[j]);
    if (ahead <= 1.1 * lvl[pk]) break;
  }
  {
    size_t a10 = start, a90 = start;
    while (a10 < pk && lvl[a10] < 0.1 * lvl[pk]) ++a10;
    while (a90 < pk && lvl[a90] < 0.9 * lvl[pk]) ++a90;
    f.attackMs = static_cast<float>(std::max<size_t>(1, a90 - std::min(a90, a10)));
    // Decay: down by 20 dB, or the next hit if one comes first (a phrase's notes: the first one's length).
    size_t d = pk;
    double low = lvl[pk];
    while (d < lvl.size() && lvl[d] > 0.1 * lvl[pk]) {
      low = std::min(low, lvl[d]);
      if (low < 0.5 * lvl[pk] && lvl[d] > 2.0 * low) break;  // a new hit: 6 dB back up (a chorus's beating is less)
      ++d;
    }
    f.decayMs = static_cast<float>(d - pk);
  }
  const int onsets = onsetCount(env10);
  const int bursts = burstsAtStart(env1, start);

  // Spectrum and pitch.
  const Spectrum sp = spectrumOf(mono, rate, region);
  f.toneHz = static_cast<float>(sp.centroidHz);
  f.tone = toneOf(sp.centroidHz);
  double r11 = 0;
  const std::vector<float> x11 = reduceTo(mono, rate, 11025.0, r11);
  const size_t a11 = static_cast<size_t>(static_cast<double>(start) * ms / rate * r11);
  const bool shortSound = seconds < 8.0;
  const std::vector<PitchFrame> track = pitchTrack(x11, r11, a11, shortSound ? x11.size() : std::min(x11.size(), a11 + static_cast<size_t>(10 * r11)), 64, 25.0, 1200.0);
  std::vector<double> clar, late;
  double early = 0;
  for (const PitchFrame& p : track) {
    clar.push_back(p.clarity);
    if (p.clarity >= 0.75 && p.f0 > 0) {
      if (early <= 0) early = p.f0;
      if (p.t - static_cast<double>(a11) / r11 >= 0.12) late.push_back(p.f0);
    }
  }
  if (late.empty())
    for (const PitchFrame& p : track)
      if (p.clarity >= 0.75 && p.f0 > 0) late.push_back(p.f0);
  f.salience = static_cast<float>(median(clar));
  // Wobble: how far the pitch moves between neighbouring frames within a note (cents). A voice's
  // vibrato and glides move it; an instrument's held notes do not.
  double wobble = 0;
  {
    std::vector<double> moves;
    for (size_t i = 1; i < track.size(); ++i) {
      const PitchFrame &a = track[i - 1], &b = track[i];
      if (a.clarity < 0.75 || b.clarity < 0.75 || a.f0 <= 0 || b.f0 <= 0) continue;
      const double c = std::fabs(1200 * std::log2(b.f0 / a.f0));
      if (c < 80) moves.push_back(c);
    }
    if (moves.size() >= 6) wobble = median(moves);
  }
  const double f0 = median(late);
  const double drop = f0 > 0 && early > 0 ? early / f0 : 1.0;
  std::vector<int> notes;
  for (double v : late) notes.push_back(midiOf(v));
  std::sort(notes.begin(), notes.end());
  int distinct = 0;
  for (size_t i = 0; i < notes.size();) {
    size_t j = i;
    while (j < notes.size() && notes[j] == notes[i]) ++j;
    if (j - i >= 2) ++distinct;
    i = j;
  }

  // Shape over time: rising (a riser), held (a pad).
  const double dur = std::max(0.0, seconds - static_cast<double>(start) / 1000.0);
  double q1 = 0, q2 = 0, q4 = 0;
  {
    const size_t s10 = start / 10, e10 = env10.size();
    if (e10 > s10 + 8) {
      const size_t len = e10 - s10;
      auto meanOf = [&](size_t a, size_t b) {
        double s = 0;
        for (size_t k = s10 + a; k < s10 + b; ++k) s += env10[k];
        return b > a ? s / static_cast<double>(b - a) : 0.0;
      };
      q1 = meanOf(0, len / 4), q2 = meanOf(len / 4, 3 * len / 4), q4 = meanOf(3 * len / 4, len);
    }
  }
  double climb = 0;  // octaves the brightness climbs (least squares over the loud frames)
  if (sp.logCentroid.size() >= 6) {
    double mt = 0, mc = 0;
    for (const auto& [t, c] : sp.logCentroid) mt += t, mc += c;
    mt /= static_cast<double>(sp.logCentroid.size()), mc /= static_cast<double>(sp.logCentroid.size());
    double num = 0, den = 0;
    for (const auto& [t, c] : sp.logCentroid) num += (t - mt) * (c - mc), den += (t - mt) * (t - mt);
    if (den > 0) climb = num / den * (sp.logCentroid.back().first - sp.logCentroid.front().first);
  }
  // Where the loudest moment falls (0 start .. 1 end) and how quiet the first quarter is beside it.
  double peakAt = 0, envMax = 0;
  for (size_t k = start / 10; k < env10.size(); ++k)
    if (env10[k] > envMax) envMax = env10[k], peakAt = static_cast<double>(k - start / 10) / static_cast<double>(std::max<size_t>(1, env10.size() - start / 10));
  const bool rising = dur >= 1.0 && ((climb >= kRiserOctaves && q4 > q1) || (q4 > 3 * q1 && q4 > 1.5 * q2) || (peakAt >= 0.6 && q1 < 0.2 * envMax && q4 > 2 * q1));
  // Decaying: half a second after its first peak (or 60 % of the way through a shorter sound) the level
  // has fallen well below it, which a held bass note's has not, room tail or not.
  const bool decaying = [&] {
    const size_t len = lvl.size() - pk;
    const size_t at = pk + std::min<size_t>(500, len * 6 / 10);
    return at < lvl.size() && lvl[at] < 0.7 * lvl[pk];
  }();
  const bool held = q4 > 0.3 * std::max(q2, 1e-12) && dur >= 1.0;
  const double decayS = f.decayMs / 1000.0;
  const bool phrase = onsets >= 4 && dur > 1.5;
  const bool voiced = f.salience >= kPitchedSalience && wobble >= kVoiceWobbleCents && f.attackMs > 5 && dur >= 1.0;

  // Type: K-218's kind refined.
  const std::string base = in.k218.kind;
  std::string kind = base;
  float conf = 0.65f;
  const bool pitched = f.salience >= kPitchedSalience && f0 > 0;
  if (base.empty()) {
    // K-218 reads nothing under about 0.13 s (many hats and clicks are shorter). A short sound that is not
    // silent still gets a kind from its brightness (K-218's own lines on the centroid), unsure, so a clear
    // kind word in its name wins (BrowserIndex: kNameWinsUnder).
    if (dur < kShortMaxSeconds && f.peakDb > kShortMinPeakDb) {
      kind = f.toneHz >= 3500 ? "hat" : f.toneHz < 500 ? "kick" : f.toneHz > 700 ? "snare" : "perc";
      conf = kShortConf;
    } else {
      kind.clear(), conf = 0;
    }
  } else if (rising && !phrase) {
    kind = "riser", conf = 0.8f;
  } else if (f.attackMs >= kPadAttackMs && held) {  // slow to start and held: a pad, whatever its notes
    kind = "pad", conf = pitched ? 0.7f : 0.6f;
  } else if (voiced) {
    kind = "vocal", conf = base == "vocal" ? 0.8f : 0.6f;
  } else if (phrase) {  // loops and phrases: K-218's reading refined
    const bool noisyTop = sp.flatness >= kDrumFlatness && sp.bands[11] + sp.bands[12] >= kDrumTopShare;
    const bool lowHeavy = sp.lowShare >= 0.3;
    if (noisyTop && f.attackMs <= kPercussiveAttackMs) kind = "drums", conf = 0.75f;
    else if (base == "vocal" || (base == "drums" && !(pitched && sp.voices >= 2))) conf = 0.65f;
    else if (pitched && f.salience >= kLeadSalience && distinct >= 2 && sp.voices <= 1.5 && !lowHeavy) kind = "lead", conf = 0.75f;
    else if (pitched && lowHeavy) kind = "bass", conf = 0.65f;
    else if (pitched) kind = "tonal", conf = 0.65f;
    else conf = base == "fx" ? 0.45f : 0.6f;
  } else if (bursts >= kClapBursts && !pitched && decayS < 0.8) {
    kind = "clap", conf = 0.8f;
  } else if (pitched) {
    if (f0 < kLowHz) {
      if (f.attackMs <= k808MaxAttackMs && (decaying || drop >= 1.3)) {
        if (decayS >= k808MinDecay) kind = "808", conf = 0.8f;
        else if (decayS <= kKickMaxDecay) kind = "kick", conf = 0.85f;
        else kind = "808", conf = 0.55f;
      } else {
        kind = "bass", conf = 0.8f;
      }
    } else if (f0 < kHighHz) {
      if (f.attackMs <= kPercussiveAttackMs && drop >= kTomDrop && decayS < 1.0) kind = "tom", conf = 0.75f;
      else if (f0 < kBassMaxHz && sp.centroidHz < 900) kind = "bass", conf = 0.7f;
      else kind = "tonal", conf = 0.7f;
    } else {
      if (decayS < 0.25 && !held) kind = "perc", conf = 0.7f;
      else if (base == "vocal") kind = "vocal", conf = 0.7f;
      else kind = "tonal", conf = 0.7f;
    }
  } else {  // noise: K-218's reading stands
    conf = base == "fx" ? 0.45f : 0.7f;
  }
  f.kind = kind;
  f.kindConf = conf;

  // One-shot, loop or long.
  const bool wholeBars = [&] {
    if (in.bpm <= 0) return false;
    const double beats = seconds * in.bpm / 60.0;
    return beats >= 3.9 && std::fabs(beats - 4.0 * std::round(beats / 4.0)) < 0.15;
  }();
  if (in.fileSaysOneShot) f.shot = seconds > kMaxSeconds ? Shot::Long : Shot::OneShot;
  else if (wholeBars && (onsets >= 3 || in.nameSaysLoop)) f.shot = Shot::Loop;
  else if (in.nameSaysLoop && in.bpm > 0) f.shot = Shot::Loop;
  else if (seconds > 8.0) f.shot = Shot::Long;
  else f.shot = Shot::OneShot;

  // Root of a pitched one-shot; pitch classes of tonal material.
  const bool percussiveKind = kind == "kick" || kind == "snare" || kind == "clap" || kind == "hat" || kind == "cymbal" || kind == "perc" ||
                              kind == "drums" || kind == "tom" || kind == "riser" || kind == "fx";
  if (f.shot == Shot::OneShot && pitched && (kind == "808" || kind == "bass" || kind == "tonal" || kind == "tom" || kind == "pad") && distinct <= 1 &&
      f.salience >= 0.75)
    f.root = midiOf(f0);
  if (!percussiveKind && !kind.empty()) {
    if (f.root >= 0) {
      f.pcMask = static_cast<uint16_t>(1u << (f.root % 12));
    } else {
      // The strong pitch classes; and the three strongest, when they are not faint (a melody that
      // dwells on one or two notes still names the notes around them).
      const double cmax = *std::max_element(sp.chroma.begin(), sp.chroma.end());
      std::array<int, 12> order{};
      std::iota(order.begin(), order.end(), 0);
      std::sort(order.begin(), order.end(), [&](int a, int b) { return sp.chroma[static_cast<size_t>(a)] > sp.chroma[static_cast<size_t>(b)]; });
      if (cmax > 0)
        for (int r = 0; r < 12; ++r) {
          const double c = sp.chroma[static_cast<size_t>(order[static_cast<size_t>(r)])];
          if (c >= kPitchClassShare * cmax || (r < 3 && c >= kTopThreeShare * cmax))
            f.pcMask = static_cast<uint16_t>(f.pcMask | (1u << order[static_cast<size_t>(r)]));
        }
    }
  }

  // The first beat of a loop: the phase at the tempo where the energy rises most.
  if (f.shot == Shot::Loop && in.bpm > 0 && env10.size() > 8) {
    const std::vector<double> env5 = envelope(mono, 5 * ms, 10 * ms);
    std::vector<double> rise(env5.size(), 0.0);
    for (size_t k = 1; k < env5.size(); ++k) rise[k] = std::max(0.0, env5[k] * env5[k] - env5[k - 1] * env5[k - 1]);
    const double beat = 60.0 / in.bpm;
    const double step = 0.005;
    double best = -1, bestPh = 0;
    const int steps = static_cast<int>(beat / step);
    std::vector<double> score(static_cast<size_t>(std::max(1, steps)), 0.0);
    for (int s = 0; s < steps; ++s) {
      double acc = 0;
      for (double t = s * step; t < seconds && t < kMaxSeconds; t += beat) {
        const size_t k = static_cast<size_t>(std::lround(t / step));
        if (k < rise.size()) acc += rise[k];
        if (k + 1 < rise.size()) acc += 0.5 * rise[k + 1];
      }
      score[static_cast<size_t>(s)] = acc;
      if (acc > best) best = acc, bestPh = s * step;
    }
    // The rise is measured over the window that ends at the frame: the beat starts one frame earlier.
    f.beat0 = static_cast<float>(std::max(0.0, bestPh - 0.0025));
  }

  // Likeness.
  {
    LikeVector v{};
    // Band levels around their own mean: a change in one band (a duller copy) moves only that band.
    std::array<double, 13> db{};
    double mean = 0;
    for (size_t b = 0; b < 13; ++b) mean += db[b] = std::max(-60.0, 10 * std::log10(sp.bands[b] + 1e-6));
    mean /= 13;
    // Bands far under the mean (nearly empty) are squeezed: their exact level is noise, not character.
    for (size_t b = 0; b < 13; ++b) {
      double x = db[b] - mean;
      if (x < -15) x = -15 + 0.35 * (x + 15);
      v[b] = q8(lin(x, -30, 30));
    }
    v[13] = q8(lin(sp.centroidHz > 0 ? std::log2(sp.centroidHz) : 6, 6, 14));
    v[14] = q8(lin(sp.spreadOct, 0, 4));
    v[15] = q8(lin(sp.flatness, 0, 1));
    v[16] = q8(lin(std::log10(std::max(5.0f, f.attackMs)), std::log10(5.0), 3));  // under 5 ms: instant
    v[17] = q8(lin(std::log10(std::max(1.0f, f.decayMs)), 0, 3.5));
    v[18] = q8(lin(dur > 0 ? onsets / dur : 0, 0, 10));
    v[19] = q8(lin(sp.lowShare, 0, 1));
    v[20] = q8(lin(f.width, 0, 1));
    v[21] = q8(lin(f.salience, 0, 1));
    v[22] = q8(lin(std::log10(std::max(0.01, seconds)), -2, 2));
    v[23] = q8(lin(f.lufs, -60, 0));
    f.like = v;
    f.hasLike = true;
  }
  return f;
}

}  // namespace gl::sound
