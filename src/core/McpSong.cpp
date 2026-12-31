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
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <set>
#include "BrowserIndex.h"
#include "ChordRead.h"
#include "ChordTools.h"
#include "Harmony.h"
#include "LayoutPreset.h"
#include "McpInternal.h"
#include "NoteText.h"
#include "NoteTools.h"
#include "ProjectInterop.h"
#include "SongTools.h"
#include "StageRoomOps.h"
#include "TrackModes.h"
#include "../host/PluginReport.h"
#include "../packs/utility/utility.h"
#include "ClampSafe.h"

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
// One chord of the lane as the tool lists it (number, id, symbol, start, length, numeral in the key there).
Json chordJ(const Song& s, size_t i) {
  const HarmonyChord& c = s.harmony.chords[i];
  Json j = jobj({{"chord", jnum(static_cast<double>(i + 1))},
                 {"id", jnum(c.id)},
                 {"symbol", jstr(c.symbol())},
                 {"start", songBeatsJ(s, c.start)},
                 {"length", beatsJ(s, c.length)}});
  if (const HarmonyKey* k = harmony::keyAt(s.harmony, c.start))
    j.object["numeral"] = jstr(chord::romanName(harmony::chordOf(c.spell), k->root, k->scale));
  return j;
}

Json chordLaneJson(const Song& s) {
  Json keys = Json::makeArray(), chords = Json::makeArray();
  for (size_t i = 0; i < s.harmony.keys.size(); ++i) {
    const HarmonyKey& k = s.harmony.keys[i];
    keys.array.push_back(jobj({{"key", jnum(static_cast<double>(i + 1))},
                               {"id", jnum(k.id)},
                               {"position", songBeatsJ(s, k.pos)},
                               {"name", jstr(harmony::keyName(k, harmony::keyUsesFlats(k.root, k.scale)))}}));
  }
  for (size_t i = 0; i < s.harmony.chords.size(); ++i) chords.array.push_back(chordJ(s, i));
  return jobj({{"keys", keys}, {"chords", chords}, {"shown", jbool(s.harmony.showsLane())}});
}

// K-477 H7: where next / context read: a song beat (position), or a pattern's placement (the one under `at`,
// else its first) plus `offset` beats into it.
bool lanePosition(const Song& s, const Json& a, Tick& t, std::string& err) {
  if (!has(a, "pattern")) {
    t = songTicks(s, argNum(a, "position", 0));
    return true;
  }
  const Pattern* p = patternAt(s, argInt(a, "pattern"), err);
  if (!p) return false;
  const Tick under = has(a, "at") ? songTicks(s, argNum(a, "at")) : Tick(-1);
  t = ops::patternSongPosition(s, p->id, kNoId, under) + toTicks(s, argNum(a, "offset", 0));
  return true;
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
  } else if (action == "next") {  // K-477 H7: the chord that starts next after a position (read only)
    Tick t = 0;
    if (!lanePosition(s, a, t, err)) return fail(err);
    size_t best = s.harmony.chords.size();
    for (size_t i = 0; i < s.harmony.chords.size(); ++i)
      if (s.harmony.chords[i].start > t && (best == s.harmony.chords.size() || s.harmony.chords[i].start < s.harmony.chords[best].start)) best = i;
    if (best == s.harmony.chords.size()) return ok(jobj({{"position", songBeatsJ(s, t)}, {"chord", Json()}}), "no chord after this");
    return ok(jobj({{"position", songBeatsJ(s, t)}, {"chord", chordJ(s, best)}, {"in", beatsJ(s, s.harmony.chords[best].start - t)}}),
              "next: " + s.harmony.chords[best].symbol());
  } else if (action == "context") {  // K-477 H7: the chord, its tones and the key at a position (read only)
    Tick t = 0;
    if (!lanePosition(s, a, t, err)) return fail(err);
    Json out = jobj({{"position", songBeatsJ(s, t)}, {"chord", Json()}, {"tones", Json::makeArray()}, {"key", Json()}});
    const ops::KeyAt k = ops::keyAt(s, t);
    HarmonyKey hk;
    hk.root = k.root, hk.scale = k.scale;
    const bool flats = k.found() ? harmony::keyUsesFlats(k.root, k.scale) : false;
    if (k.found()) out.object["key"] = jstr(harmony::keyName(hk, flats));
    std::string summary = "no chord";
    if (const HarmonyChord* c = harmony::chordAt(s.harmony, t)) {
      for (size_t i = 0; i < s.harmony.chords.size(); ++i)
        if (&s.harmony.chords[i] == c) out.object["chord"] = chordJ(s, i);
      const auto pcs = harmony::pitchClasses(c->spell);
      const int root = ((c->spell.root % 12) + 12) % 12;
      const bool flat = k.found() ? flats : c->symbol().size() > 1 && c->symbol()[1] == 'b';
      for (int d = 0; d < 12; ++d)
        if (pcs[static_cast<size_t>((root + d) % 12)]) out.object["tones"].array.push_back(jstr(harmony::noteName((root + d) % 12, flat)));
      summary = c->symbol();
    }
    if (k.found()) summary += " in " + out.object["key"].str;
    return ok(std::move(out), summary);
  } else if (action == "set_key") {
    int root = 0, scale = 1;
    if (!parseKeyText(argStr(a, "key"), root, scale))
      return fail("give the key as a note and a scale: \"A minor\", \"C major\", \"F# dorian\" (scales: " + scaleNames() + ")");
    const Tick pos = songTicks(s, argNum(a, "position", 0));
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
    const Tick start = songTicks(s, argNum(a, "start", 0));
    const Tick len = has(a, "length") ? toTicks(s, argNum(a, "length")) : bar;
    if (len <= 0) return fail("length must be more than 0 beats");
    changed = d.editHarmony("add chord", [&](Harmony& h, Song& ids) { harmony::placeChord(h, ids, start, len, sp); });
    what = "added " + harmony::format(sp);
  } else if (action == "type") {
    const Tick start = songTicks(s, argNum(a, "start", 0));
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
    const Tick start = has(a, "start") ? songTicks(s, argNum(a, "start")) : c->start;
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
    const Tick start = songTicks(s, argNum(a, "start", 0));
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
    const Tick at = songTicks(s, argNum(a, "start", 0));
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
    const Tick from = songTicks(s, argNum(a, "from", 0));
    const Tick to = has(a, "to") ? songTicks(s, argNum(a, "to")) : from + s.patternLength(*p);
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
    const Tick t = songTicks(s, std::atof(path.c_str() + 5));
    target = "gl:t/" + std::to_string(t), label = "Bar " + std::to_string((t - songOrigin(s)) / std::max<Tick>(1, s.barTicks()) + 1);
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
    // K-534: Clips and Smooth are not in 0.8.0; say so plainly rather than switch to something else.
    if (layout::retiredId(want))
      return fail("Clips and Smooth are not in this version of Gridline (they are being rebuilt). The project's clips and track data are "
                  "kept. Available layouts: Studio, Tracker");
    std::string id;
    for (int i = 0; i < layout::kPresetCount; ++i) {
      const auto p = static_cast<layout::Preset>(i);
      if (want == layout::id(p) || want == lowerStr(layout::displayName(p))) id = layout::id(p);
    }
    if (id.empty()) return fail("no layout \"" + argStr(a, "switch") + "\": Studio or Tracker");
    std::string err;
    if (!env.app.setLayout(id, err)) return fail(err.empty() ? "could not switch the layout" : err);
    active = id;  // the window changes on the next frame
  }
  Json list = Json::makeArray();
  for (int i = 0; i < layout::kPresetCount; ++i) {
    const auto p = static_cast<layout::Preset>(i);
    Json j = jobj({{"id", jstr(layout::id(p))}, {"name", jstr(layout::displayName(p))}, {"about", jstr(layout::blurb(p))}});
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
// K-478 L5: a pitched one-shot's root as a note name (C4 = 60).
std::string noteName(int midi) {
  static const char* n[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
  return midi < 0 || midi > 127 ? std::string() : std::string(n[midi % 12]) + std::to_string(midi / 12 - 1);
}

Json libraryFileJ(const AppBridge::LibraryFile& f) {
  Json j = jobj({{"path", jstr(f.path)}, {"kind", jstr(f.kind)}});
  if (f.seconds > 0) j.object["seconds"] = jnum(round4(f.seconds));
  if (f.bpm > 0) {
    j.object["bpm"] = jnum(round4(f.bpm));
    j.object["bpm_from"] = jstr(f.bpmHeard ? "audio" : "name");
  }
  if (f.key >= 0) {
    j.object["key"] = jstr(browse::keyName(f.key, f.minor));
    j.object["key_from"] = jstr(f.keyHeard ? "audio" : "name");
  }
  if (!f.tags.empty()) {
    Json t = Json::makeArray();
    for (const auto& x : f.tags) t.array.push_back(jstr(x));
    j.object["tags"] = t;
  }
  // K-478 L5: the library's facts, when it has them.
  if (!f.sound.empty()) {
    j.object["sound"] = jstr(f.sound);
    if (f.soundConf > 0) j.object["sound_conf"] = jnum(round4(f.soundConf));
  }
  if (!f.shot.empty()) j.object["shot"] = jstr(f.shot);
  if (f.root >= 0) j.object["root"] = jstr(noteName(f.root));
  if (f.tone >= 0) j.object["tone"] = jnum(round4(f.tone));
  if (f.lufs > -143) j.object["lufs"] = jnum(std::round(f.lufs * 10.0f) / 10.0);
  if (f.peak > -143) j.object["peak"] = jnum(std::round(f.peak * 10.0f) / 10.0);
  if (f.hasFit) {
    j.object["fit"] = jnum(round4(f.fit));
    j.object["transpose"] = jnum(f.transpose);
    j.object["why"] = jstr(f.why);
  }
  return j;
}

ToolResult tBrowse(Environment& env, const Json& a) {
  if (!env.app.browse) return fail("the browser's library needs the Gridline app (connect to the running app)");
  const size_t limit = static_cast<size_t>(argInt(a, "limit", 50));
  // K-478 L5: the filters as the search box's keys, after the query's own words.
  std::string query = argStr(a, "query");
  static const std::pair<const char*, const char*> keys[] = {{"type", "sound"}, {"shot", "shot"}, {"key", "key"},   {"bpm", "bpm"},
                                                             {"length", "len"}, {"tone", "tone"}, {"loud", "loud"}, {"root", "root"}};
  for (const auto& [arg, key] : keys) {
    if (!has(a, arg)) continue;
    const std::string v = argStr(a, arg);
    if (v.empty() || v.find_first_of(" \t\r\n\"") != std::string::npos)
      return fail(std::string(arg) + ": one value without spaces or quotes (e.g. " + (std::string(arg) == "bpm" ? "120-130" : "kick") + ")");
    query += " " + std::string(key) + ":" + v;
  }
  if (has(a, "like")) {
    const std::string p = argStr(a, "like");
    if (p.empty() || p.find('"') != std::string::npos) return fail("like: a library file's path (without quotes)");
    query += " like:\"" + p + "\"";
  }
  if (has(a, "fits_min")) {
    char b[32];
    std::snprintf(b, sizeof b, " fits:%.4f", argNum(a, "fits_min"));
    query += b;
  } else if (argBool(a, "fits_song")) {
    query += " fits:song";
  }
  const auto files = env.app.browse(query, limit + 1);
  Json list = Json::makeArray();
  for (size_t i = 0; i < files.size() && i < limit; ++i) list.array.push_back(libraryFileJ(files[i]));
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

constexpr const char* kOutside = "the file is outside the folders assistants may read (the project folder, the export folder and the browser's library folders)";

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
  if (onOtherComputer(requested, roots) || onOtherComputer(full.string(), roots)) {
    err = kOutside;
    return false;
  }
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
    err = kOutside;
    return false;
  }
  if (browse::kindOf(canon.string()) != browse::Kind::Audio) {
    err = "not an audio file (wav, flac, mp3, ogg, aiff ...)";
    return false;
  }
  out = canon.string();
  return true;
}

namespace {

// The strings of every plugin state inside a patch: whatever a plugin might read as a path.
void pluginTexts(const Json& j, bool inside, std::vector<std::string>& out) {
  if (inside && j.is(Json::Type::String)) out.push_back(j.str);
  for (const auto& v : j.array) pluginTexts(v, inside, out);
  for (const auto& [k, v] : j.object) pluginTexts(v, inside || k == "plugin" || k == "noteFx", out);
}

// The data of installed plugins (type and data) in one state's texts: its own, and every plugin state kept inside a
// container's data, a structured document or a stand-in's record, however deep. Data nested deeper than any of
// Gridline's own formats goes in as it is, so it counts as new.
void hostedData(const std::string& type, const std::string& data, int depth, std::set<std::string>& out) {
  if (data.empty()) return;
  if (isHostedType(type) || depth > 12) {
    out.insert(type + "\n" + data);
    return;
  }
  const size_t at = data.find_first_not_of(" \t\r\n");
  Json j;
  if (at == std::string::npos || (data[at] != '{' && data[at] != '[') || !parse(data, j)) return;
  std::function<void(const Json&, const std::string&)> walk = [&](const Json& v, const std::string& owner) {
    if (v.is(Json::Type::String)) return hostedData(owner, v.str, depth + 1, out);
    for (const Json& x : v.array) walk(x, {});
    const std::string inner = v.is(Json::Type::Object) ? v.text("type") : std::string();
    for (const auto& [k, x] : v.object) walk(x, k == "data" ? inner : std::string());
  };
  walk(j, {});
}

std::vector<const PluginState*> statesOf(const Song& s) {
  std::vector<const PluginState*> v;
  for (const Channel& c : s.channels) {
    v.push_back(&c.plugin);
    for (const PluginState& p : c.noteFx) v.push_back(&p);
  }
  for (const MixerTrack& m : s.mixer)
    for (const EffectSlot& e : m.slots) v.push_back(&e.plugin);
  return v;
}

void hostedData(const PluginState& p, std::set<std::string>& out) {
  hostedData(p.type, p.data, 0, out);
  hostedData({}, p.original, 0, out);
  hostedData({}, p.model, 0, out);
}

// An installed plugin's own data is a block only that plugin reads: it may name any file, and Gridline cannot tell.
// A patch may move what the project has already, and never write a new one.
bool onlyKnownHostedData(const Song& before, const Song& after, std::string& err) {
  std::set<std::string> now, had;
  const auto was = statesOf(before), is = statesOf(after);
  for (size_t i = 0; i < is.size(); ++i)
    if (!(i < was.size() && was[i]->type == is[i]->type && was[i]->data == is[i]->data && was[i]->original == is[i]->original && was[i]->model == is[i]->model))
      hostedData(*is[i], now);
  if (now.empty()) return true;
  for (const PluginState* p : was) hostedData(*p, had);
  for (const std::string& b : now)
    if (!had.count(b)) {
      err = "an installed plugin's own data cannot be written here, only copied from the same plugin in this project (it is a block only the "
            "plugin reads). Set its parameters with set_parameters, load a preset with edit_channel or add_plugin (list_presets), or give "
            "data \"\" for the plugin's own start";
      return false;
    }
  return true;
}

}  // namespace

bool allowPluginFiles(const Environment& env, const Song& before, Song& after, const Json& patch, std::string& err) {
  std::vector<std::string> texts;
  pluginTexts(patch, false, texts);
  if (texts.empty()) return true;
  if (!onlyKnownHostedData(before, after, err)) return false;
  std::vector<fs::path> roots;
  std::vector<std::string> rootNames;
  std::error_code ec;
  auto addRoot = [&](const std::string& r) {
    rootNames.push_back(r);
    const fs::path c = fs::weakly_canonical(fs::u8path(r), ec);
    if (!ec && !c.empty()) roots.push_back(c);
  };
  for (const auto& r : env.writeRoots()) addRoot(r);
  if (env.app.libraryRoots)
    for (const auto& r : env.app.libraryRoots()) addRoot(r);
  // Where `p` leads, "" when outside the folders (said without a look at whether it exists).
  auto inside = [&](const fs::path& p) {
    std::error_code e;
    const fs::path c = fs::weakly_canonical(p, e);
    if (!e)
      for (const auto& r : roots)
        if (within(c, r)) return c;
    return fs::path();
  };

  // The references Gridline knows, in each plugin's own format.
  Song had = before;
  std::set<std::string> known;
  forEachRef(had, [&](std::string& p, bool) { known.insert(p); });
  forEachRef(after, [&](std::string& p, bool) {
    if (!err.empty() || known.count(p) || p.find('\0') != std::string::npos) return;
    if (onOtherComputer(p, rootNames)) {
      err = kOutside;
      return;
    }
    std::error_code e;
    const fs::path given = fs::u8path(p);
    if (!isFullPath(p)) {
      const bool there = !roots.empty() && fs::exists(roots.front() / given, e);
      if (!there && !fs::exists(given, e) && !looksLikeFilePath(p) && p.find_first_of("/\\") == std::string::npos) return;  // (a name, not a file)
    }
    const fs::path at = inside(isFullPath(p) || roots.empty() ? given : roots.front() / given);
    if (at.empty()) err = kOutside;
    else if (!fs::exists(at, e)) err = "no such file: " + p;
    else if (!isFullPath(p)) p = at.generic_u8string();
  });
  if (!err.empty()) return false;

  // Anything else in a plugin's data that names a file or folder on this disk, whatever its format.
  for (const std::string& t : texts) {
    for (size_t i = 0; i < t.size(); ++i) {
      const bool drive = i + 2 < t.size() && std::isalpha(static_cast<unsigned char>(t[i])) && t[i + 1] == ':' && (t[i + 2] == '/' || t[i + 2] == '\\');
      if (!drive && t[i] != '/' && !(t[i] == '\\' && i + 1 < t.size() && t[i + 1] == '\\')) continue;
      if (i > 0 && (std::isalnum(static_cast<unsigned char>(t[i - 1])) || t[i - 1] == '/')) continue;  // (inside a word or a path)
      std::string p = t.substr(i, std::min(t.find_first_of("\n\r\t\"|", i), i + 4096) - i);
      p.resize(std::min(p.size(), p.find('\0')));
      if (onOtherComputer(p, rootNames) && !known.count(p)) {
        const size_t name = p.find_first_not_of("/\\"), share = p.find_first_of("/\\", name);
        const bool path = (i == 0 || t[i - 1] != ':') &&  // (after a colon: a web address, or C:\\ written twice)
                          share != std::string::npos && p.find_first_not_of("/\\", share) != std::string::npos &&
                          std::all_of(p.begin() + static_cast<long>(name), p.begin() + static_cast<long>(share),
                                      [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_' || c == '$'; });
        if (path && (p[0] == '\\' || p.find('.') != std::string::npos)) {  // (coded data can hold a // of its own, never a dot)
          err = kOutside;
          return false;
        }
#if defined(_WIN32)
        continue;  // never looked at
#endif
      }
      for (; p.size() > 1; p.resize(std::min(p.find_last_of(" #,;", p.size() - 1), p.size() - 1))) {  // (what follows the name)
        std::error_code e;
        if (!known.count(p) && fs::exists(fs::u8path(p), e)) {
          if (inside(fs::u8path(p)).empty()) {
            err = kOutside;
            return false;
          }
          break;
        }
        if (p.find_last_of(" #,;") == std::string::npos) break;
      }
    }
  }
  return true;
}

// K-478 L5: more like this, for a file of the library (read limits as readableAudio: inside the library's
// folders, the project folder or the export folder; nothing is decoded, the index already knows it).
ToolResult tSimilarSamples(Environment& env, const Json& a) {
  if (!env.app.similar) return fail("the browser's library needs the Gridline app (connect to the running app)");
  const std::string requested = argStr(a, "path");
  std::string canon, err;
  if (!readableAudio(env, requested, canon, err)) return fail(err);
  const size_t count = static_cast<size_t>(argInt(a, "count", 20));
  const bool samePack = argBool(a, "same_pack"), anyType = argBool(a, "any_type");
  // The index keeps a file under the path its folder was walked by; a link in that path (macOS /var)
  // makes the canonical one differ: the path as asked first.
  auto files = fs::path(requested).is_absolute() ? env.app.similar(requested, count, samePack, anyType) : std::vector<AppBridge::LibraryFile>{};
  if (files.empty()) files = env.app.similar(canon, count, samePack, anyType);
  Json list = Json::makeArray();
  for (const auto& f : files) list.array.push_back(libraryFileJ(f));
  Json j = jobj({{"files", list}});
  if (list.array.empty())
    j.object["note"] = jstr("nothing yet: the file may not be analysed yet (library_status shows how far the library is)");
  return ok(j, std::to_string(list.array.size()) + " similar files");
}

ToolResult tLibraryStatus(Environment& env, const Json&) {
  if (!env.app.libraryStatus) return fail("the browser's library needs the Gridline app (connect to the running app)");
  Json j = env.app.libraryStatus();
  const double waiting = j.find("waiting") ? j.find("waiting")->number : 0;
  return ok(j, waiting > 0 ? std::to_string(static_cast<long long>(waiting)) + " files waiting for analysis" : "library analysed");
}

// ============================================================== versions ====
ToolResult tListVersions(Environment& env, const Json&) {
  if (!env.app.versions) return fail("versions are kept by the Gridline app: connect to the app (the headless server keeps none)");
  Json list = env.app.versions();
  const size_t n = list.array.size();
  return ok(jobj({{"versions", std::move(list)},
                  {"note", jstr("newest first; restore_version replaces the project with one as one undo step (a version of the project as "
                                "it is now is kept first)")}}),
            std::to_string(n) + " versions");
}

ToolResult tKeepVersion(Environment& env, const Json& a) {
  if (!env.app.keepVersion) return fail("versions are kept by the Gridline app: connect to the app (the headless server keeps none)");
  std::string err;
  const std::string id = env.app.keepVersion(argStr(a, "note"), err);
  if (id.empty()) return fail(err.empty() ? "no version was kept" : err);
  return ok(jobj({{"kept", jstr(id)}}), "kept version " + id);
}

ToolResult tRestoreVersion(Environment& env, const Json& a) {
  if (!env.app.restoreVersion) return fail("versions are kept by the Gridline app: connect to the app (the headless server keeps none)");
  if (env.propose)  // (a zipped project's version comes in only once its files are there: later than a proposal can see)
    return fail(std::string("Restoring a version replaces the whole project, so it cannot be proposed: the user restores it in Project versions.") + kNotProposed);
  const std::string id = argStr(a, "id");
  std::string err;
  if (!env.app.restoreVersion(id, true, err)) return fail(err.empty() ? "could not restore that version" : err);
  return ok(jobj({{"restored", jstr(id)}}), "restored version " + id);
}

// ============================================================== plugin report ====
ToolResult tPluginReport(Environment& env, const Json& a) {
  Json rep;
  if (env.app.pluginReport && !argBool(a, "measure")) {
    rep = env.app.pluginReport();
  } else {
    const double seconds = gl::clampSafe(argNum(a, "seconds", 10), 0.5, std::min(120.0, env.maxRenderSeconds));
    const Song song = env.songSnapshot ? env.songSnapshot() : env.doc.song();
    host::report::Report r;
    std::string err;
    if (!host::report::measure(song, seconds, 48000, r, err)) return fail(err);
    rep = host::report::toJson(r);
  }
  const Json* rows = rep.find("plugins");
  const size_t n = rows ? rows->array.size() : 0;
  rep.object["note"] = jstr("cpuAverage / cpuPeak: share of one core's real time (1 = a whole core); latencySamples: the delay each plugin adds, "
                            "compensated by the engine; runsIn: inside Gridline, its own process or the 32-bit bridge");
  return ok(std::move(rep), std::to_string(n) + " plugins");
}

// K-477 H3: Fit to chords on a pattern (ops::fitPattern), one undo step.
ToolResult tFitToChords(Environment& env, const Json& a) {
  Document& d = env.doc;
  const Song& s = d.song();
  std::string err;
  const Pattern* p = patternAt(s, argInt(a, "pattern"), err);
  if (!p) return fail(err);
  if (s.harmony.chords.empty()) return fail("the song has no chords: add some to the chord lane first (chord_lane)");
  static const char* const kModes[] = {"keep_passing", "nearest", "follow_root"};
  const std::string mode = argStr(a, "mode", "keep_passing");
  int mi = -1;
  for (int i = 0; i < 3; ++i)
    if (mode == kModes[i]) mi = i;
  if (mi < 0) return fail("unknown mode \"" + mode + "\": keep_passing, nearest, follow_root");
  ops::FitRequest rq;
  rq.pattern = p->id;
  if (has(a, "channel")) {
    const Channel* c = channelAt(s, argInt(a, "channel"), err);
    if (!c) return fail(err);
    rq.channels = {c->id};
    if (const Json* ns = a.find("notes"); ns && ns->is(Json::Type::Array)) {
      const auto it = p->notes.find(c->id);
      const size_t count = it == p->notes.end() ? 0 : it->second.size();
      std::vector<bool> sel(count, false);
      for (const Json& n : ns->array) {
        const long long k = n.is(Json::Type::Number) ? static_cast<long long>(n.number) : 0;
        if (k < 1 || static_cast<size_t>(k) > count) return fail("note " + std::to_string(k) + " is not one of the channel's " + std::to_string(count) + " notes");
        sel[static_cast<size_t>(k - 1)] = true;
      }
      rq.sel[c->id] = sel;
    }
  } else if (a.find("notes")) {
    return fail("notes need a channel: the note numbers are the channel's notes in the pattern");
  }
  if (has(a, "at")) {
    const Tick at = songTicks(s, argNum(a, "at"));
    for (const Clip& c : s.playlist)
      if (c.kind == ClipKind::Pattern && c.pattern == p->id && at >= c.start && at < c.start + s.clipLength(c)) rq.fromClip = c.id;
    if (rq.fromClip == kNoId) rq.songAt = at;
  }
  rq.makeCopy = argBool(a, "make_copy") && rq.fromClip != kNoId;
  ObjectId copied = kNoId;
  const ops::FitResult r = ops::fitPattern(d, rq, static_cast<ops::FitMode>(mi), &copied);
  Json out = jobj({{"moved", jnum(r.moved)}, {"total", jnum(r.total)}, {"mode", jstr(mode)},
                   {"pattern", jnum(patternNumber(d.song(), copied != kNoId ? copied : p->id))}});
  return ok(std::move(out), "moved " + std::to_string(r.moved) + " of " + std::to_string(r.total) + " notes");
}

// ============================================================== interface tree ====
ToolResult tUiTree(Environment& env, const Json& a) {
  if (!env.app.uiTree) return fail("the interface tree is the Gridline app's: connect to the app (the headless server draws no interface)");
  std::string err;
  Json tree = env.app.uiTree(a, err);
  if (tree.is(Json::Type::Null)) return fail(err.empty() ? "no interface tree yet" : err);
  const Json* cov = tree.find("coverage");
  const Json* nodes = tree.find("nodes");
  const size_t n = nodes ? nodes->array.size() : 0;
  std::string summary = std::to_string(n) + " nodes";
  if (cov) summary += ", " + std::to_string(static_cast<int>(cov->num("unnamed"))) + " unnamed controls";
  return ok(std::move(tree), summary);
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
  add("fit_to_chords", "fit to chords",
      "Moves a pattern's notes onto the song's chords (the chord lane) where the pattern plays; only pitches change (at most 6 "
      "semitones, ties go down). Modes: keep_passing (default: notes on a beat go to the nearest chord tone, off-beat notes only need "
      "to be in the key), nearest (every note to the nearest chord tone), follow_root (notes move with the chord's root from the "
      "first chord). Where there is no chord, notes go to the key's scale; with neither, they stay. channel + notes (1-based) fit "
      "only those notes; at (song beats) picks the placement whose chords are read; make_copy gives that clip its own fitted copy of "
      "the pattern. One undo step. Returns moved and total. Example: {\"pattern\": 1, \"mode\": \"nearest\"}",
      objSchema({{"pattern", intP(kPatternD, 1, 999)},
                 {"mode", enumP("How notes are fitted (default keep_passing)", {"keep_passing", "nearest", "follow_root"})},
                 {"channel", intP(kChannelD, 1, 999)},
                 {"notes", arrP("Only these notes of the channel (1-based, in the pattern's order)", intP("Note number", 1, 100000), 100000)},
                 {"at", numP("Read the chords where the pattern plays at this song beat (default: its first placement)", 0, 1e7)},
                 {"make_copy", boolP("With at on a clip of the pattern: that clip gets its own copy, fitted (the other clips keep the pattern)")}},
                {"pattern"}),
      false, tFitToChords);
  add("chord_lane", "chord lane and song key",
      "The song's chord lane and key track, which the piano roll's chord tones, Autox's key and the chord tool follow. Actions: "
      "list (default); next (the chord after position, or after a pattern's placement: pattern, at, offset; with in = beats until it); "
      "context (the chord, its tones from the root and the key at position, or in a pattern's placement: pattern, at, offset); set_key (key \"A minor\", position in beats); remove_key (key number); add (symbol \"Am7\", start, length in "
      "beats, default a bar); type (text \"C Am F G\" or \"Dm7 | G7 | Cmaj7\", start, each); edit (chord number or id: symbol, start, "
      "length, transpose); remove (chords [numbers]); clear (keys: also the key track); generate (key, count, each, adventure 0..1, "
      "seed, start); from_pattern (reads the chords of a pattern's notes: pattern, channel, start where the pattern sits); "
      "to_pattern (writes the lane's chords from..to as notes: pattern, channel, octave, bass, replace). One undo step. "
      "Example: {\"action\": \"type\", \"text\": \"Am F C G\", \"start\": 0}",
      objSchema({{"action", enumP("What to do (default list)", {"list", "next", "context", "set_key", "remove_key", "add", "type", "edit", "remove", "clear", "generate", "from_pattern", "to_pattern"})},
                 {"key", prop("string", "set_key / generate: the key (\"A minor\", \"Eb major\", \"D dorian\"); remove_key: its number as text or use keyNumber")},
                 {"position", numP("set_key: from this beat on (default 0); next / context: the song beat read (default 0)", 0, 1e7)},
                 {"at", numP("next / context with pattern: the placement under this song beat (default its first)", 0, 1e7)},
                 {"offset", numP("next / context with pattern: beats into the placement (default 0)", 0, 1e6)},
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
      "Gridline's window layouts (Studio, Tracker): which one is on screen, and switching "
      "to another one (the user's own setting, as View > Window layout; never part of the project). Menus and command ids differ per "
      "layout: list_commands again after a switch. Example: {\"switch\": \"tracker\"}",
      objSchema({{"switch", strP("Switch to this layout: studio or tracker (id or name)", 32)}}), true, tLayout)
      .grouped = false;
  add("browse", "search the library",
      "Searches the browser's library (Gridline's content folders and the folders the user added) like the browser's search box: "
      "words, type:audio, bpm:120-130, key:Am, len:<2, tag:..., sound:kick, tone:dark..mid, shot:loop, root:c2..c3, loud:-14..-8, "
      "fits:song. The filters below add the same keys. Returns file paths with length, tempo, key (and whether the name or the audio "
      "said it), tags and what the library heard: sound type, one-shot / loop / long, root note, tone (0 dark .. 1 bright), "
      "loudness (LUFS) and peak; with fits_song also the fit to the song at the playhead (0..1), the move in semitones and why, "
      "best first. Example: {\"query\": \"kick type:audio\"}",
      objSchema({{"query", strP("Search text", 256)},
                 {"type", strP("Sound type: kick, snare, clap, hat, cymbal, tom, perc, 808, bass, pad, lead, vocal, drums, chords, riser, "
                               "fx, tonal (commas for any of them)", 64)},
                 {"shot", strP("oneshot, loop or long (| or , for any of them)", 32)},
                 {"key", strP("Key, e.g. Am, F#, Ebmin", 16)},
                 {"bpm", strP("Tempo: 120, 120-130, >140", 32)},
                 {"length", strP("Seconds: <2, 4-8, >30", 32)},
                 {"tone", strP("dark, warm (mid), bright, a range dark..mid, or numbers 0.2..0.5", 32)},
                 {"loud", strP("Loudness in LUFS: -14..-8, >-10, <-20", 32)},
                 {"root", strP("A pitched one-shot's root: c2..c3, a3, or a note name for any octave", 16)},
                 {"fits_song", boolP("Only files that fit the song at the playhead (score 0.7 and up), best first")},
                 {"fits_min", numP("Like fits_song with your own lowest score", 0, 1)},
                 {"like", strP("A library file: rank by likeness to it, nearest first (similar_samples has more choices)", 1024)},
                 {"limit", intP("Most files (default 50)", 1, 500)}}),
      true, tBrowse);
  add("similar_samples", "find similar samples",
      "More like this: the library's files that sound most like one of its files (type, tone, envelope, loudness, width ...), "
      "nearest first. Files of another type, or one-shots against loops, rank after the rest unless any_type is set. The file "
      "must be inside the browser's library folders, the project folder or the export folder; only what the library has "
      "already analysed is used (nothing is read or decoded). Example: {\"path\": \"/home/me/Samples/Kicks/kick_01.wav\", \"count\": 10}",
      objSchema({{"path", strP("The audio file (absolute, or relative to the first library folder)", 1024)},
                 {"count", intP("Most files (default 20)", 1, 100)},
                 {"same_pack", boolP("Only files of the same pack (the folder two levels up)")},
                 {"any_type", boolP("Rank every type together (default: the same type first)")}},
                {"path"}),
      true, tSimilarSamples);
  add("library_status", "library analysis state",
      "How far the browser's library is: files and audio files indexed, how many are analysed (type, tone, loudness, likeness) "
      "and how many wait, whether a pass is running, whether it pauses and why (the song plays, on battery, switched off), its "
      "folders, and whether it reached its file limit (max_files). Example: {}",
      objSchema({}), true, tLibraryStatus);
  add("list_versions", "list project versions",
      "The open project's versions: copies Gridline keeps automatically while the user works, before big changes, on every save "
      "and before a restore (Settings > Versions and recovery). Newest first, with id, local time, why it was kept, the last edit "
      "before it, size and whether it is kept for ever. Example: {}",
      objSchema({}), true, tListVersions);
  add("keep_version", "keep a project version",
      "Keeps a version of the open project as it is now, unsaved work included, until the user stops keeping it: worth doing before a "
      "large change. Changes nothing in the project and does not save its file. "
      "Example: {\"note\": \"before the new chorus\"}",
      objSchema({{"note", strP("What it is, shown in the version list", 120)}}), false, tKeepVersion)
      .grouped = false;
  add("restore_version", "restore a project version",
      "Replaces the open project with one of its versions (an id from list_versions) as one undo step; a version of the project "
      "as it is now is kept first, so nothing is lost. In a shared project only its admin may do this. "
      "Example: {\"id\": \"20261207T101500Z-000012-4321\"}",
      objSchema({{"id", strP("Version id (list_versions)", 64)}}, {"id"}), false, tRestoreVersion)
      .destructive = true;
  add("plugin_report", "plugin CPU and latency",
      "Every plugin the project runs: where (channel, mixer track and slot), its format, whether it runs inside Gridline, in its own "
      "process or through the 32-bit bridge, its CPU (average and peak, share of one core's real time), the delay it adds (samples, "
      "ms) and its crash history. Connected to the app: live readings while it plays. measure (or the headless server): renders the "
      "first seconds offline on one thread and measures them. Example: {}",
      objSchema({{"measure", boolP("Render and measure now instead of the app's live readings")},
                 {"seconds", numP("Seconds to measure (default 10, at most 120)", 0.5, 120)}}),
      true, tPluginReport);
  add("ui_tree", "interface tree (accessibility)",
      "The interface as a screen reader sees it: every window and pane of the frame just drawn, and in each its controls in reading "
      "order with role (button, toggle, slider, menu, grid ...), name, value, states (focused, pressed, checked, disabled ...), range "
      "and rectangle. Menus carry their rows; an editor grid's value is what its keyboard cursor is on. Ids are stable between runs "
      "(help paths, else window and item). What is typed into text fields is left out. \"announcements\" lists what was announced (transport, undo and redo, notifications). Read only. Example: {\"window\": \"Mixer\", \"interactive\": true}",
      objSchema({{"window", strP("Only this window or pane (its stable name: Mixer, Channel rack, ##topbar ...)", 128)},
                 {"interactive", boolP("Only controls (and their windows)")},
                 {"unnamed", boolP("Only controls that have no name yet")},
                 {"limit", intP("At most this many nodes (default all)", 1, 100000)},
                 {"since", numP("Announcements after this number (default: the last 10)", 0, 1e15)}}),
      true, tUiTree)
      .grouped = false;
}

}  // namespace gl::mcp::detail
