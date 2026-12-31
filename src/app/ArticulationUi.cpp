#include "ArticulationUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include "../core/Articulations.h"
#include "../core/ClampSafe.h"
#include "../core/I18n.h"
#include "../core/Presets.h"
#include "../core/SfzMap.h"
#include "../engine/Sample.h"
#include "../packs/samplers/samplers.h"
#include "App.h"
#include "ContextMenus.h"
#include "Keys.h"
#include "Theme.h"
#include "Widgets.h"

namespace gl::artui {
namespace {
constexpr float kRowH = 17.0f, kTop = 4.0f;
constexpr int kMaxRows = 6;

struct Editor {
  ObjectId channel = kNoId;
  int learn = 0;    // the entry waiting for a switch (its id)
  int focus = 0;    // the entry whose name gets the keyboard
  uint64_t edit = 0;
  std::string saveName;
};
Editor gEd;
arts::Map gCopied;
std::map<ObjectId, int> gCurrent;

// SFZ files on a network drive: read in the background, their maps by path until taken.
std::mutex& gReadMu = *new std::mutex;
std::map<std::string, arts::Map>& gRead = *new std::map<std::string, arts::Map>;
struct Waiting {
  ObjectId channel = kNoId;
  std::string sfz;
  bool asked = false;  // from the menu: it replaces the map and says when there is nothing
};
std::vector<Waiting> gWaiting;

std::string sfzOf(const Channel& c) {
  return c.plugin.type == "gl.multisampler" && !c.plugin.data.empty() ? packs::samplers::parseZoneMap(c.plugin.data).sfzPath : std::string();
}
arts::Map switchesIn(const std::string& sfz) {
  sfz::Instrument ins;
  return !sfz.empty() && sfz::load(sfz, ins) ? arts::fromSfz(ins) : arts::Map{};
}
// False: the file is being read.
bool readSwitches(const std::string& sfz, arts::Map& out) {
  if (sfz.empty() || !mustNotReadNow(sfz)) {
    out = switchesIn(sfz);
    return true;
  }
  {
    std::lock_guard<std::mutex> lk(gReadMu);
    if (auto it = gRead.find(sfz); it != gRead.end()) {
      out = std::move(it->second);
      gRead.erase(it);
      return true;
    }
  }
  readInBackground("articulations\n" + sfz, [sfz] {
    arts::Map m = switchesIn(sfz);
    std::lock_guard<std::mutex> lk(gReadMu);
    gRead[sfz] = std::move(m);
  });
  return false;
}
void takeRead(App& a) {
  for (size_t i = 0; i < gWaiting.size();) {
    const Waiting w = gWaiting[i];
    const Channel* c = a.doc.song().channel(w.channel);
    arts::Map m;
    const bool here = c && sfzOf(*c) == w.sfz;
    if (here && !readSwitches(w.sfz, m)) {
      ++i;
      continue;
    }
    gWaiting.erase(gWaiting.begin() + static_cast<std::ptrdiff_t>(i));
    if (!here) continue;
    if (m.empty()) {
      if (w.asked) a.notify("This instrument has no keyswitches");
    } else if (w.asked || c->articulations.empty()) {
      arts::edit(a.doc, w.channel, "articulations of the SFZ", arts::adopt(m, c->articulations));
    }
  }
}

struct Strip {
  int row = -1;  // the row being painted
  float x = 0;
  uint64_t key = 0x41525400000000ull;
  float scroll = 0;
  std::vector<float> rowsY, notesX;  // as last drawn (devCommand)
  float nameX = 0;
};
Strip gStrip;

bool folded(const App& a) { return a.settings.getBool("piano.articulationsFolded"); }

std::string keyText(int k) {
  Articulation x;
  x.number = k;
  return arts::switchText(x).substr(4);
}

std::vector<PresetEntry> savedMaps(App& a) { return listArticulationMaps(presetRoot(a.configDir())); }

void inputText(const char* id, std::string& s, bool* changed) {
  char buf[96];
  std::snprintf(buf, sizeof buf, "%s", s.c_str());
  *changed = ImGui::InputText(id, buf, sizeof buf);
  if (*changed) s = buf;
}
}  // namespace

void openEditor(App& a, ObjectId channel) {
  if (!a.doc.song().channel(channel)) return;
  gEd = {};
  gEd.channel = channel;
  ImGui::SetWindowFocus(ui::windowTitle("Articulations").c_str());
}

void fillNew(Channel& c) {
  if (!readSwitches(sfzOf(c), c.articulations)) gWaiting.push_back({c.id, sfzOf(c), false});
}

void reset() {
  gEd = {};
  gCurrent.clear();
  gWaiting.clear();
}

int current(ObjectId channel, const std::vector<Articulation>& map) {
  if (map.empty()) return 0;
  auto it = gCurrent.find(channel);
  return map[static_cast<size_t>(articulationIndex(map, it == gCurrent.end() ? 0 : it->second))].id;
}

void midi(App& a, const MidiMessage& m) {
  if (gEd.channel == kNoId || gEd.learn == 0) return;
  const Channel* c = a.doc.song().channel(gEd.channel);
  if (!c) return;
  arts::Map map = c->articulations;
  for (auto& x : map) {
    if (x.id != gEd.learn) continue;
    if (m.noteOn()) x.kind = ArtSwitch::Key, x.number = m.d1;
    else if (m.kind() == 0xB0 && m.d1 < 120) x.kind = ArtSwitch::Controller, x.number = m.d1, x.value = m.d2;
    else if (m.kind() == 0xC0) x.kind = ArtSwitch::Program, x.number = m.d1;
    else return;
    gEd.learn = 0;
    arts::edit(a.doc, gEd.channel, "articulation switch", map);
    return;
  }
}

void draw(App& a) {
  if (!gWaiting.empty()) takeRead(a);
  if (gEd.channel == kNoId) return;
  const Channel* c = a.doc.song().channel(gEd.channel);
  if (!c) {
    gEd = {};
    return;
  }
  const auto& P = theme::pal();
  bool open = true;
  ui::PlaceNextDialog(ImVec2(590, 0), ImGuiCond_FirstUseEver, ImVec2(480, 0));
  if (!ImGui::Begin(ui::windowTitle("Articulations").c_str(), &open,
                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking)) {
    ImGui::End();
    if (!open) gEd = {};
    return;
  }
  ui::KeepWindowInViewport();
  const ObjectId ch = gEd.channel;
  arts::Map map = c->articulations;
  bool changed = false;
  int removed = -1;
  const char* label = "edit articulation";
  uint64_t key = 0;
  // One undo step from an item's press to its release.
  auto took = [&](bool did, int field, int id) {
    if (ImGui::IsItemActivated()) ++gEd.edit;
    if (did) changed = true, key = 0x41525445ull << 24 ^ (gEd.edit << 12) ^ (static_cast<uint64_t>(id) << 4) ^ static_cast<uint64_t>(field);
  };

  ImGui::TextColored(theme::vec(P.textDim), "%s", c->name.c_str());
  const float cellPad = ImGui::GetStyle().CellPadding.y * 2, rowH = ImGui::GetFrameHeight() + cellPad, textH = ImGui::GetTextLineHeight() + cellPad;
  float tableH = textH + 4;
  for (size_t i = 0; i < map.size(); ++i) tableH += rowH + (arts::switchTaken(map, i) ? textH : 0.0f);
  tableH = std::min(tableH, 12.0f * rowH);
  if (map.empty()) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 460);
    ImGui::TextUnformatted(i18n::tr("Name the instrument's articulations and what switches to each. Every note then keeps its own, and the switch is sent just before it."));
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, 4));
  } else if (ImGui::BeginTable("##map", 6, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY, ImVec2(560, tableH))) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("##colour", 0, 22);
    ImGui::TableSetupColumn(i18n::tr("Name"), 0, 150);
    ImGui::TableSetupColumn(i18n::tr("Switch"), 0, 104);
    ImGui::TableSetupColumn(i18n::tr("Value"), 0, 104);
    ImGui::TableSetupColumn("##learn", 0, 62);
    ImGui::TableSetupColumn("##remove", 0, 24);
    ImGui::TableNextRow();
    for (const char* h : {"", "Name", "Switch", "Value"}) {
      ImGui::TableNextColumn();
      if (*h) ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr(h));
    }
    for (size_t i = 0; i < map.size(); ++i) {
      Articulation& x = map[i];
      ImGui::PushID(x.id);
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      float f[3] = {static_cast<float>(x.color >> 16 & 255) / 255.0f, static_cast<float>(x.color >> 8 & 255) / 255.0f, static_cast<float>(x.color & 255) / 255.0f};
      const bool col = ImGui::ColorEdit3("##colour", f, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoAlpha);
      if (col) x.color = static_cast<Rgb>(std::lround(f[0] * 255)) << 16 | static_cast<Rgb>(std::lround(f[1] * 255)) << 8 | static_cast<Rgb>(std::lround(f[2] * 255));
      took(col, 1, x.id);
      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-1);
      if (gEd.focus == x.id) ImGui::SetKeyboardFocusHere(), gEd.focus = 0;
      bool named = false;
      inputText("##name", x.name, &named);
      took(named, 2, x.id);
      ImGui::TableNextColumn();
      static const char* const kKinds[] = {i18n::N_("Key"), i18n::N_("Controller"), i18n::N_("Program")};
      if (ui::BeginCombo("##kind", i18n::tr(kKinds[static_cast<int>(x.kind)]), 100)) {
        for (int k = 0; k < static_cast<int>(ArtSwitch::Count); ++k)
          if (ImGui::Selectable(i18n::tr(kKinds[k]), k == static_cast<int>(x.kind))) x.kind = static_cast<ArtSwitch>(k), x.number = std::min(x.number, switchMax(x.kind)), changed = true;
        ImGui::EndCombo();
      }
      ImGui::TableNextColumn();
      const bool learning = gEd.learn == x.id;
      if (learning) ImGui::PushStyleColor(ImGuiCol_Border, theme::vec(P.hot));
      if (x.kind == ArtSwitch::Controller) {
        ImGui::SetNextItemWidth(50);
        took(ImGui::DragInt("##cc", &x.number, 0.2f, 0, switchMax(x.kind), "CC %d", ImGuiSliderFlags_AlwaysClamp), 3, x.id);
        ui::Hint("The controller's number: drag, or double-click to type");
        ImGui::SameLine(0, 4);
        ImGui::SetNextItemWidth(46);
        took(ImGui::DragInt("##val", &x.value, 0.3f, 0, 127, "%d", ImGuiSliderFlags_AlwaysClamp), 4, x.id);
        ui::Hint("The value that chooses this articulation: drag, or double-click to type");
      } else {
        const std::string shown = x.kind == ArtSwitch::Key ? keyText(x.number) : "%d";
        ImGui::SetNextItemWidth(100);
        took(ImGui::DragInt("##num", &x.number, 0.2f, 0, 127, shown.c_str(), ImGuiSliderFlags_AlwaysClamp), 3, x.id);
        ui::Hint(x.kind == ArtSwitch::Key ? "The key that switches (its MIDI number in brackets): drag, or double-click to type the number"
                                          : "The program, counted from 0: drag, or double-click to type");
      }
      if (learning) ImGui::PopStyleColor();
      ImGui::TableNextColumn();
      if (ui::TextButton(learning ? "Waiting##learn" : "Learn##learn", learning, 58,
                         "Takes the next key, controller or program from your MIDI keyboard"))
        gEd.learn = learning ? 0 : x.id;
      ImGui::TableNextColumn();
      if (ui::IconButton("##remove", ui::Icon::Close, false, 22, "Remove this articulation; its notes play the first one")) removed = static_cast<int>(i);
      if (arts::switchTaken(map, i)) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(1);
        std::string other;
        for (size_t k = 0; k < map.size(); ++k)
          if (k != i && arts::sameSwitch(map[k], x)) {
            other = map[k].name;
            break;
          }
        char buf[200];
        std::snprintf(buf, sizeof buf, i18n::tr("Same switch as %s"), other.c_str());
        ImGui::TextColored(theme::vec(P.danger), "%s", buf);
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  if (removed >= 0) {
    map.erase(map.begin() + removed);
    changed = true, key = 0, label = "remove articulation";
  }

  if (ui::TextButton("Add articulation", false, 0, "A new entry, with the switch after the last one")) {
    if (map.size() < static_cast<size_t>(kMaxArticulations)) {
      Articulation x = arts::fresh(a.doc.song(), ch);
      char name[64];
      std::snprintf(name, sizeof name, i18n::tr("Articulation %d"), static_cast<int>(map.size()) + 1);
      x.name = name;
      gEd.focus = x.id;
      map.push_back(x);
      changed = true, key = 0, label = "add articulation";
    }
  }
  ImGui::SameLine();
  if (ui::TextButton("Map...", ImGui::IsPopupOpen("##maps"), 0, "Copy, save and load the whole map")) ImGui::OpenPopup("##maps");
  bool save = false;
  auto replace = [&](const arts::Map& with, const char* what) {
    map = arts::adopt(with, c->articulations);
    changed = true, key = 0, label = what;
  };
  if (ImGui::BeginPopup("##maps")) {
    if (ImGui::MenuItem(i18n::tr("Copy map"), nullptr, false, !map.empty())) gCopied = map;
    if (ImGui::MenuItem(i18n::tr("Paste map"), nullptr, false, !gCopied.empty())) replace(gCopied, "paste articulation map");
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Save map..."), nullptr, false, !map.empty())) save = true;
    const std::vector<PresetEntry> saved = savedMaps(a);
    if (ImGui::BeginMenu(i18n::tr("Load map"), !saved.empty())) {
      for (const auto& e : saved)
        if (ImGui::MenuItem((e.folder.empty() ? e.name : e.folder + " / " + e.name).c_str())) {
          arts::Map m;
          if (arts::loadMap(e.file, m)) replace(m, "load articulation map");
          else a.notify("This file is not an articulation map", true);
        }
      ImGui::EndMenu();
    }
    if (c->plugin.type == "gl.multisampler") {
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Fill from the SFZ instrument"))) {
        arts::Map m;
        if (!readSwitches(sfzOf(*c), m)) gWaiting.push_back({ch, sfzOf(*c), true});
        else if (m.empty()) a.notify("This instrument has no keyswitches");
        else replace(m, "articulations of the SFZ");
      }
    }
    ImGui::EndPopup();
  }
  if (save) gEd.saveName = c->name, ImGui::OpenPopup("##savemap");
  if (ImGui::BeginPopup("##savemap")) {
    ImGui::TextUnformatted(i18n::tr("Map name"));
    ImGui::SetNextItemWidth(240);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    bool typed = false;
    inputText("##mapname", gEd.saveName, &typed);
    const bool enter = ImGui::IsItemDeactivated() && keys::enterPressed();
    std::string safe = gEd.saveName;
    for (char& ch2 : safe)
      if (std::string("/\\:*?\"<>|").find(ch2) != std::string::npos) ch2 = '-';
    while (!safe.empty() && (safe.front() == ' ' || safe.front() == '.')) safe.erase(safe.begin());
    bool taken = false;
    for (const auto& e : savedMaps(a)) taken = taken || (e.folder.empty() && e.name == safe);
    if ((ui::PrimaryButton(taken ? "Replace" : "Save", 0, nullptr, !safe.empty()) || enter) && !safe.empty()) {
      const bool ok = arts::saveMap(presetRoot(a.configDir()), map, safe);
      a.notify(ok ? "Articulation map saved: " + safe : std::string("The map could not be saved"), !ok);
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  ImGui::End();
  if (changed) arts::edit(a.doc, ch, label, map, key);
  if (!open) gEd = {};
}

void noteMenu(App& a, bool enabled) {
  const ObjectId ch = a.selChannel;
  const Channel* c = a.doc.song().channel(ch);
  if (!c || !ImGui::BeginMenu(i18n::tr("Articulation"))) return;
  for (const auto& x : c->articulations) {
    ImGui::PushID(x.id);
    if (ImGui::MenuItem(x.name.empty() ? arts::switchText(x).c_str() : x.name.c_str(), arts::switchText(x).c_str(), false, enabled))
      menus::pianoEdit(a, "set articulation", [id = x.id](auto& n, auto& s) {
        const bool any = std::find(s.begin(), s.end(), true) != s.end();
        for (size_t i = 0; i < n.size(); ++i)
          if (!any || (i < s.size() && s[i])) n[i].articulation = id;
      });
    ImGui::PopID();
  }
  if (!c->articulations.empty()) ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Edit articulations..."))) a.later([&a, ch] { openEditor(a, ch); });
  ImGui::EndMenu();
}

float stripHeight(App& a, const Channel* c, float canvasH) {
  if (!c || c->articulations.empty()) return 0;
  if (folded(a)) return kTop + kRowH;
  const int rows = std::min(static_cast<int>(c->articulations.size()), kMaxRows);
  const int fit = std::max(1, static_cast<int>(canvasH * 0.35f / kRowH));
  return kTop + kRowH * static_cast<float>(std::min(rows, fit));
}

bool stripScrolls(App& a, const std::vector<Articulation>& map, float height) {
  return height > 0 && !folded(a) && kRowH * static_cast<float>(map.size()) > height - kTop + 0.5f;
}

bool strip(App& a, ImDrawList* dl, const StripView& v, const std::function<void(const std::vector<size_t>&, int, uint64_t)>& set) {
  const auto& P = theme::pal();
  const ImGuiIO& io = ImGui::GetIO();
  const ImVec2 m = io.MousePos;
  const arts::Map& map = *v.map;
  const std::vector<Note>& notes = *v.notes;
  const float y0 = v.min.y + kTop, h = v.max.y - y0;
  const bool fold = folded(a);
  const float total = fold ? kRowH : kRowH * static_cast<float>(map.size());
  const bool over = v.hovered && m.y >= v.min.y && m.y < v.max.y && m.x >= v.left && m.x < v.max.x;
  if (over && io.MouseWheel != 0) gStrip.scroll -= std::round(io.MouseWheel) * kRowH;
  gStrip.scroll = gl::clampSafe(gStrip.scroll, 0.0f, std::max(0.0f, total - h));
  if (!v.active) gStrip.row = -1;
  auto rowY = [&](size_t r) { return y0 + (fold ? 0.0f : static_cast<float>(r) * kRowH - gStrip.scroll); };
  const int rowAt = over && m.y >= y0 ? std::min(static_cast<int>((m.y - y0 + gStrip.scroll) / kRowH), static_cast<int>(map.size()) - 1) : -1;
  const int cur = current(v.channel, map);
  const float fold0 = v.left + 3, name0 = v.left + 17;
  const bool overFold = over && m.x < name0 && m.y >= y0 && m.y < y0 + kRowH;

  dl->AddRectFilled(ImVec2(v.left, v.min.y), v.max, P.dark ? P.field : P.surface950);
  dl->AddRectFilled(ImVec2(v.left, v.min.y), ImVec2(v.max.x, v.min.y + 3), P.dark ? P.surface800 : P.lineStrong);
  dl->AddLine(ImVec2(v.left, v.min.y + 3), ImVec2(v.max.x, v.min.y + 3), P.dark ? P.ink : P.lineStrong);
  dl->PushClipRect(ImVec2(v.left, y0), v.max, true);
  const float fs = theme::kFontLabel, ty = std::floor((kRowH - fs) * 0.5f);
  for (size_t r = 0; r < map.size() && !fold; ++r) {
    const float y = rowY(r);
    if (y + kRowH < y0 || y > v.max.y) continue;
    const bool hot = rowAt == static_cast<int>(r) && !overFold;
    if (hot) dl->AddRectFilled(ImVec2(name0, y), ImVec2(v.max.x, y + kRowH), theme::withAlpha(P.text, 0.05f));
    dl->AddLine(ImVec2(name0, y + kRowH - 0.5f), ImVec2(v.max.x, y + kRowH - 0.5f), theme::withAlpha(P.line, 0.6f));
    const ImU32 col = theme::content(map[r].color);
    const bool isCur = map[r].id == cur;
    dl->AddRectFilled(ImVec2(name0, y + 3), ImVec2(name0 + 3, y + kRowH - 3), col);
    theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(name0 + 6, y + ty), v.min.x - name0 - 9, isCur || hot ? P.text : P.textFaint,
                        map[r].name.empty() ? arts::switchText(map[r]).c_str() : map[r].name.c_str());
  }
  if (fold) theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(name0, y0 + ty), v.min.x - name0 - 3, P.textFaint, i18n::tr("Articulations"));
  ui::drawIcon(dl, fold ? ui::Icon::Chevron : ui::Icon::ChevronDown, ImVec2(fold0 + 5, y0 + kRowH * 0.5f), 9, overFold ? P.text : P.textFaint);
  dl->PopClipRect();
  dl->AddLine(ImVec2(v.min.x - 1, y0), ImVec2(v.min.x - 1, v.max.y), P.lineStrong);

  dl->PushClipRect(ImVec2(v.min.x, y0), v.max, true);
  for (size_t i = 0; i < notes.size() && i < v.x0.size(); ++i) {
    if (notes[i].slide || v.x1[i] < v.min.x || v.x0[i] > v.max.x) continue;
    const size_t r = static_cast<size_t>(articulationIndex(map, notes[i].articulation));
    const float y = rowY(r);
    if (y + kRowH < y0 || y > v.max.y) continue;
    const bool sel = v.selected->count(i) > 0;
    const ImVec2 b0(std::round(v.x0[i]), y + 3), b1(std::max(std::round(v.x0[i]) + 3, std::round(v.x1[i]) - 1), y + kRowH - 3);
    dl->AddRectFilled(b0, b1, theme::withAlpha(theme::content(map[r].color), notes[i].muted ? 0.35f : 1.0f), theme::radiusSm());
    if (sel) dl->AddRect(b0, b1, P.hot, theme::radiusSm(), 0, 1.5f);
  }
  dl->PopClipRect();
  if (!fold && total > h + 0.5f) {
    const float t0 = y0 + h * gStrip.scroll / total, t1 = t0 + h * h / total;
    dl->AddRectFilled(ImVec2(v.max.x - 4, t0), ImVec2(v.max.x - 1, t1), theme::withAlpha(P.text, 0.3f), 1.5f);
  }

  gStrip.rowsY.clear(), gStrip.notesX.clear();
  gStrip.nameX = name0 + 10;
  for (size_t r = 0; r < map.size(); ++r) gStrip.rowsY.push_back(rowY(r) + kRowH * 0.5f);
  for (size_t i = 0; i < v.x0.size(); ++i) gStrip.notesX.push_back((v.x0[i] + v.x1[i]) * 0.5f);

  const bool press = over && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
  if (overFold) {
    a.setHint(fold ? i18n::tr("Show the articulation rows") : i18n::tr("Fold the articulation rows"));
    if (press) a.settings.set("piano.articulationsFolded", !fold);
    return true;
  }
  if (over && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    openEditor(a, v.channel);
    return true;
  }
  if (fold) return over;
  if (rowAt >= 0) {
    const Articulation& x = map[static_cast<size_t>(rowAt)];
    const char* does = m.x < v.min.x ? i18n::tr("click: the selected and the next notes \xC2\xB7 right-click: edit the map")
                                     : i18n::tr("click or drag over notes to set it (selected notes only when one of them is hit) \xC2\xB7 right-click: edit the map");
    a.setHint(x.name + " (" + arts::switchText(x) + "): " + does);
  }
  if (press && rowAt >= 0) {
    const int id = map[static_cast<size_t>(rowAt)].id;
    gCurrent[v.channel] = id;
    gStrip.key += 256;
    if (m.x < v.min.x) {
      const std::vector<size_t> all(v.selected->begin(), v.selected->end());
      if (!all.empty()) set(all, id, 0);
      return true;
    }
    gStrip.row = rowAt;
    gStrip.x = m.x;
  }
  if (gStrip.row >= 0 && gStrip.row < static_cast<int>(map.size())) {
    const float a0 = std::min(gStrip.x, m.x), a1 = std::max(gStrip.x, m.x);
    gStrip.x = m.x;
    std::vector<size_t> hit;
    bool anySel = false;
    for (size_t i = 0; i < notes.size() && i < v.x0.size(); ++i)
      if (!notes[i].slide && v.x0[i] <= a1 && v.x1[i] > a0 && v.x1[i] > v.min.x && v.x0[i] < v.max.x) hit.push_back(i), anySel = anySel || v.selected->count(i);
    if (anySel) hit.erase(std::remove_if(hit.begin(), hit.end(), [&](size_t i) { return !v.selected->count(i); }), hit.end());
    const int id = map[static_cast<size_t>(gStrip.row)].id;
    hit.erase(std::remove_if(hit.begin(), hit.end(), [&](size_t i) { return notes[i].articulation == id; }), hit.end());
    if (!hit.empty()) set(hit, id, gStrip.key);
    return true;
  }
  return over;
}

void devCommand(App& a, const std::vector<std::string>& args) {
  const std::string cmd = args.empty() ? "dump" : args[0];
  const int n = args.size() > 1 ? std::atoi(args[1].c_str()) : 0;
  const Song& s = a.doc.song();
  if (cmd == "open" && n >= 1 && n <= static_cast<int>(s.channels.size())) openEditor(a, s.channels[static_cast<size_t>(n - 1)].id);
  if (cmd == "channel" && n >= 1 && n <= static_cast<int>(s.channels.size())) a.selectChannel(s.channels[static_cast<size_t>(n - 1)].id);
  if (cmd == "learn") {
    const Channel* c = s.channel(gEd.channel);
    gEd.learn = c && n >= 1 && n <= static_cast<int>(c->articulations.size()) ? c->articulations[static_cast<size_t>(n - 1)].id : 0;
  }
  if (cmd == "fold") a.settings.set("piano.articulationsFolded", !folded(a));
  if (cmd == "midi" && args.size() > 3) {
    MidiMessage m;
    m.status = static_cast<uint8_t>(std::strtol(args[1].c_str(), nullptr, 16));
    m.d1 = static_cast<uint8_t>(std::atoi(args[2].c_str()));
    m.d2 = static_cast<uint8_t>(std::atoi(args[3].c_str()));
    midi(a, m);
  }
  if (cmd == "add" && args.size() > 1) a.addInstrument("gl.multisampler", args[1]);
  if (cmd == "remove") {
    const Channel* c = s.channel(gEd.channel);
    if (c && n >= 1 && n <= static_cast<int>(c->articulations.size())) {
      arts::Map map = c->articulations;
      map.erase(map.begin() + (n - 1));
      arts::edit(a.doc, gEd.channel, "remove articulation", map);
    }
  }
  if (cmd == "dump") {
    for (const auto& c : s.channels)
      for (const auto& x : c.articulations) std::printf("artic %s: %d %s %s\n", c.name.c_str(), x.id, x.name.c_str(), arts::switchText(x).c_str());
    if (const auto* p = s.pattern(a.curPattern))
      if (auto it = p->notes.find(a.selChannel); it != p->notes.end()) {
        std::printf("artic notes");
        for (const auto& x : it->second) std::printf(" %d", x.articulation);
        std::printf("\n");
      }
    if (!gStrip.rowsY.empty()) {
      std::printf("artic rows");
      for (float y : gStrip.rowsY) std::printf(" %.1f", y);
      std::printf(" names %.1f notes", gStrip.nameX);
      for (float x : gStrip.notesX) std::printf(" %.1f", x);
      std::printf("\n");
    }
    std::fflush(stdout);
  }
}

}  // namespace gl::artui
