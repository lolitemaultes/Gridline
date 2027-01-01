// Gridline - K-545e (b17: all of src): hint-bar texts reach translators as whole sentences. A hint built by joining
// English pieces to a name ("Drag " + name + " into the synth...") can never be translated; each such hint is
// one format with %s for the name (keycaps::fill(i18n::N_("Drag %s into the synth, or click to add it"), {name})).
// This reads the sources under src/ (run from the source folder) and finds every setHint call whose argument joins
// (+) a string literal holding English words outside such a format. Name / value readouts ("name: value") are
// fine: their literal pieces hold no words.
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>
#include "Check.h"
#include "../src/core/I18n.h"

namespace fs = std::filesystem;

namespace {

std::string readFile(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

// The argument text of the call whose '(' is at `open` (up to its matching ')'), string literals kept whole.
std::string argumentAt(const std::string& s, size_t open) {
  int depth = 0;
  for (size_t i = open; i < s.size(); ++i) {
    const char c = s[i];
    if (c == '"') {
      for (++i; i < s.size() && s[i] != '"'; ++i)
        if (s[i] == '\\') ++i;
      continue;
    }
    if (c == '(') ++depth;
    if (c == ')' && --depth == 0) return s.substr(open + 1, i - open - 1);
  }
  return "";
}

// Removes every keycaps::fill(...) / i18n::N_(...) / i18n::tr(...) / tr(...) call (their texts are whole sentences).
std::string withoutFormats(std::string a) {
  for (const char* f : {"keycaps::fill(", "keys::fillKeys(", "fillKeys(", "i18n::N_(", "i18n::tr(", "tr("}) {
    for (size_t at = a.find(f); at != std::string::npos; at = a.find(f, at)) {
      const size_t open = at + std::string(f).size() - 1;
      const std::string inner = argumentAt(a, open);
      a.erase(at, open - at + inner.size() + 2);
    }
  }
  return a;
}

// True when a string literal in `a` holds a word (two letters in a row).
bool literalWithWords(const std::string& a) {
  for (size_t i = 0; i < a.size(); ++i) {
    if (a[i] != '"') continue;
    size_t j = i + 1;
    int run = 0;
    bool word = false;
    for (; j < a.size() && a[j] != '"'; ++j) {
      if (a[j] == '\\') {
        ++j;
        run = 0;
        continue;
      }
      run = std::isalpha(static_cast<unsigned char>(a[j])) ? run + 1 : 0;
      if (run >= 2) word = true;
    }
    if (word) return true;
    i = j;
  }
  return false;
}

// True when `a` has a + outside its string literals (a join, not "Alt+K").
bool plusOutsideLiterals(const std::string& a) {
  for (size_t i = 0; i < a.size(); ++i) {
    if (a[i] == '"') {
      for (++i; i < a.size() && a[i] != '"'; ++i)
        if (a[i] == '\\') ++i;
      continue;
    }
    if (a[i] == '+') return true;
  }
  return false;
}

}  // namespace

int main() {
  std::vector<std::string> joined;
  int calls = 0;
  for (const auto& e : fs::recursive_directory_iterator("src")) {
    const std::string ext = e.path().extension().string();
    if (ext != ".cpp" && ext != ".h" && ext != ".inc") continue;
    const std::string s = readFile(e.path());
    for (size_t at = s.find("setHint("); at != std::string::npos; at = s.find("setHint(", at + 1)) {
      ++calls;
      const std::string arg = withoutFormats(argumentAt(s, at + 7));
      if (plusOutsideLiterals(arg) && literalWithWords(arg)) {
        const size_t line = 1 + static_cast<size_t>(std::count(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(at), '\n'));
        joined.push_back(e.path().generic_string() + ":" + std::to_string(line));
      }
    }
  }
  for (size_t i = 0; i < joined.size() && i < 200; ++i) std::printf("# English joined into a hint: %s\n", joined[i].c_str());
  expect(calls > 100, "setHint calls found (run from the source folder)");
  expect(joined.empty(), ("no hint joins English pieces (" + std::to_string(joined.size()) + " do)").c_str());

  // b21::fmt(const char*, double) (models/b21_ui.h) hands its value to the format as a double: a %d (or %i, %u, %x, %c)
  // in its text reads garbage. Membrane's "Velocity %d amount" and Plucker's "Harmonic %d" hints showed a wrong number.
  std::vector<std::string> intFormats;
  for (const auto& e : fs::recursive_directory_iterator("src")) {
    if (!e.is_regular_file()) continue;
    const std::string s = readFile(e.path());
    for (size_t at = s.find("fmt(\""); at != std::string::npos; at = s.find("fmt(\"", at + 1)) {
      if (at > 0 && (std::isalnum(static_cast<unsigned char>(s[at - 1])) || s[at - 1] == '_')) continue;
      const size_t end = s.find('"', at + 5);
      const std::string f = s.substr(at + 5, end == std::string::npos ? 0 : end - at - 5);
      for (size_t q = f.find('%'); q != std::string::npos; q = f.find('%', q + 1)) {
        size_t k = q + 1;
        while (k < f.size() && std::strchr("-+ #0123456789.", f[k])) ++k;
        if (k < f.size() && std::strchr("diuxXc", f[k])) {
          intFormats.push_back(e.path().generic_string() + ": fmt(\"" + f + "\")");
          break;
        }
      }
    }
  }
  for (const auto& x : intFormats) std::printf("# integer conversion in the double formatter: %s\n", x.c_str());
  expect(intFormats.empty(), ("no %d-style conversion in b21::fmt's text (" + std::to_string(intFormats.size()) + " found)").c_str());

  // The catalogue template holds the formats (the extractor reads setHint literals and N_ formats).
  const std::string pot = readFile("assets/i18n/gridline.pot");
  for (const char* t : {"Keyboard drawer (Alt+K): pitch/mod wheels, bend range and playing keyboard", "Drag %s into the synth, or click to add it",
                        "%s: click to choose it, double-click to load it", "%s is already in the synth (remove it there to add it again)"})
    expect(pot.find(std::string("msgid \"") + t + "\"") != std::string::npos, (std::string("template holds \"") + t + "\"").c_str());

  // K-545i: Plasma's card titles, the Climb card's choices and counts, and the "N of M" counters reach translators
  // (German showed "Climb / Up / 1 cycle" and "1 of 64" beside translated labels).
  for (const char* t : {"Climb", "Velocity", "Up/Down", "%d cycle", "%d cycles", "of %d", "%d of %d", "%d of %d used", "%d of %d links",
                        "Send the sound of %s to", "Link %s to %s", "Link %s to a control",
                        // the Setup page: card titles, row names and notes, its wrapped intros, field hints, compatibility rows
                        "Sound quality", "Value bubbles", "show the value while you drag", "Older morph phase", "New-sound settings",
                        "Higher quality is cleaner on bright sounds and costs more processor time.", "Your name",
                        "To Send A", "To B", "To the main chain"})
    expect(pot.find(std::string("msgid \"") + t + "\"") != std::string::npos, (std::string("template holds \"") + t + "\"").c_str());
  // K-545i: Plasma's words with two senses each carry theirs (the plain msgid meant something else in other editors)
  for (const auto& [ctx, t] : std::vector<std::pair<const char*, const char*>>{{"plasma part", "Root"}, {"main controls", "Main"}, {"main chain", "Main"},
                                                                              {"musical key", "Key"}, {"keyboard key", "Key"}, {"quality", "High"},
                                                                              {"quality", "Best"}, {"frequency band", "High"}, {"curve shape", "Straight"},
                                                                              {"key range", "Keys"}, {"musical scale", "Scale"}, {"record over", "Layer"},
                                                                              {"instrument", "Triangle"}, {"corner", "Square"}, {"go forward", "Forward"}})
    expect(pot.find(std::string("msgctxt \"") + ctx + "\"\nmsgid \"" + t + "\"") != std::string::npos,
           (std::string("template holds \"") + t + "\" in the sense \"" + ctx + "\"").c_str());
  for (const char* t : {"Send the sound of", "to a control"})  // pieces of a joined sentence
    expect(pot.find(std::string("msgid \"") + t + "\"\n") == std::string::npos, (std::string("no sentence piece \"") + t + "\" in the template").c_str());
  std::vector<std::string> rawCounts;
  for (const auto& e : fs::recursive_directory_iterator("src/packs/plasma")) {
    if (!e.is_regular_file()) continue;
    const std::string s = readFile(e.path());
    for (const char* f : {", \"%d of %d\"", ", \"of %d\"", ", \"%d of %d used\"", ", \"%d of %d links\"", "\" cycle\"", "\" cycles\""})
      for (size_t at = s.find(f); at != std::string::npos; at = s.find(f, at + 1)) {
        const size_t bol = s.rfind('\n', at);
        const std::string line = s.substr(bol == std::string::npos ? 0 : bol + 1, at - (bol == std::string::npos ? 0 : bol + 1));
        if (line.find("plural") == std::string::npos) rawCounts.push_back(e.path().generic_string() + ": " + f);  // (a plural call translates its forms)
      }
  }
  for (const auto& x : rawCounts) std::printf("# English count drawn untranslated: %s\n", x.c_str());
  expect(rawCounts.empty(), ("Plasma's counts go through the catalogue (" + std::to_string(rawCounts.size()) + " do not)").c_str());

  // K-545i: shortening a text drops whole UTF-8 characters. The byte-wise loop (pop one byte, then the continuation
  // bytes) left a lead byte behind: ja "…知っておくとよいことなど" was drawn as "…知っておくとよ??".
  {
    std::string t = "\xE7\x9F\xA5\xE3\x82\x8B";  // 知る
    gl::i18n::dropLastChar(t);
    expect(t == "\xE7\x9F\xA5", "dropLastChar removes one whole Japanese character");
    std::string a = "Reso\xC3\xA9";  // Resoé
    gl::i18n::dropLastChar(a);
    expect(a == "Reso", "dropLastChar removes a whole two-byte character");
    int bad = 0;
    for (const auto& e : fs::recursive_directory_iterator("src")) {
      if (!e.is_regular_file()) continue;
      const std::string ext = e.path().extension().string();
      if (ext != ".cpp" && ext != ".h") continue;
      const std::string s = readFile(e.path());
      for (const char v : std::string("stn")) {
        const std::string pop = std::string(1, v) + ".pop_back();";
        const std::string strip = std::string("(static_cast<unsigned char>(") + v + ".back()) & 0xC0) == 0x80) " + v + ".pop_back();";
        for (size_t at = s.find(pop); at != std::string::npos; at = s.find(pop, at + 1)) {
          const size_t nl = s.find('\n', at);
          const size_t nl2 = nl == std::string::npos ? nl : s.find('\n', nl + 1);
          const size_t nl3 = nl2 == std::string::npos ? nl2 : s.find('\n', nl2 + 1);
          const bool leadToo = nl2 != std::string::npos && s.substr(nl2, nl3 - nl2).find("& 0xC0) == 0xC0)") != std::string::npos;
          if (nl != std::string::npos && s.substr(nl, nl2 - nl).find(strip) != std::string::npos && !leadToo)  // (a third line that drops the lead byte is whole)
            ++bad, std::printf("# a byte popped before its character's continuation bytes: %s\n", e.path().generic_string().c_str());
        }
      }
    }
    expect(bad == 0, ("no text is shortened byte-wise (" + std::to_string(bad) + " places)").c_str());
  }

  // K-545i: every interface face carries the CJK fallback. The mono faces had none, so a translated word drawn in
  // mono (Plasma's Detail switch, "シンプル | フル") showed "????" in Japanese.
  {
    const std::string m = readFile("src/app/main.cpp");
    int faces = 0, bare = 0;
    for (size_t at = m.find("= font(\""); at != std::string::npos; at = m.find("= font(\"", at + 1)) {
      ++faces;
      const size_t end = m.find(';', at);
      if (m.substr(at, end - at).find(", true)") == std::string::npos) ++bare, std::printf("# a face without the CJK fallback: %s\n", m.substr(at, end - at).c_str());
    }
    expect(faces >= 5, "the interface faces are found in main.cpp");
    expect(bare == 0, ("every interface face merges the CJK fallback (" + std::to_string(bare) + " do not)").c_str());
  }

  // K-546: segmented switches, the DCO trigger pair and the pan readout speak the interface language. The switch
  // drew its choice names raw ("Free | Key", "Exp | Lin" stayed English), the trigger's "Key" had no sense, and the
  // pan value wrote "Centred" / "% left" in English; German lacked the Kerf filter words.
  {
    const std::string dusk = readFile("src/packs/synths/synths_dusk_ui.h");
    expect(dusk.find("const char* lbl = i18n::tr(labels ? labels[i]") != std::string::npos, "segSwitchTone translates its choice names");
    const std::string dco = readFile("src/packs/synths/dcosynth_ui.cpp");
    expect(dco.find("C_(\"keyboard key\", \"Key\")") != std::string::npos, "the DCO trigger's Key carries the keyboard sense");
    const std::string pi = readFile("src/core/PluginInfo.cpp");
    expect(pi.find("i18n::tr(\"Centred\")") != std::string::npos, "the pan readout translates Centred");
    expect(pi.find("i18n::tr(\"%.0f%% left\")") != std::string::npos && pi.find("i18n::tr(\"%.0f%% right\")") != std::string::npos,
           "the pan readout translates left and right");
    const std::string de = readFile("assets/i18n/de.po");
    for (const char* id : {"Centred", "%.0f%% left", "%.0f%% right", "Low pass", "High pass", "Band pass", "Cutoff", "Speed"}) {
      const std::string key = std::string("\nmsgid \"") + id + "\"\nmsgstr \"";
      const size_t at = de.find(key);
      expect(at != std::string::npos && de[at + key.size()] != '"', (std::string("de translates \"") + id + "\"").c_str());
    }
  }

  // Coordinator review: Setup's "Notes" field label drew English in de/ja. The catalogue only has the context-split
  // entries (musical notes / text notes), so the bare "Notes" found none.
  {
    const std::string pages = readFile("src/packs/plasma/plasma_pages_ui.cpp");
    const size_t at = pages.find("fieldIn(\"d\"");
    expect(at != std::string::npos && pages.substr(at, pages.find('\n', at) - at).find("C_(\"text notes\", \"Notes\")") != std::string::npos,
           "Setup's Notes field label uses the text-notes sense");
    for (const char* lang : {"de", "es", "fr", "ja", "pt_BR"}) {
      const std::string po = readFile(std::string("assets/i18n/") + lang + ".po");
      const std::string key = "msgctxt \"text notes\"\nmsgid \"Notes\"\nmsgstr \"";
      const size_t k = po.find(key);
      expect(k != std::string::npos && po[k + key.size()] != '"', (std::string(lang) + " translates Notes (text notes)").c_str());
    }
  }

  // Coordinator review: Plasma's Links / Setup tabs, the channel window's Plugin / Misc tabs and the Phrases step
  // time ("1 beat", English plural by an appended s) had no translation in any language (German showed "Links",
  // which reads as "left").
  {
    const std::string seq = readFile("src/packs/plasma/plasma_seq_ui.cpp");
    expect(seq.find("\"%g beat%s\"") == std::string::npos && seq.find("pluralf(cs.modeTime == 1.f ? 1 : 2, \"%g beat\", \"%g beats\"") != std::string::npos,
           "the Phrases step time is a translatable counted phrase");
    const std::string frame = readFile("src/packs/plasma/plasma_frame_ui.cpp");
    expect(frame.find("i18n::N_(\"Links\"), i18n::N_(\"Play\"), i18n::N_(\"Setup\")") != std::string::npos, "Plasma's tab names are marked for the catalogue");
    for (const char* lang : {"de", "es", "fr", "ja", "pt_BR"}) {
      const std::string po = readFile(std::string("assets/i18n/") + lang + ".po");
      for (const char* id : {"Links", "Setup", "Plugin", "Misc", "%g beat", "%g beats"}) {
        const std::string key = std::string("\nmsgid \"") + id + "\"\nmsgstr \"";
        const size_t at = po.find(key);
        expect(at != std::string::npos && po[at + key.size()] != '"', (std::string(lang) + " translates \"" + id + "\"").c_str());
      }
    }
  }
  // K-545 audit: a part name or the main chain's name always carries its sense. Plain "Root" is the root note (de
  // "Grundton", fr "Fondamentale"), so the filters' source buttons named another thing than the part's own card; plain
  // "Main" stayed English on the Effects page. The parts there is one of never show "All %s ... are in use".
  {
    int bare = 0, read = 0;
    for (const auto& e : fs::recursive_directory_iterator("src/packs/plasma")) {
      if (!e.is_regular_file()) continue;
      const std::string s = readFile(e.path());
      ++read;
      for (const char* f : {"\"Layer 3\", \"Root\"", "{\"Main\", \"Send A\""})
        for (size_t at = s.find(f); at != std::string::npos; at = s.find(f, at + 1)) ++bare, std::printf("# a name without its sense: %s: %s\n", e.path().generic_string().c_str(), f);
    }
    expect(read > 10, "Plasma's sources are read");
    expect(bare == 0, ("Plasma's Root and Main names carry their sense (" + std::to_string(bare) + " do not)").c_str());
    for (const char* t : {"All %s Root are", "All %s Texture are", "All %s Key and touch are", "All %s Chance are"})
      expect(pot.find(t) == std::string::npos, (std::string("no text for a case that cannot happen: \"") + t + "...\"").c_str());
  }
  return finish();
}
