// Gridline — K-522: the channel window's pages as cards on one grid, see CardFlow.h.
#include "CardFlow.h"
#include <algorithm>
#include <cmath>
#include "../core/I18n.h"
#include "App.h"
#include "DialogLayout.h"
#include "PageProbe.h"
#include "Theme.h"
#include "Widgets.h"

namespace gl::cards {

using theme::pal;

Metrics metrics(App& a) {
  Metrics m;
  m.fh = std::ceil(ImGui::GetFrameHeight() - 0.01f);
  if (ui::FormColumnIndent() > 0) {
    m.headH = ImGui::GetTextLineHeight();
  } else {
    ImGui::PushFont(a.fontMono, theme::kFontLabel);
    m.headH = ImGui::GetTextLineHeight();
    ImGui::PopFont();
  }
  m.headH = std::ceil(m.headH - 0.01f);
  return m;
}

float toggleWidth(const char* label) {
  const float need = ImGui::CalcTextSize(i18n::tr(label)).x + 2 * ImGui::GetStyle().FramePadding.x + 4;
  return std::ceil((need + kGap) / kCell) * kCell - kGap;
}

float toggleRowWidth(std::initializer_list<const char*> labels) {
  float w = 0;
  for (const char* l : labels) w = std::max(w, toggleWidth(l));
  return w;
}

float pageWidth(float width, float minContent) { return std::floor(std::max(width, minContent + 2 * kPadX) / kGap) * kGap; }

float layout(std::vector<Card>& cards, ImVec2 o, float W, const Metrics& m) {
  std::vector<std::vector<size_t>> rows;
  float x = 0;
  for (size_t k = 0; k < cards.size(); ++k) {
    const float cw = cards[k].minW + 2 * kPadX;
    if (rows.empty() || x + cw > W + 0.5f || cards[k].ownRow) {
      rows.emplace_back();
      x = 0;
    }
    rows.back().push_back(k);
    x += cw + kGap;
  }
  float y = o.y;
  const float top = kPadTop + m.headH + kGap;
  for (const auto& row : rows) {
    float cx = o.x, h = 0;
    for (size_t i = 0; i < row.size(); ++i) {
      Card& c = cards[row[i]];
      c.at = ImVec2(cx, y);
      c.w = i + 1 == row.size() ? o.x + W - cx : c.minW + 2 * kPadX;
      c.c0 = ImVec2(cx + kPadX, y + top);
      cx += c.w + kGap;
      h = std::max(h, c.contentH ? c.contentH(c.w - 2 * kPadX) : 0.0f);
    }
    for (size_t k : row) cards[k].h = top + h + kPadBottom;
    y += top + h + kPadBottom + kGap;
  }
  return rows.empty() ? o.y : y - kGap;
}

void draw(const std::vector<Card>& cards) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  for (const Card& c : cards) {
    const ImVec2 p1(c.at.x + c.w, c.at.y + c.h);
    dl->AddRectFilled(c.at, p1, P.surface800, 7);
    dl->AddRect(c.at, p1, theme::mix(P.surface800, P.text, 0.07f), 7);
    pageprobe::card(c.at, p1);
    ImGui::SetCursorScreenPos(ImVec2(c.at.x + kPadX, c.at.y + kPadTop));
    ui::Label(c.title);
    pageprobe::head(i18n::tr(c.title));
  }
}

bool knobCell(App& a, const char* key, ImVec2 at, double& v, const ParamDesc& d, bool bipolar, const std::string& value, bool* released,
              const char* name) {
  const auto& P = pal();
  const float cx = std::round(at.x + kCell * 0.5f);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::PushID(key);
  ImFont* uf = ImGui::GetFont();
  auto centred = [&](ImFont* f, const std::string& t, float y, ImU32 col) {
    const float tw = f->CalcTextSizeA(11.0f, 1e9f, 0, t.c_str()).x;
    if (tw > kCell) theme::textEllipsis(dl, f, 11.0f, ImVec2(at.x, y), kCell, col, t.c_str());
    else dl->AddText(f, 11.0f, ImVec2(std::round(cx - tw * 0.5f), y), col, t.c_str());
  };
  const std::string shown = name ? std::string(name) : d.name;
  centred(uf, shown, at.y, P.text);  // K-518 (user approved 2026-12-10): a control's name at full ink (4.5:1 on a card)
  ImGui::SetCursorScreenPos(ImVec2(cx - kKnobR, at.y + kKnobOff));
  const bool changed = ui::Knob("k", &v, d, kKnobR, nullptr, bipolar, released);
  if (shown != d.name && ImGui::IsItemHovered() && !ImGui::IsItemActive()) ui::Tooltip(d.name.c_str());
  centred(a.fontMono ? a.fontMono : uf, value, at.y + kValueOff, P.text);
  ImGui::PopID();
  return changed;
}

}  // namespace gl::cards
