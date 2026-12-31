// Gridline — MCP tools (see Mcp.h): inspect and edit the project through
// Document, run project scripts, render, analyse, export and save.
//
// Each tool validates its arguments against its schema (Session does that
// before run) and again against the song (indices, types). Editing tools run
// inside one Document group opened by Session::callTool, so a call is one
// undo step and a failed call leaves the project as it was.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <tuple>
#include "EffectSlots.h"
#include "MeterEdit.h"
#include "Automation.h"
#include "Arrangements.h"
#include "Groove.h"
#include "HeldFeatures.h"
#include "Harmony.h"
#include "Lanes.h"
#include "StageRoomOps.h"
#include "TrackModes.h"
#include "Mcp.h"
#include "MenuOps.h"
#include "McpInternal.h"
#include "ModLayer.h"
#include "NoteSpelling.h"
#include "MidiFile.h"
#include "ParamRenames.h"
#include "Params.h"
#include "PluginBrand.h"
#include "PluginInfo.h"
#include "Presets.h"
#include "Project.h"
#include "VideoSoundFile.h"
#include "WavWriter.h"
#include "engine/ClipOps.h"
#include "engine/Export.h"
#include "engine/Loudness.h"
#include "engine/ProvenanceRender.h"
#include "engine/Render.h"
#include "flp/Flp.h"
#include "flp/FlpExport.h"
#include "flp/FlpPackage.h"

namespace gl::mcp {

namespace fs = std::filesystem;

namespace detail {  // K-281: shared with McpMore.cpp (McpInternal.h)


// ---------------------------------------------------------------- schema ----
Json prop(const char* type, const std::string& desc) { return jobj({{"type", jstr(type)}, {"description", jstr(desc)}}); }
Json intP(const std::string& desc, double lo, double hi) {
  Json j = prop("integer", desc);
  j.object["minimum"] = jnum(lo);
  j.object["maximum"] = jnum(hi);
  return j;
}
Json numP(const std::string& desc, double lo, double hi) {
  Json j = prop("number", desc);
  if (!std::isnan(lo)) j.object["minimum"] = jnum(lo);
  if (!std::isnan(hi)) j.object["maximum"] = jnum(hi);
  return j;
}
Json strP(const std::string& desc, size_t maxLen) {
  Json j = prop("string", desc);
  j.object["maxLength"] = jnum(static_cast<double>(maxLen));
  return j;
}
Json boolP(const std::string& desc) { return prop("boolean", desc); }
Json enumP(const std::string& desc, std::vector<std::string> values) {
  Json j = prop("string", desc);
  Json e = Json::makeArray();
  for (auto& v : values) e.array.push_back(jstr(v));
  j.object["enum"] = e;
  return j;
}
Json intEnumP(const std::string& desc, std::vector<int> values) {
  Json j = prop("integer", desc);
  Json e = Json::makeArray();
  for (int v : values) e.array.push_back(jnum(v));
  j.object["enum"] = e;
  return j;
}
Json arrP(const std::string& desc, Json items, size_t maxItems) {
  Json j = prop("array", desc);
  j.object["items"] = std::move(items);
  j.object["maxItems"] = jnum(static_cast<double>(maxItems));
  return j;
}
Json objSchema(std::vector<std::pair<std::string, Json>> props, std::vector<std::string> required) {
  Json s = jobj({{"type", jstr("object")}, {"additionalProperties", jbool(false)}});
  Json p = Json::makeObject();
  for (auto& [k, v] : props) p.object[k] = std::move(v);
  s.object["properties"] = std::move(p);
  if (!required.empty()) {
    Json r = Json::makeArray();
    for (auto& k : required) r.array.push_back(jstr(k));
    s.object["required"] = std::move(r);
  }
  return s;
}

// ------------------------------------------------------------- arguments ----
bool has(const Json& a, const char* k) { return a.find(k) != nullptr; }
long long argInt(const Json& a, const char* k, long long d) {
  const Json* v = a.find(k);
  return v && v->is(Json::Type::Number) ? static_cast<long long>(std::llround(v->number)) : d;
}
double argNum(const Json& a, const char* k, double d) { return a.num(k, d); }
std::string argStr(const Json& a, const char* k, const std::string& d) { return a.text(k, d); }
bool argBool(const Json& a, const char* k, bool d) {
  const Json* v = a.find(k);
  return v && v->is(Json::Type::Bool) ? v->boolean : d;
}

ToolResult fail(const std::string& msg) {
  ToolResult r;
  r.error = msg;
  return r;
}
ToolResult ok(Json data, std::string summary) {
  ToolResult r;
  r.data = std::move(data);
  r.summary = std::move(summary);
  return r;
}

// ------------------------------------------------------------ conversions ----
Tick toTicks(const Song& s, double beats) {
  const double t = beats * s.ppq;
  return static_cast<Tick>(std::llround(std::clamp(t, -1e15, 1e15)));
}
double toBeats(const Song& s, Tick t) { return static_cast<double>(t) / std::max(1, s.ppq); }
double round4(double v) { return std::round(v * 10000.0) / 10000.0; }
Json beatsJ(const Song& s, Tick t) { return jnum(round4(toBeats(s, t))); }
Tick songOrigin(const Song& s) { return s.live.gridOnly ? std::max<Tick>(0, s.live.areaEnd) : 0; }
Tick songTicks(const Song& s, double beats) { return toTicks(s, beats) + songOrigin(s); }
Json songBeatsJ(const Song& s, Tick t) { return beatsJ(s, t - songOrigin(s)); }

std::string hexColor(Rgb c) {
  char b[8];
  std::snprintf(b, sizeof b, "#%06X", static_cast<unsigned>(c & 0xFFFFFF));
  return b;
}
bool parseColor(std::string s, Rgb& out) {
  if (!s.empty() && s[0] == '#') s.erase(0, 1);
  if (s.size() != 6) return false;
  for (char c : s)
    if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
  out = static_cast<Rgb>(std::stoul(s, nullptr, 16));
  return true;
}
std::string key(std::string s) {  // case / separator-insensitive name
  std::string o;
  for (char c : s)
    if (c != '_' && c != ' ' && c != '-') o += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return o;
}
std::string clipName(std::string s) {
  if (s.size() > kMaxNameLen) s.resize(kMaxNameLen);
  return s;
}
const char* kindName(PluginKind k) { return k == PluginKind::Generator ? "instrument" : k == PluginKind::Effect ? "effect" : "note_fx"; }
const char* clipKindName(ClipKind k) { return k == ClipKind::Audio ? "audio" : k == ClipKind::Automation ? "automation" : "pattern"; }
std::string pluginName(const std::string& type) {
  const PluginInfo* p = findPlugin(type);
  return p ? p->name : type;
}

// ---------------------------------------------------------------- lookups ----
const Channel* channelAt(const Song& s, long long n, std::string& err) {
  if (n < 1 || n > static_cast<long long>(s.channels.size())) {
    err = "no channel " + std::to_string(n) + " (the rack has " + std::to_string(s.channels.size()) + ")";
    return nullptr;
  }
  return &s.channels[static_cast<size_t>(n - 1)];
}
const Pattern* patternAt(const Song& s, long long n, std::string& err) {
  if (n < 1 || n > static_cast<long long>(s.patterns.size())) {
    err = "no pattern " + std::to_string(n) + " (the project has " + std::to_string(s.patterns.size()) + ")";
    return nullptr;
  }
  return &s.patterns[static_cast<size_t>(n - 1)];
}
const MixerTrack* mixerAt(const Song& s, long long n, std::string& err) {
  if (n < 0 || n >= static_cast<long long>(s.mixer.size())) {
    err = "no mixer track " + std::to_string(n) + " (0 = master .. " + std::to_string(static_cast<long long>(s.mixer.size()) - 1) + ")";
    return nullptr;
  }
  return &s.mixer[static_cast<size_t>(n)];
}
int channelNumber(const Song& s, ObjectId id) { return s.channelIndex(id) + 1; }
int patternNumber(const Song& s, ObjectId id) { return s.patternIndex(id) + 1; }

// The plugin type or a usable error for a kind.
const PluginInfo* pluginOfKind(const std::string& type, PluginKind kind, std::string& err) {
  const PluginInfo* p = findPlugin(type);
  if (!p) {
    err = "unknown plugin type \"" + type + "\" (see list_plugin_catalog)";
    return nullptr;
  }
  if (p->kind != kind) {
    auto article = [](PluginKind k) { return k == PluginKind::Generator ? "an instrument" : k == PluginKind::Effect ? "an effect" : "a note effect"; };
    err = "\"" + type + "\" is " + article(p->kind) + ", not " + article(kind);
    return nullptr;
  }
  return p;
}
// Factory preset by name, then user preset by name (case-insensitive).
bool presetByName(const Environment& env, const std::string& type, const std::string& name, PluginState& out, std::string& err) {
  const PluginInfo* p = findPlugin(type);
  if (p)
    for (size_t i = 0; i < p->presets.size(); ++i)
      if (key(p->presets[i].name) == key(name)) {
        out = presetState(*p, i);
        return true;
      }
  if (!env.presetRoot.empty())
    for (const auto& e : listPresets(env.presetRoot, type))
      if (key(e.name) == key(name) || key(e.folder + "/" + e.name) == key(name)) {
        if (loadPreset(e.file, type, out)) return true;
      }
  err = "no preset \"" + name + "\" for " + type + " (see list_presets)";
  return false;
}

// ------------------------------------------------------------- parameters ----
bool targetOf(const Song& s, const Json& a, ParamTarget& t, std::string& err) {
  if (has(a, "slot")) {
    if (!has(a, "mixer")) {
      err = "slot needs mixer";
      return false;
    }
    const MixerTrack* m = mixerAt(s, argInt(a, "mixer"), err);
    if (!m) return false;
    long long k = argInt(a, "slot");
    if (k < 1 || k > kMaxEffectSlots || static_cast<size_t>(k) > m->slots.size() || m->slots[static_cast<size_t>(k - 1)].plugin.empty()) {
      err = "effect slot " + std::to_string(k) + " of mixer track " + std::to_string(argInt(a, "mixer")) + " is empty";
      return false;
    }
    t = {ParamTarget::Slot, m->id, static_cast<int>(k - 1)};
    return true;
  }
  if (has(a, "mixer")) {
    const MixerTrack* m = mixerAt(s, argInt(a, "mixer"), err);
    if (!m) return false;
    t = {ParamTarget::Mixer, m->id, -1};
    return true;
  }
  if (has(a, "channel")) {
    const Channel* c = channelAt(s, argInt(a, "channel"), err);
    if (!c) return false;
    t = {ParamTarget::Channel, c->id, -1};
    return true;
  }
  t = {ParamTarget::Song, kSongId, -1};
  return true;
}
const std::vector<std::pair<const char*, MixerParam>>& mixerParamNames() {
  static const std::vector<std::pair<const char*, MixerParam>> v = {
      {"volume", MixerParam::Volume},         {"pan", MixerParam::Pan},             {"stereo", MixerParam::StereoSep},
      {"mute", MixerParam::Mute},             {"eqLowGain", MixerParam::EqLowGain}, {"eqMidGain", MixerParam::EqMidGain},
      {"eqHighGain", MixerParam::EqHighGain}, {"eqLowFreq", MixerParam::EqLowFreq}, {"eqMidFreq", MixerParam::EqMidFreq},
      {"eqHighFreq", MixerParam::EqHighFreq}, {"eqLowQ", MixerParam::EqLowQ},       {"eqMidQ", MixerParam::EqMidQ},
      {"eqHighQ", MixerParam::EqHighQ}, {"depth", MixerParam::Depth}, {"focus", MixerParam::Focus}};
  return v;
}
namespace {
bool isNumber(const std::string& s) { return !s.empty() && s.find_first_not_of("0123456789") == std::string::npos; }
// The names no plugin parameter has: the channel's or slot's own parameter, whatever the plugin calls its own (K-483).
std::string uniqueName(ParamTarget::Kind k, const std::string& api) {
  if (isNumber(api) || (k != ParamTarget::Channel && k != ParamTarget::Slot)) return api;
  std::string up = api;
  up[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(up[0])));
  return (k == ParamTarget::Slot ? "slot" : "channel") + up;
}
// Every parameter of a target with its short API name.
std::vector<std::pair<std::string, ParamId>> shortParamsOf(const Song& s, const ParamTarget& t) {
  std::vector<std::pair<std::string, ParamId>> v;
  switch (t.kind) {
    case ParamTarget::Song:
      v = {{"tempo", songParam(SongParam::Tempo)}, {"swing", songParam(SongParam::Swing)}, {"masterPitch", songParam(SongParam::MasterPitch)}};
      break;
    case ParamTarget::Channel: {
      v = {{"volume", channelParam(t.owner, ChannelParam::Volume)},
           {"pan", channelParam(t.owner, ChannelParam::Pan)},
           {"mute", channelParam(t.owner, ChannelParam::Mute)},
           {"pitch", channelParam(t.owner, ChannelParam::Pitch)}};
      const Channel* c = s.channel(t.owner);
      if (c)
        for (const ChannelCc& x : c->midiCc) v.push_back({"cc" + std::to_string(x.cc), channelCcParam(t.owner, x.cc)});
      for (size_t k = 0; c && k < c->plugin.params.size(); ++k) v.push_back({std::to_string(k + 1), channelPluginParam(t.owner, static_cast<int>(k))});
      break;
    }
    case ParamTarget::Mixer:
      for (const auto& [n, p] : mixerParamNames()) v.push_back({n, mixerParam(t.owner, p)});
      break;
    case ParamTarget::Slot: {
      v = {{"mix", slotMixParam(t.owner, t.slot)}, {"enabled", slotEnableParam(t.owner, t.slot)}};
      const MixerTrack* m = s.mixerTrack(t.owner);
      const size_t n = m && static_cast<size_t>(t.slot) < m->slots.size() ? m->slots[static_cast<size_t>(t.slot)].plugin.params.size() : 0;
      for (size_t k = 0; k < n; ++k) v.push_back({std::to_string(k + 1), slotParam(t.owner, t.slot, static_cast<int>(k))});
      break;
    }
  }
  v.erase(std::remove_if(v.begin(), v.end(), [&](const auto& e) { return !describeParam(s, e.second); }), v.end());
  return v;
}
// The plugin a target's parameters belong to ("" for the song and a mixer track).
std::string pluginTypeOf(const Song& s, const ParamTarget& t) {
  const Channel* c = t.kind == ParamTarget::Channel ? s.channel(t.owner) : nullptr;
  const MixerTrack* m = t.kind == ParamTarget::Slot ? s.mixerTrack(t.owner) : nullptr;
  return c ? c->plugin.type : m ? m->slots[static_cast<size_t>(t.slot)].plugin.type : std::string();
}
}  // namespace

// Every parameter of a target with its API name; the unique one ("slotMix") where a plugin parameter has the short one too.
std::vector<std::pair<std::string, ParamId>> paramsOf(const Song& s, const ParamTarget& t) {
  auto v = shortParamsOf(s, t);
  if (t.kind != ParamTarget::Channel && t.kind != ParamTarget::Slot) return v;
  for (auto& [n, id] : v)
    if (!isNumber(n) && std::any_of(v.begin(), v.end(), [&, &name = n](const auto& o) {
          return isNumber(o.first) && key(describeParam(s, o.second)->name) == key(name);
        }))
      n = uniqueName(t.kind, n);
  return v;
}
bool resolveParam(const Song& s, const Json& a, ParamId& id, std::string& err, std::string* note) {
  ParamTarget t;
  if (!targetOf(s, a, t, err)) return false;
  const std::string want = argStr(a, "param");
  const auto all = shortParamsOf(s, t);
  for (const auto& [n, p] : all)  // a number or a unique name: never in doubt
    if (key(isNumber(n) ? n : uniqueName(t.kind, n)) == key(want)) {
      id = p;
      return true;
    }
  const std::pair<std::string, ParamId>* api = nullptr;  // the channel's, slot's, track's or song's own
  std::vector<const std::pair<std::string, ParamId>*> own;  // the plugin's
  for (const auto& e : all) {
    const bool named = key(describeParam(s, e.second)->name) == key(want);
    if (isNumber(e.first)) {
      if (named) own.push_back(&e);
    } else if (key(e.first) == key(want)) {
      api = &e;
    } else if (named && !api) {
      api = &e;
    }
  }
  // K-483: no silent guess. What to write instead, ready to copy.
  std::string at;
  if (t.kind == ParamTarget::Channel) at = "channel/" + std::to_string(argInt(a, "channel")) + "/";
  if (t.kind == ParamTarget::Slot) at = "mixer/" + std::to_string(argInt(a, "mixer")) + "/slot/" + std::to_string(argInt(a, "slot")) + "/";
  std::string list;
  for (size_t k = 0; k < own.size(); ++k)
    list += (k == 0 ? "" : k + 1 == own.size() ? " or " : ", ") + std::string("\"") + own[k]->first + "\" (path " + at + own[k]->first + ")";
  if (api && own.empty()) {
    id = api->second;
    return true;
  }
  if (api && t.kind == ParamTarget::Channel) {
    id = api->second;
    const std::string u = uniqueName(t.kind, api->first);
    if (note)
      *note = "\"" + want + "\" is the channel's own here. Its instrument has a parameter of that name too: param " + list + ". \"" + u + "\" (path " + at + u +
              ") always means the channel's own.";
    return true;
  }
  if (api) {
    const std::string u = uniqueName(t.kind, api->first);
    err = "\"" + want + "\" is both the effect slot's and the plugin's own parameter here. For the slot's use param \"" + u + "\" (path " + at + u +
          "), for the plugin's use param " + list;
    return false;
  }
  if (own.size() == 1) {
    id = own[0]->second;
    return true;
  }
  if (!own.empty()) {
    err = std::to_string(own.size()) + " parameters of this plugin are called \"" + want + "\". Use param " + list + " (get_parameters shows their values)";
    return false;
  }
  // or by a name it had before (K-583: an assistant remembers it from an older version)
  std::vector<std::string> names;
  for (const auto& [n, p] : all) names.push_back(describeParam(s, p)->name);
  if (const int i = paramNamed(pluginTypeOf(s, t), names, want); i >= 0) {
    id = all[static_cast<size_t>(i)].second;
    return true;
  }
  err = "no parameter \"" + want + "\" here (get_parameters lists them)";
  if (const std::string w = key(want); t.kind == ParamTarget::Channel && w.size() > 2 && w.compare(0, 2, "cc") == 0 && w.find_first_not_of("0123456789", 2) == std::string::npos)
    err += ". A MIDI controller is added to the channel first: patch channel/N with midiCc [{cc, value}]";
  return false;
}
Json paramJson(const Song& s, const std::string& apiName, ParamId id) {
  auto d = describeParam(s, id);
  auto v = getParam(s, id);
  Json j = jobj({{"param", jstr(apiName)}});
  if (!d) return j;
  const double val = v ? *v : d->def;
  j.object["name"] = jstr(d->name);
  j.object["value"] = jnum(round4(val));
  j.object["display"] = jstr(d->format(val));
  j.object["min"] = jnum(d->min);
  j.object["max"] = jnum(d->max);
  j.object["default"] = jnum(d->def);
  if (!d->unit.empty()) j.object["unit"] = jstr(d->unit);
  j.object["kind"] = jstr(d->kind == ParamKind::Toggle ? "toggle" : d->kind == ParamKind::Choice ? "choice" : "continuous");
  if (d->kind == ParamKind::Choice) {
    Json c = Json::makeArray();
    for (const auto& x : d->choices) c.array.push_back(jstr(x));
    j.object["choices"] = c;
  }
  if (isModulated(s, id)) j.object["modulated"] = jbool(true);
  // K-476 M5: what moves it (every kind of link: board sources, macros, controllers, MIDI, a plugin's own)
  mod::LinkView lv[mod::kMaxLinksPerParam];
  const int nl = std::min(mod::linksOn(s, id, lv, mod::kMaxLinksPerParam), mod::kMaxLinksPerParam);
  if (nl > 0) {
    Json by = Json::makeArray();
    for (int k = 0; k < nl; ++k) {
      Json e = jobj({{"source", jstr(mod::sourceName(s, lv[k].src))},
                     {"kind", jstr(mod::kindName(lv[k].src.kind))},
                     {"depth", jstr(mod::depthText(s, id, lv[k].depth))},
                     {"link", jstr(mod::linkPath(s, lv[k].id))}});
      if (!lv[k].enabled) e.object["enabled"] = jbool(false);
      by.array.push_back(std::move(e));
    }
    j.object["modulated"] = jbool(true);
    j.object["modulatedBy"] = by;
  }
  return j;
}

// ---------------------------------------------------------------- summary ----
Json channelJson(const Song& s, size_t i) {
  const Channel& c = s.channels[i];
  size_t notes = 0;
  for (const auto& p : s.patterns)
    if (auto it = p.notes.find(c.id); it != p.notes.end()) notes += it->second.size();
  Json j = jobj({{"channel", jnum(static_cast<double>(i + 1))},
                 {"name", jstr(c.name)},
                 {"plugin", jstr(c.plugin.type)},
                 {"pluginName", jstr(pluginName(c.plugin.type))},
                 {"volume", jnum(round4(c.gain))},
                 {"pan", jnum(round4(c.pan))},
                 {"muted", jbool(c.muted)},
                 {"pitch", jnum(round4(static_cast<double>(c.pitchCents) / 100.0))},
                 {"pitchCents", jnum(round4(c.pitchCents))},
                 {"mixer", jnum(std::max(0, s.mixerIndex(c.mixerTrack)))},
                 {"color", jstr(hexColor(c.color))},
                 {"notes", jnum(static_cast<double>(notes))}});
  if (const PluginInfo* p = findPlugin(c.plugin.type); p && p->usesSample && !c.plugin.data.empty())
    j.object["sample"] = jstr(fs::path(c.plugin.data.substr(0, c.plugin.data.find('\n'))).filename().string());  // (first line: the file)
  if (!c.noteFx.empty()) {
    Json fx = Json::makeArray();
    for (const auto& f : c.noteFx) fx.array.push_back(jstr(f.type));
    j.object["noteFx"] = fx;
    if (c.noteFxOff) {  // K-630: the places (from 0) of the switched-off ones
      Json off = Json::makeArray();
      for (size_t k = 0; k < c.noteFx.size(); ++k)
        if (!c.noteFxOn(k)) off.array.push_back(jnum(static_cast<double>(k)));
      j.object["noteFxOff"] = off;
    }
  }
  return j;
}
Json patternJson(const Song& s, size_t i) {
  const Pattern& p = s.patterns[i];
  Json chans = Json::makeArray();
  for (size_t c = 0; c < s.channels.size(); ++c) {
    const ObjectId id = s.channels[c].id;
    size_t notes = 0, steps = 0;
    if (auto it = p.notes.find(id); it != p.notes.end()) notes = it->second.size();
    if (auto it = p.steps.find(id); it != p.steps.end()) steps = static_cast<size_t>(std::count_if(it->second.begin(), it->second.end(), [](uint8_t v) { return v > 0; }));
    if (notes || steps || p.lanes.count(id) || p.stepLoop.count(id)) {
      Json jc = jobj({{"channel", jnum(static_cast<double>(c + 1))}, {"notes", jnum(static_cast<double>(notes))}, {"steps", jnum(static_cast<double>(steps))}});
      // K-255: the lane's own grid, length and mode, when it has them.
      if (lanes::ownGrid(p, id)) jc.object["grid"] = jnum(lanes::grid(p, id));
      if (const int len = lanes::length(p, id); len > 0) {
        jc.object["length"] = jnum(len);
        jc.object["mode"] = jstr(lanes::mode(p, id) == LaneMode::RunOn ? "runOn" : "restart");
      }
      chans.array.push_back(std::move(jc));
    }
  }
  return jobj({{"pattern", jnum(static_cast<double>(i + 1))},
               {"name", jstr(p.name)},
               {"bars", jnum(p.bars)},
               {"stepsPerBar", jnum(p.stepsPerBar)},
               {"meter", jstr(p.ownMeter() ? meter::text(p.meterNum, p.meterDen) : "song")},  // K-179
               {"lengthBeats", beatsJ(s, s.patternLength(p))},
               {"color", jstr(hexColor(p.color))},
               {"channels", chans}});
}
bool mixerUsed(const Song& s, size_t i) {
  if (i == 0) return true;
  const MixerTrack& m = s.mixer[i];
  if (!m.name.empty()) return true;
  for (const auto& sl : m.slots)
    if (!sl.plugin.empty()) return true;
  for (const auto& c : s.channels)
    if (c.mixerTrack == m.id) return true;
  for (const auto& o : s.mixer)
    for (const auto& snd : o.sends)
      if (snd.to == m.id && o.id != m.id) return true;
  return false;
}
Json mixerJson(const Song& s, size_t i) {
  const MixerTrack& m = s.mixer[i];
  Json slots = Json::makeArray();
  for (size_t k = 0; k < m.slots.size(); ++k) {
    const EffectSlot& sl = m.slots[k];
    if (sl.plugin.empty()) continue;
    slots.array.push_back(jobj({{"slot", jnum(static_cast<double>(k + 1))},
                                {"plugin", jstr(sl.plugin.type)},
                                {"pluginName", jstr(pluginName(sl.plugin.type))},
                                {"enabled", jbool(sl.enabled)},
                                {"mix", jnum(round4(sl.mix))}}));
  }
  Json sends = Json::makeArray();
  for (const auto& snd : m.sends)
    sends.array.push_back(jobj({{"to", jnum(s.mixerIndex(snd.to))}, {"level", jnum(round4(snd.level))}, {"sidechain", jbool(snd.sidechain)}}));
  Json chans = Json::makeArray();
  for (size_t c = 0; c < s.channels.size(); ++c)
    if (s.channels[c].mixerTrack == m.id || (i == 0 && s.channels[c].mixerTrack == kNoId)) chans.array.push_back(jnum(static_cast<double>(c + 1)));
  return jobj({{"mixer", jnum(static_cast<double>(i))},
               {"name", jstr(mixerTrackName(s, i))},
               {"volume", jnum(round4(m.volume))},
               {"pan", jnum(round4(m.pan))},
               {"muted", jbool(m.muted)},
               {"solo", jbool(m.solo)},
               {"effects", slots},
               {"sends", sends},
               {"channels", chans}});
}
Json markerJson(const Song& s, size_t i) {
  const Marker& m = s.markers[i];
  Json j = jobj({{"marker", jnum(static_cast<double>(i + 1))}, {"position", songBeatsJ(s, m.pos)}, {"name", jstr(m.name)}});
  if (m.timeSigNum > 0) j.object["timeSignature"] = jstr(std::to_string(m.timeSigNum) + "/" + std::to_string(m.timeSigDen));
  static const char* actions[] = {"none", "loop", "skip", "pause", "stop", "song loop"};
  if (m.action != MarkerAction::None && static_cast<size_t>(m.action) < 6) j.object["action"] = jstr(actions[static_cast<size_t>(m.action)]);
  return j;
}
double songSeconds(const Song& s) {
  TempoMap tm;
  tm.build(s);
  return tm.secondsAt(static_cast<double>(s.lengthTicks())) - tm.secondsAt(static_cast<double>(songOrigin(s)));  // K-489: from the song's start
}

// K-281: a note with every property the project file knows (bend / pressure / timbre point
// times in beats from the note start, like every other time here; tracker cells left out).
Json noteJson(const Song& s, const Note& n) {
  Json j = jobj({{"start", beatsJ(s, n.start)}, {"length", beatsJ(s, n.length)}, {"pitch", jnum(n.pitch)}, {"velocity", jnum(n.velocity)}});
  Json extra = Json::makeObject();
  noteExtrasToJson(n, extra);
  extra.object.erase("trk");
  if (!held::voice()) extra.object.erase("sounds");  // K-603: only Voice uses it (set_notes keeps it, keepWords)
  for (const char* lane : {"bend", "pressure", "timbre"})
    if (auto b = extra.object.find(lane); b != extra.object.end() && b->second.is(Json::Type::Array))
      for (Json& pt : b->second.array)
        if (pt.is(Json::Type::Array) && !pt.array.empty()) pt.array[0] = jnum(round4(pt.array[0].number / std::max(1, s.ppq)));
  for (auto& [k, v] : extra.object) j.object[k] = v;
  return j;
}

// K-281: a note from a tool argument: start / length in beats, the other properties as noteJson
// gives them (every property the project file knows).
Note noteFromArgs(const Song& s, const Json& n) {
  Note x;
  Json extra = n;
  for (const char* k : {"start", "length", "pitch", "velocity"}) extra.object.erase(k);
  for (const char* lane : {"bend", "pressure", "timbre"})
    if (auto b = extra.object.find(lane); b != extra.object.end() && b->second.is(Json::Type::Array))
      for (Json& pt : b->second.array) {
        if (pt.is(Json::Type::Object))  // {"time": beats, "value": v, "curve": c, "tension": t}
          pt = jarr({jnum(pt.num("time")), jnum(pt.num("value")), jnum(pt.num("curve")), jnum(pt.num("tension"))});
        if (pt.is(Json::Type::Array) && !pt.array.empty() && pt.array[0].is(Json::Type::Number))
          pt.array[0] = jnum(pt.array[0].number * std::max(1, s.ppq));
      }
  noteExtrasFromJson(extra, x);
  x.start = toTicks(s, argNum(n, "start"));
  x.length = std::max<Tick>(1, toTicks(s, argNum(n, "length", 1.0)));
  x.pitch = static_cast<int>(std::clamp<long long>(argInt(n, "pitch", 60), 0, 127));
  x.velocity = static_cast<int>(std::clamp<long long>(argInt(n, "velocity", 100), 0, 127));
  return x;
}

}  // namespace detail

using namespace detail;

Json projectSummary(const Environment& env) {
  const Song& s = env.doc.song();
  const Tick origin = songOrigin(s);  // K-489: the song's start (after a clip grid kept apart)
  const MeterMap songMeter(s);
  const int64_t originBar = origin > 0 ? songMeter.barIndex(origin) : 0;
  Json j = jobj({{"title", jstr(s.info.title)},
                 {"author", jstr(s.info.author)},
                 {"genre", jstr(s.info.genre)},
                 {"tempo", jnum(round4(s.tempo))},
                 {"timeSignature", jstr(origin > 0 ? meter::text(songMeter.segAt(origin).num, songMeter.segAt(origin).den)
                                                     : std::to_string(s.timeSigNum) + "/" + std::to_string(s.timeSigDen))},
                 {"ppq", jnum(s.ppq)},
                 {"swing", jnum(round4(s.swing))},
                 {"swingPreset", jstr(s.groove.preset)},
                 {"swingFeel", jstr(groove::feelText(s.groove.shape, s.swing))},
                 {"masterPitch", jnum(round4(s.masterPitch))},
                 {"beatsPerBar", jnum(round4(static_cast<double>(s.barTicks()) / s.ppq))},
                 {"lengthBeats", songBeatsJ(s, s.lengthTicks())},
                 {"lengthBars", jnum(round4(songMeter.barsAt(s.lengthTicks()) - songMeter.barsAt(origin)))},  // K-179: bars of the meter changes
                 {"lengthSeconds", jnum(round4(songSeconds(s)))},
                 {"modified", jbool(env.doc.modified())},
                 {"projectFile", jstr(env.projectPath)},
                 {"editsAllowed", jbool(env.allowEdits)}});
  {  // K-179: meter changes later in the song (bar numbers count on across them)
    const MeterMap mm(s);
    Json mc = Json::makeArray();
    for (size_t i = 1; i < mm.segments().size(); ++i) {
      const MeterSeg& g = mm.segments()[i];
      if (origin > 0 && g.start <= origin) continue;  // (the song's own first meter, at its start)
      mc.array.push_back(jobj({{"bar", jnum(static_cast<double>(g.firstBar + 1 - originBar))}, {"beat", songBeatsJ(s, g.start)}, {"meter", jstr(meter::text(g.num, g.den))}}));
    }
    j.object["meterChanges"] = std::move(mc);
  }
  j.object["counts"] = jobj({{"channels", jnum(static_cast<double>(s.channels.size()))},
                             {"patterns", jnum(static_cast<double>(s.patterns.size()))},
                             {"clips", jnum(static_cast<double>(s.playlist.size()))},
                             {"mixerTracks", jnum(static_cast<double>(s.mixer.size()))},
                             {"automationClips", jnum(static_cast<double>(s.automations.size()))},
                             {"markers", jnum(static_cast<double>(s.markers.size()))}});
  Json chans = Json::makeArray(), pats = Json::makeArray(), mix = Json::makeArray(), marks = Json::makeArray();
  for (size_t i = 0; i < s.channels.size() && i < 200; ++i)
    chans.array.push_back(jobj({{"channel", jnum(static_cast<double>(i + 1))}, {"name", jstr(s.channels[i].name)}, {"plugin", jstr(s.channels[i].plugin.type)}}));
  for (size_t i = 0; i < s.patterns.size() && i < 200; ++i)
    pats.array.push_back(jobj({{"pattern", jnum(static_cast<double>(i + 1))}, {"name", jstr(s.patterns[i].name)}, {"bars", jnum(s.patterns[i].bars)}}));
  for (size_t i = 0; i < s.mixer.size() && mix.array.size() < 200; ++i)
    if (mixerUsed(s, i)) {
      Json fx = Json::makeArray();
      for (const auto& sl : s.mixer[i].slots)
        if (!sl.plugin.empty()) fx.array.push_back(jstr(pluginName(sl.plugin.type)));
      mix.array.push_back(jobj({{"mixer", jnum(static_cast<double>(i))}, {"name", jstr(mixerTrackName(s, i))}, {"effects", fx}}));
    }
  for (size_t i = 0; i < s.markers.size() && i < 200; ++i) marks.array.push_back(markerJson(s, i));
  j.object["channels"] = chans;
  j.object["patterns"] = pats;
  j.object["mixer"] = mix;
  j.object["markers"] = marks;
  {  // K-281: Stage rooms, arrangements, the transport and the selection
    Json rooms = Json::makeArray();
    for (int i = 0; i < roomops::roomCount(s) && i < 200; ++i)
      rooms.array.push_back(jobj({{"room", jnum(i + 1)}, {"name", jstr(roomops::roomName(s, i))}, {"tracks", jnum(static_cast<double>(roomops::roomTracks(s, i).size()))}}));
    j.object["stageRooms"] = rooms;
    Json arr = Json::makeArray();
    for (int i = 0; i < arrangementCount(s) && i < 200; ++i)
      arr.array.push_back(jobj({{"arrangement", jnum(i + 1)}, {"name", jstr(arrangementName(s, i))}, {"current", jbool(i == s.currentArrangement)}}));
    j.object["arrangements"] = arr;
    Json t = jobj({{"playing", jbool(env.host.playing())}, {"position", env.host.songMode() ? songBeatsJ(s, env.host.position()) : beatsJ(s, env.host.position())}});
    if (const int p = s.patternIndex(env.host.currentPattern()); p >= 0) t.object["pattern"] = jnum(p + 1);
    j.object["transport"] = t;
    // K-483: the chord lane and song key, the LFO board, the Pads view and the notes
    Json h = jobj({{"chords", jnum(static_cast<double>(s.harmony.chords.size()))}, {"keyChanges", jnum(static_cast<double>(s.harmony.keys.size()))}});
    if (const HarmonyKey* k = harmony::keyAt(s.harmony, 0)) h.object["key"] = jstr(harmony::keyName(*k));
    j.object["chordLane"] = h;
    j.object["lfos"] = jnum(static_cast<double>(s.lfos.size()));
    j.object["pads"] = jobj({{"crossfader", jnum(round4(s.perform.xfade))}, {"scenes", jnum(trackmodes::sceneCount(s))}});
    j.object["projectNotes"] = jnum(static_cast<double>(s.info.comments.size()));
    j.object["appConnected"] = jbool(env.app.available());
    j.object["help"] = jstr("call help for the tool families, paths and examples");
  }
  return j;
}

Json pluginCatalogJson(const std::string& kind, const std::string& query, bool withParams) {
  Json list = Json::makeArray();
  auto add = [&](const PluginInfo& p) {
    if (!kind.empty() && kind != kindName(p.kind)) return;
    if (!query.empty()) {
      const std::string q = key(query);
      if (key(p.name).find(q) == std::string::npos && key(p.type).find(q) == std::string::npos && key(p.category).find(q) == std::string::npos &&
          key(pluginKeywords(p.type)).find(q) == std::string::npos)
        return;
    }
    Json j = jobj({{"type", jstr(p.type)},
                   {"name", jstr(p.name)},
                   {"category", jstr(p.category)},
                   {"kind", jstr(kindName(p.kind))},
                   {"parameters", jnum(static_cast<double>(p.params.size()))}});
    if (p.usesSample) j.object["usesSample"] = jbool(true);
    if (const std::string tl = pluginTagline(p.type); !tl.empty()) j.object["tagline"] = jstr(tl);
    if (const std::string kw = pluginKeywords(p.type); !kw.empty()) j.object["keywords"] = jstr(kw);
    Json pr = Json::makeArray();
    for (const auto& x : p.presets) pr.array.push_back(jstr(x.name));
    j.object["presets"] = pr;
    if (withParams) {
      Json ps = Json::makeArray();
      for (size_t k = 0; k < p.params.size(); ++k) {
        const ParamDesc& d = p.params[k];
        if (d.hidden) continue;  // no control
        Json pj = jobj({{"param", jstr(std::to_string(k + 1))}, {"name", jstr(d.name)}, {"min", jnum(d.min)}, {"max", jnum(d.max)}, {"default", jnum(d.def)}});
        if (!d.unit.empty()) pj.object["unit"] = jstr(d.unit);
        if (d.kind == ParamKind::Choice) {
          Json c = Json::makeArray();
          for (const auto& x : d.choices) c.array.push_back(jstr(x));
          pj.object["choices"] = c;
        } else if (d.kind == ParamKind::Toggle) {
          pj.object["kind"] = jstr("toggle");
        }
        ps.array.push_back(std::move(pj));
      }
      j.object["params"] = ps;
    }
    if (isHostedType(p.type)) j.object["hosted"] = jbool(true);
    list.array.push_back(std::move(j));
  };
  for (const auto& p : pluginCatalog())
    if (!p.hidden) add(p);  // K-23: kept for old projects only
  for (const PluginInfo* p : dynamicPlugins()) add(*p);
  return jobj({{"plugins", list}, {"count", jnum(static_cast<double>(list.array.size()))}});
}

namespace {

// ================================================================= tools ====

ToolResult tGetSong(Environment& env, const Json&) { return ok(projectSummary(env), "read the song"); }

ToolResult tListChannels(Environment& env, const Json&) {
  const Song& s = env.doc.song();
  Json list = Json::makeArray();
  for (size_t i = 0; i < s.channels.size(); ++i) list.array.push_back(channelJson(s, i));
  return ok(jobj({{"channels", list}}), std::to_string(s.channels.size()) + " channels");
}

ToolResult tListPatterns(Environment& env, const Json&) {
  const Song& s = env.doc.song();
  Json list = Json::makeArray();
  for (size_t i = 0; i < s.patterns.size(); ++i) list.array.push_back(patternJson(s, i));
  return ok(jobj({{"patterns", list}}), std::to_string(s.patterns.size()) + " patterns");
}

ToolResult tGetPattern(Environment& env, const Json& a) {
  const Song& s = env.doc.song();
  std::string err;
  const Pattern* p = patternAt(s, argInt(a, "pattern"), err);
  if (!p) return fail(err);
  ObjectId only = kNoId;
  if (has(a, "channel")) {
    const Channel* c = channelAt(s, argInt(a, "channel"), err);
    if (!c) return fail(err);
    only = c->id;
  }
  Json chans = Json::makeArray();
  size_t total = 0;
  bool truncated = false;
  for (size_t ci = 0; ci < s.channels.size(); ++ci) {
    const ObjectId id = s.channels[ci].id;
    if (only != kNoId && id != only) continue;
    Json cj = jobj({{"channel", jnum(static_cast<double>(ci + 1))}, {"name", jstr(s.channels[ci].name)}});
    bool any = false;
    if (auto it = p->notes.find(id); it != p->notes.end() && !it->second.empty()) {
      Json ns = Json::makeArray();
      for (const auto& n : it->second) {
        if (total >= 20000) {
          truncated = true;
          break;
        }
        ns.array.push_back(noteJson(s, n));
        ++total;
      }
      cj.object["notes"] = ns;
      any = true;
    }
    if (auto it = p->steps.find(id); it != p->steps.end() && std::any_of(it->second.begin(), it->second.end(), [](uint8_t v) { return v > 0; })) {
      Json st = Json::makeArray();
      for (uint8_t v : it->second) st.array.push_back(jnum(v));
      cj.object["steps"] = st;
      any = true;
    }
    // K-255: the lane's own grid (steps per bar), its length and what the length does.
    if (lanes::ownGrid(*p, id)) cj.object["grid"] = jnum(lanes::grid(*p, id)), any = true;
    if (const int len = lanes::length(*p, id); len > 0) {
      cj.object["length"] = jnum(len);
      cj.object["mode"] = jstr(lanes::runsOn(*p, id) ? "runOn" : "restart");
      any = true;
    }
    if (any || only != kNoId) chans.array.push_back(std::move(cj));
  }
  Json j = patternJson(s, static_cast<size_t>(s.patternIndex(p->id)));
  j.object["channels"] = chans;
  j.object["stepLengthBeats"] = beatsJ(s, s.ticksPerStep(*p));
  if (truncated) j.object["truncated"] = jbool(true);
  return ok(j, "pattern " + std::to_string(argInt(a, "pattern")));
}

ToolResult tGetPlaylist(Environment& env, const Json& a) {
  const Song& s = env.doc.song();
  const Tick from = has(a, "from") ? songTicks(s, argNum(a, "from")) : std::numeric_limits<Tick>::min();
  const Tick to = has(a, "to") ? songTicks(s, argNum(a, "to")) : std::numeric_limits<Tick>::max();
  const long long onlyTrack = argInt(a, "track", 0);
  const size_t limit = static_cast<size_t>(argInt(a, "limit", 500));
  std::vector<const Clip*> v;
  for (const auto& c : s.playlist) {
    const Tick end = c.start + s.clipLength(c);
    if (end <= from || c.start >= to) continue;  // ends after `from`, starts before `to` (as the schema says)
    if (onlyTrack > 0 && c.track + 1 != onlyTrack) continue;
    v.push_back(&c);
  }
  std::stable_sort(v.begin(), v.end(), [](const Clip* x, const Clip* y) { return x->start != y->start ? x->start < y->start : x->track < y->track; });
  Json clips = Json::makeArray();
  std::vector<bool> used(s.tracks.size(), false);
  for (const Clip* c : v) {
    if (static_cast<size_t>(c->track) < used.size()) used[static_cast<size_t>(c->track)] = true;
    if (clips.array.size() >= limit) continue;
    Json j = jobj({{"clip", jnum(c->id)},
                   {"kind", jstr(clipKindName(c->kind))},
                   {"track", jnum(c->track + 1)},
                   {"start", songBeatsJ(s, c->start)},
                   {"length", beatsJ(s, s.clipLength(*c))}});
    if (c->muted) j.object["muted"] = jbool(true);
    if (c->loop) j.object["loop"] = jbool(true);  // K-114
    if (c->kind == ClipKind::Pattern) {
      j.object["pattern"] = jnum(patternNumber(s, c->pattern));
      if (const Pattern* p = s.pattern(c->pattern)) j.object["name"] = jstr(p->name);
    } else if (c->kind == ClipKind::Audio) {
      j.object["channel"] = jnum(channelNumber(s, c->source));
    } else {
      for (size_t k = 0; k < s.automations.size(); ++k)
        if (s.automations[k].id == c->source) j.object["automation"] = jnum(static_cast<double>(k + 1)), j.object["name"] = jstr(s.automations[k].name);
    }
    clips.array.push_back(std::move(j));
  }
  Json tracks = Json::makeArray();
  for (size_t t = 0; t < s.tracks.size(); ++t)
    if (used[t] || !s.tracks[t].name.empty() || s.tracks[t].muted)
      tracks.array.push_back(jobj({{"track", jnum(static_cast<double>(t + 1))}, {"name", jstr(playlistTrackName(s, t))}, {"muted", jbool(s.tracks[t].muted)}}));
  Json j = jobj({{"tracks", tracks}, {"clips", clips}, {"totalClips", jnum(static_cast<double>(v.size()))}, {"trackCount", jnum(static_cast<double>(s.tracks.size()))}});
  if (v.size() > limit) j.object["truncated"] = jbool(true);
  return ok(j, std::to_string(v.size()) + " clips");
}

ToolResult tGetMixer(Environment& env, const Json& a) {
  const Song& s = env.doc.song();
  Json list = Json::makeArray();
  if (has(a, "mixer")) {
    std::string err;
    if (!mixerAt(s, argInt(a, "mixer"), err)) return fail(err);
    list.array.push_back(mixerJson(s, static_cast<size_t>(argInt(a, "mixer"))));
  } else {
    const bool all = argBool(a, "all");
    for (size_t i = 0; i < s.mixer.size(); ++i)
      if (all || mixerUsed(s, i)) list.array.push_back(mixerJson(s, i));
  }
  return ok(jobj({{"tracks", list}, {"trackCount", jnum(static_cast<double>(s.mixer.size()))}}), "mixer");
}

ToolResult tGetParameters(Environment& env, const Json& a) {
  const Song& s = env.doc.song();
  ParamTarget t;
  std::string err;
  if (!targetOf(s, a, t, err)) return fail(err);
  const std::string q = key(argStr(a, "query"));
  const size_t offset = static_cast<size_t>(argInt(a, "offset", 0)), limit = static_cast<size_t>(argInt(a, "limit", 200));
  Json list = Json::makeArray();
  size_t matched = 0;
  const char* now = renamedParam(pluginTypeOf(s, t), argStr(a, "query"));  // K-583: asked for by the name it had before
  for (const auto& [n, id] : paramsOf(s, t)) {
    if (!q.empty()) {
      auto d = describeParam(s, id);
      if (key(n).find(q) == std::string::npos && (!d || (key(d->name).find(q) == std::string::npos && !(now && d->name == now)))) continue;
    }
    if (matched++ < offset || list.array.size() >= limit) continue;
    list.array.push_back(paramJson(s, n, id));
  }
  Json j = jobj({{"params", list}, {"total", jnum(static_cast<double>(matched))}});
  if (t.kind == ParamTarget::Channel) j.object["plugin"] = jstr(s.channel(t.owner)->plugin.type);
  if (t.kind == ParamTarget::Slot) j.object["plugin"] = jstr(s.mixerTrack(t.owner)->slots[static_cast<size_t>(t.slot)].plugin.type);
  return ok(j, std::to_string(matched) + " parameters");
}

ToolResult tGetAutomation(Environment& env, const Json& a) {
  const Song& s = env.doc.song();
  Json list = Json::makeArray();
  const long long only = argInt(a, "automation", 0);
  if (only > static_cast<long long>(s.automations.size())) return fail("no automation clip " + std::to_string(only));
  for (size_t i = 0; i < s.automations.size(); ++i) {
    if (only > 0 && static_cast<long long>(i + 1) != only) continue;
    const AutomationClip& ac = s.automations[i];
    const ParamId target{ac.owner, ac.index};
    Json pts = Json::makeArray();
    if (only > 0 || s.automations.size() <= 20)
      for (size_t k = 0; k < ac.points.size() && k < 5000; ++k)
        pts.array.push_back(jobj({{"position", beatsJ(s, ac.points[k].pos)}, {"value", jnum(round4(ac.points[k].value))}}));
    int placed = 0;
    for (const auto& c : s.playlist) placed += c.kind == ClipKind::Automation && c.source == ac.id;
    Json j = jobj({{"automation", jnum(static_cast<double>(i + 1))},
                   {"name", jstr(ac.name)},
                   {"target", jstr(paramDisplayName(s, target))},
                   {"pointCount", jnum(static_cast<double>(ac.points.size()))},
                   {"placements", jnum(placed)}});
    if (!pts.array.empty()) j.object["points"] = pts;
    list.array.push_back(std::move(j));
  }
  return ok(jobj({{"automation", list}}), std::to_string(list.array.size()) + " automation clips");
}

ToolResult tGetMarkers(Environment& env, const Json&) {
  const Song& s = env.doc.song();
  Json list = Json::makeArray();
  for (size_t i = 0; i < s.markers.size(); ++i) list.array.push_back(markerJson(s, i));
  return ok(jobj({{"markers", list}}), std::to_string(s.markers.size()) + " markers");
}

ToolResult tCatalog(Environment&, const Json& a) {
  Json j = pluginCatalogJson(argStr(a, "kind"), argStr(a, "query"), argBool(a, "includeParams"));
  return ok(j, "plugin catalogue");
}

ToolResult tPresets(Environment& env, const Json& a) {
  const std::string type = argStr(a, "type");
  const PluginInfo* p = findPlugin(type);
  if (!p) return fail("unknown plugin type \"" + type + "\" (see list_plugin_catalog)");
  Json factory = Json::makeArray(), user = Json::makeArray();
  for (const auto& x : p->presets) factory.array.push_back(jstr(x.name));
  if (!env.presetRoot.empty())
    for (const auto& e : listPresets(env.presetRoot, type)) {
      if (user.array.size() >= 2000) break;
      user.array.push_back(jstr(e.folder.empty() ? e.name : e.folder + "/" + e.name));
    }
  return ok(jobj({{"type", jstr(type)}, {"factory", factory}, {"user", user}}), "presets of " + type);
}

ToolResult tHistory(Environment& env, const Json&) {
  const UndoStack& h = env.doc.history();
  const auto labels = h.labels();
  Json steps = Json::makeArray();
  const size_t first = labels.size() > 30 ? labels.size() - 30 : 0;
  for (size_t i = first; i < labels.size(); ++i)
    steps.array.push_back(jobj({{"step", jnum(static_cast<double>(i + 1))}, {"label", jstr(labels[i])}, {"done", jbool(i < h.position())}}));
  return ok(jobj({{"steps", steps},
                  {"position", jnum(static_cast<double>(h.position()))},
                  {"undo", jstr(h.undoLabel())},
                  {"redo", jstr(h.redoLabel())},
                  {"modified", jbool(env.doc.modified())}}),
            "history");
}

// ------------------------------------------------------------------ edits ----

// K-151: a groove object as get_song / set_song use it.
Json grooveJ(const SongGroove& g) {
  Json t = Json::makeArray(), v = Json::makeArray();
  for (float x : g.shape.timing) t.array.push_back(jnum(round4(x)));
  for (float x : g.shape.velocity) v.array.push_back(jnum(round4(x)));
  return jobj({{"grid", jstr(groove::gridKey(g.shape.grid))}, {"cycle", jnum(g.shape.cycle)}, {"timing", t}, {"velocity", v},
               {"accent", jnum(round4(g.accent))}});
}

ToolResult tSwingPresets(Environment& env, const Json&) {
  Json factory = Json::makeArray(), user = Json::makeArray();
  for (const auto& p : groove::factoryPresets())
    factory.array.push_back(jobj({{"name", jstr(p.name)}, {"feel", jstr(groove::feelText(p.shape, p.amount))}}));
  if (!env.presetRoot.empty())
    for (const auto& p : groove::listUserPresets(env.presetRoot)) {
      if (user.array.size() >= 2000) break;
      user.array.push_back(jobj({{"name", jstr(p.folder.empty() ? p.name : p.folder + "/" + p.name)}, {"feel", jstr(groove::feelText(p.shape, p.amount))}}));
    }
  const Song& s = env.doc.song();
  return ok(jobj({{"current", jstr(s.groove.preset)}, {"groove", grooveJ(s.groove)}, {"factory", factory}, {"user", user}}), "swing presets");
}

ToolResult tSetSong(Environment& env, const Json& a) {
  Document& d = env.doc;
  std::vector<std::string> done;
  if (has(a, "swingPreset")) {  // K-151: first, so a swing given too sets the amount after it
    groove::Preset p;
    const std::string name = argStr(a, "swingPreset");
    if (!groove::findPreset(env.presetRoot, name, p)) return fail("no swing preset \"" + name + "\" (see list_swing_presets)");
    d.editSong("swing preset: " + p.name, [&p](Song& x) { groove::apply(x, p); });
    done.push_back("swing preset");
  }
  if (const Json* g = a.find("groove"); g && g->is(Json::Type::Object)) {
    SongGroove sg = d.song().groove;
    if (g->find("grid")) sg.shape.grid = groove::gridFromKey(g->text("grid"));
    if (g->find("cycle")) sg.shape.cycle = static_cast<int>(argInt(*g, "cycle", sg.shape.cycle));
    auto floats = [](const Json* arr, std::vector<float>& out) {
      if (!arr || !arr->is(Json::Type::Array)) return;
      out.clear();
      for (const Json& x : arr->array) out.push_back(x.is(Json::Type::Number) ? static_cast<float>(x.number) : 0.0f);
    };
    floats(g->find("timing"), sg.shape.timing);
    floats(g->find("velocity"), sg.shape.velocity);
    if (g->find("accent")) sg.accent = static_cast<float>(argNum(*g, "accent"));
    if (!groove::validCycle(sg.shape.cycle)) return fail("groove cycle must be 2, 3, 4, 6, 8, 12 or 16");
    sg.preset.clear();
    groove::normalize(sg);
    d.editSong("swing groove", [&sg](Song& x) { x.groove = sg; });
    done.push_back("groove");
  }
  if (has(a, "tempo")) {
    d.setParam(songParam(SongParam::Tempo), argNum(a, "tempo"), false);
    done.push_back("tempo");
  }
  if (has(a, "swing")) {
    d.setParam(songParam(SongParam::Swing), argNum(a, "swing"), false);
    done.push_back("swing");
  }
  if (has(a, "masterPitch")) {
    d.setParam(songParam(SongParam::MasterPitch), argNum(a, "masterPitch"), false);
    done.push_back("master pitch");
  }
  if (has(a, "numerator") || has(a, "denominator")) {
    const int num = static_cast<int>(argInt(a, "numerator", d.song().timeSigNum)), den = static_cast<int>(argInt(a, "denominator", d.song().timeSigDen));
    if (!d.setTimeSignature(num, den)) return fail("time signature must be 1..16 over 2, 4, 8 or 16");
    done.push_back("time signature");
  }
  if (has(a, "title") || has(a, "author") || has(a, "genre") || has(a, "comments")) {
    SongInfo info = d.song().info;
    info.title = clipName(argStr(a, "title", info.title));
    info.author = clipName(argStr(a, "author", info.author));
    info.genre = clipName(argStr(a, "genre", info.genre));
    info.comments = argStr(a, "comments", info.comments);
    d.setInfo(info);
    done.push_back("song info");
  }
  if (done.empty())
    return fail("nothing to change: give tempo, numerator / denominator, swing, swingPreset, groove, masterPitch, title, author, genre or comments");
  std::string sum;
  for (const auto& x : done) sum += (sum.empty() ? "" : ", ") + x;
  Json j = projectSummary(env);
  return ok(jobj({{"tempo", j.object["tempo"]},
                  {"timeSignature", j.object["timeSignature"]},
                  {"swing", j.object["swing"]},
                  {"swingPreset", j.object["swingPreset"]},
                  {"groove", grooveJ(d.song().groove)},
                  {"title", j.object["title"]}}),
            "set " + sum);
}

bool applyChannelEdits(Environment& env, ObjectId id, const Json& a, std::string& err) {
  Document& d = env.doc;
  if (has(a, "plugin")) {
    const std::string type = argStr(a, "plugin");
    if (!pluginOfKind(type, PluginKind::Generator, err)) return false;
    if (d.song().channel(id)->plugin.type != type) d.setChannelPlugin(id, type);
  }
  if (has(a, "preset")) {
    PluginState st;
    if (!presetByName(env, d.song().channel(id)->plugin.type, argStr(a, "preset"), st, err)) return false;
    d.editChannel(id, "load preset", [&](Channel& c) {
      std::string keep = c.plugin.data;
      c.plugin = st;
      if (c.plugin.data.empty()) c.plugin.data = keep;
    });
  }
  if (has(a, "name")) d.renameChannel(id, clipName(argStr(a, "name")));
  if (has(a, "color")) {
    Rgb col;
    if (!parseColor(argStr(a, "color"), col)) {
      err = "color must be \"#RRGGBB\"";
      return false;
    }
    d.editChannel(id, "channel colour", [col](Channel& c) { c.color = col; });
  }
  if (has(a, "volume")) d.setParam(channelParam(id, ChannelParam::Volume), argNum(a, "volume"), false);
  if (has(a, "pan")) d.setParam(channelParam(id, ChannelParam::Pan), argNum(a, "pan"), false);
  if (has(a, "pitch")) d.setParam(channelParam(id, ChannelParam::Pitch), argNum(a, "pitch") * 100.0, false);  // semitones
  if (has(a, "pitchCents")) d.setParam(channelParam(id, ChannelParam::Pitch), argNum(a, "pitchCents"), false);
  if (has(a, "muted")) d.setParam(channelParam(id, ChannelParam::Mute), argBool(a, "muted") ? 1.0 : 0.0, false);
  if (has(a, "mixer")) {
    const MixerTrack* m = mixerAt(d.song(), argInt(a, "mixer"), err);
    if (!m) return false;
    d.routeChannel(id, m->id);
  }
  return true;
}

ToolResult tAddChannel(Environment& env, const Json& a) {
  Document& d = env.doc;
  if (d.song().channels.size() >= kMaxChannels) return fail("too many channels");
  std::string err, sample;
  // K-483: an audio file becomes a Sampler channel, as a file dropped on the rack does.
  if (has(a, "sample") && !readableAudio(env, argStr(a, "sample"), sample, err)) return fail(err);
  const std::string type = argStr(a, "plugin", sample.empty() ? "gl.synth" : "gl.sampler");
  const PluginInfo* p = pluginOfKind(type, PluginKind::Generator, err);
  if (!p) return fail(err);
  if (!sample.empty() && !p->usesSample) return fail(type + " plays no sample: leave plugin out (a Sampler) or pick one that loads audio");
  const std::string name = clipName(argStr(a, "name", sample.empty() ? p->name : fs::path(sample).stem().string()));
  int at = -1;
  if (has(a, "position")) {
    const long long pos = argInt(a, "position");
    if (pos < 1 || pos > static_cast<long long>(d.song().channels.size()) + 1) return fail("position out of range");
    at = static_cast<int>(pos - 1);
  }
  const ObjectId id = d.addChannel(name, type, at);
  if (id == kNoId) return fail("could not add the channel");
  if (!sample.empty()) d.editChannel(id, "", [&](Channel& c) { c.plugin.data = sample; });
  Json rest = a;
  rest.object.erase("plugin");
  rest.object.erase("name");
  rest.object.erase("sample");
  if (!applyChannelEdits(env, id, rest, err)) return fail(err);
  const int n = channelNumber(d.song(), id);
  return ok(channelJson(d.song(), static_cast<size_t>(n - 1)), "added channel " + std::to_string(n) + " \"" + name + "\" (" + type + ")");
}

ToolResult tEditChannel(Environment& env, const Json& a) {
  std::string err;
  const Channel* c = channelAt(env.doc.song(), argInt(a, "channel"), err);
  if (!c) return fail(err);
  const ObjectId id = c->id;
  if (!applyChannelEdits(env, id, a, err)) return fail(err);
  const int n = channelNumber(env.doc.song(), id);
  return ok(channelJson(env.doc.song(), static_cast<size_t>(n - 1)), "edited channel " + std::to_string(n));
}

ToolResult tRemoveChannel(Environment& env, const Json& a) {
  std::string err;
  const Channel* c = channelAt(env.doc.song(), argInt(a, "channel"), err);
  if (!c) return fail(err);
  const std::string name = c->name;
  if (!env.doc.removeChannel(c->id)) return fail("could not remove the channel");
  return ok(jobj({{"removed", jstr(name)}, {"channels", jnum(static_cast<double>(env.doc.song().channels.size()))}}), "removed channel \"" + name + "\"");
}

ToolResult tAddPattern(Environment& env, const Json& a) {
  Document& d = env.doc;
  if (d.song().patterns.size() >= static_cast<size_t>(kMaxPatterns)) return fail("too many patterns");
  const std::string name = clipName(argStr(a, "name", ops::nextPatternName(d.song())));
  const ObjectId id = d.addPattern(name, static_cast<int>(argInt(a, "bars", 1)), static_cast<int>(argInt(a, "stepsPerBar", 16)));
  if (id == kNoId) return fail("could not add the pattern");
  const int n = patternNumber(d.song(), id);
  return ok(patternJson(d.song(), static_cast<size_t>(n - 1)), "added pattern " + std::to_string(n) + " \"" + name + "\"");
}

ToolResult tEditPattern(Environment& env, const Json& a) {
  Document& d = env.doc;
  std::string err;
  const Pattern* p = patternAt(d.song(), argInt(a, "pattern"), err);
  if (!p) return fail(err);
  const ObjectId id = p->id;
  if (has(a, "name")) d.renamePattern(id, clipName(argStr(a, "name")));
  if (has(a, "bars") || has(a, "stepsPerBar"))
    if (!d.setPatternLength(id, static_cast<int>(argInt(a, "bars", p->bars)), static_cast<int>(argInt(a, "stepsPerBar", p->stepsPerBar))))
      return fail("invalid pattern length");
  if (has(a, "color")) {
    Rgb col;
    if (!parseColor(argStr(a, "color"), col)) return fail("color must be \"#RRGGBB\"");
    d.editPattern(id, "pattern colour", [col](Pattern& x) { x.color = col; });
  }
  if (has(a, "meter")) {  // K-179: "6/8", or "song" to follow the song's meter
    const std::string m = argStr(a, "meter");
    int num = 0, den = 0;
    if (m != "song" && (std::sscanf(m.c_str(), "%d/%d", &num, &den) != 2 || num < 1 || num > 16 || (den != 2 && den != 4 && den != 8 && den != 16)))
      return fail("meter must be \"song\" or like \"6/8\" (1..16 over 2, 4, 8 or 16)");
    if (!meter::setPatternMeter(d, id, num, den)) return fail("could not set the pattern meter");
  }
  const int n = patternNumber(d.song(), id);
  return ok(patternJson(d.song(), static_cast<size_t>(n - 1)), "edited pattern " + std::to_string(n));
}

ToolResult tRemovePattern(Environment& env, const Json& a) {
  std::string err;
  const Pattern* p = patternAt(env.doc.song(), argInt(a, "pattern"), err);
  if (!p) return fail(err);
  const std::string name = p->name;
  if (!env.doc.removePattern(p->id)) return fail("could not remove the pattern");
  return ok(jobj({{"removed", jstr(name)}}), "removed pattern \"" + name + "\"");
}

// K-603: a note written again keeps what is not named of its word: all of it without "word", how it is sung ("sounds") while the
// word is the same. The same note is the one at its start and pitch; of several there, the first is the first, and so on.
static void keepWords(const std::vector<Note>& had, const Json& in, std::vector<Note>& notes) {
  std::map<std::pair<Tick, int>, std::vector<const Note*>> at;
  if (std::none_of(had.begin(), had.end(), [](const Note& n) { return !n.word.empty(); })) return;
  for (const Note& n : had) at[{n.start, n.pitch}].push_back(&n);
  std::map<std::pair<Tick, int>, size_t> seen;
  for (size_t i = 0; i < notes.size(); ++i) {
    const std::pair<Tick, int> key{notes[i].start, notes[i].pitch};
    const size_t nth = seen[key]++;
    const auto it = at.find(key);
    if (it == at.end() || nth >= it->second.size()) continue;
    const NoteWord& old = it->second[nth]->word;
    NoteWord& w = notes[i].word;
    const Json& given = in.array[i];
    if (has(given, "word") && w.text.empty()) continue;  // (taken away)
    if (!has(given, "word")) {
      w.text = old.text;
      if (!has(given, "goesOn")) w.goesOn = old.goesOn;
    }
    if (!has(given, "sounds") && w.text == old.text) w.sounds = old.sounds;
  }
}

ToolResult tSetNotes(Environment& env, const Json& a) {
  Document& d = env.doc;
  const Song& s = d.song();
  std::string err;
  const Pattern* p = patternAt(s, argInt(a, "pattern"), err);
  if (!p) return fail(err);
  const Channel* c = channelAt(s, argInt(a, "channel"), err);
  if (!c) return fail(err);
  const Json* in = a.find("notes");
  if (in->array.size() > env.maxNotesPerCall) return fail("too many notes in one call");
  std::vector<Note> notes;
  const std::string mode = argStr(a, "mode", "replace");
  if (mode == "add")
    if (auto it = p->notes.find(c->id); it != p->notes.end()) notes = it->second;
  for (const auto& n : in->array) {
    notes.push_back(noteFromArgs(s, n));
    if (const Json* w = n.find("writtenAs"); w && !spelling::counts(notes.back()))  // K-657
      return fail("writtenAs must name the note's own pitch, like \"Db\" or \"C#\" for 61: " + (w->is(Json::Type::String) ? "\"" + w->str.substr(0, 16) + "\"" : std::string("this")) +
                  " is not pitch " + std::to_string(notes.back().pitch));
  }
  if (mode != "add")
    if (auto it = p->notes.find(c->id); it != p->notes.end()) keepWords(it->second, *in, notes);
  const size_t count = notes.size();
  const ObjectId pid = p->id, cid = c->id;
  if (!d.setNotes(pid, cid, std::move(notes), "edit notes")) return fail("could not set the notes");
  return ok(jobj({{"pattern", jnum(patternNumber(d.song(), pid))}, {"channel", jnum(channelNumber(d.song(), cid))}, {"notes", jnum(static_cast<double>(count))}}),
            std::to_string(in->array.size()) + " notes (" + mode + ") in pattern " + std::to_string(argInt(a, "pattern")) + ", channel " +
                std::to_string(argInt(a, "channel")));
}

ToolResult tSetSteps(Environment& env, const Json& a) {
  Document& d = env.doc;
  const Song& s = d.song();
  std::string err;
  const Pattern* p = patternAt(s, argInt(a, "pattern"), err);
  if (!p) return fail(err);
  const Channel* c = channelAt(s, argInt(a, "channel"), err);
  if (!c) return fail(err);
  std::vector<uint8_t> row;
  for (const auto& v : a.find("steps")->array) row.push_back(static_cast<uint8_t>(std::clamp<long long>(std::llround(v.number), 0, 127)));
  const size_t n = static_cast<size_t>(lanes::steps(*p, c->id));  // K-255: a row on its own grid has its own count
  if (row.size() > n) row.resize(n);
  const size_t on = static_cast<size_t>(std::count_if(row.begin(), row.end(), [](uint8_t v) { return v > 0; }));
  if (!d.setSteps(p->id, c->id, row)) return fail("could not set the steps");
  return ok(jobj({{"steps", jnum(static_cast<double>(row.size()))}, {"active", jnum(static_cast<double>(on))}, {"patternSteps", jnum(static_cast<double>(n))}}),
            std::to_string(on) + " steps in pattern " + std::to_string(argInt(a, "pattern")));
}

// K-255: a channel's lane in a pattern: its own grid, its length and what the length does.
ToolResult tSetLane(Environment& env, const Json& a) {
  Document& d = env.doc;
  std::string err;
  const Pattern* p = patternAt(d.song(), argInt(a, "pattern"), err);
  if (!p) return fail(err);
  const Channel* c = channelAt(d.song(), argInt(a, "channel"), err);
  if (!c) return fail(err);
  const ObjectId pid = p->id, cid = c->id;
  d.beginGroup("set lane");
  if (has(a, "grid")) {
    const std::string how = argStr(a, "regrid", "nearest");
    lanes::setGrid(d, pid, {cid}, static_cast<int>(argInt(a, "grid")), how == "order" ? lanes::Regrid::Order : lanes::Regrid::Nearest);
  }
  if (has(a, "mode")) {
    const std::string m = argStr(a, "mode");
    if (m != "restart" && m != "runOn") {
      d.endGroup();
      return fail("mode must be \"restart\" or \"runOn\"");
    }
    lanes::setMode(d, pid, {cid}, m == "runOn" ? LaneMode::RunOn : LaneMode::Restart);
  }
  if (has(a, "length")) lanes::setLength(d, pid, {cid}, static_cast<int>(argInt(a, "length")));
  d.endGroup();
  const Pattern* q = d.song().pattern(pid);
  if (!q) return fail("the pattern is gone");
  return ok(jobj({{"grid", jnum(lanes::grid(*q, cid))},
                  {"ownGrid", jbool(lanes::ownGrid(*q, cid))},
                  {"steps", jnum(lanes::steps(*q, cid))},
                  {"length", jnum(lanes::length(*q, cid))},
                  {"mode", jstr(lanes::mode(*q, cid) == LaneMode::RunOn ? "runOn" : "restart")},
                  {"linesUpAfterBars", jnum(static_cast<double>(lanes::lineUpBars(d.song(), *q)))}}),
            "lane of channel " + std::to_string(argInt(a, "channel")) + " in pattern " + std::to_string(argInt(a, "pattern")));
}

ToolResult tAddClip(Environment& env, const Json& a) {
  Document& d = env.doc;
  const Song& s = d.song();
  if (s.playlist.size() >= kMaxClips) return fail("too many clips");
  std::string err;
  const Pattern* p = patternAt(s, argInt(a, "pattern"), err);
  if (!p) return fail(err);
  const Tick len = has(a, "length") ? toTicks(s, argNum(a, "length")) : 0;
  const ObjectId id = d.addClip(p->id, static_cast<int>(argInt(a, "track") - 1), songTicks(s, argNum(a, "start")), len);
  if (id == kNoId) return fail("could not add the clip");
  if (has(a, "loop") && argBool(a, "loop")) d.editSong("loop clip", [id](Song& x) { setClipsLoop(x, {id}, true); });  // K-114
  return ok(jobj({{"clip", jnum(id)}}), "pattern clip on track " + std::to_string(argInt(a, "track")) + " at beat " + dump(jnum(argNum(a, "start"))));
}

ToolResult tEditClip(Environment& env, const Json& a) {
  Document& d = env.doc;
  const ObjectId id = static_cast<ObjectId>(argInt(a, "clip"));
  const Clip* c = d.song().clip(id);
  if (!c) return fail("no clip with id " + std::to_string(argInt(a, "clip")) + " (get_playlist lists them)");
  if (has(a, "track") || has(a, "start")) {
    const int track = has(a, "track") ? static_cast<int>(argInt(a, "track") - 1) : c->track;
    const Tick start = has(a, "start") ? songTicks(d.song(), argNum(a, "start")) : c->start;
    if (!d.moveClip(id, track, start)) return fail("could not move the clip");
  }
  if (has(a, "length") && !d.setClipLength(id, toTicks(d.song(), argNum(a, "length")))) return fail("could not change the length");
  if (has(a, "muted")) {
    const bool m = argBool(a, "muted");
    d.editClip(id, m ? "mute clip" : "unmute clip", [m](Clip& x) { x.muted = m; });
  }
  if (has(a, "loop")) {  // K-114
    const bool on = argBool(a, "loop");
    d.editSong(on ? "loop clip" : "stop looping clip", [id, on](Song& x) { setClipsLoop(x, {id}, on); });
  }
  const Song& s = d.song();
  c = s.clip(id);
  return ok(jobj({{"clip", jnum(id)}, {"track", jnum(c->track + 1)}, {"start", songBeatsJ(s, c->start)}, {"length", beatsJ(s, s.clipLength(*c))}, {"muted", jbool(c->muted)},
                  {"loop", jbool(c->loop)}}),
            "edited clip " + std::to_string(id));
}

ToolResult tRemoveClip(Environment& env, const Json& a) {
  const ObjectId id = static_cast<ObjectId>(argInt(a, "clip"));
  if (!env.doc.song().clip(id)) return fail("no clip with id " + std::to_string(argInt(a, "clip")));
  if (!env.doc.removeClip(id)) return fail("could not remove the clip");
  return ok(jobj({{"removed", jnum(id)}}), "removed clip " + std::to_string(id));
}

ToolResult tAddAutomation(Environment& env, const Json& a) {
  Document& d = env.doc;
  if (d.song().automations.size() >= kMaxAutomation) return fail("too many automation clips");
  ParamId target;
  std::string err;
  std::string note;
  if (!resolveParam(d.song(), a, target, err, &note)) return fail(err);
  std::vector<AutoPoint> pts;
  for (const auto& p : a.find("points")->array) {
    AutoPoint x;
    x.pos = std::max<Tick>(0, toTicks(d.song(), argNum(p, "position")));
    x.value = static_cast<float>(std::clamp(argNum(p, "value"), 0.0, 1.0));
    x.tension = static_cast<float>(std::clamp(argNum(p, "tension"), -1.0, 1.0));  // K-281
    if (has(p, "shape")) {
      static const char* shapes[] = {"curve", "s_curve", "hold", "stairs", "smooth", "pulse", "wave", "curve2", "curve3", "s_curve2", "s_curve3", "half_sine", "smooth_stairs"};
      for (size_t k = 0; k < sizeof shapes / sizeof shapes[0]; ++k)
        if (argStr(p, "shape") == shapes[k]) x.shape = static_cast<AutoShape>(k);
    }
    pts.push_back(x);
  }
  std::stable_sort(pts.begin(), pts.end(), [](const AutoPoint& x, const AutoPoint& y) { return x.pos < y.pos; });
  const std::string name = clipName(argStr(a, "name", paramDisplayName(d.song(), target)));
  ObjectId aid = kNoId;
  d.editSong("add automation clip", [&](Song& s) {
    AutomationClip ac;
    ac.id = aid = s.allocateId();
    ac.name = name;
    ac.owner = target.owner;
    ac.index = target.index;
    ac.points = pts;
    s.automations.push_back(ac);
  });
  Json j = jobj({{"automation", jnum(static_cast<double>(d.song().automations.size()))}, {"target", jstr(paramDisplayName(d.song(), target))}});
  if (!note.empty()) j.object["note"] = jstr(note);
  if (has(a, "track")) {
    if (d.song().playlist.size() >= kMaxClips) return fail("too many clips");
    const int track = static_cast<int>(argInt(a, "track") - 1);
    const Tick start = songTicks(d.song(), argNum(a, "start", 0));
    const Tick len = has(a, "length") ? toTicks(d.song(), argNum(a, "length")) : 0;
    ObjectId cid = kNoId;
    d.editSong("add automation clip", [&](Song& s) {
      Clip c;
      c.id = cid = s.allocateId();
      c.kind = ClipKind::Automation;
      c.source = aid;
      c.track = track;
      c.start = start;
      c.length = len;
      s.playlist.push_back(c);
      if (static_cast<size_t>(track) >= s.tracks.size()) s.tracks.resize(static_cast<size_t>(track) + 1);
    });
    j.object["clip"] = jnum(cid);
  }
  return ok(j, "automation of " + paramDisplayName(d.song(), target) + " (" + std::to_string(pts.size()) + " points)");
}

ToolResult tAddPlugin(Environment& env, const Json& a) {
  Document& d = env.doc;
  std::string err;
  const MixerTrack* m = mixerAt(d.song(), argInt(a, "mixer"), err);
  if (!m) return fail(err);
  const std::string type = argStr(a, "plugin");
  if (!pluginOfKind(type, PluginKind::Effect, err)) return fail(err);
  int slot = -1;
  if (has(a, "slot")) {
    slot = static_cast<int>(argInt(a, "slot") - 1);
  } else {
    slot = fxslots::firstFree(*m, true);  // K-525: a full track grows (up to 50 slots)
    if (slot < 0) return fail("all 50 effect slots of this mixer track are in use: give a slot to replace");
  }
  const ObjectId mid = m->id;
  if (!d.setSlotPlugin(mid, slot, type)) return fail("could not load the effect");
  if (has(a, "preset")) {
    PluginState st;
    if (!presetByName(env, type, argStr(a, "preset"), st, err)) return fail(err);
    d.editMixerTrack(mid, "load preset", [&](MixerTrack& t) { t.slots[static_cast<size_t>(slot)].plugin = st; });
  }
  return ok(jobj({{"mixer", jnum(argInt(a, "mixer"))}, {"slot", jnum(slot + 1)}, {"plugin", jstr(type)}, {"pluginName", jstr(pluginName(type))}}),
            pluginName(type) + " on mixer " + std::to_string(argInt(a, "mixer")) + " slot " + std::to_string(slot + 1));
}

ToolResult tRemovePlugin(Environment& env, const Json& a) {
  Document& d = env.doc;
  std::string err;
  const MixerTrack* m = mixerAt(d.song(), argInt(a, "mixer"), err);
  if (!m) return fail(err);
  const size_t k = static_cast<size_t>(argInt(a, "slot") - 1);
  if (k >= m->slots.size() || m->slots[k].plugin.empty()) return fail("that effect slot is empty");
  const std::string type = m->slots[k].plugin.type;
  if (!d.setSlotPlugin(m->id, static_cast<int>(k), "")) return fail("could not remove the effect");
  return ok(jobj({{"removed", jstr(type)}}), "removed " + pluginName(type) + " from mixer " + std::to_string(argInt(a, "mixer")));
}

ToolResult tSetParameter(Environment& env, const Json& a) {
  Document& d = env.doc;
  ParamId id;
  std::string err, note;
  if (!resolveParam(d.song(), a, id, err, &note)) return fail(err);
  auto desc = describeParam(d.song(), id);
  double v = argNum(a, "value");
  if (argBool(a, "normalized")) v = desc->fromNormalized(std::clamp(v, 0.0, 1.0));
  if (!d.setParam(id, v, false)) return fail("could not set the parameter");
  Json j = paramJson(d.song(), argStr(a, "param"), id);
  if (!note.empty()) j.object["note"] = jstr(note);
  return ok(j, paramDisplayName(d.song(), id) + " = " + j.text("display"));
}

ToolResult tEditMixerTrack(Environment& env, const Json& a) {
  Document& d = env.doc;
  std::string err;
  const MixerTrack* m = mixerAt(d.song(), argInt(a, "mixer"), err);
  if (!m) return fail(err);
  const ObjectId id = m->id;
  if (has(a, "name")) {
    const std::string n = clipName(argStr(a, "name"));
    d.editMixerTrack(id, "rename mixer track", [&n](MixerTrack& t) { t.name = n; });
  }
  if (has(a, "volume")) d.setParam(mixerParam(id, MixerParam::Volume), argNum(a, "volume"), false);
  if (has(a, "pan")) d.setParam(mixerParam(id, MixerParam::Pan), argNum(a, "pan"), false);
  if (has(a, "muted")) d.setParam(mixerParam(id, MixerParam::Mute), argBool(a, "muted") ? 1.0 : 0.0, false);
  if (has(a, "solo")) {
    const bool on = argBool(a, "solo");
    d.editMixerTrack(id, "solo", [on](MixerTrack& t) { t.solo = on; });
  }
  if (has(a, "routeTo")) {
    const MixerTrack* dest = mixerAt(d.song(), argInt(a, "routeTo"), err);
    if (!dest) return fail(err);
    if (dest->id == id) return fail("a track cannot route to itself");
    if (!canRoute(d.song(), id, dest->id)) return fail("that route would make a loop");
    const ObjectId to = dest->id;
    d.editMixerTrack(id, "route", [to](MixerTrack& t) {
      t.sends.clear();
      Send snd;
      snd.to = to;
      t.sends.push_back(snd);
    });
  }
  const int n = d.song().mixerIndex(id);
  return ok(mixerJson(d.song(), static_cast<size_t>(n)), "edited mixer track " + std::to_string(n));
}

ToolResult tAddMarker(Environment& env, const Json& a) {
  Document& d = env.doc;
  if (d.song().markers.size() >= kMaxMarkers) return fail("too many markers");
  Marker m;
  m.pos = std::max<Tick>(0, songTicks(d.song(), argNum(a, "position")));
  m.name = clipName(argStr(a, "name", "Marker"));
  if (has(a, "numerator") || has(a, "denominator")) {
    m.timeSigNum = static_cast<int>(argInt(a, "numerator", 4));
    m.timeSigDen = static_cast<int>(argInt(a, "denominator", 4));
  }
  d.editSong("add marker", [&m](Song& s) {
    s.markers.push_back(m);
    std::stable_sort(s.markers.begin(), s.markers.end(), [](const Marker& x, const Marker& y) { return x.pos < y.pos; });
  });
  int at = 0;
  for (size_t i = 0; i < d.song().markers.size(); ++i)
    if (d.song().markers[i] == m) at = static_cast<int>(i + 1);
  return ok(jobj({{"marker", jnum(at)}}), "marker \"" + m.name + "\" at beat " + dump(jnum(argNum(a, "position"))));
}

ToolResult tRemoveMarker(Environment& env, const Json& a) {
  Document& d = env.doc;
  const long long n = argInt(a, "marker");
  if (n < 1 || n > static_cast<long long>(d.song().markers.size())) return fail("no marker " + std::to_string(n));
  const std::string name = d.song().markers[static_cast<size_t>(n - 1)].name;
  d.editSong("delete marker", [n](Song& s) { s.markers.erase(s.markers.begin() + static_cast<long>(n - 1)); });
  return ok(jobj({{"removed", jstr(name)}}), "removed marker \"" + name + "\"");
}

// K-483: what a script sees while its changes are only proposed: the editors as they are; what it selects is its own.
class ProposalHost final : public script::SimpleProjectHost {
 public:
  explicit ProposalHost(const script::ProjectHost& h) : SimpleProjectHost(h.doc) {
    presetRoot = h.presetRoot;
    isPlaying = h.playing(), isSongMode = h.songMode(), isRecording = h.recording();
    pos = h.position();
    std::tie(selStart, selEnd) = h.timeSelection();
    channels = h.selectedChannels(), clips = h.selectedClips();
    pattern = h.currentPattern(), mixer = h.selectedMixer();
  }
  bool recording() const override { return isRecording; }

 private:
  bool isRecording = false;
};

ToolResult tRunScript(Environment& env, const Json& a) {
  if (!env.allowScripts) return fail("scripts are switched off in Gridline's settings");
  const std::string code = argStr(a, "code");
  if (code.size() > env.maxScriptBytes) return fail("script too long");
  script::ProjectScript ps;
  std::string err;
  if (!ps.loadSource(code, clipName(argStr(a, "name", "assistant script")), &err)) return fail("script error: " + err);
  std::unique_ptr<ProposalHost> aside;
  if (env.propose) aside = std::make_unique<ProposalHost>(env.host);
  script::ProjectRunResult r = ps.run(aside ? *aside : env.host, {}, env.scriptLimits, "", static_cast<uint32_t>(argInt(a, "seed", 1)));
  Json log = Json::makeArray();
  for (size_t i = 0; i < r.log.size() && i < 500; ++i) log.array.push_back(jstr(r.log[i]));
  if (!r.ok) {
    std::string msg = "script failed" + std::string(r.limitHit ? " (limit reached)" : "") + ": " + r.error + " (nothing was changed)";
    if (aside && env.host.allowTransport && r.error.find("transport") != std::string::npos) msg += ". While changes are proposed no script plays or stops the song: leave that out, or ask the user to choose \"Allow changes\" in the AI assistant panel";
    for (size_t i = 0; i < r.log.size() && i < 50; ++i) msg += "\n" + r.log[i];
    return fail(msg);
  }
  return ok(jobj({{"changed", jbool(r.changed)}, {"log", log}}), r.changed ? "script changed the project" : "script ran (no change)");
}

// ---------------------------------------------------------------- render ----
// J-61: renders are jobs. RenderPlan is what the calling thread prepares (a
// song snapshot, options); renderPlan runs on the worker with progress and
// cancel from the job.
struct RenderPlan {
  Song song;
  RenderOptions opt;
  double maxSec = 0;
  receipt::OriginV2 origin;  // K-321 c: the rendered file's trail (renderPlan fills it)
};
bool planRender(Environment& env, const Json& a, RenderPlan& plan, std::string& err) {
  Song song = env.snapshot();
  RenderOptions& opt = plan.opt;
  opt.sampleRate = static_cast<int>(argInt(a, "sampleRate", 44100));
  opt.tail = song.ppq * 2;
  // K-480: a surround project as its speakers' channels, for headphones, or folded down to stereo (the default).
  const std::string sur = argStr(a, "surround", "stereo");
  if (sur != "stereo") {
    if (!song.surround.on()) {
      err = "this project has no surround layout (patch song surround.layout sets 5.1 or 7.1)";
      return false;
    }
    if (sur == "headphones") opt.listen = spatial::ListenOn::Headphones;
    else opt.channels = song.surround.layout == SurroundLayout::S71 ? 8 : 6;
  }
  if (argBool(a, "video_sound", false)) {  // K-94: off by itself, whatever the Export audio window has
    if (argStr(a, "scope", "song") == "pattern" || !song.video.exportable()) {
      err = song.video.empty() ? "video_sound: this song has no video" : song.video.exportable() ? "video_sound: a pattern has no video" : "video_sound: the video has no sound, or it is muted";
      return false;
    }
    opt.videoSound = true;
  }
  const double maxSec = std::min(env.maxRenderSeconds, argNum(a, "maxSeconds", env.maxRenderSeconds));
  if (argStr(a, "scope", "song") == "pattern") {
    std::string e;
    const Pattern* p = patternAt(song, argInt(a, "pattern", 1), e);
    if (!p) {
      err = e;
      return false;
    }
    opt.patternMode = true;
    opt.pattern = p->id;
  } else {
    if (song.playlist.empty()) {
      err = "the playlist is empty: render a pattern (scope \"pattern\") or add clips first";
      return false;
    }
    TempoMap tm;
    tm.build(song);
    const auto lim = static_cast<Tick>(tm.tickAtSeconds(maxSec));
    std::vector<Clip> kept;
    for (auto c : song.playlist)
      if (c.start < lim) {
        c.length = std::min<Tick>(song.clipLength(c), lim - c.start);
        kept.push_back(c);
      }
    song.playlist = std::move(kept);
  }
  plan.song = std::move(song);
  plan.maxSec = maxSec;
  return true;
}
bool renderPlan(RenderPlan& plan, Job& job, double share, AudioBuffer& buf, std::string& err) {
  const int sr = plan.opt.sampleRate;
  job.setStatus("Rendering");
  plan.opt.progress = [&job, share](double p) { job.progress.store(std::clamp(p, 0.0, 1.0) * share); };
  plan.opt.cancel = &job.cancel;
  const prov::Recorder rec(plan.song);  // K-321 c
  plan.opt.tapPass = rec.pass();
  std::string failed;
  plan.opt.error = &failed;
  buf = renderSong(plan.song, plan.opt);
  plan.opt.error = nullptr;
  plan.opt.tapPass = nullptr;
  if (job.cancel.load()) {
    err = "cancelled in Gridline (nothing was written)";
    return false;
  }
  if (!failed.empty()) {
    err = failed;
    if (const VideoSource* v = plan.opt.videoSound ? plan.song.video.shown() : nullptr) {  // K-94: not missing, only not whole yet
      const video::SoundFile f = video::soundFile(v->fingerprint, plan.song.video.sound);
      if (video::soundMaking(v->fingerprint, plan.song.video.sound) || (f.ok() && f.ready < f.frames)) err = "the video's sound is still being prepared: try again in a moment";
    }
    return false;
  }
  const size_t maxFrames = static_cast<size_t>((plan.maxSec + 10.0) * sr);
  if (buf.frames > maxFrames) {  // pattern mode ignores the cap above: cut here
    AudioBuffer cut(buf.channels, maxFrames);
    for (size_t c = 0; c < buf.channels; ++c) std::copy(buf.plane(c), buf.plane(c) + maxFrames, cut.plane(c));
    buf = std::move(cut);
  }
  if (buf.frames == 0) {
    err = "nothing to render";
    return false;
  }
  plan.origin = rec.origin(static_cast<double>(buf.frames) / sr);
  return true;
}
Json loudnessJson(const AudioBuffer& buf, int sr) {
  size_t clipped = 0, nonFinite = 0;
  double sum = 0;
  for (float v : buf.data) {
    if (!std::isfinite(v)) {
      ++nonFinite;
      continue;
    }
    sum += static_cast<double>(v) * v;
    clipped += std::fabs(v) > 1.0f;
  }
  const double rms = buf.data.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(buf.data.size()));
  const double lufs = integratedLoudness(buf, sr);
  Json j = jobj({{"lufs", jnum(std::round(lufs * 100) / 100)},
                 {"peakDb", jnum(std::round(samplePeakDb(buf) * 100) / 100)},
                 {"rmsDb", jnum(std::round(20.0 * std::log10(std::max(rms, 1e-9)) * 100) / 100)},
                 {"seconds", jnum(round4(static_cast<double>(buf.frames) / sr))},
                 {"sampleRate", jnum(sr)},
                 {"clippedSamples", jnum(static_cast<double>(clipped))},
                 {"silent", jbool(lufs <= kSilentLufs + 1)}});
  if (nonFinite) j.object["nonFiniteSamples"] = jnum(static_cast<double>(nonFinite));
  return j;
}

JobWork pAnalyze(Environment& env, const Json& a, std::string& err) {
  auto plan = std::make_shared<RenderPlan>();
  if (!planRender(env, a, *plan, err)) return nullptr;
  return [plan](Job& job) {
    AudioBuffer buf;
    std::string e;
    if (!renderPlan(*plan, job, 0.95, buf, e)) return fail(e);
    job.setStatus("Measuring loudness");
    Json j = loudnessJson(buf, plan->opt.sampleRate);
    return ok(j, "loudness " + dump(j.object["lufs"]) + " LUFS, peak " + dump(j.object["peakDb"]) + " dB");
  };
}

// K-475: a file that is there already is somebody's: replaced only when the call says so.
std::string keptFile(const std::string& path, bool replace) {
  std::error_code ec;
  if (replace || !fs::exists(fs::symlink_status(path, ec))) return {};
  return fs::path(path).filename().string() + " already exists. Choose another path, or pass \"replace\": true to replace it";
}

JobWork pRender(Environment& env, const Json& a, std::string& err) {
  std::string path;
  auto roots = env.writeRoots();
  if (!env.exportDir.empty() && roots.size() > 1) std::rotate(roots.begin(), roots.begin() + 1, roots.end());  // export folder first
  if (!resolveWritePath(argStr(a, "path"), roots, {".wav"}, path, err)) return nullptr;
  const bool replace = argBool(a, "replace", false);
  if (err = keptFile(path, replace); !err.empty()) return nullptr;
  auto plan = std::make_shared<RenderPlan>();
  if (!planRender(env, a, *plan, err)) return nullptr;
  const int bits = static_cast<int>(argInt(a, "bits", 24));
  return [plan, path, bits, replace](Job& job) {
    AudioBuffer buf;
    std::string e;
    if (!renderPlan(*plan, job, 0.9, buf, e)) return fail(e);
    const int sr = plan->opt.sampleRate;
    if (const std::string kept = keptFile(path, replace); !kept.empty()) return fail(kept);  // (it came while this rendered)
    job.setStatus("Writing " + fs::path(path).filename().string());
    if (!(buf.channels > 2 ? writeWavFile(path, buf, sr, bits) : writeWav(path, buf, sr, bits))) return fail("cannot write " + path);  // origin: prov
    prov::write(path, plan->origin);  // K-321 c
    Json j = loudnessJson(buf, sr);
    j.object["path"] = jstr(path);
    j.object["bits"] = jnum(bits);
    j.object["channels"] = jnum(static_cast<double>(buf.channels));
    ToolResult r = ok(j, "rendered " + fs::path(path).filename().string() + " (" + dump(j.object["lufs"]) + " LUFS)");
    r.changed = true;
    return r;
  };
}

JobWork pExport(Environment& env, const Json& a, std::string& err) {
  const std::string format = argStr(a, "format");
  const std::vector<std::string> exts = format == "midi" ? std::vector<std::string>{".mid", ".midi"} : format == "flp" ? std::vector<std::string>{".flp"} : std::vector<std::string>{".zip"};
  std::string path;
  auto roots = env.writeRoots();
  if (!env.exportDir.empty() && roots.size() > 1) std::rotate(roots.begin(), roots.begin() + 1, roots.end());
  if (!resolveWritePath(argStr(a, "path"), roots, exts, path, err)) return nullptr;
  auto song = std::make_shared<Song>(env.snapshot());
  ObjectId pattern = kNoId;
  if (format == "midi" && has(a, "pattern")) {
    const Pattern* p = patternAt(*song, argInt(a, "pattern"), err);
    if (!p) return nullptr;
    pattern = p->id;
  }
  const std::string factory = env.factoryData.empty() ? flp::defaultFactoryData() : env.factoryData;
  // K-110: how Gridline-only plugins go into FL Studio projects.
  flp::GridlinePlugins glMode = flp::GridlinePlugins::SuiteWithFallback;
  if (has(a, "gridline_plugins")) {
    if (!flp::parseGridlinePlugins(argStr(a, "gridline_plugins"), glMode)) {
      err = "gridline_plugins: fallback, suite or render";
      return nullptr;
    }
  } else {
    flp::parseGridlinePlugins(song->flExportGridline, glMode);
  }
  return [song, path, format, pattern, factory, glMode](Job& job) {
    std::string e;
    size_t missing = 0;  // files the package could not hold
    job.setStatus("Exporting " + fs::path(path).filename().string());
    if (format == "midi") {
      MidiFileData m = pattern != kNoId ? patternToMidi(*song, pattern) : songToMidi(*song);
      if (m.tracks.empty()) return fail("no notes to export");
      if (!writeMidiFile(path, m, &e)) return fail(e);
    } else if (format == "flp") {
      flp::ExportOptions opt;
      opt.factoryData = factory;
      opt.gridlinePlugins = glMode;
      flp::ExportReport rep;
      if (!flp::exportFlpFile(*song, path, rep, opt, &e)) return fail(e);
    } else {
      flp::PackageOptions opt;
      opt.flp.factoryData = factory;
      opt.flp.gridlinePlugins = glMode;
      flp::PackageReport rep;
      if (!flp::exportFlpZip(*song, path, fs::path(path).stem().string(), opt, rep, &e)) return fail(e);
      missing = rep.missing.size();
    }
    std::error_code ec;
    ToolResult r = ok(jobj({{"path", jstr(path)}, {"format", jstr(format)}, {"missingFiles", jnum(static_cast<double>(missing))}, {"bytes", jnum(static_cast<double>(fs::file_size(path, ec)))}}),
                      "exported " + fs::path(path).filename().string());
    r.changed = true;
    return r;
  };
}

ToolResult tGetJob(Environment& env, const Json& a) {
  pollJobs(env);
  auto j = env.jobs.find(static_cast<uint64_t>(argInt(a, "job")));
  if (!j) return fail("no job " + std::to_string(argInt(a, "job")) + " (finished jobs are kept for a while only)");
  return ok(jobJson(*j), "job " + std::to_string(j->id));
}

ToolResult tCancelJob(Environment& env, const Json& a) {
  auto j = env.jobs.find(static_cast<uint64_t>(argInt(a, "job")));
  if (!j) return fail("no job " + std::to_string(argInt(a, "job")));
  if (!j->done.load()) j->cancel.store(true);
  return ok(jobJson(*j), "cancel job " + std::to_string(j->id));
}

ToolResult tSave(Environment& env, const Json& a) {
  std::string path = env.projectPath, err;
  if (has(a, "path")) {
    // K-121: ".gridline" is the project's name now; ".json" (".gridline.json") still writes the same text
    if (!resolveWritePath(argStr(a, "path"), env.writeRoots(), {".gridline", ".json"}, path, err)) return fail(err);
  } else {
    if (path.empty()) return fail("the project has no file yet: give a path (e.g. \"My song.gridline\" in the export folder)");
    std::string lp = path;
    for (char& c : lp) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    auto ends = [&lp](const std::string& e) { return lp.size() > e.size() && lp.compare(lp.size() - e.size(), e.size(), e) == 0; };
    if (!ends(".json") && !ends(".gridline"))
      return fail("the project was opened from another format: give a path ending in .gridline");
  }
  if (env.save) {
    if (!env.save(path, err)) return fail(err.empty() ? "save failed" : err);
  } else {
    if (!saveProject(path, env.doc.song(), &err)) return fail(err);
    env.doc.markSaved();
  }
  env.projectPath = path;
  ToolResult r = ok(jobj({{"path", jstr(path)}}), "saved " + fs::path(path).filename().string());
  r.changed = true;
  return r;
}

ToolResult tUndo(Environment& env, const Json&) {
  Document& d = env.doc;
  const std::string label = d.history().undoLabel();
  if (label.rfind("AI: ", 0) != 0)
    return fail(label.empty() ? "nothing to undo" : "the last change (\"" + label + "\") was not made by an assistant; only assistant changes can be undone here");
  d.endGesture();
  if (!d.undo()) return fail("could not undo \"" + label + "\" now (an edit is still in progress)");  // K-141
  return ok(jobj({{"undone", jstr(label)}}), "undid \"" + label + "\"");
}

ToolResult tRedo(Environment& env, const Json&) {
  Document& d = env.doc;
  const std::string label = d.history().redoLabel();
  if (label.rfind("AI: ", 0) != 0) return fail(label.empty() ? "nothing to redo" : "the next step was not made by an assistant");
  d.endGesture();
  if (!d.redo()) return fail("could not redo \"" + label + "\" now (an edit is still in progress)");  // K-141
  return ok(jobj({{"redone", jstr(label)}}), "redid \"" + label + "\"");
}

// ------------------------------------------------------------- catalogue ----
std::vector<Tool> buildTools() {
  std::vector<Tool> v;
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
  const Json noArgs = objSchema({});
  auto withDesc = [](Json j, const char* desc) {
    j.object["description"] = jstr(desc);
    return j;
  };
  // J-61: job tools wait for the result by default; "wait": false returns a job number.
  auto withWait = [](std::vector<std::pair<std::string, Json>> p) {
    p.push_back({"wait", boolP("Wait for the result (default true). false: return a job number at once and poll get_job")});
    return p;
  };
  // K-281: every field get_pattern gives for a note is one set_notes takes (test_k281_mcp, noteFieldRoundTrip).
  const Json vibrato = objSchema({{"depth", numP("Peak swing in cents (0 = none)", 0, 1200)},
                                  {"rate", numP("Speed in Hz (default 5.5); with sync: one cycle's length in beats", 0, 30)},
                                  {"sync", intP("1: rate counts in beats", 0, 1)},
                                  {"delay", numP("Part of the note before it starts, 0..0.95", 0, 1)},
                                  {"fadeIn", numP("Part of the note over which it grows (default 0.25)", 0, 1)},
                                  {"fadeOut", numP("Part of the note at its end over which it fades", 0, 1)},
                                  {"inCurve", numP("Curve of the fade in, -1..1", -1, 1)},
                                  {"outCurve", numP("Curve of the fade out, -1..1", -1, 1)},
                                  {"shape", intP("0 sine, 1 triangle, 2 square, 3 saw up, 4 saw down", 0, 4)},
                                  {"phase", numP("Start phase 0..1", 0, 1)},
                                  {"rateEnd", numP("Speed at the note's end, in the unit of rate (0: steady)", 0, 30)},
                                  {"centre", numP("0.5 around the pitch, 0 only above it, 1 only below", 0, 1)}});
  Json noteItem = objSchema({{"start", numP("Start in beats from the pattern start", 0, 1e6)},
                             {"length", numP("Length in beats (default 1)", 0.0001, 1e6)},
                             {"pitch", intP("MIDI note number (60 = middle C)", 0, 127)},
                             {"velocity", intP("Velocity (default 100; 0 is silent unless slide notes fade it in)", 0, 127)},
                             {"pan", intP("Note pan -64..64", -64, 64)},
                             {"fine", intP("Fine pitch in cents", -1200, 1200)},
                             {"muted", boolP("Kept but not played")},
                             {"slide", boolP("Slide note")},
                             {"porta", boolP("Glide from the previous note")},
                             {"release", intP("Release velocity (default 64)", 0, 127)},
                             {"modX", intP("Note modulation X 0..255 (128 = centre; samplers: cutoff)", 0, 255)},
                             {"modY", intP("Note modulation Y 0..255 (128 = centre; samplers: resonance)", 0, 255)},
                             {"color", intP("Colour group 0..15 (slide notes glide notes of their own colour)", 0, 15)},
                             {"group", intP("Note group (0 = none): grouped notes are selected together", 0, 1000000)},
                             {"writtenAs", strP("How the Score writes the note, for reading only: a letter C..B with up to two # or b that names its pitch (\"Db\", not \"C#\")", 3)},
                             {"step", boolP("A channel rack step shown in the piano roll (plays exactly like the step)")},
                             {"bend", arrP("Pitch bend line: points [time in beats from the note start, semitones, curve 0.., tension -1..1]", prop("array", "one point"), 256)},
                             {"pressure", arrP("Per-note pressure (MPE): points [time in beats, 0..1, curve, tension]", prop("array", "one point"), 256)},
                             {"timbre", arrP("Per-note timbre (MPE): points [time in beats, -0.5..0.5, curve, tension]", prop("array", "one point"), 256)},
                             {"vib", withDesc(vibrato, "The note's vibrato")},
                             {"program", intP("Program change just before the note (-1 = none)", -1, 127)},
                             {"articulation", intP("Id of an entry in the channel's articulation map (0: the first)", 0, 1000000000)},
                             {"frac", numP("Start of the note inside its tick, 0..1 (recorded notes keep their exact moment)", 0, 1)},
                             {"endFrac", numP("End of the note inside its tick, -1..1", -1, 1)},
                             {"word", strP("The word or syllable written under the note in the Score (\"-\" holds the word before). Left out, a note "
                                           "written again at the same start and pitch keeps its word; \"\" removes it",
                                           256)},
                             {"goesOn", boolP("The word goes on in the next note")}},
                            {"start", "pitch"});
  if (held::voice())  // K-603: how a word is sung comes with Voice, the instrument that sings
    noteItem.object["properties"].object["sounds"] = strP("How the word is sung, in ARPABET letters (empty: worked out)", 256);
  auto targetProps = [](bool withValue) {
    std::vector<std::pair<std::string, Json>> p = {
        {"channel", intP(std::string(kChannelD) + "; omit channel and mixer for song parameters", 1, 999)},
        {"mixer", intP(kMixerD, 0, 999)},
        {"slot", intP(std::string(kSlotD) + " (with mixer)", 1, kMaxEffectSlots)},
        {"param", strP(kParamD, 128)}};
    if (withValue) {
      p.push_back({"value", numP("New value in the parameter's own units (see get_parameters), or 0..1 with normalized")});
      p.push_back({"normalized", boolP("value is 0..1 of the parameter's range")});
    }
    return p;
  };

  // ---- inspect
  add("get_song", "song overview",
      "Song settings (title, tempo, time signature, PPQ, swing, length in beats / bars / seconds), counts, a short list of "
      "channels, patterns, used mixer tracks and markers, and whether there are unsaved changes.",
      noArgs, true, tGetSong);
  add("list_channels", "list channels",
      "Every channel of the channel rack: number, name, instrument plugin type, volume (0..1.25), pan (-1..1), mute, pitch, "
      "mixer track, colour, note count and sample file name.",
      noArgs, true, tListChannels);
  add("list_patterns", "list patterns", "Every pattern: number, name, length in bars and steps per bar, and which channels have notes or steps in it.",
      noArgs, true, tListPatterns);
  add("get_pattern", "read a pattern",
      "Notes (start / length in beats, pitch, velocity) and step-sequencer rows (velocity per step, 0 = off) of a pattern, for one "
      "channel or every channel that has data.",
      objSchema({{"pattern", intP(kPatternD, 1, 999)}, {"channel", intP(kChannelD, 1, 999)}}, {"pattern"}), true, tGetPattern);
  add("get_playlist", "read the playlist",
      "Playlist clips (id, kind pattern / audio / automation, track, start and length in beats, muted) and the tracks in use. Clip "
      "ids are used by edit_clip and remove_clip.",
      objSchema({{"from", numP("Only clips that end after this beat", 0)},
                 {"to", numP("Only clips that start before this beat", 0)},
                 {"track", intP("Only this playlist track", 1, kMaxPlaylistTracks)},
                 {"limit", intP("Most clips returned (default 500)", 1, 5000)}}),
      true, tGetPlaylist);
  add("get_mixer", "read the mixer",
      "Mixer tracks: name, volume, pan, mute, solo, effects per slot, sends and the channels routed there. Without arguments only "
      "the master and tracks in use are listed.",
      objSchema({{"mixer", intP(kMixerD, 0, 999)}, {"all", boolP("List every mixer track, also unused ones")}}), true, tGetMixer);
  add("get_parameters", "read parameters",
      "Parameters of the song (no target), a channel (strip + instrument), a mixer track, or an effect in a mixer slot: API name, "
      "display name, value, formatted value, range, default and choices. \"param\" is the name to send back: where the plugin has a "
      "parameter of its own called Mix or Volume, the slot's or channel's is slotMix or channelVolume.",
      objSchema({{"channel", intP(kChannelD, 1, 999)},
                 {"mixer", intP(kMixerD, 0, 999)},
                 {"slot", intP(std::string(kSlotD) + " (with mixer)", 1, kMaxEffectSlots)},
                 {"query", strP("Only parameters whose name contains this text", 128)},
                 {"offset", intP("Skip this many matches", 0, 100000)},
                 {"limit", intP("Most parameters returned (default 200)", 1, 2000)}}),
      true, tGetParameters);
  add("get_automation", "read automation", "Automation clips: target parameter, points (position in beats, value 0..1) and how often each is placed.",
      objSchema({{"automation", intP("Only this automation clip (1 = first)", 1, 100000)}}), true, tGetAutomation);
  add("get_markers", "read markers", "Song markers: position in beats, name, time signature changes and actions.", noArgs, true, tGetMarkers);
  add("list_plugin_catalog", "list plugins",
      "Built-in instruments, effects and note effects (and scanned third-party plugins): type id, name, category, parameter "
      "count, factory presets, and for flagships (Lattice, Shuttle, Kerf, ...) a tagline; search keywords keep former names "
      "(\"time gate\", \"matrix fm\") findable. Use the type id with add_channel, edit_channel and add_plugin.",
      objSchema({{"kind", enumP("Only this kind", {"instrument", "effect", "note_fx"})},
                 {"query", strP("Only plugins whose name, type, category or search keywords contain this text", 128)},
                 {"includeParams", boolP("Also list every parameter (large without a query)")}}),
      true, tCatalog);
  add("list_presets", "list presets", "Factory presets and the user's saved presets for a plugin type.",
      objSchema({{"type", strP("Plugin type id, e.g. \"gl.synth\"", 128)}}, {"type"}), true, tPresets);
  add("get_history", "read undo history", "The latest undo steps (assistant steps are labelled \"AI: ...\") and whether the project has unsaved changes.",
      noArgs, true, tHistory);

  // ---- edit
  add("list_swing_presets", "list swing presets",
      "The swing presets (factory and the user's), each with its feel, the one applied last and the song's groove "
      "(grid, cycle, per-cell timing in cells at full swing, per-cell velocity factors, accent).",
      noArgs, true, tSwingPresets);
  Json grooveProp = prop("object", "Swing groove: grid (\"step\", \"1/8\", \"1/16\", \"1/32\"), cycle (2, 3, 4, 6, 8, 12, 16 cells), "
                                   "timing (per cell, -0.5..0.5 of a cell at full swing), velocity (per cell, 0..2; empty: none), accent (0..1)");
  add("set_song", "change song settings",
      "Sets tempo (BPM), time signature, swing (0..1), a swing preset or groove, master pitch (semitones) and song info. One undo step.",
      objSchema({{"tempo", numP("Tempo in BPM", 10, 999)},
                 {"numerator", intP("Time signature numerator", 1, 16)},
                 {"denominator", intEnumP("Time signature denominator", {2, 4, 8, 16})},
                 {"swing", numP("Global swing 0..1 (the amount of the groove)", 0, 1)},
                 {"swingPreset", strP("Swing preset name (see list_swing_presets): sets the swing amount and groove")},
                 {"groove", grooveProp},
                 {"masterPitch", numP("Master pitch in semitones", -12, 12)},
                 {"title", strP("Song title")},
                 {"author", strP("Author")},
                 {"genre", strP("Genre")},
                 {"comments", strP("Comments", 16384)}}),
      false, tSetSong);
  const std::vector<std::pair<std::string, Json>> channelEdits = {
      {"name", strP("Channel name")},
      {"plugin", strP("Instrument plugin type (list_plugin_catalog kind=instrument)", 128)},
      {"preset", strP("Preset name for the instrument (list_presets)", 256)},
      {"volume", numP("Volume 0..1.25 (0.78 = default)", 0, 1.25)},
      {"pan", numP("Pan -1 (left) .. 1 (right)", -1, 1)},
      {"pitch", numP("Channel pitch in semitones, fractions allowed (0.5 = 50 cents)", -24, 24)},
      {"pitchCents", numP("Channel pitch in cents (100 = a semitone; wins over pitch)", -2400, 2400)},
      {"muted", boolP("Mute")},
      {"mixer", intP("Route to this mixer track (0 = master)", 0, 999)},
      {"color", strP("Colour \"#RRGGBB\"", 7)}};
  {
    auto p = channelEdits;
    p.push_back({"position", intP("Place it at this rack position (default: last)", 1, 1000)});
    p.push_back({"sample", strP("An audio file for a Sampler channel (as a file dropped on the rack): inside the project folder, the export folder or the browser's library (browse finds files)", 1024)});
    add("add_channel", "add channel",
        "Adds a channel with an instrument (default gl.synth), optionally with a preset, volume, routing; with sample, a Sampler "
        "playing that audio file, named after it. One undo step.",
        objSchema(p), false, tAddChannel);
    p = channelEdits;
    p.insert(p.begin(), {"channel", intP(kChannelD, 1, 999)});
    add("edit_channel", "edit channel", "Changes a channel's name, instrument, preset, volume, pan, pitch, mute, mixer routing or colour. One undo step.",
        objSchema(p, {"channel"}), false, tEditChannel);
  }
  add("remove_channel", "remove channel", "Deletes a channel and its notes in every pattern. One undo step.",
      objSchema({{"channel", intP(kChannelD, 1, 999)}}, {"channel"}), false, tRemoveChannel)
      .destructive = true;
  add("add_pattern", "add pattern", "Adds an empty pattern. One undo step.",
      objSchema({{"name", strP("Pattern name")}, {"bars", intP("Length in bars (default 1)", 1, kMaxPatternBars)}, {"stepsPerBar", intP("Step resolution (default 16)", 1, 64)}}),
      false, tAddPattern);
  add("edit_pattern", "edit pattern", "Renames a pattern, changes its length or colour. One undo step.",
      objSchema({{"pattern", intP(kPatternD, 1, 999)},
                 {"name", strP("Pattern name")},
                 {"bars", intP("Length in bars", 1, kMaxPatternBars)},
                 {"stepsPerBar", intP("Step resolution", 1, 64)},
                 {"color", strP("Colour \"#RRGGBB\"", 7)},
                 {"meter", strP("The pattern's own meter, like \"6/8\", or \"song\" to follow the song's meter", 8)}},
                {"pattern"}),
      false, tEditPattern);
  add("remove_pattern", "remove pattern", "Deletes a pattern and its playlist clips. One undo step.",
      objSchema({{"pattern", intP(kPatternD, 1, 999)}}, {"pattern"}), false, tRemovePattern)
      .destructive = true;
  add("set_notes", "write notes",
      "Writes piano-roll notes of one channel in one pattern. mode \"replace\" (default) replaces that channel's notes (an empty list "
      "clears them), \"add\" keeps the existing ones. Times are in beats from the pattern start. One undo step.",
      objSchema({{"pattern", intP(kPatternD, 1, 999)},
                 {"channel", intP(kChannelD, 1, 999)},
                 {"notes", arrP("Notes", noteItem, 100000)},
                 {"mode", enumP("replace (default) or add", {"replace", "add"})}},
                {"pattern", "channel", "notes"}),
      false, tSetNotes);
  add("set_steps", "write steps",
      "Sets the step-sequencer row of one channel in one pattern: one velocity per step (0 = off, 100 = normal hit, up to 127). An "
      "all-zero row clears it. One undo step.",
      objSchema({{"pattern", intP(kPatternD, 1, 999)},
                 {"channel", intP(kChannelD, 1, 999)},
                 {"steps", arrP("Velocity per step", intP("Velocity 0..127", 0, 127), 4096)}},
                {"pattern", "channel", "steps"}),
      false, tSetSteps);
  add("set_lane", "set lane",
      "Gives one channel's row in a pattern its own grid (steps per bar; 0 = the pattern's grid), a length in its own steps (0 = no loop) "
      "and a mode: \"restart\" (the length starts again with the pattern) or \"runOn\" (it keeps counting through a longer clip). "
      "regrid \"nearest\" (default) keeps set steps where they sound, \"order\" keeps their numbers. One undo step.",
      objSchema({{"pattern", intP(kPatternD, 1, 999)},
                 {"channel", intP(kChannelD, 1, 999)},
                 {"grid", intP("Steps per bar of the row's own grid (0 = the pattern's)", 0, kMaxLaneGrid)},
                 {"length", intP("Lane length in its own steps (0 = no loop)", 0, 4096)},
                 {"mode", enumP("restart or runOn", {"restart", "runOn"})},
                 {"regrid", enumP("nearest (default) or order", {"nearest", "order"})}},
                {"pattern", "channel"}),
      false, tSetLane);
  add("add_clip", "add pattern clip", "Places a pattern on the playlist. Returns the clip id. Fails on a locked track. One undo step.",
      objSchema({{"pattern", intP(kPatternD, 1, 999)},
                 {"track", intP("Playlist track (1 = first)", 1, kMaxPlaylistTracks)},
                 {"start", numP("Start in beats from the song start", 0, 1e7)},
                 {"length", numP("Length in beats (default: the pattern's length)", 0.0001, 1e7)},
                 {"loop", boolP("Repeat the pattern when the clip is longer than it (default false: the rest stays empty)")}},
                {"pattern", "track", "start"}),
      false, tAddClip);
  add("edit_clip", "edit clip", "Moves a playlist clip, changes its length, mutes it or makes it loop. Fails for a clip on a locked track. One undo step.",
      objSchema({{"clip", intP("Clip id (get_playlist)", 1, 4294967295.0)},
                 {"track", intP("Playlist track", 1, kMaxPlaylistTracks)},
                 {"start", numP("Start in beats", 0, 1e7)},
                 {"length", numP("Length in beats", 0.0001, 1e7)},
                 {"muted", boolP("Mute the clip")},
                 {"loop", boolP("Repeat the content when the clip is longer than it (off: a pattern clip stays empty past its pattern, audio stops at its end)")}},
                {"clip"}),
      false, tEditClip);
  add("remove_clip", "remove clip", "Deletes a playlist clip. Fails for a clip on a locked track. One undo step.", objSchema({{"clip", intP("Clip id (get_playlist)", 1, 4294967295.0)}}, {"clip"}),
      false, tRemoveClip)
      .destructive = true;
  {
    auto p = targetProps(false);
    Json pt = objSchema({{"position", numP("Beats from the clip start", 0, 1e7)},
                         {"value", numP("0..1 of the parameter's range", 0, 1)},
                         {"tension", numP("Curve tension of the segment ending here", -1, 1)},
                         {"shape", enumP("Segment shape (edit_automation has the same)", {"curve", "s_curve", "hold", "stairs", "smooth", "pulse", "wave", "curve2", "curve3", "s_curve2", "s_curve3", "half_sine", "smooth_stairs"})}},
                        {"position", "value"});
    p.push_back({"points", arrP("Automation points", pt, 10000)});
    p.push_back({"name", strP("Clip name (default: the parameter's name)")});
    p.push_back({"track", intP("Also place the clip on this playlist track", 1, kMaxPlaylistTracks)});
    p.push_back({"start", numP("Start of the placed clip in beats (default 0)", 0, 1e7)});
    p.push_back({"length", numP("Length of the placed clip in beats (default: its points)", 0.0001, 1e7)});
    add("add_automation", "add automation",
        "Creates an automation clip for a parameter (same target arguments as set_parameter) with points, and optionally places it on "
        "the playlist. One undo step.",
        objSchema(p, {"param", "points"}), false, tAddAutomation);
  }
  add("add_plugin", "add effect",
      "Loads an effect into a mixer track's slot (the first free slot unless slot is given; an occupied slot is replaced), optionally "
      "with a preset. One undo step.",
      objSchema({{"mixer", intP(kMixerD, 0, 999)},
                 {"slot", intP(kSlotD, 1, kMaxEffectSlots)},
                 {"plugin", strP("Effect plugin type (list_plugin_catalog kind=effect)", 128)},
                 {"preset", strP("Preset name (list_presets)", 256)}},
                {"mixer", "plugin"}),
      false, tAddPlugin);
  add("remove_plugin", "remove effect", "Removes the effect in a mixer slot. One undo step.",
      objSchema({{"mixer", intP(kMixerD, 0, 999)}, {"slot", intP(kSlotD, 1, kMaxEffectSlots)}}, {"mixer", "slot"}), false, tRemovePlugin)
      .destructive = true;
  add("set_parameter", "set parameter",
      "Sets one parameter of the song, a channel (strip or instrument), a mixer track or an effect slot. One undo step.",
      objSchema(targetProps(true), {"param", "value"}), false, tSetParameter);
  add("edit_mixer_track", "edit mixer track", "Renames a mixer track, sets volume / pan / mute / solo, or routes it to one other track. One undo step.",
      objSchema({{"mixer", intP(kMixerD, 0, 999)},
                 {"name", strP("Track name")},
                 {"volume", numP("Volume 0..1.25 (0.8 = default)", 0, 1.25)},
                 {"pan", numP("Pan -1..1", -1, 1)},
                 {"muted", boolP("Mute")},
                 {"solo", boolP("Solo")},
                 {"routeTo", intP("Send only to this mixer track (replaces its sends)", 0, 999)}},
                {"mixer"}),
      false, tEditMixerTrack);
  add("add_marker", "add marker", "Adds a song marker, optionally a time signature change. One undo step.",
      objSchema({{"position", numP("Position in beats", 0, 1e7)},
                 {"name", strP("Marker name")},
                 {"numerator", intP("Time signature change: numerator", 1, 16)},
                 {"denominator", intEnumP("Time signature change: denominator", {2, 4, 8, 16})}},
                {"position"}),
      false, tAddMarker);
  add("remove_marker", "remove marker", "Deletes a song marker. One undo step.", objSchema({{"marker", intP("Marker number (1 = first)", 1, 100000)}}, {"marker"}),
      false, tRemoveMarker)
      .destructive = true;
  add("run_script", "run project script",
      "Runs a Gridline Lua project script (the `project` API of gridline://docs/scripting) in the sandbox with time, instruction and "
      "memory limits. The whole run is one undo step; a failing script changes nothing. Returns the script's log.",
      objSchema({{"code", strP("Lua source", 256u << 10)}, {"name", strP("Name shown in the undo history")}, {"seed", intP("math.random seed", 0, 2147483647)}},
                {"code"}),
      false, tRunScript);
  add("undo", "undo", "Undoes the latest change if an assistant made it (label \"AI: ...\").", noArgs, false, tUndo).grouped = false;
  add("redo", "redo", "Redoes the next assistant change that was undone.", noArgs, false, tRedo).grouped = false;

  // ---- audio and files
  std::vector<std::pair<std::string, Json>> renderArgs = {
      {"scope", enumP("song (default: the arrangement) or pattern", {"song", "pattern"})},
      {"pattern", intP("Pattern for scope pattern (default 1)", 1, 999)},
      {"sampleRate", intEnumP("Sample rate (default 44100)", {44100, 48000, 88200, 96000})},
      {"maxSeconds", numP("Render at most this many seconds", 1, 3600)},
      {"surround", enumP("A project in 5.1 or 7.1: stereo (default, folded down), speakers (every speaker's channel) or headphones (3D, two channels)",
                         {"stereo", "speakers", "headphones"})}};
  if (held::video()) renderArgs.push_back({"video_sound", boolP("With the sound of the song's video (default false)")});
  add("analyze_loudness", "analyse loudness",
      "Renders the song or a pattern in memory (no file) and measures integrated loudness (LUFS, BS.1770), sample peak, RMS, length "
      "and clipping.",
      objSchema(withWait(renderArgs)), true, nullptr)
      .prepare = pAnalyze;
  {
    auto p = renderArgs;
    p.insert(p.begin(), {"path", strP("Output .wav, relative to the export folder (or the project folder)", 1024)});
    p.push_back({"bits", intEnumP("Bit depth (default 24)", {16, 24})});
    p.push_back({"replace", boolP("Replace a file that already exists at this path (default false: refused)")});
    Tool& t = add("render_audio", "render to WAV",
                  "Renders the song or a pattern to a WAV file in the export or project folder and reports its loudness. A file that is "
                  "there already is kept unless replace is true. Stereo; a surround "
                  "project also as 5.1 / 7.1 or for headphones (surround).",
                  objSchema(withWait(p), {"path"}), false, nullptr);
    t.writesFiles = true;
    t.prepare = pRender;
  }
  {
    Tool& t = add("export_project", "export project",
                  "Exports MIDI (.mid, the song or one pattern), an FL Studio project (.flp) or an FL Studio zipped loop package (.zip) into the "
                  "export or project folder.",
                  objSchema(withWait({{"format", enumP("midi, flp or flp_zip", {"midi", "flp", "flp_zip"})},
                                      {"path", strP("Output file, relative to the export folder (or the project folder)", 1024)},
                                      {"pattern", intP("MIDI: only this pattern", 1, 999)},
                                      {"gridline_plugins", enumP("FL Studio: Gridline plugins without an exact FL Studio counterpart as Gridline Suite plugins with muted audio copies (fallback), as Gridline Suite plugins only (suite) or rendered to audio (render); default: the project's choice, else fallback",
                                                                 {"fallback", "suite", "render"})}}),
                            {"format", "path"}),
                  false, nullptr);
    t.writesFiles = true;
    t.prepare = pExport;
  }
  add("get_job", "check a job",
      "State (running, done, failed, cancelled), progress 0..1 and, once done, the result of a render, loudness analysis or export "
      "started with \"wait\": false.",
      objSchema({{"job", intP("Job number returned by the call", 1, 1e15)}}, {"job"}), true, tGetJob);
  add("cancel_job", "cancel a job", "Stops a running render, loudness analysis or export (nothing is written).",
      objSchema({{"job", intP("Job number returned by the call", 1, 1e15)}}, {"job"}), true, tCancelJob);
  add("save_project", "save project",
      "Saves the project to its file, or to a new .gridline path inside the project or export folder.",
      objSchema({{"path", strP("Save as this file (relative to the project folder)", 1024)}}), false, tSave)
      .writesFiles = true;
  addMoreTools(v);  // K-281: McpMore.cpp
  addSongTools(v);  // K-483: McpSong.cpp
  addCaptureTools(v);  // K-479 P6b: McpCapture.cpp
  addGsfUiTools(v);  // GSF G7: McpGsfUi.cpp
  addModulateTools(v);  // K-476 M5: McpModulate.cpp
  addRenderTools(v);    // K-483: McpRender.cpp
  if (held::video()) addVideoTools(v);  // K-483: McpVideo.cpp
  addReceiptTools(v);   // K-321o: McpReceipt.cpp
  for (auto& t : v) {
    if (t.writesFiles || t.prepare) t.grouped = false;
    if (t.prepare && !t.run)  // the same work inside the call (no worker)
      t.run = [prep = t.prepare](Environment& env, const Json& args) {
        std::string err;
        JobWork w = prep(env, args, err);
        if (!w) return fail(err);
        Job job;
        return w(job);
      };
  }
  return v;
}

}  // namespace

const std::vector<Tool>& tools() {
  static const std::vector<Tool> v = buildTools();
  return v;
}

const Tool* findTool(const std::string& name) {
  for (const auto& t : tools())
    if (t.name == name) return &t;
  return nullptr;
}

}  // namespace gl::mcp
