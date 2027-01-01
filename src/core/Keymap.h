// Gridline - command / shortcut registry (ST-0x, "manage shortcuts").
//
// Every keyboard command of the app is one entry here: a stable id, the
// context it acts in (the whole app, or one editor window), an English label
// and its default chords (FL Studio's default map). The user's changes are
// stored as overrides only, as a small JSON object in the settings
// ("keys.bindings"), so new defaults reach users who never touched a key.
//
// Contexts: a command bound in an editor context wins over a global command
// with the same chord while that editor has focus (the global one is
// "shadowed" there). Two commands of the same context on one chord are a
// conflict; the shortcut editor refuses to create one silently.
//
// The core knows keys by its own names (Key); the app maps them to ImGui keys
// (app/Keys.cpp). Nothing here depends on the UI library.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace gl::keys {

enum class Key : uint8_t {
  None,
  A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
  D0, D1, D2, D3, D4, D5, D6, D7, D8, D9,
  F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
  Space, Enter, Escape, Tab, Backspace, Insert, Delete, Home, End, PageUp, PageDown,
  Up, Down, Left, Right,
  NumAdd, NumSubtract, NumMultiply, NumDivide, NumEnter,
  Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
  Minus, Equal, Comma, Period, Slash, Semicolon, Apostrophe, LeftBracket, RightBracket, Backslash, Grave,
  Count
};

const char* keyName(Key k);       // "S", "F4", "PgUp", "Num +", ...
Key keyFromName(const std::string& name);  // case-insensitive; Key::None if unknown

// kCmd (K-79): the macOS Command key. Every shortcut set folds it into kCtrl
// (K-534: the set that told the two apart went with Smooth).
enum Mod : uint8_t { kCtrl = 1, kShift = 2, kAlt = 4, kCmd = 8 };

struct Chord {
  Key key = Key::None;
  uint8_t mods = 0;
  bool valid() const { return key != Key::None; }
  bool operator==(const Chord& o) const { return key == o.key && mods == o.mods; }
  bool operator!=(const Chord& o) const { return !(*this == o); }
  bool operator<(const Chord& o) const { return key != o.key ? key < o.key : mods < o.mods; }
};

// K-175: a chord the typing keyboard plays while it is on (a letter, digit or punctuation key, or
// keypad + - * /, with no Ctrl, Cmd or Alt): its command waits until the typing keyboard is off, so
// one key press does one thing.
bool playsOnTypingKeyboard(const Chord& c);

// "Ctrl+Alt+Shift+S" (modifier order Ctrl, Cmd, Alt, Shift). Empty for an invalid chord.
std::string format(const Chord& c);
// Accepts any modifier order and case ("shift+ctrl+s", "Ctrl+Num +"). Invalid -> Key::None.
Chord parse(const std::string& text);

// Waveform (K-248): the views that edit a sample's waveform (the audio clip editor, the sampler, Kerf, pads, Loupe).
// Notes (c080): the Notes page editor while it has the keyboard (app/NoteEdit; keys::pressedInText).
// Sounds (K-612): a list of sounds (the Browser, the file dialog), on a sound's row.
enum class Context : uint8_t { Global, Playlist, PianoRoll, ChannelRack, Mixer, Automation, Stage, Waveform, Notes, Sounds, Count };
const char* contextName(Context c);  // English, for the shortcut editor ("Piano roll", ...)

struct Command {
  const char* id;        // stable, persisted: "file.save", "piano.toolDraw"
  Context context;
  const char* label;     // English description (translatable)
  std::vector<Chord> defaults;
  bool repeat = false;   // fires again while the key is held (arrows, moves)
};

// The default command table (FL's default shortcuts), in display order.
const std::vector<Command>& commands();
const Command* findCommand(const std::string& id);
// K-563: the longer English name a command had before ("" when it was not renamed): searches still find it by those
// words. `id`: "playlist.fades" or a palette row's "cmd:playlist.fades" or "set:<page>/<name>" (a setting).
const char* formerName(const std::string& id);

// K-79: shortcut sets. Studio is the table above; the others start from it
// with their own rows replaced, and a Studio chord another command of the set
// claims (in its context, or globally) is dropped from the command that had
// it. separateCmd: unused since K-534 (every set folds Command into Ctrl).
enum class Profile : uint8_t { Studio, Tracker, Count };
const char* profileId(Profile p);  // "studio" | "tracker"
Profile profileFromId(const std::string& id);  // unknown = Studio (K-534: so are Clips' and Smooth's "live", "logic")
// Default chords of every command in a set (ids of commands(), all present).
const std::map<std::string, std::vector<Chord>>& profileDefaults(Profile p, bool separateCmd);

class Keymap {
 public:
  // The shortcut set the defaults come from. Overrides are per set: load()
  // the set's own overrides after switching. Bumps version().
  void setProfile(Profile p, bool separateCmd = false);
  Profile profile() const { return profile_; }
  // Default chords of a command in the current set (empty for unknown ids).
  const std::vector<Chord>& defaults(const std::string& id) const;

  // Current chords of a command (overrides, else defaults). Empty for unknown ids.
  const std::vector<Chord>& bindings(const std::string& id) const;
  // Replaces the chords of one command (empty = unbound). False for unknown ids.
  bool set(const std::string& id, std::vector<Chord> chords);
  void reset(const std::string& id);
  void resetAll();
  bool customized(const std::string& id) const;
  bool anyCustomized() const { return !overrides_.empty(); }

  // Commands of exactly this context bound to the chord.
  std::vector<const Command*> lookup(Context ctx, const Chord& c) const;
  // Commands that would clash with binding `chord` to `id`: same context, other id.
  std::vector<const Command*> conflicts(const std::string& id, const Chord& chord) const;
  // Commands that overlap across the global / editor boundary (informational:
  // the editor binding wins while that editor has focus).
  std::vector<const Command*> shadows(const std::string& id, const Chord& chord) const;
  // Every same-context clash in the whole map, as "idA|idB|chord" strings.
  std::vector<std::string> allConflicts() const;
  // Binds `chord` to `id` (replaceAll: as its only chord, else added to the
  // existing ones) and removes it from every conflicting command of the same
  // context. Returns the ids that lost the chord.
  std::vector<std::string> assign(const std::string& id, const Chord& chord, bool replaceAll = true);

  // Overrides only, as a JSON object {"id": ["Ctrl+S", ...], ...}.
  std::string serialize() const;
  // Missing / empty text = defaults. Unknown ids and unparsable chords are dropped.
  bool load(const std::string& json, std::string* err = nullptr);

  // Increases on every change (the app caches menu labels per version).
  uint32_t version() const { return version_; }

 private:
  std::map<std::string, std::vector<Chord>> overrides_;
  Profile profile_ = Profile::Studio;
  const std::map<std::string, std::vector<Chord>>* profileDefaults_ = nullptr;  // null = Studio
  uint32_t version_ = 1;
};

// The app's keymap.
Keymap& keymap();

// K-112: the macOS menu bar's own key equivalents (AppKit runs them before the app sees the key).
// A key equivalent is given only when no command of the keymap's set (its overrides included) is
// bound to that chord, Command read as the set reads it (kCmd where the set tells it apart, else
// Ctrl, which Command is folded into): the app's keys always win, so Command+H stops all sound in
// a set that binds it there, and Hide then has no key.
struct SystemMenuKey {
  const char* item;  // "hide" (Hide Gridline: Command+H), "hideOthers" (Command+Alt+H)
  Chord chord;       // as the keymap reads it
};
std::vector<SystemMenuKey> systemMenuKeys(const Keymap& km);

// Mouse gesture modifiers (Q-4): the modifier keys that switch what a mouse
// drag does (FL's defaults), kept in this table next to the keyboard commands
// so every modifier of the app is named in one place.
struct MouseModifier {
  const char* id;     // stable: "piano.laneDefaultDrag"
  Context context;
  const char* label;  // English description (translatable)
  uint8_t mods;       // Mod bits
};
const std::vector<MouseModifier>& mouseModifiers();
// Modifier bits of a gesture modifier (0 for unknown ids).
uint8_t mouseModifier(const std::string& id);

}  // namespace gl::keys
