// Gridline - K-247: the LFO board (see LfoUi.h).
#include "A11yGraphUi.h"  // K-475
#include "PlotDot.h"
#include "ButtonFace.h"
#include "LfoUi.h"
#include "EdgeFade.h"
#include "LayoutAudit.h"
#include "ModRing.h"
#include "../packs/modulation/modulation_ui.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/A11yFocus.h"
#include "../core/ClampSafe.h"
#include "../core/I18n.h"
#include "A11yTree.h"
#include "imgui_hooks/ImGuiItemHook.h"
#include "Keys.h"
#include "../core/Lfo.h"
#include "../core/Macros.h"
#include "../core/Params.h"
#include "App.h"
#include "CurveUi.h"
#include "PluginUI.h"
#include "LayoutPresets.h"
#include "TrackerView.h"
#include "LayoutShellUi.h"
#include "LayoutStyleUi.h"
#include "../core/Presets.h"
#include "ButtonFace.h"
#include "Theme.h"
#include "TrackerLook.h"
#include "TrackerPages.h"
#include "Widgets.h"

namespace gl::lfoui {

using theme::pal;
using i18n::tr;

namespace {

constexpr float kPi = 3.14159265f;
constexpr const char* kPayload = "GL_LFO";

// ---- board state (this run) ----------------------------------------------
ObjectId gSelected = kNoId;
int gFilter = 0;        // 0 all, 1 moving now, 2 no targets, 3 this channel (K-476 M4)
// K-476 M4: the board shows its sources (cards) or the Links list; the list's filter (0 all, 1 this
// channel, 2 installed plugins) and its chosen link.
int gMode = 0;
int gLinkFilter = 0;
uint64_t gLinkSel = 0;
struct DevLinkRow {
  ParamId pid;
  std::string owner, name;
  float y = 0;
  float nameEnd = 0, chip0 = 0;  // the name's right end, the first link button's left edge
  std::vector<std::pair<uint64_t, ImVec2>> chips;  // link id, chip middle
  std::vector<uint64_t> hidden;  // the links behind "+N"
  int more = 0;
  ImVec2 moreAt;
  bool notInView = false;  // M4c: "Not in view · Show the knob" shown; its button's middle
  ImVec2 showAt;
  float end = 0, right = 0;  // the rightmost thing drawn on the row, and where the row ends
  std::vector<float> labelOff;  // each link pill's label start, from the pill's left edge
  std::vector<float> nameGap;   // each pill's ink gap between its name and its depth
};
std::vector<DevLinkRow> gDevLinks;
float gDevLabelOff = 0;
std::string gDevPageTitle;  // the Tracker page's title drawn last ("lfo page")
bool gDevBoardLabel = false;  // the board's toolbar drew its own name last frame  // the last link pill's label start, from its left edge (TextButton centres it)
// M4c: Show the knob, when the floating board itself covers the knob: the board moves aside (next frame), clear of it.
bool gAside = false;
ImVec2 gAsideC;
float gAsideR = 0;
std::vector<std::pair<uint64_t, ImVec2>> gDevMore;  // the "+N" list's items drawn last
int gDevHeaderTargets = -1;  // the toolbar's target count drawn last
std::vector<ParamId> linkRows(App& a);
int gSort = 0;          // 0 board order, 1 name, 2 most targets
int gView = 0;          // 0 cards, 1 compact
bool gPopOut = false;   // Studio: undock to a floating full board next frame
int gPopSize = 0;       // frames left to hold the popped-out size (undocking resizes once)
bool gDockBack = false; // Studio: back beside the mixer next frame
char gSearch[96] = {};
// The popovers: the target settings (LFO, target) and the add-target list (LFO).
ObjectId gSetLfo = kNoId;
ParamId gSetTarget{};
bool gOpenSettings = false;
ObjectId gAddLfo = kNoId;
bool gOpenAdd = false;
char gAddSearch[96] = {};
int gAddCat = 0;
std::deque<ParamId> gTouched;  // recently moved controls (newest first), for "Touched"
// Rename in place.
ObjectId gRename = kNoId;
char gRenameBuf[64] = {};
// Dev: what the last frame drew.
struct DevCard {
  ObjectId id;
  ImVec2 mn, mx, handle;
  std::vector<std::pair<ParamId, ImVec2>> chips;
  ImVec2 add, depth;
  // A target row's parts, left to right on one line: name, amount bar, curve (or 0 wide), amount text.
  struct Row { float lab0, lab1, bar0, bar1, crv0, crv1, amt0, amt1; };
  std::vector<Row> rows;
};
std::vector<DevCard> gDevCards;
DevCard gDevInsp{};  // the inspector's target rows (kept out of the card list)
// K-476 M4: the Misc page's home row drawn last ("lfo home").
ObjectId gDevHomeOwner = kNoId;
std::vector<std::pair<ObjectId, ImVec2>> gDevHome;
int gDevHomeFrame = -1;
bool gDevCompact = false;
int gDevCols = 0;
ImVec2 gDevWin0, gDevWin1;
ImVec2 gPopAt(-1, -1);  // where the next popover opens (a dev command: under its chip); else at the mouse
ObjectId gPickLfo = kNoId;  // Pick on screen: the LFO whose next clicked knob becomes a target
// K-476 M9(5): Pick on screen by keyboard. The controls that can take the picked source, as drawn since the last
// board frame (their rectangles in reading order: a11y::targetOrder), and the current one (Tab / Shift+Tab move it,
// Enter links it, the pointer moving over a control makes it current).
struct PickItem {
  a11y::FocusItem f;
  ParamId pid;
  ImGuiID root = 0;  // its window (root)
  bool round = false;
  ImVec2 c;          // round: the face's centre and radius; else f's rectangle is the face
  float r = 0;
  ImGuiID scroller = 0;  // the nearest window round it that scrolls vertically (0: none)
  float contentY = 0;    // its top in that window's content (screen y + the window's scroll)
  ImGuiID scrollerX = 0;  // the same, sideways (the Mixer's strips)
  float contentX = 0;
};
std::vector<PickItem> gPickNow, gPickPrev;
// K-476 M9(5): Tab past the last stop of a pane that scrolls on: the pane moves one row and the next frames' stops say
// where the focus lands (the first below / the last above `contentY` in that pane).
struct PickScroll {
  ImGuiID win = 0;
  float contentY = 0;
  int dir = 0, frames = 0;
  bool ends = false;  // to the pane's very first (dir > 0) or last stop
};
PickScroll gPickScroll;
// The same sideways: strips scrolled out of a pane are not drawn, so its rows go on past its edge. `contentX`: the focus
// lands on the first stop of the row at `y0` (its middle: `y1`) past it on the `dir` side; `ends`: a new row, from its very first
// (dir > 0) or last stop.
struct PickScrollX {
  ImGuiID win = 0;
  float contentX = 0, y0 = 0, y1 = 0;
  int dir = 0, frames = 0;
  bool ends = false;
};
PickScrollX gPickScrollX;
PickItem gPickFrom;  // the stop such a scroll left from (it may be out of view when the scroll finds no other)
bool gPickReveal = false;  // the focus just moved: show its stop whole (its pane scrolls the least it must)
// Every item drawn while the pick waits (the ImGui item hook): the neighbours a pick ring keeps clear of.
struct PickNeighbour {
  ImGuiID id = 0, root = 0;
  ImVec2 mn, mx;
  ImRect clip;  // the part of its pane that shows
};
std::vector<PickNeighbour> gNbNow, gNbPrev;
void onPickItem(ImGuiID id, ImVec2 mn, ImVec2 mx) {
  const ImGuiWindow* w = GImGui->CurrentWindow;
  if (!w || !(mx.x > mn.x) || !(mx.y > mn.y)) return;
  gNbNow.push_back({id, w->RootWindow ? w->RootWindow->ID : w->ID, mn, mx, w->ClipRect});
}
// The rings drawn (the geometry check "lfo pickcheck"): a round one by its centre and outer radius, else its outer rectangle.
struct PickRing {
  ImGuiID id = 0, root = 0;
  bool round = false;
  bool linked = false;  // the control shows its own links' rings outside its face
  ImVec2 c, mn, mx;
  float rOut = 0, rFace = 0;
  ImRect clip;  // the part of its pane that shows
  ImU32 col = 0;
  float out = 0;  // the ring's outer edge past the face (negative: inside it)
  bool shows() const { return clip.Overlaps(round ? ImRect(c.x - rOut, c.y - rOut, c.x + rOut, c.y + rOut) : ImRect(mn, mx)); }
  ImRect face() const { return round ? ImRect(c.x - rFace, c.y - rFace, c.x + rFace, c.y + rFace) : ImRect(mn.x + out, mn.y + out, mx.x - out, mx.y - out); }
  float reach() const { return round ? 2.0f * rOut : std::max(mx.x - mn.x, mx.y - mn.y); }
};
std::vector<PickRing> gRingNow, gRingPrev;
ImGuiID gPickCur = 0;
ImGuiID gPickSaid = 0;  // the control last said to the screen reader (the keys' only: a pointer hover says nothing)
ObjectId gPickSaidFor = kNoId;  // the pick whose start was said
bool gPickKeyed = false;  // the current control came from the keys (its line goes to the status bar, not a tooltip)
std::string gPickLine;  // the pick's tooltip (the accessibility tree's status beside the current control)
// K-476 M9(5) review: a layout without a status line shows the pick's line in the board toolbar, in place of its left
// group (the count, Sources | Links, + New LFO and its menu), which a pick does not use: its name part, and its keys part
// whole or, when that does not fit the toolbar's two lines, the short form. gLeftW: the full toolbar's left group's width as drawn
// last, and the frame the toolbar last showed the line.
std::string gPickName, gPickKeys;
float gLeftW = 0;
float gPickBarArea = 0;
int gPickBarFrame = -10;
struct PickBar {
  std::vector<std::string> lines;
  bool shortKeys = false, overflow = false;
};
PickBar gPickBarLast;
// Words of `text` into lines no wider than `w` (a word wider than it gets a line of its own: overflow).
std::vector<std::string> wrapWords(const std::string& text, float w, bool& over) {
  std::vector<std::string> lines;
  std::string cur;
  size_t i = 0;
  while (i < text.size()) {
    size_t j = text.find(' ', i);
    if (j == std::string::npos) j = text.size();
    const std::string word = text.substr(i, j - i);
    i = j + 1;
    if (word.empty()) continue;
    const std::string tryLine = cur.empty() ? word : cur + " " + word;
    if (cur.empty() || ImGui::CalcTextSize(tryLine.c_str()).x <= w) cur = tryLine;
    else lines.push_back(cur), cur = word;
    if (ImGui::CalcTextSize(word.c_str()).x > w) over = true;
  }
  if (!cur.empty()) lines.push_back(cur);
  if (lines.size() == 2) {  // two lines: the break that makes them most even (no lone word on the second)
    std::vector<std::string> words;
    for (size_t a = 0, b2; a < text.size(); a = b2 + 1) {
      b2 = text.find(' ', a);
      if (b2 == std::string::npos) b2 = text.size();
      if (b2 > a) words.push_back(text.substr(a, b2 - a));
    }
    float best = FLT_MAX;
    for (size_t k = 1; k < words.size(); ++k) {
      std::string l1, l2;
      for (size_t q = 0; q < words.size(); ++q) (q < k ? l1 : l2) += ((q < k ? l1 : l2).empty() ? "" : " ") + words[q];
      const float w1 = ImGui::CalcTextSize(l1.c_str()).x, w2 = ImGui::CalcTextSize(l2.c_str()).x;
      if (w1 <= w && w2 <= w && std::max(w1, w2) < best) best = std::max(w1, w2), lines = {l1, l2};
    }
  }
  return lines;
}
// The pick's line for the toolbar, in at most two lines of width `w` (coordinator 12-18): the name on the first line
// and the keys on the second, the break at the separator between them (the short keys when the long ones do not fit
// a line); only a name that needs two lines of its own is split, evenly, with the short keys after it.
PickBar pickBarLines(const std::string& name, const std::string& keys, float w) {
  PickBar b;
  const std::string shortKeys = tr("Enter \xC2\xB7 Tab \xC2\xB7 Esc");
  if (ImGui::CalcTextSize(name.c_str()).x <= w) {
    const bool longFits = ImGui::CalcTextSize(keys.c_str()).x <= w;
    b.shortKeys = !longFits;
    b.lines = {name, longFits ? keys : shortKeys};
    b.overflow = !longFits && ImGui::CalcTextSize(shortKeys.c_str()).x > w;
    return b;
  }
  b.shortKeys = true;
  b.lines = wrapWords(name + " \xC2\xB7 " + shortKeys, w, b.overflow);
  if (b.lines.size() > 2) b.overflow = true;
  return b;
}
constexpr ImGuiID kPickOwner = 0x4B343736u;  // the keys the pick takes (Tab, Enter) while it waits
// Under the last item: where a chip's popover opens.
ImVec2 underItem() { return ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 4); }

bool trackerLook() { return layoutui::active() == layout::Preset::Tracker; }

ImFont* monoFont(App& a) { return a.fontMono ? a.fontMono : ImGui::GetFont(); }

float fsLabel() { return std::min(theme::kFontLabel, ImGui::GetFontSize()); }

void text(ImDrawList* dl, ImFont* f, float size, ImVec2 p, ImU32 c, const char* s) {
  dl->AddText(f, size, ImVec2(std::round(p.x), std::round(p.y)), c, s);
}
float textW(ImFont* f, float size, const char* s) { return f->CalcTextSizeA(size, FLT_MAX, 0, s).x; }
// `s` cut to `maxW` (with an ellipsis) in font `f` at `size`.
const char* fit(ImFont* f, float size, const char* s, float maxW) {
  ImGui::PushFont(f, size);
  const char* r = theme::fitText(s, maxW);
  ImGui::PopFont();
  return r;
}

// The target's move as a chip's amount: "+40%", "-60%", "±25%", "20 to 80%".
std::string amountText(const ModLink& l) {
  char b[48];
  if (l.mode == kModAbsolute) {
    std::snprintf(b, sizeof b, "%d to %d%%", static_cast<int>(std::lround(l.min * 100)), static_cast<int>(std::lround(l.max * 100)));
    return b;
  }
  const int pc = static_cast<int>(std::lround(std::fabs(l.amount) * 100));
  const bool neg = (l.amount < 0) != l.invert;
  if (l.direction == kModBothWays) std::snprintf(b, sizeof b, "\xC2\xB1%d%%", pc);
  else if (l.direction == kModUpOnly) std::snprintf(b, sizeof b, "%s%d%%", neg ? "-" : "+", pc);
  else std::snprintf(b, sizeof b, "%s%d%%", neg ? "+" : "-", pc);
  return b;
}

std::string restartNote(const Song& s, const SongLfo& l) {
  if (l.kind == LfoKind::Random) {  // 0.7.8: when it draws a new value
    char b[160];
    switch (l.trigger) {
      case RandomTrigger::Tempo: std::snprintf(b, sizeof b, tr("a new value every %s"), lfo::rateLabel(l).c_str()); return b;
      case RandomTrigger::Hz: std::snprintf(b, sizeof b, tr("a new value %s"), lfo::rateLabel(l).c_str()); return b;
      case RandomTrigger::Roll: return tr("a new value when you roll");
      default: break;
    }
    const Channel* ch = s.channel(l.noteChannel);
    if (!ch) return tr("a new value on every note");
    std::snprintf(b, sizeof b, tr("a new value on %s notes"), ch->name.c_str());
    return b;
  }
  if (l.kind == LfoKind::Envelope) {  // K-476 M2
    const Channel* ch = s.channel(l.noteChannel);
    if (!ch) return tr("follows every note");
    char b[160];
    std::snprintf(b, sizeof b, tr("follows %s notes"), ch->name.c_str());
    return b;
  }
  if (l.restart == LfoRestart::EachBar) return tr("restarts every bar");
  if (l.restart == LfoRestart::Free) return tr("runs freely");
  if (l.restart == LfoRestart::OnPlay) return tr("locked to the song");
  const Channel* ch = s.channel(l.noteChannel);
  if (!ch) return tr("restarts on every note");
  char b[160];
  std::snprintf(b, sizeof b, tr("restarts on %s notes"), ch->name.c_str());
  return b;
}

int targetCount(const Song& s) {
  int n = 0;
  for (const ModLink& l : s.modLinks) n += l.isLfo() && s.lfo(l.sourceOwner) ? 1 : 0;
  return n;
}

bool moving(App& a, const SongLfo& l) {
  const auto rt = a.builder.lfoRuntime(l.id);
  return l.on && rt && rt->running.load(std::memory_order_relaxed) && !lfo::linksOf(a.doc.song(), l.id).empty();
}

// The LFO's output for the picture (x 0..cycles), as the engine plays it.
float waveAt(const SongLfo& l, const lfo::DrawnTable* table, double x) {
  const double ph = x + static_cast<double>(l.phase) / 360.0;
  const double cyc = std::floor(ph);
  const float raw = lfo::shapeValue(l.shape, ph - cyc, static_cast<uint64_t>(std::max(0.0, cyc)), l.pulseWidth, l.randomSteps, l.seed,
                                    table);
  return lfo::shapeOutput(raw, l.depth, l.offset, l.unipolar, 1.0f);
}

void drawSourceTrace(App& a, ImDrawList* dl, ImVec2 mn, ImVec2 mx, const SongLfo& l, float cycles, bool grid, bool dot);
// 0.7.8: a Chaos or Random source's output at x (cycles: Chaos's walk, Random's trigger number), as
// the engine plays it. Random's glide is drawn as the engine's smoothing over a step of the rate.
float sourceAt(const SongLfo& l, double x, double bpm) {
  float raw = 0;
  if (l.kind == LfoKind::Chaos) {
    raw = lfo::chaosValue(l.seed, x, l.character);
  } else {
    const double fl = std::floor(std::max(0.0, x));
    const uint64_t k = static_cast<uint64_t>(fl);
    raw = lfo::randomSample(l.seed, k, l.centred, l.quantise);
    if (l.smoothMs > 0 && k > 0) {
      const bool clocked = l.trigger == RandomTrigger::Tempo || l.trigger == RandomTrigger::Hz;
      SongLfo c = l;
      c.tempoSync = l.trigger == RandomTrigger::Tempo;
      const double stepS = clocked ? 1.0 / std::max(0.01, lfo::rateHz(c, bpm)) : 0.5;  // (notes and rolls: about half a second apart)
      const float prev = lfo::randomSample(l.seed, k - 1, l.centred, l.quantise);
      const double f = (x - fl) * stepS / (l.smoothMs * 0.001);
      raw = static_cast<float>(prev + (raw - prev) * (1.0 - std::exp(-f)));
    }
  }
  return lfo::shapeOutput(raw, l.depth, l.offset, l.unipolar, 1.0f);
}

// The wave picture in [mn, mx]: `cycles` cycles in the LFO's colour over an eighths grid, filled
// under the line, the live dot at the engine's phase. (0.7.8: Chaos shows twice as many cycles of its
// walk and Random four times as many steps, round where they are now.)
constexpr float kDotR = 5.0f;  // K-535: the position dot (radius 4) and its outline, kept inside the plot
void drawEnvelope(App& a, ImDrawList* dl, ImVec2 mn, ImVec2 mx, const SongLfo& l, bool grid, bool dot);
void drawWave(App& a, ImDrawList* dl, ImVec2 mn, ImVec2 mx, const SongLfo& l, float cycles, bool grid, bool dot) {
  if (l.kind == LfoKind::Envelope) {  // K-476 M2
    drawEnvelope(a, dl, mn, mx, l, grid, dot);
    return;
  }
  if (l.kind != LfoKind::Lfo) {
    drawSourceTrace(a, dl, mn, mx, l, cycles * (l.kind == LfoKind::Chaos ? 2.0f : 4.0f), grid, dot);
    return;
  }
  const auto& P = pal();
  const ImU32 c = colour(l.colour);
  lfo::DrawnTable table{};
  const bool drawn = l.shape == LfoShape::Drawn;
  if (drawn) lfo::buildTable(l, table);
  const float pad = 6.0f, w = mx.x - mn.x, h = mx.y - mn.y;
  const float y0 = mn.y + pad, y1 = mx.y - pad;
  auto yOf = [&](float v) { return y1 - (v + 1.0f) * 0.5f * (y1 - y0); };
  if (grid) {
    for (int k = 1; k < 8; ++k) {
      const float x = std::round(mn.x + w * static_cast<float>(k) / 8.0f) + 0.5f;
      dl->AddLine(ImVec2(x, mn.y + 1), ImVec2(x, mx.y - 1), theme::withAlpha(P.text, k % 4 == 0 ? 0.09f : 0.05f));
    }
    const float ym = std::round(yOf(0)) + 0.5f;
    dl->AddLine(ImVec2(mn.x + 1, ym), ImVec2(mx.x - 1, ym), theme::withAlpha(P.text, 0.07f));
  }
  const int n = std::max(16, static_cast<int>(w));
  std::vector<ImVec2> pts;
  pts.reserve(static_cast<size_t>(n) + 1);
  for (int i = 0; i <= n; ++i) {
    const double x = static_cast<double>(i) / n * cycles;
    pts.emplace_back(mn.x + w * static_cast<float>(i) / static_cast<float>(n), yOf(waveAt(l, drawn ? &table : nullptr, x)));
  }
  const float base = yOf(l.unipolar ? 0.0f : 0.0f);
  for (int i = 0; i + 1 < static_cast<int>(pts.size()); ++i) {  // the fill: one quad a column
    const ImVec2 p0 = pts[static_cast<size_t>(i)], p1 = pts[static_cast<size_t>(i) + 1];
    dl->AddQuadFilled(ImVec2(p0.x, base), p0, p1, ImVec2(p1.x, base), theme::withAlpha(c, l.on ? 0.13f : 0.06f));
  }
  dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), l.on ? c : theme::withAlpha(c, 0.45f), ImDrawFlags_None, 1.6f);
  if (!dot) return;
  const auto rt = a.builder.lfoRuntime(l.id);
  if (!rt || !l.on) return;
  // K-538: the dot rides the drawn line. The engine's phase already holds the LFO's phase offset, and the line
  // is drawn from x + offset (waveAt): the dot's x is the phase less the offset, its y the line's at that x (the
  // engine's output also carries the smoothing and fade-in, which the line does not draw).
  const double ph = static_cast<double>(rt->phaseUi.load(std::memory_order_relaxed));
  const bool run = rt->running.load(std::memory_order_relaxed);
  double xd = ph - static_cast<double>(l.phase) / 360.0;
  xd -= std::floor(xd);
  // K-535: the dot's centre a radius (and its outline) inside the plot at the wrap; its y the line's at that x
  const float dx = plotdot::x(mn.x, mx.x, xd / std::max(1.0f, cycles), kDotR);
  xd = plotdot::fracAt(mn.x, mx.x, dx) * std::max(1.0f, cycles);
  const ImVec2 dc(dx, yOf(waveAt(l, drawn ? &table : nullptr, xd)));
  pui::devDotSet("lfo." + std::to_string(l.id), dc, pts.data(), static_cast<int>(pts.size()), run);
  if (run) dl->AddLine(ImVec2(dx, mn.y + 1), ImVec2(dx, mx.y - 1), theme::withAlpha(c, 0.35f));
  dl->AddCircleFilled(dc, 4.0f, run ? c : theme::withAlpha(c, 0.5f), 16);
  dl->AddCircle(dc, 4.0f, P.surface950, 16, 1.0f);
  (void)h;
}

// K-476 M2: an envelope's picture: one note held for its attack and decay plus a hold, then released, played
// through the engine's own stage machine (lfo::envAdvance), so the line is what plays; the live dot on the
// segment the engine is in, at its level now.
void drawEnvelope(App& a, ImDrawList* dl, ImVec2 mn, ImVec2 mx, const SongLfo& l, bool grid, bool dot) {
  const auto& P = pal();
  const ImU32 c = colour(l.colour);
  const float pad = 6.0f, w = mx.x - mn.x;
  const float y0 = mn.y + pad, y1 = mx.y - pad;
  auto yOf = [&](double v) { return y1 - static_cast<float>(std::clamp(v, 0.0, 1.0)) * (y1 - y0); };
  lfo::EnvSettings es;
  es.attackMs = l.attackMs, es.decayMs = l.decayMs, es.sustain = l.sustain, es.releaseMs = l.releaseMs;
  // The time axis: attack and decay, a hold as long as both (at least a quarter of the whole), the release.
  const double ad = std::max(1.0, static_cast<double>(l.attackMs + l.decayMs));
  const double hold = std::max(ad, (ad + l.releaseMs) / 3.0);
  const double total = ad + hold + std::max(1.0, static_cast<double>(l.releaseMs));
  if (grid)
    for (const double t : {static_cast<double>(l.attackMs), ad, ad + hold}) {
      const float gx = std::round(mn.x + w * static_cast<float>(t / total)) + 0.5f;
      dl->AddLine(ImVec2(gx, mn.y + 1), ImVec2(gx, mx.y - 1), theme::withAlpha(P.text, 0.07f));
    }
  const int n = std::max(16, static_cast<int>(w));
  lfo::EnvState e;
  std::vector<ImVec2> pts;
  pts.reserve(static_cast<size_t>(n) + 1);
  const double dt = total / n * 0.001;
  pts.emplace_back(mn.x, yOf(l.offset));
  for (int i = 1; i <= n; ++i) {
    const double t = total * i / n;
    const double v = lfo::envAdvance(e, es, t <= ad + hold, i == 1, 1.0f, dt);
    pts.emplace_back(mn.x + w * static_cast<float>(i) / static_cast<float>(n), yOf(v * l.depth + l.offset));
  }
  const float base = yOf(0);
  for (int i = 0; i + 1 < static_cast<int>(pts.size()); ++i) {
    const ImVec2 p0 = pts[static_cast<size_t>(i)], p1 = pts[static_cast<size_t>(i) + 1];
    dl->AddQuadFilled(ImVec2(p0.x, base), p0, p1, ImVec2(p1.x, base), theme::withAlpha(c, l.on ? 0.13f : 0.06f));
  }
  dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), l.on ? c : theme::withAlpha(c, 0.45f), ImDrawFlags_None, 1.6f);
  if (!dot) return;
  const auto rt = a.builder.lfoRuntime(l.id);
  if (!rt || !l.on || !rt->running.load(std::memory_order_relaxed)) return;
  const auto stage = static_cast<lfo::EnvStage>(static_cast<int>(rt->phaseUi.load(std::memory_order_relaxed)));
  const double lv = rt->xUi.load(std::memory_order_relaxed);
  if (stage == lfo::EnvStage::Idle) return;
  double t = 0;  // where on the picture the engine is
  const double sus = std::clamp(static_cast<double>(l.sustain), 0.0, 1.0);
  switch (stage) {
    case lfo::EnvStage::Attack: t = l.attackMs * lv; break;
    case lfo::EnvStage::Decay: t = l.attackMs + (sus < 1 ? l.decayMs * (1.0 - lv) / (1.0 - sus) : 0.0); break;
    case lfo::EnvStage::Sustain: t = ad + hold * 0.5; break;
    default: t = ad + hold + (sus > 0 ? l.releaseMs * (1.0 - std::min(1.0, lv / sus)) : 0.0); break;
  }
  const ImVec2 dc(plotdot::x(mn.x, mx.x, std::clamp(t / total, 0.0, 1.0), kDotR), yOf(lv * l.depth + l.offset));  // K-535: inside the plot
  dl->AddCircleFilled(dc, 4.0f, c, 16);
  dl->AddCircle(dc, 4.0f, P.surface950, 16, 1.0f);
}

// 0.7.8: a Chaos source's trace or a Random source's steps over `cycles` (cycles of the walk, steps),
// from where it is now (three quarters along, the live dot there) or from the start when it rests.
void drawSourceTrace(App& a, ImDrawList* dl, ImVec2 mn, ImVec2 mx, const SongLfo& l, float cycles, bool grid, bool dot) {
  const auto& P = pal();
  const ImU32 c = colour(l.colour);
  const float pad = 6.0f, w = mx.x - mn.x;
  const float y0 = mn.y + pad, y1 = mx.y - pad;
  auto yOf = [&](float v) { return y1 - (v + 1.0f) * 0.5f * (y1 - y0); };
  const auto rt = a.builder.lfoRuntime(l.id);
  const bool run = dot && rt && l.on && rt->running.load(std::memory_order_relaxed);
  const double now = run ? rt->xUi.load(std::memory_order_relaxed) : 0.0;
  const double x0 = run ? std::max(0.0, now - cycles * 0.75) : 0.0;
  const bool steps = l.kind == LfoKind::Random;
  if (grid) {
    const int lines = steps ? static_cast<int>(cycles) : 8;
    for (int k = 1; k < lines; ++k) {
      const double gx = steps ? std::ceil(x0) + k - 1 : 0.0;
      const float fx = steps ? static_cast<float>((gx - x0) / cycles) : static_cast<float>(k) / 8.0f;
      if (fx <= 0 || fx >= 1) continue;
      const float xx = std::round(mn.x + w * fx) + 0.5f;
      dl->AddLine(ImVec2(xx, mn.y + 1), ImVec2(xx, mx.y - 1), theme::withAlpha(P.text, 0.05f));
    }
    const float ym = std::round(yOf(0)) + 0.5f;
    dl->AddLine(ImVec2(mn.x + 1, ym), ImVec2(mx.x - 1, ym), theme::withAlpha(P.text, 0.07f));
    if (steps && l.quantise >= 2)  // the levels it snaps to
      for (int q = 0; q < l.quantise; ++q) {
        const float v = lfo::shapeOutput(static_cast<float>(q) / static_cast<float>(l.quantise - 1) * 2.0f - 1.0f, l.depth, l.offset, l.unipolar, 1.0f);
        const float yy = std::round(yOf(v)) + 0.5f;
        for (float xx = mn.x + 2; xx < mx.x - 2; xx += 6) dl->AddLine(ImVec2(xx, yy), ImVec2(std::min(xx + 2, mx.x - 2), yy), theme::withAlpha(c, 0.22f));
      }
  }
  const double bpm = a.doc.song().tempo;
  const int n = std::max(16, static_cast<int>(w));
  std::vector<ImVec2> pts;
  pts.reserve(static_cast<size_t>(n) + 1);
  for (int i = 0; i <= n; ++i) {
    const double x = x0 + static_cast<double>(i) / n * cycles;
    pts.emplace_back(mn.x + w * static_cast<float>(i) / static_cast<float>(n), yOf(sourceAt(l, x, bpm)));
  }
  const float base = yOf(0.0f);
  for (int i = 0; i + 1 < static_cast<int>(pts.size()); ++i) {
    const ImVec2 p0 = pts[static_cast<size_t>(i)], p1 = pts[static_cast<size_t>(i) + 1];
    dl->AddQuadFilled(ImVec2(p0.x, base), p0, p1, ImVec2(p1.x, base), theme::withAlpha(c, l.on ? 0.13f : 0.06f));
  }
  dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), l.on ? c : theme::withAlpha(c, 0.45f), ImDrawFlags_None, 1.6f);
  if (!run) return;
  // K-538: on the drawn trace at the engine's position (its y the trace's, as drawWave's dot).
  // K-535: the dot's centre a radius inside the plot; its y the trace's at that x
  const float dx = plotdot::x(mn.x, mx.x, (now - x0) / cycles, kDotR);
  const ImVec2 dc(dx, yOf(sourceAt(l, x0 + plotdot::fracAt(mn.x, mx.x, dx) * cycles, bpm)));
  pui::devDotSet("lfo." + std::to_string(l.id), dc, pts.data(), static_cast<int>(pts.size()), true);
  dl->AddLine(ImVec2(dx, mn.y + 1), ImVec2(dx, mx.y - 1), theme::withAlpha(c, 0.35f));
  dl->AddCircleFilled(dc, 4.0f, c, 16);
  dl->AddCircle(dc, 4.0f, P.surface950, 16, 1.0f);
}

// A shape's small glyph in [mn, mx].
void shapeGlyph(ImDrawList* dl, ImVec2 mn, ImVec2 mx, LfoShape s, ImU32 c) {
  SongLfo l;
  l.shape = s;
  l.randomSteps = 4;
  l.seed = 7;
  lfo::DrawnTable table{};
  if (s == LfoShape::Drawn) lfo::buildTable(l, table);
  const int n = 24;
  ImVec2 pts[n + 1];
  for (int i = 0; i <= n; ++i) {
    const double x = static_cast<double>(i) / n;
    const float raw = lfo::shapeValue(s, x, 0, 0.5f, 4, 7, s == LfoShape::Drawn ? &table : nullptr);
    pts[i] = ImVec2(mn.x + (mx.x - mn.x) * static_cast<float>(x), mx.y - (raw + 1.0f) * 0.5f * (mx.y - mn.y));
  }
  dl->AddPolyline(pts, n + 1, c, ImDrawFlags_None, 1.3f);
}

// The width miniSeg takes for these labels.
float miniSegWidth(App& a, const char* const* labels, int count) {
  ImFont* f = monoFont(a);
  const float fs = fsLabel();
  float total = 3;
  for (int i = 0; i < count; ++i) total += std::ceil(textW(f, fs, tr(labels[i]))) + 13;
  return total;
}

// A small segmented control drawn on the draw list (mono labels), `on` lit in the accent.
bool miniSeg(App& a, const char* id, const char* const* labels, int count, int* on, ImVec2 p, float h, float* outW = nullptr,
             const char* const* hints = nullptr) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImFont* f = monoFont(a);
  const float fs = fsLabel();
  float total = 2;
  std::vector<float> ws;
  for (int i = 0; i < count; ++i) ws.push_back(std::ceil(textW(f, fs, tr(labels[i]))) + 12), total += ws.back() + 1;
  total += 1;
  if (outW) *outW = total;
  const float r = std::min(4.0f, ImGui::GetStyle().FrameRounding);  // K-628: the shared joined switch; square in the Tracker
  ui::face::track(dl, p, ImVec2(p.x + total, p.y + h), r);
  float x = p.x + 2;
  bool changed = false;
  ImGui::PushID(id);
  for (int i = 0; i < count; ++i) {
    const ImVec2 s0(x, p.y + 2), s1(x + ws[static_cast<size_t>(i)], p.y + h - 2);
    ImGui::SetCursorScreenPos(s0);
    ImGui::PushID(i);
    if (ImGui::InvisibleButton("##s", ImVec2(s1.x - s0.x, s1.y - s0.y)) && *on != i) *on = i, changed = true;
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    if (hov && hints && hints[i]) ui::Hint(hints[i]);
    ImGui::PopID();
    const bool lit = *on == i;
    const theme::FaceLook look = ui::face::segment(dl, s0, s1, std::max(0.0f, r - 1.0f), lit, hov, held, false, 0, "lfo.segment");
    const char* lb = tr(labels[i]);
    text(dl, f, fs, ImVec2(s0.x + (s1.x - s0.x - textW(f, fs, lb)) * 0.5f, s0.y + (s1.y - s0.y - fs) * 0.5f), look.text, lb);
    x += ws[static_cast<size_t>(i)] + 1;
  }
  ImGui::PopID();
  return changed;
}

// A chip: a dot, the text, the amount; true when clicked.
bool chip(App& a, const char* id, ImVec2 p, float w, ImU32 dotCol, bool roundDot, const char* label, const char* amt, bool dashed, bool dim,
          bool* rightClick = nullptr) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float h = 22.0f, fs = fsLabel();
  ImGui::SetCursorScreenPos(p);
  const bool click = ImGui::InvisibleButton(id, ImVec2(w, h));
  const bool hov = ImGui::IsItemHovered();
  if (rightClick) *rightClick = ImGui::IsItemClicked(ImGuiMouseButton_Right);
  const ImVec2 q(p.x + w, p.y + h);
  if (dashed) {
    const ImU32 lc = hov ? P.textDim : P.lineStrong;
    for (float x = p.x + 8; x < q.x - 8; x += 6) {
      dl->AddLine(ImVec2(x, p.y + 0.5f), ImVec2(std::min(x + 3, q.x - 8), p.y + 0.5f), lc);
      dl->AddLine(ImVec2(x, q.y - 0.5f), ImVec2(std::min(x + 3, q.x - 8), q.y - 0.5f), lc);
    }
    dl->PathArcTo(ImVec2(p.x + 11, p.y + 11), 10.5f, kPi * 0.5f, kPi * 1.5f, 10);
    dl->PathStroke(lc, ImDrawFlags_None, 1.0f);
    dl->PathArcTo(ImVec2(q.x - 11, p.y + 11), 10.5f, -kPi * 0.5f, kPi * 0.5f, 10);
    dl->PathStroke(lc, ImDrawFlags_None, 1.0f);
  } else {
    dl->AddRectFilled(p, q, hov ? theme::mix(P.field, P.text, 0.06f) : P.field, 11.0f);
    dl->AddRect(p, q, P.line, 11.0f);
  }
  float x = p.x + 6;
  if (dotCol) {
    const ImU32 dc = dim ? theme::withAlpha(dotCol, 0.4f) : dotCol;
    if (roundDot) dl->AddCircleFilled(ImVec2(x + 4.5f, p.y + 11), 4.0f, dc, 12);
    else dl->AddRectFilled(ImVec2(x, p.y + 6.5f), ImVec2(x + 9, p.y + 15.5f), dc, 2.0f);
    x += 14;
  }
  const float amtW = amt && *amt ? textW(monoFont(a), fs, amt) + 6 : 0;
  const char* shown = fit(ImGui::GetFont(), fs, label, q.x - x - amtW - 6);
  text(dl, ImGui::GetFont(), fs, ImVec2(x, p.y + (h - fs) * 0.5f), dashed ? (hov ? P.text : P.textDim) : dim ? P.textFaint : P.text, shown);
  if (amtW > 0) text(dl, monoFont(a), fs, ImVec2(q.x - amtW - 3, p.y + (h - fs) * 0.5f), P.textDim, amt);
  return click;
}

float chipWidth(App& a, const char* label, const char* amt, bool dot) {
  const float fs = fsLabel();
  return std::ceil(6 + (dot ? 14 : 0) + textW(ImGui::GetFont(), fs, label) + (amt && *amt ? textW(monoFont(a), fs, amt) + 6 : 0) + 8);
}

// The round drag handle of an LFO: drag it onto any knob.
void handle(App&, const SongLfo& l, ImVec2 p, ImVec2 size, ImVec2* devAt) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton("##handle", size);
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  if (hov) modring::hoverSource(mod::boardSource(app().doc.song(), l.id));  // K-476: its knobs show their arcs
  if (hov) ui::Hint(l.kind == LfoKind::Lfo ? "Drag onto any knob: this LFO moves it (25 percent around the knob)"
                                            : "Drag onto any knob: this source moves it (25 percent around the knob)");
  const ImVec2 q(p.x + size.x, p.y + size.y), c(std::round(p.x + size.x * 0.5f), std::round(p.y + size.y * 0.5f));
  if (devAt) *devAt = c;
  dl->AddRectFilled(p, q, hov || act ? theme::mix(P.field, P.text, 0.08f) : P.field, 4.0f);
  dl->AddRect(p, q, P.line, 4.0f);
  const ImU32 col = colour(l.colour);
  dl->AddCircle(c, 5.0f, col, 16, 1.5f);
  dl->AddCircleFilled(c, 1.7f, col, 8);
  if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoPreviewTooltip | ImGuiDragDropFlags_SourceNoDisableHover)) {
    const ObjectId id = l.id;
    ImGui::SetDragDropPayload(kPayload, &id, sizeof id);
    ImGui::EndDragDropSource();
  }
}

void showTheKnob(App& a, ParamId pid);
// From the Links list (inside the board's window): the knob's own window forward, and when it is this floating board
// that covers the knob, the board moves aside (drawBoard, next frame).
void showKnobFromRow(App& a, ParamId pid) {
  showTheKnob(a, pid);
  ImVec2 c;
  float r = 0;
  const ImGuiWindow* w = ImGui::GetCurrentWindowRead();
  if (w && !w->DockIsActive && modring::litAt(pid, &c, &r) && w->RootWindow->Rect().Contains(c)) gAside = true, gAsideC = c, gAsideR = r;
}

void showTheKnob(App& a, ParamId pid) {
  const Song& s = a.doc.song();
  if (s.lfo(pid.owner)) {
    gSelected = pid.owner;
    a.showLfoBoard = true;
    return;
  }
  if (s.channel(pid.owner)) {
    a.selChannel = pid.owner;
    a.settingsChannel = pid.owner;
    return;
  }
  if (s.mixerTrack(pid.owner)) {
    a.selMixer = pid.owner;
    if (pid.index >= kSlotBase) {  // K-525: an effect's control (sends sit below kSlotBase: this was never true)
      const int slot = static_cast<int>((pid.index - kSlotBase) / kSlotStride);
      a.fxEditor = {pid.owner, slot};
    } else {
      a.showMixer = true;
      a.focusWindow = "Mixer";
    }
  }
}

// 0.7.9: the key of an LFO target's curve (its popover, its drawn editor): the top bit set, so it is never
// an LFO's own id in the point editor.
uint64_t curveKey(ObjectId lfoId, ParamId target) {
  return ((target.packed() * 0x9E3779B97F4A7C15ull) ^ (static_cast<uint64_t>(lfoId) << 20) ^ 0x4C46430000000000ull) | (1ull << 63);
}
curveui::Commit targetCurveCommit(App& a, ObjectId lfoId, ParamId target) {
  return [&a, lfoId, target](const char* lb, const curveui::Edit& fn, uint64_t mk) {
    a.doc.editLfoLink(lfoId, target, std::string("LFO: ") + lb, [&](ModLink& x) { fn(x.curve, x.curveShape); }, mk);
  };
}

// ---- the target settings (popover and knob menu) --------------------------
void targetSettingsBody(App& a, ObjectId lfoId, ParamId target, bool inMenu) {
  const auto& P = pal();
  Song const& s = a.doc.song();
  const ModLink* lp = findLfoLink(s, lfoId, target.owner, target.index);
  const SongLfo* L = s.lfo(lfoId);
  if (!lp || !L) {
    ImGui::TextDisabled("%s", tr("This target is gone."));
    return;
  }
  const ModLink l = *lp;
  const uint64_t key = (target.packed() * 31u) ^ (static_cast<uint64_t>(lfoId) << 40) ^ 0x4C464F0000000000ull;
  auto edit = [&](const char* label, const std::function<void(ModLink&)>& fn, uint64_t k = 0) {
    a.doc.editLfoLink(lfoId, target, label, fn, k);
  };
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // Header: the target, the LFO.
  {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const uint32_t oc = lfo::targetColour(s, target);
    const ImU32 dc = oc ? theme::content(oc) : colour(L->colour);
    dl->AddRectFilled(ImVec2(p.x, p.y + 4), ImVec2(p.x + 9, p.y + 13), dc, 2.0f);
    ImGui::SetCursorScreenPos(ImVec2(p.x + 16, p.y));
    ImGui::PushFont(a.fontBold, 0.0f);
    ImGui::TextUnformatted(lfo::targetLabel(s, target).c_str());
    ImGui::PopFont();
    ImGui::SameLine(0, 16);
    ImGui::TextDisabled("%s", lfo::label(s, lfoId).c_str());
    ImGui::Separator();
  }
  const float labelW = 92.0f, rowW = 300.0f;
  auto row = [&](const char* name) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "%s", tr(name));
    ImGui::SameLine(labelW);
  };
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 6));
  {
    static const char* const kMoves[] = {i18n::N_("Around the knob"), i18n::N_("Between two values")};
    static const char* const kMoveHints[] = {i18n::N_("The LFO swings the knob around where you set it, by the amount"),
                                             i18n::N_("The LFO sweeps the knob between two values; the knob's own setting is ignored")};
    int m = l.mode == kModAround ? 0 : 1;
    row(i18n::N_("Moves"));
    if (ui::Segmented("##moves", kMoves, 2, &m, 0, 0, kMoveHints)) edit("change LFO target mode", [m](ModLink& x) {
        x.mode = m == 0 ? kModAround : kModAbsolute;
      });
  }
  if (l.mode == kModAround) {
    float amt = l.amount * 100.0f;
    row(i18n::N_("Amount"));
    ImGui::SetNextItemWidth(rowW - labelW);
    if (ImGui::SliderFloat("##amount", &amt, -100.0f, 100.0f, "%+.0f%%")) edit("change LFO amount", [amt](ModLink& x) { x.amount = amt / 100.0f; }, key ^ 1);
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    static const char* const kDir[] = {i18n::N_("Both ways"), i18n::N_("Up only"), i18n::N_("Down only")};
    int d = l.direction;
    row(i18n::N_("Direction"));
    if (ui::Segmented("##dir", kDir, 3, &d)) edit("change LFO direction", [d](ModLink& x) { x.direction = static_cast<uint8_t>(d); });
  } else {
    float mn = l.min * 100.0f, mx = l.max * 100.0f;
    row(C_("range", "From"));
    ImGui::SetNextItemWidth(rowW - labelW);
    if (ImGui::SliderFloat("##from", &mn, 0.0f, 100.0f, "%.0f%%")) edit("change LFO range", [mn](ModLink& x) { x.min = mn / 100.0f; }, key ^ 2);
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    row(C_("range", "To"));
    ImGui::SetNextItemWidth(rowW - labelW);
    if (ImGui::SliderFloat("##to", &mx, 0.0f, 100.0f, "%.0f%%")) edit("change LFO range", [mx](ModLink& x) { x.max = mx / 100.0f; }, key ^ 3);
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  }
  {
    static const char* const kInv[] = {i18n::N_("Off"), i18n::N_("On")};
    int inv = l.invert ? 1 : 0;
    row(C_("flip", "Invert"));
    if (ui::Segmented("##inv", kInv, 2, &inv)) edit("invert LFO target", [inv](ModLink& x) { x.invert = inv == 1; });
  }
  {
    // 0.7.9: the curve as a picture with the LFO's position on it; a click opens the curve popover.
    row(i18n::N_("Curve"));
    curveui::Options co;
    co.colour = colour(L->colour);
    co.place = "lfoset";
    const curveui::Commit commit = [&](const char* lb, const curveui::Edit& fn, uint64_t mk) {
      edit((std::string("LFO: ") + lb).c_str(), [&](ModLink& x) { fn(x.curve, x.curveShape); }, mk);
    };
    curveui::chip(a, "##curve", curveKey(lfoId, target), l.curve, l.curveShape, curveui::linkInput(a, l), ImVec2(rowW - labelW, ImGui::GetFrameHeight()),
                  commit, co);
  }
  {
    float sm = l.smoothMs;
    row(i18n::N_("Smoothing"));
    ImGui::SetNextItemWidth(rowW - labelW);
    if (ImGui::SliderFloat("##smooth", &sm, 0.0f, 500.0f, "%.0f ms")) edit("change LFO smoothing", [sm](ModLink& x) { x.smoothMs = sm; }, key ^ 4);
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  }
  ImGui::Separator();
  if (ui::TextButton("Show the knob", false, 0, "Opens the window with this control")) {
    showTheKnob(a, target);
    if (!inMenu) ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ui::TextButton(l.enabled ? "Disable" : "Enable", false, 0, "Stops (or restarts) this LFO moving this control; the link stays"))
    edit(l.enabled ? "disable LFO target" : "enable LFO target", [](ModLink& x) { x.enabled = !x.enabled; });
  ImGui::SameLine(rowW - ui::TextButtonWidth("Remove target") + ImGui::GetStyle().WindowPadding.x - 8);
  if (ui::DangerButton("Remove target")) {
    a.doc.removeLfoLink(lfoId, target);
    if (!inMenu) ImGui::CloseCurrentPopup();
  }
  ImGui::PopStyleVar();
}

// ---- the add-target list -----------------------------------------------
struct Cand {
  ParamId pid;
  std::string group, name;
  bool macro;
};

bool matches(const std::string& hay, const char* needle) {
  if (!*needle) return true;
  std::string h = hay, n = needle;
  std::transform(h.begin(), h.end(), h.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return h.find(n) != std::string::npos;
}

void addTargetBody(App& a, ObjectId lfoId) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const SongLfo* L = s.lfo(lfoId);
  if (!L) {
    ImGui::CloseCurrentPopup();
    return;
  }
  ImGui::PushFont(a.fontBold, 0.0f);
  ImGui::TextUnformatted(tr("Add a target to"));
  ImGui::PopFont();
  ImGui::SameLine();
  {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, p.y + 4), ImVec2(p.x + 9, p.y + 13), colour(L->colour), 2.0f);
    ImGui::SetCursorScreenPos(ImVec2(p.x + 14, p.y));
    ImGui::TextUnformatted(lfo::label(s, lfoId).c_str());
  }
  ImGui::Separator();
  if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
  ImGui::SetNextItemWidth(326);
  ImGui::InputTextWithHint("##find", tr("Find a control"), gAddSearch, sizeof gAddSearch);
  static const char* const kCats[] = {i18n::N_("Everything"), i18n::N_("Channels"), i18n::N_("Mixer"), i18n::N_("Macros"), i18n::N_("Touched")};
  ui::Segmented("##cat", kCats, 5, &gAddCat, 0, 20);
  // The candidates, grouped by owner (and slot) in the song's order.
  std::vector<Cand> cands;
  std::set<uint64_t> already;
  for (const ModLink* m : lfo::linksOf(s, lfoId)) already.insert(ParamId{m->owner, m->index}.packed());
  auto consider = [&](ParamId pid) {
    if (!lfo::canTarget(s, pid) || already.count(pid.packed()) || pid.owner == lfoId) return;
    const bool mac = macro::isMacroParam(pid) && macro::assigned(s, pid.owner, static_cast<int>(pid.index - kLayerMacroBase));
    if (macro::isMacroParam(pid) && !mac) return;  // unassigned macros stay out of the list (Macros: the ones that drive something)
    const bool isCh = s.channel(pid.owner) != nullptr, isMix = s.mixerTrack(pid.owner) != nullptr;
    if (gAddCat == 1 && (!isCh || mac)) return;
    if (gAddCat == 2 && (!isMix || mac)) return;
    if (gAddCat == 3 && !mac) return;
    const std::string full = lfo::targetLabel(s, pid);
    if (!matches(full, gAddSearch)) return;
    const size_t at = full.rfind(" \xC2\xB7 ");
    Cand c{pid, at == std::string::npos ? std::string() : full.substr(0, at), at == std::string::npos ? full : full.substr(at + 4), mac};
    if (mac) c.group = tr("Macros");
    cands.push_back(std::move(c));
  };
  if (gAddCat == 4) {
    for (ParamId p : gTouched) consider(p);
  } else {
    for (ParamId p : listParams(s)) consider(p);
  }
  ImGui::BeginChild("##tree", ImVec2(326, 260), ImGuiChildFlags_None);
  if (cands.empty()) ImGui::TextDisabled("%s", gAddCat == 4 ? tr("Move a knob, then pick it here.") : tr("Nothing matches."));
  std::string group = "\x01";
  bool groupOpen = true;
  const bool filtering = gAddSearch[0] != 0 || gAddCat == 4;
  int shown = 0;
  for (const Cand& c : cands) {
    if (c.group != group) {
      if (group != "\x01" && groupOpen) ImGui::TreePop();
      group = c.group;
      const uint32_t oc = lfo::targetColour(s, c.pid);
      const ImVec2 p = ImGui::GetCursorScreenPos();
      if (filtering) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
      groupOpen = ImGui::TreeNodeEx(group.empty() ? "##g" : group.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth);
      if (oc || c.macro) {
        const ImU32 dc = c.macro ? colour(6) : theme::content(oc);
        const float tx = p.x + ImGui::GetTreeNodeToLabelSpacing() - 13;
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(tx + 4, p.y + ImGui::GetFrameHeight() * 0.5f), 3.5f, dc, 10);
      }
    }
    if (!groupOpen) continue;
    if (++shown > 400) break;
    const pui::ParamIds ids(c.pid);  // K-680
    std::string val;
    if (auto d = describeParam(s, c.pid))
      if (auto v = getParam(s, c.pid)) val = c.macro ? tr("macro") : d->format(*v);
    if (ImGui::Selectable(c.name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) {
      if (!lfo::link(a.doc, lfoId, c.pid)) a.notify(a.doc.lastLinkRefusal().empty() ? tr("This control cannot take an LFO") : a.doc.lastLinkRefusal(), true);
      else ImGui::CloseCurrentPopup();
    }
    if (!val.empty()) {
      ImGui::SameLine(326 - 16 - ImGui::CalcTextSize(val.c_str()).x);
      ImGui::TextColored(theme::vec(P.textFaint), "%s", val.c_str());
    }
  }
  if (group != "\x01" && groupOpen) ImGui::TreePop();
  ImGui::EndChild();
  ImGui::Separator();
  {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 c = colour(L->colour);
    const ImVec2 cc(p.x + 8, p.y + ImGui::GetTextLineHeight() * 0.5f);
    dl->AddCircle(cc, 5.5f, c, 16, 1.5f);
    dl->AddCircleFilled(cc, 1.8f, c, 8);
    ImGui::SetCursorScreenPos(ImVec2(p.x + 20, p.y));
    ImGui::TextColored(theme::vec(P.textDim), "%s", tr("Or drag the LFO's handle onto any knob"));
    ImGui::SameLine(0, 12);
    if (ui::TextButton("Pick on screen", false, 0, "The next knob you click anywhere becomes a target (Esc cancels)")) {
      gPickLfo = L->id;
      ImGui::CloseCurrentPopup();
    }
  }
}

// ---- presets (0.7.9) ---------------------------------------------------------
// The user's presets, read again at most every two seconds (and at once after a save or delete).
std::vector<lfo::Preset> gUserPresets;
double gUserPresetsAt = -100;
const std::vector<lfo::Preset>& userPresetList(App& a) {
  if (a.now - gUserPresetsAt > 2.0) gUserPresets = lfo::listUserPresets(presetRoot(a.configDir())), gUserPresetsAt = a.now;
  return gUserPresets;
}
std::string presetLabel(const lfo::Preset& p) {
  if (p.factory) return tr(p.name.c_str());
  return p.folder.empty() ? p.name : p.folder + "/" + p.name;
}
// The preset rows of a menu: the factory presets, then the user's (each a click: `pick`).
// K-476 M2: an envelope's menu lists envelopes, any other source's the rest (with `both`: the rest, then the
// envelopes under their own heading).
void presetItems(App& a, const std::function<void(const lfo::Preset&)>& pick, LfoKind kind = LfoKind::Lfo, bool both = false) {
  const bool env = kind == LfoKind::Envelope;
  auto fits = [env](const lfo::Preset& p) { return (p.lfo.kind == LfoKind::Envelope) == env; };
  ImGui::TextDisabled("%s", tr("Factory"));
  for (const lfo::Preset& p : lfo::presets(kind))
    if (ImGui::MenuItem(presetLabel(p).c_str())) pick(p);
  ImGui::Separator();
  ImGui::TextDisabled("%s", tr("My presets"));
  const auto& mine = userPresetList(a);
  bool any = false;
  for (const lfo::Preset& p : mine)
    if (fits(p)) {
      any = true;
      if (ImGui::MenuItem(presetLabel(p).c_str())) pick(p);
    }
  if (!any) ImGui::MenuItem(tr("None saved yet"), nullptr, false, false);
  if (both && !env) {
    ImGui::Separator();
    ImGui::TextDisabled("%s", tr("Envelopes"));
    for (const lfo::Preset& p : lfo::presets(LfoKind::Envelope))
      if (ImGui::MenuItem(presetLabel(p).c_str())) pick(p);
    for (const lfo::Preset& p : mine)
      if (p.lfo.kind == LfoKind::Envelope && ImGui::MenuItem(presetLabel(p).c_str())) pick(p);
  }
}
// Save-as popover state.
ObjectId gSaveLfo = kNoId;
bool gOpenSave = false;
char gSaveName[96] = {};
}  // namespace

const std::vector<lfo::Preset>& userPresets(App& a) { return userPresetList(a); }
void refreshPresets() { gUserPresetsAt = -100; }

bool usePreset(App& a, const lfo::Preset& p, ObjectId into) {
  const Song& s = a.doc.song();
  if (into != kNoId && s.lfo(into)) {
    const SongLfo settings = p.lfo;
    return a.doc.editLfo(into, "load LFO preset", [settings](SongLfo& x) { lfo::applyPreset(x, settings); });
  }
  if (static_cast<int>(s.lfos.size()) >= kMaxSongLfos) return false;
  SongLfo l = lfo::makeDefault(s, p.lfo.kind);
  lfo::applyPreset(l, p.lfo);
  const ObjectId id = a.doc.addLfo(l, -1, "new LFO from a preset");
  if (id != kNoId) gSelected = id;
  return id != kNoId;
}

bool savePreset(App& a, ObjectId id, const std::string& name) {
  const SongLfo* L = a.doc.song().lfo(id);
  if (!L) return false;
  std::string err, path;
  if (!lfo::saveUserPreset(presetRoot(a.configDir()), *L, name, &path, &err)) {
    a.notify(tr("Could not save the LFO preset"), true, err);
    return false;
  }
  refreshPresets();
  a.notify(std::string(tr("Saved the LFO preset")) + " " + name);
  return true;
}

void askSavePreset(ObjectId id) {
  gSaveLfo = id, gOpenSave = true;
  gSaveName[0] = 0;
}

namespace {
// The Load and Save rows of a source's menus.
void presetMenuRows(App& a, ObjectId id) {
  if (ImGui::BeginMenu(tr("Load a preset"))) {
    const SongLfo* L = a.doc.song().lfo(id);
    presetItems(a, [&a, id](const lfo::Preset& p) { usePreset(a, p, id); }, L ? L->kind : LfoKind::Lfo);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(tr("Save as a preset..."))) askSavePreset(id);
}
void savePopup(App& a) {
  if (gOpenSave) {
    ImGui::OpenPopup("##lfosave");
    gOpenSave = false;
    if (const SongLfo* L = a.doc.song().lfo(gSaveLfo)) std::snprintf(gSaveName, sizeof gSaveName, "%s", lfo::label(a.doc.song(), L->id).c_str());
  }
  if (!ImGui::BeginPopup("##lfosave")) return;
  ImGui::PushFont(a.fontBold, 0.0f);
  ImGui::TextUnformatted(tr("Save as a preset"));
  ImGui::PopFont();
  ImGui::TextColored(theme::vec(pal().textDim), "%s", tr("The shape, rate, restart and knobs; not the targets."));
  if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
  ImGui::SetNextItemWidth(300);
  const bool enter = ImGui::InputTextWithHint("##name", tr("Name (a / makes a folder)"), gSaveName, sizeof gSaveName, ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::Dummy(ImVec2(1, 4));
  if ((ui::PrimaryButton("Save", 0, nullptr, gSaveName[0] != 0) || (enter && gSaveName[0])) && savePreset(a, gSaveLfo, gSaveName)) ImGui::CloseCurrentPopup();
  ImGui::SameLine(0, 8);
  if (ui::TextButton("Cancel")) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

// ---- one LFO's menu (the card's "...") ------------------------------------
void lfoMenuItems(App& a, ObjectId id) {
  const Song& s = a.doc.song();
  const SongLfo* L = s.lfo(id);
  if (!L) return;
  if (ImGui::MenuItem(tr("Rename..."))) {
    gRename = id;
    std::snprintf(gRenameBuf, sizeof gRenameBuf, "%s", L->name.c_str());
  }
  if (ImGui::MenuItem(L->on ? tr("Turn off") : tr("Turn on"))) a.doc.editLfo(id, L->on ? "turn LFO off" : "turn LFO on", [](SongLfo& x) { x.on = !x.on; });
  if (ImGui::MenuItem(tr("Duplicate"), nullptr, false, static_cast<int>(s.lfos.size()) < kMaxSongLfos)) {
    SongLfo copy = *L;
    copy.id = kNoId;
    copy.colour = lfo::nextColour(s);
    const int at = s.lfoIndex(id) + 1;
    if (ObjectId nid = a.doc.addLfo(copy, at, "duplicate LFO"); nid != kNoId) gSelected = nid;
  }
  if (ImGui::BeginMenu(tr("Colour"))) {
    for (int k = 0; k < kLfoColours; ++k) {
      ImGui::PushID(k);
      const ImVec2 p = ImGui::GetCursorScreenPos();
      if (ImGui::Selectable("##c", L->colour == k, 0, ImVec2(18, 18))) a.doc.editLfo(id, "change LFO colour", [k](SongLfo& x) { x.colour = k; });
      ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + 16, p.y + 16), colour(k), 3.0f);
      if (k + 1 < kLfoColours) ImGui::SameLine();
      ImGui::PopID();
    }
    ImGui::EndMenu();
  }
  ImGui::Separator();
  presetMenuRows(a, id);
  ImGui::Separator();
  if (L->kind != LfoKind::Envelope && ImGui::MenuItem(tr("Up only (the knob is the bottom of the swing)"), nullptr, L->unipolar))
    a.doc.editLfo(id, "change LFO polarity", [](SongLfo& x) { x.unipolar = !x.unipolar; });
  if (L->kind == LfoKind::Envelope) {  // K-476 M2
    if (ImGui::MenuItem(tr("Legato (overlapping notes do not restart it)"), nullptr, L->legato))
      a.doc.editLfo(id, "change envelope legato", [](SongLfo& x) { x.legato = !x.legato; });
    float vel = L->velAmount * 100.0f;
    ImGui::SetNextItemWidth(180);
    if (ImGui::SliderFloat(tr("Velocity"), &vel, 0.0f, 100.0f, "%.0f%%"))
      a.doc.editLfo(id, "change envelope velocity", [vel](SongLfo& x) { x.velAmount = vel / 100.0f; }, (static_cast<uint64_t>(id) << 8) ^ 0x56);
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    ui::Hint("How much a soft note lowers the envelope's peak (0: every note reaches the top)");
  }
  if (L->kind == LfoKind::Chaos || L->kind == LfoKind::Random) {  // 0.7.8: Chaos and Random
    if (L->kind == LfoKind::Random) {
      if (L->trigger == RandomTrigger::Roll && ImGui::MenuItem(tr("Roll a new value"))) lfo::roll(a.doc, id);
      if (ImGui::MenuItem(tr("Values gather round the middle"), nullptr, L->centred))
        a.doc.editLfo(id, "change random distribution", [](SongLfo& x) { x.centred = !x.centred; });
      ui::Hint("Off: every value is as likely as any other. On: values near the middle come more often");
      if (ImGui::BeginMenu(tr("Snap to steps"))) {
        if (ImGui::MenuItem(tr("Off"), nullptr, L->quantise < 2)) a.doc.editLfo(id, "change random steps", [](SongLfo& x) { x.quantise = 0; });
        for (int n : {2, 3, 4, 5, 6, 8, 12, 16}) {
          char b[24];
          std::snprintf(b, sizeof b, "%s", i18n::plural(n, "%d step", "%d steps").c_str());
          if (ImGui::MenuItem(b, nullptr, L->quantise == n)) a.doc.editLfo(id, "change random steps", [n](SongLfo& x) { x.quantise = n; });
        }
        ImGui::EndMenu();
      }
    }
    int seed = static_cast<int>(L->seed % 1000000u);
    ImGui::SetNextItemWidth(180);
    if (ImGui::DragInt(tr("Seed"), &seed, 1.0f, 0, 999999, "%d", ImGuiSliderFlags_AlwaysClamp))
      a.doc.editLfo(id, "change seed", [seed](SongLfo& x) { x.seed = static_cast<uint32_t>(seed); }, (static_cast<uint64_t>(id) << 8) ^ 0x55);
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    ui::Hint("The same seed always plays the same movement, on every computer and in every export");
    if (ImGui::MenuItem(tr("New seed"))) a.doc.editLfo(id, "new seed", [](SongLfo& x) { x.seed = (x.seed * 1664525u + 1013904223u) % 1000000u; });
  }
  if (L->kind == LfoKind::Lfo && L->shape == LfoShape::Square) {
    float pw = L->pulseWidth * 100.0f;
    ImGui::SetNextItemWidth(180);
    if (ImGui::SliderFloat(tr("Pulse width"), &pw, 5.0f, 95.0f, "%.0f%%"))
      a.doc.editLfo(id, "change LFO pulse width", [pw](SongLfo& x) { x.pulseWidth = pw / 100.0f; }, (static_cast<uint64_t>(id) << 8) ^ 0x51);
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  }
  if (L->kind == LfoKind::Lfo && (L->shape == LfoShape::RandomHold || L->shape == LfoShape::RandomGlide)) {
    if (ImGui::BeginMenu(tr("Steps per cycle"))) {
      for (int n : {1, 2, 4, 8, 16}) {
        char b[8];
        std::snprintf(b, sizeof b, "%d", n);
        if (ImGui::MenuItem(b, nullptr, L->randomSteps == n)) a.doc.editLfo(id, "change LFO steps", [n](SongLfo& x) { x.randomSteps = n; });
      }
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(tr("New random values"))) a.doc.editLfo(id, "new LFO random values", [](SongLfo& x) { x.seed = x.seed * 1664525u + 1013904223u; });
  }
  if (L->kind != LfoKind::Random && L->kind != LfoKind::Envelope) {
    float fade = L->fadeIn;
    ImGui::SetNextItemWidth(180);
    if (ImGui::SliderFloat(tr("Fade in"), &fade, 0.0f, 8.0f, L->tempoSync ? "%.1f bars" : "%.1f s"))
      a.doc.editLfo(id, "change LFO fade in", [fade](SongLfo& x) { x.fadeIn = fade; }, (static_cast<uint64_t>(id) << 8) ^ 0x52);
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  }
  const bool notes = L->kind == LfoKind::Random ? L->trigger == RandomTrigger::Note : L->restart == LfoRestart::EachNote;
  if (notes && ImGui::BeginMenu(L->kind == LfoKind::Random ? tr("A new value on the notes of")
                                 : L->kind == LfoKind::Envelope ? tr("Follows the notes of") : tr("Restart on the notes of"))) {
    if (ImGui::MenuItem(tr("Every channel"), nullptr, L->noteChannel == kNoId))
      a.doc.editLfo(id, "change LFO note channel", [](SongLfo& x) { x.noteChannel = kNoId; });
    for (const Channel& c : s.channels)
      if (ImGui::MenuItem(c.name.c_str(), nullptr, L->noteChannel == c.id))
        a.doc.editLfo(id, "change LFO note channel", [cid = c.id](SongLfo& x) { x.noteChannel = cid; });
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(tr("Edit in a window"))) gSelected = id, a.showLfoDetail = true;
  const int idx = s.lfoIndex(id);
  if (ImGui::MenuItem(tr("Move earlier"), nullptr, false, idx > 0)) a.doc.moveLfo(id, idx - 1);
  if (ImGui::MenuItem(tr("Move later"), nullptr, false, idx + 1 < static_cast<int>(s.lfos.size()))) a.doc.moveLfo(id, idx + 1);
  ImGui::Separator();
  if (ImGui::MenuItem(L->kind == LfoKind::Chaos ? tr("Remove chaos") : L->kind == LfoKind::Random ? tr("Remove random")
                     : L->kind == LfoKind::Envelope ? tr("Remove envelope") : tr("Remove LFO"))) {
    a.doc.removeLfo(id);
    if (gSelected == id) gSelected = kNoId;
  }
}

// The rename field over a name (Enter keeps, Esc drops).
bool renameField(App& a, ObjectId id, ImVec2 p, float w) {
  if (gRename != id) return false;
  ImGui::SetCursorScreenPos(p);
  ImGui::SetNextItemWidth(w);
  if (ImGui::IsWindowAppearing() || !ImGui::IsAnyItemActive()) ImGui::SetKeyboardFocusHere();
  const bool done = ImGui::InputText("##rename", gRenameBuf, sizeof gRenameBuf, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
  if (done) {
    const std::string nm = gRenameBuf;
    a.doc.editLfo(id, "rename LFO", [nm](SongLfo& x) { x.name = nm; });
    gRename = kNoId;
  } else if (ImGui::IsKeyPressed(ImGuiKey_Escape) || (ImGui::IsItemDeactivated() && !done)) {
    gRename = kNoId;
  }
  return true;
}

// The rate control: a note value menu (Tempo) or a frequency field (Hz).
void rateControl(App& a, const SongLfo& l, ImVec2 p, float w, float h) {
  ImGui::SetCursorScreenPos(p);
  if (l.kind == LfoKind::Random && (l.trigger == RandomTrigger::Note || l.trigger == RandomTrigger::Roll)) {
    // No clock: Roll draws a value now; Note names the notes it follows (the menu picks the channel).
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, std::max(0.0f, (h - ImGui::GetFontSize()) * 0.5f)));
    if (l.trigger == RandomTrigger::Roll) {
      if (ui::TextButton("Roll", false, w, "A new random value now (one undo step; everyone in a shared session gets the same)")) lfo::roll(a.doc, l.id);
    } else {
      const Channel* ch = a.doc.song().channel(l.noteChannel);
      const std::string lb = ch ? ch->name : std::string(tr("Every note"));
      if (ui::TextButton((std::string(fit(ImGui::GetFont(), ImGui::GetFontSize(), lb.c_str(), w - 12)) + "##notesource").c_str(), false, w, "The notes that draw a new value: click to pick the channel"))
        ImGui::OpenPopup("##notech");
      if (ImGui::BeginPopup("##notech")) {
        if (ImGui::MenuItem(tr("Every channel"), nullptr, l.noteChannel == kNoId))
          a.doc.editLfo(l.id, "change LFO note channel", [](SongLfo& x) { x.noteChannel = kNoId; });
        for (const Channel& c : a.doc.song().channels)
          if (ImGui::MenuItem(c.name.c_str(), nullptr, l.noteChannel == c.id))
            a.doc.editLfo(l.id, "change LFO note channel", [cid = c.id](SongLfo& x) { x.noteChannel = cid; });
        ImGui::EndPopup();
      }
    }
    ImGui::PopStyleVar();
    return;
  }
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, std::max(0.0f, (h - ImGui::GetFontSize()) * 0.5f)));
  ImGui::PushFont(monoFont(a), 0.0f);
  if (l.tempoSync) {
    const std::string cur = lfo::rateLabel(l);
    ImGui::SetNextItemWidth(w);
    if (ui::FitBeginCombo("##rate", cur.c_str(), ImGuiComboFlags_HeightLarge)) {
      static const char* const kKinds[] = {"", " D", " T"};
      for (int kind = 0; kind < 3; ++kind) {
        if (kind) ImGui::Separator();
        for (int n = 0; n < lfo::kRateCount; ++n) {
          const std::string lb = std::string(lfo::kRateNames[n]) + kKinds[kind];
          if (ImGui::Selectable(lb.c_str(), l.rateNote == n && l.rateKind == kind))
            a.doc.editLfo(l.id, "change LFO rate", [n, kind](SongLfo& x) { x.rateNote = n, x.rateKind = kind; });
        }
      }
      ImGui::EndCombo();
    }
  } else {
    float hz = l.rateHz;
    ImGui::SetNextItemWidth(w);
    if (ImGui::DragFloat("##hz", &hz, 0.01f, lfo::kMinHz, lfo::kMaxHz, "%.2f Hz", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp))
      a.doc.editLfo(l.id, "change LFO rate", [hz](SongLfo& x) { x.rateHz = hz; }, (static_cast<uint64_t>(l.id) << 8) ^ 0x53);
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  }
  ImGui::PopFont();
  ImGui::PopStyleVar();
}

// The card's knobs (five for an LFO; 0.7.8: Chaos's and Random's own) at y, across [x0, x1]. Where the
// Depth knob's centre is goes to `depthX` (dev).
struct CardKnob {
  const char* name;
  lfo::LfoParam p;
  bool bipolar;
};
int knobsOf(const SongLfo& l, CardKnob* ks) {
  const lfo::LfoParam rate = l.tempoSync ? lfo::LfoParam::RateNote : lfo::LfoParam::RateHz;
  int n = 0;
  if (l.kind == LfoKind::Chaos) {
    ks[n++] = {i18n::N_("Rate"), rate, false};
    ks[n++] = {i18n::N_("Depth"), lfo::LfoParam::Depth, false};
    ks[n++] = {i18n::N_("Character"), lfo::LfoParam::Character, false};
    ks[n++] = {C_("smoothing", "Smooth"), lfo::LfoParam::Smooth, false};
    ks[n++] = {i18n::N_("Offset"), lfo::LfoParam::Offset, true};
  } else if (l.kind == LfoKind::Envelope) {  // K-476 M2
    ks[n++] = {i18n::N_("Attack"), lfo::LfoParam::Attack, false};
    ks[n++] = {i18n::N_("Decay"), lfo::LfoParam::Decay, false};
    ks[n++] = {i18n::N_("Sustain"), lfo::LfoParam::Sustain, false};
    ks[n++] = {i18n::N_("Release"), lfo::LfoParam::Release, false};
    ks[n++] = {i18n::N_("Depth"), lfo::LfoParam::Depth, false};
  } else if (l.kind == LfoKind::Random) {
    if (l.trigger == RandomTrigger::Tempo) ks[n++] = {i18n::N_("Rate"), lfo::LfoParam::RateNote, false};
    if (l.trigger == RandomTrigger::Hz) ks[n++] = {i18n::N_("Rate"), lfo::LfoParam::RateHz, false};
    ks[n++] = {i18n::N_("Depth"), lfo::LfoParam::Depth, false};
    ks[n++] = {i18n::N_("Glide"), lfo::LfoParam::Smooth, false};
    ks[n++] = {i18n::N_("Offset"), lfo::LfoParam::Offset, true};
  } else {
    ks[n++] = {i18n::N_("Rate"), rate, false};
    ks[n++] = {i18n::N_("Phase"), lfo::LfoParam::Phase, false};
    ks[n++] = {i18n::N_("Depth"), lfo::LfoParam::Depth, false};
    ks[n++] = {i18n::N_("Offset"), lfo::LfoParam::Offset, true};
    ks[n++] = {C_("smoothing", "Smooth"), lfo::LfoParam::Smooth, false};
  }
  return n;
}
// 0.7.9: the knob face of the board's knobs: a recessed dot, a faint full track and the value arc in the
// source's colour (bipolar knobs from the top).
ImU32 gFaceCol = 0;
void lfoKnobFace(ImDrawList* dl, ImVec2 c, float r, float norm, bool bipolar, bool hov, bool act) {
  const auto& P = pal();
  const float a0 = kPi * 0.75f, a1 = kPi * 2.25f;
  dl->AddCircleFilled(c, r - 4.0f, hov || act ? theme::mix(P.field, P.text, 0.10f) : theme::mix(P.field, P.text, 0.04f), 28);
  dl->PathArcTo(c, r - 1.5f, a0, a1, 36);
  dl->PathStroke(theme::withAlpha(P.text, 0.13f), ImDrawFlags_None, 2.5f);
  const float av = a0 + (a1 - a0) * std::clamp(norm, 0.0f, 1.0f), from = bipolar ? (a0 + a1) * 0.5f : a0;
  if (std::fabs(av - from) > 0.01f) {
    dl->PathArcTo(c, r - 1.5f, std::min(from, av), std::max(from, av), 36);
    dl->PathStroke(gFaceCol, ImDrawFlags_None, 2.5f);
  }
  const ImVec2 d(std::cos(av), std::sin(av));
  dl->AddLine(ImVec2(c.x + d.x * (r - 10.0f), c.y + d.y * (r - 10.0f)), ImVec2(c.x + d.x * (r - 5.0f), c.y + d.y * (r - 5.0f)), P.text, 2.0f);
}

void cardKnobs(App& a, const SongLfo& l, float x0, float x1, float y, float r, float* depthX = nullptr) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  CardKnob ks[5];
  const int count = knobsOf(l, ks);
  const float cell = (x1 - x0) / 5.0f;  // (fewer knobs keep the same spacing, centred)
  x0 += (x1 - x0 - cell * static_cast<float>(count)) * 0.5f;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float fs = fsLabel();
  for (int i = 0; i < count; ++i) {
    const float cx = std::round(x0 + cell * (static_cast<float>(i) + 0.5f));
    const ParamId pid = lfo::lfoParam(l.id, ks[i].p);
    if (depthX && ks[i].p == lfo::LfoParam::Depth) *depthX = cx;
    ImGui::SetCursorScreenPos(ImVec2(cx - r, y));
    ImGui::PushID(i);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, theme::vec(colour(l.colour)));
    gFaceCol = l.on ? colour(l.colour) : theme::withAlpha(colour(l.colour), 0.45f);
    ui::SetNextKnobFace(lfoKnobFace);
    ui::ParamKnob("##k", pid, r, nullptr, ks[i].bipolar);
    ImGui::PopStyleColor();
    ImGui::PopID();
    const char* nm = tr(ks[i].name);
    text(dl, ImGui::GetFont(), fs, ImVec2(cx - textW(ImGui::GetFont(), fs, nm) * 0.5f, y + r * 2 + 3), P.textDim, nm);
    {  // the value in the text colour, at the label size
      std::string v2;
      if (ks[i].p == lfo::LfoParam::RateNote) v2 = lfo::rateLabel(l);
      else if (auto v = getParam(s, pid)) {
        char b[32];
        if (ks[i].p == lfo::LfoParam::Phase) std::snprintf(b, sizeof b, "%d\xC2\xB0", static_cast<int>(std::lround(*v)));
        else if (ks[i].p == lfo::LfoParam::Depth || ks[i].p == lfo::LfoParam::Character) std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(*v * 100)));
        else if (ks[i].p == lfo::LfoParam::Offset) std::snprintf(b, sizeof b, "%+d%%", static_cast<int>(std::lround(*v * 100)));
        else if (ks[i].p == lfo::LfoParam::Smooth) std::snprintf(b, sizeof b, "%d ms", static_cast<int>(std::lround(*v)));
        else if (ks[i].p == lfo::LfoParam::Sustain) std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(*v * 100)));  // K-476 M2
        else if (ks[i].p == lfo::LfoParam::Attack || ks[i].p == lfo::LfoParam::Decay || ks[i].p == lfo::LfoParam::Release) {
          if (*v >= 1000) std::snprintf(b, sizeof b, "%.1f s", *v / 1000.0);
          else std::snprintf(b, sizeof b, "%d ms", static_cast<int>(std::lround(*v)));
        }
        else std::snprintf(b, sizeof b, "%.2f Hz", *v);
        v2 = std::strcmp(b, "+0%") == 0 ? "0%" : b;
      }
      ImFont* mf = monoFont(a);
      text(dl, mf, fs, ImVec2(cx - textW(mf, fs, v2.c_str()) * 0.5f, y + r * 2 + 4 + fs), P.text, v2.c_str());
    }
  }
}

// ---- the card ----------------------------------------------------------
constexpr float kShapeH = 22, kRowH = 22, kChipH = 22, kChipGap = 5;

struct ChipLay {
  ParamId pid;
  std::string label, amt;
  float w;
  ImU32 dot;
  bool round, dim;
};

std::vector<ChipLay> chipsOf(App& a, const SongLfo& l) {
  const Song& s = a.doc.song();
  std::vector<ChipLay> v;
  for (const ModLink* m : lfo::linksOf(s, l.id)) {
    const ParamId pid{m->owner, m->index};
    ChipLay c;
    c.pid = pid;
    c.label = lfo::targetLabel(s, pid);
    c.amt = amountText(*m);
    c.round = macro::isMacroParam(pid);
    c.dot = c.round ? colour(6) : colour(l.colour);
    c.dim = !m->enabled;
    c.w = chipWidth(a, c.label.c_str(), c.amt.c_str(), true);
    v.push_back(std::move(c));
  }
  return v;
}

// 0.7.8: the two rows a Chaos or Random source has where an LFO has its shapes and its rate (from y
// across [w0.x, w1.x]; y moves past them as the LFO's rows do).
//   Chaos:  [Free Play Note Bar]            [+- +]      Random: [Tempo Hz Note Roll]          [+- +]
//           [Hz Tempo] [rate]        [seed 1234]               [rate or Roll] [Even Middle] [steps]
const char* const kPolar[] = {"\xC2\xB1", "+"};
const char* const kPolarHints[] = {i18n::N_("Both ways: the knob moves up and down from where it is"), i18n::N_("Up only: the knob is the bottom of the swing")};
void polarity(App& a, const SongLfo& l, ImVec2 at, float h) {
  int up = l.unipolar ? 1 : 0;
  if (miniSeg(a, "##polar", kPolar, 2, &up, at, h, nullptr, kPolarHints))
    a.doc.editLfo(l.id, "change LFO polarity", [up](SongLfo& q) { q.unipolar = up == 1; });
}
void seedField(App& a, const SongLfo& l, ImVec2 at, float w, float h) {
  ImGui::SetCursorScreenPos(at);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, std::max(0.0f, (h - ImGui::GetFontSize()) * 0.5f)));
  ImGui::PushFont(monoFont(a), 0.0f);
  int seed = static_cast<int>(l.seed % 1000000u);
  ImGui::SetNextItemWidth(w);
  char fmt[32];
  std::snprintf(fmt, sizeof fmt, "%s %%d", tr("seed"));
  if (ImGui::DragInt("##seed", &seed, 0.5f, 0, 999999, fmt, ImGuiSliderFlags_AlwaysClamp))
    a.doc.editLfo(l.id, "change seed", [seed](SongLfo& q) { q.seed = static_cast<uint32_t>(seed); }, (static_cast<uint64_t>(l.id) << 8) ^ 0x55);
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  if (ImGui::IsItemHovered()) ui::Hint("The seed: drag or double-click to type. The same seed always moves the same way, on every computer");
  ImGui::PopFont();
  ImGui::PopStyleVar();
}
float polarWidth(App& a) { return miniSegWidth(a, kPolar, 2); }
void sourceRows(App& a, const SongLfo& l, ImVec2 w0, ImVec2 w1, float& y) {
  const float pw = polarWidth(a);
  if (l.kind == LfoKind::Chaos) {
    static const char* const kRestart[] = {i18n::N_("Free"), i18n::N_("Play"), i18n::N_("Note"), i18n::N_("Bar")};
    static const char* const kRestartHints[] = {i18n::N_("Runs freely, never restarted"),
                                                i18n::N_("Locked to the song: the same place in the song is the same place on the walk"),
                                                i18n::N_("Starts again on every note of a channel (the card's menu picks which)"),
                                                i18n::N_("Starts again at every bar: each bar moves the same way")};
    int rs = static_cast<int>(l.restart);
    if (miniSeg(a, "##restart", kRestart, 4, &rs, ImVec2(w0.x, y), kShapeH, nullptr, kRestartHints))
      a.doc.editLfo(l.id, "change LFO restart", [rs, ch = a.selChannel](SongLfo& q) {
        q.restart = static_cast<LfoRestart>(rs);
        if (q.restart == LfoRestart::EachNote && q.noteChannel == kNoId) q.noteChannel = ch;
      });
    polarity(a, l, ImVec2(w1.x - pw, y), kShapeH);
    y += kShapeH + 7;
    static const char* const kSync[] = {i18n::N_("Hz"), i18n::N_("Tempo")};
    static const char* const kSyncHints[] = {i18n::N_("The rate in bends a second"), i18n::N_("The rate in note values, following the tempo")};
    int sync = l.tempoSync ? 1 : 0;
    float sw = 0;
    if (miniSeg(a, "##sync", kSync, 2, &sync, ImVec2(w0.x, y), kRowH, &sw, kSyncHints))
      a.doc.editLfo(l.id, "change LFO rate mode", [sync](SongLfo& q) { q.tempoSync = sync == 1; });
    rateControl(a, l, ImVec2(w0.x + sw + 6, y), 76, kRowH);
    const float seedW = std::min(96.0f, w1.x - (w0.x + sw + 6 + 76 + 8));
    if (seedW >= 60) seedField(a, l, ImVec2(w1.x - seedW, y), seedW, kRowH);
    return;
  }
  if (l.kind == LfoKind::Envelope) {  // K-476 M2: [Retrigger Legato]   then [notes of ...]  [vel 60%]
    static const char* const kMode[] = {i18n::N_("Retrigger"), i18n::N_("Legato")};
    static const char* const kModeHints[] = {i18n::N_("Every note starts the attack again"),
                                             i18n::N_("A note while another is held carries on: only the first of overlapping notes starts it")};
    int lg = l.legato ? 1 : 0;
    if (miniSeg(a, "##envmode", kMode, 2, &lg, ImVec2(w0.x, y), kShapeH, nullptr, kModeHints))
      a.doc.editLfo(l.id, "change envelope legato", [lg](SongLfo& q) { q.legato = lg == 1; });
    y += kShapeH + 7;
    const Song& s = a.doc.song();
    const Channel* ch = s.channel(l.noteChannel);
    const float vw = 84, cw = std::max(60.0f, w1.x - w0.x - vw - 8);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, std::max(0.0f, (kRowH - ImGui::GetFontSize()) * 0.5f)));
    ImGui::SetCursorScreenPos(ImVec2(w0.x, y));
    ImGui::SetNextItemWidth(cw);
    if (ui::FitBeginCombo("##envnotes", ch ? ch->name.c_str() : tr("Every channel's notes"), ImGuiComboFlags_HeightLarge)) {
      if (ImGui::Selectable(tr("Every channel's notes"), !ch)) a.doc.editLfo(l.id, "change envelope notes", [](SongLfo& q) { q.noteChannel = kNoId; });
      for (const Channel& c : s.channels)
        if (ImGui::Selectable(c.name.c_str(), ch && ch->id == c.id))
          a.doc.editLfo(l.id, "change envelope notes", [cid = c.id](SongLfo& q) { q.noteChannel = cid; });
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ui::Hint("The channel whose notes open and close the envelope");
    ImGui::PushFont(monoFont(a), 0.0f);
    ImGui::SetCursorScreenPos(ImVec2(w1.x - vw, y));
    ImGui::SetNextItemWidth(vw);
    int vel = static_cast<int>(std::lround(l.velAmount * 100.0f));
    char fmt[32];
    std::snprintf(fmt, sizeof fmt, "%s %%d%%%%", tr("vel"));
    if (ImGui::DragInt("##envvel", &vel, 0.5f, 0, 100, fmt, ImGuiSliderFlags_AlwaysClamp))
      a.doc.editLfo(l.id, "change envelope velocity", [vel](SongLfo& q) { q.velAmount = static_cast<float>(vel) / 100.0f; }, (static_cast<uint64_t>(l.id) << 8) ^ 0x56);
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    if (ImGui::IsItemHovered()) ui::Hint("Velocity: how much a soft note lowers the peak (0: every note reaches the top)");
    ImGui::PopFont();
    ImGui::PopStyleVar();
    return;
  }
  // Random.
  static const char* const kTrig[] = {i18n::N_("Tempo"), i18n::N_("Hz"), i18n::N_("Note"), i18n::N_("Roll")};
  static const char* const kTrigHints[] = {i18n::N_("A new value every note value of the rate, locked to the song"),
                                           i18n::N_("A new value at a rate in times a second"),
                                           i18n::N_("A new value on every note of a channel"),
                                           i18n::N_("A new value only when you press Roll")};
  int tg = static_cast<int>(l.trigger);
  if (miniSeg(a, "##trigger", kTrig, 4, &tg, ImVec2(w0.x, y), kShapeH, nullptr, kTrigHints))
    a.doc.editLfo(l.id, "change random trigger", [tg, ch = a.selChannel](SongLfo& q) {
      q.trigger = static_cast<RandomTrigger>(tg);
      q.tempoSync = q.trigger != RandomTrigger::Hz;  // (the rate control and knob follow it)
      if (q.trigger == RandomTrigger::Note && q.noteChannel == kNoId) q.noteChannel = ch;
    });
  polarity(a, l, ImVec2(w1.x - pw, y), kShapeH);
  y += kShapeH + 7;
  rateControl(a, l, ImVec2(w0.x, y), 76, kRowH);
  // The steps it snaps to, at the right; the spread between when there is room.
  const float qw = 78;
  ImGui::SetCursorScreenPos(ImVec2(w1.x - qw, y));
  {
    char cur[24];
    if (l.quantise >= 2) std::snprintf(cur, sizeof cur, "%s", i18n::plural(l.quantise, "%d step", "%d steps").c_str());
    else std::snprintf(cur, sizeof cur, "%s", tr("No steps"));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, std::max(0.0f, (kRowH - ImGui::GetFontSize()) * 0.5f)));
    ImGui::PushFont(monoFont(a), 0.0f);
    ImGui::SetNextItemWidth(qw);
    if (ui::FitBeginCombo("##quant", cur, ImGuiComboFlags_HeightLarge)) {
      if (ImGui::Selectable(tr("No steps"), l.quantise < 2)) a.doc.editLfo(l.id, "change random steps", [](SongLfo& q) { q.quantise = 0; });
      for (int n : {2, 3, 4, 5, 6, 8, 12, 16}) {
        char b[24];
        std::snprintf(b, sizeof b, "%s", i18n::plural(n, "%d step", "%d steps").c_str());  // (n is 2 or more)
        if (ImGui::Selectable(b, l.quantise == n)) a.doc.editLfo(l.id, "change random steps", [n](SongLfo& q) { q.quantise = n; });
      }
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ui::Hint("Snap every value to this many even steps across the range");
    ImGui::PopFont();
    ImGui::PopStyleVar();
  }
  static const char* const kDist[] = {i18n::N_("Even"), i18n::N_("Middle")};
  static const char* const kDistHints[] = {i18n::N_("Every value is as likely as any other"), i18n::N_("Values near the middle come more often")};
  const float dw = miniSegWidth(a, kDist, 2);
  const float dx = std::round((w0.x + 76 + w1.x - qw - dw) * 0.5f);
  if (dx >= w0.x + 76 + 6 && dx + dw <= w1.x - qw - 6) {
    int c = l.centred ? 1 : 0;
    if (miniSeg(a, "##dist", kDist, 2, &c, ImVec2(dx, y), kRowH, nullptr, kDistHints))
      a.doc.editLfo(l.id, "change random distribution", [c](SongLfo& q) { q.centred = c == 1; });
  }
}

// ---- the compact row (a narrow place: Studio's mixer column) ---------------
constexpr float kCompactH = 40;

void drawCompactRow(App& a, const SongLfo& l, ImVec2 mn, float w) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 mx(mn.x + w, mn.y + kCompactH);
  const ImU32 c = colour(l.colour);
  const bool sel = gSelected == l.id;
  DevCard dev{l.id, mn, mx, {}, {}, {}, {}, {}};
  ImGui::PushID(static_cast<int>(l.id));
  ImGui::SetCursorScreenPos(mn);
  ImGui::SetNextItemAllowOverlap();
  if (ImGui::InvisibleButton("##row", ImVec2(w, kCompactH))) gSelected = l.id;
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##lfomenu");
  dl->AddRectFilled(mn, mx, P.surface800, 4.0f);
  dl->AddRect(mn, mx, sel ? c : P.line, 4.0f, 0, sel ? 1.5f : 1.0f);
  dl->AddRectFilled(mn, ImVec2(mn.x + 3, mx.y), c, 4.0f, ImDrawFlags_RoundCornersLeft);
  float x = mn.x + 10;
  {
    ImGui::SetCursorScreenPos(ImVec2(x - 2, mn.y + 13));
    if (ImGui::InvisibleButton("##on", ImVec2(13, 14))) a.doc.editLfo(l.id, l.on ? "turn LFO off" : "turn LFO on", [](SongLfo& q) { q.on = !q.on; });
    ui::Led(dl, ImVec2(x + 4, mn.y + kCompactH * 0.5f), 4.0f, l.on);
    x += 14;
  }
  const std::string num = lfo::number(s, l.id);
  const float fs = fsLabel() + 0.5f;
  text(dl, a.fontBold, fs, ImVec2(x, mn.y + 5), P.text, num.c_str());
  const float nx = x + textW(a.fontBold, fs, num.c_str()) + 5;
  const float waveW = std::clamp(w * 0.28f, 48.0f, 110.0f);
  const float waveX = mx.x - 6 - 22 - 4 - 22 - 6 - waveW;
  // A wide row: the targets as chips between the names and the wave.
  const bool wide = w > 700;
  const float rightX = wide ? std::min(waveX, x + 250) : waveX;
  if (wide) {
    float cx = rightX + 4;
    const std::vector<ChipLay> chips = chipsOf(a, l);
    int k = 0;
    for (const ChipLay& ch : chips) {
      const float cw = std::min(ch.w, 260.0f);
      if (cx + cw > waveX - 8) {
        char more[16];
        std::snprintf(more, sizeof more, "+%d", static_cast<int>(chips.size()) - k);
        text(dl, monoFont(a), fsLabel(), ImVec2(cx, mn.y + (kCompactH - fsLabel()) * 0.5f), P.textDim, more);
        break;
      }
      ImGui::PushID(k++);
      bool rc = false;
      if (chip(a, "##chip", ImVec2(cx, mn.y + (kCompactH - kChipH) * 0.5f), cw, ch.dot, ch.round, ch.label.c_str(), ch.amt.c_str(), false, ch.dim, &rc) || rc)
        gSetLfo = l.id, gSetTarget = ch.pid, gOpenSettings = true, gPopAt = underItem();
      ImGui::PopID();
      dev.chips.emplace_back(ch.pid, ImVec2(cx + cw * 0.5f, mn.y + kCompactH * 0.5f));
      cx += cw + kChipGap;
    }
    const char* addL = tr("+ Add target");
    const float aw = chipWidth(a, addL, "", false);
    if (k == static_cast<int>(chips.size()) && cx + aw <= waveX - 8 &&
        chip(a, "##add", ImVec2(cx, mn.y + (kCompactH - kChipH) * 0.5f), aw, 0, false, addL, "", true, false))
      gAddLfo = l.id, gOpenAdd = true, gAddSearch[0] = 0, gPopAt = underItem();
  }
  text(dl, ImGui::GetFont(), fs, ImVec2(nx, mn.y + 5), P.textDim, fit(ImGui::GetFont(), fs, l.name.c_str(), std::max(8.0f, rightX - nx - 4)));
  // second line: rate, restart, target count
  {
    char b[96];
    const int n = static_cast<int>(lfo::linksOf(s, l.id).size());
    if (l.kind == LfoKind::Random)
      std::snprintf(b, sizeof b, "%s%s%s \xC2\xB7 %s", tr(lfo::triggerName(l.trigger)),
                    l.trigger == RandomTrigger::Tempo || l.trigger == RandomTrigger::Hz ? " " : "",
                    l.trigger == RandomTrigger::Tempo || l.trigger == RandomTrigger::Hz ? lfo::rateLabel(l).c_str() : "", i18n::plural(n, "%d target", "%d targets").c_str());
    else if (l.kind == LfoKind::Envelope)  // K-476 M2: "A 5 · D 300 · S 60% · R 400 ms · 2 targets"
      std::snprintf(b, sizeof b, "A %.0f \xC2\xB7 D %.0f \xC2\xB7 S %.0f%% \xC2\xB7 R %.0f ms \xC2\xB7 %s", static_cast<double>(l.attackMs),
                    static_cast<double>(l.decayMs), static_cast<double>(l.sustain * 100.0f), static_cast<double>(l.releaseMs), i18n::plural(n, "%d target", "%d targets").c_str());
    else if (l.kind == LfoKind::Chaos)
      std::snprintf(b, sizeof b, "%s \xC2\xB7 %s \xC2\xB7 %s \xC2\xB7 %s", tr(lfo::characterName(l.character)), lfo::rateLabel(l).c_str(),
                    tr(lfo::restartName(l.restart)), i18n::plural(n, "%d target", "%d targets").c_str());
    else
      std::snprintf(b, sizeof b, "%s \xC2\xB7 %s \xC2\xB7 %s", lfo::rateLabel(l).c_str(), tr(lfo::restartName(l.restart)), i18n::plural(n, "%d target", "%d targets").c_str());
    // K-535 (K-491 follow-up): quieter than the name, still 4.5:1 on the row's face (the theme's dim text read 3.76:1 in Dark)
    text(dl, ImGui::GetFont(), fsLabel(), ImVec2(x, mn.y + 22), theme::readableOn(P.textDim, P.surface800, 4.5f),
         fit(ImGui::GetFont(), fsLabel(), b, std::max(8.0f, rightX - x - 4)));
  }
  const ImVec2 w0(waveX, mn.y + 5), w1(waveX + waveW, mx.y - 5);
  dl->AddRectFilled(w0, w1, P.surface950, 3.0f);
  drawWave(a, dl, w0, w1, l, 1.0f, false, true);
  ImGui::SetCursorScreenPos(w0);
  if (ImGui::InvisibleButton("##wave", ImVec2(w1.x - w0.x, w1.y - w0.y))) gSelected = l.id;
  if (ImGui::IsItemHovered()) ui::Hint("Click to select; the full board (pop out) edits everything");
  handle(a, l, ImVec2(mx.x - 6 - 22 - 4 - 22, mn.y + 9), ImVec2(22, 22), &dev.handle);
  {
    const ImVec2 mp(mx.x - 6 - 22, mn.y + 9);
    ImGui::SetCursorScreenPos(mp);
    if (ImGui::InvisibleButton("##menu", ImVec2(22, 22))) ImGui::OpenPopup("##lfomenu");
    const bool hov = ImGui::IsItemHovered();
    for (int k = -1; k <= 1; ++k) dl->AddCircleFilled(ImVec2(mp.x + 11 + static_cast<float>(k) * 4.5f, mp.y + 11), 1.4f, hov ? P.text : P.textDim, 6);
  }
  if (ImGui::BeginPopup("##lfomenu")) {
    if (ImGui::MenuItem(tr("Add a target..."))) gAddLfo = l.id, gOpenAdd = true, gAddSearch[0] = 0;
    if (ImGui::BeginMenu(tr("Targets"), !lfo::linksOf(s, l.id).empty())) {
      for (const ModLink* m : lfo::linksOf(s, l.id)) {
        const ParamId pid{m->owner, m->index};
        if (ImGui::MenuItem((lfo::targetLabel(s, pid) + "  " + amountText(*m)).c_str())) gSetLfo = l.id, gSetTarget = pid, gOpenSettings = true;
      }
      ImGui::EndMenu();
    }
    ImGui::Separator();
    lfoMenuItems(a, l.id);
    ImGui::EndPopup();
  }
  ImGui::PopID();
  gDevCards.push_back(std::move(dev));
}

// ---- the board's parts --------------------------------------------
// The handle as a glyph (a ring in the source's colour); its box shows only on hover or drag.
void handleGlyph(const SongLfo& l, ImVec2 p, float sz, ImVec2* devAt) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton("##handle", ImVec2(sz, sz));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  if (hov) modring::hoverSource(mod::boardSource(app().doc.song(), l.id));  // K-476: its knobs show their arcs
  if (hov) ui::Hint(l.kind == LfoKind::Lfo ? "Drag onto any knob: this LFO moves it (25 percent around the knob)"
                                            : "Drag onto any knob: this source moves it (25 percent around the knob)");
  const ImVec2 c(std::round(p.x + sz * 0.5f), std::round(p.y + sz * 0.5f));
  if (devAt) *devAt = c;
  if (hov || act) dl->AddRectFilled(p, ImVec2(p.x + sz, p.y + sz), theme::withAlpha(P.text, 0.08f), 4.0f);
  const ImU32 col = colour(l.colour);
  dl->AddCircle(c, 5.5f, col, 16, 1.5f);
  dl->AddCircleFilled(c, 2.0f, col, 8);
  if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoPreviewTooltip | ImGuiDragDropFlags_SourceNoDisableHover)) {
    const ObjectId id = l.id;
    ImGui::SetDragDropPayload(kPayload, &id, sizeof id);
    ImGui::EndDragDropSource();
  }
}
// The three dots of the source's menu (the same items as the card's menu).
// The next popup under a button at [mn, mx]: from its left edge, or to its right edge in the right half
// of the screen (so it stays on it).
void popupUnder(ImVec2 mn, ImVec2 mx) {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const bool right = mn.x > vp->WorkPos.x + vp->WorkSize.x * 0.5f;
  ImGui::SetNextWindowPos(ImVec2(right ? mx.x : mn.x, mx.y + 2), ImGuiCond_Always, ImVec2(right ? 1.0f : 0.0f, 0.0f));
}
// Dev: a menu to open from a script (1 a card's menu, 2 the inspector's, 3 the inspector's presets,
// 4 the New menu, 5 the board's menu) and for which source.
int gDevMenu = 0;
ObjectId gDevMenuLfo = kNoId;
bool devMenu(int which, ObjectId id = kNoId) {
  if (gDevMenu != which || (id != kNoId && gDevMenuLfo != id)) return false;
  gDevMenu = 0;
  return true;
}
void menuDots(App& a, const SongLfo& l, ImVec2 p, float sz, bool show, int devWhich = 1) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(p);
  if (ImGui::InvisibleButton("##menu", ImVec2(sz, sz)) || devMenu(devWhich, l.id)) {
    ImGui::OpenPopup("##lfomenu");
    popupUnder(p, ImVec2(p.x + sz, p.y + sz));
  }
  const bool hov = ImGui::IsItemHovered();
  if (hov) dl->AddRectFilled(p, ImVec2(p.x + sz, p.y + sz), theme::withAlpha(P.text, 0.08f), 4.0f);
  const ImU32 dc = hov ? P.text : show ? P.textDim : theme::withAlpha(P.textDim, 0.45f);
  for (int k = -1; k <= 1; ++k) dl->AddCircleFilled(ImVec2(p.x + sz * 0.5f + static_cast<float>(k) * 4.5f, p.y + sz * 0.5f), 1.5f, dc, 6);
  if (ImGui::BeginPopup("##lfomenu")) {
    lfoMenuItems(a, l.id);
    ImGui::EndPopup();
  }
}
// The on lamp (click toggles).
void onLamp(App& a, const SongLfo& l, ImVec2 c) {
  ImGui::SetCursorScreenPos(ImVec2(c.x - 8, c.y - 8));
  if (ImGui::InvisibleButton("##on", ImVec2(16, 16))) a.doc.editLfo(l.id, l.on ? "turn LFO off" : "turn LFO on", [](SongLfo& q) { q.on = !q.on; });
  if (ImGui::IsItemHovered()) ui::Hint(l.on ? "On: click to stop this LFO (every target keeps its own value)" : "Off: click to start this LFO");
  ui::Led(ImGui::GetWindowDrawList(), c, 4.5f, l.on);
}
// The source's number (bold) and name (double-click renames) from x on the line centred at cy; the x after.
float titleText(App& a, const SongLfo& l, float x, float cy, float maxX, float fs) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const std::string num = lfo::number(a.doc.song(), l.id);
  text(dl, a.fontBold, fs, ImVec2(x, cy - fs * 0.5f - 1), P.text, num.c_str());
  x += textW(a.fontBold, fs, num.c_str()) + 6;
  if (renameField(a, l.id, ImVec2(x, cy - 10), std::max(40.0f, maxX - x))) return maxX;
  const char* shown = fit(ImGui::GetFont(), fs, l.name.c_str(), std::max(10.0f, maxX - x));
  text(dl, ImGui::GetFont(), fs, ImVec2(x, cy - fs * 0.5f - 1), P.textDim, shown);
  const float nw = std::max(30.0f, textW(ImGui::GetFont(), fs, shown));
  ImGui::SetCursorScreenPos(ImVec2(x, cy - 10));
  ImGui::InvisibleButton("##name", ImVec2(nw, 20));
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    gRename = l.id;
    std::snprintf(gRenameBuf, sizeof gRenameBuf, "%s", l.name.c_str());
  }
  if (ImGui::IsItemClicked()) gSelected = l.id;
  if (ImGui::IsItemHovered()) ui::Hint("Double-click to rename");
  return x + nw;
}
// One line saying what the source does: "Sine · 1/4 · locked to the song".
std::string summaryLine(const Song& s, const SongLfo& l) {
  std::string r = tr(lfo::kindSummary(l));
  if (l.kind != LfoKind::Random && l.kind != LfoKind::Envelope) r += std::string(" \xC2\xB7 ") + lfo::rateLabel(l);
  return r + " \xC2\xB7 " + restartNote(s, l);
}
// The eight shapes as a strip in [x0, x1] at y, `h` tall.
void shapeStrip(App& a, const SongLfo& l, float x0, float x1, float y, float h) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImU32 c = colour(l.colour);
  const int n = static_cast<int>(LfoShape::Count);
  const float gap = 3, sw = (x1 - x0 - gap * static_cast<float>(n - 1)) / static_cast<float>(n);
  ui::face::track(dl, ImVec2(std::round(x0), y), ImVec2(std::round(x1), y + h), 4.0f);  // K-633: one of eight is one joined control
  for (int k = 0; k < n; ++k) {
    const ImVec2 s0(std::round(x0 + static_cast<float>(k) * (sw + gap)), y), s1(std::round(x0 + static_cast<float>(k) * (sw + gap) + sw), y + h);
    ImGui::SetCursorScreenPos(s0);
    ImGui::PushID(k);
    const LfoShape sh = static_cast<LfoShape>(k);
    if (ImGui::InvisibleButton("##shape", ImVec2(s1.x - s0.x, h)) && l.shape != sh)
      a.doc.editLfo(l.id, "change LFO shape", [sh](SongLfo& q) {
        if (sh == LfoShape::Drawn && q.points.empty()) q.points = lfo::pointsFromShape(q);  // starts from the shape it had
        q.shape = sh;
      });
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    if (hov) ui::Hint(lfo::shapeName(sh));
    ImGui::PopID();
    const bool on = l.shape == sh;
    const theme::FaceLook look = ui::face::segment(dl, ImVec2(s0.x + 1, s0.y + 2), ImVec2(s1.x - 1, s1.y - 2), 3.0f, on, hov, held, false, c, "lfo::shapeStrip");
    const float gw = std::min(20.0f, s1.x - s0.x - 8), gh = std::min(10.0f, h - 10);
    const ImVec2 g0(std::round((s0.x + s1.x - gw) * 0.5f), std::round((s0.y + s1.y - gh) * 0.5f));
    shapeGlyph(dl, g0, ImVec2(g0.x + gw, g0.y + gh), sh, look.text);
  }
}
// An LFO's rate row: Hz / Tempo, the rate, Free / Play / Note across [x0, x1] at y.
void rateRow(App& a, const SongLfo& l, float x0, float x1, float y, float h) {
  static const char* const kSync[] = {i18n::N_("Hz"), i18n::N_("Tempo")};
  static const char* const kSyncHints[] = {i18n::N_("The rate in cycles a second"), i18n::N_("The rate in note values, following the tempo")};
  int sync = l.tempoSync ? 1 : 0;
  float sw = 0;
  if (miniSeg(a, "##sync", kSync, 2, &sync, ImVec2(x0, y), h, &sw, kSyncHints))
    a.doc.editLfo(l.id, "change LFO rate mode", [sync](SongLfo& q) { q.tempoSync = sync == 1; });
  static const char* const kRestart[] = {i18n::N_("Free"), i18n::N_("Play"), i18n::N_("Note")};
  static const char* const kRestartHints[] = {i18n::N_("Runs freely, never restarted"), i18n::N_("Locked to the song: the same place in the song is the same place in the wave"),
                                              i18n::N_("Restarts on every note of a channel (the card's menu picks which)")};
  const float rw = miniSegWidth(a, kRestart, 3);
  rateControl(a, l, ImVec2(x0 + sw + 8, y), std::max(56.0f, x1 - rw - 8 - (x0 + sw + 8)), h);
  int rs = static_cast<int>(l.restart);
  if (miniSeg(a, "##restart", kRestart, 3, &rs, ImVec2(x1 - rw, y), h, nullptr, kRestartHints))
    a.doc.editLfo(l.id, "change LFO restart", [rs, ch = a.selChannel](SongLfo& q) {
      q.restart = static_cast<LfoRestart>(rs);
      if (q.restart == LfoRestart::EachNote && q.noteChannel == kNoId) q.noteChannel = ch;
    });
}
// The targets as rows in [x0, x1] from y: where it goes (the owner's colour and name, the control),
// how far (a centred bar in the source's colour and the amount). At most `maxRows`, then "+n more";
// with `addRow`, "+ Add target" last. The height used.
constexpr float kTRowH = 24;
float targetRows(App& a, const SongLfo& l, float x0, float x1, float y, int maxRows, bool addRow, DevCard* dev, bool curves = false) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImU32 c = colour(l.colour);
  const float fs = fsLabel() + 1.0f, y0 = y;
  ImFont* mf = monoFont(a);
  const auto links = lfo::linksOf(s, l.id);
  // The amount number's room: "-100%" wide, or the widest number shown ("20 to 80%"), so every row's track
  // and curve line up in one column and never reach the number.
  float aw = std::ceil(textW(mf, fsLabel(), "-100%"));
  for (int i = 0; i < std::min(maxRows, static_cast<int>(links.size())); ++i)
    aw = std::max(aw, std::ceil(textW(mf, fsLabel(), amountText(*links[static_cast<size_t>(i)]).c_str())));
  int k = 0;
  for (const ModLink* m : links) {
    if (k >= maxRows) break;
    const ParamId pid{m->owner, m->index};
    ImGui::PushID(k++);
    const ImVec2 r0(x0, y), r1(x1, y + kTRowH);
    ImGui::SetCursorScreenPos(r0);
    if (curves) ImGui::SetNextItemAllowOverlap();  // (the curve picture on the row takes its own clicks)
    const bool click = ImGui::InvisibleButton("##t", ImVec2(r1.x - r0.x, kTRowH));
    const bool rc = ImGui::IsItemClicked(ImGuiMouseButton_Right);
    const bool hov = ImGui::IsItemHovered();
    if (click || rc) gSetLfo = l.id, gSetTarget = pid, gOpenSettings = true, gPopAt = underItem();
    if (hov) {
      dl->AddRectFilled(r0, r1, theme::withAlpha(P.text, 0.06f), 4.0f);
      ui::Hint(tr("Click: how this target moves (amount, direction, curve), or remove it"));
    }
    const uint32_t oc = lfo::targetColour(s, pid);
    const ImU32 own = macro::isMacroParam(pid) ? colour(6) : oc ? theme::content(oc) : P.textDim;
    const float cy = y + kTRowH * 0.5f;
    dl->AddRectFilled(ImVec2(x0 + 6, cy - 6), ImVec2(x0 + 9, cy + 6), m->enabled ? own : theme::withAlpha(own, 0.35f), 1.5f);
    // The amount: a 40 px track, filled from its middle by the amount, the number after it (in the room `aw`).
    const std::string amt = amountText(*m);
    const float bw = 40;
    const float ax = x1 - 6 - aw;
    // 0.7.9 (the inspector): the target's curve, a small picture with the LFO's position on it.
    const float cw = curves ? 28.0f : 0.0f;
    const float bx = ax - 8 - bw - (curves ? cw + 10 : 0.0f);
    dl->AddLine(ImVec2(bx, cy), ImVec2(bx + bw, cy), theme::withAlpha(P.text, 0.14f), 2.0f);
    const float mid = bx + bw * 0.5f, amtF = m->mode == kModAbsolute ? (m->max - m->min) : m->amount;
    const float fx = mid + std::clamp(amtF, -1.0f, 1.0f) * bw * 0.5f * (m->invert ? -1.0f : 1.0f);
    const ImU32 fc = m->enabled && l.on ? c : theme::withAlpha(c, 0.4f);
    if (m->mode == kModAbsolute) dl->AddLine(ImVec2(bx + bw * m->min, cy), ImVec2(bx + bw * m->max, cy), fc, 2.0f);
    else if (m->direction == kModBothWays) dl->AddLine(ImVec2(mid - std::fabs(fx - mid), cy), ImVec2(mid + std::fabs(fx - mid), cy), fc, 2.0f);
    else dl->AddLine(ImVec2(mid, cy), ImVec2(fx, cy), fc, 2.0f);
    text(dl, mf, fsLabel(), ImVec2(x1 - 6 - textW(mf, fsLabel(), amt.c_str()), cy - fsLabel() * 0.5f - 1), m->enabled ? P.textDim : P.textFaint, amt.c_str());
    if (curves) {
      curveui::Options co;
      co.colour = c;
      co.place = "lfo";
      const ModLink ml = *m;
      curveui::miniPreview(a, "##crv", curveKey(l.id, pid), ml.curve, ml.curveShape, curveui::linkInput(a, ml), ImVec2(bx + bw + 10, cy - 8), ImVec2(cw, 16),
                           targetCurveCommit(a, l.id, pid), co);
    }
    // Owner (dim) then the control.
    const std::string full = lfo::targetLabel(s, pid);
    const size_t at = full.rfind(" \xC2\xB7 ");
    const std::string owner = at == std::string::npos ? std::string() : full.substr(0, at), ctl = at == std::string::npos ? full : full.substr(at + 4);
    float tx = x0 + 16;
    const float room = bx - 10 - tx;
    const float ow = owner.empty() ? 0 : std::min(room * 0.45f, textW(ImGui::GetFont(), fs, owner.c_str()));
    if (!owner.empty()) {
      text(dl, ImGui::GetFont(), fs, ImVec2(tx, cy - fs * 0.5f - 1), P.textDim, fit(ImGui::GetFont(), fs, owner.c_str(), ow + 0.5f));
      tx += ow + 6;
    }
    const char* ctlShown = fit(ImGui::GetFont(), fs, ctl.c_str(), std::max(10.0f, bx - 10 - tx));
    if (dev) {
      const float ax0 = x1 - 6 - textW(mf, fsLabel(), amt.c_str());
      dev->rows.push_back({x0 + 16, tx + textW(ImGui::GetFont(), fs, ctlShown), bx, bx + bw, bx + bw + 10, bx + bw + 10 + cw, ax0, x1 - 6});
    }
    text(dl, ImGui::GetFont(), fs, ImVec2(tx, cy - fs * 0.5f - 1), m->enabled ? P.text : P.textFaint, ctlShown);
    if (dev) dev->chips.emplace_back(pid, ImVec2((x0 + x1) * 0.5f, cy));
    ImGui::PopID();
    y += kTRowH;
  }
  const int more = static_cast<int>(links.size()) - k;
  if (more > 0 || addRow) {
    const float cy = y + kTRowH * 0.5f;
    float tx = x0 + 6;
    if (more > 0) {
      char b[48];
      std::snprintf(b, sizeof b, "%s", i18n::plural(more, "+%d more", "+%d more").c_str());
      ImGui::SetCursorScreenPos(ImVec2(tx, y));
      const float w = textW(ImGui::GetFont(), fs, b) + 8;
      if (ImGui::InvisibleButton("##more", ImVec2(w, kTRowH))) gSelected = l.id;
      const bool hov = ImGui::IsItemHovered();
      if (hov) ui::Hint("Select this source to see every target");
      text(dl, ImGui::GetFont(), fs, ImVec2(tx, cy - fs * 0.5f - 1), hov ? P.text : P.textDim, b);
      tx += w + 10;
    }
    if (addRow) {
      const char* al = tr("+ Add target");
      ImGui::SetCursorScreenPos(ImVec2(tx - 6, y));
      const float w = textW(ImGui::GetFont(), fs, al) + 12;
      if (ImGui::InvisibleButton("##add", ImVec2(w, kTRowH))) gAddLfo = l.id, gOpenAdd = true, gAddSearch[0] = 0, gPopAt = underItem();
      const bool hov = ImGui::IsItemHovered();
      if (hov) dl->AddRectFilled(ImVec2(tx - 6, y), ImVec2(tx - 6 + w, y + kTRowH), theme::withAlpha(P.text, 0.06f), 4.0f);
      text(dl, ImGui::GetFont(), fs, ImVec2(tx, cy - fs * 0.5f - 1), hov ? P.text : P.textDim, al);
      if (dev) dev->add = ImVec2(tx + w * 0.5f, cy);
    }
    y += kTRowH;
  }
  return y - y0;
}
// A card or panel frame: raised on the board, an outline in the source's colour when selected.
void frame(ImVec2 mn, ImVec2 mx, ImU32 c, bool sel, bool hov) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (trackerLook()) {
    dl->AddRectFilled(mn, mx, P.surface800);
    trackerview::bevelBox(dl, mn, mx, false);
    if (sel) dl->AddRect(mn, mx, c, 0, 0, 1.5f);
    return;
  }
  dl->AddRectFilled(mn, mx, P.surface800, 6.0f);
  dl->AddRect(mn, mx, sel ? c : hov ? P.lineStrong : P.line, 6.0f, 0, sel ? 1.5f : 1.0f);
}
void wavePanel(App& a, const SongLfo& l, ImVec2 w0, ImVec2 w1, float cycles) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const bool tl = trackerLook();
  dl->AddRectFilled(w0, w1, P.field, tl ? 0.0f : 4.0f);
  if (tl) trackerview::bevelBox(dl, w0, w1, true);
  drawWave(a, dl, ImVec2(w0.x + 1, w0.y + 1), ImVec2(w1.x - 1, w1.y - 1), l, cycles, true, true);
}

// ---- the drawn shape: tools and editor (0.7.9) ------------------------------------
constexpr int kGrids[] = {0, 4, 8, 16, 32, 64};
constexpr int kGridCount = 6;
int gTool = 0;        // 0 points, 1 pencil
int gGrid = 0;        // index into kGrids
int gSelPoint = -1;   // the selected point (of gSelPointKey: an LFO's id, or a drawn curve's key)
uint64_t gSelPointKey = 0;
// A gesture in progress: shown from gEditPts, written as one edit when the mouse is let go.
bool gEditing = false;
uint64_t gEditKey = 0;
std::vector<LfoPoint> gEditPts;
int gDragIdx = -1, gCurveIdx = -1;
float gCurveStart = 0, gDragY0 = 0;
std::vector<std::pair<float, float>> gStroke;
const char* gEditLabel = "draw LFO shape";

int gridSteps() { return kGrids[std::clamp(gGrid, 0, kGridCount - 1)]; }
std::vector<LfoPoint> pointsOf(const SongLfo& l) { return l.points.empty() ? lfo::defaultPoints() : l.points; }
// One edit of the drawn points (one undo step).
void setPoints(App& a, ObjectId id, const char* label, std::vector<LfoPoint> pts) {
  a.doc.editLfo(id, label, [pts](SongLfo& q) {
    q.points = pts;
    q.shape = LfoShape::Drawn;
  });
}
// Draws this LFO's own shape as points ("Edit this shape"): one edit.
void editThisShape(App& a, const SongLfo& l) {
  a.doc.editLfo(l.id, "edit LFO shape", [](SongLfo& q) {
    q.points = lfo::pointsFromShape(q);
    q.shape = LfoShape::Drawn;
  });
  gSelected = l.id;
}

// A small flat button drawn like a segment (the label at the label size); true when clicked.
bool smallButton(App& a, const char* id, const char* label, ImVec2 p, float h, const char* hint, bool enabled = true) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImFont* f = ImGui::GetFont();
  const float fs = fsLabel();
  const char* lb = tr(label);
  const float w = std::ceil(textW(f, fs, lb)) + 16;
  ImGui::SetCursorScreenPos(p);
  const bool click = ImGui::InvisibleButton(id, ImVec2(w, h)) && enabled;
  const bool hov = ImGui::IsItemHovered() && enabled;
  if (hov && hint) ui::Hint(hint);
  // K-628: the shared button face
  const theme::FaceLook look = ui::face::button(dl, p, ImVec2(p.x + w, p.y + h), theme::radius(), false, hov, enabled && ImGui::IsItemActive(), !enabled, 0, "lfo.button");
  text(dl, f, fs, ImVec2(p.x + 8, p.y + (h - fs) * 0.5f - 1), look.text, lb);
  (void)a;
  return click;
}
float smallButtonWidth(const char* label) { return std::ceil(textW(ImGui::GetFont(), fsLabel(), tr(label))) + 16; }

// The drawing tools over the editor, two rows across [x0, x1] from y; the height used.
float shapeTools(App& a, const SongLfo& l, float x0, float x1, float y) {
  const float h = 22, gap = 8;
  {
    static const char* const kTools[] = {i18n::N_("Points"), i18n::N_("Pencil")};
    static const char* const kToolHints[] = {i18n::N_("Click to add a point, drag a point to move it, drag a line's middle to bend it, right-click a point to remove it"),
                                             i18n::N_("Draw the shape by hand; with a grid, every cell you cross becomes a step")};
    float tw = 0;
    miniSeg(a, "##tool", kTools, 2, &gTool, ImVec2(x0, y), h, &tw, kToolHints);
    static const char* const kGridNames[] = {i18n::N_("No grid"), "4", "8", "16", "32", "64"};
    char cur[32];
    if (gGrid == 0) std::snprintf(cur, sizeof cur, "%s", tr(kGridNames[0]));
    else std::snprintf(cur, sizeof cur, "%s %s", tr("Grid"), kGridNames[gGrid]);
    ImGui::SetCursorScreenPos(ImVec2(x0 + tw + gap, y));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, std::max(0.0f, (h - ImGui::GetFontSize()) * 0.5f)));
    ImGui::SetNextItemWidth(96);
    if (ui::FitBeginCombo("##grid", cur)) {
      for (int k = 0; k < kGridCount; ++k) {
        char b[32];
        if (k == 0) std::snprintf(b, sizeof b, "%s", tr(kGridNames[0]));
        else std::snprintf(b, sizeof b, tr("%s steps"), kGridNames[k]);
        if (ImGui::Selectable(b, gGrid == k)) gGrid = k;
      }
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ui::Hint("Snap points to even steps of the cycle; the pencil draws one step per cell");
    ImGui::PopStyleVar();
  }
  y += h + 6;
  {
    const std::vector<LfoPoint> pts = pointsOf(l);
    const bool has = gSelPointKey == l.id && gSelPoint >= 0 && gSelPoint < static_cast<int>(pts.size());
    static const char* const kKinds[] = {i18n::N_("Line"), C_("curve shape", "Smooth"), C_("step shape", "Step")};
    static const char* const kKindHints[] = {i18n::N_("A straight line to the next point (drag its middle to bend it)"),
                                             i18n::N_("A smooth curve, flat at both points"), i18n::N_("Holds this point's value until the next point")};
    int k = has ? pts[static_cast<size_t>(gSelPoint)].kind : -1;
    const int before = k;
    if (miniSeg(a, "##pkind", kKinds, 3, &k, ImVec2(x0, y), h, nullptr, kKindHints) && has && k != before) {
      std::vector<LfoPoint> v = pts;
      v[static_cast<size_t>(gSelPoint)].kind = static_cast<uint8_t>(k);
      setPoints(a, l.id, "change LFO point", v);
    }
    // Flip, Invert, Clear at the right.
    const float wc = smallButtonWidth("Clear"), wi = smallButtonWidth(C_("flip", "Invert")), wf = smallButtonWidth("Flip");
    float bx = x1 - wc - 6 - wi - 6 - wf;
    if (smallButton(a, "##flip", "Flip", ImVec2(bx, y), h, "Mirror the shape left to right: the cycle runs backwards"))
      setPoints(a, l.id, "flip LFO shape", lfo::flipPoints(pts));
    bx += wf + 6;
    if (smallButton(a, "##invert", C_("flip", "Invert"), ImVec2(bx, y), h, "Turn the shape upside down")) setPoints(a, l.id, "invert LFO shape", lfo::invertPoints(pts));
    bx += wi + 6;
    if (smallButton(a, "##clear", "Clear", ImVec2(bx, y), h, "A flat line at the middle, to draw on")) {
      setPoints(a, l.id, "clear LFO shape", lfo::clearPoints());
      gSelPoint = -1;
    }
  }
  return h + 6 + h;
}

// The point editor in [mn, mx]: an LFO's drawn cycle or (0.7.9) a drawn mapping curve, its points and
// the lines' bend handles. `key` names what is edited (an LFO's id, or a curve's key with the top bit
// set): the gesture in progress and the selected point belong to it.
struct PointTarget {
  uint64_t key = 0;
  std::vector<LfoPoint> pts;     // board space: y -1..1
  bool wrap = true;              // an LFO cycle (the last point runs on to the first); else a curve, flat outside its points
  bool steps = false;            // an LFO's flat steps between the points
  bool forceCommit = false;      // write the points even when unchanged (an LFO that is not drawn yet)
  ImU32 colour = 0;
  const SongLfo* lfo = nullptr;  // the LFO (its pencil, its wave picture)
  std::function<void(const char*, std::vector<LfoPoint>)> commit;
  double input = -1;             // a curve: the source now (the dot), 0..1
  bool selected = false;         // the handles show at rest
};
ImVec2 gDevEditor0, gDevEditor1;
ImVec2 gDevCurveEditor0, gDevCurveEditor1;
uint64_t gDevCurveKey = 0;
// A curve's points (board space) in the curve's own space (y 0..1), and back.
std::vector<LfoPoint> toUnit(std::vector<LfoPoint> v) {
  for (auto& p : v) p.y = (p.y + 1.0f) * 0.5f;
  return v;
}
std::vector<LfoPoint> toBoard(std::vector<LfoPoint> v) {
  for (auto& p : v) p.y = p.y * 2.0f - 1.0f;
  return v;
}
void pointEditor(App& a, const PointTarget& t, ImVec2 mn, ImVec2 mx) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImU32 c = t.colour;
  ImGui::SetCursorScreenPos(mn);
  ImGui::InvisibleButton("##drawn", ImVec2(mx.x - mn.x, mx.y - mn.y), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const bool hov = ImGui::IsItemHovered();
  // K-538: a wrapping shape is drawn by drawWave (6 px in at the top and bottom): its points and handles the same.
  const float pad = t.wrap ? 6.0f : 8.0f;
  auto toScreen = [&](const LfoPoint& p) { return ImVec2(mn.x + p.x * (mx.x - mn.x), mx.y - pad - (p.y + 1) * 0.5f * (mx.y - mn.y - pad * 2)); };
  auto fromScreen = [&](ImVec2 sp) {
    return std::make_pair(std::clamp((sp.x - mn.x) / (mx.x - mn.x), 0.0f, 1.0f), std::clamp(((mx.y - pad - sp.y) / (mx.y - mn.y - pad * 2)) * 2 - 1, -1.0f, 1.0f));
  };
  const bool mine = gEditing && gEditKey == t.key;
  std::vector<LfoPoint> pts = mine ? gEditPts : t.pts;
  const int steps = gridSteps();
  const ImVec2 m = ImGui::GetIO().MousePos;
  // What is under the pointer: a point, or a straight line's bend handle.
  int near = -1, nearCurve = -1;
  SongLfo shown = t.lfo ? *t.lfo : SongLfo{};
  shown.points = pts;
  shown.shape = LfoShape::Drawn;
  lfo::DrawnTable table{};
  if (t.wrap) lfo::buildTable(shown, table);
  const std::vector<LfoPoint> unit = t.wrap ? std::vector<LfoPoint>{} : toUnit(pts);
  auto valueAt = [&](float x) {
    if (!t.wrap) return static_cast<float>(drawnCurveAt(unit.data(), static_cast<int>(unit.size()), x) * 2.0 - 1.0);
    // K-538: between table entries as the line is drawn (waveAt reads the shape, not the nearest entry)
    SongLfo u = shown;
    u.phase = 0, u.depth = 1, u.offset = 0, u.unipolar = false;
    return waveAt(u, &table, static_cast<double>(x));
  };
  std::vector<ImVec2> handles(pts.size(), ImVec2(-1e9f, -1e9f));
  for (size_t i = 0; i < pts.size(); ++i) {
    const ImVec2 sp = toScreen(pts[i]);
    if (std::hypot(sp.x - m.x, sp.y - m.y) < 8) near = static_cast<int>(i);
    if (pts[i].kind != kLfoPointCurve || t.steps || pts.size() < 2) continue;
    if (!t.wrap && i + 1 >= pts.size()) continue;  // a curve's last point: nothing after it
    const float x0 = pts[i].x, x1 = i + 1 < pts.size() ? pts[i + 1].x : pts[0].x + 1.0f;
    if (x1 - x0 < 0.03f) continue;
    float hx = (x0 + x1) * 0.5f;
    if (hx >= 1.0f) hx -= 1.0f;
    LfoPoint hp{hx, valueAt(hx), 0, 0};
    handles[i] = toScreen(hp);
    if (near < 0 && std::hypot(handles[i].x - m.x, handles[i].y - m.y) < 7) nearCurve = static_cast<int>(i);
  }
  const bool pencil = gTool == 1 && t.lfo;
  const bool lfoEdit = t.lfo != nullptr;
  if (a11ygraph::on() && !mine) {  // K-475: the points from the keyboard
    a11ygraph::Graph g;
    g.name = lfoEdit ? i18n::tr("LFO shape") : i18n::tr("Curve");
    for (const LfoPoint& q : pts) {
      a11y::GraphPoint p;
      p.x = static_cast<double>(q.x), p.y = static_cast<double>(q.y);
      g.pts.push_back(p);
    }
    g.shape.x1 = t.wrap ? 1.0 - 1.0 / lfo::kTableSize : 1.0;
    g.shape.y0 = -1, g.shape.stepY = 0.02;
    if (steps >= 2) g.shape.stepX = 1.0 / steps;
    g.shape.minPoints = 1, g.shape.maxPoints = t.wrap ? kLfoMaxPoints : kCurveMaxPoints;
    g.words = [&](int, const a11y::GraphPoint& p) {
      char s[48];
      if (lfoEdit) std::snprintf(s, sizeof s, "%.0f %%, %+.0f %%", p.x * 100.0, p.y * 100.0);
      else std::snprintf(s, sizeof s, "%.0f %%, %.0f %%", p.x * 100.0, (p.y + 1.0) * 50.0);
      return std::string(s);
    };
    g.at = [&](int i, const a11y::GraphPoint&) { return toScreen(pts[static_cast<size_t>(i)]); };
    a11ygraph::run(a, ImGui::GetItemID(), mn, mx, g, [&](const a11ygraph::Edit& e) {
      std::vector<LfoPoint> to = pts;
      const char* label = lfoEdit ? "move LFO point" : "move curve point";
      if (e.inserted >= 0) {
        const auto& p = e.pts[static_cast<size_t>(e.inserted)];
        to.insert(to.begin() + e.inserted, LfoPoint{static_cast<float>(p.x), static_cast<float>(p.y), 0.0f, steps >= 2 ? kLfoPointStep : kLfoPointCurve});
        label = lfoEdit ? "add LFO point" : "add curve point";
      } else if (e.removed >= 0) {
        to.erase(to.begin() + e.removed);
        label = lfoEdit ? "remove LFO point" : "remove curve point";
      } else {
        for (size_t i = 0; i < to.size(); ++i) to[i].x = static_cast<float>(e.pts[i].x), to[i].y = static_cast<float>(e.pts[i].y);
      }
      if (t.lfo) gSelected = t.lfo->id;
      if (t.commit) t.commit(label, to);
    });
  }
  // Starting a gesture.
  if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    gEditing = true, gEditKey = t.key, gEditPts = pts, gDragIdx = -1, gCurveIdx = -1;
    if (t.lfo) gSelected = t.lfo->id;
    const auto [fx, fy] = fromScreen(m);
    if (pencil) {
      gStroke = {{fx, fy}};
      gEditPts = lfo::drawStroke(*t.lfo, gStroke, steps);
      gEditLabel = "draw LFO shape";
    } else if (near >= 0) {
      gDragIdx = near, gSelPoint = near, gSelPointKey = t.key;
      gEditLabel = lfoEdit ? "move LFO point" : "move curve point";
    } else if (nearCurve >= 0) {
      gCurveIdx = nearCurve, gCurveStart = pts[static_cast<size_t>(nearCurve)].curve, gDragY0 = m.y;
      gSelPoint = nearCurve, gSelPointKey = t.key;
      gEditLabel = lfoEdit ? "bend LFO line" : "bend curve line";
    } else if (static_cast<int>(pts.size()) < (t.wrap ? kLfoMaxPoints : kCurveMaxPoints)) {
      LfoPoint np{lfo::snapX(fx, steps), fy, 0.0f, steps >= 2 ? kLfoPointStep : kLfoPointCurve};
      if (t.wrap && np.x >= 1.0f) np.x = 0.0f;
      gEditPts.push_back(np);
      std::stable_sort(gEditPts.begin(), gEditPts.end(), [](const LfoPoint& x, const LfoPoint& y) { return x.x < y.x; });
      for (size_t i = 0; i < gEditPts.size(); ++i)
        if (gEditPts[i] == np) gDragIdx = static_cast<int>(i);
      gSelPoint = gDragIdx, gSelPointKey = t.key;
      gEditLabel = lfoEdit ? "add LFO point" : "add curve point";
    }
  }
  // Going on.
  if (gEditing && gEditKey == t.key && ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    const auto [fx, fy] = fromScreen(m);
    if (pencil && !gStroke.empty()) {
      if (std::fabs(fx - gStroke.back().first) > 0.001f || std::fabs(fy - gStroke.back().second) > 0.005f) {
        gStroke.emplace_back(fx, fy);
        gEditPts = lfo::drawStroke(*t.lfo, gStroke, steps);
      }
    } else if (gDragIdx >= 0 && gDragIdx < static_cast<int>(gEditPts.size()) && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
      LfoPoint& p = gEditPts[static_cast<size_t>(gDragIdx)];
      const float lo = gDragIdx > 0 ? gEditPts[static_cast<size_t>(gDragIdx) - 1].x : 0.0f;
      const float end = t.wrap ? 1.0f - 1.0f / lfo::kTableSize : 1.0f;
      const float hi = gDragIdx + 1 < static_cast<int>(gEditPts.size()) ? gEditPts[static_cast<size_t>(gDragIdx) + 1].x : end;
      p.x = gl::clampSafe(lfo::snapX(fx, steps), lo, hi);
      p.y = fy;
    } else if (gCurveIdx >= 0 && gCurveIdx < static_cast<int>(gEditPts.size())) {
      // Up bends the line up (it rises late), down bends it down.
      gEditPts[static_cast<size_t>(gCurveIdx)].curve = std::clamp(gCurveStart + (m.y - gDragY0) / 80.0f, -1.0f, 1.0f);
    }
  }
  // Done: one edit (one undo step; one change for the others in a shared session).
  if (ImGui::IsItemDeactivated() && gEditing && gEditKey == t.key) {
    gEditing = false;
    if ((gEditPts != t.pts || t.forceCommit) && t.commit) t.commit(gEditLabel, gEditPts);
    gStroke.clear();
    gDragIdx = gCurveIdx = -1;
    pts = gEditPts;
  }
  if (hov && near >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && pts.size() > 1) {
    pts.erase(pts.begin() + near);
    if (t.commit) t.commit(lfoEdit ? "remove LFO point" : "remove curve point", pts);
    if (gSelPointKey == t.key) gSelPoint = -1;
  }
  if (hov) ui::Hint(pencil ? "Draw the shape: drag across it (with a grid, each cell becomes a step)"
                           : "Click to add a point, drag to move it, drag a line's middle to bend it, right-click a point to remove it");
  // The picture.
  const bool tl = trackerLook();
  dl->AddRectFilled(mn, mx, P.field, tl ? 0.0f : 4.0f);
  if (tl) trackerview::bevelBox(dl, mn, mx, true);
  else dl->AddRect(mn, mx, hov || mine ? P.lineStrong : P.line, 4.0f);
  if (steps >= 2) {
    for (int k = 1; k < steps; ++k) {
      const float x = std::round(mn.x + (mx.x - mn.x) * static_cast<float>(k) / static_cast<float>(steps)) + 0.5f;
      dl->AddLine(ImVec2(x, mn.y + 1), ImVec2(x, mx.y - 1), theme::withAlpha(P.text, k % 4 == 0 ? 0.12f : 0.06f));
    }
  }
  if (t.wrap) {
    shown.phase = 0, shown.depth = 1, shown.offset = 0, shown.unipolar = false;
    drawWave(a, dl, mn, mx, shown, 1.0f, steps < 2, false);
  } else {
    // A drawn curve: a faint straight line for reference, the curve filled under its line, the dot.
    const float y0 = mx.y - pad, y1 = mn.y + pad;
    if (steps < 2)
      for (int k = 1; k < 4; ++k) {
        const float x = std::round(mn.x + (mx.x - mn.x) * static_cast<float>(k) / 4.0f) + 0.5f;
        dl->AddLine(ImVec2(x, mn.y + 1), ImVec2(x, mx.y - 1), theme::withAlpha(P.text, 0.05f));
      }
    dl->AddLine(ImVec2(mn.x + 1, y0), ImVec2(mx.x - 1, y1), theme::withAlpha(P.text, 0.10f));
    const int n = std::max(16, static_cast<int>(mx.x - mn.x));
    std::vector<ImVec2> line;
    line.reserve(static_cast<size_t>(n) + 1);
    for (int i = 0; i <= n; ++i) {
      const float x = static_cast<float>(i) / static_cast<float>(n);
      line.push_back(toScreen(LfoPoint{x, valueAt(x), 0, 0}));
    }
    for (int i = 0; i + 1 < static_cast<int>(line.size()); ++i) {
      const ImVec2 p0 = line[static_cast<size_t>(i)], p1 = line[static_cast<size_t>(i) + 1];
      dl->AddQuadFilled(ImVec2(p0.x, y0), p0, p1, ImVec2(p1.x, y0), theme::withAlpha(c, 0.12f));
    }
    dl->AddPolyline(line.data(), static_cast<int>(line.size()), c, ImDrawFlags_None, 1.6f);
    if (t.input >= 0) {
      const float ix = static_cast<float>(std::clamp(t.input, 0.0, 1.0));
      const ImVec2 dc = toScreen(LfoPoint{ix, valueAt(ix), 0, 0});
      dl->AddLine(ImVec2(dc.x, mn.y + 1), ImVec2(dc.x, mx.y - 1), theme::withAlpha(c, 0.30f));
      dl->AddCircleFilled(dc, 4.0f, c, 16);
      dl->AddCircle(dc, 4.0f, P.surface950, 16, 1.0f);
    }
  }
  {  // K-538 (--dev-input "sdlpt / pts / ptat lfo.shape | lfo.curve"): the points where they are drawn
    pui::DevPoints dp;
    dp.x0 = mn.x, dp.x1 = mx.x, dp.y0 = mn.y + pad, dp.y1 = mx.y - pad, dp.span = 1.0, dp.drag = mine ? gDragIdx : -1, dp.hot = near;
    for (const LfoPoint& q : pts) {
      dp.pts.push_back({static_cast<double>(q.x), (static_cast<double>(q.y) + 1.0) * 0.5, static_cast<double>(q.curve)});
      dp.at.push_back(toScreen(q));
    }
    pui::devPointsSet(t.wrap ? "lfo.shape" : "lfo.curve", dp);
    if (t.wrap)  // K-538 (--dev-input "dot lfo.shape.pt<i>"): each point against the wave drawWave draws (6 px in) at its x
      for (size_t i = 0; i < pts.size() && i < 8; ++i) {
        const ImVec2 sp = toScreen(pts[i]);
        const float ly = (mx.y - 6.0f) - (valueAt(pts[i].x) + 1.0f) * 0.5f * (mx.y - mn.y - 12.0f);
        const ImVec2 seg[2] = {ImVec2(sp.x - 1.0f, ly), ImVec2(sp.x + 1.0f, ly)};
        pui::devDotSet("lfo.shape.pt" + std::to_string(i), sp, seg, 2, true);
      }
  }
  const bool showMarks = hov || mine || t.selected;
  for (size_t i = 0; i < pts.size(); ++i) {
    const ImVec2 sp = toScreen(pts[i]);
    const bool selP = gSelPointKey == t.key && gSelPoint == static_cast<int>(i);
    const float r = static_cast<int>(i) == near || selP ? 5.0f : 3.5f;
    dl->AddCircleFilled(sp, r, c, 12);
    dl->AddCircle(sp, r, P.field, 12, 1.5f);
    if (selP) dl->AddCircle(sp, r + 3, P.text, 16, 1.0f);
    if (showMarks && handles[i].x > -1e8f) {
      const ImVec2 h = handles[i];
      const float hr = static_cast<int>(i) == nearCurve || (gCurveIdx == static_cast<int>(i) && mine) ? 4.5f : 3.0f;
      dl->AddQuadFilled(ImVec2(h.x, h.y - hr), ImVec2(h.x + hr, h.y), ImVec2(h.x, h.y + hr), ImVec2(h.x - hr, h.y), theme::withAlpha(P.text, 0.55f));
    }
  }
}
void shapeEditor(App& a, const SongLfo& l, ImVec2 mn, ImVec2 mx) {
  gDevEditor0 = mn, gDevEditor1 = mx;
  PointTarget t;
  t.key = l.id;
  t.pts = pointsOf(l);
  t.wrap = true;
  t.steps = l.drawnSteps;
  t.forceCommit = l.shape != LfoShape::Drawn;
  t.colour = colour(l.colour);
  t.lfo = &l;
  const ObjectId id = l.id;
  t.commit = [&a, id](const char* label, std::vector<LfoPoint> p) { setPoints(a, id, label, std::move(p)); };
  t.selected = gSelected == l.id;
  pointEditor(a, t, mn, mx);
}

// ---- the calm cards and the inspector ------------------------------------
constexpr float kAHead = 36, kAWave = 76, kAInspW = 344;
int cardRowsA(const Song& s, const SongLfo& l) { return std::min(3, static_cast<int>(lfo::linksOf(s, l.id).size())); }
float cardHeightA(const Song& s, const SongLfo* l) {
  int rows = l ? cardRowsA(s, *l) : 0;
  const bool more = l && static_cast<int>(lfo::linksOf(s, l->id).size()) > 3;
  return kAHead + kAWave + 8 + 18 + 10 + 1 + 6 + static_cast<float>(rows + (more ? 1 : 0)) * kTRowH + (more ? 0 : kTRowH) + 8;
}
void calmCard(App& a, const SongLfo& l, ImVec2 mn, ImVec2 mx) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImU32 c = colour(l.colour);
  const bool sel = gSelected == l.id;
  const bool hov = ImGui::IsMouseHoveringRect(mn, mx) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
  DevCard dev{l.id, mn, mx, {}, {}, {}, {}, {}};
  ImGui::PushID(static_cast<int>(l.id));
  ImGui::SetCursorScreenPos(mn);
  ImGui::SetNextItemAllowOverlap();
  if (ImGui::InvisibleButton("##card", ImVec2(mx.x - mn.x, mx.y - mn.y))) gSelected = l.id;
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##lfomenu");
  frame(mn, mx, c, sel, hov);
  const float cy = mn.y + kAHead * 0.5f + 1;
  onLamp(a, l, ImVec2(mn.x + 16, cy));
  const float right = mx.x - 8 - 24 - 2 - 24;
  titleText(a, l, mn.x + 28, cy, right - 8, ImGui::GetFontSize() - 1.0f);
  handleGlyph(l, ImVec2(right, cy - 12), 24, &dev.handle);
  menuDots(a, l, ImVec2(mx.x - 8 - 24, cy - 12), 24, hov || sel);
  if (!s.lfo(l.id)) {
    ImGui::PopID();
    return;
  }
  float y = mn.y + kAHead;
  const ImVec2 w0(mn.x + 10, y), w1(mx.x - 10, y + kAWave);
  wavePanel(a, l, w0, w1, 2.0f);
  y += kAWave + 8;
  {
    const std::string sum = summaryLine(s, l);
    const float fs = fsLabel() + 0.5f;
    text(dl, ImGui::GetFont(), fs, ImVec2(w0.x + 2, y + (18 - fs) * 0.5f - 1), P.textDim, fit(ImGui::GetFont(), fs, sum.c_str(), w1.x - w0.x - 4));
  }
  y += 18 + 10;
  dl->AddLine(ImVec2(w0.x, y - 0.5f), ImVec2(w1.x, y - 0.5f), theme::withAlpha(P.line, 0.8f));
  y += 6;
  const auto links = lfo::linksOf(s, l.id);
  if (links.empty()) {
    const float fs = fsLabel() + 1.0f;
    text(dl, ImGui::GetFont(), fs, ImVec2(w0.x + 6, y + (kTRowH - fs) * 0.5f - 1), P.textDim, tr("Moves nothing yet"));
    y += kTRowH;
    const char* al = tr("+ Add target");
    const float aw = textW(ImGui::GetFont(), fs, al) + 12;
    ImGui::SetCursorScreenPos(ImVec2(w1.x - aw, y - kTRowH));
    if (ImGui::InvisibleButton("##add", ImVec2(aw, kTRowH))) gAddLfo = l.id, gOpenAdd = true, gAddSearch[0] = 0, gPopAt = underItem();
    const bool ah = ImGui::IsItemHovered();
    if (ah) dl->AddRectFilled(ImVec2(w1.x - aw, y - kTRowH), ImVec2(w1.x, y), theme::withAlpha(P.text, 0.06f), 4.0f);
    text(dl, ImGui::GetFont(), fs, ImVec2(w1.x - aw + 6, y - kTRowH + (kTRowH - fs) * 0.5f - 1), ah ? P.text : P.textDim, al);
    dev.add = ImVec2(w1.x - aw * 0.5f, y - kTRowH * 0.5f);
  } else {
    targetRows(a, l, w0.x - 4, w1.x + 4, y, 3, static_cast<int>(links.size()) <= 3, &dev);
  }
  ImGui::PopID();
  gDevCards.push_back(std::move(dev));
}
// The inspector: everything about the selected source, in one column, or in two where the place is
// short (the left: the picture, its shape and drawing tools; the right: rate, knobs and targets).
float inspectorWidth(float W, float H) { return H < 620 && W >= 840 ? std::clamp(std::floor(W * 0.6f), 560.0f, 720.0f) : kAInspW; }
void inspector(App& a, ImVec2 mn, ImVec2 mx) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  ImDrawList* pdl = ImGui::GetWindowDrawList();
  const bool tl = trackerLook();
  if (!tl) pdl->AddRectFilled(mn, mx, P.surface800, 6.0f), pdl->AddRect(mn, mx, P.line, 6.0f);
  else pdl->AddRectFilled(mn, mx, P.surface800), trackerview::bevelBox(pdl, mn, mx, false);
  ImGui::SetCursorScreenPos(mn);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::BeginChild("##inspector", ImVec2(mx.x - mn.x, mx.y - mn.y), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  ImGui::PopStyleVar();
  const SongLfo* L = s.lfo(gSelected);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 o = ImGui::GetCursorScreenPos();
  const float W = mx.x - mn.x, H = mx.y - mn.y;
  const bool two = W >= 560;
  const float pad = 16, colGap = 24;
  const float colW = two ? std::floor((W - pad * 2 - colGap) * 0.5f) : W - pad * 2;
  const float lx0 = o.x + pad, lx1 = lx0 + colW;
  const float rx0 = two ? lx1 + colGap : lx0, rx1 = two ? rx0 + colW : lx1;
  if (!L) {
    text(dl, ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(lx0, o.y + 18), P.textDim, tr("Select a source to edit it"));
    ImGui::EndChild();
    return;
  }
  const SongLfo l = *L;
  const ImU32 c = colour(l.colour);
  ImGui::PushID(static_cast<int>(l.id));
  float y = o.y + 14;
  // Header across the whole width: the colour, on lamp, name; Presets, the handle and the menu.
  {
    const float x1 = two ? rx1 : lx1;
    const float cy = y + 12;
    dl->AddRectFilled(ImVec2(lx0, cy - 9), ImVec2(lx0 + 3, cy + 9), c, 1.5f);
    onLamp(a, l, ImVec2(lx0 + 16, cy));
    const float pw = smallButtonWidth("Presets");
    const float tx = titleText(a, l, lx0 + 28, cy, x1 - 60 - pw - 8, ImGui::GetFontSize() + 1.0f);
    const std::string sum = summaryLine(s, l);
    const float sumFs = fsLabel() + 0.5f;
    // Two columns (a short place): the summary on the title's line, after the name.
    const float sumRoom = x1 - 60 - pw - 16 - (tx + 14);
    const bool sumInline = two && sumRoom > 120;
    if (sumInline) text(dl, ImGui::GetFont(), sumFs, ImVec2(tx + 14, cy - sumFs * 0.5f - 1), P.textDim, fit(ImGui::GetFont(), sumFs, sum.c_str(), sumRoom));
    if (smallButton(a, "##presets", "Presets", ImVec2(x1 - 52 - pw - 8, cy - 11), 22, "Load a preset into this source, or save it as one") || devMenu(3, l.id)) {
      ImGui::OpenPopup("##inspresets");
      popupUnder(ImVec2(x1 - 52 - pw - 8, cy - 11), ImVec2(x1 - 52 - 8, cy + 11));
    }
    if (ImGui::BeginPopup("##inspresets")) {
      presetMenuRows(a, l.id);
      ImGui::EndPopup();
    }
    handleGlyph(l, ImVec2(x1 - 24 - 2 - 24, cy - 12), 24, nullptr);
    menuDots(a, l, ImVec2(x1 - 24, cy - 12), 24, true, 2);
    y += 24 + 6;
    if (!sumInline) {
      text(dl, ImGui::GetFont(), sumFs, ImVec2(lx0, y), P.textDim, fit(ImGui::GetFont(), sumFs, sum.c_str(), x1 - lx0));
      y += 24;
    } else {
      y += 4;
    }
  }
  const float top = y;
  auto caption = [&](float x, float& yy, const char* t) {
    text(dl, ImGui::GetFont(), fsLabel(), ImVec2(x, yy), P.textDim, tr(t));
    yy += fsLabel() + 8;
  };
  // Left: the picture (or the drawn shape with its tools), the shapes.
  const bool drawn = l.kind == LfoKind::Lfo && l.shape == LfoShape::Drawn;
  float ly = y;
  if (drawn) {
    ly += shapeTools(a, l, lx0, lx1, ly) + 10;
    const float eh = two ? std::clamp(H - (ly - o.y) - (16 + fsLabel() + 8 + 26 + 14), 80.0f, 200.0f) : 150.0f;
    shapeEditor(a, l, ImVec2(lx0, ly), ImVec2(lx1, ly + eh));
    ly += eh + 16;
  } else {
    const float wh = two ? std::clamp(H - (ly - o.y) - (16 + fsLabel() + 8 + 26 + 14), 80.0f, 180.0f) : 112.0f;
    wavePanel(a, l, ImVec2(lx0, ly), ImVec2(lx1, ly + wh), 2.0f);
    ly += wh + 16;
  }
  if (l.kind == LfoKind::Lfo) {
    // "Shape", and at its right "Edit this shape" (draws a built-in shape as points to change).
    const float capY = ly;
    caption(lx0, ly, i18n::N_("Shape"));
    if (!drawn) {
      const char* el = tr("Edit this shape");
      const float ew = textW(ImGui::GetFont(), fsLabel(), el) + 12;
      ImGui::SetCursorScreenPos(ImVec2(lx1 - ew, capY - 4));
      if (ImGui::InvisibleButton("##editshape", ImVec2(ew, fsLabel() + 8))) editThisShape(a, l);
      const bool eh = ImGui::IsItemHovered();
      if (eh) ui::Hint("Draw this shape as points you can move, bend and add to");
      text(dl, ImGui::GetFont(), fsLabel(), ImVec2(lx1 - ew + 6, capY), eh ? P.text : P.textDim, el);
    }
    shapeStrip(a, l, lx0, lx1, ly, 26);
    ly += 26 + 16;
  }
  // Right (or below): rate and restart, the knobs, the targets.
  float ry = two ? top : ly;
  if (l.kind == LfoKind::Lfo) {
    caption(rx0, ry, i18n::N_("Rate and restart"));
    rateRow(a, l, rx0, rx1, ry, kRowH);
    ry += kRowH + 18;
  } else {
    caption(rx0, ry, l.kind == LfoKind::Chaos ? i18n::N_("Restart and rate") : l.kind == LfoKind::Envelope ? C_("musical notes", "Notes") : i18n::N_("New value"));
    sourceRows(a, l, ImVec2(rx0, ry), ImVec2(rx1, ry), ry);
    ry += kRowH + 18;
  }
  {
    float dx = 0;
    cardKnobs(a, l, rx0, rx1, ry, 17, &dx);
    for (DevCard& dc : gDevCards)  // (dev: the selected source's depth knob is the inspector's)
      if (dc.id == l.id) dc.depth = ImVec2(dx, ry + 17);
  }
  ry += 34 + 4 + fsLabel() * 2 + 18;
  dl->AddLine(ImVec2(rx0, ry - 0.5f), ImVec2(rx1, ry - 0.5f), theme::withAlpha(P.line, 0.8f));
  ry += 12;
  {
    char cap[48];
    std::snprintf(cap, sizeof cap, "%s  %d", tr("Targets"), static_cast<int>(lfo::linksOf(s, l.id).size()));
    text(dl, ImGui::GetFont(), fsLabel(), ImVec2(rx0, ry), P.textDim, cap);
    ry += fsLabel() + 6;
  }
  if (lfo::linksOf(s, l.id).empty()) {
    const float fs = fsLabel() + 1.0f;
    text(dl, ImGui::GetFont(), fs, ImVec2(rx0, ry + (kTRowH - fs) * 0.5f - 1), P.textDim, tr("Moves nothing yet: drag the handle onto any knob"));
    ry += kTRowH;
  }
  gDevInsp.id = l.id;
  ry += targetRows(a, l, rx0 - 6, rx1 + 6, ry, 64, true, &gDevInsp, true);
  ImGui::SetCursorScreenPos(ImVec2(lx0, std::max(ly - 12, ry) + 2));  // (no scroll for the margin alone)
  ImGui::Dummy(ImVec2(1, 1));
  ImGui::PopID();
  ImGui::EndChild();
}

// The empty board.
void emptyBoard(App& a, ImVec2 o, ImVec2 size) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float cx = std::round(o.x + size.x * 0.5f), top = std::round(o.y + std::max(24.0f, size.y * 0.30f - 60));
  // A soft sine in a rounded well.
  const ImVec2 g0(cx - 44, top), g1(cx + 44, top + 52);
  dl->AddRectFilled(g0, g1, P.field, 10.0f);
  ImVec2 pts[41];
  for (int i = 0; i <= 40; ++i) {
    const float t = static_cast<float>(i) / 40.0f;
    pts[i] = ImVec2(g0.x + 12 + t * (g1.x - g0.x - 24), (g0.y + g1.y) * 0.5f - std::sin(t * kPi * 2) * 12);
  }
  dl->AddPolyline(pts, 41, colour(0), ImDrawFlags_None, 2.0f);
  float y = g1.y + 20;
  const char* t = tr("No LFOs yet");
  text(dl, a.fontBold, ImGui::GetFontSize() + 2, ImVec2(cx - textW(a.fontBold, ImGui::GetFontSize() + 2, t) * 0.5f, y), P.text, t);
  y += ImGui::GetFontSize() + 12;
  const char* l1 = tr("A source moves knobs for you: a steady wave, a drifting chaos, random steps or an envelope on notes.");
  const char* l2 = tr("Make one, then drag its handle onto any knob, or right-click a knob and choose Modulate.");
  const float fs = fsLabel() + 1.5f;
  text(dl, ImGui::GetFont(), fs, ImVec2(cx - textW(ImGui::GetFont(), fs, l1) * 0.5f, y), P.textDim, l1);
  y += fs + 6;
  text(dl, ImGui::GetFont(), fs, ImVec2(cx - textW(ImGui::GetFont(), fs, l2) * 0.5f, y), P.textDim, l2);
  y += fs + 22;
  const float bw = ui::TextButtonWidth("+ New LFO") + ui::TextButtonWidth("+ Chaos") + ui::TextButtonWidth("+ Random") + ui::TextButtonWidth("+ Envelope") + 24;
  ImGui::SetCursorScreenPos(ImVec2(std::round(cx - bw * 0.5f), y));
  if (ui::PrimaryButton("+ New LFO", 0, "A new LFO: a sine at 1/4, locked to the song"))
    if (ObjectId id = lfo::addNew(a.doc); id != kNoId) gSelected = id;
  ImGui::SameLine(0, 8);
  if (ui::TextButton("+ Chaos", false, 0, "A new chaos source: a smooth movement that never repeats"))
    if (ObjectId id = lfo::addNew(a.doc, LfoKind::Chaos); id != kNoId) gSelected = id;
  ImGui::SameLine(0, 8);
  if (ui::TextButton("+ Random", false, 0, "A new random source: holds a random value until the next trigger"))
    if (ObjectId id = lfo::addNew(a.doc, LfoKind::Random); id != kNoId) gSelected = id;
  ImGui::SameLine(0, 8);
  if (ui::TextButton("+ Envelope", false, 0, "A new envelope: rises and falls with each note (attack, decay, sustain, release)"))  // K-476 M2
    if (ObjectId id = lfo::addNew(a.doc, LfoKind::Envelope); id != kNoId) gSelected = id;
}

// The order the board shows: filtered by the toolbar's filter and search, sorted.
std::vector<const SongLfo*> shownLfos(App& a) {
  const Song& s = a.doc.song();
  std::vector<const SongLfo*> v;
  for (const SongLfo& l : s.lfos) {
    const auto links = lfo::linksOf(s, l.id);
    if (gFilter == 1 && !moving(a, l)) continue;
    if (gFilter == 2 && !links.empty()) continue;
    if (gFilter == 3) {  // K-476 M4: made from the selected channel, or moving one of its controls
      bool its = a.selChannel != kNoId && l.home == a.selChannel;
      for (const ModLink* m : links) its = its || (a.selChannel != kNoId && m->owner == a.selChannel);
      if (!its) continue;
    }
    if (gSearch[0]) {
      bool hit = matches(lfo::label(s, l.id), gSearch);
      for (const ModLink* m : links) hit = hit || matches(lfo::targetLabel(s, {m->owner, m->index}), gSearch);
      if (!hit) continue;
    }
    v.push_back(&l);
  }
  if (gSort == 1)
    std::stable_sort(v.begin(), v.end(), [&](const SongLfo* x, const SongLfo* y) { return lfo::label(s, x->id) < lfo::label(s, y->id); });
  else if (gSort == 2)
    std::stable_sort(v.begin(), v.end(), [&](const SongLfo* x, const SongLfo* y) { return lfo::linksOf(s, x->id).size() > lfo::linksOf(s, y->id).size(); });
  return v;
}

bool showOnKnobs(App& a) { return !a.settings.getBool("ui.lfoHideOnKnobs"); }

// The board's toolbar. `narrow`: the compact place (fewer controls, the pop-out button).
void toolbar(App& a, bool narrow, bool studioDocked) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  ui::BeginToolbar("##lfotools", 42);
  // What fits: 0 everything, 1 no Show on knobs (the ... menu has it), 2 the short count, 3 no sort or view (the menu has them).
  const float W = ImGui::GetContentRegionAvail().x;
  const int tier = W >= 1220 ? 0 : W >= 1080 ? 1 : W >= 940 ? 2 : 3;
  static float rightW[5] = {470.0f, 330.0f, 330.0f, 92.0f, 92.0f};  // the right-hand group as drawn last frame
  float& rw = rightW[narrow ? 4 : tier];
  ImGui::AlignTextToFramePadding();
  // (the Tracker's Mod page names it in its own title bar just above: not twice)
  const bool titled = trackerpages::active(a);
  if (!titled) {
    ImGui::PushFont(a.fontBold, 0.0f);
    ImGui::TextUnformatted(tr("Modulation"));  // K-476 M4 (Q7)
    ImGui::PopFont();
    gDevBoardLabel = true;
  }
  char b[96];
  std::snprintf(b, sizeof b, "%s \xC2\xB7 %s",
                i18n::pluralf(kMaxSongLfos, "%d of %d source", "%d of %d sources", static_cast<int>(s.lfos.size()), kMaxSongLfos).c_str(),
                i18n::plural(targetCount(s), "%d target", "%d targets").c_str());
  if (!titled) ImGui::SameLine(0, 10);
  const float leftX = ImGui::GetCursorScreenPos().x;
  const bool full = static_cast<int>(s.lfos.size()) >= kMaxSongLfos;
  // K-476 M9(5) review: while a pick waits in a layout without a status line, its line takes the left group's place.
  const float barArea = narrow ? ImGui::GetContentRegionAvail().x - rw - 6.0f : gLeftW;
  const bool pickBar = gPickLfo != kNoId && layoutui::statusBarHeight() <= 0 && barArea > 40.0f && !gPickName.empty();
  if (pickBar) {
    gPickBarArea = barArea;
    const PickBar pb = pickBarLines(gPickName, gPickKeys, barArea);
    gPickBarLast = pb, gPickBarFrame = ImGui::GetFrameCount();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float fh = ImGui::GetFrameHeight(), lh = ImGui::GetTextLineHeight();
    ImGui::Dummy(ImVec2(barArea, fh));
    const float midY = p0.y + fh * 0.5f, top = midY - lh * static_cast<float>(pb.lines.size()) * 0.5f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (size_t k = 0; k < pb.lines.size(); ++k) dl->AddText(ImVec2(p0.x, top + lh * static_cast<float>(k)), P.text, pb.lines[k].c_str());
  }
  if (!pickBar) {
    {
      // K-476 M4: in the Links list, the rows it shows (the same count as the list).
      const int n = static_cast<int>(s.lfos.size()), t = gMode == 1 ? static_cast<int>(linkRows(a).size()) : targetCount(s);
      gDevHeaderTargets = t;
      if (narrow) std::snprintf(b, sizeof b, "%d", n);
      else  // (counted sentences through i18n::plural, K-535)
        std::snprintf(b, sizeof b, "%s \xC2\xB7 %s", i18n::plural(n, "%d source", "%d sources").c_str(), i18n::plural(t, "%d target", "%d targets").c_str());
      ImGui::AlignTextToFramePadding();
      ImGui::TextColored(theme::vec(P.textDim), "%s", b);
    }
    if (!narrow) {  // K-476 M4 (Q6): the sources or every link
      ImGui::SameLine(0, 14);
      static const char* const kModes[] = {i18n::N_("Sources"), i18n::N_("Links")};
      ui::Segmented("##mode", kModes, 2, &gMode);
      if (ImGui::IsItemHovered()) ui::Hint("Sources: a card for each source. Links: every control something moves, and what moves it");
    }
    ImGui::SameLine(0, 14);
    if (ui::PrimaryButton(narrow ? "+" : "+ New LFO", 0, "A new LFO: a sine at 1/4, locked to the song", !full))
      if (ObjectId id = lfo::addNew(a.doc); id != kNoId) gSelected = id;
    if (!narrow) {  // the other sources and the presets: one menu beside it
      ImGui::SameLine(0, 2);
      const ImVec2 p0 = ImGui::GetCursorScreenPos();
      if (ui::TextButton("##newmore", false, 24, "Chaos, Random, Envelope, or a source from a preset") || devMenu(4)) {
        ImGui::OpenPopup("##newmenu");
        popupUnder(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
      }
      const ImVec2 q0 = ImGui::GetItemRectMin(), q1 = ImGui::GetItemRectMax();
      gLeftW = q1.x - leftX;  // (the left group's width: a pick's line takes its place)
      const ImVec2 cc((q0.x + q1.x) * 0.5f, (q0.y + q1.y) * 0.5f + 1);
      ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(cc.x - 4, cc.y - 2), ImVec2(cc.x + 4, cc.y - 2), ImVec2(cc.x, cc.y + 2.5f), P.textDim);
      (void)p0;
      if (ImGui::BeginPopup("##newmenu")) {
        if (ImGui::MenuItem(tr("New chaos"), nullptr, false, !full))
          if (ObjectId id = lfo::addNew(a.doc, LfoKind::Chaos); id != kNoId) gSelected = id;
        if (ImGui::MenuItem(tr("New random"), nullptr, false, !full))
          if (ObjectId id = lfo::addNew(a.doc, LfoKind::Random); id != kNoId) gSelected = id;
        if (ImGui::MenuItem(tr("New envelope"), nullptr, false, !full))  // K-476 M2
          if (ObjectId id = lfo::addNew(a.doc, LfoKind::Envelope); id != kNoId) gSelected = id;
        if (ImGui::BeginMenu(tr("New source from a preset"), !full)) {
          presetItems(a, [&a](const lfo::Preset& p) { usePreset(a, p, kNoId); }, LfoKind::Lfo, true);
          ImGui::EndMenu();
        }
        ImGui::EndPopup();
      }
    }
  }
  if (!narrow) {
    ImGui::SameLine(0, 16);
    if (gMode == 1) {  // K-476 M4: the Links list's filter
      static const char* const kLinkFilt[] = {i18n::N_("All"), i18n::N_("This channel"), i18n::N_("Installed plugins")};
      ui::Segmented("##linkfilter", kLinkFilt, 3, &gLinkFilter);
      if (ImGui::IsItemHovered()) ui::Hint("Which links show. This channel: the selected channel's controls. Installed plugins: their controls only");
    } else {
      static const char* const kFilt[] = {i18n::N_("All"), i18n::N_("Moving now"), i18n::N_("No targets"), i18n::N_("This channel")};
      ui::Segmented("##filter", kFilt, 4, &gFilter);
      if (ImGui::IsItemHovered()) ui::Hint("Which sources show. This channel: the ones made from the selected channel, or moving one of its controls");
    }
    // The search takes what is left before the right-hand group (none when too little).
    ImGui::SameLine(0, 8);
    const float room = ImGui::GetContentRegionAvail().x - rw - 12;
    if (room >= 100) {
      const float w = std::min(room, 220.0f);
      ImGui::SetNextItemWidth(w);
      // 0.7.8: the hint whole or a shorter one, never cut (the box's text starts after its padding)
      const char* hint = tr("Find a source or target");
      if (ImGui::CalcTextSize(hint).x > w - ImGui::GetStyle().FramePadding.x * 2) hint = tr("Find a source");
      if (ImGui::CalcTextSize(hint).x > w - ImGui::GetStyle().FramePadding.x * 2) hint = tr("Find");
      ImGui::InputTextWithHint("##search", hint, gSearch, sizeof gSearch);
    }
  }
  // The right-hand group, against the right edge (its width as drawn last frame).
  ImGui::SameLine(0, 0);
  {
    const float x0 = ImGui::GetCursorPosX(), av = ImGui::GetContentRegionAvail().x;
    ImGui::SetCursorPosX(av - rw > 6 ? x0 + av - rw : x0 + 6);
  }
  const float groupX = ImGui::GetCursorScreenPos().x;
  static const char* const kSorts[] = {i18n::N_("Board order"), i18n::N_("Name"), i18n::N_("Most targets")};
  static const char* const kViews[] = {i18n::N_("Cards"), i18n::N_("Compact")};
  const bool menuHasSort = narrow || tier >= 3;
  if (!menuHasSort) {
    // K-476 M4: the cards' sort and view do nothing for the Links list: there they are veiled, nothing lit,
    // and they take no clicks (their place kept, so nothing moves).
    const bool off = gMode == 1;
    const ImVec2 v0 = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(off);
    if (ui::BeginCombo("##sort", tr(kSorts[gSort]), 120)) {
      for (int i = 0; i < 3; ++i)
        if (ImGui::Selectable(tr(kSorts[i]), gSort == i)) gSort = i;
      ImGui::EndCombo();
    }
    ImGui::SameLine(0, 6);
    int none = -1;
    ui::Segmented("##view", kViews, 2, off ? &none : &gView);
    ImGui::EndDisabled();
    if (off) {
      const ImVec2 v1 = ImGui::GetItemRectMax();
      ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(v0.x - 1, v0.y - 1), ImVec2(v1.x + 1, v1.y + 1), theme::withAlpha(P.surface800, 0.62f), 4.0f);
      if (ImGui::IsMouseHoveringRect(v0, v1)) ui::Hint("Only for the Sources view");
    }
    ImGui::SameLine(0, 6);
  }
  if (studioDocked) {
    if (ui::TextButton("Pop out", false, 0, "The full board in a window of its own")) gPopOut = true;
    ImGui::SameLine(0, 6);
  } else if (layoutui::active() == layout::Preset::Studio) {
    if (ui::TextButton("Dock", false, 0, "Back beside the mixer")) gDockBack = true;
    ImGui::SameLine(0, 6);
  }
  if (ui::TextButton("...", false, 26, "More") || devMenu(5)) ImGui::OpenPopup("##boardmenu");
  rw = std::ceil(ImGui::GetItemRectMax().x - groupX) + 2;
  if (ImGui::BeginPopup("##boardmenu")) {
    if (ImGui::MenuItem(tr("New chaos"), nullptr, false, !full))
      if (ObjectId id = lfo::addNew(a.doc, LfoKind::Chaos); id != kNoId) gSelected = id;
    if (ImGui::MenuItem(tr("New random"), nullptr, false, !full))
      if (ObjectId id = lfo::addNew(a.doc, LfoKind::Random); id != kNoId) gSelected = id;
    if (ImGui::MenuItem(tr("New envelope"), nullptr, false, !full))  // K-476 M2
      if (ObjectId id = lfo::addNew(a.doc, LfoKind::Envelope); id != kNoId) gSelected = id;
    if (ImGui::BeginMenu(tr("New source from a preset"), !full)) {
      presetItems(a, [&a](const lfo::Preset& p) { usePreset(a, p, kNoId); }, LfoKind::Lfo, true);
      ImGui::EndMenu();
    }
    if (narrow) {  // K-476 M4: Sources / Links (the toolbar's switch when there is room)
      if (ImGui::MenuItem(tr("Sources"), nullptr, gMode == 0)) gMode = 0;
      if (ImGui::MenuItem(tr("Links"), nullptr, gMode == 1)) gMode = 1;
      ImGui::Separator();
    }
    if (ImGui::MenuItem(tr("Edit the selected LFO in a window"), nullptr, false, s.lfo(gSelected) != nullptr)) a.showLfoDetail = true;
    if (ImGui::MenuItem(tr("Show on knobs"), nullptr, showOnKnobs(a))) a.settings.set("ui.lfoHideOnKnobs", showOnKnobs(a));
    if (menuHasSort) {
      ImGui::Separator();
      if (ImGui::BeginMenu(tr("Sort"))) {
        for (int i = 0; i < 3; ++i)
          if (ImGui::MenuItem(tr(kSorts[i]), nullptr, gSort == i)) gSort = i;
        ImGui::EndMenu();
      }
      if (!narrow)
        for (int i = 0; i < 2; ++i)
          if (ImGui::MenuItem(tr(kViews[i]), nullptr, gView == i)) gView = i;
    }
    ImGui::Separator();
    bool any = false;
    for (const SongLfo& l : s.lfos) any = any || lfo::linksOf(s, l.id).empty();
    if (ImGui::MenuItem(tr("Remove the sources with no targets"), nullptr, false, any)) {
      a.doc.beginGroup("remove unused LFOs");
      std::vector<ObjectId> gone;
      for (const SongLfo& l : s.lfos)
        if (lfo::linksOf(s, l.id).empty()) gone.push_back(l.id);
      for (ObjectId id : gone) a.doc.removeLfo(id);
      a.doc.endGroup(false);
    }
    ImGui::EndPopup();
  }
  ui::EndToolbar();
}

void popups(App& a) {
  const ImVec2 at = gPopAt;
  gPopAt = ImVec2(-1, -1);
  const bool openSet = gOpenSettings, openAdd = gOpenAdd;
  if (gOpenSettings) ImGui::OpenPopup("##lfotarget"), gOpenSettings = false;
  if (gOpenAdd) ImGui::OpenPopup("##lfoadd"), gOpenAdd = false;
  // Under the chip; above it when the chip is low on the screen.
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const bool up = at.y > vp->WorkPos.y + vp->WorkSize.y * 0.55f;
  const ImVec2 pos(at.x, up ? at.y - kChipH - 8 : at.y), pivot(0.0f, up ? 1.0f : 0.0f);
  if (openSet && at.x >= 0) ImGui::SetNextWindowPos(pos, ImGuiCond_Always, pivot);
  ImGui::SetNextWindowSizeConstraints(ImVec2(330, 0), ImVec2(420, FLT_MAX));
  if (ImGui::BeginPopup("##lfotarget")) {
    targetSettingsBody(a, gSetLfo, gSetTarget, false);
    ImGui::EndPopup();
  }
  if (openAdd && at.x >= 0) ImGui::SetNextWindowPos(pos, ImGuiCond_Always, pivot);
  if (ImGui::BeginPopup("##lfoadd")) {
    addTargetBody(a, gAddLfo);
    ImGui::EndPopup();
  }
  savePopup(a);
}

// The board's body in [the cursor, avail]: the cards in columns beside the inspector, or compact rows.
// K-476 M4 (Q6): the Links list. Every control something moves, grouped by its owner (a channel, a
// mixer track, the song); one row each: a small ring with the reach of its links, its name, and a
// button per link with the source's colour, name and amount. Click a link to choose it (a board
// source's card is selected too), Delete removes the chosen link (one step), right-click a row for
// the knob's own Modulate menu.
// The Links list's rows: every target the filter keeps, grouped by owner in the order each first appears
// (the toolbar's count is their number).
std::vector<ParamId> linkRows(App& a) {
  const Song& s = a.doc.song();
  std::vector<ParamId> targets;
  for (const ParamId& t : mod::allTargets(a.doc)) {
    if (gLinkFilter == 1 && (a.selChannel == kNoId || t.owner != a.selChannel)) continue;
    if (gLinkFilter == 2 && !lfo::hostedParam(s, t)) continue;
    targets.push_back(t);
  }
  std::vector<ObjectId> owners;
  for (const ParamId& t : targets)
    if (std::find(owners.begin(), owners.end(), t.owner) == owners.end()) owners.push_back(t.owner);
  auto rank = [&](ObjectId o) { return std::find(owners.begin(), owners.end(), o) - owners.begin(); };
  std::stable_sort(targets.begin(), targets.end(), [&](const ParamId& x, const ParamId& y) { return rank(x.owner) < rank(y.owner); });
  return targets;
}

// A link's button: its source's colour as a dot inside the button, left of its name and amount. The
// label is centred, so both sides get the room the dot takes (an edge gap, the dot, a gap to the text).
struct ChipGeo {
  float r, edge, gap, side;  // dot radius, its gap to the button's edge and to the text, each side's margin
};
ChipGeo chipGeo() {
  const float fs = ImGui::GetFontSize();
  ChipGeo g;
  g.r = std::round(fs * 0.26f * 2) * 0.5f;
  g.edge = std::round(ImGui::GetStyle().FramePadding.x * 0.6f);
  g.gap = std::round(fs * 0.36f);
  g.side = g.edge + g.r * 2 + g.gap;
  return g;
}
std::string chipText(const Song& s, const mod::LinkView& lv, ParamId t) { return mod::sourceName(s, lv.src) + "  " + mod::depthText(s, t, lv.depth); }
float linkChipWidth(const Song& s, const mod::LinkView& lv, ParamId t) {
  return std::ceil(ImGui::CalcTextSize(chipText(s, lv, t).c_str()).x + chipGeo().side * 2);
}
// The empty room after a glyph's ink (its advance past its right edge), in the current font.
float trailRoom(unsigned int c) {
  const ImFontGlyph* gl = ImGui::GetFontBaked()->FindGlyph(static_cast<ImWchar>(c));
  return gl ? gl->AdvanceX - gl->X1 : 0.0f;
}
float leadRoom(unsigned int c) {
  const ImFontGlyph* gl = ImGui::GetFontBaked()->FindGlyph(static_cast<ImWchar>(c));
  return gl ? gl->X0 : 0.0f;
}
unsigned int lastChar(const std::string& t) {
  size_t i = t.size();
  while (i > 0 && (static_cast<unsigned char>(t[i - 1]) & 0xC0) == 0x80) --i;
  if (i == 0) return 0;
  unsigned int c = 0;
  ImTextCharFromUtf8(&c, t.c_str() + i - 1, nullptr);
  return c;
}
// The ink gap between a pill's name and its depth: the separator, the name's last glyph's room after its ink and the
// depth's first glyph's room before it.
float nameGap(const std::string& name, const std::string& sep, const std::string& depth) {
  unsigned int first = 0;
  if (!depth.empty()) ImTextCharFromUtf8(&first, depth.c_str(), nullptr);
  return ImGui::CalcTextSize(sep.c_str()).x + trailRoom(lastChar(name)) + leadRoom(first);
}
float gDevNameGap = 0;  // the last pill's name-to-depth ink gap

// True: clicked. `maxW` > 0: at most that wide (a row's only link that does not fit: its text cut, whole in the hint).
bool linkChip(const Song& s, const mod::LinkView& lv, ParamId t, bool chosen, ImVec2* mid, float maxW = 0) {
  const std::string text = chipText(s, lv, t);
  const ChipGeo g = chipGeo();
  float w = linkChipWidth(s, lv, t);
  std::string shown = text;
  if (maxW > 0 && w > maxW) {  // the source's name cut, its depth kept whole
    w = std::floor(maxW);
    const std::string amount = mod::depthText(s, t, lv.depth);
    const float room = std::max(1.0f, w - g.side * 2 - ImGui::CalcTextSize(("  " + amount).c_str()).x);
    const std::string name = theme::fitText(mod::sourceName(s, lv.src).c_str(), room);
    shown = name + "  " + amount;
    gDevNameGap = nameGap(name, "  ", amount);
    // (the pill fits the cut label, so its text starts after the dot as on every other pill)
    w = std::min(w, std::ceil(ImGui::CalcTextSize(shown.c_str()).x + g.side * 2));
  }
  gDevLabelOff = (w - ImGui::CalcTextSize(shown.c_str()).x) * 0.5f;  // where the centred label starts in the pill
  if (shown == text) gDevNameGap = nameGap(mod::sourceName(s, lv.src), "  ", mod::depthText(s, t, lv.depth));
  const bool cut = shown != text;
  const bool hit = ui::TextButton((shown + "##link").c_str(), chosen, w, cut ? text.c_str() : i18n::N_("Click to choose this link (Delete removes it); right-click the row for the knob's Modulate menu"));
  const ImVec2 b0 = ImGui::GetItemRectMin(), b1 = ImGui::GetItemRectMax();
  const ImU32 c = lv.enabled ? modring::colour(lv.colour) : theme::withAlpha(modring::colour(lv.colour), 0.35f);
  ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(b0.x + g.edge + g.r, (b0.y + b1.y) * 0.5f), g.r, c, 16);
  if (mid) *mid = ImVec2((b0.x + b1.x) * 0.5f, (b0.y + b1.y) * 0.5f);
  return hit;
}
void chooseLink(const mod::LinkView& lv) {
  gLinkSel = lv.id;
  if (lv.src.kind == mod::ModKind::Lfo || lv.src.kind == mod::ModKind::Chaos || lv.src.kind == mod::ModKind::Random ||
      lv.src.kind == mod::ModKind::Envelope)
    gSelected = lv.src.owner;
}

void linksBody(App& a) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const float pad = 12;
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.surface900));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
  ImGui::BeginChild("##links", ImGui::GetContentRegionAvail(), ImGuiChildFlags_AlwaysUseWindowPadding);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  gDevLinks.clear();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float W = ImGui::GetContentRegionAvail().x;
  const std::vector<ParamId> targets = linkRows(a);
  if (targets.empty()) {
    ImGui::TextColored(theme::vec(P.textDim), "%s",
                       tr(gLinkFilter == 0 ? "Nothing is modulated yet: drag a source's handle onto any knob" : "No links match this filter"));
  }
  // Owner and control names of every row; the name column is as wide as the widest name (within limits).
  struct Row {
    ParamId t;
    std::string full, owner, name;
  };
  std::vector<Row> rows;
  float widest = 0;
  for (const ParamId& t : targets) {
    Row r;
    r.t = t, r.full = lfo::targetLabel(s, t);
    const size_t cut = r.full.find(" \xC2\xB7 ");  // (the owner: "Insert 1"; the rest names the control: "Filter · Mix")
    r.owner = cut == std::string::npos ? std::string(tr("Song")) : r.full.substr(0, cut);
    r.name = cut == std::string::npos ? r.full : r.full.substr(cut + 4);
    widest = std::max(widest, ImGui::CalcTextSize(r.name.c_str()).x);
    rows.push_back(std::move(r));
  }
  const float ringW = 24, gap = 16;
  const float nameMax = gl::clampSafe(std::ceil(widest), 40.0f, std::min(320.0f, W * 0.4f));  // (the widest name; 40 .. 320 px)
  const float chipX0 = ringW + nameMax + gap;  // the link column, from the row's left edge
  const float fh = ImGui::GetFrameHeight(), rowH = fh + 6;
  ObjectId lastOwner = kNoId;
  bool firstGroup = true;
  mod::LinkView v[mod::kMaxLinksPerParam];
  for (const Row& row : rows) {
    const ParamId t = row.t;
    if (t.owner != lastOwner || firstGroup) {  // the owner's heading (a name: full text colour)
      if (!firstGroup) ImGui::Dummy(ImVec2(0, 6));
      ImGui::PushFont(nullptr, theme::kFontLabel);
      ImGui::TextColored(theme::vec(P.text), "%s", row.owner.c_str());
      ImGui::PopFont();
      lastOwner = t.owner, firstGroup = false;
    }
    const int n = std::min(mod::linksOn(a.doc, t, v, mod::kMaxLinksPerParam), mod::kMaxLinksPerParam);
    ImGui::PushID(static_cast<int>(t.packed() & 0x7fffffff));
    ImGui::PushID(static_cast<int>(t.packed() >> 31));
    const ImVec2 r0 = ImGui::GetCursorScreenPos();
    DevLinkRow dev;
    dev.pid = t, dev.owner = row.owner, dev.name = row.name, dev.y = r0.y + rowH * 0.5f;
    // The row's ground: hover and right-click (its menu); the link buttons sit over it.
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##row", ImVec2(W, rowH));
    const bool rowHov = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem);
    // (while a button of the row is held, e.g. Show the knob: the row stays hovered for its hover target)
    const bool rowPointed = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##linkrow");
    if (rowHov) dl->AddRectFilled(r0, ImVec2(r0.x + W, r0.y + rowH), theme::withAlpha(P.text, 0.05f), 4.0f);
    const float cy = r0.y + rowH * 0.5f;
    {  // a small ring: the reach of its links (the lowest to the highest), in the first link's colour
      float lo = 1, hi = 0;
      for (int i = 0; i < n; ++i) lo = std::min(lo, v[i].lo), hi = std::max(hi, v[i].hi);
      const ImVec2 c(r0.x + 9, cy);
      const float rr = 7, a0 = 0.75f * IM_PI, sweep = 1.5f * IM_PI;
      dl->PathArcTo(c, rr, a0, a0 + sweep, 24);
      dl->PathStroke(theme::withAlpha(P.text, 0.18f), ImDrawFlags_None, 2.0f);
      if (n > 0 && hi > lo) {
        dl->PathArcTo(c, rr, a0 + sweep * lo, a0 + sweep * hi, 24);
        dl->PathStroke(modring::colour(v[0].colour), ImDrawFlags_None, 2.0f);
      }
    }
    {  // the control's name (cut to the column; the whole name in the hint)
      const char* shown = theme::fitText(row.name.c_str(), nameMax);
      const ImVec2 ts = ImGui::CalcTextSize(shown);
      dl->AddText(ImVec2(r0.x + ringW, std::round(cy - ts.y * 0.5f)), P.text, shown);
      dev.nameEnd = r0.x + ringW + ts.x;
      if (rowHov && std::strcmp(shown, row.name.c_str()) != 0) ui::Hint(row.full.c_str());
    }
    // M4c (coordinator 12-18): the pointed row's control lit where nobody can see it (behind a window, scrolled away,
    // not drawn): "Not in view · Show the knob" after the row's links when it fits there (the links never move on
    // hover); on a full row the hint says it, and Show the knob is in the row's menu.
    bool known = false;
    const bool notInView = rowPointed && !modring::targetInView(t, &known) && known;
    const char* notText = tr("Not in view \xC2\xB7");
    const char* showText = tr("Show the knob");
    const float showW = ui::TextButtonWidth(showText);
    const float noteW = notInView ? ImGui::CalcTextSize(notText).x + 6 + showW : 0.0f;
    // A button per link; what does not fit goes behind a "+N" button (and in the row's menu).
    const float right = r0.x + W;
    dev.right = right;
    float x = r0.x + chipX0;
    int shownN = 0;
    mod::LinkId hovLink = 0;  // a link button (or a hidden link in the "+N" list) under the pointer
    for (int i = 0; i < n; ++i) {
      const bool last = i == n - 1;
      const float moreW = last ? 0.0f : ui::TextButtonWidth("+99") + 8;
      const float fullW = linkChipWidth(s, v[i], t);
      if (x + fullW + moreW > right && shownN > 0) break;
      // (the first link always shows: cut to the room left, never past the row's end)
      const float maxW = shownN == 0 && x + fullW + moreW > right ? std::max(chipGeo().side * 2 + 8, right - x - moreW) : 0.0f;
      ImGui::SetCursorScreenPos(ImVec2(x, r0.y + 3));
      ImGui::PushID(i);
      ImVec2 mid;
      if (linkChip(s, v[i], t, gLinkSel == v[i].id, &mid, maxW)) chooseLink(v[i]);
      dev.end = std::max(dev.end, ImGui::GetItemRectMax().x);
      dev.labelOff.push_back(gDevLabelOff);
      dev.nameGap.push_back(gDevNameGap);
      const float bw = ImGui::GetItemRectSize().x;
      if (ImGui::IsItemHovered()) modring::hoverSource(v[i].src), hovLink = v[i].id;
      if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##linkrow");
      if (shownN == 0) dev.chip0 = ImGui::GetItemRectMin().x;
      dev.chips.push_back({v[i].id, mid});
      ImGui::PopID();
      x += bw + 8;
      ++shownN;
    }
    float moreEnd = 0;
    if (shownN < n) {  // the rest: "+N", a list of them (each chosen like a button; removable)
      char more[16];
      std::snprintf(more, sizeof more, "+%d", n - shownN);
      ImGui::SetCursorScreenPos(ImVec2(x, r0.y + 3));
      if (ui::TextButton(more, false, 0, "The links that do not fit on this row")) ImGui::OpenPopup("##morelinks");
      moreEnd = ImGui::GetItemRectMax().x;
      dev.end = std::max(dev.end, moreEnd);
      dev.more = n - shownN;
      dev.moreAt = ImVec2((ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f, cy);
      if (ImGui::BeginPopup("##morelinks")) {
        gDevMore.clear();
        for (int i = shownN; i < n; ++i) {
          ImGui::PushID(1000 + i);
          const std::string text = mod::sourceName(s, v[i].src) + "  " + mod::depthText(s, t, v[i].depth);
          if (ImGui::Selectable(text.c_str(), gLinkSel == v[i].id)) chooseLink(v[i]);
          if (ImGui::IsItemHovered()) hovLink = v[i].id;
          gDevMore.push_back({v[i].id, ImVec2((ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f,
                                              (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f)});
          ImGui::PopID();
        }
        ImGui::EndPopup();
      }
    }
    // M4c: the row under the pointer lights its control wherever it is drawn (the hovered link on top).
    if (rowPointed || hovLink) modring::hoverTarget(t, hovLink);
    const float linksEnd = shownN < n ? moreEnd : x - 8;  // (after "+N", or the last link)
    if (notInView && linksEnd + 16 + noteW > r0.x + W && rowHov) ui::Hint(tr("Not in view: Show the knob is in this row's menu"));
    if (notInView && linksEnd + 16 + noteW <= r0.x + W) {
      const float nx = r0.x + W - noteW;
      dl->AddText(ImVec2(nx, std::round(cy - ImGui::GetFontSize() * 0.5f)), P.textDim, notText);
      ImGui::SetCursorScreenPos(ImVec2(r0.x + W - showW, r0.y + 3));
      if (ui::TextButton(showText, false, 0, "Bring the window with this control to the front")) showKnobFromRow(a, t);
      dev.notInView = true;
      dev.showAt = ImVec2((ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f, cy);
      dev.end = std::max(dev.end, ImGui::GetItemRectMax().x);
    }
    for (int i = shownN; i < n; ++i) dev.hidden.push_back(v[i].id);
    if (ImGui::BeginPopup("##linkrow")) {
      ImGui::TextDisabled("%s", row.full.c_str());
      ImGui::Separator();
      if (ImGui::MenuItem(tr("Show the knob"))) showKnobFromRow(a, t);
      packs::modulation::drawLinkMenu(a, t);
      ImGui::Separator();
      for (int i = 0; i < n; ++i) {  // every link of the row, the ones behind "+N" too
        ImGui::PushID(2000 + i);
        const std::string text = std::string(tr("Remove")) + " " + mod::sourceName(s, v[i].src) + "  " + mod::depthText(s, t, v[i].depth);
        if (ImGui::MenuItem(text.c_str())) {
          mod::remove(a.doc, v[i].id);
          if (gLinkSel == v[i].id) gLinkSel = 0;
        }
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
    ImGui::SetCursorScreenPos(ImVec2(r0.x, r0.y + rowH));
    gDevLinks.push_back(std::move(dev));
    ImGui::PopID();
    ImGui::PopID();
  }
  // Delete: the chosen link, one step.
  if (gLinkSel && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput &&
      (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false))) {
    mod::remove(a.doc, gLinkSel);
    gLinkSel = 0;
  }
  ImGui::Dummy(ImVec2(0, 2));
  ImGui::EndChild();
}

void boardBody(App& a, bool compact) {
  if (gMode == 1) {  // K-476 M4
    linksBody(a);
    return;
  }
  const auto& P = pal();
  ImVec2 avail = ImGui::GetContentRegionAvail();
  const float pad = 12, step = kCompactH + 6;
  // Compact rows: the list is cut to whole rows (nothing half shown at the foot) and the wheel moves
  // a row at a time.
  if (compact) {
    const int rows = static_cast<int>(std::floor((avail.y - pad * 2 + 6) / step));
    if (rows >= 1) avail.y = static_cast<float>(rows) * step - 6 + pad * 2;
  }
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.surface900));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
  ImGui::BeginChild("##rack", avail, ImGuiChildFlags_AlwaysUseWindowPadding,
                    compact ? ImGuiWindowFlags_NoScrollWithMouse : ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  const ImVec2 o = ImGui::GetCursorScreenPos();
  const float W = ImGui::GetContentRegionAvail().x, H = ImGui::GetContentRegionAvail().y;
  const std::vector<const SongLfo*> shown = shownLfos(a);
  gDevCards.clear();
  gDevInsp = DevCard{};
  gDevCompact = compact;
  if (!compact && a.doc.song().lfos.empty()) {
    gDevCols = 0;
    emptyBoard(a, o, ImVec2(W, H));
  } else if (!compact) {
    const bool insp = W >= 900;
    const float inspW = insp ? inspectorWidth(W, H) : 0.0f, gap = 12;
    const float gridW = insp ? W - inspW - gap : W;
    // The cards scroll on their own; the inspector stays.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("##cards", ImVec2(gridW, H), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar();
    const float cwAvail = ImGui::GetContentRegionAvail().x - (ImGui::GetScrollMaxY() > 0 ? ImGui::GetStyle().ScrollbarSize + 4 : 0);
    const int cols = std::clamp(static_cast<int>((cwAvail + gap) / (250 + gap)), 1, 4);
    gDevCols = cols;
    const float cw = std::floor((cwAvail - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols));
    const Song& s = a.doc.song();
    const ImVec2 g = ImGui::GetCursorScreenPos();
    float y = g.y;
    for (size_t r0 = 0; r0 < shown.size(); r0 += static_cast<size_t>(cols)) {
      float h = 0;
      for (size_t i = r0; i < std::min(shown.size(), r0 + static_cast<size_t>(cols)); ++i) h = std::max(h, cardHeightA(s, shown[i]));
      for (size_t i = r0; i < std::min(shown.size(), r0 + static_cast<size_t>(cols)); ++i) {
        const float x = std::round(g.x + static_cast<float>(i - r0) * (cw + gap));
        calmCard(a, *shown[i], ImVec2(x, y), ImVec2(x + cw, y + h));
      }
      y += h + gap;
    }
    if (shown.empty()) {
      ImGui::SetCursorScreenPos(ImVec2(g.x, y));
      ImGui::TextColored(theme::vec(P.textDim), "%s", tr("No source matches."));
      y += ImGui::GetTextLineHeightWithSpacing();
    }
    ImGui::SetCursorScreenPos(ImVec2(g.x, std::max(y - gap, g.y)));
    ImGui::Dummy(ImVec2(cw, 1));
    ImGui::EndChild();
    if (insp) inspector(a, ImVec2(o.x + W - inspW, o.y), ImVec2(o.x + W, o.y + H));
  } else {
    gDevCols = 1;
    float y = o.y;
    // (the rows end at the padding: no part row shows in it)
    const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    ImGui::PushClipRect(ImVec2(wp.x, wp.y + pad), ImVec2(wp.x + ws.x, wp.y + ws.y - pad), true);
    for (const SongLfo* l : shown) {
      drawCompactRow(a, *l, ImVec2(o.x, y), W);
      y += step;
    }
    ImGui::PopClipRect();
    if (shown.empty()) {
      ImGui::SetCursorScreenPos(ImVec2(o.x, y));
      ImGui::TextColored(theme::vec(P.textDim), "%s", a.doc.song().lfos.empty() ? tr("No LFOs yet: + makes one, or right-click any knob.") : tr("No LFO matches."));
      y += ImGui::GetTextLineHeightWithSpacing();
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, std::max(o.y, y - 6)));
    ImGui::Dummy(ImVec2(W, 0));
    // The wheel: a row at a time.
    const float wheel = ImGui::GetIO().MouseWheel;
    if (wheel != 0 && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
      const float rowsNow = std::round(ImGui::GetScrollY() / step) - (wheel > 0 ? 1.0f : -1.0f);
      ImGui::SetScrollY(gl::clampSafe(rowsNow * step, 0.0f, ImGui::GetScrollMaxY()));
    }
  }
  ImGui::EndChild();
}

void trackTouched(App& a) {
  const ParamId t = a.doc.lastTouchedParam();
  if (t.owner == kNoId) return;
  if (!gTouched.empty() && gTouched.front() == t) return;
  gTouched.erase(std::remove(gTouched.begin(), gTouched.end(), t), gTouched.end());
  gTouched.push_front(t);
  while (gTouched.size() > 16) gTouched.pop_back();
}

bool studioDockedNow() {
  if (layoutui::active() != layout::Preset::Studio) return false;
  const ImGuiWindow* w = ImGui::GetCurrentWindowRead();
  return w && w->DockIsActive;
}

}  // namespace

ImU32 colour(int k) { return theme::litRole(theme::role::kLfo[std::clamp(k, 0, kLfoColours - 1)]); }

void select(ObjectId id) { gSelected = id; }
ObjectId selected() { return gSelected; }

void toggleOpen(App& a) {
  if (layoutui::active() == layout::Preset::Tracker) {
    trackerview::showPage(a, "LFO board");
    return;
  }
  if (!a.showLfoBoard) toggle(a);
  else a.focusWindow = "LFO board";
}

void toggle(App& a) {
  if (!a.showLfoBoard) {
    a.showLfoBoard = true;
    a.focusWindow = "LFO board";
    return;
  }
  // Open behind another tab: comes forward; in front: closes.
  const ImGuiWindow* w = ImGui::FindWindowByName(ui::windowTitle("Modulation###LFO board").c_str());
  const bool front = w && w->WasActive && (!w->DockIsActive || !w->DockNode || !w->DockNode->TabBar || w->DockNode->TabBar->VisibleTabId == w->TabId);
  if (front) a.showLfoBoard = false;
  else a.focusWindow = "LFO board";
}

void useWindow(const App& a) {
  struct Own {
    ObjectId selected = kNoId, pick = kNoId, rename = kNoId;
    uint64_t link = 0;
    bool popOut = false, dockBack = false, aside = false;
    int popSize = 0;
    // a pick under way: its controls as drawn, the current one and what was said of it
    std::vector<PickItem> now, prev;
    std::vector<PickNeighbour> nbNow, nbPrev;
    std::vector<PickRing> ringNow, ringPrev;
    PickScroll scroll;
    ImGuiID cur = 0, said = 0;
    ObjectId saidFor = kNoId;
    bool keyed = false, reveal = false;
  };
  static std::map<const App*, Own> all;  // (a window's ids are looked up in its song before use: an old entry does no harm)
  static const App* now = nullptr;
  if (now == &a) return;
  const auto trade = [](Own& o) {
    std::swap(gSelected, o.selected), std::swap(gPickLfo, o.pick), std::swap(gRename, o.rename), std::swap(gLinkSel, o.link);
    std::swap(gPopOut, o.popOut), std::swap(gDockBack, o.dockBack), std::swap(gAside, o.aside), std::swap(gPopSize, o.popSize);
    gPickNow.swap(o.now), gPickPrev.swap(o.prev), gNbNow.swap(o.nbNow), gNbPrev.swap(o.nbPrev), gRingNow.swap(o.ringNow), gRingPrev.swap(o.ringPrev);
    std::swap(gPickScroll, o.scroll), std::swap(gPickCur, o.cur), std::swap(gPickSaid, o.said), std::swap(gPickSaidFor, o.saidFor);
    std::swap(gPickKeyed, o.keyed), std::swap(gPickReveal, o.reveal);
  };
  if (now) trade(all[now]);
  now = &a;
  trade(all[now]);
}

// Pick on screen (once a frame): Esc cancels; K-476 M9(5): Tab / Shift+Tab walk the controls that can take the
// source in reading order, Enter links the current one (one undo step, as a click). The tooltip says what Enter does.
bool picking() { return gPickLfo != kNoId; }

namespace {
float gapRectRect(ImVec2 a0, ImVec2 a1, ImVec2 b0, ImVec2 b1) {
  const float dx = std::max({0.0f, b0.x - a1.x, a0.x - b1.x}), dy = std::max({0.0f, b0.y - a1.y, a0.y - b1.y});
  if (dx <= 0 && dy <= 0) return -1.0f;  // they overlap
  return std::sqrt(dx * dx + dy * dy);
}
float gapDiscRect(ImVec2 c, float R, ImVec2 mn, ImVec2 mx) {
  const float dx = std::max({0.0f, mn.x - c.x, c.x - mx.x}), dy = std::max({0.0f, mn.y - c.y, c.y - mx.y});
  return std::sqrt(dx * dx + dy * dy) - R;
}
bool holds(ImVec2 mn, ImVec2 mx, ImVec2 p) { return p.x >= mn.x && p.x <= mx.x && p.y >= mn.y && p.y <= mx.y; }
// The gap between a ring's outer edge and a rectangle (negative: they meet).
float ringRectGap(const PickRing& g, ImVec2 mn, ImVec2 mx) { return g.round ? gapDiscRect(g.c, g.rOut, mn, mx) : gapRectRect(g.mn, g.mx, mn, mx); }
float ringRingGap(const PickRing& a, const PickRing& b) {
  if (a.round && b.round) return std::sqrt((a.c.x - b.c.x) * (a.c.x - b.c.x) + (a.c.y - b.c.y) * (a.c.y - b.c.y)) - a.rOut - b.rOut;
  if (a.round) return gapDiscRect(a.c, a.rOut, b.mn, b.mx);
  if (b.round) return gapDiscRect(b.c, b.rOut, a.mn, a.mx);
  return gapRectRect(a.mn, a.mx, b.mn, b.mx);
}
}  // namespace

// "lfo pickcheck": every pick ring of the last frame keeps 2 design px from every other ring and from every item of its
// window that is not its own control (an item holding the ring's centre: the control, its row, its window). Only what
// shows counts: a control scrolled out of its pane lies under the next pane, where nobody sees its ring, and one its pane
// cuts through has its ring cut there too, so it cannot meet what lies past that edge (a control that shows whole is
// held to the 2 px at the edge as well). `plant`: the same with the cut rings let out of their pane, over what is beside
// it, so a test can see that such a ring is still found.
void pickCheck(int frame, bool plant) {
  const float s = ImGui::GetFontSize() / theme::kFontBody, need = 2.0f * s - 1e-3f;
  int rings = 0, hidden = 0, bad = 0, onArc = 0, cut = 0;
  float least = 21.0f;  // the lowest contrast of a ring against a panel (0: one that lets what is under it show)
  auto light = [](ImU32 c) {
    auto ch = [c](int shift) {
      const float v = static_cast<float>((c >> shift) & 255u) / 255.0f;
      return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
    };
    return 0.2126f * ch(IM_COL32_R_SHIFT) + 0.7152f * ch(IM_COL32_G_SHIFT) + 0.0722f * ch(IM_COL32_B_SHIFT);
  };
  auto ratio = [&](ImU32 x, ImU32 y) {
    const float a = light(x), b = light(y);
    return (std::max(a, b) + 0.05f) / (std::min(a, b) + 0.05f);
  };
  std::vector<std::string> ex;
  auto note = [&](const char* what, const PickRing& g, ImVec2 o, float gap) {
    ++bad;
    if (ex.size() < 12) {
      char b[200];
      std::snprintf(b, sizeof b, "ring at %.0f,%.0f %s at %.0f,%.0f (gap %.1f)", static_cast<double>(g.c.x), static_cast<double>(g.c.y), what,
                    static_cast<double>(o.x), static_cast<double>(o.y), static_cast<double>(gap));
      ex.push_back(b);
    }
  };
  for (size_t i = 0; i < gRingPrev.size(); ++i) {
    PickRing g = gRingPrev[i];
    const ImRect face = g.face();
    const bool cutL = face.Min.x < g.clip.Min.x, cutR = face.Max.x > g.clip.Max.x, cutT = face.Min.y < g.clip.Min.y, cutB = face.Max.y > g.clip.Max.y;
    if (!g.shows()) {
      ++hidden;
      continue;
    }
    ++rings;
    if (cutL || cutR || cutT || cutB) {
      ++cut;
      if (plant) g.clip.Expand(g.reach());
    }
    // its own links' rings lie outside the face: the pick ring stays inside it there
    if (g.linked && g.round && g.rOut > g.rFace + 1e-3f) note("reaches its own link rings", g, g.c, g.rFace - g.rOut);
    // on the face: clear of the value arc and the link arcs that ride on its rim
    if (const float in = std::min(3.0f * s, g.rFace * 0.3f); g.round && g.rOut < g.rFace + 1e-3f && g.rOut > g.rFace - in + 1e-3f) ++onArc;
    const theme::Palette& P = theme::pal();
    for (ImU32 bg : {P.surface900, P.surface800, P.surface700}) least = std::min(least, (g.col >> IM_COL32_A_SHIFT) < 255 ? 0.0f : ratio(g.col, bg));
    for (size_t j = i + 1; j < gRingPrev.size(); ++j) {
      const PickRing& h = gRingPrev[j];
      if (h.root != g.root || !h.shows()) continue;
      const float gap = ringRingGap(g, h);
      if (gap < need) note("meets the ring", g, h.c, gap);
    }
    for (const PickNeighbour& n : gNbPrev) {
      if (n.root != g.root || n.id == g.id || holds(n.mn, n.mx, g.c)) continue;
      ImRect vis(n.mn, n.mx);
      vis.ClipWith(n.clip);
      const ImRect& pane = gRingPrev[i].clip;
      if (!plant && ((cutL && vis.Max.x <= pane.Min.x) || (cutR && vis.Min.x >= pane.Max.x) || (cutT && vis.Max.y <= pane.Min.y) || (cutB && vis.Min.y >= pane.Max.y)))
        continue;  // past the edge that cuts this control and its ring
      ImRect ringArea = g.clip;  // the ring shows inside its pane only: an item further than `need` from the pane is clear
      ringArea.Expand(need);
      vis.ClipWith(ringArea);
      if (vis.Min.x >= vis.Max.x || vis.Min.y >= vis.Max.y) continue;
      const float gap = ringRectGap(g, vis.Min, vis.Max);
      if (gap < need) note("meets the item", g, ImVec2((n.mn.x + n.mx.x) * 0.5f, (n.mn.y + n.mx.y) * 0.5f), gap);
    }
  }
  std::printf("[lfo] pickcheck frame %d: rings %d neighbours %zu violations %d hidden %d arc %d contrast %.2f cut %d\n", frame, rings, gNbPrev.size(), bad, hidden, onArc,
              static_cast<double>(least), cut);
  for (const std::string& e : ex) std::printf("[lfo]   %s\n", e.c_str());
  std::fflush(stdout);
}

// The pick's end on a control (Enter, or a click): the link, and what came of it for the screen reader (a refusal shows
// its reason, which is said too).
static void pickLink(App& a, ParamId pid) {
  const ObjectId lid = gPickLfo;
  gPickLfo = kNoId;
  const ModLink* had = findLfoLink(a.doc.song(), lid, pid.owner, pid.index);
  if (had && had->enabled) {  // nothing to do, no undo step
    gSelected = lid;
    a11y::announcer().push(tr("Already linked"), a.now, false, 0.0);
    return;
  }
  if (!lfo::link(a.doc, lid, pid)) {
    a.notify(a.doc.lastLinkRefusal().empty() ? tr("This control cannot take an LFO") : a.doc.lastLinkRefusal(), true);
    return;
  }
  gSelected = lid;
  // %1 the source, %2 the control
  std::string said = tr("Linked: %1 to %2");
  const std::string part[2] = {lfo::number(a.doc.song(), lid), lfo::targetLabel(a.doc.song(), pid)};
  std::string out;
  for (size_t i = 0; i < said.size(); ++i) {
    if (said[i] == '%' && i + 1 < said.size() && (said[i + 1] == '1' || said[i + 1] == '2')) out += part[said[++i] - '1'];
    else out += said[i];
  }
  a11y::announcer().push(out, a.now, false, 0.0);
}

static void pickKeys(App& a) {
  gPickPrev.swap(gPickNow);
  gPickNow.clear();
  gNbPrev.swap(gNbNow);
  gNbNow.clear();
  gRingPrev.swap(gRingNow);
  gRingNow.clear();
  const Song& s = a.doc.song();
  const bool typing = ImGui::GetIO().WantTextInput;  // a text field in use keeps its Tab, Enter and Esc
  if (gPickLfo != kNoId && (!s.lfo(gPickLfo) || (!typing && ImGui::IsKeyPressed(ImGuiKey_Escape)))) {
    gPickLfo = kNoId;
    a11y::announcer().push(tr("Cancelled. Nothing linked."), a.now, false, 0.0);
  }
  if (gPickLfo == kNoId) {
    gPickCur = 0, gPickSaid = 0, gPickSaidFor = kNoId, gPickKeyed = false, gPickPrev.clear(), gNbPrev.clear(), gRingPrev.clear(), gPickScroll = PickScroll{}, gPickScrollX = PickScrollX{};
    imhook::setModItemHook(nullptr);
    return;
  }
  imhook::setModItemHook(&onPickItem);
  keys::holdEscape();  // (Esc is the pick's: the Tracker's page does not close on it too)
  if (!typing)
    for (ImGuiKey k : {ImGuiKey_Tab, ImGuiKey_Enter, ImGuiKey_KeypadEnter}) ImGui::SetKeyOwner(k, kPickOwner);
  std::vector<a11y::FocusItem> items;
  for (const PickItem& p : gPickPrev) items.push_back(p.f);
  const PickItem* cur = nullptr;
  int on = 0;  // a scroll that found no stop: Tab goes on that way
  if (gPickScroll.win && !gPickPrev.empty()) {  // a scroll asked for: land on the stop it brought into view
    const std::vector<size_t> order = a11y::targetOrder(items);
    ImGuiID land = 0;
    for (size_t k : order) {
      const PickItem& p = gPickPrev[k];
      if (p.scroller != gPickScroll.win) continue;
      if (gPickScroll.dir > 0 && (gPickScroll.ends || p.contentY > gPickScroll.contentY + 0.5f)) {
        land = p.f.id;
        break;
      }
      if (gPickScroll.dir < 0 && (gPickScroll.ends || p.contentY < gPickScroll.contentY - 0.5f)) land = p.f.id;  // (the last one above)
    }
    ImGuiWindow* w = ImGui::FindWindowByID(gPickScroll.win);
    if (land && (!gPickScroll.ends || gPickScroll.frames <= 3)) gPickCur = land, gPickScroll = PickScroll{}, gPickReveal = true;
    else if (--gPickScroll.frames <= 0) {  // nothing there (empty strips): on by half the pane, and past its end to the next stop
      const float to = w ? clampSafe(w->Scroll.y + static_cast<float>(gPickScroll.dir) * w->InnerClipRect.GetHeight() * 0.5f, 0.0f, w->ScrollMax.y) : 0.0f;
      if (w && !gPickScroll.ends && std::fabs(to - w->Scroll.y) > 0.5f) ImGui::SetScrollY(w, to), gPickScroll.frames = 4;
      else on = gPickScroll.ends ? 0 : gPickScroll.dir, gPickScroll = PickScroll{};
    }
  }
  if (gPickScrollX.win && !gPickPrev.empty()) {  // the same sideways
    const PickScrollX& q = gPickScrollX;
    const PickItem* land = nullptr;
    for (const PickItem& p : gPickPrev) {
      if (p.scrollerX != q.win || p.f.y0 > q.y1 || (p.f.y0 + p.f.y1) * 0.5f < q.y0) continue;
      if (!q.ends && (q.dir > 0 ? p.contentX <= q.contentX + 0.5f : p.contentX >= q.contentX - 0.5f)) continue;
      if (!land || (q.dir > 0 ? p.contentX < land->contentX : p.contentX > land->contentX)) land = &p;
    }
    ImGuiWindow* w = ImGui::FindWindowByID(q.win);
    const bool there = w && (!q.ends || (q.dir > 0 ? w->Scroll.x < 0.5f : w->Scroll.x > w->ScrollMax.x - 0.5f));  // (a scroll shows a frame later)
    if (land && there && (!q.ends || q.frames <= 3)) gPickCur = land->f.id, gPickScrollX = PickScrollX{}, gPickReveal = true;
    else if (--gPickScrollX.frames <= 0) {
      const float to = w ? clampSafe(w->Scroll.x + static_cast<float>(q.dir) * w->InnerClipRect.GetWidth() * 0.5f, 0.0f, w->ScrollMax.x) : 0.0f;
      if (w && !q.ends && std::fabs(to - w->Scroll.x) > 0.5f) ImGui::SetScrollX(w, to), gPickScrollX.frames = 4;
      else on = q.ends ? 0 : q.dir, gPickScrollX = PickScrollX{};
    }
  }
  if (on && std::none_of(gPickPrev.begin(), gPickPrev.end(), [](const PickItem& p) { return p.f.id == gPickCur; }) && gPickFrom.f.id == gPickCur) {
    PickItem from = gPickFrom;  // out of view now: where it would be
    if (const ImGuiWindow* w = from.scrollerX ? ImGui::FindWindowByID(from.scrollerX) : nullptr) {
      const float d = from.contentX - w->Scroll.x - from.f.x0;
      from.f.x0 += d, from.f.x1 += d;
    }
    if (const ImGuiWindow* w = from.scroller ? ImGui::FindWindowByID(from.scroller) : nullptr) {
      const float d = from.contentY - w->Scroll.y - from.f.y0;
      from.f.y0 += d, from.f.y1 += d;
    }
    gPickPrev.push_back(from);
    items.push_back(from.f);
  }
  const bool tab = !typing && ImGui::IsKeyPressed(ImGuiKey_Tab, ImGuiInputFlags_Repeat, kPickOwner);
  if ((tab || on) && !items.empty()) {
    const int dir = tab ? (ImGui::GetIO().KeyShift ? -1 : +1) : on;
    gPickKeyed = true;
    // The current stop the last (first) of its pane that scrolls on that way: the pane moves one row instead.
    const PickItem* here = nullptr;
    for (const PickItem& p : gPickPrev)
      if (p.f.id == gPickCur) here = &p;
    if (here) gPickFrom = *here;
    ImGuiWindow* sw = here && here->scroller ? ImGui::FindWindowByID(here->scroller) : nullptr;
    bool scrolled = false;
    if (sw) {
      bool edge = true;
      float step = 0;  // one row: the nearest other row of stops in the pane
      for (const PickItem& p : gPickPrev) {
        if (p.scroller != here->scroller || p.f.id == here->f.id) continue;
        const float d = p.contentY - here->contentY;
        if (dir > 0 ? d > 0.5f : d < -0.5f) edge = false;
        if (std::fabs(d) > 0.5f && (step == 0 || std::fabs(d) < step)) step = std::fabs(d);
        if (std::fabs(d) <= 0.5f && (dir > 0 ? p.f.x0 > here->f.x0 : p.f.x0 < here->f.x0)) edge = false;  // (more on its row)
      }
      if (step == 0) step = here->f.y1 - here->f.y0 + ImGui::GetStyle().ItemSpacing.y;
      const bool room = dir > 0 ? sw->Scroll.y < sw->ScrollMax.y - 0.5f : sw->Scroll.y > 0.5f;
      if (edge && room) {
        ImGui::SetScrollY(sw, clampSafe(sw->Scroll.y + static_cast<float>(dir) * step, 0.0f, sw->ScrollMax.y));
        gPickScroll = PickScroll{here->scroller, here->contentY, dir, 4};
        scrolled = true;
      }
    }
    const std::vector<size_t> order = a11y::targetOrder(items);
    const ImGuiID nextId = a11y::nextInOrder(items, order, gPickCur, dir);
    const PickItem* next = nullptr;
    for (const PickItem& p : gPickPrev)
      if (p.f.id == nextId) next = &p;
    auto sameRow = [](const PickItem& x, const PickItem& y) {  // (as a11y::focusOrder tells rows: by an item's top against the other's middle)
      return x.f.y0 <= (y.f.y0 + y.f.y1) * 0.5f && y.f.y0 <= (x.f.y0 + x.f.y1) * 0.5f;
    };
    // Sideways: the row goes on past the pane's edge (the next stop is not on it): the pane moves on by a strip. A new row
    // of such a pane starts at the pane's own start (backwards: its end), not at the strip that happens to show first.
    if (ImGuiWindow* hw = here && here->scrollerX ? ImGui::FindWindowByID(here->scrollerX) : nullptr;
        hw && !(next && next->scrollerX == here->scrollerX && sameRow(*here, *next) && (dir > 0 ? next->contentX > here->contentX : next->contentX < here->contentX))) {
      const bool room = dir > 0 ? hw->Scroll.x < hw->ScrollMax.x - 0.5f : hw->Scroll.x > 0.5f;
      if (room) {
        float step = 0;  // the nearest other stop of the row; a strip alone in the pane: half the pane
        for (const PickItem& p : gPickPrev)
          if (const float d = std::fabs(p.contentX - here->contentX); p.scrollerX == here->scrollerX && sameRow(*here, p) && d > 0.5f && (step == 0 || d < step)) step = d;
        if (step == 0) step = hw->InnerClipRect.GetWidth() * 0.5f;
        ImGui::SetScrollX(hw, clampSafe(hw->Scroll.x + static_cast<float>(dir) * step, 0.0f, hw->ScrollMax.x));
        gPickScrollX = PickScrollX{here->scrollerX, here->contentX, here->f.y0, (here->f.y0 + here->f.y1) * 0.5f, dir, 4, false};
        scrolled = true;
      }
    }
    if (!scrolled && here && next && next->scrollerX && !(here->scrollerX == next->scrollerX && sameRow(*here, *next)))
      if (ImGuiWindow* nw = ImGui::FindWindowByID(next->scrollerX); nw && (dir > 0 ? nw->Scroll.x > 0.5f : nw->Scroll.x < nw->ScrollMax.x - 0.5f)) {
        ImGui::SetScrollX(nw, dir > 0 ? 0.0f : nw->ScrollMax.x);
        gPickScrollX = PickScrollX{next->scrollerX, 0, next->f.y0, (next->f.y0 + next->f.y1) * 0.5f, dir, 6, true};
        scrolled = true;
      }
    // The same up and down: a pane entered, or gone round, starts at its own start. (The very first Tab: what is in view.)
    if (!scrolled && here && next && next->scroller && !(here->scroller == next->scroller && (dir > 0 ? next->contentY > here->contentY - 0.5f : next->contentY < here->contentY + 0.5f)))
      if (ImGuiWindow* nw = ImGui::FindWindowByID(next->scroller); nw && (dir > 0 ? nw->Scroll.y > 0.5f : nw->Scroll.y < nw->ScrollMax.y - 0.5f)) {
        ImGui::SetScrollY(nw, dir > 0 ? 0.0f : nw->ScrollMax.y);
        gPickScroll = PickScroll{next->scroller, 0, dir, 5, true};
        scrolled = true;
      }
    if (!scrolled) gPickCur = nextId, gPickReveal = true;
  }
  if (gPickReveal && !gPickScroll.win && !gPickScrollX.win) {  // the focus on a stop its pane shows only in part: the pane shows it whole,
    // and clear of the edges it fades into (EdgeFade.h), as far as the pane is large enough
    auto clear = [](float reach, float pane, float item) { return reach <= 0 ? 0.0f : clampSafe(reach + 2.0f, 0.0f, std::max(0.0f, (pane - item) * 0.5f)); };
    gPickReveal = false;
    for (const PickItem& p : gPickPrev) {
      if (p.f.id != gPickCur) continue;
      if (ImGuiWindow* w = p.scrollerX ? ImGui::FindWindowByID(p.scrollerX) : nullptr) {
        const float lo = w->InnerClipRect.Min.x, hi = w->InnerClipRect.Max.x;
        const float m = clear(edgefade::horizontalReach(w), hi - lo, p.f.x1 - p.f.x0);
        float to = w->Scroll.x;
        if (p.f.x1 + m > hi) to += p.f.x1 - hi + std::max(m, 2.0f);
        else if (p.f.x0 - m < lo) to -= lo - p.f.x0 + std::max(m, 2.0f);
        if (to != w->Scroll.x) ImGui::SetScrollX(w, clampSafe(to, 0.0f, w->ScrollMax.x));
      }
      if (ImGuiWindow* w = p.scroller ? ImGui::FindWindowByID(p.scroller) : nullptr) {
        const float lo = w->InnerClipRect.Min.y, hi = w->InnerClipRect.Max.y;
        const float m = clear(edgefade::verticalReach(w), hi - lo, p.f.y1 - p.f.y0);
        float to = w->Scroll.y;
        if (p.f.y1 + m > hi) to += p.f.y1 - hi + std::max(m, 2.0f);
        else if (p.f.y0 - m < lo) to -= lo - p.f.y0 + std::max(m, 2.0f);
        if (to != w->Scroll.y) ImGui::SetScrollY(w, clampSafe(to, 0.0f, w->ScrollMax.y));
      }
    }
  }
  for (const PickItem& p : gPickPrev)
    if (p.f.id == gPickCur) cur = &p;
  const std::string src = lfo::number(s, gPickLfo);
  if (cur && !typing && (ImGui::IsKeyPressed(ImGuiKey_Enter, ImGuiInputFlags_None, kPickOwner) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, ImGuiInputFlags_None, kPickOwner))) {
    const ParamId pid = cur->pid;
    gPickCur = 0;
    pickLink(a, pid);
    return;
  }
  if (cur) gPickName = src + " \xE2\x86\x92 " + lfo::targetLabel(s, cur->pid), gPickKeys = tr("Enter links it, Tab goes to the next, Esc cancels");
  else gPickName = std::string(tr("Click a knob for")) + " " + src, gPickKeys = tr("or press Tab to choose one with the keys");
  gPickLine = gPickName + "  \xC2\xB7  " + gPickKeys;
  // K-475 A9: the pick's start and each control the keys reach are said; what the keys do, once.
  if (gPickSaidFor != gPickLfo) {
    gPickSaidFor = gPickLfo, gPickSaid = 0;
    a11y::announcer().push(gPickLine, a.now, false, 0.0);
  }
  if (cur && gPickKeyed && cur->f.id != gPickSaid) {
    a11y::announcer().push(gPickSaid ? gPickName : gPickLine, a.now, false, 0.0);
    gPickSaid = cur->f.id;
  }
  if (layoutui::statusBarHeight() <= 0 && ImGui::GetFrameCount() - gPickBarFrame <= 1) return;  // the board toolbar shows it
  if (cur && gPickKeyed && layoutui::statusBarHeight() > 0) {  // keys: the line goes to the status bar (a tooltip by the
                                                                  // control would cover its neighbours); no status line: at the pointer
    a.setHint(gPickLine);
    return;
  }
  ImGui::BeginTooltip();
  ImGui::TextUnformatted(gPickLine.c_str());
  ImGui::EndTooltip();
}

void drawBoard(App& a) {
  trackTouched(a);
  pickKeys(a);
  if (!a.showLfoBoard) return;
  const Song& s = a.doc.song();
  if (!s.lfo(gSelected)) gSelected = s.lfos.empty() ? kNoId : s.lfos.front().id;
  const std::string title = ui::windowTitle("Modulation###LFO board");
  const bool studio = layoutui::active() == layout::Preset::Studio;
  int flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse;
  if (studio) {
    const ImGuiWindow* self = ImGui::FindWindowByName(title.c_str());
    if (gPopOut || gPopSize > 0) {
      const ImGuiViewport* vp = ImGui::GetMainViewport();
      ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
      ImGui::SetNextWindowSize(ImVec2(std::min(1360.0f, vp->WorkSize.x - 80), std::min(860.0f, vp->WorkSize.y - 80)), ImGuiCond_Always);
      ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
      if (gPopOut) ImGui::SetNextWindowFocus(), gPopSize = 3;  // over the floating windows (the channel rack)
      --gPopSize;
      gPopOut = false;
    } else if (!self || !self->WasActive || gDockBack) {
      // Opening: a tab beside the Mixer (where the mixer is docked).
      const ImGuiWindow* mix = ImGui::FindWindowByName(ui::windowTitle("Mixer").c_str());
      if (mix && mix->DockId && (gDockBack || !self || !self->WasActive)) ImGui::SetNextWindowDockID(mix->DockId, ImGuiCond_Always);
      else if (!self) ImGui::SetNextWindowSize(ImVec2(1200, 760), ImGuiCond_FirstUseEver);
      gDockBack = false;
    }
  } else {
    flags = layoutui::dockFlags(title.c_str(), flags);
    // clips-audit: never taller or wider than the work area under the layout's bars (760 px reached over Clips'
    // control bar and under its status line at 1280x800)
    const ImVec2 area = ui::DialogArea();
    ImGui::SetNextWindowSize(ImVec2(std::min(1200.0f, area.x), std::min(760.0f, area.y)), ImGuiCond_FirstUseEver);
  }
  if (gAside) {  // M4c: Show the knob under this floating board: below, above, right or left of it, the first that fits
    gAside = false;
    const ImGuiWindow* self = ImGui::FindWindowByName(title.c_str());
    if (self && !self->DockIsActive) {
      const ImGuiViewport* vp = self->Viewport ? self->Viewport : ImGui::GetMainViewport();
      const ImVec2 lo = vp->WorkPos, hi(vp->WorkPos.x + vp->WorkSize.x, vp->WorkPos.y + vp->WorkSize.y), sz = self->Size;
      const float gap = gAsideR + 8;
      const ImVec2 cand[] = {{self->Pos.x, gAsideC.y + gap}, {self->Pos.x, gAsideC.y - gap - sz.y},
                             {gAsideC.x + gap, self->Pos.y}, {gAsideC.x - gap - sz.x, self->Pos.y}};
      for (ImVec2 p : cand) {
        p.x = gl::clampSafe(p.x, lo.x, std::max(lo.x, hi.x - sz.x));
        p.y = gl::clampSafe(p.y, lo.y, std::max(lo.y, hi.y - sz.y));
        const bool clear = gAsideC.x + gAsideR < p.x || gAsideC.x - gAsideR > p.x + sz.x || gAsideC.y + gAsideR < p.y ||
                           gAsideC.y - gAsideR > p.y + sz.y;
        if (clear) {
          ImGui::SetNextWindowPos(p, ImGuiCond_Always);
          break;
        }
      }
    }
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  const bool vis = ImGui::Begin(title.c_str(), &a.showLfoBoard, flags);
  ImGui::PopStyleVar();
  if (vis) {
    const ImGuiWindow* win = ImGui::GetCurrentWindowRead();
    gDevWin0 = win->Pos, gDevWin1 = ImVec2(win->Pos.x + win->Size.x, win->Pos.y + win->Size.y);
    const float W = ImGui::GetContentRegionAvail().x;
    const bool docked = studioDockedNow();
    const bool narrow = W < 560;
    // A narrow column (Studio's mixer) or a short band: the compact list.
    const bool compact = narrow || ImGui::GetContentRegionAvail().y < 300 || gView == 1;
    gDevPageTitle.clear();
    gDevBoardLabel = false;
    if (trackerpages::active(a)) {  // the Tracker's Mod page: the pages' title bar, its Exit back to the pattern
      gDevPageTitle = tr("Modulation");  // (K-476 M4, user Q7: the board's name everywhere)
      trackerpages::pageTitle(a, gDevPageTitle.c_str(), "");  // (the board's own row counts the LFOs)
    }
    toolbar(a, narrow, docked);
    boardBody(a, compact);
    popups(a);
  }
  ImGui::End();
}

void drawDetail(App& a) {
  if (!a.showLfoDetail) return;
  const Song& s = a.doc.song();
  const std::string title = ui::windowTitle("LFO detail");
  int flags = ImGuiWindowFlags_NoCollapse;
  flags = layoutui::dockFlags(title.c_str(), flags);
  ImGui::SetNextWindowSize(ImVec2(760, 420), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin(title.c_str(), &a.showLfoDetail, flags)) {
    ImGui::End();
    return;
  }
  const SongLfo* L = s.lfo(gSelected);
  if (!L && !s.lfos.empty()) gSelected = s.lfos.front().id, L = &s.lfos.front();
  if (!L) {
    ImGui::TextDisabled("%s", tr("No LFOs yet."));
    if (ui::PrimaryButton("+ New LFO"))
      if (ObjectId id = lfo::addNew(a.doc); id != kNoId) gSelected = id;
    ImGui::End();
    return;
  }
  // The LFOs as page tabs (K-633): one joined row (a further one below when they do not fit), each with its colour as a
  // small key before the number.
  {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float h = 24, in = 2, fs = fsLabel() + 1;
    const ImVec2 c0 = ImGui::GetCursorScreenPos();
    const float xMax = c0.x + ImGui::GetContentRegionAvail().x;
    float y = c0.y;
    for (size_t i = 0; i < s.lfos.size();) {
      size_t e = i;  // [i, e): the tabs of this row
      std::vector<float> ws;
      float right = c0.x + in;
      for (; e < s.lfos.size(); ++e) {
        const float w = std::ceil(textW(ImGui::GetFont(), fs, lfo::number(s, s.lfos[e].id).c_str())) + 29;
        if (e > i && right + w + in > xMax) break;
        ws.push_back(w), right += w;
      }
      if (i) y += h + 4;
      ui::face::track(dl, ImVec2(c0.x, y), ImVec2(right + in, y + h), 4.0f);
      float x = c0.x + in;
      for (size_t k = i; k < e; ++k) {
        const SongLfo& o = s.lfos[k];
        const float w = ws[k - i];
        ImGui::PushID(static_cast<int>(o.id));
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        if (ImGui::InvisibleButton("##tab", ImVec2(w, h))) gSelected = o.id;
        const bool on = o.id == L->id, hov = ImGui::IsItemHovered();
        if (hov) ui::Hint(lfo::label(s, o.id).c_str());
        const ImVec2 t0(x, y + in), t1(x + w, y + h - in);
        const theme::FaceLook look = ui::face::segment(dl, t0, t1, 3.0f, on, hov, ImGui::IsItemActive(), false, colour(o.colour), "lfo::tab");
        togglelog::noteBox("lfo::tab", lfo::number(s, o.id).c_str(), t0, t1);
        const float ky = std::round(y + (h - 7) * 0.5f);
        dl->AddRectFilled(ImVec2(x + 8, ky), ImVec2(x + 15, ky + 7), colour(o.colour), 2.0f);
        text(dl, ImGui::GetFont(), fs, ImVec2(x + 20, y + (h - fs) * 0.5f), look.text, lfo::number(s, o.id).c_str());
        ImGui::PopID();
        x += w;
      }
      i = e;
    }
    ImGui::SetCursorScreenPos(ImVec2(c0.x, y + h + 8));
  }
  // The rest: the inspector, the same as on the board.
  const ImVec2 o = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
  if (av.x > 40 && av.y > 40) inspector(a, o, ImVec2(o.x + av.x, o.y + av.y));
  popups(a);
  ImGui::End();
}

// ---- knobs ----------------------------------------------------------------
bool canModulate(App& a, ParamId pid) { return lfo::canTarget(a.doc.song(), pid); }

const char* sourceMenuName(LfoKind kind) {
  return kind == LfoKind::Chaos ? i18n::N_("Chaos") : kind == LfoKind::Random ? i18n::N_("Random")
         : kind == LfoKind::Envelope ? i18n::N_("Envelope") : i18n::N_("LFO");
}

bool movedBy(App& a, ParamId pid, LfoKind kind) {
  const Song& s = a.doc.song();
  for (const ModLink* m : lfoLinksOn(s, pid.owner, pid.index))
    if (const SongLfo* l = s.lfo(m->sourceOwner); l && l->kind == kind) return true;
  return false;
}

ObjectId knobNew(App& a, ParamId pid, LfoKind kind) {
  const ObjectId id = lfo::newForKnob(a.doc, pid, nullptr, kind);
  if (id != kNoId) gSelected = id;
  else a.notify(a.doc.lastLinkRefusal().empty() ? tr("This control cannot take this source") : a.doc.lastLinkRefusal(), true);
  return id;
}

bool knobToggle(App& a, ParamId pid, ObjectId source) {
  if (findLfoLink(a.doc.song(), source, pid.owner, pid.index)) return a.doc.removeLfoLink(source, pid);
  if (lfo::link(a.doc, source, pid)) return true;
  a.notify(a.doc.lastLinkRefusal().empty() ? tr("This control cannot take this source") : a.doc.lastLinkRefusal(), true);
  return false;
}

// One source submenu of the knob's Modulate menu (LFO, Chaos, Random): the board's sources of
// that kind (a check on the ones moving the knob; a click links or unlinks), then the new ones.
namespace {
// A source's summary in its submenu row: its shape, character or trigger and, when it has one, its rate.
std::string summaryOf(const SongLfo& l) {
  std::string sc = tr(lfo::kindSummary(l));
  if (l.kind != LfoKind::Random || l.trigger == RandomTrigger::Tempo || l.trigger == RandomTrigger::Hz) sc += " " + lfo::rateLabel(l);
  return sc;
}
}  // namespace

void sourceMenu(App& a, ParamId pid, LfoKind kind) {
  const Song& s = a.doc.song();
  auto item = [&](const SongLfo& l) {
    ImGui::PushID(static_cast<int>(l.id));
    const bool linked = findLfoLink(s, l.id, pid.owner, pid.index) != nullptr;
    const std::string sc = summaryOf(l);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const std::string lb = lfo::label(s, l.id);
    // (the colour swatch sits in the space the leading spaces leave, after the check mark's gutter;
    // the label is fitted to the menu)
    if (ImGui::MenuItem(("    " + std::string(fit(ImGui::GetFont(), ImGui::GetFontSize(), lb.c_str(), 200))).c_str(), sc.c_str(), linked))
      knobToggle(a, pid, l.id);
    const float h = ImGui::GetTextLineHeight();
    const float sx = p.x + static_cast<float>(ImGui::GetCurrentWindow()->DC.MenuColumns.OffsetLabel);
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(sx, p.y + h * 0.5f - 4.0f), ImVec2(sx + 9, p.y + h * 0.5f + 5.0f), colour(l.colour), 2.0f);
    if (ImGui::IsItemHovered()) ui::Hint(linked ? "Click to stop it moving this control" : "Click to let it move this control (25 percent around the knob)");
    ImGui::PopID();
  };
  std::vector<const SongLfo*> mine;
  for (const SongLfo& l : s.lfos)
    if (l.kind == kind) mine.push_back(&l);
  const int firstN = 8;
  for (int i = 0; i < static_cast<int>(mine.size()) && i < firstN; ++i) item(*mine[static_cast<size_t>(i)]);
  if (static_cast<int>(mine.size()) > firstN) {
    char b[48];
    std::snprintf(b, sizeof b, tr("More (%d)"), static_cast<int>(mine.size()) - firstN);
    if (ImGui::BeginMenu(b)) {
      for (size_t i = firstN; i < mine.size(); ++i) item(*mine[i]);
      ImGui::EndMenu();
    }
  }
  if (!mine.empty()) ImGui::Separator();
  const bool full = static_cast<int>(s.lfos.size()) >= kMaxSongLfos;
  const char* newLabel = kind == LfoKind::Chaos ? tr("New chaos") : kind == LfoKind::Random ? tr("New random")
                         : kind == LfoKind::Envelope ? tr("New envelope") : tr("New LFO");
  // (the new source's summary, in the same form as the rows above: "Calm 1/1", "Tempo 1/8", "Sine 1/4")
  const std::string newWhat = summaryOf(lfo::makeDefault(s, kind));
  if (ImGui::MenuItem(newLabel, newWhat.c_str(), false, !full)) knobNew(a, pid, kind);
  if (full && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::Hint("The board is full (32 sources)");
  if ((kind == LfoKind::Lfo || kind == LfoKind::Envelope) &&
      ImGui::BeginMenu(kind == LfoKind::Envelope ? tr("New envelope from a preset") : tr("New LFO from a preset"), !full)) {
    presetItems(a, [&a, pid](const lfo::Preset& p) {
      if (ObjectId id = lfo::newForKnob(a.doc, pid, &p.lfo, p.lfo.kind); id != kNoId) gSelected = id;
    }, kind);
    ImGui::EndMenu();
  }
}

bool linkedSettingsItems(App& a, ParamId pid) {
  const Song& s = a.doc.song();
  const auto here = lfoLinksOn(s, pid.owner, pid.index);
  for (const ModLink* m : here) {
    ImGui::PushID(static_cast<int>(m->sourceOwner));
    const std::string lb = lfo::number(s, m->sourceOwner) + " " + tr("settings") + " (" + amountText(*m) + ")";
    if (ImGui::BeginMenu(lb.c_str())) {
      targetSettingsBody(a, m->sourceOwner, pid, true);
      ImGui::EndMenu();
    }
    ImGui::PopID();
  }
  return !here.empty();
}

int removeLinks(App& a, ParamId pid) {
  std::vector<ObjectId> from;
  for (const ModLink* m : lfoLinksOn(a.doc.song(), pid.owner, pid.index)) from.push_back(m->sourceOwner);
  for (ObjectId id : from) a.doc.removeLfoLink(id, pid);
  return static_cast<int>(from.size());
}

void openBoardItem(App& a) {
  if (ImGui::MenuItem(tr("Open the Modulation board"), keys::label("view.lfoBoard"))) {
    if (layoutui::active() == layout::Preset::Tracker) trackerview::showPage(a, "LFO board");
    else if (!a.showLfoBoard) toggle(a);
    else a.focusWindow = "LFO board";
  }
}
bool altOwned(App& a, ParamId pid) { return pid.owner != kNoId && !lfoLinksOn(a.doc.song(), pid.owner, pid.index).empty(); }

namespace {
// The drop target on the last item (a knob or control of `pid`), the ring while a handle is dragged.
// Pick on screen: while an LFO waits for a knob, every knob that can take it shows a ring and a click links it.
void pickTarget(App& a, ParamId pid, ImVec2 c, float r, bool round, ImVec2 mn, ImVec2 mx) {
  if (gPickLfo == kNoId) return;
  const Song& s = a.doc.song();
  const SongLfo* L = s.lfo(gPickLfo);
  if (!L || !lfo::canTarget(s, pid) || pid.owner == gPickLfo) return;
  // K-476 M9(5): a stop of the keyboard pick (its item and rectangle, in the order a11y::targetOrder reads).
  const ImGuiID id = ImGui::GetItemID();
  const ImVec2 b0 = round ? ImVec2(c.x - r, c.y - r) : mn, b1 = round ? ImVec2(c.x + r, c.y + r) : mx;
  const ImGuiWindow* win = ImGui::GetCurrentWindow();
  const ImGuiID root = win->RootWindow ? win->RootWindow->ID : win->ID;
  ImGuiWindow* scw = ImGui::GetCurrentWindow();  // the nearest window round it that scrolls vertically
  while (scw && !(scw->ScrollMax.y > 0.5f) && scw->ParentWindow && (scw->Flags & ImGuiWindowFlags_ChildWindow)) scw = scw->ParentWindow;
  const ImGuiID scroller = scw && scw->ScrollMax.y > 0.5f ? scw->ID : 0;
  const float contentY = scroller ? b0.y + scw->Scroll.y : b0.y;
  const ImGuiWindow* scx = win;  // and the nearest that scrolls sideways
  while (!(scx->ScrollMax.x > 0.5f) && scx->ParentWindow && (scx->Flags & ImGuiWindowFlags_ChildWindow)) scx = scx->ParentWindow;
  const ImGuiID scrollerX = scx->ScrollMax.x > 0.5f ? scx->ID : 0;
  // Its window's place from the back; the docked panes, whose host never comes to the front, are one layer behind them all.
  const ImGuiWindow* top = win->RootWindowDockTree ? win->RootWindowDockTree : win;
  const int layer = top->Flags & ImGuiWindowFlags_NoBringToFrontOnFocus ? 0 : 1 + ImGui::FindWindowDisplayIndex(const_cast<ImGuiWindow*>(top));
  if (id)
    gPickNow.push_back({a11y::FocusItem{id, b0.x, b0.y, b1.x, b1.y, true, layer}, pid, root, round, c, r, scroller, contentY, scrollerX,
                        scrollerX ? b0.x + scx->Scroll.x : b0.x});
  const ImGuiIO& io = ImGui::GetIO();
  if (id && ImGui::IsItemHovered() && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) gPickCur = id, gPickKeyed = false;  // the pointer takes over
  const bool current = id && id == gPickCur;
  // Solid, so that nothing under it shows through, and standing out from the panels (3:1, WCAG's ratio for graphics;
  // the chosen one 4.5:1): the source's own colour, softer while it is not the chosen one, moved only as far as needed.
  const bool strong = current || ImGui::IsItemHovered();
  const theme::Palette& P = theme::pal();
  const ImU32 own = colour(L->colour);
  const ImU32 col = theme::readableOnEach(P.dark && !strong ? theme::mix(P.surface900, own, 0.55f) : own, {P.surface900, P.surface800, P.surface700}, strong ? 4.5f : 3.0f);
  const float t = current ? 3.0f : 2.0f;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // How far the ring may reach past the face (last frame's neighbours): 1 design px clear of the face where there is room;
  // half the gap to another stop less 1 px (two rings keep 2 px), the gap to any other item less 2 px; with no room
  // outside, an inset ring on the face's edge (K-475's focus ring does the same).
  const float sc = ImGui::GetFontSize() / theme::kFontBody;
  const float tt = t * sc;
  float room = 1.0f * sc + tt;
  auto faceGap = [&](ImVec2 q0, ImVec2 q1) { return round ? gapDiscRect(c, r, q0, q1) : gapRectRect(mn, mx, q0, q1); };
  for (const PickItem& o : gPickPrev)
    if (o.root == root && o.f.id != id) {
      const float g = faceGap(ImVec2(o.f.x0, o.f.y0), ImVec2(o.f.x1, o.f.y1));
      if (g >= 0) room = std::min(room, g * 0.5f - 1.0f * sc);
    }
  for (const PickNeighbour& n : gNbPrev)
    if (n.root == root && n.id != id && !holds(n.mn, n.mx, c)) {
      const float g = faceGap(n.mn, n.mx);
      if (g >= 0) room = std::min(room, g - 2.0f * sc);
    }
  // A control that already shows its own links' rings outside its face (ModRing) takes the inset ring, clear of them.
  bool ownRings = false;
  for (const ModLink& l : s.modLinks) ownRings = ownRings || (l.owner == pid.owner && l.index == pid.index);
  const bool inset = ownRings || room < tt + 0.5f * sc;
  // (inset on a knob: inside its value arc and the arcs of its links, which ride on the rim in a tight row)
  const float out = inset ? (round ? -std::min(3.0f * sc, r * 0.3f) : -1.0f * sc) : room;  // the ring's outer edge past the face (negative: inside it)
  if (round) dl->AddCircle(c, r + out - tt * 0.5f, col, 32, tt);
  else dl->AddRect(ImVec2(mn.x - out + tt * 0.5f, mn.y - out + tt * 0.5f), ImVec2(mx.x + out - tt * 0.5f, mx.y + out - tt * 0.5f), col, 3.0f, 0, tt);
  gRingNow.push_back({id, root, round, ownRings, c, ImVec2(mn.x - out, mn.y - out), ImVec2(mx.x + out, mx.y + out), r + out, r, win->ClipRect, col, out});
  if (current) {  // the accessibility tree: the current control is focused, and the pick's line is a status beside it
    if (gPickKeyed && layoutui::statusBarHeight() > 0) a.setHint(gPickLine);  // (after the hovers drawn before it)
    a11ytree::statesFor(id, a11y::state::Focused);
    a11ytree::nodeAt(ImGui::GetID("##lfopick"), b0, b1, a11y::Role::Status, gPickLine);
  }
  if (ImGui::IsItemActivated()) {
    pickLink(a, pid);
  }
}

// Alt-drag: the amount of the first LFO moving `pid` (the selected LFO's, when it is one of them).
void altDrag(App& a, ParamId pid, bool active) {
  if (!active || !ImGui::GetIO().KeyAlt) return;
  const Song& s = a.doc.song();
  const auto here = lfoLinksOn(s, pid.owner, pid.index);
  if (here.empty()) return;
  const ModLink* m = here.front();
  for (const ModLink* x : here)
    if (x->sourceOwner == gSelected) m = x;
  const ObjectId lid = m->sourceOwner;
  const float dy = ImGui::GetIO().MouseDelta.y;
  if (dy != 0 && m->mode == kModAround) {
    const float amt = std::clamp(m->amount - dy * (ImGui::GetIO().KeyShift ? 0.001f : 0.005f), -1.0f, 1.0f);
    a.doc.editLfoLink(lid, pid, "change LFO amount", [amt](ModLink& x) { x.amount = amt; }, (pid.packed() * 31u) ^ (static_cast<uint64_t>(lid) << 40) ^ 0x4C464F0000000001ull);
  }
  if (const ModLink* now = findLfoLink(s, lid, pid.owner, pid.index))
    ImGui::SetTooltip("%s %s %s", lfo::number(s, lid).c_str(), tr("amount"), amountText(*now).c_str());
}

}  // namespace

void knobOverlay(App& a, ParamId pid, ImVec2 c, float radius, bool active, float ring) {
  if (pid.owner == kNoId) return;
  audit::bindOverlay(pid);  // K-476 M0: the coverage audit (param_bindings.tsv "overlays")
  // K-476 M1: the one ring and drop target (every source kind; GL_LFO from the cards too).
  modring::overlay(a, pid, c, radius, true, ImVec2(), ImVec2(), active, showOnKnobs(a), ring);
  pickTarget(a, pid, c, radius, true, ImVec2(), ImVec2());
  altDrag(a, pid, active);
}

void controlOverlay(App& a, ParamId pid, ImVec2 mn, ImVec2 mx, bool active) {
  if (pid.owner == kNoId) return;
  audit::bindOverlay(pid);  // K-476 M0
  const ImVec2 c((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f);
  modring::overlay(a, pid, c, 0, false, mn, mx, active, showOnKnobs(a));  // K-476 M1
  pickTarget(a, pid, c, 0, false, mn, mx);
  altDrag(a, pid, active);
}

// ---- dev ------------------------------------------------------------------
void devCommand(App& a, const std::vector<std::string>& args, int frame) {
  const Song& s = a.doc.song();
  const std::string sub = args.empty() ? "report" : args[0];
  auto lfoAt = [&](size_t i) -> ObjectId {
    if (args.size() <= i) return kNoId;
    const int n = std::atoi(args[i].c_str());
    return n >= 1 && n <= static_cast<int>(s.lfos.size()) ? s.lfos[static_cast<size_t>(n - 1)].id : kNoId;
  };
  auto pidAt = [&](size_t i) -> ParamId {
    if (args.size() <= i + 1) return {};
    return {static_cast<ObjectId>(std::strtoull(args[i].c_str(), nullptr, 10)), static_cast<uint32_t>(std::strtoul(args[i + 1].c_str(), nullptr, 10))};
  };
  if (sub == "showknob") {  // lfo showknob <mixer index> <slot from 1> <param>: the "Show the knob" button for that control
    const size_t mi = args.size() > 1 ? static_cast<size_t>(std::atoi(args[1].c_str())) : 0;
    const int slot = args.size() > 2 ? std::atoi(args[2].c_str()) - 1 : 0;
    const int k = args.size() > 3 ? std::atoi(args[3].c_str()) : 0;
    if (mi < s.mixer.size() && slot >= 0) showTheKnob(a, slotParam(s.mixer[mi].id, slot, k));
    std::printf("[lfo] showknob frame %d: fxEditor %llu %d mixer %d\n", frame, static_cast<unsigned long long>(a.fxEditor.first), a.fxEditor.second,
                a.showMixer ? 1 : 0);
    std::fflush(stdout);
    return;
  }
  if (sub == "new") {  // lfo new [chaos|random]
    const LfoKind kind = args.size() > 1 && args[1] == "chaos" ? LfoKind::Chaos : args.size() > 1 && args[1] == "random" ? LfoKind::Random
                         : args.size() > 1 && args[1] == "envelope" ? LfoKind::Envelope : LfoKind::Lfo;
    const ObjectId id = lfo::addNew(a.doc, kind);
    std::printf("[lfo] new %llu\n", static_cast<unsigned long long>(id));
  } else if (sub == "newfor" && args.size() > 1) {  // K-476 M4: newfor <channel index>: a new LFO from that channel's Pan knob menu
    const size_t ci = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
    const ObjectId id = ci < s.channels.size() ? lfo::newForKnob(a.doc, channelParam(s.channels[ci].id, ChannelParam::Pan)) : kNoId;
    std::printf("[lfo] newfor %llu %s\n", static_cast<unsigned long long>(id), id != kNoId ? lfo::label(a.doc.song(), id).c_str() : "-");
  } else if (sub == "selchannel" && args.size() > 1) {  // K-476 M4: selchannel <channel index>: the selected channel
    const size_t ci = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
    if (ci < s.channels.size()) a.selChannel = s.channels[ci].id;
  } else if (sub == "link") {
    const ObjectId id = lfoAt(1);
    const ParamId pid = pidAt(2);
    const float amt = args.size() > 4 ? static_cast<float>(std::atof(args[4].c_str())) : 0.25f;
    const bool ok = id != kNoId && lfo::link(a.doc, id, pid, amt);
    std::printf("[lfo] link %s %s\n", ok ? "ok" : "refused", a.doc.lastLinkRefusal().c_str());
  } else if (sub == "preset" && args.size() > 2) {  // lfo preset <n|new> <preset index (factory, then the user's)>
    refreshPresets();
    const std::vector<lfo::Preset> all = lfo::allPresets(presetRoot(a.configDir()));
    const int k = std::atoi(args[2].c_str());
    const ObjectId id = args[1] == "new" ? kNoId : lfoAt(1);
    const bool ok = k >= 0 && k < static_cast<int>(all.size()) && (args[1] == "new" || id != kNoId) && usePreset(a, all[static_cast<size_t>(k)], id);
    std::printf("[lfo] preset %s %s\n", ok ? "ok" : "refused", ok ? all[static_cast<size_t>(k)].name.c_str() : "");
  } else if (sub == "presetsave" && args.size() > 2) {  // lfo presetsave <n> <name>
    std::string nm = args[2];
    for (size_t i = 3; i < args.size(); ++i) nm += " " + args[i];
    const bool ok = savePreset(a, lfoAt(1), nm);
    std::printf("[lfo] presetsave %s\n", ok ? "ok" : "refused");
  } else if (sub == "presets") {  // lfo presets: list them
    refreshPresets();
    int i = 0;
    for (const lfo::Preset& p : lfo::allPresets(presetRoot(a.configDir())))
      std::printf("[lfo] preset %d %s %s\n", i++, p.factory ? "factory" : "user", presetLabel(p).c_str());
  } else if (sub == "asksave") {  // lfo asksave <n>: the save popover
    askSavePreset(lfoAt(1));
  } else if (sub == "menu" && args.size() > 1) {  // lfo menu card|inspector|presets|new|board [n]
    const std::string w = args[1];
    gDevMenu = w == "card" ? 1 : w == "inspector" ? 2 : w == "presets" ? 3 : w == "new" ? 4 : w == "board" ? 5 : 0;
    gDevMenuLfo = lfoAt(2);
  } else if (sub == "editshape") {  // lfo editshape <n>: "Edit this shape"
    if (const SongLfo* l = s.lfo(lfoAt(1))) editThisShape(a, *l);
  } else if (sub == "tool") {  // lfo tool <0 points|1 pencil> [grid index 0..5]
    gTool = args.size() > 1 ? std::clamp(std::atoi(args[1].c_str()), 0, 1) : 0;
    if (args.size() > 2) gGrid = std::clamp(std::atoi(args[2].c_str()), 0, kGridCount - 1);
  } else if (sub == "selpoint") {  // lfo selpoint <n> <point index>
    gSelPointKey = lfoAt(1), gSelPoint = args.size() > 2 ? std::atoi(args[2].c_str()) : -1;
  } else if (sub == "points") {  // lfo points <n>: print its drawn points
    if (const SongLfo* l = s.lfo(lfoAt(1))) {
      std::printf("[lfo] points %zu shape %s\n", l->points.size(), lfo::shapeName(l->shape));
      for (const LfoPoint& q : l->points)
        std::printf("[lfo]   point %.4f %.4f curve %.3f kind %d\n", static_cast<double>(q.x), static_cast<double>(q.y), static_cast<double>(q.curve), q.kind);
    }
  } else if (sub == "name" && args.size() > 2) {  // lfo name <n> <name>
    const std::string nm = args[2];
    if (const ObjectId id = lfoAt(1); id != kNoId) a.doc.editLfo(id, "rename LFO", [nm](SongLfo& x) { x.name = nm; });
  } else if (sub == "shape" && args.size() > 2) {  // lfo shape <n> <0..7>
    const int k = std::clamp(std::atoi(args[2].c_str()), 0, static_cast<int>(LfoShape::Count) - 1);
    if (const ObjectId id = lfoAt(1); id != kNoId)
      a.doc.editLfo(id, "change LFO shape", [k](SongLfo& x) {
        x.shape = static_cast<LfoShape>(k);
        if (x.shape == LfoShape::Drawn && x.points.empty()) x.points = lfo::defaultPoints();
      });
  } else if (sub == "select") {
    gSelected = lfoAt(1);
  } else if (sub == "open") {
    if (layoutui::active() == layout::Preset::Tracker) trackerview::showPage(a, "LFO board");
    else if (!a.showLfoBoard) toggle(a);
  } else if (sub == "detail") {
    a.showLfoDetail = true;
  } else if (sub == "compact") {
    gView = args.size() > 1 && args[1] == "1" ? 1 : 0;
  } else if (sub == "popout") {
    gPopOut = true;
  } else if (sub == "filter") {
    gFilter = args.size() > 1 ? std::clamp(std::atoi(args[1].c_str()), 0, 3) : 0;
  } else if (sub == "addtarget") {
    gAddLfo = lfoAt(1), gOpenAdd = gAddLfo != kNoId, gAddSearch[0] = 0;
    for (const DevCard& c : gDevCards)
      if (c.id == gAddLfo) gPopAt = ImVec2(c.add.x - 40, c.add.y + 14);
    if (args.size() > 2) std::snprintf(gAddSearch, sizeof gAddSearch, "%s", args[2].c_str());
  } else if (sub == "settings") {
    gSetLfo = lfoAt(1), gSetTarget = pidAt(2), gOpenSettings = gSetLfo != kNoId;
    for (const DevCard& c : gDevCards)
      for (const auto& [p, at] : c.chips)
        if (c.id == gSetLfo && p == gSetTarget) gPopAt = ImVec2(at.x - 60, at.y + 14);
  } else if (sub == "pick") {  // lfo pick <n>: Pick on screen for LFO n
    gPickLfo = lfoAt(1);
  } else if (sub == "pickbar" || sub == "pickfit") {  // K-476 M9(5): the pick's line in the board toolbar (drawn last, or
    // laid out for "pickfit <src> | <target name>" in the same area): its lines, each with its width, and whether the keys
    // part was shortened or anything did not fit
    PickBar pb = gPickBarLast;
    if (sub == "pickfit") {
      std::string rest;
      for (size_t k = 1; k < args.size(); ++k) rest += (k > 1 ? " " : "") + args[k];
      const size_t bar = rest.find(" | ");
      const std::string src = bar == std::string::npos ? std::string("LFO 2") : rest.substr(0, bar), name = bar == std::string::npos ? rest : rest.substr(bar + 3);
      pb = pickBarLines(src + " \xE2\x86\x92 " + name, tr("Enter links it, Tab goes to the next, Esc cancels"), gPickBarArea);
    }
    std::printf("[lfo] %s frame %d: shown %d area %.1f lines %zu short %d overflow %d\n", sub.c_str(), frame,
                ImGui::GetFrameCount() - gPickBarFrame <= 2 ? 1 : 0, static_cast<double>(gPickBarArea), pb.lines.size(), pb.shortKeys ? 1 : 0,
                pb.overflow ? 1 : 0);
    for (const std::string& l : pb.lines) std::printf("[lfo]   line %.1f %s\n", static_cast<double>(ImGui::CalcTextSize(l.c_str()).x), l.c_str());
    std::fflush(stdout);
  } else if (sub == "pickcheck") {  // K-476 M9(5): the pick rings drawn last frame against each other and their neighbours
    pickCheck(frame, args.size() > 1 && args[1] == "plant");
  } else if (sub == "pickorder") {  // K-476 M9(5): the keyboard pick's stops in reading order, and the current one
    const std::vector<PickItem>& all = gPickPrev;  // (the last whole frame's)
    std::vector<a11y::FocusItem> items;
    for (const PickItem& p : all) items.push_back(p.f);
    const std::vector<size_t> order = a11y::targetOrder(items);
    std::printf("[lfo] pickorder frame %d: waiting %d stops %zu cur %u\n", frame, gPickLfo != kNoId ? 1 : 0, order.size(), gPickCur);
    for (size_t k = 0; k < order.size(); ++k) {
      const PickItem& p = all[order[k]];
      std::printf("[lfo]   stop %zu id %u pid %u %u at %.0f %.0f %.0f %.0f window %d%s\n", k, p.f.id, p.pid.owner, p.pid.index, p.f.x0, p.f.y0, p.f.x1,
                  p.f.y1, p.f.layer > 0 ? 1 : 0, p.f.id == gPickCur ? " current" : "");  // (window: a floating one, or a docked pane)
    }
  } else if (sub == "pickat") {  // K-476: the current stop alone, and whether its panes show it whole
    for (const PickItem& p : gPickPrev) {
      if (p.f.id != gPickCur) continue;
      const ImGuiWindow* w = p.scrollerX ? ImGui::FindWindowByID(p.scrollerX) : nullptr;
      const ImGuiWindow* v = p.scroller ? ImGui::FindWindowByID(p.scroller) : nullptr;
      // (clear of what a side fades over while the pane goes on there)
      const float fh = edgefade::horizontalReach(w), fv = edgefade::verticalReach(v);
      const bool shown = !w || (p.f.x0 >= w->InnerClipRect.Min.x + (w->Scroll.x > 0.5f ? fh : -0.5f) &&
                                p.f.x1 <= w->InnerClipRect.Max.x - (w->Scroll.x < w->ScrollMax.x - 0.5f ? fh : -0.5f));
      const bool tall = !v || (p.f.y0 >= v->InnerClipRect.Min.y + (v->Scroll.y > 0.5f ? fv : -0.5f) &&
                               p.f.y1 <= v->InnerClipRect.Max.y - (v->Scroll.y < v->ScrollMax.y - 0.5f ? fv : -0.5f));
      std::printf("[lfo] pickat frame %d: pid %u %u shown %d updown %d fades %.0f\n", frame, p.pid.owner, p.pid.index, shown ? 1 : 0, tall ? 1 : 0, static_cast<double>(fv));
    }
    std::fflush(stdout);
  } else if (sub == "toggle") {
    toggle(a);
  } else if (sub == "rows") {  // lfo rows: target rows drawn last frame, and how many of their parts overlap
    int rows = 0, over = 0;
    std::vector<const DevCard*> all;
    for (const DevCard& c : gDevCards) all.push_back(&c);
    all.push_back(&gDevInsp);
    for (const DevCard* cp : all)
      for (const DevCard::Row& r : cp->rows) {
        const DevCard& c = *cp;
        ++rows;
        const float lo[4] = {r.lab0, r.bar0, r.crv0, r.amt0}, hi[4] = {r.lab1, r.bar1, r.crv1, r.amt1};
        for (int i = 0; i < 4; ++i)
          for (int j = i + 1; j < 4; ++j)
            if (hi[i] > lo[i] && hi[j] > lo[j] && lo[i] < hi[j] && lo[j] < hi[i]) {
              ++over;
              std::printf("[lfo] row overlap %s parts %d %d\n", lfo::label(s, c.id).c_str(), i, j);
            }
      }
    std::printf("[lfo] rows %d overlaps %d\n", rows, over);
  } else if (sub == "mode" && args.size() > 1) {  // K-476 M4: mode sources|links
    gMode = args[1] == "links" ? 1 : 0;
  } else if (sub == "linkfilter" && args.size() > 1) {  // K-476 M4: linkfilter 0 all | 1 this channel | 2 installed plugins
    gLinkFilter = std::clamp(std::atoi(args[1].c_str()), 0, 2);
  } else if (sub == "links") {  // K-476 M4: the Links list drawn last ("[lfo] links rows N sel <id>" + rows and their link buttons)
    std::printf("[lfo] links frame %d rows %zu header %d sel %llu\n", frame, gDevLinks.size(), gDevHeaderTargets, static_cast<unsigned long long>(gLinkSel));
    for (const DevLinkRow& r : gDevLinks) {
      std::printf("[lfo]   row %s | %s at %.0f nameend %.1f chip0 %.1f more %d", r.owner.c_str(), r.name.c_str(), static_cast<double>(r.y),
                  static_cast<double>(r.nameEnd), static_cast<double>(r.chip0), r.more);
      if (r.more) std::printf(" moreat %.0f %.0f", static_cast<double>(r.moreAt.x), static_cast<double>(r.moreAt.y));
      std::printf(" links %zu", r.chips.size());
      for (const auto& [id, at] : r.chips)
        std::printf(" [%llu %.0f %.0f]", static_cast<unsigned long long>(id), static_cast<double>(at.x), static_cast<double>(at.y));
      for (uint64_t id : r.hidden) std::printf(" (%llu)", static_cast<unsigned long long>(id));
      if (r.notInView) std::printf(" notinview %.0f %.0f", static_cast<double>(r.showAt.x), static_cast<double>(r.showAt.y));
      std::printf(" end %.1f right %.1f labeloff", static_cast<double>(r.end), static_cast<double>(r.right));
      for (float o : r.labelOff) std::printf(" %.1f", static_cast<double>(o));
      std::printf(" namegap");
      for (float o : r.nameGap) std::printf(" %.1f", static_cast<double>(o));
      std::printf("\n");
    }
    for (const auto& [id, at] : gDevMore)
      std::printf("[lfo]   moreitem %llu at %.0f %.0f\n", static_cast<unsigned long long>(id), static_cast<double>(at.x), static_cast<double>(at.y));
  } else if (sub == "home") {  // lfo home: the Misc page's home row drawn last ("[lfo] home <owner> n N" + "  <name> at x y")
    std::printf("[lfo] home %llu n %zu\n", static_cast<unsigned long long>(gDevHomeOwner), gDevHome.size());
    for (const auto& [id, at] : gDevHome)
      std::printf("[lfo]   %s at %.0f %.0f\n", lfo::label(s, id).c_str(), static_cast<double>(at.x), static_cast<double>(at.y));
  } else if (sub == "linklfo" && args.size() > 3) {  // lfo linklfo <src n> <target n> <param>: a board source on another's setting
    const ObjectId src = lfoAt(1), dst = lfoAt(2);
    const bool ok = src != kNoId && dst != kNoId && lfo::link(a.doc, src, {dst, static_cast<uint32_t>(std::atoi(args[3].c_str()))}, 0.4f);
    std::printf("[lfo] linklfo %s %s\n", ok ? "ok" : "refused", a.doc.lastLinkRefusal().c_str());
  } else if (sub == "page") {  // lfo page: the Tracker page's title drawn last
    std::printf("[lfo] page \"%s\" label %d\n", gDevPageTitle.c_str(), gDevBoardLabel ? 1 : 0);
  } else if (sub == "editor") {  // lfo editor: where the shape editor is (for scripted strokes)
    std::printf("[lfo] editor %.0f %.0f %.0f %.0f\n", static_cast<double>(gDevEditor0.x), static_cast<double>(gDevEditor0.y), static_cast<double>(gDevEditor1.x),
                static_cast<double>(gDevEditor1.y));
  } else {
    std::printf("[lfo] frame %d lfos %zu targets %d open %d detail %d compact %d cols %d win %.0f %.0f %.0f %.0f undo %zu\n", frame, s.lfos.size(),
                targetCount(s), a.showLfoBoard ? 1 : 0, a.showLfoDetail ? 1 : 0, gDevCompact ? 1 : 0, gDevCols, static_cast<double>(gDevWin0.x),
                static_cast<double>(gDevWin0.y), static_cast<double>(gDevWin1.x), static_cast<double>(gDevWin1.y), a.doc.history().position());
    for (const DevCard& c : gDevCards) {
      const SongLfo* l = s.lfo(c.id);
      if (!l) continue;
      const auto rt = a.builder.lfoRuntime(c.id);
      std::printf("[lfo] card %s id %llu rect %.0f %.0f %.0f %.0f handle %.0f %.0f add %.0f %.0f depth %.0f %.0f shape %s rate %s restart %s out %.3f running %d\n",
                  lfo::label(s, c.id).c_str(), static_cast<unsigned long long>(c.id), static_cast<double>(c.mn.x), static_cast<double>(c.mn.y),
                  static_cast<double>(c.mx.x), static_cast<double>(c.mx.y), static_cast<double>(c.handle.x), static_cast<double>(c.handle.y),
                  static_cast<double>(c.add.x), static_cast<double>(c.add.y), static_cast<double>(c.depth.x), static_cast<double>(c.depth.y),
                  lfo::shapeName(l->shape), lfo::rateLabel(*l).c_str(),
                  lfo::restartName(l->restart), rt ? static_cast<double>(rt->display.load()) : 0.0, rt && rt->running.load() ? 1 : 0);
      for (const auto& [pid, at] : c.chips) {
        const ModLink* m = findLfoLink(s, c.id, pid.owner, pid.index);
        std::printf("[lfo]   chip %s %s at %.0f %.0f mode %d amount %.3f dir %d invert %d enabled %d\n", lfo::targetLabel(s, pid).c_str(),
                    m ? amountText(*m).c_str() : "?", static_cast<double>(at.x), static_cast<double>(at.y), m ? m->mode : -1,
                    m ? static_cast<double>(m->amount) : 0.0, m ? m->direction : -1, m && m->invert ? 1 : 0, m && m->enabled ? 1 : 0);
      }
    }
  }
  std::fflush(stdout);
}

// ---- 0.7.9: the point editor for a drawn mapping curve ---------------------------
void curvePointEditor(App& a, uint64_t key, const std::vector<LfoPoint>& pts, ImU32 colour, ImVec2 mn, ImVec2 mx, double input,
                      const PointsCommit& commit) {
  gDevCurveEditor0 = mn, gDevCurveEditor1 = mx, gDevCurveKey = key;
  PointTarget t;
  t.key = key;
  t.pts = toBoard(pts.empty() ? std::vector<LfoPoint>{{0.0f, 0.0f, 0.0f, kLfoPointCurve}, {1.0f, 1.0f, 0.0f, kLfoPointCurve}} : pts);
  t.wrap = false;
  t.colour = colour;
  t.input = input;
  t.selected = true;
  t.forceCommit = pts.empty();
  t.commit = [commit](const char* label, std::vector<LfoPoint> p) {
    if (commit) commit(label, toUnit(std::move(p)));
  };
  pointEditor(a, t, mn, mx);
}

float curvePointTools(App& a, uint64_t key, const std::vector<LfoPoint>& unitPts, float x0, float x1, float y, const PointsCommit& commit) {
  const float h = 22;
  const std::vector<LfoPoint> pts =
      unitPts.empty() ? std::vector<LfoPoint>{{0.0f, 0.0f, 0.0f, kLfoPointCurve}, {1.0f, 1.0f, 0.0f, kLfoPointCurve}} : unitPts;
  const bool has = gSelPointKey == key && gSelPoint >= 0 && gSelPoint < static_cast<int>(pts.size());
  static const char* const kKinds[] = {i18n::N_("Line"), C_("curve shape", "Smooth"), C_("step shape", "Step")};
  static const char* const kKindHints[] = {i18n::N_("A straight line to the next point (drag its middle to bend it)"),
                                           i18n::N_("A smooth curve, flat at both points"), i18n::N_("Holds this point's value until the next point")};
  int k = has ? pts[static_cast<size_t>(gSelPoint)].kind : -1;
  const int before = k;
  if (miniSeg(a, "##ckind", kKinds, 3, &k, ImVec2(x0, y), h, nullptr, kKindHints) && has && k != before && commit) {
    std::vector<LfoPoint> v = pts;
    v[static_cast<size_t>(gSelPoint)].kind = static_cast<uint8_t>(k);
    commit("change curve point", v);
  }
  const float wr = smallButtonWidth("Reset"), wi = smallButtonWidth(C_("flip", "Invert"));
  float bx = x1 - wr - 6 - wi;
  if (smallButton(a, "##cinvert", C_("flip", "Invert"), ImVec2(bx, y), h, "Turn the curve upside down") && commit) {
    std::vector<LfoPoint> v = pts;
    for (auto& p : v) p.y = 1.0f - p.y;
    commit("invert curve", v);
  }
  bx += wi + 6;
  if (smallButton(a, "##creset", "Reset", ImVec2(bx, y), h, "Back to a straight line") && commit) {
    commit("reset curve", {{0.0f, 0.0f, 0.0f, kLfoPointCurve}, {1.0f, 1.0f, 0.0f, kLfoPointCurve}});
    if (gSelPointKey == key) gSelPoint = -1;
  }
  return h;
}

void curveEditorRect(ImVec2& mn, ImVec2& mx, int& selected) {
  mn = gDevCurveEditor0, mx = gDevCurveEditor1;
  selected = gSelPointKey == gDevCurveKey ? gSelPoint : -1;
}

void select(App& a, ObjectId id) {
  if (a.doc.song().lfo(id)) gSelected = id;
}

void homeRow(App& a, ObjectId owner, float width) {
  const Song& s = a.doc.song();
  std::vector<const SongLfo*> mine;
  for (const SongLfo& l : s.lfos)
    if (l.home == owner && owner != kNoId) mine.push_back(&l);
  if (gDevHomeFrame != ImGui::GetFrameCount()) gDevHome.clear(), gDevHomeFrame = ImGui::GetFrameCount();
  gDevHomeOwner = owner;
  if (mine.empty()) return;
  const auto& P = pal();
  ImGui::Dummy(ImVec2(0, theme::kS1));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // The caption, centred on the buttons' height.
  const ImVec2 c0 = ImGui::GetCursorScreenPos();
  const float fh = ImGui::GetFrameHeight();
  ImFont* cf = ImGui::GetFont();
  const ImVec2 ts = cf->CalcTextSizeA(theme::kFontLabel, FLT_MAX, 0, tr("Modulation"));
  dl->AddText(cf, theme::kFontLabel, ImVec2(c0.x, std::round(c0.y + (fh - ts.y) * 0.5f)), P.textDim, tr("Modulation"));
  ImGui::Dummy(ImVec2(ts.x, fh));
  ImGui::SameLine(0, 10);
  const float right = c0.x + width;
  bool first = true;
  for (const SongLfo* l : mine) {
    const std::string name = lfo::label(s, l->id);
    const float bw = ui::TextButtonWidth(name.c_str()), dot = 12;
    if (!first) {
      ImGui::SameLine(0, 8);
      if (ImGui::GetCursorScreenPos().x + dot + bw > right) ImGui::NewLine();
    }
    first = false;
    // The source's colour as a dot before its button.
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetFrameHeight();
    dl->AddCircleFilled(ImVec2(p.x + 4, p.y + h * 0.5f), 4.0f, colour(l->colour), 12);
    ImGui::SetCursorScreenPos(ImVec2(p.x + dot, p.y));
    ImGui::PushID(static_cast<int>(l->id));
    const bool hit = ui::TextButton((name + "##lfo").c_str(), l->id == gSelected && a.showLfoBoard, 0,
                                    "Drag onto any knob to link it; click to show it on the Modulation board");
    const mod::ModSourceRef src = mod::boardSource(s, l->id);
    modring::sourceItem(src, name.c_str());
    gDevHome.push_back({l->id, ImVec2((ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f,
                                      (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f)});
    ImGui::PopID();
    if (hit) {
      gSelected = l->id;
      if (!a.showLfoBoard) toggle(a);
      else a.focusWindow = "LFO board";
    }
  }
}

}  // namespace gl::lfoui
