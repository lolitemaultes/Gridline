// Gridline — "synths" pack: Matrix FM catalogue entry (parameters, presets).
#include <initializer_list>
#include <string>
#include <utility>
#include "../Packs.h"
#include "matrixfm.h"

namespace gl::packs::synths {

namespace {

using namespace mfm;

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
ParamDesc steps(const std::string& n, double mn, double mx, double d) {
  return ParamDesc{n, "", mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}

const char* const kRate = "Hz ";

std::string unitName(int u) {
  if (u < kOps) return "Op " + std::to_string(u + 1);
  if (u < kOps + kFilters) return "Filter " + std::to_string(u - kOps + 1);
  return "Main";
}
std::string artName(int u, int a) {
  const char* t = u < kOps ? kOpArtNames[a] : u < kOps + kFilters ? kFltArtNames[a] : kMainArtNames[a];
  return unitName(u) + " " + t + " ";
}

void artParams(std::vector<ParamDesc>& q, int u) {
  for (int a = 0; a < unitArts(u); ++a) {
    const std::string n = artName(u, a);
    q[static_cast<size_t>(art(u, a, AfEnvOn))] = tog(n + "envelope", 0);
    q[static_cast<size_t>(art(u, a, AfLfoOn))] = tog(n + "LFO", 0);
    q[static_cast<size_t>(art(u, a, AfAmount))] = lin(n + "depth", "%", -1, 1, 1);
    q[static_cast<size_t>(art(u, a, AfLfoAmt))] = lin(n + "LFO depth", "%", 0, 1, 1);
    q[static_cast<size_t>(art(u, a, AfAtt))] = lin(n + "attack scale", "x", 0, 2, 1);
    q[static_cast<size_t>(art(u, a, AfDec))] = lin(n + "decay scale", "x", 0, 2, 1);
    q[static_cast<size_t>(art(u, a, AfSus))] = lin(n + "sustain offset", "%", -1, 1, 0);
    q[static_cast<size_t>(art(u, a, AfRel))] = lin(n + "release scale", "x", 0, 2, 1);
    q[static_cast<size_t>(art(u, a, AfLfoSpeed))] = lg(n + "LFO speed", kRate, 0.01, 50, 2);
    q[static_cast<size_t>(art(u, a, AfLfoSkew))] = lin(n + "LFO skew", "%", -1, 1, 0);
    q[static_cast<size_t>(art(u, a, AfTempo))] = tog(n + "LFO tempo sync", 0);
    q[static_cast<size_t>(art(u, a, AfLfoGlobal))] = tog(n + "LFO global", 0);
  }
}

using Values = std::vector<std::pair<int, float>>;

}  // namespace

PluginInfo matrixFmInfo() {
  PluginInfo p{"gl.matrixfm", "Lattice", "Synth", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(kParamCountAll);
  for (int i = 0; i < kParamCount; ++i) q[static_cast<size_t>(i)] = lin("Reserved", "", 0, 1, 0);
  q[MModel] = ch("Engine", {"Legacy", "Reference"}, 0);  // imported patches select the reference model
  p.legacyModelParam = MModel;
  q[MVolume] = lin("Master volume", "%", 0, 1.25, 1);
  q[MLfoLevel] = lin("Master LFO level", "%", -1, 1, 1);
  q[MPitch] = lin("Master pitch", "st", -24, 24, 0);
  q[MVolA] = lin("Volume attack scale", "x", 0, 2, 1);
  q[MVolD] = lin("Volume decay scale", "x", 0, 2, 1);
  q[MVolS] = lin("Volume sustain offset", "%", -1, 1, 0);
  q[MVolR] = lin("Volume release scale", "x", 0, 2, 1);
  q[MFltA] = lin("Filter attack scale", "x", 0, 2, 1);
  q[MFltD] = lin("Filter decay scale", "x", 0, 2, 1);
  q[MFltS] = lin("Filter sustain offset", "%", -1, 1, 0);
  q[MFltR] = lin("Filter release scale", "x", 0, 2, 1);
  q[MUniOrder] = steps("Unison voices", 1, 9, 1);
  q[MUniPan] = lin("Unison spread", "%", 0, 1, 1);
  q[MUniVol] = lin("Unison volume", "%", 0.125, 1, 0.78125);
  q[MUniPitch] = lin("Unison detune", "%", 0, 1, 0.5);
  q[MUniSub] = lin("Unison sub level", "%", 0, 0.75, 0);
  q[MUniPhase] = lin("Unison phase", "%", 0, 1, 0.125);
  q[MUniEnv] = lin("Unison envelope variation", "%", 0, 1.5, 0);
  q[MModX] = lin("Mod X", "%", 0, 1, 0.5);
  q[MModY] = lin("Mod Y", "%", 0, 1, 0.5);
  q[MPorta] = tog("Portamento", 0);
  q[MPortaTime] = lg("Portamento time", "s", 0.001, 2, 0.08);
  q[MVoices] = steps("Polyphony", 1, 32, 16);
  q[MMonoKey] = tog("One voice per key", 0);
  q[MGlobalPitch] = tog("Op 1 pitch articulator is global", 0);
  q[MSoften] = lin("Soften low velocities", "%", 0, 1, 0);
  q[MCenter] = tog("Remove DC offset", 0);
  q[MGibbs] = tog("Attenuate ringing", 0);
  q[MRandom] = tog("Randomness", 1);
  q[MSmooth] = tog("Smooth modulation", 0);
  q[MEqTarget] = ch("EQ target", {"Off", "Out + FX", "Out", "FX"}, 0);
  for (int b = 0; b < 3; ++b) {
    const std::string n = "EQ " + std::to_string(b + 1) + " ";
    q[static_cast<size_t>(eq(b, 0))] = ch(n + "type", {"Low shelf", "Peaking", "High shelf"}, b);
    q[static_cast<size_t>(eq(b, 1))] = lg(n + "frequency", "Hz", 20, 20000, b == 0 ? 120 : b == 1 ? 1000 : 6000);
    q[static_cast<size_t>(eq(b, 2))] = lin(n + "bandwidth", "oct", 0.1, 4, 1);
    q[static_cast<size_t>(eq(b, 3))] = lin(n + "gain", "dB", -18, 18, 0);
  }
  q[FxPan] = lin("Effects pan", "pan", -1, 1, 0);
  q[ChOrder] = steps("Chorus voices", 0, 9, 0);
  q[ChDepth] = lin("Chorus depth", "%", 0, 1, 0.5);
  q[ChSpeed] = lin("Chorus speed", "%", 0, 1, 0.75);
  q[ChDelay] = lin("Chorus delay", "%", 0, 1, 0.0625);
  q[ChSpread] = lin("Chorus spread", "%", 0, 1, 1);
  q[ChCross] = lin("Chorus cross", "%", -1, 1, -0.25);
  q[ChVol] = lin("Chorus volume", "%", -1, 1, 1);
  q[DlSerial] = tog("Delays in series", 0);
  for (int d = 0; d < 3; ++d) {
    const std::string n = "Delay " + std::to_string(d + 1) + " ";
    q[static_cast<size_t>(dly(d, 0))] = tog(n + "on", 0);
    q[static_cast<size_t>(dly(d, 1))] = ch(n + "feedback mode", {"Normal", "Inverted", "Ping-pong"}, 0);
    q[static_cast<size_t>(dly(d, 2))] = lin(n + "feedback", "%", 0, 0.99, 0.5);
    q[static_cast<size_t>(dly(d, 3))] = lin(n + "time", "beats", 0.01, 4, 0.75);
    q[static_cast<size_t>(dly(d, 4))] = lin(n + "stereo offset", "%", -1, 1, 0);
    q[static_cast<size_t>(dly(d, 5))] = lin(n + "volume", "%", -1, 1, 0.5);
    q[static_cast<size_t>(dly(d, 6))] = tog(n + "tempo sync", 1);
  }
  q[RvOn] = tog("Reverb", 0);
  q[RvVol] = lin("Reverb wet", "%", -1, 1, 0.2);
  q[RvHighDamp] = lg("Reverb high damping", "Hz", 500, 22000, 4000);
  q[RvDecay] = lg("Reverb decay", "s", 0.1, 20, 1.5);
  q[RvDiff] = lin("Reverb diffusion", "%", 0, 1, 1);
  q[RvRoom] = lin("Reverb room size", "%", 0.01, 1, 0.4);
  q[RvPreDelay] = lin("Reverb predelay", "s", 0, 0.5, 0);
  q[RvHighCut] = lg("Reverb high cut", "Hz", 500, 22000, 4000);
  q[RvLowCut] = lg("Reverb low cut", "Hz", 19, 3000, 75);
  q[RvColor] = ch("Reverb colour", {"Brighter", "Bright", "Flat", "Warm", "Warmer"}, 2);
  q[RvTempo] = tog("Reverb tempo predelay", 0);
  artParams(q, kUnits - 1);
  for (int r = 0; r < kRows; ++r)
    for (int c = 0; c < kCols; ++c) {
      const std::string row = r < kOps ? "op " + std::to_string(r + 1) : "filter " + std::to_string(r - kOps + 1);
      const std::string col = c < kOps ? "op " + std::to_string(c + 1) : c == kColPan ? "pan" : c == kColFx ? "effects" : "output";
      std::string nf, nr;
      if (c < kOps && r < kOps) {
        nf = "Matrix FM op " + std::to_string(c + 1) + " to " + row;
        nr = "Matrix RM op " + std::to_string(c + 1) + " to " + row;
      } else if (c < kOps) {
        nf = "Matrix op " + std::to_string(c + 1) + " to " + row;
        nr = "Matrix RM (unused) " + row + " " + col;
      } else {
        nf = "Matrix " + row + " " + col;
        nr = "Matrix RM " + row + " " + col;
      }
      q[static_cast<size_t>(fm(r, c))] = lin(nf, "%", -1, 1, 0);
      q[static_cast<size_t>(rm(r, c))] = lin(nr, "%", -1, 1, 0);
      q[static_cast<size_t>(rm(r, c))].hidden = r >= kOps || c >= kOps;  // K-535: ring modulation joins operators only
    }
  for (int k = 0; k < kOps; ++k) {
    const std::string n = "Op " + std::to_string(k + 1) + " ";
    q[static_cast<size_t>(op(k, OpPhase))] = lin(n + "start phase", "%", 0, 1, 0);
    q[static_cast<size_t>(op(k, OpVol))] = lin(n + "volume", "%", -1, 1, 1);
    q[static_cast<size_t>(op(k, OpPitchRange))] = lin(n + "pitch envelope range", "st", 0, 48, 12);
    q[static_cast<size_t>(op(k, OpRatio))] = lin(n + "ratio", "x", 0, 32, 1);
    q[static_cast<size_t>(op(k, OpFreq))] = lin(n + "frequency offset", "Hz", -5000, 5000, 0);
    q[static_cast<size_t>(op(k, OpNoise))] = lin(n + "noise", "%", 0, 1, 0);
    q[static_cast<size_t>(op(k, OpShape))] = lin(n + "shape", "%", 0, 2, 0);
    q[static_cast<size_t>(op(k, OpTension))] = lin(n + "tension", "%", -1, 1, 0);
    q[static_cast<size_t>(op(k, OpSkew))] = lin(n + "skew", "%", 0, 1, 0);
    q[static_cast<size_t>(op(k, OpSine))] = lin(n + "sine shaper", "%", 0, 1, 0);
    q[static_cast<size_t>(op(k, OpFilter))] = lin(n + "pre-filter", "%", 0, 1, 1);
    q[static_cast<size_t>(op(k, OpHalf))] = tog(n + "half wave", 0);
    q[static_cast<size_t>(op(k, OpEven))] = tog(n + "even cycles silent", 0);
    q[static_cast<size_t>(op(k, OpAbs))] = tog(n + "absolute", 0);
    q[static_cast<size_t>(op(k, OpGlobal))] = tog(n + "free-running phase", 0);
    q[static_cast<size_t>(op(k, OpCenter))] = tog(n + "remove DC", 0);
    q[static_cast<size_t>(op(k, OpDeclick))] = tog(n + "declick", 0);
    q[static_cast<size_t>(op(k, OpPluck))] = tog(n + "plucked", 0);
    q[static_cast<size_t>(op(k, OpBandLimit))] = tog(n + "band limit", 1);
    artParams(q, k);
  }
  std::vector<std::string> types(kFltTypeNames, kFltTypeNames + kFltTypes), modes(kFltModeNames, kFltModeNames + kFltModes);
  for (int j = 0; j < kFilters; ++j) {
    const std::string n = "Filter " + std::to_string(j + 1) + " ";
    q[static_cast<size_t>(flt(j, FlMode))] = ch(n + "mode", modes, FmX1);
    q[static_cast<size_t>(flt(j, FlType))] = ch(n + "type", types, FtLp);
    q[static_cast<size_t>(flt(j, FlEnv))] = lin(n + "cutoff articulator amount", "x", 0, 2, 1);
    q[static_cast<size_t>(flt(j, FlCut))] = lin(n + "cutoff", "%", 0, 1, 0.5);
    q[static_cast<size_t>(flt(j, FlRes))] = lin(n + "resonance", "%", 0, 1, 0);
    q[static_cast<size_t>(flt(j, FlLow))] = lin(n + "low / gain / drive", "%", 0, 1, 1);
    q[static_cast<size_t>(flt(j, FlBand))] = lin(n + "band", "%", 0, 1, 0);
    q[static_cast<size_t>(flt(j, FlHigh))] = lin(n + "high", "%", 0, 1, 0);
    q[static_cast<size_t>(flt(j, FlWsAmp))] = lin(n + "shaper pre-amp", "%", 0.5, 1.5, 1);
    q[static_cast<size_t>(flt(j, FlWsMix))] = lin(n + "shaper mix", "%", 0, 1, 1);
    q[static_cast<size_t>(flt(j, FlNext))] = lin(n + "to next filter", "%", -1, 1, 0);
    q[static_cast<size_t>(flt(j, FlHq))] = tog(n + "oversample", 0);
    q[static_cast<size_t>(flt(j, FlFlat))] = tog(n + "alternate resonance", 0);
    q[static_cast<size_t>(flt(j, FlWsOn))] = tog(n + "shaper on", 0);
    q[static_cast<size_t>(flt(j, FlWsBipolar))] = tog(n + "shaper bipolar", 0);
    artParams(q, kOps + j);
  }
  // Defaults: operator 1 to the output, the main volume envelope on.
  const int M = kUnits - 1;
  q[static_cast<size_t>(fm(0, kColOut))].def = 1;
  q[static_cast<size_t>(art(M, MaVol, AfEnvOn))].def = 1;

  auto P = [&](const char* name, Values v) { p.presets.push_back({name, std::move(v)}); };
  auto envOn = [](int u, int a) { return std::pair<int, float>{art(u, a, AfEnvOn), 1.f}; };
  // Two-operator electric piano: op 2 (x14) strikes op 1; op 3 + op 4 add a soft body.
  P("Tine Keys", {{op(1, OpRatio), 14}, {fm(0, 1), 0.22f}, envOn(1, OaVol), {art(1, OaVol, AfDec), 0.8f}, {art(1, OaVol, AfSus), -0.65f},
                  {fm(2, kColOut), 0.5f}, {op(2, OpRatio), 1}, {fm(2, 3), 0.12f}, {op(3, OpRatio), 1}, {fm(0, kColOut), 0.8f},
                  {art(M, MaVol, AfDec), 1.3f}, {art(M, MaVol, AfSus), -0.6f}, {art(M, MaVol, AfRel), 1.15f}, {MVolume, 0.25f}});
  // FM bass with a decaying index and feedback.
  P("Fold Bass", {{op(1, OpRatio), 1}, {fm(0, 1), 0.45f}, {fm(1, 1), 0.2f}, envOn(1, OaVol), {art(1, OaVol, AfDec), 0.85f},
                  {art(1, OaVol, AfSus), -0.6f}, {MPitch, -12}, {MPorta, 1}, {MVoices, 1}, {art(M, MaVol, AfRel), 0.85f},
                  {MCenter, 1}});  // K-481: its own DC switch on (the folded wave sat 1.2 % off centre)
  // Bell: inharmonic ratio, long decay.
  P("Glass Bell", {{op(1, OpRatio), 3.5f}, {fm(0, 1), 0.3f}, envOn(1, OaVol), {art(1, OaVol, AfDec), 1.3f}, {art(1, OaVol, AfSus), -0.7f},
                   {op(2, OpRatio), 2}, {op(2, OpFreq), 1.5f}, {fm(2, kColOut), 0.35f}, {art(M, MaVol, AfDec), 1.45f},
                   {art(M, MaVol, AfSus), -0.7f}, {art(M, MaVol, AfRel), 1.3f}, {fm(0, kColFx), 0.5f}, {RvOn, 1}, {RvVol, 0.4f}, {MVolume, 0.15f}});
  // Subtractive: saw through filter 1, cutoff articulator envelope.
  P("Saw Filter Lead", {{op(0, OpShape), 1}, {fm(0, kColOut), 0}, {fm(6, 0), 1}, {fm(6, kColOut), 1}, {flt(0, FlType), FtLp},
                        {flt(0, FlMode), FmX2}, {flt(0, FlCut), 0.55f}, {flt(0, FlRes), 0.35f}, {flt(0, FlEnv), 0.8f},
                        envOn(kOps, FaCut), {MUniOrder, 3}, {MUniPitch, 0.35f}, {MVolume, 0.8f}});
  // Pad: two detuned saws, slow attack, chorus and reverb.
  P("Wide Pad", {{op(0, OpShape), 1}, {op(1, OpShape), 1}, {op(1, OpFreq), 0.7f}, {fm(1, kColOut), 0.8f}, {fm(0, kColOut), 0.8f},
                 {fm(0, kColPan), -0.5f}, {fm(1, kColPan), 0.5f}, {fm(0, kColFx), 0.6f}, {fm(1, kColFx), 0.6f},
                 {art(M, MaVol, AfAtt), 2}, {art(M, MaVol, AfRel), 1.4f}, {ChOrder, 4}, {RvOn, 1}, {RvVol, 0.3f}, {MVolume, 0.28f}});
  // K-481 bank (2026-12-14): Init first, then the rest of the 48. The articulator envelopes keep their default shape
  // (4 ms attack, 0.4 s decay to 0.7, 0.25 s release) and are scaled here. Master volume is fitted to -13 LUFS.
  p.presets.insert(p.presets.begin(), {"Init", {}});
  auto vol = [&](int u, float dec, float sus, float rel = 1.f) {  // a unit's volume envelope: decay scale, sustain offset
    const int a = u < kOps ? static_cast<int>(OaVol) : static_cast<int>(MaVol);
    return Values{envOn(u, a), {art(u, a, AfDec), dec}, {art(u, a, AfSus), sus}, {art(u, a, AfRel), rel}};
  };
  auto cat = [](Values a, const Values& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
  };
  auto lfo = [&](int u, int a, float depth, float speed) {  // an articulator's LFO
    return Values{{art(u, a, AfLfoOn), 1.f}, {art(u, a, AfLfoAmt), depth}, {art(u, a, AfLfoSpeed), speed}};
  };
  // Bass
  P("Sine Sub", cat({{MPitch, -12}, {MVoices, 1}, {MPorta, 1}, {MCenter, 1}}, vol(M, 1.f, 0.3f, 0.5f)));
  P("Ratio Two Bass", cat(cat({{op(1, OpRatio), 2}, {fm(0, 1), 0.35f}, {MPitch, -12}, {MVoices, 1}, {MCenter, 1}}, vol(1, 0.6f, -0.5f)),
                          vol(M, 1.f, 0.2f, 0.5f)));
  P("Growl Feedback", cat({{fm(0, 0), 0.45f}, {op(1, OpRatio), 1}, {fm(0, 1), 0.3f}, {MPitch, -12}, {MVoices, 1}, {MCenter, 1}},
                          cat(lfo(1, OaMod, 0.4f, 3.f), vol(M, 1.f, 0.2f, 0.5f))));
  P("Saw Sub Bass", cat({{op(0, OpShape), 1}, {fm(0, kColOut), 0}, {fm(6, 0), 1}, {fm(6, kColOut), 1}, {flt(0, FlType), FtLp},
                         {flt(0, FlMode), FmX2}, {flt(0, FlCut), 0.35f}, {flt(0, FlRes), 0.25f}, {flt(0, FlEnv), 0.8f}, envOn(kOps, FaCut),
                         {op(1, OpRatio), 0.5f}, {fm(1, kColOut), 0.6f}, {MPitch, -12}, {MVoices, 1}, {MCenter, 1}},
                        vol(M, 1.f, 0.2f, 0.5f)));
  P("Picked Bass", cat(cat({{op(1, OpRatio), 3}, {fm(0, 1), 0.4f}, {MPitch, -12}, {MCenter, 1}}, vol(1, 0.3f, -0.7f)), vol(M, 1.f, -0.2f, 0.5f)));
  P("Hollow Bass", cat({{op(0, OpShape), 0.5f}, {op(0, OpHalf), 1}, {op(1, OpRatio), 1}, {op(1, OpShape), 1}, {fm(1, kColOut), 0.7f}, {MPitch, -12},
                        {MVoices, 1}, {MCenter, 1}},
                       vol(M, 1.f, 0.1f, 0.5f)));
  P("Wobble FM Bass", cat({{op(1, OpRatio), 1}, {fm(0, 1), 0.45f}, {MPitch, -12}, {MVoices, 1}, {MCenter, 1}},
                          cat(lfo(1, OaMod, 0.8f, 4.f), vol(M, 1.f, 0.2f, 0.5f))));
  // Lead
  P("Bright FM Lead", cat(cat({{op(1, OpRatio), 1}, {fm(0, 1), 0.35f}, {fm(1, 1), 0.15f}, {MVoices, 1}, {MPorta, 1}, {MCenter, 1}}, lfo(0, OaPitch, 0.08f, 5.5f)),
                          vol(M, 1.f, 0.2f)));
  P("Hollow Lead", cat({{op(0, OpShape), 2}, {MVoices, 1}, {MPorta, 1}, {MUniOrder, 2}, {MUniPitch, 0.2f}, {fm(0, kColFx), 0.4f},
                        {dly(0, 0), 1}, {dly(0, 5), 0.3f}},
                       vol(M, 1.f, 0.2f)));
  P("Fifths Glide", cat({{op(1, OpRatio), 1.5f}, {fm(1, kColOut), 0.6f}, {op(1, OpShape), 1}, {op(0, OpShape), 1}, {MVoices, 1},
                       {MPorta, 1}},
                      vol(M, 1.f, 0.2f)));
  P("Sync Like Lead", cat({{op(1, OpRatio), 4}, {fm(0, 1), 0.6f}, {MVoices, 1}, {MPorta, 1}},
                          cat(vol(1, 1.2f, -0.4f), cat(lfo(0, OaPitch, 0.06f, 5.f), vol(M, 1.f, 0.2f)))));
  P("Whistle", cat({{op(0, OpNoise), 0.08f}, {MVoices, 1}, {MPorta, 1}, {fm(0, kColFx), 0.5f}, {RvOn, 1}, {RvVol, 0.3f}},
                   cat(lfo(0, OaPitch, 0.05f, 5.f), vol(M, 1.f, 0.25f, 1.2f))));
  // Pad
  P("Halo Pad", cat({{op(1, OpRatio), 2}, {fm(0, 1), 0.15f}, {op(2, OpRatio), 1}, {op(2, OpFreq), 1.2f}, {fm(2, kColOut), 0.7f},
                      {fm(0, kColFx), 0.6f}, {fm(2, kColFx), 0.6f}, {ChOrder, 4}, {RvOn, 1}, {RvVol, 0.4f}, {art(M, MaVol, AfAtt), 2}},
                     vol(M, 2.f, 0.25f, 2.f)));
  P("Slow Breath", cat({{op(0, OpShape), 1}, {op(1, OpShape), 1}, {op(1, OpFreq), 0.9f}, {fm(1, kColOut), 0.8f}, {fm(0, kColFx), 0.5f},
                          {fm(1, kColFx), 0.5f}, {RvOn, 1}, {RvVol, 0.35f}, {art(M, MaVol, AfAtt), 2}},
                         cat(lfo(M, MaVol, 0.3f, 0.25f), vol(M, 2.f, 0.25f, 2.f))));
  P("Organ Pad", cat({{op(1, OpRatio), 2}, {fm(1, kColOut), 0.5f}, {op(2, OpRatio), 3}, {fm(2, kColOut), 0.3f}, {op(3, OpRatio), 4},
                      {fm(3, kColOut), 0.2f}, {ChOrder, 3}, {fm(0, kColFx), 0.4f}, {RvOn, 1}, {RvVol, 0.25f}},
                     vol(M, 2.f, 0.3f, 1.5f)));
  P("Unison Pad", cat({{op(0, OpShape), 1}, {MUniOrder, 5}, {MUniPitch, 0.4f}, {MUniPan, 1}, {fm(0, kColFx), 0.5f}, {RvOn, 1},
                       {RvVol, 0.35f}, {art(M, MaVol, AfAtt), 2}},
                      vol(M, 2.f, 0.25f, 2.f)));
  P("Filtered Pad", cat({{op(0, OpShape), 1}, {fm(0, kColOut), 0}, {fm(6, 0), 1}, {fm(6, kColOut), 1}, {flt(0, FlType), FtLp},
                         {flt(0, FlMode), FmX2}, {flt(0, FlCut), 0.45f}, {flt(0, FlRes), 0.3f}, {MUniOrder, 3}, {MUniPitch, 0.3f},
                         {fm(6, kColFx), 0.5f}, {RvOn, 1}, {RvVol, 0.35f}},
                        cat(lfo(kOps, FaCut, 0.3f, 0.2f), vol(M, 2.f, 0.25f, 2.f))));
  P("Shimmer Pad", cat({{op(1, OpRatio), 4}, {fm(0, 1), 0.1f}, {op(2, OpRatio), 2}, {fm(2, kColOut), 0.4f}, {fm(0, kColFx), 0.7f},
                        {fm(2, kColFx), 0.7f}, {ChOrder, 5}, {RvOn, 1}, {RvVol, 0.5f}, {RvDecay, 4}},
                       cat(lfo(1, OaMod, 0.5f, 0.3f), vol(M, 2.f, 0.25f, 2.f))));
  // Keys
  P("Soft EP", cat(cat({{op(1, OpRatio), 1}, {fm(0, 1), 0.2f}, {MCenter, 1}, {op(2, OpRatio), 7}, {fm(0, 2), 0.08f}}, vol(2, 0.3f, -0.7f)),
                   vol(M, 1.6f, -0.5f, 1.2f)));
  P("Clav FM", cat(cat({{op(1, OpRatio), 3}, {fm(0, 1), 0.45f}, {op(0, OpShape), 0.4f}}, vol(1, 0.4f, -0.6f)), vol(M, 1.f, -0.3f, 0.6f)));
  P("Organ Keys", cat({{op(1, OpRatio), 2}, {fm(1, kColOut), 0.6f}, {op(2, OpRatio), 4}, {fm(2, kColOut), 0.4f}, {ChOrder, 3}},
                      vol(M, 1.f, 0.3f, 0.6f)));
  P("Mallet Keys", cat(cat({{op(1, OpRatio), 4}, {fm(0, 1), 0.3f}}, vol(1, 0.25f, -0.7f)), vol(M, 1.2f, -0.6f, 1.f)));
  // Pluck
  P("FM Pluck", cat(cat({{op(1, OpRatio), 2}, {fm(0, 1), 0.4f}}, vol(1, 0.3f, -0.7f)), vol(M, 0.6f, -0.7f, 0.6f)));
  P("Nylon Pluck", cat(cat({{op(1, OpRatio), 1}, {fm(0, 1), 0.2f}, {fm(0, kColFx), 0.4f}, {RvOn, 1}, {RvVol, 0.3f}}, vol(1, 0.4f, -0.7f)),
                      vol(M, 1.f, -0.7f, 1.2f)));
  P("Plucked String", cat({{op(0, OpPluck), 1}, {op(0, OpShape), 1}}, vol(M, 1.f, -0.7f, 0.8f)));
  P("Metal Pluck", cat(cat({{op(1, OpRatio), 3.41f}, {fm(0, 1), 0.35f}}, vol(1, 0.3f, -0.7f)), vol(M, 0.7f, -0.7f, 0.7f)));
  P("Tap Echo", cat(cat({{op(1, OpRatio), 2}, {fm(0, 1), 0.3f}, {fm(0, kColFx), 0.6f}, {dly(0, 0), 1}, {dly(0, 1), 2}, {dly(0, 5), 0.4f}},
                          vol(1, 0.3f, -0.7f)),
                      vol(M, 0.6f, -0.7f, 0.6f)));
  P("Filter Pluck", cat({{op(0, OpShape), 1}, {fm(0, kColOut), 0}, {fm(6, 0), 1}, {fm(6, kColOut), 1}, {flt(0, FlType), FtLp},
                         {flt(0, FlMode), FmX2}, {flt(0, FlCut), 0.45f}, {flt(0, FlRes), 0.4f}, {flt(0, FlEnv), 1.2f}, envOn(kOps, FaCut),
                         {art(kOps, FaCut, AfDec), 0.6f}, {art(kOps, FaCut, AfSus), -0.25f}},
                        vol(M, 1.f, -0.5f, 0.6f)));
  // Bell
  P("Tubular Bell", cat(cat({{op(1, OpRatio), 3.5f}, {fm(0, 1), 0.35f}, {fm(0, kColFx), 0.4f}, {RvOn, 1}, {RvVol, 0.3f}}, vol(1, 1.5f, -0.7f)),
                        vol(M, 2.f, -0.7f, 2.f)));
  P("Crystal Bell", cat(cat({{op(1, OpRatio), 7.07f}, {fm(0, 1), 0.2f}, {op(2, OpRatio), 4}, {fm(2, kColOut), 0.3f}, {ChOrder, 3}},
                            vol(1, 1.f, -0.7f)),
                        vol(M, 1.8f, -0.7f, 1.8f)));
  P("Gong", cat(cat({{op(1, OpRatio), 1.41f}, {fm(0, 1), 0.5f}, {fm(1, 1), 0.2f}, {MPitch, -12}, {fm(0, kColFx), 0.5f}, {RvOn, 1}, {RvVol, 0.35f}},
                    vol(1, 2.f, -0.7f)),
                vol(M, 2.f, -0.7f, 2.f)));
  P("Music Box", cat(cat({{op(1, OpRatio), 5}, {fm(0, 1), 0.15f}, {MPitch, 12}}, vol(1, 0.5f, -0.7f)), vol(M, 1.2f, -0.7f, 1.2f)));
  // Brass & Strings
  P("FM Brass", cat(cat({{op(1, OpRatio), 1}, {fm(0, 1), 0.4f}, {MCenter, 1}, {art(1, OaVol, AfAtt), 2}}, vol(1, 1.f, -0.1f)), vol(M, 1.f, 0.2f, 0.6f)));
  P("String Section", cat({{op(0, OpShape), 1}, {MUniOrder, 3}, {MUniPitch, 0.3f}, {ChOrder, 4}, {fm(0, kColFx), 0.4f}, {RvOn, 1},
                        {RvVol, 0.25f}, {art(M, MaVol, AfAtt), 2}},
                       vol(M, 1.5f, 0.25f, 1.5f)));
  P("Bowed Body", cat({{op(0, OpShape), 1}, {fm(0, kColOut), 0}, {fm(6, 0), 1}, {fm(6, kColOut), 1}, {flt(0, FlType), FtBp},
                       {flt(0, FlMode), FmX1}, {flt(0, FlCut), 0.5f}, {flt(0, FlRes), 0.3f}, {art(M, MaVol, AfAtt), 2}},
                      cat(lfo(0, OaPitch, 0.04f, 5.f), vol(M, 1.5f, 0.25f, 1.5f))));
  // Sequence
  P("Seq Blip", cat(cat({{op(1, OpRatio), 2}, {fm(0, 1), 0.35f}}, vol(1, 0.2f, -0.7f)), vol(M, 0.6f, -0.4f, 0.4f)));
  P("Seq Metal", cat(cat({{op(1, OpRatio), 2.73f}, {fm(0, 1), 0.3f}, {fm(0, kColFx), 0.4f}, {dly(0, 0), 1}, {dly(0, 5), 0.3f}},
                         vol(1, 0.3f, -0.7f)),
                     vol(M, 0.5f, -0.6f, 0.5f)));
  P("Seq Filter", cat({{op(0, OpShape), 1}, {fm(0, kColOut), 0}, {fm(6, 0), 1}, {fm(6, kColOut), 1}, {flt(0, FlType), FtLp},
                       {flt(0, FlMode), FmX2}, {flt(0, FlCut), 0.5f}, {flt(0, FlRes), 0.5f}, {flt(0, FlEnv), 1.f}, envOn(kOps, FaCut),
                       {art(kOps, FaCut, AfDec), 0.6f}, {art(kOps, FaCut, AfSus), -0.25f}},
                      vol(M, 0.8f, -0.3f, 0.4f)));
  // Texture
  P("Noise Air", cat({{op(0, OpNoise), 0.6f}, {fm(0, kColFx), 0.6f}, {RvOn, 1}, {RvVol, 0.5f}, {art(M, MaVol, AfAtt), 2}},
                     cat(lfo(M, MaVol, 0.3f, 0.15f), vol(M, 2.f, 0.25f, 2.f))));
  P("Drifting Metal", cat({{op(1, OpRatio), 1.73f}, {fm(0, 1), 0.25f}, {fm(0, kColFx), 0.6f}, {RvOn, 1}, {RvVol, 0.45f}, {ChOrder, 4}},
                          cat(lfo(1, OaMod, 0.6f, 0.1f), vol(M, 2.f, 0.25f, 2.f))));
  // FX
  P("Pitch Drop", cat({{op(1, OpRatio), 2}, {fm(0, 1), 0.3f}, envOn(0, OaPitch), {art(0, OaPitch, AfAmount), -1.f}, {op(0, OpPitchRange), 24}},
                      vol(M, 1.5f, -0.3f)));
  P("Laser", cat({{op(1, OpRatio), 4}, {fm(0, 1), 0.6f}, envOn(0, OaPitch), {art(0, OaPitch, AfAmount), 1.f}, {op(0, OpPitchRange), 36},
                  {fm(0, kColFx), 0.5f}, {dly(0, 0), 1}, {dly(0, 5), 0.4f}},
                 vol(M, 1.f, -0.4f)));
  // K-481 bank: each new preset's master volume, fitted to -13 LUFS on its category phrase (true peak at most
  // -0.5 dBTP).
  for (const auto& [name, level] : std::initializer_list<std::pair<const char*, float>>{
      {"Init", 0.5673f},
      {"Sine Sub", 1.1787f},
      {"Ratio Two Bass", 0.9732f},
      {"Growl Feedback", 0.4327f},
      {"Saw Sub Bass", 1.2500f},
      {"Picked Bass", 1.1723f},
      {"Hollow Bass", 1.2500f},
      {"Wobble FM Bass", 0.7986f},
      {"Bright FM Lead", 0.7401f},
      {"Hollow Lead", 0.5417f},
      {"Fifths Glide", 0.5716f},
      {"Sync Like Lead", 0.3942f},
      {"Whistle", 0.4214f},
      {"Halo Pad", 0.1140f},
      {"Slow Breath", 0.1693f},
      {"Organ Pad", 0.1539f},
      {"Unison Pad", 0.2777f},
      {"Filtered Pad", 0.3215f},
      {"Shimmer Pad", 0.1109f},
      {"Soft EP", 0.3538f},
      {"Clav FM", 1.0894f},
      {"Organ Keys", 0.2999f},
      {"Mallet Keys", 0.3428f},
      {"FM Pluck", 1.2500f},
      {"Nylon Pluck", 0.2179f},
      {"Plucked String", 0.8583f},
      {"Metal Pluck", 0.9927f},
      {"Tap Echo", 0.7927f},
      {"Filter Pluck", 1.2500f},
      {"Tubular Bell", 0.0959f},
      {"Crystal Bell", 0.1256f},
      {"Gong", 0.1013f},
      {"Music Box", 0.2716f},
      {"FM Brass", 0.4061f},
      {"String Section", 0.2952f},
      {"Bowed Body", 0.5615f},
      {"Seq Blip", 1.1625f},
      {"Seq Metal", 1.1123f},
      {"Seq Filter", 1.2465f},
      {"Noise Air", 0.1787f},
      {"Drifting Metal", 0.1538f},
      {"Pitch Drop", 0.4511f},
      {"Laser", 0.3522f}})
    for (auto& pr : p.presets)
      if (pr.name == name) pr.values.push_back({MVolume, level});
  p.editorWidth = 1080;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  return p;
}

}  // namespace gl::packs::synths
