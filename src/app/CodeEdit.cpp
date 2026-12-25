// Gridline — the script code pane (see CodeEdit.h).
#include "CodeEdit.h"
#include "../core/Motion.h"  // K-475 A1

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "Keys.h"
#include "Theme.h"
#include "../core/ClampSafe.h"

namespace gl::codeedit {

namespace {

bool identChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'; }
bool contByte(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

int prevChar(const std::string& s, int p) {
  if (p <= 0) return 0;
  --p;
  while (p > 0 && contByte(s[static_cast<size_t>(p)])) --p;
  return p;
}
int nextChar(const std::string& s, int p) {
  const int n = static_cast<int>(s.size());
  if (p >= n) return n;
  ++p;
  while (p < n && contByte(s[static_cast<size_t>(p)])) ++p;
  return p;
}
int lineStart(const std::string& s, int p) {
  while (p > 0 && s[static_cast<size_t>(p - 1)] != '\n') --p;
  return p;
}
int lineEnd(const std::string& s, int p) {
  const int n = static_cast<int>(s.size());
  while (p < n && s[static_cast<size_t>(p)] != '\n') ++p;
  return p;
}
// Characters (code points) in s[a, b).
int chars(const std::string& s, int a, int b) {
  int n = 0;
  for (int i = a; i < b; ++i) n += !contByte(s[static_cast<size_t>(i)]);
  return n;
}
// The byte offset of character column c on the line starting at ls.
int atCol(const std::string& s, int ls, int c) {
  const int le = lineEnd(s, ls);
  int p = ls;
  while (c > 0 && p < le) p = nextChar(s, p), --c;
  return p;
}
int wordLeft(const std::string& s, int p) {
  while (p > 0 && !identChar(s[static_cast<size_t>(p - 1)]) && s[static_cast<size_t>(p - 1)] != '\n') --p;
  while (p > 0 && identChar(s[static_cast<size_t>(p - 1)])) --p;
  return p;
}
int wordRight(const std::string& s, int p) {
  const int n = static_cast<int>(s.size());
  while (p < n && !identChar(s[static_cast<size_t>(p)]) && s[static_cast<size_t>(p)] != '\n') ++p;
  while (p < n && identChar(s[static_cast<size_t>(p)])) ++p;
  return p;
}
std::string leadingSpace(const std::string& s, int ls) {
  int p = ls;
  while (p < static_cast<int>(s.size()) && (s[static_cast<size_t>(p)] == ' ' || s[static_cast<size_t>(p)] == '\t')) ++p;
  return s.substr(static_cast<size_t>(ls), static_cast<size_t>(p - ls));
}

void selRange(const State& st, int& a, int& b) {
  a = std::min(st.caret, st.anchor);
  b = std::max(st.caret, st.anchor);
}

// kind: 1 typing, 2 deleting, 3 other (never merges)
void noteEdit(State& st, const char* label, int kind) {
  const double now = ImGui::GetTime();
  if (kind == 3 || kind != st.lastEditKind || now - st.lastEditT > 1.0 || st.burst == 0) st.burst = (static_cast<uint64_t>(now * 1000.0) << 8) ^ 0xC0DEu ^ static_cast<uint64_t>(kind);
  st.lastEditKind = kind;
  st.lastEditT = now;
  st.changed = true;
  st.editLabel = label;
  st.scrollToCaret = true;
  st.wantX = -1;
}

void replaceRange(State& st, int a, int b, const std::string& text, const char* label, int kind) {
  st.src.replace(static_cast<size_t>(a), static_cast<size_t>(b - a), text);
  st.caret = st.anchor = a + static_cast<int>(text.size());
  noteEdit(st, label, kind);
}

// Inserts text with an optional '$' caret marker.
void insertMarked(State& st, int a, int b, std::string text, const char* label) {
  const size_t m = text.find('$');
  int at = -1;
  if (m != std::string::npos) at = static_cast<int>(m), text.erase(m, 1);
  replaceRange(st, a, b, text, label, 3);
  if (at >= 0) st.caret = st.anchor = a + at;
}

std::string wordBefore(const State& st, int* from) {
  int p = st.caret;
  while (p > 0 && identChar(st.src[static_cast<size_t>(p - 1)])) --p;
  if (from) *from = p;
  return st.src.substr(static_cast<size_t>(p), static_cast<size_t>(st.caret - p));
}

void refreshCompletion(State& st, const Host& h) {
  if (!h.complete) return;
  int from = 0;
  const std::string w = wordBefore(st, &from);
  const bool afterDigit = !w.empty() && std::isdigit(static_cast<unsigned char>(w[0]));
  if (w.empty() || afterDigit) {
    st.compOpen = false;
    return;
  }
  // not inside a comment or a string
  const int ls = lineStart(st.src, st.caret);
  bool quoted = false;
  for (int i = ls; i < from; ++i) {
    const char c = st.src[static_cast<size_t>(i)];
    if (c == '"') quoted = !quoted;
    if (c == '#' && !quoted) {
      st.compOpen = false;
      return;
    }
  }
  if (quoted) {
    st.compOpen = false;
    return;
  }
  st.comps = h.complete(w);
  if (st.comps.size() == 1 && st.comps[0].insert == w) st.comps.clear();
  st.compOpen = !st.comps.empty();
  st.compFrom = from;
  st.compSel = gl::clampSafe(st.compSel, 0, std::max(0, static_cast<int>(st.comps.size()) - 1));
  if (!st.compOpen) st.compSel = 0;
}

void typeChar(State& st, const std::string& ch, const Host& h) {
  int a, b;
  selRange(st, a, b);
  replaceRange(st, a, b, ch, "Type in the script", 1);
  if (ch.size() == 1 && identChar(ch[0])) refreshCompletion(st, h);
  else st.compOpen = false;
}

void newline(State& st, const Host& h) {
  int a, b;
  selRange(st, a, b);
  const int ls = lineStart(st.src, a);
  std::string ind = leadingSpace(st.src, ls);
  if (ind.size() > static_cast<size_t>(a - ls)) ind.resize(static_cast<size_t>(a - ls));
  const std::string line = st.src.substr(static_cast<size_t>(ls), static_cast<size_t>(a - ls));
  if (h.opensBlock && h.opensBlock(line)) ind += "  ";
  replaceRange(st, a, b, "\n" + ind, "New line in the script", 3);
  st.compOpen = false;
}

// The call the caret is inside: its name and the argument index.
bool callAt(const std::string& s, int caret, std::string& name, int& arg) {
  const int ls = lineStart(s, caret);
  int depth = 0;
  arg = 0;
  for (int p = caret - 1; p >= ls; --p) {
    const char c = s[static_cast<size_t>(p)];
    if (c == ')') ++depth;
    else if (c == '(') {
      if (depth == 0) {
        int e = p;
        while (e > ls && s[static_cast<size_t>(e - 1)] == ' ') --e;
        int b = e;
        while (b > ls && identChar(s[static_cast<size_t>(b - 1)])) --b;
        if (b == e) return false;
        name = s.substr(static_cast<size_t>(b), static_cast<size_t>(e - b));
        return true;
      }
      --depth;
    } else if (c == ',' && depth == 0) {
      ++arg;
    }
  }
  return false;
}

}  // namespace

void setSource(State& st, const std::string& src) {
  if (src == st.src) return;
  const int line = caretLine(st), col = caretCol(st);
  st.src = src;
  setCaret(st, line, col);
  st.compOpen = false;
}

int caretLine(const State& st) {
  int n = 1;
  for (int i = 0; i < st.caret && i < static_cast<int>(st.src.size()); ++i) n += st.src[static_cast<size_t>(i)] == '\n';
  return n;
}
int caretCol(const State& st) {
  const int c = std::min(st.caret, static_cast<int>(st.src.size()));
  return chars(st.src, lineStart(st.src, c), c) + 1;
}
void setCaret(State& st, int line, int col) {
  int p = 0;
  for (int l = 1; l < line && p < static_cast<int>(st.src.size()); ++p)
    if (st.src[static_cast<size_t>(p)] == '\n') ++l;
  st.caret = st.anchor = atCol(st.src, lineStart(st.src, std::min(p, static_cast<int>(st.src.size()))), std::max(0, col - 1));
}

void insert(State& st, const std::string& text, const char* label) {
  int a, b;
  selRange(st, a, b);
  insertMarked(st, a, b, text, label);
}

void focus(State& st) { st.focusRequest = true; }

bool acceptCompletion(State& st) {
  if (!st.compOpen || st.comps.empty()) return false;
  const Completion& c = st.comps[static_cast<size_t>(gl::clampSafe(st.compSel, 0, static_cast<int>(st.comps.size()) - 1))];
  insertMarked(st, st.compFrom, st.caret, c.insert, "Complete in the script");
  st.compOpen = false;
  return true;
}

void pressTab(State& st, const Host& h, const Style& s) {
  int a, b;
  selRange(st, a, b);
  if (a != b) return;
  refreshCompletion(st, h);
  if (acceptCompletion(st)) return;
  int from = 0;
  const std::string w = wordBefore(st, &from);
  const std::string snip = h.snippet && !w.empty() ? h.snippet(w) : std::string();
  if (!snip.empty()) {
    const std::string ind = leadingSpace(st.src, lineStart(st.src, from));
    std::string t;
    for (char c : snip) t += c == '\n' ? "\n" + ind : std::string(1, c);
    insertMarked(st, from, st.caret, t, "Insert a template in the script");
  } else {
    const int col = a - lineStart(st.src, a);
    replaceRange(st, a, b, std::string(static_cast<size_t>(s.indent - col % s.indent), ' '), "Indent in the script", 1);
  }
  st.compOpen = false;
}

void typeText(State& st, const std::string& text, const Host& h) {
  for (size_t i = 0; i < text.size();) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c == '\n') {
      newline(st, h);
      ++i;
      continue;
    }
    size_t n = 1;
    if (c >= 0xC0) n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
    typeChar(st, text.substr(i, n), h);
    i += n;
  }
}

bool pane(const char* id, State& st, ImVec2 p0, ImVec2 size, const Style& s, const Host& h) {
  st.changed = false;
  st.submit = false;
  ImGuiContext& g = *GImGui;
  ImGuiWindow* win = ImGui::GetCurrentWindow();
  const ImGuiID iid = ImGui::GetID(id);
  const ImRect bb(p0, ImVec2(p0.x + size.x, p0.y + size.y));
  ImGui::SetCursorScreenPos(p0);
  ImGui::ItemSize(bb);
  if (!ImGui::ItemAdd(bb, iid)) return false;
  const auto& P = theme::pal();
  const float k = s.k;
  ImGuiIO& io = ImGui::GetIO();
  const bool mac = io.ConfigMacOSXBehaviors;
  ImFont* font = s.mono ? s.mono : ImGui::GetFont();
  const float fs = s.size * k, lh = std::round(s.lineH * k);
  const float cw = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, "M").x;
  st.caret = gl::clampSafe(st.caret, 0, static_cast<int>(st.src.size()));
  st.anchor = gl::clampSafe(st.anchor, 0, static_cast<int>(st.src.size()));

  // line table
  std::vector<int> ls{0};
  for (int i = 0; i < static_cast<int>(st.src.size()); ++i)
    if (st.src[static_cast<size_t>(i)] == '\n') ls.push_back(i + 1);
  auto lineOfPos = [&](int p) { return static_cast<int>(std::upper_bound(ls.begin(), ls.end(), p) - ls.begin()) - 1; };
  const int nLines = static_cast<int>(ls.size());
  int digits = 2;
  for (int n = nLines; n >= 100; n /= 10) ++digits;
  const float gutter = std::round(cw * static_cast<float>(digits) + 22.0f * k);
  const float padY = 6.0f * k, padX = 8.0f * k;
  const float textX0 = p0.x + gutter + padX;
  const float viewW = size.x - gutter - padX * 2.0f;

  const bool hovered = ImGui::IsMouseHoveringRect(bb.Min, bb.Max) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                       (g.ActiveId == 0 || g.ActiveId == iid || st.focused);
  const ImVec2 m = io.MousePos;
  auto hit = [&](ImVec2 q) {
    const int l = gl::clampSafe(static_cast<int>(std::floor((q.y - p0.y - padY + st.scroll) / lh)), 0, nLines - 1);
    const int c = std::max(0, static_cast<int>(std::lround((q.x - textX0 + st.scrollX) / cw)));
    return atCol(st.src, ls[static_cast<size_t>(l)], c);
  };
  auto posXY = [&](int p, float* x, float* y) {
    const int l = lineOfPos(p);
    *x = textX0 - st.scrollX + cw * static_cast<float>(chars(st.src, ls[static_cast<size_t>(l)], p));
    *y = p0.y + padY - st.scroll + lh * static_cast<float>(l);
  };

  // ---- completion popup geometry (drawn on top; its clicks are taken before the pane's) ----
  constexpr int kRows = 7;
  ImRect compBB;
  int compTop = 0;
  if (st.compOpen && st.focused && !st.comps.empty()) {
    float cx, cy;
    posXY(st.compFrom, &cx, &cy);
    const float rowH = std::round(24.0f * k), w = std::round(300.0f * k);
    const int n = std::min(kRows, static_cast<int>(st.comps.size()));
    compTop = gl::clampSafe(st.compSel - kRows + 1, 0, std::max(0, static_cast<int>(st.comps.size()) - kRows));
    compTop = std::min(compTop, st.compSel);
    ImVec2 c0(std::min(cx - 6.0f * k, bb.Max.x - w), cy + lh + 2.0f * k);
    compBB = ImRect(c0, ImVec2(c0.x + w, c0.y + rowH * static_cast<float>(n) + 8.0f * k));
  }

  // ---- focus ----
  if (st.focusRequest) {
    st.focused = true;
    st.focusRequest = false;
    ImGui::FocusWindow(win);
  }
  if (st.focused && g.ActiveId != 0 && g.ActiveId != iid && g.InputTextState.ID == g.ActiveId) st.focused = false;
  const bool inComp = compBB.GetWidth() > 0 && compBB.Contains(m);
  if (st.focused && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !hovered && !inComp) st.focused = false;
  if (st.focused && !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
      !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
    st.focused = false;
  if (!st.focused) st.compOpen = false;

  // ---- scrolling ----
  const float contentH = lh * static_cast<float>(nLines) + padY * 2.0f;
  const float maxScroll = std::max(0.0f, contentH - size.y);
  if (hovered && !inComp) {
    if (io.KeyShift && io.MouseWheel != 0.0f) st.scrollX -= io.MouseWheel * cw * 4.0f;
    else if (io.MouseWheel != 0.0f) st.scroll -= io.MouseWheel * 3.0f * lh;
    if (io.MouseWheelH != 0.0f) st.scrollX -= io.MouseWheelH * cw * 4.0f;
  }
  st.scroll = gl::clampSafe(st.scroll, 0.0f, maxScroll);
  st.scrollX = std::max(0.0f, st.scrollX);

  // ---- mouse ----
  if (inComp && st.focused) {
    const float rowH = std::round(24.0f * k);
    const int r = compTop + static_cast<int>((m.y - compBB.Min.y - 4.0f * k) / rowH);
    if (r >= 0 && r < static_cast<int>(st.comps.size())) {
      if (io.MouseDelta.x != 0 || io.MouseDelta.y != 0) st.compSel = r;
      if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        st.compSel = r;
        acceptCompletion(st);
      }
    }
    if (io.MouseWheel != 0.0f) st.compSel = gl::clampSafe(st.compSel - static_cast<int>(io.MouseWheel), 0, static_cast<int>(st.comps.size()) - 1);
  } else if (hovered) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      ImGui::FocusWindow(win);
      st.focused = true;
      const double now = ImGui::GetTime();
      st.clickCount = now - st.lastClickT < io.MouseDoubleClickTime ? st.clickCount + 1 : 1;
      st.lastClickT = now;
      const int p = hit(m);
      if (st.clickCount == 2) {
        int a = p, b = p;
        while (a > 0 && identChar(st.src[static_cast<size_t>(a - 1)])) --a;
        while (b < static_cast<int>(st.src.size()) && identChar(st.src[static_cast<size_t>(b)])) ++b;
        st.anchor = a, st.caret = b;
      } else if (st.clickCount >= 3) {
        st.anchor = lineStart(st.src, p);
        st.caret = std::min(static_cast<int>(st.src.size()), lineEnd(st.src, p) + 1);
      } else {
        st.caret = p;
        if (!io.KeyShift) st.anchor = p;
      }
      st.dragging = true;
      st.wantX = -1;
      st.compOpen = false;
    }
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      st.focused = true;
      ImGui::FocusWindow(win);
      int a, b;
      selRange(st, a, b);
      const int p = hit(m);
      if (a == b || p < a || p > b) st.caret = st.anchor = p;
      ImGui::OpenPopup("##codectx");
    }
  }
  if (st.dragging) {
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) {
        st.caret = hit(m);
        if (m.y < bb.Min.y) st.scroll = std::max(0.0f, st.scroll - lh * 0.5f);
        if (m.y > bb.Max.y) st.scroll = std::min(maxScroll, st.scroll + lh * 0.5f);
      }
    } else {
      st.dragging = false;
    }
  }

  // ---- keyboard ----
  if (st.focused) {
    ImGuiPlatformImeData& ime = g.PlatformImeData;
    ime.WantVisible = !s.readOnly;
    ime.WantTextInput = true;
    {
      float cx, cy;
      posXY(st.caret, &cx, &cy);
      ime.InputPos = ImVec2(cx, cy);
      ime.InputLineHeight = lh;
      ime.ViewportId = win->Viewport ? win->Viewport->ID : 0;
    }
    const bool shift = io.KeyShift, cmd = io.KeyCtrl;
    const bool wordMod = mac ? io.KeyAlt : io.KeyCtrl;
    auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, true); };
    int a, b;
    selRange(st, a, b);
    const bool sel = a != b;
    auto moveTo = [&](int p, bool keepX = false) {
      st.caret = gl::clampSafe(p, 0, static_cast<int>(st.src.size()));
      if (!shift) st.anchor = st.caret;
      if (!keepX) st.wantX = -1;
      st.scrollToCaret = true;
      st.burst = 0;
      st.compOpen = false;
    };
    auto vertical = [&](int dir) {
      const int l = lineOfPos(st.caret);
      if (st.wantX < 0) st.wantX = static_cast<float>(chars(st.src, ls[static_cast<size_t>(l)], st.caret));
      const int nl = l + dir;
      if (nl < 0) return moveTo(0, true);
      if (nl >= nLines) return moveTo(static_cast<int>(st.src.size()), true);
      moveTo(atCol(st.src, ls[static_cast<size_t>(nl)], static_cast<int>(st.wantX)), true);
    };
    const bool compKeys = st.compOpen && !st.comps.empty();
    if (compKeys && pressed(ImGuiKey_DownArrow)) st.compSel = (st.compSel + 1) % static_cast<int>(st.comps.size());
    else if (compKeys && pressed(ImGuiKey_UpArrow)) st.compSel = (st.compSel + static_cast<int>(st.comps.size()) - 1) % static_cast<int>(st.comps.size());
    else if (pressed(ImGuiKey_UpArrow) && !io.KeyAlt) vertical(-1);
    else if (pressed(ImGuiKey_DownArrow) && !io.KeyAlt) vertical(1);
    if (pressed(ImGuiKey_LeftArrow)) moveTo(sel && !shift ? a : wordMod ? wordLeft(st.src, st.caret) : cmd && mac ? lineStart(st.src, st.caret) : prevChar(st.src, st.caret));
    if (pressed(ImGuiKey_RightArrow)) moveTo(sel && !shift ? b : wordMod ? wordRight(st.src, st.caret) : cmd && mac ? lineEnd(st.src, st.caret) : nextChar(st.src, st.caret));
    if (pressed(ImGuiKey_Home)) {
      const int l0 = lineStart(st.src, st.caret);
      const int t0 = l0 + static_cast<int>(leadingSpace(st.src, l0).size());
      moveTo(cmd ? 0 : st.caret == t0 ? l0 : t0);
    }
    if (pressed(ImGuiKey_End)) moveTo(cmd ? static_cast<int>(st.src.size()) : lineEnd(st.src, st.caret));
    if (pressed(ImGuiKey_PageUp)) for (int i = 0; i < 10; ++i) vertical(-1);
    if (pressed(ImGuiKey_PageDown)) for (int i = 0; i < 10; ++i) vertical(1);
    if (cmd && !shift && ImGui::IsKeyPressed(ImGuiKey_A, false)) st.anchor = 0, st.caret = static_cast<int>(st.src.size());
    if (cmd && (ImGui::IsKeyPressed(ImGuiKey_C, false) || ImGui::IsKeyPressed(ImGuiKey_X, false)) && sel) {
      ImGui::SetClipboardText(st.src.substr(static_cast<size_t>(a), static_cast<size_t>(b - a)).c_str());
      if (ImGui::IsKeyPressed(ImGuiKey_X, false) && !s.readOnly) replaceRange(st, a, b, "", "Cut in the script", 3);
    }
    if (!s.readOnly) {
      if (cmd && ImGui::IsKeyPressed(ImGuiKey_V, false))
        if (const char* clip = ImGui::GetClipboardText(); clip && *clip) {
          std::string t(clip);
          t.erase(std::remove(t.begin(), t.end(), '\r'), t.end());
          replaceRange(st, a, b, t, "Paste in the script", 3);
        }
      if (cmd && ImGui::IsKeyPressed(ImGuiKey_Z, false) && h.undo) {
        h.undo(shift);
        st.burst = 0;
      }
      if (cmd && !mac && ImGui::IsKeyPressed(ImGuiKey_Y, false) && h.undo) h.undo(true);
      if (cmd && ImGui::IsKeyPressed(ImGuiKey_Slash, false)) {  // comment / uncomment the lines
        const int l0 = lineOfPos(a), l1 = lineOfPos(std::max(a, b - (b > a ? 1 : 0)));
        bool all = true;
        for (int l = l0; l <= l1; ++l) {
          const int q = ls[static_cast<size_t>(l)] + static_cast<int>(leadingSpace(st.src, ls[static_cast<size_t>(l)]).size());
          all = all && q < static_cast<int>(st.src.size()) && st.src[static_cast<size_t>(q)] == '#';
        }
        std::string out = st.src;
        for (int l = l1; l >= l0; --l) {
          const int q = ls[static_cast<size_t>(l)] + static_cast<int>(leadingSpace(st.src, ls[static_cast<size_t>(l)]).size());
          if (all) out.erase(static_cast<size_t>(q), q + 1 < static_cast<int>(out.size()) && out[static_cast<size_t>(q + 1)] == ' ' ? 2u : 1u);
          else out.insert(static_cast<size_t>(q), "# ");
        }
        st.src = out;
        st.anchor = ls[static_cast<size_t>(l0)];
        st.caret = std::min(static_cast<int>(st.src.size()), lineEnd(st.src, st.anchor + (l1 > l0 ? 0 : 0)));
        noteEdit(st, all ? "Uncomment in the script" : "Comment in the script", 3);
      }
      if (cmd && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) st.submit = true;
      if (!cmd && !io.InputQueueCharacters.empty()) {
        for (ImWchar c : io.InputQueueCharacters) {
          if (c == '\n' || c == '\r' || c == '\t' || c < 32 || c == 127) continue;
          char u8[5] = {};
          ImTextCharToUtf8(u8, c);
          typeChar(st, u8, h);
        }
        io.InputQueueCharacters.resize(0);
      }
      if (!cmd && (pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter))) {
        if (!(compKeys && acceptCompletion(st))) newline(st, h);
      }
      selRange(st, a, b);
      if (pressed(ImGuiKey_Backspace)) {
        if (a != b) replaceRange(st, a, b, "", "Delete in the script", 2);
        else if (a > 0) {
          const int l0 = lineStart(st.src, a);
          const std::string lead = leadingSpace(st.src, l0);
          int from = prevChar(st.src, a);
          if (a - l0 <= static_cast<int>(lead.size()) && a - l0 >= s.indent) from = a - ((a - l0 - 1) % s.indent + 1);  // a whole indent step
          if (wordMod) from = wordLeft(st.src, a);
          replaceRange(st, from, a, "", "Delete in the script", 2);
        }
        if (st.compOpen) refreshCompletion(st, h);
      }
      if (pressed(ImGuiKey_Delete)) {
        if (a != b) replaceRange(st, a, b, "", "Delete in the script", 2);
        else if (a < static_cast<int>(st.src.size())) replaceRange(st, a, wordMod ? wordRight(st.src, a) : nextChar(st.src, a), "", "Delete in the script", 2);
        st.compOpen = false;
      }
      if (ImGui::IsKeyPressed(ImGuiKey_Tab, true)) {
        selRange(st, a, b);
        const int l0 = lineOfPos(a), l1 = lineOfPos(std::max(a, b - 1));
        if (compKeys && !shift) {
          acceptCompletion(st);
        } else if (a != b && (l1 > l0 || shift)) {  // indent / outdent the lines
          std::string out = st.src;
          for (int l = l1; l >= l0; --l) {
            const size_t q = static_cast<size_t>(ls[static_cast<size_t>(l)]);
            if (shift) {
              size_t n = 0;
              while (n < static_cast<size_t>(s.indent) && q + n < out.size() && out[q + n] == ' ') ++n;
              out.erase(q, n);
            } else {
              out.insert(q, std::string(static_cast<size_t>(s.indent), ' '));
            }
          }
          st.src = out;
          st.anchor = ls[static_cast<size_t>(l0)];
          st.caret = lineEnd(st.src, st.anchor);
          for (int l = l0; l < l1; ++l) st.caret = lineEnd(st.src, st.caret + 1);
          noteEdit(st, shift ? "Outdent in the script" : "Indent in the script", 3);
        } else if (shift) {
          const int l0s = lineStart(st.src, a);
          int n = 0;
          while (n < s.indent && l0s + n < static_cast<int>(st.src.size()) && st.src[static_cast<size_t>(l0s + n)] == ' ') ++n;
          if (n > 0) {
            st.src.erase(static_cast<size_t>(l0s), static_cast<size_t>(n));
            st.caret = st.anchor = std::max(l0s, a - n);
            noteEdit(st, "Outdent in the script", 3);
          }
        } else {
          int from = 0;
          const std::string w = wordBefore(st, &from);
          const std::string snip = h.snippet && !w.empty() ? h.snippet(w) : std::string();
          if (!snip.empty()) {
            const std::string ind = leadingSpace(st.src, lineStart(st.src, from));
            std::string t;
            for (char c : snip) t += c == '\n' ? "\n" + ind : std::string(1, c);
            insertMarked(st, from, st.caret, t, "Insert a template in the script");
          } else {
            const int col = a - lineStart(st.src, a);
            replaceRange(st, a, b, std::string(static_cast<size_t>(s.indent - col % s.indent), ' '), "Indent in the script", 1);
          }
        }
        st.compOpen = false;
      }
      if (io.KeyAlt && !cmd && (ImGui::IsKeyPressed(ImGuiKey_UpArrow) || ImGui::IsKeyPressed(ImGuiKey_DownArrow))) {  // move the line
        const int dir = ImGui::IsKeyPressed(ImGuiKey_UpArrow) ? -1 : 1;
        const int l = lineOfPos(st.caret), o = l + dir;
        if (o >= 0 && o < nLines) {
          std::vector<std::string> L;
          for (int i = 0; i < nLines; ++i) {
            const int e = i + 1 < nLines ? ls[static_cast<size_t>(i + 1)] - 1 : static_cast<int>(st.src.size());
            L.push_back(st.src.substr(static_cast<size_t>(ls[static_cast<size_t>(i)]), static_cast<size_t>(e - ls[static_cast<size_t>(i)])));
          }
          const int col = chars(st.src, ls[static_cast<size_t>(l)], st.caret);
          std::swap(L[static_cast<size_t>(l)], L[static_cast<size_t>(o)]);
          std::string out;
          for (int i = 0; i < nLines; ++i) out += L[static_cast<size_t>(i)] + (i + 1 < nLines ? "\n" : "");
          st.src = out;
          setCaret(st, o + 1, col + 1);
          noteEdit(st, "Move a line in the script", 3);
        }
      }
    } else {
      io.InputQueueCharacters.resize(0);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
      if (st.compOpen) st.compOpen = false;
      else if (st.caret != st.anchor) st.anchor = st.caret;
      else st.focused = false;
    }
  }

  // the line table again after this frame's edits
  if (st.changed) {
    ls.assign(1, 0);
    for (int i = 0; i < static_cast<int>(st.src.size()); ++i)
      if (st.src[static_cast<size_t>(i)] == '\n') ls.push_back(i + 1);
  }
  const int nL = static_cast<int>(ls.size());
  const int curLine = lineOfPos(st.caret);
  if (st.scrollToCaret) {
    float cx, cy;
    posXY(st.caret, &cx, &cy);
    const float top = cy - p0.y + st.scroll - padY;
    if (top < st.scroll) st.scroll = top;
    if (top + lh + padY * 2.0f > st.scroll + size.y) st.scroll = top + lh + padY * 2.0f - size.y;
    const float xx = cx - textX0 + st.scrollX;
    if (xx < st.scrollX) st.scrollX = std::max(0.0f, xx - cw * 4.0f);
    if (xx > st.scrollX + viewW - cw) st.scrollX = xx - viewW + cw * 4.0f;
    st.scroll = gl::clampSafe(st.scroll, 0.0f, std::max(0.0f, lh * static_cast<float>(nL) + padY * 2.0f - size.y));
    st.scrollToCaret = false;
  }

  // ---- draw ----
  st.paneMin = bb.Min, st.paneMax = bb.Max;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const bool dark = P.surface800 != 0 && theme::isDark();
  const float r = 6.0f * k;
  dl->AddRectFilled(bb.Min, bb.Max, P.field, r);
  dl->AddRectFilled(bb.Min, ImVec2(bb.Min.x + gutter, bb.Max.y), theme::withAlpha(P.ink, dark ? 0.035f : 0.03f), r, ImDrawFlags_RoundCornersLeft);
  dl->AddLine(ImVec2(bb.Min.x + gutter, bb.Min.y), ImVec2(bb.Min.x + gutter, bb.Max.y), theme::withAlpha(P.line, 0.8f), 1.0f);
  dl->AddRect(bb.Min, bb.Max, st.focused ? theme::withAlpha(P.accent, 0.85f) : P.line, r, 0, 1.0f);
  dl->PushClipRect(ImVec2(bb.Min.x + 1, bb.Min.y + 1), ImVec2(bb.Max.x - 1, bb.Max.y - 1), true);
  const int first = std::max(0, static_cast<int>((st.scroll - padY) / lh) - 1);
  const int last = std::min(nL - 1, static_cast<int>((st.scroll + size.y) / lh) + 1);
  int sa, sb;
  selRange(st, sa, sb);
  std::vector<Span> spans;
  const ImU32 selCol = theme::litRole(theme::role::kSlice, dark ? 0.30f : 0.28f);
  const float textPad = (lh - fs) * 0.5f;
  if (st.src.empty() && s.placeholder) dl->AddText(font, fs, ImVec2(textX0, p0.y + padY + textPad), P.textFaint, s.placeholder);
  st.hoverMark = -1;
  for (int l = first; l <= last; ++l) {
    const int l0 = ls[static_cast<size_t>(l)], l1 = l + 1 < nL ? ls[static_cast<size_t>(l + 1)] - 1 : static_cast<int>(st.src.size());
    const float y = std::round(p0.y + padY - st.scroll + lh * static_cast<float>(l));
    if (l == curLine && st.focused)
      dl->AddRectFilled(ImVec2(bb.Min.x + gutter + 1, y), ImVec2(bb.Max.x - 1, y + lh), theme::withAlpha(P.ink, dark ? 0.05f : 0.04f));
    // selection
    if (sb > l0 && sa <= l1 && sa != sb) {
      const float x0 = textX0 - st.scrollX + cw * static_cast<float>(chars(st.src, l0, std::max(sa, l0)));
      float x1 = textX0 - st.scrollX + cw * static_cast<float>(chars(st.src, l0, std::min(sb, l1)));
      if (sb > l1) x1 += cw * 0.6f;
      dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + lh), selCol);
    }
    // text
    const std::string line = st.src.substr(static_cast<size_t>(l0), static_cast<size_t>(l1 - l0));
    spans.clear();
    if (h.colour) h.colour(line, spans);
    int at = 0;
    auto run = [&](int from, int to, ImU32 col) {
      if (to <= from) return;
      const float x = textX0 - st.scrollX + cw * static_cast<float>(chars(line, 0, from));
      dl->AddText(font, fs, ImVec2(x, std::floor(y + textPad)), col, line.c_str() + from, line.c_str() + to);
    };
    for (const Span& sp : spans) {
      const int s0 = gl::clampSafe(sp.start, at, static_cast<int>(line.size())), s1 = gl::clampSafe(sp.start + sp.len, s0, static_cast<int>(line.size()));
      run(at, s0, P.text);
      run(s0, s1, sp.col ? sp.col : P.text);
      at = s1;
    }
    run(at, static_cast<int>(line.size()), P.text);
  }
  // marks: squiggles under the range, a dot in the gutter
  std::vector<int> markLines;
  for (size_t i = 0; i < st.marks.size(); ++i) {
    const Mark& mk = st.marks[i];
    const int l = mk.line - 1;
    if (l < 0 || l >= nL) continue;
    const int l0 = ls[static_cast<size_t>(l)], l1 = l + 1 < nL ? ls[static_cast<size_t>(l + 1)] - 1 : static_cast<int>(st.src.size());
    const int b0 = std::min(l1, l0 + std::max(0, mk.col - 1)), b1 = std::min(l1, b0 + std::max(1, mk.len));
    const float x0 = textX0 - st.scrollX + cw * static_cast<float>(chars(st.src, l0, b0));
    const float x1 = std::max(x0 + cw, textX0 - st.scrollX + cw * static_cast<float>(chars(st.src, l0, b1)));
    const float y = std::round(p0.y + padY - st.scroll + lh * static_cast<float>(l + 1)) - 2.0f * k;
    const ImU32 col = mk.warning ? P.hot : P.danger;
    const float step = 2.0f * k;
    ImVec2 prev(x0, y);
    for (float x = x0 + step; x <= x1 + 0.5f; x += step) {
      const ImVec2 q(x, y + ((static_cast<int>((x - x0) / step) & 1) ? -1.5f * k : 0.0f));
      dl->AddLine(prev, q, col, std::max(1.0f, k));
      prev = q;
    }
    if (hovered && m.x >= x0 && m.x <= x1 && m.y >= y - lh && m.y <= y + 3.0f * k) st.hoverMark = static_cast<int>(i);
    markLines.push_back(l);
  }
  dl->PopClipRect();
  // gutter: numbers, the current line, error dots
  // K-488: the numbers' top below the code's (text is drawn from a whole-px top) so both share a baseline, and
  // the middle of a digit's ink below that top (the error dot's centre)
  float numTop = std::round((fs - fs * 0.92f) * 0.5f), numMid = fs * 0.46f, codeBase = fs, numBase = fs * 0.92f;
  {
    ImFontBaked* b0 = font->GetFontBaked(fs);
    ImFontBaked* b1 = font->GetFontBaked(fs * 0.92f);
    const ImFontGlyph* g0 = b0 ? b0->FindGlyph('1') : nullptr;
    const ImFontGlyph* g1 = b1 ? b1->FindGlyph('1') : nullptr;
    if (g0 && g1) numTop = std::round(g0->Y1 - g1->Y1), numMid = (g1->Y0 + g1->Y1) * 0.5f, codeBase = g0->Y1, numBase = g1->Y1;
  }
  static const bool trace = std::getenv("GRIDLINE_EDITOR_GEO") != nullptr;  // tests: where a marked line's parts landed
  dl->PushClipRect(bb.Min, ImVec2(bb.Min.x + gutter, bb.Max.y), true);
  char num[16];
  for (int l = first; l <= last; ++l) {
    const float y = std::round(p0.y + padY - st.scroll + lh * static_cast<float>(l));
    std::snprintf(num, sizeof num, "%d", l + 1);
    const float tw = font->CalcTextSizeA(fs * 0.92f, FLT_MAX, 0.0f, num).x;
    // K-488: the number on its line's baseline (centring the smaller size left it half a px above the code's)
    dl->AddText(font, fs * 0.92f, ImVec2(bb.Min.x + gutter - 8.0f * k - tw, std::floor(y + textPad) + numTop), l == curLine ? P.textDim : P.textFaint, num);
    bool err = false, warn = false;
    for (size_t i = 0; i < st.marks.size(); ++i)
      if (st.marks[i].line - 1 == l) (st.marks[i].warning ? warn : err) = true;
    if (err || warn) dl->AddCircleFilled(ImVec2(bb.Min.x + 7.0f * k, std::floor(y + textPad) + numTop + numMid), 3.0f * k, err ? P.danger : P.hot, 12);
    if (trace && (err || warn)) {
      // (screen px from the line's top: text is drawn from a whole-px top, so the baselines are top + glyph bottom)
      const float top = std::floor(y + textPad), nTop = std::floor(top + numTop);
      std::fprintf(stderr, "codeedit gutter line %d code %.1f number %.1f dot %.1f mid %.1f\n", l + 1, static_cast<double>(top + codeBase - y),
                   static_cast<double>(nTop + numBase - y), static_cast<double>(top + numTop + numMid - y), static_cast<double>(nTop + numMid - y));
    }
    if (hovered && (err || warn) && m.x < bb.Min.x + gutter && m.y >= y && m.y < y + lh)
      for (size_t i = 0; i < st.marks.size(); ++i)
        if (st.marks[i].line - 1 == l) st.hoverMark = static_cast<int>(i);
  }
  dl->PopClipRect();
  // caret
  if (st.focused) {
    float cx, cy;
    posXY(st.caret, &cx, &cy);
    const bool on = motion::blink(ImGui::GetTime(), 1.06, 0.62 / 1.06, std::max(0.0, st.lastEditT)) || st.lastEditT < 0;  // K-475 A1
    if (on && cx >= textX0 - 1.0f && cx <= bb.Max.x && cy >= bb.Min.y - lh && cy <= bb.Max.y)
      dl->AddRectFilled(ImVec2(std::round(cx), cy + 2.0f * k), ImVec2(std::round(cx) + std::max(1.0f, 1.6f * k), cy + lh - 2.0f * k), P.hot);
  }
  if (st.hoverMark >= 0 && !st.dragging) {
    const Mark& mk = st.marks[static_cast<size_t>(st.hoverMark)];
    ImGui::SetTooltip("%s %d: %s", i18n::tr("Line"), mk.line, mk.msg.c_str());
  }
  // signature help over the caret line
  ImDrawList* fg = ImGui::GetForegroundDrawList(win->Viewport);
  std::string callName;
  int argIdx = 0;
  if (st.focused && h.signature && !st.compOpen && callAt(st.src, st.caret, callName, argIdx)) {
    const std::string sig = h.signature(callName, argIdx);
    if (!sig.empty()) {
      float cx, cy;
      posXY(st.caret, &cx, &cy);
      const float sfs = std::max(11.0f * k, fs * 0.92f);
      const ImVec2 ts = font->CalcTextSizeA(sfs, FLT_MAX, 0.0f, sig.c_str());
      ImVec2 q0(std::min(cx, bb.Max.x - ts.x - 16.0f * k), cy - ts.y - 10.0f * k);
      if (q0.y < bb.Min.y) q0.y = cy + lh + 4.0f * k;
      fg->AddRectFilled(q0, ImVec2(q0.x + ts.x + 16.0f * k, q0.y + ts.y + 8.0f * k), theme::popupBg(P), 5.0f * k);
      fg->AddRect(q0, ImVec2(q0.x + ts.x + 16.0f * k, q0.y + ts.y + 8.0f * k), P.lineStrong, 5.0f * k);
      fg->AddText(font, sfs, ImVec2(q0.x + 8.0f * k, q0.y + 4.0f * k), P.textDim, sig.c_str());
    }
  }
  // completion list
  if (compBB.GetWidth() > 0 && st.compOpen) {
    const float rowH = std::round(24.0f * k);
    fg->AddRectFilled(ImVec2(compBB.Min.x + 2 * k, compBB.Min.y + 3 * k), ImVec2(compBB.Max.x + 2 * k, compBB.Max.y + 3 * k), IM_COL32(0, 0, 0, dark ? 90 : 40), 7.0f * k);
    fg->AddRectFilled(compBB.Min, compBB.Max, theme::popupBg(P), 7.0f * k);
    fg->AddRect(compBB.Min, compBB.Max, P.lineStrong, 7.0f * k);
    const int n = std::min(kRows, static_cast<int>(st.comps.size()));
    const float lfs = std::max(11.5f * k, fs * 0.95f), dfs = 11.0f * k;
    for (int i = 0; i < n; ++i) {
      const int ri = compTop + i;
      const Completion& c = st.comps[static_cast<size_t>(ri)];
      const ImVec2 r0(compBB.Min.x + 4 * k, compBB.Min.y + 4 * k + rowH * static_cast<float>(i));
      const ImVec2 r1(compBB.Max.x - 4 * k, r0.y + rowH);
      if (ri == st.compSel) fg->AddRectFilled(r0, r1, theme::withAlpha(P.hot, dark ? 0.22f : 0.18f), 4.0f * k);
      fg->PushClipRect(r0, r1, true);
      fg->AddText(font, lfs, ImVec2(r0.x + 8 * k, r0.y + (rowH - lfs) * 0.5f), theme::litRole(theme::role::kGraph), c.label.c_str());
      const float dw = ImGui::GetFont()->CalcTextSizeA(dfs, FLT_MAX, 0.0f, c.detail.c_str()).x;
      fg->AddText(ImGui::GetFont(), dfs, ImVec2(r1.x - 8 * k - dw, r0.y + (rowH - dfs) * 0.5f), P.textDim, c.detail.c_str());
      fg->PopClipRect();
    }
  }
  // context menu
  if (ImGui::BeginPopup("##codectx")) {
    int a, b;
    selRange(st, a, b);
    const bool sel = a != b;
    if (ImGui::MenuItem(i18n::tr("Undo"), keys::shownText("Ctrl+Z"), false, h.undo != nullptr)) h.undo(false);
    if (ImGui::MenuItem(i18n::tr("Redo"), keys::shownText("Ctrl+Shift+Z"), false, h.undo != nullptr)) h.undo(true);
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr(C_("clipboard", "Cut")), keys::shownText("Ctrl+X"), false, sel && !s.readOnly)) {
      ImGui::SetClipboardText(st.src.substr(static_cast<size_t>(a), static_cast<size_t>(b - a)).c_str());
      replaceRange(st, a, b, "", "Cut in the script", 3);
    }
    if (ImGui::MenuItem(i18n::tr("Copy"), keys::shownText("Ctrl+C"), false, sel))
      ImGui::SetClipboardText(st.src.substr(static_cast<size_t>(a), static_cast<size_t>(b - a)).c_str());
    const char* clip = ImGui::GetClipboardText();
    if (ImGui::MenuItem(i18n::tr("Paste"), keys::shownText("Ctrl+V"), false, clip && *clip && !s.readOnly)) {
      std::string t(clip);
      t.erase(std::remove(t.begin(), t.end(), '\r'), t.end());
      replaceRange(st, a, b, t, "Paste in the script", 3);
    }
    if (ImGui::MenuItem(i18n::tr("Select all"), keys::shownText("Ctrl+A"))) st.anchor = 0, st.caret = static_cast<int>(st.src.size());
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Comment or uncomment lines"), keys::shownText("Ctrl+/"), false, !s.readOnly)) {
      const int l0 = lineOfPos(a), l1 = lineOfPos(std::max(a, b - (b > a ? 1 : 0)));
      std::string out = st.src;
      bool all = true;
      for (int l = l0; l <= l1; ++l) {
        const int q = ls[static_cast<size_t>(l)] + static_cast<int>(leadingSpace(st.src, ls[static_cast<size_t>(l)]).size());
        all = all && q < static_cast<int>(st.src.size()) && st.src[static_cast<size_t>(q)] == '#';
      }
      for (int l = l1; l >= l0; --l) {
        const int q = ls[static_cast<size_t>(l)] + static_cast<int>(leadingSpace(st.src, ls[static_cast<size_t>(l)]).size());
        if (all) out.erase(static_cast<size_t>(q), q + 1 < static_cast<int>(out.size()) && out[static_cast<size_t>(q + 1)] == ' ' ? 2u : 1u);
        else out.insert(static_cast<size_t>(q), "# ");
      }
      st.src = out;
      st.caret = st.anchor = std::min(st.caret, static_cast<int>(st.src.size()));
      noteEdit(st, "Comment in the script", 3);
    }
    if (ImGui::MenuItem(i18n::tr("Apply now"), keys::shownText("Ctrl+Enter"), false, !s.readOnly)) st.submit = true;
    ImGui::EndPopup();
  }
  if (hovered && h.hint && !st.dragging)
    h.hint(i18n::tr("Type a script \xC2\xB7 Tab completes or expands a template \xC2\xB7 Ctrl+Enter applies \xC2\xB7 Ctrl+/ comments lines"));
  return st.changed;
}

}  // namespace gl::codeedit
