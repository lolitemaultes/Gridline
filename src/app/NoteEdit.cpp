// Gridline — c080 notes: the rich page editor (see NoteEdit.h).
#include "NoteEdit.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "A11yTree.h"  // K-475 A8g
#include "ButtonFace.h"
#include "Keys.h"
#include "Theme.h"
#include "Widgets.h"
#include "GsfLive.h"
#include "icons/IconTexture.h"
#include "../core/ClampSafe.h"

namespace gl::noteedit {
using i18n::N_;

using nt::Kind;
using nt::Pos;

namespace {

// ---- grid (logical px) ----
constexpr float kLineBody = 24.0f, kLineH1 = 32.0f, kLineH2 = 28.0f, kLineDivider = 16.0f;
constexpr float kIndentCol = 22.0f;  // list marker column, one per indent level
constexpr float kChipPadL = 6.0f, kChipDot = 8.0f, kChipGap = 5.0f, kChipPadR = 8.0f, kChipH = 18.0f;
constexpr float kShear = 0.2f;

double now() { return ImGui::GetTime(); }

uint64_t newBurst() {
  static uint64_t n = 0;
  return 0x4E4F544500000000ull ^ (++n << 12) ^ static_cast<uint64_t>(ImGui::GetFrameCount());
}

void reparse(State& st) {
  if (st.docSrc == st.src && !st.doc.lines.empty()) return;
  st.doc = nt::parse(st.src);
  st.docSrc = st.src;
  st.caret = nt::clampPos(st.doc, st.caret);
  st.anchor = nt::clampPos(st.doc, st.anchor);
}

float lineHeight(Kind k) { return k == Kind::H1 ? kLineH1 : k == Kind::H2 ? kLineH2 : k == Kind::Divider ? kLineDivider : kLineBody; }
float fontSize(Kind k, const Style& s) { return k == Kind::H1 ? s.body + 6.0f : k == Kind::H2 ? s.body + 2.5f : s.body; }

bool isList(Kind k) { return k == Kind::Bullet || k == Kind::Number || k == Kind::Task; }

ImFont* cellFont(const Style& s, Kind k, uint8_t marks, bool* shear) {
  *shear = false;
  if ((marks & nt::kCode) || k == Kind::CodeLine) return s.mono ? s.mono : s.regular;
  const bool bold = (marks & nt::kBold) || k == Kind::H1 || k == Kind::H2;
  if (marks & nt::kItalic) {
    if (s.italic && !bold) return s.italic;
    *shear = true;
  }
  return bold && s.bold ? s.bold : s.regular;
}

const nt::Ref* refOf(const State& st, const nt::Cell& c) {
  return c.ref >= 0 && c.ref < static_cast<int>(st.doc.refs.size()) ? &st.doc.refs[static_cast<size_t>(c.ref)] : nullptr;
}

std::string chipLabel(const State& st, const nt::Ref& r, const Host& h, ChipView* out = nullptr) {
  ChipView v;
  if (h.chip) v = h.chip(r);
  if (v.label.empty()) v.label = r.label.empty() ? r.target : r.label;
  if (out) *out = v;
  (void)st;
  return v.label;
}

uint32_t roleOf(nt::RefKind k) {
  using R = nt::RefKind;
  namespace ro = theme::role;
  switch (k) {
    case R::Channel: return ro::kPaint;
    case R::Pattern: return ro::kStamp;
    case R::Mixer: return ro::kSnap;
    case R::Marker: return ro::kSelect;
    case R::Time: return ro::kPlay;
    case R::Track: return ro::kView;
    case R::Clip: return ro::kPaint;
    case R::Automation: return ro::kWarp;
    case R::Slot:
    case R::Plugin:
    case R::Param: return ro::kGraph;
    case R::File: return ro::kPaint;
    case R::Lfo: return ro::kWarp;
    case R::Room: return ro::kSlice;
    case R::Workspace: return ro::kView;
    case R::Region: return ro::kDraw;
    case R::Scene:
    case R::Cell: return ro::kSlice;
    case R::PItem: return ro::kWarp;
    case R::View: return ro::kView;
    case R::Chord: return ro::kStamp;
    case R::Url: return ro::kGraph;
    default: return 0;
  }
}

uint64_t hashStr(uint64_t h, std::string_view s) {
  for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
  return h;
}

// ---------------------------------------------------------------- layout
void buildLayout(State& st, float width, const Style& s, const Host& h) {
  uint64_t key = hashStr(1469598103934665603ull, st.src);
  key = hashStr(key, std::to_string(width) + "/" + std::to_string(s.k) + "/" + std::to_string(s.body));
  for (const nt::Ref& r : st.doc.refs)
    if (r.atomic) key = hashStr(key, chipLabel(st, r, h));
  if (key == st.layout.key) return;
  Layout& L = st.layout;
  L = Layout{};
  L.key = key;
  const float k = s.k;
  float y = s.padY * k;
  const float right = width - s.padX * k;
  for (size_t li = 0; li < st.doc.lines.size(); ++li) {
    const nt::Line& ln = st.doc.lines[li];
    LLine out;
    out.y = y;
    out.h = lineHeight(ln.kind) * k;
    out.x0 = s.padX * k + (isList(ln.kind) ? (ln.indent + 1) * kIndentCol * k : 0.0f) + (ln.kind == Kind::CodeLine ? 8.0f * k : 0.0f);
    const float fs = fontSize(ln.kind, s) * k;
    out.cells.resize(ln.cells.size());
    // measure
    std::vector<float> w(ln.cells.size());
    std::vector<char> space(ln.cells.size());
    for (size_t i = 0; i < ln.cells.size(); ++i) {
      const nt::Cell& c = ln.cells[i];
      const nt::Ref* r = refOf(st, c);
      if (r && r->atomic) {
        ImFont* f = s.bold ? s.bold : s.regular;
        const std::string lab = chipLabel(st, *r, h);
        w[i] = (kChipPadL + kChipDot + kChipGap + kChipPadR) * k + f->CalcTextSizeA(s.body * 0.92f * k, FLT_MAX, 0, lab.c_str()).x;
        w[i] += 2.0f * k;  // a hair of air on both sides of the chip
      } else {
        bool shear = false;
        ImFont* f = cellFont(s, ln.kind, c.marks, &shear);
        const std::string t = nt::utf8(c.cp);
        w[i] = c.cp > 0xFFFF ? std::round(fs * 1.05f) : f->CalcTextSizeA(fs, FLT_MAX, 0, t.c_str()).x;
        if (c.marks & nt::kCode) w[i] += 0.0f;
        space[i] = nt::isSpaceCp(c.cp);
      }
    }
    // wrap: words (non-space runs + their trailing spaces) move whole to the next row
    std::vector<LRow> rows;
    LRow row;
    row.y = y;
    row.h = out.h;
    row.c0 = 0;
    float x = out.x0;
    size_t i = 0;
    const size_t n = ln.cells.size();
    while (i < n) {
      size_t j = i;
      float ww = 0;
      const bool chip = refOf(st, ln.cells[i]) && refOf(st, ln.cells[i])->atomic;
      if (chip) {
        ww = w[i];
        j = i + 1;
      } else {
        while (j < n && !space[j] && !(refOf(st, ln.cells[j]) && refOf(st, ln.cells[j])->atomic)) ww += w[j++];
      }
      size_t e = j;
      while (e < n && space[e]) ++e;  // trailing spaces stay on the row
      if (x + ww > right && x > out.x0 + 0.5f && j > i) {
        row.c1 = static_cast<int>(i);
        rows.push_back(row);
        row = LRow{};
        row.y = rows.back().y + out.h;
        row.h = out.h;
        row.c0 = static_cast<int>(i);
        x = out.x0;
      }
      for (size_t q = i; q < e; ++q) {
        if (q < j && x + w[q] > right && x > out.x0 + 0.5f && !chip) {  // a word longer than the row: break it
          row.c1 = static_cast<int>(q);
          rows.push_back(row);
          row = LRow{};
          row.y = rows.back().y + out.h;
          row.h = out.h;
          row.c0 = static_cast<int>(q);
          x = out.x0;
        }
        out.cells[q].x = x;
        out.cells[q].w = w[q];
        out.cells[q].row = static_cast<int>(rows.size());
        x += w[q];
      }
      i = e;
    }
    row.c1 = static_cast<int>(n);
    rows.push_back(row);
    out.rows = rows;
    out.h = static_cast<float>(rows.size()) * out.h;
    y += out.h;
    L.lines.push_back(std::move(out));
  }
  L.height = y + s.padY * k;
}

// Caret geometry in layout space: x, row top, row height.
void checkboxGlyph(ImDrawList* dl, ImVec2 q0, float k, bool checked, bool lit) {
  const auto& P = theme::pal();
  const float bs = 14.0f * k;
  const ImVec2 q1(q0.x + bs, q0.y + bs);
  if (checked) {
    dl->AddRectFilled(q0, q1, P.hot, 3.0f * k);
    const ImU32 tick = P.dark ? theme::mix(P.ink, P.paper, 20.0f / 255.0f) : P.paper;  // near-black on dark, white on light
    dl->AddPolyline(std::array<ImVec2, 3>{ImVec2(q0.x + 3.2f * k, q0.y + 7.2f * k), ImVec2(q0.x + 6.0f * k, q0.y + 10.0f * k), ImVec2(q0.x + 11.0f * k, q0.y + 4.0f * k)}.data(), 3, tick, 0,
                    std::max(1.5f, 1.8f * k));
  } else {
    dl->AddRect(q0, q1, lit ? P.hot : P.textDim, 3.0f * k, 0, std::max(1.0f, 1.4f * k));
  }
}

void caretGeom(const State& st, Pos p, float* x, float* y, float* hgt) {
  *x = *y = *hgt = 0;
  if (st.layout.lines.empty()) return;
  p.line = gl::clampSafe(p.line, 0, static_cast<int>(st.layout.lines.size()) - 1);
  const LLine& L = st.layout.lines[static_cast<size_t>(p.line)];
  const int n = static_cast<int>(L.cells.size());
  p.cell = gl::clampSafe(p.cell, 0, n);
  int row = 0;
  if (n == 0) {
    *x = L.x0;
  } else if (p.cell >= n) {
    const LCell& c = L.cells[static_cast<size_t>(n - 1)];
    *x = c.x + c.w;
    row = c.row;
  } else {
    const LCell& c = L.cells[static_cast<size_t>(p.cell)];
    *x = c.x;
    row = c.row;
  }
  const LRow& r = L.rows[static_cast<size_t>(std::min<int>(row, static_cast<int>(L.rows.size()) - 1))];
  *y = r.y;
  *hgt = r.h;
}

int rowOfPos(const State& st, Pos p) {
  if (st.layout.lines.empty()) return 0;
  const LLine& L = st.layout.lines[static_cast<size_t>(gl::clampSafe(p.line, 0, static_cast<int>(st.layout.lines.size()) - 1))];
  if (L.cells.empty()) return 0;
  if (p.cell >= static_cast<int>(L.cells.size())) return L.cells.back().row;
  return L.cells[static_cast<size_t>(p.cell)].row;
}

// The position nearest to layout point (x, y).
Pos hit(const State& st, float x, float y) {
  const Layout& Ly = st.layout;
  if (Ly.lines.empty()) return {};
  size_t li = 0;
  while (li + 1 < Ly.lines.size() && y >= Ly.lines[li + 1].y) ++li;
  const LLine& L = Ly.lines[li];
  size_t ri = 0;
  while (ri + 1 < L.rows.size() && y >= L.rows[ri + 1].y) ++ri;
  const LRow& R = L.rows[ri];
  Pos p{static_cast<int>(li), R.c0};
  for (int c = R.c0; c < R.c1; ++c) {
    const LCell& cc = L.cells[static_cast<size_t>(c)];
    if (x >= cc.x + cc.w * 0.5f) p.cell = c + 1;
  }
  // past the end of a wrapped row (not the line's last): before its last cell (the trailing space)
  if (ri + 1 < L.rows.size() && p.cell == R.c1 && R.c1 > R.c0) p.cell = R.c1 - 1;
  return p;
}

// The atomic reference cell under a layout point (-1: none).
// Points the link popover at the link (a non-atomic reference) whose cell is at `at`. `o` is the page
// origin on screen (scroll applied).
void pointLink(State& st, Pos at, ImVec2 o, bool byCaret) {
  if (at.line < 0 || at.line >= static_cast<int>(st.doc.lines.size())) return;
  const nt::Line& ln = st.doc.lines[static_cast<size_t>(at.line)];
  if (at.cell < 0 || at.cell >= static_cast<int>(ln.cells.size())) return;
  const int ref = ln.cells[static_cast<size_t>(at.cell)].ref;
  if (ref < 0 || ref >= static_cast<int>(st.doc.refs.size()) || st.doc.refs[static_cast<size_t>(ref)].atomic) return;
  int c0 = at.cell, c1 = at.cell + 1;
  while (c0 > 0 && ln.cells[static_cast<size_t>(c0 - 1)].ref == ref) --c0;
  while (c1 < static_cast<int>(ln.cells.size()) && ln.cells[static_cast<size_t>(c1)].ref == ref) ++c1;
  if (st.linkPop != ref || st.linkPopLine != at.line || st.linkPopC0 != c0) {
    float x, y, hh;
    caretGeom(st, Pos{at.line, c0}, &x, &y, &hh);
    st.linkPopAt = ImVec2(o.x + x, o.y + y + hh);
  }
  st.linkPop = ref;
  st.linkPopLine = at.line;
  st.linkPopC0 = c0;
  st.linkPopC1 = c1;
  st.linkPopByCaret = byCaret;
  st.linkPopT = ImGui::GetTime();
}

int chipAt(const State& st, float x, float y, Pos* where) {
  const Layout& Ly = st.layout;
  for (size_t li = 0; li < Ly.lines.size(); ++li) {
    const LLine& L = Ly.lines[li];
    if (y < L.y || y >= L.y + L.h) continue;
    const nt::Line& ln = st.doc.lines[li];
    for (size_t c = 0; c < L.cells.size(); ++c) {
      const nt::Ref* r = refOf(st, ln.cells[c]);
      if (!r) continue;
      const LCell& cc = L.cells[c];
      const LRow& R = L.rows[static_cast<size_t>(cc.row)];
      if (x >= cc.x && x < cc.x + cc.w && y >= R.y && y < R.y + R.h) {
        if (where) *where = Pos{static_cast<int>(li), static_cast<int>(c)};
        return ln.cells[c].ref;
      }
    }
  }
  return -1;
}

// The task checkbox under a layout point (line index, -1: none).
int checkboxAt(const State& st, float x, float y, const Style& s) {
  const Layout& Ly = st.layout;
  for (size_t li = 0; li < Ly.lines.size(); ++li) {
    const nt::Line& ln = st.doc.lines[li];
    if (ln.kind != Kind::Task) continue;
    const LLine& L = Ly.lines[li];
    const float bx = L.x0 - kIndentCol * s.k;
    if (x >= bx && x < bx + 20.0f * s.k && y >= L.y && y < L.y + L.rows[0].h) return static_cast<int>(li);
  }
  return -1;
}

void edit(State& st, const nt::Edit& e, const char* label, int kind) {
  const bool same = e.src == st.src;
  if (!same) {
    const double t = now();
    if (st.burst == 0 || kind != st.lastEditKind || t - st.lastEditT > 1.5 || kind >= 10) st.burst = newBurst();
    st.lastEditT = t;
    st.lastEditKind = kind;
    st.src = e.src;
    st.changed = true;
    st.editLabel = label;
  }
  reparse(st);
  st.caret = st.anchor = nt::clampPos(st.doc, e.caret);
  st.wantX = -1;
  st.scrollToCaret = true;
}

void breakBurst(State& st) { st.lastEditKind = -1; }

}  // namespace

// ---------------------------------------------------------------- public helpers
void setSource(State& st, const std::string& src) {
  if (src == st.src) return;
  st.src = src;
  reparse(st);
  st.autoLine = -1;
  breakBurst(st);
}

void focus(State& st) { st.focusRequest = true; }

void selection(const State& st, Pos& a, Pos& b) {
  a = st.anchor < st.caret ? st.anchor : st.caret;
  b = st.anchor < st.caret ? st.caret : st.anchor;
}
bool hasSelection(const State& st) { return st.anchor != st.caret; }

void apply(State& st, const nt::Edit& e, const char* label) {
  reparse(st);
  edit(st, e, label, 10);
  breakBurst(st);
}
void applySrc(State& st, const std::string& src, const char* label) {
  reparse(st);
  nt::Edit e{src, st.caret};
  const Pos a0 = st.anchor;
  edit(st, e, label, 10);
  st.anchor = nt::clampPos(st.doc, a0);  // a format change keeps the selection
  breakBurst(st);
}

void insert(State& st, const std::string& text, const char* label) {
  reparse(st);
  std::string src = st.src;
  Pos at = st.caret;
  if (hasSelection(st)) {
    Pos a, b;
    selection(st, a, b);
    const nt::Edit e = nt::erase(src, a, b);
    src = e.src;
    at = e.caret;
  }
  edit(st, nt::insertText(src, at, text), label, 11);
  breakBurst(st);
}

void insertRef(State& st, const nt::Ref& r, const char* label) {
  reparse(st);
  std::string src = st.src;
  Pos at = st.caret;
  if (hasSelection(st)) {
    Pos a, b;
    selection(st, a, b);
    const nt::Edit e = nt::erase(src, a, b);
    src = e.src;
    at = e.caret;
  }
  edit(st, nt::insertRef(src, at, r), label, 12);
  breakBurst(st);
}

Pos posAt(const State& st, ImVec2 screen, ImVec2 p0, const Style& s) {
  (void)s;
  return hit(st, screen.x - p0.x, screen.y - p0.y + st.scroll);
}

ImVec4 caretRect(const State& st, Pos p, ImVec2 p0, const Style& s) {
  (void)s;
  if (st.layout.lines.empty()) return ImVec4(p0.x, p0.y, 0, 0);
  float x, y, h;
  caretGeom(st, p, &x, &y, &h);
  return ImVec4(p0.x + x, p0.y + y - st.scroll, 0, h);
}

// ---------------------------------------------------------------- the page
bool page(const char* id, State& st, ImVec2 p0, ImVec2 size, const Style& s, const Host& h) {
  // K-544 (batch 4, fail-first k544_notes_toolbar_app): a toolbar edit this frame (the toolbar is drawn before the
  // page) is still unsaved here; it counts as the page's edit, or it stayed unsaved until the next keystroke
  const bool pending = st.changed;
  st.changed = false;
  reparse(st);
  ImGuiContext& g = *GImGui;
  ImGuiWindow* win = ImGui::GetCurrentWindow();
  const ImGuiID iid = ImGui::GetID(id);
  const ImRect bb(p0, ImVec2(p0.x + size.x, p0.y + size.y));
  ImGui::SetCursorScreenPos(p0);
  ImGui::ItemSize(bb);
  if (!ImGui::ItemAdd(bb, iid)) return false;
  gsf::live::autoItem(id);  // K-482 H1: the page's text area by its id (##notespage -> noteText; the side panel's ##notes / ##track_notes -> notes / trackNotes)
  const auto& P = theme::pal();
  const float k = s.k;
  ImGuiIO& io = ImGui::GetIO();
  const bool mac = io.ConfigMacOSXBehaviors;
  buildLayout(st, size.x, s, h);
  st.viewH = size.y;

  const bool hovered = ImGui::IsMouseHoveringRect(bb.Min, bb.Max) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                       (g.ActiveId == 0 || g.ActiveId == iid || st.focused);
  const ImVec2 m = io.MousePos;
  const float lx = m.x - p0.x, ly = m.y - p0.y + st.scroll;

  // ---- drops: references (and names) dragged in from anywhere in the app ----
  st.dropShow = false;
  if (h.drop && !s.readOnly) {
    DropInfo di;
    if (ImGui::BeginDragDropTarget()) {
      di = h.drop(bb.Min, bb.Max, true);
      ImGui::EndDragDropTarget();
    } else {
      di = h.drop(bb.Min, bb.Max, false);  // the app's own drags carried here
    }
    if (di.show || di.deliver) {
      st.dropShow = true;
      st.dropAt = hit(st, lx, ly);
      if (st.dropAt.line >= 0 && st.dropAt.line < static_cast<int>(st.doc.lines.size()) && st.doc.lines[static_cast<size_t>(st.dropAt.line)].kind == Kind::Divider)
        st.dropAt.cell = 0;
    }
    if (di.deliver && (!di.refs.empty() || !di.text.empty())) {
      ImGui::FocusWindow(win);
      st.focused = true;
      st.caret = st.anchor = st.dropAt;
      breakBurst(st);
      std::string src = st.src;
      Pos at = st.dropAt;
      for (size_t i = 0; i < di.refs.size(); ++i) {
        const nt::Ref r = h.materialize ? h.materialize(di.refs[i]) : di.refs[i];
        nt::Edit e = nt::insertRef(src, at, r);
        e = nt::insertText(e.src, e.caret, " ");
        src = e.src;
        at = e.caret;
      }
      if (!di.text.empty()) {
        const nt::Edit e = nt::insertText(src, at, di.text);
        src = e.src;
        at = e.caret;
      }
      edit(st, nt::Edit{src, at}, di.refs.size() > 1 ? "Insert references in notes" : "Insert a reference in notes", 14);
      breakBurst(st);
      st.dropShow = false;
    }
  }

  // ---- focus ----
  if (st.focusRequest) {
    st.focused = true;
    st.focusRequest = false;
    ImGui::FocusWindow(win);
  }
  // another text field took the keyboard
  if (st.focused && g.ActiveId != 0 && g.ActiveId != iid && g.InputTextState.ID == g.ActiveId) st.focused = false;
  if (st.focused && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !hovered && !st.keepFocus) st.focused = false;
  if (st.focused && !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !st.keepFocus &&
      !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
    st.focused = false;

  // ---- scrolling ----
  const float maxScroll = std::max(0.0f, st.layout.height - size.y);
  if (hovered && io.MouseWheel != 0.0f) st.scroll -= io.MouseWheel * 3.0f * kLineBody * k;
  st.scroll = gl::clampSafe(st.scroll, 0.0f, maxScroll);

  // ---- mouse ----
  if (hovered) {
    Pos cp;
    const int chip = chipAt(st, lx, ly, &cp);
    const int box = checkboxAt(st, lx, ly, s);
    if (chip >= 0 || box >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    else ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    if (chip >= 0) {
      const nt::Ref& r = st.doc.refs[static_cast<size_t>(chip)];
      ChipView v;
      chipLabel(st, r, h, &v);
      if (!r.atomic && !st.dragging && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) pointLink(st, cp, ImVec2(p0.x, p0.y - st.scroll), false);
      if (!st.dragging) {
        if (!v.tip.empty() && r.atomic) ImGui::SetTooltip("%s", v.tip.c_str());
        if (h.hint) h.hint(r.atomic ? "Click to go there \xC2\xB7 double-click to open" : (mac ? "\xE2\x8C\x98-click to open the link" : "Ctrl+click to open the link"));
      }
    }
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      ImGui::FocusWindow(win);
      st.focused = true;
      const double t = now();
      const bool near = std::fabs(m.x - st.lastClickPos.x) < 4 && std::fabs(m.y - st.lastClickPos.y) < 4;
      st.clickCount = (t - st.lastClickT < io.MouseDoubleClickTime && near) ? st.clickCount + 1 : 1;
      st.lastClickT = t;
      st.lastClickPos = m;
      st.pressRef = -1;
      breakBurst(st);
      st.autoLine = -1;
      if (box >= 0 && !s.readOnly) {
        nt::Edit e{nt::toggleTask(st.src, box), st.caret};
        edit(st, e, "Tick a task in notes", 13);
        breakBurst(st);
      } else if (chip >= 0) {
        const nt::Ref& r = st.doc.refs[static_cast<size_t>(chip)];
        if (r.atomic || io.KeyCtrl || io.KeySuper) st.pressRef = chip;
        if (r.atomic) {
          st.caret = st.anchor = Pos{cp.line, cp.cell + 1};
          if (st.clickCount >= 2 && h.open) h.open(r, 2), st.pressRef = -1;
        }
        if (!r.atomic) {
          st.caret = hit(st, lx, ly);
          if (!io.KeyShift) st.anchor = st.caret;
          st.dragging = true;
        }
      } else {
        const Pos p = hit(st, lx, ly);
        if (st.clickCount == 2) {  // a word
          const nt::Line& ln = st.doc.lines[static_cast<size_t>(p.line)];
          int a = p.cell, b = p.cell;
          if (!ln.cells.empty()) {
            a = nt::wordLeft(st.doc, Pos{p.line, std::min<int>(p.cell + 1, static_cast<int>(ln.cells.size()))});
            b = nt::wordRight(st.doc, Pos{p.line, a});
          }
          st.anchor = Pos{p.line, a};
          st.caret = Pos{p.line, b};
        } else if (st.clickCount >= 3) {  // the line
          st.anchor = Pos{p.line, 0};
          st.caret = Pos{p.line, static_cast<int>(st.doc.lines[static_cast<size_t>(p.line)].cells.size())};
        } else {
          st.caret = p;
          if (!io.KeyShift) st.anchor = p;
        }
        st.dragging = true;
        st.wantX = -1;
      }
    }
  }
  if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    st.focused = true;
    ImGui::FocusWindow(win);
    Pos a0, b0;
    selection(st, a0, b0);
    const Pos p = hit(st, lx, ly);
    if (!hasSelection(st) || p < a0 || b0 < p) st.caret = st.anchor = p;  // a right-click outside the selection moves the caret
    ImGui::OpenPopup("##notectx");
  }
  if (st.dragging) {
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) {
        st.caret = hit(st, lx, ly);
        if (m.y < bb.Min.y) st.scroll = std::max(0.0f, st.scroll - 6.0f * k);
        if (m.y > bb.Max.y) st.scroll = std::min(maxScroll, st.scroll + 6.0f * k);
      }
    } else {
      st.dragging = false;
    }
  }
  if (st.pressRef >= 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
    const int r = st.pressRef;
    st.pressRef = -1;
    if (!ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left, 4.0f) && r < static_cast<int>(st.doc.refs.size()) && h.open)
      h.open(st.doc.refs[static_cast<size_t>(r)], 1);
  }

  // ---- keyboard ----
  if (st.focused) {
    ImGuiPlatformImeData& ime = g.PlatformImeData;
    ime.WantVisible = !s.readOnly;
    ime.WantTextInput = true;
    float cx, cy, ch;
    caretGeom(st, st.caret, &cx, &cy, &ch);
    ime.InputPos = ImVec2(p0.x + cx, p0.y + cy - st.scroll);
    ime.InputLineHeight = ch;
    ime.ViewportId = win->Viewport ? win->Viewport->ID : 0;

    const bool shift = io.KeyShift;
    const bool cmd = io.KeyCtrl;                       // Cmd on macOS (ImGui swaps), Ctrl elsewhere
    const bool word = mac ? io.KeyAlt : io.KeyCtrl;    // word moves
    auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, true); };
    auto sync = [&]() { buildLayout(st, size.x, s, h); };
    auto moveTo = [&](Pos p, bool keepX = false) {
      st.caret = nt::clampPos(st.doc, p);
      if (!shift) st.anchor = st.caret;
      if (!keepX) st.wantX = -1;
      st.scrollToCaret = true;
      breakBurst(st);
      st.autoLine = -1;
    };
    auto lineLen = [&](int l) { return static_cast<int>(st.doc.lines[static_cast<size_t>(l)].cells.size()); };
    const int nLines = static_cast<int>(st.doc.lines.size());
    Pos a, b;
    selection(st, a, b);
    const bool sel = hasSelection(st);

    auto vertical = [&](int dir, int rows) {
      sync();
      float x, y, hh;
      caretGeom(st, st.caret, &x, &y, &hh);
      if (st.wantX < 0) st.wantX = x;
      float ty = y + hh * 0.5f + static_cast<float>(dir * rows) * hh;
      Pos p;
      if (ty < 0) p = Pos{0, 0};
      else if (ty >= st.layout.height - s.padY * k) p = Pos{nLines - 1, lineLen(nLines - 1)};
      else p = hit(st, st.wantX, ty);
      moveTo(p, true);
    };

    sync();
    if (pressed(ImGuiKey_LeftArrow)) {
      if (sel && !shift) moveTo(a);
      else if (cmd && mac) moveTo(Pos{st.caret.line, st.layout.lines[static_cast<size_t>(st.caret.line)].rows[static_cast<size_t>(rowOfPos(st, st.caret))].c0});
      else if (word) moveTo(st.caret.cell == 0 && st.caret.line > 0 ? Pos{st.caret.line - 1, lineLen(st.caret.line - 1)} : Pos{st.caret.line, nt::wordLeft(st.doc, st.caret)});
      else if (st.caret.cell > 0) moveTo(Pos{st.caret.line, st.caret.cell - 1});
      else if (st.caret.line > 0) moveTo(Pos{st.caret.line - 1, lineLen(st.caret.line - 1)});
    }
    if (pressed(ImGuiKey_RightArrow)) {
      if (sel && !shift) moveTo(b);
      else if (cmd && mac) {
        const LLine& L = st.layout.lines[static_cast<size_t>(st.caret.line)];
        const LRow& R = L.rows[static_cast<size_t>(rowOfPos(st, st.caret))];
        const bool last = &R == &L.rows.back();
        moveTo(Pos{st.caret.line, last ? R.c1 : std::max(R.c0, R.c1 - 1)});
      } else if (word) moveTo(st.caret.cell >= lineLen(st.caret.line) && st.caret.line + 1 < nLines ? Pos{st.caret.line + 1, 0} : Pos{st.caret.line, nt::wordRight(st.doc, st.caret)});
      else if (st.caret.cell < lineLen(st.caret.line)) moveTo(Pos{st.caret.line, st.caret.cell + 1});
      else if (st.caret.line + 1 < nLines) moveTo(Pos{st.caret.line + 1, 0});
    }
    const bool menuKeys = st.menu == 1 || st.menu == 2;
    if (pressed(ImGuiKey_UpArrow) && !io.KeyAlt && !menuKeys) {
      if (cmd && mac) moveTo(Pos{0, 0});
      else vertical(-1, 1);
    }
    if (pressed(ImGuiKey_DownArrow) && !io.KeyAlt && !menuKeys) {
      if (cmd && mac) moveTo(Pos{nLines - 1, lineLen(nLines - 1)});
      else vertical(1, 1);
    }
    if (pressed(ImGuiKey_Home)) {
      if (cmd) moveTo(Pos{0, 0});
      else moveTo(Pos{st.caret.line, st.layout.lines[static_cast<size_t>(st.caret.line)].rows[static_cast<size_t>(rowOfPos(st, st.caret))].c0});
    }
    if (pressed(ImGuiKey_End)) {
      if (cmd) moveTo(Pos{nLines - 1, lineLen(nLines - 1)});
      else {
        const LLine& L = st.layout.lines[static_cast<size_t>(st.caret.line)];
        const LRow& R = L.rows[static_cast<size_t>(rowOfPos(st, st.caret))];
        moveTo(Pos{st.caret.line, &R == &L.rows.back() ? R.c1 : std::max(R.c0, R.c1 - 1)});
      }
    }
    const int pageRows = std::max(1, static_cast<int>(size.y / (kLineBody * k)) - 1);
    if (pressed(ImGuiKey_PageUp) && !io.KeyCtrl) {
      st.scroll = std::max(0.0f, st.scroll - static_cast<float>(pageRows) * kLineBody * k);
      vertical(-1, pageRows);
    }
    if (pressed(ImGuiKey_PageDown) && !io.KeyCtrl) {
      st.scroll = std::min(maxScroll, st.scroll + static_cast<float>(pageRows) * kLineBody * k);
      vertical(1, pageRows);
    }
    if (cmd && !shift && ImGui::IsKeyPressed(ImGuiKey_A, false)) {
      st.anchor = Pos{0, 0};
      st.caret = Pos{nLines - 1, lineLen(nLines - 1)};
    }
    // clipboard
    if (cmd && !shift && (ImGui::IsKeyPressed(ImGuiKey_C, false) || ImGui::IsKeyPressed(ImGuiKey_X, false)) && sel) {
      const std::string text = nt::copySource(st.src, a, b);
      ImGui::SetClipboardText(text.c_str());
      if (ImGui::IsKeyPressed(ImGuiKey_X, false) && !s.readOnly) edit(st, nt::erase(st.src, a, b), "Cut in notes", 14), breakBurst(st);
    }
    if (cmd && shift && ImGui::IsKeyPressed(ImGuiKey_C, false) && sel) {  // copy as plain text
      const std::string text = nt::copyPlain(st.src, a, b);
      ImGui::SetClipboardText(text.c_str());
    }
    if (!s.readOnly) {
      if (cmd && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
        if (const char* clip = ImGui::GetClipboardText(); clip && *clip) {
          std::string text = clip;
          text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
          if (shift) {  // paste as plain text: escape the marks
            std::string esc;
            for (char c : text) {
              if (std::strchr("*~=`[]\\", c)) esc += '\\';
              esc += c;
            }
            text = esc;
          }
          insert(st, text, "Paste in notes");
        }
      }
      if (cmd && ImGui::IsKeyPressed(ImGuiKey_Z, false) && h.undo) {
        breakBurst(st);
        h.undo(shift);
      }
      if (cmd && !mac && ImGui::IsKeyPressed(ImGuiKey_Y, false) && h.undo) {
        breakBurst(st);
        h.undo(true);
      }
      // typing
      if (!cmd && !io.InputQueueCharacters.empty()) {
        std::string typed;
        for (ImWchar c : io.InputQueueCharacters) {
          if (c == '\n' || c == '\r' || c == '\t' || c < 0x20 || c == 0x7F) continue;
          typed += nt::utf8(c);
        }
        if (!typed.empty()) {
          std::string src = st.src;
          Pos at = st.caret;
          if (sel) {
            const nt::Edit e = nt::erase(src, a, b);
            src = e.src;
            at = e.caret;
            breakBurst(st);
          }
          const Kind before = st.doc.lines[static_cast<size_t>(std::min<int>(at.line, nLines - 1))].kind;
          nt::Edit e = nt::insertText(src, at, typed);
          const bool wordEnd = typed == " ";
          edit(st, e, "Type in notes", wordEnd ? 2 : 1);
          if (wordEnd) breakBurst(st);  // a word is one undo step
          Kind after = st.doc.lines[static_cast<size_t>(st.caret.line)].kind;
          // "[ ] " / "[] " / "[x] " typed at the start of a list item's text: the item becomes a task
          if (typed.find(' ') != std::string::npos && at.line == st.caret.line && (after == Kind::Bullet || after == Kind::Number)) {
            const std::string pl = nt::plainLine(st.doc, st.caret.line);
            int n = pl.rfind("[ ] ", 0) == 0 || pl.rfind("[x] ", 0) == 0 || pl.rfind("[X] ", 0) == 0 ? 4 : pl.rfind("[] ", 0) == 0 ? 3 : 0;
            if (n > 0 && at.cell < n && st.caret.cell >= n) {
              const int line = st.caret.line;
              const bool ticked = pl[1] == 'x' || pl[1] == 'X';
              nt::Edit e2 = nt::erase(st.src, Pos{line, 0}, Pos{line, n});
              e2 = nt::setKind(e2.src, line, line, Kind::Task);
              if (ticked) e2.src = nt::toggleTask(e2.src, line);
              e2.caret = Pos{line, st.caret.cell - n};
              edit(st, e2, "Type in notes", 2);
              after = Kind::Task;
            }
          }
          if (after == Kind::Task && before != Kind::Task && at.line == st.caret.line) {  // "- [ ] " typed on a list item: a plain task
            const nt::Line& tl = st.doc.lines[static_cast<size_t>(st.caret.line)];
            const std::string_view pre = std::string_view(st.src).substr(tl.s0, tl.b0 - tl.s0);
            if (!pre.empty() && pre.find('[') != 0 && pre.find_first_not_of(' ') != std::string_view::npos && pre[pre.find_first_not_of(' ')] != '[') {
              const Pos c0 = st.caret;
              nt::Edit e2 = nt::setKind(st.src, c0.line, c0.line, Kind::Task);
              e2.caret = c0;
              edit(st, e2, "Type in notes", 2);
            }
          }
          st.autoLine = (after != before && after != Kind::Para) ? st.caret.line : -1;
          // a typed "/" at a line start or after a space opens the insert menu; "@" the mention picker
          if ((typed == "/" || typed == "@") && st.menu == 0 && at.line == st.caret.line) {
            const nt::Line& tl = st.doc.lines[static_cast<size_t>(st.caret.line)];
            const int c0 = st.caret.cell - 1;
            const bool start = c0 <= 0 || (c0 - 1 < static_cast<int>(tl.cells.size()) && nt::isSpaceCp(tl.cells[static_cast<size_t>(c0 - 1)].cp));
            if (start && c0 >= 0) {
              st.menu = typed == "/" ? 1 : 2;
              st.menuFromTyping = true;
              st.menuAt = Pos{st.caret.line, c0};
              st.menuSel = 0;
            }
          }
        }
        io.InputQueueCharacters.resize(0);
      }
      if ((pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter)) && !menuKeys) {
        if (!cmd) {
          std::string src = st.src;
          Pos at = st.caret;
          if (sel) {
            const nt::Edit e = nt::erase(src, a, b);
            src = e.src;
            at = e.caret;
          }
          // "---" then Enter: a divider
          const nt::Line& ln = st.doc.lines[static_cast<size_t>(at.line)];
          if (!sel && ln.kind == Kind::Para && nt::plainLine(st.doc, at.line) == "---" && at.cell == 3) {
            edit(st, nt::setKind(src, at.line, at.line, Kind::Divider), "Divider in notes", 15);
            edit(st, nt::newline(st.src, Pos{at.line, 0}), "Divider in notes", 15);
            st.caret = st.anchor = Pos{std::min(at.line + 1, static_cast<int>(st.doc.lines.size()) - 1), 0};
          } else {
            edit(st, nt::newline(src, at), "New line in notes", 3);
          }
          breakBurst(st);
          st.autoLine = -1;
        }
      }
      if (pressed(ImGuiKey_Backspace)) {
        if (sel) {
          edit(st, nt::erase(st.src, a, b), "Delete in notes", 4);
        } else if (word && st.caret.cell > 0) {
          edit(st, nt::erase(st.src, Pos{st.caret.line, nt::wordLeft(st.doc, st.caret)}, st.caret), "Delete in notes", 4);
        } else if (cmd && mac && st.caret.cell > 0) {
          edit(st, nt::erase(st.src, Pos{st.caret.line, 0}, st.caret), "Delete in notes", 4);
        } else {
          const bool literal = st.autoLine == st.caret.line && st.caret.cell == 0;
          edit(st, nt::backspace(st.src, st.caret, literal), "Delete in notes", 4);
        }
        st.autoLine = -1;
      }
      if (pressed(ImGuiKey_Delete)) {
        if (sel) edit(st, nt::erase(st.src, a, b), "Delete in notes", 4);
        else if (word) edit(st, nt::erase(st.src, st.caret, Pos{st.caret.line, nt::wordRight(st.doc, st.caret)}), "Delete in notes", 4);
        else edit(st, nt::deleteForward(st.src, st.caret), "Delete in notes", 4);
        st.autoLine = -1;
      }
      if (ImGui::IsKeyPressed(ImGuiKey_Tab, true)) {
        const nt::Line& ln = st.doc.lines[static_cast<size_t>(st.caret.line)];
        if (isList(ln.kind) || sel) {
          const Pos c0 = st.caret, a0 = st.anchor;
          edit(st, nt::indent(st.src, a.line, b.line, shift ? -1 : 1), shift ? "Outdent in notes" : "Indent in notes", 16);
          st.caret = nt::clampPos(st.doc, c0);
          st.anchor = nt::clampPos(st.doc, a0);
          breakBurst(st);
        } else if (!shift) {
          edit(st, nt::insertText(st.src, st.caret, "  "), "Type in notes", 1);
        }
      }
      if (io.KeyAlt && !cmd && (pressed(ImGuiKey_UpArrow) || pressed(ImGuiKey_DownArrow))) {
        const int dir = ImGui::IsKeyPressed(ImGuiKey_UpArrow) ? -1 : 1;
        const Pos c0 = st.caret, a0 = st.anchor;
        const int before = static_cast<int>(st.doc.lines.size());
        const nt::Edit e = nt::moveLines(st.src, a.line, b.line, dir);
        if (e.src != st.src) {
          edit(st, e, "Move lines in notes", 17);
          if (static_cast<int>(st.doc.lines.size()) == before) {
            st.caret = nt::clampPos(st.doc, Pos{c0.line + dir, c0.cell});
            st.anchor = nt::clampPos(st.doc, Pos{a0.line + dir, a0.cell});
          }
          breakBurst(st);
        }
      }
    } else {
      io.InputQueueCharacters.resize(0);
    }
    if (!s.readOnly) {
      static const Cmd kKeyed[] = {Cmd::Bold, Cmd::Italic, Cmd::Strike, Cmd::Code, Cmd::Highlight, Cmd::Link, Cmd::Mention, Cmd::Time, Cmd::Text,
                                   Cmd::Heading, Cmd::Subheading, Cmd::Bullets, Cmd::Numbered, Cmd::Checklist, Cmd::Tick, Cmd::Clear, Cmd::Insert};
      for (Cmd c : kKeyed)
        if (keys::pressedInText(cmdKeyId(c))) {
          io.InputQueueCharacters.resize(0);
          run(st, c, h);
          break;
        }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && st.menu == 0) {
      if (sel) st.anchor = st.caret;
      else st.focused = false;
    }
  }

  buildLayout(st, size.x, s, h);  // after this frame's edits
  // ---- keep the caret in view ----
  if (st.scrollToCaret && !st.layout.lines.empty()) {
    float x, y, hh;
    caretGeom(st, st.caret, &x, &y, &hh);
    if (y < st.scroll) st.scroll = y;
    if (y + hh > st.scroll + size.y) st.scroll = y + hh - size.y;
    st.scroll = gl::clampSafe(st.scroll, 0.0f, std::max(0.0f, st.layout.height - size.y));
    st.scrollToCaret = false;
  }

  st.pageMin = bb.Min;
  st.pageMax = bb.Max;
  // ---- draw ----
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->PushClipRect(bb.Min, bb.Max, true);
  const ImVec2 o(p0.x, p0.y - st.scroll);
  const bool dark = P.dark;
  auto hlCol = [&](nt::Hl hl) {
    namespace ro = theme::role;
    const uint32_t r = hl == nt::Hl::Green ? ro::kPlay : hl == nt::Hl::Blue ? ro::kSlice : hl == nt::Hl::Pink ? ro::kMute : ro::kDraw;
    return theme::litRole(r, dark ? 0.26f : 0.34f);
  };
  const ImU32 ink = P.text, faint = P.textFaint, dim = P.textDim;
  const ImU32 linkCol = theme::litRole(theme::role::kGraph);
  const ImU32 selCol = theme::litRole(theme::role::kSlice, dark ? 0.30f : 0.28f);
  Pos sa, sb;
  selection(st, sa, sb);
  const bool anySel = hasSelection(st);

  if (st.doc.lines.size() == 1 && st.doc.lines[0].cells.empty() && s.placeholder) {
    const LLine& L = st.layout.lines[0];
    dl->AddText(s.regular, s.body * k, ImVec2(o.x + L.x0, o.y + L.y + (L.rows[0].h - s.body * k) * 0.5f), faint, s.placeholder);
  }

  for (size_t li = 0; li < st.layout.lines.size(); ++li) {
    const LLine& L = st.layout.lines[li];
    if (o.y + L.y > bb.Max.y || o.y + L.y + L.h < bb.Min.y) continue;
    if (li >= st.doc.lines.size() || st.doc.lines[li].cells.size() != L.cells.size()) continue;  // (never: laid out this frame)
    const nt::Line& ln = st.doc.lines[li];
    const float fs = fontSize(ln.kind, s) * k;
    const bool done = ln.kind == Kind::Task && ln.checked;
    const ImU32 lineInk = done ? faint : (ln.kind == Kind::H1 || ln.kind == Kind::H2) ? ink : ink;
    const float rowH = L.rows[0].h;
    // block decorations
    if (ln.kind == Kind::Divider) {
      const float yy = std::round(o.y + L.y + L.h * 0.5f);
      dl->AddLine(ImVec2(o.x + s.padX * k, yy), ImVec2(o.x + size.x - s.padX * k, yy), P.lineStrong, std::max(1.0f, k));
    }
    if (ln.kind == Kind::CodeLine) {
      dl->AddRectFilled(ImVec2(o.x + s.padX * k, o.y + L.y + 1.0f * k), ImVec2(o.x + size.x - s.padX * k, o.y + L.y + L.h - 1.0f * k),
                        theme::withAlpha(P.ink, dark ? 0.0f : 0.0f) | (dark ? IM_COL32(0, 0, 0, 70) : IM_COL32(0, 0, 0, 18)), 3.0f * k);
    }
    if (isList(ln.kind)) {
      const float mx = o.x + L.x0 - kIndentCol * k;
      const float cy = o.y + L.y + rowH * 0.5f;
      if (ln.kind == Kind::Bullet) {
        const float r = 2.5f * k;
        if (ln.indent % 2 == 0) dl->AddCircleFilled(ImVec2(mx + 7.0f * k, cy), r, dim);
        else dl->AddCircle(ImVec2(mx + 7.0f * k, cy), r, dim, 0, std::max(1.0f, 1.2f * k));
      } else if (ln.kind == Kind::Number) {
        char nb[16];
        std::snprintf(nb, sizeof nb, "%d.", nt::displayNumber(st.doc, static_cast<int>(li)));
        const ImVec2 tsz = s.regular->CalcTextSizeA(s.body * k, FLT_MAX, 0, nb);
        dl->AddText(s.regular, s.body * k, ImVec2(mx + 16.0f * k - tsz.x, cy - s.body * k * 0.5f), dim, nb);
      } else {
        const float bs = 14.0f * k;
        checkboxGlyph(dl, ImVec2(std::round(mx + 1.0f * k), std::round(cy - bs * 0.5f)), k, ln.checked, checkboxAt(st, lx, ly, s) == static_cast<int>(li) && hovered);
      }
    }
    // selection
    if (anySel && static_cast<int>(li) >= sa.line && static_cast<int>(li) <= sb.line) {
      const int c0 = static_cast<int>(li) == sa.line ? sa.cell : 0;
      const int c1 = static_cast<int>(li) == sb.line ? sb.cell : static_cast<int>(ln.cells.size());
      for (const LRow& R : L.rows) {
        const int r0 = std::max(c0, R.c0), r1 = std::min(c1, R.c1);
        float x0 = -1, x1 = -1;
        if (r0 < r1) {
          x0 = L.cells[static_cast<size_t>(r0)].x;
          x1 = L.cells[static_cast<size_t>(r1 - 1)].x + L.cells[static_cast<size_t>(r1 - 1)].w;
        }
        const bool eol = static_cast<int>(li) < sb.line && &R == &L.rows.back();
        if (eol) {  // the line break is selected too
          if (x0 < 0) x0 = R.c1 > R.c0 ? L.cells[static_cast<size_t>(R.c1 - 1)].x + L.cells[static_cast<size_t>(R.c1 - 1)].w : L.x0;
          if (x1 < 0) x1 = x0;
          x1 += 5.0f * k;
        }
        if (x0 >= 0 && x1 > x0) dl->AddRectFilled(ImVec2(o.x + x0, o.y + R.y + 2.0f * k), ImVec2(o.x + x1, o.y + R.y + R.h - 2.0f * k), selCol, 2.0f * k);
      }
    }
    // runs
    size_t i = 0;
    while (i < ln.cells.size()) {
      const nt::Cell& c = ln.cells[i];
      const LCell& lc = L.cells[i];
      const LRow& R = L.rows[static_cast<size_t>(lc.row)];
      const nt::Ref* r = refOf(st, c);
      if (r && r->atomic) {  // chip
        ChipView v;
        const std::string lab = chipLabel(st, *r, h, &v);
        const uint32_t role = roleOf(r->kind);
        const ImU32 col = v.colour ? v.colour : role ? theme::litRole(role) : dim;
        const float ch = kChipH * k;
        const ImVec2 q0(std::round(o.x + lc.x + 1.0f * k), std::round(o.y + R.y + (R.h - ch) * 0.5f));
        const ImVec2 q1(std::round(q0.x + lc.w - 2.0f * k), q0.y + ch);
        const bool hov = hovered && m.x >= q0.x && m.x < q1.x && m.y >= q0.y && m.y < q1.y;
        dl->AddRectFilled(q0, q1, theme::withAlpha(col, v.gone ? 0.08f : hov ? 0.30f : 0.18f), ch * 0.5f);
        dl->AddRect(q0, q1, theme::withAlpha(col, v.gone ? 0.35f : 0.75f), ch * 0.5f, 0, std::max(1.0f, k));
        const ImVec2 dc(q0.x + (kChipPadL + kChipDot * 0.5f) * k, (q0.y + q1.y) * 0.5f);
        if (r->kind == nt::RefKind::Time) {
          const float t = 3.6f * k;
          dl->AddTriangleFilled(ImVec2(dc.x - t * 0.6f, dc.y - t), ImVec2(dc.x - t * 0.6f, dc.y + t), ImVec2(dc.x + t, dc.y), col);
        } else if (v.gone) {
          dl->AddCircle(dc, 3.2f * k, col, 0, std::max(1.0f, k));
        } else {
          dl->AddCircleFilled(dc, 3.2f * k, col);
        }
        ImFont* f = s.bold ? s.bold : s.regular;
        const float fsz = s.body * 0.92f * k;
        const ImVec2 tp(q0.x + (kChipPadL + kChipDot + kChipGap) * k, std::round((q0.y + q1.y) * 0.5f - fsz * 0.5f));
        dl->AddText(f, fsz, tp, v.gone ? faint : ink, lab.c_str());
        if (v.gone) {
          const float tw = f->CalcTextSizeA(fsz, FLT_MAX, 0, lab.c_str()).x;
          dl->AddLine(ImVec2(tp.x, tp.y + fsz * 0.55f), ImVec2(tp.x + tw, tp.y + fsz * 0.55f), faint, std::max(1.0f, k));
        }
        ++i;
        continue;
      }
      if (c.cp > 0xFFFF) {  // emoji and other astral characters: the fonts have none (16-bit glyph index); a neutral box
        const float bs = std::round(fontSize(ln.kind, s) * k * 0.82f);
        const ImVec2 q0(std::round(o.x + lc.x + (lc.w - bs) * 0.5f), std::round(o.y + R.y + (R.h - bs) * 0.5f));
        if (c.marks & nt::kHighlight) dl->AddRectFilled(ImVec2(o.x + lc.x, o.y + R.y + 3.0f * k), ImVec2(o.x + lc.x + lc.w, o.y + R.y + R.h - 3.0f * k), hlCol(c.hl), 2.0f * k);
        dl->AddRect(q0, ImVec2(q0.x + bs, q0.y + bs), theme::withAlpha(dim, 0.8f), 3.0f * k, 0, std::max(1.0f, k));
        dl->AddCircleFilled(ImVec2(q0.x + bs * 0.5f, q0.y + bs * 0.5f), std::max(1.0f, bs * 0.12f), theme::withAlpha(dim, 0.8f));
        ++i;
        continue;
      }
      // a run: same row, marks, highlight and reference
      size_t j = i + 1;
      while (j < ln.cells.size() && L.cells[j].row == lc.row && ln.cells[j].marks == c.marks && ln.cells[j].hl == c.hl && ln.cells[j].ref == c.ref &&
             ln.cells[j].cp <= 0xFFFF && !(refOf(st, ln.cells[j]) && refOf(st, ln.cells[j])->atomic))
        ++j;
      std::string text;
      for (size_t q = i; q < j; ++q) text += nt::utf8(ln.cells[q].cp);
      const float x0 = o.x + L.cells[i].x, x1 = o.x + L.cells[j - 1].x + L.cells[j - 1].w;
      const float ty = std::round(o.y + R.y + (R.h - fs) * 0.5f);
      if (c.marks & nt::kHighlight) dl->AddRectFilled(ImVec2(x0 - 1.0f * k, o.y + R.y + 3.0f * k), ImVec2(x1 + 1.0f * k, o.y + R.y + R.h - 3.0f * k), hlCol(c.hl), 2.0f * k);
      if ((c.marks & nt::kCode) && ln.kind != Kind::CodeLine)
        dl->AddRectFilled(ImVec2(x0 - 2.0f * k, o.y + R.y + 3.0f * k), ImVec2(x1 + 2.0f * k, o.y + R.y + R.h - 3.0f * k),
                          dark ? IM_COL32(255, 255, 255, 18) : IM_COL32(0, 0, 0, 16), 3.0f * k);
      bool shear = false;
      ImFont* f = cellFont(s, ln.kind, c.marks, &shear);
      ImU32 col = r ? linkCol : lineInk;
      if (ln.kind == Kind::CodeLine || (c.marks & nt::kCode)) col = done ? faint : ink;
      const int v0 = dl->VtxBuffer.Size;
      dl->AddText(f, fs, ImVec2(x0, ty), col, text.c_str());
      if (shear) {
        const float base = ty + fs * 0.8f;
        for (int q = v0; q < dl->VtxBuffer.Size; ++q) dl->VtxBuffer[q].pos.x += (base - dl->VtxBuffer[q].pos.y) * kShear;
      }
      if ((c.marks & nt::kStrike) || done) {
        const float sy = std::round(ty + fs * 0.55f) + 0.5f;
        dl->AddLine(ImVec2(x0, sy), ImVec2(x1, sy), done && !(c.marks & nt::kStrike) ? faint : col, std::max(1.0f, k));
      }
      if (r) {
        const float uy = std::round(ty + fs * 1.05f) + 0.5f;
        dl->AddLine(ImVec2(x0, uy), ImVec2(x1, uy), theme::withAlpha(linkCol, 0.6f), std::max(1.0f, k));
      }
      i = j;
    }
  }
  // caret
  if (st.focused && !st.layout.lines.empty()) {
    float x, y, hh;
    caretGeom(st, st.caret, &x, &y, &hh);
    st.caretScreen = ImVec2(o.x + x, o.y + y);
    st.caretH = hh;
    if (!hasSelection(st) && st.menu == 0 && st.caret.cell > 0) pointLink(st, Pos{st.caret.line, st.caret.cell - 1}, o, true);
    const bool blinkOn = !io.ConfigInputTextCursorBlink || std::fmod(static_cast<float>(now() - st.lastEditT), 1.2f) < 0.8f || ImGui::IsMouseDown(0);
    if (blinkOn) dl->AddRectFilled(ImVec2(std::round(o.x + x - 1.0f * k), o.y + y + 4.0f * k), ImVec2(std::round(o.x + x - 1.0f * k) + std::max(2.0f, 2.0f * k), o.y + y + hh - 4.0f * k), P.hot);
  }
  if (st.dropShow && !st.layout.lines.empty()) {
    float x, y, hh;
    caretGeom(st, st.dropAt, &x, &y, &hh);
    dl->AddRectFilled(ImVec2(std::round(o.x + x - 1.0f * k), o.y + y + 2.0f * k), ImVec2(std::round(o.x + x - 1.0f * k) + std::max(2.0f, 2.0f * k), o.y + y + hh - 2.0f * k), P.hot);
    dl->AddCircleFilled(ImVec2(std::round(o.x + x), o.y + y + 2.0f * k), 3.0f * k, P.hot);
  }
  dl->PopClipRect();
  // scrollbar
  if (st.layout.height > size.y + 1.0f) {
    const float th = std::max(24.0f * k, size.y * size.y / st.layout.height);
    const float ty = bb.Min.y + (size.y - th) * (st.scroll / std::max(1.0f, st.layout.height - size.y));
    dl->AddRectFilled(ImVec2(bb.Max.x - 5.0f * k, ty + 2.0f * k), ImVec2(bb.Max.x - 2.0f * k, ty + th - 2.0f * k), theme::withAlpha(P.textFaint, 0.6f), 2.0f * k);
  }
  // ---- right-click menu ----
  if (ImGui::BeginPopup("##notectx")) {
    Pos a, b;
    selection(st, a, b);
    const bool sel = hasSelection(st);
    auto shortcut = [](Cmd c) { return keys::label(cmdKeyId(c)); };
    if (ImGui::MenuItem(i18n::tr(C_("clipboard", "Cut")), keys::shownText("Ctrl+X"), false, sel && !s.readOnly)) {
      ImGui::SetClipboardText(nt::copySource(st.src, a, b).c_str());
      edit(st, nt::erase(st.src, a, b), "Cut in notes", 14);
      breakBurst(st);
    }
    if (ImGui::MenuItem(i18n::tr("Copy"), keys::shownText("Ctrl+C"), false, sel)) ImGui::SetClipboardText(nt::copySource(st.src, a, b).c_str());
    if (ImGui::MenuItem(i18n::tr("Copy as plain text"), keys::shownText("Ctrl+Shift+C"), false, sel)) ImGui::SetClipboardText(nt::copyPlain(st.src, a, b).c_str());
    const char* clip = ImGui::GetClipboardText();
    if (ImGui::MenuItem(i18n::tr("Paste"), keys::shownText("Ctrl+V"), false, clip && *clip && !s.readOnly)) {
      std::string text = clip;
      text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
      insert(st, text, "Paste in notes");
    }
    if (!s.readOnly) {
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Bold"), shortcut(Cmd::Bold), isOn(st, Cmd::Bold))) run(st, Cmd::Bold, h);
      if (ImGui::MenuItem(i18n::tr("Italic"), shortcut(Cmd::Italic), isOn(st, Cmd::Italic))) run(st, Cmd::Italic, h);
      if (ImGui::MenuItem(i18n::tr("Strikethrough"), shortcut(Cmd::Strike), isOn(st, Cmd::Strike))) run(st, Cmd::Strike, h);
      if (ImGui::MenuItem(i18n::tr("Code"), shortcut(Cmd::Code), isOn(st, Cmd::Code))) run(st, Cmd::Code, h);
      if (ImGui::BeginMenu(i18n::tr("Highlight"))) {
        static const nt::Hl kHl[] = {nt::Hl::Amber, nt::Hl::Green, nt::Hl::Blue, nt::Hl::Pink, nt::Hl::None};
        static const char* kNames[] = {N_("Amber"), N_("Green"), N_("Blue"), N_("Pink"), N_("None")};
        for (int i = 0; i < 5; ++i)
          if (ImGui::MenuItem(i18n::tr(kNames[i]))) {
            if (kHl[i] != nt::Hl::None) st.lastHl = kHl[i];
            if (sel) applySrc(st, nt::setHighlight(st.src, a, b, kHl[i]), "Highlight in notes");
          }
        ImGui::EndMenu();
      }
      if (ImGui::MenuItem(i18n::tr("Link..."), shortcut(Cmd::Link))) run(st, Cmd::Link, h);
      if (ImGui::BeginMenu(i18n::tr("Turn into"))) {
        static const Cmd kBlocks[] = {Cmd::Text, Cmd::Heading, Cmd::Subheading, Cmd::Bullets, Cmd::Numbered, Cmd::Checklist, Cmd::CodeBlock};
        static const char* kNames[] = {N_("Text"), N_("Heading"), N_("Subheading"), N_("Bullet list"), N_("Numbered list"), N_("Checklist"), N_("Code")};
        for (int i = 0; i < 7; ++i)
          if (ImGui::MenuItem(i18n::tr(kNames[i]), shortcut(kBlocks[i]), isOn(st, kBlocks[i]))) run(st, kBlocks[i], h);
        ImGui::EndMenu();
      }
      if (st.doc.lines[static_cast<size_t>(st.caret.line)].kind == Kind::Task &&
          ImGui::MenuItem(st.doc.lines[static_cast<size_t>(st.caret.line)].checked ? i18n::tr("Untick") : i18n::tr(C_("checkbox", "Tick")), shortcut(Cmd::Tick)))
        run(st, Cmd::Tick, h);
      if (ImGui::MenuItem(i18n::tr("Clear formatting"), shortcut(Cmd::Clear), false, sel)) run(st, Cmd::Clear, h);
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Insert..."), shortcut(Cmd::Insert))) run(st, Cmd::Insert, h);
    }
    ImGui::EndPopup();
  }
  return st.changed || pending;
}

// ================================================================ commands, toolbar, menus (c)
const char* cmdKeyId(Cmd c) {
  switch (c) {
    case Cmd::Bold: return "notes.bold";
    case Cmd::Italic: return "notes.italic";
    case Cmd::Strike: return "notes.strike";
    case Cmd::Code: return "notes.code";
    case Cmd::Highlight: return "notes.highlight";
    case Cmd::Link: return "notes.link";
    case Cmd::Mention: return "notes.mention";
    case Cmd::Time: return "notes.time";
    case Cmd::Text: return "notes.text";
    case Cmd::Heading: return "notes.heading";
    case Cmd::Subheading: return "notes.subheading";
    case Cmd::Bullets: return "notes.bullets";
    case Cmd::Numbered: return "notes.numbered";
    case Cmd::Checklist: return "notes.checklist";
    case Cmd::Tick: return "notes.tick";
    case Cmd::Clear: return "notes.clear";
    case Cmd::Insert: return "notes.insert";
    default: return "";
  }
}

namespace {
uint8_t markOf(Cmd c) {
  return c == Cmd::Bold ? nt::kBold : c == Cmd::Italic ? nt::kItalic : c == Cmd::Strike ? nt::kStrike : c == Cmd::Code ? nt::kCode : 0;
}
Kind kindOf(Cmd c) {
  switch (c) {
    case Cmd::Heading: return Kind::H1;
    case Cmd::Subheading: return Kind::H2;
    case Cmd::Bullets: return Kind::Bullet;
    case Cmd::Numbered: return Kind::Number;
    case Cmd::Checklist: return Kind::Task;
    case Cmd::CodeBlock: return Kind::CodeLine;
    case Cmd::Divider: return Kind::Divider;
    default: return Kind::Para;
  }
}
bool isBlock(Cmd c) {
  return c == Cmd::Text || c == Cmd::Heading || c == Cmd::Subheading || c == Cmd::Bullets || c == Cmd::Numbered || c == Cmd::Checklist ||
         c == Cmd::CodeBlock || c == Cmd::Divider;
}
// The range a mark command acts on: the selection, else the word around the caret.
bool markRange(const State& st, Pos& a, Pos& b) {
  selection(st, a, b);
  if (a != b) return true;
  const nt::Line& ln = st.doc.lines[static_cast<size_t>(st.caret.line)];
  const int n = static_cast<int>(ln.cells.size());
  int l = st.caret.cell, r = st.caret.cell;
  while (l > 0 && !nt::isSpaceCp(ln.cells[static_cast<size_t>(l - 1)].cp) && ln.cells[static_cast<size_t>(l - 1)].ref < 0) --l;
  while (r < n && !nt::isSpaceCp(ln.cells[static_cast<size_t>(r)].cp) && ln.cells[static_cast<size_t>(r)].ref < 0) ++r;
  a = Pos{st.caret.line, l};
  b = Pos{st.caret.line, r};
  return l < r;
}
}  // namespace

bool isOn(const State& st, Cmd c) {
  if (st.doc.lines.empty()) return false;
  if (const uint8_t m = markOf(c)) {
    Pos a, b;
    selection(st, a, b);
    if (a == b && a.cell == 0) return false;
    return nt::hasMark(st.doc, a, b, m);
  }
  if (c == Cmd::Highlight) {
    Pos a, b;
    selection(st, a, b);
    return !(a == b && a.cell == 0) && nt::hasMark(st.doc, a, b, nt::kHighlight);
  }
  if (isBlock(c)) return st.doc.lines[static_cast<size_t>(gl::clampSafe(st.caret.line, 0, static_cast<int>(st.doc.lines.size()) - 1))].kind == kindOf(c);
  return false;
}

bool run(State& st, Cmd c, const Host& h) {
  reparse(st);
  if (st.doc.lines.empty()) return false;
  Pos a, b;
  selection(st, a, b);
  st.focusRequest = true;
  if (const uint8_t m = markOf(c)) {
    if (!markRange(st, a, b)) {
      if (h.hint) h.hint(i18n::tr("Select some text first"));
      return false;
    }
    const bool on = !nt::hasMark(st.doc, a, b, m);
    const Pos c0 = st.caret, a0 = st.anchor;
    applySrc(st, nt::setMark(st.src, a, b, m, on), on ? "Format in notes" : "Remove formatting in notes");
    st.caret = nt::clampPos(st.doc, c0);
    st.anchor = nt::clampPos(st.doc, a0);
    return true;
  }
  switch (c) {
    case Cmd::Highlight: {
      if (!markRange(st, a, b)) return false;
      const bool on = !nt::hasMark(st.doc, a, b, nt::kHighlight);
      const Pos c0 = st.caret, a0 = st.anchor;
      applySrc(st, nt::setHighlight(st.src, a, b, on ? st.lastHl : nt::Hl::None), "Highlight in notes");
      st.caret = nt::clampPos(st.doc, c0);
      st.anchor = nt::clampPos(st.doc, a0);
      return true;
    }
    case Cmd::Clear: {
      if (a == b) return false;
      const Pos c0 = st.caret, a0 = st.anchor;
      applySrc(st, nt::clearFormatting(st.src, a, b), "Clear formatting in notes");
      st.caret = nt::clampPos(st.doc, c0);
      st.anchor = nt::clampPos(st.doc, a0);
      return true;
    }
    case Cmd::Tick:
      if (st.doc.lines[static_cast<size_t>(st.caret.line)].kind != Kind::Task) return false;
      applySrc(st, nt::toggleTask(st.src, st.caret.line), "Tick a task in notes");
      return true;
    case Cmd::Time:
      if (!h.timeNow) return false;
      insertRef(st, h.timeNow(), "Insert a time stamp in notes");
      return true;
    case Cmd::Insert:
      st.menu = 1;
      st.menuFromTyping = false;
      st.menuSel = 0;
      return true;
    case Cmd::Mention:
      st.menu = 2;
      st.menuFromTyping = false;
      st.menuSel = 0;
      return true;
    case Cmd::Link:
      st.menu = 3;
      st.linkEditing = false;
      {
        const std::string lab = a != b ? nt::copyPlain(st.src, a, b) : std::string();
        std::snprintf(st.linkLabel, sizeof st.linkLabel, "%s", lab.c_str());
        st.linkUrl[0] = 0;
      }
      st.linkFocus = true;
      return true;
    case Cmd::Divider: {
      nt::Edit e = nt::newline(st.src, Pos{st.caret.line, static_cast<int>(st.doc.lines[static_cast<size_t>(st.caret.line)].cells.size())});
      e = nt::insertText(e.src, e.caret, "---");
      const int l = e.caret.line;
      e = nt::newline(e.src, e.caret);
      st.src = e.src;
      reparse(st);
      apply(st, nt::Edit{st.src, Pos{std::min(l + 1, static_cast<int>(st.doc.lines.size()) - 1), 0}}, "Divider in notes");
      st.changed = true;
      return true;
    }
    default:
      break;
  }
  if (isBlock(c)) {
    const Kind k = kindOf(c);
    const Kind now = st.doc.lines[static_cast<size_t>(a.line)].kind;
    const Pos c0 = st.caret, a0 = st.anchor;
    nt::Edit e = nt::setKind(st.src, a.line, b.line, now == k && k != Kind::Para ? Kind::Para : k);  // a second press turns it back into text
    apply(st, e, "Change the line type in notes");
    st.caret = nt::clampPos(st.doc, c0);
    st.anchor = nt::clampPos(st.doc, a0);
    return true;
  }
  return false;
}

namespace {
// Draws the SVG named in a GL_ICON_LABEL ("\x1b<name>\x1f<text>") centred at c, `px` square.
void svgIcon(ImDrawList* dl, const char* label, ImVec2 c, float px, ImU32 col) {
  if (!label || label[0] != '\x1b') return;
  const char* e = std::strchr(label, '\x1f');
  const std::string name(label + 1, e ? static_cast<size_t>(e - label - 1) : std::strlen(label + 1));
  icons::draw(dl, name.c_str(), c, px, col);
}
// A toolbar button: an icon face on the grid, lit while `on`.
// K-544 (batch 4): a cell of a toolbar group; the group is one track (the caller draws it) and the cell's face sits
// inside it, 2 px from the track's ends and 1 px from a joint (`first`/`last`); the buttons were loose boxes 4 px apart.
bool toolButton(const char* id, ImVec2 p0, ImVec2 p1, const char* icon, bool on, const char* hint, const Host& h, bool first, bool last, float k) {
  ImGui::SetCursorScreenPos(p0);
  const bool click = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  if (a11ytree::collecting()) {
    a11ytree::node(a11y::Role::Button, a11y::firstSentence(hint ? hint : ""));  // without its shortcut
    a11ytree::states(on ? a11y::state::Pressed : 0);
  }
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const auto& P = theme::pal();
  const ImVec2 f0(p0.x + (first ? 2.0f : 1.0f) * k, p0.y + 2.0f * k), f1(p1.x - (last ? 2.0f : 1.0f) * k, p1.y - 2.0f * k);
  const theme::FaceLook l = ui::face::segment(dl, f0, f1, 3.0f * k, on, hov, held, false, P.hot, "noteedit::tool");
  svgIcon(dl, icon, ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f), std::round((p1.y - p0.y) * 0.62f), on ? l.text : P.text);
  if (hov && hint && h.hint) h.hint(hint);
  if (hov && hint) ImGui::SetTooltip("%s", hint);
  return click;
}
std::string tip(const char* what, Cmd c) {
  const std::string k = keys::labels(cmdKeyId(c));
  return k.empty() ? std::string(what) : std::string(what) + "  (" + k + ")";
}
const char* blockName(Kind k) {
  switch (k) {
    case Kind::H1: return N_("Heading");
    case Kind::H2: return N_("Subheading");
    case Kind::Bullet: return N_("Bullet list");
    case Kind::Number: return N_("Numbered list");
    case Kind::Task: return N_("Checklist");
    case Kind::CodeLine: return N_("Code");
    case Kind::Divider: return N_("Divider");
    default: return N_("Text");
  }
}
ImU32 hlSwatch(nt::Hl hl) {
  namespace ro = theme::role;
  return theme::litRole(hl == nt::Hl::Green ? ro::kPlay : hl == nt::Hl::Blue ? ro::kSlice : hl == nt::Hl::Pink ? ro::kMute : ro::kDraw);
}
}  // namespace

void toolbar(State& st, ImVec2 p0, ImVec2 p1, const Style& s, const Host& h) {
  reparse(st);
  if (st.doc.lines.empty()) return;
  const float k = s.k;
  const float bh = p1.y - p0.y, bw = 26.0f * k, group = 8.0f * k;
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  float x = p0.x;
  bool used = false;
  int gi = 0, gn = 0;  // the cell in the current group, the group's size
  auto track = [&](int n, float w) {  // K-544 (batch 4): a group of n cells is one track, w wide
    ui::face::track(dl, ImVec2(x, p0.y), ImVec2(x + w, p1.y), 4.0f * k);
    gi = 0, gn = n;
  };
  auto btn = [&](const char* id, const char* icon, Cmd c, const char* what) {
    if (gi >= gn) track(3, bw * 3.0f);
    if (toolButton(id, ImVec2(x, p0.y), ImVec2(x + bw, p1.y), icon, isOn(st, c), tip(i18n::tr(what), c).c_str(), h, gi == 0, gi == gn - 1, k))
      run(st, c, h), used = true;
    if (ImGui::IsItemActive()) st.keepFocus = true;
    x += bw, ++gi;
  };
  auto sep = [&]() { x += group; };
  // Text ▾
  {
    const float w = 100.0f * k;
    ImGui::SetCursorScreenPos(ImVec2(x, p0.y));
    if (ImGui::InvisibleButton("##ntkind", ImVec2(w, bh))) ImGui::OpenPopup("##ntkindmenu");
    const bool hov = ImGui::IsItemHovered();
    dl->AddRectFilled(ImVec2(x, p0.y), ImVec2(x + w, p1.y), hov ? P.surface700 : P.field, 3.0f * k);
    dl->AddRect(ImVec2(x, p0.y), ImVec2(x + w, p1.y), P.line, 3.0f * k, 0, std::max(1.0f, k));
    const Kind kd = st.doc.lines[static_cast<size_t>(gl::clampSafe(st.caret.line, 0, static_cast<int>(st.doc.lines.size()) - 1))].kind;
    a11ytree::node(a11y::Role::ComboBox, i18n::tr("Line type"), i18n::tr(blockName(kd)));
    const float fs = 12.0f * k;
    dl->AddText(s.regular, fs, ImVec2(x + 8.0f * k, std::round((p0.y + p1.y - fs) * 0.5f)), P.text, i18n::tr(blockName(kd)));
    ui::drawIconBox(dl, ui::Icon::ChevronDown, ImVec2(x + w - 11.0f * k, (p0.y + p1.y) * 0.5f), 12.0f * k, P.textDim);
    if (hov && h.hint) h.hint(i18n::tr("The line's type: text, heading, list, checklist, code"));
    if (ImGui::BeginPopup("##ntkindmenu")) {
      st.keepFocus = true;
      static const Cmd kBlocks[] = {Cmd::Text, Cmd::Heading, Cmd::Subheading, Cmd::Bullets, Cmd::Numbered, Cmd::Checklist, Cmd::CodeBlock};
      static const Kind kKinds[] = {Kind::Para, Kind::H1, Kind::H2, Kind::Bullet, Kind::Number, Kind::Task, Kind::CodeLine};
      for (int i = 0; i < 7; ++i)
        if (ImGui::MenuItem(i18n::tr(blockName(kKinds[i])), keys::label(cmdKeyId(kBlocks[i])), kd == kKinds[i])) {
          if (kd != kKinds[i]) run(st, kBlocks[i], h);
        }
      ImGui::EndPopup();
    }
    x += w + group;
  }
  btn("##ntb", GL_ICON_LABEL("bold", "B"), Cmd::Bold, N_("Bold"));
  btn("##nti", GL_ICON_LABEL("italic", "I"), Cmd::Italic, N_("Italic"));
  btn("##nts", GL_ICON_LABEL("strikethrough", "S"), Cmd::Strike, N_("Strikethrough"));
  sep();
  btn("##ntbl", GL_ICON_LABEL("list", "-"), Cmd::Bullets, N_("Bullet list"));
  btn("##ntnl", GL_ICON_LABEL("list-ordered", "1."), Cmd::Numbered, N_("Numbered list"));
  btn("##ntcl", GL_ICON_LABEL("list-checks", "[]"), Cmd::Checklist, N_("Checklist"));
  sep();
  {  // highlight: the button applies the last colour, the chevron picks one
    const float w = 40.0f * k;
    track(2, w);
    if (toolButton("##nthl", ImVec2(x, p0.y), ImVec2(x + bw, p1.y), GL_ICON_LABEL("highlighter", "H"), isOn(st, Cmd::Highlight),
                   tip(i18n::tr("Highlight"), Cmd::Highlight).c_str(), h, true, false, k))
      run(st, Cmd::Highlight, h);
    dl->AddRectFilled(ImVec2(x + 6.0f * k, p1.y - 5.0f * k), ImVec2(x + bw - 6.0f * k, p1.y - 3.0f * k), hlSwatch(st.lastHl), 1.0f * k);
    ImGui::SetCursorScreenPos(ImVec2(x + bw, p0.y));
    if (ImGui::InvisibleButton("##nthlc", ImVec2(w - bw, bh))) ImGui::OpenPopup("##nthlmenu");
    a11ytree::node(a11y::Role::Button, i18n::tr("Highlight colour"));
    const bool hov = ImGui::IsItemHovered();
    ui::face::segment(dl, ImVec2(x + bw + 1.0f * k, p0.y + 2.0f * k), ImVec2(x + w - 2.0f * k, p1.y - 2.0f * k), 3.0f * k, false, hov, ImGui::IsItemActive(), false,
                      P.hot, "noteedit::hlMenu");
    ui::drawIconBox(dl, ui::Icon::ChevronDown, ImVec2(x + bw + (w - bw) * 0.5f, (p0.y + p1.y) * 0.5f), 10.0f * k, P.textDim);
    if (hov && h.hint) h.hint(i18n::tr("Highlight colour"));
    if (ImGui::BeginPopup("##nthlmenu")) {
      st.keepFocus = true;
      static const nt::Hl kHl[] = {nt::Hl::Amber, nt::Hl::Green, nt::Hl::Blue, nt::Hl::Pink, nt::Hl::None};
      static const char* kNames[] = {N_("Amber"), N_("Green"), N_("Blue"), N_("Pink"), N_("None")};
      for (int i = 0; i < 5; ++i) {
        const ImVec2 c = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(14.0f * k, 0));
        ImGui::SameLine();
        if (ImGui::MenuItem(i18n::tr(kNames[i]), nullptr, st.lastHl == kHl[i])) {
          Pos a, b;
          if (kHl[i] != nt::Hl::None) st.lastHl = kHl[i];
          if (markRange(st, a, b)) applySrc(st, nt::setHighlight(st.src, a, b, kHl[i]), "Highlight in notes");
        }
        if (kHl[i] != nt::Hl::None)
          ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(c.x, c.y + 3.0f * k), ImVec2(c.x + 12.0f * k, c.y + 15.0f * k), theme::withAlpha(hlSwatch(kHl[i]), 0.8f), 2.0f * k);
      }
      ImGui::EndPopup();
    }
    x += w + group, gn = 0;
  }
  btn("##ntlk", GL_ICON_LABEL("link", "L"), Cmd::Link, C_("hyperlink", "Link"));
  btn("##ntat", GL_ICON_LABEL("at-sign", "@"), Cmd::Mention, N_("Mention a track, pattern or marker"));
  btn("##nttm", GL_ICON_LABEL("clock", "T"), Cmd::Time, N_("Time stamp at the song position"));
  {  // + Insert at the right end
    const float w = 84.0f * k;
    const ImVec2 q0(p1.x - w, p0.y), q1(p1.x, p1.y);
    ImGui::SetCursorScreenPos(q0);
    if (ImGui::InvisibleButton("##ntins", ImVec2(w, bh))) run(st, Cmd::Insert, h);
    a11ytree::node(a11y::Role::Button, i18n::tr("Insert"));
    const bool hov = ImGui::IsItemHovered();
    dl->AddRectFilled(q0, q1, theme::withAlpha(P.hot, hov ? 0.30f : 0.18f), 3.0f * k);
    dl->AddRect(q0, q1, theme::withAlpha(P.hot, 0.8f), 3.0f * k, 0, std::max(1.0f, k));
    const float fs = 12.0f * k;
    const char* lab = i18n::tr("Insert");
    const float tw = s.bold->CalcTextSizeA(fs, FLT_MAX, 0, lab).x;
    const float cx = (q0.x + q1.x - tw - 14.0f * k) * 0.5f;
    ui::drawIconBox(dl, ui::Icon::Plus, ImVec2(cx + 5.0f * k, (q0.y + q1.y) * 0.5f), 12.0f * k, P.hot);
    dl->AddText(s.bold, fs, ImVec2(cx + 14.0f * k, std::round((q0.y + q1.y - fs) * 0.5f)), P.hot, lab);
    if (hov && h.hint) h.hint(tip(i18n::tr("Insert a block, a reference or a time stamp (or type / )"), Cmd::Insert));
  }
  (void)used;
}

namespace {
struct MenuRow {
  const char* name;
  const char* icon;
  const char* typed;  // the typed shortcut shown at the right
  Cmd cmd;
  bool project;
};
const std::vector<MenuRow>& insertRows() {
  static const std::vector<MenuRow> rows = {
      {N_("Heading"), GL_ICON_LABEL("heading-1", "H1"), "#", Cmd::Heading, false},
      {N_("Subheading"), GL_ICON_LABEL("heading-2", "H2"), "##", Cmd::Subheading, false},
      {N_("Bullet list"), GL_ICON_LABEL("list", "-"), "-", Cmd::Bullets, false},
      {N_("Numbered list"), GL_ICON_LABEL("list-ordered", "1."), "1.", Cmd::Numbered, false},
      {N_("Checklist"), GL_ICON_LABEL("list-checks", "[]"), "[ ]", Cmd::Checklist, false},
      {N_("Divider"), GL_ICON_LABEL("minus", "-"), "---", Cmd::Divider, false},
      {N_("Code"), GL_ICON_LABEL("code", "<>"), "`", Cmd::CodeBlock, false},
      {N_("Mention"), GL_ICON_LABEL("at-sign", "@"), "@", Cmd::Mention, true},
      {N_("Time stamp"), GL_ICON_LABEL("clock", "T"), nullptr, Cmd::Time, true},
      {C_("hyperlink", "Link"), GL_ICON_LABEL("link", "L"), nullptr, Cmd::Link, true},
  };
  return rows;
}
std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
// The text typed after the "/" or "@" that opened a menu.
std::string typedFilter(const State& st) {
  if (!st.menuFromTyping || st.menuAt.line != st.caret.line || st.caret.cell <= st.menuAt.cell) return {};
  return nt::copyPlain(st.src, Pos{st.menuAt.line, st.menuAt.cell + 1}, st.caret);
}
// Removes the typed "/filter" before running a menu choice.
void dropTyped(State& st) {
  if (!st.menuFromTyping) return;
  if (st.menuAt.line == st.caret.line && st.caret.cell > st.menuAt.cell) {
    edit(st, nt::erase(st.src, st.menuAt, st.caret), "Type in notes", 1);
  }
  st.menuFromTyping = false;
}
// A floating panel under the caret (not a popup: the page keeps the keyboard).
bool beginFloat(const char* id, const State& st, float k, float width, const ImVec2* at = nullptr) {
  ImVec2 pos = at ? *at : ImVec2(st.caretScreen.x, st.caretScreen.y + st.caretH + 2.0f * k);
  const ImGuiViewport* vp = ImGui::GetWindowViewport();
  if (pos.x + width > vp->WorkPos.x + vp->WorkSize.x) pos.x = vp->WorkPos.x + vp->WorkSize.x - width - 4.0f;
  ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(width, 0), ImGuiCond_Always);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::vec(theme::popupBg(theme::pal())));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f * k, 6.0f * k));
  const bool open = ImGui::Begin(id, nullptr,
                                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  if (open) ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
  return open;
}
bool menuRow(ImDrawList* dl, const char* icon, const char* name, const char* right, bool sel, float w, float k, const Style& s) {
  const auto& P = theme::pal();
  const ImVec2 c = ImGui::GetCursorScreenPos();
  const float rh = 24.0f * k;
  ImGui::PushID(name);
  const bool click = ImGui::InvisibleButton("##row", ImVec2(w, rh));
  ImGui::PopID();
  const bool hov = ImGui::IsItemHovered();
  if (sel || hov) dl->AddRectFilled(c, ImVec2(c.x + w, c.y + rh), theme::withAlpha(P.hot, sel ? 0.22f : 0.12f), 3.0f * k);
  if (sel) dl->AddRectFilled(c, ImVec2(c.x + 2.0f * k, c.y + rh), P.hot);
  const float fs = 12.0f * k;
  svgIcon(dl, icon, ImVec2(c.x + 17.0f * k, c.y + rh * 0.5f), std::round(16.0f * k), P.textDim);
  dl->AddText(sel ? s.bold : s.regular, fs, ImVec2(c.x + 32.0f * k, std::round(c.y + (rh - fs) * 0.5f)), P.text, name);
  if (right) {
    const float tw = s.mono->CalcTextSizeA(fs * 0.92f, FLT_MAX, 0, right).x;
    dl->AddText(s.mono, fs * 0.92f, ImVec2(c.x + w - 8.0f * k - tw, std::round(c.y + (rh - fs * 0.92f) * 0.5f)), P.textFaint, right);
  }
  return click;
}
}  // namespace

void overlays(State& st, const Style& s, const Host& h) {
  const float k = s.k;
  const auto& P = theme::pal();
  if (!st.focused && st.menu != 3) st.menu = 0;
  if (st.menu != 0) st.keepFocus = true;
  // typed menus close when the caret leaves the typed text
  if (st.menuFromTyping && (st.caret.line != st.menuAt.line || st.caret.cell <= st.menuAt.cell)) st.menu = 0, st.menuFromTyping = false;
  const bool esc = ImGui::IsKeyPressed(ImGuiKey_Escape, false);

  if (st.menu == 1) {  // insert menu
    const std::string f = lower(typedFilter(st));
    std::vector<const MenuRow*> rows;
    for (const MenuRow& r : insertRows())
      if (f.empty() || lower(i18n::tr(r.name)).find(f) != std::string::npos) rows.push_back(&r);
    if (rows.empty() && st.menuFromTyping && f.size() > 12) st.menu = 0;
    st.menuSel = rows.empty() ? 0 : gl::clampSafe(st.menuSel, 0, static_cast<int>(rows.size()) - 1);
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) st.menuSel = rows.empty() ? 0 : (st.menuSel + 1) % static_cast<int>(rows.size());
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) st.menuSel = rows.empty() ? 0 : (st.menuSel + static_cast<int>(rows.size()) - 1) % static_cast<int>(rows.size());
    const MenuRow* chosen = nullptr;
    if ((ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) && !rows.empty()) chosen = rows[static_cast<size_t>(st.menuSel)];
    const float w = 260.0f * k;
    if (st.menu == 1 && beginFloat("##noteinsert", st, k, w)) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      bool proj = false;
      for (size_t i = 0; i < rows.size(); ++i) {
        if (i == 0 || rows[i]->project != proj) {
          proj = rows[i]->project;
          ImGui::PushFont(s.bold, 10.0f * k);
          ImGui::TextColored(theme::vec(P.textFaint), "%s", proj ? i18n::tr("PROJECT") : i18n::tr("TEXT"));
          ImGui::PopFont();
        }
        if (menuRow(dl, rows[i]->icon, i18n::tr(rows[i]->name), rows[i]->typed, static_cast<int>(i) == st.menuSel, w - 12.0f * k, k, s)) chosen = rows[i];
        if (ImGui::IsItemHovered()) st.menuSel = static_cast<int>(i);
      }
      if (rows.empty()) ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Nothing matches"));
      ImGui::PushFont(s.regular, 10.0f * k);
      ImGui::TextColored(theme::vec(P.textFaint), "%s", st.menuFromTyping ? i18n::tr("Enter inserts \xC2\xB7 Esc keeps the /") : i18n::tr("Enter inserts \xC2\xB7 Esc closes"));
      ImGui::PopFont();
    }
    if (st.menu == 1) ImGui::End();
    if (chosen) {
      st.menu = 0;
      dropTyped(st);
      run(st, chosen->cmd, h);
    } else if (esc) {
      st.menu = 0;
      st.menuFromTyping = false;
    }
  } else if (st.menu == 2) {  // mention picker
    const std::string f = typedFilter(st);
    std::vector<nt::Ref> refs = h.mentions ? h.mentions(f) : std::vector<nt::Ref>{};
    if (h.timeNow && (f.empty() || lower(i18n::tr("Time stamp")).find(lower(f)) != std::string::npos)) {
      nt::Ref t = h.timeNow();
      t.label = std::string(i18n::tr("Time stamp")) + " " + t.label;
      refs.push_back(t);
    }
    st.menuSel = refs.empty() ? 0 : gl::clampSafe(st.menuSel, 0, static_cast<int>(refs.size()) - 1);
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) st.menuSel = refs.empty() ? 0 : (st.menuSel + 1) % static_cast<int>(refs.size());
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) st.menuSel = refs.empty() ? 0 : (st.menuSel + static_cast<int>(refs.size()) - 1) % static_cast<int>(refs.size());
    int chosen = -1;
    if ((ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) && !refs.empty()) chosen = st.menuSel;
    const float w = 260.0f * k;
    if (beginFloat("##notemention", st, k, w)) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      for (size_t i = 0; i < refs.size() && i < 12; ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (menuRow(dl, refs[i].kind == nt::RefKind::Time ? GL_ICON_LABEL("clock", "T") : GL_ICON_LABEL("at-sign", "@"), refs[i].label.c_str(), nullptr,
                    static_cast<int>(i) == st.menuSel, w - 12.0f * k, k, s))
          chosen = static_cast<int>(i);
        if (ImGui::IsItemHovered()) st.menuSel = static_cast<int>(i);
        ImGui::PopID();
      }
      if (refs.empty()) ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Nothing matches"));
    }
    ImGui::End();
    if (chosen >= 0) {
      nt::Ref r = refs[static_cast<size_t>(chosen)];
      if (r.kind == nt::RefKind::Time && h.timeNow) r = h.timeNow();
      if (h.materialize) r = h.materialize(r);
      st.menu = 0;
      dropTyped(st);
      insertRef(st, r, "Mention in notes");
    } else if (esc) {
      st.menu = 0;
      st.menuFromTyping = false;
    }
  } else if (st.menu == 3) {  // link editor
    const float w = 300.0f * k;
    if (beginFloat("##notelink", st, k, w)) {
      ImGui::SetNextItemWidth(w - 12.0f * k);
      if (st.linkFocus) ImGui::SetKeyboardFocusHere(), st.linkFocus = false;
      const bool enter1 = ImGui::InputTextWithHint("##url", "https://", st.linkUrl, sizeof st.linkUrl, ImGuiInputTextFlags_EnterReturnsTrue);
      ImGui::SetNextItemWidth(w - 12.0f * k);
      const bool enter2 = ImGui::InputTextWithHint("##label", i18n::tr("Text to show (optional)"), st.linkLabel, sizeof st.linkLabel, ImGuiInputTextFlags_EnterReturnsTrue);
      const bool ok = ui::TextButton(st.linkEditing ? i18n::tr("Save") : i18n::tr("Add link"));
      ImGui::SameLine();
      const bool cancel = ui::TextButton(i18n::tr("Cancel"));
      if ((ok || enter1 || enter2) && st.linkUrl[0]) {
        std::string url = st.linkUrl;
        if (url.find("://") == std::string::npos && url.rfind("mailto:", 0) != 0 && url.rfind("gl:", 0) != 0) url = "https://" + url;
        nt::Ref r{url, st.linkLabel[0] ? std::string(st.linkLabel) : url, nt::refKindOf(url), false};
        st.menu = 0;
        st.focused = true;
        insert(st, nt::refMarkup(r), "Link in notes");
      } else if (cancel || esc) {
        st.menu = 0;
        st.focused = true;
      }
    }
    ImGui::End();
  }

  // link popover: the address, Open, Edit, Remove (the link under the pointer or the caret)
  if (st.linkPop >= 0 && st.menu == 0) {
    const double t = ImGui::GetTime();
    bool valid = st.linkPop < static_cast<int>(st.doc.refs.size()) && st.linkPopLine < static_cast<int>(st.doc.lines.size()) && !(st.dragging || hasSelection(st));
    if (valid) {
      const nt::Line& ln = st.doc.lines[static_cast<size_t>(st.linkPopLine)];
      valid = st.linkPopC1 <= static_cast<int>(ln.cells.size()) && st.linkPopC0 < st.linkPopC1 && ln.cells[static_cast<size_t>(st.linkPopC0)].ref == st.linkPop;
    }
    const bool visible = st.linkPopAt.y > st.pageMin.y && st.linkPopAt.y < st.pageMax.y;
    if (!valid || t - st.linkPopT > 0.45 || !visible) {
      st.linkPop = -1;
    } else {
      const nt::Ref r = st.doc.refs[static_cast<size_t>(st.linkPop)];
      const ImVec2 at(st.linkPopAt.x, st.linkPopAt.y + 4.0f * k);
      if (beginFloat("##notelinkpop", st, k, 0.0f, &at)) {
        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) st.linkPopT = t, st.keepFocus = true;
        std::string shown = r.target;
        if (shown.size() > 44) shown = shown.substr(0, 41) + "...";
        ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textDim));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(shown.c_str());
        ImGui::PopStyleColor();
        ImGui::SameLine(0, 10.0f * k);
        const Pos a{st.linkPopLine, st.linkPopC0}, b{st.linkPopLine, st.linkPopC1};
        if (ui::TextButton(i18n::tr("Open")) && h.open) h.open(r, 1);
        if (!s.readOnly) {
          ImGui::SameLine(0, 4.0f * k);
          if (ui::TextButton(i18n::tr("Edit"))) {
            const std::string lab = nt::copyPlain(st.src, a, b);
            st.anchor = a;
            st.caret = b;
            std::snprintf(st.linkUrl, sizeof st.linkUrl, "%s", r.target.c_str());
            std::snprintf(st.linkLabel, sizeof st.linkLabel, "%s", lab.c_str());
            st.linkEditing = true;
            st.linkFocus = true;
            st.focused = true;
            st.menu = 3;
            st.linkPop = -1;
          }
          ImGui::SameLine(0, 4.0f * k);
          if (ui::TextButton(i18n::tr("Remove"))) {
            const std::string lab = nt::copyPlain(st.src, a, b);
            const nt::Edit e = nt::erase(st.src, a, b);
            apply(st, nt::insertText(e.src, e.caret, lab), "Remove a link in notes");
            st.linkPop = -1;
          }
        }
      }
      ImGui::End();
    }
  }

  // floating format bar over a selection (B I S highlight link code)
  if (st.menu == 0 && st.focused && hasSelection(st) && !st.dragging && !s.readOnly) {
    Pos a, b;
    selection(st, a, b);
    float x, y, hh;
    caretGeom(st, a, &x, &y, &hh);
    const float bh = 26.0f * k, bw = 26.0f * k;
    const int n = 6;
    const float w = n * bw + 8.0f * k;
    ImVec2 pos(st.pageMin.x + x, st.pageMin.y + y - st.scroll - bh - 10.0f * k);
    if (pos.y < st.pageMin.y) pos.y = st.pageMin.y + y - st.scroll + hh + 4.0f * k;
    pos.x = gl::clampSafe(pos.x, st.pageMin.x, std::max(st.pageMin.x, st.pageMax.x - w));
    if (pos.y + bh < st.pageMax.y && pos.y > st.pageMin.y - bh) {
      ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
      ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::vec(theme::popupBg(P)));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f * k, 4.0f * k));
      if (ImGui::Begin("##noteformatbar", nullptr,
                       ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                           ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking)) {
        ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        if (ImGui::IsWindowHovered()) st.keepFocus = true;
        ImVec2 c = ImGui::GetCursorScreenPos();
        struct B {
          const char* id;
          const char* icon;
          Cmd cmd;
          const char* what;
        };
        static const B kB[] = {{"##fb", GL_ICON_LABEL("bold", "B"), Cmd::Bold, N_("Bold")},
                               {"##fi", GL_ICON_LABEL("italic", "I"), Cmd::Italic, N_("Italic")},
                               {"##fs", GL_ICON_LABEL("strikethrough", "S"), Cmd::Strike, N_("Strikethrough")},
                               {"##fh", GL_ICON_LABEL("highlighter", "H"), Cmd::Highlight, N_("Highlight")},
                               {"##fc", GL_ICON_LABEL("code", "<>"), Cmd::Code, N_("Code")},
                               {"##fl", GL_ICON_LABEL("link", "L"), Cmd::Link, C_("hyperlink", "Link")}};
        constexpr int nb = static_cast<int>(sizeof kB / sizeof kB[0]);
        ui::face::track(ImGui::GetWindowDrawList(), c, ImVec2(c.x + bw * nb, c.y + bh), 4.0f * k);  // K-544 (batch 4): one track
        for (int i = 0; i < nb; ++i) {
          const B& bt = kB[i];
          if (toolButton(bt.id, c, ImVec2(c.x + bw, c.y + bh), bt.icon, isOn(st, bt.cmd), tip(i18n::tr(bt.what), bt.cmd).c_str(), h, i == 0, i == nb - 1, k))
            run(st, bt.cmd, h);
          if (ImGui::IsItemActive()) st.keepFocus = true;
          c.x += bw;
        }
        ImGui::SetCursorScreenPos(ImVec2(c.x, c.y));
        ImGui::Dummy(ImVec2(0, bh));
      }
      ImGui::End();
      ImGui::PopStyleVar();
      ImGui::PopStyleColor();
    }
  }
}

void drawCheckbox(ImDrawList* dl, ImVec2 q0, float k, bool checked, bool lit) { checkboxGlyph(dl, q0, k, checked, lit); }

}  // namespace gl::noteedit
