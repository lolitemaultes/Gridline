// Gridline — K-522: the Misc page's layout check (src/app/MiscPageCheck.h) on made-up pages: a clean page of
// knob sections passes, and each kind of fault the user saw (headers on different baselines, a button in a
// knob row, uneven gaps, crowding, a control outside the window, ...) is found and named.
#include <string>
#include "../src/app/MiscPageCheck.h"
#include "Check.h"

using namespace gl;
using miscpage::Page;

namespace {

// A section at (x, y): its header and `n` knobs in 64 px cells, each with a value and a name under it.
void section(Page& p, float x, float y, const char* title, int n) {
  p.heads.push_back(align::Box{x, y, x + 40, y + 11});
  p.texts.push_back(miscpage::Run{align::Box{x, y, x + 40, y + 11}, y + 9, 11, false, title});
  for (int k = 0; k < n; ++k) {
    const float cx = x + 32 + 64.0f * static_cast<float>(k);
    p.items.push_back(miscpage::Item{align::Box{cx - 14, y + 24, cx + 14, y + 52}, miscpage::kKnob, "k"});
    p.texts.push_back(miscpage::Run{align::Box{cx - 10, y + 56, cx + 10, y + 66}, y + 64, 10, false, "0"});
    p.texts.push_back(miscpage::Run{align::Box{cx - 12, y + 68, cx + 12, y + 79}, y + 77, 11, false, "Name"});
  }
}
// Three rows of sections, 26 px between the sections of a row, 25 px between the rows.
Page clean() {
  Page p;
  p.clip = align::Box{-10, -10, 600, 900};
  section(p, 0, 0, "PITCH", 3);
  section(p, 200, 0, "TIME", 2);
  section(p, 0, 104, "VOICES", 2);
  section(p, 0, 208, "ECHO", 4);
  return p;
}
bool has(const Page& p, const char* rule) {
  for (const auto& f : miscpage::check(p))
    if (f.rule == rule) return true;
  return false;
}
std::string list(const Page& p) {
  std::string s;
  for (const auto& f : miscpage::check(p)) s += f.rule + ": " + f.detail + "; ";
  return s;
}

}  // namespace

int main() {
  {
    const Page p = clean();
    const std::string l = list(p);
    if (!l.empty()) std::printf("# %s\n", l.c_str());
    expect(l.empty(), "a clean page of knob sections has no findings");
    expect(miscpage::sectionOf(p, p.items[3].r) == 1, "a knob under the second header belongs to its section");
  }
  {
    Page p = clean();
    for (auto& t : p.texts)
      if (t.str == "TIME") t.r.y0 += 3, t.r.y1 += 3, t.baseline += 3;
    p.heads[1].y0 += 3, p.heads[1].y1 += 3;
    expect(has(p, "head-baseline"), "a header lower than its neighbour: head-baseline");
    expect(has(p, "head-gap"), "and its controls closer under it: head-gap");
  }
  {
    Page p = clean();
    p.items[1].r.y0 += 2, p.items[1].r.y1 += 2;
    expect(has(p, "row"), "a knob 2 px lower than its row: row");
  }
  {
    Page p = clean();
    p.items[2].r.x0 += 6, p.items[2].r.x1 += 6;
    expect(has(p, "pitch"), "uneven knob cells: pitch");
  }
  {
    Page p = clean();
    // a 22 px button beside the time section's knobs, in their row
    p.items.push_back(miscpage::Item{align::Box{344, 27, 404, 49}, miscpage::kButton, "Mono"});
    p.clip.x1 = 700;
    expect(has(p, "mixed"), "a button in a row of knobs: mixed");
  }
  {
    Page p = clean();
    p.items.push_back(miscpage::Item{align::Box{0, 300, 80, 322}, miscpage::kButton, "A"});
    p.items.push_back(miscpage::Item{align::Box{84, 300, 164, 322}, miscpage::kButton, "B"});
    expect(has(p, "crammed"), "two buttons 4 px apart: crammed");
    p.items.back().r.x0 += 4, p.items.back().r.x1 += 4;
    expect(!has(p, "crammed"), "8 px apart: not crammed");
    p.items.back().r.y0 += 1, p.items.back().r.y1 += 1;
    expect(has(p, "ctl-row"), "buttons of one row 1 px apart in height: ctl-row");
  }
  {
    Page p = clean();
    p.clip.x1 = 300;
    expect(has(p, "clip"), "a section past the window's right edge: clip");
  }
  {
    Page p = clean();
    p.texts.push_back(miscpage::Run{align::Box{20, 60, 60, 70}, 68, 10, false, "over"});
    expect(has(p, "overlap"), "text over text: overlap");
  }
  {
    Page p = clean();
    for (auto& t : p.texts)
      if (t.str == "TIME") t.r.x0 += 3, t.r.x1 += 3;
    p.heads[1].x0 += 3, p.heads[1].x1 += 3;
    expect(has(p, "grid"), "a header 3 px off the 8 px grid: grid");
  }
  {
    Page p = clean();
    p.heads[2].y0 += 8, p.heads[2].y1 += 8;
    for (auto& t : p.texts)
      if (t.str == "VOICES") t.r.y0 += 8, t.r.y1 += 8, t.baseline += 8;
    expect(has(p, "gap"), "one row of sections further down than the others: gap");
  }
  {
    Page p = clean();
    for (auto& t : p.texts)
      if (t.str == "Name" && t.r.x0 < 64) t.r.x0 += 2, t.r.x1 += 2;
    expect(has(p, "label"), "a name 2 px off its knob's centre: label");
  }
  {
    // Cards around the sections: 8 px apart in a row and between rows, each row's cards one height.
    Page p;
    p.clip = align::Box{-10, -10, 700, 900};
    section(p, 16, 12, "PITCH", 3);
    section(p, 248, 12, "TIME", 2);
    section(p, 16, 124, "ECHO", 4);
    p.cards = {align::Box{0, 0, 224, 104}, align::Box{232, 0, 600, 104}, align::Box{0, 112, 600, 216}};
    const std::string l = list(p);
    if (!l.empty()) std::printf("# %s\n", l.c_str());
    expect(l.empty(), "a page of cards 8 px apart has no findings");
    p.cards[2].y0 += 4, p.cards[2].y1 += 4;
    expect(has(p, "gap"), "a row of cards 12 px under the one above: gap");
    p.cards[2].y0 -= 4, p.cards[2].y1 -= 4;
    p.cards[1].y1 += 8;
    expect(has(p, "gap"), "two cards of a row ending at different heights: gap");
    p.cards[1].y1 -= 8;
    p.cards[0].x1 = 150;
    expect(has(p, "clip"), "a knob outside its section's card: clip");
  }
  {
    // A segmented control (segments side by side, inset in its frame) beside a button: one control, centred.
    Page p = clean();
    for (int i = 0; i < 3; ++i)
      p.items.push_back(miscpage::Item{align::Box{0.0f + 56 * i, 302, 56.0f + 56 * i, 322}, miscpage::kButton, "##seg"});
    p.items.push_back(miscpage::Item{align::Box{176, 300, 296, 324}, miscpage::kButton, "Tempo"});
    const std::string l = list(p);
    if (!l.empty()) std::printf("# %s\n", l.c_str());
    expect(l.empty(), "a segmented control's segments are one control, centred with its row");
    p.items.back().r.y0 += 2, p.items.back().r.y1 += 2;
    expect(has(p, "ctl-row"), "and a button 2 px lower than it: ctl-row");
  }
  {
    // Toggles side by side in one section: one width.
    Page p = clean();
    p.items.push_back(miscpage::Item{align::Box{16, 300, 72, 324}, miscpage::kButton, "On"});
    p.items.push_back(miscpage::Item{align::Box{80, 300, 200, 324}, miscpage::kButton, "Tempo"});
    expect(has(p, "toggle-width"), "toggles 56 and 120 px wide side by side: toggle-width");
    p.items[p.items.size() - 2].r.x1 = 136, p.items.back().r.x0 = 144, p.items.back().r.x1 = 264;
    expect(!has(p, "toggle-width"), "both 120 px: no finding");
  }
  return finish();
}
