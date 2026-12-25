// Gridline - K-541 Furrow (gl.furrow): the catalogue entry.
//
// An automation clip holds a place on a parameter's travel, 0..1. A list that grew, even at its end, would move the
// automation of all its other choices: the lists here are final, a further choice needs a parameter of its own.
//
#include "../../core/Lfo.h"
#include "../Packs.h"
#include "furrow_mod.h"

namespace gl::packs::furrow {

namespace {

ParamDesc num(const std::string& n, const char* u, double mn, double mx, double d, ParamScale s = ParamScale::Linear) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, s, {}};
}
ParamDesc hz(const std::string& n, double mn, double mx, double d) { return num(n, "Hz", mn, mx, d, ParamScale::Log); }
ParamDesc ms(const std::string& n, double mn, double mx, double d) { return num(n, "ms", mn, mx, d, ParamScale::Log); }
ParamDesc pct(const std::string& n, double d, double mn = 0, double mx = 1) { return num(n, "%", mn, mx, d); }
ParamDesc db(const std::string& n, double mn, double mx, double d) { return num(n, "dB", mn, mx, d); }
ParamDesc tog(const std::string& n, double d) { return ParamDesc{n, "", 0, 1, d, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc pick(const std::string& n, std::vector<std::string> c, double d) {
  const double mx = static_cast<double>(c.size() - 1);
  return ParamDesc{n, "", 0, mx, d, ParamKind::Choice, ParamScale::Linear, std::move(c)};
}

const std::vector<std::string>& notes() {
  static const std::vector<std::string> n(lfo::kRateNames, lfo::kRateNames + lfo::kRateCount);
  return n;
}
const std::vector<std::string> kFeels = {"Straight", "Dotted", "Triplet"};
const std::vector<std::string> kRestarts = {"Free", "Song", "On hits", "MIDI notes"};

// "Filter > Drive > Span > EQ" and the other 23 orders, in lexicographic order.
std::vector<std::string> orders() {
  static const char* const names[4] = {"Filter", "Drive", "Span", "EQ"};
  std::vector<std::string> out;
  for (int a = 0; a < 4; ++a)
    for (int b = 0; b < 4; ++b)
      for (int c = 0; c < 4; ++c) {
        if (a == b || a == c || b == c) continue;
        out.push_back(std::string(names[a]) + " > " + names[b] + " > " + names[c] + " > " + names[6 - a - b - c]);
      }
  return out;
}

// A preset's LFO shapes and links.
std::string moves(std::vector<ModLink> links, std::vector<LfoPoint> first = {}, std::vector<LfoPoint> second = {}) {
  ModData m;
  m.points[0] = std::move(first), m.points[1] = std::move(second);
  for (size_t i = 0; i < links.size(); ++i) links[i].id = static_cast<int>(i) + 1;
  m.links = std::move(links);
  return writeMod(m);
}

// Six ideas; every one says all it needs, the rest is as in a new Furrow.
std::vector<PluginInfo::Preset> presets() {
  const auto L = [](int lfo, LfoField f) { return lfoParam(lfo, f); };
  const std::vector<LfoPoint> lattice = {{0, -0.6f, 0.2f, 0}, {0.22f, 0.9f, -0.3f, 0}, {0.45f, 0.1f, 0.2f, 0}, {0.6f, 0.55f, 0, 0}, {0.8f, -0.9f, 0.3f, 0}, {1, -0.6f, 0, 0}};
  const std::vector<LfoPoint> triangle = {{0, -1, 0, 0}, {0.5f, 1, 0, 0}, {1, -1, 0, 0}};
  return {
      {"Slow Lattice", {{FwLayers, 1}, {FwSpread, 0.25f}, {FwStereo, 0.15f}, {FwOffset, 0.8f}, {FwLowOn, 1}, {FwOut, 2}, {L(0, LfNote), 2}}, moves({{1, 0, FwFocus, 0.12f, false}}, lattice), "Subtle"},
      {"Glass Ladder", {{FwRate, 0.6f}, {FwCount, 20}, {FwSharp, 6}, {FwSpacing, 0.3f}, {FwStereo, 0.2f}, {FwFbOn, 1}, {FwFbAmount, 0.35f}, {FwFbTime, 3}, {FwEqOn, 1}, {FwEqHiGain, 3}}, moves({}), "Creative"},
      {"Spiral Stair", {{FwMode, 1}, {FwClock, 1}, {FwNote, 2}, {FwDirection, 1}, {FwRestart, RestartSong}, {FwCount, 6}, {FwSkew, 120}, {FwLayers, 2}, {FwSpread, 0.4f}, {FwMix, 0.8f}, {FwOut, 1}}, moves({}), "Creative"},
      {"Comb Rain",
       {{FwClock, 1}, {FwNote, 6}, {FwRestart, RestartHits}, {FwOffset, 2.4f}, {FwFbOn, 1}, {FwFbAmount, 0.7f}, {FwFbTime, 9}, {FwFbDamp, 0.4f}, {FwFbCeiling, -6}, {FwLowOn, 1}, {FwOut, 0.7f}},
       moves({}), "Creative"},
      {"Hollow Choir",
       {{FwCount, 4}, {FwSharp, 0.9f}, {FwPinch, -0.4f}, {FwFocus, 700}, {FwRate, 0.12f}, {FwStereo, 0.25f}, {FwFiOn, 1}, {FwFiType, 1}, {FwFiCutoff, 1200}, {FwFiReso, 0.3f}, {FwFiMix, 0.45f},
        {FwSpOn, 1}, {FwSpLift, 0.3f}, {FwOut, 3.85f}, {L(1, LfNote), 1}},
       moves({{1, 1, FwFocus, 0.2f, false}}, {}, triangle), "Vocals"},
      {"Tape Ghost",
       {{FwRate, -0.08f}, {FwCount, 3}, {FwLayers, 1}, {FwSpread, 0.15f}, {FwDrOn, 1}, {FwDrType, 5}, {FwDrDrive, 9}, {FwLowOn, 1}, {FwLowFreq, 90}, {FwOut, -1}, {L(0, LfNote), 3}, {L(0, LfSmooth), 120}},
       moves({{1, 0, FwRate, 0.12f, false}}), "Creative"},
  };
}

}  // namespace

void appendInfos(std::vector<PluginInfo>& v) {
  PluginInfo p{"gl.furrow", "Furrow", "Filter", PluginKind::Effect, {}, false, {}};
  p.params.resize(FwParamCount);
  auto& q = p.params;
  q[FwMode] = pick("Motion", {"Glide", "Shift"}, 0);
  q[FwRate] = num("Rate", "Hz", -20, 20, -0.25, ParamScale::Cubic);
  q[FwClock] = pick("Clock", {"Hz", "Note"}, 0);
  q[FwNote] = pick("Note", notes(), 3);
  q[FwFeel] = pick("Feel", kFeels, 0);
  q[FwDirection] = pick("Direction", {"Down", "Up"}, 0);
  q[FwRestart] = pick("Restart", kRestarts, RestartFree);
  q[FwPhase] = num("Phase", "deg", 0, 360, 0);
  q[FwStereo] = pct("Stereo", 0);
  q[FwCount] = num("Notches", "", 0, 32, 8);
  q[FwFocus] = hz("Focus", 20, 20000, 900);
  q[FwPinch] = pct("Pinch", 0.35, -1, 1);
  q[FwSharp] = num("Sharpness", "", 0.5, 10, 1.6, ParamScale::Log);
  q[FwSpacing] = pct("Spacing", 0);
  q[FwSkew] = num("Skew", "Hz", -2000, 2000, 0, ParamScale::Cubic);
  q[FwOffset] = num("Offset", "ms", -10, 10, 0, ParamScale::Cubic);
  q[FwLayers] = pick("Layers", {"\u00d71", "\u00d72", "\u00d73", "\u00d74"}, 0);
  q[FwSpread] = pct("Spread", 0);
  q[FwFbOn] = tog("Feedback", 0);
  q[FwFbAmount] = pct("Feedback amount", 0.4, 0, 0.995);
  q[FwFbTime] = ms("Feedback time", 0.1, 250, 6);
  q[FwFbDamp] = pct("Feedback damp", 0.2);
  q[FwFbPolarity] = pick("Feedback polarity", {"Normal", "Invert"}, 0);
  q[FwFbClip] = tog("Feedback soft clip", 1);
  q[FwFbCeiling] = db("Feedback ceiling", -24, 0, -3);
  q[FwFbDc] = tog("Feedback DC filter", 1);
  q[FwLowOn] = tog("Keep lows", 0);
  q[FwLowFreq] = hz("Low edge", 20, 2000, 120);
  q[FwHighOn] = tog("Keep highs", 0);
  q[FwHighFreq] = hz("High edge", 1000, 20000, 8000);
  q[FwScope] = pick("Kept bands bypass", {"Notches only", "Notches and effects"}, 0);
  q[FwSlope] = pick("Edge slope", {"12 dB/oct", "24 dB/oct"}, 0);
  q[FwWet] = db("Wet", -24, 12, 0);
  q[FwMix] = pct("Mix", 1);
  q[FwAuto] = tog("Auto level", 1);
  q[FwOut] = db("Output", -24, 12, 0);

  q[FwOrder] = pick("Effect order", orders(), 0);
  q[FwFiOn] = tog("Filter", 0);
  q[FwFiType] = pick("Filter type", {"Low", "Band", "High", "Notch", "Howl"}, 0);
  q[FwFiCutoff] = hz("Filter cutoff", 20, 20000, 2000);
  q[FwFiReso] = pct("Filter resonance", 0.2);
  q[FwFiDrive] = db("Filter drive", 0, 24, 0);
  q[FwFiTrack] = pct("Filter key track", 0);
  q[FwFiSpread] = num("Filter spread", "st", -12, 12, 0);
  q[FwFiMix] = pct("Filter mix", 1);
  q[FwDrOn] = tog("Drive", 0);
  q[FwDrType] = pick("Drive type", {"Soft", "Valve", "Edge", "Fold", "Rectify", "Tape", "Bits"}, 0);
  q[FwDrDrive] = db("Drive amount", 0, 36, 6);
  q[FwDrTone] = db("Drive tone", -6, 6, 0);
  q[FwDrBias] = pct("Drive bias", 0, -1, 1);
  q[FwDrHq] = tog("Drive oversampling", 1);
  q[FwDrOut] = db("Drive output", -24, 12, 0);
  q[FwDrMix] = pct("Drive mix", 1);
  q[FwSpOn] = tog("Span", 0);
  q[FwSpLowX] = hz("Span low split", 40, 1000, 200);
  q[FwSpHighX] = hz("Span high split", 1000, 12000, 3000);
  q[FwSpDepth] = pct("Span depth", 0.5);
  q[FwSpLift] = pct("Span lift", 0.4);
  q[FwSpTame] = pct("Span tame", 0.4);
  q[FwSpSpeed] = pct("Span speed", 0.5);
  q[FwSpOut] = db("Span output", -24, 12, 0);
  q[FwSpMix] = pct("Span mix", 1);
  q[FwEqOn] = tog("EQ", 0);
  q[FwEqLoFreq] = hz("Low shelf frequency", 20, 1000, 120);
  q[FwEqLoGain] = db("Low shelf gain", -18, 18, 0);
  q[FwEqBellFreq] = hz("Bell frequency", 100, 10000, 1000);
  q[FwEqBellGain] = db("Bell gain", -18, 18, 0);
  q[FwEqBellQ] = num("Bell Q", "", 0.3, 6, 1, ParamScale::Log);
  q[FwEqHiFreq] = hz("High shelf frequency", 1000, 20000, 8000);
  q[FwEqHiGain] = db("High shelf gain", -18, 18, 0);
  q[FwEqOut] = db("EQ output", -24, 12, 0);

  q[FwTrSource] = pick("Trigger source", {"Input", "Sidechain", "MIDI"}, 0);
  q[FwTrSens] = pct("Trigger sensitivity", 0.5);
  q[FwTrAttack] = ms("Trigger attack", 0.1, 30, 2);
  q[FwTrRelease] = ms("Trigger release", 5, 500, 80);
  q[FwTrHold] = ms("Trigger hold", 10, 1000, 60);
  q[FwTrFollow] = tog("Focus follows notes", 0);

  for (int i = 0; i < kLfos; ++i) {
    const std::string n = "LFO " + std::to_string(i + 1);
    q[static_cast<size_t>(lfoParam(i, LfOn))] = tog(n, 1);
    q[static_cast<size_t>(lfoParam(i, LfClock))] = pick(n + " clock", {"Hz", "Note"}, 1);
    q[static_cast<size_t>(lfoParam(i, LfRate))] = hz(n + " rate", 0.01, 40, 1);
    q[static_cast<size_t>(lfoParam(i, LfNote))] = pick(n + " note", notes(), 5);
    q[static_cast<size_t>(lfoParam(i, LfFeel))] = pick(n + " feel", kFeels, 0);
    q[static_cast<size_t>(lfoParam(i, LfPhase))] = num(n + " phase", "deg", 0, 360, 0);
    q[static_cast<size_t>(lfoParam(i, LfOffset))] = pct(n + " offset", 0, -1, 1);
    q[static_cast<size_t>(lfoParam(i, LfSmooth))] = num(n + " smooth", "ms", 0, 500, 0, ParamScale::Curve501);
    q[static_cast<size_t>(lfoParam(i, LfRestart))] = pick(n + " restart", kRestarts, RestartSong);
    q[static_cast<size_t>(lfoParam(i, LfPlay))] = pick(n + " play", {"Loop", "Once"}, 0);
  }
  p.midiInput = true;
  p.editorWidth = 880;
  p.editorMinWidth = 600;
  p.defaultData = "{\"v\":1}";  // (so that a preset without LFO data clears what is there, instead of keeping it)
  p.presets = presets();
  v.push_back(std::move(p));
}

}  // namespace gl::packs::furrow
