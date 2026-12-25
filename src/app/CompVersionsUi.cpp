// Gridline - K-358 R4: comp versions in the interface. See CompVersionsUi.h.
#include "CompVersionsUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include "App.h"
#include "RecordLook.h"
#include "Theme.h"
#include "../core/TrackModes.h"
#include "Widgets.h"
#include "Windows.h"
#include "../core/ClampSafe.h"
#include "../core/I18n.h"
#include "../engine/CompVersions.h"
#include "../engine/TakeLanes.h"

namespace gl::compui {

namespace {

char gName[64] = {};
int gChipTrack = -1;
ImVec2 gChipAnchor(0, 0);
bool gChipOpen = false;
struct DevHead {
  int track = -1;
  bool cut = false;
  std::string chip;
};
DevHead gHead;
float gRowX = 0, gInfoX = 0;  // the Comp control's left edge, the take info column's (screen x)
ObjectId gRenaming = kNoId;  // the Takes page's rename popup: its group
int gRenameIndex = -1;

void switchTo(App& a, ObjectId g, int index) {
  comps::SwitchResult r;
  if (!a.doc.editSong("switch comp version", [&](Song& x) { r = comps::switchTo(x, g, index); })) return;
  if (r.missing > 0) {
    const std::vector<std::string> n = comps::names(a.doc.song(), g);
    const std::string name = index >= 0 && static_cast<size_t>(index) < n.size() ? n[static_cast<size_t>(index)] : std::string();
    a.notify(i18n::plural(r.missing, "%d part of %s has no audio left (its take was trimmed or deleted)",
                          "%d parts of %s have no audio left (their takes were trimmed or deleted)", name));
  }
}

void addVersion(App& a, ObjectId g) {
  a.doc.editSong("new comp version", [&](Song& x) { comps::addVersion(x, g); });
}

void removeVersion(App& a, ObjectId g, int index) {
  a.doc.editSong("delete comp version", [&](Song& x) { comps::remove(x, g, index); });
}

bool renameVersion(App& a, ObjectId g, int index, const std::string& name) {
  const std::vector<std::string> n = comps::names(a.doc.song(), g);
  if (index >= 0 && static_cast<size_t>(index) < n.size() && n[static_cast<size_t>(index)] == name) return true;  // as it is
  bool ok = false;
  a.doc.editSong("rename comp version", [&](Song& x) { ok = comps::rename(x, g, index, name); });
  if (!ok && !name.empty()) a.warn(i18n::tr("Another comp version has that name"));
  return ok;
}

// The rows for one group.
void groupRows(App& a, ObjectId g) {
  const Song& s = a.doc.song();
  const bool locked = comps::locked(s, g);  // on a locked track the versions stay as they are
  const std::vector<std::string> names = comps::names(s, g);
  const int act = comps::active(s, g);
  ImGui::BeginDisabled(locked);
  for (size_t i = 0; i < names.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::MenuItem(names[i].c_str(), nullptr, static_cast<int>(i) == act) && static_cast<int>(i) != act) switchTo(a, g, static_cast<int>(i));
    lockedHint(a, locked);
    ImGui::PopID();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("New comp version"))) addVersion(a, g);
  ui::Hint("Keeps this comp and starts another from a copy of it: comp on, then switch between them");
  lockedHint(a, locked);
  if (ImGui::BeginMenu(i18n::tr("Rename"), names.size() > 1)) {  // an inline name field (a submenu): no "..."
    if (ImGui::IsWindowAppearing()) std::snprintf(gName, sizeof gName, "%s", names[static_cast<size_t>(act)].c_str());
    ImGui::SetNextItemWidth(160);
    const bool enter = ImGui::InputText("##compname", gName, sizeof gName, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    ImGui::SameLine();
    if ((ui::PrimaryButton(i18n::tr("Rename"), 0, nullptr) || enter) && gName[0]) {
      renameVersion(a, g, act, gName);
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndMenu();
  }
  ui::Hint("Names the comp version that plays now");
  lockedHint(a, locked);
  if (ImGui::MenuItem(i18n::tr("Delete this version"), nullptr, false, names.size() > 1)) removeVersion(a, g, act);
  ui::Hint("Deletes the comp version that plays now and switches to the one before it (the takes stay)");
  lockedHint(a, locked);
  ImGui::EndDisabled();
}

std::string groupLabel(const Song& s, ObjectId g) {
  return i18n::plural(static_cast<long>(comps::firstBar(s, g)), C_("one", "Takes from bar %d"), C_("many", "Takes from bar %d"));
}

}  // namespace

void lockedHint(App& a, bool locked) {
  if (locked && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) a.setHint(i18n::tr("This track is locked"));
}

void noteHeader(int track, bool nameCut) {
  if (gHead.track != track) gHead.chip.clear();
  gHead.track = track, gHead.cut = nameCut;
}
void noteInfoX(float x) { gInfoX = x; }

ObjectId groupOf(const Song& s, int track) {
  const std::vector<ObjectId> g = takes::groupsOn(s, track);
  return g.empty() ? kNoId : g.front();
}

void menuItems(App& a, int track) {
  const Song& s = a.doc.song();
  const std::vector<ObjectId> groups = takes::groupsOn(s, track);
  if (groups.empty()) return;
  if (groups.size() == 1) {
    ImGui::TextDisabled("%s", i18n::tr("Comp versions"));
    groupRows(a, groups[0]);
    return;
  }
  for (ObjectId g : groups) {
    ImGui::PushID(static_cast<int>(g));
    if (ImGui::BeginMenu(groupLabel(s, g).c_str())) {
      groupRows(a, g);
      ImGui::EndMenu();
    }
    ImGui::PopID();
  }
}

void flatten(App& a, const std::vector<ObjectId>& groups, const std::string& dir) {
  auto run = [&a, groups, dir] {
    std::string err;
    int made = 0;
    if (!a.doc.editSong("flatten comp", [&](Song& x) {
      for (ObjectId g : groups) made += takes::flatten(x, g, dir, &err) != kNoId;
    })) return;
    a.notify(made ? std::string(i18n::tr("The comp is one clip now (undo brings the takes back)")) : std::string(i18n::tr("Nothing to flatten: ")) + err);
  };
  int others = 0;
  for (ObjectId g : groups)
    if (const TakeComps* t = comps::find(a.doc.song(), g)) others += static_cast<int>(t->versions.size()) - 1;
  if (others == 0) {
    run();
    return;
  }
  a.confirm.open = true;
  a.confirm.title = i18n::tr("Flatten the comp?");
  a.confirm.subtitle = i18n::plural(others, "The comp that plays becomes one clip, and the other comp version is removed. Undo brings everything back.",
                                    "The comp that plays becomes one clip, and the other %d comp versions are removed. Undo brings everything back.");
  a.confirm.okLabel = i18n::tr("Flatten");
  a.confirm.action = run;
  a.confirm.noLabel.clear();
  a.confirm.noAction = nullptr;
}

namespace {
std::string chipText(const Song& s, ObjectId g, bool number) {
  const std::vector<std::string> n = comps::names(s, g);
  const int act = gl::clampSafe(comps::active(s, g), 0, static_cast<int>(n.size()) - 1);
  return number ? std::to_string(act + 1) : n[static_cast<size_t>(act)];
}
}  // namespace

float controlsRoom(App& a, int track) {
  switch (trackmodes::modeOf(a.doc.song(), track)) {
    case TrackMode::Audio: return 40.0f;       // arm and monitoring (the input name gives way first)
    case TrackMode::Unassigned: return 0.0f;
    default: return 16.0f;                     // the note arm dot
  }
}

float chipWidth(App& a, int track, bool number) {
  const Song& s = a.doc.song();
  if (!takes::lanesShown(s, track)) return 0.0f;
  const ObjectId g = groupOf(s, track);
  if (g == kNoId) return 0.0f;
  return std::ceil(a.fontRegular->CalcTextSizeA(theme::kFontCaption, FLT_MAX, 0, chipText(s, g, number).c_str()).x) + 12.0f;
}

int chipForm(App& a, int track, float room) {
  const float full = chipWidth(a, track, false);
  if (full <= 0) return 0;
  if (full <= room) return 1;
  return chipWidth(a, track, true) <= room ? 2 : 0;
}

bool drawChip(App& a, ImDrawList* dl, int track, float x0, float x1, float y, bool hovHead, bool number) {
  const Song& s = a.doc.song();
  const ObjectId g = groupOf(s, track);
  if (g == kNoId || x1 - x0 < 12) return false;
  const auto& P = theme::pal();
  const std::vector<std::string> n = comps::names(s, g);
  const std::string name = chipText(s, g, false), shown = chipText(s, g, number);
  const ImVec2 p0(x0, y - 2), p1(x1, y + theme::kFontCaption + 2);
  const ImVec2 m = ImGui::GetIO().MousePos;
  const bool hot = hovHead && m.x >= p0.x && m.x < p1.x && m.y >= p0.y && m.y < p1.y;
  const bool several = n.size() > 1;
  dl->AddRectFilled(p0, p1, hot ? P.surface700 : theme::mix(P.surface800, P.ink, 0.35f), theme::radiusSm());
  dl->AddRect(p0, p1, several ? theme::withAlpha(P.accent, 0.8f) : P.lineStrong, theme::radiusSm());
  dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(std::round((x0 + x1 - a.fontRegular->CalcTextSizeA(theme::kFontCaption, FLT_MAX, 0, shown.c_str()).x) * 0.5f), y - 1),
              several ? P.text : P.textDim, shown.c_str());
  gHead.track = track, gHead.chip = shown;
  if (hot) a.setHint(name + ": " + i18n::tr("the comp that plays \xC2\xB7 click: switch, new comp version, rename, delete"));
  return hot;
}

void openChipMenu(int track, ImVec2 anchor) {
  gChipTrack = track;
  gChipAnchor = anchor;
  gChipOpen = true;
}

void chipMenu(App& a) {
  if (gChipOpen) {
    ImGui::OpenPopup("##compchip");
    ImGui::SetNextWindowPos(gChipAnchor);
    gChipOpen = false;
  }
  if (ImGui::BeginPopup("##compchip")) {
    if (groupOf(a.doc.song(), gChipTrack) == kNoId) ImGui::CloseCurrentPopup();
    menuItems(a, gChipTrack);
    ImGui::EndPopup();
  }
}

void takesRow(App& a, int track, bool recording) {
  const Song& s = a.doc.song();
  const std::vector<ObjectId> groups = takes::groupsOn(s, track);
  const auto& P = theme::pal();
  constexpr float kInfoCol = 80.0f;  // RecordRowsUi's take info column ("bar 2.1 to 3.1"), from the row's start
  for (ObjectId g : groups) {
    ImGui::PushID(static_cast<int>(g));
    const std::vector<std::string> names = comps::names(s, g);
    int act = comps::active(s, g);
    if (groups.size() > 1) ImGui::TextColored(theme::vec(P.textDim), "%s", groupLabel(s, g).c_str());
    const ImVec2 row = ImGui::GetCursorScreenPos();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Comp"));
    ImGui::SameLine();
    ImGui::SetCursorScreenPos(ImVec2(row.x + kInfoCol, row.y));
    gRowX = ImGui::GetCursorScreenPos().x;
    const bool locked = comps::locked(s, g);
    ImGui::BeginDisabled(recording || locked);
    // The versions: one of n, one joined control (lit: the one that plays).
    std::vector<const char*> labels;
    for (const std::string& n : names) labels.push_back(n.c_str());
    const int was = act;
    if (ui::Segmented("##versions", labels.data(), static_cast<int>(labels.size()), &act) && act != was) switchTo(a, g, act);
    {  // dev: the first version's segment ("sdlat compseg0"); the segments share the control's width
      const ImVec2 l0 = ImGui::GetItemRectMin(), l1 = ImGui::GetItemRectMax();
      const float w = (l1.x - gRowX - 4) / static_cast<float>(std::max<size_t>(1, labels.size()));  // (the item is the whole control)
      devNoteRectAt("compseg0", gRowX + 2, l0.y, gRowX + 2 + w, l1.y);
    }
    ui::Hint("The comp versions: click one to switch to it (one undo step)");
    lockedHint(a, locked);
    ImGui::SameLine(0, theme::kS2);
    if (reclook::rlButton(a, i18n::tr("New"), reclook::Kind::Normal, 0, "New comp version: keeps this comp and starts another from a copy of it"))
      addVersion(a, g);
    lockedHint(a, locked);
    if (names.size() > 1) {
      ImGui::SameLine(0, theme::kS2);
      if (reclook::rlButton(a, i18n::tr("Rename..."), reclook::Kind::Normal, 0, "Names the comp version that plays now")) {
        std::snprintf(gName, sizeof gName, "%s", names[static_cast<size_t>(was)].c_str());
        gRenaming = g, gRenameIndex = was;
        ImGui::OpenPopup("##comprename");
      }
      if (gRenaming == g && ImGui::BeginPopup("##comprename")) {
        ImGui::TextUnformatted(i18n::tr("Name"));
        ImGui::SetNextItemWidth(200);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        const bool enter = ImGui::InputText("##name", gName, sizeof gName, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        ImGui::SameLine();
        if ((ui::PrimaryButton(i18n::tr("Rename"), 0, nullptr) || enter) && gName[0]) {
          renameVersion(a, g, gRenameIndex, gName);
          gRenaming = kNoId;
          ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
      }
      ImGui::SameLine(0, theme::kS2);
      if (reclook::rlButton(a, i18n::tr("Delete"), reclook::Kind::Normal, 0, "Deletes the comp version that plays now and switches to the one before it"))
        removeVersion(a, g, was);
      lockedHint(a, locked);
    }
    ImGui::EndDisabled();
    ImGui::PopID();
  }
}

void stepCommand(App& a, int dir) {
  const Song& s = a.doc.song();
  const ObjectId g = comps::stepGroup(s, std::vector<ObjectId>(a.playlist.selected.begin(), a.playlist.selected.end()));
  if (g == kNoId) {
    a.notify(i18n::tr("No take group has comp versions yet (New comp version in the take lanes' menu)"));
    return;
  }
  if (comps::locked(s, g)) {
    a.warn(i18n::tr("This track is locked"));
    return;
  }
  const int n = static_cast<int>(comps::find(s, g)->versions.size());
  switchTo(a, g, ((comps::active(s, g) + (dir > 0 ? 1 : -1)) % n + n) % n);
}

bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args, int frame) {
  if (cmd != "comps") return false;
  auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
  const std::string w = arg(0);
  const int tr = std::atoi(arg(1).c_str());
  const ObjectId g = groupOf(a.doc.song(), tr);
  if (w == "new") {
    addVersion(a, g);
  } else if (w == "switch") {
    switchTo(a, g, std::atoi(arg(2).c_str()));
  } else if (w == "step") {
    stepCommand(a, std::atoi(arg(2).c_str()));
  } else if (w == "rename") {
    renameVersion(a, g, std::atoi(arg(2).c_str()), arg(3));
  } else if (w == "delete") {
    removeVersion(a, g, std::atoi(arg(2).c_str()));
  } else if (w == "lane") {  // as a click on a lane header: take <arg 2> over the whole group
    const int k = std::atoi(arg(2).c_str());
    a.doc.editSong("comp take", [&](Song& x) { takes::compRange(x, tr, k, 0, std::numeric_limits<Tick>::max() / 4); });
  } else if (w == "flatten") {  // as the lanes' menu: Flatten the comp (asks first with other versions)
    flatten(a, takes::groupsOn(a.doc.song(), tr), std::string(std::getenv("HOME") ? std::getenv("HOME") : ".") + "/comps-flatten");
  } else if (w == "confirm") {  // the open question: its title, then its OK
    const bool open = static_cast<bool>(a.confirm.action);  // (the prompt clears `open` once it shows)
    std::printf("comps frame %d: confirm [%s] %s\n", frame, open ? a.confirm.title.c_str() : "", open ? "done" : "none");
    if (open) {
      auto f = std::move(a.confirm.action);
      a.confirm = {};
      f();
    }
    std::fflush(stdout);
  } else {
    const Song& s = a.doc.song();
    std::printf("comps frame %d:", frame);
    for (int t : takes::tracksWithTakes(s)) {
      for (ObjectId id : takes::groupsOn(s, t)) {
        std::printf(" track %d active %d [", t, comps::active(s, id));
        const std::vector<std::string> n = comps::names(s, id);
        for (size_t i = 0; i < n.size(); ++i) std::printf("%s%s", i ? "|" : "", n[i].c_str());
        std::printf("] playing");
        for (const Clip& c : s.playlist)
          if (c.takeGroup == id && !c.muted) std::printf(" %d@%lld", c.take, static_cast<long long>(c.start));
        std::printf(";");
      }
    }
    std::printf(" header track %d name %s chip [%s] takesrow x %.1f info %.1f", gHead.track, gHead.cut ? "cut" : "full", gHead.chip.c_str(),
                static_cast<double>(gRowX), static_cast<double>(gInfoX));
    std::printf(" undo [%s]\n", a.doc.history().undoLabel().c_str());
    std::fflush(stdout);
  }
  return true;
}

}  // namespace gl::compui
