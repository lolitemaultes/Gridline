// Gridline - 0.7.9 Speech fix: a full stop (". ! ?" or a new line) no longer breaks the speech. Every word
// of the dialog's own text is heard in every voice and style, on both sides of each full stop (its level,
// no long run of one value, the peak not a lone spike); voice settings that are not numbers, negative or
// far too large still give finite sound; a length or a sample rate that cannot be used gives nothing.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>
#include "../Check.h"
#include "../Hermetic.h"
#include "core/Speech.h"

using namespace gl;

namespace {

constexpr int kSr = 44100;
const char* const kStyles[] = {"natural", "sing", "random"};

bool allFinite(const std::vector<float>& v) {
  for (float x : v)
    if (!std::isfinite(x)) return false;
  return true;
}

double rms(const std::vector<float>& v, size_t a, size_t b) {
  double e = 0;
  for (size_t i = a; i < b; ++i) e += static_cast<double>(v[i]) * v[i];
  return b > a ? std::sqrt(e / static_cast<double>(b - a)) : 0.0;
}

// The longest run (seconds) over which the signal stays within a hair of one value: a stuck source.
double longestFlat(const std::vector<float>& v, size_t a, size_t b) {
  size_t best = 0, run = 0;
  for (size_t i = a + 1; i < b; ++i) {
    run = std::fabs(v[i] - v[i - 1]) < 1e-5f && std::fabs(v[i]) > 0.02f ? run + 1 : 0;
    best = std::max(best, run);
  }
  return static_cast<double>(best) / kSr;
}

// Every word: heard, centred, never stuck; the whole: finite, and its peak among the speech, not a spike.
void checkWords(const std::string& text, const speech::Voice& v, const std::string& tag) {
  const speech::Rendered r = speech::renderWords(text, v, kSr);
  const std::vector<float>& s = r.samples;
  const size_t nw = r.wordStarts.size();
  bool ok = !s.empty() && allFinite(s) && nw == speech::parse(text).words.size();
  double lo = 1e9, hi = 0, worstDc = 0, worstFlat = 0;
  for (size_t k = 0; ok && k < nw; ++k) {
    const size_t a = static_cast<size_t>(r.wordStarts[k]);
    const size_t b = k + 1 < nw ? static_cast<size_t>(r.wordStarts[k + 1]) : s.size();
    if (b <= a + 400 || b > s.size()) {
      ok = false;
      break;
    }
    const double e = rms(s, a, b);
    double mean = 0;
    for (size_t i = a; i < b; ++i) mean += s[i];
    mean /= static_cast<double>(b - a);
    lo = std::min(lo, e), hi = std::max(hi, e);
    worstDc = std::max(worstDc, std::fabs(mean));
    worstFlat = std::max(worstFlat, longestFlat(s, a, b));
  }
  float peak = 0;
  for (float x : s) peak = std::max(peak, std::fabs(x));
  const double all = rms(s, 0, s.size());
  const bool heard = ok && lo > 0.01;               // every word above -40 dBFS
  const bool even = ok && hi / std::max(lo, 1e-30) < 30.0;  // within about 30 dB of each other
  const bool centred = ok && worstDc < 0.05 && worstFlat < 0.004;
  const bool noSpike = ok && peak > 0.5f && peak < 0.81f && peak / std::max(all, 1e-30) < 12.0;
  if (!(heard && even && centred && noSpike))
    std::printf("  %s: ok %d words %zu, word rms %.3g..%.3g, dc %.3g, flat %.4f s, peak %.3f, crest %.1f\n", tag.c_str(), ok ? 1 : 0, nw, lo, hi,
                worstDc, worstFlat, static_cast<double>(peak), static_cast<double>(peak) / std::max(all, 1e-30));
  expect(heard, (tag + ": every word is heard").c_str());
  expect(even, (tag + ": no word is far quieter than the others").c_str());
  expect(centred, (tag + ": no word sits on a flat or off-centre level").c_str());
  expect(noSpike, (tag + ": the peak is part of the speech, not a lone spike").c_str());
}

void testDefaultText() {
  // The dialog's own text, and the same twice (speech on both sides of a full stop).
  for (const char* text : {"Hello, I am Gridline.", "Hello, I am Gridline. Hello, I am Gridline."})
    for (const speech::Voice& base : speech::voices())
      for (const char* st : kStyles) {
        speech::Voice v = base;
        v.style = speech::styleFromId(st);
        checkWords(text, v, std::string(text).substr(0, 25) + " / " + base.name + " / " + st);
      }
}

void testStops() {
  const char* texts[] = {"One. Two! Three? Four\nfive six.", "Stop.\n\nGo on now.", "Up(3). Down(-2)! Back to the line?", "Is it? Yes. Yes!"};
  for (const char* text : texts)
    for (const char* name : {"Narrator", "Deep", "Child", "Whisper", "Robot"})
      for (const char* st : kStyles) {
        speech::Voice v = *speech::findVoice(name);
        v.style = speech::styleFromId(st);
        for (float robot : {0.0f, 0.3f, 0.6f}) {
          if (v.robot > 0.5f && robot < 0.5f) continue;  // the robot voices stay robots
          speech::Voice w = v;
          if (v.robot < 0.5f) w.robot = robot;
          std::string t = text;
          for (char& c : t)
            if (c == '\n') c = '/';
          char tag[160];
          std::snprintf(tag, sizeof tag, "%s / %s / %s / robot %.1f", t.c_str(), name, st, static_cast<double>(w.robot));
          checkWords(text, w, tag);
        }
      }
}

// Pitch by autocorrelation over a window (the first peak near the best, not a multiple of the period).
double pitchOf(const std::vector<float>& v, size_t at, size_t win = 2048) {
  if (at + win + kSr / 50 > v.size()) return 0;
  std::vector<double> r(kSr / 50 + 1, 0.0);
  double best = 0;
  for (size_t L = kSr / 500; L < kSr / 50; ++L) {
    double c = 0, e1 = 0, e2 = 0;
    for (size_t i = at; i < at + win; ++i) c += v[i] * v[i + L], e1 += v[i] * v[i], e2 += v[i + L] * v[i + L];
    r[L] = e1 > 0 && e2 > 0 ? c / std::sqrt(e1 * e2) : 0;
    best = std::max(best, r[L]);
  }
  for (size_t L = kSr / 500 + 1; L + 1 < kSr / 50; ++L)
    if (r[L] >= 0.9 * best && r[L] >= r[L - 1] && r[L] >= r[L + 1]) return static_cast<double>(kSr) / static_cast<double>(L);
  return 0;
}

void testFields() {
  const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
  const float bad[] = {nan, inf, -inf, -100.0f, -1.0f, 0.0f, 1e30f, -1e30f};
  const char* texts[] = {"Hello, I am Gridline", "Hello, I am Gridline. Again."};
  const speech::Voice& base = *speech::findVoice("Narrator");
  bool finite = true, bounded = true, sound = true;
  for (int f = 0; f < 8; ++f)
    for (float x : bad)
      for (const char* st : kStyles)
        for (const char* text : texts) {
          speech::Voice v = base;
          v.style = speech::styleFromId(st);
          float* fields[] = {&v.pitch, &v.intonation, &v.speed, &v.formant, &v.breath, &v.vibrato, &v.robot, &v.ring};
          *fields[f] = x;
          const auto s = speech::render(text, v, kSr);
          if (!allFinite(s)) {
            if (finite) std::printf("  field %d = %g (%s): not finite\n", f, static_cast<double>(x), st);
            finite = false;
          }
          bounded &= s.size() <= static_cast<size_t>(61 * kSr);
          sound &= rms(s, 0, s.size()) > 0.01;
        }
  // Every field bad at once.
  for (float x : bad) {
    speech::Voice v = base;
    v.pitch = v.intonation = v.speed = v.formant = v.breath = v.vibrato = v.robot = v.ring = x;
    const auto s = speech::render("Hello, I am Gridline. Again.", v, kSr);
    finite &= allFinite(s);
    bounded &= s.size() <= static_cast<size_t>(61 * kSr);
  }
  expect(finite, "voice fields: not a number, negative or far too large still give finite sound");
  expect(bounded, "voice fields: no setting makes the speech run past its length cap");
  expect(sound, "voice fields: a bad single setting still says the words");
  // A setting that is not a number takes the default; one out of reach is held at the edge.
  speech::Voice nanPitch = base, defPitch = base, lowPitch = base, edgePitch = base;
  nanPitch.pitch = nan, defPitch.pitch = speech::Voice{}.pitch, lowPitch.pitch = -100.0f, edgePitch.pitch = 20.0f;
  expect(speech::render("Hello there", nanPitch, kSr) == speech::render("Hello there", defPitch, kSr), "voice fields: a pitch that is not a number is the default pitch");
  expect(speech::render("Hello there", lowPitch, kSr) == speech::render("Hello there", edgePitch, kSr), "voice fields: a negative pitch is held at the lowest");
}

void testLengthAndRate() {
  const speech::Voice& v = *speech::findVoice("Narrator");
  const std::string text = "Hello, I am Gridline.";
  const auto ref = speech::renderWords(text, v, kSr);
  const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
  for (double m : {-1.0, 0.0, nan, -inf, -1e300}) {
    const auto r = speech::renderWords(text, v, kSr, m);
    expect(r.samples.empty() && r.wordStarts.size() == ref.wordStarts.size(), "length: none, negative or not a number says nothing");
  }
  for (double m : {inf, 1e300, 1e9}) {
    const auto r = speech::renderWords(text, v, kSr, m);
    expect(r.samples == ref.samples && r.wordStarts == ref.wordStarts, "length: a huge cap is the whole text");
  }
  const auto capped = speech::render(text, v, kSr, 0.2);
  expect(!capped.empty() && capped.size() <= static_cast<size_t>(0.2 * kSr) + 1, "length: a short cap cuts the speech");
  for (int rate : {0, -44100, std::numeric_limits<int>::min(), 1, 999, 10000000}) {
    const auto r = speech::renderWords(text, v, rate);
    bool startsAt0 = true;
    for (int64_t s : r.wordStarts) startsAt0 &= s == 0;
    char tag[96];
    std::snprintf(tag, sizeof tag, "rate %d: nothing, every word at 0", rate);
    expect(r.samples.empty() && startsAt0 && r.wordStarts.size() == ref.wordStarts.size(), tag);
  }
  for (int rate : {8000, 22050, 48000, 96000}) {
    const auto s = speech::render(text, v, rate);
    char tag[96];
    std::snprintf(tag, sizeof tag, "rate %d: finite speech of about the same length", rate);
    const double secs = static_cast<double>(s.size()) / rate, refSecs = static_cast<double>(ref.samples.size()) / kSr;
    expect(!s.empty() && allFinite(s) && std::fabs(secs - refSecs) < 0.05, tag);
  }
}

// After a full stop the next phrase starts high again, as the first one did (Natural, robot 0).
void testNextPhrasePitch() {
  const speech::Voice& v = *speech::findVoice("Narrator");
  const auto r = speech::renderWords("Ah ah ah ah. Ah ah ah ah.", v, kSr);
  if (r.wordStarts.size() != 8) {
    expect(false, "phrase pitch: eight words");
    return;
  }
  auto rateAt = [&](size_t k) { return pitchOf(r.samples, static_cast<size_t>(r.wordStarts[k]) + 1500, 1024); };
  const double first = rateAt(0), lastOfFirst = rateAt(3), firstOfSecond = rateAt(4);
  std::printf("  phrase pitch (Hz): first %.0f, end of phrase %.0f, after the stop %.0f\n", first, lastOfFirst, firstOfSecond);
  expect(firstOfSecond > lastOfFirst && std::fabs(firstOfSecond - first) < 0.15 * first, "phrase pitch: the next phrase starts where the first did");
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("c080_speech_phrase_end");
  testDefaultText();
  testStops();
  testFields();
  testLengthAndRate();
  testNextPhrasePitch();
  return finish();
}
