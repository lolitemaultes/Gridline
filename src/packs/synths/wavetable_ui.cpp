// Gridline — "synths" pack: Isoline editor (gl.wavetable), 1060 × 760 design.
//   title band (wordmark, tagline);
//   voice and master strip: voice mode, polyphony, glide, velocity, transpose, volume, the four macros
//     and the live output;
//   oscillators A and B: table, warp, the table's eight frames stacked as contour lines with the
//     playing (morphed and warped) cycle on top (drag: position sideways, warp amount up or down),
//     pitch, level, pan, unison; sub and noise;
//   the two filters with both real responses and their routing, the four envelopes (paged) drawn with
//     the engine's own curve, the four LFOs (paged) drawn from the engine's shapes;
//   the eight-slot modulation matrix and the effects chain (drive with its transfer curve, chorus,
//     delay, reverb).
// Every display is computed from the parameters with the engine's own maths (tables, warp, filter
// magnitude, envelope, LFO shape, drive curve) or is the instrument's real output.
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include "synths_dusk_ui.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::synths {

using i18n::tr;

namespace {

constexpr float kW = 1060.0f, kH = 760.0f;
constexpr const char* kType = "gl.wavetable";

struct WtView {
  int env = 0, lfo = 0;
  int fltDrag = 0;  // the filter the response graph drags (the one whose node is nearer the pointer)
};
std::map<uint64_t, WtView>& views() {
  static std::map<uint64_t, WtView> m;
  return m;
}

float pv(const PluginState& st, int k, float def = 0.0f) {
  audit::stateRead(k);
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? st.params[static_cast<size_t>(k)] : def;
}
int iv(const PluginState& st, int k, int def = 0) { return static_cast<int>(std::lround(pv(st, k, static_cast<float>(def)))); }
bool bv(const PluginState& st, int k) { return pv(st, k) >= 0.5f; }

double frameAt(const float* f, double p) {
  const double x = std::clamp(p - std::floor(p), 0.0, 0.999999) * kWtSize;
  const int i = static_cast<int>(x);
  const double t = x - i;
  return f[i] + (f[(i + 1) & (kWtSize - 1)] - f[i]) * t;
}

// One sample of oscillator k's cycle at phase p, as the engine reads it (wavetable_dsp.cpp oscSample):
// the two frames around the position morphed, the warp applied to the phase or the value.
double oscCycle(const PluginState& st, int k, double p, double other) {
  const int table = std::clamp(iv(st, wtOsc(k, WoTable)), 0, TblCount - 1);
  const int warp = std::clamp(iv(st, wtOsc(k, WoWarp)), 0, WarpCount - 1);
  const double a = std::clamp(static_cast<double>(pv(st, wtOsc(k, WoWarpAmt))), 0.0, 1.0);
  const double fpos = std::clamp(static_cast<double>(pv(st, wtOsc(k, WoPos))), 0.0, 1.0) * (kWtFrames - 1);
  const int f0 = std::min(kWtFrames - 2, static_cast<int>(fpos));
  const double mix = fpos - f0;
  const float* a0 = wavetableFrame(table, f0, 3);
  const float* a1 = wavetableFrame(table, f0 + 1, 3);
  auto rd = [&](double q) { return frameAt(a0, q) * (1.0 - mix) + frameAt(a1, q) * mix; };
  switch (warp) {
    case WarpBendPlus:
    case WarpBendMinus: {
      const double mid = warp == WarpBendPlus ? 0.5 - 0.45 * a : 0.5 + 0.45 * a;
      return rd(p < mid ? 0.5 * p / mid : 0.5 + 0.5 * (p - mid) / (1.0 - mid));
    }
    case WarpSync: return rd(p * (1.0 + 7.0 * a));
    case WarpMirror: {
      const double q = p < 0.5 ? 2.0 * p : 2.0 - 2.0 * p;
      return (1.0 - a) * rd(p) + a * rd(std::min(q, 0.999999));
    }
    case WarpCrush: {
      const double steps = std::pow(2.0, 1.0 + (1.0 - a) * 11.0);
      return std::round(rd(p) * steps) / steps;
    }
    case WarpFm: return rd(p + a * other);
    default: return rd(p);
  }
}

// The table's frames as stacked contour lines (back to front), the playing cycle on top.
void contourDisplay(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, int k, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const auto& C = cv.c;
  const bool on = bv(st, wtOsc(k, WoOn));
  const int table = std::clamp(iv(st, wtOsc(k, WoTable)), 0, TblCount - 1);
  const float W = p1.x - p0.x, H = p1.y - p0.y;
  const float dx = cv.d(9.0f), dy = cv.d(6.0f);
  const float padL = cv.d(10.0f), padT = cv.d(20.0f), padB = cv.d(8.0f);
  const float w = W - padL * 2.0f - dx * (kWtFrames - 1), h = H - padT - padB - dy * (kWtFrames - 1);
  const double fpos = std::clamp(static_cast<double>(pv(st, wtOsc(k, WoPos))), 0.0, 1.0) * (kWtFrames - 1);
  constexpr int N = 96;
  ImVec2 pts[N + 1];
  auto plane = [&](double f, float& ox, float& oy) {
    ox = p0.x + padL + dx * static_cast<float>(f);
    oy = p0.y + padT + dy * static_cast<float>(kWtFrames - 1 - f);
  };
  for (int f = kWtFrames - 1; f >= 0; --f) {
    const float* fr = wavetableFrame(table, f, 3);
    float ox, oy;
    plane(f, ox, oy);
    for (int i = 0; i <= N; ++i) {
      const double ph = static_cast<double>(i) / N;
      pts[i] = ImVec2(ox + w * static_cast<float>(ph), oy + h * 0.5f - static_cast<float>(frameAt(fr, ph)) * h * 0.42f);
    }
    const float near = 1.0f - std::min(1.0f, static_cast<float>(std::fabs(f - fpos)) / 2.5f);
    cv.dl->AddPolyline(pts, N + 1, theme::withAlpha(on ? theme::mix(C.textFaint, col, near * 0.6f) : C.textFaint, 0.30f + 0.35f * near), 0,
                       1.0f);
  }
  float ox, oy;
  plane(fpos, ox, oy);
  const int other = 1 - k;
  const bool otherOn = bv(st, wtOsc(other, WoOn));
  for (int i = 0; i <= N; ++i) {
    const double ph = static_cast<double>(i) / N;
    const double o = otherOn ? oscCycle(st, other, ph, 0.0) : 0.0;
    pts[i] = ImVec2(ox + w * static_cast<float>(ph), oy + h * 0.5f - static_cast<float>(std::clamp(oscCycle(st, k, ph, o), -1.3, 1.3)) * h * 0.42f);
  }
  const ImU32 cc = on ? col : C.textDim;
  dusk::fillUnder(cv.dl, pts, N + 1, oy + h * 0.5f, cc, on ? 0.20f : 0.06f, 0.0f, oy);
  dusk::glowPoly(cv.dl, pts, N + 1, cc, cv.d(1.7f), C.dark && on);

  char buf[48];
  std::snprintf(buf, sizeof buf, "%s  \xC2\xB7  frame %.1f / %d", wavetableNames()[table], fpos + 1.0, kWtFrames);
  duskx::tag(cv, (p1.x - cv.o.x) / cv.s - 8.0f, (p0.y - cv.o.y) / cv.s + 5.0f, buf, C.textDim, true);
  const int uni = std::clamp(iv(st, wtOsc(k, WoUni), 1), 1, kWtMaxUnison);
  if (uni > 1) {
    std::snprintf(buf, sizeof buf, "%d voices", uni);
    duskx::tag(cv, (p0.x - cv.o.x) / cv.s + 8.0f, (p0.y - cv.o.y) / cv.s + 5.0f, buf, cc, false, true);
  }
  ImGui::PushID(k);
  dusk::graphDrag(a, t, "##scan", p0, p1, wtOsc(k, WoPos), wtOsc(k, WoWarpAmt),
                  std::string(k ? "Oscillator B" : "Oscillator A") + ": drag sideways to scan the table, up or down for the warp amount");
  gsf::live::item(("oscillators/oscillator[#osc:" + std::to_string(k + 1) + "]/scanGraph").c_str());
  ImGui::PopID();
}

// Both filters' responses on one log-frequency grid (the engine's MultiFilter::magnitude). Returns the
// screen positions of the two cutoff nodes.
void filterDisplay(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, double sr, const ImU32 cols[2], ImVec2 nodes[2]) {
  const auto& C = cv.c;
  const float padX = cv.d(6.0f), padT = cv.d(20.0f), padB = cv.d(15.0f);
  const float plotW = p1.x - p0.x - padX * 2.0f, plotBot = p1.y - padB, plotTop = p0.y + padT;
  const float y0 = plotTop + (plotBot - plotTop) * 0.40f;
  auto fx = [&](double hz) {
    return p0.x + padX + static_cast<float>(std::clamp(std::log(std::clamp(hz, 20.0, 20000.0) / 20.0) / std::log(1000.0), 0.0, 1.0)) * plotW;
  };
  auto dbY = [&](double db) { return gl::clampSafe(y0 - static_cast<float>(std::clamp(db, -36.0, 24.0)) * ((plotBot - plotTop) * 0.6f / 36.0f), plotTop, plotBot); };
  static const double kHz[3] = {100.0, 1000.0, 10000.0};
  static const char* kLbl[3] = {"100", "1k", "10k"};
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (int i = 0; i < 3; ++i) {
    const float gx = fx(kHz[i]);
    dusk::dashedLine(cv.dl, ImVec2(gx, plotTop), ImVec2(gx, plotBot), C.gridSub, cv.d(2.0f), cv.d(3.5f));
    const ImVec2 ts = ui::TextSizeExact(kLbl[i]);
    cv.dl->AddText(ImVec2(gx - ts.x * 0.5f, plotBot + cv.d(2.0f)), C.textDim, kLbl[i]);
  }
  ImGui::PopFont();
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, y0), ImVec2(p1.x - padX, y0), C.gridLine, cv.d(2.5f), cv.d(3.5f));
  constexpr int N = 120;
  ImVec2 pts[N + 1];
  for (int k = 1; k >= 0; --k) {
    const bool on = bv(st, wtFlt(k, WfOn));
    const int type = std::clamp(iv(st, wtFlt(k, WfType)), 0, FltModeCount - 1);
    const double cut = gl::clampSafe(static_cast<double>(pv(st, wtFlt(k, WfCutoff), 6000.0f)), 16.0, std::min(20000.0, sr * 0.45));
    const double res = std::clamp(static_cast<double>(pv(st, wtFlt(k, WfReso))), 0.0, 1.0);
    for (int i = 0; i <= N; ++i) {
      const double u = static_cast<double>(i) / N, hz = 20.0 * std::pow(1000.0, u);
      pts[i] = ImVec2(p0.x + padX + static_cast<float>(u) * plotW, dbY(dsp::gainToDb(MultiFilter::magnitude(type, hz, cut, res, sr))));
    }
    const ImU32 c = on ? cols[k] : theme::withAlpha(C.textFaint, 0.8f);
    if (on) dusk::fillUnder(cv.dl, pts, N + 1, plotBot, c, k == 0 ? 0.22f : 0.12f, 0.0f, plotTop);
    if (on) dusk::glowPoly(cv.dl, pts, N + 1, c, cv.d(1.6f), C.dark);
    else dusk::dashedLine(cv.dl, pts[0], pts[N], c, cv.d(3.0f), cv.d(3.0f));
    nodes[k] = ImVec2(fx(cut), dbY(dsp::gainToDb(MultiFilter::magnitude(type, cut, cut, res, sr))));
    if (on) {
      cv.dl->AddCircleFilled(nodes[k], cv.d(3.4f), C.wellBg, 16);
      cv.dl->AddCircle(nodes[k], cv.d(3.4f), c, 16, cv.d(1.7f));
    }
  }
  // Legend: each filter's type and cutoff.
  static const char* kModes[FltModeCount] = {"LP 12", "LP 24", "BP 12", "BP 24", "HP 12", "HP 24", "Notch", "Peak"};
  float lx = (p0.x - cv.o.x) / cv.s + 8.0f;
  for (int k = 0; k < 2; ++k) {
    char b[48];
    const double cut = pv(st, wtFlt(k, WfCutoff), 6000.0f);
    if (cut >= 1000.0) std::snprintf(b, sizeof b, "F%d %s  %.1f kHz", k + 1, kModes[std::clamp(iv(st, wtFlt(k, WfType)), 0, 7)], cut / 1000.0);
    else std::snprintf(b, sizeof b, "F%d %s  %d Hz", k + 1, kModes[std::clamp(iv(st, wtFlt(k, WfType)), 0, 7)], static_cast<int>(std::lround(cut)));
    if (!bv(st, wtFlt(k, WfOn))) std::snprintf(b, sizeof b, "F%d off", k + 1);
    duskx::tag(cv, lx, (p0.y - cv.o.y) / cv.s + 5.0f, b, bv(st, wtFlt(k, WfOn)) ? cols[k] : C.textDim, false, true);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    lx += ui::TextSizeExact(b).x / cv.s + 16.0f;
    ImGui::PopFont();
  }
}

// One LFO's shape over two cycles (the engine's lfoValue; the random shapes with a fixed seed).
void lfoDisplay(const dusk::Canvas& cv, const PluginState& st, int l, ImVec2 p0, ImVec2 p1, ImU32 col, bool used) {
  const auto& C = cv.c;
  const int shape = std::clamp(iv(st, wtLfo(l, WlShape)), 0, LfoShapeCount - 1);
  const float padX = cv.d(6.0f), padT = cv.d(17.0f), padB = cv.d(5.0f);
  const float cy = (p0.y + padT + p1.y - padB) * 0.5f, amp = (p1.y - padB - p0.y - padT) * 0.46f;
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, cy), ImVec2(p1.x - padX, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
  constexpr int N = 128;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double u = 2.0 * i / N;
    const uint64_t cyc = static_cast<uint64_t>(std::floor(u));
    const double v = lfoValue(shape, u - std::floor(u), cyc, static_cast<uint32_t>(l * 613 + 5));
    pts[i] = ImVec2(p0.x + padX + (p1.x - p0.x - padX * 2.0f) * static_cast<float>(i) / N, cy - static_cast<float>(v) * amp);
  }
  dusk::glowPoly(cv.dl, pts, N + 1, used ? col : C.textDim, cv.d(1.6f), C.dark && used);
  char b[48];
  const bool sync = bv(st, wtLfo(l, WlSync));
  static const char* kDivs[DivCount] = {"1/32", "1/16T", "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4", "1/4D", "1/2", "1 bar", "2 bars", "4 bars"};
  if (sync) std::snprintf(b, sizeof b, "tempo %s per cycle", kDivs[std::clamp(iv(st, wtLfo(l, WlDiv), Div1_4), 0, DivCount - 1)]);
  else std::snprintf(b, sizeof b, "%.2f Hz", static_cast<double>(pv(st, wtLfo(l, WlRate), 1.0f)));
  duskx::tag(cv, (p1.x - cv.o.x) / cv.s - 7.0f, (p0.y - cv.o.y) / cv.s + 4.0f, b, C.textDim, true);
}

void drawRightArrow(const dusk::Canvas& cv, ImVec2 c, float s, ImU32 col) {
  cv.dl->AddLine(ImVec2(c.x - s, c.y), ImVec2(c.x + s, c.y), col, 1.3f);
  cv.dl->AddLine(ImVec2(c.x + s * 0.3f, c.y - s * 0.7f), ImVec2(c.x + s, c.y), col, 1.3f);
  cv.dl->AddLine(ImVec2(c.x + s * 0.3f, c.y + s * 0.7f), ImVec2(c.x + s, c.y), col, 1.3f);
}

std::string fmtSemis(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%+d st", static_cast<int>(std::lround(v)));
  return b;
}
std::string fmtCents(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%+d ct", static_cast<int>(std::lround(v)));
  return b;
}
std::string fmtInt(double v) { return std::to_string(static_cast<int>(std::lround(v))); }
std::string fmtTime(double s) {
  char b[24];
  if (s < 1.0) std::snprintf(b, sizeof b, "%d ms", static_cast<int>(std::lround(s * 1000.0)));
  else std::snprintf(b, sizeof b, "%.2f s", s);
  return b;
}

}  // namespace

void drawWavetableEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  WtView& view = views()[t.key()];
  ImGui::PushID(kType);
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  const auto& C = cv.c;
  const ImU32 colA = C.hot, colB = theme::litRole(theme::role::kGraph), colSub = C.led, colFlt = colB;
  const ImU32 colMod = theme::litRole(theme::role::kStamp), colFx = theme::litRole(theme::role::kWarp);
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;

  duskx::titleBand(a, cv, kType, 0, 0, kW);

  // ---- voice, master, macros and the live output (y 44..106)
  dusk::card(cv, 12, 44, 1036, 62);
  static const char* kModes[3] = {"Poly", "Mono", "Legato"};
  duskx::segSwitchTone(a, t, cv, WtPlayMode, 22, 56, 162, 24, kModes, 3, colA, 10.0f);
  duskx::valueBarCompact(a, t, cv, WtVoices, 192, 56, 104, 24, "Voices", colA, 9.8f, fmtInt);
  duskx::knobCompact(a, t, cv, WtGlide, 334, 48, 26, "Glide", 54, colA, false, false, fmtTime);
  duskx::knobCompact(a, t, cv, WtVelAmp, 390, 48, 26, "Velocity", 54, colA, false, false, duskx::fmtPct01);
  duskx::knobCompact(a, t, cv, WtTranspose, 446, 48, 26, "Transpose", 54, colA, false, false, fmtSemis);
  duskx::knobCompact(a, t, cv, WtVolume, 502, 48, 26, "Volume", 54, colA, true, false, duskx::fmtPct01);
  cv.dl->AddLine(cv.p(540, 52), cv.p(540, 98), C.cardBorder, 1.0f);
  for (int m = 0; m < 4; ++m) {
    char lbl[12];
    std::snprintf(lbl, sizeof lbl, "Macro %d", m + 1);
    duskx::knobCompact(a, t, cv, WtMacro1 + m, 578.0f + 56.0f * static_cast<float>(m), 48, 26, lbl, 54, colMod, false, false, duskx::fmtPct01);
  }
  {
    auto [s0, s1] = dusk::well(cv, 776, 50, 262, 50);
    duskx::outputScope(a, t, cv, s0, s1, colFx, true);
  }

  // ---- oscillators A and B (y 114..368)
  for (int k = 0; k < 2; ++k) {
    ImGui::PushID(100 + k);
    const float x = 12.0f + 422.0f * static_cast<float>(k);
    const ImU32 col = k ? colB : colA;
    const bool on = bv(st, wtOsc(k, WoOn));
    dusk::card(cv, x, 114, 414, 254);
    dusk::cardStripe(cv, x, 114, 414, col);
    duskx::powerTitleToggle(a, t, cv, wtOsc(k, WoOn), x + 10, 122, 82, 20, k ? "Osc B" : "Osc A", col);  // K-544: 8 px from the Table box
    duskx::comboFieldCompact(a, t, cv, wtOsc(k, WoTable), x + 100, 122, 148, 20, "Table", on ? col : C.textDim, 9.6f);
    duskx::comboFieldCompact(a, t, cv, wtOsc(k, WoWarp), x + 254, 122, 150, 20, "Warp", on ? col : C.textDim, 9.6f);
    {
      auto [w0, w1] = dusk::well(cv, x + 10, 148, 394, 100);
      contourDisplay(a, t, cv, st, k, w0, w1, col);
    }
    struct K {
      int f;
      const char* l;
      std::function<std::string(double)> fmt;
    };
    const K r1[6] = {{WoPos, "Position", duskx::fmtPct01}, {WoWarpAmt, "Warp", duskx::fmtPct01}, {WoCoarse, "Coarse", fmtSemis},
                     {WoFine, "Fine", fmtCents},          {WoLevel, "Level", duskx::fmtPct01},  {WoPan, "Pan", duskx::fmtPan}};
    for (int i = 0; i < 6; ++i)
      duskx::knobCompact(a, t, cv, wtOsc(k, r1[i].f), x + 43.0f + 66.0f * static_cast<float>(i), 254, 26, r1[i].l, 64, col, i == 0, !on, r1[i].fmt);
    const K r2[5] = {{WoUni, "Unison", fmtInt}, {WoDetune, "Detune", duskx::fmtPct01}, {WoBlend, "Blend", duskx::fmtPct01},
                     {WoWidth, "Width", duskx::fmtPct01}, {WoPhase, "Phase", duskx::fmtPct01}};
    for (int i = 0; i < 5; ++i)
      duskx::knobCompact(a, t, cv, wtOsc(k, r2[i].f), x + 43.0f + 66.0f * static_cast<float>(i), 310, 26, r2[i].l, 64, col, false, !on, r2[i].fmt);
    duskx::toggleTone(a, t, cv, wtOsc(k, WoRandPhase), x + 340, 316, 66, 22, "Random", false, col, 9.4f);  // K-542: a worded face (cut beside a pair)
    ImGui::PopID();
  }

  // ---- sub and noise (x 856..1048)
  {
    const float x = 856;
    dusk::card(cv, x, 114, 192, 254);
    dusk::cardStripe(cv, x, 114, 192, colSub);
    dusk::cardTitle(cv, x + 10, 123, "Sub + Noise", pv(st, WtSubLevel) > 0.0f || pv(st, WtNoiseLevel) > 0.0f, true, colSub);
    static const char* kOct[2] = {"-1 oct", "-2 oct"};
    static const char* kSubW[3] = {"Sine", "Tri", "Square"};
    duskx::segSwitchTone(a, t, cv, WtSubOct, x + 10, 146, 172, 20, kOct, 2, colSub, 9.6f);
    duskx::segSwitchTone(a, t, cv, WtSubWave, x + 10, 170, 172, 20, kSubW, 3, colSub, 9.6f);
    auto [w0, w1] = dusk::well(cv, x + 10, 196, 172, 44);
    {
      // The sub cycle as the engine makes it (sine, triangle or square), scaled by its level.
      const int wave = std::clamp(iv(st, WtSubWave), 0, 2);
      const float lvl = std::clamp(pv(st, WtSubLevel), 0.0f, 1.0f);
      const float cy = (w0.y + w1.y) * 0.5f, amp = (w1.y - w0.y) * 0.40f;
      dusk::dashedLine(cv.dl, ImVec2(w0.x + cv.d(4.0f), cy), ImVec2(w1.x - cv.d(4.0f), cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
      constexpr int N = 64;
      ImVec2 pts[N + 1];
      for (int i = 0; i <= N; ++i) {
        const double p = static_cast<double>(i) / N;
        const double s = wave == 0 ? std::sin(dsp::kTwoPi * p) : wave == 1 ? 1.0 - 4.0 * std::fabs(p - 0.5) : (p < 0.5 ? 1.0 : -1.0);
        pts[i] = ImVec2(w0.x + cv.d(6.0f) + (w1.x - w0.x - cv.d(12.0f)) * static_cast<float>(p), cy - static_cast<float>(s) * amp * std::max(0.08f, lvl));
      }
      dusk::glowPoly(cv.dl, pts, N + 1, lvl > 0.0f ? colSub : C.textDim, cv.d(1.5f), C.dark && lvl > 0.0f);
    }
    duskx::knobCompact(a, t, cv, WtSubLevel, x + 96, 248, 26, "Sub level", 70, colSub, true, false, duskx::fmtPct01);
    duskx::knobCompact(a, t, cv, WtNoiseLevel, x + 50, 306, 26, "Noise", 64, colSub, false, false, duskx::fmtPct01);
    duskx::knobCompact(a, t, cv, WtNoiseColor, x + 142, 306, 26, "Colour", 64, colSub, false, false, duskx::fmtPct01);
  }

  // ---- the two filters (x 12..482, y 376..586)
  {
    const float x = 12;
    dusk::card(cv, x, 376, 470, 210);
    dusk::cardStripe(cv, x, 376, 470, colFlt);
    dusk::cardTitle(cv, x + 10, 385, "Filters", bv(st, wtFlt(0, WfOn)) || bv(st, wtFlt(1, WfOn)), true, colFlt);
    static const char* kRoute[2] = {"Serial", "Parallel"};
    duskx::segSwitchTone(a, t, cv, WtRouting, x + 296, 383, 164, 20, kRoute, 2, colFlt, 9.6f);
    auto [g0, g1] = dusk::well(cv, x + 10, 410, 450, 104);
    const ImU32 cols[2] = {colFlt, colA};
    ImVec2 nodes[2];
    filterDisplay(cv, st, g0, g1, sr, cols, nodes);
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {  // the nearer node (of a filter that is on) is the one a drag moves
      const ImVec2 m = ImGui::GetIO().MousePos;
      auto d2 = [&](ImVec2 n) { return (n.x - m.x) * (n.x - m.x) + (n.y - m.y) * (n.y - m.y); };
      const bool on0 = bv(st, wtFlt(0, WfOn)), on1 = bv(st, wtFlt(1, WfOn));
      view.fltDrag = on0 && on1 ? (d2(nodes[1]) < d2(nodes[0]) ? 1 : 0) : on1 ? 1 : 0;
    }
    const int fk = view.fltDrag;
    dusk::graphDrag(a, t, "##fltgraph", g0, g1, wtFlt(fk, WfCutoff), wtFlt(fk, WfReso),
                    std::string("Filter ") + (fk ? "2" : "1") + ": drag sideways for cutoff, up or down for resonance");
    for (int k = 0; k < 2; ++k) {
      ImGui::PushID(200 + k);
      const float y = 522.0f + 30.0f * static_cast<float>(k);
      const bool on = bv(st, wtFlt(k, WfOn));
      duskx::toggleTone(a, t, cv, wtFlt(k, WfOn), x + 10, y, 50, 24, k ? "F2" : "F1", true, cols[k], 9.8f);
      duskx::comboFieldCompact(a, t, cv, wtFlt(k, WfType), x + 68, y, 80, 24, nullptr, on ? cols[k] : C.textDim, 9.8f);  // K-544: 8 px from F1 / F2
      duskx::valueBarCompact(a, t, cv, wtFlt(k, WfCutoff), x + 154, y, 94, 24, "Cutoff", cols[k], 9.6f, duskx::fmtHzCompact, 0, !on);
      duskx::valueBarCompact(a, t, cv, wtFlt(k, WfReso), x + 254, y, 66, 24, "Res", cols[k], 9.6f, duskx::fmtPct01, 0, !on);
      duskx::valueBarCompact(a, t, cv, wtFlt(k, WfDrive), x + 326, y, 66, 24, "Drive", cols[k], 9.6f, duskx::fmtPct01, 0, !on);
      duskx::valueBarCompact(a, t, cv, wtFlt(k, WfKeyTrack), x + 398, y, 62, 24, "Key", cols[k], 9.6f, duskx::fmtPct01, 0, !on);
      ImGui::PopID();
    }
  }

  // ---- envelopes (x 490..760)
  {
    const float x = 490;
    dusk::card(cv, x, 376, 270, 210);
    dusk::cardStripe(cv, x, 376, 270, colA);
    static const char* kEnv[4] = {"Amp", "Env 2", "Env 3", "Env 4"};
    static const char* kEnvHint[4] = {"Amp envelope: the level of every note", "Envelope 2: a modulation source in the matrix",
                                      "Envelope 3: a modulation source in the matrix", "Envelope 4: a modulation source in the matrix"};
    bool used[4] = {true, false, false, false};
    for (int r = 0; r < kWtMatrixRows; ++r) {
      const int src = iv(st, wtMx(r, 0));
      if (src >= WsEnv2 && src <= WsEnv4 && iv(st, wtMx(r, 1)) != WdNone && pv(st, wtMx(r, 2)) != 0.0f) used[src - WsEnv2 + 1] = true;
    }
    bool dots[4] = {false, used[1], used[2], used[3]};
    duskx::pageTabs(a, cv, "##envtabs", kEnv, 4, view.env, x + 8, 382, 254, colA, true, dots, kEnvHint);  // the tabs name the card
    const int e = std::clamp(view.env, 0, 3);
    auto [e0, e1] = dusk::well(cv, x + 10, 410, 250, 92);
    const double A = pv(st, wtEnv(e, 0)), D = pv(st, wtEnv(e, 1)), S = pv(st, wtEnv(e, 2)), R = pv(st, wtEnv(e, 3));
    const double base = A + D * 1.25 + R * 1.25, hold = std::max(0.05, base * 0.3);
    // K-539: the curve under the tags' line (its peak ran through "amp  1.14 s shown")
    duskx::adsrRealCurve(cv, ImVec2(e0.x, e0.y + cv.d(3.0f) + cv.font(9.0f)), e1, A, D, S, R, hold, base + hold, used[e] ? colA : C.textDim);
    char b[48];
    std::snprintf(b, sizeof b, "%s  %.2f s shown", e == 0 ? "amp" : kEnv[e], base + hold);
    duskx::tag(cv, x + 252, 413, b, C.textDim, true);
    if (e > 0 && !used[e]) duskx::tag(cv, x + 18, 413, "not routed", C.textDim);
    static const char* kAdsr[4] = {"Attack", "Decay", "Sustain", "Release"};
    for (int i = 0; i < 4; ++i)
      duskx::knobCompact(a, t, cv, wtEnv(e, i), x + 42.0f + 62.0f * static_cast<float>(i), 512, 26, kAdsr[i], 60, colA, false, false,
                         i == 2 ? std::function<std::string(double)>(duskx::fmtPct01) : std::function<std::string(double)>(fmtTime));
  }

  // ---- LFOs (x 768..1048)
  {
    const float x = 768;
    dusk::card(cv, x, 376, 280, 210);
    dusk::cardStripe(cv, x, 376, 280, colSub);
    dusk::cardTitle(cv, x + 10, 385, "LFOs", true, false);
    static const char* kLfo[4] = {"LFO 1", "LFO 2", "LFO 3", "LFO 4"};
    int routed[4] = {0, 0, 0, 0};
    for (int r = 0; r < kWtMatrixRows; ++r) {
      const int src = iv(st, wtMx(r, 0));
      if (src >= WsLfo1 && src <= WsLfo4 && iv(st, wtMx(r, 1)) != WdNone && pv(st, wtMx(r, 2)) != 0.0f) ++routed[src - WsLfo1];
    }
    bool dots[4];
    for (int l = 0; l < 4; ++l) dots[l] = routed[l] > 0;
    duskx::pageTabs(a, cv, "##lfotabs", kLfo, 4, view.lfo, x + 58, 382, 214, colSub, true, dots);
    const int l = std::clamp(view.lfo, 0, 3);
    static const int kGlyphs[7] = {0, 1, 5, 6, 3, 7, 8};
    duskx::glyphSwitch(a, t, cv, wtLfo(l, WlShape), x + 10, 410, 260, 24, kGlyphs, 7, colSub);
    auto [l0, l1] = dusk::well(cv, x + 10, 440, 260, 56);
    lfoDisplay(cv, st, l, l0, l1, colSub, routed[l] > 0);
    const bool sync = bv(st, wtLfo(l, WlSync));
    duskx::knobCompact(a, t, cv, wtLfo(l, WlRate), x + 40, 504, 26, "Rate", 60, colSub, false, sync, duskx::fmtRateHz);
    duskx::comboFieldCompact(a, t, cv, wtLfo(l, WlDiv), x + 80, 506, 78, 22, nullptr, sync ? colSub : C.textDim, 9.6f);  // K-544: 8 px from the switches
    // K-542: worded switch faces (Tempo sync was cut beside its pair)
    duskx::toggleTone(a, t, cv, wtLfo(l, WlSync), x + 166, 506, 104, 22, "Tempo sync", false, colSub, 9.6f);
    duskx::toggleTone(a, t, cv, wtLfo(l, WlRetrig), x + 166, 534, 104, 22, "Retrigger", false, colSub, 9.6f);
    char b[40];
    if (routed[l]) std::snprintf(b, sizeof b, "in %d slot%s", routed[l], routed[l] == 1 ? "" : "s");
    else std::snprintf(b, sizeof b, "not routed");
    dusk::readout(cv, x + 80, 534, 80, 22, "", b, 0.0f, 0, false, routed[l] ? colMod : C.textDim);
  }

  // ---- modulation matrix (x 12..652, y 594..752)
  {
    const float x = 12;
    dusk::card(cv, x, 594, 640, 158);
    dusk::cardStripe(cv, x, 594, 640, colMod);
    dusk::cardTitle(cv, x + 10, 603, "Modulation", true, false);
    duskx::tag(cv, x + 630, 605, "source > target  \xC2\xB7  amount", C.textDim, true);
    for (int r = 0; r < kWtMatrixRows; ++r) {
      ImGui::PushID(300 + r);
      const float cx = x + 10.0f + 314.0f * static_cast<float>(r / 4), y = 626.0f + 30.0f * static_cast<float>(r % 4);
      const bool active = iv(st, wtMx(r, 0)) != WsNone && iv(st, wtMx(r, 1)) != WdNone && pv(st, wtMx(r, 2)) != 0.0f;
      char n[4];
      std::snprintf(n, sizeof n, "%d", r + 1);
      duskx::badge(cv, cx, y + 2, 20, 20, n, active ? colMod : C.textFaint, 9.4f);
      duskx::comboFieldCompact(a, t, cv, wtMx(r, 0), cx + 24, y, 96, 24, nullptr, active ? colMod : C.textDim, 9.6f);
      drawRightArrow(cv, cv.p(cx + 128, y + 12), cv.d(4.0f), active ? colMod : C.textFaint);
      duskx::comboFieldCompact(a, t, cv, wtMx(r, 1), cx + 136, y, 104, 24, nullptr, active ? C.text : C.textDim, 9.6f);
      duskx::valueBarCompact(a, t, cv, wtMx(r, 2), cx + 244, y, 60, 24, "", colMod, 9.6f, duskx::fmtBipPct, colMod);
      ImGui::PopID();
    }
  }

  // ---- effects chain (x 660..1048)
  {
    const float x = 660;
    dusk::card(cv, x, 594, 388, 158);
    dusk::cardStripe(cv, x, 594, 388, colFx);
    dusk::cardTitle(cv, x + 10, 603, "Effects", true, false);
    duskx::tag(cv, x + 378, 605, "drive > chorus > delay > reverb", C.textDim, true);
    {
      // Drive: the effects section's soft clipper (synths_common.h FxRack), input -1..1 against output.
      auto [d0, d1] = dusk::well(cv, x + 10, 626, 84, 54);
      const float drv = pv(st, WtFxDrive);
      const double g = 1.0 + drv * 12.0, makeup = 1.0 / softClip(g * 0.5) * 0.5;
      constexpr int N = 40;
      ImVec2 pts[N + 1];
      const float cx0 = d0.x + cv.d(5.0f), cw = d1.x - d0.x - cv.d(10.0f), cy = (d0.y + d1.y) * 0.5f, ch = (d1.y - d0.y) * 0.42f;
      for (int i = 0; i <= N; ++i) {
        const double in = -1.0 + 2.0 * i / N;
        const double out = drv > 0.001f ? softClip(in * g) * makeup : in;
        pts[i] = ImVec2(cx0 + cw * static_cast<float>(i) / N, cy - static_cast<float>(std::clamp(out, -1.2, 1.2)) * ch);
      }
      dusk::dashedLine(cv.dl, ImVec2(cx0, cy), ImVec2(cx0 + cw, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
      dusk::glowPoly(cv.dl, pts, N + 1, drv > 0.001f ? colFx : C.textDim, cv.d(1.5f), C.dark && drv > 0.001f);
      duskx::knobCompact(a, t, cv, WtFxDrive, x + 52, 686, 24, "Drive", 70, colFx, false, false, duskx::fmtPct01);
    }
    struct Fx {
      int on, k1, k2, k3;
      const char *name, *l1, *l2, *l3;
    };
    const Fx fx[3] = {{FxChoOn, FxChoRate, FxChoDepth, FxChoMix, "Chorus", "Rate", "Depth", "Mix"},
                      {FxDlyOn, FxDlyDiv, FxDlyFb, FxDlyMix, "Delay", "Time", "Fdbk", "Mix"},
                      {FxRevOn, FxRevSize, FxRevDamp, FxRevMix, "Reverb", "Size", "Damp", "Mix"}};
    for (int g = 0; g < 3; ++g) {
      ImGui::PushID(400 + g);
      const float sx = x + 102.0f + 96.0f * static_cast<float>(g);
      const bool on = bv(st, WtFxDrive + fx[g].on);
      dusk::subCard(cv, sx, 624, 90, 120);
      duskx::toggleTone(a, t, cv, WtFxDrive + fx[g].on, sx + 5, 629, 80, 22, fx[g].name, false, colFx, 9.6f);  // K-542: worded face (names were cut)
      if (g == 1) duskx::comboFieldCompact(a, t, cv, WtFxDrive + fx[g].k1, sx + 5, 657, 80, 22, "Time", on ? colFx : C.textDim, 9.4f);
      else
        duskx::valueBarCompact(a, t, cv, WtFxDrive + fx[g].k1, sx + 5, 657, 80, 22, fx[g].l1, colFx, 9.4f,
                               g == 0 ? std::function<std::string(double)>(duskx::fmtRateHz) : std::function<std::string(double)>(duskx::fmtPct01),
                               0, !on);
      duskx::valueBarCompact(a, t, cv, WtFxDrive + fx[g].k2, sx + 5, 685, 80, 22, fx[g].l2, colFx, 9.4f, duskx::fmtPct01, 0, !on);
      duskx::valueBarCompact(a, t, cv, WtFxDrive + fx[g].k3, sx + 5, 713, 80, 22, fx[g].l3, colFx, 9.4f, duskx::fmtPct01, 0, !on);
      ImGui::PopID();
    }
  }

  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::synths
