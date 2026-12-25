// K-487 phase 4.1: the new voice's character. Its size, age, breath and roughness, each on its own and as lines over time (the
// way K-603's singing needs them): what a control is for changes by what it says, and what it is not for stays.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

#include "../Check.h"
#include "core/Speech.h"
#include "core/SpeechFront.h"
#include "core/SpeechSynth.h"

using namespace gl::speech;
using synth::Character;
using synth::Curve;

namespace {

constexpr int kRate = 44100;
constexpr double kPi = 3.14159265358979323846;

Voice base(float pitch = 110) {
  Voice v;
  v.engine = 2, v.pitch = pitch, v.style = Style::Sing, v.breath = 0.05f;
  return v;
}
// One long vowel of `seconds`.
std::vector<float> vowel(const Voice& v, double seconds = 2.0, const Character& c = {}, const char* name = "AA") {
  front::Utterance u;
  front::Said w;
  w.text = "ah";
  front::Sound s;
  s.name = name, s.stress = 1, s.syllable = true, s.seconds = seconds;
  w.sounds = {s};
  u.words = {w};
  return synth::render(u, v, kRate, 10, c).samples;
}

// How alike the sound is to itself one lag later (1 = the same), and the lag near `hz` where it is most so.
double again(const std::vector<float>& x, size_t from, size_t n, double lag) {
  const size_t k = static_cast<size_t>(lag);
  const double f = lag - static_cast<double>(k);
  double ab = 0, aa = 0, bb = 0;
  for (size_t i = from; i < from + n; ++i) {
    const double a = x[i], b = x[i + k] * (1 - f) + x[i + k + 1] * f;
    ab += a * b, aa += a * a, bb += b * b;
  }
  return ab / std::sqrt(aa * bb + 1e-20);
}
struct Pitch {
  double hz = 0, clear = 0;
};
Pitch pitchAt(const std::vector<float>& x, double t, double hz) {
  const size_t from = static_cast<size_t>(t * kRate), n = static_cast<size_t>(4 * kRate / hz);
  Pitch p;
  for (double c = -150; c <= 150; c += 1) {
    const double h = hz * std::pow(2.0, c / 1200), a = again(x, from, n, kRate / h);
    if (a > p.clear) p.clear = a, p.hz = h;
  }
  return p;
}
struct Line {
  double cents = 0, spread = 0, clear = 0;  // the middle, how far it moves about it (standard deviation), how clear the pitch is
};
Line line(const std::vector<float>& x, double hz, double t0 = 0.3, double t1 = 1.7) {
  std::vector<double> c;
  Line l;
  for (double t = t0; t < t1; t += 0.02) {
    const Pitch p = pitchAt(x, t, hz);
    c.push_back(1200 * std::log2(p.hz / hz)), l.clear += p.clear;
  }
  l.clear /= static_cast<double>(c.size());
  for (double a : c) l.cents += a / static_cast<double>(c.size());
  for (double a : c) l.spread += (a - l.cents) * (a - l.cents) / static_cast<double>(c.size());
  l.spread = std::sqrt(l.spread);
  return l;
}

double level(const std::vector<float>& x, double t0 = 0.3, double t1 = 1.7) {
  double e = 0;
  for (size_t i = static_cast<size_t>(t0 * kRate); i < static_cast<size_t>(t1 * kRate); ++i) e += static_cast<double>(x[i]) * x[i];
  return 10 * std::log10(e / ((t1 - t0) * kRate) + 1e-20);
}

// The mouth's shape: the spectrum on a grid of 1/24 octaves from 300 to 3600 Hz, wide enough to hide the single harmonics (dB).
std::vector<double> mouth(const std::vector<float>& x, double t0, double seconds) {
  std::vector<double> out;
  const size_t from = static_cast<size_t>(t0 * kRate), n = static_cast<size_t>(seconds * kRate);
  std::vector<double> bins;  // every 10 Hz up to 4500
  for (int k = 0; k <= 450; ++k) {
    double re = 0, im = 0;
    const double w = 2 * kPi * 10 * k / kRate;
    for (size_t i = 0; i < n; ++i) {
      const double a = x[from + i] * (0.5 - 0.5 * std::cos(2 * kPi * static_cast<double>(i) / static_cast<double>(n)));
      re += a * std::cos(w * static_cast<double>(i)), im += a * std::sin(w * static_cast<double>(i));
    }
    bins.push_back(re * re + im * im);
  }
  for (int g = 0; g < 87; ++g) {
    const double f = 300 * std::pow(2.0, g / 24.0);
    double e = 0, all = 0;
    for (int k = 0; k <= 450; ++k) {
      const double d = (10.0 * k - f) / 90;
      const double g2 = std::exp(-0.5 * d * d);
      e += bins[static_cast<size_t>(k)] * g2, all += g2;
    }
    out.push_back(10 * std::log10(e / all + 1e-20));
  }
  return out;
}
// How many times higher `b`'s shape sits than `a`'s.
double shift(const std::vector<double>& a, const std::vector<double>& b) {
  double best = 1e9, at = 0;
  for (double s = -14; s <= 14; s += 0.1) {
    double sum = 0, sum2 = 0;
    int n = 0;
    for (int g = 14; g < static_cast<int>(a.size()) - 15; ++g) {
      const double q = g + s, f = std::floor(q);
      const size_t k = static_cast<size_t>(f);
      const double d = b[k] * (1 - (q - f)) + b[k + 1] * (q - f) - a[static_cast<size_t>(g)];
      sum += d, sum2 += d * d, ++n;
    }
    const double e = sum2 / n - (sum / n) * (sum / n);
    if (e < best) best = e, at = s;
  }
  return std::pow(2.0, at / 24);
}

// The rule of the Speech tests: a step no neighbour prepares.
int clicks(const std::vector<float>& v) {
  int n = 0;
  size_t last = 0;
  double around = 0;
  std::vector<double> d(v.size(), 0.0);
  for (size_t i = 2; i < v.size(); ++i) d[i] = std::fabs(static_cast<double>(v[i]) - 2.0 * v[i - 1] + v[i - 2]);
  for (size_t i = 2; i < v.size(); ++i) {
    around += (d[i] - around) * 0.002;
    if (d[i] > 0.25 && d[i] > 25 * around && (n == 0 || i > last + 200)) ++n, last = i;
  }
  return n;
}

Curve curve(std::vector<Curve::Point> p) {
  Curve c;
  c.points = std::move(p);
  return c;
}

}  // namespace

int main() {
  const std::vector<float> plain = vowel(base());
  const auto shape = mouth(plain, 0.5, 0.8);
  const Line clear = line(plain, 110);
  std::printf("# plain: %.1f cents, moves %.1f, clear %.4f, %.1f dB\n", clear.cents, clear.spread, clear.clear, level(plain));

  // Size and pitch are two things.
  for (float size : {0.8f, 0.9f, 1.15f, 1.3f}) {
    Voice v = base();
    v.formant = size;
    const auto x = vowel(v);
    const Line l = line(x, 110);
    const double s = shift(shape, mouth(x, 0.5, 0.8));
    std::printf("# size %.2f: the mouth %.3f times, pitch %.1f cents, %.1f dB\n", static_cast<double>(size), s, l.cents, level(x));
    expect(std::fabs(s / static_cast<double>(size) - 1) < 0.04, "size: the mouth's shape moves by what the size says");
    expect(std::fabs(l.cents - clear.cents) < 3, "size: the pitch stays");
    expect(std::fabs(level(x) - level(plain)) < 1.5, "size: as loud as before");
  }
  for (float hz : {82.4f, 146.8f}) {
    const auto x = vowel(base(hz));
    const double s = shift(shape, mouth(x, 0.5, 0.8));
    const Line l = line(x, static_cast<double>(hz));
    std::printf("# pitch %.1f Hz: %.1f cents off, the mouth %.3f times\n", static_cast<double>(hz), l.cents, s);
    expect(std::fabs(l.cents) < 5, "pitch: it is the one asked for");
    expect(std::fabs(s - 1) < 0.04, "pitch: the mouth's shape stays");
  }

  // Roughness: the beats get uneven, step by step; the pitch, the loudness and the mouth stay.
  double last = clear.clear;
  for (float r : {0.3f, 0.6f, 1.0f}) {
    Voice v = base();
    v.rough = r;
    const auto x = vowel(v);
    const Line l = line(x, 110);
    std::printf("# rough %.1f: %.1f cents, moves %.1f, clear %.4f, %.1f dB, the mouth %.3f, clicks %d\n", static_cast<double>(r), l.cents, l.spread, l.clear, level(x), shift(shape, mouth(x, 0.5, 0.8)), clicks(x));
    expect(l.clear < last - 0.004, "roughness: more of it is less clear");
    expect(std::fabs(l.cents - clear.cents) < 12, "roughness: the pitch stays");
    expect(std::fabs(level(x) - level(plain)) < 1.5, "roughness: as loud as before");
    expect(std::fabs(shift(shape, mouth(x, 0.5, 0.8)) - 1) < 0.04, "roughness: the mouth's shape stays");
    expect(clicks(x) == 0, "roughness: no clicks");
    last = l.clear;
  }

  // Age: the voice trembles about its pitch.
  last = clear.spread;
  for (float a : {0.5f, 1.0f}) {
    Voice v = base();
    v.age = a;
    const auto x = vowel(v);
    const Line l = line(x, 110);
    std::printf("# age %.1f: %.1f cents, moves %.1f, clear %.4f, %.1f dB\n", static_cast<double>(a), l.cents, l.spread, l.clear, level(x));
    expect(l.spread > last + 6 && l.spread < 45, "age: the pitch trembles more, and not wildly");
    expect(std::fabs(l.cents - clear.cents) < 10, "age: about the same pitch");
    expect(l.clear < clear.clear, "age: more breath in it");
    expect(std::fabs(level(x) - level(plain)) < 1.5, "age: as loud as before");
    expect(clicks(x) == 0, "age: no clicks");
    last = l.spread;
  }

  // The same as lines over time.
  {
    Character same;
    same.size = curve({{0, 1}, {1, 1}}), same.breath = curve({{0, 0}}), same.rough = curve({{0.5, 0}});
    expect(vowel(base(), 2.0, same) == plain, "lines: ones that change nothing change no sample");
    Character c;
    c.size = curve({{0.6, 0.8f}, {1.4, 1.25f}});
    const auto x = vowel(base(), 2.0, c);
    const double s0 = shift(shape, mouth(x, 0.2, 0.35)), s1 = shift(shape, mouth(x, 1.5, 0.35));
    const Line l = line(x, 110);
    std::printf("# size line: %.3f, then %.3f times; pitch %.1f cents; clicks %d\n", s0, s1, l.cents, clicks(x));
    expect(std::fabs(s0 / 0.8 - 1) < 0.05 && std::fabs(s1 / 1.25 - 1) < 0.05, "lines: the size starts and ends where its line does");
    expect(std::fabs(l.cents - clear.cents) < 5, "lines: the pitch stays while the size moves");
    expect(clicks(x) == 0, "lines: no clicks on the way");
    Character b;
    b.breath = curve({{0.7, 0}, {0.8, 0.6f}}), b.rough = curve({{1.3, 0}, {1.4, 1}});
    const auto y = vowel(base(), 2.2, b);
    const Line a0 = line(y, 110, 0.2, 0.6), a1 = line(y, 110, 0.85, 1.2), a2 = line(y, 110, 1.45, 2.0);
    std::printf("# clear %.4f, breath %.4f, breath and rough %.4f; clicks %d\n", a0.clear, a1.clear, a2.clear, clicks(y));
    expect(a0.clear > a1.clear + 0.01 && a1.clear > a2.clear + 0.01, "lines: breath and roughness come in when their lines say so");
    expect(clicks(y) == 0, "lines: and without a click");
    Curve k = curve({{1, 2}, {2, 4}, {2, 6}, {3, 6}});
    expect(k.at(0, 9) == 2 && k.at(1.5, 9) == 3 && k.at(2, 9) == 6 && k.at(9, 9) == 6 && Curve{}.at(1, 9) == 9, "lines: between, before and after their points");
  }

  // The limits, and the first voice.
  {
    Voice v = base();
    v.age = std::numeric_limits<float>::quiet_NaN(), v.rough = 7;
    const Voice s = sanitized(v);
    expect(s.age == 0 && s.rough == 1, "limits: no number is the default, too much is the most");
    Character wild;
    wild.size = curve({{0, 40}, {1, -3}}), wild.breath = curve({{0, 9}, {1, -9}}), wild.rough = curve({{0, -5}, {1, 50}});
    bool fine = true;
    for (float f : vowel(v, 2.0, wild)) fine = fine && std::isfinite(f) && std::fabs(f) <= 0.8911f;
    expect(fine, "limits: wild lines stay within the voice's range and the peak");
    Voice one = base();
    one.engine = 1;
    Voice two = one;
    two.age = 1, two.rough = 1;
    expect(renderWords("hello there", one).samples == renderWords("hello there", two).samples, "the first voice does not know age and roughness");
  }
  return finish();
}
