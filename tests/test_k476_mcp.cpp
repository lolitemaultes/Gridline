// Gridline - K-476 M5: modulation for assistants (McpModulate.cpp), on a real MCP session over the test song:
//   - modulate and unmodulate are listed and described;
//   - modulate {source: "new lfo" | "new envelope" | ..., target, amount}: a new board source linked around the
//     knob, in ONE undo step ("AI: ..."; undo takes back the source and its link together); an envelope made
//     for a channel's knob follows that channel's notes;
//   - modulate {source: "LFO 1" | "lfo/N" | "macro K of <channel>", ..., mode: "between"}: an existing source;
//     between = from the knob's value to value + amount;
//   - an LFO's own settings are a target (lfo: N, param: "depth");
//   - refusals use the board's own sentences (canLink): a loop, a source on its own settings, a song-wide
//     setting; nothing changes;
//   - a stepped target links with the warning the drop tooltip shows;
//   - get_parameters lists what moves a parameter ("modulatedBy": source, kind, depth, link);
//   - unmodulate removes one source's link or every link of a parameter (one undo step each).
#include <cmath>
#include <cstdio>
#include <string>
#include "Check.h"
#include "core/Document.h"
#include "core/Lfo.h"
#include "core/Mcp.h"
#include "core/ModLayer.h"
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
    doc.reset(makeTestSong());
    env.now = [this] { return clock += 0.5; };
    rpc("initialize", jobj({{"protocolVersion", jstr("2025-06-18")}, {"clientInfo", jobj({{"name", jstr("k476")}})}}));
    session.handle(R"({"jsonrpc":"2.0","method":"notifications/initialized"})");
  }
  Json rpc(const std::string& method, Json params = Json::makeObject()) {
    Json m = jobj({{"jsonrpc", jstr("2.0")}, {"id", jnum(nextId++)}, {"method", jstr(method)}, {"params", params}});
    return parseJ(session.handle(dump(m)));
  }
  Json call(const std::string& tool, Json args) {
    Json r = rpc("tools/call", jobj({{"name", jstr(tool)}, {"arguments", std::move(args)}}));
    if (const Json* res = r.find("result")) return *res;
    return r;
  }
  // A tool's own refusal (isError) or the schema's (a protocol error: an argument out of its range or choices).
  static bool isError(const Json& r) { return (r.find("isError") && r.find("isError")->boolean) || r.find("error"); }
  static Json data(const Json& r) {
    const Json* s = r.find("structuredContent");
    return s ? *s : Json();
  }
  static std::string text(const Json& r) {
    if (const Json* e = r.find("error")) return e->text("message");
    const Json* c = r.find("content");
    return c && !c->array.empty() ? c->array[0].text("text") : std::string();
  }
  // An edit that must succeed as exactly one undo step labelled "AI: ...".
  Json edit(const std::string& tool, Json args, const std::string& what) {
    const size_t before = doc.history().position();
    Json r = call(tool, std::move(args));
    const bool good = !isError(r) && r.find("content");
    if (!good) std::printf("# %s: %s\n", what.c_str(), text(r).c_str());
    expect(good, what.c_str());
    expect(doc.history().position() == before + 1 && doc.history().undoLabel().rfind("AI: ", 0) == 0, (what + ": one undo step labelled AI").c_str());
    return data(r);
  }
  // A call that must be refused with `sentence` in its text, changing nothing.
  void refused(const std::string& tool, Json args, const std::string& sentence, const std::string& what) {
    const size_t before = doc.history().position();
    const size_t links = doc.song().modLinks.size(), lfos = doc.song().lfos.size();
    Json r = call(tool, std::move(args));
    const std::string t = text(r);
    if (!isError(r) || t.find(sentence) == std::string::npos) std::printf("# %s: got \"%s\", want \"%s\"\n", what.c_str(), t.c_str(), sentence.c_str());
    expect(isError(r) && t.find(sentence) != std::string::npos, what.c_str());
    expect(doc.history().position() == before && doc.song().modLinks.size() == links && doc.song().lfos.size() == lfos, (what + ": nothing changed").c_str());
  }
  ObjectId channel(int n) const { return doc.song().channels[static_cast<size_t>(n - 1)].id; }
  ObjectId mixer(int n) const { return doc.song().mixer[static_cast<size_t>(n)].id; }
};

const ModLink* linkOf(const Song& s, ObjectId srcOwner, int slot, ParamId t) {
  for (const ModLink& l : s.modLinks)
    if (l.sourceOwner == srcOwner && l.sourceSlot == slot && l.owner == t.owner && l.index == t.index) return &l;
  return nullptr;
}
bool near(double a, double b) { return std::fabs(a - b) < 1e-4; }

void listed() {
  Fixture f;
  const Json r = f.rpc("tools/list");
  const Json* tools = r.find("result") ? r.find("result")->find("tools") : nullptr;
  int found = 0;
  for (size_t i = 0; tools && i < tools->array.size(); ++i) {
    const std::string n = tools->array[i].text("name");
    if ((n == "modulate" || n == "unmodulate") && tools->array[i].text("description").size() > 60) ++found;
  }
  expect(found == 2, "modulate and unmodulate are listed and described");
}

void modulate() {
  Fixture f;
  const ObjectId bass = f.channel(6);
  const ParamId cutoff = channelPluginParam(bass, pp::SynCutoff);
  // a new LFO around the Bass's cutoff: one step, undone as one
  Json d = f.edit("modulate", jobj({{"source", jstr("new lfo")}, {"channel", jnum(6)}, {"param", jstr("Cutoff")}, {"amount", jnum(0.3)}}),
                  "modulate: a new LFO on the Bass's cutoff");
  expect(f.doc.song().lfos.size() == 1, "the new LFO is on the board");
  const ObjectId lfo1 = f.doc.song().lfos.empty() ? kNoId : f.doc.song().lfos[0].id;
  const ModLink* l = linkOf(f.doc.song(), lfo1, kSongLfoSlot, cutoff);
  expect(l && l->mode == kModAround && near(l->amount, 0.3), "it moves the cutoff around its value by 0.3");
  expect(d.text("source") == "LFO 1" && !d.text("link").empty() && !d.text("depth").empty(), "the result names the source, the link and its depth");
  f.doc.undo();
  expect(f.doc.song().lfos.empty() && f.doc.song().modLinks.empty(), "one undo takes back the LFO and its link");
  f.doc.redo();
  // an existing LFO between two values, on a mixer track's pan
  const ParamId pan2 = mixerParam(f.mixer(2), MixerParam::Pan);
  f.edit("modulate", jobj({{"source", jstr("LFO 1")}, {"mixer", jnum(2)}, {"param", jstr("pan")}, {"amount", jnum(-0.25)}, {"mode", jstr("between")}}),
         "modulate: LFO 1 between two values on Insert 2's pan");
  l = linkOf(f.doc.song(), lfo1, kSongLfoSlot, pan2);
  expect(l && l->mode == kModAbsolute && near(l->min, 0.5) && near(l->max, 0.25), "between: from the pan's value (0.5) to 0.25");
  // a new envelope for the Bass's volume follows the Bass's notes
  f.edit("modulate", jobj({{"source", jstr("new envelope")}, {"channel", jnum(6)}, {"param", jstr("volume")}, {"amount", jnum(0.2)}}),
         "modulate: a new envelope on the Bass's volume");
  const SongLfo* env = f.doc.song().lfos.size() == 2 ? &f.doc.song().lfos[1] : nullptr;
  expect(env && env->kind == LfoKind::Envelope && env->noteChannel == bass, "the envelope follows the Bass's notes");
  // a macro of the Bass on its pan
  const ParamId bpan = channelParam(bass, ChannelParam::Pan);
  f.edit("modulate", jobj({{"source", jstr("macro 2 of Bass")}, {"channel", jnum(6)}, {"param", jstr("pan")}, {"amount", jnum(0.25)}}),
         "modulate: the Bass's Macro 2 on its pan");
  const ModLink* ml = nullptr;
  for (const ModLink& x : f.doc.song().modLinks)
    if (x.sourceOwner == bass && x.sourceSlot == kLayerMacroSlot && x.sourceOutput == 1 && x.owner == bpan.owner && x.index == bpan.index) ml = &x;
  expect(ml != nullptr, "the macro's link is there");
  // an LFO's own settings as a target: LFO 1 moves the envelope's depth (by number)
  const ObjectId envId = env ? env->id : kNoId;
  f.edit("modulate", jobj({{"source", jstr("lfo/1")}, {"lfo", jstr("2")}, {"param", jstr("depth")}, {"amount", jnum(0.5)}}),
         "modulate: LFO 1 on the envelope's depth");
  expect(linkOf(f.doc.song(), lfo1, kSongLfoSlot, lfo::lfoParam(envId, lfo::LfoParam::Depth)) != nullptr, "LFO 1 moves the envelope's depth");

  // refusals: the board's own sentences, nothing changed
  std::string loop;
  mod::canLink(f.doc.song(), mod::boardSource(f.doc.song(), envId), lfo::lfoParam(lfo1, lfo::LfoParam::Depth), &loop);
  expect(!loop.empty(), "(the board refuses the loop)");
  f.refused("modulate", jobj({{"source", jstr("lfo/2")}, {"lfo", jstr("1")}, {"param", jstr("depth")}}), loop, "a loop is refused with the board's sentence");
  f.refused("modulate", jobj({{"source", jstr("LFO 1")}, {"lfo", jstr("1")}, {"param", jstr("rate")}}), "A source cannot move its own settings.",
            "a source on its own settings is refused");
  f.refused("modulate", jobj({{"source", jstr("LFO 1")}, {"param", jstr("tempo")}}), "Song-wide settings are not modulated.", "a song-wide setting is refused");
  f.refused("modulate", jobj({{"source", jstr("new lfo")}, {"param", jstr("tempo")}}), "Song-wide settings are not modulated.",
            "a new source on a song-wide setting is refused (no source made)");
  f.refused("modulate", jobj({{"source", jstr("LFO 9")}, {"channel", jnum(6)}, {"param", jstr("pan")}}), "no source", "an unknown source is refused");
  f.refused("modulate", jobj({{"source", jstr("LFO 1")}, {"channel", jnum(6)}, {"param", jstr("pan")}, {"mode", jstr("sideways")}}), "mode",
            "an unknown mode is refused");

  // a stepped target: linked, with the drop tooltip's warning
  Json w = f.edit("modulate", jobj({{"source", jstr("LFO 1")}, {"mixer", jnum(3)}, {"param", jstr("mute")}}), "modulate: LFO 1 on a switch");
  expect(w.text("warning").find("is a switch") != std::string::npos, "a switch target carries the drop tooltip's warning");

  // get_parameters: modulatedBy
  Json gp = f.call("get_parameters", jobj({{"channel", jnum(6)}, {"query", jstr("Cutoff")}}));
  const Json gpd = Fixture::data(gp);  // (kept: the pointers below point into it)
  const Json* ps = gpd.find("params");
  const Json* mb = ps && !ps->array.empty() ? ps->array[0].find("modulatedBy") : nullptr;
  expect(mb && mb->array.size() == 1 && mb->array[0].text("source") == "LFO 1" && mb->array[0].text("kind") == "LFO" &&
             !mb->array[0].text("depth").empty() && !mb->array[0].text("link").empty(),
         "get_parameters: the cutoff is modulated by LFO 1 (source, kind, depth, link)");
  Json gv = f.call("get_parameters", jobj({{"channel", jnum(6)}, {"query", jstr("pan")}}));
  const Json gvd = Fixture::data(gv);
  const Json* pv = gvd.find("params");
  const Json* mv = pv && !pv->array.empty() ? pv->array[0].find("modulatedBy") : nullptr;
  expect(mv && mv->array.size() == 1 && mv->array[0].text("kind") == "Macro", "get_parameters: the Bass's pan by its macro");

  // unmodulate: one source's link, then every link of a parameter
  f.edit("unmodulate", jobj({{"channel", jnum(6)}, {"param", jstr("pan")}, {"source", jstr("macro 2 of Bass")}}), "unmodulate: the macro off the Bass's pan");
  bool macroGone = true;
  for (const ModLink& x : f.doc.song().modLinks)
    if (x.sourceSlot == kLayerMacroSlot && x.owner == bpan.owner && x.index == bpan.index) macroGone = false;
  expect(macroGone, "the macro's link is gone");
  f.edit("modulate", jobj({{"source", jstr("new random")}, {"channel", jnum(6)}, {"param", jstr("Cutoff")}}), "modulate: a new random on the cutoff too");
  Json u = f.edit("unmodulate", jobj({{"channel", jnum(6)}, {"param", jstr("Cutoff")}}), "unmodulate: everything off the cutoff");
  mod::LinkView v[4];
  expect(mod::linksOn(f.doc.song(), cutoff, v, 4) == 0 && u.find("removed") && u.find("removed")->array.size() == 2, "both links of the cutoff are gone");
  f.refused("unmodulate", jobj({{"channel", jnum(6)}, {"param", jstr("Cutoff")}}), "Nothing moves", "unmodulate on a free parameter is refused");
}

}  // namespace

int main() {
  listed();
  modulate();
  return finish();
}
