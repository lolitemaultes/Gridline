// K-480 S0 (tests only): the fingerprint of a song's first seconds as the engine plays it (song
// mode, one thread, 44.1 kHz, 512-frame blocks): FNV-1a over the bits of every left and right
// sample. Surround off must not change one bit (plan 5: "Surround off: 0, no new work").
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#include "engine/AudioEngine.h"
#include "engine/Program.h"

namespace gl::k480test {

inline uint64_t renderDigest(const Song& s, double seconds = 4.0, int rate = 44100) {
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
  auto mix = [&h](float v) {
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
