// Gridline — K-482 H3: the .gsfhelp parser and resolution in C++ (core/GsfHelp), the runtime half of
// tools/help/gsfhelp.py. Same format, same resolution order (HELP_PLAN §3.3, §4.1).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "Check.h"
#include "core/GsfHelp.h"
#include "core/GsfTypes.h"
#include "core/I18n.h"

using namespace gl::gsf::help;

static const char* kTree = R"(--- topic
id: type:knob.bipolar
kind: type
title: Knob with a centre
summary: Drag up or down to turn it; double-click returns it to the centre.
keywords: [knob, drag]
tags: [controls]
---
Hold **Shift** for fine steps.

--- topic
id: mixer
kind: window
title: Mixer
summary: Every track side by side.
---
Each strip is one track.

Second paragraph.

--- topic
id: mixer/strips/strip[#mixer:*]/pan   # every strip's pan
kind: control
type: knob.bipolar
title: Pan
summary: Moves this track left or right.
keywords: [pan, balance]
related: [mixer/strips/strip[#mixer:*]/volume, mixer]
---
At the master strip it pans the whole mix.

--- topic
id: plugin[gl.synth]/params/osc{n}Level
kind: pluginParam
param: 1
title: Oscillator {n} level
summary: How loud oscillator {n} is.
---

--- topic
id: plugin[gl.pads]/params/pad{n}Layer{m}On
kind: pluginParam
param: 4
title: Pad {n} layer {m} on
summary: Turns a layer of a pad on.
---

--- topic
id: cmd:file.save
kind: command
title: Save
summary: Writes the project to its file.
---
)";

static std::string chain(const TopicSet& ts, const std::string& path, const std::string& cmd = "", const char* liveType = nullptr,
                         const std::string& pluginType = "") {
  std::string out;
  for (const Topic* t : ts.resolve(path, cmd, liveType, pluginType)) out += (out.empty() ? "" : " > ") + t->id;
  return out;
}

// H6: the Help window's search over a frozen copy of the topics (tests/k482/search_topics.gsfhelp), so content
// waves do not move it. Each line: query, then the ids expected first, in order ("-" = no results).
static const char* const kGolden[][4] = {
    {"fader", "type:fader.volume", "mixer/inspector/strip/disable", "mixer/inspector/sends/row[#mixer:*]/pre"},  // title > summary
    {"FADER", "type:fader.volume", nullptr, nullptr},                                     // any case
    {"fad", "type:fader.volume", nullptr, nullptr},                                       // a prefix
    {"mixer", "mixer", nullptr, nullptr},                                                 // the window first
    {"#mixer", "mixer", nullptr, nullptr},
    {"#mixer input", "mixer/inspector/input/clip", nullptr, nullptr},
    {"#effects", nullptr, nullptr, nullptr},                                              // (some)
    {">save", "cmd:file.save", nullptr, nullptr},
    {">help", "cmd:help.context", "cmd:help.shortcuts", "cmd:help.whatsThis"},
    {">new", "cmd:file.new", nullptr, nullptr},
    {">open", "cmd:file.open", nullptr, nullptr},
    {"mixer/inspector/input/", "mixer/inspector/input/clip", "mixer/inspector/input/polarity", "mixer/inspector/input/source"},
    {"knob", "type:knob.unipolar", "type:knob.bipolar", nullptr},
    {"volume", "type:fader.volume", nullptr, nullptr},
    {"solo", "mixer/strips/strip[#mixer:*]/solo", nullptr, nullptr},
    {"polarity", "mixer/inspector/input/polarity", "mixer/inspector/strip/polarity", nullptr},
    {"trim", "mixer/inspector/input/trim", nullptr, nullptr},
    {"sidechain", "mixer/inspector/sends/row[#mixer:*]/sidechainOnly", nullptr, nullptr},
    {"preset", "channelSettings[#channel:*]/preset", "fxEditor[#mixer:*/slot:*]/preset", nullptr},
    {"add folder", "browser/addFolder", nullptr, nullptr},
    {"playlist", "playlist", nullptr, nullptr},
    {"keyboard shortcuts", "cmd:help.shortcuts", nullptr, nullptr},
    {"what", "cmd:help.whatsThis", nullptr, nullptr},
    {"routing", "mixer/toolbar/routing", nullptr, nullptr},
    {"meter", "mixer/toolbar/meter[#option:*]", nullptr, nullptr},
    {"stamp", "pianoRoll/stamp", nullptr, nullptr},
    {"centre", "type:knob.bipolar", nullptr, nullptr},
    {"reverb tail", "-", nullptr, nullptr},
    {"#mixer >save", "-", nullptr, nullptr},
    {"", "-", nullptr, nullptr},
};

static bool searchGolden(bool print) {
  std::ifstream in(std::string(GL_SOURCE_DIR) + "/tests/k482/search_topics.gsfhelp");
  std::stringstream buf;
  buf << in.rdbuf();
  TopicSet ts;
  expect(ts.parseText(buf.str(), "search_topics.gsfhelp") && ts.size() == 80, "the frozen search topics (80)");
  for (const auto& g : kGolden) {
    const std::vector<Hit> hits = search(ts, g[0]);
    if (print) {
      std::printf("%-24s", g[0]);
      for (size_t i = 0; i < hits.size() && i < 5; ++i) std::printf(" %s(%d)", hits[i].topic->id.c_str(), hits[i].score);
      std::printf("\n");
      continue;
    }
    if (!g[1]) {
      expect(!hits.empty(), (std::string("search \"") + g[0] + "\" finds something").c_str());
      continue;
    }
    if (std::strcmp(g[1], "-") == 0) {
      expect(hits.empty(), (std::string("search \"") + g[0] + "\" finds nothing").c_str());
      continue;
    }
    bool ok = true;
    for (int k = 1; k < 4 && g[k]; ++k) ok = ok && hits.size() >= static_cast<size_t>(k) && hits[static_cast<size_t>(k - 1)].topic->id == g[k];
    expect(ok, (std::string("search \"") + g[0] + "\" ranks " + g[1] + " first" + (hits.empty() ? std::string(" (no results)") : " (got " + hits[0].topic->id + ")")).c_str());
  }
  {  // Help search in the interface language: translated titles, keywords, summaries and bodies match too, English still does
    TopicSet tl;
    expect(tl.parseText("--- topic\nid: statusBar\nkind: window\ntitle: Status bar\nsummary: The line along the bottom.\n"
                        "keywords: [status, line]\n---\nFirst paragraph.\n\nSecond paragraph.\n\n"
                        "--- topic\nid: mixer\nkind: window\ntitle: Mixer\nsummary: The tracks and their effects.\n---\n", "tl") && tl.size() == 2,
           "translated search: two topics");
    const std::map<std::string, std::string> de = {
        {"statusBar\x04Status bar", "Statusleiste"},
        {"statusBar\x04The line along the bottom.", "Die Zeile am unteren Rand."},
        {"statusBar\x04status, line", "Zustand, Zeile"},
        {"statusBar\x04Second paragraph.", "Zweiter Absatz zur \xc3\x9c" "bersicht."},
        {"mixer\x04Mixer", "Mischpult"},
    };
    const Translate tr = [&de](const std::string& id, const std::string& en) {
      const auto it = de.find(id + '\x04' + en);
      return it == de.end() ? en : it->second;
    };
    auto first = [&tl](const char* q, const Translate& t) {
      const std::vector<Hit> h = search(tl, q, 200, t);
      return h.empty() ? std::string("-") : h[0].topic->id;
    };
    expect(first("Statusleiste", {}) == "-", "translated search: without a catalogue the German title finds nothing");
    expect(first("Statusleiste", tr) == "statusBar", "translated search: the German title finds its topic");
    expect(first("status", tr) == "statusBar", "translated search: an English word still finds it");
    expect(first("mischpult", tr) == "mixer" && first("mixer", tr) == "mixer", "translated search: title in either language, any case");
    expect(first("zustand", tr) == "statusBar", "translated search: a translated keyword");
    expect(first("unteren", tr) == "statusBar", "translated search: a translated summary");
    expect(first("\xc3\x9c" "BERSICHT", tr) == "statusBar" && first("\xc3\xbc" "bersicht", tr) == "statusBar",
           "translated search: a translated body paragraph, umlauts in any case");
    const std::vector<Hit> both = search(tl, "Statusleiste", 200, tr);
    expect(both.size() == 1, "translated search: one hit per topic");
  }
  {  // H7: the control types table (core/GsfTypes) and help/types.gsfhelp
    bool unique = true;
    for (size_t i = 0; i < gl::gsf::types::kTypeCount; ++i)
      for (size_t j = i + 1; j < gl::gsf::types::kTypeCount; ++j) unique = unique && std::strcmp(gl::gsf::types::kTypes[i], gl::gsf::types::kTypes[j]) != 0;
    expect(unique && gl::gsf::types::kTypeCount >= 30, "the control types are unique, about 30 (HELP_PLAN 3.4)");
    expect(gl::gsf::types::find("knob.bipolar") == gl::gsf::types::kTypes[1] && !gl::gsf::types::find("knob.nope") && !gl::gsf::types::find(nullptr),
           "types::find returns the table's own pointer, nullptr when unknown");
    TopicSet repo;
    repo.loadDir(std::string(GL_SOURCE_DIR) + "/help");
    bool known = true;
    for (const std::string& id : repo.ids())
      if (id.rfind("type:", 0) == 0) known = known && gl::gsf::types::find(id.c_str() + 5);
    expect(known, "every type topic in help/ is a type the table knows");
  }
  {  // the app test's copy (k482_paths_app section 20) is the same frozen set, built by tools/help/help_build.py
    std::ifstream jin(std::string(GL_SOURCE_DIR) + "/tests/k482/search_topics.json");
    std::stringstream jbuf;
    jbuf << jin.rdbuf();
    TopicSet js;
    bool same = js.loadJson(jbuf.str()) && js.size() == ts.size();
    for (const std::string& id : ts.ids()) same = same && js.find(id) && js.find(id)->summary == ts.find(id)->summary;
    expect(same, "tests/k482/search_topics.json matches search_topics.gsfhelp (rebuild it with help_build.py)");
  }
  // the budget: a query over 10,000 topics in 200 ms (HELP_PLAN H6)
  TopicSet big;
  std::string text;
  for (int i = 0; i < 10000; ++i) {
    char t[512];
    std::snprintf(t, sizeof t,
                  "--- topic\nid: w%d/part%d/control%d\nkind: control\ntitle: Control %d level\nsummary: Sets the level of part %d before the "
                  "effects and the sends.\nkeywords: [gain, level, trim%d]\ntags: [mixer]\n---\nDrag up or down; double-click returns it to "
                  "its default. Hold Shift for fine steps.\n\n",
                  i / 100, i / 10, i, i, i % 37, i);
    text += t;
  }
  expect(big.parseText(text, "big") && big.size() == 10000, "10,000 synthetic topics");
  double worst = 0;
  for (const char* q : {"level", "fine steps", "#mixer gain", "w42/", "zzz", "control 9999"}) {
    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<Hit> h = search(big, q);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    worst = std::max(worst, ms);
    (void)h;
  }
  std::printf("search over 10,000 topics: worst %.1f ms\n", worst);
  expect(worst < 200.0, "a search over 10,000 topics takes under 200 ms");
  return true;
}

// H10: help topics in the interface language. A language's help catalogue (assets/i18n/help/<code>.po) keys each
// text by its topic id (msgctxt, as help.pot has it), so the same English reads differently in two topics; a text
// without one falls back to the interface catalogue, then to English.
static void testTranslation() {
  namespace fs = std::filesystem;
  std::vector<std::pair<std::string, std::string>> entries;
  expect(gl::i18n::parsePo("msgid \"\"\nmsgstr \"\"\n\nmsgctxt \"cmd:file.save\"\nmsgid \"Save\"\nmsgstr \"Speichern\"\n\nmsgid \"Open\"\nmsgstr \"Öffnen\"\n",
                           entries) &&
             entries.size() == 2 && entries[0].first == std::string("cmd:file.save") + '\x04' + "Save" && entries[1].first == "Open",
         "parsePo: a msgctxt entry is keyed by its context");
  const fs::path dir = fs::path("k482_h10_i18n");
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir / "help", ec);
  std::ofstream(dir / "de.po") << "msgid \"\"\nmsgstr \"Language-Name: Deutsch\\n\"\n\nmsgid \"Pan\"\nmsgstr \"Panorama\"\n\nmsgid \"Save\"\nmsgstr \"Sichern\"\n";
  std::ofstream(dir / "help" / "de.po")
      << "msgid \"\"\nmsgstr \"\"\n\nmsgctxt \"cmd:file.save\"\nmsgid \"Save\"\nmsgstr \"Speichern\"\n\n"
         "msgctxt \"cmd:file.save\"\nmsgid \"Writes the project to its file.\"\nmsgstr \"Schreibt das Projekt in seine Datei.\"\n\n"
         "msgctxt \"mixer\"\nmsgid \"Each strip is one track.\\nIt has a fader.\"\nmsgstr \"Jeder Streifen ist eine Spur.\\nEr hat einen Regler.\"\n";
  using gl::i18n::trHelp;
  expect(gl::i18n::setLanguage("de", dir.string()), "help translation: German set");
  expect(std::string(trHelp("cmd:file.save", "Save")) == "Speichern", "help translation: the topic's own translation");
  expect(std::string(trHelp("topBar/save", "Save")) == "Sichern", "help translation: another topic falls back to the interface catalogue");
  expect(std::string(trHelp("mixer", "Pan")) == "Panorama", "help translation: an interface text");
  expect(std::string(trHelp("mixer", "Nothing like this")) == "Nothing like this", "help translation: none at all: English");
  expect(std::string(trHelp("mixer", "Each strip is one track.\nIt has a fader.")) == "Jeder Streifen ist eine Spur.\nEr hat einen Regler.",
         "help translation: a body paragraph, whole");
  const char* a = trHelp("cmd:file.save", "Save");
  expect(a == trHelp("cmd:file.save", "Save"), "help translation: the same pointer again (stable for the run)");
  expect(gl::i18n::setLanguage("pseudo", dir.string()) && std::string(trHelp("cmd:file.save", "Save")).front() == '[',
         "help translation: pseudo marks help text too");
  expect(std::string(a) == "Speichern", "help translation: a pointer from the last language stays valid");
  expect(gl::i18n::setLanguage("en", dir.string()) && std::string(trHelp("cmd:file.save", "Save")) == "Save", "help translation: English");
  fs::remove_all(dir, ec);
}

// H9: the topic editor writes .gsfhelp text. Every topic of the repo's help/ survives formatTopic + putTopic: the
// file reparses to the same topics (each field), and the other topics' text is untouched.
static bool sameTopic(const Topic& a, const Topic& b) {
  return a.id == b.id && a.kind == b.kind && a.type == b.type && a.title == b.title && a.summary == b.summary && a.body == b.body &&
         a.since == b.since && a.status == b.status && a.actions == b.actions && a.statusLine == b.statusLine && a.hint == b.hint &&
         a.keywords == b.keywords && a.tags == b.tags && a.related == b.related && a.see == b.see && a.commands == b.commands && a.param == b.param;
}
static void testWriting() {
  namespace fs = std::filesystem;
  int files = 0, topics = 0, bad = 0, identical = 0, likeBad = 0;
  std::string firstBad, firstLikeBad;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(std::string(GL_SOURCE_DIR) + "/help", ec), end; !ec && it != end; it.increment(ec)) {
    if (!it->is_regular_file(ec) || it->path().extension() != ".gsfhelp") continue;
    std::ifstream f(it->path(), std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string text = ss.str();
    TopicSet before;
    before.parseText(text, "x");
    ++files;
    for (const std::string& id : before.ids()) {
      ++topics;
      const std::string out = putTopic(text, id, formatTopic(*before.find(id)));
      if (out == text) ++identical;
      if (putTopic(text, id, formatTopicLike(*before.find(id), topicBlock(text, id))) != text && likeBad++ == 0) firstLikeBad = id;
      TopicSet after;
      after.parseText(out, "x");
      bool same = after.ids() == before.ids();
      for (size_t k = 0; same && k < before.ids().size(); ++k) same = sameTopic(*before.find(before.ids()[k]), *after.find(after.ids()[k]));
      if (!same && bad++ == 0) firstBad = it->path().filename().string() + " " + id;
    }
  }
  std::printf("# writing: %d files, %d topics, %d rewritten byte for byte\n", files, topics, identical);
  expect(files > 100 && topics > 6000, "writing: the repo's help/ is read");
  expect(bad == 0, ("writing: every topic survives format + put (first bad: " + firstBad + ")").c_str());
  expect(likeBad == 0, ("writing: an unchanged topic written as an edit of its block is byte for byte the file (first: " + firstLikeBad + ")").c_str());
  {  // an edit keeps the old lines' order and a comment on an unchanged line; a new field goes where formatTopic puts it
    const std::string old = "--- topic\nid: x\nkind: control\ntitle: X\nsummary: Old.\nkeywords: [a]  # kept\nhint: runtime (why)\nstatus: draft\n---\nBody.\n";
    TopicSet o;
    o.parseText(old, "o");
    Topic t = *o.find("x");
    t.summary = "New.", t.hint.clear(), t.actions = "click: go";
    const std::string like = formatTopicLike(t, topicBlock(old, "x"));
    expect(like == "--- topic\nid: x\nkind: control\ntitle: X\nsummary: New.\nactions: click: go\nkeywords: [a]  # kept\nstatus: draft\n---\nBody.\n",
           ("writing: an edit keeps the order and comments (" + like + ")").c_str());
    expect(topicBlock(old, "nope").empty() && topicBlock(old + "\n\n--- topic\nid: y\nkind: window\ntitle: Y\n---\n", "x") == old,
           "writing: topicBlock finds a topic's block (without the blank lines after it)");
  }
  // a new topic is appended after a blank line; the old text stays as it was
  const std::string base = "--- topic\nid: a\nkind: window\ntitle: A\nsummary: A.\n---\nBody A.\n";
  Topic n;
  n.id = "a/b", n.kind = "control", n.title = "Bee", n.summary = "Does b.", n.keywords = {"b", "bee"}, n.status = "draft", n.body = "More.";
  const std::string grown = putTopic(base, n.id, formatTopic(n));
  expect(grown == base + "\n--- topic\nid: a/b\nkind: control\ntitle: Bee\nsummary: Does b.\nkeywords: [b, bee]\nstatus: draft\n---\nMore.\n",
         ("writing: a new topic is appended (" + grown + ")").c_str());
  TopicSet g;
  expect(g.parseText(grown, "g") && g.size() == 2 && g.find("a/b")->keywords.size() == 2, "writing: the grown file parses");
  // the editor's checks
  TopicSet ts;
  ts.parseText(base, "b");
  Topic c = n;
  expect(topicChecks(c, ts).empty(), "checks: a good topic passes");
  c.title = "B";
  c.summary = "Click with Shift+click to do it. Then more.";
  c.body = "See [[nowhere]].";
  const std::vector<std::string> found = topicChecks(c, ts);
  std::string all;
  for (const std::string& f : found) all += f + "; ";
  expect(found.size() == 4, ("checks: title, two sentences, a key name, a broken link (" + all + ")").c_str());
  c = n;
  c.summary = std::string(91, 'x') + ".";
  expect(topicChecks(c, ts).size() == 1, "checks: a summary over 90 characters");
}

int main(int argc, char** argv) {
  if (argc > 1 && std::strcmp(argv[1], "--print-search") == 0) return searchGolden(true) ? 0 : 1;
  searchGolden(false);
  testTranslation();
  testWriting();
  TopicSet ts;
  expect(ts.parseText(kTree, "test.gsfhelp"), "parses a tree of five topics");
  expect(ts.size() == 6 && ts.errors().empty(), "six topics, no errors");
  const Topic* pan = ts.find("mixer/strips/strip[#mixer:*]/pan");
  expect(pan && pan->title == "Pan" && pan->type == "knob.bipolar" && pan->kind == "control", "fields (a trailing # comment is dropped)");
  expect(pan && pan->keywords.size() == 2 && pan->keywords[1] == "balance", "list field");
  expect(pan && pan->related.size() == 2 && pan->related[0] == "mixer/strips/strip[#mixer:*]/volume", "a list item with brackets and no split inside them");
  expect(pan && pan->body == "At the master strip it pans the whole mix.", "body");
  expect(pan && pan->line == 21 && pan->file == "test.gsfhelp", "file and line");
  const Topic* mixer = ts.find("mixer");
  expect(mixer && mixer->paragraphs().size() == 2, "body paragraphs");
  const Topic* lvl = ts.find("plugin[gl.synth]/params/osc{n}Level");
  expect(lvl && lvl->param == 1, "param index");

  expect(chain(ts, "mixer/strips/strip[#mixer:4]/pan") == "mixer/strips/strip[#mixer:*]/pan > type:knob.bipolar", "a keyed path finds its template, then its type topic");
  expect(chain(ts, "mixer/strips/strip[#mixer:*]/pan") == "mixer/strips/strip[#mixer:*]/pan > type:knob.bipolar", "a template path");
  expect(chain(ts, "mixer/strips/strip[#mixer:4]/mute") == "mixer", "no own topic: the nearest window topic");
  expect(chain(ts, "plugin[gl.synth]/params/osc12Level") == "plugin[gl.synth]/params/osc{n}Level", "a numbered parameter finds its {n} template");
  expect(chain(ts, "plugin[gl.synth]/params/oscXLevel").empty(), "{n} matches digits only");
  expect(chain(ts, "plugin[gl.pads]/params/pad12Layer3On") == "plugin[gl.pads]/params/pad{n}Layer{m}On", "two numbers find the {n}{m} template");
  expect(chain(ts, "plugin[gl.pads]/params/pad12LayerXOn").empty(), "{m} matches digits only");
  expect(chain(ts, "plugin[gl.pads]/params/pad1Layer2Off").empty(), "{n}{m}: the rest of the name still has to match");
  expect(chain(ts, "topBar/transport/save", "file.save") == "cmd:file.save", "an element that runs a command: the command's topic");
  expect(chain(ts, "browser/tree").empty(), "nothing at all: empty");
  // H7 tagging: the type the library widget drew the element as (GsfLive's Rec::type)
  expect(chain(ts, "mixer/strips/strip[#mixer:4]/mute", "", "knob.bipolar") == "type:knob.bipolar > mixer",
         "no own topic: the tagged type's topic, then the nearest window topic");
  expect(chain(ts, "mixer/strips/strip[#mixer:4]/pan", "", "knob.unipolar") == "mixer/strips/strip[#mixer:*]/pan > type:knob.bipolar",
         "the own topic's type wins over the tag");
  expect(chain(ts, "browser/tree", "", "knob.bipolar") == "type:knob.bipolar", "a tagged element with no topic around it: its type topic");
  expect(chain(ts, "mixer/strips/strip[#mixer:4]/mute", "", "knob.nope") == "mixer", "an unknown tag adds nothing");
  // #52: a plugin control in a window (effect window, channel settings) shares its plugin's parameter topic: the
  // window path's "/params/..." tail under plugin[<type>] (the type of the plugin the control edits).
  expect(pluginParamAlias("fxEditor[#mixer:3/slot:1]/params/osc2Level", "gl.synth") == "plugin[gl.synth]/params/osc2Level", "alias: effect window");
  expect(pluginParamAlias("channelSettings[#channel:8]/params/pad1Layer2On[#option:1]", "gl.pads") == "plugin[gl.pads]/params/pad1Layer2On[#option:1]",
         "alias: keeps an option key");
  expect(pluginParamAlias("fxEditor[#mixer:3/slot:1]/params/osc2Level", "").empty(), "alias: no plugin type, none");
  expect(pluginParamAlias("mixer/strips/strip[#mixer:4]/pan", "gl.synth").empty(), "alias: not a parameter path, none");
  expect(pluginParamAlias("plugin[gl.synth]/params/osc1Level", "gl.synth").empty(), "alias: already a plugin path, none");
  expect(chain(ts, "fxEditor[#mixer:3/slot:1]/params/osc2Level", "", nullptr, "gl.synth") == "plugin[gl.synth]/params/osc{n}Level",
         "F1 over an effect-window knob: its plugin's parameter topic");
  expect(chain(ts, "channelSettings[#channel:8]/params/pad1Layer2On", "", nullptr, "gl.pads") == "plugin[gl.pads]/params/pad{n}Layer{m}On",
         "F1 over a channel-settings control: its plugin's parameter topic");
  expect(chain(ts, "fxEditor[#mixer:3/slot:1]/params/osc2Level").empty(), "without the plugin type: no parameter topic");
  expect(chain(ts, "fxEditor[#mixer:3/slot:1]/params/osc2Level[#option:1]", "", nullptr, "gl.synth") == "plugin[gl.synth]/params/osc{n}Level",
         "one option of a segmented parameter: the parameter's topic");
  expect(ts.ownOrPlugin("fxEditor[#mixer:3/slot:1]/params/osc2Level", "gl.synth") == ts.find("plugin[gl.synth]/params/osc{n}Level") &&
             !ts.ownOrPlugin("fxEditor[#mixer:3/slot:1]/params/osc2Level", ""),
         "ownOrPlugin: the plugin's topic only with the plugin type");
  // #52: a numbered topic shown for one element names its numbers ("Band {n} gain" over band2Gain: "Band 2 gain")
  expect(fillNumbers("Oscillator {n} level", "plugin[gl.synth]/params/osc{n}Level", "plugin[gl.synth]/params/osc12Level") == "Oscillator 12 level",
         "fillNumbers: {n} from the path");
  expect(fillNumbers("Pad {n}, layer {m}; {n} again", "plugin[gl.pads]/params/pad{n}Layer{m}On", "channelSettings[#channel:8]/params/pad3Layer2On", "gl.pads") ==
             "Pad 3, layer 2; 3 again",
         "fillNumbers: {n} and {m} through the plugin path a window's control shares");
  expect(fillNumbers("Oscillator {n} level", "plugin[gl.synth]/params/osc{n}Level", "fxEditor[#mixer:3/slot:1]/params/osc4Level[#option:1]", "gl.synth") ==
             "Oscillator 4 level",
         "fillNumbers: one option of the parameter");
  expect(fillNumbers("Oscillator {n} level", "plugin[gl.synth]/params/osc{n}Level", "mixer/strips/strip[#mixer:4]/pan") == "Oscillator {n} level",
         "fillNumbers: no match, the text as it is");
  expect(fillNumbers("Pan", "mixer/strips/strip[#mixer:*]/pan", "mixer/strips/strip[#mixer:4]/pan") == "Pan", "fillNumbers: a topic without numbers");
  expect(chain(ts, "mixer/strips/strip[#mixer:4]/pan", "", nullptr, "gl.synth") == "mixer/strips/strip[#mixer:*]/pan > type:knob.bipolar",
         "an own topic still comes first");
  expect(ts.own("mixer/strips/strip[#mixer:9]/pan") == pan && ts.own("mixer/strips/strip[#mixer:9]/mute") == nullptr, "own(): the element's own topic only");

  // errors: each one reported with its line, the rest still parsed
  {
    TopicSet bad;
    expect(!bad.parseText("--- topic\nid: a\nkind window\ntitle: A\n---\n", "b.gsfhelp"), "not 'key: value' fails");
    expect(!bad.errors().empty() && bad.errors()[0].line == 3, "the error names its line");
  }
  {
    TopicSet bad;
    expect(!bad.parseText("--- topic\nid: a\nkind: gadget\ntitle: A\n---\n", "b.gsfhelp"), "an unknown kind fails");
  }
  {
    TopicSet bad;
    expect(!bad.parseText("--- topic\nid: a\nkind: window\ntitle: A\n", "b.gsfhelp"), "an unclosed front matter fails");
  }
  {
    TopicSet bad;
    expect(!bad.parseText("--- topic\nid: a\nkind: window\ntitle: A\n---\n--- topic\nid: a\nkind: window\ntitle: B\n---\n", "b.gsfhelp"),
           "a duplicate id fails");
    expect(bad.size() == 1 && bad.find("a")->title == "A", "the first topic of a duplicate id is kept");
  }
  {
    TopicSet bad;
    expect(!bad.parseText("--- topic\nid: a\nkind: window\ntitle: A\ntags: x, y\n---\n", "b.gsfhelp"), "a list without brackets fails");
    expect(!bad.parseText("stray text\n", "c.gsfhelp"), "text outside a topic fails");
  }

  // the repo's own tree parses, and agrees with the Python parser's count (help.json)
  {
    TopicSet repo;
    const int files = repo.loadDir(std::string(GL_SOURCE_DIR) + "/help");
    expect(files >= 3 && repo.errors().empty() && repo.size() >= 7, "the repo's help/ tree loads without errors");
    expect(repo.find("mixer") != nullptr && repo.find("type:knob.bipolar") != nullptr, "the repo's mixer and knob topics");
  }
  // H4: the runtime reads assets/help/help.json (tools/help/help_build.py)
  {
    TopicSet js;
    expect(js.loadJson(R"({"format":1,"index":{},"topics":{"mixer":{"kind":"window","title":"Mixer","summary":"All tracks."},)"
                       R"("plugin[gl.synth]/params/osc{n}Level":{"kind":"pluginParam","param":1,"title":"Level","summary":"How loud.","keywords":["level"]}}})"),
           "loadJson reads help.json");
    expect(js.size() == 2 && js.find("mixer") && js.find("mixer")->summary == "All tracks.", "loadJson: fields");
    expect(js.own("plugin[gl.synth]/params/osc3Level") && js.own("plugin[gl.synth]/params/osc3Level")->param == 1, "loadJson: numbered templates and param");
    TopicSet bad;
    expect(!bad.loadJson("{\"format\":2,\"topics\":{}}") && !bad.loadJson("not json"), "loadJson refuses another format");
  {  // H7: "hint: runtime (why)": the summary never replaces the element's own run-time hint
    TopicSet rt;
    expect(rt.parseText("--- topic\nid: mixer/strips/strip[#mixer:*]/plate\nkind: control\ntitle: Mixer track\nsummary: One mixer track.\n"
                        "hint: runtime (the track's name)\n---\n", "rt.gsfhelp"), "the hint field parses");
    const Topic* pt = rt.find("mixer/strips/strip[#mixer:*]/plate");
    expect(pt && pt->runtimeHint() && pt->hint == "runtime (the track's name)", "hint: runtime marks a run-time hint");
    const Topic* pan = ts.find("mixer/strips/strip[#mixer:*]/pan");
    expect(pan && !pan->runtimeHint(), "a topic without the field is not marked");
    TopicSet rj;
    expect(rj.loadJson(R"J({"format": 1, "topics": {"x/y": {"kind": "control", "title": "Y", "summary": "S.", "hint": "runtime (a name)"}}})J") &&
               rj.find("x/y") && rj.find("x/y")->runtimeHint(), "loadJson reads the hint field");
  }
  }
  return finish();
}
