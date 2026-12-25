// Gridline — "seltmann" pack: the layouts behind the editor's pickers: the groups (Starred, Recent,
// the kinds, Mine), stars and recent use, the person's own layouts, the regions each layout plays on
// this chop, the press / hold / hover gesture, and the Compact picker (one button with the layout's
// name and a list under it). The library list itself is drawn by the Library column form
// (seltmann_column_ui.cpp).
// A quick click keeps a layout (one undo step) and plays it; holding a row (or the play button)
// plays it on the current chop without changing anything (the setting "play while the pointer
// rests" plays on hover). "Custom (yours)" keeps the hand-made sequence a layout replaced.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include "../../app/PluginSkin.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../core/Settings.h"
#include "seltmann_ui.h"

namespace gl::packs::seltmann::sui {

using theme::pal;
namespace fs = std::filesystem;

namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// The groups of the strip's tabs and the library: Starred, Recent, then the PresetTab kinds.
enum Group { GroupStarred = 0, GroupRecent, GroupKinds };
constexpr int kGroups = GroupKinds + TabCount;

const char* groupName(int g) {
  static const char* const n[kGroups] = {i18n::N_("Starred"), i18n::N_("Recent"), i18n::N_("Flip"),     i18n::N_("Phrase"),
                                         i18n::N_("Breaks"),  i18n::N_("Micro"),  i18n::N_("Creative"), i18n::N_("Mine")};
  return g >= 0 && g < kGroups ? n[g] : "";
}

const char* groupHint(int g) {
  static const char* const n[kGroups] = {i18n::N_("The layouts you starred"),
                                         i18n::N_("The layouts you used last, and your own sequence a layout replaced"),
                                         i18n::N_("Instant flips that work on anything"),
                                         i18n::N_("Bars and phrases re-ordered (A B A C), and loops"),
                                         i18n::N_("Breaks re-cut in eighths and sixteenths, and fills"),
                                         i18n::N_("Tiny grains in new rhythms and melodies"),
                                         i18n::N_("Shuffles, reverses, octave jumps and gates"),
                                         i18n::N_("Your own saved layouts")};
  return g >= 0 && g < kGroups ? n[g] : "";
}

void loadUser(App& a, Ed& e) {
  if (e.userLoaded) return;
  e.user = loadUserPresets(userLayoutDir(a));
  e.userLoaded = true;
}

// The layouts of a group (search: every layout whose name or hint matches).
std::vector<const Preset*> groupList(App& a, Ed& e, int g, const std::string& q) {
  loadUser(a, e);
  std::vector<const Preset*> v;
  if (!q.empty()) {
    for (const auto& p : factoryPresets())
      if (lower(p.name + " " + p.hint).find(q) != std::string::npos) v.push_back(&p);
    for (const auto& p : e.user)
      if (lower(p.name).find(q) != std::string::npos) v.push_back(&p);
    return v;
  }
  const LayoutPrefs& pr = prefs(a, e);
  if (g == GroupStarred) {
    for (const auto& n : pr.stars)
      if (const Preset* p = findLayout(a, e, n)) v.push_back(p);
  } else if (g == GroupRecent) {
    for (const auto& n : pr.recent)
      if (const Preset* p = findLayout(a, e, n)) v.push_back(p);
  } else if (g - GroupKinds == TabMine) {
    for (const auto& p : e.user) v.push_back(&p);
  } else {
    for (const auto& p : factoryPresets())
      if (presetTabOf(p.category) == g - GroupKinds) v.push_back(&p);
  }
  return v;
}

// The "Custom (yours)" layout: the hand-made sequence the last layout replaced.
const Preset& customPreset() {
  static Preset p;
  p.name = i18n::tr("Custom (yours)");
  p.hint = i18n::tr("Your own sequence from before the last layout");
  return p;
}

}  // namespace

// ------------------------------------------------------------------ K-347 (the Tracker's screens)
int layoutGroupCount() { return kGroups; }
const char* layoutGroupName(int g) { return groupName(g); }
const char* layoutGroupHint(int g) { return groupHint(g); }
std::vector<const Preset*> layoutGroup(App& a, Ed& e, int g, const std::string& query) { return groupList(a, e, g, lower(query)); }
const Preset& customLayout() { return customPreset(); }

bool saveLayoutAs(App& a, const PluginTarget& t, Ed& e, const std::string& name) {
  if (name.empty()) return false;
  if (!saveUserPreset(userLayoutDir(a), name, e.m, static_cast<float>(paramOf(a, t, SmSwing)), static_cast<int>(std::lround(paramOf(a, t, SmSpeed))))) {
    a.notify(i18n::tr("Could not save the layout"), true);
    return false;
  }
  e.userLoaded = false;
  a.notify(std::string(i18n::tr("Saved the layout ")) + name);
  return true;
}

bool deleteUserLayout(App& a, Ed& e, const std::string& name) {
  loadUser(a, e);
  for (const auto& p : e.user)
    if (p.name == name) {
      std::string file;  // (the file name saveUserPreset gave it)
      for (char c : name) file += (std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_') ? c : '_';
      std::error_code ec;
      const bool gone = fs::remove(fs::path(userLayoutDir(a)) / (file + ".seltmann"), ec);
      e.userLoaded = false;
      LayoutPrefs& pr = prefs(a, e);
      pr.stars.erase(std::remove(pr.stars.begin(), pr.stars.end(), name), pr.stars.end());
      pr.recent.erase(std::remove(pr.recent.begin(), pr.recent.end(), name), pr.recent.end());
      savePrefs(a, e);
      if (gone) a.notify(std::string(i18n::tr("Deleted the layout ")) + name);
      return gone;
    }
  return false;
}

// ------------------------------------------------------------------ shared
std::string userLayoutDir(App& a) { return (fs::path(a.configDir()) / "seltmann" / "layouts").string(); }

LayoutPrefs& prefs(App& a, Ed& e) {
  if (!e.prefsLoaded) {
    e.prefs = loadLayoutPrefs((fs::path(a.configDir()) / "seltmann" / "layout-prefs.txt").string());
    e.prefsLoaded = true;
  }
  return e.prefs;
}

void savePrefs(App& a, Ed& e) {
  if (!saveLayoutPrefs((fs::path(a.configDir()) / "seltmann" / "layout-prefs.txt").string(), e.prefs))
    a.notify(i18n::tr("Could not save the starred layouts"), true);
}

const Preset* findLayout(App& a, Ed& e, const std::string& name) {
  for (const auto& p : factoryPresets())
    if (p.name == name) return &p;
  loadUser(a, e);
  for (const auto& p : e.user)
    if (p.name == name) return &p;
  return nullptr;
}

const std::vector<int>& layoutChips(Ed& e, const Preset& p) {
  if (e.chipsFor != e.data) {
    e.chips.clear();
    e.chipsFor = e.data;
  }
  auto it = e.chips.find(p.name);
  if (it != e.chips.end()) return it->second;
  const Model pv = previewModel(e.m, sampleOf(e).get(), p, e.seed);
  return e.chips[p.name] = stepRegions(pv, 16);
}

float regionChips(ImDrawList* dl, App& a, ImVec2 p0, float maxW, float h, const std::vector<int>& regions, int total) {
  const auto& P = pal();
  const float cw = h, gap = 3;
  float x = p0.x;
  for (size_t i = 0; i < regions.size(); ++i) {
    if (x + cw > p0.x + maxW - (i + 1 < regions.size() ? 18 : 0)) {
      char more[24];
      std::snprintf(more, sizeof more, "+%zu", regions.size() - i);
      dl->AddText(a.fontMono, theme::kFontLabel - 1, ImVec2(x + 1, p0.y + (h - theme::kFontLabel) * 0.5f), P.textFaint, more);
      x += 18;
      break;
    }
    const int k = regions[i];
    const ImVec2 q0(x, p0.y), q1(x + cw, p0.y + h);
    if (k < 0 || k >= std::max(1, total)) {
      dl->AddRect(q0, q1, theme::withAlpha(P.line, 1.0f), 3);
    } else {
      dl->AddRectFilled(q0, q1, regionColor(k, 0.92f), 3);
      const std::string L = regionName(k);
      textC(dl, a.fontBold, L.size() > 1 ? h * 0.5f : h * 0.68f, ImVec2((q0.x + q1.x) * 0.5f, (q0.y + q1.y) * 0.5f), theme::contrastText(regionColor(k)), L.c_str());
    }
    x += cw + gap;
  }
  return x - p0.x;
}

void layoutGesture(App& a, const PluginTarget& t, Ed& e, const Preset& p, bool clicked, bool previewOnly) {
  constexpr double kHold = 0.3, kRest = 0.45;
  // Click, hold and rest are timed on the interface's clock, as its own clicks and double-clicks
  // are: the wall clock for a person, and a scripted click stays a click on a slow machine (a
  // frame of software OpenGL can take a few hundred ms).
  const double now = ImGui::GetTime();
  const bool hv = ImGui::IsItemHovered(), ac = ImGui::IsItemActive();
  if (ImGui::IsItemActivated()) {
    e.pressAt = now;
    e.previewHeld = true;
  }
  if (ac) {
    if ((previewOnly || now - e.pressAt >= kHold) && e.previewName != p.name) previewStart(a, t, e, p);
    if (e.previewName == p.name) e.previewSeen = true;
  }
  if (ImGui::IsItemDeactivated()) {
    const bool quick = now - e.pressAt < kHold;
    e.previewHeld = false;
    if (e.previewName == p.name) previewStop(a, t, e);
    if (clicked && quick && !previewOnly) keepLayout(a, t, e, p);
  }
  // the setting: the pointer resting on a card plays it
  static bool hoverPlays = false;
  static double hoverRead = -1;
  if (a.now - hoverRead > 1.0) {  // (read once a second: the setting rarely changes)
    hoverPlays = a.settings.getBool("seltmann.hoverPreview");
    hoverRead = a.now;
  }
  if (hoverPlays && hv && !ac && !e.previewHeld) {
    if (e.hoverName != p.name) e.hoverName = p.name, e.hoverAt = now;
    if (now - e.hoverAt >= kRest && e.previewName != p.name) previewStart(a, t, e, p);
    if (e.previewName == p.name) e.previewSeen = true;
  }
  if (hv && !ac) {
    std::string tip = p.name + "\n" + i18n::tr(p.hint.c_str());
    tip += std::string("\n") + (previewOnly ? i18n::tr("Hold to hear it on your chop.") : i18n::tr("Click to use it. Hold to hear it on your chop first."));
    ui::Tooltip(tip.c_str());
  }
}

// Right-click on the layouts: whether resting the pointer on a card plays it (a setting, for you).
void layoutsMenu(App& a, ImVec2 p0, ImVec2 p1) {
  if (ImGui::IsMouseClicked(1) && ImGui::IsMouseHoveringRect(p0, p1) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
      !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
    ImGui::OpenPopup("##slayoutsmenu");
  if (ImGui::BeginPopup("##slayoutsmenu")) {
    bool on = a.settings.getBool("seltmann.hoverPreview");
    if (ImGui::MenuItem(i18n::tr("Play on hover"), nullptr, &on)) {
      a.settings.set("seltmann.hoverPreview", on);
      a.settings.save(Settings::defaultPath());
    }
    if (ImGui::IsItemHovered()) ui::Tooltip(i18n::tr("Hear a layout while the pointer rests on it (else hold the mouse on it)"));
    ImGui::EndPopup();
  }
}

// ------------------------------------------------------------------ picker (Compact)
void drawLayoutPicker(App& a, const PluginTarget& t, Ed& e, ImVec2 p0, float w, float h) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  e.cards.clear();
  ImGui::SetCursorScreenPos(p0);
  if (ImGui::InvisibleButton("##spick", ImVec2(w, h))) ImGui::OpenPopup("##spickpop");
  const bool hv = ImGui::IsItemHovered();
  if (hv) ui::Tooltip(i18n::tr("The layout: pick another one (hold the play button of a row to hear it first)"));
  const ImVec2 p1(p0.x + w, p0.y + h);
  skin::raisedFace(dl, p0, p1, hv ? P.surface700 : P.surface800, theme::kRadiusBase);
  dl->AddRect(p0, p1, P.line, theme::kRadiusBase);
  const std::string cur = e.m.preset.empty() ? std::string(i18n::tr("Your sequence")) : e.m.preset;
  theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption, ImVec2(p0.x + 9, p0.y + (h - theme::kFontCaption) * 0.5f - 1), w - 30, P.text, cur.c_str());
  ui::drawIcon(dl, ui::Icon::ChevronDown, ImVec2(p1.x - 12, (p0.y + p1.y) * 0.5f), 10, P.textDim);
  e.cards.push_back({cur, ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f)});
  ImGui::SetNextWindowSizeConstraints(ImVec2(260, 0), ImVec2(320, 420));
  if (ImGui::BeginPopup("##spickpop")) {
    const int nSl = static_cast<int>(e.m.slices.size());
    int id = 0;
    for (int g = 0; g < kGroups; ++g) {
      const auto list = groupList(a, e, g, "");
      if (list.empty() && !(g == GroupRecent && e.hasCustom)) continue;
      ImGui::TextDisabled("%s", i18n::tr(groupName(g)));
      if (g == GroupRecent && e.hasCustom && ImGui::Selectable(customPreset().name.c_str())) restoreCustom(a, t, e);
      for (const Preset* p : list) {
        ImGui::PushID(id++);
        const ImVec2 r0 = ImGui::GetCursorScreenPos();
        const bool sel = ImGui::Selectable("##pickrow", p->name == e.m.preset, ImGuiSelectableFlags_AllowOverlap, ImVec2(0, 22));
        const float rw = ImGui::GetItemRectSize().x;
        ImDrawList* pl = ImGui::GetWindowDrawList();
        pl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(r0.x + 2, r0.y + 4), P.text, p->name.c_str());
        regionChips(pl, a, ImVec2(r0.x + 120, r0.y + 4), rw - 150, 14, layoutChips(e, *p), nSl);
        ImGui::SetCursorScreenPos(ImVec2(r0.x + rw - 22, r0.y + 1));
        ImGui::InvisibleButton("##pickplay", ImVec2(20, 20));
        layoutGesture(a, t, e, *p, false, true);
        ui::drawIcon(pl, p->name == e.previewName ? ui::Icon::SpeakerWaves : ui::Icon::Play, ImVec2(r0.x + rw - 12, r0.y + 11), 10,
                     p->name == e.previewName ? accent() : P.textDim);
        if (sel) {
          keepLayout(a, t, e, *p);
          ImGui::CloseCurrentPopup();
        }
        ImGui::PopID();
      }
    }
    ImGui::EndPopup();
  }
}

// ------------------------------------------------------------------ keys and pads
float clickVelocity(float y0, float y1, float y) {
  const float f = std::clamp((y - y0) / std::max(1.0f, y1 - y0), 0.0f, 1.0f);
  return 0.45f + 0.55f * f;
}

}  // namespace gl::packs::seltmann::sui
