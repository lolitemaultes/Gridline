// Gridline — "seltmann" pack: the editor's Library column form (0.8.0, the user's pick "A"), drawn
// at the Standard and Full heights. One grid: a column on the left holds what you pick from and the
// work area sits on the right; every row shares that one column edge.
//   Source | Tempo     the kind and the file, Load / From URL / Record; the tempo with /2, x2 and Tap,
//                      Follow the project, the Sound / Grid / Loops cards and the "more" menu
//   Layouts | Chop     the layout library (search, groups, rows of name and regions, star, hold to
//                      hear, Save...) beside the waveform and the sequence (songs: the whole-song strip
//                      above, the section buttons below)
//   Transport          Play and the tool in the column; the chop sizes and Modes... from the column
//                      edge; the drag handles, Make loops and Send to project on the right
//   the hint line
//   Pattern | Pads     (Full) the pattern octave as 6 x 2 keys beside a pad per region (16 to a page)
// Every control row is kCtl tall; cards 10 px apart with 10 px padding; 6 px between the controls of
// a group, 20 px between groups. Colours are theme roles only (dusk::colors, theme::pal).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>
#include "../../../third_party/imgui/imgui_internal.h"
#include "../../app/BrowserUi.h"
#include "../../app/DuskGridUi.h"
#include "../../app/EditorZoomUi.h"
#include "../../app/Theme.h"
#include "../../app/UrlImportUi.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../core/Settings.h"
#include "seltmann_ui.h"

namespace gl::packs::seltmann::sui {

namespace fs = std::filesystem;

namespace {

constexpr float kCtl = 28;    // every control row is this tall
constexpr float kGap = 10;    // between cards
constexpr float kPad = 10;    // inside a card
constexpr float kInner = 6;   // between the controls of one group
constexpr float kGroup = 20;  // between groups of a row
constexpr float kTitleH = 30;  // a card's title line
constexpr float kCapH = 16 + 6;  // a caption line over a control row
constexpr float kHeaderH = kPad + kCapH + kCtl + kPad;
constexpr float kTransportH = kCtl + 2 * kPad;
constexpr float kHintH = 18;
constexpr float kPadsH = 64;  // the pads and the pattern keys (Full)
constexpr float kKeysH = kTitleH + kPadsH + kPad;
constexpr float kStripH = 40, kSectionsH = kCtl;
constexpr float kFBody = 14.0f, kFTitle = 14.5f, kFCap = 11.0f, kFFact = 12.5f;

// The widths of one frame (narrow: the editor hosted in a pane under 1100 px).
struct Geo {
  float W = 1120;
  bool narrow = false;
  float colL = 264, colR0 = 274;  // the one column edge every row shares
  float tempoBtn = 40, tapW = 52, panelW = 76, chopCell = 44, modesW = 76, playW = 104;
};

Geo geoFor(float W) {
  Geo g;
  g.W = W;
  g.narrow = W < 1100;
  if (g.narrow) {
    g.colL = 248;
    g.tempoBtn = 36, g.tapW = 44, g.panelW = 62, g.chopCell = 38, g.modesW = 72, g.playW = 92;
  }
  g.colR0 = g.colL + kGap;
  return g;
}

dusk::Canvas canvas() {
  dusk::Canvas cv;
  cv.dl = ImGui::GetWindowDrawList();
  cv.o = ImVec2(0, 0);
  cv.s = 1.0f;
  cv.c = dusk::colors();
  return cv;
}

void cardAt(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1) { dusk::card(cv, p0.x, p0.y, p1.x - p0.x, p1.y - p0.y); }

ImFont* capFont(App& a) { return a.fontMonoBold ? a.fontMonoBold : a.fontMono; }
std::string upper(const char* s) {
  std::string up = i18n::tr(s);
  for (char& c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return up;
}
void capText(ImDrawList* dl, App& a, ImVec2 p, ImU32 col, const char* s) { dl->AddText(capFont(a), kFCap, p, col, upper(s).c_str()); }

// A card's title, then its facts (dim, ellipsized to maxW).
void cardTitleAt(ImDrawList* dl, App& a, ImVec2 p, float maxW, const char* title, const char* sub = nullptr) {
  const auto& C = dusk::colors();
  const char* t = i18n::tr(title);
  dl->AddText(a.fontBold, kFTitle, p, C.textHi, t);
  if (sub && *sub) {
    const float tw = std::round(a.fontBold->CalcTextSizeA(kFTitle, 1e9f, 0, t).x) + 10;
    theme::textEllipsis(dl, a.fontRegular, kFFact, ImVec2(p.x + tw, p.y + 1), maxW - tw, C.textDim, sub);
  }
}

// A raised button of the family (one height, centred label, optional icon; on = lit, primary = filled).
bool pbtn(const char* id, ImVec2 p0, ImVec2 sz, const char* label, bool on = false, const char* hint = nullptr, int icon = -1, bool primary = false,
          ImU32 iconCol = 0) {
  App& a = app();
  const dusk::Canvas cv = canvas();
  const auto& C = cv.c;
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, sz);
  if (label && *label) {  // the English label for the item hooks (the dev "atitem" finds it by name)
    ImGuiContext& g = *ImGui::GetCurrentContext();
    IMGUI_TEST_ENGINE_ITEM_INFO(g.LastItemData.ID, label, g.LastItemData.StatusFlags);
  }
  const bool hv = ImGui::IsItemHovered(), ac = ImGui::IsItemActive();
  const ImVec2 p1(p0.x + sz.x, p0.y + sz.y);
  const float r = 4;
  ImU32 ink;
  if (primary) {
    const ImU32 f = ac ? theme::mix(C.hot, theme::pal().ink, 0.08f) : hv ? theme::mix(C.hot, theme::pal().paper, 0.10f) : C.hot;
    dusk::vgradRect(cv.dl, p0, p1, f, theme::mix(f, theme::pal().ink, 0.12f), r);
    cv.dl->AddRect(p0, p1, theme::mix(C.hot, theme::pal().ink, 0.25f), r, 0, 1.0f);
    ink = theme::contrastText(C.hot);
  } else if (on) {
    dusk::vgradRect(cv.dl, p0, p1, C.onTop, C.onBot, r);
    cv.dl->AddRect(p0, p1, C.onBorder, r, 0, 1.0f);
    ink = C.hot;
  } else {
    dusk::vgradRect(cv.dl, p0, p1, ac ? C.raisedBot : hv ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
    cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
    cv.dl->AddRect(p0, p1, hv ? C.onBorder : C.raisedBorder, r, 0, 1.0f);
    ink = hv ? C.textHi : C.text;
  }
  const char* text = label && *label ? i18n::tr(label) : "";
  ImFont* f = (on || primary) ? a.fontBold : a.fontRegular;
  const float iw = icon >= 0 ? 14.0f : 0.0f, sp = (icon >= 0 && *text) ? 6.0f : 0.0f;
  const float room = sz.x - 12 - iw - sp;
  const float tw = *text ? std::min(room, f->CalcTextSizeA(kFBody, 1e9f, 0, text).x) : 0.0f;
  const float x = std::round((p0.x + p1.x - (iw + sp + tw)) * 0.5f);
  const float cy = (p0.y + p1.y) * 0.5f;
  if (icon >= 0) ui::drawIcon(cv.dl, static_cast<ui::Icon>(icon), ImVec2(x + 7, cy), 13, iconCol ? iconCol : ink);
  if (*text) theme::textEllipsis(cv.dl, f, kFBody, ImVec2(x + iw + sp, std::round(theme::textTop(f, kFBody, p0.y, sz.y))), room, ink, text);
  if (hv && hint) ui::Tooltip(i18n::tr(hint));
  return clicked;
}

// A segmented selector of the family over an int (equal cells, one height); `trace` names each
// cell for scripted runs.
bool pseg(Ed& e, const char* id, ImVec2 p0, float w, const char* const* labels, int n, int& cur, const char* const* hints = nullptr,
          const char* const* trace = nullptr) {
  const dusk::Canvas cv = canvas();
  bool changed = false;
  ImGui::PushID(id);
  const float cw = w / static_cast<float>(n);
  for (int i = 0; i < n; ++i) {
    const ImVec2 q0(std::round(p0.x + cw * i), p0.y), q1(std::round(p0.x + cw * (i + 1)) - (i + 1 < n ? 1.0f : 0.0f), p0.y + kCtl);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(q0);
    if (ImGui::InvisibleButton("##seg", ImVec2(q1.x - q0.x, kCtl)) && cur != i) cur = i, changed = true;
    const bool hv = ImGui::IsItemHovered();
    if (hv && hints && hints[i]) ui::Tooltip(i18n::tr(hints[i]));
    dusk::segFace(cv, q0, q1, i == cur, hv, i18n::tr(labels[i]), 13.5f);
    if (trace) e.btns.push_back({trace[i], ImVec2(std::round((q0.x + q1.x) * 0.5f), std::round((q0.y + q1.y) * 0.5f))});
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

// (trace) a row of the editor: its name and where it shows on screen
void traceRow(std::string& rows, const char* name, float x0, float y0, float x1, float y1) {
  char rb[96];
  const ImVec2 q0 = edzoomui::toScreenHere(ImVec2(x0, y0)), q1 = edzoomui::toScreenHere(ImVec2(x1, y1));
  std::snprintf(rb, sizeof rb, "%s%s %.0f %.0f %.0f %.0f", rows.empty() ? "" : "; ", name, q0.x, q0.y, q1.x, q1.y);
  rows += rb;
}

// ---- the file and its facts --------------------------------------------------------------------
std::string factsOf(const Model& m, bool song) {
  std::string facts;
  char b[64];
  if (m.grid.kind != KindOneShot && m.grid.kind != KindAmbient) {
    const int bars = static_cast<int>(std::lround(regionBars(m)));
    std::snprintf(b, sizeof b, "%d %s", bars, bars == 1 ? i18n::tr("bar") : i18n::tr("bars"));
    facts = std::string(b) + (song ? std::string(" ") + i18n::tr("chopped") : std::string());
  }
  facts += (facts.empty() ? "" : " \xC2\xB7 ") + fmtTime(m.srcFrames / std::max(1.0, m.srcRate));
  std::snprintf(b, sizeof b, "%d %s", static_cast<int>(m.slices.size()), m.slices.size() == 1 ? i18n::tr("region") : i18n::tr("regions"));
  facts += std::string(" \xC2\xB7 ") + b;
  facts += std::string(" \xC2\xB7 ") + chopSummaryText(m);
  if (m.grid.key >= 0 && m.grid.kind != KindBreak && m.grid.keyConfidence >= 0.25) facts += std::string(" \xC2\xB7 ") + i18n::tr(keyName(m.grid.key, m.grid.minor));
  return facts;
}

// The kind chip and the file name on one line, centred on cy.
void nameLine(App& a, Ed& e, float x, float cy, float maxW) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const auto& C = dusk::colors();
  const char* k = kindLabel(e.m.grid.kind);
  const float tw = a.fontBold->CalcTextSizeA(11.5f, 1e9f, 0, k).x;
  const ImVec2 c0(x, std::round(cy - 10)), c1(x + std::round(tw) + 16, std::round(cy + 10));
  dl->AddRectFilled(c0, c1, theme::withAlpha(C.hot, 0.14f), 4);
  dl->AddRect(c0, c1, theme::withAlpha(C.hot, 0.55f), 4);
  theme::centreText(dl, a.fontBold, 11.5f, c0, c1, C.dark ? C.hot : C.textHi, k);
  ImGui::SetCursorScreenPos(c0);
  ImGui::InvisibleButton("##skind", ImVec2(c1.x - c0.x, c1.y - c0.y));
  if (ImGui::IsItemHovered())
    ui::Tooltip(i18n::tr("What Seltmann heard. It picks the automatic chop: breaks on their hits, loops and songs by beats and bars, "
                         "one-shots at their transients."));
  const std::string file = fs::path(e.path).filename().string();
  const float nx = c1.x + 10;
  theme::textEllipsis(dl, a.fontBold, 13.5f, ImVec2(nx, std::round(theme::textTop(a.fontBold, 13.5f, cy - 10, 20))), std::max(30.0f, x + maxW - nx), C.textHi,
                      file.c_str());
}

// ---- Source: Load, From URL, Record (equal widths) ----------------------------------------------
void sourceButtons(App& a, const PluginTarget& t, Ed& e, ImVec2 p, float bw) {
  if (pbtn("##sload", p, ImVec2(bw, kCtl), i18n::N_("Load..."), false, i18n::N_("Load a song, a loop or any audio file"))) openLoadDialog(a, t, e);
  noteBtn(e, "load");
  // K-408: a web link's audio, fetched and loaded into this instance (as the other samplers do)
  if (pbtn("##surl", ImVec2(p.x + bw + kInner, p.y), ImVec2(bw, kCtl), i18n::N_("From URL"), false, i18n::N_("Import from URL: a web link's audio, chopped here")))
    urlimportui::openForPlugin(a, t, 0);
  noteBtn(e, "url");
  if (pbtn("##srectake", ImVec2(p.x + 2 * (bw + kInner), p.y), ImVec2(bw, kCtl), i18n::N_("Record"), recorderOpenFor(t),
           i18n::N_("Record a new take into this instance (keep the chop or analyse it fresh)"), static_cast<int>(ui::Icon::Record), false, theme::pal().danger))
    openRecorder(a, t);
  noteBtn(e, "rectake");
}

// ---- Tempo: the BPM field (double-click to type), /2, x2, Tap ------------------------------------
float tempoWidth(const Geo& g, bool tap) { return 104 + 2 * (kInner + g.tempoBtn) + (tap ? kInner + g.tapW : 0.0f); }

void tempoGroup(App& a, const PluginTarget& t, Ed& e, const Geo& g, ImVec2 p, bool tap) {
  drawBpm(a, t, e, p, false);
  float x = p.x + 104 + kInner;
  if (pbtn("##shalf", ImVec2(x, p.y), ImVec2(g.tempoBtn, kCtl), "/2", false, i18n::N_("Half the tempo: the analysis heard double time"))) {
    Model m = e.m;
    gridHalve(m.grid);
    rechopKeepPattern(m, sampleOf(e).get());
    commit(a, t, e, m, i18n::N_("Half tempo"));
  }
  x += g.tempoBtn + kInner;
  if (pbtn("##sdbl", ImVec2(x, p.y), ImVec2(g.tempoBtn, kCtl), "x2", false, i18n::N_("Double the tempo: the analysis heard half time"))) {
    Model m = e.m;
    gridDouble(m.grid);
    rechopKeepPattern(m, sampleOf(e).get());
    commit(a, t, e, m, i18n::N_("Double tempo"));
  }
  x += g.tempoBtn + kInner;
  if (!tap) return;  // (a narrow pane: Tap is in the Grid card)
  if (pbtn("##stap", ImVec2(x, p.y), ImVec2(g.tapW, kCtl), i18n::N_("Tap"), false, i18n::N_("Tap along on the beat; after four taps the tempo follows (bar 1 stays)"))) {
    Analysis& gr = e.m.grid;
    if (!e.taps.empty() && a.now - e.taps.back() > 2.0) e.taps.clear();
    e.taps.push_back(a.now);
    const double bpm = tapTempo(e.taps);
    if (bpm > 0 && e.taps.size() >= 4 && !gr.beats.empty()) {
      Model nm = e.m;
      gridSetBpm(nm.grid, bpm, nm.grid.beats[static_cast<size_t>(std::clamp(nm.grid.bar1, 0, static_cast<int>(nm.grid.beats.size()) - 1))]);
      nm.grid.loopFit = false;
      rechopKeepPattern(nm, sampleOf(e).get());
      commit(a, t, e, nm, i18n::N_("Tap tempo"), 0x5E17A9ull);
    }
  }
  noteBtn(e, "tap");
}

void followSeg(App& a, const PluginTarget& t, Ed& e, ImVec2 p, float w) {
  static const char* const l[3] = {i18n::N_("Stretch"), i18n::N_("Resample"), i18n::N_("Off")};
  static const char* const h[3] = {i18n::N_("Follow the project tempo time-stretched: the pitch stays"),
                                   i18n::N_("Follow the project tempo sped up or slowed down: the pitch follows (vinyl)"),
                                   i18n::N_("Play at the sample's own tempo")};
  static const char* const tr[3] = {"followstretch", "followresample", "followoff"};
  const int sync = static_cast<int>(std::lround(paramOf(a, t, SmSync)));
  int cur = sync == SyncResample ? 1 : sync == SyncOriginal ? 2 : 0;
  if (pseg(e, "##sfollow", p, w, l, 3, cur, h, tr)) pui::setParamValue(a, t, SmSync, cur == 1 ? SyncResample : cur == 2 ? SyncOriginal : SyncStretch, false);
}

// Sound / Grid / Loops: each opens its card under the button.
void panelButtons(Ed& e, ImVec2 p, float bw) {
  struct C {
    int card;
    const char* id;
    const char* text;
    const char* hint;
    const char* trace;
  };
  static const C cs[3] = {{CardSound, "##scsound", i18n::N_("Sound"), i18n::N_("Keys, speed, base note, the envelope, filter and mix"), "sound"},
                          {CardGrid, "##scgrid", i18n::N_("Grid"), i18n::N_("Tap the tempo, nudge the grid, meter, bar 1, analyse again"), "grid"},
                          {CardLoops, "##scloops", i18n::N_("Loops"), i18n::N_("The pattern, the best phrases and the sections to drag out"), "loops"}};
  for (int i = 0; i < 3; ++i) {
    const float x = p.x + i * (bw + kInner);
    if (pbtn(cs[i].id, ImVec2(x, p.y), ImVec2(bw, kCtl), cs[i].text, e.card == cs[i].card, cs[i].hint))
      toggleCard(e, cs[i].card, ImVec2(x + bw * 0.5f, p.y + kCtl), true);
    noteBtn(e, cs[i].trace);
  }
}

// The rest, in one menu: the editor's height (Auto / Compact / Standard / Full, for you), Steps,
// Takes, unlinking the sent pattern and the editor's keys.
void moreMenu(App& a, const PluginTarget& t, Ed& e, ImVec2 p) {
  if (pbtn("##smore", p, ImVec2(kCtl, kCtl), "", false, i18n::N_("More: the editor's height, steps, takes, the sent pattern, the editor's keys"),
           static_cast<int>(ui::Icon::More)))
    ImGui::OpenPopup("##smorepop");
  noteBtn(e, "more");
  ImGui::SetNextWindowPos(ImVec2(p.x + kCtl, p.y + kCtl + 2), ImGuiCond_Always, ImVec2(1, 0));
  if (ImGui::BeginPopup("##smorepop")) {
    const ImVec2 at = ImGui::GetIO().MousePos;
    if (ImGui::BeginMenu(i18n::tr("Height"))) {
      static const char* const l[4] = {i18n::N_("Auto"), i18n::N_("Compact"), i18n::N_("Standard"), i18n::N_("Full")};
      static const char* const h[4] = {i18n::N_("The height follows the room the editor has (remembered for you, not in the project)"),
                                       i18n::N_("One row and the ribbon: for a device band"), i18n::N_("The layouts, the ribbon and the tools"),
                                       i18n::N_("Everything: the layouts, the pattern keys and the pads")};
      const int choice = heightChoice(a.settings.getString("seltmann.height"));
      for (int i = 0; i < 4; ++i) {
        if (ImGui::MenuItem(i18n::tr(l[i]), nullptr, choice == i - 1)) {
          a.settings.set("seltmann.height", heightChoiceName(i - 1));
          a.settings.save(Settings::defaultPath());
        }
        if (ImGui::IsItemHovered()) ui::Tooltip(i18n::tr(h[i]));
      }
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(i18n::tr("Steps..."))) openCard(e, CardSteps, at, true);
    if (!e.takes.empty() && ImGui::MenuItem(i18n::tr("Takes..."))) openCard(e, CardTakes, at, true);
    if (ImGui::MenuItem(i18n::tr("Show the loops folder"))) browserui::revealInFileManager(a, loopsDir(a));  // K-445
    if (ImGui::IsItemHovered()) a.setHint(loopsDir(a));
    LinkState ls = LinkNone;
    linkedPatternOf(a, t, &ls);
    if (ls != LinkNone && ImGui::MenuItem(i18n::tr("Unlink the sent pattern"))) unlink(a, t);
    editorKeyMenu(a, t, e);
    ImGui::EndPopup();
  }
}

// ---- Transport -----------------------------------------------------------------------------------
void playButton(App& a, const PluginTarget& t, Ed& e, ImVec2 p, float w) {
  e.playBtn = ImVec2(p.x + w * 0.5f, p.y + kCtl * 0.5f);
  if (pbtn("##splay", p, ImVec2(w, kCtl), e.pattern.on ? i18n::N_("Stop") : i18n::N_("Play"), e.pattern.on,
           e.pattern.on ? i18n::N_("Stop the pattern") : i18n::N_("Play the pattern (or hold a key in the octave below the base note)"),
           static_cast<int>(e.pattern.on ? ui::Icon::Stop : ui::Icon::Play), !e.pattern.on))
    togglePattern(a, t, e);
}

void toolSeg(Ed& e, ImVec2 p, float w) {
  static const char* const l[3] = {i18n::N_("Play"), i18n::N_("Cut"), i18n::N_("Grid")};
  static const char* const h[3] = {i18n::N_("Click a region to play it and open its card"),
                                   i18n::N_("Double-click to add a cut, drag a cut to move it, right-click a cut to remove it"),
                                   i18n::N_("Drag the bar-1 flag to move the grid, Alt+drag a bar line to stretch it")};
  static const char* const tr[3] = {"toolplay", "toolcut", "toolgrid"};
  pseg(e, "##stool", p, w, l, 3, e.tool, h, tr);
}

float chopWidth(const Geo& g) { return 7 * g.chopCell + kInner + g.modesW; }

void chopSeg(App& a, const PluginTarget& t, Ed& e, const Geo& g, ImVec2 p) {
  static const char* const l[7] = {i18n::N_("Auto"), i18n::N_("1 bar"), "1/2", "1/4", "1/8", "1/16", i18n::N_("Hits")};
  static const char* const h[7] = {i18n::N_("The size that suits the material: breaks on their hits in eighths or sixteenths, loops and songs by beats and bars"),
                                   i18n::N_("One region per bar"), i18n::N_("Half a bar per region"), i18n::N_("One beat per region"),
                                   i18n::N_("Eighth notes"), i18n::N_("Sixteenth notes"), i18n::N_("Cut at the hits (drum hits, note starts)")};
  static const char* const tr[7] = {"chopauto", "chop1bar", "chophalf", "chopbeat", "chop8", "chop16", "chophits"};
  int cur = chopSizeOf(e.m);
  if (pseg(e, "##schopsize", p, 7 * g.chopCell, l, 7, cur, h, tr) && cur >= 0) setChopSize(a, t, e, cur);
  const float x = p.x + 7 * g.chopCell + kInner;
  if (pbtn("##schopmore", ImVec2(x, p.y), ImVec2(g.modesW, kCtl), i18n::N_("Modes..."), e.card == CardChop,
           i18n::N_("Every chop mode: grid, hits, sections, equal parts, grains, by hand; snapping")))
    toggleCard(e, CardChop, ImVec2(x + g.modesW * 0.5f, p.y + kCtl), true);
  noteBtn(e, "chopmore");
}

float chipWidth(App& a, const char* text) { return std::round(a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, text).x + 30); }

// The take-out row, right-aligned at rx: LOOP and MIDI drag handles, Make loops, (Relink), Send to
// project. `room` is what the row may take; short labels when the full ones do not fit. Returns its left end.
float exportRow(App& a, const PluginTarget& t, Ed& e, float rx, float y, float room) {
  const auto& C = dusk::colors();
  LinkState ls = LinkNone;
  linkedPatternOf(a, t, &ls);
  const float loopW = chipWidth(a, "LOOP"), midiW = chipWidth(a, "MIDI"), relinkW = ls == LinkEdited ? 72.0f + kInner : 0.0f;
  float sendW = 156, makeW = 104;
  if (loopW + kInner + midiW + kGroup + makeW + kInner + relinkW + sendW > room) sendW = 92, makeW = 96;
  const bool shortSend = sendW < 150;
  rx -= sendW;
  const char* sl = ls == LinkFollowing ? (shortSend ? i18n::N_("Linked") : i18n::N_("Sent \xC2\xB7 linked")) : (shortSend ? i18n::N_("Send") : i18n::N_("Send to project"));
  if (pbtn("##ssend", ImVec2(rx, y), ImVec2(sendW, kCtl), sl, false,
           ls == LinkFollowing ? i18n::N_("The sent pattern follows the sequence until its notes are edited. Click to send another one")
                               : i18n::N_("Add a pattern with these steps as notes on this channel and place it in the playlist; it follows later edits of the sequence"),
           static_cast<int>(ui::Icon::Pattern)))
    sendToProject(a, t, e);
  noteBtn(e, "send");
  if (ls == LinkEdited) {
    rx -= kInner + 72;
    if (pbtn("##srelink", ImVec2(rx, y), ImVec2(72, kCtl), i18n::N_("Relink"), false,
             i18n::N_("The sent pattern was edited in the piano roll, so it stopped following. Relink: it follows the sequence again (your edits go)")))
      relink(a, t);
    noteBtn(e, "relink");
  }
  rx -= kInner + makeW;
  if (pbtn("##smake", ImVec2(rx, y), ImVec2(makeW, kCtl), i18n::N_("Make loops"), false,
           i18n::N_("Render the pattern, the best phrases and the sections as loops at the project tempo into the \"Seltmann loops\" folder")))
    makeLoops(a, t, e);
  if (ImGui::IsItemHovered()) a.setHint(std::string(i18n::tr("Loops go to")) + " " + loopsDir(a));  // K-445: the whole path
  noteBtn(e, "make");
  if (e.loopJob && !e.loopJob->finished) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float pr = static_cast<float>(e.loopJob->done) / std::max(1, e.loopJob->total.load());
    dl->AddRectFilled(ImVec2(rx + 6, y + kCtl - 4), ImVec2(rx + makeW - 6, y + kCtl - 2), C.fieldBg, 1);
    dl->AddRectFilled(ImVec2(rx + 6, y + kCtl - 4), ImVec2(rx + 6 + (makeW - 12) * pr, y + kCtl - 2), C.hot, 1);
  }
  rx -= kGroup + midiW;
  dragChip(a, t, e, "##smidi", ImVec2(rx, y), kCtl, "MIDI", "midi", e.m.pattern.name + " notes", i18n::N_("Drag the pattern's notes into the piano roll or the playlist"));
  rx -= kInner + loopW;
  dragChip(a, t, e, "##sploop", ImVec2(rx, y), kCtl, "LOOP", "pattern", e.m.pattern.name,
           i18n::N_("Drag the pattern out as an audio loop at the project tempo (playlist, channel rack, browser)"));
  return rx;
}

// ---- Layouts: the library list -------------------------------------------------------------------
// Save the chop and the sequence as a layout (its name in a small pop-up).
float saveWidth(App& a) { return std::round(a.fontRegular->CalcTextSizeA(kFBody, 1e9f, 0, i18n::tr("Save...")).x + 24); }
void saveButton(App& a, const PluginTarget& t, Ed& e, ImVec2 p, float w, float popX) {
  if (pbtn("##spsave", p, ImVec2(w, kCtl), i18n::N_("Save..."), false, i18n::N_("Save the chop settings and the sequence as your own layout (under Mine)")))
    ImGui::OpenPopup("##spsavepop");
  noteBtn(e, "save");
  ImGui::SetNextWindowPos(ImVec2(popX, p.y + kCtl + 2));
  if (ImGui::BeginPopup("##spsavepop")) {
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(220);
    const bool enter = ImGui::InputTextWithHint("##spname", i18n::tr("Name for this layout"), e.presetName, sizeof e.presetName, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if ((ImGui::Button(i18n::tr("Save")) || enter) && e.presetName[0] && saveLayoutAs(a, t, e, e.presetName)) {
      e.presetName[0] = 0;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

void searchField(Ed& e, ImVec2 p, float sw) {
  const auto& C = dusk::colors();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 s0 = p, s1(p.x + sw, p.y + kCtl);
  dl->AddRectFilled(s0, s1, C.fieldBg, 4);
  dl->AddRect(s0, s1, C.fieldBorder, 4);
  ui::drawIcon(dl, ui::Icon::Search, ImVec2(s0.x + 14, (s0.y + s1.y) * 0.5f), 12, C.textFaint);
  ImGui::SetCursorScreenPos(ImVec2(s0.x + 26, s0.y));
  ImGui::SetNextItemWidth(sw - 30);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, std::max(0.0f, (kCtl - ImGui::GetFontSize()) * 0.5f)));
  ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
  ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, 0);
  ImGui::PushStyleColor(ImGuiCol_FrameBgActive, 0);
  if (ImGui::InputTextWithHint("##slsearch", i18n::tr("Search layouts"), e.search, sizeof e.search)) e.cardPage = 0;
  ImGui::PopStyleColor(3);
  ImGui::PopStyleVar(2);
}

void starAt(App& a, Ed& e, const Preset& p, ImVec2 c, bool rowHovered) {
  const auto& C = dusk::colors();
  ImGui::SetCursorScreenPos(ImVec2(c.x - 10, c.y - 10));
  const bool clicked = ImGui::InvisibleButton("##star", ImVec2(20, 20));
  const bool sh = ImGui::IsItemHovered();
  const bool on = prefs(a, e).starred(p.name);
  if (sh) ui::Tooltip(on ? i18n::tr("Take the star away") : i18n::tr("Star this layout (it shows under Starred)"));
  ui::drawIcon(ImGui::GetWindowDrawList(), on ? ui::Icon::StarFilled : ui::Icon::Star, c, 14,
               on ? C.hot : sh ? C.text : rowHovered ? C.textDim : theme::withAlpha(C.textFaint, 0.55f));
  if (clicked) {
    prefs(a, e).toggleStar(p.name);
    savePrefs(a, e);
  }
}

// The library: search and Save... on one line, groups that fold (an empty group shows no header),
// a row per layout (its name over the regions it plays, a star, hold to hear). dense: Standard's
// shorter rows, so two layouts show in the hosted pane.
void libraryList(App& a, const PluginTarget& t, Ed& e, ImVec2 p0, ImVec2 p1, bool dense) {
  const auto& C = dusk::colors();
  e.cards.clear();
  layoutsMenu(a, p0, p1);
  const float w = p1.x - p0.x;
  const float sw = saveWidth(a);
  searchField(e, p0, w - sw - kInner);
  saveButton(a, t, e, ImVec2(p1.x - sw, p0.y), sw, p0.x);
  const float ly0 = p0.y + kCtl + kInner, ly1 = p1.y;
  if (ly1 - ly0 < 24) return;
  const dusk::Canvas cv = canvas();
  dusk::well(cv, p0.x, ly0, w, ly1 - ly0);
  ImGui::SetCursorScreenPos(ImVec2(p0.x + 1, ly0 + 2));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 6);
  ImGui::BeginChild("##slib", ImVec2(w - 2, ly1 - ly0 - 4), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  ImGui::PopStyleVar(3);
  ImDrawList* cl = ImGui::GetWindowDrawList();
  const ImVec2 o = ImGui::GetCursorScreenPos();
  const float cw = ImGui::GetContentRegionAvail().x;
  const ImVec2 clip0 = ImGui::GetWindowPos(), clip1(clip0.x + ImGui::GetWindowWidth(), clip0.y + ImGui::GetWindowHeight());
  float y = o.y;
  std::string q = e.search;
  for (char& c : q) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  const int nSl = static_cast<int>(e.m.slices.size());
  const float rowH = dense ? 38 : 42, headH = 24, nameY = dense ? 3 : 5, chipY = dense ? 21 : 23, chipH = dense ? 13 : 15;
  auto row = [&](const Preset& p, int id, bool isCustom) {
    const ImVec2 r0(o.x + 4, y + 1), r1(o.x + cw - 4, y + rowH - 1);
    ImGui::PushID(id);
    ImGui::SetCursorScreenPos(r0);
    ImGui::SetNextItemAllowOverlap();
    const bool clicked = ImGui::InvisibleButton("##lrow", ImVec2(r1.x - r0.x, r1.y - r0.y));
    const bool hv = ImGui::IsItemHovered();
    if (isCustom) {
      if (clicked) restoreCustom(a, t, e);
      if (hv) ui::Tooltip(i18n::tr("Your own sequence from before the last layout. Click to have it back."));
    } else {
      layoutGesture(a, t, e, p, clicked);
    }
    const bool cur = !isCustom && p.name == e.m.preset;
    const bool previewing = !isCustom && p.name == e.previewName;
    if (cur || hv || previewing) cl->AddRectFilled(r0, r1, cur ? C.onTop : theme::withAlpha(C.raisedTop, 0.9f), 4);
    if (cur || previewing) cl->AddRectFilled(ImVec2(r0.x, r0.y + 4), ImVec2(r0.x + 3, r1.y - 4), C.hot, 1);
    theme::textEllipsis(cl, cur ? a.fontBold : a.fontRegular, kFBody, ImVec2(r0.x + 10, r0.y + nameY), r1.x - r0.x - 60, cur ? C.textHi : C.text, p.name.c_str());
    const std::vector<int> chips = isCustom ? stepRegions(e.custom, 8) : layoutChips(e, p);
    regionChips(cl, a, ImVec2(r0.x + 10, r0.y + chipY), r1.x - r0.x - 20, chipH, chips, isCustom ? static_cast<int>(e.custom.slices.size()) : nSl);
    if (!isCustom) {
      const float iy = r0.y + nameY + 8;  // the star and play sit on the name's line
      starAt(a, e, p, ImVec2(r1.x - 38, iy), hv);
      // play: hold to hear it (keeps nothing)
      ImGui::SetCursorScreenPos(ImVec2(r1.x - 24, iy - 10));
      ImGui::InvisibleButton("##lplay", ImVec2(20, 20));
      const bool ph = ImGui::IsItemHovered();
      layoutGesture(a, t, e, p, false, true);
      ui::drawIcon(cl, previewing ? ui::Icon::SpeakerWaves : ui::Icon::Play, ImVec2(r1.x - 14, iy), 12,
                   previewing ? C.hot : ph ? C.text : hv ? C.textDim : C.textFaint);
      const float cy = (r0.y + r1.y) * 0.5f;
      if (cy > clip0.y && cy < clip1.y) e.cards.push_back({p.name, ImVec2(r0.x + 40, cy)});
    }
    ImGui::PopID();
    y += rowH;
  };
  int id = 0;
  if (!q.empty()) {
    const auto list = layoutGroup(a, e, 0, q);
    for (const Preset* p : list) row(*p, id++, false);
    if (list.empty()) {
      cl->AddText(a.fontRegular, kFFact, ImVec2(o.x + 10, y + 8), C.textDim, i18n::tr("No layout matches"));
      y += rowH;
    }
  } else {
    // nothing starred yet: one quiet line says what a star does (only while there is room for it
    // over three layouts)
    const float hintH = 22;
    if (prefs(a, e).stars.empty() && ly1 - ly0 - 4 >= hintH + headH + 3 * rowH) {
      ui::drawIcon(cl, ui::Icon::Star, ImVec2(o.x + 14, y + hintH * 0.5f), 11, C.textFaint);
      cl->AddText(a.fontRegular, kFFact, ImVec2(o.x + 26, std::round(y + (hintH - kFFact) * 0.5f)), C.textFaint,
                  i18n::tr("Star a layout to keep it here"));
      y += hintH;
    }
    for (int g = 0; g < layoutGroupCount(); ++g) {
      const std::vector<const Preset*> list = layoutGroup(a, e, g, q);
      const bool withCustom = g == 1 && e.hasCustom;
      const int count = static_cast<int>(list.size()) + (withCustom ? 1 : 0);
      if (count == 0) continue;  // an empty group takes no room (Starred, Recent, Mine fill as they are used)
      ImGui::PushID(1000 + g);
      ImGui::SetCursorScreenPos(ImVec2(o.x, y));
      if (ImGui::InvisibleButton("##lgroup", ImVec2(cw, headH))) e.libOpen[g] = !e.libOpen[g];
      const bool hv = ImGui::IsItemHovered();
      if (hv) ui::Tooltip(i18n::tr(layoutGroupHint(g)));
      ImGui::PopID();
      ui::drawIcon(cl, e.libOpen[g] ? ui::Icon::ChevronDown : ui::Icon::Right, ImVec2(o.x + 14, y + headH * 0.5f), 10, hv ? C.text : C.textDim);
      capText(cl, a, ImVec2(o.x + 26, std::round(y + (headH - kFCap) * 0.5f)), hv ? C.text : C.textDim, layoutGroupName(g));
      char cb[16];
      std::snprintf(cb, sizeof cb, "%d", count);
      textR(cl, capFont(a), kFCap, ImVec2(o.x + cw - 12, std::round(y + (headH - kFCap) * 0.5f)), C.textFaint, cb);
      y += headH;
      if (!e.libOpen[g]) continue;
      if (withCustom) row(customLayout(), id++, true);
      for (const Preset* p : list) row(*p, id++, false);
    }
  }
  ImGui::SetCursorScreenPos(ImVec2(o.x, y));
  ImGui::Dummy(ImVec2(1, 4));
  ImGui::EndChild();
}

// ---- songs: the found sections as buttons of the family (one width, one height, the colour of the
// section under the label); a click chops that section (the box in the whole-song strip takes its bars).
void sectionButtons(App& a, const PluginTarget& t, Ed& e, ImVec2 p0, float W) {
  const dusk::Canvas cv = canvas();
  const Model& m = e.m;
  const float capW = std::round(capFont(a)->CalcTextSizeA(kFCap, 1e9f, 0, upper(i18n::tr("Sections")).c_str()).x);
  capText(cv.dl, a, ImVec2(p0.x, std::round(p0.y + (kCtl - kFCap) * 0.5f)), cv.c.textFaint, i18n::N_("Sections"));
  const int n = static_cast<int>(std::min<size_t>(m.grid.sections.size(), 32));
  // one cell width for all (the widest label, at least a chop cell)
  float cw = 52;
  for (int i = 0; i < n; ++i) {
    char lb[24];
    std::snprintf(lb, sizeof lb, "%s%d", slotName(m.grid.sections[static_cast<size_t>(i)].label), i + 1);
    cw = std::max(cw, std::round(a.fontBold->CalcTextSizeA(kFBody, 1e9f, 0, lb).x + 24));
  }
  const float x0 = p0.x + capW + kGroup * 0.5f, x1 = p0.x + W;
  const int fit = std::max(0, std::min(n, static_cast<int>((x1 - x0 + kInner) / (cw + kInner))));
  SamplePtr smp = sampleOf(e);
  const double N = static_cast<double>(m.srcFrames);
  float x = x0;
  for (int i = 0; i < fit; ++i) {
    const auto& s = m.grid.sections[static_cast<size_t>(i)];
    char lb[24], id[24];
    std::snprintf(lb, sizeof lb, "%s%d", slotName(s.label), i + 1);
    std::snprintf(id, sizeof id, "##ssec%d", i);
    const int64_t f0 = static_cast<int64_t>(std::llround(std::max(0.0, frameAt(m.grid, s.firstBeat))));
    const int64_t f1 = static_cast<int64_t>(std::llround(std::min(N, frameAt(m.grid, s.endBeat))));
    const bool on = m.regionStart == f0 && m.regionEnd == f1;
    const ImVec2 q0(x, p0.y);
    if (pbtn(id, q0, ImVec2(cw, kCtl), lb, on, i18n::N_("Chop this section (the box in the whole-song strip takes its bars)")) && !on) {
      Model nm = e.m;
      nm.regionStart = f0;
      nm.regionEnd = f1;
      if (nm.chop.mode == ChopManual) nm.chop.mode = ChopGrid;
      rechopKeepPattern(nm, smp.get());
      commit(a, t, e, nm, i18n::N_("Select a section"));
      e.selSlice = 0;
    }
    cv.dl->AddRectFilled(ImVec2(x + 8, p0.y + kCtl - 5), ImVec2(x + cw - 8, p0.y + kCtl - 3), slotColor(s.label, 0.9f), 1);
    char tn[16];
    std::snprintf(tn, sizeof tn, "sec%d", i + 1);
    e.btns.push_back({tn, ImVec2(std::round(x + cw * 0.5f), std::round(p0.y + kCtl * 0.5f))});
    x += cw + kInner;
  }
  const char* hint = i18n::tr("Double-click a section in the strip to chop it; the box keeps whole bars");
  const float hw = a.fontRegular->CalcTextSizeA(kFFact, 1e9f, 0, hint).x;
  if (x - kInner + kGroup + hw <= x1)
    cv.dl->AddText(a.fontRegular, kFFact, ImVec2(std::round(x1 - hw), std::round(p0.y + (kCtl - kFFact) * 0.5f)), cv.c.textFaint, hint);
}

// ---- the ribbon: (songs: the whole-song strip,) the waveform, the sequence (songs: sections) -------
void ribbon(App& a, const PluginTarget& t, Ed& e, const LiveView& lv, ImVec2 p0, float x1, const ColumnForm& f, std::string& rows) {
  float y = p0.y;
  if (f.strip) {
    drawStrip(a, t, e, ImVec2(p0.x, y), ImVec2(x1, y + kStripH), lv);
    traceRow(rows, "strip", p0.x, y, x1, y + kStripH);
    y += kStripH + kInner;
  }
  drawWave(a, t, e, ImVec2(p0.x, y), ImVec2(x1, y + f.waveH), lv);
  traceRow(rows, "wave", p0.x, y, x1, y + f.waveH);
  y += f.waveH;
  drawSequence(a, t, e, ImVec2(p0.x, y), ImVec2(x1, y + f.seqH), lv);
  traceRow(rows, "sequence", p0.x, y, x1, y + f.seqH);
  y += f.seqH;
  if (f.sections) {
    y += kInner;
    sectionButtons(a, t, e, ImVec2(p0.x, y), x1 - p0.x);
    traceRow(rows, "sections", p0.x, y, x1, y + kSectionsH);
  }
}

// ---- the pattern octave: the pattern key (play / stop) and +1 .. +11, 6 x 2 ----------------------
void patternKeys(App& a, const PluginTarget& t, Ed& e, ImVec2 p0, ImVec2 p1) {
  constexpr int cols = 6, rows = 2;
  const auto& C = dusk::colors();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const int base = baseNote(a, t);
  const float kw = (p1.x - p0.x - kInner * (cols - 1)) / cols, kh = (p1.y - p0.y - kInner * (rows - 1)) / rows;
  for (int k = 0; k < 12; ++k) {
    const int cx = k % cols, cy = k / cols;
    const ImVec2 q0(std::round(p0.x + cx * (kw + kInner)), std::round(p0.y + cy * (kh + kInner)));
    const ImVec2 q1(std::round(p0.x + cx * (kw + kInner) + kw), std::round(p0.y + cy * (kh + kInner) + kh));
    const int key = base - 12 + k;
    ImGui::PushID(0x5E0300 + k);
    ImGui::SetCursorScreenPos(q0);
    ImGui::InvisibleButton("##pk", ImVec2(q1.x - q0.x, q1.y - q0.y));
    const bool hv = ImGui::IsItemHovered(), ac = ImGui::IsItemActive();
    if (ImGui::IsItemActivated() && t.isChannel() && key >= 0) {
      if (k == 0) togglePattern(a, t, e);
      else a.engine.ownNoteOn(t.owner, key, clickVelocity(q0.y, q1.y, ImGui::GetIO().MousePos.y));
    }
    if (ImGui::IsItemDeactivated() && k > 0 && t.isChannel() && key >= 0) a.engine.noteOff(t.owner, key);
    if (hv) {
      char b[160];
      if (k == 0) std::snprintf(b, sizeof b, "%s (%s)\n%s", i18n::tr("The pattern"), noteName(key).c_str(), i18n::tr("Click to play or stop the sequence"));
      else std::snprintf(b, sizeof b, "%s +%d (%s)\n%s", i18n::tr("The pattern"), k, noteName(key).c_str(), i18n::tr("Hold to play the sequence this many semitones up"));
      ui::Tooltip(b);
    }
    const bool on = k == 0 ? e.pattern.on : ac;
    if (on) {
      dusk::vgradRect(dl, q0, q1, C.onTop, C.onBot, 4);
      dl->AddRect(q0, q1, C.onBorder, 4);
    } else {
      dusk::vgradRect(dl, q0, q1, hv ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, 4);
      dl->AddRect(q0, q1, hv ? C.onBorder : C.raisedBorder, 4);
    }
    const ImU32 ink = on ? C.hot : C.text;
    if (k == 0) {
      ui::drawIcon(dl, e.pattern.on ? ui::Icon::Stop : ui::Icon::Play, ImVec2((q0.x + q1.x) * 0.5f, (q0.y + q1.y) * 0.5f), 12, ink);
      e.btns.push_back({"patternkey", ImVec2(std::round((q0.x + q1.x) * 0.5f), std::round((q0.y + q1.y) * 0.5f))});
    } else {
      char b[8];
      std::snprintf(b, sizeof b, "+%d", k);
      theme::centreText(dl, a.fontMono, 13.0f, q0, q1, ink, b);
    }
    ImGui::PopID();
  }
}

// ---- the pads: a pad per region, 16 to a page --------------------------------------------------------
void pads(App& a, const PluginTarget& t, Ed& e, const LiveView& lv, ImVec2 p0, ImVec2 p1) {
  constexpr int per = 16;
  const auto& C = dusk::colors();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const int n = static_cast<int>(e.m.slices.size());
  const int base = baseNote(a, t);
  const bool slotsMap = static_cast<int>(std::lround(paramOf(a, t, SmKeyMap))) == KeySlots;
  const int pages = std::max(1, (n + per - 1) / per);
  e.keyPage = std::clamp(e.keyPage, 0, pages - 1);
  const float pw = (p1.x - p0.x - kInner * (per - 1)) / per, ph = p1.y - p0.y;
  e.padChips.clear();
  for (int i = 0; i < per; ++i) {
    const int k = e.keyPage * per + i;
    const ImVec2 q0(std::round(p0.x + i * (pw + kInner)), p0.y), q1(std::round(p0.x + i * (pw + kInner) + pw), p0.y + ph);
    if (k >= n) {
      dl->AddRect(q0, q1, theme::withAlpha(C.cardBorder, 0.6f), 5);
      continue;
    }
    const auto& s = e.m.slices[static_cast<size_t>(k)];
    const bool sel = k == e.selSlice, playing = k == lv.slice;
    const std::string L = regionName(k);
    ImGui::PushID(k);
    ImGui::SetCursorScreenPos(q0);
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##key", ImVec2(q1.x - q0.x, q1.y - q0.y));
    const bool hv = ImGui::IsItemHovered();
    wheelPitch(a, t, e, k);
    if (ImGui::IsItemActivated()) {
      e.selSlice = k;
      auditionStart(a, t, e, k, clickVelocity(q0.y, q1.y, ImGui::GetIO().MousePos.y));
    }
    if (ImGui::IsItemDeactivated()) auditionStop(a, t, e);
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
      auditionStop(a, t, e);
      ImGui::SetDragDropPayload("GL_SELT_SLICE", &k, sizeof k);
      char b[48];
      std::snprintf(b, sizeof b, "%s %s", i18n::tr("Region"), L.c_str());
      ui::DragPreview(ui::Icon::Wave, b, regionColor(k));
      ImGui::EndDragDropSource();
    }
    if (hv && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      e.selSlice = k;
      openRegionMenu(e, k, -1);
    }
    const int slot = sliceSlot(e.m, k);
    const int key = slotsMap ? (slot >= 0 ? base + slot : -1) : base + k;
    if (hv && !ImGui::IsItemActive()) {
      char b[240];
      std::snprintf(b, sizeof b, "%s %s  \xC2\xB7  %s %s  \xC2\xB7  %.3f s\n%s", i18n::tr("Region"), L.c_str(), i18n::tr("key"),
                    key >= 0 && key <= 127 ? noteName(key).c_str() : "-", static_cast<double>(s.end - s.start) / std::max(1.0, e.m.srcRate),
                    i18n::tr("Click to play (lower is louder). Wheel: pitch. Right-click: more. Drag onto a step to play it there."));
      ui::Tooltip(b);
    }
    // calm at rest: a dark face with the region's colour as a side bar; lit while it plays
    const ImU32 face = playing ? regionColor(k) : regionFace(k, hv ? 0.30f : sel ? 0.24f : 0.14f);
    dusk::vgradRect(dl, q0, q1, face, theme::mix(face, theme::pal().ink, C.dark ? 0.10f : 0.04f), 5);
    dl->AddRect(q0, q1, sel ? C.cardSelBorder : C.cardBorder, 5, 0, sel ? 1.5f : 1.0f);
    if (!playing) dl->AddRectFilled(ImVec2(q0.x + 1, q0.y + 1), ImVec2(q0.x + 4, q1.y - 1), regionColor(k, 0.95f), 4, ImDrawFlags_RoundCornersLeft);
    const ImU32 ink = playing ? theme::contrastText(regionColor(k)) : C.textHi;
    dl->AddText(a.fontBold, 17.0f, ImVec2(q0.x + 9, q0.y + 5), ink, L.c_str());
    if (key >= 0 && key <= 127) dl->AddText(a.fontMono, 11.5f, ImVec2(q0.x + 9, q1.y - 17), playing ? ink : C.textDim, noteName(key).c_str());
    // the pitch readout of a pitched pad (and the pad under the pointer): drag it up or down
    const bool over = ImGui::IsMouseHoveringRect(q0, q1) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
    const float chipH = 14, chipY = std::round(q0.y + (ph - chipH) * 0.5f) + 2;
    if (std::fabs(s.pitch) >= 0.005f || over || e.pitchDrag == k) pitchChip(a, t, e, "##kpitch", ImVec2(q0.x + 6, chipY), chipH, q1.x - q0.x - 9, k, false);
    if (e.padChips.size() < 16) e.padChips.push_back(ImVec2(q0.x + 13, chipY + chipH * 0.5f));
    ImGui::PopID();
  }
}

// Page arrows for the pads, right-aligned at rx on the card's title line.
void padPager(App& a, Ed& e, int pages, float rx, float y) {
  if (pages <= 1) return;
  const auto& C = dusk::colors();
  constexpr float h = 22, w = 26;
  rx -= w;
  if (pbtn("##knext", ImVec2(rx, y), ImVec2(w, h), "", false, i18n::N_("The next sixteen regions"), static_cast<int>(ui::Icon::Right)))
    e.keyPage = std::min(pages - 1, e.keyPage + 1);
  rx -= kInner + w;
  if (pbtn("##kprev", ImVec2(rx, y), ImVec2(w, h), "", false, i18n::N_("The regions before"), static_cast<int>(ui::Icon::ChevronLeft)))
    e.keyPage = std::max(0, e.keyPage - 1);
  char b[32];
  std::snprintf(b, sizeof b, "%d / %d", e.keyPage + 1, pages);
  textR(ImGui::GetWindowDrawList(), a.fontMono, 11.5f, ImVec2(rx - 10, std::round(y + (h - 11.5f) * 0.5f)), C.textDim, b);
}

}  // namespace

// ==================================================================================================
float columnFixedHeight(const ColumnForm& f) {
  float h = kHeaderH + kGap + kTitleH + f.seqH + kPad + kGap + kTransportH + kInner + kHintH;
  if (f.strip) h += kStripH + kInner;
  if (f.sections) h += kInner + kSectionsH;
  if (f.pads) h += kInner + kKeysH;
  return h;
}

ColumnResult drawColumnForm(App& a, const PluginTarget& t, Ed& e, const LiveView& lv, ImVec2 o, float W, const ColumnForm& f, std::string& rows) {
  const dusk::Canvas cv = canvas();
  ImDrawList* dl = cv.dl;
  const Geo g = geoFor(W);
  ColumnResult res;
  float y = o.y;
  // ---- Source | Tempo, Follow, Panels
  cardAt(cv, ImVec2(o.x, y), ImVec2(o.x + g.colL, y + kHeaderH));
  cardAt(cv, ImVec2(o.x + g.colR0, y), ImVec2(o.x + W, y + kHeaderH));
  const float lineY = y + kPad, ctlY = y + kPad + kCapH;
  nameLine(a, e, o.x + kPad, lineY + 8, g.colL - 2 * kPad);
  sourceButtons(a, t, e, ImVec2(o.x + kPad, ctlY), std::floor((g.colL - 2 * kPad - 2 * kInner) / 3));
  {
    float x = o.x + g.colR0 + kPad;
    const float right = o.x + W - kPad;
    const float panW = 3 * g.panelW + 2 * kInner + kInner + kCtl;
    bool tap = true;
    float folW = right - x - tempoWidth(g, true) - panW - 2 * kGroup;
    if (folW < 3 * 64) tap = false, folW = right - x - tempoWidth(g, false) - panW - 2 * kGroup;
    crowded(e, "header", folW - 3 * 56);
    folW = std::max(folW, 3 * 56.0f);
    capText(dl, a, ImVec2(x, lineY + 2), cv.c.textFaint, i18n::N_("Tempo"));
    tempoGroup(a, t, e, g, ImVec2(x, ctlY), tap);
    x += tempoWidth(g, tap) + kGroup;
    capText(dl, a, ImVec2(x, lineY + 2), cv.c.textFaint, i18n::N_("Follow the project"));
    followSeg(a, t, e, ImVec2(x, ctlY), folW);
    x += folW + kGroup;
    capText(dl, a, ImVec2(x, lineY + 2), cv.c.textFaint, i18n::N_("Panels"));
    panelButtons(e, ImVec2(x, ctlY), g.panelW);
    moreMenu(a, t, e, ImVec2(right - kCtl, ctlY));
  }
  traceRow(rows, "header", o.x, y, o.x + W, y + kHeaderH);
  y += kHeaderH + kGap;
  // the recorder over the rest (Back returns)
  if (recorderOpenFor(t)) {
    const float rh = std::max(150.0f, columnFixedHeight(f) + f.waveH - (y - o.y));
    drawRecorder(a, t, e, ImVec2(o.x, y), ImVec2(o.x + W, y + rh));
    res.bottom = y + rh;
    res.recorder = true;
    return res;
  }
  // ---- Layouts | Chop
  float ribbonH = f.waveH + f.seqH;
  if (f.strip) ribbonH += kStripH + kInner;
  if (f.sections) ribbonH += kInner + kSectionsH;
  const float rH = kTitleH + ribbonH + kPad;
  cardAt(cv, ImVec2(o.x, y), ImVec2(o.x + g.colL, y + rH));
  cardAt(cv, ImVec2(o.x + g.colR0, y), ImVec2(o.x + W, y + rH));
  {
    const char* hint = i18n::tr("hold to hear");
    const float tw = a.fontRegular->CalcTextSizeA(kFFact, 1e9f, 0, hint).x;
    cardTitleAt(dl, a, ImVec2(o.x + kPad, y + 8), g.colL - 2 * kPad - tw - 10, i18n::N_("Layouts"));
    dl->AddText(a.fontRegular, kFFact, ImVec2(std::round(o.x + g.colL - kPad - tw), y + 9), cv.c.textFaint, hint);
  }
  libraryList(a, t, e, ImVec2(o.x + kPad, y + kTitleH), ImVec2(o.x + g.colL - kPad, y + rH - kPad), !f.pads);
  traceRow(rows, "library", o.x, y, o.x + g.colL, y + rH);
  const bool song = e.m.grid.kind == KindSong || barCount(e.m) > 16;
  cardTitleAt(dl, a, ImVec2(o.x + g.colR0 + kPad, y + 8), W - g.colR0 - 2 * kPad, i18n::N_("Chop"), factsOf(e.m, song).c_str());
  ribbon(a, t, e, lv, ImVec2(o.x + g.colR0 + kPad, y + kTitleH), o.x + W - kPad, f, rows);
  y += rH + kGap;
  // ---- Transport: Play and the tool in the column; the chop sizes from the column edge; take-out on the right
  cardAt(cv, ImVec2(o.x, y), ImVec2(o.x + W, y + kTransportH));
  {
    const float cy = y + kPad;
    playButton(a, t, e, ImVec2(o.x + kPad, cy), g.playW);
    const float toolX = o.x + kPad + g.playW + kInner + 8;
    toolSeg(e, ImVec2(toolX, cy), o.x + g.colL - kPad - toolX);
    dl->AddLine(ImVec2(o.x + g.colL + kGap * 0.5f, y + 8), ImVec2(o.x + g.colL + kGap * 0.5f, y + kTransportH - 8), cv.c.gridLine, 1);
    const float x = o.x + g.colR0 + kPad;
    chopSeg(a, t, e, g, ImVec2(x, cy));
    const float left = exportRow(a, t, e, o.x + W - kPad, cy, o.x + W - kPad - (x + chopWidth(g) + kGroup));
    crowded(e, "actions", left - (x + chopWidth(g) + kGroup));
  }
  traceRow(rows, "actions", o.x, y, o.x + W, y + kTransportH);
  y += kTransportH + kInner;
  drawHint(a, e, ImVec2(o.x + kPad, y), W - 2 * kPad, kHintH);
  traceRow(rows, "hint", o.x, y, o.x + W, y + kHintH);
  y += kHintH;
  // ---- Pattern | Pads (Full)
  if (f.pads) {
    y += kInner;
    cardAt(cv, ImVec2(o.x, y), ImVec2(o.x + g.colL, y + kKeysH));
    cardAt(cv, ImVec2(o.x + g.colR0, y), ImVec2(o.x + W, y + kKeysH));
    const std::string octave = noteName(baseNote(a, t) - 12);
    cardTitleAt(dl, a, ImVec2(o.x + kPad, y + 8), g.colL - 2 * kPad, i18n::N_("Pattern"), octave.c_str());
    patternKeys(a, t, e, ImVec2(o.x + kPad, y + kTitleH), ImVec2(o.x + g.colL - kPad, y + kTitleH + kPadsH));
    const int n = static_cast<int>(e.m.slices.size());
    const int pages = std::max(1, (n + 15) / 16);
    char ps[64];
    std::snprintf(ps, sizeof ps, "%s %s-%s", i18n::tr("regions"), regionName(e.keyPage * 16).c_str(), regionName(std::max(0, std::min(n, e.keyPage * 16 + 16) - 1)).c_str());
    cardTitleAt(dl, a, ImVec2(o.x + g.colR0 + kPad, y + 8), W - g.colR0 - 2 * kPad - (pages > 1 ? 130.0f : 0.0f), i18n::N_("Pads"), ps);
    padPager(a, e, pages, o.x + W - kPad, y + 4);
    pads(a, t, e, lv, ImVec2(o.x + g.colR0 + kPad, y + kTitleH), ImVec2(o.x + W - kPad, y + kTitleH + kPadsH));
    traceRow(rows, "keys", o.x, y, o.x + W, y + kKeysH);
    y += kKeysH;
  }
  res.bottom = y;
  return res;
}

}  // namespace gl::packs::seltmann::sui
