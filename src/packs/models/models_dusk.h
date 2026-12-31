// Gridline — "models" pack: drawing helpers shared by the Dusk editors of Halftone and Alloy
// (both edit the same kind of point curve: articulator envelopes, LFOs, maps and shaping curves).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "../../app/App.h"
#include "../../app/DuskGridUi.h"
#include "../../app/PluginUI.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "env_label.h"
#include "harmor.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::models {

inline std::string duskFmt(double v, const char* f) {
  char b[32];
  std::snprintf(b, sizeof b, f, v);
  return b;
}

// Point editor for one curve inside [p0, p1]. Drag a point, double-click to add, right-click to delete.
inline bool duskCurveEdit(App& a, const dusk::Canvas& cv, const char* id, ImVec2 p0, ImVec2 p1, hm::Curve& c, bool timeAxis, float neutral, int& sel, ImU32 col) {
  const auto& C = cv.c;
  const ImVec2 q0(p0.x + cv.d(10.0f), p0.y + cv.d(20.0f)), q1(p1.x - cv.d(10.0f), p1.y - cv.d(16.0f));
  const float W = q1.x - q0.x, H = q1.y - q0.y;
  for (int i = 1; i < 4; ++i) cv.dl->AddLine(ImVec2(q0.x, q0.y + H * i / 4), ImVec2(q1.x, q0.y + H * i / 4), C.gridSub, 1);
  const double len = c.pts.empty() ? 1.0 : std::max(1e-6, hm::curveLength(c));
  // K-538: the axis is fitted to the curve, but not while a point is dragged: a frozen axis keeps the point under
  // the pointer (fitted every frame, dragging the end point right stretched the axis away from the pointer and
  // left shrank it, so the point ran off or collapsed). It fits again on release.
  static std::map<ImGuiID, double> frozenView;
  const ImGuiID vid = ImGui::GetID(id);
  const auto fz = frozenView.find(vid);
  const double view = fz != frozenView.end() ? fz->second : timeAxis ? std::max(0.05, len * 1.15) : len;
  auto sx = [&](double xv) { return q0.x + static_cast<float>(xv / view) * W; };
  auto sy = [&](double yv) { return q1.y - static_cast<float>(std::clamp(yv, 0.0, 1.0)) * H; };
  dusk::dashedLine(cv.dl, ImVec2(q0.x, sy(neutral)), ImVec2(q1.x, sy(neutral)), C.gridLine, cv.d(3.0f), cv.d(3.0f));
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  if (timeAxis) {
    for (int i = 0; i <= 4; ++i) {
      const double xv = view * i / 4.0;
      const std::string lb = xv >= 1.0 ? duskFmt(xv, "%.2f s") : duskFmt(xv * 1000.0, "%.0f ms");
      const ImVec2 ts = ui::TextSizeExact(lb.c_str());
      const float x = gl::clampSafe(sx(xv) - ts.x * 0.5f, q0.x, q1.x - ts.x);
      cv.dl->AddText(ImVec2(x, q1.y + cv.d(3.0f)), C.textDim, lb.c_str());
    }
  }
  ImGui::PopFont();
  // K-538: the button reaches a grab's width past the plot, so a point on its edge (the ends, level 0 or 1) can be taken
  // from all round its handle (the plot's own rectangle left half of their hit box outside).
  const float grabM = cv.d(6.0f);
  ImGui::SetCursorScreenPos(ImVec2(q0.x - grabM, q0.y - grabM));
  ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, W + 2 * grabM), std::max(1.0f, H + 2 * grabM)),
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  if (ImGui::IsItemActivated()) frozenView[vid] = view;
  if (!act) frozenView.erase(vid);
  const ImVec2 m = ImGui::GetIO().MousePos;
  std::vector<double> ax(c.pts.size(), 0.0);
  for (size_t i = 1; i < c.pts.size(); ++i) ax[i] = ax[i - 1] + c.pts[i].dt;
  int hot = -1;
  const float grab = cv.d(6.0f);
  for (size_t i = 0; i < c.pts.size(); ++i)
    if (std::fabs(m.x - sx(ax[i])) < grab && std::fabs(m.y - sy(c.pts[i].y)) < grab) hot = static_cast<int>(i);
  bool changed = false;
  if (c.pts.empty() && hov && ImGui::IsMouseClicked(0)) {
    c.pts = {{0, neutral, 0, 0}, {1, neutral, 0, 0}};
    changed = true;
  }
  if (hov && ImGui::IsMouseClicked(0)) sel = hot;
  if (hov && ImGui::IsMouseDoubleClicked(0) && hot < 0 && !c.pts.empty()) {
    const double xv = gl::clampSafe((m.x - q0.x) / W * view, 0.0, view);
    const float yv = std::clamp((q1.y - m.y) / H, 0.0f, 1.0f);
    size_t i = 1;
    while (i < c.pts.size() && ax[i] < xv) ++i;
    const double prevX = ax[i - 1];
    hm::Pt pt{static_cast<float>(xv - prevX), yv, 0, 0};
    if (i < c.pts.size()) c.pts[i].dt = static_cast<float>(std::max(0.0, ax[i] - xv));
    c.pts.insert(c.pts.begin() + static_cast<long>(i), pt);
    sel = static_cast<int>(i);
    changed = true;
  }
  if (hov && ImGui::IsMouseClicked(1) && hot > 0 && c.pts.size() > 2) {
    if (static_cast<size_t>(hot) + 1 < c.pts.size()) c.pts[static_cast<size_t>(hot) + 1].dt += c.pts[static_cast<size_t>(hot)].dt;
    c.pts.erase(c.pts.begin() + hot);
    sel = -1;
    changed = true;
  }
  if (act && sel >= 0 && sel < static_cast<int>(c.pts.size()) && ImGui::IsMouseDragging(0, 0)) {
    hm::Pt& pt = c.pts[static_cast<size_t>(sel)];
    pt.y = std::clamp((q1.y - m.y) / H, 0.0f, 1.0f);
    if (sel > 0) {
      const double prevX = ax[static_cast<size_t>(sel) - 1];
      const double nx = gl::clampSafe((m.x - q0.x) / W * view, prevX, view);
      const double old = pt.dt;
      pt.dt = static_cast<float>(nx - prevX);
      if (!timeAxis && static_cast<size_t>(sel) + 1 < c.pts.size())
        c.pts[static_cast<size_t>(sel) + 1].dt = static_cast<float>(std::max(0.0, c.pts[static_cast<size_t>(sel) + 1].dt + old - pt.dt));
    }
    changed = true;
  }
  // The point positions again: a click on an empty curve, an added or a deleted point changed the list above.
  ax.assign(c.pts.size(), 0.0);
  for (size_t i = 1; i < c.pts.size(); ++i) ax[i] = ax[i - 1] + c.pts[i].dt;
  // Curve, then its points (the sustain point in the hot colour with a marker line).
  constexpr int steps = 200;
  ImVec2 line[steps + 1];
  for (int i = 0; i <= steps; ++i) {
    const double xv = view * i / steps;
    line[i] = ImVec2(sx(xv), sy(c.pts.empty() ? neutral : hm::curveAt(c, std::min(xv, len))));
  }
  dusk::fillUnder(cv.dl, line, steps + 1, q1.y, col, C.dark ? 0.18f : 0.14f, 0.0f, q0.y);
  dusk::glowPoly(cv.dl, line, steps + 1, col, cv.d(1.6f), C.dark);
  for (size_t i = 0; i < c.pts.size(); ++i) {
    const ImVec2 q(sx(ax[i]), sy(c.pts[i].y));
    const bool s = static_cast<int>(i) == sel;
    const bool sus = static_cast<int>(i) == c.sustain;
    if (sus) {
      dusk::dashedLine(cv.dl, ImVec2(q.x, q0.y), ImVec2(q.x, q1.y), theme::withAlpha(C.hot, 0.8f), cv.d(3.0f), cv.d(3.0f));
      ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
      const ImVec2 ts = ui::TextSizeExact(i18n::tr("Sustain"));
      float lx[steps + 1], ly[steps + 1];
      for (int k = 0; k <= steps; ++k) lx[k] = line[k].x, ly[k] = line[k].y;
      const LabelSpot at = labelSpot(q.x, q.y, cv.d(5.0f), ts.x, ts.y, cv.d(4.0f), cv.d(3.0f), q0.x, q0.y, q1.x, q1.y, lx, ly, steps + 1);
      cv.dl->AddText(ImVec2(at.x, at.y), C.hot, i18n::tr("Sustain"));
      togglelog::noteFit("env::sustain", "Sustain", at.clear >= cv.d(2.5f));
      ImGui::PopFont();
    }
    const ImU32 pc = sus ? C.hot : col;
    cv.dl->AddCircleFilled(q, cv.d(s ? 5.0f : 3.8f), C.wellBg, 16);
    cv.dl->AddCircle(q, cv.d(s ? 5.0f : 3.8f), s ? C.textHi : pc, 16, cv.d(1.6f));
  }
  {  // K-538 (--dev-input "sdlpt / pts / ptat dusk.<id>"): the points where they are drawn, x in the shown axis
    pui::DevPoints dp;
    dp.x0 = q0.x, dp.y0 = q0.y, dp.x1 = q1.x, dp.y1 = q1.y, dp.span = view, dp.drag = act ? sel : -1, dp.hot = hot;
    for (size_t i = 0; i < c.pts.size(); ++i) {
      dp.pts.push_back({ax[i], static_cast<double>(c.pts[i].y), 0.0});
      dp.at.emplace_back(sx(ax[i]), sy(c.pts[i].y));
    }
    std::string nm = id;
    nm.erase(0, nm.find_first_not_of('#'));
    pui::devPointsSet("dusk." + nm, dp);
  }
  if (hov) a.setHint("Drag a point · double-click to add one · right-click to delete one");
  return changed;
}

}  // namespace gl::packs::models
