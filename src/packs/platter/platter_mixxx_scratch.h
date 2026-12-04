// Gridline: "platter" pack: the controller jog wheel's scratch code, ported from Mixxx.
//
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Derived from Mixxx 2.4.2 (https://mixxx.org, https://github.com/mixxxdj/mixxx, tag 2.4.2):
//   src/util/alphabetafilter.h            AlphaBetaFilter (itself "a C++ version of xwax's pitch.h,
//                                         Copyright (C) 2010 Mark Hills <mark@pogo.org.uk>")
//   src/util/rotary.h, src/util/rotary.cpp Rotary (the jog control's moving average)
//   src/controllers/scripting/legacy/controllerscriptinterfacelegacy.cpp
//                                         scratchEnable, scratchTick, scratchProcess, scratchDisable
//                                         (the 1 ms scratch timer, kAlphaBetaDt)
//   src/engine/controls/ratecontrol.cpp   RateControl::getJogFactor, the scratch2 / jog part of
//                                         RateControl::calculateSpeed (kPausedJogMultiplier)
//   src/engine/bufferscalers/enginebufferscalelinear.cpp
//                                         the rate ramp across one audio buffer (through zero at the
//                                         buffer's middle when the direction changes)
//   res/controllers/Pioneer-DDJ-200-scripts.js
//                                         DDJ200.touch / scratch / jog: scratchEnable(deck, 128,
//                                         33 1/3, 1/8, 1/256), ramped scratchDisable on release,
//                                         top turns to scratchTick, side turns to "jog"
//
// Mixxx 2.4.2, Digital DJ'ing software.
// Copyright (C) 2001-2024 Mixxx Development Team
//
// Modified for Gridline (2026): one deck per object instead of Mixxx's per-deck tables and Qt
// timers; time is passed in as seconds (the deck's sample clock) instead of mixxx::Time, and the
// 1 ms timer is run by the caller up to each event and each audio buffer (Gridline's audio thread:
// no allocation, no locks, no timers); the Rotary keeps a fixed array instead of a std::vector and
// has no calibration; the brake / spinback / soft start parts of scratchProcess are left out (Platter
// has its own motor); state accessors were added so Gridline's performance capture can restart the
// filter where a pass starts.
//
// This file is free software; you can redistribute it and/or modify it under the terms of the GNU
// General Public License as published by the Free Software Foundation; either version 2 of the
// License, or (at your option) any later version. Gridline as a whole is distributed under the GNU
// General Public License version 3 (see LICENSE). This file is distributed in the hope that it will
// be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
// FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.
#pragma once

#include <array>
#include <cstddef>

namespace gl::packs::platter::mixxx {

// controllerscriptinterfacelegacy.cpp: "Use 1ms for the Alpha-Beta dt. We're assuming the OS
// actually gives us a 1ms timer."
inline constexpr double kScratchTimerSec = 0.001;
inline constexpr double kAlphaBetaDt = kScratchTimerSec;
// ratecontrol.cpp: the jog control's filter length and its sensitivity while playing; stopped,
// the jog scrubs kPausedJogMultiplier times as fast.
inline constexpr int kJogFilterLength = 25;
inline constexpr double kJogSensitivity = 0.1;
inline constexpr double kPausedJogMultiplier = 18.0;

// util/alphabetafilter.h
// Given an initial position and velocity, learning parameters alpha and beta, and a series of
// input observations of the distance travelled, the filter predicts the real position and velocity.
class AlphaBetaFilter {
 public:
  // Prepare the filter for observations every dt seconds.
  void init(double dt, double v, double alpha = 1.0 / 512, double beta = (1.0 / 512) / 1024) {
    initialized_ = true;
    dt_ = dt;
    x_ = 0.0;
    v_ = v;
    alpha_ = alpha;
    beta_ = beta;
  }
  // Input an observation to the filter; in the last dt seconds the position has moved by dx.
  void observation(double dx);
  double predictedVelocity() const { return v_; }
  double predictedPosition() const { return x_; }
  // (Gridline: a pass's start state puts the filter back where it was)
  void setState(double x, double v) {
    x_ = x;
    v_ = v;
  }

 private:
  bool initialized_ = false;
  double dt_ = 0.0, x_ = 0.0, v_ = 0.0, alpha_ = 0.0, beta_ = 0.0;
};

// util/rotary.h / rotary.cpp: a moving average of the last `length` values (one per audio buffer).
class Rotary {
 public:
  static constexpr int kMaxLength = 50;  // rotary.cpp kiRotaryFilterMaxLen
  double filter(double value);
  void setFilterLength(int i);
  void clear() {
    buf_.fill(0.0);
    pos_ = 0;
  }
  // (Gridline) every value in the window is zero: the filter's output is zero until a new value.
  bool idle() const {
    for (int i = 0; i < length_; ++i)
      if (buf_[static_cast<size_t>(i)] != 0.0) return false;
    return true;
  }

 private:
  std::array<double, kMaxLength> buf_{};
  int length_ = kMaxLength;
  int pos_ = 0;
};

// The scratch part of ControllerScriptInterfaceLegacy for one deck: what a controller mapping's
// engine.scratchEnable / scratchTick / scratchDisable do, and the 1 ms timer (scratchProcess) that
// turns the accumulated wheel intervals into the deck's "scratch2" rate.
class ScratchFilter {
 public:
  // scratchEnable(deck, intervalsPerRev, rpm, alpha, beta, ramp). `scratch2Enabled` / `scratch2`:
  // the deck's controls now; `playing` / `deckRate`: isDeckPlaying / getDeckRate.
  void enable(double now, double intervalsPerRev, double rpm, double alpha, double beta, bool ramp, bool playing, double deckRate);
  // scratchTick(deck, interval)
  void tick(double now, double interval) {
    lastMovement_ = now;
    accum_ += interval;
  }
  // scratchDisable(deck, ramp)
  void disable(double now, bool ramp, bool playing, double deckRate);
  // The timer's ticks up to `now` (Gridline runs the timer: Qt's 1 ms timer in Mixxx). The ticks
  // are counted from the timer's start, and one within a nanosecond of `now` counts as before it
  // (a wheel message on the timer's tick is taken by the next one, whatever the rounding).
  void runUntil(double now) {
    while (timer_ && next() <= now + 1e-9) {
      process(next());
      ++n_;
    }
  }
  // scratchProcess: one tick of the timer at `now`.
  void process(double now);
  // The scratch has ended (or was stopped from outside): no timer, scratch2_enable off.
  void stop() {
    timer_ = false;
    scratch2Enable_ = false;
    ramp_ = false;
    dx_ = 0.0;
  }
  // (Gridline) a fresh deck's state: no scratch, the scratch2 control at 0 (a pass starts so).
  void reset() {
    stop();
    scratch2_ = 0.0;
    accum_ = 0.0;
    rampTo_ = 0.0;
  }
  // (Gridline) restarts the timer at `now` with the filter at x, v: where a performance pass starts
  // (its capture and its replay start alike). Intervals not yet taken in are dropped.
  void restart(double now, double x, double v, double intervalsPerRev, double rpm, double alpha, double beta, bool ramp, double rampTo);

  bool scratch2Enable() const { return scratch2Enable_; }
  double scratch2() const { return scratch2_; }
  bool timerOn() const { return timer_; }
  bool ramping() const { return ramp_; }
  double rampTo() const { return rampTo_; }
  double position() const { return filter_.predictedPosition(); }
  double velocity() const { return filter_.predictedVelocity(); }

 private:
  AlphaBetaFilter filter_;
  double dx_ = 0.0;             // m_dx: seconds of record per interval at the nominal speed
  double accum_ = 0.0;          // m_intervalAccumulator
  double rampTo_ = 0.0;         // m_rampTo
  double rampFactor_ = 0.001;   // m_rampFactor
  double lastMovement_ = -1e300;  // m_lastMovement (s)
  bool ramp_ = false;           // m_ramp
  bool timer_ = false;          // the 1 ms timer runs
  double start_ = 0.0;          // its start (s)
  long long n_ = 1;             // its next tick: start_ + n_ ms
  double next() const { return start_ + static_cast<double>(n_) * kScratchTimerSec; }
  bool scratch2Enable_ = false;  // the deck's scratch2_enable control
  double scratch2_ = 0.0;        // the deck's scratch2 control
};

// RateControl::calculateSpeed, the part a jog wheel drives (no search, wheel, vinyl control,
// temporary rate or sync): the deck's rate for the next audio buffer. `speed`: the deck's own rate
// (rate_ratio) while it plays; `jogFactor`: getJogFactor() for this buffer.
double calculateSpeed(bool paused, double speed, bool scratch2Enable, double scratch2, double jogFactor);

// EngineBufferScaleLinear: the rate of frame `j` (0 = the buffer's first) of a buffer of `frames`
// frames that goes from `oldRate` to `newRate`: frame j advances the read place by
// oldRate + j * (newRate - oldRate) / frames; when the direction changes, the first half goes from
// oldRate to zero and the second half from zero to newRate. Past the buffer: newRate.
double bufferRate(double oldRate, double newRate, double frames, double j);
// The read place's travel over frames j0 .. j0 + n - 1 of that buffer (the sum of their rates).
double bufferTravel(double oldRate, double newRate, double frames, double j0, int n);

}  // namespace gl::packs::platter::mixxx
