// Gridline — "dynamics" pack: Hit Repeater editor (gl.hitloop), 830 x 470 design, round 21 Option A.
//   title band (wordmark, tagline);
//   display: the input level (grey) and the output with the loops (family colour) over the last seconds;
//   cards: Levels (Capture Mono / Stereo; Dry, Loop A, Loop B faders), Loops (length mode; Length, A / B,
//          Bounce; Tempo length, Tempo trigger, Hold loops), Variation (Random / Fixed; Reverse, Octave,
//          Up / down, Skip), Detector (Left / Right / Both; Sensitivity, Spread; Look-ahead, Clear on stop);
//   bottom strip: Bypass, Clear loops, Retrigger A / B / A + B, the loops' route and the detection route.
// Every one of the 28 parameters has a control. Clear loops and the three retriggers act on the rising edge
// in the engine, so they are momentary buttons (press writes 1, release 0, one undo step). Values read in the
// engine's own units (tpref::engineValues: levels in dB, length in seconds, the A / B ratio). Grid: 14 px
// margin, 10 px between cards, 76 px cells, one strip line and two knob lines shared by every card.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include "../models/b21_ui.h"
#include "hb2_parts.h"
#include "dyn_widgets.h"
#include "transporter_ref.h"

namespace gl::packs::dynamics {

void editorHitLoop(App& a, const PluginTarget& t, float width);

namespace {

using dusk::Canvas;
namespace lg = dusk::lg;
namespace b21 = models::b21;

constexpr float kW = 830.0f, kH = 470.0f;
constexpr const char* kType = "gl.hitloop";
constexpr float kM = 14.0f, kG = 10.0f, kCell = 76.0f, kIn = 12.0f, kKnob = 36.0f;

// The engine's value of raw parameter k (0..21) at raw value v.
float engineValue(int k, double v) {
  int32_t raw[22];
  for (int i = 0; i < 22; ++i) raw[i] = kHlRawDef[i];
  raw[k] = static_cast<int32_t>(std::lround(v));
  float out[22];
  tpref::engineValues(raw, out);
  return out[k];
}

std::string dbText(int k, double v) {
  const float db = engineValue(k, v);
  return std::isfinite(db) && db > -120.0f ? b21::fmt("%.1f dB", static_cast<double>(db)) : std::string("-inf");
}
std::string pctText(int k, double v) { return b21::fmt("%.0f%%", static_cast<double>(engineValue(k, v)) * 100.0); }
std::string signedPct(int k, double v) { return b21::fmt("%+.0f%%", static_cast<double>(engineValue(k, v)) * 100.0); }

}  // namespace

void editorHitLoop(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  ImGui::PushID(kType);
  const Canvas cv = dusk::begin(width, kW, kH, pui::headerDrawn(t) ? 40.0f : -1.0f);  // B2: the band carries only the name
  lg::traceCanvas(cv);
  const auto& C = cv.c;
  const ImU32 fam = k401fx::familyColour(kType);
  const ImU32 lvlCol = theme::litRole(theme::role::kPlay), loopCol = theme::litRole(theme::role::kSlice);
  const ImU32 varCol = theme::litRole(theme::role::kDraw), detCol = theme::litRole(theme::role::kSnap);
  k401fx::titleBand(a, cv, kType, kW);

  // ---- display: input and output levels over time (the engine's own block peaks)
  {
    const float y = 48, h = 110;
    lg::card(cv, "display", kM, y, kW - 2 * kM, h);
    float in = -120, out = -120;
    if (auto rt = ui::runtime(a, t)) in = rt->input.load(), out = rt->bands[0].load();
    ui::History& hs = ui::history(t.key() ^ 0x484C4556ull);
    if (hs.due(60)) {
      float v[2] = {in, out};
      hs.push(v, 2);
    }
    const auto pw = dusk::well(cv, kM + kIn, y + kIn, kW - 2 * kM - 2 * kIn, h - 2 * kIn);
    const ImVec2 p0 = pw.first, p1 = pw.second;
    // The words have room of their own: the names a line at the top, the dB numbers a column at the right (the levels ran
    // through both while a loud sound played).
    const float gx1 = p1.x - cv.d(38.0f);
    cv.dl->PushClipRect(p0, p1, true);
    auto Y = [&](float db) { return p1.y - cv.d(3.0f) - (std::clamp(db, -60.0f, 0.0f) + 60.0f) / 60.0f * (p1.y - p0.y - cv.d(23.0f)); };
    for (int db = -48; db < 0; db += 12) cv.dl->AddLine(ImVec2(p0.x, Y(static_cast<float>(db))), ImVec2(gx1, Y(static_cast<float>(db))), C.gridSub, 1.0f);
    const float w = gx1 - p0.x;
    const int cols = std::min(ui::History::N, static_cast<int>(w / cv.d(1.5f)));
    const float dx = w / static_cast<float>(std::max(1, cols));
    for (int i = 0; i < cols; ++i) {
      const float x = gx1 - static_cast<float>(i + 1) * dx;
      cv.dl->AddRectFilled(ImVec2(x, Y(hs.at(0, i))), ImVec2(std::min(x + dx + 0.5f, gx1), p1.y), theme::withAlpha(C.textDim, 0.28f));
    }
    ImVec2 prev;
    for (int i = 0; i < cols; ++i) {
      const ImVec2 q(gx1 - static_cast<float>(i) * dx, Y(hs.at(1, i)));
      if (i) cv.dl->AddLine(prev, q, fam, cv.d(1.6f));
      prev = q;
    }
    cv.dl->PopClipRect();
    b21::axisText(cv, ImVec2(p0.x + cv.d(8.0f), p0.y + cv.d(5.0f)), i18n::tr("Input"), -1);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const float iw = ImGui::CalcTextSize(i18n::tr("Input")).x;
    cv.dl->AddText(ImVec2(p0.x + cv.d(20.0f) + iw, p0.y + cv.d(5.0f)), fam, i18n::tr("Output"));
    ImGui::PopFont();
    for (int db = -48; db < 0; db += 24) b21::axisText(cv, ImVec2(p1.x - cv.d(6.0f), Y(static_cast<float>(db)) - cv.d(4.5f)), b21::fmt("%.0f dB", db).c_str(), 1);
    b21::hintOver(a, cv, kM + kIn, y + kIn, kW - 2 * kM - 2 * kIn, h - 2 * kIn, "Input level (grey) and the output with the loops over the last seconds");
  }

  // ---- the four cards: one strip line, two knob lines
  const float y0 = 168, ch = 228, sY = y0 + 38, r1 = y0 + 74, r2 = r1 + 78;
  const float wLv = 168, wLp = 3 * kCell + 2 * kIn, wVr = 2 * kCell + 2 * kIn;
  const float xLv = kM, xLp = xLv + wLv + kG, xVr = xLp + wLp + kG, xDt = xVr + wVr + kG, wDt = kW - kM - xDt;
  auto cx = [&](float x, int i) { return x + kIn + kCell * (static_cast<float>(i) + 0.5f); };
  auto knob = [&](int prm, float x, float y, const char* label, ImU32 col, const std::function<std::string(double)>& f) {
    lg::knob(a, t, cv, prm, x, y, kKnob, label, kCell, col, f);
  };

  {  // Levels
    lg::card(cv, "levels", xLv, y0, wLv, ch, "Levels", lvlCol);
    static const char* cap[2] = {"Mono", "Stereo"};
    lg::seg(a, t, cv, HlStereo, xLv + kIn, sY, wLv - 2 * kIn, lg::kCtl, cap, 2, false, lvlCol, false, "capture");
    static const char* nm[3] = {"Dry", "Loop A", "Loop B"};
    const float fw = (wLv - 2 * kIn) / 3.0f;
    for (int i = 0; i < 3; ++i)
      lg::levelFader(a, t, cv, HlDry + i, xLv + kIn + fw * static_cast<float>(i), r1 - 4, fw, y0 + ch - kIn - (r1 - 4), nm[i], lvlCol,
                [i](double v) { return dbText(i, v); });
  }
  {  // Loops
    lg::card(cv, "loops", xLp, y0, wLp, ch, "Loops", loopCol);
    static const char* md[4] = {"Hits", "Bounce", "Adapt", "Tempo"};
    lg::seg(a, t, cv, HlMode, xLp + kIn, sY, wLp - 2 * kIn, lg::kCtl, md, 4, false, loopCol, false, "mode");
    knob(HlMinLength, cx(xLp, 0), r1, "Length", loopCol, [](double v) { return b21::secText(engineValue(HlMinLength, v)); });
    knob(HlRatio, cx(xLp, 1), r1, "A / B", loopCol, [](double v) { return b21::fmt("1 : %.2f", static_cast<double>(engineValue(HlRatio, v))); });
    knob(HlBounce, cx(xLp, 2), r1, "Bounce", loopCol, [](double v) { return signedPct(HlBounce, v); });
    // K-544 (batch 4): the fields as wide as the switch cell beside them (cell less 8), so neighbours sit 8 px apart
    b21::comboCell(a, t, cv, HlTempoLength, cx(xLp, 0), r2, kCell - 4, "Tempo length", kKnob);
    b21::comboCell(a, t, cv, HlTempoTrigger, cx(xLp, 1), r2, kCell - 4, "Trigger", kKnob);
    b21::toggleCell(a, t, cv, HlFreeze, cx(xLp, 2), r2, kCell, "Hold", loopCol, "Hold loops", kKnob);
  }
  {  // Variation
    lg::card(cv, "variation", xVr, y0, wVr, ch, "Variation", varCol);
    static const char* fx[2] = {"Random", "Fixed"};
    lg::seg(a, t, cv, HlFixed, xVr + kIn, sY, wVr - 2 * kIn, lg::kCtl, fx, 2, false, varCol, false, "fixed");
    knob(HlReverse, cx(xVr, 0), r1, "Reverse", varCol, [](double v) { return pctText(HlReverse, v); });
    knob(HlOctave, cx(xVr, 1), r1, "Octave", varCol, [](double v) { return pctText(HlOctave, v); });
    knob(HlOctaveUp, cx(xVr, 0), r2, "Up / down", varCol, [](double v) { return pctText(HlOctaveUp, v) + " up"; });
    knob(HlIgnore, cx(xVr, 1), r2, "Skip", varCol, [](double v) { return pctText(HlIgnore, v); });
  }
  {  // Detector
    lg::card(cv, "detector", xDt, y0, wDt, ch, "Detector", detCol);
    static const char* src[3] = {"Left", "Right", "Both"};
    lg::seg(a, t, cv, HlSource, xDt + kIn, sY, wDt - 2 * kIn, lg::kCtl, src, 3, false, detCol, false, "source");
    knob(HlSensitivity, cx(xDt, 0), r1, "Sensitivity", detCol, [](double v) { return pctText(HlSensitivity, v); });
    knob(HlSpread, cx(xDt, 1), r1, "Spread", detCol, [](double v) { return signedPct(HlSpread, v); });
    b21::toggleCell(a, t, cv, HlLookahead, cx(xDt, 0), r2, kCell, "5 ms", detCol, "Look-ahead", kKnob);
    b21::toggleCell(a, t, cv, HlFlushOnStop, cx(xDt, 1), r2, kCell, "On stop", detCol, "Clear on stop", kKnob);
  }

  // ---- bottom strip: Bypass, Clear loops, Retrigger A / B / A + B, routes
  {
    const float y = y0 + ch + kG, h = kH - kM - y, by = y + (h - lg::kCtl) * 0.5f;
    lg::card(cv, "strip", kM, y, kW - 2 * kM, h);
    float x = kM + kIn;
    lg::toggle(a, t, cv, HlBypass, x, by, 122, lg::kCtl, "Bypass", C.danger);  // K-542: the name beside the full pair, whole
    x += 122 + 8;
    lg::momentaryButton(a, t, cv, HlFlush, x, by, 88, lg::kCtl, "Clear loops", fam, "empties both loops now", "clear");
    x += 88 + 16;
    lg::text(cv, nullptr, lg::kFLabel, x, by + 6, C.textDim, i18n::tr("Retrigger"));
    x += 64;
    lg::momentaryButton(a, t, cv, HlUpdateA, x, by, 48, lg::kCtl, "A", loopCol, "captures loop A again at the next hit", "retrig A");
    lg::momentaryButton(a, t, cv, HlUpdateB, x + 56, by, 48, lg::kCtl, "B", loopCol, "captures loop B again at the next hit", "retrig B");  // K-544: 8 px
    lg::momentaryButton(a, t, cv, HlUpdateAB, x + 112, by, 56, lg::kCtl, "A + B", loopCol, "captures both loops again at the next hit", "retrig AB");
    x += 168 + 16;
    const float fw = (kW - kM - kIn - x - 8) * 0.5f;
    lg::routeField(a, t, cv, HlSendTo, x, by, fw, lg::kCtl, "Loops to", [](int v) { return v <= 0 ? std::string("off") : b21::fmt("route %.0f", v); }, 0, 17,
                 "the loops alone to this route of the track");
    lg::routeField(a, t, cv, HlInput, x + fw + 8, by, fw, lg::kCtl, "Detect from",
                 [](int v) { return v < 0 ? std::string("sidechain") : v == 0 ? std::string("own input") : b21::fmt("route %.0f", v); }, -1, 18,
                 "the signal the detector listens to");
  }
  hb2::trace(t, kType, cv.p(0, pui::headerDrawn(t) ? 40.0f : 0.0f).y, cv.p(0, kH).y);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::dynamics
