// Gridline — "seltmann" pack: catalogue entry for Seltmann (gl.seltmann).
#include "../Packs.h"
#include "seltmann.h"
#include "seltmann_editor.h"

namespace gl::packs::seltmann {

namespace {

ParamDesc lin(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc lg(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Log, {}};
}
ParamDesc tog(const std::string& n, double d) { return ParamDesc{n, "", 0, 1, d, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc ch(const std::string& n, std::vector<std::string> c, double d) {
  const double mx = static_cast<double>(c.size() - 1);
  return ParamDesc{n, "", 0, mx, d, ParamKind::Choice, ParamScale::Linear, std::move(c)};
}

}  // namespace

void appendInfos(std::vector<PluginInfo>& v) {
  PluginInfo p{kType, "Seltmann", "Sampler", PluginKind::Generator, {}, true, {}};
  p.params.resize(SmCount);
  p.params[SmVolume] = lin("Volume", "%", 0, 1.25, 0.8);
  p.params[SmPan] = lin("Pan", "pan", -1, 1, 0);
  p.params[SmBaseNote] = lin("Base note", "note", 12, 115, 60);
  p.params[SmKeyMap] = ch("Key map", {"Slices", "Slot letters"}, KeySlices);
  p.params[SmSync] = ch("Tempo sync", {"Original", "Resample", "Stretch"}, SyncStretch);
  p.params[SmStretchMode] = ch("Stretch mode", {"Auto", "Transient", "Mono", "Rubber Band"}, 0);  // J-157: 0..2 the stretch, 3 Rubber Band
  p.params[SmStretchMode].hidden = true;  // K-535: one stretch since 0.7.8; kept so older projects load
  p.params[SmLock] = tog("Lock to song", 1);
  p.params[SmMono] = tog("Monophonic", 0);
  p.params[SmAttack] = lin("Attack", "ms", 0, 500, 0);
  p.params[SmDecay] = lin("Decay", "ms", 0, 2000, 0);
  p.params[SmSustain] = lin("Sustain", "%", 0, 1, 1);
  p.params[SmRelease] = lg("Release", "ms", 1, 2000, 10);
  p.params[SmDeclick] = lg("Declick", "ms", 0.3, 50, 3);
  p.params[SmSwing] = lin("Swing", "%", 0, 1, 0);
  p.params[SmPitch] = lin("Pitch", "st", -24, 24, 0);
  p.params[SmVelocity] = lin("Velocity to level", "%", 0, 1, 0.6);
  p.params[SmReverse] = tog("Reverse all", 0);
  p.params[SmGate] = lin("Gate", "%", 0.05, 1, 1);
  p.params[SmSpeed] = ch("Pattern speed", {"Half", "Normal", "Double"}, SpeedNormal);
  p.params[SmCutoff] = lg("Cutoff", "Hz", 20, 20000, 20000);
  p.params[SmReso] = lin("Resonance", "%", 0, 1, 0);
  // 0.7.8: the Ribbon editor (seltmann_ui.cpp) wants 1280 px; it reflows down to 1120.
  p.editorWidth = 1120;  // 0.7.8: Full fits a 1440 px screen unscaled (the library sits beside the waveform)
  p.editorMinWidth = 1120;
  // 0.7.8: the piano roll names a Seltmann channel's keys by its regions (and the pattern octave).
  p.instanceKeyNames = &instanceKeyNames;

  // Factory sounds (original). Chop layouts live in the editor's layout browser.
  p.presets.push_back({"Clean Chops", {}});
  p.presets.push_back({"Vinyl Sync", {{SmSync, SyncResample}}});
  p.presets.push_back({"Dusty Sampler", {{SmCutoff, 4200.f}, {SmReso, 0.15f}, {SmPitch, -1.f}, {SmSwing, 0.3f}}});
  p.presets.push_back({"Tight Gate", {{SmGate, 0.55f}, {SmRelease, 4.f}, {SmMono, 1.f}}});
  p.presets.push_back({"Soft Pads", {{SmAttack, 60.f}, {SmRelease, 400.f}, {SmDeclick, 12.f}}});
  p.presets.push_back({"Half-Time Feel", {{SmSpeed, SpeedHalf}, {SmGate, 0.9f}}});
  // K-481 bank (2026-12-15): new presets (sample-shaping: unity gain against the source).
  p.presets.push_back({"Reverse Chops", {{SmReverse, 1.f}, {SmDeclick, 8.f}, {SmVolume, 0.7556f}}});
  p.presets.push_back({"Low Chops", {{SmPitch, -12.f}, {SmSync, SyncResample}, {SmVolume, 0.8491f}}});
  p.presets.push_back({"Bright Pitch Up", {{SmPitch, 5.f}, {SmCutoff, 16000.f}, {SmVolume, 0.9073f}}});
  p.presets.push_back({"Dark Lowpass", {{SmCutoff, 1500.f}, {SmReso, 0.25f}, {SmVolume, 0.8393f}}});
  p.presets.push_back({"Resonant Chops", {{SmCutoff, 2500.f}, {SmReso, 0.6f}, {SmVolume, 0.8268f}}});
  p.presets.push_back({"Stretch Sync", {{SmSync, SyncStretch}, {SmVolume, 0.8290f}}});
  p.presets.push_back({"Short Decay Chops", {{SmDecay, 180.f}, {SmSustain, 0.f}, {SmRelease, 20.f}, {SmVolume, 1.2500f}}});
  p.presets.push_back({"Slow Swell Chops", {{SmAttack, 250.f}, {SmRelease, 600.f}, {SmDeclick, 15.f}, {SmVolume, 0.9648f}}});
  p.presets.push_back({"Double-Time Stutter", {{SmSpeed, SpeedDouble}, {SmGate, 0.4f}, {SmMono, 1.f}, {SmVolume, 0.8290f}}});
  p.presets.push_back({"Swung Groove", {{SmSwing, 0.55f}, {SmGate, 0.75f}, {SmVolume, 0.8290f}}});
  v.push_back(std::move(p));
}

}  // namespace gl::packs::seltmann
