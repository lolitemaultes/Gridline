// Gridline: K-47: see GlRecovery.h.
#include "GlRecovery.h"
#include <SDL_opengl.h>
#include <atomic>
#include <cstdio>
#if defined(__APPLE__)
#include <OpenGL/OpenGL.h>
#elif defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include <cstdlib>
#include <string>
#include "../../third_party/imgui/imgui.h"
#include "../core/Crash.h"
#include "../core/GlslChoice.h"
#include "../core/Log.h"

namespace gl::glrecovery {

namespace {

// (GL_KHR_robustness; not every system's headers have them.)
constexpr GLenum kContextLost = 0x0507;
constexpr GLenum kGuiltyReset = 0x8253, kInnocentReset = 0x8254, kUnknownReset = 0x8255;
#if !defined(__APPLE__)
constexpr GLenum kResetStrategy = 0x8256, kLoseOnReset = 0x8252;
#endif

#if !defined(APIENTRY)
#define APIENTRY
#endif
using ResetStatusFn = GLenum(APIENTRY*)(void);

ResetStatusFn gResetStatus = nullptr;
std::atomic<bool> gSimulated{false};
#if defined(__APPLE__)
const char* gGlsl = "#version 150";
#else
const char* gGlsl = "#version 130";
#endif

#if !defined(__APPLE__)
void drainErrors() {
  for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; ++i) {
  }
}
#endif

// K-511: the native context current on this thread, asked of the system (SDL only remembers the
// context it made current itself). nullptr when none is, or when this system cannot be asked.
struct Native {
  bool asked = false;  // the system can be asked
  void* main = nullptr;  // the main context's native handle (attach)
#if defined(_WIN32)
  using GetFn = HGLRC(WINAPI*)();
  using SetFn = BOOL(WINAPI*)(HDC, HGLRC);
  GetFn get = nullptr;
  SetFn set = nullptr;
#elif !defined(__APPLE__)
  void* (*get)() = nullptr;            // glXGetCurrentContext or eglGetCurrentContext, the one in use
  bool egl = false;
  void* (*glxDisplay)() = nullptr;     // dev: to leave no context current behind SDL's back
  int (*glxMake)(void*, unsigned long, void*) = nullptr;
  void* (*eglDisplay)() = nullptr;
  unsigned (*eglMake)(void*, void*, void*, void*) = nullptr;
#endif
};
Native gNative;

void* nativeCurrent() {
#if defined(__APPLE__)
  return reinterpret_cast<void*>(CGLGetCurrentContext());
#elif defined(_WIN32)
  return gNative.get ? reinterpret_cast<void*>(gNative.get()) : nullptr;
#else
  return gNative.get ? gNative.get() : nullptr;
#endif
}

// Learns how to ask which context is current; the main one must be current now.
void learnNative() {
  gNative = Native{};
#if defined(__APPLE__)
  gNative.asked = true;
#elif defined(_WIN32)
  if (HMODULE m = GetModuleHandleW(L"opengl32.dll")) {
    gNative.get = reinterpret_cast<Native::GetFn>(reinterpret_cast<void*>(GetProcAddress(m, "wglGetCurrentContext")));
    gNative.set = reinterpret_cast<Native::SetFn>(reinterpret_cast<void*>(GetProcAddress(m, "wglMakeCurrent")));
  }
  gNative.asked = gNative.get != nullptr;
#else
  // Only libraries already loaded (SDL loaded the one it uses): the getter that answers with a
  // context now is the one in use (the other has none current).
  for (const char* lib : {"libGLX.so.0", "libGL.so.1", "libGL.so"}) {
    if (void* h = dlopen(lib, RTLD_LAZY | RTLD_NOLOAD)) {
      auto get = reinterpret_cast<void* (*)()>(dlsym(h, "glXGetCurrentContext"));
      if (get && get()) {
        gNative.get = get;
        gNative.glxDisplay = reinterpret_cast<void* (*)()>(dlsym(h, "glXGetCurrentDisplay"));
        gNative.glxMake = reinterpret_cast<int (*)(void*, unsigned long, void*)>(dlsym(h, "glXMakeCurrent"));
        break;
      }
    }
  }
  if (!gNative.get) {
    if (void* h = dlopen("libEGL.so.1", RTLD_LAZY | RTLD_NOLOAD)) {
      auto get = reinterpret_cast<void* (*)()>(dlsym(h, "eglGetCurrentContext"));
      if (get && get()) {
        gNative.get = get;
        gNative.egl = true;
        gNative.eglDisplay = reinterpret_cast<void* (*)()>(dlsym(h, "eglGetCurrentDisplay"));
        gNative.eglMake = reinterpret_cast<unsigned (*)(void*, void*, void*, void*)>(dlsym(h, "eglMakeCurrent"));
      }
    }
  }
  gNative.asked = gNative.get != nullptr;
#endif
  gNative.main = gNative.asked ? nativeCurrent() : nullptr;
  if (gNative.asked && !gNative.main) gNative.asked = false;  // (nothing current: cannot tell)
}

}  // namespace

bool mainIsCurrent() { return !gNative.asked || nativeCurrent() == gNative.main; }

bool ensureMainCurrent(SDL_Window* window, SDL_GLContext gl) {
  if (!window || !gl || mainIsCurrent()) return false;
  // SDL skips a MakeCurrent of the context it believes current: forget it first.
  SDL_GL_MakeCurrent(window, nullptr);
  SDL_GL_MakeCurrent(window, gl);
  static bool told = false;
  if (!told) {
    told = true;
    const char* text = "Another OpenGL context was left current (a plugin's interface): Gridline's own is current again";
    logging::warning("graphics", text);
    std::fprintf(stderr, "[graphics] %s\n", text);
    crash::crumb("graphics", "another OpenGL context was current; ours made current again");
  }
  return true;
}

bool devLeaveContext() {
#if defined(__APPLE__)
  return CGLSetCurrentContext(nullptr) == kCGLNoError;
#elif defined(_WIN32)
  return gNative.set && gNative.set(nullptr, nullptr);
#else
  if (gNative.egl) return gNative.eglDisplay && gNative.eglMake && gNative.eglMake(gNative.eglDisplay(), nullptr, nullptr, nullptr);
  return gNative.glxDisplay && gNative.glxMake && gNative.glxMake(gNative.glxDisplay(), 0, nullptr);
#endif
}

SDL_GLContext createContext(SDL_Window* window) {
#if !defined(__APPLE__)
  // K-75: the levels tried, best first. A virtual machine's graphics (a Chromebook's Linux
  // environment, other virtual GPUs) or an old driver may refuse a 3.0 core context but give a
  // compatibility one, or only OpenGL 2.1; the interface renders on all of them.
  // GRIDLINE_DEV_GL_LEVEL=compat|legacy starts further down (dev checks of the lower levels).
  struct Level {
    int major, minor, profile;
    const char* name;
  };
  static constexpr Level kLevels[] = {
      {3, 0, SDL_GL_CONTEXT_PROFILE_CORE, "OpenGL 3.0 core"},
      {3, 0, 0, "OpenGL 3.0 compatibility"},
      {2, 1, 0, "OpenGL 2.1"},
  };
  size_t first = 0;
  if (const char* dev = std::getenv("GRIDLINE_DEV_GL_LEVEL")) first = std::string(dev) == "compat" ? 1 : std::string(dev) == "legacy" ? 2 : 0;
  for (size_t i = first; i < sizeof kLevels / sizeof kLevels[0]; ++i) {
    const Level& l = kLevels[i];
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, l.profile);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, l.major);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, l.minor);
    // Robustness first; a driver that refuses it gets what it always got.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_ROBUST_ACCESS_FLAG);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_RESET_NOTIFICATION, SDL_GL_CONTEXT_RESET_LOSE_CONTEXT);
    if (SDL_GLContext c = SDL_GL_CreateContext(window)) {
      if (i > 0) logging::warning("graphics", std::string("Using ") + l.name + " (a better context was refused)");
      return c;
    }
    logging::info("graphics", std::string("No robust ") + l.name + " context here: " + SDL_GetError());
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_RESET_NOTIFICATION, SDL_GL_CONTEXT_RESET_NO_NOTIFICATION);
    if (SDL_GLContext c = SDL_GL_CreateContext(window)) {
      if (i > 0) logging::warning("graphics", std::string("Using ") + l.name + " (a better context was refused)");
      return c;
    }
    logging::info("graphics", std::string("No ") + l.name + " context here: " + SDL_GetError());
  }
  return nullptr;
#else
  return SDL_GL_CreateContext(window);
#endif
}

void attach() {
  gResetStatus = nullptr;
  learnNative();  // K-511
#if !defined(__APPLE__)
  gGlsl = glslForVersionString(reinterpret_cast<const char*>(glGetString(GL_VERSION)));
  drainErrors();
  GLint strategy = 0;
  glGetIntegerv(kResetStrategy, &strategy);
  const bool loses = glGetError() == GL_NO_ERROR && static_cast<GLenum>(strategy) == kLoseOnReset;
  drainErrors();
  if (loses) {
    for (const char* name : {"glGetGraphicsResetStatus", "glGetGraphicsResetStatusARB", "glGetGraphicsResetStatusKHR"}) {
      gResetStatus = reinterpret_cast<ResetStatusFn>(SDL_GL_GetProcAddress(name));
      if (gResetStatus) break;
    }
  }
#endif
  logging::info("graphics", gResetStatus ? "The driver reports resets of the OpenGL context" : "The driver does not report resets of the OpenGL context");
}

bool canReport() { return gResetStatus != nullptr; }

const char* glsl() { return gGlsl; }

const char* poll() {
  if (gSimulated.exchange(false)) return "simulated loss of the context";
  if (gResetStatus) {
    switch (gResetStatus()) {
      case GL_NO_ERROR: break;
      case kGuiltyReset: return "reset, caused by this context";
      case kInnocentReset: return "reset, caused elsewhere";
      case kUnknownReset: return "reset, cause unknown";
      default: return "reset";
    }
  }
  for (int i = 0; i < 4; ++i) {
    const GLenum e = glGetError();
    if (e == GL_NO_ERROR) break;
    if (e == kContextLost) return "context lost";
  }
  static unsigned frames = 0;
  if ((++frames & 31u) == 0 && !glGetString(GL_VERSION)) return "the context no longer answers";
  return nullptr;
}

void simulateLoss() { gSimulated = true; }

void waitForResetToEnd(int maxMs) {
  if (!gResetStatus) return;
  const Uint32 start = SDL_GetTicks();
  while (gResetStatus() != GL_NO_ERROR && SDL_GetTicks() - start < static_cast<Uint32>(maxMs)) SDL_Delay(50);
}

SDL_GLContext recreateContext(SDL_Window* window, int maxMs) {
  if (std::getenv("GRIDLINE_DEV_GL_NO_NEW_CONTEXT")) return nullptr;
  SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);  // (the windows that share leave it on)
  const Uint32 start = SDL_GetTicks();
  for (;;) {
    if (SDL_GLContext c = createContext(window)) return c;
    if (SDL_GetTicks() - start >= static_cast<Uint32>(maxMs)) return nullptr;
    SDL_Delay(250);
  }
}

void restoreTextures() {
  for (ImTextureData* t : ImGui::GetPlatformIO().Textures) {
    if (t->Status == ImTextureStatus_WantDestroy || t->WantDestroyNextFrame) continue;
    t->SetTexID(ImTextureID_Invalid);
    t->BackendUserData = nullptr;
    t->Status = ImTextureStatus_WantCreate;
  }
}

}  // namespace gl::glrecovery
