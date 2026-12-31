// Gridline K-473: the start's notices about plugins that closed Gridline last time (PluginSafetyUi.h).
#include "PluginSafetyUi.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include "../../third_party/imgui/imgui.h"
#include "../core/I18n.h"
#include "../host/HostedPlugins.h"
#include "../host/PluginHealth.h"
#include "../host/PluginPrefs.h"
#include "../host/SafeMode.h"
#include "../core/Crash.h"
#include "App.h"
#include "DialogLayout.h"
#include "HostedUi.h"
#include "PluginReportUi.h"
#include "Windows.h"
#include "Theme.h"
#include "Widgets.h"

namespace gl::pluginsafetyui {

using i18n::tr;
using theme::pal;
namespace health = host::health;

namespace {

constexpr float kWidth = 520.0f;
constexpr float kButtonGap = 8.0f;
constexpr const char* kPopup = "##pluginsafety";

struct Notice {
  bool crashLoop = false;  // S5: the last two starts ended in a crash within a minute
  std::string updated;     // S6: the type that was updated since it was moved to its own process
  health::Decision d;
  std::string title, lead, detail;
  const char* buttons[3] = {nullptr, nullptr, nullptr};  // the first is the suggested one
};
std::deque<Notice> gQueue;
int gDevPress = -1;  // dev input: the button pressed in the next frame

std::string fmt1(const char* f, const std::string& a) {
  char buf[640];
  std::snprintf(buf, sizeof buf, tr(f), a.c_str());
  return buf;
}
std::string fmt2(const char* f, const std::string& a, const std::string& b) {
  char buf[640];
  std::snprintf(buf, sizeof buf, tr(f), a.c_str(), b.c_str());
  return buf;
}

std::string namesOf(const std::vector<std::string>& types) {
  std::string out;
  for (const std::string& t : types) {
    const auto c = host::hostedClass(t);
    std::string n = c ? c->name + " (" + c->formatLabel() + ")" : t;
    if (!out.empty()) out += ", ";
    out += n;
  }
  return out;
}

Notice make(const health::Decision& d) {
  Notice n;
  n.d = d;
  const std::string name = d.types.size() > 1 ? namesOf(d.types) : d.name;
  const char* doing = health::doingWords(d.what);
  if (d.action == health::Action::Auto) {
    n.title = tr("A plugin now runs in its own process");
    n.lead = *doing ? fmt2("%s closed Gridline last time, while %s.", name, tr(doing)) : fmt1("%s closed Gridline last time.", name);
    n.detail = tr("It now runs in its own process, so it cannot take Gridline down again. It works as before, with its own window. To undo this, keep it inside Gridline here or in Plugin Manager.");
    n.buttons[0] = "OK";
    n.buttons[1] = "Keep it inside Gridline";
    return n;
  }
  n.title = d.kind == "freeze" ? fmt1("%s stopped Gridline answering last time", name) : fmt1("%s closed Gridline last time", name);
  n.lead = *doing ? fmt1("This happened while it was %s. In its own process it could not take Gridline down again.", tr(doing))
                  : std::string(tr("In its own process it could not take Gridline down again."));
  switch (d.why) {
    case health::AskWhy::Freeze: n.detail = tr("A plugin that stops answering in its own process leaves Gridline answering. Gridline asks first, as this was not a crash."); break;
    case health::AskWhy::Shared: n.detail = tr("The crash was in a file these plugins share, so Gridline cannot tell which one it was. Your choice applies to all of them."); break;
    case health::AskWhy::Unsure: n.detail = tr("An older crash report points at this plugin's file, but Gridline cannot be sure it was this plugin."); break;
    case health::AskWhy::Ara: n.detail = tr("In its own process it cannot edit audio clips: the clips it edits play unedited."); break;
    case health::AskWhy::NoOwnWindow: n.detail = tr("On this system a plugin in its own process cannot show its own window yet: Gridline shows its parameters instead."); break;
    case health::AskWhy::KeptInside: n.detail = tr("You chose to keep it inside Gridline after an earlier crash."); break;
    case health::AskWhy::None: break;
  }
  n.buttons[0] = "Run it in its own process";
  n.buttons[1] = "Leave it as it is";
  n.buttons[2] = "Don't load it for now";
  return n;
}

// S6: a plugin moved to its own process after a crash has been updated since: try it inside again?
// Asked once per installed version; without an answer nothing changes.
Notice updatedNotice(const std::string& type, const host::HostedClass& c) {
  Notice n;
  n.updated = type;
  n.title = fmt1("%s was updated. Try it inside Gridline again?", c.name);
  n.lead = fmt1("%s has been running in its own process since it closed Gridline. The new version may have fixed that.", c.name);
  n.detail = tr("Inside Gridline it works as before. If it closes Gridline again, it goes back to its own process at the next start. Plugin Manager can move it either way at any time.");
  n.buttons[0] = "Try it inside Gridline";
  n.buttons[1] = "Keep it in its own process";
  return n;
}

// S6: plugins moved to their own process after a crash that have been updated since (asked once per
// version). Looked at the start and again whenever the registered plugins change (a scan that ends later).
uint64_t gUpdatedGeneration = ~uint64_t{0};
void queueUpdated(App& a) {
  if (a.embedded) return;  // (inside another program nothing is moved, so nothing is asked)
  gUpdatedGeneration = host::hostedClassesGeneration();
  for (const std::string& t : host::pluginPrefs().autoSandbox) {
    if (t.compare(0, 3, "gl.") == 0) continue;  // (never moved: Gridline's own)
    const auto c = host::hostedClass(t);
    if (!c || !health::offerTryInside(health::record(t), c->version)) continue;
    gQueue.push_back(updatedNotice(t, *c));
    health::noteUpdateAsked(t, c->version);
  }
}

Notice crashLoopNotice() {
  Notice n;
  n.crashLoop = true;
  n.title = tr("Gridline closed twice right after starting");
  n.lead = tr("Safe mode starts Gridline with third-party plugins off, so a plugin cannot keep it from starting.");
  n.detail = tr("Your projects keep every plugin's settings. In safe mode you can turn single plugins off in Plugin Manager, then restart normally.");
  n.buttons[0] = "Restart in safe mode";
  n.buttons[1] = "Start normally";
  return n;
}

// The strip shown all the time in safe mode, low in the middle of the main window: what is off and the
// way out. Its own small window over every layout (Studio, Clips, Smooth, Tracker).
void safeModeBar(App& a) {
  if (!host::safemode::on()) return;
  const auto& P = pal();
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y - theme::kS6 * 2.0f), ImGuiCond_Always, ImVec2(0.5f, 1.0f));
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS3, theme::kS2));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, theme::radius());
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, P.surface800);
  ImGui::PushStyleColor(ImGuiCol_Border, P.hot);
  const ImGuiWindowFlags fl = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                              ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
  if (ImGui::Begin("##safemodebar", nullptr, fl)) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.hot), "%s", tr("Safe mode"));
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.text), "%s", tr("Third-party plugins are off. Projects keep their settings."));
    ImGui::SameLine(0, theme::kS3);
    if (ui::TextButton("Plugin Manager", false, 0, "Turn single plugins off before you restart normally")) a.showPluginManager = true;
    ImGui::SameLine(0, kButtonGap);
    if (ui::PrimaryButton("Restart normally")) restart(a, false);
  }
  ImGui::End();
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(3);
}

void apply(App& a, const Notice& n, int hit) {
  if (n.crashLoop) {
    if (hit == 0) restart(a, true);
    return;
  }
  if (!n.updated.empty()) {  // S6: a clean slate (not "kept inside": a new crash moves it again)
    if (hit == 0) {
      const std::string t = n.updated;
      changeHostedPlacement(a, t, [&] {
        host::PluginPrefs p = host::pluginPrefs();
        p.autoSandbox.erase(t);
        p.keepInside.erase(t);
        host::setPluginPrefs(p);
        health::clearMoved(t);
      });
    }
    return;
  }
  for (const std::string& t : n.d.types) {
    if (n.d.action == health::Action::Auto) {
      if (hit == 1)
        changeHostedPlacement(a, t, [&] {
          host::setAutoSandbox(t, false);  // kept inside from now on; a later crash asks first
          health::clearMoved(t);
        });
      continue;
    }
    if (hit == 0) {
      const auto c = host::hostedClass(t);
      changeHostedPlacement(a, t, [&] {
        host::setAutoSandbox(t, true);
        health::noteMoved(t, c ? c->version : std::string(), crash::pluginCallWord(n.d.what));
      });
    } else if (hit == 2) {
      changeHostedPlacement(a, t, [&] { host::setPluginDisabled(t, true); });
    }
  }
  if (n.d.action != health::Action::Auto && hit == 2) a.notify(tr("Turned off for now: Plugin Manager turns it back on. Your projects keep its settings."));
}

int drawBody(const Notice& n, ImFont* bold) {
  const auto& P = pal();
  if (bold) ImGui::PushFont(bold, theme::kFontTitle);
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + kWidth);
  ImGui::PushStyleColor(ImGuiCol_Text, P.text);
  ImGui::TextUnformatted(n.title.c_str());
  ImGui::PopStyleColor();
  ImGui::PopTextWrapPos();
  if (bold) ImGui::PopFont();
  ImGui::Dummy(ImVec2(0, theme::kS1));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + kWidth);
  ImGui::PushStyleColor(ImGuiCol_Text, P.text);
  ImGui::TextUnformatted(n.lead.c_str());
  ImGui::PopStyleColor();
  ImGui::PopTextWrapPos();
  if (!n.detail.empty()) {
    ImGui::Dummy(ImVec2(0, theme::kS1));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float pad = theme::kS3;
    const float textW = kWidth - 2 * pad;
    const float textH = ImGui::CalcTextSize(n.detail.c_str(), nullptr, false, textW).y;
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const ImVec2 b(a.x + kWidth, a.y + textH + 2 * pad);
    dl->AddRectFilled(a, b, P.surface800, theme::radius());
    dl->AddRect(a, b, P.line, theme::radius());
    dl->AddRectFilled(a, ImVec2(a.x + 3, b.y), P.accent, theme::radius(), ImDrawFlags_RoundCornersLeft);
    ImGui::SetCursorScreenPos(ImVec2(a.x + pad, a.y + pad));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + textW);
    ImGui::PushStyleColor(ImGuiCol_Text, P.textDim);
    ImGui::TextUnformatted(n.detail.c_str());
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
    ImGui::SetCursorScreenPos(ImVec2(a.x, b.y));
  }
  ImGui::Dummy(ImVec2(kWidth, theme::kS3));
  float total = 0;
  int count = 0;
  for (const char* b : n.buttons)
    if (b) {
      total += ui::TextButtonWidth(b);
      ++count;
    }
  total += kButtonGap * static_cast<float>(std::max(0, count - 1));
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + kWidth - total);
  int clicked = -1;
  for (int i = count - 1; i >= 0; --i) {
    if (i != count - 1) ImGui::SameLine(0, kButtonGap);
    ImGui::PushID(i);
    const float w = ui::TextButtonWidth(n.buttons[i]);
    if (i == 0 ? ui::PrimaryButton(n.buttons[i], w) : ui::TextButton(n.buttons[i], false, w)) clicked = i;
    ImGui::PopID();
  }
  return clicked;
}

}  // namespace

void restart(App& a, bool safeMode) {
  a.guardUnsaved([&a, safeMode]() {
    if (!crash::startSelf(safeMode ? std::vector<std::string>{"--safe-mode"} : std::vector<std::string>{})) {
      a.notify(tr("Gridline could not start again: start it yourself."), true);
      return;
    }
    a.doc.markSaved();  // the question was answered: quitting does not ask again
    a.quitRequested = true;
  });
}

void startup(App& a) {
  if (a.embedded) return;  // inside another program: the host owns the process
  // S5: the last two starts ended within a minute: offer safe mode (never forced). Scripted test runs
  // (the crash sentinel set) leave it out unless the test asks for it.
  const bool scripted = std::getenv("GRIDLINE_CRASH_TEST_SENTINEL") && !std::getenv("GRIDLINE_TEST_CRASH_LOOP");
  if (!host::safemode::on() && !scripted && host::safemode::crashLoop(host::safemode::recentSessions(a.configDir()))) gQueue.push_back(crashLoopNotice());
  host::safemode::noteStart(a.configDir(), crash::ownPid());
  host::health::load(a.configDir());
  for (const health::Decision& d : health::processReports(a.configDir(), a.embedded)) gQueue.push_back(make(d));
  queueUpdated(a);
}

size_t pending() { return gQueue.size(); }

void draw(App& a) {
  safeModeBar(a);
  if (!a.embedded && gUpdatedGeneration != ~uint64_t{0} && host::hostedClassesGeneration() != gUpdatedGeneration) queueUpdated(a);
  if (gQueue.empty()) return;
  if (!ImGui::IsPopupOpen(kPopup)) ImGui::OpenPopup(kPopup);
  ui::PlaceNextDialog(ImVec2(kWidth + 2 * theme::kS6, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS6, theme::kS6 - 4));
  const bool open = ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
  ImGui::PopStyleVar();
  if (!open) return;
  int hit = drawBody(gQueue.front(), a.fontBold);
  if (gDevPress >= 0) {
    hit = gDevPress;
    gDevPress = -1;
  }
  if (hit >= 0) {
    const Notice n = gQueue.front();
    gQueue.pop_front();
    ImGui::CloseCurrentPopup();
    apply(a, n, hit);
  }
  ImGui::EndPopup();
}

bool devCommand(App& a, const std::vector<std::string>& args, int frame) {
  const std::string what = args.empty() ? "state" : args[0];
  if (what == "press" && args.size() > 1) {
    gDevPress = std::atoi(args[1].c_str());
  } else if (what == "report") {  // the live plugin report (S4)
    pluginreportui::devReport(a, frame);
  } else if (what == "plugins") {  // the Performance window on its Plugins tab
    openPerformancePlugins(a);
  } else if (what == "reload" && args.size() > 2) {  // S6: reload <mixer index> <slot>: the crashed panel's Reload
    const Song& s = a.doc.song();
    const size_t mi = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
    if (mi < s.mixer.size()) reloadHostedPlugin(a, PluginTarget{s.mixer[mi].id, std::atoi(args[2].c_str())});
  } else if (what == "turnoff" && args.size() > 1) {  // S6: the crashed panel's "Turn it off for now"
    turnOffForNow(a, args[1]);
  } else if (what == "health" && args.size() > 1) {  // S6: this session's crashes in its own process and the record
    const health::Record r = health::record(args[1]);
    int own = 0, closed = 0;
    for (const auto& e : r.events) own += e.kind == "sandbox-crash", closed += e.kind == "crash";
    std::printf("pluginsafety frame %d: session %d offer-off %d events own-process %d closed-gridline %d disabled %d\n", frame, health::sessionCrashes(args[1]),
                health::offerTurnOff(args[1]) ? 1 : 0, own, closed, host::pluginDisabled(args[1]) ? 1 : 0);
  } else if (what == "safemode") {
    std::printf("pluginsafety frame %d: safemode %d\n", frame, host::safemode::on() ? 1 : 0);
  } else if (what == "prefs") {
    const host::PluginPrefs p = host::pluginPrefs();
    auto list = [](const std::set<std::string>& s) {
      std::string o;
      for (const auto& t : s) o += " " + t;
      return o;
    };
    std::printf("pluginsafety frame %d: auto%s | keep%s | off%s\n", frame, list(p.autoSandbox).c_str(), list(p.keepInside).c_str(), list(p.disabled).c_str());
  } else {
    std::printf("pluginsafety frame %d: notices %zu\n", frame, gQueue.size());
    for (const Notice& n : gQueue)
      std::printf("  notice %s %s why %d types %zu first %s: %s\n", n.crashLoop ? "crashloop" : !n.updated.empty() ? "updated" : n.d.action == health::Action::Auto ? "moved" : "ask", n.d.kind.c_str(),
                  static_cast<int>(n.d.why), n.d.types.size(), n.d.types.empty() ? "" : n.d.types[0].c_str(), n.title.c_str());
  }
  std::fflush(stdout);
  return true;
}

}  // namespace gl::pluginsafetyui
