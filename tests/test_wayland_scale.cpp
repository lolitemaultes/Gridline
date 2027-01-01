// Gridline: sdl2-compat hides the display scale from a Wayland program that does not ask for it (GitHub #105). The
// request is in the environment while SDL starts, and gone again for the programs Gridline starts.
#include <SDL.h>
#include <cstdlib>
#include <string>
#include "Check.h"
#include "app/VideoDriver.h"

namespace gl::host::native {
bool xServerAnswers() { return false; }  // (the real one opens the X display)
}  // namespace gl::host::native

namespace {
constexpr const char* kName = "SDL_VIDEO_WAYLAND_SCALE_TO_DISPLAY";
std::string env() {
  const char* v = std::getenv(kName);
  return v ? v : "(none)";
}
}  // namespace

int main() {
  unsetenv(kName);
  gl::videodriver::prepare();
  expect(env() == "0", "the display scale is asked for in the environment while SDL starts");
  const char* hint = SDL_GetHint(kName);
  expect(hint && std::string(hint) == "0", "and as a hint");
  gl::videodriver::finish();
  expect(env() == "(none)", "taken back once SDL has started");

  setenv(kName, "1", 1);
  gl::videodriver::prepare();
  expect(env() == "1", "a value the session has set stays");
  gl::videodriver::finish();
  expect(env() == "1", "also afterwards");
  return finish();
}
