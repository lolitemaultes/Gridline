// Gridline - GitHub #117: Search settings (see SettingsSearchUi.h).
#include "SettingsSearchUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/A11y.h"
#include "../core/ClampSafe.h"
#include "../core/I18n.h"
#include "A11yTree.h"
#include "App.h"
#include "GsfLive.h"
#include "CommandPaletteUi.h"
#include "Keys.h"
#include "SettingsPages.h"
#include "Theme.h"
#include "Widgets.h"

namespace gl::settingssearch {

struct State {
  char query[128] = "";
  bool ready = false, focus = false, scrollToSel = false;
  std::vector<cmdpal::Entry> rows;
  std::vector<int> pages;
  std::vector<cmdpal::Ranked> hits;
  int sel = 0;
  ImGuiID field = 0;
  // Dev checks: what the last frame drew.
  bool active = false;
  int page = 0, reads = 0;
  ImVec2 fieldAt, clearAt, row2At;
};
namespace {

using theme::pal;

constexpr float kFieldH = 28.0f, kRowH = 30.0f, kRowPad = 12.0f;

State& stateOf(App& a) {
  if (!a.settingsSearch) a.settingsSearch = std::make_shared<State>();
  return *a.settingsSearch;
}

void rank(State& S) {
  S.hits = S.ready && S.query[0] ? cmdpal::rank(S.rows, S.query, {}) : std::vector<cmdpal::Ranked>{};
  S.sel = 0;
  S.scrollToSel = true;
}

void openHit(App& a, State& S, int hit) {
  const size_t row = static_cast<size_t>(S.hits[static_cast<size_t>(hit)].index);
  cmdpalette::openSetting(a, S.pages[row], S.rows[row].label);
  reset(a);
}

void moveKeys(State& S) {
  const int last = static_cast<int>(S.hits.size()) - 1;
  if (last < 0) return;
  const int pageRows = std::max(1, static_cast<int>(ImGui::GetContentRegionAvail().y / kRowH) - 2);
  int to = S.sel;
  if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) ++to;
  if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) --to;
  if (ImGui::IsKeyPressed(ImGuiKey_PageDown, true)) to += pageRows;
  if (ImGui::IsKeyPressed(ImGuiKey_PageUp, true)) to -= pageRows;
  to = gl::clampSafe(to, 0, last);
  if (to != S.sel) S.sel = to, S.scrollToSel = true;
}

void drawNothing(App& a, const State& S) {
  const auto& P = pal();
  ImGui::PushFont(a.fontBold, 0.0f);
  ImGui::PushTextWrapPos(0.0f);
  ImGui::Text(i18n::tr("No setting matches \"%s\""), S.query);
  ImGui::PopFont();
  ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textDim));
  if (const char* key = cmdpalette::available() ? keys::label("view.commandPalette") : nullptr; key && *key)
    ImGui::Text(i18n::tr("Try another word, or press %s to search commands and plugins too."), key);
  else
    ImGui::TextUnformatted(i18n::tr("Try another word."));
  ImGui::PopStyleColor();
  ImGui::PopTextWrapPos();
}

}  // namespace

void reset(App& a) {
  if (!a.settingsSearch) return;
  State& S = stateOf(a);
  S.query[0] = 0;
  S.ready = false;
  S.rows.clear();
  S.pages.clear();
  rank(S);
  if (S.field && ImGui::GetActiveID() == S.field) {
    if (ImGuiInputTextState* text = ImGui::GetInputTextState(S.field)) text->EditedBefore = false;  // else ImGui puts the typed text back
    ImGui::ClearActiveID();
  }
  S.active = false;
}

void prepare(App& a) {
  State& S = stateOf(a);
  if (S.ready || !S.query[0]) return;
  cmdpalette::settingRows(a, S.rows, S.pages);
  S.ready = true;
  ++S.reads;
  rank(S);
}

bool drawField(App& a, int page) {
  State& S = stateOf(a);
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(kFieldH + 2, std::floor((kFieldH - ImGui::GetFontSize()) * 0.5f)));
  ImGui::SetNextItemWidth(w);
  if (S.focus) ImGui::SetKeyboardFocusHere();
  S.focus = false;
  ImGui::SetNextItemAllowOverlap();
  const bool edited =
      ImGui::InputTextWithHint("##settingssearch", i18n::tr("Search settings"), S.query, sizeof S.query, ImGuiInputTextFlags_EscapeClearsAll);
  ImGui::PopStyleVar();
  S.field = ImGui::GetItemID();
  gsf::live::item("search");
  S.active = ImGui::IsItemActive();
  S.page = page;
  const bool ended = ImGui::IsItemDeactivated();
  ui::FocusRing();
  if (edited) {
    if (!S.query[0]) S.ready = false;
    rank(S);
  }
  ui::drawIcon(dl, ui::Icon::Search, ImVec2(p.x + 16, p.y + kFieldH * 0.5f), 12, P.textDim);
  S.fieldAt = ImVec2(p.x + w * 0.5f, p.y + kFieldH * 0.5f);
  S.clearAt = ImVec2(p.x + w - kFieldH * 0.5f, p.y + kFieldH * 0.5f);
  if (S.query[0]) {
    ImGui::SetCursorScreenPos(ImVec2(p.x + w - kFieldH + 2, p.y + 2));
    if (ui::IconButton("##clearsearch", ui::Icon::Close, false, kFieldH - 4, "Clear the search (Esc)")) {
      reset(a);
      S.focus = true;
    }
  }
  if (S.active) moveKeys(S);
  if (S.active && cmdpalette::available() && keys::pressedOverText("view.commandPalette")) cmdpalette::open(a);
  if (S.query[0] && (S.active || ended) && keys::enterPressed()) {
    if (S.hits.empty()) S.focus = true;
    else openHit(a, S, S.sel);
  }
  if (S.query[0] && !S.active && !keys::escapeBusy() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && keys::escapePressed(false)) reset(a);
  ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + kFieldH + theme::kS2));
  return S.query[0] != 0;
}

void drawResults(App& a) {
  State& S = stateOf(a);
  if (!S.ready) return;
  const auto& P = pal();
  if (S.hits.empty()) {
    drawNothing(a, S);
    return;
  }
  const int n = static_cast<int>(S.hits.size());
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::plural(n, "%d setting", "%d settings").c_str());
  ImGui::Dummy(ImVec2(0, theme::kS1));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  ImGui::BeginChild("##settingresults", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav);
  if (S.scrollToSel) {
    const float top = static_cast<float>(S.sel) * kRowH, room = ImGui::GetWindowHeight();
    if (top < ImGui::GetScrollY()) ImGui::SetScrollY(top);
    else if (top + kRowH > ImGui::GetScrollY() + room) ImGui::SetScrollY(top + kRowH - room);
    S.scrollToSel = false;
  }
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 moved = ImGui::GetIO().MouseDelta;
  const float w = ImGui::GetContentRegionAvail().x, fs = ImGui::GetFontSize();
  int chosen = -1;
  for (int i = 0; i < n; ++i) {
    const cmdpal::Ranked& hit = S.hits[static_cast<size_t>(i)];
    const cmdpal::Entry& e = S.rows[static_cast<size_t>(hit.index)];
    ImGui::PushID(i);
    if (ImGui::InvisibleButton("##hit", ImVec2(w, kRowH))) chosen = i;
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::ListItem, e.label, e.path), a11ytree::states(i == S.sel ? a11y::state::Selected : 0);
    ImGui::PopID();
    const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
    const bool hov = ImGui::IsItemHovered();
    if (i == 1) S.row2At = ImVec2((r0.x + r1.x) * 0.5f, (r0.y + r1.y) * 0.5f);
    if (!ImGui::IsItemVisible()) continue;
    if (hov && (moved.x != 0 || moved.y != 0)) S.sel = i;
    if (i == S.sel) {
      dl->AddRectFilled(r0, r1, P.surface700, theme::radiusLg());
      dl->AddRectFilled(ImVec2(r0.x, r0.y + 7), ImVec2(r0.x + 2, r1.y - 7), P.accent, 1.0f);
    } else if (hov) {
      dl->AddRectFilled(r0, r1, P.surface800, theme::radiusLg());
    }
    const float ty = std::round((r0.y + r1.y - fs) * 0.5f) - 1;
    const float pageW = ImGui::CalcTextSize(e.path.c_str()).x;
    dl->AddText(ImVec2(std::round(r1.x - kRowPad - pageW), ty), P.textDim, e.path.c_str());
    cmdpalette::drawMatched(dl, ImVec2(r0.x + kRowPad, ty), std::max(40.0f, w - 2 * kRowPad - pageW - theme::kS4), e.label,
                            cmdpal::shownHits(e.label, hit.hits), P.text, theme::readableOn(P.accent, i == S.sel ? P.surface700 : hov ? P.surface800 : theme::popupBg(P)));
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
  if (chosen >= 0) openHit(a, S, chosen);
}

void devCommand(App& a, const std::vector<std::string>& args, int frame) {
  State& S = stateOf(a);
  if (args.empty()) return;
  if (args[0] == "focus") S.focus = true;
  if (args[0] != "state") return;
  auto id = [&S](size_t i) { return i < S.hits.size() ? S.rows[static_cast<size_t>(S.hits[i].index)].id : std::string("-"); };
  std::printf("settings search frame %d: query [%s] active %d page %s count %zu row %d sel %s field %.0f,%.0f clear %.0f,%.0f row2 %.0f,%.0f read %d\n", frame, S.query,
              S.active ? 1 : 0, settingsPageNameEn(S.page), S.hits.size(), S.sel, id(static_cast<size_t>(S.sel)).c_str(), S.fieldAt.x, S.fieldAt.y,
              S.clearAt.x, S.clearAt.y, S.row2At.x, S.row2At.y, S.reads);
  std::fflush(stdout);
}

}  // namespace gl::settingssearch
