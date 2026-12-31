// K-480 S6a: surround loudness (ITU-R BS.1770-4). A multichannel buffer is measured over every channel with
// the standard's position weights: 1.0 for L, R, C and any speaker within 60 degrees of the front or more
// than 120 degrees round; 1.41 (+1.5 dB) for a speaker between 60 and 120 degrees (5.1's surrounds at +-110,
// 7.1's side pair at +-90); the LFE left out. 7.1's rear pair (+-150) weighs 1.0. Stereo and mono measure
// exactly as before (Normalize and the export's reading use this).
// Clause: ITU-R BS.1770-4 (10/2015), Annex 1, position-dependent channel weightings: with an
// elevation under 30 degrees, G = 1.41 only for 60 < |azimuth| < 120, and G = 1.0 for 120 <= |azimuth| <= 180,
// so 7.1's Lb/Rb at +-150 take 1.0 (not +1.5 dB); the LFE channel is not measured (Annex 1).
//
// Hand-worked: one signal alone in a channel of weight w measures 10 log10(w) LU against the same signal in L
// (1.41: +1.4922 LU); in two channels of weight 1, +3.0103 LU; in the LFE, silence.
#include <cmath>
#include <cstdio>
#include <string>
#include "../Check.h"
#include "core/AudioBuffer.h"
#include "engine/Loudness.h"

using namespace gl;

namespace {

constexpr int kRate = 48000;

// `chans` channels, 3 s of a 997 Hz sine at -20 dBFS peak in each channel listed in `on`.
AudioBuffer tone(size_t chans, std::initializer_list<size_t> on) {
  AudioBuffer b(chans, static_cast<size_t>(kRate) * 3);
  for (size_t c : on)
    for (size_t i = 0; i < b.frames; ++i)
      b.data[c * b.frames + i] = static_cast<float>(0.1 * std::sin(6.283185307179586 * 997.0 * static_cast<double>(i) / kRate));
  return b;
}

void near(double got, double want, double tol, const char* what) {
  char buf[200];
  std::snprintf(buf, sizeof buf, "%s (%.4f, hand-worked %.4f)", what, got, want);
  expect(std::fabs(got - want) <= tol, buf);
}

void testWeights() {
  const double wSur = 10.0 * std::log10(1.41);  // +1.4922 LU
  const double two = 10.0 * std::log10(2.0);    // +3.0103 LU
  // 5.1: L R C LFE Ls Rs
  const double l51 = integratedLoudness(tone(6, {0}), kRate);
  expect(l51 > -40 && l51 < 0, "5.1: L alone measures");
  near(integratedLoudness(tone(6, {1}), kRate) - l51, 0.0, 1e-9, "5.1: R weighs as L (1.0)");
  near(integratedLoudness(tone(6, {2}), kRate) - l51, 0.0, 1e-9, "5.1: C weighs as L (1.0)");
  expect(integratedLoudness(tone(6, {3}), kRate) <= kSilentLufs, "5.1: the LFE alone is not measured (silence)");
  near(integratedLoudness(tone(6, {4}), kRate) - l51, wSur, 1e-6, "5.1: Ls (+-110 degrees) weighs 1.41 (+1.49 LU)");
  near(integratedLoudness(tone(6, {5}), kRate) - l51, wSur, 1e-6, "5.1: Rs weighs 1.41");
  near(integratedLoudness(tone(6, {0, 1}), kRate) - l51, two, 1e-6, "5.1: L and R together: +3.01 LU");
  near(integratedLoudness(tone(6, {0, 3}), kRate) - l51, 0.0, 1e-9, "5.1: the LFE adds nothing");
  near(integratedLoudness(tone(6, {0, 1, 2, 4, 5}), kRate) - l51, 10.0 * std::log10(3.0 + 2 * 1.41), 1e-6, "5.1: all five: 10 log10(3 + 2 x 1.41)");
  // 7.1: L R C LFE Lb Rb Ls Rs (rears at +-150: 1.0; sides at +-90: 1.41)
  const double l71 = integratedLoudness(tone(8, {0}), kRate);
  near(l71, l51, 1e-9, "7.1: L alone measures as in 5.1");
  near(integratedLoudness(tone(8, {4}), kRate) - l71, 0.0, 1e-9, "7.1: Lb (+-150 degrees) weighs 1.0");
  near(integratedLoudness(tone(8, {5}), kRate) - l71, 0.0, 1e-9, "7.1: Rb weighs 1.0");
  near(integratedLoudness(tone(8, {6}), kRate) - l71, wSur, 1e-6, "7.1: Ls (+-90 degrees) weighs 1.41");
  near(integratedLoudness(tone(8, {7}), kRate) - l71, wSur, 1e-6, "7.1: Rs weighs 1.41");
  expect(integratedLoudness(tone(8, {3}), kRate) <= kSilentLufs, "7.1: the LFE alone is not measured");
}

void testStereoUnchanged() {
  // Stereo: L alone is the same as 5.1's L alone; mono counts as both sides (+3.01 LU), as before.
  const double st = integratedLoudness(tone(2, {0}), kRate);
  near(st, integratedLoudness(tone(6, {0}), kRate), 1e-9, "stereo L alone measures as 5.1's");
  near(integratedLoudness(tone(1, {0}), kRate) - st, 10.0 * std::log10(2.0), 1e-6, "mono counts as both sides");
  // Reference: one channel of a 997 Hz sine at -20 dBFS peak (-23.01 dB mean square) reads
  // -0.691 - 23.01 + 0.69 (the K-weighting near 1 kHz) = about -23.0 LUFS.
  near(st, -23.0, 0.1, "a 997 Hz sine at -20 dBFS peak in one channel: about -23 LUFS");
}

void testNormalize() {
  // Normalize a 5.1 buffer to -23 LUFS: the weighted measure reaches it, and the surrounds count.
  AudioBuffer b = tone(6, {0, 1, 2, 4, 5});
  const LoudnessNormalization n = normalizeLoudness(b, kRate, -30.0, -1.0);
  near(n.result, -30.0, 1e-6, "5.1 Normalize: the result is the target");
  near(integratedLoudness(b, kRate), -30.0, 0.01, "5.1 Normalize: measured again, the target");
}

}  // namespace

int main() {
  testWeights();
  testStereoUnchanged();
  testNormalize();
  return finish();
}
