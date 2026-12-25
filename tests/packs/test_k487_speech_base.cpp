// Gridline - K-487 phase 1: what the Speech engine does today, measured, so every later change is seen.
//   - Engine 1 is kept: the made file of every voice and style is the same, byte for byte (a hash on Linux, where it was
//     recorded; lengths, word starts and levels everywhere). tests/fixtures/k487_engine1.tsv, written once with
//     GL_K487_GOLDEN_WRITE=<file>.
//   - Spelling to sounds: our own list of 313 common words (tests/fixtures/k487_words.tsv). The counts are floors:
//     raise them when the rules get better, never lower them.
//   - Clicks and the spread of loudness between voices and phrases: ceilings, the same way.
//   - Vowels sit on their formants, speed does what it says, and any bytes at all give finite sound.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>
#include "../Check.h"
#include "../Hermetic.h"
#include "core/Speech.h"
#include "K487Words.h"

using namespace gl;

namespace {

constexpr int kSr = 44100;
// Today's figures (12-22, engine 1): floors for what is right, ceilings for what is wrong.
constexpr size_t kWordsRight = 156;
constexpr double kSoundsWrong = 22.3, kSpreadDb = 4.6;
constexpr int kClicks = 100;
const char* const kStyles[] = {"natural", "sing", "random"};
const char* const kTexts[] = {"Hello, I am Gridline.", "Do(0) re(2) mi(4), the ship is_on time!", "Six quiet machines: 2026? Yes\nstop"};

uint64_t fnv(const std::vector<uint8_t>& b) {
  uint64_t h = 14695981039346656037ull;
  for (uint8_t c : b) h = (h ^ c) * 1099511628211ull;
  return h;
}

double rms(const std::vector<float>& v, size_t a, size_t b) {
  double e = 0;
  for (size_t i = a; i < b; ++i) e += static_cast<double>(v[i]) * v[i];
  return b > a ? std::sqrt(e / static_cast<double>(b - a)) : 0.0;
}
double db(double x) { return 20.0 * std::log10(std::max(x, 1e-9)); }

// The level of the speech itself: the 20 ms blocks within 25 dB of the loudest one.
double activeLevel(const std::vector<float>& v) {
  const size_t n = static_cast<size_t>(kSr / 50);
  std::vector<double> e;
  for (size_t i = 0; i + n <= v.size(); i += n) e.push_back(rms(v, i, i + n));
  double top = 0, sum = 0;
  for (double x : e) top = std::max(top, x);
  size_t k = 0;
  for (double x : e)
    if (x > top * 0.0562) sum += x * x, ++k;
  return db(k ? std::sqrt(sum / static_cast<double>(k)) : 0.0);
}

// A click: one step from sample to sample far above the steps round it (5 ms either side).
int clicks(const std::vector<float>& v) {
  const size_t w = static_cast<size_t>(kSr / 200);
  int n = 0;
  size_t last = 0;
  std::vector<double> d(v.size(), 0.0), sum(v.size() + 1, 0.0);
  for (size_t i = 1; i < v.size(); ++i) d[i] = std::fabs(static_cast<double>(v[i]) - v[i - 1]);
  for (size_t i = 0; i < v.size(); ++i) sum[i + 1] = sum[i] + d[i];
  for (size_t i = w; i + w < v.size(); ++i) {
    const double around = (sum[i + w] - sum[i - w] - d[i]) / static_cast<double>(2 * w - 1);
    if (d[i] > 0.03 && d[i] > 8.0 * around && (!last || i - last > w)) ++n, last = i;
  }
  return n;
}

// ---- engine 1 as it is --------------------------------------------------------------------------------------------
struct Row {
  uint64_t hash = 0;
  std::vector<double> num;  // samples, then per word its start and level (dB)
};
Row measure(const std::string& text, const speech::Voice& v) {
  const speech::Rendered r = speech::renderWords(text, v, kSr);
  Row o;
  o.hash = fnv(speech::wavWithWords(r, speech::parse(text).words, kSr, "speech"));
  o.num.push_back(static_cast<double>(r.samples.size()));
  for (size_t k = 0; k < r.wordStarts.size(); ++k) {
    const size_t a = static_cast<size_t>(r.wordStarts[k]);
    const size_t b = k + 1 < r.wordStarts.size() ? static_cast<size_t>(r.wordStarts[k + 1]) : r.samples.size();
    o.num.push_back(static_cast<double>(a));
    o.num.push_back(db(rms(r.samples, a, b)));
  }
  return o;
}

void testEngine1() {
  std::map<std::string, Row> now;
  for (const speech::Voice& base : speech::voices())
    for (const char* st : kStyles)
      for (size_t t = 0; t < 3; ++t) {
        speech::Voice v = base;
        v.style = speech::styleFromId(st);
        now[base.name + "/" + st + "/" + std::to_string(t)] = measure(kTexts[t], v);
      }
  if (const char* to = std::getenv("GL_K487_GOLDEN_WRITE")) {
    std::ofstream f(to);
    f << "# Gridline - K-487: Speech engine 1, voice/style/text: the made file's hash, samples, then each word's start and level (dB)\n";
    for (const auto& [k, r] : now) {
      char h[32];
      std::snprintf(h, sizeof h, "%016llx", static_cast<unsigned long long>(r.hash));
      f << k << "\t" << h;
      for (size_t i = 0; i < r.num.size(); ++i) {
        char b[32];
        std::snprintf(b, sizeof b, i == 0 || i % 2 == 1 ? "\t%.0f" : "\t%.2f", r.num[i]);
        f << b;
      }
      f << "\n";
    }
    std::printf("# written: %s\n", to);
    return;
  }
  std::ifstream f("tests/fixtures/k487_engine1.tsv");
  std::string line;
  size_t rows = 0, hashOff = 0, numOff = 0;
  while (std::getline(f, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::stringstream ss(line);
    std::string key, h, x;
    std::getline(ss, key, '\t');
    std::getline(ss, h, '\t');
    std::vector<double> num;
    while (std::getline(ss, x, '\t')) num.push_back(std::atof(x.c_str()));
    ++rows;
    const Row& r = now[key];
    bool same = num.size() == r.num.size();
    for (size_t i = 0; same && i < num.size(); ++i) same = std::fabs(num[i] - r.num[i]) <= (i == 0 || i % 2 == 1 ? 0.5 : 0.2);
    if (!same) std::printf("  %s: length, word starts or levels differ\n", key.c_str()), ++numOff;
    if (std::strtoull(h.c_str(), nullptr, 16) != r.hash) {
      if (++hashOff <= 5) std::printf("  %s: the file differs\n", key.c_str());
    }
  }
  expect(rows == now.size() && rows == 81, "engine 1: every voice, style and text is recorded (81)");
  expect(numOff == 0, "engine 1: lengths, word starts and levels are as recorded");
#if defined(__linux__) && defined(__x86_64__)
  expect(hashOff == 0, "engine 1: every made file is the same, byte for byte");
#else
  std::printf("# files that differ from the Linux ones: %zu of %zu (the maths library rounds differently; not checked here)\n", hashOff, rows);
#endif
}

// ---- spelling to sounds --------------------------------------------------------------------------------------------
// The engine's names for a sound beside the list's: H is HH; T SH and D ZH are the one sounds CH and JH.
std::vector<std::string> spoken(const std::string& word) {
  std::vector<std::string> o;
  for (const std::string& p : speech::phonemes(word)) {
    if (p == "H") o.push_back("HH");
    else if (p == "SH" && !o.empty() && o.back() == "T") o.back() = "CH";
    else if (p == "ZH" && !o.empty() && o.back() == "D") o.back() = "JH";
    else o.push_back(p);
  }
  return o;
}
void testSpelling() {
  const k487::Score s = k487::score("tests/fixtures/k487_words.tsv", spoken), h = k487::score("tests/fixtures/k487_heldout.tsv", spoken);
  std::printf("# spelling: %zu of %zu words right, sounds wrong %.1f %%; the held-out list: %zu of %zu, %.1f %%\n", s.right, s.words, s.wrong, h.right, h.words, h.wrong);
  expect(s.words == 313, "spelling: the whole list is read");
  expect(s.right >= kWordsRight, "spelling: no fewer words right than before");
  expect(s.wrong <= kSoundsWrong, "spelling: no more sounds wrong than before");
}

// ---- the sound -----------------------------------------------------------------------------------------------------
void testLevelsAndClicks() {
  double lo = 99, hi = -99;
  int total = 0;
  for (const speech::Voice& v : speech::voices())
    for (const char* text : kTexts) {
      const auto s = speech::render(text, v, kSr);
      const double l = activeLevel(s);
      lo = std::min(lo, l), hi = std::max(hi, l);
      total += clicks(s);
    }
  std::printf("# levels %.1f .. %.1f dB (spread %.1f), clicks %d in %zu phrases\n", lo, hi, hi - lo, total, speech::voices().size() * 3);
  expect(hi - lo <= kSpreadDb, "levels: voices and phrases are no further apart than before");
  expect(total <= kClicks, "clicks: no more than before");
  // the detectors see what they are for
  auto s = speech::render("aaaa", speech::voices()[0], kSr);
  const int before = clicks(s);
  s[s.size() / 2] += 0.5f;
  expect(clicks(s) > before, "(the click detector sees a click)");
}

// The strength of one frequency over the middle of a steady vowel.
double tone(const std::vector<float>& v, double hz) {
  const size_t n = 8820, a = (v.size() - n) / 2;  // 200 ms
  double re = 0, im = 0;
  for (size_t i = 0; i < n; ++i) {
    const double w = 0.5 - 0.5 * std::cos(2 * 3.14159265358979 * static_cast<double>(i) / static_cast<double>(n)), x = w * v[a + i];
    const double ph = 2 * 3.14159265358979 * hz * static_cast<double>(i) / kSr;
    re += x * std::cos(ph), im += x * std::sin(ph);
  }
  return std::sqrt(re * re + im * im);
}
void testVowels() {
  speech::Voice v = *speech::findVoice("Narrator");
  v.pitch = 100, v.intonation = 0, v.breath = 0, v.style = speech::Style::Sing;
  struct V {
    const char* text;
    const char* ph;
    double f2, f3;
  };
  for (const V& c : {V{"aaaa", "AE", 1720, 2410}, V{"eeeeeeee", "IY", 2290, 3010}, V{"iiiiii", "IH", 1990, 2550}, V{"uuuuuu", "AH", 1190, 2390}}) {
    const auto ph = speech::phonemes(c.text);
    const auto s = speech::render(c.text, v, kSr);
    bool one = !ph.empty();
    for (const auto& p : ph) one = one && p == c.ph;
    double found[2] = {0, 0};
    const double want[2] = {c.f2, c.f3};
    for (int k = 0; k < 2; ++k) {
      double top = 0;
      for (double hz = std::round((want[k] - 300) / 100) * 100; hz <= want[k] + 300; hz += 100)
        if (const double t = tone(s, hz); t > top) top = t, found[k] = hz;
    }
    const std::string name = std::string("vowel ") + c.ph + ": F2 and F3 within a harmonic of where they belong";
    if (std::fabs(found[0] - c.f2) > 100 || std::fabs(found[1] - c.f3) > 100)
      std::printf("  %s: F2 %.0f (%.0f), F3 %.0f (%.0f), one sound %d\n", c.ph, found[0], c.f2, found[1], c.f3, one ? 1 : 0);
    expect(one && std::fabs(found[0] - c.f2) <= 100 && std::fabs(found[1] - c.f3) <= 100, name.c_str());
  }
}

void testSpeed() {
  const speech::Voice& base = *speech::findVoice("Narrator");
  const double tail = 0.05;
  const double one = static_cast<double>(speech::render(kTexts[0], base, kSr).size()) / kSr - tail;
  for (float sp : {0.25f, 0.5f, 2.0f, 4.0f}) {
    speech::Voice v = base;
    v.speed = sp;
    const double t = static_cast<double>(speech::render(kTexts[0], v, kSr).size()) / kSr - tail;
    char tag[96];
    std::snprintf(tag, sizeof tag, "speed %.2f: the speech takes 1/%.2f of the time", static_cast<double>(sp), static_cast<double>(sp));
    expect(std::fabs(t * static_cast<double>(sp) / one - 1.0) < 0.02, tag);
  }
}

// Any bytes at all: the words and marks lie inside the text in order, and the sound is finite.
void testAnyBytes() {
  std::mt19937 rng(487);
  const std::string some = "ab e(1)(-2.5)( ).,!?_-\n09x\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80((";
  bool inside = true, finite = true, same = true;
  for (int round = 0; round < 300; ++round) {
    std::string t;
    const size_t n = rng() % 40;
    for (size_t i = 0; i < n; ++i) t += round % 3 == 0 ? static_cast<char>(rng() & 0xFF) : some[rng() % some.size()];
    const speech::Parsed p = speech::parse(t);
    size_t at = 0;
    for (const auto& w : p.words) inside = inside && w.begin >= at && w.end > w.begin && w.end <= t.size(), at = w.end;
    for (const auto& m : p.marks) inside = inside && m.begin < m.end && m.end <= t.size() && std::isfinite(m.semis);
    const speech::Voice& v = speech::voices()[static_cast<size_t>(round) % speech::voices().size()];
    const auto r = speech::renderWords(t, v, 8000, 2.0);
    for (float x : r.samples) finite = finite && std::isfinite(x);
    same = same && r.wordStarts.size() == p.words.size() && speech::renderWords(t, v, 8000, 2.0).samples == r.samples;
  }
  expect(inside, "any bytes: words and marks lie inside the text, in order");
  expect(finite, "any bytes: the sound is finite");
  expect(same, "any bytes: one start per word, and the same text sounds the same twice");
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k487_speech_base");
  testEngine1();
  testSpelling();
  testLevelsAndClicks();
  testVowels();
  testSpeed();
  testAnyBytes();
  return finish();
}
