#include "PairWidth.h"
#include <cmath>
#include <vector>
#include "../../third_party/imgui/imgui_internal.h"
#include "ToggleLog.h"

namespace gl::ui::pairs {
namespace {
struct Card {
  ImGuiID win = 0;
  ImVec2 at{}, size{};  // from its window's corner, so a moved window keeps its answer
  ImVec2 p0{}, p1{};
  bool compact = false;  // one of its pairs needs the compact width
};
std::vector<Card> cur, last;
int frame = -1;
void roll() {
  const int now = ImGui::GetFrameCount();
  if (frame == now) return;
  if (frame == now - 1) last.swap(cur);
  else last.clear();
  cur.clear();
  frame = now;
}
bool same(ImVec2 a, ImVec2 b) { return std::fabs(a.x - b.x) < 1.5f && std::fabs(a.y - b.y) < 1.5f; }
}  // namespace

void card(ImVec2 p0, ImVec2 p1) {
  roll();
  const ImGuiWindow* w = ImGui::GetCurrentWindow();
  Card c;
  c.win = w->ID, c.p0 = p0, c.p1 = p1;
  c.at = ImVec2(p0.x - w->Pos.x + w->Scroll.x, p0.y - w->Pos.y + w->Scroll.y), c.size = ImVec2(p1.x - p0.x, p1.y - p0.y);
  cur.push_back(c);
}

bool compact(ImVec2 p0, ImVec2 p1, bool needs, const char* name) {
  roll();
  const ImGuiID win = ImGui::GetCurrentWindow()->ID;
  Card* in = nullptr;
  for (Card& c : cur)
    if (c.win == win && c.p0.x <= p0.x + 1.0f && c.p0.y <= p0.y + 1.0f && c.p1.x >= p1.x - 1.0f && c.p1.y >= p1.y - 1.0f &&
        (!in || c.size.x * c.size.y < in->size.x * in->size.y))
      in = &c;
  bool out = needs;
  if (in) {
    in->compact |= needs;
    out |= in->compact;
    for (const Card& c : last) out |= c.compact && c.win == in->win && same(c.at, in->at) && same(c.size, in->size);
  }
  togglelog::notePair(name, in ? in->p0 : ImVec2(0, 0), in ? in->p1 : ImVec2(0, 0), out);
  return out;
}
}  // namespace gl::ui::pairs
