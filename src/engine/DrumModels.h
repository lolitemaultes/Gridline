// Gridline - the per-sample maths of the Kick and Snare drum voices, shared by the instruments
// (Generators.cpp) and their editors' pictures (PluginEditorsFlSynth.cpp), so a picture always
// shows the sound the instrument plays. Header-only, no allocation: safe on the audio thread.
#pragma once
#include <algorithm>
#include <cmath>
#include "Dsp.h"

namespace gl::drummodel {

// ---- Kick: a sine whose pitch falls from `p0` to `p1`, a sub an octave under the end pitch, a
// filtered noise click, a noise layer, a soft-clip drive and a low pass.
struct KickParams {
  double p0 = 220, p1 = 48, sweep = 0.06, decay = 0.45, click = 0.3, drive = 0.2;
  double sub = 0, clickTone = 4000, clickLen = 0.004, attack = 0, tone = 20000, noiseLvl = 0, noiseDec = 0.08;
  bool linear = false;
};
struct KickState {
  double t = 0, phase = 0, phase2 = 0;
  dsp::Svf clickF;
  dsp::OnePole tone;
};
// The parts of one sample: `out` is what the voice plays (before velocity, volume and choke).
struct KickParts {
  double out = 0, sub = 0, click = 0, amp = 0;
};
// The pitch at time t (Hz, before key tracking).
inline double kickPitchAt(double p0, double p1, double sweep, bool linear, double t) {
  const double env = linear ? std::max(0.0, 1.0 - t / (sweep * 3.0)) : std::exp(-t / sweep);
  return p1 + (p0 - p1) * env;
}
// The body's level at time t.
inline double kickAmpAt(double decay, double attack, double t) {
  double amp = std::exp(-t / (decay * 0.35));
  if (attack > 0 && t < attack) amp *= t / attack;
  return amp;
}
// The noise layer's level at time t (before its amount).
inline double kickNoiseAt(double noiseDec, double t) { return std::exp(-t / noiseDec); }
// The drive stage's curve.
inline double kickDriveGain(double drive) { return 1.0 + drive * 8.0; }
inline double kickShape(double s, double drive) {
  const double d = kickDriveGain(drive);
  return std::tanh(s * d) / std::tanh(d);
}
// At the first sample of a hit.
inline void kickStart(KickState& v, const KickParams& k, double sr) {
  v.clickF.set(sr, k.clickTone, 0.1);
  v.tone.setFreq(sr, k.tone);
}
// One sample at time v.t (the caller advances v.t). `p0` and `sweep` are the hit's own (variation),
// `tune` the key tracking ratio, `nz` one white noise sample.
inline KickParts kickStep(KickState& v, const KickParams& k, double dt, double p0, double sweep, double tune, double nz) {
  KickParts r;
  const double f = kickPitchAt(p0, k.p1, sweep, k.linear, v.t) * tune;
  v.phase += f * dt;
  v.phase2 += k.p1 * tune * 0.5 * dt;
  const double amp = kickAmpAt(k.decay, k.attack, v.t);
  double s = std::sin(dsp::kTwoPi * v.phase) * amp;
  if (k.sub > 0) {
    r.sub = k.sub * std::sin(dsp::kTwoPi * v.phase2) * amp;
    s += r.sub;
  }
  if (v.t < k.clickLen) {
    double band = 0;
    v.clickF.process(nz, &band);
    r.click = k.click * (nz * 0.5 + band) * (1.0 - v.t / k.clickLen);
    s += r.click;
  }
  if (k.noiseLvl > 0) s += k.noiseLvl * nz * 0.5 * kickNoiseAt(k.noiseDec, v.t);
  s = kickShape(s, k.drive);
  if (k.tone < 19900) s = v.tone.process(s);
  r.out = s;
  r.amp = amp;
  return r;
}

// ---- Snare: two detuned sines (a pitch drop on top), shaped harmonics, and band/high passed noise
// wires.
inline constexpr double kSnareMode2 = 1.47;     // the second shell mode, times the tune
inline constexpr double kSnareWireGain = 1.2;   // the wires' level
inline constexpr double kSnareBandMix = 1.5;    // the band pass share as the wires narrow
// The wire filter's damping for a width (1 = a plain high pass).
inline double snareWireDamp(double width) { return (1.0 - width) * 0.85 + 0.1 * width; }
// Velocity colour: the wires' frequency factor and the tilt shelf's gain (dB) at a velocity.
inline double snareVelToneFactor(double velTone, double vel) { return std::pow(2.0, velTone * (vel - 0.75) * 2.0); }
inline double snareTiltDb(double tilt, double velTone, double vel) { return tilt + velTone * (vel - 0.75) * 6.0; }
struct SnareParams {
  double tone = 0.5, snappy = 0.6, body = 0.12, ndec = 0.2, tuneHz = 190;
  double sweep = 0, sweepT = 0.02, band = 1800, width = 1, harm = 0;
};
struct SnareState {
  double t = 0, phase = 0, phase2 = 0;
  dsp::Svf hp;
};
// `body` and `wire` add up to the voice before its ring, click and tilt stages.
struct SnareParts {
  double body = 0, wire = 0, bodyRaw = 0, ab = 0, an = 0;
};
// At the first sample of a hit; `velTone` is the velocity's colour factor (1 = none).
inline void snareStart(SnareState& v, const SnareParams& k, double sr, double velTone) {
  v.hp.set(sr, k.band * velTone, snareWireDamp(k.width));
}
// The body's and the wires' envelopes at time t.
inline double snareBodyEnv(double body, double t) { return std::exp(-t / (body * 0.4)); }
inline double snareWireEnv(double ndec, double t) { return std::exp(-t / (ndec * 0.4)); }
inline SnareParts snareStep(SnareState& v, const SnareParams& k, double dt, double tune, double nz) {
  SnareParts r;
  const double f = k.tuneHz * tune * (k.sweep > 0 ? std::pow(2.0, k.sweep / 12.0 * std::exp(-v.t / k.sweepT)) : 1.0);
  v.phase += f * dt;
  v.phase2 += f * kSnareMode2 * dt;
  r.ab = snareBodyEnv(k.body, v.t);
  r.an = snareWireEnv(k.ndec, v.t);
  double bodyS = (std::sin(dsp::kTwoPi * v.phase) * (1 - k.tone * 0.5) + std::sin(dsp::kTwoPi * v.phase2) * k.tone * 0.6) * r.ab;
  // K-481: the rectified body's mean is subtracted (2|s| of a sine of amplitude A averages 4A/pi; the second
  // mode adds a little, taken at its own 4/pi share), so the harmonics add no DC.
  if (k.harm > 0)
    bodyS = bodyS * (1 - k.harm) + k.harm * (std::fabs(bodyS) * 2 - r.ab * (4.0 / dsp::kPi) * std::hypot(1 - k.tone * 0.5, k.tone * 0.6));
  if (k.harm < 0) bodyS = bodyS * (1 + k.harm) - k.harm * std::tanh(bodyS * 4);
  double band = 0, high = 0;
  v.hp.process(nz, &band, &high);
  const double wire = k.width >= 0.999 ? high : high * k.width + band * (1 - k.width) * kSnareBandMix;
  r.bodyRaw = bodyS;
  r.body = bodyS * (1.0 - k.snappy * 0.5);
  r.wire = wire * r.an * k.snappy * kSnareWireGain;
  return r;
}

}  // namespace gl::drummodel
