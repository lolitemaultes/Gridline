// Gridline - K-480: a set of measured head-related impulse responses (HRIRs) on the horizontal plane,
// as tools/hrir_pack.py writes them (assets/hrir/*.bin; the data's licence and source in
// assets/hrir/LICENSE and NOTICE). Parsed on the UI thread; the audio thread only reads it.
//
// File (little-endian): "GLHRIR\0\0", u32 version 1, u32 rate, u32 taps, u32 directions, f32 step
// (degrees, clockwise from the front: + right), u32 0, then per direction the left ear's taps and the
// right ear's (f32).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gl::spatial {

struct HrirSet {
  int rate = 0, taps = 0, count = 0;
  float step = 0;            // degrees between directions
  std::vector<float> data;   // count * 2 * taps
  bool empty() const { return count <= 0; }
  // Direction d (0 front, then `step` degrees clockwise each): an ear's taps (right: ear 1).
  const float* ear(int d, int right) const { return data.data() + (static_cast<size_t>(d) * 2 + static_cast<size_t>(right)) * static_cast<size_t>(taps); }
  double angle(int d) const;  // -180..180
};

// False (and `err`) on anything malformed: wrong magic or version, a rate outside 8-384 kHz, taps
// outside 16-4096, directions outside 1-720 or not covering the circle evenly, a size that does not
// match, a non-finite tap.
bool parseHrirSet(const uint8_t* bytes, size_t n, HrirSet& out, std::string* err = nullptr);
bool loadHrirSet(const std::string& path, HrirSet& out, std::string* err = nullptr);

}  // namespace gl::spatial
