// Gridline - K-487 phase 3: Speech engine 2's voice: the front end's sounds (SpeechFront.h) become samples.
// A pulse like a throat's and breath noise go through a chain of resonators (the mouth); hisses and bursts have resonators of
// their own. Every sound has targets, and the mouth glides from one to the next as the pair of sounds asks for. The level is
// set by the voice, not by the text: a word is as loud in one sentence as in another. Not for the audio thread.
#pragma once
#include "SpeechFront.h"

namespace gl::speech::synth {

// The character of the voice while it speaks or sings: lines over time on top of the voice's own settings (K-487 4.1, for
// K-603's lanes). Between two points the value goes straight from one to the other; before the first and after the last it
// stays. An empty line changes nothing.
struct Curve {
  struct Point {
    double t = 0;  // seconds from the start, rising
    float v = 0;
  };
  std::vector<Point> points;
  double at(double t, double empty) const;
};
struct Character {
  Curve size;    // times Voice::formant (1 = unchanged)
  Curve breath;  // added to Voice::breath
  Curve rough;   // added to Voice::rough
};

// The text's words with their starts (samples), like speech::renderWords, whose limits on rate and length hold here too.
Rendered render(const front::Utterance& u, const Voice& v, int sampleRate = 44100, double maxSeconds = 60.0, const Character& c = {});

inline constexpr double kPeak = 0.891;  // -1 dB: no sample is above it

}  // namespace gl::speech::synth
