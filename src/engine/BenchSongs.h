// Gridline - K-471 / K-474 (0.8.0): the benchmark projects, made in code from a seed, so every machine
// measures the same songs and none of them holds user content or lives in git.
//
// Project sizes (K-471, written to files by `gridline bench --make-project <name> <out>`):
//   "M"   60 channels, 400 clips, 20 k notes, 40 mixer tracks x 3 built-in effects, 10 automation clips.
//   "L"   200 channels, 2 000 clips, 100 k notes, 120 mixer tracks x 4 built-in effects, 60 automation
//         clips, a 30-minute arrangement, 4 Stage rooms, 16 named scenes, 20 checkpoints.
//   "XL"  L plus a 16 MB FL origin blob, 400 sampler channels on generated WAV files (written to the
//         sample folder, about 300 MB) and two 5 MB third-party plugin states (a plugin not installed).
// Engine sets (K-474, played by `gridline bench --realtime @<name>`; pattern mode, one looping pattern):
//   "light"  8 built-in synths, 8 tracks, 2 effects each.
//   "wide"   64 wavetable synths with 8 unison voices on 64 tracks (parallel friendly).
//   "deep"   4 synths into one chain of 24 effects over three tracks (the serial worst case).
//   "bus"    32 synths -> 8 buses -> master, a send return, a sidechain and manual latencies of
//            64 / 300 / 1024 samples on the buses (delay compensation on).
// The same name and seed always give the same song (own random numbers, no std distributions, so
// libc++, libstdc++ and MSVC agree).
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../core/Song.h"

namespace gl::benchsongs {

// Every name make() knows, sizes first.
const std::vector<std::string>& names();
// True for the engine sets (played in pattern mode, pattern 0 looping).
bool isEngineSet(const std::string& name);
// Builds the named song. `sampleDir`: where XL writes its WAV files (required for XL only).
bool make(const std::string& name, Song& out, std::string* err = nullptr, const std::string& sampleDir = "",
          uint32_t seed = 1);
// Notes in every pattern of the song (for reports).
size_t noteCount(const Song& s);

}  // namespace gl::benchsongs
