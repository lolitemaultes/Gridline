// Gridline - J-55 settings pages: the keyboard shortcut editor (every command
// of the central keymap, searchable, rebind with conflict check, reset) and
// the theme page (dark / light / follow system, accent and role colours,
// contrast, brightness, live preview; J-129: grouped as Appearance / Controls /
// Sounds, with the control style picker). Also the read-only shortcut reference
// shown by Help > Keyboard shortcuts (F1).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui_internal.h"
#include "A11yTree.h"  // K-475
#include "ControlStyle.h"
#include "../core/Motion.h"  // K-475 A1
#include "DisplayConfirmUi.h"
#include "Look.h"
#include "../../third_party/imgui/imgui.h"
#include "../core/I18n.h"
#include "../core/KeyCaps.h"
#include "../core/Keymap.h"
#include "App.h"
#include "Keys.h"
#include "LayoutPresets.h"
#include "MidiUi.h"
#include "SettingsPages.h"
#include "SmoothScrollUi.h"
#include "SoundThemeUi.h"
#include "TrackerPages.h"
#include "Theme.h"
#include "ThemeLayout.h"
#include "ThemeSettings.h"
#include "ContextMenus.h"
#include "GamepadUi.h"
#include "../core/ThemeImport.h"
#include "Widgets.h"

namespace gl {

using i18n::tr;
using theme::pal;

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

void label(const char* text, float x = 168.0f) { ui::FormLabelFit(tr(text), x, pal().textDim); }

// A key cap: mono text on a raised chip. Returns its width.
float keyChipW(const App& a, const char* text) { return a.fontMono->CalcTextSizeA(theme::kFontNumber, 1e9f, 0, text).x + 12; }

float keyChip(App& a, ImDrawList* dl, ImVec2 q, const char* text, ImU32 edge) {
  const auto& P = pal();
  const float w = keyChipW(a, text);
  dl->AddRectFilled(q, ImVec2(q.x + w, q.y + 20), P.surface800, theme::radiusSm());
  dl->AddRect(q, ImVec2(q.x + w, q.y + 20), edge, theme::radiusSm());
  dl->AddText(a.fontMono, theme::kFontNumber, ImVec2(q.x + 6, q.y + 3), P.text, text);
  return w;
}

void saveKeymap(App& a) { layoutui::saveKeymap(a); }  // K-79: per shortcut set

std::string commandName(const keys::Command& c) {
  return std::string(tr(c.label)) + " (" + tr(keys::contextName(c.context)) + ")";
}

struct KeyEditor {
  char search[96] = "";
  int context = -1;          // -1 = all
  std::string captureId;     // command waiting for a key
  bool captureAdd = false;   // add as an alternative instead of replacing
  std::string pendingId;     // conflict question open for this command
  keys::Chord pendingChord;
  bool pendingAdd = false;
  std::string message;       // last result (shadow notes, what was unbound)
  bool showPad = false;      // K-199: the controller's buttons in place of the key table
};
KeyEditor gKE;

void commitChord(App& a, const std::string& id, keys::Chord c, bool add) {
  auto& km = keys::keymap();
  std::vector<std::string> lost = km.assign(id, c, !add);
  saveKeymap(a);
  const keys::Command* cmd = keys::findCommand(id);
  std::string msg = keys::shown(c) + " " + tr("now runs") + " " + (cmd ? commandName(*cmd) : id) + ".";
  for (const auto& l : lost)
    if (const keys::Command* o = keys::findCommand(l)) msg += " " + std::string(tr("Removed from")) + " " + tr(o->label) + ".";
  for (const keys::Command* s : km.shadows(id, c))
    msg += " " + std::string(tr("Also used by")) + " " + commandName(*s) + ": " + tr("the editor's own shortcut wins while it has focus.");
  gKE.message = msg;
}

}  // namespace

// ----------------------------------------------------------- shortcuts ----
void shortcutSettingsPage(App& a, float fieldW) {
  const auto& P = pal();
  auto& km = keys::keymap();
  KeyEditor& E = gKE;

  // Capture: the next key (with its modifiers) becomes the binding; Esc cancels.
  if (!E.captureId.empty()) {
    keys::setCapturing(true);
    keys::Chord c;
    if (keys::captureChord(&c)) {
      const std::string id = E.captureId;
      E.captureId.clear();
      keys::setCapturing(false);
      if (c.key == keys::Key::Escape && c.mods == 0) {
        E.message = tr("No change.");
      } else if (km.conflicts(id, c).empty()) {
        commitChord(a, id, c, E.captureAdd);
      } else {
        E.pendingId = id, E.pendingChord = c, E.pendingAdd = E.captureAdd;
      }
    }
  }

  // K-79: the shortcut set (each layout preset has one; the overrides below belong to it).
  {
    const layout::Preset cur = layout::keyProfile(a.settings);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "%s", tr("Shortcut set"));
    ImGui::SameLine(0, theme::kS2);
    if (ui::BeginCombo("##keyset", tr(layout::displayName(cur)), 180)) {
      layout::Preset offered[layout::kPresetCount];  // K-534 D5-R6: Studio's and the Tracker's sets
      const int nOffered = layoutui::offered(offered);
      for (int k = 0; k < nOffered; ++k) {
        const layout::Preset p = offered[k];
        if (ImGui::Selectable(tr(layout::displayName(p)), p == cur) && p != cur) {
          a.settings.set("keys.profile", layout::id(p));
          layoutui::applyKeyProfile(a);
        }
      }
      ImGui::EndCombo();
    }
    ui::Hint("Which default shortcuts apply. Choosing a window layout can switch it too (Settings > Interface)");
    // GitHub #79: what is printed on the keys. Every shortcut (and the typing keyboard's note keys) is
    // named by the printed key that runs it; no shortcut moves.
    ImGui::SameLine(0, theme::kS4);
    if (ImGui::GetContentRegionAvail().x < ImGui::CalcTextSize(tr("My keys say")).x + theme::kS2 + 180) ImGui::NewLine();  // (a narrow window: below)
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "%s", tr("My keys say"));
    ImGui::SameLine(0, theme::kS2);
    if (ui::BeginCombo("##mykeys", tr(keycaps::capsName(typingLayout)), 180)) {
      for (TypingLayout l : keycaps::kCapsOrder)
        if (ImGui::Selectable(tr(keycaps::capsName(l)), typingLayout == l)) setTypingLayout(a, l);
      ImGui::EndCombo();
    }
    ui::Hint("What is printed on your keys. Shortcuts and the typing keyboard's keys are named after it; no shortcut moves");
  }
  // Toolbar: search, context filter, reset all.
  ImGui::SetNextItemWidth(std::min(fieldW, 260.0f));
  ImGui::InputTextWithHint("##keysearch", tr("Search commands or keys"), E.search, sizeof E.search);
  ui::FocusRing();
  ImGui::SameLine(0, theme::kS2);
  const char* ctxPreview = E.context < 0 ? tr("All windows") : tr(keys::contextName(static_cast<keys::Context>(E.context)));
  a11ytree::formLabel(tr("Filter"));  // K-475: it names the list
  if (ui::BeginCombo("##keyctx", ctxPreview, 180)) {
    if (ImGui::Selectable(tr("All windows"), E.context < 0)) E.context = -1;
    for (int i = 0; i < static_cast<int>(keys::Context::Count); ++i)
      if (ImGui::Selectable(tr(keys::contextName(static_cast<keys::Context>(i))), E.context == i)) E.context = i;
    ImGui::EndCombo();
  }
  ImGui::SameLine(0, theme::kS2);
  ImGui::BeginDisabled(!km.anyCustomized());
  if (ui::TextButton(tr("Reset all"), false, 0, tr("Every shortcut back to the default map"))) {
    km.resetAll();
    saveKeymap(a);
    E.message = tr("All shortcuts are back to their defaults.");
  }
  ImGui::EndDisabled();
  // K-199: with a controller in use, its buttons can be listed in place of the key table.
  const bool padList = gamepadui::listening(a);
  static bool padFirst = true;
  if (padFirst) E.showPad = gamepadui::gameMode(), padFirst = false;  // no keyboard in Game mode: the buttons first
  if (padList) {
    ImGui::SameLine(0, theme::kS2);
    if (ui::TextButton(tr("Controller"), E.showPad, 0, tr("The game controller's buttons in place of the key list"))) E.showPad = !E.showPad;
  }
  if (padList && E.showPad) {
    ImGui::Dummy(ImVec2(0, theme::kS1));
    gamepadui::bindingsTable(a, std::max(160.0f, ImGui::GetContentRegionAvail().y - 4));
    return;
  }

  // Conflict question / last message.
  if (!E.pendingId.empty()) {
    const keys::Command* cmd = keys::findCommand(E.pendingId);
    std::string who;
    for (const keys::Command* o : km.conflicts(E.pendingId, E.pendingChord)) who += (who.empty() ? "" : ", ") + std::string(tr(o->label));
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::vec(P.danger), "%s",
                       keycaps::conflictQuestion(keys::named(E.pendingChord), who, cmd ? tr(cmd->label) : E.pendingId.c_str()).c_str());
    ImGui::PopTextWrapPos();
    if (ui::PrimaryButton(tr("Reassign"), 0, tr("Takes the shortcut away from the other command"))) {
      commitChord(a, E.pendingId, E.pendingChord, E.pendingAdd);
      E.pendingId.clear();
    }
    ImGui::SameLine(0, theme::kS2);
    if (ui::TextButton(tr("Cancel"), false, 0)) {
      E.pendingId.clear();
      E.message = tr("No change.");
    }
  } else if (!E.captureId.empty()) {
    const keys::Command* cmd = keys::findCommand(E.captureId);
    ImGui::TextColored(theme::vec(P.hot), "%s", keycaps::capturePrompt(cmd ? tr(cmd->label) : "").c_str());
  } else {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::vec(P.textDim), "%s",
                       E.message.empty() ? tr("Shortcuts act in the window shown in brackets. A window's own shortcut wins over a global one while that window has focus.")
                                         : E.message.c_str());
    ImGui::PopTextWrapPos();
  }
  ImGui::Dummy(ImVec2(0, theme::kS1));

  // The command table.
  const std::string q = lower(E.search);
  // Action buttons, each as wide as its (translated) label needs: one long word never widens the other three.
  float bw[4], actionsW = 3 * theme::kS1;
  {
    int k = 0;
    for (const char* l : {"Change", "Add", "Clear", "Default"}) {
      bw[k] = std::max(58.0f, std::ceil(ImGui::CalcTextSize(tr(l)).x + 2 * ImGui::GetStyle().FramePadding.x));
      actionsW += bw[k++];
    }
  }
  // The row's actions, in the row.
  auto rowActions = [&](const keys::Command& c) {
    const bool custom = km.customized(c.id);
    auto next = [] { ImGui::SameLine(0, theme::kS1); };
    if (ui::TextButton("Change", E.captureId == c.id && !E.captureAdd, bw[0], tr("Press the new key combination next"))) {
      E.captureId = c.id, E.captureAdd = false, E.pendingId.clear();
    }
    next();
    if (ui::TextButton("Add", E.captureId == c.id && E.captureAdd, bw[1], tr("Adds a second shortcut for this command"))) {
      E.captureId = c.id, E.captureAdd = true, E.pendingId.clear();
    }
    next();
    ImGui::BeginDisabled(km.bindings(c.id).empty());
    if (ui::TextButton("Clear", false, bw[2], tr("No shortcut for this command"))) {
      km.set(c.id, {});
      saveKeymap(a);
      E.message = std::string(tr(c.label)) + ": " + tr("no shortcut.");
    }
    ImGui::EndDisabled();
    next();
    ImGui::BeginDisabled(!custom);
    if (ui::TextButton("Default", false, bw[3], tr("Back to the default shortcut"))) {
      // The default chord may be in use elsewhere by now: take it back from there.
      km.reset(c.id);
      for (const auto& ch : c.defaults)
        for (const keys::Command* o : km.conflicts(c.id, ch)) {
          std::vector<keys::Chord> b = km.bindings(o->id);
          b.erase(std::remove(b.begin(), b.end(), ch), b.end());
          km.set(o->id, b);
        }
      saveKeymap(a);
      E.message = std::string(tr(c.label)) + ": " + tr("default shortcut restored.");
    }
    ImGui::EndDisabled();
  };
  const float tableH = std::max(160.0f, ImGui::GetContentRegionAvail().y - 4);
  const ImGuiTableFlags tf = ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH;
  if (!ui::BeginRowTable("##keymap", 3, tf, ImVec2(0.0f, tableH))) return;
  // K-545: 190 px for the keys; where a translated name needs the room, no more than the longest keys take.
  float keysW = 190.0f;
  {
    const ImGuiStyle& st = ImGui::GetStyle();
    float nameNeed = 0, keysNeed = std::ceil(ImGui::CalcTextSize(tr("Shortcut")).x);
    for (const auto& c : keys::commands()) {
      nameNeed = std::max(nameNeed, ImGui::CalcTextSize(tr(c.label)).x);
      float w = 0;
      for (const auto& ch : km.bindings(c.id)) w += keyChipW(a, keys::shown(ch).c_str()) + theme::kS1;
      keysNeed = std::max(keysNeed, w);
    }
    const float nameW = ImGui::GetContentRegionAvail().x - st.ScrollbarSize - 6 * st.CellPadding.x - actionsW - keysW;
    if (nameNeed > nameW) keysW = gl::clampSafe(keysW - std::ceil(nameNeed - nameW), std::min(keysW, keysNeed), keysW);
  }
  ImGui::TableSetupScrollFreeze(0, 1);
  ImGui::TableSetupColumn(tr("Command"), ImGuiTableColumnFlags_WidthStretch);
  ImGui::TableSetupColumn(tr("Shortcut"), ImGuiTableColumnFlags_WidthFixed, keysW);
  ImGui::TableSetupColumn("##actions", ImGuiTableColumnFlags_WidthFixed, actionsW);
  // K-475: headings where there is a text: the empty one over the buttons was a button without a name for a screen reader.
  ImGui::TableNextRow(ImGuiTableRowFlags_Headers, ImGui::TableGetHeaderRowHeight());
  for (int i = 0; i < 2; ++i) {
    ImGui::TableSetColumnIndex(i);
    ImGui::PushID(i);
    ImGui::TableHeader(ImGui::TableGetColumnName(i));
    ImGui::PopID();
  }
  int lastCtx = -1;
  for (const auto& c : keys::commands()) {
    const int ctx = static_cast<int>(c.context);
    if (E.context >= 0 && ctx != E.context) continue;
    const std::string chords = keys::labels(c.id);
    if (!q.empty()) {
      const std::string hay = lower(std::string(tr(c.label)) + " " + c.label + " " + keys::formerName(c.id) + " " + c.id + " " + chords + " " + tr(keys::contextName(c.context)));
      if (hay.find(q) == std::string::npos) continue;
    }
    if (ctx != lastCtx) {
      lastCtx = ctx;
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      std::string up = tr(keys::contextName(c.context));
      ImGui::Dummy(ImVec2(0, 2));
      up = i18n::upper(up);
      ui::Label(up.c_str());
    }
    ImGui::PushID(c.id);
    ImGui::TableNextRow(ImGuiTableRowFlags_None, 24.0f);
    ImGui::TableNextColumn();
    const bool custom = km.customized(c.id);
    ImGui::AlignTextToFramePadding();
    ui::TextFit(tr(c.label), ImGui::GetContentRegionAvail().x, custom ? P.hot : P.text, false);
    ImGui::TableNextColumn();
    {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      ImVec2 q0 = ImGui::GetCursorScreenPos();
      q0.y += 2;
      const float maxX = q0.x + ImGui::GetContentRegionAvail().x;
      const bool capturingThis = E.captureId == c.id;
      if (capturingThis) {
        keyChip(a, dl, q0, E.captureAdd ? "+ ..." : "...", P.hot);
      } else if (km.bindings(c.id).empty()) {
        dl->AddText(ImVec2(q0.x, q0.y + 3), P.textFaint, tr("none"));
      } else {
        float x = q0.x;
        for (const auto& ch : km.bindings(c.id)) {
          const std::string t = keys::shown(ch);
          if (x + 40 > maxX) break;
          x += keyChip(a, dl, ImVec2(x, q0.y), t.c_str(), custom ? P.hot : P.line) + theme::kS1;
        }
      }
      ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, 22));
      if (ImGui::IsItemHovered() && !chords.empty()) {
        std::string tip = chords;
        for (const auto& ch : km.bindings(c.id))
          for (const keys::Command* s : km.shadows(c.id, ch)) tip += "\n" + keys::shown(ch) + ": " + std::string(tr("also")) + " " + commandName(*s);
        ui::Tooltip(tip.c_str());
      }
    }
    ImGui::TableNextColumn();
    rowActions(c);
    ImGui::PopID();
  }
  ImGui::EndTable();
}

// Help > Keyboard shortcuts: the live map (read-only) plus mouse gestures.
void shortcutReference(App& a) {
  const auto& P = pal();
  if (ui::TextButton(tr("Change shortcuts..."), false, 0, tr("Settings > Shortcuts"))) {
    a.showSettings = true;
    a.settingsTab = 8;
  }
  ImGui::Dummy(ImVec2(0, theme::kS1));
  const float keyCol = std::min(200.0f, ImGui::GetContentRegionAvail().x * 0.42f);
  // K-314 (C-06): docked in a narrow side panel each row is two lines, what it does over its keys,
  // so neither is cut to a few letters.
  const bool narrow = ImGui::GetContentRegionAvail().x < 340.0f;
  auto row = [&](const char* keysText, const char* what) {
    ImVec2 q = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (narrow) {
      const float w = ImGui::GetContentRegionAvail().x;
      theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption + 1, ImVec2(q.x, q.y + 2), w, P.textDim, what);
      keyChip(a, dl, ImVec2(q.x, q.y + 20), theme::fitText(keysText, w - 16), P.line);
      ImGui::Dummy(ImVec2(w, 44));
      return;
    }
    const char* fitted = theme::fitText(keysText, keyCol - 16);
    keyChip(a, dl, q, fitted, P.line);
    theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption + 1, ImVec2(q.x + keyCol, q.y + 3), ImGui::GetContentRegionAvail().x - keyCol, P.textDim,
                        what);
    ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, 22));
  };
  auto heading = [&](const char* text) {
    std::string up = text;
    up = i18n::upper(up);
    ImGui::Dummy(ImVec2(0, theme::kS2));
    ui::Label(up.c_str());
  };
  int lastCtx = -1;
  for (const auto& c : keys::commands()) {
    const std::string k = keys::labels(c.id);
    if (k.empty()) continue;
    if (static_cast<int>(c.context) != lastCtx) {
      lastCtx = static_cast<int>(c.context);
      heading(tr(keys::contextName(c.context)));
    }
    row(k.c_str(), tr(c.label));
  }
  heading(tr("Mouse"));
  row(tr("Ctrl+wheel / Alt+wheel"), tr("Zoom / row height"));
  row(tr("Alt+drag"), tr("Bypass snap"));
  row(tr("Right-click"), tr("Delete note"));
  // c080-clips-rdel: the playlist in Studio and the Arrangement in Clips (the Tracker has no clips to sweep).
  if (!trackerpages::active(a)) row(tr("Right-click / right-drag clips"), tr("Delete clips (the name or its arrow: clip menu)"));
  row(tr("Double-click clip"), tr("Edit its pattern"));
  heading(tr("Typing keyboard"));
  const auto typingRow = [](const char* keys) {
    std::string names;
    for (const char* c = keys; *c; ++c) names += (names.empty() ? "" : " ") + typingKeyName(*c);
    return names;
  };
  row(typingRow("zsxdcvgbhnjm").c_str(), tr("Lower octave (C to B)"));
  row(typingRow("q2w3er5t6y7u").c_str(), tr("Upper octave"));
  heading(tr("Knobs"));
  row(tr("Drag / Shift+drag"), tr("Change / fine"));
  row(tr("Double-click"), tr("Reset"));
  row(tr("Right-click"), tr("Type a value"));
}

// --------------------------------------------------------------- theme ----
namespace {

void applyTheme(App& a) { theme::applyFromSettings(a.settings); }

// One role colour: swatch (picker), the theme default when unset, a Default button.
bool roleColour(const char* id, const char* name, const char* hint, uint32_t* value, uint32_t themeDefault) {
  bool changed = false;
  label(name);
  ImGui::PushID(id);
  const uint32_t shown = *value == theme::Tweaks::kKeep ? themeDefault : *value;
  float f[3] = {((shown >> 16) & 0xFF) / 255.f, ((shown >> 8) & 0xFF) / 255.f, (shown & 0xFF) / 255.f};
  if (ImGui::ColorEdit3("##c", f, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoAlpha)) {
    *value = (static_cast<uint32_t>(f[0] * 255 + 0.5f) << 16) | (static_cast<uint32_t>(f[1] * 255 + 0.5f) << 8) | static_cast<uint32_t>(f[2] * 255 + 0.5f);
    changed = true;
  }
  ui::Hint(tr(hint));
  ImGui::SameLine(0, theme::kS2);
  ImGui::BeginDisabled(*value == theme::Tweaks::kKeep);
  if (ui::TextButton("Default", false, 0, "The theme's own colour")) {
    *value = theme::Tweaks::kKeep;
    changed = true;
  }
  ImGui::EndDisabled();
  ImGui::SameLine(0, theme::kS2);
  ImGui::TextColored(theme::vec(pal().textFaint), "%s", *value == theme::Tweaks::kKeep ? tr("theme default") : theme::colourText(*value).c_str());
  ImGui::PopID();
  return changed;
}

uint32_t rgbOf(ImU32 c) { return ((c >> IM_COL32_R_SHIFT) & 0xFF) << 16 | ((c >> IM_COL32_G_SHIFT) & 0xFF) << 8 | ((c >> IM_COL32_B_SHIFT) & 0xFF); }

// A small studio scene drawn with the live palette: toolbar with lit tools,
// step pads, LEDs, an LCD field, a grid with a selection and the song position.
void themePreview() {
  const auto& P = pal();
  const float w = ImGui::GetContentRegionAvail().x, h = 132.0f;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 o = ImGui::GetCursorScreenPos();
  dl->AddRectFilled(o, ImVec2(o.x + w, o.y + h), P.surface900, theme::radiusLg());
  dl->AddRect(o, ImVec2(o.x + w, o.y + h), P.line, theme::radiusLg());
  // Toolbar strip. J-137: its parts follow one another and stop at the right
  // edge, so a narrow page shows fewer of them instead of overlapping or
  // cutting one in half.
  dl->AddRectFilled(ImVec2(o.x + 1, o.y + 1), ImVec2(o.x + w - 1, o.y + 30), P.chrome, theme::radiusLg(), ImDrawFlags_RoundCornersTop);
  const float right = o.x + w - theme::kS3;
  float x = o.x + 7;
  const ui::Icon icons[] = {ui::Icon::ToolDraw, ui::Icon::ToolPaint, ui::Icon::ToolDelete, ui::Icon::ToolSelect, ui::Icon::ToolZoom};
  for (int i = 0; i < 5 && x + 22 <= right; ++i, x += 26) {
    const ImVec2 c(x + 11, o.y + 15);
    if (i == 0) dl->AddRectFilled(ImVec2(c.x - 11, c.y - 11), ImVec2(c.x + 11, c.y + 11), P.surface700, theme::radius());
    ui::drawIcon(dl, icons[i], c, 14, i == 0 ? theme::lit(P.hot) : P.textDim);
  }
  x += theme::kS2;
  // LCD field (the real LCD drawing of the control style).
  if (x + 80 <= right) {
    ui::Lcd(dl, ImVec2(x, o.y + 5), ImVec2(80, 20), "140.000", false, false);
    x += 80 + theme::kS3;
  }
  // LEDs.
  if (x + 40 <= right) {
    for (int i = 0; i < 3; ++i) ui::Led(dl, ImVec2(x + 5 + i * 16.0f, o.y + 15), 4.5f, i != 1);
    x += 40 + theme::kS3;
  }
  // Text levels.
  {
    const struct { const char* t; ImU32 c; } levels[] = {{tr("Text"), P.text}, {tr("Caption"), P.textDim}, {tr("Hint"), P.textFaint}};
    for (const auto& l : levels) {
      const float tw = ImGui::CalcTextSize(l.t).x;
      if (x + tw > right) break;
      dl->AddText(ImVec2(x, o.y + 7), l.c, l.t);
      x += tw + theme::kS3;
    }
  }
  // Step pads as the channel rack draws them: a channel colour, and the step
  // under the song position outlined inside its pad (ui::StepPlayOutline).
  for (int i = 0; i < 16; ++i) {
    const float sx = o.x + 12 + i * 20.0f;
    if (sx + 18 > o.x + w * 0.5f) break;
    const ImVec2 s0(sx, o.y + 42), s1(sx + 17, o.y + 62);
    ui::StepPad(dl, s0, s1, i % 4 == 0 || i == 6, (i / 4) % 2 == 1, false, theme::rgb(0x5FA8D3), 1.0f);
    if (i == 9) ui::StepPlayOutline(dl, s0, s1);
  }
  // Grid well with a selection and the song position.
  const ImVec2 g0(o.x + 12, o.y + 72), g1(o.x + w - 12, o.y + h - 10);
  dl->AddRectFilled(g0, g1, P.well, theme::radiusSm());
  for (int i = 0; i <= 16; ++i) {
    const float x = g0.x + (g1.x - g0.x) * i / 16.0f;
    dl->AddLine(ImVec2(x, g0.y), ImVec2(x, g1.y), i % 4 == 0 ? P.gridBar : P.gridBeat);
  }
  const float sx0 = g0.x + (g1.x - g0.x) * 0.25f, sx1 = g0.x + (g1.x - g0.x) * 0.5f;
  dl->AddRectFilled(ImVec2(sx0, g0.y + 8), ImVec2(sx1, g0.y + 22), theme::withAlpha(P.accent, 0.35f), 2);
  dl->AddRect(ImVec2(sx0, g0.y + 8), ImVec2(sx1, g0.y + 22), P.accent, 2);
  dl->AddRectFilled(ImVec2(g0.x + (g1.x - g0.x) * 0.56f, g0.y + 28), ImVec2(g0.x + (g1.x - g0.x) * 0.72f, g0.y + 40), theme::content(0x5FA8D3), 2);
  const float px = g0.x + (g1.x - g0.x) * 0.62f;
  dl->AddLine(ImVec2(px, g0.y), ImVec2(px, g1.y), P.playhead, 2.0f);
  ImGui::Dummy(ImVec2(w, h));
}

// Group heading of the Theme page: a title over a rule.
void groupHeading(App& a, const char* title, bool first = false) {
  if (!first) ImGui::Dummy(ImVec2(0, theme::kS3));
  ImGui::PushFont(a.fontBold, theme::kFontTitle);
  ImGui::TextUnformatted(tr(title));
  ImGui::PopFont();
  const ImVec2 q = ImGui::GetCursorScreenPos();
  ImGui::GetWindowDrawList()->AddLine(ImVec2(q.x, q.y), ImVec2(q.x + ImGui::GetContentRegionAvail().x, q.y), pal().line, 1.0f);
  ImGui::Dummy(ImVec2(0, theme::kS2));
}

// One card of the control style picker: the style's own knob, fader and a
// meter, its name and a line about it. Returns true when clicked.
//
// J-137: everything stays inside the card's own rectangle (the selection ring
// too: it was drawn 3 px outside and the page's clip cut it on the first and
// last card). The controls are the real ones (ui::DrawKnob / DrawFader /
// DrawMeter, the code the mixer and the editors draw with), at their real
// sizes, centred as one group: a wider card adds room around them, it never
// stretches or spreads them. Their layout never depends on time; only the
// meter level moves, and only while interface animations are on. Geometry:
// ThemeLayout.h (checked headless by tests/test_theme_layout.cpp).
bool styleCard(App& a, ui::ControlStyle s, bool selected, float w, float h) {
  static const char* const kTitles[] = {i18n::N_("Classic"), i18n::N_("Graphite"), i18n::N_("Hairline"), i18n::N_("Lumen"),
                                        i18n::N_("Slate")};
  static const char* const kBlurbs[] = {i18n::N_("The earlier look"), i18n::N_("Machined, lit by Paper"),
                                        i18n::N_("Flat lines, one accent"), i18n::N_("Dark glass, values as light"),
                                        i18n::N_("Studio slate, one finish")};
  const int i = static_cast<int>(s);
  const auto& P = pal();
  ImGui::PushID(i);
  const ImVec2 o = ImGui::GetCursorScreenPos();
  const bool clicked = ImGui::InvisibleButton("card", ImVec2(w, h));
  const bool hov = ImGui::IsItemHovered();
  ui::Hint(tr(kBlurbs[i]));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const themelayout::Card L = themelayout::card(o.x, o.y, w, h);
  auto v2 = [](float x, float y) { return ImVec2(x, y); };
  dl->PushClipRect(o, ImVec2(o.x + w, o.y + h), true);  // nothing leaves the card
  {
    const ui::ControlStyleScope scope(s);
    const ImVec2 p0 = v2(L.preview.x0, L.preview.y0), p1 = v2(L.preview.x1, L.preview.y1);
    // The surface an editor of this style has in the current base theme (in the light theme every
    // style keeps the light surfaces and only the controls change, as in the plugin windows).
    look::hookPanel(dl, p0, p1, P.surface800);
    // Real sizes; scaled down (uniformly) only if a card is ever narrower than the group.
    ui::DrawKnob(dl, v2((L.knob.x0 + L.knob.x1) * 0.5f, (L.knob.y0 + L.knob.y1) * 0.5f), (L.knob.x1 - L.knob.x0) * 0.5f, 0.62f, false, hov, false);
    ui::DrawFader(dl, v2(L.fader.x0, L.fader.y0), v2(L.fader.x1 - L.fader.x0, L.fader.y1 - L.fader.y0), 0.72f, 0.8f, false, false);
    float lv = 0.42f;  // a still level (gain 0.42, about -8 dB)
    if (scrollui::animations()) {
      const double t = motion::clock(ImGui::GetTime());
      lv = 0.42f + 0.16f * static_cast<float>(std::sin(t * 3.1) * std::sin(t * 1.3));
    }
    ui::DrawMeter(dl, v2(L.meter.x0, L.meter.y0), v2(L.meter.x1 - L.meter.x0, L.meter.y1 - L.meter.y0), lv, lv * 0.85f, 0.71f, 0.63f);
  }
  // Selection / hover ring around the preview, inside the card.
  if (selected || hov) {
    const float th = selected ? 2.0f : 1.0f;
    dl->AddRect(v2(L.ring.x0 + th * 0.5f, L.ring.y0 + th * 0.5f), v2(L.ring.x1 - th * 0.5f, L.ring.y1 - th * 0.5f), selected ? P.accent : P.lineStrong,
                theme::radius() + 2, 0, th);
  }
  // Name and line: fitted to the card with an ellipsis (the hint has the whole line).
  const float tw = L.title.x1 - L.title.x0;
  theme::textEllipsis(dl, a.fontBold, theme::kFontBody, v2(L.title.x0, L.title.y0), tw, selected ? P.text : P.textDim, tr(kTitles[i]));
  theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption + 1, v2(L.title.x0, L.title.y0 + 18), tw, P.textFaint, tr(kBlurbs[i]));
  dl->PopClipRect();
  ImGui::PopID();
  return clicked;
}

// The control style picker: one live card per style, applied at once
// (everywhere, open plugin windows too) with Keep / Revert.
void controlStylePicker(App& a) {
  Settings& st = a.settings;
  const ui::ControlStyle cur = theme::controlStyleFromSettings(st);
  const ui::ControlStyle order[] = {ui::ControlStyle::Slate, ui::ControlStyle::Graphite, ui::ControlStyle::Hairline,
                                    ui::ControlStyle::Lumen, ui::ControlStyle::Classic};
  const float avail = ImGui::GetContentRegionAvail().x, gap = theme::kS3;
  const int perRow = themelayout::cardsPerRow(avail, gap);  // 5, 3 (3 + 2), 2 (2 + 2 + 1) or 1
  const float w = themelayout::cardWidth(avail, gap);
  for (int n = 0; n < 5; ++n) {
    if (n % perRow) ImGui::SameLine(0, gap);
    else if (n) ImGui::Dummy(ImVec2(0, theme::kS1));
    if (styleCard(a, order[n], order[n] == cur, w, themelayout::kCardH) && order[n] != cur) {
      const dispconf::Snapshot before = dispconf::take(st, dispconf::themeKeys());
      theme::controlStyleToSettings(order[n], st);
      applyTheme(a);
      ui::confirmTheme(a, before, "Control style");
    }
  }
  ImGui::Dummy(ImVec2(0, theme::kS1));
  ImGui::PushTextWrapPos(0);
  ImGui::TextColored(theme::vec(pal().textFaint), "%s",
                     tr("Changes how knobs, faders, buttons, meters and displays are drawn everywhere. Sizes stay the same."));
  ImGui::PopTextWrapPos();
}

}  // namespace

// The Sounds group: interface sounds and the sound theme (J-133).
void themeSoundsGroup(App& a, float fieldW) {
  ui::BeginSection(nullptr);  // J-137: the group heading above names it (no second SOUNDS caption)
  uisound::drawThemeSettings(a, fieldW);
  ui::EndSection();
}

void themeSettingsPage(App& a, float fieldW) {
  Settings& st = a.settings;
  const auto& P = pal();
  groupHeading(a, i18n::N_("Appearance"), true);
  ui::BeginSection(nullptr);  // J-137: the group heading above names it (no second APPEARANCE caption)
  {
    label("Theme");
    // K-475 A3: Dark, Light, High contrast (a dark and a light variant, chosen on the row below), Follow system.
    const theme::Mode mode = theme::modeFromSettings(st);
    int m = mode == theme::Mode::Dark ? 0 : mode == theme::Mode::Light ? 1 : theme::isHigh(mode) ? 2 : 3;
    const char* modes[] = {tr("Dark"), tr(C_("theme", "Light")), tr("High contrast"), tr("Follow system")};
    const char* modeHints[] = {tr("The dark slate theme"), tr("The light slate theme"),
                               tr("Black or white faces, white or black text and outlined controls, for the strongest contrast (WCAG AAA text)"),
                               tr("Dark or light, as the system is set")};
    if (ui::Segmented("thememode", modes, 4, &m, 0, 0, modeHints)) {
      const dispconf::Snapshot before = dispconf::take(st, dispconf::themeKeys());
      const theme::Mode to = m == 0 ? theme::Mode::Dark
                             : m == 1 ? theme::Mode::Light
                             : m == 2 ? (theme::isDark() ? theme::Mode::HighDark : theme::Mode::HighLight)
                                      : theme::Mode::System;
      theme::modeToSettings(to, st);
      theme::applyFromSettings(st, true);
      ui::confirmTheme(a, before, "Theme");  // J-77
    }
    if (m == 3) {
      ImGui::SameLine(0, theme::kS2);
      ImGui::TextColored(theme::vec(P.textFaint), "%s", theme::isDark() ? tr("(the system is dark now)") : tr("(the system is light now)"));
    }
    if (theme::isHigh(theme::modeFromSettings(st))) {
      label("Variant");
      int v = theme::modeFromSettings(st) == theme::Mode::HighDark ? 0 : 1;
      const char* variants[] = {tr("Dark"), tr(C_("theme", "Light"))};
      const char* variantHints[] = {tr("High contrast on black faces"), tr("High contrast on white faces")};
      if (ui::Segmented("themevariant", variants, 2, &v, 0, 0, variantHints)) {
        const dispconf::Snapshot before = dispconf::take(st, dispconf::themeKeys());
        theme::modeToSettings(v == 0 ? theme::Mode::HighDark : theme::Mode::HighLight, st);
        theme::applyFromSettings(st, true);
        ui::confirmTheme(a, before, "Theme");
      }
    }
    // K-499 (#93 item 7): the corners of buttons, fields, panels and windows (the Tracker's stay square,
    // plugin editors keep their own).
    label("Corners");
    const double cs = st.getNumber("ui.cornerScale");
    int c = cs == 0.0 ? 0 : cs == 2.0 ? 2 : 1;
    const char* corners[] = {tr(C_("corner", "Square")), tr("Default"), tr("Round")};  // K-545i: plain "Square" is the wave shape
    if (ui::Segmented("corners", corners, 3, &c, 0)) st.set("ui.cornerScale", c);
    ui::Hint(tr("The corners of buttons, fields, panels and windows: square, as designed, or twice as round (the Tracker and plugin editors keep their own)"));
    if (layoutui::active() == layout::Preset::Tracker) {
      label("");
      ImGui::TextColored(theme::vec(P.textFaint), "%s", tr("The Tracker keeps its own classic look: the corners apply to Studio, Clips and Smooth."));
    }
  }
  ui::EndSection();

  theme::Tweaks t = theme::tweaksFromSettings(st);
  const theme::Palette base = theme::makePalette(theme::isDark(), theme::Tweaks{});
  bool changed = false;
  ui::BeginSection(tr("COLOURS"));
  if (theme::isHighContrast()) {  // K-475 A3: the high-contrast palettes keep their own colours
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(theme::vec(P.textFaint), "%s", tr("High contrast keeps its own colours: these adjust Dark and Light."));
    ImGui::PopTextWrapPos();
  }
  {
    label("Accent");
    // Theme default + a few accents that keep the studio look readable.
    const uint32_t presets[] = {theme::Tweaks::kKeep, 0x3D63DD, 0x4ECCFF, 0x7AE4A3, 0xA8E44A, 0xFFBC40, 0xFF53A9, 0xD963F1};
    for (int i = 0; i < 8; ++i) {
      if (i) ImGui::SameLine(0, theme::kS1);
      ImGui::PushID(i);
      const uint32_t col = presets[i] == theme::Tweaks::kKeep ? rgbOf(base.accent) : presets[i];
      ImVec2 q = ImGui::GetCursorScreenPos();
      if (ImGui::InvisibleButton("acc", ImVec2(22, 22))) {
        t.accent = presets[i];
        changed = true;
      }
      ui::Hint(i == 0 ? tr("The theme's own accent") : tr("Accent colour for selection, focus and value arcs"));
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(q, ImVec2(q.x + 22, q.y + 22), theme::rgb(col), 4);
      if (t.accent == presets[i]) dl->AddRect(ImVec2(q.x - 2, q.y - 2), ImVec2(q.x + 24, q.y + 24), P.text, 5.0f, ImDrawFlags_None, 2.0f);
      if (i == 0) ui::drawIconGlyph(dl, ui::Icon::Slash, ImVec2(q.x + 11, q.y + 11), 6.0f / 0.8f, 1.5f, theme::contrastText(theme::rgb(col)));
      ImGui::PopID();
    }
    ImGui::SameLine(0, theme::kS2);
    {
      const uint32_t shown = t.accent == theme::Tweaks::kKeep ? rgbOf(base.accent) : t.accent;
      float f[3] = {((shown >> 16) & 0xFF) / 255.f, ((shown >> 8) & 0xFF) / 255.f, (shown & 0xFF) / 255.f};
      if (ImGui::ColorEdit3("##accentc", f, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoAlpha)) {
        t.accent = (static_cast<uint32_t>(f[0] * 255 + 0.5f) << 16) | (static_cast<uint32_t>(f[1] * 255 + 0.5f) << 8) | static_cast<uint32_t>(f[2] * 255 + 0.5f);
        changed = true;
      }
      ui::Hint(tr("Any accent colour"));
    }
    changed |= roleColour("hot", "Lit glyphs", "Active tools, toggles, tab marks and LCD digits", &t.hot, rgbOf(base.hot));
    changed |= roleColour("led", "LEDs", "Mute, select and effect lamps, the low meter range", &t.led, rgbOf(base.led));
    changed |= roleColour("playhead", "Song position", "The playback line in the playlist and the editors", &t.playhead, rgbOf(base.playhead));
    // K-104: the step sequencer's two off colours (every other beat)
    changed |= roleColour("stepEven", "Steps", "Off steps of the channel rack, the first beat of each pair", &t.stepEven, rgbOf(base.stepOff));
    changed |= roleColour("stepOdd", "Steps between", "Off steps of the channel rack, the second beat of each pair", &t.stepOdd, rgbOf(base.stepOffAlt));
  }
  ui::EndSection();

  ui::BeginSection(tr("ADJUST"));
  {
    // J-77: contrast / brightness preview live while dragging; on release they ask Keep / Revert
    // (back to the values before the drag).
    static dispconf::Snapshot dragFrom;
    auto dragConfirm = [&](const char* what) {
      if (ImGui::IsItemActivated()) dragFrom = dispconf::take(st, dispconf::themeKeys());
      if (ImGui::IsItemDeactivatedAfterEdit()) {
        if (changed) theme::tweaksToSettings(t, st), applyTheme(a), changed = false;
        ui::confirmTheme(a, dragFrom, what);
      }
    };
    label("Contrast");
    float c = t.contrast * 100.0f;
    ImGui::SetNextItemWidth(fieldW - 56);
    if (ImGui::SliderFloat("##contrast", &c, -100.0f, 100.0f, " ")) t.contrast = c / 100.0f, changed = true;
    if (a11ytree::collecting()) {  // K-475: the value as shown beside it (the slider draws none)
      char shown[32];
      std::snprintf(shown, sizeof shown, "%+.0f%%", static_cast<double>(c));
      a11ytree::node(a11y::Role::Slider, tr("Contrast"), shown);
    }
    dragConfirm("Contrast");
    ui::Hint(tr("Text and lines against the panels"));
    ImGui::SameLine(0, theme::kS2);
    ImGui::Text("%+.0f%%", static_cast<double>(c));
    label("Brightness");
    float b = t.brightness * 100.0f;
    ImGui::SetNextItemWidth(fieldW - 56);
    if (ImGui::SliderFloat("##brightness", &b, -100.0f, 100.0f, " ")) t.brightness = b / 100.0f, changed = true;
    if (a11ytree::collecting()) {  // K-475: the value as shown beside it (the slider draws none)
      char shown[32];
      std::snprintf(shown, sizeof shown, "%+.0f%%", static_cast<double>(b));
      a11ytree::node(a11y::Role::Slider, tr("Brightness"), shown);
    }
    dragConfirm("Brightness");
    ui::Hint(tr("Panels, fields and grids lighter or darker, down to pitch black"));
    ImGui::SameLine(0, theme::kS2);
    ImGui::Text("%+.0f%%", static_cast<double>(b));
    // K-104: the panels' tint
    label("Hue");
    float hu = t.hue * 180.0f;
    ImGui::SetNextItemWidth(fieldW - 56);
    if (ImGui::SliderFloat("##hue", &hu, -180.0f, 180.0f, " ")) t.hue = hu / 180.0f, changed = true;
    if (a11ytree::collecting()) {  // K-475: the value as shown beside it (the slider draws none)
      char shown[32];
      std::snprintf(shown, sizeof shown, "%+.0f", static_cast<double>(hu));
      a11ytree::node(a11y::Role::Slider, tr("Hue"), shown);
    }
    dragConfirm("Hue");
    ui::Hint(tr("Turns the colour of the panels, fields and grids round the colour wheel"));
    ImGui::SameLine(0, theme::kS2);
    ImGui::Text("%+.0f", static_cast<double>(hu));
    label("Saturation");
    float sa = t.saturation * 100.0f;
    ImGui::SetNextItemWidth(fieldW - 56);
    if (ImGui::SliderFloat("##saturation", &sa, -100.0f, 100.0f, " ")) t.saturation = sa / 100.0f, changed = true;
    if (a11ytree::collecting()) {  // K-475: the value as shown beside it (the slider draws none)
      char shown[32];
      std::snprintf(shown, sizeof shown, "%+.0f%%", static_cast<double>(sa));
      a11ytree::node(a11y::Role::Slider, tr("Saturation"), shown);
    }
    dragConfirm("Saturation");
    ui::Hint(tr("More colour in the panels, or none (grey)"));
    ImGui::SameLine(0, theme::kS2);
    ImGui::Text("%+.0f%%", static_cast<double>(sa));
    label("Text");
    bool white = t.whiteText;
    if (ImGui::Checkbox(tr("White text and glyphs"), &white)) {
      const dispconf::Snapshot before = dispconf::take(st, dispconf::themeKeys());
      t.whiteText = white;
      theme::tweaksToSettings(t, st);
      applyTheme(a);
      ui::confirmTheme(a, before, "White text");
    }
    ui::Hint(tr("Text, folders and idle icons in pure white on dark panels (light panels keep dark text)"));
  }
  ui::EndSection();

  if (changed) {
    theme::tweaksToSettings(t, st);
    applyTheme(a);
  }

  ui::BeginSection(tr(C_("look at", "PREVIEW")));
  themePreview();
  ui::EndSection();

  // Colours only: the dark / light choice, the control style and the sound theme stay.
  if (ui::TextButton(tr("Reset colours"), false, 0,
                     tr("Theme colours, contrast and brightness back to the defaults (dark / light, control style and sounds stay)"))) {
    const dispconf::Snapshot before = dispconf::take(st, dispconf::themeKeys());
    theme::resetThemeSettings(st);
    applyTheme(a);
    ui::confirmTheme(a, before, "Theme reset");  // J-77: colours and adjustments can come back
  }
  ImGui::SameLine(0, theme::kS2);
  // K-104: a theme file of the reference DAW onto these settings (mode, adjustments, role colours)
  if (ui::TextButton(tr("Import theme file..."), false, 0,
                     tr("Read a theme file (.flstheme): its lightness, contrast, tint and colours become these settings"))) {
    menus::fileDialog(a, "Import theme file", false, {".flstheme"}, "", [&a](const std::string& path) {
      Settings& cfg = a.settings;
      const dispconf::Snapshot before = dispconf::take(cfg, dispconf::themeKeys());
      std::string err;
      themeimport::File f;
      if (!themeimport::importFile(path, cfg, &err, &f)) {
        a.notify(err, true);
        return;
      }
      theme::applyFromSettings(cfg, true);
      ui::confirmTheme(a, before, "Imported theme");
      if (!f.skipped.empty()) {
        char msg[160];
        std::snprintf(msg, sizeof msg, i18n::tr("Theme imported; %d of its settings have no place here yet (meters, grid backgrounds, pictures)"),
                      static_cast<int>(f.skipped.size()));
        a.notify(msg);
      }
    });
  }

  groupHeading(a, i18n::N_("Controls"));
  controlStylePicker(a);

  groupHeading(a, i18n::N_("Sounds"));
  themeSoundsGroup(a, fieldW);
}

}  // namespace gl
