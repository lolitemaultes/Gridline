// Gridline — K-620, K-621: the plugin window's own frame (src/plugin/PluginFrame.cpp), drawn in the
// plugin's real view under X11 and driven with pointer events, in both of its windows: Gridline as a
// plugin, and one built-in plugin on its own (Kerf).
//  - K-621: a menu command that puts its edit off to the next frame (App::later) takes effect.
//  - The view closes before its host's window goes, on another X connection (no X error).
//  - K-615: every window the View menu opens is drawn.
//  - K-560: the Sheet music window has its fonts, so it writes pages.
//  - K-620: a wheel turn over a knob does not keep the wheel from the panes for good.
//  - K-475: in a narrow window (Trim) the "Save as a user preset" pop-up stays whole, below the header's row.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "app/HelpWindow.h"
#include "app/HelpCard.h"
#include "app/App.h"
#include "app/ClipEditor.h"
#include "app/CommandPaletteUi.h"
#include "app/DialogLayout.h"
#include "app/EditorZoomUi.h"
#include "app/GsfCanvas.h"
#include "app/GsfLive.h"
#include "app/HostedBodies.h"
#include "app/LayoutShellUi.h"
#include "app/LfoUi.h"
#include "app/MacroUi.h"
#include "app/PluginUI.h"
#include "app/SheetMusicUi.h"
#include "app/StageViewInternal.h"
#include "app/Theme.h"
#include "app/TrackerView.h"
#include "app/Widgets.h"
#include "app/Windows.h"
#include "app/imgui_hooks/ImGuiItemHook.h"
#include "core/Document.h"
#include "core/I18n.h"
#include "core/Lfo.h"
#include "core/Macros.h"
#include "core/Timeline.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "plugin/PluginCore.h"
#include "plugin/PluginView.h"
// Last: its macros (None, Bool, ...) are names in the headers above.
#include <X11/Xlib.h>

using namespace gl;

namespace {

struct Window_ {  // the host's window with Gridline's view in it
  Display* d = nullptr;
  ::Window win = 0;
  std::unique_ptr<plugin::View> view;
  ImGuiContext* ctx = nullptr;

  // How the host answers the view's wish for another size: it does not, it refuses, or it gives it.
  enum class Host { Silent, Refuses, Grants };
  int asks = 0;

  Window_(plugin::Instance& inst, int w, int h, Host host = Host::Silent) {
    d = XOpenDisplay(nullptr);
    if (!d) return;
    // Right of the display's own pointer: the tests send theirs themselves, and another program's window coming up over
    // this one under the real pointer (tests run side by side on one display) told the view that the pointer had left.
    ::Window root = 0, child = 0;
    int px = 0, py = 0, x = 0, y = 0;
    unsigned mask = 0;
    XQueryPointer(d, DefaultRootWindow(d), &root, &child, &px, &py, &x, &y, &mask);
    win = XCreateSimpleWindow(d, DefaultRootWindow(d), px + 8, 0, static_cast<unsigned>(w), static_cast<unsigned>(h), 0, 0, 0);
    XMapWindow(d, win);
    XSync(d, False);
    view = plugin::createView(inst);
    if (host != Host::Silent)
      view->requestResize = [this, host](int nw, int nh) {
        ++asks;
        if (host == Host::Refuses) return false;
        XResizeWindow(d, win, static_cast<unsigned>(nw), static_cast<unsigned>(nh));
        XSync(d, False);
        view->setSize(nw, nh);
        return true;
      };
    if (!view->attach(reinterpret_cast<void*>(static_cast<uintptr_t>(win)))) view.reset();
    if (view && !inst.single()) view->setSize(w, h);
    frames(6);
    if (view && view->frame()) ctx = static_cast<ImGuiContext*>(view->frame()->imguiContext());
  }
  ~Window_() {
    view.reset();
    if (win) XDestroyWindow(d, win);
    if (d) XCloseDisplay(d);
  }
  void frames(int n) {
    for (int k = 0; k < n && view; ++k) view->tick();
  }
  ImGuiIO& io() {
    ImGui::SetCurrentContext(ctx);
    return ImGui::GetIO();
  }
  void move(ImVec2 p) {
    io().AddMousePosEvent(p.x, p.y);
    frames(2);
  }
  void click(ImVec2 p, int button = 0) {
    move(p);
    io().AddMouseButtonEvent(button, true);
    frames(2);
    io().AddMouseButtonEvent(button, false);
    frames(3);
  }
  void wheel(ImVec2 p, float y) {
    move(p);
    io().AddMouseWheelEvent(0, y);
    frames(2);
  }
  // The middle of an element by its path; false when it is not on screen.
  bool at(const std::string& path, ImVec2& p) {
    ImGui::SetCurrentContext(ctx);
    const gsf::live::Rec* r = gsf::live::find(path);
    if (!r) {
      std::printf("# no element \"%s\"; there are:\n", path.c_str());
      for (const auto& e : gsf::live::frame()) std::printf("#   %s\n", e.path.c_str());
      return false;
    }
    p = ImVec2((r->min.x + r->max.x) * 0.5f, (r->min.y + r->max.y) * 0.5f);
    return true;
  }
  // The wide mixer, on its own: a narrow one is a column that scrolls by itself.
  void wideMixer(App& a) {
    a.focusWindow = "Mixer";
    frames(4);
    ImGui::SetCurrentContext(ctx);
    if (ImGuiWindow* m = ImGui::FindWindowByName("Mixer###Mixer")) {
      ImGui::DockContextProcessUndockWindow(ctx, m);
      ImGui::SetWindowPos(m, ImVec2(20, 380));
      ImGui::SetWindowSize(m, ImVec2(1300, 680));
    }
    frames(6);
  }
  // Clicks an entry of the menu that is open: the pointer goes down the menu until the entry is under it.
  bool pick(const char* label) {
    ImGui::SetCurrentContext(ctx);
    ImGuiContext& g = *ctx;
    if (g.OpenPopupStack.empty() || !g.OpenPopupStack.back().Window) return false;
    const ImGuiWindow* w = g.OpenPopupStack.back().Window;
    const ImGuiID id = ImHashStr("", 0, ImHashStr(label, 0, w->ID));
    for (float y = w->Pos.y + 4; y < w->Pos.y + w->Size.y; y += 6) {
      const ImVec2 p(w->Pos.x + 40, y);
      move(p);
      if (g.HoveredId != id) continue;
      click(p);
      return true;
    }
    return false;
  }
};

void fullWindow() {
  plugin::Instance inst(plugin::Variant::Instrument);
  App& a = inst.app();
  a.doc.addChannel("Clone me", "gl.synth");
  const ObjectId ch = a.doc.song().channels.back().id;
  a.showRack = a.showMixer = true;
  Window_ w(inst, 1600, 1100);
  expect(w.ctx != nullptr, "K-621: Gridline's plugin window draws");
  if (!w.ctx) return;

  // K-621: Clone in a channel's menu.
  a.focusWindow = "Channel rack";
  w.frames(4);
  ImVec2 p;
  const size_t before = a.doc.song().channels.size();
  const bool row = w.at("channelRack/row[#channel:" + std::to_string(ch) + "]/name", p);
  expect(row, "K-621: the channel is in the rack");
  if (row) {
    w.click(p, 1);
    expect(w.pick("Clone"), "K-621: its menu has Clone");
    w.frames(3);
    expect(a.doc.song().channels.size() == before + 1, "K-621: Clone in the channel's menu makes the channel (plugin window)");
    expect(a.later_.empty(), "K-621: no edit is left waiting (plugin window)");
  }

  // K-479: Capture's "Listen to what I play" counts in the plugin at once (its step ran in the application only).
  if (a.playedLog) {
    const bool was = a.settings.getBool("capture.enabled");
    a.settings.set("capture.enabled", !was);
    w.frames(2);
    expect(a.playedLog->enabled == !was, "K-479: Capture's listening switch takes effect in the plugin window");
    a.settings.set("capture.enabled", was);
    w.frames(2);
    expect(a.playedLog->enabled == was, "K-479: ... and back");
  } else {
    expect(false, "K-479: the plugin has a played log");
  }

  // K-620: the wheel over a knob, then over the mixer's strips.
  w.wideMixer(a);
  const std::string strip = "mixer/strips/strip[#mixer:" + std::to_string(a.doc.song().mixer[1].id) + "]/";
  ImVec2 plate, knob;
  const bool mixer = w.at(strip + "plate", plate) && w.at("channelRack/row[#channel:" + std::to_string(ch) + "]/volume", knob);
  expect(mixer, "K-620: the mixer's strips and the rack's knob are on screen");
  if (!mixer) return;
  w.move(plate);
  ImGuiWindow* strips = w.ctx->HoveredWindow;
  const auto scrolls = [&] {
    const float x = strips->Scroll.x, y = strips->Scroll.y;
    w.wheel(plate, -1);
    w.frames(20);
    const bool moved = strips->Scroll.x != x || strips->Scroll.y != y;
    w.wheel(plate, 1);
    w.frames(20);
    return moved;
  };
  expect(strips && scrolls(), "K-620: the wheel over the strips moves them");
  const float gain = a.doc.song().channel(ch)->gain;
  w.wheel(knob, -1);
  w.frames(3);
  expect(a.doc.song().channel(ch)->gain != gain, "K-620: the wheel over a knob of the rack turns it");
  expect(strips && scrolls(), "K-620: the wheel still moves the mixer's strips after that");

  // Two of Gridline's plugin windows in one program: a scroll in one stays in it.
  plugin::Instance inst2(plugin::Variant::Instrument);
  App& b = inst2.app();
  b.showMixer = true;
  Window_ w2(inst2, 1600, 1100);
  if (!w2.ctx) return;
  w2.wideMixer(b);
  ImGuiWindow* other = nullptr;
  for (ImGuiWindow* x : w2.ctx->Windows)
    if (strips && x->ID == strips->ID) other = x;
  expect(other && other->ScrollMax.x > 0, "K-620: a second plugin window has the same mixer");
  if (!other) return;
  w.wheel(plate, -1);
  w.frames(60);
  const float far = strips->Scroll.x;
  w.wheel(plate, 1);
  w.frames(60);
  const float near = strips->Scroll.x;
  w.wheel(plate, -1);
  for (int k = 0; k < 60; ++k) w2.frames(1), w.frames(1);
  expect(far > near && strips->Scroll.x == far && other->Scroll.x == 0,
         "K-620: a scroll in one plugin window goes its whole way while the other draws, and does not move it");
}

// K-615: what View (its Panels too) and the audio clips open in the plugin window is drawn there.
void viewWindows() {
  plugin::Instance inst(plugin::Variant::Instrument);
  App& a = inst.app();
  Window_ w(inst, 1600, 1100);
  if (!w.ctx) return;
  // The windows drawn now; a new one is what an entry opened.
  const auto drawn = [&] {
    ImGui::SetCurrentContext(w.ctx);
    std::vector<ImGuiID> ids;
    for (const ImGuiWindow* x : w.ctx->Windows)
      if (x->WasActive && !(x->Flags & ImGuiWindowFlags_Tooltip) && (x->DockIsActive || !(x->Flags & ImGuiWindowFlags_ChildWindow))) ids.push_back(x->ID);
    return ids;
  };
  const auto opens = [&](const char* what, const std::function<void()>& open, const std::function<void()>& close) {
    const std::vector<ImGuiID> before = drawn();
    open();
    w.frames(6);
    int added = 0;
    for (ImGuiID id : drawn()) added += std::find(before.begin(), before.end(), id) == before.end();
    expect(added > 0, (std::string("K-615: ") + what + " is drawn in the plugin window").c_str());
    close();
    w.frames(4);
  };
  const auto flag = [&](const char* what, bool* f) {
    expect(f != nullptr, (std::string("K-615: ") + what + " has its open flag").c_str());
    if (!f) return;
    *f = false;
    w.frames(4);
    opens(what, [f] { *f = true; }, [f] { *f = false; });
  };
  const std::pair<const char*, bool*> view[] = {
      {"Playlist", &a.showPlaylist},        {"Channel rack", &a.showRack},   {"Piano roll", &a.showPiano},
      {"Mixer", &a.showMixer},              {"Modulation", &a.showLfoBoard}, {"Browser", &a.showBrowser},
      {"Master chain", &a.showMaster},      {"Pads", &a.showLivePads},       {"Undo history", &a.showHistory},
      {"History timeline", &a.showHistoryTimeline}, {"Performance", &a.showPerformance}, {"Groove editor", &a.showGroove}};
  for (const auto& [what, f] : view) flag(what, f);
  for (const char* part : {"Inspector", "Library", "Lists", "Device chain", "Clip panel", "Track scopes", "Info box", "Files", "Notes",
                           "Pattern editor", "Order list"})
    flag(part, layoutui::windowOpenFlag(a, part));
  const ObjectId smp = a.doc.addChannel("Sample", "gl.sampler");
  opens("the audio clip window", [&] { expect(clipeditor::openChannel(a, smp, 0), "K-615: a sampler channel opens in the audio clip window"); },
        [] { clipeditor::closeWindow(); });
  opens("the command palette", [&] { cmdpalette::open(a); }, [&] { cmdpalette::close(); });

  // Stage is the mixer's other view: choosing it opens the mixer.
  a.showStage = a.showMixer = false;
  w.frames(3);
  a.showStage = true;
  w.frames(3);
  expect(a.showMixer, "K-615: View > Stage opens the mixer on its Stage view");
  a.showStage = a.showMixer = false;
  w.frames(3);

  // PAT shows a closed channel rack, as in the app.
  a.engine.setMode(PlayMode::Song);
  a.showRack = false;
  w.frames(3);
  a.engine.setMode(PlayMode::Pattern);
  w.frames(3);
  expect(a.showRack, "K-615: choosing PAT shows the channel rack");

  a.resetLayout = true;
  w.frames(3);
  expect(!a.resetLayout, "K-615: View > Reset window layout is carried out");

  // What a plugin window cannot do is not offered (its View menu; the palette lists the same entries).
  for (const cmdpalette::CommandInfo& c : cmdpalette::commandList(a))
    if (c.path.find("Workspaces") != std::string::npos || c.path.find("Window layout") != std::string::npos ||
        c.label == "Reopen closed pane tab" || c.label == "Bring all windows back into Gridline")
      expect(false, ("K-615: not offered in a plugin: " + c.path + " > " + c.label).c_str());

  // An editor larger or smaller than its design size: the picture is scaled into its window and the pointer
  // meets the control that shows under it.
  const auto spill = [&](const char* host) {  // how far anything drawn in `host` reaches past it, px
    ImGui::SetCurrentContext(w.ctx);
    const ImGuiWindow* h = nullptr;
    for (const ImGuiWindow* x : w.ctx->Windows)
      if (x->WasActive && std::string(x->Name).find(host) != std::string::npos && !(x->Flags & ImGuiWindowFlags_ChildWindow)) h = x;
    float far = h ? 0.0f : 1e6f;
    for (const ImGuiWindow* x : w.ctx->Windows) {
      if (!h || !x->WasActive || x->RootWindow != h->RootWindow || x == h) continue;
      for (const ImDrawCmd& c : x->DrawList->CmdBuffer)
        if (c.ElemCount > 0)
          far = std::max({far, h->Pos.x - c.ClipRect.x, h->Pos.y - c.ClipRect.y, c.ClipRect.z - h->Pos.x - h->Size.x, c.ClipRect.w - h->Pos.y - h->Size.y});
    }
    return far;
  };
  a.showRack = a.showMixer = false;
  bool* chain = layoutui::windowOpenFlag(a, "Device chain");
  *chain = true;
  w.frames(20);
  expect(spill("Device chain") <= 1.0f, "K-615: the Device chain's editors are drawn inside its window");
  bool sharp = true;  // (a font left at density 0 draws nothing: the tempo and the rack's numbers went blank)
  for (const ImFont* f : w.ctx->IO.Fonts->Fonts) sharp = sharp && f->CurrentRasterizerDensity > 0;
  expect(sharp, "K-615: the other windows' text stays while the Device chain is open");
  *chain = false;
  platform::unsetEnv("GRIDLINE_PLUGIN_WINDOW_SIZE");
  a.settings.set("ui.pluginWindowSize", 1.5);
  a.settingsChannel = a.doc.song().channels.back().id;
  for (const Channel& c : a.doc.song().channels)
    if (c.plugin.type == "gl.synth") a.settingsChannel = c.id;
  w.frames(20);
  for (const ImGuiWindow* x : std::vector<ImGuiWindow*>(w.ctx->Windows.begin(), w.ctx->Windows.end()))
    if (x->WasActive && std::string(x->Name).find("###channelsettings") != std::string::npos && !(x->Flags & ImGuiWindowFlags_ChildWindow)) {
      const ImVec2 at(std::round(x->Pos.x + x->Size.x * 0.5f), std::round(x->Pos.y + x->Size.y * 0.7f));
      w.move(at);
      const ImVec2 in = w.io().MousePos, back = edzoomui::toScreen("channelsettings", in);
      expect((std::fabs(in.x - at.x) > 1 || std::fabs(in.y - at.y) > 1) && std::fabs(back.x - at.x) < 2 && std::fabs(back.y - at.y) < 2,
             "K-615: over an editor at 150 % the pointer meets the control that shows under it");
    }
  a.settingsChannel = kNoId;
  a.settings.set("ui.pluginWindowSize", 1.0);

  // Words a user must read are whole: Stage's first card and its bar in a side column and in a narrow mixer.
  for (const auto& [vw, vh] : {std::pair<int, int>{1280, 800}, {plugin::kMinViewW, 480}}) {
    plugin::Instance si(plugin::Variant::Instrument);
    App& s = si.app();
    Window_ ws(si, vw, vh);
    if (!ws.ctx) break;
    s.resetLayout = true;  // (not the windows an earlier check left)
    s.showMixer = true;
    ws.frames(6);
    s.showStage = true;
    ws.frames(8);
    int seen = 0;
    ImVec2 c0(0, 0), c1(0, 0);  // the "Whole stage" card (a chosen track has a card of its own below it)
    for (const ImGuiWindow* x : ws.ctx->Windows) {
      const std::string n = x->Name;
      const bool card = n.find("##stagecard") != std::string::npos, bar = n.find("##stagetb") != std::string::npos;
      if (!x->WasActive || !x->ParentWindow || (!card && !bar)) continue;
      ++seen;
      if (card) c0 = x->Pos, c1 = ImVec2(x->Pos.x + x->Size.x, x->Pos.y + x->Size.y);
      ImRect in = x->ParentWindow->InnerRect;
      for (const ImGuiWindow* up = x->ParentWindow; up; up = up->ParentWindow) in.ClipWith(up->InnerRect);
      in.ClipWith(ImRect(ImVec2(0, 0), ws.ctx->IO.DisplaySize));
      const bool whole = x->Pos.x >= in.Min.x && x->Pos.y >= in.Min.y && x->Pos.x + x->Size.x <= in.Max.x + 0.5f && x->Pos.y + x->Size.y <= in.Max.y + 0.5f &&
                         x->ContentSize.x + x->WindowPadding.x <= x->Size.x + 0.5f && (bar || x->ContentSize.y + x->WindowPadding.y <= x->Size.y + 0.5f);
      std::printf("# %s at %g %g size %g %g content %g %g in %g %g .. %g %g\n", x->Name, x->Pos.x, x->Pos.y, x->Size.x, x->Size.y, x->ContentSize.x, x->ContentSize.y, in.Min.x, in.Min.y,
                    in.Max.x, in.Max.y);
      expect(whole, (std::string("K-615: Stage's ") + (card ? "first card" : "bar") + " is whole in a plugin window " + std::to_string(vw) + " wide").c_str());
    }
    expect(seen == 2, "K-615: Stage draws its bar and its first card");
    {  // the two buttons stand side by side (K-673), 8 px apart, and take the card's width: the same margin on both sides
      ImGui::SetCurrentContext(ws.ctx);
      std::vector<ImRect> b;
      for (const gsf::live::Rec& r : gsf::live::frame())
        if (r.type && std::string(r.type) == "button.push" && r.min.y > c0.y + 50 && r.max.y < c1.y && r.min.x > c0.x && r.max.x < c1.x) {
          std::printf("# %s: %g before, %g after, %g wide\n", r.path.c_str(), r.min.x - c0.x, c1.x - r.max.x, r.max.x - r.min.x);
          b.emplace_back(r.min, r.max);
        }
      const std::string at = " (a window " + std::to_string(vw) + " wide)";
      expect(b.size() == 2, ("K-615: the Whole stage card shows its two buttons" + at).c_str());
      if (b.size() == 2) {
        if (b[0].Min.x > b[1].Min.x) std::swap(b[0], b[1]);
        expect(std::fabs((b[0].Min.x - c0.x) - (c1.x - b[1].Max.x)) <= 1, ("K-615: the Whole stage card's row of buttons has the same margin left and right" + at).c_str());
        expect(std::fabs(b[1].Min.x - b[0].Max.x - 8) <= 0.5f, ("K-673: 8 px between the two" + at).c_str());
        expect(b[0].Min.y == b[1].Min.y && b[0].Max.y == b[1].Max.y, ("K-673: both on one height" + at).c_str());
      }
    }
    expect(vw > 1000 || !playlistEmptyShown(), "K-615: the Playlist leaves its empty note out where its words do not fit");
  }

  // Light: the Inspector's peak value reads on its field, the flat EQ line stops before its word; the Order list's
  // text starts under its title.
  {
    plugin::Instance li(plugin::Variant::Instrument);
    App& s = li.app();
    s.settings.set("theme.mode", "light");
    Window_ ws(li, 1280, 800);
    if (ws.ctx) {
      // The glyphs drawn in a window and its children (the anti-aliased lines use the font's texture too).
      struct Glyph {
        ImRect r;
        ImU32 col;
      };
      const auto glyphs = [&](const char* part, std::vector<ImRect>* lines) {
        ImGui::SetCurrentContext(ws.ctx);
        std::vector<Glyph> out;
        const ImFontAtlas* at = ws.ctx->IO.Fonts;
        const auto lineUv = [&](ImVec2 uv) {
          for (const ImVec4& l : at->TexUvLines)
            if ((uv.x == l.x && uv.y == l.y) || (uv.x == l.z && uv.y == l.w)) return true;
          return false;
        };
        for (const ImGuiWindow* x : ws.ctx->Windows) {
          if (!x->WasActive || std::string(x->RootWindow->Name).find(part) != 0) continue;
          const auto& V = x->DrawList->VtxBuffer;
          for (const ImDrawCmd& c : x->DrawList->CmdBuffer)
            for (unsigned i = c.IdxOffset; i + 5 < c.IdxOffset + c.ElemCount;) {
              const ImDrawIdx* id = &x->DrawList->IdxBuffer[static_cast<int>(i)];
              const auto vtx = [&](int k) -> const ImDrawVert& { return V[static_cast<int>(c.VtxOffset + id[k])]; };
              // (a line: any six corners that all use the lines' own part of the texture)
              bool line = true;
              ImRect lr(vtx(0).pos, vtx(0).pos);
              for (int k = 0; k < 6; ++k) line = line && lineUv(vtx(k).uv), lr.Add(vtx(k).pos);
              if (line) {
                if (lines) lines->push_back(lr);
                i += 6;
                continue;
              }
              if (!(id[1] == id[0] + 1 && id[2] == id[0] + 2 && id[3] == id[0] && id[4] == id[0] + 2 && id[5] == id[0] + 3)) {
                i += 3;
                continue;
              }
              ImRect r(vtx(0).pos, vtx(0).pos);
              for (int k : {1, 2, 5}) r.Add(vtx(k).pos);
              if (vtx(0).uv.x != vtx(2).uv.x) {
                out.push_back({r, vtx(0).col});
              }
              i += 6;
            }
        }
        return out;
      };
      *layoutui::windowOpenFlag(s, "Inspector") = true;
      ws.frames(8);
      std::vector<ImRect> lines;
      const std::vector<Glyph> g = glyphs("Inspector", &lines);
      int pale = 0, struck = 0;
      for (const Glyph& q : g) {
        pale += (q.col | IM_COL32_A_MASK) == theme::rgb(theme::role::kPlay);
        for (const ImRect& l : lines) struck += l.GetWidth() > 6 && l.GetHeight() < 4 && l.Min.x < q.r.Max.x && l.Max.x > q.r.Min.x && l.Min.y > q.r.Min.y && l.Max.y < q.r.Max.y;
      }
      std::printf("# Inspector: %zu glyphs, %zu lines, %d pale, %d struck\n", g.size(), lines.size(), pale, struck);
      expect(g.size() > 20 && pale == 0, "K-615: Light: the Inspector's peak value is drawn in a colour that reads");
      expect(struck == 0, "K-615: no line runs through a word in the Inspector");
      *layoutui::windowOpenFlag(s, "Inspector") = false;
      *layoutui::windowOpenFlag(s, "Order list") = true;
      ws.frames(8);
      float title = 1e6f, text = 1e6f;
      for (const ImGuiWindow* x : ws.ctx->Windows)
        if (x->WasActive && std::string(x->Name).find("Order list") == 0 && x == x->RootWindow)
          for (const Glyph& q : glyphs("Order list", nullptr)) {
            float& to = q.r.Max.y < x->Pos.y + x->TitleBarHeight ? title : text;
            to = std::min(to, q.r.Min.x);
          }
      std::printf("# Order list: title %g text %g\n", title, text);
      expect(title < 1e5f && std::fabs(title - text) <= 0.5f, "K-615: the Order list's text starts under its title");
      *layoutui::windowOpenFlag(s, "Order list") = false;
    }
  }

  // The smallest plugin window: every panel opens whole inside it.
  {
    plugin::Instance small(plugin::Variant::Instrument);
    App& s = small.app();
    Window_ ws(small, plugin::kMinViewW, 480);
    if (ws.ctx)
      for (const char* part : {"Inspector", "Library", "Lists", "Device chain", "Clip panel", "Track scopes", "Files", "Notes", "Pattern editor", "Order list"}) {
        bool* f = layoutui::windowOpenFlag(s, part);
        *f = true;
        ws.frames(3);
        for (ImGuiWindow* x : ws.ctx->Windows)  // (as kept from a larger plugin window)
          if (x->WasActive && std::string(x->Name).find(part) == 0 && !x->DockIsActive && !(x->Flags & ImGuiWindowFlags_ChildWindow)) x->Size = x->SizeFull = ImVec2(960, 900);
        ws.frames(8);
        bool whole = false;
        for (const ImGuiWindow* x : ws.ctx->Windows)
          if (x->WasActive && std::string(x->Name).find(part) == 0 && !(x->Flags & ImGuiWindowFlags_ChildWindow))
            whole = x->Pos.x >= 0 && x->Pos.y >= 0 && x->Pos.x + x->Size.x <= ws.ctx->IO.DisplaySize.x && x->Pos.y + x->Size.y <= ws.ctx->IO.DisplaySize.y - theme::kStatusBarH;
        if (!whole)
          for (const ImGuiWindow* x : ws.ctx->Windows)
            if (x->WasActive && std::string(x->Name).find(part) == 0) std::printf("# %s at %g %g size %g %g of %g %g\n", x->Name, x->Pos.x, x->Pos.y, x->Size.x, x->Size.y, ws.ctx->IO.DisplaySize.x, ws.ctx->IO.DisplaySize.y);
        expect(whole, (std::string("K-615: ") + part + " opens whole inside the smallest plugin window").c_str());
        if (std::string(part) == "Pattern editor") {
          const trackerview::BarText t = trackerview::patternBarText();
          expect(t.infoEnd > 0 && t.infoEnd + 8 <= t.zoomStart, "K-615: the Pattern editor's bar: its text ends before the zoom in the smallest plugin window");
        }
        *f = false;
        ws.frames(2);
      }
  }

  // Two plugin windows in one program: what one opens does not open in the other.
  plugin::Instance inst2(plugin::Variant::Instrument);
  App& b = inst2.app();
  Window_ w2(inst2, 1600, 1100);
  if (!w2.ctx) return;
  a.showMixer = b.showMixer = false;
  w.frames(3), w2.frames(3);
  const auto shows = [](const Window_& x, const char* id) {
    for (const ImGuiWindow* y : x.ctx->Windows)
      if (y->WasActive && std::string(y->Name).find(id) != std::string::npos) return true;
    return false;
  };
  a.showStage = true;
  for (int k = 0; k < 6; ++k) w.frames(1), w2.frames(1);
  expect(a.showStage && a.showMixer && !b.showMixer, "K-615: Stage opened in one plugin window stays in it");
  a.showMixer = false;
  for (int k = 0; k < 6; ++k) w.frames(1), w2.frames(1);
  expect(!a.showMixer, "K-615: the mixer on its Stage view can be closed beside another plugin window");
  a.showStage = a.showMixer = false;
  ImGui::SetCurrentContext(w.ctx);
  clipeditor::openChannel(a, smp, 0);
  for (int k = 0; k < 6; ++k) w.frames(1), w2.frames(1);
  expect(shows(w, "Audio clip") && !shows(w2, "Audio clip"), "K-615: the audio clip window opens in its own plugin window only");
  clipeditor::closeWindow();
  const size_t n2 = std::count_if(w2.ctx->Windows.begin(), w2.ctx->Windows.end(), [](const ImGuiWindow* x) { return x->WasActive; });
  inst.makeCurrent();
  ImGui::SetCurrentContext(w.ctx);
  cmdpalette::open(a);
  for (int k = 0; k < 6; ++k) w.frames(1), w2.frames(1);
  const size_t after = std::count_if(w2.ctx->Windows.begin(), w2.ctx->Windows.end(), [](const ImGuiWindow* x) { return x->WasActive; });
  expect(cmdpalette::isOpen() && after == n2, "K-615: the command palette opens in its own plugin window only");
  ImGui::SetCurrentContext(w.ctx);
  cmdpalette::close();
  // A window whose contents the Device chain shows stays closed for that frame, in that plugin window only.
  w.frames(3);
  hostbody::claim(hostbody::Body::EffectEditor, "Device chain");
  w2.frames(1);
  const bool elsewhere = hostbody::claimed(hostbody::Body::EffectEditor);
  w.frames(1);
  const bool own = hostbody::claimed(hostbody::Body::EffectEditor);
  w.frames(1);
  expect(!elsewhere && own && !hostbody::claimed(hostbody::Body::EffectEditor),
         "K-615: what the Device chain shows keeps its own window closed in its plugin window only, and only while it does");
  // The chosen modulator is each window's own: songs number theirs differently.
  const ObjectId l1 = lfo::addNew(a.doc), l2 = lfo::addNew(a.doc);
  for (int k = 0; k < 3; ++k) b.doc.addChannel("Lead", "gl.synth");
  lfo::addNew(b.doc);
  a.showLfoBoard = b.showLfoBoard = true;
  w.frames(3), w2.frames(3), w.frames(1);
  lfoui::select(l2);
  for (int k = 0; k < 6; ++k) w.frames(1), w2.frames(1);
  w.frames(1);
  expect(l1 != l2 && lfoui::selected() == l2, "K-615: the modulator chosen in one plugin window stays chosen beside another window");
}

// K-476 M9(5), K-615: "Pick on screen" in one plugin window, by the keys, leaves another window's pick alone.
void pickWindows() {
  plugin::Instance i1(plugin::Variant::Instrument), i2(plugin::Variant::Instrument);
  App &a = i1.app(), &b = i2.app();
  a.doc.addChannel("First", "gl.synth");
  b.doc.addChannel("Second", "gl.synth");
  const ObjectId l1 = lfo::addNew(a.doc);
  lfo::addNew(b.doc);
  const ObjectId l2 = lfo::addNew(b.doc);  // (its picks are for its second modulator)
  a.showRack = true, a.showMixer = false;
  b.showRack = false, b.showMixer = true;  // (each window shows other controls)
  Window_ w1(i1, 1600, 1100), w2(i2, 1600, 1100);
  expect(w1.ctx && w2.ctx, "K-476: two plugin windows for the pick draw");
  if (!w1.ctx || !w2.ctx) return;
  const auto both = [&](int n) {
    for (int k = 0; k < n; ++k) w1.frames(1), w2.frames(1);
  };
  const auto key = [&](Window_& w, ImGuiKey k) {
    w.io().AddFocusEvent(true);
    w.io().AddKeyEvent(k, true);
    both(2);
    w.io().AddKeyEvent(k, false);
    both(2);
  };
  const auto waits = [](Window_& w) {
    w.frames(1);
    return lfoui::picking();
  };
  const auto pick = [&](Window_& w, App& app, const char* n) {
    ImGui::SetCurrentContext(w.ctx);
    lfoui::useWindow(app);
    lfoui::devCommand(app, {"pick", n}, 0);
  };
  const auto count = [](const App& app, ObjectId id) { return lfo::linksOf(app.doc.song(), id).size(); };
  both(4);

  pick(w1, a, "1");
  both(3);
  expect(waits(w1) && !waits(w2), "K-476: a pick begun in one plugin window waits in that window only");
  key(w1, ImGuiKey_Tab);
  key(w1, ImGuiKey_Enter);
  expect(count(a, l1) == 1 && !waits(w1), "K-476: Tab and Enter link a control of the window that picks, with another window open");
  if (count(a, l1) == 1) {
    const ObjectId owner = lfo::linksOf(a.doc.song(), l1)[0]->owner;
    // (the first one Tab reaches is the top bar's master volume)
    expect(owner == a.doc.song().masterId() || a.doc.song().channel(owner) != nullptr, "K-476: the control linked is one its own window shows");
  }

  // Both pick: one links, the other still waits, with nothing linked, and then links its own.
  const size_t had = count(a, l1);
  pick(w1, a, "1");
  pick(w2, b, "2");
  both(3);
  expect(waits(w1) && waits(w2), "K-476: two plugin windows can wait for a pick at once");
  key(w1, ImGuiKey_Tab);
  key(w1, ImGuiKey_Escape);
  expect(!waits(w1) && waits(w2), "K-476: Esc ends the pick of its own window only");
  expect(count(a, l1) == had && count(b, l2) == 0, "K-476: a pick given up links nothing in either window");
  key(w2, ImGuiKey_Tab);
  key(w2, ImGuiKey_Enter);
  expect(count(b, l2) == 1 && count(a, l1) == had && !waits(w2), "K-476: the other window's pick then links its own control");
}

// K-621: what the application does around its windows once a frame, in the plugin window too, each
// window with its own song and selection.
void frameWork() {
  plugin::Instance i1(plugin::Variant::Instrument), i2(plugin::Variant::Instrument);
  App &a = i1.app(), &b = i2.app();
  a.showRack = a.showMixer = b.showRack = b.showMixer = true;
  for (App* x : {&a, &b}) {
    x->doc.addChannel("One", "gl.synth");
    x->doc.addChannel("Two", "gl.synth");
  }
  Window_ w1(i1, 1600, 1100), w2(i2, 1600, 1100);
  expect(w1.ctx && w2.ctx, "K-621: two plugin windows for the frame's work draw");
  if (!w1.ctx || !w2.ctx) return;
  const auto both = [&](int n) {
    for (int k = 0; k < n; ++k) w1.frames(1), w2.frames(1);
  };
  both(3);
  const ObjectId ca = a.doc.song().channels.back().id, cb = b.doc.song().channels.back().id;
  const auto turn = [](App& x, ObjectId ch, uint32_t k, double v) { x.doc.setParam(ParamId{ch, kChannelPluginBase + k}, v); };

  // A macro that learns takes the next control moved in its own window.
  expect(ca == cb, "K-621: the two songs' channels have the same number (what could be mixed up)");
  macroui::devLearn(a, ca, 0);
  both(2);
  turn(b, cb, 2, 0.31);
  both(2);
  expect(!macro::linkedMacro(b.doc.song(), ParamId{cb, kChannelPluginBase + 2}, nullptr, nullptr),
         "K-621: a macro learning in one plugin window takes no control of another");
  turn(a, ca, 1, 0.42);
  both(2);
  expect(macro::linkedMacro(a.doc.song(), ParamId{ca, kChannelPluginBase + 1}, nullptr, nullptr),
         "K-621: a macro learning in the plugin window takes the next moved control");
  macroui::devLearn(a, ca, -1);

  // The mixer follows the selected channel.
  const ObjectId ta = a.doc.addMixerTrack(), tb = b.doc.addMixerTrack();
  a.doc.routeChannel(ca, ta);
  b.doc.routeChannel(cb, tb);
  a.selectChannel(a.doc.song().channels.front().id);
  b.selectChannel(b.doc.song().channels.front().id);
  both(2);
  a.selectChannel(ca);
  both(2);
  expect(a.selMixer == ta, "K-621: selecting a channel in the plugin window selects its mixer track");
  expect(b.selMixer != tb, "K-621: and leaves the other window's selection alone");
  a.settings.set("rack.selectionFollows", false);
  a.selectChannel(a.doc.song().channels.front().id);
  both(2);
  expect(a.selMixer == ta, "K-621: with \"Selection follows the mixer\" off it stays");
  a.settings.set("rack.selectionFollows", true);

  // "Main" in the editors is the playlist's snap of the window that draws.
  a.playlist.snap = Snap::Bar;
  b.playlist.snap = Snap::Beat;
  w1.frames(1);
  expect(mainSnap() == Snap::Bar, "K-621: \"Main\" follows the playlist's snap in the plugin window");
  w2.frames(1);
  expect(mainSnap() == Snap::Beat, "K-621: and the other window's in the other");

  // New channels take the colour chosen in Settings.
  a.settings.set("colors.newChannels", std::string("one"));
  a.settings.set("colors.newChannelColor", static_cast<double>(0x123456));
  w1.frames(2);
  const ObjectId nc = a.doc.addChannel("Coloured", "gl.synth");
  expect(a.doc.song().channel(nc) && a.doc.song().channel(nc)->color == 0x123456, "K-621: a new channel in the plugin window takes the colour chosen in Settings");
}

// K-621: a press of any button on a window under another brings it to the front.
void raiseWindow() {
  plugin::Instance inst(plugin::Variant::Instrument);
  App& a = inst.app();
  a.showRack = a.showMixer = true;
  Window_ w(inst, 1600, 1100);
  if (!w.ctx) return;
  w.wideMixer(a);
  ImGui::SetCurrentContext(w.ctx);
  ImGuiWindow *m = ImGui::FindWindowByName("Mixer###Mixer"), *r = ImGui::FindWindowByName("Channel rack");
  expect(m && r, "K-621: the mixer and the channel rack are there to be raised");
  if (!m || !r) return;
  if (r->DockIsActive) ImGui::DockContextProcessUndockWindow(w.ctx, r);
  ImGui::SetWindowPos(r, ImVec2(20, 200));
  w.frames(4);
  ImGui::SetCurrentContext(w.ctx);
  a.focusWindow = "Channel rack";
  w.frames(3);
  const auto above = [&](const ImGuiWindow* x, const ImGuiWindow* y) {
    const auto at = [&](const ImGuiWindow* q) {
      for (int k = 0; k < w.ctx->Windows.Size; ++k)
        if (w.ctx->Windows[k] == q->RootWindowDockTree) return k;
      return -1;
    };
    return at(x) > at(y);
  };
  expect(above(r, m), "K-621: the channel rack lies over the mixer first");
  const ImVec2 p(m->Pos.x + m->Size.x - 60, m->Pos.y + m->Size.y - 60);
  w.click(p, ImGuiMouseButton_Middle);
  expect(above(m, r), "K-621: a middle press on the mixer brings it over the channel rack in the plugin window");
}

// K-621: a drag on a canvas is one undo step of its own song: two plugin windows can show the same canvas (the same
// item id), and the idle one neither ends the other's drag nor keeps it open; a canvas that goes mid-drag closes its own.
void canvasGestures() {
  struct Side {
    ImGuiContext* c = nullptr;
    Document doc;
    void frame(bool drawn, bool down) {
      ImGui::SetCurrentContext(c);
      ImGuiIO& io = ImGui::GetIO();
      io.DisplaySize = ImVec2(400, 300);
      io.DeltaTime = 1.0f / 60.0f;
      io.AddMousePosEvent(100, 100);
      io.AddMouseButtonEvent(0, down);
      ImGui::NewFrame();
      ImGui::SetNextWindowPos(ImVec2(0, 0));
      ImGui::SetNextWindowSize(ImVec2(300, 200));
      ImGui::Begin("canvas", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
      if (drawn) {
        gsf::Canvas cv("area", gsf::Rect::at(20, 20, 200, 150), "test: a drag canvas");
        cv.gesture(doc, "Drag");
      }
      ImGui::End();
      gsf::canvasFrameEnd(doc);
      ImGui::Render();
    }
  };
  ImGuiContext* before = ImGui::GetCurrentContext();
  Side a, b;
  for (Side* s : {&a, &b}) {
    s->c = ImGui::CreateContext();
    ImGui::SetCurrentContext(s->c);
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  }
  for (int k = 0; k < 5; ++k) b.frame(true, false);  // the two windows' frame counts differ, as in a host
  for (int k = 0; k < 3; ++k) a.frame(true, false), b.frame(true, false);
  const size_t a0 = a.doc.groupDepth(), b0 = b.doc.groupDepth();
  a.frame(true, true);
  expect(a.doc.groupDepth() == a0 + 1, "K-621: a press on a canvas opens one undo step");
  b.frame(true, false);
  a.frame(true, true);
  b.frame(true, false);
  expect(a.doc.groupDepth() == a0 + 1 && b.doc.groupDepth() == b0, "K-621: the same canvas in another plugin window leaves the drag open");
  a.frame(true, false);
  b.frame(true, false);
  expect(a.doc.groupDepth() == a0 && b.doc.groupDepth() == b0, "K-621: the release closes it");
  a.frame(true, false);
  a.frame(true, true);
  b.frame(true, false);
  b.frame(true, true);
  expect(a.doc.groupDepth() == a0 + 1 && b.doc.groupDepth() == b0 + 1, "K-621: each window has a drag of its own open");
  a.frame(false, true);
  expect(a.doc.groupDepth() == a0 && b.doc.groupDepth() == b0 + 1, "K-621: a canvas that goes mid-drag closes its own step only");
  b.frame(true, false);
  expect(b.doc.groupDepth() == b0, "K-621: the other one closes at its release");
  for (Side* s : {&a, &b}) {
    for (ImTextureData* t : s->c->PlatformIO.Textures) t->SetStatus(ImTextureStatus_Destroyed);
    ImGui::DestroyContext(s->c);
  }
  ImGui::SetCurrentContext(before);
}

// K-621: Settings > Interface "Elastic edges" off: a window dragged past the edge stops there in the plugin window too.
void elasticEdges() {
  plugin::Instance inst(plugin::Variant::Instrument);
  App& a = inst.app();
  a.showRack = true;
  Window_ w(inst, 1600, 1100);
  if (!w.ctx) return;
  ImGui::SetCurrentContext(w.ctx);
  ImGuiWindow* r = ImGui::FindWindowByName("Channel rack");
  expect(r != nullptr, "K-621: the channel rack is there to be dragged");
  if (!r) return;
  if (r->DockIsActive) ImGui::DockContextProcessUndockWindow(w.ctx, r);
  // Where the rack stands while its title is held `by` pixels further left and right of where it was taken.
  const auto spread = [&](bool elastic) {
    a.settings.set("ui.elasticEdges", elastic);
    ImGui::SetCurrentContext(w.ctx);
    ImGui::SetWindowPos(r, ImVec2(400, 300));
    a.focusWindow = "Channel rack";
    w.frames(6);
    const ImVec2 at(r->Pos.x + r->Size.x * 0.5f, r->Pos.y + 6);
    w.move(at);
    w.io().AddMouseButtonEvent(0, true);
    w.frames(2);
    w.move(ImVec2(at.x + 3000, at.y));
    w.frames(4);
    const float near = r->Pos.x;
    w.move(ImVec2(at.x + 6000, at.y));
    w.frames(4);
    const float far = r->Pos.x;
    w.io().AddMouseButtonEvent(0, false);
    w.frames(90);
    std::printf("# elastic %d: the rack at %g, then at %g (held at %g %g, size %g %g, hovered %s)\n", elastic, near, far, at.x, at.y, r->Size.x, r->Size.y,
                w.ctx->HoveredWindow ? w.ctx->HoveredWindow->Name : "-");
    return near > 500 ? far - near : -1.0f;
  };
  expect(spread(true) > 0.5f, "K-621: with elastic edges a window pulled further past the edge gives");
  expect(spread(false) == 0.0f, "K-621: without them it stops at the edge in the plugin window");
}

// K-621: with a second plugin window open, a floating window still springs back from the edge and stays where it was put.
void floatingWindows() {
  plugin::Instance i1(plugin::Variant::Instrument), i2(plugin::Variant::Instrument);
  for (App* x : {&i1.app(), &i2.app()}) x->showRack = x->showMixer = true, x->settings.set("ui.elasticEdges", true);
  Window_ w1(i1, 1600, 1100), w2(i2, 1600, 1100);
  if (!w1.ctx || !w2.ctx) return;
  const auto both = [&](int n) {
    for (int k = 0; k < n; ++k) w1.frames(1), w2.frames(1);
  };
  ImGuiWindow* r[2] = {};
  ImGuiWindow* m[2] = {};
  Window_* w[2] = {&w1, &w2};
  for (int k = 0; k < 2; ++k) {
    ImGui::SetCurrentContext(w[k]->ctx);
    r[k] = ImGui::FindWindowByName("Channel rack"), m[k] = ImGui::FindWindowByName("Mixer###Mixer");
    if (!r[k] || !m[k]) break;
    for (ImGuiWindow* x : {r[k], m[k]})
      if (x->DockIsActive) ImGui::DockContextProcessUndockWindow(w[k]->ctx, x);
  }
  expect(r[0] && m[0] && r[1] && m[1], "K-621: both plugin windows have a channel rack and a mixer to float");
  if (!r[0] || !m[0] || !r[1] || !m[1]) return;
  both(8);
  for (int k = 0; k < 2; ++k) {  // the user puts one exactly over the other
    ImGui::SetCurrentContext(w[k]->ctx);
    ImGui::SetWindowPos(r[k], ImVec2(200, 200));
    ImGui::SetWindowPos(m[k], ImVec2(200, 200));
  }
  both(20);
  for (int k = 0; k < 2; ++k) std::printf("# window %d: rack at %g %g, mixer at %g %g\n", k + 1, r[k]->Pos.x, r[k]->Pos.y, m[k]->Pos.x, m[k]->Pos.y);
  expect(r[0]->Pos.x == 200 && m[0]->Pos.x == 200 && r[1]->Pos.x == 200 && m[1]->Pos.x == 200 && r[0]->Pos.y == 200 && m[0]->Pos.y == 200 &&
             r[1]->Pos.y == 200 && m[1]->Pos.y == 200,
         "K-621: beside another plugin window floating windows stay where they were put");

  ImGui::SetCurrentContext(w1.ctx);
  i1.app().focusWindow = "Channel rack";
  both(6);
  const ImVec2 at(r[0]->Pos.x + r[0]->Size.x * 0.5f, r[0]->Pos.y + 6);
  w1.io().AddMousePosEvent(at.x, at.y);
  both(2);
  w1.io().AddMouseButtonEvent(0, true);
  both(2);
  w1.io().AddMousePosEvent(at.x + 3000, at.y);
  both(4);
  ImVec2 a0, a1;
  ImGui::SetCurrentContext(w1.ctx);
  ui::WorkArea(a0, a1);
  const float edge = a1.x - r[0]->Size.x, held = r[0]->Pos.x;
  w1.io().AddMouseButtonEvent(0, false);
  both(1);  // (the spring takes about a quarter of a second: after one frame it is still on its way)
  const float first = r[0]->Pos.x, dt = w1.ctx->IO.DeltaTime;
  for (int k = 0; k < 400 && r[0]->Pos.x != edge; ++k) both(1);
  std::printf("# held at %g, just let go %g, at rest %g, the edge %g\n", held, first, r[0]->Pos.x, edge);
  expect(held > edge + 8 && (first > edge || dt > 0.2f) && first < held && r[0]->Pos.x == edge, "K-621: beside another plugin window a window let go past the edge springs back");
}

// K-621: help in the plugin window: F1's card, the Help window and What's this?, each in the window it was asked in.
void press(Window_& w, ImGuiKey k) {
  w.io().AddKeyEvent(k, true);
  w.frames(2);
  w.io().AddKeyEvent(k, false);
  w.frames(4);
}
bool shown(const Window_& w, const char* name) {
  for (const ImGuiWindow* x : w.ctx->Windows)
    if (x->WasActive && !x->Hidden && std::string(x->Name).find(name) != std::string::npos) return true;
  return false;
}
void helpWindows() {
  plugin::Instance inst(plugin::Variant::Instrument);
  plugin::Instance inst2(plugin::Variant::Instrument);
  Window_ w(inst, 1600, 1100);
  auto w2 = std::make_unique<Window_>(inst2, 1600, 1100);
  if (!w.ctx || !w2->ctx) return;
  expect(gsf::live::topics().size() > 100, "K-621: the plugin reads the help texts it carries");
  ImVec2 p;
  w.frames(2);
  std::string play;
  ImGui::SetCurrentContext(w.ctx);
  for (const auto& e : gsf::live::frame())
    if (e.path.size() > 5 && e.path.compare(e.path.size() - 5, 5, "/play") == 0 && e.min.y < 40) play = e.path;
  const bool has = !play.empty() && w.at(play, p);
  expect(has, "K-621: the plugin's play button is named");
  if (!has) return;
  gsf::live::setAlwaysOn(false);  // as for a user: elements are named only when asked for, one window after the other
  const auto both = [&](int n) {
    for (int k = 0; k < n; ++k) w.frames(1), w2->frames(1);
  };
  w.move(p);
  const auto tooltip = [&] {
    for (const ImGuiWindow* x : w.ctx->Windows)
      if (x->WasActive && !x->Hidden && (x->Flags & ImGuiWindowFlags_Tooltip)) return true;
    return false;
  };
  // (with its tooltip up, as for a user who has pointed at it for a moment: the tooltip's window took the button's name)
  for (int k = 0; k < 2000 && !tooltip(); ++k) both(1);
  expect(tooltip(), "K-621: the play button shows its tooltip");
  w.io().AddKeyEvent(ImGuiKey_F1, true);
  both(3);
  w.io().AddKeyEvent(ImGuiKey_F1, false);
  both(8);
  ImGui::SetCurrentContext(w.ctx);
  std::printf("# card: %s\n", helpcard::describe().c_str());
  expect(shown(w, "##helpcard") && helpcard::describe().find("open " + play) != std::string::npos,
         "K-621: F1 over the play button shows its help card");
  const auto onCard = [&] {  // a tooltip lies on the card
    const ImGuiWindow* card = nullptr;
    for (const ImGuiWindow* x : w.ctx->Windows)
      if (std::string(x->Name) == "##helpcard") card = x;
    for (const ImGuiWindow* x : w.ctx->Windows)
      if (card && x->WasActive && !x->Hidden && (x->Flags & ImGuiWindowFlags_Tooltip) && x->Rect().Overlaps(card->Rect())) return true;
    return false;
  };
  bool covered = onCard();
  for (int k = 0; k < 40 && !covered; ++k) both(1), covered = onCard();
  expect(!covered, "K-621: the button's own tooltip does not cover the help card");
  expect(!shown(*w2, "##helpcard"), "K-621: the help card opens in its own plugin window only");
  w.io().AddKeyEvent(ImGuiKey_Escape, true);
  both(2);
  w.io().AddKeyEvent(ImGuiKey_Escape, false);
  both(3);
  expect(!shown(w, "##helpcard"), "K-621: Esc closes the help card");
  ImGui::SetCurrentContext(w2->ctx);
  helpwindow::open("transport");
  both(6);
  expect(shown(*w2, "Help") && !shown(w, "Help"), "K-621: the Help window opens in its own plugin window only");
  // What's this? shows an element's card instead of pressing it.
  ImGui::SetCurrentContext(w.ctx);
  helpcard::setWhatsThis(true);
  both(4);
  const bool playing = inst.app().engine.playing();
  w.click(p);
  w.frames(6);
  ImGui::SetCurrentContext(w.ctx);
  expect(shown(w, "##helpcard") && inst.app().engine.playing() == playing, "K-621: What's this? explains the play button and does not press it");
  press(w, ImGuiKey_Escape), press(w, ImGuiKey_Escape);
  ImGui::SetCurrentContext(w.ctx);
  expect(!helpcard::whatsThis() && !shown(w, "##helpcard"), "K-621: Esc closes the card, then leaves What's this?");
  w2.reset();
  ImGui::SetCurrentContext(w.ctx);
  w.frames(3);
  helpwindow::open();
  w.frames(5);
  expect(shown(w, "Help"), "K-621: after the other plugin window is gone the Help window opens here");
  helpwindow::close();
  gsf::live::setAlwaysOn(true);
  w.frames(3);
}

void helpSingle() {
  plugin::Instance inst(plugin::Variant::Instrument, "gl.synth");
  gsf::live::setAlwaysOn(true);  // (the test finds its controls by name)
  Window_ w(inst, 900, 700);
  if (!w.ctx) return;
  w.frames(4);
  ImGui::SetCurrentContext(w.ctx);
  std::string knob;
  for (const auto& e : gsf::live::frame())
    if (e.path.size() > 10 && e.path.compare(e.path.size() - 10, 10, "/osc1Level") == 0) knob = e.path;
  ImVec2 p;
  const bool has = !knob.empty() && w.at(knob, p);
  expect(has, "K-621: a knob of Tercet is named (single-plugin window)");
  if (!has) return;
  w.move(p);
  press(w, ImGuiKey_F1);
  w.frames(4);
  std::printf("# %s: %s\n", knob.c_str(), helpcard::describe().c_str());
  expect(shown(w, "##helpcard"), "K-621: F1 over a knob shows its help card (single-plugin window)");
  press(w, ImGuiKey_Escape);
  w.click(p, 1);
  w.frames(3);
  std::string row;
  const auto isHelpRow = [](const std::string& s) { return s == "help" || (s.size() > 5 && s.compare(s.size() - 5, 5, "/help") == 0); };
  for (const auto& e : gsf::live::frame())
    if (isHelpRow(e.path)) row = e.path;
  const bool hasRow = !row.empty() && w.at(row, p);
  expect(hasRow, "K-621: the knob's menu has its Help row (single-plugin window)");
  if (!hasRow) return;
  w.click(p);
  w.frames(4);
  expect(shown(w, "##helpcard"), "K-621: the Help row shows the card (single-plugin window)");
  press(w, ImGuiKey_Escape);
  // A plugin in a file of its own carries no help texts: no Help row, F1 shows nothing, no empty hint or tooltip.
  gsf::live::setHelpFile("");
  w.at(knob, p);
  w.move(p);
  w.frames(3);
  const std::string hint = inst.app().hint;
  press(w, ImGuiKey_F1);
  w.frames(4);
  ImGui::SetCurrentContext(w.ctx);
  expect(!shown(w, "##helpcard") && !helpcard::isOpen() && helpcard::describe() == "closed", "K-621: without help texts F1 shows nothing");
  bool blank = false;
  for (int k = 0; k < 90; ++k) {
    w.frames(1);
    for (const ImGuiWindow* x : w.ctx->Windows)
      if (x->WasActive && !x->Hidden && (x->Flags & ImGuiWindowFlags_Tooltip) && x->ContentSize.x < 2) blank = true;
  }
  std::printf("# hint without help texts: \"%s\"\n", hint.c_str());
  expect(!hint.empty() && !blank, "K-621: without help texts a knob keeps its own hint, never an empty one");
  w.click(p, 1);
  w.frames(3);
  const bool menu = shown(w, "##Popup");
  bool helpRow = false;
  for (const auto& e : gsf::live::frame()) helpRow = helpRow || isHelpRow(e.path);
  expect(menu && !helpRow, "K-621: without help texts the knob's menu has no Help row");
}

void singleWindow() {
  plugin::Instance inst(plugin::Variant::Instrument, "gl.slicer");
  App& a = inst.app();
  Window_ w(inst, 1280, 900);
  expect(w.ctx != nullptr, "K-621: Kerf's own window draws");
  if (!w.ctx) return;
  const ObjectId ch = inst.pluginOwner();
  const std::string name = a.doc.song().channel(ch)->name;
  a.doc.renameChannel(ch, "k621");
  w.frames(3);
  ImVec2 p;
  std::string undo;
  for (const auto& e : gsf::live::frame()) {
    const std::string& s = e.path;
    if (s.size() > 11 && s.compare(s.size() - 11, 11, "/tools/undo") == 0) undo = s;
  }
  const bool has = w.at(undo, p);
  expect(has, "K-621: Kerf's toolbar has Undo");
  if (has) {
    w.click(p);
    w.frames(3);
    expect(a.doc.song().channel(ch) && a.doc.song().channel(ch)->name == name, "K-621: Undo in Kerf's toolbar undoes (single-plugin window)");
    expect(a.later_.empty(), "K-621: no edit is left waiting (single-plugin window)");
  }
  ui::wheelClaim();  // (as a control turned by the wheel does)
  w.frames(1);
  expect(!ui::wheelTaken(), "K-620: the next frame's wheel is free again (single-plugin window)");
}

// K-475: Trim's window ends soon after its Save button, so the pop-up has no room to the right of it.
void savePopupInNarrowWindow() {
  plugin::Instance inst(plugin::Variant::Effect, "gl.minitrim");
  int vw = 0, vh = 0;
  inst.preferredViewSize(vw, vh);
  Window_ w(inst, vw, vh);
  expect(w.ctx != nullptr, "K-475: Trim's own window draws");
  if (!w.ctx) return;
  w.frames(10);
  ImGui::SetCurrentContext(w.ctx);
  ImRect save;
  std::vector<std::pair<std::string, ImRect>> row;  // what stands in the header's row, Save too
  for (const auto& e : gsf::live::frame())
    if (e.path == "suite/save") save = ImRect(e.min, e.max);
  for (const auto& e : gsf::live::frame())
    if (e.min.y < save.Max.y && e.max.y > save.Min.y && e.max.y - e.min.y < 2 * save.GetHeight()) row.emplace_back(e.path, ImRect(e.min, e.max));
  expect(save.GetWidth() > 0 && row.size() > 3, "K-475: Trim's header has its Save button");
  if (save.GetWidth() <= 0) return;
  w.click(save.GetCenter());
  w.frames(4);
  ImGui::SetCurrentContext(w.ctx);
  const ImGuiWindow* pop = w.ctx->OpenPopupStack.empty() ? nullptr : w.ctx->OpenPopupStack.back().Window;
  expect(pop && pop->Active && !pop->Hidden, "K-475: the Save button opens its pop-up (Trim's own window)");
  if (!pop) return;
  const ImRect r = pop->Rect();
  const ImVec2 room = w.ctx->IO.DisplaySize, margin = w.ctx->Style.DisplaySafeAreaPadding;
  std::printf("# window %.0f x %.0f, save %.0f..%.0f, pop-up %.0f,%.0f..%.0f,%.0f\n", static_cast<double>(room.x), static_cast<double>(room.y),
              static_cast<double>(save.Min.x), static_cast<double>(save.Max.x), static_cast<double>(r.Min.x), static_cast<double>(r.Min.y),
              static_cast<double>(r.Max.x), static_cast<double>(r.Max.y));
  expect(save.Min.x + r.GetWidth() > room.x - margin.x, "K-475: (the pop-up would not fit to the right of the button)");
  expect(r.Min.x >= margin.x && r.Max.x <= room.x - margin.x && r.Max.y <= room.y - margin.y, "K-475: it is whole, with its margin");
  std::string covered;
  for (const auto& [path, at] : row)
    if (r.Overlaps(at)) covered += " " + path;
  expect(r.Min.y >= save.Max.y && covered.empty(), ("K-475: below its button, over nothing of the header's row" + covered).c_str());
}

// K-621: one plugin in a window of its own opens at 100 % and fills the window; a host that gives it less room gets it
// smaller, and that is not remembered as the size the user chose.
void singleSize() {
  const struct {
    const char* type;
    plugin::Variant variant;
  } kinds[] = {{"gl.synth", plugin::Variant::Instrument}, {"gl.slicer", plugin::Variant::Instrument}, {"gl.delay", plugin::Variant::Effect},
               {"gl.eq", plugin::Variant::Effect},        {"gl.minidouble", plugin::Variant::Effect}};
  for (const auto& k : kinds) {
    plugin::Instance inst(k.variant, k.type);
    const std::string name = inst.pluginInfo()->name;
    int w0 = 0, h0 = 0;
    inst.preferredViewSize(w0, h0);
    Window_ w(inst, w0, h0, Window_::Host::Grants);
    if (!w.ctx) return;
    w.frames(50);
    int cw = 0, ch = 0, vw = 0, vh = 0;
    inst.editorContent(cw, ch);
    w.view->size(vw, vh);
    const ImGuiWindow* s = nullptr;
    for (const ImGuiWindow* x : w.ctx->Windows)
      if (std::string(x->Name) == "##suite") s = x;
    expect(inst.editorZoom() == 1.0f && vw == cw && vh == ch, ("K-621: " + name + " in a window of its own opens at 100 %").c_str());
    if (s) std::printf("# %s: view %dx%d, editor's window %g,%g %gx%g border %g\n", name.c_str(), vw, vh, s->Pos.x, s->Pos.y, s->Size.x, s->Size.y, s->WindowBorderSize);
    expect(s && s->Pos.x == 0 && s->Pos.y == 0 && s->Size.x == static_cast<float>(vw) && s->Size.y == static_cast<float>(vh),
           ("K-621: " + name + " fills its window to every edge").c_str());
    expect(s && s->WindowBorderSize == 0 && s->WindowRounding == 0, ("K-621: " + name + " draws no frame of its own around it").c_str());
  }
  plugin::Instance inst(plugin::Variant::Instrument, "gl.synth");
  int w0 = 0, h0 = 0, cw = 0, ch = 0;
  inst.preferredViewSize(w0, h0);
  Window_ w(inst, w0, h0, Window_::Host::Refuses);
  if (!w.ctx) return;
  w.frames(20);
  expect(w.asks == 0, "K-621: the first size the host hears needs no other");
  inst.setEditorTab(1);  // its Envelope page has another size
  w.frames(50);
  inst.editorContent(cw, ch);
  const float fit = std::min(static_cast<float>(w0) / static_cast<float>(cw), static_cast<float>(h0) / static_cast<float>(ch));
  std::printf("# refused %d time(s): %dx%d for %dx%d, drawn at %g, remembered %g\n", w.asks, w0, h0, cw, ch, w.view->frame()->uiScale(), inst.editorZoom());
  expect(w.asks > 0 && std::fabs(fit - 1.0f) > 0.02f && std::fabs(w.view->frame()->uiScale() - fit) < 0.01f,
         "K-621: a host that refuses the size gets the whole editor in the room it gives");
  expect(inst.editorZoom() == 1.0f, "K-621: that other size is not remembered (the next window opens at 100 %)");
  w.view->setSize(cw * 3 / 2, ch * 3 / 2);
  w.frames(5);
  expect(std::fabs(inst.editorZoom() - 1.5f) < 0.01f, "K-621: a size the user gives the window is remembered");
}

// The right-click menu of a control in a plugin of its own: only the rows that have something to act on there. The host
// automates and links it; there is no playlist, pattern or Front panel, no controller input is open, and a modulation
// source is not part of the state the host saves.
void singleMenu() {
  const char* keep[] = {"Type a value..."};
  const char* gone[] = {"Create automation clip in pattern \"Pattern 1\"", "Create automation clip", "Edit automation clip", "Edit events",
                        "Start the song at this value", "Record automation", "Add to Front panel", "Modulate", "Link to controller…",
                        "Multilink to controllers"};
  const auto rows = [](Window_& w, std::set<ImGuiID>& ids) {  // the entries the pointer finds from top to bottom
    ImGui::SetCurrentContext(w.ctx);
    if (w.ctx->OpenPopupStack.empty() || !w.ctx->OpenPopupStack.front().Window) return static_cast<const ImGuiWindow*>(nullptr);
    const ImGuiWindow* m = w.ctx->OpenPopupStack.front().Window;
    for (float y = m->Pos.y + 2; y < m->Pos.y + m->Size.y; y += 3) {
      w.move(ImVec2(m->Pos.x + 30, y));
      if (w.ctx->HoveredId) ids.insert(w.ctx->HoveredId);
    }
    return m;
  };
  const struct {
    const char* type;
    plugin::Variant variant;
    const char* knob;
  } kinds[] = {{"gl.synth", plugin::Variant::Instrument, "/osc1Level"}, {"gl.minitrim", plugin::Variant::Effect, ""}};
  for (const auto& k : kinds) {
    plugin::Instance inst(k.variant, k.type);
    const std::string name = inst.pluginInfo()->name;
    int w0 = 0, h0 = 0;
    inst.preferredViewSize(w0, h0);
    Window_ w(inst, w0, h0, Window_::Host::Grants);
    if (!w.ctx) return;
    w.frames(30);
    ImVec2 p;
    bool found = false;
    ImGui::SetCurrentContext(w.ctx);
    for (const auto& e : gsf::live::frame()) {
      const std::string end = k.knob;
      if (found || e.pid.owner == kNoId || (e.path.size() < end.size() || e.path.compare(e.path.size() - end.size(), end.size(), end) != 0)) continue;
      p = ImVec2((e.min.x + e.max.x) * 0.5f, (e.min.y + e.max.y) * 0.5f), found = true;
      std::printf("# %s: right-click on %s\n", name.c_str(), e.path.c_str());
    }
    expect(found, (name + " has a knob to right-click").c_str());
    if (!found) continue;
    w.click(p, 1);
    w.frames(3);
    std::set<ImGuiID> ids;
    const ImGuiWindow* m = rows(w, ids);
    expect(m != nullptr, (name + ": a right-click on a knob opens its menu").c_str());
    if (!m) continue;
    const auto shows = [&](const char* label) { return ids.count(ImHashStr("", 0, ImHashStr(label, 0, m->ID))) > 0 || ids.count(ImHashStr(label, 0, m->ID)) > 0; };
    for (const char* l : keep) expect(shows(l), (name + "'s own window: a knob's menu keeps \"" + l + "\"").c_str());
    for (const char* l : gone) expect(!shows(l), (name + "'s own window: a knob's menu has no \"" + l + "\"").c_str());
  }
}

// Chater's knob menu is as wide as its longest row and the column at the right (shortcuts, values, submenu arrows): in
// Gridline as one plugin, with a pattern's name in a row, in every language.
void chaterMenu() {
  plugin::Instance inst(plugin::Variant::Instrument);
  Window_ w(inst, 1600, 1100);
  if (!w.ctx) return;
  App& a = inst.app();
  const PluginTarget t{a.doc.song().mixer[1].id, 0};
  a.doc.setSlotPlugin(t.owner, t.slot, "gl.chater");
  a.fxEditor = {t.owner, t.slot};
  a.doc.patchSong([&](Song& s) { s.pattern(a.curPattern)->name = "Verse with the long name"; });
  w.frames(12);
  ImGui::SetCurrentContext(w.ctx);
  ImGuiWindow* win = ImGui::FindWindowByName("###fxeditor");
  expect(win != nullptr, "Chater's window opens");
  if (!win) return;
  if (win->DockIsActive) ImGui::DockContextProcessUndockWindow(w.ctx, win);
  w.frames(4);
  ImGui::SetWindowPos(win, ImVec2(20, 20));
  w.frames(4);
  const auto menu = [&]() -> const ImGuiWindow* {
    ImGui::SetCurrentContext(w.ctx);
    return w.ctx->OpenPopupStack.empty() ? nullptr : w.ctx->OpenPopupStack.front().Window;
  };
  bool opened = true, whole = true;
  for (const char* lang : {"en", "de", "es", "fr", "ja", "pt_BR", "pseudo"}) {
    std::string err;
    opened = i18n::setLanguage(lang, GRIDLINE_I18N_DIR, &err) && opened;
    w.frames(4);
    for (float y = 340; !menu() && y < 460; y += 20) w.click(ImVec2(win->Pos.x + 85, win->Pos.y + y), 1);  // the first macro's knob
    w.frames(4);
    const ImGuiWindow* m = menu();
    if (!m) {
      opened = false;
      continue;
    }
    const float needs = m->ContentSizeIdeal.x + m->WindowPadding.x * 2 + (m->ScrollbarY ? ImGui::GetStyle().ScrollbarSize : 0);
    std::printf("# %s: Chater's knob menu is %g wide, its rows need %g (%s)\n", lang, m->Size.x, needs, i18n::tr("Create automation clip in pattern"));
    whole = whole && m->Size.x >= needs - 0.5f;
    w.io().AddKeyEvent(ImGuiKey_Escape, true);
    w.frames(2);
    w.io().AddKeyEvent(ImGuiKey_Escape, false);
    w.frames(4);
  }
  i18n::setLanguage("en", GRIDLINE_I18N_DIR);
  expect(opened, "Chater's knob menu opens in every language");
  expect(whole, "Chater's knob menu holds its longest row and the column at its right, in every language");
}

}  // namespace

// The preset list of a narrow plugin window shows its search hint whole, with the same margin on both sides, in every
// language (and in the longer test language), and stays inside at the window's right edge.
ImVec4 gSearch;
bool gSearched = false;
void searchField(ImGuiID, const char* label, int) {
  if (!label || std::string(label) != "##psearch") return;
  const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
  gSearch = ImVec4(a.x, a.y, b.x, b.y), gSearched = true;
}
void presetList() {
  plugin::Instance inst(plugin::Variant::Instrument);
  Window_ w(inst, 1600, 1000);
  if (!w.ctx) return;
  App& a = inst.app();
  const PluginTarget t{a.doc.song().mixer[1].id, 0};
  a.doc.setSlotPlugin(t.owner, t.slot, "gl.emphasis");  // (its full header leaves the preset button the least width there is)
  a.fxEditor = {t.owner, t.slot};
  w.frames(12);
  ImGui::SetCurrentContext(w.ctx);
  ImGuiWindow* win = ImGui::FindWindowByName("###fxeditor");
  expect(win != nullptr, "preset list: the plugin's window opens");
  if (!win) return;
  if (win->DockIsActive) ImGui::DockContextProcessUndockWindow(w.ctx, win);
  w.frames(4);
  imhook::setDevLabelHook(&searchField);
  bool whole = true, inside = true, opened = true, narrow = false;
  for (const char* lang : {"en", "de", "es", "fr", "ja", "pt_BR", "pseudo"}) {
    std::string err;
    opened = i18n::setLanguage(lang, GRIDLINE_I18N_DIR, &err) && opened;
    for (const bool edge : {false, true}) {
      ImGui::SetCurrentContext(w.ctx);
      ImGui::SetWindowSize(win, ImVec2(240, 500));  // (as narrow as its header lets it be)
      w.frames(4);
      ImGui::SetCurrentContext(w.ctx);
      ImGui::SetWindowPos(win, ImVec2(edge ? 1600 - win->Size.x : 200, 150));
      w.frames(4);
      ImVec4 box;
      if (const pui::HeaderLayout* L = pui::headerLayout(t))
        for (const auto& [name, r] : L->items)
          if (name == "preset") box = r;
      gSearched = false;
      w.click(ImVec2((box.x + box.z) * 0.5f, (box.y + box.w) * 0.5f));
      w.frames(4);
      ImGui::SetCurrentContext(w.ctx);
      const ImGuiWindow* list = w.ctx->OpenPopupStack.empty() ? nullptr : w.ctx->OpenPopupStack.back().Window;
      if (!gSearched || !list) {
        std::printf("# %s: the list did not open (box %g %g to %g %g)\n", lang, box.x, box.y, box.z, box.w);
        opened = false;
        continue;
      }
      const float text = ImGui::CalcTextSize(i18n::tr("Search presets")).x, pad = ImGui::GetStyle().FramePadding.x, field = gSearch.z - gSearch.x;
      narrow = narrow || box.z - box.x < text + pad * 2;
      const bool fits = field >= text + pad * 2 - 0.01f && gSearch.z <= list->Pos.x + list->Size.x - 1 && gSearch.z <= list->ClipRect.Max.x + 0.01f;
      const bool in = list->Pos.x >= 0 && list->Pos.x + list->Size.x <= 1600;
      if (!fits || !in || lang == std::string("en"))
        std::printf("# %s%s: button %g wide, hint %g + 2 x %g, field %g, list %g to %g\n", lang, edge ? " at the edge" : "", box.z - box.x, text, pad, field,
                    list->Pos.x, list->Pos.x + list->Size.x);
      whole = whole && fits, inside = inside && in;
      w.io().AddKeyEvent(ImGuiKey_Escape, true);
      w.frames(2);
      w.io().AddKeyEvent(ImGuiKey_Escape, false);
      w.frames(4);
    }
  }
  imhook::setDevLabelHook(nullptr);
  i18n::setLanguage("en", GRIDLINE_I18N_DIR);
  expect(opened, "preset list: it opens in every language");
  expect(narrow, "preset list: its button is narrower than the hint (so the list is measured where it matters)");
  expect(whole, "preset list: its search hint is whole, with a margin on both sides, in every language");
  expect(inside, "preset list: it stays inside the window at the right edge");
}

// K-560: only the program told the Sheet music window where the fonts are; in the plugin it said that they are missing.
void sheetMusic() {
  plugin::Instance inst(plugin::Variant::Instrument);
  App& a = inst.app();
  a.doc.addChannel("Tune", "gl.synth");
  const ObjectId ch = a.doc.song().channels.back().id;
  expect(a.doc.setNotes(a.curPattern, ch, {Note(0, 96, 60, 100), Note(96, 96, 64, 100)}), "K-560: a channel with two notes");
  Window_ w(inst, 1600, 1100);
  expect(w.ctx != nullptr, "K-560: Gridline's plugin window draws");
  if (!w.ctx) return;
  sheetmusicui::open(a);
  w.frames(6);
  expect(sheetmusicui::pages() == 1, "K-560: Sheet music in the plugin window writes its page");
}

int main(int argc, char** argv) {
  const bool menu = argc > 1 && std::string(argv[1]) == "menu";
  // two tests of half the scenes each: all of them in one take five minutes on a slow machine without a graphics card
  const bool second = argc > 1 && std::string(argv[1]) == "2";
  gl::test::hermeticTestEnv(menu ? "single-menu" : second ? "k621-2" : "k621");
  gsf::live::setAlwaysOn(true);
  if (menu) {
    singleMenu();
    chaterMenu();
    return finish();
  }
  if (Display* d = XOpenDisplay(nullptr)) {
    XCloseDisplay(d);
  } else {  // (the BSD jobs have none; every Linux job runs its tests under Xvfb)
    std::printf("k621_plugin_frame: skipped, no X display to open the plugin's windows on\n");
    return 77;
  }
  if (!second) {
    fullWindow();
    viewWindows();
    sheetMusic();
    pickWindows();
    frameWork();
    raiseWindow();
    canvasGestures();
    floatingWindows();  // (its mixer has the size viewWindows left: a fresh one is taller and would be kept inside the window)
    return finish();
  }
  elasticEdges();
  presetList();
  singleWindow();
  savePopupInNarrowWindow();
  singleSize();
  helpWindows();
  helpSingle();
  return finish();
}
