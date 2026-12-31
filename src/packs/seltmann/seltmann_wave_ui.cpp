// Gridline — "seltmann" pack: the editor's waveform parts. The waveform (the region with its bar
// grid and the regions coloured by their letter; the tools decide what a click does: Play plays a
// region and opens its card, Cut adds and removes cuts, Grid moves and stretches the beat grid), the
// whole-song strip (sections and the region being chopped, songs only, can be hidden), the section
// buttons under it and the chop settings of the Chop card (mode, division / sensitivity / count /
// grain length, snapping).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "../../../third_party/imgui/imgui_internal.h"
#include "../../app/PluginSkin.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "seltmann_ui.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::seltmann::sui {

using theme::pal;

namespace {

// Min / max / RMS of the source over [f0, f1) (peaks when coarse, samples when fine).
void range(const Ed& e, const Sample* s, double f0, double f1, float& mn, float& mx, float& rms) {
  mn = mx = rms = 0;
  if (f1 <= f0) return;
  const Peaks* pk = e.job && e.job->state == 1 ? &e.job->peaks : nullptr;
  if (pk && !pk->mx.empty() && f1 - f0 >= kPeakBlock) {
    const auto b0 = static_cast<int64_t>(f0 / kPeakBlock), b1 = std::max(b0 + 1, static_cast<int64_t>(std::ceil(f1 / kPeakBlock)));
    bool first = true;
    double sq = 0;
    int cnt = 0;
    for (int64_t b = std::max<int64_t>(0, b0); b < b1 && b < static_cast<int64_t>(pk->mx.size()); ++b) {
      if (first) mn = pk->mn[static_cast<size_t>(b)], mx = pk->mx[static_cast<size_t>(b)], first = false;
      mn = std::min(mn, pk->mn[static_cast<size_t>(b)]);
      mx = std::max(mx, pk->mx[static_cast<size_t>(b)]);
      if (b < static_cast<int64_t>(pk->rms.size())) sq += static_cast<double>(pk->rms[static_cast<size_t>(b)]) * pk->rms[static_cast<size_t>(b)], ++cnt;
    }
    rms = cnt ? static_cast<float>(std::sqrt(sq / cnt)) : 0.f;
    return;
  }
  if (!s) return;
  const int64_t n = static_cast<int64_t>(s->frames());
  const int64_t a = gl::clampSafe<int64_t>(static_cast<int64_t>(f0), 0, n), b = gl::clampSafe<int64_t>(static_cast<int64_t>(std::ceil(f1)), a, n);
  bool first = true;
  double sq = 0;
  const bool st = !s->mono() && s->right.size() == s->left.size();
  for (int64_t i = a; i < b; ++i) {
    float l = s->left[static_cast<size_t>(i)];
    float r = st ? s->right[static_cast<size_t>(i)] : l;
    if (first) mn = std::min(l, r), mx = std::max(l, r), first = false;
    mn = std::min(mn, std::min(l, r));
    mx = std::max(mx, std::max(l, r));
    sq += 0.25 * (static_cast<double>(l) + r) * (static_cast<double>(l) + r);
  }
  rms = b > a ? static_cast<float>(std::sqrt(sq / static_cast<double>(b - a))) : 0.f;
}

int barOfFrame(const Model& m, double f) {
  const int bpb = std::max(1, m.grid.beatsPerBar);
  return static_cast<int>(std::lround((beatAt(m.grid, f) - m.grid.bar1) / bpb));
}

// Horizontal slider over a float (UI value). Returns true on release after a change.
bool hslider(App& a, const char* id, ImVec2 p0, float w, float& v, float mn, float mx, const char* fmt, const char* label, const char* hint) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float lw = label ? a.fontRegular->CalcTextSizeA(theme::kFontCaption, 1e9f, 0, i18n::tr(label)).x + 8 : 0;
  if (label) dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(p0.x, p0.y + 4), P.textDim, i18n::tr(label));
  const float x0 = p0.x + lw, tw = w - lw - 46;
  ImGui::SetCursorScreenPos(ImVec2(x0, p0.y));
  ImGui::InvisibleButton(id, ImVec2(tw, 22));
  const bool hv = ImGui::IsItemHovered(), ac = ImGui::IsItemActive();
  if (hv && hint) ui::Tooltip(i18n::tr(hint));
  if (ac) v = gl::clampSafe(mn + (mx - mn) * (ImGui::GetIO().MousePos.x - x0) / std::max(1.0f, tw), mn, mx);
  const float n = (v - mn) / std::max(1e-6f, mx - mn);
  const float cy = p0.y + 11;
  dl->AddRectFilled(ImVec2(x0, cy - 2), ImVec2(x0 + tw, cy + 2), P.surface900, 2);
  dl->AddRectFilled(ImVec2(x0, cy - 2), ImVec2(x0 + tw * n, cy + 2), accent(), 2);
  dl->AddCircleFilled(ImVec2(x0 + tw * n, cy), hv || ac ? 6.5f : 5.5f, P.paper, 16);
  dl->AddCircle(ImVec2(x0 + tw * n, cy), hv || ac ? 6.5f : 5.5f, accent(), 16, 1.5f);
  char b[24];
  std::snprintf(b, sizeof b, fmt, static_cast<double>(v));
  dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(x0 + tw + 8, p0.y + 5), P.text, b);
  return ImGui::IsItemDeactivated();
}

}  // namespace

// ------------------------------------------------------------------ whole-song strip
void drawStrip(App& a, const PluginTarget& t, Ed& e, ImVec2 p0, ImVec2 p1, const LiveView& lv) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  skin::insetField(dl, p0, p1, P.well, theme::kRadiusBase);
  const ImVec2 g0(p0.x + 8, p0.y + 3), g1(p1.x - 8, p1.y - 3);
  const float w = g1.x - g0.x;
  SamplePtr smp = sampleOf(e);
  const double N = e.hasModel ? static_cast<double>(e.m.srcFrames) : (smp ? static_cast<double>(smp->frames()) : 0.0);
  const float bandY0 = g0.y, bandY1 = g0.y + 4, waveY0 = g0.y + 6, waveY1 = g1.y - 1;
  const float mid = (waveY0 + waveY1) * 0.5f, half = (waveY1 - waveY0) * 0.5f;
  if (N <= 0) {
    if (e.job && e.job->state == 0) textC(dl, a.fontRegular, theme::kFontCaption, ImVec2((g0.x + g1.x) * 0.5f, mid), P.textDim, i18n::tr("Decoding..."));
    return;
  }
  auto X = [&](double f) { return g0.x + static_cast<float>(f / N) * w; };
  // region (live while dragging)
  double ra = static_cast<double>(e.m.regionStart), rb = static_cast<double>(e.m.regionEnd);
  if (e.dragRegion) ra = e.dragA, rb = e.dragB;
  // waveform
  const bool havePeaks = e.job && e.job->state == 1;
  if (havePeaks) {
    for (int px = 0; px < static_cast<int>(w); ++px) {
      const double f0 = N * px / w, f1 = N * (px + 1) / w;
      float mn, mx, rms;
      range(e, smp.get(), f0, f1, mn, mx, rms);
      const bool in = e.hasModel && f1 > ra && f0 < rb;
      const ImU32 col = in ? accent() : theme::withAlpha(P.textDim, 0.85f);
      const float x = g0.x + px + 0.5f;
      dl->AddLine(ImVec2(x, mid - std::max(0.5f, mx * half)), ImVec2(x, mid - std::min(-0.5f, mn * half)), theme::withAlpha(col, 0.38f), 1.0f);
      const float rh = std::max(0.5f, std::min(1.0f, rms * 1.41f) * half);
      dl->AddLine(ImVec2(x, mid - rh), ImVec2(x, mid + rh), col, 1.0f);
    }
  } else if (e.job && e.job->state == 0) {
    const float p = e.job->progress.load();
    char b[64];
    std::snprintf(b, sizeof b, "%s  %d%%", i18n::tr("Finding the tempo, the beats and the sections"), static_cast<int>(p * 100));
    textC(dl, a.fontRegular, theme::kFontCaption, ImVec2((g0.x + g1.x) * 0.5f, mid), P.textDim, b);
  }
  if (!e.hasModel) return;
  const Model& m = e.m;
  // section bands
  for (size_t i = 0; i < m.grid.sections.size(); ++i) {
    const auto& s = m.grid.sections[i];
    const float x0 = X(frameAt(m.grid, s.firstBeat)), x1 = X(frameAt(m.grid, s.endBeat));
    if (x1 - x0 < 2) continue;
    dl->AddRectFilled(ImVec2(x0 + 1, bandY0), ImVec2(x1 - 1, bandY1), slotColor(s.label, 0.75f), 1.5f);
  }
  // bar ticks + labels
  const int bars = barCount(m);
  if (bars > 0) {
    const float barPx = w * static_cast<float>((barStartFrame(m, 1) - barStartFrame(m, 0)) / N);
    int every = 1;
    while (every * barPx < 34 && every < 256) every *= 2;
    int tickEvery = 1;
    while (tickEvery * barPx < 5 && tickEvery < 64) tickEvery *= 2;
    for (int b = 0; b <= bars; b += tickEvery) {
      const float x = std::round(X(barStartFrame(m, b))) + 0.5f;
      const bool lab = b % every == 0;
      dl->AddLine(ImVec2(x, g1.y - (lab ? 4.0f : 2.0f)), ImVec2(x, g1.y), theme::withAlpha(P.textDim, lab ? 0.6f : 0.3f), 1);
    }
  }
  // region
  {
    const float x0 = X(ra), x1 = std::max(X(rb), x0 + 2);
    dl->AddRectFilled(ImVec2(x0, waveY0 - 1), ImVec2(x1, g1.y), theme::withAlpha(accent(), 0.10f), 2);
    dl->AddRect(ImVec2(x0, waveY0 - 1), ImVec2(x1, g1.y), theme::withAlpha(accent(), 0.9f), 2, 0, 1.5f);
    for (float hx : {x0, x1}) dl->AddRectFilled(ImVec2(hx - 2, mid - 6), ImVec2(hx + 2, mid + 6), P.paper, 2);
  }
  // playhead
  if (lv.srcFrame >= 0) {
    const float x = X(lv.srcFrame);
    dl->AddLine(ImVec2(x, g0.y), ImVec2(x, g1.y), theme::withAlpha(P.playhead, 0.95f), 1.5f);
  }
  // interaction: drag edges / move / draw a new region (whole bars); double-click a section band
  ImGui::SetCursorScreenPos(g0);
  ImGui::InvisibleButton("##sov", ImVec2(w, g1.y - g0.y));
  const bool hv = ImGui::IsItemHovered();
  const ImVec2 mp = ImGui::GetIO().MousePos;
  const double fm = gl::clampSafe(static_cast<double>((mp.x - g0.x) / w) * N, 0.0, N);
  const float rx0 = X(e.m.regionStart), rx1 = X(e.m.regionEnd);
  if (hv && !ImGui::IsItemActive()) {
    if (std::fabs(mp.x - rx0) < 6 || std::fabs(mp.x - rx1) < 6) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    char b[64];
    std::snprintf(b, sizeof b, "%s %d  ·  %s", i18n::tr("Bar"), barOfFrame(m, fm) + 1, fmtTime(fm / m.srcRate).c_str());
    ui::Tooltip((std::string(b) + "\n" +
                 i18n::tr("Drag the box or its edges to pick the bars to chop, drag elsewhere for a new one, double-click a section to take it"))
                    .c_str());
  }
  if (ImGui::IsItemActivated()) {
    e.dragA = static_cast<double>(e.m.regionStart);
    e.dragB = static_cast<double>(e.m.regionEnd);
    e.dragGrab = fm;
    if (std::fabs(mp.x - rx0) < 6) e.dragRegion = 1;
    else if (std::fabs(mp.x - rx1) < 6) e.dragRegion = 2;
    else if (mp.x > rx0 && mp.x < rx1 && mp.y > bandY1) e.dragRegion = 3;
    else e.dragRegion = 4;
  }
  if (ImGui::IsItemActive() && e.dragRegion) {
    const int bpbBars = std::max(0, bars);
    auto snapBar = [&](double f) { return gl::clampSafe(barOfFrame(m, f), 0, std::max(0, bpbBars)); };
    const int ba = barOfFrame(m, static_cast<double>(e.m.regionStart)), bb = barOfFrame(m, static_cast<double>(e.m.regionEnd));
    int na = ba, nb = bb;
    if (e.dragRegion == 1) na = std::min(snapBar(fm), bb - 1);
    else if (e.dragRegion == 2) nb = std::max(snapBar(fm), ba + 1);
    else if (e.dragRegion == 3) {
      const int d = barOfFrame(m, fm) - barOfFrame(m, e.dragGrab);
      const int len = bb - ba;
      na = gl::clampSafe(ba + d, 0, std::max(0, bpbBars - len));
      nb = na + len;
    } else {
      const int g = snapBar(e.dragGrab), c = snapBar(fm);
      na = std::min(g, c), nb = std::max(g, c) + 1;
    }
    e.dragA = std::max(0.0, barStartFrame(m, na));
    e.dragB = std::min(N, barStartFrame(m, std::max(na + 1, nb)));
    ImGui::SetMouseCursor(e.dragRegion == 3 ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_ResizeEW);
  }
  if (ImGui::IsItemDeactivated() && e.dragRegion) {
    const bool moved = std::llabs(static_cast<int64_t>(e.dragA) - e.m.regionStart) > 1 || std::llabs(static_cast<int64_t>(e.dragB) - e.m.regionEnd) > 1;
    if (moved) {
      Model nm = e.m;
      nm.regionStart = static_cast<int64_t>(std::llround(e.dragA));
      nm.regionEnd = static_cast<int64_t>(std::llround(e.dragB));
      if (nm.chop.mode == ChopManual) nm.chop.mode = ChopGrid;
      rechopKeepPattern(nm, smp.get());
      commit(a, t, e, nm, i18n::N_("Select the region"));
      e.selSlice = 0;
    }
    e.dragRegion = 0;
  }
  if (hv && ImGui::IsMouseDoubleClicked(0))
    for (const auto& s : m.grid.sections)
      if (fm >= frameAt(m.grid, s.firstBeat) && fm < frameAt(m.grid, s.endBeat)) {
        Model nm = e.m;
        nm.regionStart = static_cast<int64_t>(std::llround(std::max(0.0, frameAt(m.grid, s.firstBeat))));
        nm.regionEnd = static_cast<int64_t>(std::llround(std::min(N, frameAt(m.grid, s.endBeat))));
        rechopKeepPattern(nm, smp.get());
        commit(a, t, e, nm, i18n::N_("Select a section"));
        e.dragRegion = 0;
        break;
      }
}

// ------------------------------------------------------------------ chop settings (Chop card)
void drawChopSettings(App& a, const PluginTarget& t, Ed& e, ImVec2 p0, float W) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (!e.hasModel) return;
  SamplePtr smp = sampleOf(e);
  Model& m = e.m;
  float x = p0.x;
  dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(x, p0.y + 6), P.textFaint, i18n::tr("CHOP"));
  x += 38;
  static const char* const modes[ChopModeCount] = {i18n::N_("Grid"), i18n::N_("Hits"), i18n::N_("Sections"), i18n::N_("Equal"), i18n::N_("Grains"),
                                                    i18n::N_("Manual")};
  static const char* const modeHints[ChopModeCount] = {
      i18n::N_("Cut on the beat grid: bars, beats or subdivisions"), i18n::N_("Cut at the transients (drum hits, note starts)"),
      i18n::N_("Cut where the song's sections change"), i18n::N_("Cut into equal pieces"),
      i18n::N_("Microsampling: cut into short grains of a fixed length"), i18n::N_("Keep the cuts placed by hand")};
  int mode = m.chop.mode;
  if (pills(a, "##schopmode", ImVec2(x, p0.y + 1), 372, 24, modes, ChopModeCount, mode, modeHints)) {
    Model nm = m;
    nm.chop.mode = mode;
    nm.chop.autoSize = false;
    rechopKeepPattern(nm, smp.get());
    commit(a, t, e, nm, i18n::N_("Chop mode"));
  }
  x += 384;
  const float snapW = 214;
  const float ctrlW = p0.x + W - snapW - 12 - x;
  switch (m.chop.mode) {
    case ChopGrid: {
      static const char* const divs[DivCount] = {"8", "4", "2", "1", "1/2", "1/4", "1/8", "1/16", "1/32", "1/64", "1/8T", "1/16T"};
      static const char* const divHints[DivCount] = {i18n::N_("8 bars"),       i18n::N_("4 bars"),         i18n::N_("2 bars"),
                                                     i18n::N_("1 bar"),        i18n::N_("Half a bar"),     i18n::N_("Beats (quarter notes)"),
                                                     i18n::N_("Eighth notes"), i18n::N_("Sixteenth notes"), i18n::N_("Thirty-second notes"),
                                                     i18n::N_("Sixty-fourth notes"), i18n::N_("Eighth-note triplets"), i18n::N_("Sixteenth-note triplets")};
      int d = m.chop.division;
      if (pills(a, "##sdiv", ImVec2(x, p0.y + 1), ctrlW, 24, divs, DivCount, d, divHints, true)) {
        Model nm = m;
        nm.chop.division = d;
        nm.chop.autoSize = false;
        rechopKeepPattern(nm, smp.get());
        commit(a, t, e, nm, i18n::N_("Chop division"));
      }
      break;
    }
    case ChopTransients: {
      float v = m.chop.sensitivity;
      const bool rel = hslider(a, "##ssens", ImVec2(x, p0.y + 1), ctrlW, v, 0.0f, 1.0f, "%.2f", i18n::N_("Sensitivity"),
                               i18n::N_("More sensitive: more, softer hits become cuts"));
      if (v != m.chop.sensitivity || rel) {
        m.chop.sensitivity = v;
        if (rel) {
          Model nm = m;
          rechopKeepPattern(nm, smp.get());
          commit(a, t, e, nm, i18n::N_("Hit sensitivity"));
        }
      }
      break;
    }
    case ChopEqual: {
      float v = static_cast<float>(m.chop.count);
      const bool rel = hslider(a, "##scount", ImVec2(x, p0.y + 1), ctrlW, v, 2.0f, 64.0f, "%.0f", i18n::N_("Slices"), nullptr);
      const int c = static_cast<int>(std::lround(v));
      if (c != m.chop.count || rel) {
        Model nm = m;
        nm.chop.count = c;
        rechopKeepPattern(nm, smp.get());
        commit(a, t, e, nm, i18n::N_("Slice count"), 0x5E1700ull);
      }
      break;
    }
    case ChopGrains: {
      float v = m.chop.grainMs;
      const bool rel = hslider(a, "##sgrain", ImVec2(x, p0.y + 1), ctrlW, v, 10.0f, 250.0f, "%.0f ms", i18n::N_("Grain"),
                               i18n::N_("Microsampling grain length (20 to 120 ms is typical)"));
      if (v != m.chop.grainMs) m.chop.grainMs = v;
      if (rel) {
        Model nm = m;
        rechopKeepPattern(nm, smp.get());
        commit(a, t, e, nm, i18n::N_("Grain length"));
      }
      break;
    }
    default: {
      const char* s = m.chop.mode == ChopSections ? i18n::tr("Cuts follow the detected sections") : i18n::tr("Double-click the waveform to add a cut, drag a cut to move it, right-click to remove it");
      theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption, ImVec2(x + 2, p0.y + 6), ctrlW, P.textDim, s);
      break;
    }
  }
  // snap + zero crossings
  const float sx = p0.x + W - snapW;
  dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(sx, p0.y + 6), P.textFaint, i18n::tr("SNAP"));
  static const char* const snaps[4] = {i18n::N_("Off"), i18n::N_("Grid"), i18n::N_("Hit"), i18n::N_("Zero")};
  static const char* const snapHints[4] = {i18n::N_("Cuts go where you drop them"), i18n::N_("Cuts snap to sixteenths of the beat grid"),
                                           i18n::N_("Cuts snap to the nearest transient"), i18n::N_("Cuts snap to the nearest zero crossing")};
  int sn = m.chop.snap;
  if (pills(a, "##ssnap", ImVec2(sx + 38, p0.y + 1), 146, 24, snaps, 4, sn, snapHints)) {
    Model nm = m;
    nm.chop.snap = sn;
    commit(a, t, e, nm, i18n::N_("Snap"));
  }
  ImGui::SetCursorScreenPos(ImVec2(sx + 188, p0.y + 1));
  if (ui::IconButton("##szc", ui::Icon::ZeroCross, m.chop.zeroCross, 24, i18n::tr("Move every cut to the nearest zero crossing (no clicks)"),
                     accent())) {
    Model nm = m;
    nm.chop.zeroCross = !nm.chop.zeroCross;
    rechopKeepPattern(nm, smp.get());
    commit(a, t, e, nm, i18n::N_("Zero-crossing cuts"));
  }
}

// ------------------------------------------------------------------ waveform
void drawWave(App& a, const PluginTarget& t, Ed& e, ImVec2 p0, ImVec2 p1, const LiveView& lv) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  skin::insetField(dl, p0, p1, P.well, theme::kRadiusLgBase);
  if (!e.hasModel) {
    textC(dl, a.fontRegular, theme::kFontCaption, ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f), P.textDim,
          i18n::tr("The chop appears here once the analysis is done"));
    return;
  }
  SamplePtr smp = sampleOf(e);
  const Model& m = e.m;
  const ImVec2 g0(p0.x + 8, p0.y + 18), g1(p1.x - 8, p1.y - 8);
  const float w = g1.x - g0.x;
  const double ra = static_cast<double>(m.regionStart), rb = static_cast<double>(std::max(m.regionEnd, m.regionStart + 1));
  auto X = [&](double f) { return g0.x + static_cast<float>((f - ra) / (rb - ra)) * w; };
  auto F = [&](float x) { return ra + (rb - ra) * static_cast<double>((x - g0.x) / w); };
  const float mid = (g0.y + g1.y) * 0.5f, half = (g1.y - g0.y) * 0.5f - 2;
  const int n = static_cast<int>(m.slices.size());
  // 0.7.8: the tool decides: Cut adds / removes cuts, Grid moves the grid (the Grid card too), Play
  // plays a region and opens its card
  const bool editCuts = toolCuts(e.tool);
  const bool editGrid = toolMovesGrid(e.tool) || e.card == CardGrid;
  // slice tints
  for (int k = 0; k < n; ++k) {
    const auto& s = m.slices[static_cast<size_t>(k)];
    const float x0 = X(static_cast<double>(s.start)), x1 = X(static_cast<double>(s.end));
    const bool sel = k == e.selSlice, playing = k == lv.slice;
    const float al = playing ? 0.26f : sel ? 0.18f : (k % 2 ? 0.05f : 0.09f);
    dl->AddRectFilled(ImVec2(x0, p0.y + 2), ImVec2(x1, p1.y - 2), regionColor(k, al));
    if (sel) dl->AddRectFilled(ImVec2(x0 + 1, p0.y + 2), ImVec2(x1 - 1, p0.y + 5), regionColor(k), 1);
  }
  // waveform coloured per slice
  int k = 0;
  for (int px = 0; px < static_cast<int>(w); ++px) {
    const double f0 = F(g0.x + px), f1 = F(g0.x + px + 1);
    while (k + 1 < n && m.slices[static_cast<size_t>(k + 1)].start <= f0) ++k;
    float mn, mx, rms;
    range(e, smp.get(), f0, f1, mn, mx, rms);
    const ImU32 col = n ? regionColor(k, 1.0f) : theme::withAlpha(P.text, 0.8f);
    const float x = g0.x + px + 0.5f;
    dl->AddLine(ImVec2(x, mid - std::max(0.5f, mx * half)), ImVec2(x, mid - std::min(-0.5f, mn * half)), theme::withAlpha(col, 0.45f), 1.0f);
    const float rh = std::max(0.5f, std::min(1.0f, rms * 1.41f) * half);
    dl->AddLine(ImVec2(x, mid - rh), ImVec2(x, mid + rh), col, 1.0f);
  }
  dl->AddLine(ImVec2(g0.x, mid), ImVec2(g1.x, mid), theme::withAlpha(P.paper, 0.10f), 1);
  // J-185: where the START flag sits (the start of the region the sequence starts on; beside the bar-1 flag when they meet)
  const int startRegion = sequenceStartRegion(m);
  const double bar1Frame = frameAt(m.grid, m.grid.bar1);
  const bool bar1Shown = bar1Frame >= ra && bar1Frame <= rb;
  constexpr float kFlagW = 18;
  float startX = -1e9f;
  if (startRegion >= 0 && startRegion < n) {
    startX = X(static_cast<double>(m.slices[static_cast<size_t>(startRegion)].start));
    if (bar1Shown && std::fabs(X(bar1Frame) - startX) < kFlagW) startX = X(bar1Frame) + kFlagW;
  }
  // beat grid + bar numbers
  const int bpb = std::max(1, m.grid.beatsPerBar);
  const double b0 = std::ceil(beatAt(m.grid, ra) - 1e-6), b1 = beatAt(m.grid, rb);
  const float beatPx = w * static_cast<float>(1.0 / std::max(1e-6, b1 - beatAt(m.grid, ra)));
  for (double b = b0; b <= b1 + 1e-6; b += 1) {
    const float x = std::round(X(frameAt(m.grid, b))) + 0.5f;
    const long long rel = static_cast<long long>(std::llround(b)) - m.grid.bar1;
    const bool bar = ((rel % bpb) + bpb) % bpb == 0;
    if (!bar && beatPx < 7) continue;
    dl->AddLine(ImVec2(x, bar ? p0.y + 2 : g0.y), ImVec2(x, p1.y - 2), bar ? theme::withAlpha(P.paper, 0.28f) : theme::withAlpha(P.paper, 0.09f), 1);
    if (bar && b < b1 - 1e-6) {
      char bb[24];
      std::snprintf(bb, sizeof bb, "%lld", (rel - ((rel % bpb) + bpb) % bpb) / bpb + 1);
      dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(std::fabs(x - startX) < 4 ? x + kFlagW + 3 : x + 3, p0.y + 3), P.textDim, bb);
    }
    if (beatPx >= 48)
      for (int q = 1; q < 4; ++q) {
        const float xs = X(frameAt(m.grid, b + q * 0.25));
        if (xs < g1.x) dl->AddLine(ImVec2(xs, g1.y - 5), ImVec2(xs, g1.y), theme::withAlpha(P.paper, 0.12f), 1);
      }
  }
  // the body: select / audition a slice, double-click adds a cut, Alt+drag a bar line stretches the grid
  ImGui::SetCursorScreenPos(ImVec2(g0.x, p0.y + 2));
  ImGui::SetNextItemAllowOverlap();
  ImGui::InvisibleButton("##sdetail", ImVec2(w, p1.y - p0.y - 4));
  const bool hv = ImGui::IsItemHovered();
  const ImVec2 mp = ImGui::GetIO().MousePos;
  const double fm = gl::clampSafe(F(mp.x), ra, rb);
  int under = 0;
  for (int q = 0; q < n; ++q)
    if (m.slices[static_cast<size_t>(q)].start <= fm) under = q;
  if (n > 0) wheelPitch(a, t, e, under);  // J-185: the wheel over a region steps its pitch
  if (ImGui::IsItemActivated()) {
    if (ImGui::GetIO().KeyAlt && editGrid) {
      // nearest bar line
      const double bf = beatAt(m.grid, fm);
      const double nearest = m.grid.bar1 + std::round((bf - m.grid.bar1) / bpb) * bpb;
      if (std::fabs(X(frameAt(m.grid, nearest)) - mp.x) < 8) e.dragBeat = static_cast<int>(nearest);
    } else {
      e.selSlice = under;
      auditionStart(a, t, e, under);
    }
  }
  if (ImGui::IsItemActive() && e.dragBeat >= 0) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    Model nm = e.m;
    gridStretchTo(nm.grid, e.dragBeat, fm);
    commit(a, t, e, nm, i18n::N_("Stretch the grid"), 0x5E17B0ull);
  }
  if (ImGui::IsItemDeactivated()) {
    if (e.dragBeat >= 0) {
      Model nm = e.m;
      rechopKeepPattern(nm, smp.get());
      commit(a, t, e, nm, i18n::N_("Stretch the grid"), 0x5E17B0ull);
    } else if (e.tool == ToolPlay && hv && n > 0 && !ImGui::IsMouseDragPastThreshold(0, 6)) {
      // 0.7.8: the Play tool's click opens the region's card under the region
      const auto& sl = m.slices[static_cast<size_t>(under)];
      e.selStep = -1;
      openCard(e, CardRegion, ImVec2(std::round((X(static_cast<double>(sl.start)) + X(static_cast<double>(sl.end))) * 0.5f), p1.y), true);
    }
    e.dragBeat = -1;
    auditionStop(a, t, e);
  }
  if (!editCuts && hv && n > 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    e.selSlice = under;
    openRegionMenu(e, under, -1);
  }
  if (editCuts && hv && ImGui::IsMouseDoubleClicked(0) && !ImGui::GetIO().KeyAlt) {
    Model nm = e.m;
    const int at = addCut(nm, snapFrame(nm, smp.get(), static_cast<int64_t>(fm), nm.chop.snap));
    if (at >= 0) {
      commit(a, t, e, nm, i18n::N_("Add a cut"));
      e.selSlice = at;
    }
  }
  if (hv && !ImGui::IsItemActive()) {
    const auto& s = m.slices.empty() ? Slice{} : m.slices[static_cast<size_t>(under)];
    char b[128];
    std::snprintf(b, sizeof b, "%s %s  \xC2\xB7  %.3f s", i18n::tr("Region"), regionName(under).c_str(), static_cast<double>(s.end - s.start) / m.srcRate);
    const char* how = editCuts ? i18n::tr("Click: play. Double-click: add a cut. Drag a cut to move it, right-click it to remove it.")
                      : editGrid ? i18n::tr("Click: play. Drag the bar-1 flag to move the grid, Alt+drag a bar line to stretch it.")
                                 : i18n::tr("Click a region to play it and open its card. Wheel: pitch. Drag a cut to resize. Right-click: more.");
    ui::Tooltip((std::string(b) + "\n" + how).c_str());
  }
  // bar 1 flag (drag moves the whole grid)
  {
    const double f1 = frameAt(m.grid, m.grid.bar1);
    if (f1 >= ra && f1 <= rb) {
      const float x = X(f1);
      dl->AddRectFilled(ImVec2(x, p0.y + 2), ImVec2(x + 16, p0.y + 15), accent(), 2);
      textC(dl, a.fontMonoBold ? a.fontMonoBold : a.fontBold, theme::kFontLabel, ImVec2(x + 8, p0.y + 8.5f), theme::contrastText(accent()), "1");
      dl->AddLine(ImVec2(x, p0.y + 2), ImVec2(x, p1.y - 2), accent(), 1.5f);
      ImGui::SetCursorScreenPos(ImVec2(x, p0.y + 2));
      if (editGrid) ImGui::InvisibleButton("##sbar1", ImVec2(16, 13));
      else ImGui::Dummy(ImVec2(16, 13));
      if (editGrid && ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        ui::Tooltip(i18n::tr("Bar 1: drag to move the whole grid onto the first downbeat"));
      }
      if (editGrid && ImGui::IsItemActive() && ImGui::IsMouseDragging(0, 1)) {
        Model nm = e.m;
        gridMoveDownbeat(nm.grid, fm);
        commit(a, t, e, nm, i18n::N_("Move bar 1"), 0x5E17B1ull);
      }
      if (editGrid && ImGui::IsItemDeactivated()) {
        Model nm = e.m;
        rechopKeepPattern(nm, smp.get());
        commit(a, t, e, nm, i18n::N_("Move bar 1"), 0x5E17B1ull);
      }
    }
  }
  // cut markers. J-185: every cut is a handle: hover shows it, a drag resizes both neighbours
  // (the chop's snap, Alt: none; one undo step). While editing cuts (drawer, Chop tab) right-click removes it.
  e.cutPts.clear();
  bool overCut = false;
  for (int q = 1; q < n; ++q) {
    const auto& s = m.slices[static_cast<size_t>(q)];
    const auto& sp = m.slices[static_cast<size_t>(q - 1)];
    const float x = std::round(X(static_cast<double>(s.start))) + 0.5f;
    // the hit zone stays a few pixels wide so a click on a region still plays it
    const float wl = x - X(static_cast<double>(sp.start)), wr = X(static_cast<double>(s.end)) - x;
    const float hw = editCuts ? 4.0f : std::min(4.0f, std::min(wl, wr) * 0.2f);
    if (hw < 2 && e.cutDrag != q) {
      dl->AddLine(ImVec2(x, g0.y), ImVec2(x, p1.y - 2), theme::withAlpha(P.paper, 0.35f), 1.0f);
      continue;
    }
    ImGui::PushID(q);
    ImGui::SetCursorScreenPos(ImVec2(x - std::max(2.0f, hw), g0.y - 6));
    ImGui::InvisibleButton("##scut", ImVec2(2 * std::max(2.0f, hw), p1.y - 2 - (g0.y - 6)));
    const bool h = ImGui::IsItemHovered(), ac = ImGui::IsItemActive();
    overCut |= h || ac;
    if (h || ac) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (h && !ac) {
      const std::string tip = regionName(q - 1) + " | " + regionName(q) + "\n" +
                              (editCuts ? i18n::tr("Drag to move the cut (Alt: no snap), right-click to remove it")
                                        : i18n::tr("Drag to resize both regions (Alt: no snap). Click a region to play it."));
      ui::Tooltip(tip.c_str());
    }
    if (ImGui::IsItemActivated()) cutDragBegin(e, q);
    if (ac && e.cutDrag == q && ImGui::IsMouseDragging(0, 1)) cutDragTo(a, t, e, q, fm);
    if (ImGui::IsItemDeactivated()) e.cutDrag = -1;
    if (h && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      if (editCuts) {
        Model nm = e.m;
        if (removeCut(nm, q)) {
          commit(a, t, e, nm, i18n::N_("Remove a cut"));
          e.selSlice = std::min(e.selSlice, static_cast<int>(nm.slices.size()) - 1);
        }
      } else {
        e.selSlice = fm < static_cast<double>(s.start) ? q - 1 : q;
        openRegionMenu(e, e.selSlice, -1);
      }
    }
    if (editCuts || h || ac) {
      const ImU32 col = h || ac ? P.paper : theme::withAlpha(P.paper, 0.65f);
      dl->AddLine(ImVec2(x, g0.y - 4), ImVec2(x, p1.y - 2), col, h || ac ? 2.0f : 1.0f);
      dl->AddTriangleFilled(ImVec2(x - 4.5f, g0.y - 6), ImVec2(x + 4.5f, g0.y - 6), ImVec2(x, g0.y), col);
      if (!editCuts) dl->AddTriangleFilled(ImVec2(x - 4.5f, p1.y - 2), ImVec2(x + 4.5f, p1.y - 2), ImVec2(x, p1.y - 8), col);
    } else {
      dl->AddLine(ImVec2(x, g0.y), ImVec2(x, p1.y - 2), theme::withAlpha(P.paper, 0.35f), 1.0f);
    }
    if (e.cutPts.size() < 8) e.cutPts.push_back(ImVec2(x, (g0.y + g1.y) * 0.5f));
    ImGui::PopID();
    if (q >= static_cast<int>(e.m.slices.size())) break;  // (a removed cut)
  }
  // slot letters on wide slices; J-185: the pitch readout above the letter (pitched regions,
  // and the region under the pointer or selected)
  const bool overWave = ImGui::IsMouseHoveringRect(p0, p1) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
  for (int q = 0; q < n && q < static_cast<int>(e.m.slices.size()); ++q) {
    const auto& s = e.m.slices[static_cast<size_t>(q)];
    const float x0 = X(static_cast<double>(s.start)), x1 = X(static_cast<double>(s.end));
    const std::string L = regionName(q);
    const float fs = x1 - x0 >= 30 ? 15.0f : 12.0f;
    if (x1 - x0 < (L.size() > 1 ? 24.0f : 16.0f)) continue;
    dl->AddText(a.fontBold, fs, ImVec2(x0 + 5, g1.y - fs - 3), regionColor(q), L.c_str());
    const bool pitched = std::fabs(s.pitch) >= 0.005f;
    if (pitched || (overWave && q == under && e.cutDrag < 0 && !overCut) || q == e.pitchDrag) {
      ImGui::PushID(0x5E185 + q);
      pitchChip(a, t, e, "##wpitch", ImVec2(std::round(x0 + 5), std::round(g1.y - fs - 3 - 17)), 15, x1 - x0 - 10, q, x1 - x0 >= 64);
      ImGui::PopID();
    }
  }
  // J-185: the START flag ("the sequence starts here"). Drag it onto another region and the sequence
  // starts there: the steps before move to the end, the loop keeps its length (one undo step).
  e.startFlag = ImVec2(-1, -1);
  if (startRegion >= 0 && startRegion < n) {
    const float fy0 = p0.y + 2, fy1 = p0.y + 15;
    ImGui::SetCursorScreenPos(ImVec2(startX, fy0));
    ImGui::InvisibleButton("##sstart", ImVec2(kFlagW, fy1 - fy0));
    const bool h = ImGui::IsItemHovered(), ac = ImGui::IsItemActive();
    if (ImGui::IsItemActivated()) e.startDrag = true;
    int target = startRegion;
    if (e.startDrag)
      for (int q = 0; q < n; ++q)
        if (static_cast<double>(m.slices[static_cast<size_t>(q)].start) <= fm) target = q;
    if (ImGui::IsItemDeactivated() && e.startDrag) {
      e.startDrag = false;
      if (target != startRegion) {
        const int step = firstStepOf(m, target);
        if (step > 0) startHereUi(a, t, e, step, true);
        else if (step < 0) a.notify(std::string(i18n::tr("Region")) + " " + regionName(target) + " " + i18n::tr("is not in the sequence"), true);
      }
    }
    if (h || ac) ImGui::SetMouseCursor(ac ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_Hand);
    if (h && !ac) {
      const std::string tip = std::string(i18n::tr("The sequence starts on region")) + " " + regionName(startRegion) + "\n" +
                              i18n::tr("Drag the flag onto another region to start there (the steps before move to the end). Right-click a region for more.");
      ui::Tooltip(tip.c_str());
    }
    auto flag = [&](float x, float alpha) {
      const ImVec2 q0(std::round(x), fy0), q1(std::round(x) + kFlagW, fy1);
      dl->AddRectFilled(q0, q1, theme::withAlpha(P.paper, alpha), 2);
      const float cx = (q0.x + q1.x) * 0.5f + 1, cy = (q0.y + q1.y) * 0.5f;
      dl->AddTriangleFilled(ImVec2(cx - 3.5f, cy - 4), ImVec2(cx - 3.5f, cy + 4), ImVec2(cx + 4, cy), theme::withAlpha(P.ink, alpha));
    };
    const float lineX = std::round(X(static_cast<double>(m.slices[static_cast<size_t>(startRegion)].start))) + 0.5f;
    if (std::fabs(lineX - startX) < 2) dl->AddLine(ImVec2(lineX, fy1), ImVec2(lineX, p1.y - 2), theme::withAlpha(P.paper, 0.75f), 1.5f);
    if (e.startDrag && ac) {
      const float tx = X(static_cast<double>(m.slices[static_cast<size_t>(target)].start));
      flag(startX, 0.35f);
      dl->AddLine(ImVec2(std::round(tx) + 0.5f, fy1), ImVec2(std::round(tx) + 0.5f, p1.y - 2), P.paper, 2.0f);
      flag(tx, 1.0f);
    } else {
      flag(startX, h ? 1.0f : 0.92f);
    }
    e.startFlag = ImVec2(startX + kFlagW * 0.5f, (fy0 + fy1) * 0.5f);
  }
  // playhead
  if (lv.srcFrame >= ra && lv.srcFrame <= rb) {
    const float x = X(lv.srcFrame);
    dl->AddLine(ImVec2(x, p0.y + 2), ImVec2(x, p1.y - 2), P.playhead, 2.0f);
  }
  // caption (0.7.8): what the sequence is, its Steps card and Reset order
  {
    const int ns = static_cast<int>(m.pattern.steps.size());
    const bool natural = isNaturalOrder(m);
    const double bars = cycleBeats(m) / bpb;
    char bb[24];
    std::snprintf(bb, sizeof bb, std::fabs(bars - std::round(bars)) < 1e-6 ? "%.0f" : "%.2f", bars);
    char b[200];
    std::snprintf(b, sizeof b, "%s %s  \xC2\xB7  %d %s  \xC2\xB7  %s %s", i18n::tr("SEQUENCE"), natural ? i18n::tr("IN ORDER") : i18n::tr("YOUR ORDER"), ns,
                  ns == 1 ? i18n::tr("STEP") : i18n::tr("STEPS"), bb, std::fabs(bars - 1) < 1e-9 ? i18n::tr("BAR") : i18n::tr("BARS"));
    const int sr = sequenceStartRegion(m);
    if (sr > 0) {
      const size_t l = std::strlen(b);
      std::snprintf(b + l, sizeof b - l, "  \xC2\xB7  %s %s", i18n::tr("STARTS AT"), regionName(sr).c_str());
    }
    const float tw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, b).x;
    const float bh = 15, stepsW = 52, resetW = natural ? 0.0f : 52.0f;
    float rx = p1.x - 4;
    rx -= stepsW;
    if (button("##wsteps", ImVec2(rx, p0.y + 2), ImVec2(stepsW, bh), i18n::N_("Steps"), e.card == CardSteps,
               i18n::N_("The step length, adding or removing steps and typing the steps")))
      toggleCard(e, CardSteps, ImVec2(rx + stepsW * 0.5f, p0.y + 2 + bh), true);
    noteBtn(e, "steps");
    if (!natural) {
      rx -= 4 + resetW;
      if (button("##wreset", ImVec2(rx, p0.y + 2), ImVec2(resetW, bh), i18n::N_("Reset"), false,
                 i18n::N_("Play every region once, in order (A B C D ...), each as long as its region"))) {
        Model nm = e.m;
        nm.preset.clear();
        naturalPattern(nm);
        commit(a, t, e, nm, i18n::N_("Reset the order"));
        e.selStep = -1;
      }
    }
    if (tw + 24 < rx - p0.x - 80) {
      dl->AddRectFilled(ImVec2(rx - 12 - tw, p0.y + 2), ImVec2(rx - 4, p0.y + 2 + bh), theme::withAlpha(P.well, 0.92f), theme::kRadiusSmBase);
      textR(dl, a.fontMono, theme::kFontLabel, ImVec2(rx - 8, p0.y + 3), P.textDim, b);
    }
  }
}

}  // namespace gl::packs::seltmann::sui
