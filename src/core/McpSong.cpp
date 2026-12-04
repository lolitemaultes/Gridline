// Gridline - MCP tools, part three (K-483, the audit before 0.7.9): the song's chord lane and key
// (chord_lane), the project's notes with their references and to-dos (notes), the window layout
// (layout), the browser's library (browse) and loading audio into a Sampler channel (add_channel's
// sample, McpTools.cpp uses readableFile below).
//
// Every edit is a Document edit, so it is one undo step "AI: ..." (the session groups the call) and
// reaches collaborators like the user's own edit. Files are read only from the project folder, the
// export folder and the browser's library folders; nothing here writes a file.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <set>
#include "BrowserIndex.h"
#include "ChordRead.h"
#include "ChordTools.h"
#include "Harmony.h"
#include "LayoutPreset.h"
#include "McpInternal.h"
#include "NoteText.h"
#include "NoteTools.h"
#include "StageRoomOps.h"
#include "TrackModes.h"
#include "../packs/utility/utility.h"

namespace gl::mcp::detail {

namespace fs = std::filesystem;

namespace {

// ============================================================== the key ====
std::string lowerStr(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string trimmed(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

// "A minor", "C major", "D dorian", "F#m", "Bb", "e harmonic minor". False when no note starts it or
// the scale is unknown.
bool parseKeyText(const std::string& text, int& root, int& scale) {
  const std::string t = trimmed(text);
  const size_t used = harmony::parseNote(t, root);
  if (used == 0) return false;
  std::string rest = lowerStr(trimmed(t.substr(used)));
  if (rest.empty() || rest == "maj" || rest == "major" || rest == "ionian") {
    scale = 1;
    return true;
  }
  if (rest == "m" || rest == "min" || rest == "minor" || rest == "aeolian") {
    scale = 2;
    return true;
  }
  const auto& sc = tools::scales();
  for (size_t i = 1; i < sc.size(); ++i)
    if (lowerStr(sc[i].name) == rest) {
      scale = static_cast<int>(i);
      return true;
    }
  return false;
}

std::string scaleNames() {
  std::string out;
  const auto& sc = tools::scales();
  for (size_t i = 1; i < sc.size(); ++i) out += (out.empty() ? "" : ", ") + lowerStr(sc[i].name);
  return out;
}

// The key at song tick `t` (else C major) as root / scale.
void keyAtOr(const Song& s, Tick t, int& root, int& scale) {
  root = 0, scale = 1;
  if (const HarmonyKey* k = harmony::keyAt(s.harmony, t)) root = k->root, scale = k->scale;
}

// ========================================================== chord lane ====
Json chordLaneJson(const Song& s) {
  Json keys = Json::makeArray(), chords = Json::makeArray();
  for (size_t i = 0; i < s.harmony.keys.size(); ++i) {
    const HarmonyKey& k = s.harmony.keys[i];
    keys.array.push_back(jobj({{"key", jnum(static_cast<double>(i + 1))},
                               {"id", jnum(k.id)},
                               {"position", beatsJ(s, k.pos)},
                               {"name", jstr(harmony::keyName(k, harmony::keyUsesFlats(k.root, k.scale)))}}));
  }
  for (size_t i = 0; i < s.harmony.chords.size(); ++i) {
    const HarmonyChord& c = s.harmony.chords[i];
    Json j = jobj({{"chord", jnum(static_cast<double>(i + 1))},
                   {"id", jnum(c.id)},
                   {"symbol", jstr(c.symbol())},
                   {"start", beatsJ(s, c.start)},
                   {"length", beatsJ(s, c.length)}});
    if (const HarmonyKey* k = harmony::keyAt(s.harmony, c.start))
      j.object["numeral"] = jstr(chord::romanName(harmony::chordOf(c.spell), k->root, k->scale));
    chords.array.push_back(std::move(j));
  }
  return jobj({{"keys", keys}, {"chords", chords}, {"shown", jbool(s.harmony.showsLane())}});
}

// A chord by its number in the list (1 = first) or its id.
const HarmonyChord* chordRef(const Song& s, const Json& v, std::string& err) {
  if (!v.is(Json::Type::Number)) {
    err = "give a chord number (1 = first, see action list) or an id";
    return nullptr;
  }
  const long long n = static_cast<long long>(v.number);
  if (n >= 1 && n <= static_cast<long long>(s.harmony.chords.size())) return &s.harmony.chords[static_cast<size_t>(n - 1)];
  for (const auto& c : s.harmony.chords)
    if (static_cast<long long>(c.id) == n) return &c;
  err = "no chord " + std::to_string(n) + (s.harmony.chords.empty() ? " (the lane has none)" : " (1.." + std::to_string(s.harmony.chords.size()) + " or a chord id)");
  return nullptr;
}

bool spellOf(const std::string& symbol, harmony::ChordSpell& out, std::string& err) {
  if (harmony::parse(symbol, out)) return true;
  err = "\"" + symbol + "\" is not a chord symbol (C, Am7, F#maj9/A, Bb7(b9), Gsus4, Dadd9, Bdim7, Am7b5 ...)";
  return false;
}

ToolResult tChordLane(Environment& env, const Json& a) {
  Document& d = env.doc;
  const Song& s = d.song();
  const std::string action = argStr(a, "action", "list");
  const Tick bar = s.barTicks();
  std::string err;
  bool changed = false;
  std::string what;
  if (action == "list") {
    return ok(chordLaneJson(s), std::to_string(s.harmony.chords.size()) + " chords, " + std::to_string(s.harmony.keys.size()) + " keys");
  } else if (action == "set_key") {
    int root = 0, scale = 1;
    if (!parseKeyText(argStr(a, "key"), root, scale))
      return fail("give the key as a note and a scale: \"A minor\", \"C major\", \"F# dorian\" (scales: " + scaleNames() + ")");
    const Tick pos = toTicks(s, argNum(a, "position", 0));
    changed = d.editHarmony("set song key", [&](Harmony& h, Song& ids) { harmony::setKey(h, ids, pos, root, scale); });
    what = "set the key";
  } else if (action == "remove_key") {
    const long long n = argInt(a, "key", 0);
    if (n < 1 || n > static_cast<long long>(s.harmony.keys.size()))
      return fail(s.harmony.keys.empty() ? "the song has no key" : "no key " + std::to_string(n) + " (1.." + std::to_string(s.harmony.keys.size()) + ")");
    const ObjectId id = s.harmony.keys[static_cast<size_t>(n - 1)].id;
    changed = d.editHarmony("remove song key", [&](Harmony& h, Song&) { harmony::removeKey(h, id); });
    what = "removed the key";
  } else if (action == "add") {
    harmony::ChordSpell sp;
    if (!spellOf(argStr(a, "symbol"), sp, err)) return fail(err);
    const Tick start = toTicks(s, argNum(a, "start", 0));
    const Tick len = has(a, "length") ? toTicks(s, argNum(a, "length")) : bar;
    if (len <= 0) return fail("length must be more than 0 beats");
    changed = d.editHarmony("add chord", [&](Harmony& h, Song& ids) { harmony::placeChord(h, ids, start, len, sp); });
    what = "added " + harmony::format(sp);
  } else if (action == "type") {
    const Tick start = toTicks(s, argNum(a, "start", 0));
    const Tick each = has(a, "each") ? toTicks(s, argNum(a, "each")) : bar;
    if (each <= 0) return fail("each must be more than 0 beats");
    std::string bad;
    bool parsed = true;
    const std::string text = argStr(a, "text");
    changed = d.editHarmony("type chords", [&](Harmony& h, Song& ids) { parsed = harmony::typeChords(h, ids, start, each, text, &bad); });
    if (!parsed) return fail("\"" + bad + "\" is not a chord (write chords as \"C Am F G\" or \"Dm7 | G7 | Cmaj7\"; - or % repeats the chord before)");
    what = "typed chords";
  } else if (action == "edit") {
    const Json* cj = a.find("chord");
    const HarmonyChord* c = cj ? chordRef(s, *cj, err) : nullptr;
    if (!c) return fail(cj ? err : "give the chord to edit (number or id)");
    const ObjectId id = c->id;
    harmony::ChordSpell sp = c->spell;
    if (has(a, "symbol") && !spellOf(argStr(a, "symbol"), sp, err)) return fail(err);
    if (has(a, "transpose")) {
      const int t = static_cast<int>(argInt(a, "transpose"));
      sp.root = ((sp.root + t) % 12 + 12) % 12;
      if (sp.bass >= 0) sp.bass = ((sp.bass + t) % 12 + 12) % 12;
    }
    const Tick start = has(a, "start") ? toTicks(s, argNum(a, "start")) : c->start;
    const Tick len = has(a, "length") ? toTicks(s, argNum(a, "length")) : c->length;
    if (len <= 0) return fail("length must be more than 0 beats");
    changed = d.editHarmony("edit chord", [&](Harmony& h, Song&) {
      harmony::setChordSpell(h, id, sp);
      harmony::moveChord(h, id, start, len);
    });
    what = "edited the chord";
  } else if (action == "remove") {
    std::vector<ObjectId> ids;
    const Json* list = a.find("chords");
    if (!list || list->array.empty()) return fail("give chords: [numbers or ids] (see action list)");
    for (const auto& v : list->array) {
      const HarmonyChord* c = chordRef(s, v, err);
      if (!c) return fail(err);
      ids.push_back(c->id);
    }
    changed = d.editHarmony("remove chords", [&](Harmony& h, Song&) {
      for (ObjectId id : ids) harmony::removeChord(h, id);
    });
    what = "removed " + std::to_string(ids.size()) + " chords";
  } else if (action == "clear") {
    const bool keys = argBool(a, "keys");
    changed = d.editHarmony("clear chord lane", [&](Harmony& h, Song&) {
      h.chords.clear();
      if (keys) h.keys.clear();
    });
    what = "cleared the lane";
  } else if (action == "generate") {
    int root = 0, scale = 1;
    const Tick start = toTicks(s, argNum(a, "start", 0));
    if (has(a, "key")) {
      if (!parseKeyText(argStr(a, "key"), root, scale)) return fail("give the key as a note and a scale: \"A minor\", \"C major\"");
    } else {
      keyAtOr(s, start, root, scale);
    }
    const int count = static_cast<int>(argInt(a, "count", 4));
    const Tick each = has(a, "each") ? toTicks(s, argNum(a, "each")) : bar;
    if (each <= 0) return fail("each must be more than 0 beats");
    const chord::ChordProgression p =
        chord::generate(root, scale, count, each, std::clamp(argNum(a, "adventure", 0.3), 0.0, 1.0), static_cast<uint32_t>(argInt(a, "seed", 1)));
    changed = d.editHarmony("generate chords", [&](Harmony& h, Song& ids) { harmony::placeProgression(h, ids, p, start); });
    what = "generated " + std::to_string(p.chords.size()) + " chords";
  } else if (action == "from_pattern") {
    const Pattern* p = patternAt(s, argInt(a, "pattern"), err);
    if (!p) return fail(err);
    std::vector<harmony::ReadNote> notes;
    const Channel* only = nullptr;
    if (has(a, "channel")) {
      only = channelAt(s, argInt(a, "channel"), err);
      if (!only) return fail(err);
    }
    for (const auto& [ch, list] : p->notes) {
      if (only && ch != only->id) continue;
      for (const Note& n : list) notes.push_back({n.start, n.length, n.pitch, n.velocity});
    }
    if (notes.empty()) return fail("the pattern has no notes" + std::string(only ? " on that channel" : ""));
    harmony::ReadOptions o;
    o.ppq = s.ppq;
    const Tick at = toTicks(s, argNum(a, "start", 0));
    int root = -1, scale = 1;
    if (const HarmonyKey* k = harmony::keyAt(s.harmony, at)) root = k->root, scale = k->scale;
    o.keyRoot = root, o.keyScale = scale;
    const Tick len = s.patternLength(*p);
    const auto readings = harmony::readNotes(notes, 0, len, o);
    if (readings.empty()) return fail("no chord could be read from those notes");
    changed = d.editHarmony("read chords", [&](Harmony& h, Song& ids) {
      for (const auto& r : readings) harmony::placeChord(h, ids, at + r.start, r.length, r.spell);
    });
    what = "read " + std::to_string(readings.size()) + " chords";
  } else if (action == "to_pattern") {
    const Pattern* p = patternAt(s, argInt(a, "pattern"), err);
    if (!p) return fail(err);
    const Channel* c = channelAt(s, argInt(a, "channel"), err);
    if (!c) return fail(err);
    if (s.harmony.chords.empty()) return fail("the chord lane is empty: add chords first (action add, type or generate)");
    const Tick from = toTicks(s, argNum(a, "from", 0));
    const Tick to = has(a, "to") ? toTicks(s, argNum(a, "to")) : from + s.patternLength(*p);
    if (to <= from) return fail("to must be after from");
    int root = 0, scale = 1;
    keyAtOr(s, from, root, scale);
    chord::ChordProgression prog = harmony::progressionOf(s.harmony, from, to, root, scale);
    if (prog.chords.empty()) return fail("no chord sounds between from and to");
    prog.octave = static_cast<int>(argInt(a, "octave", 5));
    std::vector<Note> written = chord::render(prog, 0, true, argBool(a, "bass", true));
    const ObjectId pid = p->id, cid = c->id;
    const bool replace = argBool(a, "replace", true);
    changed = d.editPattern(pid, "write chords", [&](Pattern& x) {
      auto& v = x.notes[cid];
      if (replace) v.clear();
      v.insert(v.end(), written.begin(), written.end());
      std::sort(v.begin(), v.end(), [](const Note& l, const Note& r) { return l.start != r.start ? l.start < r.start : l.pitch < r.pitch; });
    });
    what = "wrote " + std::to_string(written.size()) + " notes";
  } else {
    return fail("unknown action \"" + action + "\": list, set_key, remove_key, add, type, edit, remove, clear, generate, from_pattern, to_pattern");
  }
  if (!changed) return fail("nothing changed (" + what + " left the lane as it was)");
  Json j = chordLaneJson(d.song());
  j.object["done"] = jstr(what);
  return ok(j, "chord lane: " + what);
}

// =============================================================== notes ====
// What a note belongs to: the project's notes, a channel's track notes, a page of a Notes plugin.
struct NoteTarget {
  enum Kind { Project, Track, Plugin } kind = Project;
  ObjectId owner = kNoId;  // channel or mixer track
  int slot = -1;
  int page = 0;  // Notes plugin: from 0
};

bool noteTarget(const Song& s, const Json& a, NoteTarget& t, std::string& err) {
  const std::string w = argStr(a, "target", "project");
  if (w == "project" || w == "song") return true;
  if (w.compare(0, 8, "channel/") == 0) {
    const Channel* c = channelAt(s, std::atoll(w.c_str() + 8), err);
    if (!c) return false;
    t.kind = NoteTarget::Track, t.owner = c->id;
    return true;
  }
  if (w.compare(0, 6, "mixer/") == 0) {
    const size_t sl = w.find("/slot/");
    if (sl == std::string::npos) {
      err = "a Notes plugin is mixer/N/slot/K";
      return false;
    }
    const MixerTrack* m = mixerAt(s, std::atoll(w.c_str() + 6), err);
    if (!m) return false;
    const long long k = std::atoll(w.c_str() + sl + 6);
    if (k < 1 || k > static_cast<long long>(m->slots.size()) || m->slots[static_cast<size_t>(k - 1)].plugin.type != "gl.notes") {
      err = "no Notes plugin in that slot (add one with add_plugin plugin gl.notes)";
      return false;
    }
    t.kind = NoteTarget::Plugin, t.owner = m->id, t.slot = static_cast<int>(k - 1);
    t.page = static_cast<int>(argInt(a, "page", 1)) - 1;
    return true;
  }
  err = "target is project, channel/N (track notes) or mixer/N/slot/K (a Notes plugin, with page)";
  return false;
}

std::string noteTextOf(const Song& s, const NoteTarget& t) {
  if (t.kind == NoteTarget::Project) return s.info.comments;
  if (t.kind == NoteTarget::Track) return s.channel(t.owner) ? s.channel(t.owner)->notes : std::string();
  const MixerTrack* m = s.mixerTrack(t.owner);
  if (!m) return {};
  const auto pages = packs::utility::decodeNotes(m->slots[static_cast<size_t>(t.slot)].plugin.data);
  return t.page >= 0 && t.page < static_cast<int>(pages.size()) ? pages[static_cast<size_t>(t.page)] : std::string();
}

bool writeNoteText(Document& d, const NoteTarget& t, const std::string& text) {
  if (t.kind == NoteTarget::Project) {
    if (d.song().info.comments == text) return false;
    d.editSong("edit project notes", [&](Song& x) { x.info.comments = text; });
    return true;
  }
  if (t.kind == NoteTarget::Track) return d.editChannel(t.owner, "edit track notes", [&](Channel& c) { c.notes = text; });
  const int slot = t.slot, page = t.page;
  return d.editMixerTrack(t.owner, "edit notes page", [&](MixerTrack& m) {
    PluginState& p = m.slots[static_cast<size_t>(slot)].plugin;
    auto pages = packs::utility::decodeNotes(p.data);
    if (static_cast<int>(pages.size()) <= page) pages.resize(static_cast<size_t>(page) + 1);
    pages[static_cast<size_t>(page)] = text;
    p.data = packs::utility::encodeNotes(pages);
  });
}

std::string targetName(const Song& s, const NoteTarget& t) {
  if (t.kind == NoteTarget::Project) return "project";
  if (t.kind == NoteTarget::Track) return "channel/" + std::to_string(channelNumber(s, t.owner));
  return "mixer/" + std::to_string(s.mixerIndex(t.owner)) + "/slot/" + std::to_string(t.slot + 1) + " page " + std::to_string(t.page + 1);
}

// Every note text of the song with where it is (for todos).
std::vector<std::pair<NoteTarget, std::string>> allNotes(const Song& s) {
  std::vector<std::pair<NoteTarget, std::string>> v;
  v.push_back({NoteTarget{}, s.info.comments});
  for (const auto& c : s.channels)
    if (!c.notes.empty()) v.push_back({NoteTarget{NoteTarget::Track, c.id, -1, 0}, c.notes});
  for (const auto& m : s.mixer)
    for (size_t k = 0; k < m.slots.size(); ++k)
      if (m.slots[k].plugin.type == "gl.notes") {
        const auto pages = packs::utility::decodeNotes(m.slots[k].plugin.data);
        for (size_t pg = 0; pg < pages.size(); ++pg) v.push_back({NoteTarget{NoteTarget::Plugin, m.id, static_cast<int>(k), static_cast<int>(pg)}, pages[pg]});
      }
  return v;
}

std::string ids(ObjectId id) { return std::to_string(static_cast<unsigned long long>(id)); }

// The note reference ("[label](gl:...)") of an object path. Markers, playlist tracks and scenes get
// their reference id first (one undo step, as the app does when a note first refers to one).
bool referenceOf(Environment& env, const std::string& path, std::string& target, std::string& label, std::string& err) {
  Document& d = env.doc;
  const Song& s = d.song();
  auto num = [&](size_t from) { return std::atoll(path.c_str() + from); };
  auto starts = [&](const char* p) { return path.compare(0, std::strlen(p), p) == 0; };
  if (starts("plugin:")) {
    const PluginInfo* p = findPlugin(path.substr(7));
    if (!p) {
      err = "no plugin type " + path.substr(7);
      return false;
    }
    target = "gl:plugin/" + p->type, label = p->name;
    return true;
  }
  if (starts("time/")) {
    const Tick t = toTicks(s, std::atof(path.c_str() + 5));
    target = "gl:t/" + std::to_string(t), label = "Bar " + std::to_string(t / std::max<Tick>(1, s.barTicks()) + 1);
    return true;
  }
  if (starts("chord/")) {
    Json v = jnum(static_cast<double>(num(6)));
    const HarmonyChord* c = chordRef(s, v, err);
    if (!c) return false;
    target = "gl:chord/" + ids(c->id), label = c->symbol();
    return true;
  }
  if (starts("channel/")) {
    const Channel* c = channelAt(s, num(8), err);
    if (!c) return false;
    target = "gl:ch/" + ids(c->id), label = c->name;
    return true;
  }
  if (starts("pattern/")) {
    const Pattern* p = patternAt(s, num(8), err);
    if (!p) return false;
    target = "gl:pat/" + ids(p->id), label = p->name;
    return true;
  }
  if (starts("mixer/")) {
    const MixerTrack* m = mixerAt(s, num(6), err);
    if (!m) return false;
    const size_t sl = path.find("/slot/");
    if (sl != std::string::npos) {
      const long long k = std::atoll(path.c_str() + sl + 6);
      if (k < 1 || k > static_cast<long long>(m->slots.size()) || m->slots[static_cast<size_t>(k - 1)].plugin.empty()) {
        err = "no plugin in that slot";
        return false;
      }
      target = "gl:slot/" + ids(m->id) + "/" + std::to_string(k - 1), label = pluginName(m->slots[static_cast<size_t>(k - 1)].plugin.type);
      return true;
    }
    target = "gl:mix/" + ids(m->id), label = mixerTrackName(s, static_cast<size_t>(s.mixerIndex(m->id)));
    return true;
  }
  if (starts("clip/")) {
    const Clip* c = s.clip(static_cast<ObjectId>(num(5)));
    if (!c) {
      err = "no clip with that id (get_playlist lists them)";
      return false;
    }
    const Pattern* p = c->kind == ClipKind::Pattern ? s.pattern(c->pattern) : nullptr;
    target = "gl:clip/" + ids(c->id), label = !c->name.empty() ? c->name : p ? p->name : std::string("Clip");
    return true;
  }
  if (starts("automation/")) {
    const long long n = num(11);
    if (n < 1 || n > static_cast<long long>(s.automations.size())) {
      err = "no automation clip " + std::to_string(n);
      return false;
    }
    const AutomationClip& c = s.automations[static_cast<size_t>(n - 1)];
    target = "gl:auto/" + ids(c.id), label = c.name.empty() ? std::string("Automation") : c.name;
    return true;
  }
  if (starts("lfo/")) {
    const long long n = num(4);
    if (n < 1 || n > static_cast<long long>(s.lfos.size())) {
      err = "no LFO " + std::to_string(n);
      return false;
    }
    const SongLfo& l = s.lfos[static_cast<size_t>(n - 1)];
    target = "gl:lfo/" + ids(l.id), label = l.name.empty() ? "LFO " + std::to_string(n) : l.name;
    return true;
  }
  if (starts("room/")) {
    const long long n = num(5);
    if (n < 1 || n > roomops::roomCount(s)) {
      err = "no Stage room " + std::to_string(n);
      return false;
    }
    target = "gl:room/" + ids(roomops::roomIdAt(s, static_cast<int>(n - 1))), label = roomops::roomName(s, static_cast<int>(n - 1));
    return true;
  }
  if (starts("marker/") || starts("track/") || starts("scene/")) {
    const bool marker = starts("marker/"), track = starts("track/");
    const long long n = num(marker ? 7 : 6);
    const size_t count = marker ? s.markers.size() : track ? s.tracks.size()
                                                         : std::max(s.live.scenes.size(), static_cast<size_t>(std::max(0, trackmodes::sceneCount(s))));
    if (n < 1 || n > static_cast<long long>(count)) {
      err = std::string("no ") + (marker ? "marker " : track ? "playlist track " : "scene ") + std::to_string(n);
      return false;
    }
    const size_t i = static_cast<size_t>(n - 1);
    ObjectId id = marker ? s.markers[i].id : track ? s.tracks[i].id : (i < s.live.scenes.size() ? s.live.scenes[i].id : kNoId);
    if (id == kNoId)
      d.editSong("refer to it in notes", [&](Song& x) {
        if (marker) {
          x.markers[i].id = x.allocateId(), id = x.markers[i].id;
        } else if (track) {
          x.tracks[i].id = x.allocateId(), id = x.tracks[i].id;
        } else {
          if (x.live.scenes.size() <= i) x.live.scenes.resize(i + 1);
          x.live.scenes[i].id = x.allocateId(), id = x.live.scenes[i].id;
        }
      });
    const Song& now = d.song();
    if (marker) target = "gl:marker/" + ids(id), label = now.markers[i].name.empty() ? std::string("Marker") : now.markers[i].name;
    else if (track) target = "gl:track/" + ids(id), label = now.tracks[i].name.empty() ? "Track " + std::to_string(n) : now.tracks[i].name;
    else target = "gl:scene/" + ids(id), label = now.live.scenes[i].name.empty() ? "Scene " + std::to_string(n) : now.live.scenes[i].name;
    return true;
  }
  err = "reference paths: channel/N, pattern/N, mixer/N, mixer/N/slot/K, clip/<id>, automation/N, marker/N, track/N, scene/N, lfo/N, "
        "room/N, chord/N, time/<beats>, plugin:<type>";
  return false;
}

ToolResult tNotes(Environment& env, const Json& a) {
  Document& d = env.doc;
  const Song& s = d.song();
  const std::string action = argStr(a, "action", "read");
  std::string err;
  if (action == "todos") {
    Json list = Json::makeArray();
    size_t open = 0;
    for (const auto& [t, text] : allNotes(s)) {
      if (text.find('[') == std::string::npos) continue;
      for (const auto& task : notetext::tasks(text)) {
        if (!task.checked) ++open;
        list.array.push_back(jobj({{"target", jstr(targetName(s, t))}, {"line", jnum(task.line + 1)}, {"done", jbool(task.checked)}, {"text", jstr(task.text)}}));
      }
    }
    return ok(jobj({{"todos", list}, {"open", jnum(static_cast<double>(open))}}), std::to_string(list.array.size()) + " to-dos");
  }
  if (action == "reference") {
    std::string target, label;
    if (!referenceOf(env, argStr(a, "path"), target, label, err)) return fail(err);
    if (has(a, "label")) label = argStr(a, "label");
    notetext::Ref r{target, label, notetext::refKindOf(target), true};
    return ok(jobj({{"markup", jstr(notetext::refMarkup(r))}, {"target", jstr(target)}, {"label", jstr(label)},
                    {"hint", jstr("put the markup in a note (action append or write): it shows as a chip that opens what it points to")}}),
              "reference " + target);
  }
  NoteTarget t;
  if (!noteTarget(s, a, t, err)) return fail(err);
  if (t.kind == NoteTarget::Plugin && (t.page < 0 || t.page >= 100)) return fail("page is 1..100");
  const std::string text = noteTextOf(s, t);
  if (action == "read") {
    Json lines = Json::makeArray();
    const notetext::Doc doc = notetext::parse(text);
    Json refs = Json::makeArray();
    for (const auto& r : doc.refs)
      if (r.atomic) refs.array.push_back(jobj({{"target", jstr(r.target)}, {"label", jstr(r.label)}}));
    Json j = jobj({{"target", jstr(targetName(s, t))}, {"text", jstr(text)}, {"lines", jnum(static_cast<double>(doc.lines.size()))}, {"references", refs}});
    if (t.kind == NoteTarget::Plugin) {
      const MixerTrack* m = s.mixerTrack(t.owner);
      const auto pages = packs::utility::decodeNotes(m->slots[static_cast<size_t>(t.slot)].plugin.data);
      size_t used = 0;  // pages up to the last one with text
      for (size_t k = 0; k < pages.size(); ++k)
        if (!pages[k].empty()) used = k + 1;
      j.object["pages"] = jnum(static_cast<double>(used));
    }
    return ok(j, "read notes of " + targetName(s, t));
  }
  std::string next;
  if (action == "write") {
    next = argStr(a, "text");
  } else if (action == "append") {
    next = text;
    if (!next.empty() && next.back() != '\n') next += '\n';
    next += argStr(a, "text");
  } else if (action == "check") {
    const int line = static_cast<int>(argInt(a, "line", 0)) - 1;
    const auto tasks = notetext::tasks(text);
    const auto it = std::find_if(tasks.begin(), tasks.end(), [&](const notetext::Task& k) { return k.line == line; });
    if (it == tasks.end()) return fail("line " + std::to_string(line + 1) + " is not a to-do (action todos lists them with their lines)");
    const bool want = argBool(a, "done", !it->checked);
    if (want == it->checked) return fail("that to-do is already " + std::string(want ? "done" : "open"));
    next = notetext::toggleTask(text, line);
  } else {
    return fail("unknown action \"" + action + "\": read, write, append, todos, check, reference");
  }
  if (next.size() > (1u << 20)) return fail("notes are limited to 1 MB");
  if (!writeNoteText(d, t, next)) return fail("nothing changed");
  return ok(jobj({{"target", jstr(targetName(s, t))}, {"text", jstr(noteTextOf(d.song(), t))}}), action + " notes of " + targetName(d.song(), t));
}

// ============================================================== layouts ====
ToolResult tLayout(Environment& env, const Json& a) {
  std::string active = env.app.layout ? env.app.layout() : std::string();
  if (has(a, "switch")) {
    if (!env.allowEdits || env.propose) return fail(env.allowEdits ? "switching the layout is not a proposal: ask the user, or switch to Allow changes" : env.editsOffMessage);
    if (!env.app.setLayout) return fail("switching the layout needs the Gridline app (the headless server has no window)");
    const std::string want = lowerStr(argStr(a, "switch"));
    std::string id;
    for (int i = 0; i < layout::kPresetCount; ++i) {
      const auto p = static_cast<layout::Preset>(i);
      if (want == layout::id(p) || want == lowerStr(layout::displayName(p))) id = layout::id(p);
    }
    if (id.empty()) return fail("no layout \"" + argStr(a, "switch") + "\": Studio, Clips, Smooth or Tracker");
    std::string err;
    if (!env.app.setLayout(id, err)) return fail(err.empty() ? "could not switch the layout" : err);
    active = id;  // the window changes on the next frame
  }
  Json list = Json::makeArray();
  for (int i = 0; i < layout::kPresetCount; ++i) {
    const auto p = static_cast<layout::Preset>(i);
    Json j = jobj({{"id", jstr(layout::id(p))}, {"name", jstr(layout::displayName(p))}, {"beta", jbool(layout::isBeta(p))}, {"about", jstr(layout::blurb(p))}});
    if (!active.empty()) j.object["active"] = jbool(active == layout::id(p));
    list.array.push_back(std::move(j));
  }
  Json j = jobj({{"layouts", list}});
  if (!active.empty()) j.object["active"] = jstr(active);
  if (has(a, "switch")) j.object["note"] = jstr("the window changes on the next frame. The layout is the user's own setting, not part of the project");
  else if (!env.app.layout) j.object["note"] = jstr("the headless server has no window: connect to the app to see or switch the layout");
  ToolResult r = ok(j, has(a, "switch") ? "layout " + argStr(a, "switch") : "layouts");
  r.changed = has(a, "switch");
  return r;
}

// ============================================================== library ====
ToolResult tBrowse(Environment& env, const Json& a) {
  if (!env.app.browse) return fail("the browser's library needs the Gridline app (connect to the running app)");
  const size_t limit = static_cast<size_t>(argInt(a, "limit", 50));
  const auto files = env.app.browse(argStr(a, "query"), limit + 1);
  Json list = Json::makeArray();
  for (size_t i = 0; i < files.size() && i < limit; ++i) {
    const auto& f = files[i];
    Json j = jobj({{"path", jstr(f.path)}, {"kind", jstr(f.kind)}});
    if (f.seconds > 0) j.object["seconds"] = jnum(round4(f.seconds));
    if (f.bpm > 0) j.object["bpm"] = jnum(round4(f.bpm));
    if (f.key >= 0) j.object["key"] = jstr(browse::keyName(f.key, f.minor));
    if (!f.tags.empty()) {
      Json t = Json::makeArray();
      for (const auto& x : f.tags) t.array.push_back(jstr(x));
      j.object["tags"] = t;
    }
    list.array.push_back(std::move(j));
  }
  Json j = jobj({{"files", list}});
  if (files.size() > limit) j.object["more"] = jstr("narrow the query or raise limit");
  j.object["hint"] = jstr("add_channel with sample: <path> makes a Sampler channel playing an audio file");
  return ok(j, std::to_string(list.array.size()) + " files");
}

bool within(const fs::path& p, const fs::path& root) {
  auto pi = p.begin();
  for (auto ri = root.begin(); ri != root.end(); ++ri, ++pi) {
    if (ri->empty()) continue;
    if (pi == p.end() || *pi != *ri) return false;
  }
  return true;
}

}  // namespace

// The audio file an assistant asked to load (a Sampler's sample): it must exist and lie inside the
// project folder, the export folder or a folder of the browser's library (after resolving "..", links).
bool readableAudio(const Environment& env, const std::string& requested, std::string& out, std::string& err) {
  std::vector<std::string> roots = env.writeRoots();
  if (env.app.libraryRoots)
    for (const auto& r : env.app.libraryRoots()) roots.push_back(r);
  if (roots.empty()) {
    err = "no folder to read from: save the project first, choose an export folder, or connect to the app (its browser's library)";
    return false;
  }
  if (requested.empty() || requested.size() > 1024 || requested.find('\0') != std::string::npos) {
    err = "invalid path";
    return false;
  }
  std::error_code ec;
  fs::path req(requested);
  fs::path full = req.is_absolute() ? req : fs::path(roots.front()) / req;
  fs::path canon = fs::canonical(full, ec);
  if (ec || !fs::is_regular_file(canon, ec)) {
    err = "no such file: " + requested;
    return false;
  }
  bool inside = false;
  for (const auto& r : roots) {
    fs::path rc = fs::weakly_canonical(fs::path(r), ec);
    if (!ec && !rc.empty() && within(canon, rc)) inside = true;
  }
  if (!inside) {
    err = "the file is outside the folders assistants may read (the project folder, the export folder and the browser's library folders)";
    return false;
  }
  if (browse::kindOf(canon.string()) != browse::Kind::Audio) {
    err = "not an audio file (wav, flac, mp3, ogg, aiff ...)";
    return false;
  }
  out = canon.string();
  return true;
}

void addSongTools(std::vector<Tool>& v) {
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
  add("chord_lane", "chord lane and song key",
      "The song's chord lane and key track, which the piano roll's chord tones, Autox's key and the chord tool follow. Actions: "
      "list (default); set_key (key \"A minor\", position in beats); remove_key (key number); add (symbol \"Am7\", start, length in "
      "beats, default a bar); type (text \"C Am F G\" or \"Dm7 | G7 | Cmaj7\", start, each); edit (chord number or id: symbol, start, "
      "length, transpose); remove (chords [numbers]); clear (keys: also the key track); generate (key, count, each, adventure 0..1, "
      "seed, start); from_pattern (reads the chords of a pattern's notes: pattern, channel, start where the pattern sits); "
      "to_pattern (writes the lane's chords from..to as notes: pattern, channel, octave, bass, replace). One undo step. "
      "Example: {\"action\": \"type\", \"text\": \"Am F C G\", \"start\": 0}",
      objSchema({{"action", enumP("What to do (default list)", {"list", "set_key", "remove_key", "add", "type", "edit", "remove", "clear", "generate", "from_pattern", "to_pattern"})},
                 {"key", prop("string", "set_key / generate: the key (\"A minor\", \"Eb major\", \"D dorian\"); remove_key: its number as text or use keyNumber")},
                 {"position", numP("set_key: from this beat on (default 0)", 0, 1e7)},
                 {"symbol", strP("add / edit: a chord symbol (C, Am7, F#maj9/A, Bb7(b9), Gsus4)", 64)},
                 {"text", strP("type: chords separated by spaces, commas, dashes or bars", 4096)},
                 {"start", numP("add / type / generate / from_pattern / edit: start in beats", 0, 1e7)},
                 {"length", numP("add / edit: length in beats", 0.0001, 1e6)},
                 {"each", numP("type / generate: beats per chord (default a bar)", 0.0001, 1e6)},
                 {"chord", numP("edit: chord number (1 = first) or id", 1, 1e12)},
                 {"chords", arrP("remove: chord numbers or ids", prop("number", "chord"), 20000)},
                 {"transpose", intP("edit: semitones", -24, 24)},
                 {"keys", boolP("clear: also remove the key track")},
                 {"count", intP("generate: number of chords (default 4)", 1, 64)},
                 {"adventure", numP("generate: 0 common moves .. 1 borrowed and surprising (default 0.3)", 0, 1)},
                 {"seed", intP("generate: random seed", 0, 2147483647)},
                 {"pattern", intP(kPatternD, 1, 999)},
                 {"channel", intP(kChannelD, 1, 999)},
                 {"from", numP("to_pattern: lane start in beats (default 0)", 0, 1e7)},
                 {"to", numP("to_pattern: lane end in beats (default from + the pattern's length)", 0, 1e7)},
                 {"octave", intP("to_pattern: octave of the chord roots (5: C5 = 60)", 1, 8)},
                 {"bass", boolP("to_pattern: also the bass note (default true)")},
                 {"replace", boolP("to_pattern: replace the channel's notes in the pattern (default true)")}}),
      false, tChordLane);
  // remove_key takes a number; the schema above keeps "key" a string for set_key.
  v.back().inputSchema.object["properties"].object["key"] =
      jobj({{"type", jarr({jstr("string"), jstr("number")})}, {"description", jstr("set_key / generate: the key (\"A minor\", \"Eb major\", \"D dorian\"); remove_key: the key's number (1 = first)")}});
  add("notes", "notes and references",
      "The project's notes, a channel's track notes and the pages of a Notes plugin (note text: # heading, - list, [ ] to-do, "
      "**bold**, [label](gl:...) references that show as chips). Actions: read (default), write (replace), append (a new line), "
      "todos (every to-do of every note with its line), check (line, done), reference (path: the markup that refers to a channel, "
      "pattern, mixer track, plugin, clip, marker, playlist track, scene, LFO, Stage room, chord, time or plugin type). Edits are one "
      "undo step. Example: {\"action\": \"append\", \"target\": \"channel/2\", \"text\": \"[ ] tighten the bass\"}",
      objSchema({{"action", enumP("What to do (default read)", {"read", "write", "append", "todos", "check", "reference"})},
                 {"target", strP("project (default), channel/N (track notes) or mixer/N/slot/K (a Notes plugin)", 64)},
                 {"page", intP("Notes plugin page (default 1)", 1, 100)},
                 {"text", strP("write / append: note text", 1u << 20)},
                 {"line", intP("check: the to-do's line (from todos)", 1, 1000000)},
                 {"done", boolP("check: ticked or not (default: the other way round)")},
                 {"path", strP("reference: an object path (channel/2, marker/1, scene/3, chord/1, time/16, plugin:gl.reverb ...)", 256)},
                 {"label", strP("reference: the chip's text (default the object's name)", 256)}}),
      false, tNotes);
  add("layout", "window layout",
      "Gridline's four window layouts (Studio, Clips, Smooth, Tracker): which one is on screen, which are marked Beta, and switching "
      "to another one (the user's own setting, as View > Window layout; never part of the project). Menus and command ids differ per "
      "layout: list_commands again after a switch. Example: {\"switch\": \"tracker\"}",
      objSchema({{"switch", strP("Switch to this layout: studio, clips, smooth, tracker (id or name)", 32)}}), true, tLayout)
      .grouped = false;
  add("browse", "search the library",
      "Searches the browser's library (Gridline's content folders and the folders the user added) like the browser's search box: "
      "words, type:audio, bpm:120-130, key:Am, len:<2, tag:..., sound:kick. Returns file paths with length, tempo, key and tags. "
      "Example: {\"query\": \"kick type:audio\"}",
      objSchema({{"query", strP("Search text", 256)}, {"limit", intP("Most files (default 50)", 1, 500)}}, {"query"}), true, tBrowse);
}

}  // namespace gl::mcp::detail
