// Gridline - J-91: interface motion switches; J-97: the metronome tick.
//
// Settings > Interface > Motion "Interface animations" (ui.animations, on by
// default) is the master switch of decorative motion: off (or while the
// system asks for reduced motion) the metronome icon stays still, key and pad
// lights switch instead of fading, snapped drags and wheel steps jump instead
// of gliding and scroll edges stay hard. That also saves the frames those
// animations would draw. Pure functions (unit tested in test_j91).
#pragma once

namespace gl::motion {

struct Switches {
  bool animations = true;   // the master switch, after reduced motion
  bool smoothSnap = true;   // J-37 / J-67 gliding drags
  bool smoothScroll = true; // J-67
  bool elastic = true;      // J-67
  bool smoothZoom = true;   // J-188 gliding zoom
};
// What is on, from the settings and the system's reduced-motion preference.
Switches effective(bool animations, bool smoothSnap, bool smoothScroll, bool elastic, bool smoothZoom, bool reducedMotion);
// The same with smooth zooming on (as before J-188).
Switches effective(bool animations, bool smoothSnap, bool smoothScroll, bool elastic, bool reducedMotion);

// The metronome icon's horizontal scale (+1 faces right, -1 mirrored) at song
// position `beats` (quarter notes or the metronome's beat): a hard tick-tock
// that snaps over exactly on each beat boundary, with no in-between frames.
// `anchorBeat` is the beat the ticking started in (metronome switched on or
// transport started): that beat shows the rest pose (+1), the next one is
// mirrored, and so on. +1 when `ticking` is false (metronome off, transport
// stopped, counting in, animations off / reduced motion) or the position is
// invalid, so toggling the metronome never animates: it just shows the rest pose.
double metronomeTick(double beats, bool ticking, double anchorBeat);

// Remembers where the ticking started so a toggle (or play) mid-beat holds the
// rest pose until the next beat boundary instead of jumping to a mirrored face.
class MetronomeTicker {
 public:
  double update(double beats, bool ticking);
  bool ticking() const { return ticking_; }
  double anchor() const { return anchor_; }  // the beat ticking started in (whole beats)

 private:
  bool ticking_ = false;
  double anchor_ = 0.0;
};


// K-475 A1: one gate for every decorative clock-driven motion (pulses, blinks,
// spinners, moving stripes, fades). The app sets it from motion::effective()
// (Interface animations, after the system's reduced-motion preference); the
// helpers below return a steady "rest" value while it is off, so a pulsing
// dot, a blinking caret or a turning spinner holds still. Information that
// moves (meters, playhead, progress amounts) never goes through these. The
// k475 lint test keeps sin/cos/fmod/% over ImGui::GetTime() out of src/app
// and src/packs unless it goes through motion::.
void setAnimations(bool on);
bool animationsOn();
// The decorative clock: `t` while animations are on, 0 while off (a still frame).
double clock(double t);
// A smooth 0..1 pulse, 0.5 + 0.5 sin(t * rate): `rest` while animations are off.
float pulse(double t, double rate, float rest = 1.0f);
// A blink: on for the first `onFraction` of every `period` seconds after `since`;
// always on while animations are off (a caret or record lamp stays lit).
bool blink(double t, double period, double onFraction, double since = 0.0);
// A 0..1 sawtooth, fmod(t * rate, 1): `rest` while animations are off.
float sweep(double t, double rate, float rest = 0.0f);
// A busy "..." counter 0..n-1 stepping `rate` times a second: n-1 while off.
int dots(double t, double rate, int n);
// A one-shot transition's progress (0 -> 1 over `seconds` from `start`): 1 at
// once while animations are off, so fades and slides jump to their end.
float ease(double t, double start, double seconds);

}  // namespace gl::motion
