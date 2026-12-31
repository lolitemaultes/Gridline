// Gridline — the plugin's editor frame (PH-09): Gridline's workspace (top
// bar, browser, channel rack, piano roll, playlist, mixer, plugin windows,
// dialogs, status bar) drawn into the host's plugin window, plus the "Host
// link" panel: transport sync, MIDI input, outputs, latency and the macros.
#include <algorithm>
#include "../core/ThreadJoin.h"
#include "../core/ThreadName.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <functional>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>
#include <utility>
#include <thread>
#if defined(__APPLE__)
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
#else
#if defined(_WIN32)
#include <windows.h>  // GL/gl.h needs its APIENTRY / WINGDIAPI
#include <shellapi.h>  // K-308: ShellExecuteW (the update notice opens the download page)
#endif
#include <GL/gl.h>
#endif
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_impl_opengl3.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../app/HelpWindow.h"
#include "../app/HelpCard.h"
#include "../app/GsfLive.h"
#include "../app/SmoothScrollUi.h"
#include "../app/ModRing.h"
#include "../app/App.h"
#include "../app/AutomationEditor.h"
#include "../app/BrowserUi.h"
#include "../app/ClipEditor.h"
#include "../app/CommandPaletteUi.h"
#include "../app/MenuParityUi.h"
#include "../app/CaptureUi.h"
#include "../app/DialogLayout.h"
#include "../app/EditorZoomUi.h"
#include "../app/HostedBodies.h"
#include "../app/Keys.h"
#include "../app/LayoutParts.h"
#include "../app/GsfCanvas.h"
#include "../app/LfoUi.h"
#include "../app/MacroUi.h"
#include "../app/SettingsPages.h"
#include "../app/ScoreGlyphs.h"
#include "../app/ScorePanel.h"
#include "../app/Shell.h"
#include "../app/SnapMenu.h"
#include "../app/StageView.h"
#include "../app/Theme.h"
#include "../app/ThemeSettings.h"
#include "../app/Widgets.h"
#include "../app/PluginUI.h"
#include "../app/WindowRaise.h"
#include "../app/Windows.h"
#include "../app/MixCheckUi.h"
#include "../core/HeldFeatures.h"
#include "../core/I18n.h"
#include "../core/Platform.h"
#include "../core/UpdateShared.h"
#include "../host/net/Http.h"
#include "GridlineVersion.h"
#include "../engine/ChannelIns.h"
#include "../engine/Sample.h"
#include "../packs/PacksUi.h"
#include "PluginCore.h"
#include "PluginView.h"

namespace fs = std::filesystem;

namespace gl::plugin {

namespace {

#ifndef GRIDLINE_SINGLE
constexpr const char* kHostLinkId = "###HostLink";
#endif

ImGuiContext* imgui(void* p) { return static_cast<ImGuiContext*>(p); }

double nowSeconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Parameter context menus: "Link to host macro" (App::extraParamMenu).
void macroMenu(Instance& inst, ParamId pid) {
  if (!ImGui::BeginMenu(i18n::tr("Link to host macro"))) return;
  for (int k = 0; k < kMacros; ++k) {
    const ParamId cur = inst.macroLink(k);
    const bool here = cur == pid;
    std::string label = inst.macroName(k);
    if (cur.owner != kNoId && !here) label += "  (" + inst.macroTarget(k) + ")";
    if (ImGui::MenuItem(label.c_str(), nullptr, here)) inst.linkMacro(k, here ? ParamId{} : pid);
  }
  ImGui::EndMenu();
}

#ifndef GRIDLINE_SINGLE  // K-484: the workstation plugin only
void drawHostLink(Instance& inst) {
  App& a = inst.app();
  const theme::Palette& P = theme::pal();
  const std::string title = std::string(i18n::tr("Host link")) + kHostLinkId;
  if (!ImGui::Begin(title.c_str(), nullptr, ImGuiWindowFlags_NoCollapse)) {  // K-537
    ImGui::End();
    return;
  }
  ImGui::TextColored(theme::vec(P.textFaint), "%s", inst.variant() == Variant::Effect ? i18n::tr("Gridline FX (effect)") : i18n::tr("Gridline (instrument)"));
  ImGui::Separator();
  // Transport.
  bool follow = inst.followHost();
  if (ImGui::Checkbox(i18n::tr("Follow the host transport"), &follow)) inst.setFollowHost(follow);
  if (inst.followingHost())
    ImGui::TextWrapped("%s", i18n::tr("Following the host: play, stop, position and tempo come from the host."));
  else
    ImGui::TextWrapped("%s", i18n::tr("Gridline's own transport plays the pattern or the song."));
  ImGui::Spacing();
  // MIDI input.
  ImGui::TextUnformatted(i18n::tr("MIDI input"));
  const int mode = static_cast<int>(inst.midiMode());
  if (ImGui::RadioButton(i18n::tr("Selected channel"), mode == 0)) inst.setMidiMode(MidiMode::Selected);
  if (ImGui::RadioButton(i18n::tr("By MIDI channel"), mode == 1)) inst.setMidiMode(MidiMode::PerChannel);
  ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textFaint));
  ImGui::TextWrapped("%s", mode == 1 ? i18n::tr("MIDI channel 1-16 plays rack channel 1-16.") : i18n::tr("Every MIDI channel plays the selected channel."));
  ImGui::PopStyleColor();
  ImGui::Spacing();
  // Outputs and latency.
  if (inst.variant() == Variant::Instrument)
    ImGui::TextWrapped("%s", i18n::tr("Outputs 2-16 carry mixer inserts 1-15 after their faders; the inserts still feed the master."));
  else
    ImGui::TextWrapped("%s", i18n::tr("The host's audio enters mixer insert 1; the sidechain arrives as inputs 3-4."));
  char lat[128];
  std::snprintf(lat, sizeof lat, "%s", i18n::plural(inst.latency(), "Latency reported to the host: %d sample", "Latency reported to the host: %d samples").c_str());
  ImGui::TextWrapped("%s", lat);
  ImGui::Separator();
  // Macros: name and buttons on one line, the linked parameter and its value under it.
  ImGui::TextUnformatted(i18n::tr("Host macros"));
  ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textFaint));
  ImGui::TextWrapped("%s", i18n::tr("Right-click a control and choose Link to host macro, or link the control you touched last."));
  ImGui::PopStyleColor();
  const ParamId last = a.doc.lastTouchedParam();
  const bool canLink = last.owner != kNoId && describeParam(a.doc.song(), last).has_value();
  const ImGuiStyle& st = ImGui::GetStyle();
  const float linkW = ImGui::CalcTextSize(i18n::tr("Link")).x + st.FramePadding.x * 2;
  const float unlinkW = ImGui::CalcTextSize(i18n::tr("Unlink")).x + st.FramePadding.x * 2;
  for (int k = 0; k < kMacros; ++k) {
    ImGui::PushID(k);
    ImGui::Spacing();
    const std::string target = inst.macroTarget(k);
    ImGui::TextUnformatted(inst.macroName(k).c_str());
    const float right = ImGui::GetWindowContentRegionMax().x;
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), right - linkW - (target.empty() ? 0.f : unlinkW + st.ItemSpacing.x)));
    ImGui::BeginDisabled(!canLink);
    if (ImGui::SmallButton(i18n::tr("Link"))) inst.linkMacro(k, last);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", i18n::tr("Link the control you touched last"));
    if (!target.empty()) {
      ImGui::SameLine();
      if (ImGui::SmallButton(i18n::tr("Unlink"))) inst.linkMacro(k, ParamId{});
    }
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(target.empty() ? P.textFaint : P.textDim));
    if (target.empty())
      ImGui::TextWrapped("%s", i18n::tr("Not linked"));
    else
      ImGui::TextWrapped("%s: %s", target.c_str(), inst.macroText(k, inst.macroValue(k)).c_str());
    ImGui::PopStyleColor();
    ImGui::PopID();
  }
  ImGui::End();
}

#endif

// K-308: the plugins' update notice. One check a day between every plugin instance in every host
// and the app (core/UpdateShared.h: a shared state file and a lock), made on a worker thread, never
// on the audio or UI thread. It reads the latest GitHub release only, sends nothing personal, can
// be turned off in the plugin's menu, and only ever offers a Download button that opens the
// browser: nothing installs by itself. The worker is joined when the plugin library unloads (a
// request ends within its 15 s timeout), so no thread outlives the code it runs.
namespace updates {

struct Check {
  std::mutex m;
  update::shared::State st;  // the latest answer (guarded by m)
  bool have = false;
  std::atomic<bool> busy{false};
  double startedAt = -1e18;  // this process's last automatic check
  std::thread worker;
  ~Check() {
    gl::threads::safeJoin(worker);
  }
};
Check& check() {
  static Check c;
  return c;
}

const char* envOf(const char* k) { return std::getenv(k); }

std::string stateDir() {
#if defined(_WIN32)
  return update::shared::configDir(envOf, true);
#else
  return update::shared::configDir(envOf, false);
#endif
}

double wallNow() { return static_cast<double>(std::time(nullptr)); }

// Starts a check when none ran in this process today (`forced`: "Check now", still one at a time).
void kick(bool forced) {
  Check& c = check();
  if (update::shared::disabledByEnv(envOf) && !forced) return;
  const double now = wallNow();
  if (!forced && now - c.startedAt < update::shared::kDay) return;
  if (c.busy.exchange(true)) return;
  if (c.worker.joinable()) c.worker.join();  // the last one has finished (busy was false)
  c.startedAt = now;
  c.worker = std::thread([forced, now] { gl::threads::setName("gl-plug-check");
    Check& k = check();
    const update::shared::State st =
        update::shared::runCheck(stateDir(), now, envOf, http::fetcher(), GRIDLINE_VERSION, update::currentTarget(), forced);
    {
      std::lock_guard<std::mutex> lock(k.m);
      k.st = st;
      k.have = true;
    }
    k.busy = false;
  });
}

update::shared::State snapshot(bool* have) {
  Check& c = check();
  std::lock_guard<std::mutex> lock(c.m);
  *have = c.have;
  return c.st;
}

// Writes a change the person made (reminder, skip, automatic checks) to the shared state.
void change(const std::function<void(update::shared::State&)>& f) {
  Check& c = check();
  const std::string dir = stateDir();
  update::shared::State s;
  update::shared::read(dir, s);
  f(s);
  update::shared::write(dir, s);
  std::lock_guard<std::mutex> lock(c.m);
  f(c.st);
  c.have = true;
}

// The system browser, for Gridline's own release pages only.
void openPage(const std::string& url) {
  if (url.rfind("https://github.com/lolitemaultes/Gridline/", 0) != 0) return;
#if defined(_WIN32)
  const int n = MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, nullptr, 0);
  std::wstring w(static_cast<size_t>(n > 0 ? n : 1), L'\0');
  if (n > 0) MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, w.data(), n);
  ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
#if defined(__APPLE__)
  const std::string exe = "/usr/bin/open";
#else
  std::string exe;
  if (const char* path = std::getenv("PATH"))
    for (std::string rest = path; !rest.empty() && exe.empty();) {
      const size_t colon = rest.find(':');
      const std::string dir = rest.substr(0, colon);
      rest = colon == std::string::npos ? std::string() : rest.substr(colon + 1);
      std::error_code ec;
      if (!dir.empty() && fs::exists(fs::path(dir) / "xdg-open", ec)) exe = (fs::path(dir) / "xdg-open").string();
    }
  if (exe.empty()) return;
#endif
  platform::Process p;
  if (p.start(exe, {exe, url})) p.wait(5);  // both hand the page to the browser and return at once
#endif
}

// The items in the plugin's menu.
void menuItems() {
  bool have = false;
  const update::shared::State st = snapshot(&have);
  ImGui::Separator();
  bool autoCheck = !have || st.pluginsAuto;
  if (ImGui::MenuItem(i18n::tr("Check for updates once a day"), nullptr, &autoCheck))
    change([autoCheck](update::shared::State& s) { s.pluginsAuto = autoCheck; });
  if (ImGui::MenuItem(i18n::tr("Check for updates now"), nullptr, false, !check().busy)) kick(true);
}

// The notice on the logo row: the new version, Download, Later and Skip. Draws nothing (and takes
// no room) while there is no newer version.
void notice(bool mini) {
  bool have = false;
  const update::shared::State st = snapshot(&have);
  if (!have || !update::shared::shouldShow(st, GRIDLINE_VERSION, wallNow())) return;
  const ImVec2 row = ImGui::GetCursorScreenPos();
  char text[96];
  std::snprintf(text, sizeof text, i18n::tr("Version %s is out."), st.latest.c_str());
  ImGui::AlignTextToFramePadding();
  ImGui::TextDisabled("%s", text);
  ImGui::SameLine(0, 8);
  if (ImGui::SmallButton(i18n::tr("Download"))) {
    const std::string url = mini ? st.miniUrl : st.suiteUrl;
    openPage(url.empty() ? st.page : url);
  }
  if (ImGui::IsItemHovered()) ui::Hint("Opens the download page in your browser. Nothing is installed by itself.");
  ImGui::SameLine(0, 4);
  if (ImGui::SmallButton(i18n::tr("Later"))) change([](update::shared::State& s) { s.remindAfter = wallNow() + 7 * update::shared::kDay; });
  ImGui::SameLine(0, 4);
  if (ImGui::SmallButton(i18n::tr("Skip this version"))) {
    const std::string v = st.latest;
    change([v](update::shared::State& s) { s.skipVersion = v; });
  }
  ImGui::SetCursorScreenPos(row);  // the logo keeps its place on the same row
}

}  // namespace updates

// J-130: the suite's Tile logo in a Gridline Suite editor, right-aligned on
// its own row under the editor, `height` logical pixels tall; the suite's name
// shows on hover. Returns false (nothing drawn) when there is no such logo.
bool drawSuiteLogo(App& a, const char* suiteName, float height) {
  (void)a;
  const bool mini = suiteName && std::string(suiteName).find("Mini") != std::string::npos;
  const ImVec2 sz = pui::suiteLogoSize(height, mini);
  if (sz.x <= 0) return false;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float x = p.x + std::max(0.0f, ImGui::GetContentRegionAvail().x - sz.x);
  ImGui::SetCursorScreenPos(ImVec2(x, p.y));
  ImGui::InvisibleButton(mini ? "Gridline Suite Mini##suitelogo" : "Gridline Suite##suitelogo", sz);
  if (ImGui::IsItemHovered()) ui::Hint(mini ? "Gridline Suite Mini" : "Gridline Suite");
  pui::suiteLogo(ImGui::GetWindowDrawList(), ImVec2(x, p.y), height, mini);
  return true;
}

// Gridline Suite: the sampler's sample (load button, file name), as in the
// channel window.
void drawSampleRow(App& a, ObjectId id) {
  const Channel* c = a.doc.song().channel(id);
  if (!c) return;
  const bool pick = ui::TextButton("Load sample...", false, 0, "Choose an audio file for this channel");
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_FILE")) {
      std::string path(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize));
      if (isAudioFile(path)) a.doc.editChannel(id, "load sample", [&](Channel& x) { x.plugin.data = path; });
    }
    ImGui::EndDragDropTarget();
  }
  if (pick) {
    a.fileDialog = {};
    a.fileDialog.open = true;
    a.fileDialog.title = "Load sample";
    a.fileDialog.dir = c->plugin.data.empty() ? (gl::platform::homeEnv() ? gl::platform::homeEnv() : ".") : fs::u8path(c->plugin.data).parent_path().string();
    a.fileDialog.exts = {".wav", ".wave", ".flac", ".mp3"};
    a.fileDialog.onOk = [&a, id](const std::string& p) {
      a.doc.editChannel(id, "load sample", [&](Channel& x) { x.plugin.data = p; });
      if (!sampleCache().get(p)) a.notify("Cannot decode " + p, true);
    };
  }
  if (!c->plugin.data.empty()) {
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(theme::pal().textDim), "%s", fs::u8path(c->plugin.data).filename().string().c_str());
    if (!sampleCache().request(c->plugin.data)) {
      ImGui::SameLine();
      ImGui::TextColored(theme::vec(theme::pal().danger), "%s", i18n::tr("missing"));
    }
  }
  ImGui::Dummy(ImVec2(0, theme::kS1));
}

}  // namespace

Frame::Frame(Instance& inst) : inst_(inst) {}

// J-131: one built-in plugin (Gridline Suite): its editor alone, as Gridline's
// plugin window shows it (menu, preset header, editor; instruments with
// channel envelopes also get the Envelope page), scaled to the host's window.
// ImGui::NewFrame() with what the application's main loop does around it: smooth scrolling and
// elastic edges of every scroll region (K-620; the wide mixer scrolls only through them).
static void newFrame(App& app) {
  scrollui::configure(app.settings);
  ui::SetWindowRubber(scrollui::params().elastic);  // K-621: the same switch for the windows' elastic boundary
  scrollui::beforeNewFrame();
  edzoomui::mapPointer();  // K-615: the pointer over a magnified or reduced editor, in its design coordinates
  ImGui::NewFrame();
  // Without a platform backend Dear ImGui leaves the main viewport's scale at 0 (it then reads the IO's). The scaled
  // editors read the viewport's: at 0 they left the fonts at density 0, and their text went blank everywhere.
  ImGui::GetMainViewport()->FramebufferScale = ImGui::GetIO().DisplayFramebufferScale;
  edzoomui::restorePointer();
}

void Frame::drawSingle(int winW, int winH, int fbW, int fbH) {
  App& app = inst_.app();
  const PluginInfo& info = *inst_.pluginInfo();
  ImGuiIO& io = ImGui::GetIO();
  const double now = nowSeconds();
  io.DeltaTime = last_ > 0 && now > last_ ? static_cast<float>(std::min(0.25, now - last_)) : 1.0f / 60.0f;
  last_ = now;
  app.hint.clear();
  int cw = 0, ch = 0;
  inst_.editorContent(cw, ch);
  float zoom = inst_.editorZoom();
  if (pendingResize_ > 0) --pendingResize_;
  if (cw > 0 && ch > 0) {
    const bool fits = std::fabs(cw * zoom - static_cast<float>(winW)) <= 2.f && std::fabs(ch * zoom - static_cast<float>(winH)) <= 2.f;
    if (fits) {
      pendingResize_ = 0;
    } else if (pendingResize_ == 0) {  // the host or the user resized the window: the editor zooms to fit
      const float asked = zoom;
      inst_.setEditorZoom(std::min(static_cast<float>(winW) / static_cast<float>(cw), static_cast<float>(winH) / static_cast<float>(ch)));
      zoom = inst_.editorZoom();
      // K-621: a host that did not give the size asked for: fitted into its window, but not the size the user chose
      // (saved with the project, the editor opened small in every host after that).
      if (winW == askedAt_[0] && winH == askedAt_[1]) inst_.setEditorZoom(asked);
    }
  }
  uiScale_ = zoom;
  io.DisplaySize = ImVec2(static_cast<float>(winW) / zoom, static_cast<float>(winH) / zoom);
  io.DisplayFramebufferScale = ImVec2(static_cast<float>(fbW) / io.DisplaySize.x, static_cast<float>(fbH) / io.DisplaySize.y);

  ImGui_ImplOpenGL3_NewFrame();
  newFrame(app);
  keys::escapeFrameBegin();  // K-124
  helpwindow::frameBegin();  // K-621
  helpcard::frameBegin();
  if (keys::pressed("help.context") && gsf::live::topics().size() > 0) helpcard::openAtPointer();  // F1 (a suite carries the texts)
  app.runLater();  // K-621
  macroui::frame(app);  // K-621: a macro learning takes the next moved control
  pointerGestureFrame(app);  // one undo step per pointer gesture
  scrollui::afterNewFrame();
  ui::wheelFrameBegin();  // K-620
  const ObjectId owner = inst_.pluginOwner();
  const PluginTarget target{owner, inst_.pluginSlot()};
  app.focusPluginOwner = target.owner;
  app.focusPluginSlot = target.slot;
  const ImVec2 at(cw > 0 ? std::max(0.f, (io.DisplaySize.x - static_cast<float>(cw)) * 0.5f) : 0.f,
                  ch > 0 ? std::max(0.f, (io.DisplaySize.y - static_cast<float>(ch)) * 0.5f) : 0.f);
  ImGui::SetNextWindowPos(at);
  ImVec2 size(0, 0);
  bool contentDrawn = false;
  // K-621: the host draws the window: no frame of its own, and to its very edges (Dear ImGui keeps an auto-sized window
  // DisplaySafeAreaPadding away from them: a strip was left over at the right and the bottom).
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  const ImVec2 safeArea = std::exchange(ImGui::GetStyle().DisplaySafeAreaPadding, ImVec2(0, 0));
  const bool open = ImGui::Begin("##suite", nullptr,
                                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus);
  ImGui::GetStyle().DisplaySafeAreaPadding = safeArea;
  ImGui::PopStyleVar(2);
  if (open) {
    const float width = info.editorWidth > 0 ? info.editorWidth : (info.type == "gl.eq" ? 780.0f : 600.0f);
    int tab = inst_.editorTab();
    const bool envPage = target.isChannel() && insSupported(info.type);
    static const char* const tabs[] = {"Plugin", "Envelope"};
    static const char* const hints[] = {"The instrument's editor", "Envelopes, LFOs and the filter this channel applies to every note"};
    tab = envPage ? std::clamp(tab, 0, 1) : 0;
    {  // B2: the plugin header, with the Plugin / Envelope page switch at its right end
      PluginHeaderOptions ho;
      ho.menuHint = target.isChannel() ? "Instrument menu: presets, state" : "Effect menu: presets, state";
      ho.menu = [&app, target]() {
        pluginWindowMenu(app, target.owner, target.slot);
        updates::menuItems();  // K-308
      };
      if (envPage) ho.pages = tabs, ho.pageHints = hints, ho.pageCount = 2, ho.page = &tab;
      ho.stripTabs = tab == 0;
      drawPluginHeader(app, target, ho);
      if (envPage && tab != inst_.editorTab()) inst_.setEditorTab(tab);
    }
    if (envPage && tab == 1) {
      drawChannelEnvelope(app, owner);
    } else {
      if (target.isChannel() && info.type == "gl.sampler") drawSampleRow(app, owner);
      drawPluginBody(app, target, width);
    }
    updates::kick(false);  // K-308: at most once a day, on a worker thread
    updates::notice(info.type.rfind("gl.mini", 0) == 0);
    drawSuiteLogo(app, info.type.rfind("gl.mini", 0) == 0 ? "Gridline Suite Mini" : "Gridline Suite", 14.0f);
    // The editor's natural size: auto-resize clamps the window to the display,
    // which is the view at the current zoom, so a larger editor would never be
    // measured (and would be cut off instead of zoomed to fit).
    const ImGuiWindow* win = ImGui::GetCurrentWindow();
    size = ImVec2(win->ContentSizeIdeal.x + win->WindowPadding.x * 2, win->ContentSizeIdeal.y + win->WindowPadding.y * 2);
    contentDrawn = win->ContentSizeIdeal.x > 1 && win->ContentSizeIdeal.y > 1;
  }
  ImGui::End();
  drawDialogs(app);
  pointerGestureFrameEnd(app);  // K-141: the release ends the gesture (each drag its own undo step)
  // K-621: only a size that holds: Dear ImGui measures a new window over its first frames, and the host was asked for a
  // window of 16 x 16 px, then for sizes on the way, each time a plugin opened.
  const int nowW = static_cast<int>(std::ceil(size.x)), nowH = static_cast<int>(std::ceil(size.y));
  const bool holds = nowW == measured_[0] && nowH == measured_[1] && contentDrawn;
  measured_[0] = nowW, measured_[1] = nowH;
  if (holds && inst_.setEditorContent(nowW, nowH)) {
    int w = 0, h = 0;
    inst_.preferredViewSize(w, h);
    if (View* v = inst_.editorView(); v && v->requestResize && (w != winW || h != winH)) {
      askedAt_[0] = winW, askedAt_[1] = winH;
      pendingResize_ = 30;  // the host answers within a few frames (or not: the editor then fits the window)
      v->requestResize(w, h);
    }
  }
  app.quitRequested = false;

  ui::wheelFrameEnd();  // K-620
  helpwindow::draw(app);  // K-621
  helpcard::draw(app);
  modring::flush();  // K-476: the modulation rings, each fitted to its control's cell
  ImGui::Render();
  glViewport(0, 0, fbW, fbH);
  const ImVec4 bg = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
  glClearColor(bg.x, bg.y, bg.z, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
  inst_.syncParams();
  app.syncEngine();
}
Frame::~Frame() { shutdown(); }

void Frame::makeCurrent() {
  if (ctx_) ImGui::SetCurrentContext(imgui(ctx_));
  inst_.makeCurrent();
}

bool Frame::init(const char* glslVersion) {
  inst_.makeCurrent();
  App& app = inst_.app();
  ImGuiContext* prev = ImGui::GetCurrentContext();
  ctx_ = ImGui::CreateContext();
  ImGui::SetCurrentContext(imgui(ctx_));
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  io.ConfigWindowsMoveFromTitleBarOnly = true;
  io.ConfigDragClickToInputText = true;
  io.BackendPlatformName = "gridline_plugin";
  io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors;
  const std::string& assets = app.assetsDir;
  auto font = [&](const char* file, float size) -> ImFont* {
    if (assets.empty()) return nullptr;
    const std::string p = (fs::path(assets) / "fonts" / file).string();
    std::error_code ec;
    if (!fs::exists(p, ec)) return nullptr;
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    return io.Fonts->AddFontFromFileTTF(p.c_str(), size, &cfg);
  };
  ImFont* fRegular = font("Inter-Regular.ttf", 14.0f);
  ImFont* fBold = font("Inter-SemiBold.ttf", 14.0f);
  ImFont* fLarge = font("Inter-Bold.ttf", 20.0f);
  ImFont* fMono = font("JetBrainsMono-Regular.ttf", 13.0f);
  ImFont* fMonoBold = font("JetBrainsMono-Bold.ttf", 13.0f);
  ImFont* fItalic = font("Inter-Italic.ttf", 14.0f);  // c080: the Notes page's italic
  // K-560: the Score's music font, in the plugin that has the whole app (the suites' bundles leave it out).
  if (held::score() && !assets.empty()) scoreglyphs::loadFont((fs::path(assets) / "fonts" / "Bravura.otf").u8string());
  if (!fRegular) fRegular = io.Fonts->AddFontDefault();
  app.fontRegular = fRegular;
  app.fontBold = fBold ? fBold : fRegular;
  app.fontLarge = fLarge ? fLarge : app.fontBold;
  app.fontMono = fMono ? fMono : fRegular;
  app.fontMonoBold = fMonoBold ? fMonoBold : app.fontMono;
  app.fontItalic = fItalic;
  io.FontDefault = fRegular;
  theme::apply(true);
  theme::applyFromSettings(app.settings);
  theme::setMarkTextureProvider(&shell::markTexture);
  std::error_code ec;
  fs::create_directories(app.configDir(), ec);
  iniPath_ = (fs::path(app.configDir()) / "plugin-layout.ini").string();
  io.IniFilename = inst_.single() ? nullptr : iniPath_.c_str();  // a suite editor has no layout to keep
  rendererReady_ = ImGui_ImplOpenGL3_Init(glslVersion);
  if (!inst_.single()) app.extraParamMenu = [this](ParamId pid) { macroMenu(inst_, pid); };
  if (prev) ImGui::SetCurrentContext(prev);
  return rendererReady_;
}

void Frame::shutdown() {
  if (!ctx_) return;
  ImGuiContext* prev = ImGui::GetCurrentContext();
  ImGuiContext* mine = imgui(ctx_);
  ImGui::SetCurrentContext(mine);
  if (rendererReady_) ImGui_ImplOpenGL3_Shutdown();
  rendererReady_ = false;
  edzoomui::windowGone();
#ifndef GRIDLINE_SINGLE
  mixcheckui::shutdown(&inst_.app());  // a measurement does not outlive its window
#endif
  helpwindow::windowGone(), helpcard::windowGone(), gsf::live::windowGone();  // K-621
  ImGui::DestroyContext(mine);
  ctx_ = nullptr;
  inst_.app().extraParamMenu = nullptr;
  ImGui::SetCurrentContext(prev != mine ? prev : nullptr);
}

int Frame::cursor() const {
  if (!ctx_) return ImGuiMouseCursor_Arrow;
  ImGuiContext* prev = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(imgui(ctx_));
  const int c = ImGui::GetMouseCursor();
  ImGui::SetCurrentContext(prev);
  return c;
}

void Frame::draw(int winW, int winH, int fbW, int fbH) {
  if (!ctx_ || !rendererReady_ || winW <= 0 || winH <= 0) return;
  makeCurrent();
  lfoui::useWindow(inst_.app());  // K-615: the chosen modulator is this window's
  gsf::live::useWindow();  // K-621: its elements' names
#ifdef GRIDLINE_SINGLE  // K-484: a single-plugin file draws its plugin's editor only
  drawSingle(winW, winH, fbW, fbH);
  (void)layoutDone_, (void)placeRack_, (void)rack_, (void)lastDock_, (void)frameNo_;  // (the workstation's; clang names unused fields)
}
#else
  if (inst_.single()) {
    drawSingle(winW, winH, fbW, fbH);
    return;
  }
  App& app = inst_.app();
  ImGuiIO& io = ImGui::GetIO();
  const double now = nowSeconds();
  io.DeltaTime = last_ > 0 && now > last_ ? static_cast<float>(std::min(0.25, now - last_)) : 1.0f / 60.0f;
  last_ = now;
  app.engine.setMetronome(app.metronome);
  app.engine.setReturnToSeek(menuparity::returnsToSeek(app));
  app.engine.setStopAtEnd(app.settings.getBool("transport.stopAtEnd"));
  app.hint.clear();
  float uiScale = static_cast<float>(std::clamp(app.settings.getNumber("ui.scale"), 0.75, 2.0));
  if (uiScale > 1.0f)
    uiScale = std::max(1.0f, std::min({uiScale, static_cast<float>(winW) / 960.0f, static_cast<float>(winH) / 600.0f}));
  uiScale_ = uiScale;
  io.DisplaySize = ImVec2(static_cast<float>(winW) / uiScale, static_cast<float>(winH) / uiScale);
  io.DisplayFramebufferScale = ImVec2(static_cast<float>(fbW) / io.DisplaySize.x, static_cast<float>(fbH) / io.DisplaySize.y);

  ImGui_ImplOpenGL3_NewFrame();
  newFrame(app);
  keys::escapeFrameBegin();  // K-124
  helpwindow::frameBegin();  // K-621: Esc in the Help window
  helpcard::frameBegin();  // K-621: F1: the element under the pointer
  app.runLater();  // K-621: song edits picked in menus last frame (App::later)
  macroui::frame(app);  // K-621: a macro learning takes the next moved control
  app.followSelection();  // K-621: the rack's and the mixer's selections follow each other
  snapmenu::publishMain(app.playlist.snap);  // K-621: the editors' "Main" snap follows this window's playlist
  publishNewColors(app);  // K-621: the colour new channels and patterns take
  capture::followSettings(app);  // K-479
  pointerGestureFrame(app);  // one undo step per pointer gesture, in every editor
  ui::raiseOnPress();  // K-621: a press of any button on a window brings it forward
  scrollui::afterNewFrame();
  if (ui::SyncDialogSizes(app.settings.getString("ui.dialogSizes"), dialogSizes_)) app.settings.set("ui.dialogSizes", dialogSizes_);  // K-849
  ui::ClampTrackedWindows();  // J-91: floating windows kept in the work area before they are laid out
  ui::wheelFrameBegin();  // K-620: wheel routing over controls in scrolling panes
  const float topH = drawTopBar(app);
  ImGuiViewport* vp = ImGui::GetMainViewport();
  const ImVec2 dpos(vp->WorkPos.x, vp->WorkPos.y + topH), dsize(vp->WorkSize.x, vp->WorkSize.y - topH - theme::kStatusBarH);
  ImGui::SetNextWindowPos(dpos);
  ImGui::SetNextWindowSize(dsize);
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4, 4));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::vec(theme::pal().surface950));
  ImGui::Begin("##dockhost", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus |
                   ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoSavedSettings);
  const ImGuiID dockId = ImGui::GetID("GridlinePluginDock");
  if (app.resetLayout || (!layoutDone_ && !ImGui::DockBuilderGetNode(dockId))) {  // (K-615: View > Reset window layout)
    app.resetLayout = false;
    const ImVec2 inner(dsize.x - 8, dsize.y - 8);
    const workspace::Rect r = shell::buildDefaultLayout(dockId, inner, static_cast<int>(app.doc.song().channels.size()), kHostLinkId);
    rack_[0] = dpos.x + 4 + r.x;
    rack_[1] = dpos.y + 4 + r.y;
    rack_[2] = r.w;
    rack_[3] = r.h;
    placeRack_ = true;
    app.focusWindow = "Playlist";
  }
  layoutDone_ = true;
  if (++frameNo_ == 3)  // dev checks: a window brought to front once the layout exists (e.g. "###HostLink")
    if (const char* f = std::getenv("GRIDLINE_PLUGIN_FOCUS"); f && *f) app.focusWindow = f;
  {
    const ImVec2 avail(dsize.x - 8, dsize.y - 8);
    if (lastDock_[0] > 0 && (std::fabs(avail.x - lastDock_[0]) > 0.5f || std::fabs(avail.y - lastDock_[1]) > 0.5f))
      shell::fitDockTree(ImGui::DockBuilderGetNode(dockId), ImVec2(avail.x / lastDock_[0], avail.y / lastDock_[1]), avail);
    lastDock_[0] = avail.x;
    lastDock_[1] = avail.y;
  }
  ImGui::DockSpace(dockId, ImVec2(0, 0), ImGuiDockNodeFlags_None);
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(3);

  hostbody::frameBegin();  // K-615: a body the Device chain or the clip panel drew last frame keeps its window closed
  drawBrowser(app);
  drawHostLink(inst_);
  drawPlaylist(app);
  clipeditor::drawWindow(app);  // K-615: the audio clip window
  drawLivePads(app);
  drawMasterPanel(app);
  mixcheckui::draw(app);
  layoutparts::draw(app);  // K-615: View > Panels
  drawPianoRoll(app);
  scorepanel::drawWindow(app);  // K-560
  // As in the app (J-77): choosing PAT shows the channel rack, or brings it to the front.
  const RackReveal::Action reveal = app.rackReveal.step(app.engine.mode(), app.showRack);
  if (reveal == RackReveal::Action::Show) app.showRack = true;
  if (placeRack_ && app.showRack) ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
  drawChannelRack(app);
  if (reveal != RackReveal::Action::None)
    if (ImGuiWindow* rw = ImGui::FindWindowByName("Channel rack")) {
      if (rw->DockIsActive && rw->DockNode) {
        if (rw->DockNode->TabBar) rw->DockNode->TabBar->NextSelectedTabId = rw->TabId;
      } else {
        ImGui::BringWindowToDisplayFront(rw);
      }
    }
  if (placeRack_ && app.showRack)
    if (ImGuiWindow* rw = ImGui::FindWindowByName("Channel rack")) {
      ImGui::SetWindowPos(rw, ImVec2(rack_[0], rack_[1]), ImGuiCond_Always);
      ImGui::SetWindowSize(rw, ImVec2(rack_[2], rack_[3]), ImGuiCond_Always);
      placeRack_ = false;
    }
  stageui::sync(app);  // K-615: View > Stage: the mixer shows it
  drawMixer(app);
  lfoui::drawBoard(app);  // K-615: Modulation
  lfoui::drawDetail(app);
  drawChannelSettings(app);
  drawEffectEditor(app);
  packs::drawWindows(app);
  drawAutomationEditor(app);
  drawDialogs(app);
  browserui::drawPluginPicker(app);
  cmdpalette::draw(app);  // K-615: over the windows and dialogs
  if (!app.focusWindow.empty()) {
    ImGui::SetWindowFocus(app.focusWindow.c_str());
    app.focusWindow.clear();
  }
  drawStatusBar(app);
  handleGlobalShortcuts(app);
  app.quitRequested = false;  // the host closes the plugin, not Gridline

  ui::wheelFrameEnd();  // K-620
  gsf::canvasFrameEnd(app.doc);  // K-621: a canvas gesture whose canvas went is closed
  helpwindow::draw(app);  // K-621
  helpcard::draw(app);  // over every window
  modring::flush();  // K-476
  ImGui::Render();
  edzoomui::afterRender();  // K-615: the editors' own size
  glViewport(0, 0, fbW, fbH);
  const ImVec4 bg = theme::vec(theme::pal().chrome);
  glClearColor(bg.x, bg.y, bg.z, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
  app.syncEngine();
}
#endif

}  // namespace gl::plugin
