// Gridline — K-482 H6: the Help window. See HelpWindow.h.
#include "HelpWindow.h"
#include "HelpDev.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "../../third_party/imgui/imgui_internal.h"
#include "../core/GsfHelp.h"
#include "../core/I18n.h"
#include "../core/PluginInfo.h"
#include "App.h"
#include "GsfLive.h"
#include "HelpCard.h"
#include "Keys.h"
#include "Theme.h"
#include "Widgets.h"

namespace gl::helpwindow {
namespace {

using namespace helpcard::text;
namespace help = gsf::help;

// Fixed texts, marked for the catalogue (N_) and translated where shown.
static const char* const kSearchHint = i18n::N_("Search help: a word, #tag, >command or window/");
static const char* const kStartTitle = i18n::N_("Help");
static const char* const kStartLead = i18n::N_("Search for any control, window or command, or pick a topic on the left.");
static const char* const kNothing = i18n::N_("Nothing matches \xE2\x80\x9C%s\xE2\x80\x9D");
static const char* const kNothingTip = i18n::N_("Try fewer letters, a tag such as #mixer, or browse by window.");

bool gOpen = false;
ImGuiContext* gOwner = nullptr;  // K-621: the window (its ImGui context) it was opened in; a plugin has one per instance
bool elsewhere() { return gOwner && gOwner != ImGui::GetCurrentContext(); }
char gQuery[256] = "";
std::string gLastQuery = "\x01";   // (forces the first search)
std::vector<help::Hit> gHits;
std::string gTopic;                // the topic in the reader ("" = the start page)
std::vector<std::string> gRecent;  // recently viewed, newest first
int gSel = -1;                     // selected result
bool gFocusSearch = false;
bool gScrollToSel = false;
int gOpenFrame = -1;
bool gCaretEnd = false;  // the field was focused from outside: caret after the text, nothing selected
bool gReload = false;
ImVec2 gSetSize(0, 0);    // dev: a size for the next frame
bool gTagsAll = false;   // every tag shown (wrapped); otherwise one line ending in "+N more"
bool gNarrowRead = false;  // narrow window: the reader in place of the list (Back returns)
bool gNarrow = false;      // the window is narrow this frame (one column)
ImGuiWindow* gWindow = nullptr;  // the window as last drawn (frameBegin: does it have the keys?)  // the query was set from outside: the field takes it (an active field keeps its own text)

void show(const std::string& id) {
  gTopic = id;
  if (id.empty()) return;
  if (id.rfind("page:", 0) == 0) return;  // (pages are not recent topics)
  gRecent.erase(std::remove(gRecent.begin(), gRecent.end(), id), gRecent.end());
  gRecent.insert(gRecent.begin(), id);
  if (gRecent.size() > 6) gRecent.resize(6);
}

// "mixer/inspector/input/trim" -> "Mixer" (the window's title, or a name from the path)
std::string windowOf(const help::TopicSet& ts, const std::string& id) {
  if (id.rfind("cmd:", 0) == 0) return i18n::tr("Command");
  if (id.rfind("type:", 0) == 0) return i18n::tr("Control type");
  if (id.find('/') == std::string::npos && id.find('[') == std::string::npos) return i18n::tr("Window");
  std::string root = id.substr(0, id.find('/'));
  if (root.rfind("plugin[", 0) == 0) {  // a plugin's parameter: the plugin's name ("FM Duo")
    const std::string type = root.substr(7, root.find(']') - 7);
    if (const PluginInfo* pi = findPlugin(type)) return pi->name;
  }
  if (const size_t b = root.find('['); b != std::string::npos) root = root.substr(0, b);
  if (const help::Topic* w = ts.find(root)) return i18n::trHelp(w->id, w->title);
  return nameOf(root);
}

// "mixer/inspector/input/trim" -> "Mixer › Inspector › Input" (the topic's place, its own name left out)
std::string placeOf(const help::TopicSet& ts, const std::string& id) {
  if (id.rfind("cmd:", 0) == 0 || id.rfind("type:", 0) == 0) return windowOf(ts, id);
  std::string out, prefix;
  int depth = 0;
  size_t start = 0;
  std::vector<std::string> segs;
  for (size_t i = 0; i <= id.size(); ++i) {
    if (i < id.size()) depth += id[i] == '[' ? 1 : id[i] == ']' ? -1 : 0;
    if (i == id.size() || (id[i] == '/' && depth == 0)) segs.push_back(id.substr(start, i - start)), start = i + 1;
  }
  for (size_t k = 0; k + 1 < segs.size(); ++k) {
    prefix += (k ? "/" : "") + segs[k];
    const help::Topic* t = ts.find(prefix);
    if (!out.empty()) out += "  \xE2\x80\xBA  ";
    out += t ? std::string(i18n::trHelp(t->id, t->title)) : nameOf(segs[k]);
  }
  return out;
}

const char* kindName(const help::Topic& t) {
  if (t.kind == "window") return i18n::tr("Window");
  if (t.kind == "part") return i18n::tr("Part");
  if (t.kind == "command") return i18n::tr("Command");
  if (t.kind == "type") return i18n::tr("Control type");
  if (t.kind == "setting") return i18n::tr("Setting");
  if (t.kind == "menuRow") return i18n::tr("Menu row");
  return i18n::tr("Control");
}

// A small capsule: "#mixer" chips, kind tags, keycaps. Returns its width.
float capsule(ImDrawList* dl, ImFont* f, float fs, ImVec2 p, float h, const char* text, ImU32 bg, ImU32 fg, ImU32 border = 0, float pad = 0.9f) {
  const ImVec2 ts = f->CalcTextSizeA(fs, 1e9f, 0.0f, text);
  const float w = std::round(ts.x + h * pad);  // pad: of the height, both sides together (a quiet chip, no face: less)
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), bg, h * 0.5f);
  if (border) dl->AddRect(p, ImVec2(p.x + w, p.y + h), border, h * 0.5f);
  dl->AddText(f, fs, ImVec2(std::round(p.x + (w - ts.x) * 0.5f), theme::textTop(f, fs, p.y, h)), fg, text);
  return w;
}

// A mono heading over a group of rows ("RECENT").
void groupHeading(App& a, const char* text) {
  const auto& P = theme::pal();
  ImGui::Dummy(ImVec2(0, theme::kS2));
  const ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::GetWindowDrawList()->AddText(a.fontMono, theme::kFontLabel, ImVec2(p.x + theme::kS3, p.y), P.textFaint, text);
  ImGui::Dummy(ImVec2(0, theme::kFontLabel + theme::kS1));
}

// One row of the list: a title, the window it is in at the right, and (two-line rows) the summary under it.
bool listRow(App& a, const help::TopicSet& ts, const help::Topic& t, bool selected, bool twoLine, int index) {
  const auto& P = theme::pal();
  const float w = ImGui::GetContentRegionAvail().x;
  const float h = twoLine ? 46.0f : 30.0f;
  const ImVec2 r0 = ImGui::GetCursorScreenPos(), r1(r0.x + w, r0.y + h);
  ImGui::PushID(t.id.c_str());
  const bool click = ImGui::InvisibleButton("##row", ImVec2(w, h));
  gsf::live::item("result", {});
  ImGui::PopID();
  const bool hov = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (selected) {
    dl->AddRectFilled(r0, r1, P.surface700, 6.0f);
    dl->AddRectFilled(ImVec2(r0.x, r0.y + 8), ImVec2(r0.x + 2, r1.y - 8), P.accent, 1.0f);
    if (gScrollToSel && index >= 0) ImGui::SetScrollHereY(0.5f), gScrollToSel = false;
  } else if (hov) {
    dl->AddRectFilled(r0, r1, P.surface800, 6.0f);
  }
  const float x = r0.x + theme::kS3, right = r1.x - theme::kS3;
  const std::string where = windowOf(ts, t.id);
  const ImVec2 ws = ImGui::GetFont()->CalcTextSizeA(theme::kFontCaption, 1e9f, 0.0f, where.c_str());
  const float titleY = twoLine ? r0.y + 6 : theme::textTop(a.fontRegular, theme::kFontBody, r0.y, h);
  const float whereW = std::min(ws.x, (right - x) * 0.4f);
  theme::textEllipsis(dl, ImGui::GetFont(), theme::kFontCaption, ImVec2(right - whereW, titleY + 2), whereW, P.textFaint, where.c_str());
  theme::textEllipsis(dl, selected ? a.fontBold : a.fontRegular, theme::kFontBody, ImVec2(x, titleY), right - whereW - theme::kS3 - x,
                      selected || hov ? P.text : theme::mix(P.textDim, P.text, 0.5f), i18n::trHelp(t.id, t.title));
  if (twoLine && !t.summary.empty())
    theme::textEllipsis(dl, ImGui::GetFont(), theme::kFontCaption, ImVec2(x, r0.y + 26), right - x, P.textDim, i18n::trHelp(t.id, t.summary));
  return click;
}

void startPage(App& a) {
  const auto& P = theme::pal();
  ImGui::PushFont(a.fontBold, theme::kFontTitle);
  ImGui::TextUnformatted(i18n::tr(kStartTitle));
  ImGui::PopFont();
  ImGui::TextWrapped("%s", i18n::tr(kStartLead));
  struct Tip {
    const char* key;
    const char* what;
  };
  caption(i18n::tr("Search"));
  static const Tip kSearch[] = {{"#mixer", "topics with that tag"}, {">save", "commands and their keys"}, {"mixer/", "everything in one window"}};
  static const Tip kAnywhere[] = {{"help.context", "help for what the pointer is over"},
                                  {"help.whatsThis", "click anything to read about it"},
                                  {"help.shortcuts", "every command and its keys"}};
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // a syntax pill (mono) or a key (the shared keycaps), then what it does
  auto tipRow = [&](const char* cap, const char* what, bool key) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = 22.0f, col = 92.0f;
    if (key) ui::Keycaps(dl, cap, p.x + ui::KeycapsWidth(cap), p.y + h * 0.5f);
    else capsule(dl, a.fontMono, theme::kFontCaption, p, h, cap, P.surface800, P.text, P.line);
    theme::textEllipsis(dl, a.fontRegular, theme::kFontBody, ImVec2(p.x + col, theme::textTop(a.fontRegular, theme::kFontBody, p.y, h)),
                        ImGui::GetContentRegionAvail().x - col, P.textDim, what);
    ImGui::Dummy(ImVec2(0, h + 2));
  };
  for (const Tip& t : kSearch) tipRow(t.key, i18n::tr(t.what), false);
  caption(i18n::tr("Anywhere in Gridline"));
  for (const Tip& t : kAnywhere) {
    const char* key = keys::label(t.key);
    if (key && *key) tipRow(key, i18n::tr(t.what), true);  // (a command with no key is left out)
  }
}

// H6b: the Keys page: every command with its keys as they are bound now, by the window it works in; a command
// with a topic of its own opens it.
static const char* const kKeysPage = "page:keys";
static const char* const kKeysTitle = i18n::N_("Keyboard shortcuts");
static const char* const kKeysLead = i18n::N_("Every command and its keys as they are set now. Change them in Settings, Keys.");
void keysPage(App& a, const help::TopicSet& ts) {
  const auto& P = theme::pal();
  ImGui::PushFont(a.fontBold, theme::kFontTitle);
  ImGui::TextUnformatted(i18n::tr(kKeysTitle));
  ImGui::PopFont();
  ImGui::TextWrapped("%s", i18n::tr(kKeysLead));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float rowH = 24.0f;
  for (int c = 0; c < static_cast<int>(keys::Context::Count); ++c) {
    bool first = true;
    for (const keys::Command& cmd : keys::commands()) {
      if (static_cast<int>(cmd.context) != c) continue;
      const char* key = keys::label(cmd.id);
      if (!key || !*key) continue;  // (unbound commands: the Settings page lists them)
      if (first) caption(i18n::tr(keys::contextName(cmd.context))), first = false;
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float w = ImGui::GetContentRegionAvail().x;
      const help::Topic* ct = ts.find(std::string("cmd:") + cmd.id);
      ImGui::PushID(cmd.id);
      const bool click = ImGui::InvisibleButton("##key", ImVec2(w, rowH)) && ct;
      gsf::live::item("key", {});
      ImGui::PopID();
      const bool hov = ImGui::IsItemHovered();
      if (hov && ct) {  // a command with a topic: a hand and a quiet face say it opens
        dl->AddRectFilled(p, ImVec2(p.x + w, p.y + rowH), P.surface800, 4.0f);
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      }
      const float kw = ui::KeycapsWidth(key);
      ui::Keycaps(dl, key, p.x + w - 4, p.y + rowH * 0.5f);
      const char* name = i18n::tr(cmd.label);
      const float room = w - kw - 16 - (ct ? 20.0f : 0.0f);
      theme::textEllipsis(dl, a.fontRegular, theme::kFontBody, ImVec2(p.x + 4, theme::textTop(a.fontRegular, theme::kFontBody, p.y, rowH)), room,
                          P.text, name);
      if (ct) {  // the palette's help glyph after the name: this command has a topic
        const float nw = std::min(room, a.fontRegular->CalcTextSizeA(theme::kFontBody, 1e9f, 0.0f, name).x);
        ui::drawIcon(dl, ui::Icon::Help, ImVec2(p.x + 4 + nw + 12, p.y + rowH * 0.5f), 12, hov ? P.text : P.textDim);
      }
      if (click) show(ct->id);
    }
  }
}

static const char* const kCoveragePage = "page:coverage";  // H9: developer runs only (helpdev)
void reader(App& a, const help::TopicSet& ts) {
  const auto& P = theme::pal();
  if (gTopic == kKeysPage) {
    keysPage(a, ts);
    return;
  }
  if (gTopic == kCoveragePage && helpdev::enabled()) {
    helpdev::coveragePage(a);
    return;
  }
  if (gTopic == helpdev::kEditorPage && helpdev::enabled()) {
    helpdev::editorPage(a);
    return;
  }
  const help::Topic* t = gTopic.empty() ? nullptr : ts.find(gTopic);
  if (!t) {
    startPage(a);
    return;
  }
  const std::string place = placeOf(ts, t->id);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  {  // the place it is in, and its kind
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = capsule(dl, a.fontRegular, theme::kFontLabel, p, 18.0f, kindName(*t), theme::mix(P.accent, ImGui::GetColorU32(ImGuiCol_WindowBg), 0.8f),
                            theme::mix(P.accent, P.text, P.dark ? 0.55f : 0.15f));
    if (!place.empty() && place != kindName(*t))
      theme::textEllipsis(dl, a.fontMono, theme::kFontCaption, ImVec2(p.x + w + theme::kS2, theme::textTop(a.fontMono, theme::kFontCaption, p.y, 18.0f)),
                          ImGui::GetContentRegionAvail().x - w - theme::kS2, P.textFaint, place.c_str());
    ImGui::Dummy(ImVec2(0, 18.0f + theme::kS1));
  }
  if (helpdev::enabled()) {  // H9: developer runs: edit this topic
    if (ui::TextButton("Edit topic")) helpdev::openEditor(a, t->id), show(helpdev::kEditorPage);
    gsf::live::item("editTopic");
  }
  ImGui::PushFont(a.fontBold, theme::kFontTitle);
  ImGui::TextWrapped("%s", i18n::trHelp(t->id, t->title));
  ImGui::PopFont();
  if (!t->summary.empty()) ImGui::TextWrapped("%s", keepUnits(i18n::trHelp(t->id, t->summary)).c_str());
  if (!t->body.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textDim));
    bodyText(ts, *t, !t->summary.empty());
    ImGui::PopStyleColor();
  }
  if (!t->commands.empty()) {
    caption(i18n::tr("Keys"));
    for (const std::string& c : t->commands) {
      const help::Topic* ct = ts.find("cmd:" + c);
      const char* key = keys::label(c.c_str());
      ImGui::TextUnformatted(ct ? i18n::trHelp(ct->id, ct->title) : c.c_str());
      ImGui::SameLine(0, theme::kS4);
      ImGui::TextColored(theme::vec(P.textDim), "%s", key ? key : i18n::tr("(no key)"));
    }
  }
  if (!t->type.empty())
    if (const help::Topic* ty = ts.find("type:" + t->type)) {
      caption(i18n::tr("How to use"));
      if (!ty->summary.empty()) ImGui::TextWrapped("%s", keepUnits(i18n::trHelp(ty->id, ty->summary)).c_str());
      ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textDim));
      bodyText(ts, *ty, !ty->summary.empty());
      ImGui::PopStyleColor();
    }
  if (!t->related.empty()) {
    caption(i18n::tr("Related"));
    for (const std::string& r : t->related) {
      const help::Topic* rt = ts.find(r);
      const std::string label = rt ? std::string(i18n::trHelp(rt->id, rt->title)) : nameOf(r);
      ImGui::PushID(r.c_str());
      ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.accent));
      if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_None, ImVec2(ImGui::CalcTextSize(label.c_str()).x, 0))) show(r);
      ImGui::PopStyleColor();
      gsf::live::item("related", {});
      ImGui::PopID();
    }
  }
  // Show me: the element (or window) on screen now, outlined by its card
  ImGui::Dummy(ImVec2(0, theme::kS3));
  // (a window: the window its named elements are drawn in, when it is open). Naming runs on request only, so a new
  // topic asks for a few named frames and keeps what they found.
  static std::string onFor;
  static int onLook = 0;
  static bool on = false;
  static ImVec2 onMin, onMax;
  const std::string& onPath = t->id;
  if (onFor != t->id) onFor = t->id, onLook = 4, on = false, gsf::live::request(3);
  if (onLook > 0 && !on) --onLook;
  if (onLook <= 0 || on) {
  } else if (const gsf::live::Rec* r = gsf::live::find(t->id)) {
    on = true, onMin = r->min, onMax = r->max;
  } else if (t->kind == "window") {
    for (const gsf::live::Rec& r : gsf::live::lastNamed())
      if (r.path.compare(0, t->id.size() + 1, t->id + "/") == 0)
        if (const ImGuiWindow* w = ImGui::FindWindowByID(r.window); w && w->WasActive) {
          on = true, onMin = w->Pos, onMax = ImVec2(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y);
          break;
        }
  }
  if (on) {
    if (ui::PrimaryButton("Show me")) helpcard::showMe(onPath, onMin, onMax);
    gsf::live::item("showMe");
  }
}

}  // namespace

void open(const std::string& topicId) {
  if (!gOpen || elsewhere()) gOpenFrame = ImGui::GetCurrentContext() ? ImGui::GetFrameCount() : 0, gWindow = nullptr;
  gOwner = ImGui::GetCurrentContext();
  gOpen = true;
  gFocusSearch = true;
  show(topicId);  // (none: the start page; the recent list stays)
}
void close() { gOpen = false; }
void windowGone() {
  if (gOwner != ImGui::GetCurrentContext()) return;
  gOpen = false;
  gWindow = nullptr;
  gOwner = nullptr;
}
std::string placeName(const std::string& topicId) { return windowOf(gsf::live::topics(), topicId); }

std::string longPlaceName(const std::string& topicId, const char* separator) {
  const help::TopicSet& ts = gsf::live::topics();
  if (topicId.find('/') == std::string::npos) {
    const help::Topic* t = ts.find(topicId);
    return t ? kindName(*t) : placeName(topicId);
  }
  if (topicId.rfind("plugin[", 0) == 0) return placeName(topicId);  // (its parameters have no groups)
  std::string p = placeOf(ts, topicId);
  static const std::string kArrow = "  \xE2\x80\xBA  ";
  for (size_t at = p.find(kArrow); at != std::string::npos; at = p.find(kArrow, at)) p.replace(at, kArrow.size(), separator);
  return p;
}

void frameBegin() {
  // Esc while this window has the keys: Back (narrow, reading), then clear the search, then close (as every dialog
  // closes on Esc, K-297; here the search field holds the keys, so the window closes itself). Before the windows draw.
  if (!gOpen || elsewhere() || !gWindow || helpcard::isOpen() || !ImGui::IsKeyPressed(ImGuiKey_Escape, false)) return;  // (an open card goes first)
  const ImGuiContext& g = *ImGui::GetCurrentContext();
  if (!g.NavWindow || g.NavWindow->RootWindow != gWindow) return;
  if (gNarrow && gNarrowRead) gNarrowRead = false, keys::claimEscape();
  else if (gQuery[0]) setQuery({}), keys::claimEscape();
  else gOpen = false, keys::claimEscape();
}
void setSize(float w, float h) { gSetSize = ImVec2(w, h); }
void toggleTags() { gTagsAll = !gTagsAll; }
bool isOpen() { return gOpen && !elsewhere(); }
void setQuery(const std::string& q) {
  std::snprintf(gQuery, sizeof gQuery, "%s", q.c_str());
  gSel = -1;
  gReload = true;
}

std::string describe() {
  if (!gOpen) return "closed";
  char buf[64];
  std::snprintf(buf, sizeof buf, "\" results %zu topic ", gHits.size());
  std::string out = std::string("open query \"") + gQuery + buf + (gTopic.empty() ? "-" : gTopic);
  out += gNarrow ? (gNarrowRead ? " narrow reader" : " narrow list") : " wide";
  for (size_t i = 0; i < gHits.size() && i < 5; ++i) out += (i ? ", " : " first ") + gHits[i].topic->id;
  return out;
}

void draw(App& a) {
  if (!gOpen || elsewhere()) return;
  const auto& P = theme::pal();
  const help::TopicSet& ts = gsf::live::topics();
  ui::PlaceNextDialog(ImVec2(820, 560), ImGuiCond_Appearing, ImVec2(360, 320));
  if (gSetSize.x > 0) ImGui::SetNextWindowSize(gSetSize, ImGuiCond_Always), gSetSize = ImVec2(0, 0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS4, theme::kS3));
  const bool vis = ImGui::Begin(ui::windowTitle("Help").c_str(), &gOpen, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse);
  ui::KeepWindowInViewport();
  ImGui::PopStyleVar();
  if (!vis) {
    ImGui::End();
    return;
  }
  gsf::live::Scope win("help");
  gWindow = ImGui::GetCurrentWindow();
  const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  ImDrawList* dl = ImGui::GetWindowDrawList();

  // ---- search ----
  const float fieldH = 32.0f;
  {
    const ImVec2 fp = ImGui::GetCursorScreenPos();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(32.0f, std::floor((fieldH - ImGui::GetFontSize()) * 0.5f)));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
    ImGui::SetNextItemWidth(-1);
    if (gReload) {
      if (ImGui::GetActiveID() == ImGui::GetID("##helpq")) ImGui::ClearActiveID();
      gReload = false;
      gFocusSearch = true;
    }
    if (gFocusSearch) ImGui::SetKeyboardFocusHere(), gFocusSearch = false, gCaretEnd = true;
    ImGui::InputTextWithHint("##helpq", i18n::tr(kSearchHint), gQuery, sizeof gQuery, ImGuiInputTextFlags_CallbackAlways,
                             [](ImGuiInputTextCallbackData* d) {
                               if (gCaretEnd) d->CursorPos = d->SelectionStart = d->SelectionEnd = d->BufTextLen, gCaretEnd = false;
                               return 0;
                             });
    gsf::live::item("search");
    const bool typing = ImGui::IsItemActive();
    ImGui::PopStyleVar(2);
    ui::drawIcon(dl, ui::Icon::Search, ImVec2(fp.x + 16, fp.y + fieldH * 0.5f), 14, P.textDim);
    if (focused && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) && gSel >= 0) gNarrowRead = true;
    if (typing && !gHits.empty()) {
      if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) gSel = std::min(static_cast<int>(gHits.size()) - 1, gSel + 1), gScrollToSel = true;
      if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) gSel = std::max(0, gSel - 1), gScrollToSel = true;
    }
  }
  if (gLastQuery != gQuery) {
    gLastQuery = gQuery;
    help::Translate tr;  // the interface language's titles, keywords, summaries and bodies match too (English still does)
    if (i18n::language() != "en") tr = [](const std::string& id, const std::string& en) { return std::string(i18n::trHelp(id, en)); };
    gHits = help::search(ts, gQuery, 200, tr);
    gSel = gHits.empty() ? -1 : 0;
    gNarrowRead = false;
  }
  if (gSel >= 0 && gSel < static_cast<int>(gHits.size())) show(gHits[static_cast<size_t>(gSel)].topic->id);

  // ---- tags: the most used, as chips (a click adds or removes "#tag") ----
  ImGui::Dummy(ImVec2(0, theme::kS1));
  {
    std::map<std::string, int> uses;
    for (const std::string& id : ts.ids())
      for (const std::string& g : ts.find(id)->tags) ++uses[g];
    std::vector<std::pair<int, std::string>> top;
    for (const auto& [g, n] : uses) top.push_back({-n, g});
    std::sort(top.begin(), top.end());
    const float h = 22.0f, gap = theme::kS1 + 2;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float right = p0.x + ImGui::GetContentRegionAvail().x;
    auto chipW = [&](const std::string& label, bool quiet = false) {
      return std::round(a.fontRegular->CalcTextSizeA(theme::kFontCaption, 1e9f, 0.0f, label.c_str()).x + h * (quiet ? 0.5f : 0.9f));
    };
    // one line: as many as fit, then "+N more" (which shows them all, wrapped, ending in "Fewer")
    float total = 0;
    for (const auto& [n, g] : top) total += chipW("#" + g) + gap;
    const bool fitsOne = total - gap <= right - p0.x;
    if (fitsOne) gTagsAll = false;
    size_t shown = top.size();
    char more[48] = "";
    if (!fitsOne && !gTagsAll) {
      float x = p0.x;
      shown = 0;
      for (;; ++shown) {
        std::snprintf(more, sizeof more, "%s", i18n::plural(static_cast<long>(top.size() - shown), "+%d more", "+%d more").c_str());
        if (shown == top.size()) break;
        const float w = chipW("#" + top[shown].second);
        std::snprintf(more, sizeof more, "%s", i18n::plural(static_cast<long>(top.size() - shown - 1), "+%d more", "+%d more").c_str());
        if (x + w + gap + chipW(more, true) > right) {
          std::snprintf(more, sizeof more, "%s", i18n::plural(static_cast<long>(top.size() - shown), "+%d more", "+%d more").c_str());
          break;
        }
        x += w + gap;
      }
    }
    float x = p0.x, y = p0.y;
    auto chip = [&](const char* id, const std::string& label, bool on, bool quiet) {
      const float w = chipW(label, quiet);
      if (x > p0.x && x + w > right) x = p0.x, y += h + gap;  // ("Fewer" follows the last tag when it fits)  // (wrapped: only when every tag is shown)
      ImGui::SetCursorScreenPos(ImVec2(x, y));
      ImGui::PushID(id);
      const bool click = ImGui::InvisibleButton("##tag", ImVec2(w, h));
      ImGui::PopID();
      const bool hov = ImGui::IsItemHovered();
      capsule(dl, a.fontRegular, theme::kFontCaption, ImVec2(x, y), h, label.c_str(), on ? P.accent : hov ? P.surface700 : quiet ? 0 : P.surface800,
              on ? theme::primaryFaceText(P.accent) : quiet ? P.text : P.textDim, on || quiet ? 0 : P.line, quiet ? 0.5f : 0.9f);
      x += w + gap;
      return click;
    };
    for (size_t i = 0; i < shown; ++i) {
      const std::string& g = top[i].second;
      const std::string label = "#" + g;
      const std::string q = gQuery;
      const size_t at = (" " + q + " ").find(" " + label + " ");
      const bool on = at != std::string::npos;
      if (chip(g.c_str(), label, on, false)) {
        std::string nq = q;
        if (on) nq.erase(at, std::min(nq.size() - at, label.size() + 1));
        else nq = (nq.empty() || nq.back() == ' ' ? nq : nq + " ") + label + " ";
        setQuery(nq);
      }
      gsf::live::item("tag", {});
    }
    if (!fitsOne) {
      if (chip("##more", gTagsAll ? std::string(i18n::tr("Fewer")) : std::string(more), false, true)) gTagsAll = !gTagsAll;
      gsf::live::item("moreTags");
    }
    ImGui::SetCursorScreenPos(ImVec2(p0.x, y + h));
  }
  ImGui::Dummy(ImVec2(0, theme::kS2));

  // ---- the list (left) and the reader (right), a line between; a narrow window shows one of them ----
  const float avail = ImGui::GetContentRegionAvail().x;
  gNarrow = avail < 520.0f;
  const bool showList = !gNarrow || !gNarrowRead, showReader = !gNarrow || gNarrowRead;
  const float listW = gNarrow ? avail : std::clamp(std::round(avail * 0.38f), 240.0f, 330.0f);
  const float bodyH = ImGui::GetContentRegionAvail().y;
  const ImVec2 top = ImGui::GetCursorScreenPos();
  dl->AddLine(ImVec2(top.x - theme::kS4 + 1, top.y - 0.5f), ImVec2(top.x + avail + theme::kS4 - 1, top.y - 0.5f), P.line);
  if (showList) {
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 2));
  ImGui::BeginChild("##list", ImVec2(listW, bodyH), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  {
    gsf::live::Scope part("list");
    const bool searching = gQuery[0] != 0;
    if (searching && gHits.empty()) {
      ImGui::Dummy(ImVec2(0, theme::kS6));
      char buf[320];
      std::snprintf(buf, sizeof buf, i18n::tr(kNothing), gQuery);
      ImGui::PushTextWrapPos(listW - theme::kS3);
      ImGui::SetCursorPosX(theme::kS3);
      ImGui::PushFont(a.fontBold, theme::kFontBody);
      ImGui::TextWrapped("%s", buf);
      ImGui::PopFont();
      ImGui::SetCursorPosX(theme::kS3);
      ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textDim));
      ImGui::TextWrapped("%s", i18n::tr(kNothingTip));
      ImGui::PopStyleColor();
      ImGui::PopTextWrapPos();
      ImGui::Dummy(ImVec2(0, theme::kS2));
      ImGui::SetCursorPosX(theme::kS3);
      if (ui::TextButton("Clear search")) setQuery({}), gFocusSearch = true;
      gsf::live::item("clear");
    } else if (searching) {
      char buf[64];
      std::snprintf(buf, sizeof buf, "%s", i18n::plural(static_cast<long>(gHits.size()), "%d topic", "%d topics").c_str());
      groupHeading(a, buf);
      for (size_t i = 0; i < gHits.size(); ++i)
        if (listRow(a, ts, *gHits[i].topic, static_cast<int>(i) == gSel, true, static_cast<int>(i))) gSel = static_cast<int>(i), gNarrowRead = true;
    } else {
      auto group = [&](const char* heading, const std::vector<const help::Topic*>& v) {
        if (v.empty()) return;
        groupHeading(a, heading);
        for (const help::Topic* t : v)
          if (listRow(a, ts, *t, t->id == gTopic, false, -1)) show(t->id), gNarrowRead = true;
      };
      std::vector<const help::Topic*> recent, windows, commands, types;
      for (const std::string& id : gRecent)
        if (const help::Topic* t = ts.find(id)) recent.push_back(t);
      for (const std::string& id : ts.ids()) {
        const help::Topic* t = ts.find(id);
        if (t->kind == "window") windows.push_back(t);
        else if (t->kind == "command") commands.push_back(t);
        else if (t->kind == "type") types.push_back(t);
      }
      auto byTitle = [](const help::Topic* x, const help::Topic* y) { return x->title < y->title; };
      std::sort(windows.begin(), windows.end(), byTitle);
      std::sort(commands.begin(), commands.end(), byTitle);
      std::sort(types.begin(), types.end(), byTitle);
      {  // H6b: pages that are no topic: the Keys page (H9: and, in developer runs, Help coverage)
        groupHeading(a, i18n::tr("PAGES"));
        auto pageRow = [&](const char* page, const char* id, const char* item, ui::Icon icon, const char* title) {
          const float w = ImGui::GetContentRegionAvail().x, h = 30.0f;
          const ImVec2 r0 = ImGui::GetCursorScreenPos();
          const bool sel = gTopic == page;
          if (ImGui::InvisibleButton(id, ImVec2(w, h))) show(page), gNarrowRead = true;
          gsf::live::item(item);
          ImDrawList* ldl = ImGui::GetWindowDrawList();
          const auto& LP = theme::pal();
          if (sel) {
            ldl->AddRectFilled(r0, ImVec2(r0.x + w, r0.y + h), LP.surface700, 6.0f);
            ldl->AddRectFilled(ImVec2(r0.x, r0.y + 8), ImVec2(r0.x + 2, r0.y + h - 8), LP.accent, 1.0f);
          } else if (ImGui::IsItemHovered()) {
            ldl->AddRectFilled(r0, ImVec2(r0.x + w, r0.y + h), LP.surface800, 6.0f);
          }
          ui::drawIcon(ldl, icon, ImVec2(r0.x + theme::kS3 + 7, r0.y + h * 0.5f), 14, LP.textDim);
          ldl->AddText(sel ? a.fontBold : a.fontRegular, theme::kFontBody,
                       ImVec2(r0.x + theme::kS3 + 22, theme::textTop(a.fontRegular, theme::kFontBody, r0.y, h)), LP.text, title);
        };
        pageRow(kKeysPage, "##keyspage", "keysPage", ui::Icon::Keyboard, i18n::tr(kKeysTitle));
        if (helpdev::enabled()) {
          pageRow(kCoveragePage, "##coveragepage", "coveragePage", ui::Icon::Help, "Help coverage");
          pageRow(helpdev::kEditorPage, "##editorpage", "editorPage", ui::Icon::Help, "Topic editor");
        }
      }
      group(i18n::tr("RECENT"), recent);
      group(i18n::tr("WINDOWS"), windows);
      group(i18n::tr("COMMANDS"), commands);
      group(i18n::tr("CONTROL TYPES"), types);
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
  }
  if (showList && showReader) {
    const ImVec2 lmax = ImGui::GetItemRectMax();
    dl->AddLine(ImVec2(lmax.x + theme::kS2 + 0.5f, top.y), ImVec2(lmax.x + theme::kS2 + 0.5f, top.y + bodyH), P.line);
    ImGui::SameLine(0, theme::kS4 + 1);
  }
  if (showReader) {
  ImGui::BeginChild("##reader", ImVec2(0, bodyH), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  {
    gsf::live::Scope part("reader");
    ImGui::Dummy(ImVec2(0, theme::kS2));
    if (gNarrow) {  // back to the list (Esc too)
      if (ui::TextButton(gQuery[0] ? "\xE2\x80\xB9 Results" : "\xE2\x80\xB9 Topics")) gNarrowRead = false;
      gsf::live::item("back");
      ImGui::Dummy(ImVec2(0, theme::kS1));
    }
    ImGui::PushTextWrapPos(std::min(ImGui::GetContentRegionAvail().x, 520.0f));
    reader(a, ts);
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, theme::kS3));
  }
  ImGui::EndChild();
  }
  ImGui::End();
}

}  // namespace gl::helpwindow
