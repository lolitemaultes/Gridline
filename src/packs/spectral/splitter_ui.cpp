// Gridline — "spectral" pack: Band Splitter editor (gl.splitter), 944 x 554 design, round 21 Option A.
//   title band (wordmark, tagline);
//   Bands graph: the input spectrum, every band's response through the engine's own crossover design times its
//   level, the summed curve, the engine's band peak meters; the graph is a control (see below);
//   Crossovers: band count and Link; Split 1..3; the slope of each split (legacy: one slope for all);
//   Bands table, one row per band: mute, solo, gain, pan, width (both engines), main level, send level, send
//   mute and send target (the reference engine's own);
//   bottom strip: engine, linear phase, precision, speed (with the latency), send numbering.
//
// The graph (plan: every gesture is one undo step and goes through Document::setParam, so automation
// recording and collaboration see it):
//   split line   drag = frequency (Linked: all splits keep their ratios; Ctrl / Cmd flips Link for the drag;
//                Shift ten times finer; Alt snaps to the nearest note); wheel = its slope; double-click =
//                default frequency; right-click = the frequency's parameter menu;
//   band area    drag up / down = the band's level (legacy: gain; reference: main level, or the send level
//                while the graph shows the sends), left / right = pan, wheel = width, double-click resets the
//                three, right-click = the level's parameter menu;
//   M / S chips  mute (the sends' mute while the graph shows the sends) and solo, each with its menu;
//   keys         a click focuses a line or band: Left / Right move a line a semitone (Shift a tenth) or a band's
//                pan; Up / Down step a line's slope or a band's level 1 dB (Shift 0.1 dB); Esc lets go.
// Hover read-outs name the frequency, the nearest note and cents and the slope, or the band's range and values.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "../../app/LayoutAudit.h"
#include "../models/b21_ui.h"
#include "spectral.h"
#include "spectral_blocks.h"
#include "splitter_graph.h"
#include "../spacefx/hb2_row.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::spectral {

void editorSplitterB21(App& a, const PluginTarget& t, float width);

namespace {

using dusk::Canvas;
namespace lg = dusk::lg;
namespace b21 = models::b21;
namespace sg = splitgraph;

constexpr float kW = 944.0f, kH = 554.0f, kM = 14.0f, kG = 10.0f, kIn = 12.0f, kCell = 76.0f, kKnob = 36.0f;
constexpr const char* kType = "gl.splitter";

float pv(const PluginState& s, int k, float d = 0.f) { return k401fx::pv(s, k, d); }

const SpectralFx* liveFx(App& a, const PluginTarget& t, std::shared_ptr<EffectRuntime>& keep) {
  if (t.isChannel()) return nullptr;
  keep = a.builder.effectRuntime(t.owner, t.slot);
  return keep ? dynamic_cast<const SpectralFx*>(keep->fx.get()) : nullptr;
}

// Per editor: the dragged line's anchor and the focused handle.
struct GraphUi {
  int drag = -1;  // the dragged split line (index into the sorted lines)
  double anchorHz = 0, startF[3] = {0, 0, 0};
  float anchorX = 0;
  bool anchorShift = false;
  int focusLine = -1, focusBand = -1;
};
GraphUi& graphUi(uint64_t key) {
  static std::map<uint64_t, GraphUi> m;
  return m[key];
}

std::string paramText(App& a, const PluginTarget& t, int k) {
  const Song& s = a.doc.song();
  const auto d = describeParam(s, t.pid(k));
  return d ? d->format(getParam(s, t.pid(k)).value_or(d->def)) : std::string();
}

// A small on / off chip on screen coordinates (graph chips, table cells): click flips, right-click opens the
// parameter menu. `ground`: the opaque colour under it on the graph, where its outline must stand off (1.6:1).
bool chip(App& a, const PluginTarget& t, const Canvas& cv, int param, ImVec2 p0, ImVec2 p1, const char* label, ImU32 col, const char* id, ImU32 ground = 0) {
  static const bool geo = std::getenv("GRIDLINE_EDITOR_GEO") != nullptr;  // tests: "bandchip <id> <param> <x0> <y0> <x1> <y1>"
  if (geo) std::fprintf(stderr, "bandchip %s %d %.1f %.1f %.1f %.1f\n", id, param, p0.x, p0.y, p1.x, p1.y);
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  const auto d = describeParam(s, pid);
  if (!d) return false;
  const bool on = getParam(s, pid).value_or(d->def) >= 0.5;
  ImGui::SetCursorScreenPos(p0);
  bool changed = false;
  if (ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)))) a.doc.setParam(pid, on ? 0.0 : 1.0, false), changed = true;
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *d);
  const auto& C = cv.c;
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, on ? col : (hov ? C.raisedTop : C.fieldBg), r);
  const ImU32 rim = hov ? C.onBorder : C.fieldBorder;
  cv.dl->AddRect(p0, p1, on ? col : ground ? theme::readableOn(rim | IM_COL32_A_MASK, ground, 1.6f) : rim, r, 0, 1.0f);
  ImGui::PushFont(app().fontBold, cv.font(9.5f));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.5f), p0, p1, on ? theme::contrastText(col) : C.textDim, label);
  ImGui::PopFont();
  if (hov) a.setHint(keycaps::fill(on ? i18n::N_("%s: on   (click \xC2\xB7 right-click for menu)") : i18n::N_("%s: off   (click \xC2\xB7 right-click for menu)"), {i18n::trParam(d->name)}));
  return changed;
}

const char* bandName(int nb, int b) {
  static const char* names[3][4] = {{"Low", "High", "", ""}, {"Low", "Mid", "High", ""}, {"Low", "Low mid", "High mid", "High"}};
  return names[std::clamp(nb, 2, 4) - 2][std::clamp(b, 0, 3)];
}

}  // namespace

void editorSplitterB21(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID(kType);
  hb2::trace(t, kType, false);  // B2 dev check: no band controls of its own
  const Canvas cv = dusk::begin(width, kW, kH);
  lg::traceCanvas(cv);
  const auto& C = cv.c;
  const ImU32 fam = k401fx::familyColour(kType);
  const ImU32 band4[4] = {theme::litRole(theme::role::kDelete), theme::litRole(theme::role::kDraw), theme::litRole(theme::role::kLoop),
                          theme::litRole(theme::role::kSnap)};
  const ImU32 xoCol = theme::litRole(theme::role::kSlice), outCol = theme::litRole(theme::role::kPlay), engCol = theme::litRole(theme::role::kGraph);
  k401fx::titleBand(a, cv, kType, kW);
  std::shared_ptr<EffectRuntime> keep;
  const SpectralFx* fx = liveFx(a, t, keep);
  const double sr = a.engine.sampleRate();
  const bool ref = pv(st, SpModel, 1) >= 0.5f;
  const int nb = std::clamp(static_cast<int>(std::lround(pv(st, SpBands, 1))), 0, 2) + 2;
  const bool sends = ref && pv(st, SpMonitor) >= 0.5f;
  const int viewParam = sends ? SpViewSend : SpViewMain;
  const bool sumView = pv(st, viewParam) >= 0.5f;
  auto colOf = [&](int b) { return band4[nb == 2 ? (b ? 3 : 0) : nb == 3 ? (b == 2 ? 3 : b) : b]; };
  // The split lines as the engine sees them: legacy keeps the order and nudges each above the last; the
  // reference sorts them (each line keeps its own parameter).
  struct Line {
    double hz;
    int param;
  } lines[3];
  for (int k = 0; k < 3; ++k) lines[k] = {pv(st, SpFreq1 + k, 1000), SpFreq1 + k};
  if (ref)
    for (int i = 1; i < std::clamp(nb - 1, 0, 3); ++i)  // (by frequency; three at most: GCC misreads std::sort here)
      for (int j = i; j > 0 && lines[j].hz < lines[j - 1].hz; --j) std::swap(lines[j], lines[j - 1]);
  else
    for (int k = 1; k < 3; ++k) lines[k].hz = std::max(lines[k].hz, lines[k - 1].hz * 1.01);
  int sl[3];
  for (int k = 0; k < 3; ++k) sl[k] = std::clamp(static_cast<int>(std::lround(pv(st, SpSlopeA + k, 3))), 0, kSplitSlopes - 1);
  const int legSlope = std::clamp(static_cast<int>(std::lround(pv(st, SpSlope, 1))), 0, 2);
  auto slopeParamOf = [&](int k) { return ref ? SpSlopeA + k : SpSlope; };
  auto slopeText = [&](int k) { return ref ? b21::fmt("%.0f dB/oct", kSplitSlopeDb[sl[k]]) : b21::fmt("%.0f dB/oct", legSlope == 0 ? 12 : legSlope == 1 ? 24 : 48); };
  const int levelField = sends ? SxSend : SxMain;
  auto levelParam = [&](int b) { return ref ? splitParam2(b, levelField) : splitParam(b, SbGain); };
  auto muteParam = [&](int b) { return sends ? splitParam2(b, SxSendMute) : splitParam(b, SbMute); };

  // ---------------- graph card ----------------
  const float gy = 48, gh = 230;
  lg::card(cv, "graph", kM, gy, kW - 2 * kM, gh, "Bands", fam, nullptr);
  {
    static const char* mo[2] = {"Main", "Sends"};
    static const char* vw[2] = {"Bands", "Sum"};
    lg::seg(a, t, cv, SpMonitor, kW - kM - kIn - 300, gy + 5, 150, 24, mo, 2, false, fam, !ref, "graph shows", lg::kFCap);
    lg::seg(a, t, cv, viewParam, kW - kM - kIn - 140, gy + 5, 140, 24, vw, 2, false, fam, false, "view", lg::kFCap);
  }
  const auto gw = dusk::well(cv, kM + kIn, gy + lg::kTitleH, kW - 2 * kM - 2 * kIn, gh - lg::kTitleH - kIn);
  const ImVec2 p0 = gw.first, p1 = gw.second;
  static const bool geo = std::getenv("GRIDLINE_EDITOR_GEO") != nullptr;  // tests: "bandplot <x0> <y0> <x1> <y1>"
  if (geo) std::fprintf(stderr, "bandplot %.1f %.1f %.1f %.1f\n", p0.x, p0.y, p1.x, p1.y);
  const float GW = p1.x - p0.x;
  auto yOf = [&](double dbv) { return (p0.y + p1.y) * 0.5f - static_cast<float>(std::clamp(dbv, -24.0, 24.0) / 24.0) * (p1.y - p0.y) * 0.5f * 0.8f; };
  float xs[5] = {p0.x, 0, 0, 0, 0};
  for (int k = 0; k < nb - 1; ++k) xs[k + 1] = pui::freqToX(lines[k].hz, p0.x, GW);
  xs[nb] = p1.x;
  bool anySolo = false;
  for (int b = 0; b < nb; ++b) anySolo = anySolo || pv(st, splitParam(b, SbSolo)) >= 0.5f;
  auto bandGain = [&](int b) -> double {
    if (sends) return pv(st, splitParam2(b, SxSendMute)) >= 0.5f ? 0.0 : splitLevelGain(pv(st, splitParam2(b, SxSend)));
    const bool audible = pv(st, splitParam(b, SbMute)) < 0.5f && (!anySolo || pv(st, splitParam(b, SbSolo)) >= 0.5f);
    if (!audible) return 0.0;
    return ref ? splitLevelGain(pv(st, splitParam2(b, SxMain))) * blk::dbGain(pv(st, splitParam(b, SbGain))) : blk::dbGain(pv(st, splitParam(b, SbGain)));
  };
  blk::LrCrossover xo[3];
  if (!ref)
    for (int k = 0; k < nb - 1; ++k) xo[k].design(sr, lines[k].hz, legSlope);
  auto bandMag = [&](int b, double hz) {
    double m = 1;
    for (int x = 0; x < nb - 1 && x <= b; ++x) {
      if (ref) {
        double r = std::tan(blk::kPi * std::min(hz, sr * 0.499) / sr) / std::tan(blk::kPi * std::min(lines[x].hz, sr * 0.49) / sr), lp, hp;
        blk::slopeMag(sl[x], r, lp, hp);
        m *= x == b ? lp : hp;
      } else {
        for (int i = 0; i < xo[x].sections; ++i) m *= x == b ? xo[x].lp[i].magnitude(hz, sr) : xo[x].hp[i].magnitude(hz, sr);
      }
    }
    return m;
  };
  cv.dl->PushClipRect(p0, p1, true);
  {  // input spectrum
    constexpr int N = 160;
    float db[N];
    pui::spectrum(t.tap(a), t.key(), N, db, sr);
    for (int k = 0; k < N; ++k) {
      const float x0 = p0.x + GW * k / N, x1 = p0.x + GW * (k + 1) / N;
      const float hh = std::clamp((db[k] + 90.0f) / 90.0f, 0.0f, 1.0f) * (p1.y - p0.y);
      if (hh < 1) continue;
      cv.dl->AddRectFilled(ImVec2(x0, p1.y - hh), ImVec2(x1, p1.y), theme::withAlpha(C.textDim, C.dark ? 0.10f : 0.12f), cv.d(4.0f),
                           k == 0 ? ImDrawFlags_RoundCornersBottomLeft : k == N - 1 ? ImDrawFlags_RoundCornersBottomRight : ImDrawFlags_RoundCornersNone);
    }
  }
  // a band that does not sound (muted, or another is soloed) stands darker, without its colour: a narrow one shows no M or S
  const ImU32 offCol = C.dark ? C.fieldBg : C.textFaint;
  const float offAlpha = C.dark ? 0.7f : 0.18f, onAlpha = C.dark && theme::isHighContrast() ? 0.09f : 0.06f;  // (High contrast's dark ground is near black)
  // (inside the graph's frame, and round where it is round)
  const float rIn = cv.d(4.0f) - 1.0f;
  for (int b = 0; b < nb; ++b)
    cv.dl->AddRectFilled(ImVec2(b == 0 ? p0.x + 1 : xs[b], p0.y + 1), ImVec2(b == nb - 1 ? p1.x - 1 : xs[b + 1], p1.y - 1),
                         bandGain(b) > 0 ? theme::withAlpha(colOf(b), onAlpha) : theme::withAlpha(offCol, offAlpha), rIn,
                         nb == 1 ? ImDrawFlags_RoundCornersAll : b == 0 ? ImDrawFlags_RoundCornersLeft : b == nb - 1 ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersNone);
  for (double dec : {10.0, 100.0, 1000.0, 10000.0})
    for (int m = 1; m <= 9; ++m) {
      const double fq = dec * m;
      if (fq < 20 || fq > 20000) continue;
      const float x = pui::freqToX(fq, p0.x, GW);
      if (fq > 20 && fq < 20000) cv.dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), m == 1 ? C.gridLine : C.gridSub, 1.0f);
      if (m == 1 || m == 2 || m == 5) {
        const std::string lb = fq >= 1000 ? b21::fmt("%gk", fq / 1000) : b21::fmt("%g", fq);
        b21::axisText(cv, ImVec2(x + cv.d(3.0f), p1.y - cv.d(13.0f)), lb.c_str(), -1);
      }
    }
  // K-539: a level whose place the last split's frequency takes (a split near the right end) is left out
  const float lastTagX1 = nb > 1 ? xs[nb - 1] + cv.d(34.0f) : p0.x, tagY1 = p0.y + cv.d(42.0f);
  for (int dbv = -18; dbv <= 18; dbv += 6) {
    const float y = yOf(dbv);
    cv.dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), dbv == 0 ? C.gridLine : C.gridSub, 1.0f);
    if (dbv != 0 && !(y - cv.d(12.0f) < tagY1 && lastTagX1 > p1.x - cv.d(28.0f))) b21::axisText(cv, ImVec2(p1.x - cv.d(6.0f), y - cv.d(12.0f)), b21::fmt("%+.0f", dbv).c_str(), 1);
  }
  std::vector<ImVec2> pts;
  pts.reserve(201);
  if (!sumView)
    for (int b = 0; b < nb; ++b) {
      const double g = bandGain(b);
      pts.clear();
      for (int i = 0; i <= 200; ++i) {
        const double hz = 20.0 * std::pow(1000.0, i / 200.0);
        pts.push_back(ImVec2(pui::freqToX(hz, p0.x, GW), yOf(blk::toDb(bandMag(b, hz) * g))));
      }
      cv.dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), theme::withAlpha(colOf(b), g > 0 ? 0.95f : 0.3f), 0, cv.d(1.6f));
    }
  pts.clear();
  for (int i = 0; i <= 200; ++i) {
    const double hz = 20.0 * std::pow(1000.0, i / 200.0);
    double re = 0;
    for (int b = 0; b < nb; ++b) re += bandMag(b, hz) * bandGain(b);
    pts.push_back(ImVec2(pui::freqToX(hz, p0.x, GW), yOf(blk::toDb(re))));
  }
  cv.dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), sumView ? C.textHi : theme::withAlpha(C.textHi, 0.45f), 0, cv.d(sumView ? 2.0f : 1.2f));
  for (int b = 0; b < nb && fx; ++b) {  // the engine's band peaks, 8 px beside the chips
    const float pk = fx->tel.a[b].load(std::memory_order_relaxed);
    const float x0 = xs[b] + cv.d(sends ? 34.0f : 62.0f), mw = std::clamp((pk + 60.0f) / 60.0f, 0.0f, 1.0f) * std::max(0.0f, xs[b + 1] - x0 - cv.d(8.0f));
    if (mw > 1) cv.dl->AddRectFilled(ImVec2(x0, p0.y + cv.d(9.0f)), ImVec2(x0 + mw, p0.y + cv.d(13.0f)), pk > -0.5f ? C.danger : colOf(b), cv.d(2.0f));
  }
  cv.dl->PopClipRect();

  // ---- graph controls
  GraphUi& gu = graphUi(t.key());
  ImGuiIO& io = ImGui::GetIO();
  const float zone = cv.d(8.0f), chipRow = cv.d(22.0f);
  int hotLine = -1, hotBand = -1;
  // bands: pads between the line zones, under the chip row
  for (int b = 0; b < nb; ++b) {
    ImGui::PushID(b + 900);
    const float x0 = b == 0 ? p0.x : xs[b] + zone, x1 = b == nb - 1 ? p1.x : xs[b + 1] - zone;
    if (x1 - x0 >= 4.0f) {
      // The shared graph pad: left / right pan, up / down level, wheel width; its double-click resets pan and
      // level, the width is reset with them here (one gesture, one undo step).
      const std::string id = std::string(bandName(nb, b)) + "##spband";
      const int lp = levelParam(b), wp = splitParam(b, SbWidth);
      dusk::graphPad(a, t, id.c_str(), ImVec2(x0, p0.y + chipRow), ImVec2(x1, p1.y), splitParam(b, SbPan), lp, wp, false, [&a, &t, lp, wp, b, nb, ref, sends] {
        return std::string(i18n::tr(bandName(nb, b))) + ": " + i18n::tr(ref ? (sends ? i18n::N_("send level") : "level") : "gain") + " " + paramText(a, t, lp) +
               "  \xC2\xB7  " + i18n::tr("width") + " " + paramText(a, t, wp) + "   (" + i18n::tr("up / down: level, left / right: pan, wheel: width") + ")";
      });
      const bool hov = ImGui::IsItemHovered() || ImGui::IsItemActive();
      if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        if (const auto d = describeParam(a.doc.song(), t.pid(wp)))
          if (getParam(a.doc.song(), t.pid(wp)).value_or(d->def) != d->def) a.doc.setParam(t.pid(wp), d->def, true);
      pui::paramContextMenu(a, t.pid(levelParam(b)), ImVec2(x0, p0.y + chipRow), ImVec2(x1, p1.y));
      pui::nameParamChild(t.pid(levelParam(b)), "graph");  // GSF: the band pad (paramContextMenu above renamed it params/bandNLevel, as the table's field)
      if (hov) hotBand = b;
      if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) gu.focusBand = b, gu.focusLine = -1;
    }
    // M / S chips (K-539: none in a band too narrow for them, where the next band's lay over them; the table below has both)
    if (xs[b + 1] - xs[b] < cv.d(sends ? 28.0f : 56.0f)) {
      ImGui::PopID();
      continue;
    }
    const ImVec2 c0(std::round(xs[b] + cv.d(6.0f)), std::round(p0.y + cv.d(4.0f)));  // whole pixels: a thin outline stays one line
    const ImU32 well = C.wellBg | IM_COL32_A_MASK;
    const ImU32 ground = bandGain(b) > 0 ? theme::mix(well, colOf(b), onAlpha) : theme::mix(well, offCol, offAlpha);
    chip(a, t, cv, muteParam(b), c0, ImVec2(c0.x + std::round(cv.d(20.0f)), c0.y + std::round(cv.d(15.0f))), "M", C.textDim, "M##spchip", ground);
    pui::nameParamChild(t.pid(muteParam(b)), "graph");  // GSF: the band's M chip on the graph (the table has params/bandNMute)
    if (!sends) { chip(a, t, cv, splitParam(b, SbSolo), ImVec2(c0.x + std::round(cv.d(28.0f)), c0.y), ImVec2(c0.x + std::round(cv.d(28.0f)) + std::round(cv.d(20.0f)), c0.y + std::round(cv.d(15.0f))), "S", colOf(b), "S##spchip", ground); pui::nameParamChild(t.pid(splitParam(b, SbSolo)), "graph"); }  // GSF: the band's S chip on the graph
    ImGui::PopID();
  }
  // split lines (after the bands, so their zones win)
  for (int k = 0; k < nb - 1; ++k) {
    ImGui::PushID(k + 700);
    const int fp = lines[k].param;
    const ParamId pid = t.pid(fp);
    // K-539: the grab zone starts under the chip row (it lay over the next band's M chip, whose left part
    // then moved the split instead of muting)
    const ImVec2 z0(xs[k + 1] - zone, p0.y + chipRow), z1(xs[k + 1] + zone, p1.y);
    ImGui::SetCursorScreenPos(z0);
    const std::string id = "split " + std::to_string(k + 1) + "##spline";
    ImGui::InvisibleButton(id.c_str(), ImVec2(z1.x - z0.x, z1.y - z0.y));
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    pui::devItemHere(pid);
    if (hov || act) {
      hotLine = k;
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    }
    if (ImGui::IsItemActivated()) {
      gu.drag = k, gu.anchorX = io.MousePos.x, gu.anchorHz = lines[k].hz, gu.anchorShift = io.KeyShift;
      for (int j = 0; j < 3; ++j) gu.startF[j] = pv(st, SpFreq1 + j, 1000);
      gu.focusLine = k, gu.focusBand = -1;
    }
    if (act && gu.drag == k && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
      if (io.KeyShift != gu.anchorShift) {  // re-anchor so the fine mode never jumps
        gu.anchorX = io.MousePos.x, gu.anchorHz = lines[k].hz, gu.anchorShift = io.KeyShift;
        for (int j = 0; j < 3; ++j) gu.startF[j] = pv(st, SpFreq1 + j, 1000);
      }
      const float dx = (io.MousePos.x - gu.anchorX) * (io.KeyShift ? 0.1f : 1.0f);
      double hz = std::clamp(pui::xToFreq(pui::freqToX(gu.anchorHz, p0.x, GW) + dx, p0.x, GW), sg::kLoHz, sg::kHiHz);
      if (io.KeyAlt) hz = sg::snapToNote(hz);
      const bool linked = (pv(st, SpLinked) >= 0.5f) != (io.KeyCtrl || io.KeySuper);
      if (linked) {
        const double ratio = hz / std::max(1.0, gu.startF[fp - SpFreq1]);
        for (int j = 0; j < nb - 1; ++j) a.doc.setParam(t.pid(SpFreq1 + j), std::clamp(gu.startF[j] * ratio, sg::kLoHz, sg::kHiHz), true);
      } else {
        a.doc.setParam(pid, hz, true);
      }
    }
    if (ImGui::IsItemDeactivated()) gu.drag = -1, a.doc.endGesture();
    if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
      if (auto d = describeParam(a.doc.song(), pid)) a.doc.setParam(pid, d->def, false);
    if (hov && !act && io.MouseWheel != 0.0f) {
      const int spar = slopeParamOf(k);
      const int cur = std::lround(pv(st, spar, ref ? 3.f : 1.f)), top = ref ? kSplitSlopes - 1 : 2;
      const int nv = gl::clampSafe(cur + (io.MouseWheel > 0 ? 1 : -1), 0, top);
      if (nv != cur) a.doc.setParam(t.pid(spar), nv, false);
    }
    pui::paramContextMenu(a, pid, z0, z1);
    pui::nameParamChild(pid, "handle");  // GSF: the split line on the graph (its knob is params/splitN); after the menu, which names the zone by its parameter
    if (hov && !act)
      a.setHint(keycaps::fill(i18n::N_("Split: %s   (drag \xC2\xB7 Shift fine \xC2\xB7 Alt snaps to notes \xC2\xB7 Ctrl / Cmd flips Link "
                                        "\xC2\xB7 wheel: slope \xC2\xB7 double-click resets \xC2\xB7 right-click for menu)"),
                               {b21::hzText(lines[k].hz)}));
    ImGui::PopID();
  }
  // keys for the focused handle
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) gu.focusLine = gu.focusBand = -1;
  if (gu.focusLine >= nb - 1) gu.focusLine = -1;
  if (gu.focusBand >= nb) gu.focusBand = -1;
  if ((gu.focusLine >= 0 || gu.focusBand >= 0) && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !io.WantTextInput && !ImGui::IsAnyItemActive()) {
    const int h = (ImGui::IsKeyPressed(ImGuiKey_RightArrow) ? 1 : 0) - (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) ? 1 : 0);
    const int v = (ImGui::IsKeyPressed(ImGuiKey_UpArrow) ? 1 : 0) - (ImGui::IsKeyPressed(ImGuiKey_DownArrow) ? 1 : 0);
    if (gu.focusLine >= 0) {
      const int k = gu.focusLine;
      if (h != 0) a.doc.setParam(t.pid(lines[k].param), sg::nudge(lines[k].hz, h, io.KeyShift), false);
      if (v != 0) {
        const int spar = slopeParamOf(k), top = ref ? kSplitSlopes - 1 : 2;
        const int cur = std::lround(pv(st, spar, ref ? 3.f : 1.f));
        if (gl::clampSafe(cur + v, 0, top) != cur) a.doc.setParam(t.pid(spar), gl::clampSafe(cur + v, 0, top), false);
      }
    } else {
      const int b = gu.focusBand;
      if (h != 0) {
        const double pan = std::clamp(pv(st, splitParam(b, SbPan)) + h * (io.KeyShift ? 0.01 : 0.05), -1.0, 1.0);
        a.doc.setParam(t.pid(splitParam(b, SbPan)), pan, false);
      }
      if (v != 0)
        if (auto d = describeParam(a.doc.song(), t.pid(levelParam(b))))
          a.doc.setParam(t.pid(levelParam(b)), d->clamp(sg::levelStep(pv(st, levelParam(b)), v, io.KeyShift)), false);
    }
  }
  // focus marks and read-outs
  cv.dl->PushClipRect(p0, p1, true);
  // (the focused band's outline first: the split labels sit on its sides, over it; K-539)
  if (gu.focusBand >= 0) cv.dl->AddRect(ImVec2(xs[gu.focusBand] + 1, p0.y + 1), ImVec2(xs[gu.focusBand + 1] - 1, p1.y - 1), C.hot, cv.d(3.0f), 0, 1.5f);
  for (int k = 0; k < nb - 1; ++k) {
    const bool hot = hotLine == k || gu.focusLine == k;
    cv.dl->AddLine(ImVec2(xs[k + 1], p0.y), ImVec2(xs[k + 1], p1.y), hot ? C.textHi : theme::withAlpha(C.textHi, 0.7f), cv.d(hot ? 2.4f : 1.4f));
    cv.dl->AddCircleFilled(ImVec2(xs[k + 1], yOf(0)), cv.d(hot ? 5.0f : 4.0f), gu.focusLine == k ? C.hot : C.textHi);
    const std::string lb = b21::hzText(lines[k].hz);
    ImGui::PushFont(app().fontMono, cv.font(10.0f));
    const ImVec2 ts = ImGui::CalcTextSize(lb.c_str());
    const float tx = gl::clampSafe(xs[k + 1] - ts.x * 0.5f, p0.x + cv.d(4.0f), p1.x - ts.x - cv.d(4.0f)), ty = p0.y + cv.d(24.0f);
    cv.dl->AddRectFilled(ImVec2(tx - cv.d(4.0f), ty - cv.d(2.0f)), ImVec2(tx + ts.x + cv.d(4.0f), ty + ts.y + cv.d(2.0f)), theme::withAlpha(C.wellBg, 0.95f), cv.d(3.0f));  // (opaque enough to hide the outline under it)
    cv.dl->AddText(ImVec2(tx, ty), hot ? C.textHi : C.text, lb.c_str());
    ImGui::PopFont();
  }
  {
    std::string ro;
    float rx = 0;
    if (hotLine >= 0) {
      const double hz = lines[hotLine].hz;
      ro = b21::hzText(hz) + "  \xC2\xB7  " + sg::noteName(hz) + b21::fmt(" %+.0f ct", sg::centsOff(hz)) + "  \xC2\xB7  " + slopeText(hotLine);
      rx = xs[hotLine + 1];
    } else if (hotBand >= 0) {
      const int b = hotBand;
      const double lo = b == 0 ? 20.0 : lines[b - 1].hz, hi = b == nb - 1 ? 20000.0 : lines[b].hz;
      ro = std::string(i18n::tr(bandName(nb, b))) + "  " + b21::hzText(lo) + " - " + b21::hzText(hi) + "  \xC2\xB7  " + paramText(a, t, levelParam(b)) + "  \xC2\xB7  " +
           i18n::tr("pan") + " " + paramText(a, t, splitParam(b, SbPan)) + "  \xC2\xB7  " + i18n::tr("width") + " " + paramText(a, t, splitParam(b, SbWidth));
      if (pv(st, muteParam(b)) >= 0.5f) ro += std::string("  \xC2\xB7  ") + i18n::tr("muted");
      if (!sends && pv(st, splitParam(b, SbSolo)) >= 0.5f) ro += std::string("  \xC2\xB7  ") + i18n::tr("solo");
      rx = (xs[b] + xs[b + 1]) * 0.5f;
      a.setHint(keycaps::fill(i18n::N_("%s   (drag up / down: level \xC2\xB7 left / right: pan \xC2\xB7 wheel: width \xC2\xB7 Shift fine \xC2\xB7 double-click resets \xC2\xB7 click, then arrow keys)"), {ro}));
    }
    if (!ro.empty()) {
      ImGui::PushFont(app().fontMono, cv.font(10.0f));
      const ImVec2 ts = ImGui::CalcTextSize(ro.c_str());
      const float tx = gl::clampSafe(rx - ts.x * 0.5f, p0.x + cv.d(4.0f), p1.x - ts.x - cv.d(4.0f)), ty = p1.y - cv.d(34.0f);
      cv.dl->AddRectFilled(ImVec2(tx - cv.d(5.0f), ty - cv.d(3.0f)), ImVec2(tx + ts.x + cv.d(5.0f), ty + ts.y + cv.d(3.0f)), theme::withAlpha(C.wellBg, 0.94f), cv.d(3.0f));
      cv.dl->AddRect(ImVec2(tx - cv.d(5.0f), ty - cv.d(3.0f)), ImVec2(tx + ts.x + cv.d(5.0f), ty + ts.y + cv.d(3.0f)), C.wellBorder, cv.d(3.0f));
      cv.dl->AddText(ImVec2(tx, ty), C.textHi, ro.c_str());
      ImGui::PopFont();
    }
  }
  cv.dl->PopClipRect();

  // ---------------- Crossovers ----------------
  const float y2 = gy + gh + kG, h2 = 192;
  const float wX = 3 * kCell + 2 * kIn;
  {
    lg::card(cv, "crossovers", kM, y2, wX, h2, "Crossovers", xoCol);
    static const char* bc[3] = {"2", "3", "4"};
    lg::seg(a, t, cv, SpBands, kM + kIn, y2 + 38, 2 * kCell - 8, lg::kCtl, bc, 3, false, xoCol, false, "bands");  // K-544: 8 px to Link
    dusk::togglePill(a, t, cv, SpLinked, kM + kIn + 2 * kCell, y2 + 38, kCell, lg::kCtl, "Link", false, xoCol);  // K-542: worded face
    const float r1 = y2 + 72;
    for (int k = 0; k < 3; ++k) {
      const char* nm[3] = {"Split 1", "Split 2", "Split 3"};
      lg::knob(a, t, cv, SpFreq1 + k, kM + kIn + kCell * (k + 0.5f), r1, kKnob, nm[k], kCell, colOf(std::min(k, nb - 1)), [](double v) { return b21::hzText(v); },
               k >= nb - 1);
    }
    const float ry = y2 + h2 - kIn - lg::kCtl;
    if (ref) {
      for (int k = 0; k < 3; ++k) {
        k401fx::combo(a, t, cv, SpSlopeA + k, kM + kIn + kCell * k + 2, ry, kCell - 4, lg::kCtl);
        if (k >= nb - 1) lg::dimCover(cv, kM + kIn + kCell * k + 2, ry, kCell - 4, lg::kCtl);
      }
    } else {
      static const char* ls[3] = {"12 dB", "24 dB", "48 dB"};
      lg::seg(a, t, cv, SpSlope, kM + kIn, ry, wX - 2 * kIn, lg::kCtl, ls, 3, false, xoCol, false, "slope");
    }
  }

  // ---------------- Bands table ----------------
  {
    const float x0 = kM + wX + kG, w = kW - kM - x0;
    lg::card(cv, "bands", x0, y2, w, h2, "Band outputs", outCol);
    struct Col {
      float x, w;
      const char* cap;
    };
    const float bx = x0 + kIn;
    const Col cols[10] = {{0, 54, "Band"},  {58, 22, "M"},    {84, 22, "S"},    {110, 84, "Gain"},  {198, 76, "Pan"},
                          {278, 76, "Width"}, {362, 84, "Level"}, {450, 84, "Send"}, {538, 22, "M"}, {564, 66, "Send to"}};
    for (const Col& c : cols) {
      ImGui::PushFont(app().fontBold, cv.font(lg::kFCap));
      const char* s = i18n::tr(c.cap);
      const float tw = ImGui::CalcTextSize(s).x / cv.s;
      cv.dl->AddText(cv.p(c.w < 30 ? bx + c.x + (c.w - tw) * 0.5f : bx + c.x, y2 + 38), C.textDim, s);
      ImGui::PopFont();
    }
    cv.dl->AddLine(cv.p(bx + 356, y2 + 36), cv.p(bx + 356, y2 + h2 - kIn), C.gridLine, 1.0f);
    for (int b = 0; b < 4; ++b) {
      ImGui::PushID(b + 300);
      const float ry = y2 + 58 + 31.0f * b, rh = 24;
      const bool on = b < nb;
      if (on) {
        cv.dl->AddCircleFilled(cv.p(bx + 5, ry + rh * 0.5f), cv.d(4.0f), colOf(b));
        lg::text(cv, nullptr, lg::kFLabel, bx + 14, ry + 5, C.text, i18n::tr(bandName(nb, b)));
      } else {
        lg::text(cv, nullptr, lg::kFLabel, bx + 14, ry + 5, C.textFaint, b21::fmt("Band %.0f", b + 1).c_str());
      }
      auto cr = [&](int i) { return std::make_pair(cv.p(bx + cols[i].x, ry), cv.p(bx + cols[i].x + cols[i].w, ry + rh)); };
      auto c1 = cr(1), c2 = cr(2), c8 = cr(8);
      audit::nextGridCell();  // K-544: a cell of the band table (a data grid, not a button row)
      chip(a, t, cv, splitParam(b, SbMute), c1.first, c1.second, "M", C.textDim, "M##tbl");
      audit::nextGridCell();  // K-544: a cell of the band table (a data grid, not a button row)
      chip(a, t, cv, splitParam(b, SbSolo), c2.first, c2.second, "S", on ? colOf(b) : C.textDim, "S##tbl");
      const ImU32 bcol = on ? colOf(b) : C.textDim;
      audit::nextGridCell();  // K-544: a cell of the band table (a data grid, not a button row)
      lg::valueBar(a, t, cv, splitParam(b, SbGain), bx + cols[3].x, ry, cols[3].w, rh, "", bcol);
      audit::nextGridCell();  // K-544: a cell of the band table (a data grid, not a button row)
      lg::valueBar(a, t, cv, splitParam(b, SbPan), bx + cols[4].x, ry, cols[4].w, rh, "", bcol);
      audit::nextGridCell();  // K-544: a cell of the band table (a data grid, not a button row)
      lg::valueBar(a, t, cv, splitParam(b, SbWidth), bx + cols[5].x, ry, cols[5].w, rh, "", bcol);
      audit::nextGridCell();  // K-544: a cell of the band table (a data grid, not a button row)
      lg::valueBar(a, t, cv, splitParam2(b, SxMain), bx + cols[6].x, ry, cols[6].w, rh, "", bcol, [](double v) {
        return v <= kSplitSilentDb + 0.01 ? std::string("off") : b21::fmt("%+.1f dB", v);
      });
      audit::nextGridCell();  // K-544: a cell of the band table (a data grid, not a button row)
      lg::valueBar(a, t, cv, splitParam2(b, SxSend), bx + cols[7].x, ry, cols[7].w, rh, "", bcol, [](double v) {
        return v <= kSplitSilentDb + 0.01 ? std::string("off") : b21::fmt("%+.1f dB", v);
      });
      audit::nextGridCell();  // K-544: a cell of the band table (a data grid, not a button row)
      chip(a, t, cv, splitParam2(b, SxSendMute), c8.first, c8.second, "M", C.textDim, "SM##tbl");
      audit::nextGridCell();  // K-544: a cell of the band table (a data grid, not a button row)
      lg::routeField(a, t, cv, splitParam2(b, SxSendTo), bx + cols[9].x, ry, cols[9].w, rh, "",
                   [](int v) { return v < 0 ? std::string("none") : b21::fmt("%.0f", v); }, -1, 33, "send this band to a track or route");
      if (!ref) lg::dimCover(cv, bx + cols[6].x, ry, cols[9].x + cols[9].w - cols[6].x, rh);
      if (!on) lg::dimCover(cv, bx + cols[1].x, ry, cols[9].x + cols[9].w - cols[1].x, rh);
      ImGui::PopID();
    }
  }

  // ---------------- bottom strip ----------------
  {
    const float y = y2 + h2 + kG, h = kH - kM - y, by = y + (h - lg::kCtl) * 0.5f;
    lg::card(cv, "strip", kM, y, kW - 2 * kM, h);
    float x = kM + kIn;
    static const char* md[2] = {"Legacy engine", "Reference engine"};
    lg::seg(a, t, cv, SpModel, x, by, 236, lg::kCtl, md, 2, false, engCol, false, "engine");
    x += 236 + 12;
    const bool lin = pv(st, SpLinear) >= 0.5f;
    lg::toggle(a, t, cv, SpLinear, x, by, 128, lg::kCtl, "Linear phase", engCol, !ref);
    x += 128 + 8;
    k401fx::combo(a, t, cv, SpQuality, x, by, 118, lg::kCtl);
    if (!ref || !lin) lg::dimCover(cv, x, by, 118, lg::kCtl);
    x += 118 + 8;
    lg::valueBar(a, t, cv, SpLinSpeed, x, by, 150, lg::kCtl, "Speed", engCol, {}, !ref || !lin);
    x += 150 + 8;
    const std::string lat = ref && lin && fx ? b21::fmt("%.0f smp", fx->tel.v[TvLatency].load(std::memory_order_relaxed)) : std::string("0 smp");
    lg::text(cv, app().fontMono, lg::kFValue, x, by + 7, C.textDim, lat.c_str());
    x += 72;
    k401fx::combo(a, t, cv, SpRoute, x, by, kW - kM - kIn - x, lg::kCtl);
    if (!ref) lg::dimCover(cv, x, by, kW - kM - kIn - x, lg::kCtl);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::spectral
