// Gridline - "modulation" pack: Envelope Mod editor (gl.envctl), round 22 option A (a faithful tidy). Both
// engines keep today's blocks, drawn on the Dusk grid, with the Engine switch (Simple / Articulators) in the
// title band:
//   Articulators (920 x 616): Outputs (the eight live outputs; a click picks the articulator), Articulator (Base,
//     Envelope, LFO, Sum / Product, Continuous), Key range (left-click the lowest key, right-click the highest,
//     All), Mod (Mod X, Mod Y); the part tabs (Envelope, LFO and the five maps) over the point editor; the part's
//     settings (envelope: Enabled, Tempo time and the four scalers; LFO: its switches, Speed, Bend, Skew, Width and
//     the rate; maps: the input and Reset). The point lists live in PluginState::data (envc.h).
//   Simple (920 x 580): Outputs A-D, Envelope (Base, Envelope, LFO, Velocity, Sum / Product, Retrigger), Key range
//     (Low, High, Continuous output), the points graph, Envelope (Points, Sustain, Loop to sustain) and LFO (shape,
//     Tempo sync, rate or length, Delay).
// Every edit goes through the document (parameters) or EditTarget::set (the point data), so undo and collaboration
// work. All 204 parameters have a control; ids, ranges and defaults are unchanged.
#include "app/GsfLive.h"
#include "../../app/A11yTree.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <map>
#include <string>
#include "../../app/DuskPianoUi.h"
#include "../../app/GraphPoint.h"
#include "../../core/Automation.h"
#include "../../core/AutomationEdit.h"
#include "../../core/FlCurves.h"
#include "../../core/I18n.h"
#include "../../core/KeyCaps.h"  // K-475 A8g
#include "../../core/PluginParams.h"
#include "../models/b21_ui.h"
#include "envc.h"
#include "g2_ui.h"
#include "modulation.h"
#include "modulation_dsp.h"
#include "modulation_editors.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::modulation {

void envEditorB(App& a, const PluginTarget& t, float width);

namespace {

using dusk::Canvas;
namespace lg = dusk::lg;
namespace b21 = models::b21;
namespace pn = dusk::piano;

constexpr const char* kType = "gl.envctl";
constexpr float kW = 920.0f, kM = 14.0f, kG = 10.0f, kIn = 14.0f, kKnob = 34.0f;
constexpr int kKeyLo = 36, kKeyHi = 95;

// The colours a graph is drawn in.
struct Look {
  ImU32 curve, text, grid, gridStrong, fill, accent, bg;
};
Look lookOf(const Canvas& cv, ImU32 curve) {
  const auto& C = cv.c;
  return Look{curve, C.textDim, C.gridSub, C.gridLine, curve, theme::litRole(theme::role::kSnap), C.wellBg};
}

// Per-editor view state (the articulator and part shown, the point drag).
struct UiState {
  int art = 0, part = 0;
  int simpleArt = 0;
  int drag = -1, tensionDrag = -1;
  float dragY0 = 0, tension0 = 0;
  int menuPoint = -1;
  int simpleDrag = -1;
};
UiState& ui(uint64_t key) {
  static std::map<uint64_t, UiState> m;
  return m[key];
}

const char* const kParts[7] = {"Envelope", "LFO", "Key", "Velocity", "Mod X", "Mod Y", "Random"};
const char* const kInputs[5] = {"note pitch", "note velocity", "mod X", "mod Y", "random per note"};

flart::Record& partRecord(EnvcArt& a, int part) {
  if (part == 0) return a.env;
  if (part == 1) return a.lfo;
  return a.maps[static_cast<size_t>(std::clamp(part - 2, 0, kEnvcMaps - 1))];
}

void commit(EditTarget& e, const EnvcModel& m, const char* what, uint64_t merge) {
  if (!e.st) return;
  PluginState st = *e.st;
  st.data = writeEnvc(m);
  e.set(st, what, merge);
}

const char* shapeName(int fl) { return autoShapeName(autoedit::shapeFromFlMode(fl)); }

double segShape(const flart::Record& r, size_t k, double x) {
  const flart::Point& p = r.pts[k];
  return flcurve::shape(p.shape, p.tension, x);
}

std::string pctText(double v) { return b21::fmt("%.0f%%", v * 100.0); }
std::string signedPct(double v) { return b21::fmt("%+.0f%%", v * 100.0); }

// A switch that is not a parameter (a bit of the articulator data): LED, label, lit when on.
// K-542: one width for a column of [Off | On] switches, wide enough for its longest name beside the full pair (a
// tight name would squeeze its pair to the compact width and the column's pairs would no longer share a left edge)
float switchColW(const Canvas& cv, std::initializer_list<const char*> names, float minW) {
  float nw = 0;  // as drawn when on (bold), with the pair's own margin: the pair keeps its full width (K-545)
  for (const char* n : names) nw = std::max(nw, dusk::onOffNameW(cv, n, lg::kFBody));
  return std::max(minW, std::ceil(nw + dusk::onOffPairW(cv, lg::kFBody)));
}
// K-542 (user 2026-12-17): a named [Off | On] pair (true: the caller flips the state); it was a lit box with an LED dot
bool switchRow(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool on, ImU32 tint, const char* hint) {
  dusk::OnOffOpts o;
  o.accent = tint, o.fontPt = lg::kFBody;
  const int pick = dusk::onOffDraw(cv, id, x, y, w, h, label, on, o, [&](int side) {
    if (side < 0) gsf::live::autoItem(id);
    if (ImGui::IsItemHovered() && hint) app().setHint(i18n::tr(hint));
  });
  return pick >= 0;
}

// The output scopes: the controller's live outputs over the last seconds (the editor's history), one per
// articulator; a click selects it.
void outputScopes(App& a, const Canvas& cv, EditTarget& e, float x, float y, float w, float h, int n, int cols, int& sel, ImU32 tint) {
  lg::card(cv, "outputs", x, y, w, h, "Outputs");
  const int rows = (n + cols - 1) / cols;
  const float cw = (w - 2 * kIn - kG * static_cast<float>(cols - 1)) / static_cast<float>(cols);
  const float sh = (h - 34 - kIn - 4.0f * static_cast<float>(rows - 1)) / static_cast<float>(rows);
  for (int k = 0; k < n; ++k) {
    const int col = k / rows, row = k % rows;
    const float sx = x + kIn + static_cast<float>(col) * (cw + kG), sy = y + 34 + static_cast<float>(row) * (sh + 4);
    const auto pw = dusk::well(cv, sx, sy, cw, sh);
    ImGui::SetCursorScreenPos(pw.first);
    ImGui::PushID(k + 700);
    const bool scopeHit = ImGui::InvisibleButton("##scope", ImVec2(pw.second.x - pw.first.x, pw.second.y - pw.first.y)); gsf::live::item(("outputs/output[#output:" + std::to_string(k + 1) + "]").c_str()); if (scopeHit) sel = k;
    if (a11ytree::collecting()) {  // K-475 A8g: a click edits this output
      a11ytree::node(a11y::Role::Button, keycaps::fill(i18n::N_("Output %s"), {std::string(1, static_cast<char>('A' + k))}));
      a11ytree::states(k == sel ? a11y::state::Selected : 0);
    }
    const bool hov = ImGui::IsItemHovered();
    {  // K-476 M1: drag a scope onto any control to link that output (a click still selects it)
      static const char* const kNames[8] = {"Env A", "Env B", "Env C", "Env D", "Env E", "Env F", "Env G", "Env H"};
      g2ui::outputDragSource(e.owner, e.slot, k, kNames[k & 7]);
    }
    ImGui::PopID();
    const bool on = k == sel;
    static const char* const nm0[8] = {"output A", "output B", "output C", "output D", "output E", "output F", "output G", "output H"};
    // K-542 (batch 5): the chosen output is the whole cell on the shared chosen face (it was a lit ring round the
    // scope); its letter and trace on top
    const ImVec2 f0(pw.first.x + cv.d(1), pw.first.y + cv.d(1)), f1(pw.second.x - cv.d(1), pw.second.y - cv.d(1));
    const theme::FaceLook fl = ui::face::segment(cv.dl, f0, f1, cv.d(3.0f), on, hov, false, false, tint, "envctl::output");
    lg::geo("cell", nm0[k & 7], sx, sy, cw, sh);
    const float lx = sx + 16;
    w::drawHistory(cv.dl, ImVec2(cv.p(lx, 0).x, pw.first.y + cv.d(2)), ImVec2(cv.d(cw - 20), pw.second.y - pw.first.y - cv.d(4)), e.key, k,
                   on ? tint : theme::withAlpha(cv.c.textDim, 0.8f), cv.d(1.2f));
    char nm[2] = {static_cast<char>('A' + k), 0};
    ImGui::PushFont(app().fontMonoBold, cv.font(10.0f));
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(10.0f), pw.first.y, pw.second.y - pw.first.y);
    cv.dl->AddText(ImVec2(cv.p(sx + 6, 0).x, ty), on ? fl.text : cv.c.textDim, nm);
    ImGui::PopFont();
    if (hov) a.setHint(keycaps::fill(i18n::N_("Output %s: %s now %s   (%s \xC2\xB7 %s)"),
                                    {b21::fmt("%.0f", k + 1.0), std::string(1, static_cast<char>('A' + k)), b21::fmt("%.0f%%", e.output(k) * 100.0),
                                     i18n::tr("click to edit it"), i18n::tr("Drag onto a control to modulate it")}));
  }
}

// ---------------------------------------------------------------- the articulator point editor
// Maps run over 0..1; envelopes over their total time (pre-delay included).
// K-538: a graph's x span for the item just drawn: `fit` normally, the span at the press while the item is held.
double frozenView(double fit) {
  static std::map<ImGuiID, double> held;
  const ImGuiID id = ImGui::GetItemID();
  if (ImGui::IsItemActivated()) held[id] = fit;
  if (!ImGui::IsItemActive()) {
    held.erase(id);
    return fit;
  }
  const auto it = held.find(id);
  return it != held.end() ? it->second : fit;
}

void pointEditor(const Canvas& cv, EditTarget& e, EnvcModel& m, UiState& u, ImVec2 p0, ImVec2 size, const Look& k, double centre) {
  EnvcArt& art = m.arts[static_cast<size_t>(u.art)];
  flart::Record& r = partRecord(art, u.part);
  const bool isMap = u.part >= 2;
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##pts", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Curve editor"), i18n::plural(static_cast<int>(r.pts.size()), "%d point", "%d points"));
  const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
  ImDrawList* dl = cv.dl;
  const float pad = cv.d(10);
  const float x0 = p0.x + pad, y0 = p0.y + pad + cv.d(10), gw = size.x - 2 * pad, gh = size.y - 2 * pad - cv.d(10);
  const size_t n = r.pts.size();
  std::vector<double> at(n);
  double total = 0;
  for (size_t i = 0; i < n; ++i) {
    total += std::isfinite(r.pts[i].time) ? std::max(0.0, r.pts[i].time) : 0.0;
    at[i] = total;
  }
  // K-538: fitted to the envelope, but frozen while a point is dragged (fitted every frame, the end point ran away
  // from the pointer as the axis stretched); it fits again on release.
  const double view = frozenView(isMap ? 1.0 : std::max(1.0, total * 1.15));
  auto X = [&](double t) { return x0 + static_cast<float>(t / view) * gw; };
  auto Y = [&](double v) { return y0 + gh - static_cast<float>(std::clamp(v, 0.0, 1.0)) * gh; };
  const double step = isMap ? 0.125 : (view > 8 ? 1.0 : 0.25);
  for (double s = 0; s <= view + 1e-9; s += step)
    dl->AddLine(ImVec2(X(s), y0), ImVec2(X(s), y0 + gh), std::fmod(s + 1e-9, isMap ? 0.5 : 1.0) < 2e-9 ? k.gridStrong : k.grid);
  for (int g = 0; g <= 4; ++g) dl->AddLine(ImVec2(x0, y0 + gh * g / 4), ImVec2(x0 + gw, y0 + gh * g / 4), g == 2 ? k.gridStrong : k.grid);
  if (centre > 0) dl->AddLine(ImVec2(x0, Y(centre)), ImVec2(x0 + gw, Y(centre)), theme::withAlpha(k.curve, 0.35f));
  std::vector<ImVec2> line;
  for (size_t i = 0; i < n; ++i) {
    const double v1 = std::isfinite(r.pts[i].value) ? r.pts[i].value : (i ? r.pts[i - 1].value : 0.0);
    if (i == 0) {
      line.push_back(ImVec2(X(0), Y(v1)));
      line.push_back(ImVec2(X(at[0]), Y(v1)));
      continue;
    }
    const double v0 = r.pts[i - 1].value, t0 = at[i - 1], t1 = at[i];
    const int steps = std::clamp(static_cast<int>((X(t1) - X(t0)) / 3.0f), 1, 96);
    for (int s = 1; s <= steps; ++s) {
      const double x = static_cast<double>(s) / steps;
      line.push_back(ImVec2(X(t0 + (t1 - t0) * x), Y(v0 + (v1 - v0) * segShape(r, i, x))));
    }
  }
  const bool lit = r.on() || isMap;
  if (line.size() >= 2) {
    if (lit) dusk::fillUnder(dl, line.data(), static_cast<int>(line.size()), y0 + gh, k.curve, 0.14f, 0.02f, y0);
    dusk::glowPoly(dl, line.data(), static_cast<int>(line.size()), lit ? k.curve : k.text, cv.d(1.8f), cv.c.dark);
  }
  if (!isMap) {
    ImGui::PushFont(app().fontMono, cv.font(9.5f));
    auto marker = [&](int idx, const char* label, ImU32 col, float dy) {
      if (idx < 0 || static_cast<size_t>(idx) >= n) return;
      const float sx = X(at[static_cast<size_t>(idx)]);
      dusk::dashedLine(dl, ImVec2(sx, p0.y + pad), ImVec2(sx, y0 + gh), theme::withAlpha(col, 0.7f), cv.d(3), cv.d(3), 1.0f);
      dl->AddText(ImVec2(sx + cv.d(4), p0.y + pad - cv.d(4) + dy), col, label);
    };
    marker(r.decay, i18n::tr("decay"), k.text, 0);
    marker(r.loop, i18n::tr("loop"), k.accent, cv.d(12));
    marker(r.sustain, i18n::tr("sustain"), k.text, 0);
    const std::string span = b21::fmt(r.flags & flart::kTempoTime ? "0 to %.2f beats" : "0 to %.2f (units of 0.5 s)", view);
    dl->AddText(ImVec2(p0.x + cv.d(8), p0.y + cv.d(4)), k.text, span.c_str());
    ImGui::PopFont();
  } else {
    ImGui::PushFont(app().fontMono, cv.font(9.5f));
    const std::string s = std::string(i18n::tr(kInputs[u.part - 2])) + ", 0 to 1";
    dl->AddText(ImVec2(p0.x + cv.d(8), p0.y + cv.d(4)), k.text, s.c_str());
    ImGui::PopFont();
  }
  ImGuiIO& io = ImGui::GetIO();
  int hover = -1, hoverTen = -1;
  const float hitR = cv.d(8), hitT = cv.d(6);
  for (size_t i = 0; i < n; ++i) {
    const ImVec2 c(X(at[i]), Y(r.pts[i].value));
    if (std::hypot(io.MousePos.x - c.x, io.MousePos.y - c.y) < hitR) hover = static_cast<int>(i);
  }
  for (size_t i = 1; i < n && hover < 0; ++i) {
    const ImVec2 c(X(at[i - 1] + (at[i] - at[i - 1]) * 0.5), Y(r.pts[i - 1].value + (r.pts[i].value - r.pts[i - 1].value) * segShape(r, i, 0.5)));
    if (std::hypot(io.MousePos.x - c.x, io.MousePos.y - c.y) < hitT) hoverTen = static_cast<int>(i);
  }
  for (size_t i = 0; i < n; ++i) {
    const ImVec2 c(X(at[i]), Y(r.pts[i].value));
    const bool hot = static_cast<int>(i) == hover || static_cast<int>(i) == u.drag;
    const float rr = cv.d(hot ? 5.5f : 4.0f);
    dl->AddCircleFilled(c, rr, hot ? k.curve : k.bg);
    dl->AddCircle(c, rr, k.curve, 16, cv.d(1.5f));
    if (i > 0 && (hovered || active)) {
      const ImVec2 h(X(at[i - 1] + (at[i] - at[i - 1]) * 0.5), Y(r.pts[i - 1].value + (r.pts[i].value - r.pts[i - 1].value) * segShape(r, i, 0.5)));
      const bool th = static_cast<int>(i) == hoverTen || static_cast<int>(i) == u.tensionDrag;
      dl->AddCircle(h, cv.d(th ? 4.5f : 3.0f), theme::withAlpha(cv.c.textHi, th ? 0.9f : 0.45f), 12, cv.d(1.2f));
    }
  }
  {  // K-538 (--dev-input "sdlpt / pts / ptat envc.points"): the points where they are drawn
    pui::DevPoints dp;
    dp.x0 = x0, dp.y0 = y0, dp.x1 = x0 + gw, dp.y1 = y0 + gh, dp.span = view, dp.drag = u.drag, dp.hot = hover;
    for (size_t i = 0; i < n; ++i) {
      dp.pts.push_back({at[i], r.pts[i].value, static_cast<double>(r.pts[i].tension)});
      dp.at.emplace_back(X(at[i]), Y(r.pts[i].value));
    }
    pui::devPointsSet("envc.points", dp);
  }
  const float lv = e.output(u.art);
  dl->AddLine(ImVec2(x0, Y(lv)), ImVec2(x0 + gw, Y(lv)), theme::withAlpha(k.accent, 0.6f), 1.0f);
  if (u.part == 0 && line.size() >= 2) {  // K-538: where the envelope is in time, on its drawn line
    bool art = false;
    int seg = -1;
    double phi = 0;
    if (auto rt = e.a->builder.channelRuntime(e.owner); rt && rt->gen && envctlPosition(rt->gen.get(), u.art, art, seg, phi) && art && seg >= 0 &&
                                                         static_cast<size_t>(seg) < n) {
      const double t0 = seg > 0 ? at[static_cast<size_t>(seg) - 1] : 0.0, t = t0 + (at[static_cast<size_t>(seg)] - t0) * phi;
      const float dx = X(t), dy = graphpt::polylineYAt(line.data(), static_cast<int>(line.size()), dx, Y(0));
      dl->AddLine(ImVec2(dx, y0), ImVec2(dx, y0 + gh), theme::withAlpha(k.accent, 0.35f), 1.0f);
      dusk::glowDot(dl, ImVec2(dx, dy), cv.d(3.8f), k.accent, cv.c.dark);
      pui::devDotSet("envc.live", ImVec2(dx, dy), line.data(), static_cast<int>(line.size()), true);
    } else {
      pui::devDotSet("envc.live", ImVec2(x0, y0 + gh), line.data(), static_cast<int>(line.size()), false);
    }
  }
  const uint64_t mergeKey = e.key ^ 0x4152544Eull ^ (static_cast<uint64_t>(u.art) << 8) ^ static_cast<uint64_t>(u.part);
  if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    u.drag = hover;
    u.tensionDrag = hover < 0 ? hoverTen : -1;
    u.dragY0 = io.MousePos.y;
    if (u.tensionDrag > 0) u.tension0 = r.pts[static_cast<size_t>(u.tensionDrag)].tension;
  }
  if (active && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    if (u.drag >= 0 && static_cast<size_t>(u.drag) < n) {
      flart::Point& p = r.pts[static_cast<size_t>(u.drag)];
      const double prev = u.drag > 0 ? at[static_cast<size_t>(u.drag - 1)] : 0.0;
      double t = (io.MousePos.x - x0) / gw * view - prev;
      if (isMap) {
        const double next = static_cast<size_t>(u.drag + 1) < n ? at[static_cast<size_t>(u.drag + 1)] : 1.0;
        t = gl::clampSafe(t, 0.0, std::max(0.0, next - prev));
        if (u.drag == 0) t = 0;
        if (static_cast<size_t>(u.drag) == n - 1) t = std::max(0.0, 1.0 - prev);
      }
      const double oldT = p.time;
      p.time = std::max(0.0, t);
      if (isMap && static_cast<size_t>(u.drag + 1) < n) r.pts[static_cast<size_t>(u.drag + 1)].time += oldT - p.time;
      p.value = std::clamp(static_cast<double>((y0 + gh - io.MousePos.y) / gh), 0.0, 1.0);
      commit(e, m, "edit articulator point", mergeKey ^ static_cast<uint64_t>(u.drag));
    } else if (u.tensionDrag > 0 && static_cast<size_t>(u.tensionDrag) < n) {
      flart::Point& p = r.pts[static_cast<size_t>(u.tensionDrag)];
      const bool rising = p.value >= r.pts[static_cast<size_t>(u.tensionDrag - 1)].value;
      const float d = (u.dragY0 - io.MousePos.y) / gh * 2.0f * (rising ? 1.0f : -1.0f);
      p.tension = std::clamp(u.tension0 + d, -1.0f, 1.0f);
      commit(e, m, "edit articulator tension", mergeKey ^ 0x544Eull ^ static_cast<uint64_t>(u.tensionDrag));
    }
  }
  if (ImGui::IsItemDeactivated()) {
    u.drag = u.tensionDrag = -1;
    e.a->doc.endGesture();
  }
  if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    if (hover > 0 && n > 2) {
      const size_t h = static_cast<size_t>(hover);
      if (isMap && h + 1 < n) r.pts[h + 1].time += r.pts[h].time;
      r.pts.erase(r.pts.begin() + static_cast<std::ptrdiff_t>(h));
      auto fix = [&](int32_t& mk) {
        if (mk == hover) mk = -1;
        else if (mk > hover) --mk;
      };
      fix(r.decay), fix(r.loop), fix(r.sustain);
      commit(e, m, "delete articulator point", 0);
    } else if (hover < 0) {
      const double t = gl::clampSafe((io.MousePos.x - x0) / gw * view, 0.0, view);
      size_t i = 0;
      while (i < n && at[i] < t) ++i;
      flart::Point p;
      p.value = std::clamp(static_cast<double>((y0 + gh - io.MousePos.y) / gh), 0.0, 1.0);
      const double prev = i > 0 ? at[i - 1] : 0.0;
      p.time = t - prev;
      if (i < n) r.pts[i].time = std::max(0.0, at[i] - t);
      r.pts.insert(r.pts.begin() + static_cast<std::ptrdiff_t>(i), p);
      auto fix = [&](int32_t& mk) {
        if (mk >= static_cast<int>(i)) ++mk;
      };
      fix(r.decay), fix(r.loop), fix(r.sustain);
      commit(e, m, "add articulator point", 0);
    }
  }
  if (hovered && hover >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    u.menuPoint = hover;
    ImGui::OpenPopup("##artpt");
  }
  if (ImGui::BeginPopup("##artpt")) {
    const int pi = u.menuPoint;
    if (pi >= 0 && static_cast<size_t>(pi) < r.pts.size()) {
      ImGui::TextDisabled(i18n::tr("Segment into point %d"), pi + 1);
      for (int s = 0; s < flcurve::kShapeCount; ++s)
        if (ImGui::MenuItem(i18n::tr(shapeName(s)), nullptr, r.pts[static_cast<size_t>(pi)].shape == s)) {
          r.pts[static_cast<size_t>(pi)].shape = static_cast<uint8_t>(s);
          commit(e, m, "articulator point shape", 0);
        }
      if (!isMap) {
        ImGui::Separator();
        if (ImGui::MenuItem(i18n::tr("Sustain here"), nullptr, r.sustain == pi)) r.sustain = r.sustain == pi ? -1 : pi, commit(e, m, "articulator sustain", 0);
        if (ImGui::MenuItem(i18n::tr("Loop start here"), nullptr, r.loop == pi)) r.loop = r.loop == pi ? -1 : pi, commit(e, m, "articulator loop", 0);
        if (u.part == 0 && ImGui::MenuItem(i18n::tr("Decay starts here"), nullptr, r.decay == pi))
          r.decay = r.decay == pi ? -1 : pi, commit(e, m, "articulator decay point", 0);
      }
      if (n > 2 && pi > 0 && ImGui::MenuItem(i18n::tr("Delete point"))) {
        r.pts.erase(r.pts.begin() + pi);
        for (int32_t* mk : {&r.decay, &r.loop, &r.sustain}) *mk = *mk == pi ? -1 : (*mk > pi ? *mk - 1 : *mk);
        commit(e, m, "delete articulator point", 0);
      }
    }
    ImGui::EndPopup();
  }
  if (hovered) {
    char buf[220];
    if (hover >= 0)
      std::snprintf(buf, sizeof buf, "Point %d: %s %.3f, level %.0f%%, %s   (drag; right-click: shape and markers; double-click: delete)", hover + 1,
                    isMap ? "at" : "after", r.pts[static_cast<size_t>(hover)].time, r.pts[static_cast<size_t>(hover)].value * 100.0,
                    i18n::tr(shapeName(r.pts[static_cast<size_t>(hover)].shape)));
    else if (hoverTen > 0)
      std::snprintf(buf, sizeof buf, "Tension %.2f: drag up or down to bend the segment", r.pts[static_cast<size_t>(hoverTen)].tension);
    else
      std::snprintf(buf, sizeof buf, isMap ? "Map over %s (0..1 across)   (double-click: add a point)" : "%s: time in %s   (double-click: add a point)",
                    isMap ? kInputs[u.part - 2] : kParts[u.part], (r.flags & flart::kTempoTime) ? "beats" : "units of 0.5 s");
    e.a->setHint(buf);
    if (hover >= 0) dusk::graphReadout(b21::fmt("point %.0f", hover + 1.0) + b21::fmt("  %.0f%%", r.pts[static_cast<size_t>(hover)].value * 100.0), p0, ImVec2(p0.x + size.x, p0.y + size.y));
  }
}

// ---------------------------------------------------------------- the Simple engine's points graph
void simpleGraph(const Canvas& cv, App& a, const PluginTarget& t, EditTarget& e, UiState& u, int art, ImVec2 p0, ImVec2 size, const Look& k) {
  const int np = std::clamp(e.ip(envParam(art, EaNumPoints), 4), 2, kEnvPoints);
  const int sus = e.ip(envParam(art, EaSustain), 2);
  double times[kEnvPoints], levels[kEnvPoints], total = 0;
  for (int i = 0; i < np; ++i) {
    times[i] = e.p(envPointTime(art, i), 0.1f);
    levels[i] = e.p(envPointLevel(art, i));
    total += times[i];
  }
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##env", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Curve editor"), i18n::plural(np, "%d point", "%d points"));
  const double view = frozenView(std::max(1.0, total * 1.15));  // K-538: as pointEditor's
  ImDrawList* dl = cv.dl;
  const float pad = cv.d(10);
  const float x0 = p0.x + pad, y0 = p0.y + pad + cv.d(10), gw = size.x - 2 * pad, gh = size.y - 2 * pad - cv.d(10);
  for (double s = 0; s <= view + 1e-9; s += view > 4 ? 1.0 : 0.25) {
    const float x = x0 + static_cast<float>(s / view) * gw;
    dl->AddLine(ImVec2(x, y0), ImVec2(x, y0 + gh), std::fmod(s, 1.0) < 1e-9 ? k.gridStrong : k.grid);
  }
  for (int g = 0; g <= 4; ++g) dl->AddLine(ImVec2(x0, y0 + gh * g / 4), ImVec2(x0 + gw, y0 + gh * g / 4), k.grid);
  ImVec2 pts[kEnvPoints + 1];
  pts[0] = ImVec2(x0, y0 + gh);
  double acc = 0;
  for (int i = 0; i < np; ++i) {
    acc += times[i];
    pts[i + 1] = ImVec2(x0 + static_cast<float>(acc / view) * gw, y0 + gh - static_cast<float>(levels[i]) * gh);
  }
  dusk::fillUnder(dl, pts, np + 1, y0 + gh, k.curve, 0.14f, 0.02f, y0);
  dusk::glowPoly(dl, pts, np + 1, k.curve, cv.d(1.8f), cv.c.dark);
  ImGui::PushFont(app().fontMono, cv.font(9.5f));
  if (sus > 0 && sus <= np) {
    const float sx = pts[sus].x;
    dusk::dashedLine(dl, ImVec2(sx, p0.y + pad), ImVec2(sx, y0 + gh), theme::withAlpha(k.curve, 0.6f), cv.d(3), cv.d(3), 1.0f);
    const std::string s = b21::fmt(e.p(envParam(art, EaLoop)) >= 0.5f ? "sustain and loop (point %.0f)" : "sustain (point %.0f)", sus);
    dl->AddText(ImVec2(sx + cv.d(5), p0.y + cv.d(4)), k.text, s.c_str());
  }
  {
    const std::string s = b21::fmt("%.2f s", view);
    const float tw = ImGui::CalcTextSize(s.c_str()).x;
    dl->AddText(ImVec2(p0.x + size.x - cv.d(8) - tw, p0.y + cv.d(4)), k.text, s.c_str());
  }
  ImGui::PopFont();
  const float lv = e.output(art);
  dl->AddLine(ImVec2(x0, y0 + gh - lv * gh), ImVec2(x0 + gw, y0 + gh - lv * gh), theme::withAlpha(k.accent, 0.7f), 1.0f);
  {  // K-538: where the envelope is in time, on its drawn line (stage k runs from point k-1 to point k)
    bool artModel = true;
    int seg = -1;
    double phi = 0;
    if (auto rt = a.builder.channelRuntime(e.owner); rt && rt->gen && envctlPosition(rt->gen.get(), art, artModel, seg, phi) && !artModel && seg >= 0 &&
                                                       seg < np) {
      double t = 0;
      for (int i = 0; i < seg; ++i) t += times[i];
      t += times[seg] * phi;
      const float dx = x0 + static_cast<float>(t / view) * gw, dy = graphpt::polylineYAt(pts, np + 1, dx, y0 + gh);
      dl->AddLine(ImVec2(dx, y0), ImVec2(dx, y0 + gh), theme::withAlpha(k.accent, 0.35f), 1.0f);
      dusk::glowDot(dl, ImVec2(dx, dy), cv.d(3.8f), k.accent, cv.c.dark);
      pui::devDotSet("envc.simplelive", ImVec2(dx, dy), pts, np + 1, true);
    }
  }
  ImGuiIO& io = ImGui::GetIO();
  int hover = -1;
  for (int i = 0; i < np; ++i)
    if (std::hypot(io.MousePos.x - pts[i + 1].x, io.MousePos.y - pts[i + 1].y) < cv.d(9)) hover = i;
  if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) u.simpleDrag = hover;
  {  // K-538 (--dev-input "sdlpt / pts / ptat envc.simple")
    pui::DevPoints dp;
    dp.x0 = x0, dp.y0 = y0, dp.x1 = x0 + gw, dp.y1 = y0 + gh, dp.span = view, dp.drag = u.simpleDrag, dp.hot = hover;
    double t = 0;
    for (int i = 0; i < np; ++i) {
      t += times[i];
      dp.pts.push_back({t, levels[i], 0.0});
      dp.at.push_back(pts[i + 1]);
    }
    pui::devPointsSet("envc.simple", dp);
  }
  for (int i = 0; i < np; ++i) {
    const bool hot = i == hover || u.simpleDrag == i;
    const float rr = cv.d(hot ? 5.5f : 4.0f);
    dl->AddCircleFilled(pts[i + 1], rr, hot ? k.curve : k.bg);
    dl->AddCircle(pts[i + 1], rr, k.curve, 16, cv.d(1.5f));
  }
  if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left) && u.simpleDrag >= 0 && e.st) {
    PluginState st = *e.st;
    double prevT = 0;
    for (int i = 0; i < u.simpleDrag; ++i) prevT += times[i];
    const double tm = (io.MousePos.x - x0) / gw * view - prevT;
    st.params[static_cast<size_t>(envPointTime(art, u.simpleDrag))] = static_cast<float>(std::clamp(tm, 0.001, 10.0));
    st.params[static_cast<size_t>(envPointLevel(art, u.simpleDrag))] = std::clamp((y0 + gh - io.MousePos.y) / gh, 0.0f, 1.0f);
    e.set(st, "edit envelope point", e.key ^ 0x454E5650ull ^ static_cast<uint64_t>(u.simpleDrag));
  }
  if (ImGui::IsItemDeactivated()) {
    u.simpleDrag = -1;
    a.doc.endGesture();
  }
  if (hover >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && ImGui::IsItemHovered()) e.setParam(envParam(art, EaSustain), hover + 1, false);
  if (ImGui::IsItemHovered()) {
    char buf[160];
    if (hover >= 0)
      std::snprintf(buf, sizeof buf, "Point %d: %.0f ms, %.0f%%   (drag; right-click: sustain here)", hover + 1, times[hover] * 1000.0, levels[hover] * 100.0);
    else
      std::snprintf(buf, sizeof buf, "Envelope: %d points, %.2f s   (drag the points)", np, total);
    a.setHint(buf);
    if (hover >= 0) dusk::graphReadout(b21::fmt("point %.0f", hover + 1.0) + b21::fmt("  %.0f ms", times[hover] * 1000.0) + b21::fmt("  %.0f%%", levels[hover] * 100.0), p0, ImVec2(p0.x + size.x, p0.y + size.y));
  }
  (void)t;
}

// The key range strip: left-click sets the lowest key, right-click the highest; keys outside are dimmed.
// Returns the key clicked (and which button) through lo / hi.
void keyRange(const Canvas& cv, App& a, const char* id, float x, float y, float w, float h, int lo, int hi, ImU32 tint, int* setLo, int* setHi) {
  const pn::Keys keys = pn::layout(x, y, w, h, kKeyLo, kKeyHi);
  const int over = pn::draw(cv, keys, id, {}, [&](int k) { return k < lo || k > hi; }, true, nullptr);
  if (a11ytree::collecting()) a11ytree::nodeFor(ImGui::GetID(id), a11y::Role::Image, i18n::tr("Key range"), pn::noteName(lo) + " - " + pn::noteName(hi));
  if (over >= 0 && ImGui::IsItemClicked(ImGuiMouseButton_Left)) *setLo = over;
  if (over >= 0 && ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) *setHi = over;
  if (over >= 0) a.setHint(pn::noteName(over) + "   (" + i18n::tr("left-click: lowest key, right-click: highest key") + ")");
  (void)tint;
}

}  // namespace

namespace {
// B2: the Engine switch on the plugin header row.
constexpr const char* kEngineHint =
    "Engine: Simple (four envelopes with an LFO each, set by parameters) or Articulators (eight articulators with point "
    "envelopes, LFOs and maps)";
pui::HeaderParts envHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  if (const PluginInfo* info = t.info(a.doc.song())) p.switchesW = pui::choiceSwitchWidth(*info, EcModel, "Engine");
  p.switches = [](App& a2, const PluginTarget& t2) { pui::choiceSwitch(a2, t2, EcModel, "Engine", kEngineHint); };
  return p;
}
const pui::HeaderPartsReg kEnvHeader(kType, envHeader);
}  // namespace

void envEditorB(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  EditTarget e = targetFor(a, t, width);
  UiState& u = ui(e.key);
  const bool artEngine = e.p(EcModel, 0) >= 0.5f;
  const float kH = artEngine ? 616.0f : 580.0f;
  ImGui::PushID(kType);
  // B2: under the plugin header the Engine switch is on its row (envHeader) and the band is left out; an
  // editor drawn alone (a device chain card) keeps its band with the switch.
  const bool hdr = pui::headerDrawn(t);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  lg::traceCanvas(cv);
  const auto& C = cv.c;
  const ImU32 fam = k401fx::familyColour(kType);
  const ImU32 lfoCol = theme::litRole(theme::role::kSnap), keyCol = theme::litRole(theme::role::kPlay), modCol = theme::litRole(theme::role::kDraw);
  if (!hdr) {
    k401fx::titleBand(a, cv, kType, kW, 280);
    static const char* eng[2] = {"Simple", "Articulators"};
    const float sw = 210, sx = kW - kM - sw;
    lg::seg(a, t, cv, EcModel, sx, 8, sw, 24, eng, 2, false, fam, false, "engine");
    lg::textRight(cv, nullptr, lg::kFLabel, sx - 10, 13, C.textDim, i18n::tr("Engine"));
    b21::hintOver(a, cv, sx, 8, sw, 24, kEngineHint);
  }
  const float W = kW - 2 * kM;
  if (artEngine) {
    const int nOut = kArts;
    for (int k = 0; k < nOut; ++k) w::pushHistory(e.key, k, e.output(k));
    EnvcModel m = envcOf(sp->data);
    u.art = std::clamp(u.art, 0, kArts - 1);
    u.part = std::clamp(u.part, 0, 6);
    float y = 54;
    // K-542/K-544: the articulator card is wide enough for its mode switch (one segmented control) and
    // "Continuous" with its whole name; Outputs and Key range give up the room.
    const float h1 = 150, ow = 200, aw = 290, mw = 140, kw = W - ow - aw - mw - 3 * kG;
    outputScopes(a, cv, e, kM, y, ow, h1, nOut, 2, u.art, fam);
    EnvcArt& art = m.arts[static_cast<size_t>(u.art)];
    ImGui::PushID(u.art);
    {  // Articulator
      const float x = kM + ow + kG;
      const std::string title = std::string(i18n::tr("Articulator")) + " " + static_cast<char>('A' + u.art);
      lg::card(cv, "articulator", x, y, aw, h1, title.c_str(), fam);
      const float cell = (aw - 2 * kIn) / 3.0f;
      auto cx = [&](int i) { return x + kIn + cell * (static_cast<float>(i) + 0.5f); };
      lg::knob(a, t, cv, artParam(u.art, AfBase), cx(0), y + 34, kKnob, "Base", cell, fam, [](double v) { return pctText(v); });
      lg::knob(a, t, cv, artParam(u.art, AfEnvAmt), cx(1), y + 34, kKnob, "Envelope", cell, fam, [](double v) { return signedPct(v); });
      lg::knob(a, t, cv, artParam(u.art, AfLfoAmt), cx(2), y + 34, kKnob, "LFO", cell, fam, [](double v) { return signedPct(v); });
      // Sum / Product is one of two: one segmented control (K-544), then Continuous [Off | On] (K-542)
      const float by = y + h1 - kIn - lg::kCtl, sw = 116.0f;
      const bool bi = art.bipolar();
      {
        static const char* const kPolLbl[2] = {"Sum \xC2\xB1", "Product"};
        static const char* const kPolHint[2] = {"Sum: envelope, LFO and maps add around the base (centre 50%)",
                                                "Product: envelope, LFO and maps multiply (neutral 100%)"};
        const ImVec2 tr[2] = {cv.p(x + kIn, by), cv.p(x + kIn + sw, by + lg::kCtl)};
        dusk::segTrack(cv, tr[0], tr[1]);
        for (int i = 0; i < 2; ++i) {
          const float sx = x + kIn + sw * 0.5f * static_cast<float>(i);
          const ImVec2 p0 = cv.p(sx, by), p1 = cv.p(sx + sw * 0.5f, by + lg::kCtl);
          ImGui::PushID(i);
          ImGui::SetCursorScreenPos(p0);
          const bool hit = ImGui::InvisibleButton("##pol", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
          gsf::live::autoItem("##pol", {}, "#option:" + std::to_string(i));  // K-482 H1: each side its option (one path each)
          a11ytree::node(a11y::Role::Radio, i18n::tr(kPolLbl[i]));
          a11ytree::states((i == 0) == bi ? a11y::state::Selected : 0);
          const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive(), chosen = (i == 0) == bi;
          dusk::segInTrack(cv, tr[0], tr[1], 2, i, chosen, hov, held, false, fam, i18n::tr(kPolLbl[i]), lg::kFBody, "envctl::polarity");
          if (hov) a.setHint(i18n::tr(kPolHint[i]));
          ImGui::PopID();
          if (hit && !chosen) {
            art.flags ^= 1;
            commit(e, m, "articulator polarity", 0);
          }
        }
        lg::geo("btn", "polarity", x + kIn, by, sw, lg::kCtl);
      }
      lg::toggle(a, t, cv, EcContinuous, x + kIn + sw + kG, by, aw - 2 * kIn - sw - kG, lg::kCtl, "Continuous", fam, false, "continuous");
    }
    {  // Key range
      const float x = kM + ow + aw + 2 * kG;
      lg::card(cv, "keyrange", x, y, kw, h1, "Key range", keyCol);
      const int lo = std::clamp(art.keyLo, 0, 127), hi = std::clamp(art.keyHi, 0, 127);
      int setLo = -1, setHi = -1;
      keyRange(cv, a, "##kb", x + kIn, y + 34, kw - 2 * kIn, 58, lo, hi, keyCol, &setLo, &setHi);
      gsf::live::item("keyRange");
      if (setLo >= 0) {
        art.keyLo = setLo;
        if (art.keyHi < setLo) art.keyHi = setLo;
        commit(e, m, "articulator key range", 0);
      }
      if (setHi >= 0) {
        art.keyHi = std::max(art.keyLo, setHi);
        commit(e, m, "articulator key range", 0);
      }
      const float by = y + h1 - kIn - lg::kCtl, bw = 80;
      const std::string keys = art.keyLo <= 0 && art.keyHi >= 127 ? std::string(i18n::tr("all keys")) : pn::noteName(art.keyLo) + " to " + pn::noteName(art.keyHi);
      dusk::readout(cv, x + kIn, by, kw - 2 * kIn - bw - kG, lg::kCtl, i18n::tr("Keys"), keys.c_str(), 0, 0, false, C.textHi);
      const bool allkeysHit = lg::button(cv, "##allkeys", x + kw - kIn - bw, by, bw, lg::kCtl, "All", false, "Every key triggers this articulator"); gsf::live::item("allKeys"); if (allkeysHit) {
        art.keyLo = 0, art.keyHi = 256;
        commit(e, m, "articulator key range", 0);
      }
    }
    {  // Mod X / Y
      const float x = kM + W - mw;
      lg::card(cv, "mod", x, y, mw, h1, "Mod", modCol);
      const float cell = (mw - 2 * kIn) / 2.0f;
      lg::knob(a, t, cv, EcModX, x + kIn + cell * 0.5f, y + 34, kKnob, "Mod X", cell, modCol, [](double v) { return pctText(v); });
      lg::knob(a, t, cv, EcModY, x + kIn + cell * 1.5f, y + 34, kKnob, "Mod Y", cell, modCol, [](double v) { return pctText(v); });
      lg::text(cv, nullptr, lg::kFCap + 0.5f, x + kIn, y + h1 - kIn - 14, C.textFaint, i18n::tr("inputs of the maps"));
    }
    y += h1 + kG;
    // Part tabs.
    {
      // K-544 (batch 5): the seven parts are one choice, so one track (they were buttons 6 px apart); a part in use keeps
      // its dot, the chosen one is the soft tint of its colour
      const ImVec2 ta = cv.p(kM, y), tb = cv.p(kM + W, y + lg::kCtl);
      dusk::segTrack(cv, ta, tb);
      const float tw = (tb.x - ta.x) / 7.0f;
      for (int pt = 0; pt < 7; ++pt) {
        const flart::Record& r = partRecord(art, pt);
        bool used;
        if (pt < 2) used = r.on();
        else {
          used = false;
          const double neutral = art.bipolar() ? 0.5 : 1.0;
          for (const auto& p : r.pts) used = used || p.value != neutral;
        }
        const std::string label = std::string(i18n::tr(kParts[pt])) + (used ? "  \xE2\x80\xA2" : "");
        ImGui::PushID(pt + 40);
        ImGui::SetCursorScreenPos(ImVec2(ta.x + tw * static_cast<float>(pt), ta.y));
        const bool partHit = ImGui::InvisibleButton("##part", ImVec2(tw, tb.y - ta.y));
        gsf::live::item(("part[#option:" + std::to_string(pt) + "]").c_str());
        a11ytree::node(a11y::Role::Tab, i18n::tr(kParts[pt]));
        a11ytree::states(pt == u.part ? a11y::state::Selected : 0);
        const bool phov = ImGui::IsItemHovered();
        if (phov && used) a.setHint(i18n::tr("This part is in use (the dot)"));
        dusk::segInTrack(cv, ta, tb, 7, pt, pt == u.part, phov, ImGui::IsItemActive(), false, pt == 1 ? lfoCol : fam, label.c_str(), lg::kFBody,
                         "envctl::part");
        if (partHit) u.part = pt;
        ImGui::PopID();
      }
      y += lg::kCtl + kG;
    }
    {  // the point editor
      const float gh = 232;
      lg::card(cv, "graph", kM, y, W, gh);
      const auto pw = dusk::well(cv, kM + 10, y + 10, W - 20, gh - 20);
      pointEditor(cv, e, m, u, pw.first, ImVec2(pw.second.x - pw.first.x, pw.second.y - pw.first.y), lookOf(cv, u.part == 1 ? lfoCol : fam),
                  u.part == 1 ? 0.5 : (art.bipolar() ? 0.5 : 0.0));
      y += gh + kG;
    }
    {  // the part's settings
      const float h = kH - kM - y, ix = kM + kIn;
      flart::Record& r = partRecord(art, u.part);
      const float br = y + 38, bw = 130;
      if (u.part == 0) {
        const float bw = switchColW(cv, {"Enabled", "Tempo time"}, 130);
        lg::card(cv, "settings", kM, y, W, h, "Envelope", fam, i18n::tr("right-click a point: shape, sustain, loop, decay start"));
        const bool enHit = switchRow(cv, "##en", ix, br, bw, lg::kCtl, "Enabled", r.on(), fam, "This articulator's envelope runs on each note"); gsf::live::item("enabled"); if (enHit)
          r.enabled = r.on() ? 0 : -1, commit(e, m, "Enabled", 0);
        const bool ttHit = switchRow(cv, "##tt", ix, br + lg::kCtl + 8, bw, lg::kCtl, "Tempo time", (r.flags & flart::kTempoTime) != 0, fam,  "Point times in beats (else in units of 0.5 s)"); gsf::live::item("tempoTime"); if (ttHit)
          r.flags ^= flart::kTempoTime, commit(e, m, "Tempo time", 0);
        const float cell = 75, kx = ix + bw + 16;
        lg::knob(a, t, cv, artParam(u.art, AfAttack), kx + cell * 0.5f, y + 32, kKnob, "Attack", cell, fam, [](double v) { return b21::fmt("%.2fx", v); });
        lg::knob(a, t, cv, artParam(u.art, AfDecay), kx + cell * 1.5f, y + 32, kKnob, "Decay", cell, fam, [](double v) { return b21::fmt("%.2fx", v); });
        lg::knob(a, t, cv, artParam(u.art, AfSustain), kx + cell * 2.5f, y + 32, kKnob, "Sustain", cell, fam, [](double v) { return signedPct(v); });
        lg::knob(a, t, cv, artParam(u.art, AfRelease), kx + cell * 3.5f, y + 32, kKnob, "Release", cell, fam, [](double v) { return b21::fmt("%.2fx", v); });
        const float nx = kx + 4 * cell + 24;
        // the note on the knob captions' grid: its second line on their names' baseline, its third on their values', its
        // first one caption pitch above (clear of the Enabled row), so each of its lines is level with the texts beside it
        const auto capBase = [&](ImFont* f, float px, float top) { return theme::baselineOf(f, px, top); };
        const float lTop = cv.p(0, y + 32 + kKnob + 4.0f).y;  // lg::knob: its name's top, its value 15 below
        const float nameBase = capBase(app().fontRegular ? app().fontRegular : ImGui::GetFont(), cv.font(lg::kFLabel), lTop);
        const float valBase = capBase(app().fontMono ? app().fontMono : ImGui::GetFont(), cv.font(lg::kFValue), lTop + cv.d(15.0f));
        const float pitch = valBase - nameBase;
        const auto noteLine = [&](float base, const char* s) {
          ImGui::PushFont(nullptr, cv.font(lg::kFCap + 0.5f));
          cv.dl->AddText(ImVec2(cv.p(nx, 0).x, std::round(base - theme::baselineOf(ImGui::GetFont(), cv.font(lg::kFCap + 0.5f), 0.0f))), C.textFaint, s);
          ImGui::PopFont();
        };
        noteLine(nameBase - pitch, i18n::tr("Scalers multiply the attack, decay / loop and release"));
        noteLine(nameBase, i18n::tr("segments; sustain moves the decay target and the"));
        noteLine(valBase, i18n::tr("loop levels."));
      } else if (u.part == 1) {
        const float bw = switchColW(cv, {"Enabled", "Tempo time"}, 130), bw2 = switchColW(cv, {"Global phase", "Frozen"}, 130),
                    bw3 = switchColW(cv, {"Bipolar bend"}, 130);
        lg::card(cv, "settings", kM, y, W, h, "LFO", lfoCol, i18n::tr("the curve above is the LFO's amplitude (50% = none)"));
        if (switchRow(cv, "##en", ix, br, bw, lg::kCtl, "Enabled", r.on(), lfoCol, "This articulator's LFO runs")) r.enabled = r.on() ? 0 : -1, commit(e, m, "Enabled", 0);
        if (switchRow(cv, "##tt", ix, br + lg::kCtl + 8, bw, lg::kCtl, "Tempo time", (r.flags & flart::kTempoTime) != 0, lfoCol, "The speed in cycles per beat"))
          r.flags ^= flart::kTempoTime, commit(e, m, "Tempo time", 0);
        const float x2 = ix + bw + 8;
        if (switchRow(cv, "##gp", x2, br, bw2, lg::kCtl, "Global phase", (r.flags & flart::kShared) != 0, lfoCol, "Every note shares one LFO phase"))
          r.flags ^= flart::kShared, commit(e, m, "Global phase", 0);
        if (switchRow(cv, "##fr", x2, br + lg::kCtl + 8, bw2, lg::kCtl, "Frozen", (r.flags & flart::kFrozen) != 0, lfoCol, "The LFO holds its value"))
          r.flags ^= flart::kFrozen, commit(e, m, "Frozen", 0);
        const float x3 = x2 + bw2 + 8;
        if (switchRow(cv, "##bb", x3, br, bw3, lg::kCtl, "Bipolar bend", (r.flags & flart::kBipolarTen) != 0, lfoCol, "Bend shapes both halves of the wave"))
          r.flags ^= flart::kBipolarTen, commit(e, m, "Bipolar bend", 0);
        const float cell = 75, kx = x3 + bw3 + 16;
        lg::knob(a, t, cv, artParam(u.art, AfLfoSpeed), kx + cell * 0.5f, y + 32, kKnob, "Speed", cell, lfoCol, [](double v) { return pctText(v); });
        lg::knob(a, t, cv, artParam(u.art, AfLfoTension), kx + cell * 1.5f, y + 32, kKnob, "Bend", cell, lfoCol, [](double v) { return signedPct(v); });
        lg::knob(a, t, cv, artParam(u.art, AfLfoSkew), kx + cell * 2.5f, y + 32, kKnob, "Skew", cell, lfoCol, [](double v) { return signedPct(v); });
        lg::knob(a, t, cv, artParam(u.art, AfLfoPw), kx + cell * 3.5f, y + 32, kKnob, "Width", cell, lfoCol, [](double v) { return pctText(v); });
        const int speed = static_cast<int>(std::lround(e.p(artParam(u.art, AfLfoSpeed), 0.624f) * 65536.0));
        const double rate = flart::lfoRate(speed);
        const std::string rs = (r.flags & flart::kTempoTime) ? b21::fmt("%.3f / beat", rate) : b21::fmt("%.3f Hz", rate * 2.0);
        const float rx = kx + 4 * cell + 16;
        dusk::readout(cv, rx, br, kM + W - kIn - rx, lg::kCtl, i18n::tr("Rate"), rs.c_str(), 0, 0, false, lfoCol);
      } else {
        lg::card(cv, "settings", kM, y, W, h, "Map", fam);
        const std::string s = std::string(i18n::tr("Input:")) + " " + i18n::tr(kInputs[u.part - 2]) + ", 0 to 1 across.  " + i18n::tr("Neutral level:") + " " +
                              (art.bipolar() ? "50%" : "100%") + ".";
        lg::text(cv, nullptr, lg::kFBody, ix, br + 6, C.textDim, s.c_str());
        if (lg::button(cv, "##reset", ix, br + lg::kCtl + 8, bw, lg::kCtl, "Reset", false, "Back to a flat map at the neutral level")) {
          r = flart::defaultMap(art.bipolar() ? 0.5 : 1.0);
          commit(e, m, "reset articulator map", 0);
        }
      }
    }
    ImGui::PopID();
  } else {
    // ---------------------------------------------------------------- Simple engine
    for (int k = 0; k < kEnvArts; ++k) w::pushHistory(e.key, k, e.output(k));
    int& art = u.simpleArt;
    art = std::clamp(art, 0, kEnvArts - 1);
    float y = 54;
    const float h1 = 150, ow = 222, aw = 300, kw = W - ow - aw - 2 * kG;
    outputScopes(a, cv, e, kM, y, ow, h1, kEnvArts, 2, art, fam);
    ImGui::PushID(art + 100);
    {
      const float x = kM + ow + kG;
      const std::string title = std::string(i18n::tr("Envelope")) + " " + static_cast<char>('A' + art);
      lg::card(cv, "envelope", x, y, aw, h1, title.c_str(), fam);
      const float cell = (aw - 2 * kIn) / 4.0f;
      auto cx = [&](int i) { return x + kIn + cell * (static_cast<float>(i) + 0.5f); };
      lg::knob(a, t, cv, envParam(art, EaBase), cx(0), y + 34, kKnob, "Base", cell, fam, [](double v) { return pctText(v); });
      lg::knob(a, t, cv, envParam(art, EaEnvAmt), cx(1), y + 34, kKnob, "Envelope", cell, fam, [](double v) { return signedPct(v); });
      lg::knob(a, t, cv, envParam(art, EaLfoAmt), cx(2), y + 34, kKnob, "LFO", cell, fam, [](double v) { return signedPct(v); });
      lg::knob(a, t, cv, envParam(art, EaVelAmt), cx(3), y + 34, kKnob, "Velocity", cell, fam, [](double v) { return pctText(v); });
      const float by = y + h1 - kIn - lg::kCtl, bw = (aw - 2 * kIn - kG) / 2.0f;
      static const char* md[2] = {"Sum", "Product"};
      lg::seg(a, t, cv, envParam(art, EaMode), x + kIn, by, bw, lg::kCtl, md, 2, false, fam, false, "mode");
      lg::toggle(a, t, cv, envParam(art, EaRetrig), x + kIn + bw + kG, by, bw, lg::kCtl, "Retrigger", fam, false, "retrigger");
    }
    {
      const float x = kM + ow + aw + 2 * kG;
      lg::card(cv, "keyrange", x, y, kw, h1, "Key range", keyCol, i18n::tr("left-click low, right-click high"));
      const int lo = e.ip(envParam(art, EaKeyLow)), hi = e.ip(envParam(art, EaKeyHigh), 127);
      int setLo = -1, setHi = -1;
      keyRange(cv, a, "##kb", x + kIn, y + 34, kw - 2 * kIn, 58, lo, hi, keyCol, &setLo, &setHi);
      if (setLo >= 0) e.setParam(envParam(art, EaKeyLow), setLo, false);
      if (setHi >= 0) e.setParam(envParam(art, EaKeyHigh), setHi, false);
      const float by = y + h1 - kIn - lg::kCtl, q = (kw - 2 * kIn - 2 * kG) / 3.0f;
      auto note = [](double v) { return pn::noteName(static_cast<int>(std::lround(v))); };
      lg::valueBar(a, t, cv, envParam(art, EaKeyLow), x + kIn, by, q, lg::kCtl, "Low", keyCol, note);
      lg::valueBar(a, t, cv, envParam(art, EaKeyHigh), x + kIn + q + kG, by, q, lg::kCtl, "High", keyCol, note);
      lg::toggle(a, t, cv, EcContinuous, x + kIn + 2 * (q + kG), by, q, lg::kCtl, "Continuous", keyCol, false, "continuous");
    }
    y += h1 + kG;
    {
      const float gh = 218;  // leaves the cards below room for their two rows and the usual margin
      lg::card(cv, "graph", kM, y, W, gh);
      const auto pw = dusk::well(cv, kM + 10, y + 10, W - 20, gh - 20);
      simpleGraph(cv, a, t, e, u, art, pw.first, ImVec2(pw.second.x - pw.first.x, pw.second.y - pw.first.y), lookOf(cv, fam));
      y += gh + kG;
    }
    {
      const float h = kH - kM - y, hw = (W - kG) / 2.0f, ix = kM + kIn, q = (hw - 2 * kIn - 2 * kG) / 3.0f, cy = y + 34, ry = cy + 18;
      auto caption = [&](float x, float yy, const char* s) { lg::text(cv, app().fontBold, lg::kFCap, x, yy, C.textDim, lg::upper(i18n::tr(s)).c_str()); };
      lg::card(cv, "envset", kM, y, hw, h, "Envelope", fam);
      const int np = std::clamp(e.ip(envParam(art, EaNumPoints), 4), 2, kEnvPoints);
      caption(ix, cy, "Points");
      if (lg::button(cv, "##less", ix, ry, lg::kCtl, lg::kCtl, "-", false, "One point fewer") && np > 2) e.setParam(envParam(art, EaNumPoints), np - 1, false);
      lg::field(cv, "##np", ix + lg::kCtl + 8, ry, q - 2 * lg::kCtl - 16, lg::kCtl, b21::fmt("%.0f", np).c_str(), false);
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Status, i18n::tr("Points"), std::to_string(np));  // K-475
      if (lg::button(cv, "##more", ix + q - lg::kCtl, ry, lg::kCtl, lg::kCtl, "+", false, "One point more") && np < kEnvPoints)
        e.setParam(envParam(art, EaNumPoints), np + 1, false);
      caption(ix + q + kG, cy, "Sustain");
      lg::combo(a, t, cv, envParam(art, EaSustain), ix + q + kG, ry, q, lg::kCtl, "");
      caption(ix + 2 * (q + kG), cy, "Loop");
      lg::toggle(a, t, cv, envParam(art, EaLoop), ix + 2 * (q + kG), ry, q, lg::kCtl, "To sustain", fam, false, "loop");
      const float lx = kM + hw + kG, lix = lx + kIn, sw = 2 * q + kG;
      lg::card(cv, "lfoset", lx, y, hw, h, "LFO", lfoCol);
      static const char* shapes[5] = {"Sine", "Tri", "Square", "Saw", "Rnd"};
      caption(lix, cy, "Shape");
      lg::seg(a, t, cv, envParam(art, EaLfoShape), lix, ry, sw, lg::kCtl, shapes, 5, false, lfoCol, false, "shape", 10.5f);
      const bool sync = e.p(envParam(art, EaLfoSync), 1) >= 0.5f;
      caption(lix + sw + kG, cy, sync ? "Length" : "Rate");
      if (sync) lg::combo(a, t, cv, envParam(art, EaLfoSyncRate), lix + sw + kG, ry, q, lg::kCtl, "");
      else lg::valueBar(a, t, cv, envParam(art, EaLfoRate), lix + sw + kG, ry, q, lg::kCtl, "", lfoCol, [](double v) { return b21::fmt("%.2f Hz", v); });
      const float r2 = ry + lg::kCtl + 8;
      lg::toggle(a, t, cv, envParam(art, EaLfoSync), lix, r2, q, lg::kCtl, "Tempo sync", lfoCol, false, "sync");
      lg::valueBar(a, t, cv, envParam(art, EaLfoDelay), lix + q + kG, r2, hw - 2 * kIn - q - kG, lg::kCtl, "Delay", lfoCol,
                   [](double v) { return b21::fmt("%.2f s", v); });
    }
    ImGui::PopID();
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::modulation
