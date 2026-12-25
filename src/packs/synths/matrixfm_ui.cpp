// Gridline — "synths" pack: Lattice editor (gl.matrixfm), 1080 × 688 design.
//
//   title band (wordmark, tagline; the engine model switch at its right) and the unit pages under it
//   (Main, Op 1-6, Filter 1-3, Effects);
//   left: the page's unit card (operator wave shaping and pitch, filter, the main voice settings, or the
//     effects) over the articulator card (target and part tabs, the multipoint curve or the harmonic /
//     shaper editor, the articulator's depth, LFO and envelope scales);
//   right: the 9 × 9 modulation matrix (frequency or ring layer) with the routing of the unit on the page,
//     the performance dock (Mod X / Y pad, volume, pitch, LFO level, smoothing, output scope);
//   bottom: the audition keyboard.
// Drawn data (curves, harmonics) edits go through setPluginState (one undo step per drag).
#include "app/GsfLive.h"
#include "../../app/A11yTree.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>
#include "../../app/DrawSmoothUi.h"
#include "../../core/KnobMagnet.h"
#include "../PacksUi.h"
#include "matrixfm.h"
#include "matrixfm_data.h"
#include "synths_dusk_ui.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::synths {

using i18n::tr;

namespace {

using namespace mfm;

constexpr float kW = 1080.0f, kH = 688.0f;
constexpr const char* kType = "gl.matrixfm";
constexpr int kTabs = 11;  // 0 main, 1..6 operators, 7..9 filters, 10 effects

struct UiState {
  bool pageSynced = false;  // B2: the header's page (pui::editorPage) took this tab once
  int tab = 1;
  int target = 1;  // articulator target (operators: kOpArts = harmonics; filters: kFltArts = shaper curve)
  int part = 0;    // 0 envelope, 1 LFO, 2.. mapping curves
  int layer = 0;   // matrix: 0 frequency, 1 ring
  int sel = -1;    // selected curve point
  int harmScroll = 0;
};
UiState& uiState(uint64_t key) {
  static std::map<uint64_t, UiState> m;
  auto it = m.find(key);
  if (it != m.end()) return it->second;
  UiState u;  // dev (screenshots): the page, target, part and layer shown first
  if (const char* e = std::getenv("GL_MATRIXFM_TAB")) u.tab = std::clamp(std::atoi(e), 0, kTabs - 1);
  if (const char* e = std::getenv("GL_MATRIXFM_TARGET")) u.target = std::clamp(std::atoi(e), 0, 8);
  if (const char* e = std::getenv("GL_MATRIXFM_PART")) u.part = std::clamp(std::atoi(e), 0, 1 + kMaps);
  if (const char* e = std::getenv("GL_MATRIXFM_LAYER")) u.layer = std::clamp(std::atoi(e), 0, 1);
  return m[key] = u;
}

int tabUnit(int tab) { return tab == 0 ? kUnits - 1 : tab <= kOps + kFilters ? tab - 1 : -1; }

uint64_t mkey(const PluginTarget& t, int what) { return (t.key() * 2654435761ull) ^ (0x5F3A0000ull + static_cast<uint64_t>(what)); }

void commit(App& a, const PluginTarget& t, const PluginState& st, const PatchData& d, const char* label, int what) {
  PluginState ns = st;
  ns.data = serializePatch(d);
  if (!(ns == st)) setPluginState(a, t, ns, label, mkey(t, what));
}

float pv(const PluginState& st, int k) {
  audit::stateRead(k);
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? st.params[static_cast<size_t>(k)] : 0.0f;
}
bool on(const PluginState& st, int k) { return pv(st, k) >= 0.5f; }

struct Cols {
  ImU32 op, flt, fx, ring, lfo;
};
Cols cols(const dusk::Canvas& cv) {
  return {cv.c.hot, theme::litRole(theme::role::kGraph), cv.c.led, theme::litRole(theme::role::kMute), theme::litRole(theme::role::kStamp)};
}
ImU32 unitCol(const Cols& k, int unit) { return unit < kOps ? k.op : unit < kOps + kFilters ? k.flt : k.op; }

std::string unitLabel(int u) {
  char b[16];
  if (u < kOps) std::snprintf(b, sizeof b, "Op %d", u + 1);
  else if (u < kOps + kFilters) std::snprintf(b, sizeof b, tr("Filter %d"), u - kOps + 1);
  else std::snprintf(b, sizeof b, "%s", tr("Main"));
  return b;
}

// The least width of a view button for its word in the language shown.
float buttonNeed(const dusk::Canvas& cv, const char* label) {
  return std::ceil(dusk::textWAt(nullptr, cv.font(9.6f), tr(label)) / std::max(0.01f, cv.d(1.0f))) + 14.0f;
}

// A small view button (not a parameter): returns true when clicked.
bool viewButton(App& a, const dusk::Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, const char* hint,
                bool lit = false) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool hit = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  if (a11ytree::collecting()) {  // K-475 A8c: named as it reads; an arrow by what it does (its hint)
    const bool arrow = label[0] && !label[1] && (label[0] == '<' || label[0] == '>');
    a11ytree::node(a11y::Role::Button, tr(arrow ? hint : label));
    if (lit) a11ytree::states(a11y::state::Pressed);
  }
  const bool hov = ImGui::IsItemHovered();
  dusk::segFace(cv, p0, p1, lit, hov, tr(label), 9.6f);
  if (hov) a.setHint(tr(hint));
  return hit;
}

// A matrix cell: a ring knob without a caption (drag, double-click reset, right-click parameter menu, one undo
// step per drag; the hint names the cell and its value).
void cellKnob(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float cx, float cy, float diam, ImU32 col, bool rowSel) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return;
  double val = *cur;
  const double shown = pui::shownValue(a, pid, val);
  ImGui::PushID(param);
  const float r = cv.d(diam * 0.5f);
  const ImVec2 c = cv.p(cx, cy);
  ImGui::SetCursorScreenPos(ImVec2(c.x - r, c.y - r));
  ImGui::InvisibleButton("##cell", ImVec2(r * 2.0f, r * 2.0f));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  audit::nextKind(align::kKnob);
  const bool changed = pui::dragParamItem(a, pid, *desc, val, 150.0f, false);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp((disp - desc->min) / std::max(1e-9, desc->max - desc->min), 0.0, 1.0));
  constexpr float kPi = 3.14159265f;
  const float a0 = kPi * 0.75f, a1 = kPi * 2.25f, mid = (a0 + a1) * 0.5f, an = a0 + norm * (a1 - a0);
  const float th = cv.d(2.2f), rr = r - th * 0.5f;
  const bool zero = std::fabs(disp) < 1e-6;
  cv.dl->AddCircleFilled(c, r - th, zero ? (rowSel ? cv.c.raisedTop : cv.c.knobCapBot) : theme::withAlpha(col, cv.c.dark ? 0.20f : 0.16f), 20);
  cv.dl->PathArcTo(c, rr, a0, a1, 22);
  cv.dl->PathStroke(cv.c.knobRail, 0, th);
  if (!zero) {
    cv.dl->PathArcTo(c, rr, std::min(mid, an), std::max(mid, an), 22);
    cv.dl->PathStroke(col, 0, th);
  }
  cv.dl->AddLine(ImVec2(c.x + std::cos(an) * rr * 0.25f, c.y + std::sin(an) * rr * 0.25f), ImVec2(c.x + std::cos(an) * rr * 0.8f, c.y + std::sin(an) * rr * 0.8f),
                 zero ? cv.c.textDim : cv.c.textHi, cv.d(1.4f));
  if (hov || act) {
    cv.dl->AddCircle(c, r, col, 20, 1.0f);
    a.setHint(std::string(i18n::trParam(desc->name)) + ": " + desc->format(disp));
  }
  ImGui::PopID();
}

// ------------------------------------------------------------ curve editor
// Edits `c` in place; returns true when it changed. timeAxis: envelopes (seconds); else 0..1 (LFO cycle,
// mapping, shaper transfer). neutralY < 0: a shaper (an empty curve is the straight transfer line).
bool curveEditor(App& a, const dusk::Canvas& cv, const char* id, float x, float y, float w, float h, Curve& c, bool timeAxis, bool env,
                 double neutralY, int& sel, ImU32 col) {
  auto [w0, w1] = dusk::well(cv, x, y, w, h);
  ImDrawList* dl = cv.dl;
  const ImVec2 p0(w0.x + cv.d(8.0f), w0.y + cv.d(8.0f)), p1(w1.x - cv.d(8.0f), w1.y - cv.d(14.0f));
  const float W = p1.x - p0.x, H = p1.y - p0.y;
  for (int i = 1; i < 4; ++i) dusk::dashedLine(dl, ImVec2(p0.x, p0.y + H * i / 4.0f), ImVec2(p1.x, p0.y + H * i / 4.0f), cv.c.gridSub, cv.d(2.0f), cv.d(3.5f));
  const bool empty = c.pts.empty();
  const double len = empty ? 1.0 : curveLength(c);
  // K-538: fitted to the curve, but frozen while a point is dragged (fitted every frame, the end point ran away
  // from the pointer as the axis stretched under it); it fits again on release.
  static std::map<ImGuiID, double> frozenView;
  const ImGuiID vid = ImGui::GetID(id);
  const auto fz = frozenView.find(vid);
  const double view = fz != frozenView.end() ? fz->second : timeAxis ? std::max(0.05, len * 1.15) : std::max(1.0, len);
  auto sx = [&](double xv) { return p0.x + static_cast<float>(xv / view) * W; };
  auto sy = [&](double yv) { return p1.y - static_cast<float>(std::clamp(yv, 0.0, 1.0)) * H; };
  {  // time / position ticks along the bottom
    const double step = timeAxis ? (view > 4 ? 1.0 : view > 0.8 ? 0.2 : view > 0.2 ? 0.05 : 0.01) : 0.25;
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    float lastX = -1e9f;
    for (double tt = 0; tt <= view + 1e-9; tt += step) {
      const float xx = sx(tt);
      dl->AddLine(ImVec2(xx, p0.y), ImVec2(xx, p1.y), cv.c.gridSub, 1.0f);
      char b[16];
      if (timeAxis) std::snprintf(b, sizeof b, step < 0.1 ? "%.2fs" : "%.1fs", tt);
      else std::snprintf(b, sizeof b, "%.2f", tt);
      const float tw = ui::TextSizeExact(b).x;
      if (xx - lastX > tw + cv.d(8.0f) && xx + tw < w1.x) {
        dl->AddText(ImVec2(xx + cv.d(2.0f), p1.y + cv.d(2.0f)), cv.c.textDim, b);
        lastX = xx + tw;
      }
    }
    ImGui::PopFont();
  }
  if (neutralY >= 0) dl->AddLine(ImVec2(p0.x, sy(neutralY)), ImVec2(p1.x, sy(neutralY)), cv.c.gridLine, 1.0f);
  bool changed = false;
  // K-538: the button reaches the points' grab margin past the plot's edges (a point at 0 or at the top sits on an
  // edge, and only its inner half could be grabbed)
  const float grab = cv.d(6.0f);
  ImGui::SetCursorScreenPos(ImVec2(p0.x - grab, p0.y - grab));
  ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, W + 2.0f * grab), std::max(1.0f, H + 2.0f * grab)));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, tr("Curve"), i18n::plural(static_cast<long>(c.pts.size()), "%d point", "%d points"));  // K-475 A8c: pointer edits
  const bool hov = ImGui::IsItemHovered();
  if (ImGui::IsItemActivated()) frozenView[vid] = view;
  const bool dragging = ImGui::IsItemActive();
  if (!dragging) frozenView.erase(vid);
  const ImVec2 m = ImGui::GetIO().MousePos;
  std::vector<double> ax(c.pts.size(), 0.0);
  for (size_t i = 1; i < c.pts.size(); ++i) ax[i] = ax[i - 1] + c.pts[i].dt;
  int hot = -1;
  for (size_t i = 0; i < c.pts.size(); ++i)
    if (std::fabs(m.x - sx(ax[i])) < grab && std::fabs(m.y - sy(c.pts[i].y)) < grab) hot = static_cast<int>(i);
  if (empty && hov && ImGui::IsMouseClicked(0)) {
    if (neutralY < 0) c.pts = {{0, 0, 0}, {1, 1, 0}};
    else c.pts = {{0, static_cast<float>(neutralY), 0}, {1, static_cast<float>(neutralY), 0}};
    changed = true;
  }
  if (!empty) {
    if (hov && ImGui::IsMouseClicked(0)) sel = hot;
    if (hov && ImGui::IsMouseDoubleClicked(0) && hot < 0) {
      const double xv = gl::clampSafe((m.x - p0.x) / W * view, 0.0, view);
      const float yv = static_cast<float>(std::clamp((p1.y - m.y) / H, 0.0f, 1.0f));
      size_t i = 1;
      while (i < ax.size() && ax[i] < xv) ++i;
      Pt np{static_cast<float>(xv - ax[i - 1]), yv, 0};
      if (i < c.pts.size()) c.pts[i].dt = static_cast<float>(std::max(0.0, ax[i] - xv));
      c.pts.insert(c.pts.begin() + static_cast<long>(i), np);
      const int ii = static_cast<int>(i);
      if (c.sustain >= ii) ++c.sustain;
      if (c.loopStart >= ii) ++c.loopStart;
      if (c.loopEnd >= ii) ++c.loopEnd;
      if (c.decay >= ii) ++c.decay;
      sel = ii;
      changed = true;
    } else if (hov && ImGui::IsMouseClicked(1) && hot > 0 && c.pts.size() > 2) {
      const size_t i = static_cast<size_t>(hot);
      if (i + 1 < c.pts.size()) c.pts[i + 1].dt += c.pts[i].dt;
      c.pts.erase(c.pts.begin() + static_cast<long>(i));
      if (c.sustain == hot) c.sustain = -1;
      else if (c.sustain > hot) --c.sustain;
      if (c.loopStart >= hot) c.loopStart = c.loopStart == hot ? -1 : c.loopStart - 1;
      c.loopEnd = c.loopStart >= 0 ? c.sustain : -1;
      if (c.decay >= hot) c.decay = c.decay == hot ? -1 : c.decay - 1;
      sel = -1;
      changed = true;
    } else if (env && hov && hot > 0 && ImGui::IsMouseClicked(0) && ImGui::GetIO().KeyCtrl) {
      c.sustain = c.sustain == hot ? -1 : hot;
      if (c.loopStart >= c.sustain) c.loopStart = -1;
      c.loopEnd = c.loopStart >= 0 ? c.sustain : -1;
      changed = true;
    } else if (env && hov && hot > 0 && ImGui::IsMouseClicked(0) && ImGui::GetIO().KeyAlt) {
      c.decay = c.decay == hot ? -1 : hot;
      changed = true;
    } else if (env && hov && hot >= 0 && ImGui::IsMouseClicked(0) && ImGui::GetIO().KeyShift && c.sustain > hot) {
      c.loopStart = c.loopStart == hot ? -1 : hot;
      c.loopEnd = c.loopStart >= 0 ? c.sustain : -1;
      changed = true;
    } else if (ImGui::IsItemActive() && sel >= 0 && sel < static_cast<int>(c.pts.size()) && ImGui::IsMouseDragging(0, 1.0f)) {
      const size_t i = static_cast<size_t>(sel);
      Pt& p = c.pts[i];
      const float yv = std::clamp((p1.y - m.y) / H, 0.0f, 1.0f);
      if (p.y != yv) p.y = yv, changed = true;
      if (i > 0) {
        double xv = gl::clampSafe((m.x - p0.x) / W * view, ax[i - 1], i + 1 < ax.size() ? ax[i + 1] : std::max(ax[i - 1], view));
        if (!timeAxis) xv = std::min(xv, 1.0);
        const float ndt = static_cast<float>(xv - ax[i - 1]);
        if (ndt != p.dt) {
          if (i + 1 < c.pts.size()) c.pts[i + 1].dt = static_cast<float>(std::max(0.0, ax[i + 1] - xv));
          p.dt = ndt;
          changed = true;
        }
      }
    }
    if (hov && hot < 0 && ImGui::GetIO().MouseWheel != 0)
      for (size_t i = 1; i < c.pts.size(); ++i)
        if (m.x >= sx(ax[i - 1]) && m.x < sx(ax[i])) {
          c.pts[i].tension = std::clamp(c.pts[i].tension + ImGui::GetIO().MouseWheel * 0.1f, -1.f, 1.f);
          changed = true;
          break;
        }
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  if (hov)
    a.setHint(env ? tr("Double-click adds a point, right-click deletes one; Ctrl+click: sustain point, Shift+click: loop start, Alt+click: decay "
                       "point; wheel over a segment: tension")
                  : tr("Double-click adds a point, right-click deletes one; drag to move; wheel over a segment: tension"));
  ax.assign(c.pts.size(), 0.0);
  for (size_t i = 1; i < c.pts.size(); ++i) ax[i] = ax[i - 1] + c.pts[i].dt;
  if (c.pts.empty()) {
    if (neutralY < 0) dl->AddLine(ImVec2(p0.x, p1.y), ImVec2(p1.x, p0.y), theme::withAlpha(col, 0.55f), cv.d(1.6f));
    else dl->AddLine(ImVec2(p0.x, sy(neutralY)), ImVec2(p1.x, sy(neutralY)), theme::withAlpha(col, 0.55f), cv.d(1.6f));
    duskx::tag(cv, (p0.x - cv.o.x) / cv.s + 4.0f, (p0.y - cv.o.y) / cv.s + 2.0f, tr("neutral: click to start a curve"), cv.c.textDim);
    return changed;
  }
  if (env && c.loopStart >= 0 && c.sustain > c.loopStart)
    dl->AddRectFilled(ImVec2(sx(ax[static_cast<size_t>(c.loopStart)]), p0.y), ImVec2(sx(ax[static_cast<size_t>(c.sustain)]), p1.y),
                      theme::withAlpha(col, 0.10f));
  std::vector<ImVec2> line;
  const int steps = 240;
  const double total = ax.back();
  for (int i = 0; i <= steps; ++i) {
    const double xv = (timeAxis ? view : std::max(total, 1e-9)) * i / steps;
    if (xv > total + 1e-9 && i > 0) {
      line.push_back(ImVec2(sx(xv), sy(c.pts.back().y)));
      continue;
    }
    line.push_back(ImVec2(sx(xv), sy(curveAt(c, xv))));
  }
  dusk::fillUnder(dl, line.data(), static_cast<int>(line.size()), p1.y, col, 0.22f, 0.02f, p0.y);
  dusk::glowPoly(dl, line.data(), static_cast<int>(line.size()), col, cv.d(1.6f), cv.c.dark);
  ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
  for (size_t i = 0; i < c.pts.size(); ++i) {
    const ImVec2 q(sx(ax[i]), sy(c.pts[i].y));
    const bool s = static_cast<int>(i) == sel, hv = static_cast<int>(i) == hot;
    if (env && static_cast<int>(i) == c.sustain) {
      dusk::dashedLine(dl, ImVec2(q.x, p0.y), ImVec2(q.x, p1.y), theme::withAlpha(col, 0.6f), cv.d(2.5f), cv.d(2.5f));
      dl->AddText(ImVec2(q.x + cv.d(3.0f), p0.y), col, "S");
    }
    if (env && static_cast<int>(i) == c.loopStart) dl->AddText(ImVec2(q.x + cv.d(3.0f), p0.y), col, "L");
    if (env && static_cast<int>(i) == c.decay) dl->AddText(ImVec2(q.x + cv.d(3.0f), p0.y + cv.d(11.0f)), col, "D");
    dl->AddCircleFilled(q, cv.d(s || hv ? 4.6f : 3.4f), s ? cv.c.textHi : col, 14);
    dl->AddCircle(q, cv.d(s || hv ? 4.6f : 3.4f), cv.c.wellBg, 14, 1.0f);
  }
  ImGui::PopFont();
  {  // K-538 (--dev-input "sdlpt / pts / ptat mfm.<id>"): the points where they are drawn, x in the shown axis
    pui::DevPoints dp;
    dp.x0 = p0.x, dp.y0 = p0.y, dp.x1 = p1.x, dp.y1 = p1.y, dp.span = view, dp.drag = dragging ? sel : -1, dp.hot = hot;
    for (size_t i = 0; i < c.pts.size(); ++i) {
      dp.pts.push_back({ax[i], static_cast<double>(c.pts[i].y), static_cast<double>(c.pts[i].tension)});
      dp.at.emplace_back(sx(ax[i]), sy(c.pts[i].y));
    }
    std::string nm = id;
    nm.erase(0, nm.find_first_not_of('#'));
    pui::devPointsSet("mfm." + nm, dp);
  }
  if (hov && hot >= 0) {
    char b[64];
    std::snprintf(b, sizeof b, timeAxis ? "%.3f s  %.2f" : "%.2f  %.2f", ax[static_cast<size_t>(hot)], static_cast<double>(c.pts[static_cast<size_t>(hot)].y));
    a.setHint(b);
  }
  return changed;
}

// ------------------------------------------------------------ harmonics
// The operator's 256 harmonic levels (top) and phases (bottom), 64 at a time; strokes fill every harmonic
// they pass (levels smoothed, Alt raw); Ctrl or the right button resets the harmonic under the pointer.
bool harmonicEditor(App& a, const dusk::Canvas& cv, float x, float y, float w, float h, PatchData& d, int opk, int& scroll, ImU32 colL,
                    ImU32 colP) {
  bool changed = false;
  constexpr int shown = 64;
  scroll = gl::clampSafe(scroll, 0, kHarmonics - shown);
  auto& lv = d.level[static_cast<size_t>(opk)];
  auto& ph = d.phase[static_cast<size_t>(opk)];
  const float hl = (h - 30.0f) * 0.64f, hp = h - 30.0f - hl - 6.0f;
  for (int band = 0; band < 2; ++band) {
    const float by = band == 0 ? y : y + hl + 6.0f, bh = band == 0 ? hl : hp;
    auto [b0, b1] = dusk::well(cv, x, by, w, bh);
    const ImVec2 a0(b0.x + cv.d(geo::kInset), b0.y + cv.d(geo::barTop())), a1(b1.x - cv.d(geo::kInset), b1.y - cv.d(geo::kInset));
    const float cw = (a1.x - a0.x) / shown;
    ImGui::SetCursorScreenPos(a0);
    ImGui::InvisibleButton(band == 0 ? "##hlv" : "##hph", ImVec2(a1.x - a0.x, a1.y - a0.y));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, band == 0 ? i18n::tr("Harmonic levels") : i18n::tr("Harmonic phases"));  // K-475
    const bool reset = ImGui::GetIO().KeyCtrl || ImGui::IsMouseDown(1);
    const ImVec2 m = ImGui::GetIO().MousePos;
    float* row = band == 0 ? &lv[static_cast<size_t>(scroll)] : &ph[static_cast<size_t>(scroll)];
    drawui::Spec spec;
    spec.surface = "lattice";
    spec.p0 = a0;
    spec.p1 = a1;
    spec.raw = band == 1;
    if (const std::vector<float>* res = drawui::stroke(a, ImGui::GetItemID(), ImGui::IsItemActive() && !reset, (m.x - a0.x) / (a1.x - a0.x),
                                                       std::clamp((a1.y - m.y) / (a1.y - a0.y), 0.0f, 1.0f), row, shown, spec)) {
      for (int i = 0; i < shown; ++i)
        if (row[i] != (*res)[static_cast<size_t>(i)]) row[i] = (*res)[static_cast<size_t>(i)], changed = true;
    }
    if (ImGui::IsItemActive() && reset) {
      const int hi = scroll + gl::clampSafe(static_cast<int>((m.x - a0.x) / cw), 0, shown - 1);
      const float v = band == 0 ? (hi == 0 ? 1.f : 0.f) : 0.f;
      float& dst = band == 0 ? lv[static_cast<size_t>(hi)] : ph[static_cast<size_t>(hi)];
      if (dst != v) dst = v, changed = true;
    }
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    if (ImGui::IsItemHovered()) {
      const int hi = scroll + gl::clampSafe(static_cast<int>((m.x - a0.x) / cw), 0, shown - 1);
      char b[96];
      std::snprintf(b, sizeof b, band == 0 ? tr("Harmonic %d level %.2f (draw; Ctrl or right button: reset)") : tr("Harmonic %d phase %.2f (draw; Ctrl or right button: reset)"),  // count-ok: the harmonic's number
                    hi + 1, static_cast<double>(band == 0 ? lv[static_cast<size_t>(hi)] : ph[static_cast<size_t>(hi)]));
      a.setHint(b);
    }
    const ImU32 c = band == 0 ? colL : colP;
    for (int i = 0; i < shown; ++i) {
      const int hi = scroll + i;
      const float v = band == 0 ? lv[static_cast<size_t>(hi)] : ph[static_cast<size_t>(hi)];
      const float bx = a0.x + i * cw;
      if (v > 0) cv.dl->AddRectFilled(ImVec2(bx + 1, a1.y - v * (a1.y - a0.y)), ImVec2(bx + cw - 1, a1.y), hi % 2 == 0 ? c : theme::withAlpha(c, 0.75f));
    }
    duskx::tag(cv, x + 8.0f, by + geo::kCaptionTop, band == 0 ? tr("levels") : tr("phases"), cv.c.textDim);
    if (band == 0) drawui::chip(a, "lattice", a0, a1);
  }
  const float ry = y + h - 24.0f;
  char b[48];
  std::snprintf(b, sizeof b, tr("harmonics %d to %d of %d"), scroll + 1, scroll + shown, kHarmonics);
  duskx::tag(cv, x + 4.0f, ry + 6.0f, b, cv.c.textDim);
  if (viewButton(a, cv, "##hsine", x + w - 188.0f, ry, 84.0f, 22.0f, "Pure sine", "Clear every harmonic but the first")) {
    lv.fill(0.f), ph.fill(0.f), lv[0] = 1.f;
    changed = true;
  }
  if (viewButton(a, cv, "##hl", x + w - 96.0f, ry, 44.0f, 22.0f, "<", "Show lower harmonics")) scroll -= 32;
  if (viewButton(a, cv, "##hr", x + w - 44.0f, ry, 44.0f, 22.0f, ">", "Show higher harmonics")) scroll += 32;
  scroll = gl::clampSafe(scroll, 0, kHarmonics - shown);
  return changed;
}

// One cycle of an operator as the engine shapes it (skew, tension, harmonic table, shape blend, sine shaper,
// half / absolute), first 48 harmonics.
void opScope(const dusk::Canvas& cv, const PluginState& st, const PatchData& d, int opk, ImVec2 a0, ImVec2 a1, ImU32 col) {
  const auto& lv = d.level[static_cast<size_t>(opk)];
  const auto& ph = d.phase[static_cast<size_t>(opk)];
  auto P = [&](int k) { return pv(st, op(opk, k)); };
  const float shape = P(OpShape), tension = P(OpTension), skew = P(OpSkew), sine = P(OpSine);
  const bool half = P(OpHalf) >= 0.5f, absv = P(OpAbs) >= 0.5f;
  constexpr int N = 128;
  ImVec2 pts[N];
  float v[N], peak = 1e-6f;
  for (int i = 0; i < N; ++i) {
    double p = i / static_cast<double>(N - 1);
    if (skew > 0) {
      const double m = 0.5 + 0.48 * skew;
      p = p < m ? 0.5 * p / m : 0.5 + 0.5 * (p - m) / (1 - m);
    }
    if (tension != 0) p = std::pow(p, std::exp2(tension * 2.0));
    double s = 0;
    for (int hh = 0; hh < 48; ++hh)
      if (lv[static_cast<size_t>(hh)] != 0) s += lv[static_cast<size_t>(hh)] * std::sin(6.283185307 * ((hh + 1) * p + ph[static_cast<size_t>(hh)]));
    const double saw = 2 * p - 1, sq = p < 0.5 ? 1 : -1;
    const double s1 = std::min(1.0f, shape), s2 = std::max(0.0f, shape - 1);
    s = s + (saw - s) * s1;
    s = s + (sq - s) * s2;
    if (sine > 0) s = s + (std::sin(s * 3.14159265358979 * 0.5 * (1.0 + 3.0 * sine)) - s) * sine;
    if (half && p >= 0.5) s = 0;
    if (absv) s = std::fabs(s) * 2.0 - 1.0;
    v[i] = static_cast<float>(s);
    peak = std::max(peak, std::fabs(v[i]));
  }
  const float wh = (a1.y - a0.y) / cv.d(1.0f);  // well height, design px
  const float cy = a0.y + cv.d(geo::scopeCentre(wh)), amp = cv.d(geo::scopeHalf(wh)), x0 = a0.x + cv.d(6.0f), x1 = a1.x - cv.d(6.0f);
  dusk::dashedLine(cv.dl, ImVec2(x0, cy), ImVec2(x1, cy), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  for (int i = 0; i < N; ++i)
    pts[i] = ImVec2(x0 + (x1 - x0) * i / static_cast<float>(N - 1), cy - v[i] / std::max(1.0f, peak) * amp);
  dusk::fillUnder(cv.dl, pts, N, cy, col, 0.18f, 0.0f, a0.y);
  dusk::glowPoly(cv.dl, pts, N, col, cv.d(geo::kScopeStroke), cv.c.dark);
}

std::string fmtX(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%.2fx", v);
  return b;
}
std::string fmtPct(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
  return b;
}
std::string fmtSPct(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%+d%%", static_cast<int>(std::lround(v * 100.0)));
  return b;
}

// ------------------------------------------------------------ unit cards
void opCard(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, const PatchData& d, int o, const Cols& K) {
  const float x = 12, y = 78, w = 640;
  dusk::card(cv, x, y, w, 150);
  dusk::cardStripe(cv, x, y, w, K.op);
  char title[24];
  std::snprintf(title, sizeof title, "Op %d", o + 1);
  dusk::cardTitle(cv, x + 10, y + 9, title, true, false);
  dusk::caption(cv, x + 120, y + 11, w - 130, "", tr("wave shaping and pitch"));
  {
    auto [s0, s1] = dusk::well(cv, x + 10, y + 32, 108, 80);
    opScope(cv, st, d, o, s0, s1, K.op);
    duskx::tag(cv, x + 16, y + 32 + geo::kCaptionTop, tr("one cycle"), cv.c.textDim);
  }
  static const int shp[6] = {OpShape, OpTension, OpSkew, OpSine, OpFilter, OpNoise};
  static const char* shn[6] = {"Shape", "Tension", "Skew", "Sine", "Pre-filter", "Noise"};
  for (int i = 0; i < 6; ++i)
    duskx::knobCompact(a, t, cv, op(o, shp[i]), x + 147 + 51.0f * static_cast<float>(i), y + 34, 26, tr(shn[i]), 50, K.op, false, false,
                       shp[i] == OpTension ? std::function<std::string(double)>(fmtSPct) : std::function<std::string(double)>(fmtPct));
  // K-545: the two fields share 198 px by what their names need beside the longest values ("32.0000x", "-5000.0 Hz")
  const float px = std::max(0.01f, cv.d(1.0f));
  const auto fieldW = [&](const char* name, const char* longest) {
    return (dusk::textWAt(nullptr, cv.font(9.6f), tr(name)) + dusk::textWAt(app().fontMono, cv.font(9.6f), longest)) / px + 12.0f;
  };
  const float n0 = fieldW("Ratio", "32.0000x"), n1 = fieldW("Offset", "-5000.0 Hz"), slack = (192.0f - n0 - n1) * 0.5f;
  const float f0 = x + 432, w0 = std::round(n0 + slack), f1 = f0 + w0 + 6.0f, w1 = x + 630 - f1;
  duskx::valueBarCompact(a, t, cv, op(o, OpRatio), f0, y + 34, w0, 22, tr("Ratio"), K.op, 9.6f, [](double v) {
    char b[24];
    std::snprintf(b, sizeof b, "%.4fx", v);
    return std::string(b);
  });
  duskx::valueBarCompact(a, t, cv, op(o, OpFreq), f1, y + 34, w1, 22, tr("Offset"), K.op, 9.6f, [](double v) {
    char b[24];
    std::snprintf(b, sizeof b, std::fabs(v) < 999.95 ? "%+.1f Hz" : "%+.0f Hz", v);  // K-539: "+5000.0 Hz" ran into the name
    return std::string(b);
  });
  duskx::knobCompact(a, t, cv, op(o, OpPhase), x + 465, y + 62, 24, tr("Phase"), 64, K.op, false, false, fmtPct);
  duskx::knobCompact(a, t, cv, op(o, OpPitchRange), x + 531, y + 62, 24, tr("Pitch env"), 64, K.op, false, false, [](double v) {
    char b[24];
    std::snprintf(b, sizeof b, "%d st", static_cast<int>(std::lround(v)));
    return std::string(b);
  });
  duskx::knobCompact(a, t, cv, op(o, OpVol), x + 597, y + 62, 24, tr("Volume"), 64, K.op, true, false, fmtSPct);
  static const int tg[8] = {OpHalf, OpEven, OpAbs, OpPluck, OpCenter, OpGlobal, OpBandLimit, OpDeclick};
  static const char* tn[8] = {"Half wave", "Even off", "Absolute", "Plucked", "No DC", "Free phase", "Band limit", "Declick"};
  // K-542: eight short independent switches as worded switch faces (their names were cut beside pairs), a group gap apart
  for (int i = 0; i < 8; ++i) duskx::toggleTone(a, t, cv, op(o, tg[i]), x + 10 + 78.0f * static_cast<float>(i), y + 120, 70, 22, tr(tn[i]), false, K.op, 9.4f);
}

void filterCard(App& a, const PluginTarget& t, const dusk::Canvas& cv, int j, const Cols& K) {
  const float x = 12, y = 78, w = 640;
  dusk::card(cv, x, y, w, 150);
  dusk::cardStripe(cv, x, y, w, K.flt);
  char title[24];
  std::snprintf(title, sizeof title, tr("Filter %d"), j + 1);
  dusk::cardTitle(cv, x + 10, y + 9, title, true, false);
  dusk::caption(cv, x + 120, y + 11, w - 130, "", j < kFilters - 1 ? tr("filter, then shaper; feeds the next filter") : tr("filter, then shaper"));
  static const char* modes[kFltModes] = {"Off", "x1", "x2", "x3", "Alt x2", "Alt x3"};
  duskx::segSwitchTone(a, t, cv, flt(j, FlMode), x + 10, y + 32, 270, 22, modes, kFltModes, K.flt, 9.6f);
  duskx::comboFieldCompact(a, t, cv, flt(j, FlType), x + 288, y + 32, 118, 22, tr("Type"), K.flt, 9.6f, nullptr, true);
  duskx::toggleTone(a, t, cv, flt(j, FlHq), x + 414, y + 32, 104, 22, tr("Oversample"), true, K.flt, 9.4f);  // K-544: a group gap apart
  duskx::toggleTone(a, t, cv, flt(j, FlFlat), x + 526, y + 32, 104, 22, tr("Alt resonance"), true, K.flt, 9.4f);
  static const int kp[7] = {FlCut, FlRes, FlEnv, FlLow, FlBand, FlHigh, FlNext};
  static const char* kn[7] = {"Cutoff", "Resonance", "Art amount", C_("filter level", "Low"), C_("filter level", "Band"), C_("filter level", "High"), "To next"};
  for (int i = 0; i < 7; ++i) {
    const bool last = kp[i] == FlNext && j == kFilters - 1;
    duskx::knobCompact(a, t, cv, flt(j, kp[i]), x + 36 + 58.0f * static_cast<float>(i), y + 66, 26, tr(kn[i]), 56, K.flt, i == 0, last,
                       kp[i] == FlEnv ? std::function<std::string(double)>(fmtX)
                                      : kp[i] == FlNext ? std::function<std::string(double)>(fmtSPct) : std::function<std::string(double)>(fmtPct));
  }
  dusk::subCard(cv, x + 424, y + 62, 206, 80, K.flt);
  duskx::toggleTone(a, t, cv, flt(j, FlWsOn), x + 432, y + 70, 92, 22, tr("Shaper"), true, K.flt, 9.4f);  // K-544: a group gap apart
  duskx::toggleTone(a, t, cv, flt(j, FlWsBipolar), x + 532, y + 70, 90, 22, tr("Bipolar"), true, K.flt, 9.4f);
  const bool ws = pui::paramValue(a, t, flt(j, FlWsOn)) >= 0.5;
  duskx::knobCompact(a, t, cv, flt(j, FlWsAmp), x + 478, y + 98, 20, tr("Pre-amp"), 80, K.flt, false, !ws, fmtPct);
  duskx::knobCompact(a, t, cv, flt(j, FlWsMix), x + 576, y + 98, 20, tr("Mix"), 80, K.flt, false, !ws, fmtPct);
}

void mainCard(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, const Cols& K) {
  const float x = 12, y = 78, w = 640;
  dusk::card(cv, x, y, w, 242);
  dusk::cardStripe(cv, x, y, w, K.op);
  dusk::cardTitle(cv, x + 10, y + 9, tr("Main"), true, false);
  dusk::caption(cv, x + 120, y + 11, w - 130, "", tr("voice, unison, envelope scales, equaliser"));
  // Envelope scales: the main volume and filter articulator envelopes, scaled.
  dusk::subCard(cv, x + 10, y + 32, 252, 70);
  duskx::tag(cv, x + 18, y + 36, tr("Volume env"), cv.c.textDim);
  duskx::tag(cv, x + 140, y + 36, tr("Filter env"), cv.c.textDim);
  static const int va[4] = {MVolA, MVolD, MVolS, MVolR}, fa[4] = {MFltA, MFltD, MFltS, MFltR};
  static const char* adsr[4] = {"A", "D", "S", "R"};
  for (int i = 0; i < 4; ++i) {
    duskx::knobCompact(a, t, cv, va[i], x + 32 + 29.0f * static_cast<float>(i), y + 50, 20, adsr[i], 29, K.op, false, false,
                       i == 2 ? std::function<std::string(double)>(fmtSPct) : std::function<std::string(double)>(fmtX), 9.8f, 9.0f);
    duskx::knobCompact(a, t, cv, fa[i], x + 154 + 29.0f * static_cast<float>(i), y + 50, 20, adsr[i], 29, K.flt, false, false,
                       i == 2 ? std::function<std::string(double)>(fmtSPct) : std::function<std::string(double)>(fmtX), 9.8f, 9.0f);
  }
  // Unison.
  dusk::subCard(cv, x + 270, y + 32, 360, 70);
  duskx::tag(cv, x + 278, y + 36, tr("Unison"), cv.c.textDim);
  static const int up[7] = {MUniOrder, MUniPan, MUniVol, MUniPitch, MUniSub, MUniPhase, MUniEnv};
  static const char* un[7] = {"Voices", "Spread", "Volume", "Detune", "Sub", "Phase", "Env var"};
  const auto uc = dusk::cellsByName(cv, un, x + 277.5f, 49.0f, nullptr, 9.8f, 1.0f);
  for (int i = 0; i < 7; ++i)
    duskx::knobCompact(a, t, cv, up[i], uc[static_cast<size_t>(i)].cx(), y + 50, 20, tr(un[i]), uc[static_cast<size_t>(i)].w - 1.0f, K.fx, false, false,
                       i == 0 ? std::function<std::string(double)>([](double v) { return std::to_string(static_cast<int>(std::lround(v))); })
                              : std::function<std::string(double)>(fmtPct), 9.8f, 9.0f);
  // Voice.
  dusk::subCard(cv, x + 10, y + 108, 252, 70);
  duskx::tag(cv, x + 18, y + 112, tr("Voice"), cv.c.textDim);
  duskx::knobCompact(a, t, cv, MVoices, x + 42, y + 126, 20, tr("Polyphony"), 58, K.op, false, false,
                     [](double v) { return std::to_string(static_cast<int>(std::lround(v))); }, 9.8f, 9.0f);
  const bool porta = on(st, MPorta);
  duskx::knobCompact(a, t, cv, MPortaTime, x + 104, y + 126, 20, tr("Glide"), 58, K.op, false, !porta,
                     [](double v) { return duskx::fmtCompactSec(v); }, 9.8f, 9.0f);
  const dusk::OnOffBlock glideCol(x + 142, 112, {"Portamento", "One per key"});  // K-545: one pair width down the column
  duskx::toggleTone(a, t, cv, MPorta, x + 142, y + 122, 112, 22, tr("Portamento"), true, K.op, 9.4f);
  duskx::toggleTone(a, t, cv, MMonoKey, x + 142, y + 150, 112, 22, tr("One per key"), true, K.op, 9.4f);
  // Options.
  dusk::subCard(cv, x + 270, y + 108, 360, 70);
  duskx::tag(cv, x + 278, y + 112, tr("Options"), cv.c.textDim);
  const dusk::OnOffBlock optLeft(x + 278, 84, {"Random", "No DC"});
  const dusk::OnOffBlock optRight(x + 370, 110, {"Global pitch", "Less ringing"});
  duskx::toggleTone(a, t, cv, MRandom, x + 278, y + 122, 84, 22, tr("Random"), true, K.op, 9.4f);  // K-544: two columns a group gap apart
  duskx::toggleTone(a, t, cv, MGlobalPitch, x + 370, y + 122, 110, 22, tr("Global pitch"), true, K.op, 9.4f);
  duskx::toggleTone(a, t, cv, MCenter, x + 278, y + 150, 84, 22, tr("No DC"), true, K.op, 9.4f);
  duskx::toggleTone(a, t, cv, MGibbs, x + 370, y + 150, 110, 22, tr("Less ringing"), true, K.op, 9.4f);
  duskx::knobCompact(a, t, cv, MSoften, x + 528, y + 120, 20, tr("Soften"), 58, K.op, false, false, fmtPct, 9.8f, 9.0f);
  duskx::knobCompact(a, t, cv, MLfoLevel, x + 588, y + 120, 20, tr("LFO level"), 58, K.lfo, false, false, fmtSPct, 9.8f, 9.0f);
  // Equaliser: target, then three bands (type, frequency, bandwidth, gain).
  dusk::subCard(cv, x + 10, y + 184, 620, 52);
  duskx::tag(cv, x + 18, y + 188, tr("Equaliser"), cv.c.textDim);
  duskx::comboFieldCompact(a, t, cv, MEqTarget, x + 18, y + 204, 84, 22, nullptr, K.flt, 9.6f, nullptr, true);
  const bool eqOn = pui::paramValue(a, t, MEqTarget) >= 0.5;
  for (int b = 0; b < 3; ++b) {
    const float bx = x + 112 + 172.0f * static_cast<float>(b);
    char bt[16];
    std::snprintf(bt, sizeof bt, tr("Band %d"), b + 1);
    duskx::tag(cv, bx, y + 188, bt, cv.c.textDim);
    static const char* kEqShort[3] = {C_("frequency band", "Low"), "Peak", C_("frequency band", "High")};
    duskx::comboFieldCompact(a, t, cv, eq(b, 0), bx, y + 204, 52, 22, nullptr, K.flt, 9.4f, kEqShort, true);
    static const char* en[3] = {"Freq", "Width", "Gain"};
    for (int f = 1; f <= 3; ++f)
      duskx::knobCompact(a, t, cv, eq(b, f), bx + 56 + 37.0f * (static_cast<float>(f) - 0.5f), y + 190, 16, tr(en[f - 1]), 37, K.flt, false, !eqOn,
                         f == 1 ? std::function<std::string(double)>(duskx::fmtHzCompact)
                                : f == 2 ? std::function<std::string(double)>([](double v) {
                                    char s[16];
                                    std::snprintf(s, sizeof s, "%.1f", v);
                                    return std::string(s);
                                  })
                                         : std::function<std::string(double)>([](double v) {
                                             char s[16];
                                             std::snprintf(s, sizeof s, "%+.0f", v);
                                             return std::string(s);
                                           }),
                         9.0f, 9.0f);
  }
}

void effectsCard(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, const Cols& K) {
  const float x = 12, y = 78, w = 640;
  dusk::card(cv, x, y, w, 514);
  dusk::cardStripe(cv, x, y, w, K.fx);
  dusk::cardTitle(cv, x + 10, y + 9, tr("Effects"), true, false);
  dusk::caption(cv, x + 120, y + 11, w - 130, "", tr("fed by the matrix's FX column: chorus, delays, reverb"));
  // Chorus and the effects pan.
  dusk::subCard(cv, x + 10, y + 32, 620, 84, K.fx);
  duskx::tag(cv, x + 18, y + 38, tr("Chorus"), cv.c.textDim);
  static const int cp[8] = {ChOrder, ChDepth, ChSpeed, ChDelay, ChSpread, ChCross, ChVol, FxPan};
  static const char* cn[8] = {"Voices", C_("short label", "Depth"), C_("oscillation", "Speed"), "Delay", "Spread", "Cross", "Volume", "FX pan"};
  for (int i = 0; i < 8; ++i)
    duskx::knobCompact(a, t, cv, cp[i], x + 56 + 76.0f * static_cast<float>(i), y + 52, 26, tr(cn[i]), 70, i == 7 ? K.op : K.fx, false,
                       i < 7 && pv(st, ChOrder) < 0.5f && i > 0,
                       i == 0 ? std::function<std::string(double)>([](double v) {
                         const int n = static_cast<int>(std::lround(v));
                         return n == 0 ? std::string(tr("Off")) : std::to_string(n);
                       })
                              : i == 7 ? std::function<std::string(double)>(duskx::fmtPan)
                                       : (cp[i] == ChCross || cp[i] == ChVol) ? std::function<std::string(double)>(fmtSPct) : std::function<std::string(double)>(fmtPct));
  // Delays.
  dusk::subCard(cv, x + 10, y + 124, 620, 168, K.fx);
  duskx::tag(cv, x + 18, y + 130, tr("Delays"), cv.c.textDim);
  duskx::toggleTone(a, t, cv, DlSerial, x + 520, y + 128, 102, 22, tr("In series"), true, K.fx, 9.4f);
  for (int dl = 0; dl < 3; ++dl) {
    ImGui::PushID(200 + dl);
    const float dx = x + 18 + 204.0f * static_cast<float>(dl), dy = y + 156;
    const bool dOn = pv(st, dly(dl, 0)) >= 0.5f;
    char nm[16];
    std::snprintf(nm, sizeof nm, tr("Delay %d"), dl + 1);
    duskx::powerTitleToggle(a, t, cv, dly(dl, 0), dx, dy, 96, 22, nm, K.fx);
    duskx::toggleTone(a, t, cv, dly(dl, 6), dx + 104, dy, 92, 22, tr(C_("tempo sync", "Tempo")), true, K.fx, 9.4f);
    static const char* fm3[3] = {"Normal", C_("flip", "Invert"), "Ping-pong"};
    duskx::segSwitchTone(a, t, cv, dly(dl, 1), dx, dy + 28, 196, 22, fm3, 3, K.fx, 9.4f);
    static const char* dn[4] = {"Feedback", C_("duration", "Time"), "Offset", "Volume"};
    const auto dc = dusk::cellsByName(cv, dn, dx - 1.0f, 50.0f, nullptr, 9.8f, 0.0f);
    for (int i = 0; i < 4; ++i) {
      const int p = dly(dl, 2 + i);
      if (i == 1 && pui::paramValue(a, t, dly(dl, 6)) >= 0.5) {  // synced time in beats: magnetic musical divisions
        std::vector<double> beats;
        for (double tk : magnet::syncDivisions(0.01 * 192, 4 * 192)) beats.push_back(tk / 192);
        pui::nextMagnets(beats);
      }
      duskx::knobCompact(a, t, cv, p, dc[static_cast<size_t>(i)].cx(), dy + 60, 24, tr(dn[i]), dc[static_cast<size_t>(i)].w, K.fx, false, !dOn,
                         i == 1 ? std::function<std::string(double)>([](double v) {
                           char b[16];
                           std::snprintf(b, sizeof b, "%.2f", v);
                           return std::string(b);
                         })
                                : i >= 2 ? std::function<std::string(double)>(fmtSPct) : std::function<std::string(double)>(fmtPct));
    }
    ImGui::PopID();
  }
  // Reverb.
  dusk::subCard(cv, x + 10, y + 300, 620, 118, K.fx);
  duskx::powerTitleToggle(a, t, cv, RvOn, x + 18, y + 306, 100, 22, tr("Reverb"), K.fx);
  duskx::toggleTone(a, t, cv, RvTempo, x + 382, y + 306, 120, 22, tr("Tempo predelay"), true, K.fx, 9.4f);
  duskx::comboFieldCompact(a, t, cv, RvColor, x + 510, y + 306, 112, 22, tr("Colour"), K.fx, 9.6f, nullptr, true);
  const bool rv = on(st, RvOn);
  static const int rp[8] = {RvVol, RvDecay, RvPreDelay, RvRoom, RvDiff, RvHighDamp, RvLowCut, RvHighCut};
  static const char* rn[8] = {"Wet", "Decay", "Predelay", "Room", "Diffusion", "High damp", "Low cut", "High cut"};
  for (int i = 0; i < 8; ++i) {
    const int p = rp[i];
    duskx::knobCompact(a, t, cv, p, x + 56 + 76.0f * static_cast<float>(i), y + 340, 28, tr(rn[i]), 70, K.fx, i == 0, !rv,
                       p == RvVol ? std::function<std::string(double)>(fmtSPct)
                                  : (p == RvDiff || p == RvRoom) ? std::function<std::string(double)>(fmtPct)
                                  : (p == RvDecay || p == RvPreDelay) ? std::function<std::string(double)>(duskx::fmtCompactSec)
                                                                      : std::function<std::string(double)>(duskx::fmtHzCompact));
  }
  // What feeds the effects: the matrix's FX column (and the output column for reference), per unit.
  dusk::subCard(cv, x + 10, y + 426, 620, 80);
  duskx::tag(cv, x + 18, y + 432, tr("Sent to the effects (matrix FX column)"), cv.c.textDim);
  for (int r = 0; r < kRows; ++r) {
    const float rx = x + 18 + 68.0f * static_cast<float>(r);
    const double v = pv(st, fm(r, kColFx));
    char val[16];
    std::snprintf(val, sizeof val, "%+d%%", static_cast<int>(std::lround(v * 100.0)));
    std::string name = unitLabel(r);
    if (r >= kOps && r < kOps + kFilters && dusk::textWAt(nullptr, cv.font(9.4f), name.c_str()) + dusk::textWAt(app().fontMono, cv.font(9.4f), std::fabs(v) < 1e-6 ? "-" : val) > cv.d(39.5f)) {  // K-545: the matrix's short row name
      char flt[24];
      std::snprintf(flt, sizeof flt, tr("Flt %d"), r - kOps + 1);
      name = flt;
    }
    dusk::readout(cv, rx, y + 452, 62, 44, name.c_str(), std::fabs(v) < 1e-6 ? "-" : val, static_cast<float>((v + 1.0) * 0.5), unitCol(K, r), true);
  }
}

// ------------------------------------------------------------ articulator card
void artCard(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, PatchData& d, UiState& u, int unit, float y, float h,
             const Cols& K) {
  const float x = 12, w = 640;
  const int nArts = unitArts(unit);
  const bool isOp = unit < kOps, isFlt = unit >= kOps && unit < kOps + kFilters;
  const int nTargets = nArts + (isOp || isFlt ? 1 : 0);
  u.target = gl::clampSafe(u.target, 0, nTargets - 1);
  const ImU32 uc = unitCol(K, unit);
  dusk::card(cv, x, y, w, h);
  dusk::cardStripe(cv, x, y, w, uc);
  dusk::cardTitle(cv, x + 10, y + 9, tr("Articulators"), true, false);
  dusk::caption(cv, x + 140, y + 11, w - 150, "", (unitLabel(unit) + "  " + tr("envelope, LFO and six mappings per target")).c_str());
  // Target tabs (level 3), lit where the target's envelope or LFO is on.
  static const char* opT[kOpArts + 1] = {"Pan", "Volume", "Mod", "Pitch", "Phase", "Damp", "Harmonics"};
  static const char* fltT[kFltArts + 1] = {"Pan", "Volume", "Cutoff", "Res", C_("filter level", "Low"), C_("filter level", "Band"), C_("filter level", "High"), i18n::N_("Shaper mix"), i18n::N_("Shaper curve")};
  static const char* mainT[kMainArts] = {"Pan", "Volume"};
  const char* const* labels = isOp ? opT : isFlt ? fltT : mainT;
  bool dots[9] = {};
  for (int i = 0; i < nArts; ++i) dots[i] = on(st, art(unit, i, AfEnvOn)) || on(st, art(unit, i, AfLfoOn));
  if (isFlt) dots[nArts] = !d.ws[static_cast<size_t>(unit - kOps)].empty();
  int tgt = u.target;
  if (duskx::pageTabs(a, cv, "##targets", labels, nTargets, tgt, x + 10, y + 30, w - 20, uc, true, dots)) u.target = tgt, u.sel = -1;
  const float bodyY = y + 58, bodyH = h - 58 - 10;
  if (isOp && u.target == nArts) {
    if (harmonicEditor(a, cv, x + 10, bodyY, w - 20, bodyH, d, unit, u.harmScroll, K.op, K.flt)) commit(a, t, st, d, "Edit harmonics", 1);
    return;
  }
  if (isFlt && u.target == nArts) {
    const int j = unit - kOps;
    duskx::tag(cv, x + 10, bodyY + 4, tr("Shaper transfer curve: input level (across) to output (up)"), cv.c.textDim);
    Curve& c = d.ws[static_cast<size_t>(j)];
    bool ch = curveEditor(a, cv, "##ws", x + 10, bodyY + 20, w - 20, bodyH - 20, c, false, false, -1, u.sel, K.flt);
    const float resetW = std::max(76.0f, buttonNeed(cv, "Reset"));
    if (!c.empty() && viewButton(a, cv, "##wsreset", x + w - 10 - resetW, bodyY, resetW, 18, "Reset", "Back to the straight transfer line")) {
      c.pts.clear();
      ch = true;
    }
    if (ch) commit(a, t, st, d, "Edit shaper curve", 50 + j);
    return;
  }
  // Part tabs (level 3): envelope, LFO, the six mapping curves.
  static const char* parts[2 + kMaps] = {"Envelope", "LFO", C_("key tracking", "Key"), "Velocity", "Mod X", "Mod Y", "Random", "Unison"};
  ArtData& ad = d.arts[static_cast<size_t>(unit)][static_cast<size_t>(u.target)];
  bool pdots[2 + kMaps] = {on(st, art(unit, u.target, AfEnvOn)), on(st, art(unit, u.target, AfLfoOn))};
  for (int i = 0; i < kMaps; ++i) pdots[2 + i] = !ad.maps[static_cast<size_t>(i)].empty();
  int part = u.part;
  if (duskx::pageTabs(a, cv, "##parts", parts, 2 + kMaps, part, x + 10, bodyY, w - 20, K.lfo, true, pdots)) u.part = part, u.sel = -1;
  const bool bip = artBipolar(unit, u.target);
  const float CY = bodyY + 28, CH = bodyH - 28, CW = 420;
  bool changed = false;
  if (u.part == 0) changed = curveEditor(a, cv, "##env", x + 10, CY, CW, CH, ad.env, true, true, -1, u.sel, uc);
  else if (u.part == 1) changed = curveEditor(a, cv, "##lfo", x + 10, CY, CW, CH, ad.lfo, false, false, 0.5, u.sel, K.lfo);
  else changed = curveEditor(a, cv, "##map", x + 10, CY, CW, CH, ad.maps[static_cast<size_t>(u.part - 2)], false, false, bip ? 0.5 : 1.0, u.sel, K.flt);
  gsf::live::item("curveEditor");
  {
    const bool canReset = u.part == 0 || u.part == 1 || !ad.maps[static_cast<size_t>(u.part - 2)].empty();
    const float resetW = std::max(56.0f, buttonNeed(cv, "Reset"));
    const bool cresetShown = canReset; const bool cresetHit = cresetShown && viewButton(a, cv, "##creset", x + 10 + CW - 8 - resetW, CY + 6, resetW, 18, "Reset",  u.part == 0 ? i18n::N_("Back to the default envelope") : u.part == 1 ? i18n::N_("Back to the default LFO shape") : i18n::N_("Clear this mapping")); if (cresetShown) gsf::live::item("resetCurve"); if (cresetHit) {
      if (u.part == 0) ad.env = defaultEnvelope();
      else if (u.part == 1) ad.lfo = defaultLfo();
      else ad.maps[static_cast<size_t>(u.part - 2)].pts.clear();
      changed = true;
    }
  }
  if (changed) commit(a, t, st, d, "Edit articulator curve", 100 + unit * 16 + u.target);
  // Side controls: the target's switches, depth, LFO and envelope scales.
  const float SX = x + 10 + CW + 8, SW = w - 20 - CW - 8, SY = CY, SH = CH;
  const int tg = u.target;
  dusk::subCard(cv, SX, SY, SW, SH, uc);
  const float bw = (SW - 24) * 0.5f;
  // K-542: four short independent switches as worded switch faces (names were cut beside pairs), a group gap apart
  duskx::toggleTone(a, t, cv, art(unit, tg, AfEnvOn), SX + 8, SY + 8, bw, 22, tr("Envelope"), false, uc, 9.4f);
  duskx::toggleTone(a, t, cv, art(unit, tg, AfLfoOn), SX + 16 + bw, SY + 8, bw, 22, tr("LFO"), false, K.lfo, 9.4f);
  duskx::toggleTone(a, t, cv, art(unit, tg, AfTempo), SX + 8, SY + 34, bw, 22, tr("Tempo sync"), false, K.lfo, 9.4f);
  duskx::toggleTone(a, t, cv, art(unit, tg, AfLfoGlobal), SX + 16 + bw, SY + 34, bw, 22, tr("LFO global"), false, K.lfo, 9.4f);
  const bool envOn = on(st, art(unit, tg, AfEnvOn)), lfoOn = on(st, art(unit, tg, AfLfoOn));
  const float cw = (SW - 8) / 4.0f;
  const int r1[4] = {AfAmount, AfLfoAmt, AfLfoSpeed, AfLfoSkew};
  static const char* n1[4] = {C_("short label", "Depth"), "LFO depth", C_("oscillation", "Speed"), "Skew"};
  const bool tempo = on(st, art(unit, tg, AfTempo));
  for (int i = 0; i < 4; ++i)
    duskx::knobCompact(a, t, cv, art(unit, tg, r1[i]), SX + 4 + cw * (static_cast<float>(i) + 0.5f), SY + 64, 22, tr(n1[i]), cw - 2, i == 0 ? uc : K.lfo,
                       i == 0, i == 0 ? !(envOn || lfoOn) : !lfoOn,
                       i == 2 ? std::function<std::string(double)>([tempo](double v) {
                         char b[24];
                         if (tempo) std::snprintf(b, sizeof b, "%.2f/b", v);
                         else std::snprintf(b, sizeof b, "%.2f Hz", v);
                         return std::string(b);
                       })
                              : (i == 1) ? std::function<std::string(double)>(fmtPct) : std::function<std::string(double)>(fmtSPct),
                       9.4f, 9.0f);
  const int r2[4] = {AfAtt, AfDec, AfSus, AfRel};
  static const char* n2[4] = {"Attack", "Decay", "Sustain", "Release"};
  for (int i = 0; i < 4; ++i)
    duskx::knobCompact(a, t, cv, art(unit, tg, r2[i]), SX + 4 + cw * (static_cast<float>(i) + 0.5f), SY + 118, 22, tr(n2[i]), cw - 2, uc, false, !envOn,
                       i == 2 ? std::function<std::string(double)>(fmtSPct) : std::function<std::string(double)>(fmtX), 9.4f, 9.0f);
  if (SH > 196) duskx::tag(cv, SX + 8, SY + 176, tr("scales: 1.00x plays the curve as drawn"), cv.c.textDim);
}

// ------------------------------------------------------------ matrix card
void matrixCard(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, UiState& u, const Cols& K) {
  const float x = 660, y = 78, w = 408, h = 362;
  dusk::card(cv, x, y, w, h);
  dusk::cardStripe(cv, x, y, w, u.layer ? K.ring : K.op);
  dusk::cardTitle(cv, x + 10, y + 9, tr("Modulation matrix"), true, false);
  static const char* layers[2] = {"FM", "Ring"};
  static const char* layerHints[2] = {"Frequency modulation layer: column operator into row unit; Pan / FX / Out send the row unit",
                                      "Ring modulation layer: column operator multiplies row operator"};
  duskx::pageTabs(a, cv, "##layer", layers, 2, u.layer, x + w - 120, y + 6, 110, u.layer ? K.ring : K.op, true, nullptr, layerHints);
  // Routing of the unit on the page (or the output's sources on Main / Effects), from the matrix.
  const int unit = tabUnit(u.tab);
  auto [r0, r1] = dusk::well(cv, x + 10, y + 34, w - 20, 30);
  (void)r1;
  {
    std::vector<std::string> ins, outs;
    auto add = [](std::vector<std::string>& s, const std::string& v) { s.push_back(v); };
    // K-539: the line keeps inside its field: the longer list gives up entries first ("Op 1, Op 1 ring, +10")
    const auto routing = [&](const std::string& before, const std::string& middle) {
      size_t ni = ins.size(), no = outs.size();
      const auto list = [](const std::vector<std::string>& v, size_t n) { return v.empty() ? std::string("-") : dusk::listLine(v, ", ", n); };
      for (;;) {
        const std::string line = before + (before.empty() ? list(ins, ni) : std::string()) + middle + list(outs, no);
        if ((ni == 0 && no == 0) || app().fontMono->CalcTextSizeA(cv.font(9.0f), FLT_MAX, 0, line.c_str()).x <= cv.d(w - 36)) return line;
        --(ni > no ? ni : no);
      }
    };
    if (unit >= 0 && unit < kUnits - 1) {
      for (int c = 0; c < kOps; ++c) {
        if (pv(st, fm(unit, c)) != 0) add(ins, unitLabel(c));
        if (unit < kOps && pv(st, rm(unit, c)) != 0) add(ins, unitLabel(c) + " " + tr("ring"));
      }
      if (unit > kOps && pv(st, flt(unit - kOps - 1, FlNext)) != 0) add(ins, unitLabel(unit - 1));
      if (unit < kOps)
        for (int r = 0; r < kRows; ++r)
          if (r != unit && pv(st, fm(r, unit)) != 0) add(outs, unitLabel(r));
      static const char* dst[3] = {"Pan", "FX", "Out"};
      for (int c = kColPan; c <= kColOut; ++c)
        if (pv(st, fm(unit, c)) != 0) add(outs, tr(dst[c - kColPan]));
      if (unit >= kOps && unit < kOps + kFilters - 1 && pv(st, flt(unit - kOps, FlNext)) != 0) add(outs, unitLabel(unit + 1));
      const std::string line = routing("", "  >  " + unitLabel(unit) + "  >  ");
      duskx::tag(cv, x + 18, y + 44, line.c_str(), cv.c.text);
    } else {
      for (int r = 0; r < kRows; ++r)
        if (pv(st, fm(r, kColOut)) != 0) add(outs, unitLabel(r));
      const std::string line = routing(tr("Out"), "  <  ");
      duskx::tag(cv, x + 18, y + 44, line.c_str(), cv.c.text);
    }
  }
  const float lab = 44, gx = x + 10 + lab, cell = (w - 20 - lab) / kCols, rh = 28.0f, gy = y + 86;
  static const char* colN[kCols] = {"1", "2", "3", "4", "5", "6", "Pan", "FX", "Out"};
  for (int c = 0; c < (u.layer == 1 ? kOps : kCols); ++c) {  // the ring layer joins operators only
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const ImVec2 ts = ui::TextSizeExact(tr(colN[c]));
    cv.dl->AddText(ImVec2(cv.p(gx + cell * (static_cast<float>(c) + 0.5f), 0).x - ts.x * 0.5f, cv.p(0, y + 70).y),
                   c >= kOps ? K.fx : cv.c.textDim, tr(colN[c]));
    ImGui::PopFont();
  }
  for (int r = 0; r < kRows; ++r) {
    ImGui::PushID(r);
    const float ry = gy + rh * static_cast<float>(r);
    const bool sel = unit == r;
    if (sel) cv.dl->AddRectFilled(cv.p(x + 10, ry), cv.p(x + w - 10, ry + rh), theme::withAlpha(unitCol(K, r), cv.c.dark ? 0.14f : 0.12f), cv.d(3.0f));
    else if (r % 2 == 0) cv.dl->AddRectFilled(cv.p(x + 10, ry), cv.p(x + w - 10, ry + rh), cv.c.gridSub, cv.d(3.0f));
    if (r == kOps) cv.dl->AddLine(cv.p(x + 10, ry), cv.p(x + w - 10, ry), cv.c.gridLine, 1.0f);
    char rl[12];
    std::snprintf(rl, sizeof rl, r < kOps ? "Op %d" : tr("Flt %d"), r < kOps ? r + 1 : r - kOps + 1);
    if (!(u.layer == 1 && r >= kOps)) duskx::tag(cv, x + 16, ry + 9, rl, sel ? unitCol(K, r) : cv.c.textDim, false, sel);
    for (int c = 0; c < kCols; ++c) {
      const bool ring = u.layer == 1;
      if (ring && (r >= kOps || c >= kOps)) continue;  // the ring layer joins operators only
      const int p = ring ? rm(r, c) : fm(r, c);
      const ImU32 col = c >= kOps ? K.fx : r >= kOps ? K.flt : ring ? K.ring : K.op;
      cellKnob(a, t, cv, p, gx + cell * (static_cast<float>(c) + 0.5f), ry + rh * 0.5f, 22, col, sel);
    }
    ImGui::PopID();
  }
  duskx::tag(cv, x + 16, y + h - 14, u.layer ? tr("row: operator ringed by the column operator") : tr("row: destination; column: source or send"),
             cv.c.textDim);
}

void dockCard(App& a, const PluginTarget& t, const dusk::Canvas& cv, const Cols& K) {
  const float x = 660, y = 448, w = 408, h = 144;
  dusk::card(cv, x, y, w, h);
  dusk::cardStripe(cv, x, y, w, K.lfo);
  dusk::cardTitle(cv, x + 10, y + 9, tr(C_("playing", "Performance")), true, false);
  {
    auto [p0, p1] = dusk::well(cv, x + 10, y + 32, 104, 102);
    const double mx = pui::paramValue(a, t, MModX), my = pui::paramValue(a, t, MModY);
    const ImVec2 c((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    dusk::dashedLine(cv.dl, ImVec2(p0.x + cv.d(4.0f), c.y), ImVec2(p1.x - cv.d(4.0f), c.y), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(c.x, p0.y + cv.d(4.0f)), ImVec2(c.x, p1.y - cv.d(4.0f)), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
    const ImVec2 dot(p0.x + cv.d(6.0f) + static_cast<float>(mx) * (p1.x - p0.x - cv.d(12.0f)),
                     p1.y - cv.d(6.0f) - static_cast<float>(my) * (p1.y - p0.y - cv.d(12.0f)));
    dusk::glowDot(cv.dl, dot, cv.d(4.5f), K.lfo, cv.c.dark);
    duskx::tag(cv, x + 16, y + 36, "X / Y", cv.c.textDim);
    {  // K-538: the drag travels the dot's own span (inset 6 px), so the dot keeps pace with the pointer
      const ImVec2 i0(p0.x + cv.d(6.0f), p0.y + cv.d(6.0f)), i1(p1.x - cv.d(6.0f), p1.y - cv.d(6.0f));
      dusk::graphDrag(a, t, "##modxy", i0, i1, MModX, MModY, tr("Mod X / Y: drag across for X, up or down for Y"));
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, tr("Modulation X / Y"), std::to_string(std::lround(mx * 100)) + "% · " + std::to_string(std::lround(my * 100)) + "%");  // K-475 A8c
      pui::DevPoints dp;
      dp.x0 = i0.x, dp.y0 = i0.y, dp.x1 = i1.x, dp.y1 = i1.y, dp.pts.assign(1, {mx, my, 0.0}), dp.at.assign(1, dot), dp.drag = ImGui::IsItemActive() ? 0 : -1;
      pui::devPointsSet("mfm.xy", dp);
    }
  }
  static const int kp[4] = {MModX, MModY, MVolume, MPitch};
  static const char* kn[4] = {"Mod X", "Mod Y", "Volume", "Pitch"};
  for (int i = 0; i < 4; ++i)
    duskx::knobCompact(a, t, cv, kp[i], x + 150 + 64.0f * static_cast<float>(i), y + 30, 28, tr(kn[i]), 60, i < 2 ? K.lfo : K.op, i == 2, false,
                       i == 3 ? std::function<std::string(double)>([](double v) {
                         char b[16];
                         std::snprintf(b, sizeof b, "%+.1f st", v);
                         return std::string(b);
                       })
                              : std::function<std::string(double)>(fmtPct));
  duskx::toggleTone(a, t, cv, MSmooth, x + 122, y + 106, 110, 22, tr("Smooth mod"), true, K.lfo, 9.4f);
  auto [s0, s1] = dusk::well(cv, x + 240, y + 96, 158, 38);
  duskx::outputScope(a, t, cv, s0, s1, K.op);
}

// The unit pages' dots: a page whose unit is in use.
void unitDots(const PluginState& st, bool* dots) {
  for (int k = 0; k < kTabs; ++k) dots[k] = false;
  for (int k = 0; k < kOps; ++k)
    for (int r = 0; r < kRows && !dots[k + 1]; ++r) dots[k + 1] = pv(st, fm(r, k)) != 0 || (r < kOps && pv(st, rm(r, k)) != 0);
  for (int k = 0; k < kOps; ++k)
    for (int c = kColPan; c <= kColOut; ++c) dots[k + 1] = dots[k + 1] || pv(st, fm(k, c)) != 0;
  for (int j = 0; j < kFilters; ++j) {  // a filter in use: switched on and fed by an operator or the filter before it
    bool fed = j > 0 && pv(st, flt(j - 1, FlNext)) != 0;
    for (int c = 0; c < kOps; ++c) fed = fed || pv(st, fm(kOps + j, c)) != 0;
    dots[1 + kOps + j] = fed && std::lround(pv(st, flt(j, FlMode))) != FmOff;
  }
  dots[kTabs - 1] = pv(st, ChOrder) >= 0.5f || on(st, Dl1On) || on(st, Dl2On) || on(st, Dl3On) || on(st, RvOn);
}
const char* const kTabNames[kTabs] = {"Main", "Op 1", "Op 2", "Op 3", "Op 4", "Op 5", "Op 6", "Filter 1", "Filter 2", "Filter 3", "Effects"};

// B2: the Engine switch on the plugin header row, the unit pages in its strip.
pui::HeaderParts latticeHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  if (const PluginInfo* info = t.info(a.doc.song())) p.switchesW = pui::choiceSwitchWidth(*info, MModel, "Engine");
  p.switches = [](App& a2, const PluginTarget& t2) { pui::choiceSwitch(a2, t2, MModel, "Engine"); };
  p.pages.assign(kTabNames, kTabNames + kTabs);
  UiState& u = uiState(t.key());
  int& pg = pui::editorPage(t);
  if (!u.pageSynced) pg = u.tab, u.pageSynced = true;  // the page it opens on (Op 1)
  p.pageDot = [](App& a2, const PluginTarget& t2, int k) {
    const PluginState* sp = t2.state(a2.doc.song());
    if (!sp || static_cast<int>(sp->params.size()) < kParamCount || k < 0 || k >= kTabs) return false;
    bool dots[kTabs];
    unitDots(*sp, dots);
    return dots[k];
  };
  return p;
}
const pui::HeaderPartsReg kLatticeHeader(kType, latticeHeader);

}  // namespace

void drawMatrixFmEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp || static_cast<int>(sp->params.size()) < kParamCount) return;
  const PluginState st = *sp;
  UiState& u = uiState(t.key());
  PatchData d;
  parsePatch(st.data, d);
  ImGui::PushID(kType);
  // B2: under the plugin header the band (40) and the page row (to 66) are left out: Engine is on the header
  // row, the pages in its strip. Drawn alone (a device chain card) it keeps both.
  const bool hdr = pui::headerDrawn(t);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 66.0f : 0.0f);
  const Cols K = cols(cv);

  if (hdr) {
    int& pg = pui::editorPage(t);
    if (pg != u.tab) u.tab = std::clamp(pg, 0, kTabs - 1), u.sel = -1;
  } else {
    // Title band; the engine model at its right.
    duskx::titleBand(a, cv, kType, 0, 0, kW, 210);
    duskx::tag(cv, kW - 186, 15, tr("Engine"), cv.c.textDim);
    duskx::comboFieldCompact(a, t, cv, MModel, kW - 136, 9, 124, 22, nullptr, K.op, 9.6f, nullptr, true);
    // Unit pages (level 2), dotted where the unit is in use.
    bool dots[kTabs];
    unitDots(st, dots);
    int tab = u.tab;
    if (duskx::pageTabs(a, cv, "##units", kTabNames, kTabs, tab, 12, 44, kW - 24, duskx::familyColour(kType), false, dots)) u.tab = tab, u.sel = -1;
    pui::editorPage(t) = u.tab;
  }

  if (u.tab == 0) {
    mainCard(a, t, cv, st, K);
    artCard(a, t, cv, st, d, u, kUnits - 1, 328, 264, K);
  } else if (u.tab <= kOps) {
    opCard(a, t, cv, st, d, u.tab - 1, K);
    artCard(a, t, cv, st, d, u, u.tab - 1, 236, 356, K);
  } else if (u.tab <= kOps + kFilters) {
    filterCard(a, t, cv, u.tab - kOps - 1, K);
    artCard(a, t, cv, st, d, u, u.tab - 1, 236, 356, K);
  } else {
    effectsCard(a, t, cv, st, K);
  }
  matrixCard(a, t, cv, st, u, K);
  dockCard(a, t, cv, K);

  dusk::card(cv, 12, 600, 1056, 80);
  duskx::auditionKeys(a, t, cv, 20, 606, 1040, 68, 36, 42);

  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::synths
