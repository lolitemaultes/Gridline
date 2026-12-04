// Gridline — "synths" pack, J-22: DCO Synth editor (gl.dcosynth), 1080 × 888 design.
//   title band with the panel switch (two DCO / one DCO) and the engine switch (classic / reference);
//   master strip: hold, octave, the output scope, X and Y offset, tune, volume, pan;
//   row 2 (one line set: a top line or graph at 152, the waveform switches at 210, faders at 240, the
//     source and range switches at 356): DCO 1, cross mod, DCO 2, mixer;
//   row 3 (top lines at 420 and 448, faders at 484): filter, high pass, amp, envelope 1 and 2, LFO 1 and 2;
//   row 4: voice, arpeggiator, the eight matrix slots, chorus, and the effects (saturation, ensemble, EQ,
//     delay, reverb) on tabs, each tab with its own On lamp.
// With the one-DCO panel the engine plays the classic voicing: DCO 2, the DCO levels and the slope are
// not used, so those parts are washed out and say so; the arpeggio offers the panel's three modes.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include "../../engine/LiveGraph.h"
#include "b16_ui.h"
#include "dco.h"
#include "dcosynth_fx.h"
#include "hdr_parts.h"

namespace gl::packs::synths {

using namespace dco;

namespace {

constexpr float kW = 1080.0f, kH = 888.0f;
constexpr const char* kType = "gl.dcosynth";

double pv(const PluginState& st, int k, double def = 0.0) {
  audit::stateRead(k);
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? static_cast<double>(st.params[static_cast<size_t>(k)]) : def;
}

std::map<uint64_t, int>& fxPages() {
  static std::map<uint64_t, int> m;
  return m;
}

std::string bipPct(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%+d%%", static_cast<int>(std::lround((2.0 * v - 1.0) * 100.0)));
  return b;
}
std::string semi2(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%+.1f st", v * 96.0 - 48.0);
  return b;
}
std::string detune(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%+d ct", static_cast<int>(std::lround((2.0 * v - 1.0) * 50.0)));
  return b;
}
std::string panTxt(double v) {
  const int p = static_cast<int>(std::lround((2.0 * v - 1.0) * 100.0));
  if (p == 0) return "C";
  char b[16];
  std::snprintf(b, sizeof b, "%c%d", p < 0 ? 'L' : 'R', std::abs(p));
  return b;
}
std::string degTxt(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%d deg", static_cast<int>(std::lround(v * 360.0)));
  return b;
}

// A translucent wash with a note over a part the current panel does not use.
void unusedWash(const dusk::Canvas& cv, float x, float y, float w, float h, const char* note) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  cv.dl->AddRectFilled(p0, p1, theme::withAlpha(cv.c.cardTop, 0.72f), cv.d(6.0f));
  ImGui::PushFont(app().fontMonoBold, cv.font(9.6f));
  const ImVec2 ts = ui::TextSizeExact(note);
  const ImVec2 c((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
  cv.dl->AddRectFilled(ImVec2(c.x - ts.x * 0.5f - cv.d(8), c.y - ts.y * 0.5f - cv.d(5)), ImVec2(c.x + ts.x * 0.5f + cv.d(8), c.y + ts.y * 0.5f + cv.d(5)),
                       cv.c.fieldBg, cv.d(4.0f));
  cv.dl->AddRect(ImVec2(c.x - ts.x * 0.5f - cv.d(8), c.y - ts.y * 0.5f - cv.d(5)), ImVec2(c.x + ts.x * 0.5f + cv.d(8), c.y + ts.y * 0.5f + cv.d(5)),
                 cv.c.fieldBorder, cv.d(4.0f));
  cv.dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), cv.c.textDim, note);
  ImGui::PopFont();
}

// One cycle of a DCO's pulse, saw and sub mix (pulse width as the engine sets it for the chosen model
// at the manual position; the LFO and envelope sources move it while the note plays).
void dcoWave(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, ImU32 col, bool pul, bool saw, bool sub, double pw01, double subLv, bool ref) {
  const float x0 = p0.x + cv.d(6), x1 = p1.x - cv.d(6), yc = (p0.y + p1.y) * 0.5f + cv.d(5), amp = (p1.y - p0.y) * 0.5f - cv.d(10);
  dusk::dashedLine(cv.dl, ImVec2(x0, yc), ImVec2(x1, yc), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  const double pw = ref ? 0.458 - 0.432 * pw01 : 0.5 - 0.45 * pw01;
  constexpr int N = 160;
  ImVec2 pts[N];
  const int n = (pul ? 1 : 0) + (saw ? 1 : 0) + (sub ? 1 : 0);
  for (int i = 0; i < N; ++i) {
    const double ph = static_cast<double>(i) / (N - 1);
    const double q = std::fmod(ph * 2.0, 1.0);
    double v = 0;
    if (saw) v += 2 * q - 1;
    if (pul) v += q < pw ? 1 : -1;
    if (sub) v += (ph < 0.5 ? 1 : -1) * subLv;
    v /= std::max(1, n);
    pts[i] = ImVec2(x0 + static_cast<float>(ph) * (x1 - x0), yc - static_cast<float>(std::clamp(v, -1.0, 1.0)) * amp);
  }
  dusk::glowPoly(cv.dl, pts, N, n ? col : cv.c.textFaint, cv.d(1.5f), cv.c.dark);
}

// An envelope's shape from its four positions (the times follow the engine's law tables).
void envShape(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, ImU32 col, double a, double d, double s, double r) {
  const float x0 = p0.x + cv.d(5), x1 = p1.x - cv.d(5), y0 = p0.y + cv.d(6), y1 = p1.y - cv.d(5);
  dusk::dashedLine(cv.dl, ImVec2(x0, y1), ImVec2(x1, y1), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  const double wa = 0.05 + a, wd = 0.05 + d, wh = 0.6, wr = 0.05 + r, tot = wa + wd + wh + wr;
  auto X = [&](double u) { return x0 + static_cast<float>(u / tot) * (x1 - x0); };
  auto Y = [&](double v) { return y1 - static_cast<float>(v) * (y1 - y0); };
  constexpr int N = 64;
  ImVec2 pts[N];
  for (int i = 0; i < N; ++i) {
    const double u = tot * i / (N - 1);
    double v;
    if (u < wa) v = u / wa;
    else if (u < wa + wd) v = s + (1 - s) * std::exp(-4.0 * (u - wa) / wd);
    else if (u < wa + wd + wh) v = s + (1 - s) * std::exp(-4.0);
    else v = (s + (1 - s) * std::exp(-4.0)) * std::exp(-4.6 * (u - wa - wd - wh) / wr);
    pts[i] = ImVec2(X(u), Y(v));
  }
  dusk::fillUnder(cv.dl, pts, N, y1, col, 0.20f, 0.0f, y0);
  dusk::glowPoly(cv.dl, pts, N, col, cv.d(1.5f), cv.c.dark);
}

// cleanup-079: a log-frequency response well (20 Hz .. 20 kHz, +18 .. -36 dB) of the filter at C4, from the engine's
// own cutoff law and ladder (dco::filterCutoffHz / filterMagDb), with its cutoff marked.
void filterGraph(const dusk::Canvas& cv, uint64_t key, const PluginState& st, ImVec2 p0, ImVec2 p1, ImU32 col, bool ref, bool one, double sr) {
  const double kf = pv(st, DcKeyFollow), cut = pv(st, DcCutoff), res = pv(st, DcReso);
  const int slope = one ? 3 : std::clamp(static_cast<int>(std::lround(pv(st, DcSlope, 1.0))), 0, 3);
  const double fc = dco::filterCutoffHz(cut, kf, 60.0, ref, sr);
  constexpr int N = 129;
  const livegraph::Curve& resp = livegraph::memo<livegraph::Curve>(key, 0x44434654).get(
      livegraph::Hasher().d(fc).d(res).d(slope).d(ref ? 1 : 0).d(sr).value(), [&](livegraph::Curve& o) {
        o.resize(N);
        for (int i = 0; i < N; ++i) o[static_cast<size_t>(i)] = static_cast<float>(dco::filterMagDb(20.0 * std::pow(1000.0, i / 128.0), fc, res, slope, ref, sr));
      });
  const float x0 = p0.x + cv.d(5), x1 = p1.x - cv.d(5), y0 = p0.y + cv.d(5), y1 = p1.y - cv.d(4);
  constexpr float kTop = 18.0f, kBot = -36.0f;
  auto Y = [&](float db) { return y0 + (y1 - y0) * (kTop - std::clamp(db, kBot, kTop)) / (kTop - kBot); };
  for (double f : {100.0, 1000.0, 10000.0}) {
    const float x = x0 + (x1 - x0) * static_cast<float>(std::log10(f / 20.0) / 3.0);
    cv.dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), cv.c.gridSub, 1.0f);
  }
  dusk::dashedLine(cv.dl, ImVec2(x0, Y(0)), ImVec2(x1, Y(0)), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  ImVec2 pts[N];
  for (int i = 0; i < N; ++i) pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / 128.0f, Y(resp[static_cast<size_t>(i)]));
  cv.dl->PushClipRect(p0, p1, true);
  dusk::fillUnder(cv.dl, pts, N, y1, col, 0.20f, 0.0f, y0);
  dusk::glowPoly(cv.dl, pts, N, col, cv.d(1.5f), cv.c.dark);
  const float xc = x0 + (x1 - x0) * static_cast<float>(std::clamp(std::log10(fc / 20.0) / 3.0, 0.0, 1.0));
  cv.dl->AddLine(ImVec2(xc, y0), ImVec2(xc, y1), theme::withAlpha(col, 0.45f), 1.0f);
  cv.dl->PopClipRect();
}

// cleanup-079: the saturation's transfer (input across, output up, -1 .. 1) with the straight line under it.
void satGraph(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, ImU32 col, double amount, bool ref) {
  const float x0 = p0.x + cv.d(6), x1 = p1.x - cv.d(6), y0 = p0.y + cv.d(6), y1 = p1.y - cv.d(6);
  const float xm = (x0 + x1) * 0.5f, ym = (y0 + y1) * 0.5f;
  cv.dl->AddLine(ImVec2(xm, y0), ImVec2(xm, y1), cv.c.gridSub, 1.0f);
  cv.dl->AddLine(ImVec2(x0, ym), ImVec2(x1, ym), cv.c.gridSub, 1.0f);
  dusk::dashedLine(cv.dl, ImVec2(x0, y1), ImVec2(x1, y0), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  constexpr int N = 97;
  ImVec2 pts[N];
  for (int i = 0; i < N; ++i) {
    const double x = -1.0 + 2.0 * i / (N - 1);
    const double y = std::clamp(dco::satCurve(x, amount, ref), -1.0, 1.0);
    pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / (N - 1), ym - static_cast<float>(y) * (y1 - y0) * 0.5f);
  }
  dusk::glowPoly(cv.dl, pts, N, col, cv.d(1.5f), cv.c.dark);
}

// B2: the panel and engine switches on the plugin header row (drawn alone, a device chain card keeps them
// in its title band).
const char* const kPanels[2] = {"Two DCO", "One DCO"};
const char* const kModels[2] = {"Classic", "Reference"};
pui::HeaderParts dcoHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  p.switchesW = hdr::width(hdr::segW(nullptr, kPanels, 2) + hdr::kGap + hdr::segW("Engine", kModels, 2));
  p.switches = [](App& a2, const PluginTarget& t2) {
    hdr::seg(a2, t2, DcPanel, nullptr, kPanels, 2, "Panel: the two-oscillator panel or the classic one-oscillator panel");
    hdr::seg(a2, t2, DcModel, "Engine", kModels, 2, "Engine: Classic (the first engine, kept for older projects) or Reference");
    hdr::end();
  };
  return p;
}
const pui::HeaderPartsReg kDcoHeader(kType, dcoHeader);

}  // namespace

void drawDcoSynthEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID(kType);
  // B2: under the plugin header the title band (and its switches) is left out: they are on the header row.
  const bool hdr = pui::headerDrawn(t);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  const auto& C = cv.c;
  const bool one = std::lround(pv(st, DcPanel)) == PanelOne;
  const bool ref = std::lround(pv(st, DcModel, 1)) == 1;
  const ImU32 colMain = C.hot, colDco1 = C.hot, colX = theme::litRole(theme::role::kMute), colDco2 = theme::litRole(theme::role::kGraph),
              colMix = C.hot, colFlt = theme::litRole(theme::role::kMute), colHp = theme::litRole(theme::role::kPlay),
              colAmp = theme::litRole(theme::role::kPlay), colEnv = theme::litRole(theme::role::kPlay),
              colLfo = theme::litRole(theme::role::kLfo[0]), colVoice = theme::litRole(theme::role::kGraph),
              colArp = theme::litRole(theme::role::kLfo[1]), colMx = theme::litRole(theme::role::kGraph), colCho = C.hot,
              colFx = theme::litRole(theme::role::kDelete);
  using Fmt = std::function<std::string(double)>;
  auto fad = [&](int p, float cx, float y, float th, const char* l, float cw, ImU32 col, const Fmt& f = b16::pct0) {
    duskx::vFader(a, t, cv, p, cx, y, th, l, cw, col, true, f);
  };
  auto tog = [&](int p, float x, float y, float w, const char* l, ImU32 col) { duskx::toggleTone(a, t, cv, p, x, y, w, 22, l, true, col, 9.4f); };
  auto seg = [&](int p, float x, float y, float w, const char* const* ls, int n, ImU32 col) {
    duskx::segSwitchTone(a, t, cv, p, x, y, w, 22, ls, n, col, 9.4f);
  };
  auto combo = [&](int p, float x, float y, float w, const char* l, ImU32 col) { duskx::comboFieldCompact(a, t, cv, p, x, y, w, 22, l, col, 9.4f); };
  auto knob = [&](int p, float cx, float y, float d, const char* l, float cw, ImU32 col, const Fmt& f = b16::pct0) {
    duskx::knobCompact(a, t, cv, p, cx, y, d, l, cw, col, false, false, f);
  };
  auto cellX = [](float x0, float w, int n, int i) { return x0 + w / static_cast<float>(n) * (static_cast<float>(i) + 0.5f); };

  // ---- title band with the panel and engine switches
  if (!hdr) {
    hdr::noteOwnBand(kType);
    duskx::titleBand(a, cv, kType, 0, 0, kW, 330);
    seg(DcPanel, 750, 9, 150, kPanels, 2, colMain);
    seg(DcModel, 908, 9, 160, kModels, 2, colMain);
  }

  // ---- master strip (y 44..120)
  {
    b16::block(cv, 12, 44, kW - 24, 76, 0, "MASTER");
    tog(DcHold, 22, 70, 80, "Hold", colMain);
    static const char* oct[3] = {"-1", "0", "+1"};
    seg(DcOctave, 110, 70, 120, oct, 3, colMain);
    auto [w0, w1] = dusk::well(cv, 240, 54, 450, 56);
    duskx::outputScope(a, t, cv, w0, w1, colMain);
    static const int ps[5] = {DcXOffset, DcYOffset, DcMasterTune, DcVolume, DcPan};
    static const char* ls[5] = {"X offset", "Y offset", "Tune", "Volume", "Pan"};
    for (int i = 0; i < 5; ++i)
      knob(ps[i], cellX(698, 360, 5, i), 54, 26, ls[i], 66, i == 3 ? colMain : 0, i == 2 ? Fmt(bipPct) : i == 4 ? Fmt(panTxt) : Fmt(b16::pct0));
  }

  // ---- row 2 (y 128..388): top line 152, switches 210, faders 240 (80 tall), bottom line 356
  constexpr float R2 = 128, H2 = 260, T2 = 152, W2 = 210, F2 = 240, B2 = 356;
  static const char* pwSrc[3] = {"LFO", "Man", "Env"};
  {  // DCO 1
    char right[32];
    std::snprintf(right, sizeof right, "PW source %s", pwSrc[std::clamp(static_cast<int>(std::lround(pv(st, DcDco1PwSrc))), 0, 2)]);
    b16::block(cv, 12, R2, 330, H2, colDco1, "DCO 1", right, C.textDim);
    auto [w0, w1] = dusk::well(cv, 22, T2, 310, 52);
    dcoWave(cv, w0, w1, colDco1, pv(st, DcDco1Pulse) >= 0.5, pv(st, DcDco1Saw, 1) >= 0.5, pv(st, DcDco1Sub) >= 0.5, pv(st, DcDco1Pw),
            pv(st, DcDco1SubLevel, 1), ref);
    tog(DcDco1Pulse, 22, W2, 100, "Pulse", colDco1);
    tog(DcDco1Saw, 126.67f, W2, 100.67f, "Saw", colDco1);
    tog(DcDco1Sub, 231.33f, W2, 100.67f, "Sub", colDco1);
    static const int ps[6] = {DcLfo1ToDco1, DcLfo2ToDco1, DcEnv2ToDco1, DcDco1Pw, DcDco1SubLevel, DcDco1SubPhase};
    static const char* ls[6] = {"LFO 1", "LFO 2", "Env 2", "PW", "Sub", "Phase"};
    for (int i = 0; i < 6; ++i) fad(ps[i], cellX(22, 310, 6, i), F2, 80, ls[i], 46, colDco1);
    seg(DcDco1PwSrc, 22, B2, 110, pwSrc, 3, colDco1);
    tog(DcLfo1ToDco1Wide, 136, B2, 96, "LFO 1 wide", colDco1);
    tog(DcLfo2ToDco1Wide, 236, B2, 96, "LFO 2 wide", colDco1);
  }
  {  // cross mod
    b16::block(cv, 350, R2, 150, H2, colX, "CROSS MOD");
    combo(DcXmod12Shape, 360, T2, 130, "1 > 2", colX);
    combo(DcXmod21Shape, 360, T2 + 28, 130, "2 > 1", colX);
    tog(DcSync, 360, W2, 130, "Hard sync", colX);
    fad(DcXmod12, cellX(360, 130, 2, 0), F2, 80, "1 > 2", 58, colX);
    fad(DcXmod21, cellX(360, 130, 2, 1), F2, 80, "2 > 1", 58, colX);
  }
  {  // DCO 2
    char right[40];
    std::snprintf(right, sizeof right, "%s, %s", semi2(pv(st, DcDco2Semi, 0.5)).c_str(), detune(pv(st, DcDco2Detune, 0.33)).c_str());
    b16::block(cv, 508, R2, 380, H2, colDco2, "DCO 2", right, colDco2);
    tog(DcDco2On, 518, T2, 100, "On", colDco2);
    duskx::valueBarCompact(a, t, cv, DcDco2Semi, 518, T2 + 28, 100, 24, "Pitch", colDco2, 9.4f, semi2);
    auto [w0, w1] = dusk::well(cv, 626, T2, 252, 52);
    dcoWave(cv, w0, w1, colDco2, pv(st, DcDco2Pulse) >= 0.5, pv(st, DcDco2Saw, 1) >= 0.5, pv(st, DcDco2Sub) >= 0.5, pv(st, DcDco2Pw),
            pv(st, DcDco2SubLevel, 1), ref);
    const float tw = (360 - 8) / 3.0f;
    tog(DcDco2Pulse, 518, W2, tw, "Pulse", colDco2);
    tog(DcDco2Saw, 518 + tw + 4, W2, tw, "Saw", colDco2);
    tog(DcDco2Sub, 518 + 2 * (tw + 4), W2, tw, "Sub", colDco2);
    static const int ps[7] = {DcLfo1ToDco2, DcLfo2ToDco2, DcEnv2ToDco2, DcDco2Pw, DcDco2SubLevel, DcDco2SubPhase, DcDco2Detune};
    static const char* ls[7] = {"LFO 1", "LFO 2", "Env 2", "PW", "Sub", "Phase", "Detune"};
    for (int i = 0; i < 7; ++i) fad(ps[i], cellX(518, 360, 7, i), F2, 80, ls[i], 46, colDco2, i == 6 ? Fmt(detune) : Fmt(b16::pct0));
    seg(DcDco2PwSrc, 518, B2, 120, pwSrc, 3, colDco2);
    tog(DcLfo1ToDco2Wide, 642, B2, 116, "LFO 1 wide", colDco2);
    tog(DcLfo2ToDco2Wide, 762, B2, 116, "LFO 2 wide", colDco2);
    if (one) unusedWash(cv, 508, R2, 380, H2, "two DCO panel only");
  }
  {  // mixer: tall faders ending on the row's fader line
    b16::block(cv, 896, R2, 172, H2, colMix, "MIXER");
    static const int ps[4] = {DcDco1Level, DcDco2Level, DcNoise, DcAm};
    static const char* ls[4] = {"DCO 1", "DCO 2", "Noise", "1/2 AM"};
    for (int i = 0; i < 4; ++i) fad(ps[i], cellX(906, 152, 4, i), T2, F2 + 80 - T2, ls[i], 36, colMix);
    if (one) unusedWash(cv, 906, T2 - 4, 76, H2 - 30, "fixed");
  }

  // ---- row 3 (y 396..632): top lines 420 and 448, faders at 484 (110 tall)
  constexpr float R3 = 396, H3 = 236, T3 = 420, T3b = 448, T3c = 476, F3 = 506, FH3 = 88;
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;
  {  // filter: its response over the controls (the engine's laws at C4), then slope, polarity and FM on one line
    const double fc = dco::filterCutoffHz(pv(st, DcCutoff), pv(st, DcKeyFollow), 60.0, ref, sr);
    char right[32];
    if (fc >= 1000.0) std::snprintf(right, sizeof right, "%.1f kHz at C4", fc / 1000.0);
    else std::snprintf(right, sizeof right, "%.0f Hz at C4", fc);
    b16::block(cv, 12, R3, 316, H3, colFlt, "FILTER", right, C.textDim);
    auto [g0, g1] = dusk::well(cv, 22, T3, 296, 50);
    filterGraph(cv, t.key(), st, g0, g1, colFlt, ref, one, sr);
    static const char* slope[4] = {"6 dB", "12 dB", "18 dB", "24 dB"};
    seg(DcSlope, 22, T3c, 140, slope, 4, colFlt);
    if (one) unusedWash(cv, 20, T3c - 2, 144, 26, "24 dB here");
    static const char* pol[2] = {"Env +", "Env -"};
    seg(DcEnvPolarity, 166, T3c, 72, pol, 2, colFlt);
    combo(DcFilterFmShape, 242, T3c, 76, "FM", colFlt);
    static const int ps[7] = {DcCutoff, DcReso, DcEnv1ToCut, DcLfo1ToCut, DcLfo2ToCut, DcKeyFollow, DcFilterFm};
    static const char* ls[7] = {"Cutoff", "Res", "Env 1", "LFO 1", "LFO 2", "Key", "FM"};
    for (int i = 0; i < 7; ++i) fad(ps[i], cellX(22, 296, 7, i), F3, FH3, ls[i], 40, colFlt);
  }
  {  // high pass
    b16::block(cv, 336, R3, 66, H3, colHp, "HP");
    tog(DcHpfOn, 346, T3, 46, "On", colHp);
    fad(DcHpf, 369, F3, FH3, "Freq", 44, colHp);
  }
  {  // amp
    b16::block(cv, 410, R3, 86, H3, colAmp, "AMP");
    combo(DcVcaSrc, 420, T3, 66, nullptr, colAmp);
    tog(DcVcaSmooth, 420, T3b, 66, "Smooth", colAmp);
    fad(DcVelVol, 453, F3, FH3, "Velocity", 62, colAmp);
  }
  for (int e = 0; e < 2; ++e) {  // envelopes
    ImGui::PushID(400 + e);
    const float x = 504 + 132 * static_cast<float>(e);
    const int b = e == 0 ? DcEnv1A : DcEnv2A;
    b16::block(cv, x, R3, 124, H3, colEnv, e == 0 ? "ENV 1" : "ENV 2");
    auto [w0, w1] = dusk::well(cv, x + 10, T3, 104, 50);
    envShape(cv, w0, w1, colEnv, pv(st, b), pv(st, b + 1, 0.5), pv(st, b + 2, 0.5), pv(st, b + 3));
    dusk::graphDrag(a, t, "##envgraph", w0, w1, b, b + 2, "Envelope: drag sideways for attack, up or down for sustain");
    static const char* ls[4] = {"A", "D", "S", "R"};
    for (int i = 0; i < 4; ++i) fad(b + i, cellX(x + 10, 104, 4, i), F3, FH3, ls[i], 24, colEnv);
    ImGui::PopID();
  }
  static const char* trig[2] = {"Free", "Key"};
  {  // LFO 1
    b16::block(cv, 768, R3, 142, H3, colLfo, "LFO 1");
    seg(DcLfo1Trig, 778, T3, 122, trig, 2, colLfo);
    tog(DcLfo1Sync, 778, T3b, 59, "Sync", colLfo);
    tog(DcLfo1PhaseOn, 841, T3b, 59, "Retrig", colLfo);
    fad(DcLfo1Rate, cellX(778, 122, 3, 0), F3, FH3, "Rate", 38, colLfo);
    fad(DcLfo1Delay, cellX(778, 122, 3, 1), F3, FH3, "Delay", 38, colLfo);
    fad(DcLfo1Phase, cellX(778, 122, 3, 2), F3, FH3, "Phase", 38, colLfo, degTxt);
  }
  {  // LFO 2
    b16::block(cv, 918, R3, 150, H3, colLfo, "LFO 2");
    combo(DcLfo2Shape, 928, T3, 72, nullptr, colLfo);
    seg(DcLfo2Trig, 1004, T3, 54, trig, 2, colLfo);
    tog(DcLfo2Sync, 928, T3b, 63, "Sync", colLfo);
    tog(DcLfo2PhaseOn, 995, T3b, 63, "Retrig", colLfo);
    fad(DcLfo2Rate, cellX(928, 130, 3, 0), F3, FH3, "Rate", 40, colLfo);
    fad(DcLfo2Delay, cellX(928, 130, 3, 1), F3, FH3, "Delay", 40, colLfo);
    fad(DcLfo2Phase, cellX(928, 130, 3, 2), F3, FH3, "Phase", 40, colLfo, degTxt);
  }

  // ---- row 4 (y 640..880): lines at 664 and 692, controls from 722
  constexpr float R4 = 640, H4 = 240, L1 = 664, L2 = 692, K1 = 722, K2 = 778;
  {  // voice
    b16::block(cv, 12, R4, 170, H4, colVoice, "VOICE");
    tog(DcLfoTrigger, 22, L1, 150, "LFO trigger", colVoice);
    static const char* pm[2] = {"Exp", "Lin"};
    seg(DcPortaMode, 22, L2, 150, pm, 2, colVoice);
    knob(DcPorta, cellX(22, 150, 2, 0), K1 + 4, 34, "Porta", 70, colVoice);
    knob(DcBend, cellX(22, 150, 2, 1), K1 + 4, 34, "Bend", 70, colVoice);
    tog(DcMono, 22, 812, 73, "Mono", colVoice);
    tog(DcLegato, 99, 812, 73, "Legato", colVoice);
    tog(DcRetrig, 22, 840, 73, "Retrig", colVoice);
    tog(DcRelease, 99, 840, 73, "Release", colVoice);
  }
  {  // arpeggiator
    b16::block(cv, 190, R4, 190, H4, colArp, "ARPEGGIATOR");
    tog(DcArpOn, 200, L1, 70, "Arp", colArp);
    static const char* rng[3] = {"1 oct", "2 oct", "3 oct"};
    seg(DcArpRange, 274, L1, 96, rng, 3, colArp);
    if (!one) {
      combo(DcArpMode, 200, L2, 170, "Mode", colArp);
    } else {  // the one-DCO panel plays three modes, stored on the 0, 4 and 8 positions
      static const char* am[3] = {"Up", "Down", "Up & down"};
      const int cur = std::clamp(static_cast<int>(std::lround(pv(st, DcArpMode) / 4.0)), 0, 2);
      const ParamId pid = t.pid(DcArpMode);
      const auto desc = describeParam(a.doc.song(), pid);
      const float sw = (170 - 8) / 3.0f;
      for (int i = 0; i < 3; ++i) {
        ImGui::PushID(500 + i);
        const ImVec2 p0 = cv.p(200 + (sw + 4) * static_cast<float>(i), L2), p1 = cv.p(200 + (sw + 4) * static_cast<float>(i) + sw, L2 + 22);
        ImGui::SetCursorScreenPos(p0);
        const bool clicked = ImGui::InvisibleButton("##am", ImVec2(p1.x - p0.x, p1.y - p0.y));
        audit::bindControl(pid);
        pui::devItemHere(pid);
        const bool hov = ImGui::IsItemHovered();
        if (desc) pui::paramMenuItem(a, pid, *desc);
        if (hov) a.setHint(std::string("Arp mode: ") + am[i] + "   (right-click for menu)");
        if (clicked && cur != i) {
          PluginState ns = st;
          ns.params[static_cast<size_t>(DcArpMode)] = static_cast<float>(i * 4);
          setPluginState(a, t, ns, "Arp mode");
        }
        if (cur == i) b16::faceOn(cv, p0, p1, colArp);
        else b16::faceOff(cv, p0, p1, hov);
        ImGui::PushFont(nullptr, cv.font(9.4f));
        theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.4f), p0, p1, cur == i ? C.textHi : C.text, am[i]);
        ImGui::PopFont();
        ImGui::PopID();
      }
    }
    // (cleanup-079: on the voice card's lines: knobs at its knob line, the switches on its switch line)
    knob(DcArpRate, cellX(200, 170, 2, 0), K1 + 4, 34, "Rate", 70, colArp);
    knob(DcArpGate, cellX(200, 170, 2, 1), K1 + 4, 34, "Gate", 70, colArp);
    tog(DcArpSync, 200, 812, 83, "Sync", colArp);
    tog(DcArpVariant, 287, 812, 83, "Classic", colArp);
  }
  {  // matrix: all eight slots
    b16::block(cv, 388, R4, 270, H4, colMx, "MOD MATRIX");
    b16::label(cv, 398, L1 - 1, "SOURCE");
    b16::label(cv, 502, L1 - 1, "TARGET");
    b16::label(cv, 606, L1 - 1, "AMOUNT");
    for (int r = 0; r < kDcMatrix; ++r) {
      ImGui::PushID(600 + r);
      const float y = 684 + 24 * static_cast<float>(r);
      duskx::comboFieldCompact(a, t, cv, DcMxSrc1 + r, 398, y, 100, 20, nullptr, 0, 9.2f);
      duskx::comboFieldCompact(a, t, cv, DcMxDst1 + r, 502, y, 100, 20, nullptr, 0, 9.2f);
      duskx::valueBarCompact(a, t, cv, DcMxAmt1 + r, 606, y, 42, 20, nullptr, colMx, 9.2f, bipPct, colMx);
      ImGui::PopID();
    }
  }
  {  // chorus
    b16::block(cv, 666, R4, 100, H4, colCho, "CHORUS");
    {  // cleanup-079: the four modes as buttons on the row's two switch lines (a menu left the card half empty)
      static const char* modes[4] = {"Off", "I", "II", "I+II"};
      const int cur = std::clamp(static_cast<int>(std::lround(pv(st, DcChorus))), 0, 3);
      const ParamId pid = t.pid(DcChorus);
      const auto desc = describeParam(a.doc.song(), pid);
      for (int i = 0; i < 4; ++i) {
        ImGui::PushID(520 + i);
        const float bx = 676 + 42 * static_cast<float>(i % 2), by = i < 2 ? L1 : L2;
        const ImVec2 p0 = cv.p(bx, by), p1 = cv.p(bx + 38, by + 22);
        ImGui::SetCursorScreenPos(p0);
        const bool clicked = ImGui::InvisibleButton("##cho", ImVec2(p1.x - p0.x, p1.y - p0.y));
        audit::bindControl(pid);
        pui::devItemHere(pid);
        const bool hov = ImGui::IsItemHovered();
        if (desc) pui::paramMenuItem(a, pid, *desc);
        if (hov) a.setHint(std::string("Chorus: ") + modes[i] + "   (right-click for menu)");
        if (clicked && cur != i) {
          PluginState ns = st;
          ns.params[static_cast<size_t>(DcChorus)] = static_cast<float>(i);
          setPluginState(a, t, ns, "Chorus");
        }
        if (cur == i) b16::faceOn(cv, p0, p1, colCho);
        else b16::faceOff(cv, p0, p1, hov);
        ImGui::PushFont(nullptr, cv.font(9.4f));
        theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.4f), p0, p1, cur == i ? C.textHi : C.text, modes[i]);
        ImGui::PopFont();
        ImGui::PopID();
      }
    }
    knob(DcChorusNoise, 716, K1 + 4, 34, "Noise", 76, colCho);
    tog(DcChorusGate, 676, 812, 80, "Gate", colCho);
  }
  {  // effects on tabs
    b16::block(cv, 774, R4, 294, H4, colFx, "EFFECTS", "each tab has its own On", C.textDim);
    int& page = fxPages()[t.key()];
    static const char* tabs[5] = {"Sat", "Ensemble", "EQ", "Delay", "Reverb"};
    static const int tabOn[5] = {DcSatOn, DcEnsOn, DcEqOn, DcDlyOn, DcRevOn};
    const float tw = (274 - 8) / 5.0f;
    for (int i = 0; i < 5; ++i) {
      ImGui::PushID(700 + i);
      const ImVec2 p0 = cv.p(784 + (tw + 2) * static_cast<float>(i), L1), p1 = cv.p(784 + (tw + 2) * static_cast<float>(i) + tw, L1 + 22);
      ImGui::SetCursorScreenPos(p0);
      if (ImGui::InvisibleButton("##fxtab", ImVec2(p1.x - p0.x, p1.y - p0.y))) page = i;
      const bool hov = ImGui::IsItemHovered();
      if (hov) a.setHint(std::string("Show the ") + tabs[i] + " controls");
      if (page == i) b16::faceOn(cv, p0, p1, colFx);
      else b16::faceOff(cv, p0, p1, hov);
      const bool lit = pv(st, tabOn[i]) >= 0.5;
      cv.dl->AddCircleFilled(ImVec2(p0.x + cv.d(7), (p0.y + p1.y) * 0.5f), cv.d(2.4f), lit ? C.led : theme::withAlpha(C.textFaint, 0.6f), 10);
      ImGui::PushFont(nullptr, cv.font(9.2f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.2f), ImVec2(p0.x + cv.d(8), p0.y), p1, page == i ? C.textHi : C.text, tabs[i]);
      ImGui::PopFont();
      ImGui::PopID();
    }
    const float fx0 = 784, fw = 274;
    page = std::clamp(page, 0, 4);
    switch (page) {
      case 0: {
        tog(DcSatOn, fx0, L2, 70, "On", colFx);
        tog(DcSatHq, fx0 + 74, L2, 70, "HQ", colFx);
        static const char* pp[2] = {"Pre", "Post"};
        seg(DcSatPost, fx0 + 148, L2, 126, pp, 2, colFx);
        knob(DcSatAmount, cellX(fx0, fw, 5, 0), K1, 30, "Amount", 50, colFx);
        {  // cleanup-079: the transfer at this amount, from the engine's own curve
          auto [w0, w1] = dusk::well(cv, fx0 + 60, K1, fw - 60, 146);
          satGraph(cv, w0, w1, pv(st, DcSatOn) >= 0.5 ? colFx : C.textFaint, pv(st, DcSatAmount), ref);
          duskx::tag(cv, fx0 + 68, K1 + 6, ref ? "tanh" : "soft clip", C.textDim, false);
        }
        break;
      }
      case 1: {
        tog(DcEnsOn, fx0, L2, 70, "On", colFx);
        static const char* ln[2] = {"2 lines", "4 lines"};
        seg(DcEnsLines, fx0 + 74, L2, 200, ln, 2, colFx);
        static const int ps[10] = {DcEnsDelay, DcEnsFb, DcEnsDepth, DcEnsRate, DcEnsMove, DcEnsMoveRate, DcEnsHighPass, DcEnsLowPass, DcEnsPhase, DcEnsMix};
        static const char* ls[10] = {"Delay", "Feedback", "Depth", "Rate", "Move", "Move rate", "High pass", "Low pass", "Phase", "Mix"};
        for (int i = 0; i < 10; ++i) knob(ps[i], cellX(fx0, fw, 5, i % 5), i < 5 ? K1 : K2, 24, ls[i], 50, colFx);
        break;
      }
      case 2: {
        tog(DcEqOn, fx0, L2, 70, "On", colFx);
        static const char* bands[3] = {"Low", "Mid", "High"};
        for (int b = 0; b < 3; ++b) {
          char g[16], f[16], q[16];
          std::snprintf(g, sizeof g, "%s gain", bands[b]);
          std::snprintf(f, sizeof f, "%s freq", bands[b]);
          std::snprintf(q, sizeof q, "%s Q", bands[b]);
          knob(DcEqGainLo + b, cellX(fx0, 150, 3, b), K1, 22, g, 48, colFx, bipPct);
          knob(DcEqFreqLo + b, cellX(fx0, 150, 3, b), K1 + 50, 22, f, 48, colFx);
          knob(DcEqQLo + b, cellX(fx0, 150, 3, b), K1 + 100, 22, q, 48, colFx);
        }
        auto [w0, w1] = dusk::well(cv, fx0 + 156, K1, fw - 156, 146);
        const double eqSr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;
        const livegraph::Curve& resp = livegraph::memo<livegraph::Curve>(t.key(), 0x44434551).get(
            livegraph::Hasher().floats(st.params).d(eqSr).value(), [&](livegraph::Curve& o) {
              double g01[3], f01[3], q01[3], gains[3], hz[3], qq[3];
              for (int k = 0; k < 3; ++k) g01[k] = pv(st, DcEqGainLo + k, 0.5), f01[k] = pv(st, DcEqFreqLo + k, 0.5), q01[k] = pv(st, DcEqQLo + k, 0.5);
              dcofx::ThreeBandEq::laws(ref, g01, f01, q01, gains, hz, qq);
              dcofx::ThreeBandEq eq;
              eq.configure(eqSr, true, gains, hz, qq);
              o.resize(129);
              for (int i = 0; i < 129; ++i)
                o[static_cast<size_t>(i)] = static_cast<float>(dsp::gainToDb(eq.magnitude(20.0 * std::pow(1000.0, i / 128.0), eqSr)));
            });
        const float x0 = w0.x + cv.d(5), x1 = w1.x - cv.d(5), y0 = w0.y + cv.d(6), y1 = w1.y - cv.d(6), ym = (y0 + y1) * 0.5f;
        dusk::dashedLine(cv.dl, ImVec2(x0, ym), ImVec2(x1, ym), C.gridLine, cv.d(2.0f), cv.d(3.0f));
        ImVec2 pts[129];
        for (int i = 0; i < 129; ++i)
          pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / 128.0f,
                          ym - std::clamp(resp[static_cast<size_t>(i)] / 18.0f, -1.0f, 1.0f) * (y1 - y0) * 0.5f);
        dusk::glowPoly(cv.dl, pts, 129, pv(st, DcEqOn) >= 0.5 ? colFx : C.textFaint, cv.d(1.5f), C.dark);
        duskx::tag(cv, fx0 + fw - 6, K1 + 4, "18 dB", C.textDim, true);
        break;
      }
      case 3: {
        tog(DcDlyOn, fx0, L2, 60, "On", colFx);
        tog(DcDlySync, fx0 + 64, L2, 60, "Sync", colFx);
        static const char* ft[4] = {"LP", "HP", "BP", "Off"};
        seg(DcDlyFbType, fx0 + 128, L2, 146, ft, 4, colFx);
        static const int ps[8] = {DcDlyInput, DcDlyTime, DcDlyRightTap, DcDlyFb, DcDlyFbCut, DcDlyStereo, DcDlyBlur, DcDlyTone};
        static const char* ls[8] = {"Input", "Time", "Right tap", "Feedback", "Fb cut", "Stereo", "Blur", "Tone"};
        for (int i = 0; i < 8; ++i) knob(ps[i], cellX(fx0, fw, 4, i % 4), i < 4 ? K1 : K2, 24, ls[i], 62, colFx);
        break;
      }
      default: {
        tog(DcRevOn, fx0, L2, 70, "On", colFx);
        static const char* ls[12] = {"Low cut", "High cut", "Predelay", "Pre fb", "Size", "Diffusion", "Decay", "Damping", "Width", "Dry", "Early", "Wet"};
        for (int i = 0; i < 12; ++i) knob(DcRevLowCut + i, cellX(fx0, fw, 6, i % 6), i < 6 ? K1 : K2, 24, ls[i], 44, colFx);
        break;
      }
    }
  }

  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::synths
