// Gridline - the Track Receipt window: the results page (the summary and a card per original
// song), see TrackReceiptUiKit.h.
#include "App.h"
#include "CollabUi.h"
#include "DialogLayout.h"
#include "TrackReceiptUiKit.h"
#include "ListFade.h"
#include "Widgets.h"
#include "../../third_party/imgui/imgui_internal.h"

namespace gl::receiptui {

using theme::pal;
using namespace gl::receipt;

namespace {

// What the song's page on the store says: the licence, the song's details and a link to the page;
// or a quiet note that no page was found (never more than that).
void onlineLine(const OnlineInfo& on, float x0) {
  if (on.state.empty()) return;
  const auto& P = pal();
  ImGui::PushFont(nullptr, theme::kFontLabel);
  if (on.state != "found") {
    const std::string t = std::string(i18n::tr("Licence details: not found online")) + " (" +
                          (on.note == "the page looks different" ? i18n::tr("the page looks different") : i18n::tr("no song page")) + ")";
    ImGui::PushTextWrapPos(x0 + kW - 16);
    ImGui::TextColored(theme::vec(P.textFaint), "%s", t.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
    return;
  }
  char lic[64];
  std::snprintf(lic, sizeof lic, i18n::tr("Licence: %s"), on.licence.c_str());
  chip(lic, theme::withAlpha(P.accent, 0.3f), P.text);
  ImGui::SameLine(0, theme::kS2);
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2);  // (on the chip's text line)
  std::string from = i18n::tr("from the Tracklib song page");
  if (!on.date.empty()) from += ", " + std::string(i18n::tr("read")) + " " + on.date;
  ImGui::TextColored(theme::vec(P.textFaint), "%s", from.c_str());
  {  // the page, as a link at the right
    const char* t = i18n::tr("Open song page");
    const ImVec2 ts = ImGui::CalcTextSize(t);
    ImGui::SameLine(x0 + kW - 16 - ts.x);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("##songpage", ts)) collabui::openUrl(on.url);
    const bool hov = ImGui::IsItemHovered();
    if (hov) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      ui::Tooltip(on.url.c_str());
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddText(p, hov ? P.text : accentText(), t);
    if (hov) dl->AddLine(ImVec2(p.x, p.y + ts.y), ImVec2(p.x + ts.x, p.y + ts.y), P.text);
  }
  std::string details;
  for (const std::string* v : {&on.year, &on.genres, &on.key, &on.label, &on.region})
    if (!v->empty()) details += (details.empty() ? "" : "  \xC2\xB7  ") + *v;
  if (!details.empty()) {
    ImGui::PushTextWrapPos(x0 + kW - 16);
    ImGui::TextColored(theme::vec(P.textDim), "%s", details.c_str());
    ImGui::PopTextWrapPos();
  }
  ImGui::PopFont();
}

void songCard(App& a, SongRow& sr, int idx) {
  State& s = S();
  const auto& P = pal();
  ImGui::PushID(idx);
  ImGui::PushID(sr.key.c_str());
  const float x0 = ImGui::GetCursorPosX();
  ImGui::PushFont(a.fontBold, theme::kFontTitle);
  ImGui::TextUnformatted(sr.title.c_str());
  ImGui::PopFont();
  {
    char secs[32];
    std::snprintf(secs, sizeof secs, "%s s", secondsText(sr.seconds).c_str());
    ImGui::PushFont(a.fontBold, theme::kFontTitle);
    const float w = ImGui::CalcTextSize(secs).x;
    ImGui::SameLine(x0 + kW - w - 16);
    ImGui::TextColored(theme::vec(sr.over ? P.danger : P.text), "%s", secs);
    ImGui::PopFont();
  }
  ImGui::TextColored(theme::vec(P.textDim), "%s", sr.artist.empty() ? i18n::tr("Artist unknown") : sr.artist.c_str());
  {
    const std::string t = tierText(sr);
    const float w = ImGui::CalcTextSize(t.c_str()).x + 16;
    ImGui::SameLine(x0 + kW - w - 16);
    chip(t, sr.over ? P.danger : sr.seconds <= 0 ? P.well : theme::withAlpha(P.accent, 0.3f), sr.over ? P.paper : P.text);
  }
  if (sr.grouped || sr.merged) {
    char b[160];
    std::snprintf(b, sizeof b, sr.merged ? i18n::tr("%d files counted as one song: merged by you") : i18n::tr("%d files counted as one song: the same song name"),  // count-ok: a group has 2 or more files
                  static_cast<int>(sr.files.size()));
    ImGui::PushFont(nullptr, theme::kFontLabel);
    ImGui::TextColored(theme::vec(P.textDim), "%s", b);
    ImGui::PopFont();
  }
  ImGui::PushFont(a.fontMono, theme::kFontLabel);
  ImGui::PushTextWrapPos(x0 + kW - 140);
  if (sr.grouped || sr.merged) {
    // Every file counted as this song, each on its own line.
    constexpr size_t kShown = 6;
    for (size_t i = 0; i < sr.files.size() && i < kShown; ++i) ImGui::TextColored(theme::vec(P.textFaint), "%s", baseName(sr.files[i]).c_str());
    if (sr.files.size() > kShown) {
      char b[64];
      std::snprintf(b, sizeof b, "%s", i18n::plural(static_cast<long>(sr.files.size() - kShown), "and %d more", "and %d more").c_str());
      ImGui::TextColored(theme::vec(P.textFaint), "%s", b);
    }
  } else {
    ImGui::TextColored(theme::vec(P.textFaint), "%s", sr.sourceName.c_str());
  }
  ImGui::PopTextWrapPos();
  ImGui::PopFont();
  if (sr.checkName) ImGui::TextColored(theme::vec(P.danger), "%s", i18n::tr("Check artist and title: guessed from the file name."));
  onlineLine(sr.fields.online, x0);
  SongFields& f = s.saved.songs[sr.key];
  const float lw = 70, half = (kW - 16) / 2, fw = half - lw - theme::kS2;
  label(i18n::tr("Artist"), x0 + lw);
  if (field("##artist", f.artist, fw, sr.artist.c_str())) commit(a);
  ImGui::SameLine(x0 + half + theme::kS2);
  label(i18n::tr("Title"), x0 + half + theme::kS2 + lw);
  if (field("##title", f.title, fw, sr.title.c_str())) commit(a);
  usedAndPlays(sr, x0);  // K-321g
  heardRow(a, sr, x0);   // K-321h
  for (const Timeline& t : sr.timelines) {
    ImGui::Spacing();
    char head[160];
    std::snprintf(head, sizeof head, "%s  %s s %s",
                  t.part > 0 ? (std::string(i18n::tr("Part")) + " " + std::to_string(t.part)).c_str()
                  : t.part < 0 ? i18n::tr("Derived files, part of the original unknown")
                               : i18n::tr("Original"),
                  secondsText(t.seconds).c_str(), i18n::tr("used"));
    ImGui::PushFont(nullptr, theme::kFontLabel);
    ImGui::TextColored(theme::vec(P.textDim), "%s", head);
    ImGui::PopFont();
    drawTimeline(a, t, kW - 16);  // K-321m
    timelineUses(t, x0);
  }
  if (!sr.timelines.empty()) ImGui::Spacing(), timelineLegend(sr);
  drawUseDetail(a, sr, x0);  // K-321g
  ImGui::Spacing();
  // Fields from the licence.
  const float cw = (kW - 16 - 2 * theme::kS4) / 3.0f;
  {
    static const char* cats[] = {"", "A", "B", "C"};
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Category"));
    ImGui::SameLine(x0 + 70);
    ImGui::SetNextItemWidth(cw - 70);
    const ImGuiID catId = ImGui::GetID("##cat");  // (the open list is a window of its own)
    const bool catOpen = ui::FitBeginCombo("##cat", f.category.empty() ? "-" : f.category.c_str());
    if (a11ytree::collecting()) a11ytree::nodeFor(catId, a11y::Role::ComboBox, fieldName(i18n::tr("Category")), f.category);
    if (catOpen) {
      for (const char* c : cats)
        if (ImGui::Selectable(*c ? c : "-", f.category == c)) {
          f.category = c;
          f.categoryFrom = "you";  // chosen: a song page never changes it again
          commit(a);
        }
      ImGui::EndCombo();
    }
    ImGui::SameLine(x0 + cw + theme::kS4);
    label(i18n::tr("Share %"), x0 + cw + theme::kS4 + 70);
    char autoHint[48];
    if (sr.autoShare >= 0) std::snprintf(autoHint, sizeof autoHint, i18n::tr("%g (auto)"), sr.autoShare);
    else std::snprintf(autoHint, sizeof autoHint, "%s", i18n::tr("auto"));
    if (field("##share", f.share, cw - 70, autoHint)) commit(a);
    ImGui::SameLine(x0 + 2 * (cw + theme::kS4));
    label(i18n::tr("Fee"), x0 + 2 * (cw + theme::kS4) + 70);
    if (field("##fee", f.fee, cw - 70)) commit(a);
  }
  {
    char note[160] = "";
    if (sr.over || sr.seconds <= 0) {
    } else if (f.category.empty()) {
      std::snprintf(note, sizeof note, "%s", i18n::tr("Choose the category on the licence and the share is calculated from it and the length."));
    } else if (f.share.empty() && f.categoryFrom == "online") {
      std::snprintf(note, sizeof note, i18n::tr("Category %s from the song page, up to %d s: the share is calculated. Choose another if your licence says so."),
                    f.category.c_str(), sr.tier);
    } else if (f.share.empty()) {
      std::snprintf(note, sizeof note, i18n::tr("Calculated: category %s, up to %d s. Type a share if your licence says otherwise."), f.category.c_str(), sr.tier);
    } else if (sr.autoShare >= 0 && sr.share != sr.autoShare) {
      std::snprintf(note, sizeof note, i18n::tr("Your typed share is used. Calculated: %g%%. Clear the field to use it."), sr.autoShare);
    }
    if (*note) {
      ImGui::PushFont(nullptr, theme::kFontLabel);
      ImGui::TextColored(theme::vec(P.textFaint), "%s", note);
      ImGui::PopFont();
    }
  }
  label(i18n::tr("Rights holders"), x0 + 110);
  if (field("##holders", f.holders, kW - 16 - 110, i18n::tr("Master and publishing owners, from the licence"))) commit(a);
  drawUnmeasured(a, sr, x0);
  for (const auto& w : sr.warnings) {
    ImGui::PushTextWrapPos(x0 + kW - 16);
    ImGui::TextColored(theme::vec(P.danger), "%s", w.c_str());
    ImGui::PopTextWrapPos();
  }
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  ImGui::PopID();
  ImGui::PopID();
}

}  // namespace

namespace {

// The field the keyboard went to (Tab, Shift+Tab, control focus) and the fades it may lie under.
void keepFocusClear(float y0, float y1, float topH, float bottomH) {
  const ImGuiContext& g = *ImGui::GetCurrentContext();
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  if (g.NavWindow != w || !g.NavId) return;
  const ImRect r = ImGui::WindowRectRelToAbs(w, w->NavRectRel[ImGuiNavLayer_Main]);
  // A field the keys went to stands clear of both fades: the list scrolls it a line further than into view. (Never
  // after a click: what is under the pointer stays there.)
  static ImGuiID at = 0;
  static int settle = 0;  // frames in which the scrolling that brings the field into view may still move it
  if (g.NavId != at) at = g.NavId, settle = ImGui::IsMouseDown(0) || ImGui::IsMouseReleased(0) ? 0 : 3;
  if (settle > 0) {
    --settle;
    if (topH > 0 && r.Min.y < y0 + topH) ImGui::SetScrollY(std::max(0.0f, ImGui::GetScrollY() - (y0 + topH - r.Min.y)));
    else if (bottomH > 0 && r.Max.y > y1 - bottomH) ImGui::SetScrollY(ImGui::GetScrollY() + (r.Max.y - (y1 - bottomH)));
  }
  State::Geom& G = S().geomNext;
  G.focus = g.NavId, G.focusY0 = r.Min.y, G.focusY1 = r.Max.y;
  G.focusFaded = (topH > 0 && r.Min.y < y0 + topH) || (bottomH > 0 && r.Max.y > y1 - bottomH) ? 1 : 0;
}

// The list's bottom and top edges (inside the list, after its rows): the text glyphs that reach within 4 px of an
// edge or cross it, and how many of them lie under that edge's fade (State::Geom).
void listEdge() {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float y0 = dl->GetClipRectMin().y, y1 = dl->GetClipRectMax().y;
  // Rows go on below the visible part (from the rows' own height: ScrollMaxY is 0 on the list's first frame), so the
  // last line's height fades into the list's ground (the window's: the child draws none), stopping before the scrollbar.
  const float rowsEnd = ImGui::GetCursorScreenPos().y, fadeH = rowsEnd > y1 + 1.0f ? ImGui::GetTextLineHeightWithSpacing() : 0.0f;
  if (fadeH > 0)  // (the content clip already stops before the scrollbar)
    gl::ui::listBottomFade(dl, dl->GetClipRectMin().x, y1, dl->GetClipRectMax().x, fadeH, ImGui::GetColorU32(ImGuiCol_WindowBg));
  const float topH = ImGui::GetScrollY() > 1.0f ? ImGui::GetTextLineHeightWithSpacing() : 0.0f;  // (rows go on above it)
  if (topH > 0) gl::ui::listTopFade(dl, dl->GetClipRectMin().x, y0, dl->GetClipRectMax().x, topH, ImGui::GetColorU32(ImGuiCol_WindowBg));
  keepFocusClear(y0, y1, topH, fadeH);
  const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
  int near = 0, faded = 0, topNear = 0, topFaded = 0;
  const ImDrawVert* v = dl->VtxBuffer.Data;
  for (int i = 0; i + 3 < dl->VtxBuffer.Size; ++i) {
    // a glyph: four corners of an axis-aligned quad, its own texture coordinates (not the white pixel)
    const ImDrawVert &a = v[i], &b = v[i + 1], &c = v[i + 2], &d = v[i + 3];
    if (a.uv.x == white.x && a.uv.y == white.y) continue;
    if (!(a.pos.y == b.pos.y && c.pos.y == d.pos.y && a.pos.x == d.pos.x && b.pos.x == c.pos.x && a.pos.y < c.pos.y && a.pos.x < b.pos.x &&
          a.uv.y == b.uv.y && c.uv.y == d.uv.y && a.uv.x == d.uv.x && b.uv.x == c.uv.x))
      continue;
    i += 3;
    if (c.pos.y > y0 && a.pos.y <= y0 + 4.0f && a.pos.y < y1) {
      ++topNear;
      if (topH > 0 && c.pos.y <= y0 + topH) ++topFaded;
    }
    if (a.pos.y >= y1 || c.pos.y < y1 - 4.0f) continue;  // wholly below the edge, or clear of it
    ++near;
    if (fadeH > 0 && a.pos.y >= y1 - fadeH) ++faded;
  }
  S().geomNext.edgeNear = near, S().geomNext.edgeFaded = faded, S().geomNext.topNear = topNear, S().geomNext.topFaded = topFaded;
}

}  // namespace

void resultsPage(App& a) {
  State& s = S();
  const auto& P = pal();
  Report& r = s.report;
  {
    double secs = 0;
    int songs = 0, over = 0;
    for (const SongRow& sr : r.songs)
      if (sr.seconds > 0) ++songs, secs += sr.seconds, over += sr.over ? 1 : 0;
    char b[200];
    std::snprintf(b, sizeof b, "%s", i18n::plural(songs, "%d original song, %s s used in all", "%d original songs, %s s used in all", secondsText(secs)).c_str());
    ImGui::TextUnformatted(b);
    if (over) {
      ImGui::SameLine(0, theme::kS2);
      std::snprintf(b, sizeof b, "%s", i18n::plural(over, "%d over 60 s", "%d over 60 s").c_str());
      ImGui::TextColored(theme::vec(P.danger), "%s", b);
    }
    ImGui::SameLine(0, theme::kS2);
    if (r.sharesComplete) std::snprintf(b, sizeof b, i18n::tr("sample shares %s%%, yours %s%%"), secondsText(r.totalShare).c_str(),
                                         secondsText(std::max(0.0, 100 - r.totalShare)).c_str());
    else std::snprintf(b, sizeof b, "%s", i18n::tr("shares to fill in: choose each song's category"));
    ImGui::TextColored(theme::vec(P.textDim), "%s", b);
  }
  for (const auto& w : r.warnings) ImGui::TextColored(theme::vec(P.danger), "%s", w.c_str());
  const bool changed = songChanged(a);
  // (the compact layout's rows stand close: 2 px more above and below the button)
  const float room = changed && ImGui::GetStyle().ItemSpacing.y < 5.0f ? 2.0f : 0.0f;
  if (changed) {  // K-602: the figures are the song's as it was
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + room);
    ui::AlignTextToButton();
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("The song has changed since this was measured."));
    ImGui::SameLine(0, theme::kS3);
    if (ui::TextButton(i18n::tr("Calculate"), false, 0, i18n::tr("Plays the project offline and measures the parts used"))) startCalculate(a);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + room);
  }
  // K-442: the closing note's two lines stay below it, the footer on screen.
  const float below = 2 * ImGui::GetTextLineHeightWithSpacing() + (changed ? ImGui::GetFrameHeightWithSpacing() + 2 * room : 0.0f);
  ImGui::BeginChild("##rres", ImVec2(kW + 16, ui::DialogListHeight(430, below)), ImGuiChildFlags_Borders);
  if (S().demoScrollTo >= 0) ImGui::SetScrollY(S().demoScrollTo);  // (dev, screenshots: `receipt scroll`)
  {
    const ImVec2 q = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
    S().geomNext.list = {q.x, q.y, q.x + sz.x, q.y + sz.y}, S().geomNext.listScroll = ImGui::GetScrollY(), S().geomNext.listMax = ImGui::GetScrollMaxY();
  }
  if (r.songs.empty())
    ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("No ticked files: go back and tick the licensed samples."));
  int idx = 0;
  for (size_t i = 0; i < r.songs.size(); ++i) {  // (a copy: an edit in the card rebuilds the report)
    SongRow sr = r.songs[i];
    if (r.songs.size() > 1) fieldsSong() = sr.title;
    songCard(a, sr, idx++);
  }
  fieldsSong().clear();
  areasSection(a, r);
  notCounted(a, r);
  releaseSection(a);
  listEdge();
  ImGui::EndChild();
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + kW);
  ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("A helper, not legal advice. Check the figures against your licence on Tracklib."));
  ImGui::PopTextWrapPos();
}

}  // namespace gl::receiptui
