// Gridline - K-541 Furrow (gl.furrow): an assistant reaches all of it, with no window open. A real MCP session on a
// song with Furrow on the master:
//   - get_parameters lists every setting, with its range or its choices;
//   - set_parameter sets every one of them, to both ends, each time as one undo step;
//   - a value out of range is held to it, an unknown name is refused, and one undo takes the last change back;
//   - modulate links a source to Focus and unmodulate takes it off (Furrow's own four LFOs are linked in its window).
#include <algorithm>
#include <cmath>
#include <string>
#include "../Check.h"
#include "core/Document.h"
#include "core/Mcp.h"
#include "core/PluginInfo.h"
#include "core/ProjectScript.h"
#include "../fixtures/TestSong.h"

using namespace gl;
using namespace gl::mcp;

namespace {

Json parsed(const std::string& s) {
  Json j;
  parse(s, j);
  return j;
}

struct Fixture {
  Document doc;
  script::SimpleProjectHost host{doc};
  Environment env{doc, host};
  Session session{env};
  int id = 1;
  static constexpr size_t kSlot = 6;

  Fixture() {
    Song s = makeTestSong();
    auto& slots = s.mixer[0].slots;
    if (slots.size() <= kSlot) slots.resize(kSlot + 1);
    slots[kSlot].plugin = PluginState{};
    slots[kSlot].plugin.type = "gl.furrow";
    normalizePluginState(slots[kSlot].plugin);
    doc.reset(std::move(s));
    env.limiter = RateLimiter(1e6, 1e6);  // (hundreds of calls in a row, which it is there to slow down)
    rpc("initialize", jobj({{"protocolVersion", jstr("2025-06-18")}, {"clientInfo", jobj({{"name", jstr("furrow")}})}}));
  }
  Json rpc(const std::string& method, Json params) {
    return parsed(session.handle(dump(jobj({{"jsonrpc", jstr("2.0")}, {"id", jnum(id++)}, {"method", jstr(method)}, {"params", std::move(params)}}))));
  }
  // The tool's answer; `ok` false when it refused.
  Json call(const std::string& tool, Json args, bool& ok) {
    args.object["mixer"] = jnum(0), args.object["slot"] = jnum(static_cast<double>(kSlot + 1));
    const Json r = rpc("tools/call", jobj({{"name", jstr(tool)}, {"arguments", std::move(args)}}));
    const Json* res = r.find("result");
    ok = res && !(res->find("isError") && res->find("isError")->boolean);
    const Json* s = res ? res->find("structuredContent") : nullptr;
    return s ? *s : Json();
  }
  float value(size_t k) const { return doc.song().mixer[0].slots[kSlot].plugin.params[k]; }
};

}  // namespace

int main() {
  Fixture f;
  const PluginInfo* info = findPlugin("gl.furrow");
  expect(info && f.doc.song().mixer[0].slots[Fixture::kSlot].plugin.params.size() == info->params.size(), "Furrow is on the master");
  if (!info) return finish();
  bool ok = false;

  const Json list = f.call("get_parameters", jobj({{"limit", jnum(2000)}}), ok);
  const Json* listed = list.find("params");
  size_t found = 0, ranged = 0;
  for (const ParamDesc& d : info->params)
    if (listed)
      for (const Json& p : listed->array)
        if (p.text("name") == d.name || p.text("param") == d.name) {
          ++found;
          const Json* c = p.find("choices");
          if (d.kind == ParamKind::Choice ? c && c->array.size() == d.choices.size() : p.find("min") && p.find("max")) ++ranged;
          break;
        }
  std::printf("# get_parameters: %zu of %zu settings, %zu with range or choices\n", found, info->params.size(), ranged);
  expect(ok && found == info->params.size(), "get_parameters lists every setting");
  expect(ranged == found, "... each with its range or its choices");

  // Every setting to its one end and to the other, by the number the list gives it (a name can be the slot's too: "Mix").
  size_t set = 0, changes = 0, undone = 0;
  std::string wrong;
  for (size_t k = 0; k < info->params.size(); ++k) {
    const ParamDesc& d = info->params[k];
    const double lo = d.kind == ParamKind::Continuous ? static_cast<double>(d.min) : 0;
    const double hi = d.kind == ParamKind::Choice ? static_cast<double>(d.choices.size() - 1) : d.kind == ParamKind::Toggle ? 1 : static_cast<double>(d.max);
    bool good = true;
    for (const double v : {hi, lo}) {
      const float was = f.value(k);
      f.call("set_parameter", jobj({{"param", jstr(std::to_string(k + 1))}, {"value", jnum(v)}}), ok);
      const float now = f.value(k);
      good = good && ok && std::fabs(static_cast<double>(now) - v) <= 1e-4 * std::max(1.0, std::fabs(v));
      if (now == was) continue;
      ++changes;
      f.doc.undo();
      const bool back = f.value(k) == was;
      f.doc.redo();
      if (back && f.value(k) == now) ++undone;
      else wrong += " " + d.name + " (undo)";
    }
    if (good) ++set;
    else wrong += " " + d.name;
  }
  std::printf("# set_parameter: %zu of %zu settings, %zu of %zu changes undone in one step, wrong:%s\n", set, info->params.size(), undone, changes, wrong.empty() ? " none" : wrong.c_str());
  expect(set == info->params.size(), "set_parameter sets every setting, to both ends");
  expect(changes > info->params.size() && undone == changes, "... each change is one undo step");

  size_t focus = 0;
  while (focus < info->params.size() && info->params[focus].name != "Focus") ++focus;
  f.call("set_parameter", jobj({{"param", jstr("Focus")}, {"value", jnum(440)}}), ok);
  const float at = f.value(focus);
  f.call("set_parameter", jobj({{"param", jstr("Focus")}, {"value", jnum(1e9)}}), ok);
  const float held = f.value(focus);
  expect(!ok || held == info->params[focus].max, "a value out of range is held to it or refused");
  if (held != at) f.doc.undo();
  expect(std::fabs(at - 440.f) < 0.01f && f.value(focus) == at, "one undo takes it back");
  const size_t before = f.doc.history().position();
  f.call("set_parameter", jobj({{"param", jstr("Furrow has no such knob")}, {"value", jnum(1)}}), ok);
  expect(!ok && f.doc.history().position() == before, "an unknown name is refused and leaves no undo step");

  const auto movers = [&] { return f.doc.song().modLinks.size(); };
  const size_t none = movers();
  f.call("modulate", jobj({{"source", jstr("new lfo")}, {"param", jstr("Focus")}, {"amount", jnum(0.3)}}), ok);
  expect(ok && movers() == none + 1, "modulate: an LFO of the project moves Focus");
  f.call("unmodulate", jobj({{"param", jstr("Focus")}}), ok);
  expect(ok && movers() == none, "unmodulate takes it off");
  return finish();
}
