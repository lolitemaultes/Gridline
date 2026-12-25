// Gridline — "dynamics" pack, J-42: Pocket Rack catalogue entry (gl.pocketrack).
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>
#include "../Packs.h"
#include "dynamics.h"

namespace gl::packs::dynamics {

namespace {

struct TypeDef {
  int id;
  const char* name;
  const char* params;  // '|'-separated names of module parameters 1..n
  std::vector<float> defaults;  // parameters 1..n
};

const std::vector<TypeDef>& types() {
  static const std::vector<TypeDef> t = {
      {3, "Four-band EQ",
       "Gain 1|Freq 1|Width 1|Kind 1|Gain 2|Freq 2|Width 2|Kind 2|Gain 3|Freq 3|Width 3|Kind 3|Gain 4|Freq 4|Width 4|Kind 4|Side 1|Side 2|Side 3|Side 4",
       {0.5f, 0.2f, 0.5f, 0.51f, 0.5f, 0.4f, 0.5f, 0.51f, 0.5f, 0.6f, 0.5f, 0.51f, 0.5f, 0.8f, 0.5f, 0.51f, 0, 0, 0, 0}},
      {4, "X/Y Multi", "Kind|X|Y|LFO rate|LFO depth|LFO wave", {0, 0.5f, 0.5f, 0.61f, 0, 0}},
      {6, "Drive", "Drive|Crush|Level|Balance|Curve|Bias", {0.25f, 0, 1, 0.5f, 0, 0.5f}},
      {7, "Eight-band EQ", "80 Hz|160 Hz|375 Hz|750 Hz|1.5 kHz|3 kHz|6 kHz|12 kHz", {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f}},
      {8, "Compressor", "Threshold|Ratio|Attack|Release|Makeup|Hold|Auto level|Input|RMS", {0.499f, 0, 0.6f, 0.6f, 0.5001f, 0, 1, 0.5f, 0}},
      {9, "Filter", "Cutoff|Resonance|Mode|Slope", {0.7f, 0, 0, 0.5f}},
      {11, "Chorus", "Rate|Depth|Spread|Mix", {0.4f, 0.6f, 1, 0.6f}},
      {13, "Flanger", "Synced rate|Sync|Rate|Wave|Depth|Delay|Feedback|Invert feedback|Spread|Mix|Invert mix",
       {0.4f, 0, 0.55f, 0, 1, 0.25f, 0.75f, 1, 0, 1, 1}},
      {14, "Phaser", "Synced rate|Depth|Feedback|Centre|Mix|Sync|Rate|Wave|Spread", {0.11222f, 0.25f, 0.1f, 0.25f, 1, 1, 0, 0, 1}},
      {15, "Widener", "Amount|Colour|Focus|Haas|Balance", {0.7f, 0.52f, 0.75f, 0.5f, 0.5f}},
      {16, "Bounce Delay", "Time|Feedback|Mix|Tone|Routing|Input balance", {0.775f, 0.4f, 1, 0.5f, 0, 0.5f}},
      {18, "Tape Echo", "Time|Feedback|Offset|Mix", {0.6f, 0.6f, 0.5f, 0.4f}},
      {20, "Gain & Balance", "Gain|Balance", {0.73796f, 0.5f}},
      {24, "Tuner", "", {}},
      {26, "Analyser", "", {}},
      {27, "Gate", "Threshold|Hysteresis|Attack|Attack curve|Release|Release curve|Floor|Hold", {0, 0, 0.01f, 0, 0.25f, 1, 1, 0.25f}},
      {28, "Limiter", "Input|Output|Release|Ceiling", {0.5f, 0.5f, 0.2f, 1}},
      {29, "Beat Duck", "Depth|Attack|Curve|Length|Offset|Hold|Shape", {0.501f, 0.1f, 0.501f, 1, 0.5f, 0, 0}},
      {30, "Key EQ", "Band 1|Band 2|Band 3|Band 4|Band 5|Band 6|Band 7|Band 8|Key|Width",
       {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0, 0.6f}},
      {34, "Stereo Tools", "L/R delay|Balance|Width|Invert L/R|M/S delay|Invert M/S|Mode", {0.5f, 0.5f, 0.5f, 0, 0.5f, 0, 0}},
      {35, "Hall", "High cut|Low cut|Size|Decay|Diffusion|Damping|Dry|Early|Late|Side input|Pre-delay|Tempo pre-delay|Motion|Bass|Width|Motion rate|Crossover|Balance",
       {0.16f, 0.0187f, 0.5f, 0.068f, 1, 0.16f, 0.8f, 0.8f, 0.56f, 0, 0, 0, 0, 0.28f, 0.5f, 0.33f, 0.2405f, 0.5f}},
      {36, "Three-band Comp",
       "Master|Split 1|Split 2|Listen|Parallel|Low in|Low threshold|Low ratio|Low attack|Low release|Low out|Low state|Mid in|Mid threshold|Mid "
       "ratio|Mid attack|Mid release|Mid out|Mid state|High in|High threshold|High ratio|High attack|High release|High out|High state|Low "
       "width|Mid width|High width|Width mode",
       {0.5f, 0.3f, 0.7f, 0, 0, 0.5f, 1, 0, 0.3f, 0.3f, 0.5f, 0, 0.5f, 1, 0, 0.3f, 0.3f, 0.5f, 0, 0.5f, 1, 0, 0.3f, 0.3f, 0.5f, 0, 0.5f, 0.5f, 0.5f, 0}},
      {40, "Comb", "Source|Pitch|Feedback|Mix|Octave|Glide|Snap|Polarity|Skew|Octave note|Note", {0, 0.33f, 0.8f, 0.75f, 0.5f, 0.25f, 1, 0, 0.5f, 0.5f, 0.4f}},
      {41, "Shaper", "Curve|Auto level|X|Y|Drive|Output|Spread|Mix|High cut|Low cut|Bass|Mid freq|Mid|Treble|LFO wave|LFO sync|LFO synced rate|LFO rate|LFO to X|LFO to Y",
       {0, 0, 0.5f, 0.5f, 0, 0.5f, 0, 1, 1, 0, 0.5f, 0.5f, 0.5f, 0.5f, 0, 0, 0.5f, 0, 0, 0}},
      {42, "Tape Brake", "Stop time|Start time|Stop (sync)|Start (sync)|Running|Curve|Sync", {0.2f, 0.2f, 0.33333f, 0.33333f, 1, 0.5f, 0}},
      {43, "Wobble", "Slow rate|Slow (sync)|Slow depth|Fast rate|Fast (sync)|Fast depth|Sync|Drift rate|Drift (sync)|Drift",
       {0.184564f, 0.2f, 0.25f, 0.066818f, 0.1f, 0.25f, 0, 0.08952f, 0.8f, 0.25f}},
      {44, "Wide Bass", "Width|Split|Mono lows|Separation", {0, 0, 0, 0.5f}},
      {45, "Pitch Fix", "C|C#|D|D#|E|F|F#|G|G#|A|A#|B|Speed|-|-|Formants|Formant shift|Channel|Stability|Humanize|Snap|Mix|Sensitivity|Vibrato|Latency|Sibilants",
       {1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0, 0.5f, 0, 0, 0, 0.5f, 1, 0.5f, 0, 0, 1, 0.5f, 0, 0, 0}},
      {46, "Pulse Gain", "Rate|Synced rate|Upper|Lower|Phase|Stereo phase|Sync|Shape|Smooth|Skew|Width", {0.04547f, 0, 1, 0, 0, 0, 0, 0.5f, 1, 0.5f, 0.5f}},
  };
  return t;
}
const TypeDef* typeDef(int id) {
  for (const TypeDef& d : types())
    if (d.id == id) return &d;
  return nullptr;
}

}  // namespace

const char* pocketModuleName(int type) {
  if (type == 0) return "Empty";
  const TypeDef* d = typeDef(type);
  return d ? d->name : "";
}
void pocketModuleDefaults(int type, float* out) {
  for (int i = 0; i < kPkParams; ++i) out[i] = 0;
  out[0] = 1;
  if (const TypeDef* d = typeDef(type))
    for (size_t i = 0; i < d->defaults.size() && i + 1 < static_cast<size_t>(kPkParams); ++i) out[i + 1] = d->defaults[i];
}
int pocketModuleParamCount(int type) {
  const TypeDef* d = typeDef(type);
  return d ? std::min(kPkParams, 1 + static_cast<int>(d->defaults.size())) : 1;
}
const char* pocketParamName(int type, int index) {
  static thread_local std::string buf;
  if (index == 0) return "On";
  const TypeDef* d = typeDef(type);
  if (!d) return nullptr;
  const char* p = d->params;
  for (int k = 1; *p; ++k) {
    const char* e = std::strchr(p, '|');
    const size_t n = e ? static_cast<size_t>(e - p) : std::strlen(p);
    if (k == index) {
      buf.assign(p, n);
      return buf == "-" ? nullptr : buf.c_str();
    }
    if (!e) break;
    p = e + 1;
  }
  return nullptr;
}

void appendPocketInfo(std::vector<PluginInfo>& v) {
  PluginInfo p{"gl.pocketrack", "Pocket FX", "Multi FX", PluginKind::Effect, {}, false, {}};
  p.params.resize(PkCount);
  std::vector<std::string> names;
  for (int t = 0; t < kPkTypes; ++t) {
    const char* n = pocketModuleName(t);
    names.push_back(*n ? n : "-");
  }
  for (int s = 0; s < kPkSlots; ++s) {
    const std::string sl = "Slot " + std::to_string(s + 1) + " ";
    p.params[static_cast<size_t>(pkParam(s, PkType))] =
        ParamDesc{sl + "module", "", 0, kPkTypes - 1.0, s == 0 ? 18.0 : 0.0, ParamKind::Choice, ParamScale::Linear, names};
    float def[kPkParams];
    pocketModuleDefaults(s == 0 ? 18 : 0, def);
    for (int i = 0; i < kPkParams; ++i)
      p.params[static_cast<size_t>(pkParam(s, PkP0 + i))] =
          ParamDesc{sl + (i == 0 ? std::string("on") : "control " + std::to_string(i)), i == 0 ? "" : "%", 0, 1, def[i],
                    i == 0 ? ParamKind::Toggle : ParamKind::Continuous, ParamScale::Linear, {}};
    // K-538: shown as what they do (stored 0..1 as before): the post gain is 40 x v - 20 dB (pocket_dsp.cpp), the wet
    // balance a pan of the wet signal (0 left, 0.5 centred, 1 right).
    ParamDesc post{sl + "post gain", "dB", 0, 1, 0.5, ParamKind::Continuous, ParamScale::Linear, {}};
    post.dispScale = 40.0, post.dispOffset = -0.5;
    p.params[static_cast<size_t>(pkParam(s, PkPost))] = post;
    p.params[static_cast<size_t>(pkParam(s, PkMix))] = ParamDesc{sl + "mix", "%", 0, 1, 1, ParamKind::Continuous, ParamScale::Linear, {}};
    ParamDesc bal{sl + "wet balance", "pan", 0, 1, 0.5, ParamKind::Continuous, ParamScale::Linear, {}};
    bal.dispScale = 2.0, bal.dispOffset = -0.5;
    p.params[static_cast<size_t>(pkParam(s, PkPan))] = bal;
  }
  auto slot = [](int s, int type) {
    std::vector<std::pair<int, float>> v;
    float d[kPkParams];
    pocketModuleDefaults(type, d);
    v.push_back({pkParam(s, PkType), static_cast<float>(type)});
    for (int i = 0; i < kPkParams; ++i) v.push_back({pkParam(s, PkP0 + i), d[i]});
    return v;
  };
  auto join = [](std::vector<std::pair<int, float>> a, const std::vector<std::pair<int, float>>& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
  };
  auto tweak = [](std::vector<std::pair<int, float>> a, int k, float v) {
    a.push_back({k, v});
    return a;
  };
  p.presets = {
      {"Tape echo", {}},
      {"Chorus into hall", tweak(join(slot(0, 11), slot(1, 35)), pkParam(1, PkPost), 0.3875f)},
      {"Beat duck", tweak(slot(0, 29), pkParam(0, PkPost), 0.57f)},
      {"Warm drive + limiter", join(tweak(tweak(slot(0, 6), pkParam(0, PkP0 + 1), 0.45f), pkParam(0, PkPost), 0.2f), tweak(slot(1, 28), pkParam(1, PkPost), 0.325f))},
      {"Wobbly tape", join(slot(0, 43), slot(1, 18))},
      {"Filter sweep", tweak(tweak(slot(0, 9), pkParam(0, PkP0 + 1), 0.45f), pkParam(0, PkPost), 0.75f)},
  };
  // K-481: chains of up to four modules; controls are numbered from 1 as in the editor.
  struct Mod {
    int type;
    std::vector<std::pair<int, float>> ctl;
    float post, mix;
  };
  auto add = [&p, &slot](const char* name, const std::vector<Mod>& ms) {
    std::vector<std::pair<int, float>> v;
    for (size_t s = 0; s < ms.size(); ++s) {
      const int k = static_cast<int>(s);
      for (const auto& e : slot(k, ms[s].type)) v.push_back(e);
      for (const auto& c : ms[s].ctl) v.push_back({pkParam(k, PkP0 + c.first), c.second});
      if (ms[s].post != 0.5f) v.push_back({pkParam(k, PkPost), ms[s].post});
      if (ms[s].mix != 1) v.push_back({pkParam(k, PkMix), ms[s].mix});
    }
    p.presets.push_back({name, v});
  };
  add("Vocal chain", {{8, {{1, 0.4f}, {2, 0.4f}, {3, 0.45f}, {4, 0.5f}}, 0.5f, 1.0f}, {7, {{1, 0.42f}, {5, 0.55f}, {6, 0.58f}, {8, 0.6f}}, 0.5f, 1.0f}, {35, {{3, 0.35f}, {4, 0.05f}, {7, 0.85f}, {9, 0.3f}}, 0.2453f, 1.0f}});
  add("Drum bus glue", {{8, {{1, 0.36f}, {2, 0.3f}, {3, 0.75f}, {4, 0.4f}}, 0.5f, 1.0f}, {6, {{1, 0.12f}}, 0.5f, 1.0f}, {28, {}, 0.1857f, 1.0f}});
  add("Master polish", {{7, {{1, 0.56f}, {2, 0.53f}, {4, 0.47f}, {7, 0.54f}, {8, 0.57f}}, 0.5f, 1.0f}, {36, {}, 0.5f, 1.0f}, {44, {{2, 0.35f}, {3, 1.0f}}, 0.5f, 1.0f}, {28, {}, 0.5f, 1.0f}});
  add("Lo-fi radio", {{4, {{1, 0.45f}, {2, 0.42f}}, 0.5f, 1.0f}, {4, {{1, 0.3f}, {2, 0.62f}, {3, 0.2f}}, 0.5f, 1.0f}, {6, {{2, 0.45f}}, 0.221f, 1.0f}});
  add("Dub echo", {{18, {{1, 0.72f}, {2, 0.72f}, {4, 0.45f}}, 0.5f, 1.0f}, {9, {{1, 0.58f}, {2, 0.2f}}, 0.5f, 1.0f}, {35, {{3, 0.3f}, {9, 0.3f}}, 0.5645f, 1.0f}});
  add("Ping-pong eighths", {{16, {{1, 0.5f}, {2, 0.45f}, {3, 0.35f}, {5, 1.0f}}, 0.5f, 1.0f}});
  add("Tremolo pulse", {{46, {{2, 0.3f}, {4, 0.3f}, {7, 1.0f}}, 0.5825f, 1.0f}});
  add("Gated stutter", {{46, {{2, 0.45f}, {4, 0.0f}, {7, 1.0f}, {8, 0.0f}, {9, 0.1f}}, 0.573f, 1.0f}});
  add("Auto pan eighths", {{4, {{1, 0.88f}, {2, 0.5f}, {4, 0.4f}, {5, 0.9f}}, 0.6028f, 1.0f}});
  add("Wide stereo", {{34, {{3, 0.72f}, {2, 0.5f}}, 0.5f, 1.0f}, {44, {{1, 0.5f}, {2, 0.3f}}, 0.4502f, 1.0f}});
  add("Mono bass tidy", {{44, {{2, 0.4f}, {3, 1.0f}}, 0.5f, 1.0f}, {3, {{1, 0.45f}, {5, 0.52f}}, 0.5288f, 1.0f}});
  add("Big room hall", {{35, {{3, 0.85f}, {4, 0.4f}, {7, 0.7f}, {9, 0.7f}}, 0.4f, 1.0f}});
  add("Small room", {{35, {{3, 0.2f}, {4, 0.02f}, {8, 0.9f}, {9, 0.3f}}, 0.4785f, 1.0f}});
  add("Shimmer wash", {{11, {{1, 0.3f}, {2, 0.8f}}, 0.5f, 1.0f}, {13, {{3, 0.25f}, {7, 0.5f}, {10, 0.5f}}, 0.5f, 1.0f}, {35, {{3, 0.9f}, {4, 0.55f}, {9, 0.75f}}, 0.367f, 1.0f}});
  add("Jet flange", {{13, {{3, 0.3f}, {5, 1.0f}, {7, 0.88f}}, 0.5142f, 1.0f}});
  add("Slow phase", {{14, {{2, 0.5f}, {5, 0.5f}, {6, 0.0f}, {7, 0.2f}}, 0.4923f, 1.0f}});
  add("Metal comb", {{40, {{2, 0.5f}, {3, 0.9f}, {4, 0.6f}}, 0.3678f, 1.0f}});
  add("Fuzz box", {{6, {{1, 0.85f}, {5, 0.4f}}, 0.5f, 1.0f}, {9, {{1, 0.65f}}, 0.5f, 1.0f}, {28, {}, 0.105f, 1.0f}});
  add("Bit crush", {{6, {{2, 0.7f}, {3, 0.8f}}, 0.2908f, 1.0f}});
  add("Tape warble", {{43, {{3, 0.6f}, {6, 0.35f}}, 0.5f, 1.0f}, {6, {{1, 0.15f}}, 0.5f, 1.0f}, {4, {{1, 0.3f}, {2, 0.7f}}, 0.29f, 1.0f}});
  add("Telephone", {{4, {{1, 0.45f}, {2, 0.5f}}, 0.5f, 1.0f}, {4, {{1, 0.3f}, {2, 0.62f}, {3, 0.3f}}, 0.5f, 1.0f}, {6, {{1, 0.4f}}, 0.1192f, 1.0f}});
  add("Tight gate", {{27, {{1, 0.35f}, {8, 0.1f}}, 0.5f, 1.0f}, {8, {{1, 0.4f}, {2, 0.35f}}, 0.5f, 1.0f}, {28, {}, 0.3367f, 1.0f}});
  add("Drum punch", {{8, {{1, 0.35f}, {2, 0.6f}, {3, 0.8f}, {4, 0.35f}}, 0.5f, 1.0f}, {3, {{1, 0.56f}, {9, 0.55f}}, 0.5f, 1.0f}, {28, {}, 0.233f, 1.0f}});
  add("Parallel crush", {{6, {{1, 0.8f}}, 0.5f, 0.4f}, {8, {{1, 0.4f}, {2, 0.4f}}, 0.5f, 1.0f}, {28, {}, 0.0973f, 1.0f}});
  add("Resonant sweep", {{9, {{1, 0.5f}, {2, 0.8f}}, 0.5f, 1.0f}, {14, {{2, 0.6f}, {3, 0.4f}}, 0.46f, 1.0f}});
  add("Air and sheen", {{7, {{1, 0.55f}, {7, 0.6f}, {8, 0.65f}}, 0.5f, 1.0f}, {8, {{1, 0.45f}, {2, 0.2f}}, 0.3992f, 1.0f}});
  p.editorWidth = 800;
  p.ownTitleBand = true;
  v.push_back(p);
}

}  // namespace gl::packs::dynamics
