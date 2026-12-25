// K-480 S0 (tests only): a fake multichannel output device. It pulls the engine the way the SDL
// callback does (AudioEngine::processInterleaved with the device's channel count, one period at a
// time) and keeps every channel as its own plane, so tests can check what reaches each speaker.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include "engine/AudioEngine.h"

namespace gl::k480test {

struct FakeDevice {
  int channels = 8;
  int period = 256;
  std::vector<std::vector<float>> planes;  // [channel][frame], everything pulled so far

  explicit FakeDevice(int ch = 8, int per = 256) : channels(ch), period(per), planes(static_cast<size_t>(ch)) {}

  void pull(AudioEngine& e, int frames) {
    std::vector<float> buf(static_cast<size_t>(period * channels));
    for (int done = 0; done < frames; done += period) {
      const int n = std::min(period, frames - done);
      e.processInterleaved(buf.data(), n, channels);
      for (int c = 0; c < channels; ++c)
        for (int i = 0; i < n; ++i) planes[static_cast<size_t>(c)].push_back(buf[static_cast<size_t>(i * channels + c)]);
    }
  }
  double peak(int ch) const {
    double p = 0;
    for (float v : planes[static_cast<size_t>(ch)]) p = std::max(p, static_cast<double>(std::fabs(v)));
    return p;
  }
  bool finite() const {
    for (const auto& pl : planes)
      for (float v : pl)
        if (!std::isfinite(v)) return false;
    return true;
  }
};

}  // namespace gl::k480test
