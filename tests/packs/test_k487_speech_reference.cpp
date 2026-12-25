// Gridline - K-487 phase 4.0: the nine phrases of the listening page of phase 3 are the reference for the new voice (engine 2):
// a later change may make it better, not worse. Held here, for every phrase:
//   length, level, the floor between the words, clicks;
//   clearness: how alike the loudness of eight bands runs over time to the page's own (an even correlation, as the published
//     measures of intelligibility take it; 1 is the same);
//   colour: how far the eight bands' own levels moved (dB);
//   contrast: how much the voice's loudness moves at the pace of syllables (what mumbling and echo take away).
// The figures come from the renders behind the page (commit 93016cf28), the margins stand beside them. Six renders made worse
// on purpose show that each measure sees its fault. No sound files: `--print` writes the table anew (only with the user's word).
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <type_traits>
#include <vector>
#include "../Check.h"
#include "../Hermetic.h"
#include "core/Speech.h"
#include "core/SpeechSynthInside.h"

using namespace gl;

namespace {

// A mouth position starts at 0. The glides and consonants never set where they go (Phone::b), and the voice asks for it: left
// unset, the compiler and its options decided how W, Y, R and L sounded.
static_assert(!std::is_trivially_default_constructible_v<speech::synth::inside::Target>, "Target starts with a value");

constexpr int kSr = 44100;
constexpr double kPi = 3.14159265358979323846;
constexpr size_t kBands = 8, kHop = 1764;  // 40 ms
constexpr double kEdges[kBands + 1] = {100, 300, 600, 1000, 1600, 2500, 3800, 5800, 9500};  // Hz

using Frame = std::array<double, kBands>;
struct Measured {
  double seconds = 0, level = 0, floor = 0, contrast = 0;
  std::vector<Frame> bands;  // dB, every 40 ms
};

double db(double x) { return 10 * std::log10(std::max(x, 1e-12)); }

void fft(std::vector<std::complex<double>>& a) {
  const size_t n = a.size();
  for (size_t i = 1, j = 0; i < n; ++i) {
    size_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(a[i], a[j]);
  }
  for (size_t len = 2; len <= n; len <<= 1) {
    const std::complex<double> w = std::polar(1.0, -2 * kPi / static_cast<double>(len));
    for (size_t i = 0; i < n; i += len) {
      std::complex<double> k = 1;
      for (size_t j = 0; j < len / 2; ++j, k *= w) {
        const std::complex<double> u = a[i + j], v = a[i + j + len / 2] * k;
        a[i + j] = u + v, a[i + j + len / 2] = u - v;
      }
    }
  }
}

Measured measure(const std::vector<float>& x) {
  Measured m;
  m.seconds = static_cast<double>(x.size()) / kSr;
  // the loudness of 10 ms at a time: its middle over what is spoken, and the quietest twentieth
  std::vector<double> e;
  for (size_t i = 0; i + 441 <= x.size(); i += 441) {
    double s = 0;
    for (size_t j = 0; j < 441; ++j) s += static_cast<double>(x[i + j]) * x[i + j];
    e.push_back(s / 441);
  }
  if (e.empty()) return m;
  double loud = 0;
  size_t n = 0;
  for (double v : e)
    if (v > 1e-4) loud += v, ++n;
  m.level = db(loud / static_cast<double>(std::max<size_t>(1, n)));
  std::vector<double> sorted = e;
  std::sort(sorted.begin(), sorted.end());
  m.floor = std::max(-90.0, db(sorted[sorted.size() / 20]));
  // movement of the loudness at 2 to 8 a second, against its mean
  double mean = 0, moves = 0;
  for (double v : e) mean += std::sqrt(v);
  mean /= static_cast<double>(e.size());
  for (double f = 2; f <= 8; f += 0.5) {
    std::complex<double> s = 0;
    for (size_t i = 0; i < e.size(); ++i) s += (std::sqrt(e[i]) - mean) * std::polar(1.0, -2 * kPi * f * static_cast<double>(i) * 0.01);
    moves += std::norm(s / static_cast<double>(e.size()));
  }
  m.contrast = std::sqrt(moves * m.seconds) / std::max(mean, 1e-9);
  constexpr size_t kN = 4096;
  std::vector<std::complex<double>> a(kN);
  for (size_t at = 0; at + kN <= x.size() + kHop; at += kHop) {
    for (size_t i = 0; i < kN; ++i) a[i] = (at + i < x.size() ? static_cast<double>(x[at + i]) : 0.0) * (0.5 - 0.5 * std::cos(2 * kPi * (static_cast<double>(i) + 0.5) / kN));
    fft(a);
    Frame f{};
    for (size_t b = 0; b < kBands; ++b)
      for (size_t k = static_cast<size_t>(kEdges[b] * kN / kSr); k < static_cast<size_t>(kEdges[b + 1] * kN / kSr); ++k) f[b] += std::norm(a[k]) * 4 / (static_cast<double>(kN) * kN);
    for (double& v : f) v = std::clamp(db(v), -96.0, 0.0);
    m.bands.push_back(f);
  }
  return m;
}

// The table's letters: a level each, 1.5 dB apart, 'A' = -96 dB (two rows of the alphabet and what follows it).
char letter(double d) { return static_cast<char>('0' + std::lround((d + 96) / 1.5)); }
double level(char c) { return static_cast<double>(c - '0') * 1.5 - 96; }

double alike(const std::vector<double>& a, const std::vector<double>& b) {
  double ma = 0, mb = 0, ab = 0, aa = 0, bb = 0;
  for (size_t i = 0; i < a.size(); ++i) ma += a[i], mb += b[i];
  ma /= static_cast<double>(a.size()), mb /= static_cast<double>(a.size());
  for (size_t i = 0; i < a.size(); ++i) ab += (a[i] - ma) * (b[i] - mb), aa += (a[i] - ma) * (a[i] - ma), bb += (b[i] - mb) * (b[i] - mb);
  return aa * bb > 0 ? ab / std::sqrt(aa * bb) : 0;
}

struct Reference {
  const char* voice;
  const char* text;
  double seconds, level, floor, contrast;
  const char* bands;  // eight letters every 40 ms
};
#include "k487_speech_reference.inc"

// How much worse a phrase may get before this fails.
constexpr double kLength = 0.02;     // of its length
constexpr double kLevel = 1.0;       // dB, either way
constexpr double kFloor = 3.0;       // dB louder (a floor under -60 dB is quiet enough)
constexpr double kContrast = 0.90;   // of the page's
constexpr double kClear = 0.95;      // alikeness; a lone band may be at kClearBand
constexpr double kClearBand = 0.85;
constexpr double kColour = 2.0;      // dB on average over the bands

struct Verdict {
  std::string worse;  // what got worse, "" = nothing
  double clear = 1, clearBand = 1, colour = 0;
};
int clicks(const std::vector<float>& v);
Verdict judge(const Reference& r, const std::vector<float>& x, int clicksWere = 0) {
  Verdict v;
  const Measured m = measure(x);
  const size_t frames = std::min(m.bands.size(), std::strlen(r.bands) / kBands);
  if (std::fabs(m.seconds / r.seconds - 1) > kLength) v.worse += " length";
  if (std::fabs(m.level - r.level) > kLevel) v.worse += " level";
  if (m.floor > std::max(r.floor + kFloor, -60.0)) v.worse += " floor";
  if (m.contrast < r.contrast * kContrast) v.worse += " contrast";
  if (clicks(x) > clicksWere) v.worse += " clicks";
  if (frames < 10) {
    v.worse += " (too short)";
    return v;
  }
  double sum = 0, moved = 0;
  for (size_t b = 0; b < kBands; ++b) {
    std::vector<double> now, then;
    double n = 0, t = 0;
    for (size_t f = 0; f < frames; ++f) {
      now.push_back(std::max(m.bands[f][b], -80.0)), then.push_back(std::max(level(r.bands[f * kBands + b]), -80.0));
      n += std::pow(10, now.back() / 10), t += std::pow(10, then.back() / 10);
    }
    const double a = alike(now, then);
    sum += a, moved += std::fabs(db(n) - db(t));
    v.clearBand = std::min(v.clearBand, a);
  }
  v.clear = sum / kBands, v.colour = moved / kBands;
  if (v.clear < kClear || v.clearBand < kClearBand) v.worse += " clearness";
  if (v.colour > kColour) v.worse += " colour";
  return v;
}

// (the click rule of test_k487_speech_voice.cpp)
int clicks(const std::vector<float>& v) {
  const size_t w = static_cast<size_t>(kSr / 200), near = static_cast<size_t>(kSr / 2000);
  int n = 0;
  size_t last = 0;
  std::vector<double> d(v.size(), 0.0), sum(v.size() + 1, 0.0);
  for (size_t i = 1; i < v.size(); ++i) d[i] = std::fabs(static_cast<double>(v[i]) - v[i - 1]);
  for (size_t i = 0; i < v.size(); ++i) sum[i + 1] = sum[i] + d[i];
  for (size_t i = w; i + w < v.size(); ++i) {
    const double around = (sum[i + w] - sum[i - w] - d[i]) / static_cast<double>(2 * w - 1);
    const double beside = (sum[i + near + 1] - sum[i - near] - d[i]) / static_cast<double>(2 * near);
    if (d[i] > 0.03 && d[i] > 8.0 * around && d[i] > 5.0 * beside && d[i] > 3.0 * std::max({d[i - 2], d[i - 1], d[i + 1], d[i + 2]}) && (!last || i - last > w)) ++n, last = i;
  }
  return n;
}

speech::Voice voiceOf(const char* name) {
  speech::Voice v = *speech::findVoice(name);
  v.engine = 2;
  if (std::string(name) == "Singer") v.style = speech::Style::Sing;
  return v;
}

struct Phrase {
  const char* voice;
  const char* text;
};
const Phrase kPage[] = {{"Narrator", "Hello, I am Gridline. Turn the volume up, and let the bass drop."},
                        {"Narrator", "She sells fresh fish by the shore. Is it ready?"},
                        {"Narrator", "On May 3rd, 2026, the show starts at 3:45 and costs $12.50."},
                        {"Bright", "The melody floats over a warm piano, while the drums wait for the chorus."},
                        {"Deep", "Welcome to the orchestra of machines."},
                        {"Child", "Can I play with the synthesizer?"},
                        {"Whisper", "Listen closely. The night is quiet."},
                        {"Singer", "sing(0) a(2) long(4) low(7) song(4) for(2) me(0)"},
                        {"Robot", "One two three four, dance on the floor."}};

void print() {
  std::printf("// Written by test_k487_speech_reference --print. The renders behind the listening page of K-487 phase 3.\nconst Reference kReference[] = {\n");
  for (const Phrase& p : kPage) {
    const Measured m = measure(speech::render(p.text, voiceOf(p.voice)));
    std::printf("    {\"%s\", \"%s\", %.4f, %.2f, %.2f, %.4f,\n", p.voice, p.text, m.seconds, m.level, m.floor, m.contrast);
    std::string s;
    for (const Frame& f : m.bands)
      for (double d : f) {
        const char c = letter(d);
        if (c == '\\' || c == '"' || c == '?') s += '\\';
        s += c;
        if (s.size() >= 150 && s.back() != '\\') std::printf("     \"%s\"\n", s.c_str()), s.clear();
      }
    std::printf("     \"%s\"},\n", s.c_str());
  }
  std::printf("};\n");
}

}  // namespace

int main(int argc, char** argv) {
  gl::test::hermeticTestEnv("k487_speech_reference");
  if (argc > 1 && !std::strcmp(argv[1], "--print")) return print(), 0;
  expect(std::size(kReference) == std::size(kPage), "all nine phrases of the page");
  for (const Reference& r : kReference) {
    const auto x = speech::render(r.text, voiceOf(r.voice));
    const Verdict v = judge(r, x);
    std::printf("# %-8s alike %.3f (lowest band %.3f), colour %.2f dB, \"%s\"\n", r.voice, v.clear, v.clearBand, v.colour, r.text);
    expect(v.worse.empty(), (std::string(r.voice) + ", \"" + r.text + "\": no worse than on the page" + (v.worse.empty() ? "" : "; worse:" + v.worse)).c_str());
  }
  // Made worse on purpose, each in one way: does its measure see it?
  const Reference& r = kReference[1];
  const auto good = speech::render(r.text, voiceOf(r.voice));
  const auto sees = [&](const char* what, const char* measure, const std::vector<float>& x) {
    const Verdict v = judge(r, x);
    expect(v.worse.find(measure) != std::string::npos, (std::string("(seen: ") + what + ";" + v.worse + ")").c_str());
  };
  auto bad = good;
  std::mt19937 rng(5);
  for (float& s : bad) s += (static_cast<float>(rng()) / 4294967296.0f - 0.5f) * 0.008f;
  sees("a hiss at -53 dB", "floor", bad);
  bad = good;
  float hold = 0;
  for (float& s : bad) s = hold += (s - hold) * 0.25f;
  sees("muffled above 2 kHz", "colour", bad);
  bad = good;
  for (size_t i = 0; i < bad.size(); ++i)
    if (i >= 5292) bad[i] = 0.75f * good[i] + 0.6f * bad[i - 5292];
  sees("an echo that fills the gaps", "contrast", bad);
  bad = good;
  for (size_t i = bad.size() / 2; i < bad.size(); ++i) bad[i] += good[bad.size() / 2] > good[bad.size() / 2 - 1] ? 0.2f : -0.2f;
  sees("a step in the middle", "clicks", bad);
  bad = good;
  for (float& s : bad) s *= 0.8f;
  sees("2 dB softer", "level", bad);
  {  // other sounds at the same places, the same loudness
    const auto other = speech::render("Tea bells dress dish my the door. As at buddy?", voiceOf(r.voice));
    bad.assign(good.size(), 0.0f);
    for (size_t i = 0; i < bad.size() && i < other.size(); ++i) bad[i] = other[i];
    sees("another sentence of the same length", "clearness", bad);
  }
  return finish();
}
