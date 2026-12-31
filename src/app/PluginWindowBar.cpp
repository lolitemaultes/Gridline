// Gridline — control bar, settings panel and routing of installed plugins'
// windows (see PluginWindowBar.h). Window-system independent.
#include "PluginWindowBar.h"
#include "ModLearn.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <utility>
#include "../core/I18n.h"
#include "../host/HostedPlugins.h"
#include "../host/PluginPrefs.h"
#include "App.h"
#include "ChannelRoute.h"
#include "HostedUi.h"
#include "HostedUiPages.h"
#include "LayoutPresets.h"
#include "Theme.h"
#include "TrackerEditors.h"
#include "Widgets.h"
#include "Windows.h"
#include "../../third_party/imgui/imgui.h"

namespace gl {

namespace lay = host::layout;

namespace {

// Control bar look (slate wrapper roles, drawn by Gridline). K-177: from the theme's dark
// faces (the stock dark slate by default, in both modes), so the bar follows brightness down
// to pitch black, contrast and white text instead of staying a fixed slate.
struct BarLook {
  const theme::Palette& D = theme::darkFaces();
  ImU32 top = D.surface800, bottom = theme::mix(D.surface900, D.surface950, 0.2f), edge = theme::mix(D.line, D.ink, 0.15f);
  ImU32 text = D.whiteGlyphs ? D.text : theme::mix(D.text, D.paper, 0.35f), dim = D.textDim, faint = theme::mix(D.textFaint, D.surface950, 0.15f);
  ImU32 btn = theme::mix(D.surface950, D.surface900, 0.3f), btnHov = D.surface900;
  ImU32 btnOn = theme::tweaks().accent != theme::Tweaks::kKeep ? D.accent : theme::rgb(0x3D63DD);  // selection blue unless an accent is chosen
  ImU32 lcd = theme::mix(D.field, D.ink, 0.35f), lcdText = D.whiteGlyphs ? D.text : theme::rgb(0x9FE0A8);  // LCD green (role)
  float darker = std::max(0.0f, -theme::brightnessAmount(theme::tweaks().brightness));  // 1 = pitch black
  ImU32 led = theme::rgb(0x4CD964), ledOff = theme::mix(theme::rgb(0x55402F), D.surface950, darker * 0.6f);  // LED roles
  ImU32 warn = theme::rgb(0xE5484D);
  ImU32 panel = D.surface950;
};

using Key = std::pair<const App*, uint64_t>;

std::map<Key, bool>& channelBypass() {  // instruments bypassed from the bar (plugin's own bypass)
  static std::map<Key, bool> m;
  return m;
}
std::set<Key>& panelRequested() {  // targets whose Gridline panel was asked for explicitly
  static std::set<Key> s;
  return s;
}
std::map<Key, double>& reopen() {  // targets to show again once their new instance runs
  static std::map<Key, double> m;
  return m;
}

std::string gDevPress;  // dev: a bar button pressed by name ("prev", "sandbox", ...) the next time a bar draws it

bool barButton(const char* id, const lay::Rect& r, float y0) {
  ImGui::SetCursorPos(ImVec2(static_cast<float>(r.x), y0 + static_cast<float>(r.y)));
  const bool hit = ImGui::InvisibleButton(id, ImVec2(static_cast<float>(r.w), static_cast<float>(r.h)));
  if (!gDevPress.empty() && gDevPress == id + 2) {
    gDevPress.clear();
    return true;
  }
  return hit;
}

void boxAt(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 fill, ImU32 edge) {
  dl->AddRectFilled(p0, p1, fill, 3.0f);
  dl->AddRect(p0, p1, edge, 3.0f);
}

void centredText(ImDrawList* dl, ImFont* f, float size, ImVec2 p0, ImVec2 p1, ImU32 col, const char* text) {
  ImVec2 ts = f->CalcTextSizeA(size, 1e9f, 0, text);
  dl->AddText(f, size, ImVec2(std::round((p0.x + p1.x - ts.x) * 0.5f), std::round((p0.y + p1.y - ts.y) * 0.5f)), col, text);
}

// SVG icons in the old vector glyphs' footprints (gear: 8 teeth to r at 2.6 px;
// power: a ring of r with its stem 1.5 px above it, 1.8 px lines).
void drawGear(ImDrawList* dl, ImVec2 c, float r, ImU32 col) { ui::drawIconFitC(dl, ui::Icon::Settings, c, ImVec2(r * 2 + 2.6f, r * 2 + 2.6f), col); }

void drawPower(ImDrawList* dl, ImVec2 c, float r, ImU32 col) { ui::drawIconGlyph(dl, ui::Icon::Power, c, r * 7.0f / 5.5f, 1.8f, col); }

ImFont* fr0(App& a) { return a.fontRegular ? a.fontRegular : ImGui::GetFont(); }

void drawBar(pluginbar::Bar& w, host::HostedInstance* hi) {
  App& a = *w.app;
  const BarLook K;
  const PluginTarget t = w.target;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 o = ImGui::GetWindowPos();
  const float by = o.y;  // bar top in screen space (the ImGui window starts at the bar)
  const float W = static_cast<float>(w.L.w), H = static_cast<float>(w.L.bar.h);
  dl->AddRectFilledMultiColor(ImVec2(o.x, by), ImVec2(o.x + W, by + H), K.top, K.top, K.bottom, K.bottom);
  dl->AddLine(ImVec2(o.x, by + 0.5f), ImVec2(o.x + W, by + 0.5f), K.edge, 1.0f);
  // K-476 M3 (touch to link): while a modulation source is dragged, or armed for this plugin, the bar is
  // one line saying what to do (its buttons come back after); Esc here cancels too.
  if (const std::string line = modlearn::barLine(t); !line.empty()) {
    const bool armed = modlearn::armedFor(t);
    if (armed && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) modlearn::cancel();
    ImFont* f = fr0(a);
    const float fs = 12.0f, room = W - 24;
    const ImU32 col = armed ? K.lcdText : K.text;
    // One line when it fits; else two (the bar of a narrow window has two rows): split where the
    // sentence turns ("... LFO 1" / "(Esc to cancel)", "... LFO 1," / "then move a control").
    size_t cut = line.find(" (");
    if (cut == std::string::npos) cut = line.find(", ");
    const bool two = f->CalcTextSizeA(fs, 1e9f, 0, line.c_str()).x > room && cut != std::string::npos && H >= 2 * fs + 12;
    ImGui::PushFont(f, fs);
    if (two) {
      const std::string a1 = theme::fitText(line.substr(0, line[cut] == ',' ? cut + 1 : cut).c_str(), room);
      const std::string a2 = theme::fitText(line.substr(cut + (line[cut] == ',' ? 2 : 1)).c_str(), room);
      ImGui::PopFont();
      const float mid = by + H * 0.5f;
      centredText(dl, f, fs, ImVec2(o.x + 12, mid - fs - 2), ImVec2(o.x + W - 12, mid - 1), col, a1.c_str());
      centredText(dl, f, fs, ImVec2(o.x + 12, mid + 1), ImVec2(o.x + W - 12, mid + fs + 2), col, a2.c_str());
    } else {
      const std::string fitted = theme::fitText(line.c_str(), room);
      ImGui::PopFont();
      centredText(dl, f, fs, ImVec2(o.x + 12, by), ImVec2(o.x + W - 12, by + H), col, fitted.c_str());
    }
    return;
  }
  const lay::BarLayout B = lay::layoutBar(w.L.w, t.isChannel(), w.dock);
  auto R = [&](lay::BarItem it, ImVec2& p0, ImVec2& p1) {
    const lay::Rect& r = B.items[it];
    p0 = ImVec2(o.x + static_cast<float>(r.x), by + static_cast<float>(r.y));
    p1 = ImVec2(p0.x + static_cast<float>(r.w), p0.y + static_cast<float>(r.h));
  };
  ImFont* fr = a.fontRegular ? a.fontRegular : ImGui::GetFont();
  ImFont* fm = a.fontMono ? a.fontMono : fr;
  ImVec2 p0, p1;

  // Presets.
  const int np = hi ? hostedui::presetCount(hi) : 0;
  int& cur = hostedui::presetIndex(t, hi);
  R(lay::kBarPrev, p0, p1);
  if (barButton("##prev", B.items[lay::kBarPrev], 0) && np > 0) hostedui::selectPreset(a, t, hi, cur <= 0 ? np - 1 : cur - 1);
  ui::Hint("Previous preset of the plugin");
  boxAt(dl, p0, p1, ImGui::IsItemHovered() ? K.btnHov : K.btn, K.edge);
  {
    const ImVec2 c((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    ui::drawIconFit(dl, ui::Icon::Left, ImVec2(c.x - 4, c.y - 5), ImVec2(c.x + 3, c.y + 5), np > 0 ? K.text : K.faint);
  }
  R(lay::kBarPreset, p0, p1);
  if (barButton("##preset", B.items[lay::kBarPreset], 0) && hi) ImGui::OpenPopup("##presets");
  ui::Hint("The plugin's own programs, preset library, and preset files");
  boxAt(dl, p0, p1, K.lcd, ImGui::IsItemHovered() ? K.btnOn : K.edge);
  {
    std::string pname = cur >= 0 && cur < np ? hostedui::presetName(hi, cur) : (np > 0 ? std::string("Presets") : std::string("Presets"));
    const float maxW = p1.x - p0.x - 12;
    const char* fitted = theme::fitText(pname.c_str(), maxW);
    ImVec2 ts = fm->CalcTextSizeA(11.0f, 1e9f, 0, fitted);
    dl->AddText(fm, 11.0f, ImVec2(p0.x + 6, std::round((p0.y + p1.y - ts.y) * 0.5f)), np > 0 ? K.lcdText : K.dim, fitted);
  }
  R(lay::kBarNext, p0, p1);
  if (barButton("##next", B.items[lay::kBarNext], 0) && np > 0) hostedui::selectPreset(a, t, hi, cur < 0 ? 0 : (cur + 1) % np);
  ui::Hint("Next preset of the plugin");
  boxAt(dl, p0, p1, ImGui::IsItemHovered() ? K.btnHov : K.btn, K.edge);
  {
    const ImVec2 c((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    ui::drawIconFit(dl, ui::Icon::Right, ImVec2(c.x - 3, c.y - 5), ImVec2(c.x + 4, c.y + 5), np > 0 ? K.text : K.faint);
  }
  if (ImGui::BeginPopup("##presets")) {
    if (hi->programCount() > 0) ImGui::TextDisabled("%s", i18n::tr("Programs"));
    for (int k = 0; k < hi->programCount(); ++k)
      if (ImGui::Selectable((hi->programName(k) + "##p" + std::to_string(k)).c_str(), k == cur)) hostedui::selectPreset(a, t, hi, k);
    std::string cat = "\x01";
    const auto& lib = hi->libraryPresets();
    for (size_t k = 0; k < lib.size(); ++k) {
      if (lib[k].category != cat) {
        cat = lib[k].category;
        ImGui::TextDisabled("%s", cat.empty() ? "Library" : cat.c_str());
      }
      const int idx = hi->programCount() + static_cast<int>(k);
      if (ImGui::Selectable((lib[k].name + "##l" + std::to_string(k)).c_str(), idx == cur)) hostedui::selectPreset(a, t, hi, idx);
    }
    if (np > 0) ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Load preset from file..."))) loadPresetDialog(a, t.owner, t.slot);
    if (ImGui::MenuItem(i18n::tr("Save preset to file..."))) savePresetDialog(a, t.owner, t.slot);
    ImGui::EndPopup();
  }

  // Bypass: effects switch their mixer slot; instruments use the plugin's own bypass.
  {
    bool avail = true, on = true;
    const Key bk{&a, t.key()};
    if (!t.isChannel()) {
      on = getParam(a.doc.song(), slotEnableParam(t.owner, t.slot)).value_or(1.0) >= 0.5;
    } else {
      avail = hi && hi->backend()->hasBypass();
      on = !channelBypass()[bk];
    }
    R(lay::kBarBypass, p0, p1);
    if (barButton("##bypass", B.items[lay::kBarBypass], 0) && avail) {
      if (!t.isChannel()) {
        a.doc.setParam(slotEnableParam(t.owner, t.slot), on ? 0.0 : 1.0, false);
      } else if (hi->backend()->setBypass(on)) {
        channelBypass()[bk] = on;
      }
    }
    ui::Hint(!avail ? "This instrument has no bypass of its own" : on ? "Plugin on: click to bypass it" : "Plugin bypassed: click to switch it on");
    boxAt(dl, p0, p1, ImGui::IsItemHovered() && avail ? K.btnHov : K.btn, K.edge);
    drawPower(dl, ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f + 1), 5.5f, !avail ? K.faint : on ? K.led : K.warn);
  }

  // Sandbox / generic switches.
  auto toggle = [&](lay::BarItem it, const char* id, const char* label, bool lit, const char* hint) {
    R(it, p0, p1);
    const bool clicked = barButton(id, B.items[it], 0);
    ui::Hint(hint);
    boxAt(dl, p0, p1, lit ? K.btnOn : ImGui::IsItemHovered() ? K.btnHov : K.btn, K.edge);
    centredText(dl, fr, 10.5f, p0, p1, lit ? K.D.paper : K.text, label);
    return clicked;
  };
  const bool sandboxed = hi && hi->sandboxed();
  if (toggle(lay::kBarSandbox, "##sandbox", "SANDBOX", sandboxed,
             sandboxed ? "Runs in its own process (a crash only silences it). Click to run it inside Gridline"
                       : "Run this plugin in its own process: if it crashes, Gridline keeps running"))
    w.action = pluginbar::Action::Sandbox;
  if (toggle(lay::kBarGeneric, "##generic", "GENERIC", false, "Show Gridline's parameter list instead of the plugin's interface"))
    w.action = pluginbar::Action::Generic;
  // K-437: internet access. Lit while the plugin is kept off the internet; it opens the Internet page
  // (the settings panel under the bar: a plugin window has no room for a pop-up over the interface).
  {
    const host::NetAccess acc = host::netAccess(w.type);
    const bool blocked = acc == host::NetAccess::Blocked;
    R(lay::kBarOffline, p0, p1);
    const bool clicked = barButton("##offline", B.items[lay::kBarOffline], 0);
    ui::Hint(blocked ? "Internet access blocked: the plugin cannot connect to the internet. Click for details"
             : acc == host::NetAccess::AllowedUntilClose ? "Internet access allowed until Gridline closes, then blocked again. Click for details"
                                                          : "Internet access allowed. Click to block it for this plugin");
    const bool pageOpen = w.panelPage == 3;
    boxAt(dl, p0, p1, blocked ? K.btnOn : ImGui::IsItemHovered() ? K.btnHov : K.btn, pageOpen ? K.text : K.edge);
    const ImU32 ink = blocked ? K.D.paper : acc == host::NetAccess::AllowedUntilClose ? theme::lit(K.D.hot) : K.text;
    if (B.items[lay::kBarOffline].w >= lay::kBarOfflineWideW) {
      centredText(dl, fr, 10.5f, p0, p1, ink, "OFFLINE");
    } else {  // a narrow bar: a globe, struck through while blocked (drawn here: the window has no icon atlas)
      const ImVec2 c((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
      const float r = 6.0f;
      dl->AddCircle(c, r, ink, 20, 1.3f);
      dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x + r, c.y), ink, 1.2f);
      dl->AddEllipse(c, ImVec2(r * 0.45f, r), ink, 0.0f, 16, 1.2f);
      if (blocked) dl->AddLine(ImVec2(c.x - r - 1, c.y - r - 1), ImVec2(c.x + r + 1, c.y + r + 1), ink, 1.6f);
    }
    if (clicked) w.wantPanel = pageOpen ? -1 : 3;
  }

  // J-195: an instrument's channel to a free mixer track (named after it).
  if (t.isChannel() && B.visible[lay::kBarRoute]) {
    R(lay::kBarRoute, p0, p1);
    const bool clicked = barButton("##routefree", B.items[lay::kBarRoute], 0);
    ui::Hint(chanroute::hint(a, t.owner));
    boxAt(dl, p0, p1, ImGui::IsItemHovered() ? K.btnHov : K.btn, K.edge);
    ui::drawIcon(dl, ui::Icon::RouteFree, ImVec2(std::round((p0.x + p1.x) * 0.5f), std::round((p0.y + p1.y) * 0.5f)), 13.0f, K.text);
    if (clicked) chanroute::routeToFree(a, t.owner);
  }

  // 0.7.8: the interface into Gridline, as a built-in editor (inside its plugin window).
  if (w.dock && B.visible[lay::kBarDock]) {
    R(lay::kBarDock, p0, p1);
    const bool clicked = barButton("##dockin", B.items[lay::kBarDock], 0);
    ui::Hint("Put this plugin inside Gridline (it opens there from now on)");
    boxAt(dl, p0, p1, ImGui::IsItemHovered() ? K.btnHov : K.btn, K.edge);
    ui::drawIconGlyph(dl, ui::Icon::WindowDockin, ImVec2(std::round((p0.x + p1.x) * 0.5f), std::round((p0.y + p1.y) * 0.5f)), 7.0f, 1.3f, K.text);
    if (clicked) w.action = pluginbar::Action::Dock;
  }

  // CPU / latency readout.
  if (B.visible[lay::kBarCpu] && hi) {
    R(lay::kBarCpu, p0, p1);
    float avg = 0, pk = 0;
    hostedui::cpuLoad(a, t, hi, avg, pk);
    dl->AddRectFilled(p0, p1, K.lcd, lay::kBarBoxRound);
    const lay::LoadLine load = lay::loadLine(p0.x, p1.x, avg);
    if (load.x1 > load.x0) dl->AddRectFilled(ImVec2(load.x0, p1.y - 3), ImVec2(load.x1, p1.y), avg > 0.5f ? K.warn : K.btnOn, 1.0f);
    const bool stuck = hi->backend()->notResponding();  // (its process is busy: Gridline goes on, the window still closes)
    char line[64];
    const double sr = hi->backend()->sampleRate() > 0 ? hi->backend()->sampleRate() : 48000.0;
    if (stuck) std::snprintf(line, sizeof line, "%s", theme::fitText(i18n::tr("Not responding"), p1.x - p0.x - 8));
    else std::snprintf(line, sizeof line, "CPU %.1f%%  %.1fms", 100.0 * avg, 1000.0 * hi->totalLatency() / sr);
    centredText(dl, fm, 10.0f, p0, ImVec2(p1.x, p1.y - 2), stuck ? K.warn : K.dim, line);
    ImGui::SetCursorPos(ImVec2(static_cast<float>(B.items[lay::kBarCpu].x), static_cast<float>(B.items[lay::kBarCpu].y)));
    ImGui::Dummy(ImVec2(static_cast<float>(B.items[lay::kBarCpu].w), static_cast<float>(B.items[lay::kBarCpu].h)));
    char tip[200];
    if (stuck)
      std::snprintf(tip, sizeof tip, "%s", i18n::tr("The plugin has not answered for a while. Gridline goes on without it; it is stopped if it does not answer soon."));
    else
      std::snprintf(tip, sizeof tip, "Processing load %.1f%% (peak %.0f%%), latency %d samples (compensated)", 100.0 * avg, 100.0 * pk, hi->totalLatency());
    ui::Hint(tip);
  }

  // Settings panel.
  R(lay::kBarSettings, p0, p1);
  if (barButton("##settings", B.items[lay::kBarSettings], 0)) w.wantPanel = w.panelPage >= 0 ? -1 : 0;
  ui::Hint(w.panelPage >= 0 ? "Fold the settings away" : "Settings: processing, MIDI, sidechain, outputs, parameters");
  boxAt(dl, p0, p1, w.panelPage >= 0 ? K.btnOn : ImGui::IsItemHovered() ? K.btnHov : K.btn, K.edge);
  drawGear(dl, ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f), 6.5f, K.text);
}

void drawPanel(pluginbar::Bar& w) {
  const BarLook K;
  App& a = *w.app;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 o = ImGui::GetWindowPos();
  const float top = static_cast<float>(w.L.bar.h);
  dl->AddRectFilled(ImVec2(o.x, o.y + top), ImVec2(o.x + static_cast<float>(w.L.w), o.y + top + static_cast<float>(w.L.panel.h)), K.panel);
  ImGui::SetCursorPos(ImVec2(8, top + 6));
  static const char* const kTabs[] = {"Processing", "Settings", "Parameters", "Internet"};
  static const char* const kHints[] = {"Buffers, rendering mode, sandbox, latency", "MIDI ports, sidechain input, extra outputs, plugin facts",
                                       "Every parameter: automate, link to a controller, type a value",
                                       "Block this plugin's internet access"};
  int page = w.panelPage;
  ui::TabStrip("##ptabs", kTabs, 4, &page, kHints);
  if (page != w.panelPage) w.panelPage = page;
  if (w.target.isChannel()) {  // its own row under the tabs, right-aligned, clear of the tab line (four tabs fill the strip)
    const float bw = ui::TextButtonWidth("Channel\xE2\x80\xA6");
    ImGui::SetCursorPos(ImVec2(static_cast<float>(w.L.w) - 8 - bw, ImGui::GetCursorPosY() + 8));
    if (ui::TextButton("Channel\xE2\x80\xA6", false, bw, "Gridline's channel window: tuning, polyphony, note effects")) w.action = pluginbar::Action::ChannelPanel;
  }
  const float y = ImGui::GetCursorPosY() + 2;
  ImGui::SetCursorPos(ImVec2(8, y));
  const float width = static_cast<float>(w.L.w) - 16;
  ImGui::BeginChild("##page", ImVec2(width, top + static_cast<float>(w.L.panel.h) - y - 6), ImGuiChildFlags_None);
  hostedui::drawPage(a, w.target, w.panelPage + 1, width - 12);  // tabs: processing, settings, parameters (compact), internet
  ImGui::EndChild();
}

bool panelShowing(App& a, const PluginTarget& t) {
  return t.isChannel() ? a.settingsChannel == t.owner : a.fxEditor == std::make_pair(t.owner, t.slot);
}
void hidePanel(App& a, const PluginTarget& t) {
  if (t.isChannel()) {
    if (a.settingsChannel == t.owner) a.settingsChannel = kNoId;
  } else if (a.fxEditor == std::make_pair(t.owner, t.slot)) {
    a.fxEditor = {kNoId, -1};
  }
}
// The window to show for an installed plugin: its own interface unless it
// has none, the generic editor is chosen, or it is not running.
bool wantsNative(App& a, const PluginTarget& t) {
  const PluginState* st = t.state(a.doc);
  if (!st || !isHostedType(st->type)) return false;
  host::HostedInstance* hi = hostedInstanceFor(a, t);
  if (!hi || hi->crashed()) return false;  // Gridline's panel explains (missing / crashed)
  return lay::chooseEditorMode(hi->backend()->editorAvailable(), host::hostOptions(hi->hostedClass().type).genericEditor) == lay::EditorMode::Native;
}

}  // namespace

namespace pluginbar {

void draw(Bar& b, host::HostedInstance* hi, float top) {
  ImGui::SetNextWindowPos(ImVec2(0, top));
  ImGui::SetNextWindowSize(ImVec2(static_cast<float>(b.L.w), static_cast<float>(b.L.bar.h + b.L.panel.h)));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
  ImGui::Begin("##pluginbar", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
  ImGui::PopStyleVar(3);
  if (hi && !hi->crashed()) {
    drawBar(b, hi);
    if (b.panelPage >= 0) drawPanel(b);
  }
  ImGui::End();
}

void background(float rgba[4]) {
  const ImVec4 bg = theme::vec(BarLook().panel);
  rgba[0] = bg.x;
  rgba[1] = bg.y;
  rgba[2] = bg.z;
  rgba[3] = 1.0f;
}

void runAction(App& a, const PluginTarget& t, const std::string& type, Action act) {
  host::HostedInstance* hi = hostedInstanceFor(a, t);
  switch (act) {
    case Action::Generic:
      hostedui::setGenericEditor(a, type, true);
      break;
    case Action::Sandbox:
      if (hi) setHostedSandbox(a, type, !hi->sandboxed());  // reopens on the new instance
      break;
    case Action::ChannelPanel:
      showHostedPanel(a, t);
      break;
    case Action::Close:
      closeHostedEditor(a, t);
      break;
    case Action::Dock:
      hostedui::putInterfaceInside(a, t, true);
      break;
    case Action::None:
      break;
  }
}

void reopenPending(App& a) {
  for (auto it = reopen().begin(); it != reopen().end();) {
    if (it->first.first != &a) {
      ++it;
      continue;
    }
    if (it->second == 0) it->second = a.now + 15.0;  // give up after a while (a sandbox can take seconds to start)
    bool done = a.now > it->second;
    // Find the target by key among the song's hosted plugins.
    const Song& s = a.doc.song();
    PluginTarget found{kNoId, -1};
    for (const auto& c : s.channels)
      if (PluginTarget{c.id, -1}.key() == it->first.second) found = {c.id, -1};
    for (const auto& m : s.mixer)
      for (int k = 0; k < static_cast<int>(m.slots.size()); ++k)
        if (PluginTarget{m.id, k}.key() == it->first.second) found = {m.id, k};
    if (found.owner == kNoId) done = true;
    if (!done) {
      host::HostedInstance* hi = hostedInstanceFor(a, found);
      // 0.7.8 (GitHub #46 check): after the sandbox switch the old instance runs on for a few frames;
      // opening on it showed the interface and lost it when the new one replaced it. Wait for the new one.
      if (hi && hi->sandboxed() != host::runsInSandbox(hi->hostedClass().type)) hi = nullptr;
      if (hi && !hi->crashed()) {
        if (hi->backend()->editorAvailable() && !host::hostOptions(hi->hostedClass().type).genericEditor) openHostedEditor(a, found);
        done = true;
      }
    }
    it = done ? reopen().erase(it) : std::next(it);
  }
}

void devPress(const std::string& name) { gDevPress = name; }

}  // namespace pluginbar

// ---------------------------------------------------------------- routing

void hostedui::reopenLater(const PluginTarget& t) { reopen()[Key{&app(), t.key()}] = 0; }

void routePluginWindows(App& a) {
  // Explicit panel requests end with the panel.
  for (auto it = panelRequested().begin(); it != panelRequested().end();) {
    if (it->first != &a) {
      ++it;
      continue;
    }
    const bool still = (a.settingsChannel != kNoId && PluginTarget{a.settingsChannel, -1}.key() == it->second) ||
                       (a.fxEditor.first != kNoId && PluginTarget{a.fxEditor.first, a.fxEditor.second}.key() == it->second);
    it = still ? std::next(it) : panelRequested().erase(it);
  }
  auto route = [&a](const PluginTarget& t) {
    if (panelRequested().count(Key{&a, t.key()}) || !wantsNative(a, t)) return;
    if (hostedui::opensInside(a, t)) return;  // 0.7.8: the pane shows the interface itself
    if (openHostedEditor(a, t))
      hidePanel(a, t);
    else
      panelRequested().insert(Key{&a, t.key()});  // could not open: Gridline's panel stays
  };
  // K-106 cp22: in the Tracker the settings asked for are its lower band's; an installed plugin's own
  // window opens from "Open plugin window" only.
  if (a.settingsChannel != kNoId && !trackereditors::ownsChannelWindow(a)) route(PluginTarget{a.settingsChannel, -1});
  if (a.fxEditor.first != kNoId) route(PluginTarget{a.fxEditor.first, a.fxEditor.second});
}

bool pluginWindowShown(App& a, const PluginTarget& t) {
  return (hostedEditorOpen(t) && !hostedui::isChainEmbedded(t)) || panelShowing(a, t);
}

bool hostedui::showsInterfaceInside(App& a, const PluginTarget& t) {
  if (!panelShowing(a, t) || panelRequested().count(Key{&a, t.key()})) return false;
  return wantsNative(a, t) && opensInside(a, t);
}

void hostedui::showInside(App& a, const PluginTarget& t) {
  panelRequested().erase(Key{&a, t.key()});
  if (t.isChannel()) {
    if (layoutui::active() == layout::Preset::Tracker) {  // the Tracker's plugin window (its lower band keeps its own screen)
      trackereditors::openPluginWindow(a, t.owner);
      return;
    }
    a.settingsChannel = t.owner;
    a.focusWindow = "###channelsettings";
  } else {
    a.fxEditor = {t.owner, t.slot};
    a.focusWindow = "###fxeditor";
  }
}

void hostedui::hidePane(App& a, const PluginTarget& t) { hidePanel(a, t); }

namespace {
// K-314 (A-01): the instrument window the other layouts had open (App::settingsChannel) while the
// Tracker's lower band uses that field for its own screen: saved with the project from the Tracker and
// open again once the Tracker is left, so a visit there changes neither.
struct ParkedChannel {
  int wasTracker = -1;  // (-1: not yet seen)
  ObjectId channel = kNoId;
  uint64_t epoch = 0;
  bool bandTook = false;  // K-391: the band held the settings last (not a floating window)
};
ParkedChannel gParked;

ObjectId parkedChannel(const App& a) { return gParked.epoch == a.doc.projectEpoch() ? gParked.channel : kNoId; }
}  // namespace

void trackerChannelFrame(App& a) {
  const bool tracker = layoutui::active() == layout::Preset::Tracker;
  // (-1: a launch, its project loaded before the Tracker was in front: what it opened is kept, unless
  // reopenPluginWindowList kept it already)
  const bool keptOnLoad = gParked.wasTracker < 0 && gParked.channel != kNoId && gParked.epoch == a.doc.projectEpoch();
  if (gParked.wasTracker != 1 && tracker && !keptOnLoad) {
    gParked.channel = a.settingsChannel, gParked.epoch = a.doc.projectEpoch();
    gParked.bandTook = false;
  } else if (gParked.wasTracker == 1 && !tracker && (trackereditors::bandHolds(a) || (a.settingsChannel == kNoId && gParked.bandTook))) {
    const ObjectId ch = parkedChannel(a);  // (K-391: a window floating in the Tracker stays open, as it does in Studio)
    a.settingsChannel = ch != kNoId && a.doc.song().channel(ch) ? ch : kNoId;
  }
  // K-391: the Tracker's band took the settings for its own screen (the window then closed), or a
  // window floated there since (what is open on the way out stays).
  if (tracker && trackereditors::bandHolds(a)) gParked.bandTook = true;
  else if (tracker && trackereditors::pluginWindowOpen(a)) gParked.bandTook = false;
  if (!tracker) {
    gParked.channel = kNoId;
  }
  gParked.wasTracker = tracker ? 1 : 0;
}

std::vector<std::pair<ObjectId, int>> openPluginWindowList(App& a) {
  std::vector<std::pair<ObjectId, int>> v;
  auto add = [&v](ObjectId owner, int slot) {
    if (owner != kNoId && std::find(v.begin(), v.end(), std::make_pair(owner, slot)) == v.end()) v.emplace_back(owner, slot);
  };
  // K-106 cp18-cp22: in the Tracker the lower band's screen (Sample editor, Instrument editor, Channel
  // frame) is view state of the band, not a plugin window: it is not saved with the project (only "Open
  // plugin window", floating, is). K-314 (A-01): the instrument window the other layouts had open is.
  ObjectId chanId = a.settingsChannel;
  if (trackereditors::ownsChannelWindow(a)) {
    const ObjectId ch = parkedChannel(a);
    chanId = ch != kNoId && a.doc.song().channel(ch) ? ch : kNoId;
  }
  const std::pair<ObjectId, int> chan{chanId, -1};
  for (const PluginTarget& t : openHostedEditorTargets())  // installed plugins' own windows (never inline Device chain embeds)
    if (t.node == 0 && !hostedui::isChainEmbedded(t) && std::make_pair(t.owner, t.slot) != chan && std::make_pair(t.owner, t.slot) != a.fxEditor)
      add(t.owner, t.slot);
  add(chan.first, -1);
  add(a.fxEditor.first, a.fxEditor.second);
  return v;
}

void reopenPluginWindowList(App& a, const std::vector<std::pair<ObjectId, int>>& list) {
  const Song& s = a.doc.song();
  ObjectId chan = kNoId;
  std::pair<ObjectId, int> fx{kNoId, -1};
  for (const auto& [owner, slot] : list) {
    const PluginTarget t{owner, slot};
    const PluginState* st = t.state(s);
    if (!st || (slot >= 0 && st->type.empty())) continue;
    if (slot < 0) {
      if (chan != kNoId && isHostedType(s.channel(chan)->plugin.type)) hostedui::reopenLater(PluginTarget{chan, -1});
      chan = owner;
    } else {
      if (fx.first != kNoId) {
        const PluginState* was = PluginTarget{fx.first, fx.second}.state(s);
        if (was && isHostedType(was->type)) hostedui::reopenLater(PluginTarget{fx.first, fx.second});
      }
      fx = {owner, slot};
    }
  }
  if (trackereditors::ownsChannelWindow(a)) {  // K-314 (A-01): opened in the Tracker: kept for the other layouts
    gParked.channel = chan, gParked.epoch = a.doc.projectEpoch();
  }
  if (chan != kNoId) {
    if (!trackereditors::ownsChannelWindow(a)) {
      a.settingsChannel = chan;
    } else if (isHostedType(s.channel(chan)->plugin.type)) {  // K-106 cp22: the Tracker reopens the plugin's own window
      hostedui::reopenLater(PluginTarget{chan, -1});
    }  // (a built-in's settings stay closed: the band and its window open when asked for, never from a load)
  }
  if (fx.first != kNoId) a.fxEditor = fx;
}

void togglePluginWindow(App& a, const PluginTarget& t) {
  // K-404 part 2: single-editor guarantee — if the plugin is currently embedded inline inside
  // Studio's Device chain, detach the inline view first and open its floating/standalone window.
  if (hostedui::isChainEmbedded(t)) hostedui::detachChainEmbed(t, "opening its own window");
  if (hostedEditorOpen(t) && hostedEditorHidden(t)) {  // K-112: set aside: it comes back
    setHostedEditorHidden(t, false, kHideAny);
    return;
  }
  if (hostedEditorOpen(t)) {
    closeHostedEditor(a, t, "its channel or effect button was clicked again");
    return;
  }
  if (panelShowing(a, t)) {
    hidePanel(a, t);
    return;
  }
  if (hostedui::opensInside(a, t) && wantsNative(a, t)) {  // 0.7.8: its interface inside Gridline, in its window
    hostedui::showInside(a, t);
    return;
  }
  if (t.isChannel())
    a.settingsChannel = t.owner;
  else
    a.fxEditor = {t.owner, t.slot};
  routePluginWindows(a);
}

void showHostedPanel(App& a, const PluginTarget& t) {
  panelRequested().insert(Key{&a, t.key()});
  if (t.isChannel())
    a.settingsChannel = t.owner;
  else
    a.fxEditor = {t.owner, t.slot};
}

}  // namespace gl
