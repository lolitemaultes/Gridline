// Gridline - MCP tools for K-479 P6b, Capture what I just played (the app's played log): capture_played,
// capture_state, capture_use_tempo, capture_forget.
//
// The played log is the user's own: it lives in the running app (never in the project, never sent), so the tools
// work through AppBridge::capture and say so when headless. Reading returns what the popover shows (counts, the
// time range, the guessed tempo, the channels and inputs): never the notes or events themselves.
//   - capture_played: a capture as the popover's Capture makes it (take, quantise_starts, include_undone): a Document
//     edit, one undo step "AI: ...", proposed at the Propose level like any edit.
//   - capture_use_tempo: "Use N BPM for the song" after a capture played while stopped (one undo step).
//   - capture_forget: empties the log. Not an undo step (nothing to take back): refused while changes are off, and at
//     the Propose level it is the user's to confirm in the app.
//   - capture_state: reads; with listen / keep_minutes it changes the user's own settings (edits must be on, not at
//     the Propose level). Listening is switched on only by the user (as the score logger's switch): an assistant may
//     switch it off.
#include "McpInternal.h"

namespace gl::mcp::detail {

namespace {

const char* kCaptureNeedsApp =
    "the played log lives in the running Gridline app: connect to the running app (Settings > Integrations) instead of the headless server";

ToolResult call(Environment& env, const char* action, const Json& args, const std::string& summary) {
  if (!env.app.capture) return fail(kCaptureNeedsApp);
  std::string err;
  Json r = env.app.capture(action, args, err);
  if (!err.empty()) return fail(err);
  return ok(std::move(r), summary);
}

ToolResult tCapturePlayed(Environment& env, const Json& a) {
  if (!env.app.capture) return fail(kCaptureNeedsApp);
  std::string err;
  Json args = a;
  if (env.propose) args.object["proposing"] = jbool(true);  // the app then says nothing of it and keeps its pattern: nothing is captured yet
  Json r = env.app.capture("capture", args, err);
  if (!err.empty()) return fail(err);
  const int n = static_cast<int>(r.num("notes", 0));
  ToolResult t = ok(r, n == 1 ? "captured 1 note" : "captured " + std::to_string(n) + " notes");
  t.changed = n > 0;
  return t;
}

ToolResult tCaptureState(Environment& env, const Json& a) {
  const bool sets = a.find("listen") || a.find("keep_minutes");
  if (sets) {
    if (!env.allowEdits) return fail(env.editsOffMessage);
    if (env.propose) return fail("Settings are not changed while changes are proposed: ask the user to choose \"Allow changes\" in the AI assistant panel.");
    if (const Json* l = a.find("listen"); l && l->is(Json::Type::Bool) && l->boolean)
      return fail("Listening to what the user plays is the user's to switch on (Capture's options in the app): an assistant may only switch it off");
  }
  ToolResult t = call(env, "state", a, "capture state");
  if (sets && t.error.empty()) {
    t.changed = true;
    if (env.app.settingsChanged) env.app.settingsChanged();
  }
  return t;
}

ToolResult tCaptureUseTempo(Environment& env, const Json& a) {
  ToolResult t = call(env, "use_tempo", a, "song tempo set from the playing");
  t.changed = t.error.empty();
  return t;
}

ToolResult tCaptureForget(Environment& env, const Json& a) {
  if (env.propose) return fail("Forgetting what the user played cannot be taken back: the user confirms it in the app (Capture's options, \"Forget what I played\").");
  return call(env, "forget", a, "the played log emptied");
}

}  // namespace

void addCaptureTools(std::vector<Tool>& v) {
  auto add = [&](const char* name, const char* title, const std::string& desc, Json schema, bool readOnly,
                 std::function<ToolResult(Environment&, const Json&)> fn) -> Tool& {
    Tool t;
    t.name = name;
    t.title = title;
    t.description = desc;
    t.inputSchema = std::move(schema);
    t.readOnly = readOnly;
    t.run = std::move(fn);
    v.push_back(std::move(t));
    return v.back();
  };
  add("capture_played", "capture what was played",
      "Turns what the user just played on their MIDI keyboard (or Gridline's keys) into notes, as Capture what I just played does: "
      "where it was heard while the transport played, or from bar 1 when it stood still. take: phrase (default: the last phrase), "
      "bars (with bars 4, 8 or 16: the last bars), all (everything kept). quantise_starts snaps note starts to the piano roll's snap. "
      "include_undone also takes the notes of a recording the user undid. One undo step. Example: {\"take\": \"bars\", \"bars\": 8}",
      objSchema({{"take", enumP("phrase (default), bars or all", {"phrase", "bars", "all"})},
                 {"bars", intP("With take bars: 4, 8 or 16", 4, 16)},
                 {"quantise_starts", boolP("Snap note starts to the piano roll's snap")},
                 {"include_undone", boolP("Also the notes of a recording the user undid")}}),
      false, tCapturePlayed);
  add("capture_state", "what was played (counts)",
      "What Capture would take now: how many notes are new (not captured yet) and kept, over what time, from which inputs and "
      "channels, and the tempo they were played at when played while stopped; whether listening is on and how many minutes are kept. "
      "Never the notes themselves. listen false switches listening off (only the user switches it on); keep_minutes (2, 5, 10, 20, "
      "30 or 60) sets how long it is kept. Example: {}",
      objSchema({{"listen", boolP("false: stop listening (switching it on is the user's)")},
                 {"keep_minutes", intP("Minutes kept: 2, 5, 10, 20, 30 or 60", 2, 60)}}),
      true, tCaptureState)
      .checksEdits = true;
  add("capture_use_tempo", "use the tempo played",
      "Sets the song's tempo to the tempo the user played at, after a capture of notes played while the transport stood still (as "
      "the popover's Use N BPM). One undo step. Example: {}",
      objSchema({}), false, tCaptureUseTempo);
  add("capture_forget", "forget what was played",
      "Empties the log of what the user played (as Forget what I played). It cannot be undone: refused while changes are proposed "
      "(the user confirms it in the app). Example: {}",
      objSchema({}), false, tCaptureForget)
      .grouped = false;
  v.back().destructive = true;
}

}  // namespace gl::mcp::detail
