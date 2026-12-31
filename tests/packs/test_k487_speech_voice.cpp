// Gridline - K-487 phase 3: Speech engine 2's voice (core/SpeechSynth.h), by measurement:
//   vowels stand where they should; no clicks; next to nothing folds back; a word is as loud in any sentence, a voice as loud as
//   another; P T K are silent and then breathe; S is higher than SH; a question ends higher; pitch marks are in tune; every rate,
//   speed, length and text gives sensible samples.
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include <vector>
#include "../Check.h"
#include "../Hermetic.h"
#include "core/Speech.h"
#include "core/SpeechFront.h"
#include "core/SpeechSynth.h"

using namespace gl;
namespace front = gl::speech::front;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kSr = 44100;

speech::Voice voice(const char* name = "Narrator") {
  speech::Voice v = *speech::findVoice(name);
  v.engine = 2;
  return v;
}
// "AA:150 T:80 AA:150": sounds of a given length (ms), every vowel stressed, flat
speech::Rendered say(const std::string& s, const speech::Voice& v, int sr = kSr) {
  front::Said w;
  w.text = "x";
  size_t a = 0;
  while (a < s.size()) {
    size_t b = s.find(' ', a);
    if (b == std::string::npos) b = s.size();
    const std::string one = s.substr(a, b - a);
    const size_t c = one.find(':');
    front::Sound x;
    x.name = one.substr(0, c), x.seconds = std::atof(one.c_str() + c + 1) / 1000.0;
    x.stress = front::isVowel(x.name) ? 1 : 0, x.syllable = true;
    w.sounds.push_back(x);
    a = b + 1;
  }
  front::Utterance u;
  u.words.push_back(w);
  return speech::synth::render(u, v, sr);
}
size_t at(double seconds, int sr = kSr) { return static_cast<size_t>((seconds + 0.012) * sr); }  // the first sound starts 12 ms in
double db(double x) { return 20 * std::log10(std::max(x, 1e-9)); }
double rms(const std::vector<float>& x, size_t a, size_t b) {
  double s = 0;
  b = std::min(b, x.size());
  for (size_t i = a; i < b; ++i) s += static_cast<double>(x[i]) * x[i];
  return b > a ? std::sqrt(s / static_cast<double>(b - a)) : 0;
}
double part(const std::vector<float>& x, size_t a, size_t n, double f) {  // how much of one frequency
  std::complex<double> s = 0;
  double w = 0;
  for (size_t i = 0; i < n && a + i < x.size(); ++i) {
    const double h = 0.5 - 0.5 * std::cos(2 * kPi * (static_cast<double>(i) + 0.5) / static_cast<double>(n));
    s += static_cast<double>(x[a + i]) * h * std::polar(1.0, -2 * kPi * f * static_cast<double>(i) / kSr);
    w += h;
  }
  return std::abs(s) / w * 2;
}
// The middle of a sound's energy (Hz)
double centre(const std::vector<float>& x, size_t a, size_t n) {
  double e = 0, m = 0;
  for (double f = 300; f < 12000; f += 100) {
    const double p = part(x, a, n, f);
    e += p * p, m += p * p * f;
  }
  return m / e;
}

// Resonances: linear prediction on the sound brought down to about 11 kHz, then the peaks of its envelope.
std::vector<double> peaks(const std::vector<float>& x, size_t a, size_t b) {
  constexpr int k = 4, order = 12;
  std::vector<double> d;
  for (size_t i = a; i + 64 < b; i += k) {
    double s = 0, w = 0;
    for (int j = -32; j <= 32; ++j) {
      const double c = 0.9 / k, h = (j ? std::sin(kPi * c * j) / (kPi * j) : c) * (0.5 + 0.5 * std::cos(kPi * j / 33.0));
      s += h * static_cast<double>(x[static_cast<size_t>(static_cast<long>(i) + j)]), w += h;
    }
    d.push_back(s / w);
  }
  for (size_t i = d.size(); i-- > 1;) d[i] -= 0.97 * d[i - 1];
  const size_t n = d.size();
  for (size_t i = 0; i < n; ++i) d[i] *= 0.54 - 0.46 * std::cos(2 * kPi * static_cast<double>(i) / static_cast<double>(n - 1));
  std::vector<double> r(order + 1, 0.0), c(order + 1, 0.0);
  for (size_t l = 0; l <= order; ++l)
    for (size_t i = l; i < n; ++i) r[l] += d[i] * d[i - l];
  double e = r[0];
  c[0] = 1;
  for (size_t i = 1; i <= order; ++i) {
    double g = r[i];
    for (size_t j = 1; j < i; ++j) g += c[j] * r[i - j];
    g = -g / e;
    std::vector<double> o = c;
    for (size_t j = 1; j < i; ++j) c[j] = o[j] + g * o[i - j];
    c[i] = g, e *= 1 - g * g;
  }
  const double sr = static_cast<double>(kSr) / k;
  const auto env = [&](double f) {
    std::complex<double> s = 0;
    for (size_t j = 0; j <= order; ++j) s += c[j] * std::polar(1.0, -2 * kPi * f * static_cast<double>(j) / sr);
    return 1 / std::abs(s);
  };
  std::vector<double> out;
  for (double f = 180; f < 4000; f += 5)
    if (env(f) > env(f - 5) && env(f) >= env(f + 5)) out.push_back(f);
  return out;
}

// A click: one step far above the steps round it, 5 ms, half a millisecond and two samples either side. The near ones are what set it
// apart from the throat's own pulse, whose steep side is a dozen samples wide, from a hiss that a robot's ring switches on and off,
// and from the noise of a K as it opens;
// test_k487_speech_base.cpp's rule counts those too.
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

void testVowels() {
  struct Case {
    const char* name;
    double f1, f2, f3, where;  // where: the part of the sound to look at
  };
  // General American, a man's voice; a diphthong at its start and near its end
  const Case cases[] = {{"IY", 290, 2280, 2960, .5}, {"IH", 410, 1950, 2560, .5}, {"EH", 560, 1790, 2500, .5}, {"AE", 690, 1690, 2430, .5}, {"AA", 730, 1110, 2470, .5}, {"AO", 590, 870, 2450, .5},
                        {"UH", 450, 1070, 2260, .5}, {"UW", 320, 960, 2250, .5}, {"AH", 630, 1210, 2420, .5}, {"ER", 480, 1340, 1680, .5}, {"EY", 490, 1930, 2540, .25}, {"EY", 340, 2210, 2800, .85},
                        {"OW", 540, 980, 2380, .25}, {"OW", 370, 830, 2300, .85}, {"AY", 720, 1200, 2470, .25}, {"AY", 390, 2030, 2620, .85}, {"AW", 720, 1290, 2450, .25}, {"AW", 430, 900, 2330, .85},
                        {"OY", 530, 850, 2400, .25}, {"OY", 390, 1980, 2560, .85}};
  speech::Voice v = voice();
  v.pitch = 90;
  for (const Case& c : cases) {
    const auto r = say(std::string(c.name) + ":600", v);
    const auto p = peaks(r.samples, at(0.6 * c.where - 0.04), at(0.6 * c.where + 0.04));
    const auto near = [&](double f) {
      double best = 1e9;
      for (double x : p) best = std::fabs(x - f) < std::fabs(best - f) ? x : best;
      return best;
    };
    const double a = near(c.f1), b = near(c.f2), d = near(c.f3);
    const bool ok = std::fabs(a / c.f1 - 1) < 0.12 && std::fabs(b / c.f2 - 1) < 0.10 && std::fabs(d / c.f3 - 1) < 0.10;
    if (!ok) std::printf("  %s: %.0f %.0f %.0f, not %.0f %.0f %.0f\n", c.name, a, b, d, c.f1, c.f2, c.f3);
    expect(ok, (std::string("vowels: ") + c.name + (c.where < .5 ? " (start)" : c.where > .5 ? " (end)" : "")).c_str());
  }
}

const char* const kPhrases[] = {"Hello, I am Gridline.", "Turn the volume up and let the bass drop!", "She sells fresh fish by the shore. Is it ready?", "A big dog kept my paper cup, Jack took it back.", "one two three four five six seven eight"};

// Written after the click rule was final and first said with it then: 1 click in 405 (Robot, "Scratch the record backwards.": a step
// of 0.03 inside the noise of the K as it opens). The number allowed may only shrink.
constexpr int kFreshClicks = 1;
const char* const kFresh[] = {
    "The kettle boils on a quiet Monday morning.", "Bring your own cables, please.", "How many tracks can you hear at once?",
    "Zigzag patterns cover the old brick wall.", "Push the button twice, then wait.", "My neighbour plays the cello at midnight!",
    "Fresh coffee, black as ink.", "Who left the window open?", "Thirty-three thirsty thieves thought they thrilled the throne.",
    "Peter packed a picnic for the park.", "The judge chose a cheap orange jacket.", "Cut the kick at bar 17.", "Loud, louder, loudest!",
    "We were away a year ago.", "Every evening the owls argue above us.", "Six slick snakes slide past.", "Did Kate take the bucket back?",
    "Green goblins guard the garden gate.", "A thousand tiny drums, all out of time.", "Snap, crackle and crash.",
    "Tomorrow it will rain for 5 hours.", "Nobody knows the name of that song.", "Vivid violet velvet vests.", "Stop! Go. Stop! Go.",
    "The robot is polite, but it cannot dance.", "Measure twice; the vision is usually unclear.", "He hopped over her heavy hat.",
    "Around the world in 80 beats.", "Texts, asks, and lengths are hard to say.", "Buy a big blue balloon by the bridge.",
    "Dust gathers on the vinyl.", "Tape hiss, vinyl crackle, room tone.", "Please turn it down a little.", "Is the solo in A minor or C major?",
    "Quick, quack, quote.", "The engineer pushed every fader to 100%.", "Yes. No. Maybe.", "Young musicians use unusual instruments.",
    "Scratch the record backwards.", "Lightning strikes the tallest tree.", "I owe you an ice cream.", "Which switch is which?",
    "Black tickets, back pocket, take care.", "The final chord fades into nothing.", "Good night, and thank you for listening.",
};
void testFreshPhrases() {
  int n = 0, said = 0;
  for (const speech::Voice& b : speech::voices())
    for (const char* t : kFresh) {
      speech::Voice v = b;
      v.engine = 2;
      n += clicks(speech::render(t, v)), ++said;
    }
  std::printf("# phrases the click rule was not made with: %d clicks in %d\n", n, said);
  expect(said == 405 && n <= kFreshClicks, "clicks: no more than before in phrases the rule was not made with");
}

void testLevelsAndClicks() {
  int total = 0;
  double lo = 99, hi = -99, top = 0;
  for (const speech::Voice& b : speech::voices())
    for (const char* t : kPhrases) {
      speech::Voice v = b;
      v.engine = 2;
      const auto s = speech::render(t, v);
      const int c = clicks(s);
      if (c) std::printf("  %s: %d clicks in \"%s\"\n", b.name.c_str(), c, t);
      total += c;
      for (float x : s) top = std::max(top, std::fabs(static_cast<double>(x)));
      double e = 0;
      size_t n = 0;
      for (size_t i = 0; i + 2205 < s.size(); i += 2205)
        if (const double r = rms(s, i, i + 2205); r > 0.02) e += r * r, ++n;
      const double l = 10 * std::log10(e / static_cast<double>(std::max<size_t>(1, n)));
      lo = std::min(lo, l), hi = std::max(hi, l);
    }
  std::printf("# levels %.1f .. %.1f dB (spread %.1f), peak %.2f dB, clicks %d in %zu phrases\n", lo, hi, hi - lo, db(top), total, speech::voices().size() * 5);
  expect(total == 0, "clicks: none, in any voice");
  expect(top <= speech::synth::kPeak + 1e-4, "levels: nothing above -1 dB");
  expect(hi - lo < 4.5, "levels: voices and phrases are close together");
  int seen = 0, old = 0;
  for (const speech::Voice& b : speech::voices()) {
    speech::Voice v = b;
    for (const char* t : kPhrases) old += clicks(speech::render(t, v));
    v.engine = 2;
    const auto s = speech::render(kPhrases[0], v);
    for (size_t k = 1; k <= 10; ++k) {
      auto cut = s;
      const size_t from = s.size() * k / 11;
      for (size_t i = from; i < s.size(); ++i) cut[i] += s[from] > s[from - 1] ? 0.2f : -0.2f;
      seen += clicks(cut) > 0;
    }
  }
  std::printf("# (engine 1 has %d clicks in these phrases by the same rule; of 90 steps put in, it sees %d)\n", old, seen);
  expect(seen >= 80, "(the detector sees a click)");
  // the same word in two sentences
  const speech::Voice v = voice();
  const auto word = [&](const std::string& text, size_t k) {
    const auto r = speech::renderWords(text, v);
    return db(rms(r.samples, static_cast<size_t>(r.wordStarts[k]), k + 1 < r.wordStarts.size() ? static_cast<size_t>(r.wordStarts[k + 1]) : r.samples.size()));
  };
  const double a = word("a yellow house", 1), b = word("a yellow house. Ask Jack about that fat cat!", 1);
  if (std::fabs(a - b) > 0.5) std::printf("  %.2f %.2f\n", a, b);
  expect(std::fabs(a - b) < 0.5, "levels: a word is as loud whatever else is said");
}

void testFoldback() {
  // A steady robot vowel whose period is a whole number of samples in the window: all that is not a harmonic is wrong.
  for (double periods : {15.0, 41.0, 93.0}) {
    speech::Voice v = voice("Robot");
    const size_t n = 6300;
    v.pitch = static_cast<float>(periods * kSr / static_cast<double>(n)), v.ring = 0, v.vibrato = 0, v.style = speech::Style::Sing;
    const auto r = say("AE:600", v);
    const size_t a = at(0.15);
    double all = 0, right = 0;
    for (size_t k = 1; k < n / 2; ++k) {
      std::complex<double> s = 0;
      const std::complex<double> w = std::polar(1.0, -2 * kPi * static_cast<double>(k) / static_cast<double>(n));
      std::complex<double> p = 1;
      for (size_t i = 0; i < n; ++i) s += static_cast<double>(r.samples[a + i]) * p, p *= w;
      const double e = std::norm(s);
      all += e;
      if (k % static_cast<size_t>(periods) == 0) right += e;
    }
    const double wrong = 100 * std::sqrt(std::max(0.0, all - right) / all);
    std::printf("# %.0f Hz: %.3f %% beside the harmonics\n", static_cast<double>(v.pitch), wrong);
    expect(wrong < 0.5, "folding back: less than 0.5 %");
  }
}

void testConsonants() {
  const speech::Voice v = voice();
  for (const char* c : {"P", "T", "K"}) {
    const auto r = say(std::string("AA:150 ") + c + ":90 AA:150", v);
    const double shut = db(rms(r.samples, at(0.170), at(0.195))), open = db(rms(r.samples, at(0.05), at(0.10)));
    expect(shut < open - 35, (std::string("consonants: silence before ") + c).c_str());
    const double breath = db(rms(r.samples, at(0.236), at(0.256)));
    expect(breath > shut + 10 && breath < open - 6, (std::string("consonants: breath after ") + c).c_str());
  }
  for (const char* c : {"B", "D", "G"}) {
    const auto r = say(std::string("AA:150 ") + c + ":90 AA:150", v);
    const double shut = db(rms(r.samples, at(0.170), at(0.195))), open = db(rms(r.samples, at(0.05), at(0.10)));
    expect(shut < open - 12 && shut > open - 34, (std::string("consonants: a low hum in ") + c).c_str());
  }
  std::map<std::string, double> level, mid;
  for (const char* c : {"S", "SH", "F", "TH", "Z", "V", "M", "HH"}) {
    const auto r = say(std::string("AA:150 ") + c + ":150 AA:150", v);
    level[c] = db(rms(r.samples, at(0.19), at(0.26))) - db(rms(r.samples, at(0.05), at(0.10)));
    mid[c] = centre(r.samples, at(0.19), 2048);
  }
  std::printf("# S %.0f Hz, SH %.0f Hz\n", mid["S"], mid["SH"]);
  expect(mid["S"] > 5500 && mid["SH"] > 2500 && mid["SH"] < 4500, "consonants: S is high, SH lower");
  expect(level["S"] > -18 && level["S"] < -8 && level["SH"] > -18 && level["SH"] < -8, "consonants: S and SH are 8 to 18 dB under a vowel");
  expect(level["F"] < level["S"] - 6 && level["TH"] < level["S"] - 6 && level["F"] > -32, "consonants: F and TH are soft, not lost");
  expect(level["M"] > -10 && level["M"] < -3, "consonants: M hums");
  // where the mouth comes from tells B D G apart: F2 as the voice returns
  std::map<std::string, double> f2;
  for (const char* c : {"B", "D", "G"}) {
    const auto r = say(std::string("AA:200 ") + c + ":80 AA:250", v);
    const auto p = peaks(r.samples, at(0.281), at(0.311));
    double best = 0;
    for (double x : p)
      if (x > 850 && x < 2300 && best == 0) best = x;
    f2[c] = best;
  }
  if (!(f2["D"] > f2["B"] + 100)) std::printf("  F2: B %.0f, D %.0f, G %.0f\n", f2["B"], f2["D"], f2["G"]);
  expect(f2["D"] > f2["B"] + 100, "consonants: D comes from higher up than B");
}

double pitchAt(const std::vector<float>& x, size_t mid) {
  const size_t n = 1600;
  if (mid < n || mid + 2 * n > x.size()) return 0;
  double best = -1, lag = 0;
  for (size_t l = kSr / 500; l < kSr / 60; ++l) {
    double a = 0, b = 0, c = 0;
    for (size_t i = mid - n / 2; i < mid + n / 2; ++i) a += static_cast<double>(x[i]) * x[i + l], b += static_cast<double>(x[i]) * x[i], c += static_cast<double>(x[i + l]) * x[i + l];
    const double r = a / std::sqrt(b * c + 1e-12);
    if (r > best + 0.02) best = r, lag = static_cast<double>(l);
  }
  return lag > 0 ? kSr / lag : 0;
}
void testPitch() {
  speech::Voice v = voice("Singer");
  v.vibrato = 0, v.style = speech::Style::Sing;
  const auto r = speech::renderWords("la(0) la(4) la(7) la(12)", v);
  const double want[] = {0, 4, 7, 12};
  bool ok = r.wordStarts.size() == 4;
  for (size_t k = 0; ok && k < 4; ++k) {
    const size_t a = static_cast<size_t>(r.wordStarts[k]), b = k < 3 ? static_cast<size_t>(r.wordStarts[k + 1]) : r.samples.size();
    const double f = pitchAt(r.samples, a + (b - a) * 55 / 100), cents = 1200 * std::log2(f / (static_cast<double>(v.pitch) * std::pow(2, want[k] / 12)));
    if (std::fabs(cents) > 25) ok = false, std::printf("  mark %.0f: %.0f cents off\n", want[k], cents);
  }
  expect(ok, "pitch: pitch marks are in tune when singing (25 cents)");
  const speech::Voice n = voice();
  const auto last = [&](const char* t) {
    const auto x = speech::renderWords(t, n).samples;
    return pitchAt(x, x.size() - static_cast<size_t>(0.10 * kSr));
  };
  expect(last("Are you alone?") > last("You are alone.") * 1.25, "pitch: a question ends higher than a statement");
}

void testChoice() {
  const char* text = "In 2026, it is 3:45.";
  speech::Voice v = voice();
  const auto r = speech::renderWords(text, v);
  const auto p = speech::parse(text, 2);
  expect(p.words.size() == 5 && r.wordStarts.size() == 5 && p.words[1].text == "2026" && p.words[4].text == "3:45", "engine 2: a number is one word, with one start");
  bool rising = true;
  for (size_t k = 1; k < r.wordStarts.size(); ++k) rising = rising && r.wordStarts[k] > r.wordStarts[k - 1];
  expect(rising, "engine 2: the words start one after the other");
  v.engine = 1;
  expect(speech::renderWords(text, v).samples.size() != r.samples.size() && speech::parse(text, 1).words.size() == speech::parse(text).words.size(), "engine 1: still its own");
  expect(speech::Voice().engine == 1 && std::all_of(speech::voices().begin(), speech::voices().end(), [](const speech::Voice& x) { return x.engine == 1; }), "engine 1: what every voice had stays");
  v.engine = 77;
  expect(speech::sanitized(v).engine == 1, "an unknown engine is the first");
}

void testAnything() {
  const speech::Voice v = voice();
  const double base = rms(speech::render("A yellow house on the hill.", v), 4000, 60000);
  bool same = true;
  for (int sr : {8000, 11025, 16000, 22050, 48000, 88200, 96000, 192000}) {
    const auto x = speech::render("A yellow house on the hill.", v, sr);
    const double k = static_cast<double>(sr) / kSr, r = rms(x, static_cast<size_t>(4000 * k), static_cast<size_t>(60000 * k));
    if (std::fabs(db(r) - db(base)) > 1.0) same = false, std::printf("  %d Hz: %.1f dB\n", sr, db(r) - db(base));
  }
  expect(same, "rates: as loud at 8 as at 192 kHz (1 dB)");
  const auto one = speech::render("This is the speed of speech", v).size();
  bool speed = true;
  for (float s : {0.5f, 0.75f, 1.5f, 2.0f}) {
    speech::Voice w = v;
    w.speed = s;
    const double t = static_cast<double>(speech::render("This is the speed of speech", w).size()) - 0.042 * kSr, o = static_cast<double>(one) - 0.042 * kSr;
    if (std::fabs(t * static_cast<double>(s) / o - 1) > 0.01) speed = false, std::printf("  speed %.2f: %.3f\n", static_cast<double>(s), t * static_cast<double>(s) / o);
  }
  expect(speed, "speed: twice as fast is half as long");
  const auto cut = speech::renderWords("one two three four five six seven eight nine ten", v, kSr, 1.0);
  expect(cut.samples.size() == static_cast<size_t>(kSr) && std::fabs(static_cast<double>(cut.samples.back())) < 0.002 && cut.wordStarts.back() == kSr, "length: cut short, it fades out");
  expect(speech::render("", v).empty() && speech::render("...", v).empty() && speech::render("one", v, 500).empty() && speech::render("one", v, kSr, 0).empty(), "nothing to say, no samples");

  std::mt19937 rng(77);
  const std::string some = "abe tio'(1)(-2.5)( ).,:!?_-\n0912$%&[]AH1xshngrw\xC3\xA9";
  bool finite = true, held = true, again = true;
  for (int round = 0; round < 120; ++round) {
    std::string t;
    for (size_t i = rng() % 30; i-- > 0;) t += round % 3 == 0 ? static_cast<char>(rng() & 0xFF) : some[rng() % some.size()];
    speech::Voice w = v;
    const auto f = [&](float lo, float hi) { return lo + (hi - lo) * static_cast<float>(rng() % 1001) / 1000.0f; };
    w.pitch = f(20, 2000), w.intonation = f(0, 1), w.speed = f(0.25f, 4), w.formant = f(0.5f, 2), w.breath = f(0, 1), w.vibrato = f(0, 2), w.robot = f(0, 1), w.ring = f(0, 2000);
    w.style = static_cast<speech::Style>(rng() % 3);
    const int sr = round % 2 ? kSr : 1000 + static_cast<int>(rng() % 60000);
    const auto r = speech::renderWords(t, w, sr, 4.0);
    for (float x : r.samples) finite = finite && std::isfinite(x), held = held && std::fabs(static_cast<double>(x)) <= speech::synth::kPeak + 1e-4;
    again = again && speech::parse(t, 2).words.size() == r.wordStarts.size() && speech::renderWords(t, w, sr, 4.0).samples == r.samples;
  }
  expect(finite && held, "any text, any voice: finite and never above the peak");
  expect(again, "any text, any voice: one start per word, and the same twice");
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k487_speech_voice");
  testVowels();
  testLevelsAndClicks();
  testFreshPhrases();
  testFoldback();
  testConsonants();
  testPitch();
  testChoice();
  testAnything();
  return finish();
}
