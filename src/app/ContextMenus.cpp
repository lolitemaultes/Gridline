// Gridline — context menus (channel, pattern, playlist track/clip, piano roll,
// mixer track/slot, knob, plugin window) and the editing helpers they share
// with the main menu. Window files open these popups and call the bodies here.
#include "SpeechUi.h"
#include "FreezeUi.h"
#include "ClipRenderUi.h"
#include "RenderSheetUi.h"
#include "SampleToMidiUi.h"
#include "SilenceUi.h"
#include "EditorZoomUi.h"
#include "../packs/modulation/modulation_ui.h"
#include "../core/ClipLoop.h"
#include "../core/Secrets.h"
#include "../core/ClipSources.h"
#include "../core/I18n.h"
#include "J59Ui.h"
#include "Keys.h"
#include "J31Ui.h"
#include "HostedUi.h"
#include "../host/HostedPlugins.h"
#include "../host/PresetFormats.h"
#include "../packs/plasma/plasma.h"
#include "../core/flp/FlpPresets.h"
#include "ContextMenus.h"
#include "CollabUi.h"
#include "CollabChatUi.h"
#include "LaneUi.h"
#include "SnapMenu.h"
#include "CacheUi.h"
#include "../core/ProjectArchive.h"
#include "PluginFavsUi.h"
#include "ExportUi.h"
#include "LogicNewTracks.h"
#include "LogicPlugins.h"
#include "UrlImportUi.h"
#include "../core/UrlImport.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/Json.h"
#include "../core/MenuOpsExtra.h"
#include "../core/Project.h"
#include "../core/XmCompat.h"
#include "../core/TrackModes.h"
#include "../core/Timeline.h"
#include "../core/Presets.h"
#include "../core/MixerOps.h"
#include "MixerHideUi.h"

#include "../core/TrackOrder.h"
#include "../core/StepNotes.h"
#include "../engine/PlaylistTools.h"
#include "../engine/KerfMarks.h"
#include "../core/MenuParity.h"
#include "TrackIcons.h"
#include "../core/TrackIconSet.h"
#include "ChannelRoute.h"
#include "App.h"
#include "ArticulationUi.h"
#include "../core/Articulations.h"
#include "FocusGuard.h"
#include "StageView.h"
#include "EditTools.h"
#include "ScriptUi.h"
#include "../core/NoteTools.h"
#include "AudioRecordUi.h"
#include "AutomationEditor.h"
#include "MidiUi.h"
#include "MenuParityUi.h"
#include "PluginUI.h"
#include "Theme.h"
#include "Widgets.h"
#include "Windows.h"
#include "TrackModeUi.h"
#include "LayoutPresets.h"
#include "TrackerLook.h"
#include "ChopUi.h"
#include "../packs/PacksUi.h"
#include "PatternAutoUi.h"
#include "TrackPlusUi.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "CommandPaletteUi.h"
#include "LiveLook.h"
#include "LayoutStyleUi.h"
#include "../core/Platform.h"
#include "../core/MeterEdit.h"
#include "MeterUi.h"
#include "HarmonyUi.h"
#include "NoteRefs.h"
#include "imgui_hooks/ImGuiItemHook.h"

namespace gl {

namespace fs = std::filesystem;
using theme::pal;

namespace menus {

// ------------------------------------------------------------------ helpers ----

bool colorGrid(uint32_t* out) {
  int n = 0;
  const uint32_t* cols = ui::contentPalette(&n);
  bool picked = false;
  for (int i = 0; i < n; ++i) {
    if (i % 8) ImGui::SameLine(0, 4);
    ImGui::PushID(i);
    ImVec2 q = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("c", ImVec2(20, 20))) {
      *out = cols[i];
      picked = true;
    }
    bool hov = ImGui::IsItemHovered();
    ImGui::GetWindowDrawList()->AddRectFilled(q, ImVec2(q.x + 20, q.y + 20), theme::rgb(cols[i]), 4);
    if (hov) ImGui::GetWindowDrawList()->AddRect(q, ImVec2(q.x + 20, q.y + 20), pal().paper, 4, 0, 1.5f);
    ImGui::PopID();
  }
  if (picked) ImGui::CloseCurrentPopup();
  return picked;
}

uint32_t randomColor() {
  static std::mt19937 rng(std::random_device{}());
  int n = 0;
  const uint32_t* cols = ui::contentPalette(&n);
  // Saturated part of the palette (first 11 entries) reads best as a content colour.
  return cols[std::uniform_int_distribution<int>(0, std::min(n, 11) - 1)(rng)];
}

void renameField(const std::string& current, const std::function<void(const std::string&)>& ok) {
  static char buf[128];
  if (ImGui::IsWindowAppearing()) {
    std::snprintf(buf, sizeof buf, "%s", current.c_str());
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::SetNextItemWidth(200);
  if (ImGui::InputText("##rename", buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
    ok(buf);
    ImGui::CloseCurrentPopup();
  }
  ImGui::TextDisabled("%s", i18n::tr("Enter to apply"));
}

namespace {
struct PromptState {
  bool requested = false;
  std::string title;
  char buf[160] = {};
  std::function<void(const std::string&)> ok;
};
PromptState prompt;
}  // namespace

void openPrompt(const std::string& title, const std::string& initial, std::function<void(const std::string&)> ok) {
  prompt.requested = true;
  prompt.title = title;
  std::snprintf(prompt.buf, sizeof prompt.buf, "%s", initial.c_str());
  prompt.ok = std::move(ok);
}

void drawPrompt() {
  // R03-03: a prompt asked for with Shift+Return opens once Return is up (opened while it was
  // down, the field took that Return and closed at once with the old name).
  if (prompt.requested && !ImGui::IsKeyDown(ImGuiKey_Enter) && !ImGui::IsKeyDown(ImGuiKey_KeypadEnter)) {
    ImGui::OpenPopup("##menuprompt");
    prompt.requested = false;
  }
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.35f), ImGuiCond_Appearing,
                          ImVec2(0.5f, 0.5f));
  // J-54: dialog padding and a right-aligned footer like the other dialogs (Cancel, then the lit OK).
  // K-106 cp22: in the Tracker the prompt is the classic centred box (as its unsaved and confirm
  // dialogs): square, a raised bevel frame round a sunken well, the title at the interface size, a
  // square field and bevel buttons. Same popup, keys and callback; the other layouts are unchanged.
  const bool classic = layoutui::active() == layout::Preset::Tracker;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS4, theme::kS4));
  if (classic) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  }
  const bool open = ImGui::BeginPopupModal("##menuprompt", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
  ImGui::PopStyleVar(classic ? 3 : 1);
  if (open) {
    constexpr float kFieldW = 320.0f, kButtonW = 88.0f;
    if (classic) {
      const ImVec2 w0 = ImGui::GetWindowPos(), w1(w0.x + ImGui::GetWindowWidth(), w0.y + ImGui::GetWindowHeight());
      ImDrawList* wdl = ImGui::GetWindowDrawList();
      trackerview::bevelBox(wdl, w0, w1, false);
      trackerview::bevelBox(wdl, ImVec2(w0.x + 3, w0.y + 3), ImVec2(w1.x - 3, w1.y - 3), true);
      ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
    }
    ImGui::PushFont(app().fontBold, classic ? ImGui::GetFontSize() : 0.0f);
    ImGui::TextUnformatted(theme::fitText(i18n::tr(prompt.title.c_str()), kFieldW));
    ImGui::PopFont();
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    if (classic) {  // the field sunken into the well (the classic edit box; drawn first, the field fills its inside)
      const ImVec2 f0 = ImGui::GetCursorScreenPos();
      trackerview::bevelBox(ImGui::GetWindowDrawList(), ImVec2(f0.x - 1, f0.y - 1), ImVec2(f0.x + kFieldW + 1, f0.y + ImGui::GetFrameHeight() + 1), true);
    }
    ImGui::SetNextItemWidth(kFieldW);
    bool enter = ImGui::InputText("##p", prompt.buf, sizeof prompt.buf, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    if (classic) {
      ImGui::PopStyleVar();  // (no focus glow)
    } else {
      ui::FocusRing();
    }
    ImGui::Dummy(ImVec2(0, theme::kS1));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + kFieldW - ui::ButtonRowWidth(2, kButtonW));
    // A button: the shared text or primary one, or in the Tracker a bevel button.
    auto button = [&](const char* label, bool primary) {
      if (!classic) return primary ? ui::PrimaryButton(label, kButtonW) : ui::TextButton(label, false, kButtonW);
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float h = std::round(ImGui::GetFontSize() + 10);
      ImGui::PushID(label);
      const bool r = trackerview::bevelButton(app(), "##tpb", label, p, ImVec2(p.x + kButtonW, p.y + h), false, nullptr);
      ImGui::PopID();
      ImGui::SetCursorScreenPos(p);
      ImGui::Dummy(ImVec2(kButtonW, h));
      return r;
    };
    const bool cancel = button(i18n::N_("Cancel"), false) || ::gl::keys::escapePressed();
    ImGui::SameLine(0, theme::kS2);
    if (button(i18n::N_("OK"), true) || enter) {
      if (prompt.ok) prompt.ok(prompt.buf);
      prompt.ok = nullptr;
      ImGui::CloseCurrentPopup();
    } else if (cancel) {
      prompt.ok = nullptr;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

void fileDialog(App& a, const char* title, bool save, std::vector<std::string> exts, const std::string& name,
                std::function<void(const std::string&)> ok) {
  a.fileDialog = {};
  a.fileDialog.open = true;
  a.fileDialog.save = save;
  a.fileDialog.title = title;
  const char* h = gl::platform::homeEnv();
  a.fileDialog.dir = a.projectPath.empty() ? (h ? h : ".") : fs::path(a.projectPath).parent_path().string();
  a.fileDialog.exts = std::move(exts);
  a.fileDialog.name = name;
  a.fileDialog.onOk = std::move(ok);
}

namespace {
// K-16: favourites at the top, the built-in categories, the installed plugins; every row has its star.
void pluginItems(PluginKind kind, const std::function<void(const std::string&)>& pick, const std::string& current) {
  favui::pluginMenu(kind, pick, current);
}
}  // namespace

void instrumentItems(const std::function<void(const std::string&)>& pick, const std::string& current) {
  const cmdpalette::SkipRows plugins;  // K-93: the palette lists plugins as plugins
  pluginItems(PluginKind::Generator, pick, current);
}
void effectItems(const std::function<void(const std::string&)>& pick, const std::string& current) {
  const cmdpalette::SkipRows plugins;
  pluginItems(PluginKind::Effect, pick, current);
}

// --------------------------------------------------------------- piano roll ----

bool pianoHasTarget(const App& a) {
  return a.doc.song().pattern(a.curPattern) && a.doc.song().channel(a.selChannel);
}

namespace {
std::vector<Note> pianoNotes(const App& a) {  // K-22: the channel's rack steps as step notes too
  const Pattern* p = a.doc.song().pattern(a.curPattern);
  return p ? stepnotes::view(a.doc.song(), *p, a.selChannel) : std::vector<Note>{};
}
ops::NoteSel pianoSel(const App& a, size_t n) {
  ops::NoteSel sel(n, false);
  if (a.piano.selPattern == a.curPattern && a.piano.selChannel == a.selChannel)
    for (size_t i : a.piano.selected)
      if (i < n) sel[i] = true;
  return sel;
}
// The piano roll's snap size in the pattern (its own steps; Line and Cell: a step); a tuplet grid
// stays exact (GitHub #58).
SnapGrid pianoGrid(const App& a) {
  const Song& s = a.doc.song();
  const SnapGrid g = snapSize(MeterMap::forPattern(s, s.pattern(a.curPattern)), a.piano.snap);
  return g > 1 ? g : SnapGrid(1);
}
Tick stepTicks(const App& a) { return std::max<Tick>(1, a.doc.song().ppq / 4); }
// K-193: the piano roll's pattern beat and bar (the pattern's own meter; else the song's at the start).
Tick pianoBeat(const App& a) {
  const Song& s = a.doc.song();
  const Pattern* p = s.pattern(a.curPattern);
  return std::max<Tick>(1, p ? s.patternBeatTicks(*p) : s.beatTicks());
}
}  // namespace

size_t pianoSelectionCount(const App& a) {
  return a.piano.selPattern == a.curPattern && a.piano.selChannel == a.selChannel ? a.piano.selected.size() : 0;
}

bool pianoEdit(App& a, const char* label, const std::function<void(std::vector<Note>&, ops::NoteSel&)>& fn) {
  if (!pianoHasTarget(a)) return false;
  auto notes = pianoNotes(a);
  auto sel = pianoSel(a, notes.size());
  auto before = notes;
  fn(notes, sel);
  ops::sortNotes(notes, sel);
  if (notes != before) stepnotes::write(a.doc, a.curPattern, a.selChannel, notes, label);
  a.piano.selPattern = a.curPattern;
  a.piano.selChannel = a.selChannel;
  a.piano.selected.clear();
  for (size_t i = 0; i < sel.size(); ++i)
    if (sel[i]) a.piano.selected.insert(i);
  return true;
}

void pianoToolItems(App& a) {
  bool ok = pianoHasTarget(a);
  const SnapGrid grid = pianoGrid(a);
  const Tick step = stepTicks(a);
  if (ImGui::MenuItem(i18n::tr("Quick quantize"), keys::label("piano.quickQuantize"), false, ok))
    pianoEdit(a, "quantize notes", [&](auto& n, auto& s) { ops::quantize(n, s, grid, false); });
  if (ImGui::MenuItem(i18n::tr("Quantize starts and ends"), nullptr, false, ok))
    pianoEdit(a, "quantize notes", [&](auto& n, auto& s) { ops::quantize(n, s, grid, true); });
  if (ImGui::MenuItem(i18n::tr("Quantize..."), keys::label("piano.quantize"), false, ok)) openNoteTool(a, NoteTool::Quantize);
  if (ImGui::MenuItem(i18n::tr("Quick legato"), keys::label("piano.legato"), false, ok)) pianoEdit(a, "legato", [](auto& n, auto& s) { ops::legato(n, s); });
  if (ImGui::MenuItem(i18n::tr("Articulate..."), keys::label("piano.articulate"), false, ok)) openNoteTool(a, NoteTool::Articulate);
  if (ImGui::MenuItem(i18n::tr("Chop..."), keys::label("piano.chop"), false, ok)) openNoteTool(a, NoteTool::Chop);
  if (ImGui::BeginMenu(i18n::tr("Quick chop"), ok)) {
    if (ImGui::MenuItem(i18n::tr("Into steps"), keys::label("piano.chopSteps"))) pianoEdit(a, "chop notes", [&](auto& n, auto& s) { ops::chop(n, s, step); });
    if (ImGui::MenuItem(i18n::tr("Into half steps"))) pianoEdit(a, "chop notes", [&](auto& n, auto& s) { ops::chop(n, s, std::max<Tick>(1, step / 2)); });
    if (ImGui::MenuItem(i18n::tr("Into beats"))) pianoEdit(a, "chop notes", [&](auto& n, auto& s) { ops::chop(n, s, pianoBeat(a)); });
    if (ImGui::MenuItem(i18n::tr("Into snap grid"))) pianoEdit(a, "chop notes", [&](auto& n, auto& s) { ops::chop(n, s, grid); });
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Glue"), keys::label("piano.glue"), false, ok)) pianoEdit(a, "glue notes", [](auto& n, auto& s) { ops::glue(n, s); });
  if (ImGui::MenuItem(i18n::tr("Discard lengths"), nullptr, false, ok))
    pianoEdit(a, "discard note lengths", [&](auto& n, auto& s) { ops::discardLengths(n, s, step); });
  // GitHub #74: every selected note (none selected: every note) resized at once, one undo step.
  // (Dragging the end of one selected note resizes them all by the same amount too.)
  if (ImGui::BeginMenu(i18n::tr("Note lengths"), ok)) {
    auto lengths = [&](const char* label, tools::LengthOpts o) { pianoEdit(a, label, [&](auto& n, auto& s) { tools::setLengths(n, s, o); }); };
    tools::LengthOpts o;
    if (ImGui::MenuItem(i18n::tr("Twice as long"))) o.mode = tools::LengthOpts::Scale, o.factor = 2.0, lengths("resize notes", o);
    if (ImGui::MenuItem(i18n::tr("Half as long"))) o.mode = tools::LengthOpts::Scale, o.factor = 0.5, lengths("resize notes", o);
    if (ImGui::MenuItem(i18n::tr("Longer by the snap grid"))) o.mode = tools::LengthOpts::Add, o.delta = static_cast<Tick>(grid), lengths("resize notes", o);
    if (ImGui::MenuItem(i18n::tr("Shorter by the snap grid")))
      o.mode = tools::LengthOpts::Add, o.delta = -static_cast<Tick>(grid), lengths("resize notes", o);
    if (ImGui::MenuItem(i18n::tr("All as long as the snap grid"))) o.mode = tools::LengthOpts::Set, o.length = static_cast<Tick>(grid), lengths("resize notes", o);
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Note lengths..."))) openNoteTool(a, NoteTool::Lengths);
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Strum..."), keys::label("piano.strum"), false, ok)) openNoteTool(a, NoteTool::Strum);
  if (ImGui::MenuItem(i18n::tr("Arpeggiate..."), keys::label("piano.arpeggiate"), false, ok)) openNoteTool(a, NoteTool::Arpeggiate);
  if (ImGui::MenuItem(i18n::tr("Grace notes..."), keys::label("piano.flam"), false, ok)) openNoteTool(a, NoteTool::Flam);
  if (ImGui::BeginMenu(i18n::tr("Quick strum"), ok)) {
    for (int div : {1, 2, 4}) {
      std::string l = div == 1 ? "Wide (1/4 step)" : div == 2 ? "Medium (1/8 step)" : "Tight (1/16 step)";
      if (ImGui::MenuItem(l.c_str())) pianoEdit(a, "strum", [&](auto& n, auto& s) { ops::strum(n, s, std::max<Tick>(1, step / (4 * div))); });
    }
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Quick arpeggio"), ok)) {
    if (ImGui::MenuItem(i18n::tr("Steps"))) pianoEdit(a, "arpeggiate", [&](auto& n, auto& s) { ops::arpeggiate(n, s, step); });
    if (ImGui::MenuItem(i18n::tr("Half steps"))) pianoEdit(a, "arpeggiate", [&](auto& n, auto& s) { ops::arpeggiate(n, s, std::max<Tick>(1, step / 2)); });
    if (ImGui::MenuItem(i18n::tr("Beats"))) pianoEdit(a, "arpeggiate", [&](auto& n, auto& s) { ops::arpeggiate(n, s, pianoBeat(a)); });
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Flip"), ok)) {
    if (ImGui::MenuItem(i18n::tr("Upside down (pitch)"))) pianoEdit(a, "flip notes", [](auto& n, auto& s) { ops::flipVertical(n, s); });
    if (ImGui::MenuItem(i18n::tr("Backwards (time)"))) pianoEdit(a, "flip notes", [](auto& n, auto& s) { ops::flipHorizontal(n, s); });
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Randomize..."), keys::label("piano.randomize"), false, ok)) openNoteTool(a, NoteTool::Randomize);
  if (ImGui::MenuItem(i18n::tr("Riff generator..."), nullptr, false, ok)) openNoteTool(a, NoteTool::Riff);
  if (ImGui::MenuItem(i18n::tr("Humanize"), keys::label("piano.humanize"), false, ok)) {
    uint32_t seed = static_cast<uint32_t>(a.now * 1000.0) + 7;
    pianoEdit(a, "humanize", [&](auto& n, auto& s) { ops::humanize(n, s, 12, std::max<Tick>(1, step / 8), seed); });
  }
  if (ImGui::MenuItem(i18n::tr("Note LFO..."), keys::label("piano.lfo"), false, ok)) openNoteTool(a, NoteTool::Lfo);
  if (ImGui::MenuItem(i18n::tr("Scale levels..."), keys::label("piano.scaleLevels"), false, ok)) openNoteTool(a, NoteTool::ScaleLevels);
  if (ImGui::MenuItem(i18n::tr("Limit key range..."), keys::label("piano.limit"), false, ok)) openNoteTool(a, NoteTool::Limit);
  if (ImGui::MenuItem(i18n::tr("Snap to the scale"), nullptr, false, ok && a.piano.scale > 0)) {
    const int root = a.piano.scaleRoot, sc = a.piano.scale;
    pianoEdit(a, "snap notes to scale", [&](auto& n, auto& s) { tools::snapToScale(n, s, root, sc); });
  }
  if (ImGui::BeginMenu(i18n::tr("Scale velocity"), ok)) {
    for (int pct : {50, 75, 90, 110, 125, 150}) {
      std::string l = std::to_string(pct) + "%";
      if (ImGui::MenuItem(l.c_str())) pianoEdit(a, "scale velocity", [&](auto& n, auto& s) { ops::scaleVelocity(n, s, pct / 100.0); });
    }
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Note properties..."), keys::label("piano.properties"), false, ok)) openNoteTool(a, NoteTool::Properties);
  if (ImGui::BeginMenu(i18n::tr("Mute"), ok)) {
    if (ImGui::MenuItem(i18n::tr("Mute"))) pianoEdit(a, "mute notes", [](auto& n, auto& s) { tools::setNotesMuted(n, s, 1); });
    if (ImGui::MenuItem(i18n::tr("Unmute"))) pianoEdit(a, "unmute notes", [](auto& n, auto& s) { tools::setNotesMuted(n, s, 0); });
    if (ImGui::MenuItem(i18n::tr("Toggle"))) pianoEdit(a, "toggle note mute", [](auto& n, auto& s) { tools::setNotesMuted(n, s, 2); });
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Slide and portamento"), ok)) {
    if (ImGui::MenuItem(i18n::tr("Make slide notes"))) pianoEdit(a, "slide notes", [](auto& n, auto& s) { tools::setNotesSlide(n, s, 1); });
    if (ImGui::MenuItem(i18n::tr("Make normal notes"))) pianoEdit(a, "slide notes off", [](auto& n, auto& s) { tools::setNotesSlide(n, s, 0); });
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Portamento on"))) pianoEdit(a, "portamento on", [](auto& n, auto& s) { tools::setNotesPorta(n, s, 1); });
    if (ImGui::MenuItem(i18n::tr("Portamento off"))) pianoEdit(a, "portamento off", [](auto& n, auto& s) { tools::setNotesPorta(n, s, 0); });
    ImGui::Separator();
    // GitHub #87: slide notes also glide velocity (fade in, fade out, swell). A song setting, one undo step.
    const bool sv = a.doc.song().slidesVelocity;
    if (ImGui::MenuItem(i18n::tr("Slides glide velocity"), nullptr, sv))
      a.doc.editSong(sv ? "slides keep velocity" : "slides glide velocity", [sv](Song& x) { x.slidesVelocity = !sv; });
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Slide notes fade the notes they slide from their velocity to the slide's own (a 0% note fades in)"));
    ImGui::EndMenu();
  }
  artui::noteMenu(a, ok);
  if (ImGui::BeginMenu(i18n::tr("Colour group"), ok)) {
    for (int k = 0; k < kNoteColors; ++k) {
      std::string l = "Group " + std::to_string(k + 1) + (k == 0 ? " (channel colour)" : "");
      if (ImGui::MenuItem(l.c_str())) pianoEdit(a, "colour notes", [k](auto& n, auto& s) { tools::setNotesColor(n, s, k); });
    }
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Transpose up"), "Up", false, ok)) pianoEdit(a, "transpose notes", [](auto& n, auto& s) { ops::transpose(n, s, 1); });
  if (ImGui::MenuItem(i18n::tr("Transpose down"), "Down", false, ok)) pianoEdit(a, "transpose notes", [](auto& n, auto& s) { ops::transpose(n, s, -1); });
  if (ImGui::MenuItem(i18n::tr("Octave up"), keys::label("piano.octaveUp"), false, ok)) pianoEdit(a, "transpose notes", [](auto& n, auto& s) { ops::transpose(n, s, 12); });
  if (ImGui::MenuItem(i18n::tr("Octave down"), keys::label("piano.octaveDown"), false, ok)) pianoEdit(a, "transpose notes", [](auto& n, auto& s) { ops::transpose(n, s, -12); });
  if (ImGui::MenuItem(i18n::tr("Nudge left"), "Left", false, ok)) pianoEdit(a, "move notes", [&](auto& n, auto& s) { ops::nudge(n, s, -grid); });
  if (ImGui::MenuItem(i18n::tr("Nudge right"), "Right", false, ok)) pianoEdit(a, "move notes", [&](auto& n, auto& s) { ops::nudge(n, s, grid); });
}

void pianoSelectItems(App& a) {
  bool ok = pianoHasTarget(a);
  if (ImGui::MenuItem(i18n::tr("Select all"), keys::shownText("Ctrl+A"), false, ok)) pianoEdit(a, "", [](auto& n, auto& s) { ops::selectAll(n, s); });
  if (ImGui::MenuItem(i18n::tr("Deselect"), keys::shownText("Ctrl+D"), false, ok)) pianoEdit(a, "", [](auto&, auto& s) { ops::selectNone(s); });
  if (ImGui::MenuItem(i18n::tr("Invert selection"), keys::label("piano.invertSelection"), false, ok)) pianoEdit(a, "", [](auto&, auto& s) { ops::invertSelection(s); });
  if (ImGui::MenuItem(i18n::tr("Every other note"), nullptr, false, ok)) pianoEdit(a, "", [](auto& n, auto& s) { ops::selectOdd(n, s); });
  if (ImGui::MenuItem(i18n::tr("Same pitches as selection"), nullptr, false, ok && pianoSelectionCount(a)))
    pianoEdit(a, "", [](auto& n, auto& s) { ops::selectSamePitch(n, s); });
  if (ImGui::MenuItem(i18n::tr("Overlapping notes"), nullptr, false, ok)) pianoEdit(a, "", [](auto& n, auto& s) { ops::selectOverlapping(n, s); });
  if (ImGui::MenuItem(i18n::tr("Random notes"), keys::label("piano.selectRandom"), false, ok)) {
    uint32_t seed = static_cast<uint32_t>(a.now * 1000.0) + 3;
    pianoEdit(a, "", [&](auto& n, auto& s) { ops::selectRandom(n, s, seed); });
  }
  if (ImGui::MenuItem(i18n::tr("Muted notes"), nullptr, false, ok)) pianoEdit(a, "", [](auto& n, auto& s) { tools::selectMuted(n, s); });
  if (ImGui::BeginMenu(i18n::tr("Colour group"), ok)) {
    for (int k = 0; k < kNoteColors; ++k) {
      std::string l = "Group " + std::to_string(k + 1);
      if (ImGui::MenuItem(l.c_str())) pianoEdit(a, "", [k](auto& n, auto& s) { tools::selectColor(n, s, k); });
    }
    ImGui::EndMenu();
  }
  const bool sc = a.piano.scale > 0;
  if (ImGui::MenuItem(i18n::tr("Notes in the scale"), nullptr, false, ok && sc))
    pianoEdit(a, "", [&a](auto& n, auto& s) { tools::selectInScale(n, s, a.piano.scaleRoot, a.piano.scale, true); });
  if (ImGui::MenuItem(i18n::tr("Notes outside the scale"), nullptr, false, ok && sc))
    pianoEdit(a, "", [&a](auto& n, auto& s) { tools::selectInScale(n, s, a.piano.scaleRoot, a.piano.scale, false); });
}

void progressionItems(App& a, bool riff) {
  bool ok = pianoHasTarget(a);
  static int root = 60;
  static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  if (ImGui::BeginMenu(i18n::tr("Key"))) {
    for (int k = 0; k < 12; ++k)
      if (ImGui::MenuItem(names[k], nullptr, root % 12 == k)) root = 60 + k - (k > 6 ? 12 : 0);
    ImGui::EndMenu();
  }
  ImGui::Separator();
  for (const auto& p : ops::progressions()) {
    if (!ImGui::MenuItem(p.name, nullptr, false, ok)) continue;
    const Song& s = a.doc.song();
    const Pattern* pat = s.pattern(a.curPattern);
    int bars = std::max(4, pat->bars);
    const Tick barT = s.patternBarTicks(*pat);  // K-193: the pattern's own bar
    auto add = riff ? ops::progressionRiff(p, root, barT, stepTicks(a) * 2, bars)
                    : ops::progressionNotes(p, root, barT, bars);
    a.doc.beginGroup(riff ? "insert riff" : "insert chord progression");
    if (pat->bars < bars) a.doc.setPatternLength(pat->id, bars, pat->stepsPerBar);
    pianoEdit(a, riff ? "insert riff" : "insert chord progression", [&](auto& n, auto& sel) {
      sel.assign(n.size(), false);
      for (const auto& x : add) n.push_back(x), sel.push_back(true);
    });
    a.doc.endGroup();
    a.showPiano = true;
    a.notify(std::string(riff ? "Riff" : "Chords") + " added to " + s.channel(a.selChannel)->name);
  }
}

// ------------------------------------------------------------- edit routing ----

namespace {
struct RackClip {
  std::vector<uint8_t> steps;
  std::vector<Note> notes;
  bool valid = false;
};
RackClip rackClip;
std::vector<EffectSlot> fxChainClip;
// K-47: the rack's clip holds steps and notes only. An effect chain holds its plugins' states, and
// those can name files in the unpacked copy of a zipped project: as long as the clip refers to such a
// copy it keeps it, so closing that project does not take the sound away from a later paste.
std::vector<archive::CopyHold> fxChainHolds;

// K-112D D7 (R13-01): a whole effect chain replaced (cleared, pasted, loaded) as one step; a Smart
// Control mapped to a plugin that is gone or replaced in its slot is dropped, never retargeted.
void replaceChain(App& a, ObjectId id, const char* label, const std::function<void(MixerTrack&)>& fn) {
  const MixerTrack* cur = a.doc.song().mixerTrack(id);
  if (!cur) return;
  MixerTrack after = *cur;
  fn(after);
  a.doc.beginGroup(label);
  for (int k = 0; k < kEffectSlots && k < static_cast<int>(after.slots.size()); ++k) {
    if (cur->slots[static_cast<size_t>(k)].plugin.type != after.slots[static_cast<size_t>(k)].plugin.type) {
      a.doc.dropSmartControls(id, k, label);
    }
  }
  a.doc.editMixerTrack(id, label, fn);
  a.doc.endGroup();
}

std::vector<archive::CopyHold> holdsForChain(const std::vector<EffectSlot>& slots) {
  Song refs;
  MixerTrack t;
  t.slots = slots;
  refs.mixer.push_back(std::move(t));
  return archive::holdCopiesOf(refs);
}

std::vector<ObjectId> selectedChannels(const App& a) {
  std::vector<ObjectId> out;
  for (const auto& c : a.doc.song().channels)
    if (a.selChannels.count(c.id) || c.id == a.selChannel) out.push_back(c.id);
  return out;
}
}  // namespace

const char* editTargetName(const App& a) {
  switch (a.editFocus) {
    case App::EditFocus::Piano: return "notes";
    case App::EditFocus::Playlist: return "clips";
    case App::EditFocus::Rack: return "channel steps";
    case App::EditFocus::Mixer: return "effect chain";
    default: return "notes";
  }
}

void editCopy(App& a) {
  const Song& s = a.doc.song();
  switch (a.editFocus) {
    case App::EditFocus::Playlist:
      a.playlist.clipboard.clear();
      for (const auto& c : s.playlist)
        if (a.playlist.selected.count(c.id)) a.playlist.clipboard.push_back(c);
      a.notify(copiedText(a.playlist.clipboard.size()));
      break;
    case App::EditFocus::Rack: {
      const Pattern* p = s.pattern(a.curPattern);
      if (!p || !s.channel(a.selChannel)) return;
      rackClip = {};
      if (auto it = p->steps.find(a.selChannel); it != p->steps.end()) rackClip.steps = it->second;
      if (auto it = p->notes.find(a.selChannel); it != p->notes.end()) rackClip.notes = it->second;
      rackClip.valid = true;
      a.notify("Copied " + s.channel(a.selChannel)->name + " in " + p->name);
      break;
    }
    case App::EditFocus::Mixer:
      if (const MixerTrack* t = s.mixerTrack(a.selMixer)) {
        fxChainClip = t->slots;
        fxChainHolds = holdsForChain(fxChainClip);
        a.notify("Copied the effect chain of " + mixerTrackName(s, static_cast<size_t>(s.mixerIndex(t->id))));
      }
      break;
    default: {
      auto notes = pianoNotes(a);
      auto sel = pianoSel(a, notes.size());
      bool any = std::find(sel.begin(), sel.end(), true) != sel.end();
      a.piano.clipboard.clear();
      for (size_t i = 0; i < notes.size(); ++i)
        if (!any || sel[i]) a.piano.clipboard.push_back(notes[i]);
      const Channel* from = s.channel(a.selChannel);
      a.piano.clipboardMap = from ? from->articulations : arts::Map{};
      a.notify(std::to_string(a.piano.clipboard.size()) + " notes copied");
    }
  }
}

void editDelete(App& a) {
  const Song& s = a.doc.song();
  switch (a.editFocus) {
    case App::EditFocus::Playlist:
      if (livelook::active(a) && a.playlist.selected.empty() && !a.playlist.trackSel.empty()) {
        livelook::deleteTracks(a, -1);  // K-395: Edit > Delete deletes selected tracks when no clip is selected
        break;
      }
      a.doc.beginGroup("delete clips");
      logicplug::keepTrackSounds(a, a.playlist.selected);  // R08-07
      ops::removeClips(a.doc, a.playlist.selected);
      a.doc.endGroup();
      a.playlist.selected.clear();
      break;
    case App::EditFocus::Rack:
      a.doc.beginGroup("clear channels in pattern");
      for (ObjectId c : selectedChannels(a)) ops::clearChannel(a.doc, a.curPattern, c);
      a.doc.endGroup();
      break;
    case App::EditFocus::Mixer:
      if (const MixerTrack* t = s.mixerTrack(a.selMixer))
        replaceChain(a, t->id, "clear effects", [](MixerTrack& m) { m.slots.assign(kEffectSlots, EffectSlot{}); });
      break;
    default:
      if (pianoSelectionCount(a)) pianoEdit(a, "delete notes", [](auto& n, auto& sel) { ops::deleteNotes(n, sel); });
  }
}

void editCut(App& a) {
  editCopy(a);
  if (a.editFocus == App::EditFocus::Piano || a.editFocus == App::EditFocus::None) {
    // Cut takes everything when nothing is selected, like copy.
    pianoEdit(a, "cut notes", [](auto& n, auto& sel) { ops::deleteNotes(n, sel); });
    return;
  }
  editDelete(a);
}

bool canPaste(const App& a) {
  switch (a.editFocus) {
    case App::EditFocus::Playlist: return !a.playlist.clipboard.empty();
    case App::EditFocus::Rack: return rackClip.valid;
    case App::EditFocus::Mixer: return !fxChainClip.empty();
    default: return !a.piano.clipboard.empty();
  }
}

void editPaste(App& a) {
  const Song& s = a.doc.song();
  switch (a.editFocus) {
    case App::EditFocus::Playlist: {
      auto& src = a.playlist.clipboard;
      if (src.empty()) return;
      if (logicplug::active(a)) {  // R10-08: Smooth pastes at the playhead onto the selected track
        logicplug::pasteRegions(a);
        break;
      }
      Tick lo = src[0].start, hi = 0;
      for (const auto& c : src) lo = std::min(lo, c.start), hi = std::max(hi, c.start + s.clipLength(c));
      Tick bar = std::max<Tick>(1, s.barTicks());
      Tick shift = std::max(bar, (hi - lo + bar / 2) / bar * bar);
      if (const MeterMap mm(s); !mm.constant()) {  // K-193: whole bars of the meter map from where the clips start
        const Tick target = mm.nearestBar(hi - (lo - mm.barStartAt(lo)));
        shift = mm.addBars(lo, std::max<int64_t>(1, mm.barIndex(target) - mm.barIndex(lo))) - lo;
      }
      std::set<ObjectId> added;
      a.doc.beginGroup("paste clips");
      for (auto& c : src) {
        if (ObjectId id = a.doc.addClip(c.pattern, c.track, c.start + shift, c.length)) added.insert(id);
        c.start += shift;
      }
      a.doc.endGroup();
      a.playlist.selected = added;
      break;
    }
    case App::EditFocus::Rack:
      if (!rackClip.valid || !s.pattern(a.curPattern)) return;
      a.doc.beginGroup("paste channel steps");
      for (ObjectId c : selectedChannels(a)) {
        a.doc.setSteps(a.curPattern, c, rackClip.steps);
        a.doc.setNotes(a.curPattern, c, rackClip.notes);
      }
      a.doc.endGroup();
      break;
    case App::EditFocus::Mixer:
      if (!fxChainClip.empty() && s.mixerTrack(a.selMixer)) {
        replaceChain(a, a.selMixer, "paste effect chain", [](MixerTrack& m) { m.slots = fxChainClip; });
        cacheui::projectUsesMore(a);  // what it refers to now stays with the open project
      }
      break;
    default: {
      auto& clip = a.piano.clipboard;
      if (clip.empty()) return;
      if (const Channel* to = s.channel(a.selChannel)) {
        arts::carry(clip, a.piano.clipboardMap, to->articulations);
        a.piano.clipboardMap = to->articulations;
      }
      Tick lo = clip[0].start, hi = 0;
      for (const auto& n : clip) lo = std::min(lo, n.start), hi = std::max(hi, n.start + n.length);
      Tick grid = pianoGrid(a);
      Tick shift = std::max(grid, (hi - lo + grid - 1) / grid * grid);
      pianoEdit(a, "paste notes", [&](auto& n, auto& sel) {
        sel.assign(n.size(), false);
        for (auto x : clip) {
          x.start += shift;
          n.push_back(x);
          sel.push_back(true);
        }
      });
      for (auto& x : clip) x.start += shift;
    }
  }
}

void editSelectAll(App& a) {
  const Song& s = a.doc.song();
  switch (a.editFocus) {
    case App::EditFocus::Playlist:
      a.playlist.selected.clear();
      for (const auto& c : s.playlist)
        if ((!logicplug::active(a) || !logicplug::laneClip(s, c)) && livelook::arrangementClip(a, c)) a.playlist.selected.insert(c.id);  // R04-05, N53-01
      break;
    case App::EditFocus::Rack:
      a.selChannels.clear();
      for (const auto& c : s.channels)
        if (!c.rackHidden) a.selChannels.insert(c.id);  // GitHub #58: what the rack shows
      break;
    case App::EditFocus::Mixer: mixerSelectAll(a); break;
    default: pianoEdit(a, "", [](auto& n, auto& sel) { ops::selectAll(n, sel); });
  }
}

void editDeselect(App& a) {
  switch (a.editFocus) {
    case App::EditFocus::Playlist: a.playlist.selected.clear(); break;
    case App::EditFocus::Rack: a.selChannels = {a.selChannel}; break;
    case App::EditFocus::Mixer: mixerDeselect(a); break;
    default: a.piano.selected.clear();
  }
}

void editDuplicate(App& a) {
  switch (a.editFocus) {
    case App::EditFocus::Playlist: {
      auto ids = ops::duplicateClips(a.doc, a.playlist.selected);
      a.playlist.selected = std::set<ObjectId>(ids.begin(), ids.end());
      break;
    }
    case App::EditFocus::Rack: {
      auto ids = ops::cloneChannels(a.doc, selectedChannels(a));
      if (!ids.empty()) {
        a.selChannel = ids.back();
        a.selChannels = std::set<ObjectId>(ids.begin(), ids.end());
      }
      break;
    }
    case App::EditFocus::Mixer: break;
    default: pianoEdit(a, "duplicate notes", [&](auto& n, auto& sel) { ops::duplicate(n, sel, pianoGrid(a)); });
  }
}

void renameFocused(App& a) {
  const Song& s = a.doc.song();
  if (livelook::active(a) && a.editFocus != App::EditFocus::Mixer) {  // checkpoint 49: as the reference's Rename (Cmd+R)
    if (livelook::renameSelectedScene(a)) return;  // N59-07
    if (a.playlist.selected.size() == 1) return livelook::renameClip(a, *a.playlist.selected.begin());
    if (!a.playlist.trackSel.empty()) return livelook::renameTrack(a, *a.playlist.trackSel.begin());
  }
  if (a.editFocus == App::EditFocus::Rack && s.channel(a.selChannel)) {
    ObjectId id = a.selChannel;
    openPrompt("Rename channel", s.channel(id)->name, [&a, id](const std::string& n) { a.doc.renameChannel(id, n); });
  } else if (a.editFocus == App::EditFocus::Mixer && s.mixerTrack(a.selMixer) && a.selMixer != s.masterId()) {
    ObjectId id = a.selMixer;
    openPrompt("Rename mixer track", mixerTrackName(s, static_cast<size_t>(s.mixerIndex(id))),
               [&a, id](const std::string& n) { a.doc.editMixerTrack(id, "rename mixer track", [&](MixerTrack& m) { m.name = n; }); });
  } else if (const int tr = logicplug::active(a) ? logicplug::focusTrack(a) : -1; tr >= 0 && tr < static_cast<int>(s.tracks.size())) {
    // R02-22: the Tracks layout renames the track it is about (there is no pattern to name there).
    openPrompt("Rename track", s.tracks[static_cast<size_t>(tr)].name, [&a, tr](const std::string& n) {
      trackmodes::renameTrack(a.doc, tr, n);  // N52-06
    });
  } else if (const Pattern* p = s.pattern(a.curPattern)) {
    ObjectId id = p->id;
    openPrompt("Rename pattern", p->name, [&a, id](const std::string& n) { a.doc.renamePattern(id, n); });
  }
}

void deleteChannels(App& a, const std::vector<ObjectId>& ids, const char* pluralNoun) {
  const Song& s = a.doc.song();
  std::vector<ObjectId> del;
  std::set<ObjectId> seen;
  for (ObjectId cid : ids) {
    if (cid != kNoId && !seen.count(cid) && s.channel(cid)) {
      seen.insert(cid);
      del.push_back(cid);
    }
  }
  if (del.empty()) return;
  auto run = [&a, del] {
    if (!ops::removeChannels(a.doc, del)) return;
    for (ObjectId cid : del) {
      a.selChannels.erase(cid);
      a.rack.zipped.erase(cid);
      if (a.settingsChannel == cid) a.settingsChannel = kNoId;
    }
    const Song& after = a.doc.song();
    if (!after.channel(a.selChannel)) {
      a.selChannel = after.channels.empty() ? kNoId : after.channels.front().id;
    }
    if (a.selChannels.empty() && a.selChannel != kNoId) a.selChannels.insert(a.selChannel);
  };
  if (del.size() == 1) {
    run();
    return;
  }
  const char* noun = pluralNoun ? pluralNoun : "channels";
  a.confirm = {};
  a.confirm.open = true;
  a.confirm.title = std::string(i18n::tr("Delete ")) + std::to_string(del.size()) + " " + i18n::tr(noun) + "?";
  a.confirm.subtitle = i18n::tr("Their pattern notes, steps, automation and routing are removed. Undo brings them back.");
  a.confirm.okLabel = i18n::N_("Delete");
  a.confirm.action = std::move(run);
}

}  // namespace menus

using namespace menus;

// ---------------------------------------------------------- shared helpers ----

// Coordinator item (R01-16): the Tracks layout's menus say "region" where the others say "clip",
// as the reference names them. Other layouts keep their words.
const char* regionWord(const char* s) {
  static const std::pair<const char*, const char*> k[] = {
      {"Pitch selected audio clips a semitone up", i18n::N_("Pitch selected audio regions a semitone up")},
      {"Pitch selected audio clips a semitone down", i18n::N_("Pitch selected audio regions a semitone down")},
      {"Reverse selected audio clips", i18n::N_("Reverse selected audio regions")},
      {"Reset fades of selected audio clips", i18n::N_("Reset fades of selected audio regions")},
      {"Merge selected automation clips", i18n::N_("Merge selected automation regions")},
      {"Make selected clips unique", i18n::N_("Make selected regions unique")},
      {"Merge selected clips", i18n::N_("Join selected regions")},
      {"Slice at the song position", i18n::N_("Split regions at the playhead")},
      {"Clips of the current pattern", i18n::N_("Regions of the current pattern")},
      {"Mute / unmute selected clips", i18n::N_("Mute / unmute selected regions")},
      {"Chop selected clips", i18n::N_("Chop selected regions")},
      {"Clips with the same source as the selection", i18n::N_("Regions with the same source as the selection")},
      {"Time around the selected clips", i18n::N_("Time around the selected regions")},
      {"Muted clips", i18n::N_("Muted regions")},
      // R01-16 (round 04): the region and track header menus
      {"Mute clip", i18n::N_("Mute region")},
      {"Edit pattern", i18n::N_("Edit region")},
      {"Automation in this pattern", i18n::N_("Automation in this region")},
      {"Select all clips on track", i18n::N_("Select all regions on track")},
      {"Delete all clips on track", i18n::N_("Delete all regions on track")},
      {"Clips", i18n::N_("Regions")},
      {"Mute all clips", i18n::N_("Mute all regions")},
      {"Unmute all clips", i18n::N_("Unmute all regions")},
      {"Merge pattern clips", i18n::N_("Join MIDI regions")}};
  if (layoutui::active() == layout::Preset::Logic)
    for (const auto& [from, to] : k)
      if (!std::strcmp(s, from)) return i18n::tr(to);
  return i18n::tr(s);
}

std::string copiedText(size_t n) {
  const bool regions = layoutui::active() == layout::Preset::Logic;  // R11-10: Smooth's word, and one in the singular
  if (n == 1) return regions ? i18n::tr("1 region copied") : i18n::tr("1 clip copied");
  return std::to_string(n) + " " + (regions ? i18n::tr("regions copied") : i18n::tr("clips copied"));
}

// Context menu caption (the object the menu acts on): a dim heading in the
// label column with a hairline, like the studio menus' title rows.
// K-112: no title row where the style has none (Live: the menu opens on its first row).
static void menuTitle(const char* name) {
  if (layoutui::menuTitles()) ImGui::SeparatorText(name && *name ? name : " ");
}

// K-158: a submenu row of a context menu whose rectangle the "rack" dev dump lists (scripted checks
// and screenshots open the submenu by its name).
static bool subMenu(const char* label, const char* dev) {
  const bool open = ImGui::BeginMenu(label);
  devRackItem(dev);
  return open;
}

void menuButton(const char* id, const char* hint, const std::function<void()>& body) {
  ImGui::PushID(id);
  const bool open = ImGui::IsPopupOpen("##menubtnpop");
  if (ui::IconButton("##menubtn", ui::Icon::Menu, open, ImGui::GetFrameHeight(), hint, theme::rgb(theme::role::kMenu),
                     theme::rgb(theme::role::kMenu, 0.85f)))
    ImGui::OpenPopup("##menubtnpop");
  if (ImGui::BeginPopup("##menubtnpop")) {
    body();
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

namespace {

void routeMenuItems(App& a, const std::function<bool(ObjectId)>& checked, const std::function<void(ObjectId)>& pick) {
  const Song& s = a.doc.song();
  for (size_t i = 0; i < s.mixer.size(); ++i) {
    std::string label = (i == 0 ? std::string("Master") : std::to_string(i) + "  " + mixerTrackName(s, i)) + "##r" + std::to_string(i);
    if (ImGui::MenuItem(label.c_str(), nullptr, checked(s.mixer[i].id))) pick(s.mixer[i].id);
  }
}

std::vector<ObjectId> selChannelsInOrder(const App& a) {
  std::vector<ObjectId> out;
  for (const auto& c : a.doc.song().channels)
    if (a.selChannels.count(c.id) || c.id == a.selChannel) out.push_back(c.id);
  return out;
}

}  // namespace

// ------------------------------------------------------------ channel rack ----

ObjectId menus::addInstrumentPick(App& a, const std::string& type, ObjectId after) {
  if (after != kNoId) a.selectChannel(after);
  const ObjectId id = a.addInstrument(type);
  a.showNewInstrument(id);
  return id;
}

bool menus::replaceInstrumentPick(App& a, ObjectId channel, const std::string& type) {
  std::string xmWhy;
  if (!xm::canUseInstrument(a.doc.song(), type, &xmWhy)) {
    a.notify(xmWhy, true);
    return false;
  }
  if (!a.doc.setChannelPlugin(channel, type)) return false;
  pui::pluginReplaced(PluginTarget{channel, -1});  // J-213: renamed, preset selector reset
  a.showNewInstrument(channel);
  return true;
}

void addChannelMenu(App& a) {
  instrumentItems([&a](const std::string& t) { addInstrumentPick(a, t); });  // K-125: its editor opens
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Audio file as sampler..."))) {
    fileDialog(a, "Load audio file into a new sampler", false, {".wav", ".flac", ".mp3", ".ogg", ".aif", ".aiff", ".m4a", ".aac"}, "",
               [&a](const std::string& p) { a.showNewInstrument(a.addInstrument("gl.sampler", p)); });
  }
  if (ImGui::MenuItem(i18n::tr("Audio from URL as sampler..."))) urlimportui::openForNewSampler(a);  // each imported file a new sampler channel
  if (ImGui::MenuItem(i18n::tr("Speech..."))) speechui::open(a);  // K-107
}

// GitHub #58: hides channels from the rack (one undo step, saved with the song); the selection
// leaves them, and the selected channel moves to the nearest one still shown.
void hideChannels(App& a, const std::vector<ObjectId>& ids) {
  if (!ops::setChannelsRackHidden(a.doc, ids, true)) return;
  for (ObjectId c : ids) a.selChannels.erase(c);
  const Song& s = a.doc.song();
  const Channel* cur = s.channel(a.selChannel);
  if (cur && cur->rackHidden) {
    const int at = s.channelIndex(a.selChannel), n = static_cast<int>(s.channels.size());
    for (int d = 1; d < n; ++d) {
      for (int k : {at + d, at - d})
        if (k >= 0 && k < n && !s.channels[static_cast<size_t>(k)].rackHidden) {
          a.selectChannel(s.channels[static_cast<size_t>(k)].id);
          return;
        }
    }
  }
}

void hiddenChannelItems(App& a) {
  const Song& s = a.doc.song();
  const std::vector<ObjectId> hidden = ops::rackHiddenChannels(s);
  if (ImGui::MenuItem(i18n::tr("Show all"), nullptr, false, !hidden.empty())) a.later([&a, hidden] { ops::setChannelsRackHidden(a.doc, hidden, false); });
  devRackItem("hidden showall");
  if (!hidden.empty()) ImGui::Separator();
  for (ObjectId id : hidden) {
    const Channel* c = s.channel(id);
    if (!c) continue;
    ImGui::PushID(static_cast<int>(id));
    const ImVec2 q = ImGui::GetCursorScreenPos();
    const float lh = ImGui::GetTextLineHeight();
    const std::string l = std::string("      ") + c->name;  // room for the colour chip
    if (ImGui::MenuItem(l.c_str())) a.later([&a, id] { ops::setChannelsRackHidden(a.doc, {id}, false); });
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(q.x + 2, q.y + 2), ImVec2(q.x + 8, q.y + lh - 2), theme::rgb(c->color), 2);
    ui::Hint("Show this channel in the rack again");
    ImGui::PopID();
  }
}

void channelContextMenu(App& a, ObjectId id) {
  const Song& s = a.doc.song();
  const Channel* c = s.channel(id);
  if (!c) return;
  const Pattern* p = s.pattern(a.curPattern);
  // Items that replace the song or add, remove or move channels run at the start of the next frame
  // (App::later): the views that show this menu hold references into the song while they draw. The
  // rest edit in place; after any edit the menu stops drawing (`changed`), so the pointers above are
  // never read stale.
  const uint64_t rev0 = a.doc.revision();
  auto changed = [&a, rev0] { return a.doc.revision() != rev0; };
  menuTitle(c->name.c_str());
  // K-77: open, edit, steps (with a pattern), instrument and routing, properties, arrange, removals last.
  // K-158: each section keeps its most used rows; the rest sit in a submenu named after the section.
  const PluginInfo* pi = findPlugin(c->plugin.type);  // J-7: the channel's sample (Loupe, export)
  const bool hasSample = pi && pi->usesSample && !c->plugin.data.empty() && c->plugin.data[0] != '{' &&
                         (c->plugin.data.find('\n') == std::string::npos || kerfmarks::hasNames(c->plugin.data));  // J-182: Kerf's names
  if (ImGui::MenuItem(i18n::tr("Piano roll"), keys::label("view.pianoRoll"))) a.openPianoRoll(id);
  if (ImGui::MenuItem(i18n::tr("Channel settings"))) a.settingsChannel = id;
  if (ImGui::MenuItem(i18n::tr("Articulations..."))) a.later([&a, id] { artui::openEditor(a, id); });
  if (p) {
    if (ImGui::MenuItem(i18n::tr("Graph editor"), keys::label("rack.graphEditor"), a.rack.showGraph && a.rack.graphLane != static_cast<int>(tools::StepLane::Pitch)))
      a.rack.showGraph = true, a.rack.graphLane = 0, a.selectChannel(id);
    if (ImGui::MenuItem(i18n::tr("Keyboard editor"), nullptr, a.rack.showGraph && a.rack.graphLane == static_cast<int>(tools::StepLane::Pitch)))
      a.rack.showGraph = true, a.rack.graphLane = static_cast<int>(tools::StepLane::Pitch), a.selectChannel(id);
  }
  if (hasSample && ImGui::MenuItem(i18n::tr("Edit sample in Loupe"))) packs::openAudioEditor(a, kerfmarks::pathOf(c->plugin.data), id);
  if (hasSample && ImGui::MenuItem(i18n::tr("Convert to MIDI..."))) a.later([&a, id] { s2mui::openForChannel(a, id); });
  if (hasSample && silence::channelHasSample(*c) && ImGui::BeginMenu(i18n::tr("Silence"))) {  // K-253: trim / remove, side by side
    const bool done = silenceui::channelItems(a, id);
    ImGui::EndMenu();
    if (done) return;
  }

  ImGui::Separator();
  if (p) {
    a.editFocus = App::EditFocus::Rack;  // edit commands below act on the selected channel
    if (ImGui::MenuItem(i18n::tr("Cut"), keys::shownText("Ctrl+X")))
      a.later([&a] {
        a.editFocus = App::EditFocus::Rack;
        editCut(a);
      });
    if (ImGui::MenuItem(i18n::tr("Copy"), keys::shownText("Ctrl+C"))) editCopy(a);
    if (ImGui::MenuItem(i18n::tr("Paste"), keys::shownText("Ctrl+V"), false, canPaste(a)))
      a.later([&a] {
        a.editFocus = App::EditFocus::Rack;
        editPaste(a);
      });
  }
  if (ImGui::MenuItem(i18n::tr("Clone"), keys::label("rack.clone"))) a.later([&a, id] { a.selectChannel(a.doc.cloneChannel(id)); });
  devRackItem("chmenu clone");
  ui::Hint("A copy of the channel after it, with its steps and notes in every pattern");
  // GitHub #74: a clone that leaves the patterns as they are (the sound and its settings only), or
  // takes this pattern's steps and notes and no others.
  if (ImGui::MenuItem(i18n::tr("Clone without notes"), keys::label("rack.cloneEmpty")))
    a.later([&a, id] { a.selectChannel(a.doc.cloneChannel(id, Document::CloneNotes::None)); });
  devRackItem("chmenu cloneempty");
  ui::Hint("A copy of the channel's sound and settings, with no steps or notes in any pattern");
  if (p && ImGui::MenuItem(i18n::tr("Clone with this pattern's notes")))
    a.later([&a, id, pid = p->id] { a.selectChannel(a.doc.cloneChannel(id, Document::CloneNotes::OnePattern, pid)); });
  if (p) ui::Hint("A copy of the channel with its steps and notes in this pattern only");
  menuparity::channelItems(a, id);  // J-27: clone with controller links
  if (ImGui::BeginMenu(i18n::tr("Insert instrument below"))) {
    instrumentItems([&a, id](const std::string& t) { a.later([&a, id, t] { addInstrumentPick(a, t, id); }); });
    ImGui::EndMenu();
  }
  if (changed()) return;

  if (p) {
    ImGui::Separator();
    const ObjectId pid = p->id;
    if (subMenu(i18n::tr("Fill"), "chmenu fill")) {  // K-158: the fill rows, the offbeats and the fill tool
      for (int every : {1, 2, 4, 8}) {
        const char* l = every == 1 ? i18n::tr("Every step") : every == 2 ? i18n::tr("Every 2 steps") : every == 4 ? i18n::tr("Every 4 steps") : i18n::tr("Every 8 steps");
        if (ImGui::MenuItem(l)) a.later([&a, pid, id, every] { ops::fillSteps(a.doc, pid, id, every); });
      }
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Every 4 from step 3"))) a.later([&a, pid, id] { ops::fillSteps(a.doc, pid, id, 4, 2); });
      if (ImGui::MenuItem(i18n::tr("Every 8 from step 5"))) a.later([&a, pid, id] { ops::fillSteps(a.doc, pid, id, 8, 4); });
      if (ImGui::MenuItem(i18n::tr("Every 2 from step 2"))) a.later([&a, pid, id] { ops::fillSteps(a.doc, pid, id, 2, 1); });
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Advanced fill..."))) openStepTool(a, StepTool::Fill, id);
      ImGui::EndMenu();
    }
    {  // GitHub #58: this channel's sequence on its own, in a new pattern after this one (one undo step)
      const bool seq = ops::channelHasSequence(*p, id);
      if (ImGui::MenuItem(i18n::tr("Copy to a new pattern"), nullptr, false, seq))
        a.later([&a, pid, id] {
          if (const ObjectId np = ops::channelsToNewPattern(a.doc, pid, {id}, false); np != kNoId) a.selectPattern(np);
        });
      devRackItem("chmenu newpattern");
      ui::Hint("A new pattern holding just this channel's steps and notes, placed after this pattern");
      if (ImGui::MenuItem(i18n::tr("Move to a new pattern"), nullptr, false, seq))
        a.later([&a, pid, id] {
          if (const ObjectId np = ops::channelsToNewPattern(a.doc, pid, {id}, true); np != kNoId) a.selectPattern(np);
        });
      devRackItem("chmenu movepattern");
      ui::Hint("The same, and this channel's steps and notes leave this pattern");
    }
    if (ImGui::MenuItem(i18n::tr("Rotate left"), keys::label("rack.rotateLeft"))) a.later([&a, pid, id] { ops::rotateChannel(a.doc, pid, id, -1); });
    if (ImGui::MenuItem(i18n::tr("Rotate right"), keys::label("rack.rotateRight"))) a.later([&a, pid, id] { ops::rotateChannel(a.doc, pid, id, 1); });
    if (subMenu(i18n::tr("Steps"), "chmenu steps")) {  // J-11 step tools; K-158: with the rest of the steps section
      if (ImGui::MenuItem(i18n::tr("Shift left"))) a.later([&a, pid, id] { ops::editStepRow(a.doc, pid, id, "shift steps left", [](auto& r, auto& pr) { tools::shiftSteps(r, pr, -1); }); });
      if (ImGui::MenuItem(i18n::tr("Shift right"))) a.later([&a, pid, id] { ops::editStepRow(a.doc, pid, id, "shift steps right", [](auto& r, auto& pr) { tools::shiftSteps(r, pr, 1); }); });
      if (ImGui::MenuItem(i18n::tr("Reverse"))) a.later([&a, pid, id] { ops::editStepRow(a.doc, pid, id, "reverse steps", [](auto& r, auto& pr) { tools::reverseSteps(r, pr); }); });
      if (ImGui::MenuItem(i18n::tr("Invert"))) a.later([&a, pid, id] { ops::editStepRow(a.doc, pid, id, "invert steps", [](auto& r, auto&) { tools::invertSteps(r); }); });
      if (ImGui::MenuItem(i18n::tr("Randomize..."))) openStepTool(a, StepTool::Randomize, id);
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Insert a step at the start"))) a.later([&a, pid, id] { ops::editStepRow(a.doc, pid, id, "insert step", [](auto& r, auto& pr) { tools::insertStep(r, pr, 0); }); });
      if (ImGui::MenuItem(i18n::tr("Delete the first step"))) a.later([&a, pid, id] { ops::editStepRow(a.doc, pid, id, "delete step", [](auto& r, auto& pr) { tools::deleteStep(r, pr, 0); }); });
      ImGui::TextDisabled("%s", i18n::tr("Insert / Delete over a step: insert or remove it"));
      ImGui::Separator();
      menuparity::channelStepItems(a, id);  // J-27: repeat the first bar, bake note effects
      ImGui::Separator();
      const bool hasSteps = p->steps.count(id) > 0, hasNotes = p->notes.count(id) && !p->notes.at(id).empty();
      if (ImGui::MenuItem(i18n::tr("Steps to piano roll"), nullptr, false, hasSteps)) a.later([&a, pid, id] { ops::convertStepsToNotes(a.doc, pid, id); });
      if (ImGui::MenuItem(i18n::tr("Piano roll to steps"), nullptr, false, hasNotes)) {
        a.later([&a, pid, id] {
          ops::convertNotesToSteps(a.doc, pid, id);
          if (const Pattern* q = a.doc.song().pattern(pid); q && q->notes.count(id)) a.notify("Notes off the step grid stay in the piano roll");
        });
      }
      ImGui::Separator();
      j31::channelStepItems(a, id);  // J-31: step loop, truncated swing
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Reset step parameters"), nullptr, false, p->stepProps.count(id) > 0))
        a.later([&a, pid, id] { ops::editStepRow(a.doc, pid, id, "reset step parameters", [](auto&, auto& pr) { std::fill(pr.begin(), pr.end(), StepProps{}); }); });
      ImGui::EndMenu();
    }
  }
  if (changed()) return;

  ImGui::Separator();
  if (ImGui::BeginMenu(i18n::tr("Replace instrument"))) {
    instrumentItems([&a, id](const std::string& t) { a.later([&a, id, t] { replaceInstrumentPick(a, id, t); }); }, c->plugin.type);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Route to mixer track"))) {
    routeMenuItems(a, [c](ObjectId t) { return c->mixerTrack == t; }, [&a, id](ObjectId t) { a.later([&a, id, t] { a.doc.routeChannel(id, t); }); });
    ImGui::EndMenu();
  }
  if (chanroute::menuItem(keys::label("rack.routeFree"))) a.later([&a, id] { chanroute::routeToFree(a, id); });  // J-195
  if (changed()) return;
  if (renderui::channelMenu(a, id)) return;  // K-254: its rows in this pattern to audio
  {  // K-158: the rest of the instrument and routing section
    const bool open = ImGui::BeginMenu(i18n::tr("Instrument and routing"));
    devRackItem("chmenu instrument");
    if (open) {
      trackui::channelMenuItems(a, id);  // PL-08: instrument track link
      ImGui::Separator();
      freezeui::channelMenuItems(a, id);  // K-87: freeze, hibernate (App::later)
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Render to sampled instrument..."))) j59::openRenderSampler(a, id);  // J-59 (RN-08)
      ui::Hint("Renders the instrument note by note into a multisampled Folio instrument");
      if (hasSample && ImGui::MenuItem(i18n::tr("Export sample as WAV..."))) exportui::exportChannelSample(a, id);  // J-20
      menuparity::channelSampleItems(a, id);  // J-27: the sample in a new channel
      ImGui::Separator();
      j31::channelKeyItems(a, id);  // J-31: key range, layer split
      ImGui::EndMenu();
    }
  }
  if (changed()) return;

  ImGui::Separator();
  if (ImGui::BeginMenu(i18n::tr("Rename..."), true)) {
    renameField(c->name, [&a, id](const std::string& n) { a.later([&a, id, n] { a.doc.renameChannel(id, n); }); });
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Colour"))) {
    uint32_t col;
    if (colorGrid(&col)) a.later([&a, id, col] { ops::setChannelsColor(a.doc, {id}, col); });
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(c->muted ? i18n::tr("Unmute") : i18n::tr("Mute"))) a.later([&a, id, on = !c->muted] { ops::setChannelsMuted(a.doc, {id}, on); });
  // GitHub #58: out of the rack until the rack menu's Hidden channels shows it again.
  if (ImGui::MenuItem(c->rackHidden ? i18n::tr("Show in the rack") : i18n::tr("Hide from the rack"))) {
    if (c->rackHidden) a.later([&a, id] { ops::setChannelsRackHidden(a.doc, {id}, false); });
    else a.later([&a, id] { hideChannels(a, {id}); });
  }
  devRackItem("chmenu hide");
  ui::Hint("Hidden channels still play; the rack menu's Hidden channels (or the rack's hidden count) shows them again");
  if (subMenu(i18n::tr("Properties"), "chmenu properties")) {  // K-158: the rest of the properties section
    if (ImGui::MenuItem(i18n::tr("Random colour"))) a.later([&a, id, col = randomColor()] { ops::setChannelsColor(a.doc, {id}, col); });
    if (ImGui::BeginMenu(i18n::tr("Icon"))) {  // J-211: shown on the rack's name button (FL number follows)
      int ic = c->icon;
      if (trackicons::picker(c->icon, &ic))
        a.later([&a, id, ic] { a.doc.editChannel(id, "change channel icon", [ic](Channel& ch) { ch.icon = ic, ch.flIcon = trackicon::toFl(ic); }); });
      ImGui::EndMenu();
    }
    {
      const bool self = c->cutGroup > 0 && c->cutGroup == c->cutBy;
      if (ImGui::MenuItem(i18n::tr("Cut itself"), nullptr, self, !c->plugin.type.empty())) {
        a.later([&a, id, self] {
          if (self) a.doc.editChannel(id, "stop cutting itself", [](Channel& ch) { ch.cutGroup = ch.cutBy = 0; });
          else ops::cutItself(a.doc, {id});
        });
      }
      ui::Hint("A new note stops this channel's previous note (monophonic choke)");
    }
    if (ImGui::MenuItem(a.rack.zipped.count(id) ? i18n::tr("Unzip") : i18n::tr("Zip"), keys::label("rack.zip"))) {
      if (a.rack.zipped.count(id))
        a.rack.zipped.erase(id);
      else
        a.rack.zipped.insert(id);
    }
    menuparity::channelLayerItems(a, id);  // J-27: a layer's channels
    ImGui::EndMenu();
  }
  if (changed()) return;

  ImGui::Separator();
  int idx = s.channelIndex(id);
  if (ImGui::MenuItem(i18n::tr("Move up"), keys::label("rack.moveUp"), false, idx > 0)) a.later([&a, id, idx] { a.doc.moveChannel(id, idx - 1); });
  if (ImGui::MenuItem(i18n::tr("Move down"), keys::label("rack.moveDown"), false, idx + 1 < static_cast<int>(s.channels.size())))
    a.later([&a, id, idx] { a.doc.moveChannel(id, idx + 1); });
  if (ImGui::MenuItem(i18n::tr("Select in playlist"))) {
    a.playlist.selected.clear();
    for (const auto& clip : s.playlist) {
      const Pattern* cp = s.pattern(clip.pattern);
      if (cp && (cp->steps.count(id) || cp->notes.count(id))) a.playlist.selected.insert(clip.id);
    }
  }

  ImGui::Separator();
  if (changed()) return;
  if (p && ImGui::MenuItem(i18n::tr("Clear steps and notes"))) a.later([&a, pid = p->id, id] { ops::clearChannel(a.doc, pid, id); });
  {  // K-425: when several channels are selected and include this one, Delete removes them all at once.
    std::vector<ObjectId> targets = {id};
    if (a.selChannels.size() > 1 && a.selChannels.count(id)) targets = selChannelsInOrder(a);
    const std::string delLbl = targets.size() > 1
                                   ? std::string(i18n::tr("Delete")) + " (" + std::to_string(targets.size()) + ")###chdel"
                                   : std::string(i18n::tr("Delete")) + "###chdel";
    if (ImGui::MenuItem(delLbl.c_str(), keys::label("rack.delete"))) a.later([&a, targets] { menus::deleteChannels(a, targets); });
  }
  devRackItem("chmenu delete");
  collabchat::sendToChatMenuItem(a, makeChannelAttachment(a.doc.song(), id));
}

void autoScrollItem(App& a, bool pattern) {
  const char* key = pattern ? "ui.autoScrollPattern" : "ui.autoScroll";
  const bool on = a.settings.getBool(key);
  const char* label = pattern ? (livelook::active(a) ? i18n::tr("Auto scrolling in the notes editor") : i18n::tr("Auto scrolling in pattern editors")) : i18n::tr("Auto scrolling");  // N47-13
  if (ImGui::MenuItem(label, nullptr, on)) a.settings.set(key, !on);
  ui::Hint(pattern ? "The piano roll and the channel rack follow the pattern position while it plays (off: the view stays where you put it)"
                   : "The playlist follows the song position while it plays (off: the view stays where you put it)");
}

void rackOptionsMenu(App& a) {
  const Song& s = a.doc.song();
  auto sel = selChannelsInOrder(a);
  bool any = !sel.empty();
  // K-77: add, then the selection (create, steps, properties, routing, arrange, delete), then every channel.
  if (ImGui::BeginMenu(i18n::tr("Add channel"))) {
    addChannelMenu(a);
    ImGui::EndMenu();
  }
  ImGui::SeparatorText(i18n::tr("Selected channels"));
  // K-158: the most used rows here, the rest in "Selected channels" and "All channels" submenus.
  if (ImGui::MenuItem(i18n::tr("Clone selected"), keys::label("rack.clone"), false, any)) {
    auto ids = ops::cloneChannels(a.doc, sel);
    if (!ids.empty()) a.selChannel = ids.back(), a.selChannels = std::set<ObjectId>(ids.begin(), ids.end());
  }
  if (ImGui::MenuItem(i18n::tr("Clone selected without notes"), keys::label("rack.cloneEmpty"), false, any)) {  // GitHub #74
    auto ids = ops::cloneChannels(a.doc, sel, Document::CloneNotes::None);
    if (!ids.empty()) a.selChannel = ids.back(), a.selChannels = std::set<ObjectId>(ids.begin(), ids.end());
  }
  if (ImGui::BeginMenu(i18n::tr("Fill selected"), any)) {
    for (int every : {1, 2, 4, 8}) {
      const char* l = every == 1 ? i18n::tr("Every step") : every == 2 ? i18n::tr("Every 2 steps") : every == 4 ? i18n::tr("Every 4 steps") : i18n::tr("Every 8 steps");
      if (ImGui::MenuItem(l)) {
        a.doc.beginGroup("fill steps");
        for (ObjectId c : sel) ops::fillSteps(a.doc, a.curPattern, c, every);
        a.doc.endGroup();
      }
    }
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Transpose selected"), any)) {
    for (int st : {12, 1, -1, -12}) {
      std::string l = (st > 0 ? "+" : "") + std::to_string(st) + (std::abs(st) == 12 ? " (octave)" : " semitone");
      if (ImGui::MenuItem(l.c_str())) ops::transposeChannels(a.doc, a.curPattern, sel, st);
    }
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Colour selected"), any)) {
    uint32_t col;
    if (colorGrid(&col)) ops::setChannelsColor(a.doc, sel, col);
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Gradient (first to last)"), nullptr, false, sel.size() >= 3)) ops::gradientColor(a.doc, sel);
    if (ImGui::MenuItem(i18n::tr("Random"), keys::label("rack.randomColours"))) {
      a.doc.beginGroup("random colours");
      for (ObjectId c : sel) ops::setChannelsColor(a.doc, {c}, randomColor());
      a.doc.endGroup();
    }
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Mute selected"), nullptr, false, any)) ops::setChannelsMuted(a.doc, sel, true);
  if (ImGui::MenuItem(i18n::tr("Unmute selected"), nullptr, false, any)) ops::setChannelsMuted(a.doc, sel, false);
  if (ImGui::MenuItem(i18n::tr("Zip selected"), keys::label("rack.zip"), false, any))
    for (ObjectId c : sel) a.rack.zipped.insert(c);
  if (ImGui::MenuItem(i18n::tr("Hide selected"), nullptr, false, any)) hideChannels(a, sel);  // GitHub #58
  devRackItem("rkmenu hide");
  ui::Hint("Hide the selected channels from the rack (they still play); Hidden channels below shows them again");
  {
    const size_t nh = ops::rackHiddenChannels(s).size();
    const std::string hl = std::string(i18n::tr("Hidden channels")) + (nh ? " (" + std::to_string(nh) + ")" : std::string()) + "###rkhidden";
    const bool open = ImGui::BeginMenu(hl.c_str(), nh > 0);
    devRackItem("rkmenu hidden");
    if (open) {
      hiddenChannelItems(a);
      ImGui::EndMenu();
    }
  }
  if (ImGui::MenuItem(i18n::tr("Route selected to free mixer tracks"), keys::label("rack.routeFree"), false, any)) chanroute::routeToFree(a, sel);
  if (subMenu(i18n::tr("Selected channels"), "rkmenu selected")) {
    if (ImGui::MenuItem(i18n::tr("Copy selected to a new pattern"), nullptr, false, any)) {
      ObjectId np = ops::channelsToNewPattern(a.doc, a.curPattern, sel, false);
      if (np) a.selectPattern(np);
    }
    if (ImGui::MenuItem(i18n::tr("Move selected to a new pattern"), nullptr, false, any)) {
      ObjectId np = ops::channelsToNewPattern(a.doc, a.curPattern, sel, true);
      if (np) a.selectPattern(np);
    }
    if (ImGui::MenuItem(i18n::tr("Create layer from selected"), nullptr, false, any)) {  // K-77: was listed twice
      ObjectId l = ops::createLayer(a.doc, sel);
      if (l) a.selectChannel(l), a.notify("Layer created: its notes play on " + std::to_string(sel.size()) + " channel(s)");
      else a.notify("Layers can only hold instrument channels", true);
    }
    ImGui::Separator();
    if (ImGui::BeginMenu(i18n::tr("Swing mix for selected"), any)) {  // K-77: was listed twice
      for (int pct : {0, 25, 50, 75, 100}) {
        std::string l = std::to_string(pct) + "% of the song swing";
        if (ImGui::MenuItem(l.c_str())) ops::setSwingMix(a.doc, sel, pct / 100.0f);
      }
      ImGui::EndMenu();
    }
    menuparity::rackItems(a, sel);  // J-27: swing mix typed in, declicking
    j31::rackItems(a, sel);         // J-31: step loops, truncated swing
    laneui::menuItems(a);           // K-255: row grids and lengths
    if (ImGui::MenuItem(i18n::tr("Cut itself (selected)"), nullptr, false, any)) ops::cutItself(a.doc, sel);
    ImGui::Separator();
    freezeui::rackMenuItems(a, sel);  // K-87
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Select their mixer tracks"), nullptr, false, any))
      if (const Channel* c = s.channel(sel.front())) a.selMixer = c->mixerTrack, a.showMixer = true;
    {  // K-234
      const bool follow = a.settings.getBool("rack.selectionFollows");
      if (ImGui::MenuItem(i18n::tr("Selection follows the mixer"), nullptr, follow)) a.settings.set("rack.selectionFollows", !follow);
      ui::Hint(i18n::N_("Selecting a channel selects its mixer track, selecting a mixer track selects the channels routed to it"));
    }

    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Move selected up"), keys::label("rack.moveUp"), false, any)) ops::moveChannels(a.doc, sel, -1);
  if (ImGui::MenuItem(i18n::tr("Move selected down"), keys::label("rack.moveDown"), false, any)) ops::moveChannels(a.doc, sel, 1);
  if (ImGui::MenuItem(i18n::tr("Delete selected"), keys::label("rack.delete"), false, any)) menus::deleteChannels(a, sel);
  ImGui::SeparatorText(i18n::tr("All channels"));
  if (ImGui::MenuItem(i18n::tr("Select all"), keys::shownText("Ctrl+A"))) {
    a.selChannels.clear();
    for (const auto& c : s.channels) a.selChannels.insert(c.id);
  }
  if (ImGui::MenuItem(i18n::tr("Select unused channels"))) {
    auto u = ops::unusedChannels(s);
    if (u.empty()) {
      a.notify("Every channel is used in a pattern");
    } else {
      a.selChannels = std::set<ObjectId>(u.begin(), u.end());
      a.selChannel = u.front();
    }
  }
  if (ImGui::BeginMenu(i18n::tr("Sort by"))) {
    if (ImGui::MenuItem(i18n::tr("Name"))) ops::sortChannels(a.doc, ops::ChannelSort::Name);
    if (ImGui::MenuItem(i18n::tr("Colour"))) ops::sortChannels(a.doc, ops::ChannelSort::Color);
    if (ImGui::MenuItem(i18n::tr("Mixer track"))) ops::sortChannels(a.doc, ops::ChannelSort::MixerTrack);
    if (ImGui::MenuItem(i18n::tr("Instrument"))) ops::sortChannels(a.doc, ops::ChannelSort::Instrument);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Unzip all"), keys::label("rack.unzipAll"), false, !a.rack.zipped.empty())) a.rack.zipped.clear();
  if (subMenu(i18n::tr("All channels"), "rkmenu all")) {
    menuparity::rackAllItems(a);  // J-27: audio clip channels
    if (s.pattern(a.curPattern) && ImGui::BeginMenu(i18n::tr("Automation clips in this pattern"))) {  // J-173
      patautoui::listMenu(a, a.curPattern);
      ImGui::EndMenu();
    }
    ImGui::EndMenu();
  }
  ImGui::Separator();
  autoScrollItem(a, true);  // K-4: the step view pages along with the playing step
}

// ---------------------------------------------------------------- patterns ----

void patternContextMenu(App& a, ObjectId id) {
  const Song& s = a.doc.song();
  const Pattern* p = s.pattern(id);
  if (!p) return;
  menuTitle(p->name.c_str());
  // K-77: the Patterns menu's order: create, properties, arrange, delete.
  const int idx = s.patternIndex(id);
  // Edits that add, remove or move patterns run at the start of the next frame (App::later): the
  // playlist's picker draws this menu inside its loop over the song's patterns.
  if (ImGui::MenuItem(i18n::tr("Insert one before"), keys::label("pattern.insert")))
    a.later([&a, id] { a.selectPattern(ops::insertPattern(a.doc, id, ops::nextPatternName(a.doc.song()))); });
  if (ImGui::MenuItem(i18n::tr("Clone"), keys::label("pattern.clone"))) a.later([&a, id] { a.selectPattern(a.doc.clonePattern(id)); });
  notePatternMenuClone((ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f, (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f);
  ImGui::Separator();
  if (ImGui::BeginMenu(i18n::tr("Rename..."))) {
    renameField(p->name, [&a, id](const std::string& n) { a.doc.renamePattern(id, n); });
    ImGui::EndMenu();
  } else {
    devNoteRect("patmenurename");
  }
  if (ImGui::BeginMenu(i18n::tr("Colour"))) {
    uint32_t col;
    if (colorGrid(&col)) ops::setPatternColor(a.doc, id, col);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Random colour"))) ops::setPatternColor(a.doc, id, randomColor());
  if (ImGui::BeginMenu(i18n::tr("Length"))) {
    for (int b : {1, 2, 4, 8, 16}) {
      std::string l = std::to_string(b) + (b == 1 ? " bar" : " bars");
      if (ImGui::MenuItem(l.c_str(), nullptr, p->bars == b)) a.doc.setPatternLength(id, b, p->stepsPerBar);
    }
    ImGui::Separator();
    for (int st : {8, 12, 16, 24, 32}) {
      std::string l = std::to_string(st) + " steps per bar";
      if (ImGui::MenuItem(l.c_str(), nullptr, p->stepsPerBar == st)) a.doc.setPatternLength(id, p->bars, st);
    }
    ImGui::EndMenu();
  }
  meterui::patternMeterMenu(a, id);  // K-179
  if (ImGui::BeginMenu(i18n::tr("Transpose"))) {
    for (int st : {12, 1, -1, -12}) {
      std::string l = (st > 0 ? "+" : "") + std::to_string(st) + (std::abs(st) == 12 ? " (octave)" : " semitone");
      if (ImGui::MenuItem(l.c_str())) ops::transposePattern(a.doc, id, st);
    }
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Split by channel")))
    a.later([&a, id] {
      auto ids = ops::splitPatternByChannel(a.doc, id);
      if (ids.empty())
        a.notify("Nothing to split: the pattern is empty");
      else
        a.notify("Split into " + std::to_string(ids.size()) + " patterns");
    });
  if (ImGui::MenuItem(i18n::tr("Select in playlist"))) {
    a.playlist.selected.clear();
    for (const auto& c : s.playlist)
      if (c.pattern == id) a.playlist.selected.insert(c.id);
  }
  {  // J-173: the pattern's automation clips (an edit replaces the pattern: stop using p then)
    const uint64_t rev = a.doc.revision();
    if (ImGui::BeginMenu(i18n::tr("Automation clips"))) {
      patautoui::listMenu(a, id);
      ImGui::EndMenu();
    }
    if (a.doc.revision() != rev) return;
  }
  if (ImGui::MenuItem(i18n::tr("Move up"), keys::label("pattern.moveUp"), false, idx > 0)) a.later([&a, id, idx] { ops::movePattern(a.doc, id, idx - 1); });
  if (ImGui::MenuItem(i18n::tr("Move down"), keys::label("pattern.moveDown"), false, idx + 1 < static_cast<int>(s.patterns.size())))
    a.later([&a, id, idx] { ops::movePattern(a.doc, id, idx + 1); });
  ImGui::Separator();
  // J-82: the picker's selection when it holds this pattern; a pattern the
  // arrangement uses asks first (as audio and automation sources do).
  const auto& psel = a.playlist.pickerSel;
  std::vector<ObjectId> targets = psel.size() > 1 && psel.count(id) ? std::vector<ObjectId>(psel.begin(), psel.end()) : std::vector<ObjectId>{id};
  char label[96];
  if (targets.size() > 1)
    std::snprintf(label, sizeof label, i18n::tr("Delete %d selected..."), static_cast<int>(targets.size()));
  else
    std::snprintf(label, sizeof label, "%s", i18n::tr("Delete"));
  if (ImGui::MenuItem(label, keys::label("pattern.delete"), false, s.patterns.size() > targets.size()))
    a.later([&a, targets] { requestDeleteSources(a, ClipKind::Pattern, targets); });
  devMenuItem("patmenu delete");
  collabchat::sendToChatMenuItem(a, makePatternAttachment(a.doc.song(), id));
}


// ---------------------------------------------------------------- playlist ----

namespace {

// K-351: Clips' and Smooth's track menus have the channel menu's Clone without notes and Copy to a new
// pattern, for the track. The instrument a track plays: its own (linked) one, else its regions' sound.
const Channel* trackInstrument(const App& a, int track) {
  if (const Channel* c = trackmodes::linkedChannel(a.doc.song(), track)) return c;
  return trackmodes::modeOf(a.doc.song(), track) == TrackMode::Unassigned ? logicplug::trackSound(a, track) : nullptr;
}

// The clip whose pattern's notes and steps for the track's instrument "Copy to a new pattern" takes: a
// selected clip of the track, else the track's first clip of the current pattern, else its first clip
// with a sequence for it. Without one, the current pattern when it has a sequence for it (as the channel
// menu does), placed nowhere. pattern kNoId: none.
struct TrackSource {
  ObjectId clip = kNoId, pattern = kNoId, chan = kNoId;
};
TrackSource trackSequenceSource(const App& a, int track) {
  const Song& s = a.doc.song();
  TrackSource out;
  const Channel* c = trackInstrument(a, track);
  if (!c) return out;
  out.chan = c->id;
  const auto has = [&](ObjectId pid) {
    const Pattern* p = s.pattern(pid);
    return p && ops::channelHasSequence(*p, out.chan);
  };
  const auto take = [&](const Clip& k) {
    out.clip = k.id, out.pattern = k.pattern;
    return out;
  };
  // clips-audit (F4): from Clips' clip grid, the grid's clips only (the arrangement's lie out of sight there)
  const bool gridOnly = livelook::active(a) && livelook::gridView(a);
  const auto inView = [&](const Clip& k) { return !gridOnly || !livelook::arrangementClip(a, k); };
  for (ObjectId id : a.playlist.selected)
    if (const Clip* k = s.clip(id); k && k->track == track && k->kind == ClipKind::Pattern && has(k->pattern) && inView(*k)) return take(*k);
  const Clip *first = nullptr, *current = nullptr;
  for (const Clip& k : s.playlist)
    if (k.track == track && k.kind == ClipKind::Pattern && has(k.pattern) && inView(k)) {
      if (k.pattern == a.curPattern && (!current || k.start < current->start)) current = &k;
      if (!first || k.start < first->start) first = &k;
    }
  if (current) return take(*current);
  if (first) return take(*first);
  if (has(a.curPattern)) out.pattern = a.curPattern;
  return out;
}

// Duplicate without notes: the selected tracks (or `track`) copied with their instruments, mixer tracks
// and settings and no clips, one undo step. A free track (regions of an instrument it does not own) gets
// a track of its own playing a copy of that instrument, as Smooth's New track with the same settings.
void duplicateTracksWithoutNotesImpl(App& a, int track) {
  std::vector<int> sel = playlistTrackSelection(a, track);
  if (sel.empty()) sel = {track};
  const Song& s = a.doc.song();
  if (sel.size() == 1 && trackmodes::modeOf(s, sel[0]) == TrackMode::Unassigned && !trackmodes::isGroupTrack(s, sel[0])) {
    a.later([&a, t = sel[0]] {
      if (logicplug::newTrackSameSettings(a, t, false) < 0) a.notify(i18n::tr("There is no room for more tracks."));
    });
    return;
  }
  if (livelook::active(a)) return livelook::duplicateTracks(a, track, false);
  a.later([&a, sel] {
    std::string why;
    const int t = trackmodes::duplicateTracks(a.doc, sel, &why, false);
    if (t < 0) return a.notify(i18n::tr(why.empty() ? "Select the tracks to duplicate" : why.c_str()));
    a.playlist.trackSel = {t};
  });
}

// Both rows, with their dev rects (trmenu dupempty, trmenu newpattern).
void trackNotesRows(App& a, int track, bool room) {
  if (ImGui::MenuItem(i18n::tr("Duplicate without notes"), nullptr, false, room)) menus::trackDuplicateWithoutNotes(a, track);
  devMenuItem("trmenu dupempty");
  ui::Hint("A copy of the track with its instrument, effects and settings, and no clips or notes");
  // clips-audit (F4): Clips has clips, not patterns
  const bool clipsWords = livelook::active(a);
  if (ImGui::MenuItem(clipsWords ? i18n::tr("Copy to a new clip") : i18n::tr("Copy to a new pattern"), nullptr, false,
                      menus::trackCanCopyToNewPattern(a, track)))
    menus::trackCopyToNewPattern(a, track);
  devMenuItem("trmenu newpattern");
  ui::Hint(clipsWords ? "A new clip holding just this track's notes from its clip, in the slot under it"
                      : "A new pattern holding just this track's notes and steps from its clip, placed on the track where that clip is");
}

}  // namespace

namespace menus {
void trackDuplicateWithoutNotes(App& a, int track) { duplicateTracksWithoutNotesImpl(a, track); }
bool trackCanCopyToNewPattern(const App& a, int track) { return trackSequenceSource(a, track).pattern != kNoId; }
void trackCopyToNewPattern(App& a, int track) {
  const TrackSource src = trackSequenceSource(a, track);
  if (src.pattern == kNoId) return;
  // User 2026-11-21: the original clip stays where it was; the new pattern's clip lies on it, at its
  // place. In Clips a clip of the clip grid gets the slot under it instead (a slot holds one clip).
  const bool ownSlot = livelook::active(a);
  a.later([&a, src, ownSlot] {
    ObjectId placed = kNoId;
    const ObjectId np = src.clip != kNoId ? ops::channelToNewPatternClip(a.doc, src.clip, src.chan, false, &placed, ownSlot)
                                          : ops::channelsToNewPattern(a.doc, src.pattern, {src.chan}, false);
    if (np == kNoId) return;
    a.selectPattern(np);
    if (placed != kNoId) a.playlist.selected = {placed};
    if (const Pattern* p = a.doc.song().pattern(np))
      a.notify(std::string(ownSlot ? i18n::tr("Copied to a new clip:") : i18n::tr("Copied to a new pattern:")) + " " + p->name);
  });
}
}  // namespace menus

void playlistTrackMenu(App& a, int track) {
  const Song& s = a.doc.song();
  int n = static_cast<int>(s.tracks.size());
  if (track < 0 || track >= n) return;
  const PlaylistTrack& t = s.tracks[static_cast<size_t>(track)];
  // Each row (or run of rows) once; the two orders below place them. Edits that replace the song's
  // tracks run at the start of the next frame (App::later): the rest of this menu still reads the track.
  const auto insertAbove = [&] {
    if (ImGui::MenuItem(i18n::tr("Insert one above"), nullptr, false, n < kMaxPlaylistTracks)) a.later([&a, track] { ops::insertPlaylistTrack(a.doc, track); });
  };
  const auto cloneTrack = [&] {
    if (ImGui::MenuItem(i18n::tr("Clone"), nullptr, false, n < kMaxPlaylistTracks)) a.later([&a, track] { ops::clonePlaylistTrack(a.doc, track); });
  };
  const auto add8 = [&] {
    if (ImGui::MenuItem(i18n::tr("Add 8 tracks"), nullptr, false, n + 8 <= kMaxPlaylistTracks))
      a.later([&a, n] {
        if (livelook::active(a)) trackmodes::addUsedTrack(a.doc, 8);  // K-112c: Clips lists the tracks in use; these come after them
        else a.doc.setPlaylistTrackCount(n + 8);
      });
  };
  const auto newInstrument = [&] {
    // K-112b: the Tracks layout's header menu offers a new instrument track with the new tracks.
    if (layoutui::active() == layout::Preset::Logic && layoutui::shellBuilt(a, layout::Preset::Logic) && ImGui::BeginMenu(i18n::tr("New instrument track"))) {
      addChannelMenu(a);
      ImGui::EndMenu();
    }
  };
  const auto renameRow = [&] {
    if (livelook::active(a)) {  // checkpoint 49: a command, as the reference's (the title takes the typing)
      if (ImGui::MenuItem(i18n::tr("Rename"), keys::label("edit.rename"))) livelook::renameTrack(a, track);
      return;
    }
    if (layoutui::active() == layout::Preset::Logic) {
      if (ImGui::MenuItem(i18n::tr("Rename track..."), keys::label("edit.rename")))
        openPrompt("Rename track", t.name, [&a, track](const std::string& nm) {
          trackmodes::renameTrack(a.doc, track, nm);  // N52-06
        });
      return;
    }
    if (ImGui::BeginMenu(i18n::tr("Rename..."))) {
      renameField(t.name, [&a, track](const std::string& nm) {
        trackmodes::renameTrack(a.doc, track, nm);  // N52-06
      });
      ImGui::EndMenu();
    }
  };
  const auto colourRow = [&] {
    if (ImGui::BeginMenu(i18n::tr("Colour"))) {
      uint32_t col;
      if (colorGrid(&col)) a.doc.editPlaylistTrack(track, "change track colour", [&](PlaylistTrack& x) { x.color = col; });
      ImGui::EndMenu();
    }
  };
  const auto propertiesRow = [&] {
    if (subMenu(i18n::tr("Properties"), "trmenu properties")) {
      if (ImGui::MenuItem(i18n::tr("Random colour"))) {
        uint32_t col = randomColor();
        a.doc.editPlaylistTrack(track, "change track colour", [&](PlaylistTrack& x) { x.color = col; });
      }
      if (ImGui::BeginMenu(i18n::tr("Icon"))) {  // J-211: the mixer's icon set (FL number follows, see trackicon::exportFl)
        int ic = t.icon;
        if (trackicons::picker(t.icon, &ic))
          a.doc.editPlaylistTrack(track, "change track icon", [ic](PlaylistTrack& x) { x.icon = ic, x.flIcon = trackicon::toFl(ic); });
        ImGui::EndMenu();
      }
      if (ImGui::MenuItem(i18n::tr("Name after its first clip"))) {
        const Clip* first = nullptr;
        for (const auto& c : s.playlist)
          if (c.track == track && (!first || c.start < first->start)) first = &c;
        if (first)
          if (const Pattern* p = s.pattern(first->pattern)) {
            std::string nm = p->name;
            a.doc.editPlaylistTrack(track, "auto name track", [&](PlaylistTrack& x) { x.name = nm; });
          }
      }
      if (ImGui::BeginMenu(i18n::tr("Size"))) {
        for (int pct : {33, 50, 100, 150, 200}) {
          const float h = pct / 100.0f;
          if (ImGui::MenuItem((std::to_string(pct) + "%").c_str(), nullptr, std::fabs(t.height - h) < 0.02f))
            a.later([&a, track, h] { ops::setTrackHeights(a.doc, {track}, h); });
        }
        ImGui::Separator();
        if (ImGui::MenuItem(i18n::tr("Give every track this size"))) {
          std::vector<int> all;
          for (int k = 0; k < n; ++k) all.push_back(k);
          a.later([&a, all, h = t.height] { ops::setTrackHeights(a.doc, all, h); });
        }
        ImGui::EndMenu();
      }
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Reset name, colour and icon")))
        a.doc.editPlaylistTrack(track, "reset track", [](PlaylistTrack& x) {
          PlaylistTrack k;  // the track mode stays (it is changed in its own menu)
          k.mode = x.mode, k.mixer = x.mixer, k.channel = x.channel;
          x = k;
        });
      ImGui::EndMenu();
    }
  };
  const auto muteLock = [&] {
    if (ImGui::MenuItem(i18n::tr("Mute"), layoutui::active() == layout::Preset::Logic ? keys::label("track.mute") : nullptr, t.muted))  // R05-18
      a.doc.editPlaylistTrack(track, "mute playlist track", [](PlaylistTrack& x) { x.muted = !x.muted; });
    if (ImGui::MenuItem(i18n::tr("Lock"), nullptr, t.locked)) ops::setTrackLocked(a.doc, track, !t.locked);
  };
  const auto freezeRows = [&] {
    freezeui::trackMenuItems(a, track);  // K-87: the linked channel or mixer track
  };
  const auto liveSettings = [&] {
    // N45-09: in Clips the old layout name never shows: these are the track's launch settings there.
    if (ImGui::BeginMenu(livelook::active(a) ? i18n::tr("Launch settings") : i18n::tr("Live settings"))) {
      liveTrackMenu(a, track);
      ImGui::EndMenu();
    }
  };
  const auto groupRow = [&] {
    if (subMenu(i18n::tr("Group"), "trmenu group")) {  // K-158: the whole group section
      for (int k = 1; k <= 16 && track + k < n; ++k) {
        std::string label = "Hold the next " + std::to_string(k) + (k == 1 ? " track" : " tracks");
        if (ImGui::MenuItem(label.c_str(), nullptr, t.groupSize == k))
          a.doc.editPlaylistTrack(track, "group playlist tracks", [k](PlaylistTrack& x) { x.groupSize = k; });
      }
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Group with the track above"), nullptr, false, track > 0)) {
        int above = track - 1;  // the nearest group head above that can reach this track, else the track right above
        for (int k = track - 1; k >= 0; --k)
          if (s.tracks[static_cast<size_t>(k)].groupSize > 0) {
            above = k;
            break;
          }
        const int need = track - above;
        a.doc.editPlaylistTrack(above, "group playlist tracks", [need](PlaylistTrack& x) { x.groupSize = std::max(x.groupSize, need); });
      }
      {  // J-28 (operations: J-27)
        const bool grouped = ops::trackGroupOf(s, track).first >= 0;
        if (ImGui::MenuItem(i18n::tr("Auto colour group"), nullptr, false, grouped)) ops::autoColorTrackGroup(a.doc, track);
        if (ImGui::MenuItem(i18n::tr("Collapse grouped tracks"), nullptr, false, grouped)) {
          const int head = ops::trackGroupOf(s, track).first;
          a.doc.editPlaylistTrack(head, "fold track group", [](PlaylistTrack& x) { x.folded = !x.folded; });
        }
      }
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Fold"), nullptr, t.folded, t.groupSize > 0))
        a.doc.editPlaylistTrack(track, "fold track group", [](PlaylistTrack& x) { x.folded = !x.folded; });
      if (ImGui::MenuItem(i18n::tr("Ungroup"), nullptr, false, t.groupSize > 0))
        a.doc.editPlaylistTrack(track, "ungroup playlist tracks", [](PlaylistTrack& x) { x.groupSize = 0, x.folded = false; });
      ImGui::EndMenu();
    }
  };
  const auto modeRows = [&] {
    trackui::trackMenuItems(a, track);  // PL-08: track mode, input, arm, monitoring (a section of its own when set)
  };
  const auto selectClips = [&] {
    if (ImGui::MenuItem(regionWord("Select all clips on track"))) {
      a.playlist.selected.clear();
      for (const auto& c : s.playlist)
        if (c.track == track) a.playlist.selected.insert(c.id);
    }
  };
  const auto clipsRow = [&] {
    if (subMenu(regionWord("Clips"), "trmenu clips")) {  // K-158: the rest of the clips section
      const Pattern* cur = s.pattern(a.curPattern);
      const std::string send = cur ? "Send \"" + cur->name + "\" clips here" : std::string("Send pattern clips here");
      if (ImGui::MenuItem(send.c_str(), nullptr, false, cur != nullptr)) {
        const int n2 = ops::sendPatternClipsToTrack(a.doc, a.curPattern, track);
        if (n2 == 0) a.notify("No clips of this pattern to move");
      }
      if (ImGui::MenuItem(regionWord("Merge pattern clips"))) {
        ObjectId nc = ops::mergeTrackPatternClips(a.doc, track);
        if (nc) a.playlist.selected = {nc};
        else a.notify("Merging needs at least two pattern clips on the track");
      }
      if (ImGui::MenuItem(regionWord("Mute all clips"))) ops::muteTrackClips(a.doc, track, true);
      if (ImGui::MenuItem(regionWord("Unmute all clips"))) ops::muteTrackClips(a.doc, track, false);
      ImGui::EndMenu();
    }
  };
  const auto moveRows = [&] {
    {  // GitHub #46: the selected tracks move together (a group header brings its group)
      const std::vector<int> sel = playlistTrackSelection(a, track);
      const std::set<int> moving = trackorder::withGroups(s, sel);
      const bool up = !moving.empty() && *moving.begin() > 0, down = !moving.empty() && *moving.rbegin() + 1 < n;
      if (ImGui::MenuItem(i18n::tr("Move up"), keys::label("playlist.moveTrackUp"), false, up)) a.later([&a, sel] { stepPlaylistSelection(a, sel, -1); });
      devMenuItem("trmenu moveup");
      if (ImGui::MenuItem(i18n::tr("Move down"), keys::label("playlist.moveTrackDown"), false, down)) a.later([&a, sel] { stepPlaylistSelection(a, sel, 1); });
      devMenuItem("trmenu movedown");
    }
  };
  const auto deleteClips = [&] {
    if (ImGui::MenuItem(regionWord("Delete all clips on track"))) ops::clearPlaylistTrack(a.doc, track);
  };
  const auto deleteTrack = [&] {
    const std::vector<int> sel = playlistTrackSelection(a, track);
    const std::string lbl = sel.size() > 1
                                ? std::string(i18n::tr("Delete")) + " " + std::to_string(sel.size()) + " " + i18n::tr("tracks") + "###deltr"
                                : std::string(i18n::tr("Delete track"));
    if (ImGui::MenuItem(lbl.c_str(), nullptr, false, n > 1)) a.later([&a, sel] {  // R04-13, R06-06, K-425
        auto run = [&a, sel] {
          const bool lg = logicplug::active(a);
          a.doc.beginGroup(sel.size() > 1 ? "delete tracks" : "delete track");
          for (auto it = sel.rbegin(); it != sel.rend(); ++it) {
            if (a.doc.song().tracks.size() <= 1) break;
            if (lg) logicplug::deleteTrack(a, *it);
            else ops::deletePlaylistTrack(a.doc, *it, false);
          }
          a.doc.endGroup();
          const int rem = static_cast<int>(a.doc.song().tracks.size());
          a.playlist.trackSel.clear();
          if (rem > 0 && !sel.empty()) a.playlist.trackSel.insert(std::min(*std::min_element(sel.begin(), sel.end()), rem - 1));
        };
        if (sel.size() > 1) {
          a.confirm = {};
          a.confirm.open = true;
          a.confirm.title = std::string(i18n::tr("Delete ")) + std::to_string(sel.size()) + " " + i18n::tr("tracks") + "?";
          a.confirm.subtitle = i18n::tr("Their clips and unused instruments are removed. Undo brings them back.");
          a.confirm.okLabel = i18n::N_("Delete");
          a.confirm.action = std::move(run);
        } else {
          run();
        }
      });
    devMenuItem("trmenu delete");
  };
  if (livelook::active(a)) {
    // K-112 (Live): the object menu skeleton: edit (duplicate, delete), rename, freeze, insert and
    // group, the track's content, playback, order, its look last. No title row.
    // C47: the reference's track menu: Duplicate (a copy right after it), and the new audio, MIDI and
    // return tracks, which go right after this track (MAP.md 2.9), in place of Studio's insert rows.
    // N48-18: only the reference's rows: edit, rename, freeze, the new tracks, the colours. Launch
    // settings live in the clip view, mute in the track's activator, the order in a drag.
    // Checkpoint 52 (N51-03, N51-07): a group brings its tracks; the selected tracks together; Cmd+D, Delete.
    if (ImGui::MenuItem(i18n::tr("Duplicate"), keys::label("playlist.duplicate"), false, n < kMaxPlaylistTracks)) livelook::duplicateTracks(a, track);
    trackNotesRows(a, track, n < kMaxPlaylistTracks);  // K-351
    if (ImGui::MenuItem(i18n::tr("Delete"), keys::label("playlist.delete"), false, trackmodes::usedTrackCount(s) > 1)) livelook::deleteTracks(a, track);
    devMenuItem("trmenu delete");
    ImGui::Separator();
    renameRow();
    ImGui::Separator();
    const float beforeFreeze = ImGui::GetCursorPosY();
    freezeui::trackMenuItems(a, track, true);
    if (ImGui::GetCursorPosY() > beforeFreeze) ImGui::Separator();  // a track without a freezable unit has none
    // Checkpoint 51: grouping, as the reference's track menu (Cmd+G, Cmd+Shift+G).
    if (ImGui::MenuItem(i18n::tr("Group tracks"), keys::label("track.group"))) livelook::groupTracks(a, track);
    if (trackmodes::isGroupTrack(a.doc.song(), track))  // N52-07: on the group track only, as the reference
      if (ImGui::MenuItem(i18n::tr("Ungroup tracks"), keys::label("track.ungroup"))) livelook::ungroupTracks(a, track);
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("New audio track"), keys::label("track.newAudio"), false, n < kMaxPlaylistTracks))
      a.later([&a, track] { livelook::newTrackAfter(a, true, track); });
    if (ImGui::MenuItem(i18n::tr("New MIDI track"), keys::label("track.newMidi"), false, n < kMaxPlaylistTracks))
      a.later([&a, track] { livelook::newTrackAfter(a, false, track); });
    if (ImGui::MenuItem(i18n::tr("New return track"), keys::label("track.newReturn")))
      a.later([&a] { a.doc.editSong("new return track", [](Song& x) { trackmodes::addReturnTrack(x, "Return"); }); });
    ImGui::Separator();
    {  // K-452: Studio's lock and order rows, in Clips' words (the clip grid's tracks are columns)
      if (ImGui::MenuItem(i18n::tr("Lock"), nullptr, t.locked)) ops::setTrackLocked(a.doc, track, !t.locked);
      devMenuItem("trmenu lock");
      const std::vector<int> sel = playlistTrackSelection(a, track);
      const std::set<int> moving = trackorder::withGroups(s, sel);
      const bool up = !moving.empty() && *moving.begin() > 0, down = !moving.empty() && *moving.rbegin() + 1 < n;
      const bool cols = livelook::gridView(a);
      // clips-audit (F8): Alt+Up / Alt+Down move the arrangement's rows; the grid's columns have no key of their own
      if (ImGui::MenuItem(cols ? i18n::tr("Move left") : i18n::tr("Move up"), cols ? nullptr : keys::label("playlist.moveTrackUp"), false, up))
        a.later([&a, sel] { stepPlaylistSelection(a, sel, -1); });
      devMenuItem("trmenu moveup");
      if (ImGui::MenuItem(cols ? i18n::tr("Move right") : i18n::tr("Move down"), cols ? nullptr : keys::label("playlist.moveTrackDown"), false, down))
        a.later([&a, sel] { stepPlaylistSelection(a, sel, 1); });
      devMenuItem("trmenu movedown");
    }
    ImGui::Separator();
    {  // the colour palette in the menu itself, as the reference's
      uint32_t col;
      if (colorGrid(&col)) {
        a.doc.editPlaylistTrack(track, "change track colour", [&](PlaylistTrack& x) { x.color = col; });
        ImGui::CloseCurrentPopup();
      }
    }
    (void)groupRow, (void)selectClips, (void)clipsRow, (void)deleteClips, (void)muteLock, (void)liveSettings, (void)modeRows, (void)moveRows,
        (void)propertiesRow, (void)colourRow, (void)freezeRows, (void)deleteTrack;
    return;
  }
  if (logicplug::active(a)) {
    // R01-16: the Tracks layout groups the header menu as the reference's does (022): new tracks
    // first, then rename and delete, the stack (group), colour and icon, the track's state, its
    // regions and its place. No title row.
    if (ImGui::MenuItem(i18n::tr("New tracks..."), keys::label("track.newTracks"), false, n < kMaxPlaylistTracks)) newtracks::open();
    if (ImGui::MenuItem(i18n::tr("New track with the same settings"), keys::label("track.duplicate"), false, n < kMaxPlaylistTracks))
      a.later([&a, track] { logicplug::newTrackSameSettings(a, track, false); });  // R02-14
    if (ImGui::MenuItem(i18n::tr("New track with the same settings and content"), nullptr, false, n < kMaxPlaylistTracks))
      a.later([&a, track] { logicplug::newTrackSameSettings(a, track, true); });
    trackNotesRows(a, track, n < kMaxPlaylistTracks);  // K-351
    newInstrument();
    ImGui::Separator();
    renameRow();
    deleteTrack();
    deleteClips();
    ImGui::Separator();
    groupRow();
    ImGui::Separator();
    colourRow();
    propertiesRow();
    ImGui::Separator();
    muteLock();
    freezeRows();
    modeRows();
    ImGui::Separator();
    selectClips();
    clipsRow();
    ImGui::Separator();
    moveRows();
    return;
  }
  menuTitle(playlistTrackName(s, static_cast<size_t>(track)).c_str());
  // K-77: create, properties, playback and mode, groups, the track's clips, arrange, removals last.
  insertAbove();
  cloneTrack();
  add8();
  newInstrument();
  ImGui::Separator();
  // K-158: the most used rows of each section here, the rest in a submenu named after the section.
  renameRow();
  colourRow();
  propertiesRow();
  ImGui::Separator();
  muteLock();
  freezeRows();  // K-87: the linked channel or mixer track
  liveSettings();
  groupRow();
  modeRows();  // PL-08: track mode, input, arm, monitoring (a section of its own when set)
  ImGui::Separator();
  selectClips();
  clipsRow();
  ImGui::Separator();
  moveRows();
  ImGui::Separator();
  deleteClips();
  deleteTrack();
}

namespace {
// K-112b: the Tracks layout groups the region menu as its own does (ref 229, MAP.md 2.3): the
// direct actions first, then one submenu per kind of edit, Delete last. The same items as the
// menu below. An item that edits the song closes its submenu and returns at once.
void clipContextMenuTracks(App& a, ObjectId clip, const std::function<void()>& beforeDelete) {
  const Song& s = a.doc.song();
  const Clip* c = s.clip(clip);
  if (!c) return;
  std::set<ObjectId> sel = a.playlist.selected;
  if (!sel.count(clip)) sel = {clip};
  // (The arrangement's rows above this menu lead it with Mute and Loop, as the reference's does.)
  if (c->kind != ClipKind::Pattern) {  // audio and automation regions: edit, then delete
    if (c->kind == ClipKind::Audio)
      if (const Channel* ch = s.channel(c->source); ch && ImGui::MenuItem(i18n::tr("Edit audio"), nullptr, false, !ch->plugin.data.empty())) {
        a.settings.set("ui.loupePinned", true);  // the audio editor in the lower pane
        layoutui::setRegionVisible(a, "logic.lower", true);
        a.showPiano = a.showRack = a.showMixer = false;  // in place of the piano roll the pane opens with
        packs::openAudioEditor(a, ch->plugin.data, ch->id, clip);
      }
    if (c->kind == ClipKind::Automation && ImGui::MenuItem(i18n::tr("Edit automation"))) openAutomationEditor(a, c->source, c->id);
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Delete"), keys::label("playlist.delete"))) {
      ops::removeClips(a.doc, sel);
      a.playlist.selected.clear();
    }
    return;
  }
  const Pattern* p = s.pattern(c->pattern);
  if (!p) return;
  ImGui::Separator();
  if (ImGui::MenuItem(regionWord("Edit pattern"))) {
    a.selectPattern(p->id);
    a.showPiano = true;
    a.focusWindow = "Piano roll";
  }
  ImGui::Separator();
  bool done = false;
  if (ImGui::BeginMenu(i18n::tr("Edit"))) {
    if (ImGui::MenuItem(i18n::tr("Duplicate"), keys::label("playlist.duplicate"))) {
      auto ids = ops::duplicateClips(a.doc, sel);
      a.playlist.selected = std::set<ObjectId>(ids.begin(), ids.end());
      done = true;
    }
    if (!done && ImGui::MenuItem(i18n::tr("Make unique"))) {
      ObjectId np = ops::makeClipUnique(a.doc, clip);
      if (np) a.selectPattern(np);
      done = true;
    }
    ImGui::EndMenu();
  }
  if (done) return;
  if (ImGui::BeginMenu(i18n::tr("Select"))) {
    if (ImGui::MenuItem(i18n::tr("Select all clips of this pattern"))) a.playlist.selected = ops::clipsOfSameSource(s, clip);
    ImGui::EndMenu();
  }
  const uint64_t rev0 = a.doc.revision();
  if (ImGui::BeginMenu(i18n::tr("Name and colour"))) {
    if (ImGui::BeginMenu(i18n::tr("Rename pattern..."))) {
      ObjectId pid = p->id;
      renameField(p->name, [&a, pid](const std::string& n) { a.doc.renamePattern(pid, n); });
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(i18n::tr("Pattern colour"))) {
      uint32_t col;
      if (colorGrid(&col)) ops::setPatternColor(a.doc, p->id, col);
      ImGui::EndMenu();
    }
    ImGui::EndMenu();
  }
  if (a.doc.revision() != rev0) return;  // a rename or colour replaced the song
  ImGui::Separator();
  const Tick patLen = s.patternContentLength(*p), len = s.clipLength(*c);
  if (ImGui::BeginMenu(i18n::tr("Trim"))) {
    if (ImGui::MenuItem(i18n::tr("Fit length to pattern"), nullptr, false, c->length != 0)) {
      a.doc.setClipLength(clip, 0);
      done = true;
    }
    ImGui::EndMenu();
  }
  if (done) return;
  if (ImGui::BeginMenu(i18n::tr("Split"))) {
    const uint64_t rev = a.doc.revision();
    const Tick pos = static_cast<Tick>(a.engine.position());
    if (ImGui::MenuItem(i18n::tr("Split at pattern repeats"), nullptr, false, patLen > 0 && (len > patLen || clipRepeats(s, *c)))) {
      ops::chopClip(a.doc, clip, patLen);
    } else if (ImGui::MenuItem(i18n::tr("Slice at the song position"), nullptr, false, pos > c->start && pos < c->start + len)) {
      ops::sliceClip(a.doc, clip, pos);
    } else if (ImGui::MenuItem(i18n::tr("Split by channel"))) {
      auto ids = ops::splitClipByChannel(a.doc, clip);
      a.notify(ids.empty() ? std::string("Nothing to split") : "Split into " + std::to_string(ids.size()) + " clips");
    } else {
      ImGui::Separator();
      chopui::clipMenu(a, clip);  // slice at the grid / into parts / at note starts, stutter presets
    }
    done = a.doc.revision() != rev || !a.doc.song().clip(clip);
    ImGui::EndMenu();
  }
  if (done) return;
  if (ImGui::BeginMenu(i18n::tr("Join"))) {
    if (ImGui::MenuItem(i18n::tr("Merge selected clips"), keys::label("playlist.merge"), false, sel.size() >= 2)) {
      ObjectId nc = ops::mergeClips(a.doc, sel);
      if (nc) a.playlist.selected = {nc};
      done = true;
    }
    ImGui::EndMenu();
  }
  if (done) return;
  if (ImGui::BeginMenu(i18n::tr("Render"))) {  // K-250 / K-251: the region (each selected region) to audio or a file
    done = cliprenderui::menuItems(a, clip);
    if (!done && c->kind == ClipKind::Pattern) {
      ImGui::Separator();
      done = renderui::clipMenu(a, clip);  // K-254: to a slicer, a one-shot, Loupe...
    }
    ImGui::EndMenu();
  }
  if (done) return;
  if (beforeDelete) beforeDelete();  // K-456: the clip's Stage rows (they start with their own separator)
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Delete"), keys::label("playlist.delete"))) {
    ops::removeClips(a.doc, sel);
    a.playlist.selected.clear();
  }
  collabchat::sendToChatMenuItem(a, makeClipAttachment(a.doc.song(), clip));
}
}  // namespace

void clipContextMenu(App& a, ObjectId clip) { clipContextMenu(a, clip, {}); }

bool gClipMenuFromSlot = false;
void clipContextMenu(App& a, ObjectId clip, const std::function<bool()>& clipRows, const std::function<void()>& beforeDelete) {
  if (logicplug::active(a)) return clipContextMenuTracks(a, clip, beforeDelete);
  const Song& s = a.doc.song();
  const Clip* c = s.clip(clip);
  if (!c) return;
  const Pattern* p = s.pattern(c->pattern);
  if (!p) return;
  // An item that edits the song returns true and the menu stops: `s`, `c` and `p` point into the
  // song it replaced. Each row once; the two orders below place them.
  std::set<ObjectId> sel = a.playlist.selected;
  if (!sel.count(clip)) sel = {clip};
  const Tick patLen = s.patternContentLength(*p), len = s.clipLength(*c);
  const auto editPattern = [&]() -> bool {
    if (ImGui::MenuItem(regionWord("Edit pattern"))) {
      a.selectPattern(p->id);
      a.showPiano = true;
      a.focusWindow = "Piano roll";
    }
    return false;
  };
  const auto duplicate = [&]() -> bool {
    if (ImGui::MenuItem(i18n::tr("Duplicate"), keys::shownText("Ctrl+B"))) {
      auto ids = ops::duplicateClips(a.doc, sel);
      a.playlist.selected = std::set<ObjectId>(ids.begin(), ids.end());
      return true;
    }
    return false;
  };
  const auto makeUnique = [&]() -> bool {
    if (ImGui::MenuItem(i18n::tr("Make unique"))) {
      ObjectId np = ops::makeClipUnique(a.doc, clip);
      if (np) a.selectPattern(np);
      return true;  // the edit replaced the song: `s`, `c` and `p` point into the old one
    }
    return false;
  };
  const auto splitRepeats = [&]() -> bool {
    if (ImGui::MenuItem(i18n::tr("Split at pattern repeats"), nullptr, false, patLen > 0 && (len > patLen || clipRepeats(s, *c)))) {
      ops::chopClip(a.doc, clip, patLen);  // Q-1: at the loop points
      return true;
    }
    return false;
  };
  const auto sliceHere = [&]() -> bool {
    {
      const Tick pos = static_cast<Tick>(a.engine.position());
      if (ImGui::MenuItem(i18n::tr("Slice at the song position"), nullptr, false, pos > c->start && pos < c->start + len)) {
        ops::sliceClip(a.doc, clip, pos);
        return true;
      }
    }
    return false;
  };
  const auto chopRows = [&]() -> bool {
    {
      const uint64_t rev = a.doc.revision();
      chopui::clipMenu(a, clip);  // PL-13: slice at the grid / into parts / at note starts, stutter presets
      if (a.doc.revision() != rev || !a.doc.song().clip(clip)) return true;  // a chop may have replaced the song
    }
    return false;
  };
  const auto splitChannels = [&]() -> bool {
    if (ImGui::MenuItem(i18n::tr("Split by channel"))) {
      auto ids = ops::splitClipByChannel(a.doc, clip);
      a.notify(ids.empty() ? std::string("Nothing to split") : "Split into " + std::to_string(ids.size()) + " clips");
      return true;
    }
    return false;
  };
  const auto mergeSel = [&]() -> bool {
    if (ImGui::MenuItem(i18n::tr("Merge selected clips"), keys::label("playlist.merge"), false, sel.size() >= 2)) {
      ObjectId nc = ops::mergeClips(a.doc, sel);
      if (nc) a.playlist.selected = {nc};
      return true;
    }
    return false;
  };
  const auto fitLength = [&]() -> bool {
    if (ImGui::MenuItem(i18n::tr("Fit length to pattern"), nullptr, false, c->length != 0)) {
      a.doc.setClipLength(clip, 0);
      return true;
    }
    return false;
  };
  const auto renamePattern = [&]() -> bool {
    if (ImGui::BeginMenu(i18n::tr("Rename pattern..."))) {
      ObjectId pid = p->id;
      renameField(p->name, [&a, pid](const std::string& n) { a.doc.renamePattern(pid, n); });
      ImGui::EndMenu();
    }
    return false;
  };
  const auto patternColour = [&]() -> bool {
    if (ImGui::BeginMenu(i18n::tr("Pattern colour"))) {
      uint32_t col;
      if (colorGrid(&col)) ops::setPatternColor(a.doc, p->id, col);
      ImGui::EndMenu();
    }
    return false;
  };
  const auto selectSame = [&]() -> bool {
    if (ImGui::MenuItem(i18n::tr("Select all clips of this pattern"))) a.playlist.selected = ops::clipsOfSameSource(s, clip);
    return false;
  };
  const auto deleteClips = [&]() -> bool {
    if (ImGui::MenuItem(i18n::tr("Delete"), "Del")) {
      a.doc.beginGroup("delete clips");
      logicplug::keepTrackSounds(a, std::set<ObjectId>(sel.begin(), sel.end()));  // R08-07
      ops::removeClips(a.doc, sel);
      a.doc.endGroup();
      a.playlist.selected.clear();
      return true;
    }
    return false;
  };
  if (livelook::active(a)) {
    // K-112 (Live): the object menu skeleton. N46-08: one Cut, Copy, Paste, Duplicate, Delete block
    // with the Clips keys (a grid slot's menu has its own, so none here), then Rename and the colour,
    // the clip's own rows (from the caller: mute, loop, launch), crop (fit), cut up. Studio's pattern
    // rows (edit, make unique, select the same) are not the reference's. No title row.
    const uint64_t rev = a.doc.revision();
    if (!gClipMenuFromSlot) {
      if (ImGui::MenuItem(i18n::tr("Cut"))) {
        a.playlist.selected = sel;
        editCut(a);
        return;
      }
      if (ImGui::MenuItem(i18n::tr("Copy"), keys::label("playlist.copy"))) {
        a.playlist.selected = sel;
        editCopy(a);
      }
      if (ImGui::MenuItem(i18n::tr("Paste"), keys::label("playlist.paste"), false, canPaste(a))) {
        editPaste(a);
        return;
      }
      if (ImGui::MenuItem(i18n::tr("Duplicate"), keys::label("playlist.duplicate"))) {
        auto ids = ops::duplicateClips(a.doc, sel);
        a.playlist.selected = std::set<ObjectId>(ids.begin(), ids.end());
        return;
      }
      if (ImGui::MenuItem(i18n::tr("Delete"), keys::label("playlist.delete"))) {
        ops::removeClips(a.doc, sel);
        a.playlist.selected.clear();
        return;
      }
      ImGui::Separator();
    }
    // N47-12: Rename is a command (the clip band's Name field takes the typing, as the reference renames
    // in place), not a submenu; then the colour, the clip's own rows, Crop, Consolidate, Split.
    if (ImGui::MenuItem(i18n::tr("Rename"), keys::label("edit.rename"))) {
      a.playlist.selected = {clip};
      livelook::renameClip(a, clip);
      return;
    }
    if (ImGui::BeginMenu(i18n::tr("Colour"))) {
      uint32_t col;
      if (colorGrid(&col)) ops::setPatternColor(a.doc, p->id, col);
      ImGui::EndMenu();
    }
    if (clipRows && (clipRows() || a.doc.revision() != rev || !a.doc.song().clip(clip))) return;
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Crop clip"), nullptr, false, c->length != 0 && c->length != patLen)) {
      a.doc.setClipLength(clip, 0);  // the clip as long as its notes' loop
      return;
    }
    if (ImGui::MenuItem(i18n::tr("Consolidate"), keys::label("playlist.merge"), false, sel.size() >= 2)) {
      if (const ObjectId nc = ops::mergeClips(a.doc, sel)) a.playlist.selected = {nc};
      return;
    }
    {
      const Tick pos = static_cast<Tick>(a.engine.position());
      if (ImGui::MenuItem(i18n::tr("Split"), keys::label("playlist.splitAtSongPos"), false, pos > c->start && pos < c->start + len)) {
        ops::sliceClip(a.doc, clip, pos);
        return;
      }
    }
    ImGui::Separator();
    if (!cliprenderui::menuItems(a, clip)) renderui::clipMenu(a, clip);  // K-250 / K-251, K-254
    collabchat::sendToChatMenuItem(a, makeClipAttachment(a.doc.song(), clip));
    return;
  }
  menuTitle(p->name.c_str());
  // K-77: open, edit, cut up, the pattern's properties, select, delete. K-456: the clip's own rows
  // (the arrangement's: the pattern's automation, mute, loop, playback) right after Edit pattern;
  // the clip's length with Duplicate and Make unique; splitting and merging in one submenu beside Chop.
  editPattern();
  if (clipRows) {
    const uint64_t rev = a.doc.revision();
    if (clipRows() || a.doc.revision() != rev || !a.doc.song().clip(clip)) return;
  }
  ImGui::Separator();
  if (duplicate() || makeUnique() || fitLength()) return;
  ImGui::Separator();
  {
    bool done = false;
    if (ImGui::BeginMenu(i18n::tr("Split and merge"))) {
      done = splitRepeats() || sliceHere() || splitChannels() || mergeSel();
      ImGui::EndMenu();
    }
    if (done || chopRows()) return;
  }
  ImGui::Separator();
  if (cliprenderui::menuItems(a, clip)) return;  // K-250 / K-251: the clip (each selected clip) to audio or a file
  if (renderui::clipMenu(a, clip)) return;        // K-254: to a slicer, a one-shot, Loupe...
  ImGui::Separator();
  if (renamePattern() || patternColour() || selectSame()) return;
  if (beforeDelete) beforeDelete();  // (it starts with its own separator)
  ImGui::Separator();
  deleteClips();
  collabchat::sendToChatMenuItem(a, makeClipAttachment(a.doc.song(), clip));
}

void playlistOptionsMenu(App& a, int part) {
  // K-77: editing and selection, time, arrangement; tools and view; tracks; clean-up last.
  // K-112b: `part` picks one of three menus (1 edit and select, 2 functions: time, markers,
  // arrangements, tracks, clean-up; 3 tools, snap, zoom and view), their items at the top level.
  const Song& s = a.doc.song();
  a.editFocus = App::EditFocus::Playlist;
  bool any = !a.playlist.selected.empty();
  const bool all = part == 0;
  const bool lg = part != 0 && logicplug::active(a);  // K-112b: the Tracks layout's grouping
  // K-112b: clip processing (audio pitch, reverse, fades, automation merge, make unique): in the
  // Edit menu, or first in Functions in the Tracks layout, as its tracks area menus have it.
  const auto processing = [&](bool sepFirst) {
    {  // J-28: audio and automation clip items (operations from J-27)
      bool audioSel = false, autoSel = false;
      for (const auto& c : s.playlist)
        if (a.playlist.selected.count(c.id)) audioSel = audioSel || c.kind == ClipKind::Audio, autoSel = autoSel || c.kind == ClipKind::Automation;
      if (sepFirst) ImGui::Separator();
      if (ImGui::MenuItem(regionWord("Pitch selected audio clips a semitone up"), nullptr, false, audioSel)) ops::pitchAudioClips(a.doc, a.playlist.selected, 100.0f);
      if (ImGui::MenuItem(regionWord("Pitch selected audio clips a semitone down"), nullptr, false, audioSel)) ops::pitchAudioClips(a.doc, a.playlist.selected, -100.0f);
      if (ImGui::MenuItem(regionWord("Reverse selected audio clips"), nullptr, false, audioSel)) ops::reverseAudioClips(a.doc, a.playlist.selected);
      // J-38: fades and automatic crossfades.
      if (ImGui::MenuItem(i18n::tr("Automatic crossfades"), nullptr, s.autoCrossfades))
        a.doc.editSong(s.autoCrossfades ? "automatic crossfades off" : "automatic crossfades on", [](Song& x) { x.autoCrossfades = !x.autoCrossfades; });
      ui::Hint("Overlapping audio clips on a track crossfade over the overlap (this project)");
      if (ImGui::MenuItem(regionWord("Reset fades of selected audio clips"), nullptr, false, audioSel)) {
        const auto sel = a.playlist.selected;
        a.doc.editClips("reset fades", [&](std::vector<Clip>& v) {
          for (Clip& x : v)
            if (x.kind == ClipKind::Audio && sel.count(x.id)) {
              x.fadeIn = x.fadeOut = 0, x.fadeInManual = x.fadeOutManual = false;
              x.fadeInShape = x.fadeOutShape = 0, x.fadeInTension = x.fadeOutTension = 0;
            }
        });
      }
      if (ImGui::MenuItem(regionWord("Merge selected automation clips"), nullptr, false, autoSel)) {
        ObjectId nc = ops::mergeAutomationClips(a.doc, a.playlist.selected);
        if (nc) a.playlist.selected = {nc};
        else a.notify("Merging needs two automation clips of the same parameter");
      }
    }
    if (ImGui::MenuItem(regionWord("Make selected clips unique"), nullptr, false, any)) {
      a.doc.beginGroup("make clips unique");
      for (ObjectId id : a.playlist.selected) ops::makeClipUnique(a.doc, id);
      a.doc.endGroup();
    }
  };
  // R01-16: join, split and chop: in Edit, or in Functions in the Tracks layout.
  const auto regionFunctions = [&]() {
    if (ImGui::MenuItem(regionWord("Merge selected clips"), keys::label("playlist.merge"), false, a.playlist.selected.size() >= 2)) {
      if (lg) {
        tracksJoin(a);  // checkpoint 47: the Join tool's rules
      } else {
        ObjectId nc = ops::mergeClips(a.doc, a.playlist.selected);
        if (nc) a.playlist.selected = {nc};
      }
    }
    if (!lg && ImGui::MenuItem(regionWord("Mute / unmute selected clips"), keys::label("playlist.mute"), false, any)) ops::muteClips(a.doc, a.playlist.selected, 2);
    if (ImGui::BeginMenu(regionWord("Chop selected clips"), any)) {
      const Tick bar = s.barTicks(), beat = s.beatTicks();
      if (ImGui::MenuItem(i18n::tr("Every bar"))) chopui::sliceSelectedAtGrid(a, bar);
      if (ImGui::MenuItem(i18n::tr("Every 2 beats"))) chopui::sliceSelectedAtGrid(a, beat * 2);
      if (ImGui::MenuItem(i18n::tr("Every beat"))) chopui::sliceSelectedAtGrid(a, beat);
      if (ImGui::MenuItem(i18n::tr("At the snap grid"), keys::label("playlist.sliceGrid"))) chopui::sliceSelectedAtGrid(a, snapTicks(s, a.playlist.snap == Snap::None ? Snap::Line : a.playlist.snap));
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(i18n::tr("Chop and stutter..."), keys::label("playlist.chopWindow"), false, any || a.playlist.selEnd > a.playlist.selStart))
      chopui::open(a);
    if (ImGui::MenuItem(regionWord("Slice at the song position"), nullptr, false, true)) {  // J-28: every clip kind, audio included
      const Tick at = static_cast<Tick>(a.engine.position());
      const auto ids = pltools::clipsAcross(s, at, 0, static_cast<int>(s.tracks.size()) - 1);
      if (!ids.empty()) a.doc.editSong("slice clips", [&](Song& x) { pltools::sliceClips(x, ids, at, a.playlist.zeroCross); });
    }
  };
  if (part == 1 || (all && ImGui::BeginMenu(i18n::tr("Edit")))) {
    if (lg) {  // K-112b: the pane's Edit starts as the main Edit does
      if (ImGui::MenuItem(i18n::tr("Undo"), keys::label("edit.undo"), false, a.doc.history().canUndo())) a.later([&a] { a.doc.undo(); });
      if (ImGui::MenuItem(i18n::tr("Redo"), keys::label("edit.redo"), false, a.doc.history().canRedo())) a.later([&a] { a.doc.redo(); });
      ImGui::Separator();
    }
    if (ImGui::MenuItem(i18n::tr("Cut"), lg ? keys::label("playlist.cut") : keys::shownText("Ctrl+X"), false, any)) editCut(a);
    if (ImGui::MenuItem(i18n::tr("Copy"), lg ? keys::label("playlist.copy") : keys::shownText("Ctrl+C"), false, any)) editCopy(a);
    if (ImGui::MenuItem(i18n::tr("Paste"), lg ? keys::label("playlist.paste") : keys::shownText("Ctrl+V"), false, canPaste(a))) editPaste(a);
    if (ImGui::MenuItem(i18n::tr("Duplicate"), lg ? keys::label("playlist.duplicate") : keys::shownText("Ctrl+B"), false, any)) editDuplicate(a);
    if (ImGui::MenuItem(i18n::tr("Delete"), lg ? keys::label("playlist.delete") : "Del", false, any)) editDelete(a);
    ImGui::Separator();
    if (!lg) regionFunctions();
    if (lg && ImGui::MenuItem(regionWord("Mute / unmute selected clips"), keys::label("playlist.mute"), false, any)) ops::muteClips(a.doc, a.playlist.selected, 2);
    if (!lg) processing(true);
    if (all) ImGui::EndMenu();
  }
  if (part == 1) ImGui::Separator();
  if ((all || part == 1) && ImGui::BeginMenu(i18n::tr("Select"))) {
    if (ImGui::MenuItem(i18n::tr("Select all"), lg ? keys::label("playlist.selectAll") : keys::shownText("Ctrl+A"))) editSelectAll(a);
    if (ImGui::MenuItem(i18n::tr("Deselect"), lg ? keys::label("playlist.deselect") : keys::shownText("Ctrl+D"))) editDeselect(a);
    if (ImGui::MenuItem(regionWord("Clips with the same source as the selection"), nullptr, false, any)) {
      std::set<ObjectId> out;
      for (ObjectId id : a.playlist.selected)
        for (ObjectId k : ops::clipsOfSameSource(s, id)) out.insert(k);
      a.playlist.selected = out;
    }
    {  // J-28: time selection from the clips / stepped by its own length (helpers from J-27)
      ImGui::Separator();
      if (ImGui::MenuItem(regionWord("Time around the selected clips"), nullptr, false, any)) {
        const auto r = ops::clipsTimeRange(s, a.playlist.selected);
        a.playlist.selStart = r.first, a.playlist.selEnd = r.second;
      }
      const bool hasSel = a.playlist.selEnd > a.playlist.selStart;
      if (ImGui::MenuItem(i18n::tr("Previous time"), nullptr, false, hasSel && a.playlist.selStart > 0)) {
        const auto r = ops::shiftTimeSelection(a.playlist.selStart, a.playlist.selEnd, -1);
        a.playlist.selStart = r.first, a.playlist.selEnd = r.second;
      }
      if (ImGui::MenuItem(i18n::tr("Next time"), nullptr, false, hasSel)) {
        const auto r = ops::shiftTimeSelection(a.playlist.selStart, a.playlist.selEnd, 1);
        a.playlist.selStart = r.first, a.playlist.selEnd = r.second;
      }
      ImGui::Separator();
    }
    if (ImGui::MenuItem(regionWord("Muted clips"))) {
      a.playlist.selected.clear();
      for (const auto& c : s.playlist)
        if (c.muted) a.playlist.selected.insert(c.id);
    }
    if (ImGui::MenuItem(regionWord("Clips of the current pattern"))) {
      a.playlist.selected.clear();
      for (const auto& c : s.playlist)
        if (c.pattern == a.curPattern) a.playlist.selected.insert(c.id);
    }
    if (ImGui::MenuItem(i18n::tr("Invert selection"))) {
      std::set<ObjectId> inv;
      for (const auto& c : s.playlist)
        if (!a.playlist.selected.count(c.id)) inv.insert(c.id);
      a.playlist.selected = inv;
    }
    ImGui::EndMenu();
  }
  if (all || part == 2) {
  if (lg) {
    regionFunctions();
    ImGui::Separator();
    processing(false);
    ImGui::Separator();
  }
  if (ImGui::BeginMenu(i18n::tr("Time selection"))) {
    chopui::timeSelectionItems(a);  // PL-13: duplicate, insert / delete space, consolidate, chop it, stutter
    ImGui::EndMenu();
  }
  j31::playlistItems(a);  // J-31: clip groups
  if (ImGui::BeginMenu(i18n::tr("Time markers"))) {
    const Tick pos = static_cast<Tick>(a.engine.position());
    if (ImGui::MenuItem(i18n::tr("Add marker at the song position"))) ops::addMarker(a.doc, pos, ops::nextMarkerName(s));
    {  // J-85: one step to a song loop (Shift+T without a time selection)
      const bool sel = a.playlist.selEnd > a.playlist.selStart;
      if (ImGui::MenuItem(i18n::tr("Add loop marker at the song position"), sel ? nullptr : keys::label("playlist.loopMarkers"))) addLoopMarker(a, pos);
    }
    // K-179: a meter change starts on the bar line at or before the song position.
    if (ImGui::MenuItem(i18n::tr("Add meter change at the song position..."), keys::label("playlist.meterChange"))) meterui::addAndEdit(a, pos);
    if (ImGui::BeginMenu(i18n::tr("Add meter change"))) {
      for (const auto& g : meterui::kCommon) {
        const std::string l = meter::text(g[0], g[1]);
        if (ImGui::MenuItem(l.c_str())) meter::add(a.doc, pos, g[0], g[1]);
      }
      ImGui::EndMenu();
    }
    markerAddItems(a);  // J-11: at the time selection, every N bars
    j31::markerItems(a, pos);  // J-31: key markers
    {  // J-28: markers around the time selection (operations from J-27)
      const Tick s0 = a.playlist.selStart, s1 = a.playlist.selEnd;
      if (ImGui::MenuItem(i18n::tr("Add two (selection start and end)"), nullptr, false, s1 > s0)) ops::addMarkerPair(a.doc, s0, s1);
      if (ImGui::MenuItem(i18n::tr("Place loop"), keys::label("playlist.loopMarkers"), false, s1 > s0)) ops::placeLoopMarkers(a.doc, s0, s1);
      if (ImGui::MenuItem(i18n::tr("Add jump to next bar"))) ops::addJumpToNextBar(a.doc, pos);
    }
    ImGui::Separator();  // K-77: jumps, then the removals, then the markers themselves
    const int nx = ops::nextMarker(s, pos), pv = ops::previousMarker(s, pos);
    if (ImGui::MenuItem(i18n::tr("Jump to next marker"), nullptr, false, nx >= 0)) j31::songJump(a, s.markers[static_cast<size_t>(nx)].pos);
    if (ImGui::MenuItem(i18n::tr("Jump to previous marker"), nullptr, false, pv >= 0)) j31::songJump(a, s.markers[static_cast<size_t>(pv)].pos);
    ImGui::Separator();
    const bool hasSel = a.playlist.selEnd > a.playlist.selStart;
    if (ImGui::MenuItem(i18n::tr("Delete markers in the time selection"), nullptr, false, hasSel))
      ops::removeMarkersIn(a.doc, a.playlist.selStart, a.playlist.selEnd);
    if (ImGui::MenuItem(i18n::tr("Delete all markers"), nullptr, false, !s.markers.empty()))
      a.doc.editSong("delete markers", [](Song& x) { x.markers.clear(); });
    if (!s.markers.empty()) ImGui::SeparatorText(i18n::tr("Markers"));
    for (size_t i = 0; i < s.markers.size(); ++i) {
      const Marker& mk = s.markers[i];
      std::string l = (mk.name.empty() ? std::string("(unnamed)") : mk.name) + "##mk" + std::to_string(i);
      if (ImGui::BeginMenu(l.c_str())) {
        markerMenu(a, static_cast<int>(i));  // J-11: rename, time signature, action, loop, move, delete
        ImGui::EndMenu();
      }
    }
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Arrangements"))) {
    arrangementMenu(a);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Live area"))) {
    const Tick pos = static_cast<Tick>(a.engine.position());
    if (ImGui::MenuItem(i18n::tr("End it at the time selection end"), nullptr, false, a.playlist.selEnd > a.playlist.selStart))
      setLiveArea(a, a.playlist.selEnd);
    if (ImGui::MenuItem(i18n::tr("End it at the song position"), nullptr, false, pos > 0)) setLiveArea(a, pos);
    if (ImGui::MenuItem(i18n::tr("Remove the live area"), nullptr, false, s.live.areaEnd > 0)) setLiveArea(a, 0);
    ImGui::Separator();
    ImGui::MenuItem(i18n::tr("Pads window"), nullptr, &a.showLivePads);
    ImGui::EndMenu();
  }
  }
  if (all || part == 3) {
  if (all) ImGui::Separator();
  // K-112b: tool, snap and zoom; last in the Tracks layout's View (its toolbar has them too).
  const auto toolSnapZoom = [&]() {
  if (ImGui::BeginMenu(i18n::tr("Tool"))) {
    struct T { const char* name; const char* cmd; Tool tool; };
    const T list[] = {{i18n::N_("Draw"), "playlist.toolDraw", Tool::Draw},       {i18n::N_("Paint"), "playlist.toolPaint", Tool::Paint},
                      {i18n::N_("Delete"), "playlist.toolDelete", Tool::Erase},  {i18n::N_("Mute"), "playlist.toolMute", Tool::Mute},
                      {i18n::N_("Slip"), "playlist.toolSlip", Tool::Slip},       {i18n::N_("Slice"), "playlist.toolSlice", Tool::Slice},
                      {i18n::N_("Select"), "playlist.toolSelect", Tool::Select}, {i18n::N_("Zoom"), "playlist.toolZoom", Tool::Zoom},
                      {i18n::N_("Play"), "playlist.toolPlay", Tool::Play},       {i18n::N_("Warp"), "playlist.toolWarp", Tool::Warp}};
    for (const auto& t : list)
      if (ImGui::MenuItem(i18n::tr(t.name), keys::label(t.cmd), a.playlist.tool == t.tool)) a.playlist.tool = t.tool;
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Snap"))) {
    if (snapmenu::items(a.playlist.snap, false, true) && a.playlist.snap != Snap::None) a.playlist.lastSnap = a.playlist.snap;
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Snap to transients"), "Ctrl+Alt", &a.playlist.sliceSnapTransients)) {}
    ui::Hint("Slice tool: snap the cut line to the nearest transient on audio clips (hold Ctrl+Alt to toggle temporarily)");
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Zoom"))) {  // J-28: FL's zoom menu (quick zooms, selection, fit)
    if (ImGui::MenuItem(i18n::tr("Zoom in"), "PgUp")) a.playlist.zoomRequest *= 1.5f;
    if (ImGui::MenuItem(i18n::tr("Zoom out"), "PgDn")) a.playlist.zoomRequest /= 1.5f;
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Quick zoom 1 (4 bars)"), keys::label("playlist.quickZoom1"))) a.playlist.quickZoom = 1;
    if (ImGui::MenuItem(i18n::tr("Quick zoom 2 (16 bars)"), keys::label("playlist.quickZoom2"))) a.playlist.quickZoom = 2;
    if (ImGui::MenuItem(i18n::tr("Quick zoom 3 (64 bars)"), keys::label("playlist.quickZoom3"))) a.playlist.quickZoom = 3;
    if (ImGui::MenuItem(i18n::tr("Zoom on selection"), keys::label("playlist.zoomSelection"), false, any || a.playlist.selEnd > a.playlist.selStart)) a.playlist.zoomSelRequest = true;
    if (ImGui::MenuItem(i18n::tr("Whole song"), "Home")) a.playlist.fitRequest = true;
    ImGui::Separator();  // K-24: the vertical zoom (Alt+wheel, the vertical scroller's ends) back to the default height
    if (ImGui::MenuItem(i18n::tr("Default track height"), nullptr, false, std::fabs(a.playlist.trackHeight - playlistDefaultTrackHeight(logicplug::active(a))) >= 0.5f)) {
      a.playlist.trackHeight = playlistDefaultTrackHeight(logicplug::active(a));  // K-112b: the layout's own default, followed again
      a.settings.set("ui.playlistTrackHeightSet", false);
      a.settings.set("ui.playlistTrackHeight", 46.0);  // the shared value back to its default too
    }
    ImGui::EndMenu();
  }
  };
  if (!lg) toolSnapZoom();
  if (part == 3 && !lg) ImGui::Separator();
  if (lg && (part == 3 || ImGui::BeginMenu(i18n::tr("View")))) {
    // R05-10: the tracks area's own View menu, as the reference's (235): track zoom first, then what
    // the tracks show, then what the regions show; the tools, snap and zoom follow.
    if (ImGui::MenuItem(i18n::tr("Reset track heights"), nullptr, false, std::fabs(a.playlist.trackHeight - playlistDefaultTrackHeight(true)) >= 0.5f)) {
      a.playlist.trackHeight = playlistDefaultTrackHeight(true);
      a.settings.set("ui.playlistTrackHeightSet", false);
    }
    if (ImGui::BeginMenu(i18n::tr("Track height"))) {
      for (int pct : {50, 75, 100, 150, 200}) {
        const std::string l = std::to_string(pct) + "%";
        const float h = playlistDefaultTrackHeight(true) * pct / 100.0f;
        if (ImGui::MenuItem(l.c_str(), nullptr, std::fabs(a.playlist.trackHeight - h) < 0.5f)) a.playlist.trackHeight = std::clamp(h, 24.0f, 120.0f);
      }
      ImGui::EndMenu();
    }
    ImGui::Separator();
    ImGui::TextDisabled("%s", i18n::tr("Tracks"));
    {
      const bool g = a.settings.getBool("ui.logicGlobalTracks");
      if (ImGui::MenuItem(i18n::tr("Global tracks"), keys::label("view.globalTracks"), g)) a.settings.set("ui.logicGlobalTracks", !g);
    }
    if (ImGui::MenuItem(i18n::tr("Show automation"), keys::label("view.automation"), automationLanesShown(a))) toggleAutomationLanes();
    autoScrollItem(a, false);  // the reference's Scroll in Play
    ImGui::Separator();
    ImGui::TextDisabled("%s", i18n::tr("Regions"));
    if (ImGui::MenuItem(i18n::tr("Notes and automation"), nullptr, a.playlist.patternPreview == 0)) a.playlist.patternPreview = 0;
    if (ImGui::MenuItem(i18n::tr("Notes only"), nullptr, a.playlist.patternPreview == 1)) a.playlist.patternPreview = 1;
    if (ImGui::MenuItem(i18n::tr("Fade and volume handles on audio regions"), keys::label("playlist.fades"), &a.playlist.showFades)) {}
    ImGui::Separator();
    toolSnapZoom();
    if (all) ImGui::EndMenu();
  } else if (!lg && (part == 3 || ImGui::BeginMenu(i18n::tr("View")))) {  // K-77: no separator above its first item
    for (int pct : {50, 75, 100, 150, 200}) {
      std::string l = "Track height " + std::to_string(pct) + "%";
      float h = playlistDefaultTrackHeight(logicplug::active(a)) * pct / 100.0f;
      if (ImGui::MenuItem(l.c_str(), nullptr, std::fabs(a.playlist.trackHeight - h) < 0.5f)) a.playlist.trackHeight = std::clamp(h, 24.0f, 120.0f);
    }
    // J-28: picker panel and audio clip editing aids (also in the header corner).
    ImGui::Separator();
    ImGui::MenuItem(i18n::tr("Clip source picker"), keys::label("playlist.picker"), &a.playlist.pickerOpen);
    ImGui::MenuItem(i18n::tr("Wide track headers"), nullptr, &a.playlist.wideHeaders);
    if (const bool plus = trackplusui::enabled(a); ImGui::MenuItem(i18n::tr("Track + button"), nullptr, plus)) trackplusui::setEnabled(a, !plus);  // K-12
    ui::Hint("A \"+\" on the hovered track header: give the track an instrument and start patterns for it there");
    ImGui::MenuItem(i18n::tr("Stretch audio clips when resizing"), keys::label("playlist.stretchResize"), &a.playlist.stretchResize);
    ImGui::MenuItem(i18n::tr("Fade and volume handles on audio clips"), keys::label("playlist.fades"), &a.playlist.showFades);
    ImGui::MenuItem(i18n::tr("Audio clip edits on zero crossings"), keys::label("playlist.zeroCross"), &a.playlist.zeroCross);
    ImGui::Separator();  // J-173: what pattern clips show
    ImGui::TextDisabled("%s", i18n::tr("Pattern clips show"));
    if (ImGui::MenuItem(i18n::tr("Notes and automation"), nullptr, a.playlist.patternPreview == 0)) a.playlist.patternPreview = 0;
    if (ImGui::MenuItem(i18n::tr("Notes only"), nullptr, a.playlist.patternPreview == 1)) a.playlist.patternPreview = 1;
    if (ImGui::MenuItem(i18n::tr("Automation only"), nullptr, a.playlist.patternPreview == 2)) a.playlist.patternPreview = 2;
    {  // J-37
      const bool smoothSnap = a.settings.getBool("ui.smoothSnap");
      if (ImGui::MenuItem(i18n::tr("Smooth snapping"), nullptr, smoothSnap)) a.settings.set("ui.smoothSnap", !smoothSnap);
      ui::Hint("Snapped drags glide from grid cell to grid cell instead of jumping (positions still land exactly on the grid)");
    }
    ImGui::Separator();
    autoScrollItem(a, false);  // K-4
    if (lg) {
      ImGui::Separator();
      toolSnapZoom();
    }
    if (all) ImGui::EndMenu();
  }
  }
  if (!all && part != 2) return;
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Add 8 tracks"), nullptr, false, static_cast<int>(s.tracks.size()) + 8 <= kMaxPlaylistTracks)) {
    if (livelook::active(a)) trackmodes::addUsedTrack(a.doc, 8);  // K-112c: shown at once in both Clips views
    else a.doc.setPlaylistTrackCount(static_cast<int>(s.tracks.size()) + 8);
  }
  if (ImGui::MenuItem(i18n::tr("Collapse all grouped tracks"))) ops::setAllGroupsFolded(a.doc, true);   // J-28 (operation: J-27)
  if (ImGui::MenuItem(i18n::tr("Expand all grouped tracks"))) ops::setAllGroupsFolded(a.doc, false);
  if (!lg && ImGui::BeginMenu(i18n::tr("Sort patterns"))) {  // R01-16: the Tracks layout has no pattern list to sort
    if (ImGui::MenuItem(i18n::tr("By name"))) ops::sortPatterns(a.doc, ops::PatternSort::Name);
    if (ImGui::MenuItem(i18n::tr("By colour"))) ops::sortPatterns(a.doc, ops::PatternSort::Color);
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Reset empty track names and colours"))) {
    a.doc.editSong("reset empty playlist tracks", [](Song& x) {
      for (size_t i = 0; i < x.tracks.size(); ++i) {
        bool used = false;
        for (const auto& c : x.playlist) used = used || c.track == static_cast<int>(i);
        if (!used) trackmodes::resetTrack(x.tracks[i]);
      }
    });
  }
  if (ImGui::MenuItem(lg ? i18n::tr("Delete unused MIDI data") : i18n::tr("Delete unused patterns"))) {
    int n = ops::deleteUnusedPatterns(a.doc);
    a.notify(n ? "Deleted " + std::to_string(n) + " unused pattern(s)" : std::string("No unused patterns"));
  }
}

// -------------------------------------------------------------- piano roll ----

// ------------------------------------------------------------------ markers ----

namespace {
const int kTimeSigs[][2] = {{2, 4}, {3, 4}, {4, 4}, {5, 4}, {6, 4}, {7, 4}, {3, 8}, {5, 8}, {6, 8}, {7, 8}, {9, 8}, {12, 8}};
}

// Playlist menu > Time markers.
void markerAddItems(App& a) {
  const Song& s = a.doc.song();
  if (ImGui::MenuItem(i18n::tr("Add marker at the time selection"), nullptr, false, a.playlist.selEnd > a.playlist.selStart))
    ops::addMarker(a.doc, a.playlist.selStart, ops::nextMarkerName(s));
  if (ImGui::BeginMenu(i18n::tr("Add a marker every"))) {
    const Tick bar = s.barTicks(), end = std::max(s.lengthTicks(), bar * 16);
    for (int b : {1, 2, 4, 8, 16}) {
      if (!ImGui::MenuItem((std::to_string(b) + " " + (b == 1 ? i18n::tr("bar") : i18n::tr("bars"))).c_str())) continue;
      const MeterMap mm(s);
      if (mm.constant()) {
        ops::addMarkersEvery(a.doc, 0, end, bar * b);
        continue;
      }
      // K-193: on the bar lines of the meter map (as ops::addMarkersEvery does in one meter).
      const Tick mEnd = std::max(s.lengthTicks(), mm.barStart(16));
      a.doc.editSong("add markers", [&](Song& x) {
        int n = 0;
        for (int64_t k = 0; mm.barStart(k) < mEnd && n < 512; k += b) {
          const Tick t = mm.barStart(k);
          bool exists = false;
          for (const auto& m : x.markers) exists = exists || m.pos == t;
          if (exists) continue;
          Marker m;
          m.pos = t;
          m.name = std::to_string(k + 1);
          x.markers.push_back(m);
          ++n;
        }
        std::stable_sort(x.markers.begin(), x.markers.end(), [](const Marker& p, const Marker& q) { return p.pos < q.pos; });
      });
    }
    ImGui::EndMenu();
  }
}

void addLoopMarker(App& a, Tick pos) {
  const Tick grid = a.playlist.effGrid > 0 ? a.playlist.effGrid : snapTicks(a.doc.song(), a.playlist.snap);
  const Tick at = std::max<Tick>(0, grid > 0 ? timeline::snapTick(MeterMap(a.doc.song()), pos, grid, Snap::Line) : pos);  // K-193
  const bool had = ops::songLoopMarker(a.doc.song()) >= 0;
  if (ops::addSongLoopMarker(a.doc, at) >= 0)
    a.notify(i18n::tr("Loop marker placed: at the song end playback goes on from it"));
  else if (had)
    a.notify(i18n::tr("Loop marker removed"));
}

void rulerMenu(App& a, Tick pos) {
  const Song& s = a.doc.song();
  if (ImGui::MenuItem(i18n::tr("Add loop marker here"))) addLoopMarker(a, pos);
  if (ImGui::MenuItem(i18n::tr("Add marker here"))) ops::addMarker(a.doc, pos, ops::nextMarkerName(s));
  if (ImGui::MenuItem(i18n::tr("Add meter change here..."))) meterui::addAndEdit(a, pos);  // K-179
  harmonyui::rulerItems(a, pos);  // K-102: chords and the key from here
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Move the song position here"))) {
    if (a.engine.mode() != PlayMode::Song) a.engine.setMode(PlayMode::Song);
    j31::songJump(a, pos);
  }
  if (a.playlist.selEnd > a.playlist.selStart && pos >= a.playlist.selStart && pos < a.playlist.selEnd) {
    stageui::playlistRangeItems(a, a.playlist.selStart, a.playlist.selEnd);  // the time selection's tracks on the Stage
  }
}

// Right-click on a marker in the playlist ruler.
void markerMenu(App& a, int index) {
  const Song& s = a.doc.song();
  if (index < 0 || index >= static_cast<int>(s.markers.size())) {
    ImGui::CloseCurrentPopup();
    return;
  }
  const Marker& m = s.markers[static_cast<size_t>(index)];
  ImGui::TextDisabled("%s", m.name.empty() ? "Marker" : m.name.c_str());
  if (ImGui::MenuItem(i18n::tr("Jump here"))) {
    a.engine.setMode(PlayMode::Song);
    j31::songJump(a, m.pos);  // J-31: quantized when the option is on
  }
  if (ImGui::BeginMenu(i18n::tr("Rename..."))) {
    renameField(m.name, [&a, index](const std::string& n) { ops::editMarker(a.doc, index, "rename marker", [&](Marker& k) { k.name = n; }); });
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Time signature"))) {
    if (ImGui::MenuItem(i18n::tr("None"), nullptr, m.timeSigNum == 0))
      ops::editMarker(a.doc, index, "marker time signature", [](Marker& k) { k.timeSigNum = k.timeSigDen = 0; });
    for (const auto& ts : kTimeSigs) {
      std::string l = std::to_string(ts[0]) + "/" + std::to_string(ts[1]);
      if (ImGui::MenuItem(l.c_str(), nullptr, m.timeSigNum == ts[0] && m.timeSigDen == ts[1]))
        ops::editMarker(a.doc, index, "marker time signature", [&](Marker& k) { k.timeSigNum = ts[0], k.timeSigDen = ts[1]; });
    }
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Action during playback"))) {
    // J-85: song loop (FL "loop") first after None, as in FL's action menu.
    static const MarkerAction order[] = {MarkerAction::None, MarkerAction::SongLoop, MarkerAction::Loop, MarkerAction::Skip, MarkerAction::Pause,
                                         MarkerAction::Stop};
    static const char* const names[] = {i18n::N_("None"), i18n::N_("Loop (from here at the song end)"), i18n::N_("Loop to the next marker"),
                                        i18n::N_("Skip to the next marker"), i18n::N_("Pause"), i18n::N_("Stop")};
    for (size_t k = 0; k < sizeof(order) / sizeof(order[0]); ++k) {
      const auto act = order[k];
      if (ImGui::MenuItem(i18n::tr(names[k]), nullptr, m.action == act)) {
        if (act == MarkerAction::SongLoop) {  // one song loop marker: the earlier one becomes plain
          a.doc.editSong("marker action", [index](Song& x) {
            for (auto& o : x.markers)
              if (o.action == MarkerAction::SongLoop) o.action = MarkerAction::None;
            x.markers[static_cast<size_t>(index)].action = MarkerAction::SongLoop;
          });
        } else {
          ops::editMarker(a.doc, index, "marker action", [act](Marker& x) { x.action = act; });
        }
      }
    }
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Loop to the next marker"))) {
    auto r = ops::markerLoopRange(s, index);
    a.playlist.selStart = r.first;
    a.playlist.selEnd = r.second;
  }
  if (ImGui::MenuItem(i18n::tr("Move to the song position"))) {
    const Tick pos = static_cast<Tick>(a.engine.position());
    ops::editMarker(a.doc, index, "move marker", [pos](Marker& k) { k.pos = pos; });
  }
  stageui::playlistMarkerItems(a, index);  // its area's tracks on the Stage (StagePickUi.cpp)
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Delete"))) ops::removeMarker(a.doc, index);
  if (index >= 0 && static_cast<size_t>(index) < a.doc.song().markers.size())
    collabchat::sendToChatMenuItem(a, makeMarkerAttachment(a.doc.song(), static_cast<size_t>(index)));
}

// J-11 multi-channel editing: the selected notes (or all) go to another channel.
void sendNotesItems(App& a, bool move) {
  bool ok = pianoHasTarget(a);
  if (!ImGui::BeginMenu(move ? i18n::tr("Move notes to channel") : i18n::tr("Copy notes to channel"), ok)) return;
  for (const auto& c : a.doc.song().channels) {
    if (c.id == a.selChannel) continue;
    if (!ImGui::MenuItem((c.name + "##to" + std::to_string(c.id)).c_str())) continue;
    auto notes = pianoNotes(a);
    auto sel = pianoSel(a, notes.size());
    const bool anySel = std::find(sel.begin(), sel.end(), true) != sel.end();
    std::vector<Note> send, keep;
    for (size_t i = 0; i < notes.size(); ++i) (!anySel || sel[i] ? send : keep).push_back(notes[i]);
    if (const Channel* from = a.doc.song().channel(a.selChannel)) arts::carry(send, from->articulations, c.articulations);
    if (ops::sendNotesToChannel(a.doc, a.curPattern, a.selChannel, c.id, send, move, keep)) {
      a.notify(std::to_string(send.size()) + (move ? " notes moved to " : " notes copied to ") + c.name);
      if (move) a.piano.selected.clear();
    }
  }
  ImGui::EndMenu();
}

void pianoRollMenu(App& a, int part) {
  // K-112b (checkpoint 24): part 1 Edit (edit items, then Select), 2 Functions (file, tools, chords,
  // scripts, stamp), 3 View (tool, snap, then the view items): the Tracks layout's three local menus,
  // as 144, 152 and 127 head the piano roll. Part 0 is the whole menu, as before.
  auto in = [part](int p) { return part == 0 || part == p; };
  // Inline in its own part (the menu is already "Edit" or "View"); a submenu in the whole menu.
  auto open = [part](const char* name) { return part != 0 || ImGui::BeginMenu(i18n::tr(name)); };
  auto close = [part] {
    if (part == 0) ImGui::EndMenu();
  };
  a.editFocus = App::EditFocus::Piano;
  bool ok = pianoHasTarget(a);
  bool any = pianoSelectionCount(a) > 0;
  // K-77: the playlist menu's order: file, edit, select, tools; then the tool, snap and stamp; view last.
  if (in(2) && ImGui::BeginMenu(i18n::tr("File"))) {
    if (ImGui::MenuItem(i18n::tr("Import MIDI file..."), nullptr, false, ok))  // J-20: into this channel at the view start
      fileDialog(a, "Import MIDI file into the piano roll", false, {".mid", ".midi", ".rmi"}, "",
                 [&a](const std::string& p) { exportui::importMidiAtCursor(a, p); });
    if (ImGui::MenuItem(i18n::tr("Import MIDI file as new channels..."), nullptr, false, true))
      fileDialog(a, "Import MIDI file", false, {".mid", ".midi", ".rmi"}, "", [&a](const std::string& p) { exportui::importMidiFile(a, p); });
    // clips-audit (F2): Clips' notes editor edits a clip (its pattern underneath)
    if (ImGui::MenuItem(livelook::active(a) ? i18n::tr("Export the clip as MIDI...") : i18n::tr("Export pattern as MIDI..."), nullptr, false, ok))
      exportui::exportMidiDialog(a, 1);
    ImGui::EndMenu();
  }
  if (in(1) && open("Edit")) {
    if (ImGui::MenuItem(i18n::tr("Cut"), keys::shownText("Ctrl+X"), false, ok)) editCut(a);
    if (ImGui::MenuItem(i18n::tr("Copy"), keys::shownText("Ctrl+C"), false, ok)) editCopy(a);
    if (ImGui::MenuItem(i18n::tr("Paste"), keys::shownText("Ctrl+V"), false, ok && canPaste(a))) editPaste(a);
    if (ImGui::MenuItem(i18n::tr("Duplicate"), keys::shownText("Ctrl+B"), false, ok)) editDuplicate(a);
    if (ImGui::MenuItem(i18n::tr("Delete"), "Del", false, ok && any)) editDelete(a);
    ImGui::Separator();
    sendNotesItems(a, true);
    sendNotesItems(a, false);
    renderui::notesMenu(a);  // K-254: the selected notes to audio
    if (ok && collabui::active(a)) {
      std::vector<size_t> selIdx(a.piano.selected.begin(), a.piano.selected.end());
      collabchat::sendToChatMenuItem(a, makeNotesAttachment(a.doc.song(), a.curPattern, a.selChannel, selIdx), false);
    }
    ImGui::Separator();
    menuparity::pianoEditItems(a);  // J-27
    close();
  }
  if (in(1) && ImGui::BeginMenu(i18n::tr("Select"))) {
    pianoSelectItems(a);
    menuparity::pianoSelectItems(a);  // J-27
    ImGui::EndMenu();
  }
  if (in(2) && ImGui::BeginMenu(i18n::tr("Tools"))) {
    pianoToolItems(a);
    ImGui::Separator();
    menuparity::pianoToolItems(a);  // J-27
    ImGui::Separator();
    j31::pianoToolItems(a);  // J-31: chord progression editor, note groups
    ImGui::EndMenu();
  }
  if (in(2) && ImGui::BeginMenu(i18n::tr("Chord progression"))) {
    progressionItems(a, false);
    ImGui::EndMenu();
  }
  if (in(2) && ImGui::BeginMenu(i18n::tr("Riff from progression"))) {
    progressionItems(a, true);
    ImGui::EndMenu();
  }
  if (in(2) && ImGui::BeginMenu(i18n::tr("Scripts"))) {  // J-24: Lua piano roll scripts
    scriptsMenuItems(a);
    ImGui::EndMenu();
  }
  const bool clipsWords = livelook::active(a);  // clips-audit (F2): a clip there, not a pattern
  if (in(2) && ImGui::MenuItem(clipsWords ? i18n::tr("Double the clip") : i18n::tr("Double pattern"), nullptr, false,
                               a.doc.song().pattern(a.curPattern) != nullptr)) {  // K-424
    if (ops::doublePattern(a.doc, a.curPattern)) {
      if (const Pattern* np = a.doc.song().pattern(a.curPattern))
        a.notify((clipsWords ? "Clip doubled to " : "Pattern doubled to ") + std::to_string(np->bars) + " bars");
    }
  }
  if (part == 0) ImGui::Separator();
  if (in(3) && ImGui::BeginMenu(i18n::tr("Tool"))) {
    struct T { const char* name; const char* cmd; Tool tool; };
    const T list[] = {{i18n::N_("Draw"), "piano.toolDraw", Tool::Draw},       {i18n::N_("Paint"), "piano.toolPaint", Tool::Paint},
                      {i18n::N_("Delete"), "piano.toolDelete", Tool::Erase},  {i18n::N_("Select"), "piano.toolSelect", Tool::Select},
                      {i18n::N_("Slice"), "piano.toolSlice", Tool::Slice},    {i18n::N_("Mute"), "piano.toolMute", Tool::Mute},
                      {i18n::N_("Play"), "piano.toolPlay", Tool::Play},       {i18n::N_("Zoom"), "piano.toolZoom", Tool::Zoom},
                      {i18n::N_("Detune"), "piano.toolDetune", Tool::Detune},   {i18n::N_("Pitch bend"), "piano.toolBend", Tool::Bend},
                      {i18n::N_("Vibrato"), "piano.toolVibrato", Tool::Vibrato}};
    for (const auto& t : list)
      if (ImGui::MenuItem(i18n::tr(t.name), keys::label(t.cmd), a.piano.tool == t.tool)) a.piano.tool = t.tool;
    ImGui::EndMenu();
  }
  if (in(3) && ImGui::BeginMenu(i18n::tr("Snap"))) {
    snapmenu::items(a.piano.snap, true, true);
    ImGui::EndMenu();
  }
  if (in(2) && ImGui::BeginMenu(i18n::tr("Stamp"))) {
    if (ImGui::MenuItem(i18n::tr("Single notes"), nullptr, a.piano.stampChord < 0 && a.piano.stampAuto == 0)) a.piano.stampChord = -1, a.piano.stampAuto = 0;
    // J-27: chords from the highlighted scale (the clicked note is the bottom or the top one).
    if (ImGui::MenuItem(i18n::tr("Scale chord, clicked note at the bottom"), nullptr, a.piano.stampAuto == 1, a.piano.scale > 0))
      a.piano.stampAuto = 1, a.piano.stampChord = -1;
    if (ImGui::MenuItem(i18n::tr("Scale chord, clicked note on top"), nullptr, a.piano.stampAuto == 2, a.piano.scale > 0))
      a.piano.stampAuto = 2, a.piano.stampChord = -1;
    ImGui::MenuItem(i18n::tr("Just the next chord"), nullptr, &a.piano.stampOnce);
    ui::Hint("The stamp turns itself off after placing one chord");
    ImGui::Separator();
    const auto& ch = tools::chords();
    for (size_t i = 0; i < ch.size(); ++i)
      if (ImGui::MenuItem(ch[i].name, nullptr, a.piano.stampChord == static_cast<int>(i))) a.piano.stampChord = static_cast<int>(i), a.piano.stampAuto = 0;
    ImGui::Separator();
    static const char* const inv[] = {"Root position", "1st inversion", "2nd inversion", "3rd inversion"};
    for (int k = 0; k < 4; ++k)
      if (ImGui::MenuItem(inv[k], nullptr, a.piano.stampInversion == k)) a.piano.stampInversion = k;
    ImGui::EndMenu();
  }
  if (part == 0 || part == 3) ImGui::Separator();
  if (in(3) && open("View")) {
    if (logicplug::active(a) && ImGui::BeginMenu(i18n::tr("Note colours"))) {  // D4 (R10 gap 7): the reference's View > note colours, per person
      const bool region = a.settings.getString("piano.smoothNoteColour") == "region";
      if (ImGui::MenuItem(i18n::tr("By velocity"), nullptr, !region)) a.settings.set("piano.smoothNoteColour", std::string("velocity"));
      if (ImGui::MenuItem(i18n::tr("By region colour"), nullptr, region)) a.settings.set("piano.smoothNoteColour", std::string("region"));
      ImGui::EndMenu();
    }
    ImGui::MenuItem(i18n::tr("Ghost notes"), nullptr, &a.piano.ghostNotes);
    if (ImGui::BeginMenu(livelook::active(a) ? i18n::tr("Ghost tracks") : i18n::tr("Ghost channels"), a.piano.ghostNotes)) {  // clips-audit (F2)
      if (ImGui::MenuItem(i18n::tr("All other channels"), nullptr, a.piano.ghostChannels.empty())) a.piano.ghostChannels.clear();
      ImGui::Separator();
      for (const auto& c : a.doc.song().channels) {
        if (c.id == a.selChannel) continue;
        bool on = a.piano.ghostChannels.count(c.id) > 0;
        if (ImGui::MenuItem((c.name + "##g" + std::to_string(c.id)).c_str(), nullptr, on)) {
          if (on)
            a.piano.ghostChannels.erase(c.id);
          else
            a.piano.ghostChannels.insert(c.id);
        }
      }
      ImGui::EndMenu();
    }
    ImGui::MenuItem(i18n::tr("Note names on every key"), nullptr, &a.piano.keyNames);
    if (ImGui::BeginMenu(i18n::tr("Scale highlighting"))) {
      static const char* const keys[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
      if (ImGui::BeginMenu(i18n::tr("Root note"))) {
        for (int k = 0; k < 12; ++k)
          if (ImGui::MenuItem(keys[k], nullptr, a.piano.scaleRoot == k)) a.piano.scaleRoot = k;
        ImGui::EndMenu();
      }
      const auto& sc = tools::scales();
      if (ImGui::MenuItem(i18n::tr("Off"), nullptr, a.piano.scale == 0)) a.piano.scale = 0;
      for (size_t i = 1; i < sc.size(); ++i)
        if (ImGui::MenuItem(sc[i].name, nullptr, a.piano.scale == static_cast<int>(i))) a.piano.scale = static_cast<int>(i);
      ImGui::Separator();
      ImGui::MenuItem(i18n::tr("Snap notes to the scale"), nullptr, &a.piano.snapToScale);
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(i18n::tr("Zoom in"))) a.piano.pxPerTick = std::min(4.0f, a.piano.pxPerTick * 1.25f);
    if (ImGui::MenuItem(i18n::tr("Zoom out"))) a.piano.pxPerTick = std::max(0.02f, a.piano.pxPerTick / 1.25f);
    if (ImGui::MenuItem(i18n::tr("Taller rows"))) a.piano.rowHeight = std::min(28.0f, a.piano.rowHeight + 2);
    if (ImGui::MenuItem(i18n::tr("Shorter rows"))) a.piano.rowHeight = std::max(7.0f, a.piano.rowHeight - 2);
    ImGui::Separator();
    menuparity::pianoViewItems(a);  // J-27
    j31::pianoViewItems(a);         // J-31: MIDI snap, editable ghosts, key markers, background waveform
    ImGui::Separator();
    autoScrollItem(a, true);  // K-4
    close();
  }
}

// ------------------------------------------------------------------- mixer ----

// Mixer track menu (FL-style sections: track, routing, group, effects,
// layout, CPU). Items act on the selected tracks (mixerSelection) where that
// makes sense, on the clicked track otherwise.
void mixerTrackMenu(App& a, size_t index) {
  const Song& s = a.doc.song();
  if (index >= s.mixer.size()) return;
  const MixerTrack& t = s.mixer[index];
  const ObjectId id = t.id;
  const bool master = index == 0;
  a.selMixer = id;
  a.editFocus = App::EditFocus::Mixer;
  if (!a.mixerView.sel.count(id)) a.mixerView.sel = {id};
  const std::vector<ObjectId> selIds = mixerSelection(a);
  const bool many = selIds.size() > 1;
  std::vector<ObjectId> others;  // selected tracks besides this one
  for (ObjectId x : selIds)
    if (x != id) others.push_back(x);
  menuTitle((mixerTrackName(s, index) + (many ? "  (+" + std::to_string(selIds.size() - 1) + " selected)" : std::string())).c_str());
  auto report = [&a](int made, const std::string& err) {
    if (!err.empty()) a.notify(err, true);
    else if (made == 0) a.notify("Nothing to route: select other tracks first (Ctrl+click their names)");
  };
  // After an edit in place the menu stops drawing (`t` and `s` point into the song it replaced).
  const uint64_t rev0 = a.doc.revision();
  auto changed = [&a, rev0] { return a.doc.revision() != rev0; };
  bool freezable = false;  // a selected track besides the master (freeze, hibernate)
  for (ObjectId x : selIds) freezable = freezable || x != s.masterId();

  // ---- mixer track ---- (K-77: create, properties, playback switches, then routing, group, effects,
  // layout and CPU; resets and removals last)
  // Edits that add, remove, move or replace mixer tracks run at the start of the next frame (App::later):
  // the mixer draws this menu inside its strip loops, which hold references into the song's tracks.
  const bool insertOne = ImGui::MenuItem(i18n::tr("Insert one"));
  devMenuItem("mixmenu insert");
  if (insertOne)
    a.later([&a, at = master ? 1 : static_cast<int>(index)] {
      auto ids = mixops::insertTracks(a.doc, at, 1);
      a.selMixer = ids.empty() ? kNoId : ids.front();
    });
  if (ImGui::MenuItem(i18n::tr("Insert multiple..."))) {
    const int at = master ? 1 : static_cast<int>(index);
    menus::openPrompt("Insert mixer tracks (how many?)", "4", [&a, at](const std::string& n) {
      auto ids = mixops::insertTracks(a.doc, at, std::atoi(n.c_str()));
      if (!ids.empty()) a.selMixer = ids.front();
    });
  }
  // K-158: each section keeps its most used rows; the rest sit in a submenu named after the section.
  if (ImGui::BeginMenu(i18n::tr("Rename, colour and icon"))) {
    if (ImGui::BeginMenu(i18n::tr("Rename..."), !master)) {
      renameField(t.name.empty() ? mixerTrackName(s, index) : t.name,
                  [&a, id](const std::string& n) { a.doc.editMixerTrack(id, "rename mixer track", [&](MixerTrack& m) { m.name = n; }); });
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(i18n::tr("Colour"))) {
      uint32_t col;
      if (colorGrid(&col)) mixops::setColor(a.doc, selIds, col);
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(i18n::tr("Random colour"))) {
      a.doc.beginGroup("random colour");
      for (ObjectId x : selIds) mixops::setColor(a.doc, {x}, randomColor());
      a.doc.endGroup();
    }
    if (ImGui::MenuItem(i18n::tr("Gradient colour"), nullptr, false, selIds.size() >= 3)) mixops::gradientColor(a.doc, selIds);
    if (ImGui::BeginMenu(i18n::tr("Icon"))) {
      int ic = t.icon;
      if (trackicons::picker(t.icon, &ic)) mixops::setIcon(a.doc, selIds, ic);
      ImGui::EndMenu();
    }
    ImGui::EndMenu();
  }
  if (master && ImGui::MenuItem(i18n::tr("Master chain..."))) a.showMaster = true;  // RN-09
  if (subMenu(i18n::tr("File"), "mixmenu file")) {
    if (ImGui::MenuItem(i18n::tr("Open mixer track state..."))) {
      fileDialog(a, "Open mixer track state", false, {mixops::kTrackStateExt}, "", [&a, id](const std::string& p) {
        std::string err;
        if (!mixops::loadTrackState(a.doc, id, p, &err)) a.notify(err, true);
      });
    }
    if (ImGui::MenuItem(i18n::tr("Save mixer track state as..."), keys::shownText("Ctrl+Shift+S"))) {
      fileDialog(a, "Save mixer track state", true, {mixops::kTrackStateExt}, mixerTrackName(s, index), [&a, id](const std::string& path) {
        std::string p = path;
        if (fs::path(p).extension().empty()) p += mixops::kTrackStateExt;
        const MixerTrack* m = a.doc.song().mixerTrack(id);
        std::string err;
        if (m && mixops::saveTrackState(p, *m, &err)) a.notify("Saved " + fs::path(p).filename().string());
        else a.notify("Could not save the track state" + (err.empty() ? std::string() : ": " + err), true);
      });
    }
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Insert from state..."))) {
      const int at = master ? 1 : static_cast<int>(index);
      fileDialog(a, "Insert mixer track from state", false, {mixops::kTrackStateExt}, "", [&a, at](const std::string& p) {
        const uint64_t serial0 = a.doc.history().stateSerial();
        a.doc.beginGroup("insert mixer track from state");
        auto ids = mixops::insertTracks(a.doc, at, 1);
        std::string err;
        const bool ok = !ids.empty() && mixops::loadTrackState(a.doc, ids.front(), p, &err);
        a.doc.endGroup();
        if (!ok) {
          if (a.doc.history().stateSerial() != serial0 && a.doc.undo()) a.doc.discardStepsFrom(a.doc.history().position());  // K-141: only our own step
          a.notify(err.empty() ? std::string("Could not insert the track") : err, true);
        } else {
          a.selMixer = ids.front();
        }
      });
    }
    ImGui::EndMenu();
  }
  if (changed()) return;

  ImGui::Separator();
  if (ImGui::MenuItem(t.muted ? i18n::tr("Unmute") : i18n::tr("Mute"))) mixops::toggleMute(a.doc, id);  // K-238: with a linked group
  if (ImGui::MenuItem(i18n::tr("Solo"), "S", t.solo)) a.later([&a, id] { ops::soloMixerTrack(a.doc, id); });
  if (changed()) return;
  j31::mixerSoloItems(a, id);  // J-31: alt solo
  if (ImGui::MenuItem(i18n::tr("Disable track"), nullptr, t.disabled)) mixops::setDisabled(a.doc, selIds, !t.disabled);
  if (changed()) return;
  {
    // Disk recording arm (J-8's MixerTrack::armed; toggleArm also picks an input).
    if (ImGui::MenuItem(many ? i18n::tr("Arm selected tracks") : i18n::tr("Arm for disk recording"), nullptr, t.armed && !many, !master))
      for (ObjectId x : selIds) {
        const MixerTrack* m = a.doc.song().mixerTrack(x);
        if (m && (many ? !m->armed : true)) toggleArm(a, x);
      }
    if (changed()) return;
    bool anyArmed = false;
    for (ObjectId x : selIds) anyArmed = anyArmed || (a.doc.song().mixerTrack(x) && a.doc.song().mixerTrack(x)->armed);
    if (anyArmed && ImGui::MenuItem(i18n::tr("Disarm selected tracks")))  // K-158: only while one of them is armed
      for (ObjectId x : selIds)
        if (const MixerTrack* m = a.doc.song().mixerTrack(x); m && m->armed) toggleArm(a, x);
  }
  if (changed()) return;
  j31::mixerRecordItems(a, id);  // J-31: recording point
  if (subMenu(i18n::tr("Stereo and polarity"), "mixmenu stereo")) {  // K-158
    if (ImGui::MenuItem(mixops::isMono(t) ? i18n::tr("Make stereo") : i18n::tr("Make mono"))) mixops::setMono(a.doc, selIds, !mixops::isMono(t));
    if (ImGui::MenuItem(i18n::tr("Swap left and right"), nullptr, t.swapLR)) mixops::setSwap(a.doc, selIds, !t.swapLR);
    if (ImGui::MenuItem(i18n::tr("Reverse polarity"), nullptr, t.invertPolarity)) mixops::setPolarity(a.doc, selIds, !t.invertPolarity);
    if (ImGui::BeginMenu(i18n::tr("Stereo separation"))) {
      static const struct { const char* name; float v; } seps[] = {{i18n::N_("Merged (mono)"), -1.0f}, {i18n::N_("Narrow"), -0.5f}, {i18n::N_("Normal"), 0.0f}, {i18n::N_("Wide"), 0.5f}, {i18n::N_("Widest"), 1.0f}};
      for (const auto& sp : seps)
        if (ImGui::MenuItem(i18n::tr(sp.name), nullptr, t.stereoSep == sp.v)) a.doc.setParam(mixerParam(id, MixerParam::StereoSep), sp.v, false);
      ImGui::EndMenu();
    }
    ImGui::EndMenu();
  }
  if (changed()) return;
  if (ImGui::MenuItem(i18n::tr("Render selected tracks to wave files..."), keys::label("mixer.renderSelected"))) renderMixerStems(a, selIds);

  // ---- routing ----
  ImGui::Separator();
  auto chans = selChannelsInOrder(a);
  if (!master) {
    if (ImGui::BeginMenu(i18n::tr("Send to"))) {
      for (size_t i = 0; i < s.mixer.size(); ++i) {
        if (i == index) continue;
        ObjectId to = s.mixer[i].id;
        bool on = false;
        for (const auto& snd : t.sends) on = on || snd.to == to;
        const std::string why = on ? std::string() : mixops::routeProblem(s, id, to);
        std::string label = (i == 0 ? std::string("Master") : std::to_string(i) + "  " + mixerTrackName(s, i)) + "##s" + std::to_string(i);
        if (ImGui::MenuItem(label.c_str(), nullptr, on, why.empty())) a.doc.setSend(id, to, on ? 0.0f : 1.0f);
        if (!why.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", why.c_str());
      }
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(i18n::tr("Route only to"))) {
      routeMenuItems(a, [&t](ObjectId to) { return t.sends.size() == 1 && t.sends[0].to == to; },
                     [&a, id](ObjectId to) {
                       std::string err;
                       if (!mixops::route(a.doc, {id}, {to}, mixops::RouteMode::Only, &err) && !err.empty()) a.notify(err, true);
                     });
      ImGui::EndMenu();
    }
  }
  if (changed()) return;
  if (subMenu(i18n::tr("Routing"), "mixmenu routing")) {  // K-158: the rest of the routing section
    if (!livelook::active(a) && ImGui::BeginMenu(i18n::tr("Channel routing"))) {  // clips-audit (F9): a track is its channel in Clips
      if (ImGui::MenuItem(i18n::tr("Route selected channels to this track"), keys::label("mixer.routeHere"), false, !chans.empty())) ops::routeChannels(a.doc, chans, id, false);
      if (ImGui::MenuItem(i18n::tr("Route selected channels starting from this track"), keys::label("mixer.routeFromHere"), false, !chans.empty() && !master))
        ops::routeChannels(a.doc, chans, id, true);
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(i18n::tr("Track routing"))) {
      std::string err;
      ImGui::SeparatorText(i18n::tr("Selected tracks to this track"));
      if (ImGui::MenuItem(i18n::tr("Route selected to this track"), nullptr, false, !others.empty()))
        report(mixops::route(a.doc, others, {id}, mixops::RouteMode::Send, &err), err);
      if (ImGui::MenuItem(i18n::tr("Route selected to this track only"), nullptr, false, !others.empty()))
        report(mixops::route(a.doc, others, {id}, mixops::RouteMode::Only, &err), err);
      if (ImGui::MenuItem(i18n::tr("Sidechain selected to this track"), nullptr, false, !others.empty()))
        report(mixops::route(a.doc, others, {id}, mixops::RouteMode::Sidechain, &err), err);
      if (ImGui::MenuItem(i18n::tr("Sidechain selected to this track only"), nullptr, false, !others.empty()))
        report(mixops::route(a.doc, others, {id}, mixops::RouteMode::SidechainOnly, &err), err);
      if (ImGui::MenuItem(i18n::tr("Create submix..."), nullptr, false, !selIds.empty() && !(selIds.size() == 1 && master))) {
        std::vector<ObjectId> src = selIds;
        menus::openPrompt("Submix name", "Submix", [&a, src](const std::string& n) {
          ObjectId sub = mixops::createSubmix(a.doc, src, n.empty() ? std::string("Submix") : n);
          if (sub) a.selMixer = sub, a.mixerView.sel = {sub};
          else a.notify("Could not create the submix", true);
        });
      }
      ImGui::SeparatorText(i18n::tr("This track to selected tracks"));
      if (ImGui::MenuItem(i18n::tr("Route this track to selected"), nullptr, false, !others.empty() && !master))
        report(mixops::route(a.doc, {id}, others, mixops::RouteMode::Send, &err), err);
      if (ImGui::MenuItem(i18n::tr("Route this track to selected only"), nullptr, false, !others.empty() && !master))
        report(mixops::route(a.doc, {id}, others, mixops::RouteMode::Only, &err), err);
      if (ImGui::MenuItem(i18n::tr("Sidechain this track to selected"), nullptr, false, !others.empty() && !master))
        report(mixops::route(a.doc, {id}, others, mixops::RouteMode::Sidechain, &err), err);
      if (ImGui::MenuItem(i18n::tr("Sidechain this track to selected only"), nullptr, false, !others.empty() && !master))
        report(mixops::route(a.doc, {id}, others, mixops::RouteMode::SidechainOnly, &err), err);
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(i18n::tr("Select"))) {
      if (!livelook::active(a) &&  // clips-audit (F1): Clips has no channel rack (a track is its channel there)
          ImGui::MenuItem(i18n::tr("Channels routed to this track"), keys::label("mixer.selectRoutedChannels")))
        mixerSelectRoutedChannels(a, id);
      if (ImGui::MenuItem(i18n::tr("Tracks this one is routed to"))) {
        auto v = mixops::routedFrom(s, id);
        a.mixerView.sel = std::set<ObjectId>(v.begin(), v.end());
      }
      if (ImGui::MenuItem(i18n::tr("Tracks routed to this one"), keys::label("mixer.selectRoutedTo"))) mixerSelectRoutedTo(a, id);
      if (ImGui::MenuItem(i18n::tr("Group"), nullptr, false, !t.group.empty())) {
        auto v = mixops::groupMembers(s, t.group);
        a.mixerView.sel = std::set<ObjectId>(v.begin(), v.end());
      }
      if (ImGui::MenuItem(i18n::tr("All"))) {
        a.mixerView.sel.clear();
        for (const auto& m : s.mixer) a.mixerView.sel.insert(m.id);
      }
      ImGui::EndMenu();
    }
    if (!master) {
      ImGui::Separator();
      trackui::mixerMenuItems(a, id);  // PL-08: audio track link
    }
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Unroute tracks routed to this track"), nullptr, false, !mixops::routedTo(s, id).empty()))
      mixops::unrouteIncoming(a.doc, id);
    if (ImGui::MenuItem(many ? i18n::tr("Reset selected tracks' routing") : i18n::tr("Reset routing to master"), nullptr, false, !(master && !many)))
      mixops::resetRouting(a.doc, selIds);
    ImGui::EndMenu();
  }
  if (changed()) return;

  // ---- group ----
  if (subMenu(i18n::tr("Group"), "mixmenu group")) {  // K-158: the whole group section
    if (ImGui::MenuItem(i18n::tr("Create group..."))) {
      std::vector<ObjectId> ids = selIds;
      menus::openPrompt("Group name", mixops::newGroupName(s), [&a, ids](const std::string& n) {
        if (!n.empty()) mixops::createGroup(a.doc, ids, n, true);  // K-238: a new group starts linked
      });
    }
    const auto groups = mixops::groupNames(s);
    if (ImGui::BeginMenu(i18n::tr("Add to group"), !groups.empty())) {
      for (const auto& g : groups)
        if (ImGui::MenuItem(g.c_str(), nullptr, t.group == g)) mixops::setGroup(a.doc, selIds, g);
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(i18n::tr("Remove from group"), nullptr, false, !t.group.empty())) mixops::setGroup(a.doc, selIds, "");
    {  // K-238: a linked group's volume, pan, mute and solo move together
      const bool linked = mixops::groupLinked(s, t.group);
      if (ImGui::MenuItem(i18n::tr("Link volume, pan, mute and solo"), nullptr, linked, !t.group.empty()))
        mixops::setGroupLink(a.doc, t.group, !linked);
      ui::Hint("Moving one member's fader, pan knob, mute or solo moves the whole group (the fader by the same number of dB)");
    }
    if (ImGui::MenuItem(i18n::tr("Auto colour group"), nullptr, false, mixops::groupMembers(s, t.group).size() >= 3))
      mixops::gradientColor(a.doc, mixops::groupMembers(s, t.group));
    if (changed()) {
      ImGui::EndMenu();
      return;
    }
    mixhideui::groupItem(a, t.group);  // GitHub #58: the group as one slim strip
    ImGui::EndMenu();
  }
  if (changed()) return;

  // ---- effects ----
  ImGui::Separator();
  if (ImGui::BeginMenu(i18n::tr("Insert effect"))) {
    effectItems([&a, id](const std::string& type) {
      const MixerTrack* m = a.doc.song().mixerTrack(id);
      for (int k = 0; m && k < kEffectSlots; ++k)
        if (m->slots[static_cast<size_t>(k)].plugin.empty()) {
          a.doc.setSlotPlugin(id, k, type);
          a.fxEditor = {id, k};
          return;
        }
      a.notify("All effect slots are in use", true);
    });
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Effect chain"))) {
    if (ImGui::MenuItem(i18n::tr("Copy effect chain"), keys::shownText("Ctrl+C"))) editCopy(a);
    if (ImGui::MenuItem(i18n::tr("Paste effect chain"), keys::shownText("Ctrl+V"), false, canPaste(a))) editPaste(a);
    if (ImGui::MenuItem(i18n::tr("Clear all effects"))) replaceChain(a, id, "clear effects", [](MixerTrack& m) { m.slots.assign(kEffectSlots, EffectSlot{}); });
    // Effect-chain presets from the preset library (yours and imported ones).
    if (ImGui::BeginMenu(i18n::tr("Load effect chain"))) {
      static std::vector<PresetEntry> chains;
      if (ImGui::IsWindowAppearing()) chains = listChains(presetRoot(a.configDir()));
      if (chains.empty()) ImGui::TextDisabled("%s", i18n::tr("No saved chains"));
      std::string folder;
      bool open = true;
      for (const auto& e : chains) {
        if (e.folder != folder) {
          if (!folder.empty() && open) ImGui::EndMenu();
          folder = e.folder;
          open = folder.empty() || ImGui::BeginMenu(folder.c_str());
        }
        if (!open) continue;
        if (ImGui::MenuItem(e.name.c_str())) {
          ChainPreset c;
          if (loadChain(e.file, c))
            replaceChain(a, id, "load effect chain", [&c](MixerTrack& m) {
              m.slots.assign(kEffectSlots, EffectSlot{});
              for (size_t k = 0; k < c.slots.size() && k < m.slots.size(); ++k) {
                m.slots[k].plugin = c.slots[k];
                if (k < c.mix.size()) m.slots[k].mix = c.mix[k];
              }
            });
        }
      }
      if (!folder.empty() && open) ImGui::EndMenu();
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(i18n::tr("Save effect chain"))) {
      static char buf[96] = "My chain";
      ImGui::SetNextItemWidth(200);
      bool go = ImGui::InputText("##chain", buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue);
      ImGui::SameLine();
      go = ui::PrimaryButton("Save") || go;
      if (go && buf[0]) {
        if (const MixerTrack* m = a.doc.song().mixerTrack(id)) {
          ChainPreset c;
          for (const auto& sl : m->slots) {
            c.slots.push_back(sl.plugin);
            c.mix.push_back(sl.mix);
          }
          a.notify(saveChain(presetRoot(a.configDir()), c, safePresetName(buf)) ? "Saved effect chain" : "Could not save the chain", false);
        }
        ImGui::CloseCurrentPopup();
      }
      ImGui::EndMenu();
    }
    ImGui::EndMenu();
  }
  if (changed()) return;

  // ---- layout and CPU ----
  ImGui::Separator();
  if (!master) {  // GitHub #58: hide the strip, or a slim one
    mixhideui::trackItems(a, id, selIds);
    if (changed()) return;
  }
  if (!livelook::active(a) && ImGui::BeginMenu(i18n::tr("Dock to"), !master)) {  // clips-audit (F9): Studio's mixer docking, not Clips' strips
    static const char* docks[] = {i18n::N_("Left"), i18n::N_("Middle"), i18n::N_("Right")};
    for (int k = 0; k < 3; ++k)
      if (ImGui::MenuItem(i18n::tr(docks[k]), nullptr, t.dock == k - 1)) mixops::setDock(a.doc, selIds, static_cast<MixerDock>(k - 1));
    ImGui::EndMenu();
  }
  if (subMenu(i18n::tr("CPU"), "mixmenu cpu")) {  // K-158: the CPU section with freeze and hibernate
    freezeui::mixerMenuItems(a, selIds);  // K-87
    if (freezable) ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Allow threaded processing"), nullptr, t.threaded)) mixops::setThreaded(a.doc, selIds, !t.threaded);
    if (ImGui::BeginMenu(i18n::tr("Track latency"))) {
      mixerLatencyMenu(a, id);
      ImGui::EndMenu();
    }
    ImGui::EndMenu();
  }
  if (changed()) return;
  {  // GitHub #46: the selected tracks move together; their routing follows them (core/TrackOrder.h)
    int lo = -1, hi = -1;
    for (ObjectId x : selIds)
      if (const int i = s.mixerIndex(x); i >= 1) lo = lo < 0 ? i : std::min(lo, i), hi = std::max(hi, i);
    if (ImGui::MenuItem(i18n::tr("Move left"), keys::label("mixer.moveLeft"), false, lo > 1))
      a.later([&a, selIds] { trackorder::stepMixerTracks(a.doc, selIds, -1); });
    devMenuItem("mixmenu moveleft");
    if (ImGui::MenuItem(i18n::tr("Move right"), keys::label("mixer.moveRight"), false, hi >= 1 && hi + 1 < static_cast<int>(s.mixer.size())))
      a.later([&a, selIds] { trackorder::stepMixerTracks(a.doc, selIds, 1); });
    devMenuItem("mixmenu moveright");
  }

  ImGui::Separator();
  if (ImGui::BeginMenu(many ? i18n::tr("Reset selected tracks") : i18n::tr("Reset track"))) {
    mixerResetItems(a, selIds);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Trim unused tracks at the end")))
    a.later([&a] {
      int n = ops::trimUnusedMixerTracks(a.doc);
      a.notify(n ? "Removed " + std::to_string(n) + " unused track(s)" : std::string("No unused tracks at the end"));
    });
  const bool del = ImGui::MenuItem(many ? i18n::tr("Delete selected tracks") : i18n::tr("Delete"), nullptr, false, !master);  // (no key deletes a track)
  devMenuItem("mixmenu delete");
  if (del)
    a.later([&a, selIds] {
      a.doc.beginGroup("delete mixer tracks");
      for (ObjectId x : selIds)
        if (x != a.doc.song().masterId()) a.doc.removeMixerTrack(x);
      a.doc.endGroup();
      a.mixerView.sel.clear();
    });
  collabchat::sendToChatMenuItem(a, makeMixerTrackAttachment(a.doc.song(), id));
}

void mixerSlotMenu(App& a, ObjectId track, int slot) {
  const Song& s = a.doc.song();
  const MixerTrack* t = s.mixerTrack(track);
  if (!t || slot < 0 || slot >= kEffectSlots) return;
  const EffectSlot& es = t->slots[static_cast<size_t>(slot)];
  const PluginInfo* info = findPlugin(es.plugin.type);
  menuTitle(("Slot " + std::to_string(slot + 1) + "  \xC2\xB7  " + (info ? info->name : std::string("empty"))).c_str());
  if (!info) {  // an empty slot: Insert alone
    if (ImGui::BeginMenu(i18n::tr("Insert"))) {
      effectItems([&a, track, slot](const std::string& type) {
        std::string xmWhy;
        if (!type.empty() && !xm::canAddMixerEffect(a.doc.song(), &xmWhy)) {
          a.notify(xmWhy, true);
          return;
        }
        a.doc.setSlotPlugin(track, slot, type);
        a.fxEditor = {track, slot};
      }, es.plugin.type);
      ImGui::EndMenu();
    }
    return;
  }
  // K-77: open, replace and presets, switches, arrange, reset and remove last.
  if (ImGui::MenuItem(i18n::tr("Open editor"))) a.fxEditor = {track, slot};
  if (isHostedType(es.plugin.type) && ImGui::MenuItem(i18n::tr("Gridline panel (parameters, settings)"))) showHostedPanel(a, PluginTarget{track, slot});
  ImGui::Separator();
  if (ImGui::BeginMenu(i18n::tr("Replace"))) {
    effectItems([&a, track, slot](const std::string& type) {
      std::string xmWhy;
      if (!type.empty() && !xm::canAddMixerEffect(a.doc.song(), &xmWhy)) {
        a.notify(xmWhy, true);
        return;
      }
      a.doc.setSlotPlugin(track, slot, type);
      a.fxEditor = {track, slot};
    }, es.plugin.type);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Presets and state"))) {
    pluginWindowMenu(a, track, slot);
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Bypass"), nullptr, !es.enabled)) ops::setSlotEnabled(a.doc, track, slot, !es.enabled);
  if (ImGui::BeginMenu(i18n::tr("Enable switch"))) {  // automation / remote control of the slot's on/off switch
    knobContextMenu(a, slotEnableParam(track, slot));
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Mix"))) {
    knobContextMenu(a, slotMixParam(track, slot));
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Move up"), nullptr, false, slot > 0)) a.doc.moveSlot(track, slot, slot - 1);
  if (ImGui::MenuItem(i18n::tr("Move down"), nullptr, false, slot + 1 < kEffectSlots)) a.doc.moveSlot(track, slot, slot + 1);
  if (ImGui::BeginMenu(i18n::tr("Move to track"))) {
    for (size_t i = 0; i < s.mixer.size(); ++i) {
      if (s.mixer[i].id == track) continue;
      std::string label = (i == 0 ? std::string("Master") : std::to_string(i) + "  " + mixerTrackName(s, i)) + "##mv" + std::to_string(i);
      int k = -1;
      for (int q = 0; q < kEffectSlots && k < 0; ++q)
        if (s.mixer[i].slots[static_cast<size_t>(q)].plugin.empty()) k = q;
      if (ImGui::MenuItem(label.c_str(), nullptr, false, k >= 0))  // next frame: the mixer draws this in its slot loops
        a.later([&a, track, slot, to = s.mixer[i].id, k, copy = ImGui::GetIO().KeyCtrl] { mixops::moveSlotTo(a.doc, track, slot, to, k, copy); });
    }
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Reset to default"))) {
    PluginState d = defaultPluginState(es.plugin.type);
    setPluginState(a, PluginTarget{track, slot}, d, "reset effect");
  }
  if (ImGui::MenuItem(i18n::tr("Remove"))) a.doc.setSlotPlugin(track, slot, "");
  collabchat::sendToChatMenuItem(a, makePluginAttachment(a.doc.song(), track, slot));
}

// -------------------------------------------------------------------- knob ----

// K-112c: the Live knob menu's own rows.
ObjectId knobNewLane(App& a, ParamId pid) { return createAutomationClip(a, pid, true); }

std::set<ObjectId> knobMutedAutomation(const App& a, ParamId pid) {
  const Song& s = a.doc.song();
  std::set<ObjectId> off;
  for (const Clip& c : s.playlist)
    if (c.kind == ClipKind::Automation && c.muted)
      if (const AutomationClip* ac = s.automation(c.source); ac && ac->owner == pid.owner && ac->index == pid.index) off.insert(c.id);
  return off;
}

int knobReenable(App& a, ParamId pid) {
  const std::set<ObjectId> off = knobMutedAutomation(a, pid);
  if (!off.empty()) ops::muteClips(a.doc, off, 0);
  return static_cast<int>(off.size());
}

void knobCopyName(App& a, ParamId pid) {
  const std::string name = paramDisplayName(a.doc.song(), pid);
  ImGui::SetClipboardText(name.c_str());
  a.notify(std::string(i18n::tr("Copied: ")) + name);
}

void knobContextMenu(App& a, ParamId pid) {
  static double valueClip = 0;
  static bool hasClip = false;
  auto d = describeParam(a.doc.song(), pid);
  auto v = getParam(a.doc.song(), pid);
  if (!d || !v) return;
  if (livelook::active(a)) {  // N49-11: the reference's Reset (to the default value) heads the menu
    if (ImGui::MenuItem(i18n::tr("Reset"), nullptr, false, *v != d->def)) a.doc.setParam(pid, d->def, false);
    ImGui::Separator();
  }
  if (ImGui::MenuItem(i18n::tr("Copy value"))) valueClip = d->toNormalized(*v), hasClip = true;
  if (ImGui::MenuItem(i18n::tr("Paste value"), nullptr, false, hasClip)) a.doc.setParam(pid, d->fromNormalized(valueClip), false);
  if (ImGui::MenuItem(i18n::tr("Copy note reference"))) noteref::copyParamRef(a, pid);  // c080: paste it into a note
  if (d->kind == ParamKind::Continuous && ImGui::BeginMenu(i18n::tr("Set to"))) {
    if (ImGui::MenuItem(i18n::tr("Minimum"))) a.doc.setParam(pid, d->min, false);
    if (ImGui::MenuItem(i18n::tr("Centre"))) a.doc.setParam(pid, d->fromNormalized(0.5), false);
    if (ImGui::MenuItem(i18n::tr("Maximum"))) a.doc.setParam(pid, d->max, false);
    ImGui::EndMenu();
  }
  ImGui::Separator();
  automationMenuItems(a, pid);  // J-5: create / edit automation, edit events, record
  if (livelook::active(a)) {
    // K-112c (Live): the control's curve on a lane of its own; its switched-off clips back on; its name.
    if (ImGui::MenuItem(i18n::tr("Show automation in a new lane"))) knobNewLane(a, pid);
    if (ImGui::MenuItem(i18n::tr("Re-enable automation"), nullptr, false, !knobMutedAutomation(a, pid).empty())) knobReenable(a, pid);
    ui::Hint("Switches this control's muted automation clips back on");
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Copy the parameter's name"))) knobCopyName(a, pid);
  }
  ImGui::Separator();
  // 0.7.8: every modulation source in one Modulate submenu (LFO, Chaos, Random, Macro, Controller plugin).
  if (packs::modulation::drawLinkMenu(a, pid)) ImGui::Separator();
  remoteLinkMenuItems(a, pid);  // MIDI remote control (MidiUi.cpp)
  menuparity::knobItems(a, pid);  // J-27: tempo presets
  collabchat::sendToChatMenuItem(a, makeParamAttachment(a.doc.song(), pid));
}

// ------------------------------------------------------------ plugin window ----

namespace {
PluginState stateClip;

// K-435: the whole state, as a library preset holds it (its data too: a sampler's samples, a Tracker
// Sampler's instrument), with the samples Gridline made for it carried beside the file. Before, only
// the parameters were written and a loaded file kept the current sound. An installed plugin's own
// preset formats (.vstpreset, .aupreset, .fxp, ...) are written in that format.
bool writePresetFile(const std::string& path, const PluginState& st, int* carried) {
  if (isHostedType(st.type) && host::presets::isPluginPresetExtension(path)) return host::presets::exportToFile(st, path);
  return savePresetFile(path, st, "", true, carried);
}

bool readPresetFile(const std::string& path, const std::string& type, PluginState& out) {
  if (loadPreset(path, type, out)) {
    normalizePluginState(out);
    return true;
  }
  std::string ext = fs::u8path(path).extension().u8string();
  for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  if (ext == ".fst") {
    flp::PresetResult r;
    if (flp::importFlPreset(path, r, flp::defaultFactoryData()) && r.kind == flp::PresetResult::Plugin && r.state.type == type) {
      out = r.state;
      normalizePluginState(out);
      return true;
    }
  }
  return false;
}
}  // namespace

void savePresetDialog(App& a, ObjectId owner, int slot) {
  const PluginTarget t{owner, slot};
  const PluginState* st = t.state(a.doc.song());
  const PluginInfo* info = t.info(a.doc.song());
  if (!st || !info) return;
  PluginState copy = *st;
  if (isHostedType(info->type)) {
    if (host::HostedInstance* hi = hostedInstanceFor(a, t); hi && !hi->crashed()) {
      std::string liveData;
      if (hi->captureState(liveData) && !liveData.empty()) copy.data = liveData;
    }
  }
  std::vector<std::string> exts = {".json"};
  std::string defExt = ".json";
  if (isHostedType(info->type)) {
    const host::presets::Format nf = host::presets::nativeFormatForType(info->type);
    const char* ne = host::presets::formatExtension(nf);
    if (ne && *ne) {
      defExt = ne;
      exts = {ne, ".json", ".vstpreset", ".aupreset", ".fxp", ".fxb", ".clap-preset"};
    }
  }
  fileDialog(a, "Save preset", true, exts, info->name + " preset" + defExt, [&a, copy, defExt](const std::string& p) {
    std::string path = fs::u8path(p).extension().empty() ? p + defExt : p;
    int carried = 0;
    const bool ok = writePresetFile(path, copy, &carried);
    std::string msg = ok ? std::string(i18n::tr("Saved preset ")) + fs::u8path(path).filename().u8string() : std::string(i18n::tr("Could not save preset"));
    if (ok && carried > 0) msg += std::string(" ") + i18n::tr("(its samples are in the folder beside it)");
    a.notify(msg, !ok);
  });
}

void loadPresetDialog(App& a, ObjectId owner, int slot) {
  const PluginTarget t{owner, slot};
  const PluginInfo* info = t.info(a.doc.song());
  if (!info) return;
  const std::string type = info->type;
  std::vector<std::string> exts = {".json", ".fst"};
  if (type == packs::plasma::kType) exts = {".json", ".plasmapreset", ".serumpreset", ".fxp", ".fst"};
  else if (isHostedType(type)) exts = {".vstpreset", ".aupreset", ".fxp", ".fxb", ".clap-preset", ".clappreset", ".json", ".fst"};
  fileDialog(a, "Load preset", false, exts, "", [&a, t, type](const std::string& p) {
    PluginState ns;
    const PluginState* cur = t.state(a.doc.song());
    if (!cur || !readPresetFile(p, type, ns)) {
      a.notify("That file is not a preset for this plugin", true);
      return;
    }
    // (a file with no data of its own, or an installed plugin's .json preset of an older Gridline: the current sound stays)
    if (ns.data.empty() || (isHostedType(type) && !host::presets::isPluginPresetExtension(p))) ns.data = cur->data;
    setPluginState(a, t, ns, "load preset");
    pui::presetLoaded(t, type, fs::u8path(p).stem().u8string());  // the header shows the file's name
  });
}

void swapDeviceItems(App& a, ObjectId owner, int slot) {
  const PluginTarget t{owner, slot};
  const PluginInfo* info = t.info(a.doc.song());
  const std::string cur = info ? info->type : std::string();
  if (slot < 0) {
    instrumentItems([&a, owner](const std::string& type) { replaceInstrumentPick(a, owner, type); }, cur);
  } else {
    effectItems([&a, owner, slot](const std::string& type) {
      if (a.doc.setSlotPlugin(owner, slot, type)) pui::pluginReplaced(PluginTarget{owner, slot});
    }, cur);
  }
}

void pluginWindowMenu(App& a, ObjectId owner, int slot) { pluginWindowMenu(a, owner, slot, false); }

void pluginWindowMenu(App& a, ObjectId owner, int slot, bool clipsDevice) { pluginWindowMenu(a, owner, slot, clipsDevice, false); }

void pluginWindowMenu(App& a, ObjectId owner, int slot, bool clipsDevice, bool clipWindow) {
  // clips-audit (F5): in Clips a device's floating window has the device band's menu (no piano roll,
  // channel routing or rack rows of Studio's channel window)
  if (livelook::active(a) && !clipWindow) clipsDevice = true;
  const Song& s = a.doc.song();
  PluginTarget t{owner, slot};
  const PluginState* st = t.state(s);
  const PluginInfo* info = t.info(s);
  if (!st || !info) return;
  menuTitle(info->name.c_str());
  // The library's presets of this plugin, read from disk when the menu opens (not every frame it is
  // drawn): a save, import or delete shows the next time the menu opens.
  static std::vector<PresetEntry> presetCache;
  static std::string presetCacheKey;
  {
    const std::string key = a.configDir() + "\n" + info->type;
    if (key != presetCacheKey || ImGui::IsWindowAppearing()) presetCache = listPresets(presetRoot(a.configDir()), info->type), presetCacheKey = key;
  }
  const auto& userPresets = presetCache;
  const bool hasPresets = !info->presets.empty() || !userPresets.empty() ||
                          (info->type == packs::plasma::kType && !packs::plasma::factoryDataPresets().empty());
  if (ImGui::BeginMenu(i18n::tr("Presets"), hasPresets)) {
    for (size_t i = 0; i < info->presets.size(); ++i)
      if (ImGui::MenuItem(info->presets[i].name.c_str())) {
        if (isHostedType(info->type)) {  // the plugin's own programs
          if (selectHostedProgram(a, t, static_cast<int>(i))) pui::presetLoaded(t, info->type, info->presets[i].name, static_cast<int>(i));
          continue;
        }
        PluginState ns = presetStateKeepingData(*info, i, st->data);
        setPluginState(a, t, ns, "load preset");
        pui::presetLoaded(t, info->type, info->presets[i].name, static_cast<int>(i));  // the header shows it and steps on from it
      }
    if (info->type == packs::plasma::kType) {
      for (const auto& dp : packs::plasma::factoryDataPresets())
        if (ImGui::MenuItem(dp.name.c_str())) {
          PluginState ns = defaultPluginState(packs::plasma::kType);
          for (const auto& [k, v] : dp.values)
            if (k >= 0 && static_cast<size_t>(k) < ns.params.size()) ns.params[static_cast<size_t>(k)] = v;
          ns.data = dp.data;
          setPluginState(a, t, ns, "load preset");
          pui::presetLoaded(t, info->type, dp.name);
        }
    }
    if (!userPresets.empty()) {
      ImGui::SeparatorText(i18n::tr("Library"));
      for (size_t i = 0; i < userPresets.size() && i < 120; ++i) {
        const std::string lbl = userPresets[i].folder.empty() ? userPresets[i].name : userPresets[i].folder + "/" + userPresets[i].name;
        if (ImGui::MenuItem((lbl + "##u" + std::to_string(i)).c_str())) {
          PluginState ns;
          if (loadPreset(userPresets[i].file, info->type, ns)) {
            if (ns.data.empty()) ns.data = st->data;
            setPluginState(a, t, ns, "load preset");
            pui::presetLoaded(t, info->type, userPresets[i].name);
          }
        }
      }
    }
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Load preset from file..."))) loadPresetDialog(a, owner, slot);
  if (ImGui::MenuItem(i18n::tr("Save preset to file..."))) savePresetDialog(a, owner, slot);
  // K-408: Import from URL directly into any audio-loading plugin (plus URL source metadata).
  if (urlimportui::pluginLoadsAudio(info->type)) {
    ImGui::Separator();
    const char* urlKey = keys::label("file.importUrl");
    if (info->type == "gl.platter") {
      if (ImGui::MenuItem(i18n::tr("Import from URL (Deck A)..."), urlKey)) urlimportui::openForPlugin(a, t, 0);
      if (ImGui::MenuItem(i18n::tr("Import from URL (Deck B)..."))) urlimportui::openForPlugin(a, t, 1);
    } else {
      if (ImGui::MenuItem(i18n::tr("Import from URL..."), urlKey)) urlimportui::openForPlugin(a, t, 0);
    }
    const std::string audioPath = urlimportui::pluginAudioPath(*st);
    urlimport::Source src;
    if (!audioPath.empty() && urlimport::readSource(audioPath, src)) {
      if (ImGui::BeginMenu(i18n::tr("URL source"))) {
        if (!src.title.empty()) ImGui::MenuItem(src.title.c_str(), nullptr, false, false);
        std::string meta = src.uploader;
        const std::string site = src.site.empty() ? urlimport::hostOf(src.url) : src.site;
        if (!site.empty()) meta += (meta.empty() ? "" : " · ") + site;
        if (src.duration > 0) meta += (meta.empty() ? "" : " · ") + urlimport::formatTime(src.duration);
        if (!meta.empty()) ImGui::MenuItem(meta.c_str(), nullptr, false, false);
        if (!src.url.empty()) {
          ImGui::Separator();
          if (ImGui::MenuItem(i18n::tr("Copy link"))) ImGui::SetClipboardText(src.url.c_str());
        }
        ImGui::EndMenu();
      }
    }
  }
  // 0.7.8: an installed plugin's interface inside Gridline or in a window of its own (kept for the plugin).
  if (host::HostedInstance* hi = isHostedType(info->type) ? hostedInstanceFor(a, t) : nullptr; hi && !hi->crashed() && hi->backend()->editorAvailable()) {
    ImGui::Separator();
    const bool inside = hostedui::opensInside(a, t);
#if defined(__APPLE__)
    const bool movable = !hi->sandboxed();  // the sandbox process shows it in a window of its own
#else
    const bool movable = true;
#endif
    if (ImGui::MenuItem(i18n::tr("Open in a window of its own"), nullptr, !inside, movable))
      a.later([&a, t, inside] { hostedui::putInterfaceInside(a, t, !inside); });
    ui::Hint(inside ? "This plugin's interface opens in a window of its own from now on (Settings > Interface sets it for every plugin)"
                    : "This plugin's interface opens inside Gridline from now on (Settings > Interface sets it for every plugin)");
    if (ImGui::MenuItem(i18n::tr("Parameters and settings..."))) a.later([&a, t] { showHostedPanel(a, t); });
    ui::Hint("Gridline's panel for this plugin: every parameter, processing options, the sandbox, MIDI and outputs");
  }
  if (slot < 0 && !clipsDevice && !clipWindow) {  // K-279: the channel window's header row (colour, name, instrument, mixer track)
    const bool shown = a.settings.getBool("ui.channelHeader");
    if (ImGui::MenuItem(i18n::tr("Show channel header"), nullptr, shown)) a.settings.set("ui.channelHeader", !shown);
    ui::Hint("The row with the channel's colour, name, instrument and mixer track above the pages");
  }
  if (ImGui::MenuItem(i18n::tr("Copy state"))) stateClip = *st;
  if (ImGui::MenuItem(i18n::tr("Paste state"), nullptr, false, stateClip.type == st->type)) {
    PluginState ns = stateClip;
    ns.data = st->data;
    setPluginState(a, t, ns, "paste plugin state");
  }
  if (ImGui::MenuItem(i18n::tr("Randomize"))) {
    static std::mt19937 rng(12345);
    PluginState ns = *st;
    for (size_t i = 0; i < ns.params.size() && i < info->params.size(); ++i) {
      const ParamDesc& d = info->params[i];
      double n = std::uniform_real_distribution<double>(0.0, 1.0)(rng);
      // Keep levels moderate: output/volume-like parameters stay at their defaults.
      std::string nm = d.name;
      for (char& c : nm) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      if (nm.find("volume") != std::string::npos || nm.find("output") != std::string::npos || nm.find("gain") != std::string::npos) continue;
      ns.params[i] = static_cast<float>(d.clamp(d.fromNormalized(n)));
    }
    setPluginState(a, t, ns, "randomize plugin");
  }
  if (ImGui::MenuItem(i18n::tr("Reset to default"))) {
    PluginState ns = defaultPluginState(info->type);
    ns.data = st->data;
    setPluginState(a, t, ns, "reset plugin");
    pui::presetLoaded(t, info->type, "");  // the header shows "Default" again
  }
  if (a.singlePlugin) return;  // J-131: the plugin alone in another host
  ImGui::Separator();
  if (t.isChannel() && clipsDevice) {  // N58-06: the track's instrument
    const Channel* c = s.channel(owner);
    if (ImGui::BeginMenu(i18n::tr("Replace instrument"))) {
      instrumentItems([&a, owner](const std::string& type) { replaceInstrumentPick(a, owner, type); }, info->type);
      ImGui::EndMenu();
    }
    // Checkpoint 60 (N59-10): a row with an ellipsis opens its prompt (no submenu arrow as well).
    if (ImGui::MenuItem(i18n::tr("Rename...")))
      openPrompt("Rename instrument", c->name, [&a, owner](const std::string& n) { a.doc.renameChannel(owner, n); });
    if (ImGui::MenuItem(i18n::tr("Delete instrument"))) a.later([&a, owner] { a.doc.removeChannel(owner); });
    menuparity::printItems(a, owner, true);  // K-438: what its sequencers play, into the pattern
  } else if (t.isChannel()) {
    const Channel* c = s.channel(owner);
    if (ImGui::MenuItem(i18n::tr("Piano roll"), keys::label("view.pianoRoll"))) a.openPianoRoll(owner);
    menuparity::printItems(a, owner, true);  // K-438: what its sequencers play, into the pattern
    if (ImGui::BeginMenu(i18n::tr("Replace instrument"))) {
      instrumentItems([&a, owner](const std::string& type) {
        replaceInstrumentPick(a, owner, type);
      }, info->type);
      ImGui::EndMenu();
    }
    if (chanroute::menuItem(keys::label("rack.routeFree"))) chanroute::routeToFree(a, owner);  // J-195
    if (ImGui::MenuItem(i18n::tr("Clone channel"))) a.selectChannel(a.doc.cloneChannel(owner));
    if (ImGui::BeginMenu(i18n::tr("Rename..."))) {
      renameField(c->name, [&a, owner](const std::string& n) { a.doc.renameChannel(owner, n); });
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(i18n::tr("Colour"))) {
      uint32_t col;
      if (colorGrid(&col)) ops::setChannelsColor(a.doc, {owner}, col);
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(i18n::tr("Delete channel"))) a.later([&a, owner] { a.doc.removeChannel(owner); });  // the window still draws the channel
  } else {
    const MixerTrack* m = s.mixerTrack(owner);
    bool enabled = m && m->slots[static_cast<size_t>(slot)].enabled;
    if (ImGui::BeginMenu(i18n::tr("Replace effect"))) {
      effectItems([&a, owner, slot](const std::string& type) {
        if (a.doc.setSlotPlugin(owner, slot, type)) pui::pluginReplaced(PluginTarget{owner, slot});  // J-213
      }, info->type);
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(clipsDevice ? (enabled ? i18n::tr("Deactivate") : i18n::tr("Activate")) : enabled ? i18n::tr("Disable") : i18n::tr("Enable")))
      ops::setSlotEnabled(a.doc, owner, slot, !enabled);
    if (ImGui::MenuItem(clipsDevice ? i18n::tr("Move left") : i18n::tr("Move up"), nullptr, false, slot > 0)) {
      a.doc.moveSlot(owner, slot, slot - 1);
      a.fxEditor = {owner, slot - 1};
    }
    if (ImGui::MenuItem(clipsDevice ? i18n::tr("Move right") : i18n::tr("Move down"), nullptr, false, slot + 1 < kEffectSlots)) {
      a.doc.moveSlot(owner, slot, slot + 1);
      a.fxEditor = {owner, slot + 1};
    }
    if (!clipsDevice && ImGui::MenuItem(i18n::tr("Remove effect"))) a.doc.setSlotPlugin(owner, slot, "");  // (Clips: Delete, above)
  }
  collabchat::sendToChatMenuItem(a, makePluginAttachment(a.doc.song(), owner, slot));
  if (clipsDevice || clipWindow) return;  // N58-06: docked in the device band: no editor size, no window to close
  ImGui::Separator();
  if (info->type == "gl.edison") packs::drawLoupeSizeMenu(a);  // K-421: Loupe native size / scale menu
  else if (!isHostedType(info->type)) edzoomui::sizeMenu(a, info->type, t.isChannel() ? "channelsettings" : "fxeditor");  // K-19
  if (ImGui::MenuItem(i18n::tr("Close window"))) {
    if (t.isChannel())
      a.settingsChannel = kNoId;
    else
      a.fxEditor = {kNoId, -1};
  }
}

// ------------------------------------------------------------- dev screenshots ----

namespace {
void drawDevMenuBody(App& a, const std::string& name);

// K-158: the whole tree of a menu, every submenu entered (nothing runs, nothing is drawn on screen):
// one line per row, "Parent > Child > Item", submenus end in " >". The menu checks compare it with
// the rows the menu had before, so a row that moved into a submenu is still found.
struct TreeWalker : imhook::MenuWalker {
  std::vector<std::string> path;
  std::string out;
  static std::string strip(const char* l) {
    std::string s = l ? l : "";
    if (size_t k = s.find("##"); k != std::string::npos) s.resize(k);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
  }
  std::string prefix() const {
    std::string p;
    for (const auto& x : path) p += x + " > ";
    return p;
  }
  bool beginMenu(const char* label, bool) override {
    const std::string l = strip(label);
    out += prefix() + l + " >\n";
    path.push_back(l);
    return path.size() < 6;  // deep pickers (folders of folders) stop here
  }
  void endMenu() override {
    if (!path.empty()) path.pop_back();
  }
  bool menuItem(const char* label, const char*, bool, bool) override {
    const std::string l = strip(label);
    if (!l.empty()) out += prefix() + l + "\n";
    return false;
  }
};

void dumpDevMenuTree(App& a, const std::string& name) {
  focusguard::Keep keep;  // 0.7.8: the walk leaves the focus and the active item alone (FocusGuard.h)
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->Pos);
  ImGui::SetNextWindowSize(ImVec2(820, 600));
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::SetNextWindowBgAlpha(0.0f);
  ImGui::Begin("##devmenutree", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus |
                   ImGuiWindowFlags_NoDocking);
  ImGui::PushClipRect(ImVec2(-8, -8), ImVec2(-8, -8), false);
  TreeWalker w;
  secrets::NoAccess noSecrets;  // K-327: a walk lists items, it reads no secret
  imhook::setMenuWalker(&w);
  drawDevMenuBody(a, name);
  imhook::setMenuWalker(nullptr);
  ImGui::PopClipRect();
  ImGui::End();
  std::printf("MENUTREE BEGIN %s\n%sMENUTREE END\n", name.c_str(), w.out.c_str());
  std::fflush(stdout);
}
}  // namespace

namespace {
int gDevMenuFrames = 0;       // frames since the dev menu was (re)opened
std::string gDevMenuShown;    // K-459: "devmenu <name>": the menu opened during a scripted run
}  // namespace

void devMenuShow(const std::string& name) {
  gDevMenuShown = name;
  gDevMenuFrames = 0;
}
const std::string& devMenuShown() { return gDevMenuShown; }

void drawDevMenu(App& a, const std::string& name) {
  int& frames = gDevMenuFrames;
  if (frames++ == 2) ImGui::OpenPopup("##devmenu");
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + 60, vp->WorkPos.y + 70));
  // Pinned position: keep a tall menu on screen (it scrolls, as a real popup clamped to the display does).
  ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(vp->WorkSize.x - 70, vp->WorkSize.y - 78));
  if (!ImGui::BeginPopup("##devmenu")) return;
  // K-77: once the menu has settled, its text is also written to stdout (ImGui's own text log:
  // items one per line, "(shortcut)", "label >" for submenus, "---label" for headings and a
  // dashed line for separators), so tests can check each menu's order.
  const bool dump = frames == 6;
  if (dump) ImGui::LogToBuffer();
  drawDevMenuBody(a, name);
  if (dump) {
    std::printf("MENUDUMP BEGIN %s\n%s\nMENUDUMP END\n", name.c_str(), GImGui->LogBuffer.c_str());
    // K-158: the popup's height as it wants to be (its content plus padding, before any clamp to the
    // screen) and as drawn, in pixels at the current interface size.
    const ImGuiWindow* w = ImGui::GetCurrentWindow();
    const float want = w->ContentSizeIdeal.y + w->WindowPadding.y * 2.0f;
    std::printf("MENUSIZE %s %.0f %.0f %.0f\n", name.c_str(), w->SizeFull.x, want, w->SizeFull.y);
    std::fflush(stdout);
    ImGui::LogFinish();
  }
  ImGui::EndPopup();
  if (dump) dumpDevMenuTree(a, name);
}

namespace {
void drawDevMenuBody(App& a, const std::string& name) {
  const Song& s = a.doc.song();
  ObjectId ch = a.selChannel, pat = a.curPattern;
  if (name == "file") menuFile(a);
  else if (name == "edit") menuEdit(a);
  else if (name == "add") menuAdd(a);
  else if (name == "patterns") menuPatterns(a);
  else if (name == "view") menuView(a);
  else if (name == "layouts") layoutui::viewLayoutMenu(a);  // K-130: View > Window layout
  else if (name == "options") menuOptions(a);
  else if (name == "tools") menuTools(a);
  else if (name == "help") menuHelp(a);
  else if (name == "channel") channelContextMenu(a, ch);
  else if (name == "chsample") {  // K-158: the first channel playing a sample file (its menu is the longest)
    for (const auto& c : s.channels)
      if (const PluginInfo* pi = findPlugin(c.plugin.type); pi && pi->usesSample && !c.plugin.data.empty() && c.plugin.data[0] != '{') {
        channelContextMenu(a, c.id);
        break;
      }
  }
  else if (name == "rack") rackOptionsMenu(a);
  else if (name == "pattern") patternContextMenu(a, pat);
  else if (name == "track") {  // the first audio track when there is one (PL-08 screenshots)
    int t = 0;
    for (int k = 0; k < static_cast<int>(a.doc.song().tracks.size()); ++k)
      if (trackmodes::modeOf(a.doc.song(), k) == TrackMode::Audio) {
        t = k;
        break;
      }
    playlistTrackMenu(a, t);
  }
  else if (name == "clip") { if (!s.playlist.empty()) clipContextMenu(a, s.playlist[0].id); }
  else if (name == "playlist") playlistOptionsMenu(a);
  else if (name == "piano") pianoRollMenu(a);
  else if (name == "pianotools") pianoToolItems(a);
  else if (name == "pianoselect") pianoSelectItems(a);
  else if (name == "marker") markerMenu(a, 0);
  else if (name == "markers") markerAddItems(a);
  else if (name == "mixer") mixerTrackMenu(a, s.mixer.size() > 1 ? 1 : 0);
  else if (name.rfind("icons", 0) == 0) {  // J-211: the icon picker ("icons", "icons:<search>", "icons@<category>")
    if (ImGui::IsWindowAppearing()) trackicons::devPreset(name.size() > 6 && name[5] == ':' ? name.c_str() + 6 : "",
                                                           name.size() > 6 && name[5] == '@' ? std::atoi(name.c_str() + 6) : -2);
    int out = 0;
    trackicons::picker(s.mixer.size() > 1 ? s.mixer[1].icon : 0, &out);
  }
  else if (name == "slot") {  // the first insert slot holding an effect (else insert 1, slot 1)
    ObjectId tr = s.mixer.size() > 1 ? s.mixer[1].id : kNoId;
    int sl = 0;
    bool found = false;
    for (size_t i = 1; i < s.mixer.size() && !found; ++i)
      for (int k = 0; k < kEffectSlots && !found; ++k)
        if (!s.mixer[i].slots[static_cast<size_t>(k)].plugin.empty()) tr = s.mixer[i].id, sl = k, found = true;
    if (tr != kNoId) mixerSlotMenu(a, tr, sl);
  }
  else if (name == "knob") knobContextMenu(a, channelParam(ch, ChannelParam::Volume));
  else if (name == "plugin") pluginWindowMenu(a, ch, -1);
  else if (name == "record") recordOptionsMenu(a);  // J-8 / J-17
  else if (name == "typing") typingKeyboardMenu(a);  // K-113
  else if (name == "patclip") {  // K-112: the whole playlist menu of the first pattern clip
    for (const auto& c : s.playlist)
      if (c.kind == ClipKind::Pattern) {
        devArrangementClipMenu(a, c.id);
        break;
      }
  }
  else if (name == "device") livelook::devDeviceMenu(a);  // K-112: the Live device band's title bar menu
  else if (name == "arrclip") {  // K-158: the whole playlist menu of the first audio clip
    for (const auto& c : s.playlist)
      if (c.kind == ClipKind::Audio) {
        devArrangementClipMenu(a, c.id);
        break;
      }
  }
  else if (name == "autoclip") {  // K-456: the whole playlist menu of the first automation clip
    for (const auto& c : s.playlist)
      if (c.kind == ClipKind::Automation) {
        devArrangementClipMenu(a, c.id);
        break;
      }
  }
  else if (name == "cliplevels") {  // K-456: the first audio clip's "Gain, pan, pitch and fades" submenu body
    for (const auto& c : s.playlist)
      if (c.kind == ClipKind::Audio) {
        devClipLevelFields(a, c.id);
        break;
      }
  }
  else if (name == "audioclip") {                   // J-8: first audio clip
    for (const auto& c : s.playlist)
      if (c.kind == ClipKind::Audio) {
        audioClipMenu(a, c.id);
        break;
      }
  }
  else if (name == "chop") {  // PL-13: the Chop submenu of the last audio (else first) clip
    ObjectId id = s.playlist.empty() ? kNoId : s.playlist[0].id;
    for (const auto& c : s.playlist)
      if (c.kind == ClipKind::Audio) id = c.id;
    if (id != kNoId) chopui::clipMenuItems(a, id);
  } else if (name == "timesel") chopui::timeSelectionItems(a);  // PL-13
  else if (name == "audiosource") {  // J-82: picker menu of the first audio clip source
    a.playlist.pickerTab = 1;
    for (const auto& c : s.channels)
      if (ops::isAudioClipSource(c)) {
        audioSourceMenu(a, c.id);
        break;
      }
  } else if (name == "autosource") {  // J-82: picker menu of the first automation clip
    a.playlist.pickerTab = 2;
    if (!s.automations.empty()) automationSourceMenu(a, s.automations[0].id);
  } else if (name == "patternsource") patternSourceMenu(a, pat);  // J-82
  else ImGui::TextDisabled(i18n::tr("Unknown menu: %s"), name.c_str());
}
}  // namespace

}  // namespace gl
