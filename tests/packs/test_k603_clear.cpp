// K-603: what makes a sung word understood, measured without anybody or anything guessing words.
//   beat       after P T K, too, the voice stands on the beat: the puff of air comes before it;
//   puff       and it is heard;
//   length     S, SH, M and N are long enough beside a held vowel;
//   noise      S is as loud before "ee" as before "ah", low as high;
//   breath     the breath before a phrase is over well before the first consonant, and soft;
//   vowels     "ee" has its second resonance where it is not taken for "oo", at three heights;
//   opening    high notes: the resonances go up with the note, low ones stay;
//   ending     a last T is shut, then let go, before the note is over.
// Every limit below was chosen from what this voice gives, with room to spare, after it had been made clearer: the test keeps
// it from getting worse. It is no proof that the words are clear. Only people who listen can say that.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include "../../src/core/HeldFeatures.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/PluginParams.h"
#include "../../src/core/SingSong.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/voice/voice.h"
#include "../Check.h"

using namespace gl;
namespace vp = gl::packs::voice;

namespace {
constexpr int kSr = 44100;
constexpr double kPi = 3.14159265358979323846;
using Sig = std::vector<float>;

// One word on one note, starting 1 s into the sound.
Sig sing(const char* word, double key, double seconds) {
  auto gen = createGenerator(vp::kType);
  PluginState st = defaultPluginState(vp::kType);
  st.params[vp::PVibrato] = 0;
  ChannelAux aux;
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  gen->prepareHost(st, kSr);
  const auto p = singing::pronounce(singing::pieces(word));
  const singing::SungNote sung = singing::prepared(p.at(0));
  const int64_t at = kSr, end = at + static_cast<int64_t>(seconds * kSr), all = end + kSr / 2;
  Sig L(static_cast<size_t>(all), 0.f), R = L;
  const auto ahead = static_cast<int64_t>(gen->noteLookaheadSec() * kSr);
  constexpr int kBlock = 441;
  for (int64_t b = 0; b < all; b += kBlock) {
    const int n = static_cast<int>(std::min<int64_t>(kBlock, all - b));
    NoteProps props;
    props.sung = &sung;
    if (at >= b && at < b + n) gen->noteOn(1, key, 0.8f, static_cast<int>(at - b), props);
    if (end >= b && end < b + n) gen->noteOff(1, static_cast<int>(end - b));
    if (at >= b + n && at < b + n + ahead) gen->noteAheadEx(key, at - b, end - b, 0.8f, props);
    gen->process(st, aux, ctx, L.data() + b, R.data() + b, n);
  }
  return L;
}
// The level between two frequencies around a moment (seconds), in dB.
double level(const Sig& x, double t, double lo, double hi, double window = 0.012) {
  const auto n = static_cast<int64_t>(window * kSr), a = static_cast<int64_t>(t * kSr) - n / 2;
  const double df = 1 / window;
  double sum = 1e-14;
  for (double f = std::max(lo, df); f < hi; f += df) {
    double re = 0, im = 0;
    for (int64_t i = 0; i < n; ++i) {
      const int64_t k = a + i;
      if (k < 0 || k >= static_cast<int64_t>(x.size())) continue;
      const double v = static_cast<double>(x[static_cast<size_t>(k)]) * (0.5 - 0.5 * std::cos(2 * kPi * (static_cast<double>(i) + 0.5) / static_cast<double>(n)));
      re += v * std::cos(2 * kPi * f * static_cast<double>(i) / kSr), im += v * std::sin(2 * kPi * f * static_cast<double>(i) / kSr);
    }
    sum += (re * re + im * im) / (static_cast<double>(n) * static_cast<double>(n));
  }
  return 10 * std::log10(sum);
}
double top(const Sig& x, double a, double b, double lo, double hi) {
  double m = -200;
  for (double t = a; t <= b; t += 0.004) m = std::max(m, level(x, t, lo, hi));
  return m;
}
// When the voice comes in before the vowel's middle: the low band rises through 12 dB under what it has there. In ms from the beat.
double voiceAt(const Sig& x) {
  const double full = top(x, 1.06, 1.14, 60, 900);
  double t = 1.12;
  while (t > 0.7 && level(x, t, 60, 900) > full - 12) t -= 0.001;
  return (t - 1) * 1000;
}
// How long the noise above `lo` before the beat is within 10 dB of its loudest, in ms.
double noiseMs(const Sig& x, double lo) {
  const double full = top(x, 0.75, 1, lo, 12000);
  int n = 0;
  for (double t = 0.7; t < 1.03; t += 0.001) n += level(x, t, lo, 12000) > full - 10;
  return n;
}
// The middle of the strongest 300 Hz between two frequencies in the held vowel.
double peak(const Sig& x, double lo, double hi) {
  double best = -200, at = 0;
  for (double f = lo; f <= hi; f += 25)
    if (const double l = level(x, 1.3, f - 150, f + 150, 0.1); l > best) best = l, at = f;
  return at;
}
}  // namespace

int main() {
  held::offerVoiceForDevelopment();
  const double keys[] = {45, 57, 69};
  for (const char* w : {"pat", "tin", "cat"})
    for (const double k : keys) {
      const Sig x = sing(w, k, 0.5);
      const double t = voiceAt(x), vowel = top(x, 1.1, 1.2, 60, 8000), puff = top(x, 0.955, 0.98, 700, 8000);
      std::printf("# %s at %g: voice %.0f ms from the beat, the puff %.1f dB under the vowel\n", w, k, t, vowel - puff);
      expect(std::fabs(t) <= 15, (std::string(w) + ": the voice comes in on the beat").c_str());
      expect(vowel - puff < 26, (std::string(w) + ": the puff before it is heard").c_str());
    }
  for (const double k : keys) {
    const double s = noiseMs(sing("sat", k, 0.5), 3500), sh = noiseMs(sing("ship", k, 0.5), 1800);
    std::printf("# at %g: S %.0f ms, SH %.0f ms\n", k, s, sh);
    expect(s >= 115 && s <= 190 && sh >= 115 && sh <= 190, "S and SH are long enough to be heard beside a held vowel, and no longer");
    for (const char* w : {"mat", "night"}) {
      const Sig x = sing(w, k, 0.5);
      const double full = top(x, 0.93, 0.97, 60, 900);
      int n = 0;
      for (double t = 0.7; t < 1; t += 0.001) n += level(x, t, 60, 900) > full - 8;
      std::printf("# %s at %g: %d ms\n", w, k, n);
      expect(n >= 110 && n <= 180, (std::string(w) + ": M and N, too").c_str());
    }
  }
  {
    double low = 200, high = -200;
    for (const char* w : {"see", "saw", "sue"})
      for (const double k : keys) {
        const double l = top(sing(w, k, 0.5), 0.9, 0.97, 3500, 12000);
        low = std::min(low, l), high = std::max(high, l);
      }
    std::printf("# S before three vowels at three heights: %.1f dB between the loudest and the softest\n", high - low);
    expect(high - low < 4, "S does not get softer because the vowel after it is loud or high");
  }
  {
    // (S starts 147 ms before the vowel; the note before it is far away, so there is time for a breath)
    const Sig x = sing("sat", 57, 0.5);
    double last = 0;
    const double s = top(x, 0.9, 0.97, 1000, 8000), breath = top(x, 0.35, 0.8, 1000, 8000);
    for (double t = 0.3; t < 0.84; t += 0.002)
      if (level(x, t, 1000, 8000) > s - 45) last = t;
    std::printf("# the breath is over %.0f ms before the vowel and %.1f dB softer than S\n", (1 - last) * 1000, s - breath);
    expect(breath > s - 45, "there is a breath before the phrase");
    expect(last < 1 - 0.147 - 0.07, "and it is over well before the first consonant");
    expect(s - breath > 12, "and softer than any consonant");
  }
  {
    double f2[3];
    for (int i = 0; i < 3; ++i) {
      const Sig ee = sing("sea", keys[i], 1), oo = sing("sue", keys[i], 1);
      f2[i] = peak(ee, 1700, 3600);
      const double a = level(ee, 1.3, 1900, 3600, 0.1) - level(ee, 1.3, 60, 900, 0.1), b = level(oo, 1.3, 1900, 3600, 0.1) - level(oo, 1.3, 60, 900, 0.1);
      std::printf("# at %g: ee's second resonance %.0f Hz; 1.9 to 3.6 kHz against below 900 Hz: ee %.1f dB, oo %.1f dB\n", keys[i], f2[i], a, b);
      expect(a - b > 14, "ee and oo are far apart");
    }
    expect(f2[0] > 2400, "ee is bright enough not to be oo");
  }
  {
    double f[2];
    for (int i = 0; i < 2; ++i) f[i] = peak(sing("bat", keys[i], 1), 1300, 2300);
    std::printf("# a's second resonance: %.0f Hz low, %.0f Hz an octave higher\n", f[0], f[1]);
    expect(std::fabs(f[1] / f[0] - 1) < 0.06, "between low and middle notes the mouth stays as it is");
    // An octave above that the partials lie 440 Hz apart: the middle of the energy instead of a peak.
    const auto middle = [](const Sig& x) {
      double a = 0, b = 0;
      for (double q = 1000; q < 5200; q += 100) {
        const double p = std::pow(10, level(x, 1.3, q, q + 100, 0.1) / 10);
        a += p * q, b += p;
      }
      return a / b;
    };
    const double m = middle(sing("bat", 57, 1)), h = middle(sing("bat", 69, 1));
    std::printf("# the middle of its energy from 1 to 5.2 kHz: %.0f Hz, %.0f Hz an octave higher\n", m, h);
    expect(h / m > 1.08, "for high notes it opens");
  }
  for (const double k : keys) {
    const Sig x = sing("cat", k, 0.5);
    const double vowel = top(x, 1.1, 1.2, 60, 8000);
    double shut = 0, let = 0;
    for (double t = 1.25; t < 1.6; t += 0.002) {
      if (level(x, t, 60, 12000, 0.008) < vowel - 30) {
        if (!let) shut += 2;
      } else if (shut > 0 && !let) {
        let = t;
      }
    }
    std::printf("# cat at %g: shut for %.0f ms, let go %.0f ms before the note's end\n", k, shut, (1.5 - let) * 1000);
    expect(shut >= 40, "the last T is shut");
    expect(let > 1.3 && let < 1.5, "and let go before the note is over");
  }
  return finish();
}
