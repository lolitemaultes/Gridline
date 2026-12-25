// Gridline - K-629: the mixer at every size. Pure geometry (MixerLayout.h) swept over widths 200 to 3840 and
// heights 160 to 1600, with few and many tracks, every strip size, rows, docks, slim strips, the inspector shown,
// hidden and dragged. Nothing overlaps or is cut, strips of one kind are equally wide, every limit holds.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "Check.h"
#include "../src/core/MixerLayout.h"

using namespace gl;
using namespace gl::mixlayout;

namespace {
int gBad = 0;
template <class Text>
void need(bool ok, const Text& what) {  // the first twelve faults are named (the text is made only then)
  if (!ok && ++gBad <= 12) std::printf("  bad: %s\n", std::string(what()).c_str());
}
std::string at(const char* what, float w, int n, int size, int rows, float pref) {
  char b[160];
  std::snprintf(b, sizeof b, "%s (width %.0f, %d tracks, size %d, rows %d, dragged %.0f)", what, static_cast<double>(w), n, size, rows, static_cast<double>(pref));
  return b;
}

void sweepWide() {
  long states = 0;
  for (int n : {0, 1, 3, 8, 32, 124})
    for (int size : {0, 1, 2})
      for (int rows : {1, 2, 3, 4})
        for (float pref : {0.0f, 300.0f, 900.0f})
          for (int variant = 0; variant < 4; ++variant) {  // plain, slim ones, docks, no inspector
            float lastRight = -1;
            bool lastScroll = true;
            for (int width = 521; width <= 3840; width += (rows == 1 && variant < 2) ? 1 : 7) {
              WideInput in;
              in.width = static_cast<float>(width), in.size = size, in.rows = rows, in.preferred = pref;
              in.middle.assign(static_cast<size_t>(n), false);
              if (variant == 1)
                for (int k = 2; k < n; k += 3) in.middle[static_cast<size_t>(k)] = true;
              if (variant == 2) in.left = 1, in.right = 2, in.rightSlim = 1;
              if (variant == 3) in.inspector = false;
              if (variant == 1) in.bar = 8.0f;  // (a vertical scrollbar)
              Wide w = wide(in);
              ++states;
              auto why = [&](const char* s) { return at(s, in.width, n, size, rows, pref); };
              need(w.stripW >= stripBaseW(size) && w.stripW <= stripMaxW(size), [&] { return why("strip outside its limits"); });
              need(w.stripW == std::floor(w.stripW), [&] { return why("strip not on whole pixels"); });
              need(w.masterW == w.stripW + in.masterExtra, [&] { return why("the master follows the inserts"); });
              need(std::fabs(w.stripsW + kPaneGap + w.inspectorW - in.width) < 0.01f, [&] { return why("panes do not add up"); });
              if (in.inspector) need(w.inspectorW >= inspectorMinW(size) && w.inspectorW <= kInspectorMostW, [&] { return why("inspector outside its limits"); });
              w.stripsW -= in.bar;  // (what is left of the pane beside the bar)
              need(w.scrolls == (w.contentW > w.stripsW + 0.01f), [&] { return why("scroll flag against content"); });
              const int per = perRow(n, rows);
              const float zone = in.padding + w.masterW + in.dividerW + w.lead + (in.left ? in.gap + w.stripW : 0.0f);
              float prev = -100;
              for (int k = 0; k < n; ++k) {
                const float x = middleX(in, w, k), sw = in.middle[static_cast<size_t>(k)] ? in.slimW : w.stripW;
                if (k % per) need(x - prev >= in.gap - 0.01f && x - prev <= in.gap + 1.01f, [&] { return why("gap between strips"); });
                prev = x + sw;
                if (!w.scrolls) need(zone + prev <= w.stripsW, [&] { return why("a strip under the inspector"); });
              }
              if (w.scrolls && w.whole > 0) {  // the last whole strip ends at the pane's edge, none is cut
                // (the row that decides is the widest one; without slim strips every row is that one)
                if (variant != 1 || rows == 1) {
                  const float end = zone + middleX(in, w, w.whole - 1) + (in.middle[static_cast<size_t>(w.whole - 1)] ? in.slimW : w.stripW);
                  need(end <= w.stripsW - kPaneEnd + 0.01f, [&] { return why("the last whole strip is cut"); });
                  need(in.width - w.inspectorW - end >= 8 - 0.01f, [&] { return why("less than 8 px between the last strip and the panel"); });
                  if (w.stripW < stripMaxW(size)) need(end >= w.stripsW - kPaneEnd - 0.01f && w.lead <= 4.0f, [&] { return why("ragged right end"); });
                }
              }
              // No room lost while a strip could still take it. (The last row's end only moves right as the mixer grows.)
              if (!w.scrolls && w.stripW < stripMaxW(size)) need(w.stripsW - w.contentW < static_cast<float>(per + 5), [&] { return why("empty room beside strips that could stretch"); });
              const float right = w.stripsW + in.bar;
              if (lastRight >= 0 && pref == 0 && w.scrolls == lastScroll) need(right >= lastRight - 1.0f, [&] { return why("the strips pane shrinks as the mixer grows"); });
              lastRight = right, lastScroll = w.scrolls;
            }
          }
  std::printf("  wide: %ld states\n", states);
}

void sweepStack() {
  long states = 0;
  for (int n : {1, 2, 9, 33, 125})
    for (float minH : {180.0f, 262.0f})
      for (int slim : {0, 1})
        for (int width = 200; width <= 780; ++width)
          for (int height = 160; height <= 1600; height += 48) {
            Input in;
            in.width = static_cast<float>(width), in.height = static_cast<float>(height), in.strips = n, in.minStripH = minH, in.below = 5000;
            if (slim)
              for (int k = 0; k < n; ++k) in.widths.push_back(k && k % 4 == 0 ? 30.0f : 0.0f);
            const Layout L = compute(in);
            ++states;
            auto why = [&](const char* s) { return at(s, in.width, n, slim, height, minH); };
            need(L.column && L.cells.size() == static_cast<size_t>(n), [&] { return why("every strip has a place"); });
            need(L.stripW >= std::min(kMinStripW, L.contentW) && L.stripW <= kMaxStripW && L.stripW == std::floor(L.stripW), [&] { return why("stacked strip outside its limits"); });
            need(L.masterW == L.stripW, [&] { return why("the stacked master is as wide as the inserts"); });
            need(L.masterScale == (L.stripW >= 76.0f), [&] { return why("the stacked master shows its dB scale only where it fits beside the fader"); });
            float firstRight = -1;
            int firstCount = 0;
            for (size_t k = 0; k < L.cells.size(); ++k) {
              const Cell& c = L.cells[k];
              need(c.x >= 0 && c.x + c.w <= L.contentW + 0.01f, [&] { return why("stacked strip past the pane"); });
              if (k && L.cells[k - 1].row == c.row) need(c.x >= L.cells[k - 1].x + L.cells[k - 1].w + in.gap - 0.01f, [&] { return why("stacked strips overlap"); });
              const bool last = k + 1 == L.cells.size() || L.cells[k + 1].row != c.row;
              if (last && !slim && k + 1 < L.cells.size()) {  // full rows end at the same edge, at the pane's
                if (firstRight < 0) firstRight = c.x + c.w, firstCount = 1;
                else need(std::fabs(c.x + c.w - firstRight) < 0.01f, [&] { return why("ragged rows"); }), ++firstCount;
                if (L.stripW < kMaxStripW) need(L.contentW - (c.x + c.w) < 1.01f, [&] { return why("empty room at the right of a full row"); });
              }
            }
            need(L.rowH >= minH, [&] { return why("a row lower than its strips need"); });
            need(L.stripsH + L.inspectorH <= in.height + 0.01f, [&] { return why("panes higher than the mixer"); });
            if (L.showInspector) need(L.inspectorH >= kInspectorMinH, [&] { return why("inspector too low"); });
            // whole rows: the first row that does not fit starts at the pane's edge or beyond
            const int shown = static_cast<int>((L.stripsH - in.padding + 0.5f) / L.rowPitch);
            if (L.rowH > minH) need(in.padding + static_cast<float>(shown) * L.rowPitch >= L.stripsH - static_cast<float>(shown) - 1, [&] { return why("a row peeks in at the bottom"); });
          }
  std::printf("  stacked: %ld states\n", states);
}

void sweepHeight() {
  for (int rows : {0, 1, 4, 10})
    for (float wave : {0.0f, 28.0f})
      for (float rowH : {18.0f, 24.0f}) {
        float lastF = 0;
        int lastRows = 0;
        bool lastWave = false;
        for (int h = 160; h <= 1600; ++h) {
          HeightInput in;
          in.height = static_cast<float>(h), in.slotRows = rows, in.slotRowH = rowH, in.waveH = wave;
          const Height o = stripHeight(in);
          auto why = [&](const char* s) { return at(s, static_cast<float>(h), rows, static_cast<int>(rowH), static_cast<int>(wave), 0); };
          need(o.faderH >= kFaderMin && o.faderH <= kFaderMost, [&] { return why("fader outside its limits"); });
          need(o.stripH <= in.height || o.faderH == kFaderMin, [&] { return why("a strip higher than its room before the fader is at its shortest"); });
          need(o.stripH >= std::min(in.height, in.fixedH) - 1, [&] { return why("strip lost height"); });
          need(rows > 0 ? o.slotRows >= std::min(rows, 2) && o.slotRows <= 10 : o.slotRows == 0, [&] { return why("effect rows"); });
          need(o.slotRows >= lastRows && o.wave >= lastWave, [&] { return why("something goes away while the strip grows"); });
          if (o.slotRows == lastRows && o.wave == lastWave) need(o.faderH >= lastF, [&] { return why("the fader shrinks while the strip grows"); });
          if (o.wave) need(o.faderH >= kFaderKeep, [&] { return why("the waveform stays before the fader"); });
          if (rows > 0 && o.slotRows < 10) need(o.faderH < kFaderEasy + rowH, [&] { return why("a long fader while the effect list could show more rows"); });
          lastF = o.faderH, lastRows = o.slotRows, lastWave = o.wave;
        }
      }
}

void toolbar() {
  const std::vector<ToolbarItem> bar = {{180, 5}, {100, 4}, {50, 0}, {30, 1}, {150, 2}, {45, 3}, {80, 6}};
  size_t last = 0;
  std::vector<bool> before(bar.size(), false);
  for (int room = -50; room <= 900; ++room) {
    const std::vector<bool> f = toolbarFit(static_cast<float>(room), bar);
    float used = 0;
    size_t n = 0;
    int highest = -1, lowestMissing = 99;
    for (size_t i = 0; i < bar.size(); ++i) {
      if (f[i]) used += bar[i].w, ++n, highest = std::max(highest, bar[i].rank);
      else lowestMissing = std::min(lowestMissing, bar[i].rank);
    }
    need(used <= static_cast<float>(std::max(0, room)), [&] { return "the toolbar runs past its room at " + std::to_string(room); });
    need(highest < lowestMissing, [&] { return "a group stays while a more important one is gone at " + std::to_string(room); });
    need(n >= last, [&] { return "a group goes away while the bar grows at " + std::to_string(room); });
    for (size_t i = 0; i < bar.size(); ++i) need(f[i] || !before[i], [&] { return "a visible group goes away at " + std::to_string(room); });
    last = n, before = f;
  }
  expect(last == bar.size(), "with room every toolbar group shows");
}
}  // namespace

int main() {
  sweepWide();
  expect(gBad == 0, "side by side: every width, track count, size, row count, dock and drag");
  int before = gBad;
  sweepStack();
  expect(gBad == before, "stacked: every width and height");
  before = gBad;
  sweepHeight();
  expect(gBad == before, "strip height: the order in which parts give way");
  before = gBad;
  toolbar();
  expect(gBad == before, "toolbar: groups give way in one order, never past the edge");

  // Scrolling by whole strips: a step lands on a stop and always moves, a free scroll rests on the closest one.
  const std::vector<float> stops = {0, 100, 168, 236, 304, 330};
  expect(scrollStep(stops, 0, 80) == 100 && scrollStep(stops, 100, 80) == 168 && scrollStep(stops, 168, 160) == 330, "a wheel step goes to the closest strip");
  expect(scrollStep(stops, 330, -80) == 236 && scrollStep(stops, 100, -80) == 0 && scrollStep(stops, 0, -80) == 0 && scrollStep(stops, 330, 80) == 330, "and back; the ends stay");
  expect(scrollStep(stops, 120, 5) == 168 && scrollStep(stops, 120, -5) == 100, "a small step from between two strips still reaches one");
  expect(scrollRest(stops, 130) == 100 && scrollRest(stops, 140) == 168 && scrollRest({}, 55) == 55, "a free scroll rests on the closest strip");

  // Odd saved sizes of the inspector: nothing, a negative number and no number are automatic, a huge one is the limit.
  Input h;
  h.width = 449, h.height = 900, h.strips = 20;
  const float autoH = compute(h).inspectorH;
  for (float v : {0.0f, -5.0f, std::nanf("")}) {
    h.inspectorH = v;
    expect(compute(h).inspectorH == autoH, "stacked inspector: an odd saved height is automatic");
    WideInput wIn;
    wIn.width = 1300, wIn.middle.assign(40, false), wIn.preferred = v;
    expect(wide(wIn).inspectorW == 320, "side by side: an odd saved width is automatic");
  }
  h.inspectorH = 1e30f;
  expect(compute(h).inspectorH == std::floor(inspectorDragMaxH(h)), "a huge height is the limit");

  // Where the forms change over: beside the inspector the master and four whole inserts always show.
  for (int size : {0, 1, 2}) {
    WideInput in;
    in.size = size, in.middle.assign(40, false), in.width = stackBelow(size, true, in.masterExtra);
    const Wide w = wide(in);
    expect(w.whole >= 4, ("side by side starts with four whole inserts (size " + std::to_string(size) + ")").c_str());
  }
  expect(stackBelow(1, false, 24) == kColumnBelow, "without the inspector the forms change over where they did");
  // Every size keeps its place in the order: Compact at its widest is narrower than Normal at its narrowest.
  expect(stripMaxW(0) < stripBaseW(1) && stripMaxW(1) < stripBaseW(2), "a stretched size stays under the next one");
  return finish();
}
