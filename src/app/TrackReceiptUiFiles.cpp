// Gridline - the Track Receipt window: the files page (every audio file the project uses,
// grouped by song; tick the licensed samples, link a file to a song), see TrackReceiptUiKit.h.
#include <cmath>
#include <map>
#include <set>
#include "../core/I18n.h"
#include "../core/ReceiptMatch.h"
#include "App.h"
#include "DialogLayout.h"
#include "TrackReceiptUiKit.h"
#include "Widgets.h"

namespace gl::receiptui {

using theme::pal;
using namespace gl::receipt;

namespace {

// Why a word of a file name was left out of its song's name (SongIdentity::dropped).
const char* whyText(const std::string& why) {
  if (why == "tempo") return i18n::tr("tempo");
  if (why == "key") return i18n::tr(C_("musical key", "key"));
  if (why == "stem") return i18n::tr("stem or section");
  if (why == "version") return i18n::tr("take or version");
  if (why == "part") return i18n::tr("part number");
  if (why == "note") return i18n::tr("store note");
  if (why == "code") return i18n::tr("pack code");
  return why.c_str();
}

// The tooltip of a group: which song name the files share and which words of each were left out.
std::string groupTip(const std::vector<const FileRow*>& files) {
  std::string t;
  for (const FileRow* f : files) {
    if (!t.empty()) t += "\n\n";
    t += f->name;
    if (f->ownSong) {
      t += "\n" + std::string(i18n::tr("Kept on its own by you"));
      continue;
    }
    if (f->identity.key.empty()) continue;
    char b[256];
    std::snprintf(b, sizeof b, i18n::tr("Song name: %s"), f->identity.title.c_str());
    t += std::string("\n") + b;
    if (f->identity.dropped.empty()) continue;
    std::string left;
    for (const auto& [word, why] : f->identity.dropped) left += (left.empty() ? "" : ", ") + word + " (" + whyText(why) + ")";
    t += "\n" + std::string(i18n::tr("Left out:")) + " " + left;
  }
  return t;
}

// K-321m: a derived file's way back to its original: "Bounce 3.wav (render) <- Vox edit.wav (edit) <- VOX.wav" (arrows).
std::string breadcrumb(const FileRow& f) {
  std::vector<Origin> chain;
  for (const FileIn& fi : S().scanned.files)
    if (fi.path == f.path) chain = fi.chain;
  if (chain.empty() && !f.origin.source.empty()) chain.push_back(f.origin);
  if (chain.empty() || chain.front().kind == "match") return "";  // (K-321i: its match line says it)
  const char* arrow = " \xE2\x86\x90 ";
  std::string out = f.name;
  for (size_t i = 0; i < chain.size() && i < 8; ++i) {
    if (!chain[i].kind.empty()) out += " (" + chain[i].kind + ")";
    out += arrow + baseName(chain[i].source);
  }
  if (chain.size() > 8) out += std::string(arrow) + "...";
  return out;
}

// K-321i: what a file sounds like, as one line: "Sounds like X.wav, 0:12-0:16, -2.0 semitones, 93 % sure".
std::string matchLine(const MatchRec& m) {
  char b[256];
  const std::string where = rangeText(m.a, m.b);
  if (m.state == "used") {
    std::snprintf(b, sizeof b, i18n::tr("Counted as %s, %s"), m.name.c_str(), where.c_str());
    return b;
  }
  std::string pitch;
  if (std::fabs(m.semitones) >= 0.05) {
    char p[48];
    std::snprintf(p, sizeof p, i18n::tr("%+.1f semitones"), m.semitones);
    pitch = std::string(", ") + p;
  }
  std::snprintf(b, sizeof b, i18n::tr("Sounds like %s, %s%s, %d %% sure"), m.name.c_str(), where.c_str(), pitch.c_str(),
                static_cast<int>(std::lround(m.score * 100.0)));
  return b;
}

}  // namespace

void useOrReject(App& a, const std::string& fileHash, bool use) {
  State& s = S();
  if (use) useMatch(s.saved, fileHash);
  else rejectMatch(s.saved, fileHash);
  commit(a);
}

namespace {

// The match line under a file (proposed: Use this / Not this; used: Not this takes it back). True when one was pressed:
// the caller commits.
bool matchRow(const FileRow& f, float x0, float btnX) {
  MatchRec m;
  if (f.hash.empty() || !matchOf(S().saved, f.hash, m) || m.state == "rejected") return false;
  const auto& P = pal();
  const std::string line = matchLine(m);
  const bool used = m.state == "used";
  const float bw = 80, indent = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x;
  const float buttons = used ? bw : 2 * bw + theme::kS2;
  ImGui::SetCursorPosX(x0 + indent);
  ImGui::PushFont(nullptr, theme::kFontLabel);
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::vec(used ? P.text : accentText()), "%s", theme::fitTextMiddle(line.c_str(), btnX + 80 - buttons - x0 - indent - theme::kS4));
  if (ImGui::IsItemHovered()) {
    char t[160];
    std::snprintf(t, sizeof t, i18n::tr("Heard in this file at %s; found %s"), rangeText(m.qa, m.qb).c_str(), m.date.c_str());
    ui::Tooltip((line + "\n\n" + t).c_str());
  }
  ImGui::PopFont();
  ImGui::SameLine(btnX + 80 - buttons);
  bool changed = false;
  if (!used) {
    if (ui::TextButton(i18n::tr("Use this"), false, bw, i18n::tr("Count this file as that part of the licensed sample")))
      useMatch(S().saved, f.hash), changed = true;
    ImGui::SameLine(0, theme::kS2);
  }
  if (ui::TextButton(i18n::tr("Not this"), false, bw, i18n::tr("It is not that sample: the match is not offered again")))
    rejectMatch(S().saved, f.hash), changed = true;
  return changed;
}

}  // namespace

void filesPage(App& a) {
  State& s = S();
  const auto& P = pal();
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + kW);
  ImGui::TextColored(theme::vec(P.textDim), "%s",
                     i18n::tr("Every audio file this project uses. Tick the files that are licensed samples: files named like "
                              "Tracklib downloads are ticked for you. Calculate then plays the project through and measures "
                              "which parts of each original are used."));
  ImGui::PopTextWrapPos();
  ImGui::Spacing();
  ImGui::SetNextItemWidth(kW - ui::ButtonRowWidth(2, 90) - theme::kS2);
  ImGui::InputTextWithHint("##rsearch", i18n::tr("Search files"), s.search, sizeof s.search);
  const std::string q = lowerText(s.search);
  // Before calculating, "not measured" is known from where a file is used: inside an installed plugin.
  auto notMeasured = [&](const FileRow& f) {
    if (f.estimated) return true;
    for (const FileRef& r : s.refs)
      if (r.hosted && r.path == f.path) return true;
    return false;
  };
  auto matches = [&](const FileRow& f) {  // K-321m: the filter
    switch (s.filter) {
      case 1: return f.ticked;
      case 2: return f.derived;
      case 3: return notMeasured(f);
      case 4: return !f.exists;
      default: return true;
    }
  };
  auto visible = [&](const FileRow& f) {
    return matches(f) && (q.empty() || lowerText(f.name).find(q) != std::string::npos || lowerText(f.song).find(q) != std::string::npos);
  };
  ImGui::SameLine(0, theme::kS2);
  int setAll = -1;
  if (ui::TextButton(i18n::tr("Tick all"), false, 90)) setAll = 1;
  ImGui::SameLine(0, theme::kS2);
  if (ui::TextButton(i18n::tr("Tick none"), false, 90)) setAll = 0;
  if (setAll >= 0) {
    for (const FileRow& f : s.pick.files)
      if (visible(f)) fileFieldsFor(s.saved, f.path, f.hash).ticked = setAll;
    commit(a);
  }
  {  // K-321m: which files (with how many of each)
    int n[5] = {static_cast<int>(s.pick.files.size()), 0, 0, 0, 0};
    for (const FileRow& f : s.pick.files) n[1] += f.ticked, n[2] += f.derived, n[3] += notMeasured(f), n[4] += !f.exists;
    const char* names[5] = {i18n::tr("All"), i18n::tr("Licensed"), i18n::tr("Derived"), i18n::tr("Not measured"), i18n::tr("Missing")};
    std::string lab[5];
    const char* labels[5];
    for (int i = 0; i < 5; ++i) lab[i] = std::string(names[i]) + " (" + std::to_string(n[i]) + ")", labels[i] = lab[i].c_str();
    const char* hints[5] = {i18n::tr("Every audio file the project uses"), i18n::tr("The files ticked as licensed samples"),
                            i18n::tr("Files Gridline made from others (renders, edits, recordings)"),
                            i18n::tr("Files played inside plugins Gridline cannot look into"), i18n::tr("Files not on this computer")};
    ui::SetNextSegmentedWidth(kW);  // (it ends with the list below)
    ui::Segmented("##rfilter", labels, 5, &s.filter, 0.0f, 0.0f, hints);
  }
  // K-900: a commit makes s.pick anew, so what is pressed in the list is only noted and committed once, after it.
  bool changed = false;
  // Groups by song.
  std::map<std::string, std::vector<const FileRow*>> groups;
  for (const FileRow& f : s.pick.files)
    if (visible(f)) groups[f.song].push_back(&f);
  std::vector<std::string> keys;
  for (const auto& [k, v] : groups) keys.push_back(k);
  std::stable_sort(keys.begin(), keys.end(), [&](const std::string& x, const std::string& y) {
    auto ticked = [&](const std::string& k) {
      for (const FileRow* f : groups[k])
        if (f->ticked) return true;
      return false;
    };
    return ticked(x) > ticked(y);
  });
  std::set<std::string> allSongs;
  for (const FileRow& f : s.pick.files) allSongs.insert(f.song);
  const float btnW = 80, btnX = kW - 96;
  // K-442: shorter on a short screen (200% on a laptop), so Close and Calculate stay on it.
  ImGui::BeginChild("##rpick", ImVec2(kW, ui::DialogListHeight(360)), ImGuiChildFlags_Borders);
  if (s.pick.files.empty())
    ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("This project uses no audio files."));
  std::string linkFile;
  for (const std::string& k : keys) {
    ImGui::PushID(k.c_str());
    const std::vector<const FileRow*>& members = groups[k];
    // How the group came about: by the song name in the files' names, or merged by the user.
    std::set<std::string> byName;
    bool merged = false;
    for (const FileRow* f : members) {
      if (!f->ownSong && !f->identity.key.empty() && f->identity.key == f->autoSong) byName.insert(f->name);
      merged = merged || f->autoSong != k;
    }
    bool check = false;
    std::string licence;  // from the song page (Calculate reads it)
    for (const SongRow& sr : s.pick.songs) {
      check = check || (sr.key == k && sr.checkName);
      if (sr.key == k && sr.fields.online.state == "found") licence = sr.fields.online.licence;
    }
    const char* checkText = i18n::tr("check artist and title");
    const float checkW = check ? ImGui::CalcTextSize(checkText).x + theme::kS2 : 0.0f;
    char licText[48] = "";
    if (!licence.empty()) std::snprintf(licText, sizeof licText, i18n::tr("Licence: %s"), licence.c_str());
    ImGui::PushFont(nullptr, theme::kFontLabel);
    const float licW = *licText ? ImGui::CalcTextSize(licText).x + 16 + theme::kS2 : 0.0f;
    ImGui::PopFont();
    const float x0 = ImGui::GetCursorPosX();
    ImGui::PushFont(a.fontBold, 0.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(theme::fitTextMiddle(songDisplay(k, s.pick).c_str(), btnX - x0 - theme::kS4 - checkW - licW));
    ImGui::PopFont();
    if (check) {
      ImGui::SameLine(0, theme::kS2);
      ImGui::TextColored(theme::vec(P.danger), "%s", checkText);
    }
    if (*licText) {  // the licence the song page gives, beside the song's name
      ImGui::SameLine(btnX - licW);
      const float rowH = ImGui::GetFrameHeight();
      ImGui::PushFont(nullptr, theme::kFontLabel);
      const float lift = (rowH - (ImGui::GetTextLineHeight() + 4)) * 0.5f;
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::max(0.0f, lift));
      chip(licText, theme::withAlpha(P.accent, 0.3f), P.text);
      if (ImGui::IsItemHovered()) ui::Tooltip(i18n::tr("From the Tracklib song page, read while calculating"));
      ImGui::PopFont();
    }
    ImGui::SameLine(btnX);
    if (ui::TextButton(i18n::tr("Group..."), false, btnW, i18n::tr("Merge this song with another one, or keep its files apart")))
      ImGui::OpenPopup("##group");
    if (ImGui::BeginPopup("##group")) {
      if (ImGui::BeginMenu(i18n::tr("Count with"))) {
        for (const std::string& song : allSongs) {
          if (song == k) continue;
          if (ImGui::MenuItem(songDisplay(song, s.pick).c_str())) {
            mergeSong(s.saved, k, song);
            changed = true;
          }
        }
        ImGui::EndMenu();
      }
      bool mergedIn = false;
      for (const auto& [from, into] : s.saved.merges) mergedIn = mergedIn || into == k;
      if (ImGui::MenuItem(i18n::tr("Undo merges into this song"), nullptr, false, mergedIn)) {
        unmergeInto(s.saved, k);
        changed = true;
      }
      if (ImGui::MenuItem(i18n::tr("Keep these files apart"), nullptr, false, members.size() >= 2)) {
        std::vector<std::string> paths;
        for (const FileRow* f : members) paths.push_back(f->path);
        keepApart(s.saved, k, paths);
        changed = true;
      }
      ImGui::EndPopup();
    }
    if (members.size() >= 2 && (byName.size() >= 2 || merged)) {
      char b[160];
      if (merged) std::snprintf(b, sizeof b, i18n::tr("%d files, merged by you: counted as one song"), static_cast<int>(members.size()));  // count-ok: 2 or more
      else std::snprintf(b, sizeof b, i18n::tr("%d files with the same song name: counted as one song"), static_cast<int>(members.size()));  // count-ok: 2 or more
      ImGui::PushFont(nullptr, theme::kFontLabel);
      ImGui::TextColored(theme::vec(P.textFaint), "%s", b);
      ImGui::PopFont();
      if (ImGui::IsItemHovered()) ui::Tooltip(groupTip(members).c_str());
    }
    for (const FileRow* f : members) {
      ImGui::PushID(f->path.c_str());
      bool on = f->ticked;
      if (ImGui::Checkbox("##tick", &on)) {
        fileFieldsFor(s.saved, f->path, f->hash).ticked = on ? 1 : 0;
        changed = true;
      }
      if (a11ytree::collecting()) a11ytree::nodeFor(ImGui::GetID("##tick"), a11y::Role::Checkbox, f->name);
      ImGui::SameLine();
      const float nameW = kW - 260;
      // (ends 8 px before the places column)
      const float fitW = nameW + 36 - ImGui::GetCursorPosX() - theme::kS2;
      ImGui::TextColored(theme::vec(f->ticked ? P.text : P.textDim), "%s", theme::fitTextMiddle(f->name.c_str(), fitW));
      if (ImGui::IsItemHovered()) {
        const std::string tip = f->identity.key.empty() ? f->path : f->path + "\n\n" + groupTip({f});
        ui::Tooltip(tip.c_str());
      }
      ImGui::SameLine(nameW + 36);
      int nUses = 0;
      for (const FileRef& r : s.refs) nUses += r.path == f->path ? 1 : 0;
      std::string note = f->derived ? std::string(i18n::tr("derived")) : !f->exists ? std::string(i18n::tr("missing")) : "";
      char b[64];
      std::snprintf(b, sizeof b, "%s", i18n::plural(nUses, "%d place", "%d places").c_str());
      ImGui::TextColored(theme::vec(!f->exists ? P.danger : P.textFaint), "%s%s%s", b, note.empty() ? "" : ", ", note.c_str());
      const std::string crumb = f->derived ? breadcrumb(*f) : std::string();
      ImGui::SameLine(btnX);
      if (ui::TextButton(i18n::tr("Song..."), false, btnW, i18n::tr("Link this file to an original song"))) {
        linkFile = f->path;
        ImGui::OpenPopup("##link");
      }
      if (ImGui::BeginPopup("##link")) {
        if (ImGui::MenuItem(i18n::tr("Automatic (from the file name)"))) {
          fileFieldsFor(s.saved, f->path, f->hash).song.clear();
          changed = true;
        }
        if (ImGui::MenuItem(i18n::tr("On its own"), nullptr, f->ownSong)) {
          fileFieldsFor(s.saved, f->path, f->hash).song = ownSongKey(f->path);
          changed = true;
        }
        ImGui::Separator();
        for (const std::string& song : allSongs)
          if (ImGui::MenuItem(songDisplay(song, s.pick).c_str(), nullptr, f->song == song)) {
            fileFieldsFor(s.saved, f->path, f->hash).song = song;
            changed = true;
          }
        ImGui::EndPopup();
      }
      changed = matchRow(*f, x0, btnX) || changed;  // K-321i
      if (!crumb.empty()) {  // K-321m: what it was made from, back to the original
        ImGui::PushFont(nullptr, theme::kFontLabel);
        ImGui::SetCursorPosX(x0 + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x);
        ImGui::TextColored(theme::vec(P.textFaint), "%s", theme::fitTextMiddle(crumb.c_str(), btnX - x0 - ImGui::GetFrameHeight() - theme::kS4));
        if (ImGui::IsItemHovered()) ui::Tooltip(crumb.c_str());
        ImGui::PopFont();
      }
      ImGui::PopID();
    }
    ImGui::Spacing();
    ImGui::PopID();
  }
  ImGui::EndChild();
  if (changed) commit(a);
}

}  // namespace gl::receiptui
