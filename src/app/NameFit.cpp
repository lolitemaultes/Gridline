// Gridline - K-525: a name in a narrow place. See NameFit.h.
#include "NameFit.h"
#include <algorithm>
#include <cmath>
#include "../../third_party/imgui/imgui_internal.h"

namespace gl::namefit {

std::string fit(ImFont* font, float size, const char* text, float maxW, bool* faded, bool words) {
  if (faded) *faded = false;
  if (!font) font = ImGui::GetFont();
  if (size <= 0) size = ImGui::GetFontSize();
  const std::string t = text ? text : "";
  if (t.empty() || font->CalcTextSizeA(size, 1e9f, 0, t.c_str()).x <= maxW) return t;
  for (size_t sp = words ? t.rfind(' ') : std::string::npos; sp != std::string::npos && sp > 0; sp = t.rfind(' ', sp - 1)) {
    std::string head = t.substr(0, sp);
    while (!head.empty() && (head.back() == ' ' || head.back() == '-' || head.back() == '&' || head.back() == ':')) head.pop_back();
    if (!head.empty() && font->CalcTextSizeA(size, 1e9f, 0, head.c_str()).x <= maxW) return head;
  }
  if (faded) *faded = true;
  return t;
}

namespace {
// The faded name's leading glyphs that end inside maxW: their byte count, letters and width.
struct Cut {
  size_t n = 0;
  int letters = 0;
  float used = 0;
};
Cut cutAt(ImFont* font, float size, const std::string& s, float maxW) {
  Cut c;
  for (size_t at = 0; at < s.size();) {
    unsigned int ch = 0;
    const int len = ImTextCharFromUtf8(&ch, s.c_str() + at, s.c_str() + s.size());
    if (len <= 0) break;
    const float wNext = font->CalcTextSizeA(size, 1e9f, 0, s.c_str(), s.c_str() + at + static_cast<size_t>(len)).x;
    if (wNext > maxW) break;
    at += static_cast<size_t>(len), c.n = at, c.used = wNext, ++c.letters;
  }
  while (c.n > 0 && s[c.n - 1] == ' ') --c.n, --c.letters;
  return c;
}
}  // namespace

bool shows(ImFont* font, float size, float maxW, const char* text, bool words, int minLetters) {
  if (!font) font = ImGui::GetFont();
  if (size <= 0) size = ImGui::GetFontSize();
  bool faded = false;
  const std::string s = fit(font, size, text, maxW, &faded, words);
  if (s.empty() || maxW <= 0) return false;
  if (!faded) return true;
  const Cut c = cutAt(font, size, s, maxW);
  return c.n > 0 && c.letters >= minLetters;
}

bool fades(ImFont* font, float size, float maxW, const char* text, bool words) {
  bool faded = false;
  fit(font, size, text, maxW, &faded, words);
  return faded;
}

namespace {
// The strike's line: through the middle of the lower-case letters, on a whole pixel row.
float strikeY(ImVec2 pos, float size) { return std::round(pos.y + size * 0.52f) + 0.5f; }
}  // namespace

float draw(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, float maxW, ImU32 col, const char* text, bool words, int minLetters,
           bool strike) {
  if (!font) font = ImGui::GetFont();
  if (size <= 0) size = ImGui::GetFontSize();
  bool faded = false;
  const std::string s = fit(font, size, text, maxW, &faded, words);
  if (s.empty() || maxW <= 0) return 0;
  if (!faded) {
    dl->AddText(font, size, pos, col, s.c_str());
    const float w = font->CalcTextSizeA(size, 1e9f, 0, s.c_str()).x;
    if (strike) dl->AddLine(ImVec2(pos.x, strikeY(pos, size)), ImVec2(pos.x + w, strikeY(pos, size)), col, 1.0f);
    return w;
  }
  // Only the glyphs that end inside maxW are drawn (no clip rectangle: nothing is cut through a glyph);
  // the last pixels fade to nothing (each vertex's alpha scaled by its distance to the end).
  const Cut cut = cutAt(font, size, s, maxW);
  const size_t n = cut.n;
  const float used = cut.used;
  if (n == 0 || cut.letters < minLetters) return 0;
  const float fadeW = std::min(kFadeW, used * 0.5f), x1 = pos.x + used, x0 = x1 - fadeW;
  const int v0 = dl->VtxBuffer.Size;
  dl->AddText(font, size, pos, col, s.c_str(), s.c_str() + n);
  if (strike) {  // in two pieces split where the fade starts, so its vertices take the text's ramp (one quad would spread it)
    const float y = strikeY(pos, size);
    if (x0 > pos.x) dl->AddLine(ImVec2(pos.x, y), ImVec2(x0, y), col, 1.0f);
    dl->AddLine(ImVec2(std::max(pos.x, x0), y), ImVec2(x1, y), col, 1.0f);
  }
  for (int i = v0; i < dl->VtxBuffer.Size; ++i) {
    ImDrawVert& v = dl->VtxBuffer[i];
    if (v.pos.x <= x0) continue;
    const float k = kFadeFloor + (1.0f - kFadeFloor) * std::clamp((x1 - v.pos.x) / fadeW, 0.0f, 1.0f);
    const ImU32 al = static_cast<ImU32>(static_cast<float>((v.col >> IM_COL32_A_SHIFT) & 0xFF) * k);
    v.col = (v.col & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
  }
  return used;
}

}  // namespace gl::namefit
