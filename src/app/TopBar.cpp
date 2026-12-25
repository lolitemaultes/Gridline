// Gridline — top bar and bottom hint/status bar.
//
// The top bar follows FL Studio's main-window grouping (menus · transport ·
// tempo/position · pattern · master · monitor · window buttons), rendered as
// Gridline panels. It is responsive: every group knows its width up front, and
// when the window is too narrow the least important groups move into the "⋯"
// overflow popup instead of overlapping or being clipped.
#include "A11yKeys.h"  // K-475 A7: a screen reader sets the tempo
#include "../core/A11yFocus.h"
#include "A11yTree.h"  // K-475 A6
#include "GsfLive.h"
#include "core/GsfPath.h"
#include "core/GsfRegistry.h"
#include "RecordSetupUi.h"
#include "RecordCard.h"
#include "AutomationEditor.h"
#include "../core/MenuParity.h"
#include "../core/Timeline.h"
#include "../core/BarChord.h"
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <limits>
#include <optional>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "CollabUi.h"
#include "ContextMenus.h"
#include "../core/I18n.h"
#include "ToastText.h"
#include "McpUi.h"
#include "Keys.h"
#include "KnobKinds.h"
#include "MenuParityUi.h"
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/Arrangements.h"
#include "../core/Automation.h"
#include "../core/LevelMeter.h"
#include "../core/Motion.h"
#include "SmoothScrollUi.h"
#include "App.h"
#include "CaptureUi.h"
#include "LayoutParts.h"
#include "LayoutPresets.h"
#include "ClipGridView.h"
#include "LayoutShellUi.h"
#include "LayoutStyleUi.h"
#include "WindowRaise.h"
#include "../core/LayoutShell.h"
#include "../core/LayoutStyle.h"
#include "Theme.h"
#include "VersionsUi.h"
#include "Viewports.h"
#include "TrackerLook.h"
#include "TrackerView.h"
#include "Widgets.h"
#include "MeterUi.h"
#include "MixerMeters.h"
#include "../core/MeterEdit.h"
#include "../core/Meter.h"
#include "../core/ChordTools.h"
#include "../core/NoteTools.h"
#include "Windows.h"
#include "../core/MenuOps.h"
#include "SystemMenu.h"
#include "UndoUi.h"
#include "ToolbarUi.h"
#include "J31Ui.h"
#include "../core/Harmony.h"
#include "../core/Toolbar.h"
#include "EndlessDragUi.h"
#include "../core/ClampSafe.h"

namespace gl {

using theme::pal;
namespace fs = std::filesystem;

namespace {

// c080-hype-bugs (dev): the Clips toolbar key box's text as last drawn ("Db / Major")
std::string gKeyBoxText;

// ---- geometry (design tokens) ----
constexpr float kPad = theme::kS3;          // outer padding left/right
constexpr float kLcdMid = 13;  // cp53: Smooth's display: the values' centre line, from its top (captions under it)
constexpr float kPanelH = 36.0f;            // panel height (6 px margin top/bottom)
constexpr float kPanelPad = theme::kS1;     // inner padding of a panel
constexpr float kGap = theme::kS2;          // gap between panels
constexpr float kBtn = theme::kIconBtn;     // 28 px icon buttons
constexpr float kInner = 2.0f;              // gap between buttons inside a panel
constexpr float kMenuPadX = 9.0f;
constexpr float kMenuPadXCompact = 6.0f;

// K-297: a menu opens under its title, and one taller than the room below (Studio's View and
// Options, Clips' View at 960 x 600) scrolls instead of running off the window's bottom.
void menuAt(ImVec2 pos) {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, std::max(160.0f, vp->WorkPos.y + vp->WorkSize.y - pos.y - 4.0f)));
}

// K-79: the menus come from the menu bar style of the layout preset (core/MenuStyle.h); the
// studio style is File, Edit, Add, Patterns, View, Options, Tools, Help. A style's unnamed menu
// is the program menu, opened from the mark.
std::vector<const menustyle::Menu*> barMenus(const App& a, const menustyle::Menu** program) {
  std::vector<const menustyle::Menu*> v;
  *program = nullptr;
  for (const menustyle::Menu& m : menustyle::menus(layoutui::menuStyle(a))) {
    if (m.name) v.push_back(&m);
    else *program = &m;
  }
  return v;
}


void noteRectAt(const char* name, ImVec2 a, ImVec2 b);  // dev: an "sdlat" target (below)
void noteRect(const char* name);                        // the last item's rectangle

// Tempo LCD: drag / wheel / double-click to type. Returns true when changed.
// K-112b: `big` (the Tracks layout's display): the whole BPM large and bold, the decimals small
// after it (only when there are any), `height` tall; the same drag, wheel, menu and typing.
struct BigTempo {
  float x = 0, wholeW = 0, fracW = 0, size = 0;
  std::string whole, frac;
};
BigTempo bigTempoLayout(App& a, double v, ImVec2 p, float width) {
  BigTempo b;
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.3f", v);
  std::string s = buf;
  const size_t dot = s.find('.');
  b.whole = s.substr(0, dot);
  std::string f = s.substr(dot + 1);
  while (!f.empty() && f.back() == '0') f.pop_back();
  b.frac = f.empty() ? std::string() : "." + f;
  b.size = theme::kFontTitle;  // about half the position digits, as the reference displays show it
  // K-452: the digits in the LCD's face (mono bold), as every Gridline display sets its numbers.
  b.wholeW = a.fontMonoBold->CalcTextSizeA(b.size, 1e9f, 0, b.whole.c_str()).x;
  b.fracW = b.frac.empty() ? 0.0f : a.fontMonoBold->CalcTextSizeA(theme::kFontCaption, 1e9f, 0, b.frac.c_str()).x;
  b.x = std::round(p.x + (width - b.wholeW - b.fracW) * 0.5f);
  return b;
}

// `fromReader` (K-475 A7): set when a screen reader set or stepped the tempo this frame (the caller ends the undo step).
bool tempoLcd(App& a, double* v, float width, float lcdH = kBtn, bool big = false, bool* fromReader = nullptr) {  // K-112c: lcdH (Live: a slimmer field); K-112b: big
  ImGui::PushID("tempo");
  ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = lcdH;
  ImGui::InvisibleButton("##md", ImVec2(width, h));
  bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  bool changed = false;
  ImGuiIO& io = ImGui::GetIO();
  char buf[32];
  // K-452: one tempo display in every layout but the Tracker: Studio's LCD with three decimals (Clips had
  // its own sans field with two).
  const char* fmt = "%.3f";
  std::snprintf(buf, sizeof buf, fmt, *v);
  // K-475 A7: a slider for a screen reader (it was a button with no value): the tempo as shown, its range; a reader's
  // value is set as typed, its steps move whole BPM keeping the decimals (as the whole number's drag and scroll do)
  const ImGuiID mdId = ImGui::GetItemID();
  if (a11ytree::collecting()) {
    a11ytree::node(a11y::Role::Slider, i18n::tr("Tempo"), buf);
    a11ytree::range(10.0, 522.0, 1.0, *v);
    a11ytree::adjustable();
  }
  if (const a11ykeys::RemoteRequest rq = a11ykeys::takeRemote(mdId); rq.kind != a11ykeys::Remote::None) {
    const double to = rq.kind == a11ykeys::Remote::SetValue ? std::round(rq.value * 1000.0) / 1000.0
                                                            : a11y::stepWithin(*v, rq.kind == a11ykeys::Remote::Increment ? 1.0 : -1.0, 10.0, 522.0);
    if (std::isfinite(to) && std::clamp(to, 10.0, 522.0) != *v) {
      *v = std::clamp(to, 10.0, 522.0);
      changed = true;
      if (fromReader) *fromReader = true;
    }
    std::snprintf(buf, sizeof buf, fmt, *v);
  }
  // Two zones split at the decimal point: dragging the whole part steps whole BPM and keeps the
  // decimals (96.250 -> 97.250); dragging the decimals moves smoothly (0.25 BPM per pixel).
  const BigTempo bt0 = big ? bigTempoLayout(a, *v, p, width) : BigTempo{};
  const float dotX = big ? bt0.x + bt0.wholeW : ui::LcdCharX(p, ImVec2(width, lcdH), buf, static_cast<int>(std::strcspn(buf, ".")));
  enum Zone { None, Whole, Fraction };
  static Zone zone = None;
  static double startBpm = 0, dragPx = 0;
  if (ImGui::IsItemActivated()) {
    zone = io.MouseClickedPos[0].x < dotX ? Whole : Fraction;
    startBpm = *v, dragPx = 0;
  }
  if (!act) zone = None;
  // GitHub #93: the drag has no edge: once it moves, the pointer is hidden and held where it started
  // (EndlessDragUi.h), the motion still comes, and the pointer shows there again at the release.
  const float dragDy = endlessdrag::heldDelta(act).y;
  if (act && dragDy != 0) {
    if (zone == Whole) {
      constexpr double kPxPerBpm = 4.0, kFinePxPerBpm = 16.0;  // Shift: slower, still whole steps
      dragPx -= static_cast<double>(dragDy) / (io.KeyShift ? kFinePxPerBpm : kPxPerBpm);
      const double steps = std::trunc(dragPx);
      double to = startBpm + steps;
      if (to > 522.0) to -= std::ceil(to - 522.0);  // stay in range, keeping the decimals
      if (to < 10.0) to += std::ceil(10.0 - to);
      to = std::clamp(to, 10.0, 522.0);
      if (to != *v) *v = to, changed = true;
    } else {
      *v = std::clamp(*v - static_cast<double>(dragDy) * 0.25 * (io.KeyShift ? 0.1 : 1.0), 10.0, 522.0);
      changed = true;
    }
  }
  if (hov && io.MouseWheel != 0) {  // over the whole number: whole BPM; over the decimals: 0.1 (Shift: 0.01)
    const double step = io.MousePos.x < dotX ? 1.0 : io.KeyShift ? 0.01 : 0.1;
    *v = std::clamp(std::round((*v + io.MouseWheel * step) * 1000.0) / 1000.0, 10.0, 522.0);
    changed = true;
  }
  if (hov || act) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
  static ImGuiID openTypeFor = 0;
  const ImGuiID typeId = ImGui::GetID("##type");
  if (ImGui::BeginPopupContextItem("##tempomenu")) {  // K-409: type a value, controller link, tap tempo
    if (ImGui::MenuItem(i18n::tr("Type a value..."))) openTypeFor = typeId;
    noteRect("tempotype");
    ImGui::Separator();
    knobContextMenu(a, songParam(SongParam::Tempo));
    actionLinkMenuItems(a, RemoteAction::TapTempo);
    ImGui::EndPopup();
  }
  std::snprintf(buf, sizeof buf, fmt, *v);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (big) {
    const auto& P = pal();
    const BigTempo bt = bigTempoLayout(a, *v, p, width);
    // R01-26: the tempo over its mode, as 216 shows "137" over "KEEP" (the project keeps its tempo:
    // imported audio follows it), the TEMPO caption under both.
    // cp53 (polish): the tempo on the display's values line, its caption on the captions' row (the
    // "KEEP" line under it crowded the 36 px display, and the tempo's caption already names it).
    const float ty = std::round(p.y + kLcdMid - bt.size * 0.55f);
    // K-452: lit digits in the LCD's colour (the whole BPM), the decimals a step back toward the well.
    const ImU32 ink = ui::LcdInk();
    dl->AddText(a.fontMonoBold, bt.size, ImVec2(bt.x, ty), act ? theme::mix(ink, P.text, 0.3f) : ink, bt.whole.c_str());
    if (!bt.frac.empty())
      dl->AddText(a.fontMonoBold, theme::kFontCaption, ImVec2(bt.x + bt.wholeW + 1, std::round(ty + bt.size - theme::kFontCaption)), theme::mix(ink, ui::LcdWell(), 0.3f), bt.frac.c_str());
    (void)P;
  } else {
    ui::Lcd(dl, p, ImVec2(width, lcdH), buf, hov, act);
  }
  noteRectAt("tempoint", p, ImVec2(dotX, p.y + lcdH));
  noteRectAt("tempofrac", ImVec2(dotX, p.y), ImVec2(p.x + width, p.y + lcdH));
  const bool overWhole = act ? zone == Whole : io.MousePos.x < dotX;
  if ((hov || act) && !big) {  // which digits a drag moves: a short accent bar under them
    const auto& P = pal();
    const float x0 = overWhole ? ui::LcdCharX(p, ImVec2(width, lcdH), buf, 0) : dotX;
    const float x1 = overWhole ? dotX : ui::LcdCharX(p, ImVec2(width, lcdH), buf, static_cast<int>(std::strlen(buf)));
    const float y = std::round(p.y + lcdH - 4.0f);
    dl->AddLine(ImVec2(std::round(x0) + 1.0f, y), ImVec2(std::round(x1) - 1.0f, y), theme::withAlpha(P.accent, act ? 0.9f : 0.5f), 1.5f);
  }
  if (overWhole) ui::Hint("Tempo (BPM): drag or scroll the whole number to step whole BPM (the decimals stay), double-click or right-click to type");
  else ui::Hint("Tempo (BPM): drag or scroll the decimals to fine-tune (scroll: 0.1, Shift: 0.01), double-click or right-click to type");
  ui::Tooltip("Tempo (BPM)");
  if ((hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) || openTypeFor == typeId) {
    openTypeFor = 0;
    ImGui::OpenPopup("##type");
  }
  if (const auto d = describeParam(a.doc.song(), songParam(SongParam::Tempo))) {
    const double before = a.doc.song().tempo;
    ui::ParamTypePopup(songParam(SongParam::Tempo), *d);
    if (a.doc.song().tempo != before) *v = a.doc.song().tempo;
  }
  ImGui::PopID();
  (void)a;
  return changed;
}

// K-48: the tap tempo button. It acts when it goes down, the moment of the beat (as the transport
// buttons do); it stays lit while a run of taps is open and flashes with each tap.
void tapButton(App& a, float size) {
  const char* key = keys::label("transport.tapTempo");
  const std::string hint = std::string(i18n::tr("Tap tempo: click on every beat. The tempo follows from the second tap, and a pause of over 2 seconds starts over. Right-click to link a controller.")) +
                           (key ? std::string(" (") + key + ")" : std::string());
  const ImVec2 p = ImGui::GetCursorScreenPos();
  if (ui::IconButton("taptempo", ui::Icon::TapTempo, a.tapListening(), size, hint.c_str(), 0, 0, true)) a.tapTempo();
  noteRect("taptempo");
  if (ImGui::BeginPopupContextItem("##tapmenu")) {
    actionLinkMenuItems(a, RemoteAction::TapTempo);
    ImGui::EndPopup();
  }
  constexpr double kFlash = 0.16;
  const double age = a.tapAge();
  if (age < kFlash && scrollui::animations())
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + size, p.y + size), theme::withAlpha(pal().hot, 0.32f * static_cast<float>(1.0 - age / kFlash)), theme::radius());
}

// A group panel of the top bar (Studio's; K-452: Smooth's and Clips' bars group their controls in it too).
void panelRect(ImDrawList* dl, ImVec2 p0, ImVec2 p1) {
  const auto& P = pal();
  theme::devNote("topbar.panel", P.surface900);  // K-177 dev
  dl->AddRectFilled(p0, p1, P.surface900, theme::radiusLg());
  if (P.dark) dl->AddLine(ImVec2(p0.x + 3, p0.y + 0.5f), ImVec2(p1.x - 3, p0.y + 0.5f), theme::withAlpha(P.paper, 0.07f));
  dl->AddRect(p0, p1, P.dark ? theme::withAlpha(P.ink, 0.5f) : P.line, theme::radiusLg());
  static int frame = -1, n = 0;  // dev: the bar's group panels as "bar_group0".. in the order drawn
  if (frame != ImGui::GetFrameCount()) frame = ImGui::GetFrameCount(), n = 0;
  if (n < 8) {
    const std::string nm = "bar_group" + std::to_string(n);
    noteRectAt(nm.c_str(), p0, p1);
  }
  ++n;
}

void panel(ImDrawList* dl, float x, float w, float top) { panelRect(dl, ImVec2(x, top), ImVec2(x + w, top + kPanelH)); }

// J-143: the OUT meter. The master bus peak per channel (left on top, right
// below) with the shared ballistics, on the mixer master meter's -60..+6 dB
// scale and zones (green to -6 dB, amber to 0 dB, red only past full scale),
// a hold marker per channel, a faint 0 dB line and a clip lamp at the end
// that lights only on real overs. Nothing is lit in silence.
void outMeter(ImDrawList* dl, ImVec2 p, ImVec2 size, const LevelMeter& m) {
  const auto& P = pal();
  const float lampW = 4.0f, lampGap = 2.0f;
  const float bw = std::floor(size.x - lampW - lampGap);
  const ImU32 well = P.dark ? P.surface950 : theme::mix(P.surface800, P.ink, 0.12f);
  dl->AddRectFilled(p, ImVec2(p.x + bw, p.y + size.y), well, 2);
  const float inner = bw - 2;
  auto xAt = [&](float db) { return p.x + 1 + std::round(LevelMeter::toPos(db) * inner); };
  const float x0 = p.x + 1, xWarn = xAt(-6.0f), xZero = xAt(0.0f);
  // The headroom past 0 dBFS reads as a dim red zone, so the scale is legible at rest.
  dl->AddRectFilled(ImVec2(xZero, p.y + 1), ImVec2(p.x + bw - 1, p.y + size.y - 1), theme::withAlpha(P.meterHigh, 0.14f));
  const float rowH = std::floor((size.y - 3) * 0.5f);
  for (int ch = 0; ch < 2; ++ch) {
    const float y0 = p.y + 1 + static_cast<float>(ch) * (rowH + 1), y1 = y0 + rowH;
    const float lv = m.levelDb(ch);
    if (lv > LevelMeter::kFloorDb) {
      const float xe = xAt(lv);
      if (xe > x0) dl->AddRectFilled(ImVec2(x0, y0), ImVec2(std::min(xe, xWarn), y1), P.meterLow);
      if (xe > xWarn) dl->AddRectFilled(ImVec2(xWarn, y0), ImVec2(std::min(xe, xZero), y1), P.meterMid);
      if (xe > xZero) dl->AddRectFilled(ImVec2(xZero, y0), ImVec2(xe, y1), P.meterHigh);
    }
    const float hd = m.holdDb(ch);
    if (hd > LevelMeter::kFloorDb) {
      const float hx = std::max(x0 + 1, xAt(hd));
      dl->AddRectFilled(ImVec2(hx - 1, y0), ImVec2(hx, y1), hd > 0.0f ? P.meterHigh : P.text);
    }
  }
  dl->AddLine(ImVec2(xZero + 0.5f, p.y + 1), ImVec2(xZero + 0.5f, p.y + size.y - 1), theme::withAlpha(P.textFaint, 0.7f), 1.0f);
  const ImVec2 l0(p.x + bw + lampGap, p.y), l1(p.x + size.x, p.y + size.y);
  dl->AddRectFilled(l0, l1, m.clipping() ? P.danger : well, 1.5f);
}

// K-499 (#93 item 6): the output meter's level as a number: the louder side's peak hold in dB with one
// decimal, as the Tracker's OUT box ("0.0", "-12.4"; a plain dash in silence), red past full scale.
std::string levelText(const LevelMeter& m) {
  const float hd = std::max(m.holdDb(0), m.holdDb(1));
  if (hd <= LevelMeter::kFloorDb) return "-";
  char b[16];
  std::snprintf(b, sizeof b, "%.1f", static_cast<double>(std::clamp(hd, -99.9f, 99.9f)));
  return b;
}
ImU32 levelColour(const LevelMeter& m) {
  const auto& P = pal();
  const float hd = std::max(m.holdDb(0), m.holdDb(1));
  return hd > 0.0f ? P.danger : hd > LevelMeter::kFloorDb ? P.text : P.textFaint;
}
// K-499: the chord readout's text this frame (core/BarChord.h).
const std::string& barChord(App& a) {
  static std::string text = "-";
  static int frame = -1;
  if (frame == ImGui::GetFrameCount()) return text;
  frame = ImGui::GetFrameCount();
  barchord::Input in;
  for (const auto& [pitch, n] : a.heldKeys)
    if (n > 0) in.held.push_back(pitch);
  in.playing = a.engine.playing();
  in.songTime = a.engine.mode() != PlayMode::Pattern;
  in.pattern = a.curPattern;
  in.at = static_cast<Tick>(std::max(0.0, a.engine.position()));
  text = barchord::readout(a.doc.song(), in);
  return text;
}
// The readout's width: room for a long chord name ("Cmaj7/G#") in the face it is drawn in.
float barChordWidth(ImFont* f, float fs) { return std::ceil(f->CalcTextSizeA(fs, 1e9f, 0, "Cmaj7/G#").x) + 8.0f; }

void patternList(App& a) {
  const Song& s = a.doc.song();
  bool first = true;
  for (const auto& p : s.patterns) {
    const ObjectId pid = p.id;
    const Rgb color = p.color;
    const std::string name = p.name;
    ImGui::PushID(static_cast<int>(pid));
    ImVec2 q = ImGui::GetCursorScreenPos();
    float h = ImGui::GetTextLineHeight();
    if (ImGui::Selectable("##pat", pid == a.curPattern, 0, ImVec2(std::max(160.0f, ImGui::GetContentRegionAvail().x), 0)))
      a.selectPattern(pid);
    if (first) devNoteRect("patrow0"), first = false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(q.x + 2, q.y + 2), ImVec2(q.x + 6, q.y + h - 2), theme::rgb(color), 2);
    dl->AddText(ImVec2(q.x + 14, q.y), pal().text, name.c_str());
    const uint64_t rev = a.doc.revision();
    if (ImGui::BeginPopupContextItem("##patrowctx")) {
      patternContextMenu(a, pid);
      ImGui::EndPopup();
    }
    ImGui::PopID();
    if (a.doc.revision() != rev) break;
  }
}

}  // namespace

// ------------------------------------------------------------ top bar ----

namespace {
struct DevRect {
  const char* name;
  ImVec2 a, b;
  int frame = -1;
};
DevRect gDevRects[] = {{"play", {}, {}}, {"stop", {}, {}}, {"rec", {}, {}}, {"metro", {}, {}}, {"brsearch", {}, {}}, {"brclear", {}, {}}, {"chroute", {}, {}}, {"chroutefree", {}, {}}, {"ceroutefree", {}, {}}, {"chroutelist", {}, {}},
                     // 0.7.8: the Audio clip window's mixer track box (ChannelRoute.h box), its first item and first tracks
                     {"ceroute", {}, {}}, {"ceroutelist", {}, {}}, {"ceroutetrack0", {}, {}}, {"ceroutetrack1", {}, {}}, {"ceroutetrack2", {}, {}}, {"ceroutetrack3", {}, {}}, {"ceview", {}, {}}, {"ceviewmain", {}, {}}, {"ceviewadvanced", {}, {}}, {"cemaincuts", {}, {}}, {"cemaincutby", {}, {}}, {"tempoint", {}, {}}, {"tempofrac", {}, {}}, {"tempoval", {}, {}}, {"tempotype", {}, {}}, {"loupedrag", {}, {}}, {"taptempo", {}, {}}, {"tapmenu", {}, {}}, {"tapmenutap", {}, {}}, {"menutools", {}, {}}, {"menufile", {}, {}}, {"bar_transport", {}, {}}, {"bar_tempo", {}, {}}, {"bar_pos", {}, {}}, {"bar_pattern", {}, {}}, {"bar_master", {}, {}}, {"bar_monitor", {}, {}}, {"bar_windows", {}, {}}, {"bar_more", {}, {}}, {"prstamp", {}, {}}, {"prstamplbl", {}, {}}, {"prstampchip", {}, {}}, {"brcollapse", {}, {}}, {"capture", {}, {}}, {"sessrec", {}, {}}, {"drawmode", {}, {}}, {"devswap", {}, {}}, {"devsave", {}, {}}, {"brchip", {}, {}}, {"devfold", {}, {}}, {"devwindow", {}, {}}, {"ptabsrc", {}, {}}, {"ptabdst", {}, {}}, {"follow", {}, {}}, {"loop", {}, {}},
                     {"locstepdn", {}, {}}, {"grparm", {}, {}}, {"compchip", {}, {}}, {"compseg0", {}, {}},  // K-358: the Location stepper's down arrow, the group arm, the comp chip
                     // K-337: the browser tab strip, its menus and the Clips / Smooth places
                     {"braddtab", {}, {}}, {"braddfolder", {}, {}}, {"brfilemenu", {}, {}}, {"brtabmrename", {}, {}}, {"brtabmclose", {}, {}}, {"brtabname", {}, {}},
                     {"brtab0", {}, {}}, {"brtab1", {}, {}}, {"brtab2", {}, {}}, {"brtab3", {}, {}}, {"brtab4", {}, {}}, {"brtab5", {}, {}},
                     {"brtab6", {}, {}}, {"brtab7", {}, {}}, {"brplace0", {}, {}}, {"brplace1", {}, {}}, {"brplace2", {}, {}},
                     {"brreopenall", {}, {}}, {"brreopenproject", {}, {}}, {"brreopenplugins", {}, {}}, {"brreopensounds", {}, {}},
                     {"brreopenstarred", {}, {}}, {"mixmenu", {}, {}}, {"mixmenu.view", {}, {}}, {"mixsplit", {}, {}}, {"mixinsp", {}, {}}, {"mixstrips", {}, {}}, {"mixinspector", {}, {}}, {"mixfold.effects", {}, {}}, {"mixfold.sends", {}, {}}, {"mixfold.strip", {}, {}}, {"mixfold.eq", {}, {}}, {"racknamesplit", {}, {}}, {"mixfoldsum.eq", {}, {}}, {"insp.monlabel", {}, {}}, {"insp.monfield", {}, {}}, {"insp.trimlabel", {}, {}}, {"insp.trimfield", {}, {}}, {"insp.sendlabel", {}, {}}, {"insp.sendfield", {}, {}}, {"insp.latlabel", {}, {}}, {"insp.latfield", {}, {}},
                     // hidden browser folders and mixer strips
                     {"brhidefolder", {}, {}}, {"brshowfolder", {}, {}}, {"brshowhidden", {}, {}}, {"mixhidden", {}, {}}, {"mixshowall", {}, {}}, {"clipshiddenstrip", {}, {}},
                     {"trkmixhidden", {}, {}}, {"fxslotempty", {}, {}},
                     // K-542 option A: the mixer power switches (a strip's beside S, an effect slot's beside its bar)
                     {"mixpower", {}, {}}, {"mixsolo", {}, {}}, {"slotpower", {}, {}}, {"slotbarrow", {}, {}},
                     {"clipsviewtoggle", {}, {}},  // c080-clips-arr: Clips' view toggle
                     {"rackmix0", {}, {}}, {"rackmix1", {}, {}}, {"rackmix2", {}, {}}, {"rackmix3", {}, {}},  // GitHub #93: the rack's first mixer track numbers
                     {"sb_mix", {}, {}}, {"sb_dev", {}, {}}, {"sb_clip", {}, {}},  // 0.7.8: the Clips status bar's band buttons
                     // 0.7.8: the Clips control bar's meter, metronome menu arrow and launch grid
                     {"clipssig", {}, {}}, {"clipsmetroarrow", {}, {}}, {"clipsquant", {}, {}},
                     // Smooth's control bar: the pane and panel buttons (sdlat lb_lists ...)
                     {"lb_lib", {}, {}}, {"lb_ins", {}, {}}, {"lb_ed", {}, {}}, {"lb_sm", {}, {}}, {"lb_mx", {}, {}},
                     {"lb_lists", {}, {}}, {"lb_notes", {}, {}}, {"lb_browser", {}, {}},
                     // K-428: pattern context menu targets
                     {"patbtn", {}, {}}, {"patrow0", {}, {}}, {"patmenurename", {}, {}}, {"brpat0", {}, {}}, {"plsrc", {}, {}}, {"trpat0", {}, {}},
                     // K-445: Show in Finder / Files in a browser menu; Seltmann's LOOP and MIDI drag chips
                     {"brreveal", {}, {}}, {"selloop", {}, {}}, {"selmidi", {}, {}}, {"smlibpatch", {}, {}},
                     // K-452: Smooth's display and bar, Clips' Main title, the bars' groups and the status bars
                     {"bar_display", {}, {}}, {"logic_bar", {}, {}}, {"clipsmaintitle", {}, {}}, {"bar_group0", {}, {}}, {"bar_group1", {}, {}},
                     {"bar_group2", {}, {}}, {"bar_group3", {}, {}}, {"bar_group4", {}, {}}, {"bar_group5", {}, {}}, {"bar_group6", {}, {}},
                     {"bar_group7", {}, {}}, {"bar_mark", {}, {}}, {"statusbar", {}, {}}, {"clipsview", {}, {}}, {"clipstempo", {}, {}},
                     {"clipspos", {}, {}}, {"browsertoggle", {}, {}}, {"sb_info", {}, {}},
                     {"betabadge", {}, {}},  // the Beta tag of Clips and Smooth (menu row, else Smooth's bar or Clips' status bar)
                     // c080: Smooth's channel card (its drawing left with K-534 D1; the names go with the Smooth bar)
                     {"cardown", {}, {}}, {"carddest", {}, {}}, {"cardmenu", {}, {}}, {"cardlevel", {}, {}}, {"cardpan", {}, {}}, {"cardmute", {}, {}},
                     {"cardsolo", {}, {}}, {"cardrec", {}, {}}, {"cardinst", {}, {}}, {"cardfx0", {}, {}}, {"cardfx1", {}, {}}, {"cardfx2", {}, {}},
                     {"cardsend0", {}, {}}, {"cardsend1", {}, {}}, {"cardsendadd", {}, {}}, {"cardout", {}, {}}, {"cardgroup", {}, {}}, {"cardauto", {}, {}},
                     // K-525: the mixer strips' slot lists (box, scroll bar) by mixer index, and the Clips band's Out panel
                     {"slotbox0", {}, {}}, {"slotbox1", {}, {}}, {"slotbox2", {}, {}}, {"slotbar0", {}, {}}, {"slotbar1", {}, {}}, {"slotbar2", {}, {}}, {"clipsout", {}, {}}};
float gMetroMirror = 1.0f;
bool gClipsMetroLeft = false;  // (dev: the Clips metronome's left circle is the filled one: an odd beat while playing)
bool gClipsMetroMenu = false;  // (dev: its menu is open)
double gMetroBeat = 0;  // (dev: the song position, in beats, the glyph's pose was drawn for)
bool gMetroTicking = false;  // (dev: ... whether it ticked then, and from which beat)
double gMetroAnchor = 0;
float gDevFitWidth = 0;  // K-132: dev, the width the bar fits its groups into (0 = the window's)
void noteRectAt(const char* name, ImVec2 a, ImVec2 b) {
  for (DevRect& r : gDevRects)
    if (std::strcmp(r.name, name) == 0) r.a = a, r.b = b, r.frame = ImGui::GetFrameCount();
}
void noteRect(const char* name) { noteRectAt(name, ImGui::GetItemRectMin(), ImGui::GetItemRectMax()); }  // the last item's rectangle
std::map<std::string, std::pair<bool, int>> gBarLit;  // (dev) Smooth's pane buttons: lit, frame drawn
// (dev) The bar's readouts that change on their own while the song plays (the song position, the
// metronome's beat, the processing load), where drawn last frame: a check comparing frames tells
// them from a part that flashes (topbar_flicker_app).
struct DevCounter {
  std::string what;
  ImVec2 a, b;
  int frame;
};
std::vector<DevCounter> gDevCounters;
void noteCounter(const char* what, ImVec2 a, ImVec2 b) {
  const int f = ImGui::GetFrameCount();
  gDevCounters.erase(std::remove_if(gDevCounters.begin(), gDevCounters.end(), [&](const DevCounter& c) { return c.frame < f - 1 || c.what == what; }),
                     gDevCounters.end());
  gDevCounters.push_back({what, a, b, f});
}
}  // namespace

void devNoteRect(const char* name) { noteRect(name); }
std::string devBarChord(App& a) { return barChord(a); }
std::string devBarCounters() {
  std::string s;
  const ImVec2 o = ImGui::GetMainViewport()->Pos;
  char buf[160];
  for (const DevCounter& c : gDevCounters)
    if (c.frame >= ImGui::GetFrameCount() - 1) {
      std::snprintf(buf, sizeof buf, "%s%s %.0f %.0f %.0f %.0f", s.empty() ? "" : "; ", c.what.c_str(), static_cast<double>(c.a.x - o.x), static_cast<double>(c.a.y - o.y),
                    static_cast<double>(c.b.x - o.x), static_cast<double>(c.b.y - o.y));
      s += buf;
    }
  return s;
}
std::string devBarLit() {
  std::string s;
  for (const auto& [id, v] : gBarLit)
    if (v.second >= ImGui::GetFrameCount() - 1) s += (s.empty() ? "" : " ") + id + "=" + (v.first ? "1" : "0");
  return s;
}
void devNoteRectAt(const char* name, float x0, float y0, float x1, float y1) { noteRectAt(name, ImVec2(x0, y0), ImVec2(x1, y1)); }
void devTopBarFitWidth(float w) { gDevFitWidth = std::max(0.0f, w); }
// K-48 review shots (dev): what the monitor shows, not what the engine measures: a CPU reading in % (< 0: none,
// the real one) and an output peak in dB fed to the bar's meter each frame (NaN: none, the master's)
float gDevCpuPct = -1.0f, gDevOutDb = std::numeric_limits<float>::quiet_NaN();
void devTopBarMonitor(float cpuPct, float outDb) { gDevCpuPct = cpuPct, gDevOutDb = outDb; }
bool topBarButtonRect(const char* name, float& x0, float& y0, float& x1, float& y1) {
  for (const DevRect& r : gDevRects)
    if (std::strcmp(r.name, name) == 0 && r.frame >= ImGui::GetFrameCount() - 1) {
      x0 = r.a.x, y0 = r.a.y, x1 = r.b.x, y1 = r.b.y;
      return true;
    }
  return false;
}
float topBarMetronomeMirror() { return gMetroMirror; }
double topBarMetronomeBeat() { return gMetroBeat; }
void clipsMetronomeState(bool* leftLit, bool* menuOpen) {
  if (leftLit) *leftLit = gClipsMetroLeft;
  if (menuOpen) *menuOpen = gClipsMetroMenu;
}
bool topBarMetronomeTicking(double* anchorBeat) {
  if (anchorBeat) *anchorBeat = gMetroAnchor;
  return gMetroTicking;
}

// K-452: a Smooth or Clips bar control says what it does in a tooltip after the hover delay, as Studio's
// icon buttons do (ui::IconButton), as well as on the hint line.
static void barTip(const char* text) {
  ui::Hint(text);
  ui::Tooltip(text);
}
static float drawTrackerMenuRow(App& a);

// K-256: a pinned command's button on a bar: its glyph (or its name) on a flat face; a click runs it, a
// right-click opens its menu (name or icon, where it shows, order, unpin).
static bool pinButton(App& a, ImDrawList* dl, const toolbar::Pin& pn, ImVec2 p, ImVec2 size) {
  const auto& P = pal();
  const std::string label = toolbarui::pinLabel(pn);
  ImGui::SetCursorScreenPos(p);
  const bool click = ImGui::InvisibleButton("##pin", size);
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  if (held || hov) dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), held ? P.surface700 : P.surface800, theme::radius());
  if (pn.icon) {
    ui::drawIcon(dl, toolbarui::pinIcon(pn), ImVec2(p.x + size.x * 0.5f, p.y + size.y * 0.5f), 16, hov ? P.text : P.textDim);
  } else {
    const float fs = ImGui::GetFontSize();
    theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(p.x + 9, std::round(p.y + (size.y - fs) * 0.5f)), size.x - 18, hov ? P.text : P.textDim, label.c_str());
  }
  if (hov) ImGui::SetTooltip("%s", label.c_str());
  if (click) toolbarui::runPin(a, pn);
  if (ImGui::BeginPopupContextItem("##pinmenu")) {
    toolbarui::pinMenu(a, pn);
    ImGui::EndPopup();
  }
  return click;
}

// K-256: a right-click on an empty bit of a bar (between `y0` and `y1`, no control under the pointer) opens
// the bar list, in every layout; the list draws inside the bar's window.
static void barListOnEmpty(App& a, float y0, float y1) {
  const ImVec2 mp = ImGui::GetIO().MousePos;
  const bool onBar = mp.y >= y0 && mp.y < y1 && ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered();
  if ((onBar && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) || devMenuTake("Customise")) toolbarui::openBarList(a);
  toolbarui::drawBarList(a);
}

float drawTopBar(App& a) {
  if (layoutui::active() == layout::Preset::Tracker && layoutui::shellBuilt(a, layout::Preset::Tracker)) return drawTrackerMenuRow(a);  // K-106
  const auto& P = pal();
  ImGuiViewport* vp = ImGui::GetMainViewport();
  const float h = theme::kTopBarH;
  ImGui::SetNextWindowPos(vp->WorkPos);
  ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x, h));
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  theme::devNote("topbar", P.chrome);  // K-177 dev: the top bar background
  ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::vec(P.chrome));
  ImGui::Begin("##topbar", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                   ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(4);  // popups opened from the bar use the normal style
  std::optional<gsf::live::Scope> gsfTop;  // K-482 H1: topBar/…
  gsfTop.emplace("topBar");
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const Song& s = a.doc.song();
  const ImVec2 wp = ImGui::GetWindowPos();
  const float W = ImGui::GetWindowWidth();
  const float panelTop = wp.y + std::floor((h - kPanelH) * 0.5f);
  const float btnTop = panelTop + (kPanelH - kBtn) * 0.5f;
  dl->AddLine(ImVec2(wp.x, wp.y + h - 1), ImVec2(wp.x + W, wp.y + h - 1), P.line);

  // ---- group widths (full, or compact when the full bar does not fit) ----
  const menustyle::Menu* program = nullptr;
  const std::vector<const menustyle::Menu*> kMenus = barMenus(a, &program);
  const size_t kMenuCount = kMenus.size();
  std::vector<float> menuW(kMenuCount, 0.0f);
  float menusTotal = 0;
  float segW = 50.0f, tempoW = 84.0f, posW = 118.0f, patW = 150.0f;
  float wTransport = 0, wTempo = 0, wPos = 0, wPattern = 0;
  const float wMaster = kPanelPad * 2 + 26 + kInner + 26 + theme::kS2 + kBtn * 2 + kInner;
  float wMonitor = kPanelPad * 2 + 96.0f;
  float breathing = theme::kS6;  // room between the left and right clusters
  const float wWindows = kPanelPad * 2 + kBtn * 5 + kInner * 4;
  const float wMark = kBtn;
  const float wMore = kBtn;
  // K-112: menus in the system menu bar (macOS, a Linux global menu) leave the top bar.
  const bool sysMenus = sysmenu::active();
  auto measure = [&](bool compact) {
    menusTotal = 0;
    const float pad = compact ? kMenuPadXCompact : kMenuPadX;
    for (size_t i = 0; i < kMenuCount && !sysMenus; ++i) {
      menuW[i] = std::ceil(ImGui::CalcTextSize(i18n::tr(kMenus[i]->name)).x + pad * 2);
      menusTotal += menuW[i];
    }
    segW = compact ? 40.0f : 46.0f;
    tempoW = compact ? 72.0f : 84.0f;
    posW = compact ? 104.0f : 118.0f;
    patW = compact ? 120.0f : 150.0f;
    wTransport = kPanelPad * 2 + (segW * 3 + 4) + theme::kS2 + kBtn * 3 + kInner * 2;
    wTempo = kPanelPad * 2 + tempoW + kInner + kBtn;  // the display and the tap button
    wPos = posW + kInner;  // joins the tempo panel
    wPattern = kPanelPad * 2 + patW + kInner + kBtn;
  };

  // ---- fit: compact sizes first, then hide the lowest priority groups ----
  // K-256: the bar model says which groups are on (Settings > Layouts, the bar list) and their order in
  // each side; the pinned commands are a group of their own.
  enum G { Menus, Transport, Tempo, Pos, Pat, Master, Monitor, Windows, Pins, Capture, Count };
  static const char* const kPartOf[Count] = {"menus", "transport", "tempo", "position", "pattern", "master", "monitor", "windows", toolbar::kPins, "capture"};
  const toolbar::Bar& bar = toolbarui::model(a).bar;
  const std::vector<toolbar::Pin> pins = toolbarui::barPins(a);
  // K-499: the monitor's level in dB, in a column of its own at the panel's right (a fixed width: the figure
  // never moves the meter), the meter and the load bar ending before it. The panel keeps its width (the bar
  // fits a window as before). Measured only when shown (the bar as designed stays as it was to the pixel).
  const toolbar::Part* monPart = toolbar::find(bar, "monitor");
  const bool monNumber = monPart && monPart->number;
  const float monNumW = monNumber ? std::ceil(a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, "-00.0").x) + 8.0f : 30.0f;
  bool show[Count], off[Count];
  for (int g = 0; g < Count; ++g) show[g] = toolbar::shown(bar, kPartOf[g]), off[g] = !show[g];
  if (pins.empty()) show[Pins] = false, off[Pins] = true;  // nothing pinned: the group draws nothing
  if (off[Tempo]) show[Pos] = false;                        // the position shares the tempo's panel
  auto pinW = [&](const toolbar::Pin& pn) {
    return pn.icon ? kBtn : std::ceil(ImGui::CalcTextSize(toolbarui::pinLabel(pn).c_str()).x) + 18;
  };
  // K-479: Capture what I just played: one button and, on hover, the chevron to its options.
  const float kCapChevron = 12.0f;
  const float wCapture = kPanelPad * 2 + kBtn + kCapChevron;
  // K-48 tighter still: Capture standing right after the transport on the left joins the transport's panel (its
  // button and chevron after Record, the panel's padding shared): its own padding and the gap between leave.
  // Its button touches Record (0 px): with the transport's buttons it reads as one segmented group, as K-544's crowd
  // rule wants (controls either touching, a joined segment, or a group gap apart; kInner's 2 px is neither).
  const float wCapJoined = kBtn + kCapChevron;
  bool capAdjacent = false;
  {
    bool afterTransport = false;
    for (const toolbar::Part* part : toolbar::sectionParts(layout::Preset::Studio, bar, "left")) {
      if (!part->shown) continue;
      if (afterTransport) {
        capAdjacent = part->id == kPartOf[Capture];
        break;
      }
      afterTransport = part->id == kPartOf[Transport];
    }
  }
  bool capJoined = false;
  float wPins = 0;
  for (const toolbar::Pin& pn : pins) wPins += pinW(pn) + kInner;
  if (!pins.empty()) wPins += kPanelPad * 2 - kInner;
  float widths[Count] = {};
  auto setWidths = [&]() {
    const float w[Count] = {sysMenus ? 0.0f : menusTotal + theme::kS2, wTransport, wTempo, wPos, wPattern, wMaster, wMonitor, wWindows, wPins,
                            capJoined ? wCapJoined : wCapture};
    std::copy(w, w + Count, widths);
  };
  auto squeezed = [&](int g) { return !show[g] && !off[g]; };  // left the bar for want of room (in More)
  // K-499 (#93 item 6): the parts a person added: spaces (each widens the gap it stands in by
  // toolbar::kSpaceW), the flexible space (the parts after it go to the far end of the free room) and the
  // chord readout (a panel as the others, the first to leave a narrow window).
  const bool chordOff = !toolbar::shown(bar, toolbar::kChord);
  bool chordOn = !chordOff;
  // (measured only when it is on the bar: measuring rasterises the face's glyphs, and the bar as designed
  // stays as it was to the pixel)
  const float wChord = chordOff ? 0.0f : kPanelPad * 2 + barChordWidth(a.fontMonoBold, theme::kFontBody);
  float spacesW = 0;
  for (const toolbar::Part& part : bar.parts)
    if (part.shown && toolbar::baseId(part.id) == toolbar::kSpace) spacesW += toolbar::kSpaceW;
  measure(false);
  setWidths();
  auto required = [&]() {
    float r = kPad * 2 + wMark + (collabui::active(a) && W > 900 ? collabui::topBarWidth(a, kPanelH) : 0.0f);
    r += spacesW + (chordOn ? wChord + kGap : 0.0f);
    int n = 0;
    for (int g = 0; g < Count; ++g)
      if (show[g]) {
        r += widths[g];
        if (g != Pos && !(g == Capture && capJoined)) ++n;  // (a joined Capture is inside the transport's panel: no gap)
      }
    bool anyHidden = !chordOn && !chordOff;
    for (int g = 0; g < Count; ++g) anyHidden = anyHidden || squeezed(g);
    r += n * kGap + breathing;  // gaps + breathing room between the left and right clusters
    if (anyHidden) r += wMore + kGap;
    return r;
  };
  const float fitW = gDevFitWidth > 0 ? std::min(W, gDevFitWidth) : W;  // K-132: dev override (tests)
  if (required() > fitW) {
    measure(true);
    setWidths();
  }
  if (required() > fitW) {  // K-48: tighter still before any group has to go
    // (K-479 put Capture on the bar: these keep the output meter on it at 1440 and the pattern picker at 960)
    breathing = kGap;
    segW = 38.0f, posW = 96.0f, patW = 96.0f;
    wTransport = kPanelPad * 2 + (segW * 3 + 4) + theme::kS2 + kBtn * 3 + kInner * 2;
    wPos = posW + kInner;
    wPattern = kPanelPad * 2 + patW + kInner + kBtn;
    wMonitor = kPanelPad * 2 + 80.0f;  // (the load bar keeps 16 px beside the labels and the figure)
    capJoined = capAdjacent && show[Transport] && show[Capture];
    setWidths();
  }
  // Menus stay visible as long as possible (a right click on the mark opens them too). K-256: the model's
  // leave order (the pins first, then the output meter, the master controls, the window buttons, the
  // position, the pattern picker, the menus, the tempo); a group marked always shown stays.
  for (const std::vector<std::string>& level : toolbar::leaveOrder(layout::Preset::Studio, bar))
    for (const std::string& id : level) {
      if (id == toolbar::kChord && required() > fitW) chordOn = false;  // K-499
      for (int g = 0; g < Count; ++g)
        if (id == kPartOf[g] && required() > fitW) show[g] = false;
    }
  if (!show[Tempo]) show[Pos] = false;
  bool overflow = !chordOn && !chordOff;
  for (int g = 0; g < Count; ++g) overflow = overflow || squeezed(g);

  // ---- left cluster: mark + menus ----
  float x = wp.x + kPad;
  {
    ImGui::SetCursorScreenPos(ImVec2(x, btnTop));
    ImGui::InvisibleButton("##mark", ImVec2(kBtn, kBtn));
    gsf::live::item("home");  // K-482 H1
    bool mh = ImGui::IsItemHovered() || ImGui::IsPopupOpen("##mainmenu");
    // Mark as the home button (guide §08 B: 28 px, hover 0.8 opacity). J-141: a click shows the
    // welcome launcher (the project stays open behind it); a right click opens the main menu.
    theme::drawMark(dl, ImVec2(x, btnTop), kBtn, P.logo, P.chrome, mh ? 0.8f : 1.0f);
    ui::Hint("Recent projects and templates (right-click: main menu)");
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
      if (program) ImGui::OpenPopup("##programmenu");  // K-79: a style with a program menu opens it from the mark
      else a.home.showHome(a.now);
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##mainmenu");
    menuAt(ImVec2(x, wp.y + h - 2));
    if (ImGui::BeginPopup("##mainmenu")) {
      for (const menustyle::Menu* m : kMenus)
        if (ImGui::BeginMenu(i18n::tr(m->name))) {
          drawStyleMenu(a, *m);
          ImGui::EndMenu();
        }
      ImGui::EndPopup();
    }
    menuAt(ImVec2(x, wp.y + h - 2));
    if (program && ImGui::BeginPopup("##programmenu")) {
      drawStyleMenu(a, *program);
      ImGui::EndPopup();
    }
    x += kBtn + theme::kS2;
  }
  auto drawMenus = [&]() {
    if (sysMenus) return;
    static int openMenu = -1;
    bool anyOpen = false;
    for (size_t i = 0; i < kMenuCount; ++i) {
      std::string pid = std::string("##menu_") + kMenus[i]->name;
      ImVec2 bp(x, btnTop);
      ImGui::SetCursorScreenPos(bp);
      const bool wasOpen = ImGui::IsPopupOpen(pid.c_str());  // (its id is outside the PushID)
      ImGui::PushID(static_cast<int>(i));
      bool clicked = ImGui::InvisibleButton("##m", ImVec2(menuW[i], kBtn));
      gsf::live::itemAbs("menuBar/" + gsf::camel(kMenus[i]->name));  // K-482 H1: menuBar/file, …
      a11ytree::menuBarMenu(kMenus[i]->name, wasOpen);  // K-475 A6: its rows come from the menu tree
      if (std::strcmp(kMenus[i]->name, "Tools") == 0) noteRect("menutools");
      bool hov = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup);
      ImGui::PopID();
      bool isOpen = ImGui::IsPopupOpen(pid.c_str());
      if (clicked && !isOpen) ImGui::OpenPopup(pid.c_str());
      // Menu-bar behaviour: while one menu is open, hovering another switches to it.
      if (hov && openMenu >= 0 && openMenu != static_cast<int>(i) && !isOpen) ImGui::OpenPopup(pid.c_str());
      isOpen = ImGui::IsPopupOpen(pid.c_str());
      if (isOpen || hov)
        dl->AddRectFilled(bp, ImVec2(bp.x + menuW[i], bp.y + kBtn), isOpen ? P.surface800 : P.surface900, theme::radius());
      ImVec2 ts = ImGui::CalcTextSize(i18n::tr(kMenus[i]->name));
      dl->AddText(ImVec2(std::round(bp.x + (menuW[i] - ts.x) * 0.5f), std::round(bp.y + (kBtn - ts.y) * 0.5f)),
                  isOpen || hov ? P.text : P.textDim, i18n::tr(kMenus[i]->name));
      menuAt(ImVec2(bp.x, wp.y + h - 2));
      if (ImGui::BeginPopup(pid.c_str())) {
        anyOpen = true;
        openMenu = static_cast<int>(i);
        {
          gsf::live::MenuScope gsfMenu("menuBar/" + gsf::camel(kMenus[i]->name));  // K-482 H1: menuBar/file/save
          drawStyleMenu(a, *kMenus[i]);
        }
        ImGui::EndPopup();
      }
      x += menuW[i];
    }
    if (!anyOpen) openMenu = -1;
    x += theme::kS2;
  };

  // ---- transport ----
  auto drawTransport = [&]() {
    const float wJoin = capJoined && show[Capture] ? wCapJoined : 0.0f;  // the joined Capture's room after Record
    panel(dl, x, wTransport + wJoin, panelTop);
    noteRectAt("bar_transport", ImVec2(x, panelTop), ImVec2(x + wTransport + wJoin, panelTop + kPanelH));
    float cx = x + kPanelPad;
    ImGui::SetCursorScreenPos(ImVec2(cx, btnTop));
    int mode = a.engine.mode() == PlayMode::Song ? 1 : a.engine.mode() == PlayMode::Live ? 2 : 0;
    const char* labels[] = {C_("play mode", "PAT"), C_("play mode", "SONG"), C_("play mode", "LIVE")};  // the same letters in every language
    const char* hints[] = {keys::withKeys(i18n::N_("Pattern mode: play the selected pattern (%s)"), {keys::cmdKey("transport.songMode", "L")}), keys::withKeys(i18n::N_("Song mode: play the playlist arrangement (%s)"), {keys::cmdKey("transport.songMode", "L")}),
                           "Live mode: launch the clips of the playlist's live area by hand (playlist or pads)"};
    ImGui::PushFont(a.fontBold, theme::kFontCaption);
    if (ui::Segmented("mode", labels, 3, &mode, segW, kBtn, hints))
      a.engine.setMode(mode == 2 ? PlayMode::Live : mode == 1 ? PlayMode::Song : PlayMode::Pattern);
    ImGui::PopFont();
    if (ImGui::BeginPopupContextItem("##modemenu")) {
      actionLinkMenuItems(a, RemoteAction::SongMode);
      ImGui::EndPopup();
    }
    cx += segW * 3 + 4 + theme::kS2;
    bool playing = a.engine.playing();
    ImGui::SetCursorScreenPos(ImVec2(cx, btnTop));
    // J-91: the transport acts when the button goes down (a quick tap or a press that slides off still counts).
    // J-112: while a plugin plays on its own (transport stopped), Play stops it first; the tooltip says so.
    const std::string playTip = menuparity::playButtonHint(a);
    if (ui::IconButton("play", playing ? ui::Icon::Pause : ui::Icon::Play, playing, kBtn, playTip.empty() ? keys::withKeys(i18n::N_("Play / pause (%s)"), {keys::cmdKey("transport.play", "Space")}) : playTip.c_str(),
                       theme::rgb(theme::role::kPlay), theme::rgb(theme::role::kPlay, 0.8f), true))
      playing ? a.engine.pause() : (void)menuparity::playPressed(a);
    noteRect("play");
    if (ImGui::BeginPopupContextItem("##playmenu")) {
      actionLinkMenuItems(a, RemoteAction::PlayPause);
      ImGui::EndPopup();
    }
    if (a.engine.countingIn()) {  // count-in: the play button pulses
      ImVec2 c(cx + kBtn * 0.5f, btnTop + kBtn * 0.5f);
      float ph = static_cast<float>(std::fmod(a.now, 0.5) / 0.5);
      dl->AddCircle(c, kBtn * 0.5f + 2 + ph * 3, theme::withAlpha(P.accent, 1.0f - ph), 0, 1.5f);
    }
    cx += kBtn + kInner;
    ImGui::SetCursorScreenPos(ImVec2(cx, btnTop));
    menuparity::transportTick(a);  // J-27: where playback starts (stop can return there)
    if (ui::IconButton("stop", ui::Icon::Stop, false, kBtn,
                       "Stop and return to the set song position; press again (or double-click) to go back to the beginning and silence "
                       "everything (right-click: options)",
                       0, 0, true))
      menuparity::stopButtonPressed(a);
    noteRect("stop");
    if (ImGui::BeginPopupContextItem("##stopmenu")) {
      menuparity::stopMenuItems(a);
      ImGui::Separator();
      actionLinkMenuItems(a, RemoteAction::Stop);
      ImGui::EndPopup();
    }
    cx += kBtn + kInner;
    ImGui::SetCursorScreenPos(ImVec2(cx, btnTop));
    const bool recHit = ui::IconButton("rec", ui::Icon::Record, a.recordArmed || recsetupui::waitingBlink(a), kBtn,
                       "Record: notes, controller moves and armed mixer inputs (right-click: what to record, punch, count-in)", P.danger,
                       theme::withAlpha(P.danger, 0.7f), true);
    gsf::live::item("record");  // K-482 H1
    if (recHit) a.recordArmed = !a.recordArmed, recordcard::recordClicked(a, ImGui::GetIO().KeyShift);  // K-123: the card
    noteRect("rec");
    if (ImGui::BeginPopupContextItem("##recmenu")) {
      recordOptionsMenu(a);
      ImGui::EndPopup();
    }
    if (a.stepRecord || a.countInBars > 0) {  // small marks: step record (S) / count-in (bars)
      char tag[8];
      std::snprintf(tag, sizeof tag, "%s", a.stepRecord ? "S" : std::to_string(a.countInBars).c_str());
      dl->AddText(a.fontMonoBold, 9.0f, ImVec2(cx + kBtn - 7, btnTop - 1), P.danger, tag);
    }
    x += wTransport + kGap;
  };

  // ---- tempo + position (one panel) ----
  auto drawTempo = [&]() {
    float pw = wTempo + (show[Pos] ? wPos : 0);
    panel(dl, x, pw, panelTop);
    ImGui::SetCursorScreenPos(ImVec2(x + kPanelPad, btnTop));
    double tempo = s.tempo;
    // With tempo automation, show the tempo at the song position while it plays.
    static TempoMap map;
    static uint64_t mapRev = ~0ull;
    static const Song* mapSong = nullptr;
    if (mapRev != a.doc.revision() || mapSong != &s) {
      map.build(s);
      mapRev = a.doc.revision();
      mapSong = &s;
    }
    double liveTempo = 0;
    const bool modulated = isModulated(s, songParam(SongParam::Tempo)) && a.builder.modulatedValue(songParam(SongParam::Tempo), liveTempo);
    const bool automated = !map.constant() && a.engine.mode() == PlayMode::Song;
    if (modulated) tempo = liveTempo;
    else if (automated) tempo = map.bpmAt(a.engine.position());
    const double shown = tempo;
    bool tempoByReader = false;
    const bool tempoCh = tempoLcd(a, &tempo, tempoW, kBtn, false, &tempoByReader);
    gsf::live::item("tempo", songParam(SongParam::Tempo));  // K-482 H1
    if (tempoCh && !((automated || modulated) && tempo == shown)) a.doc.setParam(songParam(SongParam::Tempo), tempo, true);
    if (tempoByReader) a.doc.endGesture();  // K-475 A7: a screen reader's set or step is one undo step
    if (modulated) ui::Hint("Tempo is driven by an internal controller link; dragging changes the base tempo");
    else if (automated) ui::Hint("Tempo follows the tempo automation clip; dragging changes the base tempo");
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    ImGui::SetCursorScreenPos(ImVec2(x + kPanelPad + tempoW + kInner, btnTop));
    tapButton(a, kBtn);
    gsf::live::item("tap");
    noteRectAt("bar_tempo", ImVec2(x, panelTop), ImVec2(x + wTempo, panelTop + kPanelH));
    if (show[Pos]) {
      const std::string pos = menuparity::positionText(a, a.engine.position(), livelook::songOrigin(a));  // J-27: time formats
      ImVec2 p(x + kPanelPad + tempoW + kInner + kBtn + kInner, btnTop);
      ImGui::SetCursorScreenPos(p);
      noteRectAt("bar_pos", p, ImVec2(p.x + posW, p.y + kBtn));
      noteCounter("position", p, ImVec2(p.x + posW, p.y + kBtn));
      ImGui::InvisibleButton("##pos", ImVec2(posW, kBtn));
      gsf::live::item("position");
      if (ImGui::BeginPopupContextItem("##posmenu")) {
        menuparity::timeFormatMenu(a);
        ImGui::EndPopup();
      }
      ui::Lcd(dl, p, ImVec2(posW, kBtn), pos.c_str(), false, false);
      ui::Hint("Song position (right-click: bars and beats, minutes and seconds, or timecode)");
      ui::Tooltip("Song position (right-click for the time format)");
    }
    x += pw + kGap;
  };

  // ---- pattern selector ----
  auto drawPattern = [&]() {
    panel(dl, x, wPattern, panelTop);
    noteRectAt("bar_pattern", ImVec2(x, panelTop), ImVec2(x + wPattern, panelTop + kPanelH));
    const Pattern* cur = s.pattern(a.curPattern);
    const ObjectId curId = cur ? cur->id : kNoId;
    ImVec2 p(x + kPanelPad, btnTop);
    ImGui::SetCursorScreenPos(p);
    ImGui::InvisibleButton("##patbtn", ImVec2(patW, kBtn));
    gsf::live::item("pattern");
    noteRect("patbtn");
    bool hov = ImGui::IsItemHovered(), open = ImGui::IsPopupOpen("##patpop") || ImGui::IsPopupOpen("##patctx");
    if (ImGui::IsItemClicked()) ImGui::OpenPopup("##patpop");
    // Mouse wheel steps through patterns (like FL's pattern spinner).
    if (hov && ImGui::GetIO().MouseWheel != 0 && !s.patterns.empty()) {
      int pi = gl::clampSafe(s.patternIndex(a.curPattern) - static_cast<int>(ImGui::GetIO().MouseWheel), 0,
                          static_cast<int>(s.patterns.size()) - 1);
      a.selectPattern(s.patterns[static_cast<size_t>(pi)].id);
    }
    dl->AddRectFilled(p, ImVec2(p.x + patW, p.y + kBtn), open ? P.surface700 : hov ? P.surface800 : P.surface950, theme::radius());
    dl->AddRect(p, ImVec2(p.x + patW, p.y + kBtn), open ? P.accent : P.line, theme::radius());
    if (cur) dl->AddRectFilled(ImVec2(p.x + 8, p.y + 8), ImVec2(p.x + 12, p.y + kBtn - 8), theme::rgb(cur->color), 2);
    theme::textEllipsis(dl, a.fontRegular, theme::kFontBody, ImVec2(p.x + 20, std::round(p.y + (kBtn - theme::kFontBody) * 0.5f)),
                        patW - 20 - 24, P.text, cur ? cur->name.c_str() : "No pattern");
    ui::drawIcon(dl, ui::Icon::ChevronDown, ImVec2(p.x + patW - 13, p.y + kBtn * 0.5f), 12, P.textDim);
    ui::Hint("Selected pattern: click to choose, scroll to step, right-click: rename & options (edited by the channel rack and piano roll)");
    if (curId != kNoId && ImGui::BeginPopupContextItem("##patctx")) {
      patternContextMenu(a, curId);
      ImGui::EndPopup();
    }
    ImGui::SetNextWindowPos(ImVec2(p.x, wp.y + h - 2));
    ImGui::SetNextWindowSizeConstraints(ImVec2(patW, 0), ImVec2(320, 420));
    if (ImGui::BeginPopup("##patpop")) {
      patternList(a);
      ImGui::EndPopup();
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x + patW + kInner, btnTop));
    const bool newPat = ui::IconButton("newpat", ui::Icon::Plus, false, kBtn, "New pattern (F4)");
    gsf::live::item("newPattern");
    if (newPat) {
      ObjectId id = a.doc.addPattern(ops::nextPatternName(s));
      if (id) a.selectPattern(id);
    }
    x += wPattern + kGap;
  };

  // ---- K-479: Capture what I just played (one panel): a faint glyph at rest, the text colour and a 4 px accent dot
  // when something new was played; a click captures the last phrase, a right click or the chevron beside it (quiet
  // until hovered) opens its options ----
  auto drawCapture = [&]() {
    // joined: inside the transport's panel (laid right after it), its button touching Record
    if (!capJoined) panel(dl, x, wCapture, panelTop);
    noteRectAt("bar_capture", ImVec2(x, panelTop), ImVec2(x + (capJoined ? wCapJoined : wCapture), panelTop + kPanelH));
    const bool fresh = capture::hasNew(a);
    const bool loading = a.projectLoadBlocking();
    const ImVec2 b0(capJoined ? x - kPanelPad : x + kPanelPad, btnTop);
    ImGui::SetCursorScreenPos(b0);
    ImGui::BeginDisabled(loading);
    if (ui::IconButton("capture", ui::Icon::Download, false, kBtn, nullptr, 0, fresh ? P.text : P.textFaint)) capture::run(a);
    {  // K-573: what a capture would take is worked out while the pointer is on the button (its name says it without)
      const std::string tip = capture::buttonHint(a, ui::HintHovered());
      ui::Hint(tip);
      ui::Tooltip(tip.c_str());
    }
    ImGui::EndDisabled();
    gsf::live::item("capture");
    noteRect("capture");
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##capturepop");
    if (fresh) dl->AddCircleFilled(ImVec2(b0.x + kBtn - 5.0f, b0.y + 5.0f), 2.0f, P.accent);
    const ImVec2 c0(b0.x + kBtn, btnTop);
    ImGui::SetCursorScreenPos(c0);
    ImGui::InvisibleButton("##capturemore", ImVec2(kCapChevron, kBtn));
    gsf::live::item("captureOptions");  // K-482 H1
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Capture options"));  // K-475 A8
    const bool chevHover = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked()) ImGui::OpenPopup("##capturepop");
    if (chevHover) ui::Hint("Capture's options: what to take, the tempo it was played at, how long to keep");
    noteRect("capturemore");
    // (always drawn, quiet at rest: the panel reads as one button with its options beside it, and never shifts)
    const bool popOpen = ImGui::IsPopupOpen("##capturepop");
    ui::drawIcon(dl, ui::Icon::ChevronDown, ImVec2(c0.x + kCapChevron * 0.5f, btnTop + kBtn * 0.5f), 9,
                 chevHover || popOpen ? P.text : hovered ? P.textDim : P.textFaint);
    ImGui::SetNextWindowPos(ImVec2(x, panelTop + kPanelH + 2));
    if (ImGui::BeginPopup("##capturepop")) {
      capture::popover(a);
      ImGui::EndPopup();
    }
    x += (capJoined ? wCapJoined : wCapture) + kGap;
  };

  // ---- K-256: the pinned commands (one panel) ----
  auto drawPins = [&]() {
    panel(dl, x, wPins, panelTop);
    noteRectAt("bar_pins", ImVec2(x, panelTop), ImVec2(x + wPins, panelTop + kPanelH));
    float cx = x + kPanelPad;
    for (size_t k = 0; k < pins.size(); ++k) {
      const float w = pinW(pins[k]);
      ImGui::PushID(static_cast<int>(k));
      pinButton(a, dl, pins[k], ImVec2(cx, btnTop), ImVec2(w, kBtn));
      ImGui::PopID();
      cx += w + kInner;
    }
    x += wPins + kGap;
  };

  // ---- right cluster (right-aligned): master · monitor · windows · overflow ----
  float rx = wp.x + W - kPad;
  if (collabui::active(a) && W > 900) rx = collabui::topBar(a, dl, rx, panelTop, kPanelH);  // J-111: collaborators
  if (overflow) {
    rx -= wMore;
    ImGui::SetCursorScreenPos(ImVec2(rx, btnTop));
    if (ui::IconButton("more", ui::Icon::More, ImGui::IsPopupOpen("##overflow"), kBtn, "More controls"))
      ImGui::OpenPopup("##overflow");
    noteRect("bar_more");
    rx -= kGap;
  }
  auto drawWindows = [&]() {
    rx -= wWindows;
    panel(dl, rx, wWindows, panelTop);
    noteRectAt("bar_windows", ImVec2(rx, panelTop), ImVec2(rx + wWindows, panelTop + kPanelH));
    struct Wn { const char* id; ui::Icon icon; bool* flag; const char* cmd; const char* name; };
    const Wn wins[] = {{"w_pl", ui::Icon::Playlist, &a.showPlaylist, "view.playlist", i18n::N_("Playlist")},
                       {"w_cr", ui::Icon::Rack, &a.showRack, "view.channelRack", i18n::N_("Channel rack")},
                       {"w_pr", ui::Icon::Piano, &a.showPiano, "view.pianoRoll", i18n::N_("Piano roll")},
                       {"w_mx", ui::Icon::Mixer, &a.showMixer, "view.mixer", i18n::N_("Mixer")},
                       {"w_br", ui::Icon::Browser, &a.showBrowser, "view.browser", i18n::N_("Browser")}};
    float cx = rx + kPanelPad;
    for (const auto& w : wins) {
      ImGui::SetCursorScreenPos(ImVec2(cx, btnTop));
      // J-55: the hint names the current shortcut (Settings > Shortcuts may have changed it).
      const char* key = keys::label(w.cmd);
      const std::string hint = std::string(i18n::tr(w.name)) + (key ? std::string(" (") + key + ")" : std::string());
      const bool winHit = ui::ToggleIcon(w.id, w.icon, *w.flag, kBtn, hint.c_str());
      gsf::live::item(("window[#window:" + gsf::windowPath(w.name) + "]").c_str());  // K-482 H1: topBar/window[#window:mixer]
      if (winHit) {
        if (!*w.flag || !ui::bringTabForward(w.name)) {  // K-297: a tab hidden behind another comes forward
          *w.flag = !*w.flag;
          if (*w.flag) a.focusWindow = w.name;
        }
      }
      cx += kBtn + kInner;
    }
    rx -= kGap;
  };
  // J-143: the master bus peaks since the last frame (a take, read here only, once per frame,
  // whether the meter is on the bar, in the overflow popup or hidden).
  static LevelMeter out;
  out.update(a.engine.takeMasterPeakL(), a.engine.takeMasterPeakR(), ImGui::GetIO().DeltaTime);
  if (!std::isnan(gDevOutDb)) out.update(LevelMeter::toGain(gDevOutDb), LevelMeter::toGain(gDevOutDb - 1.5f), ImGui::GetIO().DeltaTime);  // (dev)
  // Two rows: OUT + stereo peak meter, CPU + load bar and percentage.
  auto monitor = [&](ImVec2 p, float w) {
    const float lf = theme::kFontLabel, labelW = 26.0f;
    const float rowH = 10.0f;
    dl->AddText(a.fontMono, lf, ImVec2(p.x, p.y), P.textFaint, "OUT");
    if (monNumber) {  // the meter ends where the load bar does; the louder side's peak in dB right-aligned above the % figure
      outMeter(dl, ImVec2(p.x + labelW, p.y + 1), ImVec2(w - labelW - monNumW, rowH - 1), out);
      const std::string db = levelText(out);
      const float dw = a.fontMono->CalcTextSizeA(lf, 1e9f, 0, db.c_str()).x;
      dl->AddText(a.fontMono, lf, ImVec2(p.x + w - dw, p.y), levelColour(out), db.c_str());
      noteCounter("level", ImVec2(p.x + w - monNumW, p.y), ImVec2(p.x + w, p.y + lf + 1));
    } else {
      outMeter(dl, ImVec2(p.x + labelW, p.y + 1), ImVec2(w - labelW, rowH - 1), out);
    }
    // J-61: an overloaded engine reads as a full meter (100 %), never more.
    const float shown = gDevCpuPct >= 0.0f ? gDevCpuPct / 100.0f : a.cpuLoadShown();  // (dev override: review shots)
    const float load = std::clamp(shown, 0.0f, 1.0f);
    char cpu[16];
    std::snprintf(cpu, sizeof cpu, shown < 0.0f ? "%s" : "%s%%", App::cpuNumber(shown).c_str());
    const float y2 = p.y + rowH + 4;
    const ImU32 col = load > 0.8f ? P.danger : P.textDim;
    dl->AddText(a.fontMono, lf, ImVec2(p.x, y2), P.textFaint, "CPU");
    float tw = a.fontMono->CalcTextSizeA(lf, 1e9f, 0, cpu).x;
    // K-48: the compact monitor (the bar's tightest step) gives the reading a column as wide as its widest ("100%")
    // and starts it right after the load bar, so a short reading ("--", "7%") leaves no hole between them
    const bool compactMon = !monNumber && wMonitor < kPanelPad * 2 + 96.0f;
    const float cpuCol = compactMon ? std::ceil(a.fontMono->CalcTextSizeA(lf, 1e9f, 0, "100%").x) + 4.0f : 0.0f;
    dl->AddText(a.fontMono, lf, ImVec2(compactMon ? p.x + w - cpuCol + 4.0f : p.x + w - tw, y2), col, cpu);
    float bx0 = p.x + labelW, bx1 = p.x + w - (monNumber ? monNumW : compactMon ? cpuCol : 30.0f);
    float by = y2 + std::floor(lf * 0.5f) - 1;
    dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx1, by + 3), P.surface950, 2);
    dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx0 + (bx1 - bx0) * std::min(load, 1.0f), by + 3), col, 2);
    noteCounter("load", ImVec2(bx0, y2), ImVec2(p.x + w, y2 + lf + 1));
  };
  auto drawMonitor = [&]() {
    rx -= wMonitor;
    panel(dl, rx, wMonitor, panelTop);
    noteRectAt("bar_monitor", ImVec2(rx, panelTop), ImVec2(rx + wMonitor, panelTop + kPanelH));
    ImVec2 p(rx + kPanelPad + 4, panelTop + 7);
    monitor(p, wMonitor - kPanelPad * 2 - 8);
    ImGui::SetCursorScreenPos(ImVec2(rx, panelTop));
    if (ImGui::InvisibleButton("##mon", ImVec2(wMonitor, kPanelH))) a.showPerformance = !a.showPerformance;
    gsf::live::item("performance");
    ui::Hint("Master output level and audio processing load (click: Performance window)");
    rx -= kGap;
  };
  auto masterControls = [&](bool inPopup) {
    const theme::KnobSeat seat(false, inPopup ? theme::popupBg(pal()) : pal().surface900);
    if (!s.mixer.empty()) {
      ui::SetNextKnobKind(ui::KnobKind::Flat, nullptr, seat);  // K-626: the flat face, as the Mixer's
      ui::ParamKnob("mvol", mixerParam(s.masterId(), MixerParam::Volume), 13.0f, inPopup ? "Volume" : nullptr);
      gsf::live::item("masterVolume", mixerParam(s.masterId(), MixerParam::Volume));
      ImGui::SameLine(0, kInner);  // (a song without mixer tracks: no knob to stand beside)
    }
    ui::SetNextKnobKind(ui::KnobKind::Flat, nullptr, seat);
    ui::ParamKnob("mpitch", songParam(SongParam::MasterPitch), 13.0f, inPopup ? "Pitch" : nullptr, true);
    gsf::live::item("masterPitch", songParam(SongParam::MasterPitch));
  };
  auto drawMaster = [&]() {
    rx -= wMaster;
    panel(dl, rx, wMaster, panelTop);
    noteRectAt("bar_master", ImVec2(rx, panelTop), ImVec2(rx + wMaster, panelTop + kPanelH));
    ImGui::SetCursorScreenPos(ImVec2(rx + kPanelPad, panelTop + (kPanelH - 26) * 0.5f));
    ImGui::BeginGroup();
    masterControls(false);
    ImGui::EndGroup();
    float cx = rx + kPanelPad + 26 + kInner + 26 + theme::kS2;
    ImGui::SetCursorScreenPos(ImVec2(cx, btnTop));
    // 0.7.8 (user): the metronome icon no longer flips on the beat; it always shows its rest pose.
    // (J-91 / J-97 tick-tock retired; the ticker stays for the dev pose readout.)
    const bool ticking = false;
    const double beatTicks = static_cast<double>(std::max<Tick>(1, s.beatTicks()));  // the metronome's beat (time signature)
    static motion::MetronomeTicker ticker;
    // K-179: in song time the beats of the meter map (each section's own beat).
    const double beatNow = a.engine.mode() != PlayMode::Pattern ? MeterMap(s).beatCount(a.engine.position()) : a.engine.position() / beatTicks;
    const float mirror = static_cast<float>(ticker.update(beatNow, ticking));
    if (ui::ToggleIcon("metro", ui::Icon::Metronome, a.metronome, kBtn, keys::withKeys(i18n::N_("Metronome (%s)"), {keys::cmdKey("options.metronome", "Ctrl+M")}), mirror)) a.metronome = !a.metronome;
    gsf::live::item("metronome");
    noteRect("metro");
    gMetroMirror = mirror;
    gMetroBeat = beatNow;
    gMetroTicking = ticker.ticking();
    gMetroAnchor = ticker.anchor();
    if (ImGui::BeginPopupContextItem("##metromenu")) {
      actionLinkMenuItems(a, RemoteAction::Metronome);
      ImGui::EndPopup();
    }
    ImGui::SetCursorScreenPos(ImVec2(cx + kBtn + kInner, btnTop));
    if (ui::ToggleIcon("typing", ui::Icon::Keyboard, a.typingKeyboard, kBtn, keys::withKeys(i18n::N_("Typing keyboard to piano (%s, right-click: options)"), {keys::cmdKey("options.typingKeyboard", "Ctrl+T")})))
      a.typingKeyboard = !a.typingKeyboard;
    if (ImGui::BeginPopupContextItem("##typingmenu")) {
      typingKeyboardMenu(a);
      ImGui::EndPopup();
    }
    rx -= kGap;
  };
  // 0.7.8: any part can stand on either side (the bar model says which). Each draw above lays its part
  // from `x` rightwards (the left side's) or from `rx` leftwards (the right side's) and steps past it and
  // its gap; a part on the other side is drawn by setting that cursor where it goes. Every part is one
  // kGap from the next; the menus, flat text buttons rather than panels, keep kS2 more beside them.
  auto groupOf = [&](const std::string& id) {
    for (int k = 0; k < Count; ++k)
      if (id == kPartOf[k]) return k;
    return -1;
  };
  auto partW = [&](int g) { return g == Menus ? menusTotal : g == Tempo ? wTempo + (show[Pos] ? wPos : 0) : widths[g]; };
  auto drawGroup = [&](int g) {
    switch (g) {
      case Menus: drawMenus(); break;
      case Transport: drawTransport(); break;
      case Tempo: drawTempo(); break;
      case Pat: drawPattern(); break;
      case Pins: drawPins(); break;
      case Capture: drawCapture(); break;
      case Master: drawMaster(); break;
      case Monitor: drawMonitor(); break;
      case Windows: drawWindows(); break;
      default: break;
    }
  };
  auto drawn = [&](int g) { return g >= 0 && g != Pos && show[g] && !(g == Menus && sysMenus); };
  auto fromRight = [&](int g) { return g == Master || g == Monitor || g == Windows; };  // (their draws lay from rx)
  // K-499: a part a person added: 1 a space, 2 the flexible space, 3 the chord readout (0: a designed part).
  auto extraOf = [&](const std::string& id) {
    const std::string k = toolbar::baseId(id);
    return k == toolbar::kSpace ? 1 : k == toolbar::kFlex ? 2 : k == toolbar::kChord ? 3 : 0;
  };
  auto drawChord = [&](float X) {
    panel(dl, X, wChord, panelTop);
    noteRectAt("bar_chord", ImVec2(X, panelTop), ImVec2(X + wChord, panelTop + kPanelH));
    ImGui::SetCursorScreenPos(ImVec2(X, panelTop));
    ImGui::InvisibleButton("##chord", ImVec2(wChord, kPanelH));
    gsf::live::item("chord");
    barTip(i18n::tr("Chord: the chord the notes you hold make, else the chord lane's at the song position, else the chord the playing notes make"));
    const std::string& c = barChord(a);
    const bool none = c == "-";
    theme::textEllipsis(dl, a.fontMonoBold, theme::kFontBody,
                        ImVec2(std::round(X + kPanelPad + std::max(0.0f, (wChord - kPanelPad * 2 - a.fontMonoBold->CalcTextSizeA(theme::kFontBody, 1e9f, 0, c.c_str()).x) * 0.5f)),
                               theme::textTop(a.fontMonoBold, theme::kFontBody, panelTop, kPanelH)),
                        wChord - kPanelPad * 2, none ? P.textFaint : ui::LcdInk(), c.c_str());  // (the value colour of the bar's readouts)
    noteCounter("chord", ImVec2(X, panelTop), ImVec2(X + wChord, panelTop + kPanelH));
  };
  // One part on the bar: whether it draws, its width and what follows it (the gap; a menu run keeps kS2
  // more; a space is its own width and no gap).
  struct Laid {
    const toolbar::Part* part;
    int g, extra;
    float w, after;
  };
  auto laid = [&](const std::vector<const toolbar::Part*>& parts) {
    std::vector<Laid> out;
    for (const toolbar::Part* part : parts) {
      const int e = extraOf(part->id), g = e ? -1 : groupOf(part->id);
      if (e ? !part->shown || (e == 3 && !chordOn) : !drawn(g)) continue;
      const float w = e == 1 ? toolbar::kSpaceW : e == 2 ? 0.0f : e == 3 ? wChord : partW(g);
      // (a Capture joined to the transport follows it with no gap: the transport's panel holds it)
      const float gapAfter = g == Transport && capJoined && show[Capture] ? 0.0f : kGap + (g == Menus ? theme::kS2 : 0.0f);
      out.push_back(Laid{part, g, e, w, e == 1 || e == 2 ? 0.0f : gapAfter});
    }
    return out;
  };
  auto layAt = [&](const Laid& l, const char* side, float X) {
    if (l.extra == 3) drawChord(X);
    else if (l.extra == 0) {
      if (fromRight(l.g)) rx = X + l.w;  // (drawn from its right end)
      else x = X;                       // (drawn from its left end)
      drawGroup(l.g);
    }
    toolbarui::notePart(l.part->id, side, X, X + l.w);
    if (l.g == Capture && capJoined) toolbarui::notePartJoined(l.part->id);  // (in the transport's panel: no gap)
  };
  auto sumOf = [&](const std::vector<Laid>& v, size_t from, size_t to) {
    float t = 0;
    for (size_t k = from; k < to && k < v.size(); ++k) t += v[k].w + v[k].after;
    return t;
  };
  auto flexAt = [&](const std::vector<Laid>& v) {
    size_t k = 0;
    while (k < v.size() && v[k].extra != 2) ++k;
    return k;
  };
  // The left side in the model's order (the mark always first), from the mark rightwards.
  const float leftEdge = x, rightEdge = rx;  // (a right-side draw on the left moves rx: kept here)
  const std::vector<Laid> left = laid(toolbar::sectionParts(layout::Preset::Studio, bar, "left"));
  const std::vector<Laid> right = laid(toolbar::sectionParts(layout::Preset::Studio, bar, "right"));
  const size_t leftFlex = flexAt(left), rightFlex = flexAt(right);
  // Where the right side's parts begin (its first part's left edge), laid from the window's edge.
  const float rightStart = rightEdge - sumOf(right, rightFlex < right.size() ? rightFlex + 1 : 0, right.size()) + kGap;
  float X = leftEdge;
  {
    bool first = true;
    for (size_t k = 0; k < left.size(); ++k) {
      const Laid& l = left[k];
      if (first && l.g != Menus) X += kGap;
      first = false;
      if (k == leftFlex) {  // the parts after it end one gap before the right side
        const float to = std::max(X, std::floor(rightStart - kGap - sumOf(left, k + 1, left.size()) + kGap));
        toolbarui::notePart(l.part->id, "left", X, to);
        X = to;
        continue;
      }
      layAt(l, "left", X);
      X += l.w + l.after;
    }
  }
  // The right side in the model's order, laid from the window's edge inwards; with a flexible space, the
  // parts before it follow the left side's.
  {
    float r = rightEdge;
    toolbarui::noteBarEdges(leftEdge, r);
    const size_t tail = rightFlex < right.size() ? rightFlex + 1 : 0;
    for (size_t k = right.size(); k-- > tail;) {
      const Laid& l = right[k];
      if (l.g == Menus && k + 1 != right.size()) r -= theme::kS2;
      layAt(l, "right", r - l.w);
      r -= l.w + l.after;
    }
    if (rightFlex < right.size()) {
      float fx = X;
      for (size_t k = 0; k < rightFlex; ++k) {
        layAt(right[k], "right", fx);
        fx += right[k].w + right[k].after;
      }
      toolbarui::notePart(right[rightFlex].part->id, "right", fx, std::max(fx, r + kGap));
    }
  }

  // ---- overflow popup: whatever did not fit ----
  ImGui::SetNextWindowPos(ImVec2(wp.x + W - kPad, wp.y + h - 2), ImGuiCond_Always, ImVec2(1, 0));
  if (ImGui::BeginPopup("##overflow")) {
    bool sep = false;
    auto section = [&](const char* t) {
      if (sep) ImGui::Separator();
      sep = true;
      ui::Label(t);
    };
    if (squeezed(Menus) && !sysMenus) {
      section("MENU");
      for (const menustyle::Menu* m : kMenus)
        if (ImGui::BeginMenu(i18n::tr(m->name))) {
          drawStyleMenu(a, *m);
          ImGui::EndMenu();
        }
    }
    if (squeezed(Tempo) || squeezed(Pos)) {
      section("TIME");
      if (squeezed(Tempo)) {
        double tempo = s.tempo;
        ImGui::SetNextItemWidth(140);
        if (ImGui::DragScalar("BPM", ImGuiDataType_Double, &tempo, 0.25f, nullptr, nullptr, "%.3f"))
          a.doc.setParam(songParam(SongParam::Tempo), std::clamp(tempo, 10.0, 522.0), true);
        if (ImGui::IsItemDeactivated()) a.doc.endGesture();
        static bool openOvType = false;
        if (ImGui::BeginPopupContextItem("##tempomenu_ov")) {
          if (ImGui::MenuItem(i18n::tr("Type a value..."))) openOvType = true;
          ImGui::Separator();
          knobContextMenu(a, songParam(SongParam::Tempo));
          actionLinkMenuItems(a, RemoteAction::TapTempo);
          ImGui::EndPopup();
        }
        if (openOvType) openOvType = false, ImGui::OpenPopup("##type");
        if (const auto d = describeParam(a.doc.song(), songParam(SongParam::Tempo)))
          ui::ParamTypePopup(songParam(SongParam::Tempo), *d);
        ImGui::SameLine(0, theme::kS2);
        tapButton(a, kBtn);  // K-48: goes with the tempo
      }
      const std::string pos = menuparity::positionText(a, a.engine.position(), livelook::songOrigin(a));
      ImGui::PushFont(a.fontMonoBold, theme::kFontBody);
      ImGui::TextUnformatted(pos.c_str());
      ImGui::PopFont();
    }
    if (squeezed(Pat) && ImGui::BeginMenu(i18n::tr("Pattern"))) {
      patternList(a);
      ImGui::EndMenu();
    }
    if (squeezed(Master)) {
      section("MASTER");
      masterControls(true);
      if (ImGui::MenuItem(i18n::tr("Metronome"), keys::label("options.metronome"), a.metronome)) a.metronome = !a.metronome;
      if (ImGui::MenuItem(i18n::tr("Typing keyboard"), keys::label("options.typingKeyboard"), a.typingKeyboard)) a.typingKeyboard = !a.typingKeyboard;
    }
    if (squeezed(Monitor)) {
      section("OUTPUT");
      ImVec2 p = ImGui::GetCursorScreenPos();
      ImGui::Dummy(ImVec2(160, 26));
      dl = ImGui::GetWindowDrawList();
      monitor(p, 160);
    }
    if (!chordOn && !chordOff) {  // K-499
      section("CHORD");
      ImGui::PushFont(a.fontMonoBold, theme::kFontBody);
      ImGui::TextUnformatted(barChord(a).c_str());
      ImGui::PopFont();
    }
    if (squeezed(Capture)) {  // K-479
      section("CAPTURE");
      if (ImGui::MenuItem(i18n::tr("Capture what I just played"), keys::label("transport.capture"), false, !a.projectLoadBlocking())) capture::run(a);
    }
    if (squeezed(Pins)) {  // K-256
      section("PINNED");
      for (size_t k = 0; k < pins.size(); ++k) {
        ImGui::PushID(static_cast<int>(k));
        if (ImGui::MenuItem(toolbarui::pinLabel(pins[k]).c_str())) toolbarui::runPin(a, pins[k]);
        ImGui::PopID();
      }
    }
    if (squeezed(Windows)) {
      section("WINDOWS");
      if (ImGui::MenuItem(i18n::tr("Playlist"), keys::label("view.playlist"), a.showPlaylist)) a.showPlaylist = !a.showPlaylist;
      if (ImGui::MenuItem(i18n::tr("Channel rack"), keys::label("view.channelRack"), a.showRack)) a.showRack = !a.showRack;
      if (ImGui::MenuItem(i18n::tr("Piano roll"), keys::label("view.pianoRoll"), a.showPiano)) a.showPiano = !a.showPiano;
      if (ImGui::MenuItem(i18n::tr("Mixer"), keys::label("view.mixer"), a.showMixer)) a.showMixer = !a.showMixer;
      if (ImGui::MenuItem(i18n::tr("Browser"), keys::label("view.browser"), a.showBrowser)) a.showBrowser = !a.showBrowser;
    }
    ImGui::EndPopup();
  }
  barListOnEmpty(a, wp.y, wp.y + h);  // K-256

  gsfTop.reset();
  ImGui::End();
  return h;
}

// K-106: the Tracker's bar is its menu row alone, the output meter and load at its right end; the
// header band below holds every control (position, tempo, pattern, play, stop, record, metronome,
// master volume and pitch, the pages), so nothing shows twice.
static float drawTrackerMenuRow(App& a) {
  const auto& P = pal();
  ImGuiViewport* vp = ImGui::GetMainViewport();
  const float h = std::round(layout::style(layout::Preset::Tracker).menuRowH);
  const float btnH = h - 4;
  ImGui::SetNextWindowPos(vp->WorkPos);
  ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x, h));
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::vec(P.surface800));
  ImGui::Begin("##topbar", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(4);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 wp = ImGui::GetWindowPos();
  const float W = ImGui::GetWindowWidth();
  // A raised row: a light hairline on top, a dark one at the foot.
  dl->AddRectFilled(wp, ImVec2(wp.x + W, wp.y + 1), P.lineStrong);
  dl->AddRectFilled(ImVec2(wp.x, wp.y + h - 1), ImVec2(wp.x + W, wp.y + h), P.surface950);
  const float my = std::round(wp.y + (h - btnH) * 0.5f);
  float x = wp.x + 4;
  if (!sysmenu::active()) {
    const menustyle::Menu* program = nullptr;
    const std::vector<const menustyle::Menu*> menus = barMenus(a, &program);
    ImGui::SetCursorScreenPos(ImVec2(x, my));
    ImGui::InvisibleButton("##mark", ImVec2(btnH, btnH));
    const bool mh = ImGui::IsItemHovered() || ImGui::IsPopupOpen("##mainmenu") || ImGui::IsPopupOpen("##programmenu");
    theme::drawMark(dl, ImVec2(x + 2, my + 2), btnH - 4, P.logo, P.surface800, mh ? 0.8f : 1.0f);
    ui::Hint("Home: recent projects and templates");
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
      if (program) ImGui::OpenPopup("##programmenu");
      else a.home.showHome(a.now);
    }
    menuAt(ImVec2(x, wp.y + h - 1));
    if (program && ImGui::BeginPopup("##programmenu")) {
      drawStyleMenu(a, *program);
      ImGui::EndPopup();
    }
    x += btnH + 4;
    static int openMenu = -1;
    bool anyOpen = false;
    for (size_t i = 0; i < menus.size(); ++i) {
      const char* name = i18n::tr(menus[i]->name);
      const ImVec2 ts = ImGui::CalcTextSize(name);
      const float mw = std::ceil(ts.x + kMenuPadXCompact * 2);
      const std::string pid = std::string("##menu_") + menus[i]->name;
      const ImVec2 bp(x, my);
      ImGui::SetCursorScreenPos(bp);
      const bool wasOpen = ImGui::IsPopupOpen(pid.c_str());  // (its id is outside the PushID)
      ImGui::PushID(static_cast<int>(i));
      const bool clicked = ImGui::InvisibleButton("##m", ImVec2(mw, btnH));
      a11ytree::menuBarMenu(menus[i]->name, wasOpen);  // K-475 A6
      if (std::strcmp(menus[i]->name, "Tools") == 0) noteRect("menutools");
      if (std::strcmp(menus[i]->name, "File") == 0) noteRect("menufile");  // (dev: "sdlat menufile", the Tracker's File menu)
      const bool hov = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup);
      ImGui::PopID();
      bool isOpen = ImGui::IsPopupOpen(pid.c_str());
      if (clicked && !isOpen) ImGui::OpenPopup(pid.c_str());
      if (hov && openMenu >= 0 && openMenu != static_cast<int>(i) && !isOpen) ImGui::OpenPopup(pid.c_str());
      isOpen = ImGui::IsPopupOpen(pid.c_str());
      if (isOpen) dl->AddRectFilled(bp, ImVec2(bp.x + mw, bp.y + btnH), P.surface950);
      else if (hov) dl->AddRectFilled(bp, ImVec2(bp.x + mw, bp.y + btnH), P.surface700);
      dl->AddText(ImVec2(std::round(bp.x + (mw - ts.x) * 0.5f), std::round(bp.y + (btnH - ts.y) * 0.5f)), isOpen ? P.hot : P.text, name);
      menuAt(ImVec2(bp.x, wp.y + h - 1));
      if (ImGui::BeginPopup(pid.c_str())) {
        anyOpen = true;
        openMenu = static_cast<int>(i);
        drawStyleMenu(a, *menus[i]);
        ImGui::EndPopup();
      }
      x += mw;
    }
    if (!anyOpen) openMenu = -1;
  }
  // ---- right end: the output meter and the processing load, in one sunken box ----
  static LevelMeter out;
  out.update(a.engine.takeMasterPeakL(), a.engine.takeMasterPeakR(), ImGui::GetIO().DeltaTime);
  ImFont* mono = a.fontMono ? a.fontMono : ImGui::GetFont();
  // K-106 cp22: the meter at the menu's own text size (it was the small label size, faint, and a 9 px
  // bar): "OUT", a left and a right row of lit blocks (green, then amber from -6 dB, red from 0 dB;
  // the unlit blocks faintly drawn, so the scale reads at rest), the peak hold, the clip lamp, and the
  // peak in dB in figures.
  const float lf = std::round(ImGui::GetFontSize() * 0.92f);
  char cpu[16];
  std::snprintf(cpu, sizeof cpu, a.cpuLoadShown() < 0.0f ? "%3s" : "%3s%%", App::cpuNumber(a.cpuLoadShown()).c_str());
  const float labelW = std::ceil(mono->CalcTextSizeA(lf, FLT_MAX, 0, "OUT").x) + 6;
  const float dbW = std::ceil(mono->CalcTextSizeA(lf, FLT_MAX, 0, "-00.0").x) + 6;
  // K-106 cp13: a hidden (scripted) run shows no load: its audio runs on the silent test driver beside
  // whatever else the machine is doing, so the reading (often 100%) says nothing about Gridline.
  const bool showCpu = !sysmenu::hiddenRun();
  const float cpuW = showCpu ? std::ceil(mono->CalcTextSizeA(lf, FLT_MAX, 0, "CPU 100%").x) : -10.0f;
  const float meterW = 112, lampW = 6, boxW = 6 + labelW + meterW + 3 + lampW + 6 + dbW + 8 + cpuW + 6;
  const ImVec2 b0(std::round(wp.x + W - 4 - boxW), my), b1(std::round(wp.x + W - 4), my + btnH);
  // K-499 (#93 item 6): the parts a person adds to the menu row (core/Toolbar.h) stand left of the meter,
  // laid from it leftwards: the chord readout (a sunken box as the meter's), spaces (kSpaceW each) and the
  // flexible space (the parts before it go to the menus' end).
  {
    const float chordW = toolbar::shown(toolbarui::model(a).bar, toolbar::kChord) ? std::ceil(barChordWidth(mono, lf)) + 12 : 0.0f;  // (measured only when on the bar)
    const float partGap = 4;
    struct RowPart {
      std::string id;
      int kind;  // 1 a space, 2 the flexible space, 3 the chord
      float w;
    };
    std::vector<RowPart> rowParts;
    for (const toolbar::Part* part : toolbar::sectionParts(layout::Preset::Tracker, toolbarui::model(a).bar, "menurow")) {
      if (!part->shown) continue;
      const std::string k = toolbar::baseId(part->id);
      const int kind = k == toolbar::kSpace ? 1 : k == toolbar::kFlex ? 2 : k == toolbar::kChord ? 3 : 0;
      if (kind) rowParts.push_back({part->id, kind, kind == 1 ? toolbar::kSpaceW : kind == 2 ? 0.0f : chordW});
    }
    float rowX = (b0.x > x + 8 ? b0.x : std::round(wp.x + W - 4)) - partGap;  // laid from the meter leftwards
    size_t flexK = rowParts.size();
    for (size_t k = 0; k < rowParts.size(); ++k)
      if (rowParts[k].kind == 2) flexK = k;
    auto drawRowPart = [&](const RowPart& rp, float px) {
      toolbarui::notePart(rp.id, "menurow", px, px + rp.w);
      if (rp.kind != 3) return;
      const ImVec2 q0(px, my), q1(px + rp.w, my + btnH);
      dl->AddRectFilled(q0, q1, P.surface950);  // sunken, as the meter's box
      dl->AddRectFilled(ImVec2(q0.x, q1.y - 1), q1, P.lineStrong);
      dl->AddRectFilled(ImVec2(q1.x - 1, q0.y), q1, P.lineStrong);
      ImGui::SetCursorScreenPos(q0);
      ImGui::InvisibleButton("##trkchord", ImVec2(rp.w, btnH));
      ui::Hint("Chord: the chord the notes you hold make, else the chord lane's at the song position, else the chord the playing notes make");
      const std::string& c = barChord(a);
      const float tw = std::min(rp.w - 12, mono->CalcTextSizeA(lf, FLT_MAX, 0, c.c_str()).x);
      theme::textEllipsis(dl, mono, lf, ImVec2(std::round(px + (rp.w - tw) * 0.5f), std::round(my + (btnH - lf) * 0.5f)), rp.w - 12,
                          c == "-" ? P.textFaint : trackerview::valueInk(), c.c_str());  // (the Tracker's value ink)
      noteCounter("chord", q0, q1);
    };
    const size_t tail = flexK < rowParts.size() ? flexK + 1 : 0;
    for (size_t k = rowParts.size(); k-- > tail;) {
      const RowPart& rp = rowParts[k];
      const float px = rowX - rp.w;
      if (px <= x + 8) break;  // no room left
      drawRowPart(rp, px);
      rowX = px - (rp.kind == 1 ? 0.0f : partGap);
    }
    if (flexK < rowParts.size()) {
      float lx = x + 8;
      for (size_t k = 0; k < flexK; ++k) {
        const RowPart& rp = rowParts[k];
        if (lx + rp.w > rowX) break;
        drawRowPart(rp, lx);
        lx += rp.w + (rp.kind == 1 ? 0.0f : partGap);
      }
      toolbarui::notePart(rowParts[flexK].id, "menurow", lx, std::max(lx, rowX));
    }
  }
  if (b0.x > x + 8) {
    dl->AddRectFilled(b0, b1, P.surface950);
    dl->AddRectFilled(ImVec2(b0.x, b1.y - 1), b1, P.lineStrong);
    dl->AddRectFilled(ImVec2(b1.x - 1, b0.y), b1, P.lineStrong);
    const float ty = std::round(b0.y + (btnH - lf) * 0.5f);
    dl->AddText(mono, lf, ImVec2(b0.x + 6, ty), P.textDim, "OUT");
    const float mx0 = b0.x + 6 + labelW, my0 = b0.y + 3, my1 = b1.y - 3;
    const float rowH = std::floor((my1 - my0 - 1) * 0.5f);
    constexpr float kSeg = 3.0f, kGap = 1.0f;
    constexpr int kMaxSegs = 64;
    const int segs = std::min(kMaxSegs, static_cast<int>((meterW + kGap) / (kSeg + kGap)));
    // Each block's dB at its end (the meter's scale is linear in dB, LevelMeter::toPos).
    float segDb[kMaxSegs];
    for (int k = 0; k < segs; ++k) {
      segDb[k] = LevelMeter::kFloorDb + (LevelMeter::kCeilDb - LevelMeter::kFloorDb) * static_cast<float>(k + 1) / static_cast<float>(segs);
    }
    auto segColour = [&](float db, bool lit) {
      const ImU32 c = db >= 0.0f ? P.meterHigh : db >= -6.0f ? P.meterMid : P.meterLow;
      return lit ? c : theme::withAlpha(c, 0.16f);
    };
    for (int ch = 0; ch < 2; ++ch) {
      const float y0 = my0 + static_cast<float>(ch) * (rowH + 1), y1 = y0 + rowH;
      const float lvPos = out.levelDb(ch) > LevelMeter::kFloorDb ? LevelMeter::toPos(out.levelDb(ch)) : -1.0f;
      const float hdPos = out.holdDb(ch) > LevelMeter::kFloorDb ? LevelMeter::toPos(out.holdDb(ch)) : -1.0f;
      const int holdSeg = hdPos < 0 ? -1 : std::min(segs - 1, static_cast<int>(hdPos * static_cast<float>(segs)));
      for (int k = 0; k < segs; ++k) {
        const float f0 = static_cast<float>(k) / static_cast<float>(segs);
        const bool lit = lvPos > f0 || k == holdSeg;
        const float sx = mx0 + static_cast<float>(k) * (kSeg + kGap);
        dl->AddRectFilled(ImVec2(sx, y0), ImVec2(sx + kSeg, y1), segColour(segDb[k], lit));
      }
    }
    const ImVec2 l0(mx0 + meterW + 3, my0), l1(mx0 + meterW + 3 + lampW, my1);
    dl->AddRectFilled(l0, l1, out.clipping() ? P.danger : theme::withAlpha(P.danger, 0.16f));
    {  // the louder side's peak hold, in dB
      const float hd = std::max(out.holdDb(0), out.holdDb(1));
      char db[16];
      if (hd > LevelMeter::kFloorDb) {
        std::snprintf(db, sizeof db, "%.1f", static_cast<double>(std::max(-99.9f, hd)));
      } else {
        std::snprintf(db, sizeof db, "%s", "-inf");
      }
      const float tw = mono->CalcTextSizeA(lf, FLT_MAX, 0, db).x;
      dl->AddText(mono, lf, ImVec2(l1.x + 6 + dbW - 6 - tw, ty), hd > 0.0f ? P.danger : hd > LevelMeter::kFloorDb ? P.text : P.textFaint, db);
    }
    const float load = std::clamp(a.cpuLoadShown(), 0.0f, 1.0f);
    std::string c = std::string("CPU ") + cpu;
    if (showCpu) {
      dl->AddText(mono, lf, ImVec2(b1.x - 6 - cpuW, ty), load > 0.8f ? P.danger : P.textDim, c.c_str());
      noteCounter("load", ImVec2(b1.x - 6 - cpuW, ty), ImVec2(b1.x - 6, ty + lf + 1));
    }
    ImGui::SetCursorScreenPos(b0);
    if (ImGui::InvisibleButton("##mon", ImVec2(b1.x - b0.x, b1.y - b0.y))) a.showPerformance = !a.showPerformance;
    ui::Hint("Master output level and audio processing load (click: Performance window)");
  }
  barListOnEmpty(a, wp.y, wp.y + h);  // the bar list (its pinned commands) opens here too
  ImGui::End();
  return h;
}

// K-112b: cycle on or off. On without a range: the range cycle last used, else four bars from the bar
// the song position is in. Off: the range is kept for the next time.
void toggleCycle(App& a) {
  PlaylistState& pst = a.playlist;
  const Song& s = a.doc.song();
  if (pst.selEnd > pst.selStart) {
    pst.selStart = pst.selEnd = 0;  // (the song keeps the range: logicCycleSync)
  } else if (s.cycleEnd > s.cycleStart) {  // R02-04: the range last used, from the project
    pst.selStart = s.cycleStart, pst.selEnd = s.cycleEnd;
  } else {
    const MeterMap mm(a.doc.song());
    const Tick from = mm.barStartAt(static_cast<Tick>(a.engine.position()));
    Tick to = from;
    for (int k = 0; k < 4; ++k) to = mm.nextBar(to);
    pst.selStart = from, pst.selEnd = to;
  }
}

void cycleToSelection(App& a) {
  const Song& s = a.doc.song();
  Tick lo = -1, hi = -1;
  for (const Clip& c : s.playlist)
    if (a.playlist.selected.count(c.id)) {
      lo = lo < 0 ? c.start : std::min(lo, c.start);
      hi = std::max(hi, c.start + s.clipLength(c));
    }
  if (lo < 0 || hi <= lo) {
    a.setHint(i18n::tr("Select regions first: the cycle then covers them"));
    return;
  }
  a.playlist.selStart = lo, a.playlist.selEnd = hi;
}

void gotoMarker(App& a, int dir) {
  const Song& s = a.doc.song();
  const Tick pos = static_cast<Tick>(a.engine.position());
  Tick best = -1;
  for (const Marker& m : s.markers) {
    if (dir < 0 ? m.pos >= pos : m.pos <= pos) continue;
    if (best < 0 || (dir < 0 ? m.pos > best : m.pos < best)) best = m.pos;
  }
  if (best >= 0) a.engine.setPosition(best);
}

// "bar beat division tick", each from 1 ("9", "9 3", "9 3 2 1"); dots or spaces between.
void goToPositionPrompt(App& a) {
  menus::openPrompt("Go to position", "1 1 1 1", [&a](const std::string& t) {
    std::vector<long> v;
    std::string cur;
    for (const char ch : t + " ") {
      if (ch >= '0' && ch <= '9') cur += ch;
      else if (!cur.empty()) v.push_back(std::atol(cur.c_str())), cur.clear();
    }
    if (v.empty() || v[0] < 1) return;
    const Song& s = a.doc.song();
    const MeterMap mm(s);
    Tick at = mm.barStart(std::min<long>(v[0], 100000) - 1);  // (barStart counts from 0)
    const Tick beat = std::max<Tick>(1, s.ppq * 4 / std::max(1, s.timeSigDen));
    if (v.size() > 1) at += beat * std::max<long>(0, v[1] - 1);
    if (v.size() > 2) at += beat / 4 * std::max<long>(0, v[2] - 1);
    if (v.size() > 3) at += std::max<long>(0, v[3] - 1);
    a.engine.setPosition(at);
  });
}

namespace {
// K-314 (A-06): Smooth shows the song's cycle in the playlist's time selection, which is Studio's time
// selection and the Tracker's Loop block in their layouts; kept on entering Smooth, given back on leaving.
struct SmoothStash {
  bool held = false;
  Tick a = 0, b = 0;
  uint64_t epoch = 0;
  int frame = -10;  // the last frame Smooth synced its cycle
};
SmoothStash gSmoothStash;
}  // namespace

void cycleLayoutFrame(App& a) {
  if (!gSmoothStash.held || ImGui::GetFrameCount() - gSmoothStash.frame <= 1) {  // (Smooth drew its control bar this frame or the last)
    return;
  }
  if (gSmoothStash.epoch == a.doc.projectEpoch()) {  // (another project opened meanwhile: its own range stands)
    a.playlist.selStart = gSmoothStash.a, a.playlist.selEnd = gSmoothStash.b;
  }
  gSmoothStash.held = false;
}

bool playLoop(const App& a, Tick& from, Tick& to) {
  const Song& s = a.doc.song();
  const bool songLoop = s.cycleOn && s.cycleEnd > s.cycleStart;
  from = to = 0;
  if (a.playlist.selEnd > a.playlist.selStart) {
    from = a.playlist.selStart, to = a.playlist.selEnd;
  } else if (songLoop) {
    from = s.cycleStart, to = s.cycleEnd;
  }
  return to > from;
}

// ---------------------------------------------------------- status bar ----

static void drawNotifications(App& a, ImVec2 wp, float W, float fs);

void drawStatusBar(App& a) {
  const auto& P = pal();
  ImGuiViewport* vp = ImGui::GetMainViewport();
  // K-106 cp16: the Tracker has no app status bar and no cards for plain messages: they go to the
  // line the page in front shows them in (the pattern bar, a page's title), as the classic tracker
  // says things in its own text line. Errors keep their cards (a click copies their details).
  if (layoutui::active() == layout::Preset::Tracker && layoutui::shellBuilt(a, layout::Preset::Tracker)) {
    for (auto it = a.toasts.begin(); it != a.toasts.end();) {
      if (it->error) {
        ++it;
        continue;
      }
      trackerview::status(it->text);
      it = a.toasts.erase(it);
    }
  }
  if (layoutui::statusBarHeight() <= 0) {  // K-112: a layout without a status bar (Logic): only the cards
    drawNotifications(a, ImVec2(vp->WorkPos.x, vp->WorkPos.y + vp->WorkSize.y), vp->WorkSize.x, theme::kFontCaption);
    return;
  }
  const float h = theme::kStatusBarH, barH = h;
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x, vp->WorkPos.y + vp->WorkSize.y - h));
  ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x, h));
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::vec(P.chrome));
  ImGui::Begin("##status", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoInputs);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(4);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 wp = ImGui::GetWindowPos();
  const float W = ImGui::GetWindowWidth();
  const float fs = theme::kFontCaption;
  const float ty = std::round(wp.y + (h - fs) * 0.5f) - 1;
  noteRectAt("statusbar", wp, ImVec2(wp.x + W, wp.y + h));  // (dev: K-452 checks Smooth's against Studio's)
  dl->AddLine(wp, ImVec2(wp.x + W, wp.y), P.line);

  float rx = wp.x + W - theme::kS3;
  // Right: audio format · project name · unsaved marker.
  std::string proj = a.projectFile().empty() ? "Untitled project" : fs::path(a.projectFile()).filename().string();
  if (std::string shared = collabui::projectTitle(a); !shared.empty()) proj = shared;  // J-111f
  char audio[48];
  std::snprintf(audio, sizeof audio, "%.1f kHz  \xC2\xB7  %d", a.engine.sampleRate() / 1000.0, a.audioBuffer);
  float aw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, audio).x;
  float pw = std::min(a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, proj.c_str()).x, W * 0.3f);
  bool showAudio = W > 700;
  if (showAudio) {
    rx -= aw;
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(rx, ty + 1), P.textFaint, audio);
    rx -= theme::kS4;
  }
  rx -= pw;
  theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(rx, ty), pw, P.textDim, proj.c_str());
  if (a.doc.modified()) {
    rx -= theme::kS3;
    dl->AddCircleFilled(ImVec2(rx + 3, ty + fs * 0.5f + 1), 3.0f, P.text, 12);
  }
  {  // K-472 V4: the protection glyph, left of the changed dot (its tooltip and click: VersionsUi.h)
    const float gs = theme::kS3;
    const ImVec2 gc(std::round(rx - theme::kS2 - gs * 0.5f), std::round(ty + fs * 0.5f + 1));
    if (versionsui::guardGlyph(a, dl, gc, gs)) rx -= theme::kS2 + gs;
  }
  // J-30: samples still decoding in the background (their sounds play once ready).
  if (const int loading = sampleCache().pending(); loading > 0) {
    const std::string lbuf = i18n::plural(loading, "Loading %d sample", "Loading %d samples");
    const float lw = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, lbuf.c_str()).x;
    rx -= lw + 12 + theme::kS4;
    dl->AddCircleFilled(ImVec2(rx + 4, ty + fs * 0.5f + 1), 3.0f, P.hot, 12);
    dl->AddText(a.fontRegular, fs, ImVec2(rx + 12, ty), P.textDim, lbuf.c_str());
  }
  // MI-02: external sync lock lamp (green = locked to the master, dim = waiting).
  if (a.midi && a.midi->syncSource != SyncSource::Internal) {
    bool locked = false;
    {
      std::lock_guard<std::mutex> lk(a.midi->followerMutex());
      locked = a.midi->syncSource == SyncSource::Mtc ? a.midi->mtc().locked(MidiManager::clockNow())
                                                      : a.midi->follower().hasTempo() && a.midi->follower().running();
    }
    const char* lbl = a.midi->syncSource == SyncSource::Mtc ? "MTC" : "CLK";
    const float lw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, lbl).x;
    rx -= lw + 14 + theme::kS4;
    ui::Led(dl, ImVec2(rx + 4, ty + fs * 0.5f + 1), 3.5f, locked);
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(rx + 12, ty + 1), locked ? P.text : P.textFaint, lbl);
  }
  mcpui::statusLamp(a, dl, rx, ty, fs);  // SC-07: AI assistant server (lit: connected, hot: working)
  float leftMax = rx - wp.x - theme::kS3 * 2 - theme::kS4;

  // Left: the hint for whatever is hovered (notifications float above as cards).
  float lx = wp.x + theme::kS3;
  // K-112: the Info box homed in the status line (Logic, Tracker) shows the hint here, and keeps the
  // last one (dimmed) when nothing is hovered, as its own box does.
  static std::string lastHint;
  const bool infoBox = layoutparts::infoInBar(a);
  if (!a.hint.empty()) lastHint = a.hint;
  if (infoBox && a.hint.empty() && !lastHint.empty()) {
    ui::drawIcon(dl, ui::Icon::Help, ImVec2(lx + 6, ty + fs * 0.5f + 1), 11, P.textFaint);
    theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(lx + 16, ty), leftMax - 16, P.textFaint, lastHint.c_str());
  }
  if ((a.settings.getBool("ui.showHints") || infoBox) && !a.hint.empty()) {
    // Hint bar: the subject (name / value) bright, the help in parentheses dimmer.
    const std::string& h = a.hint;
    size_t cut = h.find("   (");
    std::string head = cut == std::string::npos ? h : h.substr(0, cut);
    const ImGuiWindow* modal = nullptr;
    if (a11ykeys::hintIsKeys(&modal) && cut == std::string::npos) {  // K-637: the focused control's keys: whole parts only
      auto width = [&] { return a.fontBold->CalcTextSizeA(fs, 1e9f, 0, head.c_str()).x; };
      while (!head.empty() && width() > leftMax - 16) head = a11y::dropHintPart(head);
      if (a11ykeys::hintDev()) std::printf("hintline \"%s\" ends %.0f, room to %.0f\n", head.c_str(), static_cast<double>(16 + width()), static_cast<double>(leftMax));
      const ImVec2 to(std::ceil(lx + 16 + width() + theme::kS3), wp.y + barH);
      // In a modal dialog it stays bright (the rest of the bar is dimmed with the window), where the dialog does not cover it.
      if (modal && !head.empty() && (modal->Pos.y + modal->Size.y <= wp.y || modal->Pos.x >= to.x)) {
        dl = ImGui::GetForegroundDrawList(vp);
        dl->AddRectFilled(ImVec2(wp.x, wp.y + 1), to, P.chrome);
      }
    }
    if (!head.empty()) ui::drawIcon(dl, ui::Icon::Help, ImVec2(lx + 6, ty + fs * 0.5f + 1), 11, P.hot);
    lx += 16;
    float hw = std::min(a.fontBold->CalcTextSizeA(fs, 1e9f, 0, head.c_str()).x, leftMax - 16);
    theme::textEllipsis(dl, a.fontBold, fs, ImVec2(lx, ty), leftMax - 16, P.text, head.c_str());
    if (cut != std::string::npos && leftMax - 16 - hw > 40)
      theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(lx + hw + 8, ty), leftMax - 16 - hw - 8, P.textFaint, h.c_str() + cut + 3);
  }
  ImGui::End();
  drawNotifications(a, wp, W, fs);
}

// Notifications: stacked cards over the bottom-right corner, newest at the
// bottom; a lamp (green, red for errors) and a quick fade before they expire.
// J-78: long messages wrap (up to four lines); a click copies the English
// message and its details to the clipboard ("Copied" for a second), the x
// dismisses the card, and a hovered card stays up.
static void drawNotifications(App& a, ImVec2 wp, float W, float fs);

void drawNotificationCards(App& a) {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  drawNotifications(a, ImVec2(vp->WorkPos.x, vp->WorkPos.y + vp->WorkSize.y - theme::kS2), vp->WorkSize.x, theme::kFontCaption);
}

namespace {
std::vector<ImVec4> gToastRects;  // K-534 (dev): the cards of the last frame that drew any
std::vector<ImVec2> gToastText;   // K-672 (dev): and of each with more than one line, its text's height and the room for it
std::vector<ImVec2> gToastRooms;  // K-560 (dev): and how high each one's text is, and may be

}  // namespace

std::string devToastRects() {
  std::string out;
  char b[128];
  for (size_t i = 0; i < gToastRects.size(); ++i) {
    std::snprintf(b, sizeof b, "toastrect %zu %.1f %.1f %.1f %.1f\n", i, static_cast<double>(gToastRects[i].x), static_cast<double>(gToastRects[i].y),
                  static_cast<double>(gToastRects[i].z), static_cast<double>(gToastRects[i].w));
    out += b;
  }
  for (size_t i = 0; i < gToastText.size(); ++i) {
    std::snprintf(b, sizeof b, "toasttext %zu %s: %.1f high in %.1f\n", i, gToastText[i].x <= gToastText[i].y + 1.0f ? "whole" : "cut",
                  static_cast<double>(gToastText[i].x), static_cast<double>(gToastText[i].y));
    out += b;
  }
  for (size_t i = 0; i < gToastRooms.size(); ++i) {  // (each text's height and the room its card has for it)
    std::snprintf(b, sizeof b, "toastroom %zu %.1f of %.1f\n", i, static_cast<double>(gToastRooms[i].x), static_cast<double>(gToastRooms[i].y));
    out += b;
  }
  return out;
}

// A notice's text is one line: no line break in it, and it fits.
static bool oneLineText(ImFont* font, float size, const std::string& text, float width) {
  return text.find('\n') == std::string::npos && font->CalcTextSizeA(size, 1e9f, 0, text.c_str()).x <= width + 0.5f;
}

static ImGuiWindow* gCardsOnTop = nullptr;  // K-472 V4: the cards' window, kept in front at the end of the frame

static void drawNotifications(App& a, ImVec2 wp, float W, float fs) {
  if (a.toasts.empty()) {
    gToastRects.clear(), gToastText.clear(), gToastRooms.clear();
    return;
  }
  const auto& P = pal();
  ImGuiViewport* vp = ImGui::GetMainViewport();
  const float fsz = fs + 1;
  const float cardMaxW = std::min(460.0f, vp->WorkSize.x * 0.45f);
  const float padL = 30, padR = 46;  // lamp | text | copy + close glyphs
  const float lineH = a.fontRegular->CalcTextSizeA(fsz, 1e9f, 0, "Ag").y;
  struct Card {
    Toast* t;
    ImVec2 c0, c1;
    std::string lead, rest;  // K-534: a lead sentence on its own line (semibold), then the rest; else rest only
    float leadH = 0;         // K-472 V6: the lead wraps (a narrow window): its height
  };
  // Stacked cards share one width (the widest card's) and one right edge, with a clear
  // gap of kS2 between them (a card's shadow reaches 3 px below it). Pass 1 measures each card's own
  // width; pass 2 lays them out at the shared width.
  std::vector<Card> cards;
  float cw = 0;
  for (auto it = a.toasts.rbegin(); it != a.toasts.rend() && cards.size() < 3; ++it) {
    Toast& t = *it;
    const bool copied = t.copiedUntil > a.now;
    Card c{&t, {}, {}, {}, copied ? std::string(i18n::tr("Copied to clipboard")) : t.text};
    if (!copied && t.lead) toast::splitLead(c.rest, c.lead, c.rest);
    const float wrapW = cardMaxW - padL - padR;
    float tw = a.fontRegular->CalcTextSizeA(fsz, 1e9f, 0, c.rest.c_str()).x;
    if (c.rest.find('\n') != std::string::npos) tw += 1.0f;  // (its widest line does not wrap)
    tw = std::min(tw, wrapW);
    if (!c.lead.empty()) tw = std::max(tw, std::min(a.fontBold->CalcTextSizeA(fsz, 1e9f, 0, c.lead.c_str()).x, wrapW));
    // Checkpoint 55: an offer's buttons on a row under its text, right-aligned.
    float aw = 0;
    for (const Toast::Action& ac : t.actions) {
      aw += a.fontRegular->CalcTextSizeA(fsz, 1e9f, 0, i18n::tr(ac.label.c_str())).x + 20 + 6;
    }
    cw = std::max(cw, std::max(tw, std::min(aw, cardMaxW - padL - 12)) + padL + padR);
    cards.push_back(std::move(c));
  }
  float y = wp.y - theme::kS2;
  for (Card& c : cards) {
    const float textW = cw - padL - padR;
    const float restH = a.fontRegular->CalcTextSizeA(fsz, 1e9f, textW, c.rest.c_str()).y;
    float th = oneLineText(a.fontRegular, fsz, c.rest, textW) ? lineH : c.t->fullText ? restH : std::min(restH, lineH * 4);
    if (!c.lead.empty()) {
      c.leadH = std::max(lineH, a.fontBold->CalcTextSizeA(fsz, 1e9f, textW, c.lead.c_str()).y);  // (wrapped, never cut)
      th += c.leadH;
    }
    const float ch = std::max(34.0f, th + 18) + (c.t->actions.empty() ? 0.0f : 28.0f);
    c.c0 = ImVec2(wp.x + W - theme::kS3 - cw, y - ch);
    c.c1 = ImVec2(wp.x + W - theme::kS3, y);
    y -= ch + theme::kS2;
  }
  gToastRects.clear(), gToastText.clear(), gToastRooms.clear();
  for (const Card& c : cards) {
    gToastRects.push_back(ImVec4(c.c0.x, c.c0.y, c.c1.x, c.c1.y));
    gToastRooms.push_back(ImVec2(c.leadH + a.fontRegular->CalcTextSizeA(fsz, 1e9f, cw - padL - padR, c.rest.c_str()).y, c.c1.y - c.c0.y - 18 - (c.t->actions.empty() ? 0.0f : 28.0f)));
  }
  // Input: one borderless window over the cards, kept in front of every other window.
  ImVec2 bb0(1e9f, 1e9f), bb1(-1e9f, -1e9f);
  for (const auto& c : cards) {
    bb0 = ImVec2(std::min(bb0.x, c.c0.x), std::min(bb0.y, c.c0.y));
    bb1 = ImVec2(std::max(bb1.x, c.c1.x), std::max(bb1.y, c.c1.y));
  }
  const ImGuiWindowFlags cardFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking |
                                    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                                    ImGuiWindowFlags_NoScrollWithMouse;
  // 0.7.8 (user report: plugin windows covered the notices): cards over a plugin window are each
  // drawn in a window of their own, which goes into a top-most OS window while it is over one
  // (viewports::nextWindowIsOverlay); square-cornered there (an OS window has no round corners).
  const bool lift = viewports::overCovers(bb0, bb1);
  ImGui::SetNextWindowPos(bb0);
  ImGui::SetNextWindowSize(ImVec2(bb1.x - bb0.x, bb1.y - bb0.y));
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
  ImGui::Begin("##notifications", nullptr, cardFlags | (lift ? ImGuiWindowFlags_NoInputs : 0));
  ImGui::PopStyleVar(3);
  ImGuiWindow* self = ImGui::GetCurrentWindow();
  ImGui::BringWindowToDisplayFront(self);
  // K-314 (C-06): in front of the panels, but behind a dialog the cards would cover (on a small
  // window the Render and Record windows' buttons sit where the cards are): the dialog wins.
  ImGuiWindow* under = nullptr;
  for (ImGuiWindow* w : GImGui->Windows) {  // display order, back to front: the lowest such dialog
    if (lift) break;  // (a lifted card is above every window of the main one)
    if (w == self || !w->WasActive || w->Hidden || w->ParentWindow || w->DockNodeAsHost || w->DockIsActive) {
      continue;
    }
    if ((w->Flags & (ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_ChildWindow)) || ((w->Flags & ImGuiWindowFlags_NoTitleBar) && !(w->Flags & ImGuiWindowFlags_Modal))) {
      continue;  // bars, overlays and menus keep the cards over them
    }
    if (w->Pos.x < bb1.x && w->Pos.x + w->Size.x > bb0.x && w->Pos.y < bb1.y && w->Pos.y + w->Size.y > bb0.y) {
      under = w;
      break;
    }
  }
  if (under) {
    ImGui::BringWindowToDisplayBehind(self, under);
  }
  // K-472 V4: the cards draw in their own window (not the foreground list), so a tooltip can be above them: at the end
  // of the frame the window goes to the front again and every tooltip in front of it (layoutAboveCards, before Render).
  ImDrawList* fg = lift ? ImGui::GetForegroundDrawList(vp) : ImGui::GetWindowDrawList();
  gCardsOnTop = lift || under ? nullptr : self;
  if (!lift) {
    fg->PushClipRect(ImVec2(bb0.x - 4, bb0.y - 4), ImVec2(bb1.x + 4, bb1.y + 6), false);  // (the cards' shadow)
  }
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  if (lift) ImGui::End();  // (the cards' own windows take the input)
  for (const auto& c : cards) {
    Toast& t = *c.t;
    float radius = theme::radiusLg();
    if (lift) {
      ImGui::SetNextWindowPos(c.c0);
      ImGui::SetNextWindowSize(ImVec2(c.c1.x - c.c0.x, c.c1.y - c.c0.y));
      viewports::nextWindowIsOverlay();
      char nm[48];
      std::snprintf(nm, sizeof nm, "##notecard%llu", static_cast<unsigned long long>(t.serial));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
      ImGui::Begin(nm, nullptr, cardFlags);
      ImGui::PopStyleVar(3);
      ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
      fg = ImGui::GetWindowDrawList();
      if (viewports::windowLifted()) radius = 0;
    }
    ImGui::PushID(static_cast<int>(t.serial));
    ImGui::SetCursorScreenPos(c.c0);
    const bool clicked = ImGui::InvisibleButton("##card", ImVec2(c.c1.x - c.c0.x, c.c1.y - c.c0.y));
    gsf::live::itemAbs("notifications/card[~toast:" + std::to_string(t.serial) + "]");  // K-482 H1: transient (B1)
    const bool hov = ImGui::IsItemHovered();
    const ImVec2 xc(c.c1.x - 14, c.c0.y + 14);  // close glyph centre
    const bool overClose = t.closable && hov && std::fabs(mouse.x - xc.x) <= 10 && std::fabs(mouse.y - xc.y) <= 10;
    // Checkpoint 55: the offer's buttons (right to left from the card's right edge, on its last row).
    struct ActRect {
      ImVec2 p0, p1;
    };
    std::vector<ActRect> acts;
    {
      float ax = c.c1.x - 10;
      for (size_t k = t.actions.size(); k-- > 0;) {
        const float bw = a.fontRegular->CalcTextSizeA(fsz, 1e9f, 0, i18n::tr(t.actions[k].label.c_str())).x + 20;
        acts.insert(acts.begin(), ActRect{ImVec2(ax - bw, c.c1.y - 30), ImVec2(ax, c.c1.y - 8)});
        ax -= bw + 6;
      }
    }
    int overAct = -1;
    for (size_t k = 0; k < acts.size() && hov; ++k) {
      if (mouse.x >= acts[k].p0.x && mouse.x < acts[k].p1.x && mouse.y >= acts[k].p0.y && mouse.y < acts[k].p1.y) {
        overAct = static_cast<int>(k);
      }
    }
    if (hov) {
      t.until = std::max(t.until, a.now + 1.0);  // stays while the pointer is on it
      a.setHint(overClose ? i18n::tr("Dismiss this notification") : i18n::tr("Click to copy the message (with its details) to the clipboard"));
      ui::Tooltip(overClose ? "Dismiss" : "Click to copy");
    }
    if (clicked && overAct >= 0) {
      const std::function<void()> run = t.actions[static_cast<size_t>(overAct)].run;
      t.until = 0;
      t.actions.clear();
      if (run) {
        a.later(run);  // (next frame: the action may edit the song or open a window)
      }
    } else if (clicked && overClose) {
      t.until = 0;
    } else if (clicked) {
      ImGui::SetClipboardText(toast::clipboardText(t.english.empty() ? t.text : t.english, t.details, t.error).c_str());
      t.copiedUntil = a.now + toast::kCopiedFeedback;
      t.until = std::max(t.until, a.now + toast::kCopiedFeedback + 0.6);
    }
    ImGui::PopID();
    const bool copied = t.copiedUntil > a.now;
    const float life = static_cast<float>(t.until - a.now);
    const float alpha = std::clamp(life / 0.4f, 0.0f, 1.0f);
    const ImVec2 c0 = c.c0, c1 = c.c1;
    fg->AddRectFilled(ImVec2(c0.x + 2, c0.y + 3), ImVec2(c1.x + 2, c1.y + 3), theme::withAlpha(P.ink, 0.25f * alpha), radius);
    fg->AddRectFilled(c0, c1, theme::withAlpha(hov ? theme::mix(theme::popupBg(P), P.text, 0.06f) : theme::popupBg(P), alpha), radius);
    fg->AddRect(c0, c1, theme::withAlpha(P.dark ? P.ink : P.lineStrong, 0.8f * alpha), radius);
    const ImU32 lamp = copied ? P.led : t.error ? P.danger : t.warning ? P.hot : P.led;
    fg->AddRectFilled(ImVec2(c0.x, c0.y), ImVec2(c0.x + 3, c1.y), theme::withAlpha(lamp, alpha), radius, ImDrawFlags_RoundCornersLeft);
    for (size_t k = 0; k < acts.size() && k < t.actions.size(); ++k) {
      // One primary action (the first): the app's primary-button role (PrimaryButton: the lit colour, its
      // contrast text). The others are secondary: the card's own surface with a border, the text colour.
      const bool primary = k == 0;
      const bool over = static_cast<int>(k) == overAct;
      if (primary) {
        fg->AddRectFilled(acts[k].p0, acts[k].p1, theme::withAlpha(theme::primaryFace(P.hot, over ? 1 : 0), alpha), theme::radius());
      } else {
        const ImU32 base = theme::popupBg(P);
        fg->AddRectFilled(acts[k].p0, acts[k].p1, theme::withAlpha(over ? theme::mix(base, P.text, 0.10f) : theme::mix(base, P.text, 0.04f), alpha), theme::radius());
        fg->AddRect(acts[k].p0, acts[k].p1, theme::withAlpha(P.lineStrong, alpha), theme::radius());
      }
      const char* bl = i18n::tr(t.actions[k].label.c_str());
      const ImVec2 bs = a.fontRegular->CalcTextSizeA(fsz, 1e9f, 0, bl);
      fg->AddText(a.fontRegular, fsz, ImVec2(std::round((acts[k].p0.x + acts[k].p1.x - bs.x) * 0.5f), std::round((acts[k].p0.y + acts[k].p1.y - bs.y) * 0.5f)),
                  theme::withAlpha(primary ? theme::primaryFaceText(P.hot) : P.text, alpha), bl);
    }
    const float lampH = t.actions.empty() ? 0.0f : 28.0f;  // (the lamp and the text keep to the card's first rows)
    const float textW = c1.x - c0.x - 30 - 46;
    const bool oneLine = c.lead.empty() && oneLineText(a.fontRegular, fsz, c.rest, textW);
    // The lamp beside the first line (a one-line card: its middle, as before).
    const ImVec2 lc(c0.x + 18, oneLine ? (c0.y + c1.y - lampH) * 0.5f : std::round(c0.y + 9 + lineH * 0.5f));
    if (copied) {  // a tick in place of the lamp
      ui::drawIconFit(fg, ui::Icon::Check, ImVec2(lc.x - 5.5f, lc.y - 4.5f), ImVec2(lc.x + 5.5f, lc.y + 4.5f), theme::withAlpha(P.led, alpha));
    } else {
      fg->AddCircleFilled(lc, 4.0f, theme::withAlpha(lamp, alpha), 12);
    }
    const char* shown = c.rest.c_str();
    const ImU32 tc = theme::withAlpha(copied ? P.text : t.error ? theme::mix(P.danger, P.text, 0.35f) : P.text, alpha);
    if (oneLine) {
      theme::textEllipsis(fg, a.fontRegular, fsz, ImVec2(c0.x + 30, std::round((c0.y + c1.y - lampH - fsz) * 0.5f) - 1), textW + 1, tc, shown);
    } else {
      const ImVec4 clip(c0.x, c0.y + 6, c1.x, c1.y - 9 - lampH);  // (where the last line ends: nothing of a further one)
      const float restWrap = textW + 0.5f;  // (the half pixel its height allows for too: a text just as wide as the card stays on its line)
      float ty0 = c0.y + 9;
      if (!c.lead.empty()) {
        fg->AddText(a.fontBold, fsz, ImVec2(c0.x + 30, ty0), tc, c.lead.c_str(), nullptr, textW, &clip);
        ty0 += c.leadH;
      }
      gToastText.push_back(ImVec2(a.fontRegular->CalcTextSizeA(fsz, 1e9f, restWrap, shown).y, clip.w - ty0));
      fg->AddText(a.fontRegular, fsz, ImVec2(c0.x + 30, ty0), tc, shown, nullptr, restWrap, &clip);
    }
    // Copy glyph (hovered) and close glyph.
    const ImU32 glyph = theme::withAlpha(P.textDim, alpha * (hov ? 1.0f : 0.55f));
    if (hov && !copied) ui::drawIcon(fg, ui::Icon::Clone, ImVec2(c1.x - 34, xc.y), 11, glyph);
    if (t.closable) ui::drawIcon(fg, ui::Icon::Close, xc, 10, overClose ? theme::withAlpha(P.text, alpha) : glyph);
    if (lift) ImGui::End();
  }
  if (lift) return;
  fg->PopClipRect();
  ImGui::End();
}

void layoutAboveCards() {
  // The cards' window in front of every window of the main viewport (as the foreground list kept them), then every
  // tooltip in front of the cards: a hovered tooltip is never covered by a notification.
  if (gCardsOnTop && gCardsOnTop->WasActive) ImGui::BringWindowToDisplayFront(gCardsOnTop);
  gCardsOnTop = nullptr;
  ImVector<ImGuiWindow*> tips;
  for (ImGuiWindow* w : GImGui->Windows)
    if ((w->Flags & ImGuiWindowFlags_Tooltip) && w->Active && !w->Hidden) tips.push_back(w);
  for (ImGuiWindow* w : tips) ImGui::BringWindowToDisplayFront(w);
}

std::string devClipsKeyBox() { return gKeyBoxText; }

}  // namespace gl
