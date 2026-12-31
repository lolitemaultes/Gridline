// Gridline - K-480 S3: the measured head for headphones 3D: a set of head-related impulse responses (HrirSet) made ready
// for one sample rate. Prepared on the UI thread (prepareMeasuredHead); the audio thread only reads it.
//
// What is done to the measurements (Gridline's own code, textbook signal processing):
//  - Left and right are averaged into one symmetric head, so a sound in the middle is the same in both ears.
//  - The colour every direction shares (the ear canal, the microphone) is taken out: each response is divided by the power
//    mean of all directions, smoothed to a third of an octave. What stays is what tells directions apart.
//  - Below 150 Hz, where 5 ms of measurement say nothing, a direction has no colour of its own (faded in up to 300 Hz).
//  - Each response is minimum phase (real cepstrum) plus the delay between the ears that the measurement has beyond that, so
//    nothing is late.
//  - Each direction is trimmed so that pink noise from it is as loud (power, both ears) as from a speaker.
#pragma once
#include <memory>
#include <string>
#include <vector>
#include "HrirSet.h"

namespace gl::spatial {

struct MeasuredHead {
  static constexpr int kStepDeg = 5, kDirections = 360 / kStepDeg;
  static constexpr int kMaxTaps = 1536;  // (384 kHz: an oversampled render)
  static constexpr double kMaxRate = 384000;
  double rate = 0;
  int taps = 0;
  double delay[kDirections] = {};  // right ear minus left beyond the responses' own phase (seconds; > 0 on the left)
  std::vector<float> data;         // kDirections * taps: the right ear, a direction's taps last first
  // Direction d (0 the front, then clockwise) at an ear. The left ear hears what the right hears from the mirrored side.
  const float* ear(int d, bool right) const { return data.data() + static_cast<size_t>(right ? d : (kDirections - d) % kDirections) * static_cast<size_t>(taps); }
  static int nearest(double azDeg);
};

// Null for an empty set, one that does not cover the circle in steps of 5 degrees, or a rate outside 8-384 kHz.
std::shared_ptr<const MeasuredHead> prepareMeasuredHead(const HrirSet& set, double sampleRate);

// The set that ships with Gridline (assets/hrir), for the app and its renders. Any thread but the audio thread.
void setMeasuredHeadFile(const std::string& path);  // where it is; read when first asked for
bool measuredHeadThere();                           // the file is there, whole and the one that ships
// Ready for this rate (made on the first call for a rate, about 0.1 s, then kept until the program ends, so the audio thread
// may hold it). Null: no file, or a rate it cannot serve.
const MeasuredHead* measuredHeadFor(double sampleRate);
int measuredHeadsMade();  // how many rates it has been made for in this run

}  // namespace gl::spatial
