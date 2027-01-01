// K-487 phase 4.2: robots that sing in tune. A robot's ring at a fixed number of Hz puts sounds beside every note but one; at
// a fixed ratio to the pitch it follows the melody. Measured: what sounds beside the note's own partials, and how far the
// note is off, in cents, note by note.
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <string>
#include <vector>

#include "../Check.h"
#include "core/Speech.h"
#include "core/SpeechFront.h"
#include "core/SpeechSynth.h"

using namespace gl::speech;

namespace {

constexpr int kRate = 44100;
constexpr double kPi = 3.14159265358979323846;

Voice robot(float ratio, float amount = 1.0f) {
  Voice v;
  v.engine = 2, v.pitch = 110, v.style = Style::Sing, v.robot = amount, v.ring = 47, v.ringRatio = ratio, v.breath = 0;
  return v;
}
std::vector<float> note(const Voice& v, double semis) {
  front::Utterance u;
  front::Said w;
  w.text = "ah", w.semis = semis;
  front::Sound s;
  s.name = "AA", s.stress = 1, s.syllable = true, s.seconds = 1.4;
  w.sounds = {s};
  u.words = {w};
  return synth::render(u, v, kRate).samples;
}

// 0.9 s of the note under a window whose sides lie below -90 dB.
struct Cut {
  std::vector<double> x;
  double all = 0, sum = 0, sum2 = 0;  // the energy; the window's sum and the sum of its squares
};
Cut cut(const std::vector<float>& x) {
  Cut c;
  const size_t from = static_cast<size_t>(0.25 * kRate), n = static_cast<size_t>(0.9 * kRate);
  for (size_t i = 0; i < n; ++i) {
    const double p = 2 * kPi * static_cast<double>(i) / static_cast<double>(n);
    const double w = 0.35875 - 0.48829 * std::cos(p) + 0.14128 * std::cos(2 * p) - 0.01168 * std::cos(3 * p);
    c.x.push_back(w * x[from + i]), c.all += c.x.back() * c.x.back(), c.sum += w, c.sum2 += w * w;
  }
  return c;
}
// The energy of the tone at `hz`, in the measure of Cut::all.
double tone(const Cut& c, double hz) {
  const std::complex<double> step = std::polar(1.0, 2 * kPi * hz / kRate);
  std::complex<double> turn = 1, sum = 0;
  for (double a : c.x) sum += a * turn, turn *= step;
  return 2 * std::norm(sum) / (c.sum * c.sum) * c.sum2;
}

struct Tune {
  double beside = 0;  // dB: everything that is not a partial of the note, against all of it
  double cents = 0;   // how far the strongest partial is from where the note has it
};
// `root`: the lowest partial the ratio allows (half the note for ratio 0.5 or 1.5).
Tune tune(const std::vector<float>& x, double root) {
  const Cut c = cut(x);
  double on = 0, best = 0, hz = root;
  for (double f = root; f < 0.5 * kRate - 5; f += root) {
    const double e = tone(c, f);
    on += e;
    if (e > best) best = e, hz = f;
  }
  Tune t;
  t.beside = 10 * std::log10(std::max(1 - on / c.all, 1e-7));
  double high = -1;
  for (double q = -30; q <= 30; q += 0.5)
    if (const double e = tone(c, hz * std::pow(2.0, q / 1200)); e > high) high = e, t.cents = q;
  return t;
}

}  // namespace

int main() {
  double worst = -200, wrongest = 0;
  for (float ratio : {0.5f, 1.0f, 1.5f, 2.0f, 3.0f})
    for (double semis : {-5.0, 0.0, 4.0, 7.0, 12.0}) {
      const double f = 110 * std::pow(2.0, semis / 12), half = std::fabs(ratio - std::round(ratio)) > 0.01f ? 0.5 : 1.0;
      const Tune t = tune(note(robot(ratio), semis), f * half);
      std::printf("# ratio %.1f, %+3.0f semitones: %.1f cents, beside the partials %.1f dB\n", static_cast<double>(ratio), semis, t.cents, t.beside);
      worst = std::max(worst, t.beside), wrongest = std::max(wrongest, std::fabs(t.cents));
    }
  // (worst measured -39.5; what is left is the peak limiter, which bows a little with every beat)
  expect(worst < -37, "in tune: nothing sounds beside the note's partials, on any note");
  expect(wrongest <= 2, "in tune: every note within 2 cents");
  double least = 0;  // (the best of them)
  for (double semis : {-5.0, 4.0, 7.0}) least = std::min(least, tune(note(robot(0), semis), 110 * std::pow(2.0, semis / 12)).beside);
  std::printf("# at a fixed 47 Hz: at best %.1f dB beside them\n", least);
  expect(least > -20, "(seen: a ring at a fixed number of Hz sounds beside them)");
  {
    // Through a glide and words, the ring neither clicks nor runs away from the pitch.
    Voice v = robot(1.5f);
    const Rendered r = renderWords("ring(0) ring(7) ring(-5) ring(12)", v, kRate);
    double peak = 0;
    for (float s : r.samples) peak = std::max(peak, std::fabs(static_cast<double>(s)));
    expect(r.samples.size() > 40000 && peak > 0.2 && peak <= 0.8911, "words: a melody of robot words has its level");
    Voice one = v, two = v;
    one.engine = two.engine = 1, two.ringRatio = 0;
    expect(renderWords("ring", one).samples == renderWords("ring", two).samples, "the first voice does not know the ratio");
    Voice bad = v;
    bad.ringRatio = -3;
    expect(sanitized(bad).ringRatio == 0, "limits: a ratio below 0 is none");
  }
  return finish();
}
