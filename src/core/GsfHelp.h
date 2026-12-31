// Gridline — K-482 H3: help topics on GSF paths (HELP_PLAN §3–4). The .gsfhelp format and resolution.
//
//   --- topic
//   id: mixer/strips/strip[#mixer:*]/pan
//   kind: control                (window | part | control | menuRow | command | pluginParam | setting | type | block)
//   type: knob.bipolar           (the shared type topic shown under this one)
//   title: Pan
//   summary: Moves this track left or right.
//   keywords: [pan, balance]     (also tags, related, see, commands)
//   param: 213                   (pluginParam: index in PluginInfo.params)
//   actions: right-click: options   statusline: Record: notes ({actions})   (H7: the status line from data)
//   hint: runtime (the track's name and its mouse actions)   (H7: the hover hint stays the code's own)
//   ---
//   Body: paragraphs, lists, **bold**, [[path]] links, {cmd:id} keys, {min} {max} {default} {n} {m} placeholders.
//
// The Python tools read the same format (tools/help/gsfhelp.py; check_help.py, help_build.py); keep them in step.
// Pure data: no ImGui, no app state. Loaded on the UI thread only.
#pragma once
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace gl::gsf::help {

struct Topic {
  std::string id, kind, type, title, summary, body, since, status;
  std::string issue;  // the tracked item a "Currently ..." / "Not used:" line points to (K-<n>/<slug>); never shown
  // H7 wave 3: the status line from data. `actions` (what the mouse does, "right-click: options") and `statusline` (the
  // status line's format: {summary} {actions} {key}, the bound key of the first command); without a line, a topic
  // with actions shows "{summary} ({actions})". Neither: the summary is the status line.
  std::string actions, statusLine;
  std::string hint;   // "runtime (why)": the element's hover hint is built at run time; the summary never replaces it
  bool runtimeHint() const { return hint.rfind("runtime", 0) == 0; }
  std::vector<std::string> keywords, tags, related, see, commands;
  int param = -1;     // pluginParam: index in PluginInfo.params; -1 when none
  std::string file;   // where it was read (for messages)
  int line = 0;       // the line of its "--- topic"
  std::vector<std::string> paragraphs() const;  // the body split at blank lines
};

struct ParseError {
  std::string file;
  int line = 0;
  std::string id, message;
};

class TopicSet {
 public:
  // Adds the topics of one .gsfhelp text. False when anything in it was wrong (see errors()); the good topics
  // are kept. A second topic with an id already read is an error and is dropped.
  bool parseText(const std::string& text, const std::string& file);
  // Every *.gsfhelp under `dir`, in sorted path order; returns the number of files read.
  int loadDir(const std::string& dir);
  // assets/help/help.json (tools/help/help_build.py): {"format": 1, "topics": {id: {...}}}. False when it is not that.
  bool loadJson(const std::string& text);

  const Topic* find(const std::string& id) const;
  // The element's own topic: exact path, its template, or a numbered {n} (or {n}{m}) template. nullptr when none.
  const Topic* own(const std::string& path) const;
  // #52: own(path), else for a window's control of a plugin parameter (`pluginType`: the plugin it edits) that
  // plugin's parameter topic (pluginParamAlias); one option of a segmented parameter ("…/monitor[#option:1]") then
  // takes the parameter's. nullptr when none.
  const Topic* ownOrPlugin(const std::string& path, const std::string& pluginType) const;
  // What F1 shows (HELP_PLAN §3.3), most specific first: the own topic (or the command's, when the element runs
  // `command`) followed by its type topic (the topic's own type, else `liveType`: the type the library widget tagged the
  // element with); without one, the tagged type's topic, then the nearest part or window topic. Empty when nothing.
  // #52: `pluginType` is the type of the plugin a window's parameter control edits (an effect window's knob,
  // channel settings'): without an own topic, the element shares that plugin's parameter topic (pluginParamAlias).
  std::vector<const Topic*> resolve(const std::string& path, const std::string& command = {}, const char* liveType = nullptr,
                                    const std::string& pluginType = {}) const;

  size_t size() const { return order_.size(); }
  const std::vector<std::string>& ids() const { return order_; }
  const std::vector<ParseError>& errors() const { return errors_; }

 private:
  std::unordered_map<std::string, Topic> topics_;
  std::vector<std::string> order_;
  std::vector<std::string> numbered_;  // ids holding {n} (and maybe {m})
  std::vector<ParseError> errors_;
};

// #52: the plugin topic a window's parameter control shares: "fxEditor[#mixer:3/slot:1]/params/band2Gain" with
// "gl.eq" -> "plugin[gl.eq]/params/band2Gain" (the "/params/..." tail, keys included, under plugin[<type>]); "" when
// the type is empty, the path has no "/params/" segment or already is a plugin path. tools/help/gsfhelp.py mirrors it.
std::string pluginParamAlias(const std::string& path, const std::string& pluginType);

// H9 (HELP_PLAN 5.7): the topic editor's writing. formatTopic: a topic as .gsfhelp text ("--- topic" ... "---", then
// its body), fields in the files' order (id kind param type title summary actions statusline commands hint keywords
// tags related see since issue status), empty ones left out. putTopic: `fileText` with the topic `id`'s block (from its
// "--- topic" line to the next one) replaced by `block`, or `block` appended when the file has no such topic; the
// other topics stay byte for byte.
std::string formatTopic(const Topic& t);
std::string putTopic(const std::string& fileText, const std::string& id, const std::string& block);
// The topic `id`'s block in `fileText` ("--- topic" … its body, without the blank lines after it); "" when absent.
std::string topicBlock(const std::string& fileText, const std::string& id);
// `t` written as an edit of `oldBlock`: the old lines kept in their order (verbatim where the value is unchanged, so a
// comment stays), a field now empty dropped, a new field put where formatTopic's order places it, the body replaced
// only when it changed. formatTopicLike(t, topicBlock(file, t.id)) of an unchanged topic is its block byte for byte.
std::string formatTopicLike(const Topic& t, const std::string& oldBlock);
// The editor's checks as you type (a subset of tools/help/check_help.py's, worded for the writer): title of 3 or
// more characters, summary of at most 90 characters and one sentence, no key names written as "Shift+click", links
// [[id]] to known topics. Empty when the topic passes.
std::vector<std::string> topicChecks(const Topic& t, const TopicSet& ts);

// H6 (HELP_PLAN 5.4): the Help window's search. Words match title, keywords, summary and body (whole word or prefix,
// any case), every word somewhere; "#mixer" keeps topics with that tag, ">save" commands whose id or title starts so,
// "mixer/" topics under that path. Ranked title > keyword > summary > body, then by title. Nothing for an empty query.
struct Hit {
  const Topic* topic = nullptr;
  int score = 0;
};
// `tr` (optional) gives a text's translation in the interface language (i18n::trHelp): then the translated title,
// keyword line, summary and body paragraphs match as well as the English ones, and hits sort by the translated title.
// Letters of Latin-1 (accents, umlauts) match in any case.
using Translate = std::function<std::string(const std::string& topicId, const std::string& english)>;
std::vector<Hit> search(const TopicSet& set, const std::string& query, size_t max = 200, const Translate& tr = {});

// True when `path` matches the numbered template `pattern` ("osc{n}Level" matches "osc12Level", "pad{n}Layer{m}On" matches "pad2Layer3On").
bool matchesNumbered(const std::string& pattern, const std::string& path);
// #52: `text` of the numbered topic `topicId` shown for the element at `path`, its {n} and {m} replaced by that
// element's numbers ("Band {n} gain" over …/params/band2Gain: "Band 2 gain"). The numbers come from `path` itself,
// else from the plugin path it shares (pluginParamAlias with `pluginType`, an option key dropped). No match: `text`.
std::string fillNumbers(const std::string& text, const std::string& topicId, const std::string& path, const std::string& pluginType = {});

}  // namespace gl::gsf::help
