// Gridline — "models" pack, J-22 group "drums": catalogue (Membrane Pad,
// Membrane Kit, Kick Sculptor, Sweep Kick), factory presets and the kit's
// pattern / name data codec.
#include <algorithm>
#include <cstdio>
#include <sstream>
#include "../Packs.h"
#include "drums.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::models {

namespace dr {

namespace {
const char* const kVelDest[] = {"None",         "Mallet level", "Mallet decay", "Mallet noise", "Noise pattern", "Membrane decay",
                                "Membrane cut", "Tension",      "Strike phase", "Material",     "Size",         "Shape",
                                "Low freq",     "Low reso",     "Sine freq",    "Sine decay",   "Sine level",   "Mid freq",
                                "Mid level",    "Mid reso",     "Mid freq mod", "Mid level mod", "Mid attack",  "High freq",
                                "High level",   "High reso",    "Lo-fi",        "Hold",         "Pitch"};
// Reference file stems (import / export matching) and Gridline's own names of
// the synthesised layers that stand at the same indices.
const char* const kNoise[] = {"Evolving 1", "Evolving 2", "H-Freq Metal", "Hard Clap", "Lo-Fi Crunch", "Low Bit", "Metallic", "Soft Clap"};
const char* const kNoiseLabel[] = {"Swept hiss", "Dark sweep", "Bright metal", "Hard clap", "Crunch", "Low bits", "Ring metal", "Soft clap"};
static_assert(sizeof kNoise == sizeof kNoiseLabel, "one label per noise");
}  // namespace

int velDestCount() { return static_cast<int>(sizeof kVelDest / sizeof kVelDest[0]); }
const char* velDestName(int k) { return kVelDest[gl::clampSafe(k, 0, velDestCount() - 1)]; }
int velDestParam(int k) { return k <= 0 || k >= velDestCount() ? -1 : k + 1; }  // 1 = mallet level (model 2) … 28 = pitch (29)

int kickNoiseCount() { return static_cast<int>(sizeof kNoise / sizeof kNoise[0]); }
const char* kickNoiseName(int k) { return kNoise[gl::clampSafe(k, 0, kickNoiseCount() - 1)]; }
const char* kickNoiseLabel(int k) { return kNoiseLabel[gl::clampSafe(k, 0, kickNoiseCount() - 1)]; }
int kickNoiseIndex(const std::string& path) {
  size_t s = path.find_last_of("/\\");
  std::string file = s == std::string::npos ? path : path.substr(s + 1);
  for (int k = 0; k < kickNoiseCount(); ++k)
    if (file == std::string(kNoise[k]) + ".wav") return k;
  return -1;
}

// Kit data as text lines: "kit <name>", "pad <k> <name>", "pat <k> <length> <key> <hex cells>", "link <hex>".
std::string encodeKitData(const KitData& d) {
  static const char* hx = "0123456789abcdef";
  std::string s = "kit " + d.kitName + "\n";
  for (int p = 0; p < kKitPads; ++p) s += "pad " + std::to_string(p) + " " + d.padName[p] + "\n";
  for (int k = 0; k < kKitPatterns; ++k) {
    const KitPattern& P = d.pattern[k];
    s += "pat " + std::to_string(k) + " " + std::to_string(P.length) + " " + std::to_string(P.key) + " ";
    for (int ch = 0; ch < kKitPads; ++ch)
      for (int st = 0; st < kKitSteps; ++st) {
        s += hx[P.cell[ch][st] >> 4];
        s += hx[P.cell[ch][st] & 15];
      }
    s += "\n";
  }
  s += "link ";
  for (uint8_t b : d.link) {
    s += hx[b >> 4];
    s += hx[b & 15];
  }
  s += "\n";
  return s;
}

namespace {
int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : (c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1)); }
bool hexBytes(const std::string& h, uint8_t* out, size_t n) {
  if (h.size() < 2 * n) return false;
  for (size_t i = 0; i < n; ++i) {
    int a = hexv(h[2 * i]), b = hexv(h[2 * i + 1]);
    if (a < 0 || b < 0) return false;
    out[i] = static_cast<uint8_t>(a * 16 + b);
  }
  return true;
}
}  // namespace

bool decodeKitData(const std::string& s, KitData& d) {
  d = KitData{};
  for (auto& P : d.pattern)
    for (auto& row : P.cell) std::fill(std::begin(row), std::end(row), uint8_t{0x7F});
  std::istringstream in(s);
  std::string line;
  bool any = false;
  while (std::getline(in, line)) {
    if (line.rfind("kit ", 0) == 0) {
      d.kitName = line.substr(4);
      any = true;
    } else if (line.rfind("pad ", 0) == 0) {
      size_t sp = line.find(' ', 4);
      int k = std::atoi(line.c_str() + 4);
      if (k >= 0 && k < kKitPads) d.padName[k] = sp == std::string::npos ? "" : line.substr(sp + 1);
    } else if (line.rfind("pat ", 0) == 0) {
      std::istringstream ls(line.substr(4));
      int k = -1, len = 0, key = -1;
      std::string cells;
      ls >> k >> len >> key >> cells;
      if (k < 0 || k >= kKitPatterns) continue;
      KitPattern& P = d.pattern[k];
      P.length = std::clamp(len, 0, kKitSteps);
      P.key = key < 0 || key > 127 ? -1 : key;
      hexBytes(cells, &P.cell[0][0], kKitPads * kKitSteps);
      any = true;
    } else if (line.rfind("link ", 0) == 0) {
      hexBytes(line.substr(5), d.link, sizeof d.link);
    }
  }
  return any;
}

}  // namespace dr

namespace {

using namespace dr;

ParamDesc lin(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc pct(const std::string& n, double d) { return lin(n, "%", 0, 1, d); }
ParamDesc tog(const std::string& n, bool d) { return ParamDesc{n, "", 0, 1, d ? 1.0 : 0.0, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc ch(const std::string& n, std::vector<std::string> c, int d) {
  const double hi = static_cast<double>(c.size() - 1);
  return ParamDesc{n, "", 0, hi, static_cast<double>(d), ParamKind::Choice, ParamScale::Linear, std::move(c)};
}

// The drum model's 38 descriptors (prefix for the kit's channels). Defaults: a
// mid tom-like membrane.
void modelParams(std::vector<ParamDesc>& q, int base, const std::string& pre) {
  static const double def[MdCount] = {0, 0, 0.35, 0.5, 0.2, 0.2, 0.9, 0.35, 0.4, 0.5, 0.5, 0.35, 1, 0.45, 0.2, 0.5, 0.5, 0,
                                      0.5, 0.5, 0, 0.5, 0.5, 0.5, 0.8, 0.85, 0, 0, 1, 0.5, 1, 0, 0, 0, 0.6, 0, 0, 0};
  static const char* names[MdCount] = {"Mallet retrigger", "Mid repeat", "Mallet level", "Mallet decay", "Mallet noise", "Noise pattern",
                                       "Membrane decay",   "Membrane cutoff", "Tension",    "Strike phase", "Material",     "Size",
                                       "Shape",            "Low freq",      "Low reso",     "Sine freq",    "Sine decay",   "Sine level",
                                       "Mid freq",         "Mid level",     "Mid reso",     "Mid freq mod", "Mid level mod", "Mid attack",
                                       "High freq",        "High level",    "High reso",    "Lo-fi",        "Hold",         "Pitch",
                                       "Velocity 1 to",    "Velocity 2 to", "Velocity 3 to", "Velocity 4 to", "Velocity 1 amount",
                                       "Velocity 2 amount", "Velocity 3 amount", "Velocity 4 amount"};
  std::vector<std::string> dests;
  for (int k = 0; k < velDestCount(); ++k) dests.push_back(velDestName(k));
  for (int k = 0; k < MdCount; ++k) {
    const std::string n = pre + names[k];
    ParamDesc& d = q[static_cast<size_t>(base + k)];
    if (k == MdMalletRetrig)
      d = tog(n, def[k] > 0.5);
    else if (k == MdRetrig)
      d = ch(n, {"Off", "2x", "3x", "4x"}, static_cast<int>(def[k]));
    else if (k >= MdVelSrc1 && k <= MdVelSrc4)
      d = ch(n, dests, static_cast<int>(def[k]));
    else
      d = pct(n, def[k]);
  }
}

PluginInfo membranePad() {
  PluginInfo p{"gl.membranepad", "Membrane Pad", "Drums", PluginKind::Generator, {}, false, {}};
  p.params.resize(PdCount);
  modelParams(p.params, PdModel, "");
  p.params[PdOutput] = pct("Output", 1.0);
  p.params[PdEngine] = ch("Engine", {"Modal", "Reference"}, 1);
  p.legacyModelParam = PdEngine;
  using V = std::vector<std::pair<int, float>>;
  auto preset = [&](const char* n, V v) { p.presets.push_back({n, std::move(v)}); };
  preset("Round Kick", {{PdOutput, 0.886f}, {MdMalletAmp, 0.62f}, {MdMalletDecay, 0.2f}, {MdMalletNoise, 0.3f}, {MdMemDecay, 0.92f}, {MdMemCutoff, 0.25f},
                        {MdTension, 0.3f}, {MdSize, 0.85f}, {MdLowFreq, 0.3f}, {MdLowReso, 0.35f}, {MdMidFreq, 0.35f}, {MdMidLevel, 0.8f},
                        {MdHighLevel, 0.6f}, {MdHold, 0.6f}, {MdPitch, 0.42f}});
  preset("Tight Snare", {{PdOutput, 0.764f}, {MdMalletAmp, 0.8f}, {MdMalletDecay, 0.6f}, {MdMalletNoise, 0.85f}, {MdMalletNoiseRp, 0.6f}, {MdMemDecay, 0.75f},
                         {MdMemCutoff, 0.45f}, {MdTension, 0.62f}, {MdMaterial, 0.7f}, {MdSize, 0.3f}, {MdLowFreq, 0.6f},
                         {MdMidFreq, 0.55f}, {MdMidLevel, 0.85f}, {MdMidRes, 0.4f}, {MdHighFreq, 0.75f}, {MdHighLevel, 0.95f}, {MdHold, 0.7f}});
  preset("Closed Tick", {{PdOutput, 0.614f}, {MdMalletAmp, 0.3f}, {MdMalletDecay, 0.55f}, {MdMalletNoise, 1.f}, {MdMalletNoiseRp, 0.3f}, {MdMemDecay, 0.6f},
                         {MdMemCutoff, 0.95f}, {MdTension, 0.9f}, {MdMaterial, 0.65f}, {MdSize, 0.05f}, {MdLowFreq, 0.9f},
                         {MdHighFreq, 0.85f}, {MdHighLevel, 1.f}, {MdHighRes, 0.4f}, {MdHold, 0.35f}});
  preset("Hand Drum", {{PdOutput, 0.9f}, {MdMalletAmp, 1.f}, {MdMalletDecay, 0.35f}, {MdMalletNoise, 0.15f}, {MdMemDecay, 0.8f}, {MdMemCutoff, 0.4f},
                       {MdTension, 0.45f}, {MdLowReso, 0.7f}, {MdPhase, 0.7f}, {MdMaterial, 0.4f}, {MdSize, 0.4f}, {MdLowFreq, 0.5f}, {MdMidFreqMod, 0.35f}});
  preset("Bright Bell Plate", {{PdOutput, 0.82f}, {MdMalletAmp, 0.45f}, {MdMalletDecay, 0.7f}, {MdMalletNoise, 0.4f}, {MdMemDecay, 0.97f},
                               {MdMemCutoff, 1.f}, {MdTension, 0.95f}, {MdMaterial, 0.95f}, {MdSize, 0.15f}, {MdLowFreq, 0.85f},
                               {MdHighLevel, 0.9f}, {MdHold, 1.f}});
  // K-481 batch 11 (2026-12-15): more single pads across the drum categories (outputs fitted after).
  preset("Soft Kick", {{MdPhase, 0.3f}, {MdMalletDecay, 0.15f}, {MdMalletNoise, 0.1f}, {MdMemDecay, 0.9f}, {MdMemCutoff, 0.2f}, {MdTension, 0.25f}, {MdSize, 0.9f}, {MdLowFreq, 0.25f}, {MdPitch, 0.4f}, {MdHold, 0.6f}, {MdMalletAmp, 1.f}, {MdMidLevel, 0.9f}, {MdLowReso, 0.6f}, {PdOutput, 0.873f}});
  preset("Warm Tom", {{MdPhase, 0.7f}, {MdSize, 0.5f}, {MdTension, 0.45f}, {MdMemDecay, 0.85f}, {MdHold, 0.6f}, {MdMalletAmp, 1.f}, {MdMidLevel, 0.9f}, {MdLowReso, 0.6f}, {PdOutput, 0.869f}});
  preset("Clean Rim", {{MdMalletDecay, 0.2f}, {MdMemDecay, 0.4f}, {MdTension, 0.85f}, {MdSize, 0.1f}, {MdMaterial, 0.8f}, {MdLowFreq, 0.8f}, {MdHold, 0.2f}, {MdMalletAmp, 1.f}, {MdMidLevel, 0.9f}, {MdLowReso, 0.6f}, {PdOutput, 1}});
  preset("Punch Kick Pad", {{MdMalletDecay, 0.1f}, {MdMalletNoise, 0.5f}, {MdMemDecay, 0.8f}, {MdMemCutoff, 0.3f}, {MdTension, 0.35f}, {MdSize, 0.8f}, {MdLowFreq, 0.3f}, {MdHold, 0.4f}, {MdPitch, 0.45f}, {MdMalletAmp, 1.f}, {MdMidLevel, 0.9f}, {MdLowReso, 0.6f}, {PdOutput, 0.883f}});
  preset("Crack Snare", {{MdMalletAmp, 1.f}, {MdMalletNoise, 1.f}, {MdMalletNoiseRp, 0.8f}, {MdMemDecay, 0.6f}, {MdTension, 0.7f}, {MdMaterial, 0.75f}, {MdSize, 0.25f}, {MdLowFreq, 0.65f}, {MdHighLevel, 1.f}, {MdHold, 0.45f}, {PdOutput, 0.647f}});
  preset("Short Tom", {{MdSize, 0.45f}, {MdTension, 0.5f}, {MdMemDecay, 0.7f}, {MdHold, 0.35f}, {MdMalletAmp, 1.f}, {MdMidLevel, 0.9f}, {MdLowReso, 0.6f}, {PdOutput, 0.834f}});
  preset("Long Floor Tom", {{MdSize, 0.75f}, {MdTension, 0.3f}, {MdMemDecay, 0.97f}, {MdHold, 0.9f}, {MdLowReso, 0.5f}, {MdMalletAmp, 1.f}, {PdOutput, 0.89f}});
  preset("Open Snare", {{MdMalletNoise, 0.9f}, {MdMemDecay, 0.9f}, {MdTension, 0.6f}, {MdSize, 0.3f}, {MdHold, 1.f}, {MdHighLevel, 0.9f}, {MdMalletAmp, 1.f}, {MdMidLevel, 0.9f}, {MdLowReso, 0.6f}, {PdOutput, 0.788f}});
  preset("Bongo High", {{MdSize, 0.2f}, {MdTension, 0.7f}, {MdMemDecay, 0.7f}, {MdPhase, 0.7f}, {MdLowReso, 0.6f}, {MdHold, 0.4f}, {MdMalletAmp, 1.f}, {PdOutput, 1}});
  preset("Conga Low", {{MdSize, 0.45f}, {MdTension, 0.4f}, {MdMemDecay, 0.8f}, {MdPhase, 0.6f}, {MdLowReso, 0.7f}, {MdMaterial, 0.35f}, {PdOutput, 1}});
  preset("Wood Block", {{MdMaterial, 1.f}, {MdTension, 0.8f}, {MdSize, 0.1f}, {MdMemDecay, 0.5f}, {MdMemCutoff, 0.8f}, {MdHold, 0.3f}, {MdMalletAmp, 1.f}, {MdHighLevel, 1.f}, {MdMidLevel, 0.9f}, {PdOutput, 0.818f}});
  preset("Shaker Hiss", {{MdMalletNoise, 1.f}, {MdMalletDecay, 0.8f}, {MdMalletNoiseRp, 0.9f}, {MdMemCutoff, 1.f}, {MdSize, 0.02f}, {MdHold, 0.25f}, {MdTension, 0.95f}, {PdOutput, 0.691f}});
  preset("Ring Plate", {{MdMaterial, 0.9f}, {MdTension, 0.8f}, {MdMemDecay, 0.95f}, {MdMidRes, 0.8f}, {MdMidLevel, 1.f}, {MdHold, 0.9f}, {MdMalletAmp, 1.f}, {PdOutput, 0.874f}});
  preset("Metal Clang", {{MdMaterial, 1.f}, {MdHighRes, 0.8f}, {MdHighLevel, 1.f}, {MdTension, 0.9f}, {MdSize, 0.2f}, {MdHold, 0.7f}, {MdMalletAmp, 1.f}, {MdMidLevel, 0.9f}, {MdLowReso, 0.6f}, {PdOutput, 0.745f}});
  preset("Sine Thump", {{MdSofLevel, 1.f}, {MdSofFreq, 0.2f}, {MdSofDecay, 0.5f}, {MdMalletAmp, 0.2f}, {PdOutput, 0.86f}});
  preset("Zap Tom", {{MdMidFreqMod, 1.f}, {MdMidLevel, 0.9f}, {MdSize, 0.4f}, {MdTension, 0.6f}, {PdOutput, 0.832f}});
  preset("Roll Hit", {{MdRetrig, 3.f}, {MdMalletNoise, 0.8f}, {MdSize, 0.25f}, {MdMalletAmp, 1.f}, {MdMidLevel, 0.9f}, {MdLowReso, 0.6f}, {PdOutput, 0.867f}});
  preset("Crushed Snare", {{MdLofi, 0.8f}, {MdMalletNoise, 0.9f}, {MdSize, 0.3f}, {MdTension, 0.6f}, {MdHold, 0.6f}, {MdMalletAmp, 1.f}, {MdMidLevel, 0.9f}, {MdLowReso, 0.6f}, {PdOutput, 0.816f}});
  preset("Dusty Tom", {{MdLofi, 0.5f}, {MdSize, 0.5f}, {MdTension, 0.4f}, {MdMemCutoff, 0.25f}, {MdMalletAmp, 1.f}, {MdMidLevel, 0.9f}, {MdLowReso, 0.6f}, {PdOutput, 0.87f}});
  p.editorWidth = 1096;
  p.ownTitleBand = true;
  return p;
}

PluginInfo membraneKit() {
  PluginInfo p{"gl.membranekit", "Membrane Kit", "Drums", PluginKind::Generator, {}, false, {}};
  p.params.resize(KmCount);
  for (int c = 0; c < kKitPads; ++c) {
    const std::string pre = "Ch " + std::to_string(c + 1) + " ";
    p.params[static_cast<size_t>(kitPad(c, KpVolume))] = pct(pre + "volume", 0.7);
    p.params[static_cast<size_t>(kitPad(c, KpPan))] = pct(pre + "pan", 0.5);
    p.params[static_cast<size_t>(kitPad(c, KpMute))] = tog(pre + "mute", c >= 8);
    p.params[static_cast<size_t>(kitPad(c, KpSolo))] = tog(pre + "solo", false);
    ParamDesc key = lin(pre + "key", "note", 0, 127, 60 + c);  // C5 upwards: a fresh kit answers the rack's default note
    p.params[static_cast<size_t>(kitPad(c, KpKey))] = key;
    modelParams(p.params, kitPad(c, KpModel), pre);
    p.params[static_cast<size_t>(kitPad(c, KpSpare))] = pct(pre + "reserved", 0);
  }
  p.params[KmReserved] = pct("Reserved A", 0);
  p.params[KmLevel] = pct("Master level", 0.5);
  p.params[KmSwing] = pct("Swing", 0);
  p.params[KmEqOn] = tog("EQ on", false);
  for (int k = 0; k < 8; ++k) p.params[static_cast<size_t>(KmEq1 + k)] = pct("EQ band " + std::to_string(k + 1), 0.5);
  p.params[KmLimiter] = tog("Limiter on", false);
  p.params[KmLimGain] = pct("Limiter gain", 0);
  p.params[KmLimRelease] = pct("Limiter release", 0.5);
  p.params[KmReserved2] = pct("Reserved B", 0);
  // A basic 8-piece starting kit: kick, snare, closed / open hat, three toms, clap.
  using V = std::vector<std::pair<int, float>>;
  auto pad = [](V& v, int c, std::initializer_list<std::pair<int, float>> m) {
    for (const auto& kv : m) v.push_back({kitPad(c, KpModel + kv.first), kv.second});
  };
  V base;
  pad(base, 0, {{MdMalletDecay, 0.2f}, {MdMemDecay, 0.9f}, {MdMemCutoff, 0.25f}, {MdTension, 0.3f}, {MdSize, 0.85f}, {MdLowFreq, 0.3f}, {MdPitch, 0.42f}});
  pad(base, 1, {{MdMalletAmp, 0.8f}, {MdMalletNoise, 0.85f}, {MdMemDecay, 0.75f}, {MdTension, 0.62f}, {MdSize, 0.3f}, {MdLowFreq, 0.6f}, {MdHold, 0.7f}});
  pad(base, 2, {{MdMalletNoise, 1.f}, {MdMemCutoff, 0.95f}, {MdTension, 0.9f}, {MdSize, 0.05f}, {MdLowFreq, 0.9f}, {MdHold, 0.3f}});
  pad(base, 3, {{MdMalletNoise, 1.f}, {MdMemCutoff, 0.95f}, {MdTension, 0.9f}, {MdSize, 0.06f}, {MdLowFreq, 0.9f}, {MdHold, 0.8f}});
  pad(base, 4, {{MdSize, 0.4f}, {MdTension, 0.5f}});
  pad(base, 5, {{MdSize, 0.5f}, {MdTension, 0.42f}});
  pad(base, 6, {{MdSize, 0.62f}, {MdTension, 0.35f}});
  pad(base, 7, {{MdMalletNoise, 1.f}, {MdMalletDecay, 0.75f}, {MdRetrig, 1.f}, {MdMemDecay, 0.6f}, {MdMemCutoff, 0.7f}, {MdSize, 0.2f}, {MdHold, 0.5f}});
  p.presets.push_back({"Studio Kit", base});
  V tight = base;
  for (int c = 0; c < 8; ++c) tight.push_back({kitPad(c, KpModel + MdHold), 0.45f});
  tight.push_back({KmLimiter, 1.f});
  tight.push_back({KmLimGain, 0.4f});
  p.presets.push_back({"Tight Room Kit", tight});
  V lofi = base;
  for (int c = 0; c < 8; ++c) lofi.push_back({kitPad(c, KpModel + MdLofi), 0.45f});
  lofi.push_back({KmEqOn, 1.f});
  lofi.push_back({KmEq1, 0.7f});
  lofi.push_back({KmEq8, 0.3f});
  p.presets.push_back({"Crushed Kit", lofi});
  // K-481 drums (rule (a), 2026-12-12): each kit's master level, peak-levelled to -1 dBTP on the drum pattern.
  const float kitLevel[] = {0.525f, 0.103f, 0.532f};
  for (size_t i = 0; i < p.presets.size(); ++i) p.presets[i].values.push_back({KmLevel, kitLevel[i]});
  // K-481 batch 11 (2026-12-15): kit variations on the starting kit (whole-kit or per-piece changes), master
  // levels peak-levelled to -1 dBTP on the drum pattern.
  auto all = [](V v, int f, float x) { for (int c = 0; c < 8; ++c) v.push_back({kitPad(c, KpModel + f), x}); return v; };
  auto one = [](V v, int c, int f, float x) { v.push_back({kitPad(c, KpModel + f), x}); return v; };
  auto add = [](V v, std::initializer_list<std::pair<int, float>> m) { v.insert(v.end(), m); return v; };
  auto kit = [&](const char* n, V v, float level) { v.push_back({KmLevel, level}); p.presets.push_back({n, std::move(v)}); };
  kit("Plain Kit", all(base, MdHold, 0.55f), 0.475f);
  kit("Soft Mallets", all(all(base, MdMalletAmp, 0.35f), MdMalletDecay, 0.3f), 0.616f);
  kit("Dry Studio", all(base, MdMemDecay, 0.7f), 0.529f);
  kit("Punch Kit", add(all(base, MdMalletAmp, 1.f), {{KmLimiter, 1.f}, {KmLimGain, 0.3f}}), 0.186f);
  kit("Tight Snap Kit", all(all(base, MdHold, 0.3f), MdMalletNoise, 0.6f), 0.569f);
  kit("Hard Hitter", add(all(base, MdHold, 0.5f), {{KmLimiter, 1.f}, {KmLimGain, 0.4f}}), 0.104f);
  kit("Big Room Kit", all(all(base, MdHold, 1.f), MdMemDecay, 0.97f), 0.402f);
  kit("Hall Toms", one(one(one(one(base, 1, MdMemDecay, 0.92f), 4, MdHold, 1.f), 5, MdHold, 1.f), 6, MdHold, 1.f), 0.516f);
  kit("Open Air Kit", add(all(base, MdHold, 0.9f), {{KmEqOn, 1.f}, {KmEq8, 0.75f}}), 0.411f);
  kit("Brush Kit", one(one(all(base, MdMalletAmp, 0.3f), 1, MdMalletNoise, 1.f), 1, MdHold, 0.85f), 0.601f);
  kit("Hand Kit", all(all(base, MdPhase, 0.7f), MdLowReso, 0.6f), 0.514f);
  kit("Wood Kit", all(base, MdMaterial, 0.9f), 0.508f);
  kit("Metal Kit", all(all(base, MdMaterial, 1.f), MdHighRes, 0.7f), 0.484f);
  kit("Ring Kit", all(all(base, MdMidRes, 0.8f), MdMidLevel, 1.f), 0.516f);
  kit("Gated Kit", add(all(base, MdHold, 0.25f), {{KmLimiter, 1.f}, {KmLimGain, 0.5f}}), 0.066f);
  kit("Sine Kit", all(all(base, MdSofLevel, 0.8f), MdSofFreq, 0.3f), 0.525f);
  kit("Zap Kit", all(all(base, MdMidLevel, 0.8f), MdMidFreqMod, 0.9f), 0.504f);
  kit("Roll Kit", one(one(one(one(base, 1, MdMidLevel, 0.8f), 2, MdMidLevel, 0.8f), 1, MdRetrig, 2.f), 2, MdRetrig, 2.f), 0.508f);
  kit("Dusty Kit", all(base, MdLofi, 0.3f), 0.525f);
  kit("Bit Kit", all(base, MdLofi, 0.8f), 0.524f);
  kit("Muffled Kit", add(all(base, MdMemCutoff, 0.2f), {{KmEqOn, 1.f}, {KmEq7, 0.2f}, {KmEq8, 0.1f}}), 0.665f);
  p.editorWidth = 1096;
  p.ownTitleBand = true;
  return p;
}

PluginInfo kickSculpt() {
  PluginInfo p{"gl.kicksculpt", "Kick Sculptor", "Drums", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(KsCount);
  q[KsLevel] = pct("Level", 0.514);
  q[KsSampling] = pct("Sampling ratio", 0.47);
  q[KsDuration] = pct("Duration", 0.65);
  q[KsSub] = pct("Sub bass", 0.7);
  q[KsDrive] = pct("Drive", 0.45);
  q[KsAttack] = pct("Attack", 0);
  q[KsBase] = pct("Base", 0.4);
  q[KsPeak] = pct("Peak", 0.4);
  q[KsSlide] = pct("Slide time", 0.3);
  q[KsVarBase] = pct("Vary base", 0.5);
  q[KsVarPeak] = pct("Vary peak", 0.4);
  q[KsVarSlide] = pct("Vary slide", 0.6);
  q[KsVarPhase] = pct("Vary phase", 0.2);
  q[KsClickCut] = pct("Click cut", 0.75);
  q[KsClickFreq] = pct("Click tone", 0.15);
  q[KsClickLevel] = pct("Click level", 1.0);
  q[KsNoiseA] = pct("Noise attack", 0.25);
  q[KsNoiseD] = pct("Noise decay", 0.55);
  q[KsNoiseS] = pct("Noise sustain", 0.6);
  q[KsNoiseStart] = pct("Noise start", 0.6);
  q[KsNoisePitch] = pct("Noise pitch", 0.3);
  q[KsNoiseMix] = pct("Noise mix", 0.2);
  q[KsNoiseFilter] = pct("Noise filter", 1.0);
  std::vector<std::string> nz;
  for (int k = 0; k < kickNoiseCount(); ++k) nz.push_back(kickNoiseLabel(k));
  q[KsNoiseSample] = ch("Noise sample", nz, 6);
  using V = std::vector<std::pair<int, float>>;
  p.presets.push_back({"Deep Sub Kick", V{{KsLevel, 0.474f}, {KsDuration, 0.75f}, {KsSub, 1.f}, {KsBase, 0.3f}, {KsPeak, 0.42f}, {KsSlide, 0.35f}, {KsNoiseMix, 0.05f}}});
  p.presets.push_back({"Punch Kick", V{{KsLevel, 0.611f}, {KsDuration, 0.55f}, {KsDrive, 0.6f}, {KsBase, 0.42f}, {KsPeak, 0.5f}, {KsSlide, 0.25f}, {KsClickFreq, 0.4f}}});
  p.presets.push_back({"Clap Layer Kick", V{{KsLevel, 0.569f}, {KsNoiseSample, 3.f}, {KsNoiseMix, 0.55f}, {KsNoiseD, 0.4f}, {KsNoiseFilter, 0.8f}}});
  p.presets.push_back({"Long Boom", V{{KsLevel, 0.451f}, {KsDuration, 0.9f}, {KsBase, 0.2f}, {KsPeak, 0.38f}, {KsSlide, 0.45f}, {KsDrive, 0.3f}}});
  // K-481 batch 11 (2026-12-15): more across the drum categories (levels fitted after).
  p.presets.push_back({"Plain Round", V{{KsDuration, 0.6f}, {KsSub, 0.6f}, {KsDrive, 0.2f}, {KsPeak, 0.45f}, {KsNoiseMix, 0.f}, {KsLevel, 0.598f}}});
  p.presets.push_back({"Soft Sub", V{{KsSub, 0.9f}, {KsDrive, 0.1f}, {KsClickLevel, 0.3f}, {KsDuration, 0.7f}, {KsNoiseMix, 0.f}, {KsLevel, 0.484f}}});
  p.presets.push_back({"Brief Round", V{{KsDuration, 0.35f}, {KsDrive, 0.2f}, {KsNoiseMix, 0.f}, {KsLevel, 0.601f}}});
  p.presets.push_back({"Snap Punch", V{{KsDuration, 0.4f}, {KsPeak, 0.65f}, {KsSlide, 0.15f}, {KsClickFreq, 0.6f}, {KsDrive, 0.5f}, {KsLevel, 0.609f}}});
  p.presets.push_back({"Tight Thud", V{{KsDuration, 0.3f}, {KsBase, 0.5f}, {KsPeak, 0.55f}, {KsSlide, 0.2f}, {KsDrive, 0.6f}, {KsLevel, 0.614f}}});
  p.presets.push_back({"Club Thump", V{{KsDuration, 0.55f}, {KsPeak, 0.55f}, {KsSlide, 0.2f}, {KsDrive, 0.7f}, {KsSub, 0.8f}, {KsLevel, 0.609f}}});
  p.presets.push_back({"Air Tail", V{{KsNoiseSample, 0.f}, {KsNoiseMix, 0.4f}, {KsNoiseD, 0.8f}, {KsNoiseS, 0.8f}, {KsDuration, 0.7f}, {KsLevel, 0.505f}}});
  p.presets.push_back({"Room Wash", V{{KsNoiseSample, 1.f}, {KsNoiseMix, 0.5f}, {KsNoiseD, 0.9f}, {KsNoiseFilter, 0.5f}, {KsLevel, 0.57f}}});
  p.presets.push_back({"Felt Beater", V{{KsAttack, 0.2f}, {KsClickLevel, 0.2f}, {KsDrive, 0.1f}, {KsBase, 0.45f}, {KsPeak, 0.5f}, {KsDuration, 0.45f}, {KsLevel, 0.603f}}});
  p.presets.push_back({"Loose Head", V{{KsVarBase, 0.9f}, {KsVarPeak, 0.9f}, {KsVarSlide, 0.9f}, {KsDuration, 0.5f}, {KsLevel, 0.61f}}});
  p.presets.push_back({"Big Shell", V{{KsBase, 0.35f}, {KsPeak, 0.45f}, {KsDuration, 0.8f}, {KsDrive, 0.15f}, {KsNoiseSample, 6.f}, {KsNoiseMix, 0.15f}, {KsLevel, 0.477f}}});
  p.presets.push_back({"Metal Layer", V{{KsNoiseSample, 2.f}, {KsNoiseMix, 0.5f}, {KsNoiseD, 0.3f}, {KsLevel, 0.569f}}});
  p.presets.push_back({"Ring Kick", V{{KsNoiseSample, 6.f}, {KsNoiseMix, 0.6f}, {KsNoisePitch, 0.7f}, {KsLevel, 0.569f}}});
  p.presets.push_back({"Hot Drive", V{{KsDrive, 1.f}, {KsDuration, 0.5f}, {KsLevel, 0.577f}}});
  p.presets.push_back({"Long Slide", V{{KsBase, 0.15f}, {KsPeak, 0.7f}, {KsSlide, 0.8f}, {KsDuration, 0.9f}, {KsLevel, 0.43f}}});
  p.presets.push_back({"Zap Peak", V{{KsPeak, 1.f}, {KsSlide, 0.1f}, {KsDuration, 0.4f}, {KsLevel, 0.559f}}});
  p.presets.push_back({"Sub Hum", V{{KsBase, 0.1f}, {KsPeak, 0.3f}, {KsSub, 1.f}, {KsDuration, 1.f}, {KsDrive, 0.3f}, {KsLevel, 0.366f}}});
  p.presets.push_back({"Grainy Rate", V{{KsSampling, 0.1f}, {KsLevel, 0.577f}}});
  p.presets.push_back({"Bit Crunch", V{{KsNoiseSample, 5.f}, {KsNoiseMix, 0.4f}, {KsSampling, 0.25f}, {KsDrive, 0.7f}, {KsLevel, 0.578f}}});
  p.presets.push_back({"Crunch Layer", V{{KsNoiseSample, 4.f}, {KsNoiseMix, 0.5f}, {KsNoiseFilter, 0.4f}, {KsLevel, 0.57f}}});
  p.editorWidth = 800;
  p.ownTitleBand = true;
  return p;
}

PluginInfo sweepKick() {
  PluginInfo p{"gl.sweepkick", "Sweep Kick", "Drums", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(SkCount);
  q[SkMaxFreq] = lin("Max freq", "ct", -2400, 3600, 0);
  q[SkMinFreq] = lin("Min freq", "ct", -1200, 1200, -600);
  q[SkFreqDecay] = lin("Freq decay", "", 0, 256, 64);
  q[SkAmpDecay] = lin("Amp decay", "", 0, 256, 128);
  q[SkClick] = lin("Click", "", 0, 64, 32);
  q[SkDist] = lin("Distortion", "", 0, 128, 0);
  q[SkSeed] = lin("Seed", "", 0, 16777215, 4479715);
  q[SkModel] = tog("Engine", 1);
  q[SkLevel] = pct("Level", 1.0);  // K-481: the output level (Sweep Kick had none)
  p.legacyDefaults.push_back({SkModel, 0.f});  // older states keep the first engine
  using V = std::vector<std::pair<int, float>>;
  p.presets.push_back({"Boom", V{{SkMaxFreq, -1800}, {SkMinFreq, -900}, {SkFreqDecay, 150}, {SkAmpDecay, 230}, {SkClick, 20}, {SkModel, 0}}});  // K-481: a longer boom (amp decay 230)
  p.presets.push_back({"Snap", V{{SkLevel, 0.899f}, {SkMaxFreq, 900}, {SkMinFreq, -500}, {SkFreqDecay, 40}, {SkAmpDecay, 90}, {SkClick, 60}, {SkModel, 0}}});
  p.presets.push_back({"Dirty", V{{SkMaxFreq, 0}, {SkMinFreq, -700}, {SkFreqDecay, 80}, {SkAmpDecay, 140}, {SkClick, 30}, {SkDist, 90}, {SkModel, 0}}});
  // Voiced for the reference engine (new instances use it; the three above select the first engine).
  p.presets.push_back({"Round body", V{{SkLevel, 0.567f}, {SkMaxFreq, -1200}, {SkMinFreq, -400}, {SkFreqDecay, 90}, {SkAmpDecay, 150}, {SkClick, 16}, {SkModel, 1}}});
  p.presets.push_back({"Hard knock", V{{SkLevel, 0.574f}, {SkMaxFreq, 600}, {SkMinFreq, -500}, {SkFreqDecay, 40}, {SkAmpDecay, 100}, {SkClick, 48}, {SkDist, 40}, {SkModel, 1}}});
  // K-481 batch 11 (2026-12-15): more across the drum categories (levels fitted after).
  p.presets.push_back({"Soft Round", V{{SkMaxFreq, -600}, {SkMinFreq, -500}, {SkFreqDecay, 100}, {SkAmpDecay, 140}, {SkClick, 10}, {SkLevel, 0.569f}}});
  p.presets.push_back({"Clean Tone", V{{SkMaxFreq, 0}, {SkMinFreq, -300}, {SkFreqDecay, 60}, {SkAmpDecay, 120}, {SkClick, 20}, {SkLevel, 0.57f}}});
  p.presets.push_back({"Tidy Blip", V{{SkMaxFreq, 300}, {SkMinFreq, -200}, {SkFreqDecay, 30}, {SkAmpDecay, 110}, {SkClick, 24}, {SkLevel, 0.569f}}});
  p.presets.push_back({"Fast Punch", V{{SkMaxFreq, 1500}, {SkMinFreq, -600}, {SkFreqDecay, 25}, {SkAmpDecay, 110}, {SkClick, 56}, {SkLevel, 0.506f}}});
  p.presets.push_back({"Firm Knock", V{{SkMaxFreq, 800}, {SkMinFreq, -400}, {SkFreqDecay, 50}, {SkAmpDecay, 120}, {SkClick, 40}, {SkDist, 20}, {SkLevel, 0.575f}}});
  p.presets.push_back({"Thick Punch", V{{SkMaxFreq, 1200}, {SkMinFreq, -800}, {SkFreqDecay, 45}, {SkAmpDecay, 150}, {SkClick, 50}, {SkDist, 30}, {SkLevel, 0.553f}}});
  p.presets.push_back({"Long Ring", V{{SkMaxFreq, -300}, {SkMinFreq, -700}, {SkFreqDecay, 180}, {SkAmpDecay, 256}, {SkClick, 12}, {SkLevel, 0.566f}}});
  p.presets.push_back({"Hollow Boom", V{{SkMaxFreq, -900}, {SkMinFreq, -1000}, {SkFreqDecay, 220}, {SkAmpDecay, 240}, {SkClick, 8}, {SkDist, 10}, {SkLevel, 0.578f}}});
  p.presets.push_back({"Tom Thump", V{{SkMaxFreq, -200}, {SkMinFreq, -350}, {SkFreqDecay, 120}, {SkAmpDecay, 130}, {SkClick, 30}, {SkLevel, 0.567f}}});
  p.presets.push_back({"Floor Thud", V{{SkMaxFreq, -1000}, {SkMinFreq, -800}, {SkFreqDecay, 80}, {SkAmpDecay, 100}, {SkClick, 20}, {SkLevel, 0.575f}}});
  p.presets.push_back({"Hand Thump", V{{SkMaxFreq, 200}, {SkMinFreq, 0}, {SkFreqDecay, 50}, {SkAmpDecay, 110}, {SkClick, 40}, {SkLevel, 0.561f}}});
  p.presets.push_back({"Torn Edge", V{{SkDist, 110}, {SkMaxFreq, 1200}, {SkMinFreq, -300}, {SkAmpDecay, 110}, {SkClick, 44}, {SkLevel, 0.682f}}});
  p.presets.push_back({"Seeded Grit", V{{SkDist, 60}, {SkSeed, 1234567}, {SkMaxFreq, -200}, {SkAmpDecay, 160}, {SkLevel, 0.651f}}});
  p.presets.push_back({"Saturated Body", V{{SkDist, 100}, {SkMaxFreq, -1200}, {SkMinFreq, -900}, {SkFreqDecay, 120}, {SkAmpDecay, 200}, {SkLevel, 0.716f}}});
  p.presets.push_back({"Rising Drop", V{{SkMaxFreq, 3600}, {SkMinFreq, -1200}, {SkFreqDecay, 120}, {SkAmpDecay, 180}, {SkClick, 10}, {SkLevel, 0.554f}}});
  p.presets.push_back({"Sub Sweep", V{{SkMaxFreq, 2400}, {SkMinFreq, -1200}, {SkFreqDecay, 200}, {SkAmpDecay, 256}, {SkClick, 0}, {SkLevel, 0.568f}}});
  p.presets.push_back({"Blip", V{{SkMaxFreq, 3000}, {SkMinFreq, 1200}, {SkFreqDecay, 20}, {SkAmpDecay, 100}, {SkClick, 64}, {SkLevel, 0.523f}}});
  p.presets.push_back({"Worn Knock", V{{SkMaxFreq, 300}, {SkMinFreq, -400}, {SkFreqDecay, 70}, {SkAmpDecay, 140}, {SkClick, 40}, {SkDist, 50}, {SkLevel, 0.623f}}});
  p.presets.push_back({"Muddy Kick", V{{SkMaxFreq, -1500}, {SkMinFreq, -1100}, {SkFreqDecay, 160}, {SkAmpDecay, 200}, {SkClick, 4}, {SkLevel, 0.565f}}});
  p.editorWidth = 720;
  p.ownTitleBand = true;
  return p;
}

}  // namespace

void appendDrumsInfos(std::vector<PluginInfo>& v) {
  v.push_back(membranePad());
  v.push_back(membraneKit());
  v.push_back(kickSculpt());
  v.push_back(sweepKick());
}

}  // namespace gl::packs::models
