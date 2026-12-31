// Gridline — "plasma" pack: the editor's frame (see plasma_ui.h): the top bar,
// the panels, the motion dock, the play bar, the keyboard drawer, and the
// view of the stage.
#include "../../app/ColourKeep.h"  // K-598
#include "../../app/A11yTree.h"  // K-475 A8c
#include "app/GsfLive.h"
#include "../../core/Motion.h"  // K-475 A1
#include "core/GsfPath.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <map>
#include "../../app/EditorZoomUi.h"
#include "../../app/ThemeSettings.h"
#include "../../app/Keys.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../core/SongTools.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "plasma_dsp.h"
#include "plasma_ui.h"
#include "../../core/ClampSafe.h"
#include "../../app/LayoutAudit.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::plasma::ui {

void openView(Ui& u, int v) {
  if (isOverlay(v) && !isOverlay(u.view)) u.back = u.view;
  u.view = v;
}
void closeOverlay(Ui& u) {
  if (isOverlay(u.view)) u.view = isOverlay(u.back) ? VLayer : u.back;
}
void finishClose(Ui& u) {
  if (isOverlay(u.view)) closeOverlay(u);
  else if (u.large && u.view == VEffects) u.large = false;
  else u.view = VLayer, u.large = false;
  u.closing = false, u.expandT = 1, u.expandFrom = ImVec4(0, 0, 0, 0);
}
void beginClose(Ui& u) {
  // shrinks back into the block it came from (when it came from one and animations are on)
  if (u.expandFrom.z > u.expandFrom.x && !std::getenv("GL_PLASMA_VIEW") && !std::getenv("GL_PLASMA_VIEWS")) u.closing = true;
  else finishClose(u);
}

// Library helpers (plasma_browser_ui.cpp)
bool libraryStep(Ctx& c, int dir);
void saveAsButton(Ctx& c, const char* id, float x, float y, float w, float h, bool quiet = false);

namespace {

const PluginInfo* info() { return findPlugin(kType); }

ImU32 famCol(const Ctx& c, int src) { return c.P.fam[familyOf(std::max(src, 0))]; }

}  // namespace
int linksOf(const Ctx& c, int src) {
  int n = 0;
  for (int s = 0; s < kModSlots; ++s)
    if (vali(c, modP(s, M_Source)) == src && vali(c, modP(s, M_Dest)) > 0) ++n;
  return n;
}
int linksUsed(const Ctx& c) {
  int n = 0;
  for (int s = 0; s < kModSlots; ++s)
    if (vali(c, modP(s, M_Source)) > SrcNone && vali(c, modP(s, M_Dest)) > 0) ++n;
  return n;
}
namespace {

// ================================================================== top bar
void soundMenu(Ctx& c) {
  const PluginInfo* in = info();
  if (ImGui::MenuItem(i18n::tr("Init")))
    later(c, [](App& a, const PluginTarget& t) {
      PluginState ns = defaultPluginState(kType);
      Model m = defaultModel();
      m.presetName = "Init";
      ns.data = modelToData(m);
      setPluginState(a, t, ns, "Load preset");
    });
  if (in && ImGui::BeginMenu(i18n::tr("Factory sounds"))) {
    for (size_t i = 0; i < in->presets.size(); ++i)
      if (in->presets[i].name != "Init" && ImGui::MenuItem(in->presets[i].name.c_str())) {
        const auto v = in->presets[i].values;
        const std::string n = in->presets[i].name;
        Ctx* cp = &c;
        (void)cp;
        applyPreset(c, v, "", n);
      }
    ImGui::Separator();
    for (const auto& p : factoryDataPresets())
      if (ImGui::MenuItem(p.name.c_str())) applyPreset(c, p.values, p.data, p.name);
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Open file..."))) openPresetDialog(c);
  if (ImGui::MenuItem(i18n::tr("Import preset..."))) importPresetDialog(c);
  if (ImGui::MenuItem(i18n::tr("Show preset folder"))) showUserPresetFolder(c.a.configDir());
  if (ImGui::MenuItem(i18n::tr("Library"))) openView(c.u, VLibrary);
}

}  // namespace

namespace {
// The kind of sound, from the last word of its name ("Wobble Bass": Bass), else empty.
std::string soundKind(const std::string& name) {
  static const char* const kinds[] = {"Bass", "Lead", "Pad", "Pluck", "Keys", "Key", "Arp", "Chord", "Chords", "Bell", "Brass", "Strings", "Drum",
                                      "Kick", "Snare", "Hat", "Perc", "Fx", "FX", "Sub", "Synth", "Organ", "Vox", "Choir", "Drone", "Riser", "Texture"};
  const size_t sp = name.find_last_of(' ');
  const std::string last = sp == std::string::npos ? std::string() : name.substr(sp + 1);
  for (const char* k : kinds)
    if (last == k) return last;
  return {};
}

// The theme's two halves (dark or light).
void themeGlyph(const Ctx& c, ImVec2 m, float r, ImU32 col) {
  c.dl->AddCircle(m, r, col, 20, std::max(1.f, c.s(M(1.3f))));
  c.dl->PathArcTo(m, r, -1.5708f, 1.5708f, 12);
  c.dl->PathFillConvex(col);
}

// A small dual stereo vertical meter (Mockup 11 top bar).
void meterStereo(Ctx& c, float x, float y, float h) {
  colourlog::keep(c.p(x, y), c.p(x + 16.f, y + h), "meter");
  for (int ch = 0; ch < 2; ++ch) {
    const float mx = x + ch * 10.f;
    // the empty track is a recessed well (Light: the theme's well tone, never a white field; Dark unchanged)
    if (c.P.dark) sgFieldBox(c, mx, y, 6.f, h, false, 2.0f);
    else sgWell(c, mx, y, 6.f, h, 2.0f);
    const float pk = c.hasLive ? (ch == 0 ? c.live.outL : c.live.outR) : 0.f;
    const float db = pk > 1e-5f ? 20.f * std::log10(std::min(pk, 1.5f)) : -90.f;
    const float n = std::clamp((db + 48.f) / 51.f, 0.f, 1.f);
    if (n <= 0.005f) continue;
    const float mh = (h - 2.f) * n;
    const float top = y + h - 1.f - mh;
    const ImU32 lo = c.P.good, hi = db > -0.5f ? c.P.danger : c.P.hot;
    c.dl->AddRectFilledMultiColor(c.p(mx + 1.f, top), c.p(mx + 5.f, y + h - 1.f), hi, hi, lo, lo);
  }
}
}  // namespace

void topSync(Ctx& c) {
  if (!c.u.fullSet) c.u.full = c.a.settings.getBool("ui.plasmaFull"), c.u.fullSet = true;
  const std::string name = c.m.presetName.empty() ? std::string("Init") : c.m.presetName;
  if (pui::devHeaderPreset(c.t, nullptr, nullptr) != name) pui::presetLoaded(c.t, kType, name);
}

// K-545h/K-545i: Library and Save as are as wide as their labels in the interface language need (fr "Bibliothèque",
// de "Speichern unter"), 88 at least; the picker (and the plugin header's room for it) grows with them
namespace {
float libraryCellW(const Ctx& c) { return std::max(88.f, std::ceil(31.f + textW(c, "Library", sgPx(11.5f), false) + 10.f)); }
float saveCellW(const Ctx& c) { return std::max(88.f, std::ceil(32.f + textW(c, "Save as", sgPx(11.5f), false) + 10.f)); }
}  // namespace
float soundPickerW(const Ctx& c) { return 272.f + libraryCellW(c) + 8.f + saveCellW(c) + (c.m.openFormat.empty() ? 0.f : 28.f); }

// The sound picker: previous, the sound's name (its menu: Init, factory sounds, Open file, Library), next;
// Library; Save as; the open report. From x0 on the bar's row (y 8, 32 tall). Returns its right end.
float soundPicker(Ctx& c, float x0) {
  const Pal& P = c.P;
  const std::string name = c.m.presetName.empty() ? std::string("Init") : c.m.presetName;
  const float cy = kTopH * 0.5f, bh = 32.f, by = 8.f;
  // Preset box (w = 264, h = 32)
  {
    const float x = x0, w = 264.f, aw = 24.f;
    layoutBox(c, x, by, w, bh, "preset");
    sgFieldBox(c, x, by, w, bh, false, 3.0f);
    gl::audit::track(c.p(x, by), c.p(x + w, by + bh));  // K-544: previous, the name and next are one box (crowd::joined)
    for (int s = 0; s < 2; ++s) {
      const float ax = s == 0 ? x : x + w - aw;
      ImGui::PushID(s + 4390);
      ImGui::SetCursorScreenPos(c.p(ax, by));
      const bool stepHit = ImGui::InvisibleButton("##step", c.F.sz(aw, bh)); gsf::live::item(s == 0 ? "previousSound" : "nextSound"); sgA11y(s == 0 ? i18n::N_("Previous sound in library") : i18n::N_("Next sound in library")); if (stepHit) libraryStep(c, s == 0 ? -1 : 1);
      const bool hv = ImGui::IsItemHovered();
      if (hv) c.a.setHint(s == 0 ? "Previous sound in library" : "Next sound in library");
      iconArrow(c.dl, c.p(ax + aw * 0.5f, cy), c.s(7.5f), s == 0 ? 0 : 1, hv ? P.title : P.text);
      ImGui::PopID();
    }
    ImGui::SetCursorScreenPos(c.p(x + aw, by));
    if (ImGui::InvisibleButton("##soundname", c.F.sz(w - aw * 2, bh))) ImGui::OpenPopup("##sound");
    sgA11y(i18n::N_("Sound"), {}, name);
    if (ImGui::IsItemHovered()) c.a.setHint(keycaps::fill(i18n::N_("%s: click for Init, factory sounds, Open file and Library"), {name}));
    if (ImGui::BeginPopup("##sound")) {
      soundMenu(c);
      ImGui::EndPopup();
    }
    const std::string kind = soundKind(name);
    float kw = 0;
    if (!kind.empty()) {
      kw = capsW(c, kind.c_str(), sgPx(10.5f), 0.8f) + 10.f;
      capsText(c, x + w - aw - kw + 4.f, cy - sgPx(10.5f) * 0.65f, kind.c_str(), P.textFaint, sgPx(10.5f), 0.8f);
    }
    const float nx = x + aw + 6.f, nw = w - aw * 2 - 12.f - kw;
    std::string shown = name;
    const float np = sgPx(14.5f);
    shown = fitCut(c, shown, nw, np, false, 2);  // (translated, whole characters)
    textL(c, nx, cy, shown.c_str(), P.hotText, np, false);
  }
  // Library & Save as buttons
  float libEnd = x0 + 360.f;
  {
    const float x = x0 + 272.f, w = libraryCellW(c);
    libEnd = x + w;
    layoutBox(c, x, by, w, bh, "Library");
    ImGui::PushID("toplib");
    ImGui::SetCursorScreenPos(c.p(x, by));
    const bool click = ImGui::InvisibleButton("##lb", c.F.sz(w, bh));
    gsf::live::item("library");
    sgA11y(i18n::N_("Library"));
    const bool hv = ImGui::IsItemHovered(), act = ImGui::IsItemActive(), on = c.u.view == VLibrary;
    if (on) sgOnBox(c, x, by, w, bh, 3.0f);
    else sgRaised(c, x, by, w, bh, hv, act, 3.0f);
    ::gl::ui::drawIconFit(c.dl, ::gl::ui::Icon::Folder, c.p(x + 11.f, by + 9.f), c.p(x + 25.f, by + 23.f), on ? P.hot : (hv ? P.text : P.textDim));
    labelBeside(c, x + 31.f, by, bh, "Library", on ? P.hotText : (hv ? P.title : P.text), sgPx(11.5f), false);
    if (click) openView(c.u, on ? c.u.back : VLibrary);
    if (hv) c.a.setHint("Library: Plasma sounds, preset folders, tables and shapes (right-click: sound menu)");
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##sound2");
    if (ImGui::BeginPopup("##sound2")) {
      soundMenu(c);
      ImGui::EndPopup();
    }
    ImGui::PopID();
  }
  const float saveW = saveCellW(c);
  saveAsButton(c, "save", libEnd + 8.f, by, saveW, bh, true);
  float leftEnd = libEnd + 8.f + saveW + 6.f;
  if (!c.m.openFormat.empty()) {
    const bool approx = !c.m.openNotes.empty() || !c.m.openMissing.empty();
    const float iw = 24.f;
    ImGui::SetCursorScreenPos(c.p(leftEnd, by));
    ImGui::InvisibleButton("##openinfo", c.F.sz(iw, bh));
    const bool ih = ImGui::IsItemHovered();
    const ImU32 col = ih ? P.text : (approx ? P.hot : P.textDim);
    const ImVec2 m = c.p(leftEnd + iw * 0.5f, cy);
    c.dl->AddCircle(m, c.s(6.f), col, 16, std::max(1.0f, c.s(1.1f)));
    c.dl->AddLine(ImVec2(m.x, m.y - c.s(1.f)), ImVec2(m.x, m.y + c.s(3.5f)), col, std::max(1.0f, c.s(1.3f)));
    c.dl->AddCircleFilled(ImVec2(m.x, m.y - c.s(3.2f)), c.s(0.9f), col);
    if (ih) {
      ImGui::BeginTooltip();
      ImGui::PushTextWrapPos(c.s(420));
      ImGui::TextUnformatted(openReportText(c.m).c_str());
      ImGui::PopTextWrapPos();
      ImGui::EndTooltip();
    }
    leftEnd += iw + 4.f;
  }
  return leftEnd;
}

// Plasma's own switches: Panels / Patch, the master output (knob, readout, meter), the theme switch. From x0
// on the bar's row; kOwnSwitchesW wide.
void ownSwitches(Ctx& c, float x0) {
  const Pal& P = c.P;
  const float by = 8.f, bh = 32.f;
  {
    // K-545h: wider when the labels in the interface language need it (fr "Panneaux"), into the gap before the knob
    const float need = 2.f * std::ceil(std::max(textW(c, "Panels", 11.5f, false), textW(c, "Patch", 11.5f, false)) + 8.f);
    const float sx = x0, sw = std::clamp(need, 114.f, 120.f);  // (English: 114 as before; 120 keeps clear of the knob)
    const int hit = sgSeg(c, "pp", sx, by, sw, bh, {"Panels", "Patch"}, c.u.patch ? 1 : 0, 11.5f);
    if (ImGui::IsMouseHoveringRect(c.p(sx, by), c.p(sx + sw, by + bh)))
      c.a.setHint("Panels: Stage Dusk Grid view. Patch: signal-flow boxes and wires (Tab)");
    if (hit >= 0 && (hit == 1) != c.u.patch) {
      c.u.patch = hit == 1;
      if (c.u.patch && tabOf(c.u.view) != TabSynth && tabOf(c.u.view) != TabEffects) c.u.view = VLayer;
    }
  }
  {
    sgKnob(c, G_MasterVol, x0 + 140.f, 9.f, 30.f, 30.f, nullptr, false, false, false, false);
    if (ImGui::IsItemHovered()) c.a.setHint("Output: master level");
    text(c, x0 + 162.f, 10.f, "Output", P.textDim, sgPx(10.5f), false);
    {
      MonoText mono;
      std::string vs = ptext(c, G_MasterVol);
      if (const size_t cut = vs.find(" ["); cut != std::string::npos) vs.resize(cut);
      text(c, x0 + 162.f, 24.f, vs.c_str(), P.text, sgPx(10.5f), false);  // a number text is neutral (K-598)
    }
    meterStereo(c, x0 + 228.f, by, bh);
  }
  {
    const float tx = x0 + 258.f, ty = 10.f, tw = 28.f, th = 28.f;
    layoutBox(c, tx, ty, tw, th, "theme");
    ImGui::SetCursorScreenPos(c.p(tx, ty));
    gl::audit::nextThemeSwitch();  // K-457: the light audit's crawl does not press it
    const bool click = ImGui::InvisibleButton("##theme", c.F.sz(tw, th));
    sgA11y(theme::isDark() ? i18n::N_("Switch Gridline to the light theme") : i18n::N_("Switch Gridline to the dark theme"));
    const bool hv = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    sgRaised(c, tx, ty, tw, th, hv, act, 3.0f);
    themeGlyph(c, c.p(tx + tw * 0.5f, ty + th * 0.5f), c.s(5.5f), hv ? P.title : P.textDim);
    if (hv) c.a.setHint(theme::isDark() ? i18n::tr("Switch Gridline to the light theme") : i18n::tr("Switch Gridline to the dark theme"));
    if (click || devThemePress()) requestThemeSwitch(theme::isDark());
  }
}

const char* const kTabNames[TabCount] = {i18n::N_("Synth"), i18n::N_("Effects"), i18n::N_("Links"), i18n::N_("Play"), i18n::N_("Setup")};
const char* const kTabTips[TabCount] = {"Synth: focused layer stage, sibling layers, filters, amp and modulators",
                                        "Effects: Main, Send A and Send B effect chains",
                                        "Links: modulation matrix grouped by source or target",
                                        "Play: voices, glide, bend, expression, arpeggiator, phrases, key zones",
                                        "Setup: quality, tuning, time scaling, editor and sound info"};

// A page tab picked (as the bar's tabs do): its view, out of any overlay; Play again on Play stays.
void pickTab(Ctx& c, int i) {
  static const int views[TabCount] = {VLayer, VEffects, VLinks, VVoices, VSetup};
  const bool lib = c.u.view == VLibrary;
  const int cur = lib ? -1 : tabOf(c.u.view);
  if (i == TabPlay && cur == TabPlay) return;
  if (isOverlay(c.u.view)) closeOverlay(c.u);
  c.u.view = views[i], c.u.large = false;  // the tab's own page, not a block's page left open (the Filters page)
  if (i != TabSynth && i != TabEffects) c.u.patch = false;
}

void topBar(Ctx& c) {
  topSync(c);
  const Pal& P = c.P;
  panelRect(c, 0, 0, kW, kTopH, P.chrome);
  hline(c, 0, kW, kTopH - 1.0f, P.line);
  hline(c, 0, kW, kTopH - 2.0f, theme::withAlpha(P.paper, P.dark ? 0.04f : 0.35f));
  const float cy = kTopH * 0.5f;
  // Brand: raised 24x24 synth icon + "plasma" wordmark
  {
    sgRaised(c, 24.f, 12.f, 24.f, 24.f, false, false, 3.0f);
    const ImVec2 pts[6] = {c.p(28.5f, 28.0f), c.p(32.5f, 19.5f), c.p(32.5f, 28.0f), c.p(37.5f, 19.5f), c.p(37.5f, 28.0f), c.p(43.5f, 20.5f)};
    c.dl->AddPolyline(pts, 6, P.hot, 0, std::max(1.5f, c.s(1.9f)));
    text(c, 56.f, cy - sgPx(16.f) * 0.72f, "plasma", P.title, sgPx(16.f), true);
  }
  const float leftEnd = soundPicker(c, 144.f);
  ownSwitches(c, 970.f);
  // Navigation tabs centred between leftEnd (606) and Panels/Patch (970)
  {
    const char* const* names = kTabNames;
    const char* const* tips = kTabTips;
    const bool lib = c.u.view == VLibrary;
    const int cur = lib ? -1 : tabOf(c.u.view);
    const int nl = linksUsed(c);
    char badge[16];
    std::snprintf(badge, sizeof badge, "%d", nl);
    const float tp = sgPx(12.0f);
    float ws[TabCount], tot = 0;
    for (int i = 0; i < TabCount; ++i) {
      float nw = textW(c, names[i], tp, cur == i);
      if (i == TabLinks && nl > 0) {
        MonoText mono;
        nw += 5.f + textW(c, badge, sgPx(11.0f), false);
      }
      ws[i] = std::max(58.f, nw + 18.f);
      tot += ws[i];
    }
    const float room = 964.f - leftEnd;
    if (tot > room && tot > 0.f) {
      const float sc = room / tot;
      tot = 0;
      for (int i = 0; i < TabCount; ++i) ws[i] *= sc, tot += ws[i];
    }
    float tx = leftEnd + std::max(0.f, (room - tot) * 0.5f);
    for (int i = 0; i < TabCount; ++i) {
      ImGui::PushID(i + 4300);
      const float tw = ws[i];
      ImGui::SetCursorScreenPos(c.p(tx, 0));
      if (ImGui::InvisibleButton("##tab", c.F.sz(tw, kTopH - 1))) pickTab(c, i);
      const bool hv = ImGui::IsItemHovered(), on = cur == i;
      if (a11ytree::collecting()) {  // K-475 A8c: the page tabs, the shown one selected
        a11ytree::node(a11y::Role::Tab, i18n::tr(names[i]));
        if (on) a11ytree::states(a11y::state::Selected);
      }
      if (hv) c.a.setHint(tips[i]);
      ImU32 tc = hv ? P.text : (lib ? P.textFaint : P.textDim);
      if (on) tc = onFace(c, c.p(tx + 2.f, 8.f), c.p(tx + tw - 2.f, kTopH - 9.f), c.s(3.0f), P.hot, underFace(c), "plasma::pageTab");
      if (i == TabLinks && nl > 0) {
        const float lw = textW(c, names[i], tp, on);
        float bw = 0;
        {
          MonoText mono;
          bw = textW(c, badge, sgPx(11.0f), false);
        }
        const float sx = tx + (tw - (lw + 5.f + bw)) * 0.5f;
        textL(c, sx, cy, names[i], tc, tp, on);
        MonoText mono;
        textL(c, sx + lw + 5.f, cy, badge, P.hotText, sgPx(11.0f), false, tp);
      } else {
        textMid(c, tx, tx + tw, cy, names[i], tc, tp, on);
      }
      ImGui::PopID();
      tx += tw;
    }
  }
}

// ================================================================== motion sources
std::string dockName(int src) {
  if (src >= SrcEnv1 && src <= SrcEnv4) return "Envelope " + std::to_string(src - SrcEnv1 + 1);
  if (src >= SrcLfo1 && src <= SrcLfo10) return "LFO " + std::to_string(src - SrcLfo1 + 1);
  if (src >= SrcLfo1Y && src <= SrcLfo10Y) return "LFO " + std::to_string(src - SrcLfo1Y + 1) + " Y";
  return sourceLabel(src);
}
// A source row: grip, name, link count; click opens `view` (if >= 0). Drags from the grip.
void sourceRow(Ctx& c, int src, float x, float y, float w, bool sel, int view, const char* name, float h) {
  ImGui::PushID(src);
  ImGui::SetCursorScreenPos(c.p(x + 20, y));
  const bool click = ImGui::InvisibleButton("##row", c.F.sz(w - 20, h));
  const bool hv = ImGui::IsItemHovered();
  if (hv) c.u.hoverSrcNext = src;
  const bool armed = c.u.linkSrc == src;
  c.dl->AddRectFilled(c.p(x, y), c.p(x + w, y + h), sel ? c.P.headOn : (hv || armed ? c.P.panelHi : c.P.field), c.s(4));
  if (armed || sel) c.dl->AddRect(c.p(x, y), c.p(x + w, y + h), armed ? famCol(c, src) : c.P.lineHi, c.s(4), 0, std::max(1.0f, c.s(1.3f)));
  const int n = linksOf(c, src);
  char cnt[16] = "";
  if (n > 0) std::snprintf(cnt, sizeof cnt, "%d", n);
  const float cw = cnt[0] ? textW(c, cnt, 11.0f, false) + 8 : 0;
  c.dl->PushClipRect(c.p(x + 20, y), c.p(x + w - 4 - cw, y + h), true);
  labelBeside(c, x + 22, y, h, name, sel ? c.P.text : c.P.label, 11.5f, false);
  c.dl->PopClipRect();
  if (cnt[0]) {
    MonoText mono;
    labelBeside(c, x + w - 4 - cw + 3, y, h, cnt, famCol(c, src), 11.0f, false);
  }
  if (click && view >= 0) {
    if (view == VEnv) c.u.envTab = src - SrcEnv1;
    if (view == VLfo) c.u.lfoTab = (src - SrcLfo1) % kLfos;
    c.u.view = view;
  }
  if (hv) c.a.setHint(keycaps::fill(view >= 0 ? i18n::N_("%s: click to open \xC2\xB7 drag the dot onto a control to link it") : i18n::N_("%s: drag the dot onto a control to link it"), {dockName(src)}));
  sourceGrip(c, src, x + 11, y + h * 0.5f, 6.0f);
  ImGui::PopID();
}

// ================================================================== play bar and drawer
namespace {
// A switch chip: its power icon turns `onK` on and off, its name opens `view`.
void playChip(Ctx& c, const char* id, float x, float y, float w, float h, int onK, const char* name, int view, const char* hint) {
  ImGui::PushID(id);
  reach(onK);
  const bool on = val(c, onK) >= 0.5, sel = c.u.view == view;
  layoutBox(c, x, y, w, h, name);
  gl::audit::track(c.p(x, y), c.p(x + w, y + h));  // K-544: its power glyph and name are one chip (crowd::joined)
  ImGui::SetCursorScreenPos(c.p(x + 24.f, y));
  const bool openHit = ImGui::InvisibleButton("##open", c.F.sz(w - 24.f, h));
  gsf::live::item(gsf::camel(std::string("open ") + name).c_str());  // GSF: openArpeggiator / openPhrases (the chip's name opens its view)
  sgA11y(name);
  const bool hv = ImGui::IsItemHovered();
  if (sel) sgOnBox(c, x, y, w, h, 3.0f);
  else sgRaised(c, x, y, w, h, hv, false, 3.0f);
  sgPower(c, onK, x + 6.f, y + (h - 16.f) * 0.5f, 16.f);
  labelBeside(c, x + 28.f, y, h, name, sel ? c.P.hotText : (on || hv ? c.P.text : c.P.textDim), sgPx(11.0f), false);
  if (openHit) openView(c.u, sel ? VLayer : view);
  if (hv) c.a.setHint(hint);
  ImGui::PopID();
}
}  // namespace

void playBar(Ctx& c) {
  const Pal& P = c.P;
  const float y = kPlayY, h = kH - y, fy = y + 12.f, fh = 24.f;
  panelRect(c, 0, y, kW, h, P.chrome);
  hline(c, 0, kW, y + 0.5f, P.line);
  hline(c, 0, kW, y + 1.5f, theme::withAlpha(P.paper, P.dark ? 0.04f : 0.35f));
  {  // Poly / Mono / Legato
    reach(G_Mono);
    reach(G_Legato);
    const int mode = val(c, G_Mono) < 0.5 ? 0 : (val(c, G_Legato) >= 0.5 ? 2 : 1);
    const int hit = sgSeg(c, "vm", 24.f, fy, 192.f, fh, {"Poly", "Mono", "Legato"}, mode, 11.5f);
    if (ImGui::IsMouseHoveringRect(c.p(24.f, fy), c.p(216.f, fy + fh)))
      c.a.setHint("Poly: multiple notes. Mono: single voice. Legato: single voice gliding between held notes");
    if (hit >= 0 && hit != mode) {
      setv(c, G_Mono, hit == 0 ? 0 : 1);
      setv(c, G_Legato, hit == 2 ? 1 : 0);
    }
  }
  sgVField(c, G_Poly, 232.f, fy, 104.f, fh, "Voices");
  sgVField(c, G_PortaTime, 344.f, fy, 120.f, fh, "Glide");
  sgVField(c, G_Transpose, 472.f, fy, 128.f, fh, "Transpose");
  playChip(c, "arp", 624.f, fy, 120.f, fh, G_ArpOn, "Arpeggiator", VArp, "Arpeggiator: power toggles it, name opens it");
  playChip(c, "phr", 752.f, fy, 96.f, fh, G_ClipOn, "Phrases", VPhrases, "Phrases: power toggles phrase player, name opens it");
  // Key & Scale readout + Play More popup (reaches every extra play param)
  {
    static const std::vector<int> kPlayMore = {tailP(T_KeyFrom), G_Key, G_Scale, G_PortaCurve, G_PortaAlways, G_PortaScaled, G_BendUp, G_BendDown, G_Swing, G_SwingDiv};
    for (int k : kPlayMore) reach(k);
    const float kx = 864.f, kw = 166.f;
    ImGui::PushID("keyscale");
    ImGui::SetCursorScreenPos(c.p(kx, fy));
    if (ImGui::InvisibleButton("##ks", c.F.sz(kw, fh))) ImGui::OpenPopup("##ksmore");
    const bool hv = ImGui::IsItemHovered();
    if (hv) c.a.setHint("Key, scale, glide options, bend range, swing and key zones (click to edit)");
    const float tp = sgPx(11.0f);
    // K-477 H5: Key from the song: the song's key where the playhead is, "song"
    const bool fromSong = c.st.params.size() > static_cast<size_t>(tailP(T_KeyFrom)) && c.st.params[static_cast<size_t>(tailP(T_KeyFrom))] >= 0.5f;
    std::string keyS = ptext(c, G_Key), sclS = ptext(c, G_Scale);
    if (fromSong) {
      const ops::KeyAt k = ops::keyAt(c.a.doc.song(), static_cast<Tick>(c.a.engine.position()));
      keyS = k.found() ? ops::keyName(k.root, k.scale) : std::string(i18n::tr("own"));
      sclS = i18n::tr("from the song");
    }
    sgA11y(i18n::N_("Key and scale"), {}, keyS + ", " + sclS);
    float px = kx + 4.f;
    labelBeside(c, px, fy, fh, C_("musical key", "Key"), hv ? P.text : P.textDim, tp, false);
    px += textW(c, C_("musical key", "Key"), tp, false) + 5.f;
    labelBeside(c, px, fy, fh, keyS.c_str(), P.hotText, tp, false);
    px += textW(c, keyS.c_str(), tp, false) + (fromSong ? 5.75f : 12.f);  // (5.75: the dot's narrow left bearing)
    if (fromSong) {  // "Key G Major · from the song": the same 5 px gaps as Key -> value
      labelBeside(c, px, fy, fh, "\xC2\xB7", P.textDim, tp, false);
      px += textW(c, "\xC2\xB7", tp, false) + 5.f;
    }
    const float rem = kx + kw - px;
    if (rem > 40.f) {
      if (!fromSong) {
        labelBeside(c, px, fy, fh, C_("musical scale", "Scale"), hv ? P.text : P.textDim, tp, false);
        px += textW(c, C_("musical scale", "Scale"), tp, false) + 5.f;
      }
      std::string sc = sclS;
      const float sr = kx + kw - px;
      sc = fitCut(c, sc, sr, tp, false, 2);  // (translated, whole characters)
      if (!sc.empty()) labelBeside(c, px, fy, fh, sc.c_str(), fromSong ? P.textDim : P.hotText, tp, false);
    }
    if (ImGui::BeginPopup("##ksmore")) {
      paramRows(c, kPlayMore);
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Key zones..."))) c.u.view = VZones;
      ImGui::EndPopup();
    }
    ImGui::PopID();
  }
  {  // Keyboard drawer button (x = 1144, w = 112) — leaves empty space at left for Alt+K focus tests
    const float kx = 1144.f, w = 112.f;
    ImGui::SetCursorScreenPos(c.p(kx, fy));
    const bool click = ImGui::InvisibleButton("##kbd", c.F.sz(w, fh));
    gsf::live::item("keyboardDrawer");
    sgA11y(i18n::N_("Keyboard"));
    const bool hv = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    layoutBox(c, kx, fy, w, fh, "Keyboard");
    if (c.u.drawer) sgOnBox(c, kx, fy, w, fh, 3.0f);
    else sgRaised(c, kx, fy, w, fh, hv, act, 3.0f);
    const ImU32 ic = c.u.drawer ? P.hotText : (hv ? P.title : P.text);
    const float my = capMid(c, fy, fh, sgPx(11.0f), false);
    pianoGlyph(c, ImVec2(c.p(kx + 18.f, 0).x, my), ic);
    labelBeside(c, kx + 34.f, fy, fh, "Keyboard", ic, sgPx(11.0f), false);
    if (click) c.u.drawer = !c.u.drawer;
    if (hv) c.a.setHint("Keyboard drawer (Alt+K): pitch/mod wheels, bend range and playing keyboard");
    // dev (tests): where the Keyboard button is on screen, whether the drawer is open and how much of it was drawn
    if (static const bool rep = std::getenv("GL_PLASMA_DRAWER_REPORT") != nullptr; rep) {
      const ImVec2 a = edzoomui::toScreenHere(c.p(kx, fy)), b = edzoomui::toScreenHere(c.p(kx + w, fy + fh));
      static std::string last;
      char line[160];
      std::snprintf(line, sizeof line, "PLASMA_DRAWER open %d drawn %.0f button %.0f %.0f %.0f %.0f", c.u.drawer ? 1 : 0,
                    static_cast<double>(c.u.devDrawerDrawn), static_cast<double>((a.x + b.x) * 0.5f), static_cast<double>((a.y + b.y) * 0.5f),
                    static_cast<double>(b.x - a.x), static_cast<double>(b.y - a.y));
      if (last != line) last = line, std::fprintf(stderr, "%s\n", line);
      // the drawer's parts on screen, a dial under it, and the values (the rest of the sound as one checksum)
      const DrawerDev& dd = drawerDev();
      double sum = 0;
      for (size_t i = 0; i < c.st.params.size(); ++i) {
        const int k = static_cast<int>(i);
        if (k == G_PitchWheel || k == G_ModWheel || k == G_BendUp || k == G_BendDown || k == G_TrigOctave) continue;
        sum += static_cast<double>(c.st.params[i]) * static_cast<double>(i % 97 + 1);
      }
      static std::string lastDev;
      char dev[640];
      auto mid = [](const ImVec4& r) { return ImVec2((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f); };
      const ImVec2 pw = mid(dd.pitch), mw = mid(dd.mod);
      std::snprintf(dev, sizeof dev,
                    "PLASMA_DRAWER_DEV under %d %.0f %.0f gap %.0f %.0f pitch %.0f %.0f %.0f %.0f mod %.0f %.0f %.0f %.0f "
                    "up %.0f %.0f %.0f %.0f down %.0f %.0f %.0f %.0f oct %.0f %.0f %.0f %.0f keys %.0f %.0f %.0f %.0f "
                    "vals sum %.6f pw %.4f mw %.4f bu %d bd %d to %d key %d vel %.3f hot %d pop %d at %.0f %.0f rect %.0f %.0f %.0f %.0f",
                    dd.underK, static_cast<double>(dd.under.x), static_cast<double>(dd.under.y), static_cast<double>(dd.gap.x), static_cast<double>(dd.gap.y),
                    static_cast<double>(pw.x), static_cast<double>(pw.y), static_cast<double>(dd.pitch.z - dd.pitch.x), static_cast<double>(dd.pitch.w - dd.pitch.y),
                    static_cast<double>(mw.x), static_cast<double>(mw.y), static_cast<double>(dd.mod.z - dd.mod.x), static_cast<double>(dd.mod.w - dd.mod.y),
                    static_cast<double>(dd.up.x), static_cast<double>(dd.up.y), static_cast<double>(dd.up.z), static_cast<double>(dd.up.w),
                    static_cast<double>(dd.down.x), static_cast<double>(dd.down.y), static_cast<double>(dd.down.z), static_cast<double>(dd.down.w),
                    static_cast<double>(dd.oct.x), static_cast<double>(dd.oct.y), static_cast<double>(dd.oct.z), static_cast<double>(dd.oct.w),
                    static_cast<double>(dd.keys.x), static_cast<double>(dd.keys.y), static_cast<double>(dd.keys.z), static_cast<double>(dd.keys.w), sum,
                    val(c, G_PitchWheel), val(c, G_ModWheel), vali(c, G_BendUp), vali(c, G_BendDown), vali(c, G_TrigOctave), dd.lastKey,
                    static_cast<double>(dd.lastVel), dd.hot ? 1 : 0, dd.pop ? 1 : 0, static_cast<double>(dd.at.x), static_cast<double>(dd.at.y),
                    static_cast<double>(dd.screen.x), static_cast<double>(dd.screen.y), static_cast<double>(dd.screen.z), static_cast<double>(dd.screen.w));
      if (c.u.drawer && lastDev != dev) lastDev = dev, std::fprintf(stderr, "%s\n", dev);
    }
  }
}

// The whole editor.
void drawFrame(Ctx& c) {
  Ui& u = c.u;
  clearPictures();  // the pictures a double-click opens from, registered as they are drawn
  const Pal& P = c.P;
  // keys (the editor's window has focus and no text field is active)
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {  // used here: the app does not act on the same Esc
      if (u.linkSrc >= 0) u.linkSrc = -1, keys::claimEscape();
      else if (isOverlay(u.view) || u.large || (tabOf(u.view) == TabSynth && u.view != VLayer)) beginClose(u), keys::claimEscape();
    }
    // (GitHub #42: while the typing keyboard is on, [ and ] step its octave only.)
    const bool prev = !keys::typingKeyboardTakes(ImGuiKey_LeftBracket) && ImGui::IsKeyPressed(ImGuiKey_LeftBracket, false);
    const bool next = !keys::typingKeyboardTakes(ImGuiKey_RightBracket) && ImGui::IsKeyPressed(ImGuiKey_RightBracket, false);
    if (prev || next) {
      const int d = next ? 1 : -1;
      if (u.view == VLayer) u.layer = (u.layer + d + kOscs) % kOscs;
      if (u.view == VEnv) u.envTab = (u.envTab + d + kEnvs) % kEnvs;
      if (u.view == VLfo) u.lfoTab = (u.lfoTab + d + kLfos) % kLfos;
    }
  }
  // the keyboard drawer: Alt+K or the Keyboard button; it slides (a fifth of a second)
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && ImGui::GetIO().KeyAlt &&
      ImGui::IsKeyPressed(ImGuiKey_K, false))
    u.drawer = !u.drawer;
  {
    const float want = u.drawer && !isOverlay(u.view) ? 1.f : 0.f;
    const bool anim = motion::animationsOn() && !std::getenv("GL_PLASMA_VIEW") && !std::getenv("GL_PLASMA_VIEWS");
    u.drawerT = anim ? (std::fabs(want - u.drawerT) < 0.01f ? want : u.drawerT + (want - u.drawerT) * std::min(1.f, ImGui::GetIO().DeltaTime * 14.f)) : want;
  }
  panelRect(c, 0, 0, kW, kH, P.frame);
  const bool overlay = isOverlay(u.view);
  const bool drawerOn = drawerH(u) >= 1 && !overlay;
  u.devDrawerDrawn = 0;  // (drawer() sets the height it drew)
  drawerDev().rect = ImVec4(0, 0, 0, 0), drawerDev().underK = -1;
  // While the pointer is over the drawer, the editor under it must not see it: no hover, click,
  // drag or wheel reaches the controls it covers. The drawer is drawn first; then the pointer is
  // moved off for the rest of the frame (and put back when drawFrame returns) unless a control
  // outside the drawer is held (a drag that started above it carries on).
  struct PointerOff {
    bool on = false;
    ImVec2 pos{0, 0};
    float wheel = 0, wheelH = 0;
    ~PointerOff() {
      if (!on) return;
      ImGuiIO& io = ImGui::GetIO();
      io.MousePos = pos, io.MouseWheel = wheel, io.MouseWheelH = wheelH;
    }
  } pointerOff;
  if (drawerOn) {
    c.dl->ChannelsSplit(2);
    c.dl->ChannelsSetCurrent(1);
    layoutLayer(3);
    const bool held = drawer(c);
    c.dl->ChannelsSetCurrent(0);
    layoutLayer(0);
    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 a = c.p(0, kPlayY - drawerH(u)), b = c.p(drawerW(u), kPlayY);
    const bool over = ImGui::IsMousePosValid() && io.MousePos.x >= a.x && io.MousePos.x < b.x && io.MousePos.y >= a.y && io.MousePos.y < b.y;
    const bool otherHeld = ImGui::GetActiveID() != 0 && !held;
    if (over && !otherHeld && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
      pointerOff.on = true, pointerOff.pos = io.MousePos, pointerOff.wheel = io.MouseWheel, pointerOff.wheelH = io.MouseWheelH;
      io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX), io.MouseWheel = 0, io.MouseWheelH = 0;
    }
  }
  routesBegin(c);
  if (pui::headerDrawn(c.t)) topSync(c);  // B2: the plugin header shows the sound picker, the switches and the pages
  else topBar(c);
  // Tab flips Panels / Patch while the editor has the keyboard
  // (not while a popup is open or a control is held, and not when the shortcut set gives plain Tab to the app)
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
      !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyAlt && !ImGui::GetIO().KeySuper &&
      !ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
    const char* app = keys::label("view.toggleMain");
    if (!app || std::strcmp(app, "Tab") != 0) u.patch = !u.patch;
  }
  // the panel pages open only as a block's advanced panel (VRootTex opens Root/Texture in All settings)
  if (!u.large && u.view == VRootTex) u.stageSrc = std::clamp(u.src, 3, 4), u.view = VLayer;
  if (!u.large && (u.view == VFilters || u.view == VAmp)) u.view = VLayer;
  // the advanced panel grows from its block (a fifth of a second), and shrinks back on close
  {
    const bool anim = motion::animationsOn() && !std::getenv("GL_PLASMA_VIEW") && !std::getenv("GL_PLASMA_VIEWS");
    const float step = anim ? ImGui::GetIO().DeltaTime / 0.18f : 1.f;
    if (u.closing) {
      u.expandT -= step;
      if (u.expandT <= 0) finishClose(u);
    } else {
      u.expandT = std::min(1.f, u.expandT + step);
    }
  }
  const bool growing = u.expandT < 1 && u.expandFrom.z > u.expandFrom.x && u.view != VLayer && !(u.view == VEffects && !u.large);
  ImRect growClip;
  if (growing) {
    const float t = 1.f - (1.f - u.expandT) * (1.f - u.expandT);  // ease out
    const ImVec2 a0(u.expandFrom.x, u.expandFrom.y), b0(u.expandFrom.z, u.expandFrom.w), a1 = c.p(0, kTopH), b1 = c.p(kW, kPlayY);
    growClip = ImRect(ImVec2(a0.x + (a1.x - a0.x) * t, a0.y + (a1.y - a0.y) * t), ImVec2(b0.x + (b1.x - b0.x) * t, b0.y + (b1.y - b0.y) * t));
  }
  if (u.patch && !overlay && tabOf(u.view) != TabSynth && tabOf(u.view) != TabEffects) u.patch = false;
  if (u.patch && !overlay) {
    kStageW = 1000;
    patchView(c);
    playBar(c);
    drawRoutes(c);
    if (drawerOn) c.dl->ChannelsMerge();
    return;
  }
  kStageW = kW;
  if (growing) {  // the tab under the panel, then the panel inside its growing rectangle
    if (tabOf(u.view) == TabEffects) effectsTab(c);
    else synthTab(c);
    ImGui::PushClipRect(growClip.Min, growClip.Max, true);
  }
  if (!overlay && (u.view == VLayer || (u.view == VEffects && !u.large))) {
    if (u.view == VLayer) synthTab(c);
    else effectsTab(c), sidebar(c);
    playBar(c);
    drawRoutes(c);
    if (drawerOn) c.dl->ChannelsMerge();
    return;
  }
  panelRect(c, 0, kStageHeadY, kStageW, kStageB - kStageHeadY, P.frame);
  if (overlay) {
    layoutLayer(2);
    switch (u.view) {
      case VPhrases: clipEditor(c); break;
      case VTable: wtEditor(c); break;
      default: libraryPage(c); break;
    }
    layoutLayer(0);
  } else {
    // with the drawer out the view is shorter: it scrolls (wheel) so nothing hides behind it
    const float dh = drawerH(u);
    u.stageScroll = gl::clampSafe(u.stageScroll, 0.f, dh);
    if (dh > 0 && ImGui::IsMouseHoveringRect(c.p(0, kStageHeadY), c.p(kStageW, kPlayY - dh)) && ImGui::GetIO().MouseWheel != 0 && !ImGui::IsAnyItemActive())
      u.stageScroll = gl::clampSafe(u.stageScroll - ImGui::GetIO().MouseWheel * 48.f, 0.f, dh);
    skin::Form G = c.F;
    G.o.y -= u.stageScroll * G.s;
    Ctx sc{c.a, c.t, G, c.dl, c.st, c.m, c.u, c.P, c.live, c.hasLive, c.graph};
    ImGui::PushClipRect(c.p(0, kStageHeadY), c.p(kStageW, kPlayY - dh), true);
    if (dh > 0) layoutScroll(c);
    stageView(sc);
    ImGui::PopClipRect();
    if (dh > 0) {  // its scroll bar
      const float vh = kPlayY - dh - kStageHeadY, total = vh + dh, th = vh * vh / total, ty = kStageHeadY + (vh - th) * u.stageScroll / dh;
      c.dl->AddRectFilled(c.p(kStageW - 6, ty), c.p(kStageW - 3, ty + th), c.P.lineHi, c.s(2));
    }
  }
  if (growing) {
    ImGui::PopClipRect();
    c.dl->AddRect(growClip.Min, growClip.Max, c.P.lineHi, c.s(8), 0, std::max(1.f, c.s(1.5f)));
  }
  playBar(c);
  if (!overlay) drawRoutes(c);
  if (drawerOn) c.dl->ChannelsMerge();
}

// The full-width view of u.view (drawn in a context that may be scrolled).
void stageView(Ctx& c) {
  {
    switch (c.u.view) {
      case VLayer: layerView(c); break;
      case VRootTex: rootTextureView(c); break;
      case VFilters: filtersView(c); break;
      case VAmp: ampView(c); break;
      case VRouting: routingView(c); break;
      case VEffects: effectsView(c); break;
      case VEnv: envView(c); break;
      case VLfo: lfoView(c); break;
      case VKeys: keysView(c); break;
      case VLinks: linksView(c); break;
      case VArp: arpView(c); break;
      case VZones: mappingPanel(c); break;
      case VVoices: playPage(c); break;
      default: setupView(c); break;
    }
  }
}


// ================================================================== Panels
void scrollBody(Ctx& c, float x, float y0, float w, float y1, float& sc, float& content,
                const std::function<float(Ctx&, float, float, float)>& fn) {
  const float bh = y1 - y0;
  sc = gl::clampSafe(sc, 0.f, std::max(0.f, content - bh));
  const ImVec2 a = c.p(x + 3, y0), b = c.p(x + w - 3, y1);
  ImGui::PushClipRect(a, b, true);
  layoutScroll(c);
  skin::Form G = c.F;
  G.o.y -= sc * G.s;
  Ctx cc{c.a, c.t, G, c.dl, c.st, c.m, c.u, c.P, c.live, c.hasLive, c.graph};
  // the hidden part of the body must not grow the window's content (the host would shrink the editor)
  ImGuiWindow* win = ImGui::GetCurrentWindow();
  const ImVec2 keepMax = win->DC.CursorMaxPos;
  const float end = fn(cc, x + 12, y0 + 4, w - 24 - (content > bh ? 6 : 0));
  win->DC.CursorMaxPos = keepMax;
  ImGui::PopClipRect();
  content = end - y0 + 8;
  if (content > bh) {
    if (ImGui::IsMouseHoveringRect(a, b) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && !ImGui::IsAnyItemActive()) {
      const float wh = ImGui::GetIO().MouseWheel;
      if (wh != 0) sc = gl::clampSafe(sc - wh * 48.f, 0.f, content - bh);
    }
    const float th = bh * bh / content, ty = y0 + (bh - th) * (sc / std::max(1.f, content - bh));
    c.dl->AddRectFilled(c.p(x + w - 8, y0), c.p(x + w - 5, y1), theme::withAlpha(c.P.line, 0.5f), c.s(2));
    c.dl->AddRectFilled(c.p(x + w - 8, ty), c.p(x + w - 5, ty + th), c.P.lineHi, c.s(2));
  }
}
}  // namespace gl::packs::plasma::ui
