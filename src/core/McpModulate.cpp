// Gridline - K-476 M5: modulation for assistants, over the one modulation layer (core/ModLayer.h).
//   - modulate {source, target, amount, mode}: links a board source (an existing one, or a new LFO, envelope,
//     random or chaos made for the knob, as the knob menu's "New ... for this knob") or a macro to a parameter.
//     One undo step ("AI: ..."); a new source and its link are undone together. Refusals are the board's own
//     sentences (mod::canLink: loops, a source on its own settings, song-wide settings); a stepped target is
//     linked with the drop tooltip's warning.
//   - unmodulate {target, source?}: removes one source's link, or every link of the parameter. One undo step.
// Targets are named as set_parameter names them, plus a board source's own settings (lfo: N or its name).
// get_parameters' "modulatedBy" (McpTools.cpp paramJson) lists what moves a parameter.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include "Document.h"
#include "Lfo.h"
#include "McpInternal.h"
#include "ModLayer.h"

namespace gl::mcp::detail {

namespace {

const char* kSourceD =
    "What moves the parameter: a board source by its name (\"LFO 2\", \"Envelope 1\") or number (\"lfo/2\"); \"new lfo\", "
    "\"new envelope\", \"new random\" or \"new chaos\" to make one for this parameter; or a macro, \"macro 3 of <channel or mixer "
    "track name>\" (\"macro 1 of song\" for the song's performance macros)";

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// A board source by number (1-based) or name; kNoId when none.
ObjectId boardByName(const Song& s, const Json& v) {
  if (v.is(Json::Type::Number)) {
    const long long n = static_cast<long long>(v.number);
    return n >= 1 && static_cast<size_t>(n) <= s.lfos.size() ? s.lfos[static_cast<size_t>(n - 1)].id : kNoId;
  }
  const std::string t = v.str;
  if (!t.empty() && std::all_of(t.begin(), t.end(), [](char c) { return c >= '0' && c <= '9'; })) {
    const long long n = std::atoll(t.c_str());
    return n >= 1 && static_cast<size_t>(n) <= s.lfos.size() ? s.lfos[static_cast<size_t>(n - 1)].id : kNoId;
  }
  if (lower(t).rfind("lfo/", 0) == 0) {
    const long long n = std::atoll(t.c_str() + 4);
    return n >= 1 && static_cast<size_t>(n) <= s.lfos.size() ? s.lfos[static_cast<size_t>(n - 1)].id : kNoId;
  }
  for (const SongLfo& l : s.lfos)
    if (key(mod::sourceName(s, mod::boardSource(s, l.id))) == key(t) || (!l.name.empty() && key(l.name) == key(t))) return l.id;
  return kNoId;
}

// "macro K of <owner>": a channel or mixer track by name or "channel N" / "mixer N", or "song".
bool macroByName(const Song& s, const std::string& text, mod::ModSourceRef& out, std::string& err) {
  const std::string lo = lower(text);
  if (lo.rfind("macro ", 0) != 0) return false;
  const int k = std::atoi(lo.c_str() + 6);
  const size_t of = lo.find(" of ");
  if (k < 1 || k > kLayerMacros || of == std::string::npos) {
    err = "a macro is named \"macro K of <channel or mixer track>\" (K = 1.." + std::to_string(kLayerMacros) + ")";
    return true;
  }
  const std::string owner = text.substr(of + 4);
  ObjectId id = kNoId;
  if (key(owner) == key("song")) id = kSongId;
  for (const Channel& c : s.channels)
    if (id == kNoId && key(c.name) == key(owner)) id = c.id;
  for (const MixerTrack& m : s.mixer)
    if (id == kNoId && !m.name.empty() && key(m.name) == key(owner)) id = m.id;
  const std::string ol = lower(owner);
  std::string e2;
  if (id == kNoId && ol.rfind("channel ", 0) == 0)
    if (const Channel* c = channelAt(s, std::atoll(ol.c_str() + 8), e2)) id = c->id;
  if (id == kNoId && ol.rfind("mixer ", 0) == 0)
    if (const MixerTrack* m = mixerAt(s, std::atoll(ol.c_str() + 6), e2)) id = m->id;
  if (id == kNoId) {
    err = "no channel or mixer track \"" + owner + "\" for the macro";
    return true;
  }
  out = mod::macroSource(id, k - 1);
  return true;
}

// The sources a refusal lists.
std::string sourceList(const Song& s) {
  std::string v;
  for (size_t i = 0; i < s.lfos.size() && i < 12; ++i) v += (v.empty() ? "" : ", ") + mod::sourceName(s, mod::boardSource(s, s.lfos[i].id));
  return v.empty() ? "the board has none yet: \"new lfo\" makes one" : v;
}

// An existing source (not "new ..."); false with err when unknown.
bool sourceOf(const Song& s, const Json& a, mod::ModSourceRef& out, std::string& err) {
  const Json* v = a.find("source");
  if (!v) return false;
  if (v->is(Json::Type::String) && macroByName(s, v->str, out, err)) return err.empty();
  const ObjectId id = boardByName(s, *v);
  if (id == kNoId) {
    err = "no source \"" + (v->is(Json::Type::String) ? v->str : std::to_string(static_cast<long long>(v->number))) + "\" (" + sourceList(s) + ")";
    return false;
  }
  out = mod::boardSource(s, id);
  return true;
}

// The target: as set_parameter names it, or a board source's own setting (lfo: N or name, param: "depth").
bool targetOf(const Song& s, const Json& a, ParamId& id, std::string& err, std::string& note) {
  const Json* lv = a.find("lfo");
  if (!lv) return resolveParam(s, a, id, err, &note);
  const ObjectId lfo = boardByName(s, *lv);
  if (lfo == kNoId) {
    err = "no board source for lfo (" + sourceList(s) + ")";
    return false;
  }
  using P = lfo::LfoParam;
  static const std::pair<const char*, P> names[] = {{"depth", P::Depth},     {"offset", P::Offset},   {"phase", P::Phase},
                                                    {"smooth", P::Smooth},   {"rate", P::RateHz},     {"rateHz", P::RateHz},
                                                    {"rateNote", P::RateNote}, {"character", P::Character}, {"attack", P::Attack},
                                                    {"decay", P::Decay},     {"sustain", P::Sustain}, {"release", P::Release}};
  const std::string want = key(argStr(a, "param"));
  for (const auto& [n, p] : names)
    if (key(n) == want && describeParam(s, lfo::lfoParam(lfo, p))) {
      id = lfo::lfoParam(lfo, p);
      return true;
    }
  for (int k = 0; k < lfo::kLfoLiveParams; ++k)
    if (const auto d = describeParam(s, lfo::lfoParam(lfo, static_cast<P>(k))); d && key(d->name) == want) {
      id = lfo::lfoParam(lfo, static_cast<P>(k));
      return true;
    }
  err = "no setting \"" + argStr(a, "param") + "\" on that source (depth, offset, phase, smooth, rate, rateNote, character, attack, decay, sustain, release)";
  return false;
}

double normOf(const Song& s, ParamId t) {
  const auto d = describeParam(s, t);
  if (!d) return 0;
  const auto v = getParam(s, t);
  return std::clamp(d->toNormalized(v ? *v : d->def), 0.0, 1.0);
}

ToolResult tModulate(Environment& env, const Json& a) {
  Document& d = env.doc;
  std::string err, note;
  ParamId target;
  if (!targetOf(d.song(), a, target, err, note)) return fail(err);
  const std::string mode = argStr(a, "mode", "around");
  if (mode != "around" && mode != "between") return fail("mode is \"around\" (the knob swings around its value) or \"between\" (from its value to value + amount)");
  const float amount = static_cast<float>(std::clamp(argNum(a, "amount", 0.25), -1.0, 1.0));
  const std::string want = lower(argStr(a, "source"));
  mod::ModSourceRef src;
  if (want.rfind("new ", 0) == 0) {
    static const std::pair<const char*, LfoKind> kinds[] = {
        {"new lfo", LfoKind::Lfo}, {"new envelope", LfoKind::Envelope}, {"new random", LfoKind::Random}, {"new chaos", LfoKind::Chaos}};
    const LfoKind* kind = nullptr;
    for (const auto& [n, k] : kinds)
      if (want == n) kind = &k;
    if (!kind) return fail("a new source is \"new lfo\", \"new envelope\", \"new random\" or \"new chaos\"");
    // The board's sentences for what no source may move (canLink's, before a source is made).
    const Song& s = d.song();
    if (!describeParam(s, target)) return fail("That is not a parameter.");
    if (target.owner == kSongId || target.owner == kNoId) return fail("Song-wide settings are not modulated.");
    if (!lfo::canTarget(s, target)) return fail("This parameter cannot be moved by a source.");
    if (s.lfos.size() >= static_cast<size_t>(kMaxSongLfos)) return fail("The board is full (" + std::to_string(kMaxSongLfos) + " sources): remove one first.");
    const ObjectId id = lfo::newForKnob(d, target, nullptr, *kind);
    if (id == kNoId) return fail("This parameter cannot be moved by a source.");
    src = mod::boardSource(d.song(), id);
    mod::setDepth(d, mod::linkId(src, target), amount);
  } else {
    if (!sourceOf(d.song(), a, src, err)) return fail(err.empty() ? "source is required" : err);
    std::string why;
    if (!mod::canLink(d.song(), src, target, &why)) return fail(why);
    if (!mod::add(d, src, target, amount)) return fail(why.empty() ? "could not link the source" : why);
  }
  const bool board = src.kind == mod::ModKind::Lfo || src.kind == mod::ModKind::Chaos || src.kind == mod::ModKind::Random || src.kind == mod::ModKind::Envelope;
  if (board && mode == "between") {
    const float n0 = static_cast<float>(normOf(d.song(), target)), n1 = std::clamp(n0 + amount, 0.0f, 1.0f);
    d.editLfoLink(src.owner, target, "modulate", [&](ModLink& l) {
      l.mode = kModAbsolute;
      l.min = n0, l.max = n1;
    });
  }
  const Song& s = d.song();
  const mod::LinkId lid = mod::linkId(src, target);
  mod::LinkView lv;
  if (!mod::find(d, lid, lv)) return fail("could not link the source");
  std::string warn;
  mod::canLink(s, src, target, nullptr, &warn);
  const std::string name = mod::sourceName(s, src);
  Json j = jobj({{"source", jstr(name)},
                 {"kind", jstr(mod::kindName(src.kind))},
                 {"target", jstr(paramDisplayName(s, target))},
                 {"link", jstr(mod::linkPath(s, lid))},
                 {"depth", jstr(mod::depthText(s, target, lv.depth))},
                 {"mode", jstr(board ? mode : "between")}});
  if (!warn.empty()) j.object["warning"] = jstr(warn);
  if (!note.empty()) j.object["note"] = jstr(note);
  return ok(j, name + " moves " + paramDisplayName(s, target) + " (" + mod::depthText(s, target, lv.depth) + ")");
}

ToolResult tUnmodulate(Environment& env, const Json& a) {
  Document& d = env.doc;
  std::string err, note;
  ParamId target;
  if (!targetOf(d.song(), a, target, err, note)) return fail(err);
  mod::ModSourceRef only;
  const bool one = a.find("source") != nullptr;
  if (one && !sourceOf(d.song(), a, only, err)) return fail(err);
  mod::LinkView v[mod::kMaxLinksPerParam];
  const int n = std::min(mod::linksOn(d.song(), target, v, mod::kMaxLinksPerParam), mod::kMaxLinksPerParam);
  const std::string pname = paramDisplayName(d.song(), target);
  Json removed = Json::makeArray();
  for (int k = 0; k < n; ++k) {
    if (one && !(v[k].src == only)) continue;
    if (v[k].src.kind == mod::ModKind::Midi) continue;  // MIDI links are the controller links' (Link to controller)
    const std::string name = mod::sourceName(d.song(), v[k].src);
    if (mod::remove(d, v[k].id)) removed.array.push_back(jstr(name));
  }
  if (removed.array.empty())
    return fail(one ? mod::sourceName(d.song(), only) + " does not move " + pname + "." : "Nothing moves " + pname + " (MIDI controller links are removed with Link to controller).");
  const size_t c = removed.array.size();
  Json j = jobj({{"target", jstr(pname)}, {"removed", removed}});
  if (!note.empty()) j.object["note"] = jstr(note);
  return ok(j, std::to_string(c) + (c == 1 ? " link" : " links") + " removed from " + pname);
}

}  // namespace

void addModulateTools(std::vector<Tool>& v) {
  auto add = [&](const char* name, const char* title, const std::string& desc, Json schema, std::function<ToolResult(Environment&, const Json&)> fn) {
    Tool t;
    t.name = name;
    t.title = title;
    t.description = desc;
    t.inputSchema = std::move(schema);
    t.readOnly = false;
    t.run = std::move(fn);
    v.push_back(std::move(t));
  };
  auto target = [](std::vector<std::pair<std::string, Json>> more) {
    std::vector<std::pair<std::string, Json>> p = {
        {"channel", intP(std::string(kChannelD) + "; omit channel, mixer and lfo for song parameters", 1, 999)},
        {"mixer", intP(kMixerD, 0, 999)},
        {"slot", intP(std::string(kSlotD) + " (with mixer)", 1, kMaxEffectSlots)},
        {"lfo", strP("A board source's own settings (its number, \"2\", or name, \"LFO 2\"; param: depth, offset, phase, smooth, rate, rateNote, "
                     "character, attack, decay, sustain, release)", 64)},
        {"param", strP(kParamD, 128)}};
    for (auto& m : more) p.push_back(std::move(m));
    return p;
  };
  add("modulate", "modulate a parameter",
      "Makes a source move a parameter, as dragging a source onto a knob does: an LFO, envelope, random or chaos source of the "
      "Modulation board (an existing one, or a new one made for this parameter), or a macro. amount -1..1 of the parameter's range "
      "(default 0.25); mode around (default: the knob swings around its own value) or between (from its value to value + amount; "
      "macros always work this way). An existing link of the same source is kept and only its amount set. Refused with the board's "
      "own sentence for a loop, a source on its own settings or a song-wide setting; a stepped target is linked with a warning. "
      "One undo step (a new source and its link together). Example: {\"source\": \"new lfo\", \"channel\": 2, \"param\": \"Cutoff\", "
      "\"amount\": 0.3}",
      objSchema(target({{"source", strP(kSourceD, 128)},
                        {"amount", numP("How far it moves the parameter: -1..1 of its range (default 0.25)", -1, 1)},
                        {"mode", enumP("around (default) or between", {"around", "between"})}}),
                {"source", "param"}),
      tModulate);
  add("unmodulate", "stop modulating a parameter",
      "Removes the link of one source (source given) or every link of a parameter (board sources, macros and controller plugins; "
      "MIDI controller links stay: they are removed with Link to controller). get_parameters' modulatedBy lists what moves a "
      "parameter. One undo step. Example: {\"channel\": 2, \"param\": \"Cutoff\", \"source\": \"LFO 1\"}",
      objSchema(target({{"source", strP("Only this source's link (as modulate names it); omit for every link", 128)}}), {"param"}), tUnmodulate);
}

}  // namespace gl::mcp::detail
