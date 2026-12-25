#include "Remote.h"
#include "ClampSafe.h"
#include "I18n.h"
#include "KeyCaps.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace gl {

using i18n::N_;

namespace {
double clamp01(double x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }
}  // namespace

bool remoteMatches(const ControllerLink& l, const MidiMessage& m) {
  if (l.port >= 0 && m.port >= 0 && l.port != m.port) return false;
  if (l.midiChannel >= 0 && l.midiChannel != m.channel()) return false;
  if (l.hiRes) return false;  // 14-bit CCs, NRPN and RPN run on decoded events (LinkCapture.h)
  const int k = m.kind();
  switch (l.source) {
    case RemoteSource::CC: return k == 0xB0 && m.d1 == l.cc;
    case RemoteSource::Note: return (k == 0x90 || k == 0x80) && m.d1 == l.cc;
    case RemoteSource::PitchBend: return k == 0xE0;
    case RemoteSource::ChannelPressure: return k == 0xD0;
    case RemoteSource::KeyPressure: return k == 0xA0 && m.d1 == l.cc;
    case RemoteSource::Program: return k == 0xC0 && m.d1 == l.cc;
    default: return false;
  }
}

double remoteInput(const ControllerLink& l, const MidiMessage& m) {
  switch (l.source) {
    case RemoteSource::CC: return m.d2 / 127.0;
    case RemoteSource::Note: return m.noteOn() ? m.d2 / 127.0 : 0.0;
    case RemoteSource::PitchBend: return ((m.d2 & 0x7F) << 7 | (m.d1 & 0x7F)) / 16383.0;
    case RemoteSource::ChannelPressure: return m.d1 / 127.0;
    case RemoteSource::KeyPressure: return m.d2 / 127.0;
    case RemoteSource::Program: return 1.0;
    default: return 0.0;
  }
}

bool remoteButtonDown(const ControllerLink& l, const MidiMessage& m) {
  switch (l.source) {
    case RemoteSource::Note: return m.noteOn();
    case RemoteSource::CC: return m.d2 >= 64;
    case RemoteSource::Program: return true;
    default: return remoteInput(l, m) >= 0.5;
  }
}

int decodeRelative(RemoteEncoder e, int v) {
  v &= 0x7F;
  switch (e) {
    case RemoteEncoder::TwosComplement: return v < 64 ? v : v - 128;
    case RemoteEncoder::BinaryOffset: return v - 64;
    case RemoteEncoder::SignBit: return (v & 0x40) ? -(v & 0x3F) : (v & 0x3F);
    default: return 0;
  }
}

int encodeRelative(RemoteEncoder e, int d) {
  d = std::clamp(d, -63, 63);
  switch (e) {
    case RemoteEncoder::TwosComplement: return d >= 0 ? d : 128 + d;
    case RemoteEncoder::BinaryOffset: return 64 + d;
    case RemoteEncoder::SignBit: return d >= 0 ? d : (0x40 | -d);
    default: return 0;
  }
}

double remoteCurve(const ControllerLink& l, double u, const Expr* formula) {
  u = clamp01(u);
  if (l.invert) u = 1.0 - u;
  if (l.curve == ModCurve::Formula) {
    if (!formula || formula->empty()) return u;
    double v = formula->eval(&u);
    return std::isfinite(v) ? clamp01(v) : 0.0;
  }
  return applyModCurve(l.curve, u, l.curveShape);  // (not the audio thread: a drawn curve reads its points)
}

double RemoteMapper::lastInput(const ControllerLink& l) const {
  auto it = st_.find(key(l));
  return it == st_.end() ? -1.0 : it->second.lastU;
}

bool remoteInverted(const ControllerLink& l) {
  return (l.invert != (l.curve == ModCurve::Inverted)) != (l.max < l.min);
}

bool compileRemoteFormula(const std::string& text, Expr& out, std::string* err) {
  return out.compile(text.empty() ? "input" : text, {"input"}, err);
}

const std::vector<RemotePreset>& remotePresets() {
  static const std::vector<RemotePreset> p = {
      {"Absolute", "Linear", ModCurve::Linear, nullptr, RemoteEncoder::Absolute, 1, RemoteButton::Value},
      {"Absolute", "Inverted", ModCurve::Inverted, nullptr, RemoteEncoder::Absolute, 1, RemoteButton::Value},
      {"Absolute", "Fast rise", ModCurve::Log, nullptr, RemoteEncoder::Absolute, 1, RemoteButton::Value},
      {"Absolute", "Slow rise", ModCurve::InvLog, nullptr, RemoteEncoder::Absolute, 1, RemoteButton::Value},
      {"Absolute", "On / off at half way", ModCurve::Switch, nullptr, RemoteEncoder::Absolute, 1, RemoteButton::Value},
      {"Absolute", "8 steps", ModCurve::Steps, nullptr, RemoteEncoder::Absolute, 1, RemoteButton::Value},
      {"Absolute", "Lower half only", ModCurve::FirstHalf, nullptr, RemoteEncoder::Absolute, 1, RemoteButton::Value},
      {"Absolute", "Upper half only", ModCurve::LastHalf, nullptr, RemoteEncoder::Absolute, 1, RemoteButton::Value},
      {"Absolute", "Centre dead zone", ModCurve::DeadZone, nullptr, RemoteEncoder::Absolute, 1, RemoteButton::Value},
      {"Absolute", "Centre at value 64", ModCurve::Formula,
       "input*127 <= 64 ? input*127/128 : 0.5 + (input*127 - 64)/126", RemoteEncoder::Absolute, 1, RemoteButton::Value},
      {"Absolute", "Semitone steps (24)", ModCurve::Formula, "round(input*24)/24", RemoteEncoder::Absolute, 1,
       RemoteButton::Value},
      {"Absolute", "Squared", ModCurve::Formula, "input^2", RemoteEncoder::Absolute, 1, RemoteButton::Value},
      {"Absolute", "Smooth S", ModCurve::Formula, "smoothstep(0, 1, input)", RemoteEncoder::Absolute, 1,
       RemoteButton::Value},
      {"Relative", "Encoder: two's complement", ModCurve::Linear, nullptr, RemoteEncoder::TwosComplement, 1,
       RemoteButton::Value},
      {"Relative", "Encoder: offset 64", ModCurve::Linear, nullptr, RemoteEncoder::BinaryOffset, 1, RemoteButton::Value},
      {"Relative", "Encoder: sign bit", ModCurve::Linear, nullptr, RemoteEncoder::SignBit, 1, RemoteButton::Value},
      {"Relative", "Encoder, fine (1/4)", ModCurve::Linear, nullptr, RemoteEncoder::TwosComplement, 0.25f,
       RemoteButton::Value},
      {"Relative", "Encoder, coarse (x4)", ModCurve::Linear, nullptr, RemoteEncoder::TwosComplement, 4,
       RemoteButton::Value},
      {"Buttons", "Velocity sets value", ModCurve::Linear, nullptr, RemoteEncoder::Absolute, 1, RemoteButton::Value},
      {"Buttons", "Hold (momentary)", ModCurve::Linear, nullptr, RemoteEncoder::Absolute, 1, RemoteButton::Momentary},
      {"Buttons", "Toggle on press", ModCurve::Linear, nullptr, RemoteEncoder::Absolute, 1, RemoteButton::Toggle},
      {"Buttons", "Step up on press", ModCurve::Linear, nullptr, RemoteEncoder::Absolute, 1, RemoteButton::Increment},
  };
  return p;
}

void applyRemotePreset(ControllerLink& l, const RemotePreset& p) {
  l.curve = p.curve;
  l.formula = p.formula ? p.formula : "";
  l.encoder = p.encoder;
  l.sensitivity = p.sensitivity;
  l.button = p.button;
  l.invert = false;
}

const char* remoteSourceName(RemoteSource s) {
  static const char* n[] = {"Controller (CC)", "Note / pad", "Pitch bend", "Channel pressure", "Key pressure",
                            "Program change", "OSC address", "NRPN", "RPN"};
  int i = static_cast<int>(s);
  return i >= 0 && i < static_cast<int>(RemoteSource::Count) ? n[i] : "?";
}
const char* remoteTakeoverName(RemoteTakeover t) {
  static const char* n[] = {"Jump", "Pick up", "Scale"};
  int i = static_cast<int>(t);
  return i >= 0 && i < static_cast<int>(RemoteTakeover::Count) ? n[i] : "?";
}
const char* remoteEncoderName(RemoteEncoder e) {
  static const char* n[] = {"Absolute", "Relative: two's complement", "Relative: offset 64", "Relative: sign bit"};
  int i = static_cast<int>(e);
  return i >= 0 && i < static_cast<int>(RemoteEncoder::Count) ? n[i] : "?";
}
const char* remoteButtonName(RemoteButton b) {
  static const char* n[] = {"Value", "Hold", "Toggle", "Step up"};
  int i = static_cast<int>(b);
  return i >= 0 && i < static_cast<int>(RemoteButton::Count) ? n[i] : "?";
}
const char* remoteActionName(RemoteAction a) {
  static const char* n[] = {N_("(parameter)"), N_("Play / pause"), N_("Stop"), N_("Record"), N_("Pattern / song mode"), N_("Metronome"),
                            N_("Count-in"), N_("Step record"), N_("Loop record"), N_("Next pattern"), N_("Previous pattern"), N_("Undo"),
                            N_("Redo"), N_("Tap tempo"), N_("Launch pad"), N_("Launch scene"), N_("Stop track"), N_("Stop all clips"),
                            N_("Pads ring up"), N_("Pads ring down"), N_("Pads ring left"), N_("Pads ring right"), N_("Next scene"),
                            N_("Previous scene"), N_("Record loop layer"), N_("Undo loop layer"), N_("Back to arrangement"),
                            N_("Capture what I just played")};
  static_assert(sizeof n / sizeof n[0] == static_cast<size_t>(RemoteAction::Count), "a name per action");
  int i = static_cast<int>(a);
  return i >= 0 && i < static_cast<int>(RemoteAction::Count) ? n[i] : "?";
}

// (shown only: in the interface's language)
std::string remoteActionTarget(RemoteAction a, uint32_t arg) {
  const std::string n = i18n::tr(remoteActionName(a)), col = std::to_string(arg % 8 + 1), row = std::to_string(arg / 8 % 8 + 1);
  if (a == RemoteAction::LaunchRingSlot) return keycaps::fill(N_("%s (ring column %s, row %s)"), {n, col, row});
  if (a == RemoteAction::LaunchRingScene) return keycaps::fill(N_("%s (ring row %s)"), {n, col});
  if (a == RemoteAction::StopRingTrack) return keycaps::fill(N_("%s (ring column %s)"), {n, col});
  return n;
}

std::string midiNoteName(int note) {
  static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  note = std::clamp(note, 0, 127);
  return std::string(names[note % 12]) + std::to_string(note / 12);
}

std::string remoteSourceLabel(const ControllerLink& l) {
  std::string s;
  switch (l.source) {
    case RemoteSource::CC: s = "CC " + std::to_string(l.cc) + (l.hiRes ? " (14-bit)" : ""); break;
    case RemoteSource::Nrpn: s = "NRPN " + std::to_string(l.cc); break;
    case RemoteSource::Rpn: s = "RPN " + std::to_string(l.cc); break;
    case RemoteSource::Note: s = "Note " + midiNoteName(l.cc); break;
    case RemoteSource::PitchBend: s = "Pitch bend"; break;
    case RemoteSource::ChannelPressure: s = "Ch. pressure"; break;
    case RemoteSource::KeyPressure: s = "Key pressure " + midiNoteName(l.cc); break;
    case RemoteSource::Program: s = "Program " + std::to_string(l.cc + 1); break;
    case RemoteSource::Osc: return "OSC " + (l.oscAddress.empty() ? std::string("(no address)") : l.oscAddress);
    default: s = "?";
  }
  s += l.midiChannel >= 0 ? " · ch " + std::to_string(l.midiChannel + 1) : " · any ch";
  if (l.port >= 0) s += " · port " + std::to_string(l.port);
  return s;
}

// ---------------------------------------------------------------- mapper ----

uint64_t RemoteMapper::key(const ControllerLink& l) {
  uint64_t h = 1469598103934665603ull;
  auto mix = [&h](uint64_t v) {
    for (int i = 0; i < 8; ++i) {
      h ^= (v >> (i * 8)) & 0xFF;
      h *= 1099511628211ull;
    }
  };
  mix(l.action != RemoteAction::None ? 0 : l.owner);
  mix(l.action != RemoteAction::None ? 0 : l.index);
  mix(static_cast<uint64_t>(l.action));
  mix(static_cast<uint64_t>(l.source));
  mix(static_cast<uint64_t>(l.cc));
  mix(static_cast<uint64_t>(l.midiChannel + 1));
  mix(static_cast<uint64_t>(l.port + 1));
  mix(l.hiRes ? 1u : 0u);
  if (l.source == RemoteSource::Osc)
    for (char c : l.oscAddress) mix(static_cast<unsigned char>(c));
  return h;
}

const Expr* RemoteMapper::formula(const std::string& text) {
  auto it = exprs_.find(text);
  if (it == exprs_.end()) {
    if (exprs_.size() > 256) exprs_.clear();
    Expr e;
    compileRemoteFormula(text, e);
    it = exprs_.emplace(text, std::move(e)).first;
  }
  return &it->second;
}

bool RemoteMapper::trigger(const ControllerLink& l, const MidiMessage& m) {
  State& s = st_[key(l)];
  bool down = remoteButtonDown(l, m);
  bool rising = down && (!s.down || (l.source == RemoteSource::Note && m.noteOn()) || l.source == RemoteSource::Program);
  s.down = down;
  return rising;
}

bool RemoteMapper::waiting(const ControllerLink& l) const {
  if (l.takeover != RemoteTakeover::Pickup) return false;
  auto it = st_.find(key(l));
  return it != st_.end() && !it->second.picked && it->second.lastIn >= 0;
}

void RemoteMapper::forget(const ControllerLink& l) { st_.erase(key(l)); }

uint64_t RemoteMapper::configHashOf(const ControllerLink& l) {
  uint64_t h = 1469598103934665603ull;
  auto mix = [&h](uint64_t v) {
    for (int i = 0; i < 8; ++i) {
      h ^= (v >> (i * 8)) & 0xFF;
      h *= 1099511628211ull;
    }
  };
  auto bits = [](float f) -> uint32_t {
    uint32_t u = 0;
    static_assert(sizeof(u) == sizeof(f));
    std::memcpy(&u, &f, sizeof(u));
    return u;
  };
  mix(static_cast<uint64_t>(l.curve));
  mix(l.invert ? 1u : 0u);
  mix(bits(l.min));
  mix(bits(l.max));
  mix(static_cast<uint64_t>(l.takeover));
  mix(static_cast<uint64_t>(l.encoder));
  mix(static_cast<uint64_t>(l.button));
  for (char c : l.formula) mix(static_cast<unsigned char>(c));
  if (!l.curveShape.isDefault()) {  // 0.7.9 (a link with the default settings keeps its old hash)
    mix(static_cast<uint64_t>(l.curveShape.steps));
    mix(bits(l.curveShape.bend));
    for (const auto& p : l.curveShape.points) mix((static_cast<uint64_t>(bits(p.x)) << 32) ^ bits(p.y) ^ (static_cast<uint64_t>(bits(p.curve)) << 7) ^ p.kind);
  }
  return h;
}

bool RemoteMapper::process(const ControllerLink& l, const MidiMessage& m, double cur, double* out, double step) {
  State& s = st_[key(l)];
  const uint64_t ch = configHashOf(l);
  if (s.configHash != ch) {
    s = State{};
    s.configHash = ch;
  }
  const double lo = std::min(l.min, l.max), hi = std::max(l.min, l.max);
  // Someone else moved the parameter since this link last wrote it: pick it up again.
  if (s.lastOut >= 0 && std::fabs(cur - s.lastOut) > 1e-4) s.picked = false;
  auto write = [&](double v) {
    v = std::clamp(v, 0.0, 1.0);
    s.lastOut = v;
    *out = v;
    return true;
  };
  const Expr* f = l.curve == ModCurve::Formula ? formula(l.formula) : nullptr;

  // Relative encoders: each detent moves 1/128 of the range (× sensitivity).
  if (l.encoder != RemoteEncoder::Absolute && l.source == RemoteSource::CC) {
    int d = decodeRelative(l.encoder, m.d2);
    if (d == 0) return false;
    double delta = d * static_cast<double>(l.sensitivity) / 128.0 * (hi - lo);
    if (remoteInverted(l)) delta = -delta;
    s.picked = true;
    return write(gl::clampSafe(cur + delta, lo, hi));
  }

  // Notes, program changes and CC buttons.
  const bool buttonish = l.source == RemoteSource::Note || l.source == RemoteSource::Program ||
                         (l.source == RemoteSource::CC && l.button != RemoteButton::Value);
  if (buttonish) {
    bool down = remoteButtonDown(l, m);
    bool rising = down && (!s.down || (l.source == RemoteSource::Note && m.noteOn()) || l.source == RemoteSource::Program);
    s.down = down;
    switch (l.button) {
      case RemoteButton::Value:
        if (!down) return false;  // note-offs leave the value
        return write(remoteRange(l, remoteCurve(l, s.lastU = remoteInput(l, m), f)));
      case RemoteButton::Momentary:
        if (down && !rising) return false;
        return write(remoteRange(l, remoteCurve(l, down ? 1.0 : 0.0, f)));
      case RemoteButton::Toggle:
        if (!rising) return false;
        s.toggled = !s.toggled;
        return write(remoteRange(l, remoteCurve(l, s.toggled ? 1.0 : 0.0, f)));
      case RemoteButton::Increment: {
        if (!rising) return false;
        const double st = step > 0 ? step : 0.125;
        double v;
        if (remoteInverted(l)) {
          v = cur - st;
          if (v < lo - 1e-9) v = hi;
        } else {
          v = cur + st;
          if (v > hi + 1e-9) v = lo;
        }
        return write(gl::clampSafe(v, lo, hi));
      }
      default: return false;
    }
  }

  // Absolute controls.
  return absolute(l, s, remoteRange(l, remoteCurve(l, s.lastU = remoteInput(l, m), f)), cur, out);
}

bool RemoteMapper::absolute(const ControllerLink& l, State& s, double n, double cur, double* out) {
  const double lo = std::min(l.min, l.max), hi = std::max(l.min, l.max);
  auto write = [&](double v) {
    v = std::clamp(v, 0.0, 1.0);
    s.lastOut = v;
    *out = v;
    return true;
  };
  switch (l.takeover) {
    case RemoteTakeover::Pickup: {
      if (!s.picked) {
        bool near = std::fabs(n - cur) <= kPickupTolerance;
        bool crossed = s.lastIn >= 0 && (s.lastIn - cur) * (n - cur) <= 0;
        s.lastIn = n;
        if (!near && !crossed) return false;
        s.picked = true;
      }
      s.lastIn = n;
      return write(n);
    }
    case RemoteTakeover::Scale: {
      const double c = gl::clampSafe(cur, lo, hi);
      if (s.lastIn < 0 || std::fabs(n - c) <= kPickupTolerance) {
        bool first = s.lastIn < 0;
        s.lastIn = n;
        if (first && std::fabs(n - c) > kPickupTolerance) return false;  // no direction yet
        return write(n);
      }
      const double prev = s.lastIn;
      s.lastIn = n;
      double v;
      if (n > prev)
        v = hi - prev > 1e-9 ? c + (hi - c) * (n - prev) / (hi - prev) : hi;
      else if (n < prev)
        v = prev - lo > 1e-9 ? c - (c - lo) * (prev - n) / (prev - lo) : lo;
      else
        return false;
      return write(v);
    }
    default:
      s.lastIn = n;
      s.picked = true;
      return write(n);
  }
}

bool RemoteMapper::triggerOsc(const ControllerLink& l, double value, bool impulse) {
  State& s = st_[key(l)];
  if (impulse) {
    s.down = false;
    return true;
  }
  const bool down = value >= 0.5;
  const bool rising = down && !s.down;
  s.down = down;
  return rising;
}

bool RemoteMapper::processOsc(const ControllerLink& l, double value, bool impulse, double cur, double* out, double step) {
  State& s = st_[key(l)];
  const uint64_t ch = configHashOf(l);
  if (s.configHash != ch) {
    s = State{};
    s.configHash = ch;
  }
  const double lo = std::min(l.min, l.max), hi = std::max(l.min, l.max);
  if (s.lastOut >= 0 && std::fabs(cur - s.lastOut) > 1e-4) s.picked = false;
  auto write = [&](double v) {
    v = std::clamp(v, 0.0, 1.0);
    s.lastOut = v;
    *out = v;
    return true;
  };
  const Expr* f = l.curve == ModCurve::Formula ? formula(l.formula) : nullptr;
  if (!(value == value)) return false;  // NaN

  // Relative: the value is a signed number of steps (1/128 of the range each, x sensitivity).
  if (l.encoder != RemoteEncoder::Absolute) {
    if (impulse || value == 0) return false;
    double delta = std::clamp(value, -1024.0, 1024.0) * static_cast<double>(l.sensitivity) / 128.0 * (hi - lo);
    if (remoteInverted(l)) delta = -delta;
    s.picked = true;
    return write(gl::clampSafe(cur + delta, lo, hi));
  }
  // Buttons: 1 (or an impulse) presses, 0 releases.
  if (impulse || l.button != RemoteButton::Value) {
    const bool down = impulse || value >= 0.5;
    const bool rising = down && (!s.down || impulse);
    s.down = impulse ? false : down;
    switch (l.button) {
      case RemoteButton::Momentary:
        if (impulse) return false;
        if (down && !rising) return false;
        return write(remoteRange(l, remoteCurve(l, down ? 1.0 : 0.0, f)));
      case RemoteButton::Toggle:
        if (!rising) return false;
        s.toggled = !s.toggled;
        return write(remoteRange(l, remoteCurve(l, s.toggled ? 1.0 : 0.0, f)));
      case RemoteButton::Increment: {
        if (!rising) return false;
        const double st = step > 0 ? step : 0.125;
        double v;
        if (remoteInverted(l)) {
          v = cur - st;
          if (v < lo - 1e-9) v = hi;
        } else {
          v = cur + st;
          if (v > hi + 1e-9) v = lo;
        }
        return write(gl::clampSafe(v, lo, hi));
      }
      default:  // an impulse on a value link: the top of the range
        return write(remoteRange(l, remoteCurve(l, 1.0, f)));
    }
  }
  s.lastU = std::clamp(value, 0.0, 1.0);
  return absolute(l, s, remoteRange(l, remoteCurve(l, value, f)), cur, out);
}

// ---------------------------------------------------------------- velocity ----

const char* velocityCurveName(VelocityCurve c) {
  static const char* n[] = {"Linear", "Soft (lighter touch)", "Hard (heavier touch)", "Fixed"};
  int i = static_cast<int>(c);
  return i >= 0 && i < static_cast<int>(VelocityCurve::Count) ? n[i] : "?";
}

int applyVelocityCurve(VelocityCurve c, int v, int fixed) {
  if (v <= 0) return 0;
  double x = std::min(127, v) / 127.0;
  switch (c) {
    case VelocityCurve::Soft: x = std::pow(x, 0.6); break;
    case VelocityCurve::Hard: x = std::pow(x, 1.7); break;
    case VelocityCurve::Fixed: return std::clamp(fixed, 1, 127);
    default: break;
  }
  return std::clamp(static_cast<int>(std::lround(x * 127.0)), 1, 127);
}

}  // namespace gl
