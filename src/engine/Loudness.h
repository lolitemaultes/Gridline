// Gridline — offline loudness measurement and normalisation (RN-09).
//
// Integrated loudness follows ITU-R BS.1770-4 / EBU R128: K-weighting (high
// shelf + high pass, designed for the buffer's sample rate), mean square per
// channel summed with the position weights (bs1770Weight), 400 ms gating
// blocks with 75 % overlap, an absolute gate at -70 LUFS and a relative gate
// 10 LU below the ungated mean.
#pragma once
#include <vector>
#include "../core/AudioBuffer.h"

namespace gl {

inline constexpr double kSilentLufs = -144.0;  // what silence (or a buffer shorter than one block) measures

double integratedLoudness(const AudioBuffer& buf, int sampleRate);
// Mean square of the K-weighted signal in blocks of `blockFrames`, summed over the channels with their
// weights (whole blocks only): what the measurements here and Mix check's bars are made of.
std::vector<double> weightedBlocks(const AudioBuffer& buf, int sampleRate, size_t blockFrames);
// K-480 S6a: channel c's BS.1770-4 weight in a buffer of `channels` (WAVE / SMPTE order): 1.0 for a
// speaker within 60 degrees of the front or beyond 120; 1.41 between 60 and 120 (5.1's surrounds at
// +-110, 7.1's side pair at +-90); 0 for the LFE. Stereo 1, 1; mono 2 (it counts as both sides); any
// other count: its first two at 1.
double bs1770Weight(size_t channels, size_t c);
// Sample peak of the buffer in dBFS (-144 for silence).
double samplePeakDb(const AudioBuffer& buf);
// K-478: the loudest momentary loudness (BS.1770 K-weighting, 400 ms windows every 100 ms, no
// gating) in LUFS. A buffer shorter than one window counts as that window padded with silence, so a
// short one-shot still measures (its level over 400 ms). Same channel rule as integratedLoudness.
double maxMomentaryLoudness(const AudioBuffer& buf, int sampleRate);

struct LoudnessNormalization {
  double measured = kSilentLufs;  // before (LUFS)
  double gainDb = 0;              // applied gain
  double result = kSilentLufs;    // after (LUFS)
  bool ceilingLimited = false;    // the peak ceiling reduced the gain (result below the target)
};
// Scales the buffer so it measures `targetLufs`, but never so far that its
// sample peak passes `ceilingDb` (dBFS). Silence is left as it is.
LoudnessNormalization normalizeLoudness(AudioBuffer& buf, int sampleRate, double targetLufs, double ceilingDb = -1.0);

}  // namespace gl
