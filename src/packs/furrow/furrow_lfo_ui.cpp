// Gridline - K-541 Furrow: its four LFOs in the window - the row of tiles under every page (drag one onto a knob to link
// it), the rings round the knobs they move, and the page with an LFO's shape and everything it moves.
// The shape's picture is the table that plays (lfo::buildTable).
#include <algorithm>
#include <cmath>
#include <iterator>
#include "../../core/Lfo.h"
#include "furrow_ui.h"

namespace gl::packs::furrow {

namespace {

constexpr float kA0 = 2.35619449f, kA1 = 7.06858347f;  // a knob's way, as ui::Knob draws it
const char* const kRestarts[] = {"Free", "Song", i18n::N_("On hits"), i18n::N_("MIDI notes")};
const char* const kPlays[] = {"Loop", "Once"};

int links(const Page& p, int lfo) { return static_cast<int>(std::count_if(p.v.mod.links.begin(), p.v.mod.links.end(), [&](const ModLink& k) { return k.lfo == lfo; })); }

// Every edit of shapes and links: one undo step (`merge`: the frames of one drag).
void keep(const Page& p, ModData m, const char* label, bool merge = false) {
  const PluginState* now = p.t.state(p.a.doc.song());
  if (!now) return;
  PluginState st = *now;
  st.data = writeMod(m);
  if (st.data == now->data) return;
  (void)merge;  // (drags are gestures of their canvas: one step whatever they set)
  gl::setPluginState(p.a, p.t, st, label);
  p.v.mod = std::move(m), p.v.text = st.data;
}

void addLink(const Page& p, int lfo, int k) {
  ModData m = p.v.mod;
  if (!canLink(lfo, k) || m.links.size() >= static_cast<size_t>(kMaxLinks)) return;
  int top = 0;
  for (const ModLink& l : m.links) {
    if (l.lfo == lfo && l.param == k) return;
    top = std::max(top, l.id);
  }
  ModLink l;
  l.id = top + 1, l.lfo = lfo, l.param = k;
  m.links.push_back(l);
  keep(p, std::move(m), "Link an LFO");
}

std::vector<LfoPoint> pointsOf(const Page& p, int lfo) {
  const auto& pts = p.v.mod.points[static_cast<size_t>(lfo)];
  return pts.empty() ? lfo::pointsFromShape(SongLfo{}) : pts;  // (no points: a sine)
}
void shapeOf(const Page& p, int lfo, lfo::DrawnTable& out) {
  const auto& pts = p.v.mod.points[static_cast<size_t>(lfo)];
  if (pts.empty()) {
    for (int i = 0; i < lfo::kTableSize; ++i) out[static_cast<size_t>(i)] = lfo::shapeValue(LfoShape::Sine, static_cast<double>(i) / lfo::kTableSize, 0, 0.5f, 1, 1, nullptr);
    return;
  }
  SongLfo l;
  l.shape = LfoShape::Drawn, l.points = pts;
  lfo::buildTable(l, out);
}

// "1/4", "1/8 T", "1.00 Hz": how long a cycle is.
std::string rateText(const Page& p, int lfo) {
  if (!p.on(lfoParam(lfo, LfClock))) return p.bind(lfoParam(lfo, LfRate)).text(p.a.doc.song());
  static const char* const kFeel[] = {"", " D", " T"};
  return std::string(lfo::kRateNames[std::clamp(static_cast<int>(p.get(lfoParam(lfo, LfNote))), 0, lfo::kRateCount - 1)]) + kFeel[std::clamp(static_cast<int>(p.get(lfoParam(lfo, LfFeel))), 0, 2)];
}

// How an LFO runs, in one line: "1/4 · Loop".
std::string runText(const Page& p, int lfo) { return rateText(p, lfo) + " \xC2\xB7 " + tr(kPlays[p.on(lfoParam(lfo, LfPlay)) ? 1 : 0]); }

// A place in the cycle, in the song's lengths: "0", "1/16", "3/8", "1 1/2"; or in ms.
std::string placeText(const Page& p, int lfo, int quarter) {
  char s[64];
  if (!p.on(lfoParam(lfo, LfClock))) {
    const double ms = 250.0 * quarter / std::max(0.001, p.get(lfoParam(lfo, LfRate)));
    std::snprintf(s, sizeof s, ms >= 1000 ? "%.2f s" : ms >= 100 || ms == 0 ? "%.0f ms" : "%.1f ms", ms >= 1000 ? ms / 1000 : ms);
    return quarter ? s : "0";
  }
  const double whole = lfo::rateBeats(static_cast<int>(p.get(lfoParam(lfo, LfNote))), static_cast<int>(p.get(lfoParam(lfo, LfFeel)))) / 4 * quarter / 4;
  int num = static_cast<int>(std::lround(whole * 1536)), den = 1536;
  for (const int f : {2, 3})
    while (num % f == 0 && den % f == 0) num /= f, den /= f;
  if (num == 0) return "0";
  if (den == 1) std::snprintf(s, sizeof s, "%d", num);
  else if (num > den) std::snprintf(s, sizeof s, "%d %d/%d", num / den, num % den, den);
  else std::snprintf(s, sizeof s, "%d/%d", num, den);
  return s;
}

// What a link moves, by the name on its knob, with its section where the name alone could be another's.
std::string targetName(const Page& p, int k) {
  switch (k) {
    case FwFiCutoff: return std::string(tr("Cutoff")) + " (" + tr("Filter") + ")";
    default: return tr(p.info.params[static_cast<size_t>(k)].name.c_str());
  }
}

std::string between(const Page& p, const ModLink& l, int decimals = 2) {
  const ParamDesc& d = p.info.params[static_cast<size_t>(l.param)];
  const double n = d.toNormalized(p.get(l.param)), am = static_cast<double>(l.amount);
  double lo = l.up ? n : n - std::fabs(am), hi = l.up ? n + am : n + std::fabs(am);
  if (lo > hi) std::swap(lo, hi);
  if (l.param == FwOffset) return offsetRange(d.fromNormalized(std::clamp(lo, 0.0, 1.0)), d.fromNormalized(std::clamp(hi, 0.0, 1.0)), tr("Wet"), tr("Dry"), decimals);
  std::string a = valueText(p, l.param, d.fromNormalized(std::clamp(lo, 0.0, 1.0))), b = valueText(p, l.param, d.fromNormalized(std::clamp(hi, 0.0, 1.0)));
  // The unit once when both have it.
  const size_t ua = a.rfind(' '), ub = b.rfind(' ');
  if (ua != std::string::npos && ub != std::string::npos && a.substr(ua) == b.substr(ub)) a.erase(ua);
  return a + " \xE2\x80\x93 " + b;
}

void wave(const Page& p, int lfo, const Box& b, float thick) {
  lfo::DrawnTable t{};
  shapeOf(p, lfo, t);
  constexpr int kN = 96;
  ImVec2 line[kN + 1];
  for (int i = 0; i <= kN; ++i) line[i] = ImVec2(p.o.x + b.x + b.w * static_cast<float>(i) / kN, p.o.y + b.y + b.h * 0.5f * (1 - t[static_cast<size_t>(i == kN ? 0 : i * lfo::kTableSize / kN)]));
  p.dl->AddPolyline(line, kN + 1, lfoColour(lfo), 0, thick);
  if (p.v.alive && p.v.live.lfoAt[lfo] >= 0) {  // where it is now
    const auto at = static_cast<float>(p.v.live.lfoAt[lfo]);
    p.dl->AddCircleFilled(ImVec2(p.o.x + b.x + b.w * at, p.o.y + b.y + b.h * 0.5f * (1 - t[static_cast<size_t>(at * lfo::kTableSize) % lfo::kTableSize])), 2.5f, theme::pal().text);
  }
}

void linkMenu(const Page& p, int lfo) {
  if (ImGui::MenuItem(tr("Edit its shape"))) p.v.lfo = lfo, p.v.editing = true, p.v.point = -1;
  if (ImGui::BeginMenu(tr("Moves"))) {
    for (int k = 0; k < FwParamCount; ++k) {
      if (!canLink(lfo, k)) continue;
      const auto it = std::find_if(p.v.mod.links.begin(), p.v.mod.links.end(), [&](const ModLink& l) { return l.lfo == lfo && l.param == k; });
      const bool on = it != p.v.mod.links.end();
      if (ImGui::MenuItem((targetName(p, k) + "##" + std::to_string(k)).c_str(), nullptr, on)) {
        if (on) {
          ModData m = p.v.mod;
          m.links.erase(m.links.begin() + (it - p.v.mod.links.begin()));
          keep(p, std::move(m), "Unlink an LFO");
        } else {
          addLink(p, lfo, k);
        }
        break;
      }
    }
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(tr("On"), nullptr, p.on(lfoParam(lfo, LfOn)))) p.bind(lfoParam(lfo, LfOn)).flip(p.a.doc);
}

// A tile that can be clicked and dragged: chosen, or flying to a knob. `open`: a click on it opens the shape too.
bool tile(const Page& p, int lfo, const Box& b, bool chosen) {
  const auto& P = theme::pal();
  const ImVec2 a(p.o.x + b.x, p.o.y + b.y), c(p.o.x + b.r(), p.o.y + b.b());
  ImGui::PushID(lfo);
  ImGui::SetCursorScreenPos(a);
  const bool click = ImGui::InvisibleButton("##lfo", ImVec2(b.w, b.h), ImGuiButtonFlags_EnableNav);
  gsf::live::item(("lfo" + std::to_string(lfo + 1)).c_str());
  a11ytree::node(a11y::Role::Button, "LFO " + std::to_string(lfo + 1), runText(p, lfo));
  a11ytree::states(chosen ? a11y::state::Selected : 0);
  const bool over = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  if (over) p.a.setHint(tr("Click to choose this LFO, drag it onto a knob to link it, right-click for more"));
  if (held && !p.v.editing && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) p.v.flying = lfo;
  if (over && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) p.v.editing = true;
  // The chosen one: a soft tint of its own colour.
  p.dl->AddRectFilled(a, c, chosen ? theme::onTint(P, lfoColour(lfo), P.dark ? theme::trackFill(P) : P.paper) : over ? theme::mix(theme::trackFill(P), P.text, 0.05f) | IM_COL32_A_MASK : theme::trackFill(P), theme::radius() + 1);
  p.dl->AddRect(a, c, P.line, theme::radius() + 1);
  ui::FocusRing();
  if (ImGui::BeginPopupContextItem("##menu")) linkMenu(p, lfo), ImGui::EndPopup();
  if (click && p.v.flying < 0) p.v.lfo = lfo, p.v.point = -1;
  ImGui::PopID();
  return click;
}

// ---- the shape ----
struct Shape {
  static constexpr float kIn = 10;
  float w, h;
  float x(double v) const { return kIn + static_cast<float>(v) * (w - 2 * kIn); }
  float y(double v) const { return kIn + static_cast<float>(0.5 - 0.5 * v) * (h - 2 * kIn); }
  double vx(float at) const { return std::clamp(static_cast<double>((at - kIn) / (w - 2 * kIn)), 0.0, 1.0); }
  double vy(float at) const { return std::clamp(1 - 2 * static_cast<double>((at - kIn) / (h - 2 * kIn)), -1.0, 1.0); }
};
std::array<int, 2> gridOf(const Page& p, int lfo) {
  std::array<int, 2> g = p.v.mod.grid[static_cast<size_t>(lfo)];
  if (g[0] < 1) g[0] = 16;
  if (g[1] < 1) g[1] = 4;
  return g;
}

void shape(const Page& p, const Box& b) {
  const auto& P = theme::pal();
  View& v = p.v;
  const int me = v.lfo;
  const ImU32 col = lfoColour(me);
  p.dl->AddRectFilled(ImVec2(p.o.x + b.x, p.o.y + b.y), ImVec2(p.o.x + b.r(), p.o.y + b.b()), P.well, theme::radius());
  gsf::Canvas c("shape", p.rect(b), "an LFO's shape: click to add a point, drag points and lines, right-click for more");
  a11ytree::node(a11y::Role::Image, "LFO " + std::to_string(me + 1));
  ImDrawList* dl = c.drawList();
  const Shape s{b.w, b.h};
  const auto grid = gridOf(p, me);
  auto line = [&](float x0, float y0, float x1, float y1, float strength) { dl->AddLine(c.toScreen({std::round(x0), std::round(y0)}), c.toScreen({std::round(x1), std::round(y1)}), theme::withAlpha(P.text, strength)); };
  for (int i = 0; i <= grid[0]; ++i) line(s.x(static_cast<double>(i) / grid[0]), 0, s.x(static_cast<double>(i) / grid[0]), b.h, i * 4 % grid[0] == 0 ? 0.14f : 0.06f);
  for (int i = 0; i <= grid[1]; ++i) line(0, s.y(1 - 2.0 * i / grid[1]), b.w, s.y(1 - 2.0 * i / grid[1]), i * 2 == grid[1] ? 0.2f : 0.1f);

  std::vector<LfoPoint> pts = pointsOf(p, me);
  std::stable_sort(pts.begin(), pts.end(), [](const LfoPoint& q, const LfoPoint& r) { return q.x < r.x; });
  const int n = static_cast<int>(pts.size());
  lfo::DrawnTable t{};
  shapeOf(p, me, t);
  auto value = [&](double x) { return static_cast<double>(t[static_cast<size_t>(std::clamp(static_cast<int>(x * lfo::kTableSize), 0, lfo::kTableSize - 1))]); };
  {  // the curve that plays
    constexpr int kN = 256;
    ImVec2 at[kN + 1];
    const float floor = c.toScreen({0, s.y(-1)}).y;
    for (int i = 0; i <= kN; ++i) at[i] = c.toScreen({s.x(static_cast<double>(i) / kN), s.y(value(static_cast<double>(i) / kN))});
    under(dl, at, kN + 1, floor, theme::withAlpha(col, 0.14f));
    dl->AddPolyline(at, kN + 1, col, 0, 1.8f);
  }
  if (v.alive && v.live.lfoAt[me] >= 0) {
    const float px = std::round(s.x(v.live.lfoAt[me]));
    dl->AddRectFilled(c.toScreen({px, 0}), c.toScreen({px + 1, b.h}), P.text);
  }

  // Handles: a dot on every point, a small one in the middle of every bendable line.
  auto store = [&](std::vector<LfoPoint> q, const char* label) {
    ModData m = v.mod;
    m.points[static_cast<size_t>(me)] = std::move(q);
    keep(p, std::move(m), label);
  };
  const ImVec2 m = c.mouse();
  auto near2 = [&](float x, float y, float r) { return (m.x - x) * (m.x - x) + (m.y - y) * (m.y - y) <= r * r; };
  int over = -1, bend = -1;
  for (int i = 0; i < n; ++i) {
    const auto& q = pts[static_cast<size_t>(i)];
    const float x = s.x(static_cast<double>(q.x)), y = s.y(static_cast<double>(q.y));
    c.hit(("point[#n:" + std::to_string(i + 1) + "]").c_str(), ImVec2(x - 7, y - 7), ImVec2(x + 7, y + 7));
    if (c.hovered() && near2(x, y, 8)) over = i;
  }
  for (int i = 0; i < n && over < 0; ++i) {
    const auto& q = pts[static_cast<size_t>(i)];
    if (q.kind != kLfoPointCurve || i + 1 >= n) continue;
    const double mid = 0.5 * static_cast<double>(q.x + pts[static_cast<size_t>(i + 1)].x);
    const float x = s.x(mid), y = s.y(value(mid));
    dl->AddCircleFilled(c.toScreen({x, y}), 2.5f, theme::withAlpha(col, 0.8f));
    if (c.hovered() && near2(x, y, 7)) bend = i;
  }
  for (int i = 0; i < n; ++i) {
    const auto& q = pts[static_cast<size_t>(i)];
    const ImVec2 at = c.toScreen({s.x(static_cast<double>(q.x)), s.y(static_cast<double>(q.y))});
    dl->AddCircleFilled(at, i == v.point || i == over ? 5.5f : 4.5f, i == v.point ? col : P.well);
    dl->AddCircle(at, i == v.point || i == over ? 5.5f : 4.5f, col, 0, 1.6f);
  }
  if (c.hovered()) p.a.setHint(tr(over >= 0 ? i18n::N_("Drag this point; double-click removes it, right-click changes the line after it") : bend >= 0 ? i18n::N_("Drag up or down to bend this line") : "Click to add a point"));

  if (c.doubleClicked() && over >= 0 && n > 1) {
    pts.erase(pts.begin() + over);
    v.point = -1, v.grip = 0;
    store(std::move(pts), "Remove a point");
  } else if (c.pressed()) {
    v.grip = 0;
    if (over >= 0) v.point = over, v.grip = 1 + over;
    else if (bend >= 0) v.grip = -1 - bend;
    else if (n < kLfoMaxPoints) {
      LfoPoint q;
      q.x = static_cast<float>(s.vx(m.x)), q.y = static_cast<float>(s.vy(m.y));
      if (v.snap) q.x = lfo::snapX(q.x, grid[0]), q.y = static_cast<float>(std::round((static_cast<double>(q.y) + 1) / 2 * grid[1]) / grid[1] * 2 - 1);
      const auto at = std::find_if(pts.begin(), pts.end(), [&](const LfoPoint& o) { return o.x >= q.x - 1e-4f; });
      const int i = static_cast<int>(at - pts.begin());
      if (at != pts.end() && std::fabs(at->x - q.x) < 1e-4f) at->y = q.y;  // (one point at a place)
      else pts.insert(at, q);
      v.point = i, v.grip = 1 + i;
      store(std::move(pts), "Add a point");
    }
  } else if (c.active() && c.dragging() && v.grip > 0 && v.grip <= n) {
    const size_t i = static_cast<size_t>(v.grip - 1);
    LfoPoint& q = pts[i];
    const float lo = i ? pts[i - 1].x + 1.0f / lfo::kTableSize : 0, hi = i + 1 < pts.size() ? pts[i + 1].x - 1.0f / lfo::kTableSize : 1;
    q.x = static_cast<float>(s.vx(m.x)), q.y = static_cast<float>(s.vy(m.y));
    if (v.snap && !ImGui::GetIO().KeyShift) q.x = lfo::snapX(q.x, grid[0]), q.y = static_cast<float>(std::round((static_cast<double>(q.y) + 1) / 2 * grid[1]) / grid[1] * 2 - 1);
    q.x = gl::clampSafe(q.x, std::min(lo, hi), std::max(lo, hi));
    store(std::move(pts), "Move a point");
  } else if (c.active() && c.dragging() && v.grip < 0 && -1 - v.grip < n) {
    const size_t i = static_cast<size_t>(-1 - v.grip), next = (i + 1) % pts.size();
    const float up = pts[next].y >= pts[i].y ? 1.0f : -1.0f;
    pts[i].curve = std::clamp(pts[i].curve + up * c.dragDelta().y * 0.012f, -1.0f, 1.0f);
    store(std::move(pts), "Bend a line");
  }
  if (!c.active()) v.grip = 0;
  c.gesture(p.a.doc, "Edit an LFO's shape");

  if (c.pressed(1)) v.point = over;
  if (c.beginMenu()) {
    if (v.point >= 0 && v.point < n) {
      static const std::pair<const char*, uint8_t> kKinds[] = {{"Straight", kLfoPointCurve}, {C_("curve shape", "Smooth"), kLfoPointSmooth}, {"Step", kLfoPointStep}};
      ImGui::TextDisabled("%s", tr("The line after this point"));
      for (const auto& [name, kind] : kKinds)
        if (ImGui::MenuItem(tr(name), nullptr, pts[static_cast<size_t>(v.point)].kind == kind)) {
          pts[static_cast<size_t>(v.point)].kind = kind, pts[static_cast<size_t>(v.point)].curve = 0;
          store(pts, "Change a line");
        }
      ImGui::Separator();
      if (ImGui::MenuItem(tr("Remove the point"), nullptr, false, n > 1)) {
        pts.erase(pts.begin() + v.point), v.point = -1;
        store(pts, "Remove a point");
      }
    } else {
      if (ImGui::MenuItem(tr("Turn upside down"))) store(lfo::invertPoints(pts), "Turn a shape upside down");
      if (ImGui::MenuItem(tr("Mirror left to right"))) store(lfo::flipPoints(pts), "Mirror a shape");
    }
    c.endMenu();
  }
}

std::vector<LfoPoint> gCopied;  // Copy and Paste, between the LFOs of every open Furrow
bool gHasCopy = false;

void tools(const Page& p, const std::vector<Box>& at) {
  const int me = p.v.lfo;
  auto set = [&](std::vector<LfoPoint> pts, const char* label) {
    ModData m = p.v.mod;
    m.points[static_cast<size_t>(me)] = std::move(pts);
    p.v.point = -1;
    keep(p, std::move(m), label);
  };
  auto built = [](LfoShape s) {
    SongLfo l;
    l.shape = s;
    return lfo::pointsFromShape(l);
  };
  if (press(p, "sine", at[0], tr("Sine"), i18n::N_("The shape becomes a sine"))) set({}, "Sine");
  if (press(p, "triangle", at[1], tr("Triangle"), i18n::N_("The shape becomes a triangle"))) set(built(LfoShape::Triangle), "Triangle");
  if (press(p, "ramp", at[2], tr("Ramp"), i18n::N_("The shape becomes a ramp"))) set(built(LfoShape::SawUp), "Ramp");
  if (press(p, "square", at[3], tr("Square"), i18n::N_("The shape becomes a square"))) set(built(LfoShape::Square), "Square");
  if (press(p, "steps", at[4], tr("Steps"), i18n::N_("The shape as steps, one for every column of the grid"))) {
    lfo::DrawnTable t{};
    shapeOf(p, me, t);
    const int n = std::min(gridOf(p, me)[0], 32);
    std::vector<LfoPoint> pts;
    for (int i = 0; i < n; ++i) pts.push_back({static_cast<float>(i) / static_cast<float>(n), t[static_cast<size_t>((2 * i + 1) * lfo::kTableSize / (2 * n))], 0, kLfoPointStep});
    set(std::move(pts), "Steps");
  }
  if (press(p, "clear", at[5], tr("Clear"), i18n::N_("A flat line to draw on"))) set(lfo::clearPoints(), "Clear a shape");
}

// The amount of a link: a bar from the middle, dragged left or right.
void amount(const Page& p, const Box& b, size_t row) {
  const auto& P = theme::pal();
  const ModLink l = p.v.mod.links[row];
  gsf::Canvas c("amount", p.rect(b), "how far the LFO moves this: drag left or right");
  c.hit("bar", ImVec2(0, 0), ImVec2(b.w, b.h));
  char how[16];
  std::snprintf(how, sizeof how, "%+.0f%%, ", 100 * static_cast<double>(l.amount));
  a11ytree::node(a11y::Role::Slider, std::string(tr("Amount")) + ": " + targetName(p, l.param), how + between(p, l));
  const float mid = std::round(b.w * 0.5f), cy = std::round(b.h * 0.5f), x = mid + l.amount * (b.w * 0.5f - 1);
  ImDrawList* dl = c.drawList();
  dl->AddRectFilled(c.toScreen({0, cy - 2}), c.toScreen({b.w, cy + 2}), theme::withAlpha(P.text, 0.16f), 2);
  dl->AddRectFilled(c.toScreen({std::min(mid, x), cy - 2}), c.toScreen({std::max(mid, x), cy + 2}), lfoColour(l.lfo), 2);
  dl->AddRectFilled(c.toScreen({mid, cy - 6}), c.toScreen({mid + 1, cy + 6}), P.textDim);
  if (c.hovered()) p.a.setHint(tr("Drag: how far this moves. Double-click: 25%"));
  auto put = [&](float v) {
    ModData m = p.v.mod;
    m.links[row].amount = std::clamp(v, -1.0f, 1.0f);
    keep(p, std::move(m), "Link amount");
  };
  if (c.doubleClicked()) put(0.25f);
  else if (c.active() && c.dragging()) put(l.amount + c.dragDelta().x / (b.w * 0.5f) * (ImGui::GetIO().KeyShift ? 0.1f : 1.0f));
  c.gesture(p.a.doc, "Link amount");
}

void targets(const Page& p, const Box& b, bool wide) {
  const auto& P = theme::pal();
  const float x0 = b.x + 2 * size::kPad, unit = b.w - 3 * size::kPad;
  const float amountX = std::floor(x0 + unit * (wide ? 0.2f : 0.17f)), amountW = std::floor(unit * (wide ? 0.28f : 0.19f)), moves = std::floor(x0 + unit * (wide ? 0.56f : 0.47f)), kind = std::floor(x0 + unit * (wide ? 0.76f : 0.73f));
  words(p, b.x + size::kPad, b.y + 8, tr("Modulation targets"), P.text, 0, size::kTitle, p.a.fontBold);
  int found = 0;
  const float y0 = b.y + 22;
  const std::pair<float, const char*> kHeads[] = {{x0, "Target"}, {amountX, "Amount"}, {moves, i18n::N_("Moves between")}, {kind, "Shape"}};
  if (links(p, p.v.lfo) == 0) {
    words(p, x0, y0 + 24, tr("Nothing yet. Close this page and drag the LFO onto a knob."), P.textDim);
    return;
  }
  for (const auto& [x, name] : kHeads) words(p, x, y0 + 10, tr(name), P.textDim);
  ImGui::SetCursorScreenPos(ImVec2(p.o.x + b.x + size::kPad, p.o.y + y0 + 22));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::BeginChild("##targets", ImVec2(b.w - 2 * size::kPad, b.b() - y0 - 22 - size::kPad + 2), 0, 0);
  ImGui::PopStyleVar();
  Page q = p;  // the rows scroll with their list
  q.dl = ImGui::GetWindowDrawList();
  q.o = ImVec2(ImGui::GetCursorScreenPos().x - b.x - size::kPad, ImGui::GetCursorScreenPos().y);
  constexpr float kRowH = 28, kStep = 30;
  int gone = -1;
  for (size_t i = 0; i < p.v.mod.links.size(); ++i) {
    const ModLink l = p.v.mod.links[i];
    if (l.lfo != p.v.lfo) continue;
    const float y = static_cast<float>(found) * kStep, cy = y + kRowH * 0.5f;
    const gsf::live::Scope scope(("link[#link:" + std::to_string(l.id) + "]").c_str());
    ImGui::PushID(l.id);
    if (found % 2 == 0) q.dl->AddRectFilled(ImVec2(q.o.x + b.x + size::kPad, q.o.y + y), ImVec2(q.o.x + b.r() - size::kPad, q.o.y + y + kRowH), theme::trackFill(P), theme::radius());
    words(q, x0, cy, targetName(q, l.param).c_str(), P.text);
    amount(q, {amountX, y, amountW, kRowH}, i);
    char s[16];
    std::snprintf(s, sizeof s, "%+.0f%%", 100 * static_cast<double>(p.v.mod.links[i].amount));
    words(q, moves - 2 * size::kPad, cy, s, P.textDim, 1, size::kText, p.a.fontMono);
    std::string range = between(q, p.v.mod.links[i]);
    for (int decimals = 1; decimals >= 0 && moves + textW(range.c_str(), size::kText, p.a.fontMono) > kind - 2 * size::kGap; --decimals) range = between(q, p.v.mod.links[i], decimals);
    words(q, moves, cy, range.c_str(), P.textDim, 0, size::kText, p.a.fontMono);
    // Both ways | Up only
    const char* both = tr("Both ways");
    const char* up = tr("Up only");
    ImGui::SetCursorScreenPos(ImVec2(q.o.x + kind - size::kGap, q.o.y + y + 3));
    const float sw = std::ceil(std::max(textW(both), textW(up))) + 2 * size::kGap + 14;
    if (ImGui::InvisibleButton("##way", ImVec2(sw, size::kControl), ImGuiButtonFlags_EnableNav)) {
      ModData m = p.v.mod;
      m.links[i].up = !m.links[i].up;
      keep(p, std::move(m), "Link shape");
    }
    gsf::live::item("way");
    a11ytree::node(a11y::Role::Button, targetName(q, l.param) + ": " + tr(l.up ? "Up only" : "Both ways"));
    const bool over = ImGui::IsItemHovered();
    if (over) p.a.setHint(tr("Both ways: round the knob's value. Up only: from the knob's value up. Click to change"));
    ui::FocusRing();
    words(q, kind, cy, l.up ? up : both, over ? P.text : P.textDim);
    icons::draw(q.dl, "chevrons-up-down", ImVec2(q.o.x + kind + sw - size::kGap - 8, q.o.y + cy), 11, P.textFaint);
    const float cx = b.r() - size::kPad - 18;
    ImGui::SetCursorScreenPos(ImVec2(q.o.x + cx - 11, q.o.y + cy - 11));
    if (ImGui::InvisibleButton("##gone", ImVec2(22, 22), ImGuiButtonFlags_EnableNav)) gone = static_cast<int>(i);
    gsf::live::item("remove");
    a11ytree::node(a11y::Role::Button, std::string(tr("Remove this link")) + ": " + targetName(q, l.param));
    if (ImGui::IsItemHovered()) p.a.setHint(tr("Remove this link"));
    ui::FocusRing();
    icons::draw(q.dl, "x", ImVec2(q.o.x + cx, q.o.y + cy), 13, ImGui::IsItemHovered() ? P.text : P.textDim);
    ImGui::PopID();
    ++found;
  }
  ImGui::SetCursorScreenPos(ImVec2(q.o.x + b.x + size::kPad, q.o.y + static_cast<float>(found) * kStep - 2));
  ImGui::Dummy(ImVec2(1, 1));
  ImGui::EndChild();
  if (gone >= 0) {
    ModData m = p.v.mod;
    m.links.erase(m.links.begin() + gone);
    keep(p, std::move(m), "Unlink an LFO");
  }
}

void clockList(const Page& p, const Box& b) {
  const int clock = lfoParam(p.v.lfo, LfClock), feel = lfoParam(p.v.lfo, LfFeel);
  const bool note = p.on(clock);
  static const char* const kFeels[] = {"Straight", "Dotted", i18n::N_("Triplet")};
  list(p, "clock", b, tr("Clock"), note ? tr(kFeels[std::clamp(static_cast<int>(p.get(feel)), 0, 2)]) : "Hz", i18n::N_("Clock: a free rate in Hz, or note lengths of the song"), [&] {
    if (ImGui::MenuItem(tr("Hz"), nullptr, !note)) p.a.doc.setParam(p.t.pid(clock), 0, false);
    ImGui::Separator();
    ImGui::TextDisabled("%s", tr("Note"));
    for (int i = 0; i < 3; ++i)
      if (ImGui::MenuItem(tr(kFeels[i]), nullptr, note && static_cast<int>(p.get(feel)) == i)) {
        const gsf::UndoGroup one(p.a.doc, "Clock");
        p.a.doc.setParam(p.t.pid(clock), 1, false), p.a.doc.setParam(p.t.pid(feel), i, false);
      }
  });
}

}  // namespace

void links(const Page& p, int k, float x, float cy, float r, const char* name) {
  const auto& P = theme::pal();
  View& v = p.v;
  const ImVec2 c(p.o.x + x, p.o.y + cy);
  float ring = r + 3.5f;
  int shown = 0;
  for (const ModLink& l : v.mod.links) {
    if (l.param != k || !p.on(lfoParam(l.lfo, LfOn)) || shown == 3) continue;
    const ParamDesc& d = p.info.params[static_cast<size_t>(k)];
    const double n = d.toNormalized(p.get(k)), am = static_cast<double>(l.amount);
    auto angle = [&](double at) { return kA0 + static_cast<float>(std::clamp(at, 0.0, 1.0)) * (kA1 - kA0); };
    const float a = angle(l.up ? n : n - std::fabs(am)), b = angle(l.up ? n + am : n + std::fabs(am));
    p.dl->PathArcTo(c, ring, std::min(a, b), std::max(a, b), 32);
    p.dl->PathStroke(lfoColour(l.lfo), 2.0f, 0);
    if (v.alive && v.live.lfoAt[l.lfo] >= 0) {
      const float now = angle(n + am * (l.up ? 0.5 * (v.live.lfoOut[l.lfo] + 1) : v.live.lfoOut[l.lfo]));
      p.dl->AddCircleFilled(ImVec2(c.x + ring * std::cos(now), c.y + ring * std::sin(now)), 2.4f, P.text);
    }
    ring += 3.0f, ++shown;
  }
  if (v.flying < 0 || !canLink(v.flying, k)) return;
  const ImVec2 m = ImGui::GetIO().MousePos;
  const bool over = std::fabs(m.x - c.x) <= r + 8 && m.y >= c.y - r - 6 && m.y <= c.y + size::kValue + 6;
  p.dl->AddCircle(c, r + 4, theme::withAlpha(lfoColour(v.flying), over ? 1.0f : 0.45f), 0, over ? 2.5f : 1.5f);
  if (over) {
    char s[160];
    std::snprintf(s, sizeof s, tr("Let go: LFO %d moves %s"), v.flying + 1, name);  // count-ok: the LFO's number, no count
    v.over2 = k, p.a.setHint(s);
  }
}

void readLinks(const Page& p) {
  if (const PluginState* st = p.t.state(p.a.doc.song()); st && st->data != p.v.text) p.v.text = st->data, p.v.mod = readMod(st->data);
  p.v.alive = look(p, p.v.live);
  p.v.over2 = -1;
}

void lfoStrip(const Page& p, float w, float y) {
  const gsf::live::Scope scope("lfos");
  const auto& P = theme::pal();
  View& v = p.v;
  card(p, {0, y, w, kStrip}, "");
  const bool wide = w >= size::kWide;
  const float ew = std::max(88.0f, std::ceil(textW(tr("Edit shapes"))) + 2 * size::kPad), h = kStrip - 2 * size::kPad, top = y + size::kPad;
  const float tw = std::floor((w - 2 * size::kPad - ew - 4 * size::kGap) / 4);
  for (int i = 0; i < kLfos; ++i) {
    const Box b{size::kPad + static_cast<float>(i) * (tw + size::kGap), top, tw, h};
    tile(p, i, b, v.lfo == i);
    const bool on = p.on(lfoParam(i, LfOn));
    const int n = links(p, i);
    icons::draw(p.dl, "grip-dots", ImVec2(p.o.x + b.x + 12, p.o.y + b.y + h * 0.5f), 13, P.textFaint);
    const float x = b.x + 24;
    p.dl->AddCircleFilled(ImVec2(p.o.x + x + 4, p.o.y + b.y + 13), 4, lfoColour(i));
    words(p, x + 14, b.y + 13, ("LFO " + std::to_string(i + 1)).c_str(), on && n ? P.text : P.textDim, 0, size::kTitle, p.a.fontBold);
    const Box g = wide ? Box{b.r() - 8 - 60, b.y + 8, 60, h - 16} : Box{x, b.y + 26, b.r() - 8 - x, h - 34};
    p.dl->AddRectFilled(ImVec2(p.o.x + g.x, p.o.y + g.y), ImVec2(p.o.x + g.r(), p.o.y + g.b()), P.well, theme::radius());
    wave(p, i, {g.x + 5, g.y + 6, g.w - 10, g.h - 12}, 1.7f);
    if (wide) {
      std::string run = runText(p, i);  // (no room for both, as "4 bars T" in Japanese: the rate alone; Loop or Once is in the editor)
      if (x + textW(run.c_str(), size::kText, p.a.fontMono) > g.x - 3) run = rateText(p, i);
      words(p, x, b.y + 30, run.c_str(), P.textDim, 0, size::kText, p.a.fontMono);
      char s[96];
      if (!on) std::snprintf(s, sizeof s, "%s", tr("Off"));
      else if (n == 0) std::snprintf(s, sizeof s, "%s", tr("No targets"));
      else std::snprintf(s, sizeof s, "%s", i18n::plural(n, "%d target", "%d targets").c_str());
      words(p, x, b.y + 47, s, n && on ? P.textDim : P.textFaint);
    }
  }
  const Box e{w - size::kPad - ew, top, ew, h};
  if (press(p, "edit", e, "", i18n::N_("The chosen LFO's shape, and everything it moves"))) v.editing = true, v.point = -1;
  a11ytree::node(a11y::Role::Button, tr("Edit shapes"));
  icons::draw(p.dl, "chevron-up", ImVec2(p.o.x + e.x + ew * 0.5f, p.o.y + top + 17), 13, P.textDim);
  words(p, e.x + ew * 0.5f, top + 37, tr("Edit shapes"), P.text, 0.5f);
  if (v.flying >= 0) {  // under the pointer while it flies, on top of everything
    const ImVec2 m = ImGui::GetIO().MousePos;
    ImDrawList* top2 = ImGui::GetForegroundDrawList();
    top2->AddCircleFilled(m, 6, lfoColour(v.flying));
    top2->AddCircle(m, 7, P.text, 0, 1.0f);
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      if (v.over2 >= 0) addLink(p, v.flying, v.over2);
      v.flying = -1;
    }
  }
}

void setLock(const Page& p, int section, bool on) {
  ModData m = p.v.mod;
  setLocked(m, section, on);
  keep(p, std::move(m), on ? "Lock a section" : "Unlock a section");
}

void lfoPage(const Page& p, float w, float y, float end) {
  const gsf::live::Scope scope("lfo");
  const auto& P = theme::pal();
  View& v = p.v;
  const bool wide = w >= size::kWide;
  const Box b{0, y, w, end - y};
  card(p, b, "");
  const float x0 = size::kPad, x1 = w - size::kPad, c0 = y + 10, ch = size::kControl;
  const int me = v.lfo;
  float x = x0;
  for (int i = 0; i < kLfos; ++i) {
    const Box t{x, c0, 86, ch};
    tile(p, i, t, i == me);
    p.dl->AddCircleFilled(ImVec2(p.o.x + x + 14, p.o.y + c0 + ch * 0.5f), 4, lfoColour(i));
    words(p, x + 26, c0 + ch * 0.5f, ("LFO " + std::to_string(i + 1)).c_str(), i == me ? P.text : P.textDim, 0, size::kText, i == me ? p.a.fontBold : nullptr);
    x += t.w + size::kGap;
  }
  lock(p, SecLfos, tr("LFOs"), x - 12, c0 + ch * 0.5f);
  // From the right: close, Paste, Copy.
  if (press(p, "close", {x1 - 26, c0, 26, ch}, "", "Back to the page")) v.editing = false;
  a11ytree::node(a11y::Role::Button, tr("Back to the page"));
  icons::draw(p.dl, "chevron-down", ImVec2(p.o.x + x1 - 13, p.o.y + c0 + ch * 0.5f), 13, P.text);
  float r = x1 - 26 - size::kGap;
  auto button = [&](const char* id, const char* word, const char* hint, bool dim) {
    const float bw = std::ceil(textW(tr(word))) + 2 * size::kGap;
    r -= bw + size::kGap;
    return press(p, id, {r + size::kGap, c0, bw, ch}, tr(word), hint, dim);
  };
  if (button("paste", "Paste", i18n::N_("The copied shape, here"), !gHasCopy)) {
    ModData m = v.mod;
    m.points[static_cast<size_t>(me)] = gCopied, v.point = -1;
    keep(p, std::move(m), "Paste a shape");
  }
  if (button("copy", "Copy", i18n::N_("Copies this shape, for another LFO"), false)) gCopied = v.mod.points[static_cast<size_t>(me)], gHasCopy = true;
  const int restart = lfoParam(me, LfRestart), play = lfoParam(me, LfPlay);
  auto restartList = [&](const Box& f) {
    list(p, "restart", f, tr("Restart"), tr(kRestarts[std::clamp(static_cast<int>(p.get(restart)), 0, 3)]), i18n::N_("When this LFO starts over"), [&] {
      for (int i = 0; i < 4; ++i) pickItem(p, kRestarts[i], restart, i);
    });
  };
  auto playList = [&](const Box& f) {
    list(p, "play", f, tr("Play"), tr(kPlays[p.on(play) ? 1 : 0]), i18n::N_("Loop: round and round. Once: stops at the end until it starts over"), [&] { pickItem(p, "Loop", play, 0), pickItem(p, "Once", play, 1); });
  };
  constexpr float kTable = 8 + 22 + 22 + 4 * 30 + size::kPad;
  const float ty = end - kTable;  // the targets
  const float side = 208, cw = wide ? w - 2 * size::kPad - side - 2 * size::kGap : w - 2 * size::kPad;
  const float cx = x1 - side;
  Box g;
  float toolsY;
  if (wide) {
    const float from = x + 22;  // after the lock
    const float need = listNeed(tr("Restart"), kRestarts, 4), pw = std::max(104.0f, std::min(listNeed(tr("Play"), kPlays, 2), r - from - size::kGap - need)), rw = r - pw - from;
    restartList({from, c0, rw - size::kGap, ch}), playList({from + rw, c0, pw, ch});
    toolsY = ty - 12 - ch;
    g = {x0, y + size::kTitleRow, cw, toolsY - size::kScale - 4 - y - size::kTitleRow};
  } else {
    const float third = std::floor((w - 2 * size::kPad - 2 * size::kGap) / 3), ry = c0 + ch + size::kGap;
    restartList({x0, ry, third, ch}), playList({x0 + third + size::kGap, ry, third, ch}), clockList(p, {x0 + 2 * (third + size::kGap), ry, x1 - x0 - 2 * (third + size::kGap), ch});
    toolsY = ty - 12 - 72 - size::kGap - 2 * ch - size::kGap;
    g = {x0, ry + ch + size::kGap, cw, toolsY - size::kScale - 4 - ry - ch - size::kGap};
  }
  shape(p, g);
  for (int q = 0; q <= 4; ++q)
    words(p, q == 0 ? g.x + Shape::kIn - 3 : q == 4 ? g.r() - Shape::kIn + 3 : g.x + Shape::kIn + (g.w - 2 * Shape::kIn) * static_cast<float>(q) / 4, g.b() + size::kScale * 0.5f + 2, placeText(p, me, q).c_str(), P.textDim, q == 0 ? 0 : q == 4 ? 1 : 0.5f, size::kText, p.a.fontMono);
  // Grid, Snap, the ready shapes; the chosen point.
  const auto grid = gridOf(p, me);
  char gs[32];
  std::snprintf(gs, sizeof gs, "%d \xC3\x97 %d", grid[0], grid[1]);
  const float gw = std::max(116.0f, size::kGap + std::ceil(textW(tr("Grid"))) + 6 + std::ceil(textW("32 \xC3\x97 8")) + 24), snapName = std::ceil(textW(tr("Snap"))) + 2 * size::kGap, sw = snapName + pairW();
  list(p, "grid", {x0, toolsY, gw, ch}, tr("Grid"), gs, i18n::N_("Columns and rows of the grid"), [&] {
    for (const auto& [c, n] : {std::pair{4, 4}, {8, 4}, {12, 4}, {16, 4}, {24, 4}, {32, 4}, {8, 8}, {16, 8}, {32, 8}}) {
      char s[32];
      std::snprintf(s, sizeof s, "%d \xC3\x97 %d", c, n);
      if (ImGui::MenuItem(s, nullptr, grid[0] == c && grid[1] == n)) {
        ModData m = v.mod;
        m.grid[static_cast<size_t>(me)] = {c, n};
        keep(p, std::move(m), "Grid");
      }
    }
  });
  const Box sn{x0 + gw + size::kGap, toolsY, sw, ch};
  {
    field(p, sn, "snapBox", tr("Snap"));
    ParamDesc d;
    d.name = i18n::N_("Snap to the grid"), d.kind = ParamKind::Toggle, d.min = 0, d.max = 1;
    double on = v.snap;
    gsf::toggle("snap", gsf::Binding::ref(&on, d), p.rect({sn.r() - pairW(), toolsY, pairW(), ch}), switchInField());
    v.snap = on >= 0.5;
  }
  const std::vector<LfoPoint> pts = pointsOf(p, me);
  char at[48] = "\xE2\x80\x93";
  if (v.point >= 0 && v.point < static_cast<int>(pts.size())) std::snprintf(at, sizeof at, "x %.2f   y %.0f%%", static_cast<double>(pts[static_cast<size_t>(v.point)].x), 50 * (1 + static_cast<double>(pts[static_cast<size_t>(v.point)].y)));
  std::vector<Box> buttons;
  auto spread = [&](float a, float z, float by) {
    const float bw = (z - a - 5 * size::kGap) / 6;
    for (int i = 0; i < 6; ++i) {
      const float l = std::round(a + static_cast<float>(i) * (bw + size::kGap)), e = std::round(a + static_cast<float>(i) * (bw + size::kGap) + bw);
      buttons.push_back({l, by, e - l, ch});
    }
  };
  auto pointField = [&](const Box& f) {
    field(p, f, "pointBox", tr("Point"));
    words(p, f.r() - size::kGap, f.y + ch * 0.5f, at, P.text, 1, size::kText, p.a.fontMono);
  };
  const int rate = p.on(lfoParam(me, LfClock)) ? lfoParam(me, LfNote) : lfoParam(me, LfRate);
  if (wide) {
    spread(sn.r() + size::kGap, g.r(), toolsY);
    pointField({cx, toolsY, side, ch});
    const Box k{cx - size::kPad, 0, side + 2 * size::kPad, 0};
    const float ky = g.y + size::kKnob * 0.5f + 6;
    knob(p, "rate", rate, tr("Rate"), cell(k, 0, 2), ky), knob(p, "phase", lfoParam(me, LfPhase), tr("Phase"), cell(k, 1, 2), ky);
    knob(p, "offset", lfoParam(me, LfOffset), tr("Offset"), cell(k, 0, 2), ky + 75, true), knob(p, "smooth", lfoParam(me, LfSmooth), tr(C_("smoothing time", "Smooth")), cell(k, 1, 2), ky + 75);
    clockList(p, {cx, ky + 75 + size::kValue + 5 + size::kPad, side, ch});
  } else {
    pointField({sn.r() + size::kGap, toolsY, x1 - sn.r() - size::kGap, ch});
    spread(x0, x1, toolsY + ch + size::kGap);
    const float ky = toolsY + 2 * ch + 2 * size::kGap + size::kKnob * 0.5f + 6;
    knob(p, "rate", rate, tr("Rate"), cell(b, 0, 4), ky), knob(p, "phase", lfoParam(me, LfPhase), tr("Phase"), cell(b, 1, 4), ky);
    knob(p, "offset", lfoParam(me, LfOffset), tr("Offset"), cell(b, 2, 4), ky, true), knob(p, "smooth", lfoParam(me, LfSmooth), tr(C_("smoothing time", "Smooth")), cell(b, 3, 4), ky);
  }
  tools(p, buttons);
  p.dl->AddLine(ImVec2(p.o.x + x0, std::floor(p.o.y + ty - 2)), ImVec2(p.o.x + x1, std::floor(p.o.y + ty - 2)), P.line);
  targets(p, {0, ty + 8, w, end - ty - 8}, wide);
}

}  // namespace gl::packs::furrow
