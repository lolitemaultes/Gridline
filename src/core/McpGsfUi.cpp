// Gridline - MCP tools for GSF G7 (K-530): the controls on screen by their GSF path.
//   - ui_controls: lists the GSF controls the app drew in its last frame (choice segments, [Off | On] pairs, power
//     switches, knobs, state lamps) under a path prefix: path, kind, name, value, its text and, for choices, the
//     options. Read-only.
//   - ui_set: sets one by path (a number, true / false, or a choice's option by its label), as the user's click or
//     drag would. A control bound to a project parameter changes it as one undo step (and is proposed at the Propose
//     level, like any edit); one bound to UI state (a view option) changes the view only, so it is refused while
//     changes are proposed. A lamp is a read-out and is refused.
// The controls live in the running app's frame (AppBridge::ui); the headless server says so.
#include "McpInternal.h"

namespace gl::mcp::detail {

namespace {

const char* kUiNeedsApp = "the controls on screen live in the running Gridline app: connect to the running app (Settings > Integrations)";

ToolResult tUiControls(Environment& env, const Json& a) {
  if (!env.app.ui) return fail(kUiNeedsApp);
  std::string err;
  Json r = env.app.ui("list", a, err);
  if (!err.empty()) return fail(err);
  const Json* c = r.find("controls");
  const size_t n = c && c->is(Json::Type::Array) ? c->array.size() : 0;
  return ok(std::move(r), n == 1 ? "1 control" : std::to_string(n) + " controls");
}

ToolResult tUiSet(Environment& env, const Json& a) {
  if (!env.app.ui) return fail(kUiNeedsApp);
  Json args = a;
  if (env.propose) args.object["proposing"] = jbool(true);  // the app refuses view-only controls then
  std::string err;
  Json r = env.app.ui("set", args, err);
  if (!err.empty()) return fail(err);
  ToolResult t = ok(r, a.text("path") + " = " + r.text("text"));
  if (const Json* v = r.find("view"); v && v->is(Json::Type::Bool) && v->boolean) t.changed = true;  // a view change (no undo step)
  return t;
}

}  // namespace

void addGsfUiTools(std::vector<Tool>& v) {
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
  add("ui_controls", "controls on screen",
      "Lists the controls Gridline drew in its last frame that are bound to a value (choices, on/off pairs, power switches, knobs, "
      "state lamps), by their GSF path (as help and the crash log name them), with the value, its text and a choice's options. "
      "path narrows to controls under that path (\"gsfDemo\"). Controls are named while an assistant asks: when none were named "
      "in the last frame, the call says so and naming is on for the next few seconds, so call again. A part's commands are "
      "run_command ids gsf:<path>. Example: {\"path\": \"gsfDemo\"}",
      objSchema({{"path", strP("Only controls under this GSF path", 512)}, {"limit", intP("Most rows (default 100)", 1, 1000)}}), true, tUiControls);
  add("ui_set", "set a control on screen",
      "Sets one control from ui_controls by its path, as the user's click or drag would: value (a number in the control's range, "
      "or true / false for an on/off), or option (a choice's option, by its label as ui_controls lists it). A control bound to a "
      "project parameter changes it as one undo step; one bound to the view changes the view only (refused while changes are "
      "proposed). Lamps are read-outs. Example: {\"path\": \"gsfDemo/wave\", \"option\": \"Saw\"}",
      objSchema({{"path", strP("GSF path of the control (from ui_controls)", 512)},
                 {"value", jobj({{"type", jarr({jstr("number"), jstr("boolean")})}, {"description", jstr("New value (number, or true / false)")}})},
                 {"option", strP("A choice's option label", 256)}},
                {"path"}),
      false, tUiSet);
}

}  // namespace gl::mcp::detail
