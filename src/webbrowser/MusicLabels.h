// Gridline: names for what the browser's music analysis finds (key, tempo),
// shown in the panel's readout and beside each sample.
#pragma once

#include "common/MusicAnalysis.h"

#include <cstdio>
#include <string>

namespace gl::web {

inline std::string keyName(int root, bool minor) {
  static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  if (root < 0 || root > 11) return "--";
  return std::string(names[root]) + (minor ? " min" : " maj");
}

inline std::string keyName(const MusicAnalysisResult& result) { return keyName(result.keyRoot, result.keyMinor); }

inline std::string bpmText(double bpm) {
  if (!(bpm > 0.0)) return "-- BPM";
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%.1f BPM", bpm);
  return buffer;
}

}  // namespace gl::web
