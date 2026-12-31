// Gridline — K-478 L0: a synthetic sample library, generated in code at test time (no audio file is
// committed, nothing personal is read). Each sound carries what it is (type, one-shot or loop, root
// note, key, tempo, first beat), so the library analysis can be scored per class. Variants add pink
// noise, a reverb tail, a gain change or a small edit, the way real sample packs differ.
// Header-only, deterministic (own noise generator, fixed seeds), plain C++.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace k478 {

constexpr double kSr = 44100;
constexpr double kPi = 3.14159265358979323846;

struct Item {
  std::string name;      // neutral (says nothing about the sound) unless a test wants a name
  std::string kind;      // the expected type
  int shot = 0;          // 1 one-shot, 2 loop, 3 long; 0 = not checked
  int root = -1;         // expected MIDI root (pitched one-shots), -1 = not checked
  int keyPc = -1;        // the key it is written in (tonal loops, pads), -1 = none
  bool minor = false;
  double bpm = 0;        // loops: its tempo
  double beat0 = -1;     // loops: its first beat (s), -1 = not checked
  bool tempoInName = false;  // a real pack would name this loop's tempo
  std::vector<float> L, R;   // R empty = mono
};

inline Item make(std::string name, std::string kind, int shot) {
  Item it;
  it.name = std::move(name), it.kind = std::move(kind), it.shot = shot;
  return it;
}

// ---- building blocks
struct Noise {
  uint32_t s;
  explicit Noise(uint32_t seed) : s(seed * 2654435761u + 1u) {}
  float next() {
    s ^= s << 13, s ^= s >> 17, s ^= s << 5;
    return static_cast<float>(static_cast<double>(s) / 4294967295.0 * 2.0 - 1.0);
  }
};
inline double mtof(double m) { return 440.0 * std::pow(2.0, (m - 69) / 12.0); }
inline std::vector<float> silence(double sec) { return std::vector<float>(static_cast<size_t>(sec * kSr), 0.0f); }
inline size_t at(double sec) { return static_cast<size_t>(sec * kSr); }
inline float onePoleK(double hz) { return static_cast<float>(1 - std::exp(-2 * kPi * hz / kSr)); }

inline void addKick(std::vector<float>& v, size_t a, double f0, double f1, double tauF, double tauA, float g, uint32_t seed) {
  double ph = 0;
  Noise n(seed);
  for (size_t i = 0; i < at(6 * tauA + 0.05) && a + i < v.size(); ++i) {
    const double t = static_cast<double>(i) / kSr;
    ph += 2 * kPi * (f1 + (f0 - f1) * std::exp(-t / tauF)) / kSr;
    double s = std::sin(ph) * std::exp(-t / tauA);
    if (t < 0.003) s += 0.3 * n.next() * (1 - t / 0.003);
    v[a + i] += g * static_cast<float>(s);
  }
}
inline void addNoiseHit(std::vector<float>& v, size_t a, double tau, double lp, double hp, float g, uint32_t seed, double len = 0) {
  Noise n(seed);
  float y = 0, h = 0;
  const float kl = lp > 0 ? onePoleK(lp) : 1.0f, kh = hp > 0 ? onePoleK(hp) : 0.0f;
  const size_t N = at(len > 0 ? len : 6 * tau);
  for (size_t i = 0; i < N && a + i < v.size(); ++i) {
    const float x = n.next();
    y += kl * (x - y);
    h += kh * (y - h);  // low part
    const float s = hp > 0 ? y - h : y;
    v[a + i] += g * s * static_cast<float>(std::exp(-static_cast<double>(i) / kSr / tau));
  }
}
// Harmonic tone: amplitudes per harmonic; pitch(t) as a function of seconds.
template <class Pitch, class Env>
void addHarm(std::vector<float>& v, size_t a, double len, Pitch pitch, Env env, const std::vector<double>& harm, float g) {
  double ph = 0;
  for (size_t i = 0; i < at(len) && a + i < v.size(); ++i) {
    const double t = static_cast<double>(i) / kSr;
    const double f = pitch(t);
    ph += 2 * kPi * f / kSr;
    double s = 0;
    for (size_t h = 0; h < harm.size(); ++h)
      if (f * static_cast<double>(h + 1) < kSr * 0.45) s += harm[h] * std::sin(static_cast<double>(h + 1) * ph);
    v[a + i] += g * static_cast<float>(env(t) * s);
  }
}
inline std::vector<double> sawHarm(int n, double tilt = 1.0) {
  std::vector<double> h;
  for (int k = 1; k <= n; ++k) h.push_back(1.0 / std::pow(k, tilt));
  return h;
}
inline std::vector<double> squareHarm(int n) {
  std::vector<double> h;
  for (int k = 1; k <= n; ++k) h.push_back(k % 2 ? 1.0 / k : 0.0);
  return h;
}
inline void normalise(std::vector<float>& v, float peak = 0.8f) {
  float m = 0;
  for (float x : v) m = std::max(m, std::fabs(x));
  if (m > 0)
    for (float& x : v) x *= peak / m;
}
inline uint16_t scaleOf(int pc, bool minor) {
  static const int maj[7] = {0, 2, 4, 5, 7, 9, 11}, mnr[7] = {0, 2, 3, 5, 7, 8, 10};
  uint16_t m = 0;
  for (int i = 0; i < 7; ++i) m = static_cast<uint16_t>(m | (1u << ((pc + (minor ? mnr[i] : maj[i])) % 12)));
  return m;
}
inline int degree(int pc, bool minor, int d) {  // MIDI offset of scale degree d (0-based, may exceed 6)
  static const int maj[7] = {0, 2, 4, 5, 7, 9, 11}, mnr[7] = {0, 2, 3, 5, 7, 8, 10};
  const int oct = d / 7, k = d % 7;
  return pc + 12 * oct + (minor ? mnr[k] : maj[k]);
}

// ---- the classes
inline Item kick(int i) {
  Item it = make("s_kick_" + std::to_string(i), "kick", 1);
  it.L = silence(0.5);
  addKick(it.L, 0, 120 + 5 * i, 42 + i, 0.025 + 0.002 * i, 0.06 + 0.006 * i, 0.9f, 10u + static_cast<uint32_t>(i));
  return it;
}
inline Item eightOhEight(int i) {
  Item it = make("s_808_" + std::to_string(i), "808", 1);
  const int root = 24 + (i * 3) % 17;
  it.root = root;
  it.L = silence(1.8);
  const double f = mtof(root);
  addHarm(
      it.L, 0, 1.8, [&](double t) { return f * (1 + 1.5 * std::exp(-t / 0.012)); },
      [&](double t) { return std::exp(-t / (0.35 + 0.04 * i)) * std::min(1.0, (1.8 - t) / 0.02); }, {1, 0.12, 0.04}, 0.9f);
  return it;
}
inline Item snare(int i) {
  Item it = make("s_snare_" + std::to_string(i), "snare", 1);
  it.L = silence(0.5);
  addNoiseHit(it.L, 0, 0.06 + 0.008 * i, 6000 + 300 * i, 0, 0.7f, 30u + static_cast<uint32_t>(i));
  addHarm(it.L, 0, 0.3, [&](double) { return 180.0 + 5 * i; }, [](double t) { return std::exp(-t / 0.04); }, {1}, 0.3f);
  return it;
}
inline Item clap(int i) {
  Item it = make("s_clap_" + std::to_string(i), "clap", 1);
  it.L = silence(0.6);
  const int bursts = 3 + i % 2;
  const double gap = 0.009 + 0.001 * (i % 3);
  for (int b = 0; b < bursts; ++b) addNoiseHit(it.L, at(b * gap), 0.0025, 3000, 800, 0.8f, 50u + static_cast<uint32_t>(i * 7 + b), 0.008);
  addNoiseHit(it.L, at(bursts * gap), 0.08 + 0.01 * i, 3000, 800, 0.45f, 90u + static_cast<uint32_t>(i));
  return it;
}
inline Item hat(int i) {
  Item it = make("s_hat_" + std::to_string(i), "hat", 1);
  it.L = silence(0.3);
  addNoiseHit(it.L, 0, 0.015 + 0.004 * i, 0, 7000, 0.8f, 110u + static_cast<uint32_t>(i));
  return it;
}
inline Item cymbal(int i) {
  Item it = make("s_cymbal_" + std::to_string(i), "cymbal", 1);
  it.L = silence(2.5);
  addNoiseHit(it.L, 0, 0.5 + 0.1 * i, 0, 5000, 0.8f, 130u + static_cast<uint32_t>(i));
  return it;
}
inline Item tom(int i) {
  Item it = make("s_tom_" + std::to_string(i), "tom", 1);
  it.L = silence(0.9);
  const double f = 95 + 20 * i;
  addHarm(it.L, 0, 0.9, [&](double t) { return f * (1 + 0.35 * std::exp(-t / 0.05)); }, [&](double t) { return std::exp(-t / (0.1 + 0.015 * i)); },
          {1, 0.15}, 0.8f);
  addNoiseHit(it.L, 0, 0.005, 4000, 0, 0.2f, 150u + static_cast<uint32_t>(i));
  return it;
}
inline Item perc(int i) {
  Item it = make("s_perc_" + std::to_string(i), "perc", 1);
  it.L = silence(0.3);
  const double fc = 600 + 120 * i, fm = fc * 1.4;
  double pc = 0, pm = 0;
  for (size_t k = 0; k < it.L.size(); ++k) {
    const double t = static_cast<double>(k) / kSr;
    pm += 2 * kPi * fm / kSr;
    pc += 2 * kPi * fc / kSr;
    it.L[k] = 0.8f * static_cast<float>(std::sin(pc + 2.0 * std::exp(-t / 0.01) * std::sin(pm)) * std::exp(-t / (0.025 + 0.006 * i)));
  }
  return it;
}
inline Item bass(int i) {
  Item it = make("s_bass_" + std::to_string(i), "bass", 1);
  const int root = 28 + (i * 2) % 18;
  it.root = root;
  const double len = 1.2;
  it.L = silence(len);
  const double f = mtof(root);
  addHarm(it.L, 0, len, [&](double) { return f; }, [&](double t) { return std::min(1.0, t / 0.02) * std::min(1.0, (len - t) / 0.05); },
          sawHarm(12, 1.5 + 0.06 * i), 0.6f);
  return it;
}
inline Item pluck(int i) {
  Item it = make("s_pluck_" + std::to_string(i), "tonal", 1);
  const int root = 57 + 2 * i;
  it.root = root;
  it.L = silence(1.2);
  const double f = mtof(root);
  addHarm(it.L, 0, 1.2, [&](double) { return f; }, [&](double t) { return std::min(1.0, t / 0.002) * std::exp(-t / 0.25); }, {1, 0.4, 0.2}, 0.7f);
  return it;
}
inline Item pad(int i) {
  Item it = make("s_pad_" + std::to_string(i), "pad", 1);
  it.keyPc = (i * 5) % 12, it.minor = i % 2;
  const double len = 3.0;
  it.L = silence(len), it.R = silence(len);
  const int base = 48 + it.keyPc;
  const int notes[4] = {base - 12, base, degree(it.keyPc, it.minor, 2) + 48, degree(it.keyPc, it.minor, 4) + 48};
  for (int n = 0; n < 4; ++n)
    for (int d = -1; d <= 1; d += 2) {
      const double f = mtof(notes[n] + 0.07 * d);
      auto& ch = d < 0 ? it.L : it.R;
      addHarm(ch, 0, len, [&](double) { return f; }, [&](double t) { return std::min(1.0, t / 0.4) * std::min(1.0, (len - t) / 0.3); },
              sawHarm(10, 1.5), 0.15f);
    }
  return it;
}
inline Item lead(int i) {
  static const double bpms[4] = {100, 110, 120, 128};
  Item it = make("s_lead_" + std::to_string(i), "lead", 2);
  it.keyPc = (i * 7) % 12, it.minor = i % 2;
  it.bpm = bpms[i % 4];
  it.tempoInName = true;
  const double beat = 60.0 / it.bpm, len = 8 * beat;  // two bars
  it.L = silence(len);
  static const int line[16] = {0, 2, 4, 2, 5, 4, 2, 1, 0, 4, 3, 2, 4, 6, 5, 4};
  for (int k = 0; k < 16; ++k) {
    const double f = mtof(60 + degree(it.keyPc, it.minor, line[(k + i) % 16]));
    const double nl = beat / 2 * 0.9;
    addHarm(it.L, at(k * beat / 2), nl, [&](double) { return f; }, [&](double t) { return std::min(1.0, t / 0.005) * std::min(1.0, (nl - t) / 0.01); },
            i % 2 ? squareHarm(9) : sawHarm(9, 0.8 + 0.15 * i), 0.4f);
  }
  return it;
}
inline Item vocal(int i) {
  Item it = make("s_vox_" + std::to_string(i), "vocal", 0);
  const double len = 4.0;
  it.L = silence(len);
  static const double formants[3][3] = {{800, 1150, 2900}, {450, 800, 2830}, {350, 2000, 2800}};
  double ph = 0;
  // Resonators (two-pole) per formant.
  double y1[3] = {}, y2[3] = {};
  for (size_t k = 0; k < it.L.size(); ++k) {
    const double t = static_cast<double>(k) / kSr;
    const int syl = static_cast<int>((t - 0.1) / 0.62);
    const double inSyl = (t - 0.1) - syl * 0.62;
    const bool on = t >= 0.1 && syl < 6 && inSyl < 0.45;
    const double note = 55 + i + ((syl + i) % 3) * 2 + 0.4 * std::sin(2 * kPi * (5.0 + 0.3 * i) * t);
    const double f = mtof(note);
    ph += f / kSr;
    double src = 0;
    if (ph >= 1) ph -= 1, src = 1.0;  // glottal pulse
    const double envA = on ? std::min(1.0, inSyl / 0.03) * std::min(1.0, (0.45 - inSyl) / 0.05) : 0.0;
    double out = 0;
    const int vw = (syl + i) % 3;
    for (int fm = 0; fm < 3; ++fm) {
      const double fr = formants[vw][fm], bw = 80 + 40 * fm;
      const double rr = std::exp(-kPi * bw / kSr), c = 2 * rr * std::cos(2 * kPi * fr / kSr);
      const double y = src * envA + c * y1[fm] - rr * rr * y2[fm];
      y2[fm] = y1[fm], y1[fm] = y;
      out += y / (1.0 + fm);
    }
    it.L[k] = static_cast<float>(out);
  }
  normalise(it.L, 0.7f);
  return it;
}
inline Item drumLoop(int i) {
  static const double bpms[7] = {85, 90, 120, 124, 128, 140, 174};
  Item it = make("s_beat_" + std::to_string(i), "drums", 2);
  it.bpm = bpms[i % 7];
  const bool pickup = i >= 7;
  const double beat = 60.0 / it.bpm, len = 8 * beat;
  std::vector<float> v = silence(len);
  for (int b = 0; b < 8; ++b) {
    const size_t a = at(b * beat);
    // Each loop its own kit: kick tuning and length, snare tone, hat brightness and length.
    const double kf = 115 + 5 * i, kd = 0.06 + 0.012 * (i % 5), sn = 3500 + 400 * i, hh = 4500 + 500 * i, ht = 0.012 + 0.004 * (i % 4);
    if (b % 2 == 0 || (b == 7 && i % 3 == 0)) addKick(v, a, kf, 40 + i % 9, 0.025, kd, 0.9f, 300u + static_cast<uint32_t>(b));
    if (b % 2 == 1) addNoiseHit(v, a, 0.05 + 0.01 * (i % 4), sn, 0, 0.55f, 320u + static_cast<uint32_t>(b + i));
    addNoiseHit(v, a + at(beat / 2), ht, 0, hh, 0.18f, 340u + static_cast<uint32_t>(b + i));
    addNoiseHit(v, a, ht, 0, hh, 0.12f, 360u + static_cast<uint32_t>(b + i));
  }
  // The pickup variant starts a little before its first beat (the loop rotated).
  const double shift = pickup ? 0.06 : 0.0;
  it.L.assign(v.size(), 0.0f);
  const size_t s = at(shift);
  for (size_t k = 0; k < v.size(); ++k) it.L[(k + s) % v.size()] = v[k];
  it.beat0 = shift;
  normalise(it.L);
  return it;
}
inline Item chordLoop(int i) {
  static const double bpms[3] = {90, 100, 120};
  Item it = make("s_keys_" + std::to_string(i), "tonal", 2);
  it.keyPc = (i * 5 + 2) % 12, it.minor = i % 2;
  it.bpm = bpms[i % 3];
  it.tempoInName = true;
  const double beat = 60.0 / it.bpm;
  const int prog[4] = {0, 3, 4, 0};  // i iv v i (natural minor) / I IV V I
  it.L = silence(16 * beat);
  for (int c = 0; c < 4; ++c)
    for (int b = 0; b < 4; ++b)
      for (int v3 = 0; v3 < 3; ++v3) {
        const double f = mtof(48 + degree(it.keyPc, it.minor, prog[c] + 2 * v3));
        const double nl = beat * 0.9;
        addHarm(it.L, at((c * 4 + b) * beat), nl, [&](double) { return f; },
                [&](double t) { return std::min(1.0, t / 0.01) * std::min(1.0, (nl - t) / 0.02); }, {1, 0.3}, 0.12f);
      }
  return it;
}
inline Item riser(int i) {
  Item it = make("s_rise_" + std::to_string(i), "riser", 0);
  const double len = 2.0 + 0.4 * i;
  it.L = silence(len);
  Noise n(500u + static_cast<uint32_t>(i));
  if (i % 3 == 0) {  // filtered noise opening up
    float y = 0;
    for (size_t k = 0; k < it.L.size(); ++k) {
      const double t = static_cast<double>(k) / kSr, u = t / len;
      y += onePoleK(200 * std::pow(40.0, u)) * (n.next() - y);
      it.L[k] = static_cast<float>(0.2 + 0.8 * u) * y;
    }
  } else if (i % 3 == 1) {  // a saw climbing three octaves
    addHarm(it.L, 0, len, [&](double t) { return 100 * std::pow(8.0, t / len); }, [&](double t) { return 0.2 + 0.8 * t / len; }, sawHarm(8), 0.5f);
  } else {  // a reversed cymbal
    std::vector<float> c = silence(len);
    addNoiseHit(c, 0, 0.6, 0, 5000, 0.8f, 520u + static_cast<uint32_t>(i), len);
    std::reverse(c.begin(), c.end());
    it.L = c;
  }
  normalise(it.L);
  return it;
}

// Every clean sound of the corpus.
inline std::vector<Item> clean() {
  std::vector<Item> v;
  for (int i = 0; i < 12; ++i) v.push_back(kick(i));
  for (int i = 0; i < 12; ++i) v.push_back(eightOhEight(i));
  for (int i = 0; i < 10; ++i) v.push_back(snare(i));
  for (int i = 0; i < 8; ++i) v.push_back(clap(i));
  for (int i = 0; i < 10; ++i) v.push_back(hat(i));
  for (int i = 0; i < 6; ++i) v.push_back(cymbal(i));
  for (int i = 0; i < 8; ++i) v.push_back(tom(i));
  for (int i = 0; i < 8; ++i) v.push_back(perc(i));
  for (int i = 0; i < 12; ++i) v.push_back(bass(i));
  for (int i = 0; i < 8; ++i) v.push_back(pluck(i));
  for (int i = 0; i < 12; ++i) v.push_back(pad(i));
  for (int i = 0; i < 8; ++i) v.push_back(lead(i));
  for (int i = 0; i < 6; ++i) v.push_back(vocal(i));
  for (int i = 0; i < 14; ++i) v.push_back(drumLoop(i));
  for (int i = 0; i < 12; ++i) v.push_back(chordLoop(i));
  for (int i = 0; i < 9; ++i) v.push_back(riser(i));
  return v;
}

// ---- variants
// Pink noise (Paul Kellet's economy filter) 30 dB under the sound's RMS.
inline Item noisy(Item it, uint32_t seed) {
  auto addTo = [&](std::vector<float>& v, uint32_t sd) {
    double e = 0;
    for (float x : v) e += static_cast<double>(x) * x;
    const double rms = std::sqrt(e / std::max<size_t>(1, v.size()));
    Noise n(sd);
    double b0 = 0, b1 = 0, b2 = 0;
    const float g = static_cast<float>(rms * std::pow(10.0, -30.0 / 20.0) * 4.0);
    for (float& x : v) {
      const double w = n.next();
      b0 = 0.99765 * b0 + w * 0.0990460, b1 = 0.96300 * b1 + w * 0.2965164, b2 = 0.57000 * b2 + w * 1.0526913;
      x += g * static_cast<float>((b0 + b1 + b2 + w * 0.1848) * 0.25);
    }
  };
  addTo(it.L, seed);
  if (!it.R.empty()) addTo(it.R, seed + 1);
  it.name += "_noisy";
  return it;
}
// A small room (four combs and two all-passes, Schroeder's classic layout) 10 dB under the dry sound;
// one-shots get 0.4 s more for the tail, loops keep their length (the tail wraps, as a rendered loop's does).
inline Item reverb(Item it) {
  auto run = [&](std::vector<float>& v) {
    const bool loop = it.shot == 2;
    const size_t n0 = v.size();
    if (!loop) v.resize(n0 + at(0.4), 0.0f);
    const size_t combs[4] = {at(0.0297), at(0.0371), at(0.0411), at(0.0437)};
    std::vector<float> wet(v.size(), 0.0f);
    for (size_t c : combs) {
      std::vector<float> buf(c, 0.0f);
      size_t p = 0;
      for (size_t k = 0; k < v.size() * (loop ? 2 : 1); ++k) {
        const float x = v[k % v.size()];
        const float y = buf[p];
        buf[p] = x + 0.72f * y;
        p = (p + 1) % c;
        if (!loop || k >= v.size()) wet[k % v.size()] += 0.25f * y;
      }
    }
    for (size_t d : {at(0.005), at(0.0017)}) {
      std::vector<float> buf(d, 0.0f);
      size_t p = 0;
      for (float& x : wet) {
        const float b = buf[p];
        const float y = -0.7f * x + b;
        buf[p] = x + 0.7f * y;
        p = (p + 1) % d;
        x = y;
      }
    }
    for (size_t k = 0; k < v.size(); ++k) v[k] += 0.316f * wet[k];
  };
  run(it.L);
  if (!it.R.empty()) run(it.R);
  it.name += "_room";
  return it;
}
inline Item gain(Item it, double db) {
  const float g = static_cast<float>(std::pow(10.0, db / 20.0));
  for (float& x : it.L) x *= g;
  for (float& x : it.R) x *= g;
  it.name += "_gain";
  return it;
}
// Bit-crushed to `bits` bits (a lo-fi pack's sounds).
inline Item crush(Item it, int bits) {
  const float q = static_cast<float>(std::pow(2.0, bits - 1));
  for (float& x : it.L) x = std::round(x * q) / q;
  for (float& x : it.R) x = std::round(x * q) / q;
  it.name += "_crush";
  return it;
}
// "A slightly changed copy": 3 dB quieter, 2 % higher (resampled), 20 ms shorter.
inline Item changedCopy(Item it) {
  // Resampled as an editor would: a windowed sinc (Lanczos, 8 lobes), not a straight line between samples.
  auto resample = [](const std::vector<float>& v) {
    constexpr int A = 8;
    std::vector<float> o(static_cast<size_t>(static_cast<double>(v.size()) / 1.02));
    const double cut = 1 / 1.02;  // a touch under the new Nyquist
    for (size_t k = 0; k < o.size(); ++k) {
      const double p = static_cast<double>(k) * 1.02;
      const long a = static_cast<long>(p);
      double acc = 0;
      for (long j = a - A + 1; j <= a + A; ++j) {
        if (j < 0 || j >= static_cast<long>(v.size())) continue;
        const double x = p - static_cast<double>(j);
        const double xc = x * cut;
        const double s = std::fabs(xc) < 1e-9 ? 1.0 : std::sin(kPi * xc) / (kPi * xc);
        const double w = std::fabs(x) < 1e-9 ? 1.0 : std::fabs(x) >= A ? 0.0 : std::sin(kPi * x / A) / (kPi * x / A);
        acc += v[static_cast<size_t>(j)] * cut * s * w;
      }
      o[k] = static_cast<float>(acc);
    }
    return o;
  };
  it.L = resample(it.L);
  if (!it.R.empty()) it.R = resample(it.R);
  const size_t cut = at(0.02);
  if (it.L.size() > 2 * cut) it.L.resize(it.L.size() - cut);
  if (it.R.size() > 2 * cut) it.R.resize(it.R.size() - cut);
  it = gain(it, -3);
  it.name += "_copy";
  return it;
}

}  // namespace k478
