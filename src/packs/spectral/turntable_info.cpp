// Gridline — "spectral" pack: Turntable catalogue entries and factory presets:
// the effect (gl.turntablefx, K-23) and the 0.7.1 instrument (gl.turntable,
// hidden: old projects only). Ranges and defaults follow the reference deck
// (its stored internal values, linearly: Speed 1 = the sample's own speed,
// Turns 0 = no extra revolution); the instrument's note settings are Gridline's own.
#include "turntable.h"

namespace gl::packs::spectral {

namespace {
ParamDesc lin(const char* n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc tog(const char* n, double d) { return ParamDesc{n, "", 0, 1, d, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc ch(const char* n, std::vector<std::string> c, double d) {
  const double mx = static_cast<double>(c.size() - 1);
  return ParamDesc{n, "", 0, mx, d, ParamKind::Choice, ParamScale::Linear, std::move(c)};
}
using V = std::vector<std::pair<int, float>>;

// The deck's parameters (the reference's 14 and the kept state), laid out as `L`.
void deckParams(PluginInfo& p, const TurntableLayout& L) {
  p.params.resize(static_cast<size_t>(L.count));
  p.params[TtPosition] = lin("Position", "%", 0, 1, 0);
  p.params[TtMute] = tog("Mute", 0);
  p.params[TtSpeed] = lin("Speed", "%", 0, 2, 1);
  p.params[TtAccel] = lin("Acceleration", "%", 0, 1, 0.25);
  p.params[TtPan] = lin("Pan", "pan", -1, 1, 0);
  p.params[TtVolume] = lin("Volume", "%", 0, 1, 0.78);
  p.params[TtHold] = tog("Hold", 0);
  p.params[TtSense] = lin("Sensitivity", "%", 0, 1, 0.5);
  p.params[TtTransport] = ch("Motor", {"Reverse", "Pause", "Forward"}, 1);
  p.params[TtSmooth1] = lin("Settle", "%", 0, 1, 0.5);
  p.params[TtSmooth2] = lin("Momentum", "%", 0, 1, 0.908);
  p.params[TtSmooth3] = lin("Stiffness", "%", 0, 1, 0.999);
  p.params[TtSmooth4] = lin("Carry", "%", 0, 1, 0.4);
  p.params[TtTurns] = lin("Turns", "", -9, 9, 0);
  p.params[static_cast<size_t>(L.timecode)] =
      ch("Timecode", {"Off", "Vinyl 1 A", "Vinyl 1 B", "CD 1", "Vinyl 2 A", "Vinyl 2 B", "Vinyl 3 A", "Vinyl 3 B", "CD 2"}, 0);
  p.params[static_cast<size_t>(L.riaa)] = tog("Phono preamp", 0);
  p.params[static_cast<size_t>(L.zoom)] = tog("Large editor", 0);
  p.params[static_cast<size_t>(L.empty)] = tog("Empty deck", 0);
}
}  // namespace

PluginInfo turntableFxInfo() {
  PluginInfo p{kTurntableFx, "Turntable", "Misc", PluginKind::Effect, {}, true, {}};
  deckParams(p, kTtFxLayout);
  p.presets = {
      {"Deck", {}},
      {"Spinning deck", V{{TtTransport, 2.f}}},
      {"Heavy platter", V{{TtAccel, 0.04f}, {TtSmooth2, 0.98f}, {TtSmooth4, 0.7f}}},
      {"Quick hand", V{{TtAccel, 0.8f}, {TtSmooth1, 0.1f}, {TtSmooth2, 0.6f}, {TtSense, 0.75f}}},
      {"Half-speed spin", V{{TtTransport, 2.f}, {TtSpeed, 0.5f}, {TtAccel, 0.1f}}},
      {"Reverse deck", V{{TtTransport, 0.f}}},
      {"Slow motor", V{{TtTransport, 2.f}, {TtSpeed, 0.75f}}},
      {"Fast motor", V{{TtTransport, 2.f}, {TtSpeed, 1.4f}}},
      {"Loose belt", V{{TtTransport, 2.f}, {TtSpeed, 0.9f}, {TtAccel, 0.15f}, {TtSmooth2, 0.95f}, {TtSmooth3, 0.98f}, {TtSmooth4, 0.6f}}},
      {"Light platter", V{{TtTransport, 2.f}, {TtSpeed, 1.1f}, {TtAccel, 0.6f}, {TtSmooth2, 0.7f}, {TtSmooth4, 0.2f}}},
  };
  p.editorWidth = 880;
  p.ownTitleBand = true;
  return p;
}

PluginInfo turntableInfo() {
  PluginInfo p{kTurntableInst, "Turntable (old)", "Sampler", PluginKind::Generator, {}, true, {}};
  deckParams(p, kTtInstLayout);
  p.params[TtNotes] = ch("Notes", {"Off", "Motor", "Cue + motor"}, 2);
  p.params[TtKeyTrack] = tog("Key track", 1);
  p.params[TtCue] = lin("Cue", "%", 0, 1, 0);
  p.presets = {
      {"Deck", {}},
      {"Spinning deck", V{{TtTransport, 2.f}, {TtNotes, 0.f}}},
      {"Heavy platter", V{{TtAccel, 0.04f}, {TtSmooth2, 0.98f}, {TtSmooth4, 0.7f}}},
      {"Quick hand", V{{TtAccel, 0.8f}, {TtSmooth1, 0.1f}, {TtSmooth2, 0.6f}, {TtSense, 0.75f}}},
      {"Tape stop keys", V{{TtNotes, 1.f}, {TtAccel, 0.08f}, {TtKeyTrack, 0.f}}},

      // K-481 bank (2026-12-15): new presets (sample-shaping: unity gain against the source).
      {"Slow motor", V{{TtTransport, 2.f}, {TtNotes, 0.f}, {TtSpeed, 0.75f}, {TtVolume, 1.0000f}}},
      {"Reverse spin", V{{TtTransport, 0.f}, {TtNotes, 0.f}, {TtVolume, 1.0000f}}},
      {"Fast motor", V{{TtTransport, 2.f}, {TtNotes, 0.f}, {TtSpeed, 1.4f}, {TtVolume, 0.9501f}}},
      {"Soft start", V{{TtNotes, 1.f}, {TtAccel, 0.1f}, {TtSmooth1, 0.8f}, {TtVolume, 1.0000f}}},
      {"Snappy start", V{{TtNotes, 1.f}, {TtAccel, 0.9f}, {TtSmooth1, 0.2f}, {TtVolume, 1.0000f}}},
      {"Light platter", V{{TtAccel, 0.6f}, {TtSmooth2, 0.7f}, {TtSmooth4, 0.2f}, {TtVolume, 1.0000f}}},
      {"Loose belt", V{{TtAccel, 0.15f}, {TtSmooth2, 0.95f}, {TtSmooth3, 0.98f}, {TtSmooth4, 0.6f}, {TtVolume, 1.0000f}}},
      {"Keyed deck", V{{TtNotes, 2.f}, {TtKeyTrack, 1.f}, {TtAccel, 0.5f}, {TtVolume, 1.0000f}}},
      {"Cue halfway", V{{TtNotes, 2.f}, {TtCue, 0.5f}, {TtVolume, 1.0000f}}},
      {"Drifting motor", V{{TtTransport, 2.f}, {TtNotes, 0.f}, {TtSpeed, 0.9f}, {TtAccel, 0.03f}, {TtSmooth2, 0.99f}, {TtVolume, 1.0000f}}},
      {"Twitchy hand", V{{TtSense, 0.95f}, {TtSmooth1, 0.05f}, {TtAccel, 0.7f}, {TtVolume, 1.0000f}}},
  };
  p.editorWidth = 880;
  p.ownTitleBand = true;
  p.hidden = true;  // K-23: Turntable is the effect now; this plays 0.7.1 projects as they were
  return p;
}

}  // namespace gl::packs::spectral
