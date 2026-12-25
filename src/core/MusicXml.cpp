// Gridline — K-560: MusicXML. See MusicXml.h.
#include "MusicXml.h"
#include <system_error>
#include <fstream>
#include <filesystem>
#include <cerrno>
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include "MidiFile.h"
#include "MidiImport.h"
#include "NotationSpell.h"
#include "NoteSpelling.h"
#include "Platform.h"
#include "ScorePart.h"
#include "Zip.h"
#include "SmoothScore.h"
#include "XmlDom.h"

namespace gl::musicxml {

namespace {

using xml::Node;

Node& put(Node& to, const char* name, const std::string& text) {
  Node& n = to.add(name);
  n.text = text;
  return n;
}
Node& put(Node& to, const char* name, long long v) { return put(to, name, std::to_string(v)); }

constexpr int kMajor = 1, kMinor = 2;  // tools::scales()

constexpr const char* kLetters[7] = {"C", "D", "E", "F", "G", "A", "B"};
constexpr const char* kTypes[6] = {"whole", "half", "quarter", "eighth", "16th", "32nd"};

const char* signName(int accidental) {
  switch (accidental) {
    case -2: return "flat-flat";
    case -1: return "flat";
    case 1: return "sharp";
    case 2: return "double-sharp";
    default: return "natural";
  }
}

// A chord's root or bass: the letter with its sign, as its symbol has it.
void nameOf(Node& to, const char* step, const char* alter, int pitchClass, bool flat) {
  const std::string name = harmony::noteName(pitchClass, flat);
  put(to, step, name.substr(0, 1));
  if (name.size() > 1) put(to, alter, name[1] == 'b' ? -1 : 1);
}

struct Degree {
  int value, alter;
  const char* type;
};

// The kind of a chord in the format's own words, and what is changed, added or left out of it.
const char* kindOf(const harmony::ChordSpell& c, std::vector<Degree>& degrees) {
  using namespace harmony;
  const char* kind = "major";
  const int top = c.top;
  switch (c.triad) {
    case Triad::Minor:
      kind = c.seventh == Seventh::Minor7   ? (top == 13 ? "minor-13th" : top == 11 ? "minor-11th" : top == 9 ? "minor-ninth" : "minor-seventh")
             : c.seventh == Seventh::Major7 ? "major-minor"
             : c.seventh == Seventh::Sixth  ? "minor-sixth"
                                            : "minor";
      if (c.seventh == Seventh::Major7)
        for (int d = 9; d <= top; d += 2) degrees.push_back({d, 0, "add"});
      break;
    case Triad::Diminished:
      kind = c.seventh == Seventh::Minor7 ? "half-diminished" : c.seventh == Seventh::Diminished ? "diminished-seventh" : "diminished";
      if (c.seventh == Seventh::Major7) degrees.push_back({7, 1, "add"});
      if (c.seventh == Seventh::Minor7 || c.seventh == Seventh::Diminished || c.seventh == Seventh::Major7)
        for (int d = 9; d <= top; d += 2) degrees.push_back({d, 0, "add"});
      break;
    case Triad::Augmented:
      kind = c.seventh == Seventh::Minor7 ? "augmented-seventh" : "augmented";
      if (c.seventh == Seventh::Major7) degrees.push_back({7, 1, "add"});
      if (c.seventh == Seventh::Sixth) degrees.push_back({6, 0, "add"});
      for (int d = 9; d <= top; d += 2) degrees.push_back({d, 0, "add"});
      break;
    case Triad::Sus2:
    case Triad::Sus4:
      kind = c.triad == Triad::Sus2 ? "suspended-second" : "suspended-fourth";
      if (c.seventh == Seventh::Minor7) degrees.push_back({7, 0, "add"});
      if (c.seventh == Seventh::Major7) degrees.push_back({7, 1, "add"});
      if (c.seventh == Seventh::Sixth) degrees.push_back({6, 0, "add"});
      for (int d = 9; d <= top; d += 2) degrees.push_back({d, 0, "add"});
      break;
    case Triad::Power: kind = "power"; break;
    default:
      kind = c.seventh == Seventh::Minor7   ? (top == 13 ? "dominant-13th" : top == 11 ? "dominant-11th" : top == 9 ? "dominant-ninth" : "dominant")
             : c.seventh == Seventh::Major7 ? (top == 13 ? "major-13th" : top == 11 ? "major-11th" : top == 9 ? "major-ninth" : "major-seventh")
             : c.seventh == Seventh::Sixth  ? "major-sixth"
                                            : "major";
      break;
  }
  if (c.seventh == Seventh::Sixth && top == 9 && (c.triad == Triad::Major || c.triad == Triad::Minor)) degrees.push_back({9, 0, "add"});
  if (c.alter & kFlat5) degrees.push_back({5, -1, "alter"});
  if (c.alter & kSharp5) degrees.push_back({5, 1, "alter"});
  if (c.alter & kFlat9) degrees.push_back({9, -1, "add"});
  if (c.alter & kSharp9) degrees.push_back({9, 1, "add"});
  if (c.alter & kSharp11) degrees.push_back({11, 1, "add"});
  if (c.alter & kFlat13) degrees.push_back({13, -1, "add"});
  if (c.add & kAdd2) degrees.push_back({2, 0, "add"});
  if (c.add & kAdd4) degrees.push_back({4, 0, "add"});
  if (c.add & kAdd9) degrees.push_back({9, 0, "add"});
  if (c.add & kAdd11) degrees.push_back({11, 0, "add"});
  if (c.add & kAdd13) degrees.push_back({13, 0, "add"});
  if (c.omit & kNo3) degrees.push_back({3, 0, "subtract"});
  if (c.omit & kNo5) degrees.push_back({5, 0, "subtract"});
  return kind;
}

void harmonyOf(Node& measure, const harmony::ChordSpell& c, Tick offset) {
  Node& h = measure.add("harmony");
  nameOf(h.add("root"), "root-step", "root-alter", c.root, c.flat);
  std::vector<Degree> degrees;
  const char* const kind = kindOf(c, degrees);
  harmony::ChordSpell above = c;
  above.bass = -1;
  const std::string symbol = harmony::format(above), root = harmony::noteName(c.root, c.flat);
  put(h, "kind", kind).set("text", symbol.compare(0, root.size(), root) == 0 ? symbol.substr(root.size()) : std::string());
  if (c.bass >= 0 && c.bass != c.root) nameOf(h.add("bass"), "bass-step", "bass-alter", c.bass, c.flat);
  for (const Degree& d : degrees) {
    Node& n = h.add("degree");
    n.set("print-object", std::string("no"));  // (the symbol is whole in the kind's text)
    put(n, "degree-value", d.value), put(n, "degree-alter", d.alter), put(n, "degree-type", std::string(d.type));
  }
  if (offset > 0) put(h, "offset", offset);
}

void clefOf(Node& attributes, notation::Clef clef, size_t number, size_t staves) {
  Node& n = attributes.add("clef");
  if (staves > 1) n.set("number", static_cast<double>(number));
  using notation::Clef;
  put(n, "sign", std::string(clef == Clef::Drums ? "percussion" : clef == Clef::Bass ? "F" : clef == Clef::Treble ? "G" : "C"));
  if (clef != Clef::Drums) put(n, "line", clef == Clef::Treble ? 2 : clef == Clef::Alto ? 3 : 4);
}

const char* headName(notation::DrumHead h) {
  switch (h) {
    case notation::DrumHead::Cross: return "x";
    case notation::DrumHead::RingedCross: return "circle-x";
    case notation::DrumHead::Triangle: return "triangle";
    case notation::DrumHead::Diamond: return "diamond";
    default: return nullptr;
  }
}

// The word under a note, as the file has it: a syllable knows whether one came before, a held one where it ends.
struct Lyric {
  std::string text;
  bool goesOn = false, wentOn = false, held = false, ends = false;  // (ends: the last note a word is held over)
};

struct PartWriter {
  const sheet::Sheet& sheet;
  const sheet::Part& part;
  const std::string id;
  const About& about;
  std::map<std::pair<size_t, Tick>, Lyric> lyrics;  // by the note and its start as written

  bool drums() const { return part.clef == static_cast<int>(smoothscore::ClefMode::Drums); }

  void findLyrics() {
    bool open = false, word = false;
    for (size_t i = 0; i < part.places.size(); ++i) {
      const notation::WordPlace& p = part.places[i];
      const bool more = i + 1 < part.places.size() && part.places[i + 1].holds();
      if (p.notes.empty() || p.word.text.empty()) {
        word = false;
        continue;
      }
      Lyric l;
      if (p.holds()) {
        if (!word || more) continue;
        l.ends = true;
      } else {
        l.text = p.word.text, l.goesOn = p.word.goesOn, l.wentOn = open, l.held = more;
        open = l.goesOn, word = true;
      }
      lyrics[{p.notes.front(), p.at}] = l;
    }
  }

  void note(Node& measure, const notation::PageStaff& st, const notation::PageBar& bar, size_t staff, const notation::PageEvent& e, size_t at, const std::vector<const notation::PageEvent*>& line, size_t head) {
    Node& n = measure.add("note");
    const bool rest = e.heads.empty();
    const notation::PageHead* const h = rest ? nullptr : &e.heads[head];
    if (h) {
      const size_t in = h->note - part.offset;
      if (in < part.notes.size()) n.set("dynamics", std::round(part.notes[in].velocity * 10000.0 / 90.0) / 100.0);
    }
    if (h && head > 0) n.add("chord");
    if (rest) {
      Node& r = n.add("rest");
      if (e.barRest) r.set("measure", std::string("yes"));
    } else {
      const int step = h->written.step + 7 * bar.octave;
      Node& p = n.add(drums() ? "unpitched" : "pitch");
      put(p, drums() ? "display-step" : "step", std::string(kLetters[((step % 7) + 7) % 7]));
      if (!drums() && h->written.accidental != 0) put(p, "alter", h->written.accidental);
      put(p, drums() ? "display-octave" : "octave", (step - ((step % 7) + 7) % 7) / 7);
    }
    put(n, "duration", e.length);
    if (h && h->tieFrom) n.add("tie").set("type", std::string("stop"));
    if (h && h->tieTo) n.add("tie").set("type", std::string("start"));
    if (h && drums()) n.add("instrument").set("id", id + "-I" + std::to_string(h->pitch));
    put(n, "voice", static_cast<long long>(staff * 2) + e.voice + 1);
    if (!e.barRest) {
      put(n, "type", std::string(kTypes[static_cast<size_t>(e.value)]));
      for (int i = 0; i < e.dots; ++i) n.add("dot");
    }
    if (h && h->accidental != notation::kNoAccidental) put(n, "accidental", std::string(signName(h->accidental)));
    const notation::Tuplet* const tuplet = e.tuplet >= 0 && static_cast<size_t>(e.tuplet) < st.tuplets[e.voice].size() ? &st.tuplets[e.voice][static_cast<size_t>(e.tuplet)] : nullptr;
    if (tuplet) {
      Node& t = n.add("time-modification");
      put(t, "actual-notes", tuplet->number), put(t, "normal-notes", tuplet->number * 2 / 3);
    }
    if (h && e.value != notation::Value::Whole) put(n, "stem", std::string(e.stemUp ? "up" : "down"));
    if (h && drums())
      if (const char* const name = headName(h->shape)) put(n, "notehead", std::string(name));
    if (part.count > 1) put(n, "staff", static_cast<long long>(staff) + 1);
    if (h && head == 0 && e.beam >= 0) {
      auto flagsAt = [&](size_t i) { return i < line.size() && line[i]->beam == e.beam && !line[i]->heads.empty() ? notation::flags(line[i]->value) : 0; };
      size_t before = at, after = at + 1;
      while (before > 0 && line[before - 1]->beam == e.beam && line[before - 1]->heads.empty()) --before;
      while (after < line.size() && line[after]->beam == e.beam && line[after]->heads.empty()) ++after;
      const int own = notation::flags(e.value), left = before > 0 ? flagsAt(before - 1) : 0, right = flagsAt(after);
      for (int level = 1; level <= own; ++level) {
        const bool l = left >= level, r = right >= level;
        put(n, "beam", std::string(l && r ? "continue" : l ? "end" : r ? "begin" : left > 0 ? "backward hook" : "forward hook")).set("number", static_cast<double>(level));
      }
    }
    const bool first = tuplet && e.start == tuplet->start, last = tuplet && e.start + e.length >= tuplet->start + tuplet->length;
    if ((h && (h->tieFrom || h->tieTo)) || (head == 0 && (first || last))) {
      Node& t = n.add("notations");
      if (h && h->tieFrom) t.add("tied").set("type", std::string("stop"));
      if (h && h->tieTo) t.add("tied").set("type", std::string("start"));
      if (head == 0 && first) t.add("tuplet").set("type", std::string("start"));
      if (head == 0 && last) t.add("tuplet").set("type", std::string("stop"));
    }
    if (h && !h->tieFrom)
      if (const auto it = lyrics.find({h->note - part.offset, e.start}); it != lyrics.end()) {
        const Lyric& l = it->second;
        Node& y = n.add("lyric");
        y.set("number", 1.0);
        if (l.ends) {
          y.add("extend").set("type", std::string("stop"));
        } else {
          put(y, "syllabic", std::string(l.goesOn ? (l.wentOn ? "middle" : "begin") : l.wentOn ? "end" : "single"));
          put(y, "text", l.text);
          if (l.held) y.add("extend").set("type", std::string("start"));
        }
      }
  }

  void attributes(Node& measure, size_t section, bool first) {
    const sheet::Section& x = sheet.sections[section];
    const bool newKey = !first && (x.keyRoot != sheet.sections[section - 1].keyRoot || x.keyScale != sheet.sections[section - 1].keyScale);  // (E minor after G major too)
    if (!first && !newKey && !x.newMeter) return;
    Node& a = measure.add("attributes");
    if (first) put(a, "divisions", sheet.ppq);
    if (first || newKey) {
      Node& k = a.add("key");
      size_t i = 0;
      while (i < sheet.parts.size() && &sheet.parts[i] != &part) ++i;
      put(k, "fifths", i < x.fifths.size() ? x.fifths[i] : 0);
      if (!drums() && (x.keyScale == kMajor || x.keyScale == kMinor)) put(k, "mode", std::string(x.keyScale == kMajor ? "major" : "minor"));
    }
    if (first || x.newMeter) {
      Node& t = a.add("time");
      put(t, "beats", x.meter.num), put(t, "beat-type", x.meter.den);
    }
    if (!first) return;
    if (part.count > 1) put(a, "staves", static_cast<long long>(part.count));
    for (size_t i = 0; i < part.count; ++i) clefOf(a, sheet.page.staves[part.first + i].clef, i + 1, part.count);
    if (part.written != 0) {
      static constexpr int kSteps[12] = {0, 1, 1, 2, 2, 3, 3, 4, 5, 5, 6, 6};
      const int down = -part.written, octaves = down / 12, rest = down % 12;
      Node& t = a.add("transpose");
      put(t, "diatonic", rest < 0 ? -kSteps[-rest] : kSteps[rest]);
      put(t, "chromatic", rest);
      if (octaves != 0) put(t, "octave-change", octaves);
    }
  }

  Node measures() {
    if (about.words) findLyrics();
    Node p;
    p.name = "part";
    p.set("id", id);
    const size_t bars = sheet.page.staves[part.first].bars.size();
    size_t chord = 0;
    const bool leads = &part == &sheet.parts.front();  // the chords and the tempo stand over the first part
    for (size_t b = 0; b < bars; ++b) {
      const notation::PageBar& bar = sheet.page.staves[part.first].bars[b];
      Node& m = p.add("measure");
      m.set("number", static_cast<double>(b + 1));
      const size_t section = sheet.sectionAt(bar.start);
      if (sheet.sections[section].start == bar.start) attributes(m, section, b == 0);
      if (leads && about.tempo && b == 0) {
        Node& d = m.add("direction");
        d.set("placement", std::string("above"));
        Node& beat = d.add("direction-type").add("metronome");
        put(beat, "beat-unit", std::string("quarter")), put(beat, "per-minute", xml::numText(std::round(sheet.bpm * 1000.0) / 1000.0));
        d.add("sound").set("tempo", sheet.bpm);
      }
      while (leads && about.chords && chord < sheet.chords.size() && sheet.chords[chord].start < bar.start + bar.length) {
        harmonyOf(m, sheet.chords[chord].spell, std::max<Tick>(0, sheet.chords[chord].start - bar.start));
        ++chord;
      }
      Tick at = bar.start;
      for (size_t s = 0; s < part.count; ++s) {
        const notation::PageStaff& st = sheet.page.staves[part.first + s];
        const notation::PageBar& own = st.bars[b];
        for (int voice = 0; voice < 2; ++voice) {
          std::vector<const notation::PageEvent*> line;
          for (const notation::PageEvent& e : own.events)
            if (e.voice == voice) line.push_back(&e);
          if (line.empty()) continue;
          if (at > own.start) put(m.add("backup"), "duration", at - own.start);
          at = own.start;
          for (size_t i = 0; i < line.size(); ++i) {
            const notation::PageEvent& e = *line[i];
            if (e.start > at) {
              Node& f = m.add("forward");
              put(f, "duration", e.start - at), put(f, "voice", static_cast<long long>(s * 2) + voice + 1);
              if (part.count > 1) put(f, "staff", static_cast<long long>(s) + 1);
            }
            for (size_t h = 0; h < std::max<size_t>(1, e.heads.size()); ++h) note(m, st, own, s, e, i, line, h);
            at = e.start + e.length;
          }
        }
      }
      if (b + 1 == bars) {
        Node& line = m.add("barline");
        line.set("location", std::string("right"));
        put(line, "bar-style", std::string("light-heavy"));
      }
    }
    return p;
  }
};

}  // namespace

std::string write(const sheet::Sheet& sheet, const About& about) {
  Node root;
  root.name = "score-partwise";
  root.set("version", std::string("4.0"));
  if (!about.title.empty()) put(root.add("work"), "work-title", about.title);
  Node& who = root.add("identification");
  if (!about.composer.empty()) put(who, "creator", about.composer).set("type", std::string("composer"));
  put(who.add("encoding"), "software", std::string("Gridline"));
  Node& list = root.add("part-list");
  std::vector<Node> parts;
  for (size_t i = 0; i < sheet.parts.size(); ++i) {
    const sheet::Part& p = sheet.parts[i];
    PartWriter w{sheet, p, "P" + std::to_string(i + 1), about, {}};
    Node n;
    n.name = "score-part";
    n.set("id", w.id);
    put(n, "part-name", sheet.parts.size() == 1 && !about.part.empty() ? about.part : p.name);
    if (w.drums()) {
      std::set<int> keys;
      for (const Note& x : p.notes) keys.insert(x.pitch);
      for (const int key : keys) {
        Node& in = n.add("score-instrument");
        in.set("id", w.id + "-I" + std::to_string(key));
        const char* const name = notation::drumName(key);
        put(in, "instrument-name", std::string(name ? name : "Key " + std::to_string(key)));
      }
      for (const int key : keys) {
        Node& in = n.add("midi-instrument");
        in.set("id", w.id + "-I" + std::to_string(key));
        put(in, "midi-channel", 10), put(in, "midi-unpitched", key + 1);
      }
    }
    list.children.push_back(std::move(n));
    parts.push_back(w.measures());
  }
  for (Node& p : parts) root.children.push_back(std::move(p));
  std::string out = xml::write(root);
  const size_t line = out.find('\n') + 1;
  out.insert(line, "<!DOCTYPE score-partwise PUBLIC \"-//Recordare//DTD MusicXML 4.0 Partwise//EN\" \"http://www.musicxml.org/dtds/partwise.dtd\">\n");
  return out;
}

// ---- in ----

namespace {

int whole(const Node* n, int dflt) {
  if (!n || n->text.empty()) return dflt;
  char* end = nullptr;
  const double v = platform::parseDouble(n->text.c_str(), &end);
  return end == n->text.c_str() || !std::isfinite(v) ? dflt : static_cast<int>(std::lround(std::clamp(v, -1e6, 1e6)));
}
double number(const std::string& s, double dflt) {
  char* end = nullptr;
  const double v = platform::parseDouble(s.c_str(), &end);
  return end == s.c_str() || !std::isfinite(v) ? dflt : v;
}
int letterOf(const std::string& s) {
  for (int i = 0; i < 7; ++i)
    if (s == kLetters[i]) return i;
  return -1;
}
std::string textOf(const Node& n, const char* name) {
  const Node* const c = n.child(name);
  return c ? c->text : std::string();
}

bool readName(const Node& n, const char* step, const char* alter, int& pitchClass, bool& flat) {
  const int letter = letterOf(textOf(n, step));
  if (letter < 0) return false;
  const int sign = std::clamp(whole(n.child(alter), 0), -2, 2);
  pitchClass = ((spelling::kSemitones[letter] + sign) % 12 + 12) % 12;
  if (sign != 0) flat = sign < 0;
  return true;
}

// The chord by its kind's own word, with what is changed in it.
bool spellOf(const Node& h, harmony::ChordSpell& out) {
  using namespace harmony;
  const Node* const root = h.child("root");
  const Node* const kind = h.child("kind");
  if (!root || !kind) return false;
  ChordSpell c;
  if (!readName(*root, "root-step", "root-alter", c.root, c.flat)) return false;
  int bass = -1;
  bool bassFlat = c.flat;
  if (const Node* const b = h.child("bass"); b && readName(*b, "bass-step", "bass-alter", bass, bassFlat) && c.root % 12 != bass) {
    const bool natural = noteName(c.root, false).size() == 1;
    if (natural) c.flat = bassFlat;
  }
  const std::string shown = kind->get("text");
  ChordSpell byText;
  if (!shown.empty() && parse(noteName(c.root, c.flat) + shown, byText) && byText.bass < 0) {  // the symbol as it was written
    byText.bass = bass, byText.flat = c.flat;
    out = normalized(byText);
    return true;
  }
  struct Kind {
    const char* name;
    const char* symbol;
  };
  static constexpr Kind kKinds[] = {{"major", ""}, {"minor", "m"}, {"augmented", "aug"}, {"diminished", "dim"}, {"dominant", "7"}, {"major-seventh", "maj7"}, {"minor-seventh", "m7"},
                                    {"diminished-seventh", "dim7"}, {"augmented-seventh", "aug7"}, {"half-diminished", "m7b5"}, {"major-minor", "mMaj7"}, {"major-sixth", "6"}, {"minor-sixth", "m6"},
                                    {"dominant-ninth", "9"}, {"major-ninth", "maj9"}, {"minor-ninth", "m9"}, {"dominant-11th", "11"}, {"major-11th", "maj11"}, {"minor-11th", "m11"},
                                    {"dominant-13th", "13"}, {"major-13th", "maj13"}, {"minor-13th", "m13"}, {"suspended-second", "sus2"}, {"suspended-fourth", "sus4"}, {"power", "5"}};
  const auto* const k = std::find_if(std::begin(kKinds), std::end(kKinds), [&](const Kind& x) { return kind->text == x.name; });
  if (k == std::end(kKinds) || !parse(noteName(c.root, c.flat) + k->symbol, byText)) return false;
  byText.bass = bass, byText.flat = c.flat;
  for (const Node* const d : h.all("degree")) {
    const int value = whole(d->child("degree-value"), 0), alter = whole(d->child("degree-alter"), 0);
    const std::string type = textOf(*d, "degree-type");
    if (type == "subtract") {
      if (value == 3) byText.omit |= kNo3;
      if (value == 5) byText.omit |= kNo5;
    } else if (value == 5 && alter) {
      byText.alter = static_cast<uint16_t>(byText.alter | (alter < 0 ? kFlat5 : kSharp5));
    } else if (value == 7) {
      byText.seventh = alter > 0 ? Seventh::Major7 : Seventh::Minor7;
    } else if (value == 6) {
      byText.seventh = Seventh::Sixth;
    } else if (value == 9 && alter) {
      byText.alter = static_cast<uint16_t>(byText.alter | (alter < 0 ? kFlat9 : kSharp9));
    } else if (value == 11 && alter > 0) {
      byText.alter = static_cast<uint16_t>(byText.alter | kSharp11);
    } else if (value == 13 && alter < 0) {
      byText.alter = static_cast<uint16_t>(byText.alter | kFlat13);
    } else if (value == 2 || value == 4 || value == 9 || value == 11 || value == 13) {
      byText.add = static_cast<uint16_t>(byText.add | (value == 2 ? kAdd2 : value == 4 ? kAdd4 : value == 9 ? kAdd9 : value == 11 ? kAdd11 : kAdd13));
    }
  }
  out = normalized(byText);
  return true;
}

// The usual loudness of the letters.
int velocityOf(const std::string& mark) {
  static constexpr std::pair<const char*, int> kMarks[] = {{"pppp", 10}, {"ppp", 23}, {"pp", 36}, {"p", 49}, {"mp", 64}, {"mf", 80}, {"f", 96}, {"ff", 112}, {"fff", 120}, {"ffff", 127}, {"sf", 112}, {"sfz", 112}, {"fz", 112}, {"fp", 96}};
  for (const auto& [name, v] : kMarks)
    if (mark == name) return v;
  return 0;
}

// One part while it is read. Places are quarters from the start of its measure.
struct PartReader {
  struct Raw {
    size_t measure = 0;
    double at = 0, length = 0;
    int pitch = 60, letter = -1, sign = 0, velocity = 90, voice = 1;
    bool tieIn = false, tieOut = false;
    NoteWord word;
    bool extend = false, extendEnds = false, chord = false;
  };
  struct Change {
    size_t measure = 0;
    double at = 0;
    int a = 0, b = 0;
  };
  struct Symbol {
    size_t measure = 0;
    double at = 0;
    bool none = false;
    harmony::ChordSpell spell;
  };
  explicit PartReader(Piece& p) : piece(p) {}
  Piece& piece;
  PiecePart part;
  std::vector<Raw> notes;
  std::vector<Change> meters, keys;  // num and den; the written fifths and the mode's scale (0: none)
  std::vector<Symbol> symbols;
  std::map<std::string, int> drumOf;
  std::vector<double> reach;  // each measure's length, in quarters
  double divisions = 1, bpm = 0;
  int transpose = 0, velocity = 90, staves = 1;
  std::string sign[2];
  int line[2] = {0, 0};
  bool tooMany = false;

  void left(LeftOut what) { piece.leftOut[static_cast<size_t>(what)] = true; }

  void attributes(const Node& a, size_t m, double at) {
    if (const int d = whole(a.child("divisions"), 0); d > 0) divisions = d;
    if (const Node* const k = a.child("key"))
      if (const Node* const f = k->child("fifths")) {
        const std::string mode = textOf(*k, "mode");
        keys.push_back({m, at, std::clamp(whole(f, 0), -7, 7), mode == "minor" ? kMinor : mode == "major" ? kMajor : 0});
      }
    if (const Node* const t = a.child("time")) {
      int num = 0;
      const std::string beats = textOf(*t, "beats");
      for (size_t i = 0; i < beats.size();) {  // "3+2"
        size_t j = beats.find('+', i);
        if (j == std::string::npos) j = beats.size();
        num += static_cast<int>(std::clamp(number(beats.substr(i, j - i), 0), 0.0, 64.0));
        i = j + 1;
      }
      const int den = whole(t->child("beat-type"), 0);
      if (num >= 1 && num <= 32 && (den == 1 || den == 2 || den == 4 || den == 8 || den == 16 || den == 32)) meters.push_back({m, at, num, den});
    }
    staves = std::clamp(whole(a.child("staves"), staves), 1, 2);
    for (const Node* const c : a.all("clef")) {
      const int n = std::clamp(static_cast<int>(c->num("number", 1)), 1, 2) - 1;
      if (sign[n].empty()) sign[n] = textOf(*c, "sign"), line[n] = whole(c->child("line"), 0);
    }
    if (const Node* const t = a.child("transpose")) transpose = std::clamp(whole(t->child("chromatic"), 0) + 12 * std::clamp(whole(t->child("octave-change"), 0), -3, 3), -36, 36);
  }

  void lyric(const Node& n, Raw& r) {
    const auto all = n.all("lyric");
    if (all.empty()) return;
    const Node* const y = all.front();
    const std::string first = y->get("number", "1");
    if ((!first.empty() && first != "1" && first.find("verse1") == std::string::npos && first.find("part1") == std::string::npos) || all.size() > 1) left(LeftOut::Verses);
    std::string text;
    for (const Node& c : y->children)
      if (c.name == "text" || c.name == "elision") text += c.name == "elision" && c.text.empty() ? std::string(" ") : c.text;
    const std::string syllabic = textOf(*y, "syllabic");
    if (text.size() > 200) text.clear();
    if (!text.empty() && text != "-") r.word.text = text, r.word.goesOn = syllabic == "begin" || syllabic == "middle";
    if (const Node* const e = y->child("extend")) {
      const std::string type = e->get("type", text.empty() ? "stop" : "start");
      r.extend = type == "start", r.extendEnds = type == "stop";
    }
  }

  void measure(const Node& m, size_t index) {
    double at = 0, last = 0, far = 0;
    for (const Node& n : m.children) {
      if (n.name == "note") {
        const Node* const pitch = n.child("pitch");
        const Node* const un = n.child("unpitched");
        if (n.child("grace")) {
          left(LeftOut::GraceNotes);
          continue;
        }
        const double length = std::max(0.0, number(textOf(n, "duration"), 0) / divisions);
        const bool chord = n.child("chord") != nullptr;
        const double on = chord ? last : at;
        if (!chord) last = at, at += length;
        far = std::max(far, std::max(at, on + length));
        if (n.child("cue") || (!pitch && !un) || length <= 0) continue;
        if (notes.size() >= kMostNotes) {
          tooMany = true;
          return;
        }
        Raw r;
        r.measure = index, r.at = on, r.length = length, r.chord = chord, r.voice = whole(n.child("voice"), 1);
        r.velocity = n.attr("dynamics") ? static_cast<int>(std::lround(std::clamp(n.num("dynamics", 100), 0.0, 141.0) * 0.9)) : velocity;
        if (pitch) {
          r.letter = letterOf(textOf(*pitch, "step"));
          const double alter = number(textOf(*pitch, "alter"), 0);
          if (r.letter < 0) continue;
          if (std::fabs(alter - std::round(alter)) > 0.01) left(LeftOut::Quarters);
          r.sign = std::clamp(static_cast<int>(std::lround(alter)), -2, 2);
          r.pitch = 12 * (std::clamp(whole(pitch->child("octave"), 4), -1, 10) + 1) + spelling::kSemitones[r.letter] + r.sign + transpose;
        } else {
          part.drums = true;
          int key = -1;
          if (const Node* const i = n.child("instrument"))
            if (const auto it = drumOf.find(i->get("id")); it != drumOf.end()) key = it->second;
          if (key < 0) {
            const int letter = std::max(0, letterOf(textOf(*un, "display-step")));
            key = notation::DrumKit().keyOn(7 * std::clamp(whole(un->child("display-octave"), 4), 0, 9) + letter);
          }
          r.pitch = key;
        }
        if (r.pitch < 0 || r.pitch > 127) continue;
        for (const Node* const t : n.all("tie")) (t->get("type") == "stop" ? r.tieIn : r.tieOut) = true;
        lyric(n, r);
        if (const Node* const marks = n.child("notations"))
          for (const Node& k : marks->children)
            if (k.name != "tied" && k.name != "tuplet") left(LeftOut::Signs);
        notes.push_back(std::move(r));
      } else if (n.name == "backup") {
        at = std::max(0.0, at - number(textOf(n, "duration"), 0) / divisions);
      } else if (n.name == "forward") {
        at += std::max(0.0, number(textOf(n, "duration"), 0) / divisions), far = std::max(far, at);
      } else if (n.name == "attributes") {
        attributes(n, index, at);
      } else if (n.name == "harmony") {
        Symbol s;
        s.measure = index, s.at = std::max(0.0, at + number(textOf(n, "offset"), 0) / divisions);
        s.none = textOf(n, "kind") == "none";
        if (s.none || spellOf(n, s.spell)) symbols.push_back(s);
      } else if (n.name == "direction" || n.name == "sound") {
        const Node* const sound = n.name == "sound" ? &n : n.child("sound");
        double tempo = sound ? sound->num("tempo", 0) : 0;
        for (const Node* const t : n.all("direction-type"))
          for (const Node& k : t->children) {
            if (k.name == "metronome" && tempo <= 0) {
              const std::string unit = textOf(k, "beat-unit");
              const double quarters = unit == "whole" ? 4 : unit == "half" ? 2 : unit == "eighth" ? 0.5 : unit == "16th" ? 0.25 : 1;
              tempo = number(textOf(k, "per-minute"), 0) * quarters * (k.child("beat-unit-dot") ? 1.5 : 1.0);
            } else if (k.name == "dynamics" && !k.children.empty()) {
              if (const int v = velocityOf(k.children.front().name)) velocity = v;
            } else if (k.name != "metronome" && k.name != "words" && k.name != "dynamics" && k.name != "octave-shift" && k.name != "rehearsal") {
              left(LeftOut::Signs);
            }
          }
        if (tempo > 0) {
          if (bpm <= 0) bpm = tempo;
          else if (std::fabs(tempo - bpm) > 0.01) left(LeftOut::TempoChanges);
        }
      } else if (n.name == "barline") {
        if (n.child("repeat") || n.child("ending")) left(LeftOut::Repeats);
      }
    }
    if (reach.size() <= index) reach.resize(index + 1, 0.0);
    reach[index] = far;
  }
};

int clefMode(const PartReader& r) {
  using smoothscore::ClefMode;
  if (r.part.drums || r.sign[0] == "percussion") return static_cast<int>(ClefMode::Drums);
  if (r.staves > 1) return static_cast<int>(ClefMode::Grand);
  if (r.sign[0] == "G") return static_cast<int>(ClefMode::Treble);
  if (r.sign[0] == "F") return static_cast<int>(ClefMode::Bass);
  if (r.sign[0] == "C") return static_cast<int>(r.line[0] == 4 ? ClefMode::Tenor : ClefMode::Alto);
  return -1;
}

}  // namespace

size_t Piece::notes() const {
  size_t n = 0;
  for (const PiecePart& p : parts) n += p.notes.size();
  return n;
}

std::string mainFile(const std::string& container) {
  Node root;
  if (container.size() > (size_t{1} << 20) || !xml::parse(container, root)) return {};
  if (const Node* const files = root.child("rootfiles"))
    for (const Node* const f : files->all("rootfile"))
      if (const std::string type = f->get("media-type"); type.empty() || type.find("musicxml") != std::string::npos) return f->get("full-path");
  return {};
}

Fault read(const std::string& text, int ppq, Piece& out) {
  out = Piece{};
  out.ppq = std::max(1, ppq);
  if (text.size() > kMostBytes) return Fault::TooBig;
  Node root;
  if (!xml::parse(text, root)) return Fault::Damaged;
  if (root.name == "score-timewise") return Fault::ByTime;
  if (root.name != "score-partwise") return Fault::NotMusic;
  if (root.all("part").size() > kMostParts) return Fault::TooBig;
  if (const Node* const w = root.child("work")) out.title = textOf(*w, "work-title");
  if (out.title.empty()) out.title = textOf(root, "movement-title");
  if (const Node* const who = root.child("identification"))
    for (const Node* const c : who->all("creator"))
      if (out.composer.empty() && (c->get("type").empty() || c->get("type") == "composer")) out.composer = c->text;

  std::vector<PartReader> parts;
  size_t total = 0;
  std::map<std::string, const Node*> about;
  if (const Node* const list = root.child("part-list"))
    for (const Node* const s : list->all("score-part")) about.emplace(s->get("id"), s);
  for (const Node* const p : root.all("part")) {
    PartReader r(out);
    r.part.name = "Part " + std::to_string(parts.size() + 1);
    if (const auto it = about.find(p->get("id")); it != about.end()) {
      const Node* const s = it->second;
      if (const std::string name = textOf(*s, "part-name"); !name.empty()) r.part.name = name;
      for (const Node* const i : s->all("midi-instrument"))
        if (const int key = whole(i->child("midi-unpitched"), 0); key >= 1 && key <= 128) r.drumOf[i->get("id")] = key - 1;
    }
    size_t m = 0;  // of this part
    for (const Node& n : p->children)
      if (n.name == "measure") {
        r.measure(n, m++);
        if (r.tooMany || m > kMostBars || r.symbols.size() > kMostChords || r.keys.size() + r.meters.size() > kMostChanges) return Fault::TooBig;
      }
    total += r.notes.size();
    if (total > kMostNotes) return Fault::TooBig;
    parts.push_back(std::move(r));
  }
  for (PartReader& r : parts)
    if (r.transpose != 0 && r.keys.empty()) r.keys.push_back({0, 0, 0, 0});  // (written without signs)
  // Measures begin together in every part: each is as long as its longest.
  std::vector<double> starts{0.0};
  size_t measures = 0;
  for (const PartReader& r : parts) measures = std::max(measures, r.reach.size());
  double nominal = 4;
  size_t meter = 0;
  for (size_t m = 0; m < measures; ++m) {
    double far = 0;
    for (const PartReader& r : parts)
      if (m < r.reach.size()) far = std::max(far, r.reach[m]);
    for (const auto& of = parts.front().meters; meter < of.size() && of[meter].measure <= m; ++meter) nominal = 4.0 * of[meter].a / of[meter].b;
    starts.push_back(starts.back() + (far > 0 ? far : nominal));
    if (starts.back() * out.ppq > 1e8) return Fault::TooBig;
  }
  auto tick = [&](size_t m, double at) { return static_cast<Tick>(std::llround((starts[std::min(m, measures)] + at) * out.ppq)); };
  out.length = tick(measures, 0);

  const PartReader* leader = nullptr;  // the keys are the first part's that has any
  for (const PartReader& r : parts)
    if (!leader && !r.part.drums && !r.keys.empty()) leader = &r;
  auto soundingKey = [&](const PartReader::Change& k, int by) {
    const int scale = k.b == 0 ? kMajor : k.b;
    const int major = ((k.a * 7) % 12 + 12) % 12;
    return std::pair<int, int>{(((scale == kMinor ? major + 9 : major) - by) % 12 + 12) % 12, scale};
  };
  // A part's keys in the order of time, each with its signs as written and as they sound.
  struct Signs {
    Tick at;
    int written, sounds;
  };
  auto signsOf = [&](const PartReader& r, int by) {
    std::vector<Signs> all;
    for (const auto& k : r.keys) {
      const auto [keyRoot, keyScale] = soundingKey(k, by);
      all.push_back({tick(k.measure, k.at), k.a, scorepart::soundingFifths(keyRoot, keyScale)});
    }
    std::stable_sort(all.begin(), all.end(), [](const Signs& x, const Signs& y) { return x.at < y.at; });
    return all;
  };
  auto signsAt = [](const std::vector<Signs>& all, Tick at) {
    const auto it = std::upper_bound(all.begin(), all.end(), at, [](Tick t, const Signs& s) { return t < s.at; });
    return it == all.begin() ? Signs{0, 0, 0} : *std::prev(it);
  };
  if (leader)
    for (const auto& k : leader->keys) {
      const auto [keyRoot, keyScale] = soundingKey(k, -leader->transpose);
      if (out.keys.empty() || out.keys.back().root != keyRoot || out.keys.back().scale != keyScale) out.keys.push_back({tick(k.measure, k.at), keyRoot, keyScale});
    }
  if (!parts.empty())
    for (const auto& t : parts.front().meters) {
      const Tick at = tick(t.measure, 0);
      if (!out.meters.empty() && out.meters.back().start == at) out.meters.back().num = t.a, out.meters.back().den = t.b;
      else if (out.meters.empty() || out.meters.back().num != t.a || out.meters.back().den != t.b) out.meters.push_back({at, t.a, t.b});
    }
  for (PartReader& r : parts) {
    if (out.bpm <= 0 && r.bpm > 0) out.bpm = r.bpm;
    if (!out.chords.empty() || r.symbols.empty()) continue;
    std::stable_sort(r.symbols.begin(), r.symbols.end(), [&](const auto& x, const auto& y) { return tick(x.measure, x.at) < tick(y.measure, y.at); });
    for (const auto& s : r.symbols) {
      const Tick at = std::min(tick(s.measure, s.at), out.length);
      if (!out.chords.empty() && out.chords.back().end > at) out.chords.back().end = at;
      if (!s.none && at < out.length) out.chords.push_back({at, out.length, s.spell});
    }
    out.chords.erase(std::remove_if(out.chords.begin(), out.chords.end(), [](const Piece::Chord& c) { return c.end <= c.start; }), out.chords.end());
    if (r.transpose != 0) {  // written over a part that reads higher than it sounds
      const int by = -r.transpose;
      const std::vector<Signs> signs = signsOf(r, by);
      for (auto& c : out.chords) {
        const Signs s = signsAt(signs, c.start);
        c.spell = scorepart::writtenChord(c.spell, -by, s.written, s.sounds);
      }
    }
  }
  if (out.bpm > 0) out.bpm = std::clamp(out.bpm, 10.0, 999.0);

  for (PartReader& r : parts) {
    PiecePart& p = r.part;
    p.clef = clefMode(r);
    p.drums = p.drums || p.clef == static_cast<int>(smoothscore::ClefMode::Drums);
    p.written = p.drums ? 0 : -r.transpose;
    const std::vector<Signs> signs = signsOf(r, p.written);
    std::map<int, size_t> open;  // a note that is tied on, by its pitch (a tie may go to another voice)
    struct Extra {
      bool extend, ends;
      int voice;
    };
    std::vector<std::pair<PieceNote, Extra>> all;
    for (const auto& n : r.notes) {
      const Tick a = tick(n.measure, n.at), b = tick(n.measure, n.at + n.length);
      if (b <= a) continue;
      if (n.tieIn)
        if (const auto it = open.find(n.pitch); it != open.end() && all[it->second].first.start + all[it->second].first.length == a) {
          all[it->second].first.length = b - all[it->second].first.start;
          if (!n.tieOut) open.erase(it);
          continue;
        }
      PieceNote x;
      x.start = a, x.length = b - a, x.pitch = n.pitch, x.velocity = std::clamp(n.velocity, 1, 127), x.word = n.word;
      if (n.letter >= 0) {  // the name it has, kept where Gridline would write another one
        const auto [from, written, sounds] = signsAt(signs, a);
        (void)from;
        notation::ChordNames over;
        if (const auto c = std::upper_bound(out.chords.begin(), out.chords.end(), a, [](Tick t, const Piece::Chord& x) { return t < x.start; }); c != out.chords.begin() && a < std::prev(c)->end)
          over = scorepart::chordNames(std::prev(c)->spell);
        const notation::Written own{7 * ((n.pitch + p.written - spelling::kSemitones[n.letter] - n.sign) / 12 - 1) + n.letter, n.sign};
        if (!(notation::spellTransposed(n.pitch + p.written, sounds, over, p.written, written) == own)) {
          spelling::Name name;
          if (notation::soundingName(own, sounds, p.written, written, name.letter, name.accidental)) x.writtenAs = spelling::code(name);
        }
      }
      if (n.tieOut) open[n.pitch] = all.size();
      all.push_back({x, {n.extend, n.extendEnds, n.voice}});
    }
    std::stable_sort(all.begin(), all.end(), [](const auto& x, const auto& y) { return x.first.start != y.first.start ? x.first.start < y.first.start : x.first.pitch < y.first.pitch; });
    // A word held over notes: until the one that says so, or without one while the notes follow on in its voice.
    std::map<int, std::vector<size_t>> voices;
    for (size_t i = 0; i < all.size(); ++i) voices[all[i].second.voice].push_back(i);
    for (const auto& [voice, own] : voices) {
      const size_t none = own.size();
      std::vector<size_t> ends(own.size() + 1, none), later(own.size(), none);  // where a word held from here on ends; the next note that begins later
      for (size_t k = own.size(); k-- > 0;) {
        const auto& [n, x] = all[own[k]];
        ends[k] = !n.word.text.empty() ? none : x.ends ? k : ends[k + 1];
        if (k + 1 < own.size()) later[k] = all[own[k + 1]].first.start > n.start ? k + 1 : later[k + 1];
      }
      for (size_t i = 0; i < own.size(); ++i) {
        if (!all[own[i]].second.extend || later[i] == none) continue;
        const size_t stop = ends[later[i]];
        Tick end = all[own[i]].first.start + all[own[i]].first.length;
        for (size_t j = later[i]; j < own.size() && (stop == none || j <= stop); ++j) {
          PieceNote& n = all[own[j]].first;
          if (!n.word.text.empty() || (stop == none && n.start > end)) break;
          n.word.text = "-", end = std::max(end, n.start + n.length);
        }
      }
    }
    for (auto& x : all) p.notes.push_back(std::move(x.first));
    if (!p.notes.empty()) out.parts.push_back(std::move(p));
  }
  return out.notes() == 0 ? Fault::Empty : Fault::None;
}

namespace {
// UTF-16 with its mark becomes UTF-8; anything else stays.
std::string asUtf8(std::string s) {
  const auto at = [&](size_t i) { return static_cast<unsigned>(static_cast<unsigned char>(s[i])); };
  if (s.size() < 2 || !((at(0) == 0xFF && at(1) == 0xFE) || (at(0) == 0xFE && at(1) == 0xFF))) return s;
  const size_t low = at(0) == 0xFF ? 0 : 1;
  std::string out;
  out.reserve(s.size() / 2);
  for (size_t i = 2; i + 1 < s.size(); i += 2) {
    uint32_t c = at(i + low) | (at(i + 1 - low) << 8);
    if (c >= 0xD800 && c < 0xDC00 && i + 3 < s.size()) {
      const uint32_t d = at(i + 2 + low) | (at(i + 3 - low) << 8);
      if (d >= 0xDC00 && d < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00), i += 2;
    }
    if (c < 0x80) out += static_cast<char>(c);
    else if (c < 0x800) out += static_cast<char>(0xC0 | (c >> 6)), out += static_cast<char>(0x80 | (c & 63));
    else if (c < 0x10000) out += static_cast<char>(0xE0 | (c >> 12)), out += static_cast<char>(0x80 | ((c >> 6) & 63)), out += static_cast<char>(0x80 | (c & 63));
    else out += static_cast<char>(0xF0 | (c >> 18)), out += static_cast<char>(0x80 | ((c >> 12) & 63)), out += static_cast<char>(0x80 | ((c >> 6) & 63)), out += static_cast<char>(0x80 | (c & 63));
  }
  return out;
}
}  // namespace

Fault load(const std::string& path, int ppq, Piece& out, std::string* err) {
  out = Piece{};
  std::string text;
  {
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    if (!f) {
      if (err) *err = std::generic_category().message(errno);
      return Fault::Closed;
    }
    char head[2] = {};
    f.read(head, 2);
    if (f.gcount() < 2 || head[0] != 'P' || head[1] != 'K') {
      f.clear(), f.seekg(0);
      std::vector<char> part(1 << 16);
      while (f.read(part.data(), static_cast<std::streamsize>(part.size())), f.gcount() > 0) {
        text.append(part.data(), static_cast<size_t>(f.gcount()));
        if (text.size() > kMostBytes) return Fault::TooBig;
      }
      return read(asUtf8(std::move(text)), ppq, out);
    }
  }
  std::vector<ZipEntry> entries;
  if (!readZipDirectory(path, entries)) return Fault::Damaged;
  const auto entry = [&](const std::string& name) -> const ZipEntry* {
    for (const ZipEntry& e : entries)
      if (e.name == name && !e.encrypted) return &e;
    return nullptr;
  };
  std::vector<uint8_t> bytes;
  const ZipEntry* song = nullptr;
  if (const ZipEntry* const list = entry("META-INF/container.xml"); list && list->size <= (uint64_t{1} << 20) && readZipEntry(path, *list, bytes)) song = entry(mainFile(asUtf8(std::string(bytes.begin(), bytes.end()))));
  for (const ZipEntry& e : entries) {  // without a list: the first that can be it
    const std::string ext = std::filesystem::u8path(e.name).extension().u8string();
    if (!song && !e.dir() && !e.encrypted && e.name.rfind("META-INF/", 0) != 0 && (ext == ".xml" || ext == ".musicxml")) song = &e;
  }
  if (!song) return Fault::NotMusic;
  if (song->size > kMostBytes) return Fault::TooBig;
  if (!readZipEntry(path, *song, bytes)) return Fault::Damaged;
  return read(asUtf8(std::string(bytes.begin(), bytes.end())), ppq, out);
}

bool blank(const Song& song) {
  const auto has = [](const Pattern& p) { return !p.automation.empty() || std::any_of(p.notes.begin(), p.notes.end(), [](const auto& n) { return !n.second.empty(); }); };
  return song.playlist.empty() && song.harmony.chords.empty() && song.harmony.keys.empty() && std::none_of(song.patterns.begin(), song.patterns.end(), has);
}

std::vector<ObjectId> addToSong(Song& song, const Piece& piece, const std::string& name, bool all) {
  MidiFileData midi;
  midi.format = 1, midi.division = piece.ppq;
  for (const auto& m : piece.meters) midi.timeSigs.push_back({m.start, m.num, m.den});
  if (piece.bpm > 0) midi.tempos.push_back({0, piece.bpm});
  for (const PiecePart& p : piece.parts) {
    MidiTrack t;
    t.name = p.name;
    for (const PieceNote& n : p.notes) {
      MidiNote x;
      x.start = n.start, x.length = n.length, x.pitch = n.pitch, x.velocity = n.velocity, x.channel = p.drums ? 9 : 0;
      t.notes.push_back(x);
    }
    midi.tracks.push_back(std::move(t));
  }
  if (midi.tracks.size() == 1) midi.tracks.emplace_back();  // (one track alone would be split by its channels)
  MidiImportOptions o;
  o.tempo = o.timeSignature = all;
  o.splitAtMeterChanges = all && piece.meters.size() > 1;
  o.controllers = false, o.programNames = false;
  const Tick org = std::max<Tick>(0, song.live.areaEnd);
  const MidiImportResult res = importMidiIntoSong(song, midi, name, o);
  // Names, words and how each part is written are not in a MIDI file: they go to the notes just made.
  for (size_t i = 0; i < res.channels.size() && i < piece.parts.size(); ++i) {
    const PiecePart& p = piece.parts[i];
    Channel* const c = song.channel(res.channels[i]);
    if (!c) continue;
    std::map<std::pair<Tick, int>, const PieceNote*> at;
    std::vector<Note> all;
    for (const PieceNote& n : p.notes) at[{n.start, n.pitch}] = &n, all.push_back(Note(n.start, n.length, n.pitch, n.velocity));
    auto give = [&](Pattern& pattern, Tick from) {
      const auto it = pattern.notes.find(c->id);
      if (it == pattern.notes.end()) return;
      for (Note& n : it->second)
        if (const auto x = at.find({n.start + from, n.pitch}); x != at.end()) n.word = x->second->word, n.writtenAs = x->second->writtenAs;
    };
    if (res.sections.empty()) {
      if (Pattern* const pattern = song.pattern(res.pattern)) give(*pattern, 0);
    } else {
      for (const Clip& clip : std::vector<Clip>(song.playlist))
        if (std::find(res.sections.begin(), res.sections.end(), clip.pattern) != res.sections.end())
          if (Pattern* const pattern = song.pattern(clip.pattern)) give(*pattern, clip.start - org);
    }
    c->scoreWritten = p.written;
    if (p.clef >= 0 && scorepart::clefFor(c, all) != p.clef) c->scoreClef = p.clef;
  }
  if (!all) return res.channels;
  for (const auto& k : piece.keys) harmony::setKey(song.harmony, song, k.start + org, k.root, k.scale);
  for (const auto& c : piece.chords) harmony::placeChord(song.harmony, song, c.start + org, c.end - c.start, c.spell);
  return res.channels;
}

}  // namespace gl::musicxml
