// Gridline — K-482 H5: the help card. See HelpCard.h.
#include "HelpCard.h"
#include "../core/Motion.h"  // K-475 A1

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>

#include "../../third_party/imgui/imgui_internal.h"
#include "../core/GsfHelp.h"
#include "../core/GsfPath.h"
#include "../core/I18n.h"
#include "App.h"
#include "GsfLive.h"
#include "HelpWindow.h"
#include "Keys.h"
#include "PluginUI.h"
#include "Theme.h"
#include "Widgets.h"
#include "../core/ClampSafe.h"

namespace gl::helpcard {
namespace {

bool gOpen = false;
std::string gPath;              // the element (or window) the card is for
const char* gType = nullptr;    // H7: the control type its library widget tagged it with (a gsf::types pointer), or none
std::string gPlugin;            // #52: the plugin type of the parameter it edits (an effect or channel window's control), or ""
std::string gTitle;             // its name, when the opener knows it (a menu row's label)
ImVec2 gAnchorMin, gAnchorMax;  // its rectangle on screen
int gPending = 0;               // frames left to find the element under the pointer (F1)
ImVec2 gCardMin, gCardMax;      // the card as last drawn
double gFlashUntil = 0.0;       // "Show me": the element's outline pulses until then
int gOpenFrame = -1;
bool gMeasured = false;         // the card was drawn once (its size is known)
bool gArmed = false;            // the pointer has been near the card or its element (moving away then closes it)
bool gWhats = false;            // What's this? is on
bool gWhatsClick = false;       // its click this frame (taken from the widgets under the overlay)
bool gPointerHidden = false;    // the pointer is parked off screen for the widgets this frame
ImVec2 gWhatsMouse;             // where it really is
ImGuiContext* gOwner = nullptr;  // K-621: the window (its ImGui context) the state above belongs to
bool elsewhere() { return gOwner && gOwner != ImGui::GetCurrentContext(); }
// The current window takes the card: what another window showed closes.
void take() {
  if (elsewhere()) gOpen = gWhats = gWhatsClick = gPointerHidden = false, gPending = 0;
  gOwner = ImGui::GetCurrentContext();
}

}  // namespace

// ---- topic text, shared with the Help window (HelpCard.h, helpcard::text) ----
namespace text {

// "addFolder" / "strip[#mixer:3]" -> "Add folder" / "Strip": a name for an element with no topic
std::string nameOf(const std::string& path) {
  std::string seg = path;
  int depth = 0;
  size_t cut = 0;
  for (size_t i = 0; i < path.size(); ++i) {
    depth += path[i] == '[' ? 1 : path[i] == ']' ? -1 : 0;
    if (path[i] == '/' && depth == 0) cut = i + 1;
  }
  seg = path.substr(cut);
  if (const size_t b = seg.find('['); b != std::string::npos) seg = seg.substr(0, b);
  if (const size_t c = seg.find(':'); c != std::string::npos) seg = seg.substr(c + 1);
  std::string out;
  for (size_t i = 0; i < seg.size(); ++i) {
    const char ch = seg[i];
    if (std::isupper(static_cast<unsigned char>(ch)) && i > 0) out += ' ', out += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    else if (ch == '.' || ch == '_') out += ' ';
    else out += ch;
  }
  if (!out.empty()) out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
  return out;
}

// A number and its unit stay on one line ("+24 dB", "200 Hz", "16 bars"): a no-break space between them.
std::string keepUnits(std::string s) {
  static const char* const kUnits[] = {"dB", "Hz", "kHz", "ms", "s", "%", "smp", "st", "ct", "bar", "bars", "beat", "beats", "BPM", "steps", "semitones", "cents"};
  for (size_t i = 1; i + 1 < s.size(); ++i) {
    if (s[i] != ' ' || !std::isdigit(static_cast<unsigned char>(s[i - 1]))) continue;
    for (const char* u : kUnits) {
      const size_t n = std::strlen(u);
      const size_t e = i + 1 + n;
      if (s.compare(i + 1, n, u) == 0 && (e == s.size() || !std::isalnum(static_cast<unsigned char>(s[e])))) {
        s.replace(i, 1, "\xC2\xA0");
        break;
      }
    }
  }
  return s;
}

// A body line as shown: **bold** marks dropped, {cmd:id} as its key, [[path]] as the topic's title.
std::string shownLine(const gsf::help::TopicSet& ts, std::string s) {
  for (size_t p; (p = s.find("**")) != std::string::npos;) s.erase(p, 2);
  for (size_t p; (p = s.find("{cmd:")) != std::string::npos;) {
    const size_t e = s.find('}', p);
    if (e == std::string::npos) break;
    const std::string id = s.substr(p + 5, e - p - 5);
    const char* key = keys::label(id.c_str());
    s.replace(p, e - p + 1, key ? key : i18n::tr("(no key)"));
  }
  for (size_t p; (p = s.find("[[")) != std::string::npos;) {
    const size_t e = s.find("]]", p);
    if (e == std::string::npos) break;
    const std::string id = s.substr(p + 2, e - p - 2);
    const gsf::help::Topic* t = ts.find(id);
    s.replace(p, e - p + 2, t ? i18n::trHelp(t->id, t->title) : nameOf(id));
  }
  return s;
}

// One gap between paragraphs, the summary and the body alike (the caption keeps a larger one).
void paragraphGap() { ImGui::Dummy(ImVec2(0, std::round(3.0f * ImGui::GetFontSize() / theme::kFontBody))); }

// `gapBefore`: a paragraph gap before the first paragraph too (the body follows a summary).
void bodyText(const gsf::help::TopicSet& ts, const gsf::help::Topic& t, bool gapBefore, const std::string& path, const std::string& plugin) {
  const std::vector<std::string> paras = t.paragraphs();
  for (size_t pi = 0; pi < paras.size(); ++pi) {
    // H10: a paragraph is one text in help.pot (a translation may wrap and order its lines freely), so it is
    // translated whole, then split into lines as the English is
    const std::string para = gsf::help::fillNumbers(i18n::trHelp(t.id, paras[pi]), t.id, path, plugin);
    // a paragraph's lines are one text (the file wraps them); a line starting "- " is a list item of its own
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= para.size()) {
      size_t nl = para.find('\n', start);
      if (nl == std::string::npos) nl = para.size();
      const std::string line = para.substr(start, nl - start);
      if (line.rfind("- ", 0) == 0 || lines.empty()) lines.push_back(line);
      else lines.back() += " " + line;
      start = nl + 1;
    }
    if (pi > 0 || gapBefore) paragraphGap();
    for (std::string line : lines) {
      if (line.rfind("- ", 0) == 0) line = "\xE2\x80\xA2 " + line.substr(2);
      ImGui::TextWrapped("%s", keepUnits(shownLine(ts, line)).c_str());
    }
  }
}

void caption(const char* text) {
  ImGui::Dummy(ImVec2(0, std::round(6.0f * ImGui::GetFontSize() / theme::kFontBody)));  // (more than a paragraph gap)
  ImGui::PushFont(app().fontMono, theme::kFontCaption);
  ImGui::TextColored(theme::vec(theme::pal().textDim), "%s", text);
  ImGui::PopFont();
}

}  // namespace text
using namespace text;

void openAtPointer() {
  take();
  if (gOpen) {  // F1 again: close (the Help window takes this over in H6)
    close();
    return;
  }
  gPending = 3;
  gsf::live::request(4);
}

void open(const std::string& path, ImVec2 anchorMin, ImVec2 anchorMax, const std::string& title) {
  take();
  gOpen = true;
  gPath = path;
  gType = nullptr;  // H7: the element's control type, from the frame it was found in (F1 reads the last named one)
  gPlugin.clear();
  for (const std::vector<gsf::live::Rec>* recs : {&gsf::live::lastNamed(), &gsf::live::frame()})
    for (const gsf::live::Rec& r : *recs) {
      if (!gType && r.type && r.path == path) gType = r.type;
      if (gPlugin.empty() && r.pid.owner && r.path == path) gPlugin = pui::pluginTypeOfParam(r.pid);  // #52
    }
  gTitle = title;
  gAnchorMin = anchorMin, gAnchorMax = anchorMax;
  gOpenFrame = ImGui::GetFrameCount();
  gFlashUntil = 0.0;
  gMeasured = false;
  gArmed = false;
}

void showMe(const std::string& path, ImVec2 anchorMin, ImVec2 anchorMax) {
  open(path, anchorMin, anchorMax);
  gFlashUntil = ImGui::GetTime() + 1.2;
}

void close() {
  gOpen = false;
  gPending = 0;
  gPath.clear();
  gType = nullptr;
  gPlugin.clear();
}

bool isOpen() { return gOpen && !elsewhere(); }
void windowGone() {
  if (gOwner != ImGui::GetCurrentContext()) return;
  close();
  gWhats = gWhatsClick = gPointerHidden = false;
  gOwner = nullptr;
}

void setWhatsThis(bool on) {
  if (!on && elsewhere()) return;
  take();
  gWhats = on;
  if (on) gsf::live::request(2);
}
bool whatsThis() { return gWhats && !elsewhere(); }

namespace {
ImVec2 gMenuMin, gMenuMax;  // the control a context menu opened on
ImGuiID gMenuItem = 0;      // its ImGui id
std::string gMenuPath;      // its path, once a named frame has it
bool gMenuSeen = false;     // dev: the menu's geometry on its first visible frame, and its latest
int gMenuClamped = 0;       // dev: times the safety net moved a menu (expected 0)
ImVec4 gMenuFirst, gMenuNow;
}  // namespace

void noteMenuOwner(ImVec2 itemMin, ImVec2 itemMax) {
  gMenuMin = itemMin, gMenuMax = itemMax;
  gMenuItem = ImGui::GetItemID();
  gMenuPath.clear();
  gMenuSeen = false;
  gsf::live::request(3);  // the menu's first frames name the control
}

std::string menuGeometry() {
  if (!gMenuSeen) return "none";
  char buf[160];
  std::snprintf(buf, sizeof buf, "first %.0f %.0f %.0f %.0f now %.0f %.0f %.0f %.0f clamped %d", gMenuFirst.x, gMenuFirst.y, gMenuFirst.z,
                gMenuFirst.w, gMenuNow.x, gMenuNow.y, gMenuNow.z, gMenuNow.w, gMenuClamped);
  return buf;
}

void noteMenuOwnerPath(const std::string& path) {
  if (path == gMenuPath && gMenuItem == 0) return;
  ImGuiContext& g = *ImGui::GetCurrentContext();
  const ImVec2 at = g.BeginPopupStack.empty() ? ImGui::GetIO().MousePos : g.BeginPopupStack.back().OpenPopupPos;
  gMenuMin = ImVec2(at.x - 1, at.y - 1), gMenuMax = ImVec2(at.x + 1, at.y + 1);
  gMenuItem = 0;
  gMenuPath = path;
  gMenuSeen = false;
}

void menuRow(const char* label) {
  if (app().embedded && gsf::live::topics().size() == 0) return;  // K-621: a single-plugin file carries no help texts
  {  // dev: the menu's geometry (its first visible frame, and now)
    ImGuiWindow* mw = ImGui::GetCurrentWindow();
    const ImVec4 geom(mw->Pos.x, mw->Pos.y, mw->Size.x, mw->Size.y);
    if (!mw->Hidden && mw->HiddenFramesCannotSkipItems == 0 && mw->HiddenFramesCanSkipItems == 0) {
      if (!gMenuSeen) gMenuFirst = geom, gMenuSeen = true;
      gMenuNow = geom;
    }
  }
  if (gMenuPath.empty()) {
    // the control by its id, else by its rectangle; never the menu itself (a context popup's own record carries the
    // control's id and rectangle)
    auto inMenu = [](const std::string& path) {
      std::string cur;
      int depth = 0;
      for (size_t i = 0; i <= path.size(); ++i) {
        const char c = i < path.size() ? path[i] : '/';
        depth += c == '[' ? 1 : c == ']' ? -1 : 0;
        if (c == '/' && depth == 0) {
          if (cur == "menu" || cur.rfind("menu[", 0) == 0) return true;
          cur.clear();
        } else {
          cur += c;
        }
      }
      return false;
    };
    // (only from a whole frame: in the one being drawn the control has the widget's name, "fader", until its window
    // names it, "volume")
    const bool whole = gsf::live::lastNamedWhole();
    for (const gsf::live::Rec& r : gsf::live::lastNamed())
      if (whole && gMenuItem && r.id == gMenuItem && !inMenu(r.path)) gMenuPath = r.path;
    if (whole && gMenuPath.empty())
      for (const gsf::live::Rec& r : gsf::live::lastNamed())
        if (!inMenu(r.path) && std::fabs(r.min.x - gMenuMin.x) < 0.5f && std::fabs(r.min.y - gMenuMin.y) < 0.5f &&
            std::fabs(r.max.x - gMenuMax.x) < 0.5f && std::fabs(r.max.y - gMenuMax.y) < 0.5f)
          gMenuPath = r.path;
    if (gMenuPath.empty()) gsf::live::request(2);  // (not named yet: ask again while the menu is open)
  }
  // The row is there from the menu's first frame, worded from what the opener knows (the control's name, as the
  // menu's header shows it), so the menu has its final size and place at once; the path is found meanwhile.
  std::string text = i18n::tr("Help: %s");
  std::string name = label && *label ? std::string(label) : !gMenuPath.empty() ? nameOf(gMenuPath) : std::string();
  if (const size_t at = text.find("%s"); at != std::string::npos) {
    if (name.empty()) text = i18n::tr("Help");
    else text.replace(at, 2, name);
  }
  ImGui::Separator();
  const char* key = keys::label("help.context");
  if (ImGui::MenuItem(text.c_str(), key)) {
    if (!gMenuPath.empty()) {
      open(gMenuPath, gMenuMin, gMenuMax, gsf::live::topics().own(gMenuPath) ? std::string() : name);
    } else {  // (clicked before its path was known: the smallest named element under the control)
      const ImVec2 c((gMenuMin.x + gMenuMax.x) * 0.5f, (gMenuMin.y + gMenuMax.y) * 0.5f);
      const gsf::live::Rec* best = nullptr;
      float bestArea = 0.0f;
      for (const gsf::live::Rec& r : gsf::live::lastNamed()) {
        if (c.x < r.min.x || c.x > r.max.x || c.y < r.min.y || c.y > r.max.y || r.path.find("/menu") != std::string::npos) continue;
        const float area = (r.max.x - r.min.x) * (r.max.y - r.min.y);
        if (!best || area < bestArea) best = &r, bestArea = area;
      }
      if (best) open(best->path, gMenuMin, gMenuMax, name);
    }
  }
  gsf::live::item("help");
  // Safety net: keep the menu inside the work area (with the row there from the first frame it does not grow, so
  // this does not fire; ImGui places a popup only as it appears).
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const ImVec2 pad = ImGui::GetStyle().DisplaySafeAreaPadding;  // (ImGui's own margin for popups)
  const float right = vp->WorkPos.x + vp->WorkSize.x - pad.x, bottom = vp->WorkPos.y + vp->WorkSize.y - pad.y;
  ImVec2 pos = w->Pos;
  if (pos.x + w->Size.x > right) pos.x = std::max(vp->WorkPos.x, right - w->Size.x);
  if (pos.y + w->Size.y > bottom) pos.y = std::max(vp->WorkPos.y, bottom - w->Size.y);
  if (pos.x != w->Pos.x || pos.y != w->Pos.y) ImGui::SetWindowPos(pos), ++gMenuClamped;
}

std::string describe() {
  if (!gOpen) return gPending > 0 ? "pending" : "closed";
  const std::vector<const gsf::help::Topic*> chain = gsf::live::topics().resolve(gPath, {}, gType, gPlugin);
  std::string ids;
  for (const gsf::help::Topic* t : chain) ids += (ids.empty() ? "" : " > ") + t->id;
  return "open " + gPath + " | " + (chain.empty() ? (gTitle.empty() ? nameOf(gPath) : gTitle) : gsf::help::fillNumbers(i18n::trHelp(chain[0]->id, chain[0]->title), chain[0]->id, gPath, gPlugin)) + " | " + ids;
}

void frameBegin() {
  if (elsewhere()) return;
  ImGuiIO& io = ImGui::GetIO();
  gWhatsClick = false;
  if (gWhats) {
    gsf::live::request(2);  // What's this? reads every frame's names
    // Over the overlay, the mouse belongs to What's this?: no control under it sees a press, a release or the wheel,
    // even one that tests the pointer against its own rectangle.
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    if (g.HoveredWindow && std::strcmp(g.HoveredWindow->Name, "##whatsthis") == 0) {
      gWhatsClick = io.MouseClicked[ImGuiMouseButton_Left];
      for (int b = 0; b < 3; ++b) {
        io.MouseClicked[b] = io.MouseDown[b] = io.MouseReleased[b] = io.MouseDoubleClicked[b] = false;
        io.MouseClickedCount[b] = 0;
        io.MouseDownDuration[b] = -1.0f;
      }
      io.MouseWheel = io.MouseWheelH = 0.0f;
      // and no control sees the pointer at all (nothing looks hovered): it is parked off screen until draw()
      gWhatsMouse = io.MousePos;
      io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
      gPointerHidden = true;
    }
  }
  if (gPending > 0) {  // F1: the element under the pointer, from the frame just named
    // ImGui's hovered item first (an element whose own hover test is its rectangle can sit under another window)
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    const std::vector<gsf::live::Rec>& recs = gsf::live::lastNamed();  // (the app may draw more than one ImGui frame per frame)
    const gsf::live::Rec* hit = nullptr;
    for (const gsf::live::Rec& r : recs)
      if (r.id && (r.id == g.HoveredId || r.id == g.HoveredIdPreviousFrame)) hit = &r;
    if (!hit && gPending == 1)  // after the frames asked for: the element that saw itself hovered
      for (const gsf::live::Rec& r : recs)
        if (r.hovered) hit = &r;
    if (hit) {
      open(hit->path, hit->min, hit->max);
      gPending = 0;
    } else if (--gPending == 0) {
      // nothing named under the pointer: the smallest named element containing it, else nothing
      const gsf::live::Rec* best = nullptr;
      float bestArea = 0.0f;
      for (const gsf::live::Rec& r : recs) {
        if (io.MousePos.x < r.min.x || io.MousePos.x > r.max.x || io.MousePos.y < r.min.y || io.MousePos.y > r.max.y) continue;
        const float area = (r.max.x - r.min.x) * (r.max.y - r.min.y);
        if (!best || area < bestArea) best = &r, bestArea = area;
      }
      if (best) open(best->path, best->min, best->max);
    }
  }
}

namespace {
// What's this?: a clear window over everything takes the pointer (nothing under it is hovered or clicked); the
// element of the topmost window under the pointer is outlined, and a click opens its card.
void drawWhatsThis(App& a) {
  ImGuiIO& io = ImGui::GetIO();
  const float s = ImGui::GetFontSize() / theme::kFontBody;
  const auto& P = theme::pal();
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  static const char* const kOverlay = "##whatsthis";
  ImGui::SetNextWindowPos(vp->Pos);
  ImGui::SetNextWindowSize(vp->Size);
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDocking |
                                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollWithMouse;
  ImGui::Begin(kOverlay, nullptr, flags);
  ImGuiWindow* overlay = ImGui::GetCurrentWindow();
  ImGui::BringWindowToDisplayFront(overlay);
  const bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  ImGui::End();
  // the window ImGui would hover without the overlay (its own rules: input-less layers are skipped)
  ImGuiID top = 0;
  if (over) {
    const ImGuiWindowFlags saved = overlay->Flags;
    overlay->Flags |= ImGuiWindowFlags_NoMouseInputs;
    ImGuiWindow* under = nullptr;
    ImGui::FindHoveredWindowEx(io.MousePos, false, &under, nullptr);
    overlay->Flags = saved;
    if (under && std::strcmp(under->RootWindow ? under->RootWindow->Name : under->Name, "##helpcard") != 0)
      top = under->RootWindow ? under->RootWindow->ID : under->ID;
  }
  const gsf::live::Rec* hit = nullptr;
  float hitArea = 0.0f;
  if (over && top)
    for (const gsf::live::Rec& r : gsf::live::lastNamed()) {
      if (r.window != top || io.MousePos.x < r.min.x || io.MousePos.x > r.max.x || io.MousePos.y < r.min.y || io.MousePos.y > r.max.y) continue;
      const float area = (r.max.x - r.min.x) * (r.max.y - r.min.y);
      if (area > 0.0f && (!hit || area < hitArea)) hit = &r, hitArea = area;
    }
  ImDrawList* fg = ImGui::GetForegroundDrawList();
  if (hit) {  // its outline: the accent when it has a topic of its own, dim when it shows its window's
    const bool own = gsf::live::topics().ownOrPlugin(hit->path, hit->pid.owner ? pui::pluginTypeOfParam(hit->pid) : std::string()) != nullptr;
    // (no topic of its own: a thin, faint ring, weaker than the accent one in both themes)
    fg->AddRect(ImVec2(hit->min.x - 2, hit->min.y - 2), ImVec2(hit->max.x + 2, hit->max.y + 2), own ? P.accent : theme::withAlpha(P.textDim, 0.45f),
                theme::radius(), 0, own ? std::max(1.0f, std::round(1.5f * s)) : std::max(1.0f, std::round(1.0f * s)));
    if (gWhatsClick) open(hit->path, hit->min, hit->max);
  }
  if (over && !gOpen) {  // the pointer carries a question mark (not while a card is open: it would sit on the card)
    const float r = std::round(7.0f * s);
    const ImVec2 c(io.MousePos.x + std::round(16.0f * s), io.MousePos.y + std::round(16.0f * s));
    fg->AddCircleFilled(c, r, P.accent);
    ImGui::PushFont(a.fontBold, theme::kFontCaption);
    const ImVec2 q = ImGui::CalcTextSize("?");
    fg->AddText(ImVec2(c.x - q.x * 0.5f, c.y - q.y * 0.5f), P.paper, "?");
    ImGui::PopFont();
  }
  // the mode's notice: a pill at the bottom of the work area (above the status line), in the popups' colours
  const std::string strip = i18n::tr("What's this? \xC2\xB7 click anything \xC2\xB7 Esc to leave");
  ImGui::PushFont(a.fontRegular, theme::kFontCaption);
  const ImVec2 ts = ImGui::CalcTextSize(strip.c_str());
  const ImVec2 pad(std::round(12.0f * s), std::round(6.0f * s));
  const float dot = std::round(4.0f * s), dotGap = std::round(8.0f * s);
  const float w = ts.x + 2 * pad.x + 2 * dot + dotGap, h = ts.y + 2 * pad.y;
  const float bottom = vp->WorkPos.y + vp->WorkSize.y - std::round((theme::kStatusBarH + 8.0f) * s);
  const ImVec2 sMin(std::round(vp->WorkPos.x + (vp->WorkSize.x - w) * 0.5f), std::round(bottom - h));
  const ImVec2 sMax(sMin.x + w, sMin.y + h);
  fg->AddRectFilled(sMin, sMax, ImGui::GetColorU32(ImGuiCol_PopupBg), h * 0.5f);
  fg->AddRect(sMin, sMax, P.lineStrong, h * 0.5f, 0, 1.0f);
  fg->AddCircleFilled(ImVec2(sMin.x + pad.x + dot, sMin.y + h * 0.5f), dot, P.accent);
  fg->AddText(ImVec2(sMin.x + pad.x + 2 * dot + dotGap, sMin.y + pad.y), P.text, strip.c_str());
  ImGui::PopFont();
}
}  // namespace

void draw(App& a) {
  if (elsewhere()) return;
  ImGuiIO& io = ImGui::GetIO();
  if (gPointerHidden) io.MousePos = gWhatsMouse, gPointerHidden = false;  // (every other window has drawn)
  // Esc: an open card first, then What's this?
  bool escClosesCard = false;
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    if (gOpen) escClosesCard = true;
    else if (gWhats) gWhats = false;
  }
  if (gWhats) drawWhatsThis(a);
  if (!gOpen) return;
  const gsf::help::TopicSet& ts = gsf::live::topics();
  const std::vector<const gsf::help::Topic*> chain = ts.resolve(gPath, {}, gType, gPlugin);
  const float s = ImGui::GetFontSize() / theme::kFontBody;  // the UI scale
  // fitted to its text: 240 to 380 logical px wide (wrapped at the widest)
  const float minW = std::round(240.0f * s), maxW = std::round(380.0f * s);
  const float padX = std::round(12.0f * s), padY = std::round(10.0f * s), gap = std::round(6.0f * s), margin = std::round(4.0f * s);
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const ImVec2 wMin(vp->WorkPos.x + margin, vp->WorkPos.y + margin);
  const ImVec2 wMax(vp->WorkPos.x + vp->WorkSize.x - margin, vp->WorkPos.y + vp->WorkSize.y - margin);
  // never over the element (or its label beside it): below it, left edges aligned; else above; else beside.
  // The first frame measures the card off screen (its size is known from the second).
  const ImVec2 sz(gCardMax.x - gCardMin.x, gCardMax.y - gCardMin.y);
  ImVec2 pos(-10000.0f, -10000.0f);
  if (gMeasured) {
    const float alignedX = gl::clampSafe(gAnchorMin.x, wMin.x, std::max(wMin.x, wMax.x - sz.x));
    if (gAnchorMax.y + gap + sz.y <= wMax.y) {
      pos = ImVec2(alignedX, gAnchorMax.y + gap);
    } else if (gAnchorMin.y - gap - sz.y >= wMin.y) {
      pos = ImVec2(alignedX, gAnchorMin.y - gap - sz.y);
    } else {
      float x = gAnchorMax.x + gap;
      if (x + sz.x > wMax.x) x = gAnchorMin.x - gap - sz.x;
      pos = ImVec2(gl::clampSafe(x, wMin.x, std::max(wMin.x, wMax.x - sz.x)), gl::clampSafe(gAnchorMin.y, wMin.y, std::max(wMin.y, wMax.y - sz.y)));
    }
  }
  ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
  ImGui::SetNextWindowSizeConstraints(ImVec2(minW, 0), ImVec2(maxW, wMax.y - wMin.y));
  const auto& P = theme::pal();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padX, padY));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, theme::radiusLg());
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_PopupBg));
  ImGui::PushStyleColor(ImGuiCol_Border, theme::vec(P.lineStrong));
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoCollapse;
  static const char* const kWindow = "##helpcard";
  bool closeNow = false;
  if (ImGui::Begin(kWindow, nullptr, flags)) {
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    gsf::live::Scope scope("helpCard");
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + maxW - 2 * padX);  // wrap at the widest; narrower text keeps the card narrow
    const gsf::help::Topic* top = chain.empty() ? nullptr : chain[0];
    // the element's own topic, or (none) the topic of the part or window it is in, under that one's title
    const bool own = top && gsf::live::topics().ownOrPlugin(gPath, gPlugin) == top;
    ImGui::PushFont(a.fontBold, theme::kFontTitle);
    ImGui::TextWrapped("%s", own ? gsf::help::fillNumbers(i18n::trHelp(top->id, top->title), top->id, gPath, gPlugin).c_str()  // #52: "Band 2 gain"
                             : !gTitle.empty() ? gTitle.c_str() : nameOf(gPath).c_str());
    ImGui::PopFont();
    if (top) {
      if (!own) {  // no topic of its own: the part or window it is in, as a relation ("In the Mixer")
        std::string in = i18n::tr("In the %s");  // (a translation may put the name anywhere)
        if (const size_t at = in.find("%s"); at != std::string::npos) in.replace(at, 2, i18n::trHelp(top->id, top->title));
        caption(in.c_str());
      }
      if (!top->summary.empty()) ImGui::TextWrapped("%s", keepUnits(gsf::help::fillNumbers(i18n::trHelp(top->id, top->summary), top->id, gPath, gPlugin)).c_str());
      if (!top->body.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textDim));
        bodyText(ts, *top, !top->summary.empty(), gPath, gPlugin);
        ImGui::PopStyleColor();
      }
      if (!top->commands.empty()) {
        caption(i18n::tr("Keys"));
        for (const std::string& c : top->commands) {
          const gsf::help::Topic* ct = ts.find("cmd:" + c);
          const char* key = keys::label(c.c_str());
          ImGui::TextUnformatted(ct ? i18n::trHelp(ct->id, ct->title) : c.c_str());
          ImGui::SameLine(0, std::round(16.0f * s));
          ImGui::TextColored(theme::vec(P.textDim), "%s", key ? key : i18n::tr("(no key)"));
        }
      }
      if (chain.size() > 1) {  // the control type's topic: how to use it
        caption(i18n::tr("How to use"));
        if (!chain[1]->summary.empty()) ImGui::TextWrapped("%s", keepUnits(i18n::trHelp(chain[1]->id, chain[1]->summary)).c_str());
        ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textDim));
        bodyText(ts, *chain[1], !chain[1]->summary.empty());
        ImGui::PopStyleColor();
      }
      if (!top->related.empty()) {
        caption(i18n::tr("Related"));
        for (const std::string& r : top->related) {
          const gsf::help::Topic* rt = ts.find(r);
          const std::string label = rt ? std::string(i18n::trHelp(rt->id, rt->title)) : nameOf(r);
          ImGui::PushID(r.c_str());
          ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.accent));
          if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_None, ImVec2(ImGui::CalcTextSize(label.c_str()).x, 0))) {
            const gsf::live::Rec* rr = gsf::live::find(r);
            gPath = r;
            gType = rr ? rr->type : nullptr;
            gPlugin = rr && rr->pid.owner ? pui::pluginTypeOfParam(rr->pid) : std::string();
            if (rr) gAnchorMin = rr->min, gAnchorMax = rr->max;
          }
          ImGui::PopStyleColor();
          gsf::live::item("related", {});
          ImGui::PopID();
        }
      }
    }
    ImGui::Dummy(ImVec2(0, std::round(11.0f * s) - ImGui::GetStyle().ItemSpacing.y));  // 10-12 px above the buttons
    if (gAnchorMax.x > gAnchorMin.x) {
      if (ui::PrimaryButton("Show me")) gFlashUntil = ImGui::GetTime() + 1.2;
      gsf::live::item("showMe");
      ImGui::SameLine();
    }
    if (ui::TextButton("More help...")) helpwindow::open(top ? top->id : std::string()), closeNow = true;  // H6: the Help window
    gsf::live::item("moreHelp");
    ImGui::SameLine();
    if (ui::TextButton("Close")) closeNow = true;
    gsf::live::item("close");
    ImGui::PopTextWrapPos();
    gCardMin = ImGui::GetWindowPos();
    gCardMax = ImVec2(gCardMin.x + ImGui::GetWindowWidth(), gCardMin.y + ImGui::GetWindowHeight());
    if (!gMeasured && ImGui::GetFrameCount() > gOpenFrame + 1) gMeasured = true;  // (ImGui fits a new window over its first frames)
  }
  ImGui::End();
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(3);
  // A tooltip is drawn over every window: the one of the element the card is about covered the card's title. It is left
  // out while it would lie on the card; the tooltips of the card's own buttons stay.
  if (!ImGui::IsMouseHoveringRect(gCardMin, gCardMax, false))
    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
      if (w->Active && !w->Hidden && (w->Flags & ImGuiWindowFlags_Tooltip) && w->Rect().Overlaps(ImRect(gCardMin, gCardMax)))
        ImGui::SetWindowHiddenAndSkipItemsForCurrentFrame(w);
  if (ImGui::GetTime() < gFlashUntil) {  // "Show me": the element's outline pulses
    const float alpha = 0.35f + 0.65f * motion::pulse(gFlashUntil - ImGui::GetTime(), 14.0);  // K-475 A1: steady under reduced motion
    ImU32 c = P.accent;
    c = (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(alpha * 255.0f) << IM_COL32_A_SHIFT);
    ImGui::GetForegroundDrawList()->AddRect(ImVec2(gAnchorMin.x - 3, gAnchorMin.y - 3), ImVec2(gAnchorMax.x + 3, gAnchorMax.y + 3), c,
                                            theme::radius(), 0, 2.0f * s);
  }
  // Esc, or the pointer well away from both the card and the element, closes it (not in its first frames)
  if (ImGui::GetFrameCount() > gOpenFrame + 2) {
    const float far = 120.0f * s;
    auto dist = [&](ImVec2 mn, ImVec2 mx) {
      const float dx = std::max({mn.x - io.MousePos.x, 0.0f, io.MousePos.x - mx.x});
      const float dy = std::max({mn.y - io.MousePos.y, 0.0f, io.MousePos.y - mx.y});
      return std::sqrt(dx * dx + dy * dy);
    };
    // Opened from a menu row the pointer can start far away: moving away counts once it has been near the card or
    // the element. A click outside the card closes it too.
    const bool near = dist(gCardMin, gCardMax) <= far || dist(gAnchorMin, gAnchorMax) <= far;
    if (near) gArmed = true;
    else if (gArmed) closeNow = true;
    const bool overCard = io.MousePos.x >= gCardMin.x && io.MousePos.x < gCardMax.x && io.MousePos.y >= gCardMin.y && io.MousePos.y < gCardMax.y;
    if (!overCard && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) && !gWhatsClick) closeNow = true;
  }
  if (closeNow || escClosesCard) close();
}

}  // namespace gl::helpcard
