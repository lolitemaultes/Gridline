// Gridline — "modulation" pack: the note processors that open in their own window (Note Sequencer, Note
// Script): the same editor as on the channel's Misc page, scaled to the window. The pop-out button sits on the
// processor's row in the Note FX list; the window follows the processor while it is moved in the chain and
// closes when the processor is removed. Which windows are open is per-person view state.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "../../app/App.h"
#include "../../core/I18n.h"
#include "modulation_ui.h"
#include "notefx_ui.h"

namespace gl::packs::modulation {

namespace {

struct PopWin {
  ObjectId channel = kNoId;
  int index = 0;
  std::string type;
  bool focus = false;
  float extra = 0, scale = 0;  // (dev: the stretch and the scale it drew at)
};

std::vector<PopWin>& windows() {
  static std::vector<PopWin> v;
  return v;
}

float designWidth(const std::string& type) { return type == "gl.notescript" ? 900.0f : 600.0f; }
bool gDrawingPopout = false;
float gPopoutExtraH = 0;
ImVec2 gDevSize(0, 0);  // dev "notefxpop size W H": the open windows take this size once

bool stretches(const std::string& type) { return type == "gl.notesq"; }

float designHeight(const std::string& type) {
  if (type == "gl.notesq") return 470.0f;
  if (type == "gl.notescript") return 640.0f;
  return 480.0f;
}

}  // namespace

bool noteFxDrawingPopout() { return gDrawingPopout; }
float noteFxPopoutExtraH() { return gDrawingPopout ? gPopoutExtraH : 0.0f; }

bool noteFxPopsOut(const std::string& type) { return type == "gl.notesq" || type == "gl.notescript"; }

bool noteFxWindowOpen(ObjectId channel, int index) {
  for (const auto& w : windows())
    if (w.channel == channel && w.index == index) return true;
  return false;
}

void toggleNoteFxWindow(App& a, ObjectId channel, int index) {
  auto& v = windows();
  for (size_t i = 0; i < v.size(); ++i)
    if (v[i].channel == channel && v[i].index == index) {
      v.erase(v.begin() + static_cast<long>(i));
      return;
    }
  const Channel* c = a.doc.song().channel(channel);
  if (!c || index < 0 || index >= static_cast<int>(c->noteFx.size())) return;
  v.push_back({channel, index, c->noteFx[static_cast<size_t>(index)].type, true});
}

void noteFxMoved(ObjectId channel, int from, int to) {
  for (auto& w : windows())
    if (w.channel == channel) {
      if (w.index == from) w.index = to;
      else if (w.index == to) w.index = from;
    }
}

void drawNoteFxWindows(App& a) {
  auto& v = windows();
  for (size_t i = 0; i < v.size();) {
    PopWin& w = v[i];
    const Channel* c = a.doc.song().channel(w.channel);
    if (!c || w.index < 0 || w.index >= static_cast<int>(c->noteFx.size()) || c->noteFx[static_cast<size_t>(w.index)].type != w.type) {
      // removed, or another processor took its place: find it again in the chain, else close
      int found = -1;
      if (c)
        for (int k = 0; k < static_cast<int>(c->noteFx.size()) && found < 0; ++k)
          if (c->noteFx[static_cast<size_t>(k)].type == w.type && !noteFxWindowOpen(w.channel, k)) found = k;
      if (found < 0) {
        v.erase(v.begin() + static_cast<long>(i));
        continue;
      }
      w.index = found;
    }
    const PluginInfo* info = findPlugin(w.type);
    const float h = designHeight(w.type), dw = designWidth(w.type);
    char title[256];
    std::snprintf(title, sizeof title, "%s  \xC2\xB7  %s###nfxpop%u_%d", info ? i18n::tr(info->name.c_str()) : w.type.c_str(), c->name.c_str(),
                  static_cast<unsigned>(w.channel), w.index);
    ImGui::SetNextWindowSize(ImVec2(dw * 1.06f, dw * 1.06f * h / dw + 48.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(420.0f, stretches(w.type) ? 320.0f : 200.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (gDevSize.x > 0) ImGui::SetNextWindowSize(gDevSize, ImGuiCond_Always);
    if (w.focus) ImGui::SetNextWindowFocus(), w.focus = false;
    bool open = true;
    if (ImGui::Begin(title, &open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse)) {
      const ImVec2 room = ImGui::GetContentRegionAvail();
      const float width = std::max(200.0f, std::min(room.x, room.y * dw / h));
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (room.x - width) * 0.5f));
      // cleanup-079 round 2: an editor that stretches takes the height the window has beyond its fitted size
      // (the scale is fitted to its smallest height, so a taller window lengthens it instead of leaving a gap).
      gPopoutExtraH = stretches(w.type) ? std::max(0.0f, std::floor(room.y * dw / width - h - 2.0f)) : 0.0f;
      w.extra = gPopoutExtraH, w.scale = width / dw;
      gDrawingPopout = true;
      drawNoteFxEditor(a, w.channel, w.index, width);
      gDrawingPopout = false;
    }
    ImGui::End();
    if (i + 1 == v.size()) gDevSize = ImVec2(0, 0);
    if (!open) {
      v.erase(v.begin() + static_cast<long>(i));
      continue;
    }
    ++i;
  }
}

// Dev: "notefxpop <channel index> <processor index>" opens or closes the window; "notefxpop list" prints them;
// "notefxpop size W H" sizes the open windows.
bool noteFxDevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args) {
  if (scriptDevCommand(a, cmd, args)) return true;
  if (cmd != "notefxpop") return false;
  if (!args.empty() && args[0] == "list") {
    std::printf("notefxpop open %zu\n", windows().size());
    for (const auto& w : windows()) std::printf("notefxpop window %u %d %s extra %.0f scale %.2f\n", static_cast<unsigned>(w.channel), w.index, w.type.c_str(), static_cast<double>(w.extra), static_cast<double>(w.scale));
    return true;
  }
  if (args.size() >= 3 && args[0] == "size") {
    gDevSize = ImVec2(static_cast<float>(std::atof(args[1].c_str())), static_cast<float>(std::atof(args[2].c_str())));
    return true;
  }
  if (args.size() < 2) return true;
  const int ci = std::atoi(args[0].c_str()), fi = std::atoi(args[1].c_str());
  const auto& chans = a.doc.song().channels;
  if (args[0] == "settings") toggleNoteFxWindow(a, a.settingsChannel, fi);  // the channel window's channel
  else if (ci >= 0 && ci < static_cast<int>(chans.size())) toggleNoteFxWindow(a, chans[static_cast<size_t>(ci)].id, fi);
  std::printf("notefxpop open %zu\n", windows().size());
  return true;
}

}  // namespace gl::packs::modulation
