// K-619: the margin and size measurement of plugin editors (LookMargins.h).
#include "Check.h"
#include "app/LookMargins.h"
using namespace gl;
using look::Box;

namespace {
Box box(float x, float y, float w, float h) { return {x, y, x + w, y + h}; }
align::Ctl ctl(float x, float y, float w, float h, align::Kind k, const char* n) {
  align::Ctl c;
  c.r = box(x, y, w, h), c.kind = static_cast<uint8_t>(k), c.what = n;
  return c;
}
align::Text word(const char* s, float x, float mid, float w = 40, float size = 11) {
  align::Text t;
  t.str = s, t.size = size, t.baseline = mid + 0.364f * size, t.r = Box{x, t.baseline - 0.93f * size, x + w, t.baseline + 0.07f * size};
  return t;
}
int count(const std::vector<look::Margin>& v, const char* rule) {
  int n = 0;
  for (const auto& m : v) n += m.rule == rule;
  return n;
}
// A 300 x 200 editor: one section, a title, a graph, a knob with name and value, a button.
align::Scene good() {
  align::Scene s;
  s.frames = {{box(12, 12, 276, 176), "section"}, {box(24, 47, 100, 60), "graph"}};
  s.ctls = {ctl(140, 47, 30, 30, align::kKnob, "Drive"), ctl(24, 120, 60, 22, align::kButton, "Sync")};
  s.texts = {word("Filter", 24, 35, 40, 12), word("Drive", 140, 85, 30), word("20%", 143, 97, 24), word("Sync", 34, 131), word("100", 40, 95, 20)};
  return s;
}
const Box kEd = box(0, 0, 300, 200);
}  // namespace

int main() {
  expect(look::margins(good(), kEd).empty(), "an editor by the rules has no finding");
  {
    align::Scene s = good();
    s.ctls[1].r = box(18, 120, 60, 22);
    auto v = look::margins(s, kEd);
    expect(count(v, "M1") == 1 && v[0].beside == "left" && std::fabs(v[0].have - 6) < 0.01f, "a button 6 px from its section's side");
    s = good(), s.ctls[1].r = box(24, 160, 60, 22);
    expect(count(look::margins(s, kEd), "M1") == 1, "a button 6 px above its section's end");
    s = good(), s.texts[0] = word("Filter", 24, 25, 40, 12);
    expect(count(look::margins(s, kEd), "M1") == 1, "a title 8.6 px under the section's top");
  }
  {
    align::Scene s = good();
    s.texts[4] = word("100", 40, 102, 20);
    expect(count(look::margins(s, kEd), "M2") == 1, "an axis number 1 px above its graph's frame");
    s = good(), s.ctls.push_back(ctl(24, 47, 100, 60, align::kOther, "graph area"));
    expect(look::margins(s, kEd).empty(), "a graph's own hit area is no item in it");
  }
  {
    align::Scene s = good();
    s.frames[0].r = box(6, 12, 282, 176);
    expect(count(look::margins(s, kEd), "M3") == 1, "a section 6 px from the window");
  }
  {
    align::Scene s = good();
    s.ctls.push_back(ctl(88, 120, 60, 22, align::kButton, "Free"));
    expect(count(look::margins(s, kEd), "M4") == 1, "two buttons 4 px apart: one finding");
    s.ctls.back().r = box(84, 120, 60, 22);
    expect(count(look::margins(s, kEd), "M4") == 0, "the touching sides of one switch are one item");
    s = good(), s.texts.push_back(word("Rate", 90, 131));
    expect(count(look::margins(s, kEd), "M4") == 1, "a word 6 px beside a button");
    s = good(), s.ctls[1].r = box(140, 105, 60, 22);
    expect(count(look::margins(s, kEd), "M4") >= 1, "a value 4 px above the control under it");
  }
  {
    align::Scene s = good();
    s.texts[1] = word("Drive", 140, 85, 30, 9);
    expect(count(look::margins(s, kEd), "M5") == 1, "a 9 px name");
    s.texts[1] = word("Drive", 140, 85, 30, 13);
    expect(count(look::margins(s, kEd), "M5") == 1, "a 13 px name");
    s = good(), s.ctls[0].r = box(143, 47, 23, 23);
    expect(count(look::margins(s, kEd), "M6") == 1, "a 23 px knob");
  }
  {  // the part each finding belongs to
    auto part = [](const align::Scene& s, const char* rule) {
      for (const look::Margin& m : look::margins(s, kEd))
        if (m.rule == rule) return m.part;
      return std::string("none");
    };
    align::Scene s = good();
    s.texts[0] = word("Filter", 24, 25, 40, 12);
    expect(part(s, "M1") == "title row", "a title is part of the title row");
    s = good(), s.texts[1] = word("Drive", 140, 85, 30, 9);
    expect(part(s, "M5") == "caption", "a knob's name is a caption");
    s = good(), s.ctls[0].r = box(143, 47, 23, 23);
    expect(part(s, "M6") == "knob", "a knob");
    s = good(), s.texts.push_back(word("Free", 30, 135, 20, 9));
    expect(part(s, "M5") == "control text", "a word on a button");
    s = good(), s.texts.push_back(word("Rate", 90, 131));
    expect(part(s, "M4") == "control", "of a button and the word beside it, the button is named");
  }
  return finish();
}
