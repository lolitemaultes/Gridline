// K-480 S0 (tests only): the fingerprint of a song's first seconds as the engine plays it (song
// mode, one thread, 44.1 kHz, 512-frame blocks): FNV-1a over the bits of every left and right
// sample. Surround off must not change one bit (plan 5: "Surround off: 0, no new work").
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <algorithm>
#include <cstring>
#include <vector>
#include "engine/AudioEngine.h"
#include "engine/Program.h"

namespace gl::k480test {

// Four sums of the same samples, each added or taken away by a fixed coin. The sums of two renders are about as far
// apart as the renders themselves, so they say how large a difference is where the digest only says that there is one.
using Sketch = std::array<double, 4>;
inline double apartDb(const Sketch& a, const Sketch& b, double samples) {
  double e = 0;
  for (size_t i = 0; i < a.size(); ++i) e += (a[i] - b[i]) * (a[i] - b[i]);
  return 10 * std::log10(std::max(e / static_cast<double>(a.size()) / samples, 1e-40));
}

inline uint64_t renderDigest(const Song& s, double seconds = 4.0, int rate = 44100, Sketch* sketch = nullptr) {
  ProgramBuilder b;
  AudioEngine e(rate);
  b.setSampleRate(rate);
  e.setThreads(1);
  e.setProgram(b.build(s));
  e.setMode(PlayMode::Song);
  e.play();
  const int block = 512, frames = static_cast<int>(seconds * rate);
  std::vector<float> L(block), R(block);
  uint64_t h = 1469598103934665603ull;
  uint64_t coin = 0x9E3779B97F4A7C15ull;
  if (sketch) sketch->fill(0);
  auto mix = [&](float v) {
    coin ^= coin << 13, coin ^= coin >> 7, coin ^= coin << 17;
    for (size_t k = 0; sketch && k < sketch->size(); ++k) (*sketch)[k] += (coin >> (20 + k)) & 1 ? static_cast<double>(v) : -static_cast<double>(v);
    uint32_t u = 0;
    std::memcpy(&u, &v, sizeof u);
    for (int k = 0; k < 4; ++k) h ^= (u >> (8 * k)) & 0xFF, h *= 1099511628211ull;
  };
  for (int done = 0; done < frames; done += block) {
    e.process(L.data(), R.data(), block);
    for (int i = 0; i < block; ++i) mix(L[static_cast<size_t>(i)]), mix(R[static_cast<size_t>(i)]);
  }
  return h;
}

}  // namespace gl::k480test
