// Gridline - the header check, see HeaderAudit.h.
#include "HeaderAudit.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <vector>
#include "../../third_party/imgui/imgui_internal.h"
#include "LayoutAudit.h"
#include "LineInk.h"
#include "PluginUI.h"
#include "imgui_hooks/ImGuiItemHook.h"

namespace gl::hdraudit {
namespace {
struct Item {
  const ImGuiWindow* root;
  align::Box r;
};
std::vector<Item> items;
std::vector<std::string> found;
std::string said;  // the row's words
int words = 0, controls = 0;

void onItem(ImGuiID id, ImVec2 a, ImVec2 b) {
  const ImGuiWindow* w = ImGui::GetCurrentContext()->CurrentWindow;
  if (!w || id == w->ID || id == w->MoveId || b.x - a.x < 2 || b.y - a.y < 2) return;
  items.push_back({w->RootWindow, align::Box{a.x, a.y, b.x, b.y}});
}
bool meets(const align::Box& a, const align::Box& b) {
  return std::min(a.x1, b.x1) - std::max(a.x0, b.x0) >= 1.0f && std::min(a.y1, b.y1) - std::max(a.y0, b.y0) >= 1.0f;
}
bool holds(const align::Box& a, const align::Box& b) { return b.x0 >= a.x0 - 1.0f && b.y0 >= a.y0 - 1.0f && b.x1 <= a.x1 + 1.0f && b.y1 <= a.y1 + 1.0f; }
// A run's parts between gaps wider than a space (over 0.35 of its size): two captions side by side are read as one run when
// nothing was drawn between them.
std::vector<align::Box> parts(const align::Text& t) {
  std::vector<align::Box> out;
  const auto* dl = static_cast<const ImDrawList*>(t.list);
  if (!dl || t.vBeg < 0 || t.vEnd >= dl->VtxBuffer.Size) return {t.ink};
  const ImDrawVert* V = dl->VtxBuffer.Data;
  for (int i = t.vBeg; i + 3 <= t.vEnd;) {
    if (V[i].uv.x == V[i + 2].uv.x || V[i].uv.y == V[i + 2].uv.y || V[i + 1].pos.y != V[i].pos.y || V[i + 3].pos.x != V[i].pos.x) {
      ++i;  // (a shape drawn between the two captions)
      continue;
    }
    const ImVec2 a = V[i].pos, c = V[i + 2].pos;
    i += 4;
    const align::Box b{t.zox + (a.x - t.zox) * t.zs, t.zoy + (a.y - t.zoy) * t.zs, t.zox + (c.x - t.zox) * t.zs, t.zoy + (c.y - t.zoy) * t.zs};
    if (out.empty() || b.x0 - out.back().x1 > 0.35f * t.size) {
      out.push_back(b);
      continue;
    }
    align::Box& o = out.back();
    o = align::Box{std::min(o.x0, b.x0), std::min(o.y0, b.y0), std::max(o.x1, b.x1), std::max(o.y1, b.y1)};
  }
  return out;
}
bool iconOnly(const std::string& n) {
  for (const char* k : {"menu", "prev", "next", "save", "copy", "fold", "mix"})
    if (n == k) return true;
  return false;
}
}  // namespace

bool on() {
  static const bool v = std::getenv("GL_HEADER_CHECK") != nullptr;
  return v;
}

void begin() {
  items.clear();
  imhook::setItemHook(&onItem);
}

void finish(bool wholeWindow) {
  imhook::setItemHook(nullptr);
  found.clear(), said.clear(), words = controls = 0;
  const pui::HeaderLayout* L = pui::latestHeader();
  const ImGuiContext& g = *ImGui::GetCurrentContext();
  if (!L || L->frame != g.FrameCount || L->items.empty()) return;
  const float y0 = L->rowY0, x0 = L->items.front().second.x;
  ImGuiWindow* root = nullptr;
  for (ImGuiWindow* w : g.Windows)  // (the last one that holds the row is in front)
    if (w == w->RootWindow && w->LastFrameActive == g.FrameCount && !w->Hidden && !(w->Flags & (ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_Popup)) &&
        std::any_of(items.begin(), items.end(), [&](const Item& i) { return i.root == w && i.r.y0 >= y0 - 1 && i.r.y1 <= L->rowY1 + 1 && std::fabs(i.r.x0 - x0) < 2; }))
      root = w;
  if (!root) return;
  const align::Box row{root->Pos.x, y0, root->Pos.x + root->Size.x, wholeWindow ? root->Pos.y + root->Size.y : L->rowY1};
  std::vector<align::Box> ctl;
  for (const Item& i : items)
    if (i.root == root && meets(i.r, row)) ctl.push_back(i.r);
  std::vector<align::Text> texts;
  for (align::Text& t : audit::textRuns(root))
    if (meets(t.ink, row) && t.alpha >= 0.05f) texts.push_back(std::move(t));
  words = static_cast<int>(texts.size()), controls = static_cast<int>(ctl.size());
  std::set<std::string> once;
  const auto add = [&](const std::string& s) {
    if (once.insert(s).second) found.push_back(s);
  };
  for (size_t i = 0; i < texts.size(); ++i) {
    const align::Text& t = texts[i];
    const std::string q = "'" + t.str + "'";
    if (t.str != "?") said += (said.empty() ? "" : " | ") + t.str;
    if (t.clipped) add(q + " is cut");
    if (t.ink.x0 < row.x0 - 0.5f || t.ink.x1 > row.x1 + 0.5f) add(q + " runs out of the window");
    if (t.str == "?") continue;
    for (size_t j = i + 1; j < texts.size(); ++j)
      if (meets(t.ink, texts[j].ink)) add(q + " over '" + texts[j].str + "'");
    for (const auto& [n, r] : L->items)
      if (iconOnly(n) && meets(t.ink, align::Box{r.x, r.y, r.z, r.w})) add(q + " over the header's " + n + " button");
    const std::vector<align::Box> bits = parts(t);
    for (const align::Box& c : ctl)
      if (std::any_of(bits.begin(), bits.end(), [&](const align::Box& w) { return meets(w, c) && !holds(c, w); })) add(q + " over a control's edge");
    for (const lineink::Hit& h : lineink::through(t, {}))
      add(q + " has a line through it (" + std::to_string(h.pixels) + " px)");  // count-ok: a test's report, not shown in the app
    if (const int p = lineink::hidden(t)) add(q + " is hidden (" + std::to_string(p) + " %)");
  }
  for (size_t i = 0; i < ctl.size(); ++i)
    for (size_t j = i + 1; j < ctl.size(); ++j)
      if (meets(ctl[i], ctl[j]) && !holds(ctl[i], ctl[j]) && !holds(ctl[j], ctl[i])) {
        char b[96];
        std::snprintf(b, sizeof b, "two controls overlap at %.0f,%.0f and %.0f,%.0f", static_cast<double>(ctl[i].x0 - row.x0), static_cast<double>(ctl[i].y0 - y0),
                      static_cast<double>(ctl[j].x0 - row.x0), static_cast<double>(ctl[j].y0 - y0));
        add(b);
      }
}

void print(const std::string& type) {
  std::fprintf(stderr, "HDRCHECK %s %d words %d items: %s\n", type.c_str(), words, controls, said.c_str());
  for (const std::string& f : found) std::fprintf(stderr, "HDROVER %s %s\n", type.c_str(), f.c_str());
}
}  // namespace gl::hdraudit
