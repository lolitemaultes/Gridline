// Gridline — keys typed into a hosted plugin's own interface that the plugin
// did not use (J-66). Like FL Studio, Gridline's global shortcuts (Space
// play / stop, save, undo, record, window keys …) keep working while a
// plugin's interface has the keyboard: a key the interface consumes (typing
// in one of its text fields, its own computer-keyboard notes) stays with the
// plugin; every other key is handed to Gridline.
//
// macOS: a plugin view that does not handle a key passes it up the responder
// chain to the container view Gridline attached it to; the container queues it
// (host/ui/NativeViewMac.mm). Key codes are macOS virtual key codes; they are
// turned into USB HID usages (= SDL scancodes) here, without AppKit or SDL.
#pragma once
#include <cstdint>
#include <set>
#include "../core/Keymap.h"

namespace gl::host {

enum KeyMods : uint32_t { kKeyShift = 1, kKeyCtrl = 2, kKeyAlt = 4, kKeyCmd = 8 };

struct KeyEvent {
  bool down = true;
  bool repeat = false;
  uint16_t code = 0;  // macOS virtual key code (kVK_*)
  uint32_t mods = 0;  // KeyMods
};

// USB HID keyboard usage (the value of SDL_Scancode) of a macOS virtual key
// code; 0 when unknown.
int hidUsageOfMacKey(uint16_t code);
// The macOS virtual key code of a HID usage (0xFFFF when none): KeyEvent::code for keys
// forwarded on other systems.
uint16_t macKeyOfHidUsage(int usage);
// HID usage of a Windows virtual-key code (VK_*); 0 when unknown.
int hidUsageOfWinVk(int vk);
// HID usage of an X11 keysym (XK_*, the key's unshifted symbol); 0 when unknown.
int hidUsageOfX11Keysym(unsigned long keysym);
// KeyMods of an X11 key event's state (ShiftMask, ControlMask, Mod1 = Alt, Mod4 = Super).
uint32_t modsOfX11State(unsigned state);
// J-91: keys Gridline takes from a plugin interface that sees them too (the
// Windows keyboard hook, X11 key events of the interface's windows), where
// the interface cannot say whether it used a key: only the keys of
// Gridline's global shortcuts - Space (play / pause), F1-F12 (windows) and
// Ctrl / Alt chords (save, undo, ...). Letters, digits and the rest stay
// with the plugin (its computer-keyboard notes, typing in its fields).
bool forwardsToHost(int usage, uint32_t mods);
// GitHub #90: the same, with the typing keyboard playing (`typingKeys`): its keys (letters, digits,
// punctuation, keypad / * - +, Shift allowed but no Ctrl, Alt or Cmd) are copied to Gridline too, so
// the notes keep playing once a click in the interface (picking a preset, say) gave it the keyboard.
// The interface still gets them, so its own fields and keys go on working.
bool forwardsToHost(int usage, uint32_t mods, bool typingKeys);
// Whether the typing keyboard plays (it is on and has an instrument): set by the interface thread
// every frame, read where the keys of a plugin's interface are watched.
void setTypingKeysOn(bool on);
bool typingKeysOn();
// The keys copied from one plugin interface (Windows keyboard hook, X11 key copies): decides per key
// event and remembers the key-downs copied, so their key-ups always follow (no note left hanging when
// the typing keyboard goes off, a modifier comes down or a text field takes the keyboard meanwhile).
class KeyCopies {
 public:
  // A key event the interface got. `textField`: one of its text fields has the keyboard (it keeps
  // every key). True: a copy goes to Gridline.
  bool copy(int usage, uint32_t mods, bool down, bool textField, bool typingKeys);
  bool held(int usage) const { return usage > 0 && usage < kUsages && down_[usage]; }
  void clear();

 private:
  static constexpr int kUsages = 256;
  bool down_[kUsages] = {};
};
// K-558, macOS: the interface passes the keys it does not use on to its container, so only the typing keyboard's
// keys need a copy (an interface may swallow every key): taken as the key arrives, before the interface gets it. If the
// interface passes that key on as well, it is not taken twice. Key codes are macOS virtual key codes.
class MacKeys {
 public:
  // A key-down on its way to the interface. True: a copy goes to Gridline.
  bool arriving(uint16_t code, uint32_t mods, bool textField, bool typingKeys);
  // A key-down the interface passed on. True: it goes to Gridline (false: Gridline has it already).
  bool passedOn(uint16_t code);
  // A key-up. True: Gridline had the key-down, so it gets this too.
  bool up(uint16_t code);
  // The keys Gridline still holds, forgotten here (their key-ups are due now).
  std::set<uint16_t> releaseAll();

 private:
  std::set<uint16_t> held_, copied_;
};
// User 2026-11-21: in the Smooth layout the arrow keys (with or without modifiers) a plugin's window
// passes on stay with the open instrument instead of reaching the arrangement, where they would select
// another region or track (and the typing keyboard would follow it to another instrument). True: the
// key (a HID usage) is not handed to the main window. `smooth`: the Smooth layout is on screen.
bool keepInPluginWindow(bool smooth, int usage);
// X11: whether Gridline watches the keys of a window of a plugin's interface,
// from the event masks other X clients selected on it (XWindowAttributes
// all_event_masks without Gridline's own): only when one of them takes key
// presses. A window nobody takes keys on passes them up to Gridline's own
// window, where SDL reads them (watching it would stop that). The X server
// gives one mask for all clients, so once Gridline selects key presses on a
// window its own selection hides the other client's: a window already watched
// stays watched, or the watch would switch itself off at every second reading.
bool x11WatchesKeys(long otherClientsMask, bool alreadyWatched = false);
// Gridline's key of a HID usage (Key::None when Gridline has no name for it).
keys::Key keyOfHidUsage(int usage);
// The chord a forwarded key makes in Gridline's keymap (Cmd is Gridline's
// Ctrl on macOS, as in the rest of the interface).
keys::Chord chordOf(const KeyEvent& e);

// A key in the terms of the VST key APIs (VST3 IPlugView::onKeyDown, VST2
// effEditKeyDown share them): the character for printable keys, else a
// virtual key code (VST3 VirtualKeyCodes = VST2 VstVirtualKey); modifiers as
// kShiftKey 1, kAlternateKey 2, kCommandKey 4 (Ctrl off macOS), kControlKey 8.
struct VstKey {
  char16_t character = 0;
  int16_t virtualKey = 0;
  int16_t modifiers = 0;
};
// False when the key has neither (the plugin is not asked).
bool vstKeyOf(int usage, uint32_t mods, VstKey& out);

}  // namespace gl::host
