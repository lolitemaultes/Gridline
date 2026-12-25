// Gridline — "synths" pack, J-33 group "hex": Hex Synth editor (gl.hexsynth), 1080 × 910 design.
//   title band;
//   voice: voices, unison, glide mode and the program name on an eight-column grid, then glide, detune,
//     spread, velocity curve, bend, transpose, drive and gain on the same grid;
//   the six oscillator rows (on, wave, free run, then fourteen knobs under one header: coarse, fine, shift,
//     phase, velocity, init, attack, decay, sustain, release, pan, level, LFO 1, LFO 2), the 6 × 6 phase
//     modulation grid beside them on the same rows (row = target), and the amp envelope over the two LFOs;
//     the three columns end on one line, so the oscillator block has no empty band under its rows;
//   filter across the width: type, the response drawn from the engine's own stages, eleven knobs;
//   modulation matrix (eight slots), the step sequencer (64 steps drawn as a lane), the EQ (eight faders)
//   and the two effect slots with the controls of the chosen effect.
// Read-outs follow hex_laws.h; the switches read their positions as the engine does (oscillator on above
// half, free run / EQ / effects / flanger inverts when not zero, sequencer switches from half).
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <string>
#include "b16_ui.h"
#include "hex.h"
#include "hex_laws.h"
#include "hex_rt.h"

namespace gl::packs::synths {

using namespace hex;

namespace {

constexpr float kW = 1080.0f, kH = 910.0f;
constexpr const char* kType = "gl.hexsynth";

double pv(const PluginState& st, int k, double def = 0.0) {
  audit::stateRead(k);
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? static_cast<double>(st.params[static_cast<size_t>(k)]) : def;
}

// Physical read-out of parameter p at position x.
std::string readout(int p, double x) {
  char b[48];
  if (p == HxGain) std::snprintf(b, sizeof b, "%+.1f dB", law::gainDb(x));
  else if (p == HxTranspose || p == HxEnvToPitch) std::snprintf(b, sizeof b, "%+d st", law::transpose(x));
  else if (p == HxAmpA || p == HxAmpD || p == HxFltA || p == HxFltD || p == HxFltR || (p >= HxOscA && p < HxOscS) ||
           (p >= HxOscR && p < HxPan))
    return b16::secs(law::time(x));
  else if (p == HxAmpR) return b16::secs(law::releaseTime(x));
  else if (p == HxGlide) return b16::secs(law::glideTime(x));
  else if (p == HxLfo1Speed || p == HxLfo2Speed) std::snprintf(b, sizeof b, "%.2f Hz", law::lfoHz(x));
  else if (p == HxCutoff) {
    const double hz = law::fltCutoffHz(x);
    if (hz < 1000) std::snprintf(b, sizeof b, "%.0f Hz", hz);
    else std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000);
  } else if (p == HxFltEnvAmt) std::snprintf(b, sizeof b, "%+.0f%%", 100 * law::fltEnvAmount(x));
  else if (p >= HxCoarse && p < HxFine) std::snprintf(b, sizeof b, "%+d st", law::coarse(x));
  else if (p >= HxFine && p < HxShift) std::snprintf(b, sizeof b, "%+.0f ct", law::fine(x) * 100);
  else if (p >= HxShift && p < HxFreeRun) std::snprintf(b, sizeof b, "%+.1f Hz", law::shiftHz(x));
  else if (p >= HxPan && p < HxMix) std::snprintf(b, sizeof b, "%+.0f", x * 100 - 50);
  else if (p >= HxFm && p < HxLfo1Osc) std::snprintf(b, sizeof b, "%.2f", law::fm(x));
  else if (p >= HxLfo1Osc && p < HxSeqPlay) std::snprintf(b, sizeof b, "%+.0f%%", law::lfoOsc(x, (p - HxLfo1Osc) % 6) * 100);
  else if (p == HxSeqSteps) std::snprintf(b, sizeof b, "%d", law::seqSteps(x));
  else if (p >= HxSeqStep && p < HxEqOn) {
    const int v = law::seqStep(x);
    if (v == -26) std::snprintf(b, sizeof b, "rest");
    else if (v == -25) std::snprintf(b, sizeof b, "tie");
    else std::snprintf(b, sizeof b, "%+d st", v);
  } else if (p >= HxEqBand && p < HxFxOn) std::snprintf(b, sizeof b, "%+.1f dB", law::eqDb(x));
  else if (p >= HxModAmount && p < HxCount) std::snprintf(b, sizeof b, "%+.0f%%", law::modAmount(x) * 100);
  else if (p == HxBendRange) std::snprintf(b, sizeof b, "%d st", law::bendRange(x));
  else std::snprintf(b, sizeof b, "%.0f%%", x * 100);
  return b;
}
std::function<std::string(double)> rf(int p) {
  return [p](double x) { return readout(p, x); };
}

// A 9 pt caption centred on x.
void capC(const dusk::Canvas& cv, float x, float y, const char* s, ImU32 col) {
  ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
  const ImVec2 ts = ui::TextSizeExact(s);
  cv.dl->AddText(ImVec2(cv.p(x, 0).x - ts.x * 0.5f, cv.p(0, y).y), col, s);
  ImGui::PopFont();
}

// One-pole envelope (attack chases 5, decay and release T / 8.82), as the engine runs it.
void envGraph(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, ImU32 col, double a, double d, double s, double r) {
  const float x0 = p0.x + cv.d(5), x1 = p1.x - cv.d(5), y0 = p0.y + cv.d(5), y1 = p1.y - cv.d(4);
  dusk::dashedLine(cv.dl, ImVec2(x0, y1), ImVec2(x1, y1), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  const double held = std::max(a + d * 1.5, 0.05), span = held + r * 1.2 + 0.01;
  constexpr int N = 96;
  ImVec2 pts[N];
  double v = 0;
  const double dt = span / (N - 1);
  for (int i = 0; i < N; ++i) {
    const double tt = i * dt;
    pts[i] = ImVec2(x0 + static_cast<float>(i) / (N - 1) * (x1 - x0), y1 - static_cast<float>(std::min(1.0, v)) * (y1 - y0));
    double tgt, tau;
    if (tt < a) tgt = 5, tau = a / 0.2236212;
    else if (tt < held) tgt = s, tau = d / 8.82;
    else tgt = 0, tau = r / 8.82;
    v += (tgt - v) * (1.0 - std::exp(-dt / std::max(1e-6, tau)));
    v = std::min(v, 1.0);
  }
  const float kx = x0 + static_cast<float>(held / span) * (x1 - x0);
  dusk::dashedLine(cv.dl, ImVec2(kx, y0), ImVec2(kx, y1), cv.c.gridSub, cv.d(2.0f), cv.d(3.0f));
  dusk::fillUnder(cv.dl, pts, N, y1, col, 0.20f, 0.0f, y0);
  dusk::glowPoly(cv.dl, pts, N, col, cv.d(1.5f), cv.c.dark);
}

// The filter's response at 44.1 kHz (middle C, full velocity, no envelope or LFO): four stages
// g/2 (1 + z^-1) / (1 - (1 - g) z^-1), the fourth fed back through one sample, and the type's taps.
void filterGraph(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, ImU32 col, int type, double cutoff, double reso) {
  const auto& C = cv.c;
  const float x0 = p0.x + cv.d(5), x1 = p1.x - cv.d(5), y0 = p0.y + cv.d(5), y1 = p1.y - cv.d(4);
  constexpr double kLo = 20, kHi = 20000, kTop = 18, kBot = -36;
  for (double f : {100.0, 1000.0, 10000.0}) {
    const float x = x0 + static_cast<float>(std::log(f / kLo) / std::log(kHi / kLo)) * (x1 - x0);
    cv.dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), C.gridSub, 1.0f);
  }
  const float zy = y0 + static_cast<float>(kTop / (kTop - kBot)) * (y1 - y0);
  dusk::dashedLine(cv.dl, ImVec2(x0, zy), ImVec2(x1, zy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
  static const float kTap[4][4] = {{0, 0, 0, 1}, {0, 0, 1, 1e-7f}, {0, 1, -1, 1e-7f}, {1, 0, -1, 1e-7f}};
  const float* w = kTap[std::clamp(type, 0, 3)];
  const FilterCoef& fc = filterTable()[std::clamp(static_cast<int>(65535.0 * std::max(1e-7, cutoff)), 0, 65535)];
  const double k = static_cast<double>(fc.feedback) * std::clamp(reso, 0.0, 1.0);
  constexpr int N = 120;
  ImVec2 pts[N];
  for (int i = 0; i < N; ++i) {
    const double f = kLo * std::pow(kHi / kLo, static_cast<double>(i) / (N - 1));
    const std::complex<double> z1 = std::polar(1.0, -2.0 * 3.14159265358979 * f / 44100.0);
    const std::complex<double> h = static_cast<double>(fc.halfG) * (1.0 + z1) / (1.0 - static_cast<double>(fc.oneMinusG) * z1);
    const std::complex<double> h3 = h * h * h, h4 = h3 * h;
    const std::complex<double> u = 1.0 / (1.0 + k * z1 * h4);  // u per unit input
    const std::complex<double> out = (static_cast<double>(w[0]) + static_cast<double>(w[1]) * h3 + static_cast<double>(w[2]) * h4) * u;
    const std::complex<double> y = (1.0 - out) * static_cast<double>(w[3]) + out;
    const double db = std::clamp(20.0 * std::log10(std::max(1e-9, std::abs(y))), kBot, kTop);
    pts[i] = ImVec2(x0 + static_cast<float>(i) / (N - 1) * (x1 - x0), y0 + static_cast<float>((kTop - db) / (kTop - kBot)) * (y1 - y0));
  }
  dusk::fillUnder(cv.dl, pts, N, y1, col, 0.18f, 0.0f, y0);
  dusk::glowPoly(cv.dl, pts, N, type == FtOff ? C.textFaint : col, cv.d(1.5f), C.dark);
}

}  // namespace

void drawHexSynthEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID(kType);
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  const auto& C = cv.c;
  const ImU32 colVoice = C.hot, colOsc = C.hot, colPm = theme::litRole(theme::role::kGraph), colAmp = theme::litRole(theme::role::kPlay),
              colLfo = theme::litRole(theme::role::kLfo[0]),  // both LFOs: one card, one colour (K-598)
              colFlt = theme::litRole(theme::role::kMute), colMod = theme::litRole(theme::role::kStamp),
              colSeq = theme::litRole(theme::role::kPlay), colEq = theme::litRole(theme::role::kGraph), colFx = theme::litRole(theme::role::kLfo[3]);
  duskx::titleBand(a, cv, kType, 0, 0, kW);

  // ---- voice (y 44..164): one eight-column grid for the fields and the knobs
  {
    b16::block(cv, 12, 44, kW - 24, 120, colVoice, "VOICE");
    const float gx = 22, cell = (kW - 44) / 8.0f;
    duskx::comboFieldCompact(a, t, cv, HxVoices, gx + 3, 66, cell * 2 - 6, 24, "Voices", colVoice);
    duskx::comboFieldCompact(a, t, cv, HxUnison, gx + cell * 2 + 3, 66, cell * 2 - 6, 24, "Unison", colVoice);
    duskx::comboFieldCompact(a, t, cv, HxGlideMode, gx + cell * 4 + 3, 66, cell * 2 - 6, 24, "Glide", colVoice);
    {
      HexData d;
      parseHexData(st.data, d);
      auto [w0, w1] = dusk::well(cv, gx + cell * 6 + 3, 66, cell * 2 - 6, 24);
      (void)w1;
      const float tx = (w0.x - cv.o.x) / cv.s;
      duskx::tag(cv, tx + 8, 72, "PROGRAM", C.textFaint, false, true);
      duskx::tag(cv, gx + cell * 8 - 11, 72, d.name.empty() ? "(untitled)" : d.name.c_str(), C.text, true);
    }
    static const int ps[8] = {HxGlide, HxUniDetune, HxUniPan, HxVelCurve, HxBendRange, HxTranspose, HxDrive, HxGain};
    static const char* ls[8] = {"Glide", "Detune", "Spread", "Vel curve", "Bend", "Transpose", "Drive", "Gain"};
    for (int i = 0; i < 8; ++i)
      duskx::knobCompact(a, t, cv, ps[i], gx + cell * (static_cast<float>(i) + 0.5f), 100, 30, ls[i], cell - 8, 0, false, false, rf(ps[i]));
  }

  // ---- oscillators, phase mod, amp and LFOs (y 172..508): six rows of 48 from y 212
  constexpr float Y2 = 172, H2 = 336, R0 = Y2 + 40, RH = 48;
  {
    int on = 0;
    for (int k = 0; k < kOscs; ++k) on += pv(st, HxOscOn + k) > 0.5 ? 1 : 0;
    char right[24];
    std::snprintf(right, sizeof right, "%d of 6 on", on);
    b16::block(cv, 12, Y2, 700, H2, colOsc, "OSCILLATORS", right, colOsc);
    static const char* cols[14] = {"Coarse", "Fine", "Shift", "Phase", "Vel", "Init", "Atk", "Dec", "Sus", "Rel", "Pan", "Level", "LFO 1", "LFO 2"};
    static const int ps[14] = {HxCoarse, HxFine, HxShift, HxPhase, HxVelSens, HxInit, HxOscA, HxOscD, HxOscS, HxOscR, HxPan, HxMix, HxLfo1Osc, HxLfo2Osc};
    constexpr float kx0 = 156, kc = 39;  // fourteen knob cells of 39 from x 156 to 702
    for (int i = 0; i < 14; ++i) capC(cv, kx0 + kc * (static_cast<float>(i) + 0.5f), Y2 + 26, cols[i], C.textFaint);
    for (int k = 0; k < kOscs; ++k) {
      ImGui::PushID(k);
      const float r = R0 + RH * static_cast<float>(k);
      if (k % 2 == 1) cv.dl->AddRectFilled(cv.p(18, r), cv.p(706, r + RH), theme::withAlpha(C.text, 0.035f), cv.d(3.0f));
      char nm[4];
      std::snprintf(nm, sizeof nm, "%d", k + 1);
      // (design owner 12-17: a row tab over the operator's two-line stack, top on the wave box's top, bottom on Free run's)
      b16::posToggle(a, t, cv, HxOscOn + k, 22, r + 4, 24, 40, nm, colOsc, b16::On::Above, 10.0f);
      // K-544: the wave box and Free run a group gap (8 px) right of the operator's on switch
      duskx::comboFieldCompact(a, t, cv, HxWave + k, 54, r + 4, 96, 20, nullptr, 0, 9.6f);
      b16::posToggle(a, t, cv, HxFreeRun + k, 54, r + 27, 96, 17, "Free run", colOsc, b16::On::NonZero, 9.0f);
      for (int i = 0; i < 14; ++i) {
        const int p = ps[i] + k;
        const bool mid = ps[i] == HxCoarse || ps[i] == HxFine || ps[i] == HxShift || ps[i] == HxPan || ps[i] == HxLfo1Osc || ps[i] == HxLfo2Osc;
        b16::miniKnob(a, t, cv, p, kx0 + kc * (static_cast<float>(i) + 0.5f), r + 24, 26, colOsc, mid, rf(p));
      }
      ImGui::PopID();
    }

    // Phase mod: the same rows (row = target oscillator), six source columns.
    b16::block(cv, 720, Y2, 170, H2, colPm, "PHASE MOD");
    for (int s = 0; s < kOscs; ++s) {
      char b[4];
      std::snprintf(b, sizeof b, "%d", s + 1);
      capC(cv, 754 + 21 * (static_cast<float>(s) + 0.5f), Y2 + 26, b, C.textFaint);
    }
    for (int d = 0; d < kOscs; ++d) {
      const float r = R0 + RH * static_cast<float>(d);
      if (d % 2 == 1) cv.dl->AddRectFilled(cv.p(726, r), cv.p(884, r + RH), theme::withAlpha(C.text, 0.035f), cv.d(3.0f));
      char b[4];
      std::snprintf(b, sizeof b, "%d", d + 1);
      capC(cv, 739, r + 18, b, C.textFaint);
      for (int s = 0; s < kOscs; ++s) {
        const int p = HxFm + 6 * d + s;
        char what[24];
        std::snprintf(what, sizeof what, "Osc %d to %d", s + 1, d + 1);
        b16::miniKnob(a, t, cv, p, 754 + 21 * (static_cast<float>(s) + 0.5f), r + 24, 18, colPm, false, rf(p), what);
      }
    }
    capC(cv, 805, Y2 + H2 - 18, "row target, column source", C.textDim);

    // Amp (y 172..320) over the LFOs (y 328..508).
    b16::block(cv, 898, Y2, 170, 148, colAmp, "AMP");
    {
      auto [w0, w1] = dusk::well(cv, 908, Y2 + 24, 150, 52);
      envGraph(cv, w0, w1, colAmp, law::time(pv(st, HxAmpA)), law::time(pv(st, HxAmpD, 1)), law::squared(pv(st, HxAmpS, 1)),
               law::releaseTime(pv(st, HxAmpR)));
      dusk::graphDrag(a, t, "##ampgraph", w0, w1, HxAmpA, HxAmpS, "Amp envelope: drag sideways for attack, up or down for sustain");
    }
    static const int ap[4] = {HxAmpA, HxAmpD, HxAmpS, HxAmpR};
    static const char* al[4] = {"A", "D", "S", "R"};
    for (int i = 0; i < 4; ++i)
      duskx::knobCompact(a, t, cv, ap[i], 908 + 37.5f * (static_cast<float>(i) + 0.5f), Y2 + 86, 24, al[i], 36, colAmp, false, false, rf(ap[i]));
    b16::block(cv, 898, Y2 + 156, 170, H2 - 156, colLfo, "LFOS");
    for (int l = 0; l < 2; ++l) {
      ImGui::PushID(100 + l);
      const float y = Y2 + 182 + 76 * static_cast<float>(l);
      char nm[8];
      std::snprintf(nm, sizeof nm, "LFO %d", l + 1);
      duskx::comboFieldCompact(a, t, cv, HxWave + kOscs + l, 908, y, 104, 20, nm, colLfo, 9.4f);
      duskx::comboFieldCompact(a, t, cv, l == 0 ? HxLfo1Sync : HxLfo2Sync, 1016, y, 42, 20, nullptr, colLfo, 9.4f);
      b16::posFace(a, t, cv, l == 0 ? HxLfo1Free : HxLfo2Free, 908, y + 24, 48, 20, "Free", colLfo, b16::On::NonZero, 9.4f);  // K-542: worded face (cut)
      const int sp2 = l == 0 ? HxLfo1Speed : HxLfo2Speed;
      duskx::valueBarCompact(a, t, cv, sp2, 964, y + 24, 94, 20, "Speed", colLfo, 9.4f, rf(sp2));  // K-544: 8 px from Free
      const int dp = l == 0 ? HxFltLfo1 : HxLfo2ToPitch;
      duskx::valueBarCompact(a, t, cv, dp, 908, y + 48, 150, 20, l == 0 ? "To filter" : "To pitch", colLfo, 9.4f, rf(dp));
      if (l == 0) pui::nameParamChild(t.pid(dp), "lfoCard");  // GSF: LFO 1's "To filter" bar (the filter row's knob is params/filterLfo1)
      ImGui::PopID();
    }
  }

  // ---- filter across the width (y 516..620)
  {
    const int ft = static_cast<int>(std::lround(pv(st, HxFilterType)));
    b16::block(cv, 12, 516, kW - 24, 104, colFlt, "FILTER", readout(HxCutoff, pv(st, HxCutoff, 0.5)).c_str(), colFlt);
    static const char* types[4] = {"Off", "Low", "Band", "High"};
    duskx::segSwitchTone(a, t, cv, HxFilterType, 22, 538, 220, 22, types, 4, colFlt);
    auto [w0, w1] = dusk::well(cv, 22, 566, 220, 46);
    filterGraph(cv, w0, w1, colFlt, ft, pv(st, HxCutoff, 0.5), pv(st, HxReso));
    dusk::graphDrag(a, t, "##fltgraph", w0, w1, HxCutoff, HxReso, "Filter: drag sideways for cutoff, up or down for resonance");
    static const int ps[11] = {HxCutoff, HxReso, HxKeyTrack, HxVelTrack, HxFltEnvAmt, HxEnvToPitch, HxFltA, HxFltD, HxFltS, HxFltR, HxFltLfo1};
    static const char* ls[11] = {"Cutoff", "Reso", "Key", "Vel", "Env amt", "Env pitch", "Attack", "Decay", "Sustain", "Release", "LFO 1"};
    const float kx = 252, cell = (kW - 22 - kx) / 11.0f;
    for (int i = 0; i < 11; ++i)
      duskx::knobCompact(a, t, cv, ps[i], kx + cell * (static_cast<float>(i) + 0.5f), 546, 30, ls[i], cell - 6, i < 6 ? colFlt : 0, false,
                         filterKnobIdle(ft, ps[i], pv(st, HxEnvToPitch, 0.5)), rf(ps[i]));  // K-535: Env pitch and its envelope still bend the pitch
  }

  // ---- modulation (x 12..372), sequencer and EQ (y 628..778), effects (y 786..898)
  constexpr float Y4 = 628;
  {
    b16::block(cv, 12, Y4, 360, 270, colMod, "MODULATION", "8 slots", colMod);
    for (int m = 0; m < kModSlots; ++m) {
      ImGui::PushID(200 + m);
      const float y = Y4 + 34 + 29 * static_cast<float>(m);
      char nm[4];
      std::snprintf(nm, sizeof nm, "%d", m + 1);
      capC(cv, 27, y + 5, nm, C.textFaint);
      duskx::comboFieldCompact(a, t, cv, HxModSource + m, 38, y, 100, 22, nullptr, 0, 9.4f);
      duskx::comboFieldCompact(a, t, cv, HxModTarget + m, 142, y, 140, 22, nullptr, 0, 9.4f);
      duskx::valueBarCompact(a, t, cv, HxModAmount + m, 286, y, 76, 22, "Amt", colMod, 9.4f, rf(HxModAmount + m), colMod);
      ImGui::PopID();
    }
  }
  {
    const int steps = law::seqSteps(pv(st, HxSeqSteps, 0.25));
    b16::block(cv, 380, Y4, 420, 150, colSeq, "STEP SEQUENCER", "bottom: rest, tie", C.textDim);
    static const int sw[5] = {HxSeqPlay, HxSeqSwing, HxSeqPingPong, HxSeqRandom, HxSeqDual};
    static const char* sl[5] = {"On", "Swing", "Ping-pong", "Random", "Dual"};
    // K-542: the sequencer's on/off stays a pair; its four short independent switches are worded faces (their names
    // were cut beside pairs), a group gap apart, then the Steps field
    b16::posToggle(a, t, cv, sw[0], 390, Y4 + 26, 62, 22, sl[0], colSeq, b16::On::Half, 9.4f);
    for (int i = 1; i < 5; ++i) b16::posFace(a, t, cv, sw[i], 460 + 62 * static_cast<float>(i - 1), Y4 + 26, 54, 22, sl[i], colSeq, b16::On::Half, 9.4f);
    duskx::valueBarCompact(a, t, cv, HxSeqSteps, 716, Y4 + 26, 74, 22, "Steps", colSeq, 9.4f, rf(HxSeqSteps));
    auto [w0, w1] = dusk::well(cv, 390, Y4 + 56, 400, 86);
    (void)w0;
    (void)w1;
    b16::barLane(a, t, cv, HxSeqStep, kSeqSteps, 393, Y4 + 59, 394, 80, colSeq, [steps](int i) { return i < steps; },
                 [](int i, double x) { return readout(HxSeqStep + i, x); }, 0.52f);
  }
  {
    b16::block(cv, 808, Y4, 260, 150, colEq, "EQ", "18 dB", C.textDim);
    b16::posToggle(a, t, cv, HxEqOn, 818, Y4 + 26, 22, 22, "", colEq, b16::On::NonZero, 9.4f, "EQ");  // K-542: power switch
    static const char* bands[kEqBands] = {"63", "125", "250", "500", "1k", "2k", "4k", "8k"};
    for (int b = 0; b < kEqBands; ++b)
      duskx::vFader(a, t, cv, HxEqBand + b, 818 + 30 * (static_cast<float>(b) + 0.5f), Y4 + 56, 56, bands[b], 28, colEq, true, [](double x) {
        char v[16];
        std::snprintf(v, sizeof v, "%+.0f", law::eqDb(x));
        return std::string(v);
      });
  }
  for (int s = 0; s < 2; ++s) {
    ImGui::PushID(300 + s);
    const float x = 380 + 348 * static_cast<float>(s), y = 786, w = 340;
    const int type = static_cast<int>(std::lround(pv(st, HxFxType + s, s == 0 ? FxChorus : FxDelay)));
    const bool fxOn = pv(st, HxFxOn + s) != 0.0;
    char title[8];
    std::snprintf(title, sizeof title, "FX %d", s + 1);
    b16::block(cv, x, y, w, 112, colFx, title);
    b16::posToggle(a, t, cv, HxFxOn + s, x + 10, y + 24, 22, 22, "", colFx, b16::On::NonZero, 9.4f, s ? "FX 2" : "FX 1");  // K-542: power switch
    // K-544: On | 8 | Type | 8 | the type's own switches or box
    duskx::comboFieldCompact(a, t, cv, HxFxType + s, x + 40, y + 24, 150, 22, "Type", colFx, 9.4f);  // 8 px after the power switch
    if (type == FxDelay) duskx::comboFieldCompact(a, t, cv, HxFxSync + s, x + 198, y + 24, 132, 22, "Sync", colFx, 9.4f);
    if (type == FxFlanger) {
      b16::posFace(a, t, cv, HxFlInvFeedback + s, x + 198, y + 24, 62, 22, "Inv fb", colFx, b16::On::NonZero, 9.4f);  // K-542: worded faces
      b16::posFace(a, t, cv, HxFlInvMix + s, x + 268, y + 24, 62, 22, "Inv mix", colFx, b16::On::NonZero, 9.4f);
    }
    struct K {
      int p;
      const char* n;
    };
    static const K del[] = {{HxDlTime, "Time"}, {HxDlFeedback, "Feedback"}, {HxDlRate, "Rate"}, {HxDlDepth, "Depth"}, {HxDlBlur, "Blur"}, {HxDlMix, "Mix"}};
    static const K cho[] = {{HxChDepth, "Depth"}, {HxChRate, "Rate"}, {HxChMix, "Mix"}};
    static const K rev[] = {{HxRvMix, "Mix"}, {HxRvDecay, "Decay"}, {HxRvDamp, "Damping"}, {HxRvHighCut, "High cut"}};
    static const K fla[] = {{HxFlDelay, "Delay"}, {HxFlFeedback, "Feedback"}, {HxFlDepth, "Depth"}, {HxFlRate, "Rate"}, {HxFlMix, "Mix"}};
    static const K pha[] = {{HxPhFreq, "Freq"}, {HxPhRate, "Rate"}, {HxPhDepth, "Depth"}, {HxPhFeedback, "Feedback"}, {HxPhMix, "Mix"}};
    static const K lof[] = {{HxLfBits, "Bits"}, {HxLfRate, "Rate"}, {HxLfFilter, "Filter"}};
    const K* ks = del;
    int n = 6;
    switch (type) {
      case FxChorus: ks = cho, n = 3; break;
      case FxReverb: ks = rev, n = 4; break;
      case FxFlanger: ks = fla, n = 5; break;
      case FxPhaser: ks = pha, n = 5; break;
      case FxLoFi: ks = lof, n = 3; break;
      default: break;
    }
    const float cell = (w - 20) / 6.0f;  // six cells on every slot, so the knobs keep one column
    for (int i = 0; i < n; ++i)
      duskx::knobCompact(a, t, cv, ks[i].p + s, x + 10 + cell * (static_cast<float>(i) + 0.5f), y + 54, 26, ks[i].n, cell - 6, colFx, false, !fxOn,
                         rf(ks[i].p + s));
    ImGui::PopID();
  }

  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::synths
