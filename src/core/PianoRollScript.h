// Gridline — piano roll scripts (SC-04): Lua scripts that read and rewrite the
// notes of the piano roll's target (current pattern, selected channel), with a
// declarative parameter form the piano roll shows as a tool window (knobs,
// combos, check boxes, text fields; live preview, Accept / Cancel, one undo
// step).
//
// Script layout (Gridline's own API):
//
//   -- name: Euclidean rhythm
//   -- category: Rhythm
//   -- description: Spreads hits evenly over a number of steps.
//   function form(f)
//     f:knobInt("Hits", 5, 1, 32, "How many notes")
//     f:combo("Grid", {"1/16", "1/8"}, 1)
//     f:check("Replace notes", true)
//   end
//   function apply(score, p)            -- p["Hits"], p["Grid"] (1-based), …
//     for i, n in score:notes() do n.velocity = 90 end
//     score:add{time = 0, length = score.ppq, pitch = 60}
//   end
//
// Notes are Lua tables {time, length, pitch, velocity 0..127, pan -64..64,
// fine (cents), release, modx, mody 0..255, color 0..15, slide, porta, muted,
// selected}, plus what a note has beside them (step, bend, pressure, timbre, vib,
// program, group, tracker, frac, endFrac: docs/scripting.md); score:get(i) returns the live table (1-based). A script without
// `apply` does its work at the top level. Every run starts a fresh VM, and
// math.random is seeded with score.seed, so a run is deterministic.
#pragma once
#include <string>
#include <utility>
#include <vector>
#include "Script.h"
#include "Song.h"

namespace gl::script {

// ------------------------------------------------------------------ forms ----
enum class FormKind { Knob, KnobInt, Combo, Check, Text };
struct FormParam {
  FormKind kind = FormKind::Knob;
  std::string name, hint, group;
  double value = 0;      // Knob / KnobInt; Combo: 1-based item index; Check: 0 / 1
  double min = 0, max = 1;
  double def = 0;                  // Knob / KnobInt: the script's own value (Reset)
  std::vector<std::string> items;  // Combo
  std::string text;                // Text
  bool operator==(const FormParam& o) const {
    return kind == o.kind && name == o.name && hint == o.hint && group == o.group && value == o.value && min == o.min &&
           max == o.max && def == o.def && items == o.items && text == o.text;
  }
};
struct Form {
  std::string description;
  std::vector<FormParam> params;
  int find(const std::string& name) const;
};

// Shared by every script kind with a form (piano roll, project, audio editor):
// formPrelude() defines _gl_newForm and the Form methods in Lua; buildForm
// calls the script's form(f) (if any) in protected mode and reads the controls;
// pushFormValues pushes the parameter table apply() receives.
const char* formPrelude();
bool readForm(lua_State* L, int idx, Form& out, std::string* err);
bool buildForm(Vm& vm, Form& out, std::string* err);
void pushFormValues(lua_State* L, const Form& form, const std::vector<FormParam>& values);
// Note tables (see the note layout above). readNote clamps fields to their
// ranges and fails on non-numbers.
void pushNote(lua_State* L, const Note& n, bool selected);
bool readNote(lua_State* L, int t, Note& n, bool& selected, std::string* err);

// ------------------------------------------------------------- run context ----
struct PianoRollContext {
  std::vector<Note> notes;
  std::vector<bool> sel;  // same size as notes (empty = nothing selected)
  std::vector<Marker> markers;
  int ppq = kDefaultPpq;
  int tsNum = 4, tsDen = 4;
  Tick length = 0;        // pattern length in ticks
  int root = 0;           // 0..11
  int scale = 0;          // tools::scales() index (0 = none)
  Tick selStart = 0, selEnd = 0;  // time selection (selEnd <= selStart: none)
  uint32_t seed = 1;
  std::string channel, pattern;
};

struct PianoRollResult {
  bool ok = false;
  std::string error;
  std::vector<Note> notes;  // sorted by start, pitch (sel follows)
  std::vector<bool> sel;
  std::vector<Marker> markers;
  bool markersChanged = false;
  bool limitHit = false;  // stopped by the instruction / time limit (J-40)
  std::vector<std::string> log;
};

// ------------------------------------------------- live preview (J-40) ----
// While a form control is being dragged, the tool window re-runs the script
// with a small budget so the UI keeps its frame rate; the full limits are used
// when the control is released, for discrete edits and on Accept.
constexpr double kPreviewSeconds = 0.04;
constexpr uint64_t kPreviewInstructions = 2'000'000;
Limits previewLimits(const Limits& full);

// Decides when the tool window runs the script. Times are seconds on any
// monotonic clock. Rapid changes during a drag are coalesced: a preview runs
// once the newest change is kSettle old, or kMaxWait after the previous run
// while changes keep coming.
class PreviewScheduler {
 public:
  static constexpr double kSettle = 0.04;
  static constexpr double kMaxWait = 0.15;
  enum class Run { None, Preview, Full };

  // The form values changed; `dragging` = a control is still held.
  void changed(double now, bool dragging);
  // The held control was released.
  void released();
  // The run to do now (the caller then reports it with ran()).
  Run poll(double now);
  // Reports a finished run. A complete preview is the full result (runs are
  // deterministic), so it needs no full run later.
  void ran(Run kind, double now, bool limitHit);
  // Accept must run the script with the full limits first.
  bool needsFull() const { return pending_ != Pending::None || partial_; }
  // The last preview hit its budget: the window shows the last good result.
  bool tooSlow() const { return partial_; }
  bool dragging() const { return dragging_; }

 private:
  enum class Pending { None, Preview, Full };
  Pending pending_ = Pending::Full;  // the first run uses the full limits
  bool dragging_ = false;
  bool partial_ = false;  // the shown result is older than the values (preview over budget)
  double changedAt_ = 0, lastRunAt_ = -1e9;
};

// ------------------------------------------------------------- script list ----
struct ScriptInfo {
  std::string path, id, name, category, description, author;
  bool user = false;  // from the user folder
};
// *.lua files of each folder (non-recursive), sorted by category then name.
// A later folder's script with the same id (file stem) replaces an earlier one.
std::vector<ScriptInfo> scanScripts(const std::vector<std::pair<std::string, bool>>& dirs);

class PianoRollScript {
 public:
  static constexpr size_t kMaxNotes = 200000;

  bool loadFile(const std::string& path, std::string* err = nullptr);
  // Parses the header and builds the form (runs the script once on an empty score).
  bool loadSource(const std::string& source, const std::string& name, std::string* err = nullptr);

  const std::string& name() const { return name_; }
  const Header& header() const { return header_; }
  const Form& form() const { return form_; }
  const std::string& path() const { return path_; }
  bool loaded() const { return !source_.empty(); }

  // Runs the script on `ctx` with the form values `values` (defaults when empty).
  // `fileRoot` = folder for the files API ("" = none, read-only).
  PianoRollResult run(const PianoRollContext& ctx, const std::vector<FormParam>& values = {}, const Limits& limits = {},
                      const std::string& fileRoot = "") const;

 private:
  void readBack(lua_State* L, PianoRollResult& r) const;  // notes + markers from `score` (run protected)
  std::string source_, name_, path_;
  Header header_;
  Form form_;
};

}  // namespace gl::script
