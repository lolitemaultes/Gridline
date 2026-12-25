// Gridline — K-94 step 1: one timecode module. Frame rates as exact fractions, SMPTE labels (drop-frame and
// non-drop), parsing, and the sample <-> frame maths in integers, so every frame boundary lands on one exact
// sample. Pure functions, no allocation apart from the formatted string; any thread.
//
// The top bar's SMPTE display (core/MenuParity.cpp formatSongTime) and MIDI timecode (core/MidiSync.cpp
// mtcTimecode / mtcFrameOf) take their labels and rate constants from here (K-94 V0); their output is
// byte-identical to before the move (tests/test_k094_timecode.cpp TC-3 over 25 hours of frames, TC-5 pinned hashes).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gl::tc {

// A frame rate: num / den frames a second (29.97 = 30000 / 1001); drop: drop-frame labels (29.97 and 59.94 only).
struct Rate {
  int64_t num = 30;
  int64_t den = 1;
  bool drop = false;
};

// The rates Gridline offers (the order of core/MenuParity smpteRates()).
const std::vector<Rate>& standardRates();

double fps(const Rate& r);
// The label rate: frames per labelled second (30 for 29.97, 60 for 59.94).
int nominalFps(const Rate& r);
// Frame numbers each drop-frame minute skips: 2 at 29.97, 4 at 59.94, else 0.
int dropPerMinute(const Rate& r);
// Whether the rate can be labelled as drop-frame (29.97 and 59.94).
bool dropAllowed(const Rate& r);

// A label: hours (not wrapped at 24), minutes, seconds, frames.
struct Label {
  int64_t h = 0;
  int m = 0, s = 0, f = 0;
  bool operator==(const Label& o) const { return h == o.h && m == o.m && s == o.s && f == o.f; }
};

// The label of frame `frame` (counted from 00:00:00:00; negative counts as 0).
Label labelOf(const Rate& r, int64_t frame);
// The frame a label names. A drop-frame label that does not exist (a skipped frame number) gives -1.
int64_t frameOf(const Rate& r, const Label& l);
// "hh:mm:ss:ff", or "hh:mm:ss;ff" for drop-frame (at least two digits of hours).
std::string format(const Rate& r, int64_t frame);
// Parses "hh:mm:ss:ff" / "hh:mm:ss;ff" (':' ';' '.' or ',' before the frames). False for a malformed label, a field
// out of range, or a drop-frame label that does not exist.
bool parse(const Rate& r, const std::string& text, int64_t& frame);

// The frame that sample `sample` (at `sampleRate`) falls in: floor(sample * num / (sampleRate * den)).
int64_t frameAtSample(const Rate& r, int64_t sample, int64_t sampleRate);
// The first sample of frame `frame`: ceil(frame * sampleRate * den / num), the inverse (frameAtSample of it is
// `frame`, and of the sample before it `frame - 1`).
int64_t sampleAtFrame(const Rate& r, int64_t frame, int64_t sampleRate);

}  // namespace gl::tc
