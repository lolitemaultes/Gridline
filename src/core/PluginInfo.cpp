#include "../packs/Packs.h"
#include "PluginInfo.h"
#include "FlexStandin.h"
#include "I18n.h"
#include "Json.h"
#include <cmath>
#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <functional>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <cstdio>
#include "PluginParams.h"

namespace gl {

double ParamDesc::toNormalized(double v) const {
  v = clamp(v);
  if (kind == ParamKind::Choice) {
    double hi = choices.empty() ? max : static_cast<double>(choices.size() - 1);
    return hi > 0 ? v / hi : 0.0;
  }
  if (max <= min) return 0.0;
  if (scale == ParamScale::Log && min > 0) return std::log(v / min) / std::log(max / min);
  if (scale == ParamScale::Cubic) return 0.5 + 0.5 * std::cbrt((2.0 * v - min - max) / (max - min));
  if (scale == ParamScale::Curve501) return std::log(1.0 + 500.0 * (v - min) / (max - min)) / std::log(501.0);
  if (scale == ParamScale::Detent && def > min && def < max) return v <= def ? 0.5 * (v - min) / (def - min) : 0.5 + 0.5 * (v - def) / (max - def);
  return (v - min) / (max - min);
}

double ParamDesc::fromNormalized(double n) const {
  n = n < 0 ? 0 : (n > 1 ? 1 : n);
  if (kind == ParamKind::Choice) {
    double hi = choices.empty() ? max : static_cast<double>(choices.size() - 1);
    return clamp(n * hi);
  }
  if (scale == ParamScale::Log && min > 0) return clamp(min * std::pow(max / min, n));
  if (scale == ParamScale::Cubic) {
    const double u = 2.0 * n - 1.0;
    return clamp(0.5 * (min + max) + 0.5 * (max - min) * u * u * u);
  }
  if (scale == ParamScale::Curve501) return clamp(min + (max - min) * (std::pow(501.0, n) - 1.0) / 500.0);
  if (scale == ParamScale::Detent && def > min && def < max) return clamp(n <= 0.5 ? min + 2.0 * n * (def - min) : def + (2.0 * n - 1.0) * (max - def));
  return clamp(min + n * (max - min));
}

bool ParamDesc::isDefault(double v) const {
  if (v != v) return false;
  return std::fabs(toNormalized(v) - toNormalized(def)) <= kDefaultEpsilon;
}

ParamDoubleClick paramDoubleClick(const ParamDesc& d, double value) {
  return d.isDefault(value) ? ParamDoubleClick::Type : ParamDoubleClick::Reset;
}

ParamDesc ParamDesc::displayed() const {
  ParamDesc d = *this;
  if (!mapped()) return d;
  d.min = std::min(toDisplay(min), toDisplay(max));
  d.max = std::max(toDisplay(min), toDisplay(max));
  d.def = toDisplay(def);
  d.dispScale = 1.0, d.dispOffset = 0.0;
  return d;
}

std::string ParamDesc::format(double v) const {
  v = clamp(v);
  if (mapped()) return displayed().format(toDisplay(v));  // K-538: the display mapping
  char buf[64];
  if (kind == ParamKind::Toggle) return v >= 0.5 ? "On" : "Off";
  if (kind == ParamKind::Choice) {
    size_t i = static_cast<size_t>(v);
    return i < choices.size() ? choices[i] : std::to_string(i);
  }
  if (unit == "Hz") {
    if (std::fabs(v) >= 1000)
      std::snprintf(buf, sizeof buf, "%.2f kHz", v / 1000.0);
    else if (std::fabs(v) < 10)
      std::snprintf(buf, sizeof buf, "%.2f Hz", v);
    else if (std::fabs(v) < 100)
      std::snprintf(buf, sizeof buf, "%.1f Hz", v);
    else
      std::snprintf(buf, sizeof buf, "%.0f Hz", v);
  } else if (unit == "s") {
    if (v < 1.0)
      std::snprintf(buf, sizeof buf, "%.0f ms", v * 1000.0);
    else
      std::snprintf(buf, sizeof buf, "%.2f s", v);
  } else if (unit == "ms") {
    std::snprintf(buf, sizeof buf, "%.1f ms", v);
  } else if (unit == "smp") {  // K-538: whole samples
    std::snprintf(buf, sizeof buf, "%.0f smp", v);
  } else if (unit == "rate") {  // J-104: hold rate; the top of the travel is "Off"
    if (v >= max - 0.5)
      return "Off";
    if (v >= 1000)
      std::snprintf(buf, sizeof buf, v >= 9995 ? "%.1f kHz" : "%.2f kHz", v / 1000.0);
    else
      std::snprintf(buf, sizeof buf, "%.0f Hz", v);
  } else if (unit == "hHz") {  // K-2: x100 Hz knob, its top (221) = off
    if (v >= 220.5) return "Off";
    std::snprintf(buf, sizeof buf, "%.1f kHz", std::round(v) / 10.0);
  } else if (unit == "q384") {  // K-2: 1/384 s steps
    std::snprintf(buf, sizeof buf, "%.0f ms", std::round(v) * 1000.0 / 384.0);
  } else if (unit == "ds") {  // K-2: 1/10 s steps
    std::snprintf(buf, sizeof buf, "%.1f s", std::round(v) / 10.0);
  } else if (unit == "k128" || unit == "k2048") {  // K-2: knob positions, 128 / 2048 = 100 %
    std::snprintf(buf, sizeof buf, "%.0f%%", std::round(v) * 100.0 / (unit == "k128" ? 128.0 : 2048.0));
  } else if (unit == "sep64") {  // K-2: stereo separation, -64 (wider) .. 64 (merged)
    const long k = std::lround(v);
    if (k == 0) return "Original";
    std::snprintf(buf, sizeof buf, k < 0 ? "%.0f%% wide" : "%.0f%% merged", std::fabs(static_cast<double>(k)) * 100.0 / 64.0);
  } else if (unit == "bits") {  // J-98: fractional bit depths are real (continuous step size): never rounded
    std::snprintf(buf, sizeof buf, "%.1f bits", v);
  } else if (unit == "pct") {  // J-92: the value is already in percent (0..100 ranges)
    std::snprintf(buf, sizeof buf, "%.0f%%", v);
  } else if (unit == "%") {
    std::snprintf(buf, sizeof buf, "%.0f%%", v * 100.0);
  } else if (unit == "dB") {
    std::snprintf(buf, sizeof buf, "%+.1f dB", v);
  } else if (unit == "st") {
    std::snprintf(buf, sizeof buf, "%+.0f st", v);
  } else if (unit == "ct") {
    std::snprintf(buf, sizeof buf, "%+.0f ct", v);
  } else if (unit == "pan") {
    // K-545i: the value in the interface language ("Centred" stayed English in de)
    if (std::fabs(v) < 0.005) return i18n::tr("Centred");
    std::snprintf(buf, sizeof buf, v < 0 ? i18n::tr("%.0f%% left") : i18n::tr("%.0f%% right"), std::fabs(v) * 100.0);
  } else if (unit == "times") {
    std::snprintf(buf, sizeof buf, "x%.2f", v);
  } else if (unit == "x") {
    std::snprintf(buf, sizeof buf, "%.1f:1", v);
  } else if (unit == "note" || unit.rfind("note-", 0) == 0) {
    // 0.7.8: "note-any" / "note-auto" / "note-off": a key, or (below 0) the word
    if (v < -0.5 && unit.size() > 5) return unit == "note-any" ? "Any" : unit == "note-auto" ? "Auto" : "Off";
    static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    int n = std::max(0, static_cast<int>(v + 0.5));
    std::snprintf(buf, sizeof buf, "%s%d", names[((n % 12) + 12) % 12], n / 12 - 1);
  } else if (unit.empty()) {
    bool integral = max - min >= 4 && std::floor(def) == def && std::floor(min) == min;
    std::snprintf(buf, sizeof buf, integral ? "%.0f" : "%.2f", integral ? std::round(v) : v);
  } else {
    std::snprintf(buf, sizeof buf, "%.2f %s", v, unit.c_str());
  }
  return buf;
}

namespace {

ParamDesc lin(const char* n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc lg(const char* n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Log, {}};
}
ParamDesc tog(const char* n, double d) { return ParamDesc{n, "", 0, 1, d, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc ch(const char* n, std::vector<std::string> c, double d) {
  double mx = static_cast<double>(c.size() - 1);
  return ParamDesc{n, "", 0, mx, d, ParamKind::Choice, ParamScale::Linear, std::move(c)};
}

const std::vector<std::string> kShapes = {"Sine", "Triangle", "Saw", "Square", "Noise", "Rounded saw", "Pulse 25%"};

#if defined(_MSC_VER)
#define GL_NOINLINE __declspec(noinline)
#else
#define GL_NOINLINE __attribute__((noinline))
#endif

// One function per plugin: a single function holding every description built a stack frame
// of more than 1 MB with MSVC (the default stack of a Windows thread).
GL_NOINLINE void addInfo1(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.synth", "Tercet", "Synth", PluginKind::Generator, {}, true, {}};
  p.presets = {{"Default", {}},
               {"Warm Bass", {{SynVolume, 1.f}, {SynOsc1Shape, 2.f}, {SynOsc1Level, 0.85f}, {SynOsc2Shape, 0.f}, {SynOsc2Level, 0.7f}, {SynOsc2Coarse, -12.f},
                              {SynCutoff, 900.f}, {SynResonance, 0.35f}, {SynFilterEnv, 0.5f}, {SynFilterDecay, 0.25f}, {SynVoices, 1.f}, {SynGlide, 0.04f}}},
               {"Bright Saw Lead", {{SynOsc1Shape, 2.f}, {SynOsc1Level, 0.8f}, {SynOsc2Shape, 2.f}, {SynOsc2Level, 0.65f}, {SynOsc2Coarse, 0.f},
                                    {SynOsc2Fine, 10.f}, {SynOsc3Shape, 2.f}, {SynOsc3Level, 0.55f}, {SynOsc3Coarse, 0.f}, {SynOsc3Fine, -10.f},
                                    {SynCutoff, 9500.f}, {SynResonance, 0.25f}, {SynRelease, 0.2f}}},
               {"Soft Pad", {{SynOsc1Shape, 1.f}, {SynOsc1Level, 0.7f}, {SynOsc2Shape, 2.f}, {SynOsc2Level, 0.45f}, {SynOsc2Coarse, 0.f},
                             {SynOsc2Fine, 8.f}, {SynOsc3Shape, 0.f}, {SynOsc3Level, 0.4f}, {SynOsc3Coarse, 12.f}, {SynAttack, 0.45f},
                             {SynSustain, 0.85f}, {SynRelease, 1.4f}, {SynCutoff, 2400.f}, {SynFilterEnv, 0.15f}}},
               {"Detuned Pluck", {{SynVolume, 1.f}, {SynOsc1Shape, 2.f}, {SynOsc1Level, 0.8f}, {SynOsc2Shape, 3.f}, {SynOsc2Level, 0.8f}, {SynOsc2Coarse, 0.f},
                                  {SynOsc2Fine, 12.f}, {SynDecay, 0.35f}, {SynSustain, 0.f}, {SynRelease, 0.18f}, {SynCutoff, 1600.f},
                                  {SynFilterEnv, 0.75f}, {SynFilterDecay, 0.16f}}},
               {"Sub Sine", {{SynVolume, 1.f}, {SynOsc1Shape, 0.f}, {SynOsc1Level, 1.f}, {SynOsc1Coarse, -12.f},
                             {SynOsc2Shape, 0.f}, {SynOsc2Level, 0.4f}, {SynOsc2Coarse, 0.f}, {SynOsc3Level, 0.f},  // K-481: an octave over the 32 Hz body
                             {SynCutoff, 16000.f}, {SynResonance, 0.f}, {SynVoices, 1.f}}}};
  // K-481 bank (2026-12-14): new presets by category, levelled to -13 LUFS on the category phrase.
  p.presets.insert(p.presets.end(), {
      // Bass
      {"Elastic Bass", {{SynOsc1Shape, 3.f}, {SynOsc1Level, 0.9f}, {SynOsc2Level, 0.f}, {SynCutoff, 350.f}, {SynResonance, 0.5f},
                       {SynFilterEnv, 0.6f}, {SynFilterDecay, 0.2f}, {SynVoices, 1.f}, {SynRelease, 0.08f}, {SynVolume, 0.766f}}},
      {"Deep Floor", {{SynOsc1Shape, 1.f}, {SynOsc1Coarse, 0.f}, {SynOsc2Shape, 0.f}, {SynOsc2Level, 0.7f}, {SynOsc2Coarse, -12.f}, {SynCutoff, 1200.f},
                     {SynResonance, 0.f}, {SynFilterEnv, 0.f}, {SynVoices, 1.f}, {SynRelease, 0.08f}, {SynOsc1Level, 1.f}, {SynVolume, 1}}},
      {"Sync Thump", {{SynOsc2Mod, 4.f}, {SynOsc2Shape, 2.f}, {SynOsc2Coarse, 7.f}, {SynOsc2Level, 0.8f}, {SynCutoff, 2500.f}, {SynFilterEnv, 0.4f},
                     {SynFilterDecay, 0.18f}, {SynVoices, 1.f}, {SynOsc1Coarse, 0.f}, {SynRelease, 0.08f}, {SynOsc1Level, 1.f}, {SynVolume, 1}}},
      {"Slide Line", {{SynOsc1Shape, 2.f}, {SynOsc2Shape, 3.f}, {SynOsc2Coarse, -12.f}, {SynOsc2Level, 0.5f}, {SynCutoff, 700.f}, {SynResonance, 0.4f},
                      {SynFilterEnv, 0.4f}, {SynFilterDecay, 0.3f}, {SynVoices, 1.f}, {SynGlide, 0.09f}, {SynRelease, 0.1f}, {SynVolume, 1}}},
      {"Snap Bass", {{SynOsc1Shape, 6.f}, {SynOsc2Level, 0.f}, {SynOsc1Coarse, 0.f}, {SynCutoff, 450.f}, {SynResonance, 0.25f}, {SynFilterEnv, 0.7f},
                      {SynFilterDecay, 0.12f}, {SynDecay, 0.4f}, {SynSustain, 0.3f}, {SynVoices, 1.f}, {SynRelease, 0.06f}, {SynOsc1Level, 1.f}, {SynVolume, 1}}},
      // Lead
      {"Bare Square", {{SynOsc1Shape, 3.f}, {SynOsc2Shape, 3.f}, {SynOsc2Coarse, 0.f}, {SynOsc2Fine, 7.f}, {SynOsc2Level, 0.6f}, {SynCutoff, 4000.f},
                       {SynVoices, 1.f}, {SynGlide, 0.03f}, {SynLfoTarget, 1.f}, {SynLfoAmount, 0.1f}, {SynLfoRate, 5.5f}, {SynVolume, 0.518f}}},
      {"Soft Sine Lead", {{SynOsc1Shape, 0.f}, {SynOsc2Shape, 1.f}, {SynOsc2Coarse, 12.f}, {SynOsc2Level, 0.25f}, {SynAttack, 0.03f}, {SynCutoff, 5000.f},
                          {SynFilterEnv, 0.f}, {SynVoices, 1.f}, {SynLfoTarget, 1.f}, {SynLfoAmount, 0.12f}, {SynLfoRate, 5.f}, {SynRelease, 0.3f}, {SynVolume, 0.902f}}},
      {"Ring Song", {{SynOsc3Mode, 2.f}, {SynOsc3Level, 1.f}, {SynOsc3Coarse, 7.f}, {SynOsc3Fine, 0.f}, {SynOsc2Level, 0.4f}, {SynCutoff, 6000.f},
                     {SynVoices, 1.f}, {SynRelease, 0.2f}, {SynOsc1Level, 1.f}, {SynOsc2Shape, 2.f}, {SynOsc2Coarse, 0.f}, {SynVolume, 1}}},
      {"Phase Lead", {{SynOsc3Mode, 3.f}, {SynOsc3Shape, 0.f}, {SynOsc3Level, 0.35f}, {SynOsc3Coarse, 12.f}, {SynOsc1Shape, 0.f}, {SynOsc2Level, 0.f},
                   {SynCutoff, 8000.f}, {SynFilterEnv, 0.f}, {SynVoices, 1.f}, {SynGlide, 0.04f}, {SynRelease, 0.2f}, {SynVolume, 0.941f}}},
      // Pad
      {"Plush Pad", {{SynOsc1Shape, 2.f}, {SynOsc2Shape, 2.f}, {SynOsc2Coarse, 0.f}, {SynOsc2Fine, 9.f}, {SynOsc2Level, 0.7f}, {SynAttack, 0.6f},
                    {SynRelease, 1.6f}, {SynCutoff, 1100.f}, {SynFilterEnv, 0.f}, {SynOsc1Detune, 8.f}, {SynVolume, 0.6049f}}},
      {"Clear Air", {{SynOsc1Shape, 0.f}, {SynOsc2Shape, 1.f}, {SynOsc2Coarse, 12.f}, {SynOsc2Level, 0.4f}, {SynOsc3Level, 0.3f}, {SynOsc3Coarse, 19.f},
                     {SynOsc3Shape, 0.f}, {SynAttack, 0.8f}, {SynRelease, 2.f}, {SynCutoff, 9000.f}, {SynFilterEnv, 0.f}, {SynVolume, 0.576f}}},
      {"Filter Tide", {{SynOsc2Shape, 2.f}, {SynOsc2Coarse, 0.f}, {SynOsc2Fine, 12.f}, {SynOsc2Level, 0.7f}, {SynAttack, 0.5f}, {SynRelease, 1.5f},
                     {SynCutoff, 900.f}, {SynResonance, 0.35f}, {SynFilterEnv, 0.f}, {SynLfoTarget, 2.f}, {SynLfoAmount, 0.35f}, {SynLfoRate, 0.12f}, {SynVolume, 0.536f}}},
      {"Breath Pad", {{SynOsc1Shape, 1.f}, {SynOsc2Shape, 1.f}, {SynOsc2Coarse, 0.f}, {SynOsc2Fine, 7.f}, {SynOsc2Level, 0.6f}, {SynNoise, 0.15f},
                      {SynAttack, 0.9f}, {SynRelease, 1.8f}, {SynCutoff, 2200.f}, {SynFilterEnv, 0.f}, {SynVolume, 0.694f}}},
      // Keys
      {"Mellow Poly", {{SynOsc2Shape, 3.f}, {SynOsc2Coarse, 0.f}, {SynOsc2Fine, 5.f}, {SynOsc2Level, 0.5f}, {SynCutoff, 1800.f}, {SynFilterEnv, 0.35f},
                     {SynFilterDecay, 0.5f}, {SynDecay, 1.2f}, {SynSustain, 0.4f}, {SynRelease, 0.3f}, {SynVolume, 0.698f}}},
      {"Sine Drawbars", {{SynOsc1Shape, 0.f}, {SynOsc2Shape, 0.f}, {SynOsc2Coarse, 12.f}, {SynOsc2Level, 0.6f}, {SynOsc3Shape, 0.f}, {SynOsc3Level, 0.4f},
                      {SynOsc3Coarse, 19.f}, {SynOsc3Fine, 0.f}, {SynSustain, 1.f}, {SynRelease, 0.06f}, {SynCutoff, 12000.f}, {SynFilterEnv, 0.f}, {SynVolume, 0.368f}}},
      {"Soft Clav", {{SynOsc1Shape, 6.f}, {SynOsc2Level, 0.f}, {SynCutoff, 1400.f}, {SynResonance, 0.3f}, {SynFilterEnv, 0.5f}, {SynFilterDecay, 0.12f},
                     {SynDecay, 0.5f}, {SynSustain, 0.f}, {SynRelease, 0.08f}, {SynVolume, 0.797f}}},
      // Pluck
      {"Octave Pluck", {{SynOsc2Shape, 2.f}, {SynOsc2Coarse, 12.f}, {SynOsc2Level, 0.4f}, {SynCutoff, 900.f}, {SynFilterEnv, 0.8f}, {SynFilterDecay, 0.15f},
                        {SynDecay, 0.4f}, {SynSustain, 0.f}, {SynRelease, 0.25f}, {SynVolume, 1}}},
      {"Marimba Tap", {{SynOsc1Shape, 1.f}, {SynOsc2Level, 0.f}, {SynNoise, 0.05f}, {SynCutoff, 3000.f}, {SynFilterEnv, 0.4f}, {SynFilterDecay, 0.06f},
                      {SynDecay, 0.6f}, {SynSustain, 0.f}, {SynRelease, 0.15f}, {SynOsc1Level, 1.f}, {SynVolume, 1}}},
      {"Square Pluck", {{SynOsc1Shape, 3.f}, {SynOsc2Shape, 3.f}, {SynOsc2Coarse, 0.f}, {SynOsc2Fine, 9.f}, {SynOsc2Level, 0.6f}, {SynCutoff, 700.f},
                        {SynFilterEnv, 0.6f}, {SynFilterDecay, 0.18f}, {SynDecay, 0.45f}, {SynSustain, 0.f}, {SynRelease, 0.2f}, {SynVolume, 0.585f}}},
      // Bell
      {"Sine Spark", {{SynOsc1Shape, 0.f}, {SynOsc3Mode, 3.f}, {SynOsc3Shape, 0.f}, {SynOsc3Level, 0.45f}, {SynOsc3Coarse, 19.f}, {SynOsc2Level, 0.f},
                   {SynDecay, 2.5f}, {SynSustain, 0.f}, {SynRelease, 1.5f}, {SynCutoff, 12000.f}, {SynFilterEnv, 0.f}, {SynVolume, 0.637f}}},
      {"Ring Chime", {{SynOsc1Shape, 0.f}, {SynOsc3Mode, 2.f}, {SynOsc3Shape, 0.f}, {SynOsc3Level, 0.7f}, {SynOsc3Coarse, 17.f}, {SynOsc3Fine, 0.f},
                      {SynOsc2Level, 0.f}, {SynDecay, 1.5f}, {SynSustain, 0.f}, {SynRelease, 1.2f}, {SynCutoff, 12000.f}, {SynFilterEnv, 0.f}, {SynVolume, 1}}},
      // Brass & Strings
      {"Trio Brass", {{SynOsc2Shape, 2.f}, {SynOsc2Coarse, 0.f}, {SynOsc2Fine, 8.f}, {SynOsc2Level, 0.7f}, {SynAttack, 0.04f}, {SynCutoff, 900.f},
                     {SynFilterEnv, 0.4f}, {SynFilterDecay, 0.5f}, {SynSustain, 0.8f}, {SynRelease, 0.25f}, {SynVolume, 0.505f}}},
      {"Round Strings", {{SynOsc1Shape, 2.f}, {SynOsc2Shape, 2.f}, {SynOsc2Coarse, 0.f}, {SynOsc2Fine, 11.f}, {SynOsc2Level, 0.7f}, {SynOsc3Shape, 1.f},
                        {SynOsc3Level, 0.5f}, {SynOsc3Coarse, 12.f}, {SynAttack, 0.35f}, {SynRelease, 0.9f}, {SynCutoff, 2600.f}, {SynFilterEnv, 0.f}, {SynVolume, 0.4863f}}},
      // Texture
      {"Noise Drift", {{SynOsc1Level, 0.6f}, {SynOsc2Level, 0.f}, {SynNoise, 0.9f}, {SynAttack, 1.2f}, {SynRelease, 2.f}, {SynCutoff, 1800.f},
                       {SynResonance, 0.3f}, {SynFilterType, 2.f}, {SynFilterEnv, 0.f}, {SynLfoTarget, 2.f}, {SynLfoAmount, 0.4f}, {SynLfoRate, 0.15f}, {SynVolume, 1}}},
      // Sequence
      {"Step Seq", {{SynOsc1Shape, 6.f}, {SynOsc2Shape, 3.f}, {SynOsc2Coarse, 12.f}, {SynOsc2Level, 0.3f}, {SynCutoff, 1100.f}, {SynResonance, 0.4f},
                    {SynFilterEnv, 0.5f}, {SynFilterDecay, 0.1f}, {SynDecay, 0.2f}, {SynSustain, 0.2f}, {SynRelease, 0.1f}, {SynVolume, 1}}},
      // FX
      {"Wailer", {{SynOsc1Shape, 3.f}, {SynOsc2Level, 0.f}, {SynCutoff, 5000.f}, {SynFilterEnv, 0.f}, {SynVoices, 1.f}, {SynLfoTarget, 1.f},
                 {SynLfoAmount, 0.6f}, {SynLfoRate, 0.6f}, {SynLfoShape, 1.f}, {SynVolume, 0.806f}}},
  });
  p.params.resize(SynCount);
  p.params[SynOsc1Shape] = ch("Osc 1 shape", kShapes, 2);
  p.params[SynOsc1Level] = lin("Osc 1 level", "%", 0, 1, 0.8);
  p.params[SynOsc2Shape] = ch("Osc 2 shape", kShapes, 3);
  p.params[SynOsc2Level] = lin("Osc 2 level", "%", 0, 1, 0.4);
  p.params[SynOsc2Coarse] = lin("Osc 2 coarse", "st", -24, 24, -12);
  p.params[SynOsc2Fine] = lin("Osc 2 fine", "ct", -100, 100, 6);
  p.params[SynOsc3Shape] = ch("Osc 3 shape", kShapes, 2);
  p.params[SynOsc3Level] = lin("Osc 3 level", "%", 0, 1, 0.0);
  p.params[SynOsc3Coarse] = lin("Osc 3 coarse", "st", -24, 24, 7);
  p.params[SynOsc3Fine] = lin("Osc 3 fine", "ct", -100, 100, -6);
  p.params[SynNoise] = lin("Noise", "%", 0, 1, 0);
  p.params[SynAttack] = lg("Attack", "s", 0.001, 5, 0.005);
  p.params[SynDecay] = lg("Decay", "s", 0.005, 5, 0.3);
  p.params[SynSustain] = lin("Sustain", "%", 0, 1, 0.7);
  p.params[SynRelease] = lg("Release", "s", 0.005, 8, 0.25);
  p.params[SynCutoff] = lg("Cutoff", "Hz", 30, 20000, 6000);
  p.params[SynResonance] = lin("Resonance", "%", 0, 1, 0.2);
  p.params[SynFilterEnv] = lin("Filter env", "%", -1, 1, 0.3);
  p.params[SynFilterDecay] = lg("Filter decay", "s", 0.005, 5, 0.4);
  p.params[SynGlide] = lg("Glide", "s", 0.001, 2, 0.001);
  p.params[SynVoices] = lin("Voices", "", 1, 32, 16);
  p.params[SynVolume] = lin("Volume", "%", 0, 1, 0.7);
  p.params[SynOsc1Coarse] = lin("Osc 1 coarse", "st", -24, 24, 0);
  p.params[SynOsc1Fine] = lin("Osc 1 fine", "ct", -100, 100, 0);
  for (int o = 0; o < 3; ++o) {
    std::string n = "Osc " + std::to_string(o + 1);
    p.params[SynOsc1Pan + o] = lin((n + " pan").c_str(), "pan", -1, 1, 0);
    p.params[SynOsc1Invert + o] = tog((n + " invert").c_str(), 0);
    p.params[SynOsc1Phase + o] = lin((n + " stereo phase").c_str(), "%", -0.5, 0.5, 0);
    p.params[SynOsc1Detune + o] = lin((n + " stereo detune").c_str(), "ct", -50, 50, 0);
  }
  p.params[SynPhaseRand] = lin("Phase randomness", "%", 0, 1, 0);
  p.params[SynOsc3Mode] = ch("Osc 3 mode", {"Normal", "AM", "Ring", "FM", "PM"}, 0);
  p.params[SynOsc2Mod] = ch("Osc 2 to osc 1", {"Off", "Ring", "FM", "PM", "Sync"}, 0);
  p.params[SynFilterType] = ch("Filter type", {"Low pass", "Low pass 24", "Band pass", "High pass", "Notch"}, 0);
  p.params[SynVelCutoff] = lin("Velocity to cutoff", "%", -1, 1, 0);
  p.params[SynKeyTrack] = lin("Key tracking", "%", 0, 1, 0);
  p.params[SynLfoTarget] = ch("LFO target", {"Off", "Pitch", "Cutoff", "Volume", "Pan"}, 0);
  p.params[SynLfoShape] = ch("LFO shape", {"Sine", "Triangle", "Square", "Saw", "Random"}, 0);
  p.params[SynLfoRate] = lg("LFO rate", "Hz", 0.05, 20, 4);
  p.params[SynLfoAmount] = lin("LFO amount", "%", 0, 1, 0.2);
  p.params[SynHQ] = tog("High quality oscillators", 1);
  for (int k : {SynOsc1Shape, SynOsc2Shape, SynOsc3Shape}) {
    ParamDesc& d = p.params[static_cast<size_t>(k)];
    d.choices.push_back("Custom wave");
    d.max = static_cast<double>(d.choices.size() - 1);
  }
  p.params[SynModel] = ch("Oscillator model", {"Classic", "Reference"}, 0);
  p.legacyModelParam = SynModel;
  p.usesSample = true;  // custom-wave oscillators read the channel sample
  p.editorWidth = 760;
  v.push_back(p);
}

GL_NOINLINE void addInfo2(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.sampler", "Sampler", "Sampler", PluginKind::Generator, {}, true, {}};
  p.params.resize(SmpCount);
  p.params[SmpRoot] = lin("Root note", "note", 0, 127, 60);
  p.params[SmpFine] = lin("Fine tune", "ct", -100, 100, 0);
  p.params[SmpAttack] = lg("Attack", "s", 0.0005, 5, 0.0005);
  p.params[SmpDecay] = lg("Decay", "s", 0.005, 10, 10);
  p.params[SmpSustain] = lin("Sustain", "%", 0, 1, 1);
  p.params[SmpRelease] = lg("Release", "s", 0.002, 8, 0.02);
  p.params[SmpStart] = lin("Start offset", "%", 0, 1, 0);
  p.params[SmpReverse] = tog("Reverse", 0);
  p.params[SmpLoop] = tog("Loop", 0);
  p.params[SmpOneShot] = tog("One shot", 1);
  p.params[SmpVolume] = lin("Volume", "%", 0, 1, 0.8);
  p.params[SmpEnd] = lin("End", "%", 0, 1, 1);
  p.params[SmpLoopStart] = lin("Loop start", "%", 0, 1, 0);
  p.params[SmpLoopEnd] = lin("Loop end", "%", 0, 1, 1);
  p.params[SmpLoopMode] = ch("Loop mode", {"Forward", "Ping-pong"}, 0);
  p.params[SmpNormalize] = tog("Normalize", 0);
  p.params[SmpPolarity] = tog("Reverse polarity", 0);
  p.params[SmpRemoveDc] = tog("Remove DC", 0);
  p.params[SmpSwapStereo] = tog("Swap stereo", 0);
  p.params[SmpFadeIn] = lin("Fade in", "%", 0, 0.5, 0);
  p.params[SmpFadeOut] = lin("Fade out", "%", 0, 0.5, 0);
  p.params[SmpLoopXfade] = lin("Loop crossfade", "%", 0, 0.5, 0);
  p.params[SmpDeclick] = ch("Declick", {"Off", "Out only", "Transient", "Generic", "Smooth"}, 0);
  // J-87 / J-153: 0 = resample (pitch follows speed), 1 = the one stretch (pitch kept). Older projects
  // stored more stretch modes (2..6): loading turns them into 1, the same stretch. J-157: 7 = Rubber
  // Band (engine/TimeStretch Mode::RubberBand; the labels follow the stored values).
  p.params[SmpStretchMode] = ch("Time mode", {"Resample", "Stretch", "Stretch", "Stretch", "Stretch", "Stretch", "Stretch", "Rubber Band"}, 0);
  p.params[SmpPitchShift] = lin("Pitch shift", "ct", -1200, 1200, 0);
  p.params[SmpTimeStretch] = lg("Time stretch", "times", 0.25, 4, 1);
  p.params[SmpEnvDelay] = lin("Env delay", "s", 0, 5, 0);
  p.params[SmpEnvHold] = lin("Env hold", "s", 0, 10, 0);
  p.params[SmpFilterType] = ch("Filter", {"Off", "Low pass", "Low pass 24", "Band pass", "High pass", "Notch"}, 0);
  p.params[SmpCutoff] = lg("Cutoff", "Hz", 20, 20000, 20000);
  p.params[SmpReso] = lin("Resonance", "%", 0, 1, 0);
  p.params[SmpFiltEnv] = lin("Filter env", "%", -1, 1, 0);
  p.params[SmpFiltAttack] = lg("Filter attack", "s", 0.001, 10, 0.001);
  p.params[SmpFiltDecay] = lg("Filter decay", "s", 0.005, 30, 0.3);
  p.params[SmpFiltSustain] = lin("Filter sustain", "%", 0, 1, 0);
  p.params[SmpFiltRelease] = lg("Filter release", "s", 0.005, 10, 0.3);
  p.params[SmpVelCutoff] = lin("Velocity to cutoff", "%", -1, 1, 0);
  p.params[SmpKeyCutoff] = lin("Key to cutoff", "%", -1, 1, 0);
  p.params[SmpLfoTarget] = ch("LFO target", {"Off", "Volume", "Pan", "Cutoff", "Pitch"}, 0);
  p.params[SmpLfoShape] = ch("LFO shape", {"Sine", "Triangle", "Pulse"}, 0);
  p.params[SmpLfoRate] = lg("LFO rate", "Hz", 0.01, 20, 2);
  p.params[SmpLfoAmount] = lin("LFO amount", "%", -1, 1, 0);
  p.params[SmpLfoDelay] = lin("LFO delay", "s", 0, 5, 0);
  p.params[SmpPan] = lin("Pan", "pan", -1, 1, 0);
  p.params[SmpVelVolume] = lin("Velocity to volume", "%", 0, 1, 1);
  p.params[SmpVoices] = lin("Voices", "", 1, 32, 32);
  p.params[SmpGlide] = lg("Glide", "s", 0.001, 2, 0.001);
  p.params[SmpPreRampIn] = lin("Ramp in", "x", 0, 4, 0);
  p.params[SmpPreRampOut] = lin("Ramp out", "x", 0, 4, 0);
  p.params[SmpPreBoost] = lin("Boost", "%", 0, 1, 0);
  p.params[SmpPreClip] = tog("Boost clip", 0);
  p.params[SmpPreTilt] = lin("Tilt", "%", -1, 1, 0);
  p.params[SmpPreCutoff] = lin("Pre cutoff", "%", 0.015625, 1, 1);
  p.params[SmpPreReso] = lin("Pre resonance", "%", 0, 1, 0);
  p.params[SmpPreRingMix] = lin("Ring mix", "%", 0, 1, 0);
  p.params[SmpPreRingFreq] = lg("Ring freq", "Hz", 61.25, 2021.25, 1041.25);
  p.params[SmpPreStereoDelay] = lin("Stereo delay", "ms", -46.44, 46.44, 0);
  p.params[SmpPreWarp] = lin("Time warp", "%", -1, 1, 0);
  p.params[SmpPreReverbMix] = lin("Pre reverb", "%", 0, 1, 0);
  p.params[SmpPreReverbType] = ch("Pre reverb type", {"Room", "Hall"}, 1);
  p.params[SmpPreFadeStereo] = tog("Stereo fade", 0);
  p.params[SmpFitTempo] = lin("Time follows tempo from", "BPM", 0, 1000, 0);  // K-132: 0 = fixed
  p.presets = {{"One shot", {}}, {"Sustained", {{SmpOneShot, 0.f}, {SmpSustain, 1.f}, {SmpRelease, 0.3f}, {SmpDeclick, 3.f}}},
               {"Looped pad", {{SmpOneShot, 0.f}, {SmpLoop, 1.f}, {SmpLoopStart, 0.2f}, {SmpLoopEnd, 0.8f}, {SmpLoopXfade, 0.2f}, {SmpAttack, 0.3f}, {SmpRelease, 1.2f}}},
               {"Filtered pluck", {{SmpFilterType, 1.f}, {SmpCutoff, 800.f}, {SmpFiltEnv, 0.6f}, {SmpFiltDecay, 0.25f}, {SmpReso, 0.3f}}},
               {"Mono glide", {{SmpOneShot, 0.f}, {SmpVoices, 1.f}, {SmpGlide, 0.08f}}},
               // K-481 bank (2026-12-15): new presets (sample-shaping: unity gain against the source).
               {"Reversed swell", {{SmpReverse, 1.f}, {SmpOneShot, 0.f}, {SmpAttack, 0.4f}, {SmpRelease, 0.8f}, {SmpDeclick, 3.f}, {SmpVolume, 0.9524f}}},
               {"Ping-pong loop", {{SmpOneShot, 0.f}, {SmpLoop, 1.f}, {SmpLoopMode, 1.f}, {SmpLoopStart, 0.3f}, {SmpLoopEnd, 0.7f}, {SmpLoopXfade, 0.1f}, {SmpAttack, 0.2f}, {SmpRelease, 1.f}, {SmpVolume, 1.0000f}}},
               {"Velvet keys", {{SmpOneShot, 0.f}, {SmpDecay, 1.5f}, {SmpSustain, 0.4f}, {SmpRelease, 0.4f}, {SmpFilterType, 1.f}, {SmpCutoff, 3000.f}, {SmpVelCutoff, 0.4f}, {SmpVolume, 0.2665f}, {SmpPreBoost, 0.35f}}},
               {"Short stab", {{SmpDecay, 0.25f}, {SmpSustain, 0.f}, {SmpRelease, 0.05f}, {SmpDeclick, 3.f}, {SmpPreBoost, 0.35f}, {SmpVolume, 0.3705f}}},
               {"Resonant sweep", {{SmpOneShot, 0.f}, {SmpFilterType, 2.f}, {SmpCutoff, 300.f}, {SmpReso, 0.6f}, {SmpFiltEnv, 0.8f}, {SmpFiltAttack, 0.6f}, {SmpFiltDecay, 1.5f}, {SmpFiltSustain, 0.4f}, {SmpVolume, 1.0000f}}},
               {"Filter wobble", {{SmpOneShot, 0.f}, {SmpFilterType, 1.f}, {SmpCutoff, 1200.f}, {SmpReso, 0.4f}, {SmpLfoTarget, 3.f}, {SmpLfoRate, 4.f}, {SmpLfoAmount, 0.7f}, {SmpVolume, 1.0000f}}},
               {"Volume tremolo", {{SmpOneShot, 0.f}, {SmpLfoTarget, 1.f}, {SmpLfoRate, 5.f}, {SmpLfoAmount, 0.5f}, {SmpRelease, 0.3f}, {SmpVolume, 1.0000f}}},
               {"Vibrato lead", {{SmpOneShot, 0.f}, {SmpVoices, 1.f}, {SmpGlide, 0.05f}, {SmpLfoTarget, 4.f}, {SmpLfoRate, 5.5f}, {SmpLfoAmount, 0.1f}, {SmpLfoDelay, 0.3f}, {SmpVolume, 1.0000f}}},
               {"Ring metal", {{SmpPreRingMix, 0.5f}, {SmpPreRingFreq, 620.f}, {SmpRemoveDc, 1.f}, {SmpPreBoost, 0.35f}, {SmpVolume, 0.2471f}}},
               {"Room spread", {{SmpOneShot, 0.f}, {SmpPreReverbMix, 0.35f}, {SmpPreReverbType, 0.f}, {SmpPreStereoDelay, 12.f}, {SmpRelease, 0.8f}, {SmpVolume, 1.0000f}}},
               {"Dark high cut", {{SmpFilterType, 2.f}, {SmpCutoff, 900.f}, {SmpPreTilt, -0.4f}, {SmpPreBoost, 0.35f}, {SmpVolume, 0.2453f}}}};
  p.editorWidth = 1060;
  v.push_back(p);
}

GL_NOINLINE void addInfo3(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.kick", "Kick", "Drums", PluginKind::Generator, {}, false, {}};
  p.params.resize(KickCount);
  p.params[KickPitch] = lg("Start pitch", "Hz", 40, 1000, 220);
  p.params[KickEndPitch] = lg("End pitch", "Hz", 25, 200, 48);
  p.params[KickSweep] = lg("Sweep", "s", 0.005, 0.5, 0.06);
  p.params[KickDecay] = lg("Decay", "s", 0.05, 2, 0.45);
  p.params[KickClick] = lin("Click", "%", 0, 1, 0.3);
  p.params[KickDrive] = lin("Drive", "%", 0, 1, 0.2);
  p.params[KickVolume] = lin("Volume", "%", 0, 1, 0.9);
  p.params[KickKeyTrack] = tog("Key tracking", 1);
  p.params[KickSub] = lin("Sub", "%", 0, 1, 0);
  p.params[KickClickTone] = lg("Click tone", "Hz", 1000, 12000, 4000);
  p.params[KickClickLen] = lg("Click length", "s", 0.001, 0.02, 0.004);
  p.params[KickAttack] = lin("Attack", "s", 0, 0.02, 0);
  p.params[KickTone] = lg("Tone", "Hz", 200, 20000, 20000);
  p.params[KickVariation] = lin("Variation", "%", 0, 1, 0);
  p.params[KickNoise] = lin("Noise", "%", 0, 1, 0);
  p.params[KickNoiseDecay] = lg("Noise decay", "s", 0.005, 1, 0.08);
  p.params[KickSweepCurve] = ch("Sweep curve", {"Exponential", "Linear"}, 0);
  p.presets = {{"Default", {{KickVolume, 0.67f}}}, {"Deep 808", {{KickVolume, 0.437f}, {KickDecay, 1.2f}, {KickEndPitch, 42.f}, {KickSweep, 0.09f}, {KickClick, 0.1f}, {KickSub, 0.3f}}},
               {"Punchy", {{KickVolume, 0.728f}, {KickPitch, 340.f}, {KickSweep, 0.03f}, {KickDecay, 0.3f}, {KickClick, 0.6f}, {KickDrive, 0.4f}}},
               {"Lo-fi", {{KickVolume, 0.497f}, {KickDrive, 0.8f}, {KickTone, 2500.f}, {KickNoise, 0.2f}}}};
  // K-481 batch 11 (2026-12-15): twenty more, across the drum categories (levels fitted after).
  p.presets.insert(p.presets.end(), {
      {"Round Thump", {{KickPitch, 160.f}, {KickEndPitch, 50.f}, {KickSweep, 0.05f}, {KickDecay, 0.5f}, {KickClick, 0.1f}, {KickVolume, 0.792f}}},
      {"Clean Sub", {{KickPitch, 90.f}, {KickEndPitch, 45.f}, {KickSweep, 0.04f}, {KickDecay, 0.8f}, {KickClick, 0.f}, {KickSub, 0.4f}, {KickVolume, 0.567f}}},
      {"Tight Click", {{KickPitch, 400.f}, {KickSweep, 0.02f}, {KickDecay, 0.2f}, {KickClick, 0.7f}, {KickClickTone, 6000.f}, {KickVolume, 0.835f}}},
      {"Snappy Short", {{KickPitch, 500.f}, {KickSweep, 0.015f}, {KickDecay, 0.12f}, {KickClick, 0.5f}, {KickDrive, 0.3f}, {KickVolume, 0.831f}}},
      {"Chest Punch", {{KickPitch, 260.f}, {KickEndPitch, 60.f}, {KickSweep, 0.04f}, {KickDecay, 0.3f}, {KickDrive, 0.5f}, {KickClick, 0.4f}, {KickClickTone, 3000.f}, {KickVolume, 0.726f}}},
      {"Booming Hall", {{KickDecay, 1.f}, {KickNoise, 0.3f}, {KickNoiseDecay, 0.4f}, {KickTone, 6000.f}, {KickVolume, 0.379f}}},
      {"Deep Room", {{KickPitch, 140.f}, {KickEndPitch, 40.f}, {KickDecay, 0.9f}, {KickNoise, 0.25f}, {KickNoiseDecay, 0.6f}, {KickTone, 3000.f}, {KickVolume, 0.408f}}},
      {"Soft Felt", {{KickPitch, 150.f}, {KickAttack, 0.004f}, {KickClick, 0.f}, {KickTone, 1500.f}, {KickDecay, 0.35f}, {KickVolume, 0.804f}}},
      {"Wooden Beater", {{KickPitch, 180.f}, {KickEndPitch, 70.f}, {KickDecay, 0.25f}, {KickClick, 0.8f}, {KickClickTone, 2500.f}, {KickClickLen, 0.01f}, {KickVolume, 0.776f}}},
      {"High Tom Kick", {{KickPitch, 300.f}, {KickEndPitch, 110.f}, {KickSweep, 0.05f}, {KickDecay, 0.35f}, {KickVolume, 0.832f}}},
      {"Loose Foot", {{KickPitch, 200.f}, {KickDecay, 0.4f}, {KickVariation, 0.6f}, {KickVolume, 0.74f}}},
      {"Hard Drive", {{KickDrive, 1.f}, {KickClick, 0.5f}, {KickDecay, 0.4f}, {KickVolume, 0.418f}}},
      {"Gritty Boom", {{KickDecay, 0.9f}, {KickDrive, 0.7f}, {KickSub, 0.3f}, {KickEndPitch, 40.f}, {KickVolume, 0.264f}}},
      {"Noise Burst", {{KickNoise, 0.7f}, {KickNoiseDecay, 0.05f}, {KickDecay, 0.25f}, {KickClick, 0.3f}, {KickVolume, 0.699f}}},
      {"Sub Drop", {{KickPitch, 120.f}, {KickEndPitch, 35.f}, {KickSweep, 0.15f}, {KickDecay, 1.5f}, {KickClick, 0.f}, {KickSub, 0.5f}, {KickVolume, 0.349f}}},
      {"Linear Zap", {{KickSweepCurve, 1.f}, {KickPitch, 900.f}, {KickSweep, 0.1f}, {KickDecay, 0.3f}, {KickVolume, 0.818f}}},
      {"Falling Zap", {{KickSweepCurve, 1.f}, {KickPitch, 1000.f}, {KickEndPitch, 30.f}, {KickSweep, 0.4f}, {KickDecay, 0.6f}, {KickVolume, 0.624f}}},
      {"Tape Kick", {{KickDrive, 0.5f}, {KickTone, 1200.f}, {KickNoise, 0.1f}, {KickVariation, 0.3f}, {KickVolume, 0.572f}}},
      {"Dusty Thud", {{KickTone, 800.f}, {KickDrive, 0.4f}, {KickDecay, 0.4f}, {KickNoise, 0.3f}, {KickNoiseDecay, 0.2f}, {KickVolume, 0.622f}}},
      {"Crunch Kick", {{KickDrive, 1.f}, {KickTone, 1800.f}, {KickVariation, 0.2f}, {KickDecay, 0.3f}, {KickVolume, 0.622f}}},
  });
  p.editorWidth = 800;  // K-401 Batch 6: Unified Core Drum Suite Dusk Grid width
  v.push_back(p);
}

GL_NOINLINE void addInfo4(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.snare", "Snare", "Drums", PluginKind::Generator, {}, false, {}};
  p.params.resize(SnCount);
  p.params[SnTone] = lin("Tone", "%", 0, 1, 0.5);
  p.params[SnSnappy] = lin("Snappy", "%", 0, 1, 0.6);
  p.params[SnDecay] = lg("Body decay", "s", 0.02, 1, 0.12);
  p.params[SnNoiseDecay] = lg("Noise decay", "s", 0.02, 1, 0.2);
  p.params[SnTune] = lg("Tune", "Hz", 100, 400, 190);
  p.params[SnVolume] = lin("Volume", "%", 0, 1, 0.8);
  p.params[SnSweep] = lin("Pitch sweep", "st", 0, 24, 0);
  p.params[SnSweepTime] = lg("Sweep time", "s", 0.002, 0.2, 0.02);
  p.params[SnNoiseBand] = lg("Noise band", "Hz", 1000, 12000, 1800);
  p.params[SnNoiseWidth] = lin("Noise width", "%", 0, 1, 1);
  p.params[SnRing] = lin("Ring mod", "%", 0, 1, 0);
  p.params[SnHarmonics] = lin("Body harmonics", "%", -1, 1, 0);
  p.params[SnClick] = lin("Click", "%", 0, 1, 0);
  p.params[SnTilt] = lin("Tone tilt", "dB", -12, 12, 0);
  p.params[SnPan] = lin("Pan", "pan", -1, 1, 0);
  p.params[SnVelTone] = lin("Velocity to tone", "%", -1, 1, 0);
  p.presets = {{"Default", {{SnVolume, 0.598f}}}, {"Tight", {{SnVolume, 0.565f}, {SnDecay, 0.07f}, {SnNoiseDecay, 0.1f}, {SnSweep, 5.f}, {SnClick, 0.3f}}},
               {"Fat", {{SnVolume, 0.542f}, {SnTune, 150.f}, {SnDecay, 0.25f}, {SnNoiseDecay, 0.35f},
                        {SnHarmonics, -0.4f}}},  // K-481: odd body harmonics (positive ones left a 1.6 % DC offset)
               {"Rim", {{SnVolume, 0.483f}, {SnSnappy, 0.1f}, {SnTune, 380.f}, {SnDecay, 0.03f}, {SnRing, 0.6f}}}};
  // K-481 batch 11 (2026-12-15): twenty more, across the drum categories (levels fitted after).
  p.presets.insert(p.presets.end(), {
      {"Crisp Clean", {{SnSnappy, 0.7f}, {SnTilt, 3.f}, {SnVolume, 0.437f}}},
      {"Soft Ghost", {{SnDecay, 0.08f}, {SnNoiseDecay, 0.1f}, {SnVelTone, 0.6f}, {SnTilt, -2.f}, {SnVolume, 0.667f}}},
      {"Tight Crack", {{SnClick, 0.7f}, {SnDecay, 0.06f}, {SnNoiseDecay, 0.12f}, {SnTune, 230.f}, {SnVolume, 0.516f}}},
      {"Fat Punch", {{SnTune, 170.f}, {SnDecay, 0.18f}, {SnSnappy, 0.5f}, {SnClick, 0.4f}, {SnSweep, 7.f}, {SnVolume, 0.582f}}},
      {"Room Crack", {{SnNoiseDecay, 0.7f}, {SnDecay, 0.2f}, {SnClick, 0.3f}, {SnVolume, 0.527f}}},
      {"Big Hall", {{SnNoiseDecay, 1.f}, {SnDecay, 0.4f}, {SnTilt, -3.f}, {SnVolume, 0.658f}}},
      {"Loose Wires", {{SnSnappy, 0.9f}, {SnNoiseDecay, 0.45f}, {SnNoiseBand, 2500.f}, {SnVolume, 0.465f}}},
      {"Deep Body", {{SnTune, 140.f}, {SnDecay, 0.3f}, {SnSnappy, 0.4f}, {SnTone, 0.3f}, {SnVolume, 0.695f}}},
      {"Brush Wash", {{SnSnappy, 1.f}, {SnTone, 0.1f}, {SnNoiseDecay, 0.5f}, {SnNoiseBand, 5000.f}, {SnDecay, 0.05f}, {SnVolume, 0.489f}}},
      {"Piccolo", {{SnTune, 350.f}, {SnDecay, 0.1f}, {SnSnappy, 0.8f}, {SnNoiseBand, 6000.f}, {SnVolume, 0.588f}}},
      {"Side Stick", {{SnSnappy, 0.05f}, {SnTune, 400.f}, {SnDecay, 0.02f}, {SnClick, 0.6f}, {SnVolume, 0.709f}}},
      {"Ringing Metal", {{SnRing, 0.9f}, {SnTune, 300.f}, {SnVolume, 0.291f}}},
      {"Hollow Odd", {{SnHarmonics, -1.f}, {SnTune, 220.f}, {SnVolume, 0.554f}}},
      {"Bright Air", {{SnTilt, 8.f}, {SnNoiseBand, 9000.f}, {SnVolume, 0.39f}}},
      {"Electro Zap", {{SnSweep, 18.f}, {SnSweepTime, 0.05f}, {SnSnappy, 0.3f}, {SnTune, 250.f}, {SnVolume, 0.768f}}},
      {"Noise Snare", {{SnSnappy, 1.f}, {SnTone, 0.f}, {SnNoiseBand, 3000.f}, {SnNoiseWidth, 0.4f}, {SnVolume, 0.681f}}},
      {"Pitched Snap", {{SnSweep, 12.f}, {SnSweepTime, 0.02f}, {SnDecay, 0.15f}, {SnTune, 200.f}, {SnVolume, 0.62f}}},
      {"Dark Tilt", {{SnTilt, -10.f}, {SnNoiseBand, 1200.f}, {SnVolume, 1}}},
      {"Crushed Snap", {{SnTilt, -6.f}, {SnClick, 0.8f}, {SnDecay, 0.05f}, {SnNoiseDecay, 0.08f}, {SnVolume, 0.685f}}},
      {"Tape Snare", {{SnTilt, -4.f}, {SnDecay, 0.15f}, {SnNoiseDecay, 0.25f}, {SnRing, 0.2f}, {SnVolume, 0.639f}}},
  });
  p.editorWidth = 800;  // K-401 Batch 6: Unified Core Drum Suite Dusk Grid width
  v.push_back(p);
}

GL_NOINLINE void addInfo5(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.hat", "Hi-hat", "Drums", PluginKind::Generator, {}, false, {}};
  p.params.resize(HatCount);
  p.params[HatDecay] = lg("Decay", "s", 0.01, 1.5, 0.06);
  p.params[HatTone] = lg("Tone", "Hz", 3000, 16000, 8000);
  p.params[HatOpen] = tog("Open", 0);
  p.params[HatVolume] = lin("Volume", "%", 0, 1, 0.5);
  p.params[HatMetal] = lin("Metal", "%", 0, 1, 0.17);
  p.params[HatBase] = lg("Base freq", "Hz", 100, 800, 205);
  p.params[HatWidth] = lin("Width", "%", 0, 1, 0.5);
  p.params[HatChoke] = ch("Choke", {"None", "Group"}, 1);
  p.params[HatAttack] = lin("Attack", "s", 0, 0.02, 0);
  p.params[HatClick] = lin("Click", "%", 0, 1, 0);
  p.params[HatPan] = lin("Pan", "pan", -1, 1, 0);
  p.presets = {{"Closed", {{HatVolume, 1.f}, {HatClick, 0.2f}}}, {"Open", {{HatVolume, 1.f}, {HatOpen, 1.f}}}, {"Metallic", {{HatVolume, 0.785f}, {HatMetal, 0.7f}, {HatBase, 330.f}}},
               {"Soft shaker", {{HatVolume, 1.f}, {HatWidth, 0.2f}, {HatDecay, 0.075f}, {HatMetal, 0.f}, {HatAttack, 0.008f}, {HatTone, 6000.f}}}};
  // K-481 batch 11 (2026-12-15): twenty more, across the drum categories (levels fitted after).
  p.presets.insert(p.presets.end(), {
      {"Tight Tick", {{HatDecay, 0.025f}, {HatClick, 0.3f}, {HatVolume, 0.916f}}},
      {"Bright Closed", {{HatTone, 13000.f}, {HatDecay, 0.04f}, {HatClick, 0.5f}, {HatVolume, 0.976f}}},
      {"Thin Hat", {{HatWidth, 0.1f}, {HatTone, 14000.f}, {HatDecay, 0.03f}, {HatVolume, 0.725f}}},
      {"Punch Tick", {{HatClick, 1.f}, {HatDecay, 0.02f}, {HatVolume, 0.455f}}},
      {"Snap Hat", {{HatClick, 0.6f}, {HatDecay, 0.045f}, {HatTone, 11000.f}, {HatVolume, 0.731f}}},
      {"Long Open", {{HatOpen, 1.f}, {HatDecay, 0.9f}, {HatVolume, 1}}},
      {"Open Wash", {{HatOpen, 1.f}, {HatDecay, 1.4f}, {HatMetal, 0.4f}, {HatVolume, 0.958f}}},
      {"Unchoked Open", {{HatChoke, 0.f}, {HatOpen, 1.f}, {HatDecay, 0.6f}, {HatVolume, 0.565f}}},
      {"Dark Closed", {{HatTone, 5500.f}, {HatDecay, 0.07f}, {HatClick, 0.5f}, {HatVolume, 0.76f}}},
      {"Half Open", {{HatOpen, 1.f}, {HatDecay, 0.25f}, {HatVolume, 1}}},
      {"Pedal Chick", {{HatDecay, 0.035f}, {HatTone, 6000.f}, {HatClick, 0.4f}, {HatWidth, 0.3f}, {HatVolume, 0.657f}}},
      {"Shaker Grain", {{HatMetal, 0.f}, {HatWidth, 0.3f}, {HatDecay, 0.1f}, {HatAttack, 0.012f}, {HatTone, 9000.f}, {HatVolume, 1}}},
      {"Bell Metal", {{HatMetal, 1.f}, {HatBase, 500.f}, {HatVolume, 0.544f}}},
      {"Low Gong", {{HatMetal, 0.9f}, {HatBase, 120.f}, {HatDecay, 0.4f}, {HatOpen, 1.f}, {HatVolume, 0.651f}}},
      {"Sizzle", {{HatWidth, 1.f}, {HatMetal, 0.6f}, {HatDecay, 0.15f}, {HatOpen, 1.f}, {HatClick, 0.3f}, {HatVolume, 0.962f}}},
      {"Electro Tick", {{HatMetal, 0.5f}, {HatBase, 650.f}, {HatDecay, 0.03f}, {HatTone, 10000.f}, {HatVolume, 0.951f}}},
      {"Electro Open", {{HatMetal, 0.5f}, {HatBase, 650.f}, {HatOpen, 1.f}, {HatDecay, 0.35f}, {HatVolume, 0.665f}}},
      {"Swell Hat", {{HatAttack, 0.02f}, {HatOpen, 1.f}, {HatDecay, 0.3f}, {HatVolume, 1}}},
      {"Dusty Hat", {{HatTone, 5000.f}, {HatWidth, 0.8f}, {HatDecay, 0.05f}, {HatClick, 0.6f}, {HatVolume, 0.956f}}},
      {"Muffled Open", {{HatTone, 3000.f}, {HatOpen, 1.f}, {HatDecay, 0.3f}, {HatVolume, 1}}},
  });
  p.editorWidth = 800;  // K-401 Batch 6 Option A unified Core Drum Synth width
  v.push_back(p);
}

GL_NOINLINE void addInfo6(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.clap", "Clap", "Drums", PluginKind::Generator, {}, false, {}};
  p.params.resize(ClapCount);
  p.params[ClapDecay] = lg("Decay", "s", 0.05, 1, 0.25);
  p.params[ClapSpread] = lg("Spread", "s", 0.004, 0.03, 0.011);
  p.params[ClapTone] = lg("Tone", "Hz", 500, 5000, 1300);
  p.params[ClapVolume] = lin("Volume", "%", 0, 1, 0.7);
  p.params[ClapHits] = lin("Hits", "", 1, 8, 3);
  p.params[ClapHitDecay] = lg("Hit decay", "s", 0.002, 0.05, 0.0035);
  p.params[ClapFalloff] = lin("Hit falloff", "%", 0, 1, 0);
  p.params[ClapWidth] = lin("Width", "%", 0, 1, 0.5);
  p.params[ClapStereo] = lin("Stereo spread", "%", 0, 1, 0);
  p.params[ClapHumanize] = lin("Humanize", "%", 0, 1, 0);
  p.params[ClapPan] = lin("Pan", "pan", -1, 1, 0);
  p.presets = {{"Default", {{ClapVolume, 0.918f}}}, {"Wide", {{ClapVolume, 0.921f}, {ClapStereo, 0.7f}, {ClapHits, 4.f}}}, {"Room", {{ClapVolume, 0.925f}, {ClapDecay, 0.6f}, {ClapHumanize, 0.4f}}},
               {"Snap", {{ClapVolume, 0.722f}, {ClapHits, 1.f}, {ClapDecay, 0.12f}, {ClapTone, 2200.f}}}};
  // K-481 batch 11 (2026-12-15): twenty more, across the drum categories (levels fitted after).
  p.presets.insert(p.presets.end(), {
      {"Tight Clap", {{ClapDecay, 0.15f}, {ClapSpread, 0.008f}, {ClapVolume, 1}}},
      {"Gentle Clap", {{ClapTone, 1000.f}, {ClapDecay, 0.2f}, {ClapHitDecay, 0.008f}, {ClapVolume, 0.923f}}},
      {"Single Slap", {{ClapHits, 1.f}, {ClapHitDecay, 0.01f}, {ClapDecay, 0.08f}, {ClapVolume, 0.892f}}},
      {"Punch Clap", {{ClapDecay, 0.1f}, {ClapHitDecay, 0.006f}, {ClapTone, 1600.f}, {ClapVolume, 0.814f}}},
      {"Bright Snap", {{ClapTone, 2800.f}, {ClapHits, 2.f}, {ClapDecay, 0.1f}, {ClapVolume, 0.725f}}},
      {"Big Crowd", {{ClapHits, 8.f}, {ClapSpread, 0.025f}, {ClapHumanize, 0.8f}, {ClapDecay, 0.5f}, {ClapVolume, 0.798f}}},
      {"Long Tail", {{ClapDecay, 1.f}, {ClapVolume, 0.827f}}},
      {"Short Room", {{ClapDecay, 0.4f}, {ClapSpread, 0.014f}, {ClapHits, 4.f}, {ClapVolume, 0.869f}}},
      {"Finger Snap", {{ClapHits, 1.f}, {ClapTone, 3000.f}, {ClapDecay, 0.06f}, {ClapHitDecay, 0.004f}, {ClapVolume, 0.732f}}},
      {"Two Hands", {{ClapHits, 2.f}, {ClapSpread, 0.015f}, {ClapHumanize, 0.5f}, {ClapVolume, 1}}},
      {"Live Claps", {{ClapHits, 6.f}, {ClapHumanize, 1.f}, {ClapSpread, 0.02f}, {ClapVolume, 0.853f}}},
      {"Fat Clap", {{ClapTone, 1100.f}, {ClapHits, 5.f}, {ClapSpread, 0.007f}, {ClapVolume, 0.787f}}},
      {"Thin Clap", {{ClapTone, 3500.f}, {ClapWidth, 0.2f}, {ClapVolume, 0.293f}}},
      {"Spread Wide", {{ClapStereo, 1.f}, {ClapHits, 5.f}, {ClapVolume, 0.892f}}},
      {"Electro Clap", {{ClapHits, 4.f}, {ClapSpread, 0.006f}, {ClapTone, 1800.f}, {ClapDecay, 0.2f}, {ClapVolume, 0.667f}}},
      {"Falling Hits", {{ClapFalloff, 1.f}, {ClapHits, 6.f}, {ClapSpread, 0.02f}, {ClapVolume, 0.898f}}},
      {"Click Clap", {{ClapHitDecay, 0.002f}, {ClapTone, 4500.f}, {ClapDecay, 0.12f}, {ClapVolume, 0.653f}}},
      {"Dull Clap", {{ClapTone, 850.f}, {ClapDecay, 0.2f}, {ClapHitDecay, 0.007f}, {ClapVolume, 1.f}}},
      {"Dusty Clap", {{ClapTone, 1100.f}, {ClapHumanize, 0.6f}, {ClapDecay, 0.3f}, {ClapHitDecay, 0.006f}, {ClapVolume, 1.f}}},
      {"Crunch Clap", {{ClapTone, 950.f}, {ClapHits, 7.f}, {ClapSpread, 0.004f}, {ClapVolume, 0.958f}}},
  });
  p.editorWidth = 800;  // K-401 Batch 6 Option A unified Core Drum Synth width
  v.push_back(p);
}

GL_NOINLINE void addInfo7(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.pluck", "Pluck", "Synth", PluginKind::Generator, {}, false, {}};
  p.params.resize(PlkCount);
  p.params[PlkDecay] = lg("Decay", "s", 0.1, 20, 2.5);
  p.params[PlkDamping] = lin("Damping", "%", 0, 1, 0.35);
  p.params[PlkBrightness] = lin("Brightness", "%", 0, 1, 0.7);
  p.params[PlkPosition] = lin("Pick position", "%", 0.02, 0.5, 0.18);
  p.params[PlkWidth] = lin("Stereo width", "%", 0, 1, 0.5);
  p.params[PlkRelease] = lg("Release", "s", 0.005, 2, 0.08);
  p.params[PlkVolume] = lin("Volume", "%", 0, 1, 0.8);
  p.params[PlkNormalize] = tog("Normalize decay", 1);
  p.params[PlkGate] = tog("Gate (damp on release)", 1);
  p.editorWidth = 840;  // K-401 Batch 8 Option A Dusk Grid width
  p.presets = {{"Init", {{PlkBrightness, 0.3f}, {PlkDamping, 0.65f}, {PlkDecay, 7.f}, {PlkPosition, 0.3f}, {PlkVolume, 0.6407f}}},  // K-481: a softer, longer pluck first (the defaults peak at -19.5 LUFS on the phrase)
               {"Nylon", {{PlkVolume, 0.64f}, {PlkDamping, 0.55f}, {PlkBrightness, 0.45f}, {PlkDecay, 3.0f}}},
               {"Steel", {{PlkVolume, 0.4f}, {PlkDamping, 0.2f}, {PlkBrightness, 0.9f}, {PlkDecay, 5.0f}}},
               {"Harp", {{PlkVolume, 0.53f}, {PlkDamping, 0.3f}, {PlkBrightness, 0.6f}, {PlkDecay, 8.0f}, {PlkPosition, 0.3f}}},
               {"Muted", {{PlkVolume, 0.69f}, {PlkDamping, 0.85f}, {PlkDecay, 0.55f}, {PlkBrightness, 0.4f}}},
               // K-481 bank (2026-12-15): new presets by category, levelled below.
               {"Classical", {{PlkDamping, 0.5f}, {PlkBrightness, 0.5f}, {PlkDecay, 4.f}, {PlkPosition, 0.2f}, {PlkVolume, 0.6175f}}},
               {"Twang", {{PlkDamping, 0.15f}, {PlkBrightness, 0.95f}, {PlkDecay, 3.f}, {PlkPosition, 0.06f}, {PlkVolume, 0.3689f}}},
               {"Plucked Koto", {{PlkDamping, 0.25f}, {PlkBrightness, 0.8f}, {PlkDecay, 2.5f}, {PlkPosition, 0.1f}, {PlkVolume, 0.4704f}}},
               {"Bridge Pick", {{PlkDamping, 0.3f}, {PlkBrightness, 0.85f}, {PlkDecay, 3.5f}, {PlkPosition, 0.04f}, {PlkVolume, 0.4413f}}},
               {"Neck Pick", {{PlkDamping, 0.45f}, {PlkBrightness, 0.55f}, {PlkDecay, 3.5f}, {PlkPosition, 0.45f}, {PlkVolume, 0.6318f}}},
               {"Ukulele", {{PlkDamping, 0.5f}, {PlkBrightness, 0.65f}, {PlkDecay, 1.5f}, {PlkPosition, 0.25f}, {PlkVolume, 0.5756f}}},
               {"Wide Harp", {{PlkDamping, 0.3f}, {PlkBrightness, 0.6f}, {PlkDecay, 10.f}, {PlkWidth, 1.f}, {PlkRelease, 1.f}, {PlkGate, 0.f}, {PlkVolume, 0.2890f}}},
               {"Dry Staccato", {{PlkDamping, 0.7f}, {PlkBrightness, 0.6f}, {PlkDecay, 0.8f}, {PlkRelease, 0.02f}, {PlkVolume, 0.5710f}}},
               {"Ringing Pluck", {{PlkDamping, 0.2f}, {PlkBrightness, 0.75f}, {PlkDecay, 12.f}, {PlkGate, 0.f}, {PlkRelease, 1.5f}, {PlkVolume, 0.2523f}}},
               {"Round Bass Pluck", {{PlkDamping, 0.6f}, {PlkBrightness, 0.35f}, {PlkDecay, 2.f}, {PlkPosition, 0.3f}, {PlkVolume, 0.7412f}}},
               {"Thumb Bass Pluck", {{PlkDamping, 0.75f}, {PlkBrightness, 0.4f}, {PlkDecay, 1.2f}, {PlkPosition, 0.35f}, {PlkVolume, 0.7200f}}},
               {"Bright Bass Pluck", {{PlkDamping, 0.35f}, {PlkBrightness, 0.7f}, {PlkDecay, 2.5f}, {PlkPosition, 0.12f}, {PlkVolume, 0.4803f}}},
               {"Dead String", {{PlkDamping, 0.8f}, {PlkBrightness, 0.3f}, {PlkDecay, 0.7f}, {PlkRelease, 0.02f}, {PlkVolume, 0.8169f}}},
               {"Wire Bell", {{PlkDamping, 0.05f}, {PlkBrightness, 1.f}, {PlkDecay, 15.f}, {PlkPosition, 0.5f}, {PlkGate, 0.f}, {PlkRelease, 2.f}, {PlkVolume, 0.1866f}}},
               {"Glass Pluck Bell", {{PlkDamping, 0.1f}, {PlkBrightness, 0.9f}, {PlkDecay, 9.f}, {PlkPosition, 0.07f}, {PlkGate, 0.f}, {PlkRelease, 1.5f}, {PlkVolume, 0.2267f}}},
               {"Dulcimer Keys", {{PlkDamping, 0.25f}, {PlkBrightness, 0.75f}, {PlkDecay, 6.f}, {PlkPosition, 0.15f}, {PlkWidth, 0.8f}, {PlkVolume, 0.3428f}}},
               {"Soft Harpsi", {{PlkDamping, 0.35f}, {PlkBrightness, 0.85f}, {PlkDecay, 4.5f}, {PlkPosition, 0.05f}, {PlkRelease, 0.15f}, {PlkVolume, 0.2816f}}},
               {"String Rain", {{PlkDamping, 0.1f}, {PlkBrightness, 0.7f}, {PlkDecay, 20.f}, {PlkWidth, 1.f}, {PlkGate, 0.f}, {PlkRelease, 2.f}, {PlkNormalize, 0.f}, {PlkVolume, 0.2939f}}},
               {"Pick Pattern", {{PlkDamping, 0.55f}, {PlkBrightness, 0.7f}, {PlkDecay, 1.f}, {PlkPosition, 0.1f}, {PlkWidth, 0.7f}, {PlkVolume, 0.5699f}}}};
  v.push_back(p);
}

GL_NOINLINE void addInfo8(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.pads", "Abacus", "Drums", PluginKind::Generator, {}, true, {}};
  p.params.resize(PadsCount);
  p.params[PadsBaseNote] = lin("Base note", "note", 0, 112, 60);
  p.params[PadsVelocity] = lin("Velocity to level", "%", 0, 1, 0.8);
  p.params[PadsVolume] = lin("Volume", "%", 0, 1, 0.8);
  const std::vector<std::string> groups = {"None", "1", "2", "3", "4", "5", "6", "7", "8"};
  for (int k = 0; k < kPadsAll; ++k) {  // bank A: pads 1..16, bank B: pads 17..32
    std::string n = "Pad " + std::to_string(k + 1);
    p.params[padP(k, PadTune)] = lin((n + " tune").c_str(), "st", -24, 24, 0);
    p.params[padP(k, PadLevel)] = lin((n + " level").c_str(), "%", 0, 1, 0.8);
    p.params[padP(k, PadPan)] = lin((n + " pan").c_str(), "pan", -1, 1, 0);
    p.params[padP(k, PadCut)] = ch((n + " cut group").c_str(), groups, k == 3 || k == 4 ? 1 : 0);
    p.params[padP(k, PadReverse)] = tog((n + " reverse").c_str(), 0);
    p.params[padE(k, PadNote)] = lin((n + " note").c_str(), "note-auto", -1, 127, -1);
    p.params[padE(k, PadCutBy)] = ch((n + " cut by").c_str(), groups, 0);
    p.params[padE(k, PadMute)] = tog((n + " mute").c_str(), 0);
    p.params[padE(k, PadSolo)] = tog((n + " solo").c_str(), 0);
    p.params[padE(k, PadVelScale)] = tog((n + " velocity scaling").c_str(), 1);
    p.params[padE(k, PadLayerMode)] = ch((n + " layer mode").c_str(), {"Stack", "Cycle", "Cycle back", "Random", "Random no repeat"}, 0);
    p.params[padE(k, PadAttack)] = lin((n + " attack").c_str(), "s", 0, 2, 0);
    p.params[padE(k, PadHold)] = lin((n + " hold").c_str(), "s", 0, 10, 10);
    p.params[padE(k, PadDecay)] = lg((n + " decay").c_str(), "s", 0.005, 10, 10);
    p.params[padE(k, PadSustain)] = lin((n + " sustain").c_str(), "%", 0, 1, 1);
    p.params[padE(k, PadRelease)] = lg((n + " release").c_str(), "s", 0.002, 5, 0.05);
    p.params[padE(k, PadOneShot)] = tog((n + " one shot").c_str(), 1);
    p.params[padE(k, PadStart)] = lin((n + " start").c_str(), "%", 0, 1, 0);
    for (int l = 0; l < kPadLayers; ++l) {
      std::string ln = n + " layer " + std::to_string(l + 1);
      p.params[padL(k, l, LayEnabled)] = tog((ln + " on").c_str(), l == 0 ? 1 : 0);
      p.params[padL(k, l, LayVelLow)] = lin((ln + " velocity low").c_str(), "", 0, 127, 0);
      p.params[padL(k, l, LayVelHigh)] = lin((ln + " velocity high").c_str(), "", 0, 127, 127);
      p.params[padL(k, l, LayLevel)] = lin((ln + " level").c_str(), "%", 0, 1, 1);
      p.params[padL(k, l, LayPan)] = lin((ln + " pan").c_str(), "pan", -1, 1, 0);
      p.params[padL(k, l, LayTune)] = lin((ln + " tune").c_str(), "st", -24, 24, 0);
      p.params[padL(k, l, LayReverse)] = tog((ln + " reverse").c_str(), 0);
      p.params[padL(k, l, LayStart)] = lin((ln + " start").c_str(), "%", 0, 1, 0);
      p.params[padL(k, l, LayEnd)] = lin((ln + " end").c_str(), "%", 0, 1, 1);
    }
  }
  p.presets = {{"Standard Kit", {{PadsVolume, 0.891f}}},
               {"Tight Choke", {{PadsVolume, 0.911f}, {PadsVelocity, 0.9f}, {padP(3, PadCut), 1.f}, {padP(4, PadCut), 1.f}, {padE(3, PadCutBy), 1.f}, {padE(4, PadCutBy), 1.f}}},
               {"Velocity Dynamic", {{PadsVelocity, 1.f}, {PadsVolume, 0.932f}}},
               {"Pitched Down", {{PadsVolume, 0.741f}, {padP(0, PadTune), -3.f}, {padP(1, PadTune), -2.f}, {padP(2, PadTune), -2.f}, {padP(3, PadTune), -4.f}}}};
  // K-481 batch 11 (2026-12-15): twenty more set-ups of the built-in pads (tuning, envelopes, reverse, start,
  // pan, levels); volumes peak-levelled to -1 dBTP on the drum pattern.
  using PV = std::vector<std::pair<int, float>>;
  auto allP = [](int f, float x, PV v) { for (int k = 0; k < 8; ++k) v.push_back({padP(k, f), x}); return v; };
  auto allE = [](int f, float x, PV v) { for (int k = 0; k < 8; ++k) v.push_back({padE(k, f), x}); return v; };
  auto kit = [&](const char* n, PV v, float vol) { v.push_back({PadsVolume, vol}); p.presets.push_back({n, std::move(v)}); };
  kit("Clean Pads", allE(PadOneShot, 0.f, allE(PadHold, 0.f, allE(PadDecay, 0.6f, allE(PadSustain, 0.f, {})))), 0.836f);
  kit("Balanced Kit", PV{{padP(0, PadLevel), 0.9f}, {padP(1, PadLevel), 0.75f}, {padP(2, PadLevel), 0.6f}}, 1.f);
  kit("Fast Fade", allE(PadOneShot, 0.f, allE(PadHold, 0.f, allE(PadDecay, 0.25f, allE(PadSustain, 0.2f, allE(PadRelease, 0.01f, {}))))), 0.839f);
  kit("Short Hits", allE(PadOneShot, 0.f, allE(PadHold, 0.f, allE(PadDecay, 0.06f, allE(PadSustain, 0.f, {})))), 0.874f);
  kit("Kick Forward", PV{{padP(0, PadLevel), 1.f}, {padP(0, PadTune), 1.f}, {padP(1, PadLevel), 0.6f}, {padP(2, PadLevel), 0.6f}}, 1.f);
  kit("Snap Tune Up", allP(PadTune, 3.f, allE(PadOneShot, 0.f, allE(PadHold, 0.f, allE(PadDecay, 0.3f, allE(PadSustain, 0.f, {}))))), 0.842f);
  kit("Wide Stage", PV{{padP(1, PadPan), -0.4f}, {padP(2, PadPan), 0.5f}, {padP(3, PadPan), -0.6f}, {padP(4, PadPan), 0.6f}, {padP(5, PadPan), -0.3f}, {padP(6, PadPan), 0.3f}}, 1.f);
  kit("Soft Fade In", allE(PadOneShot, 0.f, allE(PadAttack, 0.03f, {})), 1.f);
  kit("Gentle Hands", allP(PadLevel, 0.7f, PV{{PadsVelocity, 1.f}}), 1.f);
  kit("Brushed Kit", PV{{padP(0, PadLevel), 0.7f}, {padP(1, PadTune), -2.f}, {padP(1, PadLevel), 0.6f}, {padE(2, PadOneShot), 0.f}, {padE(2, PadHold), 0.f}, {padE(2, PadDecay), 0.2f}, {padE(2, PadSustain), 0.f}}, 0.981f);
  kit("Loose Tuning", PV{{padP(0, PadTune), -1.f}, {padP(1, PadTune), 1.f}, {padP(2, PadTune), -3.f}}, 0.908f);
  kit("Reverse Snare", PV{{padP(1, PadReverse), 1.f}}, 1.f);
  kit("Reverse Kit", allP(PadReverse, 1.f, {}), 1.f);
  kit("Cut Starts", allE(PadStart, 0.04f, {}), 1.f);
  kit("Gated Tails", allE(PadOneShot, 0.f, allE(PadHold, 0.05f, allE(PadDecay, 0.03f, allE(PadSustain, 0.f, {})))), 0.832f);
  kit("Pitched Up", allP(PadTune, 5.f, {}), 0.825f);
  kit("Deep Drop", PV{{padP(0, PadTune), -7.f}, {padP(1, PadTune), -5.f}, {padP(2, PadTune), -5.f}}, 0.841f);
  kit("Octave Clap", PV{{padP(2, PadTune), 12.f}, {padP(1, PadTune), 7.f}}, 0.908f);
  kit("Octave Down Kit", allP(PadTune, -12.f, {}), 0.785f);
  kit("Slowed Kit", allP(PadTune, -5.f, allE(PadOneShot, 0.f, allE(PadHold, 0.f, allE(PadDecay, 0.4f, allE(PadSustain, 0.f, {}))))), 0.839f);
  p.editorWidth = 1040;
  v.push_back(p);
}

GL_NOINLINE void addInfo9(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.fm", "FM Synth", "Synth", PluginKind::Generator, {}, false, {}};
  p.params.resize(FmCount);
  const float ratios[kFmOps] = {1, 1, 2, 3.5f}, levels[kFmOps] = {1, 0.55f, 0.3f, 0.2f};
  for (int o = 0; o < kFmOps; ++o) {
    std::string n = "Op " + std::to_string(o + 1);
    p.params[fmParam(o, FmRatio)] = lin((n + " ratio").c_str(), "", 0.5, 16, ratios[o]);
    p.params[fmParam(o, FmFine)] = lin((n + " fine").c_str(), "ct", -100, 100, 0);
    p.params[fmParam(o, FmLevel)] = lin((n + " level").c_str(), "%", 0, 1, levels[o]);
    p.params[fmParam(o, FmAttack)] = lg((n + " attack").c_str(), "s", 0.001, 5, 0.002);
    p.params[fmParam(o, FmDecay)] = lg((n + " decay").c_str(), "s", 0.005, 10, o == 0 ? 1.2 : 0.6);
    p.params[fmParam(o, FmSustain)] = lin((n + " sustain").c_str(), "%", 0, 1, o == 0 ? 0.6 : 0.3);
    p.params[fmParam(o, FmRelease)] = lg((n + " release").c_str(), "s", 0.005, 10, 0.4);
    p.params[fmParam(o, FmVel)] = lin((n + " velocity").c_str(), "%", 0, 1, 0.5);
  }
  p.params[FmAlgorithm] = ch("Algorithm", {"4→3→2→1", "(3+4)→2→1", "3→2→1 + 4→1", "4→3→1 + 2→1", "4→3 + 2→1", "4→(1,2,3)", "4→3 + 2 + 1", "1+2+3+4"}, 0);
  p.params[FmFeedback] = lin("Feedback", "%", 0, 1, 0.1);
  p.params[FmVoices] = lin("Voices", "", 1, 16, 8);
  p.params[FmVolume] = lin("Volume", "%", 0, 1, 0.6);
  p.params[FmOctave] = lin("Octave", "", -3, 3, 0);
  p.params[FmLfoRate] = lg("LFO rate", "Hz", 0.1, 20, 5);
  p.params[FmVibrato] = lin("Vibrato", "ct", 0, 100, 0);
  p.params[FmLfoIndex] = lin("LFO to index", "%", 0, 1, 0);
  p.params[FmGlide] = lg("Glide", "s", 0.001, 2, 0.001);
  p.params[FmPitchEnv] = lin("Pitch env", "st", -24, 24, 0);
  for (int o = 0; o < kFmOps; ++o) {
    std::string n = "Op " + std::to_string(o + 1);
    p.params[fmExt(o, FmWave)] = lin((n + " waveform").c_str(), "%", 0, 1, 0);
    p.params[fmExt(o, FmFixed)] = tog((n + " fixed freq").c_str(), 0);
    p.params[fmExt(o, FmOffset)] = lin((n + " offset").c_str(), "Hz", -100, 100, 0);
    p.params[fmExt(o, FmThru)] = lin((n + " thru").c_str(), "%", 0, 1, 0);
    p.params[fmExt(o, FmPan)] = lin((n + " pan").c_str(), "pan", -1, 1, 0);
    p.params[fmExt(o, FmPhase)] = lin((n + " start phase").c_str(), "%", 0, 1, 0);
    p.params[fmExt(o, FmKeyScale)] = lin((n + " key scaling").c_str(), "%", -1, 1, 0);
    p.params[fmExt(o, FmInit)] = lin((n + " initial level").c_str(), "%", 0, 1, 0);
  }
  p.editorWidth = 940;
  auto op = [](int o, int f, float x) { return std::make_pair(fmParam(o, f), x); };
  p.presets = {{"E. piano", {{FmVolume, 0.21f}}},
               {"Bell", {op(1, FmRatio, 3.5f), op(1, FmLevel, 0.6f), op(0, FmDecay, 4.f), op(0, FmSustain, 0.f), {FmAlgorithm, 4.f}}},
               {"FM bass", {{FmVolume, 0.4f}, op(1, FmRatio, 1.f), op(1, FmLevel, 0.7f), op(1, FmDecay, 0.25f), op(1, FmSustain, 0.1f), {FmVoices, 1.f}}},
               {"Brass", {{FmVolume, 0.22f}, op(1, FmAttack, 0.08f), op(1, FmLevel, 0.65f), op(0, FmAttack, 0.04f), {FmFeedback, 0.4f}}},
               {"Organ", {{FmAlgorithm, 7.f}, op(1, FmRatio, 2.f), op(2, FmRatio, 3.f), op(3, FmRatio, 4.f), op(0, FmSustain, 1.f), op(1, FmSustain, 1.f), op(2, FmSustain, 1.f), op(3, FmSustain, 1.f)}}};
  // K-481 bank (2026-12-14): Init first, then the new presets by category.
  using PV = std::vector<std::pair<int, float>>;
  const auto env = [](int o, float a, float d, float su, float r) {
    return PV{{fmParam(o, FmAttack), a}, {fmParam(o, FmDecay), d}, {fmParam(o, FmSustain), su}, {fmParam(o, FmRelease), r}};
  };
  const auto rl = [](int o, float ratio, float level) { return PV{{fmParam(o, FmRatio), ratio}, {fmParam(o, FmLevel), level}}; };
  const auto cat = [](std::initializer_list<PV> parts) {
    PV out;
    for (const auto& x : parts) out.insert(out.end(), x.begin(), x.end());
    return out;
  };
  const PV mono = {{FmVoices, 1.f}};
  const PV off23 = {{fmParam(2, FmLevel), 0.f}, {fmParam(3, FmLevel), 0.f}};
  p.presets.insert(p.presets.begin(), {"Init", {}});
  const std::vector<PluginInfo::Preset> more = {
      // Bass
      {"Deep FM bass", cat({mono, off23, rl(1, 1, 0.45f), env(1, 0.002f, 0.3f, 0.15f, 0.1f), env(0, 0.002f, 1.5f, 0.8f, 0.1f), {{FmOctave, -1}}})},
      {"Punch bass", cat({mono, off23, rl(1, 2, 0.6f), env(1, 0.001f, 0.12f, 0, 0.1f), env(0, 0.001f, 0.8f, 0.6f, 0.08f), {{FmOctave, -1}}})},
      {"Growl FM", cat({mono, {{FmAlgorithm, 1}, {FmLfoIndex, 0.4f}, {FmLfoRate, 2.f}, {FmOctave, -1}}, rl(1, 1, 0.45f), rl(2, 3, 0.25f),
                        rl(3, 1, 0.2f), env(0, 0.002f, 1, 0.8f, 0.1f)})},
      {"Wood bass", cat({mono, off23, rl(1, 1, 0.35f), env(1, 0.001f, 0.2f, 0, 0.1f), env(0, 0.002f, 0.8f, 0.25f, 0.1f), {{FmOctave, -1}}})},
      {"Sub thump", cat({mono, off23, rl(1, 0.5f, 0.4f), env(1, 0.001f, 0.08f, 0, 0.05f), env(0, 0.001f, 1.2f, 0.7f, 0.08f),
                         {{FmOctave, -1}, {FmPitchEnv, 3}}})},
      {"Glide bass", cat({mono, off23, {{FmGlide, 0.08f}, {FmOctave, -1}}, rl(1, 1, 0.45f), env(1, 0.002f, 0.6f, 0.4f, 0.1f),
                          env(0, 0.002f, 1, 0.9f, 0.1f)})},
      {"Metal bass", cat({mono, off23, rl(1, 3.5f, 0.3f), env(1, 0.001f, 0.15f, 0.05f, 0.1f), env(0, 0.001f, 0.9f, 0.5f, 0.1f),
                          {{FmOctave, -1}}})},
      // Lead
      {"Bright FM lead", cat({mono, {{FmFeedback, 0.3f}, {FmVibrato, 15}, {FmLfoRate, 5.5f}, {FmGlide, 0.04f}}, rl(1, 1, 0.55f),
                              env(1, 0.01f, 1, 0.6f, 0.2f), rl(2, 2, 0.25f), rl(3, 1, 0), env(0, 0.005f, 1, 1, 0.2f)})},
      {"Flute lead", cat({mono, off23, {{FmVibrato, 20}, {FmLfoRate, 5}}, rl(1, 1, 0.15f), env(1, 0.08f, 1, 0.12f, 0.2f),
                          env(0, 0.06f, 1, 1, 0.2f)})},
      {"Reed lead", cat({mono, off23, {{FmVibrato, 10}, {FmLfoRate, 5.5f}}, rl(1, 3, 0.35f), env(1, 0.02f, 1, 0.35f, 0.2f),
                         env(0, 0.02f, 1, 1, 0.15f)})},
      {"Square FM lead", cat({mono, off23, {{FmGlide, 0.05f}}, rl(1, 2, 0.45f), env(1, 0.005f, 1, 0.45f, 0.15f), env(0, 0.003f, 1, 1, 0.15f)})},
      {"Hollow FM lead", cat({mono, off23, {{FmVibrato, 12}}, rl(1, 0.5f, 0.35f), env(1, 0.01f, 1, 0.35f, 0.2f), env(0, 0.01f, 1, 1, 0.2f)})},
      {"Sitar lead", cat({mono, off23, {{FmFeedback, 0.4f}}, rl(1, 5, 0.4f), env(1, 0.001f, 0.6f, 0.1f, 0.3f), env(0, 0.001f, 2, 0.4f, 0.3f)})},
      // Pad
      {"Soft FM pad", cat({{{FmAlgorithm, 4}, {FmLfoIndex, 0.2f}, {FmLfoRate, 0.3f}}, rl(1, 1, 0.2f), rl(2, 2, 0.6f), rl(3, 1, 0.15f),
                           {{fmParam(2, FmFine), 6}}, env(0, 0.8f, 2, 1, 1.5f), env(1, 0.8f, 2, 1, 1.5f), env(2, 1, 2, 1, 1.5f),
                           env(3, 1, 2, 1, 1.5f)})},
      {"Glass FM pad", cat({{{FmAlgorithm, 7}}, rl(0, 1, 0.8f), rl(1, 2, 0.4f), rl(2, 4, 0.25f), rl(3, 1, 0.5f), {{fmParam(3, FmFine), 8}},
                            env(0, 1, 2, 1, 2), env(1, 1.2f, 2, 1, 2), env(2, 1.5f, 3, 0.6f, 2), env(3, 1, 2, 1, 2)})},
      {"Choir FM pad", cat({{{FmAlgorithm, 6}, {FmVibrato, 6}, {FmLfoRate, 4.5f}}, rl(0, 1, 0.6f), rl(1, 2, 0.35f), rl(2, 3, 0.3f),
                            rl(3, 1, 0.2f), {{fmParam(1, FmFine), 7}}, env(0, 0.9f, 2, 1, 1.5f), env(1, 1, 2, 1, 1.5f), env(2, 1, 2, 1, 1.5f),
                            env(3, 1, 2, 1, 1.5f)})},
      {"Warm FM pad", cat({off23, {{FmVibrato, 4}, {FmLfoRate, 0.5f}}, rl(1, 1, 0.18f), {{fmParam(1, FmFine), 5}}, env(1, 1.2f, 2, 1, 1.5f),
                           env(0, 0.9f, 2, 1, 1.8f)})},
      {"Evolving pad", cat({{{FmAlgorithm, 4}, {FmLfoIndex, 0.6f}, {FmLfoRate, 0.15f}}, rl(1, 3, 0.4f), rl(2, 1, 0.7f), rl(3, 2, 0.3f),
                            env(0, 1.5f, 3, 1, 2), env(1, 2, 3, 1, 2), env(2, 1.5f, 3, 1, 2), env(3, 2.5f, 3, 1, 2)})},
      // Keys
      {"Bright EP", cat({{{FmAlgorithm, 4}}, rl(1, 14, 0.12f), env(1, 0.001f, 0.15f, 0, 0.2f), rl(2, 1, 0.6f), rl(3, 1, 0.3f),
                         env(3, 0.002f, 1.5f, 0.1f, 0.4f), env(0, 0.001f, 3, 0, 0.4f), env(2, 0.001f, 2.5f, 0, 0.4f)})},
      {"Mellow EP", cat({off23, rl(1, 1, 0.25f), env(1, 0.002f, 1, 0.05f, 0.3f), env(0, 0.002f, 3, 0, 0.4f)})},
      {"Clav FM", cat({off23, {{FmFeedback, 0.2f}}, rl(1, 3, 0.45f), env(1, 0.001f, 0.3f, 0.1f, 0.05f), env(0, 0.001f, 1, 0.3f, 0.06f)})},
      {"Harpsi FM", cat({{{FmAlgorithm, 3}}, rl(1, 5, 0.3f), rl(2, 1, 0.3f), rl(3, 2, 0.2f), env(1, 0.001f, 0.4f, 0.05f, 0.3f),
                         env(2, 0.001f, 0.8f, 0.1f, 0.3f), env(0, 0.001f, 2, 0.1f, 0.3f)})},
      {"Vibe keys", cat({off23, {{FmVibrato, 8}, {FmLfoRate, 6}}, rl(1, 4, 0.2f), env(1, 0.001f, 0.5f, 0, 0.6f), env(0, 0.001f, 3, 0, 0.8f)})},
      {"Drawbar FM", cat({{{FmAlgorithm, 7}}, rl(0, 1, 1), rl(1, 0.5f, 0.7f), rl(2, 2, 0.5f), rl(3, 3, 0.35f), env(0, 0.005f, 1, 1, 0.08f),
                          env(1, 0.005f, 1, 1, 0.08f), env(2, 0.005f, 1, 1, 0.08f), env(3, 0.005f, 1, 1, 0.08f)})},
      {"Toy piano FM", cat({off23, rl(1, 7, 0.25f), env(1, 0.001f, 0.2f, 0, 0.2f), env(0, 0.001f, 1, 0, 0.3f)})},
      // Pluck
      {"Koto pluck", cat({off23, {{FmFeedback, 0.15f}}, rl(1, 3, 0.4f), env(1, 0.001f, 0.25f, 0, 0.2f), env(0, 0.001f, 0.9f, 0, 0.3f)})},
      {"Harp pluck", cat({off23, rl(1, 2, 0.25f), env(1, 0.001f, 0.3f, 0, 0.4f), env(0, 0.001f, 1.5f, 0, 0.6f)})},
      {"Steel pluck", cat({off23, rl(1, 6, 0.3f), env(1, 0.001f, 0.12f, 0, 0.2f), env(0, 0.001f, 1.2f, 0, 0.4f)})},
      {"Muted pluck", cat({off23, rl(1, 1, 0.3f), env(1, 0.001f, 0.06f, 0, 0.05f), env(0, 0.001f, 0.25f, 0, 0.08f)})},
      {"Glass pluck", cat({{{FmAlgorithm, 4}}, rl(1, 2, 0.2f), rl(2, 4, 0.4f), rl(3, 1, 0.2f), env(0, 0.001f, 0.8f, 0, 0.3f),
                           env(1, 0.001f, 0.3f, 0, 0.3f), env(2, 0.001f, 0.5f, 0, 0.3f), env(3, 0.001f, 0.2f, 0, 0.3f)})},
      // Bell
      {"Tubular bell", cat({{{FmAlgorithm, 4}}, rl(1, 3.5f, 0.4f), rl(2, 1, 0.5f), rl(3, 1.4f, 0.3f), env(0, 0.001f, 5, 0, 3),
                            env(1, 0.001f, 3, 0, 3), env(2, 0.001f, 4, 0, 3), env(3, 0.001f, 2, 0, 3)})},
      {"Crystal bell", cat({off23, rl(1, 7, 0.3f), env(1, 0.001f, 1.5f, 0, 2), env(0, 0.001f, 3, 0, 2)})},
      {"Gamelan", cat({{{FmAlgorithm, 4}}, rl(1, 2.76f, 0.45f), rl(2, 1.5f, 0.5f), rl(3, 3.1f, 0.25f), env(0, 0.001f, 3, 0, 2),
                       env(1, 0.001f, 1.5f, 0, 2), env(2, 0.001f, 2.5f, 0, 2), env(3, 0.001f, 1, 0, 2)})},
      {"Wind chime FM", cat({off23, rl(1, 9, 0.35f), env(1, 0.001f, 0.8f, 0, 1.5f), env(0, 0.001f, 2, 0, 1.5f), {{FmOctave, 1}}})},
      {"Low bell", cat({{{FmAlgorithm, 4}, {FmOctave, -1}}, rl(1, 1.41f, 0.4f), rl(2, 1, 0.4f), rl(3, 3.5f, 0.2f), env(0, 0.001f, 4, 0, 2.5f),
                        env(1, 0.001f, 2.5f, 0, 2.5f), env(2, 0.001f, 3, 0, 2.5f), env(3, 0.001f, 1.5f, 0, 2.5f)})},
      // Brass & Strings
      {"Bowed FM", cat({off23, {{FmVibrato, 10}, {FmLfoRate, 5}}, rl(1, 1, 0.3f), env(1, 0.3f, 1, 0.3f, 0.5f), env(0, 0.25f, 1, 1, 0.6f)})},
      {"Horn section", cat({off23, {{FmFeedback, 0.25f}}, rl(1, 1, 0.5f), env(1, 0.07f, 0.5f, 0.4f, 0.2f), env(0, 0.04f, 1, 0.9f, 0.25f)})},
      {"FM strings", cat({{{FmAlgorithm, 4}, {FmVibrato, 8}}, rl(1, 1, 0.3f), rl(2, 1, 0.8f), rl(3, 1, 0.3f), {{fmParam(2, FmFine), 9}},
                          env(0, 0.4f, 1, 1, 0.8f), env(1, 0.5f, 1, 1, 0.8f), env(2, 0.4f, 1, 1, 0.8f), env(3, 0.5f, 1, 1, 0.8f)})},
      // Texture
      {"Metal drift", cat({{{FmAlgorithm, 1}, {FmLfoIndex, 0.7f}, {FmLfoRate, 0.2f}}, rl(1, 1.41f, 0.4f), rl(2, 2.3f, 0.35f), rl(3, 0.5f, 0.3f),
                           env(0, 1.5f, 3, 1, 2), env(1, 2, 3, 1, 2), env(2, 2, 3, 1, 2), env(3, 2, 3, 1, 2)})},
      {"Noise cloud", cat({{{FmFeedback, 0.8f}, {FmAlgorithm, 0}}, rl(1, 1, 0.5f), rl(2, 1.5f, 0.5f), rl(3, 1, 0.8f), env(0, 1, 3, 1, 2),
                           env(1, 1, 3, 1, 2), env(2, 1, 3, 1, 2), env(3, 1, 3, 1, 2)})},
      // Sequence
      {"Arp blips", cat({off23, rl(1, 2, 0.35f), env(1, 0.001f, 0.08f, 0, 0.05f), env(0, 0.001f, 0.2f, 0.1f, 0.08f)})},
      // FX
      {"Zap", cat({mono, off23, {{FmPitchEnv, 24}}, rl(1, 1, 0.4f), env(1, 0.001f, 0.5f, 0.1f, 0.2f), env(0, 0.001f, 0.7f, 0, 0.3f)})},
  };
  p.presets.insert(p.presets.end(), more.begin(), more.end());
  // Levels fitted to the category phrase (K-481).
  for (const auto& [name, level] : std::initializer_list<std::pair<const char*, float>>{
           {"Init", 0.323f}, {"Deep FM bass", 0.578f}, {"Punch bass", 0.567f}, {"Growl FM", 0.530f}, {"Wood bass", 0.753f},
           {"Sub thump", 0.528f}, {"Glide bass", 0.566f}, {"Metal bass", 0.613f}, {"Bright FM lead", 0.266f},
           {"Flute lead", 0.277f}, {"Reed lead", 0.236f}, {"Square FM lead", 0.210f}, {"Hollow FM lead", 0.269f},
           {"Sitar lead", 0.273f}, {"Soft FM pad", 0.318f}, {"Glass FM pad", 0.704f}, {"Choir FM pad", 0.764f},
           {"Warm FM pad", 0.206f}, {"Evolving pad", 0.283f}, {"Bright EP", 0.290f}, {"Mellow EP", 0.229f},
           {"Clav FM", 0.249f}, {"Harpsi FM", 0.221f}, {"Vibe keys", 0.214f}, {"Drawbar FM", 0.490f}, {"Toy piano FM", 0.305f},
           {"Koto pluck", 0.347f}, {"Harp pluck", 0.253f}, {"Steel pluck", 0.316f}, {"Muted pluck", 0.623f},
           {"Glass pluck", 0.606f}, {"Tubular bell", 0.246f}, {"Crystal bell", 0.182f}, {"Gamelan", 0.354f},
           {"Wind chime FM", 0.184f}, {"Low bell", 0.297f}, {"Bowed FM", 0.157f}, {"Horn section", 0.173f},
           {"FM strings", 0.304f}, {"Metal drift", 0.257f}, {"Noise cloud", 0.137f}, {"Arp blips", 0.518f}, {"Zap", 0.729f}})
    for (auto& pr : p.presets)
      if (pr.name == name) pr.values.push_back({FmVolume, level});
  v.push_back(p);
}

GL_NOINLINE void addInfo10(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.acid", "Acid Bass", "Synth", PluginKind::Generator, {}, false, {}};
  p.params.resize(AcCount);
  p.params[AcWave] = ch("Wave", {"Saw", "Square"}, 0);
  p.params[AcCutoff] = lg("Cutoff", "Hz", 60, 8000, 500);
  p.params[AcReso] = lin("Resonance", "%", 0, 1, 0.7);
  p.params[AcEnvMod] = lin("Env mod", "%", 0, 1, 0.55);
  p.params[AcDecay] = lg("Decay", "s", 0.03, 2, 0.25);
  p.params[AcAccent] = lin("Accent", "%", 0, 1, 0.6);
  p.params[AcSlide] = lg("Slide time", "s", 0.01, 0.5, 0.06);
  p.params[AcDrive] = lin("Drive", "%", 0, 1, 0.2);
  p.params[AcVolume] = lin("Volume", "%", 0, 1, 0.7);
  p.params[AcTuning] = lin("Tuning", "st", -12, 12, 0);
  p.params[AcBlend] = lin("Wave blend", "%", 0, 1, 0);
  p.params[AcVintage] = tog("Vintage square", 0);
  p.params[AcPulseWidth] = lin("Pulse width", "%", 0.05, 0.95, 0.5);
  p.params[AcPwmRate] = lg("PWM rate", "Hz", 0.05, 10, 1);
  p.params[AcPwmDepth] = lin("PWM depth", "%", 0, 0.45, 0);
  p.params[AcHighPass] = lg("High-pass", "Hz", 10, 500, 10);
  p.params[AcAccentDecay] = lg("Accent decay", "s", 0.03, 2, 0.25);
  p.params[AcKeyFollow] = lin("Key follow", "%", 0, 1, 0);
  p.params[AcClicks] = lin("Clicks", "%", 0, 1, 0);
  p.params[AcDriveTone] = lg("Drive tone", "Hz", 500, 20000, 20000);
  p.params[AcAccentThresh] = lin("Accent threshold", "%", 0, 1, 0.9);
  p.params[AcSeqOn] = tog("Sequencer", 0);
  p.params[AcSeqLength] = lin("Steps", "", 1, 16, 16);
  p.params[AcSeqShuffle] = lin("Shuffle", "%", 0, 1, 0);
  p.params[AcSeqGate] = lin("Gate length", "%", 0.1, 1, 0.5);
  for (int k = 0; k < kAcSteps; ++k) {
    std::string n = "Step " + std::to_string(k + 1);
    p.params[acStep(k, AcStepNote)] = ch((n + " note").c_str(), {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B", "C+"}, 0);
    p.params[acStep(k, AcStepOctave)] = ch((n + " octave").c_str(), {"Down", "Mid", "Up"}, 1);
    p.params[acStep(k, AcStepAccent)] = tog((n + " accent").c_str(), 0);
    p.params[acStep(k, AcStepSlide)] = tog((n + " slide").c_str(), 0);
    p.params[acStep(k, AcStepGate)] = ch((n + " gate").c_str(), {"Rest", "Note", "Tie"}, k % 2 == 0 ? 1 : 0);
  }
  p.midiOutput = true;  // K-438: the sequence goes out on the channel's MIDI output port
  p.sequencerParams = {AcSeqOn};
  p.editorWidth = 920;
  p.presets = {{"Classic", {{AcVolume, 0.31f}}}, {"Squelch", {{AcVolume, 0.25f}, {AcCutoff, 300.f}, {AcReso, 0.9f}, {AcEnvMod, 0.85f}, {AcDecay, 0.4f}}},
               {"Square sub", {{AcVolume, 0.24f}, {AcWave, 1.f}, {AcCutoff, 900.f}, {AcReso, 0.3f}, {AcEnvMod, 0.2f}}},
               {"Dirty", {{AcVolume, 0.24f}, {AcDrive, 0.8f}, {AcReso, 0.8f}}}};
  {  // K-481 bank (2026-12-13): the rest of the 48, Init first. Volume fitted to -13 LUFS on the category phrase.
    using Vals = std::vector<std::pair<int, float>>;
    auto P = [&](const char* name, Vals vals) { p.presets.push_back({name, std::move(vals)}); };
    // A 16-step pattern: "-" rest, "~" tie, else <note 0-12><d|m|u octave>[a accent][s slide].
    auto S = [&](const char* name, const char* steps, Vals vals) {
      vals.push_back({AcSeqOn, 1.f});
      int k = 0;
      for (const char* c = steps; *c && k < kAcSteps;) {
        while (*c == ' ') ++c;
        if (!*c) break;
        float gate = 1, note = 0, oct = 1, acc = 0, sl = 0;
        if (*c == '-') gate = 0, ++c;
        else if (*c == '~') gate = 2, ++c;
        else {
          note = static_cast<float>(std::strtol(c, const_cast<char**>(&c), 10));
          if (*c == 'd') oct = 0, ++c;
          else if (*c == 'm') oct = 1, ++c;
          else if (*c == 'u') oct = 2, ++c;
          for (; *c == 'a' || *c == 's'; ++c) (*c == 'a' ? acc : sl) = 1;
        }
        vals.push_back({acStep(k, AcStepNote), note}), vals.push_back({acStep(k, AcStepOctave), oct});
        vals.push_back({acStep(k, AcStepAccent), acc}), vals.push_back({acStep(k, AcStepSlide), sl});
        vals.push_back({acStep(k, AcStepGate), gate});
        ++k;
      }
      vals.push_back({AcSeqLength, static_cast<float>(k)});
      P(name, std::move(vals));
    };
    p.presets.insert(p.presets.begin(), {"Init", {{AcVolume, 0.275f}}});
    // Bass
    P("Sub Thump", {{AcWave, 1}, {AcCutoff, 200}, {AcReso, 0}, {AcEnvMod, 0.1f}, {AcDecay, 0.1f}, {AcAccent, 0.9f}, {AcVolume, 0.261f}});
    P("Round Sub", {{AcWave, 1}, {AcCutoff, 300}, {AcReso, 0.2f}, {AcEnvMod, 0.15f}, {AcDecay, 0.4f}, {AcVolume, 0.255f}});
    P("Soft Saw", {{AcCutoff, 450}, {AcReso, 0.4f}, {AcEnvMod, 0.35f}, {AcDecay, 0.5f}, {AcVolume, 0.312f}});
    P("Rubber Line", {{AcCutoff, 250}, {AcReso, 0.85f}, {AcEnvMod, 0.7f}, {AcDecay, 0.35f}, {AcSlide, 0.1f}, {AcVolume, 0.249f}});
    P("Hollow Square", {{AcWave, 1}, {AcCutoff, 600}, {AcReso, 0.6f}, {AcEnvMod, 0.5f}, {AcPulseWidth, 0.3f}, {AcVolume, 0.251f}});
    P("Bright Squelch", {{AcCutoff, 700}, {AcReso, 0.92f}, {AcEnvMod, 0.9f}, {AcDecay, 0.3f}, {AcVolume, 0.262f}});
    P("Dark Growl", {{AcCutoff, 150}, {AcReso, 0.8f}, {AcDrive, 0.7f}, {AcDriveTone, 3000}, {AcVolume, 0.241f}});
    P("Gritty Line", {{AcCutoff, 400}, {AcReso, 0.7f}, {AcDrive, 0.9f}, {AcClicks, 0.3f}, {AcVolume, 0.259f}});
    P("Blend Bass", {{AcBlend, 0.5f}, {AcCutoff, 500}, {AcReso, 0.5f}, {AcVolume, 0.435f}});
    P("PWM Bass", {{AcWave, 1}, {AcPwmDepth, 0.3f}, {AcPwmRate, 0.5f}, {AcCutoff, 700}, {AcReso, 0.4f}, {AcVolume, 0.256f}});
    P("Long Decay", {{AcDecay, 1.2f}, {AcEnvMod, 0.6f}, {AcReso, 0.75f}, {AcVolume, 0.306f}});
    P("Short Blip", {{AcDecay, 0.06f}, {AcEnvMod, 0.9f}, {AcReso, 0.8f}, {AcVolume, 0.295f}});
    P("Accent Bite", {{AcAccent, 1}, {AcAccentDecay, 0.1f}, {AcAccentThresh, 0.5f}, {AcVolume, 0.215f}});
    P("Key Tracked", {{AcKeyFollow, 0.8f}, {AcCutoff, 300}, {AcReso, 0.7f}, {AcVolume, 0.308f}});
    P("Lean Bass", {{AcHighPass, 120}, {AcCutoff, 900}, {AcReso, 0.5f}, {AcVolume, 0.449f}});
    P("Vintage Square", {{AcWave, 1}, {AcVintage, 1}, {AcCutoff, 800}, {AcVolume, 0.265f}});
    P("Muted Line", {{AcCutoff, 120}, {AcReso, 0.5f}, {AcEnvMod, 0.3f}, {AcDecay, 0.2f}, {AcVolume, 0.323f}});
    P("Howl", {{AcCutoff, 350}, {AcReso, 1}, {AcEnvMod, 0.95f}, {AcDrive, 0.5f}, {AcVolume, 0.221f}});
    P("Thick Drive", {{AcDrive, 0.6f}, {AcDriveTone, 6000}, {AcBlend, 0.3f}, {AcVolume, 0.318f}});
    P("Click Bass", {{AcWave, 1}, {AcClicks, 1}, {AcDecay, 0.1f}, {AcCutoff, 700}, {AcReso, 0.3f}, {AcEnvMod, 0.4f}, {AcVolume, 0.239f}});
    P("Tuned Down", {{AcTuning, -12}, {AcCutoff, 600}, {AcReso, 0.5f}, {AcVolume, 0.408f}});
    P("Slow Slide", {{AcSlide, 0.3f}, {AcReso, 0.8f}, {AcVolume, 0.289f}});
    P("Narrow Square", {{AcWave, 1}, {AcPulseWidth, 0.12f}, {AcCutoff, 1000}, {AcReso, 0.4f}, {AcVolume, 0.326f}});
    P("Soft Drive", {{AcDrive, 0.4f}, {AcDriveTone, 2500}, {AcReso, 0.5f}, {AcVolume, 0.284f}});
    // Lead
    P("High Squelch", {{AcTuning, 12}, {AcReso, 0.9f}, {AcEnvMod, 0.8f}, {AcVolume, 0.314f}});
    P("Square Lead", {{AcWave, 1}, {AcTuning, 12}, {AcCutoff, 2000}, {AcReso, 0.3f}, {AcEnvMod, 0.3f}, {AcVolume, 0.216f}});
    P("Sliding Lead", {{AcTuning, 12}, {AcSlide, 0.2f}, {AcCutoff, 1200}, {AcReso, 0.6f}, {AcVolume, 0.263f}});
    P("Driven Lead", {{AcTuning, 12}, {AcDrive, 0.8f}, {AcCutoff, 900}, {AcReso, 0.7f}, {AcVolume, 0.219f}});
    P("Thin Lead", {{AcTuning, 12}, {AcHighPass, 300}, {AcCutoff, 2500}, {AcReso, 0.5f}, {AcVolume, 0.257f}});
    // Pluck
    P("Short Pluck", {{AcDecay, 0.05f}, {AcReso, 0.4f}, {AcEnvMod, 0.8f}, {AcCutoff, 900}, {AcVolume, 0.301f}});
    P("Wood Pluck", {{AcWave, 1}, {AcDecay, 0.08f}, {AcCutoff, 600}, {AcReso, 0.3f}, {AcVolume, 0.241f}});
    P("Bright Blip", {{AcClicks, 0.5f}, {AcDecay, 0.04f}, {AcCutoff, 1500}, {AcReso, 0.6f}, {AcVolume, 0.294f}});
    P("Resonant Tick", {{AcDecay, 0.03f}, {AcReso, 0.95f}, {AcEnvMod, 1}, {AcCutoff, 400}, {AcVolume, 0.236f}});
    // Sequence (the built-in sequencer; keys transpose it)
    S("Steady Eights", "0m - 0m - 0m - 0ma - 0m - 0m - 0m - 0ma -", {{AcVolume, 0.535f}});
    S("Octave Jumps", "0d 0m 0d 0u 0d 0m 0da 0u 0d 0m 0d 0u 0d 0ms 0u 0m", {{AcReso, 0.8f}, {AcVolume, 0.411f}});
    S("Slide Walk", "0m 3ms 5m 7ma 5ms 3m 0m - 0m 3ms 5m 10ua 7ms 5m 3m -", {{AcSlide, 0.08f}, {AcVolume, 0.365f}});
    S("Offbeat Pump", "- 0m - 0ma - 0m - 0m - 0m - 0ma - 0m - 7m", {{AcEnvMod, 0.7f}, {AcVolume, 0.516f}});
    S("Minor Run", "0m 3m 7m 10m 12m 10m 7m 3ma 0m 3m 7m 10m 12us 10m 7m 3m", {{AcDecay, 0.15f}, {AcVolume, 0.388f}});
    S("Tied Groove", "0ma ~ 0m - 7m ~ 5ms 3m 0ma ~ - 0m 10d ~ 0m -", {{AcReso, 0.75f}, {AcVolume, 0.354f}});
    S("Sparse Hits", "0ma - - - - - 7m - - - 0m - - 3ma - -", {{AcDecay, 0.6f}, {AcVolume, 0.672f}});
    // FX
    P("Zap Down", {{AcTuning, 12}, {AcDecay, 0.05f}, {AcEnvMod, 1}, {AcReso, 1}, {AcVolume, 0.216f}});
    P("Growl Sweep", {{AcDecay, 2}, {AcEnvMod, 1}, {AcReso, 0.95f}, {AcDrive, 0.5f}, {AcVolume, 0.216f}});
    P("Ring Out", {{AcReso, 1}, {AcCutoff, 2000}, {AcEnvMod, 0}, {AcHighPass, 200}, {AcVolume, 0.181f}});
  }
  v.push_back(p);
}

GL_NOINLINE void addInfo11(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.keys", "Keys", "Synth", PluginKind::Generator, {}, false, {}};
  p.params.resize(KyCount);
  p.params[KyDecay] = lg("Decay", "s", 0.3, 12, 3.5);
  p.params[KyRelease] = lg("Release", "s", 0.02, 3, 0.25);
  p.params[KyHardness] = lin("Hardness", "%", 0, 1, 0.45);
  p.params[KyTreble] = lin("Treble", "dB", -12, 12, 0);
  p.params[KyMuffle] = lg("Muffle", "Hz", 500, 20000, 9000);
  p.params[KyTremRate] = lg("Tremolo rate", "Hz", 0.1, 10, 4.5);
  p.params[KyTremDepth] = lin("Tremolo depth", "%", 0, 1, 0.15);
  p.params[KyStereo] = lin("Stereo", "%", 0, 1, 0.5);
  p.params[KyDetune] = lin("Detune", "ct", 0, 30, 4);
  p.params[KyDrive] = lin("Overdrive", "%", 0, 1, 0.1);
  p.params[KyVelocity] = lin("Velocity sens.", "%", 0, 1, 0.7);
  p.params[KyVolume] = lin("Volume", "%", 0, 1, 0.7);
  p.params[KyVelHardness] = lin("Velocity to hardness", "%", -1, 1, 0);
  p.params[KyVelMuffle] = lin("Velocity to muffle", "%", 0, 1, 0);
  p.params[KyTune] = lin("Tune", "ct", -100, 100, 0);
  p.params[KyStretch] = lin("Stretch", "ct", -50, 50, 0);
  p.params[KyModMode] = ch("Modulation", {"Tremolo", "Auto-pan"}, 0);
  p.params[KyModel] = ch("Model", {"Tine", "Reed", "Bright tine", "Soft", "Grand piano", "Upright piano"}, 0);
  p.params[KyVelCurve] = ch("Velocity curve", {"Linear", "Soft", "Hard"}, 0);
  p.params[KyKeyPan] = lin("Key-tracked pan", "%", 0, 1, 0);
  p.editorWidth = 880;
  p.presets = {{"Classic tine", {}}, {"Soft", {{KyHardness, 0.2f}, {KyMuffle, 4000.f}, {KyTremDepth, 0.f}}},
               {"Bright bark", {{KyHardness, 0.85f}, {KyDrive, 0.5f}, {KyTreble, 4.f}}},
               {"Wide tremolo", {{KyTremDepth, 0.6f}, {KyTremRate, 5.5f}, {KyStereo, 1.f}}},
               // K-481 bank (2026-12-14): new presets by category, levelled below.
               {"Concert Grand", {{KyModel, 4.f}, {KyHardness, 0.5f}, {KyDecay, 8.f}, {KyRelease, 0.6f}, {KyTremDepth, 0.f}, {KyStereo, 0.8f}, {KyDrive, 0.f}, {KyVolume, 0.6871f}}},
               {"Soft Grand", {{KyModel, 4.f}, {KyHardness, 0.25f}, {KyMuffle, 5000.f}, {KyDecay, 7.f}, {KyTremDepth, 0.f}, {KyDrive, 0.f}, {KyVolume, 0.6556f}}},
               {"Bright Grand", {{KyModel, 4.f}, {KyHardness, 0.75f}, {KyTreble, 4.f}, {KyDecay, 7.f}, {KyTremDepth, 0.f}, {KyDrive, 0.f}, {KyVolume, 0.8747f}}},
               {"Parlour Upright", {{KyModel, 5.f}, {KyHardness, 0.5f}, {KyDecay, 5.f}, {KyTremDepth, 0.f}, {KyDetune, 6.f}, {KyDrive, 0.f}, {KyVolume, 0.9213f}}},
               {"Honky Upright", {{KyModel, 5.f}, {KyHardness, 0.6f}, {KyDetune, 18.f}, {KyDecay, 4.f}, {KyTremDepth, 0.f}, {KyDrive, 0.05f}, {KyVolume, 1.0000f}}},
               {"Felt Upright", {{KyModel, 5.f}, {KyHardness, 0.15f}, {KyMuffle, 2500.f}, {KyDecay, 4.f}, {KyRelease, 0.4f}, {KyTremDepth, 0.f}, {KyDrive, 0.f}, {KyVolume, 0.7401f}}},
               {"Reed Bark", {{KyModel, 1.f}, {KyHardness, 0.7f}, {KyDrive, 0.45f}, {KyTremDepth, 0.f}, {KyVolume, 0.4134f}}},
               {"Reed Tremolo", {{KyModel, 1.f}, {KyHardness, 0.45f}, {KyTremDepth, 0.5f}, {KyTremRate, 5.f}, {KyStereo, 0.8f}, {KyVolume, 0.5646f}}},
               {"Mellow Reed", {{KyModel, 1.f}, {KyHardness, 0.25f}, {KyMuffle, 3500.f}, {KyTremDepth, 0.1f}, {KyDrive, 0.f}, {KyVolume, 0.4643f}}},
               {"Auto-pan Tine", {{KyModMode, 1.f}, {KyTremDepth, 0.7f}, {KyTremRate, 3.f}, {KyStereo, 1.f}, {KyVolume, 0.4822f}}},
               {"Velvet Tine", {{KyModel, 3.f}, {KyHardness, 0.2f}, {KyMuffle, 3000.f}, {KyTremDepth, 0.2f}, {KyTremRate, 3.5f}, {KyDrive, 0.f}, {KyVolume, 0.5190f}}},
               {"Crystal Tine", {{KyModel, 2.f}, {KyHardness, 0.6f}, {KyTreble, 3.f}, {KyStereo, 0.9f}, {KyTremDepth, 0.25f}, {KyVolume, 0.4672f}}},
               {"Driven Tine", {{KyModel, 2.f}, {KyHardness, 0.8f}, {KyDrive, 0.7f}, {KyTreble, 2.f}, {KyTremDepth, 0.f}, {KyVolume, 0.3938f}}},
               {"Ballad Keys", {{KyModel, 3.f}, {KyHardness, 0.35f}, {KyDecay, 6.f}, {KyRelease, 0.8f}, {KyTremDepth, 0.15f}, {KyTremRate, 2.5f}, {KyStereo, 0.8f}, {KyVolume, 0.4259f}}},
               {"Stretched Grand", {{KyModel, 4.f}, {KyStretch, 20.f}, {KyHardness, 0.55f}, {KyDecay, 9.f}, {KyTremDepth, 0.f}, {KyDrive, 0.f}, {KyVolume, 0.7916f}}},
               {"Bell Tine", {{KyModel, 2.f}, {KyHardness, 1.f}, {KyTreble, 8.f}, {KyDecay, 5.f}, {KyRelease, 1.f}, {KyTremDepth, 0.f}, {KyTune, 0.f}, {KyVolume, 0.4061f}}},
               {"Music Box Keys", {{KyModel, 2.f}, {KyHardness, 0.9f}, {KyTreble, 6.f}, {KyDecay, 2.f}, {KyRelease, 0.6f}, {KyMuffle, 16000.f}, {KyTremDepth, 0.f}, {KyVolume, 0.4590f}}},
               {"Stopped Keys", {{KyModel, 0.f}, {KyHardness, 0.65f}, {KyDecay, 1.5f}, {KyRelease, 0.15f}, {KyMuffle, 6000.f}, {KyTremDepth, 0.f}, {KyDrive, 0.f}, {KyVolume, 0.6503f}}},
               {"Haze Keys", {{KyModel, 3.f}, {KyHardness, 0.2f}, {KyMuffle, 1500.f}, {KyDecay, 12.f}, {KyRelease, 3.f}, {KyTremDepth, 0.6f}, {KyTremRate, 0.6f}, {KyModMode, 1.f}, {KyStereo, 1.f}, {KyVolume, 0.4460f}}},
               {"Night Tines", {{KyModel, 0.f}, {KyHardness, 0.3f}, {KyMuffle, 5000.f}, {KyDecay, 8.f}, {KyRelease, 1.2f}, {KyTremDepth, 0.3f}, {KyTremRate, 2.f}, {KyModMode, 1.f}, {KyStereo, 0.9f}, {KyVolume, 0.3996f}}}};
  // K-481 batch 3 (2026-12-12): each failing preset's level, fitted to -13 LUFS on its category phrase (true
  // peak at most -0.5 dBTP): replaces the preset's own value, or adds one.
  for (const auto& [name, level] : std::initializer_list<std::pair<const char*, float>>{
      {"Soft", 0.4475f},
      {"Bright bark", 0.4749f}})
    for (auto& pr : p.presets)
      if (pr.name == name) {
        bool set = false;
        for (auto& kv : pr.values)
          if (kv.first == KyVolume) kv.second = level, set = true;
        if (!set) pr.values.push_back({KyVolume, level});
      }
  v.push_back(p);
}

GL_NOINLINE void addInfo12(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.slicer", "Kerf", "Sampler", PluginKind::Generator, {}, true, {}};
  p.params.resize(SlCount);
  p.params[SlMode] = ch("Slicing", {"Transients", "4", "8", "16", "32", "Manual", "Beat grid", "Warp markers"}, 0);
  p.params[SlSensitivity] = lin("Sensitivity", "%", 0, 1, 0.5);
  p.params[SlBaseNote] = lin("Base note", "note", 0, 120, 60);
  p.params[SlPitch] = lin("Pitch", "st", -24, 24, 0);
  p.params[SlAttack] = lg("Attack", "s", 0.0005, 0.5, 0.001);
  p.params[SlRelease] = lg("Release", "s", 0.002, 1, 0.01);
  p.params[SlReverse] = tog("Reverse", 0);
  p.params[SlVolume] = lin("Volume", "%", 0, 1, 0.8);
  p.params[SlFine] = lin("Fine", "ct", -100, 100, 0);
  p.params[SlPlayToEnd] = tog("Play to end", 0);
  p.params[SlHold] = tog("Hold", 0);
  p.params[SlMono] = tog("Monophonic", 0);
  p.params[SlFadeIn] = lin("Fade in", "%", 0, 1, 0);
  p.params[SlFadeOut] = lin("Fade out", "%", 0, 1, 0);
  p.params[SlDeclick] = tog("Declick", 1);
  p.params[SlFitTempo] = tog("Fit to tempo", 0);
  p.params[SlLoopBeats] = lin("Loop length", "beats", 1, 64, 4);
  p.params[SlFitKeepPitch] = tog("Keep pitch", 1);  // K-239: fitted through the stretch, the pitch kept (K-351: on for new instances)
  p.params[SlFilterType] = ch("Filter", {"Off", "Low pass", "High pass", "Band pass"}, 0);
  p.params[SlCutoff] = lg("Cutoff", "Hz", 20, 20000, 20000);
  p.params[SlReso] = lin("Resonance", "%", 0, 1, 0);
  p.params[SlPan] = lin("Pan", "pan", -1, 1, 0);
  p.params[SlVelocity] = lin("Velocity amount", "%", 0, 1, 1);
  p.params[SlChromatic] = lin("Chromatic slice", "", -1, 63, -1);
  p.params[SlMinGap] = lg("Minimum slice gap", "s", 0.01, 0.5, 0.06);
  for (int k = 0; k < kMaxSlices; ++k) {
    std::string n = "Slice " + std::to_string(k + 1);
    p.params[slMarker(k)] = lin((n + " position").c_str(), "%", -1, 1, -1);
    p.params[slParam(k, SliceGain)] = lin((n + " gain").c_str(), "dB", -24, 12, 0);
    p.params[slParam(k, SlicePan)] = lin((n + " pan").c_str(), "pan", -1, 1, 0);
    p.params[slParam(k, SlicePitch)] = lin((n + " pitch").c_str(), "st", -24, 24, 0);
    p.params[slParam(k, SliceReverse)] = tog((n + " reverse").c_str(), 0);
    p.params[slParam(k, SliceCutoff)] = lin((n + " cutoff").c_str(), "%", -1, 1, 0);
    p.params[slParam(k, SliceStart)] = lin((n + " start").c_str(), "%", 0, 1, 0);
    p.params[slParam(k, SliceMute)] = tog((n + " mute").c_str(), 0);
    p.params[slParam2(k, SliceEnd)] = lin((n + " end").c_str(), "%", -1, 1, -1);
    p.params[slParam2(k, SliceReso)] = lin((n + " resonance").c_str(), "%", -1, 1, 0);
    p.params[slParam2(k, SliceDelay)] = lin((n + " delay").c_str(), "s", 0, 1, 0);
    p.params[slParam2(k, SliceCut)] = lin((n + " cut group").c_str(), "", 0, 99, 0);
    p.params[slParam2(k, SliceKey)] = lin((n + " key").c_str(), "note-auto", -1, 127, -1);
  }
  p.params[SlModX] = lin("Modulation X", "%", 0, 1, 0.5);
  p.params[SlModY] = lin("Modulation Y", "%", 0, 1, 0.5);
  p.params[SlEngine] = ch("Engine", {"Classic", "Regions", "Processed"}, 0);
  p.params[SlMaster] = lin("Master level", "x", 0, 2, 1);
  p.params[SlProcPitch] = lin("Processed pitch", "ct", -1200, 1200, 0);
  p.params[SlProcFit] = lin("Processed stretch", "", -20000, 20000, 0);
  // J-153: methods 2..7 all play the one stretch; the eight stored values stay (FL import / export).
  p.params[SlProcMethod] = ch("Stretch method", {"Keep audio", "Keep audio (fill)", "Stretch", "Stretch", "Stretch", "Stretch", "Stretch", "Stretch"}, 4);
  p.params[SlProcFadeIn] = lin("Processed fade in", "ms", 0, 1000, 0);
  p.params[SlProcFadeOut] = lin("Processed fade out", "ms", 0, 1000, 0);
  p.params[SlProcDeclick] = tog("Processed declick", 1);
  p.params[SlSnap] = ch("Marker snap", {"Off", "Zero crossings", "Bar", "Half bar", "Beat", "1/2 beat", "1/3 beat", "1/4 beat", "1/6 beat", "1/8 beat"}, 0);
  p.params[SlSnapZero] = tog("Snap then zero crossing", 0);
  p.params[SlRuler] = ch("Ruler", {"Seconds", "Bars and beats"}, 0);
  p.params[SlGridLines] = tog("Beat grid lines", 1);
  // J-190: slicing on the beat grid (choices: engine/KerfGrid.h Division / Meter).
  p.params[SlGridDiv] = ch("Grid slice size", {"1 bar", "1/2 bar", "1/4", "1/8", "1/16", "1/32", "1/4 T", "1/8 T", "1/16 T"}, 4);
  p.params[SlGridMeter] = ch("Grid meter", {"Detected", "2/4", "3/4", "4/4", "5/4", "6/8"}, 0);
  p.params[SlGridHits] = tog("Grid cuts on the hits", 1);
  p.params[SlGridZero] = tog("Grid cuts on zero crossings", 1);
  p.params[SlGridFollow] = tog("Grid follows the detected beats", 1);
  // K-217: assignable Mod X / Y and velocity (pp::SlDest order).
  const std::vector<std::string> dests = {"Off", "Level", "Cutoff", "Resonance", "Pitch", "Pan", "Start"};
  p.params[SlModXDest] = ch("Modulation X target", dests, SlDestCutoff);
  p.params[SlModXAmt] = lin("Modulation X amount", "%", -1, 1, 1);
  p.params[SlModYDest] = ch("Modulation Y target", dests, SlDestReso);
  p.params[SlModYAmt] = lin("Modulation Y amount", "%", -1, 1, 1);
  p.params[SlVelDest] = ch("Velocity target", dests, SlDestLevel);
  for (int k = 0; k < kMaxSlices; ++k) {  // K-217: per-slice speed and envelope set
    std::string n = "Slice " + std::to_string(k + 1);
    p.params[slParam3(k, SliceSpeed)] = lg((n + " speed").c_str(), "x", 0.25, 4, 1);
    p.params[slParam3(k, SliceEnvSet)] = ch((n + " envelope set").c_str(), {"Main", "Set 2", "Set 3", "Set 4"}, 0);
  }
  // K-217: envelope sets (pp::slVolEnv / slModEnv).
  p.params[SlVolDecay] = lg("Decay", "s", 0.002, 10, 0.5);
  p.params[SlVolSustain] = lin("Sustain", "%", 0, 1, 1);
  for (int e = 0; e < kEnvSets; ++e) {
    const std::string set = e == 0 ? std::string() : "Set " + std::to_string(e + 1) + " ";
    if (e > 0) {
      p.params[slVolEnv(e, SlEnvA)] = lg((set + "attack").c_str(), "s", 0.0005, 0.5, 0.001);
      p.params[slVolEnv(e, SlEnvD)] = lg((set + "decay").c_str(), "s", 0.002, 10, 0.5);
      p.params[slVolEnv(e, SlEnvS)] = lin((set + "sustain").c_str(), "%", 0, 1, 1);
      p.params[slVolEnv(e, SlEnvR)] = lg((set + "release").c_str(), "s", 0.002, 1, 0.01);
    }
    static const char* const kinds[SlEnvKinds] = {"pan", "pitch", "filter"};
    for (int k = 0; k < SlEnvKinds; ++k) {
      const std::string n = set + kinds[k] + " envelope ";
      p.params[slModEnv(e, k, SlEnvA)] = lg((n + "attack").c_str(), "s", 0.0005, 5, 0.01);
      p.params[slModEnv(e, k, SlEnvD)] = lg((n + "decay").c_str(), "s", 0.002, 10, 0.3);
      p.params[slModEnv(e, k, SlEnvS)] = lin((n + "sustain").c_str(), "%", 0, 1, 0);
      p.params[slModEnv(e, k, SlEnvR)] = lg((n + "release").c_str(), "s", 0.002, 10, 0.3);
      p.params[slModEnv(e, k, SlEnvAmt)] = k == SlEnvPan     ? lin((n + "amount").c_str(), "pan", -1, 1, 0)
                                           : k == SlEnvPitch ? lin((n + "amount").c_str(), "st", -48, 48, 0)
                                                             : lin((n + "amount").c_str(), "oct", -8, 8, 0);
    }
  }
  // K-217: the LFO.
  p.params[SlLfoShape] = ch("LFO shape", {"Sine", "Triangle", "Saw up", "Saw down", "Square", "Random"}, 0);
  p.params[SlLfoRate] = lg("LFO rate", "Hz", 0.05, 30, 4);
  p.params[SlLfoSync] = ch("LFO tempo sync", {"Off", "4 bars", "2 bars", "1 bar", "1/2", "1/4", "1/8", "1/16", "1/32"}, 0);
  p.params[SlLfoDelay] = lin("LFO delay", "s", 0, 4, 0);
  p.params[SlLfoRetrig] = tog("LFO restarts with each note", 1);
  p.params[SlLfoVol] = lin("LFO to volume", "%", 0, 1, 0);
  p.params[SlLfoPan] = lin("LFO to pan", "%", 0, 1, 0);
  p.params[SlLfoPitch] = lin("LFO to pitch", "st", 0, 12, 0);
  p.params[SlLfoCut] = lin("LFO to cutoff", "oct", 0, 4, 0);
  // K-217: slice layers; layer B's per-slice parameters copy layer A's (pp::layerPid).
  p.params[SlLayer] = ch("Slice layer", {"A", "B"}, 0);
  p.params[SlLayerKey] = lin("Layer switch key", "note-off", -1, 126, -1);
  auto layerB = [&](int pid) {
    ParamDesc b = p.params[static_cast<size_t>(pid)];
    std::string n = b.name;
    if (!n.empty() && n[0] >= 'A' && n[0] <= 'Z') n[0] = static_cast<char>(n[0] - 'A' + 'a');
    b.name = "Layer B " + n;
    p.params[static_cast<size_t>(layerPid(1, pid))] = b;
  };
  for (int pid = SlMarkers; pid < SlModX; ++pid) layerB(pid);
  for (int pid = Slice3Base; pid < Slice3Base + kMaxSlices * SliceFields3; ++pid) layerB(pid);
  p.presets = {{"Transients", {}}, {"Even 16ths, mono", {{SlMode, 3.f}, {SlMono, 1.f}}}, {"Fit to tempo", {{SlFitTempo, 1.f}, {SlFitKeepPitch, 1.f}, {SlMono, 1.f}}},
               {"On the beat, 8ths", {{SlMode, static_cast<float>(SlModeGrid)}, {SlGridDiv, 3.f}, {SlMono, 1.f}}},
               {"Lo-fi", {{SlFilterType, 1.f}, {SlCutoff, 3000.f}, {SlPitch, -2.f}}},
               // K-481 bank (2026-12-15): new presets (sample-shaping: unity gain against the source).
               {"Sixteen even slices", {{SlMode, 3.f}, {SlVolume, 1.0000f}}},
               {"Thirty-two stutter", {{SlMode, 4.f}, {SlMono, 1.f}, {SlRelease, 0.005f}, {SlVolume, 1.0000f}}},
               {"Quarter grid", {{SlMode, static_cast<float>(SlModeGrid)}, {SlGridDiv, 2.f}, {SlMono, 1.f}, {SlVolume, 0.8259f}}},
               {"Triplet grid", {{SlMode, static_cast<float>(SlModeGrid)}, {SlGridDiv, 7.f}, {SlMono, 1.f}, {SlVolume, 1.0000f}}},
               {"Reverse slices", {{SlReverse, 1.f}, {SlAttack, 0.01f}, {SlRelease, 0.05f}, {SlVolume, 0.9661f}}},
               {"Octave down chops", {{SlPitch, -12.f}, {SlMono, 1.f}, {SlVolume, 0.9427f}}},
               {"Pitched up chops", {{SlPitch, 7.f}, {SlMono, 1.f}, {SlVolume, 1.0000f}}},
               {"Sensitive transients", {{SlSensitivity, 0.8f}, {SlMinGap, 0.03f}, {SlVolume, 0.9465f}}},
               {"Gentle fades", {{SlFadeIn, 0.15f}, {SlFadeOut, 0.3f}, {SlAttack, 0.02f}, {SlRelease, 0.15f}, {SlVolume, 1.0000f}}},
               {"Dark slices", {{SlFilterType, 1.f}, {SlCutoff, 2500.f}, {SlReso, 0.15f}, {SlVolume, 1.0000f}}},
               {"Held slices", {{SlHold, 1.f}, {SlPlayToEnd, 1.f}, {SlMono, 1.f}, {SlVolume, 1.0000f}}}};
  p.legacyDefaults.push_back({SlFitKeepPitch, 0.f});  // K-351: states saved before Keep pitch keep the pitch following the tempo
  p.editorWidth = 820;
  v.push_back(p);
}

GL_NOINLINE void addInfo13(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.granular", "Granular", "Sampler", PluginKind::Generator, {}, true, {}};
  p.params.resize(GrCount);
  p.params[GrPosition] = lin("Position", "%", 0, 1, 0.3);
  p.params[GrSpread] = lin("Spread", "%", 0, 1, 0.1);
  p.params[GrSize] = lg("Grain size", "s", 0.01, 0.5, 0.08);
  p.params[GrDensity] = lg("Density", "Hz", 2, 120, 25);
  p.params[GrPitchRand] = lin("Pitch random", "st", 0, 12, 0.1);
  p.params[GrStereo] = lin("Stereo", "%", 0, 1, 0.6);
  p.params[GrAttack] = lg("Attack", "s", 0.001, 4, 0.05);
  p.params[GrRelease] = lg("Release", "s", 0.01, 8, 0.6);
  p.params[GrFreeze] = tog("Freeze position", 1);
  p.params[GrVolume] = lin("Volume", "%", 0, 1, 0.7);
  p.params[GrSpeed] = lin("Speed", "times", -2, 2, 1);
  p.params[GrShape] = lin("Grain shape", "%", 0.02, 0.5, 0.5);
  p.params[GrLoop] = tog("Loop", 1);
  p.params[GrKeyMode] = ch("Keys", {"Pitch", "Position", "Steps"}, 0);
  p.params[GrBaseNote] = lin("Base note", "note", 0, 127, 60);
  p.params[GrTempoSync] = tog("Tempo sync", 0);
  p.params[GrWobble] = lin("Wobble", "st", 0, 12, 0);
  p.params[GrWobbleRate] = lg("Wobble rate", "Hz", 0.1, 20, 4);
  p.params[GrJitter] = lin("Time jitter", "%", 0, 1, 0);
  p.params[GrTransientHold] = lin("Step hold", "s", 0, 2, 0.25);
  p.params[GrPitch] = lin("Pitch", "st", -24, 24, 0);
  p.params[GrLevel] = ch("Level", {"Classic", "Balanced"}, 1);
  p.legacyModelParam = GrLevel;  // K-341: songs saved before keep their level
  p.editorWidth = 920;  // K-401 Batch 8 Option A Dusk Grid width
  p.presets = {{"Cloud", {{GrVolume, 0.4713f}}}, {"Glitch", {{GrSize, 0.02f}, {GrDensity, 60.f}, {GrSpread, 0.5f}}},
               {"Pad", {{GrSize, 0.25f}, {GrDensity, 12.f}, {GrAttack, 1.2f}, {GrRelease, 3.f}}},
               {"Scan", {{GrFreeze, 0.f}, {GrSpread, 0.02f}}},
               // K-481 bank (2026-12-15): new presets (sample-shaping: unity gain against the source).
               {"Fine mist", {{GrSize, 0.04f}, {GrDensity, 80.f}, {GrSpread, 0.3f}, {GrStereo, 1.f}, {GrAttack, 0.4f}, {GrRelease, 2.f}, {GrVolume, 0.4911f}}},
               {"Crawl scan", {{GrFreeze, 0.f}, {GrSpeed, 0.25f}, {GrSize, 0.15f}, {GrDensity, 20.f}, {GrSpread, 0.05f}, {GrVolume, 0.6046f}}},
               {"Reverse scan", {{GrFreeze, 0.f}, {GrSpeed, -0.5f}, {GrSize, 0.1f}, {GrDensity, 25.f}, {GrVolume, 0.4203f}}},
               {"Shimmer up", {{GrSize, 0.2f}, {GrDensity, 15.f}, {GrPitch, 12.f}, {GrPitchRand, 0.2f}, {GrAttack, 0.8f}, {GrRelease, 2.5f}, {GrVolume, 0.6530f}}},
               {"Low grains", {{GrSize, 0.25f}, {GrDensity, 12.f}, {GrPitch, -12.f}, {GrAttack, 0.6f}, {GrRelease, 2.f}, {GrVolume, 0.6182f}}},
               {"Scattered pitch", {{GrSize, 0.06f}, {GrDensity, 40.f}, {GrPitchRand, 7.f}, {GrSpread, 0.4f}, {GrVolume, 0.4892f}}},
               {"Wobble cloud", {{GrSize, 0.12f}, {GrDensity, 20.f}, {GrWobble, 1.f}, {GrWobbleRate, 3.f}, {GrVolume, 0.5231f}}},
               {"Grain steps", {{GrKeyMode, 2.f}, {GrTransientHold, 0.15f}, {GrSize, 0.05f}, {GrDensity, 30.f}, {GrVolume, 0.3935f}}},
               {"Position keys", {{GrKeyMode, 1.f}, {GrSize, 0.08f}, {GrDensity, 25.f}, {GrRelease, 0.4f}, {GrVolume, 0.4738f}}},
               {"Grain swell", {{GrSize, 0.3f}, {GrDensity, 10.f}, {GrShape, 0.5f}, {GrAttack, 2.f}, {GrRelease, 4.f}, {GrStereo, 1.f}, {GrVolume, 0.9131f}}},
               {"Sharp grains", {{GrSize, 0.03f}, {GrShape, 0.05f}, {GrDensity, 50.f}, {GrJitter, 0.5f}, {GrVolume, 0.4648f}}},
               {"Frozen tone", {{GrSize, 0.4f}, {GrDensity, 30.f}, {GrSpread, 0.f}, {GrPitchRand, 0.f}, {GrAttack, 0.3f}, {GrRelease, 1.5f}, {GrVolume, 1.0000f}}}};
  v.push_back(p);
}

GL_NOINLINE void addInfo14(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.midiout", "MIDI Out", "MIDI", PluginKind::Generator, {}, false, {}};
  p.params.resize(MoCount);
  p.params[MoChannel] = lin("MIDI channel", "", 1, 16, 1);
  p.params[MoProgram] = lin("Program", "", 0, 128, 0);
  p.params[MoVelocity] = lin("Velocity scale", "%", 0, 2, 1);
  p.params[MoPort] = lin("Port", "", 0, 15, 0);
  p.params[MoBankMsb] = lin("Bank MSB", "", -1, 127, -1);
  p.params[MoBankLsb] = lin("Bank LSB", "", -1, 127, -1);
  p.params[MoBendRange] = lin("Pitch bend range", "st", 1, 48, 2);
  p.params[MoVelCurve] = ch("Velocity curve", {"Linear", "Soft", "Hard", "Fixed 100"}, 0);
  p.params[MoMpe] = ch("MPE", {"Off", "On"}, 0);  // K-99
  for (int k = 0; k < kMoKnobs; ++k) {
    std::string n = "Knob " + std::to_string(k + 1);
    p.params[moKnob(k, MoKnobValue)] = lin((n).c_str(), "", 0, 127, 0);
    p.params[moKnob(k, MoKnobType)] = ch((n + " type").c_str(), {"CC", "RPN", "NRPN", "Aftertouch", "Note"}, 0);
    p.params[moKnob(k, MoKnobNumber)] = lin((n + " number").c_str(), "", 0, 16383, 20 + k);
    p.params[moKnob(k, MoKnobMin)] = lin((n + " min").c_str(), "", 0, 16383, 0);
    p.params[moKnob(k, MoKnobMax)] = lin((n + " max").c_str(), "", 0, 16383, 127);
    p.params[moKnob(k, MoKnobChannel)] = lin((n + " channel").c_str(), "", 0, 16, 0);
  }
  p.presets = {{"Channel 1", {}},
               {"MPE Controller", {{MoMpe, 1.f}, {MoBendRange, 48.f}}},
               {"Soft Keys", {{MoVelCurve, 1.f}, {MoVelocity, 0.9f}}},
               {"Fixed Velocity", {{MoVelCurve, 3.f}}}};
  p.editorWidth = 600;  // channel settings window width
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  v.push_back(p);
}

GL_NOINLINE void addInfo15(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.eq", "Parametric EQ", "Filter", PluginKind::Effect, {}, false, {}};
  p.params.resize(EqCount);
  static const char* bandNames[] = {"1", "2", "3", "4", "5", "6", "7"};
  // Reference defaults: bands evenly spaced on the log axis (1/6 + k/9 of
  // 20 Hz..20 kHz), low shelf, five peaks, high shelf.
  double freqs[kEqBands];
  for (int b = 0; b < kEqBands; ++b) freqs[b] = 20.0 * std::pow(1000.0, 1.0 / 6.0 + b / 9.0);
  const int types[kEqBands] = {EqLowShelf, EqPeak, EqPeak, EqPeak, EqPeak, EqPeak, EqHighShelf};
  for (int b = 0; b < kEqBands; ++b) {
    std::string n = std::string("Band ") + bandNames[b];
    p.params[eqParam(b, EqType)] = ch((n + " type").c_str(),
                                      {"Off", "Low cut", "Band pass", "High cut", "Notch", "Low shelf", "Peak", "High shelf"}, types[b]);
    p.params[eqParam(b, EqFreq)] = lg((n + " freq").c_str(), "Hz", 20, 20000, freqs[b]);
    p.params[eqParam(b, EqGain)] = lin((n + " gain").c_str(), "dB", -18, 18, 0);
    p.params[eqParam(b, EqQ)] = lg((n + " Q (legacy)").c_str(), "", 0.1, 18, b == 0 || b == 6 ? 0.707 : 1.0);
    p.params[eqParam(b, EqSlope)] = ch((n + " slope (legacy)").c_str(), {"12 dB", "24 dB", "36 dB", "48 dB", "6 dB"}, 0);
    p.params[eqExt(b, EqOrder)] = ch((n + " order (legacy)").c_str(), {"Gentle", "Normal", "Steep", "Steeper", "Steepest"}, EqOrderNormal);
    p.params[eqExt(b, EqEnabled)] = tog((n + " enabled").c_str(), 1);
    // 25412 / 40124 of 65536 in the reference: 2.0 octaves (peaks), slope 1 (shelves).
    p.params[eqFl(b, EqWidth)] = lin((n + " width").c_str(), "%", 0, 1, b == 0 || b == 6 ? 40124.0 / 65536.0 : 25412.0 / 65536.0);
    p.params[eqFl(b, EqFlOrder)] = ch((n + " order").c_str(), {"Steep 8", "Steep 6", "Steep 4", "Normal", "Gentle 4", "Gentle 6", "Gentle 8"}, EqOrd2);
  }
  p.params[EqMain] = lin("Main level", "dB", -18, 18, 0);
  p.params[EqListen] = ch("Listen", {"Off", "Band 1", "Band 2", "Band 3", "Band 4", "Band 5", "Band 6", "Band 7"}, 0);
  p.params[EqSpectrum] = ch("Histogram", {"Off", "On", "On + peak hold"}, 1);
  p.params[EqHQ] = ch("Quality", {"Standard", "High (decramped)"}, 0);
  p.params[EqTokens] = tog("Band tokens", 1);
  p.params[EqSoloShift] = ch("Band solo on Shift", {"Off", "Adaptive", "Band pass", "Inherit width"}, 1);
  p.params[EqMonitor] = ch("Monitor", {"Off", "Input", "Output"}, 2);
  p.params[EqHistRange] = ch("Histogram range", {"-60 dB", "-90 dB", "-120 dB", "Matched"}, 1);
  p.params[EqPivot] = ch("Pivot slope", {"0 dB/oct", "1.5 dB/oct", "3 dB/oct", "4.5 dB/oct", "6 dB/oct"}, 2);
  p.params[EqSmoothing] = ch("Time smoothing", {"Fastest", "Fast", "Medium", "Slow", "Slowest"}, 2);
  p.params[EqHeatmap] = ch("Heat map", {"Off", "Top", "Bottom", "Full"}, 0);
  p.params[EqModel] = ch("Band model", {"Legacy", "Reference", "Classic"}, 1);
  p.params[EqMainLin] = lin("Output (classic)", "x", 0, 12, 1);
  p.params[EqLinear] = ch("Linear phase", {"Off", "Lowest", "Low", "Medium", "High", "Higher", "Highest"}, 0);
  p.params[EqPhaseView] = tog("Show phase", 0);
  p.params[EqHistAvg] = tog("Histogram average", 0);
  for (int b = 0; b < kEqBands; ++b)  // K-37: the classic band model reaches down to 10 Hz (from FL imports)
    p.params[EqClassicLow + b] = lg((std::string("Band ") + bandNames[b] + " below 20 Hz").c_str(), "Hz", 10, 20, 20);
  p.editorWidth = 900;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark)
  auto band = [](int b, int f, float v) { return std::make_pair(eqParam(b, f), v); };
  auto fl = [](int b, int f, float v) { return std::make_pair(eqFl(b, f), v); };
  p.presets = {{"Flat", {}},
               {"Low cut 80 Hz", {band(0, EqType, EqLowCut), band(0, EqFreq, 80), fl(0, EqWidth, 0.55f), fl(0, EqFlOrder, EqSteep4)}},
               {"Vocal presence", {band(0, EqType, EqLowCut), band(0, EqFreq, 100), fl(0, EqWidth, 0.55f), band(2, EqGain, -2.5f), band(2, EqFreq, 350),
                                   band(4, EqGain, 3), band(4, EqFreq, 3200), band(6, EqGain, 2), band(6, EqFreq, 11000)}},
               {"Kick punch", {band(0, EqGain, 4), band(0, EqFreq, 55), band(2, EqGain, -4), band(2, EqFreq, 300), band(4, EqGain, 3), band(4, EqFreq, 4000)}},
               {"Air", {band(6, EqGain, 4), band(6, EqFreq, 10000)}},
               {"Telephone", {band(0, EqType, EqLowCut), band(0, EqFreq, 400), fl(0, EqWidth, 0.55f), fl(0, EqFlOrder, EqSteep6), band(6, EqType, EqHighCut),
                              band(6, EqFreq, 3200), fl(6, EqWidth, 0.55f), fl(6, EqFlOrder, EqSteep6), band(3, EqGain, 6), band(3, EqFreq, 1500),
                              {EqMain, 7.f}}}};
  // K-481 batch 16 (2026-12-16): more by task (target 16).
  p.presets.insert(p.presets.end(), {
      {"Mud cut", {band(2, EqGain, -3.5f), band(2, EqFreq, 300)}},
      {"Bass weight", {band(0, EqGain, 3), band(0, EqFreq, 70), band(2, EqGain, -2), band(2, EqFreq, 250)}},
      {"Snare crack", {band(1, EqGain, 2), band(1, EqFreq, 200), band(3, EqGain, -2), band(3, EqFreq, 700), band(4, EqGain, 3), band(4, EqFreq, 5000)}},
      {"Master sheen", {band(0, EqType, EqLowCut), band(0, EqFreq, 25), fl(0, EqWidth, 0.55f), band(6, EqGain, 1.5f), band(6, EqFreq, 12000)}},
      {"Warm tilt", {band(0, EqGain, 2), band(0, EqFreq, 200), band(6, EqGain, -3), band(6, EqFreq, 4000)}},
      {"Bright tilt", {band(0, EqGain, -2), band(0, EqFreq, 200), band(6, EqGain, 3), band(6, EqFreq, 4000)}},
      {"De-ess band", {band(5, EqGain, -4), band(5, EqFreq, 6500)}},
      {"Guitar clarity", {band(0, EqType, EqLowCut), band(0, EqFreq, 90), fl(0, EqWidth, 0.55f), band(2, EqGain, -2), band(2, EqFreq, 400), band(4, EqGain, 2), band(4, EqFreq, 2500)}},
      {"Hollow mids", {band(3, EqGain, -9), band(3, EqFreq, 900), {EqMain, 1.f}}},
      {"Sub tighten", {band(0, EqType, EqLowCut), band(0, EqFreq, 30), fl(0, EqWidth, 0.55f), fl(0, EqFlOrder, EqSteep6), band(1, EqGain, -2), band(1, EqFreq, 150)}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo16(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.filter", "Filter", "Filter", PluginKind::Effect, {}, false, {}};
  p.params.resize(FltCount);
  p.params[FltMode] = ch("Mode", {"Low pass", "Band pass", "High pass", "Notch", "Low shelf", "Peak", "High shelf"}, 0);
  p.params[FltCutoff] = lg("Cutoff", "Hz", 20, 20000, 20000);
  p.params[FltReso] = lin("Resonance", "%", 0, 1, 0.1);
  p.params[FltMix] = lin("Mix", "%", 0, 1, 1);
  p.params[FltSlope] = ch("Slope", {"12 dB/oct", "24 dB/oct"}, 0);
  p.params[FltGain] = lin("Gain", "dB", -24, 24, 0);
  p.params[FltBlend] = tog("Multi-mode blend", 0);
  p.params[FltLPLevel] = lin("Low pass level", "%", 0, 1, 1);
  p.params[FltBPLevel] = lin("Band pass level", "%", 0, 1, 0);
  p.params[FltHPLevel] = lin("High pass level", "%", 0, 1, 0);
  p.params[FltDcBlock] = tog("Remove DC", 0);
  p.params[FltModel] = ch("Model", {"Modern", "Classic"}, 0);
  p.params[FltCutK] = lin("Cutoff", "%", 0, 1, 1);
  p.params[FltResK] = lin("Resonance", "%", 0, 1, 0.2);
  p.editorWidth = 800;
  p.presets = {{"Open", {}}, {"Dark", {{FltCutoff, 1200.f}}}, {"Telephone band", {{FltMode, 1.f}, {FltCutoff, 1500.f}, {FltReso, 0.4f}}},
               {"Steep sweep", {{FltSlope, 1.f}, {FltCutoff, 900.f}, {FltReso, 0.5f}}}, {"Air shelf", {{FltMode, 6.f}, {FltCutoff, 9000.f}, {FltGain, 4.f}}}};
  p.presets.push_back({"Classic sweep", {{FltModel, 1.f}, {FltCutK, 0.45f}, {FltResK, 0.7f}, {FltHPLevel, 0.f}, {FltDcBlock, 1.f}}});
  // K-481 batch 16 (2026-12-16): more by task (target 16).
  p.presets.insert(p.presets.end(), {
      {"Gentle lowpass", {{FltCutoff, 6000.f}}},
      {"Low rumble cut", {{FltMode, 2.f}, {FltCutoff, 60.f}}},
      {"Vocal highpass", {{FltMode, 2.f}, {FltCutoff, 90.f}}},
      {"Resonant 24", {{FltSlope, 1.f}, {FltCutoff, 1500.f}, {FltReso, 0.65f}}},
      {"Half-wet dark", {{FltCutoff, 800.f}, {FltMix, 0.5f}}},
      {"Notch 1k", {{FltMode, 3.f}, {FltCutoff, 1000.f}, {FltReso, 0.5f}}},
      {"Low shelf boost", {{FltMode, 4.f}, {FltCutoff, 150.f}, {FltGain, 3.f}}},
      {"Presence peak", {{FltMode, 5.f}, {FltCutoff, 3000.f}, {FltGain, 3.f}, {FltReso, 0.3f}}},
      {"Dark shelf", {{FltMode, 6.f}, {FltCutoff, 5000.f}, {FltGain, -4.f}}},
      {"Classic warm", {{FltModel, 1.f}, {FltCutK, 0.7f}, {FltResK, 0.2f}, {FltHPLevel, 0.f}, {FltDcBlock, 1.f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo17(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.comp", "Compressor", "Dynamics", PluginKind::Effect, {}, false, {}};
  p.params.resize(CmpCount);
  p.params[CmpThreshold] = lin("Threshold", "dB", -60, 0, -18);
  p.params[CmpRatio] = lg("Ratio", "x", 0.4, 30, 4);
  p.params[CmpAttack] = lg("Attack", "s", 0.0001, 0.4, 0.005);
  p.params[CmpRelease] = lg("Release", "s", 0.001, 4, 0.12);
  p.params[CmpKnee] = lin("Knee", "dB", 0, 24, 6);
  p.params[CmpMakeup] = lin("Makeup", "dB", 0, 24, 0);
  p.params[CmpDetector] = ch("Detector", {"Peak", "RMS"}, 0);
  p.params[CmpCharacter] = ch("Character", {"Clean", "Vintage"}, 0);
  p.params[CmpLookahead] = lin("Lookahead", "ms", 0, 10, 0);
  p.params[CmpMix] = lin("Mix", "%", 0, 1, 1);
  p.params[CmpOutput] = lin("Gain", "dB", -30, 30, 0);
  p.params[CmpKeyHpf] = lg("Detector high-pass", "Hz", 20, 500, 20);
  p.params[CmpFastRelease] = tog("Fast release", 0);
  p.params[CmpLimiter] = tog("Output limiter", 1);
  p.params[CmpSidechain] = ch("Detector input", {"Own signal", "Sidechain"}, 0);
  p.editorWidth = 700;
  p.presets = {{"Gentle glue", {{CmpThreshold, -14.f}, {CmpRatio, 2.f}, {CmpAttack, 0.01f}, {CmpRelease, 0.2f}, {CmpMakeup, 2.f}}},
               {"Punchy drums", {{CmpThreshold, -20.f}, {CmpRatio, 4.f}, {CmpAttack, 0.02f}, {CmpRelease, 0.08f}, {CmpMakeup, 4.f}}},
               {"Vocal leveler", {{CmpThreshold, -22.f}, {CmpRatio, 3.f}, {CmpAttack, 0.003f}, {CmpRelease, 0.15f}, {CmpMakeup, 5.f}}},
               {"Squash", {{CmpThreshold, -30.f}, {CmpRatio, 12.f}, {CmpAttack, 0.0005f}, {CmpRelease, 0.05f}, {CmpMakeup, 14.f}, {CmpLookahead, 3.f}}}};
  // K-2: new instances start where the reference compressor does (0 dB, 1:1, 15 ms, 200 ms, hard).
  setReferenceDefaults(p, {{CmpThreshold, 0}, {CmpRatio, 1}, {CmpAttack, 0.015}, {CmpRelease, 0.2}, {CmpKnee, 0}});
  // K-481 batch 14 (2026-12-15): more across the effect categories (target 16).
  p.presets.insert(p.presets.end(), {
      {"Light touch", {{CmpThreshold, -12.f}, {CmpRatio, 1.5f}, {CmpAttack, 0.02f}, {CmpRelease, 0.3f}, {CmpOutput, 0.f}, {CmpKnee, 0.f}}},
      {"Soft knee", {{CmpThreshold, -18.f}, {CmpRatio, 2.f}, {CmpKnee, 18.f}, {CmpOutput, 3.49f}, {CmpAttack, 0.015f}, {CmpRelease, 0.2f}}},
      {"Snare snap", {{CmpThreshold, -22.f}, {CmpRatio, 5.f}, {CmpAttack, 0.015f}, {CmpRelease, 0.06f}, {CmpOutput, 4.64f}, {CmpKnee, 0.f}}},
      {"Room crush", {{CmpThreshold, -35.f}, {CmpRatio, 10.f}, {CmpAttack, 0.001f}, {CmpRelease, 0.1f}, {CmpMix, 0.5f}, {CmpOutput, 5.21f}, {CmpKnee, 0.f}}},
      {"Kick hold", {{CmpThreshold, -15.f}, {CmpRatio, 3.f}, {CmpAttack, 0.03f}, {CmpRelease, 0.15f}, {CmpOutput, 0.f}, {CmpKnee, 0.f}}},
      {"Bass even", {{CmpThreshold, -24.f}, {CmpRatio, 4.f}, {CmpAttack, 0.01f}, {CmpRelease, 0.2f}, {CmpDetector, 1.f}, {CmpOutput, 6.58f}, {CmpKnee, 0.f}}},
      {"Vocal smooth", {{CmpThreshold, -20.f}, {CmpRatio, 2.5f}, {CmpAttack, 0.005f}, {CmpRelease, 0.25f}, {CmpDetector, 1.f}, {CmpOutput, 3.83f}, {CmpKnee, 0.f}}},
      {"Vocal upfront", {{CmpThreshold, -26.f}, {CmpRatio, 5.f}, {CmpAttack, 0.002f}, {CmpRelease, 0.1f}, {CmpOutput, 9.93f}, {CmpKnee, 0.f}}},
      {"Mix bus", {{CmpThreshold, -10.f}, {CmpRatio, 2.f}, {CmpAttack, 0.03f}, {CmpRelease, 0.3f}, {CmpKnee, 12.f}, {CmpOutput, 0.f}}},
      {"Vintage bus", {{CmpCharacter, 1.f}, {CmpThreshold, -14.f}, {CmpRatio, 3.f}, {CmpOutput, 0.f}, {CmpAttack, 0.015f}, {CmpRelease, 0.2f}, {CmpKnee, 0.f}}},
      {"Slow pump", {{CmpThreshold, -24.f}, {CmpRatio, 4.f}, {CmpAttack, 0.03f}, {CmpRelease, 0.4f}, {CmpOutput, 6.f}, {CmpKnee, 0.f}}},
      {"Low-cut detector", {{CmpKeyHpf, 150.f}, {CmpThreshold, -18.f}, {CmpRatio, 4.f}, {CmpOutput, 2.62f}, {CmpAttack, 0.015f}, {CmpRelease, 0.2f}, {CmpKnee, 0.f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo18(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.limiter", "Limiter", "Dynamics", PluginKind::Effect, {}, false, {}};
  p.params.resize(LimCount);
  // κ2: ranges and defaults follow the reference limiter (gain up to +18 dB,
  // ceiling up to +12 dB, times up to 1 s / 2 s, curves 1-8).
  p.params[LimGain] = lin("Gain", "dB", -36, 24, 0);
  p.params[LimCeiling] = lin("Ceiling", "dB", -36, 12, 0);
  p.params[LimRelease] = lg("Release (legacy)", "s", 0.001, 2, 0.0855);
  p.params[LimAttack] = lg("Attack (look-ahead)", "s", 0.0001, 1, 0.002);
  p.params[LimHold] = lg("Sustain (peak window)", "s", 0.0001, 1, 0.01);
  p.params[LimRelCurve] = ch("Release curve", {"1", "2", "3", "4", "5", "6", "7", "8"}, 2);
  p.params[LimAtkCurve] = ch("Attack curve", {"1", "2", "3", "4", "5", "6", "7", "8"}, 2);
  p.params[LimSaturation] = lin("Saturation threshold", "dB", -36, 0, 0);
  p.params[LimCompThresh] = lin("Comp threshold", "dB", -60, 0, 0);
  p.params[LimCompRatio] = lg("Comp ratio", "x", 0.25, 20, 1);
  p.params[LimCompKnee] = lin("Comp soft knee", "dB", 0, 24, 0);
  p.params[LimCompAttack] = lg("Comp attack", "s", 0.0001, 1, 0.0001);
  p.params[LimCompRelease] = lg("Comp release (legacy)", "s", 0.001, 2, 0.248);
  p.params[LimCompRms] = lg("Comp RMS window", "s", 0.0001, 1, 0.001);
  p.params[LimCompCurve] = ch("Comp curve", {"1", "2", "3", "4", "5", "6", "7", "8"}, 0);
  p.params[LimGateThresh] = lin("Noise threshold", "dB", -80, 0, -80);
  p.params[LimGateFloor] = lin("Noise gain", "dB", -80, 0, 0);
  p.params[LimGateRelease] = lg("Noise release (legacy)", "s", 0.001, 2, 0.05);
  p.params[LimSafety] = tog("0.2 dB safety", 0);
  p.params[LimView] = ch("View", {"Limiter", "Compressor"}, 0);
  p.params[LimSidechain] = ch("Comp detector input", {"Own signal", "Sidechain"}, 0);
  p.params[LimCompShape] = lin("Comp knee", "%", -1, 1, 0);
  // K-37: the release knobs reach 0 ms. Saved automation holds normalized positions of the old 1 ms..2 s
  // range, so states from before keep those knobs (range 0) and everything else uses the new ones.
  p.params[LimRange] = ch("Release range", {"From 1 ms", "From 0 ms"}, 0);
  auto wide = [](const char* n, double d) {
    ParamDesc x = lin(n, "s", 0, 2, d);
    x.scale = ParamScale::Curve501;
    return x;
  };
  p.params[LimReleaseW] = wide("Release", 0.0855);
  p.params[LimCompReleaseW] = wide("Comp release", 0.248);
  p.params[LimGateReleaseW] = wide("Noise release", 0.05);
  p.editorWidth = 820;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark)
  p.presets = {{"Safety", {}}, {"Loud master", {{LimGain, 6.f}, {LimCeiling, -1.5f}, {LimRelease, 0.06f}}},
               {"Brickwall -1 dB", {{LimCeiling, -1.f}}},
               {"Bus glue", {{LimCompThresh, -18.f}, {LimCompRatio, 2.5f}, {LimCompAttack, 0.01f}, {LimCompRelease, 0.2f}, {LimGain, 3.f}}},
               {"Gated drums", {{LimGateThresh, -38.f}, {LimGateFloor, -60.f}, {LimGateRelease, 0.08f}}}};
  setReferenceDefaults(p, {{LimRange, 1}});
  // K-481 batch 14 (2026-12-15): more across the effect categories (target 16).
  p.presets.insert(p.presets.end(), {
      {"Light limit", {{LimCeiling, -3.f}, {LimGain, 0.69f}, {LimRange, 0.f}}},
      {"Clear limit", {{LimAttack, 0.005f}, {LimCeiling, -4.f}, {LimGain, 1.5f}, {LimRange, 0.f}}},
      {"Drum limit", {{LimReleaseW, 0.03f}, {LimRelease, 0.03f}, {LimCeiling, -6.f}, {LimGain, 2.89f}, {LimRange, 0.f}}},
      {"Bass limit", {{LimReleaseW, 0.15f}, {LimRelease, 0.15f}, {LimCeiling, -5.f}, {LimGain, 2.25f}, {LimRange, 0.f}}},
      {"Vocal limit", {{LimCompThresh, -20.f}, {LimCompRatio, 3.f}, {LimCeiling, -4.f}, {LimGain, 4.f}, {LimRange, 0.f}}},
      {"Master safety", {{LimSafety, 1.f}, {LimCeiling, -2.f}, {LimGain, 2.f}, {LimRange, 0.f}}},
      {"Bus comp limit", {{LimCompThresh, -14.f}, {LimCompRatio, 2.f}, {LimCeiling, -3.f}, {LimGain, 3.f}, {LimRange, 0.f}}},
      {"Saturated limit", {{LimSaturation, -6.f}, {LimCeiling, -5.f}, {LimGain, 5.f}, {LimRange, 0.f}}},
      {"Crushed limit", {{LimReleaseW, 0.01f}, {LimRelease, 0.01f}, {LimCeiling, -10.f}, {LimGain, 10.f}, {LimRange, 0.f}}},
      {"Quiet floor", {{LimGateThresh, -30.f}, {LimGateFloor, -20.f}, {LimCeiling, -2.5f}, {LimGain, 0.35f}, {LimRange, 0.f}}},
      {"Slow release", {{LimReleaseW, 0.5f}, {LimRelease, 0.5f}, {LimCeiling, -6.f}, {LimGain, 2.89f}, {LimRange, 0.f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo19(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.gate", "Gate", "Dynamics", PluginKind::Effect, {}, false, {}};
  p.params.resize(GtCount);
  p.params[GtThreshold] = lin("Threshold", "dB", -80, 0, -40);
  p.params[GtAttack] = lg("Attack", "s", 0.0001, 0.1, 0.001);
  p.params[GtHold] = lg("Hold", "s", 0.001, 1, 0.02);
  p.params[GtRelease] = lg("Release", "s", 0.005, 2, 0.1);
  p.params[GtRange] = lin("Range", "dB", -80, 0, -80);
  p.params[GtHysteresis] = lin("Hysteresis", "dB", 0, 12, 0);
  p.params[GtLookahead] = lin("Look-ahead", "ms", 0, 5, 0);
  p.params[GtKeyHpf] = lg("Key high-pass", "Hz", 20, 2000, 20);
  p.params[GtKeyLpf] = lg("Key low-pass", "Hz", 200, 20000, 20000);
  p.params[GtFlip] = tog("Duck (inverse)", 0);
  p.editorWidth = 800;
  p.presets = {{"Noise gate", {}}, {"Tight drums", {{GtThreshold, -30.f}, {GtHold, 0.005f}, {GtRelease, 0.04f}}},
               {"Gentle", {{GtThreshold, -45.f}, {GtRange, -12.f}, {GtRelease, 0.25f}}}};
  // K-481 batch 14 (2026-12-15): more across the effect categories (target 16).
  p.presets.insert(p.presets.end(), {
      {"Light gate", {{GtThreshold, -16.f}, {GtRange, -4.f}}},
      {"Soft floor", {{GtThreshold, -15.f}, {GtRange, -6.f}, {GtRelease, 0.4f}}},
      {"Kick gate", {{GtThreshold, -18.f}, {GtKeyLpf, 200.f}, {GtHold, 0.01f}, {GtRelease, 0.05f}, {GtRange, -30.f}}},
      {"Snare gate", {{GtThreshold, -14.f}, {GtKeyHpf, 200.f}, {GtHold, 0.02f}, {GtRelease, 0.08f}, {GtRange, -8.f}}},
      {"Hat tidy", {{GtKeyHpf, 2000.f}, {GtThreshold, -14.f}, {GtRange, -8.f}}},
      {"Bass tidy", {{GtThreshold, -22.f}, {GtKeyLpf, 300.f}, {GtRange, -12.f}, {GtRelease, 0.15f}}},
      {"Vocal gate", {{GtThreshold, -15.f}, {GtHysteresis, 6.f}, {GtRelease, 0.3f}, {GtRange, -8.f}, {GtLookahead, 2.f}}},
      {"Bus floor", {{GtThreshold, -17.f}, {GtRange, -3.f}, {GtRelease, 0.5f}}},
      {"Chop gate", {{GtThreshold, -14.f}, {GtHold, 0.001f}, {GtRelease, 0.01f}}},
      {"Duck pump", {{GtFlip, 1.f}, {GtThreshold, -14.f}, {GtRange, -4.f}, {GtRelease, 0.2f}}},
      {"Look-ahead gate", {{GtLookahead, 5.f}, {GtThreshold, -14.f}, {GtRange, -10.f}}},
      {"Hysteresis gate", {{GtHysteresis, 6.f}, {GtThreshold, -10.f}, {GtRange, -8.f}}},
      {"Slow open", {{GtAttack, 0.01f}, {GtThreshold, -20.f}, {GtRange, -20.f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo20(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.delay", "Tracer", "Delay & reverb", PluginKind::Effect, {}, false, {}};
  p.params.resize(DlyCount);
  p.params[DlySync] = tog("Tempo sync", 1);
  p.params[DlyTime] = ch("Time", {"1/32", "1/16T", "1/16.", "1/16", "1/8T", "1/16..", "1/8", "1/4T", "1/8.", "1/4", "1/4.", "1/2", "1/64", "1/2T", "1/2.", "1 bar"}, 8);
  p.params[DlyTimeMs] = lg("Time (free)", "ms", 1, 3000, 300);
  p.params[DlyFeedback] = lin("Feedback", "%", 0, 1.25, 0.4);
  p.params[DlyMode] = ch("Feedback mode", {"Normal", "Ping-pong", "Invert", "Mono", "Off"}, 1);
  p.params[DlyOffset] = lin("Stereo offset", "ms", -500, 500, 0);
  p.params[DlyCutoff] = lg("Feedback cutoff", "Hz", 300, 20000, 7000);
  p.params[DlyLowCut] = lg("Feedback low cut", "Hz", 20, 2000, 60);
  p.params[DlyModRate] = lg("Mod rate", "Hz", 0.05, 10, 0.5);
  p.params[DlyModDepth] = lin("Mod depth", "%", 0, 1, 0);
  p.params[DlySaturation] = lin("Saturation", "%", 0, 1, 0);
  p.params[DlyDry] = lin("Dry", "%", 0, 1, 1);
  p.params[DlyWet] = lin("Wet", "%", 0, 1, 0.3);
  p.params[DlyFilterType] = ch("Feedback filter", {"Classic", "Resonant LP", "Resonant HP", "Resonant BP", "Off"}, 0);
  p.params[DlyResonance] = lin("Feedback resonance", "%", 0, 1, 0.3);
  p.params[DlyDiffusion] = lin("Diffusion", "%", 0, 1, 0);
  p.params[DlyDiffSpread] = lin("Diffusion spread", "%", 0, 1, 0.5);
  p.params[DlyDistType] = ch("Distortion", {"Off", "Limit", "Saturate"}, 0);
  p.params[DlyDistThresh] = lin("Threshold", "dB", -28.5, 0, 0);
  p.params[DlyDistHardness] = lin("Hardness", "%", 0, 1, 0);
  p.params[DlyDistSymmetry] = lin("Symmetry", "%", 0, 1, 0);
  p.params[DlyBits] = lin("Bit depth", "", 2, 16, 16);
  p.params[DlyRateReduce] = lg("Sample rate", "Hz", 500, 48000, 48000);
  p.params[DlyKeepPitch] = tog("Keep pitch", 0);
  p.params[DlyTimeSmooth] = lin("Time smooth", "ms", 0, 1000, 20);
  p.params[DlyModCutoff] = lin("Mod cutoff", "%", 0, 1, 0);
  p.params[DlyStereoSpread] = lin("Stereo spread", "%", 0, 1, 1);
  p.params[DlyTone] = lin("Output tone", "%", -1, 1, 0);
  p.params[DlyInput] = lin("Input send", "%", 0, 1, 1);
  p.params[DlyInputPan] = lin("Input pan", "pan", -1, 1, 0);
  p.params[DlyModel] = ch("Delay model", {"Legacy", "Reference", "Classic", "Stereo reference"}, 1);
  {
    static const char* nm[26] = {"Input level", "Stereo type", "Tempo sync", "Keep pitch", "Time", "R/L offset", "Time smoothing",
                                 "Stereo spread", "Mod rate", "Mod time", "Mod cutoff", "Diffusion level", "Diffusion spread",
                                 "Distortion type", "Feedback", "Filter type", "Cutoff", "Resonance", "Threshold", "Hardness",
                                 "Symmetry", "Rate reduction", "Bit reduction", "Wet", "Tone", "Dry"};
    static const float def[26] = {1, 0, 1, 0, 95.f / 767, 0.5f, 0.5f, 1, 0.3f, 0, 0, 0, 0.5f, 0, 0.5f, 0, 1, 0, 0, 1, 0, 1, 1, 0.8f, 0.5f, 1};
    for (int k = 0; k < 26; ++k) p.params[DlyD3Raw0 + k] = lin((std::string(nm[k]) + " (stereo ref.)").c_str(), "%", 0, 1, def[k]);
  }
  p.params[DlyClsStepRound] = tog("Whole-step rounding", 0);
  p.params[DlyClsBpm] = lin("Own tempo", "BPM", 0, 280, 0);
  p.params[DlyClsCoef] = lin("Feedback filter", "%", 0, 1, 1);
  p.params[DlyClsScaleSr] = tog("Filter follows the sample rate", 1);
  p.params[DlyClsFb] = lin("Feedback", "%", 0, 1, 0.5);
  p.params[DlyClsMode] = ch("Mode", {"Normal", "Swap outputs", "Ping-pong"}, 0);
  p.params[DlyClsOffset] = lin("Stereo offset", "ms", -500, 500, 0);
  p.params[DlyClsIn] = lin("Input", "x", 0, 1.9025, 1);
  p.params[DlyClsPan] = lin("Input pan", "pan", -1, 1, 0);
  p.params[DlyClsDry] = lin("Dry", "x", 0, 1.9025, 1);
  p.params[DlyType3] = ch("Delay type", {"Fake stereo", "True stereo", "Ping-pong", "Off"}, 1);
  p.params[DlyTicks] = lin("Time (ticks)", "ticks", 1, 768, 192);
  p.params[DlyTimeR] = lin("Time R/L offset", "%", -1, 1, 0);
  p.params[DlySpread3] = lin("Stereo spread", "%", 0, 1, 1);
  p.params[DlyModRate3] = lg("Modulation rate", "Hz", 0.11, 20, 1.1386);
  p.params[DlyFilter3] = ch("Filter mode", {"Low pass", "High pass", "Band pass", "Off"}, 0);
  p.params[DlyCutoff3] = lg("Feedback cutoff", "Hz", 20, 22000, 22000);
  p.params[DlyRate3] = lg("Rate reduction", "Hz", 150, 48000, 48000);
  // Reference defaults (shipped default state): quarter note, 62.5 % feedback, full wet, 500 ms smoothing.
  p.params[DlyFeedback].def = 0.625;
  p.params[DlyWet].def = 1.0;
  p.params[DlyTimeSmooth].def = 500;
  p.params[DlyDistType].def = 2;
  p.editorWidth = 960;  // c080: the Echo stage editor (PluginEditorsDelayRef.cpp)
  p.presets = {{"Quarter note", {{DlyWet, 0.4f}}},
               {"Dotted eighth", {{DlyTicks, 144.f}, {DlyFeedback, 0.5f}, {DlyWet, 0.6f}}},
               {"Slapback", {{DlySync, 0.f}, {DlyTimeMs, 110.f}, {DlyFeedback, 0.1f}, {DlyType3, 0.f}, {DlyWet, 0.5f}}},
               {"Wide ping-pong", {{DlyType3, 2.f}, {DlyTicks, 96.f}, {DlyTimeR, -0.4f}, {DlyFeedback, 0.6f}, {DlyCutoff3, 4500.f}, {DlyWet, 0.85f}}},
               {"Tape echo", {{DlyTicks, 144.f}, {DlyFeedback, 0.7f}, {DlyCutoff3, 3500.f}, {DlyModDepth, 0.35f}, {DlyModRate3, 0.6f}, {DlyDistThresh, -6.f}, {DlyWet, 0.75f}}},
               {"Diffused wash", {{DlyFeedback, 0.85f}, {DlyDiffusion, 0.8f}, {DlyDiffSpread, 0.85f}, {DlyCutoff3, 3000.f}, {DlyWet, 0.5f}}},
               {"Crushed echo", {{DlyBits, 6.f}, {DlyRate3, 6000.f}, {DlyDistType, 2.f}, {DlyDistThresh, -12.f}, {DlyFeedback, 0.75f}, {DlyWet, 0.75f}}}};
  // K-481 batch 12 (2026-12-15): more across the effect categories (target 24).
  p.presets.insert(p.presets.end(), {
      {"Eighth repeat", {{DlyTicks, 96.f}, {DlyFeedback, 0.45f}, {DlyWet, 0.45f}}},
      {"Sixteenth taps", {{DlyTicks, 48.f}, {DlyFeedback, 0.35f}, {DlyWet, 0.4f}}},
      {"Triplet bounce", {{DlyTicks, 64.f}, {DlyType3, 2.f}, {DlyFeedback, 0.5f}, {DlyWet, 0.45f}}},
      {"Half note echo", {{DlyTicks, 384.f}, {DlyFeedback, 0.45f}, {DlyWet, 0.33f}}},
      {"Dark quarter", {{DlyCutoff3, 2000.f}, {DlyFeedback, 0.55f}, {DlyWet, 0.5f}}},
      {"Vocal throw", {{DlyTicks, 144.f}, {DlyFeedback, 0.35f}, {DlyFilter3, 2.f}, {DlyCutoff3, 2500.f}, {DlyWet, 0.45f}}},
      {"Short double", {{DlySync, 0.f}, {DlyTimeMs, 35.f}, {DlyFeedback, 0.f}, {DlyType3, 0.f}, {DlyWet, 0.5f}}},
      {"Soft slap", {{DlySync, 0.f}, {DlyTimeMs, 140.f}, {DlyFeedback, 0.2f}, {DlyCutoff3, 5000.f}, {DlyWet, 0.35f}}},
      {"Snare echo", {{DlyTicks, 96.f}, {DlyFeedback, 0.3f}, {DlyFilter3, 1.f}, {DlyCutoff3, 800.f}, {DlyWet, 0.4f}}},
      {"Room taps", {{DlySync, 0.f}, {DlyTimeMs, 60.f}, {DlyFeedback, 0.4f}, {DlyDiffusion, 0.6f}, {DlyWet, 0.35f}}},
      {"Low tail", {{DlyCutoff3, 1200.f}, {DlyFeedback, 0.4f}, {DlyWet, 0.3f}}},
      {"Faint echo", {{DlyFeedback, 0.3f}, {DlyWet, 0.15f}}},
      {"Wide spread", {{DlyType3, 2.f}, {DlyTicks, 48.f}, {DlyFeedback, 0.2f}, {DlyWet, 0.25f}}},
      {"Warped tape", {{DlyModDepth, 0.8f}, {DlyModRate3, 0.4f}, {DlyFeedback, 0.6f}, {DlyWet, 0.6f}}},
      {"Bit echo", {{DlyBits, 4.f}, {DlyRate3, 3000.f}, {DlyFeedback, 0.5f}, {DlyWet, 0.5f}}},
      {"High pass rise", {{DlyFilter3, 1.f}, {DlyCutoff3, 2500.f}, {DlyFeedback, 0.75f}, {DlyWet, 0.5f}}},
      {"Ambient smear", {{DlyFeedback, 0.8f}, {DlyDiffusion, 1.f}, {DlyDiffSpread, 1.f}, {DlyCutoff3, 2500.f}, {DlyWet, 0.45f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo21(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.reverb", "Reverb", "Delay & reverb", PluginKind::Effect, {}, false, {}};
  p.params.resize(RvbCount);
  p.params[RvbPreDelay] = lin("Pre-delay", "ms", 0, 384, 0);
  p.params[RvbSize] = lin("Room size", "%", 0, 1, 0.5);
  p.params[RvbDecay] = lin("Decay (legacy)", "%", 0, 1, 0.6);
  p.params[RvbDamp] = lin("Damping (legacy)", "%", 0, 1, 0);
  p.params[RvbLowCut] = lg("Low cut", "Hz", 20, 3000, 75);
  p.params[RvbHighCut] = lg("High cut", "Hz", 500, 22100, 4000);
  p.params[RvbWidth] = lin("Width", "%", -1, 1, 1);
  p.params[RvbEarly] = lin("Early reflections", "%", 0, 1, 1);
  p.params[RvbDry] = lin("Dry", "%", 0, 1, 1);
  p.params[RvbWet] = lin("Wet", "%", 0, 1, 0.54);
  p.params[RvbDecayTime] = lg("Decay time", "s", 0.1, 20, 1.5);
  p.params[RvbDiffusion] = lin("Diffusion", "%", 0, 1, 1);
  p.params[RvbBassMult] = lg("Bass multiplier", "times", 0.2, 3, 1);
  p.params[RvbCrossover] = lg("Crossover", "Hz", 25, 2000, 500);
  p.params[RvbModDepth] = lin("Mod depth", "%", 0, 1, 0);
  p.params[RvbModRate] = lg("Mod speed", "Hz", 0.05, 5, 0.6);
  p.params[RvbInputMode] = ch("Input", {"Mid", "Mid + side"}, 0);
  p.params[RvbPreSync] = tog("Tempo pre-delay", 0);
  p.params[RvbColor] = lin("Color", "%", -1, 1, 0);
  p.params[RvbFreeze] = ch("Freeze", {"Off", "Freeze", "Sustain"}, 0);
  p.params[RvbDampHz] = lg("High damping", "Hz", 500, 22100, 4000);
  p.params[RvbModel] = ch("Model", {"Hall", "Plate", "Full"}, 0);
  p.params[RvbFLowCut] = lg("Low cut (full)", "Hz", 19, 3000, 75);
  // K-2: display units of the full model's integer knobs (values unchanged): x100 Hz
  // with the top as "Off", 1/384 s in ms, 1/10 s in seconds, levels and modulation
  // as a percentage of their unity / full position, separation as spread or merge.
  p.params[RvbFHighCut] = lin("High cut (full)", "hHz", 5, 221, 40);
  p.params[RvbFPredelay] = lin("Pre-delay (full)", "q384", 0, 384, 0);
  p.params[RvbFRoom] = lin("Room size (full)", "pct", 1, 100, 50);
  p.params[RvbFDiffusion] = lin("Diffusion (full)", "pct", 0, 100, 100);
  p.params[RvbFDecay] = lin("Decay (full)", "ds", 1, 200, 15);
  p.params[RvbFDamp] = lin("High damping (full)", "hHz", 5, 221, 40);
  p.params[RvbFBass] = lin("Bass multiplier (full)", "pct", 20, 300, 100);
  p.params[RvbFCross] = lg("Crossover (full)", "Hz", 25, 2000, 500);
  p.params[RvbFSep] = lin("Separation (full)", "sep64", -64, 64, 0);
  p.params[RvbFDry] = lin("Dry (full)", "k128", 0, 160, 128);
  p.params[RvbFEr] = lin("Early reflections (full)", "k128", 0, 160, 128);
  p.params[RvbFWet] = lin("Wet (full)", "k128", 0, 160, 128);
  p.params[RvbFModSpeed] = lin("Mod speed (full)", "k2048", 0, 2048, 684);
  p.params[RvbFModDepth] = lin("Mod depth (full)", "k2048", 0, 2048, 0);
  p.params[RvbFRev] = ch("Full model version", {"1", "2"}, 1);
  p.legacyDefaults.push_back({RvbFRev, 0.f});  // K-2: older states keep the version 1 sound
  p.editorWidth = 928;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  p.presets = {{"Room", {}}, {"Small room", {{RvbSize, 0.3f}, {RvbDecayTime, 0.7f}, {RvbEarly, 0.5f}}},
               {"Hall", {{RvbSize, 0.85f}, {RvbDecayTime, 4.5f}, {RvbPreDelay, 25.f}, {RvbWet, 0.3f}, {RvbModDepth, 0.3f}}},
               {"Plate", {{RvbSize, 0.55f}, {RvbDecayTime, 3.f}, {RvbDamp, 0.15f}, {RvbEarly, 0.05f}, {RvbHighCut, 14000.f}, {RvbDiffusion, 1.f}}},
               {"Huge ambience", {{RvbSize, 1.f}, {RvbDecayTime, 12.f}, {RvbPreDelay, 60.f}, {RvbWet, 0.45f}, {RvbDry, 0.7f}, {RvbModDepth, 0.5f}}},
               {"Dark chamber", {{RvbBassMult, 1.8f}, {RvbColor, -0.6f}, {RvbDecayTime, 2.f}, {RvbInputMode, 1.f}, {RvbWet, 0.3f}}}};
  // K-481 batch 12 (2026-12-15): more across the effect categories (target 24).
  p.presets.insert(p.presets.end(), {
      {"Air touch", {{RvbDecayTime, 0.8f}, {RvbHighCut, 12000.f}, {RvbWet, 0.15f}}},
      {"Short ambience", {{RvbSize, 0.2f}, {RvbDecayTime, 0.5f}, {RvbWet, 0.25f}}},
      {"Tight booth", {{RvbSize, 0.1f}, {RvbDecayTime, 0.3f}, {RvbWet, 0.3f}}},
      {"Snare plate", {{RvbModel, 1.f}, {RvbDecayTime, 1.2f}, {RvbLowCut, 200.f}, {RvbWet, 0.3f}}},
      {"Punchy room", {{RvbSize, 0.4f}, {RvbDecayTime, 0.4f}, {RvbEarly, 1.f}, {RvbWet, 0.35f}}},
      {"Singer plate", {{RvbModel, 1.f}, {RvbDecayTime, 1.8f}, {RvbPreDelay, 30.f}, {RvbLowCut, 150.f}, {RvbWet, 0.3f}}},
      {"Warm hall", {{RvbDecayTime, 2.5f}, {RvbColor, -0.3f}, {RvbPreDelay, 20.f}, {RvbWet, 0.3f}}},
      {"Sparkle plate", {{RvbModel, 1.f}, {RvbDecayTime, 1.5f}, {RvbColor, 0.5f}, {RvbHighCut, 12000.f}, {RvbWet, 0.25f}}},
      {"Clean low room", {{RvbSize, 0.3f}, {RvbLowCut, 250.f}, {RvbDecayTime, 0.8f}, {RvbWet, 0.2f}}},
      {"Glue room", {{RvbSize, 0.3f}, {RvbDecayTime, 0.6f}, {RvbWet, 0.12f}}},
      {"Wide space", {{RvbSize, 0.7f}, {RvbDecayTime, 1.2f}, {RvbWidth, 1.f}, {RvbWet, 0.15f}}},
      {"Long cave", {{RvbSize, 1.f}, {RvbDecayTime, 8.f}, {RvbWet, 0.35f}}},
      {"Modulated hall", {{RvbModDepth, 0.6f}, {RvbModRate, 1.f}, {RvbDecayTime, 3.f}, {RvbWet, 0.35f}}},
      {"Dark cave", {{RvbColor, -0.8f}, {RvbDecayTime, 5.f}, {RvbHighCut, 2000.f}, {RvbWet, 0.27f}}},
      {"Narrow plate", {{RvbModel, 1.f}, {RvbWidth, 0.3f}, {RvbDecayTime, 1.2f}, {RvbWet, 0.3f}}},
      {"Long pre hall", {{RvbPreDelay, 60.f}, {RvbDecayTime, 3.f}, {RvbWet, 0.28f}}},
      {"Mono centre", {{RvbWidth, 0.f}, {RvbDecayTime, 1.5f}, {RvbWet, 0.3f}}},
      {"Pre-delay slap", {{RvbPreDelay, 120.f}, {RvbDecayTime, 1.5f}, {RvbWet, 0.3f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo22(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.chorus", "Chorus", "Modulation", PluginKind::Effect, {}, false, {}};
  p.params.resize(ChoCount);
  p.params[ChoRate] = lin("LFO 1 rate", "Hz", 0, 8, 0.45);
  p.params[ChoDepth] = lin("Depth", "%", 0, 1, 0.5);
  p.params[ChoDelay] = lin("Delay", "ms", 0.05, 30, 15.03);
  p.params[ChoMix] = lin("Mix", "%", 0, 1, 0.5);
  p.params[ChoVoices] = ch("Voices", {"1", "2", "3"}, 0);
  p.params[ChoRate2] = lin("LFO 2 rate", "Hz", 0, 8, 1.25);
  p.params[ChoRate3] = lin("LFO 3 rate", "Hz", 0, 8, 2.45);
  p.params[ChoStereo] = lin("Stereo", "%", 0, 1, 1.0 / 3.0);
  p.params[ChoShape] = lin("LFO shape", "%", 0, 1, 0);
  p.params[ChoCrossMode] = ch("Cross type", {"Off", "Process highs", "Process lows"}, 1);
  p.params[ChoCrossFreq] = lg("Cross cutoff", "Hz", 8, 20000, 320.2);
  p.params[ChoWetOnly] = tog("Wet only", 0);
  p.params[ChoFeedback] = lin("Feedback", "%", -0.9, 0.9, 0);
  {
    std::vector<std::string> waves = {"Sine", "Sine cubed", "Multi-sine", "Multi-sine cubed"};
    p.params[ChoWave1] = ch("LFO 1 wave", waves, 0);
    p.params[ChoWave2] = ch("LFO 2 wave", waves, 0);
    p.params[ChoWave3] = ch("LFO 3 wave", waves, 0);
  }
  p.params[ChoDepthMs] = lin("Sweep depth", "ms", 0, 5, 2.25);
  p.params[ChoClassic] = tog("Reference engine", 1);
  p.editorWidth = 780;
  p.presets = {{"Classic", {}},
               {"Subtle widen", {{ChoDepthMs, 0.8f}, {ChoStereo, 0.7f}, {ChoDelay, 9.f}}},
               {"Deep", {{ChoRate, 0.2f}, {ChoRate2, 0.35f}, {ChoRate3, 0.6f}, {ChoDepthMs, 4.6f}, {ChoDelay, 18.f}}},
               {"Lush ensemble", {{ChoWave1, 2.f}, {ChoWave2, 1.f}, {ChoWave3, 3.f}, {ChoStereo, 0.9f}, {ChoDepthMs, 3.f}}},
               {"Tight bass", {{ChoCrossMode, 1.f}, {ChoCrossFreq, 250.f}, {ChoDepthMs, 1.5f}}},
               {"Morph engine", {{ChoClassic, 0.f}, {ChoDelay, 12.f}, {ChoRate, 0.6f}, {ChoRate2, 1.f}, {ChoRate3, 1.6f}, {ChoCrossMode, 0.f}}},
               // K-481 batch 22 (2026-12-16): more by use (target 20).
               {"Short sweep", {{ChoDepthMs, 0.5f}}},
               {"Multi-sine", {{ChoWave1, 2.f}, {ChoWave2, 2.f}, {ChoWave3, 2.f}}},
               {"Fast shimmer", {{ChoRate, 3.f}, {ChoDepthMs, 1.f}}},
               {"Slow wide", {{ChoRate, 0.15f}, {ChoStereo, 1.f}, {ChoDepthMs, 3.f}}},
               {"Fast rates", {{ChoRate, 1.2f}, {ChoRate2, 2.2f}, {ChoRate3, 3.5f}}},
               {"Narrow stereo", {{ChoStereo, 0.1f}}},
               {"Wide sweep", {{ChoDepthMs, 3.5f}, {ChoStereo, 0.9f}}},
               {"Short delay", {{ChoDelay, 5.f}}},
               {"Long delay", {{ChoDelay, 25.f}}},
               {"Process lows", {{ChoCrossMode, 2.f}, {ChoCrossFreq, 800.f}}},
               {"Full range", {{ChoCrossMode, 0.f}}},
               {"Slow rates", {{ChoRate, 0.2f}, {ChoRate2, 0.33f}, {ChoRate3, 0.5f}}},
               {"Mono chorus", {{ChoStereo, 0.f}}},
               {"Cubed waves", {{ChoWave1, 1.f}, {ChoWave2, 1.f}, {ChoWave3, 1.f}}}};
  v.push_back(p);
}

GL_NOINLINE void addInfo23(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.flanger", "Flanger", "Modulation", PluginKind::Effect, {}, false, {}};
  p.params.resize(FlgCount);
  p.params[FlgDelay] = lin("Delay", "ms", 0.1, 10, 1.5);
  p.params[FlgDepth] = lin("Depth", "%", 0, 1, 0.6);
  p.params[FlgRate] = lg("Rate", "Hz", 0.02, 5, 0.2);
  p.params[FlgFeedback] = lin("Feedback", "%", -0.95, 0.95, 0.5);
  p.params[FlgMix] = lin("Mix", "%", 0, 1, 0.5);
  p.params[FlgPhase] = lin("Stereo phase", "deg", 0, 360, 90);
  p.params[FlgDamp] = lg("Damp", "Hz", 500, 20000, 20000);
  p.params[FlgShape] = lin("LFO shape", "%", 0, 1, 0);
  p.params[FlgInvertWet] = tog("Invert wet", 0);
  p.params[FlgCross] = lin("Cross", "%", 0, 1, 0);
  p.params[FlgModel] = ch("Engine", {"Legacy", "Reference"}, 1);
  p.params[FlgDelayN] = lin("Delay", "%", 0, 1, 0);
  p.params[FlgDepthN] = lin("Depth", "%", 0, 1, 0.4);
  p.params[FlgRateN] = lin("Rate", "%", 0, 1, 0.4);
  p.params[FlgDampN] = lin("Damp", "%", 0, 1, 0);
  p.params[FlgFeedN] = lin("Feed", "%", 0, 1, 0.23);
  p.params[FlgInvFb] = tog("Invert feedback", 1);
  p.params[FlgDryN] = lin("Dry", "%", 0, 1, 0.7);
  p.params[FlgWetN] = lin("Wet", "%", 0, 1, 0.6);
  p.params[FlgCrossN] = lin("Cross", "%", 0, 1, 0.5);
  p.legacyModelParam = FlgModel;
  p.editorWidth = 800;
  p.presets = {{"Jet", {{FlgPhase, 118.f}, {FlgInvertWet, 1.f}}},
               {"Metallic", {{FlgFeedN, 0.85f}, {FlgDelayN, 0.1f}, {FlgDepthN, 0.25f}, {FlgPhase, 118.f}, {FlgWetN, 0.3f}}},
               {"Slow sweep", {{FlgRateN, 0.15f}, {FlgDepthN, 0.6f}, {FlgFeedN, 0.6f}, {FlgPhase, 90.f}}},
               {"Swirl", {{FlgCrossN, 0.7f}, {FlgPhase, 180.f}, {FlgShape, 1.f}, {FlgWetN, 0.35f}}},
               {"Legacy jet", {{FlgModel, 0.f}, {FlgFeedback, 0.7f}, {FlgDelay, 0.5f}}},
               // K-481 batch 22 (2026-12-16): more by use (target 20).
               {"Gentle flange", {{FlgWetN, 0.3f}}},
               {"Fast flange", {{FlgRateN, 0.7f}}},
               {"Slow deep", {{FlgRateN, 0.1f}, {FlgDepthN, 0.9f}}},
               {"High feedback", {{FlgFeedN, 0.8f}, {FlgDryN, 0.55f}, {FlgWetN, 0.33f}}},
               {"Positive feedback", {{FlgInvFb, 0.f}, {FlgFeedN, 0.4f}, {FlgDryN, 0.55f}, {FlgWetN, 0.28f}}},
               {"Long delay", {{FlgDelayN, 0.5f}}},
               {"Dark flange", {{FlgDampN, 0.6f}}},
               {"Narrow", {{FlgPhase, 0.f}, {FlgWetN, 0.35f}}},
               {"Wide", {{FlgPhase, 180.f}}},
               {"Triangle sweep", {{FlgShape, 1.f}}},
               {"Wet heavy", {{FlgWetN, 0.8f}, {FlgDryN, 0.4f}}},
               {"Cross swirl", {{FlgCrossN, 0.9f}, {FlgDryN, 0.55f}, {FlgWetN, 0.45f}}},
               {"Tight jet", {{FlgDelayN, 0.f}, {FlgFeedN, 0.7f}, {FlgRateN, 0.25f}, {FlgDryN, 0.55f}, {FlgWetN, 0.45f}}},
               {"Soft movement", {{FlgDepthN, 0.2f}, {FlgFeedN, 0.1f}, {FlgDelayN, 0.3f}}},
               {"Fast metal", {{FlgFeedN, 0.75f}, {FlgRateN, 0.6f}, {FlgDryN, 0.55f}, {FlgWetN, 0.2f}}}};
  // K-2: new instances start at the reference plugin's defaults.
  setReferenceDefaults(p, {{FlgPhase, 118}, {FlgInvertWet, 1}});
  v.push_back(p);
}

GL_NOINLINE void addInfo24(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.phaser", "Phaser", "Modulation", PluginKind::Effect, {}, false, {}};
  p.params.resize(PhsCount);
  p.params[PhsStages] = ch("Stages", {"2", "4", "6", "8", "10", "12", "16", "20", "24"}, 2);
  p.params[PhsRate] = lg("Rate", "Hz", 0.02, 8, 0.4);
  p.params[PhsDepth] = lin("Depth", "%", 0, 1, 0.7);
  p.params[PhsCenter] = lg("Centre", "Hz", 100, 5000, 800);
  p.params[PhsFeedback] = lin("Feedback", "%", -0.9, 0.9, 0.4);
  p.params[PhsMix] = lin("Mix", "%", 0, 1, 0.5);
  p.params[PhsRangeMode] = ch("Sweep range", {"Centre + depth", "Min / max"}, 0);
  p.params[PhsMinFreq] = lg("Min freq", "Hz", 20, 20000, 200);
  p.params[PhsMaxFreq] = lg("Max freq", "Hz", 20, 20000, 3000);
  p.params[PhsStereo] = lin("Stereo phase", "deg", 0, 180, 90);
  p.params[PhsOutGain] = lin("Output", "dB", -24, 6, 0);
  p.params[PhsShape] = ch("LFO shape", {"Sine", "Triangle"}, 0);
  p.params[PhsManual] = tog("Manual (no LFO)", 0);
  p.params[PhsModel] = ch("Engine", {"Legacy", "Reference"}, 1);
  p.params[PhsSweepN] = lin("Sweep frequency", "%", 0, 1, 0.5);
  p.params[PhsRangeLarge] = ch("Frequency range", {"Small", "Large"}, 0);
  p.params[PhsDepthMin] = lin("Min depth", "%", 0, 1, 0.1);
  p.params[PhsDepthMax] = lin("Max depth", "%", 0, 1, 0.8);
  p.params[PhsStereoN] = lin("Stereo", "%", 0, 1, 0.5);
  p.params[PhsStagesN] = lin("Stages", "", 3, 23, 8);
  p.params[PhsFeedbackN] = lin("Feedback", "%", 0, 1, 0.4);
  p.params[PhsDryN] = lin("Dry", "%", 0, 1, 0.5);
  p.params[PhsGainN] = lin("Output gain", "%", 0, 1, 0.8);
  p.legacyModelParam = PhsModel;
  p.editorWidth = 800;
  p.presets = {{"Classic", {{PhsGainN, 0.55f}}},
               {"Slow sweep", {{PhsSweepN, 0.2f}, {PhsStagesN, 5.f}, {PhsGainN, 0.55f}}},
               {"Resonant", {{PhsFeedbackN, 0.8f}, {PhsStagesN, 12.f}, {PhsDryN, 0.3f}, {PhsGainN, 0.55f}}},
               {"Wide stereo", {{PhsStereoN, 1.f}, {PhsStagesN, 23.f}, {PhsDepthMin, 0.45f}, {PhsDepthMax, 0.9f}}},
               {"Legacy sweep", {{PhsModel, 0.f}, {PhsRate, 0.3f}}},
               // K-481 batch 22 (2026-12-16): more by use (target 20).
               {"Gentle", {{PhsGainN, 0.55f}, {PhsDryN, 0.7f}}},
               {"Fast", {{PhsSweepN, 0.8f}, {PhsGainN, 0.55f}}},
               {"Four stages", {{PhsStagesN, 4.f}, {PhsGainN, 0.55f}}},
               {"Twenty stages", {{PhsStagesN, 20.f}, {PhsGainN, 0.55f}}},
               {"High feedback", {{PhsFeedbackN, 0.7f}, {PhsGainN, 0.5f}}},
               {"Large range", {{PhsRangeLarge, 1.f}, {PhsGainN, 0.55f}}},
               {"Narrow depth", {{PhsDepthMin, 0.4f}, {PhsDepthMax, 0.6f}, {PhsGainN, 0.55f}}},
               {"Full sweep", {{PhsDepthMin, 0.f}, {PhsDepthMax, 1.f}, {PhsGainN, 0.55f}}},
               {"Mono", {{PhsStereoN, 0.f}, {PhsGainN, 0.55f}}},
               {"Wet heavy", {{PhsDryN, 0.2f}, {PhsGainN, 0.55f}}},
               {"Slow resonant", {{PhsSweepN, 0.1f}, {PhsFeedbackN, 0.75f}, {PhsStagesN, 10.f}, {PhsGainN, 0.7f}}},
               {"Twelve stages", {{PhsStagesN, 12.f}, {PhsGainN, 0.55f}}},
               {"Bright", {{PhsRangeLarge, 1.f}, {PhsDepthMin, 0.5f}, {PhsDepthMax, 1.f}, {PhsGainN, 0.55f}}},
               {"Dark", {{PhsDepthMin, 0.f}, {PhsDepthMax, 0.4f}, {PhsGainN, 0.55f}}},
               {"Swirl", {{PhsStereoN, 1.f}, {PhsSweepN, 0.6f}, {PhsGainN, 0.55f}}}};
  v.push_back(p);
}

GL_NOINLINE void addInfo25(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.dist", "Distortion", "Distortion", PluginKind::Effect, {}, false, {}};
  p.params.resize(DstCount);
  p.params[DstMode] = ch("Mode", {"Soft", "Hard", "Fold", "Tube", "Fast A", "Fast B", "Overdrive", "Rectify"}, 0);
  p.params[DstDrive] = lin("Drive", "dB", 0, 40, 12);
  p.params[DstTone] = lg("Tone", "Hz", 500, 20000, 8000);
  p.params[DstMix] = lin("Mix", "%", 0, 1, 1);
  p.params[DstOutput] = lin("Output", "dB", -24, 6, -6);
  p.params[DstPreBand] = lg("Pre band", "Hz", 100, 8000, 1000);
  p.params[DstPreAmount] = lin("Pre band amount", "dB", 0, 18, 0);
  p.params[DstColor] = lin("Color", "%", -1, 1, 0);
  p.params[DstOversample] = ch("Oversampling", {"1x", "2x", "4x", "8x"}, 0);
  p.params[DstDcRemove] = tog("Remove DC", 0);
  p.params[DstThreshold] = lin("Threshold", "dB", -30, 0, 0);
  p.params[DstExtreme] = tog("x100 drive", 0);
  p.params[DstSoftOut] = tog("Soft clip output", 0);
  p.editorWidth = 700;
  p.presets = {{"Warm", {{DstDrive, 6.f}, {DstMode, 3.f}, {DstOutput, -3.f}}}, {"Crunch", {{DstOutput, -9.5f}}},
               {"Fuzz", {{DstMode, 1.f}, {DstDrive, 30.f}, {DstTone, 4000.f}, {DstOutput, -17.5f}}},
               {"Wavefold", {{DstMode, 2.f}, {DstDrive, 18.f}, {DstOutput, -13.5f}}}};
  // K-481 batch 13 (2026-12-15): more across the effect categories (target 20).
  p.presets.insert(p.presets.end(), {
      {"Tube warmth", {{DstMode, 3.f}, {DstDrive, 4.f}, {DstMix, 0.6f}, {DstOutput, -1.64f}, {DstDcRemove, 1.f}}},
      {"Soft edge", {{DstMode, 0.f}, {DstDrive, 6.f}, {DstMix, 0.5f}, {DstOutput, -2.81f}}},
      {"Kit smash", {{DstMode, 1.f}, {DstDrive, 20.f}, {DstMix, 0.5f}, {DstTone, 6000.f}, {DstOutput, -10.97f}}},
      {"Snare bite", {{DstMode, 6.f}, {DstDrive, 14.f}, {DstPreBand, 2500.f}, {DstPreAmount, 6.f}, {DstOutput, -9.67f}, {DstDcRemove, 1.f}}},
      {"Bass drive", {{DstMode, 6.f}, {DstDrive, 12.f}, {DstTone, 3000.f}, {DstMix, 0.7f}, {DstDcRemove, 1.f}, {DstOutput, -6.31f}}},
      {"Parallel bass fuzz", {{DstMode, 1.f}, {DstDrive, 24.f}, {DstPreBand, 800.f}, {DstPreAmount, 6.f}, {DstMix, 0.4f}, {DstOutput, -10.1f}}},
      {"Vocal grit", {{DstMode, 3.f}, {DstDrive, 10.f}, {DstTone, 6000.f}, {DstMix, 0.4f}, {DstOutput, -3.53f}}},
      {"Megaphone", {{DstMode, 1.f}, {DstDrive, 18.f}, {DstPreBand, 1500.f}, {DstPreAmount, 12.f}, {DstTone, 3000.f}, {DstOutput, -14.11f}, {DstDcRemove, 1.f}}},
      {"Bus heat", {{DstMode, 3.f}, {DstDrive, 3.f}, {DstSoftOut, 1.f}, {DstOutput, -1.34f}, {DstDcRemove, 1.f}}},
      {"Glue crunch", {{DstMode, 0.f}, {DstDrive, 5.f}, {DstMix, 0.3f}, {DstOutput, 1.99f}}},
      {"Full rectify", {{DstMode, 7.f}, {DstDrive, 15.f}, {DstDcRemove, 1.f}, {DstMix, 0.4f}, {DstOutput, -4.42f}}},
      {"Fast fuzz", {{DstMode, 4.f}, {DstDrive, 25.f}, {DstOutput, -15.67f}}},
      {"Grit storm", {{DstMode, 5.f}, {DstDrive, 30.f}, {DstTone, 5000.f}, {DstOutput, -14.49f}}},
      {"Deep fold", {{DstMode, 2.f}, {DstDrive, 28.f}, {DstColor, 0.5f}, {DstOutput, -15.62f}}},
      {"Gated threshold", {{DstMode, 1.f}, {DstDrive, 15.f}, {DstThreshold, -20.f}, {DstOutput, 1.14f}}},
      {"Dark colour", {{DstMode, 0.f}, {DstDrive, 15.f}, {DstColor, -0.8f}, {DstOutput, -11.6f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo26(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.bitcrush", "Bitcrusher", "Distortion", PluginKind::Effect, {}, false, {}};
  p.params.resize(BcCount);
  // J-98: logarithmic knob law: quantisation noise falls 6 dB per bit, so on
  // music at -18..-12 dBFS 1..8 bits crunch, 8..12 hiss and above ~12 is clean.
  // The log law gives 1..8 bits 65 % of the travel and 1..12 78 % (it was 30 %
  // and 48 %). Stored values are bits; schema v7 moves old normalized automation.
  p.params[BcBits] = lg("Bits", "bits", 1, 24, 8);
  // J-104: Rate is the main control (hold rate in Hz, log knob, the top of the travel
  // is "Off"); it replaced "Downsample" (a host-rate divider). 11 kHz by default: the
  // classic crunch with the bit depth still audible on top of it.
  p.params[BcRate] = lg("Rate", "rate", kBcRateMin, kBcRateOff, 11025);
  p.params[BcMix] = lin("Mix", "%", 0, 1, 1);
  p.params[BcFilterOn] = tog("Filter", 0);
  p.params[BcFilterType] = ch("Filter type", {"Low pass", "High pass", "Band pass", "Notch"}, 0);
  p.params[BcFilterFreq] = lg("Filter freq", "Hz", 20, 20000, 2000);
  p.params[BcFilterReso] = lin("Filter reso", "%", 0, 1, 0.3);
  p.params[BcFilterPos] = ch("Filter position", {"Before", "After"}, 1);
  p.params[BcOutput] = lin("Output", "dB", -24, 12, 0);
  p.params[BcPunch] = lin("Punch", "%", 0, 1, 0);
  p.params[BcPreserve] = lg("Preserve", "s", 0.001, 1, 0.001);
  p.params[BcImpact] = lg("Impact", "s", 0.001, 1, 0.01);
  p.params[BcSquarize] = lin("Squarize", "%", 0, 1, 0);
  p.params[BcAntiAlias] = lin("Anti-alias", "%", 0, 1, 0);
  p.params[BcSmooth] = lin("Smoothing", "%", 0, 1, 0);
  p.params[BcDither] = lin("Dither", "%", 0, 1, 0);
  p.editorWidth = 800;
  // J-104: "8-bit" and "Lo-fi" keep their sound at 44.1 kHz (/4 = 11 025 Hz, /2 = 22 050 Hz).
  p.presets = {{"8-bit", {{BcRate, 11025.f}}},
               {"Lo-fi", {{BcBits, 12.f}, {BcRate, 22050.f}}},
               {"Destroyed", {{BcBits, 3.f}, {BcRate, 2205.f}}},
               {"Handheld 4-bit", {{BcBits, 4.f}, {BcRate, 5500.f}, {BcSquarize, 0.35f}, {BcOutput, -5.f}}},
               {"Telephone", {{BcBits, 7.f}, {BcRate, 8000.f}, {BcAntiAlias, 1.f}, {BcSmooth, 1.f}, {BcFilterOn, 1.f}, {BcFilterType, 1.f},
                              {BcFilterFreq, 300.f}, {BcFilterReso, 0.1f}, {BcFilterPos, 1.f}, {BcOutput, 7.5f}}},
               {"Sampler 12-bit", {{BcBits, 12.f}, {BcRate, 26040.f}, {BcAntiAlias, 0.85f}, {BcSmooth, 0.75f}, {BcDither, 0.5f}}},
               {"Crushed sweep", {{BcBits, 6.f}, {BcRate, 1800.f}, {BcSmooth, 0.3f}, {BcMix, 0.85f}}}};
  // K-481 batch 13 (2026-12-15): more across the effect categories (target 20).
  p.presets.insert(p.presets.end(), {
      {"Light grit", {{BcBits, 14.f}, {BcRate, 30000.f}, {BcMix, 0.6f}, {BcOutput, 0.26f}}},
      {"Soft crunch", {{BcBits, 10.f}, {BcRate, 22050.f}, {BcMix, 0.5f}, {BcOutput, 0.26f}}},
      {"Drum crush", {{BcBits, 6.f}, {BcRate, 11025.f}, {BcMix, 0.7f}, {BcOutput, 0.27f}}},
      {"Snappy bits", {{BcBits, 9.f}, {BcRate, 18000.f}, {BcImpact, 0.05f}, {BcMix, 0.8f}, {BcOutput, 0.23f}}},
      {"Bass grit", {{BcBits, 7.f}, {BcRate, 16000.f}, {BcMix, 0.6f}, {BcFilterOn, 1.f}, {BcFilterType, 0.f}, {BcFilterFreq, 3000.f}, {BcFilterPos, 1.f}, {BcOutput, 0.45f}}},
      {"Radio voice", {{BcBits, 9.f}, {BcRate, 12000.f}, {BcMix, 0.5f}, {BcFilterOn, 1.f}, {BcFilterType, 2.f}, {BcFilterFreq, 1500.f}, {BcFilterReso, 0.3f}, {BcOutput, 5.48f}}},
      {"Tape dust", {{BcBits, 12.f}, {BcRate, kBcRateOff}, {BcDither, 0.6f}, {BcMix, 0.4f}, {BcOutput, 2.46f}}},
      {"Square crush", {{BcBits, 5.f}, {BcRate, 4000.f}, {BcSquarize, 1.f}, {BcOutput, -17.4f}}},
      {"Low rate drone", {{BcBits, 10.f}, {BcRate, 800.f}, {BcOutput, 2.67f}}},
      {"Notch crush", {{BcBits, 6.f}, {BcRate, 9000.f}, {BcFilterOn, 1.f}, {BcFilterType, 3.f}, {BcFilterFreq, 1200.f}, {BcFilterReso, 0.6f}, {BcOutput, 2.81f}}},
      {"Smooth aliasing", {{BcBits, 8.f}, {BcRate, 3000.f}, {BcSmooth, 1.f}, {BcAntiAlias, 1.f}, {BcOutput, 3.11f}}},
      {"Preserve hits", {{BcBits, 4.f}, {BcRate, 6000.f}, {BcPreserve, 0.2f}, {BcOutput, -0.52f}}},
      {"Half mix crunch", {{BcBits, 8.f}, {BcRate, 11025.f}, {BcMix, 0.5f}, {BcOutput, 0.3f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo27(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.clipper", "Clipper", "Dynamics", PluginKind::Effect, {}, false, {}};
  p.params.resize(ClpCount);
  p.params[ClpThreshold] = lin("Threshold", "dB", -42.2, 0, -2.144);
  p.params[ClpPostGain] = lin("Post gain", "dB", -60, 12, 0);
  p.params[ClpCeilingMode] = ch("Ceiling", {"At threshold", "At 0 dBFS"}, 1);
  p.params[ClpOversample] = ch("Oversampling", {"Off", "2x", "4x"}, 0);
  p.params[ClpInput] = lin("Input gain", "dB", 0, 24, 0);
  p.params[ClpMix] = lin("Mix", "%", 0, 1, 1);
  p.presets = {{"Gentle", {}}, {"Loud master", {{ClpInput, 4.f}, {ClpThreshold, -3.f}, {ClpCeilingMode, 1.f}, {ClpOversample, 2.f}}},
               {"Drum smash", {{ClpInput, 9.f}, {ClpThreshold, -9.f}, {ClpPostGain, -5.5f}, {ClpOversample, 1.f}, {ClpCeilingMode, 0.f}}}};
  p.editorWidth = 800;  // K-401 Batch 7 Option A: Dusk Grid Transfer Curve & Peak-Clipping Waveform Lab
  // K-481 batch 14 (2026-12-15): more across the effect categories (target 16).
  p.presets.insert(p.presets.end(), {
      {"Peak shave", {{ClpThreshold, -1.f}, {ClpCeilingMode, 0.f}, {ClpPostGain, 0.f}}},
      {"Low headroom", {{ClpThreshold, -2.f}, {ClpCeilingMode, 0.f}, {ClpMix, 0.7f}, {ClpPostGain, 0.f}}},
      {"Snare clip", {{ClpInput, 6.f}, {ClpThreshold, -6.f}, {ClpOversample, 1.f}, {ClpPostGain, -5.6f}}},
      {"Kick clip", {{ClpInput, 4.f}, {ClpThreshold, -4.f}, {ClpOversample, 2.f}, {ClpPostGain, -3.88f}}},
      {"Parallel smash", {{ClpInput, 12.f}, {ClpThreshold, -12.f}, {ClpMix, 0.4f}, {ClpPostGain, -5.33f}}},
      {"Bottom clip", {{ClpInput, 3.f}, {ClpThreshold, -3.f}, {ClpOversample, 1.f}, {ClpPostGain, -2.92f}}},
      {"Vocal peaks", {{ClpThreshold, -4.f}, {ClpMix, 0.6f}, {ClpPostGain, 0.f}}},
      {"Master clip", {{ClpInput, 2.f}, {ClpThreshold, -2.f}, {ClpOversample, 2.f}, {ClpPostGain, 0.f}}},
      {"Mix clip", {{ClpInput, 3.f}, {ClpThreshold, -3.f}, {ClpOversample, 2.f}, {ClpPostGain, 0.f}}},
      {"Hard square", {{ClpInput, 20.f}, {ClpThreshold, -20.f}, {ClpPostGain, -13.1f}}},
      {"Crushed clip", {{ClpInput, 24.f}, {ClpThreshold, -30.f}, {ClpPostGain, -14.62f}}},
      {"Threshold ceiling", {{ClpInput, 6.f}, {ClpThreshold, -6.f}, {ClpCeilingMode, 0.f}, {ClpPostGain, -4.79f}}},
      {"Raw clip", {{ClpInput, 6.f}, {ClpThreshold, -6.f}, {ClpOversample, 0.f}, {ClpPostGain, -5.67f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo28(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.stereo", "Stereo Width", "Misc", PluginKind::Effect, {}, false, {}};
  p.params.resize(StCount);
  p.params[StWidth] = lin("Width", "%", 0, 2, 1);
  p.params[StMid] = lin("Mid level", "dB", -24, 12, 0);
  p.params[StSide] = lin("Side level", "dB", -24, 12, 0);
  p.params[StHaas] = lin("Haas delay", "ms", -30, 30, 0);
  p.params[StPan] = lin("Pan", "pan", -1, 1, 0);
  p.params[StLL] = lin("L to L", "%", -2, 2, 1);
  p.params[StRR] = lin("R to R", "%", -2, 2, 1);
  p.params[StRL] = lin("R to L", "%", -2, 2, 0);
  p.params[StLR] = lin("L to R", "%", -2, 2, 0);
  p.params[StInvert] = ch("Invert", {"None", "Left", "Right", "Both"}, 0);
  p.params[StDephase] = lin("Dephase", "%", -1, 1, 0);
  p.params[StFxPos] = ch("Delay position", {"Before matrix", "After matrix"}, 1);
  p.params[StMonoBelow] = lg("Mono below", "Hz", 10, 1000, 10);
  p.params[StVolume] = lin("Volume", "dB", -24, 6, 0);
  p.params[StSep] = lin("Separation", "%", -1, 1, 0);
  p.params[StVolK] = lin("Volume", "%", 0, 1.25, 1);
  p.params[StPhaseK] = lin("Phase offset", "%", -1, 1, 0);
  p.params[StClassic] = tog("Reference engine", 1);
  p.editorWidth = 840;  // K-401 Batch 7 Option A: Dusk Grid Goniometer, Correlation & M/S Matrix Lab
  p.presets = {{"Neutral", {}}, {"Wide", {{StSep, -0.8f}}}, {"Narrow", {{StSep, 0.9f}}}, {"Haas widen", {{StPhaseK, 0.3f}}},
               {"Swap sides", {{StClassic, 0.f}, {StLL, 0.f}, {StRR, 0.f}, {StRL, 1.f}, {StLR, 1.f}}},
               {"Tight low end", {{StClassic, 0.f}, {StWidth, 1.3f}, {StMonoBelow, 150.f}}},
               {"Slight wide", {{StSep, -0.3f}}},
               {"Slight narrow", {{StSep, 0.4f}}},
               {"Mono", {{StSep, 1.f}}},
               {"Wide, mono lows", {{StClassic, 0.f}, {StWidth, 1.5f}, {StMonoBelow, 120.f}}}};
  v.push_back(p);
}

GL_NOINLINE void addInfo29(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.transient", "Transient Shaper", "Dynamics", PluginKind::Effect, {}, false, {}};
  p.params.resize(TrCount);
  // κ2: reference ranges — attack / release -100..+100 %, gain ±9 dB, split 5 Hz-1 kHz (x² law)
  p.params[TrAttack] = lin("Attack", "%", -1, 1, 0);
  p.params[TrSustain] = lin("Release", "%", -1, 1, 0);
  p.params[TrOutput] = lin("Gain", "dB", -18, 18, 0);
  p.params[TrAttackSpeed] = ch("Attack shape", {"Sharp", "Medium", "Slow"}, 1);
  p.params[TrReleaseSpeed] = ch("Release shape", {"Sharp", "Medium", "Slow"}, 1);
  p.params[TrSplit] = lg("Split frequency", "Hz", 5, 20000, 253.75);
  p.params[TrBalance] = lin("Split balance", "%", -1, 1, 0);
  p.params[TrDrive] = lin("Drive", "%", 0, 1, 0);
  p.params[TrMix] = lin("Mix", "%", 0, 1, 1);
  p.params[TrEnabled] = tog("Effect", 1);
  p.editorWidth = 800;
  p.presets = {{"Neutral", {}}, {"More snap", {{TrAttack, 0.6f}}}, {"Tighten", {{TrSustain, -0.6f}}}, {"Soften", {{TrAttack, -0.6f}, {TrSustain, 0.3f}}},
               {"Punchy highs", {{TrAttack, 0.8f}, {TrAttackSpeed, 0.f}, {TrSplit, 400.f}, {TrBalance, 0.5f}}}};
  // K-481 batch 14 (2026-12-15): more across the effect categories (target 16).
  p.presets.insert(p.presets.end(), {
      {"Touch snap", {{TrAttack, 0.25f}, {TrOutput, 0.f}}},
      {"Touch smooth", {{TrAttack, -0.25f}, {TrOutput, 0.f}}},
      {"Drum punch", {{TrAttack, 0.8f}, {TrAttackSpeed, 0.f}, {TrOutput, 0.f}}},
      {"Room cut", {{TrSustain, -0.8f}, {TrOutput, 0.f}}},
      {"Kick click", {{TrAttack, 0.6f}, {TrBalance, -0.5f}, {TrOutput, 0.f}}},
      {"Bass tighten", {{TrSustain, -0.4f}, {TrBalance, -0.5f}, {TrOutput, 0.f}}},
      {"Vocal soften", {{TrAttack, -0.4f}, {TrMix, 0.7f}, {TrOutput, 0.f}}},
      {"Bus snap", {{TrAttack, 0.3f}, {TrMix, 0.5f}, {TrOutput, 0.f}}},
      {"Long tails", {{TrSustain, 0.9f}, {TrOutput, 0.f}}},
      {"Driven snap", {{TrAttack, 0.7f}, {TrDrive, 0.6f}, {TrOutput, 0.f}}},
      {"Slow shapes", {{TrAttackSpeed, 2.f}, {TrReleaseSpeed, 2.f}, {TrAttack, 0.5f}, {TrSustain, -0.5f}, {TrOutput, 0.f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo30(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.multiband", "Multiband Compressor", "Dynamics", PluginKind::Effect, {}, false, {}};
  p.params.resize(MbCount);
  // κ2: reference engine — band edges 20 Hz-20 kHz (defaults 300 Hz / 9.23 kHz),
  // threshold -60..0 dB, ratio 1..inf (>= 1000 = inf), band gain up to +16.9 dB,
  // attack 0.1-100 ms, release 10-1000 ms, knee hardness 0..1.
  p.params[MbLowXover] = lg("Low band edge", "Hz", 20, 20000, 300.3);
  p.params[MbHighXover] = lg("High band edge", "Hz", 20, 20000, 9236.7);
  const char* bn[3] = {"Low", "Mid", "High"};
  for (int b = 0; b < 3; ++b) {
    std::string n = bn[b];
    p.params[MbLowThresh + b * 3] = lin((n + " threshold").c_str(), "dB", -60, 0, b == 1 ? -15.25 : -18);
    p.params[MbLowRatio + b * 3] = lg((n + " ratio").c_str(), "x", 1, 1000, 2);
    p.params[MbLowGain + b * 3] = lin((n + " gain").c_str(), "dB", -24, 16.9, 0);
    p.params[MbLowTime + b] = lg((n + " speed (legacy)").c_str(), "times", 0.25, 4, 1);
    p.params[MbLowKnee + b] = lin((n + " knee (legacy)").c_str(), "dB", 0, 24, 6);
    p.params[MbLowState + b] = ch((n + " state").c_str(), {"Compress", "Bypass", "Mute"}, 0);
    p.params[MbLowAtk + b] = lg((n + " attack").c_str(), "s", 0.0001, 0.1, 0.01);
    p.params[MbLowRel + b] = lg((n + " release").c_str(), "s", 0.01, 1, 0.1);
    p.params[MbLowHard + b] = lin((n + " knee").c_str(), "%", 0, 1, 0.8);
  }
  p.params[MbAttack] = lg("Attack (legacy)", "s", 0.0005, 0.2, 0.01);
  p.params[MbRelease] = lg("Release (legacy)", "s", 0.01, 2, 0.15);
  p.params[MbLimiter] = tog("Output limiter", 0);
  p.params[MbOutput] = lin("Output", "dB", -24, 9.54, 0);
  p.params[MbMidLowEdge] = lg("Mid band low edge", "Hz", 20, 20000, 300.3);
  p.params[MbMidHighEdge] = lg("Mid band high edge", "Hz", 20, 20000, 9236.7);
  p.params[MbEdgeMode] = ch("Mid band edges", {"Linked", "Independent"}, 0);
  p.params[MbFilterType] = ch("Band filters", {"Butterworth 24 dB", "Linear phase", "Linkwitz-Riley"}, 0);
  p.editorWidth = 980;
  p.presets = {{"Master glue", {}}, {"Loudness", {{MbLowThresh, -24.f}, {MbMidThresh, -22.f}, {MbHighThresh, -20.f}, {MbLowGain, 4.f}, {MbMidGain, 4.f}, {MbHighGain, 5.f}}},
               {"De-ess highs", {{MbHighXover, 5000.f}, {MbHighThresh, -30.f}, {MbHighRatio, 8.f}, {MbLowThresh, 0.f}, {MbMidThresh, 0.f}}},
               {"Flat crossover", {{MbFilterType, 2.f}, {MbLowXover, 200.f}, {MbHighXover, 3000.f}}}};
  // K-481 batch 14 (2026-12-15): more across the effect categories (target 16).
  p.presets.insert(p.presets.end(), {
      {"Light glue", {{MbLowThresh, -10.f}, {MbMidThresh, -10.f}, {MbHighThresh, -10.f}, {MbLowRatio, 1.5f}, {MbMidRatio, 1.5f}, {MbHighRatio, 1.5f}, {MbOutput, 0.f}}},
      {"Soft master", {{MbLowRatio, 1.5f}, {MbMidRatio, 1.5f}, {MbHighRatio, 1.5f}, {MbOutput, 0.f}}},
      {"Drum bands", {{MbLowThresh, -20.f}, {MbLowRatio, 3.f}, {MbMidThresh, -18.f}, {MbOutput, 2.51f}}},
      {"Bass control", {{MbLowThresh, -25.f}, {MbLowRatio, 4.f}, {MbMidThresh, 0.f}, {MbHighThresh, 0.f}, {MbOutput, 2.75f}}},
      {"Vocal de-harsh", {{MbMidThresh, -28.f}, {MbMidRatio, 4.f}, {MbHighThresh, -24.f}, {MbOutput, 3.87f}}},
      {"Bus tame", {{MbLowThresh, -16.f}, {MbMidThresh, -16.f}, {MbHighThresh, -16.f}, {MbOutput, 0.f}}},
      {"Band squash", {{MbLowThresh, -30.f}, {MbMidThresh, -30.f}, {MbHighThresh, -30.f}, {MbLowRatio, 8.f}, {MbMidRatio, 8.f}, {MbHighRatio, 8.f}, {MbLowGain, 10.f}, {MbMidGain, 10.f}, {MbHighGain, 10.f}, {MbOutput, 4.14f}}},
      {"High pump", {{MbHighThresh, -40.f}, {MbHighRatio, 10.f}, {MbOutput, 0.f}}},
      {"Linear phase glue", {{MbFilterType, 1.f}, {MbOutput, 0.f}}},
      {"Independent mid", {{MbEdgeMode, 1.f}, {MbMidLowEdge, 500.f}, {MbMidHighEdge, 4000.f}, {MbOutput, 3.66f}}},
      {"Low band free", {{MbLowState, 1.f}, {MbMidThresh, -20.f}, {MbHighThresh, -20.f}, {MbOutput, 0.f}}},
      {"Wide mid band", {{MbLowXover, 120.f}, {MbHighXover, 12000.f}, {MbMidThresh, -20.f}, {MbOutput, 3.01f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo31(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.analyzer", "Analyzer", "Misc", PluginKind::Effect, {}, false, {}};
  p.params.resize(AnzCount);
  p.params[AnzMode] = ch("View", {"Spectrum", "Oscilloscope", "Both", "Sonogram", "Meter", "Stereo"}, 2);
  p.params[AnzGain] = lin("Display gain", "dB", -24, 24, 0);
  p.params[AnzStereo] = tog("Stereo", 0);
  p.params[AnzPeaks] = tog("Peak hold", 1);
  p.params[AnzRange] = lin("dB range", "dB", 48, 144, 96);
  p.params[AnzSlope] = lin("Tilt", "dB/oct", 0, 6, 0);  // K-538: a slope per octave (was "dB")
  p.params[AnzSmoothing] = ch("Smoothing", {"Fast", "Medium", "Slow"}, 1);
  p.params[AnzHold] = tog("Freeze", 0);
  p.presets = {{"Spectrum & Wave", {}},
               {"Spectrum Only", {{AnzMode, 0.f}, {AnzSlope, 3.f}, {AnzPeaks, 1.f}}},
               {"Oscilloscope", {{AnzMode, 1.f}, {AnzSmoothing, 0.f}}},
               {"Sonogram", {{AnzMode, 3.f}, {AnzRange, 108.f}}},
               {"Stereo Field", {{AnzMode, 5.f}, {AnzStereo, 1.f}}},
               {"Fast spectrum", {{AnzMode, 0.f}, {AnzSmoothing, 0.f}}},
               {"Slow spectrum", {{AnzMode, 0.f}, {AnzSmoothing, 2.f}, {AnzSlope, 4.5f}}},
               {"Level meter", {{AnzMode, 4.f}}},
               {"Deep sonogram", {{AnzMode, 3.f}, {AnzRange, 144.f}}},
               {"Close-up spectrum", {{AnzMode, 0.f}, {AnzRange, 48.f}, {AnzGain, 6.f}}}};
  p.editorWidth = 800;
  v.push_back(p);
}

GL_NOINLINE void addInfo32(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.geq", "Graphic EQ", "Filter", PluginKind::Effect, {}, false, {}};
  p.params.resize(GeqCount);
  static const char* names[kGeqBands] = {"63 Hz", "160 Hz", "400 Hz", "1 kHz", "2.5 kHz", "6.3 kHz", "16 kHz"};
  for (int b = 0; b < kGeqBands; ++b) p.params[b] = lin(names[b], "dB", -18, 18, 0);
  p.params[GeqOutput] = lin("Output", "dB", -18, 18, 0);
  p.params[GeqLayout] = ch("Band layout", {"Wide", "Classic"}, 0);
  p.params[GeqBandwidth] = lg("Bandwidth", "oct", 0.3, 3, 1.27);
  p.params[GeqMix] = lin("Mix", "%", -1, 1, 1);
  p.editorWidth = 800;
  p.presets = {{"Flat", {}}, {"Smile", {{0, 4.f}, {1, 2.f}, {3, -1.5f}, {5, 2.f}, {6, 4.f}}}, {"Warm", {{0, 2.f}, {1, 2.f}, {5, -2.f}, {6, -3.f}}},
               {"Radio", {{0, -18.f}, {1, -8.f}, {3, 5.f}, {4, 3.f}, {6, -18.f}, {GeqOutput, 3.f}}}};
  // K-481 batch 16 (2026-12-16): more by task (target 16).
  p.presets.insert(p.presets.end(), {
      {"Bass lift", {{0, 4.f}, {1, 2.f}}},
      {"Mid scoop", {{2, -3.f}, {3, -3.f}, {GeqOutput, 1.f}}},
      {"Presence", {{4, 3.f}}},
      {"Air", {{6, 4.f}}},
      {"De-mud", {{1, -2.f}, {2, -3.f}, {GeqOutput, 1.f}}},
      {"Bright", {{0, -1.f}, {5, 3.f}, {6, 3.f}}},
      {"Dark", {{5, -4.f}, {6, -6.f}}},
      {"Kick", {{0, 5.f}, {2, -4.f}, {4, 2.f}}},
      {"Vocal", {{0, -6.f}, {2, -2.f}, {4, 3.f}, {5, 2.f}}},
      {"Master lift", {{0, 2.f}, {3, -1.f}, {6, 2.f}}},
      {"Lo-fi", {{0, -12.f}, {6, -12.f}, {3, 4.f}, {GeqOutput, 3.f}}},
      {"Classic smile", {{GeqLayout, 1.f}, {0, 3.f}, {6, 3.f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo33(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.waveshaper", "Waveshaper", "Distortion", PluginKind::Effect, {}, false, {}};
  p.params.resize(WsCount);
  for (int k = 0; k < kShapePoints; ++k) {
    double x = -1.0 + 2.0 * k / (kShapePoints - 1);
    p.params[k] = lin(("Point " + std::to_string(k + 1)).c_str(), "", -1, 1, x);
  }
  p.params[WsPreGain] = lin("Pre gain", "dB", -12, 36, 6);
  p.params[WsPostGain] = lin("Post gain", "dB", -36, 12, -3);
  p.params[WsMix] = lin("Mix", "%", 0, 1, 1);
  p.params[WsBipolar] = tog("Mirror negative half", 1);
  p.params[WsCenter] = tog("Remove DC", 0);
  p.params[WsOversample] = ch("Oversampling", {"Off", "2x", "4x", "8x", "16x"}, 0);
  p.params[WsInterp] = ch("Curve", {"Linear", "Smooth", "Steps"}, 0);
  p.params[WsPreAmp] = lin("Pre amp", "%", 0.5, 1.5, 1);  // knob position (reference: 64..192 / 128)
  p.params[WsPost] = lin("Post gain", "%", 0, 1, 1);  // knob position (reference: 0..128 / 128)
  p.params[WsClassic] = tog("Reference gain staging", 1);
  p.params[WsHq] = tog("HQ (no truncation)", 0);
  p.params[WsSmooth] = tog("Smooth modulation", 0);
  p.editorWidth = 820;  // K-401 Batch 5 Option A: Dusk Grid Transfer Graph Lab
  auto curve = [](auto f, float post = 1.f) {  // post: the output knob (K-481: level against the input)
    std::vector<std::pair<int, float>> v;
    if (post != 1.f) v.push_back({WsPost, post});
    for (int k = 0; k < kShapePoints; ++k) v.push_back({k, static_cast<float>(f(-1.0 + 2.0 * k / (kShapePoints - 1)))});
    return v;
  };
  p.presets = {{"Linear", {}}, {"Soft saturate", curve([](double x) { return std::tanh(2 * x) / std::tanh(2.0); }, 0.76f)},
               {"Hard clip", curve([](double x) { return std::clamp(1.8 * x, -1.0, 1.0); }, 0.78f)},
               {"Fold", curve([](double x) { return std::sin(3.14159 * x * 1.5); }, 0.555f)},
               {"Steps", curve([](double x) { return std::round(x * 3) / 3; })}};
  // K-481 batch 13 (2026-12-15): more transfer curves (target 20).
  p.presets.push_back({"Gentle knee", curve([](double x) { return std::tanh(1.2 * x) / std::tanh(1.2); }, 0.9f)});
  p.presets.push_back({"Cubic soft", curve([](double x) { return 1.5 * x - 0.5 * x * x * x; }, 0.85f)});
  p.presets.push_back({"Drum clip", curve([](double x) { return std::clamp(2.5 * x, -1.0, 1.0); }, 0.7f)});
  p.presets.push_back({"Bass round", curve([](double x) { return (x < 0 ? -1.0 : 1.0) * std::sqrt(std::fabs(x)); }, 0.68f)});
  p.presets.push_back({"Vocal air", curve([](double x) { return x + 0.15 * std::sin(3.0 * 3.14159 * x); }, 0.9f)});
  p.presets.push_back({"Bus tape", curve([](double x) { return std::tanh(1.6 * x) / std::tanh(1.6); }, 0.85f)});
  p.presets.push_back({"Double fold", curve([](double x) { return std::sin(3.14159 * x * 2.5); }, 0.55f)});
  p.presets.push_back({"Ten steps", curve([](double x) { return std::round(x * 5) / 5; }, 1.f)});
  p.presets.push_back({"Third harmonic", curve([](double x) { return 4 * x * x * x - 3 * x; }, 0.6f)});
  p.presets.push_back({"Square drive", curve([](double x) { return std::clamp(6.0 * x, -1.0, 1.0); }, 0.5f)});
  p.presets.push_back({"Sine curve", curve([](double x) { return std::sin(3.14159 * x / 2); }, 0.85f)});
  p.presets.push_back({"Quiet gap", curve([](double x) { return std::fabs(x) < 0.03 ? 0.0 : (x - (x < 0 ? -0.03 : 0.03)) / 0.97; }, 1.f)});
  p.presets.push_back({"Rounded steps", curve([](double x) { return std::round(x * 4) / 4; }, 0.8f)});
  p.presets.back().values.push_back({WsInterp, 1.f});
  p.presets.push_back({"Exponential", curve([](double x) { return (x < 0 ? -1.0 : 1.0) * (1 - std::exp(-3 * std::fabs(x))) / (1 - std::exp(-3.0)); }, 0.7f)});
  p.presets.push_back({"Soft asymmetry", curve([](double x) { return x >= 0 ? std::tanh(1.5 * x) / std::tanh(1.5) : x; }, 0.9f)});
  p.presets.back().values.push_back({WsCenter, 1.f});
  v.push_back(p);
}

GL_NOINLINE void addInfo34(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.autopan", "Auto Pan", "Modulation", PluginKind::Effect, {}, false, {}};
  p.params.resize(ApCount);
  p.params[ApShape] = ch("Shape", {"Sine", "Triangle", "Square", "Saw up", "Saw down"}, 0);
  p.params[ApSync] = tog("Tempo sync", 1);
  p.params[ApRate] = ch("Rate", {"4 bars", "2 bars", "1 bar", "1/2", "1/4", "1/8", "1/16"}, 3);
  p.params[ApRateHz] = lg("Rate (free)", "Hz", 0.05, 20, 1);
  p.params[ApPan] = lin("Pan amount", "%", 0, 1, 0.7);
  p.params[ApVolume] = lin("Volume amount", "%", 0, 1, 0);
  p.params[ApPhase] = lin("Phase", "%", 0, 1, 0);
  p.params[ApStaticPan] = lin("Pan", "pan", -1, 1, 0);
  p.params[ApStaticVol] = lin("Volume", "%", 0, 1.25, 1);
  p.params[ApTarget] = ch("LFO target", {"Off", "Pan", "Volume"}, 0);
  p.params[ApAmount] = lin("LFO amount", "%", 0, 1, 0.5);
  p.params[ApSpeedK] = lin("LFO speed", "%", 0, 55000.0 / 65536.0, 27500.0 / 65536.0);
  p.params[ApClassic] = tog("Reference engine", 1);
  p.params[ApLfoLaw] = ch("LFO law", {"1", "2"}, 1);
  p.legacyDefaults.push_back({ApLfoLaw, 0.f});  // K-2 round 3: older states keep the first speed curve
  p.editorWidth = 800;
  p.presets = {{"Static", {}},
               {"Slow pan", {{ApTarget, 1.f}, {ApAmount, 0.6f}, {ApSpeedK, 0.565f}}},
               {"Fast tremolo", {{ApTarget, 2.f}, {ApAmount, 1.f}, {ApSpeedK, 0.778f}}},
               {"Square ping-pong", {{ApTarget, 1.f}, {ApShape, 2.f}, {ApAmount, 0.8f}, {ApSpeedK, 0.64f}, {ApStaticVol, 1.12f}}},
               {"Synced pan (morph engine)", {{ApClassic, 0.f}}},
               // K-481 batch 22 (2026-12-16): more by use (target 20).
               {"Gentle pan", {{ApTarget, 1.f}, {ApAmount, 0.3f}, {ApSpeedK, 0.5f}}},
               {"Wide slow pan", {{ApTarget, 1.f}, {ApAmount, 1.f}, {ApSpeedK, 0.45f}, {ApStaticVol, 1.1f}}},
               {"Fast pan", {{ApTarget, 1.f}, {ApAmount, 0.7f}, {ApSpeedK, 0.75f}}},
               {"Triangle pan", {{ApTarget, 1.f}, {ApShape, 1.f}, {ApAmount, 0.7f}, {ApSpeedK, 0.6f}}},
               {"Saw pan", {{ApTarget, 1.f}, {ApShape, 3.f}, {ApAmount, 0.6f}, {ApSpeedK, 0.62f}, {ApStaticVol, 1.1f}}},
               {"Slow tremolo", {{ApTarget, 2.f}, {ApAmount, 0.5f}, {ApSpeedK, 0.6f}}},
               {"Deep tremolo", {{ApTarget, 2.f}, {ApAmount, 1.f}, {ApSpeedK, 0.68f}, {ApStaticVol, 0.9f}}},
               {"Square chop", {{ApTarget, 2.f}, {ApShape, 2.f}, {ApAmount, 1.f}, {ApSpeedK, 0.7f}}},
               {"Ramp swell", {{ApTarget, 2.f}, {ApShape, 3.f}, {ApAmount, 0.8f}, {ApSpeedK, 0.6f}}},
               {"Left lean", {{ApStaticPan, -0.4f}}},
               {"Right lean", {{ApStaticPan, 0.4f}}},
               {"Gentle tremolo", {{ApTarget, 2.f}, {ApAmount, 0.25f}, {ApSpeedK, 0.7f}}},
               {"Slow ping-pong", {{ApTarget, 1.f}, {ApShape, 2.f}, {ApAmount, 0.6f}, {ApSpeedK, 0.5f}, {ApStaticVol, 1.1f}}},
               {"Pan drift", {{ApTarget, 1.f}, {ApAmount, 0.4f}, {ApSpeedK, 0.3f}}},
               {"Falling saw tremolo", {{ApTarget, 2.f}, {ApShape, 4.f}, {ApAmount, 0.6f}, {ApSpeedK, 0.62f}}}};
  v.push_back(p);
}

GL_NOINLINE void addInfo35(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.shaper", "Shaper", "Filter", PluginKind::Effect, {}, false, {}};
  p.params.resize(ShCount);
  for (int k = 0; k < kShaperPoints; ++k) {
    p.params[ShVol + k] = lin(("Volume " + std::to_string(k + 1)).c_str(), "%", 0, 1, 1);
    p.params[ShCut + k] = lin(("Cutoff " + std::to_string(k + 1)).c_str(), "%", 0, 1, 1);
  }
  p.params[ShLength] = ch("Length", {"1/4", "1/2", "1 bar", "2 bars", "4 bars"}, 2);
  p.params[ShFilter] = ch("Filter", {"Off", "Low pass", "Band pass", "High pass", "Notch", "Low shelf", "Peak", "High shelf", "All pass"}, 0);
  p.params[ShCutMin] = lg("Cutoff min", "Hz", 20, 20000, 200);
  p.params[ShCutMax] = lg("Cutoff max", "Hz", 20, 20000, 12000);
  p.params[ShReso] = lin("Resonance", "%", 0, 1, 0.3);
  p.params[ShSmooth] = lg("Smoothing", "ms", 0.5, 100, 4);
  p.params[ShMix] = lin("Mix", "%", 0, 1, 1);
  p.params[ShTension] = lin("Curve", "%", -1, 1, 0);
  p.params[ShCutDepth] = lin("Env amount", "%", -1, 1, 1);
  for (int k = 0; k < kShaperPoints; ++k) p.params[ShPan + k] = lin(("Pan " + std::to_string(k + 1)).c_str(), "pan", -1, 1, 0);
  p.params[ShDrive] = lin("Drive", "dB", 0, 24, 0);
  p.params[ShDriveMix] = lin("Drive mix", "%", 0, 1, 0);
  p.params[ShSlope] = ch("Slope", {"12 dB", "24 dB", "36 dB"}, 0);
  p.params[ShShelfGain] = lin("Filter gain", "dB", -24, 24, 0);
  p.params[ShFollow] = lin("Follower", "%", -1, 1, 0);
  p.params[ShFollowAtt] = lg("Follower attack", "s", 0.001, 0.5, 0.01);
  p.params[ShFollowRel] = lg("Follower release", "s", 0.01, 2, 0.15);
  p.params[ShLfoAmt] = lin("LFO amount", "%", -1, 1, 0);
  p.params[ShLfoRate] = ch("LFO rate", {"1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars", "4 bars"}, 2);
  p.params[ShLfoShape] = ch("LFO shape", {"Sine", "Triangle", "Saw", "Square"}, 0);
  p.params[ShInput] = lin("Input", "dB", -24, 12, 0);
  p.params[ShOutput] = lin("Output", "dB", -24, 6, 0);
  {  // K-257: each lane's own length, and the band split
    std::vector<std::string> steps;
    for (int k = 1; k <= kShaperMaxSteps; ++k) steps.push_back(std::to_string(k));  // phase 2: up to 64
    p.params[ShVolSteps] = ch("Volume steps", steps, kShaperPoints - 1);
    p.params[ShCutSteps] = ch("Cutoff steps", steps, kShaperPoints - 1);
    p.params[ShPanSteps] = ch("Pan steps", steps, kShaperPoints - 1);
  }
  p.params[ShBand] = ch("Band", {"Full", "Lows", "Highs"}, 0);
  p.params[ShBandFreq] = lg("Band split", "Hz", 40, 8000, 250);
  {  // K-257 phase 2: each lane's step size and swing, the patterns and what picks them
    const std::vector<std::string> rates = {"Auto", "1/32", "1/32T", "1/16", "1/16T", "1/8", "1/8T", "1/4", "1/4T", "1/2", "1/2T", "1 bar"};
    p.params[ShVolRate] = ch("Volume step size", rates, 0);
    p.params[ShCutRate] = ch("Cutoff step size", rates, 0);
    p.params[ShPanRate] = ch("Pan step size", rates, 0);
    p.params[ShVolSwing] = lin("Volume swing", "%", 0, 1, 0);
    p.params[ShCutSwing] = lin("Cutoff swing", "%", 0, 1, 0);
    p.params[ShPanSwing] = lin("Pan swing", "%", 0, 1, 0);
    p.params[ShPattern] = ch("Pattern", {"1", "2", "3", "4", "5", "6", "7", "8"}, 0);
    p.params[ShChain] = tog("Pattern chain", 0);
    p.params[ShNoteSrc] = ch("Pattern notes", {"Off", "MIDI Out ports", "MIDI input"}, 0);
    p.params[ShNotePort] = lin("Pattern notes port", "", -1, 255, -1);
    p.params[ShNoteBase] = lin("Pattern notes from", "note", 0, 120, 48);
  }
  p.editorWidth = 860;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  std::vector<std::pair<int, float>> pump, gate8;
  for (int k = 0; k < kShaperPoints; ++k) {
    float ph = static_cast<float>(k % 4) / 4.0f;
    pump.push_back({ShVol + k, std::min(1.0f, 0.1f + ph * 1.4f)});
    gate8.push_back({ShVol + k, k % 2 ? 0.f : 1.f});
  }
  // K-257: a 3-step volume lane against the 16-step cutoff lane, gating the highs only.
  std::vector<std::pair<int, float>> poly = {{ShFilter, 1.f}, {ShCutDepth, 1.f}, {ShVolSteps, 2.f}, {ShCutSteps, 3.f}, {ShBand, 2.f}, {ShBandFreq, 300.f}, {ShTension, 0.3f}};
  for (int k = 0; k < kShaperPoints; ++k) {
    poly.push_back({ShVol + k, k % 3 == 0 ? 1.f : k % 3 == 1 ? 0.15f : 0.5f});
    poly.push_back({ShCut + k, 0.25f + 0.75f * static_cast<float>(k) / (kShaperPoints - 1)});
  }
  pump.push_back({ShOutput, 6.f});  // K-481: makeup for the ducking
  p.presets = {{"Off", {}}, {"Sidechain pump", pump}, {"Gate 1/8", gate8}, {"Three against four, highs", poly}};
  // K-481 batch 16 (2026-12-16): more by task (target 16). Lanes are 16 steps over one bar.
  using PV = std::vector<std::pair<int, float>>;
  auto lane = [](PV v, int base, const std::function<float(int)>& f) {
    for (int k = 0; k < kShaperPoints; ++k) v.push_back({base + k, f(k)});
    return v;
  };
  static const int trance[kShaperPoints] = {1, 1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0, 1};
  static const float wah[kShaperPoints] = {0.3f, 0.7f, 0.5f, 0.9f, 0.4f, 0.8f, 0.35f, 0.6f, 0.3f, 0.75f, 0.55f, 0.9f, 0.45f, 0.8f, 0.4f, 0.65f};
  p.presets.insert(p.presets.end(), {
      {"Soft quarter pump", lane({{ShOutput, 2.f}}, ShVol, [](int k) { return std::min(1.0f, 0.4f + (k % 4) * 0.3f); })},
      {"Gate 1/4", lane({{ShOutput, 3.f}}, ShVol, [](int k) { return k % 4 < 2 ? 1.f : 0.f; })},
      {"Trance gate", lane({{ShOutput, 2.f}, {ShSmooth, 2.f}}, ShVol, [](int k) { return static_cast<float>(trance[k]); })},
      {"Filter rise", lane({{ShFilter, 1.f}, {ShReso, 0.4f}, {ShTension, 0.f}}, ShCut, [](int k) { return 0.2f + 0.8f * k / (kShaperPoints - 1); })},
      {"Filter fall", lane({{ShFilter, 1.f}, {ShReso, 0.4f}}, ShCut, [](int k) { return 1.f - 0.8f * k / (kShaperPoints - 1); })},
      {"Auto-pan 1/4", lane({}, ShPan, [](int k) { return 0.7f * static_cast<float>(std::sin(2.0 * 3.14159265358979 * k / 4.0)); })},
      {"Wah steps", lane({{ShFilter, 2.f}, {ShReso, 0.2f}, {ShCutMin, 300.f}, {ShCutMax, 4000.f}, {ShMix, 0.25f}, {ShOutput, 6.f}}, ShCut, [](int k) { return wah[k]; })},
      {"Soft pulse", lane({{ShOutput, 1.f}}, ShVol, [](int k) { return k % 4 == 0 ? 1.f : k % 2 == 0 ? 0.85f : 0.7f; })},
      {"Highs chop", lane({{ShBand, 2.f}, {ShBandFreq, 2000.f}}, ShVol, [](int k) { return k % 2 ? 0.f : 1.f; })},
      {"Lows pump", lane({{ShBand, 1.f}, {ShBandFreq, 150.f}}, ShVol, [](int k) { return std::min(1.0f, 0.1f + (k % 4) * 0.45f); })},
      {"Dotted gate", lane({{ShOutput, 3.f}}, ShVol, [](int k) { return k % 3 == 0 ? 1.f : k % 3 == 1 ? 0.6f : 0.f; })},
      {"Eighth wobble", {{ShFilter, 1.f}, {ShLfoAmt, 0.6f}, {ShLfoRate, 1.f}, {ShReso, 0.5f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo36(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.timegate", "Shuttle", "Modulation", PluginKind::Effect, {}, false, {}};
  p.params.resize(TgCount);
  p.params[TgMode] = ch("Time effect", {"Off", "Repeat 1/4", "Repeat 1/8", "Repeat 1/16", "Repeat 1/32", "Half speed", "Tape stop", "Reverse"}, 0);
  p.params[TgGateOn] = tog("Gate", 0);
  for (int k = 0; k < kGateSteps; ++k) p.params[TgGate + k] = tog(("Gate step " + std::to_string(k + 1)).c_str(), 1);
  p.params[TgSmooth] = lg("Smoothing", "ms", 0.5, 50, 3);
  p.params[TgMix] = lin("Mix", "%", 0, 1, 1);
  {
    std::vector<std::string> slots = {"Off"};
    for (int k = 1; k <= kTgSlots; ++k) slots.push_back("Slot " + std::to_string(k));
    p.params[TgTimeSlot] = ch("Time slot", slots, 0);
    p.params[TgVolSlot] = ch("Volume slot", slots, 0);
  }
  p.params[TgTimeMix] = lin("Time mix", "%", 0, 1, 1);
  p.params[TgVolMix] = lin("Volume mix", "%", 0, 1, 1);
  p.params[TgVolAttack] = lg("Volume attack", "s", 0.0001, 0.5, 0.002);
  p.params[TgVolRelease] = lg("Volume release", "s", 0.0001, 1.0, 0.0428);
  p.params[TgTension] = lin("Tension", "%", -1, 1, 0);
  p.params[TgHold] = tog("Hold", 0);
  p.params[TgTrigSync] = ch("Trigger sync", {"Off", "1/4 beat", "1/2 beat", "1 beat", "2 beats", "4 beats"}, 0);
  p.params[TgDeclick] = ch("Declick", {"Off", "Low", "High"}, 1);
  p.params[TgFreeRun] = tog("Run when stopped", 0);
  p.params[TgScratch] = lin("Scratch", "beats", -8, 8, 0);
  p.params[TgDcRemove] = tog("Remove DC offset", 0);
  p.params[TgCompensate] = tog("Attack compensation", 0);
  p.params[TgHq] = tog("HQ resampling", 1);
  p.params[TgMidiTrigger] = tog("Trigger slots from notes", 1);
  p.params[TgModel] = ch("Engine", {"Legacy", "Reference"}, 0);
  p.legacyModelParam = TgModel;
  p.params[TgRAttack] = lin("Attack (ref.)", "", 0, 10000, 0);
  p.params[TgRRelease] = lin("Release (ref.)", "", 0, 10000, 1000);
  p.params[TgRScratch] = lin("Scratch (ref.)", "", -1, 1, 0);
  p.params[TgLatencyLaw] = ch("Latency law", {"1", "2"}, 0);
  p.params[TgFollowKerf] = tog("Follow Kerf", 0);
  p.params[TgKerfChannel] = lin("Kerf channel", "", 0, 16777215, 0);
  p.params[TgKerfOpen] = lin("Gate open", "%", 0.05, 1, 0.5);
  p.editorWidth = 1020;  // K-401 Batch 8 Option A: Dusk Grid Dual-Lane Timeline & Quick-Gate Console
  std::vector<std::pair<int, float>> trance;
  for (int k = 0; k < kGateSteps; ++k) trance.push_back({TgGate + k, (k % 4 == 1 || k % 4 == 3) ? 0.f : 1.f});
  trance.push_back({TgGateOn, 1.f});
  auto gate = [](const char* bits, std::vector<std::pair<int, float>> extra) {
    std::vector<std::pair<int, float>> g;
    for (int k = 0; k < kGateSteps; ++k) g.push_back({TgGate + k, bits[k % 16] == '1' ? 1.f : 0.f});
    g.push_back({TgGateOn, 1.f});
    g.insert(g.end(), extra.begin(), extra.end());
    return g;
  };
  p.presets = {{"Clean", {}}, {"Stutter 1/16", {{TgMode, 3.f}, {TgMix, 0.75f}}}, {"Half time", {{TgMode, 5.f}}}, {"Tape stop", {{TgMode, 6.f}}},
               {"Trance gate", trance}, {"Slot: half speed + chop", {{TgTimeSlot, 2.f}, {TgVolSlot, 3.f}}},
               // K-481 batch 22 (2026-12-16): more by use (target 20).
               {"Repeat 1/4", {{TgMode, 1.f}, {TgMix, 0.7f}}},
               {"Repeat 1/8", {{TgMode, 2.f}, {TgMix, 0.7f}}},
               {"Repeat 1/32", {{TgMode, 4.f}, {TgMix, 0.3f}}},
               {"Reverse blend", {{TgMode, 7.f}, {TgMix, 0.85f}}},
               {"Half speed blend", {{TgMode, 5.f}, {TgMix, 0.15f}}},
               {"Tape stop blend", {{TgMode, 6.f}, {TgMix, 0.15f}}},
               {"Stutter 1/8 light", {{TgMode, 2.f}, {TgMix, 0.4f}}},
               {"Repeat 1/4 light", {{TgMode, 1.f}, {TgMix, 0.3f}}},
               {"Repeat 1/16 half", {{TgMode, 3.f}, {TgMix, 0.5f}}},
               {"Gate skip", gate("1011101110111011", {})},
               {"Gate three of four", gate("1110111011101110", {})},
               {"Gate dotted", gate("1101110111011101", {})},
               {"Gate half bars", gate("1111111100000000", {})},
               {"Smooth trance gate", gate("1010101010101010", {{TgSmooth, 4.f}})}};
  // K-2: new instances start at the reference plugin's defaults.
  setReferenceDefaults(p, {{TgVolRelease, 0.00366}});
  v.push_back(p);
}

GL_NOINLINE void addInfo37(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.maximizer", "Maximizer", "Dynamics", PluginKind::Effect, {}, false, {}};
  p.params.resize(MxCount);
  p.params[MxLowFreq] = lg("Low / mid", "Hz", 40, 1000, 140);
  p.params[MxHighFreq] = lg("Mid / high", "Hz", 1000, 16000, 4000);
  p.params[MxLowGain] = lin("Low", "dB", -12, 12, 0);
  p.params[MxMidGain] = lin("Mid", "dB", -12, 12, 0);
  p.params[MxHighGain] = lin("High", "dB", -12, 12, 0);
  p.params[MxDrive] = lin("Drive", "dB", 0, 24, 4);
  p.params[MxRelease] = lg("Release", "s", 0.01, 1, 0.12);
  p.params[MxCeiling] = lin("Ceiling", "dB", -12, 0, -0.3);
  p.params[MxLowCut] = lg("Low cut", "Hz", 10, 200, 20);
  {
    const char* bn[3] = {"Low", "Mid", "High"};
    for (int b = 0; b < 3; ++b) {
      std::string n = bn[b];
      p.params[MxLowThresh + b] = lin((n + " threshold").c_str(), "dB", -40, 0, 0);
      p.params[MxLowRatio + b] = lg((n + " ratio").c_str(), "x", 1, 20, 3);
      p.params[MxLowAttack + b] = lg((n + " attack").c_str(), "s", 0.0001, 0.2, 0.003);
      p.params[MxLowRel + b] = lg((n + " release").c_str(), "s", 0.01, 2, 0.15);
      p.params[MxLowMode + b] = ch((n + " mode").c_str(), {"Compress", "Off", "Mute"}, 0);
      p.params[MxLowWidth + b] = lin((n + " width").c_str(), "%", 0, 2, 1);
      p.params[MxLowSat + b] = lin((n + " saturation").c_str(), "%", 0, 1, 0);
    }
  }
  p.params[MxSlope] = ch("Crossover slope", {"12 dB/oct", "24 dB/oct"}, 1);
  p.params[MxLookahead] = lin("Look-ahead", "ms", 0, 10, 0);
  p.params[MxBandMix] = lin("Band mix", "%", 0, 1, 1);
  p.params[MxAttack] = lg("Master attack", "s", 0.0001, 0.05, 0.001);
  p.params[MxRelease2] = lin("Release 2", "s", 0, 3, 0);
  p.params[MxRelCurve] = ch("Release curve", {"1", "2", "3", "4", "5", "6", "7", "8"}, 0);
  p.params[MxWidth] = lin("Master width", "%", 0, 2, 1);
  p.params[MxAmount] = lin("Amount", "%", 0, 1, 1);
  p.params[MxSolo] = ch("Solo band", {"None", "Low", "Mid", "High"}, 0);
  p.params[MxStage] = ch("Edit stage", {"Low", "Mid", "High", "Master"}, 3);
  p.editorWidth = 980;
  p.presets = {{"Master", {}}, {"Loud", {{MxDrive, 9.f}, {MxLowGain, 1.5f}, {MxHighGain, 1.5f}, {MxCeiling, -1.5f}}},
               {"Gentle", {{MxDrive, 2.f}, {MxRelease, 0.3f}}}, {"Bass heavy", {{MxLowGain, 4.f}, {MxDrive, 6.f}}}};
  // K-481 batch 14 (2026-12-15): more across the effect categories (target 16).
  p.presets.insert(p.presets.end(), {
      {"Light lift", {{MxDrive, 2.f}, {MxCeiling, 0.f}}},
      {"Clean master", {{MxDrive, 3.f}, {MxCeiling, -4.7f}}},
      {"Drum bus max", {{MxDrive, 6.f}, {MxMidGain, 1.f}, {MxRelease, 0.05f}, {MxCeiling, -9.2f}}},
      {"Low end weight", {{MxLowGain, 3.f}, {MxDrive, 4.f}, {MxCeiling, -7.3f}}},
      {"Presence lift", {{MxMidGain, 2.f}, {MxHighGain, 1.5f}, {MxDrive, 3.f}, {MxCeiling, -6.39f}}},
      {"Wide master", {{MxWidth, 1.3f}, {MxDrive, 4.f}, {MxCeiling, 0.f}}},
      {"Tight low cut", {{MxLowCut, 40.f}, {MxDrive, 4.f}, {MxCeiling, 0.f}}},
      {"Band saturate", {{MxLowSat, 0.5f}, {MxMidSat, 0.5f}, {MxHighSat, 0.5f}, {MxDrive, 6.f}, {MxCeiling, -4.84f}}},
      {"Narrow mono", {{MxWidth, 0.f}, {MxDrive, 5.f}, {MxCeiling, 0.f}}},
      {"Half amount", {{MxAmount, 0.5f}, {MxDrive, 6.f}, {MxCeiling, 0.f}}},
      {"Slow master", {{MxRelease, 0.6f}, {MxDrive, 5.f}, {MxCeiling, -4.11f}}},
      {"Look-ahead master", {{MxLookahead, 5.f}, {MxDrive, 6.f}, {MxCeiling, -8.01f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo38(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.freqshift", "Freq Shifter", "Modulation", PluginKind::Effect, {}, false, {}};
  p.params.resize(FsCount);
  p.params[FsShift] = lin("Shift", "Hz", -1000, 1000, 50);
  p.params[FsFeedback] = lin("Feedback", "%", -0.95, 0.95, 0);
  p.params[FsStereo] = lin("Stereo", "%", 0, 1, 0.25);
  p.params[FsMix] = lin("Mix", "%", 0, 1, 0.5);
  p.params[FsType] = ch("Type", {"Shifter", "Shifter HQ", "Ring mod"}, 0);
  p.params[FsRange] = ch("Range", {"Fine", "Wide", "Tempo"}, 0);
  p.params[FsShiftWide] = lin("Shift (wide)", "Hz", -20000, 20000, 0);
  p.params[FsShiftBeats] = lin("Shift (tempo)", "", -16, 16, 1);
  p.params[FsWidth] = lin("Stereo width", "%", 0, 1, 1);
  p.params[FsStartPhase] = lin("Start phase", "deg", 0, 360, 0);
  p.params[FsShapeL] = lin("Shape L", "%", 0, 1, 1);
  p.params[FsShapeR] = lin("Shape R", "%", 0, 1, 1);
  p.params[FsModel] = ch("Engine", {"Legacy", "Reference"}, 1);
  p.params[FsFreqPos] = lin("Frequency", "%", 0, 1, 0.9088);  // ≈ +50 Hz in the narrow range
  p.params[FsMixRef] = lin("Dry / wet", "%", 0, 1, 0.5);
  p.params[FsLrPhase] = lin("L/R phase", "%", 0, 1, 0);
  p.params[FsFeedbackRef] = lin("Feedback", "%", 0, 1, 0.5);
  p.params[FsStartRef] = lin("Start phase", "%", 0, 1, 0.5);
  p.params[FsLaw] = ch("Shift law", {"1", "2"}, 0);
  p.legacyModelParam = FsModel;
  p.editorWidth = 800;
  p.presets = {{"Subtle", {{FsMixRef, 0.3f}}},
               {"Barber pole", {{FsFreqPos, 0.5728f}, {FsFeedbackRef, 0.8f}, {FsMixRef, 1.f}}},
               {"Metal", {{FsRange, 1.f}, {FsFreqPos, 0.7454f}, {FsMixRef, 1.f}}},
               {"Wide ring", {{FsType, 2.f}, {FsRange, 1.f}, {FsFreqPos, 0.55f}, {FsMixRef, 0.75f}, {FsLrPhase, 1.f}}},
               // K-481 batch 22 (2026-12-16): more by use (target 20).
               {"Light shift", {{FsMixRef, 0.2f}}},
               {"Up shimmer", {{FsFreqPos, 0.95f}, {FsMixRef, 0.25f}}},
               {"Down shift", {{FsFreqPos, 0.3f}, {FsMixRef, 0.25f}}},
               {"Slow barber pole", {{FsFreqPos, 0.53f}, {FsFeedbackRef, 0.7f}, {FsMixRef, 0.8f}}},
               {"Ring mod", {{FsType, 2.f}, {FsFreqPos, 0.7f}, {FsMixRef, 0.7f}}},
               {"Wide metal", {{FsRange, 1.f}, {FsFreqPos, 0.65f}, {FsMixRef, 1.f}}},
               {"Stereo shift", {{FsLrPhase, 0.5f}, {FsMixRef, 0.3f}}},
               {"Tempo shift", {{FsRange, 2.f}, {FsMixRef, 0.3f}}},
               {"Clean subtle", {{FsType, 1.f}, {FsMixRef, 0.3f}}},
               {"Feedback ring", {{FsType, 2.f}, {FsFeedbackRef, 0.3f}, {FsMixRef, 0.7f}}},
               {"Low ring", {{FsType, 2.f}, {FsFreqPos, 0.55f}, {FsMixRef, 0.75f}}},
               {"Wide detune", {{FsFreqPos, 0.52f}, {FsMixRef, 0.3f}, {FsLrPhase, 1.f}}},
               {"Full shift", {{FsFreqPos, 0.8f}, {FsMixRef, 1.f}}},
               {"Rising loop", {{FsFreqPos, 0.6f}, {FsFeedbackRef, 0.85f}, {FsMixRef, 0.3f}}},
               {"Falling loop", {{FsFreqPos, 0.4f}, {FsFeedbackRef, 0.85f}, {FsMixRef, 0.2f}}},
               {"Clang", {{FsRange, 1.f}, {FsFreqPos, 0.85f}, {FsMixRef, 1.f}}}};
  // K-2: new instances start at the reference plugin's defaults.
  setReferenceDefaults(p, {{FsType, 1}, {FsFreqPos, 1}, {FsMixRef, 1}, {FsLaw, 1}});
  v.push_back(p);
}

GL_NOINLINE void addInfo39(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.lowlift", "Sub Focus", "Filter", PluginKind::Effect, {}, false, {}};
  p.params.resize(LlCount);
  p.params[LlCrossover] = lg("Crossover", "Hz", 40, 400, 120);
  p.params[LlLowGain] = lin("Low gain", "dB", -12, 12, 3);
  p.params[LlHarmonics] = lin("Harmonics", "%", 0, 1, 0.3);
  p.params[LlHighGain] = lin("High gain", "dB", -12, 12, 0);
  p.params[LlLowCut] = lg("Low cut", "Hz", 10, 80, 25);
  p.params[LlMix] = lin("Mix", "%", 0, 1, 1);
  p.params[LlDrive] = lin("Pre-shaping boost", "dB", 0, 24, 0);
  p.params[LlSlope] = lin("Harmonic slope", "%", 0, 1, 0);
  p.params[LlInvertHarm] = tog("Invert harmonics", 0);
  p.params[LlDiffuse] = lin("Diffuser", "%", 0, 1, 0);
  p.params[LlDiffuseAmt] = lin("Diffuser coef", "%", 0, 1, 0.5);
  p.params[LlLowOn] = tog("Low band", 1);
  p.params[LlHighOn] = tog("High band", 1);
  p.params[LlMultiband] = tog("Multiband", 1);
  p.params[LlBoost] = lin("Bass boost", "%", 0, 1, 0);
  p.params[LlBoostFreq] = lg("Boost freq", "Hz", 20, 250, 60);
  p.params[LlModel] = ch("Engine", {"Legacy", "Reference"}, 1);
  p.params[LlOn] = tog("Enabled", 1);
  p.params[LlLookahead] = tog("Look-ahead", 1);
  p.params[LlLowDb] = lin("Low band gain", "dB", -120, 12, 0);
  p.params[LlSlopeDb] = lin("Harmonics slope", "dB", -60, 0, -6.5);
  p.params[LlPreDb] = lin("Pre-shaping boost", "dB", 0, 18, 9);
  p.params[LlHighDb] = lin("High band gain", "dB", -120, 0, 0);
  p.params[LlXoverHz] = lg("Crossover", "Hz", 20, 120, 99.5);
  p.params[LlLowCutHz] = lg("Low cut", "Hz", 20, 120, 20);
  p.params[LlDiffCoef] = lin("Diffuser coefficient", "", -0.99, 0.99, 0);
  p.legacyModelParam = LlModel;
  p.editorWidth = 880;  // K-401 Batch 8 Option A: Dusk Grid Low-Band Spectrum & Chebyshev Exciter Lab
  p.presets = {{"Lift", {{LlMultiband, 0.f}}},
               {"Sub harmonics", {{LlSlopeDb, -3.f}, {LlPreDb, 14.f}, {LlXoverHz, 80.f}, {LlMultiband, 1.f}}},
               {"Tight", {{LlLowCutHz, 40.f}, {LlSlopeDb, -18.f}, {LlPreDb, 9.f}, {LlMultiband, 0.f}}},
               {"Wide lows", {{LlDiffuse, 0.5f}, {LlDiffCoef, 0.5f}, {LlMultiband, 1.f}, {LlXoverHz, 70.f}}}};
  // K-2: new instances start at the reference plugin's defaults.
  setReferenceDefaults(p, {{LlMultiband, 0}});
  // K-481 batch 16 (2026-12-16): more by task (target 16); each pins the reference Multiband default.
  p.presets.insert(p.presets.end(), {
      {"Gentle lift", {{LlLowDb, 2.f}, {LlMultiband, 0.f}}},
      {"Deep harmonics", {{LlSlopeDb, -2.f}, {LlPreDb, 16.f}, {LlXoverHz, 60.f}, {LlMultiband, 1.f}}},
      {"Kick focus", {{LlLowCutHz, 35.f}, {LlXoverHz, 90.f}, {LlPreDb, 10.f}, {LlMultiband, 0.f}}},
      {"Clean sub", {{LlSlopeDb, -30.f}, {LlLowCutHz, 25.f}, {LlLowDb, -2.f}, {LlMultiband, 0.f}}},
      {"Laptop bass", {{LlSlopeDb, -4.f}, {LlPreDb, 15.f}, {LlXoverHz, 110.f}, {LlLowDb, -6.f}, {LlMultiband, 1.f}}},
      {"Mix sub glue", {{LlSlopeDb, -12.f}, {LlPreDb, 6.f}, {LlLowCutHz, 22.f}, {LlMultiband, 0.f}}},
      {"Wide sub", {{LlDiffuse, 0.5f}, {LlDiffCoef, 0.35f}, {LlMultiband, 1.f}, {LlXoverHz, 90.f}}},
      {"Tight low end", {{LlLowCutHz, 50.f}, {LlSlopeDb, -20.f}, {LlLowDb, 0.f}, {LlMultiband, 0.f}}},
      {"Bright harmonics", {{LlSlopeDb, -1.f}, {LlPreDb, 12.f}, {LlXoverHz, 120.f}, {LlHighDb, -2.f}, {LlMultiband, 1.f}}},
      {"Low growl", {{LlSlopeDb, -6.f}, {LlPreDb, 12.f}, {LlXoverHz, 100.f}, {LlLowDb, -4.f}, {LlMultiband, 0.f}}},
      {"Sub forward", {{LlHighDb, -2.f}, {LlMultiband, 1.f}, {LlXoverHz, 110.f}, {LlLowDb, 9.f}}},
      {"Subtle weight", {{LlSlopeDb, -15.f}, {LlPreDb, 5.f}, {LlLowDb, 1.f}, {LlMultiband, 0.f}}},
  });
  v.push_back(p);
}

GL_NOINLINE void addInfo40(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.tuner", "Tuner", "Misc", PluginKind::Effect, {}, false, {}};
  p.params.resize(TnCount);
  p.params[TnReference] = lin("Reference A4", "Hz", 410, 470, 440);
  p.params[TnReactivity] = lin("Reactivity", "%", 0, 1, 0.5);
  p.params[TnBassMode] = tog("Bass mode", 0);
  p.params[TnDisplay] = ch("Display", {"Needle", "Strip", "Ring"}, 0);
  p.params[TnAverage] = tog("Average reading", 1);
  p.presets = {{"Concert A440", {}},
               {"Orchestral A442", {{TnReference, 442.f}}},
               {"Baroque A415", {{TnReference, 415.f}}},
               {"Bass Fast", {{TnBassMode, 1.f}, {TnReactivity, 0.8f}, {TnDisplay, 1.f}}},
               {"Steady needle", {{TnReactivity, 0.2f}, {TnAverage, 1.f}}},
               {"Fast strip", {{TnDisplay, 1.f}, {TnReactivity, 0.9f}}},
               {"Ring A440", {{TnDisplay, 2.f}}},
               {"Bass ring", {{TnBassMode, 1.f}, {TnDisplay, 2.f}}},
               {"A432", {{TnReference, 432.f}}},
               {"A444", {{TnReference, 444.f}}}};
  p.editorWidth = 800;
  v.push_back(p);
}

GL_NOINLINE void addInfo41(std::vector<PluginInfo>& v) {
  using namespace pp;
  PluginInfo p{"gl.utility", "Utility", "Misc", PluginKind::Effect, {}, false, {}};
  p.params.resize(UtlCount);
  p.params[UtlGain] = lin("Gain", "dB", -36, 24, 0);
  p.params[UtlPan] = lin("Pan", "pan", -1, 1, 0);
  p.params[UtlWidth] = lin("Width", "%", 0, 2, 1);
  p.params[UtlInvert] = tog("Invert polarity", 0);
  p.params[UtlSwap] = tog("Swap L/R", 0);
  p.params[UtlInvertMode] = ch("Invert which", {"Both", "Left", "Right"}, 0);
  p.params[UtlMute] = tog("Mute", 0);
  p.params[UtlMuteChannel] = ch("Mute which", {"Both", "Left", "Right"}, 0);
  p.params[UtlDcRemove] = tog("Remove DC", 0);
  p.params[UtlPanLaw] = ch("Pan law", {"Balance", "Constant power", "Folded balance"}, 2);
  p.params[UtlMono] = tog("Mono", 0);
  p.presets = {{"Neutral", {}}, {"Mono check", {{UtlMono, 1.f}}}, {"Flip left", {{UtlInvert, 1.f}, {UtlInvertMode, 1.f}}},
               {"Clean DC", {{UtlDcRemove, 1.f}}},
               {"Narrow", {{UtlWidth, 0.5f}}},
               {"Wide", {{UtlWidth, 1.5f}}},
               {"Swap L/R", {{UtlSwap, 1.f}}},
               {"Flip both", {{UtlInvert, 1.f}, {UtlInvertMode, 0.f}}},
               {"Pan left 30", {{UtlPan, -0.3f}}},
               {"Constant power, right 40", {{UtlPanLaw, 1.f}, {UtlPan, 0.4f}}}};
  p.editorWidth = 592;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  v.push_back(p);
}

GL_NOINLINE void addInfo42(std::vector<PluginInfo>& v) {  // K-101
  using namespace pp;
  PluginInfo p{"gl.hwinsert", "Hardware Insert", "Misc", PluginKind::Effect, {}, false, {}};
  p.params.resize(HwCount);
  std::vector<std::string> sends = {"None"}, rets;
  for (int k = 0; k < 15; ++k) sends.push_back("Extra pair " + std::to_string(k + 1));
  for (int k = 0; k < 8; ++k) rets.push_back("In " + std::to_string(2 * k + 1) + "-" + std::to_string(2 * k + 2));
  p.params[HwSend] = ch("Send", sends, 1);
  p.params[HwReturn] = ch("Return", rets, 0);
  p.params[HwReturnMono] = tog("Return mono", 0);
  p.params[HwSendGain] = lin("Send level", "dB", -24, 24, 0);
  p.params[HwReturnGain] = lin("Return level", "dB", -24, 24, 0);
  p.params[HwMix] = lin("Mix", "%", 0, 1, 1);
  p.params[HwLatency] = lin("Round trip", "smp", 0, 96000, 0);  // K-538: units (were empty)
  p.params[HwOffset] = lin("Round trip offset", "smp", -2000, 2000, 0);
  p.presets = {{"Outboard insert", {}}, {"Parallel (half dry)", {{HwMix, 0.5f}}}, {"Instrument return", {{HwSend, 0.f}}}};
  p.editorWidth = 564;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  v.push_back(p);
}

std::vector<PluginInfo> build() {
  std::vector<PluginInfo> v;
  addInfo1(v);
  addInfo2(v);
  addInfo3(v);
  addInfo4(v);
  addInfo5(v);
  addInfo6(v);
  addInfo7(v);
  addInfo8(v);
  addInfo9(v);
  addInfo10(v);
  addInfo11(v);
  addInfo12(v);
  addInfo13(v);
  addInfo14(v);
  // ---- effects ------------------------------------------------------------
  addInfo15(v);
  addInfo16(v);
  addInfo17(v);
  addInfo18(v);
  addInfo19(v);
  addInfo20(v);
  addInfo21(v);
  addInfo22(v);
  addInfo23(v);
  addInfo24(v);
  addInfo25(v);
  addInfo26(v);
  addInfo27(v);
  addInfo28(v);
  addInfo29(v);
  addInfo30(v);
  addInfo31(v);
  addInfo32(v);
  addInfo33(v);
  addInfo34(v);
  addInfo35(v);
  addInfo36(v);
  addInfo37(v);
  addInfo38(v);
  addInfo39(v);
  addInfo40(v);
  addInfo41(v);
  addInfo42(v);
  return v;
}

}  // namespace

void appendDrumInfos(std::vector<PluginInfo>& v) {
  addInfo3(v);  // Kick
  addInfo4(v);  // Snare
  addInfo5(v);  // Hi-hat
  addInfo6(v);  // Clap
}

void appendBuiltinInfos(std::vector<PluginInfo>& v) {
  std::vector<PluginInfo> b = build();
  v.insert(v.end(), std::make_move_iterator(b.begin()), std::make_move_iterator(b.end()));
}

const std::vector<PluginInfo>& pluginCatalog() {
  static const std::vector<PluginInfo> cat = [] {
    std::vector<PluginInfo> v;
    packs::appendCatalog(v);  // K-484: the built-in plugins, then every pack's (the registry groups of this link)
    // One spelling per browser category across all packs.
    for (auto& p : v)
      if (p.category == "Samplers") p.category = "Sampler";
    std::stable_partition(v.begin(), v.end(), [](const PluginInfo& p) { return p.kind == PluginKind::Generator; });
    unmatchedPresetCategories() = applyPresetCategories(v);  // K-481
    return v;
  }();
  return cat;
}

const std::vector<CatalogGroup>& catalogGroups(PluginKind kind) {
  static const std::array<std::vector<CatalogGroup>, 3> groups = [] {
    std::array<std::vector<CatalogGroup>, 3> g;
    for (const auto& p : pluginCatalog()) {
      if (p.hidden) continue;
      auto& list = g[static_cast<size_t>(p.kind)];
      auto it = std::find_if(list.begin(), list.end(), [&p](const CatalogGroup& x) { return x.category == p.category; });
      if (it == list.end()) it = list.insert(list.end(), CatalogGroup{p.category, {}});
      it->items.push_back(&p);
    }
    return g;
  }();
  return groups[static_cast<size_t>(kind)];
}

namespace {
// Append-only table of runtime-registered plugins. Writers serialize on the
// mutex; readers only load the published count and the immutable entries.
struct DynamicTable {
  static constexpr size_t kCapacity = 16384;
  std::mutex writeLock;
  std::deque<std::unique_ptr<PluginInfo>> owned;
  std::array<std::atomic<const PluginInfo*>, kCapacity> entries{};
  std::atomic<size_t> count{0};
};
DynamicTable& dynamicTable() {
  static DynamicTable* t = new DynamicTable;  // never destroyed: entries outlive static destructors
  return *t;
}
}  // namespace

bool isHostedType(const std::string& type) {
  return type.compare(0, 5, "vst3:") == 0 || type.compare(0, 5, "clap:") == 0 || type.compare(0, 5, "vst2:") == 0 ||
         type.compare(0, 3, "au:") == 0 || type.compare(0, 4, "lv2:") == 0;
}

namespace {
struct RemoteData {
  std::mutex mu;
  std::deque<std::pair<size_t, size_t>> keys;  // (size, hash), oldest first
};
RemoteData& remoteData() {
  static RemoteData& r = *new RemoteData;  // (never destroyed: plugin threads may ask while statics go)
  return r;
}
std::pair<size_t, size_t> remoteKey(const std::string& d) { return {d.size(), std::hash<std::string>()(d)}; }
}  // namespace

void noteRemotePluginData(const std::string& data) {
  if (data.empty() || isPendingPluginData(data)) return;
  RemoteData& r = remoteData();
  const auto k = remoteKey(data);
  std::lock_guard<std::mutex> lock(r.mu);
  if (std::find(r.keys.begin(), r.keys.end(), k) != r.keys.end()) return;
  r.keys.push_back(k);
  while (r.keys.size() > 256) r.keys.pop_front();
}

bool takeRemotePluginData(const std::string& data) {
  if (data.empty()) return false;
  RemoteData& r = remoteData();
  const auto k = remoteKey(data);
  std::lock_guard<std::mutex> lock(r.mu);
  auto it = std::find(r.keys.begin(), r.keys.end(), k);
  if (it == r.keys.end()) return false;
  r.keys.erase(it);
  return true;
}

void registerDynamicPlugin(PluginInfo info) {
  DynamicTable& t = dynamicTable();
  std::lock_guard<std::mutex> lock(t.writeLock);
  size_t n = t.count.load(std::memory_order_relaxed);
  if (n >= DynamicTable::kCapacity) return;
  t.owned.push_back(std::make_unique<PluginInfo>(std::move(info)));
  t.entries[n].store(t.owned.back().get(), std::memory_order_relaxed);
  t.count.store(n + 1, std::memory_order_release);
}

std::vector<const PluginInfo*> dynamicPlugins() {
  DynamicTable& t = dynamicTable();
  size_t n = t.count.load(std::memory_order_acquire);
  // The table only grows: the de-duplicated list is rebuilt (in linear time)
  // only when entries were added since this thread last asked (J-25: the
  // browser asks every frame, with thousands of installed plugins).
  thread_local size_t cachedN = 0;
  thread_local std::vector<const PluginInfo*> cached;
  if (cachedN == n) return cached;
  std::vector<const PluginInfo*> out;
  std::unordered_map<std::string, size_t> at;
  for (size_t i = 0; i < n; ++i) {
    const PluginInfo* p = t.entries[i].load(std::memory_order_relaxed);
    auto [it, fresh] = at.emplace(p->type, out.size());
    if (fresh)
      out.push_back(p);
    else
      out[it->second] = p;  // superseded by a later registration
  }
  cached = out;
  cachedN = n;
  return out;
}

const PluginInfo* findPlugin(const std::string& type) {
  for (const auto& p : pluginCatalog())
    if (p.type == type) return &p;
  if (!isHostedType(type)) return nullptr;
  DynamicTable& t = dynamicTable();
  for (size_t i = t.count.load(std::memory_order_acquire); i-- > 0;) {
    const PluginInfo* p = t.entries[i].load(std::memory_order_relaxed);
    if (p->type == type) return p;
  }
  return nullptr;
}

PluginState defaultPluginState(const std::string& type) {
  PluginState s;
  s.type = type;
  if (const PluginInfo* p = findPlugin(type)) {
    for (const auto& d : p->params) s.params.push_back(static_cast<float>(d.def));
    s.data = p->defaultData;
  }
  return s;
}

PluginState presetState(const PluginInfo& info, size_t preset) {
  PluginState s = defaultPluginState(info.type);
  if (preset < info.presets.size())
    for (const auto& [k, v] : info.presets[preset].values)
      if (k >= 0 && static_cast<size_t>(k) < s.params.size()) s.params[static_cast<size_t>(k)] = static_cast<float>(info.params[static_cast<size_t>(k)].clamp(v));
  if (preset < info.presets.size() && !info.presets[preset].data.empty()) s.data = info.presets[preset].data;
  return s;
}

PluginState presetStateKeepingData(const PluginInfo& info, size_t preset, const std::string& currentData) {
  PluginState s = presetState(info, preset);
  s.data = loadedPresetData(info, preset < info.presets.size() ? info.presets[preset].data : std::string(), currentData);
  return s;
}

std::string loadedPresetData(const PluginInfo& info, const std::string& preset, const std::string& current) {
  if (std::string own; packs::presetData(info.type, preset, current, own)) return own;
  return preset.empty() && info.defaultData.empty() ? current : preset;
}

void keepViewState(const PluginInfo& info, const PluginState& current, PluginState& next) {
  if (current.type != next.type) return;
  for (size_t k = 0; k < info.params.size(); ++k)
    if (info.params[k].viewState && k < current.params.size() && k < next.params.size()) next.params[k] = current.params[k];
  next.data = withInstanceData(info, next.data, current.data);
}

std::string withInstanceData(const PluginInfo& info, const std::string& data, const std::string& from) {
  if (info.type != "gl.furrow") return data;
  Json to, own;
  if (data.empty() || !jsonParse(data, to) || !to.is(Json::Type::Object)) to = Json::makeObject();
  if (from.empty() || !jsonParse(from, own) || !own.is(Json::Type::Object)) own = Json::makeObject();
  bool changed = false;
  if (const Json* v = own.find("keep")) to.object["keep"] = *v, changed = true;
  else changed = to.object.erase("keep") > 0;
  return changed ? jsonCompact(to) : data;
}

namespace {
std::atomic<double> gLegacyRateRef{44100.0};
}
void setLegacyRateReference(double sampleRate) {
  if (sampleRate >= 8000 && sampleRate <= 768000) gLegacyRateRef.store(sampleRate);
}
double legacyRateReference() { return gLegacyRateRef.load(); }
double bitcrushRateOfDivider(double divider) {
  const double n = std::clamp(divider, 1.0, 50.0);
  if (n < 1.0 + 1e-6) return pp::kBcRateOff;  // no reduction: Off
  return std::clamp(legacyRateReference() / n, pp::kBcRateMin, pp::kBcRateOff);
}

size_t hostedParamCount(const PluginInfo& p) {
  size_t n = p.params.size();
  while (n > 0 && p.params[n - 1].hidden) --n;
  return n;
}

void setReferenceDefaults(PluginInfo& p, const std::vector<std::pair<int, double>>& defs) {
  for (const auto& [idx, def] : defs) {
    if (idx < 0 || static_cast<size_t>(idx) >= p.params.size()) continue;
    const float old = static_cast<float>(p.params[static_cast<size_t>(idx)].def);
    if (old == static_cast<float>(def)) continue;
    for (auto& pr : p.presets) {
      bool has = false;
      for (const auto& v : pr.values) has = has || v.first == idx;
      if (!has) pr.values.push_back({idx, old});
    }
    p.legacyDefaults.push_back({idx, old});
    p.params[static_cast<size_t>(idx)].def = def;
  }
}

void normalizePluginState(PluginState& s) {
  // J-53: FLEX channels saved before the stand-ins (Analog / Keys / FM + "flex 1" data) become "gl.flex".
  if (flex::isLegacy(s)) flex::migrateLegacy(s);
  const PluginInfo* p = findPlugin(s.type);
  if (!p) return;
  if (s.params.size() > p->params.size()) s.params.resize(p->params.size());
  const size_t oldSize = s.params.size();
  for (size_t i = s.params.size(); i < p->params.size(); ++i) s.params.push_back(static_cast<float>(p->params[i].def));
  if (oldSize > 0)  // K-2: a parameter the state predates keeps the default it had then
    for (const auto& [idx, old] : p->legacyDefaults)
      if (static_cast<size_t>(idx) >= oldSize && static_cast<size_t>(idx) < s.params.size()) s.params[static_cast<size_t>(idx)] = old;
  if (p->legacyModelParam >= 0 && oldSize > 0 && oldSize <= static_cast<size_t>(p->legacyModelParam))
    s.params[static_cast<size_t>(p->legacyModelParam)] = 0;  // pre-model state: keep the legacy engine
  // Migrations for states saved before 0.5 appended parameters.
  if (s.type == "gl.reverb" && oldSize > static_cast<size_t>(pp::RvbDecay) && oldSize <= static_cast<size_t>(pp::RvbDecayTime)) {
    // Old normalised decay → seconds (the curve the 0.4 engine produced).
    double d = s.params[pp::RvbDecay], size = s.params[pp::RvbSize];
    s.params[pp::RvbDecayTime] = static_cast<float>(0.3 + d * d * 7.0 * (0.5 + size * 0.5));
  }
  if (s.type == "gl.bitcrush" && oldSize > static_cast<size_t>(pp::BcRate) && oldSize <= static_cast<size_t>(pp::kBcV1Count))
    s.params[pp::BcRate] = static_cast<float>(bitcrushRateOfDivider(s.params[pp::BcRate]));  // J-104: Downsample N -> host / N Hz
  if (s.type == "gl.autopan" && oldSize > static_cast<size_t>(pp::ApPhase) && oldSize <= static_cast<size_t>(pp::ApClassic))
    s.params[static_cast<size_t>(pp::ApClassic)] = 0;  // pre-κ3 auto pan: synced pan / volume depths
  if (s.type == "gl.stereo" && oldSize > 0 && oldSize <= static_cast<size_t>(pp::StClassic))
    s.params[static_cast<size_t>(pp::StClassic)] = 0;  // pre-κ3 stereo shaper: width / mid-side engine
  if (s.type == "gl.stereomatrix" && oldSize > 0 && oldSize <= 9)  // pre-κ3 stereo matrix: linear gains (SmClassic = 9)
    s.params[9] = 0;
  if (s.type == "gl.notesq" && oldSize > 0 && oldSize <= 101)  // J-138: pre-choice sequencer (SqVelMode = 101): step velocity only
    s.params[101] = 1;
  if (s.type == "gl.swirl" && oldSize > 0 && oldSize <= 15)  // pre-κ3 swirl: legacy engine (SwModel = 15)
    s.params[15] = 0;
  if (s.type == "gl.fastdist" && oldSize > 0 && oldSize <= 9)  // pre-κ3 clip dist: keep the clip / fold engine (FdClassic = 9)
    s.params[9] = 0;
  if (s.type == "gl.waveshaper" && oldSize > static_cast<size_t>(pp::WsInterp) && oldSize <= static_cast<size_t>(pp::WsClassic))
    s.params[static_cast<size_t>(pp::WsClassic)] = 0;  // pre-κ3 waveshaper: dB pre / post gains
  if (s.type == "gl.chorus" && oldSize > static_cast<size_t>(pp::ChoMix) && oldSize <= static_cast<size_t>(pp::ChoClassic))
    s.params[static_cast<size_t>(pp::ChoClassic)] = 0;  // pre-κ3 chorus: keep its engine
  if (s.type == "gl.delay" && oldSize > static_cast<size_t>(pp::DlyWet) && oldSize <= static_cast<size_t>(pp::DlyModel))
    s.params[static_cast<size_t>(pp::DlyModel)] = 0;  // pre-κ1 delay: keep its sound (legacy model)
  if (s.type == "gl.scope" && oldSize > 0 && oldSize <= 11 && s.params.size() > 32)
    s.params[32] = 0;  // pre-J-1 scope (11 params): legacy display engine (utility::ScEngine)
  if ((s.type == "gl.bbdchorus" || s.type == "gl.vphaser" || s.type == "gl.multidelay") && oldSize > 0)
    for (size_t i = oldSize; i < p->params.size(); ++i)  // pre-J-1 state: appended "Legacy/Reference" model → legacy
      if (p->params[i].choices.size() == 2 && p->params[i].choices[0] == "Legacy") s.params[i] = 0;
  if (s.type == "gl.eq" && oldSize > static_cast<size_t>(pp::EqMain) && oldSize <= static_cast<size_t>(pp::EqModel)) {
    // Pre-κ1 EQ: Q / slope / order → the reference band model's width + order.
    using namespace pp;
    for (int b = 0; b < kEqBands; ++b) {
      int type = static_cast<int>(std::lround(s.params[static_cast<size_t>(eqParam(b, EqType))]));
      double q = std::max(0.1f, s.params[static_cast<size_t>(eqParam(b, EqQ))]);
      double w = 0.4;
      int ord = EqOrd2;
      if (type == EqLowCut || type == EqHighCut) {
        // Q = 0.7071 (0.1 + 9.9 (1 - w)^3)
        w = 1.0 - std::cbrt(std::max(0.0, (q / 0.70710678 - 0.1) / 9.9));
        int slope = static_cast<int>(std::lround(s.params[static_cast<size_t>(eqParam(b, EqSlope))]));
        static const int bySlope[5] = {EqOrd2, EqSteep4, EqSteep6, EqSteep8, EqOrd2};
        ord = bySlope[std::clamp(slope, 0, 4)];
      } else if (type == EqLowShelf || type == EqHighShelf) {
        // Shelf slope S = 1/3 + 1.7193 (1 - w); Q 0.707 ≙ S 1.
        double S = std::clamp(q / 0.70710678, 1.0 / 3.0, 2.05);
        w = 1.0 - (S - 1.0 / 3.0) / 1.7192982456;
      } else {
        // Bandwidth in octaves = 0.1 + 4.9 w (band pass: × 0.708, notch: ÷ 0.708).
        double bw = 2.0 / std::log(2.0) * std::asinh(1.0 / (2.0 * q));
        if (type == EqBandPass) bw /= 0.70794578;
        if (type == EqNotch) bw *= 0.70794578;
        w = (bw - 0.1) / 4.9;
      }
      if (type != EqLowCut && type != EqHighCut) {
        int o = static_cast<int>(std::lround(s.params[static_cast<size_t>(eqExt(b, EqOrder))]));
        static const int byOrder[5] = {EqGentle4, EqOrd2, EqSteep4, EqSteep6, EqSteep8};
        ord = byOrder[std::clamp(o, 0, 4)];
      }
      s.params[static_cast<size_t>(eqFl(b, EqWidth))] = static_cast<float>(std::clamp(w, 0.0, 1.0));
      s.params[static_cast<size_t>(eqFl(b, EqFlOrder))] = static_cast<float>(ord);
    }
    s.params[static_cast<size_t>(EqModel)] = 1;
  }
  if (s.type == "gl.sampler" && s.params.size() > static_cast<size_t>(pp::SmpStretchMode)) {
    // J-153 / J-157: every older stretch mode (2..6, also out-of-range values) is the stretch; 7 is Rubber Band.
    float& m = s.params[static_cast<size_t>(pp::SmpStretchMode)];
    if (m == m && m >= 1.5f && std::lround(m) != 7) m = 1.0f;
  }
  if (s.type == "gl.seltmann" && s.params.size() > 5) {
    // 0.7.8: Seltmann follows the project with one stretch (Follow: Stretch / Resample / Off). Its old
    // stretch modes (Auto, Transient, Mono, Rubber Band; parameter 5) all load as the stretch.
    s.params[5] = 0.0f;
  }
  for (size_t i = 0; i < p->params.size(); ++i) s.params[i] = static_cast<float>(p->params[i].clamp(s.params[i]));
}

}  // namespace gl
