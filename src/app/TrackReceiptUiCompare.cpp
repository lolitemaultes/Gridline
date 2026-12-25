// Gridline - the Track Receipt window: versions (K-321j). "Keep this version" keeps the receipt's
// figures in the project (core/ReceiptSnapshot.h); "Compare with..." shows what changed since a kept
// version or a saved .json: songs added or removed, seconds, a tier crossed (in words), share,
// category, fee, the parts of an original newly used or no longer used, and files added, removed,
// renamed or moved to another song. See TrackReceiptUiKit.h.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include "../core/ReceiptSnapshot.h"
#include "App.h"
#include "ContextMenus.h"
#include "DialogLayout.h"
#include "TrackReceiptUiKit.h"
#include "Widgets.h"

namespace gl::receiptui {

using theme::pal;
using namespace gl::receipt;
namespace fs = std::filesystem;

namespace {

// "2026-12-18T15:30:00" -> "2026-12-18 15:30"
std::string dateText(const std::string& d) {
  std::string t = d.substr(0, 16);
  if (t.size() > 10 && t[10] == 'T') t[10] = ' ';
  return t;
}

std::string msText(int64_t ms) { return secondsText(static_cast<double>(ms) / 1000.0) + " s"; }

std::string rangeText(const std::pair<int64_t, int64_t>& r) {
  return receipt::rangeText(static_cast<double>(r.first) / 1000.0, static_cast<double>(r.second) / 1000.0);
}

std::string tierWords(const SnapSong& s) {
  if (s.over) return i18n::tr("Over 60 s: not licensable");
  if (s.usedMs <= 0) return i18n::tr("Not played");
  char b[64];
  std::snprintf(b, sizeof b, i18n::tr("Up to %d s"), s.tier);
  return b;
}

std::string songTitle(const SnapSong& s) { return s.artist.empty() ? s.title : s.artist + " - " + s.title; }

// One "what: before -> after" line.
void changeLine(const char* what, const std::string& before, const std::string& after, float x0) {
  const auto& P = pal();
  ImGui::SetCursorPosX(x0 + 16);
  ImGui::TextColored(theme::vec(P.textDim), "%s", what);
  ImGui::SameLine(x0 + 180);
  ImGui::TextColored(theme::vec(P.textFaint), "%s", before.empty() ? i18n::tr("(none)") : before.c_str());
  ImGui::SameLine(0, theme::kS2);
  ImGui::TextColored(theme::vec(P.textFaint), "\xE2\x86\x92");
  ImGui::SameLine(0, theme::kS2);
  ImGui::TextColored(theme::vec(P.text), "%s", after.empty() ? i18n::tr("(none)") : after.c_str());
}

void songChange(App& a, const SongDiff& d, float x0) {
  const auto& P = pal();
  ImGui::PushFont(a.fontBold, theme::kFontBody);
  ImGui::TextUnformatted(songTitle(d.change == Change::Removed ? d.a : d.b).c_str());
  ImGui::PopFont();
  ImGui::SameLine(0, theme::kS3);
  if (d.change == Change::Added) {
    chip(i18n::tr("Added"), theme::withAlpha(P.accent, 0.3f), P.text);
    ImGui::SetCursorPosX(x0 + 16);
    char b[160];
    std::snprintf(b, sizeof b, i18n::tr("Now uses %s of the original: %s"), msText(d.b.usedMs).c_str(), tierWords(d.b).c_str());
    ImGui::TextColored(theme::vec(P.textDim), "%s", b);
    return;
  }
  if (d.change == Change::Removed) {
    chip(i18n::tr("No longer used"), theme::withAlpha(P.textDim, 0.3f), P.text);
    ImGui::SetCursorPosX(x0 + 16);
    char b[160];
    std::snprintf(b, sizeof b, i18n::tr("Used %s of the original before"), msText(d.a.usedMs).c_str());
    ImGui::TextColored(theme::vec(P.textDim), "%s", b);
    return;
  }
  chip(i18n::tr("Changed"), theme::withAlpha(P.textDim, 0.3f), P.text);
  if (d.figure) changeLine(i18n::tr("Seconds used"), msText(d.a.usedMs), msText(d.b.usedMs), x0);
  if (d.tier) {
    const TierCross t = tierCross(d);
    char b[160] = {};
    if (t.kind == TierCross::Up) std::snprintf(b, sizeof b, i18n::tr("now over %d s: tier %d"), t.over, t.tier);
    else if (t.kind == TierCross::Down) std::snprintf(b, sizeof b, i18n::tr("now %d s or less: tier %d"), t.over, t.tier);
    else if (t.kind == TierCross::Over) std::snprintf(b, sizeof b, "%s", i18n::tr("now over 60 s: not licensable"));
    ImGui::SetCursorPosX(x0 + 16);
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Tier"));
    ImGui::SameLine(x0 + 180);
    // The crossing in words, on a chip (the price changes): never colour alone.
    if (*b) chip(b, t.kind == TierCross::Over ? P.danger : theme::withAlpha(P.accent, 0.45f), t.kind == TierCross::Over ? P.paper : P.text);
    else ImGui::TextColored(theme::vec(P.text), "%s", tierWords(d.b).c_str());
  }
  if (d.share) changeLine(i18n::tr("Share"), d.a.share.empty() ? std::string() : d.a.share + " %", d.b.share.empty() ? std::string() : d.b.share + " %", x0);
  if (d.category) changeLine(i18n::tr("Category"), d.a.category, d.b.category, x0);
  if (d.fee) changeLine(i18n::tr("Fee"), d.a.fee, d.b.fee, x0);
  if (d.basis) changeLine(i18n::tr("Licence based on"), d.a.basis, d.b.basis, x0);
  const bool several = d.b.timelines.size() > 1 || d.a.timelines.size() > 1;
  for (const SongDiff::Ranges& r : d.ranges) {
    auto line = [&](const char* what, const std::vector<std::pair<int64_t, int64_t>>& v) {
      if (v.empty()) return;
      std::string t;
      for (const auto& x : v) t += (t.empty() ? "" : ", ") + rangeText(x);
      char lead[96];
      if (several) std::snprintf(lead, sizeof lead, i18n::tr("%s (part %d)"), what, r.part + 1);
      else std::snprintf(lead, sizeof lead, "%s", what);
      ImGui::SetCursorPosX(x0 + 16);
      ImGui::TextColored(theme::vec(P.textDim), "%s", lead);
      ImGui::SameLine(x0 + 180);
      ImGui::PushTextWrapPos(x0 + kW - 16);
      ImGui::TextColored(theme::vec(P.text), "%s", t.c_str());
      ImGui::PopTextWrapPos();
    };
    line(i18n::tr("Newly used"), r.added);
    line(i18n::tr("No longer used"), r.removed);
  }
}

void fileChange(const FileDiff& f, float x0) {
  const auto& P = pal();
  ImGui::SetCursorPosX(x0);
  const char* what = f.change == Change::Added ? i18n::tr("Added") : f.change == Change::Removed ? i18n::tr("Removed") : f.renamed ? i18n::tr("Renamed") : i18n::tr("Moved");
  ImGui::TextColored(theme::vec(P.textDim), "%s", what);
  ImGui::SameLine(x0 + 120);
  ImGui::PushTextWrapPos(x0 + kW - 16);
  if (f.change == Change::Changed) {
    char b[600];
    std::snprintf(b, sizeof b, f.renamed ? i18n::tr("%s (was %s; the same file)") : i18n::tr("%s (counted as another song now; before: %s)"), f.name.c_str(),
                  f.before.c_str());
    ImGui::TextColored(theme::vec(P.text), "%s", b);
  } else {
    ImGui::TextColored(theme::vec(P.text), "%s", f.name.c_str());
  }
  ImGui::PopTextWrapPos();
}

std::string readAll(const std::string& path) {
  std::ifstream f(fs::u8path(path), std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

}  // namespace

Snapshot currentSnapshot(const std::string& date) { return snapshotOf(S().report, date.empty() ? nowDate() : date); }

void keepVersion(App& a) {
  State& s = S();
  const Snapshot now = currentSnapshot();
  const std::vector<Snapshot> kept = keptSnapshots(s.saved);
  if (!kept.empty() && sameFigures(kept.back(), now)) {  // (nothing changed since the newest: no second copy)
    char b[200];
    std::snprintf(b, sizeof b, i18n::tr("Kept already: nothing has changed since the version of %s"), dateText(kept.back().date).c_str());
    a.notify(b);
    return;
  }
  const int dropped = keepSnapshot(s.saved, now);
  commit(a);  // (one undo step)
  if (dropped > 0) {
    a.notify(i18n::plural(dropped, "Version kept. The oldest version was let go: a project keeps the last 20 (256 KB in all).",
                          "Version kept. The %d oldest versions were let go: a project keeps the last 20 (256 KB in all)."));
  } else {
    a.notify(i18n::tr("Version kept in the project"));
  }
}

void compareWith(App& a, const Snapshot& base, const std::string& from) {
  (void)a;
  State& s = S();
  s.cmp.base = base;
  s.cmp.from = from;
  s.cmp.now = currentSnapshot();
  s.cmp.diff = diff(base, s.cmp.now);
  s.page = 3;
}

void compareWithFile(App& a, const std::string& path) {
  Snapshot snap;
  std::string err;
  if (!fromJson(readAll(path), snap, &err)) {
    a.notify(err == "made by a newer Gridline" ? i18n::tr("This Track Receipt was saved by a newer Gridline") : i18n::tr("This file is not a saved Track Receipt"), true);
    return;
  }
  compareWith(a, snap, fs::u8path(path).filename().u8string());
}

void versionsPopup(App& a) {
  State& s = S();
  if (!ImGui::BeginPopup("##versions")) return;
  if (ImGui::MenuItem(i18n::tr("Keep this version"))) keepVersion(a);
  if (ImGui::IsItemHovered()) ui::Tooltip(i18n::tr("Keeps these figures in the project, to compare with after a change"));
  ImGui::Separator();
  ImGui::TextColored(theme::vec(pal().textFaint), "%s", i18n::tr("Compare with"));
  const std::vector<Snapshot> kept = keptSnapshots(s.saved);
  if (kept.empty()) ImGui::TextColored(theme::vec(pal().textFaint), "  %s", i18n::tr("no version kept yet"));
  for (size_t i = kept.size(); i-- > 0;) {  // newest first
    const Snapshot& k = kept[i];
    ImGui::PushID(k.id.c_str());
    const std::string t = dateText(k.date) + "   " + i18n::plural(static_cast<long>(k.songs.size()), "%d song", "%d songs");
    if (ImGui::MenuItem(t.c_str())) compareWith(a, k, dateText(k.date));
    ImGui::PopID();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("A saved Track Receipt (.json)..."))) {
    menus::fileDialog(a, i18n::tr("Compare with"), false, {".json"}, "", [&a](const std::string& p) { compareWithFile(a, p); });
  }
  ImGui::EndPopup();
}

void comparePage(App& a) {
  State& s = S();
  const auto& P = pal();
  const Diff& d = s.cmp.diff;
  {
    char b[300];
    std::snprintf(b, sizeof b, i18n::tr("Changes since %s"), s.cmp.from.c_str());
    ImGui::PushFont(a.fontBold, theme::kFontTitle);
    ImGui::TextUnformatted(b);
    ImGui::PopFont();
    std::snprintf(b, sizeof b, i18n::tr("That version: %s, %s used in all. Now: %s, %s."),
                  i18n::plural(static_cast<long>(s.cmp.base.songs.size()), "%d song", "%d songs").c_str(), msText([&] {
                    int64_t t = 0;
                    for (const SnapSong& x : s.cmp.base.songs) t += x.usedMs;
                    return t;
                  }()).c_str(),
                  i18n::plural(static_cast<long>(s.cmp.now.songs.size()), "%d song", "%d songs").c_str(), msText([&] {
                    int64_t t = 0;
                    for (const SnapSong& x : s.cmp.now.songs) t += x.usedMs;
                    return t;
                  }()).c_str());
    ImGui::TextColored(theme::vec(P.textDim), "%s", b);
  }
  ImGui::BeginChild("##rcmp", ImVec2(kW + 16, ui::DialogListHeight(430, 2 * ImGui::GetTextLineHeightWithSpacing())), ImGuiChildFlags_Borders);
  if (s.demoScrollTo >= 0) ImGui::SetScrollY(s.demoScrollTo);
  {
    const ImVec2 q = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
    s.geomNext.list = {q.x, q.y, q.x + sz.x, q.y + sz.y}, s.geomNext.listScroll = ImGui::GetScrollY(), s.geomNext.listMax = ImGui::GetScrollMaxY();
  }
  const float x0 = ImGui::GetCursorPosX();
  if (d.empty()) ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("No changes: the receipt is the same as that version."));
  if (!d.songs.empty()) {
    ui::BeginSection(i18n::tr("SONGS"), kW);
    for (size_t i = 0; i < d.songs.size(); ++i) {
      ImGui::PushID(static_cast<int>(i));
      if (i) ImGui::Spacing();
      songChange(a, d.songs[i], x0);
      ImGui::PopID();
    }
    ui::EndSection();
  }
  if (!d.files.empty()) {
    ui::BeginSection(i18n::tr("FILES"), kW);
    for (const FileDiff& f : d.files) fileChange(f, x0);
    ui::EndSection();
  }
  ImGui::EndChild();
}

}  // namespace gl::receiptui
