// Gridline - K-559: files dragged out of Gridline (DragOut.h): the part above the window system.
#include "DragOut.h"
#include <SDL.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/BrowserIndex.h"
#include "../core/I18n.h"
#include "../core/RemoteFs.h"
#include "../core/SafeFs.h"
#include "App.h"
#include "BrowserUi.h"
#include "ExternalDragUi.h"
#include "HostedUi.h"
#include "SysWm.h"

namespace gl::dragout {
namespace fs = std::filesystem;
namespace {

std::unique_ptr<Source> gSource;
bool gTried = false;
bool gOffering = false;
std::string gRefused;   // the status line where the files are not taken
bool gClips = false;    // ... with clips moved out of the playlist
bool gCarried = false;  // ... which crossed the rack: Gridline's own drag of them (BrowserUi.h: carryClips)

#if defined(_WIN32) || defined(GRIDLINE_MAC_DRAG_OUT)
bool isOurs(void* window) {
  for (Uint32 id = 1; id <= 512; ++id) {  // (SDL numbers its windows from 1)
    SDL_Window* w = SDL_GetWindowFromID(id);
    if (!w) continue;
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(w, &info)) continue;
#if defined(_WIN32)
    if (info.subsystem == SDL_SYSWM_WINDOWS && static_cast<void*>(info.info.win.window) == window) return true;
#else
    if (info.subsystem == SDL_SYSWM_COCOA && static_cast<void*>(info.info.cocoa.window) == window) return true;
#endif
  }
  return false;
}
#elif !defined(__APPLE__) && defined(SDL_VIDEO_DRIVER_X11)
bool isOurs(unsigned long x11Window) {
  for (Uint32 id = 1; id <= 512; ++id) {  // (SDL numbers its windows from 1)
    SDL_Window* w = SDL_GetWindowFromID(id);
    if (!w) continue;
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (SDL_GetWindowWMInfo(w, &info) && info.subsystem == SDL_SYSWM_X11 && static_cast<unsigned long>(info.info.x11.window) == x11Window) return true;
  }
  return false;
}
#endif

SDL_Window* mainWindow() { return SDL_GetWindowFromID(static_cast<Uint32>(reinterpret_cast<intptr_t>(ImGui::GetMainViewport()->PlatformHandle))); }

// The pointer where the system's own drag has it, in Dear ImGui's units.
void feedPointer(const Source& s) {
  SDL_Window* main = mainWindow();
  if (!main) return;
  int gx = 0, gy = 0, x = 0, y = 0, w = 0, h = 0;
  SDL_GetGlobalMouseState(&gx, &gy);
  s.place(gx, gy);
  SDL_GetWindowPosition(main, &x, &y);
  SDL_GetWindowSize(main, &w, &h);
  ImGuiIO& io = ImGui::GetIO();
  const float scale = io.DisplaySize.x > 0 && w > 0 ? static_cast<float>(w) / io.DisplaySize.x : 1.0f;
  io.AddMousePosEvent(static_cast<float>(gx - x) / scale, static_cast<float>(gy - y) / scale);
}

// After a drag that the system itself ran (Windows, macOS): once the button is up, the release SDL and Dear ImGui may not
// have heard. Three frames later, at the pointer's place: a drag let go right after coming back lands where it is seen, and
// SDL's own release (if it sends one) has come by then.
void heardRelease(Source& s) {
  static bool open = false;
  static int up = 0;
  if (s.tookPointer()) open = true;
  if (!open || s.held()) {
    up = 0;
    return;
  }
  feedPointer(s);
  if (++up < 3) return;  // (the rack opens a gap where the file would go: its place stands a frame after the first)
  open = false, up = 0;
  if (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK) s.letGo();  // (else it takes the next press for the same one, and drops it)
  SDL_Window* main = mainWindow();
  if (!main || !ImGui::GetIO().MouseDown[ImGuiMouseButton_Left]) return;
  SDL_Event e{};
  e.type = SDL_MOUSEBUTTONUP;
  e.button.timestamp = SDL_GetTicks();
  e.button.windowID = SDL_GetWindowID(main);
  e.button.button = SDL_BUTTON_LEFT, e.button.state = SDL_RELEASED, e.button.clicks = 1;
  int x = 0, y = 0;
  SDL_GetGlobalMouseState(&e.button.x, &e.button.y);
  s.place(e.button.x, e.button.y);
  SDL_GetWindowPosition(main, &x, &y);
  e.button.x -= x, e.button.y -= y;
  SDL_PushEvent(&e);
}

Source* source() {
  if (gTried) return gSource.get();
  gTried = true;
#if defined(_WIN32)
  gSource = makeWinSource(isOurs);
#elif defined(GRIDLINE_MAC_DRAG_OUT)  // (CMakeLists.txt: off until it has been tried on a Mac)
  gSource = makeMacSource(isOurs);
#elif !defined(__APPLE__) && defined(SDL_VIDEO_DRIVER_X11)
  const char* driver = SDL_GetCurrentVideoDriver();  // (Wayland tells a program nothing about other windows' pointer)
  if (driver && std::strcmp(driver, "x11") == 0) {
    const char* as = std::getenv("GRIDLINE_DEV_REAL_POINTER") ? std::getenv("GRIDLINE_DEV_DRAG_OUT_AS") : nullptr;  // (tests: "win", "mac")
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (as && SDL_GetWindowWMInfo(mainWindow(), &info)) gSource = makeStandInSource(isOurs, info.info.x11.display, info.info.x11.window, std::strcmp(as, "mac") == 0);
    else gSource = makeX11Source(isOurs);
  }
#endif
  return gSource.get();
}

// What other programs can use of a file dragged from the browser: sound, notes, instruments, pictures. Gridline's own
// presets, chains and projects are not offered, nor built-in sounds, which are no files.
bool offered(const std::string& path) {
  using browse::Kind;
  const std::string ext = fs::u8path(path).extension().string();
  switch (browse::kindOf(path)) {
    case Kind::Preset:  // (another plugin's: .fxp, .vstpreset, ...)
      if (ext == ".json" || ext == ".plasmapreset") return false;
      break;
    case Kind::Audio:
    case Kind::Midi:
    case Kind::Score:
    case Kind::Instrument:
    case Kind::Image: break;
    default: return false;
  }
  return fs::u8path(path).is_absolute() && (remotefs::isRemote(path) || safefs::isFileAt(path));  // (a network drive is not asked here)
}

// The files of the drag under way ({}: none, or not for others). Looked at once per drag.
const std::vector<std::string>& dragged(const App& a) {
  static std::string last;
  static std::vector<std::string> files;
  const ImGuiPayload* p = GImGui->DragDropActive && !xdragui::active() ? ImGui::GetDragDropPayload() : nullptr;
  if (!p || !p->Data || p->DataSize <= 0 || (!p->IsDataType("GL_FILE") && !p->IsDataType("GL_ITEM") && !p->IsDataType("GL_CLIPSRC"))) {
    last.clear(), files.clear();
    return files;
  }
  std::string v(static_cast<const char*>(p->Data), static_cast<size_t>(p->DataSize));
  if (v != last) {
    files.clear();
    std::string path = v;
    if (p->IsDataType("GL_CLIPSRC")) {  // an audio clip of the playlist's picker: its channel's file
      browserui::ClipSrcPayload src{};
      if (v.size() == sizeof src) std::memcpy(&src, v.data(), sizeof src);
      const Channel* c = src.kind == static_cast<int>(ClipKind::Audio) ? a.doc.song().channel(src.id) : nullptr;
      path = c ? c->plugin.data.substr(0, c->plugin.data.find('\n')) : std::string();
    }
    if (offered(path)) files.push_back(path);
    last = std::move(v);
  }
  return files;
}

void endDrag() {
  ImGui::ClearDragDrop();
  ImGui::ClearActiveID();  // (the row held would start the drag again)
}

void pumpDrag(App& a) {
  clipsFrame(a);
  const std::vector<std::string>& own = dragged(a);
  const ImGuiPayload* p = GImGui->DragDropActive ? ImGui::GetDragDropPayload() : nullptr;
  gCarried = p && p->IsDataType(browserui::kAudioClipPayload);
  if (gCarried) offerClips(a, browserui::carriedClips());
  gClips = own.empty() && !clipFiles().empty();
  const std::vector<std::string>& files = gClips ? clipFiles() : own;
  if (files.empty()) {
    if (outside() && gSource) gSource->cancel();
    setOutside(false);
    gOffering = false;
    return;
  }
  Source* s = source();
  gOffering = s != nullptr;
  gRefused.clear();
  if (!own.empty()) {
    gRefused = i18n::tr("%s cannot be dropped here");
    if (const size_t at = gRefused.find("%s"); at != std::string::npos) gRefused.replace(at, 2, fs::u8path(own[0]).filename().u8string());
  }
  if (!s) return;
  const auto escape = [&] {
    s->cancel();
    setOutside(false);
    if (gClips) dropClips(false, !gCarried);
    if (gCarried) browserui::carryClips(a, {});
    if (!gClips || gCarried) endDrag();
  };
  if (outside() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) return escape();
  bool down = true;
  setOutside(s->hover(files, down, gClips ? writeClips : nullptr) == Source::Over::Target);
  if (s->ownsPointer()) feedPointer(*s);
  if (s->escaped()) return escape();
  if (outside() && !down) {  // let go there: theirs, whether they take it or not; never what lies under it in Gridline
    const bool takes = s->accepted();
    if (gClips && !takes) s->cancel();
    else s->drop();
    setOutside(false);
    if (gClips) {
      dropClips(takes, !gCarried);
      if (gCarried) browserui::carryClips(a, {}), endDrag();
      return;
    }
    endDrag();
  }
}

}  // namespace

void pump(App& a) {
  pumpDrag(a);
  if (gSource) heardRelease(*gSource);
}

void frame(App& a) {
  if (!outside()) return;
  if (!accepted() && !gRefused.empty()) a.setHint(gRefused);
  ImGuiContext& g = *GImGui;
  g.HoveredWindow = g.HoveredWindowUnderMovingWindow = nullptr;  // no place of Gridline's is under the pointer
  g.HoveredId = 0;
}

void hideLabel() {
  if (!outside() && !hostedui::fileOverDocked()) return;  // (it would show as a strip beside a docked interface)
  for (ImGuiWindow* w : GImGui->Windows)
    if (w->Active && (w->Flags & ImGuiWindowFlags_Tooltip)) w->Hidden = true;  // (for this frame: Begin decides anew)
}

bool offering() { return gOffering; }
bool accepted() { return outside() && gSource && gSource->accepted(); }
void shutdown() { gSource.reset(), clipsShutdown(); }

}  // namespace gl::dragout
