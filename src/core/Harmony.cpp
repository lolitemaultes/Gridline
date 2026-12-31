// Gridline — K-102: the song's harmony (see Harmony.h).
#include "Harmony.h"
#include <algorithm>
#include <cmath>
#include <set>
#include "ChordTools.h"
#include "I18n.h"
#include "Json.h"
#include "MidiFile.h"
#include "NoteTools.h"
#include "Song.h"
#include "ClampSafe.h"

namespace gl::harmony {

namespace {

Json num(double v) { return Json::makeNumber(v); }
Json str(const std::string& v) { return Json::makeString(v); }
Json boolean(bool v) {
  Json j;
  j.type = Json::Type::Bool;
  j.boolean = v;
  return j;
}
int scaleCount() { return static_cast<int>(tools::scales().size()); }
constexpr double kMaxTick = 4.0e15;

bool chordLess(const HarmonyChord& a, const HarmonyChord& b) { return a.start != b.start ? a.start < b.start : a.id < b.id; }
bool keyLess(const HarmonyKey& a, const HarmonyKey& b) { return a.pos != b.pos ? a.pos < b.pos : a.id < b.id; }

// Makes room for [start, end) in the chord track: chords inside go, chords across an edge are trimmed,
// a chord around the whole span keeps its first part and gets a copy (new id) for the part after.
void clearSpan(Harmony& h, Song& ids, Tick start, Tick end, ObjectId keep) {
  std::vector<HarmonyChord> tails;
  for (auto it = h.chords.begin(); it != h.chords.end();) {
    HarmonyChord& c = *it;
    if (c.id == keep || c.end() <= start || c.start >= end) {
      ++it;
      continue;
    }
    if (c.start >= start && c.end() <= end) {
      it = h.chords.erase(it);
      continue;
    }
    if (c.start < start && c.end() > end) {
      HarmonyChord tail = c;
      tail.id = ids.allocateId();
      tail.start = end;
      tail.length = c.end() - end;
      tails.push_back(tail);
      c.length = start - c.start;
    } else if (c.start < start) {
      c.length = start - c.start;
    } else {
      const Tick e = c.end();
      c.start = end;
      c.length = e - end;
    }
    ++it;
  }
  for (auto& t : tails) h.chords.push_back(std::move(t));
}

}  // namespace

// ---------------------------------------------------------------- reading

const HarmonyChord* chordAt(const Harmony& h, Tick t) {
  const HarmonyChord* best = nullptr;
  for (const auto& c : h.chords) {
    if (c.start > t) break;  // sorted by start
    if (c.end() > t && (!best || c.start >= best->start)) best = &c;
  }
  return best;
}

std::vector<Span> resolvedChords(const Harmony& h) {
  std::vector<Span> out;
  const size_t n = h.chords.size();
  for (size_t i = 0; i < n; ++i) {
    const HarmonyChord& c = h.chords[i];
    if (c.length <= 0) continue;
    // A later-starting chord cuts this one where it starts; this one may sound again after it ends.
    Tick from = c.start;
    // Parts of [c.start, c.end) covered by chords starting later (at or after c.start, later in order).
    std::vector<std::pair<Tick, Tick>> cover;
    for (size_t k = i + 1; k < n; ++k) {
      const HarmonyChord& d = h.chords[k];
      if (d.start >= c.end()) break;
      if (d.length > 0) cover.push_back({d.start, d.end()});
    }
    std::sort(cover.begin(), cover.end());
    for (const auto& [a, b] : cover) {
      if (a > from) out.push_back({from, std::min(a, c.end()), &c});
      from = std::max(from, b);
      if (from >= c.end()) break;
    }
    if (from < c.end()) out.push_back({from, c.end(), &c});
  }
  std::sort(out.begin(), out.end(), [](const Span& a, const Span& b) { return a.start < b.start; });
  return out;
}

const HarmonyKey* keyAt(const Harmony& h, Tick t) {
  const HarmonyKey* best = nullptr;
  for (const auto& k : h.keys) {
    if (k.pos > t) break;
    best = &k;
  }
  return best;
}

std::string keyName(const HarmonyKey& k, bool flat) {
  const auto& sc = tools::scales();
  std::string mode = k.scale >= 0 && k.scale < static_cast<int>(sc.size()) ? sc[static_cast<size_t>(k.scale)].name : "Major";
  if (k.scale == 1) mode = "major";
  if (k.scale == 2) mode = "minor";
  return noteName(k.root, flat) + " " + mode;
}

// ---------------------------------------------------------------- editing

ObjectId placeChord(Harmony& h, Song& ids, Tick start, Tick length, const ChordSpell& spell) {
  start = std::max<Tick>(0, start);
  if (length <= 0) return kNoId;
  clearSpan(h, ids, start, start + length, kNoId);
  HarmonyChord c;
  c.id = ids.allocateId();
  c.start = start;
  c.length = length;
  c.spell = normalized(spell);
  h.chords.push_back(c);
  normalize(h);
  return c.id;
}

bool removeChord(Harmony& h, ObjectId id) {
  const auto n = h.chords.size();
  h.chords.erase(std::remove_if(h.chords.begin(), h.chords.end(), [&](const HarmonyChord& c) { return c.id == id; }), h.chords.end());
  return h.chords.size() != n;
}

bool setChordSpell(Harmony& h, ObjectId id, const ChordSpell& spell) {
  for (auto& c : h.chords)
    if (c.id == id) {
      const ChordSpell s = normalized(spell);
      if (c.spell == s) return false;
      c.spell = s;
      return true;
    }
  return false;
}

bool moveChord(Harmony& h, ObjectId id, Tick start, Tick length) {
  start = std::max<Tick>(0, start);
  if (length <= 0) return false;
  auto it = std::find_if(h.chords.begin(), h.chords.end(), [&](const HarmonyChord& c) { return c.id == id; });
  if (it == h.chords.end()) return false;
  if (it->start == start && it->length == length) return false;
  it->start = start;
  it->length = length;
  // Trimming only (a chord the moved one lands inside keeps its first part; no new ids are needed).
  for (auto jt = h.chords.begin(); jt != h.chords.end();) {
    HarmonyChord& c = *jt;
    if (c.id == id || c.end() <= start || c.start >= start + length) {
      ++jt;
      continue;
    }
    if (c.start >= start && c.end() <= start + length) {
      jt = h.chords.erase(jt);
      continue;
    }
    if (c.start < start) {
      c.length = start - c.start;
    } else {
      const Tick e = c.end();
      c.start = start + length;
      c.length = e - c.start;
    }
    ++jt;
  }
  normalize(h);
  return true;
}

ObjectId setKey(Harmony& h, Song& ids, Tick pos, int root, int scale) {
  pos = std::max<Tick>(0, pos);
  root = ((root % 12) + 12) % 12;
  scale = gl::clampSafe(scale, 0, scaleCount() - 1);
  for (auto& k : h.keys)
    if (k.pos == pos) {
      k.root = root;
      k.scale = scale;
      return k.id;
    }
  HarmonyKey k;
  k.id = ids.allocateId();
  k.pos = pos;
  k.root = root;
  k.scale = scale;
  h.keys.push_back(k);
  normalize(h);
  return k.id;
}

bool removeKey(Harmony& h, ObjectId id) {
  const auto n = h.keys.size();
  h.keys.erase(std::remove_if(h.keys.begin(), h.keys.end(), [&](const HarmonyKey& k) { return k.id == id; }), h.keys.end());
  return h.keys.size() != n;
}

bool typeChords(Harmony& h, Song& ids, Tick start, Tick each, const std::string& text, std::string* bad) {
  if (each <= 0) return false;
  std::vector<ChordSpell> chords;
  std::string word;
  auto flush = [&]() -> bool {
    if (word.empty()) return true;
    if (word == "-" || word == "%") {
      if (chords.empty()) {
        if (bad) *bad = word;
        return false;
      }
      chords.push_back(chords.back());
    } else {
      ChordSpell s;
      if (!parse(word, s)) {
        if (bad) *bad = word;
        return false;
      }
      chords.push_back(s);
    }
    word.clear();
    return true;
  };
  for (size_t i = 0; i < text.size(); ++i) {
    const char ch = text[i];
    // Separators: spaces, commas, bars; a dash between spaces (" - "). A dash inside a word is minor ("C-7").
    const bool spaceDash = ch == '-' && word.empty() && (i + 1 >= text.size() || text[i + 1] == ' ');
    if (ch == ' ' || ch == '\t' || ch == ',' || ch == '|' || ch == '\n' || ch == ';') {
      if (!flush()) return false;
    } else if (spaceDash) {
      continue;
    } else {
      word += ch;
    }
  }
  if (!flush()) return false;
  if (chords.empty()) return false;
  Tick t = std::max<Tick>(0, start);
  for (const auto& s : chords) {
    placeChord(h, ids, t, each, s);
    t += each;
  }
  return true;
}

void normalize(Harmony& h) {
  std::set<ObjectId> seen;
  std::vector<HarmonyChord> chords;
  chords.reserve(h.chords.size());
  for (auto& c : h.chords) {
    if (c.id == kNoId || c.length <= 0 || c.start < 0 || !seen.insert(c.id).second) continue;
    c.spell = normalized(c.spell);
    chords.push_back(c);
  }
  std::vector<HarmonyKey> keys;
  keys.reserve(h.keys.size());
  for (auto& k : h.keys) {
    if (k.id == kNoId || k.pos < 0 || !seen.insert(k.id).second) continue;
    k.root = ((k.root % 12) + 12) % 12;
    k.scale = gl::clampSafe(k.scale, 0, scaleCount() - 1);
    keys.push_back(k);
  }
  std::stable_sort(chords.begin(), chords.end(), chordLess);
  std::stable_sort(keys.begin(), keys.end(), keyLess);
  h.chords = std::move(chords);
  h.keys = std::move(keys);
}

ObjectId maxId(const Harmony& h) {
  ObjectId m = kNoId;
  for (const auto& c : h.chords) m = std::max(m, c.id);
  for (const auto& k : h.keys) m = std::max(m, k.id);
  return m;
}

// ---------------------------------------------------------------- the project file

Json toJson(const Harmony& h) {
  if (h.empty()) return Json();
  Json j = Json::makeObject();
  j.object["v"] = num(kHarmonyVersion);
  if (!h.keys.empty()) {
    Json keys = Json::makeArray();
    for (const auto& k : h.keys) {
      Json jk = Json::makeObject();
      jk.object["id"] = num(k.id);
      jk.object["pos"] = num(static_cast<double>(k.pos));
      jk.object["root"] = num(k.root);
      jk.object["scale"] = num(k.scale);
      keys.array.push_back(std::move(jk));
    }
    j.object["keys"] = std::move(keys);
  }
  if (!h.chords.empty()) {
    Json chords = Json::makeArray();
    for (const auto& c : h.chords) {
      Json jc = Json::makeObject();
      jc.object["id"] = num(c.id);
      jc.object["start"] = num(static_cast<double>(c.start));
      jc.object["length"] = num(static_cast<double>(c.length));
      jc.object["symbol"] = str(c.symbol());  // for people and other tools reading the file; the parts below are what loads
      jc.object["root"] = num(c.spell.root);
      jc.object["quality"] = str(qualityText(c.spell));
      const auto ext = extensionTokens(c.spell);
      if (!ext.empty()) {
        Json je = Json::makeArray();
        for (const auto& e : ext) je.array.push_back(str(e));
        jc.object["ext"] = std::move(je);
      }
      if (c.spell.bass >= 0) jc.object["bass"] = num(c.spell.bass);
      if (c.spell.flat) jc.object["flat"] = boolean(true);
      chords.array.push_back(std::move(jc));
    }
    j.object["chords"] = std::move(chords);
  }
  return j;
}

void fromJson(const Json& j, Harmony& out) {
  out = Harmony();
  if (!j.is(Json::Type::Object)) return;
  auto idOf = [](const Json& o) { return jsonInt<ObjectId>(std::clamp(o.num("id", 0), 0.0, 4.0e9)); };
  auto tickOf = [](const Json& o, const char* k) { return static_cast<Tick>(std::llround(std::clamp(o.num(k, 0), 0.0, kMaxTick))); };
  if (const Json* keys = j.find("keys"); keys && keys->is(Json::Type::Array))
    for (const auto& jk : keys->array) {
      if (!jk.is(Json::Type::Object) || out.keys.size() >= kMaxHarmonyItems) continue;
      HarmonyKey k;
      k.id = idOf(jk);
      k.pos = tickOf(jk, "pos");
      k.root = jsonInt<int>(std::clamp(jk.num("root", 0), 0.0, 11.0));
      k.scale = jsonInt<int>(gl::clampSafe(jk.num("scale", 1), 0.0, static_cast<double>(scaleCount() - 1)));
      out.keys.push_back(k);
    }
  if (const Json* chords = j.find("chords"); chords && chords->is(Json::Type::Array))
    for (const auto& jc : chords->array) {
      if (!jc.is(Json::Type::Object) || out.chords.size() >= kMaxHarmonyItems) continue;
      HarmonyChord c;
      c.id = idOf(jc);
      c.start = tickOf(jc, "start");
      c.length = tickOf(jc, "length");
      std::vector<std::string> ext;
      if (const Json* je = jc.find("ext"); je && je->is(Json::Type::Array))
        for (const auto& e : je->array)
          if (e.is(Json::Type::String)) ext.push_back(e.str);
      const int root = jsonInt<int>(std::clamp(jc.num("root", -1), -1.0, 11.0));
      const int bass = jsonInt<int>(std::clamp(jc.num("bass", -1), -1.0, 11.0));
      const Json* jf = jc.find("flat");
      const bool flat = jf && jf->is(Json::Type::Bool) && jf->boolean;
      // The parts are what loads (collaborators edit them field by field); the symbol only when the
      // parts are missing or unknown (a file written by hand, a newer version's quality).
      if (!fromParts(root, jc.text("quality"), ext, bass, flat, c.spell) && !parse(jc.text("symbol"), c.spell)) continue;
      out.chords.push_back(c);
    }
  normalize(out);
}

// ---------------------------------------------------------------- MIDI

MidiFileData chordTrackMidi(const Song& song, const MidiOptions& o) {
  MidiExportOptions mo;
  mo.channels = {kNoId};  // no channel: the conductor part (tempo map, meters) only
  mo.markers = false;
  mo.automation = false;
  const auto spans = resolvedChords(song.harmony);
  Tick end = song.lengthTicks();
  for (const auto& sp : spans) end = std::max(end, sp.end);
  for (const auto& k : song.harmony.keys) end = std::max(end, k.pos + 1);
  // K-489: from the song's start (after the live area, a clip grid's storage), as the song's MIDI export
  const Tick org = std::max<Tick>(0, song.live.areaEnd);
  MidiFileData d = songRangeToMidi(song, org, std::max<Tick>(end, org + 1), mo);
  d.tracks.clear();
  d.markers.clear();
  if (o.keys)
    for (const auto& k : song.harmony.keys)
      if (k.pos >= org) d.markers.push_back({k.pos - org, "Key: " + keyName(k)});
  MidiTrack tr;
  tr.name = "Chords";
  tr.channel = 0;
  const int base = 12 * (std::clamp(o.octave, 0, 9) + 1);  // C4 = 60
  const int vel = std::clamp(o.velocity, 1, 127);
  for (const auto& sp : spans) {
    const HarmonyChord& c = *sp.chord;
    if (sp.start < org) continue;
    if (o.symbols) d.markers.push_back({sp.start - org, c.symbol()});
    const int root = base + c.spell.root;
    std::set<int> pitches;
    for (int st : tones(c.spell)) {
      const int p = root + st;
      if (p >= 0 && p <= 127) pitches.insert(p);
    }
    if (o.bass) {
      const int b = (c.spell.bass >= 0 ? c.spell.bass : c.spell.root) + base - 12;
      if (b >= 0 && b <= 127) pitches.insert(b);
    }
    for (int p : pitches) tr.notes.push_back({sp.start - org, sp.end - sp.start, p, vel, 0});
  }
  std::stable_sort(d.markers.begin(), d.markers.end(), [](const MidiMarker& a, const MidiMarker& b) { return a.tick < b.tick; });
  if (!tr.notes.empty()) d.tracks.push_back(std::move(tr));
  return d;
}

// ---------------------------------------------------------------- the chord tool

bool keyUsesFlats(int key, int scale) {
  key = ((key % 12) + 12) % 12;
  const auto& sc = tools::scales();
  bool majorThird = true;
  if (scale > 0 && scale < static_cast<int>(sc.size())) {
    const auto& st = sc[static_cast<size_t>(scale)].steps;
    majorThird = std::find(st.begin(), st.end(), 4) != st.end() || std::find(st.begin(), st.end(), 3) == st.end();
  }
  const int major = majorThird ? key : (key + 3) % 12;  // a minor key: its relative major
  return major == 5 || major == 10 || major == 3 || major == 8 || major == 1;  // F Bb Eb Ab Db (Gb / F#: sharps)
}

ChordSpell spellOf(const chord::Chord& c, int key, int scale) {
  const auto& qs = chord::qualities();
  ChordSpell s;
  const std::string sym = c.quality >= 0 && c.quality < static_cast<int>(qs.size()) ? qs[static_cast<size_t>(c.quality)].symbol : "";
  if (!parse("C" + sym, s)) s.triad = Triad::Power;  // the octave stamp: the root alone
  s.root = ((c.root % 12) + 12) % 12;
  s.bass = c.fixedBass >= 0 ? c.fixedBass % 12 : -1;
  s.flat = keyUsesFlats(key, scale);
  return normalized(s);
}

chord::Chord chordOf(const ChordSpell& in) {
  const ChordSpell s = normalized(in);
  chord::Chord c;
  c.root = s.root;
  c.fixedBass = s.bass;
  std::vector<int> pcs;
  for (int t : tones(s)) pcs.push_back(t % 12);
  std::sort(pcs.begin(), pcs.end());
  pcs.erase(std::unique(pcs.begin(), pcs.end()), pcs.end());
  int q = chord::qualityOfClasses(pcs);
  if (q < 0) {  // the quality with the most shared and fewest extra notes
    const auto& qs = chord::qualities();
    int best = -1000;
    for (size_t i = 0; i < qs.size(); ++i) {
      std::set<int> theirs;
      for (int st : qs[i].steps) theirs.insert(st % 12);
      int score = 0;
      for (int p : pcs) score += theirs.count(p) ? 2 : -1;
      for (int p : theirs)
        if (!std::binary_search(pcs.begin(), pcs.end(), p)) score -= 2;
      if (score > best) {
        best = score;
        q = static_cast<int>(i);
      }
    }
  }
  c.quality = std::max(0, q);
  return c;
}

std::vector<ObjectId> placeProgression(Harmony& h, Song& ids, const chord::ChordProgression& p, Tick start, Tick notBefore) {
  std::vector<ObjectId> out;
  for (size_t i = 0; i < p.chords.size(); ++i) {
    const Tick len = chord::chordLength(p, i);
    const Tick at = start + chord::chordStart(p, i), from = std::max(at, notBefore);
    if (len <= 0 || at + len <= from) continue;
    out.push_back(placeChord(h, ids, from, at + len - from, spellOf(p.chords[i], p.key, p.scale)));
  }
  return out;
}

chord::ChordProgression progressionOf(const Harmony& h, Tick from, Tick to, int key, int scale) {
  chord::ChordProgression p;
  p.key = ((key % 12) + 12) % 12;
  p.scale = scale;
  const auto spans = resolvedChords(h);
  std::vector<std::pair<Tick, const HarmonyChord*>> starts;
  for (const auto& sp : spans) {
    if (sp.end <= from || sp.start >= to) continue;
    const Tick a = std::max(sp.start, from);
    if (!starts.empty() && starts.back().second == sp.chord) continue;  // the same chord again after a cut: one chord
    starts.push_back({a, sp.chord});
  }
  for (size_t i = 0; i < starts.size(); ++i) {
    const Tick a = starts[i].first;
    const Tick b = i + 1 < starts.size() ? starts[i + 1].first : std::min(to, starts[i].second->end());
    chord::Chord c = chordOf(starts[i].second->spell);
    c.length = std::max<Tick>(1, b - a);
    p.chords.push_back(c);
  }
  if (!p.chords.empty()) p.chordLength = p.chords.front().length;
  return p;
}

// ---------------------------------------------------------------- K-477 H2 ----

std::string toneRole(const harmony::ChordSpell& c, int pitch) {
  const int iv = (((pitch - c.root) % 12) + 12) % 12;
  for (int t : harmony::tones(c)) {
    if (t % 12 != iv) continue;
    switch (t) {
      case 0: return i18n::N_("root");
      case 2: return i18n::N_("2nd");
      case 3:
      case 4: return i18n::N_("3rd");
      case 5: return i18n::N_("4th");
      case 6: return i18n::N_("flat 5th");
      case 7: return i18n::N_("5th");
      case 8: return i18n::N_("sharp 5th");
      case 9: return i18n::N_("6th");
      case 10:
      case 11: return i18n::N_("7th");
      case 13: return i18n::N_("flat 9th");
      case 14: return i18n::N_("9th");
      case 15: return i18n::N_("sharp 9th");
      case 17: return i18n::N_("11th");
      case 18: return i18n::N_("sharp 11th");
      case 20: return i18n::N_("flat 13th");
      case 21: return i18n::N_("13th");
      default: return "";
    }
  }
  if (c.bass >= 0 && ((pitch % 12) + 12) % 12 == c.bass % 12) return i18n::N_("bass");
  return "";
}

std::vector<int> voiceFrom(const harmony::ChordSpell& c, int pitch) {
  std::vector<int> out;
  const int bassPc = ((c.bass >= 0 ? c.bass : c.root) % 12 + 12) % 12;
  int low = pitch;
  while (low >= 0 && ((low % 12) + 12) % 12 != bassPc) --low;
  if (low < 0) low = bassPc;
  const auto pcs = harmony::pitchClasses(c);
  for (int p = low; p <= 127 && p < low + 12; ++p)
    if (p == low || pcs[static_cast<size_t>(p % 12)]) out.push_back(p);
  return out;
}

}  // namespace gl::harmony
