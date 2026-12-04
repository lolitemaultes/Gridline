// Gridline — "dynamics" pack: Pinch editor (gl.squeeze), 652 x 478 design, round 21 Option A.
//   title band (wordmark, tagline);
//   row 1: Quantize (the levels read-out; Steps, Squarize), Filter (on, type; Frequency, Resonance, Pre / Post),
//          Engine (Legacy / Reference; Ring frequency, Ring amount);
//   row 2: Puncher (Preserve, Impact, Relation, Amount) over two columns, Output (Mix, Gain);
//   row 3: Lo-fi: Rate divide and one cycle of a sine through the engine's own quantizer.
// Every control binds the parameter the state's engine plays (the reference engine has its own steps, gain,
// cutoff, puncher times and amount, as before); the controls the reference engine has no use for (squarize,
// ring, rate divide) stay bound but are dimmed and take no input. Grid: 14 px margin, 10 px between cards,
// cells of 76 px (two in the narrow columns, three in the filter column), one knob baseline per row.
#include <cmath>
#include <cstdio>
#include "../models/b21_ui.h"
#include "hb2_parts.h"
#include "dynamics.h"

namespace gl::packs::dynamics {

void editorPinch(App& a, const PluginTarget& t, float width);

namespace {

using dusk::Canvas;
namespace lg = dusk::lg;
namespace b21 = models::b21;

constexpr float kW = 652.0f, kH = 478.0f;
constexpr const char* kType = "gl.squeeze";
constexpr float kM = 14.0f, kG = 10.0f, kCellW = 76.0f, kIn = 12.0f, kTop = 48.0f;
constexpr float kNarrow = 2 * kCellW + 2 * kIn, kWide = 3 * kCellW + 2 * kIn;  // 176, 252
constexpr float kRow1 = 156.0f, kRow2 = 120.0f, kRow3 = 120.0f;

float sv(const PluginState& st, int k, float d) { return k401fx::pv(st, k, d); }

// One cycle of a sine at full scale through the quantizer the state's engine runs: the reference rounds to
// 1/steps (2 * steps + 1 levels); the legacy engine bends the wave toward a square by the squarize amount,
// rounds to steps / 2 per half and holds every `divide` samples.
double lofi(const PluginState& st, bool ref, double ph, int i, int n) {
  constexpr double kTau = 6.283185307179586;
  if (ref) {
    const double S = sv(st, SqStepsRef, 32768);
    const double y = std::sin(ph * kTau);
    return S < 32768 ? std::nearbyint(y * S) / S : y;
  }
  const int div = std::max(1, static_cast<int>(std::lround(sv(st, SqRateDiv, 1))));
  const int j = i - i % div;
  const double y = std::sin(static_cast<double>(j) / n * kTau);
  const double amt = std::clamp(static_cast<double>(sv(st, SqSquare, 0)), 0.0, 1.0);
  double q = (y >= 0 ? 1.0 : -1.0) * std::pow(std::fabs(y), 1.0 - 0.9 * amt);
  const double steps = std::clamp(static_cast<double>(sv(st, SqSteps, 4096)), 2.0, 4096.0);
  if (steps < 4095.5) q = std::round(q * steps * 0.5) / (steps * 0.5);
  return q;
}

}  // namespace

void editorPinch(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const bool ref = sv(st, SqModel, 1) >= 0.5f;
  const double sr = a.engine.sampleRate();
  ImGui::PushID(kType);
  const Canvas cv = dusk::begin(width, kW, kH, pui::headerDrawn(t) ? 40.0f : -1.0f);  // B2: the band carries only the name
  lg::traceCanvas(cv);
  const auto& C = cv.c;
  const ImU32 fam = k401fx::familyColour(kType);
  const ImU32 filtCol = theme::litRole(theme::role::kGraph), engCol = theme::litRole(theme::role::kSlice);
  const ImU32 outCol = theme::litRole(theme::role::kPlay), punchCol = theme::litRole(theme::role::kDraw);
  k401fx::titleBand(a, cv, kType, kW);

  const float x1 = kM, x2 = x1 + kNarrow + kG, x3 = x2 + kWide + kG;
  const float y1 = kTop, y2 = y1 + kRow1 + kG, y3 = y2 + kRow2 + kG;
  const float topRow = y1 + lg::kTitleH + 4.0f;          // the switch / field row of row 1
  const float knobRow1 = topRow + lg::kCtl + 10.0f;      // the knob row of row 1
  const float knobRow2 = y2 + lg::kTitleH + 4.0f;        // the knob row of row 2
  const float knobRow3 = y3 + lg::kTitleH + 4.0f;
  auto cx = [&](float x, int i) { return x + kIn + kCellW * (static_cast<float>(i) + 0.5f); };
  auto hzFmt = [sr, ref](double v) { return b21::hzText(ref ? sqCutoffHz(v, sr) : v); };

  // ---- Quantize
  const double steps = ref ? sv(st, SqStepsRef, 32768) : sv(st, SqSteps, 4096);
  const bool quantOn = ref ? steps < 32768 : steps < 4095.5;
  {
    char note[32];
    if (!quantOn) std::snprintf(note, sizeof note, "off");
    else std::snprintf(note, sizeof note, "%.0f levels", ref ? std::min(65537.0, 2.0 * std::round(steps) + 1.0) : std::round(steps));
    lg::card(cv, "quantize", x1, y1, kNarrow, kRow1, "Quantize", fam);
    dusk::readout(cv, x1 + kIn, topRow, kNarrow - 2 * kIn, lg::kCtl, i18n::tr("Levels"), note,
                  quantOn ? static_cast<float>(1.0 - std::log(std::max(1.0, steps)) / std::log(ref ? 32768.0 : 4096.0)) : 0.0f, fam);
    lg::knob(a, t, cv, ref ? SqStepsRef : SqSteps, cx(x1, 0), knobRow1, b21::kKnob, "Steps", kCellW, fam,
             [ref](double v) { return (ref ? v >= 32768 : v >= 4095.5) ? std::string("off") : b21::fmt("%.0f", std::round(v)); });
    lg::knob(a, t, cv, SqSquare, cx(x1, 1), knobRow1, b21::kKnob, "Squarize", kCellW, fam, {}, ref);
  }

  // ---- Filter
  {
    lg::card(cv, "filter", x2, y1, kWide, kRow1, "Filter", filtCol);
    lg::toggle(a, t, cv, SqFilterOn, x2 + kIn, topRow, kCellW - 4.0f, lg::kCtl, "On", filtCol);
    k401fx::combo(a, t, cv, SqFilterType, x2 + kIn + kCellW + 4.0f, topRow, 2 * kCellW - 4.0f, lg::kCtl);
    lg::knob(a, t, cv, ref ? SqCutoffPos : SqCutoff, cx(x2, 0), knobRow1, b21::kKnob, "Frequency", kCellW, filtCol, hzFmt);
    lg::knob(a, t, cv, SqResonance, cx(x2, 1), knobRow1, b21::kKnob, "Resonance", kCellW, filtCol);
    static const char* pos[2] = {"Pre", "Post"};
    const float sw = kCellW - 6.0f;
    lg::seg(a, t, cv, SqFilterPos, cx(x2, 2) - sw * 0.5f, knobRow1 + b21::kKnob * 0.5f - lg::kCtl * 0.5f, sw, lg::kCtl, pos, 2, false, filtCol, false,
            "position", lg::kFCap);
    b21::cellLabel(cv, cx(x2, 2), knobRow1, kCellW, "Position");
  }

  // ---- Engine
  {
    lg::card(cv, "engine", x3, y1, kNarrow, kRow1, "Engine", engCol);
    static const char* eng[2] = {"Legacy", "Reference"};
    lg::seg(a, t, cv, SqModel, x3 + kIn, topRow, kNarrow - 2 * kIn, lg::kCtl, eng, 2, false, engCol, false, "engine");
    lg::knob(a, t, cv, SqRingFreq, cx(x3, 0), knobRow1, b21::kKnob, "Ring freq", kCellW, engCol, [](double v) { return b21::hzText(v); }, ref);
    lg::knob(a, t, cv, SqRingAmount, cx(x3, 1), knobRow1, b21::kKnob, "Ring amount", kCellW, engCol, {}, ref);
    if (ref) b21::hintOver(a, cv, x3, knobRow1, kNarrow, 70, "Ring modulation plays in the legacy engine only");
  }

  // ---- Puncher (columns 1 and 2)
  {
    const float w = kNarrow + kG + kWide;
    lg::card(cv, "puncher", x1, y2, w, kRow2, "Puncher", punchCol);
    const float cw = (w - 2 * kIn) / 4.0f;
    auto pc = [&](int i) { return x1 + kIn + cw * (static_cast<float>(i) + 0.5f); };
    auto msFmt = [](double v) { return b21::secText(v * 0.001); };
    lg::knob(a, t, cv, ref ? SqPreserveMs : SqPreserve, pc(0), knobRow2, b21::kKnob, "Preserve", cw, punchCol, msFmt);
    lg::knob(a, t, cv, ref ? SqImpactMs : SqImpact, pc(1), knobRow2, b21::kKnob, "Impact", cw, punchCol, msFmt);
    const float fw = cw - 12.0f;
    k401fx::combo(a, t, cv, SqRelation, pc(2) - fw * 0.5f, knobRow2 + b21::kKnob * 0.5f - lg::kCtl * 0.5f, fw, lg::kCtl);
    b21::cellLabel(cv, pc(2), knobRow2, cw, "Relation");
    lg::knob(a, t, cv, ref ? SqAmountRef : SqPunchAmount, pc(3), knobRow2, b21::kKnob, "Amount", cw, punchCol);
  }

  // ---- Output
  {
    lg::card(cv, "output", x3, y2, kNarrow, kRow2, "Output", outCol);
    lg::knob(a, t, cv, SqMix, cx(x3, 0), knobRow2, b21::kKnob, "Mix", kCellW, outCol);
    lg::knob(a, t, cv, ref ? SqGainRef : SqGain, cx(x3, 1), knobRow2, b21::kKnob, "Gain", kCellW, outCol,
             [ref](double v) { return ref ? (v > 1e-6 ? b21::fmt("%+.1f dB", 20.0 * std::log10(v)) : std::string("off")) : b21::fmt("%+.1f dB", v); });
  }

  // ---- Lo-fi (full width)
  {
    const float w = kW - 2 * kM;
    char note[48];
    if (!quantOn) std::snprintf(note, sizeof note, "%s", ref ? "no rounding" : "no squarize steps");
    else std::snprintf(note, sizeof note, "one cycle, %.0f levels", ref ? 2.0 * std::round(steps) + 1.0 : std::round(steps));
    lg::card(cv, "lofi", x1, y3, w, kRow3, "Lo-fi", fam, note);
    lg::knob(a, t, cv, SqRateDiv, cx(x1, 0), knobRow3, b21::kKnob, "Divide", kCellW, fam, [](double v) { return b21::fmt("1/%.0f", std::round(v)); },
             ref);
    const float gx = x1 + kIn + kCellW + 8.0f, gy = knobRow3 - 4.0f, gw = x1 + w - kIn - gx, gh = y3 + kRow3 - kIn - gy;
    auto [w0, w1] = dusk::well(cv, gx, gy, gw, gh);
    const float mid = (w0.y + w1.y) * 0.5f, amp = (w1.y - w0.y) * 0.40f;
    cv.dl->AddLine(ImVec2(w0.x + cv.d(4.0f), mid), ImVec2(w1.x - cv.d(4.0f), mid), C.gridLine, 1.0f);
    for (int k = 1; k < 4; ++k) {
      const float xx = w0.x + (w1.x - w0.x) * static_cast<float>(k) / 4.0f;
      cv.dl->AddLine(ImVec2(xx, w0.y + cv.d(4.0f)), ImVec2(xx, w1.y - cv.d(4.0f)), C.gridSub, 1.0f);
    }
    constexpr int N = 256;
    std::vector<ImVec2> pts(N + 1);
    for (int i = 0; i <= N; ++i) {
      const double ph = static_cast<double>(i) / N;
      const double y = std::clamp(lofi(st, ref, ph, i, N), -1.0, 1.0);
      pts[static_cast<size_t>(i)] = ImVec2(w0.x + cv.d(6.0f) + (w1.x - w0.x - cv.d(12.0f)) * static_cast<float>(ph), mid - static_cast<float>(y) * amp);
    }
    cv.dl->PushClipRect(w0, w1, true);
    dusk::glowPoly(cv.dl, pts.data(), N + 1, fam, cv.d(1.8f), C.dark);
    cv.dl->PopClipRect();
  }

  hb2::trace(t, kType, cv.p(0, pui::headerDrawn(t) ? 40.0f : 0.0f).y, cv.p(0, kH).y);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::dynamics
