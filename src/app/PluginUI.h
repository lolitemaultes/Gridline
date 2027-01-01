// Gridline — plugin windows: shared header (presets, A/B, bypass, mix), custom
// editors per plugin type, and building blocks (sections, knob rows, ADSR,
// response graphs, spectrum).
#pragma once
#include <array>
#include <functional>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/Params.h"
#include "../core/PluginBrand.h"
#include "../engine/Scope.h"

namespace gl {

class App;

namespace audit {
void bindTouch(const ParamId& pid);  // LayoutAudit.cpp
void stateRead(int k);               // an editor read parameter k from the state (graphs, grids)
}

class Document;
// Where a plugin lives: a channel's instrument (slot < 0) or a mixer slot.
struct PluginTarget {
  ObjectId owner = kNoId;
  int slot = -1;
  uint32_t node = 0;  // K-7: a module inside this slot's Junction (0: the slot's own plugin)
  int noteFx = -1;    // round 22: a note processor of the channel `owner` (index in its chain; -1: none)
  bool isChannel() const { return slot < 0; }
  ParamId pid(int k) const {
    const ParamId p = noteFx >= 0 ? noteFxParam(owner, noteFx, k) : isChannel() ? channelPluginParam(owner, k) : slotParam(owner, slot, k);
    audit::bindTouch(p);  // J-92 binding audit (one branch when off)
    return p;
  }
  const PluginState* state(const Song& s) const;
  // The same in the open song. For what asks in every frame: a Junction's data is looked at once per change of the song.
  const PluginState* state(const Document& d) const;
  const PluginInfo* info(const Song& s) const;
  const PluginInfo* info(const Document& d) const;
  uint64_t key() const {
    return (static_cast<uint64_t>(owner) << 8) ^ static_cast<uint64_t>(slot + 1) ^ (static_cast<uint64_t>(node) << 44) ^
           (noteFx >= 0 ? 0x4E4F544546580000ull ^ static_cast<uint64_t>(noteFx + 1) : 0);
  }
  const ScopeTap* tap(App& a) const;       // live output for displays
  const ScopeTap* inputTap(App& a) const;  // live input (effects only; nullptr otherwise)
};

// How often a Junction's whole data was compared and read for the devices in it (dev "plugwin reads", tests).
struct JunctionReads { uint64_t compared = 0, parsed = 0; };
JunctionReads& junctionReads();

// Replaces the whole plugin state as one undo step (mergeKey folds drags).
// A stand-in (core/PluginStandIn.h) keeps the plugin it replaces while its
// type stays the same: presets and edits of the stand-in keep the original.
void setPluginState(App& a, const PluginTarget& t, const PluginState& st, const std::string& label, uint64_t mergeKey = 0);
// Stand-ins: keeps the built-in plugin for good (drops the replaced plugin and its state).
void keepStandIn(App& a, const PluginTarget& t);
// Stand-ins: a slim note above the editor ("Serum 2 is not installed: opens
// as Plasma"), what is approximated on hover, and "Replace with ...".
void drawStandInNote(App& a, const PluginTarget& t, float width);

// The plugin header (design B2, one row for every plugin window), left to right:
//   menu | wordmark | previous, preset, next, save | A, B, copy  ...  the plugin's switches | window items
// Groups sit 17 px apart (8, a 1 px separator 16 px tall, 8); every control is 22 px on one centre line.
// Window items: an instrument window's page switch (Plugin / Misc, as `pages`), an effect's On and mix,
// the Audio clip window's Main / Advanced (`windowItems`). Page tabs, and switches that no longer fit, go
// in one 36 px strip under the row (tabs left, switches right). Narrow windows fold one step at a time:
// the preset box narrows to 96 px, the switches move to the strip, A, B and copy go into the menu, the
// wordmark shows its icon only. The menu, the preset group and the window items never fold.
struct PluginHeaderOptions {
  bool rule = true;                             // the line under the header (and strip)
  const char* menuHint = nullptr;               // the menu button's tooltip (English)
  std::function<void()> menu;                   // the menu's items (null: no menu button)
  const char* const* pages = nullptr;           // the window's page switch (English labels)
  const char* const* pageHints = nullptr;
  int pageCount = 0;
  int* page = nullptr;                          // the page shown (changed by the switch and the menu)
  float windowItemsW = 0;                       // custom window items (the Audio clip window's Main / Advanced)
  std::function<void(float h)> windowItems;     // draws them at the cursor, `h` px tall
  bool effectItems = true;                      // a mixer slot: On and mix at the right end
  bool stripTabs = true;                        // the editor's page tabs in the strip (false: the host shows no strip)
  float width = 0;                              // the row's width (0: to the window's content edge)
};
void drawPluginHeader(App& a, const PluginTarget& t, const PluginHeaderOptions& o);
// The same with the defaults (no menu, no page switch); `rule` false leaves out the line under it.
void drawPluginHeader(App& a, const PluginTarget& t, bool rule = true);
// True when this frame's drawPluginHeader for `t` showed the plugin's name (its wordmark). An editor with
// no title of its own shows the name itself when the host's header does not (the Smooth layout's two-row
// header, hosts that draw no header).
bool headerShowedName(const PluginTarget& t);
// The header's preset arrows without the header (a controller's Preset buttons): the next (`by` > 0)
// or previous preset of `t`, loaded as the arrows load it (one undo step, shared in a collaboration).
// Returns the preset's name, empty when there is none to step to.
std::string stepPluginPreset(App& a, const PluginTarget& t, int by);
// K-223b: the width drawPluginHeader takes for an instrument of `info` (its preset box at full
// width), known before it is drawn, so the channel window puts it on its tab row from the first frame.
float pluginHeaderWidth(App& a, const PluginInfo& info);
// K-286: the header shows two rows (the Smooth layout's, unfolded): too tall for the channel window's tab row.
bool pluginHeaderTwoRows(App& a);
// Editor body: the custom editor for the type, or a grouped knob grid.
void drawPluginBody(App& a, const PluginTarget& t, float width);

namespace pui {
// ---- B2 header parts: what an editor adds to the shared header ------------------------------------
// Registered per plugin type (HeaderPartsReg, a static object in the editor's own source file), so the
// header knows them before the editor body draws. Every callback runs inside the header's row or strip
// (interface px, not the editor's zoom), at the cursor, with ImGui's ID stack pushed for the target.
struct HeaderParts {
  // The plugin's own switches (Engine, view, mode, output): right-aligned on the row, or right in the strip
  // when the row has no room. `switchesW` is their width; `switches` draws them as one 22 px row.
  float switchesW = 0;
  std::function<void(App&, const PluginTarget&)> switches;
  // Page tabs, left in the strip (English labels, translated when drawn). The page shown is per person
  // (pui::editorPage), never in the plugin state, never synced or undone.
  std::vector<const char*> pages;
  std::vector<const char*> pageHints;
  std::function<bool(App&, const PluginTarget&, int)> pageDot;  // optional: a small dot on tab k (a page in use)
  // An own sound picker in place of previous / preset / next / save (Plasma): its width and drawing.
  float presetW = 0;
  std::function<void(App&, const PluginTarget&)> presetGroup;
  // Extra menu items (after the window's own), e.g. a page or view the switches also reach.
  std::function<void(App&, const PluginTarget&)> menuItems;
  // K-543: when the row has no room for the switches, the editor draws them in its own body (its first row, a
  // section title row) rather than the header putting them in its menu. The header never wraps to a second row.
  bool bodyFallback = false;
};
using HeaderPartsFn = HeaderParts (*)(App&, const PluginTarget&);
struct HeaderPartsReg {
  HeaderPartsReg(const char* type, HeaderPartsFn fn);
};
// The parts registered for the target's plugin type (filled this frame), or nullptr.
const HeaderParts* headerParts(App& a, const PluginTarget& t);
// The page an editor with header page tabs shows for `t` (per person view state; 0 when never set).
int& editorPage(const PluginTarget& t);
// Page tabs in the shared style (26 px, 12 px padding, 13 px text, 8 px apart, the family colour bar
// under the open one), from the cursor on one row. Returns true when the page changed. With maxW > 0 the tabs
// close up (6 px padding, 2 px apart) when they do not fit, and become one page list when they still do not.
bool pageTabs(App& a, const char* id, const std::string& type, const std::vector<const char*>& labels, int& idx,
              const std::vector<const char*>& hints = {}, const std::function<bool(int)>& dot = nullptr, float maxW = 0);
// A choice parameter as a header switch: its caption (dim), then a segmented control, 22 px tall.
float choiceSwitchWidth(const PluginInfo& info, int param, const char* caption);
void choiceSwitch(App& a, const PluginTarget& t, int param, const char* caption, const char* hint = nullptr);
// The header's height above the editor body this frame for `t` (row, strip, rule), 0 when not drawn.
float headerHeight(const PluginTarget& t);
// The B2 fold step the header used this frame for `t` (0: none, 1: preset box narrowed, 2: switches in the
// strip, 3: A / B / copy in the menu, 4: wordmark icon only) and whether it drew a strip. Tests and the sweep.
struct HeaderLayout {
  std::string type;  // the plugin's type
  int fold = 0;
  bool strip = false;
  bool switchesShown = true;  // K-543: the editor's switches were on the row
  bool nameAsText = false;    // K-536 H1: the name as text in the title type, not the wordmark picture
  bool mixNamed = false;      // K-536 H3: the mix knob has its name
  int frame = -1;
  float rowY0 = 0, rowY1 = 0, stripY1 = 0;  // screen
  std::vector<std::pair<std::string, ImVec4>> items;  // name, (x0, y0, x1, y1) of each header control, in order
};
const HeaderLayout* headerLayout(const PluginTarget& t);
const HeaderLayout* latestHeader();  // the one drawn last, or null (HeaderAudit.h)
// Tests (GL_HEADER_CHECK): the B2 rules on a drawn header. Empty when they hold: the wordmark once, every row
// item on one centre line in the order menu, wordmark, preset group, compare, switches, window items, none
// overlapping, nothing past [left, right]. Otherwise what broke.
std::string checkHeaderLayout(const HeaderLayout& L, float left, float right);
// Dev (--dev-input "hdrlayout"): every header drawn on the last frame or this one, one line each: its type, fold,
// strip, row and strip y, and each recorded item (name x0,y0-x1,y1; "tabs" spans every tab).
void devPrintHeaderLayouts(int frame);
// True when the shared header was drawn for `t` this frame (before its editor body): the editor's switches
// and page tabs are on it. False in hosts that draw an editor alone (a device chain card, a thumbnail): the
// editor then shows its own switches and tabs.
bool headerDrawn(const PluginTarget& t);
// K-543: the header drew the editor's switches on its row this frame (false: no room; an editor with bodyFallback
// then draws them in its body). True when the header was not drawn or the editor has no switches.
bool headerShowsSwitches(const PluginTarget& t);
// The band helpers (titleBand) ask this: the shared header showed the plugin's name for the editor being
// drawn now, so the editor's band draws no name (and is cropped when it carries nothing else).
bool hostShowsName();
// Design px the next editor canvas (dusk::begin) leaves out at its top (its title band), consumed once.
float takeBandCrop();
// The band helpers report the width their band keeps at its right for the editor's own controls: a band
// with none is cropped away (from the next frame on); one with controls stays as the editor's strip.
void noteBand(const char* type, float rightSlotW);
// J-94: accent role (0xRRGGBB) of a brand family; 0 for descriptive tools.
uint32_t brandRole(BrandFamily f);
// J-130: the plugin's wordmark (Tile logo, PluginWordmark.cpp) at the cursor, as
// one item of max(frame height, size + 4) px; the name (and tagline) shows on
// hover. Returns false, drawing nothing, for types without one (hosted plugins).
bool wordmark(App& a, const std::string& type, float size);
// J-136: the same wordmark drawn only, `height` px tall with its top-left at
// `pos`, for editors that paint their own scaled title strip. Returns its
// width, 0 (drawing nothing) for types without one.
float wordmarkAt(ImDrawList* dl, const std::string& type, ImVec2 pos, float height, ImU32 word = 0);
// Its size at `height` (0, 0 when there is none).
ImVec2 wordmarkSize(const std::string& type, float height);
// J-136: the wordmark in place of a title text a skin drew at `pos` with font
// size `fontSize`: kTitleWordmarkScale times as tall, centred on that text
// line, so it takes about the width the capitals took. `word` (when not 0)
// colours the name on a surface the theme's text colour does not suit. False,
// drawing nothing, without a wordmark (the caller draws its text instead).
inline constexpr float kTitleWordmarkScale = 1.45f;
bool titleWordmark(ImDrawList* dl, const std::string& type, ImVec2 pos, float fontSize, ImU32 word = 0);
// The same inside the rect a skin gave its title text (r0..r1, align 0 left,
// 1 centre, 2 right; centred vertically), shrunk to fit the rect.
bool titleWordmarkIn(ImDrawList* dl, const std::string& type, ImVec2 r0, ImVec2 r1, float fontSize, int align, ImU32 word = 0);
// J-130: the "Gridline Suite" / "Gridline Suite Mini" logo, `height` px tall
// with its top-left at `pos` (drawn only); returns its width, 0 when missing.
float suiteLogo(ImDrawList* dl, ImVec2 pos, float height, bool mini);
// Its size at `height` (0, 0 when missing).
ImVec2 suiteLogoSize(float height, bool mini);
// Panel with a small-caps title; call end() after the contents.
void beginSection(const char* title, float width, float height = 0);
void endSection();
// Knob with value + label underneath, fixed cell width.
void knobCell(App& a, const PluginTarget& t, int param, const char* label = nullptr, float cell = 64, float radius = 16);
// K-631: while one lives, knobs and envelope pictures take the look of a device card (Device chain, Braid): the name,
// then the value under it, as in the plugin windows; the envelope on the cards' picture ground.
struct CardLook {
  CardLook();
  ~CardLook();
  CardLook(const CardLook&) = delete;
  CardLook& operator=(const CardLook&) = delete;

 private:
  bool was;
};
// The same knob for a parameter known by its id only (an effect's slot mix, a Front panel knob).
bool knobPid(App& a, ParamId pid, const char* label, float radius, float cell);
// Choice parameter as segmented buttons.
void choiceButtons(App& a, const PluginTarget& t, int param, float width = 0);
// Toggle parameter as a pill button.
void toggleButton(App& a, const PluginTarget& t, int param, const char* label = nullptr);
// The standard right-click menu of a parameter control (reset to default, type a value, the
// automation items, Modulate, the controller link: the menu the plugin editors' knobs show) over
// a control the caller drew itself in the rectangle r0..r1 (several items, a segmented row, a
// combo: the rectangle they share). Records the control for "atparam". Call it once per control.
void paramContextMenu(App& a, ParamId pid, ImVec2 r0, ImVec2 r1);
// The same over the last item drawn.
void paramContextMenu(App& a, ParamId pid);
// Interactive ADSR graph bound to four parameters (seconds / 0..1 sustain).
void adsrGraph(App& a, const PluginTarget& t, int att, int dec, int sus, int rel, ImVec2 size);
// Log-frequency helpers for graphs (20 Hz – 20 kHz).
float freqToX(double hz, float x0, float w);
double xToFreq(float x, float x0, float w);
// Draws the frequency grid (Hz lines/labels) and dB lines.
void drawFreqGrid(ImDrawList* dl, ImVec2 p0, ImVec2 p1, double dbRange, bool labels = true);
// Smoothed magnitude spectrum of a tap (dB per log-spaced point), keyed for smoothing.
void spectrum(const ScopeTap* tap, uint64_t key, int points, float* outDb, double sampleRate);

// ---- rack-panel kit (0.5) -------------------------------------------------
// Knob sizes for knob()/knobAt().
enum KnobStyle { KnobSmall = 0, KnobMedium = 1, KnobLarge = 2 };
// Knob bound to a plugin parameter, drawn in a fixed-width cell with its value
// and label underneath. Accent value arc (bipolar ranges arc from the centre),
// value tooltip while dragging, wheel steps, Shift = fine, Ctrl/Cmd+click
// resets, double-click types a value, right-click opens a menu (reset, type,
// MIDI link). cell <= 0 picks the style's default width. Returns true on change.
bool knob(App& a, const PluginTarget& t, int param, const char* label = nullptr, int style = KnobMedium, float cell = 0);
// Same, with the cell's top-left at an absolute screen position (canvas layouts).
bool knobAt(App& a, const PluginTarget& t, int param, ImVec2 pos, const char* label = nullptr, int style = KnobMedium,
            float cell = 0);
float knobCellWidth(int style);
float knobCellHeight(int style);
// Rack panel: rounded panel with a hairline border and a title strip (title
// left, optional caption right). Call endPanel() after the contents.
void beginPanel(const char* title, float width, float height = 0, const char* caption = nullptr);
void endPanel();
// Horizontal slider bound to a parameter (label left, value right).
bool hslider(App& a, const PluginTarget& t, int param, const char* label, float width);
// Vertical slider bound to a parameter (value + label below when label != nullptr).
bool vslider(App& a, const PluginTarget& t, int param, const char* label, ImVec2 size);
// LED toggle for a toggle parameter: indicator + label, click flips.
bool led(App& a, const PluginTarget& t, int param, const char* label = nullptr);
// Segmented selector for a choice parameter; labels override the choice names,
// columns > 0 wraps into rows. Returns true on change.
bool segmented(App& a, const PluginTarget& t, int param, float width, const char* const* labels = nullptr, int columns = 0);
// Compact dropdown for a choice parameter (optional label to its left).
bool combo(App& a, const PluginTarget& t, int param, float width, const char* label = nullptr);
// Small stepper "< value >" for a choice or integer parameter.
bool stepper(App& a, const PluginTarget& t, int param, float width, const char* label = nullptr);
// Display well (graphs): dark rounded background with a hairline border.
void displayFrame(ImDrawList* dl, ImVec2 p0, ImVec2 p1);
// Evenly spaced grid lines inside a rect (optional emphasised centre lines).
void drawGrid(ImDrawList* dl, ImVec2 p0, ImVec2 p1, int cols, int rows, bool centreLines = false);
// Vertical level meter: value in dB (0 = full scale). Reduction meters grow
// down from the top in the danger colour.
void levelMeter(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float db, bool reduction = false, float rangeDb = 48.f);
// Small-caps caption (mono, faint) at the cursor.
void caption(const char* text);
// Knob with its label and value to the right (compact grid cells). Returns true on change.
bool knobInline(App& a, const PluginTarget& t, int param, const char* label, float width, float radius = 14);
// Rolling history (e.g. levels / gain reduction) sampled once per UI frame per key.
void historyPush(uint64_t key, int lane, float value);
// Draws up to 4 lanes of history as lines inside a display (values in dB over [lo, hi]).
// lane colours: 0 paper, 1 dim text, 2 danger (reduction, drawn from the top), 3 accent.
void historyDraw(ImDrawList* dl, ImVec2 p0, ImVec2 p1, uint64_t key, float lo, float hi);
// Parses typed text in a parameter's units ("1.2k", "-6", "250ms", "50%", a choice name).
bool parseValue(const ParamDesc& d, const std::string& text, double& out);
// Writes one parameter as an undoable edit (merge = fold into the current gesture).
void setParamValue(App& a, const PluginTarget& t, int param, double value, bool merge = false);
// Current parameter value (0 when missing).
double paramValue(App& a, const PluginTarget& t, int param);
// Standard parameter interaction for the last ImGui item (drag over `pixels`,
// wheel, Shift fine, Ctrl+click reset, double-click type, right-click menu,
// hint + value tooltip). Custom-drawn controls (PluginSkin) build on it.
bool dragParamItem(App& a, ParamId pid, const ParamDesc& d, double& val, float pixels, bool horizontal);
// The same right-click menu (reset, type a value, automation, links, MIDI control) for the last
// ImGui item, for click-only controls (switches, toggles, choice fields) that do not drag.
void paramMenuItem(App& a, ParamId pid, const ParamDesc& d);
// K-678: the id level of a parameter's menu ("##pmenu") and type-in field ("##type") in the calls above. Several
// parameters are often drawn on one level; without it their menus came up as one. Code that opens one of the two
// itself, or asks whether it is open, does so inside this: { const pui::ParamIds ids(pid); ImGui::OpenPopup("##pmenu"); }
struct ParamIds {
  explicit ParamIds(ParamId pid);
  ~ParamIds();
  ParamIds(const ParamIds&) = delete;
  ParamIds& operator=(const ParamIds&) = delete;
};
void paramMenuItem(App& a, ParamId pid);  // the description looked up
// K-147 magnetic detents (core/KnobMagnet.h): the next knob drawn (skin::wheel,
// pui::knob, flk / iskin wheels) gets soft magnets at these values (parameter units):
// a coarse drag eases onto each one inside a small capture zone and moves freely
// between them, the wheel steps from one to the next, the ring shows a tick at each.
// Fine drags, typed values and automation are never snapped. Cleared by that knob.
void nextMagnets(const std::vector<double>& values);
// K-563: `pid`'s own default for its next dragParamItem (in parameter units), where it is not the parameter's: a
// script knob's is the one its script names. Ctrl+click, double-click and the menu's reset go there. Another
// parameter's dragParamItem drops it (app/NextDefault.h).
void nextDefault(ParamId pid, double value);
// The magnets set for the next knob, normalised for `d` (empty when none); knob
// drawers call this before dragParamItem to draw the ticks.
const std::vector<double>& pendingMagnets(const ParamDesc& d);
// K-230: how the next knob for `pid` travels and where its magnets sit: the pending magnets
// (above), else a delay time knob's note values or round milliseconds with its even travel
// (core/TimeKnob.h). Knob drawers take it before dragParamItem and draw the pointer at pos().
struct KnobTravel {
  std::vector<double> magnets;  // knob positions 0..1
  double offset = 0;            // > 0: log travel (timeknob::Spec::offset)
  double pos(const ParamDesc& d, double v) const;
};
KnobTravel knobTravel(App& a, ParamId pid, const ParamDesc& d);
// Ticks on a knob ring at normalised positions `at` (sweep a0 .. a1, screen radians).
void magnetTicks(ImDrawList* dl, ImVec2 c, float r, float a0, float a1, const std::vector<double>& at, ImU32 col, double current);
// The same along a slider track from `lo` (value 0) to `hi` (value 1): short marks across
// the track, `half` px on each side of it.
void magnetTicksTrack(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float half, const std::vector<double>& at, ImU32 col, double current);
// J-98: the same interaction for a slider whose handle is drawn along a track
// (start .. start + len in screen pixels; vertical tracks run bottom = min):
// dragging keeps the handle under the pointer (grab offset taken at the click,
// so a click never jumps; no drift after passing an end), Shift is 8x finer.
bool dragParamTrack(App& a, ParamId pid, const ParamDesc& d, double& val, float trackStart, float trackLen, bool horizontal);
// Dev / test hook (--dev-input "ctl" / "sdlctl"): the last drawn track slider of a
// parameter index (or plugin parameter index of a mixer slot): track (logical px), the cross-axis centre, the normalized value.
struct DevTrack {
  float start = 0, len = 0, cross = 0;
  bool horizontal = true;
  double norm = 0, value = 0;
  int frame = -1;
};
bool devTrack(uint32_t paramIndex, DevTrack& out);
// Dev / test hook (--dev-input "atparam" / "plug"): the last drawn control of any kind (knob,
// slider, custom dragParam item) bound to a parameter: its rectangle in ImGui screen coordinates.
// A control drawn in the plugin's own editor window (###channelsettings / ###fxeditor) wins over a
// copy drawn elsewhere on the same or the previous frame (the Clips device band's knobs, which can
// sit under the floating editor), so the pointer lands on the control the user sees.
struct DevItem {
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  int frame = -1;
  bool editor = false;  // drawn in the plugin's editor window
  unsigned window = 0;  // the ImGui window it was drawn in (its ID)
};
bool devItem(ParamId pid, DevItem& out);
// "atparam": a control drawn where its window's scrolled view does not show it (a tall editor in a
// short window: Clips' room above its band) is scrolled into view, as a person would scroll to it:
// the nearest scrolling window around it centres on it. `screen` is the control's centre on the
// screen (after the editor's zoom). Returns true when it scrolled (aim again a frame later).
bool devReveal(const DevItem& it, ImVec2 screen);
// K-164: records the last item as parameter pid's control (for "atparam"), when an editor handles
// the item itself instead of the drag helpers (Plasma's Link mode).
void devItemHere(ParamId pid);
// #52: the type of the plugin a parameter belongs to (a channel's instrument, a mixer slot's effect); "" for any
// other parameter. F1 and the status line use it to find the plugin's topic for a window's parameter control.
std::string pluginTypeOfParam(ParamId pid);
// K-482 H1: names the last item drawn by the plugin parameter it edits ("params/filter1Freq" under the open
// scopes, e.g. channelSettings[#channel:12]/params/filter1Freq). For pack controls that draw their own item.
// K-475: only what the accessibility tree says of the item just drawn (nameParamItem also gives it its help path).
void describeParamItem(ParamId pid, int option = -1);
void nameParamItem(ParamId pid);
void nameParamItem(ParamId pid, int option);  // one segment of a segmented control: …/params/x[#option:k]
// K-544: one segment of a control that shows a choice made of more than one parameter (the voice mode bar: Poly |
// Mono | Legato over the Mono and Legato switches): named …/params/x[#option:k] (option 0: …/params/x), announced
// by its own word `label` in `group`, selected exactly when `selected` (not by the parameter's own value). With
// `devItem`, also the parameter's control for the dev reports and its modulation overlay (devItemHere without the
// parameter's own accessible state).
void nameParamOption(ParamId pid, int option, const char* label, const char* group, bool selected, bool devItem);
void nameParamChild(ParamId pid, const char* child);  void nameNextSegmented(ParamId pid);  // GSF: a second control of a parameter: …/params/x/<child>; the next ui::Segmented names its segments …/params/x[#option:k]
// The same with the control's rectangle given (a knob drawn by another helper).
void devItemHere(ParamId pid, ImVec2 r0, ImVec2 r1);
// J-105 dev / test hook (--dev-input "sdlpt" / "pts"): the last drawn point editor of a
// name ("conv.eq", "conv.env"): its plot rectangle (logical px; x0..x1 = 0..span, y1..y0 =
// value 0..1), its points (t, v, tension), the point being dragged and the hovered one.
struct DevPoints {
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  double span = 1;
  std::vector<std::array<double, 3>> pts;
  int drag = -1, hot = -1, frame = -1;
  // K-538: where each point's handle is drawn (design px of the editor; devPointsSet stores them where
  // they show on screen). Empty: the handles sit at the linear mapping of pts in the rectangle.
  std::vector<ImVec2> at;
};
void devPointsSet(const std::string& name, const DevPoints& p);
bool devPoints(const std::string& name, DevPoints& out);
// K-538 (--dev-input "dot <name>"): a graph's live dot: where it is drawn and the drawn line's y at the
// dot's x, both where they show on screen (logical px). devDotSet takes design px and the polyline the
// line was drawn with (lineYAt interpolates it); `run` false: the dot rests (no note / transport).
struct DevDot {
  float x = 0, y = 0, lineY = 0;
  float dist = 0;  // the dot's distance to the drawn line (screen px): the check, as lineY misleads where it is steep
  bool run = false;
  int frame = -1;
};
void devDotSet(const std::string& name, ImVec2 dot, const ImVec2* line, int n, bool run = true);
bool devDot(const std::string& name, DevDot& out);
// A/B compare shared with the header: store the current state in the spare
// slot, swap current and spare, and which slot is showing.
void compareStore(App& a, const PluginTarget& t);
void compareFlip(App& a, const PluginTarget& t);
bool compareOnB(const PluginTarget& t);
// K-112b (D4): the Tracks layout's Compare: the spare slot holds `other` (the state as saved with
// the project) and the edit shows (not on B). compareFlip then switches between the two.
void compareSetSpare(App& a, const PluginTarget& t, const PluginState& other);
// J-213: the header's preset selector belongs to one plugin type: when the
// target's plugin is replaced (any path, undo included) it starts over at the
// new plugin's "Default". presetLoaded: a preset loaded from outside the header
// (a browser drop) shows its name there. `index`: its place in the header's list when known (a
// factory preset picked from the window menu), so the previous / next buttons step on from it.
void presetLoaded(const PluginTarget& t, const std::string& type, const std::string& name, int index = -1);
// The target's plugin was replaced through a menu, possibly by a fresh copy of
// the same plugin: the header starts over.
void pluginReplaced(const PluginTarget& t);
// Dev / test hook (--dev-input "pluginview"): what the header shows for the target
// (preset label, plugin type it belongs to, A/B slot); devPickPreset: the header
// loads entry `index` of its list on its next draw, as the menu does.
std::string devHeaderPreset(const PluginTarget& t, std::string* type, bool* onB, int* index = nullptr);  // K-286: index in its list (-1: none)
void devPickPreset(const PluginTarget& t, int index);
bool devSavePreset(App& a, const PluginTarget& t, const std::string& name);  // K-562: the header's "save as a user preset"
// K-286 (--dev-input "hdrmix"): where the last effect header drew its mix knob (screen px) and the
// right edge of its window's content, on that frame.
struct DevHeaderMix {
  ImVec2 min{0, 0}, max{0, 0};
  float contentRight = 0;
  int frame = -1;
};
DevHeaderMix& devHeaderMix();
// True when the parameter has a MIDI controller link or an internal controller link.
bool paramLinked(App& a, ParamId pid);
// GitHub #60: the value a control shows for a parameter it is not editing: the engine's live value
// while automation or an internal controller drives it (showsLiveValue), else `stored`.
double shownValue(App& a, ParamId pid, double stored);
}  // namespace pui

}  // namespace gl
