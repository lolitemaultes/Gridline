// Gridline - K-583: a parameter that changed its name, for assistants (on a real MCP session):
//   - set_parameter and get_parameters take its present name and the name it had before, in any case;
//   - the same value moves for both, and get_parameters answers with the present name;
//   - a present name wins over another parameter's old one; an unknown name is still refused.
#include <cmath>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/Mcp.h"
#include "core/ParamRenames.h"
#include "core/PluginInfo.h"
#include "core/ProjectScript.h"
#include "fixtures/TestSong.h"

using namespace gl;
using namespace gl::mcp;

namespace {
Json parseJ(const std::string& s) {
  Json j;
  parse(s, j);
  return j;
}
struct Fixture {
  Document doc;
  script::SimpleProjectHost host{doc};
  Environment env{doc, host};
  Session session{env};
  double clock = 100.0;
  int nextId = 1;
  Fixture() {
    Song s = makeTestSong();
    s.channels[0].plugin = defaultPluginState("gl.plasma");
    doc.reset(std::move(s));
    env.now = [this] { return clock += 0.5; };
    rpc("initialize", jobj({{"protocolVersion", jstr("2025-06-18")}, {"clientInfo", jobj({{"name", jstr("k583")}})}}));
    session.handle(R"({"jsonrpc":"2.0","method":"notifications/initialized"})");
  }
  Json rpc(const std::string& method, Json params) {
    return parseJ(session.handle(dump(jobj({{"jsonrpc", jstr("2.0")}, {"id", jnum(nextId++)}, {"method", jstr(method)}, {"params", params}}))));
  }
  Json call(const std::string& tool, Json args) {
    const Json r = rpc("tools/call", jobj({{"name", jstr(tool)}, {"arguments", std::move(args)}}));
    const Json* res = r.find("result");
    return res ? *res : r;
  }
};
bool isError(const Json& r) { return (r.find("isError") && r.find("isError")->boolean) || r.find("error"); }
int indexOf(const PluginInfo& p, const std::string& name) {
  for (size_t i = 0; i < p.params.size(); ++i)
    if (p.params[i].name == name) return static_cast<int>(i);
  return -1;
}
}  // namespace

int main() {
  Fixture f;
  const PluginInfo* info = findPlugin("gl.plasma");
  const struct { const char* now; const char* old; int index; } names[] = {
      {"Filter 1 Stereo", "Filter 1 Pan", 373}, {"Filter 2 Stereo", "filter_2_pan", 385},
      {"Filter 1 Balance", "Filter 1 Filter Balance", 412}, {"Filter 2 Balance", "filter2FilterBalance", 416}};
  float want = 0.1f;
  for (const auto& n : names) {
    expect(indexOf(*info, n.now) == n.index, (std::string(n.now) + " is the parameter it was").c_str());
    for (const char* by : {n.now, n.old}) {
      want += 0.05f;
      const Json r = f.call("set_parameter", jobj({{"channel", jnum(1)}, {"param", jstr(by)}, {"value", jnum(static_cast<double>(want))}}));
      expect(!isError(r) && std::fabs(f.doc.song().channels[0].plugin.params[static_cast<size_t>(n.index)] - want) < 1e-4f,
             (std::string("set_parameter by \"") + by + "\"").c_str());
      const Json g = f.call("get_parameters", jobj({{"channel", jnum(1)}, {"query", jstr(by)}}));
      const Json* data = g.find("structuredContent");
      const Json* ps = data ? data->find("params") : nullptr;
      expect(ps && ps->array.size() == 1 && ps->array[0].text("name") == n.now, (std::string("get_parameters by \"") + by + "\"").c_str());
    }
  }
  const Json bad = f.call("set_parameter", jobj({{"channel", jnum(1)}, {"param", jstr("Filter 3 Pan")}, {"value", jnum(0.5)}}));
  expect(isError(bad), "an unknown name is still refused");
#ifndef K583_OLD_LIBRARY
  // the order: a present name first, whatever it was before elsewhere
  expect(paramNamed("gl.plasma", {"Filter 1 Stereo", "Filter 1 Pan"}, "filter 1 pan") == 1, "a present name wins over an old one");
  expect(paramNamed("gl.plasma", {"Osc A Pan", "Filter 1 Stereo"}, "Filter 1 Pan") == 1, "else the old name finds it");
  expect(paramNamed("gl.synth", {"Filter 1 Stereo"}, "Filter 1 Pan") == -1, "another plugin's old name finds nothing");
  for (const auto& n : names) {
    const char* now = renamedParam("gl.plasma", n.old);
    expect(now && std::string(now) == n.now, (std::string(n.old) + " leads to a name Plasma has").c_str());
  }
#endif
  return finish();
}
