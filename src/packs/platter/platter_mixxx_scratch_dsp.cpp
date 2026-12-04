// Gridline: "platter" pack: the controller jog wheel's scratch code, ported from Mixxx.
//
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Derived from Mixxx 2.4.2 (https://mixxx.org, https://github.com/mixxxdj/mixxx, tag 2.4.2):
// src/util/alphabetafilter.h, src/util/rotary.cpp,
// src/controllers/scripting/legacy/controllerscriptinterfacelegacy.cpp,
// src/engine/controls/ratecontrol.cpp, src/engine/bufferscalers/enginebufferscalelinear.cpp.
// Mixxx 2.4.2, Digital DJ'ing software. Copyright (C) 2001-2024 Mixxx Development Team.
// Modified for Gridline (2026); see platter_mixxx_scratch.h for what changed.
//
// This file is free software; you can redistribute it and/or modify it under the terms of the GNU
// General Public License as published by the Free Software Foundation; either version 2 of the
// License, or (at your option) any later version. Gridline as a whole is distributed under the GNU
// General Public License version 3 (see LICENSE). This file is distributed in the hope that it will
// be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
// FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.
#include "platter_mixxx_scratch.h"

#include <cmath>

namespace gl::packs::platter::mixxx {

// alphabetafilter.h AlphaBetaFilter::observation
void AlphaBetaFilter::observation(double dx) {
  if (!initialized_) return;
  const double predicted_x = x_ + v_ * dt_;
  const double predicted_v = v_;
  const double residual_x = dx - predicted_x;
  x_ = predicted_x + residual_x * alpha_;
  v_ = predicted_v + residual_x * beta_ / dt_;
  // relative to previous
  x_ -= dx;
}

// rotary.cpp Rotary::filter (calibration 1)
double Rotary::filter(double value) {
  buf_[static_cast<size_t>(pos_)] = value;
  pos_ = (pos_ + 1) % length_;
  double magnitude = 0.;
  for (int i = 0; i < length_; i++) magnitude += buf_[static_cast<size_t>(i)];
  magnitude /= static_cast<double>(length_);
  return magnitude;
}

// rotary.cpp Rotary::setFilterLength
void Rotary::setFilterLength(int i) {
  if (i > kMaxLength) length_ = kMaxLength;
  else if (i < 1) length_ = 1;
  else length_ = i;
  pos_ %= length_;
}

// controllerscriptinterfacelegacy.cpp ControllerScriptInterfaceLegacy::scratchEnable
void ScratchFilter::enable(double now, double intervalsPerRev, double rpm, double alpha, double beta, bool ramp, bool playing, double deckRate) {
  // If we're already scratching this deck, override that with this request (the timer restarts)
  // Controller resolution in intervals per second at normal speed (rev/min * ints/rev * mins/sec).
  const double intervalsPerSecond = (rpm * intervalsPerRev) / 60.0;
  if (intervalsPerSecond == 0.0) return;
  dx_ = 1.0 / intervalsPerSecond;
  accum_ = 0.0;
  ramp_ = false;
  rampFactor_ = 0.001;
  // Ramp velocity, default to stopped.
  double initVelocity = 0.0;
  // If ramping is desired, figure out the deck's current speed
  if (ramp) {
    if (scratch2Enable_) {
      // the deck is already being scratched: the filter's initial velocity is the scratch speed
      initVelocity = scratch2_;
    } else if (playing) {
      // the deck is playing: the filter's initial velocity is the playback speed
      initVelocity = deckRate;
    }
  }
  if (alpha != 0.0 && beta != 0.0) filter_.init(kAlphaBetaDt, initVelocity, alpha, beta);
  else filter_.init(kAlphaBetaDt, initVelocity);  // the filter's defaults
  timer_ = true;
  start_ = now;
  n_ = 1;
  scratch2Enable_ = true;
}

// controllerscriptinterfacelegacy.cpp ControllerScriptInterfaceLegacy::scratchProcess
void ScratchFilter::process(double now) {
  // Give the filter a data point:
  // If we're ramping to end scratching and the wheel hasn't been turned very recently (spinback
  // after lift-off,) feed fixed data
  // (Mixxx's clock counts whole nanoseconds: a nanosecond of rounding here counts as none)
  if (ramp_ && (now - lastMovement_) >= kScratchTimerSec - 1e-9) {
    filter_.observation(rampTo_ * rampFactor_);
  } else {
    // This will (and should) be 0 if no net ticks have been accumulated (i.e. the wheel is stopped)
    filter_.observation(dx_ * accum_);
  }
  const double newRate = filter_.predictedVelocity();
  // Actually do the scratching
  scratch2_ = newRate;
  // Reset accumulator
  accum_ = 0;
  // End scratching if we're ramping and the current rate is really close to the rampTo value
  if (ramp_ && std::fabs(rampTo_ - newRate) <= 0.00001) {
    // Not ramping no mo'; clear scratch2_enable to end scratching
    ramp_ = false;
    scratch2Enable_ = false;
    timer_ = false;
    dx_ = 0.0;
  }
}

// controllerscriptinterfacelegacy.cpp ControllerScriptInterfaceLegacy::scratchDisable
void ScratchFilter::disable(double now, bool ramp, bool playing, double deckRate) {
  rampTo_ = 0.0;
  // If no ramping is desired, disable scratching immediately
  if (!ramp) {
    // (the timer still runs: scratchProcess stops it; it is not heard)
    scratch2Enable_ = false;
  } else if (playing) {
    // If so, set the target velocity to the playback speed
    rampTo_ = deckRate;
  }
  lastMovement_ = now;
  ramp_ = true;  // Activate the ramping in scratchProcess()
}

// (Gridline)
void ScratchFilter::restart(double now, double x, double v, double intervalsPerRev, double rpm, double alpha, double beta, bool ramp, double rampTo) {
  const double intervalsPerSecond = (rpm * intervalsPerRev) / 60.0;
  if (intervalsPerSecond == 0.0) return;
  dx_ = 1.0 / intervalsPerSecond;
  accum_ = 0.0;
  rampFactor_ = 0.001;
  ramp_ = ramp;
  rampTo_ = rampTo;
  lastMovement_ = -1e300;
  if (alpha != 0.0 && beta != 0.0) filter_.init(kAlphaBetaDt, v, alpha, beta);
  else filter_.init(kAlphaBetaDt, v);
  filter_.setState(x, v);
  timer_ = true;
  start_ = now;
  n_ = 1;
  scratch2Enable_ = true;
  scratch2_ = v;
}

// ratecontrol.cpp RateControl::calculateSpeed (the scratch2 and jog terms)
double calculateSpeed(bool paused, double speed, bool scratch2Enable, double scratch2, double jogFactor) {
  double rate;
  // Don't trust values from m_pScratch2
  if (std::isnan(scratch2)) scratch2 = 0.0;
  if (paused) {
    // Stopped. Wheel, jog and scratch controller all scrub through audio.
    if (scratch2Enable) rate = scratch2 + jogFactor;
    else rate = jogFactor * kPausedJogMultiplier;
  } else {
    // New scratch behavior - overrides playback speed (and old behavior)
    if (scratch2Enable) rate = scratch2;
    else rate = speed > 0.0 ? speed : 0.0;  // (don't go backwards)
    rate += jogFactor;
  }
  return rate;
}

// enginebufferscalelinear.cpp EngineBufferScaleLinear::scaleBuffer / do_scale: "Smoothly
// interpolate to new playback rate": rate_delta = rate_diff / bufferSizeFrames, and each output
// frame moves the read place by rate_add, which starts at rate_old and grows by rate_delta after
// every frame; a change of direction plays the first half of the buffer (frames / 2) from the old
// rate to zero and the second half from zero to the new rate.
double bufferRate(double oldRate, double newRate, double frames, double j) {
  if (frames <= 0.0 || j >= frames) return newRate;
  if (j < 0.0) return oldRate;
  if (oldRate * newRate < 0) {
    const double half = std::floor(frames / 2);
    if (j < half) return oldRate - oldRate * j / half;
    return newRate * (j - half) / (frames - half);
  }
  return oldRate + (newRate - oldRate) * j / frames;
}

double bufferTravel(double oldRate, double newRate, double frames, double j0, int n) {
  double s = 0.0;
  for (int i = 0; i < n; ++i) s += bufferRate(oldRate, newRate, frames, j0 + i);
  return s;
}

}  // namespace gl::packs::platter::mixxx
