// Gridline - K-552: SDL's typed-text events are off for the keys of a plugin's interface.
//
// On macOS SDL hands every key to its own text view first (to turn it into SDL_TEXTINPUT) and then lets the system
// deliver it. While a plugin's text field has the keyboard, that first pass goes through the field's input
// context, so the character could land twice. SDL skips the pass while SDL_TEXTINPUT is off, and sends the key itself
// (SDL_KEYDOWN) just before it looks at that switch. So the switch is set there, for each key, from who has the
// keyboard at that moment: the first key after a click is right too, and nothing is left off for Gridline's own fields.
// SDL's text view stays where it is (SDL_StopTextInput would remove it, and starting again would take the keyboard).
//
// Header only, SDL only: the program (main.cpp) and the test (tests/test_key_focus.cpp) share it.
#pragma once
#include <SDL.h>

namespace gl::textevents {

// True when the key being delivered goes to a view that is not Gridline's.
using KeyIsElsewhere = bool (*)();
inline KeyIsElsewhere& rule() {
  static KeyIsElsewhere f = nullptr;
  return f;
}

inline int SDLCALL watch(void*, SDL_Event* ev) {
  if (ev->type != SDL_KEYDOWN || !rule()) return 0;
  const int want = rule()() ? SDL_DISABLE : SDL_ENABLE;
  if (SDL_EventState(SDL_TEXTINPUT, SDL_QUERY) != want) SDL_EventState(SDL_TEXTINPUT, want);
  return 0;
}

inline void install(KeyIsElsewhere f) {
  if (!rule()) SDL_AddEventWatch(watch, nullptr);
  rule() = f;
}

}  // namespace gl::textevents
