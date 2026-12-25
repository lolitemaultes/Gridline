// Gridline - keyboard commands in the UI: every shortcut check goes through
// pressed("command.id") against the central keymap (core/Keymap.h), so the
// shortcut editor (Settings > Shortcuts) rebinds them everywhere.
#pragma once
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/KeyCaps.h"
#include "../core/Keymap.h"

namespace gl::keys {

ImGuiKey toImGui(Key k);
Key fromImGui(ImGuiKey k);

// Which editor has keyboard focus this frame (set by the global shortcut
// handler from the focused window). Global commands whose chord an editor
// command of that context also uses do not fire there (the editor wins).
void setFocusContext(Context c);
Context focusContext();

// K-175: the typing keyboard is on (set once a frame): the chords it plays (playsOnTypingKeyboard)
// do not run their commands, except the one that switches it off.
void setTypingKeyboard(bool on, bool aRow = false);  // R09-10: aRow: only the A row's own keys
bool typingKeyPlays(Key k);  // R09-10: false for a key the A-row typing keyboard leaves to its command (R, B, I ...)
// GitHub #42 (0.7.8): the typing keyboard is on and plays (or steps the octave or velocity with) this
// plain key: an editor's own single-key action on it waits until the typing keyboard is off.
bool typingKeyboardTakes(ImGuiKey k);
// K-106: the tracker pattern editor has the keyboard (set once a frame): the chords it uses itself
// (note, value and navigation keys, its block keys) run no command, so one key press does one thing.
// Space, the function keys, undo and the other Ctrl chords keep their commands.
void setEditorKeys(bool on);
bool editorTakes(const Chord& c);
// K-106 cp18: the Tracker's Sample editor (or Channel frame) has the keyboard: its clipboard, range
// and play keys and every plain key run no command (Space, the function keys and Ctrl+Alt keep theirs).
void setSampleEditorKeys(bool on);
// K-84 phase 6: an editor window that has the keys (the Scribe note canvas) holds the plain keys the same
// way for this frame and the next (call it every frame it has them).
// `clipboard`: the editor also takes Ctrl/Cmd + X, C and V this frame (it has something to copy or
// paste into); false leaves them to the app's own commands.
void holdEditorKeys(bool clipboard = true);

// True when one of the command's chords was pressed this frame with exactly
// its modifiers (Ctrl also matches Cmd). Never true while text is typed or
// while the shortcut editor is capturing a chord.
bool pressed(const char* id);
// K-297 (round 8): like pressed(), and also while text is typed for a chord with Ctrl or Cmd
// (Cmd+W closes the window in front even with the cursor in its search field).
bool pressedOverText(const char* id);
// c080: a command of a text editor that holds the keyboard (the Notes page, Context::Notes): matched while
// WantTextInput is set, on key codes, with the set's chords (else the command's defaults).
bool pressedInText(const char* id);
// Like pressed(), whatever modifiers are held (Q-3: Esc cancels a drag that
// started with Shift / Ctrl held). Only for commands bound to plain keys.
bool pressedHeld(const char* id);
// Like pressedHeld(), but one of the command's chords must have its own modifiers held; further ones may be (a
// step with Alt+Up that Shift makes finer). For commands whose key others share without the modifier.
bool pressedIncluding(const char* id);
// True while one of the command's keys is held down (any modifiers; Q-3: FL
// makes Shift+drag copies unique when V is held as the drag ends).
bool keyDown(const char* id);

// True when exactly the modifiers of the mouse gesture modifier `id` are held
// (core/Keymap.h mouseModifiers; Ctrl also matches Cmd). False for unknown ids.
bool modifierHeld(const char* id);
// Same, but a gesture whose modifier is none (0) matches when no modifier is
// held (plain wheel / drag gestures).
bool modifierExact(const char* id);
// J-83: the gesture modifier's keys are held, other modifiers allowed too
// (Ctrl+Shift+wheel: the wheel-adjust modifier plus the fine key). False for
// gestures without a modifier.
bool modifierIncludes(const char* id);

// K-124: like pressed(), but an editor command on the same chord that only acts in a passing
// state (cancel a drag, close a tool) does not take the key from it: that state shows itself
// through the Esc bookkeeping below instead.
bool pressedPastEditor(const char* id);

// K-124: who used Esc this frame. escapeFrameBegin() runs right after ImGui::NewFrame and notes
// what was going on as the frame started (an open popup or menu, an active item or drag, a text
// field, a pressed mouse button, a shortcut capture). escapePressed() is ImGui::IsKeyPressed(Esc)
// for dialogs and tools: when it reports the key it also marks it as used. escapeBusy() is true
// when the key went to one of them (or the frame started busy), so a later command leaves it.
void escapeFrameBegin();
bool escapePressed(bool repeat = false);  // K-475: one Esc closes one thing (as enterPressed)
void claimEscape();
bool escapeBusy();
// 0.8.0: an editor that has something open Esc closes (a panel, a selection) calls this each frame while it does: the
// next frame starts busy, so a command that runs before the editor draws (Clips closing the front editor window)
// leaves Esc to it.
void holdEscape();
// K-297 (round 7): Enter (or the keypad's) for a dialog's default button: true when the window being
// drawn (or a child of it) has the keys, no modifier is held, no menu or list pop-up is open over it
// and no multi-line text field takes the key. A one-line field ends its typing with Enter and the
// dialog goes ahead, as with the default button of a system dialog.
bool defaultPressed();
// K-475: Enter (or the keypad's) for the window being drawn, with no more conditions than these: it presses one thing. Asked
// last, after every other condition: a yes uses the key up for this frame. No for a held key's repeats, for a window behind a
// modal dialog, and in the frame a window appears in (that Enter opened it). Dialogs ask this, not ImGui::IsKeyPressed.
bool enterPressed(bool keypad = true);  // keypad false: the main Enter only (the dialogs that never took the keypad's)

// GitHub #79: every shortcut text below names keys as "My keys say" (core/KeyCaps.h): by what is
// printed on the key that runs it. At "Same as my computer" (the default) the text is as it always was.

// Menu shortcut text: the first chord ("Ctrl+S"), nullptr when unbound.
const char* label(const char* id);
// K-112B: the first chord with a modifier ("Cmd+2" where the command also has a plain "X"), else
// label(): a Window menu names the window keys, as the reference's does.
const char* modLabel(const char* id);
// Every chord, "Ctrl+Y / Ctrl+Shift+Z" ("" when unbound).
std::string labels(const char* id);
// K-297: a chord as shown in menus and Settings. On macOS the Clips set (Cmd and Ctrl folded into
// one modifier) shows it as Cmd, the key a Mac user presses; the other sets show it as before.
std::string shown(const Chord& c);
// The same for a fixed menu hint written as "Ctrl+X" (a pointer that stays valid).
const char* shownText(const char* text);
// GitHub #79: a chord's text with the keys named as the keys say, Ctrl as Ctrl (the shortcut editor's
// side panel and its clash message); keys::format(c) at "Same as my computer".
std::string named(const Chord& c);
// The same for fixed text written as a chord ("Alt+X"; a pointer that stays valid). Other text as is.
const char* namedText(const char* text);
// GitHub #79: keys named inside a sentence (tooltips, hints, status lines; core/KeyCaps.h). The sentence
// is one translatable string with a %s for each key:
//   keys::withKeys(N_("Metronome (%s)"), {keys::cmdKey("options.metronome", "Ctrl+M")})
// cmdKey: a command's key (follows the person's own binding); fixedKey: a key no command runs.
using keycaps::cmdKey;
using keycaps::fixedKey;
using keycaps::withKeys;
inline std::string fillKeys(const char* text, std::initializer_list<std::string> keyTexts) { return keycaps::fill(text, keyTexts); }
// (GitHub #79: keys::processEvent, which hands SDL's events to the interface, is in KeysSdl.h: the
// plugin builds have no SDL.)
// K-93: the command whose label() returned exactly this pointer (a menu item's shortcut
// text), nullptr when it is not one (a literal or unbound).
const char* commandForLabel(const char* text);
// K-93: pressed(id), pressedPastEditor(id) and pressedHeld(id) are true during ImGui frame
// `frame` (the command palette runs a command that has no menu item this way).
void inject(const char* id, int frame, bool overDialogs = false);  // overDialogs: also while a text field or a dialog has the keys
bool injectedOverDialogs();   // such a command counts in this frame
// The window that ran it says so: a command of these ids is then done, and no window drawn later in the frame runs it again.
void injectedDone(std::initializer_list<const char*> ids);
void onlyInjected(bool on);   // while on, pressed() answers for that command alone, never for a real key
// K-534 D1b (dev, GRIDLINE_DEV_KEYPOLL): "keypoll dump" prints the injected commands some code asked
// for on their frame since the last "keypoll clear".
void devKeyPoll(const std::vector<std::string>& args);

// Shortcut editor: while capturing, pressed() is always false and
// captureChord() reports the first non-modifier key pressed with the held
// modifiers. The editor calls setCapturing(true) every frame it shows the
// capture; it lapses by itself one frame after the editor stops drawing.
void setCapturing(bool on);
bool capturing();
bool captureChord(Chord* out);

}  // namespace gl::keys
