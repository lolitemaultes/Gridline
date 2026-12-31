// Gridline - J-91: interface motion switches and the metronome tick (see Motion.h).
#include "Motion.h"
#include <algorithm>
#include <cmath>

namespace gl::motion {

Switches effective(bool animations, bool smoothSnap, bool smoothScroll, bool elastic, bool smoothZoom, bool reducedMotion) {
  Switches s;
  s.animations = animations && !reducedMotion;
  s.smoothSnap = s.animations && smoothSnap;
  s.smoothScroll = s.animations && smoothScroll;
  s.elastic = s.animations && elastic;
  s.smoothZoom = s.animations && smoothZoom;
  return s;
}

Switches effective(bool animations, bool smoothSnap, bool smoothScroll, bool elastic, bool reducedMotion) {
  return effective(animations, smoothSnap, smoothScroll, elastic, true, reducedMotion);
}

double metronomeTick(double beats, bool ticking, double anchorBeat) {
  if (!ticking || !std::isfinite(beats) || beats < 0 || !std::isfinite(anchorBeat)) return 1.0;
  const double steps = std::fabs(std::floor(beats) - std::floor(anchorBeat));  // whole beats since the anchor
  return std::fmod(steps, 2.0) < 0.5 ? 1.0 : -1.0;
}

double MetronomeTicker::update(double beats, bool ticking) {
  if (ticking && !ticking_ && std::isfinite(beats) && beats >= 0) anchor_ = std::floor(beats);
  ticking_ = ticking && std::isfinite(beats) && beats >= 0;
  return metronomeTick(beats, ticking_, anchor_);
}


namespace {
bool gAnimations = true;
}
void setAnimations(bool on) { gAnimations = on; }
bool animationsOn() { return gAnimations; }
double clock(double t) { return gAnimations && std::isfinite(t) ? t : 0.0; }
float pulse(double t, double rate, float rest) {
  if (!gAnimations || !std::isfinite(t)) return rest;
  return static_cast<float>(0.5 + 0.5 * std::sin(t * rate));
}
bool blink(double t, double period, double onFraction, double since) {
  if (!gAnimations || !std::isfinite(t) || !(period > 0)) return true;
  const double u = std::fmod(std::max(0.0, t - since), period);
  return u < period * onFraction;
}
float sweep(double t, double rate, float rest) {
  if (!gAnimations || !std::isfinite(t)) return rest;
  const double u = std::fmod(t * rate, 1.0);
  return static_cast<float>(u < 0 ? u + 1.0 : u);
}
int dots(double t, double rate, int n) {
  if (n <= 0) return 0;
  if (!gAnimations || !std::isfinite(t) || t < 0) return n - 1;
  return static_cast<int>(static_cast<long long>(t * rate) % n);
}
float ease(double t, double start, double seconds) {
  if (!gAnimations || !(seconds > 0) || !std::isfinite(t)) return 1.0f;
  return static_cast<float>(std::clamp((t - start) / seconds, 0.0, 1.0));
}

}  // namespace gl::motion
