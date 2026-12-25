// Gridline — mixer layout for thin panes (J-38). See MixerLayout.h.
#include "MixerLayout.h"
#include "ClampSafe.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gl::mixlayout {

float minRowHeight(const Input& in) { return in.minStripH + kComfortExtra; }

float inspectorDragMaxH(const Input& in) { return in.height - minRowHeight(in) - in.bandH - 2 * in.padding; }

Layout compute(const Input& in) {
  Layout L;
  L.column = in.width < in.below;
  if (!L.column) return L;
  const int n = std::max(1, in.strips);
  const float gap = in.gap;
  L.contentW = std::max(1.0f, in.width - 2 * in.padding - in.scrollbarW);
  // Strips per row at the minimum width, then stretched so a row fills the pane. The master is as wide
  // as the inserts, so every row ends at the same edge; its dB scale shows where it fits beside the fader and meter.
  const int fit = std::max(1, static_cast<int>(std::floor((L.contentW + gap) / (kMinStripW + gap))));
  const int per = std::min(fit, n);
  L.stripW = std::floor(gl::clampSafe((L.contentW - static_cast<float>(per - 1) * gap) / static_cast<float>(per), std::min(kMinStripW, L.contentW),
                                   kMaxStripW));
  L.masterW = L.stripW;
  L.masterScale = in.masterScaleW <= 0 || L.stripW >= kMasterScaleFrom;
  L.spread = gl::clampSafe(static_cast<int>(std::floor(L.contentW - static_cast<float>(per) * L.stripW - static_cast<float>(per - 1) * gap)), 0, per - 1);
  if (L.stripW >= kMaxStripW) L.spread = 0;
  // Flow: master, inserts; wrap like text.
  float x = 0;
  int row = 0, inRow = 0;
  for (int i = 0; i < n; ++i) {
    const size_t k = static_cast<size_t>(i);
    const float w = i == 0 ? L.masterW : k < in.widths.size() && in.widths[k] > 0 ? std::min(in.widths[k], L.contentW) : L.stripW;
    if (x > 0 && x + w > L.contentW + 0.01f) x = 0, inRow = 0, ++row;
    L.cells.push_back({i, row, x, w});
    x += w + gap + (inRow++ < L.spread ? 1.0f : 0.0f);
  }
  L.rows = row + 1;
  L.perRow = 0;
  for (const Cell& c : L.cells) L.perRow += c.row == 0;
  if (x > 0 && x + in.addButtonW > L.contentW + 0.01f) L.addRow = row + 1, L.addX = 0;
  else L.addRow = row, L.addX = x;
  // Heights: the inspector stacks below when both it and one comfortable row fit.
  const float comfort = minRowHeight(in);
  L.showInspector = in.height >= comfort + in.bandH + 2 * in.padding + kInspectorMinH;
  const float most = inspectorDragMaxH(in);
  L.inspectorH = !L.showInspector ? 0.0f
                 : in.inspectorH > 0 ? std::floor(gl::clampSafe(in.inspectorH, kInspectorMinH, most))
                                     : std::floor(gl::clampSafe(in.height * 0.40f, kInspectorMinH, std::min(kInspectorMaxH, most)));
  L.stripsH = in.height - L.inspectorH;
  // (the row after the last one shown starts at the pane's edge: none peeks in)
  const float area = L.stripsH - in.padding;
  const int rowsShown = L.rows;
  // Rows that fit at a comfortable height share the area; more rows scroll, one
  // screenful at a time, never below the minimum strip.
  const int rowsFit = std::max(1, static_cast<int>(std::floor(area / (comfort + in.bandH + kRowGap))));
  const int share = std::min(rowsShown, rowsFit);
  L.rowH = std::max(in.minStripH, area / static_cast<float>(share) - in.bandH - kRowGap);
  L.rowH = std::floor(L.rowH);
  L.rowPitch = in.bandH + L.rowH + kRowGap;
  return L;
}

std::vector<bool> toolbarFit(float room, const std::vector<ToolbarItem>& items) {
  std::vector<bool> show(items.size(), false);
  std::vector<size_t> by(items.size());
  for (size_t i = 0; i < by.size(); ++i) by[i] = i;
  std::stable_sort(by.begin(), by.end(), [&](size_t a, size_t b) { return items[a].rank < items[b].rank; });
  float left = room;
  for (size_t i : by) {
    left -= items[i].w;
    if (left < 0) break;
    show[i] = true;
  }
  return show;
}

int perRow(int strips, int rows) {
  rows = std::clamp(rows, 1, 4);
  return strips > 0 ? (strips + rows - 1) / rows : 0;
}

float stripBaseW(int stripSize) { return stripSize == 0 ? 54.0f : stripSize == 2 ? 96.0f : 66.0f; }
float stripMaxW(int stripSize) { return stripSize == 0 ? 64.0f : stripSize == 2 ? 124.0f : 84.0f; }
float inspectorMinW(int stripSize) { return stripSize == 0 ? kInspectorCompactW : kInspectorMinW; }

float inspectorDragMaxW(float width, int stripSize) {
  const float lo = inspectorMinW(stripSize);
  return std::floor(gl::clampSafe(width - kStripsMinW, lo, kInspectorMostW));
}

const char* inspectorWidthKey(int stripSize) {
  return stripSize == 0 ? "ui.mixerInspectorW.compact" : stripSize == 2 ? "ui.mixerInspectorW.wide" : "ui.mixerInspectorW";
}

namespace {
// `n` strips side by side, `slim` of them slim, gaps between them included.
float runW(const WideInput& in, int n, int slim, float w) {
  return n <= 0 ? 0.0f : static_cast<float>(n - slim) * w + static_cast<float>(slim) * in.slimW + static_cast<float>(n - 1) * in.gap;
}
// The master zone with the line after it.
float leftW(const WideInput& in, float w) {
  float x = w + in.masterExtra + in.dividerW;
  if (const int n = in.left + in.leftSlim; n > 0) x += in.gap + runW(in, n, in.leftSlim, w);
  return x;
}
float rightW(const WideInput& in, float w) {
  const int n = in.right + in.rightSlim;
  return n > 0 ? runW(in, n, in.rightSlim, w) + in.gap : 0.0f;
}
int slimIn(const WideInput& in, int from, int to) {
  int c = 0;
  for (int k = from; k < to; ++k) c += in.middle[static_cast<size_t>(k)] ? 1 : 0;
  return c;
}
}  // namespace

Wide wide(const WideInput& in) {
  Wide o;
  const float base = stripBaseW(in.size), most = stripMaxW(in.size);
  const int mid = static_cast<int>(in.middle.size()), rows = std::clamp(in.rows, 1, 4), per = perRow(mid, rows);
  float insp = 0;
  if (in.inspector) {
    const float lo = inspectorMinW(in.size), hi = inspectorDragMaxW(in.width, in.size);
    insp = std::floor(in.preferred > 0 ? gl::clampSafe(in.preferred, lo, hi)
                      : in.size == 0   ? lo
                                       : std::clamp(in.width * 0.27f, kInspectorMinW, kInspectorMaxW));
  }
  // The widest row at the starting width sets the content's width.
  int from = 0, to = 0;
  float widest = -1;
  for (int r = 0; r < rows && per > 0; ++r) {
    const int f = r * per, t = std::min(mid, f + per);
    if (f >= t) break;
    if (const float w = runW(in, t - f, slimIn(in, f, t), base); w > widest) widest = w, from = f, to = t;
  }
  const int n = to - from, slim = slimIn(in, from, to);
  auto content = [&](float w) { return 2 * in.padding + leftW(in, w) + runW(in, n, slim, w) + in.gap + in.addW + rightW(in, w) + in.tail; };
  const float room = std::floor(in.width) - insp - in.bar - kPaneGap;
  float left = 0;  // pixels the strips leave
  if (content(base) <= room) {
    o.stripW = base;
    while (o.stripW + 1 <= most && content(o.stripW + 1) <= room) o.stripW += 1;
    o.whole = n;
    left = room - content(o.stripW);
  } else {
    o.scrolls = true;
    o.stripW = base;
    // As many whole strips as fit, stretched to end at the pane's edge.
    for (int k = n; k >= 1; --k) {
      const int s = slimIn(in, from, from + k);
      auto end = [&](float w) { return in.padding + leftW(in, w) + runW(in, k, s, w) + kPaneEnd; };
      if (end(base) > room) continue;
      while (o.stripW + 1 <= most && end(o.stripW + 1) <= room) o.stripW += 1;
      o.whole = k;
      left = room - end(o.stripW);
      break;
    }
  }
  o.masterW = o.stripW + in.masterExtra;
  if (o.stripW >= most && in.inspector) {  // the strips are at their limit: the inspector takes more
    const float more = std::min(left, std::max(0.0f, kInspectorMostW - insp));
    insp += more, left -= more;
  }
  o.spread = o.stripW >= most || o.whole < 2 ? 0 : gl::clampSafe(static_cast<int>(left), 0, o.whole - 1);
  if (o.scrolls && o.stripW < most) o.lead = std::max(0.0f, left - static_cast<float>(o.spread));
  o.inspectorW = insp;
  o.stripsW = in.width - insp - kPaneGap;
  o.contentW = content(o.stripW) + static_cast<float>(o.spread) + o.lead;
  return o;
}

float leftDockW(const WideInput& in, const Wide& w) { return leftW(in, w.stripW) - w.stripW - in.masterExtra - in.dividerW; }

float middleX(const WideInput& in, const Wide& w, int k) {
  const int per = perRow(static_cast<int>(in.middle.size()), in.rows);
  if (per <= 0 || k <= 0) return 0;
  const int f = k / per * per, c = k - f;
  if (c == 0) return 0;
  return runW(in, c, slimIn(in, f, k), w.stripW) + in.gap + static_cast<float>(std::min(c, w.spread));
}

float stackBelow(int stripSize, bool inspector, float masterExtra) {
  WideInput in;
  in.masterExtra = masterExtra;
  const float b = stripBaseW(stripSize);
  const float need = in.padding + leftW(in, b) + runW(in, 4, 0, b) + kPaneEnd + kPaneGap + (inspector ? inspectorMinW(stripSize) : 0.0f);
  return std::max(kColumnBelow, std::ceil(need));
}

Height stripHeight(const HeightInput& in) {
  Height o;
  auto list = [&](int rows) { return rows > 0 ? static_cast<float>(rows) * in.slotRowH + in.slotBoxPad : 0.0f; };
  o.wave = in.waveH > 0;
  o.slotRows = in.slotRows <= 0 ? 0 : gl::clampSafe(in.slotRows, 1, in.slotRowsMax);
  auto fader = [&] { return in.height - in.fixedH - list(o.slotRows) - (o.wave ? in.waveH : 0.0f); };
  if (fader() < kFaderKeep) o.wave = false;
  while (o.slotRows > 2 && fader() < kFaderKeep) --o.slotRows;
  if (o.slotRows > 0)
    while (o.slotRows < in.slotRowsMax && fader() - in.slotRowH >= kFaderEasy) ++o.slotRows;
  o.faderH = std::floor(std::clamp(fader(), kFaderMin, kFaderMost));
  o.stripH = in.fixedH + list(o.slotRows) + (o.wave ? in.waveH : 0.0f) + o.faderH;
  return o;
}

bool sectionFolded(double setting, bool autoFolded) { return setting < 0 ? autoFolded : setting >= 0.5; }

std::string eqSummary(const float gain[3], const float freq[3], const char* flat, const char* more) {
  int big = -1, on = 0;
  for (int b = 0; b < 3; ++b) {
    if (gain[b] == 0.0f) continue;
    ++on;
    if (big < 0 || std::fabs(gain[b]) > std::fabs(gain[big])) big = b;
  }
  if (big < 0) return flat;
  char f[32];
  const double hz = freq[big];
  if (hz >= 1000.0)
    std::snprintf(f, sizeof f, "%.1fk", hz / 1000.0);
  else
    std::snprintf(f, sizeof f, "%d", static_cast<int>(std::lround(hz)));
  char b[96];
  std::snprintf(b, sizeof b, "%+.1f dB at %s", static_cast<double>(gain[big]), f);
  std::string out = b;
  if (on > 1) out += ", " + std::to_string(on - 1) + " " + more;
  return out;
}

ScrollPlace scrollPlace(const std::vector<float>& from, const std::vector<float>& to, float scroll, float most, float pane, int selected) {
  ScrollPlace p;
  p.end = most > 0.5f && scroll >= most - 0.5f;
  if (scroll > 0.5f)
    for (size_t k = 0; k < from.size(); ++k)
      if (from[k] >= scroll - 0.5f) {
        p.strip = static_cast<int>(k), p.into = from[k] - scroll;
        break;
      }
  if (const size_t k = static_cast<size_t>(selected); selected >= 0 && k < from.size()) p.selected = from[k] >= scroll - 0.5f && to[k] <= scroll + pane + 0.5f;
  return p;
}

float scrollRest(const std::vector<float>& stops, float at) {
  float best = at, off = -1;
  for (float s : stops)
    if (const float d = std::fabs(s - at); off < 0 || d < off) best = s, off = d;
  return best;
}

float scrollStep(const std::vector<float>& stops, float at, float px) {
  float best = at, off = -1;
  for (float s : stops) {
    if (px > 0 ? s <= at + 0.5f : s >= at - 0.5f) continue;
    if (const float d = std::fabs(s - (at + px)); off < 0 || d < off) best = s, off = d;
  }
  return best;
}

float scrollFor(const ScrollPlace& at, const std::vector<float>& from, const std::vector<float>& to, float most, float pane, int selected) {
  float s = at.end ? most : 0.0f;
  if (const size_t k = static_cast<size_t>(at.strip); !at.end && at.strip >= 0 && k < from.size()) s = from[k] - at.into;
  if (const size_t k = static_cast<size_t>(selected); at.selected && selected >= 0 && k < from.size()) {
    if (to[k] > s + pane) s = to[k] - pane;
    if (from[k] < s) s = from[k];
  }
  return std::floor(gl::clampSafe(s, 0.0f, std::max(0.0f, most)));
}

float masterZoneH(int rows, float rowH, float bandH, float rowGap) {
  const float r = static_cast<float>(std::clamp(rows, 1, 4));
  return r * rowH + (r - 1) * (bandH + rowGap);
}

}  // namespace gl::mixlayout
