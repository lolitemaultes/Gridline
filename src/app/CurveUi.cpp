// Gridline - 0.7.9: response curves on mapping rows (see CurveUi.h).
#include "CurveUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include "../core/I18n.h"
#include "../core/Lfo.h"
#include "../core/Macros.h"
#include "App.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "LfoUi.h"
#include "Theme.h"
#include "TrackerLook.h"
#include "Widgets.h"

namespace gl::curveui {

using theme::pal;
using i18n::tr;

namespace {

constexpr float kBodyW = 300;          // the popover's content
constexpr float kTileH = 26, kTileGap = 2;
constexpr float kBigH = 120, kEditorH = 150;

bool trackerLook() { return layoutui::active() == layout::Preset::Tracker; }
float fsLabel() { return std::min(theme::kFontLabel, ImGui::GetFontSize()); }
float textW(ImFont* f, float size, const char* s) { return f->CalcTextSizeA(size, 1e9f, 0, s).x; }

// Dev: what the last frames drew.
struct DevRow {
  std::string place;
  uint64_t key = 0;
  ImVec2 mn, mx;
  ModCurve curve = ModCurve::Linear;
  int frame = -1;
};
std::vector<DevRow> gRows;
struct DevPop {
  int frame = -1;
  uint64_t key = 0;
  std::vector<std::pair<ModCurve, ImVec2>> tiles;
  ImVec2 setting0, setting1, big0, big1;
  bool drawn = false;
};
DevPop gPop;
int gRowsFrame = -1;
void devRow(const char* place, uint64_t key, ImVec2 mn, ImVec2 mx, ModCurve c) {
  const int f = ImGui::GetFrameCount();
  if (gRowsFrame != f) gRows.clear(), gRowsFrame = f;
  gRows.push_back({place ? place : "", key, mn, mx, c, f});
}

std::string gRevealPlace;  // "curve reveal macro": scroll the next row drawn there into view
void devReveal(const Options& o) {
  if (gRevealPlace.empty() || !o.place || gRevealPlace != o.place) return;
  gRevealPlace.clear();
  ImGui::SetScrollHereY(0.5f);
}

// A drag on the large picture: the bend it started from and where.
uint64_t gBendKey = 0;
float gBendStart = 0, gBendY0 = 0;

std::string popupId(uint64_t key) {
  char b[48];
  std::snprintf(b, sizeof b, "##curvepop%016llx", static_cast<unsigned long long>(key));
  return b;
}

void openPopup(uint64_t key, ImVec2 mn, ImVec2 mx) {
  ImGui::OpenPopup(popupId(key).c_str());
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const bool right = mn.x > vp->WorkPos.x + vp->WorkSize.x * 0.5f;
  const bool up = mx.y > vp->WorkPos.y + vp->WorkSize.y * 0.55f;
  ImGui::SetNextWindowPos(ImVec2(right ? mx.x : mn.x, up ? mn.y - 4 : mx.y + 4), ImGuiCond_Always, ImVec2(right ? 1.0f : 0.0f, up ? 1.0f : 0.0f));
}

void popup(App& a, uint64_t key, ModCurve c, const CurveShape& s, double input, const Commit& commit, const Options& o) {
  if (!ImGui::BeginPopup(popupId(key).c_str())) return;
  body(a, key, c, s, input, commit, o);
  ImGui::EndPopup();
}

}  // namespace

const std::vector<ModCurve>& pickerOrder(bool formula) {
  static const std::vector<ModCurve> plain = {ModCurve::Linear, ModCurve::Inverted, ModCurve::Log, ModCurve::InvLog, ModCurve::Exp,
                                              ModCurve::SCurve, ModCurve::Steps, ModCurve::Switch, ModCurve::FirstHalf, ModCurve::LastHalf,
                                              ModCurve::DeadZone, ModCurve::Drawn};
  static const std::vector<ModCurve> withFormula = [] {
    std::vector<ModCurve> v = plain;
    v.push_back(ModCurve::Formula);
    return v;
  }();
  return formula ? withFormula : plain;
}

void preview(ImDrawList* dl, ImVec2 mn, ImVec2 mx, ModCurve c, const CurveShape& s, double input, ImU32 colour, bool lit, bool tracker) {
  const auto& P = pal();
  const ImU32 col = colour ? colour : P.accent;
  const float w = mx.x - mn.x, h = mx.y - mn.y;
  const float pad = std::clamp(std::floor(std::min(w, h) * 0.14f), 2.0f, 8.0f);
  const float x0 = mn.x + pad, x1 = mx.x - pad, y0 = mx.y - pad, y1 = mn.y + pad;
  dl->AddRectFilled(mn, mx, P.field, tracker ? 0.0f : 3.0f);
  if (tracker) trackerview::bevelBox(dl, mn, mx, true);
  else dl->AddRect(mn, mx, lit ? P.lineStrong : P.line, 3.0f);
  auto at = [&](double x) { return ImVec2(x0 + (x1 - x0) * static_cast<float>(x), y0 + (y1 - y0) * static_cast<float>(applyModCurve(c, x, s))); };
  if (c == ModCurve::Formula) {  // its text is the caller's: a mark instead of a line
    const char* f = "f(x)";
    const float fs = std::min(fsLabel(), h - 4);
    ImFont* font = ImGui::GetFont();
    dl->AddText(font, fs, ImVec2(std::round((mn.x + mx.x - textW(font, fs, f)) * 0.5f), std::round((mn.y + mx.y - fs) * 0.5f)),
                lit ? theme::lit(col) : P.textDim, f);
    return;
  }
  if (lit) dl->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), theme::withAlpha(P.text, 0.10f));
  const int n = std::clamp(static_cast<int>(w * 1.5f), 24, 400);
  ImVec2 pts[401];
  for (int i = 0; i <= n; ++i) pts[i] = at(static_cast<double>(i) / n);
  if (lit)
    for (int i = 0; i < n; ++i) dl->AddQuadFilled(ImVec2(pts[i].x, y0), pts[i], pts[i + 1], ImVec2(pts[i + 1].x, y0), theme::withAlpha(col, 0.12f));
  const ImU32 lc = lit ? col : theme::withAlpha(P.textDim, 0.85f);
  dl->AddPolyline(pts, n + 1, lc, ImDrawFlags_None, h >= 60 ? 1.8f : 1.3f);
  if (input >= 0) {
    const ImVec2 d = at(std::clamp(input, 0.0, 1.0));
    const float r = h >= 60 ? 4.0f : lit ? 2.6f : 2.0f;
    if (h >= 60) dl->AddLine(ImVec2(d.x, mn.y + 1), ImVec2(d.x, mx.y - 1), theme::withAlpha(col, 0.30f));
    dl->AddCircleFilled(d, r, lit ? col : P.text, 12);
    if (h >= 60) dl->AddCircle(d, r, P.surface950, 12, 1.0f);
  }
}

void chip(App& a, const char* id, uint64_t key, ModCurve c, const CurveShape& s, double input, ImVec2 size, const Commit& commit,
          const Options& o) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::PushID(id);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const ImVec2 q(p.x + size.x, p.y + size.y);
  const bool clicked = ImGui::InvisibleButton("##chip", size);
  const bool hov = ImGui::IsItemHovered();
  const bool open = ImGui::IsPopupOpen(popupId(key).c_str());
  const bool lit = hov || open;
  const bool tl = trackerLook();
  dl->AddRectFilled(p, q, hov ? theme::mix(P.field, P.text, 0.06f) : P.field, tl ? 0.0f : 4.0f);
  if (tl) trackerview::bevelBox(dl, p, q, true);
  else dl->AddRect(p, q, lit ? P.lineStrong : P.line, 4.0f);
  // The picture at the left, the curve's name after it.
  const float ph = std::max(8.0f, size.y - 8), pw = std::floor(ph * 1.6f);
  const ImVec2 pm(p.x + 4, p.y + 4), px(p.x + 4 + pw, p.y + 4 + ph);
  preview(dl, pm, px, c, s, input, o.colour, lit, false);
  const std::string name = tr(modCurveLabel(c, s).c_str());
  const float fs = theme::kFontCaption;
  const float tx = px.x + 8, room = q.x - 8 - tx;
  if (room > 12)
    theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(tx, std::round(p.y + (size.y - fs) * 0.5f) - 1), room, lit ? P.text : P.textDim, name.c_str());
  if (hov) ui::Hint("How the source's travel maps onto the control: click to pick a curve, set its steps or bend, or draw one");
  devReveal(o);
  if (clicked) openPopup(key, p, q);
  devRow(o.place, key, p, q, c);
  popup(a, key, c, s, input, commit, o);
  ImGui::PopID();
}

bool miniPreview(App& a, const char* id, uint64_t key, ModCurve c, const CurveShape& s, double input, ImVec2 p, ImVec2 size,
                 const Commit& commit, const Options& o) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::PushID(id);
  ImGui::SetCursorScreenPos(p);
  const ImVec2 q(p.x + size.x, p.y + size.y);
  const bool clicked = ImGui::InvisibleButton("##mini", size);
  const bool hov = ImGui::IsItemHovered();
  const bool open = ImGui::IsPopupOpen(popupId(key).c_str());
  preview(dl, p, q, c, s, input, o.colour, hov || open, trackerLook());
  if (hov) {
    const std::string tip = std::string(tr("Curve")) + ": " + tr(modCurveLabel(c, s).c_str()) + "  (" + tr("click to change") + ")";
    ui::Hint(tip);
  }
  devReveal(o);
  if (clicked) openPopup(key, p, q);
  devRow(o.place, key, p, q, c);
  popup(a, key, c, s, input, commit, o);
  ImGui::PopID();
  return hov;
}

void body(App& a, uint64_t key, ModCurve c, const CurveShape& s, double input, const Commit& commit, const Options& o) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImFont* font = ImGui::GetFont();
  const bool tl = trackerLook();
  const ImVec2 o0 = ImGui::GetCursorScreenPos();
  const float x0 = o0.x, x1 = o0.x + kBodyW;
  float y = o0.y;
  gPop = DevPop{};
  gPop.frame = ImGui::GetFrameCount();
  gPop.key = key;
  dl->AddText(font, fsLabel(), ImVec2(x0, y), P.textDim, tr("Curve"));
  y += fsLabel() + 8;
  // The curves, two columns of small pictures with their names.
  const std::vector<ModCurve>& order = pickerOrder(o.formula);
  const float colW = std::floor((kBodyW - 8) * 0.5f);
  for (size_t i = 0; i < order.size(); ++i) {
    const ModCurve k = order[i];
    const float tx = x0 + static_cast<float>(i % 2) * (colW + 8), ty = y + static_cast<float>(i / 2) * (kTileH + kTileGap);
    const ImVec2 t0(tx, ty), t1(tx + colW, ty + kTileH);
    ImGui::SetCursorScreenPos(t0);
    ImGui::PushID(static_cast<int>(k));
    const bool click = ImGui::InvisibleButton("##tile", ImVec2(colW, kTileH));
    const bool hov = ImGui::IsItemHovered();
    ImGui::PopID();
    const bool on = k == c;
    if (on) {
      dl->AddRectFilled(t0, t1, theme::withAlpha(P.accent, 0.13f), tl ? 0.0f : 4.0f);
      dl->AddRect(t0, t1, P.accent, tl ? 0.0f : 4.0f);
    } else if (hov) {
      dl->AddRectFilled(t0, t1, theme::withAlpha(P.text, 0.06f), tl ? 0.0f : 4.0f);
    }
    const ImVec2 pm(tx + 5, ty + 4), px(tx + 5 + 30, ty + kTileH - 4);
    preview(dl, pm, px, k, s, -1, o.colour, on || hov, false);
    const char* nm = tr(modCurveName(k));
    theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption, ImVec2(px.x + 8, std::round(ty + (kTileH - theme::kFontCaption) * 0.5f) - 1),
                        t1.x - 6 - (px.x + 8), on ? theme::lit(P.accent) : hov ? P.text : P.textDim, nm);
    gPop.tiles.emplace_back(k, ImVec2((t0.x + t1.x) * 0.5f, (t0.y + t1.y) * 0.5f));
    if (click && !on && commit) {
      const ModCurve was = c;
      const CurveShape wasShape = s;
      commit("change curve", [k, was, wasShape](ModCurve& cc, CurveShape& sh) {
        if (k == ModCurve::Drawn && sh.points.empty()) sh.points = curvePointsFrom(was, wasShape);
        cc = k;
      }, 0);
    }
  }
  y += static_cast<float>((order.size() + 1) / 2) * (kTileH + kTileGap) + 6;
  dl->AddLine(ImVec2(x0, std::round(y) + 0.5f), ImVec2(x1, std::round(y) + 0.5f), theme::withAlpha(P.line, 0.9f));
  y += 10;
  // The chosen curve's setting.
  const float labelW = 64, rowH = ImGui::GetFrameHeight();
  auto rowLabel = [&](const char* t) {
    dl->AddText(font, theme::kFontCaption, ImVec2(x0, std::round(y + (rowH - theme::kFontCaption) * 0.5f) - 1), P.textDim, tr(t));
  };
  gPop.setting0 = ImVec2(x0 + labelW, y);
  gPop.setting1 = ImVec2(x1, y + rowH);
  if (c == ModCurve::Steps) {
    rowLabel(i18n::N_("Steps"));
    int n = std::clamp(s.steps, kCurveMinSteps, kCurveMaxSteps);
    ImGui::SetCursorScreenPos(ImVec2(x0 + labelW, y));
    ImGui::SetNextItemWidth(kBodyW - labelW);
    if (ImGui::SliderInt("##steps", &n, kCurveMinSteps, kCurveMaxSteps, i18n::pluralForm(n, "%d value", "%d values"), ImGuiSliderFlags_AlwaysClamp) && commit)
      commit("set curve steps", [n](ModCurve&, CurveShape& sh) { sh.steps = n; }, key ^ 0x5354455053ull);
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    ui::Hint("How many even values the control can take, as on hardware with fixed settings");
    y += rowH + 10;
  } else if (c == ModCurve::Exp || c == ModCurve::SCurve) {
    rowLabel(i18n::N_("Bend"));
    float b = std::clamp(s.bend, -1.0f, 1.0f) * 100.0f;
    ImGui::SetCursorScreenPos(ImVec2(x0 + labelW, y));
    ImGui::SetNextItemWidth(kBodyW - labelW);
    if (ImGui::SliderFloat("##bend", &b, -100.0f, 100.0f, "%+.0f%%", ImGuiSliderFlags_AlwaysClamp) && commit)
      commit("bend curve", [b](ModCurve&, CurveShape& sh) { sh.bend = b / 100.0f; }, key ^ 0x42454E44ull);
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    ui::Hint(c == ModCurve::Exp ? "Above 0 the control rises late, below 0 early (or drag the picture up and down)"
                                : "Above 0 the middle is steep and the ends flat, below 0 the other way (or drag the picture)");
    y += rowH + 10;
  } else if (c == ModCurve::Drawn) {
    y += lfoui::curvePointTools(a, key, s.points, x0, x1, y, [&commit](const char* label, std::vector<LfoPoint> pts) {
      if (commit) commit(label, [pts](ModCurve& cc, CurveShape& sh) { cc = ModCurve::Drawn, sh.points = pts; }, 0);
    });
    y += 10;
  } else {
    gPop.setting0 = gPop.setting1 = ImVec2(-1, -1);
  }
  // The large picture (a drag bends Exponential and S curve), or the drawn curve's editor.
  const ImVec2 b0(x0, y), b1(x1, y + (c == ModCurve::Drawn ? kEditorH : kBigH));
  gPop.big0 = b0, gPop.big1 = b1;
  gPop.drawn = c == ModCurve::Drawn;
  if (c == ModCurve::Drawn) {
    lfoui::curvePointEditor(a, key, s.points, o.colour ? o.colour : P.accent, b0, b1, input, [&commit](const char* label, std::vector<LfoPoint> pts) {
      if (commit) commit(label, [pts](ModCurve& cc, CurveShape& sh) { cc = ModCurve::Drawn, sh.points = pts; }, 0);
    });
  } else {
    ImGui::SetCursorScreenPos(b0);
    ImGui::InvisibleButton("##big", ImVec2(b1.x - b0.x, b1.y - b0.y));
    const bool bendable = c == ModCurve::Exp || c == ModCurve::SCurve;
    const bool hov = ImGui::IsItemHovered();
    if (bendable) {
      if (ImGui::IsItemActivated()) gBendKey = key, gBendStart = s.bend, gBendY0 = ImGui::GetIO().MousePos.y;
      if (ImGui::IsItemActive() && gBendKey == key && commit) {
        const float nb = std::clamp(gBendStart + (ImGui::GetIO().MousePos.y - gBendY0) / 100.0f, -1.0f, 1.0f);
        if (nb != s.bend) commit("bend curve", [nb](ModCurve&, CurveShape& sh) { sh.bend = nb; }, key ^ 0x42454E44ull);
      }
      if (ImGui::IsItemDeactivated()) a.doc.endGesture(), gBendKey = 0;
      if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
      if (hov) ui::Hint("Drag down to bend the curve one way, up the other");
    }
    preview(dl, b0, b1, c, s, input, o.colour, true, tl);
  }
  // The axes' words, quiet, inside the picture's corners.
  if (c != ModCurve::Drawn && c != ModCurve::Formula) {
    ImFont* mono = a.fontMono ? a.fontMono : font;
    const float fs = theme::kFontLabel;
    dl->AddText(mono, fs, ImVec2(b1.x - 8 - textW(mono, fs, tr("SOURCE")), b1.y - fs - 6), P.textFaint, tr("SOURCE"));
    dl->AddText(mono, fs, ImVec2(b0.x + 8, b0.y + 6), P.textFaint, tr("CONTROL"));
  }
  y = b1.y;
  ImGui::SetCursorScreenPos(o0);
  ImGui::Dummy(ImVec2(kBodyW, y - o0.y + 2));
}

double linkInput(App& a, const ModLink& l) {
  const Song& s = a.doc.song();
  double u = -1;
  if (l.sourceSlot == kLayerMacroSlot) {
    double v = 0;
    if (a.builder.modulatedValue(layerMacroParam(l.sourceOwner, l.sourceOutput), v)) u = v;
    else if (const LayerMacro* m = macro::find(s, l.sourceOwner, l.sourceOutput)) u = m->value;
  } else if (l.isLfo()) {
    const SongLfo* L = s.lfo(l.sourceOwner);
    const auto rt = a.builder.lfoRuntime(l.sourceOwner);
    if (L && rt) {
      const float v = rt->display.load(std::memory_order_relaxed);
      u = L->unipolar ? v : (static_cast<double>(v) + 1.0) * 0.5;
    }
  } else {
    u = a.builder.controllerOutput(l.sourceOwner, l.sourceSlot, l.sourceOutput);
  }
  if (u < 0 || !std::isfinite(u)) return -1;
  u = std::clamp(u, 0.0, 1.0);
  return l.invert ? 1.0 - u : u;
}

void devCommand(App& a, const std::vector<std::string>& args, int frame) {
  const Song& s = a.doc.song();
  if (args.size() >= 2 && args[0] == "reveal") {
    gRevealPlace = args[1];
    std::printf("[curve] frame %d revealing %s\n", frame, args[1].c_str());
    std::fflush(stdout);
    return;
  }
  std::printf("[curve] frame %d undo %zu rows %zu\n", frame, a.doc.history().position(), gRows.size());
  for (const DevRow& r : gRows)
    std::printf("[curve]   row %s key %llu box %.0f %.0f %.0f %.0f curve %s drawn %d\n", r.place.c_str(), static_cast<unsigned long long>(r.key),
                r.mn.x, r.mn.y, r.mx.x, r.mx.y, modCurveName(r.curve), r.frame);
  if (gPop.frame >= 0 && ImGui::GetFrameCount() - gPop.frame <= 2) {
    std::printf("[curve]   popover key %llu setting %.0f %.0f %.0f %.0f big %.0f %.0f %.0f %.0f drawn %d\n", static_cast<unsigned long long>(gPop.key),
                gPop.setting0.x, gPop.setting0.y, gPop.setting1.x, gPop.setting1.y, gPop.big0.x, gPop.big0.y, gPop.big1.x, gPop.big1.y,
                gPop.drawn ? 1 : 0);
    for (const auto& t : gPop.tiles)
      std::printf("[curve]   tile %d %s at %.0f %.0f\n", static_cast<int>(t.first), modCurveName(t.first), t.second.x, t.second.y);
  } else {
    std::printf("[curve]   popover closed\n");
  }
  ImVec2 e0, e1;
  int sel = -1;
  lfoui::curveEditorRect(e0, e1, sel);
  std::printf("[curve]   editor %.0f %.0f %.0f %.0f selected %d\n", e0.x, e0.y, e1.x, e1.y, sel);
  const bool links = args.empty() || args[0] == "links";
  if (links) {
    for (const auto& l : s.modLinks)
      std::printf("[curve]   modlink %s -> %u.%u curve %s steps %d bend %.3f points %zu\n", l.isLfo() ? "lfo" : l.sourceSlot == kLayerMacroSlot ? "macro" : "controller",
                  static_cast<unsigned>(l.owner), static_cast<unsigned>(l.index), modCurveName(l.curve), l.curveShape.steps,
                  static_cast<double>(l.curveShape.bend), l.curveShape.points.size());
    for (const auto& l : s.links)
      std::printf("[curve]   midilink cc %d -> %u.%u curve %s steps %d bend %.3f points %zu\n", l.cc, static_cast<unsigned>(l.owner),
                  static_cast<unsigned>(l.index), modCurveName(l.curve), l.curveShape.steps, static_cast<double>(l.curveShape.bend),
                  l.curveShape.points.size());
  }
  std::fflush(stdout);
}

}  // namespace gl::curveui
