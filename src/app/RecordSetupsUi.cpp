// Gridline — K-358 R3: record setups in the Record window. See RecordSetupsUi.h.
#include "RecordSetupsUi.h"
#include "A11yTree.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "App.h"
#include "RecordLook.h"
#include "Theme.h"
#include "Widgets.h"
#include "../core/I18n.h"
#include "../core/RecordSetups.h"
#include "imgui.h"

namespace gl::recsetsui {

namespace {
char gName[64] = {};
int gRenaming = -1;  // the setup whose name is being edited (-1: none)
ImVec2 gAnchor;      // where the name field opens: under the button that asked for it
std::vector<float> gRecallX;  // (dev) each row's Recall button left edge, last frame drawn

int armedCount(const RecSet& r) {
  int n = 0;
  for (const RecSet::Track& t : r.tracks) n += t.armed ? 1 : 0;
  return n;
}

void recallAndSay(App& a, int index) {
  const std::string name = a.doc.song().recordSetups[static_cast<size_t>(index)].name;
  const recsets::RecallResult r = recsets::recall(a.doc, index);
  std::string msg = i18n::tr("Recalled") + std::string(" ") + name;
  if (!r.skippedSafe.empty()) {
    std::string names;
    for (ObjectId id : r.skippedSafe)
      if (const MixerTrack* m = a.doc.song().mixerTrack(id)) names += (names.empty() ? "" : ", ") + m->name;
    msg += ". " + i18n::plural(static_cast<long>(r.skippedSafe.size()), C_("one", "Record safe, not armed: %s"), C_("many", "Record safe, not armed: %s"), names);
  }
  if (r.missing > 0) msg += ". " + i18n::plural(r.missing, "%d track of it no longer exists", "%d tracks of it no longer exist");
  a.notify(msg);
}

// A name field and its OK button in a popup (Save as / Rename). Returns true when confirmed with a name.
bool namePopup(const char* id, const char* ok) {
  bool done = false;
  if (ImGui::IsPopupOpen(id)) ImGui::SetNextWindowPos(gAnchor, ImGuiCond_Appearing);
  if (ImGui::BeginPopup(id)) {
    ImGui::TextUnformatted(i18n::tr("Name"));
    ImGui::SetNextItemWidth(220);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("##name", gName, sizeof gName, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    a11ytree::node(a11y::Role::TextField, i18n::tr("Name"), gName);  // K-475
    ImGui::SameLine();
    if ((ui::PrimaryButton(i18n::tr(ok), 0, nullptr) || enter) && gName[0]) {
      done = true;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  return done;
}
}  // namespace

void drawSection(App& a, bool recording) {
  const auto& P = theme::pal();
  const Song& s = a.doc.song();
  reclook::rlSection("SETUPS");
  int del = -1, recallAt = -1;
  auto armedText = [](const RecSet& r) {
    const int n = armedCount(r);
    return n ? i18n::plural(n, "%d track armed", "%d tracks armed") : std::string(i18n::tr("Nothing armed"));
  };
  gRecallX.clear();
  float valueW = 0;  // one column for the counts, so every row's buttons line up
  for (const RecSet& r : s.recordSetups) valueW = std::max(valueW, ImGui::CalcTextSize(armedText(r).c_str()).x);
  for (size_t i = 0; i < s.recordSetups.size(); ++i) {
    const RecSet& r = s.recordSetups[i];
    ImGui::PushID(static_cast<int>(i));
    ui::FormLabelFit(r.name.c_str(), reclook::kColumn, P.text);  // a name: not translated
    const float x0 = ImGui::GetCursorPosX();
    reclook::rlValue(armedText(r).c_str(), P.textDim);
    ImGui::SameLine(x0 + valueW + theme::kS2);
    ImGui::BeginDisabled(recording);
    if (reclook::rlButton(a, i18n::tr("Recall"), reclook::Kind::Normal, 0,
                          "Arms the tracks as saved, with their inputs, monitoring, record point, trim and polarity; the other tracks disarm. One undo step"))
      recallAt = static_cast<int>(i);
    gRecallX.push_back(ImGui::GetItemRectMin().x);
    ImGui::EndDisabled();
    ImGui::SameLine(0, theme::kS2);  // the group gap between buttons (K-544 CrowdCheck)
    if (reclook::rlButton(a, i18n::tr("Rename..."), reclook::Kind::Normal, 0, "Gives the setup another name")) {
      gAnchor = ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 4);
      std::snprintf(gName, sizeof gName, "%s", r.name.c_str());
      gRenaming = static_cast<int>(i);
      ImGui::OpenPopup("##rename");
    }
    if (gRenaming == static_cast<int>(i) && namePopup("##rename", "Rename") && r.name != gName &&
        !recsets::rename(a.doc, static_cast<int>(i), gName))
      a.warn(i18n::tr("Another record setup has that name"));
    ImGui::SameLine(0, theme::kS2);
    if (reclook::rlButton(a, i18n::tr("Delete"), reclook::Kind::Normal, 0, "Deletes the setup (the tracks stay as they are)")) del = static_cast<int>(i);
    ImGui::PopID();
  }
  if (recallAt >= 0) recallAndSay(a, recallAt);
  if (del >= 0) recsets::remove(a.doc, del);
  reclook::rlLabel(s.recordSetups.empty() ? "No setups yet" : "");
  if (reclook::rlButton(a, i18n::tr("Save the current setup..."), reclook::Kind::Normal, 0,
                        "Keeps which tracks are armed and how (input, mono or stereo, monitoring, record point, trim, polarity) under a name. Saved with the project; in a shared session it stays on this computer and is not sent to your collaborators")) {
    gAnchor = ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 4);
    std::snprintf(gName, sizeof gName, "%s", recsets::newName(s).c_str());
    ImGui::OpenPopup("##savesetup");
  }
  if (namePopup("##savesetup", "Save")) {
    recsets::save(a.doc, gName);
    a.notify(std::string(i18n::tr("Record setup saved:")) + " " + gName);
  }
}

std::string devRecallX() {
  std::string r;
  for (float x : gRecallX) r += " " + std::to_string(static_cast<int>(std::lround(x)));
  return r;
}

}  // namespace gl::recsetsui
